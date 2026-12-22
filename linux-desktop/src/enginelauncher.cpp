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
#include <QFileInfo>
#include <QTimer>
#include <QUrl>
#include <atomic>

namespace {
std::atomic<qint64> g_launchErrorSeq{0};
constexpr int kMaxRetainedEngineLogs = 20;

QString sanitizeLogSlug(const QString &name)
{
    QString out;
    out.reserve(qMin(name.size(), 48));
    bool prevDash = false;
    for (const QChar ch : name) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('-')) {
            out.append(ch);
            prevDash = false;
        } else if (!prevDash && !out.isEmpty()) {
            out.append(QLatin1Char('-'));
            prevDash = true;
        }
        if (out.size() >= 48)
            break;
    }
    while (out.endsWith(QLatin1Char('-')))
        out.chop(1);
    return out.isEmpty() ? QStringLiteral("game") : out;
}

void pruneOldEngineLogs(const QString &logsDir, const QSet<QString> &activeLogPaths)
{
    QDir dir(logsDir);
    const QFileInfoList entries = dir.entryInfoList(
        {QStringLiteral("engine-*.log")},
        QDir::Files | QDir::NoSymLinks,
        QDir::Time);
    int kept = 0;
    for (const QFileInfo &fi : entries) {
        const QString name = fi.fileName();
        if (name == QLatin1String("engine-latest.log") || name == QLatin1String("engine-prev.log"))
            continue;
        if (activeLogPaths.contains(fi.absoluteFilePath()))
            continue;
        if (++kept > kMaxRetainedEngineLogs)
            QFile::remove(fi.absoluteFilePath());
    }
}
}

EngineLauncher::EngineLauncher(AppSettings *s, QObject *parent) : QObject(parent), m_settings(s) {}

EngineLauncher::~EngineLauncher()
{
    // Games are independent processes: detach instead of killing them when the launcher quits,
    // while still cleaning up their temporary IPC directory once the process finishes.
    for (const Run &r : std::as_const(m_runs)) {
        r.proc->disconnect(this);
        r.proc->setParent(nullptr);
        if (r.proc->state() == QProcess::NotRunning) {
            if (!r.ipcDir.isEmpty()) QDir(r.ipcDir).removeRecursively();
            r.proc->deleteLater();
        } else {
            QProcess *p = r.proc;
            const QString ipc = r.ipcDir;
            QObject::connect(p, &QProcess::finished, p, [p, ipc](int, QProcess::ExitStatus) {
                if (!ipc.isEmpty()) QDir(ipc).removeRecursively();
                p->deleteLater();
            });
        }
    }
}

QObject *EngineLauncher::settingsObject() const { return m_settings; }
bool EngineLauncher::engineAvailable(int engine) const { return !Paths::findEngineBinary(engine).isEmpty(); }
QString EngineLauncher::enginePath(int engine) const { return Paths::findEngineBinary(engine); }
QProcess *EngineLauncher::process(const QString &d) const { return m_runs.value(d).proc; }
RuntimeSession *EngineLauncher::runtimeSession(const QString &d) const { return m_runs.value(d).session; }
QObject *EngineLauncher::session(const QString &d) const { return m_runs.value(d).session; }
QString EngineLauncher::engineLogPath() const
{
    return !m_lastEngineLogPath.isEmpty()
        ? m_lastEngineLogPath
        : Paths::logsDir() + QStringLiteral("/engine-latest.log");
}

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
    const QString fontId = Runtime::computeFontId(r.customFont);
    const Runtime::FontAdjustment fontAdj = Runtime::effectiveFontAdjustment(prefs, fontId);
    r.gameSpeed = prefs.speed;
    r.system35Locks = prefs.system35Locks;
    r.system3Locks = prefs.system3Locks;
    r.fontScale = (engine == 2 || engine == 1) ? fontAdj.fontSizePercent : 100;
    r.letterSpacing = (engine == 2 || engine == 1) ? fontAdj.letterSpacingPercent : 100;
    r.lineSpacing = (engine == 2 || engine == 1) ? fontAdj.lineSpacingPercent : 100;
    r.overflowGuard = (engine == 2 || engine == 1) ? fontAdj.overflowGuard : true;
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
    if (m_globalSyncLock || gamePath.isEmpty() || m_runs.contains(gamePath) || m_syncing.contains(gamePath) || m_locked.contains(gamePath))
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

bool EngineLauncher::acquireGlobalSyncLock()
{
    if (m_globalSyncLock || !m_runs.isEmpty() || !m_syncing.isEmpty() || !m_locked.isEmpty())
        return false;
    m_globalSyncLock = true;
    m_syncing << QStringLiteral("*");
    emit runningChanged();
    return true;
}

