using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

public sealed class OfflineSaveEditorStore : IOfflineSaveEditorStore, IDisposable
{
    private readonly string dataRoot;
    private readonly SaveManagementService service;
    private readonly IRunningGameTracker tracker;
    private readonly Func<string?> defaultEncoding;
    private readonly EventHandler<RunningGameState> stateHandler;
    private readonly System.Runtime.CompilerServices.ConditionalWeakTable<OfflineSaveSnapshot, SnapshotTarget> snapshotTargets = new();
    private sealed record SnapshotTarget(GameEntry Game, SaveTarget Target);

    public event EventHandler? RunningStateChanged;

    public OfflineSaveEditorStore(string dataRoot, IRunningGameTracker tracker, Func<string?>? defaultEncoding = null)
    {
        this.dataRoot = Path.GetFullPath(dataRoot);
        this.tracker = tracker ?? throw new ArgumentNullException(nameof(tracker));
        this.defaultEncoding = defaultEncoding ?? (() => null);
        service = new SaveManagementService(this.dataRoot, tracker);
        stateHandler = (_, _) => RunningStateChanged?.Invoke(this, EventArgs.Empty);
        this.tracker.StateChanged += stateHandler;
    }

    public bool IsRunning(GameEntry game)
    {
        ArgumentNullException.ThrowIfNull(game);
        return tracker.IsInstanceRunning(game.InstanceId) || tracker.IsPathRunning(game.FolderPath);
    }

    public async Task<OfflineSaveSnapshot> ReadSelectedTargetAsync(GameEntry game, CancellationToken ct)
    {
        ArgumentNullException.ThrowIfNull(game);
        if (IsRunning(game))
            throw new GameInstanceBusyException(game.InstanceId, isRunning: true, operation: "offline-save-edit",
                "Close the running game before editing its saves.");

        SaveTarget target = ResolveSelectedTarget(game);
        if (tracker.IsPathRunning(target.Directory))
            throw new GameInstanceBusyException(game.InstanceId, isRunning: true, operation: "offline-save-edit",
                "Close the running game before editing its saves.");
        var files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (SaveFileInfo file in service.ListFiles(target.Id))
        {
            ct.ThrowIfCancellationRequested();
            string fullPath = SaveManager.CheckedPath(target.Directory, file.RelativePath);
            if (File.Exists(fullPath))
                files[file.RelativePath] = await File.ReadAllBytesAsync(fullPath, ct);
        }

        string encoding = GameTextEncoding.ResolveEffectiveCliEncoding(AppSettings.Load(dataRoot), game, dataRoot)
            ?? EngineLauncher.NormalizeEncodingCli(defaultEncoding())
            ?? "sjis";
        bool isRance10 = string.Equals(game.TitleKey, "rance10", StringComparison.OrdinalIgnoreCase);
        string saveData = SaveManager.CheckedPath(target.Directory, "SaveData");
        bool hasSaveData = Directory.Exists(saveData) && !SaveManager.InGameRoot(target.Directory, game) && !service.ListTargets(game).Any(other =>
            other.Id != target.Id && SaveManager.SamePath(other.Directory, saveData));

        var snapshot = new OfflineSaveSnapshot(target.Name, encoding, isRance10, hasSaveData, files);
        snapshotTargets.Add(snapshot, new(game, target));
        return snapshot;
    }

    public async Task<IOfflineSaveEditPlan> PlanAsync(
        OfflineSaveSnapshot snapshot,
        IReadOnlyDictionary<string, byte[]> replacements,
        CancellationToken ct)
    {
        ArgumentNullException.ThrowIfNull(snapshot);
        ArgumentNullException.ThrowIfNull(replacements);
        if (!snapshotTargets.TryGetValue(snapshot, out var resolved))
            throw new InvalidOperationException("Save snapshot is no longer bound to a selected save target.");
        if (!snapshot.IsRance10 || resolved.Game.Engine != GameEngine.System4)
            throw new OfflineSaveFormatException();

        string stagingDir = Path.Combine(PortablePaths.GetStagingDirectory(dataRoot), $"alicehub-edit-{Guid.NewGuid():N}");
        SaveManager.CheckLinks(stagingDir);
        Directory.CreateDirectory(stagingDir);
        try
        {
            var writes = new List<SaveManagementService.Write>();
            foreach (var (relativePath, content) in replacements)
            {
                ct.ThrowIfCancellationRequested();
                string normalized = SaveManager.ValidateRelative(relativePath);
                string staged = SaveManager.CheckedPath(stagingDir, normalized);
                Directory.CreateDirectory(Path.GetDirectoryName(staged)!);
                await File.WriteAllBytesAsync(staged, content, ct);
                writes.Add(new(normalized, staged));
            }

            SaveChangePlan plan = service.PlanEditorReplacement(resolved.Target.Id, writes, ct);
            return new OfflineSaveEditPlan(service, tracker, resolved.Game, resolved.Target, stagingDir, plan, snapshot);
        }
        catch
        {
            TryDeleteDirectory(stagingDir);
            throw;
        }
    }

