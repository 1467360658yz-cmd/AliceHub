namespace AliceHub.Core;

public sealed record CacheScanResult(long RoutineBytes, long StagingBytes, long FileCount)
{
    public long TotalBytes => RoutineBytes + StagingBytes;
}

public sealed record CacheCleanResult(long FreedBytes, long DeletedFiles, long DeletedDirectories);

public static class CacheCleaner
{
    public static CacheScanResult Scan(string dataRoot)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(dataRoot);
        if (GameLibrary.IsReparsePoint(Path.TrimEndingDirectorySeparator(Path.GetFullPath(dataRoot))))
            return new(0, 0, 0);

        CacheCleanResult routine = Visit(Path.Combine(dataRoot, ".cache"), delete: false);
        CacheCleanResult staging = Visit(Path.Combine(dataRoot, ".staging"), delete: false, preserveReinstallRecovery: true);
        return new(routine.FreedBytes, staging.FreedBytes, routine.DeletedFiles + staging.DeletedFiles);
    }

    public static CacheCleanResult Clear(string dataRoot, bool includeStaging = true)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(dataRoot);
        if (GameLibrary.IsReparsePoint(Path.TrimEndingDirectorySeparator(Path.GetFullPath(dataRoot))))
            return new(0, 0, 0);

        CacheCleanResult routine = Visit(Path.Combine(dataRoot, ".cache"), delete: true);
        CacheCleanResult staging = includeStaging
            ? Visit(Path.Combine(dataRoot, ".staging"), delete: true, preserveReinstallRecovery: true)
            : new(0, 0, 0);
        return new(routine.FreedBytes + staging.FreedBytes, routine.DeletedFiles + staging.DeletedFiles,
            routine.DeletedDirectories + staging.DeletedDirectories);
    }

    public static string FormatBytes(long bytes)
    {
        string[] units = ["B", "KiB", "MiB", "GiB", "TiB", "PiB", "EiB"];
        int unit = 0;
        double value = bytes;
        while (value >= 1024 && unit < units.Length - 1)
        {
            value /= 1024;
            unit++;
        }
        return unit == 0 ? $"{bytes} B" : $"{value:0.#} {units[unit]}";
    }

    private static CacheCleanResult Visit(string path, bool delete, bool preserveReinstallRecovery = false)
    {
        long bytes = 0, files = 0, directories = 0;
        if (StorageMigration.GetAttributesIfPresent(path)?.HasFlag(FileAttributes.Directory) == true)
            VisitEntry(path);
        return new(bytes, files, directories);

        void VisitEntry(string entry)
        {
            FileAttributes? attributes = StorageMigration.GetAttributesIfPresent(entry);
            if (attributes is null || attributes.Value.HasFlag(FileAttributes.ReparsePoint))
                return;
            if (attributes.Value.HasFlag(FileAttributes.Directory))
            {
                foreach (string child in Directory.GetFileSystemEntries(entry))
                {
                    if (preserveReinstallRecovery && entry == path &&
                        Path.GetFileName(child).StartsWith(BinaryInstaller.ReinstallRecoveryPrefix, StringComparison.OrdinalIgnoreCase))
                        continue;
                    VisitEntry(child);
                }
                if (delete && !Directory.EnumerateFileSystemEntries(entry).Any())
                {
                    Directory.Delete(entry);
                    directories++;
                }
                return;
            }

            long length = new FileInfo(entry).Length;
            if (delete)
                GameLibrary.SafeDeleteTree(entry);
            bytes += length;
            files++;
        }
    }
}
