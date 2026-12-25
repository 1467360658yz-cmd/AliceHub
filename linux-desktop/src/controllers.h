#pragma once
#include "corebridge.h"
#include <functional>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>

class AppSettings;
class EngineLauncher;
class SecretStore;

// ---------------------------------------------------------------- import
class ImportController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString label READ label NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)   // 0..1, <0 = indeterminate
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)
public:
    using QObject::QObject;
    ~ImportController() override;
    bool busy() const { return m_busy; }
    QString label() const { return m_label; }
    double progress() const { return m_progress; }
    QString lastError() const { return m_error; }
    // Copy / extract a folder, zip / 7z / rar, iso / mdf or PC-98 image (hub_local_import).
    Q_INVOKABLE bool importPath(const QString &pathOrUrl);
    // Register an external folder in place via a symlink (engine auto-detected).
    Q_INVOKABLE QString linkFolder(const QString &pathOrUrl);
    Q_INVOKABLE int detectEngine(const QString &pathOrUrl) const;
    Q_INVOKABLE void cancel() { if (m_cancel) m_cancel->store(true); }
signals:
    void changed();
    void imported(int engine, const QString &name);
    void failed(const QString &error);
private:
    bool m_busy = false;
    QString m_label, m_error;
    double m_progress = -1;
    std::shared_ptr<std::atomic_bool> m_cancel = std::make_shared<std::atomic_bool>(false);
};

// ---------------------------------------------------------------- saves
class SaveController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool allCgAvailable READ allCgAvailable NOTIFY allCgChanged)
    Q_PROPERTY(int allCgFileCount READ allCgFileCount NOTIFY allCgChanged)
    Q_PROPERTY(qint64 allCgSizeBytes READ allCgSizeBytes NOTIFY allCgChanged)
    Q_PROPERTY(QString allCgSource READ allCgSource NOTIFY allCgChanged)
    Q_PROPERTY(bool allCgBusy READ allCgBusy NOTIFY allCgChanged)
public:
    explicit SaveController(AppSettings *settings = nullptr, EngineLauncher *launcher = nullptr, QObject *parent = nullptr);
    ~SaveController() override;
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    bool allCgAvailable() const { return m_allCgAvailable; }
    int allCgFileCount() const { return m_allCgFileCount; }
    qint64 allCgSizeBytes() const { return m_allCgSizeBytes; }
    QString allCgSource() const { return m_allCgSource; }
    bool allCgBusy() const { return m_allCgBusy; }
    // op: prepare | import | export | exportPc | backup | restore | sync
    Q_INVOKABLE bool run(int engine, const QString &name, const QString &op);
    Q_INVOKABLE QString managerDir(int engine, const QString &name) const;
    Q_INVOKABLE QVariantList saveFiles(const QString &saveDir) const;   // files in the live save folder
    Q_INVOKABLE QVariantList backupDirs(int engine, const QString &name) const;
    Q_INVOKABLE bool restoreBackup(int engine, const QString &name, const QString &backupName);
    Q_INVOKABLE bool deleteBackup(int engine, const QString &name, const QString &backupName);
    // Copy user-picked files/folders into <manager>/Import and run the core IMPORT step.
    Q_INVOKABLE bool importFiles(int engine, const QString &name, const QStringList &urls);
    // Online All-CG saves (strictly gated on onlineFeaturesEnabled / hub_online_access_enabled).
    Q_INVOKABLE void probeAllCgSaves(const QString &engine, const QString &name);
    Q_INVOKABLE void installAllCgSaves(const QString &engine, const QString &name);
signals:
    void changed();
    void allCgChanged();
    void finished(const QString &op, bool ok, const QString &message);
private:
    bool onlineAllowed() const;
    void clearAllCg();
    void releaseGameLock();
    AppSettings *m_settings = nullptr;
    QPointer<EngineLauncher> m_launcher;
    QString m_lockedGamePath;
    bool m_busy = false;
    QString m_status;
    bool m_allCgAvailable = false;
    int m_allCgFileCount = 0;
    qint64 m_allCgSizeBytes = 0;
    QString m_allCgSource;
    bool m_allCgBusy = false;
    bool m_lastOnlineEnabled = false;
    quint64 m_allCgProbeGen = 0;
    QString m_activeEngine, m_activeName;
};

