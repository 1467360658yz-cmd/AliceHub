// Runtime controls (modifier mailbox), privacy hide/show, perf telemetry and the modifier catalog.
// A fake engine answers the mailbox exactly like cmake/linux/game_modifier_posix.c does
// (id echo, expiry check, atomic response file) so every RuntimeSession command is exercised.
#include "testutil.h"
#include "controllers.h"
#include "corebridge.h"
#include "paths.h"
#include "runtimecontrol.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTimer>
#include <algorithm>

class FakeEngine : public QObject
{
public:
    explicit FakeEngine(const QString &dir, int engine) : m_dir(dir), m_engine(engine)
    {
        connect(&m_timer, &QTimer::timeout, this, &FakeEngine::poll);
        m_timer.start(10);
    }
    QList<QJsonObject> requests;
    QList<double> expiresMargins;
    int speed = 100, locks = 0;
    bool skip = false, hidden = false, failActions = false;
    QJsonObject lastAction;
    QString game = "rance10";
    struct QuickSaveSlot {
        bool exists = false;
        bool compatible = true;
        qint64 timestampMs = 0;
        qint64 sizeBytes = 0;
        QString thumbnailPath;
    };
    int mixerMaster = 100, mixerBgm = 100, mixerSe = 100, mixerVoice = 100, mixerMuteMask = 0;
    bool mixerHasVoice = true, mixerInitialized = true;
    static constexpr int kQuickSaveMaxSlots = 10;
    QuickSaveSlot quickSaves[kQuickSaveMaxSlots];
    QString quickSaveError;
    int quickSaveLoadCount = 0;
    QString lastScreenshotPath;
    bool lastScreenshotParentExisted = false;
    QString screenshotError;
    QString screenshotTopLevelError;
    int screenshotCount = 0;
    QJsonObject lastUpscalerRequest;
    int upscalerSetCount = 0;
private:
    void poll()
    {
        QFile f(m_dir + "/modifier-request.json");
        if (!f.open(QIODevice::ReadOnly)) return;
        const QJsonObject q = QJsonDocument::fromJson(f.readAll()).object();
        const QString id = q.value("id").toString();
        if (id.isEmpty() || id == m_last) return;
        m_last = id;
        const double nowSec = QDateTime::currentMSecsSinceEpoch() / 1000.0;
        requests << q;
        expiresMargins << (q.value("expires").toDouble() - nowSec);
        QJsonObject r;
        if (q.value("expires").toDouble() < nowSec) r["error"] = "expired";
        else r = handle(q);
        r["id"] = id;
        QSaveFile out(m_dir + "/modifier-response.json");
        if (!out.open(QIODevice::WriteOnly)) return;
        out.write(QJsonDocument(r).toJson(QJsonDocument::Compact));
        out.commit();
    }
    QJsonObject handle(const QJsonObject &q)
    {
        const QString op = q.value("op").toString();
        if (op == "state") {
            QJsonObject st{{"gold", 12000}, {"exCharacters", QJsonArray{QJsonObject{{"index", 3}, {"name", "Rance"}, {"lv", 42}, {"hp", 900}, {"hpMax", 1200}},
                                                                         QJsonObject{{"index", 7}, {"name", ""}}}}};
            return {{"engine", m_engine == 2 ? "system4" : m_engine == 1 ? "system35" : "system3"}, {"game", game},
                    {"state", QString::fromUtf8(QJsonDocument(st).toJson(QJsonDocument::Compact))},
                    {"speed", speed}, {"skip", skip}, {"movieActive", true}, {"movieSeq", 4}, {"locks", locks}};
        }
        if (op == "speed") { speed = q.value("speed").toInt(); return {{"value", speed}}; }
        if (op == "skip") { skip = q.value("enabled").toBool(); return {{"value", skip}}; }
        if (op == "skipMovie" || op == "restart") return {{"value", true}};
        if (op == "setGameLocks" || op == "setLocks") { locks = q.value("mask").toInt(); return {{"value", locks}}; }
        if (op == "action" || op == "action35") {
            lastAction = op == "action" ? q.value("action").toObject() : QJsonObject{{"system35", q.value("action")}};
            return {{"value", !failActions}};
        }
        if (op == "scale") {
            if (m_engine == 1)
                return {{"value", true}, {"font", std::clamp(q.value("font").toInt(100), 75, 160)}};
            return {{"value", true}};
        }
        if (op == "setUpscaler" || op == "reloadUpscaler") {
            if (m_engine != 2 && m_engine != 1) return {{"value", false}};
            lastUpscalerRequest = q;
            ++upscalerSetCount;
            return {{"value", true}};
        }
        if (op == "hide" || op == "show") { hidden = op == "hide"; return {{"value", true}}; }
        if (op == "getAudioMixer") {
            if (m_engine == 0) return {{"json", QStringLiteral("{\"supported\":false}")}};
            QJsonObject m{{"supported", true}, {"initialized", mixerInitialized}, {"hasVoice", mixerHasVoice},
                          {"master", mixerMaster}, {"bgm", mixerBgm}, {"se", mixerSe}, {"voice", mixerVoice},
                          {"muteMask", mixerMuteMask}};
            return {{"json", QString::fromUtf8(QJsonDocument(m).toJson(QJsonDocument::Compact))}};
        }
        if (op == "setAudioMixer") {
            if (m_engine == 0) return {{"value", false}, {"json", QStringLiteral("{\"supported\":false}")}};
            mixerMaster = std::clamp(q.value("master").toInt(100), 0, 150);
            mixerBgm = std::clamp(q.value("bgm").toInt(100), 0, 200);
            mixerSe = std::clamp(q.value("se").toInt(100), 0, 200);
            mixerVoice = std::clamp(q.value("voice").toInt(100), 0, 200);
            mixerMuteMask = q.value("muteMask").toInt(0) & 0x0f;
            QJsonObject m{{"supported", true}, {"initialized", mixerInitialized}, {"hasVoice", mixerHasVoice},
                          {"master", mixerMaster}, {"bgm", mixerBgm}, {"se", mixerSe}, {"voice", mixerVoice},
                          {"muteMask", mixerMuteMask}};
            return {{"value", true}, {"json", QString::fromUtf8(QJsonDocument(m).toJson(QJsonDocument::Compact))}};
        }
        if (op == "quicksaveList") {
            if (m_engine != 2) return {{"json", QStringLiteral("{\"supported\":false,\"maxSlots\":0,\"slots\":[]}")}};
            QJsonArray slotsArr;
            for (int i = 0; i < kQuickSaveMaxSlots; ++i) {
                const QuickSaveSlot &sl = quickSaves[i];
                QJsonObject item{{"slot", i + 1}, {"exists", sl.exists}, {"compatible", sl.exists && sl.compatible},
                                 {"timestampMs", static_cast<double>(sl.exists ? sl.timestampMs : 0)}};
                if (sl.exists) {
                    item["sizeBytes"] = static_cast<double>(sl.sizeBytes);
                    if (!sl.thumbnailPath.isEmpty()) item["thumbnailPath"] = sl.thumbnailPath;
                }
                slotsArr << item;
            }
            QJsonObject root{{"supported", true}, {"maxSlots", kQuickSaveMaxSlots}, {"ainSig", QStringLiteral("0123456789abcdef")}, {"slots", slotsArr}};
            return {{"json", QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact))}};
        }
        if (op == "quicksaveSave") {
            if (m_engine != 2) return {{"json", QStringLiteral("{\"ok\":false,\"error\":\"unsupported\"}")}};
            const int slot = q.value("slot").toInt(0);
            if (!quickSaveError.isEmpty()) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", quickSaveError}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            if (slot < 1 || slot > kQuickSaveMaxSlots) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", QStringLiteral("invalid_slot")}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            const qint64 nowMs = 1700000000000LL + slot * 1000LL;
            quickSaves[slot - 1] = QuickSaveSlot{true, true, nowMs, 12345 + slot * 100, QStringLiteral("/tmp/slot_%1.png").arg(slot)};
            QJsonObject res{{"ok", true}, {"slot", slot}, {"timestampMs", static_cast<double>(nowMs)},
                            {"thumbnailPath", quickSaves[slot - 1].thumbnailPath}};
            return {{"json", QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Compact))}};
        }
        if (op == "quicksaveLoad") {
            if (m_engine != 2) return {{"json", QStringLiteral("{\"ok\":false,\"error\":\"unsupported\"}")}};
            const int slot = q.value("slot").toInt(0);
            if (!quickSaveError.isEmpty()) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", quickSaveError}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            if (slot < 1 || slot > kQuickSaveMaxSlots) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", QStringLiteral("invalid_slot")}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            const QuickSaveSlot &sl = quickSaves[slot - 1];
            if (!sl.exists) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", QStringLiteral("slot_empty")}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            if (!sl.compatible) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", QStringLiteral("ain_mismatch")}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            ++quickSaveLoadCount;
            QJsonObject res{{"ok", true}, {"slot", slot}};
            return {{"json", QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Compact))}};
        }
        if (op == "quicksaveDelete") {
            if (m_engine != 2) return {{"json", QStringLiteral("{\"ok\":false,\"error\":\"unsupported\"}")}};
            const int slot = q.value("slot").toInt(0);
            if (!quickSaveError.isEmpty()) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", quickSaveError}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            if (slot < 1 || slot > kQuickSaveMaxSlots) {
                QJsonObject errObj{{"ok", false}, {"slot", slot}, {"error", QStringLiteral("invalid_slot")}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            quickSaves[slot - 1] = QuickSaveSlot{};
            QJsonObject res{{"ok", true}, {"slot", slot}};
            return {{"json", QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Compact))}};
        }
        if (op == "screenshot") {
            ++screenshotCount;
            if (!screenshotTopLevelError.isEmpty())
                return {{"error", screenshotTopLevelError}};
            const QString path = q.value("path").toString();
            if (path.isEmpty())
                return {{"error", QStringLiteral("Missing path")}};
            lastScreenshotPath = path;
            lastScreenshotParentExisted = QDir(QFileInfo(path).absolutePath()).exists();
            if (!screenshotError.isEmpty()) {
                QJsonObject errObj{{"ok", false}, {"error", screenshotError}};
                return {{"json", QString::fromUtf8(QJsonDocument(errObj).toJson(QJsonDocument::Compact))}};
            }
            QJsonObject res{{"ok", true}, {"path", path}};
            return {{"json", QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Compact))}};
        }
        return {{"error", "unknown op"}};
    }
    QString m_dir, m_last;
    int m_engine;
    QTimer m_timer;
};

