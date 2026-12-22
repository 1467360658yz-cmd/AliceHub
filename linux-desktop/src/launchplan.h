#pragma once
// Engine launch planning. Mirrors hub_launch_game() in cmake/switch/hub/platform_linux.c:
// validate_engine_target -> prepare_linux_save -> env overrides -> per-engine argv. The plan is
// pure data so it can be unit-tested and then handed to QProcess (no fork/exec here).
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

struct LaunchRequest {
    int engine = 2;
    QString name;                  // folder name under <root>/<engine>/games
    QString root;                  // data root (hub_root)
    QString engineBinary;          // resolved executable
    QString assetDir;              // fonts / soundfonts / engine data
    bool fullscreen = false;       // ALICEHUB_FULLSCREEN
    int targetFps = 0;             // ALICEHUB_TARGET_FPS (0 = engine default)
    QString vsync = "auto";       // ALICEHUB_FORCE_VSYNC on|off (auto = unset)
    QString audioDriver = "auto"; // SDL_AUDIODRIVER (auto = unset)
    bool dummyAudioFallback = true; // AutoFallbackToDummyAudio: use the dummy driver when no output device exists
    bool forceDummyAudio = false;  // set by the launcher after probing (AudioProbe) when the fallback applies
    QString renderer2D = "auto";  // System 3 / 3.5 SDL renderer (xsystem35: -renderer, both: SDL_RENDER_DRIVER)
    QString midiMode = "auto";    // xsystem35: auto | soundfont (-Me) | disabled (-M0)
    QString soundFont;             // custom SoundFont overriding the bundled TimGM6mb.sf2
    QString customFont;            // PerGameFonts: xsystem4 --font-gothic/--font-mincho, xsystem35 -ttfont_*
    QString instanceId;            // ALICEHUB_INSTANCE_ID (local:<engine>:<name>)
    QString ipcDir;                // ALICEHUB_RUNTIME_IPC_DIR (runtime-control mailbox), empty = disabled
    QString perfFile;              // ALICEHUB_PERF_TELEMETRY_FILE
    int gameSpeed = 100;           // ALICEHUB_GAME_SPEED (50..500, 100 = unset)
    bool ctrlSkip = false;         // ALICEHUB_CTRL_SKIP
    bool shaderCacheEnabled = true; // System 4 ALICEHUB_SHADER_CACHE / ALICEHUB_SHADER_CACHE_DIR
    quint32 system35Locks = 0;     // ALICEHUB_S35_LOCK_MASK
    quint32 system3Locks = 0;      // ALICEHUB_SYS3_MODIFIER_LOCKS
    int fontScale = 100;           // XSYS4_FONT_SCALE / XSYS35_FONT_SCALE (75..160)
    int letterSpacing = 100;       // XSYS4_LETTER_SPACING / XSYS35_LETTER_SPACING (50..200)
    int lineSpacing = 100;         // XSYS4_LINE_SPACING / XSYS35_LINE_SPACING (50..200)
    bool overflowGuard = true;     // XSYS4_OVERFLOW_GUARD / XSYS35_OVERFLOW_GUARD
    int scrollbarScale = 100;      // XSYS4_SCROLLBAR_SCALE (75..300)
    int audioMixerMaster = 100;    // ALICEHUB_AUDIO_MIXER (System 4 & System 3.5)
    int audioMixerBgm = 100;
    int audioMixerSe = 100;
    int audioMixerVoice = 100;
    int audioMixerMuteMask = 0;
    bool fullLog = false;          // ALICEHUB_FULL_LOG_PATH + ALICEHUB_VERBOSE_LOG=1
    bool sdlVerbose = false;       // ALICEHUB_SDL_VERBOSE=1
    bool glesDebug = false;        // ALICEHUB_GLES_DEBUG=1
    bool resumeTrace = false;      // ALICEHUB_RESUME_TRACE=1
    bool sys4Echo = false;         // xsystem4: --echo-message
    int sys35LogLevel = 0;         // 0..5 -> xsystem35: -debuglv <N>
    bool forceRgbaFbo = false;     // ALICEHUB_FORCE_RGBA_FBO=1
    QString sys4SaveFormat = "rsm"; // xsystem4: --save-format=rsm|json
    QString extraArgs;             // shell-token split extra CLI arguments
    QString translationSocket;     // ALICEHUB_TRANSLATION_PIPE (AF_UNIX path)
    QString translationMode;       // inject | subtitles
    int translationTimeout = 0;    // ALICEHUB_TRANSLATION_TIMEOUT (seconds)
    QProcessEnvironment baseEnv = QProcessEnvironment::systemEnvironment();
    qint64 errorTag = 0;           // suffix for ALICEHUB_ERROR_FILE (pid of the launcher by default)
};

struct LaunchPlan {
    QString error;                 // non-empty: refuse to launch (same messages as the hub)
    QString program;
    QStringList args;
    QProcessEnvironment env;
    QString gameDir, target, saveDir, errorFile;
    bool ok() const { return error.isEmpty(); }
};

namespace Launch {
// Returns an error string (empty on success) and fills target (System 4: launcher ini / .ain;
// System 3 / 3.5: the game directory).
QString validateTarget(int engine, const QString &gameDir, QString *target, bool *usesDsr = nullptr);
int detectEngine(const QString &dir);              // 2, 1, 0 or -1 when nothing launchable is found
QString xsystem35Descriptor(const QString &gameDir); // case-insensitive xsystem35.gr leaf, or empty
QString stripSteamOverlay(const QString &preload, bool *changed);
QStringList splitExtraArgs(const QString &raw);
QString saveDirFor(const QString &root, int engine, const QString &name, const QString &gameDir, const QString &target);
LaunchPlan plan(const LaunchRequest &req, bool dryRun = false);
}
