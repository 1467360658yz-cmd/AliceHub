using System.Globalization;
using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

public sealed record Rance10UidState(
    string? Uid = null,
    string? BoundUid = null,
    bool HasUidFile = false,
    bool HasBoundFile = false,
    bool IsLaunchConfigConflict = false,
    bool IsMalformedUidFile = false)
{
    public bool IsBoundLocally => Uid is not null && BoundUid is not null && Uid == BoundUid;
}

public sealed class Rance10UidConflictException(string message) : InvalidOperationException(message);

public static class Rance10UidManager
{
    public const string UidFileName = "AsraTest.ini";
    public const string BoundFileName = "AsraBound.ini";
    private const string UidPrefix = "DKuid:";
    private const string BoundPrefix = "bound:";
    private const int MaxUidLength = 32;
    private const long MaxReadBytes = 64 * 1024;
    private static readonly UTF8Encoding Utf8NoBom = new(encoderShouldEmitUTF8Identifier: false);

    public static string? NormalizeUidInput(string? raw)
    {
        if (raw is null)
            return null;
        string trimmed = raw.Trim();
        if (trimmed.StartsWith(UidPrefix, StringComparison.OrdinalIgnoreCase))
            trimmed = trimmed[UidPrefix.Length..].Trim();
        return IsValidDigits(trimmed) ? trimmed : null;
    }

    public static bool IsLaunchConfigContent(string content)
    {
        string cleaned = StripBom(content);
        if (cleaned.TrimStart().StartsWith(UidPrefix, StringComparison.Ordinal))
            return false;
        return MatchesLaunchConfig(cleaned);
    }

    public static string GenerateRandomUid(DateTime? now = null, int[]? randomDigits = null)
    {
        DateTime local = now ?? DateTime.Now;
        int d0 = Math.Clamp(randomDigits is { Length: > 0 } ? randomDigits[0] : RandomNumberGenerator.GetInt32(0, 10), 0, 9);
        int d2 = Math.Clamp(randomDigits is { Length: > 1 } ? randomDigits[1] : RandomNumberGenerator.GetInt32(0, 10), 0, 9);
        int d11 = Math.Clamp(randomDigits is { Length: > 2 } ? randomDigits[2] : RandomNumberGenerator.GetInt32(0, 10), 0, 9);
        return string.Format(
            CultureInfo.InvariantCulture,
            "{0}0{1}49{2:D2}{3:D2}{4:D2}{5}",
            d0,
            d2,
            local.Month + 10,
            local.Day + 10,
            local.Hour + 10,
            d11);
    }

    public static Rance10UidState ReadState(string gameDir)
    {
        if (string.IsNullOrWhiteSpace(gameDir) || !Directory.Exists(gameDir))
            return new Rance10UidState();

        string uidPath = ResolveFilePath(gameDir, UidFileName);
        string boundPath = ResolveFilePath(gameDir, BoundFileName);
        bool hasUidFile = File.Exists(uidPath);
        bool hasBoundFile = File.Exists(boundPath);

        string? uid = null;
        bool isLaunchConfigConflict = false;
        bool isMalformedUidFile = false;

        if (hasUidFile)
        {
            string? content = ReadSmallText(uidPath);
            if (content is null)
            {
                isMalformedUidFile = true;
            }
            else
            {
                string cleaned = StripBom(content);
                string firstLine = FirstLineTrimmed(cleaned);
                if (firstLine.StartsWith(UidPrefix, StringComparison.Ordinal))
                {
                    string candidate = firstLine[UidPrefix.Length..].Trim();
                    if (IsValidDigits(candidate))
                        uid = candidate;
                    else
                        isMalformedUidFile = true;
                }
                else if (MatchesLaunchConfig(cleaned))
                {
                    isLaunchConfigConflict = true;
                }
                else
                {
                    isMalformedUidFile = true;
                }
            }
        }

        string? boundUid = null;
        if (hasBoundFile)
        {
            string? content = ReadSmallText(boundPath);
            if (content is not null)
            {
                string firstLine = FirstLineTrimmed(StripBom(content));
                if (firstLine.StartsWith(BoundPrefix, StringComparison.Ordinal))
                {
                    string candidate = firstLine[BoundPrefix.Length..].Trim();
                    if (IsValidDigits(candidate))
                        boundUid = candidate;
                }
            }
        }

        return new Rance10UidState(
            Uid: uid,
            BoundUid: boundUid,
            HasUidFile: hasUidFile,
            HasBoundFile: hasBoundFile,
            IsLaunchConfigConflict: isLaunchConfigConflict,
            IsMalformedUidFile: isMalformedUidFile);
    }

    public static Rance10UidState WriteUid(GameEntry game, string rawInput)
    {
        using var mutation = OverlayInstanceBridge.AcquireMutationLock(game, "mod-uid");
        OverlayInstanceBridge.CheckBeforeCommit(mutation, game);
        return WriteUid(game.FolderPath, rawInput);
    }

