using System.Diagnostics;
using System.IO.Pipes;
using System.Net;
using System.Net.Http.Headers;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using AliceHub.Core;

internal static class TranslationTests
{
    private sealed class FakeTimeProvider : TimeProvider
    {
        private DateTimeOffset _utcNow = new(2026, 1, 1, 0, 0, 0, TimeSpan.Zero);
        public override DateTimeOffset GetUtcNow() => _utcNow;
        public void Advance(TimeSpan delta) => _utcNow += delta;
    }

    private sealed class ScriptedReadStream(
        Queue<(byte[] Bytes, TimeSpan AdvanceBefore)> frames,
        FakeTimeProvider clock) : Stream
    {
        private byte[]? _current;
        private int _offset;

        public override bool CanRead => true;
        public override bool CanSeek => false;
        public override bool CanWrite => false;
        public override long Length => throw new NotSupportedException();
        public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
        public override void Flush() { }
        public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
        public override void SetLength(long value) => throw new NotSupportedException();
        public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

        public override int Read(byte[] buffer, int offset, int count) =>
            ReadAsync(buffer.AsMemory(offset, count), CancellationToken.None).GetAwaiter().GetResult();

        public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
        {
            cancellationToken.ThrowIfCancellationRequested();
            if (_current is null || _offset >= _current.Length)
            {
                if (frames.Count == 0)
                    return ValueTask.FromResult(0);
                var next = frames.Dequeue();
                if (next.AdvanceBefore > TimeSpan.Zero)
                    clock.Advance(next.AdvanceBefore);
                _current = next.Bytes;
                _offset = 0;
            }
            int take = Math.Min(buffer.Length, _current.Length - _offset);
            _current.AsMemory(_offset, take).CopyTo(buffer);
            _offset += take;
            return ValueTask.FromResult(take);
        }

        public static HttpResponseMessage CreateSseResponse(
            IEnumerable<(string Line, int AdvanceMs)> frames,
            FakeTimeProvider clock)
        {
            var q = new Queue<(byte[], TimeSpan)>();
            foreach (var (line, ms) in frames)
                q.Enqueue((Encoding.UTF8.GetBytes(line), TimeSpan.FromMilliseconds(ms)));
            var content = new StreamContent(new ScriptedReadStream(q, clock));
            content.Headers.ContentType = new MediaTypeHeaderValue("text/event-stream") { CharSet = "utf-8" };
            return new HttpResponseMessage(HttpStatusCode.OK) { Content = content };
        }
    }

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

