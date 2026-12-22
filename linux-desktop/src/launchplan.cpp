#include "launchplan.h"
#include "corebridge.h"
#include "desktop_core.h"
extern "C" bool hub_save_recover(const char *destination);
#include <algorithm>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

static QByteArray b(const QString &s) { return s.toUtf8(); }

static bool system35Scenario(const QString &name)
{
    const QString n = name.toLower();
    if (n == "xsystem35.gr" || n == "adisk.ald") return true;
    if (!n.endsWith(".ald")) return false;
    const int suffix = (n.size() >= 10 && n.endsWith("_chs.ald")) ? 8 : 4;
    if (n.size() < suffix + 2) return false;
    const QChar s = n.at(n.size() - suffix - 2), l = n.at(n.size() - suffix - 1);
    return s == 's' && l >= 'a' && l <= 'z';
}

static bool system3Disk(const QString &path, qint64 size)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray h = f.read(4);
    if (h.size() != 4) return false;
    const int link = uchar(h[0]) | (uchar(h[1]) << 8);
    const int data = uchar(h[2]) | (uchar(h[3]) << 8);
    return link > 0 && data > link && (qint64(data) - 1) * 256 < size;
}

QString Launch::validateTarget(int engine, const QString &gameDir, QString *target, bool *usesDsr)
{
    bool dsr = false;
    if (usesDsr) *usesDsr = false;
    if (engine == 2) {
        char t[HUB_PATH_SIZE] = {0};
        if (!hub_system4_resolve(b(gameDir).constData(), t, &dsr))
            return QStringLiteral("No readable System 4 launcher or script");
        if (target) *target = QString::fromUtf8(t);
        if (usesDsr) *usesDsr = dsr;
        return {};
    }
    if (target) *target = gameDir;
    QDir dir(gameDir);
    if (!dir.exists() || !QFileInfo(gameDir).isReadable()) return QStringLiteral("Cannot open the game folder");
    const auto entries = dir.entryInfoList(QDir::Files | QDir::Hidden | QDir::System);
    for (const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if (engine == 1) {
            if (!system35Scenario(name)) continue;
            if (!fi.isFile() || fi.size() <= 0 || !fi.isReadable()) continue;
            return {};
        }
        const QString u = name.toUpper();
        if (u != "ADISK.DAT" && u != "GDISK.DAT" && u != "AGAME.DAT") continue;
        if (system3Disk(fi.absoluteFilePath(), fi.size())) return {};
    }
    return engine == 1 ? QStringLiteral("No readable scenario ALD or xsystem35.gr")
                       : QStringLiteral("Missing or invalid System 3 scenario disk (ADISK.DAT, GDISK.DAT, or AGAME.DAT)");
}

int Launch::detectEngine(const QString &dir)
{
    for (int e : {2, 1, 0}) {
        QString t;
        if (validateTarget(e, dir, &t).isEmpty()) return e;
    }
    return -1;
}

QString Launch::xsystem35Descriptor(const QString &gameDir)
{
    QString found;
    const auto entries = QDir(gameDir).entryInfoList(QDir::Files | QDir::Hidden);
    for (const QFileInfo &fi : entries) {
        if (fi.fileName().compare("xsystem35.gr", Qt::CaseInsensitive) != 0) continue;
        found = fi.fileName();
        if (found == "xsystem35.gr") break;
    }
    return found;
}

QString Launch::stripSteamOverlay(const QString &preload, bool *changed)
{
    QStringList keep;
    bool dropped = false;
    for (const QString &p : preload.split(QRegularExpression("[: \t]"), Qt::SkipEmptyParts)) {
        if (QFileInfo(p).fileName() == "gameoverlayrenderer.so") { dropped = true; continue; }
        keep << p;
    }
    if (changed) *changed = dropped;
    return keep.join(':');
}

