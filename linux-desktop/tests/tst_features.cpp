// Mods/overlays, Rance 10 offline save editor, controller profiles, cache cleaner, storage
// migration, diagnostic bundle, custom fonts, privacy shortcut and the Flatpak-bundle updater.
#include "testutil.h"
#include "appsettings.h"
#include "controllers.h"
#include "corebridge.h"
#include "enginelauncher.h"
#include "gamefeatures.h"
#include "launchplan.h"
#include "paths.h"
#include "secretstore.h"
#include "translation.h"
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <archive.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <utime.h>
#include <archive_entry.h>
#pragma push_macro("slots")
#undef slots
extern "C" {
#include "system4/savefile.h"
}
#pragma pop_macro("slots")

namespace {
bool writeSyntheticGlobalSaves(const QString &saveDir)
{
    auto addKv = [](struct gsave *gs, enum ain_data_type type, int32_t value, const char *name) {
        struct gsave_keyval kv = {type, value, strdup(name)};
        return gsave_add_keyval(gs, &kv);
    };
    auto addStructRec = [](struct gsave *gs, const char *name, std::initializer_list<int32_t> kvs) {
        struct gsave_record rec{};
        rec.type = GSAVE_RECORD_STRUCT;
        rec.struct_name = strdup(name);
        rec.struct_index = -1;
        rec.nr_indices = int32_t(kvs.size());
        rec.indices = static_cast<int32_t *>(calloc(size_t(rec.nr_indices), sizeof(int32_t)));
        int32_t idx = 0;
        for (int32_t k : kvs) rec.indices[idx++] = k;
        return gsave_add_record(gs, &rec);
    };
    auto addStructArray = [](struct gsave *gs, int32_t elemRec) {
        struct gsave_array arr{};
        arr.rank = 1;
        arr.dimensions = static_cast<int32_t *>(calloc(1, sizeof(int32_t)));
        arr.dimensions[0] = 1;
        arr.nr_flat_arrays = 1;
        arr.flat_arrays = static_cast<struct gsave_flat_array *>(calloc(1, sizeof(struct gsave_flat_array)));
        arr.flat_arrays[0].nr_values = 1;
        arr.flat_arrays[0].type = AIN_STRUCT;
        arr.flat_arrays[0].values = static_cast<struct gsave_array_value *>(calloc(1, sizeof(struct gsave_array_value)));
        arr.flat_arrays[0].values[0] = {elemRec, AIN_STRUCT};
        return gsave_add_array(gs, &arr);
    };

    QDir().mkpath(saveDir);

    struct gsave *g = gsave_create(5, "test", 1, "global");
    int32_t kvRank = addKv(g, AIN_INT, 1, "rank");
    int32_t kvStage = addKv(g, AIN_INT, 1, "eventStage");
    int32_t rankRec = addStructRec(g, "CharRank", {kvRank, kvStage});
    int32_t kvCount = addKv(g, AIN_INT, 1, "m_count");
    int32_t infoRec = addStructRec(g, "CardInfo", {kvCount});
    int32_t arrRanks = addStructArray(g, rankRec);
    int32_t arrInfo = addStructArray(g, infoRec);
    int32_t kvPlay = addKv(g, AIN_INT, 1, "m_gamePlayCount");
    int32_t kvStar = addKv(g, AIN_INT, 3, "m_itemStarRank");
    int32_t kvRanks = addKv(g, AIN_ARRAY_STRUCT, arrRanks, "m_characterRank");
    int32_t kvInfo = addKv(g, AIN_ARRAY_STRUCT, arrInfo, "m_cardInfo");
    int32_t gcRec = addStructRec(g, "GlobalContext", {kvPlay, kvStar, kvRanks, kvInfo});
    gsave_add_globals_record(g, 1);
    g->globals[0] = {AIN_STRUCT, gcRec, strdup("g_globalContext"), 1, 0, 0};
    FILE *fg = fopen(QFile::encodeName(saveDir + "/GlobalSave.asd").constData(), "wb");
    bool okG = fg && gsave_write(g, fg, false, 1) == SAVEFILE_SUCCESS && fclose(fg) == 0;
    gsave_free(g);

    struct gsave *c = gsave_create(5, "test", 1, "collection");
    int32_t kvExp = addKv(c, AIN_INT, 10, "m_PerExpUp");
    int32_t kvCap = addKv(c, AIN_INT, 5, "StatusMaxPer");
    int32_t csRec = addStructRec(c, "Status", {kvExp, kvCap});
    union { float f; int32_t i; } ratio;
    ratio.f = 1.0f;
    int32_t kvRatio = addKv(c, AIN_FLOAT, ratio.i, "<LeaderAtkRatio>");
    int32_t kvStatus = addKv(c, AIN_STRUCT, csRec, "m_status");
    int32_t ctRec = addStructRec(c, "CompletedTrophy", {kvRatio, kvStatus});
    gsave_add_globals_record(c, 1);
    c->globals[0] = {AIN_STRUCT, ctRec, strdup("g_completedTrophy"), 1, 0, 0};
    FILE *fc = fopen(QFile::encodeName(saveDir + "/Collection.asd").constData(), "wb");
    bool okC = fc && gsave_write(c, fc, false, 1) == SAVEFILE_SUCCESS && fclose(fc) == 0;
    gsave_free(c);
    return okG && okC;
}

QByteArray makeZip(const QList<QPair<QString, QByteArray>> &files)
{
    QByteArray out(1 << 20, '\0');
    size_t used = 0;
    struct archive *a = archive_write_new();
    archive_write_set_format_zip(a);
    archive_write_open_memory(a, out.data(), size_t(out.size()), &used);
    for (const auto &[name, data] : files) {
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name.toUtf8().constData());
        archive_entry_set_size(e, data.size());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_write_header(a, e);
        archive_write_data(a, data.constData(), size_t(data.size()));
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    out.resize(qsizetype(used));
    return out;
}
QMap<QString, QByteArray> readZip(const QString &path)
{
    QMap<QString, QByteArray> out;
    struct archive *a = archive_read_new();
    archive_read_support_format_zip(a);
    if (archive_read_open_filename(a, QFile::encodeName(path).constData(), 65536) == ARCHIVE_OK) {
        struct archive_entry *e;
        while (archive_read_next_header(a, &e) == ARCHIVE_OK) {
            QByteArray buf(archive_entry_size(e), '\0');
            archive_read_data(a, buf.data(), size_t(buf.size()));
            out.insert(QString::fromUtf8(archive_entry_pathname(e)), buf);
        }
    }
    archive_read_free(a);
    return out;
}
bool waitFor(const std::function<bool()> &c, int ms = 10000)
{
    QElapsedTimer t; t.start();
    while (!c() && t.elapsed() < ms) QTest::qWait(10);
    return c();
}
// One-shot HTTP file server for the updater test.
class FileServer : public QObject
{
public:
    explicit FileServer(QByteArray body) : m_body(std::move(body))
    {
        m_server.listen(QHostAddress::LocalHost);
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = m_server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [this, s] {
                if (!s->readAll().contains("\r\n\r\n")) return;
                s->write("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: " + QByteArray::number(m_body.size()) +
                         "\r\nConnection: close\r\n\r\n" + m_body);
                s->disconnectFromHost();
            });
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        });
    }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1/AliceHub-linux-x86_64.flatpak").arg(m_server.serverPort()); }
