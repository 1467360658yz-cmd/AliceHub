#include "controllers.h"
#include <QStandardPaths>
#include <QCryptographicHash>
#include "appsettings.h"
#include "async.h"
#include "corebridge.h"
#include "covers.h"
#include "enginelauncher.h"
#include "launchplan.h"
#include "paths.h"
#include "runtimecontrol.h"
#include "secretstore.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QSaveFile>
#include <QUrl>

#ifndef ALICEHUB_GIT_COMMIT_STR
#define ALICEHUB_GIT_COMMIT_STR "unknown"
#endif
#ifndef ALICEHUB_GIT_EPOCH
#define ALICEHUB_GIT_EPOCH 0
#endif

static QString localPath(const QString &pathOrUrl)
{
    const QUrl u(pathOrUrl);
    return (u.isLocalFile() ? u.toLocalFile() : pathOrUrl);
}

// ================================================================ ImportController
ImportController::~ImportController()
{
    cancel();
}

bool ImportController::importPath(const QString &pathOrUrl)
{
    if (m_busy) return false;
    const QString src = QDir::cleanPath(localPath(pathOrUrl));
    if (!QFileInfo::exists(src)) { m_error = tr("Source does not exist"); emit changed(); emit failed(m_error); return false; }
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;
    m_busy = true; m_error.clear(); m_label = QFileInfo(src).fileName(); m_progress = -1;
    emit changed();
    const QString root = Paths::dataRoot();
    QPointer<ImportController> self(this);
    QObject *dispatcher = Async::dispatcherFor(this);
    struct R { bool ok; CoreGame game; QString error; };
    runAsync(this, [root, src, cancel, self, dispatcher] {
        R r{};
        r.ok = Core::importSource(root, src, [cancel, self, dispatcher](const QString &label, quint64 done, quint64 total) {
            const double p = total ? double(done) / double(total) : -1.0;
            Async::invokeOnGui(dispatcher, [self, label, p] {
                if (!self) return;
                self->m_label = label;
                self->m_progress = p;
                emit self->changed();
            });
            return !cancel->load();
        }, &r.game, &r.error);
        return r;
    }, [this, cancel](const R &r) {
        m_busy = false;
        m_progress = r.ok ? 1.0 : -1;
        m_error = r.ok ? QString() : (cancel->load() ? tr("Cancelled") : r.error);
        emit changed();
        if (r.ok) emit imported(r.game.engine, r.game.name);
        else emit failed(m_error);
    }, cancel);
    return true;
}

int ImportController::detectEngine(const QString &pathOrUrl) const
{
    return Launch::detectEngine(localPath(pathOrUrl));
}

static bool isEphemeralPortalPath(const QString &path)
{
    const QString clean = QDir::cleanPath(path);
    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtimeDir.isEmpty()) {
        const QString portalPrefix = QDir::cleanPath(runtimeDir) + QStringLiteral("/doc/");
        if (clean.startsWith(portalPrefix))
            return true;
    }
    for (const QLatin1String prefix : {QLatin1String("/run/user/"), QLatin1String("/var/run/user/")}) {
        if (!clean.startsWith(prefix))
            continue;
        const int uidStart = prefix.size();
        const int slash = clean.indexOf(QLatin1Char('/'), uidStart);
        if (slash <= uidStart)
            continue;
        bool uidOk = true;
        for (int i = uidStart; i < slash; ++i) {
            if (!clean.at(i).isDigit()) {
                uidOk = false;
                break;
            }
        }
        if (uidOk && clean.mid(slash).startsWith(QLatin1String("/doc/")))
            return true;
    }
    return false;
}

QString ImportController::linkFolder(const QString &pathOrUrl)
{
    const QString src = QDir::cleanPath(QFileInfo(localPath(pathOrUrl)).absoluteFilePath());
    if (!QFileInfo(src).isDir()) return tr("Not a folder");
    const int engine = Launch::detectEngine(src);
    if (engine < 0) return tr("No launchable System 3 / 3.5 / 4 game found in this folder");
    const QString games = Paths::dataRoot() + '/' + Core::engineId(engine) + QStringLiteral("/games");
    QDir().mkpath(games);
    const QString name = QFileInfo(src).fileName();
    const QString dest = games + '/' + name;
    if (QFileInfo(dest).exists() || QFileInfo(dest).isSymLink()) return tr("A game named \"%1\" already exists").arg(name);
    if (isEphemeralPortalPath(src)) {
        // XDG Desktop Portal FUSE mounts (/run/user/<uid>/doc/<id>/...) are ephemeral and
        // vanish across reboots / sandbox restarts; copy asynchronously instead of creating
        // a symlink that will break.
        if (!importPath(src))
            return tr("Import already in progress");
        return {};
    }
    if (!QFile::link(src, dest)) return tr("Could not create the link");
    emit imported(engine, name);
    return {};
}

// ================================================================ SaveController
static int saveOp(const QString &op)
{
    static const QStringList ops = {"prepare", "import", "export", "exportPc", "backup", "restore", "sync"};
    return ops.indexOf(op);
}

static int parseEngineArg(const QString &engine)
{
    const QString e = engine.trimmed().toLower();
    if (e == QLatin1String("0") || e == QLatin1String("system3")) return 0;
    if (e == QLatin1String("1") || e == QLatin1String("xsystem35") || e == QLatin1String("system35")) return 1;
    if (e == QLatin1String("2") || e == QLatin1String("xsystem4") || e == QLatin1String("system4")) return 2;
    return -1;
}

SaveController::SaveController(AppSettings *settings, EngineLauncher *launcher, QObject *parent)
    : QObject(parent), m_settings(settings), m_launcher(launcher)
{
    if (m_settings) {
        m_lastOnlineEnabled = m_settings->onlineFeaturesEnabled();
        Core::setOnlineConsent(m_lastOnlineEnabled);
        connect(m_settings, &AppSettings::changed, this, [this] {
            const bool enabled = m_settings->onlineFeaturesEnabled();
            if (enabled == m_lastOnlineEnabled)
                return;
            m_lastOnlineEnabled = enabled;
            Core::setOnlineConsent(enabled);
            if (!enabled) {
                ++m_allCgProbeGen;
                clearAllCg();
            } else if (!m_activeEngine.isEmpty() && !m_activeName.isEmpty()) {
                probeAllCgSaves(m_activeEngine, m_activeName);
            }
        });
    }
}

bool SaveController::onlineAllowed() const
{
    if (m_settings)
        return m_settings->onlineFeaturesEnabled() && Core::onlineAccessEnabled();
    return Core::onlineAccessEnabled();
}