    private SaveTarget ResolveSelectedTarget(GameEntry game)
    {
        IReadOnlyList<SaveTarget> targets = service.ListTargets(game);
        return targets.FirstOrDefault(t => t.IsSelected)
            ?? targets.FirstOrDefault()
            ?? throw new IOException("No save target is available for this game.");
    }

    public void Dispose()
    {
        tracker.StateChanged -= stateHandler;
    }

    private static void TryDeleteDirectory(string path)
    {
        try
        {
            if (Directory.Exists(path))
                Directory.Delete(path, recursive: true);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    private sealed class OfflineSaveEditPlan(
        SaveManagementService service,
        IRunningGameTracker tracker,
        GameEntry game,
        SaveTarget target,
        string stagingDir,
        SaveChangePlan plan,
        OfflineSaveSnapshot snapshot) : IOfflineSaveEditPlan
    {
        public IReadOnlyList<string> Conflicts => plan.Conflicts;

        public Task ApplyWithBackupAsync(bool overwriteConfirmed, CancellationToken ct) => Task.Run(() =>
        {
            using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, target.Directory, "offline-save-edit");
            if (!overwriteConfirmed && Conflicts.Count > 0)
                throw new IOException("Existing saves would be overwritten. Confirm the conflicts first.");
            var selected = service.ListTargets(game).Single(item => item.IsSelected);
            if (selected.Id != target.Id || !SaveManager.SamePath(selected.Directory, target.Directory))
                throw new IOException("The selected save target changed. Open the editor again.");
            var paths = snapshot.Files.Keys.Concat(plan.Changes.Writes.Select(write => write.Destination))
                .Distinct(StringComparer.OrdinalIgnoreCase);
            foreach (string path in paths)
            {
                ct.ThrowIfCancellationRequested();
                string fullPath = SaveManager.CheckedPath(target.Directory, path);
                if (!snapshot.Files.TryGetValue(path, out var original))
                {
                    if (File.Exists(fullPath))
                        throw new IOException("The save files changed while editing. Open the editor again.");
                    continue;
                }
                if (!File.Exists(fullPath) || new FileInfo(fullPath).Length != original.LongLength)
                    throw new IOException("The save files changed while editing. Open the editor again.");
                using var stream = File.OpenRead(fullPath);
                if (!SHA256.HashData(stream).AsSpan().SequenceEqual(SHA256.HashData(original)))
                    throw new IOException("The save files changed while editing. Open the editor again.");
            }
            service.CreateBackupLocked(target.Id, ct, plan.Changes.Writes.Select(write => write.Destination).ToArray());
            service.ApplyLocked(plan, overwriteConfirmed ? SaveConflictPolicy.Overwrite : SaveConflictPolicy.Reject, ct);
        }, ct);

        public void Dispose() => TryDeleteDirectory(stagingDir);
    }
}

public sealed class SharedWebDavSaveTarget : IWebDavSaveTarget
{
    private readonly string dataRoot;
    private readonly IReadOnlyList<GameEntry> library;
    private readonly SaveManagementService service;
    private readonly IRunningGameTracker tracker;
    private readonly GameEntry game;
    private readonly SaveTarget target;
    private readonly Lazy<HashSet<string>> sharedAliases;
    private readonly HashSet<string> ownershipAliases = new(StringComparer.OrdinalIgnoreCase);

    public SharedWebDavSaveTarget(string dataRoot, IRunningGameTracker tracker, GameEntry game, IReadOnlyList<GameEntry> library)
        : this(dataRoot, tracker, game, library, null)
    {
    }

