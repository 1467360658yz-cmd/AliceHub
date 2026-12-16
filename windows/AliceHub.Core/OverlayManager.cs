using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed class OverlayManager
{
    private const string StateFolder = ".alicehub-overlays";
    private static readonly StringComparer Paths = StringComparer.OrdinalIgnoreCase;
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
        Paths.Equals(Path.GetFileName(path), "AliceHubUncensoredCG.afa") ||
        Paths.Equals(Path.GetFileName(path), "AliceHubUncensoredCG.ald"));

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
                        File.Delete(change.Target);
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
                        File.Delete(item.Path);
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

        foreach (var file in old.Values)
            if (file.Original is not null && !next.ContainsKey(file.Path))
                TryDelete(Path.Combine(_stateDir, file.Original));
    }

    private async Task StageArchiveAsync(string archive, string work, Dictionary<string, string> files, CancellationToken ct)
    {
        if (!OverlayCatalog.IsArchive(archive))
            throw new InvalidDataException("Unsupported MOD archive format.");
        string extract = Directory.CreateDirectory(Path.Combine(work, "extracted")).FullName;
        if (archive.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
        {
            Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
            using var zip = ZipFile.Open(archive, ZipArchiveMode.Read, Encoding.GetEncoding(932));
            var seen = new HashSet<string>(Paths);
            foreach (var entry in zip.Entries)
            {
                ct.ThrowIfCancellationRequested();
                string path = entry.FullName.Replace('\\', '/');
                string dest = CheckedPath(extract, path.TrimEnd('/'));
                if ((entry.ExternalAttributes >> 16 & 0xf000) == 0xa000)
                    throw new InvalidDataException($"Archive links are not supported: '{path}'.");
                if (path.EndsWith('/'))
                    continue;
                if (!seen.Add(path))
                    throw new InvalidDataException($"Duplicate archive entry: '{path}'.");
                await using var source = entry.Open();
                await BinaryInstaller.StageAndVerifyFileAsync(source, dest, entry.Length, ct: ct).ConfigureAwait(false);
            }
        }
        else
        {
            // Windows ships bsdtar, which extracts without following symlinks or permitting '..' paths by default.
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

        CollectPayloadFiles(extract, files, ct);
    }

    private void CollectPayloadFiles(string sourceRoot, Dictionary<string, string> files, CancellationToken ct)
    {
        var payloadFiles = EnumerateSafeFiles(sourceRoot, ct).ToArray();
        bool evenicle2 = OverlayCatalog.IdentifyGame(_game) == "evenicle2";
        string root = SelectPayloadRoot(sourceRoot, payloadFiles, evenicle2);
        bool daiSengoku = payloadFiles.Where(f => Paths.Equals(Path.GetDirectoryName(f), root)).Any(f =>
            new[] { "DaiSengoku.ain", "DaiSengokuGA.ald", "DaiSengokuGM.ald", "愴崙儔儞僗GM.ald",
                "戦国ランスGM.ald", "战国兰斯GM.ald", "SengokuRanceGM.ald", "Rance7GM.ald", "AliceCNGM.ald" }
                .Contains(Path.GetFileName(f), Paths));
        var protectedFolders = GameLibrary.DiscoverConfiguredSaveFolders(_gameDir).ToList();
        if (_game.SaveDirectory is not null)
            protectedFolders.Add(_game.SaveDirectory);
        var seenPaths = new HashSet<string>(Paths);
        foreach (string file in payloadFiles)
        {
            ct.ThrowIfCancellationRequested();
            if (!IsWithin(root, file))
                continue;
            string rel = Path.GetRelativePath(root, file).Replace('\\', '/');
            string name = Path.GetFileName(rel);
            if (rel.Split('/').Any(p => p.StartsWith('.') || p.StartsWith("savedata", StringComparison.OrdinalIgnoreCase) ||
                    Paths.Equals(p, "save") || Paths.Equals(p, "saves") || Paths.Equals(p, "__MACOSX") ||
                    Paths.Equals(p, "android-port") || Paths.Equals(p, "DirectX")) ||
                GameLibrary.IsLooseSaveFileName(name, _game.Engine) ||
                name.EndsWith(".vanilla.bak", StringComparison.OrdinalIgnoreCase) ||
                name.EndsWith(".vanilla.bak.tmp", StringComparison.OrdinalIgnoreCase) ||
                Path.GetExtension(name).ToLowerInvariant() is ".exe" or ".dll" or ".lnk" or ".bat" or ".cmd" or ".ps1" or ".mds")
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
            if (OverlayCatalog.IsPatchFile(name) && File.Exists(dest) && HasUnmanagedPatch)
                continue;
            if (protectedFolders.Any(dir => IsWithin(dir, dest) || Paths.Equals(dir, dest)))
                continue;
            if (!seenPaths.Add(rel))
                throw new InvalidDataException($"Duplicate overlay entry: '{rel}'.");
            files[rel] = file;
        }
    }

    private static string SelectPayloadRoot(string root, string[] files, bool evenicle2)
    {
        var candidates = files.Select(file => Path.GetRelativePath(root, file).Replace('\\', '/'))
            .Where(path => !path.Split('/').Any(p => p.StartsWith('.') || Paths.Equals(p, "__MACOSX")))
            .Where(path => Path.GetExtension(path).ToLowerInvariant() is ".ain" or ".afa" or ".ald" or ".alk" or ".ex" or ".bgi" or ".wai" or ".fnl")
            .Select(path => evenicle2 && path.EndsWith("mai/sc/" + Path.GetFileName(path), StringComparison.OrdinalIgnoreCase) ?
                path[..^(7 + Path.GetFileName(path).Length)].TrimEnd('/') : (Path.GetDirectoryName(path) ?? "").Replace('\\', '/'))
            .Distinct(Paths).OrderBy(path => path.Count(c => c == '/')).ThenBy(path => path.Length == 0 ? 0 : 1).ToArray();
        if (candidates.Length == 0)
            return root;
        int depth = candidates[0].Length == 0 ? 0 : candidates[0].Count(c => c == '/') + 1;
        if (depth > 0 && candidates.Length > 1 && candidates[1].Count(c => c == '/') + 1 == depth)
            return root;
        return Path.Combine(root, candidates[0]);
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

    private static string CopyToUnique(string source, string folder)
    {
        string dest = Path.Combine(folder, $"copy-{Guid.NewGuid():N}");
        try
        {
            using var input = File.OpenRead(source);
            using var output = File.Create(dest);
            input.CopyTo(output);
            output.Flush(flushToDisk: true);
            return dest;
        }
        catch
        {
            TryDelete(dest);
            throw;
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
