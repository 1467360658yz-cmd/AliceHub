#pragma once
// Runtime controls ("modifier") for running games. Talks to the engines through the same
// session-local file mailbox as the Windows / macOS clients (cmake/windows/game_modifier_win32.c,
// ported to POSIX in cmake/linux/game_modifier_posix.c): the launcher writes
// modifier-request.json {id, op, expires, ...} into $ALICEHUB_RUNTIME_IPC_DIR and the engine
// answers in modifier-response.json. All VM changes go through the engines' queued modifier API.
#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

namespace Runtime {
QString ipcRoot();                                  // $XDG_RUNTIME_DIR/alicehub (0700)
QString createIpcDir();                             // fresh per-launch 0700 directory
struct FontAdjustment {
    int fontSizePercent = 100;
    int letterSpacingPercent = 100;
    int lineSpacingPercent = 100;
    bool overflowGuard = true;
};

struct Prefs {
    int speed = 100;
    int system35Locks = 0;
    int system3Locks = 0;
    int fontScale = 100;
    int letterSpacing = 100;
    int lineSpacing = 100;
    bool overflowGuard = true;
    int scrollbarScale = 100;
    int mixerMaster = 100;
    int mixerBgm = 100;
    int mixerSe = 100;
    int mixerVoice = 100;
    int mixerMuteMask = 0;
    QVariantMap fontAdjustments;
    QStringList sectionOrder;
};
QString computeFontId(const QString &fontPath);
FontAdjustment effectiveFontAdjustment(const Prefs &prefs, const QString &fontId);
QStringList defaultMenuSectionOrder();
QStringList normalizeMenuSectionOrder(const QStringList &raw);
int clampSpacingPercent(int percent);               // 50..200
QString prefsPath(const QString &root, const QString &instanceId);
Prefs loadPrefs(const QString &root, const QString &instanceId);
bool savePrefs(const QString &root, const QString &instanceId, const Prefs &p);
int clampSpeed(int speed);                          // 50..500, as RuntimeControlPreferences.cs
int clampFontScale(int percent);                    // 75..160
int clampScrollbarScale(int percent);               // 75..300
int clampMixerMaster(int percent);                  // 0..150
int clampMixerChannel(int percent);                 // 0..200
int clampMixerMuteMask(int mask);                   // 0..0x0f
bool isDefaultAudioMixer(int master, int bgm, int se, int voice, int muteMask);
QString formatAudioMixerEnv(int master, int bgm, int se, int voice, int muteMask);
bool syncSystem4UiScale(const QString &root, const QString &gameKey, int fontScale, int scrollbarScale);
QString sanitizeScreenshotTitle(const QString &title);
QString screenshotExtension(int engine);            // .png for all engines (system4, system35, system3)
QString screenshotDirectory(const QString &dataRoot, const QString &preferredPicturesDir = QString());
QString screenshotOutputPath(const QString &title, int engine, const QString &dataRoot,
                             const QString &preferredPicturesDir = QString(),
                             const QDateTime &timestamp = QDateTime());
}

// Modifier presets (locks, quick actions, resource / character fields) generated from
// windows/AliceHub.Core/ModifierGameCatalog.cs into data/modifier-catalog.json.
class ModifierCatalog : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int count READ count CONSTANT)
public:
    static ModifierCatalog *instance();
    int count() const { return m_games.size(); }
    Q_INVOKABLE QVariantMap find(const QString &gameId) const;
    Q_INVOKABLE QVariantList all() const { return m_games; }
private:
    explicit ModifierCatalog(QObject *parent = nullptr);
    QVariantList m_games;
};