void SaveController::clearAllCg()
{
    const bool had = m_allCgAvailable || m_allCgFileCount != 0 || m_allCgSizeBytes != 0 || !m_allCgSource.isEmpty();
    m_allCgAvailable = false;
    m_allCgFileCount = 0;
    m_allCgSizeBytes = 0;
    m_allCgSource.clear();
    if (had)
        emit allCgChanged();
}

SaveController::~SaveController()
{
    releaseGameLock();
}

void SaveController::releaseGameLock()
{
    if (m_launcher && !m_lockedGamePath.isEmpty())
        m_launcher->releaseMutationLock(m_lockedGamePath);
    m_lockedGamePath.clear();
}

bool SaveController::run(int engine, const QString &name, const QString &op)
{
    const int o = saveOp(op);
    if (o < 0 || m_busy || m_allCgBusy) return false;
    const QString root = Paths::dataRoot();
    const bool mutatesLiveSaves = (o == Core::SaveImport || o == Core::SaveRestore || o == Core::SaveSync);
    if (mutatesLiveSaves && m_launcher) {
        const CoreGame g = Core::describe(root, engine, name);
        if (!g.path.isEmpty()) {
            if (!m_launcher->acquireMutationLock(g.path)) {
                m_status = tr("Close the running game first.");
                emit changed();
                emit finished(op, false, m_status);
                return false;
            }
            m_lockedGamePath = g.path;
        }
    }
    m_busy = true; m_status = tr("Working…"); emit changed();
    runAsync(this, [root, engine, name, o] {
        return Core::runSave(root, engine, name, Core::SaveOp(o));
    }, [this, op](const Core::SaveResult &r) {
        releaseGameLock();
        m_busy = false;
        m_status = r.ok ? tr("Done: %1 copied, %2 converted, %3 conflicts").arg(r.copied).arg(r.converted).arg(r.conflicts)
                        : (r.error.isEmpty() ? tr("Failed") : r.error);
        emit changed();
        emit finished(op, r.ok, m_status);
    });
    return true;
}

QString SaveController::managerDir(int engine, const QString &name) const
{
    return Core::saveManagerDir(Paths::dataRoot(), engine, name);
}

QVariantList SaveController::saveFiles(const QString &saveDir) const
{
    QVariantList out;
    QDirIterator it(saveDir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QFileInfo fi(it.nextFileInfo());
        out << QVariantMap{{"name", QDir(saveDir).relativeFilePath(fi.absoluteFilePath())},
                           {"size", fi.size()}, {"modified", fi.lastModified()}};
    }
    return out;
}

QVariantList SaveController::backupDirs(int engine, const QString &name) const
{
    QVariantList out;
    const QString mgr = managerDir(engine, name);
    if (mgr.isEmpty()) return out;
    const QString backupsRoot = mgr + QStringLiteral("/Backups");
    for (const QString &bname : Core::listBackups(Paths::dataRoot(), engine, name)) {
        const QFileInfo fi(backupsRoot + '/' + bname);
        out << QVariantMap{{"name", bname}, {"path", fi.absoluteFilePath()}, {"modified", fi.lastModified()}};
    }
    return out;
}

bool SaveController::restoreBackup(int engine, const QString &name, const QString &backupName)
{
    if (m_busy || m_allCgBusy || backupName.isEmpty()) return false;
    const QString root = Paths::dataRoot();
    if (m_launcher) {
        const CoreGame g = Core::describe(root, engine, name);
        if (!g.path.isEmpty()) {
            if (!m_launcher->acquireMutationLock(g.path)) {
                m_status = tr("Close the running game first.");
                emit changed();
                emit finished(QStringLiteral("restoreBackup"), false, m_status);
                return false;
            }
            m_lockedGamePath = g.path;
        }
    }
    m_busy = true; m_status = tr("Restoring backup…"); emit changed();
    runAsync(this, [root, engine, name, backupName] {
        return Core::restoreBackup(root, engine, name, backupName);
    }, [this, backupName](const Core::SaveResult &r) {
        releaseGameLock();
        m_busy = false;
        m_status = r.ok
            ? tr("Restored %1 files from %2 (Quick Saves preserved)").arg(r.copied).arg(backupName)
            : (r.error.isEmpty() ? tr("Failed to restore backup") : r.error);
        emit changed();
        emit finished(QStringLiteral("restoreBackup"), r.ok, m_status);
    });
    return true;
}

bool SaveController::deleteBackup(int engine, const QString &name, const QString &backupName)
{
    if (m_busy || m_allCgBusy || backupName.isEmpty()) return false;
    const QString root = Paths::dataRoot();
    m_busy = true; m_status = tr("Deleting backup…"); emit changed();
    struct R { bool ok = false; QString error; };
    runAsync(this, [root, engine, name, backupName] {
        R r;
        r.ok = Core::deleteBackup(root, engine, name, backupName, &r.error);
        return r;
    }, [this, backupName](const R &r) {
        m_busy = false;
        m_status = r.ok
            ? tr("Deleted backup %1").arg(backupName)
            : (r.error.isEmpty() ? tr("Could not delete backup") : r.error);
        emit changed();
        emit finished(QStringLiteral("deleteBackup"), r.ok, m_status);
    });
    return true;
}

