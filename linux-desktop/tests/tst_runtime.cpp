// Runtime controls (modifier mailbox), privacy hide/show, perf telemetry and the modifier catalog.
// A fake engine answers the mailbox exactly like cmake/linux/game_modifier_posix.c does
// (id echo, expiry check, atomic response file) so every RuntimeSession command is exercised.
#include "testutil.h"
#include "corebridge.h"
#include "paths.h"
#include "runtimecontrol.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTimer>

class FakeEngine : public QObject
{
public:
    explicit FakeEngine(const QString &dir, int engine) : m_dir(dir), m_engine(engine)
    {
        connect(&m_timer, &QTimer::timeout, this, &FakeEngine::poll);
        m_timer.start(10);
    }
    QList<QJsonObject> requests;
    int speed = 100, locks = 0;
    bool skip = false, hidden = false, failActions = false;
    QJsonObject lastAction;
    QString game = "rance10";
private:
    void poll()
    {
        QFile f(m_dir + "/modifier-request.json");
        if (!f.open(QIODevice::ReadOnly)) return;
        const QJsonObject q = QJsonDocument::fromJson(f.readAll()).object();
        const QString id = q.value("id").toString();
        if (id.isEmpty() || id == m_last) return;
        m_last = id;
        requests << q;
        QJsonObject r;
        if (q.value("expires").toDouble() < QDateTime::currentMSecsSinceEpoch() / 1000.0) r["error"] = "expired";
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
        if (op == "scale") return {{"value", true}};
        if (op == "hide" || op == "show") { hidden = op == "hide"; return {{"value", true}}; }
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
        QCOMPARE(def.scrollbarScale, 100);
        QVERIFY(Runtime::savePrefs(TestUtil::root(), id, Runtime::Prefs{300, 5, 11, 130, 210}));
        const Runtime::Prefs p = Runtime::loadPrefs(TestUtil::root(), id);
        QCOMPARE(p.speed, 300);
        QCOMPARE(p.system35Locks, 5);
        QCOMPARE(p.system3Locks, 11);
        QCOMPARE(p.fontScale, 130);
        QCOMPARE(p.scrollbarScale, 210);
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
};

ALICEHUB_TEST_MAIN(TstRuntime)
#include "tst_runtime.moc"