    internal SharedWebDavSaveTarget(string dataRoot, IRunningGameTracker tracker, GameEntry game,
        IReadOnlyList<GameEntry> library, string? retrievalAlias, SaveTarget? explicitTarget = null,
        SaveManagementService? existingService = null, bool ownershipOnly = false)
    {
        this.dataRoot = dataRoot;
        this.library = library;
        this.tracker = tracker ?? throw new ArgumentNullException(nameof(tracker));
        this.game = game ?? throw new ArgumentNullException(nameof(game));
        sharedAliases = new(FindSharedAliases);
        service = existingService ?? new SaveManagementService(dataRoot, tracker);
        if (retrievalAlias is not null)
        {
            target = service.ListTargets(game).Single(t => t.Id.Profile == "default");
            RemoteAlias = retrievalAlias;
            SaveIdentityKey = game.SaveIdentityKey;
            LegacyRemoteAliases = [];
            return;
        }
        target = explicitTarget ?? service.ListTargets(game).Single(t => t.IsSelected);
        bool defaultTarget = string.Equals(target.Id.Profile, "default", StringComparison.OrdinalIgnoreCase);
        SaveIdentityKey = defaultTarget
            ? game.SaveIdentityKey
            : $"{game.SaveIdentityKey}__{target.Id.Profile}";
        string alias = AndroidFolderName(game);
        bool useAndroidAlias = !ownershipOnly && !game.IsLinked && defaultTarget && IsPublicAlias(alias) &&
            library.Count(entry => !entry.IsLinked && string.Equals(AndroidFolderName(entry), alias,
                StringComparison.OrdinalIgnoreCase)) <= 1;
        RemoteAlias = useAndroidAlias ? alias : HashedAlias(SaveIdentityKey);
        ownershipAliases.Add(HashedAlias(SaveIdentityKey));
        var legacy = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        string previousInstance = GameInstanceIdentity.ComputeLegacyWebDavInstanceId(game.FolderPath, dataRoot, game.IsLinked);
        string identity = game.SaveIdentityKey;
        string computed = GameInstanceIdentity.ComputeSaveIdentityKey(game.FolderPath, dataRoot, game.Engine, game.IsLinked);
        if (string.Equals(identity, computed, StringComparison.Ordinal))
        {
            string previousKey = computed[..(computed.IndexOf(':') + 1)] + previousInstance;
            if (!defaultTarget)
                previousKey += "__" + target.Id.Profile;
            if (previousInstance != InstanceId || previousKey != SaveIdentityKey)
            {
                LegacyStateIdentity = (previousInstance, previousKey);
                string previousAlias = HashedAlias(previousKey);
                ownershipAliases.Add(previousAlias);
                if (!useAndroidAlias)
                    legacy.Add(previousAlias);
            }
        }
        if (!game.IsLinked && defaultTarget)
        {
            if (IsPublicAlias(alias))
                ownershipAliases.Add(alias);
            foreach (string? candidate in new[] { game.Title, game.CatalogGameId })
            {
                if (candidate is null || !IsPublicAlias(candidate))
                    continue;
                ownershipAliases.Add(candidate);
                if (!ownershipOnly && !library.Any(entry => !string.Equals(entry.InstanceId, game.InstanceId, StringComparison.OrdinalIgnoreCase) &&
                        (string.Equals(entry.Title, candidate, StringComparison.OrdinalIgnoreCase) ||
                         string.Equals(AndroidFolderName(entry), candidate, StringComparison.OrdinalIgnoreCase) ||
                         string.Equals(entry.CatalogGameId, candidate, StringComparison.OrdinalIgnoreCase))))
                    legacy.Add(candidate);
            }
        }
        ownershipAliases.UnionWith(legacy);
        legacy.Remove(RemoteAlias);
        LegacyRemoteAliases = legacy.ToArray();
    }

    public string InstanceId => game.InstanceId;
    public string SaveIdentityKey { get; }
    public string RemoteAlias { get; }
    public IReadOnlyCollection<string> LegacyRemoteAliases { get; }
    public (string InstanceId, string SaveIdentityKey)? LegacyStateIdentity { get; }
    public IReadOnlySet<string> SharedRemoteAliases => sharedAliases.Value;

    public IEnumerable<IWebDavSaveTarget> InactiveTargets() => service.ListTargets(game)
        .Where(candidate => candidate.Id != target.Id)
        .Select(candidate => new SharedWebDavSaveTarget(dataRoot, tracker, game, library, null, candidate, service));