// ---------------------------------------------------------------- per-game tools
class GameTools : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
public:
    explicit GameTools(AppSettings *settings = nullptr, EngineLauncher *launcher = nullptr, QObject *parent = nullptr);
    ~GameTools() override;
    bool busy() const { return m_busy; }
    Q_INVOKABLE QStringList bootEntries(const QString &gameDir) const;
    Q_INVOKABLE QString bootEntry(const QString &gameDir) const;
    Q_INVOKABLE bool setBootEntry(const QString &gameDir, const QString &entry);
    Q_INVOKABLE int encoding(const QString &gameDir) const;
    Q_INVOKABLE bool setEncoding(const QString &gameDir, int encoding);
    Q_INVOKABLE QVariantMap upscalerConfig(const QString &gameDir) const;
    Q_INVOKABLE QVariantMap upscalerDefaults(int mode) const;
    Q_INVOKABLE bool setUpscalerConfig(const QString &gameDir, const QVariantMap &cfg);
    Q_INVOKABLE QVariantMap uiScale(const QString &instanceId) const;
    Q_INVOKABLE bool setUiScale(const QString &instanceId, int fontScale, int scrollbarScale, int engine = -1);
    Q_INVOKABLE QVariantMap mods(const QString &gameDir, int engine) const;
    Q_INVOKABLE QVariantList officialStoreLinks(const QString &gameId,
                                                const QString &installDir = QString(),
                                                int engine = -1,
                                                const QString &uiLang = QString()) const;
    Q_INVOKABLE QString suggestInstance(int engine, const QString &name) const;
    Q_INVOKABLE bool copyInstance(int engine, const QString &name, const QString &newName);
    Q_INVOKABLE QString deleteInstance(int engine, const QString &name, bool deleteSaves);
    static QString instanceMessage(int code);
signals:
    void changed();
    void instanceCopied(int engine, const QString &name, bool ok, const QString &message);
    void libraryChanged();
private:
    void releaseGameLock();
    AppSettings *m_settings = nullptr;
    QPointer<EngineLauncher> m_launcher;
    QString m_lockedGamePath;
    bool m_busy = false;
    std::shared_ptr<std::atomic_bool> m_cancel = std::make_shared<std::atomic_bool>(false);
};

// ---------------------------------------------------------------- downloads / store
class DownloadQueue : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList tasks READ tasks NOTIFY tasksChanged)
    Q_PROPERTY(int activeCount READ activeCount NOTIFY queueStateChanged)
    Q_PROPERTY(int queueVersion READ queueVersion NOTIFY queueStateChanged)
    Q_PROPERTY(QVariantList catalog READ catalog CONSTANT)
public:
    explicit DownloadQueue(AppSettings *settings, QObject *parent = nullptr);
    ~DownloadQueue() override;
    QVariantList tasks() const;
    int activeCount() const;
    int queueVersion() const { return m_queueVersion; }
    QVariantList catalog() const;
    Q_INVOKABLE QString enqueue(const QString &id);   // returns error text or empty
    Q_INVOKABLE void pause(const QString &id);
    Q_INVOKABLE void resume(const QString &id);
    Q_INVOKABLE void cancel(const QString &id);
    Q_INVOKABLE void clearFinished();
    Q_INVOKABLE bool isQueued(const QString &id) const;
    Q_INVOKABLE QString installedId(const QString &gameDir) const;   // reads .alicehub-online-v1
signals:
    void tasksChanged();
    void queueStateChanged();
    void installed(int engine, const QString &name);
private:
    struct Task {
        QString id, title, state = "queued", step, error;   // queued|running|paused|done|failed|cancelled
        quint64 done = 0, total = 0;
        std::shared_ptr<std::atomic_bool> stop = std::make_shared<std::atomic_bool>(false);
        bool cancelRequested = false;
    };
    void emitTasksChangedNow();
    void emitTasksProgressThrottled();
    void pump();
    void persist() const;
    void restore();
    Task *find(const QString &id);
    AppSettings *m_settings;
    QList<Task> m_tasks;
    mutable QVariantList m_catalogCache;
    QElapsedTimer m_progressEmitTimer;
    QTimer m_progressFlushTimer;
    int m_queueVersion = 0;
    bool m_running = false;
    bool m_progressEmitPending = false;
};

// ---------------------------------------------------------------- Cloud Save Sync (WebDAV/SMB/SFTP/FTP/NFS)
class WebDavController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap config READ config NOTIFY changed)
    Q_PROPERTY(bool hasPassword READ hasPassword NOTIFY changed)
    Q_PROPERTY(bool hasSshKey READ hasSshKey NOTIFY changed)
    Q_PROPERTY(QStringList supportedProtocols READ supportedProtocols CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool keyringAvailable READ keyringAvailable CONSTANT)
