#include "runtimecontrol.h"
#include <algorithm>
#include <unistd.h>
#include "paths.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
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
int Runtime::clampScrollbarScale(int pct) { return std::clamp(pct, 75, 300); }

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
        p.scrollbarScale = clampScrollbarScale(o.value("scrollbarScalePercent").toInt(100));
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
        {"scrollbarScalePercent", clampScrollbarScale(p.scrollbarScale)}
    };
    f.write(QJsonDocument(o).toJson());
    return f.commit();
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
    req["expires"] = QDateTime::currentMSecsSinceEpoch() / 1000.0 + std::max(1.0, m_cur.timeoutMs / 1000.0);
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
    m_speed = prefs.speed;
    m_locks = engine == 1 ? prefs.system35Locks : engine == 0 ? prefs.system3Locks : 0;
    m_fontScale = prefs.fontScale;
    m_scrollbarScale = prefs.scrollbarScale;
    m_poll.setInterval(1000);
    connect(&m_poll, &QTimer::timeout, this, &RuntimeSession::refresh);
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
    if (a) { refresh(); m_poll.start(); } else m_poll.stop();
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

void RuntimeSession::applySnapshot(const QJsonObject &o)
{
    m_connected = true;
    m_failures = 0;
    m_liveGame = o.value("game").toString();
    m_speed = o.value("speed").toInt(m_speed);
    m_skip = o.value("skip").toBool();
    m_movie = o.value("movieActive").toBool();
    m_locks = o.value("locks").toInt();
    const QJsonObject st = QJsonDocument::fromJson(o.value("state").toString().toUtf8()).object();
    m_state = st.toVariantMap();
    m_chars.clear();
    QVariantMap all{{"index", -1}, {"label", lang() == "en" ? QStringLiteral("All Characters (Batch)")
                                             : lang() == "ja" ? QStringLiteral("全キャラ一括編集") : QStringLiteral("全体角色（批量修改）")},
                    {"values", QVariantMap()}};
    m_chars << all;
    for (const QJsonValue &v : st.value("exCharacters").toArray()) {
        const QJsonObject c = v.toObject();
        const int idx = c.value("index").toInt(-1);
        if (idx < 0) continue;
        QString name = c.value("name").toString().trimmed();
        if (name.isEmpty()) name = QStringLiteral("#%1").arg(idx);
        if (c.contains("lv")) name += QStringLiteral(" Lv%1").arg(c.value("lv").toInt());
        if (c.contains("hp")) name += c.contains("hpMax") ? QStringLiteral(" HP %1/%2").arg(c.value("hp").toInt()).arg(c.value("hpMax").toInt())
                                                          : QStringLiteral(" HP %1").arg(c.value("hp").toInt());
        m_chars << QVariantMap{{"index", idx}, {"label", name}, {"values", c.toVariantMap()}};
    }
    emit changed();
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
        self->applySnapshot(o);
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
        self->m_speed = o.value("value").toInt(clamped);
        emit self->changed();
    });
}

void RuntimeSession::setCtrlSkip(bool enabled)
{
    QPointer<RuntimeSession> self(this);
    m_client.send("skip", {{"enabled", enabled}}, [self, enabled](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (!err.isEmpty()) { self->say(false, "Ctrl 快进设置失败", "Ctrl skip failed", "Ctrl 早送りの設定に失敗"); return; }
        self->m_skip = o.value("value").toBool(enabled);
        emit self->changed();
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
        self->m_locks = o.value("value").toInt(mask);
        if (self->m_engine == 1 || self->m_engine == 0) {   // System 3.5 / System 3 lock masks are persisted by the launcher
            Runtime::Prefs p = Runtime::loadPrefs(self->m_root, self->m_instance);
            if (self->m_engine == 1) p.system35Locks = self->m_locks;
            else p.system3Locks = self->m_locks;
            Runtime::savePrefs(self->m_root, self->m_instance, p);
        }
        emit self->changed();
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

void RuntimeSession::applyCharacter(int target, const QVariantMap &values)
{
    QJsonObject edit{{"target", target}};
    for (auto it = values.begin(); it != values.end(); ++it) {
        bool ok = false;
        const int n = it.value().toString().trimmed().toInt(&ok);
        if (ok) edit[it.key()] = n;
    }
    if (edit.size() <= 1) return;
    action({{"exCharEdit", edit}}, "角色属性已更新", "Character updated", "キャラ属性を更新しました");
}

void RuntimeSession::boostCharacter(int target)
{
    QJsonObject edit = QJsonObject::fromVariantMap(definition().value("charBoost").toMap());
    if (edit.isEmpty()) return;
    edit["target"] = target;
    action({{"exCharEdit", edit}}, "已强化角色属性", "Character boosted", "キャラ属性を強化しました");
}

void RuntimeSession::setUiScale(int fontPercent, int scrollbarPercent)
{
    const int fp = Runtime::clampFontScale(fontPercent);
    const int sp = Runtime::clampScrollbarScale(scrollbarPercent);
    Runtime::Prefs p = Runtime::loadPrefs(m_root, m_instance);
    p.fontScale = fp;
    p.scrollbarScale = sp;
    Runtime::savePrefs(m_root, m_instance, p);
    if (m_engine == 2) Runtime::syncSystem4UiScale(m_root, m_instance, fp, sp);
    if (m_fontScale != fp || m_scrollbarScale != sp) {
        m_fontScale = fp;
        m_scrollbarScale = sp;
        emit uiScaleChanged();
    }
    QPointer<RuntimeSession> self(this);
    m_client.send("scale", {{"font", fp}, {"scrollbar", sp}}, [self](const QJsonObject &, const QString &err) {
        if (!self) return;
        self->say(err.isEmpty(), err.isEmpty() ? "界面缩放已应用" : "缩放失败：" + err, err.isEmpty() ? "UI scale applied" : "Scale failed: " + err,
                  err.isEmpty() ? "UI スケールを適用しました" : "スケール変更に失敗：" + err);
    });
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

void RuntimeSession::setHidden(bool hidden)
{
    QPointer<RuntimeSession> self(this);
    m_client.send(hidden ? "hide" : "show", {}, [self, hidden](const QJsonObject &o, const QString &err) {
        if (!self) return;
        if (err.isEmpty() && o.value("value").toBool()) { self->m_hidden = hidden; emit self->changed(); }
    });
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
