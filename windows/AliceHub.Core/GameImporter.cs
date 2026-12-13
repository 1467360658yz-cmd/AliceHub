using System.Diagnostics;
using System.IO.Compression;
using System.Text;

namespace AliceHub.Core;

public sealed record ImportProgress(string Stage, long CompletedBytes, long TotalBytes);

public static class GameImporter
{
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
            throw new DirectoryNotFoundException($"Source folder not found: {sourceFolder}");

        string resolvedSource = Path.GetFullPath(sourceFolder);
        GameEngine engine = GameLibrary.DetectEngine(resolvedSource);
        if (engine == GameEngine.Unknown)
            throw new InvalidOperationException("No supported AliceSoft game files (.ain, AliceStart.ini, .ald, adisk.dat) found in the selected folder.");

        string folderName = SanitizeFolderName(Path.GetFileName(resolvedSource.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar)));
        string destPath = AllocateUniqueTarget(PortablePaths.GetGamesDirectory(dataRoot), folderName);

        if (linkWithJunction && OperatingSystem.IsWindows())
        {
            CreateDirectoryJunction(destPath, resolvedSource);
            progress?.Report(new ImportProgress("Linked", 1, 1));
            return BuildEntry(destPath, engine);
        }

        string stagingRoot = PortablePaths.GetStagingDirectory(dataRoot);
        string stageDir = Path.Combine(stagingRoot, $"import-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stageDir);

        try
        {
            var files = Directory.EnumerateFiles(resolvedSource, "*", SearchOption.AllDirectories).ToList();
            long totalBytes = files.Sum(f => new FileInfo(f).Length);
            long copiedBytes = 0;

            foreach (string srcFile in files)
            {
                ct.ThrowIfCancellationRequested();
                string rel = Path.GetRelativePath(resolvedSource, srcFile);
                string dstFile = Path.Combine(stageDir, rel);
                string? dstDir = Path.GetDirectoryName(dstFile);
                if (!string.IsNullOrEmpty(dstDir))
                    Directory.CreateDirectory(dstDir);

                await CopyFileBinaryAsync(srcFile, dstFile, delta =>
                {
                    copiedBytes += delta;
                    progress?.Report(new ImportProgress(rel, copiedBytes, totalBytes));
                }, ct);
            }

            Directory.Move(stageDir, destPath);
            return BuildEntry(destPath, engine);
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
            throw new FileNotFoundException($"Archive not found: {zipPath}", zipPath);

        string baseName = SanitizeFolderName(Path.GetFileNameWithoutExtension(zipPath));
        string stagingRoot = PortablePaths.GetStagingDirectory(dataRoot);
        string stageDir = Path.Combine(stagingRoot, $"zip-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stageDir);

        try
        {
            Encoding cp932 = Encoding.GetEncoding(932);
            using FileStream fs = new(zipPath, FileMode.Open, FileAccess.Read, FileShare.Read, 1024 * 256, FileOptions.SequentialScan);
            using ZipArchive archive = new(fs, ZipArchiveMode.Read, leaveOpen: false, entryNameEncoding: cp932);

            long totalBytes = 0;
            foreach (ZipArchiveEntry entry in archive.Entries)
                totalBytes += Math.Max(0L, entry.Length);

            long extractedBytes = 0;
            string fullStageRoot = Path.GetFullPath(stageDir) + Path.DirectorySeparatorChar;

            foreach (ZipArchiveEntry entry in archive.Entries)
            {
                ct.ThrowIfCancellationRequested();
                string normalized = entry.FullName.Replace('\\', '/').TrimStart('/');
                if (string.IsNullOrWhiteSpace(normalized))
                    continue;

                string destination = Path.GetFullPath(Path.Combine(stageDir, normalized));
                if (!destination.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException($"Unsafe archive path: {entry.FullName}");

                if (normalized.EndsWith('/'))
                {
                    Directory.CreateDirectory(destination);
                    continue;
                }

                string? parent = Path.GetDirectoryName(destination);
                if (!string.IsNullOrEmpty(parent))
                    Directory.CreateDirectory(parent);

                await using Stream src = entry.Open();
                await using FileStream dst = new(destination, FileMode.Create, FileAccess.Write, FileShare.None, 1024 * 256, useAsync: true);
                byte[] buffer = new byte[256 * 1024];
                int read;
                while ((read = await src.ReadAsync(buffer, ct)) > 0)
                {
                    await dst.WriteAsync(buffer.AsMemory(0, read), ct);
                    extractedBytes += read;
                    progress?.Report(new ImportProgress(normalized, extractedBytes, totalBytes));
                }
            }

            string gameRoot = UnwrapSingleSubdirectory(stageDir);
            GameEngine engine = GameLibrary.DetectEngine(gameRoot);
            if (engine == GameEngine.Unknown)
                throw new InvalidOperationException("Archive extracted, but no supported AliceSoft game files were found.");

            string destPath = AllocateUniqueTarget(PortablePaths.GetGamesDirectory(dataRoot), baseName);
            Directory.Move(gameRoot, destPath);
            if (!string.Equals(gameRoot, stageDir, StringComparison.OrdinalIgnoreCase))
                GameLibrary.SafeDeleteTree(stageDir);

            return BuildEntry(destPath, engine);
        }
        catch
        {
            GameLibrary.SafeDeleteTree(stageDir);
            throw;
        }
    }

    public static void CreateDirectoryJunction(string linkPath, string targetPath)
    {
        if (!OperatingSystem.IsWindows())
            throw new PlatformNotSupportedException("NTFS junctions are only supported on Windows.");

        var psi = new ProcessStartInfo
        {
            FileName = "cmd.exe",
            Arguments = $"/c mklink /J \"{linkPath}\" \"{targetPath}\"",
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardError = true,
            RedirectStandardOutput = true,
        };
        using Process proc = Process.Start(psi) ?? throw new InvalidOperationException("Failed to launch cmd.exe for mklink /J.");
        proc.WaitForExit();
        if (proc.ExitCode != 0)
        {
            string err = proc.StandardError.ReadToEnd().Trim();
            throw new IOException($"mklink /J failed (exit {proc.ExitCode}): {err}");
        }
    }

    private static async Task CopyFileBinaryAsync(string src, string dst, Action<long> onChunk, CancellationToken ct)
    {
        await using FileStream input = new(src, FileMode.Open, FileAccess.Read, FileShare.Read, 1024 * 256, useAsync: true);
        await using FileStream output = new(dst, FileMode.Create, FileAccess.Write, FileShare.None, 1024 * 256, useAsync: true);
        byte[] buffer = new byte[256 * 1024];
        int read;
        while ((read = await input.ReadAsync(buffer, ct)) > 0)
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
            if (GameLibrary.DetectEngine(current) != GameEngine.Unknown)
                return current;
            var files = Directory.EnumerateFiles(current).ToList();
            var dirs = Directory.EnumerateDirectories(current).ToList();
            if (files.Count == 0 && dirs.Count == 1)
                current = dirs[0];
            else
                break;
        }
        return current;
    }

    private static string AllocateUniqueTarget(string gamesDir, string baseName)
    {
        string candidate = Path.Combine(gamesDir, baseName);
        if (!Directory.Exists(candidate) && !File.Exists(candidate))
            return candidate;
        for (int i = 2; i < 1000; i++)
        {
            candidate = Path.Combine(gamesDir, $"{baseName}_{i}");
            if (!Directory.Exists(candidate) && !File.Exists(candidate))
                return candidate;
        }
        return Path.Combine(gamesDir, $"{baseName}_{Guid.NewGuid():N}");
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

    private static GameEntry BuildEntry(string folderPath, GameEngine engine) => new()
    {
        Id = Path.GetFileName(folderPath),
        Title = GameLibrary.ReadGameTitle(folderPath) ?? Path.GetFileName(folderPath),
        FolderPath = folderPath,
        Engine = engine,
        CoverPath = GameLibrary.FindCoverImage(folderPath),
        SaveDirectory = GameLibrary.ResolveSaveDirectory(folderPath, engine),
        IsLinked = GameLibrary.IsReparsePoint(folderPath),
        LastModifiedUtc = Directory.GetLastWriteTimeUtc(folderPath),
    };
}
