using System.Collections.Concurrent;
using System.Globalization;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

public sealed partial class SaveManagementService : ISaveManagementService
{
    public const int MaxRetainedBackups = 5;
    private static readonly StringComparer Paths = StringComparer.OrdinalIgnoreCase;
    private const string EditorBackupMarker = ".alicehub-offline-edit-absent-v1";
    private readonly string dataRoot;
    private readonly IRunningGameTracker tracker;
    private readonly ISaveCodec codec;
    private readonly int maxRetainedBackups;
    private readonly ConcurrentDictionary<string, GameEntry> instances = new(Paths);

    public SaveManagementService(string dataRoot, IRunningGameTracker? tracker = null, ISaveCodec? codec = null,
        int maxRetainedBackups = MaxRetainedBackups)
    {
        if (maxRetainedBackups < 1)
            throw new ArgumentOutOfRangeException(nameof(maxRetainedBackups), "Backup retention limit must be at least 1.");
        this.dataRoot = Path.GetFullPath(dataRoot);
        this.tracker = tracker ?? RunningGameTracker.Shared;
        this.codec = codec ?? new System4SaveCodec();
        this.maxRetainedBackups = maxRetainedBackups;
    }

    public IReadOnlyList<SaveTarget> ListTargets(GameEntry instance)
    {
        string saveKey = GameInstanceIdentity.ResolveSaveIdentityKey(instance, dataRoot);
        instances[saveKey] = instance;
        return Targets(dataRoot, instance);
    }

