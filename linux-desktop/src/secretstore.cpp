#include "secretstore.h"
#include <QEventLoop>
#include <QHash>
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
template<typename Job> static bool runJob(Job *job, QString *error)
{
    QEventLoop loop;
    QObject::connect(job, &QKeychain::Job::finished, &loop, &QEventLoop::quit);
    job->start();
    loop.exec();
    if (job->error() != QKeychain::NoError && job->error() != QKeychain::EntryNotFound) {
        *error = job->errorString();
        return false;
    }
    error->clear();
    return true;
}
#endif

QString SecretStore::read(const QString &key)
{
    if (m_session.contains(key)) return m_session.value(key);
#ifdef HAVE_QTKEYCHAIN
    if (available()) {
        QKeychain::ReadPasswordJob job(m_service);
        job.setAutoDelete(false);
        job.setKey(key);
        if (runJob(&job, &m_error)) {
            const QString value = job.textData();
            m_session.insert(key, value);
            emit changed();
            return value;
        }
        emit changed();
    }
#endif
    return {};
}

bool SecretStore::write(const QString &key, const QString &value)
{
    m_session.insert(key, value);
#ifdef HAVE_QTKEYCHAIN
    if (available()) {
        QKeychain::WritePasswordJob job(m_service);
        job.setAutoDelete(false);
        job.setKey(key);
        job.setTextData(value);
        const bool ok = runJob(&job, &m_error);
        emit changed();
        return ok;
    }
#endif
    m_error = tr("No Secret Service available; kept for this session only");
    emit changed();
    return false;
}

bool SecretStore::remove(const QString &key)
{
    m_session.remove(key);
#ifdef HAVE_QTKEYCHAIN
    if (available()) {
        QKeychain::DeletePasswordJob job(m_service);
        job.setAutoDelete(false);
        job.setKey(key);
        const bool ok = runJob(&job, &m_error);
        emit changed();
        return ok;
    }
#endif
    return true;
}
