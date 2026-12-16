using System.Net.Http.Headers;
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
    IEnumerable<IWebDavSaveTarget> InactiveTargets() => [];
    IReadOnlySet<string> SharedRemoteAliases => new HashSet<string>();
    bool IsAllowedPath(string relativePath);
    IDisposable AcquireSyncLock();
    IReadOnlyCollection<string> ListFiles();
    Task<byte[]> ReadAsync(string relativePath, CancellationToken ct);
    Task CreateBackupAsync(CancellationToken ct);
    Task ImportAsync(WebDavImport file, CancellationToken ct);
    Task DeleteAsync(string relativePath, CancellationToken ct) => Task.CompletedTask;
}

public sealed record WebDavConflict(
    string RelativePath,
    string? LocalHash,
    string? RemoteHash,
    string? ConflictCopyPath);

public sealed record WebDavSyncResult(int Uploaded, int Downloaded, int Conflicts);
public sealed record WebDavGameSyncResult(GameEntry Game, WebDavSyncResult? Summary,
    bool SkippedBusy = false, string? Error = null)
{
    public Exception? Failure { get; init; }
}
public sealed record WebDavRemoteCollection(string Name, string Scope);
public sealed class WebDavAmbiguousCollectionException(IReadOnlyList<WebDavRemoteCollection> collections)
    : IOException("WebDAV collection ownership is ambiguous.")
{
    public IReadOnlyList<WebDavRemoteCollection> Collections { get; } = collections;
}
public sealed record WebDavBatchResult(IReadOnlyList<WebDavGameSyncResult> Games,
    IReadOnlyList<WebDavRemoteCollection> RemoteOnly, bool Cancelled);

public sealed class WebDavSaveSync(string dataRoot)
{
    private readonly SemaphoreSlim gate = new(1);
    private sealed record Baseline(
        string Hash,
        string? ConflictLocal = null,
        string? ConflictRemote = null,
        string? RemoteEtag = null,
        string? RemoteLastModified = null,
        long? RemoteSize = null,
        string? ConflictCopyPath = null);

    private string StateDir => Path.Combine(dataRoot, "webdav_sync_state");

