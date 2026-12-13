namespace AliceHub.Core;

public sealed record CloneInstanceOptions(
    string? CustomFolderName = null,
    bool CopySaves = false,
    bool StripModMarkers = true);

public sealed record CloneInstanceResult(
    string FolderPath,
    string InstanceId,
    string SaveIdentityKey,
    int FilesCopied,
    long BytesCopied);

/// <summary>
/// Manages multiple isolated instances of a game title (F08), ported from Android Rance10InstanceManager.kt.
/// Uses staged copy + atomic rename and shares RunningGameTracker's mutation lock.
/// </summary>
public static class GameInstanceManager
{
    private static readonly HashSet<string> SaveDirectoryNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "SaveData", "save", "Savedata", "SAVE", "SaveDataCN", "SaveDataDSR",
    };

    private static readonly HashSet<string> SkippedModMarkerFiles = new(StringComparer.OrdinalIgnoreCase)
    {
        ".alicehub-mod-state.json",
        ".alicehub-installed-mod.json",
        ".alicehub_mod.json",
        ".alicehub-launch-entry",
        ".alicehub-launch-entry.bak",
        GameInstanceIdentity.SourceMarkerFileName,
    };

    public static string NextCloneDirectoryName(string gamesDir, string baseFolderName)
    {
        string stem = StripNumericSuffix(string.IsNullOrWhiteSpace(baseFolderName) ? "Game" : baseFolderName.Trim());
        for (int n = 2; n < 1000; n++)
        {
            string candidate = $"{stem}-{n}";
            string full = Path.Combine(gamesDir, candidate);
            if (!Directory.Exists(full) && !File.Exists(full))
                return candidate;
        }
        return $"{stem}-{DateTimeOffset.UtcNow.ToUnixTimeSeconds()}";
    }

    public static async Task<CloneInstanceResult> CloneInstanceAsync(
        GameEntry source,
        string dataRoot,
        CloneInstanceOptions? options = null,
        IProgress<double>? progress = null,
        IRunningGameTracker? tracker = null,
        CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(source);
        if (string.IsNullOrWhiteSpace(dataRoot))
            throw new ArgumentException("dataRoot is required.", nameof(dataRoot));
        if (!Directory.Exists(source.FolderPath))
            throw new DirectoryNotFoundException($"Source game directory not found: {source.FolderPath}");

        options ??= new CloneInstanceOptions();
        IRunningGameTracker effectiveTracker = tracker ?? RunningGameTracker.Shared;

        using IDisposable guard = effectiveTracker.AcquireMutationLock(
            source.InstanceId,
            source.FolderPath,
            source.SaveDirectory,
            operation: "clone-instance");

        string gamesDir = PortablePaths.GetGamesDirectory(dataRoot);
        Directory.CreateDirectory(gamesDir);

        string baseName = GameCatalogMetadata.FindById(source.CatalogGameId)?.DefaultDirName ?? source.Id;
        string targetName = SanitizeFolderName(
            string.IsNullOrWhiteSpace(options.CustomFolderName)
                ? NextCloneDirectoryName(gamesDir, baseName)
                : options.CustomFolderName!);

        string targetPath = Path.Combine(gamesDir, targetName);
        if (Directory.Exists(targetPath) || File.Exists(targetPath))
            throw new IOException($"Target instance directory already exists: {targetName}");

        string stagingPath = Path.Combine(gamesDir, $".staging-clone-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stagingPath);

        try
        {
            string sourceRoot = Path.GetFullPath(source.FolderPath);
            var filesToCopy = new List<(string Src, string RelPath, long Length)>();
            CollectFilesToCopy(sourceRoot, string.Empty, source.Engine, options, filesToCopy);

            long totalBytes = filesToCopy.Sum(f => f.Length);
            long copiedBytes = 0;
            int copiedFiles = 0;

            await Task.Run(() =>
            {
                byte[] buffer = new byte[128 * 1024];
                foreach ((string src, string relPath, long _) in filesToCopy)
                {
                    ct.ThrowIfCancellationRequested();
                    string dst = Path.Combine(stagingPath, relPath);
                    string? dstDir = Path.GetDirectoryName(dst);
                    if (!string.IsNullOrWhiteSpace(dstDir))
                        Directory.CreateDirectory(dstDir);

                    using var input = new FileStream(src, FileMode.Open, FileAccess.Read, FileShare.Read);
                    using var output = new FileStream(dst, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                    int read;
                    while ((read = input.Read(buffer, 0, buffer.Length)) > 0)
                    {
                        ct.ThrowIfCancellationRequested();
                        output.Write(buffer, 0, read);
                        copiedBytes += read;
                    }
                    copiedFiles++;
                    if (totalBytes > 0)
                        progress?.Report(Math.Clamp((double)copiedBytes / totalBytes, 0.0, 0.99));
                }

                // Write source metadata so the clone remembers its catalog title and origin.
                GameInstanceIdentity.WriteSourceMetadata(
                    stagingPath,
                    new GameSourceMetadata(
                        GameSourceKind.Cloned,
                        source.CatalogGameId,
                        source.InstanceId));
            }, ct).ConfigureAwait(false);

            ct.ThrowIfCancellationRequested();
            Directory.Move(stagingPath, targetPath);
            progress?.Report(1.0);

            string newInstanceId = GameInstanceIdentity.ComputeInstanceId(targetPath, dataRoot, isLinked: false);
            string newSaveKey = GameInstanceIdentity.ComputeSaveIdentityKey(targetPath, dataRoot, source.Engine, isLinked: false);
            return new CloneInstanceResult(targetPath, newInstanceId, newSaveKey, copiedFiles, copiedBytes);
        }
        catch
        {
            if (Directory.Exists(stagingPath))
            {
                try { GameLibrary.SafeDeleteTree(stagingPath); } catch { }
            }
            throw;
        }
    }

    private static void CollectFilesToCopy(
        string rootDir,
        string relDir,
        GameEngine engine,
        CloneInstanceOptions options,
        List<(string Src, string RelPath, long Length)> output)
    {
        string currentDir = string.IsNullOrEmpty(relDir) ? rootDir : Path.Combine(rootDir, relDir);

        foreach (string file in Directory.EnumerateFiles(currentDir))
        {
            string name = Path.GetFileName(file);
            if (options.StripModMarkers && SkippedModMarkerFiles.Contains(name))
                continue;
            if (!options.CopySaves && string.IsNullOrEmpty(relDir) && GameLibrary.IsLooseSaveFileName(name, engine))
                continue;

            string rel = string.IsNullOrEmpty(relDir) ? name : Path.Combine(relDir, name);
            long len = 0;
            try { len = new FileInfo(file).Length; } catch { }
            output.Add((file, rel, len));
        }

        foreach (string sub in Directory.EnumerateDirectories(currentDir))
        {
            string name = Path.GetFileName(sub);
            if (string.IsNullOrWhiteSpace(name))
                continue;
            if (options.StripModMarkers && name.StartsWith(".alicehub", StringComparison.OrdinalIgnoreCase))
                continue;
            if (!options.CopySaves && SaveDirectoryNames.Contains(name))
                continue;
            // Do not traverse nested reparse points inside a game folder.
            if (GameLibrary.IsReparsePoint(sub))
                continue;

            string childRel = string.IsNullOrEmpty(relDir) ? name : Path.Combine(relDir, name);
            CollectFilesToCopy(rootDir, childRel, engine, options, output);
        }
    }

    private static string StripNumericSuffix(string name)
    {
        int dash = name.LastIndexOf('-');
        if (dash > 0 && dash < name.Length - 1 && name[(dash + 1)..].All(char.IsAsciiDigit))
            return name[..dash];
        return name;
    }

    private static string SanitizeFolderName(string name)
    {
        char[] invalid = Path.GetInvalidFileNameChars();
        string cleaned = new string(name.Trim().Select(c => invalid.Contains(c) ? '_' : c).ToArray());
        if (string.IsNullOrWhiteSpace(cleaned) || cleaned == "." || cleaned == "..")
            return $"Game-{DateTimeOffset.UtcNow.ToUnixTimeSeconds()}";
        return cleaned;
    }
}
