// Live translation: endpoint validation, settings schema, the AF_UNIX socket protocol (driven by
// the real engine-side client in cmake/windows/game_translation.h), cache and subtitle overlay data.
// An in-process HTTP server plays the OpenAI-compatible endpoint.
#include "testutil.h"
#include "appsettings.h"
#include "paths.h"
#include "runtimecontrol.h"
#include "secretstore.h"
#include "translation.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

class FakeLlm : public QObject
{
public:
    FakeLlm()
    {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                auto buf = std::make_shared<QByteArray>();
                auto handled = std::make_shared<bool>(false);
                connect(s, &QTcpSocket::readyRead, s, [this, s, buf, handled] {
                    if (*handled) return;
                    *buf += s->readAll();
                    const int split = buf->indexOf("\r\n\r\n");
                    if (split < 0) return;
                    const QByteArray rawHead = buf->left(split);
                    const QByteArray head = rawHead.toLower();
                    const int cl = head.indexOf("content-length:");
                    const int len = cl < 0 ? 0 : head.mid(cl + 15, head.indexOf("\r\n", cl) - cl - 15).trimmed().toInt();
                    if (buf->size() < split + 4 + len) return;
                    *handled = true;
                    const QJsonObject body = QJsonDocument::fromJson(buf->mid(split + 4, len)).object();
                    const QString headStr = QString::fromUtf8(rawHead);
                    auth = headStr.section(QStringLiteral("authorization: "), 1, 1, QString::SectionCaseInsensitiveSeps).section("\r\n", 0, 0);
                    acceptHeaders << headStr.section(QStringLiteral("accept: "), 1, 1, QString::SectionCaseInsensitiveSeps).section("\r\n", 0, 0).toUtf8();
                    bodies << body;
                    const QJsonArray msgs = body.value("messages").toArray();
                    const QString last = msgs.last().toObject().value("content").toString();
                    const bool hasThinkingHint = body.contains("reasoning_effort") || body.contains("enable_thinking") || body.contains("thinking");
                    const bool hasMaxTokens = body.contains("max_tokens");
                    const bool isStreamReq = body.value("stream").toBool(false);

                    if (sseMode && isStreamReq && !fail && forceStatus == 0 &&
                        !(rejectThinkingHint && hasThinkingHint) &&
                        !(rejectStream && isStreamReq) &&
                        !(rejectMaxTokens && hasMaxTokens)) {
                        const QByteArray hdr = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n";
                        s->write(hdr);
                        s->flush();
                        QStringList chunks = sseChunks;
                        if (chunks.isEmpty()) {
                            const QByteArray delta = QJsonDocument(QJsonObject{
                                {"choices", QJsonArray{QJsonObject{{"delta", QJsonObject{{"content", prefix + last}}}}}}
                            }).toJson(QJsonDocument::Compact);
                            chunks << (QStringLiteral("data: ") + QString::fromUtf8(delta) + QStringLiteral("\n\ndata: [DONE]\n\n"));
                        }
                        if (sseChunkDelayMs <= 0) {
                            for (const QString &ch : chunks) s->write(ch.toUtf8());
                            s->flush();
                            s->disconnectFromHost();
                        } else {
                            for (int i = 0; i < chunks.size(); ++i) {
                                const QByteArray bytes = chunks.at(i).toUtf8();
                                const bool isLast = (i + 1 == chunks.size());
                                QTimer::singleShot((i + 1) * sseChunkDelayMs, s, [s, bytes, isLast] {
                                    if (s->state() == QAbstractSocket::ConnectedState) {
                                        s->write(bytes);
                                        s->flush();
                                        if (isLast) s->disconnectFromHost();
                                    }
                                });
                            }
                        }
                        return;
                    }

                    QByteArray statusLine = "200 OK";
                    QByteArray extraHeaders;
                    QString content;
                    if (forceStatus > 0) {
                        statusLine = QByteArray::number(forceStatus) + " Forced";
                        if (!retryAfterHeader.isEmpty())
                            extraHeaders = "Retry-After: " + retryAfterHeader + "\r\n";
                        content = QStringLiteral("forced error");
                    } else if (fail) {
                        statusLine = "500 Oops";
                        content = prefix + last;
                    } else if (rejectThinkingHint && hasThinkingHint) {
                        statusLine = rejectThinkingStatus == 422 ? "422 Unprocessable Entity" : "400 Bad Request";
                        content = QStringLiteral("unsupported hint");
                    } else if (rejectStream && isStreamReq) {
                        statusLine = rejectStreamStatus == 422 ? "422 Unprocessable Entity" : "400 Bad Request";
                        content = QStringLiteral("streaming unsupported");
                    } else if (rejectMaxTokens && hasMaxTokens) {
                        statusLine = rejectMaxTokensStatus == 422 ? "422 Unprocessable Entity" : "400 Bad Request";
                        content = QStringLiteral("max_tokens unsupported");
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
                    const QByteArray response = "HTTP/1.1 " + statusLine + "\r\n" + extraHeaders +
                                                "Content-Type: application/json\r\nContent-Length: " +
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
    QList<QByteArray> acceptHeaders;
    QList<QPair<QPointer<QTcpSocket>, QByteArray>> held;
    QString prefix = QStringLiteral("译:"), auth;
    bool fail = false;
    int forceStatus = 0;
    QByteArray retryAfterHeader;
    bool rejectThinkingHint = false;
    int rejectThinkingStatus = 400;
    bool rejectStream = false;
    int rejectStreamStatus = 400;
    bool rejectMaxTokens = false;
    int rejectMaxTokensStatus = 400;
    bool dropSecondBatchItem = false;
    bool holdReplies = false;
    bool sseMode = false;
    QStringList sseChunks;
    int sseChunkDelayMs = 0;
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

    void targetFollowsAppLanguageDynamically()
    {
        QFile::remove(Paths::dataRoot() + QStringLiteral("/translation.json"));
        AppSettings app;
        SecretStore secrets;
        app.setLanguage(QStringLiteral("en"));
        TranslationManager m(&secrets, &app);
        QCOMPARE(m.target(), QString());
        QCOMPARE(m.effectiveTarget(), QStringLiteral("English"));

        // Blank target persists as "" on disk and follows language changes dynamically.
        QSignalSpy spy(&m, &TranslationManager::changed);
        app.setLanguage(QStringLiteral("ja"));
        QCOMPARE(m.target(), QString());
        QCOMPARE(m.effectiveTarget(), QStringLiteral("日本語"));
        QVERIFY(spy.count() >= 1);

        // Live request prompt uses effectiveTarget() (never empty).
        FakeLlm llm;
        m.setEndpoint(llm.url());
        m.test();
        QVERIFY(waitFor([&] { return !m.testing(); }));
        QVERIFY(!llm.bodies.isEmpty());
        const QString liveSysPrompt = llm.bodies.last().value("messages").toArray().first().toObject().value("content").toString();
        QVERIFY(liveSysPrompt.contains(QStringLiteral("from auto to 日本語.")));

        app.setLanguage(QStringLiteral("zh"));
        QCOMPARE(m.effectiveTarget(), QStringLiteral("简体中文"));

        // Setting a custom target overrides app language; clearing restores dynamic following.
        m.setTarget(QStringLiteral("Français"));
        QCOMPARE(m.target(), QStringLiteral("Français"));
        QCOMPARE(m.effectiveTarget(), QStringLiteral("Français"));
        m.setTarget(QStringLiteral("   "));
        QCOMPARE(m.target(), QString());
        QCOMPARE(m.effectiveTarget(), QStringLiteral("简体中文"));

        QFile f(m.settingsPath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject persisted = QJsonDocument::fromJson(f.readAll()).object();
        QCOMPARE(persisted.value("Target").toString(), QString());

        // Reloading preserves "" sentinel and follows updated app language.
        app.setLanguage(QStringLiteral("en"));
        TranslationManager reloaded(&secrets, &app);
        QCOMPARE(reloaded.target(), QString());
        QCOMPARE(reloaded.effectiveTarget(), QStringLiteral("English"));

        // Prompt builder never leaves an empty target.
        const QString prompt = TranslationManager::buildSystemPrompt(TranslationGameConfig{}, QString(), false);
        QVERIFY(prompt.contains(QStringLiteral("from auto to English.")));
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
        QVERIFY(waitFor([&] { return QDir(m.cacheRoot()).entryList(QDir::Files).size() >= 1; }));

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

    void prefetchWindowPlannerHoldAndRefill()
    {
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(0), 0);
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(2), 2);
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(4), 4);
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(8), 4);
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(12), 6);
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(16), 8);
        QCOMPARE(PrefetchWindowPlanner::computeRefillStep(32), 8);

        // Steady-state hold when runway >= 8 and fewer than 8 uncached lines accumulated.
        {
            QList<bool> flags;
            for (int i = 0; i < 15; ++i) flags.append(true);
            flags.append(false);
            const PrefetchPlan p = PrefetchWindowPlanner::plan(16, flags, 2);
            QVERIFY(p.chunkSizes.isEmpty());
            QVERIFY(!p.hasOverflow);
        }
        {
            QList<bool> flags;
            for (int i = 0; i < 9; ++i) flags.append(true);
            for (int i = 0; i < 7; ++i) flags.append(false);
            const PrefetchPlan p = PrefetchWindowPlanner::plan(16, flags, 2);
            QVERIFY(p.chunkSizes.isEmpty());
        }
        // Trigger clean 8-line batch refill once 8 uncached lines accumulate.
        {
            QList<bool> flags;
            for (int i = 0; i < 8; ++i) flags.append(true);
            for (int i = 0; i < 8; ++i) flags.append(false);
            const PrefetchPlan p = PrefetchWindowPlanner::plan(16, flags, 2);
            QCOMPARE(p.chunkSizes, (QList<int>{8}));
            QVERIFY(!p.hasOverflow);
        }
        // Low runway (< 8) refills immediately without waiting for 8 uncached lines.
        {
            QList<bool> flags;
            for (int i = 0; i < 7; ++i) flags.append(true);
            flags.append(false);
            const PrefetchPlan p = PrefetchWindowPlanner::plan(16, flags, 2);
            QCOMPARE(p.chunkSizes, (QList<int>{1}));
        }
        // Cold start splits into fast 4-line first wave + 8-line batch (overflow keeps trailing 4 held).
        {
            QList<bool> flags(16, false);
            const PrefetchPlan p = PrefetchWindowPlanner::plan(16, flags, 2);
            QCOMPARE(p.chunkSizes, (QList<int>{4, 8}));
            QVERIFY(p.hasOverflow);
        }

        // End-to-end session rolling lookahead: hold during runway >= 8, then fire one 8-line batch.
        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("planner-model"));
        m.setPrefetchCount(16);
        m.clearCache();
        m.setGameConfig("local:xsystem4:PlannerTest", {{"mode", 2}, {"target", "简体中文"}});
        TranslationSession *s = m.startSession("local:xsystem4:PlannerTest", "Planner");
        QVERIFY(s);

