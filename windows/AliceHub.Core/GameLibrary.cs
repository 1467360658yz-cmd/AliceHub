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

    private static readonly HashSet<string> LooseSaveExtensions = new(StringComparer.OrdinalIgnoreCase)
    {
        ".asd", ".as2", ".sav", ".xpe", ".rsm", ".vsf", ".msgskip", ".msk",
    };

    private static readonly HashSet<string> System3KnownSaveDatNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "asleep.dat", "psleep.dat", "msgskip.dat", "keyfile.dat", "key0104.dat",
    };

    static GameLibrary()
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    }

    public static List<GameEntry> ScanGames(string dataRoot) => ScanGames(dataRoot, readOnly: false);

    // Reviewing old saves must not trigger a reinstall recovery or populate the icon cache.
    internal static List<GameEntry> ScanGames(string dataRoot, bool readOnly)
    {
        if (!readOnly)
            BinaryInstaller.RecoverInterruptedReinstalls(dataRoot);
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
                string detectedTitle = ReadGameTitle(full) ?? name;
                string? catalogGameId = GameCatalogMetadata.MatchCatalogGameId(full, detectedTitle, engine);
                GameSourceMetadata sourceMeta = GameInstanceIdentity.ReadSourceMetadata(full, isLinked);
                string instanceId = GameInstanceIdentity.ComputeInstanceId(full, dataRoot, isLinked);
                string saveIdentityKey = GameInstanceIdentity.ComputeSaveIdentityKey(full, dataRoot, engine, isLinked);
                string? coverPath = FindCoverImage(full);
                string? extractedIconPath = !readOnly && coverPath is null
                    ? PEResourceExtractor.ExtractBestIconFromGameDirectory(full, PortablePaths.GetCacheDirectory(dataRoot))
                    : null;
                string? selectedBootEntry = engine == GameEngine.System4
                    ? ReadPersistedSystem4LaunchEntry(full)
                    : null;
                (bool hasMod, string? modSummary) = ReadModMarkerSummary(full);

                results.Add(new GameEntry
                {
                    Id = name,
                    Title = detectedTitle,
                    FolderPath = full,
                    Engine = engine,
                    CoverPath = coverPath,
                    ExtractedIconPath = extractedIconPath,
                    SaveDirectory = ResolveSaveDirectory(full, engine, dataRoot),
                    IsLinked = isLinked,
                    LastModifiedUtc = Directory.GetLastWriteTimeUtc(full),
                    OnlineInstall = OnlineInstallMetadata.Read(full),
                    InstanceId = instanceId,
                    CatalogGameId = catalogGameId,
                    SourceKind = sourceMeta.SourceKind,
                    SaveIdentityKey = saveIdentityKey,
                    SelectedBootEntry = selectedBootEntry is not null ? Path.GetFileName(selectedBootEntry) : null,
                    HasInstalledMod = hasMod,
                    ModSummary = modSummary,
                });
            }
        }

        // Primary portable layout: <dataRoot>/games/<game>
        ScanDirectory(readOnly ? Path.Combine(dataRoot, "games") : PortablePaths.GetGamesDirectory(dataRoot), null);

        // Backwards-compatible C Hub / Switch / Linux layout: <dataRoot>/<engine>/games/<game>
        foreach ((string sub, GameEngine eng) in LegacyEngineLayouts)
            ScanDirectory(Path.Combine(dataRoot, sub, "games"), eng);

        results.Sort((a, b) => string.Compare(a.Title, b.Title, StringComparison.OrdinalIgnoreCase));
        return results;
    }

    /// <summary>
    /// Shared game-directory resolver used by detection, launch, metadata, and save resolution.
    /// If the directory itself contains recognized game files, returns it.
    /// Otherwise checks non-hidden child directories and returns the unique child with recognized
    /// game files (so sibling SaveData folders never break wrapped-game discovery).
    /// </summary>
    public static string ResolveEffectiveGameDirectory(string gameDir)
    {
        if (!Directory.Exists(gameDir))
            return gameDir;

        if (DetectEngineInSingleDir(gameDir) != GameEngine.Unknown)
            return gameDir;

        try
        {
            string? uniqueMatch = null;
            foreach (string sub in Directory.EnumerateDirectories(gameDir))
            {
                string subName = Path.GetFileName(sub);
                if (string.IsNullOrWhiteSpace(subName) || subName.StartsWith('.'))
                    continue;
                if (DetectEngineInSingleDir(sub) != GameEngine.Unknown)
                {
                    if (uniqueMatch is not null)
                        return gameDir; // Ambiguous: more than one child has game files.
                    uniqueMatch = sub;
                }
            }
            if (uniqueMatch is not null)
                return uniqueMatch;
        }
        catch
        {
        }

        return gameDir;
    }

    public static GameEngine DetectEngine(string directory)
    {
        if (!Directory.Exists(directory))
            return GameEngine.Unknown;

        string effectiveDir = ResolveEffectiveGameDirectory(directory);
        return DetectEngineInSingleDir(effectiveDir);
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
    /// Engine-aware loose save filename matcher (aligned with ios/App/SaveManager.swift).
    /// Recognizes System 3 .DAT checkpoints (ASLEEP_A.DAT, PSLEEP.DAT, etc.) while excluding scenario disks.
    /// </summary>
    public static bool IsLooseSaveFileName(string fileName, GameEngine engine = GameEngine.Unknown)
    {
        if (string.IsNullOrWhiteSpace(fileName))
            return false;

        string ext = Path.GetExtension(fileName);
        if (LooseSaveExtensions.Contains(ext))
            return true;

        if (!ext.Equals(".dat", StringComparison.OrdinalIgnoreCase))
            return false;

        if (IsSystem3DiskName(fileName))
            return false;

        if (System3KnownSaveDatNames.Contains(fileName))
            return true;

        // ASLEEP_[A-Z].DAT
        if (fileName.Length == 12 &&
            fileName.StartsWith("asleep_", StringComparison.OrdinalIgnoreCase) &&
            char.IsAsciiLetter(fileName[7]))
        {
            return true;
        }

        return false;
    }

    /// <summary>
    /// Validates whether a relative archive entry path may be written when restoring directly
    /// into a game's installation root (prevents third-party save ZIPs from overwriting game files).
    /// </summary>
    public static bool IsAllowedRootSaveRestorePath(string normalizedRelPath, GameEngine engine)
    {
        if (string.IsNullOrWhiteSpace(normalizedRelPath))
            return false;
        // Root saves are flat files in the game root; disallow overwriting nested game assets.
        if (normalizedRelPath.Contains('/') || normalizedRelPath.Contains('\\'))
            return false;
        return IsLooseSaveFileName(normalizedRelPath, engine);
    }

    /// <summary>
    /// Reads the native C Hub persisted launch entry (.alicehub-launch-entry or .bak),
    /// returning the validated full path inside effectiveDir if it points to an existing .ini/.chs/.ain.
    /// </summary>
    public static string? ReadPersistedSystem4LaunchEntry(string directory)
    {
        string effectiveDir = ResolveEffectiveGameDirectory(directory);
        string[] candidates = [".alicehub-launch-entry", ".alicehub-launch-entry.bak"];
        foreach (string metaName in candidates)
        {
            string metaPath = Path.Combine(effectiveDir, metaName);
            if (!File.Exists(metaPath))
                continue;
            try
            {
                string raw = File.ReadAllText(metaPath, Encoding.UTF8);
                string? firstLine = raw.Split('\n').FirstOrDefault()?.Trim();
                if (string.IsNullOrWhiteSpace(firstLine))
                    return null;
                if (firstLine.Contains('/') || firstLine.Contains('\\') || firstLine.Contains(':') ||
                    firstLine.Contains('\0') || firstLine == "." || firstLine == "..")
                {
                    return null;
                }
                string? resolved = FindFileIgnoreCase(effectiveDir, firstLine);
                if (resolved is null)
                    return null;
                string ext = Path.GetExtension(resolved);
                if (ext.Equals(".ain", StringComparison.OrdinalIgnoreCase))
                    return resolved;
                if (ext.Equals(".ini", StringComparison.OrdinalIgnoreCase) ||
                    ext.Equals(".chs", StringComparison.OrdinalIgnoreCase))
                {
                    // Ignore stale mod INIs whose configured CodeName script was removed.
                    string? codeName = ReadIniKey(resolved, "CodeName");
                    if (!string.IsNullOrWhiteSpace(codeName))
                    {
                        string relCode = codeName.Replace('\\', '/').Trim().TrimStart('/');
                        if (!string.IsNullOrWhiteSpace(relCode) && FindRelativeFileIgnoreCase(effectiveDir, relCode) is null)
                            return null;
                    }
                    return resolved;
                }
                return null;
            }
            catch
            {
                return null;
            }
        }
        return null;
    }

    /// <summary>
    /// Selects the active System 4 INI file matching xsystem4/src/system4.c config_init_with_dir
    /// and cmake/switch/hub/model.c persisted .alicehub-launch-entry:
    /// honors persisted launch entry first, then prefers AliceStart.CHS (+ CHS.TBL) and
    /// AliceStart2.ini (+ haru_c.ain) for Chinese patches.
    /// </summary>
    public static string? SelectSystem4Ini(string directory)
    {
        string effectiveDir = ResolveEffectiveGameDirectory(directory);

        string? persisted = ReadPersistedSystem4LaunchEntry(effectiveDir);
        if (persisted is not null)
        {
            string ext = Path.GetExtension(persisted);
            // A directly selected .ain script has no INI (uses the plain game save key).
            if (ext.Equals(".ain", StringComparison.OrdinalIgnoreCase))
                return null;
            if (ext.Equals(".ini", StringComparison.OrdinalIgnoreCase) ||
                ext.Equals(".chs", StringComparison.OrdinalIgnoreCase))
            {
                return persisted;
            }
        }

        string? chsIni = FindFileIgnoreCase(effectiveDir, "AliceStart.CHS");
        if (chsIni is not null && FindFileIgnoreCase(effectiveDir, "CHS.TBL") is not null)
            return chsIni;

        string? altIni = FindFileIgnoreCase(effectiveDir, "AliceStart2.ini");
        if (altIni is not null && FindFileIgnoreCase(effectiveDir, "haru_c.ain") is not null)
            return altIni;

        foreach (string iniName in System4IniNames)
        {
            string? found = FindFileIgnoreCase(effectiveDir, iniName);
            if (found is not null)
                return found;
        }

        return null;
    }

    public static IReadOnlyList<string> DiscoverConfiguredSaveFolders(string directory) =>
        DiscoverConfiguredSaveFolders(directory, strict: false);

    internal static IReadOnlyList<string> DiscoverConfiguredSaveFolders(string directory, bool strict)
    {
        var results = new List<string>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        string effectiveDir = ResolveEffectiveGameDirectory(directory);
        if (!strict && !Directory.Exists(effectiveDir))
            return results;
        try
        {
            foreach (string file in Directory.EnumerateFiles(effectiveDir))
            {
                string ext = Path.GetExtension(file);
                if (!ext.Equals(".ini", StringComparison.OrdinalIgnoreCase) &&
                    !ext.Equals(".chs", StringComparison.OrdinalIgnoreCase))
                {
                    continue;
                }
                string? folder = ReadIniKey(file, "SaveFolder", strict);
                string? full = TryResolveConfiguredSaveFolder(effectiveDir, folder);
                if (full is not null &&
                    !string.Equals(full.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
                        effectiveDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
                        StringComparison.OrdinalIgnoreCase) &&
                    (strict ? BinaryInstaller.ExistingDirectory(full) : Directory.Exists(full)) &&
                    seen.Add(full))
                {
                    results.Add(full);
                }
            }
        }
        catch when (!strict)
        {
        }
        return results;
    }

    public static string? ReadSystem4SaveFolder(string directory)
    {
        string? iniPath = SelectSystem4Ini(directory);
        if (iniPath is null)
            return null;
        return ReadIniKey(iniPath, "SaveFolder");
    }

    /// <summary>
    /// Resolves the actual engine target path (directory or standalone .ain) for launching a game.
    /// For System 4 games with any recognized INI, returns the directory so xsystem4 runs
    /// config_init_with_dir() and selects Chinese patch launchers automatically.
    /// </summary>
    public static bool ValidateEngineTarget(GameEngine engine, string gameDir, out string resolvedTarget)
    {
        resolvedTarget = gameDir;
        if (!Directory.Exists(gameDir))
            return false;

        string effectiveDir = ResolveEffectiveGameDirectory(gameDir);

        if (engine == GameEngine.System4)
        {
            string? persisted = ReadPersistedSystem4LaunchEntry(effectiveDir);
            if (persisted is not null)
            {
                resolvedTarget = persisted;
                return true;
            }
            if (SelectSystem4Ini(effectiveDir) is not null)
            {
                resolvedTarget = effectiveDir;
                return true;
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
        string effectiveDir = ResolveEffectiveGameDirectory(gameDir);
        string? gr = FindFileIgnoreCase(effectiveDir, "xsystem35.gr");
        return gr is not null ? Path.GetFileName(gr) : null;
    }

    public static string? FindRelativeFileIgnoreCase(string rootDir, string relativePath)
    {
        if (string.IsNullOrWhiteSpace(relativePath) || relativePath.Contains('\0') || relativePath.Contains(':'))
            return null;
        string[] segments = relativePath.Replace('\\', '/').Split('/', StringSplitOptions.RemoveEmptyEntries);
        if (segments.Length == 0)
            return null;
        string current = rootDir;
        for (int i = 0; i < segments.Length; i++)
        {
            string seg = segments[i];
            if (seg == ".")
                continue;
            if (seg == "..")
                return null;
            bool isLast = i == segments.Length - 1;
            if (isLast)
                return FindFileIgnoreCase(current, seg);
            string? nextDir = null;
            try
            {
                foreach (string d in Directory.EnumerateDirectories(current))
                {
                    if (Path.GetFileName(d).Equals(seg, StringComparison.OrdinalIgnoreCase))
                    {
                        nextDir = d;
                        break;
                    }
                }
            }
            catch
            {
                return null;
            }
            if (nextDir is null)
                return null;
            current = nextDir;
        }
        return null;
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
            string effectiveDir = ResolveEffectiveGameDirectory(directory);
            string? activeIni = SelectSystem4Ini(effectiveDir);
            if (activeIni is not null)
            {
                string? title = ReadIniKey(activeIni, "GameName");
                if (!string.IsNullOrWhiteSpace(title))
                    return title;
            }

            foreach (string iniName in System4IniNames)
            {
                string? file = FindFileIgnoreCase(effectiveDir, iniName);
                if (file is null || string.Equals(file, activeIni, StringComparison.OrdinalIgnoreCase))
                    continue;
                string? title = ReadIniKey(file, "GameName");
                if (!string.IsNullOrWhiteSpace(title))
                    return title;
            }
        }
        catch
        {
        }
        return null;
    }

    internal static string? ResolveSystem4AinForSave(string gameDirectory)
    {
        if (!ValidateEngineTarget(GameEngine.System4, gameDirectory, out string launch))
            return null;
        if (File.Exists(launch) && Path.GetExtension(launch).Equals(".ain", StringComparison.OrdinalIgnoreCase))
            return launch;
        string effective = ResolveEffectiveGameDirectory(gameDirectory);
        string? ini = File.Exists(launch) ? launch : SelectSystem4Ini(effective);
        string? codeName = ini is null ? null : ReadIniKey(ini, "CodeName");
        if (!string.IsNullOrWhiteSpace(codeName))
            return FindRelativeFileIgnoreCase(effective, codeName.Replace('\\', '/'));
        var candidates = Directory.EnumerateFiles(effective, "*.ain").ToArray();
        return candidates.Length == 1 ? candidates[0] : null;
    }

    private static string? ReadIniKey(string iniPath, string targetKey, bool strict = false)
    {
        try
        {
            byte[] bytes = File.ReadAllBytes(iniPath);
            string text = DecodeIniBytes(bytes);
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
                    int closeQuote = val.IndexOf('"', 1);
                    val = closeQuote > 0 ? val[1..closeQuote].Trim() : val.Trim('"').Trim();
                }
                else
                {
                    // System 4 ini_lexer.l strips ';' and '//' inline comments, but preserves embedded '#'.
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
        catch when (!strict)
        {
        }
        return null;
    }

    private static string DecodeIniBytes(byte[] bytes)
    {
        // Try strict UTF-8 first; fall back to Shift-JIS (CP932), preferring GBK (CP936)
        // when CP932 produces halfwidth-katakana mojibake that decodes cleanly as GBK CJK.
        try
        {
            return new UTF8Encoding(encoderShouldEmitUTF8Identifier: false, throwOnInvalidBytes: true).GetString(bytes);
        }
        catch (DecoderFallbackException)
        {
        }

        string? sjis = null;
        try
        {
            sjis = Encoding.GetEncoding(932, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback).GetString(bytes);
        }
        catch
        {
        }

        if (sjis is not null)
        {
            if (CountHalfwidthKatakana(sjis) < 3)
                return sjis;

            try
            {
                string gbk = Encoding.GetEncoding(936, EncoderFallback.ExceptionFallback, DecoderFallback.ExceptionFallback).GetString(bytes);
                if (CountHalfwidthKatakana(gbk) == 0 && CountCjkIdeographs(gbk) >= 2)
                    return gbk;
            }
            catch
            {
            }

            return sjis;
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

    private static int CountHalfwidthKatakana(string text)
    {
        int count = 0;
        foreach (char c in text)
        {
            if (c is >= '\uFF61' and <= '\uFF9F')
                count++;
        }
        return count;
    }

    private static int CountCjkIdeographs(string text)
    {
        int count = 0;
        foreach (char c in text)
        {
            if (c is >= '\u4E00' and <= '\u9FFF')
                count++;
        }
        return count;
    }

    public static string? FindCoverImage(string directory)
    {
        string effectiveDir = ResolveEffectiveGameDirectory(directory);
        string? cover = FindCoverImageInSingleDir(effectiveDir);
        if (cover is not null)
            return cover;
        if (!string.Equals(effectiveDir, directory, StringComparison.OrdinalIgnoreCase))
            return FindCoverImageInSingleDir(directory);
        return null;
    }

    private static string? FindCoverImageInSingleDir(string directory)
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

    /// <summary>
    /// Computes the native C Hub save directory (&lt;dataRoot&gt;/&lt;engine&gt;/saves/&lt;saveKey&gt;),
    /// matching hub_system4_save_key() in cmake/switch/hub/model.c.
    /// </summary>
    public static string ResolveLegacyHubSaveDirectory(string dataRoot, string gameName, GameEngine engine, string effectiveDir)
    {
        string engineId = engine switch
        {
            GameEngine.System4 => "xsystem4",
            GameEngine.System35 => "xsystem35",
            GameEngine.System3 => "system3",
            _ => "xsystem4",
        };

        string saveKey = gameName;
        if (engine == GameEngine.System4)
        {
            string? configured = ReadSystem4SaveFolder(effectiveDir);
            if (!string.IsNullOrWhiteSpace(configured))
            {
                if (configured.Equals("SaveDataDSR", StringComparison.OrdinalIgnoreCase))
                {
                    saveKey = $"{gameName}__SaveDataDSR";
                }
                else if (!configured.Equals("SaveData", StringComparison.OrdinalIgnoreCase))
                {
                    ulong hash = 14695981039346656037UL;
                    foreach (byte b in Encoding.UTF8.GetBytes(configured))
                        hash = (hash ^ b) * 1099511628211UL;
                    saveKey = Path.Combine(".launch-entries", gameName, hash.ToString("x16"));
                }
            }
        }

        return Path.GetFullPath(Path.Combine(dataRoot, engineId, "saves", saveKey));
    }

    private static bool IsUnderLegacyEngineGamesDir(string gameDir, string dataRoot, out string gameName)
    {
        gameName = Path.GetFileName(gameDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
        string fullGame = Path.GetFullPath(gameDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        foreach ((string sub, _) in LegacyEngineLayouts)
        {
            string legacyParent = Path.GetFullPath(Path.Combine(dataRoot, sub, "games"))
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            string? parent = Path.GetDirectoryName(fullGame)?.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            if (string.Equals(parent, legacyParent, StringComparison.OrdinalIgnoreCase))
                return true;
        }
        return false;
    }

    private static bool DirectoryContainsSaveFiles(string dir, GameEngine engine)
    {
        if (!Directory.Exists(dir))
            return false;
        try
        {
            foreach (string file in Directory.EnumerateFiles(dir))
            {
                if (IsLooseSaveFileName(Path.GetFileName(file), engine))
                    return true;
            }
        }
        catch
        {
        }
        return false;
    }

    private static string? TryResolveConfiguredSaveFolder(string effectiveDir, string? configured)
    {
        if (string.IsNullOrWhiteSpace(configured))
            return null;

        string normalized = configured.Replace('\\', '/').Trim();
        if (normalized.Length == 0 || normalized.StartsWith('/') || normalized.Contains('\0'))
            return null;

        // Allow safe relative SaveFolder values inside effectiveDir (e.g. "SaveDataCN", "SaveDataDSR").
        if (Path.IsPathRooted(normalized) || normalized.Contains(':'))
            return null;

        string fullRoot = Path.GetFullPath(effectiveDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;
        string candidate = Path.GetFullPath(Path.Combine(effectiveDir, normalized));
        if (!candidate.StartsWith(fullRoot, StringComparison.OrdinalIgnoreCase))
            return null;

        return candidate;
    }

    public static string ResolveSaveDirectory(string gameDir, GameEngine engine, string? dataRoot = null)
    {
        if (!string.IsNullOrWhiteSpace(dataRoot) && IsReparsePoint(gameDir))
            return LinkedFolders.SavePath(dataRoot, gameDir);

        string effectiveDir = ResolveEffectiveGameDirectory(gameDir);

        // 1. Legacy C Hub / Switch / Linux layout: <dataRoot>/<engine>/games/<name> -> <dataRoot>/<engine>/saves/<key>
        if (!string.IsNullOrWhiteSpace(dataRoot))
        {
            if (IsUnderLegacyEngineGamesDir(gameDir, dataRoot, out string legacyName))
                return ResolveLegacyHubSaveDirectory(dataRoot, legacyName, engine, effectiveDir);

            // Reuse orphaned legacy saves only when the legacy game installation itself is absent,
            // so two separate installations with the same folder name never share/clobber each other's saves.
            string name = Path.GetFileName(gameDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar));
            if (!string.IsNullOrWhiteSpace(name))
            {
                string engineId = engine switch
                {
                    GameEngine.System4 => "xsystem4",
                    GameEngine.System35 => "xsystem35",
                    GameEngine.System3 => "system3",
                    _ => "xsystem4",
                };
                string legacyGamePath = Path.Combine(dataRoot, engineId, "games", name);
                if (!Directory.Exists(legacyGamePath))
                {
                    string legacyCandidate = ResolveLegacyHubSaveDirectory(dataRoot, name, engine, effectiveDir);
                    if (Directory.Exists(legacyCandidate) && Directory.EnumerateFileSystemEntries(legacyCandidate).Any())
                        return legacyCandidate;
                }
            }
        }

        // 2. System 4 INI-configured SaveFolder (e.g., SaveDataCN, SaveDataDSR) takes precedence over generic fallback.
        if (engine == GameEngine.System4)
        {
            string? configuredName = ReadSystem4SaveFolder(effectiveDir);
            string? configuredPath = TryResolveConfiguredSaveFolder(effectiveDir, configuredName);
            if (configuredPath is not null &&
                !string.Equals(configuredName?.Trim(), "SaveData", StringComparison.OrdinalIgnoreCase))
            {
                return configuredPath;
            }
        }

        // 3. Preserve backwards compatibility with existing Windows PC save directories.
        string[] legacyCandidates = ["SaveData", "save", "Savedata", "SAVE"];
        foreach (string sub in legacyCandidates)
        {
            string candidate = Path.Combine(effectiveDir, sub);
            if (Directory.Exists(candidate))
                return candidate;
        }

        // If the game is wrapped and already has saves in the wrapper root, preserve them.
        bool isWrapped = !string.Equals(
            Path.GetFullPath(effectiveDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
            Path.GetFullPath(gameDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
            StringComparison.OrdinalIgnoreCase);
        if (isWrapped)
        {
            foreach (string sub in legacyCandidates)
            {
                string wrapperCandidate = Path.Combine(gameDir, sub);
                if (Directory.Exists(wrapperCandidate))
                    return wrapperCandidate;
            }
        }

        // 4. If loose save files (including System 3 ASLEEP_A.DAT / PSLEEP.DAT) exist in game root, use it.
        if (DirectoryContainsSaveFiles(effectiveDir, engine))
            return effectiveDir;
        if (isWrapped && DirectoryContainsSaveFiles(gameDir, engine))
            return gameDir;

        return Path.Combine(effectiveDir, "SaveData");
    }

    /// <summary>
    /// Copies legacy Windows PC xsystem35 saves ([a-z]sleep.asd in gameDir) into saveDir
    /// without overwriting any existing save file in saveDir.
    /// </summary>
    public static int MigrateLegacyXSystem35Saves(string gameDir, string saveDir)
    {
        string effectiveDir = ResolveEffectiveGameDirectory(gameDir);
        if (!Directory.Exists(effectiveDir))
            return 0;

        string fullGame = Path.GetFullPath(effectiveDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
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

    /// <summary>
    /// Safely uninstalls a game instance while holding the shared mutation lock so running games
    /// or concurrent save/MOD operations cannot be corrupted. For linked games, removes only the
    /// junction/symlink and never touches the external target directory.
    /// </summary>
    public static void UninstallGame(GameEntry game, IRunningGameTracker? tracker = null)
    {
        ArgumentNullException.ThrowIfNull(game);
        IRunningGameTracker effectiveTracker = tracker ?? RunningGameTracker.Shared;
        using IDisposable guard = effectiveTracker.AcquireMutationLock(
            game.InstanceId,
            game.FolderPath,
            game.SaveDirectory,
            operation: "uninstall");

        SafeDeleteTree(game.FolderPath);
    }

    /// <summary>
    /// Opens the game installation directory in Windows File Explorer.
    /// </summary>
    public static bool OpenInstallDirectory(string folderPath)
    {
        if (string.IsNullOrWhiteSpace(folderPath) || !Directory.Exists(folderPath))
            return false;

        try
        {
            string full = Path.GetFullPath(folderPath);
            using var proc = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
            {
                FileName = "explorer.exe",
                Arguments = $"\"{full}\"",
                UseShellExecute = true,
            });
            return proc is not null;
        }
        catch
        {
            return false;
        }
    }

    private static (bool HasMod, string? Summary) ReadModMarkerSummary(string folderPath)
    {
        string effectiveDir = ResolveEffectiveGameDirectory(folderPath);
        string[] overlayFiles =
        [
            Path.Combine(effectiveDir, ".alicehub-overlays", "mod.json"),
            Path.Combine(folderPath, ".alicehub-overlays", "mod.json"),
        ];

        foreach (string path in overlayFiles)
        {
            string? overlayDir = Path.GetDirectoryName(path);
            if (overlayDir is not null && IsReparsePoint(overlayDir))
                continue;
            if (!File.Exists(path) || IsReparsePoint(path))
                continue;
            try
            {
                using var doc = System.Text.Json.JsonDocument.Parse(File.ReadAllText(path, Encoding.UTF8));
                var root = doc.RootElement;
                if (root.ValueKind != System.Text.Json.JsonValueKind.Object)
                    continue;
                if (TryGetJsonPropertyIgnoreCase(root, "Version", out var versionElement))
                {
                    if (versionElement.ValueKind == System.Text.Json.JsonValueKind.Object)
                    {
                        string? ver = TryGetJsonStringIgnoreCase(versionElement, "Version");
                        string? group = TryGetJsonStringIgnoreCase(versionElement, "Group");
                        return (true, FormatOverlaySummary(group, ver));
                    }
                    if (versionElement.ValueKind == System.Text.Json.JsonValueKind.String)
                    {
                        string? ver = versionElement.GetString();
                        return (true, string.IsNullOrWhiteSpace(ver) ? "MOD" : ver.Trim());
                    }
                }
            }
            catch
            {
            }
        }

        string[] candidateFiles =
        [
            Path.Combine(effectiveDir, ".alicehub-mod-state.json"),
            Path.Combine(folderPath, ".alicehub-mod-state.json"),
            Path.Combine(effectiveDir, ".alicehub-installed-mod.json"),
            Path.Combine(folderPath, ".alicehub-installed-mod.json"),
            Path.Combine(effectiveDir, ".alicehub_mod.json"),
            Path.Combine(folderPath, ".alicehub_mod.json"),
        ];

        foreach (string path in candidateFiles)
        {
            if (!File.Exists(path))
                continue;
            try
            {
                using var doc = System.Text.Json.JsonDocument.Parse(File.ReadAllText(path, Encoding.UTF8));
                var root = doc.RootElement;
                if (root.ValueKind != System.Text.Json.JsonValueKind.Object)
                    continue;
                string? name = null;
                if (root.TryGetProperty("modName", out var mn) && mn.ValueKind == System.Text.Json.JsonValueKind.String)
                    name = mn.GetString();
                else if (root.TryGetProperty("name", out var n) && n.ValueKind == System.Text.Json.JsonValueKind.String)
                    name = n.GetString();
                else if (root.TryGetProperty("modId", out var mid) && mid.ValueKind == System.Text.Json.JsonValueKind.String)
                    name = mid.GetString();
                else if (root.TryGetProperty("id", out var id) && id.ValueKind == System.Text.Json.JsonValueKind.String)
                    name = id.GetString();
                return (true, string.IsNullOrWhiteSpace(name) ? "MOD" : name.Trim());
            }
            catch
            {
            }
        }
        return (false, null);
    }

    private static bool TryGetJsonPropertyIgnoreCase(System.Text.Json.JsonElement obj, string propertyName, out System.Text.Json.JsonElement value)
    {
        if (obj.TryGetProperty(propertyName, out value))
            return true;
        foreach (var prop in obj.EnumerateObject())
        {
            if (prop.Name.Equals(propertyName, StringComparison.OrdinalIgnoreCase))
            {
                value = prop.Value;
                return true;
            }
        }
        value = default;
        return false;
    }

    private static string? TryGetJsonStringIgnoreCase(System.Text.Json.JsonElement obj, string propertyName) =>
        TryGetJsonPropertyIgnoreCase(obj, propertyName, out var value) && value.ValueKind == System.Text.Json.JsonValueKind.String
            ? value.GetString()
            : null;

    private static string FormatOverlaySummary(string? group, string? version)
    {
        string g = group?.Trim() ?? string.Empty;
        string v = version?.Trim() ?? string.Empty;
        if (g.Length > 0 && v.Length > 0 && !g.Equals(v, StringComparison.OrdinalIgnoreCase))
            return $"{g} · {v}";
        if (v.Length > 0)
            return v;
        if (g.Length > 0)
            return g;
        return "MOD";
    }
}
