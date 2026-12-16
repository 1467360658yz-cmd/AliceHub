#include "testutil.h"
#include "appsettings.h"
#include "corebridge.h"
#include "enginelauncher.h"
#include "launchplan.h"
#include "runtimecontrol.h"
#include <QTemporaryDir>
#include "paths.h"
#include <QProcessEnvironment>
#include <QSignalSpy>

// Stub engine: records argv, the AliceHub-related environment and the working directory, then
// optionally reports a startup error through ALICEHUB_ERROR_FILE exactly like the real engines.
static const char *kStub = R"SH(#!/bin/sh
out="$ALICEHUB_ROOT/stub-$(basename "$0").log"
{
  for a in "$@"; do printf 'ARG=%s\n' "$a"; done
  env | grep -E '^(ALICEHUB_|XSYSTEM|XSYS4_|XSYS35_|SDL_AUDIODRIVER|SDL_RENDER_DRIVER|LD_PRELOAD)' | sort
  printf 'PWD=%s\n' "$(pwd)"
} > "$out"
if [ -n "$STUB_FAIL" ]; then printf 'stub failure: %s\n' "$STUB_FAIL" > "$ALICEHUB_ERROR_FILE"; exit 3; fi
exit 0
)SH";

class TstLaunchPlan : public QObject
{
    Q_OBJECT
    QTemporaryDir m_engines;

