using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record WebDavImport(string RelativePath, byte[] Content, string? ExpectedHash);

public interface IWebDavSaveTarget
{
    string InstanceId { get; }
    string SaveIdentityKey { get; }
    string RemoteAlias { get; }
    IReadOnlyCollection<string> LegacyRemoteAliases => [];
    (string InstanceId, string SaveIdentityKey)? LegacyStateIdentity => null;
    bool IsAllowedPath(string relativePath);
    IDisposable AcquireSyncLock();
    IReadOnlyCollection<string> ListFiles();
    Task<byte[]> ReadAsync(string relativePath, CancellationToken ct);
    Task CreateBackupAsync(CancellationToken ct);
    Task ImportAsync(WebDavImport file, CancellationToken ct);
}

public sealed record WebDavSyncResult(int Uploaded, int Downloaded, int Conflicts);
public sealed record WebDavGameSyncResult(GameEntry Game, WebDavSyncResult? Summary,
    bool SkippedBusy = false, string? Error = null)
{
    public Exception? Failure { get; init; }
}
public sealed record WebDavRemoteCollection(string Name, string Scope);
public sealed record WebDavBatchResult(IReadOnlyList<WebDavGameSyncResult> Games,
    IReadOnlyList<WebDavRemoteCollection> RemoteOnly, bool Cancelled);

public sealed class WebDavSaveSync(string dataRoot)
{
    private readonly SemaphoreSlim gate = new(1);
    private sealed record Baseline(string Hash, string? ConflictLocal = null, string? ConflictRemote = null);

    public async Task TestConnectionAsync(WebDavEndpoint endpoint, CancellationToken ct = default)
    {
        using var client = new WebDavClient(endpoint);
        await client.EnsureAsync(client.Root, ct);
        if (await client.ListAsync(client.Root, ct) is null)
            throw new IOException("The WebDAV collection is not accessible.");
    }

    public async Task<WebDavSyncResult> SyncAsync(WebDavEndpoint endpoint, IWebDavSaveTarget target,
        bool uploadOnly = false, CancellationToken ct = default) =>
        await SyncTargetAsync(endpoint, target, uploadOnly, downloadOnly: false, default, ct);

    private async Task<WebDavSyncResult> SyncTargetAsync(WebDavEndpoint endpoint, IWebDavSaveTarget target,
        bool uploadOnly, bool downloadOnly, CancellationToken stop, CancellationToken ct)
    {
        using var preflight = CancellationTokenSource.CreateLinkedTokenSource(stop, ct);
        await gate.WaitAsync(preflight.Token);
        try
        {
            using var guard = target.AcquireSyncLock();
            return await SyncLockedAsync(endpoint, target, uploadOnly, downloadOnly, stop, preflight.Token, ct);
        }
        finally
        {
            gate.Release();
        }
    }

    public async Task<WebDavBatchResult> SyncAllAsync(WebDavEndpoint endpoint,
        IReadOnlyList<GameEntry> library, IReadOnlyCollection<string>? selectedInstanceIds,
        Func<GameEntry, IWebDavSaveTarget> openTarget, CancellationToken ct = default)
    {
        var selected = selectedInstanceIds?.ToHashSet(StringComparer.OrdinalIgnoreCase);
        var results = new List<WebDavGameSyncResult>();
        var claimed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var game in library.DistinctBy(game => game.InstanceId, StringComparer.OrdinalIgnoreCase))
        {
            if (ct.IsCancellationRequested)
                break;
            if (selected is not null && !selected.Contains(game.InstanceId))
                continue;
            using var deadline = new CancellationTokenSource(TimeSpan.FromMinutes(2));
            try
            {
                var target = openTarget(game);
                claimed.Add(target.RemoteAlias);
                claimed.UnionWith(target.LegacyRemoteAliases);
                var summary = await SyncTargetAsync(endpoint, target, uploadOnly: false,
                    downloadOnly: false, stop: ct, ct: deadline.Token);
                results.Add(new(game, summary));
            }
            catch (GameInstanceBusyException)
            {
                results.Add(new(game, null, SkippedBusy: true));
            }
            catch (OperationCanceledException) when (ct.IsCancellationRequested)
            {
                break;
            }
            catch (OperationCanceledException ex)
            {
                results.Add(new(game, null, Error: ex.Message) { Failure = ex });
            }
            catch (Exception ex) when (ex is IOException or HttpRequestException or
                UnauthorizedAccessException or InvalidOperationException or ArgumentException or JsonException)
            {
                results.Add(new(game, null, Error: ex.Message) { Failure = ex });
            }
        }
        if (selected is not null || ct.IsCancellationRequested)
            return new(results, [], ct.IsCancellationRequested);

