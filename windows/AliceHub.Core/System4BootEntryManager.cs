using System.Text;

namespace AliceHub.Core;

public sealed record System4BootEntryOption(
    string FileName,
    string FullPath,
    string DisplayLabel,
    string? TargetAinName,
    string? SaveFolder,
    bool IsIni,
    bool IsDefault,
    bool IsSelected);

/// <summary>
/// Discovers, validates, and persists System 4 multi-INI / multi-AIN launch entries (F09).
/// Stores the selection in .alicehub-launch-entry (+ .bak) inside the effective game directory
/// for full cross-platform compatibility with the C Hub and Android/iOS/macOS launchers.
/// </summary>
public static class System4BootEntryManager
{
    public const string LaunchEntryFileName = ".alicehub-launch-entry";
    public const string LaunchEntryBackupFileName = ".alicehub-launch-entry.bak";

    public static IReadOnlyList<System4BootEntryOption> ListEntries(string gameDir)
    {
        if (string.IsNullOrWhiteSpace(gameDir) || !Directory.Exists(gameDir))
            return [];

        string effectiveDir = GameLibrary.ResolveEffectiveGameDirectory(gameDir);
        if (!Directory.Exists(effectiveDir))
            return [];

        string? persistedFull = GameLibrary.ReadPersistedSystem4LaunchEntry(effectiveDir);
        string? persistedName = persistedFull is not null ? Path.GetFileName(persistedFull) : null;
        string? defaultFull = ResolveAutoDefaultEntry(effectiveDir);
        string? defaultName = defaultFull is not null ? Path.GetFileName(defaultFull) : null;

        var iniOptions = new List<System4BootEntryOption>();
        var ainOptions = new List<System4BootEntryOption>();

        try
        {
            foreach (string file in Directory.EnumerateFiles(effectiveDir))
            {
                string name = Path.GetFileName(file);
                if (string.IsNullOrWhiteSpace(name) || name.StartsWith('.'))
                    continue;

                string ext = Path.GetExtension(name);
                if (ext.Equals(".ini", StringComparison.OrdinalIgnoreCase) ||
                    ext.Equals(".chs", StringComparison.OrdinalIgnoreCase))
                {
                    if (name.Equals("System39.ini", StringComparison.OrdinalIgnoreCase))
                        continue;

                    string? codeName = ReadIniProperty(file, "CodeName");
                    if (!string.IsNullOrWhiteSpace(codeName))
                    {
                        string rel = codeName.Replace('\\', '/').Trim().TrimStart('/');
                        if (!string.IsNullOrWhiteSpace(rel) && !FileExistsRelativeIgnoreCase(effectiveDir, rel))
                            continue;
                    }
                    else if (!GameLibrary.IsSystem4Ini(name))
                    {
                        // Skip unrelated .ini files (e.g., desktop.ini) that don't declare CodeName.
                        continue;
                    }

                    string? saveFolder = ReadIniProperty(file, "SaveFolder");
                    string? gameName = ReadIniProperty(file, "GameName");
                    string label = !string.IsNullOrWhiteSpace(codeName)
                        ? $"{name} → {Path.GetFileName(codeName)}"
                        : (!string.IsNullOrWhiteSpace(gameName) ? $"{name} ({gameName})" : name);

                    bool isDefault = defaultName is not null && name.Equals(defaultName, StringComparison.OrdinalIgnoreCase);
                    bool isSelected = persistedName is not null
                        ? name.Equals(persistedName, StringComparison.OrdinalIgnoreCase)
                        : isDefault;

                    iniOptions.Add(new System4BootEntryOption(
                        name,
                        file,
                        label,
                        codeName,
                        saveFolder,
                        IsIni: true,
                        IsDefault: isDefault,
                        IsSelected: isSelected));
                }
                else if (ext.Equals(".ain", StringComparison.OrdinalIgnoreCase))
                {
                    if (name.Equals("System39.ain", StringComparison.OrdinalIgnoreCase))
                        continue;

                    bool isDefault = defaultName is not null && name.Equals(defaultName, StringComparison.OrdinalIgnoreCase);
                    bool isSelected = persistedName is not null
                        ? name.Equals(persistedName, StringComparison.OrdinalIgnoreCase)
                        : isDefault;

                    ainOptions.Add(new System4BootEntryOption(
                        name,
                        file,
                        name,
                        name,
                        SaveFolder: null,
                        IsIni: false,
                        IsDefault: isDefault,
                        IsSelected: isSelected));
                }
            }
        }
        catch
        {
            return [];
        }

        iniOptions.Sort((a, b) =>
        {
            if (a.IsDefault != b.IsDefault) return a.IsDefault ? -1 : 1;
            return string.Compare(a.FileName, b.FileName, StringComparison.OrdinalIgnoreCase);
        });
        ainOptions.Sort((a, b) =>
        {
            if (a.IsDefault != b.IsDefault) return a.IsDefault ? -1 : 1;
            return string.Compare(a.FileName, b.FileName, StringComparison.OrdinalIgnoreCase);
        });

        var all = new List<System4BootEntryOption>(iniOptions.Count + ainOptions.Count);
        all.AddRange(iniOptions);
        all.AddRange(ainOptions);
        return all;
    }

    public static bool HasSelectableEntries(string gameDir) => ListEntries(gameDir).Count > 1;

