#include "secretstore.h"
#include <QEventLoop>
#include <QHash>
#include <QPointer>
#include <QTimer>
#include <memory>
#ifdef HAVE_QTKEYCHAIN
#include <qt6keychain/keychain.h>
#endif

SecretStore::SecretStore(QString service, QObject *parent) : QObject(parent), m_service(std::move(service)) {}

bool SecretStore::available() const
{
#ifdef HAVE_QTKEYCHAIN
    return qEnvironmentVariableIsEmpty("ALICEHUB_NO_KEYRING");
#else
    return false;
#endif
}

#ifdef HAVE_QTKEYCHAIN
namespace {
constexpr int kKeyringReadTimeoutMs = 3000;
}

void SecretStore::enqueueMutation(PendingOp op)
{
    // Coalesce queued (not yet running) mutations targeting the same key so rapid writes
    // never stack duplicate D-Bus round-trips while still preserving order across keys.
    for (int i = m_pendingOps.size() - 1; i >= 0; --i) {
        if (m_pendingOps.at(i).key == op.key) {
            m_pendingOps.removeAt(i);
            break;
        }
    }
    m_pendingOps.append(std::move(op));
    pumpMutations();
}

void SecretStore::pumpMutations()
{
    if (m_mutationRunning || m_pendingOps.isEmpty() || !available())
        return;

    const PendingOp op = m_pendingOps.takeFirst();
    m_mutationRunning = true;

    QKeychain::Job *job = nullptr;
    if (op.kind == PendingOp::Kind::Write) {
        auto *w = new QKeychain::WritePasswordJob(m_service);
        w->setKey(op.key);
        w->setTextData(op.value);
        job = w;
    } else {
        auto *d = new QKeychain::DeletePasswordJob(m_service);
        d->setKey(op.key);
        job = d;
    }
    job->setAutoDelete(true);

    QPointer<SecretStore> self(this);
    QObject::connect(job, &QKeychain::Job::finished, job, [self](QKeychain::Job *finishedJob) {
        if (!self)
            return;
        self->m_mutationRunning = false;
        if (finishedJob->error() != QKeychain::NoError && finishedJob->error() != QKeychain::EntryNotFound)
            self->m_error = finishedJob->errorString();
        else
            self->m_error.clear();
        emit self->changed();
        self->pumpMutations();
    });
    job->start();
}
#endif

void SecretStore::prefetch(const QString &key)
{
    if (key.isEmpty() || m_session.contains(key) || m_loadedKeys.contains(key) || m_inFlightReads.contains(key))
        return;
#ifdef HAVE_QTKEYCHAIN
    if (!available())
        return;
    m_inFlightReads.insert(key);
    auto *job = new QKeychain::ReadPasswordJob(m_service);
    job->setAutoDelete(true);
    job->setKey(key);
    QPointer<SecretStore> self(this);
    QObject::connect(job, &QKeychain::Job::finished, job, [self, key](QKeychain::Job *finishedJob) {
        if (!self)
            return;
        self->m_inFlightReads.remove(key);
        auto *readJob = static_cast<QKeychain::ReadPasswordJob *>(finishedJob);
        if (readJob->error() == QKeychain::NoError) {
            self->m_loadedKeys.insert(key);
            self->m_error.clear();
            const QString value = readJob->textData();
            if (!value.isEmpty() && !self->m_session.contains(key))
                self->m_session.insert(key, value);
        } else if (readJob->error() == QKeychain::EntryNotFound) {
            self->m_loadedKeys.insert(key);
            self->m_error.clear();
        } else {
            self->m_error = readJob->errorString();
        }
        emit self->changed();
    });
    job->start();
#endif
}

QString SecretStore::read(const QString &key)
{
    if (m_session.contains(key)) return m_session.value(key);
    if (m_loadedKeys.contains(key)) return {};
    if (m_inFlightReads.contains(key)) return {};
#ifdef HAVE_QTKEYCHAIN
    if (available()) {
        // Heap-allocated auto-deleting job + ExcludeUserInputEvents + bounded timeout prevents
        // re-entrant UI input, infinite GUI stalls, or dangling stack pointers if the keyring hangs.
        m_inFlightReads.insert(key);
        auto *job = new QKeychain::ReadPasswordJob(m_service);
        job->setAutoDelete(true);
        job->setKey(key);

        struct WaitState {
            QEventLoop loop;
            bool finished = false;
            bool timedOut = false;
            bool ok = false;
            QString value;
            QString error;
        };
        auto state = std::make_shared<WaitState>();
        QPointer<SecretStore> self(this);

        QObject::connect(job, &QKeychain::Job::finished, job, [self, key, state](QKeychain::Job *finishedJob) {
            auto *readJob = static_cast<QKeychain::ReadPasswordJob *>(finishedJob);
            const bool ok = (readJob->error() == QKeychain::NoError || readJob->error() == QKeychain::EntryNotFound);
            const QString val = (readJob->error() == QKeychain::NoError) ? readJob->textData() : QString();
            const QString err = ok ? QString() : readJob->errorString();
            state->ok = ok;
            state->value = val;
            state->error = err;
            state->finished = true;
            if (state->loop.isRunning()) {
                state->loop.quit();
            } else if (state->timedOut && self) {
                // Job completed after the bounded wait timed out; populate cache asynchronously.
                self->m_inFlightReads.remove(key);
                if (ok)
                    self->m_loadedKeys.insert(key);
                self->m_error = err;
                if (ok && !val.isEmpty() && !self->m_session.contains(key))
                    self->m_session.insert(key, val);
                emit self->changed();
            }
        });

        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(&timer, &QTimer::timeout, &state->loop, [state]() {
            state->timedOut = true;
            state->loop.quit();
        });
        job->start();
        if (!state->finished) {
            timer.start(kKeyringReadTimeoutMs);
            state->loop.exec(QEventLoop::ExcludeUserInputEvents);
            timer.stop();
        }

        if (!self)
            return {};
        if (!state->finished) {
            m_error = tr("Timed out waiting for desktop keyring");
            emit changed();
            return {};
        }
        m_inFlightReads.remove(key);
        if (state->ok)
            m_loadedKeys.insert(key);
        m_error = state->error;
        if (state->ok && !state->value.isEmpty())
            m_session.insert(key, state->value);
        emit changed();
        return state->ok ? state->value : QString();
    }
#endif
    return {};
}

bool SecretStore::write(const QString &key, const QString &value)
{
    m_session.insert(key, value);
    m_loadedKeys.insert(key);
#ifdef HAVE_QTKEYCHAIN
    if (available()) {
        m_error.clear();
        enqueueMutation(PendingOp{PendingOp::Kind::Write, key, value});
        emit changed();
        return true;
    }
#endif
    m_error = tr("No Secret Service available; kept for this session only");
    emit changed();
    return false;
}

bool SecretStore::remove(const QString &key)
{
    m_session.remove(key);
    m_loadedKeys.insert(key);
#ifdef HAVE_QTKEYCHAIN
    if (available()) {
        m_error.clear();
        enqueueMutation(PendingOp{PendingOp::Kind::Remove, key, {}});
        emit changed();
        return true;
    }
#endif
    return true;
}