private:
    QTcpServer m_server;
    QByteArray m_body;
};
}

class TstFeatures : public QObject
{
    Q_OBJECT
    QTemporaryDir m_config;
private slots:
    void initTestCase()
    {
        qputenv("XDG_CONFIG_HOME", m_config.path().toLocal8Bit());
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Rance10"), {"Rance10.ain"}));
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Other"), {"Other.ain"}));
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Dohna"), {"dohnadohna.ain"}));
        QVERIFY(TestUtil::makeSystem35(TestUtil::gameDir(1, "Three")));
        QVERIFY(TestUtil::makeSystem3(TestUtil::gameDir(0, "Sys3Game")));
    }

    // ------------------------------------------------------------------ save editor
    void saveEditorTargets()
    {
        SaveEditor ed(nullptr);
        QVERIFY(!ed.targets(1, "Three").value("error").toString().isEmpty());            // System 3.5: unsupported
        QCOMPARE(ed.targets(2, "Other").value("rance10").toBool(), false);
        QVERIFY(!ed.targets(2, "Other").value("error").toString().isEmpty());
        const QVariantMap t = ed.targets(2, "Rance10");
        QVERIFY2(t.value("error").toString().isEmpty(), qPrintable(t.value("error").toString()));
        QVERIFY(t.value("rance10").toBool());
        QStringList kinds;
        for (const QVariant &o : t.value("options").toList()) kinds << o.toMap().value("kind").toString();
        QCOMPARE(kinds, QStringList{});                                                  // nothing saved yet
    }