class TstRuntime : public QObject
{
    Q_OBJECT

    static bool waitFor(const std::function<bool()> &cond, int ms = 4000)
    {
        QElapsedTimer t; t.start();
        while (!cond() && t.elapsed() < ms) QTest::qWait(10);
        return cond();
    }
private slots:
    void ipcDirectoryIsPrivate()
    {
        const QString d = Runtime::createIpcDir();
        QVERIFY(!d.isEmpty());
        QVERIFY(d.startsWith(Runtime::ipcRoot()));
        QCOMPARE(QFileInfo(Runtime::ipcRoot()).permissions() & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteOther), QFileDevice::Permissions{});
        QVERIFY(Runtime::createIpcDir() != d);
        QDir(d).removeRecursively();
    }

    void prefsRoundTrip()
    {
        const QString id = "local:xsystem35:Kichikuou Rance";
        const Runtime::Prefs def = Runtime::loadPrefs(TestUtil::root(), id);
        QCOMPARE(def.speed, 100);
        QCOMPARE(def.system35Locks, 0);
        QCOMPARE(def.system3Locks, 0);
        QCOMPARE(def.fontScale, 100);
        QCOMPARE(def.letterSpacing, 100);
        QCOMPARE(def.lineSpacing, 100);
        QVERIFY(def.overflowGuard);
        QCOMPARE(def.scrollbarScale, 100);
        QCOMPARE(def.mixerMaster, 100);
        QCOMPARE(def.mixerBgm, 100);
        QCOMPARE(def.mixerSe, 100);
        QCOMPARE(def.mixerVoice, 100);
        QCOMPARE(def.mixerMuteMask, 0);
        Runtime::Prefs settings;
        settings.speed = 300;
        settings.system35Locks = 5;
        settings.system3Locks = 11;
        settings.fontScale = 130;
        settings.letterSpacing = 115;
        settings.lineSpacing = 120;
        settings.overflowGuard = false;
        settings.scrollbarScale = 210;
        QVERIFY(Runtime::savePrefs(TestUtil::root(), id, settings));
        const QJsonObject defSavedDoc = QJsonDocument::fromJson(TestUtil::slurp(Runtime::prefsPath(TestUtil::root(), id))).object();
        QVERIFY(!defSavedDoc.contains("audioMixer"));
        const Runtime::Prefs p = Runtime::loadPrefs(TestUtil::root(), id);
        QCOMPARE(p.speed, 300);
        QCOMPARE(p.system35Locks, 5);
        QCOMPARE(p.system3Locks, 11);
        QCOMPARE(p.fontScale, 130);
        QCOMPARE(p.letterSpacing, 115);
        QCOMPARE(p.lineSpacing, 120);
        QVERIFY(!p.overflowGuard);
        QCOMPARE(p.scrollbarScale, 210);
        QCOMPARE(p.mixerMaster, 100);
        QCOMPARE(p.mixerBgm, 100);
        QCOMPARE(p.mixerSe, 100);
        QCOMPARE(p.mixerVoice, 100);
        QCOMPARE(p.mixerMuteMask, 0);
        settings.mixerMaster = 999;
        settings.mixerBgm = -10;
        settings.mixerSe = 145;
        settings.mixerVoice = 250;
        settings.mixerMuteMask = 0xFF;
        QVERIFY(Runtime::savePrefs(TestUtil::root(), id, settings));
        const Runtime::Prefs pm = Runtime::loadPrefs(TestUtil::root(), id);
        QCOMPARE(pm.mixerMaster, 150);
        QCOMPARE(pm.mixerBgm, 0);
        QCOMPARE(pm.mixerSe, 145);
        QCOMPARE(pm.mixerVoice, 200);
        QCOMPARE(pm.mixerMuteMask, 15);
        QCOMPARE(Runtime::formatAudioMixerEnv(100, 100, 100, 100, 0), QString());
        QCOMPARE(Runtime::formatAudioMixerEnv(130, 60, 100, 120, 2), QStringLiteral("130,60,100,120,2"));
        QVERIFY(Runtime::prefsPath(TestUtil::root(), id).startsWith(TestUtil::root() + "/runtime-prefs/"));
        QVERIFY(!Runtime::prefsPath(TestUtil::root(), id).contains(':'));       // safe file name
        QCOMPARE(Runtime::clampSpeed(10), 50);
        QCOMPARE(Runtime::clampSpeed(9999), 500);
        QCOMPARE(Runtime::clampFontScale(10), 75);
        QCOMPARE(Runtime::clampFontScale(999), 160);
        QCOMPARE(Runtime::clampScrollbarScale(10), 75);
        QCOMPARE(Runtime::clampScrollbarScale(999), 300);

        // System 4 modifier_config.json UI scale sync preserves existing keys and removes 100% defaults.
        const QString modCfg = TestUtil::root() + "/xsystem4/modifier_config.json";
        QVERIFY(TestUtil::put(modCfg, R"({"lock_mask":7})"));
        QVERIFY(Runtime::syncSystem4UiScale(TestUtil::root(), "local:xsystem4:Rance10", 125, 180));
        QJsonObject doc = QJsonDocument::fromJson(TestUtil::slurp(modCfg)).object();
        QCOMPARE(doc.value("lock_mask").toInt(), 7);
        QCOMPARE(doc.value("game_font_scale_pct").toObject().value("local:xsystem4:Rance10").toInt(), 125);
        QCOMPARE(doc.value("game_scrollbar_scale_pct").toObject().value("local:xsystem4:Rance10").toInt(), 180);
        QVERIFY(Runtime::syncSystem4UiScale(TestUtil::root(), "local:xsystem4:Rance10", 100, 100));
        doc = QJsonDocument::fromJson(TestUtil::slurp(modCfg)).object();
        QCOMPARE(doc.value("lock_mask").toInt(), 7);
        QVERIFY(!doc.contains("game_font_scale_pct"));
        QVERIFY(!doc.contains("game_scrollbar_scale_pct"));
    }

    void catalogMatchesWindows()
    {
        ModifierCatalog *c = ModifierCatalog::instance();
        QVERIFY(c->count() >= 50);
        const QVariantMap r10 = c->find("rance10");
        QVERIFY(!r10.isEmpty());
        QVERIFY(!r10.value("locks").toList().isEmpty());
        QVERIFY(!r10.value("actions").toList().isEmpty());
        int s35 = 0;
        for (const QVariant &g : c->all()) if (g.toMap().value("engine").toString().contains("35")) ++s35;
        QVERIFY(s35 > 0);
        QVERIFY(c->find("does-not-exist").isEmpty());
    }

    void sessionControlsSystem4()
    {
        const QString dir = Runtime::createIpcDir();
        FakeEngine eng(dir, 2);
        RuntimeSession s("Rance X", 2, "/games/r10", "local:xsystem4:Rance10", TestUtil::root(), dir, QString());
        s.refresh();
        QVERIFY(waitFor([&] { return s.connected(); }));
        QCOMPARE(s.liveGame(), QString("rance10"));
        QVERIFY(s.movieActive());
        QCOMPARE(s.liveState().value("gold").toInt(), 12000);
        QCOMPARE(s.characters().size(), 3);                                       // batch + 2
        QCOMPARE(s.characters().at(1).toMap().value("label").toString(), QString("Rance Lv42 HP 900/1200"));
        QCOMPARE(s.characters().at(2).toMap().value("label").toString(), QString("#7"));
        QVERIFY(!s.definition().isEmpty());

        s.setSpeed(250);
        QVERIFY(waitFor([&] { return eng.speed == 250; }));
        QVERIFY(waitFor([&] { return Runtime::loadPrefs(TestUtil::root(), "local:xsystem4:Rance10").speed == 250; }));
        s.setSpeed(5000);
        QVERIFY(waitFor([&] { return eng.speed == 500; }));                       // clamped
        s.setCtrlSkip(true);
        QVERIFY(waitFor([&] { return eng.skip && s.ctrlSkip(); }));
        s.skipMovie();
        s.setLockBit(4, true);
        QVERIFY(waitFor([&] { return s.locks() == 4; }));
        QCOMPARE(eng.requests.last().value("op").toString(), QString("setGameLocks"));
        QCOMPARE(eng.requests.last().value("gameID").toString(), QString("rance10"));

        const QVariantList acts = s.definition().value("actions").toList();
        QVERIFY(!acts.isEmpty());
        s.applyQuickAction(0);
        QVERIFY(waitFor([&] { return !eng.lastAction.isEmpty(); }));
        QCOMPARE(eng.lastAction.toVariantMap(), acts.at(0).toMap().value("system4").toMap());
        QVERIFY(waitFor([&] { return s.feedbackOk() && !s.feedback().isEmpty(); }));

        eng.lastAction = {};
        s.applyResources({{"gold", QString("99999")}, {"bogus", QString("x")}});
        QVERIFY(waitFor([&] { return !eng.lastAction.isEmpty(); }));
        QCOMPARE(eng.lastAction, (QJsonObject{{"gold", 99999}}));
        eng.lastAction = {};
        s.applyCharacter(3, {{"lv", QString("60")}, {"hp", QString()}});
        QVERIFY(waitFor([&] { return !eng.lastAction.isEmpty(); }));
        QCOMPARE(eng.lastAction.value("exCharEdit").toObject(), (QJsonObject{{"target", 3}, {"lv", 60}}));
        eng.lastAction = {};
        s.applyCheatCode(" RANCE ");
        QVERIFY(waitFor([&] { return !eng.lastAction.isEmpty(); }));
        QCOMPARE(eng.lastAction.value("cheatCode").toString(), QString("RANCE"));

        eng.failActions = true;
        s.applyResources({{"gold", QString("1")}});
        QVERIFY(waitFor([&] { return !s.feedbackOk(); }));

        s.setUiScale(125, 150);
        QVERIFY(waitFor([&] { return eng.requests.last().value("op").toString() == "scale"; }));
        QCOMPARE(eng.requests.last().value("font").toInt(), 125);
        QCOMPARE(eng.requests.last().value("scrollbar").toInt(), 150);
        QCOMPARE(s.fontScale(), 125);
        QCOMPARE(s.scrollbarScale(), 150);
        const Runtime::Prefs savedScale = Runtime::loadPrefs(TestUtil::root(), "local:xsystem4:Rance10");
        QCOMPARE(savedScale.fontScale, 125);
        QCOMPARE(savedScale.scrollbarScale, 150);
        // A new session initializes fontScale / scrollbarScale from persisted prefs.
        RuntimeSession s2("Rance X", 2, "/games/r10", "local:xsystem4:Rance10", TestUtil::root(), QString(), QString());
        QCOMPARE(s2.fontScale(), 125);
        QCOMPARE(s2.scrollbarScale(), 150);
        s.restartGame();
        QVERIFY(waitFor([&] { return eng.requests.last().value("op").toString() == "restart"; }));
        QSignalSpy closeSpy(&s, &RuntimeSession::closeRequested);
        s.closeGame();
        QCOMPARE(closeSpy.count(), 1);
        s.setHidden(true);
        QVERIFY(waitFor([&] { return eng.hidden && s.hidden(); }));
        s.setHidden(false);
        QVERIFY(waitFor([&] { return !eng.hidden && !s.hidden(); }));
        for (const QJsonObject &q : eng.requests) QVERIFY(q.value("expires").toDouble() > 0);
        QDir(dir).removeRecursively();
    }

    void system35LocksArePersisted()
    {
        const QString dir = Runtime::createIpcDir();
        FakeEngine eng(dir, 1);
        eng.game = "kichikuou";
        const QString id = "local:xsystem35:Kichikuou";
        RuntimeSession s("鬼畜王ランス", 1, "/games/k", id, TestUtil::root(), dir, QString());
        s.refresh();
        QVERIFY(waitFor([&] { return s.connected(); }));
        s.setLocks(9);
        QVERIFY(waitFor([&] { return Runtime::loadPrefs(TestUtil::root(), id).system35Locks == 9; }));
        QCOMPARE(eng.requests.last().value("op").toString(), QString("setLocks"));
        // System 3.5 supports live speed & Ctrl-skip IPC.
        s.setSpeed(220);
        QVERIFY(waitFor([&] { return eng.speed == 220; }));
        QCOMPARE(Runtime::loadPrefs(TestUtil::root(), id).speed, 220);
        s.setCtrlSkip(true);
        QVERIFY(waitFor([&] { return eng.skip && s.ctrlSkip(); }));
        const QVariantList acts = s.definition().value("actions").toList();
        int idx = -1;
        for (int i = 0; i < acts.size(); ++i) if (!acts[i].toMap().value("system35").toString().isEmpty()) { idx = i; break; }
        if (idx >= 0) {
            s.applyQuickAction(idx);
            QVERIFY(waitFor([&] { return eng.requests.last().value("op").toString() == "action35"; }));
        }

        // System 3.5 supports live font scale IPC (scrollbar stays 100) and persists prefs without touching System 4 modifier_config.json.
        const QString modCfg = TestUtil::root() + "/xsystem4/modifier_config.json";
        QVERIFY(TestUtil::put(modCfg, R"({"lock_mask":9})"));
        s.setUiScale(135, 220);
        QVERIFY(waitFor([&] { return eng.requests.last().value("op").toString() == "scale"; }));
        QCOMPARE(eng.requests.last().value("font").toInt(), 135);
        QCOMPARE(eng.requests.last().value("scrollbar").toInt(), 100);
        QCOMPARE(s.fontScale(), 135);
        QCOMPARE(s.scrollbarScale(), 100);
        const Runtime::Prefs saved35 = Runtime::loadPrefs(TestUtil::root(), id);
        QCOMPARE(saved35.fontScale, 135);
        QCOMPARE(saved35.scrollbarScale, 100);
        QCOMPARE(QJsonDocument::fromJson(TestUtil::slurp(modCfg)).object(), (QJsonObject{{"lock_mask", 9}}));

        // Out-of-range clamping and reload in a fresh System 3.5 session.
        s.setUiScale(999, 250);
        QVERIFY(waitFor([&] { return eng.requests.last().value("op").toString() == "scale" && eng.requests.last().value("font").toInt() == 160; }));
        QCOMPARE(eng.requests.last().value("scrollbar").toInt(), 100);
        RuntimeSession sReload("鬼畜王ランス", 1, "/games/k", id, TestUtil::root(), QString(), QString());
        QCOMPARE(sReload.fontScale(), 160);
        QCOMPARE(sReload.scrollbarScale(), 100);

        // GameTools::setUiScale persists System 3.5 font scale without syncing System 4 modifier_config.json, and rejects System 3.
        GameTools tools;
        QVERIFY(tools.setUiScale(id, 120, 200, 1));
        QCOMPARE(tools.uiScale(id).value("fontScale").toInt(), 120);
        QCOMPARE(tools.uiScale(id).value("scrollbarScale").toInt(), 100);
        QCOMPARE(QJsonDocument::fromJson(TestUtil::slurp(modCfg)).object(), (QJsonObject{{"lock_mask", 9}}));
        QVERIFY(!tools.setUiScale("local:system3:Rance1", 125, 100, 0));
        QVERIFY(tools.setUiScale("local:xsystem4:Rance10", 115, 175, 2));
        const QJsonObject modDoc = QJsonDocument::fromJson(TestUtil::slurp(modCfg)).object();
        QCOMPARE(modDoc.value("game_font_scale_pct").toObject().value("local:xsystem4:Rance10").toInt(), 115);
        QCOMPARE(modDoc.value("game_scrollbar_scale_pct").toObject().value("local:xsystem4:Rance10").toInt(), 175);

        QDir(dir).removeRecursively();
    }

    void system3LocksArePersisted()
    {
        const QString dir = Runtime::createIpcDir();
        FakeEngine eng(dir, 0);
        eng.game = "rance1";
        const QString id = "local:system3:Rance1";
        RuntimeSession s("Rance", 0, "/games/r1", id, TestUtil::root(), dir, QString());
        s.refresh();
        QVERIFY(waitFor([&] { return s.connected(); }));
        s.setLocks(7);
        QVERIFY(waitFor([&] { return Runtime::loadPrefs(TestUtil::root(), id).system3Locks == 7; }));
        QCOMPARE(eng.requests.last().value("op").toString(), QString("setLocks"));
        QDir(dir).removeRecursively();
    }

    void disconnectsWhenEngineStops()
    {
        const QString dir = Runtime::createIpcDir();
        auto *eng = new FakeEngine(dir, 0);
        RuntimeSession s("Rance", 0, "/g", "local:system3:R", TestUtil::root(), dir, QString());
        s.refresh();
        QVERIFY(waitFor([&] { return s.connected(); }));
        QVERIFY(waitFor([&] { return s.client()->pending() == 0; }));
        delete eng;
        s.client()->send("state", {}, nullptr, 50);
        for (int i = 0; i < 3; ++i) s.refresh();
        QVERIFY(waitFor([&] { return !s.connected(); }, 8000));
        QDir(dir).removeRecursively();
    }

    void noChannelFailsFast()
    {
        RuntimeClient c(QString{});
        QString error;
        c.send("state", {}, [&](const QJsonObject &, const QString &e) { error = e; });
        QCOMPARE(error, QString("No runtime channel"));
    }

    void perfTelemetry()
    {
        QTemporaryDir d;
        const QString f = d.path() + "/perf.json";
        TestUtil::put(f, "{\"engine\":\"xsystem4\",\"pid\":42,\"renderer\":\"Mesa Intel(R) UHD 620\",\"fps\":59.94,\"avg_frame_ms\":16.68,"
                         "\"one_percent_low_fps\":51.2,\"p95_frame_ms\":17.9,\"max_frame_ms\":33.1,\"total_frames\":3600,\"updated_at_ms\":1,\"recent_frame_times_ms\":[16.6,16.7,17.0]}");
        RuntimeSession s("x", 2, "/g", "i", TestUtil::root(), QString(), f);
        QSignalSpy spy(&s, &RuntimeSession::perfChanged);
        s.readPerf();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(s.perf().value("fps").toDouble(), 59.94);
        QCOMPARE(s.perf().value("lowFps").toDouble(), 51.2);
        QCOMPARE(s.perf().value("renderer").toString(), QString("Mesa Intel(R) UHD 620"));
        QCOMPARE(s.perf().value("recent").toList().size(), 3);
        QCOMPARE(s.perf().value("totalFrames").toInt(), 3600);
    }

    void audioMixerSystem4AndSystem35()
    {
        // System 4: full mixer with Voice channel
        const QString dir4 = Runtime::createIpcDir();
        FakeEngine eng4(dir4, 2);
        RuntimeSession s4("Rance X", 2, "/games/r10", "local:xsystem4:Rance10", TestUtil::root(), dir4, QString());
        s4.refresh();
        QVERIFY(waitFor([&] { return s4.connected() && s4.audioMixer().value("supported").toBool(); }));
        QCOMPARE(s4.audioMixer().value("initialized").toBool(), true);
        QCOMPARE(s4.audioMixer().value("hasVoice").toBool(), true);
        QCOMPARE(s4.audioMixer().value("master").toInt(), 100);
        QCOMPARE(s4.audioMixer().value("bgm").toInt(), 100);
        QCOMPARE(s4.audioMixer().value("se").toInt(), 100);
        QCOMPARE(s4.audioMixer().value("voice").toInt(), 100);
        QCOMPARE(s4.audioMixer().value("muteMask").toInt(), 0);

        s4.setAudioMixer(130, 80, 150, 200, 2 | 8);
        QVERIFY(waitFor([&] { return eng4.mixerMaster == 130 && s4.audioMixer().value("muteMask").toInt() == 10; }));
        QCOMPARE(eng4.mixerBgm, 80);
        QCOMPARE(eng4.mixerSe, 150);
        QCOMPARE(eng4.mixerVoice, 200);
        QCOMPARE(eng4.mixerMuteMask, 10);
        QCOMPARE(s4.audioMixer().value("master").toInt(), 130);
        QCOMPARE(s4.audioMixer().value("bgm").toInt(), 80);
        QCOMPARE(s4.audioMixer().value("se").toInt(), 150);
        QCOMPARE(s4.audioMixer().value("voice").toInt(), 200);
        const Runtime::Prefs savedS4Mixer = Runtime::loadPrefs(TestUtil::root(), "local:xsystem4:Rance10");
        QCOMPARE(savedS4Mixer.mixerMaster, 130);
        QCOMPARE(savedS4Mixer.mixerBgm, 80);
        QCOMPARE(savedS4Mixer.mixerSe, 150);
        QCOMPARE(savedS4Mixer.mixerVoice, 200);
        QCOMPARE(savedS4Mixer.mixerMuteMask, 10);

        // Out-of-range values are clamped to [0..150] / [0..200] and muteMask masked to 0x0f
        s4.setAudioMixer(999, -50, 300, -1, 0xff);
        QVERIFY(waitFor([&] { return s4.audioMixer().value("master").toInt() == 150 && s4.audioMixer().value("muteMask").toInt() == 15; }));
        QCOMPARE(s4.audioMixer().value("bgm").toInt(), 0);
        QCOMPARE(s4.audioMixer().value("se").toInt(), 200);
        QCOMPARE(s4.audioMixer().value("voice").toInt(), 0);

        s4.resetAudioMixer();
        QVERIFY(waitFor([&] { return s4.audioMixer().value("master").toInt() == 100 && s4.audioMixer().value("muteMask").toInt() == 0; }));
        QCOMPARE(eng4.mixerMaster, 100);
        QCOMPARE(eng4.mixerBgm, 100);
        QCOMPARE(eng4.mixerSe, 100);
        QCOMPARE(eng4.mixerVoice, 100);
        QCOMPARE(eng4.mixerMuteMask, 0);
        const QJsonObject resetS4Prefs = QJsonDocument::fromJson(TestUtil::slurp(Runtime::prefsPath(TestUtil::root(), "local:xsystem4:Rance10"))).object();
        QVERIFY(!resetS4Prefs.contains("audioMixer"));

        eng4.mixerBgm = 45;
        s4.refreshAudioMixer();
        QVERIFY(waitFor([&] { return s4.audioMixer().value("bgm").toInt() == 45; }));

        eng4.mixerSe = 65;
        s4.setActive(true);
        QVERIFY(waitFor([&] { return s4.audioMixer().value("se").toInt() == 65; }));
        s4.setActive(false);
        QDir(dir4).removeRecursively();

        // System 3.5: mixer supported without Voice channel, quick save unsupported
        const QString dir35 = Runtime::createIpcDir();
        FakeEngine eng35(dir35, 1);
        eng35.game = "kichikuou";
        eng35.mixerHasVoice = false;
        RuntimeSession s35("鬼畜王ランス", 1, "/games/k", "local:xsystem35:Kichikuou", TestUtil::root(), dir35, QString());
        s35.refresh();
        QVERIFY(waitFor([&] { return s35.connected() && s35.audioMixer().value("supported").toBool() && s35.client()->pending() == 0; }));
        QCOMPARE(s35.audioMixer().value("hasVoice").toBool(), false);
        QCOMPARE(s35.quickSave().value("supported").toBool(), false);
        s35.setAudioMixer(90, 70, 110, 100, 4);
        QVERIFY(waitFor([&] { return eng35.mixerMaster == 90 && s35.audioMixer().value("muteMask").toInt() == 4; }));
        const Runtime::Prefs saved35Mixer = Runtime::loadPrefs(TestUtil::root(), "local:xsystem35:Kichikuou");
        QCOMPARE(saved35Mixer.mixerMaster, 90);
        QCOMPARE(saved35Mixer.mixerBgm, 70);
        QCOMPARE(saved35Mixer.mixerSe, 110);
        QCOMPARE(saved35Mixer.mixerMuteMask, 4);
        s35.resetAudioMixer();
        QVERIFY(waitFor([&] { return s35.audioMixer().value("master").toInt() == 100 && s35.audioMixer().value("muteMask").toInt() == 0; }));
        QCOMPARE(Runtime::loadPrefs(TestUtil::root(), "local:xsystem35:Kichikuou").mixerMaster, 100);
        QDir(dir35).removeRecursively();

        // System 3: neither audio mixer nor quick save supported
        const QString dir3 = Runtime::createIpcDir();
        FakeEngine eng3(dir3, 0);
        RuntimeSession s3("Rance", 0, "/games/r", "local:system3:R", TestUtil::root(), dir3, QString());
        s3.refresh();
        QVERIFY(waitFor([&] { return s3.connected() && s3.client()->pending() == 0; }));
        QCOMPARE(s3.audioMixer().value("supported").toBool(), false);
        QCOMPARE(s3.quickSave().value("supported").toBool(), false);
        QDir(dir3).removeRecursively();
    }

    void quickSaveRoundTripAndErrors()
    {
        const QString dir = Runtime::createIpcDir();
        FakeEngine eng(dir, 2);
        eng.quickSaves[2] = FakeEngine::QuickSaveSlot{true, false, 1700000003000LL, 4096, QString()};
        RuntimeSession s("Rance X", 2, "/games/r10", "local:xsystem4:Rance10", TestUtil::root(), dir, QString());
        s.refresh();
        QVERIFY(waitFor([&] { return s.connected() && s.quickSave().value("supported").toBool() && s.quickSave().value("slots").toList().size() == 10; }));
        QCOMPARE(s.quickSave().value("maxSlots").toInt(), 10);
        QCOMPARE(s.quickSave().value("ainSig").toString(), QString("0123456789abcdef"));

        auto slotAt = [&](int idx) { return s.quickSave().value("slots").toList().at(idx).toMap(); };
        QCOMPARE(slotAt(0).value("slot").toInt(), 1);
        QCOMPARE(slotAt(0).value("exists").toBool(), false);
        QCOMPARE(slotAt(2).value("slot").toInt(), 3);
        QCOMPARE(slotAt(2).value("exists").toBool(), true);
        QCOMPARE(slotAt(2).value("compatible").toBool(), false);
        QCOMPARE(slotAt(2).value("timestampMs").toLongLong(), 1700000003000LL);
        QCOMPARE(slotAt(2).value("sizeBytes").toLongLong(), 4096LL);
        QCOMPARE(slotAt(9).value("slot").toInt(), 10);
        QCOMPARE(slotAt(9).value("exists").toBool(), false);

        // Save slot 1 and verify list refreshes + long expires window (>= 10s for 12000ms timeout)
        s.quickSaveSlot(1);
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && slotAt(0).value("exists").toBool(); }));
        QVERIFY(s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());
        QCOMPARE(slotAt(0).value("compatible").toBool(), true);
        QCOMPARE(slotAt(0).value("timestampMs").toLongLong(), 1700000001000LL);
        QCOMPARE(slotAt(0).value("sizeBytes").toLongLong(), 12445LL);
        QCOMPARE(slotAt(0).value("thumbnailPath").toString(), QString("/tmp/slot_1.png"));

        double saveMargin = 0.0;
        for (int i = 0; i < eng.requests.size(); ++i)
            if (eng.requests[i].value("op").toString() == "quicksaveSave") saveMargin = eng.expiresMargins[i];
        QVERIFY(saveMargin >= 10.0);

        // Load slot 1 and verify long expires window + positive feedback
        s.quickLoadSlot(1);
        QVERIFY(waitFor([&] { return eng.quickSaveLoadCount == 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());

        double loadMargin = 0.0;
        for (int i = 0; i < eng.requests.size(); ++i)
            if (eng.requests[i].value("op").toString() == "quicksaveLoad") loadMargin = eng.expiresMargins[i];
        QVERIFY(loadMargin >= 10.0);

        // Load empty slot 2 -> error feedback
        QSignalSpy fbSpy(&s, &RuntimeSession::feedbackChanged);
        s.quickLoadSlot(2);
        QVERIFY(waitFor([&] { return fbSpy.count() >= 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(!s.feedbackOk());
        const QString emptyErr = s.feedback();
        QVERIFY(!emptyErr.isEmpty());
        QCOMPARE(eng.quickSaveLoadCount, 1);

        // Load incompatible slot 3 -> distinct error feedback
        fbSpy.clear();
        s.quickLoadSlot(3);
        QVERIFY(waitFor([&] { return fbSpy.count() >= 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(!s.feedbackOk());
        const QString mismatchErr = s.feedback();
        QVERIFY(!mismatchErr.isEmpty());
        QVERIFY(mismatchErr != emptyErr);
        QCOMPARE(eng.quickSaveLoadCount, 1);

        // Engine-reported save error (movie_playing) -> distinct error feedback
        fbSpy.clear();
        eng.quickSaveError = QStringLiteral("movie_playing");
        s.quickSaveSlot(2);
        QVERIFY(waitFor([&] { return fbSpy.count() >= 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(!s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());
        QVERIFY(s.feedback() != mismatchErr);
        QCOMPARE(eng.quickSaves[1].exists, false);
        eng.quickSaveError.clear();

        // Delete slot 1 and slot 3 -> list refreshes and positive feedback
        s.deleteQuickSaveSlot(1);
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && !slotAt(0).value("exists").toBool(); }));
        QVERIFY(s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());

        s.deleteQuickSaveSlot(3);
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && !slotAt(2).value("exists").toBool(); }));
        QVERIFY(s.feedbackOk());

        // Explicit refreshQuickSaves() picks up external slot changes
        eng.quickSaves[3] = FakeEngine::QuickSaveSlot{true, true, 1700000004000LL, 8192, QString()};
        s.refreshQuickSaves();
        QVERIFY(waitFor([&] { return slotAt(3).value("exists").toBool(); }));
        QCOMPARE(slotAt(3).value("sizeBytes").toLongLong(), 8192LL);

        // Save, load, and delete slot 10 (upper bound of 10-slot quick save)
        s.quickSaveSlot(10);
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && slotAt(9).value("exists").toBool(); }));
        QVERIFY(s.feedbackOk());
        QCOMPARE(slotAt(9).value("compatible").toBool(), true);
        QCOMPARE(slotAt(9).value("timestampMs").toLongLong(), 1700000010000LL);
        QCOMPARE(slotAt(9).value("sizeBytes").toLongLong(), 13345LL);
        QCOMPARE(slotAt(9).value("thumbnailPath").toString(), QString("/tmp/slot_10.png"));

        s.quickLoadSlot(10);
        QVERIFY(waitFor([&] { return eng.quickSaveLoadCount == 2 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(s.feedbackOk());

        s.deleteQuickSaveSlot(10);
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && !slotAt(9).value("exists").toBool(); }));
        QVERIFY(s.feedbackOk());

        // Out-of-range slot 11 is rejected for save, load, and delete
        fbSpy.clear();
        s.quickSaveSlot(11);
        QVERIFY(waitFor([&] { return fbSpy.count() >= 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(!s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());

        fbSpy.clear();
        s.quickLoadSlot(11);
        QVERIFY(waitFor([&] { return fbSpy.count() >= 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(!s.feedbackOk());
        QCOMPARE(eng.quickSaveLoadCount, 2);

        fbSpy.clear();
        s.deleteQuickSaveSlot(11);
        QVERIFY(waitFor([&] { return fbSpy.count() >= 1 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(!s.feedbackOk());

        QDir(dir).removeRecursively();
    }

    void cleanScreenshotAllEnginesAndErrors()
    {
        const QDateTime ts(QDate(2026, 12, 15), QTime(18, 30, 45, 123));
        QCOMPARE(Runtime::screenshotExtension(2), QStringLiteral(".png"));
        QCOMPARE(Runtime::screenshotExtension(1), QStringLiteral(".png"));
        QCOMPARE(Runtime::screenshotExtension(0), QStringLiteral(".png"));
        QCOMPARE(Runtime::sanitizeScreenshotTitle(QStringLiteral("Rance 10: Kessen / Act?")),
                 QStringLiteral("Rance_10_Kessen_Act"));
        QCOMPARE(Runtime::sanitizeScreenshotTitle(QStringLiteral("鬼畜王ランス")),
                 QStringLiteral("鬼畜王ランス"));
        QCOMPARE(Runtime::sanitizeScreenshotTitle(QStringLiteral("   ")),
                 QStringLiteral("Game"));

        QTemporaryDir picsDir;
        const QString dataRoot = TestUtil::root() + QStringLiteral("/shot-test-root");
        const QString blockedPics = TestUtil::root() + QStringLiteral("/blocked-pics-file");
        QVERIFY(TestUtil::put(blockedPics, "not-a-dir"));

        const QString p4 = Runtime::screenshotOutputPath(QStringLiteral("Rance X"), 2, dataRoot, picsDir.path(), ts);
        QCOMPARE(QFileInfo(p4).absolutePath(), picsDir.path() + QStringLiteral("/AliceHub"));
        QCOMPARE(QFileInfo(p4).fileName(), QStringLiteral("AliceHub_Rance_X_20261215_183045_123.png"));

        const QString p35 = Runtime::screenshotOutputPath(QStringLiteral("鬼畜王ランス"), 1, dataRoot, QStringLiteral(""), ts);
        QCOMPARE(QFileInfo(p35).absolutePath(), dataRoot + QStringLiteral("/screenshots"));
        QCOMPARE(QFileInfo(p35).fileName(), QStringLiteral("AliceHub_鬼畜王ランス_20261215_183045_123.png"));

        const QString p3 = Runtime::screenshotOutputPath(QStringLiteral("Rance 1"), 0, dataRoot, blockedPics, ts);
        QCOMPARE(QFileInfo(p3).absolutePath(), dataRoot + QStringLiteral("/screenshots"));
        QCOMPARE(QFileInfo(p3).fileName(), QStringLiteral("AliceHub_Rance_1_20261215_183045_123.png"));

        // Verify op="screenshot" across all 3 engines (unified .png across System 4, System 3.5, System 3)
        struct Case { int engine; QString title; QString ext; };
        const QList<Case> cases = {
            {2, QStringLiteral("Rance X"), QStringLiteral(".png")},
            {1, QStringLiteral("鬼畜王ランス"), QStringLiteral(".png")},
            {0, QStringLiteral("Rance 1"), QStringLiteral(".png")},
        };
        for (const Case &c : cases) {
            const QString dir = Runtime::createIpcDir();
            FakeEngine eng(dir, c.engine);
            RuntimeSession s(c.title, c.engine, QStringLiteral("/games/g"), QStringLiteral("inst"), dataRoot, dir, QString());
            QSignalSpy busySpy(&s, &RuntimeSession::screenshotBusyChanged);
            QSignalSpy statusSpy(&s, &RuntimeSession::screenshotStatusChanged);
            QSignalSpy pathSpy(&s, &RuntimeSession::screenshotChanged);
            QSignalSpy doneSpy(&s, &RuntimeSession::screenshotCompleted);
            QVERIFY(s.lastScreenshotPath().isEmpty());

            s.takeScreenshotWithPicturesDir(picsDir.path());
            // Second tap while busy must be ignored (debounced)
            QVERIFY(s.screenshotBusy());
            s.takeScreenshotWithPicturesDir(picsDir.path());

            QVERIFY(waitFor([&] { return doneSpy.count() == 1 && !s.screenshotBusy(); }));
            QCOMPARE(eng.screenshotCount, 1);
            QVERIFY(eng.lastScreenshotParentExisted);
            QVERIFY(eng.lastScreenshotPath.startsWith(picsDir.path() + QStringLiteral("/AliceHub/AliceHub_")));
            QVERIFY(eng.lastScreenshotPath.endsWith(c.ext));
            QCOMPARE(s.lastScreenshotPath(), eng.lastScreenshotPath);
            QCOMPARE(pathSpy.count(), 1);
            QCOMPARE(doneSpy.at(0).at(0).toBool(), true);
            const QString msg = doneSpy.at(0).at(1).toString();
            QVERIFY(msg.contains(QFileInfo(eng.lastScreenshotPath).fileName()));
            QCOMPARE(s.screenshotStatus(), msg);
            QVERIFY(s.feedbackOk());
            QVERIFY(busySpy.count() >= 2);
            QVERIFY(statusSpy.count() >= 2);

            // screenshotsDirectory() prefers the directory of an existing lastScreenshotPath,
            // and falls back cleanly when the file is missing/deleted.
            QVERIFY(TestUtil::put(s.lastScreenshotPath(), QByteArray("\x89PNG", 4)));
            QCOMPARE(s.screenshotsDirectory(), picsDir.path() + QStringLiteral("/AliceHub"));
            QVERIFY(QFile::remove(s.lastScreenshotPath()));
            QCOMPARE(s.screenshotsDirectoryWithPicturesDir(QStringLiteral("")), dataRoot + QStringLiteral("/screenshots"));
            QVERIFY(QDir(dataRoot + QStringLiteral("/screenshots")).exists());
            QVERIFY(!s.screenshotsDirectory().isEmpty());
            QVERIFY(QDir(s.screenshotsDirectory()).exists());

            double margin = 0.0;
            for (int i = 0; i < eng.requests.size(); ++i)
                if (eng.requests[i].value("op").toString() == "screenshot") margin = eng.expiresMargins[i];
            QVERIFY(margin >= 8.0);
            QDir(dir).removeRecursively();
        }

        // Verify inner JSON error and top-level IPC error propagation
        {
            const QString dir = Runtime::createIpcDir();
            FakeEngine eng(dir, 2);
            RuntimeSession s(QStringLiteral("Rance X"), 2, QStringLiteral("/games/r10"), QStringLiteral("inst"), dataRoot, dir, QString());
            QSignalSpy doneSpy(&s, &RuntimeSession::screenshotCompleted);

            eng.screenshotError = QStringLiteral("capture_failed");
            s.takeScreenshotWithPicturesDir(QStringLiteral(""));
            QVERIFY(waitFor([&] { return doneSpy.count() == 1 && !s.screenshotBusy(); }));
            QCOMPARE(doneSpy.at(0).at(0).toBool(), false);
            QVERIFY(!doneSpy.at(0).at(1).toString().isEmpty());
            QVERIFY(!s.feedbackOk());

            doneSpy.clear();
            eng.screenshotError.clear();
            eng.screenshotTopLevelError = QStringLiteral("Missing path");
            s.takeScreenshotWithPicturesDir(QStringLiteral(""));
            QVERIFY(waitFor([&] { return doneSpy.count() == 1 && !s.screenshotBusy(); }));
            QCOMPARE(doneSpy.at(0).at(0).toBool(), false);
            QVERIFY(!doneSpy.at(0).at(1).toString().isEmpty());
            QVERIFY(!s.feedbackOk());

            QDir(dir).removeRecursively();
        }
    }

    void system4LiveUpscalerHotReload()
    {
        QTemporaryDir gameTmp;
        const QString gameDir = gameTmp.path() + QStringLiteral("/RanceX");
        QVERIFY(TestUtil::makeSystem4(gameDir));

        const QString dir = Runtime::createIpcDir();
        FakeEngine eng(dir, 2);
        RuntimeSession s(QStringLiteral("Rance X"), 2, gameDir, QStringLiteral("local:xsystem4:RanceX"), TestUtil::root(), dir, QString());
        QVERIFY(s.supportsLiveUpscaler());
        QSignalSpy upSpy(&s, &RuntimeSession::upscalerChanged);

        // Full config with tuning parameters: persists to gameDir AND sends op="setUpscaler"
        s.setUpscaler(QVariantMap{
            {"mode", QStringLiteral("anime4k")},
            {"strength", 130},
            {"deblur", 45},
            {"edgeThreshold", 20},
            {"softness", 10},
            {"antiRing", true},
            {"vibrance", 15},
            {"gamma", 105},
            {"minScale", 140},
        });
        QVERIFY(waitFor([&] { return eng.upscalerSetCount == 1; }));
        QCOMPARE(upSpy.count(), 1);
        QCOMPARE(s.upscalerMode(), 1);
        QCOMPARE(eng.lastUpscalerRequest.value("op").toString(), QStringLiteral("setUpscaler"));
        QCOMPARE(eng.lastUpscalerRequest.value("mode").toString(), QStringLiteral("anime4k"));
        QCOMPARE(eng.lastUpscalerRequest.value("strength").toInt(), 130);
        QCOMPARE(eng.lastUpscalerRequest.value("deblur").toInt(), 45);
        QCOMPARE(eng.lastUpscalerRequest.value("edgeThreshold").toInt(), 20);
        QCOMPARE(eng.lastUpscalerRequest.value("softness").toInt(), 10);
        QCOMPARE(eng.lastUpscalerRequest.value("antiRing").toInt(), 1);
        QCOMPARE(eng.lastUpscalerRequest.value("vibrance").toInt(), 15);
        QCOMPARE(eng.lastUpscalerRequest.value("gamma").toInt(), 105);
        QCOMPARE(eng.lastUpscalerRequest.value("minScale").toInt(), 140);
        const QVariantMap persisted = Core::upscalerConfig(gameDir);
        QCOMPARE(persisted.value("mode").toInt(), 1);
        QCOMPARE(persisted.value("strength").toInt(), 130);
        QCOMPARE(persisted.value("deblur").toInt(), 45);
        QVERIFY(s.feedbackOk());

        // Switch via setUpscalerMode("fsr") and back to "default"
        s.setUpscalerMode(QStringLiteral("fsr"));
        QVERIFY(waitFor([&] { return eng.upscalerSetCount == 2; }));
        QCOMPARE(s.upscalerMode(), 2);
        QCOMPARE(eng.lastUpscalerRequest.value("mode").toString(), QStringLiteral("fsr"));
        QCOMPARE(Core::upscalerConfig(gameDir).value("mode").toInt(), 2);

        s.setUpscalerMode(QStringLiteral("default"));
        QVERIFY(waitFor([&] { return eng.upscalerSetCount == 3; }));
        QCOMPARE(s.upscalerMode(), 0);
        QCOMPARE(eng.lastUpscalerRequest.value("mode").toString(), QStringLiteral("default"));
        QVERIFY(!eng.lastUpscalerRequest.contains("strength"));
        QCOMPARE(Core::upscalerConfig(gameDir).value("mode").toInt(), 0);

        // System 3.5 session hot-reloads + persists live setUpscaler
        const QString gameDir35 = gameTmp.path() + QStringLiteral("/Kichikuou");
        QVERIFY(TestUtil::makeSystem35(gameDir35));
        const QString dir35 = Runtime::createIpcDir();
        FakeEngine eng35(dir35, 1);
        RuntimeSession s35(QStringLiteral("Kichikuou"), 1, gameDir35, QStringLiteral("local:xsystem35:Kichikuou"), TestUtil::root(), dir35, QString());
        QVERIFY(s35.supportsLiveUpscaler());
        QSignalSpy upSpy35(&s35, &RuntimeSession::upscalerChanged);

        s35.setUpscaler(QVariantMap{
            {"mode", QStringLiteral("anime4k")},
            {"strength", 125},
            {"deblur", 35},
            {"edgeThreshold", 25},
            {"softness", 15},
            {"antiRing", true},
            {"vibrance", 10},
            {"gamma", 105},
            {"minScale", 130},
        });
        QVERIFY(waitFor([&] { return eng35.upscalerSetCount == 1; }));
        QCOMPARE(upSpy35.count(), 1);
        QCOMPARE(s35.upscalerMode(), 1);
        QCOMPARE(eng35.lastUpscalerRequest.value("op").toString(), QStringLiteral("setUpscaler"));
        QCOMPARE(eng35.lastUpscalerRequest.value("mode").toString(), QStringLiteral("anime4k"));
        QCOMPARE(eng35.lastUpscalerRequest.value("strength").toInt(), 125);
        QCOMPARE(eng35.lastUpscalerRequest.value("deblur").toInt(), 35);
        QCOMPARE(eng35.lastUpscalerRequest.value("edgeThreshold").toInt(), 25);
        QCOMPARE(eng35.lastUpscalerRequest.value("softness").toInt(), 15);
        QCOMPARE(eng35.lastUpscalerRequest.value("antiRing").toInt(), 1);
        QCOMPARE(eng35.lastUpscalerRequest.value("vibrance").toInt(), 10);
        QCOMPARE(eng35.lastUpscalerRequest.value("gamma").toInt(), 105);
        QCOMPARE(eng35.lastUpscalerRequest.value("minScale").toInt(), 130);
        const QVariantMap persisted35 = Core::upscalerConfig(gameDir35);
        QCOMPARE(persisted35.value("mode").toInt(), 1);
        QCOMPARE(persisted35.value("strength").toInt(), 125);
        QCOMPARE(persisted35.value("deblur").toInt(), 35);
        QVERIFY(s35.feedbackOk());

        s35.setUpscalerMode(QStringLiteral("default"));
        QVERIFY(waitFor([&] { return eng35.upscalerSetCount == 2; }));
        QCOMPARE(s35.upscalerMode(), 0);
        QCOMPARE(eng35.lastUpscalerRequest.value("mode").toString(), QStringLiteral("default"));
        QVERIFY(!eng35.lastUpscalerRequest.contains("strength"));
        QCOMPARE(Core::upscalerConfig(gameDir35).value("mode").toInt(), 0);

        // System 3 (engine=0) session still ignores live setUpscaler
        const QString gameDir3 = gameTmp.path() + QStringLiteral("/AliceYakata3");
        QVERIFY(TestUtil::makeSystem3(gameDir3));
        const QString dir3 = Runtime::createIpcDir();
        FakeEngine eng3(dir3, 0);
        RuntimeSession s3(QStringLiteral("Alice no Yakata 3"), 0, gameDir3, QStringLiteral("local:system3:AliceYakata3"), TestUtil::root(), dir3, QString());
        QVERIFY(!s3.supportsLiveUpscaler());
        s3.setUpscalerMode(QStringLiteral("anime4k"));
        s3.setUpscaler(QVariantMap{{"mode", QStringLiteral("fsr")}, {"strength", 110}});
        QTest::qWait(80);
        QCOMPARE(eng3.upscalerSetCount, 0);
        QCOMPARE(Core::upscalerConfig(gameDir3).value("mode").toInt(), 0);

        QDir(dir).removeRecursively();
        QDir(dir35).removeRecursively();
        QDir(dir3).removeRecursively();
    }

    void quickSaveDefaultSlotShortcuts()
    {
        const QString dir = Runtime::createIpcDir();
        FakeEngine eng(dir, 2);
        RuntimeSession s(QStringLiteral("Rance X"), 2, QStringLiteral("/games/r10"),
                         QStringLiteral("local:xsystem4:Rance10"), TestUtil::root(), dir, QString());
        s.refresh();
        QVERIFY(waitFor([&] { return s.connected() && s.quickSaveSupported() && s.quickSave().value("slots").toList().size() == 10; }));

        auto slotAt = [&](int idx) { return s.quickSave().value("slots").toList().at(idx).toMap(); };

        // F7 on genuinely empty Slot 1: queries engine authoritatively and reports localized empty-slot error
        s.quickLoadDefaultSlot();
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && s.client()->pending() == 0 && !s.feedback().isEmpty(); }));
        QVERIFY(!s.feedbackOk());
        const QString emptyMsg = s.feedback();
        QVERIFY(!emptyMsg.isEmpty());
        QCOMPARE(eng.quickSaveLoadCount, 0);

        // Regression: Slot 1 saved directly in-engine (F5 in game window / gamepad) while launcher
        // cache still reports empty must still load via F7 and refresh cached metadata.
        QCOMPARE(slotAt(0).value("exists").toBool(), false);
        eng.quickSaves[0] = FakeEngine::QuickSaveSlot{true, true, 1700000000500LL, 9999, QStringLiteral("/tmp/slot_1_ext.png")};
        s.quickLoadDefaultSlot();
        QVERIFY(waitFor([&] { return eng.quickSaveLoadCount == 1 && !s.quickSaveBusy() && s.client()->pending() == 0 && slotAt(0).value("exists").toBool(); }));
        QVERIFY(s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());

        // F5 saves Slot 1 (index 0) and refreshes slots
        s.quickSaveDefaultSlot();
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && s.client()->pending() == 0 && slotAt(0).value("timestampMs").toLongLong() == 1700000001000LL; }));
        QVERIFY(s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());
        QCOMPARE(slotAt(0).value("slot").toInt(), 1);
        QCOMPARE(slotAt(0).value("compatible").toBool(), true);

        // F7 loads occupied compatible Slot 1
        s.quickLoadDefaultSlot();
        QVERIFY(waitFor([&] { return eng.quickSaveLoadCount == 2 && !s.quickSaveBusy() && s.client()->pending() == 0; }));
        QVERIFY(s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());

        // Incompatible Slot 1 (even without a prior cache refresh) returns engine mismatch error and syncs cache
        eng.quickSaves[0].compatible = false;
        s.quickLoadDefaultSlot();
        QVERIFY(waitFor([&] { return !s.quickSaveBusy() && s.client()->pending() == 0 && !slotAt(0).value("compatible").toBool(); }));
        QVERIFY(!s.feedbackOk());
        QVERIFY(!s.feedback().isEmpty());
        QVERIFY(s.feedback() != emptyMsg);
        QCOMPARE(eng.quickSaveLoadCount, 2);

        // Non-System 4 engine (quickSaveSupported == false) rejects default quick save/load cleanly
        const QString dir35 = Runtime::createIpcDir();
        FakeEngine eng35(dir35, 1);
        RuntimeSession s35(QStringLiteral("Kichikuou"), 1, QStringLiteral("/games/k"),
                           QStringLiteral("local:xsystem35:Kichikuou"), TestUtil::root(), dir35, QString());
        s35.refresh();
        QVERIFY(waitFor([&] { return s35.connected() && s35.client()->pending() == 0; }));
        QVERIFY(!s35.quickSaveSupported());
        s35.quickSaveDefaultSlot();
        QVERIFY(!s35.feedbackOk());
        QVERIFY(!s35.quickSaveBusy());
        s35.quickLoadDefaultSlot();
        QVERIFY(!s35.feedbackOk());
        QVERIFY(!s35.quickSaveBusy());
        QCOMPARE(eng35.quickSaveLoadCount, 0);

        QDir(dir).removeRecursively();
        QDir(dir35).removeRecursively();
    }
};

ALICEHUB_TEST_MAIN(TstRuntime)
#include "tst_runtime.moc"