        const QString sep = QString(QChar(0x1e));
        auto joinRange = [&](const QString &pfx, int from, int count) {
            QStringList items;
            for (int i = 0; i < count; ++i) items << (pfx + QString::number(from + i));
            return items.join(sep);
        };

        // Cold 16-line window dispatches 4 + 8 = 12 lines (2 HTTP requests) and holds the trailing 4 (runway=12 >= 8).
        s->prefetchBatch(joinRange(QStringLiteral("行"), 0, 16));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 2; }));
        QTest::qWait(120);
        QCOMPARE(llm.bodies.size(), 2);

        // Rolling clicks with 11..9 cached runway and 5..7 uncached lines must NOT fire 1-line HTTP requests.
        s->prefetchBatch(joinRange(QStringLiteral("行"), 1, 16)); // 11 cached, 5 uncached -> hold
        s->prefetchBatch(joinRange(QStringLiteral("行"), 2, 16)); // 10 cached, 6 uncached -> hold
        s->prefetchBatch(joinRange(QStringLiteral("行"), 3, 16)); //  9 cached, 7 uncached -> hold
        QTest::qWait(120);
        QCOMPARE(llm.bodies.size(), 2);

        // Next click reaches 8 cached + 8 uncached -> fires 1 clean 8-line batch for 行12..行19.
        s->prefetchBatch(joinRange(QStringLiteral("行"), 4, 16));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 3; }));
        const QString batchUser = llm.bodies.last().value("messages").toArray().last().toObject().value("content").toString();
        QVERIFY(batchUser.contains(QStringLiteral("[1] 行12")));
        QVERIFY(batchUser.contains(QStringLiteral("[8] 行19")));

        // Low-runway scene jump (only 5 cached at head + 3 uncached) refills immediately.
        QStringList lowRunway;
        for (int i = 15; i < 20; ++i) lowRunway << (QStringLiteral("行") + QString::number(i));
        for (int i = 0; i < 3; ++i) lowRunway << (QStringLiteral("分岐") + QString::number(i));
        s->prefetchBatch(lowRunway.join(sep));
        QVERIFY(waitFor([&] { return llm.bodies.size() == 4; }));

        // Urgent foreground dialogue is always immediate even when prefetch would hold.
        QString urgentOut;
        bool urgentDone = false;
        s->translate(QStringLiteral("緊急台詞"), false, false, [&](const QString &t, const QString &) {
            urgentOut = t; urgentDone = true;
        });
        QVERIFY(waitFor([&] { return urgentDone; }));
        QCOMPARE(urgentOut, QStringLiteral("译:緊急台詞"));
        QCOMPARE(llm.bodies.size(), 5);
        m.endSession(s);
    }

    void staticSystemPromptAndProportionalMaxTokens()
    {
        QCOMPARE(TranslationManager::computeSingleMaxTokens(QStringLiteral("短")), 256);
        QCOMPARE(TranslationManager::computeSingleMaxTokens(QString(100, QLatin1Char('a'))), 592);
        QCOMPARE(TranslationManager::computeSingleMaxTokens(QString(2000, QLatin1Char('a'))), 2048);

        QCOMPARE(TranslationManager::computeBatchMaxTokens({QStringLiteral("短"), QStringLiteral("文")}), 512);
        QCOMPARE(TranslationManager::computeBatchMaxTokens({QString(50, QLatin1Char('a')), QString(50, QLatin1Char('b'))}), 784);
        QCOMPARE(TranslationManager::computeBatchMaxTokens({QString(2000, QLatin1Char('a')), QString(2000, QLatin1Char('b'))}), 4096);

        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("kv-cache-model"));
        m.setContextTurns(4);
        m.clearCache();
        m.setGameConfig("local:xsystem4:KvTest",
                        {{"mode", 2}, {"target", "简体中文"}, {"glossary", "ランス=兰斯"}, {"instructions", "natural"}});
        TranslationSession *s = m.startSession("local:xsystem4:KvTest", "KvTest");
        QVERIFY(s);

        auto runLine = [&](const QString &src) -> QString {
            bool done = false;
            QString out;
            s->translate(src, false, false, [&](const QString &t, const QString &) { out = t; done = true; });
            if (!waitFor([&] { return done; })) return {};
            return out;
        };

        QCOMPARE(runLine(QStringLiteral("一行目の台詞")), QStringLiteral("译:一行目の台詞"));
        QCOMPARE(runLine(QStringLiteral("二行目の少し長い台詞です")), QStringLiteral("译:二行目の少し長い台詞です"));
        QCOMPARE(runLine(QString(100, QLatin1Char('x'))), QStringLiteral("译:") + QString(100, QLatin1Char('x')));
        QCOMPARE(llm.bodies.size(), 3);

        // System message must remain byte-identical across lines even as conversation history grows.
        const QJsonObject sys0 = llm.bodies.at(0).value("messages").toArray().at(0).toObject();
        const QJsonObject sys1 = llm.bodies.at(1).value("messages").toArray().at(0).toObject();
        const QJsonObject sys2 = llm.bodies.at(2).value("messages").toArray().at(0).toObject();
        QCOMPARE(sys0.value("role").toString(), QStringLiteral("system"));
        QCOMPARE(QJsonDocument(sys0).toJson(QJsonDocument::Compact), QJsonDocument(sys1).toJson(QJsonDocument::Compact));
        QCOMPARE(QJsonDocument(sys0).toJson(QJsonDocument::Compact), QJsonDocument(sys2).toJson(QJsonDocument::Compact));
        QCOMPARE(llm.bodies.at(0).value("messages").toArray().size(), 2);
        QCOMPARE(llm.bodies.at(1).value("messages").toArray().size(), 4);
        QCOMPARE(llm.bodies.at(2).value("messages").toArray().size(), 6);
        QCOMPARE(llm.bodies.at(0).value("max_tokens").toInt(), TranslationManager::computeSingleMaxTokens(QStringLiteral("一行目の台詞")));
        QCOMPARE(llm.bodies.at(2).value("max_tokens").toInt(), 592);
        QCOMPARE(llm.bodies.at(0).value("stream").toBool(true), false);

        // Batch request attaches proportional batch max_tokens and stream=false.
        const QStringList batchItems{QString(50, QLatin1Char('a')), QString(50, QLatin1Char('b'))};
        bool batchDone = false;
        m.requestBatch(QStringLiteral("local:xsystem4:KvTest"), m.config(QStringLiteral("local:xsystem4:KvTest")),
                       batchItems, [&](const QHash<int, QString> &, const QString &) { batchDone = true; });
        QVERIFY(waitFor([&] { return batchDone; }));
        QCOMPARE(llm.bodies.last().value("max_tokens").toInt(), 784);
        QCOMPARE(llm.bodies.last().value("stream").toBool(true), false);

        // HTTP 422 rejection of max_tokens retries without max_tokens and caches the fallback.
        llm.rejectMaxTokens = true;
        llm.rejectMaxTokensStatus = 422;
        const int beforeRetry = llm.bodies.size();
        QCOMPARE(runLine(QStringLiteral("最大トークン拒否テスト")), QStringLiteral("译:最大トークン拒否テスト"));
        QCOMPARE(llm.bodies.size(), beforeRetry + 2);
        QVERIFY(llm.bodies.at(beforeRetry).contains("max_tokens"));
        QVERIFY(!llm.bodies.at(beforeRetry + 1).contains("max_tokens"));

        QCOMPARE(runLine(QStringLiteral("二回目は最初から省略")), QStringLiteral("译:二回目は最初から省略"));
        QCOMPARE(llm.bodies.size(), beforeRetry + 3);
        QVERIFY(!llm.bodies.last().contains("max_tokens"));
        m.endSession(s);
    }

    void httpBackoffCircuitBreakerAndPerKeyCooldown()
    {
        QCOMPARE(TranslationManager::parseRetryAfterMs("5"), qint64(5000));
        QCOMPARE(TranslationManager::parseRetryAfterMs("0"), qint64(1000));
        QCOMPARE(TranslationManager::parseRetryAfterMs("120"), qint64(30000));
        QCOMPARE(TranslationManager::parseRetryAfterMs("invalid"), qint64(-1));
        const qint64 baseUtc = QDateTime(QDate(2015, 10, 21), QTime(7, 28, 0), QTimeZone::utc()).toMSecsSinceEpoch();
        QCOMPARE(TranslationManager::parseRetryAfterMs("Wed, 21 Oct 2015 07:28:10 GMT", baseUtc), qint64(10000));

        FakeLlm llm;
        SecretStore secrets;
        TranslationManager m(&secrets);
        qint64 fakeNow = 100'000;
        m.setClockForTesting([&] { return fakeNow; });
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("backoff-model"));
        m.clearCache();
        m.setGameConfig("local:xsystem4:BackoffTest", {{"mode", 2}, {"target", "简体中文"}});
        TranslationSession *s = m.startSession("local:xsystem4:BackoffTest", "Backoff");
        QVERIFY(s);

        auto callTranslate = [&](const QString &src, QString &out, QString &err) {
            bool done = false;
            out.clear(); err.clear();
            s->translate(src, false, false, [&](const QString &t, const QString &e) {
                out = t; err = e; done = true;
            });
            QVERIFY(waitFor([&] { return done; }));
        };

        // 1. Per-key failure cooldown (30s): failing key doesn't hammer endpoint on repeat clicks.
        llm.fail = true;
        QString out, err;
        callTranslate(QStringLiteral("失敗キーA"), out, err);
        QVERIFY(!err.isEmpty());
        QCOMPARE(llm.bodies.size(), 1);

        callTranslate(QStringLiteral("失敗キーA"), out, err);
        QVERIFY(!err.isEmpty());
        QCOMPARE(llm.bodies.size(), 1); // Suppressed by 30s per-key cooldown!

        // Different key is unaffected by key A's failure cooldown.
        llm.fail = false;
        callTranslate(QStringLiteral("正常キーB"), out, err);
        QVERIFY(err.isEmpty());
        QCOMPARE(out, QStringLiteral("译:正常キーB"));
        QCOMPARE(llm.bodies.size(), 2);

        // After 30s cooldown expires, key A retries and succeeds.
        fakeNow += 31'000;
        callTranslate(QStringLiteral("失敗キーA"), out, err);
        QVERIFY(err.isEmpty());
        QCOMPARE(out, QStringLiteral("译:失敗キーA"));
        QCOMPARE(llm.bodies.size(), 3);

        // 2. HTTP 401 auth circuit breaker pauses all requests until API key / config updates.
        llm.forceStatus = 401;
        callTranslate(QStringLiteral("認証エラー1"), out, err);
        QVERIFY(!err.isEmpty());
        QVERIFY(m.isAuthBlocked());
        QVERIFY(m.backoffRemainingMs() > 0);
        QCOMPARE(llm.bodies.size(), 4);

        callTranslate(QStringLiteral("認証エラー2"), out, err);
        QVERIFY(!err.isEmpty());
        QCOMPARE(llm.bodies.size(), 4); // Blocked without hitting network!

        // Updating API key immediately resets the auth circuit breaker.
        llm.forceStatus = 0;
        m.setApiKey(QStringLiteral("sk-fresh-key"));
        QVERIFY(!m.isAuthBlocked());
        QCOMPARE(m.backoffRemainingMs(), qint64(0));
        callTranslate(QStringLiteral("認証復帰"), out, err);
        QVERIFY(err.isEmpty());
        QCOMPARE(out, QStringLiteral("译:認証復帰"));
        QCOMPARE(llm.bodies.size(), 5);

        // HTTP 403 auth block also expires cleanly after cooldown elapses.
        llm.forceStatus = 403;
        callTranslate(QStringLiteral("権限エラー"), out, err);
        QVERIFY(m.isAuthBlocked());
        QCOMPARE(llm.bodies.size(), 6);
        fakeNow += 61'000;
        QVERIFY(!m.isAuthBlocked());
        llm.forceStatus = 0;
        callTranslate(QStringLiteral("権限エラー"), out, err);
        QVERIFY(err.isEmpty());
        QCOMPARE(llm.bodies.size(), 7);

        // 3. HTTP 429 honoring Retry-After header + exponential backoff up to 30s.
        llm.forceStatus = 429;
        llm.retryAfterHeader = "5";
        callTranslate(QStringLiteral("制限行1"), out, err);
        QVERIFY(!err.isEmpty());
        QCOMPARE(m.backoffRemainingMs(), qint64(5000));
        QCOMPARE(llm.bodies.size(), 8);

        fakeNow += 2'000;
        callTranslate(QStringLiteral("制限行2"), out, err);
        QVERIFY(!err.isEmpty());
        QCOMPARE(llm.bodies.size(), 8); // Still within 5s Retry-After window!

        // Advance past Retry-After, then test exponential backoff without Retry-After: 2s, 4s, 8s, 16s, 30s.
        fakeNow += 3'000;
        llm.retryAfterHeader.clear();
        const qint64 expectedSteps[] = {2000, 4000, 8000, 16000, 30000, 30000};
        for (int i = 0; i < 6; ++i) {
            callTranslate(QStringLiteral("指数バックオフ%1").arg(i), out, err);
            QVERIFY(!err.isEmpty());
            QCOMPARE(m.backoffRemainingMs(), expectedSteps[i]);
            fakeNow += expectedSteps[i];
        }

        // Recovery resets rate-limit streak.
        llm.forceStatus = 0;
        callTranslate(QStringLiteral("制限解除"), out, err);
        QVERIFY(err.isEmpty());
        QCOMPARE(out, QStringLiteral("译:制限解除"));
        QCOMPARE(m.backoffRemainingMs(), qint64(0));
        m.endSession(s);
    }

    void sseStreamingSubtitlesThinkStrippingAndFallbacks()
    {
        // Pure streaming <think>/<thought> stripping checks including split opening/closing tags and literal '<'.
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("<thi")), QString());
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("<think>hidden plan")), QString());
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("<think>hidden</thi")), QString());
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("<think>hidden</think>\n你好")), QStringLiteral("你好"));
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("<THOUGHT>hmm</THOUGHT>世界")), QStringLiteral("世界"));
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("HP < 100 <勇者>")), QStringLiteral("HP < 100 <勇者>"));
        QCOMPARE(TranslationManager::stripStreamingThink(QStringLiteral("你好<th")), QStringLiteral("你好"));

        auto sseDelta = [](const QString &deltaContent) {
            const QByteArray json = QJsonDocument(QJsonObject{
                {"choices", QJsonArray{QJsonObject{{"delta", QJsonObject{{"content", deltaContent}}}}}}
            }).toJson(QJsonDocument::Compact);
            return QStringLiteral("data: ") + QString::fromUtf8(json) + QStringLiteral("\n\n");
        };

        FakeLlm llm;
        llm.sseMode = true;
        llm.sseChunkDelayMs = 80;
        llm.sseChunks = {
            QStringLiteral(": keep-alive\n\n") + sseDelta(QStringLiteral("<thi")),
            sseDelta(QStringLiteral("nk>internal reasoning</think>\n你好")),
            sseDelta(QStringLiteral("，世界！")) + QStringLiteral("data: [DONE]\n\n")
        };

        SecretStore secrets;
        TranslationManager m(&secrets);
        m.setEndpoint(llm.url());
        m.setModel(QStringLiteral("stream-model"));
        m.clearCache();
        m.setGameConfig("local:xsystem35:StreamSub", {{"mode", 1}, {"target", "简体中文"}});
        TranslationSession *s = m.startSession("local:xsystem35:StreamSub", "StreamSub");
        QVERIFY(s);

        QStringList emittedTexts;
        connect(s, &TranslationSession::subtitle, this, [&](const QString &, const QString &text) {
            if (!text.isEmpty()) emittedTexts << text;
        });

        QCOMPARE(engineRequest(s, 'S', QStringLiteral("こんにちは世界")), QStringLiteral("<none>"));
        QVERIFY(waitFor([&] { return s->lastText() == QStringLiteral("你好，世界！"); }));

        // Verify streaming request headers/body and incremental throttled updates without leaked <think>.
        QCOMPARE(llm.bodies.size(), 1);
        QCOMPARE(llm.bodies.first().value("stream").toBool(false), true);
        QVERIFY(llm.acceptHeaders.first().contains("text/event-stream"));
        QVERIFY(llm.acceptHeaders.first().contains("application/json"));
        QVERIFY(emittedTexts.contains(QStringLiteral("你好")));
        QCOMPARE(emittedTexts.last(), QStringLiteral("你好，世界！"));
        for (const QString &t : emittedTexts) {
            QVERIFY(!t.contains(QStringLiteral("think"), Qt::CaseInsensitive));
            QVERIFY(!t.contains(QStringLiteral("reasoning"), Qt::CaseInsensitive));
        }

        // Mid-stream SSE {"error": ...} fails instead of caching truncated partial text.
        llm.sseMode = true;
        llm.sseChunkDelayMs = 0;
        llm.sseChunks = {
            QByteArrayLiteral("data: {\"choices\":[{\"delta\":{\"content\":\"半截\"}}]}\n\n"),
            QByteArrayLiteral("data: {\"error\":{\"message\":\"upstream stream aborted\"}}\n\n")
        };
        {
            bool done = false;
            QString out, err;
            s->translate(QStringLiteral("ストリーム途中エラー"), false, false,
                         [&](const QString &t, const QString &e) { out = t; err = e; done = true; },
                         [&](const QString &) {});
            QVERIFY(waitFor([&] { return done; }));
            QVERIFY(out.isEmpty());
            QVERIFY(err.contains(QStringLiteral("upstream stream aborted")));
        }
        {
            bool done = false;
            QString cached;
            s->translate(QStringLiteral("ストリーム途中エラー"), true, false,
                         [&](const QString &t, const QString &) { cached = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QVERIFY(cached.isEmpty());
        }

        // Truncated SSE EOF (no [DONE] and no finish_reason) fails instead of caching partial text.
        llm.sseMode = true;
        llm.sseChunks = {
            QByteArrayLiteral("data: {\"choices\":[{\"delta\":{\"content\":\"残缺一半\"}}]}\n\n")
        };
        {
            bool done = false;
            QString out, err;
            s->translate(QStringLiteral("ストリーム途中切断"), false, false,
                         [&](const QString &t, const QString &e) { out = t; err = e; done = true; },
                         [&](const QString &) {});
            QVERIFY(waitFor([&] { return done; }));
            QVERIFY(out.isEmpty());
            QVERIFY(!err.isEmpty());
        }
        {
            bool done = false;
            QString cached;
            s->translate(QStringLiteral("ストリーム途中切断"), true, false,
                         [&](const QString &t, const QString &) { cached = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QVERIFY(cached.isEmpty());
        }

        // Transparent non-SSE application/json fallback even when client requested stream:true.
        llm.sseMode = false;
        llm.sseChunkDelayMs = 0;
        llm.sseChunks.clear();
        QCOMPARE(engineRequest(s, 'S', QStringLiteral("JSONフォールバック")), QStringLiteral("<none>"));
        QVERIFY(waitFor([&] { return s->lastText() == QStringLiteral("译:JSONフォールバック"); }));
        QCOMPARE(llm.bodies.last().value("stream").toBool(false), true);

        // HTTP 400 streaming rejection retries cleanly with stream:false and remembers sticky fallback.
        llm.rejectStream = true;
        llm.rejectStreamStatus = 400;
        const int beforeFallback = llm.bodies.size();
        QCOMPARE(engineRequest(s, 'S', QStringLiteral("ストリーム非対応")), QStringLiteral("<none>"));
        QVERIFY(waitFor([&] { return s->lastText() == QStringLiteral("译:ストリーム非対応"); }));
        QCOMPARE(llm.bodies.size(), beforeFallback + 2);
        QCOMPARE(llm.bodies.at(beforeFallback).value("stream").toBool(false), true);
        QCOMPARE(llm.bodies.at(beforeFallback + 1).value("stream").toBool(true), false);

        // Next subtitle line skips stream:true on the first attempt.
        QCOMPARE(engineRequest(s, 'S', QStringLiteral("ストリーム非対応2")), QStringLiteral("<none>"));
        QVERIFY(waitFor([&] { return s->lastText() == QStringLiteral("译:ストリーム非対応2"); }));
        QCOMPARE(llm.bodies.size(), beforeFallback + 3);
        QCOMPARE(llm.bodies.last().value("stream").toBool(true), false);
        m.endSession(s);
    }

    void cacheKeyStabilityLruAndJsonlJournal()
    {
        // 1. Direct LRU cache eviction (true LRU, no full .clear() cliff).
        {
            TranslationLruCache lru(3);
            lru.put(QStringLiteral("A"), QStringLiteral("1"));
            lru.put(QStringLiteral("B"), QStringLiteral("2"));
            lru.put(QStringLiteral("C"), QStringLiteral("3"));
            QCOMPARE(lru.get(QStringLiteral("A")), QStringLiteral("1")); // Touch A -> B is now LRU
            lru.put(QStringLiteral("D"), QStringLiteral("4"));           // Evicts B only
            QCOMPARE(lru.size(), 3);
            QVERIFY(lru.contains(QStringLiteral("A")));
            QVERIFY(!lru.contains(QStringLiteral("B")));
            QVERIFY(lru.contains(QStringLiteral("C")));
            QVERIFY(lru.contains(QStringLiteral("D")));
        }

        // 2. Cache key normalization (\r\n / \r -> \n) and stability across Endpoint & ContextTurns.
        FakeLlm llm;
        SecretStore secrets;
        QString keyForLegacy;
        QString keyForPersisted;
        {
            TranslationManager m1(&secrets);
            m1.setEndpoint(llm.url());
            m1.setModel(QStringLiteral("cache-model"));
            m1.setContextTurns(4);
            m1.clearCache();
            m1.flushCache();
            m1.setGameConfig("local:xsystem4:CacheTest", {{"mode", 2}, {"target", "简体中文"}});
            TranslationSession *s1 = m1.startSession("local:xsystem4:CacheTest", "CacheTest");
            QVERIFY(s1);

            const QString kLf = s1->cacheKey(QStringLiteral("一行目\n二行目"));
            const QString kCrLf = s1->cacheKey(QStringLiteral("一行目\r\n二行目"));
            const QString kCr = s1->cacheKey(QStringLiteral("一行目\r二行目"));
            QCOMPARE(kLf, kCrLf);
            QCOMPARE(kLf, kCr);

            // Switching proxy mirror endpoint or context turns must NOT invalidate the cache key.
            m1.setEndpoint(QStringLiteral("https://mirror.example.test/v1"));
            m1.setContextTurns(9);
            QCOMPARE(s1->cacheKey(QStringLiteral("一行目\n二行目")), kLf);

            // Changing model DOES change the cache key.
            m1.setModel(QStringLiteral("different-model"));
            QVERIFY(s1->cacheKey(QStringLiteral("一行目\n二行目")) != kLf);

            // Restore test endpoint/model and persist a couple of translations to cache.jsonl.
            m1.setEndpoint(llm.url());
            m1.setModel(QStringLiteral("cache-model"));
            keyForPersisted = s1->cacheKey(QStringLiteral("永続行1"));
            keyForLegacy = s1->cacheKey(QStringLiteral("レガシー行"));

            bool done = false;
            QString out;
            s1->translate(QStringLiteral("永続行1"), false, false, [&](const QString &t, const QString &) { out = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QCOMPARE(out, QStringLiteral("译:永続行1"));
            QVERIFY(m1.cacheBytes() > 0);
            m1.endSession(s1);
            // ~TranslationManager() must cleanly flush pending JSONL writes and stop background thread.
        }

        const QString root = TranslationManager(&secrets).cacheRoot();
        const QString journalPath = root + QStringLiteral("/cache.jsonl");
        QVERIFY(QFileInfo::exists(journalPath));
        QVERIFY(TestUtil::slurp(journalPath).contains(keyForPersisted.toLatin1()));

        // Append a simulated crash-truncated trailing line to verify recovery tolerance.
        {
            QFile f(journalPath);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Append));
            f.write("{\"k\":\"TRUNCATED\",\"v\":\"partial_unterminated");
            f.close();
        }
        // Create a legacy single-file <sha256> cache entry to test read fallback & cleanup.
        const QString legacyFilePath = root + QLatin1Char('/') + keyForLegacy;
        QVERIFY(TestUtil::put(legacyFilePath, QByteArrayLiteral("旧キャッシュ訳")));

        // 3. New TranslationManager loads journal asynchronously, tolerates truncated tail,
        //    reports non-blocking cacheBytes(), migrates legacy entry, and compacts when > 2x cap.
        TranslationManager m2(&secrets);
        QVERIFY(waitFor([&] { return m2.isCacheReady(); }));
        QVERIFY(m2.cacheBytes() > 0);
        m2.setEndpoint(llm.url());
        m2.setModel(QStringLiteral("cache-model"));
        m2.setGameConfig("local:xsystem4:CacheTest", {{"mode", 2}, {"target", "简体中文"}});
        TranslationSession *s2 = m2.startSession("local:xsystem4:CacheTest", "CacheTest");
        QVERIFY(s2);

        const int callsBeforeReload = llm.bodies.size();
        // Persisted JSONL entry hits memory cache directly with 0 HTTP calls.
        {
            bool done = false;
            QString out;
            s2->translate(QStringLiteral("永続行1"), true, false, [&](const QString &t, const QString &) { out = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QCOMPARE(out, QStringLiteral("译:永続行1"));
        }
        // Legacy single-file entry hits via fallback and gets migrated + deleted on flush.
        {
            bool done = false;
            QString out;
            s2->translate(QStringLiteral("レガシー行"), true, false, [&](const QString &t, const QString &) { out = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QCOMPARE(out, QStringLiteral("旧キャッシュ訳"));
        }
        QCOMPARE(llm.bodies.size(), callsBeforeReload);
        m2.flushCache();
        QVERIFY(!QFileInfo::exists(legacyFilePath));

        // Compaction triggers only when journal lines exceed 2x max cap (cap=4 -> compact when > 8 lines).
        auto countJournalLines = [&]() {
            QFile jf(journalPath);
            if (!jf.open(QIODevice::ReadOnly)) return -1;
            int n = 0;
            while (!jf.atEnd()) {
                if (!jf.readLine().trimmed().isEmpty()) ++n;
            }
            return n;
        };
        m2.setJournalCompactionCapForTesting(4);
        m2.setMemoryCacheCapacityForTesting(4);
        // Journal currently has 3 lines (1 persisted + 1 truncated + 1 migrated); adding 5 reaches 8 (no compaction yet).
        for (int i = 0; i < 5; ++i) {
            bool done = false;
            s2->translate(QStringLiteral("圧縮テスト行%1").arg(i), false, false, [&](const QString &, const QString &) { done = true; });
            QVERIFY(waitFor([&] { return done; }));
        }
        m2.flushCache();
        QCOMPARE(countJournalLines(), 8);

        // Adding 1 more line reaches 9 (> 2 * 4) and triggers atomic compaction down to 4 entries.
        {
            bool done = false;
            s2->translate(QStringLiteral("圧縮テスト行5"), false, false, [&](const QString &, const QString &) { done = true; });
            QVERIFY(waitFor([&] { return done; }));
        }
        m2.flushCache();
        QCOMPARE(countJournalLines(), 4);
        QCOMPARE(m2.memoryCacheSize(), 4);
        QCOMPARE(m2.cacheBytes(), QFileInfo(journalPath).size());

        // 4. Memory-cache misses still hit persisted journal entries via diskIndex (0 HTTP calls).
        m2.setMemoryCacheCapacityForTesting(2);
        m2.setJournalCompactionCapForTesting(20);
        // Compaction kept 圧縮テスト行2..5 in cache.jsonl, while memory LRU now holds only the 2 newest.
        const int callsBeforeEvictedLookup = llm.bodies.size();
        {
            bool done = false;
            QString out;
            s2->translate(QStringLiteral("圧縮テスト行2"), true, false, [&](const QString &t, const QString &) { out = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QCOMPARE(out, QStringLiteral("译:圧縮テスト行2"));
        }
        QCOMPARE(llm.bodies.size(), callsBeforeEvictedLookup);

        // 5. Legacy v1 key (includes Endpoint/ContextTurns) imported into cache.jsonl during compaction
        //    stays accessible even after its standalone legacy file is removed.
        m2.setJournalCompactionCapForTesting(6);
        const QString compactedLegacySource = QStringLiteral("圧縮後レガシー行");
        const QJsonObject oldV1Obj{
            {"instanceId", QStringLiteral("local:xsystem4:CacheTest")},
            {"Endpoint", llm.url()},
            {"Model", QStringLiteral("cache-model")},
            {"Target", QStringLiteral("简体中文")},
            {"ContextTurns", m2.contextTurns()},
            {"SourceLanguage", QStringLiteral("auto")},
            {"TargetOverride", QStringLiteral("简体中文")},
            {"Glossary", QString()},
            {"Instructions", QString()},
            {"Text", compactedLegacySource}
        };
        const QString oldV1Hash = QString::fromLatin1(
            QCryptographicHash::hash(QJsonDocument(oldV1Obj).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256)
                .toHex()
                .toUpper());
        QVERIFY(oldV1Hash != s2->cacheKey(compactedLegacySource));
        const QString compactedLegacyPath = root + QLatin1Char('/') + oldV1Hash;
        QVERIFY(TestUtil::put(compactedLegacyPath, QByteArrayLiteral("圧縮後レガシー訳")));

        // Force-refresh a single key repeatedly to exceed 2*6 = 12 journal lines while keeping <= 6 unique keys
        // so compaction folds compactedLegacyPath into cache.jsonl and deletes the standalone file.
        for (int i = 0; i < 10; ++i) {
            bool done = false;
            s2->translate(QStringLiteral("圧縮テスト行5"), false, true, [&](const QString &, const QString &) { done = true; });
            QVERIFY(waitFor([&] { return done; }));
        }
        m2.flushCache();
        QVERIFY(!QFileInfo::exists(compactedLegacyPath));

        const int callsBeforeCompactedLegacy = llm.bodies.size();
        {
            bool done = false;
            QString out;
            s2->translate(compactedLegacySource, true, false, [&](const QString &t, const QString &) { out = t; done = true; });
            QVERIFY(waitFor([&] { return done; }));
            QCOMPARE(out, QStringLiteral("圧縮後レガシー訳"));
        }
        QCOMPARE(llm.bodies.size(), callsBeforeCompactedLegacy);
        m2.endSession(s2);
    }
};

ALICEHUB_TEST_MAIN(TstTranslation)
#include "tst_translation.moc"
