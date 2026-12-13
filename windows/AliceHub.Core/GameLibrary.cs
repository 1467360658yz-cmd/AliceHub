using System.Text;

namespace AliceHub.Core;

public static class GameLibrary
{
    private static readonly string[] CoverCandidates =
    [
        "cover.png", "cover.jpg", "cover.jpeg", "cover.webp", "cover.bmp",
        "icon.png", "icon.jpg", "folder.jpg",
    ];

    private static readonly string[] System4IniNames =
    [
        "System40.ini", "AliceStart.ini", "AliceStart2.ini", "AliceStart.CHS",
    ];

    private static readonly (string Subdir, GameEngine Engine)[] LegacyEngineLayouts =
    [
        ("xsystem4", GameEngine.System4),
        ("xsystem35", GameEngine.System35),
        ("system3", GameEngine.System3),
    ];

    static GameLibrary()
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    }

    public static List<GameEntry> ScanGames(string dataRoot)
    {
        var results = new List<GameEntry>();
        var seenPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        void ScanDirectory(string parentDir, GameEngine? hintEngine)
        {
            if (!Directory.Exists(parentDir))
                return;

            foreach (string dir in Directory.EnumerateDirectories(parentDir))
            {
                string name = Path.GetFileName(dir);
                if (string.IsNullOrWhiteSpace(name) || name.StartsWith('.'))
                    continue;

                string full = Path.GetFullPath(dir);
                if (!seenPaths.Add(full))
                    continue;

                GameEngine engine = DetectEngine(full);
                if (engine == GameEngine.Unknown && hintEngine.HasValue && ValidateEngineTarget(hintEngine.Value, full, out _))
                    engine = hintEngine.Value;
                if (engine == GameEngine.Unknown)
                    continue;

                bool isLinked = IsReparsePoint(full);
                results.Add(new GameEntry
                {
                    Id = name,
                    Title = ReadGameTitle(full) ?? name,
                    FolderPath = full,
                    Engine = engine,
                    CoverPath = FindCoverImage(full),
                    SaveDirectory = ResolveSaveDirectory(full, engine),
                    IsLinked = isLinked,
                    LastModifiedUtc = Directory.GetLastWriteTimeUtc(full),
                });
            }
        }

        // Primary portable layout: <dataRoot>/games/<game>
        ScanDirectory(PortablePaths.GetGamesDirectory(dataRoot), null);

        // Backwards-compatible C Hub / Switch / Linux layout: <dataRoot>/<engine>/games/<game>
        foreach ((string sub, GameEngine eng) in LegacyEngineLayouts)
            ScanDirectory(Path.Combine(dataRoot, sub, "games"), eng);

        results.Sort((a, b) => string.Compare(a.Title, b.Title, StringComparison.OrdinalIgnoreCase));
        return results;
    }

    public static GameEngine DetectEngine(string directory)
    {
        if (!Directory.Exists(directory))
            return GameEngine.Unknown;

        GameEngine direct = DetectEngineInSingleDir(directory);
        if (direct != GameEngine.Unknown)
            return direct;

        // Check one nested subdirectory if a game archive/folder was wrapped in a single folder.
        try
        {
            string[] subdirs = Directory.GetDirectories(directory)
                .Where(d => !Path.GetFileName(d).StartsWith('.'))
                .ToArray();
            if (subdirs.Length == 1)
                return DetectEngineInSingleDir(subdirs[0]);
        }
        catch
        {
        }

        return GameEngine.Unknown;
    }

    private static GameEngine DetectEngineInSingleDir(string directory)
    {
        try
        {
            bool hasSystem35 = false;
            bool hasSystem4 = false;
            bool hasSystem3 = false;

            foreach (string file in Directory.EnumerateFiles(directory))
            {
                string name = Path.GetFileName(file);
                if (IsSystem35Marker(name))
                {
                    hasSystem35 = true;
                }
                else if (IsSystem4Ini(name) ||
                         (name.EndsWith(".ain", StringComparison.OrdinalIgnoreCase) &&
                          !name.Equals("System39.ain", StringComparison.OrdinalIgnoreCase)))
                {
                    hasSystem4 = true;
                }
                else if (IsSystem3DiskName(name) && IsValidSystem3DiskFile(file))
                {
                    hasSystem3 = true;
                }
            }

            // System 3.5 games can contain System39.ini/System39.ain — check before System 4.
            if (hasSystem35 && !hasSystem4) return GameEngine.System35;
            if (hasSystem4) return GameEngine.System4;
            if (hasSystem35) return GameEngine.System35;
            if (hasSystem3) return GameEngine.System3;
        }
        catch
        {
        }
        return GameEngine.Unknown;
    }

    public static bool IsSystem4Ini(string fileName)
    {
        foreach (string ini in System4IniNames)
        {
            if (fileName.Equals(ini, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    public static bool IsSystem35Marker(string fileName)
    {
        if (fileName.Equals("System39.ini", StringComparison.OrdinalIgnoreCase) ||
            fileName.Equals("System39.ain", StringComparison.OrdinalIgnoreCase) ||
            fileName.Equals("xsystem35.gr", StringComparison.OrdinalIgnoreCase) ||
            fileName.Equals("adisk.ald", StringComparison.OrdinalIgnoreCase))
        {
            return true;
        }

        if (!fileName.EndsWith(".ald", StringComparison.OrdinalIgnoreCase))
            return false;

        int suffixLen = fileName.Length >= 10 && fileName.EndsWith("_chs.ald", StringComparison.OrdinalIgnoreCase) ? 8 : 4;
        if (fileName.Length < suffixLen + 2)
            return false;

        char s = char.ToUpperInvariant(fileName[fileName.Length - suffixLen - 2]);
        char c = char.ToUpperInvariant(fileName[fileName.Length - suffixLen - 1]);
        return s == 'S' && c >= 'A' && c <= 'Z';
    }

    public static bool IsSystem3DiskName(string fileName) =>
        fileName.Equals("ADISK.DAT", StringComparison.OrdinalIgnoreCase) ||
        fileName.Equals("GDISK.DAT", StringComparison.OrdinalIgnoreCase) ||
        fileName.Equals("AGAME.DAT", StringComparison.OrdinalIgnoreCase);

    public static bool IsValidSystem3DiskFile(string filePath)
    {
        try
        {
            var info = new FileInfo(filePath);
            if (!info.Exists || info.Length < 4)
                return false;
            Span<byte> header = stackalloc byte[4];
            using FileStream fs = new(filePath, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (fs.Read(header) != 4)
                return false;
            int link = header[0] | (header[1] << 8);
            int data = header[2] | (header[3] << 8);
            return link > 0 && data > link && (data - 1L) * 256L < info.Length;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>
    /// Resolves the actual engine target path (file or directory) for launching a game.
    /// </summary>
    public static bool ValidateEngineTarget(GameEngine engine, string gameDir, out string resolvedTarget)
    {
        resolvedTarget = gameDir;
        if (!Directory.Exists(gameDir))
            return false;

        string effectiveDir = gameDir;
        if (DetectEngineInSingleDir(gameDir) == GameEngine.Unknown)
        {
            try
            {
                string[] subdirs = Directory.GetDirectories(gameDir)
                    .Where(d => !Path.GetFileName(d).StartsWith('.'))
                    .ToArray();
                if (subdirs.Length == 1 && DetectEngineInSingleDir(subdirs[0]) != GameEngine.Unknown)
                    effectiveDir = subdirs[0];
            }
            catch
            {
            }
        }

        if (engine == GameEngine.System4)
        {
            foreach (string iniName in System4IniNames)
            {
                string? found = FindFileIgnoreCase(effectiveDir, iniName);
                if (found is not null)
                {
                    resolvedTarget = found;
                    return true;
                }
            }
            foreach (string file in Directory.EnumerateFiles(effectiveDir))
            {
                string name = Path.GetFileName(file);
                if (name.EndsWith(".ain", StringComparison.OrdinalIgnoreCase) &&
                    !name.Equals("System39.ain", StringComparison.OrdinalIgnoreCase))
                {
                    resolvedTarget = file;
                    return true;
                }
            }
            return false;
        }

        resolvedTarget = effectiveDir;
        if (engine == GameEngine.System35)
        {
            foreach (string file in Directory.EnumerateFiles(effectiveDir))
            {
                string name = Path.GetFileName(file);
                if (IsSystem35Marker(name) && new FileInfo(file).Length > 0)
                    return true;
            }
            return false;
        }

        if (engine == GameEngine.System3)
        {
            foreach (string file in Directory.EnumerateFiles(effectiveDir))
            {
                string name = Path.GetFileName(file);
                if (IsSystem3DiskName(name) && IsValidSystem3DiskFile(file))
                    return true;
            }
            return false;
        }

        return false;
    }

    public static string? FindXSystem35Descriptor(string gameDir)
    {
        string? gr = FindFileIgnoreCase(gameDir, "xsystem35.gr");
        return gr is not null ? Path.GetFileName(gr) : null;
    }

    public static string? FindFileIgnoreCase(string directory, string fileName)
    {
        try
        {
            foreach (string file in Directory.EnumerateFiles(directory))
            {
                if (Path.GetFileName(file).Equals(fileName, StringComparison.OrdinalIgnoreCase))
                    return file;
            }
        }
        catch
        {
        }
        return null;
    }

    public static string? ReadGameTitle(string directory)
    {
        try
        {
            foreach (string iniName in System4IniNames)
            {
                string? file = FindFileIgnoreCase(directory, iniName);
                if (file is null)
                    continue;

                byte[] bytes = File.ReadAllBytes(file);
                string text = DecodeIniBytes(bytes);
                foreach (string rawLine in text.Split('\n'))
                {
                    string line = rawLine.Trim().TrimStart('\uFEFF');
                    if (line.Length == 0 || line.StartsWith(';') || line.StartsWith('#') || line.StartsWith("//"))
                        continue;
                    if (!line.StartsWith("GameName", StringComparison.OrdinalIgnoreCase))
                        continue;
                    int eq = line.IndexOf('=');
                    if (eq <= 0)
                        continue;
                    string key = line[..eq].Trim();
                    if (!key.Equals("GameName", StringComparison.OrdinalIgnoreCase))
                        continue;
                    string val = line[(eq + 1)..].Trim().Trim('"');
                    if (!string.IsNullOrWhiteSpace(val))
                        return val;
                }
            }
        }
        catch
        {
        }
        return null;
    }

    private static string DecodeIniBytes(byte[] bytes)
    {
        // Try strict UTF-8 first; fall back to Shift-JIS (CP932), then GBK (CP936).
        try
        {
            return new UTF8Encoding(encoderShouldEmitUTF8Identifier: false, throwOnInvalidBytes: true).GetString(bytes);
        }
        catch (DecoderFallbackException)
        {
        }

        try
        {
            return Encoding.GetEncoding(932, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback).GetString(bytes);
        }
        catch
        {
        }

        try
        {
            return Encoding.GetEncoding(936).GetString(bytes);
        }
        catch
        {
            return Encoding.UTF8.GetString(bytes);
        }
    }

    public static string? FindCoverImage(string directory)
    {
        try
        {
            foreach (string file in Directory.EnumerateFiles(directory))
            {
                string name = Path.GetFileName(file);
                foreach (string candidate in CoverCandidates)
                {
                    if (name.Equals(candidate, StringComparison.OrdinalIgnoreCase))
                        return file;
                }
            }
        }
        catch
        {
        }
        return null;
    }

    public static string ResolveSaveDirectory(string gameDir, GameEngine engine)
    {
        // Preserve backwards compatibility with existing Windows PC save directories.
        string[] legacyCandidates = ["SaveData", "save", "Savedata", "SAVE"];
        foreach (string sub in legacyCandidates)
        {
            string candidate = Path.Combine(gameDir, sub);
            if (Directory.Exists(candidate))
                return candidate;
        }

        // If .asd, .sav, or .xpe files already exist in game root, keep using game root for PC save interop.
        try
        {
            foreach (string file in Directory.EnumerateFiles(gameDir))
            {
                if (file.EndsWith(".asd", StringComparison.OrdinalIgnoreCase) ||
                    file.EndsWith(".sav", StringComparison.OrdinalIgnoreCase) ||
                    file.EndsWith(".xpe", StringComparison.OrdinalIgnoreCase))
                {
                    return gameDir;
                }
            }
        }
        catch
        {
        }

        return engine == GameEngine.System4
            ? Path.Combine(gameDir, "SaveData")
            : Path.Combine(gameDir, "SaveData");
    }

    /// <summary>
    /// Copies legacy Windows PC xsystem35 saves ([a-z]sleep.asd in gameDir) into saveDir
    /// without overwriting any existing save file in saveDir.
    /// </summary>
    public static int MigrateLegacyXSystem35Saves(string gameDir, string saveDir)
    {
        if (!Directory.Exists(gameDir))
            return 0;

        string fullGame = Path.GetFullPath(gameDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        string fullSave = Path.GetFullPath(saveDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        if (string.Equals(fullGame, fullSave, StringComparison.OrdinalIgnoreCase))
            return 0;

        Directory.CreateDirectory(fullSave);
        int migrated = 0;

        foreach (string src in Directory.EnumerateFiles(fullGame))
        {
            string name = Path.GetFileName(src);
            if (name.Length != 10 || !char.IsAsciiLetter(name[0]) ||
                !name[1..].Equals("sleep.asd", StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }

            string lowerName = $"{char.ToLowerInvariant(name[0])}sleep.asd";
            if (FindFileIgnoreCase(fullSave, lowerName) is not null)
                continue;

            string dst = Path.Combine(fullSave, lowerName);
            string tmp = dst + $".mig-{Guid.NewGuid():N}";
            try
            {
                File.Copy(src, tmp, overwrite: true);
                File.Move(tmp, dst, overwrite: false);
                migrated++;
            }
            catch
            {
                if (File.Exists(tmp))
                {
                    try { File.Delete(tmp); } catch { }
                }
            }
        }

        return migrated;
    }

    public static bool IsReparsePoint(string path)
    {
        try
        {
            FileAttributes attrs = File.GetAttributes(path);
            return (attrs & FileAttributes.ReparsePoint) != 0;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>
    /// Recursively deletes a file or directory tree WITHOUT traversing NTFS junctions or symbolic links.
    /// Deleting a linked game removes only the junction/symlink and never touches the target directory.
    /// </summary>
    public static void SafeDeleteTree(string path)
    {
        if (string.IsNullOrWhiteSpace(path))
            return;

        string trimmed = path.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        FileAttributes attrs;
        try
        {
            attrs = File.GetAttributes(trimmed);
        }
        catch (FileNotFoundException)
        {
            return;
        }
        catch (DirectoryNotFoundException)
        {
            return;
        }

        bool isDir = (attrs & FileAttributes.Directory) != 0;
        bool isReparse = (attrs & FileAttributes.ReparsePoint) != 0;

        if (isReparse)
        {
            if (isDir)
                Directory.Delete(trimmed, recursive: false);
            else
                File.Delete(trimmed);
            return;
        }

        if (!isDir)
        {
            if ((attrs & FileAttributes.ReadOnly) != 0)
                File.SetAttributes(trimmed, attrs & ~FileAttributes.ReadOnly);
            File.Delete(trimmed);
            return;
        }

        foreach (string entry in Directory.EnumerateFileSystemEntries(trimmed))
            SafeDeleteTree(entry);

        if ((attrs & FileAttributes.ReadOnly) != 0)
            File.SetAttributes(trimmed, attrs & ~FileAttributes.ReadOnly);
        Directory.Delete(trimmed, recursive: false);
    }
}
