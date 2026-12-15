#include "launchplan.h"
#include "corebridge.h"
#include "desktop_core.h"
extern "C" bool hub_save_recover(const char *destination);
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

LaunchPlan Launch::plan(const LaunchRequest &req)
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
    if (p.saveDir.isEmpty() || !QDir().mkpath(p.saveDir) || !hub_save_recover(b(p.saveDir).constData()) ||
        !QDir().mkpath(p.saveDir)) {
        p.error = QStringLiteral("Cannot create a writable save folder");
        return p;
    }
    p.errorFile = req.root + QStringLiteral("/.launch-error-%1").arg(req.errorTag ? req.errorTag : QCoreApplication::applicationPid());
    QFile::remove(p.errorFile);

    const QString xs4Home = req.root + QStringLiteral("/xsystem4");
    QDir().mkpath(xs4Home);

    QProcessEnvironment env = req.baseEnv;
    env.insert("ALICEHUB_ROOT", req.root);
    setIf(env, "ALICEHUB_ASSET_DIR", req.assetDir);
    env.insert("ALICEHUB_GAME_DIR", p.gameDir);
    const int up = hub_game_upscaler_get(b(p.gameDir).constData());
    if (const char *v = hub_upscaler_value(HubUpscaler(up))) setIf(env, "ALICEHUB_UPSCALER", QString::fromUtf8(v));
    env.insert("ALICEHUB_ERROR_FILE", p.errorFile);
    env.insert("XSYSTEM4_HOME", xs4Home);
    env.insert("XSYS4_MOD_CONFIG_FILE", xs4Home + QStringLiteral("/modifier_config.json"));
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
    const bool rendererOverride = req.engine != 2 && !req.renderer2D.isEmpty() && req.renderer2D != "auto";
    if (rendererOverride) env.insert("SDL_RENDER_DRIVER", req.renderer2D);
    if (req.engine == 1 && !req.soundFont.isEmpty() && QFileInfo(req.soundFont).isFile()) env.insert("XSYSTEM35_SOUNDFONT", req.soundFont);
    env.insert("ALICEHUB_LAUNCHER_PID", QString::number(QCoreApplication::applicationPid()));
    setIf(env, "ALICEHUB_INSTANCE_ID", req.instanceId);
    setIf(env, "ALICEHUB_RUNTIME_IPC_DIR", req.ipcDir);
    setIf(env, "ALICEHUB_PERF_TELEMETRY_FILE", req.perfFile);
    if (req.gameSpeed != 100 && req.gameSpeed >= 50 && req.gameSpeed <= 500) env.insert("ALICEHUB_GAME_SPEED", QString::number(req.gameSpeed));
    if (req.ctrlSkip) env.insert("ALICEHUB_CTRL_SKIP", "1");
    if (req.engine == 2) {
        env.insert("ALICEHUB_SHADER_CACHE", req.shaderCacheEnabled ? QStringLiteral("1") : QStringLiteral("0"));
        if (req.shaderCacheEnabled)
            env.insert("ALICEHUB_SHADER_CACHE_DIR", req.root + QStringLiteral("/.cache/shader_cache"));
        else
            env.remove("ALICEHUB_SHADER_CACHE_DIR");
    }
    if (req.engine == 1 && req.system35Locks) env.insert("ALICEHUB_S35_LOCK_MASK", QString::number(req.system35Locks));
    if (!req.translationSocket.isEmpty()) {
        env.insert("ALICEHUB_TRANSLATION_PIPE", req.translationSocket);
        env.insert("ALICEHUB_TRANSLATION_MODE", req.translationMode == "inject" ? "inject" : "subtitles");
        if (req.translationTimeout > 0) env.insert("ALICEHUB_TRANSLATION_TIMEOUT", QString::number(req.translationTimeout));
    }
    p.env = env;

    const QString enc = (req.engine == 2 || req.engine == 1) ? Core::encodingCli(Core::encoding(p.gameDir)) : QString();
    p.program = req.engineBinary;
    if (req.engine == 2) {
        p.args << "--save-folder" << p.saveDir << "--save-format=rsm" << "--joypad";
        if (!enc.isEmpty()) p.args << "--encoding" << enc;
        if (!req.customFont.isEmpty() && QFileInfo(req.customFont).isFile())
            p.args << "--font-gothic" << req.customFont << "--font-mincho" << req.customFont;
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
    } else {
        p.args << "-gamedir" << p.target << "-savedir" << p.saveDir + '/';
    }
    return p;
}
