using System.Security.Cryptography;

namespace AliceHub.Core;

public sealed class OfflineSaveEditorStore : IOfflineSaveEditorStore, IDisposable
{
    private readonly string dataRoot;
    private readonly SaveManagementService service;
    private readonly IRunningGameTracker tracker;
    private readonly Func<string?> defaultEncoding;
    private readonly EventHandler<RunningGameState> stateHandler;
    private readonly Dictionary<OfflineSaveSnapshot, (GameEntry Game, SaveTarget Target)> snapshotTargets = new(ReferenceEqualityComparer.Instance);
    private readonly object gate = new();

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
        var files = new Dictionary<string, byte[]>(StringComparer.OrdinalIgnoreCase);
        foreach (SaveFileInfo file in service.ListFiles(target.Id))
        {
            ct.ThrowIfCancellationRequested();
            string fullPath = Path.Combine(target.Directory, file.RelativePath.Replace('/', Path.DirectorySeparatorChar));
            if (File.Exists(fullPath))
                files[file.RelativePath] = await File.ReadAllBytesAsync(fullPath, ct);
        }

        string encoding = GameTextEncoding.ResolveEffectiveCliEncoding(AppSettings.Load(dataRoot), game, dataRoot)
            ?? EngineLauncher.NormalizeEncodingCli(defaultEncoding())
            ?? "sjis";
        bool isRance10 = string.Equals(game.CatalogGameId, "rance10", StringComparison.OrdinalIgnoreCase) ||
            game.Title.Contains("Rance 10", StringComparison.OrdinalIgnoreCase) ||
            game.Title.Contains("兰斯10", StringComparison.OrdinalIgnoreCase) ||
            game.Title.Contains("ランス10", StringComparison.OrdinalIgnoreCase);
        bool hasSaveData = files.Count > 0;

        var snapshot = new OfflineSaveSnapshot(target.Name, encoding, isRance10, hasSaveData, files);
        lock (gate)
            snapshotTargets[snapshot] = (game, target);
        return snapshot;
    }

    public async Task<IOfflineSaveEditPlan> PlanAsync(
        OfflineSaveSnapshot snapshot,
        IReadOnlyDictionary<string, byte[]> replacements,
        CancellationToken ct)
    {
        ArgumentNullException.ThrowIfNull(snapshot);
        ArgumentNullException.ThrowIfNull(replacements);
        (GameEntry Game, SaveTarget Target) resolved;
        lock (gate)
        {
            if (!snapshotTargets.TryGetValue(snapshot, out resolved))
                throw new InvalidOperationException("Save snapshot is no longer bound to a selected save target.");
        }

        string stagingDir = Path.Combine(Path.GetTempPath(), $"alicehub-edit-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stagingDir);
        try
        {
            foreach (var (relativePath, content) in replacements)
            {
                ct.ThrowIfCancellationRequested();
                string normalized = relativePath.Replace('\\', '/').TrimStart('/');
                if (normalized.Length == 0 || normalized.Contains("..", StringComparison.Ordinal))
                    throw new IOException($"Invalid save file path: {relativePath}");
                string staged = Path.Combine(stagingDir, normalized.Replace('/', Path.DirectorySeparatorChar));
                Directory.CreateDirectory(Path.GetDirectoryName(staged)!);
                await File.WriteAllBytesAsync(staged, content, ct);
            }

            SaveChangePlan plan = await service.PlanImportAsync(resolved.Target.Id, new SaveImportSource.Directory(stagingDir), ct);
            return new OfflineSaveEditPlan(service, tracker, resolved.Game, resolved.Target, stagingDir, plan);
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
        SaveChangePlan plan) : IOfflineSaveEditPlan
    {
        public IReadOnlyList<string> Conflicts => plan.Conflicts;

        public Task ApplyWithBackupAsync(bool overwriteConfirmed, CancellationToken ct) => Task.Run(() =>
        {
            try
            {
                using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, target.Directory, "offline-save-edit");
                if (service.ListFiles(target.Id).Count > 0)
                    service.CreateBackupLocked(target.Id, ct);
                service.ApplyLocked(plan, overwriteConfirmed ? SaveConflictPolicy.Overwrite : SaveConflictPolicy.Reject, ct);
            }
            finally
            {
                TryDeleteDirectory(stagingDir);
            }
        }, ct);
    }
}

