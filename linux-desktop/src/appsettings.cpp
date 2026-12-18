#include "appsettings.h"
#include "paths.h"
#include <algorithm>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QSaveFile>

AppSettings::AppSettings(QObject *parent) : QObject(parent) { load(); }

QString AppSettings::dataRoot() const { return Paths::dataRoot(); }

QString AppSettings::effectiveLanguage() const
{
    if (m_language != "auto") return m_language;
    const QString n = QLocale::system().name();       // e.g. zh_CN, ja_JP, en_US
    if (n.startsWith("zh")) return "zh";
    if (n.startsWith("ja")) return "ja";
    return "en";
}

void AppSettings::setLanguage(const QString &v)
{
    if (m_language == v) return;
    m_language = v;
    save();
    emit languageChanged();
    emit changed();
}

void AppSettings::toggleFavorite(const QString &k)
{
    if (!m_favorites.removeOne(k)) m_favorites << k;
    save();
    emit favoritesChanged();
}

// ---- normalisation: same accepted aliases as Windows DisplayAudioSettings.cs / Android DeveloperConfig.kt ----
int AppSettings::normalizeFps(int fps) { return (fps == 0 || fps == 30 || fps == 60 || fps == 90 || fps == 120 || fps == 144) ? fps : 60; }
int AppSettings::normalizeSys35LogLevel(int lv) { return std::clamp(lv, 0, 5); }
QString AppSettings::normalizeSys4SaveFormat(const QString &raw)
{
    return raw.trimmed().toLower() == QLatin1String("json") ? QStringLiteral("json") : QStringLiteral("rsm");
}
void AppSettings::resetDeveloperSettings()
{
    m_devFullLog = false;
    m_devSdlVerbose = false;
    m_devGlesDebug = false;
    m_devResumeTrace = false;
    m_devSys4Echo = false;
    m_devSys35LogLevel = 0;
    m_devForceRgbaFbo = false;
    m_devSys4SaveFormat = QStringLiteral("rsm");
    m_devExtraArgs.clear();
    save();
    emit changed();
}
QString AppSettings::normalizeVsync(const QString &raw)
{
    const QString v = raw.trimmed().toLower();
    if (v == "on" || v == "1" || v == "true") return "on";
    if (v == "off" || v == "0" || v == "false") return "off";
    return "auto";
}
QString AppSettings::normalizeRenderer(const QString &raw)
{
    // Linux SDL_RENDER_DRIVER names; Windows-only Direct3D values fall back to auto.
    const QString v = raw.trimmed().toLower();
    if (v == "opengl" || v == "gl") return "opengl";
    if (v == "opengles2" || v == "gles2" || v == "gles") return "opengles2";
    if (v == "software" || v == "sw") return "software";
    return "auto";
}
QString AppSettings::normalizeAudio(const QString &raw)
{
    const QString v = raw.trimmed().toLower();
    if (v == "pipewire" || v == "pulseaudio" || v == "alsa" || v == "jack") return v;
    if (v == "pulse") return "pulseaudio";
    if (v == "dummy" || v == "silent") return "dummy";
    return "auto";      // includes Windows-only wasapi / directsound / winmm
}
QString AppSettings::normalizeMidi(const QString &raw)
{
    const QString v = raw.trimmed().toLower();
    if (v == "soundfont" || v == "sf2" || v == "tsf" || v == "e") return "soundfont";
    if (v == "disabled" || v == "off" || v == "none" || v == "0") return "disabled";
    return "auto";
}

QVariantMap AppSettings::gameOverride(const QString &key) const
{
    return m_overrides.value(key).toObject().toVariantMap();
}

void AppSettings::setGameOverride(const QString &key, const QVariantMap &fields)
{
    if (key.isEmpty()) return;
    QJsonObject o;
    for (auto it = fields.begin(); it != fields.end(); ++it) {
        const QVariant &v = it.value();
        if (!v.isValid() || v.isNull() || (v.typeId() == QMetaType::QString && v.toString().isEmpty())) continue;
        const QString &k = it.key();
        if (k == "Fullscreen" || k == "AutoFallbackToDummyAudio") o[k] = v.toBool();
        else if (k == "TargetFps") o[k] = normalizeFps(v.toInt());
        else if (k == "VsyncMode") o[k] = normalizeVsync(v.toString());
        else if (k == "Renderer2D") o[k] = normalizeRenderer(v.toString());
        else if (k == "AudioDriver") o[k] = normalizeAudio(v.toString());
        else if (k == "MidiMode") o[k] = normalizeMidi(v.toString());
        else if (k == "CustomSoundFontPath") o[k] = v.toString().trimmed();
    }
    if (o.isEmpty()) m_overrides.remove(key); else m_overrides[key] = o;
    save();
    emit overridesChanged();
}

