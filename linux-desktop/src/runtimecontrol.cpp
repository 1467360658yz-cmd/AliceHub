#include "runtimecontrol.h"
#include "corebridge.h"
#include <algorithm>
#include <unistd.h>
#include "paths.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <sys/stat.h>

// ------------------------------------------------------------------ helpers
QString Runtime::ipcRoot()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    // Without XDG_RUNTIME_DIR fall back to a per-user directory in /tmp, refusing one owned by someone else.
    const QString dir = base.isEmpty() ? QDir::tempPath() + QStringLiteral("/alicehub-%1").arg(::getuid())
                                       : base + QStringLiteral("/alicehub");
    QDir().mkpath(dir);
    const QFileInfo fi(dir);
    if (!fi.isDir() || fi.isSymLink() || fi.ownerId() != ::getuid()) return QString();
    ::chmod(QFile::encodeName(dir).constData(), 0700);
    return dir;
}

QString Runtime::createIpcDir()
{
    const QString root = ipcRoot();
    if (root.isEmpty()) return {};
    const QString dir = root + '/' + QUuid::createUuid().toString(QUuid::Id128);
    if (!QDir().mkpath(dir)) return {};
    ::chmod(QFile::encodeName(dir).constData(), 0700);
    return dir;
}

int Runtime::clampSpeed(int s) { return std::clamp(s, 50, 500); }
int Runtime::clampFontScale(int pct) { return std::clamp(pct, 75, 160); }
int Runtime::clampSpacingPercent(int pct) { return std::clamp(pct, 50, 200); }
int Runtime::clampScrollbarScale(int pct) { return std::clamp(pct, 75, 300); }
int Runtime::clampMixerMaster(int pct) { return std::clamp(pct, 0, 150); }
int Runtime::clampMixerChannel(int pct) { return std::clamp(pct, 0, 200); }
int Runtime::clampMixerMuteMask(int mask) { return mask & 0x0f; }

QString Runtime::computeFontId(const QString &fontPath)
{
    if (fontPath.isEmpty()) return QStringLiteral("default");
    QFile f(fontPath);
    if (!f.open(QIODevice::ReadOnly)) return QStringLiteral("default");
    QCryptographicHash hash(QCryptographicHash::Md5);
    if (!hash.addData(&f)) return QStringLiteral("default");
    return QString::fromLatin1(hash.result().toHex());
}

Runtime::FontAdjustment Runtime::effectiveFontAdjustment(const Prefs &prefs, const QString &fontId)
{
    const QString key = fontId.isEmpty() ? QStringLiteral("default") : fontId;
    if (prefs.fontAdjustments.contains(key)) {
        const QVariantMap m = prefs.fontAdjustments.value(key).toMap();
        FontAdjustment adj;
        adj.fontSizePercent = clampFontScale(m.value(QStringLiteral("fontSizePercent"), prefs.fontScale).toInt());
        adj.letterSpacingPercent = clampSpacingPercent(m.value(QStringLiteral("letterSpacingPercent"), 100).toInt());
        adj.lineSpacingPercent = clampSpacingPercent(m.value(QStringLiteral("lineSpacingPercent"), 100).toInt());
        adj.overflowGuard = m.value(QStringLiteral("overflowGuard"), true).toBool();
        return adj;
    }
    FontAdjustment fallback;
    fallback.fontSizePercent = clampFontScale(prefs.fontScale);
    fallback.letterSpacingPercent = clampSpacingPercent(prefs.letterSpacing);
    fallback.lineSpacingPercent = clampSpacingPercent(prefs.lineSpacing);
    fallback.overflowGuard = prefs.overflowGuard;
    return fallback;
}

QStringList Runtime::defaultMenuSectionOrder()
{
    return {
        QStringLiteral("playback"),
        QStringLiteral("quicksave"),
        QStringLiteral("restart"),
        QStringLiteral("mixer"),
        QStringLiteral("modifier"),
    };
}

QStringList Runtime::normalizeMenuSectionOrder(const QStringList &raw)
{
    const QStringList def = defaultMenuSectionOrder();
    QStringList out;
    for (const QString &item : raw) {
        const QString k = item.trimmed().toLower();
        if (def.contains(k) && !out.contains(k))
            out << k;
    }
    for (const QString &k : def) {
        if (!out.contains(k))
            out << k;
    }
    return out;
}

bool Runtime::isDefaultAudioMixer(int master, int bgm, int se, int voice, int muteMask)
{
    return clampMixerMaster(master) == 100
        && clampMixerChannel(bgm) == 100
        && clampMixerChannel(se) == 100
        && clampMixerChannel(voice) == 100
        && clampMixerMuteMask(muteMask) == 0;
}

QString Runtime::formatAudioMixerEnv(int master, int bgm, int se, int voice, int muteMask)
{
    const int m = clampMixerMaster(master);
    const int b = clampMixerChannel(bgm);
    const int s = clampMixerChannel(se);
    const int v = clampMixerChannel(voice);
    const int mask = clampMixerMuteMask(muteMask);
    if (m == 100 && b == 100 && s == 100 && v == 100 && mask == 0)
        return {};
    return QStringLiteral("%1,%2,%3,%4,%5").arg(m).arg(b).arg(s).arg(v).arg(mask);
}

bool Runtime::syncSystem4UiScale(const QString &root, const QString &gameKey, int fontScale, int scrollbarScale)
{
    if (root.isEmpty() || gameKey.isEmpty()) return false;
    const int fp = clampFontScale(fontScale);
    const int sp = clampScrollbarScale(scrollbarScale);
    const QString cfgPath = root + QStringLiteral("/xsystem4/modifier_config.json");
    QJsonObject obj;
    {
        QFile in(cfgPath);
        if (in.open(QIODevice::ReadOnly)) {
            const QJsonDocument d = QJsonDocument::fromJson(in.readAll());
            if (d.isObject()) obj = d.object();
        }
    }
    auto applyMap = [&](const QString &mapKey, int val) {
        QJsonObject m = obj.value(mapKey).toObject();
        if (val == 100) m.remove(gameKey);
        else m[gameKey] = val;
        if (m.isEmpty()) obj.remove(mapKey);
        else obj[mapKey] = m;
    };
    applyMap(QStringLiteral("game_font_scale_pct"), fp);
    applyMap(QStringLiteral("game_scrollbar_scale_pct"), sp);
    QDir().mkpath(QFileInfo(cfgPath).absolutePath());
    QSaveFile out(cfgPath);
    if (!out.open(QIODevice::WriteOnly)) return false;
    out.write(QJsonDocument(obj).toJson());
    return out.commit();
}

QString Runtime::prefsPath(const QString &root, const QString &instanceId)
{
    QString safe = instanceId;
    for (QChar &c : safe) if (!c.isLetterOrNumber() && c != '-' && c != '_' && c != '.') c = '_';
    return root + QStringLiteral("/runtime-prefs/") + safe + QStringLiteral(".json");
}

Runtime::Prefs Runtime::loadPrefs(const QString &root, const QString &instanceId)
{
    Prefs p;
    QFile f(prefsPath(root, instanceId));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        p.speed = clampSpeed(o.value("gameSpeedPercent").toInt(100));        // RuntimeControlPreferences.cs names
        p.system35Locks = o.value("system35LockMask").toInt(0);
        p.system3Locks = o.value("system3LockMask").toInt(0);
        p.fontScale = clampFontScale(o.value("fontScalePercent").toInt(100));
        p.letterSpacing = clampSpacingPercent(o.value("letterSpacingPercent").toInt(100));
        p.lineSpacing = clampSpacingPercent(o.value("lineSpacingPercent").toInt(100));
        p.overflowGuard = o.value("overflowGuard").toBool(true);
        p.scrollbarScale = clampScrollbarScale(o.value("scrollbarScalePercent").toInt(100));
        if (o.value("fontAdjustments").isObject())
            p.fontAdjustments = o.value("fontAdjustments").toObject().toVariantMap();
        if (o.value("menuSectionOrder").isArray()) {
            QStringList rawOrder;
            for (const QJsonValue &v : o.value("menuSectionOrder").toArray())
                rawOrder << v.toString();
            p.sectionOrder = normalizeMenuSectionOrder(rawOrder);
        } else {
            p.sectionOrder = defaultMenuSectionOrder();
        }
        if (o.value("audioMixer").isObject()) {
            const QJsonObject am = o.value("audioMixer").toObject();
            p.mixerMaster = clampMixerMaster(am.value("master").toInt(100));
            p.mixerBgm = clampMixerChannel(am.value("bgm").toInt(100));
            p.mixerSe = clampMixerChannel(am.value("se").toInt(100));
            p.mixerVoice = clampMixerChannel(am.value("voice").toInt(100));
            p.mixerMuteMask = clampMixerMuteMask(am.value("muteMask").toInt(0));
        }
    }
    return p;
}