    private sealed class AsyncStubHttpHandler(Func<HttpRequestMessage, string, CancellationToken, Task<HttpResponseMessage>> responder)
        : HttpMessageHandler
    {
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
        {
            string body = request.Content is null
                ? ""
                : await request.Content.ReadAsStringAsync(cancellationToken).ConfigureAwait(false);
            return await responder(request, body, cancellationToken).ConfigureAwait(false);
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

        // 7. PrefetchWindowPlanner unit checks & steady-state click holding until 8 uncached lines accumulate
        check(PrefetchWindowPlanner.ComputeRefillStep(0) == 0 &&
              PrefetchWindowPlanner.ComputeRefillStep(2) == 2 &&
              PrefetchWindowPlanner.ComputeRefillStep(4) == 4 &&
              PrefetchWindowPlanner.ComputeRefillStep(8) == 4 &&
              PrefetchWindowPlanner.ComputeRefillStep(12) == 6 &&
              PrefetchWindowPlanner.ComputeRefillStep(16) == 8 &&
              PrefetchWindowPlanner.ComputeRefillStep(32) == 8,
            "PrefetchWindowPlanner.ComputeRefillStep matches rolling batch step schedule");

        var cold16 = PrefetchWindowPlanner.ComputePlan(16, Enumerable.Repeat(false, 16).ToList(), availableSlots: 3);
        var cold24 = PrefetchWindowPlanner.ComputePlan(24, Enumerable.Repeat(false, 24).ToList(), availableSlots: 3);
        bool steadyHoldAll = true;
        for (int uncached = 1; uncached <= 7; uncached++)
        {
            var flags = Enumerable.Repeat(true, 16 - uncached).Concat(Enumerable.Repeat(false, uncached)).ToList();
            var p = PrefetchWindowPlanner.ComputePlan(16, flags, availableSlots: 3);
            if (p.ChunkSizes.Count != 0)
                steadyHoldAll = false;
        }
        var steadyFire8 = PrefetchWindowPlanner.ComputePlan(16, Enumerable.Repeat(true, 8).Concat(Enumerable.Repeat(false, 8)).ToList(), availableSlots: 3);
        var lowRunway = PrefetchWindowPlanner.ComputePlan(16, Enumerable.Repeat(true, 5).Concat(Enumerable.Repeat(false, 3)).ToList(), availableSlots: 3);
        var endWindowLow = PrefetchWindowPlanner.ComputePlan(16, Enumerable.Repeat(true, 7).Concat(Enumerable.Repeat(false, 1)).ToList(), availableSlots: 3);
        check(cold16.ChunkSizes.SequenceEqual(new[] { 4, 8, 4 }) && !cold16.HasOverflow &&
              cold24.ChunkSizes.SequenceEqual(new[] { 4, 8, 8 }) && cold24.HasOverflow &&
              steadyHoldAll &&
              steadyFire8.ChunkSizes.SequenceEqual(new[] { 8 }) && !steadyFire8.HasOverflow &&
              lowRunway.ChunkSizes.SequenceEqual(new[] { 3 }) &&
              endWindowLow.ChunkSizes.SequenceEqual(new[] { 1 }),
            "PrefetchWindowPlanner holds steady-state clicks until 8 uncached accumulate and immediately refills when runway < 8");

        // End-to-end rolling window gameplay simulation with PrefetchBatchAsync
        var plannerBodies = new List<JsonObject>();
        var plannerLock = new object();
        using var plannerHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            lock (plannerLock)
                plannerBodies.Add(obj);
            string user = obj["messages"]!.AsArray()[^1]!["content"]!.GetValue<string>();
            var replyLines = user.Split('\n').Select(line =>
            {
                int close = line.IndexOf(']');
                if (line.StartsWith('[') && close > 1)
                    return $"{line[..(close + 1)]} T:{line[(close + 1)..].Trim()}";
                return $"T:{line}";
            });
            return JsonReply(HttpStatusCode.OK, OpenAiReply(string.Join("\n", replyLines)));
        }));
        var plannerClient = new TranslationClient(data, "planner-rolling", batchSettings, game, "", plannerHttp);
        string[] scriptLines = Enumerable.Range(0, 30).Select(i => $"台词{i}").ToArray();
        // Cold start 16 lines -> 3 batch requests ([4, 8, 4])
        await plannerClient.PrefetchBatchAsync(string.Join(TranslationClient.PrefetchSeparator, scriptLines[0..16]), token);
        int afterColdCount;
        lock (plannerLock)
            afterColdCount = plannerBodies.Count;
        // Clicks 1..7 slide window by 1 line each (runway 15..9 >= 8, uncached 1..7 < 8) -> MUST HOLD (0 requests!)
        for (int click = 1; click <= 7; click++)
            await plannerClient.PrefetchBatchAsync(string.Join(TranslationClient.PrefetchSeparator, scriptLines[click..(click + 16)]), token);
        int afterSevenClicks;
        lock (plannerLock)
            afterSevenClicks = plannerBodies.Count;
        // Click 8 -> runway == 8, uncached == 8 -> fires 1 single 8-line batch request!
        await plannerClient.PrefetchBatchAsync(string.Join(TranslationClient.PrefetchSeparator, scriptLines[8..24]), token);
        int afterEighthClick;
        bool eighthBatchHasAll8;
        lock (plannerLock)
        {
            afterEighthClick = plannerBodies.Count;
            string lastBatchUser = plannerBodies[^1]["messages"]!.AsArray()[^1]!["content"]!.GetValue<string>();
            eighthBatchHasAll8 = lastBatchUser.Contains("[1] 台词16") && lastBatchUser.Contains("[8] 台词23");
        }
        // Low runway jump (4 cached + 3 uncached) -> refills immediately in 1 batch!
        await plannerClient.PrefetchBatchAsync(string.Join(TranslationClient.PrefetchSeparator, scriptLines[20..27]), token);
        int afterLowRunway;
        lock (plannerLock)
            afterLowRunway = plannerBodies.Count;
        // Urgent TranslateAsync translates immediately without holding!
        string urgentResult = await plannerClient.TranslateAsync("紧急台词", false, token);
        check(afterColdCount == 3 &&
              afterSevenClicks == 3 &&
              afterEighthClick == 4 &&
              eighthBatchHasAll8 &&
              afterLowRunway == 5 &&
              urgentResult == "T:紧急台词" &&
              await plannerClient.TranslateAsync("台词23", cacheOnly: true, token) == "T:台词23" &&
              await plannerClient.TranslateAsync("台词26", cacheOnly: true, token) == "T:台词26",
            "PrefetchBatchAsync holds steady-state clicks 1..7, fires one 8-line batch on click 8, refills immediately on low runway, and never delays urgent lines");

        // 8. Static system prompt for KV prefix cache + proportional max_tokens + 400/422 fallback
        check(TranslationClient.ComputeSingleMaxTokens("hi") == 256 &&
              TranslationClient.ComputeSingleMaxTokens(new string('あ', 50)) == 392 &&
              TranslationClient.ComputeSingleMaxTokens(new string('あ', 1000)) == 2048 &&
              TranslationClient.ComputeBatchMaxTokens(["a", "b"]) == 512 &&
              TranslationClient.ComputeBatchMaxTokens([new string('あ', 40), new string('い', 60)]) == 784 &&
              TranslationClient.ComputeBatchMaxTokens(Enumerable.Repeat(new string('あ', 300), 8).ToArray()) == 4096,
            "Proportional max_tokens formulas match single [256..2048] and batch [512..4096] bounds");

        var kvBodies = new List<JsonObject>();
        using var kvHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            kvBodies.Add(obj);
            string user = obj["messages"]!.AsArray()[^1]!["content"]!.GetValue<string>();
            return JsonReply(HttpStatusCode.OK, OpenAiReply("译:" + user));
        }));
        var kvSettings = new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "kv-model", ContextTurns = 4 };
        var kvClient = new TranslationClient(data, "kv-cache-check", kvSettings, game, "k", kvHttp);
        string sLine1 = new('a', 50);
        string sLine2 = new('b', 100);
        string sLine3 = new('c', 200);
        _ = await kvClient.TranslateAsync(sLine1, false, token);
        _ = await kvClient.TranslateAsync(sLine2, false, token);
        _ = await kvClient.TranslateAsync(sLine3, false, token);
        string sys0 = kvBodies[0]["messages"]!.AsArray()[0]!["content"]!.GetValue<string>();
        string sys1 = kvBodies[1]["messages"]!.AsArray()[0]!["content"]!.GetValue<string>();
        string sys2 = kvBodies[2]["messages"]!.AsArray()[0]!["content"]!.GetValue<string>();
        check(kvBodies.Count == 3 &&
              sys0 == sys1 && sys1 == sys2 &&
              kvBodies[0]["messages"]!.AsArray().Count == 2 &&
              kvBodies[1]["messages"]!.AsArray().Count == 4 &&
              kvBodies[2]["messages"]!.AsArray().Count == 6 &&
              kvBodies[0]["max_tokens"]?.GetValue<int>() == TranslationClient.ComputeSingleMaxTokens(sLine1) &&
              kvBodies[1]["max_tokens"]?.GetValue<int>() == TranslationClient.ComputeSingleMaxTokens(sLine2) &&
              kvBodies[2]["max_tokens"]?.GetValue<int>() == TranslationClient.ComputeSingleMaxTokens(sLine3) &&
              kvBodies.All(b => b["stream"]?.GetValue<bool>() == false),
            "system prompt stays byte-identical across lines while history grows in user/assistant turns and max_tokens scales proportionally");

        // HTTP 400/422 max_tokens fallback + sticky disable (plus keeping thinking hint when only max_tokens rejected)
        TranslationClient.ResetUnsupportedThinkingHints();
        var maxTok400Bodies = new List<JsonObject>();
        using var maxTok400Http = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            maxTok400Bodies.Add(obj);
            if (obj.ContainsKey("max_tokens"))
                return JsonReply(HttpStatusCode.BadRequest, """{"error":{"message":"Unsupported parameter: max_tokens"}}""");
            return JsonReply(HttpStatusCode.OK, OpenAiReply("无上限400"));
        }));
        var maxTok400Client = new TranslationClient(
            data, "maxtok-400",
            new TranslationSettings { Endpoint = "https://generativelanguage.googleapis.com/v1beta/openai", Model = "gemini-3.8-flash" },
            game, "k", maxTok400Http);
        string mt400a = await maxTok400Client.TranslateAsync("句子一", false, token);
        string mt400b = await maxTok400Client.TranslateAsync("句子二", false, token);
        check(mt400a == "无上限400" && mt400b == "无上限400" &&
              maxTok400Bodies.Count == 3 &&
              maxTok400Bodies[0].ContainsKey("max_tokens") &&
              maxTok400Bodies[0]["reasoning_effort"]?.GetValue<string>() == "none" &&
              !maxTok400Bodies[1].ContainsKey("max_tokens") &&
              maxTok400Bodies[1]["reasoning_effort"]?.GetValue<string>() == "none" &&
              !maxTok400Bodies[2].ContainsKey("max_tokens"),
            "HTTP 400 on max_tokens strips max_tokens while preserving thinking hint and caches unsupported max_tokens");

        var maxTok422Bodies = new List<JsonObject>();
        using var maxTok422Http = new HttpClient(new StubHttpHandler((_, body, _) =>
        {
            var obj = JsonNode.Parse(body)!.AsObject();
            maxTok422Bodies.Add(obj);
            if (obj.ContainsKey("max_tokens"))
                return JsonReply(HttpStatusCode.UnprocessableEntity, """{"error":{"message":"invalid field"}}""");
            return JsonReply(HttpStatusCode.OK, OpenAiReply("无上限422"));
        }));
        var maxTok422Client = new TranslationClient(
            data, "maxtok-422",
            new TranslationSettings { Endpoint = "https://api.openai.com/v1", Model = "gpt-5-strict" },
            game, "k", maxTok422Http);
        string mt422a = await maxTok422Client.TranslateAsync("句子三", false, token);
        string mt422b = await maxTok422Client.TranslateAsync("句子四", false, token);
        check(mt422a == "无上限422" && mt422b == "无上限422" &&
              maxTok422Bodies.Count == 3 &&
              maxTok422Bodies[0].ContainsKey("max_tokens") &&
              !maxTok422Bodies[1].ContainsKey("max_tokens") &&
              !maxTok422Bodies[2].ContainsKey("max_tokens"),
            "HTTP 422 on max_tokens retries without max_tokens and remembers unsupported model");
        TranslationClient.ResetUnsupportedThinkingHints();

        // 9. HTTP 401/403 Auth Circuit Breaker, HTTP 429 Backoff (Retry-After + exponential up to 30s), & Per-Key Failure TTL
        {
            var clock = new FakeTimeProvider();
            int authHttpCalls = 0;
            HttpStatusCode authStatus = HttpStatusCode.Unauthorized;
            bool authAllowOk = false;
            using var authHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
            {
                Interlocked.Increment(ref authHttpCalls);
                if (authAllowOk)
                    return JsonReply(HttpStatusCode.OK, OpenAiReply("认证恢复"));
                return JsonReply(authStatus, """{"error":{"message":"invalid api key"}}""");
            }));
            var authStatuses = new List<string?>();
            var authClient = new TranslationClient(
                data, "auth-cb",
                new TranslationSettings { Endpoint = "https://api.deepseek.com/v1", Model = "deepseek-flash" },
                game, "bad-key", authHttp, clock);
            authClient.StatusChanged += msg => authStatuses.Add(msg);

            // Seed one cached line before auth fails so we verify cache hits still work while auth-paused.
            authAllowOk = true;
            check(await authClient.TranslateAsync("已缓存句", false, token) == "认证恢复", "seed cached line before auth failure");
            authAllowOk = false;
            int callsAfterSeed = Volatile.Read(ref authHttpCalls);

            HttpStatusCode? firstErr = null;
            try { await authClient.TranslateAsync("未缓存1", false, token); }
            catch (HttpRequestException ex) { firstErr = ex.StatusCode; }

            HttpStatusCode? pausedErr = null;
            try { await authClient.TranslateAsync("未缓存2", false, token); }
            catch (HttpRequestException ex) { pausedErr = ex.StatusCode; }

            await authClient.PrefetchBatchAsync("预读A\u001e预读B", token);
            string cachedWhilePaused = await authClient.TranslateAsync("已缓存句", false, token);

            // Same credentials must NOT clear auth pause
            authClient.UpdateCredentials("https://api.deepseek.com/v1", "bad-key");
            bool stillPausedSameCreds = authClient.IsAuthPaused;

            // Changed key MUST clear auth pause immediately
            authAllowOk = true;
            authClient.UpdateCredentials("https://api.deepseek.com/v1", "good-key");
            bool clearedAfterKeyChange = !authClient.IsAuthPaused && authClient.LastStatusMessage is null;
            string recoveredAfterKey = await authClient.TranslateAsync("未缓存1", false, token);

            // Now test HTTP 403 cooldown + exponential progression (30s -> 60s)
            authAllowOk = false;
            authStatus = HttpStatusCode.Forbidden;
            try { await authClient.TranslateAsync("禁访1", false, token); } catch (HttpRequestException) { }
            int callsAfter403 = Volatile.Read(ref authHttpCalls);
            clock.Advance(TimeSpan.FromSeconds(29));
            try { await authClient.TranslateAsync("禁访2", false, token); } catch (HttpRequestException) { }
            int callsAt29s = Volatile.Read(ref authHttpCalls);
            clock.Advance(TimeSpan.FromSeconds(2)); // total 31s -> cooldown expired, 2nd 403 triggers 60s pause
            try { await authClient.TranslateAsync("禁访2", false, token); } catch (HttpRequestException) { }
            int callsAt31s = Volatile.Read(ref authHttpCalls);
            clock.Advance(TimeSpan.FromSeconds(59));
            try { await authClient.TranslateAsync("禁访3", false, token); } catch (HttpRequestException) { }
            int callsAt90s = Volatile.Read(ref authHttpCalls);
            clock.Advance(TimeSpan.FromSeconds(2)); // past 60s
            authAllowOk = true;
            string afterCooldown = await authClient.TranslateAsync("禁访3", false, token);

            check(firstErr == HttpStatusCode.Unauthorized &&
                  pausedErr == HttpStatusCode.Unauthorized &&
                  Volatile.Read(ref authHttpCalls) == callsAt90s + 1 &&
                  callsAfter403 == callsAfterSeed + 3 &&
                  callsAt29s == callsAfter403 &&
                  callsAt31s == callsAfter403 + 1 &&
                  callsAt90s == callsAt31s &&
                  cachedWhilePaused == "认证恢复" &&
                  stillPausedSameCreds &&
                  clearedAfterKeyChange &&
                  recoveredAfterKey == "认证恢复" &&
                  afterCooldown == "认证恢复" &&
                  authStatuses.Any(s => s is not null && s.Contains("401")) &&
                  authStatuses[^1] is null,
                "HTTP 401/403 pauses requests with clear status, preserves cache hits, resets on key change, and backs off exponentially across cooldowns");
        }

        // HTTP 429 Retry-After header + exponential backoff up to 30s
        {
            var clock = new FakeTimeProvider();
            int rateCalls = 0;
            int? retryAfterHeaderSeconds = 12;
            bool return429 = true;
            using var rateHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
            {
                Interlocked.Increment(ref rateCalls);
                if (!return429)
                    return JsonReply(HttpStatusCode.OK, OpenAiReply("限流恢复"));
                var resp = JsonReply(HttpStatusCode.TooManyRequests, """{"error":{"message":"rate limit"}}""");
                if (retryAfterHeaderSeconds.HasValue)
                    resp.Headers.RetryAfter = new RetryConditionHeaderValue(TimeSpan.FromSeconds(retryAfterHeaderSeconds.Value));
                return resp;
            }));
            var rateClient = new TranslationClient(
                data, "rate-429",
                new TranslationSettings { Endpoint = "https://api.deepseek.com/v1", Model = "deepseek-flash" },
                game, "key", rateHttp, clock);

            // 1. Honor Retry-After: 12s
            HttpStatusCode? err429 = null;
            try { await rateClient.TranslateAsync("限流1", false, token); }
            catch (HttpRequestException ex) { err429 = ex.StatusCode; }
            clock.Advance(TimeSpan.FromSeconds(11));
            await rateClient.PrefetchBatchAsync("预读1\u001e预读2", token);
            try { await rateClient.TranslateAsync("限流2", false, token); } catch (HttpRequestException) { }
            bool blockedBefore12s = Volatile.Read(ref rateCalls) == 1;

            // 2. Without Retry-After -> exponential backoff: 2s, 4s, 8s, 16s, 30s (capped at 30s)
            retryAfterHeaderSeconds = null;
            clock.Advance(TimeSpan.FromSeconds(2)); // past 12s Retry-After
            // Reset streak with a 200 OK first so we measure exact 2, 4, 8, 16, 30 sequence cleanly.
            return429 = false;
            check(await rateClient.TranslateAsync("恢复重置", false, token) == "限流恢复", "200 OK resets rate-limit streak");
            return429 = true;

            int[] expectedExpSeconds = [2, 4, 8, 16, 30, 30];
            bool expMatches = true;
            for (int i = 0; i < expectedExpSeconds.Length; i++)
            {
                int before = Volatile.Read(ref rateCalls);
                try { await rateClient.TranslateAsync($"限流指数{i}", false, token); } catch (HttpRequestException) { }
                int after = Volatile.Read(ref rateCalls);
                if (after != before + 1)
                    expMatches = false;
                // 1s before expiry must still block
                clock.Advance(TimeSpan.FromSeconds(expectedExpSeconds[i] - 1));
                try { await rateClient.TranslateAsync($"限流阻塞{i}", false, token); } catch (HttpRequestException) { }
                if (Volatile.Read(ref rateCalls) != after)
                    expMatches = false;
                // Advance past expiry
                clock.Advance(TimeSpan.FromSeconds(1));
            }

            check(err429 == HttpStatusCode.TooManyRequests && blockedBefore12s && expMatches,
                "HTTP 429 honors Retry-After header and applies exponential backoff (2, 4, 8, 16, 30s cap) without spamming prefetch");
        }

        // Per-key failure TTL (30s)
        {
            var clock = new FakeTimeProvider();
            int keyCalls = 0;
            bool failTarget = true;
            using var keyHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
            {
                Interlocked.Increment(ref keyCalls);
                var obj = JsonNode.Parse(body)!.AsObject();
                string user = obj["messages"]!.AsArray()[^1]!["content"]!.GetValue<string>();
                if (failTarget && user.Contains("坏句子"))
                    return JsonReply(HttpStatusCode.InternalServerError, """{"error":"boom"}""");
                return JsonReply(HttpStatusCode.OK, OpenAiReply("成功:" + user));
            }));
            var keyClient = new TranslationClient(
                data, "per-key-ttl",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "local-model" },
                game, "", keyHttp, clock);

            bool firstThrew = false;
            try { await keyClient.TranslateAsync("坏句子", false, token); }
            catch (HttpRequestException) { firstThrew = true; }

            clock.Advance(TimeSpan.FromSeconds(10));
            string suppressed = await keyClient.TranslateAsync("坏句子", false, token);
            await keyClient.PrefetchBatchAsync("坏句子", token);
            int callsAfterSuppressed = Volatile.Read(ref keyCalls);

            // Different line must NOT be blocked
            string healthy = await keyClient.TranslateAsync("好句子", false, token);
            int callsAfterHealthy = Volatile.Read(ref keyCalls);

            // Manual forceRefresh bypasses per-key TTL
            bool forceRefreshHit = false;
            try { await keyClient.TranslateAsync("坏句子", false, token, forceRefresh: true); }
            catch (HttpRequestException) { forceRefreshHit = true; }
            int callsAfterForce = Volatile.Read(ref keyCalls);

            // Advancing past 30s TTL allows normal retry automatically
            failTarget = false;
            clock.Advance(TimeSpan.FromSeconds(31));
            string recovered = await keyClient.TranslateAsync("坏句子", false, token);

            check(firstThrew &&
                  suppressed == "" &&
                  callsAfterSuppressed == 1 &&
                  healthy == "成功:好句子" &&
                  callsAfterHealthy == 2 &&
                  forceRefreshHit &&
                  callsAfterForce == 3 &&
                  recovered == "成功:坏句子",
                "Per-key 30s failure cooldown suppresses repeat HTTP spam on failing line while keeping other lines, forceRefresh, and post-TTL retry working");
        }

        // 10. SSE Streaming ("stream": true): delta assembly, <think> stripping, 40ms throttling, non-SSE JSON fallback, and 400 fallback
        {
            var clock = new FakeTimeProvider();
            var sseSentBodies = new List<JsonObject>();
            using var sseHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
            {
                var obj = JsonNode.Parse(body)!.AsObject();
                sseSentBodies.Add(obj);
                return ScriptedReadStream.CreateSseResponse(
                [
                    (": keep-alive\n\n", 0),
                    ("data: {\"choices\":[{\"delta\":{\"role\":\"assistant\"}}]}\n\n", 0),
                    ("data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"hidden-reason\"}}]}\n\n", 5),
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"<thi\"}}]}\n\n", 10),
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"nk>internal plan</thi\"}}]}\n\n", 10),
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"nk>你好\"}}]}\n\n", 10),
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"，\"}}]}\n\n", 10), // <40ms -> throttled
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"世界\"}}]}\n\n", 10), // <40ms -> throttled
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"！\"}}]}\n\n", 45), // >=40ms -> emitted
                    ("data: [DONE]\n\n", 0),
                ], clock);
            }));
            var sseClient = new TranslationClient(
                data, "sse-stream",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "sse-model" },
                game, "", sseHttp, clock);
            var partials = new List<string>();
            string streamedFinal = await sseClient.TranslateStreamingAsync("こんにちは世界", p => partials.Add(p), token);
            bool noThinkLeaked = partials.All(p =>
                !p.Contains("<thi", StringComparison.OrdinalIgnoreCase) &&
                !p.Contains("internal", StringComparison.OrdinalIgnoreCase) &&
                !p.Contains("hidden-reason", StringComparison.OrdinalIgnoreCase));
            check(sseSentBodies.Count == 1 &&
                  sseSentBodies[0]["stream"]?.GetValue<bool>() == true &&
                  streamedFinal == "你好，世界！" &&
                  noThinkLeaked &&
                  partials.Count == 2 &&
                  partials[0] == "你好" &&
                  partials[1] == "你好，世界！" &&
                  await sseClient.TranslateAsync("こんにちは世界", cacheOnly: true, token) == "你好，世界！",
                "SSE streaming sends stream=true, strips cross-chunk <think>/reasoning_content, throttles updates to 40ms, and caches final result");

            // TranslationSession subtitle hook receives throttled streaming updates cleanly
            var sessionSubtitleEvents = new List<(string Src, string Out)>();
            var subSession = new TranslationSession();
            await subSession.CaptureSubtitleAsync("ストリーミング字幕", sseClient, (s, o) => sessionSubtitleEvents.Add((s, o)), token);
            check(sessionSubtitleEvents.Count == 2 &&
                  sessionSubtitleEvents[0] == ("ストリーミング字幕", "你好") &&
                  sessionSubtitleEvents[1] == ("ストリーミング字幕", "你好，世界！"),
                "TranslationSession subtitle hook streams throttled partial updates and completes cleanly");

            // Transparent non-SSE JSON fallback (application/json AND text/plain raw JSON)
            int nonSseCalls = 0;
            using var nonSseHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
            {
                int call = Interlocked.Increment(ref nonSseCalls);
                var obj = JsonNode.Parse(body)!.AsObject();
                check(obj["stream"]?.GetValue<bool>() == true, "non-SSE fallback initially requests stream=true");
                if (call == 1)
                    return JsonReply(HttpStatusCode.OK, OpenAiReply("JSON回退1"));
                return new HttpResponseMessage(HttpStatusCode.OK)
                {
                    Content = new StringContent(OpenAiReply("JSON回退2"), Encoding.UTF8, "text/plain"),
                };
            }));
            var nonSseClient = new TranslationClient(
                data, "sse-json-fallback",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "json-only-model" },
                game, "", nonSseHttp, clock);
            string nonSse1 = await nonSseClient.TranslateStreamingAsync("非流式1", _ => { }, token);
            string nonSse2 = await nonSseClient.TranslateStreamingAsync("非流式2", _ => { }, token);
            check(nonSse1 == "JSON回退1" && nonSse2 == "JSON回退2" && nonSseCalls == 2,
                "TranslateStreamingAsync transparently parses non-SSE JSON responses (application/json & text/plain) in one call");

            // HTTP 400 rejection of stream=true falls back to stream=false and sticks
            TranslationClient.ResetUnsupportedThinkingHints();
            var rejectStreamBodies = new List<JsonObject>();
            using var rejectStreamHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
            {
                var obj = JsonNode.Parse(body)!.AsObject();
                rejectStreamBodies.Add(obj);
                if (obj["stream"]?.GetValue<bool>() == true)
                    return JsonReply(HttpStatusCode.BadRequest, """{"error":{"message":"stream not supported"}}""");
                return JsonReply(HttpStatusCode.OK, OpenAiReply("关闭流式成功"));
            }));
            var rejectStreamClient = new TranslationClient(
                data, "sse-400-fallback",
                new TranslationSettings { Endpoint = "https://api.openai.com/v1", Model = "no-stream-model" },
                game, "key", rejectStreamHttp, clock);
            string rs1 = await rejectStreamClient.TranslateStreamingAsync("流式拒绝1", _ => { }, token);
            string rs2 = await rejectStreamClient.TranslateStreamingAsync("流式拒绝2", _ => { }, token);
            check(rs1 == "关闭流式成功" && rs2 == "关闭流式成功" &&
                  rejectStreamBodies.Count == 3 &&
                  rejectStreamBodies[0]["stream"]?.GetValue<bool>() == true &&
                  rejectStreamBodies[1]["stream"]?.GetValue<bool>() == false &&
                  rejectStreamBodies[1].ContainsKey("max_tokens") &&
                  rejectStreamBodies[2]["stream"]?.GetValue<bool>() == false,
                "HTTP 400 on stream=true falls back cleanly to stream=false (preserving max_tokens) and caches streaming unsupported");

            // Mid-stream SSE {"error": ...} fails the request and MUST NOT cache truncated partial text
            using var sseErrHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
                ScriptedReadStream.CreateSseResponse(
                [
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"半截\"}}]}\n\n", 0),
                    ("data: {\"error\":{\"message\":\"upstream stream aborted\"}}\n\n", 10),
                ], clock)));
            var sseErrClient = new TranslationClient(
                data, "sse-midstream-error",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "sse-err-model" },
                game, "", sseErrHttp, clock);
            bool sseErrThrew = false;
            try
            {
                _ = await sseErrClient.TranslateStreamingAsync("中断台词", _ => { }, token);
            }
            catch (InvalidDataException)
            {
                sseErrThrew = true;
            }
            string cachedAfterSseErr = await sseErrClient.TranslateAsync("中断台词", cacheOnly: true, token);
            // TranslationSession subtitle path catches InvalidDataException cleanly, clears partial text, and keeps accepting subsequent subtitles
            var errSubEvents = new List<(string Src, string Out)>();
            var errSubSession = new TranslationSession();
            await errSubSession.CaptureSubtitleAsync("中断字幕1", sseErrClient, (s, o) => errSubEvents.Add((s, o)), token);
            await errSubSession.CaptureSubtitleAsync("中断字幕2", sseClient, (s, o) => errSubEvents.Add((s, o)), token);
            check(sseErrThrew && cachedAfterSseErr == "" &&
                  errSubEvents.Any(e => e == ("中断字幕1", "")) &&
                  errSubEvents.Last() == ("中断字幕2", "你好，世界！"),
                "Mid-stream SSE error event fails the request instead of caching truncated partial translation and cleans up subtitle session state");

            // Truncated SSE EOF (no [DONE] and no finish_reason) fails instead of caching partial prefix
            using var sseTruncHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
                ScriptedReadStream.CreateSseResponse(
                [
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"残缺一半\"}}]}\n\n", 0),
                ], clock)));
            var sseTruncClient = new TranslationClient(
                data, "sse-truncated-eof",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "sse-trunc-model" },
                game, "", sseTruncHttp, clock);
            bool sseTruncThrew = false;
            try
            {
                _ = await sseTruncClient.TranslateStreamingAsync("截断台词", _ => { }, token);
            }
            catch (InvalidDataException)
            {
                sseTruncThrew = true;
            }
            string cachedAfterSseTrunc = await sseTruncClient.TranslateAsync("截断台词", cacheOnly: true, token);
            // Provider omitting [DONE] but sending finish_reason="stop" still succeeds cleanly
            using var sseFinishOnlyHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
                ScriptedReadStream.CreateSseResponse(
                [
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"完整译文\"},\"finish_reason\":\"stop\"}]}\n\n", 0),
                ], clock)));
            var sseFinishOnlyClient = new TranslationClient(
                data, "sse-finish-reason-only",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "sse-finish-model" },
                game, "", sseFinishOnlyHttp, clock);
            string finishOnlyResult = await sseFinishOnlyClient.TranslateStreamingAsync("无DONE台词", _ => { }, token);
            check(sseTruncThrew && cachedAfterSseTrunc == "" && finishOnlyResult == "完整译文",
                "SSE requires [DONE] or finish_reason before caching/returning, rejecting truncated EOF streams");

            // finish_reason="length" (token budget exhausted) MUST be rejected even when followed by [DONE]
            using var sseLenHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
                ScriptedReadStream.CreateSseResponse(
                [
                    ("data: {\"choices\":[{\"delta\":{\"content\":\"被截断\"}}]}\n\n", 0),
                    ("data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"length\"}]}\n\n", 0),
                    ("data: [DONE]\n\n", 0),
                ], clock)));
            var sseLenClient = new TranslationClient(
                data, "sse-finish-length",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "sse-len-model" },
                game, "", sseLenHttp, clock);
            bool sseLenThrew = false;
            try
            {
                _ = await sseLenClient.TranslateStreamingAsync("超长台词", _ => { }, token);
            }
            catch (InvalidDataException)
            {
                sseLenThrew = true;
            }
            string cachedAfterLen = await sseLenClient.TranslateAsync("超长台词", cacheOnly: true, token);
            check(sseLenThrew && cachedAfterLen == "",
                "SSE finish_reason=length rejects truncated output instead of caching it");

            // Non-streaming JSON response with finish_reason="length" MUST also be rejected without caching
            using var jsonLenHttp = new HttpClient(new StubHttpHandler((_, _, _) =>
                JsonReply(HttpStatusCode.OK, """{"choices":[{"message":{"content":"半截非流式"},"finish_reason":"length"}]}""")));
            var jsonLenClient = new TranslationClient(
                data, "json-finish-length",
                new TranslationSettings { Endpoint = "http://127.0.0.1:8080/v1", Model = "json-len-model" },
                game, "", jsonLenHttp, clock);
            bool jsonLenThrew = false;
            try
            {
                _ = await jsonLenClient.TranslateAsync("非流式超长台词", false, token);
            }
            catch (InvalidDataException)
            {
                jsonLenThrew = true;
            }
            string cachedAfterJsonLen = await jsonLenClient.TranslateAsync("非流式超长台词", cacheOnly: true, token);
            check(jsonLenThrew && cachedAfterJsonLen == "",
                "Non-streaming JSON finish_reason=length rejects truncated output instead of caching it");

            // Older in-flight 200 success MUST NOT cancel an active HTTP 429 Retry-After cooldown
            var overlapClock = new FakeTimeProvider();
            var slowStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            var releaseSlow = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            int overlapCalls = 0;
            using var overlapHttp = new HttpClient(new AsyncStubHttpHandler(async (_, body, ct) =>
            {
                int call = Interlocked.Increment(ref overlapCalls);
                if (call == 1)
                {
                    slowStarted.TrySetResult();
                    await releaseSlow.Task.WaitAsync(ct);
                    return JsonReply(HttpStatusCode.OK, OpenAiReply("慢响应成功"));
                }
                var r429 = JsonReply(HttpStatusCode.TooManyRequests, """{"error":{"message":"slow down"}}""");
                r429.Headers.Add("Retry-After", "15");
                return r429;
            }));
            var overlapClient = new TranslationClient(
                data, "overlap-429",
                new TranslationSettings { Endpoint = "https://api.openai.com/v1", Model = "overlap-model", PrefetchCount = 8 },
                game, "key", overlapHttp, overlapClock);
            // Fire prefetch (call #1 stays in flight), then foreground request hits HTTP 429 (call #2 sets 15s deadline),
            // then call #1 completes with 200 — cooldown MUST remain active until 15s elapse!
            Task slowPrefetch = overlapClient.PrefetchBatchAsync("慢预取1\x1e慢预取2\x1e慢预取3\x1e慢预取4", token);
            await slowStarted.Task.WaitAsync(token);
            bool got429 = false;
            try { _ = await overlapClient.TranslateAsync("触发限流", false, token); }
            catch (HttpRequestException ex) when (ex.StatusCode == HttpStatusCode.TooManyRequests) { got429 = true; }
            releaseSlow.TrySetResult();
            await slowPrefetch;
            bool stillRateLimited = false;
            try { _ = await overlapClient.TranslateAsync("限流期间新请求", false, token); }
            catch (HttpRequestException ex) when (ex.StatusCode == HttpStatusCode.TooManyRequests) { stillRateLimited = true; }
            check(got429 && stillRateLimited && overlapCalls == 2,
                "In-flight HTTP 200 completion preserves an active HTTP 429 Retry-After cooldown instead of clearing it");

            TranslationClient.ResetUnsupportedThinkingHints();
        }

        // 11. Cache key stability (Endpoint/ContextTurns excluded, CRLF normalized), LRU eviction, append-only JSONL, compaction, truncated-line recovery & legacy fallback
        {
            string cacheTestData = Path.Combine(root, "translation-cache-wave3");
            int cacheHttpCalls = 0;
            using var cacheHttp = new HttpClient(new StubHttpHandler((_, body, _) =>
            {
                Interlocked.Increment(ref cacheHttpCalls);
                var obj = JsonNode.Parse(body)!.AsObject();
                string user = obj["messages"]!.AsArray()[^1]!["content"]!.GetValue<string>();
                return JsonReply(HttpStatusCode.OK, OpenAiReply("缓:" + user.Replace("\r\n", "\n").Replace('\r', '\n')));
            }));

            var mirrorA = new TranslationSettings { Endpoint = "https://mirror-a.example/v1", Model = "m1", Target = "简体中文", ContextTurns = 6 };
            var mirrorB = new TranslationSettings { Endpoint = "https://mirror-b.example/v1", Model = "m1", Target = "简体中文", ContextTurns = 0 };
            var otherModel = mirrorB with { Model = "m2" };
            var clientA = new TranslationClient(cacheTestData, "inst-1", mirrorA, game, "k", cacheHttp);
            var clientB = new TranslationClient(cacheTestData, "inst-1", mirrorB, game, "k", cacheHttp);
            var clientOtherModel = new TranslationClient(cacheTestData, "inst-1", otherModel, game, "k", cacheHttp);
            var clientSubMode = new TranslationClient(cacheTestData, "inst-1", mirrorB, game with { Mode = TranslationMode.Subtitles }, "k", cacheHttp);

            string kCrlf = clientA.ComputeCacheKey("第一行\r\n第二行");
            string kCr = clientA.ComputeCacheKey("第一行\r第二行");
            string kLf = clientB.ComputeCacheKey("第一行\n第二行");
            string kOtherModel = clientOtherModel.ComputeCacheKey("第一行\n第二行");
            string kSubMode = clientSubMode.ComputeCacheKey("第一行\n第二行");

            string trA = await clientA.TranslateAsync("第一行\r\n第二行", false, token);
            string hitB = await clientB.TranslateAsync("第一行\n第二行", cacheOnly: true, token);
            string missOtherModel = await clientOtherModel.TranslateAsync("第一行\n第二行", cacheOnly: true, token);

            string cacheDir = TranslationClient.CacheRoot(cacheTestData);
            string journalFile = Path.Combine(cacheDir, TranslationDiskJournal.JournalFileName);
            string[] allCacheFiles = Directory.GetFiles(cacheDir);
            check(kCrlf == kCr && kCr == kLf &&
                  kLf != kOtherModel && kLf != kSubMode &&
                  trA == "缓:第一行\n第二行" &&
                  hitB == "缓:第一行\n第二行" &&
                  missOtherModel == "" &&
                  Volatile.Read(ref cacheHttpCalls) == 1 &&
                  allCacheFiles.Length == 1 &&
                  string.Equals(allCacheFiles[0], journalFile, StringComparison.OrdinalIgnoreCase),
                "Cache key normalizes CRLF/CR, ignores Endpoint & ContextTurns, isolates Model/Mode, and writes solely to append-only cache.jsonl");

            // True LRU eviction preserving active lookahead window (no full-clear cliff)
            var lru = new LruTranslationCache(capacity: 4);
            lru.Put("A", "1");
            lru.Put("B", "2");
            lru.Put("C", "3");
            lru.Put("D", "4");
            check(lru.TryGet("A", out string vA) && vA == "1", "LRU hit promotes key to MRU");
            lru.Put("E", "5"); // evicts B (true LRU), preserves A, C, D, E
            bool evictedB = !lru.ContainsKey("B") && lru.Count == 4 && lru.ContainsKey("A") && lru.ContainsKey("C") && lru.ContainsKey("D") && lru.ContainsKey("E");
            lru.SetProtectedKeys(["C"]); // protect C (the oldest remaining key!)
            lru.Put("F", "6"); // skips protected C, evicts D instead!
            bool preservedLookahead = lru.Count == 4 && lru.ContainsKey("C") && !lru.ContainsKey("D") && lru.ContainsKey("A") && lru.ContainsKey("E") && lru.ContainsKey("F");
            check(evictedB && preservedLookahead,
                "LruTranslationCache evicts least-recently-used entries without full-clear cliff and protects active lookahead window keys");

            // Append-only JSONL compaction when entries > 2*cap + truncated trailing line recovery
            string compactData = Path.Combine(root, "translation-journal-compact");
            var compactClient = new TranslationClient(
                compactData, "compact-inst", mirrorA, game, "k", cacheHttp,
                memoryCacheCapacity: 3, diskJournalCapacity: 5);
            for (int i = 1; i <= 10; i++)
                _ = await compactClient.TranslateAsync($"条目{i}", false, token);
            string compactJournalPath = Path.Combine(TranslationClient.CacheRoot(compactData), TranslationDiskJournal.JournalFileName);
            int linesBeforeCompact = File.ReadAllLines(compactJournalPath).Length;
            // 11th write exceeds 2*5 = 10 -> triggers atomic compaction down to 5 newest entries!
            _ = await compactClient.TranslateAsync("条目11", false, token);
            string[] linesAfterCompact = File.ReadAllLines(compactJournalPath);
            string[] tmpLeftovers = Directory.GetFiles(TranslationClient.CacheRoot(compactData), "*.tmp");

            // Append a simulated crash-truncated trailing line (no newline!) to cache.jsonl
            await File.AppendAllTextAsync(compactJournalPath, """{"k":"deadbeef","v":"truncated-without-newline""", Encoding.UTF8, token);

            // Reload into a brand new client -> must recover valid 5 entries, ignore truncated tail, and append cleanly!
            var reloadedClient = new TranslationClient(
                compactData, "compact-inst", mirrorB, game, "k", cacheHttp,
                memoryCacheCapacity: 3, diskJournalCapacity: 5);
            string evictedOld = await reloadedClient.TranslateAsync("条目1", cacheOnly: true, token);
            string survivedNew = await reloadedClient.TranslateAsync("条目7", cacheOnly: true, token);
            string survivedLatest = await reloadedClient.TranslateAsync("条目11", cacheOnly: true, token);
            _ = await reloadedClient.TranslateAsync("崩溃后新增", false, token);

            var thirdClient = new TranslationClient(
                compactData, "compact-inst", mirrorB, game, "k", cacheHttp,
                memoryCacheCapacity: 3, diskJournalCapacity: 5);
            string afterCrashPersisted = await thirdClient.TranslateAsync("崩溃后新增", cacheOnly: true, token);
            string afterCrashOldSurvived = await thirdClient.TranslateAsync("条目11", cacheOnly: true, token);

            check(linesBeforeCompact == 10 &&
                  linesAfterCompact.Length == 5 &&
                  tmpLeftovers.Length == 0 &&
                  evictedOld == "" &&
                  survivedNew == "缓:条目7" &&
                  survivedLatest == "缓:条目11" &&
                  afterCrashPersisted == "缓:崩溃后新增" &&
                  afterCrashOldSurvived == "缓:条目11",
                "Append-only cache.jsonl compacts atomically above 2x cap, drops oldest entries, ignores truncated trailing lines, and appends cleanly after crash recovery");

            // Legacy single-file <sha256> read fallback + migration to cache.jsonl + legacy file cleanup
            string legacyData = Path.Combine(root, "translation-legacy-fallback");
            string legacyDir = TranslationClient.CacheRoot(legacyData);
            Directory.CreateDirectory(legacyDir);
            var legacyClient = new TranslationClient(legacyData, "legacy-inst", mirrorA, game, "k", cacheHttp);
            string oldV1Key = legacyClient.ComputeLegacyCacheKey("旧台词一");
            string newV2Key = legacyClient.ComputeCacheKey("旧台词二");
            string legacyFile1 = Path.Combine(legacyDir, oldV1Key);
            string legacyFile2 = Path.Combine(legacyDir, newV2Key);
            await File.WriteAllTextAsync(legacyFile1, "旧译文一", Encoding.UTF8, token);
            await File.WriteAllTextAsync(legacyFile2, "旧译文二", Encoding.UTF8, token);

            string migrated1 = await legacyClient.TranslateAsync("旧台词一", cacheOnly: true, token);
            string migrated2 = await legacyClient.TranslateAsync("旧台词二", cacheOnly: true, token);
            // Verify migrated entries now survive across endpoint/context changes via cache.jsonl and legacy files were removed
            var postMigrateClient = new TranslationClient(legacyData, "legacy-inst", mirrorB, game, "k", cacheHttp);
            string post1 = await postMigrateClient.TranslateAsync("旧台词一", cacheOnly: true, token);
            string post2 = await postMigrateClient.TranslateAsync("旧台词二", cacheOnly: true, token);
            check(migrated1 == "旧译文一" && migrated2 == "旧译文二" &&
                  post1 == "旧译文一" && post2 == "旧译文二" &&
                  !File.Exists(legacyFile1) && !File.Exists(legacyFile2) &&
                  File.Exists(Path.Combine(legacyDir, TranslationDiskJournal.JournalFileName)),
                "Legacy single-file <sha256> entries fall back transparently, migrate to cache.jsonl, and clean up legacy flat files");

            // Concurrent clients sharing the same cache.jsonl serialize appends & compactions without losing writes
            string sharedData = Path.Combine(root, "translation-shared-journal");
            var journalA = new TranslationDiskJournal(TranslationClient.CacheRoot(sharedData), maxEntries: 64);
            var journalB = new TranslationDiskJournal(TranslationClient.CacheRoot(sharedData), maxEntries: 64);
            // Trigger multiple compactions while two separate clients write overlapping & distinct keys concurrently
            var writerA = Task.Run(async () =>
            {
                for (int i = 0; i < 40; i++)
                    await journalA.PutAsync($"a-{i:D2}", $"valA-{i:D2}", null, token);
                for (int i = 0; i < 20; i++)
                    await journalA.PutAsync($"a-{i:D2}", $"valA2-{i:D2}", null, token);
            }, token);
            var writerB = Task.Run(async () =>
            {
                for (int i = 0; i < 40; i++)
                    await journalB.PutAsync($"b-{i:D2}", $"valB-{i:D2}", null, token);
                for (int i = 0; i < 20; i++)
                    await journalB.PutAsync($"b-{i:D2}", $"valB2-{i:D2}", null, token);
            }, token);
            await Task.WhenAll(writerA, writerB);
            // Verify the latest 20 entries from each client (total 40 <= 64 maxEntries) are readable by a fresh journal
            var verifier = new TranslationDiskJournal(TranslationClient.CacheRoot(sharedData), maxEntries: 64);
            bool allLatestIntact = true;
            for (int i = 0; i < 20; i++)
            {
                var (va, _) = await verifier.TryGetAsync($"a-{i:D2}", token);
                var (vb, _) = await verifier.TryGetAsync($"b-{i:D2}", token);
                var (vaFromB, _) = await journalB.TryGetAsync($"a-{i:D2}", token);
                var (vbFromA, _) = await journalA.TryGetAsync($"b-{i:D2}", token);
                if (va != $"valA2-{i:D2}" || vb != $"valB2-{i:D2}" || vaFromB != va || vbFromA != vb)
                {
                    allLatestIntact = false;
                    break;
                }
            }
            check(allLatestIntact, "Concurrent TranslationDiskJournal instances sharing cache.jsonl serialize appends and compactions without losing entries");

            // Compaction prefers the latest persisted journal value over another client's stale memory value
            string staleMemDir = Path.Combine(root, "translation-stale-mem-compact");
            var cjA = new TranslationDiskJournal(TranslationClient.CacheRoot(staleMemDir), maxEntries: 3);
            var cjB = new TranslationDiskJournal(TranslationClient.CacheRoot(staleMemDir), maxEntries: 3);
            await cjA.PutAsync("k1", "stale-v1", null, token);
            await cjA.PutAsync("k2", "v2", null, token);
            await cjA.PutAsync("k3", "v3", null, token);
            await cjB.PutAsync("k1", "fresh-v2", null, token);
            await cjA.PutAsync("k2", "v2b", k => k == "k1" ? (true, "stale-v1") : (false, ""), token);
            await cjA.PutAsync("k3", "v3b", k => k == "k1" ? (true, "stale-v1") : (false, ""), token);
            // 7th write exceeds 2*3=6 -> compacts keeping k1, k2, k3
            await cjA.PutAsync("k2", "v2c", k => k == "k1" ? (true, "stale-v1") : (false, ""), token);
            var cjCheck = new TranslationDiskJournal(TranslationClient.CacheRoot(staleMemDir), maxEntries: 3);
            var (k1AfterCompact, _) = await cjCheck.TryGetAsync("k1", token);
            check(k1AfterCompact == "fresh-v2",
                "Compaction prefers the latest persisted journal record over a stale local memory value");

            // Dynamic follow-app-language target sentinel ("") persists on disk and resolves at runtime
            string targetLangDir = Path.Combine(root, "translation-target-lang");
            Directory.CreateDirectory(targetLangDir);
            var appLangSettings = new AppSettings { Language = "en" };
            appLangSettings.Save(targetLangDir);

            var freshSettings = TranslationSettings.Load(targetLangDir);
            freshSettings.Save(targetLangDir);
            string savedJson = await File.ReadAllTextAsync(Path.Combine(targetLangDir, "translation.json"), Encoding.UTF8, token);
            var reloadedEmpty = TranslationSettings.Load(targetLangDir);
            var enClient = new TranslationClient(targetLangDir, "target-inst", reloadedEmpty, new(), "");

            appLangSettings.Language = "ja";
            appLangSettings.Save(targetLangDir);
            var jaClient = new TranslationClient(targetLangDir, "target-inst", reloadedEmpty, new(), "");

            appLangSettings.Language = "zh";
            appLangSettings.Save(targetLangDir);
            var zhClient = new TranslationClient(targetLangDir, "target-inst", reloadedEmpty, new(), "");

            var customGlobalSettings = reloadedEmpty with { Target = "  Français  " };
            customGlobalSettings.Save(targetLangDir);
            var loadedCustom = TranslationSettings.Load(targetLangDir);
            var customClient = new TranslationClient(targetLangDir, "target-inst", loadedCustom, new(), "");
            var gameOverrideClient = new TranslationClient(targetLangDir, "target-inst", loadedCustom, new GameTranslation(Target: "한국어"), "");

            check(freshSettings.Target == "" &&
                  reloadedEmpty.Target == "" &&
                  savedJson.Contains("\"Target\":\"\"", StringComparison.Ordinal) &&
                  TranslationSettings.ResolveEffectiveTarget("", "en") == "English" &&
                  TranslationSettings.ResolveEffectiveTarget("", "ja") == "日本語" &&
                  TranslationSettings.ResolveEffectiveTarget("", "zh") == "简体中文" &&
                  enClient.EffectiveTarget == "English" &&
                  enClient.SingleSystemPrompt.Contains("from auto to English.", StringComparison.Ordinal) &&
                  enClient.BatchSystemPrompt.Contains("from auto to English.", StringComparison.Ordinal) &&
                  jaClient.EffectiveTarget == "日本語" &&
                  jaClient.SingleSystemPrompt.Contains("from auto to 日本語.", StringComparison.Ordinal) &&
                  zhClient.EffectiveTarget == "简体中文" &&
                  zhClient.SingleSystemPrompt.Contains("from auto to 简体中文.", StringComparison.Ordinal) &&
                  enClient.ComputeCacheKey("こんにちは") != jaClient.ComputeCacheKey("こんにちは") &&
                  jaClient.ComputeCacheKey("こんにちは") != zhClient.ComputeCacheKey("こんにちは") &&
                  loadedCustom.Target == "Français" &&
                  customClient.EffectiveTarget == "Français" &&
                  gameOverrideClient.EffectiveTarget == "한국어",
                "Blank global Target persists as \"\" sentinel, dynamically follows AppSettings.Language at runtime, separates cache keys, and honors explicit global/per-game overrides");
        }

        Console.WriteLine("Portable translation checks exercised: fast-thinking hints, 400/422 fallback, batch parsing, coalescing, PrefetchWindowPlanner, KV static system prompt, max_tokens, 401/403/429 backoff, per-key TTL, SSE streaming, LRU, JSONL journal/compaction, and legacy cache migration.");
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
