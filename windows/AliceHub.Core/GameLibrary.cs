namespace AliceHub.Core;

public static class GameLibrary
{
    private static readonly string[] CoverCandidates =
    [
        "cover.png", "cover.jpg", "cover.jpeg", "cover.webp", "cover.bmp",
        "icon.png", "icon.jpg", "folder.jpg",
    ];

    public static List<GameEntry> ScanGames(string dataRoot)
    {
        string gamesDir = PortablePaths.GetGamesDirectory(dataRoot);
        var results = new List<GameEntry>();
        if (!Directory.Exists(gamesDir))
            return results;

        foreach (string dir in Directory.EnumerateDirectories(gamesDir))
        {
            string name = Path.GetFileName(dir);
            if (string.IsNullOrWhiteSpace(name) || name.StartsWith('.'))
                continue;

            GameEngine engine = DetectEngine(dir);
            if (engine == GameEngine.Unknown)
                continue;

            bool isLinked = IsReparsePoint(dir);
            results.Add(new GameEntry
            {
                Id = name,
                Title = ReadGameTitle(dir) ?? name,
                FolderPath = dir,
                Engine = engine,
                CoverPath = FindCoverImage(dir),
                SaveDirectory = ResolveSaveDirectory(dir, engine),
                IsLinked = isLinked,
                LastModifiedUtc = Directory.GetLastWriteTimeUtc(dir),
            });
        }

        results.Sort((a, b) => string.Compare(a.Title, b.Title, StringComparison.OrdinalIgnoreCase));
        return results;
    }

    public static GameEngine DetectEngine(string directory)
    {
        if (!Directory.Exists(directory))
            return GameEngine.Unknown;

        try
        {
            bool hasSystem4 = false;
            bool hasSystem35 = false;
            bool hasSystem3 = false;

            foreach (string file in Directory.EnumerateFiles(directory))
            {
                string name = Path.GetFileName(file);
                if (name.Equals("AliceStart.ini", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals("System40.ini", StringComparison.OrdinalIgnoreCase) ||
                    name.EndsWith(".ain", StringComparison.OrdinalIgnoreCase))
                {
                    hasSystem4 = true;
                }
                else if (name.EndsWith("sa.ald", StringComparison.OrdinalIgnoreCase) ||
                         name.EndsWith(".ald", StringComparison.OrdinalIgnoreCase) ||
                         name.Equals("xsystem35.gr", StringComparison.OrdinalIgnoreCase))
                {
                    hasSystem35 = true;
                }
                else if (name.Equals("adisk.dat", StringComparison.OrdinalIgnoreCase) ||
                         name.Equals("ag00.dat", StringComparison.OrdinalIgnoreCase) ||
                         name.EndsWith("sa.dat", StringComparison.OrdinalIgnoreCase))
                {
                    hasSystem3 = true;
                }
            }

            if (hasSystem4) return GameEngine.System4;
            if (hasSystem35) return GameEngine.System35;
            if (hasSystem3) return GameEngine.System3;
        }
        catch
        {
            // Ignore unreadable directories during scan.
        }
        return GameEngine.Unknown;
    }

    public static string? ReadGameTitle(string directory)
    {
        try
        {
            foreach (string file in Directory.EnumerateFiles(directory))
            {
                string name = Path.GetFileName(file);
                if (!name.Equals("AliceStart.ini", StringComparison.OrdinalIgnoreCase) &&
                    !name.Equals("System40.ini", StringComparison.OrdinalIgnoreCase))
                    continue;

                foreach (string rawLine in File.ReadLines(file))
                {
                    string line = rawLine.Trim();
                    if (!line.StartsWith("GameName", StringComparison.OrdinalIgnoreCase))
                        continue;
                    int eq = line.IndexOf('=');
                    if (eq <= 0)
                        continue;
                    string val = line[(eq + 1)..].Trim().Trim('"');
                    if (!string.IsNullOrWhiteSpace(val))
                        return val;
                }
            }
        }
        catch
        {
            // Fall back to folder name.
        }
        return null;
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

        // If .asd or .sav files already exist in game root, keep using game root for PC save interop.
        try
        {
            foreach (string file in Directory.EnumerateFiles(gameDir))
            {
                if (file.EndsWith(".asd", StringComparison.OrdinalIgnoreCase) ||
                    file.EndsWith(".sav", StringComparison.OrdinalIgnoreCase))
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
            : gameDir;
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
