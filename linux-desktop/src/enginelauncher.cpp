#include "enginelauncher.h"
#include "appsettings.h"
#include "async.h"
#include "audioprobe.h"
#include "controllers.h"
#include "corebridge.h"
#include "launchplan.h"
#include "paths.h"
#include "runtimecontrol.h"
#include "translation.h"
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QTimer>
#include <QUrl>
#include <atomic>

namespace {
std::atomic<qint64> g_launchErrorSeq{0};
}

EngineLauncher::EngineLauncher(AppSettings *s, QObject *parent) : QObject(parent), m_settings(s) {}

EngineLauncher::~EngineLauncher()
{
    // Games are independent processes: detach instead of killing them when the launcher quits.
    for (const Run &r : std::as_const(m_runs)) { r.proc->disconnect(this); r.proc->setParent(nullptr); }
}

QObject *EngineLauncher::settingsObject() const { return m_settings; }
bool EngineLauncher::engineAvailable(int engine) const { return !Paths::findEngineBinary(engine).isEmpty(); }
QString EngineLauncher::enginePath(int engine) const { return Paths::findEngineBinary(engine); }
QProcess *EngineLauncher::process(const QString &d) const { return m_runs.value(d).proc; }
RuntimeSession *EngineLauncher::runtimeSession(const QString &d) const { return m_runs.value(d).session; }
QObject *EngineLauncher::session(const QString &d) const { return m_runs.value(d).session; }
QString EngineLauncher::engineLogPath() const { return Paths::logsDir() + QStringLiteral("/engine-latest.log"); }

QVariantList EngineLauncher::sessions() const
{
    QVariantList l;
    for (const Run &r : m_runs) l << QVariant::fromValue<QObject *>(r.session);
    return l;
}

LaunchRequest EngineLauncher::request(int engine, const QString &name) const
{
    LaunchRequest r;
    r.engine = engine;
    r.name = name;
    r.root = Paths::dataRoot();
    r.engineBinary = Paths::findEngineBinary(engine);
    r.assetDir = Paths::assetDir();
    const CoreGame g = Core::describe(r.root, engine, name);
    r.instanceId = g.instanceId;
    if (m_settings) {
        const QVariantMap e = m_settings->effectiveDisplayAudio(engine, g.instanceId);
        r.fullscreen = e.value("fullscreen").toBool();
        r.targetFps = e.value("targetFps").toInt();
        r.vsync = e.value("vsync").toString();
        r.audioDriver = e.value("audioDriver").toString();
        r.dummyAudioFallback = e.value("dummyFallback").toBool();
        r.renderer2D = e.value("renderer2D").toString();
        r.midiMode = e.value("midiMode").toString();
        r.soundFont = e.value("soundFont").toString();
        const QString font = m_settings->gameFont(g.instanceId);
        if (!font.isEmpty() && !font.contains('/') && engine != 0) r.customFont = r.root + QStringLiteral("/fonts/") + font;
        r.fullLog = m_settings->devFullLog();
        r.sdlVerbose = m_settings->devSdlVerbose();
        r.glesDebug = m_settings->devGlesDebug();
        r.resumeTrace = m_settings->devResumeTrace();
        r.sys4Echo = m_settings->devSys4Echo();
        r.sys35LogLevel = m_settings->devSys35LogLevel();
        r.forceRgbaFbo = m_settings->devForceRgbaFbo();
        r.sys4SaveFormat = m_settings->devSys4SaveFormat();
        r.extraArgs = m_settings->devExtraArgs();
        r.shaderCacheEnabled = m_settings->shaderCacheEnabled();
    }
    const Runtime::Prefs prefs = Runtime::loadPrefs(r.root, g.instanceId);
    r.gameSpeed = prefs.speed;
    r.system35Locks = prefs.system35Locks;
    r.system3Locks = prefs.system3Locks;
    r.fontScale = (engine == 2 || engine == 1) ? prefs.fontScale : 100;
    r.scrollbarScale = (engine == 2) ? prefs.scrollbarScale : 100;
    if (engine == 2 || engine == 1) {
        r.audioMixerMaster = prefs.mixerMaster;
        r.audioMixerBgm = prefs.mixerBgm;
        r.audioMixerSe = prefs.mixerSe;
        r.audioMixerVoice = prefs.mixerVoice;
        r.audioMixerMuteMask = prefs.mixerMuteMask;
    }
    return r;
}

