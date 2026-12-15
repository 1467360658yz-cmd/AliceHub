using System.Text.Json;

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

    public static string GetDefaultPortableDataRoot(string? exeDir = null) =>
        Path.Combine(exeDir ?? GetExecutableDirectory(), "AliceHub-data");

    public static string GetDefaultAppDataRoot() =>
        Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "AliceHub");

    internal static string BootstrapConfigPath => Path.Combine(GetDefaultAppDataRoot(), "storage-location.json");

    public static string? ReadConfiguredDataRoot(string? bootstrapConfigPath = null)
    {
        try
        {
            string? root = JsonSerializer.Deserialize<StorageLocation>(
                File.ReadAllText(bootstrapConfigPath ?? BootstrapConfigPath))?.DataRoot;
            return root is not null && Path.IsPathFullyQualified(root) ? Path.GetFullPath(root) : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentException)
        {
            return null;
        }
    }

    public static void SaveConfiguredDataRoot(string? dataRoot, string? bootstrapConfigPath = null)
    {
        string path = Path.GetFullPath(bootstrapConfigPath ?? BootstrapConfigPath);
        if (dataRoot is null)
        {
            if (File.Exists(path))
                File.Delete(path);
            return;
        }
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        string tmp = path + $".{Guid.NewGuid():N}.tmp";
        try
        {
            File.WriteAllText(tmp, JsonSerializer.Serialize(new StorageLocation(Path.GetFullPath(dataRoot))));
            File.Move(tmp, path, overwrite: true);
        }
        finally
        {
            File.Delete(tmp);
        }
    }

    private sealed record StorageLocation(string DataRoot);

    public static string? GetEnvironmentDataRoot()
    {
        string? root = Environment.GetEnvironmentVariable("ALICEHUB_DATA_DIR");
        if (!string.IsNullOrWhiteSpace(root))
            return root;
        root = Environment.GetEnvironmentVariable("ALICEHUB_ROOT");
        return string.IsNullOrWhiteSpace(root) ? null : root;
    }

    public static string ResolveDataRoot(string? customOverride = null, string? bootstrapConfigPath = null)
    {
        if (!string.IsNullOrWhiteSpace(customOverride))
            return EnsureDirectory(customOverride);

        string? envRoot = GetEnvironmentDataRoot();
        if (envRoot is not null)
            return EnsureDirectory(envRoot);

        string? configured = ReadConfiguredDataRoot(bootstrapConfigPath);
        if (configured is not null && IsDirectoryWritable(configured))
            return configured;

        string portable = GetDefaultPortableDataRoot();
        if (TryEnsureWritable(portable))
            return portable;

        string appData = GetDefaultAppDataRoot();
        if (Path.IsPathFullyQualified(appData) && TryEnsureWritable(appData))
            return appData;

        return EnsureDirectory(Path.Combine(Path.GetTempPath(), "AliceHub"));
    }

    public static string GetGamesDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, "games"));
    public static string GetFontsDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, "fonts"));
    public static string GetSavesBackupDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, "backups"));
    public static string GetStagingDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, ".staging"));
    public static string GetCacheDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, ".cache"));
    public static string GetShaderCacheDirectory(string dataRoot) => Path.Combine(dataRoot, ".cache", "shader_cache");
    public static string GetSettingsPath(string dataRoot) => Path.Combine(dataRoot, "settings.json");
    public static string GetDeveloperSettingsPath(string dataRoot) => Path.Combine(dataRoot, "developer_settings.json");
    public static string GetLogsDirectory(string dataRoot) => EnsureDirectory(Path.Combine(dataRoot, "logs"));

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

    internal static bool TryEnsureWritable(string dir)
    {
        try
        {
            Directory.CreateDirectory(dir);
            return IsDirectoryWritable(dir);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
            return false;
        }
    }

    public static bool IsDirectoryWritable(string dir)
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
