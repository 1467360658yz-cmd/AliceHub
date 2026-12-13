namespace AliceHub.Core;

public enum SaveRecoveryKind { LinkedFolder, Profile, Backup }

public sealed record SaveRecoveryItem(SaveRecoveryKind Kind, string Location, string StoredIdentity,
    string Target, string? SaveIdentityKey, string? ExternalPath, GameEngine PcEngine,
    IReadOnlyList<SaveFileInfo> Files);

public sealed partial class SaveManagementService
{
    private static readonly GameEngine[] RecoveryEngines = [GameEngine.System3, GameEngine.System35, GameEngine.System4];

    public IReadOnlyList<SaveRecoveryItem> ListUnlinkedSaves() =>
        ListUnlinkedSaves(GameLibrary.ScanGames(dataRoot, readOnly: true));

    private IReadOnlyList<SaveRecoveryItem> ListUnlinkedSaves(IEnumerable<GameEntry> installed)
    {
        var inheritedBackups = new HashSet<string>(Paths);
        var active = new HashSet<string>(Paths);
        foreach (GameEntry game in installed)
        {
            string identity = GameInstanceIdentity.ResolveSaveIdentityKey(game, dataRoot);
            active.Add(Key(identity));
            if (!game.IsLinked && GameInstanceIdentity.TryGetLegacyExternalSaveIdentityKey(identity, out string legacy))
                active.Add(Key(legacy));
            // Converted installs already expose matching previous targets through ListBackups.
            if (!game.IsLinked && game.OnlineInstall?.PreviousLinkedSaveIdentityKey is { } previousKey)
                foreach (var target in Targets(dataRoot, game))
                    inheritedBackups.Add(BackupRoot(new(previousKey, target.Id.Profile)));
        }
        foreach (var link in LinkedFolders.List(dataRoot).Where(link => !link.IsAvailable))
            foreach (var engine in RecoveryEngines)
                active.Add(Key(GameInstanceIdentity.RecordedLinkedSaveKey(Path.GetFileName(link.Path), link.Target, engine)));

        var found = new List<SaveRecoveryItem>();
        var recorded = new Dictionary<string, (string Identity, string Target, GameEngine Engine)>(Paths);
        var profileNames = new Dictionary<string, Dictionary<string, string>>(Paths);
        string linked = Path.Combine(dataRoot, "linked-saves");
        foreach (string relative in new[] { "games", "system3/games", "xsystem35/games", "xsystem4/games" })
        {
            string records = Path.Combine(linked, ".link-targets", relative);
            var targets = new Dictionary<string, string>(Paths);
            foreach (string file in SaveManager.Files(records, false).Where(name => name.EndsWith(".txt", StringComparison.OrdinalIgnoreCase)))
            {
                string alias = Path.GetFileNameWithoutExtension(file);
                string target = File.ReadAllText(SaveManager.CheckedPath(records, file));
                if (!Path.IsPathFullyQualified(target) || target.IndexOfAny(['\0', '\r', '\n']) >= 0)
                    continue;
                targets[alias] = target;
                // A profile is associated with metadata only when its full on-disk key matches.
                foreach (var engine in RecoveryEngines)
                {
                    string identity = GameInstanceIdentity.RecordedLinkedSaveKey(alias, target, engine);
                    recorded[Key(identity)] = (identity, target, engine);
                }
            }
            foreach (var folder in RecoveryDirectories(Path.Combine(linked, relative)))
            {
                string alias = new DirectoryInfo(folder).Name;
                string slot = Path.Combine(dataRoot, relative, alias);
                if (Path.Exists(slot) || GameLibrary.IsReparsePoint(slot))
                    continue;
                AddFolder(SaveRecoveryKind.LinkedFolder, folder, relative + "/" + alias, "default", null,
                    targets.GetValueOrDefault(alias), GameEngine.Unknown);
            }
        }

        foreach (string folder in RecoveryDirectories(Path.Combine(dataRoot, "save-profiles")).Where(Unclaimed))
        {
            string key = Path.GetFileName(folder);
            var known = recorded.GetValueOrDefault(key);
            var names = profileNames[key] = new(Paths);
            var engine = known.Target is not null && !GameLibrary.IsReparsePoint(known.Target) &&
                GameLibrary.DetectEngine(known.Target) == known.Engine ? known.Engine : GameEngine.Unknown;
            foreach (string profile in RecoveryDirectories(Path.Combine(folder, "profiles")))
            {
                string name = Path.GetFileName(profile);
                names[Key("user:" + name)] = name;
                AddFolder(SaveRecoveryKind.Profile, profile, key, name, known.Identity, known.Target, engine);
            }
        }

        foreach (string folder in RecoveryDirectories(Path.Combine(dataRoot, "backups", "save-targets")).Where(Unclaimed))
        {
            string key = Path.GetFileName(folder);
            var known = recorded.GetValueOrDefault(key);
            foreach (string profile in RecoveryDirectories(folder))
            {
                if (inheritedBackups.Contains(profile))
                    continue;
                string hash = Path.GetFileName(profile);
                string target = Paths.Equals(hash, Key("default")) ? "default" :
                    profileNames.GetValueOrDefault(key)?.GetValueOrDefault(hash) ?? hash;
                foreach (string rel in SaveManager.Files(profile, false).Where(rel => rel.EndsWith(".zip", StringComparison.OrdinalIgnoreCase)))
                {
                    string archive = SaveManager.CheckedPath(profile, rel);
                    found.Add(new(SaveRecoveryKind.Backup, Location(archive), key, target,
                        known.Identity, known.Target, GameEngine.Unknown, [FileInfo(profile, rel)]));
                }
            }
        }
        return found.OrderBy(item => item.StoredIdentity, Paths).ThenBy(item => item.Location, Paths).ToArray();

        bool Unclaimed(string folder)
        {
            string key = Path.GetFileName(folder);
            return key.Length == 64 && key.All(char.IsAsciiHexDigit) && !active.Contains(key);
        }
        string Location(string path) => Path.GetRelativePath(dataRoot, path).Replace('\\', '/');
        void AddFolder(SaveRecoveryKind kind, string folder, string key, string target, string? identity, string? external, GameEngine engine)
        {
            var files = RecoveryFiles(folder).Select(rel => FileInfo(folder, rel)).ToArray();
            if (files.Length != 0)
                found.Add(new(kind, Location(folder), key, target, identity, external, engine, files));
        }
    }

