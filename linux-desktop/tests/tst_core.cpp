#include "testutil.h"
#include "appsettings.h"
#include "controllers.h"
#include "corebridge.h"
#include "enginelauncher.h"
#include "paths.h"
#include "secretstore.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QSignalSpy>
#include <QStandardPaths>

// Adapters over the shared C core: import, saves, instances, per-game settings, online catalog,
// WebDAV config/secrets and update parsing.
class TstCore : public QObject
{
    Q_OBJECT
private slots:
    void importFolder()
    {
        QTemporaryDir src;
        const QString dir = src.path() + "/Imported Three";
        QVERIFY(TestUtil::makeSystem3(dir));
        CoreGame g; QString err;
        QVERIFY2(Core::importSource(Paths::dataRoot(), dir, {}, &g, &err), qPrintable(err));
        QCOMPARE(g.engine, 0);
        QCOMPARE(g.name, QString("Imported Three"));
        QVERIFY(QFileInfo(TestUtil::gameDir(0, "Imported Three") + "/ADISK.DAT").isFile());
        bool seen = false;
        for (const CoreGame &c : Core::scanLibrary(Paths::dataRoot())) seen |= c.name == "Imported Three";
        QVERIFY(seen);
        // Importing the same folder again must not clobber the existing game.
        CoreGame again;
        if (Core::importSource(Paths::dataRoot(), dir, {}, &again, &err)) QVERIFY(again.name != "Imported Three");
    }

    void importZipViaController()
    {
        const QString py = QStandardPaths::findExecutable("python3");
        if (py.isEmpty()) QSKIP("python3 not available to build a zip fixture");
        QTemporaryDir src;
        QVERIFY(TestUtil::makeSystem35(src.path() + "/Zipped 35"));
        const QString zip = src.path() + "/Zipped 35.zip";
        QProcess p;
        p.start(py, {"-c", "import shutil,sys; shutil.make_archive(sys.argv[1][:-4], 'zip', sys.argv[2], 'Zipped 35')", zip, src.path()});
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(p.exitCode(), 0);
        ImportController ic;
        QSignalSpy ok(&ic, &ImportController::imported), bad(&ic, &ImportController::failed);
        QVERIFY(ic.importPath(QUrl::fromLocalFile(zip).toString()));
        QVERIFY(ok.wait(20000) || bad.count() > 0);
        QVERIFY2(bad.isEmpty(), bad.isEmpty() ? "" : qPrintable(bad.at(0).at(0).toString()));
        QCOMPARE(ok.at(0).at(0).toInt(), 1);
        QVERIFY(!ic.busy());
    }

    void linkFolder()
    {
        QTemporaryDir ext;
        QVERIFY(TestUtil::makeSystem4(ext.path() + "/Linked Four"));
        ImportController ic;
        QSignalSpy ok(&ic, &ImportController::imported);
        QCOMPARE(ic.linkFolder(ext.path() + "/Linked Four"), QString());
        QCOMPARE(ok.count(), 1);
        QVERIFY(QFileInfo(TestUtil::gameDir(2, "Linked Four")).isSymLink());
        QVERIFY(!ic.linkFolder(ext.path() + "/Linked Four").isEmpty());   // duplicate refused
        QTemporaryDir notAGame;
        QVERIFY(!ic.linkFolder(notAGame.path()).isEmpty());
        QFile::remove(TestUtil::gameDir(2, "Linked Four"));
    }