public:
    WebDavController(SecretStore *secrets, EngineLauncher *launcher = nullptr, QObject *parent = nullptr);
    ~WebDavController() override;
    QVariantMap config() const { return m_cfg; }
    bool hasPassword() const;
    bool hasSshKey() const;
    QStringList supportedProtocols() const;
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    bool keyringAvailable() const;
    Q_INVOKABLE void reload();
    Q_INVOKABLE QString save(const QVariantMap &cfg);          // returns error or empty
    Q_INVOKABLE void setPassword(const QString &password);
    Q_INVOKABLE void setSshKey(const QString &pem);
    Q_INVOKABLE QString importSshKeyFile(const QString &pathOrUrl);
    Q_INVOKABLE QString normalizeUrl(const QString &protocol, const QString &rawUrl) const;
    Q_INVOKABLE void test();
    Q_INVOKABLE void syncNow(bool uploadOnly = false);
    Q_INVOKABLE void stop() { if (m_stop) m_stop->store(true); }
    static QString secretKey(const QVariantMap &cfg);
    static QString sshKeySecretKey(const QVariantMap &cfg);
    // Automatic per-game sync around launches (hub_webdav_sync_before_launch / exit upload).
    Q_INVOKABLE bool autoSyncActive() const;
    Q_INVOKABLE QString gameKey(int engine, const QString &name) const;
    Q_INVOKABLE bool gameSelected(int engine, const QString &name) const;
    Q_INVOKABLE QString setGameSelected(int engine, const QString &name, bool selected);
    Q_INVOKABLE QVariantList conflicts(int engine, const QString &name) const;
    Q_INVOKABLE bool resolveConflict(int engine, const QString &name, const QString &relPath, bool keepCloud);
    using SyncDone = std::function<void(bool ok, const QString &message)>;
    void syncGame(int engine, const QString &name, bool uploadOnly, SyncDone done);
signals:
    void changed();
    void conflictsChanged();
    void finished(bool ok, const QString &message);
private:
    QString password() const;
    QString sshKey() const;
    void releaseGameLock();
    void releaseGlobalSyncLock();
    SecretStore *m_secrets;
    EngineLauncher *m_launcher = nullptr;
    QString m_lockedGamePath;
    bool m_globalSyncLocked = false;
    QVariantMap m_cfg;
    bool m_busy = false;
    QString m_status;
    std::shared_ptr<std::atomic_bool> m_stop = std::make_shared<std::atomic_bool>(false);
};

// ---------------------------------------------------------------- update check
class UpdateChecker : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY changed)
    Q_PROPERTY(QString latestTag READ latestTag NOTIFY changed)
    Q_PROPERTY(QString releaseUrl READ releaseUrl NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString currentCommit READ currentCommit CONSTANT)
    Q_PROPERTY(bool canDownload READ canDownload NOTIFY changed)          // false inside Flatpak / distro packages
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY changed)
    Q_PROPERTY(QString downloadedPath READ downloadedPath NOTIFY changed)
public:
    explicit UpdateChecker(AppSettings *settings, QObject *parent = nullptr);
    bool canDownload() const;
    bool downloading() const { return m_downloading; }
    double downloadProgress() const { return m_progress; }
    QString downloadedPath() const { return m_downloaded; }
    // Downloads the release's Linux Flatpak bundle (AliceHub-<sha>-linux-x86_64.flatpak), verifies
    // size + SHA-256, and leaves it for "flatpak install --user <file>". Never touches the
    // Steam Deck AppImage asset of the same release.
    Q_INVOKABLE void downloadUpdate(const QString &targetDir = QString());
    static bool sandboxed();
    void setRelease(const Core::Release &r) { m_release = r; }   // tests
    bool checking() const { return m_checking; }
    bool updateAvailable() const { return m_available; }
    QString latestTag() const { return m_tag; }
    QString releaseUrl() const { return m_url; }
    QString status() const { return m_status; }
    QString currentCommit() const;
    Q_INVOKABLE void check();
    void setApiBase(const QString &base) { m_api = base; }   // tests
    void setMirrorUrl(const QString &url) { m_mirrorUrl = url; }   // tests
signals:
    void changed();
private:
    void finish(const QString &status);
    void checkMirrorFallback(const QString &fallbackError);
    void compareWithCurrent();
    AppSettings *m_settings;
    QNetworkAccessManager m_net;
    QString m_api, m_mirrorUrl, m_tag, m_url, m_status, m_downloaded;
    bool m_checking = false, m_available = false, m_downloading = false;
    double m_progress = 0;
    Core::Release m_release;
};
