#pragma once
#include <QObject>
#include <QJsonObject>
#include <QStringList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

// JSON-backed settings. Keys deliberately reuse the Windows AppSettings.cs names so a data
// root (and WebDAV-synced settings) is interchangeable between the Windows and Linux clients.
// Linux-only keys are prefixed with "Linux".
class AppSettings : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY changed)             // auto|zh|en|ja
    Q_PROPERTY(QString effectiveLanguage READ effectiveLanguage NOTIFY changed)
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY changed)                      // system|light|dark
    Q_PROPERTY(bool fullscreen READ fullscreen WRITE setFullscreen NOTIFY changed)
    Q_PROPERTY(int targetFps READ targetFps WRITE setTargetFps NOTIFY changed)
    Q_PROPERTY(QString vsyncMode READ vsyncMode WRITE setVsyncMode NOTIFY changed)
    Q_PROPERTY(QString renderer2D READ renderer2D WRITE setRenderer2D NOTIFY changed)        // auto|opengl|opengles2|software
    Q_PROPERTY(QString audioDriver READ audioDriver WRITE setAudioDriver NOTIFY changed)
    Q_PROPERTY(bool autoFallbackToDummyAudio READ autoFallbackToDummyAudio WRITE setAutoFallbackToDummyAudio NOTIFY changed)
    Q_PROPERTY(QString midiMode READ midiMode WRITE setMidiMode NOTIFY changed)              // auto|soundfont|disabled
    Q_PROPERTY(QString customSoundFontPath READ customSoundFontPath WRITE setCustomSoundFontPath NOTIFY changed)
    Q_PROPERTY(QString defaultEncoding READ defaultEncoding WRITE setDefaultEncoding NOTIFY changed)
    Q_PROPERTY(bool onlineFeaturesEnabled READ onlineFeaturesEnabled WRITE setOnlineFeaturesEnabled NOTIFY changed)
    Q_PROPERTY(bool autoCheckUpdates READ autoCheckUpdates WRITE setAutoCheckUpdates NOTIFY changed)
    Q_PROPERTY(bool onboardingCompleted READ onboardingCompleted WRITE setOnboardingCompleted NOTIFY changed)
    Q_PROPERTY(bool closeToTray READ closeToTray WRITE setCloseToTray NOTIFY changed)
    Q_PROPERTY(bool perfOverlay READ perfOverlay WRITE setPerfOverlay NOTIFY changed)
    Q_PROPERTY(bool shaderCacheEnabled READ shaderCacheEnabled WRITE setShaderCacheEnabled NOTIFY changed)
    Q_PROPERTY(QString privacyShortcut READ privacyShortcut WRITE setPrivacyShortcut NOTIFY changed)
    Q_PROPERTY(QString librarySortMode READ librarySortMode WRITE setLibrarySortMode NOTIFY changed)
    Q_PROPERTY(bool devFullLog READ devFullLog WRITE setDevFullLog NOTIFY changed)
    Q_PROPERTY(bool devSdlVerbose READ devSdlVerbose WRITE setDevSdlVerbose NOTIFY changed)
    Q_PROPERTY(bool devGlesDebug READ devGlesDebug WRITE setDevGlesDebug NOTIFY changed)
    Q_PROPERTY(bool devResumeTrace READ devResumeTrace WRITE setDevResumeTrace NOTIFY changed)
    Q_PROPERTY(bool devSys4Echo READ devSys4Echo WRITE setDevSys4Echo NOTIFY changed)
    Q_PROPERTY(int devSys35LogLevel READ devSys35LogLevel WRITE setDevSys35LogLevel NOTIFY changed)
    Q_PROPERTY(bool devForceRgbaFbo READ devForceRgbaFbo WRITE setDevForceRgbaFbo NOTIFY changed)
    Q_PROPERTY(QString devSys4SaveFormat READ devSys4SaveFormat WRITE setDevSys4SaveFormat NOTIFY changed)
    Q_PROPERTY(QString devExtraArgs READ devExtraArgs WRITE setDevExtraArgs NOTIFY changed)
    Q_PROPERTY(QString dataRoot READ dataRoot CONSTANT)