    void saveEditorGlobalEditAndRestore()
    {
        SaveEditor ed(nullptr);
        const QString save = Core::describe(Paths::dataRoot(), 2, "Rance10").savePath;
        QVERIFY(writeSyntheticGlobalSaves(save));

        const QVariantMap t = ed.targets(2, "Rance10");
        QVariantMap global;
        for (const QVariant &o : t.value("options").toList()) if (o.toMap().value("kind") == "global") global = o.toMap();
        QVERIFY(!global.isEmpty());
        QCOMPARE(global.value("path").toString(), QString("GlobalSave.asd"));
        QCOMPARE(global.value("collection").toString(), QString("Collection.asd"));

        const QVariantMap info = ed.inspect(2, "Rance10", global);
        QVERIFY2(info.value("error").toString().isEmpty(), qPrintable(info.value("error").toString()));
        QCOMPARE(info.value("format").toString(), QString("global"));
        QStringList keys;
        for (const QVariant &f : info.value("fields").toList()) keys << f.toMap().value("key").toString();
        QVERIFY(keys.contains("totalClearPoint"));
        QVERIFY(keys.contains("CardComplete"));
        QCOMPARE(info.value("presets").toList().size(), 1);
        const QString before = TestUtil::slurp(save + "/GlobalSave.asd").toHex();

        QVariantMap bad = ed.apply(2, "Rance10", global, {{"CollectionClearB", QString("5")}}, {});
        QCOMPARE(bad.value("field").toString(), QString("CollectionClearB"));                // flags are 0/1
        QVariantMap same;
        for (const QVariant &f : info.value("fields").toList()) same[f.toMap().value("key").toString()] = f.toMap().value("value");
        QVERIFY(ed.apply(2, "Rance10", global, same, {}).value("noop").toBool());              // unchanged text -> nothing

        const QVariantMap res = ed.apply(2, "Rance10", global, {{"totalClearPoint", QString("777")}}, {});
        QVERIFY2(res.value("error").toString().isEmpty(), qPrintable(res.value("error").toString()));
        QVERIFY(!res.value("written").toStringList().isEmpty());
        QVERIFY2(res.value("written").toStringList().contains("CommonSystemData.sav"), qPrintable(res.value("written").toStringList().join(',')));
        QCOMPARE(TestUtil::slurp(save + "/GlobalSave.asd").toHex(), before);                  // untouched files are not rewritten
        const QVariantMap again = ed.inspect(2, "Rance10", global);
        QCOMPARE(again.value("summary").toMap().value("totalClearPoint").toInt(), 777);
        QVERIFY(!QDir(Core::saveManagerDir(Paths::dataRoot(), 2, "Rance10")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());  // backup made

        const QVariantMap preset = ed.apply(2, "Rance10", global, {}, info.value("presets").toList().first().toMap().value("json").toString());
        QVERIFY2(preset.value("error").toString().isEmpty(), qPrintable(preset.value("error").toString()));
        QCOMPARE(ed.inspect(2, "Rance10", global).value("summary").toMap().value("totalClearPoint").toInt(), 999);

        QCOMPARE(ed.restoreBackup(2, "Rance10"), QString());
        QVERIFY(ed.inspect(2, "Rance10", global).value("summary").toMap().value("totalClearPoint").toInt() != 999);

        // SaveEditor respects EngineLauncher mutation & global sync locks
        AppSettings lockSettings;
        EngineLauncher lockLauncher(&lockSettings);
        SaveEditor guarded(&lockLauncher);
        const QString gamePath = Core::describe(Paths::dataRoot(), 2, "Rance10").path;
        QVERIFY(lockLauncher.acquireMutationLock(gamePath));
        QVERIFY(!guarded.targets(2, "Rance10").value("error").toString().isEmpty());
        QVERIFY(!guarded.apply(2, "Rance10", global, {{"totalClearPoint", QString("555")}}, {}).value("error").toString().isEmpty());
        QVERIFY(!guarded.restoreBackup(2, "Rance10").isEmpty());
        lockLauncher.releaseMutationLock(gamePath);
        QVERIFY(lockLauncher.acquireGlobalSyncLock());
        QVERIFY(!guarded.targets(2, "Rance10").value("error").toString().isEmpty());
        QVERIFY(!lockLauncher.launch(2, "Rance10").isEmpty());
        lockLauncher.releaseGlobalSyncLock();
        QVERIFY(guarded.targets(2, "Rance10").value("error").toString().isEmpty());
        const QVariantMap guardedRes = guarded.apply(2, "Rance10", global, {{"totalClearPoint", QString("555")}}, {});
        QVERIFY2(guardedRes.value("error").toString().isEmpty(), qPrintable(guardedRes.value("error").toString()));
        QVERIFY(!lockLauncher.isLocked(gamePath));
        QCOMPARE(guarded.restoreBackup(2, "Rance10"), QString());
        QVERIFY(!lockLauncher.isLocked(gamePath));

        // WebDavController::syncNow() refuses to run while a game mutation lock is held
        SecretStore davSecrets;
        WebDavController dav(&davSecrets, &lockLauncher);
        QVERIFY(lockLauncher.acquireMutationLock(gamePath));
        QSignalSpy davDone(&dav, &WebDavController::finished);
        dav.syncNow(false);
        QCOMPARE(davDone.count(), 1);
        QCOMPARE(davDone.at(0).at(0).toBool(), false);
        lockLauncher.releaseMutationLock(gamePath);
    }

    void saveEditorChangeRules()
    {
        QByteArray json;
        const QVariantMap sum{{"turn", 10}, {"partyIsFixStatus", 0}, {"comments", QVariantList{"a", "b"}}};
        QCOMPARE(SaveEditor::buildChanges("slot", sum, {"turn", "partyIsFixStatus"}, {{"turn", QString(" 12 ")}}, {}, &json), QString());
        QCOMPARE(QJsonDocument::fromJson(json).object(), (QJsonObject{{"turn", 12}}));
        QCOMPARE(SaveEditor::buildChanges("slot", sum, {"turn"}, {{"turn", QString("abc")}}, {}, &json), QString("turn"));
        QCOMPARE(SaveEditor::buildChanges("slot", sum, {"partyIsFixStatus"}, {{"partyIsFixStatus", QString("2")}}, {}, &json), QString("partyIsFixStatus"));
        // slot presets apply all their keys, including ones without an input box
        QCOMPARE(SaveEditor::buildChanges("slot", sum, {"turn"}, {}, "{\"perFindTreasure\":999,\"turn\":5}", &json), QString());
        QCOMPARE(QJsonDocument::fromJson(json).object().value("perFindTreasure").toInt(), 999);
        // global presets only apply keys that are shown
        QCOMPARE(SaveEditor::buildChanges("global", sum, {"turn"}, {}, "{\"BestScore\":1,\"turn\":5}", &json), QString());
        QCOMPARE(QJsonDocument::fromJson(json).object(), (QJsonObject{{"turn", 5}}));
        QCOMPARE(SaveEditor::buildChanges("global", {{"leaderAtkRatio", 1.5}}, {"leaderAtkRatio"}, {{"leaderAtkRatio", QString("2.25")}}, {}, &json), QString());
        QCOMPARE(QJsonDocument::fromJson(json).object().value("leaderAtkRatio").toDouble(), 2.25);
        QCOMPARE(SaveEditor::buildChanges("resume", sum, {}, {{"1", QString("new")}}, {}, &json), QString());
        QCOMPARE(QJsonDocument::fromJson(json).object().value("comments").toArray(), (QJsonArray{QJsonValue::Null, "new"}));
        QCOMPARE(SaveEditor::buildChanges("resume", sum, {}, {{"0", QString("a")}}, {}, &json), QString());
        QVERIFY(json.isEmpty());
    }

    // ------------------------------------------------------------------ mods
    void modsLocalInstallAndUninstall()
    {
        ModsController mods(nullptr);
        const QVariantMap st = mods.state(2, "Rance10");
        QVERIFY(st.value("supported").toBool());
        QCOMPARE(st.value("id").toString(), QString("rance10"));
        QCOMPARE(st.value("kind").toInt(), int(ModsController::Archive));
        QVERIFY(st.value("hasOnlineMods").toBool());
        QVERIFY(st.value("hasUncensored").toBool());
        QVERIFY(st.value("hasOnline").toBool());
        QVERIFY(st.value("stateOk").toBool());

        const QVariantMap otherSt = mods.state(2, "Other");
        QVERIFY(otherSt.value("supported").toBool());
        QCOMPARE(otherSt.value("id").toString(), QString());
        QCOMPARE(otherSt.value("kind").toInt(), int(ModsController::Archive));
        QVERIFY(!otherSt.value("hasOnlineMods").toBool());
        QVERIFY(!otherSt.value("hasUncensored").toBool());
        QVERIFY(!otherSt.value("hasOnline").toBool());

        const QVariantMap dohnaSt = mods.state(2, "Dohna");
        QVERIFY(dohnaSt.value("supported").toBool());
        QCOMPARE(dohnaSt.value("id").toString(), QString("dohnadohna"));
        QCOMPARE(dohnaSt.value("kind").toInt(), int(ModsController::Archive));
        QVERIFY(!dohnaSt.value("hasOnlineMods").toBool());
        QVERIFY(dohnaSt.value("hasUncensored").toBool());
        QVERIFY(dohnaSt.value("hasOnline").toBool());

        const QVariantMap s35St = mods.state(1, "Three");
        QVERIFY(s35St.value("supported").toBool());
        QCOMPARE(s35St.value("kind").toInt(), int(ModsController::Archive));
        QVERIFY(!s35St.value("hasOnline").toBool());

        const QVariantMap s3St = mods.state(0, "Sys3Game");
        QVERIFY(s3St.value("supported").toBool());
        QCOMPARE(s3St.value("kind").toInt(), int(ModsController::Archive));
        QVERIFY(!s3St.value("hasOnline").toBool());

        QSignalSpy done(&mods, &ModsController::finished);
        QSignalSpy changed(&mods, &ModsController::changed);
        mods.browse(2, "Rance10", -1);                                                      // online consent off
        QVERIFY(done.wait(5000));
        QCOMPARE(done.last().at(0).toBool(), false);
        QCOMPARE(done.last().at(1).toString(), QString("Online features are disabled"));
        mods.browse(2, "Rance10", ModsController::All);                                      // All tab (MODs + Uncensored)
        QVERIFY(done.wait(5000));
        QCOMPARE(done.last().at(0).toBool(), false);
        QCOMPARE(done.last().at(1).toString(), QString("Online features are disabled"));

        // clear() resets stale releases/status cleanly
        const int changedBeforeClear = changed.count();
        mods.clear();
        QVERIFY(changed.count() > changedBeforeClear);
        QVERIFY(mods.releases().isEmpty());
        QVERIFY(mods.status().isEmpty());

        // browse() on local-only games/tabs is a synchronous no-op (no network, no finished error)
        const int doneBeforeNoop = done.count();
        mods.browse(2, "Other", ModsController::Archive);
        QVERIFY(!mods.busy());
        QVERIFY(mods.releases().isEmpty());
        mods.browse(2, "Other", ModsController::All);
        QVERIFY(!mods.busy());
        QVERIFY(mods.releases().isEmpty());
        mods.browse(2, "Dohna", ModsController::Archive);
        QVERIFY(!mods.busy());
        QVERIFY(mods.releases().isEmpty());
        mods.browse(1, "Three", ModsController::All);
        QVERIFY(!mods.busy());
        mods.browse(0, "Sys3Game", ModsController::All);
        QVERIFY(!mods.busy());
        QCOMPARE(done.count(), doneBeforeNoop);

        QTemporaryDir d;
        const QString zip = d.path() + "/mod.zip";
        // overlay archives carry game assets (.ain/.afa/.ex/...) under a common root folder
        QVERIFY(TestUtil::put(zip, makeZip({{"Rance10_CN/Rance10.ain", "patched ain"}, {"Rance10_CN/ModCG.afa", "hello overlay"}})));
        const QString game = TestUtil::gameDir(2, "Rance10");
        const QByteArray original = TestUtil::slurp(game + "/Rance10.ain");
        mods.installLocal(2, "Rance10", ModsController::Archive, zip);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        const QVariantMap r10Installed = mods.state(2, "Rance10");
        QVERIFY(r10Installed.value("archive").toBool());
        QCOMPARE(r10Installed.value("archiveVersion").toString(), QString("mod.zip"));
        QVERIFY(!r10Installed.value("translation").toBool());                                // no archive+translation double-reporting
        QCOMPARE(TestUtil::slurp(game + "/ModCG.afa"), QByteArray("hello overlay"));
        QCOMPARE(TestUtil::slurp(game + "/Rance10.ain"), QByteArray("patched ain"));

        mods.uninstall(2, "Rance10", ModsController::Archive);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(!mods.state(2, "Rance10").value("archive").toBool());
        QVERIFY(!QFileInfo::exists(game + "/ModCG.afa"));
        QCOMPARE(TestUtil::slurp(game + "/Rance10.ain"), original);                         // lossless uninstall

        // Non-catalog System 4 game: local MOD install + lossless restore
        const QString otherZip = d.path() + "/other-mod.zip";
        QVERIFY(TestUtil::put(otherZip, makeZip({{"Wrap/Other.ain", "other patched"}, {"Wrap/Extra.afa", "extra"}})));
        const QString otherDir = TestUtil::gameDir(2, "Other");
        const QByteArray otherOrig = TestUtil::slurp(otherDir + "/Other.ain");
        mods.installLocal(2, "Other", ModsController::Archive, otherZip);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        const QVariantMap otherInstalled = mods.state(2, "Other");
        QVERIFY(otherInstalled.value("archive").toBool());
        QCOMPARE(otherInstalled.value("archiveVersion").toString(), QString("other-mod.zip"));
        QVERIFY(!otherInstalled.value("translation").toBool());
        QCOMPARE(TestUtil::slurp(otherDir + "/Other.ain"), QByteArray("other patched"));
        QCOMPARE(TestUtil::slurp(otherDir + "/Extra.afa"), QByteArray("extra"));
        mods.uninstall(2, "Other", ModsController::Archive);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(!mods.state(2, "Other").value("archive").toBool());
        QCOMPARE(TestUtil::slurp(otherDir + "/Other.ain"), otherOrig);
        QVERIFY(!QFileInfo::exists(otherDir + "/Extra.afa"));

        // Uncensored-only game (dohnadohna): local MOD install + lossless restore
        const QString dohnaZip = d.path() + "/dohna-mod.zip";
        QVERIFY(TestUtil::put(dohnaZip, makeZip({{"DohnaMod/dohnadohna.ain", "dohna patched"}, {"DohnaMod/Mod.afa", "dohna extra"}})));
        const QString dohnaDir = TestUtil::gameDir(2, "Dohna");
        const QByteArray dohnaOrig = TestUtil::slurp(dohnaDir + "/dohnadohna.ain");
        mods.installLocal(2, "Dohna", ModsController::Archive, dohnaZip);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        const QVariantMap dohnaInstalled = mods.state(2, "Dohna");
        QVERIFY(dohnaInstalled.value("archive").toBool());
        QVERIFY(!dohnaInstalled.value("translation").toBool());
        QVERIFY(!dohnaInstalled.value("uncensored").toBool());
        QCOMPARE(TestUtil::slurp(dohnaDir + "/dohnadohna.ain"), QByteArray("dohna patched"));
        mods.uninstall(2, "Dohna", ModsController::Archive);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(!mods.state(2, "Dohna").value("archive").toBool());
        QCOMPARE(TestUtil::slurp(dohnaDir + "/dohnadohna.ain"), dohnaOrig);
        QVERIFY(!QFileInfo::exists(dohnaDir + "/Mod.afa"));

        // System 3.5 game: local MOD install + lossless restore
        const QString s35Zip = d.path() + "/s35-mod.zip";
        QVERIFY(TestUtil::put(s35Zip, makeZip({{"Patch/GameSA.ALD", "s35 patched"}, {"Patch/GameGA.ALD", "s35 cg"}})));
        const QString s35Dir = TestUtil::gameDir(1, "Three");
        const QByteArray s35Orig = TestUtil::slurp(s35Dir + "/GameSA.ALD");
        mods.installLocal(1, "Three", ModsController::Archive, s35Zip);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(mods.state(1, "Three").value("archive").toBool());
        QVERIFY(!mods.state(1, "Three").value("translation").toBool());
        QCOMPARE(TestUtil::slurp(s35Dir + "/GameSA.ALD"), QByteArray("s35 patched"));
        mods.uninstall(1, "Three", ModsController::Archive);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(!mods.state(1, "Three").value("archive").toBool());
        QCOMPARE(TestUtil::slurp(s35Dir + "/GameSA.ALD"), s35Orig);
        QVERIFY(!QFileInfo::exists(s35Dir + "/GameGA.ALD"));

        // System 1-3 game: local MOD install + lossless restore
        const QString s3Zip = d.path() + "/s3-mod.zip";
        QVERIFY(TestUtil::put(s3Zip, makeZip({{"Sys3Patch/ACG.DAT", "acg patched"}, {"Sys3Patch/AMUS.DAT", "amus added"}})));
        const QString s3Dir = TestUtil::gameDir(0, "Sys3Game");
        const QByteArray acgOrig = TestUtil::slurp(s3Dir + "/ACG.DAT");
        mods.installLocal(0, "Sys3Game", ModsController::Archive, s3Zip);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(mods.state(0, "Sys3Game").value("archive").toBool());
        QVERIFY(!mods.state(0, "Sys3Game").value("translation").toBool());
        QCOMPARE(TestUtil::slurp(s3Dir + "/ACG.DAT"), QByteArray("acg patched"));
        QCOMPARE(TestUtil::slurp(s3Dir + "/AMUS.DAT"), QByteArray("amus added"));
        mods.uninstall(0, "Sys3Game", ModsController::Archive);
        QVERIFY(done.wait(15000));
        QVERIFY2(done.last().at(0).toBool(), qPrintable(done.last().at(1).toString()));
        QVERIFY(!mods.state(0, "Sys3Game").value("archive").toBool());
        QCOMPARE(TestUtil::slurp(s3Dir + "/ACG.DAT"), acgOrig);
        QVERIFY(!QFileInfo::exists(s3Dir + "/AMUS.DAT"));

        const int countBeforeMissing = done.count();
        mods.installLocal(2, "Rance10", ModsController::Archive, d.path() + "/missing.zip");
        QVERIFY(done.count() > countBeforeMissing || done.wait(2000));
        QCOMPARE(done.last().at(0).toBool(), false);

        // ModsController must honor EngineLauncher mutation locks and release them cleanly.
        AppSettings lockSettings;
        EngineLauncher lockLauncher(&lockSettings);
        ModsController lockedMods(&lockLauncher);
        const QString r10Path = Core::describe(Paths::dataRoot(), 2, QStringLiteral("Rance10")).path;
        QVERIFY(!r10Path.isEmpty());
        QVERIFY(lockLauncher.acquireMutationLock(r10Path));
        QSignalSpy lockedDone(&lockedMods, &ModsController::finished);
        lockedMods.installLocal(2, QStringLiteral("Rance10"), ModsController::Archive, zip);
        QCOMPARE(lockedDone.count(), 1);
        QCOMPARE(lockedDone.at(0).at(0).toBool(), false);
        QCOMPARE(lockedDone.at(0).at(1).toString(), QStringLiteral("Close the running game first."));
        lockLauncher.releaseMutationLock(r10Path);
        QVERIFY(!lockLauncher.isLocked(r10Path));
        lockedMods.installLocal(2, QStringLiteral("Rance10"), ModsController::Archive, zip);
        QVERIFY(lockedMods.busy());
        QVERIFY(lockLauncher.isLocked(r10Path));
        QVERIFY(lockedDone.wait(15000));
        QVERIFY2(lockedDone.last().at(0).toBool(), qPrintable(lockedDone.last().at(1).toString()));
        QVERIFY(!lockLauncher.isLocked(r10Path));
        lockedMods.uninstall(2, QStringLiteral("Rance10"), ModsController::Archive);
        QVERIFY(lockedDone.wait(15000));
        QVERIFY2(lockedDone.last().at(0).toBool(), qPrintable(lockedDone.last().at(1).toString()));
        QVERIFY(!lockLauncher.isLocked(r10Path));
    }

    // ------------------------------------------------------------------ input profiles
    void inputProfiles()
    {
        InputProfiles in;
        QCOMPARE(in.buttonNames().size(), 16);
        QCOMPARE(in.columns(), 16);
        QCOMPARE(in.rows(), 9);
        QVariantMap p = in.load(-1, {});
        QCOMPARE(p.value("scope").toString(), QString("defaults"));
        QCOMPARE(p.value("deadzone").toInt(), 20);
        QCOMPARE(p.value("sensitivity").toInt(), 100);
        QCOMPARE(p.value("binding").toList().size(), 16);
        QCOMPARE(p.value("touch").toList().size(), 8);
        QVERIFY(!p.value("abxyXboxLayout").toBool());
        QVariantList b = p.value("binding").toList();
        b.swapItemsAt(0, 1);
        p["binding"] = b;
        p["touchEnabled"] = true;
        p["abxyXboxLayout"] = true;
        p["deadzone"] = 35;
        p["sensitivity"] = 175;
        QVERIFY(in.save(-1, {}, p));
        QCOMPARE(in.load(-1, {}).value("scope").toString(), QString("global"));
        QCOMPARE(in.load(-1, {}).value("binding").toList(), b);
        QCOMPARE(in.load(-1, {}).value("deadzone").toInt(), 35);
        QCOMPARE(in.load(-1, {}).value("sensitivity").toInt(), 175);
        QVERIFY(in.load(-1, {}).value("abxyXboxLayout").toBool());
        QCOMPARE(in.load(2, "Rance10").value("scope").toString(), QString("global"));        // inherits global
        QCOMPARE(in.load(2, "Rance10").value("deadzone").toInt(), 35);
        QCOMPARE(in.load(2, "Rance10").value("sensitivity").toInt(), 175);
        QVERIFY(in.load(2, "Rance10").value("abxyXboxLayout").toBool());
        QVariantMap badDz = p; badDz["deadzone"] = 95;
        QVERIFY(!in.save(-1, {}, badDz));
        QVariantMap badSens = p; badSens["sensitivity"] = 10;
        QVERIFY(!in.save(-1, {}, badSens));
        QVariantList t = p.value("touch").toList();
        t[0] = QVariantList{3, 15, 8};
        p["touch"] = t;
        QVERIFY(in.save(2, "Rance10", p));
        QCOMPARE(in.load(2, "Rance10").value("scope").toString(), QString("game"));
        QCOMPARE(in.load(2, "Rance10").value("touch").toList().first().toList(), (QVariantList{3, 15, 8}));
        t[0] = QVariantList{3, 16, 8};                                                       // column out of range
        p["touch"] = t;
        QVERIFY(!in.save(2, "Rance10", p));
        QVERIFY(in.reset(2, "Rance10"));
        QCOMPARE(in.load(2, "Rance10").value("scope").toString(), QString("global"));
        QVERIFY(in.reset(-1, {}));
        QCOMPARE(in.load(-1, {}).value("scope").toString(), QString("defaults"));
        QCOMPARE(in.load(-1, {}).value("deadzone").toInt(), 20);
        QCOMPARE(in.load(-1, {}).value("sensitivity").toInt(), 100);
        QVERIFY(!in.load(-1, {}).value("abxyXboxLayout").toBool());
    }

    void upscalerConfigRoundTrip()
    {
        const QString dir = TestUtil::gameDir(2, "Rance10");
        const QVariantMap def = Core::upscalerConfig(dir);
        QCOMPARE(def.value("mode").toInt(), 0);
        const QVariantMap a4k = Core::upscalerDefaults(1);
        QCOMPARE(a4k.value("mode").toInt(), 1);
        QCOMPARE(a4k.value("strength").toInt(), 80);
        QVERIFY(a4k.value("supportsStrength").toBool());
        QVERIFY(a4k.value("supportsDeblur").toBool());
        QVERIFY(a4k.value("antiRing").toBool());
        QCOMPARE(a4k.value("minScale").toInt(), 120);

        QVERIFY(Core::setUpscalerConfig(dir, QVariantMap{
            {"mode", 2}, {"strength", 95}, {"edgeThreshold", 18}, {"softness", 12},
            {"antiRing", false}, {"vibrance", 20}, {"gamma", 110}, {"minScale", 130}
        }));
        const QVariantMap loaded = Core::upscalerConfig(dir);
        QCOMPARE(loaded.value("mode").toInt(), 2);
        QCOMPARE(loaded.value("strength").toInt(), 95);
        QCOMPARE(loaded.value("edgeThreshold").toInt(), 18);
        QCOMPARE(loaded.value("softness").toInt(), 12);
        QCOMPARE(loaded.value("antiRing").toBool(), false);
        QCOMPARE(loaded.value("vibrance").toInt(), 20);
        QCOMPARE(loaded.value("gamma").toInt(), 110);
        QCOMPARE(loaded.value("minScale").toInt(), 130);
        QVERIFY(!loaded.value("supportsDeblur").toBool());
        QVERIFY(Core::setUpscalerConfig(dir, Core::upscalerDefaults(0)));
        QCOMPARE(Core::upscalerConfig(dir).value("mode").toInt(), 0);
    }

    // ------------------------------------------------------------------ maintenance
    void cacheCleaner()
    {
        const QString root = Paths::dataRoot();
        QVERIFY(TestUtil::put(root + "/.online-v1/rance01/abc.part", QByteArray(1000, 'x')));
        QVERIFY(TestUtil::put(root + "/translation-cache/0123", QByteArray(200, 't')));
        QVERIFY(TestUtil::put(root + "/.staging/old-job/f", QByteArray(300, 's')));
        const QByteArray stagingDir = QFile::encodeName(root + "/.staging/old-job");
        struct utimbuf old{time(nullptr) - 86400, time(nullptr) - 86400};
        QCOMPARE(::utime(stagingDir.constData(), &old), 0);
        Maintenance m(nullptr, nullptr, nullptr);
        const QVariantMap s = m.scanCache();
        QCOMPARE(s.value("onlineBytes").toLongLong(), 1000);
        QCOMPARE(s.value("translationBytes").toLongLong(), 200);
        QVERIFY(s.value("tempBytes").toLongLong() >= 300);
        const QVariantMap c = m.clearCache();
        QVERIFY(c.value("freedBytes").toLongLong() >= 1500);
        QCOMPARE(m.scanCache().value("totalBytes").toLongLong(), 0);
        QVERIFY(QFileInfo(TestUtil::gameDir(2, "Rance10") + "/Rance10.ain").exists());       // games untouched

        // Dedicated shader binary cache stats & targeted clear
        QVERIFY(TestUtil::put(root + "/.cache/shader_cache/0123456789abcdef0123456789abcdef.bin", QByteArray(128, 'a')));
        QVERIFY(TestUtil::put(root + "/.cache/shader_cache/fedcba9876543210fedcba9876543210.bin", QByteArray(256, 'b')));
        QVERIFY(TestUtil::put(root + "/.cache/shader_cache/driver.sig", QByteArray("0123456789abcdef\n")));
        QVERIFY(TestUtil::put(root + "/.cache/shader_cache/partial.bin.tmp.7", QByteArray(16, 'c')));
        const QVariantMap sc = m.shaderCacheStats();
        QCOMPARE(sc.value("fileCount").toInt(), 2);
        QCOMPARE(sc.value("totalBytes").toLongLong(), 384);
        QCOMPARE(m.clearShaderCache(), 2);
        QCOMPARE(m.shaderCacheStats().value("fileCount").toInt(), 0);
        QVERIFY(!QFileInfo::exists(root + "/.cache/shader_cache/driver.sig"));
        QVERIFY(!QFileInfo::exists(root + "/.cache/shader_cache/partial.bin.tmp.7"));

        // Maintenance routes translation cache clearing through a live TranslationManager.
        QVERIFY(TestUtil::put(root + "/translation-cache/live-entry", QByteArray(256, 'z')));
        SecretStore secrets;
        AppSettings trSettings;
        TranslationManager trMgr(&secrets, &trSettings);
        trMgr.flushCache();
        Maintenance mWithTr(&trSettings, nullptr, nullptr, &trMgr);
        const QVariantMap cleared = mWithTr.clearCache();
        QVERIFY(cleared.value("freedBytes").toLongLong() >= 256);
        QCOMPARE(mWithTr.scanCache().value("translationBytes").toLongLong(), 0);
        QCOMPARE(trMgr.cacheBytes(), qint64(0));

        QVERIFY(TestUtil::put(root + "/translation-cache/async-entry", QByteArray(128, 'y')));
        QSignalSpy cacheDone(&mWithTr, &Maintenance::finished);
        mWithTr.clearCacheAsync();
        QVERIFY(cacheDone.wait(15000));
        QCOMPARE(cacheDone.last().at(0).toString(), QStringLiteral("clearCache"));
        QCOMPARE(cacheDone.last().at(1).toBool(), true);
        QCOMPARE(mWithTr.scanCache().value("translationBytes").toLongLong(), 0);
        QCOMPARE(trMgr.cacheBytes(), qint64(0));

        // Standalone TranslationManager::clearCache() must not accumulate stale bytes into Maintenance::clearCache()
        QVERIFY(TestUtil::put(root + "/translation-cache/standalone-entry", QByteArray(512, 'q')));
        trMgr.clearCache();
        trMgr.flushCache();
        const QVariantMap afterStandalone = mWithTr.clearCache();
        QCOMPARE(afterStandalone.value("freedBytes").toLongLong(), qint64(0));
    }

    void diagnosticsBundleIsRedacted()
    {
        const QString logs = Paths::logsDir();
        QVERIFY(TestUtil::put(logs + "/alicehub.log", "GET /x Authorization: Bearer sk-abcdef1234567890\nhome=" + QDir::homePath().toUtf8() + "/secret\n"));
        QFile::remove(logs + "/engine-latest.log");
        QVERIFY(TestUtil::put(logs + "/engine-test-123-1.log", "xsystem4: started https://bob:hunter2@dav.example/\n"));
        QVERIFY(QFile::link(logs + "/engine-test-123-1.log", logs + "/engine-latest.log"));
        const QString outsideSecret = Paths::dataRoot() + "/outside-secret.log";
        QVERIFY(TestUtil::put(outsideSecret, "TOP_SECRET_OUTSIDE_LOG\n"));
        QFile::remove(logs + "/engine-prev.log");
        QVERIFY(QFile::link(outsideSecret, logs + "/engine-prev.log"));
        QVERIFY(TestUtil::put(logs + "/unrelated.txt", "nope"));
        QVERIFY(TestUtil::put(Paths::dataRoot() + "/translation.json", "{\"Endpoint\":\"https://api.example/v1\",\"ApiKey\":\"sk-should-not-leak\",\"Model\":\"m\"}"));
        AppSettings s;
        s.setTargetFps(120);                                     // makes sure settings.json exists
        Maintenance m(&s, nullptr, nullptr);
        QTemporaryDir d;
        const QString zip = d.path() + "/diag.zip";
        QCOMPARE(m.exportDiagnostics(zip), QString());
        const auto files = readZip(zip);
        QVERIFY(files.contains("environment.txt"));
        QVERIFY(files.contains("settings.json"));
        QVERIFY(files.contains("logs/alicehub.log"));
        QVERIFY(files.contains("logs/engine-latest.log"));
        QVERIFY(!files.contains("logs/engine-prev.log"));
        QVERIFY(!files.contains("logs/unrelated.txt"));
        QByteArray all;
        for (const QByteArray &v : files) all += v;
        QVERIFY2(!all.contains("sk-abcdef1234567890"), files.value("logs/alicehub.log").constData());
        QVERIFY(!all.contains("hunter2"));
        QVERIFY(!all.contains("TOP_SECRET_OUTSIDE_LOG"));
        QVERIFY(!all.contains("sk-should-not-leak"));
        QVERIFY(!all.contains(QDir::homePath().toUtf8() + "/secret"));
        QFile::remove(logs + "/engine-prev.log");
        QFile::remove(outsideSecret);
        QVERIFY(files.value("environment.txt").contains("Data root:"));
        QVERIFY(files.value("environment.txt").contains("SDL audio:"));
        QCOMPARE(Maintenance::redact("password=abc123 token: xyz"), QString("password=<redacted> token: <redacted>"));
    }

    void storageMigration()
    {
        Maintenance m(nullptr, nullptr, nullptr);
        QVERIFY(!m.validateTarget(Paths::dataRoot() + "/inside").isEmpty());               // nested
        QVERIFY(!m.validateTarget("relative/path").isEmpty());
        QTemporaryDir busy;
        TestUtil::put(busy.path() + "/x", "x");
        QVERIFY(!m.validateTarget(busy.path()).isEmpty());                                  // not empty
        QTemporaryDir target;
        const QString dst = target.path() + "/AliceHubData";
        QCOMPARE(m.validateTarget(dst), QString());
        QSignalSpy done(&m, &Maintenance::finished);
        m.migrate(dst);
        QVERIFY(done.wait(30000));
        QVERIFY2(done.last().at(1).toBool(), qPrintable(done.last().at(2).toString()));
        QVERIFY(QFileInfo(dst + "/xsystem4/games/Rance10/Rance10.ain").size() > 0);
        QCOMPARE(m.pendingRoot(), dst);
        const QJsonObject loc = QJsonDocument::fromJson(TestUtil::slurp(Paths::configDir() + "/storage-location.json")).object();
        QCOMPARE(loc.value("DataRoot").toString(), dst);
        QVERIFY(QFileInfo(TestUtil::gameDir(2, "Rance10") + "/Rance10.ain").exists());       // source kept
        QCOMPARE(m.resetStorageLocation(), QString());
        QVERIFY(m.pendingRoot().isEmpty());

        // Guarded against active launcher mutation/sync locks
        AppSettings migSettings;
        EngineLauncher migLauncher(&migSettings);
        Maintenance guardedMig(nullptr, &migLauncher, nullptr);
        const QString r10Path = Core::describe(Paths::dataRoot(), 2, "Rance10").path;
        QVERIFY(migLauncher.acquireMutationLock(r10Path));
        QSignalSpy migBlocked(&guardedMig, &Maintenance::finished);
        QTemporaryDir blockedTarget;
        guardedMig.migrate(blockedTarget.path() + "/BlockedData");
        QCOMPARE(migBlocked.count(), 1);
        QCOMPARE(migBlocked.at(0).at(1).toBool(), false);
        migLauncher.releaseMutationLock(r10Path);
    }

    void customFonts()
    {
        QCOMPARE(Maintenance::sanitizeFontFileName("../evil/My Font.TTF"), QString("My Font.TTF"));
        QVERIFY(Maintenance::sanitizeFontFileName("font.exe").isEmpty());
        QVERIFY(Maintenance::sanitizeFontFileName(".hidden.ttf").isEmpty());
        QTemporaryDir d;
        QVERIFY(TestUtil::put(d.path() + "/My Font.ttf", QByteArray(500, 'f')));
        QVERIFY(TestUtil::put(d.path() + "/other/My Font.ttf", QByteArray(400, 'g')));
        Maintenance m(nullptr, nullptr, nullptr);
        QCOMPARE(m.importFont(d.path() + "/My Font.ttf"), QString("My Font.ttf"));
        QCOMPARE(m.importFont(d.path() + "/My Font.ttf"), QString("My Font.ttf"));         // same bytes -> reused
        QCOMPARE(m.importFont(d.path() + "/other/My Font.ttf"), QString("My Font (1).ttf"));
        QCOMPARE(m.fonts(), (QStringList{"My Font (1).ttf", "My Font.ttf"}));
        QVERIFY(m.importFont(d.path() + "/missing.ttf").isEmpty());
        // per-game font reaches the launch plan
        AppSettings s;
        const QString key = Core::describe(Paths::dataRoot(), 2, "Rance10").instanceId;
        s.setGameFont(key, "My Font.ttf");
        EngineLauncher l(&s);
        QCOMPARE(l.request(2, "Rance10").customFont, Paths::dataRoot() + "/fonts/My Font.ttf");
        QVERIFY(m.deleteFont("My Font (1).ttf"));
        QVERIFY(!m.deleteFont("../settings.json"));
        s.setGameFont(key, {});
        QVERIFY(l.request(2, "Rance10").customFont.isEmpty());
    }

    void audioProbe()
    {
        Maintenance m(nullptr, nullptr, nullptr);
        const QVariantMap p = m.audioProbe("dummy");
        QVERIFY(p.value("drivers").toStringList().contains("dummy"));
        QCOMPARE(p.value("current").toString(), QString("dummy"));
        QVERIFY(p.value("canOpen").toBool());
    }

    void privacyShortcut()
    {
        AppSettings s;
        EngineLauncher l(&s);
        Shortcuts sc(&s, &l);
        QVERIFY(sc.setSequence("Ctrl+Alt+Shift+P"));
        QCOMPARE(s.privacyShortcut(), QString("Ctrl+Alt+Shift+P"));
        QVERIFY(!sc.setSequence("Ctrl+A, Ctrl+B"));                                         // chords are not allowed
        QSignalSpy priv(&l, &EngineLauncher::privacyChanged);
        sc.trigger();
        QVERIFY(l.privacyActive());
        sc.trigger();
        QVERIFY(!l.privacyActive());
        QCOMPARE(priv.count(), 2);
    }

    // ------------------------------------------------------------------ updater
    void updaterDownloadsAndVerifies()
    {
        QByteArray body("flatpak\0bundle", 14);
        body += QByteArray(4096, 'A');
        FileServer server(body);
        AppSettings s;
        UpdateChecker u(&s);
        Core::Release rel;
        rel.ok = true; rel.tag = "0123456789abcdef"; rel.url = server.url(); rel.size = quint64(body.size());
        u.setRelease(rel);
        QVERIFY(!u.canDownload());                                                            // missing SHA-256 -> cannot download
        rel.sha256 = QString::fromLatin1(QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
        u.setRelease(rel);
        QVERIFY(u.canDownload());
        QTemporaryDir d;
        u.downloadUpdate(d.path());
        QVERIFY(waitFor([&] { return !u.downloading(); }));
        QVERIFY2(!u.downloadedPath().isEmpty(), qPrintable(u.status()));
        QCOMPARE(TestUtil::slurp(u.downloadedPath()), body);
        QVERIFY(u.downloadedPath().endsWith("-linux-x86_64.flatpak"));   // the Linux (desktop) asset name

        rel.sha256 = QString(64, '0');                                                        // tampered checksum
        u.setRelease(rel);
        QTemporaryDir d2;
        u.downloadUpdate(d2.path());
        QVERIFY(waitFor([&] { return !u.downloading(); }));
        QCOMPARE(u.status(), QString("SHA-256 mismatch"));
        QVERIFY(QDir(d2.path()).entryList(QDir::Files).isEmpty());                            // nothing left behind
    }
};

ALICEHUB_TEST_MAIN(TstFeatures)
#include "tst_features.moc"
