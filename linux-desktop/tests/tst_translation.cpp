// Live translation: endpoint validation, settings schema, the AF_UNIX socket protocol (driven by
// the real engine-side client in cmake/windows/game_translation.h), cache and subtitle overlay data.
// An in-process HTTP server plays the OpenAI-compatible endpoint.
#include "testutil.h"
#include "paths.h"
#include "runtimecontrol.h"
#include "secretstore.h"
#include "translation.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>

class FakeLlm : public QObject
{
public:
    FakeLlm()
    {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                auto buf = std::make_shared<QByteArray>();
                connect(s, &QTcpSocket::readyRead, s, [this, s, buf] {
                    *buf += s->readAll();
                    const int split = buf->indexOf("\r\n\r\n");
                    if (split < 0) return;
                    const QByteArray head = buf->left(split).toLower();
                    const int cl = head.indexOf("content-length:");
                    const int len = cl < 0 ? 0 : head.mid(cl + 15, head.indexOf("\r\n", cl) - cl - 15).trimmed().toInt();
                    if (buf->size() < split + 4 + len) return;
                    const QJsonObject body = QJsonDocument::fromJson(buf->mid(split + 4, len)).object();
                    auth = QString::fromUtf8(buf->left(split)).section(QStringLiteral("authorization: "), 1, 1, QString::SectionCaseInsensitiveSeps).section("\r\n", 0, 0);
                    bodies << body;
                    const QJsonArray msgs = body.value("messages").toArray();
                    const QString last = msgs.last().toObject().value("content").toString();
                    const QByteArray out = QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{{"message",
                        QJsonObject{{"role", "assistant"}, {"content", prefix + last}}}}}}}).toJson(QJsonDocument::Compact);
                    s->write("HTTP/1.1 " + QByteArray(fail ? "500 Oops" : "200 OK") + "\r\nContent-Type: application/json\r\nContent-Length: " +
                             QByteArray::number(out.size()) + "\r\nConnection: close\r\n\r\n" + out);
                    s->disconnectFromHost();
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1/v1").arg(server.serverPort()); }
    QTcpServer server;
    QList<QJsonObject> bodies;
    QString prefix = QStringLiteral("译:"), auth;
    bool fail = false;
};

class TstTranslation : public QObject
{
    Q_OBJECT
    static bool waitFor(const std::function<bool()> &c, int ms = 5000)
    {
        QElapsedTimer t; t.start();
        while (!c() && t.elapsed() < ms) QTest::qWait(10);
        return c();
    }
    // Runs the engine-side client asynchronously so the session can answer on this event loop.
    static QString engineRequest(TranslationSession *s, char kind, const QString &text)
    {
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("ALICEHUB_TRANSLATION_PIPE", s->socketPath());
        env.insert("ALICEHUB_TRANSLATION_MODE", s->modeName());
        env.insert("ALICEHUB_TRANSLATION_TIMEOUT", "5");
        p.setProcessEnvironment(env);
        p.start(QStringLiteral(ALICEHUB_TRANSLATION_PROBE), {QString(QChar(kind)), text});
        if (!p.waitForStarted(3000)) return "<start failed>";
        QElapsedTimer t; t.start();
        while (p.state() != QProcess::NotRunning && t.elapsed() < 10000) QTest::qWait(10);
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    }
private slots:
    void endpointValidation()
    {
        QString e;
        QCOMPARE(TranslationManager::endpointUrl("https://api.deepseek.com/v1", &e), QString("https://api.deepseek.com/v1/chat/completions"));
        QCOMPARE(TranslationManager::endpointUrl("https://x.test/v1/chat/completions/", &e), QString("https://x.test/v1/chat/completions"));
        QCOMPARE(TranslationManager::endpointUrl("http://127.0.0.1:8080", &e), QString("http://127.0.0.1:8080/chat/completions"));
        for (const char *bad : {"http://example.com/v1", "https://user:pw@x.test", "https://x.test/v1?key=1", "ftp://x", "not a url"}) {
            e.clear();
            QVERIFY2(TranslationManager::endpointUrl(bad, &e).isEmpty(), bad);
            QVERIFY(!e.isEmpty());
        }
    }

    void providerPresetsMatchAndroid()
    {
        SecretStore secrets;
        TranslationManager m(&secrets);
        const QVariantList presets = m.providerPresets();
        QCOMPARE(presets.size(), 15);
        QCOMPARE(presets.first().toMap().value("id").toString(), QString("deepseek"));
        QCOMPARE(presets.first().toMap().value("endpoint").toString(), QString("https://api.deepseek.com/v1"));
        QCOMPARE(presets.first().toMap().value("model").toString(), QString("deepseek-flash"));
        QCOMPARE(presets.at(13).toMap().value("id").toString(), QString("sakura"));
        QCOMPARE(presets.at(13).toMap().value("requiresApiKey").toBool(), false);
        QCOMPARE(presets.at(14).toMap().value("id").toString(), QString("ollama"));
        QCOMPARE(presets.at(14).toMap().value("endpoint").toString(), QString("http://127.0.0.1:11434/v1"));
        QCOMPARE(presets.at(14).toMap().value("model").toString(), QString("qwen3.5:9b"));
        QCOMPARE(presets.at(14).toMap().value("requiresApiKey").toBool(), false);

        m.applyPreset("ollama");
        QCOMPARE(m.endpoint(), QString("http://127.0.0.1:11434/v1"));
        QCOMPARE(m.model(), QString("qwen3.5:9b"));
        m.applyPreset("deepseek");
        QCOMPARE(m.endpoint(), QString("https://api.deepseek.com/v1"));
        QCOMPARE(m.model(), QString("deepseek-flash"));
    }