static bool copyTree(const QString &src, const QString &dst)
{
    const QFileInfo fi(src);
    if (fi.isDir()) {
        if (!QDir().mkpath(dst)) return false;
        for (const QFileInfo &c : QDir(src).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
            if (!copyTree(c.absoluteFilePath(), dst + '/' + c.fileName())) return false;
        return true;
    }
    QFile::remove(dst);
    return QFile::copy(src, dst);
}

bool SaveController::importFiles(int engine, const QString &name, const QStringList &urls)
{
    const QString root = Paths::dataRoot();
    if (!Core::runSave(root, engine, name, Core::SavePrepare).ok) return false;
    const QString import = managerDir(engine, name) + QStringLiteral("/Import");
    QDir().mkpath(import);
    for (const QString &u : urls) {
        const QString p = localPath(u);
        if (!copyTree(p, import + '/' + QFileInfo(p).fileName())) return false;
    }
    return run(engine, name, "import");
}

void SaveController::probeAllCgSaves(const QString &engine, const QString &name)
{
    m_activeEngine = engine;
    m_activeName = name;
    const quint64 gen = ++m_allCgProbeGen;
    clearAllCg();
    if (engine.isEmpty() || name.isEmpty() || !onlineAllowed())
        return;
    const int eng = parseEngineArg(engine);
    if (eng < 0)
        return;
    const QString root = Paths::dataRoot();
    runAsync(this, [root, eng, name] {
        return Core::allCgLookup(root, eng, name);
    }, [this, gen](const Core::AllCgInfo &info) {
        if (gen != m_allCgProbeGen || !onlineAllowed())
            return;
        m_allCgAvailable = info.available;
        m_allCgFileCount = info.available ? info.fileCount : 0;
        m_allCgSizeBytes = info.available ? qint64(info.sizeBytes) : 0;
        m_allCgSource = info.available ? info.source : QString();
        emit allCgChanged();
    });
}

void SaveController::installAllCgSaves(const QString &engine, const QString &name)
{
    if (m_busy || m_allCgBusy)
        return;
    if (!onlineAllowed()) {
        m_status = tr("Online features are disabled");
        emit changed();
        emit finished(QStringLiteral("allCg"), false, m_status);
        return;
    }
    const int eng = parseEngineArg(engine);
    if (eng < 0 || name.isEmpty()) {
        m_status = tr("Invalid game");
        emit changed();
        emit finished(QStringLiteral("allCg"), false, m_status);
        return;
    }
    const QString root = Paths::dataRoot();
    const CoreGame g = Core::describe(root, eng, name);
    if (g.path.isEmpty()) {
        m_status = tr("Invalid game");
        emit changed();
        emit finished(QStringLiteral("allCg"), false, m_status);
        return;
    }
    if (m_launcher) {
        if (!m_launcher->acquireMutationLock(g.path)) {
            m_status = tr("Close the running game first.");
            emit changed();
            emit finished(QStringLiteral("allCg"), false, m_status);
            return;
        }
        m_lockedGamePath = g.path;
    }
    m_busy = true;
    m_allCgBusy = true;
    m_status = tr("Downloading All-CG saves…");
    emit changed();
    emit allCgChanged();
    runAsync(this, [root, eng, name] {
        return Core::allCgInstall(root, eng, name);
    }, [this](const Core::AllCgInstallResult &r) {
        releaseGameLock();
        m_busy = false;
        m_allCgBusy = false;
        m_status = r.ok
            ? tr("Installed %1 All-CG save files (existing saves backed up)").arg(r.fileCount)
            : (r.message.isEmpty() ? tr("Failed to install All-CG saves") : r.message);
        emit changed();
        emit allCgChanged();
        emit finished(QStringLiteral("allCg"), r.ok, m_status);
    });
}

// ================================================================ GameTools
GameTools::GameTools(AppSettings *settings, EngineLauncher *launcher, QObject *parent)
    : QObject(parent), m_settings(settings), m_launcher(launcher) {}

GameTools::~GameTools()
{
    if (m_cancel) m_cancel->store(true);
    releaseGameLock();
}

void GameTools::releaseGameLock()
{
    if (m_launcher && !m_lockedGamePath.isEmpty())
        m_launcher->releaseMutationLock(m_lockedGamePath);
    m_lockedGamePath.clear();
}

QStringList GameTools::bootEntries(const QString &d) const { return Core::bootEntries(d); }
QString GameTools::bootEntry(const QString &d) const { return Core::bootEntry(d); }
bool GameTools::setBootEntry(const QString &d, const QString &e) { return Core::setBootEntry(d, e); }
int GameTools::encoding(const QString &d) const { return Core::encoding(d); }
bool GameTools::setEncoding(const QString &d, int e) { return Core::setEncoding(d, e); }
QVariantMap GameTools::upscalerConfig(const QString &d) const { return Core::upscalerConfig(d); }
QVariantMap GameTools::upscalerDefaults(int mode) const { return Core::upscalerDefaults(mode); }
bool GameTools::setUpscalerConfig(const QString &d, const QVariantMap &cfg) { return Core::setUpscalerConfig(d, cfg); }
QVariantMap GameTools::uiScale(const QString &instanceId) const
{
    const Runtime::Prefs p = Runtime::loadPrefs(Paths::dataRoot(), instanceId);
    return {{"fontScale", p.fontScale}, {"scrollbarScale", p.scrollbarScale}};
}
bool GameTools::setUiScale(const QString &instanceId, int fontScale, int scrollbarScale, int engine)
{
    if (instanceId.isEmpty()) return false;
    bool isSystem4 = false;
    bool isSystem35 = false;
    if (engine >= 0) {
        isSystem4 = (engine == 2);
        isSystem35 = (engine == 1);
    } else if (instanceId.startsWith(QStringLiteral("local:xsystem35:"))) {
        isSystem35 = true;
    } else if (instanceId.startsWith(QStringLiteral("local:system3:"))) {
        return false;
    } else {
        isSystem4 = true;
    }
    if (!isSystem4 && !isSystem35) return false;
    const QString root = Paths::dataRoot();
    Runtime::Prefs p = Runtime::loadPrefs(root, instanceId);
    p.fontScale = Runtime::clampFontScale(fontScale);
    p.scrollbarScale = isSystem4 ? Runtime::clampScrollbarScale(scrollbarScale) : 100;
    const bool ok = Runtime::savePrefs(root, instanceId, p);
    if (isSystem4)
        Runtime::syncSystem4UiScale(root, instanceId, p.fontScale, p.scrollbarScale);
    return ok;
}
QVariantMap GameTools::mods(const QString &d, int engine) const { return Core::modsStatus(d, engine); }
QVariantList GameTools::officialStoreLinks(const QString &gameId,
                                           const QString &installDir,
                                           int engine,
                                           const QString &uiLang) const
{
    QString resolvedLang = uiLang.trimmed();
    if (resolvedLang.isEmpty()) {
        if (m_settings) {
            resolvedLang = m_settings->effectiveLanguage();
        } else {
            const QString sys = QLocale::system().name();
            resolvedLang = sys.startsWith(QLatin1String("zh")) ? QStringLiteral("zh")
                : (sys.startsWith(QLatin1String("ja")) ? QStringLiteral("ja") : QStringLiteral("en"));
        }
    }
    QVariantList out;
    for (const Core::OfficialStoreLink &link : Core::officialStoreLinks(gameId, installDir, engine, resolvedLang)) {
        out << QVariantMap{
            {"store", link.store},
            {"lang", link.lang},
            {"label", link.label},
            {"host", link.host},
            {"url", link.url},
        };
    }
    return out;
}
QString GameTools::suggestInstance(int engine, const QString &name) const { return Core::suggestInstance(Paths::dataRoot(), engine, name); }

QString GameTools::instanceMessage(int code)
{
    switch (code) {
    case 0: return {};
    case 1: return tr("Invalid instance name");
    case 2: return tr("That name is already taken");
    case 3: return tr("Copy failed");
    case 4: return tr("Delete failed");
    case 5: return tr("Game removed, but its saves could not be deleted");
    }
    return tr("Unknown error");
}

bool GameTools::copyInstance(int engine, const QString &name, const QString &newName)
{
    if (m_busy) return false;
    const QString root = Paths::dataRoot();
    if (m_launcher) {
        const CoreGame g = Core::describe(root, engine, name);
        if (!g.path.isEmpty()) {
            if (!m_launcher->acquireMutationLock(g.path)) {
                emit instanceCopied(engine, newName, false, tr("Close the running game first."));
                return false;
            }
            m_lockedGamePath = g.path;
        }
    }
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;
    m_busy = true; emit changed();
    runAsync(this, [root, engine, name, newName, cancel] {
        return Core::copyInstance(root, engine, name, newName, cancel.get());
    }, [this, engine, newName](int code) {
        releaseGameLock();
        m_busy = false; emit changed();
        emit instanceCopied(engine, newName, code == 0, instanceMessage(code));
        if (code == 0) emit libraryChanged();
    }, cancel);
    return true;
}

QString GameTools::deleteInstance(int engine, const QString &name, bool deleteSaves)
{
    const QString root = Paths::dataRoot();
    QString lockedPath;
    if (m_launcher) {
        const CoreGame g = Core::describe(root, engine, name);
        if (!g.path.isEmpty()) {
            if (!m_launcher->acquireMutationLock(g.path))
                return tr("Close the running game first.");
            lockedPath = g.path;
        }
    }
    const int code = Core::deleteInstance(root, engine, name, deleteSaves);
    if (m_launcher && !lockedPath.isEmpty())
        m_launcher->releaseMutationLock(lockedPath);
    if (code == 0 || code == 5) emit libraryChanged();
    return instanceMessage(code);
}

// ================================================================ DownloadQueue
DownloadQueue::DownloadQueue(AppSettings *settings, QObject *parent) : QObject(parent), m_settings(settings)
{
    m_progressFlushTimer.setSingleShot(true);
    connect(&m_progressFlushTimer, &QTimer::timeout, this, [this] {
        if (!m_progressEmitPending) return;
        m_progressEmitPending = false;
        m_progressEmitTimer.restart();
        emit tasksChanged();
    });
    if (m_settings) {
        Core::setOnlineConsent(m_settings->onlineFeaturesEnabled());
        connect(m_settings, &AppSettings::changed, this, [this] { Core::setOnlineConsent(m_settings->onlineFeaturesEnabled()); });
    }
    restore();
}

void DownloadQueue::emitTasksChangedNow()
{
    m_progressFlushTimer.stop();
    m_progressEmitPending = false;
    m_progressEmitTimer.restart();
    ++m_queueVersion;
    emit queueStateChanged();
    emit tasksChanged();
}

void DownloadQueue::emitTasksProgressThrottled()
{
    constexpr qint64 kProgressThrottleMs = 100;
    if (!m_progressEmitTimer.isValid() || m_progressEmitTimer.elapsed() >= kProgressThrottleMs) {
        m_progressFlushTimer.stop();
        m_progressEmitPending = false;
        m_progressEmitTimer.restart();
        emit tasksChanged();
        return;
    }
    m_progressEmitPending = true;
    if (!m_progressFlushTimer.isActive()) {
        const int remaining = int(qMax<qint64>(1, kProgressThrottleMs - m_progressEmitTimer.elapsed()));
        m_progressFlushTimer.start(remaining);
    }
}

DownloadQueue::~DownloadQueue()
{
    for (Task &t : m_tasks) t.stop->store(true);
    persist();
}

QVariantList DownloadQueue::catalog() const
{
    if (m_catalogCache.isEmpty()) {
        for (const auto &c : Core::onlineCatalog())
            m_catalogCache << QVariantMap{{"id", c.id}, {"title", c.title}, {"cover", Covers::url({}, {c.id, c.title})}};
    }
    return m_catalogCache;
}

QVariantList DownloadQueue::tasks() const
{
    QVariantList out;
    for (const Task &t : m_tasks)
        out << QVariantMap{{"id", t.id}, {"title", t.title}, {"state", t.state}, {"step", t.step}, {"error", t.error},
                           {"done", double(t.done)}, {"total", double(t.total)},
                           {"progress", t.total ? double(t.done) / double(t.total) : -1.0}};
    return out;
}

int DownloadQueue::activeCount() const
{
    int n = 0;
    for (const Task &t : m_tasks) n += t.state == "queued" || t.state == "running";
    return n;
}

DownloadQueue::Task *DownloadQueue::find(const QString &id)
{
    for (Task &t : m_tasks) if (t.id == id) return &t;
    return nullptr;
}

bool DownloadQueue::isQueued(const QString &id) const
{
    for (const Task &t : m_tasks) if (t.id == id && (t.state == "queued" || t.state == "running" || t.state == "paused")) return true;
    return false;
}

QString DownloadQueue::enqueue(const QString &id)
{
    if (m_settings && !m_settings->onlineFeaturesEnabled()) return tr("Enable online features in Settings first");
    QString title;
    for (const auto &c : Core::onlineCatalog()) if (c.id == id) title = c.title;
    if (title.isEmpty()) return tr("Unknown catalog entry");
    if (Task *t = find(id)) {
        if (t->state == "queued" || t->state == "running") return {};
        t->state = "queued"; t->error.clear(); t->stop = std::make_shared<std::atomic_bool>(false); t->cancelRequested = false;
    } else {
        Task nt; nt.id = id; nt.title = title;
        m_tasks << nt;
    }
    persist();
    emitTasksChangedNow();
    pump();
    return {};
}

void DownloadQueue::pause(const QString &id)
{
    Task *t = find(id);
    if (!t) return;
    if (t->state == "running") t->stop->store(true);
    if (t->state == "queued" || t->state == "running") t->state = t->state == "running" ? "running" : "paused";
    if (t->state == "queued") t->state = "paused";
    t->cancelRequested = false;
    persist();
    emitTasksChangedNow();
}

void DownloadQueue::resume(const QString &id) { if (Task *t = find(id); t && (t->state == "paused" || t->state == "failed")) enqueue(id); }

void DownloadQueue::cancel(const QString &id)
{
    Task *t = find(id);
    if (!t) return;
    if (t->state == "running") { t->cancelRequested = true; t->stop->store(true); return; }
    m_tasks.removeIf([&](const Task &x) { return x.id == id; });
    persist();
    emitTasksChangedNow();
}

void DownloadQueue::clearFinished()
{
    m_tasks.removeIf([](const Task &t) { return t.state == "done" || t.state == "cancelled"; });
    persist();
    emitTasksChangedNow();
}

QString DownloadQueue::installedId(const QString &gameDir) const
{
    QFile f(gameDir + QStringLiteral("/.alicehub-online-v1"));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.read(63)).section('\n', 0, 0).trimmed();
}

