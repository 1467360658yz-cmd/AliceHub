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
                    const bool hasThinkingHint = body.contains("reasoning_effort") || body.contains("enable_thinking") || body.contains("thinking");
                    QByteArray statusLine = "200 OK";
                    QString content;
                    if (fail) {
                        statusLine = "500 Oops";
                        content = prefix + last;
                    } else if (rejectThinkingHint && hasThinkingHint) {
                        statusLine = rejectThinkingStatus == 422 ? "422 Unprocessable Entity" : "400 Bad Request";
                        content = QStringLiteral("unsupported hint");
                    } else if (last.startsWith(QLatin1String("[1] "))) {
                        QStringList outLines;
                        const QStringList inLines = last.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
                        for (int i = 0; i < inLines.size(); ++i) {
                            if (dropSecondBatchItem && i == 1) continue;
                            const QString &ln = inLines.at(i);
                            const qsizetype close = ln.indexOf(QLatin1Char(']'));
                            if (ln.startsWith(QLatin1Char('[')) && close > 1) {
                                outLines << (ln.left(close + 1) + QLatin1Char(' ') + prefix + ln.mid(close + 1).trimmed());
                            } else {
                                outLines << (prefix + ln);
                            }
                        }
                        content = outLines.join(QLatin1Char('\n'));
                    } else {
                        content = prefix + last;
                    }
                    const QByteArray out = QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{{"message",
                        QJsonObject{{"role", "assistant"}, {"content", content}}}}}}}).toJson(QJsonDocument::Compact);
                    const QByteArray response = "HTTP/1.1 " + statusLine + "\r\nContent-Type: application/json\r\nContent-Length: " +
                                                QByteArray::number(out.size()) + "\r\nConnection: close\r\n\r\n" + out;
                    if (holdReplies) {
                        held.append(qMakePair(QPointer<QTcpSocket>(s), response));
                    } else {
                        s->write(response);
                        s->disconnectFromHost();
                    }
                });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            }
        });
    }
    void releaseHeld()
    {
        holdReplies = false;
        const auto pending = std::move(held);
        held.clear();
        for (const auto &entry : pending) {
            if (entry.first) {
                entry.first->write(entry.second);
                entry.first->disconnectFromHost();
            }
        }
    }
    QString url() const { return QStringLiteral("http://127.0.0.1:%1/v1").arg(server.serverPort()); }
    QTcpServer server;
    QList<QJsonObject> bodies;
    QList<QPair<QPointer<QTcpSocket>, QByteArray>> held;
    QString prefix = QStringLiteral("译:"), auth;
    bool fail = false;
    bool rejectThinkingHint = false;
    int rejectThinkingStatus = 400;
    bool dropSecondBatchItem = false;
    bool holdReplies = false;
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

        // Seed conversation history so we verify prefetch sends empty history (messages.size() == 2).
        QCOMPARE(engineRequest(s, 'I', QStringLiteral("履歴台詞")), QStringLiteral("译:履歴台詞"));
        QCOMPARE(llm.bodies.size(), 1);

        const QString sep = QString(QChar(0x1e));
        const QString batch = QStringLiteral("先読み一行目") + sep + QStringLiteral("先読み二行目") + sep + QStringLiteral("先読み三行目");
        QCOMPARE(engineRequest(s, 'P', batch), QString("<none>"));                 // 'P' is fire-and-forget
        // All 3 lines are coalesced into 1 batched HTTP POST with empty history.
        QVERIFY(waitFor([&] { return llm.bodies.size() == 2; }));
        QTest::qWait(100);
        QCOMPARE(llm.bodies.size(), 2);
        QCOMPARE(llm.bodies.last().value("messages").toArray().size(), 2);
        // Subsequent cache-only ('C') lookups hit memory cache immediately without calling the LLM again.
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み一行目")), QStringLiteral("译:先読み一行目"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み二行目")), QStringLiteral("译:先読み二行目"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み三行目")), QStringLiteral("译:先読み三行目"));
        QCOMPARE(llm.bodies.size(), 2);

        // Already-cached lines in a subsequent prefetch batch are skipped; single uncached line uses empty history.
        QCOMPARE(engineRequest(s, 'P', QStringLiteral("先読み一行目") + sep + QStringLiteral("先読み四行目")), QString("<none>"));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 3; }));
        QCOMPARE(llm.bodies.last().value("messages").toArray().size(), 2);
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("先読み四行目")), QStringLiteral("译:先読み四行目"));

        // Respects prefetchCount limit (2 -> 1 batched POST for 制限A/制限B) and disabled (0).
        m.setPrefetchCount(2);
        QCOMPARE(engineRequest(s, 'P', QStringLiteral("制限A") + sep + QStringLiteral("制限B") + sep + QStringLiteral("制限C")), QString("<none>"));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 4; }));
        QTest::qWait(150);
        QCOMPARE(llm.bodies.size(), 4);
        QCOMPARE(llm.bodies.last().value("messages").toArray().size(), 2);
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("制限A")), QStringLiteral("译:制限A"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("制限B")), QStringLiteral("译:制限B"));
        QCOMPARE(engineRequest(s, 'C', QStringLiteral("制限C")), QString("<none>"));

        m.setPrefetchCount(0);
        QCOMPARE(engineRequest(s, 'P', QStringLiteral("無効行")), QString("<none>"));
        QTest::qWait(150);
        QCOMPARE(llm.bodies.size(), 4);
        m.endSession(s);
    }

    void secretStoreCachesSessionValues()
    {
        SecretStore secrets;
        const QString key = QStringLiteral("translation:https://api.example.test/v1");
        QVERIFY(!secrets.hasSessionEntry(key));
        secrets.write(key, QStringLiteral("sk-cached-1"));
        QVERIFY(secrets.hasSessionEntry(key));
        QSignalSpy spy(&secrets, &SecretStore::changed);
        QCOMPARE(secrets.read(key), QStringLiteral("sk-cached-1"));
        QCOMPARE(secrets.read(key), QStringLiteral("sk-cached-1"));
        // Session cache hits return directly without emitting changed() or hitting D-Bus.
        QCOMPARE(spy.count(), 0);
        secrets.write(key, QStringLiteral("sk-cached-2"));
        QCOMPARE(secrets.read(key), QStringLiteral("sk-cached-2"));
        QVERIFY(secrets.hasSessionEntry(key));
        secrets.remove(key);
        QVERIFY(!secrets.hasSessionEntry(key));
        QCOMPARE(secrets.read(key), QString());
    }

    void fastThinkingHintsAndHttpFallback()
    {
        QJsonObject geminiBody;
        QVERIFY(TranslationManager::applyFastThinkingHint(
            geminiBody, QStringLiteral("https://generativelanguage.googleapis.com/v1beta/openai"), QStringLiteral("gemini-3.8-flash")));
        QCOMPARE(geminiBody.value("reasoning_effort").toString(), QStringLiteral("none"));

        QJsonObject openRouterBody;
        QVERIFY(TranslationManager::applyFastThinkingHint(
            openRouterBody, QStringLiteral("https://openrouter.ai/api/v1"), QStringLiteral("google/gemini-2.5-flash")));
        QCOMPARE(openRouterBody.value("reasoning_effort").toString(), QStringLiteral("none"));

        QJsonObject qwenBody;
        QVERIFY(TranslationManager::applyFastThinkingHint(
            qwenBody, QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1"), QStringLiteral("qwen3.8-flash")));
        QCOMPARE(qwenBody.value("enable_thinking").toBool(true), false);

        QJsonObject siliconBody;
        QVERIFY(TranslationManager::applyFastThinkingHint(
            siliconBody, QStringLiteral("https://api.siliconflow.cn/v1"), QStringLiteral("Qwen/Qwen3.8-27B")));
        QCOMPARE(siliconBody.value("enable_thinking").toBool(true), false);

        QJsonObject glmBody;
        QVERIFY(TranslationManager::applyFastThinkingHint(
            glmBody, QStringLiteral("https://open.bigmodel.cn/api/paas/v4"), QStringLiteral("glm-5.3-flash")));
        QCOMPARE(glmBody.value("thinking").toObject().value("type").toString(), QStringLiteral("disabled"));

        QJsonObject doubaoBody;
        QVERIFY(TranslationManager::applyFastThinkingHint(
            doubaoBody, QStringLiteral("https://ark.cn-beijing.volces.com/api/v3"), QStringLiteral("doubao-seed-2-1-lite-260915")));
        QCOMPARE(doubaoBody.value("thinking").toObject().value("type").toString(), QStringLiteral("disabled"));

        QJsonObject deepseekBody;
        QVERIFY(!TranslationManager::applyFastThinkingHint(
            deepseekBody, QStringLiteral("https://api.deepseek.com/v1"), QStringLiteral("deepseek-flash")));
        QVERIFY(deepseekBody.isEmpty());

        // HTTP 400 fallback retry + sticky unsupported cache
        FakeLlm llm;
        llm.rejectThinkingHint = true;
        llm.rejectThinkingStatus = 400;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("gemini-3.8-flash"));
        m.setThinkingHintEndpointOverride(QStringLiteral("https://generativelanguage.googleapis.com/v1beta/openai"));

        QString out1, err1;
        bool done1 = false;
        m.request({}, TranslationGameConfig{}, QStringLiteral("テスト1"), {}, [&](const QString &t, const QString &e) {
            out1 = t; err1 = e; done1 = true;
        });
        QVERIFY(waitFor([&] { return done1; }));
        QVERIFY(err1.isEmpty());
        QCOMPARE(out1, QStringLiteral("译:テスト1"));
        QCOMPARE(llm.bodies.size(), 2);
        QCOMPARE(llm.bodies.at(0).value("reasoning_effort").toString(), QStringLiteral("none"));
        QVERIFY(!llm.bodies.at(1).contains("reasoning_effort"));

        // Next call skips the rejected hint on the first attempt.
        QString out2, err2;
        bool done2 = false;
        m.request({}, TranslationGameConfig{}, QStringLiteral("テスト2"), {}, [&](const QString &t, const QString &e) {
            out2 = t; err2 = e; done2 = true;
        });
        QVERIFY(waitFor([&] { return done2; }));
        QVERIFY(err2.isEmpty());
        QCOMPARE(out2, QStringLiteral("译:テスト2"));
        QCOMPARE(llm.bodies.size(), 3);
        QVERIFY(!llm.bodies.at(2).contains("reasoning_effort"));

        // HTTP 422 fallback retry (Qwen3 enable_thinking)
        llm.rejectThinkingStatus = 422;
        m.setModel(QStringLiteral("qwen3.8-flash"));
        m.setThinkingHintEndpointOverride(QStringLiteral("https://dashscope.aliyuncs.com/compatible-mode/v1"));
        QString out3, err3;
        bool done3 = false;
        m.request({}, TranslationGameConfig{}, QStringLiteral("テスト3"), {}, [&](const QString &t, const QString &e) {
            out3 = t; err3 = e; done3 = true;
        });
        QVERIFY(waitFor([&] { return done3; }));
        QVERIFY(err3.isEmpty());
        QCOMPARE(out3, QStringLiteral("译:テスト3"));
        QCOMPARE(llm.bodies.size(), 5);
        QCOMPARE(llm.bodies.at(3).value("enable_thinking").toBool(true), false);
        QVERIFY(!llm.bodies.at(4).contains("enable_thinking"));
    }

    void batchPrefetchParsingAndSingleLineFallback()
    {
        const auto pBracket = TranslationManager::parseBatchTranslatedText(
            QStringLiteral("<think>note</think>\n[1] 第一句\n[2] 第二句\n[3] 第三句"), 3);
        QCOMPARE(pBracket.size(), 3);
        QCOMPARE(pBracket.value(0), QStringLiteral("第一句"));
        QCOMPARE(pBracket.value(1), QStringLiteral("第二句"));
        QCOMPARE(pBracket.value(2), QStringLiteral("第三句"));

        const auto pInline = TranslationManager::parseBatchTranslatedText(QStringLiteral("【1】甲 【2】乙"), 2);
        QCOMPARE(pInline.size(), 2);
        QCOMPARE(pInline.value(0), QStringLiteral("甲"));
        QCOMPARE(pInline.value(1), QStringLiteral("乙"));

        const auto pCutoff = TranslationManager::parseBatchTranslatedText(
            QStringLiteral("[1] 甲\n[2] 乙\n[3] 多余\n[1] 重复"), 2);
        QCOMPARE(pCutoff.size(), 2);
        QCOMPARE(pCutoff.value(0), QStringLiteral("甲"));
        QCOMPARE(pCutoff.value(1), QStringLiteral("乙"));

        const auto pNum = TranslationManager::parseBatchTranslatedText(QStringLiteral("1. 早\n2. 晚"), 2);
        QCOMPARE(pNum.size(), 2);
        QCOMPARE(pNum.value(0), QStringLiteral("早"));
        QCOMPARE(pNum.value(1), QStringLiteral("晚"));

        const auto pJsonArr = TranslationManager::parseBatchTranslatedText(QStringLiteral("```json\n[\"一\",\"二\"]\n```"), 2);
        QCOMPARE(pJsonArr.size(), 2);
        QCOMPARE(pJsonArr.value(0), QStringLiteral("一"));
        QCOMPARE(pJsonArr.value(1), QStringLiteral("二"));

        const auto pJsonObj = TranslationManager::parseBatchTranslatedText(QStringLiteral("{\"1\":\"A\",\"2\":\"B\"}"), 2);
        QCOMPARE(pJsonObj.size(), 2);
        QCOMPARE(pJsonObj.value(0), QStringLiteral("A"));
        QCOMPARE(pJsonObj.value(1), QStringLiteral("B"));

        QCOMPARE(TranslationManager::parseBatchTranslatedText(QStringLiteral("A\nB"), 2, true).size(), 2);
        QCOMPARE(TranslationManager::parseBatchTranslatedText(QStringLiteral("A\nB"), 2, false).size(), 0);

        // End-to-end partial batch response falls back cleanly to single-line for omitted item only.
        FakeLlm llm;
        llm.dropSecondBatchItem = true;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("fallback-model"));
        m.setPrefetchCount(16);
        m.clearCache();
        m.setGameConfig("local:xsystem4:FallbackTest", {{"mode", 2}, {"target", "简体中文"}});
        TranslationSession *s = m.startSession("local:xsystem4:FallbackTest", "Fallback");
        QVERIFY(s);

        const QString sep = QString(QChar(0x1e));
        s->prefetchBatch(QStringLiteral("甲行") + sep + QStringLiteral("乙行") + sep + QStringLiteral("丙行"));
        // 1 batch request (returns [1] and [3]) + 1 single-line fallback for 乙行 = 2 total requests.
        QVERIFY(waitFor([&] { return llm.bodies.size() == 2; }));
        QString c1, c2, c3;
        auto waitCache = [&](const QString &src, QString &out) {
            bool done = false;
            s->translate(src, true, false, [&](const QString &t, const QString &) { out = t; done = true; });
            return waitFor([&] { return done; }) && !out.isEmpty();
        };
        QVERIFY(waitFor([&] { return waitCache(QStringLiteral("甲行"), c1) && waitCache(QStringLiteral("乙行"), c2) && waitCache(QStringLiteral("丙行"), c3); }));
        QCOMPARE(c1, QStringLiteral("译:甲行"));
        QCOMPARE(c2, QStringLiteral("译:乙行"));
        QCOMPARE(c3, QStringLiteral("译:丙行"));
        QCOMPARE(llm.bodies.size(), 2);
        QCOMPARE(llm.bodies.at(1).value("messages").toArray().size(), 2);
        m.endSession(s);
    }

    void prefetchQueueDropsFromTail()
    {
        FakeLlm llm;
        llm.holdReplies = true;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("tail-evict-model"));
        m.setPrefetchCount(3);
        m.clearCache();
        m.setGameConfig("local:xsystem4:TailEvict", {{"mode", 2}, {"target", "简体中文"}});
        TranslationSession *s = m.startSession("local:xsystem4:TailEvict", "TailEvict");
        QVERIFY(s);

        const QString sep = QString(QChar(0x1e));
        // Fill the 2 active prefetch slots so subsequent items remain in m_prefetchQueue.
        s->prefetchBatch(QStringLiteral("実行中1"));
        s->prefetchBatch(QStringLiteral("実行中2"));
        QVERIFY(waitFor([&] { return llm.held.size() == 2; }));

        // Enqueue 3 nearest upcoming lines (fills queue to limit=3).
        s->prefetchBatch(QStringLiteral("近い1") + sep + QStringLiteral("近い2") + sep + QStringLiteral("近い3"));
        QCOMPARE(s->queuedPrefetchSources(), (QStringList{QStringLiteral("近い1"), QStringLiteral("近い2"), QStringLiteral("近い3")}));

        // Additional farther future lines must be dropped from the tail, preserving nearest lines at front.
        s->prefetchBatch(QStringLiteral("遠い4") + sep + QStringLiteral("遠い5"));
        QCOMPARE(s->queuedPrefetchSources(), (QStringList{QStringLiteral("近い1"), QStringLiteral("近い2"), QStringLiteral("近い3")}));

        // Lowering prefetchCount trims farthest future lines from the tail, keeping 近い1 and 近い2.
        m.setPrefetchCount(2);
        s->prefetchBatch(QStringLiteral("遠い6"));
        QCOMPARE(s->queuedPrefetchSources(), (QStringList{QStringLiteral("近い1"), QStringLiteral("近い2")}));

        llm.releaseHeld();
        // Once active slots finish, the remaining queued [近い1, 近い2] drain in 1 batched request (total 3 requests).
        QVERIFY(waitFor([&] { return llm.bodies.size() == 3; }));
        QString near1, near2, far4;
        auto readCache = [&](const QString &src, QString &out) {
            bool done = false;
            s->translate(src, true, false, [&](const QString &t, const QString &) { out = t; done = true; });
            return waitFor([&] { return done; });
        };
        QVERIFY(waitFor([&] { return readCache(QStringLiteral("近い1"), near1) && !near1.isEmpty() && readCache(QStringLiteral("近い2"), near2) && !near2.isEmpty(); }));
        QCOMPARE(near1, QStringLiteral("译:近い1"));
        QCOMPARE(near2, QStringLiteral("译:近い2"));
        QVERIFY(readCache(QStringLiteral("遠い4"), far4));
        QVERIFY(far4.isEmpty());
        m.endSession(s);
    }
};

ALICEHUB_TEST_MAIN(TstTranslation)
#include "tst_translation.moc"