bool Runtime::savePrefs(const QString &root, const QString &instanceId, const Prefs &p)
{
    const QString path = prefsPath(root, instanceId);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    QJsonObject o{
        {"gameSpeedPercent", clampSpeed(p.speed)},
        {"system35LockMask", p.system35Locks},
        {"system3LockMask", p.system3Locks},
        {"fontScalePercent", clampFontScale(p.fontScale)},
        {"letterSpacingPercent", clampSpacingPercent(p.letterSpacing)},
        {"lineSpacingPercent", clampSpacingPercent(p.lineSpacing)},
        {"overflowGuard", p.overflowGuard},
        {"scrollbarScalePercent", clampScrollbarScale(p.scrollbarScale)}
    };
    if (!p.fontAdjustments.isEmpty())
        o["fontAdjustments"] = QJsonObject::fromVariantMap(p.fontAdjustments);
    const QStringList normOrder = normalizeMenuSectionOrder(p.sectionOrder);
    if (normOrder != defaultMenuSectionOrder())
        o["menuSectionOrder"] = QJsonArray::fromStringList(normOrder);
    const int m = clampMixerMaster(p.mixerMaster);
    const int b = clampMixerChannel(p.mixerBgm);
    const int s = clampMixerChannel(p.mixerSe);
    const int v = clampMixerChannel(p.mixerVoice);
    const int mask = clampMixerMuteMask(p.mixerMuteMask);
    if (!isDefaultAudioMixer(m, b, s, v, mask)) {
        o["audioMixer"] = QJsonObject{
            {"master", m},
            {"bgm", b},
            {"se", s},
            {"voice", v},
            {"muteMask", mask},
        };
    }
    f.write(QJsonDocument(o).toJson());
    return f.commit();
}

static bool tryEnsureWritableDir(const QString &dir)
{
    if (dir.isEmpty()) return false;
    const QFileInfo existing(dir);
    if (existing.exists() && !existing.isDir()) return false;
    if (!QDir().mkpath(dir)) return false;
    const QFileInfo fi(dir);
    if (!fi.isDir() || !fi.isWritable()) return false;
    const QString probe = dir + QStringLiteral("/.alicehub-write-test-%1-%2.tmp")
        .arg(static_cast<qulonglong>(::getpid()))
        .arg(QUuid::createUuid().toString(QUuid::Id128));
    QFile f(probe);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    f.close();
    QFile::remove(probe);
    return true;
}

QString Runtime::sanitizeScreenshotTitle(const QString &title)
{
    const QString trimmed = title.trimmed();
    if (trimmed.isEmpty()) return QStringLiteral("Game");
    QString out;
    out.reserve(trimmed.size());
    bool prevUnderscore = false;
    for (const QChar ch : trimmed) {
        const ushort u = ch.unicode();
        const bool replace = ch.isSpace() || u < 0x20 || u == 0x7f
            || ch == QLatin1Char('/') || ch == QLatin1Char('\\') || ch == QLatin1Char(':')
            || ch == QLatin1Char('*') || ch == QLatin1Char('?') || ch == QLatin1Char('"')
            || ch == QLatin1Char('<') || ch == QLatin1Char('>') || ch == QLatin1Char('|');
        if (replace) {
            if (!prevUnderscore && !out.isEmpty()) {
                out.append(QLatin1Char('_'));
                prevUnderscore = true;
            }
        } else {
            out.append(ch);
            prevUnderscore = false;
        }
    }
    while (!out.isEmpty() && (out.startsWith(QLatin1Char('_')) || out.startsWith(QLatin1Char('.'))))
        out.remove(0, 1);
    while (!out.isEmpty() && (out.endsWith(QLatin1Char('_')) || out.endsWith(QLatin1Char('.'))))
        out.chop(1);
    if (out.size() > 48) {
        out.truncate(48);
        while (!out.isEmpty() && (out.endsWith(QLatin1Char('_')) || out.endsWith(QLatin1Char('.'))))
            out.chop(1);
    }
    return out.isEmpty() ? QStringLiteral("Game") : out;
}

QString Runtime::screenshotExtension(int engine)
{
    Q_UNUSED(engine);
    return QStringLiteral(".png");
}

QString Runtime::screenshotDirectory(const QString &dataRoot, const QString &preferredPicturesDir)
{
    const QString picturesRoot = preferredPicturesDir.isNull()
        ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
        : preferredPicturesDir;
    if (!picturesRoot.isEmpty()) {
        const QString picturesDir = picturesRoot + QStringLiteral("/AliceHub");
        if (tryEnsureWritableDir(picturesDir)) return picturesDir;
    }
    if (!dataRoot.isEmpty()) {
        const QString fallbackDir = dataRoot + QStringLiteral("/screenshots");
        if (tryEnsureWritableDir(fallbackDir)) return fallbackDir;
        return fallbackDir;
    }
    const QString tempDir = QDir::tempPath() + QStringLiteral("/AliceHub/screenshots");
    tryEnsureWritableDir(tempDir);
    return tempDir;
}

QString Runtime::screenshotOutputPath(const QString &title, int engine, const QString &dataRoot,
                                      const QString &preferredPicturesDir, const QDateTime &timestamp)
{
    const QString dir = screenshotDirectory(dataRoot, preferredPicturesDir);
    const QString safe = sanitizeScreenshotTitle(title);
    const QDateTime ts = timestamp.isValid() ? timestamp : QDateTime::currentDateTime();
    const QString stamp = ts.toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    return dir + QStringLiteral("/AliceHub_") + safe + QLatin1Char('_') + stamp + screenshotExtension(engine);
}

// ------------------------------------------------------------------ catalog
ModifierCatalog *ModifierCatalog::instance()
{
    static ModifierCatalog *c = new ModifierCatalog(QCoreApplication::instance());
    return c;
}

ModifierCatalog::ModifierCatalog(QObject *parent) : QObject(parent)
{
    QFile f(QStringLiteral(":/data/modifier-catalog.json"));
    if (f.open(QIODevice::ReadOnly))
        m_games = QJsonDocument::fromJson(f.readAll()).object().value("games").toArray().toVariantList();
}

QVariantMap ModifierCatalog::find(const QString &gameId) const
{
    QString id = gameId.trimmed();
    if (id.isEmpty()) return {};
    if (id.compare("escalayerreboot", Qt::CaseInsensitive) == 0) id = QStringLiteral("escalayer_reboot");
    for (const QVariant &g : m_games) {
        const QVariantMap m = g.toMap();
        if (m.value("id").toString().compare(id, Qt::CaseInsensitive) == 0) return m;
    }
    return {};
}

// ------------------------------------------------------------------ client
RuntimeClient::RuntimeClient(QString dir, QObject *parent) : QObject(parent), m_dir(std::move(dir))
{
    m_timer.setInterval(20);
    connect(&m_timer, &QTimer::timeout, this, &RuntimeClient::poll);
}

void RuntimeClient::send(const QString &op, const QJsonObject &params, Callback cb, int timeoutMs)
{
    m_queue.enqueue({op, params, std::move(cb), timeoutMs});
    if (!m_active) next();
}

void RuntimeClient::next()
{
    if (m_queue.isEmpty()) { m_active = false; m_timer.stop(); return; }
    m_cur = m_queue.dequeue();
    m_active = true;
    if (m_dir.isEmpty()) { auto cb = m_cur.cb; m_active = false; next(); if (cb) cb({}, QStringLiteral("No runtime channel")); return; }
    m_id = QUuid::createUuid().toString(QUuid::Id128);
    QJsonObject req = m_cur.params;
    req["id"] = m_id;
    req["op"] = m_cur.op;
    req["expires"] = QDateTime::currentMSecsSinceEpoch() / 1000.0 + qMax(2.0, m_cur.timeoutMs / 1000.0 + 1.0);
    QSaveFile f(m_dir + QStringLiteral("/modifier-request.json"));   // atomic rename, like write_file_atomic
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(req).toJson(QJsonDocument::Compact)) < 0 || !f.commit()) {
        auto cb = m_cur.cb;
        m_active = false;
        next();
        if (cb) cb({}, QStringLiteral("Cannot write runtime request"));
        return;
    }
    m_deadline = QDateTime::currentMSecsSinceEpoch() + m_cur.timeoutMs;
    m_timer.start();
}

