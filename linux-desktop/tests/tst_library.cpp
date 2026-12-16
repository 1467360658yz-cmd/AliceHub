#include "testutil.h"
#include "appsettings.h"
#include "covers.h"
#include "gamelibrary.h"
#include "paths.h"

class TstLibrary : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Alice no Yakata 3")));
        QVERIFY(TestUtil::makeSystem4(TestUtil::gameDir(2, "Beta Four")));
        QVERIFY(TestUtil::makeSystem35(TestUtil::gameDir(1, "Gamma ThreeFive")));
        QVERIFY(TestUtil::makeSystem3(TestUtil::gameDir(0, "Delta Three")));
        // Not games: hidden dirs and plain files under games/ are ignored by hub_library_scan.
        QVERIFY(TestUtil::put(TestUtil::root() + "/xsystem4/games/readme.txt", "x"));
    }
    void scan()
    {
        AppSettings s;
        GameLibrary lib(&s);
        QCOMPARE(lib.rowCount(), 4);
        const QVariantMap g = lib.find(0, "Delta Three");
        QCOMPARE(g.value("engine").toInt(), 0);
        QCOMPARE(QDir(g.value("path").toString()).canonicalPath(), QDir(TestUtil::gameDir(0, "Delta Three")).canonicalPath());
        QVERIFY2(g.value("savePath").toString().endsWith("/system3/saves/Delta Three"), qPrintable(g.value("savePath").toString()));
        QVERIFY(!g.value("gameId").toString().isEmpty());
        QCOMPARE(lib.find(1, "Gamma ThreeFive").value("engine").toInt(), 1);
    }
    void proxyFilters()
    {
        AppSettings s;
        GameLibrary lib(&s);
        LibraryProxy view(&lib);
        QCOMPARE(view.rowCount(), 4);
        view.setFilterText("gamma");
        QCOMPARE(view.rowCount(), 1);
        QCOMPARE(view.get(0).value("name").toString(), QString("Gamma ThreeFive"));
        view.setFilterText({});
        view.setCategory("system4");
        QCOMPARE(view.rowCount(), 2);
        view.setCategory("favorites");
        QCOMPARE(view.rowCount(), 0);
        s.toggleFavorite(GameLibrary::titleKey(lib.entry(0)));
        QCOMPARE(view.rowCount(), 1);
        view.setCategory("all");
        view.setSortMode("engine");
        QCOMPARE(view.get(0).value("engine").toInt(), 2);
        QCOMPARE(view.get(3).value("engine").toInt(), 0);
    }
    void symlinkedGameIsLinked()
    {
        QTemporaryDir ext;
        QVERIFY(TestUtil::makeSystem3(ext.path() + "/Linked One"));
        QVERIFY(QFile::link(ext.path() + "/Linked One", TestUtil::gameDir(0, "Linked One")));
        AppSettings s;
        GameLibrary lib(&s);
        QVERIFY(lib.find(0, "Linked One").value("linked").toBool());
        QFile::remove(TestUtil::gameDir(0, "Linked One"));
    }
    void covers()
    {
        QCOMPARE(Covers::normalizeKey("Alice no Yakata 3"), QString("alicenoyakata3"));
        QCOMPARE(Covers::normalizeKey("Rance-01!"), QString("rance01"));
        QCOMPARE(Covers::normalizeKey(QString::fromUtf8("鬼畜王ランス")), QString::fromUtf8("鬼畜王ランス"));
        QVERIFY(Covers::builtinCount() > 100);
        const QString url = Covers::url({}, {"Alice no Yakata 3"});
        QVERIFY2(url.startsWith("qrc:/artwork/"), qPrintable(url));
        QVERIFY(QFile::exists(url.mid(3)));
        QVERIFY(Covers::url({}, {"definitely not a known game"}).isEmpty());
        // A cover inside the game folder wins over the built-in artwork.
        QVERIFY(TestUtil::put(TestUtil::gameDir(2, "Alice no Yakata 3") + "/.alicehub-cover.png", "png"));
        QVERIFY(Covers::url(TestUtil::gameDir(2, "Alice no Yakata 3"), {"Alice no Yakata 3"}).startsWith("file://"));
        AppSettings s;
        GameLibrary lib(&s);
        QVERIFY(lib.find(2, "Alice no Yakata 3").value("cover").toString().startsWith("file://"));
    }
    void asyncRescanAndWatcherDebounce()
    {
        AppSettings s;
        GameLibrary lib(&s, nullptr, /*asyncInitialScan=*/true);
        QTRY_COMPARE_WITH_TIMEOUT(lib.rowCount(), 4, 3000);

        QSignalSpy resets(&lib, &QAbstractItemModel::modelReset);
        const QString extra1 = TestUtil::gameDir(2, "Zeta Async One");
        const QString extra2 = TestUtil::gameDir(2, "Zeta Async Two");
        QVERIFY(TestUtil::makeSystem4(extra1));
        QVERIFY(TestUtil::makeSystem4(extra2));

        QTRY_COMPARE_WITH_TIMEOUT(lib.rowCount(), 6, 3000);
        QVERIFY2(resets.count() <= 2, qPrintable(QString::number(resets.count())));

        QVERIFY(QDir(extra1).removeRecursively());
        QVERIFY(QDir(extra2).removeRecursively());
        lib.rescan();
        QTRY_COMPARE_WITH_TIMEOUT(lib.rowCount(), 4, 3000);
    }
};

ALICEHUB_TEST_MAIN(TstLibrary)
#include "tst_library.moc"