    void saveBackupRestore()
    {
        QVERIFY(TestUtil::makeSystem3(TestUtil::gameDir(0, "SaveGame")));
        const CoreGame g = Core::describe(Paths::dataRoot(), 0, "SaveGame");
        QVERIFY(!g.savePath.isEmpty());
        QVERIFY(TestUtil::put(g.savePath + "/ASLEEP_A.DAT", QByteArray(64, 'A')));
        Core::SaveResult r = Core::runSave(Paths::dataRoot(), 0, "SaveGame", Core::SaveBackup);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.copied >= 1);
        const QString mgr = Core::saveManagerDir(Paths::dataRoot(), 0, "SaveGame");
        QVERIFY(QFileInfo(mgr + "/Backups").isDir());
        QVERIFY(TestUtil::put(g.savePath + "/ASLEEP_A.DAT", QByteArray(64, 'B')));
        r = Core::runSave(Paths::dataRoot(), 0, "SaveGame", Core::SaveRestore);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(TestUtil::slurp(g.savePath + "/ASLEEP_A.DAT"), QByteArray(64, 'A'));
        r = Core::runSave(Paths::dataRoot(), 0, "SaveGame", Core::SaveExport);
        QVERIFY2(r.ok, qPrintable(r.error));
    }

    void saveControllerAsync()
    {
        SaveController sc;
        QSignalSpy done(&sc, &SaveController::finished);
        QVERIFY(sc.run(0, "SaveGame", "backup"));
        QVERIFY(sc.busy());
        QVERIFY(done.wait(10000));
        QVERIFY(done.at(0).at(1).toBool());
        QVERIFY(!sc.run(0, "SaveGame", "nonsense"));
        QVERIFY(!sc.saveFiles(Core::describe(Paths::dataRoot(), 0, "SaveGame").savePath).isEmpty());
    }

    void saveBackupHistoryPruneAndQuicksave()
    {
        const QString name = QStringLiteral("BackupHistoryGame");
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, name)));
        const CoreGame g = Core::describe(Paths::dataRoot(), 2, name);
        QVERIFY(!g.savePath.isEmpty());
        QVERIFY(TestUtil::put(g.savePath + "/.alicehub_quicksave/slot1.sav", QByteArray("QS-LIVE")));

        // Create 7 backups; auto-pruning keeps only the newest 5, and none should duplicate .alicehub_quicksave.
        for (int i = 0; i < 7; ++i) {
            QVERIFY(TestUtil::put(g.savePath + "/slot.asd", QByteArray::number(i)));
            const Core::SaveResult r = Core::runSave(Paths::dataRoot(), 2, name, Core::SaveBackup);
            QVERIFY2(r.ok, qPrintable(r.error));
            QCOMPARE(r.copied, 1u);
        }
        const QStringList backups = Core::listBackups(Paths::dataRoot(), 2, name);
        QCOMPARE(backups.size(), 5);
        const QString mgr = Core::saveManagerDir(Paths::dataRoot(), 2, name);
        for (const QString &bname : backups)
            QVERIFY(!QFileInfo::exists(mgr + "/Backups/" + bname + "/.alicehub_quicksave"));

        // Restore an older backup and confirm .alicehub_quicksave is preserved intact.
        QVERIFY(TestUtil::put(g.savePath + "/slot.asd", QByteArray("CURRENT")));
        QVERIFY(TestUtil::put(g.savePath + "/.alicehub_quicksave/slot1.sav", QByteArray("QS-KEEP")));
        const QString oldestKept = backups.last();
        const Core::SaveResult rr = Core::restoreBackup(Paths::dataRoot(), 2, name, oldestKept);
        QVERIFY2(rr.ok, qPrintable(rr.error));
        QCOMPARE(TestUtil::slurp(g.savePath + "/slot.asd"), QByteArray("2"));
        QCOMPARE(TestUtil::slurp(g.savePath + "/.alicehub_quicksave/slot1.sav"), QByteArray("QS-KEEP"));

        // Delete a specific backup and reject traversal names.
        QString err;
        QVERIFY(!Core::deleteBackup(Paths::dataRoot(), 2, name, QStringLiteral("../Backups"), &err));
        const QStringList afterRestore = Core::listBackups(Paths::dataRoot(), 2, name);
        QVERIFY(!afterRestore.isEmpty());
        QVERIFY2(Core::deleteBackup(Paths::dataRoot(), 2, name, afterRestore.first(), &err), qPrintable(err));
        QCOMPARE(Core::listBackups(Paths::dataRoot(), 2, name).size(), afterRestore.size() - 1);
    }

    void webdavConflictsBridge()
    {
        const QString name = QStringLiteral("ConflictBridgeGame");
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, name)));
        const CoreGame g = Core::describe(Paths::dataRoot(), 2, name);
        QVERIFY(TestUtil::put(g.savePath + "/slot.asd", QByteArray("local-data")));
        QVERIFY(TestUtil::put(g.savePath + "/slot.conflict-20261216-120000.asd", QByteArray("cloud-data")));

        const QVariantMap emptyCfg;
        const auto list = Core::webdavListConflicts(Paths::dataRoot(), emptyCfg, 2, name);
        QCOMPARE(list.size(), 1);
        QCOMPARE(list.first().relPath, QStringLiteral("slot.asd"));
        QCOMPARE(list.first().conflictCopy, QStringLiteral("slot.conflict-20261216-120000.asd"));

        // Offline Keep Cloud replaces local with conflict copy, backs up local first, and removes .conflict-* file.
        QString err;
        QVERIFY2(Core::webdavResolveConflict(Paths::dataRoot(), emptyCfg, QString(), 2, name,
                                             QStringLiteral("slot.asd"), true, &err), qPrintable(err));
        QCOMPARE(TestUtil::slurp(g.savePath + "/slot.asd"), QByteArray("cloud-data"));
        QVERIFY(!QFileInfo::exists(g.savePath + "/slot.conflict-20261216-120000.asd"));
        QVERIFY(Core::webdavListConflicts(Paths::dataRoot(), emptyCfg, 2, name).isEmpty());
        QVERIFY(!Core::listBackups(Paths::dataRoot(), 2, name).isEmpty());
    }

    void instances()
    {
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Inst")));
        const QString name = Core::suggestInstance(Paths::dataRoot(), 2, "Inst");
        QVERIFY(!name.isEmpty());
        QVERIFY(name != "Inst");
        QCOMPARE(Core::copyInstance(Paths::dataRoot(), 2, "Inst", name), 0);
        QVERIFY(QFileInfo(TestUtil::gameDir(2, name) + "/Game.ain").isFile());
        QVERIFY(Core::describe(Paths::dataRoot(), 2, name).instanceId != Core::describe(Paths::dataRoot(), 2, "Inst").instanceId);
        QVERIFY(QFileInfo(TestUtil::gameDir(2, "Inst") + "/Game.ain").isFile());   // source untouched
        QCOMPARE(Core::copyInstance(Paths::dataRoot(), 2, "Inst", name), 2);   // name taken
        QCOMPARE(Core::deleteInstance(Paths::dataRoot(), 2, name, true), 0);
        QVERIFY(!QFileInfo::exists(TestUtil::gameDir(2, name)));
    }

    void perGameSettings()
    {
        const QString dir = TestUtil::gameDir(2, "Multi");
        QVERIFY(TestUtil::makeSystem4(dir, {"First.ain", "Second.ain"}));
        const QStringList entries = Core::bootEntries(dir);
        QVERIFY2(entries.size() == 2, qPrintable(entries.join(',')));
        QVERIFY(Core::setBootEntry(dir, entries.at(1)));
        QCOMPARE(Core::bootEntry(dir), entries.at(1));
        QVERIFY(Core::setEncoding(dir, 2));
        QCOMPARE(Core::encoding(dir), 2);
        QCOMPARE(Core::encodingCli(2), QString("gbk"));
        const QVariantMap st = Core::modsStatus(dir, 2);
        QVERIFY(st.value("supported").toBool());
        QCOMPARE(st.value("id").toString(), QString());
        QCOMPARE(st.value("kind").toInt(), 0);
        QVERIFY(!st.value("hasOnlineMods").toBool());
        QVERIFY(!st.value("hasUncensored").toBool());
        QVERIFY(!st.value("hasOnline").toBool());
        QVERIFY(st.value("stateOk").toBool());
        QVERIFY(!st.value("archive").toBool());
        QVERIFY(!st.value("translation").toBool());
        QVERIFY(!st.value("uncensored").toBool());
        QVERIFY(!Core::modsStatus(dir + "/missing", 2).value("supported").toBool());
        QVERIFY(!Core::modsStatus(dir, 99).value("supported").toBool());
    }

    void onlineCatalogAndConsent()
    {
        const auto cat = Core::onlineCatalog();
        QVERIFY(cat.size() > 100);
        QSet<QString> ids;
        for (const auto &c : cat) { QVERIFY(!c.id.isEmpty()); QVERIFY(!c.title.isEmpty()); ids.insert(c.id); }
        QCOMPARE(ids.size(), cat.size());
        // Without consent the core must refuse before touching the network.
        Core::setOnlineConsent(false);
        const auto r = Core::onlineInspect(cat.first().id, [] { return false; });
        QVERIFY(!r.ok);
        QCOMPARE(r.error, QString("Online features are disabled"));
        DownloadQueue q(nullptr);
        QVERIFY(q.catalog().size() == cat.size());
    }

    void officialStoreLinks()
    {
        // 1. Direct canonical slug lookups (StorePage flow)
        QString slug;
        const auto rance10 = Core::officialStoreLinks(QStringLiteral("rance10"), QString(), -1, QStringLiteral("zh"), &slug);
        QCOMPARE(slug, QStringLiteral("rance10"));
        QCOMPARE(rance10.size(), 4);
        QCOMPARE(rance10.first().store, QStringLiteral("dlsite"));
        QCOMPARE(rance10.first().lang, QStringLiteral("zh-Hans"));
        QCOMPARE(rance10.first().label, QStringLiteral("DLsite · 官方简体中文"));
        QCOMPARE(rance10.first().host, QStringLiteral("dlsite.com"));
        QVERIFY(rance10.first().url.startsWith(QStringLiteral("https://")));

        const auto dohna = Core::officialStoreLinks(QStringLiteral("dohnadohna"), QString(), -1, QStringLiteral("en"), &slug);
        QCOMPARE(slug, QStringLiteral("dohnadohna"));
        QCOMPARE(dohna.size(), 9);
        for (const auto &l : dohna) {
            QVERIFY(l.url.startsWith(QStringLiteral("https://")));
            QVERIFY(!l.host.isEmpty());
            QVERIFY(!l.host.startsWith(QStringLiteral("www."), Qt::CaseInsensitive));
            QVERIFY(!l.label.isEmpty());
        }

        // Japanese localization formatting
        QCOMPARE(Core::formatOfficialStoreLabel(QStringLiteral("dlsite"), QStringLiteral("zh-Hans"), QStringLiteral("ja")),
                 QStringLiteral("DLsite · 公式簡体字中国語"));
        QCOMPARE(Core::formatOfficialStoreLabel(QStringLiteral("fanza"), QStringLiteral("ja"), QStringLiteral("ja")),
                 QStringLiteral("FANZA / DMM・DL版"));
        QCOMPARE(Core::formatOfficialStoreLabel(QStringLiteral("alicesoft"), QStringLiteral("ja"), QStringLiteral("ja")),
                 QStringLiteral("アリスソフト公式サイト"));

        // 2. Alias resolution (escalayerreboot == escalayer_reboot)
        QString slugA, slugB;
        const auto escaA = Core::officialStoreLinks(QStringLiteral("escalayerreboot"), QString(), -1, QStringLiteral("en"), &slugA);
        const auto escaB = Core::officialStoreLinks(QStringLiteral("escalayer_reboot"), QString(), -1, QStringLiteral("en"), &slugB);
        QCOMPARE(slugA, QStringLiteral("escalayer_reboot"));
        QCOMPARE(slugB, QStringLiteral("escalayer_reboot"));
        QCOMPARE(escaA.size(), escaB.size());
        QVERIFY(escaA.size() > 2);
        for (qsizetype i = 0; i < escaA.size(); ++i) {
            QCOMPARE(escaA[i].store, escaB[i].store);
            QCOMPARE(escaA[i].lang, escaB[i].lang);
            QCOMPARE(escaA[i].url, escaB[i].url);
            QCOMPARE(escaA[i].host, escaB[i].host);
            QCOMPARE(escaA[i].label, escaB[i].label);
        }

        // 3. Installed game ID resolution ("xsystem4:Rance10" and custom folder with .alicehub-online-v1)
        const auto installedByName = Core::officialStoreLinks(QStringLiteral("xsystem4:Rance10"), QString(), 2, QStringLiteral("zh"), &slug);
        QCOMPARE(slug, QStringLiteral("rance10"));
        QCOMPARE(installedByName.size(), 4);

        const QString customDir = TestUtil::gameDir(2, QStringLiteral("CustomOfficialStoreGame"));
        QVERIFY(TestUtil::makeSystem4(customDir));
        QVERIFY(TestUtil::put(customDir + QStringLiteral("/.alicehub-online-v1"), QByteArray("rance10\n")));
        const auto installedByMarker = Core::officialStoreLinks(QStringLiteral("xsystem4:CustomOfficialStoreGame"), customDir, 2, QStringLiteral("zh"), &slug);
        QCOMPARE(slug, QStringLiteral("rance10"));
        QCOMPARE(installedByMarker.size(), 4);

        // 4. Unknown game falls back to AliceSoft official pages
        const auto fallback = Core::officialStoreLinks(QStringLiteral("nonexistent_custom_game_xyz"), QString(), -1, QStringLiteral("en"), &slug);
        QVERIFY(slug.isEmpty());
        QCOMPARE(fallback.size(), 2);
        QCOMPARE(fallback[0].store, QStringLiteral("dlsite_maker"));
        QCOMPARE(fallback[1].store, QStringLiteral("alicesoft"));

        // 5. GameTools QML bridge
        AppSettings s;
        s.setLanguage(QStringLiteral("zh"));
        GameTools tools(&s);
        const QVariantList qmlList = tools.officialStoreLinks(QStringLiteral("rance10"));
        QCOMPARE(qmlList.size(), 4);
        const QVariantMap first = qmlList.first().toMap();
        QCOMPARE(first.value(QStringLiteral("store")).toString(), QStringLiteral("dlsite"));
        QCOMPARE(first.value(QStringLiteral("lang")).toString(), QStringLiteral("zh-Hans"));
        QCOMPARE(first.value(QStringLiteral("label")).toString(), QStringLiteral("DLsite · 官方简体中文"));
        QCOMPARE(first.value(QStringLiteral("host")).toString(), QStringLiteral("dlsite.com"));
        QVERIFY(first.value(QStringLiteral("url")).toString().startsWith(QStringLiteral("https://")));
        const QVariantList enList = tools.officialStoreLinks(QStringLiteral("rance10"), QString(), -1, QStringLiteral("en"));
        QCOMPARE(enList.first().toMap().value(QStringLiteral("label")).toString(), QStringLiteral("DLsite · Simplified Chinese"));
        s.setLanguage(QStringLiteral("auto"));

        // 6. Every online catalog game resolves to valid HTTPS links
        for (const auto &c : Core::onlineCatalog()) {
            const auto links = Core::officialStoreLinks(c.id, QString(), -1, QStringLiteral("en"));
            QVERIFY2(!links.isEmpty(), qPrintable(c.id));
            for (const auto &l : links) {
                QVERIFY2(l.url.startsWith(QStringLiteral("https://")), qPrintable(l.url));
                QVERIFY(!l.host.isEmpty());
                QVERIFY(!l.label.isEmpty());
            }
        }
    }

    void downloadQueueRequiresConsent()
    {
        AppSettings s;
        s.setOnlineFeaturesEnabled(false);
        DownloadQueue q(&s);
        QVERIFY(!q.enqueue(Core::onlineCatalog().first().id).isEmpty());
        QVERIFY(q.tasks().isEmpty());
    }

    void allCgSavesRequiresConsent()
    {
        AppSettings s;
        s.setOnlineFeaturesEnabled(false);
        Core::setOnlineConsent(false);
        const Core::AllCgInfo info = Core::allCgLookup(Paths::dataRoot(), 2, QStringLiteral("dohnadohna"));
        QVERIFY(!info.available);
        QCOMPARE(info.error, QStringLiteral("Online features are disabled"));
        const Core::AllCgInstallResult res = Core::allCgInstall(Paths::dataRoot(), 2, QStringLiteral("dohnadohna"));
        QVERIFY(!res.ok);
        QCOMPARE(res.message, QStringLiteral("Online features are disabled"));

        SaveController sc(&s);
        sc.probeAllCgSaves(QStringLiteral("xsystem4"), QStringLiteral("dohnadohna"));
        QVERIFY(!sc.allCgAvailable());
        QVERIFY(!sc.allCgBusy());
        QSignalSpy done(&sc, &SaveController::finished);
        sc.installAllCgSaves(QStringLiteral("xsystem4"), QStringLiteral("dohnadohna"));
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.at(0).at(0).toString(), QStringLiteral("allCg"));
        QCOMPARE(done.at(0).at(1).toBool(), false);
        QVERIFY(!sc.allCgBusy());
    }

    void allCgSavesLocksInstance()
    {
        AppSettings s;
        EngineLauncher launcher(&s);
        const QString name = QStringLiteral("AllCgLockTest");
        const QString dir = TestUtil::gameDir(2, name);
        QVERIFY(TestUtil::makeSystem4(dir));
        const QString gamePath = Core::describe(Paths::dataRoot(), 2, name).path;
        QVERIFY(!gamePath.isEmpty());

        // Holding a save-mutation lock must prevent launching the game and reject concurrent All-CG imports.
        QVERIFY(launcher.acquireMutationLock(gamePath));
        QVERIFY(launcher.isLocked(gamePath));
        QVERIFY(!launcher.acquireMutationLock(gamePath));
        QCOMPARE(launcher.launch(2, name), QStringLiteral("Save operation in progress"));

        s.setOnlineFeaturesEnabled(true);
        Core::setOnlineConsent(true);
        SaveController sc(&s, &launcher);
        QSignalSpy done(&sc, &SaveController::finished);
        sc.installAllCgSaves(QStringLiteral("xsystem4"), name);
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.at(0).at(0).toString(), QStringLiteral("allCg"));
        QCOMPARE(done.at(0).at(1).toBool(), false);
        QCOMPARE(done.at(0).at(2).toString(), QStringLiteral("Close the running game first."));
        QVERIFY(!sc.allCgBusy());

        GameTools tools(&s, &launcher);
        QCOMPARE(tools.deleteInstance(2, name, false), QStringLiteral("Close the running game first."));
        QVERIFY(QFileInfo::exists(dir));
        QSignalSpy copied(&tools, &GameTools::instanceCopied);
        QVERIFY(!tools.copyInstance(2, name, name + QStringLiteral("Copy")));
        QCOMPARE(copied.count(), 1);
        QCOMPARE(copied.at(0).at(2).toBool(), false);
        QCOMPARE(copied.at(0).at(3).toString(), QStringLiteral("Close the running game first."));

        launcher.releaseMutationLock(gamePath);
        QVERIFY(!launcher.isLocked(gamePath));
        s.setOnlineFeaturesEnabled(false);
        Core::setOnlineConsent(false);
    }

    void webdavConfigAndSecrets()
    {
        QCOMPARE(Core::webdavNormalizeUrl("https://dav.example.com/remote.php/dav/"), QString("https://dav.example.com/remote.php/dav"));
        QVERIFY(Core::webdavNormalizeUrl("ftp://nope").isEmpty());
        // A legacy plaintext password is migrated out of webdav.json into the secret store.
        QVariantMap cfg{{"enabled", true}, {"serverUrl", "https://dav.example.com/dav"}, {"username", "me"}, {"remotePath", "/AliceHub/Saves"}};
        QVERIFY(Core::webdavSave(Paths::dataRoot(), cfg));
        QDir root(Paths::dataRoot());
        QString cfgFile;
        for (const QFileInfo &fi : root.entryInfoList({"*webdav*"}, QDir::Files | QDir::Hidden)) cfgFile = fi.absoluteFilePath();
        QVERIFY2(!cfgFile.isEmpty(), "webdav config file not found");
        QJsonObject o = QJsonDocument::fromJson(TestUtil::slurp(cfgFile)).object();
        QVERIFY(o.value("password").toString().isEmpty());
        o["password"] = "s3cret";
        QVERIFY(TestUtil::put(cfgFile, QJsonDocument(o).toJson()));
        SecretStore secrets;
        QVERIFY(!secrets.available());   // ALICEHUB_NO_KEYRING=1 -> session-only store
        WebDavController dav(&secrets);
        QVERIFY(dav.hasPassword());
        QCOMPARE(secrets.read(WebDavController::secretKey(dav.config())), QString("s3cret"));
        QVERIFY(!TestUtil::slurp(cfgFile).contains("s3cret"));
        QCOMPARE(dav.config().value("serverUrl").toString(), QString("https://dav.example.com/dav"));
        QVERIFY(!dav.save({{"serverUrl", "ftp://not-webdav"}}).isEmpty());
        QCOMPARE(dav.save({{"username", "you"}}), QString());
        QVERIFY(dav.hasPassword());   // secret follows the account key
        QVERIFY(!TestUtil::slurp(cfgFile).contains("s3cret"));

        // Multi-protocol URL normalization, validation, and SSH key secret isolation.
        QCOMPARE(Core::syncNormalizeUrl("smb", "192.168.1.10/Games/"), QString("smb://192.168.1.10/Games"));
        QVERIFY(Core::syncNormalizeUrl("smb", "smb://192.168.1.10").isEmpty()); // share required
        QCOMPARE(Core::syncNormalizeUrl("sftp", "nas.local:2222"), QString("sftp://nas.local:2222"));
        QCOMPARE(Core::syncNormalizeUrl("ftp", "ftpes://nas.local:2121/"), QString("ftpes://nas.local:2121"));
        QCOMPARE(Core::syncNormalizeUrl("ftp", "ftps://nas.local"), QString("ftps://nas.local"));
        QCOMPARE(Core::syncNormalizeUrl("nfs", "192.168.1.10/volume1/Games/"), QString("nfs://192.168.1.10/volume1/Games"));
        QVERIFY(Core::syncNormalizeUrl("nfs", "nfs://192.168.1.10").isEmpty()); // export required
        QVERIFY(Core::supportedSyncProtocols().contains("smb"));
        QVERIFY(Core::supportedSyncProtocols().contains("sftp"));
        QVERIFY(Core::supportedSyncProtocols().contains("ftp"));
        QVERIFY(Core::supportedSyncProtocols().contains("nfs"));
        QCOMPARE(dav.save({{"protocol", "sftp"}, {"serverUrl", "sftp://nas.local:2222"}, {"username", "alice"}}), QString());
        dav.setSshKey("-----BEGIN OPENSSH PRIVATE KEY-----\nTEST\n-----END OPENSSH PRIVATE KEY-----");
        QVERIFY(dav.hasSshKey());
        QVERIFY(!TestUtil::slurp(cfgFile).contains("OPENSSH PRIVATE KEY"));
        dav.setSshKey("");
        QVERIFY(!dav.hasSshKey());
    }

    void updateParsing()
    {
        const QByteArray rel = "{\"tag_name\":\"0123456789abcdef0123456789abcdef01234567\",\"published_at\":\"2026-01-02T03:04:05Z\", \"assets\":[{\"name\":\"AliceHub-x86_64.AppImage\",\"browser_download_url\":\"https://example.com/a.AppImage\",\"size\":1234}, {\"name\":\"AliceHub.zip\",\"browser_download_url\":\"https://example.com/a.zip\",\"size\":1}]}";
        const Core::Release r = Core::parseGithubRelease(rel, ".AppImage");
        QVERIFY(r.ok);
        QCOMPARE(r.tag, QString("0123456789abcdef0123456789abcdef01234567"));
        QCOMPARE(r.url, QString("https://example.com/a.AppImage"));
        QCOMPARE(r.size, quint64(1234));
        QVERIFY(!Core::parseGithubRelease("{\"tag_name\":\"v1.0\"}", ".AppImage").ok);
        QVERIFY(!Core::parseGithubRelease("not json", ".AppImage").ok);
        // Linux (desktop Flatpak) vs Steam Deck (SDL AppImage) assets after the rename.
        const QByteArray split = "{\"tag_name\":\"0123456789abcdef0123456789abcdef01234567\",\"assets\":["
            "{\"name\":\"AliceHub-0123456-steamdeck-x86_64.AppImage\",\"browser_download_url\":\"https://example.com/sd.AppImage\",\"size\":10},"
            "{\"name\":\"AliceHub-0123456-linux-x86_64.flatpak\",\"browser_download_url\":\"https://example.com/linux.flatpak\",\"size\":20},"
            "{\"name\":\"AliceHub-0123456-windows-x86_64.zip\",\"browser_download_url\":\"https://example.com/win.zip\",\"size\":30}]}";
        QCOMPARE(Core::parseGithubRelease(split, Core::linuxAssetSuffix()).url, QString("https://example.com/linux.flatpak"));
        QCOMPARE(Core::parseSteamDeckRelease(split).url, QString("https://example.com/sd.AppImage"));
        QCOMPARE(Core::parseSteamDeckRelease(split).size, quint64(10));
        // Releases from before the rename only carry AliceHub-<sha>-x86_64.AppImage: Steam Deck
        // falls back to it, the Linux desktop client must not pick it up.
        QCOMPARE(Core::parseSteamDeckRelease(rel).url, QString("https://example.com/a.AppImage"));
        QVERIFY(Core::parseGithubRelease(rel, Core::linuxAssetSuffix()).url.isEmpty());
        QVERIFY(Core::looksLikeHtml("  <!DOCTYPE html><html>"));
        QVERIFY(!Core::looksLikeHtml(QByteArray("flatpak\0", 8)));
        QVERIFY(Core::isBehind("{\"status\":\"behind\"}"));
        QVERIFY(!Core::isBehind("{\"status\":\"identical\"}"));
        QVERIFY(Core::validCommit("0123456789abcdef0123456789abcdef01234567"));
        QVERIFY(!Core::validCommit("unknown"));
        QVERIFY(Core::compareUrl("0123456789abcdef0123456789abcdef01234567", "89abcdef0123456789abcdef0123456789abcdef").startsWith("https://api.github.com/"));
    }
};

ALICEHUB_TEST_MAIN(TstCore)
#include "tst_core.moc"