void DownloadQueue::pump()
{
    if (m_running) return;
    Task *next = nullptr;
    for (Task &t : m_tasks) if (t.state == "queued") { next = &t; break; }
    if (!next) return;
    m_running = true;
    next->state = "running"; next->step.clear();
    emitTasksChangedNow();
    const QString id = next->id;
    auto stop = next->stop;
    QPointer<DownloadQueue> self(this);
    QObject *dispatcher = Async::dispatcherFor(this);
    struct R { Core::OnlinePlanInfo info; };
    runAsync(this, [self, dispatcher, id, stop] {
        R r;
        QElapsedTimer workerThrottle;
        QString lastStep;
        r.info = Core::onlineInstall(id, [stop] { return stop->load(); },
            [self, dispatcher, id, &workerThrottle, &lastStep](const QString &step, quint64 done, quint64 total) {
                constexpr qint64 kProgressThrottleMs = 100;
                const bool stepChanged = (step != lastStep);
                if (!stepChanged && workerThrottle.isValid() && workerThrottle.elapsed() < kProgressThrottleMs)
                    return;
                lastStep = step;
                workerThrottle.restart();
                Async::invokeOnGui(dispatcher, [self, id, step, done, total] {
                    if (!self) return;
                    if (Task *t = self->find(id)) {
                        t->step = step;
                        t->done = done;
                        t->total = total;
                        self->emitTasksProgressThrottled();
                    }
                });
            });
        return r;
    }, [this, id](const R &r) {
        m_running = false;
        if (Task *t = find(id)) {
            if (r.info.ok) { t->state = "done"; t->error.clear(); }
            else if (t->cancelRequested) t->state = "cancelled";
            else if (t->stop->load()) t->state = "paused";       // resumable: the core keeps its cache
            else { t->state = "failed"; t->error = r.info.error; }
        }
        persist();
        emitTasksChangedNow();
        if (r.info.ok) emit installed(r.info.game.engine, r.info.game.name);
        pump();
    }, stop);
}

