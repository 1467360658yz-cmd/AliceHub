using System.Diagnostics;
using System.IO.Pipes;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using AliceHub.Core;

internal static class TranslationTests
{
    private sealed class StubHttpHandler(Func<HttpRequestMessage, string, CancellationToken, HttpResponseMessage> responder)
        : HttpMessageHandler
    {
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
        {
            string body = request.Content is null
                ? ""
                : await request.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
            return responder(request, body, cancellationToken);
        }
    }

    private static HttpResponseMessage JsonReply(HttpStatusCode status, string content) =>
        new(status) { Content = new StringContent(content, Encoding.UTF8, "application/json") };

    private static string OpenAiReply(string text) =>
        JsonSerializer.Serialize(new { choices = new[] { new { message = new { content = text } } } });

    internal static async Task RunPortableAsync(string root, Action<bool, string> check)
    {
        using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        var token = deadline.Token;
        TranslationClient.ResetUnsupportedThinkingHints();

        // 1. Fast-thinking disable hint payloads across reasoning-by-default providers
        var geminiBody = new JsonObject();
        check(TranslationClient.ApplyFastThinkingHint(geminiBody, "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-3.8-flash") &&
              geminiBody["reasoning_effort"]?.GetValue<string>() == "none",
            "Gemini reasoning models attach reasoning_effort=none hint");

        var openRouterBody = new JsonObject();
        check(TranslationClient.ApplyFastThinkingHint(openRouterBody, "https://openrouter.ai/api/v1", "google/gemini-2.5-flash") &&
              openRouterBody["reasoning_effort"]?.GetValue<string>() == "none",
            "OpenRouter Gemini models attach reasoning_effort=none hint");

        var qwenBody = new JsonObject();
        check(TranslationClient.ApplyFastThinkingHint(qwenBody, "https://dashscope.aliyuncs.com/compatible-mode/v1", "qwen3.8-flash") &&
              qwenBody["enable_thinking"]?.GetValue<bool>() == false,
            "DashScope Qwen3 models attach enable_thinking=false hint");

        var siliconBody = new JsonObject();
        check(TranslationClient.ApplyFastThinkingHint(siliconBody, "https://api.siliconflow.cn/v1", "Qwen/Qwen3.8-27B") &&
              siliconBody["enable_thinking"]?.GetValue<bool>() == false,
            "SiliconFlow Qwen3 models attach enable_thinking=false hint");

        var glmBody = new JsonObject();
        check(TranslationClient.ApplyFastThinkingHint(glmBody, "https://open.bigmodel.cn/api/paas/v4", "glm-5.3-flash") &&
              glmBody["thinking"]?["type"]?.GetValue<string>() == "disabled",
            "Zhipu GLM-5 models attach thinking={type:disabled} hint");

        var doubaoBody = new JsonObject();
        check(TranslationClient.ApplyFastThinkingHint(doubaoBody, "https://ark.cn-beijing.volces.com/api/v3", "doubao-seed-2-1-lite-260915") &&
              doubaoBody["thinking"]?["type"]?.GetValue<string>() == "disabled",
            "Doubao Seed models attach thinking={type:disabled} hint");

        var deepseekBody = new JsonObject();
        var localBody = new JsonObject();
        check(!TranslationClient.ApplyFastThinkingHint(deepseekBody, "https://api.deepseek.com/v1", "deepseek-flash") &&
              deepseekBody.Count == 0 &&
              !TranslationClient.ApplyFastThinkingHint(localBody, "http://127.0.0.1:8080/v1", "sakura") &&
              localBody.Count == 0,
            "non-matching providers/models do not receive thinking hint fields");

        // 2. HTTP 400 fallback retry + sticky unsupported cache (Gemini)
        string data = Path.Combine(root, "translation-portable");
        var game = new GameTranslation(TranslationMode.InGame, "日本語", "简体中文", "ランス=兰斯");
        var geminiSentBodies = new List<JsonObject>();
        using var geminiHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            geminiSentBodies.Add(obj);
            if (obj.ContainsKey("reasoning_effort"))
                return JsonReply(HttpStatusCode.BadRequest, """{"error":{"message":"Unknown parameter: reasoning_effort"}}""");
            return JsonReply(HttpStatusCode.OK, OpenAiReply("<think>internal</think>你好"));
        }));
        var geminiSettings = new TranslationSettings
        {
            Endpoint = "https://generativelanguage.googleapis.com/v1beta/openai",
            Model = "gemini-3.8-flash",
        };
        var geminiClient = new TranslationClient(data, "hint-400", geminiSettings, game, "test-key", geminiHttp);
        string first400 = await geminiClient.TranslateAsync("こんにちは", false, token);
        string second400 = await geminiClient.TranslateAsync("ありがとう", false, token);
        check(first400 == "你好" && second400 == "你好" &&
              geminiSentBodies.Count == 3 &&
              geminiSentBodies[0]["reasoning_effort"]?.GetValue<string>() == "none" &&
              !geminiSentBodies[1].ContainsKey("reasoning_effort") &&
              !geminiSentBodies[2].ContainsKey("reasoning_effort"),
            "HTTP 400 on thinking hint retries cleanly without hint, strips <think>, and caches unsupported hint");

        // 3. HTTP 422 fallback retry + sticky unsupported cache (Qwen3)
        var qwenSentBodies = new List<JsonObject>();
        using var qwenHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            qwenSentBodies.Add(obj);
            if (obj.ContainsKey("enable_thinking"))
                return JsonReply(HttpStatusCode.UnprocessableEntity, """{"error":{"message":"enable_thinking unsupported"}}""");
            return JsonReply(HttpStatusCode.OK, OpenAiReply("晚安"));
        }));
        var qwenSettings = new TranslationSettings
        {
            Endpoint = "https://dashscope.aliyuncs.com/compatible-mode/v1",
            Model = "qwen3.8-flash",
        };
        var qwenClient = new TranslationClient(data, "hint-422", qwenSettings, game, "test-key", qwenHttp);
        string first422 = await qwenClient.TranslateAsync("おやすみ", false, token);
        string second422 = await qwenClient.TranslateAsync("またね", false, token);
        check(first422 == "晚安" && second422 == "晚安" &&
              qwenSentBodies.Count == 3 &&
              qwenSentBodies[0]["enable_thinking"]?.GetValue<bool>() == false &&
              !qwenSentBodies[1].ContainsKey("enable_thinking") &&
              !qwenSentBodies[2].ContainsKey("enable_thinking"),
            "HTTP 422 on thinking hint retries cleanly without hint and remembers unsupported model");

        TranslationClient.ResetUnsupportedThinkingHints();

        // 4. Batch prefetch parsing strategies
        var pBracket = TranslationClient.ParseBatchTranslatedText("<think>plan</think>\n[1] 第一句\n[2] 第二句\n[3] 第三句", 3);
        check(pBracket.Count == 3 && pBracket[0] == "第一句" && pBracket[1] == "第二句" && pBracket[2] == "第三句",
            "batch parser handles [N] tags with <think> block stripped");

        var pInline = TranslationClient.ParseBatchTranslatedText("【1】甲 【2】乙", 2);
        check(pInline.Count == 2 && pInline[0] == "甲" && pInline[1] == "乙",
            "batch parser handles inline full-width bracket tags");

        var pCutoff = TranslationClient.ParseBatchTranslatedText("[1] 第一句\n[2] 第二句\n[3] 多余行\n[1] 重复", 2);
        check(pCutoff.Count == 2 && pCutoff[0] == "第一句" && pCutoff[1] == "第二句",
            "batch parser stops before out-of-range and restarted duplicate tags");

        var pNumbered = TranslationClient.ParseBatchTranslatedText("1. 早上好\n2. 晚上好", 2);
        check(pNumbered.Count == 2 && pNumbered[0] == "早上好" && pNumbered[1] == "晚上好",
            "batch parser handles numbered list output");

        var pJsonArr = TranslationClient.ParseBatchTranslatedText("```json\n[\"一\", \"二\"]\n```", 2);
        check(pJsonArr.Count == 2 && pJsonArr[0] == "一" && pJsonArr[1] == "二",
            "batch parser handles fenced JSON array output");

        var pJsonObj = TranslationClient.ParseBatchTranslatedText("""{"1":"甲","2":"乙"}""", 2);
        check(pJsonObj.Count == 2 && pJsonObj[0] == "甲" && pJsonObj[1] == "乙",
            "batch parser handles 1-based JSON object output");

        var pPlainAllowed = TranslationClient.ParseBatchTranslatedText("甲\n乙", 2, allowPlainLineFallback: true);
        var pPlainDenied = TranslationClient.ParseBatchTranslatedText("甲\n乙", 2, allowPlainLineFallback: false);
        check(pPlainAllowed.Count == 2 && pPlainAllowed[0] == "甲" && pPlainAllowed[1] == "乙" && pPlainDenied.Count == 0,
            "batch parser respects allowPlainLineFallback flag");

        // 5. Batch prefetch coalescing (8 lines -> 2 batched requests of 6+2, empty history, instant cache hits)
        var batchBodies = new List<JsonObject>();
        var batchLock = new object();
        using var batchHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            lock (batchLock)
                batchBodies.Add(obj);
            var msgs = obj["messages"]!.AsArray();
            string user = msgs[^1]!["content"]!.GetValue<string>();
            var replyLines = user.Split('\n').Select(line =>
            {
                int close = line.IndexOf(']');
                if (line.StartsWith('[') && close > 1)
                    return $"{line[..(close + 1)]} 译:{line[(close + 1)..].Trim()}";
                return $"译:{line}";
            });
            return JsonReply(HttpStatusCode.OK, OpenAiReply(string.Join("\n", replyLines)));
        }));
        var batchSettings = new TranslationSettings
        {
            Endpoint = "http://127.0.0.1:8080/v1",
            Model = "local-model",
            PrefetchCount = 16,
            ContextTurns = 4,
        };
        var batchClient = new TranslationClient(data, "batch-coalesce", batchSettings, game, "", batchHttp);
        // Seed history with a real translate first so we prove prefetch does NOT include stale history.
        check(await batchClient.TranslateAsync("历史台词", false, token) == "译:历史台词",
            "seed translation populates history before prefetch");
        int beforePrefetchRequests = batchBodies.Count;
        string[] eightLines = ["行1", "行2", "行3", "行4", "行5", "行6", "行7", "行8"];
        string payload8 = string.Join(TranslationClient.PrefetchSeparator, eightLines);
        // Two overlapping calls with identical payload must coalesce in-flight work.
        await Task.WhenAll(
            batchClient.PrefetchBatchAsync(payload8, token),
            batchClient.PrefetchBatchAsync(payload8, token));

        int prefetchRequests;
        bool allPrefetchHaveEmptyHistory;
        lock (batchLock)
        {
            var pfBodies = batchBodies.Skip(beforePrefetchRequests).ToList();
            prefetchRequests = pfBodies.Count;
            allPrefetchHaveEmptyHistory = pfBodies.All(b => b["messages"]!.AsArray().Count == 2);
        }
        bool allEightCached = true;
        foreach (string line in eightLines)
        {
            if (await batchClient.TranslateAsync(line, cacheOnly: true, token) != $"译:{line}")
                allEightCached = false;
        }
        check(prefetchRequests == 2 && allPrefetchHaveEmptyHistory && allEightCached,
            $"batched prefetch coalesces 8 lines into 2 requests (got {prefetchRequests}) with empty history and caches all 8");

        // 6. Batch parse failure falls back cleanly to single-line requests for missing items
        int fallbackRequests = 0;
        using var fallbackHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            Interlocked.Increment(ref fallbackRequests);
            var obj = JsonNode.Parse(body)!.AsObject();
            string user = obj["messages"]!.AsArray()[^1]!["content"]!.GetValue<string>();
            if (user.Contains("[1]") && user.Contains("[2]"))
                return JsonReply(HttpStatusCode.OK, OpenAiReply("[1] 批量成功1")); // omits [2] and [3]
            return JsonReply(HttpStatusCode.OK, OpenAiReply("单行:" + user));
        }));
        var fallbackClient = new TranslationClient(data, "batch-fallback", batchSettings, game, "", fallbackHttp);
        string payload3 = string.Join(TranslationClient.PrefetchSeparator, new[] { "甲", "乙", "丙" });
        await fallbackClient.PrefetchBatchAsync(payload3, token);
        string fb1 = await fallbackClient.TranslateAsync("甲", cacheOnly: true, token);
        string fb2 = await fallbackClient.TranslateAsync("乙", cacheOnly: true, token);
        string fb3 = await fallbackClient.TranslateAsync("丙", cacheOnly: true, token);
        check(fb1 == "批量成功1" && fb2 == "单行:乙" && fb3 == "单行:丙" && Volatile.Read(ref fallbackRequests) == 3,
            "partial batch output caches parsed lines and falls back to single-line only for missing lines");

        Console.WriteLine("Portable translation checks exercised: fast-thinking hints, 400/422 fallback, batch parsing, coalescing, and single-line fallback.");
    }

    internal static async Task RunAsync(string root, Action<bool, string> check)
    {
        await RunPortableAsync(root, check);
        using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        var token = deadline.Token;
        using var listener = new TcpListener(IPAddress.Loopback, 0);
        listener.Start();
        int port = ((IPEndPoint)listener.LocalEndpoint).Port;
        var requests = new List<(string Route, string Authorization, string Content)>();
        var endpoint = ServeAsync();
        string data = Path.Combine(root, "translation");
        var game = new GameTranslation(TranslationMode.InGame, "日本語", "简体中文", "ランス=兰斯");
        var settings = new TranslationSettings { Endpoint = $"http://127.0.0.1:{port}/v1/", Model = "local-model" };
        string Instance(string folder) => GameTranslation.InstanceKey(new GameEntry
        {
            Id = "same-title", Title = "Same Title", FolderPath = Path.Combine(root, folder), Engine = GameEngine.System3,
        });
        string first = Instance("first");
        string second = Instance("second");
        settings.Games[first] = game;
        settings.Save(data);
        settings = TranslationSettings.Load(data);
        check(settings.ForGame(first) == game && settings.ForGame(second).Mode == TranslationMode.Off &&
            GameTranslation.Supports(GameEngine.System4) && GameTranslation.Supports(GameEngine.System35) &&
            GameTranslation.Supports(GameEngine.System3) && !GameTranslation.Supports(GameEngine.Unknown),
            "translation settings isolate instances and expose only supported engines");

        var client = new TranslationClient(data, "a", settings, game, "mock-key");
        check(await client.TestAsync(token) == "测试成功", "translation connection test parses an OpenAI-compatible response");
        check(await client.TranslateAsync("未翻訳", true, token) == "", "cache-only miss returns without sending game text");

        using var injectLifetime = CancellationTokenSource.CreateLinkedTokenSource(token);
        var session = new TranslationSession();
        var launch = new ProcessStartInfo();
        session.ConfigureLaunch(launch, game.Mode, 20);
        var serveInject = session.RunAsync(client, game.Mode, null, injectLifetime.Token);
        check(await SendAsync(launch, "Iランス", true) == "兰斯", "injection pipe returns translated UTF-8 to the engine");
        check(await SendAsync(launch, "Cランス", true) == "兰斯", "skip mode returns the cached translation");
        check(await new TranslationClient(data, "b", settings, game, "").TranslateAsync("ランス", true, token) == "",
            "a separate installation cannot read another installation's cached translation");
        await injectLifetime.CancelAsync();
        await serveInject;

        var subtitleSource = new TaskCompletionSource<(string, string)>(TaskCreationOptions.RunContinuationsAsynchronously);
        using var subtitleLifetime = CancellationTokenSource.CreateLinkedTokenSource(token);
        var subtitles = new TranslationSession();
        var subtitleLaunch = new ProcessStartInfo();
        subtitles.ConfigureLaunch(subtitleLaunch, TranslationMode.Subtitles, 20);
        void ShowSubtitle(string source, string output) => subtitleSource.TrySetResult((source, output));
        var serveSubtitles = subtitles.RunAsync(client, TranslationMode.Subtitles, ShowSubtitle, subtitleLifetime.Token);
        check(launch.Environment[TranslationSession.PipeVariable] != subtitleLaunch.Environment[TranslationSession.PipeVariable],
            "each native process has a distinct translation channel");
        await SendAsync(subtitleLaunch, "S次の台詞", false);
        check(await subtitleSource.Task.WaitAsync(token) == ("次の台詞", "下一句"), "subtitle pipe emits a source/translation pair");

        subtitleSource = new(TaskCreationOptions.RunContinuationsAsynchronously);
        await subtitles.SetSubtitlePausedAsync(true, client, ShowSubtitle, subtitleLifetime.Token);
        await SendAsync(subtitleLaunch, "S一時停止", false);
        check(await subtitleSource.Task.WaitAsync(token) == ("一時停止", "") && requests.Count == 3,
            "paused subtitles surface original text without contacting the endpoint");

        subtitleSource = new(TaskCreationOptions.RunContinuationsAsynchronously);
        await subtitles.SetSubtitlePausedAsync(false, client, ShowSubtitle, subtitleLifetime.Token);
        check(await subtitleSource.Task.WaitAsync(token) == ("一時停止", "继续翻译") && requests.Count == 4,
            "resuming translates the latest pending line");

        subtitleSource = new(TaskCreationOptions.RunContinuationsAsynchronously);
        await subtitles.RetranslateSubtitleAsync(client, ShowSubtitle, subtitleLifetime.Token);
        check(await subtitleSource.Task.WaitAsync(token) == ("一時停止", "重新翻译") && requests.Count == 5,
            "retranslate makes one new request for the current cached subtitle");
        check(await client.TranslateAsync("一時停止", true, token) == "重新翻译" && requests.Count == 5,
            "retranslate overwrites the cached translation used by injection");

        await subtitleLifetime.CancelAsync();
        await serveSubtitles;
        await endpoint;
        check(requests.All(r => r.Route == "POST /v1/chat/completions HTTP/1.1" && r.Authorization == "Bearer mock-key"),
            "provider receives the normalized OpenAI path and bearer token");
        using var last = JsonDocument.Parse(requests[2].Content);
        var messages = last.RootElement.GetProperty("messages");
        check(last.RootElement.GetProperty("model").GetString() == "local-model" &&
              Math.Abs(last.RootElement.GetProperty("temperature").GetDouble() - 0.2) < 0.001 &&
              messages[0].GetProperty("content").GetString()!.Contains("ランス=兰斯") &&
              messages[1].GetProperty("content").GetString() == "ランス" &&
              messages[2].GetProperty("content").GetString() == "兰斯",
            "request contains model, temperature, per-game glossary and session history");

        // Rolling prefetch ('P') batch over Named Pipe: non-blocking return, PrefetchCount cap,
        // deduplication across duplicate/overlapping lines, custom temperature, and instant 'C'/'I' cache hits.
        using var prefetchListener = new TcpListener(IPAddress.Loopback, 0);
        prefetchListener.Start();
        int prefetchPort = ((IPEndPoint)prefetchListener.LocalEndpoint).Port;
        var prefetchBodies = new List<string>();
        var prefetchBodyLock = new object();
        int prefetchHits = 0;
        using var prefetchServerCts = CancellationTokenSource.CreateLinkedTokenSource(token);
        var prefetchServer = ServePrefetchAsync(prefetchListener, prefetchBodies, prefetchBodyLock, () => Interlocked.Increment(ref prefetchHits), prefetchServerCts.Token);

        var prefetchSettings = new TranslationSettings
        {
            Endpoint = $"http://127.0.0.1:{prefetchPort}/v1/",
            Model = "local-model",
            Temperature = 0.35,
            PrefetchCount = 2,
        };
        var prefetchClient = new TranslationClient(data, "prefetch-inst", prefetchSettings, game, "mock-key");
        using var prefetchLifetime = CancellationTokenSource.CreateLinkedTokenSource(token);
        var prefetchSession = new TranslationSession();
        var prefetchLaunch = new ProcessStartInfo();
        prefetchSession.ConfigureLaunch(prefetchLaunch, TranslationMode.InGame, 20);
        var servePrefetchPipe = prefetchSession.RunAsync(prefetchClient, TranslationMode.InGame, null, prefetchLifetime.Token);

        string batchPayload = "P" + string.Join(TranslationClient.PrefetchSeparator, new[] { "先読み1", "先読み1", "先読み2", "先読み3" });
        await SendAsync(prefetchLaunch, batchPayload, false);
        await SendAsync(prefetchLaunch, batchPayload, false);

        string hit1 = "";
        string hit2 = "";
        var waitUntil = DateTime.UtcNow + TimeSpan.FromSeconds(5);
        while (DateTime.UtcNow < waitUntil && (hit1.Length == 0 || hit2.Length == 0))
        {
            if (hit1.Length == 0)
                hit1 = await SendAsync(prefetchLaunch, "C先読み1", true);
            if (hit2.Length == 0)
                hit2 = await SendAsync(prefetchLaunch, "C先読み2", true);
            if (hit1.Length == 0 || hit2.Length == 0)
                await Task.Delay(25, token);
        }
        string hit3Cached = await SendAsync(prefetchLaunch, "C先読み3", true);
        string hit2Inject = await SendAsync(prefetchLaunch, "I先読み2", true);

        await prefetchLifetime.CancelAsync();
        await servePrefetchPipe;
        await prefetchServerCts.CancelAsync();
        prefetchListener.Stop();
        try { await prefetchServer; } catch { }

        bool allPrefetchTempsMatch;
        lock (prefetchBodyLock)
        {
            allPrefetchTempsMatch = prefetchBodies.Count == 1 && prefetchBodies.All(body =>
            {
                using var doc = JsonDocument.Parse(body);
                return Math.Abs(doc.RootElement.GetProperty("temperature").GetDouble() - 0.35) < 0.001 &&
                       doc.RootElement.GetProperty("messages").GetArrayLength() == 2;
            });
        }
        check(hit1 == "预读1" && hit2 == "预读2" && hit2Inject == "预读2" && hit3Cached == "" &&
              Volatile.Read(ref prefetchHits) == 1 && allPrefetchTempsMatch,
            "prefetch 'P' batch coalesces into 1 batched request with deduplication, PrefetchCount limit, and temperature");

        Console.WriteLine("Translation loopback exercised: endpoint, settings, cache, injection IPC, prefetch 'P', and subtitle IPC.");

        static async Task ServePrefetchAsync(
            TcpListener tcp,
            List<string> bodies,
            object bodyLock,
            Action onHit,
            CancellationToken ct)
        {
            var map = new Dictionary<string, string>(StringComparer.Ordinal)
            {
                ["先読み1"] = "预读1",
                ["先読み2"] = "预读2",
                ["先読み3"] = "预读3",
            };
            var workers = new List<Task>();
            try
            {
                while (!ct.IsCancellationRequested)
                {
                    TcpClient socket = await tcp.AcceptTcpClientAsync(ct);
                    workers.Add(Task.Run(async () =>
                    {
                        using (socket)
                        using (var stream = socket.GetStream())
                        using (var reader = new StreamReader(stream, Encoding.UTF8, leaveOpen: true))
                        {
                            _ = await reader.ReadLineAsync(ct);
                            int length = 0;
                            while (await reader.ReadLineAsync(ct) is { Length: > 0 } header)
                            {
                                if (header.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase))
                                    length = int.Parse(header["Content-Length:".Length..]);
                            }
                            var bodyChars = new char[length];
                            int read = await reader.ReadBlockAsync(bodyChars, ct);
                            string body = new(bodyChars, 0, read);
                            lock (bodyLock)
                                bodies.Add(body);
                            onHit();

                            using var reqDoc = JsonDocument.Parse(body);
                            var msgs = reqDoc.RootElement.GetProperty("messages");
                            string userText = msgs[msgs.GetArrayLength() - 1].GetProperty("content").GetString() ?? "";
                            string translated;
                            if (userText.StartsWith("[1] ", StringComparison.Ordinal))
                            {
                                var replyLines = userText.Split('\n').Select(line =>
                                {
                                    int close = line.IndexOf(']');
                                    if (line.StartsWith('[') && close > 1)
                                    {
                                        string tag = line[..(close + 1)];
                                        string src = line[(close + 1)..].Trim();
                                        return $"{tag} {(map.TryGetValue(src, out var t) ? t : "未知")}";
                                    }
                                    return line;
                                });
                                translated = string.Join("\n", replyLines);
                            }
                            else
                            {
                                translated = map.TryGetValue(userText, out var t) ? t : "未知";
                            }
                            var output = JsonSerializer.Serialize(new { choices = new[] { new { message = new { content = translated } } } });
                            await stream.WriteAsync(Encoding.UTF8.GetBytes(
                                $"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: {Encoding.UTF8.GetByteCount(output)}\r\n\r\n{output}"), ct);
                        }
                    }, CancellationToken.None));
                }
            }
            catch (OperationCanceledException) { }
            catch (SocketException) { }
            catch (ObjectDisposedException) { }
            finally
            {
                try { await Task.WhenAll(workers); } catch { }
            }
        }

        async Task<string> SendAsync(ProcessStartInfo info, string line, bool readReply)
        {
            using var pipe = new NamedPipeClientStream(".", info.Environment[TranslationSession.PipeVariable]!, PipeDirection.InOut, PipeOptions.Asynchronous);
            await pipe.ConnectAsync(token);
            await pipe.WriteAsync(Encoding.UTF8.GetBytes(line), token);
            if (!readReply)
                return "";
            var reply = new byte[8192];
            return Encoding.UTF8.GetString(reply, 0, await pipe.ReadAsync(reply, token));
        }

        async Task ServeAsync()
        {
            foreach (string translation in new[] { "测试成功", "兰斯", "下一句", "继续翻译", "重新翻译" })
            {
                using var socket = await listener.AcceptTcpClientAsync(token);
                using var stream = socket.GetStream();
                using var reader = new StreamReader(stream, Encoding.UTF8, leaveOpen: true);
                string route = (await reader.ReadLineAsync(token))!;
                string authorization = "";
                int length = 0;
                while (await reader.ReadLineAsync(token) is { Length: > 0 } header)
                {
                    if (header.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase))
                        length = int.Parse(header["Content-Length:".Length..]);
                    if (header.StartsWith("Authorization:", StringComparison.OrdinalIgnoreCase))
                        authorization = header["Authorization:".Length..].Trim();
                }
                var body = new char[length];
                await reader.ReadBlockAsync(body, token);
                requests.Add((route, authorization, new string(body)));
                var output = JsonSerializer.Serialize(new { choices = new[] { new { message = new { content = translation } } } });
                await stream.WriteAsync(Encoding.UTF8.GetBytes(
                    $"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: {Encoding.UTF8.GetByteCount(output)}\r\n\r\n{output}"), token);
            }
        }
    }
}