    private HashSet<string> FindSharedAliases()
    {
        var shared = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var ownershipService = new SaveManagementService(dataRoot, tracker);
        foreach (var peer in library.Append(game)
            .DistinctBy(entry => GameInstanceIdentity.NormalizePath(entry.FolderPath), StringComparer.OrdinalIgnoreCase))
        {
            bool sameGame = SaveManager.SamePath(peer.FolderPath, game.FolderPath);
            foreach (var slot in ownershipService.ListTargets(peer))
            {
                if (sameGame && slot.Id == target.Id)
                    continue;
                var candidate = new SharedWebDavSaveTarget(dataRoot, tracker, peer, library, null, slot, ownershipService, ownershipOnly: true);
                foreach (string alias in candidate.ownershipAliases)
                    if (ownershipAliases.Contains(alias))
                        shared.Add(alias);
            }
        }
        return shared;
    }

    private static string HashedAlias(string key) =>
        "~win-" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(key))).ToLowerInvariant();

    private static bool IsPublicAlias(string alias) =>
        WebDavClient.SafeSegment(alias) && !WebDavSaveSync.Ignore(alias) &&
        !alias.StartsWith("~win-", StringComparison.OrdinalIgnoreCase);

    private static string AndroidFolderName(GameEntry entry)
    {
        string leaf = Path.GetFileName(Path.TrimEndingDirectorySeparator(entry.FolderPath));
        return entry.Engine == GameEngine.System4 &&
            string.Equals(GameLibrary.ReadSystem4SaveFolder(GameLibrary.ResolveEffectiveGameDirectory(entry.FolderPath)),
                "SaveDataDSR", StringComparison.OrdinalIgnoreCase) ? leaf + "__SaveDataDSR" : leaf;
    }

    public bool IsAllowedPath(string relativePath)
    {
        try { _ = service.OwnedPath(game, target, relativePath); return true; }
        catch (Exception ex) when (ex is IOException or ArgumentException) { return false; }
    }

    public IDisposable AcquireSyncLock() =>
        tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, target.Directory, "webdav-sync");

    public IReadOnlyCollection<string> ListFiles() =>
        service.ListFiles(target.Id).Select(f => f.RelativePath).ToArray();

    public async Task<byte[]> ReadAsync(string relativePath, CancellationToken ct)
    {
        string fullPath = service.OwnedPath(game, target, relativePath);
        return await File.ReadAllBytesAsync(fullPath, ct);
    }

    public Task CreateBackupAsync(CancellationToken ct) => Task.Run(() =>
    {
        if (service.ListFiles(target.Id).Count > 0)
            service.CreateBackupLocked(target.Id, ct);
    }, ct);

    public async Task ImportAsync(WebDavImport file, CancellationToken ct)
    {
        ArgumentNullException.ThrowIfNull(file);
        string destination = service.OwnedPath(game, target, file.RelativePath);

        string stagingDir = Path.Combine(Path.GetTempPath(), $"alicehub-webdav-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stagingDir);
        try
        {
            string stagedPath = Path.Combine(stagingDir, "save");
            await File.WriteAllBytesAsync(stagedPath, file.Content, ct);
            SaveChangePlan plan = service.PlanSyncImport(target.Id, file.RelativePath, stagedPath);
            SaveConflictPolicy policy = SaveConflictPolicy.Reject;
            if (file.ExpectedHash is not null)
            {
                if (plan.Conflicts.Count != 1 || !string.Equals(file.ExpectedHash,
                    WebDavSaveSync.Hash(await File.ReadAllBytesAsync(destination, ct)), StringComparison.Ordinal))
                    throw new IOException($"The local WebDAV save changed before import: {file.RelativePath}");
                policy = SaveConflictPolicy.Overwrite;
            }
            service.ApplyLocked(plan, policy, ct);
        }
        finally
        {
            try
            {
                if (Directory.Exists(stagingDir))
                    Directory.Delete(stagingDir, recursive: true);
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }

    public Task DeleteAsync(string relativePath, CancellationToken ct) => Task.Run(() =>
    {
        ct.ThrowIfCancellationRequested();
        string fullPath = service.OwnedPath(game, target, relativePath);
        if (!File.Exists(fullPath))
            return;
        SaveChangePlan plan = service.PlanFileChange(target.Id, new SaveFileChange(SaveFileAction.Delete, relativePath));
        service.ApplyLocked(plan, SaveConflictPolicy.Reject, ct);
    }, ct);
}