void RuntimeClient::poll()
{
    QFile f(m_dir + QStringLiteral("/modifier-response.json"));
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (o.value("id").toString() == m_id) {
            m_timer.stop();
            auto cb = m_cur.cb;
            m_active = false;
            next();     // start the next request before the callback may queue more
            if (cb) cb(o, o.contains("error") ? o.value("error").toString() : QString());
            return;
        }
    }
    if (QDateTime::currentMSecsSinceEpoch() > m_deadline) {
        m_timer.stop();
        auto cb = m_cur.cb;
        m_active = false;
        next();
        if (cb) cb({}, QStringLiteral("Timed out"));
    }
}

// ------------------------------------------------------------------ session
RuntimeSession::RuntimeSession(const QString &title, int engine, const QString &gameDir, const QString &instanceId,
                               const QString &root, const QString &ipcDir, const QString &perfFile, QObject *parent)
    : QObject(parent), m_title(title), m_gameDir(gameDir), m_instance(instanceId), m_root(root), m_perfFile(perfFile),
      m_engine(engine), m_client(ipcDir)
{
    const Runtime::Prefs prefs = Runtime::loadPrefs(root, instanceId);
    const Runtime::FontAdjustment fontAdj = Runtime::effectiveFontAdjustment(prefs, activeFontId());
    m_speed = prefs.speed;
    m_locks = engine == 1 ? prefs.system35Locks : engine == 0 ? prefs.system3Locks : 0;
    m_fontScale = (engine == 2 || engine == 1) ? fontAdj.fontSizePercent : 100;
    m_letterSpacing = (engine == 2 || engine == 1) ? fontAdj.letterSpacingPercent : 100;
    m_lineSpacing = (engine == 2 || engine == 1) ? fontAdj.lineSpacingPercent : 100;
    m_overflowGuard = (engine == 2 || engine == 1) ? fontAdj.overflowGuard : true;
    m_scrollbarScale = (engine == 2) ? prefs.scrollbarScale : 100;
    m_sectionOrder = Runtime::normalizeMenuSectionOrder(prefs.sectionOrder);
    const bool supportsMixer = (engine == 2 || engine == 1);
    m_audioMixer = QVariantMap{
        {"supported", false}, {"initialized", false}, {"hasVoice", false},
        {"master", supportsMixer ? prefs.mixerMaster : 100},
        {"bgm", supportsMixer ? prefs.mixerBgm : 100},
        {"se", supportsMixer ? prefs.mixerSe : 100},
        {"voice", supportsMixer ? prefs.mixerVoice : 100},
        {"muteMask", supportsMixer ? prefs.mixerMuteMask : 0},
    };
    m_quickSave = QVariantMap{
        {"supported", false}, {"maxSlots", 0}, {"ainSig", QString()}, {"slots", QVariantList{}},
    };
    m_upscaler = ((engine == 2 || engine == 1) && !gameDir.isEmpty())
        ? Core::upscalerConfig(gameDir)
        : Core::upscalerDefaults(0);
    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (!m_quickSaveBusy && !m_screenshotBusy && m_client.pending() == 0) refresh();
    });
    m_perfTimer.setInterval(500);
    connect(&m_perfTimer, &QTimer::timeout, this, &RuntimeSession::readPerf);
    if (!m_perfFile.isEmpty()) m_perfTimer.start();
}

QString RuntimeSession::lang() const
{
    QObject *prefs = parent() ? parent()->property("settings").value<QObject *>() : nullptr;
    const QString l = prefs ? prefs->property("effectiveLanguage").toString() : QString();
    return l.isEmpty() ? QStringLiteral("zh") : l;
}

void RuntimeSession::say(bool ok, const QString &zh, const QString &en, const QString &ja)
{
    const QString l = lang();
    m_feedback = l == "en" ? en : l == "ja" ? ja : zh;
    m_feedbackOk = ok;
    emit feedbackChanged();
}

void RuntimeSession::setActive(bool a)
{
    if (m_active == a) return;
    m_active = a;
    if (a) {
        if ((m_engine == 2 || m_engine == 1) && !m_gameDir.isEmpty()) {
            m_upscaler = Core::upscalerConfig(m_gameDir);
            emit upscalerChanged();
        }
        refresh();
        if (m_connected) {
            refreshAudioMixer();
            refreshQuickSaves();
        }
        m_poll.start();
    } else {
        m_poll.stop();
    }
    emit changed();
}

QVariantMap RuntimeSession::definition() const { return ModifierCatalog::instance()->find(m_liveGame); }

QString RuntimeSession::summary() const
{
    const QVariantMap def = definition();
    QStringList parts;
    for (const QVariant &f : def.value("summary").toList()) {
        const QVariantMap fm = f.toMap();
        const QString key = fm.value("key").toString();
        if (!m_state.contains(key)) continue;
        const QString l = lang();
        const QString label = fm.value(l == "en" ? "en" : l == "ja" ? "ja" : "zh").toString();
        parts << label + ' ' + m_state.value(key).toString();
    }
    return parts.join(QStringLiteral(" · "));
}

QString RuntimeSession::activeFontId() const
{
    QObject *prefs = parent() ? parent()->property("settings").value<QObject *>() : nullptr;
    if (!prefs || m_root.isEmpty() || m_instance.isEmpty())
        return QStringLiteral("default");
    QString fontName;
    QMetaObject::invokeMethod(prefs, "gameFont", Qt::DirectConnection,
                              Q_RETURN_ARG(QString, fontName), Q_ARG(QString, m_instance));
    if (fontName.isEmpty() || fontName.contains('/'))
        return QStringLiteral("default");
    return Runtime::computeFontId(m_root + QStringLiteral("/fonts/") + fontName);
}

QVariantMap RuntimeSession::activeCharGroup() const
{
    const QVariantList groups = definition().value(QStringLiteral("charGroups")).toList();
    if (groups.isEmpty()) return {};
    const int idx = std::clamp(m_charGroupIndex, 0, static_cast<int>(groups.size()) - 1);
    return groups.at(idx).toMap();
}

void RuntimeSession::setCharGroupIndex(int index)
{
    const QVariantList groups = definition().value(QStringLiteral("charGroups")).toList();
    const int clamped = groups.isEmpty() ? 0 : std::clamp(index, 0, static_cast<int>(groups.size()) - 1);
    if (m_charGroupIndex == clamped) return;
    m_charGroupIndex = clamped;
    emit charGroupIndexChanged();
    rebuildCharactersFromState(m_lastStateObj);
    emit charactersChanged();
}

void RuntimeSession::rebuildCharactersFromState(const QJsonObject &st)
{
    const QVariantMap group = activeCharGroup();
    const QString listKey = group.value(QStringLiteral("listKey"), QStringLiteral("exCharacters")).toString();
    const QString editKey = group.value(QStringLiteral("editKey"), QStringLiteral("exCharEdit")).toString();
    const QString scopeKey = group.value(QStringLiteral("scopeKey")).toString();
    const bool supportsBatch = (editKey != QLatin1String("ddWorkerEdit"));

    QVariantList nextChars;
    if (supportsBatch) {
        QVariantMap all{{"index", -1}, {"scope", -1},
                        {"label", lang() == "en" ? QStringLiteral("All Characters (Batch)")
                                                 : lang() == "ja" ? QStringLiteral("全キャラ一括編集") : QStringLiteral("全体角色（批量修改）")},
                        {"values", QVariantMap()}};
        nextChars << all;
    }
    int seq = 0;
    for (const QJsonValue &v : st.value(listKey).toArray()) {
        const QJsonObject c = v.toObject();
        int idx = c.contains(QStringLiteral("charIdx")) ? c.value(QStringLiteral("charIdx")).toInt(-1)
                : c.contains(QStringLiteral("index")) ? c.value(QStringLiteral("index")).toInt(-1)
                                                      : seq;
        ++seq;
        if (idx < 0) continue;
        const int scopeVal = (!scopeKey.isEmpty() && c.contains(scopeKey)) ? c.value(scopeKey).toInt(-1) : -1;
        QString name = c.value(QStringLiteral("name")).toString().trimmed();
        if (name.isEmpty()) name = c.value(QStringLiteral("charName")).toString().trimmed();
        if (name.isEmpty()) name = QStringLiteral("#%1").arg(idx);
        if (editKey == QLatin1String("ddWorkerEdit") && scopeVal == 1)
            name += QStringLiteral(" [Garage]");
        if (c.contains("lv")) name += QStringLiteral(" Lv%1").arg(c.value("lv").toInt());
        if (c.contains("hp")) name += c.contains("hpMax") ? QStringLiteral(" HP %1/%2").arg(c.value("hp").toInt()).arg(c.value("hpMax").toInt())
                                                          : QStringLiteral(" HP %1").arg(c.value("hp").toInt());
        nextChars << QVariantMap{{"index", idx}, {"scope", scopeVal}, {"label", name}, {"values", c.toVariantMap()}};
    }
    m_chars = std::move(nextChars);
}