QVariantMap EngineLauncher::preview(int engine, const QString &name)
{
    LaunchPlan p = Launch::plan(request(engine, name), /*dryRun=*/true);
    if (p.target.isEmpty()) {
        // Still show what would be launched even when e.g. the engine binary is missing.
        const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
        if (Launch::validateTarget(engine, g.path, &p.target).isEmpty() && p.saveDir.isEmpty())
            p.saveDir = Launch::saveDirFor(Paths::dataRoot(), engine, name, g.path, p.target);
        else if (!Launch::validateTarget(engine, g.path, &p.target).isEmpty())
            p.target.clear();
    }
    QVariantMap m;
    m["error"] = p.error; m["program"] = p.program; m["args"] = p.args;
    m["target"] = p.target; m["saveDir"] = p.saveDir; m["gameDir"] = p.gameDir;
    QStringList env;
    for (const QString &k : p.env.keys())
        if (k.startsWith("ALICEHUB_") || k.startsWith("XSYS") || k.startsWith("SDL_")) env << k + '=' + p.env.value(k);
    env.sort();
    m["env"] = env;
    return m;
}

bool EngineLauncher::acquireMutationLock(const QString &gamePath)
{
    if (gamePath.isEmpty() || m_runs.contains(gamePath) || m_syncing.contains(gamePath) || m_locked.contains(gamePath))
        return false;
    m_locked << gamePath;
    emit runningChanged();
    return true;
}

void EngineLauncher::releaseMutationLock(const QString &gamePath)
{
    if (m_locked.removeAll(gamePath) > 0)
        emit runningChanged();
}

QString EngineLauncher::launch(int engine, const QString &name)
{
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    if (m_runs.contains(g.path) || m_syncing.contains(g.path)) return tr("Already running");
    if (m_locked.contains(g.path)) return tr("Save operation in progress");
    // Same order as the hub: pull remote saves first (two-way sync) when automatic WebDAV sync is on.
    if (m_webdav && m_webdav->autoSyncActive()) {
        m_syncing << g.path;
        emit runningChanged();
        QPointer<EngineLauncher> self(this);
        m_webdav->syncGame(engine, name, false, [self, engine, name, path = g.path](bool, const QString &msg) {
            if (!self) return;
            self->m_syncing.removeAll(path);
            if (!msg.isEmpty()) emit self->syncMessage(msg);
            const QString err = self->start(engine, name);
            if (!err.isEmpty()) emit self->gameFinished(name, -1, false, err);
            emit self->runningChanged();
        });
        return {};
    }
    return start(engine, name);
}

