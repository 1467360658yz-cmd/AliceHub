using System.Diagnostics;
using System.IO.Pipes;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using AliceHub.Core;

internal static class TranslationTests
{
    internal static async Task RunAsync(string root, Action<bool, string> check)
    {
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
            allPrefetchTempsMatch = prefetchBodies.Count == 2 && prefetchBodies.All(body =>
            {
                using var doc = JsonDocument.Parse(body);
                return Math.Abs(doc.RootElement.GetProperty("temperature").GetDouble() - 0.35) < 0.001;
            });
        }
        check(hit1 == "预读1" && hit2 == "预读2" && hit2Inject == "预读2" && hit3Cached == "" &&
              Volatile.Read(ref prefetchHits) == 2 && allPrefetchTempsMatch,
            "prefetch 'P' batch populates cache asynchronously with deduplication, PrefetchCount limit, and temperature");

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
                            string translated = map.TryGetValue(userText, out var t) ? t : "未知";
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