void DownloadQueue::persist() const
{
    QJsonArray a;
    for (const Task &t : m_tasks)
        if (t.state != "done" && t.state != "cancelled")
            a << QJsonObject{{"id", t.id}, {"title", t.title}, {"state", t.state == "running" ? "queued" : t.state}};
    QSaveFile f(Paths::dataRoot() + QStringLiteral("/desktop-downloads.json"));
    if (f.open(QIODevice::WriteOnly)) { f.write(QJsonDocument(a).toJson()); f.commit(); }
}

void DownloadQueue::restore()
{
    QFile f(Paths::dataRoot() + QStringLiteral("/desktop-downloads.json"));
    if (!f.open(QIODevice::ReadOnly)) return;
    for (const auto &v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        Task t; t.id = o.value("id").toString(); t.title = o.value("title").toString();
        t.state = "paused";                       // never auto-start network work on launch
        if (!t.id.isEmpty()) m_tasks << t;
    }
}

// ================================================================ WebDavController
WebDavController::WebDavController(SecretStore *secrets, EngineLauncher *launcher, QObject *parent)
    : QObject(parent), m_secrets(secrets), m_launcher(launcher)
{
    reload();
}

WebDavController::~WebDavController()
{
    stop();
    releaseGameLock();
    releaseGlobalSyncLock();
}

void WebDavController::releaseGameLock()
{
    if (m_launcher && !m_lockedGamePath.isEmpty())
        m_launcher->releaseMutationLock(m_lockedGamePath);
    m_lockedGamePath.clear();
}

void WebDavController::releaseGlobalSyncLock()
{
    if (m_launcher && m_globalSyncLocked)
        m_launcher->releaseGlobalSyncLock();
    m_globalSyncLocked = false;
}

bool WebDavController::keyringAvailable() const { return m_secrets && m_secrets->available(); }

QString WebDavController::secretKey(const QVariantMap &cfg)
{
    return QStringLiteral("webdav:%1@%2").arg(cfg.value("username").toString(), cfg.value("serverUrl").toString());
}

QString WebDavController::sshKeySecretKey(const QVariantMap &cfg)
{
    return QStringLiteral("sync-sshkey:%1@%2").arg(cfg.value("username").toString(), cfg.value("serverUrl").toString());
}

QString WebDavController::password() const { return m_secrets ? m_secrets->read(secretKey(m_cfg)) : QString(); }
bool WebDavController::hasPassword() const { return !password().isEmpty(); }
QString WebDavController::sshKey() const { return m_secrets ? m_secrets->read(sshKeySecretKey(m_cfg)) : QString(); }
bool WebDavController::hasSshKey() const { return !sshKey().isEmpty(); }
QStringList WebDavController::supportedProtocols() const { return Core::supportedSyncProtocols(); }
QString WebDavController::normalizeUrl(const QString &protocol, const QString &rawUrl) const
{
    return Core::syncNormalizeUrl(protocol, rawUrl);
}

void WebDavController::reload()
{
    m_cfg = Core::webdavLoad(Paths::dataRoot());
    const QString legacy = m_cfg.take("legacyPassword").toString();
    if (!legacy.isEmpty() && m_secrets) {
        // Older hub builds stored the password in webdav.json: move it to the keyring and rewrite.
        m_secrets->write(secretKey(m_cfg), legacy);
        Core::webdavSave(Paths::dataRoot(), m_cfg);
    }
    emit changed();
}