// Asynchronous request/response client for one engine mailbox (serialised, like the Windows client).
class RuntimeClient : public QObject
{
    Q_OBJECT
public:
    using Callback = std::function<void(const QJsonObject &reply, const QString &error)>;
    explicit RuntimeClient(QString dir, QObject *parent = nullptr);
    QString dir() const { return m_dir; }
    void send(const QString &op, const QJsonObject &params, Callback cb, int timeoutMs = 1500);
    int pending() const { return m_queue.size() + (m_active ? 1 : 0); }
private:
    struct Req { QString op; QJsonObject params; Callback cb; int timeoutMs; };
    void next();
    void poll();
    QString m_dir, m_id;
    QQueue<Req> m_queue;
    bool m_active = false;
    Req m_cur;
    qint64 m_deadline = 0;
    QTimer m_timer;
};

// One running game as seen by the runtime-controls page / HUD.
class RuntimeSession : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString title READ title CONSTANT)
    Q_PROPERTY(int engine READ engine CONSTANT)
    Q_PROPERTY(bool supportsLiveUpscaler READ supportsLiveUpscaler CONSTANT)
    Q_PROPERTY(QString gameDir READ gameDir CONSTANT)
    Q_PROPERTY(QString instanceId READ instanceId CONSTANT)
    Q_PROPERTY(qint64 pid READ pid NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)   // panel visible -> poll state
    Q_PROPERTY(QString liveGame READ liveGame NOTIFY definitionChanged)  // modifier game id reported by the engine
    Q_PROPERTY(QVariantMap definition READ definition NOTIFY definitionChanged) // ModifierCatalog entry or {}
    Q_PROPERTY(int speed READ speed NOTIFY changed)
    Q_PROPERTY(bool ctrlSkip READ ctrlSkip NOTIFY changed)
    Q_PROPERTY(bool movieActive READ movieActive NOTIFY changed)
    Q_PROPERTY(int locks READ locks NOTIFY changed)
    Q_PROPERTY(QVariantMap liveState READ liveState NOTIFY liveStateChanged) // parsed engine state JSON
    Q_PROPERTY(QVariantList characters READ characters NOTIFY charactersChanged) // [{index,scope,label,values}]
    Q_PROPERTY(int charGroupIndex READ charGroupIndex WRITE setCharGroupIndex NOTIFY charGroupIndexChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY liveStateChanged)
    Q_PROPERTY(bool hidden READ hidden NOTIFY changed)
    Q_PROPERTY(QVariantMap perf READ perf NOTIFY perfChanged)            // fps, avgFrameMs, lowFps, renderer
    Q_PROPERTY(QString feedback READ feedback NOTIFY feedbackChanged)
    Q_PROPERTY(bool feedbackOk READ feedbackOk NOTIFY feedbackChanged)
    Q_PROPERTY(int fontScale READ fontScale NOTIFY uiScaleChanged)
    Q_PROPERTY(int letterSpacing READ letterSpacing NOTIFY uiScaleChanged)
    Q_PROPERTY(int lineSpacing READ lineSpacing NOTIFY uiScaleChanged)
    Q_PROPERTY(bool overflowGuard READ overflowGuard NOTIFY uiScaleChanged)
    Q_PROPERTY(int scrollbarScale READ scrollbarScale NOTIFY uiScaleChanged)
    Q_PROPERTY(QStringList menuSectionOrder READ menuSectionOrder NOTIFY menuSectionOrderChanged)
    Q_PROPERTY(QVariantMap upscaler READ upscaler NOTIFY upscalerChanged)
    Q_PROPERTY(int upscalerMode READ upscalerMode NOTIFY upscalerChanged)
    Q_PROPERTY(QVariantMap audioMixer READ audioMixer NOTIFY audioMixerChanged) // supported, initialized, hasVoice, master, bgm, se, voice, muteMask
    Q_PROPERTY(QVariantMap quickSave READ quickSave NOTIFY quickSaveChanged) // supported, maxSlots, ainSig, slots
    Q_PROPERTY(bool quickSaveSupported READ quickSaveSupported NOTIFY quickSaveChanged)
    Q_PROPERTY(bool quickSaveBusy READ quickSaveBusy NOTIFY quickSaveBusyChanged)
    Q_PROPERTY(bool screenshotBusy READ screenshotBusy NOTIFY screenshotBusyChanged)
    Q_PROPERTY(QString screenshotStatus READ screenshotStatus NOTIFY screenshotStatusChanged)
    Q_PROPERTY(QString lastScreenshotPath READ lastScreenshotPath NOTIFY screenshotChanged)