QStringList Launch::splitExtraArgs(const QString &raw)
{
    QStringList out;
    if (raw.trimmed().isEmpty()) return out;
    QString cur;
    QChar quote;
    bool escaping = false;
    bool hasToken = false;
    for (const QChar ch : raw) {
        if (escaping) {
            cur.append(ch);
            escaping = false;
            hasToken = true;
            continue;
        }
        if (ch == QLatin1Char('\\') && quote != QLatin1Char('\'')) {
            escaping = true;
            hasToken = true;
            continue;
        }
        if (!quote.isNull()) {
            if (ch == quote) quote = QChar();
            else cur.append(ch);
            hasToken = true;
            continue;
        }
        if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
            quote = ch;
            hasToken = true;
        } else if (ch.isSpace()) {
            if (hasToken) {
                out << cur;
                cur.clear();
                hasToken = false;
            }
        } else {
            cur.append(ch);
            hasToken = true;
        }
    }
    if (escaping) cur.append(QLatin1Char('\\'));
    if (hasToken) out << cur;
    return out;
}

QString Launch::saveDirFor(const QString &root, int engine, const QString &name, const QString &gameDir, const QString &target)
{
    QString key = name;
    if (engine == 2) {
        char k[HUB_PATH_SIZE] = {0};
        if (!hub_system4_save_key(b(name).constData(), b(gameDir).constData(), b(target).constData(), k)) return {};
        key = QString::fromUtf8(k);
    }
    return root + '/' + Core::engineId(engine) + QStringLiteral("/saves/") + key;
}

static void setIf(QProcessEnvironment &env, const QString &k, const QString &v)
{
    if (!v.isEmpty()) env.insert(k, v);
}

static QString asset(const QString &dir, const char *rel, const char *alt = nullptr)
{
    if (dir.isEmpty()) return {};
    for (const char *r : {rel, alt}) {
        if (!r) continue;
        const QFileInfo fi(dir + '/' + QString::fromLatin1(r));
        if (fi.isFile() && fi.isReadable()) return fi.absoluteFilePath();
    }
    return {};
}