void RuntimeSession::applySnapshot(const QJsonObject &o)
{
    const bool prevConnected = m_connected;
    const QString prevLiveGame = m_liveGame;
    const int prevSpeed = m_speed;
    const bool prevSkip = m_skip;
    const bool prevMovie = m_movie;
    const int prevLocks = m_locks;
    const QVariantMap prevState = m_state;
    const QVariantList prevChars = m_chars;

    m_connected = true;
    m_failures = 0;
    m_liveGame = o.value("game").toString();
    if (m_liveGame != prevLiveGame)
        m_charGroupIndex = 0;
    m_speed = o.value("speed").toInt(m_speed);
    m_skip = o.value("skip").toBool();
    m_movie = o.value("movieActive").toBool();
    m_locks = o.value("locks").toInt();
    const QJsonObject st = QJsonDocument::fromJson(o.value("state").toString().toUtf8()).object();
    m_lastStateObj = st;
    m_state = st.toVariantMap();

    rebuildCharactersFromState(st);

    bool charsChanged = m_chars.size() != prevChars.size();
    if (!charsChanged) {
        for (int i = 0; i < m_chars.size(); ++i) {
            const QVariantMap a = prevChars.at(i).toMap();
            const QVariantMap b = m_chars.at(i).toMap();
            if (a.value(QStringLiteral("index")).toInt() != b.value(QStringLiteral("index")).toInt() ||
                a.value(QStringLiteral("scope"), -1).toInt() != b.value(QStringLiteral("scope"), -1).toInt() ||
                a.value(QStringLiteral("values")).toMap().value(QStringLiteral("name")).toString()
                    != b.value(QStringLiteral("values")).toMap().value(QStringLiteral("name")).toString()) {
                charsChanged = true;
                break;
            }
        }
    }

    const bool defChanged = m_liveGame != prevLiveGame;
    const bool stateChanged = m_state != prevState;
    const bool scalarChanged = (m_connected != prevConnected) ||
                               (m_speed != prevSpeed) ||
                               (m_skip != prevSkip) ||
                               (m_movie != prevMovie) ||
                               (m_locks != prevLocks);
    if (defChanged) { emit charGroupIndexChanged(); emit definitionChanged(); }
    if (charsChanged) emit charactersChanged();
    if (stateChanged || defChanged) emit liveStateChanged();
    if (scalarChanged) emit changed();
}

void RuntimeSession::refresh()
{
    QPointer<RuntimeSession> self(this);
    m_client.send("state", {}, [self](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (!err.isEmpty()) {
            if (++self->m_failures >= 3 && self->m_connected) { self->m_connected = false; emit self->changed(); }
            return;
        }
        const bool wasConnected = self->m_connected;
        const bool hadLiveGame = !self->m_liveGame.isEmpty();
        self->applySnapshot(o);
        const bool becameReady = !wasConnected || (!hadLiveGame && !self->m_liveGame.isEmpty());
        if (becameReady) {
            self->refreshAudioMixer();
            self->refreshQuickSaves();
        } else if (self->m_audioMixer.value("supported").toBool() && !self->m_audioMixer.value("initialized").toBool()) {
            self->refreshAudioMixer();
        }
    });
}

void RuntimeSession::setSpeed(int percent)
{
    const int clamped = Runtime::clampSpeed(percent);
    Runtime::Prefs p = Runtime::loadPrefs(m_root, m_instance);
    p.speed = clamped;
    Runtime::savePrefs(m_root, m_instance, p);       // also applied on the next launch (ALICEHUB_GAME_SPEED)
    QPointer<RuntimeSession> self(this);
    m_client.send("speed", {{"speed", clamped}}, [self, clamped](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (!err.isEmpty()) { self->say(false, "倍速设置失败：" + err, "Speed change failed: " + err, "速度の変更に失敗：" + err); return; }
        const int nextSpeed = o.value("value").toInt(clamped);
        if (self->m_speed != nextSpeed) {
            self->m_speed = nextSpeed;
            emit self->changed();
        }
    });
}

void RuntimeSession::setCtrlSkip(bool enabled)
{
    QPointer<RuntimeSession> self(this);
    m_client.send("skip", {{"enabled", enabled}}, [self, enabled](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (!err.isEmpty()) { self->say(false, "Ctrl 快进设置失败", "Ctrl skip failed", "Ctrl 早送りの設定に失敗"); return; }
        const bool nextSkip = o.value("value").toBool(enabled);
        if (self->m_skip != nextSkip) {
            self->m_skip = nextSkip;
            emit self->changed();
        }
    });
}

void RuntimeSession::skipMovie()
{
    QPointer<RuntimeSession> self(this);
    m_client.send("skipMovie", {}, [self](const QJsonObject &o, const QString &err) {
        if (!self) return;
        const bool ok = err.isEmpty() && o.value("value").toBool();
        self->say(ok, ok ? "已跳过动画" : "当前没有可跳过的动画", ok ? "Movie skipped" : "No movie is playing",
                  ok ? "ムービーをスキップしました" : "スキップできるムービーはありません");
    });
}

void RuntimeSession::setLockBit(int bit, bool on) { setLocks(on ? (m_locks | bit) : (m_locks & ~bit)); }

void RuntimeSession::setLocks(int mask)
{
    QPointer<RuntimeSession> self(this);
    auto done = [self, mask](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (!err.isEmpty()) { self->say(false, "锁定设置失败：" + err, "Lock change failed: " + err, "ロックの変更に失敗：" + err); return; }
        const int nextLocks = o.value("value").toInt(mask);
        const bool lockChanged = self->m_locks != nextLocks;
        self->m_locks = nextLocks;
        if (self->m_engine == 1 || self->m_engine == 0) {   // System 3.5 / System 3 lock masks are persisted by the launcher
            Runtime::Prefs p = Runtime::loadPrefs(self->m_root, self->m_instance);
            if (self->m_engine == 1) p.system35Locks = self->m_locks;
            else p.system3Locks = self->m_locks;
            Runtime::savePrefs(self->m_root, self->m_instance, p);
        }
        if (lockChanged) emit self->changed();
    };
    if (m_engine == 2) m_client.send("setGameLocks", {{"gameID", m_liveGame}, {"mask", mask}}, done);
    else m_client.send("setLocks", {{"mask", mask}}, done);
}