    void settingsUseWindowsSchema()
    {
        SecretStore secrets;
        {
            TranslationManager m(&secrets);
            QCOMPARE(m.temperature(), 0.2);
            QCOMPARE(m.prefetchCount(), 16);
            QCOMPARE(m.transparentSubtitle(), false);
            m.setModel("gpt-test");
            m.setTimeoutSeconds(999);                        // clamped 5..60
            m.setOpacity(5);                                 // clamped 20..100
            m.setTemperature(0.45);
            m.setPrefetchCount(99);                          // clamped 0..32
            m.setTransparentSubtitle(true);
            m.setGameConfig("local:xsystem4:Rance10", {{"mode", 2}, {"target", "English"}, {"glossary", "ランス=Rance"}});
        }
        QFile f(TranslationManager(&secrets).settingsPath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(o.value("Model").toString(), QString("gpt-test"));
        QCOMPARE(o.value("TimeoutSeconds").toInt(), 60);
        QCOMPARE(o.value("Opacity").toInt(), 20);
        QCOMPARE(o.value("Temperature").toDouble(), 0.45);
        QCOMPARE(o.value("PrefetchCount").toInt(), 32);
        QCOMPARE(o.value("TransparentSubtitle").toBool(), true);
        const QJsonObject g = o.value("Games").toObject().value("local:xsystem4:Rance10").toObject();
        QCOMPARE(g.value("Mode").toInt(), 2);
        QCOMPARE(g.value("Target").toString(), QString("English"));
        TranslationManager again(&secrets);
        QCOMPARE(again.gameConfig("local:xsystem4:Rance10").value("glossary").toString(), QString("ランス=Rance"));
        QCOMPARE(again.model(), QString("gpt-test"));
        QCOMPARE(again.temperature(), 0.45);
        QCOMPARE(again.prefetchCount(), 32);
        QCOMPARE(again.transparentSubtitle(), true);
        QVERIFY(again.startSession("local:xsystem4:Other", "Other") == nullptr);   // mode 0 -> no socket
    }

    void connectionTest()
    {
        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setApiKey("sk-test-123");
        QVERIFY(m.hasApiKey());
        QSignalSpy spy(&m, &TranslationManager::testChanged);
        m.test();
        QVERIFY(waitFor([&] { return !m.testing(); }));
        QCOMPARE(m.testResult(), QString("✓ 译:こんにちは。"));
        QCOMPARE(llm.auth, QString("Bearer sk-test-123"));
        llm.fail = true;
        m.test();
        QVERIFY(waitFor([&] { return !m.testing(); }));
        QVERIFY(m.testResult().startsWith("✗"));
    }

    void injectThroughEngineClient()
    {
        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.clearCache();
        m.setGameConfig("local:xsystem4:Rance10", {{"mode", 2}, {"target", "English"}, {"glossary", "ランス=Rance"}, {"instructions", "casual"}});
        TranslationSession *s = m.startSession("local:xsystem4:Rance10", "Rance X");
        QVERIFY(s);
        QVERIFY(QFileInfo(s->socketPath()).fileName().contains(QRegularExpression("^AliceHub-translation-[0-9a-f]{32}\\.sock$")));
        QVERIFY(s->socketPath().startsWith(Runtime::ipcRoot()));
        QCOMPARE(s->modeName(), QString("inject"));

        QCOMPARE(engineRequest(s, 'C', "がはは"), QString("<none>"));            // not cached yet: cache-only misses
        QCOMPARE(engineRequest(s, 'I', "がはは、グッドだ！"), QString("译:がはは、グッドだ！"));
        const QJsonObject body = llm.bodies.last();
        QCOMPARE(body.value("temperature").toDouble(), m.temperature());
        QVERIFY(body.value("messages").toArray().first().toObject().value("content").toString().contains("ランス=Rance"));
        QVERIFY(body.value("messages").toArray().first().toObject().value("content").toString().contains("English"));
        const int calls = llm.bodies.size();
        QCOMPARE(engineRequest(s, 'I', "がはは、グッドだ！"), QString("译:がはは、グッドだ！"));   // served from cache
        QCOMPARE(llm.bodies.size(), calls);
        QCOMPARE(engineRequest(s, 'C', "がはは、グッドだ！"), QString("译:がはは、グッドだ！"));
        QVERIFY(m.cacheBytes() > 0);
        QVERIFY(QDir(m.cacheRoot()).entryList(QDir::Files).size() >= 1);

        QCOMPARE(engineRequest(s, 'I', "二行目"), QString("译:二行目"));             // history is sent as context
        QVERIFY(llm.bodies.last().value("messages").toArray().size() >= 4);

        llm.fail = true;
        QCOMPARE(engineRequest(s, 'I', "失敗する行"), QString("<none>"));            // endpoint failure -> original text
        m.clearCache();
        QCOMPARE(m.cacheBytes(), 0);
        const QString path = s->socketPath();
        m.endSession(s);
        QVERIFY(waitFor([&] { return !QFileInfo::exists(path); }));
    }

    void subtitlesThroughEngineClient()
    {
        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setGameConfig("local:xsystem35:Kichikuou", {{"mode", 1}});
        TranslationSession *s = m.startSession("local:xsystem35:Kichikuou", "鬼畜王ランス");
        QVERIFY(s);
        QCOMPARE(s->modeName(), QString("subtitles"));
        QSignalSpy sub(s, &TranslationSession::subtitle);
        QCOMPARE(engineRequest(s, 'S', "リーザス城へ行こう"), QString("<none>"));    // 'S' never gets a reply
        QVERIFY(waitFor([&] { return s->lastText() == "译:リーザス城へ行こう"; }));
        QVERIFY(sub.count() >= 1);
        const QVariantList list = m.subtitles();
        QCOMPARE(list.size(), 1);
        QCOMPARE(list.first().toMap().value("source").toString(), QString("リーザス城へ行こう"));
        QCOMPARE(list.first().toMap().value("text").toString(), QString("译:リーザス城へ行こう"));

        m.setSubtitlePaused("local:xsystem35:Kichikuou", true);
        QVERIFY(s->paused());
        const int before = llm.bodies.size();
        engineRequest(s, 'S', "一時停止中");
        QTest::qWait(200);
        QCOMPARE(llm.bodies.size(), before);                                      // paused: nothing translated
        m.setSubtitlePaused("local:xsystem35:Kichikuou", false);

        llm.prefix = "新:";
        m.retranslate("local:xsystem35:Kichikuou");                               // bypasses the cache
        QVERIFY(waitFor([&] { return s->lastText().startsWith("新:"); }));
        m.endSession(s);
    }

    void rejectsOversizedFrames()
    {
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setGameConfig("g", {{"mode", 2}});
        TranslationSession *s = m.startSession("g", "g");
        QVERIFY(s);
        QLocalSocket sock;
        sock.connectToServer(s->socketPath());
        QVERIFY(sock.waitForConnected(1000));
        const quint32 huge = 1u << 30;
        sock.write(reinterpret_cast<const char *>(&huge), 4);
        sock.write("I");
        sock.flush();
        QVERIFY(waitFor([&] { return sock.state() == QLocalSocket::UnconnectedState; }));
        m.endSession(s);
    }

    void prefetchBatchThroughEngineClient()
    {
        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel("prefetch-model");
        m.setPrefetchCount(16);
        m.clearCache();
        m.setGameConfig("local:xsystem4:PrefetchTest", {{"mode", 2}, {"target", "简体中文"}});
        TranslationSession *s = m.startSession("local:xsystem4:PrefetchTest", "Prefetch");
        QVERIFY(s);

        const QString sep = QString(QChar(0x1e));
        const QString batch = QStringLiteral("先読み一行目") + sep + QStringLiteral("先読み二行目") + sep + QStringLiteral("先読み三行目");
        QCOMPARE(engineRequest(s, 'P', batch), QString("<none>"));                 // 'P' is fire-and-forget
        QVERIFY(waitFor([&] { return llm.bodies.size() == 3; }));
        // Subsequent cache-only ('C') lookups hit memory cache immediately without calling the LLM again.
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み一行目")), QStringLiteral("译:先読み一行目"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み二行目")), QStringLiteral("译:先読み二行目"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み三行目")), QStringLiteral("译:先読み三行目"));
        QCOMPARE(llm.bodies.size(), 3);

        // Already-cached lines in a subsequent prefetch batch are skipped.
        QCOMPARE(engineRequest(s, 'P', QStringLiteral("先読み一行目") + sep + QStringLiteral("先読み四行目")), QString("<none>"));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 4; }));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み四行目")), QStringLiteral("译:先読み四行目"));

        // Respects prefetchCount limit (2) and disabled (0).
        m.setPrefetchCount(2);
        QCOMPARE(engineRequest(s, 'P', QStringLiteral("制限A") + sep + QStringLiteral("制限B") + sep + QStringLiteral("制限C")), QString("<none>"));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 6; }));
        QTest::qWait(150);
        QCOMPARE(llm.bodies.size(), 6);
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("制限A")), QStringLiteral("译:制限A"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("制限B")), QStringLiteral("译:制限B"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("制限C")), QString("<none>"));

        m.setPrefetchCount(0);
        QCOMPARE(engineRequest(s, 'P', QStringLiteral("無効行")), QString("<none>"));
        QTest::qWait(150);
        QCOMPARE(llm.bodies.size(), 6);
        m.endSession(s);
    }
};

ALICEHUB_TEST_MAIN(TstTranslation)
#include "tst_translation.moc"
