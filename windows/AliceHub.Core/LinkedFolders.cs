namespace AliceHub.Core;

public sealed record LinkedFolder(string Path, string Target, bool IsAvailable);

public static class LinkedFolders
{
    internal static string SavePath(string dataRoot, string link)
        => Path.Combine(dataRoot, "linked-saves", LibraryRelativePath(dataRoot, link));

    private static string LibraryRelativePath(string dataRoot, string path)
    {
        string relative = Path.GetRelativePath(dataRoot, path);
        if (Path.IsPathRooted(relative) || relative == ".." || relative.StartsWith(".." + Path.DirectorySeparatorChar))
            throw new ArgumentException("Linked game path is outside the game library.", nameof(path));
        return relative;
    }

    private static string TargetRecordPath(string dataRoot, string path) =>
        Path.Combine(dataRoot, "linked-saves", ".link-targets", LibraryRelativePath(dataRoot, path));

    internal static string? FindRemovedLink(string dataRoot, string gamesDir, string target)
    {
        string records = TargetRecordPath(dataRoot, gamesDir);
        SaveManager.CheckLinks(records);
        if (!Directory.Exists(records))
            return null;

        foreach (FileInfo record in new DirectoryInfo(records).EnumerateFiles("*.txt")
                     .OrderBy(file => file.Name.Length).ThenBy(file => file.Name, StringComparer.OrdinalIgnoreCase))
        {
            string candidate = Path.Combine(gamesDir, Path.GetFileNameWithoutExtension(record.Name));
            if ((record.Attributes & FileAttributes.ReparsePoint) == 0 &&
                !Path.Exists(candidate) && !GameLibrary.IsReparsePoint(candidate) &&
                string.Equals(File.ReadAllText(record.FullName), target, StringComparison.OrdinalIgnoreCase))
                return candidate;
        }
        return null;
    }

    public static IReadOnlyList<LinkedFolder> List(string dataRoot)
    {
        var roots = new[] { Path.Combine(dataRoot, "games"), Path.Combine(dataRoot, "xsystem4", "games"),
            Path.Combine(dataRoot, "xsystem35", "games"), Path.Combine(dataRoot, "system3", "games") };
        var links = new List<LinkedFolder>();
        foreach (string root in roots.Where(Directory.Exists))
        {
            foreach (var entry in new DirectoryInfo(root).EnumerateDirectories())
            {
                if (entry.Name.StartsWith('.')) continue;
                if (entry.LinkTarget is null) continue;
                if (entry.ResolveLinkTarget(returnFinalTarget: false) is { } target)
                {
                    string path = NormalizeTarget(target.FullName);
                    links.Add(new LinkedFolder(entry.FullName, path, Directory.Exists(path)));
                }
            }
        }
        return links.OrderBy(link => link.Path, StringComparer.OrdinalIgnoreCase).ToArray();
    }

    public static void Repair(string dataRoot, string linkPath, string newTarget)
    {
        LinkedFolder link = RequireLink(dataRoot, linkPath);
        string instanceId = GameInstanceIdentity.ComputeInstanceId(link.Path, dataRoot, isLinked: true);
        using IDisposable guard = RunningGameTracker.Shared.AcquireMutationLock(instanceId, link.Path, SavePath(dataRoot, link.Path), "relink");
        string target = ValidateTarget(dataRoot, newTarget);
        if (link.Target.Equals(target, StringComparison.OrdinalIgnoreCase)) return;

        string parent = Path.GetDirectoryName(link.Path)!;
        string pending = Path.Combine(parent, $".link-new-{Guid.NewGuid():N}");
        string previous = Path.Combine(parent, $".link-old-{Guid.NewGuid():N}");
        GameImporter.CreateDirectoryJunction(pending, target);
        try
        {
            Directory.Move(link.Path, previous);
            try { Directory.Move(pending, link.Path); }
            catch
            {
                Directory.Move(previous, link.Path);
                throw;
            }
            Directory.Delete(previous, recursive: false);
        }
        finally
        {
            if (GameLibrary.IsReparsePoint(pending))
                Directory.Delete(pending, recursive: false);
        }
    }

