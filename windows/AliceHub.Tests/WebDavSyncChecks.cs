using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Xml.Linq;
using AliceHub.Core;

internal static class WebDavSyncChecks
{
    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        using var server = new TestDav();
        using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(45));
        var ct = deadline.Token;
        var sync = new WebDavSaveSync(root);
        var endpoint = new WebDavEndpoint(server.Url, "", "", WebDavEndpoint.DefaultRemotePath);
        var target = new Target();
        const string path = "/AliceHub/Saves/Example/スロット.asd";
        const string slot = "スロット.asd";

        await sync.TestConnectionAsync(endpoint, ct);
        target.Files[slot] = [1];
        var result = await sync.SyncAsync(endpoint, target, ct: ct);
        check(result.Uploaded == 1 && server.Get(path).SequenceEqual(new byte[] { 1 }),
            "WebDAV uploads to the Android-compatible collection and escapes Unicode filenames");

        server.Set(path, [2, 3]);
        server.TruncateDownload = true;
        bool interrupted = false;
        try { await sync.SyncAsync(endpoint, target, ct: ct); }
        catch (IOException) { interrupted = true; }
        check(interrupted && target.Files[slot].SequenceEqual(new byte[] { 1 }) && target.Backups.Count == 0,
            "WebDAV never imports or backs up a truncated download");
        server.TruncateDownload = false;
        result = await new WebDavSaveSync(root).SyncAsync(endpoint, target, ct: ct);
        check(result.Downloaded == 1 && target.Files[slot].SequenceEqual(new byte[] { 2, 3 }) &&
              target.Backups.Single().SequenceEqual(new byte[] { 1 }),
            "WebDAV restart resumes a remote-only change and preserves a backup of the overwritten save");

        target.Files[slot] = [4];
        server.Set(path, [5]);
        result = await sync.SyncAsync(endpoint, target, uploadOnly: true, ct: ct);
        check(result.Conflicts == 1 && target.Files.Count == 1 && server.Get(path).SequenceEqual(new byte[] { 5 }),
            "WebDAV automatic upload neither overwrites nor imports a diverged remote save");
        result = await sync.SyncAsync(endpoint, target, ct: ct);
        await new WebDavSaveSync(root).SyncAsync(endpoint, target, ct: ct);
        check(result.Conflicts == 1 && target.Files[slot].SequenceEqual(new byte[] { 4 }) &&
              target.Files.Single(f => f.Key.Contains(".conflict-")).Value.SequenceEqual(new byte[] { 5 }),
            "WebDAV two-way conflict creates one copy across retries and preserves both originals");

        target.Files[slot] = [5];
        await sync.SyncAsync(endpoint, target, ct: ct);
        target.Files[slot] = [6, 8];
        server.FailedStage = true;
        bool failedUpload = false;
        try { await sync.SyncAsync(endpoint, target, ct: ct); }
        catch (HttpRequestException) { failedUpload = true; }
        check(failedUpload && server.Get(path).SequenceEqual(new byte[] { 5 }),
            "WebDAV failed staging upload does not publish partial data at the destination");
        server.FailedStage = false;
        result = await new WebDavSaveSync(root).SyncAsync(endpoint, target, ct: ct);
        check(result.Uploaded == 1 && server.Get(path).SequenceEqual(new byte[] { 6, 8 }),
            "WebDAV retries a failed staging upload without publishing partial data");
        target.Files[slot] = [9];
        server.ChangeBeforeMove = [7];
        result = await sync.SyncAsync(endpoint, target, ct: ct);
        check(result.Conflicts == 1 && server.Get(path).SequenceEqual(new byte[] { 7 }),
            "WebDAV MOVE does not replace a destination changed after the download");

        target.Running = true;
        bool blocked = false;
        try { await sync.SyncAsync(endpoint, target, ct: ct); }
        catch (InvalidOperationException) { blocked = true; }
        check(blocked, "WebDAV does not sync a running instance");
    }

    private sealed class Target : IWebDavSaveTarget
    {
        public string InstanceId => "games/Example";
        public string SaveIdentityKey => "Example";
        public string RemoteAlias => "Example";
        public Dictionary<string, byte[]> Files { get; } = new();
        public List<byte[]> Backups { get; } = new();
        public bool Running { get; set; }
        private bool locked;

        public bool IsAllowedPath(string relativePath) => relativePath.EndsWith(".asd");
        public IReadOnlyCollection<string> ListFiles() => Files.Keys;
        public IDisposable AcquireSyncLock()
        {
            if (Running || locked)
                throw new InvalidOperationException();
            locked = true;
            return new Scope(() => locked = false);
        }

        public Task<byte[]> ReadAsync(string relativePath, CancellationToken ct) =>
            Task.FromResult(Files[relativePath]);

        public Task CreateBackupAsync(CancellationToken ct)
        {
            if (!locked)
                throw new InvalidOperationException("Backups must hold the mutation gate.");
            Backups.Add(Files.Values.Single());
            return Task.CompletedTask;
        }

        public Task ImportAsync(WebDavImport file, CancellationToken ct)
        {
            if (!locked)
                throw new InvalidOperationException("Local writes must hold the mutation gate.");
            string? current = Files.TryGetValue(file.RelativePath, out byte[]? old) ? WebDavSaveSync.Hash(old) : null;
            if (file.ExpectedHash != current)
                throw new IOException("Unexpected target contents.");
            Files[file.RelativePath] = file.Content;
            return Task.CompletedTask;
        }

        private sealed class Scope(Action release) : IDisposable
        {
            public void Dispose() => release();
        }
    }

    private sealed class TestDav : IDisposable
    {
        private readonly HttpListener listener = new();
        private readonly Task worker;
        private readonly object state = new();
        private readonly Dictionary<string, byte[]> files = new();
        private readonly HashSet<string> folders = ["/"];
        private volatile bool stopping;
        public string Url { get; }
        public volatile bool TruncateDownload;
        public volatile bool FailedStage;
        public volatile byte[]? ChangeBeforeMove;

        public TestDav()
        {
            var socket = new TcpListener(IPAddress.Loopback, 0);
            socket.Start();
            int port = ((IPEndPoint)socket.LocalEndpoint).Port;
            socket.Stop();
            Url = $"http://127.0.0.1:{port}/";
            listener.Prefixes.Add(Url);
            listener.Start();
            worker = ServeAsync();
        }

        public byte[] Get(string path) { lock (state) return files[path]; }
        public void Set(string path, byte[] bytes) { lock (state) files[path] = bytes; }

        private async Task ServeAsync()
        {
            while (!stopping)
            {
                HttpListenerContext context;
                try { context = await listener.GetContextAsync(); }
                catch (HttpListenerException) when (stopping) { break; }
                catch (ObjectDisposedException) { break; }
                try { await RespondAsync(context); }
                catch (HttpListenerException) { context.Response.Abort(); }
            }
        }

        private async Task RespondAsync(HttpListenerContext context)
        {
            var request = context.Request;
            var response = context.Response;
            string path = Uri.UnescapeDataString(request.Url!.AbsolutePath);
            byte[]? body = null;
            lock (state)
            {
                response.StatusCode = request.HttpMethod switch
                {
                    "MKCOL" => folders.Add(path) ? 201 : 405,
                    "PROPFIND" => folders.Contains(path) ? 207 : 404,
                    "GET" => files.ContainsKey(path) ? 200 : 404,
                    "DELETE" => files.Remove(path) ? 204 : 404,
                    _ => 200,
                };
                if (response.StatusCode == 207)
                {
                    XNamespace dav = "DAV:";
                    var children = folders.Where(p => p != path && p.StartsWith(path) &&
                            !p[path.Length..].TrimEnd('/').Contains('/')).Append(path)
                        .Select(p => Entry(p, null))
                        .Concat(files.Where(f => f.Key.StartsWith(path) && !f.Key[path.Length..].Contains('/'))
                            .Select(f => Entry(f.Key, f.Value)));
                    body = Encoding.UTF8.GetBytes(new XElement(dav + "multistatus", children).ToString());
                    XElement Entry(string name, byte[]? data) =>
                        new(dav + "response",
                            new XElement(dav + "href", string.Join('/', name.Split('/').Select(Uri.EscapeDataString))),
                            new XElement(dav + "propstat", new XElement(dav + "prop",
                                    new XElement(dav + "resourcetype", data is null ? new XElement(dav + "collection") : null),
                                    data is null ? null : new XElement(dav + "getetag", ETag(data)),
                                    data is null ? null : new XElement(dav + "getcontentlength", data.Length)),
                                new XElement(dav + "status", "HTTP/1.1 200 OK")));
                }
                else if (request.HttpMethod == "GET" && files.TryGetValue(path, out body))
                    response.Headers["ETag"] = ETag(body);
                else if (request.HttpMethod == "MOVE")
                {
                    string destination = Uri.UnescapeDataString(new Uri(request.Headers["Destination"]!).AbsolutePath);
                    if (ChangeBeforeMove is byte[] changed)
                    {
                        files[destination] = changed;
                        ChangeBeforeMove = null;
                    }
                    bool exists = files.TryGetValue(destination, out byte[]? current);
                    if (request.Headers["Overwrite"] == "F" ? exists :
                        !exists || request.Headers["If"]?.Contains($"([{ETag(current!)}])", StringComparison.Ordinal) != true)
                        response.StatusCode = 412;
                    else
                    {
                        files[destination] = files[path];
                        files.Remove(path);
                        response.StatusCode = exists ? 204 : 201;
                    }
                }
            }
            if (request.HttpMethod == "PUT")
            {
                using var memory = new MemoryStream();
                await request.InputStream.CopyToAsync(memory);
                byte[] bytes = memory.ToArray();
                Set(path, FailedStage ? bytes[..1] : bytes);
                response.StatusCode = FailedStage ? 503 : 201;
            }
            if (body is not null)
            {
                response.ContentLength64 = body.Length;
                if (TruncateDownload && request.HttpMethod == "GET")
                {
                    await response.OutputStream.WriteAsync(body.AsMemory(0, 1));
                    response.Abort();
                    return;
                }
                await response.OutputStream.WriteAsync(body);
            }
            response.Close();
        }

        private static string ETag(byte[] bytes) => "\"" + WebDavSaveSync.Hash(bytes) + "\"";

        public void Dispose()
        {
            stopping = true;
            listener.Close();
            worker.GetAwaiter().GetResult();
        }
    }
}