void AppSettings::setGameFont(const QString &key, const QString &name)
{
    if (key.isEmpty()) return;
    if (name.isEmpty()) m_fonts.remove(key); else m_fonts[key] = name;
    save();
    emit overridesChanged();
}

QVariantMap AppSettings::effectiveDisplayAudio(int engine, const QString &key) const
{
    const QJsonObject ov = m_overrides.value(key).toObject();
    QVariantMap m;
    m["overridden"] = !ov.isEmpty();
    m["fullscreen"] = ov.contains("Fullscreen") ? ov.value("Fullscreen").toBool() : m_fullscreen;
    m["targetFps"] = ov.contains("TargetFps") ? normalizeFps(ov.value("TargetFps").toInt()) : m_targetFps;
    m["vsync"] = ov.contains("VsyncMode") ? normalizeVsync(ov.value("VsyncMode").toString()) : m_vsync;
    // The 2D renderer choice only applies to the SDL_Renderer engines (System 3 / 3.5); System 4 is GL.
    const QString renderer = ov.contains("Renderer2D") ? normalizeRenderer(ov.value("Renderer2D").toString()) : m_renderer;
    m["renderer2D"] = engine == 2 ? QStringLiteral("auto") : renderer;
    m["audioDriver"] = ov.contains("AudioDriver") ? normalizeAudio(ov.value("AudioDriver").toString()) : m_audio;
    m["dummyFallback"] = ov.contains("AutoFallbackToDummyAudio") ? ov.value("AutoFallbackToDummyAudio").toBool() : m_dummyFallback;
    // MIDI / SoundFont is a System 3.5 feature (-M0 / -Me, XSYSTEM35_SOUNDFONT).
    m["midiMode"] = engine == 1 ? (ov.contains("MidiMode") ? normalizeMidi(ov.value("MidiMode").toString()) : m_midi) : QStringLiteral("auto");
    m["soundFont"] = ov.contains("CustomSoundFontPath") ? ov.value("CustomSoundFontPath").toString() : m_soundFont;
    return m;
}

void AppSettings::load()
{
    QFile f(Paths::settingsFile());
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    const QString prevLanguage = m_language;
    m_raw = o;
    m_language = o.value("Language").toString(m_language);
    m_theme = o.value("Theme").toString(m_theme);
    m_encoding = o.value("DefaultEncoding").toString(m_encoding);
    m_fullscreen = o.value("Fullscreen").toBool(m_fullscreen);
    m_targetFps = normalizeFps(o.value("TargetFps").toInt(m_targetFps));
    m_vsync = normalizeVsync(o.value("VsyncMode").toString(m_vsync));
    m_renderer = normalizeRenderer(o.value("Renderer2D").toString(m_renderer));
    m_audio = normalizeAudio(o.value("AudioDriver").toString(m_audio));
    m_dummyFallback = o.value("AutoFallbackToDummyAudio").toBool(m_dummyFallback);
    m_midi = normalizeMidi(o.value("MidiMode").toString(m_midi));
    m_soundFont = o.value("CustomSoundFontPath").toString(m_soundFont);
    m_online = o.value("OnlineFeaturesEnabled").toBool(m_online);
    m_autoUpdate = o.value("AutoCheckUpdates").toBool(m_autoUpdate);
    m_onboarded = o.value("OnboardingCompleted").toBool(m_onboarded);
    m_sort = o.value("LibrarySortMode").toString(m_sort);
    m_closeToTray = o.value("LinuxCloseToTray").toBool(m_closeToTray);   // Linux-only extra keys
    m_perf = o.value("LinuxPerformanceOverlay").toBool(m_perf);
    m_shaderCache = o.value("ShaderCacheEnabled").toBool(m_shaderCache);
    m_privacyKey = o.value("LinuxPrivacyShortcut").toString(m_privacyKey);
    m_devFullLog = o.value("DevFullLogEnabled").toBool(m_devFullLog);
    m_devSdlVerbose = o.value("DevSdlVerboseLog").toBool(m_devSdlVerbose);
    m_devGlesDebug = o.value("DevGlesDebugEnabled").toBool(m_devGlesDebug);
    m_devResumeTrace = o.value("DevResumeTraceEnabled").toBool(m_devResumeTrace);
    m_devSys4Echo = o.value("DevSys4EchoMessages").toBool(m_devSys4Echo);
    m_devSys35LogLevel = normalizeSys35LogLevel(o.value("DevSys35LogLevel").toInt(m_devSys35LogLevel));
    m_devForceRgbaFbo = o.value("DevForceRgbaFbo").toBool(m_devForceRgbaFbo);
    m_devSys4SaveFormat = normalizeSys4SaveFormat(o.value("DevSys4SaveFormat").toString(m_devSys4SaveFormat));
    m_devExtraArgs = o.value("DevExtraEngineArgs").toString(m_devExtraArgs).trimmed();
    m_overrides = o.value("GameDisplayAudioOverrides").toObject();
    m_fonts = o.value("PerGameFonts").toObject();
    m_favorites.clear();
    for (const auto &v : o.value("FavoriteTitleKeys").toArray()) m_favorites << v.toString();
    if (m_language != prevLanguage) emit languageChanged();
}