QString WebDavController::save(const QVariantMap &in)
{
    QVariantMap cfg = m_cfg;
    for (auto it = in.begin(); it != in.end(); ++it) cfg[it.key()] = it.value();
    const QString protocol = cfg.value("protocol", QStringLiteral("webdav")).toString().trimmed().toLower();
    cfg["protocol"] = protocol.isEmpty() ? QStringLiteral("webdav") : protocol;
    const QString url = cfg.value("serverUrl").toString().trimmed();
    if (!url.isEmpty()) {
        const QString norm = Core::syncNormalizeUrl(cfg["protocol"].toString(), url);
        if (norm.isEmpty()) {
            if (cfg["protocol"].toString() == QLatin1String("smb"))
                return tr("Invalid SMB address (smb://host/share required)");
            if (cfg["protocol"].toString() == QLatin1String("sftp"))
                return tr("Invalid SFTP address (sftp://host[:port] required)");
            if (cfg["protocol"].toString() == QLatin1String("ftp"))
                return tr("Invalid FTP address (ftp://, ftpes://, or ftps:// required)");
            if (cfg["protocol"].toString() == QLatin1String("nfs"))
                return tr("Invalid NFS address (nfs://host/export required)");
            return tr("Invalid server URL (https:// or http:// required)");
        }
        cfg["serverUrl"] = norm;
    }
    const QString oldKey = secretKey(m_cfg), newKey = secretKey(cfg);
    if (oldKey != newKey && m_secrets) {
        const QString pw = m_secrets->read(oldKey);
        if (!pw.isEmpty()) { m_secrets->write(newKey, pw); m_secrets->remove(oldKey); }
    }
    const QString oldSsh = sshKeySecretKey(m_cfg), newSsh = sshKeySecretKey(cfg);
    if (oldSsh != newSsh && m_secrets) {
        const QString key = m_secrets->read(oldSsh);
        if (!key.isEmpty()) { m_secrets->write(newSsh, key); m_secrets->remove(oldSsh); }
    }
    if (!Core::webdavSave(Paths::dataRoot(), cfg)) return tr("Could not write save sync settings");
    m_cfg = cfg;
    emit changed();
    return {};
}

void WebDavController::setPassword(const QString &pw)
{
    if (!m_secrets) return;
    if (pw.isEmpty()) m_secrets->remove(secretKey(m_cfg));
    else m_secrets->write(secretKey(m_cfg), pw);
    emit changed();
}

void WebDavController::setSshKey(const QString &pem)
{
    if (!m_secrets) return;
    const QString trimmed = pem.trimmed();
    if (trimmed.isEmpty()) m_secrets->remove(sshKeySecretKey(m_cfg));
    else m_secrets->write(sshKeySecretKey(m_cfg), trimmed);
    emit changed();
}

QString WebDavController::importSshKeyFile(const QString &pathOrUrl)
{
    QString path = pathOrUrl.trimmed();
    if (path.startsWith(QStringLiteral("file://")))
        path = QUrl(path).toLocalFile();
    if (path.isEmpty())
        return tr("No key file selected");
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return tr("Could not read key file");
    constexpr qint64 kMaxSshKeyBytes = 8192;
    const QByteArray bytes = f.read(kMaxSshKeyBytes);
    if (bytes.isEmpty() || bytes.size() >= kMaxSshKeyBytes)
        return tr("Invalid or oversized SSH private key file");
    const QString pem = QString::fromUtf8(bytes).trimmed();
    if (!pem.contains(QStringLiteral("PRIVATE KEY")))
        return tr("File does not look like a PEM/OpenSSH private key");
    setSshKey(pem);
    return {};
}

void WebDavController::test()
{
    if (m_busy) return;
    m_busy = true; m_status = tr("Testing…"); emit changed();
    const QVariantMap cfg = m_cfg; const QString pw = password(); const QString key = sshKey();
    struct R { bool ok; QString error; };
    runAsync(this, [cfg, pw, key] { R r; r.ok = Core::webdavTest(cfg, pw, &r.error, key); return r; }, [this](const R &r) {
        m_busy = false;
        m_status = r.ok ? tr("Connection OK") : (r.error.isEmpty() ? tr("Connection failed") : r.error);
        emit changed();
        emit finished(r.ok, m_status);
    });
}

void WebDavController::syncNow(bool uploadOnly)
{
    if (m_busy) return;
    if (m_launcher) {
        if (!m_launcher->acquireGlobalSyncLock()) {
            m_status = tr("Close running games and wait for save operations to finish first.");
            emit changed();
            emit finished(false, m_status);
            return;
        }
        m_globalSyncLocked = true;
    }
    auto stopFlag = std::make_shared<std::atomic_bool>(false);
    m_stop = stopFlag;
    m_busy = true; m_status = tr("Syncing…"); emit changed();
    const QVariantMap cfg = m_cfg; const QString pw = password(); const QString key = sshKey(); const QString root = Paths::dataRoot();
    runAsync(this, [cfg, pw, key, root, uploadOnly, stopFlag] { return Core::webdavSyncAll(root, cfg, pw, uploadOnly, stopFlag.get(), key); },
        [this](const Core::WebDavResult &r) {
            releaseGlobalSyncLock();
            m_busy = false;
            m_status = r.ok ? tr("Synced: %1 pulled, %2 pushed, %3 conflicts, %4 skipped").arg(r.pulled).arg(r.pushed).arg(r.conflicts).arg(r.skipped)
                            : (r.error.isEmpty() ? tr("Sync failed") : r.error);
            if (r.ok) { m_cfg["lastSyncTime"] = QDateTime::currentSecsSinceEpoch(); Core::webdavSave(Paths::dataRoot(), m_cfg); }
            emit changed();
            emit conflictsChanged();
            emit finished(r.ok, m_status);
        }, stopFlag);
}

bool WebDavController::autoSyncActive() const
{
    return m_cfg.value("enabled").toBool() && m_cfg.value("autoSync").toBool() && !m_cfg.value("serverUrl").toString().isEmpty();
}

QString WebDavController::gameKey(int engine, const QString &name) const { return Core::webdavGameKey(Paths::dataRoot(), engine, name); }

bool WebDavController::gameSelected(int engine, const QString &name) const
{
    if (m_cfg.value("syncAllGames", true).toBool()) return true;
    return m_cfg.value("selectedGames").toStringList().contains(gameKey(engine, name));
}

QString WebDavController::setGameSelected(int engine, const QString &name, bool selected)
{
    const QString key = gameKey(engine, name);
    if (key.isEmpty()) return tr("Cannot derive the save key for this game");
    QVariantMap cfg = m_cfg;
    QStringList sel = cfg.value("selectedGames").toStringList();
    sel.removeAll(key);
    if (selected) sel << key;
    cfg["selectedGames"] = sel;
    if (selected || !sel.isEmpty()) cfg["syncAllGames"] = false;
    return save(cfg);
}