public sealed class SharedWebDavSaveTarget : IWebDavSaveTarget
{
    private readonly SaveManagementService service;
    private readonly IRunningGameTracker tracker;
    private readonly GameEntry game;
    private readonly SaveTarget target;
    private readonly SaveImportPaths allowedPaths;

    public SharedWebDavSaveTarget(string dataRoot, IRunningGameTracker tracker, GameEntry game, IReadOnlyList<GameEntry> library)
    {
        this.tracker = tracker ?? throw new ArgumentNullException(nameof(tracker));
        this.game = game ?? throw new ArgumentNullException(nameof(game));
        service = new SaveManagementService(dataRoot, tracker);
        IReadOnlyList<SaveTarget> targets = service.ListTargets(game);
        target = targets.FirstOrDefault(t => t.IsSelected)
            ?? targets.FirstOrDefault()
            ?? throw new IOException("No save target is available for this game.");
        allowedPaths = new SaveImportPaths(game);
        SaveIdentityKey = string.IsNullOrWhiteSpace(target.Id.Profile)
            ? game.SaveIdentityKey
            : $"{game.SaveIdentityKey}__{target.Id.Profile}";
        bool uniqueTitle = library.Count(entry => string.Equals(entry.Title, game.Title, StringComparison.OrdinalIgnoreCase)) == 1;
        RemoteAlias = uniqueTitle && string.IsNullOrWhiteSpace(target.Id.Profile) ? game.Title : SaveIdentityKey;
    }

    public string InstanceId => game.InstanceId;
    public string SaveIdentityKey { get; }
    public string RemoteAlias { get; }

    private bool TryNormalizeAllowedPath(string relativePath, out string normalized)
    {
        normalized = string.Empty;
        if (string.IsNullOrWhiteSpace(relativePath))
            return false;
        try
        {
            string validated = SaveManager.ValidateRelative(relativePath);
            if (validated.Split('/').Any(part => part.StartsWith('.')))
                return false;
            if (!allowedPaths.IsLooseSave(Path.GetFileName(validated)))
                return false;
            normalized = allowedPaths.Normalize(validated);
            return true;
        }
        catch (Exception ex) when (ex is IOException or ArgumentException)
        {
            return false;
        }
    }

    public bool IsAllowedPath(string relativePath) => TryNormalizeAllowedPath(relativePath, out _);

    public IDisposable AcquireSyncLock() =>
        tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, target.Directory, "webdav-sync");

    public IReadOnlyCollection<string> ListFiles() =>
        service.ListFiles(target.Id).Select(f => f.RelativePath).ToArray();

    public async Task<byte[]> ReadAsync(string relativePath, CancellationToken ct)
    {
        if (!TryNormalizeAllowedPath(relativePath, out string normalized))
            throw new IOException($"Disallowed save path: {relativePath}");
        string fullPath = Path.Combine(target.Directory, normalized.Replace('/', Path.DirectorySeparatorChar));
        SaveManager.CheckLinks(fullPath);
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
        if (!TryNormalizeAllowedPath(file.RelativePath, out string normalized))
            throw new IOException($"Disallowed save path: {file.RelativePath}");
        if (!string.IsNullOrWhiteSpace(file.ExpectedHash))
        {
            string actual = Convert.ToHexString(SHA256.HashData(file.Content)).ToLowerInvariant();
            if (!string.Equals(actual, file.ExpectedHash, StringComparison.OrdinalIgnoreCase))
                throw new IOException($"WebDAV payload hash mismatch for {normalized}.");
        }

        string stagingDir = Path.Combine(Path.GetTempPath(), $"alicehub-webdav-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stagingDir);
        try
        {
            string stagedPath = Path.Combine(stagingDir, normalized.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(stagedPath)!);
            await File.WriteAllBytesAsync(stagedPath, file.Content, ct);
            SaveChangePlan plan = await service.PlanImportAsync(target.Id, new SaveImportSource.Directory(stagingDir), ct);
            service.ApplyLocked(plan, SaveConflictPolicy.Overwrite, ct);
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
}