    /// <summary>
    /// Persists a selected System 4 boot entry (.ini / .chs / .ain) for the given game instance,
    /// or clears the override when <paramref name="fileName"/> is null/empty.
    /// Holds the shared mutation lock to avoid changing launch config while the game is running.
    /// </summary>
    public static void SetSelectedEntry(GameEntry game, string? fileName, IRunningGameTracker? tracker = null)
    {
        ArgumentNullException.ThrowIfNull(game);
        IRunningGameTracker effectiveTracker = tracker ?? RunningGameTracker.Shared;
        using IDisposable guard = effectiveTracker.AcquireMutationLock(
            game.InstanceId,
            game.FolderPath,
            game.SaveDirectory,
            operation: "set-boot-entry");

        string effectiveDir = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
        string metaPath = Path.Combine(effectiveDir, LaunchEntryFileName);
        string bakPath = Path.Combine(effectiveDir, LaunchEntryBackupFileName);

        if (string.IsNullOrWhiteSpace(fileName))
        {
            TryDeleteFile(metaPath);
            TryDeleteFile(bakPath);
            return;
        }

        string trimmed = fileName.Trim();
        if (trimmed.Contains('/') || trimmed.Contains('\\') || trimmed.Contains(':') ||
            trimmed.Contains('\0') || trimmed == "." || trimmed == "..")
        {
            throw new ArgumentException($"Invalid boot entry filename: {fileName}", nameof(fileName));
        }

        IReadOnlyList<System4BootEntryOption> valid = ListEntries(game.FolderPath);
        System4BootEntryOption? match = valid.FirstOrDefault(
            e => e.FileName.Equals(trimmed, StringComparison.OrdinalIgnoreCase));
        if (match is null)
            throw new FileNotFoundException($"Boot entry '{trimmed}' was not found in {effectiveDir}.");

        string payload = match.FileName + "\n";
        WriteAtomic(metaPath, payload);
        WriteAtomic(bakPath, payload);
    }

    private static string? ResolveAutoDefaultEntry(string effectiveDir)
    {
        string? chs = FindExactIgnoreCase(effectiveDir, "AliceStart.CHS");
        if (chs is not null && FindExactIgnoreCase(effectiveDir, "CHS.TBL") is not null)
            return chs;

        string? alt = FindExactIgnoreCase(effectiveDir, "AliceStart2.ini");
        if (alt is not null && FindExactIgnoreCase(effectiveDir, "haru_c.ain") is not null)
            return alt;

        foreach (string candidate in new[] { "System40.ini", "AliceStart.ini", "AliceStart2.ini", "AliceStart.CHS" })
        {
            string? found = FindExactIgnoreCase(effectiveDir, candidate);
            if (found is not null)
                return found;
        }

        return Directory.EnumerateFiles(effectiveDir, "*.ain")
            .Where(f => !Path.GetFileName(f).Equals("System39.ain", StringComparison.OrdinalIgnoreCase))
            .OrderBy(Path.GetFileName, StringComparer.OrdinalIgnoreCase)
            .FirstOrDefault();
    }

    private static string? FindExactIgnoreCase(string dir, string name)
    {
        try
        {
            foreach (string f in Directory.EnumerateFiles(dir))
            {
                if (Path.GetFileName(f).Equals(name, StringComparison.OrdinalIgnoreCase))
                    return f;
            }
        }
        catch
        {
        }
        return null;
    }

    private static bool FileExistsRelativeIgnoreCase(string rootDir, string relPath)
    {
        string current = rootDir;
        string[] parts = relPath.Split('/', StringSplitOptions.RemoveEmptyEntries);
        for (int i = 0; i < parts.Length; i++)
        {
            if (parts[i] == "." || parts[i] == "..")
                return false;
            bool isLast = i == parts.Length - 1;
            try
            {
                IEnumerable<string> entries = isLast
                    ? Directory.EnumerateFiles(current)
                    : Directory.EnumerateDirectories(current);
                string? next = entries.FirstOrDefault(e => Path.GetFileName(e).Equals(parts[i], StringComparison.OrdinalIgnoreCase));
                if (next is null)
                    return false;
                current = next;
            }
            catch
            {
                return false;
            }
        }
        return File.Exists(current);
    }

    private static string? ReadIniProperty(string iniPath, string targetKey)
    {
        try
        {
            byte[] bytes = File.ReadAllBytes(iniPath);
            string text;
            try
            {
                text = new UTF8Encoding(false, true).GetString(bytes);
            }
            catch
            {
                Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
                text = Encoding.GetEncoding(932).GetString(bytes);
            }

            string? lastVal = null;
            foreach (string rawLine in text.Split('\n'))
            {
                string line = rawLine.Trim().TrimStart('\uFEFF');
                if (line.Length == 0 || line.StartsWith(';') || line.StartsWith('#') || line.StartsWith("//"))
                    continue;
                int eq = line.IndexOf('=');
                if (eq <= 0)
                    continue;
                string key = line[..eq].Trim();
                if (!key.Equals(targetKey, StringComparison.OrdinalIgnoreCase))
                    continue;
                string val = line[(eq + 1)..].Trim();
                if (val.StartsWith('"'))
                {
                    int close = val.IndexOf('"', 1);
                    val = close > 0 ? val[1..close].Trim() : val.Trim('"').Trim();
                }
                else
                {
                    int cut = val.Length;
                    int semi = val.IndexOf(';');
                    if (semi >= 0 && semi < cut) cut = semi;
                    int slashes = val.IndexOf("//", StringComparison.Ordinal);
                    if (slashes >= 0 && slashes < cut) cut = slashes;
                    val = val[..cut].Trim();
                }
                if (!string.IsNullOrWhiteSpace(val))
                    lastVal = val;
            }
            return lastVal;
        }
        catch
        {
            return null;
        }
    }

    private static void WriteAtomic(string path, string content)
    {
        string tmp = path + $".tmp-{Guid.NewGuid():N}";
        File.WriteAllText(tmp, content, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
        File.Move(tmp, path, overwrite: true);
    }

    private static void TryDeleteFile(string path)
    {
        try
        {
            if (File.Exists(path))
                File.Delete(path);
        }
        catch
        {
        }
    }
}