public:
    RuntimeSession(const QString &title, int engine, const QString &gameDir, const QString &instanceId,
                   const QString &root, const QString &ipcDir, const QString &perfFile, QObject *parent = nullptr);
    QString title() const { return m_title; }
    int engine() const { return m_engine; }
    bool supportsLiveUpscaler() const { return m_engine == 2 || m_engine == 1; }
    QString gameDir() const { return m_gameDir; }
    QString instanceId() const { return m_instance; }
    QString ipcDir() const { return m_client.dir(); }
    qint64 pid() const { return m_pid; }
    void setPid(qint64 p) { if (m_pid != p) { m_pid = p; emit changed(); } }
    bool connected() const { return m_connected; }
    bool active() const { return m_active; }
    void setActive(bool a);
    QString liveGame() const { return m_liveGame; }
    QVariantMap definition() const;
    int speed() const { return m_speed; }
    bool ctrlSkip() const { return m_skip; }
    bool movieActive() const { return m_movie; }
    int locks() const { return m_locks; }
    QVariantMap liveState() const { return m_state; }
    QVariantList characters() const { return m_chars; }
    int charGroupIndex() const { return m_charGroupIndex; }
    Q_INVOKABLE void setCharGroupIndex(int index);
    QString summary() const;
    bool hidden() const { return m_hidden; }
    QVariantMap perf() const { return m_perf; }
    QString feedback() const { return m_feedback; }
    bool feedbackOk() const { return m_feedbackOk; }
    int fontScale() const { return m_fontScale; }
    int letterSpacing() const { return m_letterSpacing; }
    int lineSpacing() const { return m_lineSpacing; }
    bool overflowGuard() const { return m_overflowGuard; }
    int scrollbarScale() const { return m_scrollbarScale; }
    QStringList menuSectionOrder() const { return m_sectionOrder; }
    QVariantMap upscaler() const { return m_upscaler; }
    int upscalerMode() const { return m_upscaler.value(QStringLiteral("mode")).toInt(0); }
    QVariantMap audioMixer() const { return m_audioMixer; }
    QVariantMap quickSave() const { return m_quickSave; }
    bool quickSaveSupported() const { return m_quickSave.value(QStringLiteral("supported")).toBool(); }
    bool quickSaveBusy() const { return m_quickSaveBusy; }
    bool screenshotBusy() const { return m_screenshotBusy; }
    QString screenshotStatus() const { return m_screenshotStatus; }
    QString lastScreenshotPath() const { return m_lastScreenshotPath; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void setSpeed(int percent);
    Q_INVOKABLE void setCtrlSkip(bool enabled);
    Q_INVOKABLE void skipMovie();
    Q_INVOKABLE void setLockBit(int bit, bool on);
    Q_INVOKABLE void setLocks(int mask);
    Q_INVOKABLE void applyQuickAction(int index);          // definition.actions[index]
    Q_INVOKABLE void applyCheatCode(const QString &code);  // System 4 games with cheatCodes
    Q_INVOKABLE void applyResources(const QVariantMap &values);
    Q_INVOKABLE void applyCharacter(int target, const QVariantMap &values, int scope = -1);   // target -1 = all
    Q_INVOKABLE void boostCharacter(int target);
    Q_INVOKABLE void applySrItemEdit(int itemId, int count);
    Q_INVOKABLE void applyModItemEdit(const QString &id, int count, int maxCount);
    Q_INVOKABLE void applySrItemBatch(bool allConsumables, bool allEquips);
    Q_INVOKABLE void setUiScale(int fontPercent, int scrollbarPercent);
    Q_INVOKABLE void setFontAdjustments(int fontPercent, int letterSpacingPercent, int lineSpacingPercent, bool overflowGuard, int scrollbarPercent);
    Q_INVOKABLE void moveMenuSection(const QString &sectionId, int delta);
    Q_INVOKABLE void resetMenuSectionOrder();
    Q_INVOKABLE void setUpscaler(const QVariantMap &cfg);
    Q_INVOKABLE void setUpscalerMode(const QString &mode);
    Q_INVOKABLE void restartGame();
    Q_INVOKABLE void closeGame();                         // ask the launcher to stop this game
    void requestQuit();                                   // send clean IPC quit to the engine if connected
    Q_INVOKABLE void setHidden(bool hidden);
    Q_INVOKABLE void refreshAudioMixer();
    Q_INVOKABLE void setAudioMixer(int master, int bgm, int se, int voice, int muteMask);
    Q_INVOKABLE void resetAudioMixer();
    Q_INVOKABLE void refreshQuickSaves();
    Q_INVOKABLE void quickSaveSlot(int slot);
    Q_INVOKABLE void quickLoadSlot(int slot);
    Q_INVOKABLE void quickSaveDefaultSlot();
    Q_INVOKABLE void quickLoadDefaultSlot();
    Q_INVOKABLE void deleteQuickSaveSlot(int slot);
    Q_INVOKABLE void takeScreenshot();
    Q_INVOKABLE QString screenshotsDirectory() const;
    Q_INVOKABLE bool openScreenshotsFolder() const;
    void takeScreenshotWithPicturesDir(const QString &preferredPicturesDir);
    QString screenshotsDirectoryWithPicturesDir(const QString &preferredPicturesDir) const;
    void readPerf();                                       // ALICEHUB_PERF_TELEMETRY_FILE
    void applySnapshot(const QJsonObject &o);              // public for tests
    RuntimeClient *client() { return &m_client; }
signals:
    void changed();
    void definitionChanged();
    void charactersChanged();
    void charGroupIndexChanged();
    void menuSectionOrderChanged();
    void quickSaveChanged();
    void quickSaveBusyChanged();
    void audioMixerChanged();
    void liveStateChanged();
    void closeRequested();
    void perfChanged();
    void feedbackChanged();
    void uiScaleChanged();
    void upscalerChanged();
    void screenshotBusyChanged();
    void screenshotStatusChanged();
    void screenshotChanged();
    void screenshotCompleted(bool ok, const QString &message);
private:
    void say(bool ok, const QString &zh, const QString &en, const QString &ja);
    void sayQuickSaveError(const QString &code);
    void applyAudioMixerJson(const QString &raw);
    void applyQuickSaveJson(const QString &raw);
    void action(const QJsonObject &action, const QString &okZh, const QString &okEn, const QString &okJa);
    QVariantMap activeCharGroup() const;
    void rebuildCharactersFromState(const QJsonObject &st);
    QString activeFontId() const;
    QString lang() const;
    QString m_title, m_gameDir, m_instance, m_root, m_perfFile, m_liveGame, m_feedback, m_screenshotStatus, m_lastScreenshotPath;
    int m_engine;
    qint64 m_pid = 0;
    RuntimeClient m_client;
    QTimer m_poll, m_perfTimer;
    bool m_connected = false, m_active = false, m_skip = false, m_movie = false, m_hidden = false, m_feedbackOk = true, m_quickSaveBusy = false, m_screenshotBusy = false, m_overflowGuard = true;
    int m_speed = 100, m_locks = 0, m_failures = 0, m_fontScale = 100, m_letterSpacing = 100, m_lineSpacing = 100, m_scrollbarScale = 100, m_charGroupIndex = 0;
    QVariantMap m_state, m_perf, m_audioMixer, m_quickSave, m_upscaler;
    QVariantList m_chars;
    QStringList m_sectionOrder;
    QJsonObject m_lastStateObj;
};
