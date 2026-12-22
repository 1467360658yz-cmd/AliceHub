using System.Security.Cryptography;

namespace AliceHub.Core;

public static class GameFontSettings
{
    public static IReadOnlyList<string> SupportedExtensions { get; } = Array.AsReadOnly(new[] { ".ttf", ".otf", ".ttc", ".otc" });

    public static string? SanitizeFontFileName(string? rawName)
    {
        string name = Path.GetFileName(rawName?.Trim().Replace('\\', '/') ?? "");
        name = new string(name.Where(c => c >= ' ' && !("\\/:*?\"<>|".Contains(c))).ToArray()).Trim();
        if (name.Length is 0 or > 120 || name.StartsWith('.') ||
            !SupportedExtensions.Contains(Path.GetExtension(name), StringComparer.OrdinalIgnoreCase))
            return null;

        string stem = name.Split('.')[0].TrimEnd().ToUpperInvariant();
        if (stem is "CON" or "PRN" or "AUX" or "NUL" ||
            (stem.Length == 4 && (stem.StartsWith("COM") || stem.StartsWith("LPT")) && "123456789¹²³".Contains(stem[3])))
            return null;
        return name;
    }

    public static IReadOnlyList<string> ListFonts(string dataRoot) =>
        Directory.EnumerateFiles(PortablePaths.GetFontsDirectory(dataRoot))
            .Where(path => (File.GetAttributes(path) & FileAttributes.ReparsePoint) == 0)
            .Select(Path.GetFileName)
            .OfType<string>()
            .Where(name => SanitizeFontFileName(name) == name)
            .Order(StringComparer.OrdinalIgnoreCase)
            .ToArray();

    public static string ImportFont(string dataRoot, string sourcePath)
    {
        string name = SanitizeFontFileName(Path.GetFileName(sourcePath))
            ?? throw new ArgumentException("Unsupported font file name.", nameof(sourcePath));
        string root = PortablePaths.GetFontsDirectory(dataRoot);
        string temp = Path.Combine(root, $".font_import_{Guid.NewGuid():N}.tmp");
        try
        {
            using (FileStream source = File.OpenRead(sourcePath))
            using (FileStream output = new(temp, FileMode.CreateNew))
                source.CopyTo(output);

            long size = new FileInfo(temp).Length;
            if (size == 0)
                throw new IOException("The selected font file is empty.");

            byte[]? fingerprint = null;
            foreach (string existing in ListFonts(dataRoot))
            {
                string path = Path.Combine(root, existing);
                if (new FileInfo(path).Length == size &&
                    (fingerprint ??= HashFile(temp)).SequenceEqual(HashFile(path)))
                    return existing;
            }

            string stem = Path.GetFileNameWithoutExtension(name);
            string extension = Path.GetExtension(name);
            for (int index = 0; index <= 999; index++)
            {
                string suffix = index == 0 ? "" : $" ({index})";
                string candidate = stem[..Math.Min(stem.Length, 120 - extension.Length - suffix.Length)] + suffix + extension;
                string target = Path.Combine(root, candidate);
                try
                {
                    File.Move(temp, target);
                    return candidate;
                }
                catch (IOException) when (File.Exists(target) || Directory.Exists(target))
                {
                }
            }
            throw new IOException("Too many fonts with the same name.");
        }
        finally
        {
            File.Delete(temp);
        }
    }

    public static bool DeleteFont(string dataRoot, string fileName)
    {
        string? path = FindFontPath(dataRoot, fileName);
        if (path is null)
            return false;
        File.Delete(path);
        return true;
    }

    public static string? ResolveFontPath(AppSettings settings, GameEntry game, string dataRoot) =>
        GameTextEncoding.SupportsCustomFont(game.Engine) &&
        settings.PerGameFonts.TryGetValue(GamePreferenceKey.Get(game, dataRoot), out string? name)
            ? FindFontPath(dataRoot, name)
            : null;

    public static string ComputeFontId(string? fontPath)
    {
        if (string.IsNullOrWhiteSpace(fontPath) || !File.Exists(fontPath))
            return "default";
        try
        {
            using FileStream fs = File.OpenRead(fontPath);
            byte[] md5 = MD5.HashData(fs);
            return Convert.ToHexString(md5).ToLowerInvariant();
        }
        catch
        {
            return "default";
        }
    }

    private static string? FindFontPath(string dataRoot, string? fileName)
    {
        if (fileName is null || SanitizeFontFileName(fileName) != fileName)
            return null;
        string root = PortablePaths.GetFontsDirectory(dataRoot);
        string path = Path.GetFullPath(Path.Combine(root, fileName));
        if (!string.Equals(Path.GetDirectoryName(path), root, StringComparison.OrdinalIgnoreCase) ||
            !File.Exists(path) || (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
            return null;
        return path;
    }

    private static byte[] HashFile(string path)
    {
        using FileStream file = File.OpenRead(path);
        return SHA256.HashData(file);
    }
}
