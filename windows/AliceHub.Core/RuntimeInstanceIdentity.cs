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
        return GameInstanceIdentity.ResolveInstanceId(game, dataRoot);
    }

    public static string ComputeInstanceId(string folderPath, bool isLinked, string dataRoot) =>
        GameInstanceIdentity.ComputeInstanceId(folderPath, dataRoot, isLinked);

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

    private static string ComputeShortSha256(string input, int hexChars)
    {
        var bytes = SHA256.HashData(Encoding.UTF8.GetBytes(input));
        var hex = Convert.ToHexString(bytes).ToLowerInvariant();
        return hexChars >= hex.Length ? hex : hex[..hexChars];
    }
}