QVariantList WebDavController::conflicts(int engine, const QString &name) const
{
    QVariantList out;
    for (const auto &c : Core::webdavListConflicts(Paths::dataRoot(), m_cfg, engine, name)) {
        out << QVariantMap{
            {"relPath", c.relPath},
            {"conflictCopy", c.conflictCopy},
            {"localHash", c.localHash},
            {"remoteHash", c.remoteHash},
            {"localSize", c.localSize},
            {"cloudSize", c.cloudSize},
        };
    }
    return out;
}

bool WebDavController::resolveConflict(int engine, const QString &name, const QString &relPath, bool keepCloud)
{
    if (m_busy || relPath.isEmpty()) return false;
    const QString root = Paths::dataRoot();
    if (m_launcher) {
        const CoreGame g = Core::describe(root, engine, name);
        if (!g.path.isEmpty()) {
            if (!m_launcher->acquireMutationLock(g.path)) {
                m_status = tr("Close the running game first.");
                emit changed();
                emit finished(false, m_status);
                return false;
            }
            m_lockedGamePath = g.path;
        }
    }
    auto stopFlag = std::make_shared<std::atomic_bool>(false);
    m_stop = stopFlag;
    m_busy = true;
    m_status = keepCloud ? tr("Applying cloud save…") : tr("Uploading local save…");
    emit changed();
    const QVariantMap cfg = m_cfg;
    const QString pw = password();
    const QString key = sshKey();
    struct R { bool ok = false; QString error; };
    runAsync(this, [root, cfg, pw, key, engine, name, relPath, keepCloud, stopFlag] {
        R r;
        r.ok = Core::webdavResolveConflict(root, cfg, pw, engine, name, relPath, keepCloud, &r.error, stopFlag.get(), key);
        return r;
    }, [this, relPath, keepCloud](const R &r) {
        releaseGameLock();
        m_busy = false;
        if (r.ok) {
            m_status = keepCloud
                ? tr("Kept cloud version for %1 (previous saves backed up)").arg(relPath)
                : tr("Kept local version for %1 and updated cloud").arg(relPath);
        } else {
            m_status = r.error.isEmpty() ? tr("Could not resolve conflict") : r.error;
        }
        emit changed();
        emit conflictsChanged();
        emit finished(r.ok, m_status);
    }, stopFlag);
    return true;
}

void WebDavController::syncGame(int engine, const QString &name, bool uploadOnly, SyncDone done)
{
    const QVariantMap cfg = m_cfg; const QString pw = password(); const QString key = sshKey(); const QString root = Paths::dataRoot();
    const QString protoLabel = cfg.value("protocol", QStringLiteral("webdav")).toString().toUpper();
    auto stop = std::make_shared<std::atomic_bool>(false);
    struct R { Core::WebDavResult r; bool skipped = true; };
    runAsync(this, [cfg, pw, key, root, engine, name, uploadOnly, stop] {
            R out; out.r = Core::webdavSyncGame(root, cfg, pw, engine, name, uploadOnly, &out.skipped, stop.get(), key); return out; },
        [this, done, name, protoLabel](const R &o) {
            QString msg;
            if (!o.skipped) {
                msg = o.r.ok ? tr("%1: %2 %3 pulled, %4 pushed, %5 conflicts").arg(name, protoLabel).arg(o.r.pulled).arg(o.r.pushed).arg(o.r.conflicts)
                             : tr("%1: %2 sync failed: %3").arg(name, protoLabel, o.r.error);
                m_status = msg;
                if (o.r.ok) { m_cfg["lastSyncTime"] = QDateTime::currentSecsSinceEpoch(); Core::webdavSave(Paths::dataRoot(), m_cfg); }
                emit changed();
                emit conflictsChanged();
            }
            if (done) done(o.r.ok, msg);
        }, stop);
}

// ================================================================ UpdateChecker
UpdateChecker::UpdateChecker(AppSettings *settings, QObject *parent)
    : QObject(parent),
      m_settings(settings),
      m_api(Core::updateApi()),
      m_mirrorUrl(QStringLiteral("https://store.000.moe/linux-flatpak/latest.json")) {}

QString UpdateChecker::currentCommit() const { return QStringLiteral(ALICEHUB_GIT_COMMIT_STR); }

void UpdateChecker::finish(const QString &status)
{
    m_checking = false;
    m_status = status;
    emit changed();
}

// ALICEHUB_ASSUME_UNSANDBOXED is a test hook: CI runs the unit tests inside the Flatpak SDK, where /.flatpak-info exists.
bool UpdateChecker::sandboxed()
{
    if (qEnvironmentVariableIsSet("ALICEHUB_ASSUME_UNSANDBOXED")) return false;
    return QFileInfo::exists(QStringLiteral("/.flatpak-info")) || qEnvironmentVariableIsSet("SNAP");
}
bool UpdateChecker::canDownload() const
{
    return !sandboxed() && m_release.ok && !m_release.url.isEmpty() && m_release.sha256.size() == 64;
}

void UpdateChecker::downloadUpdate(const QString &targetDir)
{
    if (m_downloading) return;
    if (!canDownload()) {
        if (sandboxed())
            m_status = tr("Download the new .flatpak bundle from the release page and install it with flatpak install --user.");
        else if (m_release.ok && !m_release.url.isEmpty() && m_release.sha256.size() != 64)
            m_status = tr("The release has no SHA-256 checksum; download it manually.");
        else
            m_status = tr("No downloadable release");
        emit changed();
        return;
    }
    QString dir = targetDir;
    if (dir.isEmpty()) dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty()) dir = QDir::homePath();
    QDir().mkpath(dir);
    const QString name = QStringLiteral("AliceHub-%1-").arg(m_release.tag.left(12)) + Core::linuxAssetSuffix();
    auto file = std::make_shared<QSaveFile>(dir + '/' + name);
    if (!file->open(QIODevice::WriteOnly)) {
        m_status = file->errorString();
        emit changed();
        return;
    }
    m_downloading = true; m_progress = 0; m_downloaded.clear(); m_status = tr("Downloading %1…").arg(m_release.tag.left(7)); emit changed();
    QNetworkRequest req{QUrl(m_release.url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AliceHub-Linux-Desktop"));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *rep = m_net.get(req);
    auto hash = std::make_shared<QCryptographicHash>(QCryptographicHash::Sha256);
    auto head = std::make_shared<QByteArray>();
    connect(rep, &QNetworkReply::readyRead, this, [rep, file, hash, head] {
        const QByteArray d = rep->readAll();
        if (head->size() < 64) head->append(d.left(64 - head->size()));
        hash->addData(d);
        file->write(d);
    });
    connect(rep, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        const quint64 t = total > 0 ? quint64(total) : m_release.size;
        m_progress = t ? double(got) / double(t) : 0;
        emit changed();
    });
    connect(rep, &QNetworkReply::finished, this, [this, rep, file, hash, head] {
        rep->deleteLater();
        m_downloading = false;
        const qint64 size = file->size();
        QString err;
        if (rep->error() != QNetworkReply::NoError) err = rep->errorString();
        else if (m_release.size && quint64(size) != m_release.size) err = tr("Size mismatch");
        else if (QString::fromLatin1(hash->result().toHex()) != m_release.sha256.toLower()) err = tr("SHA-256 mismatch");
        else if (Core::looksLikeHtml(*head)) err = tr("Not a Flatpak bundle");
        if (!err.isEmpty()) { file->cancelWriting(); m_status = err; emit changed(); return; }
        if (!file->commit()) { m_status = file->errorString(); emit changed(); return; }
        m_downloaded = file->fileName();
        m_progress = 1;
        m_status = tr("Downloaded and verified: %1 (install: flatpak install --user %1)").arg(QFileInfo(m_downloaded).fileName());
        emit changed();
    });
}