QString EngineLauncher::start(int engine, const QString &name)
{
    LaunchRequest req = request(engine, name);
    if (req.dummyAudioFallback && (req.audioDriver.isEmpty() || req.audioDriver == "auto"))
        req.forceDummyAudio = !qEnvironmentVariableIsSet("ALICEHUB_SKIP_AUDIO_PROBE") && !AudioProbe::hasOutput();
    req.ipcDir = Runtime::createIpcDir();
    req.perfFile = req.ipcDir.isEmpty() ? QString() : req.ipcDir + QStringLiteral("/perf.json");
    const qint64 seq = ++g_launchErrorSeq;
    req.errorTag = QCoreApplication::applicationPid() * 1000000LL + seq;
    TranslationSession *ts = m_translation ? m_translation->startSession(req.instanceId, name) : nullptr;
    if (ts) { req.translationSocket = ts->socketPath(); req.translationMode = ts->modeName(); req.translationTimeout = m_translation->timeoutSeconds(); }
    const LaunchPlan plan = Launch::plan(req);
    if (!plan.ok()) { if (ts) m_translation->endSession(ts); if (!req.ipcDir.isEmpty()) QDir(req.ipcDir).removeRecursively(); return plan.error; }
    if (m_runs.contains(plan.gameDir) || m_locked.contains(plan.gameDir)) {
        if (ts) m_translation->endSession(ts);
        if (!req.ipcDir.isEmpty()) QDir(req.ipcDir).removeRecursively();
        return m_locked.contains(plan.gameDir) ? tr("Save operation in progress") : tr("Already running");
    }
    if (engine == 2) Runtime::syncSystem4UiScale(req.root, !req.instanceId.isEmpty() ? req.instanceId : name, req.fontScale, req.scrollbarScale);

    auto *proc = new QProcess(this);
    proc->setProgram(plan.program);
    proc->setArguments(plan.args);
    proc->setProcessEnvironment(plan.env);
    proc->setWorkingDirectory(plan.gameDir);
    // Engine output goes to logs/engine-latest.log (previous run kept as engine-prev.log), like Windows.
    QDir().mkpath(Paths::logsDir());
    const QString log = engineLogPath(), prev = Paths::logsDir() + QStringLiteral("/engine-prev.log");
    QFile::remove(prev);
    QFile::rename(log, prev);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    proc->setStandardOutputFile(log, QIODevice::Append);

    auto *session = new RuntimeSession(name, engine, plan.gameDir, req.instanceId, req.root, req.ipcDir, req.perfFile, this);
    const QString key = plan.gameDir, errFile = plan.errorFile, ipc = req.ipcDir;
    connect(session, &RuntimeSession::closeRequested, this, [this, key]() { stop(key); });
    connect(proc, &QProcess::finished, this, [this, proc, key, name, engine, errFile, ipc](int code, QProcess::ExitStatus st) {
        const bool intentionalStop = m_stoppingKeys.remove(key);
        QString err;
        QFile f(errFile);
        if (f.open(QIODevice::ReadOnly)) { err = QString::fromUtf8(f.readAll()).trimmed(); f.close(); f.remove(); }
        const Run run = m_runs.take(key);
        if (run.translation && m_translation) m_translation->endSession(run.translation);
        if (run.session) run.session->deleteLater();
        if (!ipc.isEmpty()) QDir(ipc).removeRecursively();
        proc->deleteLater();
        emit runningChanged();
        emit gameFinished(name, intentionalStop ? 0 : code, intentionalStop ? false : (st == QProcess::CrashExit), intentionalStop ? QString() : err);
        if (m_webdav && m_webdav->autoSyncActive()) {        // upload-only after exit, as hub_webdav_start_exit_upload
            QPointer<EngineLauncher> self(this);
            m_webdav->syncGame(engine, name, true, [self](bool, const QString &msg) { if (self && !msg.isEmpty()) emit self->syncMessage(msg); });
        }
    });
    proc->start();
    if (!proc->waitForStarted(5000)) {
        const QString e = proc->errorString();
        delete proc;
        delete session;
        if (ts) m_translation->endSession(ts);
        if (!ipc.isEmpty()) QDir(ipc).removeRecursively();
        return e;
    }
    session->setPid(proc->processId());
    m_runs.insert(key, Run{proc, session, ts, ipc});
    emit runningChanged();
    emit gameStarted(name);
    return {};
}

void EngineLauncher::stop(const QString &gamePath)
{
    const Run run = m_runs.value(gamePath);
    QProcess *p = run.proc;
    if (!p)
        return;
    m_stoppingKeys.insert(gamePath);
    if (run.session && (m_privacy || run.session->hidden()))
        run.session->setHidden(false);
    if (run.session && run.session->connected()) {
        run.session->requestQuit();
        QTimer::singleShot(400, p, [p]() {
            if (p->state() != QProcess::NotRunning)
                p->terminate();
        });
    } else {
        p->terminate();
    }
    QTimer::singleShot(2500, p, [p]() {
        if (p->state() != QProcess::NotRunning)
            p->kill();
    });
}

void EngineLauncher::stopAll()
{
    const QStringList keys = m_runs.keys();
    for (const QString &k : keys) stop(k);
}

void EngineLauncher::setPrivacy(bool hidden)
{
    if (m_privacy == hidden) return;
    m_privacy = hidden;
    for (const Run &r : std::as_const(m_runs)) if (r.session) r.session->setHidden(hidden);
    emit privacyChanged();
}

void EngineLauncher::openFolder(const QString &path)
{
    // Goes through xdg-open, or org.freedesktop.portal.OpenURI inside Flatpak.
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}
