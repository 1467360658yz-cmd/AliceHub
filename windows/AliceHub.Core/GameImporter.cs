using System.Buffers;
using System.Diagnostics;
using System.IO.Compression;
using System.Text;

namespace AliceHub.Core;

public sealed record ImportProgress(string Stage, long CompletedBytes, long TotalBytes)
{
    public bool IsLink { get; init; }
}

public static class GameImporter
{
    private const int CopyBufferSize = 64 * 1024;
    private static readonly TimeSpan ProgressThrottleInterval = TimeSpan.FromMilliseconds(80);
    private static readonly string[] ArchiveSuffixes =
        [".tar.gz", ".tar.xz", ".zip", ".rar", ".7z", ".tar", ".tgz", ".txz", ".iso", ".mdf", ".fdi", ".hdm", ".hdi"];

    public static IReadOnlyList<string> ArchiveFileTypes { get; } = Array.AsReadOnly(ArchiveSuffixes);

    public static bool IsFloppyImage(string path) =>
        Path.GetExtension(path).ToLowerInvariant() is ".fdi" or ".hdm" or ".hdi";

    static GameImporter()
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    }

    public static async Task<GameEntry> ImportFolderAsync(
        string dataRoot,
        string sourceFolder,
        bool linkWithJunction,
        IProgress<ImportProgress>? progress = null,
        CancellationToken ct = default)
    {
        if (!Directory.Exists(sourceFolder))
            throw new ImportFailure(ImportFailureKind.SourceMissing, sourceFolder,
                new DirectoryNotFoundException($"Source folder not found: {sourceFolder}"));

        string resolvedSource = Path.GetFullPath(sourceFolder);
        GameEngine engine = GameLibrary.DetectEngine(resolvedSource);
        if (engine == GameEngine.Unknown)
        {
            if (!linkWithJunction && FindFloppyImages(resolvedSource) is { Length: > 0 } images)
                return await ImportMediaAsync(dataRoot, images, progress, ct);
            throw new ImportFailure(ImportFailureKind.NoGame, resolvedSource,
                new InvalidOperationException("No supported AliceSoft game files (.ain, AliceStart.ini, .ald, adisk.dat) found in the selected folder."));
        }

        string folderName = SanitizeFolderName(Path.GetFileName(resolvedSource.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)));
        string gamesDir = PortablePaths.GetGamesDirectory(dataRoot);

        if (linkWithJunction)
        {
            ct.ThrowIfCancellationRequested();
            string target;
            try { target = LinkedFolders.ValidateTarget(dataRoot, resolvedSource); }
            catch (Exception ex) when (ex is IOException or InvalidDataException)
            {
                throw new ImportFailure(ImportFailureKind.LinkTarget, resolvedSource, ex);
            }
            string linkPath = LinkedFolders.FindRemovedLink(dataRoot, gamesDir, target) ??
                AllocateUniqueTarget(gamesDir, folderName, path => Directory.Exists(LinkedFolders.SavePath(dataRoot, path)));
            try { CreateDirectoryJunction(linkPath, target); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidOperationException
                or PlatformNotSupportedException or System.ComponentModel.Win32Exception)
            {
                throw new ImportFailure(ImportFailureKind.LinkCreation, resolvedSource, ex);
            }
            try { LinkedFolders.InitializeSaves(dataRoot, linkPath, target, engine); }
            catch
            {
                Directory.Delete(linkPath, recursive: false);
                throw;
            }
            progress?.Report(new ImportProgress("Linked", 1, 1) { IsLink = true });
            return BuildEntry(linkPath, engine, dataRoot);
        }

        string destPath = AllocateUniqueTarget(gamesDir, folderName);
        string stagingRoot = PortablePaths.GetStagingDirectory(dataRoot);
        string stageDir = Path.Combine(stagingRoot, $"import-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stageDir);

        try
        {
            var files = Directory.EnumerateFiles(resolvedSource, "*", SearchOption.AllDirectories).ToList();
            long totalBytes = files.Sum(f => new FileInfo(f).Length);
            long copiedBytes = 0;
            long lastReportedBytes = -1;
            long lastProgressTimestamp = 0;
            string lastStage = string.Empty;
            byte[] buffer = ArrayPool<byte>.Shared.Rent(CopyBufferSize);

            try
            {
                foreach (string srcFile in files)
                {
                    ct.ThrowIfCancellationRequested();
                    string rel = Path.GetRelativePath(resolvedSource, srcFile);
                    lastStage = rel;
                    string dstFile = Path.Combine(stageDir, rel);
                    string? dstDir = Path.GetDirectoryName(dstFile);
                    if (!string.IsNullOrEmpty(dstDir))
                        Directory.CreateDirectory(dstDir);

                    await CopyFileBinaryAsync(srcFile, dstFile, buffer, delta =>
                    {
                        copiedBytes += delta;
                        if (progress is null)
                            return;
                        long now = Stopwatch.GetTimestamp();
                        if (lastProgressTimestamp == 0 || copiedBytes >= totalBytes ||
                            Stopwatch.GetElapsedTime(lastProgressTimestamp, now) >= ProgressThrottleInterval)
                        {
                            lastProgressTimestamp = now;
                            lastReportedBytes = copiedBytes;
                            progress.Report(new ImportProgress(rel, copiedBytes, totalBytes));
                        }
                    }, ct);
                }

                if (progress is not null && lastReportedBytes != copiedBytes)
                    progress.Report(new ImportProgress(lastStage, copiedBytes, totalBytes));
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(buffer);
            }

            Directory.Move(stageDir, destPath);
            return BuildEntry(destPath, engine, dataRoot);
        }
        catch
        {
            GameLibrary.SafeDeleteTree(stageDir);
            throw;
        }
    }

    public static async Task<GameEntry> ImportZipAsync(
        string dataRoot,
        string zipPath,
        IProgress<ImportProgress>? progress = null,
        CancellationToken ct = default)
    {
        if (!File.Exists(zipPath))
            throw new ImportFailure(ImportFailureKind.SourceMissing, zipPath,
                new FileNotFoundException($"Archive not found: {zipPath}", zipPath));

        string baseName = SanitizeFolderName(Path.GetFileNameWithoutExtension(zipPath));
        string stagingRoot = PortablePaths.GetStagingDirectory(dataRoot);
        string stageDir = Path.Combine(stagingRoot, $"zip-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stageDir);

        try
        {
            using FileStream fs = new(zipPath, FileMode.Open, FileAccess.Read, FileShare.Read, CopyBufferSize, FileOptions.SequentialScan);
            using ZipArchive archive = new(fs, ZipArchiveMode.Read);
            IReadOnlyList<ZipArchiveEntry> entries = archive.Entries;
            string[] names = ZipEntryNames.Read(fs, entries.Count, ct);

            long totalBytes = 0;
            foreach (ZipArchiveEntry entry in entries)
                totalBytes += Math.Max(0L, entry.Length);

            long extractedBytes = 0;
            long lastReportedBytes = -1;
            long lastProgressTimestamp = 0;
            string lastStage = string.Empty;
            string fullStageRoot = Path.GetFullPath(stageDir) + Path.DirectorySeparatorChar;
            byte[] buffer = ArrayPool<byte>.Shared.Rent(CopyBufferSize);

            try
            {
                for (int i = 0; i < entries.Count; i++)
                {
                    ct.ThrowIfCancellationRequested();
                    ZipArchiveEntry entry = entries[i];
                    string normalized = names[i].Replace('\\', '/');
                    if (string.IsNullOrWhiteSpace(normalized))
                        continue;

                    string destination = Path.GetFullPath(ArchiveFiles.OutputPath(stageDir, normalized));
                    if (normalized.EndsWith('/') && destination == stageDir)
                        continue;
                    if (!destination.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException($"Unsafe archive path: {names[i]}");

                    if (normalized.EndsWith('/'))
                    {
                        Directory.CreateDirectory(destination);
                        continue;
                    }

                    string? parent = Path.GetDirectoryName(destination);
                    if (!string.IsNullOrEmpty(parent))
                        Directory.CreateDirectory(parent);

                    lastStage = normalized;
                    await using Stream src = entry.Open();
                    await using FileStream dst = new(destination, FileMode.Create, FileAccess.Write, FileShare.None, CopyBufferSize, useAsync: true);
                    int read;
                    while ((read = await src.ReadAsync(buffer.AsMemory(0, CopyBufferSize), ct)) > 0)
                    {
                        await dst.WriteAsync(buffer.AsMemory(0, read), ct);
                        extractedBytes += read;
                        if (progress is not null)
                        {
                            long now = Stopwatch.GetTimestamp();
                            if (lastProgressTimestamp == 0 || extractedBytes >= totalBytes ||
                                Stopwatch.GetElapsedTime(lastProgressTimestamp, now) >= ProgressThrottleInterval)
                            {
                                lastProgressTimestamp = now;
                                lastReportedBytes = extractedBytes;
                                progress.Report(new ImportProgress(normalized, extractedBytes, totalBytes));
                            }
                        }
                    }
                }

                if (progress is not null && lastReportedBytes != extractedBytes)
                    progress.Report(new ImportProgress(lastStage, extractedBytes, totalBytes));
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(buffer);
            }

            return CommitImport(dataRoot, stageDir, baseName, zipPath, progress, ct);
        }
        catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException)
        {
            throw new ImportFailure(ImportFailureKind.Zip, zipPath, ex);
        }
        finally
        {
            GameLibrary.SafeDeleteTree(stageDir);
        }
    }

    public static Task<GameEntry> ImportMediaAsync(
        string dataRoot, IReadOnlyList<string> sources, IProgress<ImportProgress>? progress = null,
        CancellationToken ct = default)
    {
        if (sources.Count == 0)
            throw new ArgumentException("Select an archive, disc image, or PC-98 disk bundle.", nameof(sources));
        if (sources.Count > 1 && !sources.All(IsFloppyImage))
            throw new ImportFailure(ImportFailureKind.Selection, sources.First(s => !IsFloppyImage(s)),
                new ArgumentException("Select only one archive or disc image, or select PC-98 floppy images belonging to one game."));

        string source = sources[0];
        string name = Path.GetFileName(source);
        string? suffix = ArchiveSuffixes.FirstOrDefault(s => name.EndsWith(s, StringComparison.OrdinalIgnoreCase));
        if (suffix is null)
            throw new ImportFailure(ImportFailureKind.UnsupportedMedia, source,
                new InvalidDataException($"Unsupported game archive or disk image: {name}"));
        if (suffix == ".zip") return ImportZipAsync(dataRoot, source, progress, ct);
        foreach (string path in sources)
            if (!File.Exists(path))
                throw new ImportFailure(ImportFailureKind.SourceMissing, path,
                    new FileNotFoundException($"Archive or disk image not found: {path}", path));

        return Task.Run(() =>
        {
            string stage = Path.Combine(PortablePaths.GetStagingDirectory(dataRoot), $"media-{Guid.NewGuid():N}");
            Directory.CreateDirectory(stage);
            try
            {
                string baseName = SanitizeFolderName(name[..^suffix.Length]);
                if (IsFloppyImage(source))
                    return CommitGame(dataRoot, AssembleFloppies(sources, stage, progress, ct), baseName, source, ct);
                if (suffix is ".iso" or ".mdf")
                {
                    progress?.Report(new ImportProgress(name, 0, 0));
                    try { DiscImage.Extract(source, stage, ct); }
                    catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException)
                    {
                        throw new ImportFailure(ImportFailureKind.DiscImage, source, ex);
                    }
                }
                else
                {
                    try { ArchiveFiles.Extract(source, stage, progress, ct); }
                    catch (InvalidDataException ex)
                    {
                        throw new ImportFailure(ImportFailureKind.Archive, source, ex);
                    }
                    catch (Exception ex) when (ex is DllNotFoundException or EntryPointNotFoundException or BadImageFormatException)
                    {
                        throw new ImportFailure(ImportFailureKind.ArchiveReader, source, ex);
                    }
                }
                return CommitImport(dataRoot, stage, baseName, source, progress, ct);
            }
            finally { GameLibrary.SafeDeleteTree(stage); }
        }, ct);
    }

    private static GameEntry CommitImport(string dataRoot, string stage, string baseName, string source,
        IProgress<ImportProgress>? progress, CancellationToken ct)
    {
        string gameRoot = UnwrapSingleSubdirectory(stage);
        if (GameLibrary.DetectEngine(gameRoot) == GameEngine.Unknown && FindFloppyImages(gameRoot) is { Length: > 0 } images)
            gameRoot = AssembleFloppies(images, stage, progress, ct);
        return CommitGame(dataRoot, gameRoot, baseName, source, ct);
    }

    private static GameEntry CommitGame(string dataRoot, string gameRoot, string baseName, string source, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        GameEngine engine = GameLibrary.DetectEngine(gameRoot);
        if (engine == GameEngine.Unknown)
            throw new ImportFailure(ImportFailureKind.NoGame, source,
                new InvalidOperationException("Import extracted successfully, but no supported AliceSoft game files were found."));
        string dest = AllocateUniqueTarget(PortablePaths.GetGamesDirectory(dataRoot), baseName);
        Directory.Move(gameRoot, dest);
        return BuildEntry(dest, engine, dataRoot);
    }

    private static string[] FindFloppyImages(string root) =>
        Directory.EnumerateFiles(root, "*", new EnumerationOptions
        {
            RecurseSubdirectories = true,
            AttributesToSkip = FileAttributes.ReparsePoint,
        }).Where(IsFloppyImage).Order(StringComparer.OrdinalIgnoreCase).ToArray();

    private static string AssembleFloppies(IReadOnlyList<string> sources, string stage,
        IProgress<ImportProgress>? progress, CancellationToken ct)
    {
        string workspace = Path.Combine(stage, $".disks-{Guid.NewGuid():N}");
        Directory.CreateDirectory(workspace);
        var disks = new List<(string Source, string Extracted, string[] Games)>();
        foreach (string source in sources.Distinct(StringComparer.OrdinalIgnoreCase))
        {
            ct.ThrowIfCancellationRequested();
            progress?.Report(new ImportProgress(Path.GetFileName(source), disks.Count, sources.Count));
            string disk = Path.Combine(workspace, disks.Count.ToString());
            try { Pc98Disk.Extract(source, disk, ct); }
            catch (Exception ex) when (ex is InvalidDataException or EndOfStreamException)
            {
                throw new ImportFailure(ImportFailureKind.Pc98Disk, source, ex);
            }
            var gameRoots = Directory.EnumerateDirectories(disk, "*", SearchOption.AllDirectories).Prepend(disk)
                .Where(d => Directory.EnumerateFiles(d).Any(f => GameLibrary.IsSystem3DiskName(Path.GetFileName(f)) &&
                    GameLibrary.IsValidSystem3DiskFile(f))).ToArray();
            disks.Add((source, disk, gameRoots));
        }
        var boot = disks.FirstOrDefault(d => d.Games.Length != 0);
        if (boot.Source is null)
            throw new ImportFailure(ImportFailureKind.Pc98Boot, sources[0],
                new InvalidDataException("No boot disk with valid AliceSoft System 1–3 game data was found in the PC-98 images."));
        string game = boot.Games[0];
        foreach (var disk in disks.Where(d => d.Games.Length == 0 &&
            string.Equals(Path.GetDirectoryName(d.Source), Path.GetDirectoryName(boot.Source), StringComparison.OrdinalIgnoreCase)))
        {
            foreach (string file in Directory.EnumerateFiles(disk.Extracted, "*", SearchOption.AllDirectories))
            {
                ct.ThrowIfCancellationRequested();
                if (Path.GetExtension(file).ToLowerInvariant() is not (".dat" or ".bmp" or ".ini")) continue;
                string dest = Path.Combine(game, Path.GetFileName(file));
                if (!File.Exists(dest)) File.Move(file, dest);
            }
        }
        foreach (string font in Directory.EnumerateFiles(Path.GetDirectoryName(Path.GetFullPath(boot.Source))!))
        {
            if (!Path.GetFileName(font).Equals("FONT.BMP", StringComparison.OrdinalIgnoreCase)) continue;
            string dest = Path.Combine(game, "FONT.BMP");
            if (!File.Exists(dest)) File.Copy(font, dest);
            break;
        }
        return game;
    }

    public static void CreateDirectoryJunction(string linkPath, string targetPath)
    {
        if (!OperatingSystem.IsWindows())
            throw new PlatformNotSupportedException("NTFS junctions are only supported on Windows.");

        var psi = new ProcessStartInfo
        {
            FileName = "cmd.exe",
            Arguments = "/d /v:off /c mklink /J \"%ALICEHUB_LINK%\" \"%ALICEHUB_TARGET%\"",
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardError = true,
            RedirectStandardOutput = true,
        };
        psi.Environment["ALICEHUB_LINK"] = Path.GetFullPath(linkPath);
        psi.Environment["ALICEHUB_TARGET"] = Path.GetFullPath(targetPath);
        using Process proc = Process.Start(psi) ?? throw new InvalidOperationException("Failed to launch cmd.exe for mklink /J.");
        proc.WaitForExit();
        if (proc.ExitCode != 0)
        {
            string err = proc.StandardError.ReadToEnd().Trim();
            throw new IOException($"mklink /J failed (exit {proc.ExitCode}): {err}");
        }
    }

    private static async Task CopyFileBinaryAsync(string src, string dst, byte[] buffer, Action<long> onChunk, CancellationToken ct)
    {
        await using FileStream input = new(src, FileMode.Open, FileAccess.Read, FileShare.Read, CopyBufferSize,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        await using FileStream output = new(dst, FileMode.Create, FileAccess.Write, FileShare.None, CopyBufferSize, useAsync: true);
        int read;
        while ((read = await input.ReadAsync(buffer.AsMemory(0, CopyBufferSize), ct)) > 0)
        {
            await output.WriteAsync(buffer.AsMemory(0, read), ct);
            onChunk(read);
        }
    }

    private static string UnwrapSingleSubdirectory(string dir)
    {
        string current = dir;
        for (int depth = 0; depth < 4; depth++)
        {
            var files = Directory.EnumerateFiles(current).ToList();
            var dirs = Directory.EnumerateDirectories(current).ToList();
            if (files.Count == 0 && dirs.Count == 1)
                current = dirs[0];
            else
                break;
        }
        return current;
    }

    private static string AllocateUniqueTarget(string gamesDir, string baseName, Func<string, bool>? isReserved = null)
    {
        string candidate = Path.Combine(gamesDir, baseName);
        if (IsAvailable(candidate))
            return candidate;
        for (int i = 2; i < 1000; i++)
        {
            candidate = Path.Combine(gamesDir, $"{baseName}_{i}");
            if (IsAvailable(candidate))
                return candidate;
        }
        return Path.Combine(gamesDir, $"{baseName}_{Guid.NewGuid():N}");

        bool IsAvailable(string path) => !Path.Exists(path) && !GameLibrary.IsReparsePoint(path) &&
            !(isReserved?.Invoke(path) ?? false);
    }

    private static string SanitizeFolderName(string raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return "AliceGame";
        char[] invalid = Path.GetInvalidFileNameChars();
        var sb = new StringBuilder(raw.Length);
        foreach (char c in raw.Trim())
            sb.Append(invalid.Contains(c) ? '_' : c);
        string result = sb.ToString().Trim('.', ' ');
        return string.IsNullOrWhiteSpace(result) ? "AliceGame" : result;
    }

    private static GameEntry BuildEntry(string folderPath, GameEngine engine, string dataRoot) => new()
    {
        Id = Path.GetFileName(folderPath),
        Title = GameLibrary.ReadGameTitle(folderPath) ?? Path.GetFileName(folderPath),
        FolderPath = folderPath,
        Engine = engine,
        CoverPath = GameLibrary.FindCoverImage(folderPath),
        SaveDirectory = GameLibrary.ResolveSaveDirectory(folderPath, engine, dataRoot),
        IsLinked = GameLibrary.IsReparsePoint(folderPath),
        LastModifiedUtc = Directory.GetLastWriteTimeUtc(folderPath),
    };
}
