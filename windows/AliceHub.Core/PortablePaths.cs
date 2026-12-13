namespace AliceHub.Core;

public static class PortablePaths
{
    public static string GetExecutableDirectory()
    {
        string? processPath = Environment.ProcessPath;
        if (!string.IsNullOrWhiteSpace(processPath))
        {
            string? dir = Path.GetDirectoryName(processPath);
            if (!string.IsNullOrWhiteSpace(dir))
                return dir;
        }
        return AppContext.BaseDirectory.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
    }

    public static string ResolveDataRoot(string? customOverride = null)
    {
        if (!string.IsNullOrWhiteSpace(customOverride))
            return EnsureDirectory(customOverride);

        string? envData = Environment.GetEnvironmentVariable("ALICEHUB_DATA_DIR");
        if (!string.IsNullOrWhiteSpace(envData))
            return EnsureDirectory(envData);

        string? envRoot = Environment.GetEnvironmentVariable("ALICEHUB_ROOT");
        if (!string.IsNullOrWhiteSpace(envRoot))
            return EnsureDirectory(envRoot);

        string exeDir = GetExecutableDirectory();
        string portableDir = Path.Combine(exeDir, "AliceHub-data");
        if (Directory.Exists(portableDir) || IsDirectoryWritable(exeDir))
            return EnsureDirectory(portableDir);

        string localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        if (!string.IsNullOrWhiteSpace(localAppData))
            return EnsureDirectory(Path.Combine(localAppData, "AliceHub"));

        return EnsureDirectory(Path.Combine(Path.GetTempPath(), "AliceHub"));
    }

    public static string GetGamesDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, "games"));
    public static string GetSavesBackupDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, "backups"));
    public static string GetStagingDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, ".staging"));
    public static string GetCacheDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, ".cache"));
    public static string GetSettingsPath(string dataRoot) => Path.Combine(dataRoot, "settings.json");

    public static string? FindEngineExecutable(GameEngine engine, string? baseDir = null)
    {
        string exeName = engine switch
        {
            GameEngine.System4 => "xsystem4.exe",
            GameEngine.System35 => "xsystem35.exe",
            GameEngine.System3 => "system3.exe",
            _ => "xsystem4.exe",
        };

        string root = string.IsNullOrWhiteSpace(baseDir) ? GetExecutableDirectory() : baseDir;
        string[] candidates =
        [
            Path.Combine(root, "engines", exeName),
            Path.Combine(root, exeName),
            Path.Combine(root, "..", "engines", exeName),
        ];

        foreach (string candidate in candidates)
        {
            string full = Path.GetFullPath(candidate);
            if (File.Exists(full))
                return full;
        }
        return null;
    }

    public static string? FindSharedAssetDirectory(string? baseDir = null)
    {
        string root = string.IsNullOrWhiteSpace(baseDir) ? GetExecutableDirectory() : baseDir;
        string[] candidates =
        [
            Path.Combine(root, "engines", "share", "alicehub"),
            Path.Combine(root, "share", "alicehub"),
            Path.Combine(root, "..", "engines", "share", "alicehub"),
            Path.Combine(root, "..", "share", "alicehub"),
        ];

        foreach (string candidate in candidates)
        {
            string full = Path.GetFullPath(candidate);
            if (Directory.Exists(full))
                return full;
        }
        return null;
    }

    public static string? FindSharedAsset(string relativePath, string? fallbackRelativePath = null, string? baseDir = null)
    {
        string? assetDir = FindSharedAssetDirectory(baseDir);
        if (string.IsNullOrWhiteSpace(assetDir))
            return null;

        string primary = Path.GetFullPath(Path.Combine(assetDir, relativePath));
        if (File.Exists(primary))
            return primary;

        if (!string.IsNullOrWhiteSpace(fallbackRelativePath))
        {
            string fallback = Path.GetFullPath(Path.Combine(assetDir, fallbackRelativePath));
            if (File.Exists(fallback))
                return fallback;
        }
        return null;
    }

    private static string EnsureDirectory(string path)
    {
        Directory.CreateDirectory(path);
        return Path.GetFullPath(path);
    }

    private static bool IsDirectoryWritable(string dir)
    {
        try
        {
            string probe = Path.Combine(dir, $".alicehub-write-probe-{Guid.NewGuid():N}");
            using (FileStream fs = File.Create(probe, 1, FileOptions.DeleteOnClose)) { }
            return true;
        }
        catch
        {
            return false;
        }
    }
}
