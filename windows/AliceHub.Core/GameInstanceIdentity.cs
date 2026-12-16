using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record GameSourceMetadata(
    GameSourceKind SourceKind,
    string? CatalogGameId = null,
    string? CreatedFromInstanceId = null);

/// <summary>
/// Shared instance identity, save identity, and source marker helpers used across
/// game library, multi-instance management, saves, and engine settings.
/// </summary>
public static class GameInstanceIdentity
{
    public const string SourceMarkerFileName = ".alicehub-source.json";

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true,
    };

    public static string NormalizePath(string path)
    {
        if (string.IsNullOrWhiteSpace(path))
            return string.Empty;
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

    public static string ResolveCanonicalPath(string path)
    {
        string normalized = NormalizePath(path);
        if (string.IsNullOrEmpty(normalized))
            return normalized;

        try
        {
            var dirInfo = new DirectoryInfo(normalized);
            if (dirInfo.Exists && (dirInfo.Attributes & FileAttributes.ReparsePoint) != 0)
            {
                FileSystemInfo? target = dirInfo.ResolveLinkTarget(returnFinalTarget: true);
                if (target is not null && !string.IsNullOrWhiteSpace(target.FullName))
                    return NormalizePath(target.FullName);
            }
        }
        catch
        {
        }

        return normalized;
    }

    public static string ComputeInstanceId(string folderPath, string? dataRoot, bool isLinked) =>
        ComputeInstanceId(folderPath, dataRoot, isLinked, legacy: false);

    internal static string ComputeLegacyWebDavInstanceId(string folderPath, string? dataRoot, bool isLinked) =>
        ComputeInstanceId(folderPath, dataRoot, isLinked, legacy: true);

    private static string ComputeInstanceId(string folderPath, string? dataRoot, bool isLinked, bool legacy)
    {
        string normalizedFolder = NormalizePath(folderPath);
        string leaf = Path.GetFileName(normalizedFolder);
        if (string.IsNullOrWhiteSpace(leaf))
            leaf = "game";
        string safeLeaf = SanitizeKeySegment(legacy ? leaf.Trim().ToLowerInvariant() : leaf);

        if (isLinked)
        {
            string canonical = ResolveCanonicalPath(normalizedFolder);
            return LinkedId(safeLeaf, canonical);
        }

        if (!string.IsNullOrWhiteSpace(dataRoot))
        {
            string normalizedRoot = NormalizePath(dataRoot);
            string rootPrefix = normalizedRoot + Path.DirectorySeparatorChar;
            if (normalizedFolder.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase))
            {
                string rel = normalizedFolder[rootPrefix.Length..]
                    .Replace('\\', '/')
                    .Trim('/');
                if (!string.IsNullOrWhiteSpace(rel))
                    return legacy ? rel.ToLowerInvariant() : rel;
            }
        }

        string extHash = ShortHash(normalizedFolder.ToLowerInvariant());
        return $"{(legacy ? "ext" : "linked")}/{safeLeaf}__{extHash}";
    }

    public static string ResolveInstanceId(GameEntry game, string? dataRoot) =>
        game.HasExplicitInstanceId
            ? game.InstanceId
            : ComputeInstanceId(game.FolderPath, dataRoot, game.IsLinked);

    public static string ResolveSaveIdentityKey(GameEntry game, string? dataRoot) =>
        game.HasExplicitSaveIdentityKey
            ? game.SaveIdentityKey
            : ComputeSaveIdentityKey(game.FolderPath, dataRoot, game.Engine, game.IsLinked);

    public static string NormalizeLegacyInstanceId(string instanceId)
    {
        if (string.IsNullOrWhiteSpace(instanceId))
            return instanceId;
        string trimmed = instanceId.Trim();
        if (trimmed.StartsWith("ext/", StringComparison.OrdinalIgnoreCase))
            return "linked/" + trimmed[4..];
        return trimmed;
    }

    public static bool TryGetLegacyExternalInstanceId(string instanceId, out string legacyId)
    {
        if (!string.IsNullOrWhiteSpace(instanceId) &&
            instanceId.StartsWith("linked/", StringComparison.OrdinalIgnoreCase))
        {
            legacyId = "ext/" + instanceId[7..];
            return true;
        }
        legacyId = string.Empty;
        return false;
    }

    public static bool TryGetLegacyExternalSaveIdentityKey(string saveIdentityKey, out string legacyKey)
    {
        if (!string.IsNullOrWhiteSpace(saveIdentityKey))
        {
            int colon = saveIdentityKey.IndexOf(':');
            if (colon > 0 && saveIdentityKey.AsSpan(colon + 1).StartsWith("linked/", StringComparison.OrdinalIgnoreCase))
            {
                legacyKey = saveIdentityKey[..(colon + 1)] + "ext/" + saveIdentityKey[(colon + 8)..];
                return true;
            }
        }
        legacyKey = string.Empty;
        return false;
    }

    public static string ComputeSaveIdentityKey(string folderPath, string? dataRoot, GameEngine engine, bool isLinked)
    {
        string instanceId = ComputeInstanceId(folderPath, dataRoot, isLinked);
        return SaveKey(engine, instanceId);
    }

    internal static string RecordedLinkedSaveKey(string alias, string target, GameEngine engine) =>
        SaveKey(engine, LinkedId(SanitizeKeySegment(alias), NormalizePath(target)));

    private static string LinkedId(string safeLeaf, string canonical) =>
        $"linked/{safeLeaf}__{ShortHash(canonical.ToLowerInvariant())}";

    internal static string SaveKey(GameEngine engine, string instanceId)
    {
        string engineTag = engine switch
        {
            GameEngine.System4 => "s4",
            GameEngine.System35 => "s35",
            GameEngine.System3 => "s3",
            _ => "unk",
        };
        return $"{engineTag}:{instanceId}";
    }

    public static GameSourceMetadata ReadSourceMetadata(string folderPath, bool isLinked)
    {
        GameSourceKind fallback = isLinked ? GameSourceKind.Linked : GameSourceKind.Local;
        try
        {
            string markerPath = Path.Combine(folderPath, SourceMarkerFileName);
            if (File.Exists(markerPath))
            {
                string json = File.ReadAllText(markerPath, Encoding.UTF8);
                GameSourceMetadata? parsed = JsonSerializer.Deserialize<GameSourceMetadata>(json, JsonOptions);
                if (parsed is not null)
                {
                    if (isLinked)
                        return parsed with { SourceKind = GameSourceKind.Linked };
                    return parsed;
                }
            }
        }
        catch
        {
        }

        return new GameSourceMetadata(fallback);
    }

    public static void WriteSourceMetadata(string folderPath, GameSourceMetadata metadata)
    {
        try
        {
            Directory.CreateDirectory(folderPath);
            string markerPath = Path.Combine(folderPath, SourceMarkerFileName);
            string tmp = markerPath + $".tmp-{Guid.NewGuid():N}";
            string json = JsonSerializer.Serialize(metadata, JsonOptions);
            File.WriteAllText(tmp, json, Encoding.UTF8);
            File.Move(tmp, markerPath, overwrite: true);
        }
        catch
        {
        }
    }

    private static string ShortHash(string input)
    {
        byte[] digest = SHA256.HashData(Encoding.UTF8.GetBytes(input));
        return Convert.ToHexString(digest).ToLowerInvariant()[..12];
    }

    private static string SanitizeKeySegment(string segment)
    {
        var sb = new StringBuilder(segment.Length);
        foreach (char c in segment.Trim())
        {
            if (char.IsLetterOrDigit(c) || c is '-' or '_' or '.')
                sb.Append(c);
            else if (char.IsWhiteSpace(c))
                sb.Append('_');
        }
        return sb.Length > 0 ? sb.ToString() : "game";
    }
}
