using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

/// <summary>
/// Stable per-instance identity and isolated runtime storage paths.
/// Matches the shared Windows instance key convention:
/// - Internal library folders: relative path with '/' (e.g. "games/rance10-1")
/// - Linked / external folders: "linked/&lt;name&gt;__&lt;sha256_first_12&gt;"
/// </summary>
public static class RuntimeInstanceIdentity
{
    public static string ComputeInstanceId(GameEntry game, string dataRoot)
    {
        ArgumentNullException.ThrowIfNull(game);
        return ComputeInstanceId(game.FolderPath, game.IsLinked, dataRoot);
    }

    public static string ComputeInstanceId(string folderPath, bool isLinked, string dataRoot)
    {
        var fullFolder = NormalizePath(folderPath);
        var fullRoot = NormalizePath(dataRoot);

        if (!isLinked && IsPathInsideRoot(fullFolder, fullRoot))
        {
            var rel = Path.GetRelativePath(fullRoot, fullFolder)
                .Replace('\\', '/')
                .Trim('/');
            if (!string.IsNullOrEmpty(rel) && !rel.StartsWith("..", StringComparison.Ordinal))
            {
                return rel;
            }
        }

        var leafName = Path.GetFileName(fullFolder.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
        if (string.IsNullOrWhiteSpace(leafName))
            leafName = "game";
        leafName = SanitizeSegment(leafName);

        var hash12 = ComputeShortSha256(fullFolder.ToLowerInvariant(), 12);
        return $"linked/{leafName}__{hash12}";
    }

    public static string GetInstanceRuntimeDirectory(string dataRoot, string instanceId)
    {
        var keyHash = ComputeShortSha256(instanceId.ToLowerInvariant(), 16);
        return Path.Combine(dataRoot, "runtime-controls", keyHash);
    }

    public static string GetInstanceModifierConfigPath(string dataRoot, string instanceId) =>
        Path.Combine(GetInstanceRuntimeDirectory(dataRoot, instanceId), "modifier_config.json");

    public static string GetInstancePreferencesPath(string dataRoot, string instanceId) =>
        Path.Combine(GetInstanceRuntimeDirectory(dataRoot, instanceId), "runtime_prefs.json");

    public static string GetRuntimeIpcRoot(string dataRoot) =>
        Path.Combine(dataRoot, ".runtime");

    public static string CreateLaunchIpcDirectory(string dataRoot, string launchId)
    {
        var dir = Path.Combine(GetRuntimeIpcRoot(dataRoot), launchId);
        Directory.CreateDirectory(dir);
        return dir;
    }

    private static string NormalizePath(string path)
    {
        try
        {
            return Path.GetFullPath(path)
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        }
        catch
        {
            return path.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        }
    }

    private static bool IsPathInsideRoot(string fullPath, string fullRoot)
    {
        if (string.IsNullOrEmpty(fullRoot))
            return false;
        if (string.Equals(fullPath, fullRoot, StringComparison.OrdinalIgnoreCase))
            return true;
        var rootWithSep = fullRoot.EndsWith(Path.DirectorySeparatorChar)
            ? fullRoot
            : fullRoot + Path.DirectorySeparatorChar;
        return fullPath.StartsWith(rootWithSep, StringComparison.OrdinalIgnoreCase);
    }

    private static string SanitizeSegment(string value)
    {
        var sb = new StringBuilder(value.Length);
        foreach (var ch in value)
        {
            if (char.IsLetterOrDigit(ch) || ch is '-' or '_' or '.')
                sb.Append(ch);
            else if (ch is ' ')
                sb.Append('_');
        }
        return sb.Length > 0 ? sb.ToString() : "game";
    }

    private static string ComputeShortSha256(string input, int hexChars)
    {
        var bytes = SHA256.HashData(Encoding.UTF8.GetBytes(input));
        var hex = Convert.ToHexString(bytes).ToLowerInvariant();
        return hexChars >= hex.Length ? hex : hex[..hexChars];
    }
}