    public static void Unlink(string dataRoot, string linkPath)
    {
        LinkedFolder link = RequireLink(dataRoot, linkPath);
        string instanceId = GameInstanceIdentity.ComputeInstanceId(link.Path, dataRoot, isLinked: true);
        using IDisposable guard = RunningGameTracker.Shared.AcquireMutationLock(instanceId, link.Path, SavePath(dataRoot, link.Path), "unlink");
        string save = SavePath(dataRoot, link.Path);
        string record = TargetRecordPath(dataRoot, link.Path) + ".txt";
        SaveManager.CheckLinks(save);
        SaveManager.CheckLinks(record);
        Directory.CreateDirectory(save);
        Directory.CreateDirectory(Path.GetDirectoryName(record)!);
        File.WriteAllText(record, link.Target);
        Directory.Delete(link.Path, recursive: false);
    }

    private static LinkedFolder RequireLink(string dataRoot, string path) =>
        List(dataRoot).FirstOrDefault(link => string.Equals(link.Path, path, StringComparison.OrdinalIgnoreCase))
        ?? throw new IOException("The linked folder no longer exists. Refresh the linked folders list.");

    internal static string ValidateTarget(string dataRoot, string target)
    {
        string full = NormalizeTarget(Path.GetFullPath(target));
        if (Directory.Exists(full) && new DirectoryInfo(full).ResolveLinkTarget(returnFinalTarget: true) is { } actual)
            full = NormalizeTarget(actual.FullName);
        string gamesDir = Path.GetFullPath(PortablePaths.GetGamesDirectory(dataRoot));
        if (gamesDir.Equals(full, StringComparison.OrdinalIgnoreCase) ||
            gamesDir.StartsWith(Path.EndsInDirectorySeparator(full) ? full : full + Path.DirectorySeparatorChar,
                StringComparison.OrdinalIgnoreCase))
            throw new IOException("Cannot link the library folder or a parent folder.");
        if (GameLibrary.DetectEngine(full) == GameEngine.Unknown)
            throw new InvalidDataException("No supported AliceSoft game files were found in the linked folder.");
        return full;
    }

    private static string NormalizeTarget(string path)
    {
        if (path.StartsWith(@"\\?\UNC\", StringComparison.OrdinalIgnoreCase))
            path = @"\\" + path[8..];
        else if (path.StartsWith(@"\\?\", StringComparison.Ordinal) && path.Length > 5 && path[5] == ':')
            path = path[4..];
        return Path.TrimEndingDirectorySeparator(path);
    }

    internal static void InitializeSaves(string dataRoot, string link, string source, GameEngine engine)
    {
        string save = SavePath(dataRoot, link);
        if (Directory.Exists(save)) return;
        string effective = GameLibrary.ResolveEffectiveGameDirectory(source);
        string legacy = GameLibrary.ResolveSaveDirectory(source, engine);
        string stage = Path.Combine(PortablePaths.GetStagingDirectory(dataRoot), $"link-saves-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stage);
        try
        {
            if (Directory.Exists(legacy))
            {
                bool loose = Path.GetFullPath(legacy).Equals(Path.GetFullPath(effective), StringComparison.OrdinalIgnoreCase) ||
                    Path.GetFullPath(legacy).Equals(Path.GetFullPath(source), StringComparison.OrdinalIgnoreCase);
                var options = new EnumerationOptions
                {
                    RecurseSubdirectories = !loose,
                    AttributesToSkip = FileAttributes.ReparsePoint,
                };
                foreach (string file in Directory.EnumerateFiles(legacy, "*", options))
                {
                    if (loose && !GameLibrary.IsLooseSaveFileName(Path.GetFileName(file), engine)) continue;
                    string dest = Path.Combine(stage, Path.GetRelativePath(legacy, file));
                    Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                    File.Copy(file, dest);
                }
            }
            Directory.CreateDirectory(Path.GetDirectoryName(save)!);
            Directory.Move(stage, save);
        }
        finally { GameLibrary.SafeDeleteTree(stage); }
    }
}