    private string StateFilePath(string stateScope, string instance, string identity, string remoteAlias) =>
        Path.Combine(StateDir,
            Hash(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new[] { stateScope, instance, identity, remoteAlias }))) + ".json");

    private string AliasHintPath(string stateScope, string instance, string identity) =>
        Path.Combine(StateDir,
            Hash(Encoding.UTF8.GetBytes(JsonSerializer.Serialize(new[] { "alias", stateScope, instance, identity }))) + ".alias");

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
        bool uploadOnly, bool downloadOnly, CancellationToken stop, CancellationToken ct,
        string? resolvedAlias = null, bool missingOnly = false)
    {
        using var preflight = CancellationTokenSource.CreateLinkedTokenSource(stop, ct);
        await gate.WaitAsync(preflight.Token);
        try
        {
            using var guard = target.AcquireSyncLock();
            return await SyncLockedAsync(endpoint, target, uploadOnly, downloadOnly, stop, preflight.Token, ct,
                resolvedAlias, missingOnly);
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
        var ambiguous = new List<WebDavRemoteCollection>();
        var claimed = new HashSet<string>(StringComparer.Ordinal);
        using var client = selected is null ? new WebDavClient(endpoint) : null;
        IReadOnlyList<WebDavEntry> entries = [];
        if (client is not null)
        {
            try { entries = await client.ListAsync(client.Root, ct) ?? []; }
            catch (OperationCanceledException) when (ct.IsCancellationRequested) { return new([], [], true); }
        }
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
                string? match = client is null ? null : Claim(target);
                var summary = await SyncTargetAsync(endpoint, target, uploadOnly: false,
                    downloadOnly: false, stop: ct, ct: deadline.Token,
                    resolvedAlias: client is null ? null : match ?? target.RemoteAlias);
                if (client is not null)
                {
                    foreach (var inactive in target.InactiveTargets())
                    {
                        if (ct.IsCancellationRequested)
                            break;
                        if (Claim(inactive) is not { } alias)
                            continue;
                        var pulled = await SyncTargetAsync(endpoint, inactive, uploadOnly: false,
                            downloadOnly: true, stop: ct, ct: deadline.Token, resolvedAlias: alias, missingOnly: true);
                        summary = summary with { Downloaded = summary.Downloaded + pulled.Downloaded };
                    }
                }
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
            catch (WebDavAmbiguousCollectionException ex)
            {
                ambiguous.AddRange(ex.Collections);
                results.Add(new(game, null, Error: ex.Message) { Failure = ex });
            }
            catch (Exception ex) when (ex is IOException or HttpRequestException or
                UnauthorizedAccessException or InvalidOperationException or ArgumentException or JsonException)
            {
                results.Add(new(game, null, Error: ex.Message) { Failure = ex });
            }
        }
        if (ct.IsCancellationRequested)
            return new(results, [], ct.IsCancellationRequested);

        IEnumerable<WebDavRemoteCollection> manualCollections = ambiguous;
        if (client is not null)
            manualCollections = manualCollections.Concat(entries.Where(entry => entry.Directory && !claimed.Contains(entry.Name))
                .Select(entry => new WebDavRemoteCollection(entry.Name, client.StateScope)));
        var remoteOnly = manualCollections
            .DistinctBy(entry => entry.Name, StringComparer.Ordinal)
            .OrderBy(entry => entry.Name, StringComparer.OrdinalIgnoreCase)
            .ToArray();
        return new(results, remoteOnly, ct.IsCancellationRequested);

        string? Claim(IWebDavSaveTarget target)
        {
            string? alias = MatchAlias(target, entries, client!.StateScope);
            if (alias is not null)
                claimed.Add(alias);
            return alias;
        }
    }

    private static string? MatchAlias(IWebDavSaveTarget target, IReadOnlyList<WebDavEntry> entries, string scope)
    {
        var aliases = target.LegacyRemoteAliases.Append(target.RemoteAlias).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var sharedAliases = target.SharedRemoteAliases;
        var existing = entries.Where(entry => aliases.Contains(entry.Name) || sharedAliases.Contains(entry.Name)).ToArray();
        if (existing.Length > 1 || existing.Any(entry => !entry.Directory || sharedAliases.Contains(entry.Name)))
            throw Ambiguous(existing);
        if (existing.Length == 0 && sharedAliases.Contains(target.RemoteAlias))
            throw Ambiguous([]);
        return existing.SingleOrDefault()?.Name;

        WebDavAmbiguousCollectionException Ambiguous(IEnumerable<WebDavEntry> matches) =>
            new(matches.Where(entry => entry.Directory).Select(entry => new WebDavRemoteCollection(entry.Name, scope)).ToArray());
    }

    public async Task<(WebDavSyncResult Summary, string Directory)> RetrieveAsync(
        WebDavEndpoint endpoint, WebDavRemoteCollection collection, IRunningGameTracker tracker, CancellationToken ct = default)
    {
        using var client = new WebDavClient(endpoint);
        if (collection.Scope != client.StateScope || !WebDavClient.SafeSegment(collection.Name) || Ignore(collection.Name))
            throw new IOException("The WebDAV collection is no longer available.");
        var matches = (await client.ListAsync(client.Root, ct) ?? [])
            .Where(entry => entry.Name == collection.Name).ToArray();
        if (matches.Length != 1 || !matches[0].Directory)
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
        var result = await SyncTargetAsync(endpoint, target, uploadOnly: false, downloadOnly: true, default, ct,
            resolvedAlias: collection.Name);
        return (result, directory);
    }

    private async Task<WebDavSyncResult> SyncLockedAsync(WebDavEndpoint endpoint, IWebDavSaveTarget target,
        bool uploadOnly, bool downloadOnly, CancellationToken stop, CancellationToken preflight, CancellationToken ct,
        string? resolvedAlias, bool missingOnly)
    {
        using var client = new WebDavClient(endpoint);
        if (!WebDavClient.SafeSegment(target.RemoteAlias) || Ignore(target.RemoteAlias))
            throw new IOException("Invalid WebDAV game folder name.");
        string remoteAlias = resolvedAlias ??
            MatchAlias(target, await client.ListAsync(client.Root, preflight) ?? [], client.StateScope) ?? target.RemoteAlias;
        string folder = Join(client.Root, remoteAlias);
        Directory.CreateDirectory(StateDir);
        string stateFile = StateFilePath(client.StateScope, target.InstanceId, target.SaveIdentityKey, remoteAlias);
        string readStateFile = stateFile;
        if (!File.Exists(stateFile) && target.LegacyStateIdentity is { } legacy)
            readStateFile = StateFilePath(client.StateScope, legacy.InstanceId, legacy.SaveIdentityKey, remoteAlias);
        string? aliasHintFile = !string.Equals(remoteAlias, target.RemoteAlias, StringComparison.Ordinal)
            ? AliasHintPath(client.StateScope, target.InstanceId, target.SaveIdentityKey)
            : null;
        var baselines = await LoadBaselinesAsync(readStateFile, preflight);

        var local = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (string path in target.ListFiles())
            if (Allowed(target, path))
                local.Add(path, path);

        var remote = new Dictionary<string, (string Path, WebDavEntry Entry)>(StringComparer.OrdinalIgnoreCase);
        var remoteDirectories = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        await ScanAsync("", 0);

        int uploaded = 0, downloaded = 0, conflicts = 0;
        bool backedUp = false;
        var pendingMetadataRefresh = new List<(string RelativePath, string RemotePath, string LocalHash, long ExpectedSize)>();
        foreach (string path in local.Keys.Union(remote.Keys, StringComparer.OrdinalIgnoreCase)
                     .OrderBy(path => path, StringComparer.Ordinal))
        {
            if (stop.IsCancellationRequested)
                break;
            ct.ThrowIfCancellationRequested();
            bool hasLocal = local.TryGetValue(path, out var localPath);
            bool hasRemote = remote.TryGetValue(path, out var remoteFile);
            if ((!hasLocal && uploadOnly) || (!hasRemote && downloadOnly) || (hasLocal && missingOnly))
                continue;
            baselines.TryGetValue(path, out var baseline);
            byte[]? localBytes = hasLocal ? await target.ReadAsync(localPath!, ct) : null;
            string? localHash = localBytes is not null ? Hash(localBytes) : null;
            bool localChanged = hasLocal && (baseline is null || localHash != baseline.Hash);

            if (hasLocal && hasRemote && baseline is not null && RemoteMetadataMatches(remoteFile.Entry, baseline))
            {
                if (!localChanged)
                    continue;
                if (downloadOnly)
                    continue;
                var fastEtag = remoteFile.Entry.ETag;
                string fastRemotePath = Join(folder, remoteFile.Path);
                if (fastEtag is not { IsWeak: false })
                {
                    conflicts++;
                    continue;
                }
                var fastUpload = await client.UploadAsync(fastRemotePath, localBytes!, fastEtag, ct);
                if (!fastUpload.Succeeded)
                {
                    conflicts++;
                    continue;
                }
                uploaded++;
                await RememberAsync(path, new Baseline(
                    localHash!,
                    RemoteEtag: fastUpload.ETag,
                    RemoteLastModified: fastUpload.LastModified,
                    RemoteSize: localBytes!.LongLength));
                if (fastUpload.ETag is null && fastUpload.LastModified is null)
                    pendingMetadataRefresh.Add((path, fastRemotePath, localHash!, localBytes.LongLength));
                continue;
            }

            byte[]? remoteBytes = hasRemote
                ? await client.DownloadAsync(Join(folder, remoteFile.Path), remoteFile.Entry, ct) : null;
            string? remoteHash = remoteBytes is not null ? Hash(remoteBytes) : null;
            string? remoteEtag = hasRemote ? FormatStrongEtag(remoteFile.Entry.ETag) : null;
            string? remoteLastModified = hasRemote ? remoteFile.Entry.LastModified : null;
            long? remoteSize = remoteBytes?.LongLength;

            if (localHash == remoteHash)
            {
                await RememberAsync(path, new Baseline(
                    localHash!,
                    RemoteEtag: remoteEtag,
                    RemoteLastModified: remoteLastModified,
                    RemoteSize: remoteSize));
                continue;
            }

            bool remoteChanged = hasRemote && (baseline is null || remoteHash != baseline.Hash);
            if (!hasRemote || (hasLocal && localChanged && !remoteChanged))
            {
                if (downloadOnly)
                    continue;
                var etag = hasRemote ? remoteFile.Entry.ETag : null;
                string remotePath = Join(folder, hasRemote ? remoteFile.Path : NewRemotePath(path));
                if (hasRemote && etag is not { IsWeak: false })
                {
                    conflicts++;
                    continue;
                }
                var uploadResult = await client.UploadAsync(remotePath, localBytes!, etag, ct);
                if (!uploadResult.Succeeded)
                {
                    conflicts++;
                    continue;
                }
                uploaded++;
                await RememberAsync(path, new Baseline(
                    localHash!,
                    RemoteEtag: uploadResult.ETag,
                    RemoteLastModified: uploadResult.LastModified,
                    RemoteSize: localBytes!.LongLength));
                if (uploadResult.ETag is null && uploadResult.LastModified is null)
                    pendingMetadataRefresh.Add((path, remotePath, localHash!, localBytes.LongLength));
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
                await RememberAsync(path, new Baseline(
                    remoteHash!,
                    RemoteEtag: remoteEtag,
                    RemoteLastModified: remoteLastModified,
                    RemoteSize: remoteSize));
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
                await RememberAsync(path, new Baseline(
                    baseline?.Hash ?? "",
                    ConflictLocal: localHash,
                    ConflictRemote: remoteHash,
                    RemoteEtag: remoteEtag,
                    RemoteLastModified: remoteLastModified,
                    RemoteSize: remoteSize,
                    ConflictCopyPath: copy));
            }
        }

        if (pendingMetadataRefresh.Count > 0 && !stop.IsCancellationRequested && !ct.IsCancellationRequested)
        {
            foreach (var group in pendingMetadataRefresh.GroupBy(item => ParentPath(item.RemotePath), StringComparer.Ordinal))
            {
                if (stop.IsCancellationRequested || ct.IsCancellationRequested)
                    break;
                IReadOnlyList<WebDavEntry>? refreshed;
                try { refreshed = await client.ListAsync(group.Key, ct); }
                catch (Exception ex) when (ex is IOException or HttpRequestException or OperationCanceledException) { continue; }
                if (refreshed is null)
                    continue;
                foreach (var item in group)
                {
                    string leaf = LeafName(item.RemotePath);
                    var match = refreshed.FirstOrDefault(e => !e.Directory && string.Equals(e.Name, leaf, StringComparison.Ordinal))
                        ?? refreshed.FirstOrDefault(e => !e.Directory && string.Equals(e.Name, leaf, StringComparison.OrdinalIgnoreCase));
                    if (match is null || (match.Size is long s && s != item.ExpectedSize))
                        continue;
                    string? freshEtag = FormatStrongEtag(match.ETag);
                    if (freshEtag is null && string.IsNullOrEmpty(match.LastModified))
                        continue;
                    await RememberAsync(item.RelativePath, new Baseline(
                        item.LocalHash,
                        RemoteEtag: freshEtag,
                        RemoteLastModified: match.LastModified,
                        RemoteSize: match.Size ?? item.ExpectedSize));
                }
            }
        }
        return new WebDavSyncResult(uploaded, downloaded, conflicts);

        // Windows treats Save/ and SAVE/ as one directory. Reuse the longest
        // existing parent on a case-sensitive server, even for a new subtree.
        string NewRemotePath(string path)
        {
            int slash = path.LastIndexOf('/');
            while (slash > 0)
            {
                if (remoteDirectories.TryGetValue(path[..slash], out string? existing))
                    return existing + path[slash..];
                slash = path.LastIndexOf('/', slash - 1);
            }
            return path;
        }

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
                {
                    remoteDirectories.Add(path);
                    await ScanAsync(path, depth + 1);
                }
                else if (Allowed(target, path))
                    remote.Add(path, (path, entry));
            }
        }

        async Task RememberAsync(string path, Baseline entry)
        {
            if (baselines.TryGetValue(path, out var previous) && previous == entry)
                return;
            baselines[path] = entry;
            await SaveBaselinesAsync(stateFile, baselines, aliasHintFile, remoteAlias);
        }
    }

    public IReadOnlyList<WebDavConflict> ListConflicts(WebDavEndpoint endpoint, IWebDavSaveTarget target)
    {
        ArgumentNullException.ThrowIfNull(endpoint);
        ArgumentNullException.ThrowIfNull(target);
        if (!WebDavClient.TryComputeStateScope(endpoint, out string stateScope) || !Directory.Exists(StateDir))
            return [];

        string? stateFile = FindExistingStateFile(stateScope, target);
        if (stateFile is null)
            return [];

        Dictionary<string, Baseline> baselines;
        try
        {
            baselines = DeserializeBaselines(File.ReadAllText(stateFile));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return [];
        }

        var conflicted = baselines
            .Where(pair => pair.Value.ConflictLocal is not null || pair.Value.ConflictRemote is not null)
            .OrderBy(pair => pair.Key, StringComparer.OrdinalIgnoreCase)
            .ToArray();
        if (conflicted.Length == 0)
            return [];

        IReadOnlyCollection<string> localFiles;
        try { localFiles = target.ListFiles(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { localFiles = []; }

        var results = new List<WebDavConflict>(conflicted.Length);
        foreach (var (relPath, entry) in conflicted)
        {
            string? copyPath = entry.ConflictCopyPath is { } recorded &&
                IsConflictCopyFor(recorded, relPath) &&
                localFiles.Contains(recorded, StringComparer.OrdinalIgnoreCase)
                ? localFiles.First(f => StringComparer.OrdinalIgnoreCase.Equals(f, recorded))
                : localFiles.FirstOrDefault(f => IsConflictCopyFor(f, relPath));
            results.Add(new WebDavConflict(relPath, entry.ConflictLocal, entry.ConflictRemote, copyPath));
        }
        return results;
    }

    public async Task ResolveConflictKeepLocalAsync(WebDavEndpoint endpoint, IWebDavSaveTarget target,
        string relativePath, CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(endpoint);
        ArgumentNullException.ThrowIfNull(target);
        if (string.IsNullOrWhiteSpace(relativePath))
            throw new ArgumentException("Conflict file path is required.", nameof(relativePath));

        await gate.WaitAsync(ct);
        try
        {
            using var guard = target.AcquireSyncLock();
            string normalizedPath = relativePath.Replace('\\', '/');
            if (!Allowed(target, normalizedPath))
                throw new IOException($"Not an allowed WebDAV save path: {relativePath}");

            using var client = new WebDavClient(endpoint);
            if (!WebDavClient.SafeSegment(target.RemoteAlias) || Ignore(target.RemoteAlias))
                throw new IOException("Invalid WebDAV game folder name.");
            string remoteAlias = MatchAlias(target, await client.ListAsync(client.Root, ct) ?? [], client.StateScope)
                ?? target.RemoteAlias;
            string folder = Join(client.Root, remoteAlias);
            Directory.CreateDirectory(StateDir);
            string stateFile = StateFilePath(client.StateScope, target.InstanceId, target.SaveIdentityKey, remoteAlias);
            string readStateFile = !File.Exists(stateFile) && target.LegacyStateIdentity is { } legacy
                ? StateFilePath(client.StateScope, legacy.InstanceId, legacy.SaveIdentityKey, remoteAlias)
                : stateFile;
            string? aliasHintFile = !string.Equals(remoteAlias, target.RemoteAlias, StringComparison.Ordinal)
                ? AliasHintPath(client.StateScope, target.InstanceId, target.SaveIdentityKey)
                : null;
            var baselines = await LoadBaselinesAsync(readStateFile, ct);
            baselines.TryGetValue(normalizedPath, out var previousBaseline);

            string? localPath = target.ListFiles()
                .FirstOrDefault(f => StringComparer.OrdinalIgnoreCase.Equals(f, normalizedPath));
            if (localPath is null)
                throw new FileNotFoundException($"Local save file not found: {normalizedPath}", normalizedPath);
            byte[] localBytes = await target.ReadAsync(localPath, ct);
            string localHash = Hash(localBytes);

            var remoteInfo = await FindRemoteEntryAsync(client, folder, normalizedPath, ct);
            var uploadResult = await ForceUploadConflictAsync(client, remoteInfo, localBytes, ct);
            if (!uploadResult.Succeeded)
            {
                remoteInfo = await FindRemoteEntryAsync(client, folder, normalizedPath, ct);
                uploadResult = await ForceUploadConflictAsync(client, remoteInfo, localBytes, ct);
                if (!uploadResult.Succeeded)
                    throw new IOException($"Could not upload local save '{normalizedPath}' to resolve WebDAV conflict.");
            }

            string? resultEtag = uploadResult.ETag;
            string? resultLastModified = uploadResult.LastModified;
            long resultSize = localBytes.LongLength;
            if (resultEtag is null && resultLastModified is null)
            {
                var refreshed = await TryFindRemoteEntryAfterUploadAsync(client, remoteInfo.RemotePath, localBytes.LongLength, ct);
                if (refreshed is not null)
                {
                    resultEtag = FormatStrongEtag(refreshed.ETag);
                    resultLastModified = refreshed.LastModified;
                    resultSize = refreshed.Size ?? localBytes.LongLength;
                }
            }

            baselines[localPath] = new Baseline(
                localHash,
                RemoteEtag: resultEtag,
                RemoteLastModified: resultLastModified,
                RemoteSize: resultSize);
            await SaveBaselinesAsync(stateFile, baselines, aliasHintFile, remoteAlias);
            await RemoveConflictSidecarsAsync(target, normalizedPath, previousBaseline?.ConflictCopyPath, ct);
        }
        finally
        {
            gate.Release();
        }
    }

    public async Task ResolveConflictKeepCloudAsync(WebDavEndpoint endpoint, IWebDavSaveTarget target,
        string relativePath, CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(endpoint);
        ArgumentNullException.ThrowIfNull(target);
        if (string.IsNullOrWhiteSpace(relativePath))
            throw new ArgumentException("Conflict file path is required.", nameof(relativePath));

        await gate.WaitAsync(ct);
        try
        {
            using var guard = target.AcquireSyncLock();
            string normalizedPath = relativePath.Replace('\\', '/');
            if (!Allowed(target, normalizedPath))
                throw new IOException($"Not an allowed WebDAV save path: {relativePath}");

            using var client = new WebDavClient(endpoint);
            if (!WebDavClient.SafeSegment(target.RemoteAlias) || Ignore(target.RemoteAlias))
                throw new IOException("Invalid WebDAV game folder name.");
            string remoteAlias = MatchAlias(target, await client.ListAsync(client.Root, ct) ?? [], client.StateScope)
                ?? target.RemoteAlias;
            string folder = Join(client.Root, remoteAlias);
            Directory.CreateDirectory(StateDir);
            string stateFile = StateFilePath(client.StateScope, target.InstanceId, target.SaveIdentityKey, remoteAlias);
            string readStateFile = !File.Exists(stateFile) && target.LegacyStateIdentity is { } legacy
                ? StateFilePath(client.StateScope, legacy.InstanceId, legacy.SaveIdentityKey, remoteAlias)
                : stateFile;
            string? aliasHintFile = !string.Equals(remoteAlias, target.RemoteAlias, StringComparison.Ordinal)
                ? AliasHintPath(client.StateScope, target.InstanceId, target.SaveIdentityKey)
                : null;
            var baselines = await LoadBaselinesAsync(readStateFile, ct);
            baselines.TryGetValue(normalizedPath, out var previousBaseline);

            var localFiles = target.ListFiles();
            string? localPath = localFiles.FirstOrDefault(f => StringComparer.OrdinalIgnoreCase.Equals(f, normalizedPath));
            byte[]? localBytes = localPath is not null ? await target.ReadAsync(localPath, ct) : null;
            string? localHash = localBytes is not null ? Hash(localBytes) : null;

            var remoteInfo = await FindRemoteEntryAsync(client, folder, normalizedPath, ct);
            byte[] cloudBytes;
            string cloudHash;
            string? cloudEtag = null;
            string? cloudLastModified = null;
            long? cloudSize = null;

            if (remoteInfo.Entry is { } remoteEntry)
            {
                cloudBytes = await client.DownloadAsync(remoteInfo.RemotePath, remoteEntry, ct);
                cloudHash = Hash(cloudBytes);
                cloudEtag = FormatStrongEtag(remoteEntry.ETag);
                cloudLastModified = remoteEntry.LastModified;
                cloudSize = cloudBytes.LongLength;
            }
            else
            {
                string? sidecar = FindConflictSidecars(localFiles, normalizedPath, previousBaseline?.ConflictCopyPath)
                    .FirstOrDefault();
                if (sidecar is null)
                    throw new FileNotFoundException($"Remote save file not found: {normalizedPath}", normalizedPath);
                cloudBytes = await target.ReadAsync(sidecar, ct);
                cloudHash = Hash(cloudBytes);
            }

            if (localPath is not null)
                await target.CreateBackupAsync(ct);

            string destinationPath = localPath ?? normalizedPath;
            if (localPath is null || !string.Equals(localHash, cloudHash, StringComparison.Ordinal))
                await target.ImportAsync(new WebDavImport(destinationPath, cloudBytes, localHash), ct);

            baselines[destinationPath] = new Baseline(
                cloudHash,
                RemoteEtag: cloudEtag,
                RemoteLastModified: cloudLastModified,
                RemoteSize: cloudSize);
            await SaveBaselinesAsync(stateFile, baselines, aliasHintFile, remoteAlias);
            await RemoveConflictSidecarsAsync(target, normalizedPath, previousBaseline?.ConflictCopyPath, ct);
        }
        finally
        {
            gate.Release();
        }
    }

    private static async Task<WebDavUploadResult> ForceUploadConflictAsync(WebDavClient client,
        (string RemotePath, WebDavEntry? Entry) remoteInfo, byte[] localBytes, CancellationToken ct)
    {
        if (remoteInfo.Entry is { } entry)
        {
            if (entry.ETag is { IsWeak: false } strongTag)
                return await client.UploadAsync(remoteInfo.RemotePath, localBytes, strongTag, ct);
            return await client.UploadAsync(remoteInfo.RemotePath, localBytes, etag: null, ct, forceOverwrite: true);
        }
        return await client.UploadAsync(remoteInfo.RemotePath, localBytes, etag: null, ct, forceOverwrite: false);
    }

    private static async Task<(string RemotePath, WebDavEntry? Entry)> FindRemoteEntryAsync(
        WebDavClient client, string folder, string relativePath, CancellationToken ct)
    {
        string[] parts = relativePath.Split('/');
        if (parts.Length > 17)
            throw new IOException("WebDAV save folders are nested too deeply.");

        string currentDir = folder;
        string matchedPrefix = "";
        for (int i = 0; i < parts.Length - 1; i++)
        {
            var entries = await client.ListAsync(currentDir, ct);
            if (entries is null)
                return (Join(folder, Join(matchedPrefix, string.Join('/', parts[i..]))), null);
            var matches = entries.Where(e => string.Equals(e.Name, parts[i], StringComparison.OrdinalIgnoreCase)).ToArray();
            if (matches.Length > 1)
                throw new IOException("WebDAV has save names that collide on Windows.");
            if (matches.Length == 0 || !matches[0].Directory)
                return (Join(folder, Join(matchedPrefix, string.Join('/', parts[i..]))), null);
            matchedPrefix = Join(matchedPrefix, matches[0].Name);
            currentDir = Join(folder, matchedPrefix);
        }

        string leaf = parts[^1];
        var leafEntries = await client.ListAsync(currentDir, ct);
        if (leafEntries is null)
            return (Join(folder, Join(matchedPrefix, leaf)), null);
        var leafMatches = leafEntries.Where(e => string.Equals(e.Name, leaf, StringComparison.OrdinalIgnoreCase)).ToArray();
        if (leafMatches.Length > 1)
            throw new IOException("WebDAV has save names that collide on Windows.");
        if (leafMatches.Length == 1 && !leafMatches[0].Directory)
            return (Join(folder, Join(matchedPrefix, leafMatches[0].Name)), leafMatches[0]);
        return (Join(folder, Join(matchedPrefix, leaf)), null);
    }

    private static async Task<WebDavEntry?> TryFindRemoteEntryAfterUploadAsync(
        WebDavClient client, string remotePath, long expectedSize, CancellationToken ct)
    {
        try
        {
            var refreshed = await client.ListAsync(ParentPath(remotePath), ct);
            if (refreshed is null)
                return null;
            string leaf = LeafName(remotePath);
            var match = refreshed.FirstOrDefault(e => !e.Directory && string.Equals(e.Name, leaf, StringComparison.Ordinal))
                ?? refreshed.FirstOrDefault(e => !e.Directory && string.Equals(e.Name, leaf, StringComparison.OrdinalIgnoreCase));
            if (match is null || (match.Size is long s && s != expectedSize))
                return null;
            return match;
        }
        catch (Exception ex) when (ex is IOException or HttpRequestException or OperationCanceledException)
        {
            return null;
        }
    }

    private string? FindExistingStateFile(string stateScope, IWebDavSaveTarget target)
    {
        var candidateAliases = new List<string>();
        string hintPath = AliasHintPath(stateScope, target.InstanceId, target.SaveIdentityKey);
        if (File.Exists(hintPath))
        {
            try
            {
                string hinted = File.ReadAllText(hintPath).Trim();
                if (!string.IsNullOrEmpty(hinted))
                    candidateAliases.Add(hinted);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
        candidateAliases.Add(target.RemoteAlias);
        candidateAliases.AddRange(target.LegacyRemoteAliases);

        var identities = new List<(string Instance, string Identity)> { (target.InstanceId, target.SaveIdentityKey) };
        if (target.LegacyStateIdentity is { } legacy)
            identities.Add(legacy);

        foreach (string alias in candidateAliases.Distinct(StringComparer.Ordinal))
        {
            foreach (var (instance, identity) in identities)
            {
                string path = StateFilePath(stateScope, instance, identity, alias);
                if (File.Exists(path))
                    return path;
            }
        }
        return null;
    }

    private static async Task<Dictionary<string, Baseline>> LoadBaselinesAsync(string stateFile, CancellationToken ct)
    {
        if (!File.Exists(stateFile))
            return new Dictionary<string, Baseline>(StringComparer.OrdinalIgnoreCase);
        return DeserializeBaselines(await File.ReadAllTextAsync(stateFile, ct));
    }

    private static Dictionary<string, Baseline> DeserializeBaselines(string json)
    {
        var baselines = new Dictionary<string, Baseline>(StringComparer.OrdinalIgnoreCase);
        foreach (var entry in JsonSerializer.Deserialize<Dictionary<string, Baseline>>(json) ?? [])
            baselines[entry.Key] = entry.Value;
        return baselines;
    }

    private static async Task SaveBaselinesAsync(string stateFile, Dictionary<string, Baseline> baselines,
        string? aliasHintFile = null, string? remoteAlias = null)
    {
        string temp = stateFile + ".tmp";
        await File.WriteAllTextAsync(temp, JsonSerializer.Serialize(baselines), CancellationToken.None);
        File.Move(temp, stateFile, overwrite: true);
        if (aliasHintFile is not null && !string.IsNullOrEmpty(remoteAlias))
        {
            try
            {
                string hintTmp = aliasHintFile + ".tmp";
                await File.WriteAllTextAsync(hintTmp, remoteAlias, CancellationToken.None);
                File.Move(hintTmp, aliasHintFile, overwrite: true);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
        }
    }

    private static bool Allowed(IWebDavSaveTarget target, string path) =>
        path.Split('/').All(name => WebDavClient.SafeSegment(name) && !Ignore(name)) &&
        target.IsAllowedPath(path);

    private static string? FormatStrongEtag(EntityTagHeaderValue? etag) =>
        etag is { IsWeak: false } && etag.Tag != "*" ? etag.ToString() : null;

    private static bool RemoteMetadataMatches(WebDavEntry entry, Baseline baseline)
    {
        if (baseline.ConflictLocal is not null || baseline.ConflictRemote is not null)
            return false;
        if (string.IsNullOrEmpty(baseline.Hash))
            return false;
        if (entry.Size is long entrySize && baseline.RemoteSize is long baseSize && entrySize != baseSize)
            return false;
        if (FormatStrongEtag(entry.ETag) is { } entryEtag && !string.IsNullOrEmpty(baseline.RemoteEtag))
            return string.Equals(entryEtag, baseline.RemoteEtag, StringComparison.Ordinal);
        if (!string.IsNullOrEmpty(entry.LastModified) && !string.IsNullOrEmpty(baseline.RemoteLastModified) &&
            entry.Size is >= 0 && baseline.RemoteSize is >= 0)
            return string.Equals(entry.LastModified, baseline.RemoteLastModified, StringComparison.Ordinal) &&
                entry.Size == baseline.RemoteSize;
        return false;
    }

    private static async Task RemoveConflictSidecarsAsync(IWebDavSaveTarget target, string relativePath,
        string? recordedCopyPath, CancellationToken ct)
    {
        var sidecars = FindConflictSidecars(target.ListFiles(), relativePath, recordedCopyPath);
        foreach (string sidecar in sidecars)
            await target.DeleteAsync(sidecar, ct);
    }

    private static IReadOnlyList<string> FindConflictSidecars(IReadOnlyCollection<string> localFiles,
        string relativePath, string? recordedCopyPath)
    {
        var matches = new List<string>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        if (recordedCopyPath is not null && IsConflictCopyFor(recordedCopyPath, relativePath))
        {
            string? existing = localFiles.FirstOrDefault(f => StringComparer.OrdinalIgnoreCase.Equals(f, recordedCopyPath));
            if (existing is not null && seen.Add(existing))
                matches.Add(existing);
        }
        foreach (string candidate in localFiles)
        {
            if (IsConflictCopyFor(candidate, relativePath) && seen.Add(candidate))
                matches.Add(candidate);
        }
        return matches;
    }

    private static bool IsConflictCopyFor(string candidate, string relativePath)
    {
        string candidateNorm = candidate.Replace('\\', '/');
        string targetNorm = relativePath.Replace('\\', '/');
        if (StringComparer.OrdinalIgnoreCase.Equals(candidateNorm, targetNorm))
            return false;
        string targetParent = targetNorm.Contains('/') ? targetNorm[..(targetNorm.LastIndexOf('/') + 1)] : "";
        string candidateParent = candidateNorm.Contains('/') ? candidateNorm[..(candidateNorm.LastIndexOf('/') + 1)] : "";
        if (!StringComparer.OrdinalIgnoreCase.Equals(targetParent, candidateParent))
            return false;
        string targetLeaf = targetNorm[targetParent.Length..];
        string candidateLeaf = candidateNorm[candidateParent.Length..];
        string extension = Path.GetExtension(targetLeaf);
        string stem = Path.GetFileNameWithoutExtension(targetLeaf);
        string prefix = stem + ".conflict-";
        return candidateLeaf.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) &&
            candidateLeaf.EndsWith(extension, StringComparison.OrdinalIgnoreCase) &&
            candidateLeaf.Length > prefix.Length + extension.Length;
    }

    private static string ParentPath(string remotePath)
    {
        int slash = remotePath.LastIndexOf('/');
        return slash < 0 ? "" : remotePath[..slash];
    }

    private static string LeafName(string remotePath)
    {
        int slash = remotePath.LastIndexOf('/');
        return slash < 0 ? remotePath : remotePath[(slash + 1)..];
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