void AppSettings::save() const
{
    // Read-modify-write: start from what is on disk now (another client may have written since
    // load()), fall back to the last document we saw, then overlay only the keys this client owns.
    QJsonObject o = m_raw;
    {
        QFile in(Paths::settingsFile());
        if (in.open(QIODevice::ReadOnly)) {
            const QJsonDocument d = QJsonDocument::fromJson(in.readAll());
            if (d.isObject()) o = d.object();
        }
    }
    o["Language"] = m_language; o["Theme"] = m_theme; o["DefaultEncoding"] = m_encoding;
    o["Fullscreen"] = m_fullscreen; o["TargetFps"] = m_targetFps; o["VsyncMode"] = m_vsync;
    o["Renderer2D"] = m_renderer; o["AudioDriver"] = m_audio; o["AutoFallbackToDummyAudio"] = m_dummyFallback;
    o["MidiMode"] = m_midi;
    if (m_soundFont.isEmpty()) o.remove("CustomSoundFontPath"); else o["CustomSoundFontPath"] = m_soundFont;
    o["OnlineFeaturesEnabled"] = m_online; o["OnboardingCompleted"] = m_onboarded;
    o["AutoCheckUpdates"] = m_autoUpdate; o["LibrarySortMode"] = m_sort;
    o["LinuxCloseToTray"] = m_closeToTray; o["LinuxPerformanceOverlay"] = m_perf;
    o["ShaderCacheEnabled"] = m_shaderCache;
    o["LinuxPrivacyShortcut"] = m_privacyKey;
    o["DevFullLogEnabled"] = m_devFullLog; o["DevSdlVerboseLog"] = m_devSdlVerbose;
    o["DevGlesDebugEnabled"] = m_devGlesDebug; o["DevResumeTraceEnabled"] = m_devResumeTrace;
    o["DevSys4EchoMessages"] = m_devSys4Echo; o["DevSys35LogLevel"] = m_devSys35LogLevel;
    o["DevForceRgbaFbo"] = m_devForceRgbaFbo; o["DevSys4SaveFormat"] = m_devSys4SaveFormat;
    if (m_devExtraArgs.isEmpty()) o.remove("DevExtraEngineArgs"); else o["DevExtraEngineArgs"] = m_devExtraArgs;
    o["GameDisplayAudioOverrides"] = m_overrides;
    o["PerGameFonts"] = m_fonts;
    o["FavoriteTitleKeys"] = QJsonArray::fromStringList(m_favorites);
    m_raw = o;
    QSaveFile f(Paths::settingsFile());            // atomic replace
    if (f.open(QIODevice::WriteOnly)) { f.write(QJsonDocument(o).toJson()); f.commit(); }
}