void RuntimeSession::action(const QJsonObject &act, const QString &okZh, const QString &okEn, const QString &okJa)
{
    QPointer<RuntimeSession> self(this);
    m_client.send("action", {{"action", act}}, [self, okZh, okEn, okJa](const QJsonObject &o, const QString &err) {
        if (!self) return;
        const bool ok = err.isEmpty() && o.value("value").toBool();
        if (ok) self->say(true, okZh, okEn, okJa);
        else self->say(false, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました");
        self->refresh();
    });
}

void RuntimeSession::applyQuickAction(int index)
{
    const QVariantList acts = definition().value("actions").toList();
    if (index < 0 || index >= acts.size()) return;
    const QVariantMap a = acts[index].toMap();
    const QString zh = a.value("doneZh").toString(), en = a.value("doneEn").toString(), ja = a.value("doneJa").toString();
    if (!a.value("system35").toString().isEmpty()) {
        QPointer<RuntimeSession> self(this);
        m_client.send("action35", {{"action", a.value("system35").toString()}}, [self, zh, en, ja](const QJsonObject &o, const QString &err) {
            if (!self) return;
            const bool ok = err.isEmpty() && o.value("value").toBool();
            if (ok) self->say(true, zh, en, ja); else self->say(false, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました");
            self->refresh();
        });
        return;
    }
    action(QJsonObject::fromVariantMap(a.value("system4").toMap()), zh, en, ja);
}

void RuntimeSession::applyCheatCode(const QString &code)
{
    if (code.trimmed().isEmpty()) return;
    action({{"cheatCode", code.trimmed()}}, "作弊码已发送", "Cheat code sent", "チートコードを送信しました");
}

void RuntimeSession::applyResources(const QVariantMap &values)
{
    QJsonObject payload;
    for (auto it = values.begin(); it != values.end(); ++it) {
        bool ok = false;
        const int n = it.value().toString().trimmed().toInt(&ok);
        if (ok) payload[it.key()] = n;
    }
    if (payload.isEmpty()) return;
    action(payload, "数值与资源已更新", "Resources updated", "数値・リソースを更新しました");
}

void RuntimeSession::applyCharacter(int target, const QVariantMap &values, int scope)
{
    const QVariantMap group = activeCharGroup();
    const QString editKey = group.value(QStringLiteral("editKey"), QStringLiteral("exCharEdit")).toString();
    const QString indexKey = group.value(QStringLiteral("indexKey"), QStringLiteral("target")).toString();
    const QString scopeKey = group.value(QStringLiteral("scopeKey")).toString();

    QJsonObject edit{{indexKey, target}};
    if (!scopeKey.isEmpty() && scope >= 0)
        edit[scopeKey] = scope;
    for (auto it = values.begin(); it != values.end(); ++it) {
        bool ok = false;
        const int n = it.value().toString().trimmed().toInt(&ok);
        if (ok) edit[it.key()] = n;
    }
    if (edit.size() <= (scope >= 0 && !scopeKey.isEmpty() ? 2 : 1)) return;
    action({{editKey, edit}}, "角色属性已更新", "Character updated", "キャラ属性を更新しました");
}

void RuntimeSession::boostCharacter(int target)
{
    QJsonObject edit = QJsonObject::fromVariantMap(definition().value("charBoost").toMap());
    if (edit.isEmpty()) return;
    edit["target"] = target;
    action({{"exCharEdit", edit}}, "已强化角色属性", "Character boosted", "キャラ属性を強化しました");
}

void RuntimeSession::applySrItemEdit(int itemId, int count)
{
    if (itemId < 1) return;
    const int clamped = qBound(0, count, 99);
    action({{"srItemEdit", QJsonObject{{"itemId", itemId}, {"count", clamped}}}},
           "物品已更新", "Item updated", "アイテムを更新しました");
}

void RuntimeSession::applyModItemEdit(const QString &id, int count, int maxCount)
{
    if (id.trimmed().isEmpty()) return;
    const int hi = maxCount > 0 ? maxCount : 99;
    const int clamped = qBound(0, count, hi);
    action({{"modItemEdit", QJsonObject{{"id", id.trimmed()}, {"count", clamped}}}},
           "已更新", "Updated", "更新しました");
}

void RuntimeSession::applySrItemBatch(bool allConsumables, bool allEquips)
{
    QJsonObject payload;
    if (allConsumables) payload[QStringLiteral("srGiveAllConsumables")] = true;
    if (allEquips) payload[QStringLiteral("srGiveAllEquips")] = true;
    if (payload.isEmpty()) return;
    if (allConsumables && !allEquips) {
        action(payload, "全部消耗品已补满 ×99", "All consumables set to ×99", "全消費アイテムを99個にしました");
    } else if (allEquips && !allConsumables) {
        action(payload, "已获得全部普通装备", "Obtained all equippable items", "全通常装備を入手しました");
    } else {
        action(payload, "物品批量获取已完成", "Batch items granted", "アイテムを一括入手しました");
    }
}

void RuntimeSession::setUiScale(int fontPercent, int scrollbarPercent)
{
    setFontAdjustments(fontPercent, m_letterSpacing, m_lineSpacing, m_overflowGuard, scrollbarPercent);
}

void RuntimeSession::setFontAdjustments(int fontPercent, int letterSpacingPercent, int lineSpacingPercent, bool overflowGuard, int scrollbarPercent)
{
    if (m_engine != 2 && m_engine != 1) return;
    const int fp = Runtime::clampFontScale(fontPercent);
    const int ls = Runtime::clampSpacingPercent(letterSpacingPercent);
    const int lh = Runtime::clampSpacingPercent(lineSpacingPercent);
    const int sp = (m_engine == 2) ? Runtime::clampScrollbarScale(scrollbarPercent) : 100;
    Runtime::Prefs p = Runtime::loadPrefs(m_root, m_instance);
    p.fontScale = fp;
    p.letterSpacing = ls;
    p.lineSpacing = lh;
    p.overflowGuard = overflowGuard;
    p.scrollbarScale = sp;
    const QString fid = activeFontId();
    if (fp == 100 && ls == 100 && lh == 100 && overflowGuard) {
        p.fontAdjustments.remove(fid);
    } else {
        p.fontAdjustments[fid] = QVariantMap{
            {QStringLiteral("fontSizePercent"), fp},
            {QStringLiteral("letterSpacingPercent"), ls},
            {QStringLiteral("lineSpacingPercent"), lh},
            {QStringLiteral("overflowGuard"), overflowGuard},
        };
    }
    Runtime::savePrefs(m_root, m_instance, p);
    if (m_engine == 2) Runtime::syncSystem4UiScale(m_root, m_instance, fp, sp);
    if (m_fontScale != fp || m_letterSpacing != ls || m_lineSpacing != lh || m_overflowGuard != overflowGuard || m_scrollbarScale != sp) {
        m_fontScale = fp;
        m_letterSpacing = ls;
        m_lineSpacing = lh;
        m_overflowGuard = overflowGuard;
        m_scrollbarScale = sp;
        emit uiScaleChanged();
    }
    QPointer<RuntimeSession> self(this);
    m_client.send("fontAdjustments",
                  {{"font", fp}, {"letterSpacing", ls}, {"lineSpacing", lh}, {"overflowGuard", overflowGuard}, {"scrollbar", sp}},
                  [self, fp, sp](const QJsonObject &, const QString &err) {
        if (!self) return;
        if (!err.isEmpty()) {
            self->m_client.send("scale", {{"font", fp}, {"scrollbar", sp}}, [self](const QJsonObject &, const QString &err2) {
                if (!self) return;
                self->say(err2.isEmpty(), err2.isEmpty() ? "界面缩放已应用" : "缩放失败：" + err2,
                          err2.isEmpty() ? "UI scale applied" : "Scale failed: " + err2,
                          err2.isEmpty() ? "UI スケールを適用しました" : "スケール変更に失敗：" + err2);
            });
            return;
        }
        self->say(true, "字体与界面微调已应用", "Typography & UI scale applied", "フォント・UI 設定を適用しました");
    });
}

void RuntimeSession::moveMenuSection(const QString &sectionId, int delta)
{
    QStringList order = Runtime::normalizeMenuSectionOrder(m_sectionOrder);
    const int idx = order.indexOf(sectionId.trimmed().toLower());
    const int dst = idx + delta;
    if (idx < 0 || dst < 0 || dst >= order.size()) return;
    order.swapItemsAt(idx, dst);
    m_sectionOrder = order;
    Runtime::Prefs p = Runtime::loadPrefs(m_root, m_instance);
    p.sectionOrder = order;
    Runtime::savePrefs(m_root, m_instance, p);
    emit menuSectionOrderChanged();
}

void RuntimeSession::resetMenuSectionOrder()
{
    m_sectionOrder = Runtime::defaultMenuSectionOrder();
    Runtime::Prefs p = Runtime::loadPrefs(m_root, m_instance);
    p.sectionOrder = m_sectionOrder;
    Runtime::savePrefs(m_root, m_instance, p);
    emit menuSectionOrderChanged();
}

void RuntimeSession::setUpscaler(const QVariantMap &cfg)
{
    if (!(m_engine == 2 || m_engine == 1)) return;

    int modeInt = 0;
    const QVariant modeVal = cfg.value(QStringLiteral("mode"));
    if (modeVal.typeId() == QMetaType::QString) {
        bool okNum = false;
        const int parsed = modeVal.toString().trimmed().toInt(&okNum);
        modeInt = okNum ? parsed : Core::upscalerModeFromName(modeVal.toString());
    } else {
        modeInt = modeVal.toInt();
    }
    if (modeInt < 0 || modeInt > 8) modeInt = 0;

    QVariantMap normalized = Core::upscalerDefaults(modeInt);
    if (modeInt != 0) {
        if (cfg.contains(QStringLiteral("strength")) && normalized.value(QStringLiteral("supportsStrength")).toBool())
            normalized[QStringLiteral("strength")] = std::clamp(cfg.value(QStringLiteral("strength")).toInt(), 0, 200);
        if (cfg.contains(QStringLiteral("deblur")) && normalized.value(QStringLiteral("supportsDeblur")).toBool())
            normalized[QStringLiteral("deblur")] = std::clamp(cfg.value(QStringLiteral("deblur")).toInt(), 0, 100);
        if (cfg.contains(QStringLiteral("edgeThreshold")) && normalized.value(QStringLiteral("supportsEdgeThreshold")).toBool())
            normalized[QStringLiteral("edgeThreshold")] = std::clamp(cfg.value(QStringLiteral("edgeThreshold")).toInt(), 0, 100);
        if (cfg.contains(QStringLiteral("softness")) && normalized.value(QStringLiteral("supportsSoftness")).toBool())
            normalized[QStringLiteral("softness")] = std::clamp(cfg.value(QStringLiteral("softness")).toInt(), 0, 100);
        if (cfg.contains(QStringLiteral("antiRing")) && normalized.value(QStringLiteral("supportsAntiRing")).toBool())
            normalized[QStringLiteral("antiRing")] = cfg.value(QStringLiteral("antiRing")).toBool();
        if (cfg.contains(QStringLiteral("vibrance")))
            normalized[QStringLiteral("vibrance")] = std::clamp(cfg.value(QStringLiteral("vibrance")).toInt(), -50, 50);
        if (cfg.contains(QStringLiteral("gamma")))
            normalized[QStringLiteral("gamma")] = std::clamp(cfg.value(QStringLiteral("gamma")).toInt(), 70, 130);
        if (cfg.contains(QStringLiteral("minScale")))
            normalized[QStringLiteral("minScale")] = std::clamp(cfg.value(QStringLiteral("minScale")).toInt(), 100, 200);
    }

    if (!m_gameDir.isEmpty() && Core::setUpscalerConfig(m_gameDir, normalized))
        m_upscaler = Core::upscalerConfig(m_gameDir);
    else
        m_upscaler = normalized;
    emit upscalerChanged();

    const QString modeName = Core::upscalerModeName(modeInt);
    QJsonObject params{{QStringLiteral("mode"), modeName}};
    if (modeInt != 0) {
        if (m_upscaler.value(QStringLiteral("supportsStrength")).toBool())
            params[QStringLiteral("strength")] = m_upscaler.value(QStringLiteral("strength")).toInt();
        if (m_upscaler.value(QStringLiteral("supportsDeblur")).toBool())
            params[QStringLiteral("deblur")] = m_upscaler.value(QStringLiteral("deblur")).toInt();
        if (m_upscaler.value(QStringLiteral("supportsEdgeThreshold")).toBool())
            params[QStringLiteral("edgeThreshold")] = m_upscaler.value(QStringLiteral("edgeThreshold")).toInt();
        if (m_upscaler.value(QStringLiteral("supportsSoftness")).toBool())
            params[QStringLiteral("softness")] = m_upscaler.value(QStringLiteral("softness")).toInt();
        if (m_upscaler.value(QStringLiteral("supportsAntiRing")).toBool())
            params[QStringLiteral("antiRing")] = m_upscaler.value(QStringLiteral("antiRing")).toBool() ? 1 : 0;
        params[QStringLiteral("vibrance")] = m_upscaler.value(QStringLiteral("vibrance")).toInt();
        params[QStringLiteral("gamma")] = m_upscaler.value(QStringLiteral("gamma")).toInt();
        params[QStringLiteral("minScale")] = m_upscaler.value(QStringLiteral("minScale")).toInt();
    }

    QPointer<RuntimeSession> self(this);
    m_client.send(QStringLiteral("setUpscaler"), params, [self](const QJsonObject &o, const QString &err) {
        if (!self) return;
        const bool ok = err.isEmpty() && o.value(QStringLiteral("value")).toBool();
        const QString detail = err.isEmpty() ? QStringLiteral("unsupported") : err;
        self->say(ok,
                  ok ? QStringLiteral("画面超分已实时生效") : QStringLiteral("画面超分热切换失败：") + detail,
                  ok ? QStringLiteral("Image upscaling applied live") : QStringLiteral("Upscaler hot-reload failed: ") + detail,
                  ok ? QStringLiteral("画面アップスケーリングを即時適用しました") : QStringLiteral("アップスケーリングの即時切替に失敗：") + detail);
    });
}

void RuntimeSession::setUpscalerMode(const QString &mode)
{
    if (!(m_engine == 2 || m_engine == 1)) return;
    bool okNum = false;
    const int parsed = mode.trimmed().toInt(&okNum);
    const int modeInt = okNum ? parsed : Core::upscalerModeFromName(mode);
    setUpscaler(Core::upscalerDefaults(modeInt));
}

void RuntimeSession::restartGame()
{
    QPointer<RuntimeSession> self(this);
    m_client.send("restart", {}, [self](const QJsonObject &o, const QString &err) {
        if (!self) return;
        const bool ok = err.isEmpty() && o.value("value").toBool();
        self->say(ok, ok ? "已请求重新开始游戏" : "重启请求失败", ok ? "Restart requested" : "Restart failed",
                  ok ? "再起動を要求しました" : "再起動に失敗しました");
    });
}

void RuntimeSession::closeGame()
{
    emit closeRequested();
}

void RuntimeSession::requestQuit()
{
    m_client.send(QStringLiteral("quit"), {}, [](const QJsonObject &, const QString &) {});
}

void RuntimeSession::setHidden(bool hidden)
{
    QPointer<RuntimeSession> self(this);
    m_client.send(hidden ? "hide" : "show", {}, [self, hidden](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (err.isEmpty() && o.value("value").toBool() && self->m_hidden != hidden) {
            self->m_hidden = hidden;
            emit self->changed();
        }
    });
}

void RuntimeSession::sayQuickSaveError(const QString &code)
{
    if (code == QStringLiteral("movie_playing"))
        say(false, QStringLiteral("视频播放期间无法即时存档"),
            QStringLiteral("Unavailable during movie playback"),
            QStringLiteral("動画再生中はクイックセーブできません"));
    else if (code == QStringLiteral("ain_mismatch"))
        say(false, QStringLiteral("该存档与当前游戏版本不匹配"),
            QStringLiteral("Incompatible with current game version"),
            QStringLiteral("現在のゲームとバージョンが一致しません"));
    else if (code == QStringLiteral("slot_empty"))
        say(false, QStringLiteral("该槽位为空"),
            QStringLiteral("Slot is empty"),
            QStringLiteral("スロットが空です"));
    else if (code == QStringLiteral("invalid_slot"))
        say(false, QStringLiteral("无效的槽位编号"),
            QStringLiteral("Invalid slot number"),
            QStringLiteral("無効なスロット番号です"));
    else if (code == QStringLiteral("timeout"))
        say(false, QStringLiteral("游戏正忙，请稍后重试"),
            QStringLiteral("Game is busy, please try again"),
            QStringLiteral("ゲームがビジー状態です。再試行してください"));
    else if (code == QStringLiteral("busy"))
        say(false, QStringLiteral("操作进行中，请稍候"),
            QStringLiteral("Operation in progress"),
            QStringLiteral("処理中です"));
    else if (code == QStringLiteral("unsupported"))
        say(false, QStringLiteral("当前引擎不支持即时存档"),
            QStringLiteral("Quick save is not supported by this engine"),
            QStringLiteral("このエンジンではクイックセーブに未対応です"));
    else if (code == QStringLiteral("no_save_dir"))
        say(false, QStringLiteral("未找到存档目录"),
            QStringLiteral("Save directory unavailable"),
            QStringLiteral("セーブフォルダが見つかりません"));
    else if (code == QStringLiteral("not_ready"))
        say(false, QStringLiteral("游戏尚未就绪"),
            QStringLiteral("Game is not ready"),
            QStringLiteral("ゲームの準備ができていません"));
    else {
        const QString detail = code.isEmpty() ? QStringLiteral("unknown") : code;
        say(false, QStringLiteral("即时存档操作失败：") + detail,
            QStringLiteral("Quick save failed: ") + detail,
            QStringLiteral("クイックセーブ操作に失敗：") + detail);
    }
}

void RuntimeSession::applyAudioMixerJson(const QString &raw)
{
    const QJsonObject j = QJsonDocument::fromJson(raw.toUtf8()).object();
    if (j.isEmpty()) return;
    QVariantMap m = m_audioMixer;
    m["supported"] = j.value("supported").toBool(false);
    if (j.contains("initialized")) m["initialized"] = j.value("initialized").toBool(false);
    if (j.contains("hasVoice")) m["hasVoice"] = j.value("hasVoice").toBool(false);
    if (j.contains("master")) m["master"] = std::clamp(j.value("master").toInt(100), 0, 150);
    if (j.contains("bgm")) m["bgm"] = std::clamp(j.value("bgm").toInt(100), 0, 200);
    if (j.contains("se")) m["se"] = std::clamp(j.value("se").toInt(100), 0, 200);
    if (j.contains("voice")) m["voice"] = std::clamp(j.value("voice").toInt(100), 0, 200);
    if (j.contains("muteMask")) m["muteMask"] = j.value("muteMask").toInt(0) & 0x0f;
    if (m != m_audioMixer) {
        m_audioMixer = std::move(m);
        emit audioMixerChanged();
    }
}

void RuntimeSession::applyQuickSaveJson(const QString &raw)
{
    const QJsonObject j = QJsonDocument::fromJson(raw.toUtf8()).object();
    if (j.isEmpty()) return;
    const bool supported = j.value("supported").toBool(false);
    const int maxSlots = j.value("maxSlots").toInt(supported ? 10 : 0);
    QVariantList slotsList;
    for (const QJsonValue &v : j.value("slots").toArray()) {
        const QJsonObject s = v.toObject();
        slotsList << QVariantMap{
            {"slot", s.value("slot").toInt()},
            {"exists", s.value("exists").toBool(false)},
            {"compatible", s.value("compatible").toBool(false)},
            {"timestampMs", static_cast<qint64>(s.value("timestampMs").toDouble(0))},
            {"sizeBytes", static_cast<qint64>(s.value("sizeBytes").toDouble(0))},
            {"thumbnailPath", s.value("thumbnailPath").toString()},
        };
    }
    QVariantMap nextQuickSave{
        {"supported", supported},
        {"maxSlots", maxSlots},
        {"ainSig", j.value("ainSig").toString()},
        {"slots", slotsList},
    };
    if (nextQuickSave != m_quickSave) {
        m_quickSave = std::move(nextQuickSave);
        emit quickSaveChanged();
    }
}

void RuntimeSession::refreshAudioMixer()
{
    QPointer<RuntimeSession> self(this);
    m_client.send("getAudioMixer", {}, [self](const QJsonObject &o, const QString &err) {
        if (!self || !err.isEmpty()) return;
        const QString raw = o.value("json").toString();
        if (!raw.isEmpty()) self->applyAudioMixerJson(raw);
    });
}

void RuntimeSession::setAudioMixer(int master, int bgm, int se, int voice, int muteMask)
{
    const int cMaster = Runtime::clampMixerMaster(master);
    const int cBgm = Runtime::clampMixerChannel(bgm);
    const int cSe = Runtime::clampMixerChannel(se);
    const int cVoice = Runtime::clampMixerChannel(voice);
    const int cMute = Runtime::clampMixerMuteMask(muteMask);
    if ((m_engine == 2 || m_engine == 1) && !m_root.isEmpty() && !m_instance.isEmpty()) {
        Runtime::Prefs p = Runtime::loadPrefs(m_root, m_instance);
        p.mixerMaster = cMaster;
        p.mixerBgm = cBgm;
        p.mixerSe = cSe;
        p.mixerVoice = cVoice;
        p.mixerMuteMask = cMute;
        Runtime::savePrefs(m_root, m_instance, p);
    }
    QPointer<RuntimeSession> self(this);
    m_client.send("setAudioMixer",
                  {{"master", cMaster}, {"bgm", cBgm}, {"se", cSe}, {"voice", cVoice}, {"muteMask", cMute}},
                  [self, cMaster, cBgm, cSe, cVoice, cMute](const QJsonObject &o, const QString &err) {
                      if (!self) return;
                      if (!err.isEmpty()) {
                          self->say(false, QStringLiteral("混音器设置失败：") + err,
                                    QStringLiteral("Audio mixer update failed: ") + err,
                                    QStringLiteral("ミキサーの設定に失敗：") + err);
                          return;
                      }
                      const QString raw = o.value("json").toString();
                      if (!raw.isEmpty()) {
                          self->applyAudioMixerJson(raw);
                      } else {
                          QVariantMap nextMixer = self->m_audioMixer;
                          nextMixer["master"] = cMaster;
                          nextMixer["bgm"] = cBgm;
                          nextMixer["se"] = cSe;
                          nextMixer["voice"] = cVoice;
                          nextMixer["muteMask"] = cMute;
                          if (nextMixer != self->m_audioMixer) {
                              self->m_audioMixer = std::move(nextMixer);
                              emit self->audioMixerChanged();
                          }
                          self->refreshAudioMixer();
                      }
                      if (!o.value("value").toBool(true)) {
                          self->say(false, QStringLiteral("当前引擎不支持独立混音器"),
                                    QStringLiteral("Audio mixer is not supported by this engine"),
                                    QStringLiteral("このエンジンではミキサーに未対応です"));
                      }
                  });
}

void RuntimeSession::resetAudioMixer()
{
    setAudioMixer(100, 100, 100, 100, 0);
}

void RuntimeSession::refreshQuickSaves()
{
    QPointer<RuntimeSession> self(this);
    m_client.send("quicksaveList", {}, [self](const QJsonObject &o, const QString &err) {
        if (!self || !err.isEmpty()) return;
        const QString raw = o.value("json").toString();
        if (!raw.isEmpty()) self->applyQuickSaveJson(raw);
    });
}

void RuntimeSession::quickSaveSlot(int slot)
{
    if (m_quickSaveBusy) return;
    m_quickSaveBusy = true;
    emit quickSaveBusyChanged();
    QPointer<RuntimeSession> self(this);
    m_client.send("quicksaveSave", {{"slot", slot}}, [self, slot](const QJsonObject &o, const QString &err) {
        if (!self) return;
        self->m_quickSaveBusy = false;
        if (!err.isEmpty()) {
            self->sayQuickSaveError(err);
            emit self->quickSaveBusyChanged();
            return;
        }
        const QJsonObject j = QJsonDocument::fromJson(o.value("json").toString().toUtf8()).object();
        if (j.value("ok").toBool()) {
            self->say(true, QStringLiteral("已即时保存到槽位 %1").arg(slot),
                      QStringLiteral("Saved to Quick Save Slot %1").arg(slot),
                      QStringLiteral("スロット %1 にクイックセーブしました").arg(slot));
        } else {
            self->sayQuickSaveError(j.value("error").toString(QStringLiteral("failed")));
        }
        emit self->quickSaveBusyChanged();
        self->refreshQuickSaves();
    }, 12000);
}

void RuntimeSession::quickLoadSlot(int slot)
{
    if (m_quickSaveBusy) return;
    m_quickSaveBusy = true;
    emit quickSaveBusyChanged();
    QPointer<RuntimeSession> self(this);
    m_client.send("quicksaveLoad", {{"slot", slot}}, [self, slot](const QJsonObject &o, const QString &err) {
        if (!self) return;
        self->m_quickSaveBusy = false;
        if (!err.isEmpty()) {
            self->sayQuickSaveError(err);
            emit self->quickSaveBusyChanged();
            return;
        }
        const QJsonObject j = QJsonDocument::fromJson(o.value("json").toString().toUtf8()).object();
        const bool ok = j.value("ok").toBool();
        if (ok) {
            self->say(true, QStringLiteral("已读取槽位 %1").arg(slot),
                      QStringLiteral("Loaded Quick Save Slot %1").arg(slot),
                      QStringLiteral("スロット %1 をロードしました").arg(slot));
        } else {
            self->sayQuickSaveError(j.value("error").toString(QStringLiteral("failed")));
        }
        emit self->quickSaveBusyChanged();
        if (ok) {
            self->refresh();
            self->refreshAudioMixer();
        }
        self->refreshQuickSaves();
    }, 12000);
}

void RuntimeSession::quickSaveDefaultSlot()
{
    if (m_quickSaveBusy) return;
    if (!quickSaveSupported()) {
        sayQuickSaveError(QStringLiteral("unsupported"));
        return;
    }
    quickSaveSlot(1);
}

void RuntimeSession::quickLoadDefaultSlot()
{
    if (m_quickSaveBusy) return;
    if (!quickSaveSupported()) {
        sayQuickSaveError(QStringLiteral("unsupported"));
        return;
    }
    // Let the engine evaluate Slot 1 authoritatively so an in-engine F5 or gamepad
    // quick save made since the last list refresh is never rejected by stale UI state.
    quickLoadSlot(1);
}

void RuntimeSession::deleteQuickSaveSlot(int slot)
{
    if (m_quickSaveBusy) return;
    m_quickSaveBusy = true;
    emit quickSaveBusyChanged();
    QPointer<RuntimeSession> self(this);
    m_client.send("quicksaveDelete", {{"slot", slot}}, [self, slot](const QJsonObject &o, const QString &err) {
        if (!self) return;
        self->m_quickSaveBusy = false;
        if (!err.isEmpty()) {
            self->sayQuickSaveError(err);
            emit self->quickSaveBusyChanged();
            return;
        }
        const QJsonObject j = QJsonDocument::fromJson(o.value("json").toString().toUtf8()).object();
        if (j.value("ok").toBool()) {
            self->say(true, QStringLiteral("已删除槽位 %1").arg(slot),
                      QStringLiteral("Deleted Quick Save Slot %1").arg(slot),
                      QStringLiteral("スロット %1 を削除しました").arg(slot));
        } else {
            self->sayQuickSaveError(j.value("error").toString(QStringLiteral("failed")));
        }
        emit self->quickSaveBusyChanged();
        self->refreshQuickSaves();
    });
}

void RuntimeSession::takeScreenshot()
{
    takeScreenshotWithPicturesDir(QString());
}

QString RuntimeSession::screenshotsDirectory() const
{
    return screenshotsDirectoryWithPicturesDir(QString());
}

QString RuntimeSession::screenshotsDirectoryWithPicturesDir(const QString &preferredPicturesDir) const
{
    if (!m_lastScreenshotPath.isEmpty()) {
        const QFileInfo fi(m_lastScreenshotPath);
        if (fi.exists() && fi.isFile()) {
            const QString parent = fi.absolutePath();
            if (!parent.isEmpty() && QDir(parent).exists())
                return parent;
        }
    }
    const QString root = m_root.isEmpty() ? Paths::dataRoot() : m_root;
    return Runtime::screenshotDirectory(root, preferredPicturesDir);
}

bool RuntimeSession::openScreenshotsFolder() const
{
    const QString dir = screenshotsDirectory();
    if (dir.isEmpty() || !QDir().mkpath(dir))
        return false;
    // Goes through xdg-open, or org.freedesktop.portal.OpenURI inside Flatpak.
    return QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void RuntimeSession::takeScreenshotWithPicturesDir(const QString &preferredPicturesDir)
{
    if (m_screenshotBusy) return;
    if (m_engine < 0 || m_engine > 2) {
        const QString l = lang();
        const QString zh = QStringLiteral("当前引擎不支持纯净截图");
        const QString en = QStringLiteral("Clean screenshot is not supported by this engine");
        const QString ja = QStringLiteral("このエンジンはクリーン撮影に対応していません");
        const QString msg = l == "en" ? en : l == "ja" ? ja : zh;
        m_screenshotStatus = msg;
        emit screenshotStatusChanged();
        say(false, zh, en, ja);
        emit screenshotCompleted(false, msg);
        return;
    }

    const QString outPath = Runtime::screenshotOutputPath(m_title, m_engine, m_root, preferredPicturesDir);
    const QString parentDir = QFileInfo(outPath).absolutePath();
    if (outPath.isEmpty() || !QDir().mkpath(parentDir)) {
        const QString l = lang();
        const QString zh = QStringLiteral("无法创建截图保存目录");
        const QString en = QStringLiteral("Could not create screenshot directory");
        const QString ja = QStringLiteral("保存先フォルダーを作成できませんでした");
        const QString msg = l == "en" ? en : l == "ja" ? ja : zh;
        m_screenshotStatus = msg;
        emit screenshotStatusChanged();
        say(false, zh, en, ja);
        emit screenshotCompleted(false, msg);
        return;
    }

    m_screenshotBusy = true;
    emit screenshotBusyChanged();
    {
        const QString l = lang();
        m_screenshotStatus = l == "en" ? QStringLiteral("Capturing clean screenshot...")
                           : l == "ja" ? QStringLiteral("クリーン撮影中…")
                                       : QStringLiteral("正在截取纯净画面……");
        emit screenshotStatusChanged();
    }

    QPointer<RuntimeSession> self(this);
    m_client.send(QStringLiteral("screenshot"), {{QStringLiteral("path"), outPath}},
                  [self, outPath](const QJsonObject &o, const QString &err) {
        if (!self) return;
        self->m_screenshotBusy = false;
        emit self->screenshotBusyChanged();

        const QString l = self->lang();
        auto finishError = [&](const QString &code) {
            QString zh, en, ja;
            if (code == QStringLiteral("busy")) {
                zh = QStringLiteral("正在截图中，请稍候");
                en = QStringLiteral("Screenshot already in progress");
                ja = QStringLiteral("撮影処理中です");
            } else if (code == QStringLiteral("timeout") || code == QStringLiteral("Timed out")) {
                zh = QStringLiteral("截图超时，请确认游戏画面正在渲染");
                en = QStringLiteral("Screenshot timed out — check that the game is rendering");
                ja = QStringLiteral("タイムアウトしました。ゲームが描画中か確認してください");
            } else if (code == QStringLiteral("mkdir_failed")) {
                zh = QStringLiteral("无法创建截图保存目录");
                en = QStringLiteral("Could not create screenshot directory");
                ja = QStringLiteral("保存先フォルダーを作成できませんでした");
            } else if (code == QStringLiteral("invalid_path") || code == QStringLiteral("Missing path")) {
                zh = QStringLiteral("无效的截图保存路径");
                en = QStringLiteral("Invalid screenshot path");
                ja = QStringLiteral("無効な保存先パスです");
            } else if (code == QStringLiteral("vm_stopped")) {
                zh = QStringLiteral("游戏进程已停止");
                en = QStringLiteral("Game process has stopped");
                ja = QStringLiteral("ゲームプロセスが停止しました");
            } else if (code == QStringLiteral("capture_failed") || code == QStringLiteral("failed") || code.isEmpty()) {
                zh = QStringLiteral("纯净截图失败，请稍后重试");
                en = QStringLiteral("Clean screenshot failed");
                ja = QStringLiteral("クリーン撮影に失敗しました");
            } else {
                zh = QStringLiteral("纯净截图失败：") + code;
                en = QStringLiteral("Clean screenshot failed: ") + code;
                ja = QStringLiteral("クリーン撮影に失敗：") + code;
            }
            const QString msg = l == "en" ? en : l == "ja" ? ja : zh;
            self->m_screenshotStatus = msg;
            emit self->screenshotStatusChanged();
            self->say(false, zh, en, ja);
            emit self->screenshotCompleted(false, msg);
        };

        if (!err.isEmpty()) {
            finishError(err);
            return;
        }
        const QJsonObject j = QJsonDocument::fromJson(o.value(QStringLiteral("json")).toString().toUtf8()).object();
        if (j.value(QStringLiteral("ok")).toBool()) {
            const QString savedPath = j.value(QStringLiteral("path")).toString(outPath);
            if (!savedPath.isEmpty() && self->m_lastScreenshotPath != savedPath) {
                self->m_lastScreenshotPath = savedPath;
                emit self->screenshotChanged();
            }
            const QString fileName = QFileInfo(savedPath).fileName().isEmpty()
                ? savedPath
                : QFileInfo(savedPath).fileName();
            const QString zh = QStringLiteral("纯净截图已保存：") + fileName;
            const QString en = QStringLiteral("Clean screenshot saved: ") + fileName;
            const QString ja = QStringLiteral("スクリーンショットを保存しました：") + fileName;
            const QString msg = l == "en" ? en : l == "ja" ? ja : zh;
            self->m_screenshotStatus = msg;
            emit self->screenshotStatusChanged();
            self->say(true, zh, en, ja);
            emit self->screenshotCompleted(true, msg);
        } else {
            finishError(j.value(QStringLiteral("error")).toString(QStringLiteral("failed")));
        }
    }, 10000);
}

void RuntimeSession::readPerf()
{
    QFile f(m_perfFile);
    if (!f.open(QIODevice::ReadOnly)) return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.isEmpty()) return;
    QVariantMap p{{"fps", o.value("fps").toDouble()}, {"avgFrameMs", o.value("avg_frame_ms").toDouble()},
                  {"lowFps", o.value("one_percent_low_fps").toDouble()}, {"renderer", o.value("renderer").toString()},
                  {"engine", o.value("engine").toString()}, {"p95FrameMs", o.value("p95_frame_ms").toDouble()}, {"maxFrameMs", o.value("max_frame_ms").toDouble()}, {"totalFrames", o.value("total_frames").toDouble()}};
    QVariantList recent;
    for (const QJsonValue &v : o.value("recent_frame_times_ms").toArray()) recent << v.toDouble();
    p["recent"] = recent;
    m_perf = p;
    emit perfChanged();
}