void EngineLauncher::releaseGlobalSyncLock()
{
    if (!m_globalSyncLock)
        return;
    m_globalSyncLock = false;
    m_syncing.removeAll(QStringLiteral("*"));
    emit runningChanged();
}

QString EngineLauncher::launch(int engine, const QString &name)
{
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    if (m_globalSyncLock) return tr("Save sync in progress");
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
    if (m_globalSyncLock || m_runs.contains(plan.gameDir) || m_locked.contains(plan.gameDir)) {
        if (ts) m_translation->endSession(ts);
        if (!req.ipcDir.isEmpty()) QDir(req.ipcDir).removeRecursively();
        if (m_globalSyncLock) return tr("Save sync in progress");
        return m_locked.contains(plan.gameDir) ? tr("Save operation in progress") : tr("Already running");
    }
    if (engine == 2) Runtime::syncSystem4UiScale(req.root, !req.instanceId.isEmpty() ? req.instanceId : name, req.fontScale, req.scrollbarScale);

    auto *proc = new QProcess(this);
    proc->setProgram(plan.program);
    proc->setArguments(plan.args);
    proc->setProcessEnvironment(plan.env);
    proc->setWorkingDirectory(plan.gameDir);
    // Use a unique per-instance log file so concurrently running games never clobber each
    // other's logs, and keep logs/engine-latest.log linked to the newest launch for diagnostics.
    const QString logsDir = Paths::logsDir();
    QDir().mkpath(logsDir);
    const QString slug = sanitizeLogSlug(name);
    const QString log = logsDir + QStringLiteral("/engine-%1-%2-%3.log")
        .arg(slug)
        .arg(QCoreApplication::applicationPid())
        .arg(seq);
    m_lastEngineLogPath = log;
    QSet<QString> activeLogs;
    activeLogs.insert(log);
    for (const Run &r : std::as_const(m_runs)) {
        if (!r.logPath.isEmpty()) activeLogs.insert(r.logPath);
    }
    pruneOldEngineLogs(logsDir, activeLogs);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    proc->setStandardOutputFile(log, QIODevice::Truncate);

    auto *session = new RuntimeSession(name, engine, plan.gameDir, req.instanceId, req.root, req.ipcDir, req.perfFile, this);
    const QString key = plan.gameDir, errFile = plan.errorFile, ipc = req.ipcDir;
    connect(session, &RuntimeSession::closeRequested, this, [this, key]() { stop(key); });
    connect(proc, &QProcess::started, this, [this, proc, key, name]() {
        const auto it = m_runs.constFind(key);
        if (it == m_runs.cend() || it->proc != proc)
            return;
        if (it->session) it->session->setPid(proc->processId());
        emit gameStarted(name);
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc, key, name, errFile, ipc](QProcess::ProcessError pe) {
        if (pe != QProcess::FailedToStart)
            return;
        m_stoppingKeys.remove(key);
        if (!errFile.isEmpty()) QFile::remove(errFile);
        const auto it = m_runs.constFind(key);
        if (it == m_runs.cend() || it->proc != proc) {
            if (!ipc.isEmpty()) QDir(ipc).removeRecursively();
            proc->deleteLater();
            return;
        }
        const Run run = m_runs.take(key);
        if (run.translation && m_translation) m_translation->endSession(run.translation);
        if (run.session) run.session->deleteLater();
        if (!ipc.isEmpty()) QDir(ipc).removeRecursively();
        const QString err = proc->errorString();
        proc->deleteLater();
        emit runningChanged();
        emit gameFinished(name, -1, false, err);
    });
    connect(proc, &QProcess::finished, this, [this, proc, key, name, engine, errFile, ipc](int code, QProcess::ExitStatus st) {
        const bool intentionalStop = m_stoppingKeys.remove(key);
        QString err;
        QFile f(errFile);
        if (f.open(QIODevice::ReadOnly)) { err = QString::fromUtf8(f.readAll()).trimmed(); f.close(); f.remove(); }
        const auto it = m_runs.constFind(key);
        if (it == m_runs.cend() || it->proc != proc) {
            if (!ipc.isEmpty()) QDir(ipc).removeRecursively();
            proc->deleteLater();
            return;
        }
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
    // Start asynchronously so launching never blocks the GUI thread with waitForStarted().
    m_runs.insert(key, Run{proc, session, ts, ipc, log});
    proc->start();
    const QString latestLink = logsDir + QStringLiteral("/engine-latest.log");
    QFile::remove(latestLink);
    QFile::link(log, latestLink);
    emit runningChanged();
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