        try
        {
            using var client = new WebDavClient(endpoint);
            var entries = await client.ListAsync(client.Root, ct) ?? [];
            var remoteOnly = entries.Where(entry => entry.Directory && !claimed.Contains(entry.Name))
                .DistinctBy(entry => entry.Name, StringComparer.Ordinal)
                .OrderBy(entry => entry.Name, StringComparer.OrdinalIgnoreCase)
                .Select(entry => new WebDavRemoteCollection(entry.Name, client.StateScope)).ToArray();
            return new(results, remoteOnly, ct.IsCancellationRequested);
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            return new(results, [], true);
        }
    }

    public async Task<(WebDavSyncResult Summary, string Directory)> RetrieveAsync(
        WebDavEndpoint endpoint, WebDavRemoteCollection collection, IRunningGameTracker tracker, CancellationToken ct = default)
    {
        using var client = new WebDavClient(endpoint);
        if (collection.Scope != client.StateScope || !WebDavClient.SafeSegment(collection.Name) || Ignore(collection.Name))
            throw new IOException("The WebDAV collection is no longer available.");
        var matches = (await client.ListAsync(client.Root, ct) ?? [])
            .Where(entry => string.Equals(entry.Name, collection.Name, StringComparison.OrdinalIgnoreCase)).ToArray();
        if (matches.Length != 1 || !matches[0].Directory || matches[0].Name != collection.Name)
            throw new IOException("The WebDAV collection has changed or is ambiguous.");
        string id = "webdav-retrieved/" + Hash(Encoding.UTF8.GetBytes(
            JsonSerializer.Serialize(new[] { client.StateScope, collection.Name })));
        string folder = Path.Combine(dataRoot, id);
        string directory = Path.Combine(folder, "saves");
        var game = new GameEntry
        {
            Id = id, Title = collection.Name, Engine = GameEngine.Unknown, FolderPath = folder,
            SaveDirectory = directory, InstanceId = id, SaveIdentityKey = id,
        };
        var target = new SharedWebDavSaveTarget(dataRoot, tracker, game, [], collection.Name);
        var result = await SyncTargetAsync(endpoint, target, uploadOnly: false, downloadOnly: true, default, ct);
        return (result, directory);
    }

    private async Task<WebDavSyncResult> SyncLockedAsync(WebDavEndpoint endpoint, IWebDavSaveTarget target,
        bool uploadOnly, bool downloadOnly, CancellationToken stop, CancellationToken preflight, CancellationToken ct)
    {
        using var client = new WebDavClient(endpoint);
        if (!WebDavClient.SafeSegment(target.RemoteAlias) || Ignore(target.RemoteAlias))
            throw new IOException("Invalid WebDAV game folder name.");
        string remoteAlias = target.RemoteAlias;
        if (target.LegacyRemoteAliases.Count > 0 || target.LegacyStateIdentity.HasValue)
        {
            var aliases = target.LegacyRemoteAliases.Append(remoteAlias).ToHashSet(StringComparer.OrdinalIgnoreCase);
            var existing = (await client.ListAsync(client.Root, preflight) ?? [])
                .Where(entry => aliases.Contains(entry.Name)).ToArray();
            if (existing.Length > 1 || existing.Any(entry => !entry.Directory))
                throw new IOException("Multiple or invalid WebDAV collections match this instance; resolve the remote aliases before syncing.");
            if (existing.Length == 1)
                remoteAlias = existing[0].Name;
        }
        string folder = Join(client.Root, remoteAlias);
        string stateDir = Path.Combine(dataRoot, "webdav_sync_state");
        Directory.CreateDirectory(stateDir);
        string StateFile(string instance, string identity) => Path.Combine(stateDir,
            Hash(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new[] { client.StateScope, instance, identity, remoteAlias }))) + ".json");
        string stateFile = StateFile(target.InstanceId, target.SaveIdentityKey);
        string readStateFile = stateFile;
        if (!File.Exists(stateFile) && target.LegacyStateIdentity is { } legacy)
            readStateFile = StateFile(legacy.InstanceId, legacy.SaveIdentityKey);
        var baselines = new Dictionary<string, Baseline>(StringComparer.OrdinalIgnoreCase);
        if (File.Exists(readStateFile))
            foreach (var entry in JsonSerializer.Deserialize<Dictionary<string, Baseline>>(
                         await File.ReadAllTextAsync(readStateFile, preflight)) ?? [])
                baselines.Add(entry.Key, entry.Value);

        var local = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string path in target.ListFiles())
            if (Allowed(path))
                local.Add(path, path);

        var remote = new Dictionary<string, (string Path, WebDavEntry Entry)>(StringComparer.OrdinalIgnoreCase);
        await ScanAsync("", 0);

        int uploaded = 0, downloaded = 0, conflicts = 0;
        bool backedUp = false;
        foreach (string path in local.Keys.Union(remote.Keys, StringComparer.OrdinalIgnoreCase)
                     .OrderBy(path => path, StringComparer.Ordinal))
        {
            if (stop.IsCancellationRequested)
                break;
            ct.ThrowIfCancellationRequested();
            bool hasLocal = local.TryGetValue(path, out var localPath);
            bool hasRemote = remote.TryGetValue(path, out var remoteFile);
            if ((!hasLocal && uploadOnly) || (!hasRemote && downloadOnly))
                continue;
            byte[]? localBytes = hasLocal ? await target.ReadAsync(localPath!, ct) : null;
            string? localHash = localBytes is not null ? Hash(localBytes) : null;
            byte[]? remoteBytes = hasRemote
                ? await client.DownloadAsync(Join(folder, remoteFile.Path), remoteFile.Entry, ct) : null;
            string? remoteHash = remoteBytes is not null ? Hash(remoteBytes) : null;
            baselines.TryGetValue(path, out var baseline);

            if (localHash == remoteHash)
            {
                await RememberAsync(path, new Baseline(localHash!));
                continue;
            }

            bool localChanged = localHash != baseline?.Hash;
            bool remoteChanged = remoteHash != baseline?.Hash;
            if (!hasRemote || (hasLocal && localChanged && !remoteChanged))
            {
                if (downloadOnly)
                    continue;
                var etag = hasRemote ? remoteFile.Entry.ETag : null;
                if ((hasRemote && etag is not { IsWeak: false }) ||
                    !await client.UploadAsync(Join(folder, hasRemote ? remoteFile.Path : path), localBytes!, etag, ct))
                {
                    conflicts++;
                    continue;
                }
                uploaded++;
                await RememberAsync(path, new Baseline(localHash!));
            }
            else if (!hasLocal || (!localChanged && remoteChanged))
            {
                if (uploadOnly)
                    continue;
                if (hasLocal && !backedUp)
                {
                    await target.CreateBackupAsync(ct);
                    backedUp = true;
                }
                await target.ImportAsync(new WebDavImport(path, remoteBytes!, localHash), ct);
                downloaded++;
                await RememberAsync(path, new Baseline(remoteHash!));
            }
            else
            {
                conflicts++;
                if (uploadOnly || (baseline is not null && baseline.ConflictLocal == localHash && baseline.ConflictRemote == remoteHash))
                    continue;
                string parent = path.Contains('/') ? path[..(path.LastIndexOf('/') + 1)] : "";
                string extension = Path.GetExtension(path);
                string stem = Path.GetFileNameWithoutExtension(path);
                string copy = $"{parent}{stem}.conflict-{remoteHash![..12]}{extension}";
                if (!target.ListFiles().Contains(copy, StringComparer.OrdinalIgnoreCase) ||
                    Hash(await target.ReadAsync(copy, ct)) != remoteHash)
                {
                    if (target.ListFiles().Contains(copy, StringComparer.OrdinalIgnoreCase))
                        copy = $"{parent}{stem}.conflict-{Guid.NewGuid():N}{extension}";
                    await target.ImportAsync(new WebDavImport(copy, remoteBytes!, null), ct);
                }
                await RememberAsync(path, new Baseline(baseline?.Hash ?? "", localHash, remoteHash));
            }
        }
        return new WebDavSyncResult(uploaded, downloaded, conflicts);

        bool Allowed(string path) => path.Split('/').All(name => WebDavClient.SafeSegment(name) && !Ignore(name))
            && target.IsAllowedPath(path);

        async Task ScanAsync(string prefix, int depth)
        {
            if (depth > 16)
                throw new IOException("WebDAV save folders are nested too deeply.");
            var entries = await client.ListAsync(Join(folder, prefix), preflight);
            if (entries is null)
                return;
            var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (var entry in entries)
            {
                preflight.ThrowIfCancellationRequested();
                if (!names.Add(entry.Name))
                    throw new IOException("WebDAV has save names that collide on Windows.");
                string path = Join(prefix, entry.Name);
                if (entry.Directory)
                    await ScanAsync(path, depth + 1);
                else if (Allowed(path))
                    remote.Add(path, (path, entry));
            }
        }

        async Task RememberAsync(string path, Baseline entry)
        {
            if (baselines.TryGetValue(path, out var previous) && previous == entry)
                return;
            baselines[path] = entry;
            string temp = stateFile + ".tmp";
            await File.WriteAllTextAsync(temp, JsonSerializer.Serialize(baselines), CancellationToken.None);
            File.Move(temp, stateFile, overwrite: true);
        }
    }

    internal static bool Ignore(string name)
    {
        string lower = name.ToLowerInvariant();
        return lower.StartsWith('.') || lower.Contains(".conflict-") ||
            lower.EndsWith(".hub-edit.bak") || lower.EndsWith(".tmp") || lower.EndsWith(".part") ||
            lower is "crash.log" or "crash_history.log" or "last_error.log";
    }

    public static string Hash(byte[] content) => Convert.ToHexString(SHA256.HashData(content)).ToLowerInvariant();

    private static string Join(string parent, string name) =>
        parent.Length == 0 ? name : name.Length == 0 ? parent : parent + "/" + name;
}