    LaunchRequest req(int engine, const QString &name)
    {
        LaunchRequest r;
        r.engine = engine;
        r.name = name;
        r.root = Paths::dataRoot();
        r.engineBinary = m_engines.path() + '/' + Core::engineId(engine);
        r.assetDir = m_engines.path() + "/assets";
        r.baseEnv = QProcessEnvironment();
        r.errorTag = 4242;
        return r;
    }
    static QStringList logArgs(const QByteArray &log)
    {
        QStringList a;
        for (const QByteArray &l : log.split('\n')) if (l.startsWith("ARG=")) a << QString::fromUtf8(l.mid(4));
        return a;
    }
    static QString logValue(const QByteArray &log, const QByteArray &key)
    {
        for (const QByteArray &l : log.split('\n')) if (l.startsWith(key + '=')) return QString::fromUtf8(l.mid(key.size() + 1));
        return {};
    }
private slots:
    void initTestCase()
    {
        for (int e = 0; e < 3; ++e) {
            const QString p = m_engines.path() + '/' + Core::engineId(e);
            QVERIFY(TestUtil::put(p, kStub));
            QVERIFY(QFile::setPermissions(p, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        }
        QVERIFY(TestUtil::put(m_engines.path() + "/assets/fonts/VL-Gothic-Regular.ttf", "font"));
        QVERIFY(TestUtil::put(m_engines.path() + "/assets/soundfonts/TimGM6mb.sf2", "sf2"));
        qputenv("ALICEHUB_ENGINE_DIR", m_engines.path().toLocal8Bit());
        qputenv("ALICEHUB_SKIP_AUDIO_PROBE", "1");
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Four")));
        QVERIFY(TestUtil::makeSystem35(TestUtil::gameDir(1, "ThreeFive")));
        QVERIFY(TestUtil::makeSystem3(TestUtil::gameDir(0, "Three")));
    }

    void validateTargets()
    {
        QString t;
        QVERIFY(Launch::validateTarget(2, TestUtil::gameDir(2, "Four"), &t).isEmpty());
        QVERIFY2(t.endsWith("/Game.ain"), qPrintable(t));
        QVERIFY(Launch::validateTarget(1, TestUtil::gameDir(1, "ThreeFive"), &t).isEmpty());
        QCOMPARE(t, TestUtil::gameDir(1, "ThreeFive"));
        QVERIFY(Launch::validateTarget(0, TestUtil::gameDir(0, "Three"), &t).isEmpty());

        QTemporaryDir bad;
        QCOMPARE(Launch::validateTarget(2, bad.path(), &t), QString("No readable System 4 launcher or script"));
        QCOMPARE(Launch::validateTarget(1, bad.path(), &t), QString("No readable scenario ALD or xsystem35.gr"));
        QVERIFY(Launch::validateTarget(0, bad.path(), &t).startsWith("Missing or invalid System 3"));
        // System 3 header sanity: data sector beyond the file size is rejected.
        QByteArray disk(256, '\0'); disk[0] = 2; disk[2] = 9;
        QVERIFY(TestUtil::put(bad.path() + "/adisk.dat", disk));
        QVERIFY(!Launch::validateTarget(0, bad.path(), &t).isEmpty());
        // System 3.5: empty ALD is not readable; *_chs.ald and case-insensitive names are.
        QVERIFY(TestUtil::put(bad.path() + "/fooSA.ald", ""));
        QVERIFY(!Launch::validateTarget(1, bad.path(), &t).isEmpty());
        QVERIFY(TestUtil::put(bad.path() + "/FOOSB_CHS.ALD", "x"));
        QVERIFY(Launch::validateTarget(1, bad.path(), &t).isEmpty());
    }

    void detectEngine()
    {
        QCOMPARE(Launch::detectEngine(TestUtil::gameDir(2, "Four")), 2);
        QCOMPARE(Launch::detectEngine(TestUtil::gameDir(1, "ThreeFive")), 1);
        QCOMPARE(Launch::detectEngine(TestUtil::gameDir(0, "Three")), 0);
        QTemporaryDir empty;
        QCOMPARE(Launch::detectEngine(empty.path()), -1);
    }

    void descriptorAndOverlay()
    {
        QTemporaryDir d;
        QVERIFY(TestUtil::put(d.path() + "/XSystem35.GR", "x"));
        QCOMPARE(Launch::xsystem35Descriptor(d.path()), QString("XSystem35.GR"));
        bool changed = false;
        QCOMPARE(Launch::stripSteamOverlay("/a/libfoo.so:/s/ubuntu12_64/gameoverlayrenderer.so /b/bar.so", &changed), QString("/a/libfoo.so:/b/bar.so"));
        QVERIFY(changed);
        QCOMPARE(Launch::stripSteamOverlay("/a/libfoo.so", &changed), QString("/a/libfoo.so"));
        QVERIFY(!changed);
    }

    void planSystem4()
    {
        QVERIFY(Core::setEncoding(TestUtil::gameDir(2, "Four"), 1));   // Shift-JIS
        LaunchRequest r = req(2, "Four");
        r.fullscreen = true; r.targetFps = 144; r.vsync = "off"; r.audioDriver = "pipewire";
        r.baseEnv.insert("LD_PRELOAD", "/x/gameoverlayrenderer.so:/y/keep.so");
        const LaunchPlan p = Launch::plan(r);
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.args, (QStringList{"--save-folder", p.saveDir, "--save-format=rsm", "--joypad", "--encoding", "sjis", p.target}));
        QVERIFY(p.saveDir.startsWith(Paths::dataRoot() + "/xsystem4/saves/"));
        QVERIFY(QFileInfo(p.saveDir).isDir());
        QCOMPARE(p.env.value("ALICEHUB_ROOT"), Paths::dataRoot());
        QCOMPARE(p.env.value("ALICEHUB_GAME_DIR"), TestUtil::gameDir(2, "Four"));
        QCOMPARE(p.env.value("ALICEHUB_ERROR_FILE"), Paths::dataRoot() + "/.launch-error-4242");
        QCOMPARE(p.env.value("XSYSTEM4_HOME"), Paths::dataRoot() + "/xsystem4");
        QCOMPARE(p.env.value("XSYS4_MOD_CONFIG_FILE"), Paths::dataRoot() + "/xsystem4/modifier_config.json");
        QCOMPARE(p.env.value("XSYS4_DATA_DIR"), r.assetDir);
        QVERIFY(p.env.value("XSYSTEM4_FONT_GOTHIC").endsWith("fonts/VL-Gothic-Regular.ttf"));
        QVERIFY(!p.env.contains("XSYSTEM4_FONT_MINCHO"));             // optional asset missing -> unset
        QCOMPARE(p.env.value("ALICEHUB_FULLSCREEN"), QString("1"));
        QCOMPARE(p.env.value("ALICEHUB_TARGET_FPS"), QString("144"));
        QCOMPARE(p.env.value("ALICEHUB_FORCE_VSYNC"), QString("off"));
        QCOMPARE(p.env.value("SDL_AUDIODRIVER"), QString("pipewire"));
        QCOMPARE(p.env.value("LD_PRELOAD"), QString("/y/keep.so"));
        QCOMPARE(p.env.value("ALICEHUB_SHADER_CACHE"), QString("1"));
        QCOMPARE(p.env.value("ALICEHUB_SHADER_CACHE_DIR"), Paths::dataRoot() + "/.cache/shader_cache");
        r.shaderCacheEnabled = false;
        const LaunchPlan pNoCache = Launch::plan(r);
        QVERIFY(pNoCache.ok());
        QCOMPARE(pNoCache.env.value("ALICEHUB_SHADER_CACHE"), QString("0"));
        QVERIFY(!pNoCache.env.contains("ALICEHUB_SHADER_CACHE_DIR"));
        QVERIFY(Core::setEncoding(TestUtil::gameDir(2, "Four"), 0));
        QVERIFY(!Launch::plan(req(2, "Four")).args.contains("--encoding"));
    }

    void planSystem35()
    {
        const LaunchPlan p = Launch::plan(req(1, "ThreeFive"));
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.args, (QStringList{"-gamedir", TestUtil::gameDir(1, "ThreeFive"), "-savedir",
                                      Paths::dataRoot() + "/xsystem35/saves/ThreeFive", "-gamefile", "xsystem35.gr", "-Me"}));
        QVERIFY(p.env.value("XSYSTEM35_SOUNDFONT").endsWith("soundfonts/TimGM6mb.sf2"));
        QVERIFY(!p.env.contains("ALICEHUB_FULLSCREEN"));
    }

