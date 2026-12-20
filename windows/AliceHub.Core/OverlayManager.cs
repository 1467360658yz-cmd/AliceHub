using System.Buffers;
using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed class OverlayManager
{
    private const string StateFolder = ".alicehub-overlays";
    private static readonly StringComparer Paths = StringComparer.OrdinalIgnoreCase;
    private static readonly HashSet<string> RecognizedAssetExtensions = new(StringComparer.OrdinalIgnoreCase)
    {
        ".ain", ".afa", ".ald", ".alk", ".alm", ".ex", ".bgi", ".wai", ".fnl",
        ".chs", ".tbl", ".kld", ".s3l", ".gr", ".hel", ".inc", ".cg", ".sco",
    };
    private static readonly HashSet<string> RecognizedRootFileNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "alicestart.ini", "alicestart2.ini", "system40.ini", "system39.ini",
        "system3.ini", "asratest.ini", "uif_config.json", "font.bmp",
    };
    private static readonly HashSet<string> KnownGameAssetSubdirs = new(StringComparer.OrdinalIgnoreCase)
    {
        "data", "nspic", "nspicdsr", "mai", "bgm", "cg", "movie", "music",
        "voice", "sound", "script", "font", "fonts", "pic", "graph", "se",
        "midi", "wav", "ogg", "flat", "resource", "resources", "system",
    };
    private readonly GameEntry _game;
    private readonly string _gameDir;
    private readonly string _stateDir;

    private sealed record TrackedFile(string Path, string? Original);
    private sealed record InstalledOverlay(OverlayVersion Version, TrackedFile[] Files);

    public OverlayManager(GameEntry game)
    {
        _game = game;
        _gameDir = Path.GetFullPath(GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath));
        _stateDir = Path.Combine(_gameDir, StateFolder);
    }

    public OverlayVersion? InstalledMod => ReadState(false)?.Version;
    public OverlayVersion? InstalledPatch => ReadState(true)?.Version;

    public bool HasUnmanagedPatch => ReadState(true) is null && Directory.EnumerateFiles(_gameDir).Any(path =>
        IsUncensoredOverlayFile(Path.GetFileName(path)));

    internal string? GetModLaunchTarget()
    {
        var mod = ReadState(false);
        if (mod is null)
            return null;
        string? id = OverlayCatalog.IdentifyGame(_game);
        string[] candidates = id switch
        {
            "rance10" => ["AsraTest.ini"],
            "sengokurance" => ["AsraTest.ini", "DaiSengoku.ain"],
            _ => [],
        };
        foreach (string candidate in candidates)
        {
            if (mod.Files.FirstOrDefault(tracked => Paths.Equals(tracked.Path, candidate)) is { } file)
            {
                string entry = CheckedPath(_gameDir, file.Path);
                if (File.Exists(entry))
                    return entry;
            }
        }
        return null;
    }

    public Task InstallLocalAsync(string archive, CancellationToken ct) =>
        RunAsync(false, new(Path.GetFileName(archive), ReleaseId: -1), false,
            (work, files) => StageArchiveAsync(archive, work, files, ct), ct);

    public async Task InstallLocalFolderAsync(string folder, CancellationToken ct)
    {
        string root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(folder));
        string name = Path.GetFileName(root);
        if (name.Length == 0 || Paths.Equals(root, Path.TrimEndingDirectorySeparator(_gameDir)) ||
            IsWithin(_gameDir, root) || IsWithin(root, _gameDir))
            throw new InvalidDataException("The local MOD folder must be separate from the game folder.");
        for (DirectoryInfo? ancestor = new(root); ancestor is not null; ancestor = ancestor.Parent)
            RejectReparsePoint(ancestor.FullName);

        await RunAsync(false, new(name, ReleaseId: -1), false, async (work, files) =>
        {
            CollectPayloadFiles(root, files, ct);
            foreach (string path in files.Keys.ToArray())
            {
                ct.ThrowIfCancellationRequested();
                string source = files[path];
                CheckedPath(root, Path.GetRelativePath(root, source).Replace('\\', '/'));
                string staged = Path.Combine(work, $"folder-{Guid.NewGuid():N}");
                await using var input = File.OpenRead(source);
                await BinaryInstaller.StageAndVerifyFileAsync(input, staged, input.Length, ct: ct).ConfigureAwait(false);
                files[path] = staged;
            }
        }, ct).ConfigureAwait(false);
    }

    public Task InstallOnlineAsync(HttpClient http, OverlayPlan plan, IProgress<string>? progress, CancellationToken ct) =>
        RunAsync(false, plan.Version, plan.Incremental, async (work, files) =>
        {
            for (int i = 0; i < plan.Steps.Count; i++)
            {
                var release = plan.Steps[i];
                progress?.Report(release.Version);
                string step = Directory.CreateDirectory(Path.Combine(work, $"step-{i}")).FullName;
                string archive = Path.Combine(step, DownloadName(release.FileName));
                await DownloadAsync(http, release, archive, ct).ConfigureAwait(false);
                await StageArchiveAsync(archive, step, files, ct).ConfigureAwait(false);
                File.Delete(archive);
            }
        }, ct, plan.ExpectedInstalled);

    public Task InstallPatchAsync(HttpClient http, OverlayRelease release, CancellationToken ct) =>
        RunAsync(true, new(release.Version), false, async (work, files) =>
        {
            if (!IsSafePath(release.FileName) || release.FileName.Contains('/') ||
                !OverlayCatalog.IsPatchFile(release.FileName))
                throw new InvalidDataException("Invalid standalone patch filename.");
            if (HasUnmanagedPatch)
                throw new InvalidOperationException("A standalone patch already exists outside AliceHub's management.");
            string file = Path.Combine(work, "patch-payload");
            await DownloadAsync(http, release, file, ct).ConfigureAwait(false);
            files.Add(release.FileName, file);
        }, ct);

    public Task RestoreVanillaAsync(CancellationToken ct) => RunAsync(false, null, false, null, ct);
    public Task UninstallPatchAsync(CancellationToken ct) => RunAsync(true, null, false, null, ct);

    private Task RunAsync(bool patch, OverlayVersion? version, bool incremental,
        Func<string, Dictionary<string, string>, Task>? stage, CancellationToken ct,
        OverlayVersion? expectedInstalled = null) => Task.Run(async () =>
    {
        ct.ThrowIfCancellationRequested();
        string action = patch ? (stage is null ? "patch-uninstall" : "patch-install") :
            (stage is null ? "mod-restore" : "mod-install");
        using var mutation = OverlayInstanceBridge.AcquireMutationLock(_game, action);
        RejectReparsePoint(_stateDir);
        Directory.CreateDirectory(_stateDir);
        string lockFile = Path.Combine(_stateDir, "lock");
        RejectReparsePoint(lockFile);
        using var operation = new FileStream(lockFile, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
        var current = ReadState(patch);
        if (stage is null && current is null)
            return;
        if (incremental && (current is null || current.Version != expectedInstalled ||
            current.Version.BaseId != version?.BaseId || !Paths.Equals(current.Version.Group, version?.Group)))
            throw new InvalidOperationException("The matching MOD base is no longer installed.");
        string work = Directory.CreateDirectory(Path.Combine(_stateDir, $"work-{Guid.NewGuid():N}")).FullName;
        bool cleanup = true;
        try
        {
            var files = new Dictionary<string, string>(Paths);
            if (stage is not null)
                await stage(work, files).ConfigureAwait(false);
            if (version is not null && files.Count == 0)
                throw new InvalidDataException("No installable files were found in the overlay.");
            ct.ThrowIfCancellationRequested();
            OverlayInstanceBridge.CheckBeforeCommit(mutation, _game);
            Commit(patch, version, incremental, work, current, files, ref cleanup);
        }
        finally
        {
            if (cleanup)
                TryDeleteTree(work);
        }
    }, ct);

    private void Commit(bool patch, OverlayVersion? version, bool incremental, string work,
        InstalledOverlay? current, Dictionary<string, string> files, ref bool cleanup)
    {
        var old = (current?.Files ?? []).ToDictionary(f => f.Path, Paths);
        var other = (ReadState(!patch)?.Files ?? []).Select(f => f.Path).ToHashSet(Paths);
        var paths = new HashSet<string>(files.Keys, Paths);
        if (!incremental)
            paths.UnionWith(old.Keys);
        var next = incremental ? new Dictionary<string, TrackedFile>(old, Paths) : new(Paths);
        var undo = new List<(string Path, string? Snapshot)>();
        var newOriginals = new List<string>();
        var newDirectories = new Stack<string>();
        var changes = new List<(string Target, string? Source, string? Snapshot)>();
        var deletedTargets = new List<string>();
        try
        {
            // Validate and prepare every file before modifying the live game or the installed state.
            foreach (string path in paths)
            {
                if (other.Contains(path))
                    throw new InvalidOperationException($"Another overlay owns '{path}'.");
                string target = CheckedPath(_gameDir, path);
                if (Directory.Exists(target))
                    throw new IOException($"An installed directory conflicts with '{path}'.");
                bool targetExists = File.Exists(target);
                old.TryGetValue(path, out var previous);
                string? snapshot;
                string? source = null;
                if (files.TryGetValue(path, out string? payload))
                {
                    string? original = previous?.Original;
                    if (previous is null && targetExists)
                    {
                        string saved = CopyToUnique(target, _stateDir);
                        newOriginals.Add(saved);
                        original = Path.GetFileName(saved);
                        snapshot = saved;
                    }
                    else
                    {
                        snapshot = targetExists ? CopyToUnique(target, work) : null;
                    }
                    next[path] = new(path, original);
                    source = payload;
                }
                else
                {
                    snapshot = targetExists ? CopyToUnique(target, work) : null;
                    if (previous?.Original is not null)
                        source = CopyToUnique(CheckedPath(_stateDir, previous.Original), work);
                }
                changes.Add((target, source, snapshot));
            }

            string state = StateFile(patch);
            string? nextState = null;
            string? prevStateBackup = null;
            bool statePreCommitted = false;
            if (version is not null)
            {
                nextState = Path.Combine(work, "next.json");
                using (var output = File.Create(nextState))
                {
                    JsonSerializer.Serialize(output, new InstalledOverlay(version, next.Values.ToArray()));
                    output.Flush(flushToDisk: true);
                }
                if (File.Exists(state))
                    prevStateBackup = CopyToUnique(state, work);
                File.Move(nextState, state, overwrite: true);
                statePreCommitted = true;
            }

            try
            {
                foreach (var change in changes)
                {
                    if (change.Source is null)
                    {
                        if (File.Exists(change.Target))
                            File.Delete(change.Target);
                        deletedTargets.Add(change.Target);
                    }
                    else
                    {
                        CreateDirectories(Path.GetDirectoryName(change.Target)!, newDirectories);
                        File.Move(change.Source, change.Target, overwrite: true);
                    }
                    undo.Add((change.Target, change.Snapshot));
                }

                if (nextState is null)
                    File.Delete(state);
            }
            catch
            {
                if (statePreCommitted)
                {
                    try
                    {
                        if (prevStateBackup is not null && File.Exists(prevStateBackup))
                            File.Move(prevStateBackup, state, overwrite: true);
                        else if (File.Exists(state))
                            File.Delete(state);
                    }
                    catch { }
                }
                throw;
            }
        }
        catch (Exception failure)
        {
            var errors = new List<Exception>();
            foreach (var item in Enumerable.Reverse(undo))
            {
                try
                {
                    if (item.Snapshot is null)
                    {
                        if (File.Exists(item.Path))
                            File.Delete(item.Path);
                    }
                    else
                        File.Move(item.Snapshot, item.Path, overwrite: true);
                }
                catch (Exception e) { errors.Add(e); }
            }
            foreach (string dir in newDirectories)
            {
                try { Directory.Delete(dir); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
            if (errors.Count > 0)
            {
                cleanup = false;
                throw new AggregateException($"Overlay rollback was incomplete. Recovery files: {work}", new[] { failure }.Concat(errors));
            }
            foreach (string path in newOriginals)
                TryDelete(path);
            throw;
        }

        foreach (string target in deletedTargets)
            PruneEmptyParentDirectories(Path.GetDirectoryName(target), _gameDir);

        foreach (var file in old.Values)
            if (file.Original is not null && !next.ContainsKey(file.Path))
                TryDelete(Path.Combine(_stateDir, file.Original));
    }

    private async Task StageArchiveAsync(string archive, string work, Dictionary<string, string> files, CancellationToken ct)
    {
        if (!OverlayCatalog.IsArchive(archive))
            throw new InvalidDataException("Unsupported MOD archive format.");
        string extract = Directory.CreateDirectory(Path.Combine(work, "extracted")).FullName;
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
        if (archive.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
        {
            using FileStream fs = new(archive, FileMode.Open, FileAccess.Read, FileShare.Read, 128 * 1024, FileOptions.SequentialScan);
            using ZipArchive zip = new(fs, ZipArchiveMode.Read);
            IReadOnlyList<ZipArchiveEntry> entries = zip.Entries;
            string[] names = ZipEntryNames.Read(fs, entries.Count, ct);
            var seen = new HashSet<string>(Paths);
            for (int i = 0; i < entries.Count; i++)
            {
                ct.ThrowIfCancellationRequested();
                ZipArchiveEntry entry = entries[i];
                string rawPath = names[i].Replace('\\', '/');
                if ((entry.ExternalAttributes >> 16 & 0xf000) == 0xa000)
                    throw new InvalidDataException($"Archive links are not supported: '{rawPath}'.");
                bool isDir = rawPath.EndsWith('/');
                if (rawPath.StartsWith('/'))
                    throw new InvalidDataException($"Unsafe overlay path: '{rawPath}'.");
                string trimmed = isDir ? rawPath[..^1] : rawPath;
                string[] rawParts = trimmed.Split('/');
                if (rawParts.Any(part => part.Length == 0 || part == ".."))
                    throw new InvalidDataException($"Unsafe overlay path: '{rawPath}'.");
                string[] parts = rawParts.Where(part => part != ".").ToArray();
                if (parts.Length == 0)
                {
                    if (isDir)
                        continue;
                    throw new InvalidDataException($"Unsafe overlay path: '{rawPath}'.");
                }
                string path = string.Join('/', parts);
                string dest = CheckedPath(extract, path);
                if (isDir)
                    continue;
                if (!seen.Add(path))
                    throw new InvalidDataException($"Duplicate archive entry: '{rawPath}'.");
                await using var source = entry.Open();
                await BinaryInstaller.StageAndVerifyFileAsync(source, dest, entry.Length, ct: ct).ConfigureAwait(false);
            }
        }
        else
        {
            bool extractedWithLibarchive = false;
            try
            {
                await Task.Run(() => ArchiveFiles.Extract(archive, extract, null, ct), ct).ConfigureAwait(false);
                extractedWithLibarchive = true;
            }
            catch (ImportFailure ex) when (ex.Kind == ImportFailureKind.ArchiveReader)
            {
            }
            catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
            {
            }

            if (!extractedWithLibarchive)
            {
                // Fallback to Windows bsdtar when bundled libarchive-13.dll is unavailable.
                var start = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "tar.exe"))
                {
                    CreateNoWindow = true, UseShellExecute = false, RedirectStandardError = true,
                };
                foreach (string arg in new[] { "--no-same-owner", "--no-same-permissions", "-xf", Path.GetFullPath(archive), "-C", extract })
                    start.ArgumentList.Add(arg);
                using var process = Process.Start(start) ?? throw new IOException("Could not start the Windows archive extractor.");
                Task<string> error = process.StandardError.ReadToEndAsync();
                try { await process.WaitForExitAsync(ct).ConfigureAwait(false); }
                catch (OperationCanceledException)
                {
                    try { process.Kill(entireProcessTree: true); }
                    catch (InvalidOperationException) { }
                    await process.WaitForExitAsync().ConfigureAwait(false);
                    throw;
                }
                if (process.ExitCode != 0)
                    throw new InvalidDataException(await error.ConfigureAwait(false));
            }
        }

        CollectPayloadFiles(extract, files, ct);
    }

    private void CollectPayloadFiles(string sourceRoot, Dictionary<string, string> files, CancellationToken ct)
    {
        var payloadFiles = EnumerateSafeFiles(sourceRoot, ct).ToArray();
        bool evenicle2 = OverlayCatalog.IdentifyGame(_game) == "evenicle2";
        string root = SelectPayloadRoot(sourceRoot, payloadFiles, evenicle2, _gameDir, _game.Engine);
        bool daiSengoku = payloadFiles.Where(f => Paths.Equals(Path.GetDirectoryName(f), root)).Any(f =>
            new[] { "DaiSengoku.ain", "DaiSengokuGA.ald", "DaiSengokuGM.ald", "愴崙儔儞僗GM.ald",
                "戦国ランスGM.ald", "战国兰斯GM.ald", "SengokuRanceGM.ald", "Rance7GM.ald", "AliceCNGM.ald" }
                .Contains(Path.GetFileName(f), Paths));
        var protectedFolders = GameLibrary.DiscoverConfiguredSaveFolders(_gameDir).ToList();
        if (_game.SaveDirectory is not null && IsWithin(_gameDir, _game.SaveDirectory))
            protectedFolders.Add(_game.SaveDirectory);
        var seenPaths = new HashSet<string>(Paths);
        foreach (string file in payloadFiles)
        {
            ct.ThrowIfCancellationRequested();
            if (!IsWithin(root, file))
                continue;
            string rel = Path.GetRelativePath(root, file).Replace('\\', '/');
            string name = Path.GetFileName(rel);
            if (IsSkippedPayloadPath(rel, name, _game.Engine))
                continue;
            if (evenicle2)
            {
                if (Path.GetExtension(name).ToLowerInvariant() == ".torrent" ||
                    Paths.Equals(name, "staff.png") || (name.StartsWith("请读我") && name.EndsWith(".png", StringComparison.OrdinalIgnoreCase)))
                    continue;
                if (rel.StartsWith("mai/sc/", StringComparison.OrdinalIgnoreCase) && rel.Count(c => c == '/') == 2)
                    rel = name;
            }
            if (daiSengoku && rel.StartsWith("NSPic/", StringComparison.OrdinalIgnoreCase))
                rel = "NSPicDSR/" + rel[6..];
            string dest = CheckedPath(_gameDir, rel);
            if (IsUncensoredOverlayFile(name) || (OverlayCatalog.IsPatchFile(name) && File.Exists(dest) && HasUnmanagedPatch))
                continue;
            if (protectedFolders.Any(dir => IsWithin(dir, dest) || Paths.Equals(dir, dest)))
                continue;
            if (!seenPaths.Add(rel))
                throw new InvalidDataException($"Duplicate overlay entry: '{rel}'.");
            files[rel] = file;
        }
    }

    private static bool IsUncensoredOverlayFile(string name) =>
        Paths.Equals(name, "AliceHubUncensoredCG.afa") ||
        Paths.Equals(name, "AliceHubUncensoredCG.ald");

    private static bool IsSkippedPayloadPath(string rel, string name, GameEngine engine) =>
        rel.Split('/').Any(p => p.StartsWith('.') || p.StartsWith("savedata", StringComparison.OrdinalIgnoreCase) ||
            Paths.Equals(p, "save") || Paths.Equals(p, "saves") || Paths.Equals(p, "__MACOSX") ||
            Paths.Equals(p, "android-port") || Paths.Equals(p, "DirectX")) ||
        GameLibrary.IsLooseSaveFileName(name, engine) ||
        name.EndsWith(".vanilla.bak", StringComparison.OrdinalIgnoreCase) ||
        name.EndsWith(".vanilla.bak.tmp", StringComparison.OrdinalIgnoreCase) ||
        Path.GetExtension(name).ToLowerInvariant() is ".exe" or ".dll" or ".lnk" or ".bat" or ".cmd" or ".ps1" or ".mds";

    private static bool IsRecognizedPayloadAsset(string fileName, GameEngine engine)
    {
        if (IsUncensoredOverlayFile(fileName))
            return false;
        if (RecognizedRootFileNames.Contains(fileName))
            return true;
        string ext = Path.GetExtension(fileName);
        if (RecognizedAssetExtensions.Contains(ext))
            return true;
        if (ext.Equals(".dat", StringComparison.OrdinalIgnoreCase) &&
            !GameLibrary.IsLooseSaveFileName(fileName, engine) &&
            (engine == GameEngine.System3 || GameLibrary.IsSystem3DiskName(fileName)))
            return true;
        return false;
    }

    private static bool IsPreservedGameSubdir(string name, HashSet<string> existingGameSubdirs) =>
        KnownGameAssetSubdirs.Contains(name) || existingGameSubdirs.Contains(name);

    private static string SelectPayloadRoot(string root, string[] files, bool evenicle2, string gameDir, GameEngine engine)
    {
        string fullRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(root));
        var existingGameSubdirs = Directory.Exists(gameDir)
            ? Directory.EnumerateDirectories(gameDir)
                .Select(Path.GetFileName)
                .Where(name => !string.IsNullOrEmpty(name))
                .ToHashSet(Paths)!
            : new HashSet<string>(Paths);

        static int PathDepth(string relDir) => relDir.Length == 0 ? 0 : relDir.Count(c => c == '/') + 1;

        var candidates = new List<string>();
        foreach (string file in files)
        {
            string rel = Path.GetRelativePath(fullRoot, file).Replace('\\', '/');
            string name = Path.GetFileName(rel);
            if (IsSkippedPayloadPath(rel, name, engine) || !IsRecognizedPayloadAsset(name, engine))
                continue;

            string dir;
            string evenicleSuffix = "mai/sc/" + name;
            if (evenicle2 && (rel.Equals(evenicleSuffix, StringComparison.OrdinalIgnoreCase) ||
                rel.EndsWith("/" + evenicleSuffix, StringComparison.OrdinalIgnoreCase)))
            {
                dir = rel.Length == evenicleSuffix.Length ? "" : rel[..^(evenicleSuffix.Length + 1)];
            }
            else
            {
                dir = (Path.GetDirectoryName(rel) ?? "").Replace('\\', '/');
            }

            if (dir.Length > 0)
            {
                string[] segments = dir.Split('/');
                int keep = 0;
                while (keep < segments.Length && !IsPreservedGameSubdir(segments[keep], existingGameSubdirs))
                    keep++;
                dir = keep == 0 ? "" : string.Join('/', segments, 0, keep);
            }

            candidates.Add(dir);
        }

        string[] ordered = candidates.Distinct(Paths).OrderBy(PathDepth).ToArray();
        if (ordered.Length > 0)
        {
            int depth = PathDepth(ordered[0]);
            if (depth > 0 && ordered.Length > 1 && PathDepth(ordered[1]) == depth)
                return fullRoot;
            return ordered[0].Length == 0 ? fullRoot : Path.TrimEndingDirectorySeparator(Path.GetFullPath(Path.Combine(fullRoot, ordered[0])));
        }

        bool hasTopFile = Directory.EnumerateFiles(fullRoot)
            .Any(f => !Path.GetFileName(f).StartsWith('.'));
        if (!hasTopFile)
        {
            string[] topDirs = Directory.EnumerateDirectories(fullRoot)
                .Where(d =>
                {
                    string dirName = Path.GetFileName(d);
                    return !string.IsNullOrEmpty(dirName) && !dirName.StartsWith('.') && !Paths.Equals(dirName, "__MACOSX");
                })
                .ToArray();
            if (topDirs.Length == 1 && !IsPreservedGameSubdir(Path.GetFileName(topDirs[0]), existingGameSubdirs))
                return Path.TrimEndingDirectorySeparator(Path.GetFullPath(topDirs[0]));
        }

        return fullRoot;
    }

    private static IEnumerable<string> EnumerateSafeFiles(string directory, CancellationToken ct)
    {
        foreach (string path in Directory.EnumerateFileSystemEntries(directory))
        {
            ct.ThrowIfCancellationRequested();
            FileAttributes attributes = File.GetAttributes(path);
            if ((attributes & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException($"Overlay links are not supported: '{path}'.");
            if ((attributes & FileAttributes.Directory) == 0)
                yield return path;
            else
                foreach (string file in EnumerateSafeFiles(path, ct))
                    yield return file;
        }
    }

    private InstalledOverlay? ReadState(bool patch)
    {
        RejectReparsePoint(_stateDir);
        string file = StateFile(patch);
        RejectReparsePoint(file);
        if (!File.Exists(file))
            return null;
        using var input = File.OpenRead(file);
        var state = JsonSerializer.Deserialize<InstalledOverlay>(input);
        if (state?.Version is null || state.Files is null || state.Files.Any(f =>
            f is null || !IsSafePath(f.Path) || Paths.Equals(f.Path.Split('/')[0], StateFolder) ||
            (patch && (f.Path.Contains('/') || !OverlayCatalog.IsPatchFile(f.Path))) ||
            (f.Original is not null && (!f.Original.StartsWith("copy-") || !Guid.TryParseExact(f.Original[5..], "N", out _)))))
            throw new InvalidDataException("Invalid installed overlay state.");
        return state;
    }

    private string StateFile(bool patch) => Path.Combine(_stateDir, patch ? "patch.json" : "mod.json");

    internal static bool IsSafePath(string path) => path.Split('/').All(part => part.Length > 0 &&
        !part.EndsWith('.') && !part.EndsWith(' ') && !part.Any(c => char.IsControl(c) || "<>:\"\\|?*".Contains(c)) &&
        !System.Text.RegularExpressions.Regex.IsMatch(part, @"~[0-9]+(?:\.|$)") &&
        !new[] { "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$" }.Contains(part.Split('.')[0].TrimEnd(), Paths) &&
        !(part.Split('.')[0].TrimEnd().ToUpperInvariant() is { Length: 4 } device &&
            (device.StartsWith("COM") || device.StartsWith("LPT")) && "0123456789¹²³".Contains(device[3])));

    private static string CheckedPath(string root, string path)
    {
        if (!IsSafePath(path) || Paths.Equals(path.Split('/')[0], StateFolder))
            throw new InvalidDataException($"Unsafe overlay path: '{path}'.");
        string current = root;
        foreach (string segment in path.Split('/'))
        {
            current = Path.Combine(current, segment);
            RejectReparsePoint(current);
        }
        return current;
    }

    private static void RejectReparsePoint(string path)
    {
        try
        {
            if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException($"Overlay paths cannot follow links: '{path}'.");
        }
        catch (FileNotFoundException) { }
        catch (DirectoryNotFoundException) { }
    }

    private static bool IsWithin(string root, string file) =>
        Path.GetFullPath(file).StartsWith(Path.TrimEndingDirectorySeparator(Path.GetFullPath(root)) + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase);

    private static void CreateDirectories(string path, Stack<string> created)
    {
        if (Directory.Exists(path))
            return;
        CreateDirectories(Path.GetDirectoryName(path)!, created);
        Directory.CreateDirectory(path);
        created.Push(path);
    }

    private static void PruneEmptyParentDirectories(string? directory, string stopRoot)
    {
        if (string.IsNullOrEmpty(directory))
            return;
        string stop = Path.TrimEndingDirectorySeparator(Path.GetFullPath(stopRoot));
        string? current = Path.TrimEndingDirectorySeparator(Path.GetFullPath(directory));
        while (!string.IsNullOrEmpty(current) && !Paths.Equals(current, stop) && IsWithin(stop, current))
        {
            if (!Directory.Exists(current))
            {
                current = Path.GetDirectoryName(current);
                continue;
            }
            try
            {
                if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
                    break;
                if (Directory.EnumerateFileSystemEntries(current).Any())
                    break;
                Directory.Delete(current, recursive: false);
            }
            catch (IOException) { break; }
            catch (UnauthorizedAccessException) { break; }
            current = Path.GetDirectoryName(current);
        }
    }

    private static string CopyToUnique(string source, string folder)
    {
        string dest = Path.Combine(folder, $"copy-{Guid.NewGuid():N}");
        if (FileSystemLinks.TryCreateHardLink(dest, source))
            return dest;

        byte[] buffer = ArrayPool<byte>.Shared.Rent(64 * 1024);
        try
        {
            using var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read, 64 * 1024, FileOptions.SequentialScan);
            using var output = new FileStream(dest, FileMode.Create, FileAccess.Write, FileShare.None, 64 * 1024);
            int read;
            while ((read = input.Read(buffer, 0, 64 * 1024)) > 0)
                output.Write(buffer, 0, read);
            output.Flush(flushToDisk: true);
            return dest;
        }
        catch
        {
            TryDelete(dest);
            throw;
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    private static string DownloadName(string name) => "archive" +
        OverlayCatalog.ArchiveExtensions.OrderByDescending(ext => ext.Length)
            .First(ext => name.EndsWith(ext, StringComparison.OrdinalIgnoreCase));

    private static async Task DownloadAsync(HttpClient http, OverlayRelease release, string target, CancellationToken ct)
    {
        using var response = await http.GetAsync(release.Url, HttpCompletionOption.ResponseHeadersRead, ct).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        await using var stream = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false);
        await BinaryInstaller.StageAndVerifyFileAsync(stream, target, release.Size, release.Sha256, ct).ConfigureAwait(false);
    }

    private static void TryDelete(string path)
    {
        try { File.Delete(path); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    private static void TryDeleteTree(string path)
    {
        try { Directory.Delete(path, recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