    public static Rance10UidState WriteUid(string gameDir, string rawInput)
    {
        string? uid = NormalizeUidInput(rawInput);
        if (uid is null)
            throw new ArgumentException("Invalid Rance 10 MOD UID.", nameof(rawInput));

        Rance10UidState current = ReadState(gameDir);
        if (current.IsLaunchConfigConflict)
            throw new Rance10UidConflictException("AsraTest.ini contains a System 4 launch config.");

        string uidPath = ResolveFilePath(gameDir, UidFileName);
        WriteTextAtomically(uidPath, UidPrefix + uid);

        string boundPath = ResolveFilePath(gameDir, BoundFileName);
        if (File.Exists(boundPath) && current.BoundUid != uid)
            File.Delete(boundPath);

        return ReadState(gameDir);
    }

    public static Rance10UidState GenerateAndWriteUid(GameEntry game, DateTime? now = null, int[]? randomDigits = null)
    {
        using var mutation = OverlayInstanceBridge.AcquireMutationLock(game, "mod-uid");
        OverlayInstanceBridge.CheckBeforeCommit(mutation, game);
        return GenerateAndWriteUid(game.FolderPath, now, randomDigits);
    }

    public static Rance10UidState GenerateAndWriteUid(string gameDir, DateTime? now = null, int[]? randomDigits = null)
    {
        string uid = GenerateRandomUid(now, randomDigits);
        return WriteUid(gameDir, uid);
    }

    public static Rance10UidState ClearBoundCache(GameEntry game)
    {
        using var mutation = OverlayInstanceBridge.AcquireMutationLock(game, "mod-uid");
        OverlayInstanceBridge.CheckBeforeCommit(mutation, game);
        return ClearBoundCache(game.FolderPath);
    }

    public static Rance10UidState ClearBoundCache(string gameDir)
    {
        string boundPath = ResolveFilePath(gameDir, BoundFileName);
        if (File.Exists(boundPath))
            File.Delete(boundPath);
        return ReadState(gameDir);
    }

    public static Rance10UidState ClearUid(GameEntry game)
    {
        using var mutation = OverlayInstanceBridge.AcquireMutationLock(game, "mod-uid");
        OverlayInstanceBridge.CheckBeforeCommit(mutation, game);
        return ClearUid(game.FolderPath);
    }

    public static Rance10UidState ClearUid(string gameDir)
    {
        Rance10UidState current = ReadState(gameDir);
        if (current.IsLaunchConfigConflict)
            throw new Rance10UidConflictException("AsraTest.ini contains a System 4 launch config.");

        string uidPath = ResolveFilePath(gameDir, UidFileName);
        if (File.Exists(uidPath))
            File.Delete(uidPath);

        string boundPath = ResolveFilePath(gameDir, BoundFileName);
        if (File.Exists(boundPath))
            File.Delete(boundPath);

        return ReadState(gameDir);
    }

    private static string ResolveFilePath(string gameDir, string canonicalName)
    {
        string exact = Path.Combine(gameDir, canonicalName);
        if (File.Exists(exact))
            return exact;
        try
        {
            foreach (string candidate in Directory.EnumerateFiles(gameDir))
            {
                if (Path.GetFileName(candidate).Equals(canonicalName, StringComparison.OrdinalIgnoreCase))
                    return candidate;
            }
        }
        catch
        {
            // Fall back to canonical path
        }
        return exact;
    }

    private static string StripBom(string text) =>
        text.Length > 0 && text[0] == '\uFEFF' ? text[1..] : text;

    private static string FirstLineTrimmed(string text)
    {
        string trimmedStart = text.TrimStart();
        int idx = trimmedStart.IndexOfAny(['\r', '\n']);
        string line = idx >= 0 ? trimmedStart[..idx] : trimmedStart;
        return line.Trim();
    }

    private static bool IsValidDigits(string value)
    {
        if (value.Length == 0 || value.Length > MaxUidLength)
            return false;
        foreach (char ch in value)
        {
            if (ch < '0' || ch > '9')
                return false;
        }
        return true;
    }

    private static bool MatchesLaunchConfig(string text)
    {
        using var reader = new StringReader(text);
        string? rawLine;
        while ((rawLine = reader.ReadLine()) is not null)
        {
            ReadOnlySpan<char> line = rawLine.AsSpan().Trim();
            if (line.Length >= 9 && line[..8].Equals("CodeName", StringComparison.OrdinalIgnoreCase))
            {
                ReadOnlySpan<char> rest = line[8..].TrimStart();
                if (rest.Length > 0 && rest[0] == '=')
                    return true;
            }
        }
        return false;
    }

    private static string? ReadSmallText(string path)
    {
        try
        {
            var info = new FileInfo(path);
            if (!info.Exists || info.Length < 0 || info.Length > MaxReadBytes)
                return null;
            return File.ReadAllText(path, Encoding.UTF8);
        }
        catch
        {
            return null;
        }
    }

    private static void WriteTextAtomically(string path, string content)
    {
        string parent = Path.GetDirectoryName(path) ?? throw new IOException("Missing parent directory.");
        string tmp = Path.Combine(parent, "." + Path.GetFileName(path) + ".tmp");
        try
        {
            File.WriteAllText(tmp, content, Utf8NoBom);
            File.Move(tmp, path, overwrite: true);
        }
        catch
        {
            try { if (File.Exists(tmp)) File.Delete(tmp); } catch { }
            throw;
        }
    }
}