void UpdateChecker::checkMirrorFallback(const QString &fallbackError)
{
    if (m_mirrorUrl.isEmpty()) {
        finish(fallbackError);
        return;
    }
    QNetworkRequest mreq{QUrl(m_mirrorUrl)};
    mreq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AliceHub-Linux-Desktop"));
    mreq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *mrep = m_net.get(mreq);
    connect(mrep, &QNetworkReply::finished, this, [this, mrep, fallbackError] {
        mrep->deleteLater();
        if (mrep->error() != QNetworkReply::NoError) { finish(fallbackError); return; }
        const Core::Release mr = Core::parseLinuxMirror(mrep->readAll());
        if (!mr.ok) { finish(fallbackError); return; }
        m_tag = mr.tag;
        m_release = mr;
        m_url = QStringLiteral("https://github.com/TomorrowX6/AliceHub/releases/tag/") + mr.tag;
        const QString commit = currentCommit();
        if (!Core::validCommit(commit)) {
            m_available = false;
            finish(tr("Latest release: %1 (development build)").arg(mr.tag.left(7)));
            return;
        }
        if (commit.startsWith(mr.tag) || mr.tag.startsWith(commit)) {
            finish(tr("Up to date"));
            return;
        }
        m_available = Core::mirrorIsNewer(mr, commit, qint64(ALICEHUB_GIT_EPOCH));
        finish(m_available ? tr("Update available: %1").arg(m_tag.left(7)) : tr("Up to date"));
    });
}

void UpdateChecker::compareWithCurrent()
{
    const QString commit = currentCommit();
    if (!Core::validCommit(commit)) {
        m_available = false;
        finish(tr("Latest release: %1 (development build)").arg(m_release.tag.left(7)));
        return;
    }
    if (commit.startsWith(m_release.tag) || m_release.tag.startsWith(commit)) {
        finish(tr("Up to date"));
        return;
    }
    const QString cmp = Core::compareUrl(commit, m_release.tag);
    if (cmp.isEmpty()) { finish(tr("Up to date")); return; }
    QNetworkRequest c{QUrl(cmp)};
    c.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AliceHub-Linux-Desktop"));
    QNetworkReply *r2 = m_net.get(c);
    connect(r2, &QNetworkReply::finished, this, [this, r2, commit] {
        r2->deleteLater();
        if (r2->error() != QNetworkReply::NoError) {
            if (m_release.published > 0) {
                m_available = Core::mirrorIsNewer(m_release, commit, qint64(ALICEHUB_GIT_EPOCH));
                finish(m_available ? tr("Update available: %1").arg(m_tag.left(7)) : tr("Up to date"));
                return;
            }
            finish(r2->errorString());
            return;
        }
        m_available = Core::isBehind(r2->readAll());
        finish(m_available ? tr("Update available: %1").arg(m_tag.left(7)) : tr("Up to date"));
    });
}

void UpdateChecker::check()
{
    if (m_checking) return;
    if (m_settings && !m_settings->onlineFeaturesEnabled()) { finish(tr("Online features are disabled")); return; }
    m_checking = true; m_available = false; m_status = tr("Checking…"); emit changed();
    QNetworkRequest req(QUrl(m_api + QStringLiteral("/releases/latest")));
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AliceHub-Linux-Desktop"));
    req.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply *rep = m_net.get(req);
    connect(rep, &QNetworkReply::finished, this, [this, rep] {
        rep->deleteLater();
        if (rep->error() != QNetworkReply::NoError) { checkMirrorFallback(rep->errorString()); return; }
        const Core::Release rel = Core::parseGithubRelease(rep->readAll(), Core::linuxAssetSuffix());
        if (!rel.ok) { checkMirrorFallback(tr("Unexpected release format")); return; }
        m_tag = rel.tag;
        m_release = rel;
        m_url = QStringLiteral("https://github.com/TomorrowX6/AliceHub/releases/tag/") + rel.tag;
        if (m_release.sha256.size() != 64 && !m_mirrorUrl.isEmpty()) {
            QNetworkRequest mreq{QUrl(m_mirrorUrl)};
            mreq.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AliceHub-Linux-Desktop"));
            mreq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            QNetworkReply *mrep = m_net.get(mreq);
            connect(mrep, &QNetworkReply::finished, this, [this, mrep] {
                mrep->deleteLater();
                if (mrep->error() == QNetworkReply::NoError) {
                    const Core::Release mr = Core::parseLinuxMirror(mrep->readAll());
                    if (mr.ok && (mr.tag == m_release.tag || mr.tag.startsWith(m_release.tag) || m_release.tag.startsWith(mr.tag))) {
                        if (m_release.url.isEmpty() && !mr.url.isEmpty()) {
                            m_release.url = mr.url;
                            if (mr.size > 0) m_release.size = mr.size;
                            if (mr.sha256.size() == 64) m_release.sha256 = mr.sha256;
                        } else if (mr.sha256.size() == 64 && (m_release.size == 0 || mr.size == 0 || mr.size == m_release.size)) {
                            m_release.sha256 = mr.sha256;
                            if (m_release.size == 0 && mr.size > 0) m_release.size = mr.size;
                        }
                        if (m_release.fallbackUrl.isEmpty() && !mr.fallbackUrl.isEmpty())
                            m_release.fallbackUrl = mr.fallbackUrl;
                        if (m_release.published == 0 && mr.published > 0)
                            m_release.published = mr.published;
                    }
                }
                compareWithCurrent();
            });
            return;
        }
        compareWithCurrent();
    });
}