public:
    explicit AppSettings(QObject *parent = nullptr);

    QString language() const { return m_language; }
    QString effectiveLanguage() const;
    QString theme() const { return m_theme; }
    bool fullscreen() const { return m_fullscreen; }
    int targetFps() const { return m_targetFps; }
    QString vsyncMode() const { return m_vsync; }
    QString renderer2D() const { return m_renderer; }
    QString audioDriver() const { return m_audio; }
    bool autoFallbackToDummyAudio() const { return m_dummyFallback; }
    QString midiMode() const { return m_midi; }
    QString customSoundFontPath() const { return m_soundFont; }
    QString defaultEncoding() const { return m_encoding; }
    bool onlineFeaturesEnabled() const { return m_online; }
    bool autoCheckUpdates() const { return m_autoUpdate; }
    bool onboardingCompleted() const { return m_onboarded; }
    bool closeToTray() const { return m_closeToTray; }
    bool perfOverlay() const { return m_perf; }
    bool shaderCacheEnabled() const { return m_shaderCache; }
    QString privacyShortcut() const { return m_privacyKey; }
    QString librarySortMode() const { return m_sort; }
    bool devFullLog() const { return m_devFullLog; }
    bool devSdlVerbose() const { return m_devSdlVerbose; }
    bool devGlesDebug() const { return m_devGlesDebug; }
    bool devResumeTrace() const { return m_devResumeTrace; }
    bool devSys4Echo() const { return m_devSys4Echo; }
    int devSys35LogLevel() const { return m_devSys35LogLevel; }
    bool devForceRgbaFbo() const { return m_devForceRgbaFbo; }
    QString devSys4SaveFormat() const { return m_devSys4SaveFormat; }
    QString devExtraArgs() const { return m_devExtraArgs; }
    QString dataRoot() const;

    void setLanguage(const QString &v);
    void setTheme(const QString &v) { set(m_theme, v); }
    void setFullscreen(bool v) { set(m_fullscreen, v); }
    void setTargetFps(int v) { set(m_targetFps, normalizeFps(v)); }
    void setVsyncMode(const QString &v) { set(m_vsync, normalizeVsync(v)); }
    void setRenderer2D(const QString &v) { set(m_renderer, normalizeRenderer(v)); }
    void setAudioDriver(const QString &v) { set(m_audio, normalizeAudio(v)); }
    void setAutoFallbackToDummyAudio(bool v) { set(m_dummyFallback, v); }
    void setMidiMode(const QString &v) { set(m_midi, normalizeMidi(v)); }
    void setCustomSoundFontPath(const QString &v) { set(m_soundFont, v.trimmed()); }
    void setDefaultEncoding(const QString &v) { set(m_encoding, v); }
    void setOnlineFeaturesEnabled(bool v) { set(m_online, v); }
    void setAutoCheckUpdates(bool v) { set(m_autoUpdate, v); }
    void setOnboardingCompleted(bool v) { set(m_onboarded, v); }
    void setCloseToTray(bool v) { set(m_closeToTray, v); }
    void setPerfOverlay(bool v) { set(m_perf, v); }
    void setShaderCacheEnabled(bool v) { set(m_shaderCache, v); }
    void setPrivacyShortcut(const QString &v) { set(m_privacyKey, v); }
    void setLibrarySortMode(const QString &v) { set(m_sort, v); }
    void setDevFullLog(bool v) { set(m_devFullLog, v); }
    void setDevSdlVerbose(bool v) { set(m_devSdlVerbose, v); }
    void setDevGlesDebug(bool v) { set(m_devGlesDebug, v); }
    void setDevResumeTrace(bool v) { set(m_devResumeTrace, v); }
    void setDevSys4Echo(bool v) { set(m_devSys4Echo, v); }
    void setDevSys35LogLevel(int v) { set(m_devSys35LogLevel, normalizeSys35LogLevel(v)); }
    void setDevForceRgbaFbo(bool v) { set(m_devForceRgbaFbo, v); }
    void setDevSys4SaveFormat(const QString &v) { set(m_devSys4SaveFormat, normalizeSys4SaveFormat(v)); }
    void setDevExtraArgs(const QString &v) { set(m_devExtraArgs, v.trimmed()); }
    Q_INVOKABLE void resetDeveloperSettings();

    Q_INVOKABLE bool isFavorite(const QString &titleKey) const { return m_favorites.contains(titleKey); }
    Q_INVOKABLE void toggleFavorite(const QString &titleKey);
    QStringList favorites() const { return m_favorites; }

    // Per-game display / audio overrides: Windows GameDisplayAudioOverrides[instanceKey] with the
    // same field names (Fullscreen, TargetFps, VsyncMode, Renderer2D, AudioDriver,
    // AutoFallbackToDummyAudio, MidiMode, CustomSoundFontPath). Missing field = inherit global.
    Q_INVOKABLE QVariantMap gameOverride(const QString &instanceKey) const;
    // PerGameFonts (Windows GameFontSettings): file name under <root>/fonts, empty = engine default
    Q_INVOKABLE QString gameFont(const QString &instanceKey) const { return m_fonts.value(instanceKey).toString(); }
    Q_INVOKABLE void setGameFont(const QString &instanceKey, const QString &fileName);
    Q_INVOKABLE void setGameOverride(const QString &instanceKey, const QVariantMap &fields);
    // Effective values for one game after applying the override (lower-case keys for QML / launcher).
    Q_INVOKABLE QVariantMap effectiveDisplayAudio(int engine, const QString &instanceKey) const;

    static int normalizeFps(int fps);
    static QString normalizeVsync(const QString &v);
    static QString normalizeRenderer(const QString &v);
    static QString normalizeAudio(const QString &v);
    static QString normalizeMidi(const QString &v);
    static int normalizeSys35LogLevel(int lv);
    static QString normalizeSys4SaveFormat(const QString &v);

    void load();
    void save() const;
    QJsonObject raw() const { return m_raw; }

signals:
    void changed();
    void languageChanged();
    void favoritesChanged();
    void overridesChanged();

private:
    template<typename T> void set(T &field, const T &v) { if (field != v) { field = v; save(); emit changed(); } }
    QString m_language = "auto", m_theme = "system", m_vsync = "auto", m_audio = "auto", m_renderer = "auto",
            m_midi = "auto", m_soundFont, m_encoding = "auto", m_sort = "catalog",
            m_privacyKey = "Ctrl+Alt+Shift+H", m_devSys4SaveFormat = "rsm", m_devExtraArgs;
    bool m_fullscreen = false, m_online = false, m_autoUpdate = true, m_closeToTray = false,
         m_dummyFallback = true, m_onboarded = false, m_perf = false, m_shaderCache = true,
         m_devFullLog = false, m_devSdlVerbose = false, m_devGlesDebug = false,
         m_devResumeTrace = false, m_devSys4Echo = false, m_devForceRgbaFbo = false;
    int m_targetFps = 60, m_devSys35LogLevel = 0;
    QStringList m_favorites;
    QJsonObject m_overrides;
    QJsonObject m_fonts;
    mutable QJsonObject m_raw;   // full document, so keys written by other clients survive save()
};