    void planSystem3()
    {
        const LaunchPlan p = Launch::plan(req(0, "Three"));
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.args, (QStringList{"-gamedir", TestUtil::gameDir(0, "Three"), "-savedir",
                                      Paths::dataRoot() + "/system3/saves/Three/"}));
        QCOMPARE(p.env.value("ALICEHUB_SYSTEM3_DATA_DIR"), req(0, "Three").assetDir);
    }

    // Windows DisplayAudioSettings parity: renderer / MIDI / SoundFont / dummy-audio fallback.
    void planDisplayAudioOverrides()
    {
        LaunchRequest r = req(1, "ThreeFive");
        r.renderer2D = "software";
        r.midiMode = "disabled";
        r.forceDummyAudio = true;
        LaunchPlan p = Launch::plan(r);
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.args.mid(p.args.indexOf("-renderer"), 2), (QStringList{"-renderer", "software"}));
        QVERIFY(p.args.contains("-M0"));
        QVERIFY(!p.args.contains("-Me"));
        QCOMPARE(p.env.value("SDL_RENDER_DRIVER"), QString("software"));
        QCOMPARE(p.env.value("SDL_AUDIODRIVER"), QString("dummy"));
        r.audioDriver = "alsa";                       // an explicit driver wins over the fallback
        QCOMPARE(Launch::plan(r).env.value("SDL_AUDIODRIVER"), QString("alsa"));
        r.dummyAudioFallback = false; r.audioDriver = "auto";
        QVERIFY(!Launch::plan(r).env.contains("SDL_AUDIODRIVER"));

        QTemporaryDir sf;
        const QString custom = sf.path() + "/My.sf2";
        TestUtil::put(custom, "RIFF");
        r = req(1, "ThreeFive");
        r.soundFont = custom;
        p = Launch::plan(r);
        QCOMPARE(p.env.value("XSYSTEM35_SOUNDFONT"), custom);
        QVERIFY(p.args.contains("-Me"));
        r.soundFont = sf.path() + "/missing.sf2";      // missing file -> bundled SoundFont
        QVERIFY(Launch::plan(r).env.value("XSYSTEM35_SOUNDFONT").endsWith("TimGM6mb.sf2"));

        LaunchRequest s4 = req(2, "Four");
        s4.renderer2D = "software";                   // System 4 is GLES only: never overridden
        QVERIFY(!Launch::plan(s4).env.contains("SDL_RENDER_DRIVER"));
        LaunchRequest s3 = req(0, "Three");
        s3.renderer2D = "opengl";
        s3.midiMode = "disabled";                     // MIDI flags are xsystem35 only
        p = Launch::plan(s3);
        QCOMPARE(p.env.value("SDL_RENDER_DRIVER"), QString("opengl"));
        QVERIFY(!p.args.contains("-M0") && !p.args.contains("-renderer"));
    }

    // Runtime control / telemetry / translation environment (Windows EngineLauncher contract).
    void planRuntimeEnvironment()
    {
        LaunchRequest r = req(1, "ThreeFive");
        r.instanceId = "local:xsystem35:ThreeFive";
        r.ipcDir = "/run/user/1/alicehub/ipc-x";
        r.perfFile = r.ipcDir + "/perf.json";
        r.gameSpeed = 250;
        r.ctrlSkip = true;
        r.system35Locks = 0x15;
        r.translationSocket = "/run/user/1/alicehub/AliceHub-translation-0123456789abcdef0123456789abcdef.sock";
        r.translationMode = "inject";
        r.translationTimeout = 7;
        const LaunchPlan p = Launch::plan(r);
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.env.value("ALICEHUB_INSTANCE_ID"), r.instanceId);
        QCOMPARE(p.env.value("ALICEHUB_RUNTIME_IPC_DIR"), r.ipcDir);
        QCOMPARE(p.env.value("ALICEHUB_PERF_TELEMETRY_FILE"), r.perfFile);
        QCOMPARE(p.env.value("ALICEHUB_GAME_SPEED"), QString("250"));
        QCOMPARE(p.env.value("ALICEHUB_CTRL_SKIP"), QString("1"));
        QCOMPARE(p.env.value("ALICEHUB_S35_LOCK_MASK"), QString("21"));
        QCOMPARE(p.env.value("ALICEHUB_TRANSLATION_PIPE"), r.translationSocket);
        QCOMPARE(p.env.value("ALICEHUB_TRANSLATION_MODE"), QString("inject"));
        QCOMPARE(p.env.value("ALICEHUB_TRANSLATION_TIMEOUT"), QString("7"));
        QCOMPARE(p.env.value("ALICEHUB_LAUNCHER_PID").toLongLong(), QCoreApplication::applicationPid());

        LaunchRequest d = req(2, "Four");             // defaults export nothing
        d.system35Locks = 3;                           // lock mask is System 3.5 only
        const LaunchPlan q = Launch::plan(d);
        for (const char *k : {"ALICEHUB_GAME_SPEED", "ALICEHUB_CTRL_SKIP", "ALICEHUB_S35_LOCK_MASK", "ALICEHUB_SYS3_MODIFIER_LOCKS",
                              "ALICEHUB_RUNTIME_IPC_DIR", "ALICEHUB_TRANSLATION_PIPE", "ALICEHUB_PERF_TELEMETRY_FILE"})
            QVERIFY2(!q.env.contains(k), k);
        d.gameSpeed = 900;                             // out of range -> ignored
        QVERIFY(!Launch::plan(d).env.contains("ALICEHUB_GAME_SPEED"));

        // System 3 locks export ALICEHUB_SYS3_MODIFIER_LOCKS and never export speed / skip.
        LaunchRequest s3 = req(0, "Three");
        s3.gameSpeed = 200;
        s3.ctrlSkip = true;
        s3.system3Locks = 0x0b;
        const LaunchPlan p3 = Launch::plan(s3);
        QVERIFY2(p3.ok(), qPrintable(p3.error));
        QCOMPARE(p3.env.value("ALICEHUB_SYS3_MODIFIER_LOCKS"), QString("11"));
        QVERIFY(!p3.env.contains("ALICEHUB_GAME_SPEED"));
        QVERIFY(!p3.env.contains("ALICEHUB_CTRL_SKIP"));
        QVERIFY(!p3.env.contains("ALICEHUB_S35_LOCK_MASK"));
    }

    void planUpscalerEnvVars()
    {
        const QString dir = TestUtil::gameDir(2, "Four");
        QVERIFY(Core::setUpscalerConfig(dir, Core::upscalerDefaults(0)));
        const LaunchPlan off = Launch::plan(req(2, "Four"));
        QVERIFY2(off.ok(), qPrintable(off.error));
        QCOMPARE(off.env.value("ALICEHUB_UPSCALER"), QString("default"));
        for (const char *k : {"ALICEHUB_UPSCALER_STRENGTH", "ALICEHUB_UPSCALER_DEBLUR",
                              "ALICEHUB_UPSCALER_EDGE_THRESHOLD", "ALICEHUB_UPSCALER_SOFTNESS",
                              "ALICEHUB_UPSCALER_ANTI_RING", "ALICEHUB_UPSCALER_VIBRANCE",
                              "ALICEHUB_UPSCALER_GAMMA", "ALICEHUB_UPSCALER_MIN_SCALE"})
            QVERIFY2(!off.env.contains(k), k);

        QVERIFY(Core::setUpscalerConfig(dir, QVariantMap{
            {"mode", 1}, {"strength", 130}, {"deblur", 45}, {"edgeThreshold", 20},
            {"softness", 10}, {"antiRing", true}, {"vibrance", 15}, {"gamma", 105}, {"minScale", 140}
        }));
        const LaunchPlan on = Launch::plan(req(2, "Four"));
        QVERIFY2(on.ok(), qPrintable(on.error));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER"), QString("anime4k"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_STRENGTH"), QString("130"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_DEBLUR"), QString("45"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_EDGE_THRESHOLD"), QString("20"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_SOFTNESS"), QString("10"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_ANTI_RING"), QString("1"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_VIBRANCE"), QString("15"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_GAMMA"), QString("105"));
        QCOMPARE(on.env.value("ALICEHUB_UPSCALER_MIN_SCALE"), QString("140"));
        QVERIFY(Core::setUpscalerConfig(dir, Core::upscalerDefaults(0)));
    }

    void planSystem4UiScaleEnvVars()
    {
        LaunchRequest r = req(2, "Four");
        r.instanceId = "local:xsystem4:Four";
        r.fontScale = 135;
        r.scrollbarScale = 220;
        const LaunchPlan p = Launch::plan(r);
        QVERIFY2(p.ok(), qPrintable(p.error));
        QCOMPARE(p.env.value("XSYS4_MOD_GAME_KEY"), QString("local:xsystem4:Four"));
        QCOMPARE(p.env.value("XSYS4_FONT_SCALE"), QString("135"));
        QCOMPARE(p.env.value("XSYS4_SCROLLBAR_SCALE"), QString("220"));
        QCOMPARE(p.env.value("XSYS4_LAUNCHER_UI_SCALE"), QString("1"));

        // Clamping + fallback to folder name when instanceId is empty.
        LaunchRequest clamped = req(2, "Four");
        clamped.fontScale = 999;
        clamped.scrollbarScale = 10;
        const LaunchPlan pc = Launch::plan(clamped);
        QCOMPARE(pc.env.value("XSYS4_MOD_GAME_KEY"), QString("Four"));
        QCOMPARE(pc.env.value("XSYS4_FONT_SCALE"), QString("160"));
        QCOMPARE(pc.env.value("XSYS4_SCROLLBAR_SCALE"), QString("75"));

        // Non-System 4 engines do not emit XSYS4 UI scale vars, and System 3.5 emits XSYS35_FONT_SCALE only when != 100.
        LaunchRequest r35Default = req(1, "ThreeFive");
        r35Default.baseEnv.insert("XSYS35_FONT_SCALE", "145");
        r35Default.baseEnv.insert("XSYS4_FONT_SCALE", "150");
        const LaunchPlan p35 = Launch::plan(r35Default);
        QVERIFY(!p35.env.contains("XSYS4_LAUNCHER_UI_SCALE"));
        QVERIFY(!p35.env.contains("XSYS4_FONT_SCALE"));
        QVERIFY(!p35.env.contains("XSYS4_SCROLLBAR_SCALE"));
        QVERIFY(!p35.env.contains("XSYS35_FONT_SCALE"));

        LaunchRequest r35Scaled = req(1, "ThreeFive");
        r35Scaled.fontScale = 135;
        const LaunchPlan p35Scaled = Launch::plan(r35Scaled);
        QVERIFY2(p35Scaled.ok(), qPrintable(p35Scaled.error));
        QCOMPARE(p35Scaled.env.value("XSYS35_FONT_SCALE"), QString("135"));
        QVERIFY(!p35Scaled.env.contains("XSYS4_FONT_SCALE"));

        r35Scaled.fontScale = 999;
        QCOMPARE(Launch::plan(r35Scaled).env.value("XSYS35_FONT_SCALE"), QString("160"));
        r35Scaled.fontScale = 10;
        QCOMPARE(Launch::plan(r35Scaled).env.value("XSYS35_FONT_SCALE"), QString("75"));

        // Non-System 3.5 engines strip stale inherited XSYS35_FONT_SCALE.
        LaunchRequest s4Stale = req(2, "Four");
        s4Stale.baseEnv.insert("XSYS35_FONT_SCALE", "140");
        QVERIFY(!Launch::plan(s4Stale).env.contains("XSYS35_FONT_SCALE"));
        LaunchRequest s3Stale = req(0, "Three");
        s3Stale.fontScale = 130;
        s3Stale.baseEnv.insert("XSYS35_FONT_SCALE", "140");
        QVERIFY(!Launch::plan(s3Stale).env.contains("XSYS35_FONT_SCALE"));
    }

    void planAudioMixerEnvVars()
    {
        // Defaults omit ALICEHUB_AUDIO_MIXER and strip any stale inherited value.
        LaunchRequest s4Def = req(2, "Four");
        s4Def.baseEnv.insert("ALICEHUB_AUDIO_MIXER", "80,80,80,80,1");
        QVERIFY(!Launch::plan(s4Def).env.contains("ALICEHUB_AUDIO_MIXER"));

        LaunchRequest s35Def = req(1, "ThreeFive");
        s35Def.baseEnv.insert("ALICEHUB_AUDIO_MIXER", "80,80,80,80,1");
        QVERIFY(!Launch::plan(s35Def).env.contains("ALICEHUB_AUDIO_MIXER"));

        // Non-default values emit clamped "master,bgm,se,voice,muteMask" for System 4 and System 3.5.
        LaunchRequest s4Mix = req(2, "Four");
        s4Mix.audioMixerMaster = 120;
        s4Mix.audioMixerBgm = 60;
        s4Mix.audioMixerSe = 100;
        s4Mix.audioMixerVoice = 135;
        s4Mix.audioMixerMuteMask = 2;
        const LaunchPlan p4 = Launch::plan(s4Mix);
        QVERIFY2(p4.ok(), qPrintable(p4.error));
        QCOMPARE(p4.env.value("ALICEHUB_AUDIO_MIXER"), QStringLiteral("120,60,100,135,2"));

        LaunchRequest s35Mix = req(1, "ThreeFive");
        s35Mix.audioMixerMaster = 999;
        s35Mix.audioMixerBgm = -5;
        s35Mix.audioMixerSe = 250;
        s35Mix.audioMixerVoice = 140;
        s35Mix.audioMixerMuteMask = 0xFF;
        const LaunchPlan p35 = Launch::plan(s35Mix);
        QVERIFY2(p35.ok(), qPrintable(p35.error));
        QCOMPARE(p35.env.value("ALICEHUB_AUDIO_MIXER"), QStringLiteral("150,0,200,140,15"));

        // System 3 never emits ALICEHUB_AUDIO_MIXER even if configured or inherited.
        LaunchRequest s3Mix = req(0, "Three");
        s3Mix.audioMixerMaster = 80;
        s3Mix.baseEnv.insert("ALICEHUB_AUDIO_MIXER", "80,80,80,80,1");
        QVERIFY(!Launch::plan(s3Mix).env.contains("ALICEHUB_AUDIO_MIXER"));
    }

    void planDeveloperSettingsAndExtraArgs()
    {
        QCOMPARE(Launch::splitExtraArgs("  --flag \"two words\" 'single\\quote' a\\ b "),
                 (QStringList{"--flag", "two words", "single\\quote", "a b"}));
        QVERIFY(Launch::splitExtraArgs("   ").isEmpty());

        LaunchRequest s4 = req(2, "Four");
        s4.targetFps = 0;
        s4.fullLog = true;
        s4.sdlVerbose = true;
        s4.glesDebug = true;
        s4.resumeTrace = true;
        s4.forceRgbaFbo = true;
        s4.sys4Echo = true;
        s4.sys4SaveFormat = "json";
        s4.extraArgs = "--debug \"--name=Rance X\"";
        const LaunchPlan p4 = Launch::plan(s4);
        QVERIFY2(p4.ok(), qPrintable(p4.error));
        QVERIFY(!p4.env.contains("ALICEHUB_TARGET_FPS"));
        QCOMPARE(p4.env.value("ALICEHUB_FULL_LOG_PATH"), Paths::dataRoot() + "/logs/full_debug.log");
        QCOMPARE(p4.env.value("ALICEHUB_VERBOSE_LOG"), QString("1"));
        QCOMPARE(p4.env.value("ALICEHUB_SDL_VERBOSE"), QString("1"));
        QCOMPARE(p4.env.value("ALICEHUB_GLES_DEBUG"), QString("1"));
        QCOMPARE(p4.env.value("ALICEHUB_RESUME_TRACE"), QString("1"));
        QCOMPARE(p4.env.value("ALICEHUB_FORCE_RGBA_FBO"), QString("1"));
        QVERIFY(p4.args.contains("--save-format=json"));
        QVERIFY(!p4.args.contains("--save-format=rsm"));
        QVERIFY(p4.args.contains("--echo-message"));
        QVERIFY(p4.args.indexOf("--debug") >= 0 && p4.args.indexOf("--debug") < p4.args.indexOf(p4.target));
        QVERIFY(p4.args.contains("--name=Rance X"));
        QCOMPARE(p4.args.last(), p4.target);

        LaunchRequest s35 = req(1, "ThreeFive");
        s35.fullscreen = true;
        s35.targetFps = 144;
        s35.sys35LogLevel = 4;
        s35.extraArgs = "-noantialias";
        const LaunchPlan p35 = Launch::plan(s35);
        QVERIFY2(p35.ok(), qPrintable(p35.error));
        QCOMPARE(p35.env.value("ALICEHUB_FULLSCREEN"), QString("1"));
        QCOMPARE(p35.env.value("ALICEHUB_TARGET_FPS"), QString("144"));
        QCOMPARE(p35.env.value("ALICEHUB_ENGINE_LOG_LEVEL"), QString("4"));
        QVERIFY(p35.args.contains("-fullscreen"));
        QCOMPARE(p35.args.mid(p35.args.indexOf("-debuglv"), 2), (QStringList{"-debuglv", "4"}));
        QVERIFY(p35.args.contains("-noantialias"));
    }

    // Per-game overrides + persisted runtime prefs reach the real process through EngineLauncher.
    void launchUsesOverridesAndPrefs()
    {
        AppSettings s;
        s.setTargetFps(60);
        const QString key = Core::describe(Paths::dataRoot(), 1, "ThreeFive").instanceId;
        QVERIFY(!key.isEmpty());
        s.setGameOverride(key, QVariantMap{{"TargetFps", 120}, {"Renderer2D", "software"}, {"MidiMode", "disabled"}});
        Runtime::Prefs prefs; prefs.speed = 200; prefs.system35Locks = 6; prefs.fontScale = 135;
        prefs.mixerMaster = 125; prefs.mixerBgm = 70; prefs.mixerSe = 110; prefs.mixerVoice = 100; prefs.mixerMuteMask = 2;
        QVERIFY(Runtime::savePrefs(Paths::dataRoot(), key, prefs));
        EngineLauncher l(&s);
        QSignalSpy done(&l, &EngineLauncher::gameFinished);
        QVERIFY(l.launch(1, "ThreeFive").isEmpty());
        QVERIFY(done.count() == 1 || done.wait(10000));
        const QByteArray log = TestUtil::slurp(Paths::dataRoot() + "/stub-xsystem35.log");
        QCOMPARE(logValue(log, "ALICEHUB_TARGET_FPS"), QString("120"));
        QCOMPARE(logValue(log, "SDL_RENDER_DRIVER"), QString("software"));
        QCOMPARE(logValue(log, "ALICEHUB_GAME_SPEED"), QString("200"));
        QCOMPARE(logValue(log, "ALICEHUB_S35_LOCK_MASK"), QString("6"));
        QCOMPARE(logValue(log, "XSYS35_FONT_SCALE"), QString("135"));
        QCOMPARE(logValue(log, "ALICEHUB_AUDIO_MIXER"), QString("125,70,110,100,2"));
        QCOMPARE(logValue(log, "ALICEHUB_INSTANCE_ID"), key);
        QVERIFY(logValue(log, "ALICEHUB_RUNTIME_IPC_DIR").startsWith(Runtime::ipcRoot()));
        QVERIFY(!QFileInfo::exists(logValue(log, "ALICEHUB_RUNTIME_IPC_DIR")));   // removed after exit
        QVERIFY(logArgs(log).contains("-M0"));
        QVERIFY(QFileInfo::exists(l.engineLogPath()));                           // engine output captured
        s.setGameOverride(key, {});
        Runtime::savePrefs(Paths::dataRoot(), key, Runtime::Prefs{});
    }

    void planErrors()
    {
        LaunchRequest r = req(2, "Four");
        r.engineBinary = "/nonexistent/xsystem4";
        QVERIFY(Launch::plan(r).error.startsWith("Engine executable not found"));
        QCOMPARE(Launch::plan(req(2, "Missing")).error, QString("No readable System 4 launcher or script"));
    }

    // End-to-end through QProcess with the stub engines (no game data needed).
    void launchStubEngines_data()
    {
        QTest::addColumn<int>("engine");
        QTest::addColumn<QString>("name");
        QTest::newRow("xsystem4") << 2 << "Four";
        QTest::newRow("xsystem35") << 1 << "ThreeFive";
        QTest::newRow("system3") << 0 << "Three";
    }
    void launchStubEngines()
    {
        QFETCH(int, engine);
        QFETCH(QString, name);
        AppSettings s;
        s.setTargetFps(90);
        EngineLauncher l(&s);
        QVERIFY(l.engineAvailable(engine));
        QSignalSpy done(&l, &EngineLauncher::gameFinished);
        const QString err = l.launch(engine, name);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QVERIFY(l.isRunning(TestUtil::gameDir(engine, name)) || done.count() == 1);
        QVERIFY(done.count() == 1 || done.wait(10000));
        QCOMPARE(done.at(0).at(1).toInt(), 0);
        QVERIFY(!l.isRunning(TestUtil::gameDir(engine, name)));

        const QByteArray log = TestUtil::slurp(Paths::dataRoot() + "/stub-" + Core::engineId(engine) + ".log");
        QVERIFY(!log.isEmpty());
        const QVariantMap preview = l.preview(engine, name);
        QCOMPARE(logArgs(log), preview.value("args").toStringList());
        QCOMPARE(logValue(log, "ALICEHUB_GAME_DIR"), TestUtil::gameDir(engine, name));
        QCOMPARE(logValue(log, "ALICEHUB_TARGET_FPS"), QString("90"));
        QCOMPARE(QDir(logValue(log, "PWD")).canonicalPath(), QDir(TestUtil::gameDir(engine, name)).canonicalPath());
    }

    void launchReportsEngineError()
    {
        qputenv("STUB_FAIL", "missing font");
        AppSettings s;
        EngineLauncher l(&s);
        QSignalSpy done(&l, &EngineLauncher::gameFinished);
        QVERIFY(l.launch(0, "Three").isEmpty());
        QVERIFY(done.wait(10000));
        QCOMPARE(done.at(0).at(1).toInt(), 3);
        QCOMPARE(done.at(0).at(3).toString(), QString("stub failure: missing font"));
        qunsetenv("STUB_FAIL");
    }

    void launchRefusesInvalidGame()
    {
        AppSettings s;
        EngineLauncher l(&s);
        QDir().mkpath(TestUtil::gameDir(1, "Empty"));
        QCOMPARE(l.launch(1, "Empty"), QString("No readable scenario ALD or xsystem35.gr"));
        QVERIFY(l.running().isEmpty());
    }
};

ALICEHUB_TEST_MAIN(TstLaunchPlan)
#include "tst_launchplan.moc"