    private static string Key(string value) =>
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(value.ToUpperInvariant()))).ToLowerInvariant();

    private static string ProfileRoot(string dataRoot, GameEntry game)
    {
        string saveKey = GameInstanceIdentity.ResolveSaveIdentityKey(game, dataRoot);
        string current = Path.Combine(dataRoot, "save-profiles", Key(saveKey));
        if (!Directory.Exists(current) && !game.IsLinked &&
            GameInstanceIdentity.TryGetLegacyExternalSaveIdentityKey(saveKey, out string legacyKey))
        {
            string legacy = Path.Combine(dataRoot, "save-profiles", Key(legacyKey));
            if (Directory.Exists(legacy))
                return legacy;
        }
        return current;
    }

    internal static string DefaultDirectory(string dataRoot, GameEntry game)
    {
        string path = Path.GetFullPath(string.IsNullOrWhiteSpace(game.SaveDirectory)
            ? GameLibrary.ResolveSaveDirectory(game.FolderPath, game.Engine, dataRoot) : game.SaveDirectory);
        return ResolveKnownGameLink(game, path);
    }

    internal static string ResolveKnownGameLink(GameEntry game, string path)
    {
        if (game.IsLinked && SaveManager.IsWithin(path, game.FolderPath) &&
            new DirectoryInfo(game.FolderPath).ResolveLinkTarget(returnFinalTarget: true) is { } target)
            return Path.GetFullPath(Path.Combine(target.FullName, Path.GetRelativePath(game.FolderPath, path)));
        return Path.GetFullPath(path);
    }

    private static bool InGameRoot(string directory, GameEntry game) =>
        SaveManager.InGameRoot(directory, game);

    private static List<SaveTarget> Targets(string dataRoot, GameEntry game)
    {
        string root = ProfileRoot(dataRoot, game);
        SaveManager.CheckLinks(root);
        string selection = Path.Combine(root, "selected");
        SaveManager.CheckLinks(selection);
        string selected = File.Exists(selection) ? File.ReadAllText(selection) : "default";
        string defaultDir = DefaultDirectory(dataRoot, game);
        string saveKey = GameInstanceIdentity.ResolveSaveIdentityKey(game, dataRoot);
        var entries = new List<SaveTarget> { new(new(saveKey, "default"), "Default", defaultDir, false) };
        if (game.Engine == GameEngine.System4)
        {
            string effective = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
            foreach (string configured in GameLibrary.DiscoverConfiguredSaveFolders(game.FolderPath))
            {
                string directory = ResolveKnownGameLink(game, configured);
                if (!SaveManager.SamePath(directory, defaultDir))
                {
                    string relative = Path.GetRelativePath(effective, configured).Replace('\\', '/');
                    entries.Add(new(new(saveKey, "configured:" + Key(relative)), relative, directory, false));
                }
            }
        }
        string profiles = Path.Combine(root, "profiles");
        SaveManager.CheckLinks(profiles);
        if (Directory.Exists(profiles))
        {
            foreach (var info in new DirectoryInfo(profiles).EnumerateDirectories()
                         .Where(dir => (dir.Attributes & FileAttributes.ReparsePoint) == 0)
                         .OrderBy(dir => dir.Name, Paths))
                entries.Add(new(new(saveKey, "user:" + info.Name), info.Name, info.FullName, false));
        }
        int active = entries.FindIndex(entry => Paths.Equals(entry.Id.Profile, selected));
        if (active < 0)
            active = 0;
        entries[active] = entries[active] with { IsSelected = true };
        return entries;
    }

    public static string ResolveSelectedDirectory(string dataRoot, GameEntry game) =>
        Targets(dataRoot, game).Single(target => target.IsSelected).Directory;

    public SaveTarget CreateTarget(GameEntry instance, string name)
    {
        name = SaveManager.ValidateRelative(name.Trim());
        if (name.Contains('/') || name.StartsWith('.'))
            throw new IOException("The target name must be a single visible folder name.");
        string root = ProfileRoot(dataRoot, instance);
        string instanceId = GameInstanceIdentity.ResolveInstanceId(instance, dataRoot);
        string saveKey = GameInstanceIdentity.ResolveSaveIdentityKey(instance, dataRoot);
        using var guard = tracker.AcquireMutationLock(instanceId, instance.FolderPath,
            ResolveSelectedDirectory(dataRoot, instance), "creating a save target");
        var targets = ListTargets(instance);
        if (targets.Any(target => Paths.Equals(target.Name, name)))
            throw new IOException($"A save target named '{name}' already exists.");
        string path = SaveManager.CheckedPath(root, "profiles/" + name);
        if (File.Exists(path) || Directory.Exists(path))
            throw new IOException($"A save target named '{name}' already exists.");
        Directory.CreateDirectory(path);
        return new(new(saveKey, "user:" + name), name, path, false);
    }

    public void SelectTarget(GameEntry instance, SaveTargetId target)
    {
        var selected = ListTargets(instance).SingleOrDefault(item => SameId(item.Id, target))
            ?? throw new ArgumentException("Unknown save target.", nameof(target));
        using var guard = tracker.AcquireMutationLock(instance.InstanceId, instance.FolderPath,
            selected.Directory, "switching save targets");
        string root = ProfileRoot(dataRoot, instance);
        using var tx = new SaveManager.Transaction(root);
        File.WriteAllText(tx.Stage("selected"), selected.Id.Profile);
        tx.Commit(root, ["selected"], [], true);
    }

    private static bool SameId(SaveTargetId a, SaveTargetId b) =>
        Paths.Equals(a.Instance, b.Instance) && Paths.Equals(a.Profile, b.Profile);

    private (GameEntry Game, SaveTarget Target) Resolve(SaveTargetId id)
    {
        if (id.Instance is null || !instances.TryGetValue(id.Instance, out var game))
            throw new ArgumentException("List targets for the game instance before using a save target ID.", nameof(id));
        var target = Targets(dataRoot, game).SingleOrDefault(item => SameId(item.Id, id));
        return (game, target ?? throw new ArgumentException("Unknown save target.", nameof(id)));
    }

    private IEnumerable<string> OwnedFiles(GameEntry game, SaveTarget target)
    {
        bool loose = InGameRoot(target.Directory, game);
        var shapes = new SaveImportPaths(game);
        string[] others = Targets(dataRoot, game).Where(item => !SameId(item.Id, target.Id) &&
            SaveManager.IsWithin(item.Directory, target.Directory) && !SaveManager.SamePath(item.Directory, target.Directory))
            .Select(item => item.Directory).ToArray();
        foreach (string rel in SaveManager.Files(target.Directory, !loose))
        {
            if (rel.Split('/').Any(part => part.StartsWith('.')) || (loose && !shapes.IsLooseSave(rel)))
                continue;
            string full = SaveManager.CheckedPath(target.Directory, rel);
            if (!others.Any(other => SaveManager.IsWithin(full, other)))
                yield return rel;
        }
    }

    internal string OwnedPath(GameEntry game, SaveTarget target, string relative)
    {
        string rel = SaveManager.ValidateRelative(relative);
        string full = SaveManager.CheckedPath(target.Directory, rel);
        if (rel.Split('/').Any(part => part.StartsWith('.')) ||
            (InGameRoot(target.Directory, game) && (rel.Contains('/') || !new SaveImportPaths(game).IsLooseSave(rel))) ||
            Targets(dataRoot, game).Any(item => !SameId(item.Id, target.Id) &&
                !SaveManager.SamePath(item.Directory, target.Directory) &&
                SaveManager.IsWithin(item.Directory, target.Directory) && SaveManager.IsWithin(full, item.Directory)))
            throw new IOException($"Not a writable save path for this target: {relative}");
        return full;
    }

    private static SaveFileInfo FileInfo(string root, string rel)
    {
        var info = new FileInfo(SaveManager.CheckedPath(root, rel));
        return new(rel, info.Length, info.LastWriteTimeUtc);
    }

    public IReadOnlyList<SaveFileInfo> ListFiles(SaveTargetId target)
    {
        var (game, entry) = Resolve(target);
        return OwnedFiles(game, entry).OrderBy(rel => rel, Paths).Select(rel => FileInfo(entry.Directory, rel)).ToArray();
    }

    public async Task<SaveIdentification> IdentifyAsync(SaveTargetId target, string relativePath, CancellationToken ct)
    {
        var (game, entry) = Resolve(target);
        string full = OwnedPath(game, entry, relativePath);
        return await codec.IdentifyAsync(game, full, FileInfo(entry.Directory, relativePath), ct).ConfigureAwait(false);
    }

    internal sealed record Write(string Destination, string Source, string? ArchiveEntry = null);
    internal sealed record Version(string Path, bool Exists, long Size, DateTime Modified, DateTime Created)
    {
        internal static Version Read(string path)
        {
            var info = new FileInfo(path);
            return info.Exists ? new(path, true, info.Length, info.LastWriteTimeUtc, info.CreationTimeUtc)
                : Directory.Exists(path) ? throw new IOException($"A directory occupies a save file path: {path}")
                : new(path, false, 0, default, default);
        }
    }
    internal sealed record ChangeSet(string Directory, Write[] Writes, string[] Removals, string[] Conflicts,
        Version[] Versions, string? RecoveryLocation = null);

    private SaveChangePlan Plan(GameEntry game, SaveTarget target, IEnumerable<Write> writes, IEnumerable<string> removals,
        string? caseRenameFrom = null, string? recoveryLocation = null)
    {
        Write[] input = writes.OrderBy(item => item.Destination, Paths).ToArray();
        if (input.Select(item => item.Destination).Distinct(Paths).Count() != input.Length)
            throw new IOException("Multiple files normalize to the same save path.");
        string[] delete = removals.Distinct(Paths).OrderBy(item => item, Paths).ToArray();
        var versions = new Dictionary<string, Version>(Paths);
        Version Snapshot(string path) => versions.TryGetValue(path, out var version) ? version :
            versions[path] = Version.Read(path);
        var conflicts = new List<string>();
        foreach (var write in input)
        {
            SaveManager.CheckLinks(write.Source);
            if (!Snapshot(write.Source).Exists)
                throw new FileNotFoundException("The selected save source no longer exists.", write.Source);
            string destination = OwnedPath(game, target, write.Destination);
            if (Snapshot(destination).Exists && !Paths.Equals(caseRenameFrom, write.Destination))
                conflicts.Add(write.Destination);
        }
        foreach (string rel in delete)
        {
            if (!Snapshot(OwnedPath(game, target, rel)).Exists)
                throw new IOException($"The save no longer exists: {rel}");
        }
        return new(this, target.Id, new(target.Directory, input, delete, conflicts.ToArray(),
            versions.Values.ToArray(), recoveryLocation));
    }

    private IEnumerable<Write> ArchiveWrites(string zipPath, SaveImportPaths shapes, bool exact)
    {
        zipPath = Path.GetFullPath(zipPath);
        SaveManager.CheckLinks(zipPath);
        using var zip = SaveManager.OpenRead(zipPath);
        var files = SaveManager.ZipEntries(zip);
        var selection = exact ? files.Keys.Select(rel => (Source: rel, Relative: rel)) :
            shapes.Select(files.Where(item => !Paths.Equals(item.Key, SaveManager.LayoutMarker) || item.Value.Length == 0)
                .Select(item => item.Key), archive: true);
        return selection.Select(item => new Write(item.Relative, zipPath, item.Source)).ToArray();
    }

    public Task<SaveChangePlan> PlanImportAsync(SaveTargetId target, SaveImportSource source, CancellationToken ct) =>
        Task.Run(() =>
        {
            ct.ThrowIfCancellationRequested();
            var (game, entry) = Resolve(target);
            var shapes = new SaveImportPaths(game);
            IEnumerable<Write> DirectoryWrites(string directory)
            {
                string root = Path.GetFullPath(directory);
                if (!System.IO.Directory.Exists(root))
                    throw new DirectoryNotFoundException(root);
                return shapes.Select(SaveManager.Files(root, true), archive: false)
                    .Select(item => new Write(item.Relative, SaveManager.CheckedPath(root, item.Source)));
            }
            Write[] files = (source switch
            {
                SaveImportSource.Directory dir => DirectoryWrites(dir.Path),
                SaveImportSource.Files selected => selected.Paths.Select(path =>
                    new Write(shapes.Normalize(Path.GetFileName(path)), Path.GetFullPath(path))),
                SaveImportSource.Zip zip => ArchiveWrites(zip.Path, shapes, false),
                _ => throw new ArgumentOutOfRangeException(nameof(source)),
            }).ToArray();
            if (files.Length == 0)
                throw new IOException("No save files found in the import source.");
            return Plan(game, entry, files, []);
        }, ct);

    internal SaveChangePlan PlanSyncImport(SaveTargetId target, string relativePath, string stagedFile)
    {
        var (game, entry) = Resolve(target);
        return Plan(game, entry, [new(SaveManager.ValidateRelative(relativePath), stagedFile)], []);
    }

    internal SaveChangePlan PlanEditorReplacement(SaveTargetId target, IReadOnlyList<Write> writes, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        if (writes.Count == 0)
            throw new IOException("There are no save changes to plan.");
        var (game, entry) = Resolve(target);
        return Plan(game, entry, writes, []);
    }
    public SaveChangePlan PlanFileChange(SaveTargetId target, SaveFileChange change)
    {
        var (game, entry) = Resolve(target);
        if (change.Action == SaveFileAction.Clear)
            return Plan(game, entry, [], OwnedFiles(game, entry));
        string source = SaveManager.ValidateRelative(change.RelativePath ?? throw new ArgumentException("Select a save file."));
        string full = OwnedPath(game, entry, source);
        if (change.Action == SaveFileAction.Delete)
            return Plan(game, entry, [], [source]);
        string destination = SaveManager.ValidateRelative(change.DestinationRelativePath ??
            throw new ArgumentException("Enter a destination name."));
        if (Paths.Equals(source, destination))
        {
            if (change.Action != SaveFileAction.Rename || source == destination ||
                !string.Equals(Path.GetDirectoryName(source), Path.GetDirectoryName(destination), StringComparison.Ordinal))
                throw new IOException("The source and destination are the same save.");
            return Plan(game, entry, [new(destination, full)], [source], source);
        }
        return change.Action switch
        {
            SaveFileAction.Copy => Plan(game, entry, [new(destination, full)], []),
            SaveFileAction.Rename => Plan(game, entry, [new(destination, full)], [source]),
            _ => throw new ArgumentOutOfRangeException(nameof(change)),
        };
    }

    public Task<SaveChangeResult> ApplyAsync(SaveChangePlan plan, SaveConflictPolicy policy, CancellationToken ct) =>
        Task.Run(() =>
        {
            ArgumentNullException.ThrowIfNull(plan);
            if (plan.Owner != this)
                throw new ArgumentException("The plan was made by another save service.", nameof(plan));
            if (!Enum.IsDefined(policy))
                throw new ArgumentOutOfRangeException(nameof(policy));
            var (game, target) = Resolve(plan.Target);
            using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, target.Directory, "changing saves");
            return Apply(game, target, plan.Changes, policy, ct);
        }, ct);

    internal SaveChangeResult ApplyLocked(SaveChangePlan plan, SaveConflictPolicy policy, CancellationToken ct)
    {
        ArgumentNullException.ThrowIfNull(plan);
        if (plan.Owner != this)
            throw new ArgumentException("The plan was made by another save service.", nameof(plan));
        if (!Enum.IsDefined(policy))
            throw new ArgumentOutOfRangeException(nameof(policy));
        var (game, target) = Resolve(plan.Target);
        if (tracker.IsInstanceRunning(game.InstanceId) || tracker.IsPathRunning(target.Directory))
            throw new GameInstanceBusyException(game.InstanceId, isRunning: true, operation: "changing saves",
                "Cannot modify saves while the game is running.");
        if (!tracker.IsMutating(game.InstanceId))
            throw new InvalidOperationException("ApplyLocked requires an active mutation lock on the target instance.");
        return Apply(game, target, plan.Changes, policy, ct);
    }

    private SaveChangeResult Apply(GameEntry game, SaveTarget target, ChangeSet changes, SaveConflictPolicy policy, CancellationToken ct)
    {
        if (changes.RecoveryLocation is { } location)
        {
            ct.ThrowIfCancellationRequested();
            if (policy == SaveConflictPolicy.Overwrite || changes.Removals.Length != 0)
                throw new IOException("Recovery copies cannot overwrite or delete existing saves.");
            // The source may have been reconnected or the destination uninstalled during the preview.
            var current = ResolveRecoveryCopy(location, target.Id);
            if (!SaveManager.SamePath(current.Entry.Directory, target.Directory))
                throw new IOException("The recovery destination has changed. Review the changes again.");
        }

        void CheckPlan()
        {
            ct.ThrowIfCancellationRequested();
            if (!SaveManager.SamePath(changes.Directory, target.Directory) ||
                changes.Versions.Any(version =>
                {
                    SaveManager.CheckLinks(version.Path);
                    return Version.Read(version.Path) != version;
                }))
                throw new IOException("The save files changed since the operation was planned. Review the changes again.");
        }
        CheckPlan();
        if (policy == SaveConflictPolicy.Reject && changes.Conflicts.Length != 0)
            throw new IOException("Existing saves would be overwritten. Confirm the conflicts first.");
        var conflicts = changes.Conflicts.ToHashSet(Paths);
        var writes = changes.Writes.Where(write => policy != SaveConflictPolicy.Skip || !conflicts.Contains(write.Destination)).ToArray();
        string[] removals = writes.Length == 0 && changes.Writes.Length != 0 ? [] : changes.Removals;
        if (writes.Length == 0 && removals.Length == 0)
            return new(0, 0, changes.Writes.Length);
        using var tx = new SaveManager.Transaction(target.Directory);
        foreach (var group in writes.GroupBy(write => write.ArchiveEntry is null ? null : write.Source, Paths))
        {
            using var zip = group.Key is null ? null : SaveManager.OpenRead(group.Key);
            var entries = zip is null ? null : SaveManager.ZipEntries(zip);
            foreach (var write in group)
            {
                ct.ThrowIfCancellationRequested();
                _ = OwnedPath(game, target, write.Destination);
                string path = tx.Stage(write.Destination);
                if (write.ArchiveEntry is { } name)
                    entries![name].ExtractToFile(path);
                else
                    File.Copy(write.Source, path);
            }
        }
        foreach (string rel in removals)
            _ = OwnedPath(game, target, rel);
        CheckPlan();
        tx.Commit(target.Directory, writes.Select(write => write.Destination), removals, policy == SaveConflictPolicy.Overwrite);
        return new(writes.Length, removals.Length, changes.Writes.Length - writes.Length);
    }

    private string BackupRoot(SaveTargetId id) => Path.Combine(dataRoot, "backups", "save-targets", Key(id.Instance), Key(id.Profile));

    internal string GetBackupPath(SaveBackup backup) => Path.Combine(BackupRoot(backup.Id.Target), backup.Id.Name);

    private IEnumerable<string> BackupFiles(GameEntry game, SaveTarget target)
    {
        string root = BackupRoot(target.Id);
        foreach (string rel in SaveManager.Files(root, false).Where(path => path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)))
            yield return SaveManager.CheckedPath(root, rel);
        if (!game.IsLinked && GameInstanceIdentity.TryGetLegacyExternalSaveIdentityKey(target.Id.Instance, out string legacyKey))
        {
            string legacyTargetRoot = BackupRoot(new SaveTargetId(legacyKey, target.Id.Profile));
            foreach (string rel in SaveManager.Files(legacyTargetRoot, false).Where(path => path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)))
                yield return SaveManager.CheckedPath(legacyTargetRoot, rel);
        }
        if (!game.IsLinked && game.OnlineInstall?.PreviousLinkedSaveIdentityKey is { } previousKey)
        {
            string previousRoot = BackupRoot(new SaveTargetId(previousKey, target.Id.Profile));
            foreach (string rel in SaveManager.Files(previousRoot, false).Where(path => path.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)))
                yield return SaveManager.CheckedPath(previousRoot, rel);
        }
        // Old launcher and pre-reinstall backups identify only primary installs by folder name.
        string instanceId = GameInstanceIdentity.ResolveInstanceId(game, dataRoot);
        if (target.Id.Profile != "default" || game.IsLinked ||
            !Paths.Equals(instanceId, "games/" + Path.GetFileName(game.FolderPath)))
            yield break;
        string legacyRoot = Path.Combine(dataRoot, "backups");
        string safeId = string.Concat(game.Id.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
        foreach (string rel in SaveManager.Files(legacyRoot, false))
        {
            if (MatchesLegacyBackup(rel, safeId + "-saves-") || MatchesLegacyBackup(rel, safeId + "-pre-reinstall-"))
                yield return SaveManager.CheckedPath(legacyRoot, rel);
        }
    }

    private static bool MatchesLegacyBackup(string file, string prefix)
    {
        if (!file.StartsWith(prefix, StringComparison.OrdinalIgnoreCase) ||
            !file.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            return false;
        string stamp = file[prefix.Length..^4];
        return stamp.Length >= 15 &&
            DateTime.TryParseExact(stamp[..15], "yyyyMMdd-HHmmss", CultureInfo.InvariantCulture, DateTimeStyles.None, out _) &&
            (stamp.Length == 15 || stamp[15] == '-' && Guid.TryParseExact(stamp[16..], "N", out _));
    }

    public IReadOnlyList<SaveBackup> ListBackups(SaveTargetId target)
    {
        var (game, entry) = Resolve(target);
        return BackupFiles(game, entry).Select(path =>
        {
            var info = new FileInfo(path);
            return new SaveBackup(new(entry.Id, info.Name), info.LastWriteTimeUtc, info.Length);
        }).OrderByDescending(backup => backup.CreatedUtc).ToArray();
    }

    public Task<SaveBackup> CreateBackupAsync(SaveTargetId target, CancellationToken ct) => Task.Run(() =>
    {
        var (game, entry) = Resolve(target);
        using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, entry.Directory, "backing up saves");
        return CreateBackupCore(game, entry, ct);
    }, ct);

    internal SaveBackup CreateBackupLocked(SaveTargetId target, CancellationToken ct, IReadOnlyList<string>? editedPaths = null)
    {
        var (game, entry) = Resolve(target);
        if (tracker.IsInstanceRunning(game.InstanceId) || tracker.IsPathRunning(entry.Directory))
            throw new GameInstanceBusyException(game.InstanceId, isRunning: true, operation: "backing up saves",
                "Cannot back up saves while the game is running.");
        if (!tracker.IsMutating(game.InstanceId))
            throw new InvalidOperationException("CreateBackupLocked requires an active mutation lock on the target instance.");
        return CreateBackupCore(game, entry, ct, editedPaths);
    }

    private SaveBackup CreateBackupCore(GameEntry game, SaveTarget entry, CancellationToken ct, IReadOnlyList<string>? editedPaths = null)
    {
        var files = editedPaths is null ? OwnedFiles(game, entry).ToArray() :
            editedPaths.Where(rel => File.Exists(OwnedPath(game, entry, rel))).ToArray();
        if (files.Length == 0 && editedPaths is null)
            throw new IOException("There are no saves to back up.");
        string root = BackupRoot(entry.Id);
        string name = $"{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.zip";
        using var tx = new SaveManager.Transaction(root);
        string staged = tx.Stage(name);
        SaveManager.WriteZip(staged, files.Select(rel =>
        {
            ct.ThrowIfCancellationRequested();
            return (OwnedPath(game, entry, rel), rel);
        }));
        if (editedPaths is not null)
        {
            using var zip = ZipFile.Open(staged, ZipArchiveMode.Update);
            using var manifest = new StreamWriter(zip.CreateEntry(EditorBackupMarker).Open());
            foreach (string relative in editedPaths.Except(files, Paths))
                manifest.WriteLine(relative);
        }
        ct.ThrowIfCancellationRequested();
        tx.Commit(root, [name], [], false);
        var info = new FileInfo(Path.Combine(root, name));
        PruneOldBackups(root, name);
        return new SaveBackup(new(entry.Id, name), info.LastWriteTimeUtc, info.Length);
    }

    private void PruneOldBackups(string root, string keepName)
    {
        try
        {
            var others = SaveManager.Files(root, false)
                .Where(rel => rel.EndsWith(".zip", StringComparison.OrdinalIgnoreCase) && !Paths.Equals(rel, keepName))
                .Select(rel =>
                {
                    string full = SaveManager.CheckedPath(root, rel);
                    var fileInfo = new FileInfo(full);
                    return (Relative: rel, FullPath: full, ModifiedUtc: fileInfo.LastWriteTimeUtc);
                })
                .OrderByDescending(item => item.ModifiedUtc)
                .ThenByDescending(item => item.Relative, Paths)
                .Skip(Math.Max(0, maxRetainedBackups - 1))
                .ToArray();

            foreach (var old in others)
            {
                try
                {
                    SaveManager.CheckLinks(old.FullPath);
                    if (!SaveManager.IsWithin(old.FullPath, root) || SaveManager.SamePath(old.FullPath, root))
                        continue;
                    FileAttributes attrs = File.GetAttributes(old.FullPath);
                    if ((attrs & (FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0)
                        continue;
                    File.Delete(old.FullPath);
                }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    public Task DeleteBackupAsync(SaveTargetId target, SaveBackupId backup, CancellationToken ct = default) => Task.Run(() =>
    {
        ct.ThrowIfCancellationRequested();
        var (game, entry) = Resolve(target);
        if (!SameId(entry.Id, backup.Target))
            throw new IOException("This backup belongs to another save target.");
        if (string.IsNullOrWhiteSpace(backup.Name))
            throw new ArgumentException("Backup name is required.", nameof(backup));
        string validated = SaveManager.ValidateRelative(backup.Name);
        if (validated.Contains('/') || validated.StartsWith('.') ||
            !validated.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            throw new IOException($"Unsafe backup filename: {backup.Name}");

        using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, entry.Directory, "deleting a save backup");
        string path = BackupFiles(game, entry).FirstOrDefault(candidate => Paths.Equals(Path.GetFileName(candidate), validated))
            ?? throw new FileNotFoundException("The backup no longer exists.", validated);
        string backupsRoot = Path.Combine(dataRoot, "backups");
        SaveManager.CheckLinks(path);
        if (!SaveManager.IsWithin(path, backupsRoot) || SaveManager.SamePath(path, backupsRoot))
            throw new IOException($"Backup path escapes the backups directory: {backup.Name}");
        FileAttributes attrs = File.GetAttributes(path);
        if ((attrs & FileAttributes.ReparsePoint) != 0)
            throw new IOException($"Save operations do not follow links: {path}");
        if ((attrs & FileAttributes.Directory) != 0)
            throw new IOException($"Backup path is a directory: {backup.Name}");
        File.Delete(path);
    }, ct);

    public Task<SaveChangePlan> PlanRestoreAsync(SaveTargetId target, SaveBackupId backup, CancellationToken ct) => Task.Run(() =>
    {
        ct.ThrowIfCancellationRequested();
        var (game, entry) = Resolve(target);
        if (!SameId(entry.Id, backup.Target))
            throw new IOException("This backup belongs to another save target.");
        string path = BackupFiles(game, entry).FirstOrDefault(path => Paths.Equals(Path.GetFileName(path), backup.Name))
            ?? throw new FileNotFoundException("The backup no longer exists.");
        var entries = ArchiveWrites(path, new SaveImportPaths(game), exact: true).ToArray();
        var files = entries.Where(item => !Paths.Equals(item.Destination, EditorBackupMarker)).ToArray();
        var marker = entries.SingleOrDefault(item => Paths.Equals(item.Destination, EditorBackupMarker));
        if (files.Length == 0 && marker is null)
            throw new IOException("The backup has no saves.");
        var removals = new List<string>();
        if (marker is not null)
        {
            using var zip = SaveManager.OpenRead(path);
            using var manifest = new StreamReader(SaveManager.ZipEntries(zip)[EditorBackupMarker].Open());
            var included = files.Select(file => file.Destination).ToHashSet(Paths);
            while (manifest.ReadLine() is { } relative)
            {
                ct.ThrowIfCancellationRequested();
                relative = SaveManager.ValidateRelative(relative);
                if (!included.Add(relative))
                    throw new IOException($"Duplicate save path in editor backup: {relative}");
                if (File.Exists(OwnedPath(game, entry, relative)))
                    removals.Add(relative);
            }
        }
        return Plan(game, entry, files, removals);
    }, ct);

    public Task<SaveChangeResult> MigrateLegacyPcAsync(SaveTargetId target, CancellationToken ct) => Task.Run(() =>
    {
        var (game, entry) = Resolve(target);
        using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, entry.Directory, "migrating PC saves");
        var shapes = new SaveImportPaths(game);
        var writes = new List<Write>();
        var removals = new List<string>();
        var used = new HashSet<string>(Paths);
        int preserved = 0;
        foreach (string rel in OwnedFiles(game, entry))
        {
            string normalized = shapes.Normalize(rel);
            if (normalized == rel)
                continue;
            string dest = OwnedPath(game, entry, normalized);
            bool caseOnly = Paths.Equals(normalized, rel);
            if ((File.Exists(dest) && !caseOnly) || !used.Add(normalized))
            {
                preserved++;
                continue;
            }
            writes.Add(new(normalized, OwnedPath(game, entry, rel)));
            removals.Add(rel);
        }
        string effective = ResolveKnownGameLink(game, GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath));
        var candidates = new[] { effective, ResolveKnownGameLink(game, game.FolderPath) }.Distinct(Paths);
        foreach (string root in candidates)
        {
            if (SaveManager.SamePath(root, entry.Directory))
                continue;
            foreach (string rel in SaveManager.Files(root, false).Where(shapes.IsLooseSave))
            {
                string normalized = shapes.Normalize(rel);
                if (File.Exists(OwnedPath(game, entry, normalized)) || !used.Add(normalized))
                {
                    preserved++;
                    continue;
                }
                writes.Add(new(normalized, SaveManager.CheckedPath(root, rel)));
            }
        }
        var plan = Plan(game, entry, writes, removals);
        // Files scheduled for case-only rename are moved to rollback before staged writes.
        var changes = plan.Changes with
        {
            Conflicts = plan.Changes.Conflicts.Where(rel => !removals.Contains(rel, Paths)).ToArray(),
        };
        var result = Apply(game, entry, changes, SaveConflictPolicy.Reject, ct);
        return result with { Skipped = preserved };
    }, ct);

    public async Task<SaveExportResult> ExportAsync(SaveTargetId target, SaveExportRequest request, CancellationToken ct)
    {
        var (game, entry) = Resolve(target);
        using var guard = tracker.AcquireMutationLock(game.InstanceId, game.FolderPath, entry.Directory, "exporting saves");
        string[] files = request.Layout == SaveExportLayout.File
            ? [request.RelativePath ?? throw new ArgumentException("Select a file to export.")]
            : OwnedFiles(game, entry).OrderBy(rel => rel, Paths).ToArray();
        string[] otherRoots = Targets(dataRoot, game).Select(item => item.Directory)
            .Append(ResolveKnownGameLink(game, game.FolderPath)).ToArray();
        return await ExportFilesAsync(game, request, files, rel => OwnedPath(game, entry, rel), otherRoots, ct)
            .ConfigureAwait(false);
    }

    private async Task<SaveExportResult> ExportFilesAsync(GameEntry? game, SaveExportRequest request, string[] files,
        Func<string, string> sourcePath, string[] otherRoots, CancellationToken ct)
    {
        string destination = Path.GetFullPath(request.Destination);
        bool single = request.Layout == SaveExportLayout.File;
        bool pc = request.Format == SaveExportFormat.Pc;
        int selectedCount = files.Length;
        if (pc)
        {
            if (game is null)
                throw new IOException("The original game and engine cannot be verified. Use raw export.");
            bool Excluded(string rel) => new[] { ".bak", ".log", ".comment", ".mod.absent" }
                .Any(suffix => rel.EndsWith(suffix, StringComparison.OrdinalIgnoreCase));
            if (single && Excluded(files[0]))
                throw new IOException("This support file is not an original PC save. Use raw export.");
            files = files.Where(rel => !Excluded(rel)).ToArray();
            if (!single && game.Engine == GameEngine.System4)
            {
                var pcFiles = new List<string>();
                foreach (string rel in files)
                    if (!await System4SaveCodec.IsJsonDebugAsync(sourcePath(rel), ct).ConfigureAwait(false))
                        pcFiles.Add(rel);
                files = pcFiles.ToArray();
            }
        }
        if (files.Length == 0)
            throw new IOException(pc ? "There are no saves eligible for PC export. Use raw export to include support and debug files." :
                "There are no saves to export.");

        string root = request.Layout == SaveExportLayout.Directory ? destination :
            Path.GetDirectoryName(destination) ?? throw new IOException("Missing export destination.");
        string? container = request.Layout == SaveExportLayout.Directory ? null : Path.GetFileName(destination);
        string ExportPath(string rel)
        {
            string full = SaveManager.CheckedPath(root, rel);
            if (otherRoots.Any(dir => SaveManager.IsWithin(full, dir)))
                throw new IOException("Choose an export location outside the game and its save targets.");
            return full;
        }
        var shapes = pc && game is not null ? new SaveImportPaths(game) : null;
        string wrapper = shapes?.PcFolder ?? "SaveData";
        string[] relatives = files.Select(rel => single ? container! :
            request.Layout == SaveExportLayout.Zip ? wrapper + "/" + (shapes?.Normalize(rel) ?? rel) :
            shapes is not null && game?.Engine != GameEngine.System35 ? wrapper + "/" + shapes.Normalize(rel) :
            shapes?.Normalize(rel) ?? rel).ToArray();
        if (relatives.Distinct(Paths).Count() != relatives.Length)
            throw new IOException("Multiple files would export with the same name.");
        string[] outputs = container is not null ? [container] : pc ? relatives :
            [.. relatives, SaveImportPaths.FolderMarker];
        foreach (string rel in outputs)
        {
            string full = ExportPath(rel);
            if (Directory.Exists(full) || (!request.Overwrite && File.Exists(full) && rel != SaveImportPaths.FolderMarker))
                throw new IOException($"The export destination already exists: {full}");
        }

        using var tx = new SaveManager.Transaction(root);
        var packed = new List<(string Source, string Relative)>();
        int converted = 0;
        for (int i = 0; i < files.Length; i++)
        {
            ct.ThrowIfCancellationRequested();
            string source = sourcePath(files[i]);
            string rel = relatives[i];
            string staged = tx.Stage(request.Layout == SaveExportLayout.Zip ? "content/" + rel : rel);
            if (pc && game?.Engine == GameEngine.System4)
            {
                if (await codec.ExportPcAsync(game, source, staged, ct).ConfigureAwait(false))
                    converted++;
            }
            else
                File.Copy(source, staged);
            packed.Add((staged, rel));
        }
        if (request.Layout == SaveExportLayout.Zip)
            SaveManager.WriteZip(tx.Stage(container!), packed, marker: !pc);
        if (container is null && !pc)
        {
            if (File.Exists(ExportPath(SaveImportPaths.FolderMarker)))
                outputs = outputs.Where(rel => rel != SaveImportPaths.FolderMarker).ToArray();
            else
                File.WriteAllBytes(tx.Stage(SaveImportPaths.FolderMarker), []);
        }
        ct.ThrowIfCancellationRequested();
        tx.Commit(root, outputs, [], request.Overwrite);
        return new(files.Length, converted, selectedCount - files.Length);
    }
}