    private static IEnumerable<string> RecoveryDirectories(string root)
    {
        SaveManager.CheckLinks(root);
        if (!Directory.Exists(root))
            return [];
        return new DirectoryInfo(root).EnumerateDirectories()
            .Where(info => (info.Attributes & FileAttributes.ReparsePoint) == 0 && !info.Name.StartsWith('.'))
            .Select(info => info.FullName);
    }

    private static IEnumerable<string> RecoveryFiles(string root) =>
        SaveManager.Files(root, true).Where(rel => !rel.Split('/').Any(part => part.StartsWith('.'))).OrderBy(rel => rel, Paths);

    private SaveRecoveryItem ResolveRecovery(string location, IEnumerable<GameEntry> installed) =>
        ListUnlinkedSaves(installed).SingleOrDefault(item => Paths.Equals(item.Location, location))
        ?? throw new IOException("This recovery source is no longer unlinked or available. Refresh the list.");

    public Task<SaveExportResult> ExportRecoveryAsync(string location, SaveExportRequest request, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        if (request.Overwrite || SaveManager.IsWithin(request.Destination, dataRoot))
            throw new IOException("Choose a new export destination outside the AliceHub data folder.");
        if (request.Layout is not (SaveExportLayout.File or SaveExportLayout.Zip))
            throw new ArgumentException("Recovery exports one file or a ZIP.", nameof(request));

        var installed = GameLibrary.ScanGames(dataRoot, readOnly: true);
        var item = ResolveRecovery(location, installed);
        string source = SaveManager.CheckedPath(dataRoot, item.Location);
        var excluded = installed.Where(game => game.IsLinked)
            .Select(game => ResolveKnownGameLink(game, game.FolderPath)).ToList();
        if (item.ExternalPath is not null)
            excluded.Add(item.ExternalPath);

        if (item.Kind == SaveRecoveryKind.Backup)
        {
            if (request.Format != SaveExportFormat.Raw)
                throw new IOException("A backup can only be exported as its original ZIP.");
            // Do not unpack and re-encode a backup. Preserve the bytes of the original archive.
            return ExportFilesAsync(null, request with { Layout = SaveExportLayout.File },
                [item.Files[0].RelativePath], _ => source, excluded.ToArray(), ct);
        }

        string[] files = request.Layout == SaveExportLayout.File
            ? [item.Files.FirstOrDefault(file => Paths.Equals(file.RelativePath, request.RelativePath))?.RelativePath
                ?? throw new IOException("Select a file to export.")]
            : item.Files.Select(file => file.RelativePath).ToArray();
        GameEntry? game = item.PcEngine != GameEngine.Unknown && item.ExternalPath is { } path
            ? new GameEntry { Id = Path.GetFileName(path), Title = "", FolderPath = path, Engine = item.PcEngine }
            : null;
        return ExportFilesAsync(game, request, files, rel => SaveManager.CheckedPath(source, rel), excluded.ToArray(), ct);
    }

    private (SaveRecoveryItem Item, GameEntry Game, SaveTarget Entry) ResolveRecoveryCopy(string location, SaveTargetId target)
    {
        var installed = GameLibrary.ScanGames(dataRoot, readOnly: true);
        var item = ResolveRecovery(location, installed);
        var game = installed.SingleOrDefault(game => Paths.Equals(game.SaveIdentityKey, target.Instance))
            ?? throw new IOException("Choose a currently installed game instance as the copy destination.");
        var entry = ListTargets(game).SingleOrDefault(entry => SameId(entry.Id, target))
            ?? throw new IOException("The destination save target is no longer available.");
        return (item, game, entry);
    }

    public Task<SaveChangePlan> PlanRecoveryCopyAsync(string location, SaveTargetId target, CancellationToken ct) => Task.Run(() =>
    {
        ct.ThrowIfCancellationRequested();
        var (item, game, entry) = ResolveRecoveryCopy(location, target);
        string source = SaveManager.CheckedPath(dataRoot, item.Location);
        string sourceFolder = item.Kind == SaveRecoveryKind.Backup ? Path.GetDirectoryName(source)! : source;
        if (SaveManager.IsWithin(entry.Directory, sourceFolder) || SaveManager.IsWithin(sourceFolder, entry.Directory))
            throw new IOException("The destination overlaps the recovery source.");
        var shapes = new SaveImportPaths(game);
        var writes = item.Kind == SaveRecoveryKind.Backup
            ? ArchiveWrites(source, shapes, exact: true)
                .Where(file => !file.Destination.Split('/').Any(part => part.StartsWith('.')))
                .Select(file => file with { Destination = shapes.Normalize(file.Destination) })
            : item.Files.Select(file => new Write(shapes.Normalize(file.RelativePath), SaveManager.CheckedPath(source, file.RelativePath)));
        var files = writes.ToArray();
        if (files.Length == 0)
            throw new IOException("No save files found in this recovery source.");
        return Plan(game, entry, files, [], recoveryLocation: item.Location);
    }, ct);
}
