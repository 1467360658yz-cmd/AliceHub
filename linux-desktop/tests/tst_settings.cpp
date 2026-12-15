#include "testutil.h"
#include "appsettings.h"
#include "paths.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

class TstSettings : public QObject
{
    Q_OBJECT
    QJsonObject onDisk()
    {
        return QJsonDocument::fromJson(TestUtil::slurp(Paths::settingsFile())).object();
    }
    bool writeDisk(const QJsonObject &o) { return TestUtil::put(Paths::settingsFile(), QJsonDocument(o).toJson()); }
private slots:
    void rootComesFromCore()
    {
        QCOMPARE(QDir(Paths::dataRoot()).canonicalPath(), QDir(TestUtil::root()).canonicalPath());
    }
    void defaults()
    {
        QFile::remove(Paths::settingsFile());
        AppSettings s;
        QCOMPARE(s.language(), QString("auto"));
        QCOMPARE(s.targetFps(), 60);
        QVERIFY(s.shaderCacheEnabled());
        QVERIFY(!s.onlineFeaturesEnabled());
        QVERIFY(!s.devFullLog());
        QVERIFY(!s.devSdlVerbose());
        QVERIFY(!s.devGlesDebug());
        QVERIFY(!s.devResumeTrace());
        QVERIFY(!s.devSys4Echo());
        QCOMPARE(s.devSys35LogLevel(), 0);
        QVERIFY(!s.devForceRgbaFbo());
        QCOMPARE(s.devSys4SaveFormat(), QString("rsm"));
        QVERIFY(s.devExtraArgs().isEmpty());
    }
    void targetFpsNormalization()
    {
        QCOMPARE(AppSettings::normalizeFps(0), 0);
        QCOMPARE(AppSettings::normalizeFps(30), 30);
        QCOMPARE(AppSettings::normalizeFps(60), 60);
        QCOMPARE(AppSettings::normalizeFps(90), 90);
        QCOMPARE(AppSettings::normalizeFps(120), 120);
        QCOMPARE(AppSettings::normalizeFps(144), 144);
        QCOMPARE(AppSettings::normalizeFps(75), 60);
        QCOMPARE(AppSettings::normalizeFps(-1), 60);
    }
    void developerSettingsRoundTripAndReset()
    {
        QFile::remove(Paths::settingsFile());
        {
            AppSettings s;
            s.setTargetFps(144);
            s.setLanguage("en");
            s.setDevFullLog(true);
            s.setDevSdlVerbose(true);
            s.setDevGlesDebug(true);
            s.setDevResumeTrace(true);
            s.setDevSys4Echo(true);
            s.setDevSys35LogLevel(99);
            s.setDevForceRgbaFbo(true);
            s.setDevSys4SaveFormat("JSON");
            s.setDevExtraArgs("  --foo \"bar baz\"  ");
        }
        AppSettings r;
        QCOMPARE(r.targetFps(), 144);
        QCOMPARE(r.language(), QString("en"));
        QVERIFY(r.devFullLog());
        QVERIFY(r.devSdlVerbose());
        QVERIFY(r.devGlesDebug());
        QVERIFY(r.devResumeTrace());
        QVERIFY(r.devSys4Echo());
        QCOMPARE(r.devSys35LogLevel(), 5);
        QVERIFY(r.devForceRgbaFbo());
        QCOMPARE(r.devSys4SaveFormat(), QString("json"));
        QCOMPARE(r.devExtraArgs(), QString("--foo \"bar baz\""));

        r.resetDeveloperSettings();
        AppSettings after;
        QCOMPARE(after.targetFps(), 144);
        QCOMPARE(after.language(), QString("en"));
        QVERIFY(!after.devFullLog());
        QVERIFY(!after.devSdlVerbose());
        QVERIFY(!after.devGlesDebug());
        QVERIFY(!after.devResumeTrace());
        QVERIFY(!after.devSys4Echo());
        QCOMPARE(after.devSys35LogLevel(), 0);
        QVERIFY(!after.devForceRgbaFbo());
        QCOMPARE(after.devSys4SaveFormat(), QString("rsm"));
        QVERIFY(after.devExtraArgs().isEmpty());
    }
    void roundTrip()
    {
        QFile::remove(Paths::settingsFile());
        {
            AppSettings s;
            s.setLanguage("ja"); s.setFullscreen(true); s.setTargetFps(120); s.setVsyncMode("off");
            s.setAudioDriver("pipewire"); s.setOnlineFeaturesEnabled(true); s.setShaderCacheEnabled(false); s.toggleFavorite("custom:xsystem4/A");
        }
        AppSettings r;
        QCOMPARE(r.language(), QString("ja"));
        QVERIFY(r.fullscreen());
        QCOMPARE(r.targetFps(), 120);
        QCOMPARE(r.vsyncMode(), QString("off"));
        QCOMPARE(r.audioDriver(), QString("pipewire"));
        QVERIFY(r.onlineFeaturesEnabled());
        QVERIFY(!r.shaderCacheEnabled());
        QVERIFY(r.isFavorite("custom:xsystem4/A"));
        r.toggleFavorite("custom:xsystem4/A");
        QVERIFY(!AppSettings().isFavorite("custom:xsystem4/A"));
    }
    void preservesUnknownKeys()
    {
        // Keys written by the Windows client (or a newer Linux build) must survive our save().
        QVERIFY(writeDisk(QJsonObject{{"Language", "zh"}, {"WindowsOnlyKey", 42},
                                      {"Nested", QJsonObject{{"a", 1}, {"b", "two"}}}, {"GamepadProfiles", QJsonArray{1, 2, 3}}}));
        AppSettings s;
        QCOMPARE(s.language(), QString("zh"));
        s.setFullscreen(true);
        const QJsonObject o = onDisk();
        QCOMPARE(o.value("WindowsOnlyKey").toInt(), 42);
        QCOMPARE(o.value("Nested").toObject().value("b").toString(), QString("two"));
        QCOMPARE(o.value("GamepadProfiles").toArray().size(), 3);
        QCOMPARE(o.value("Fullscreen").toBool(), true);
        QCOMPARE(o.value("Language").toString(), QString("zh"));
    }
    void preservesKeysWrittenAfterLoad()
    {
        QVERIFY(writeDisk(QJsonObject{{"Language", "en"}}));
        AppSettings s;
        QJsonObject o = onDisk();
        o["AddedByOtherClient"] = "yes";
        QVERIFY(writeDisk(o));
        s.setTheme("dark");
        const QJsonObject after = onDisk();
        QCOMPARE(after.value("AddedByOtherClient").toString(), QString("yes"));
        QCOMPARE(after.value("Theme").toString(), QString("dark"));
    }
    void survivesCorruptFile()
    {
        QVERIFY(TestUtil::put(Paths::settingsFile(), "{not json"));
        AppSettings s;
        QCOMPARE(s.language(), QString("auto"));
        s.setTargetFps(30);
        QCOMPARE(onDisk().value("TargetFps").toInt(), 30);
    }
};

ALICEHUB_TEST_MAIN(TstSettings)
#include "tst_settings.moc"