LaunchPlan Launch::plan(const LaunchRequest &req, bool dryRun)
{
    LaunchPlan p;
    if (req.engineBinary.isEmpty() || !QFileInfo(req.engineBinary).isExecutable()) {
        p.error = QStringLiteral("Engine executable not found: %1").arg(req.engineBinary.isEmpty() ? Core::engineId(req.engine) : req.engineBinary);
        return p;
    }
    const CoreGame g = Core::describe(req.root, req.engine, req.name);
    if (g.path.isEmpty()) { p.error = QStringLiteral("Game path is too long"); return p; }
    p.gameDir = g.path;
    bool dsr = false;
    p.error = validateTarget(req.engine, p.gameDir, &p.target, &dsr);
    if (!p.ok()) return p;

    p.saveDir = saveDirFor(req.root, req.engine, req.name, p.gameDir, p.target);
    if (p.saveDir.isEmpty()) {
        p.error = QStringLiteral("Cannot create a writable save folder");
        return p;
    }
    if (!dryRun &&
        (!QDir().mkpath(p.saveDir) || !hub_save_recover(b(p.saveDir).constData()) ||
         !QDir().mkpath(p.saveDir))) {
        p.error = QStringLiteral("Cannot create a writable save folder");
        return p;
    }
    p.errorFile = req.root + QStringLiteral("/.launch-error-%1").arg(req.errorTag ? req.errorTag : QCoreApplication::applicationPid());
    if (!dryRun)
        QFile::remove(p.errorFile);

    const QString xs4Home = req.root + QStringLiteral("/xsystem4");
    if (!dryRun)
        QDir().mkpath(xs4Home);

    QProcessEnvironment env = req.baseEnv;
    env.insert("ALICEHUB_ROOT", req.root);
    setIf(env, "ALICEHUB_ASSET_DIR", req.assetDir);
    env.insert("ALICEHUB_GAME_DIR", p.gameDir);
    const HubUpscalingConfig up = hub_game_upscaler_config_get(b(p.gameDir).constData());
    if (const char *v = hub_upscaler_value(up.mode)) setIf(env, "ALICEHUB_UPSCALER", QString::fromUtf8(v));
    if (up.mode != HUB_UPSCALER_DEFAULT) {
        env.insert("ALICEHUB_UPSCALER_STRENGTH", QString::number(up.strength));
        env.insert("ALICEHUB_UPSCALER_DEBLUR", QString::number(up.deblur));
        env.insert("ALICEHUB_UPSCALER_EDGE_THRESHOLD", QString::number(up.edge_threshold));
        env.insert("ALICEHUB_UPSCALER_SOFTNESS", QString::number(up.softness));
        env.insert("ALICEHUB_UPSCALER_ANTI_RING", up.anti_ring ? QStringLiteral("1") : QStringLiteral("0"));
        env.insert("ALICEHUB_UPSCALER_VIBRANCE", QString::number(up.vibrance));
        env.insert("ALICEHUB_UPSCALER_GAMMA", QString::number(up.gamma_pct));
        env.insert("ALICEHUB_UPSCALER_MIN_SCALE", QString::number(up.min_scale_pct));
    } else {
        for (const char *k : {"ALICEHUB_UPSCALER_STRENGTH", "ALICEHUB_UPSCALER_DEBLUR",
                              "ALICEHUB_UPSCALER_EDGE_THRESHOLD", "ALICEHUB_UPSCALER_SOFTNESS",
                              "ALICEHUB_UPSCALER_ANTI_RING", "ALICEHUB_UPSCALER_VIBRANCE",
                              "ALICEHUB_UPSCALER_GAMMA", "ALICEHUB_UPSCALER_MIN_SCALE"})
            env.remove(QLatin1String(k));
    }
    env.insert("ALICEHUB_ERROR_FILE", p.errorFile);
    env.insert("XSYSTEM4_HOME", xs4Home);
    env.insert("XSYS4_MOD_CONFIG_FILE", xs4Home + QStringLiteral("/modifier_config.json"));
    env.remove("XSYS35_FONT_SCALE");
    env.remove("XSYS35_LETTER_SPACING");
    env.remove("XSYS35_LINE_SPACING");
    env.remove("XSYS35_OVERFLOW_GUARD");
    env.remove("XSYS4_LETTER_SPACING");
    env.remove("XSYS4_LINE_SPACING");
    env.remove("XSYS4_OVERFLOW_GUARD");
    const int clampedLetter = std::clamp(req.letterSpacing, 50, 200);
    const int clampedLine = std::clamp(req.lineSpacing, 50, 200);
    if (req.engine == 2) {
        const QString modGameKey = !req.instanceId.isEmpty() ? req.instanceId : req.name;
        setIf(env, "XSYS4_MOD_GAME_KEY", modGameKey);
        env.insert("XSYS4_FONT_SCALE", QString::number(std::clamp(req.fontScale, 75, 160)));
        env.insert("XSYS4_SCROLLBAR_SCALE", QString::number(std::clamp(req.scrollbarScale, 75, 300)));
        env.insert("XSYS4_LAUNCHER_UI_SCALE", QStringLiteral("1"));
        if (clampedLetter != 100)
            env.insert("XSYS4_LETTER_SPACING", QString::number(clampedLetter));
        if (clampedLine != 100)
            env.insert("XSYS4_LINE_SPACING", QString::number(clampedLine));
        if (!req.overflowGuard)
            env.insert("XSYS4_OVERFLOW_GUARD", QStringLiteral("0"));
    } else if (req.engine == 1) {
        env.remove("XSYS4_FONT_SCALE");
        const int clampedFont = std::clamp(req.fontScale, 75, 160);
        if (clampedFont != 100)
            env.insert("XSYS35_FONT_SCALE", QString::number(clampedFont));
        if (clampedLetter != 100)
            env.insert("XSYS35_LETTER_SPACING", QString::number(clampedLetter));
        if (clampedLine != 100)
            env.insert("XSYS35_LINE_SPACING", QString::number(clampedLine));
        if (!req.overflowGuard)
            env.insert("XSYS35_OVERFLOW_GUARD", QStringLiteral("0"));
    }
    setIf(env, "XSYS4_DATA_DIR", req.assetDir);
    setIf(env, "XSYSTEM4_FONT_GOTHIC", asset(req.assetDir, "fonts/VL-Gothic-Regular.ttf"));
    setIf(env, "XSYSTEM4_FONT_MINCHO", asset(req.assetDir, "fonts/HanaMinA.ttf", "fonts/HanaMinA.ttf.gz"));
    setIf(env, "XSYSTEM4_FONT_FALLBACK", asset(req.assetDir, "fonts/HanaMinA.ttf", "fonts/HanaMinA.ttf.gz"));
    setIf(env, "XSYSTEM35_SOUNDFONT", asset(req.assetDir, "soundfonts/TimGM6mb.sf2"));
    setIf(env, "XSYSTEM35_FONT_GOTHIC", asset(req.assetDir, "fonts/MTLc3m.ttf", "fonts/VL-Gothic-Regular.ttf"));
    setIf(env, "XSYSTEM35_FONT_MINCHO", asset(req.assetDir, "fonts/mincho.ttf", "fonts/HanaMinA.ttf"));
    setIf(env, "XSYSTEM35_FONT_FALLBACK", asset(req.assetDir, "fonts/HanaMinA.ttf", "fonts/HanaMinA.ttf.gz"));
    if (req.engine == 1) {
        // Online installs record the modifier game id; name-based matching stays in the hub (static there).
        QFile marker(p.gameDir + QStringLiteral("/.alicehub-online-v1"));
        if (marker.open(QIODevice::ReadOnly)) {
            const QString id = QString::fromUtf8(marker.read(63)).section(QRegularExpression("[\r\n]"), 0, 0).trimmed();
            setIf(env, "XSYSTEM35_MODIFIER_GAME", id);
        }
    }
    setIf(env, "ALICEHUB_SYSTEM3_DATA_DIR", req.assetDir);
    if (req.engine == 2 && env.value("ALICEHUB_KEEP_STEAM_OVERLAY") != "1" && env.contains("LD_PRELOAD")) {
        bool changed = false;
        const QString filtered = stripSteamOverlay(env.value("LD_PRELOAD"), &changed);
        if (changed) { if (filtered.isEmpty()) env.remove("LD_PRELOAD"); else env.insert("LD_PRELOAD", filtered); }
    }
    // Desktop-client runtime options (same variables the Windows client exports).
    if (req.fullscreen) env.insert("ALICEHUB_FULLSCREEN", "1");
    if (req.targetFps > 0) env.insert("ALICEHUB_TARGET_FPS", QString::number(req.targetFps));
    if (req.vsync == "on" || req.vsync == "off") env.insert("ALICEHUB_FORCE_VSYNC", req.vsync);
    if (!req.audioDriver.isEmpty() && req.audioDriver != "auto") env.insert("SDL_AUDIODRIVER", req.audioDriver);
    else if (req.forceDummyAudio && req.dummyAudioFallback) env.insert("SDL_AUDIODRIVER", "dummy");
    env.remove("ALICEHUB_AUDIO_MIXER");
    if (req.engine == 2 || req.engine == 1) {
        const int mixMaster = std::clamp(req.audioMixerMaster, 0, 150);
        const int mixBgm = std::clamp(req.audioMixerBgm, 0, 200);
        const int mixSe = std::clamp(req.audioMixerSe, 0, 200);
        const int mixVoice = std::clamp(req.audioMixerVoice, 0, 200);
        const int mixMask = req.audioMixerMuteMask & 0x0f;
        if (mixMaster != 100 || mixBgm != 100 || mixSe != 100 || mixVoice != 100 || mixMask != 0) {
            env.insert("ALICEHUB_AUDIO_MIXER",
                       QStringLiteral("%1,%2,%3,%4,%5").arg(mixMaster).arg(mixBgm).arg(mixSe).arg(mixVoice).arg(mixMask));
        }
    }
    const bool rendererOverride = req.engine != 2 && !req.renderer2D.isEmpty() && req.renderer2D != "auto";
    if (rendererOverride) env.insert("SDL_RENDER_DRIVER", req.renderer2D);
    if (req.engine == 1 && !req.soundFont.isEmpty() && QFileInfo(req.soundFont).isFile()) env.insert("XSYSTEM35_SOUNDFONT", req.soundFont);
    env.insert("ALICEHUB_LAUNCHER_PID", QString::number(QCoreApplication::applicationPid()));
    setIf(env, "ALICEHUB_INSTANCE_ID", req.instanceId);
    setIf(env, "ALICEHUB_RUNTIME_IPC_DIR", req.ipcDir);
    setIf(env, "ALICEHUB_PERF_TELEMETRY_FILE", req.perfFile);
    if (req.engine != 0 && req.gameSpeed != 100 && req.gameSpeed >= 50 && req.gameSpeed <= 500) env.insert("ALICEHUB_GAME_SPEED", QString::number(req.gameSpeed));
    if (req.engine != 0 && req.ctrlSkip) env.insert("ALICEHUB_CTRL_SKIP", "1");
    if (req.engine == 2) {
        env.insert("ALICEHUB_SHADER_CACHE", req.shaderCacheEnabled ? QStringLiteral("1") : QStringLiteral("0"));
        if (req.shaderCacheEnabled)
            env.insert("ALICEHUB_SHADER_CACHE_DIR", req.root + QStringLiteral("/.cache/shader_cache"));
        else
            env.remove("ALICEHUB_SHADER_CACHE_DIR");
    }
    if (req.engine == 1 && req.system35Locks) env.insert("ALICEHUB_S35_LOCK_MASK", QString::number(req.system35Locks));
    if (req.engine == 0 && req.system3Locks) env.insert("ALICEHUB_SYS3_MODIFIER_LOCKS", QString::number(req.system3Locks));
    // Developer overrides (Android DeveloperConfig parity).
    if (req.fullLog) {
        if (!dryRun)
            QDir().mkpath(req.root + QStringLiteral("/logs"));
        env.insert("ALICEHUB_FULL_LOG_PATH", req.root + QStringLiteral("/logs/full_debug.log"));
        env.insert("ALICEHUB_VERBOSE_LOG", QStringLiteral("1"));
    }
    if (req.sdlVerbose) env.insert("ALICEHUB_SDL_VERBOSE", QStringLiteral("1"));
    if (req.glesDebug) env.insert("ALICEHUB_GLES_DEBUG", QStringLiteral("1"));
    if (req.resumeTrace) env.insert("ALICEHUB_RESUME_TRACE", QStringLiteral("1"));
    if (req.forceRgbaFbo) env.insert("ALICEHUB_FORCE_RGBA_FBO", QStringLiteral("1"));
    const int logLv = std::clamp(req.sys35LogLevel, 0, 5);
    if (logLv > 0) env.insert("ALICEHUB_ENGINE_LOG_LEVEL", QString::number(logLv));
    if (!req.translationSocket.isEmpty()) {
        env.insert("ALICEHUB_TRANSLATION_PIPE", req.translationSocket);
        env.insert("ALICEHUB_TRANSLATION_MODE", req.translationMode == "inject" ? "inject" : "subtitles");
        if (req.translationTimeout > 0) env.insert("ALICEHUB_TRANSLATION_TIMEOUT", QString::number(req.translationTimeout));
    }
    p.env = env;

    const QString enc = (req.engine == 2 || req.engine == 1) ? Core::encodingCli(Core::encoding(p.gameDir)) : QString();
    const QStringList extra = splitExtraArgs(req.extraArgs);
    p.program = req.engineBinary;
    if (req.engine == 2) {
        const QString saveFmt = req.sys4SaveFormat.trimmed().compare(QLatin1String("json"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("json") : QStringLiteral("rsm");
        p.args << "--save-folder" << p.saveDir << (QStringLiteral("--save-format=") + saveFmt) << "--joypad";
        if (req.sys4Echo) p.args << "--echo-message";
        if (!enc.isEmpty()) p.args << "--encoding" << enc;
        if (!req.customFont.isEmpty() && QFileInfo(req.customFont).isFile())
            p.args << "--font-gothic" << req.customFont << "--font-mincho" << req.customFont;
        if (!extra.isEmpty()) p.args << extra;
        p.args << p.target;
    } else if (req.engine == 1) {
        p.args << "-gamedir" << p.target << "-savedir" << p.saveDir;
        const QString gr = xsystem35Descriptor(p.gameDir);
        if (!gr.isEmpty()) p.args << "-gamefile" << gr;
        if (!req.customFont.isEmpty() && QFileInfo(req.customFont).isFile())
            p.args << "-ttfont_gothic" << req.customFont << "-ttfont_mincho" << req.customFont;
        if (!enc.isEmpty()) p.args << "-encoding" << enc;
        if (rendererOverride) p.args << "-renderer" << req.renderer2D;
        if (req.midiMode == "disabled") p.args << "-M0";
        else if (!env.value("XSYSTEM35_SOUNDFONT").isEmpty()) p.args << "-Me";
        if (req.fullscreen) p.args << "-fullscreen";
        if (logLv > 0) p.args << "-debuglv" << QString::number(logLv);
        if (!extra.isEmpty()) p.args << extra;
    } else {
        p.args << "-gamedir" << p.target << "-savedir" << p.saveDir + '/';
        if (!extra.isEmpty()) p.args << extra;
    }
    return p;
}
