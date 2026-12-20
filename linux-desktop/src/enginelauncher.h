#pragma once
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QVariantMap>

class AppSettings;
class RuntimeSession;
class TranslationManager;
class TranslationSession;
class WebDavController;
struct LaunchRequest;

// Launches the engines (xsystem4 / xsystem35 / system3) as independent child processes using the
// plan from Launch::plan() — the same argv/env contract as hub_launch_game() (platform_linux.c) —
// plus the desktop-client extras the Windows launcher exports: runtime-control mailbox,
// per-game speed / lock defaults, performance telemetry, translation socket, display/audio
// overrides and automatic WebDAV sync before launch / after exit.
class EngineLauncher : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList running READ running NOTIFY runningChanged)
    Q_PROPERTY(QVariantList sessions READ sessions NOTIFY runningChanged)       // RuntimeSession objects
    Q_PROPERTY(QStringList syncing READ syncing NOTIFY runningChanged)          // game dirs waiting for WebDAV
    Q_PROPERTY(QStringList locked READ locked NOTIFY runningChanged)            // game dirs with active save mutations
    Q_PROPERTY(bool privacyActive READ privacyActive NOTIFY privacyChanged)
    Q_PROPERTY(QObject *settings READ settingsObject CONSTANT)
public:
    explicit EngineLauncher(AppSettings *s, QObject *parent = nullptr);
    ~EngineLauncher() override;
    void setTranslation(TranslationManager *t) { m_translation = t; }
    void setWebDav(WebDavController *w) { m_webdav = w; }
    QStringList running() const { return m_runs.keys(); }
    QVariantList sessions() const;
    QStringList syncing() const { return m_syncing; }
    QStringList locked() const { return m_locked; }
    bool privacyActive() const { return m_privacy; }
    QObject *settingsObject() const;
    Q_INVOKABLE bool isRunning(const QString &gamePath) const { return m_runs.contains(gamePath); }
    Q_INVOKABLE bool isSyncing(const QString &gamePath) const { return m_globalSyncLock || m_syncing.contains(gamePath); }
    Q_INVOKABLE bool isLocked(const QString &gamePath) const { return m_globalSyncLock || m_locked.contains(gamePath); }
    bool acquireMutationLock(const QString &gamePath);
    void releaseMutationLock(const QString &gamePath);
    bool acquireGlobalSyncLock();
    void releaseGlobalSyncLock();
    Q_INVOKABLE QObject *session(const QString &gamePath) const;
    Q_INVOKABLE bool engineAvailable(int engine) const;
    Q_INVOKABLE QString enginePath(int engine) const;
    Q_INVOKABLE QString launch(int engine, const QString &name);       // empty string = started (or syncing first)
    Q_INVOKABLE QVariantMap preview(int engine, const QString &name);  // dry-run plan for the UI / diagnostics
    Q_INVOKABLE void stop(const QString &gamePath);
    Q_INVOKABLE void stopAll();
    Q_INVOKABLE void openFolder(const QString &path);
    Q_INVOKABLE void setPrivacy(bool hidden);                          // hide + pause / restore all games
    Q_INVOKABLE void togglePrivacy() { setPrivacy(!m_privacy); }
    LaunchRequest request(int engine, const QString &name) const;
    QProcess *process(const QString &gamePath) const;
    RuntimeSession *runtimeSession(const QString &gamePath) const;
    QString engineLogPath() const;
signals:
    void runningChanged();
    void privacyChanged();
    void gameStarted(const QString &title);
    void gameFinished(const QString &title, int exitCode, bool crashed, const QString &error);
    void syncMessage(const QString &message);
private:
    QString start(int engine, const QString &name);
    struct Run { QProcess *proc = nullptr; RuntimeSession *session = nullptr; QPointer<TranslationSession> translation; QString ipcDir; QString logPath; };
    AppSettings *m_settings;
    TranslationManager *m_translation = nullptr;
    WebDavController *m_webdav = nullptr;
    QHash<QString, Run> m_runs;
    QSet<QString> m_stoppingKeys;
    QStringList m_syncing;
    QStringList m_locked;
    QString m_lastEngineLogPath;
    bool m_privacy = false;
    bool m_globalSyncLock = false;
};
