namespace AliceHub.Core;

public sealed record StorageMigrationResult(
    long CopiedFiles, long PreservedJunctions, long SkippedExisting, long MigratedBytes, bool Success, string? ErrorMessage);

public static class StorageMigration
{
    public static void ValidateTarget(string sourceRoot, string targetRoot)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(sourceRoot);
        ArgumentException.ThrowIfNullOrWhiteSpace(targetRoot);
        string source = Normalize(sourceRoot);
        string target = Normalize(targetRoot);
        if (Overlaps(source, target))
            throw new ArgumentException("The source and destination must be different folders and must not contain one another.", nameof(targetRoot));

        ValidateUnlinkedPath(source);
        ValidateUnlinkedPath(target);
        if (!PortablePaths.TryEnsureWritable(target))
            throw new IOException("The destination folder is not writable.");
    }

    public static async Task<StorageMigrationResult> MigrateDataRootAsync(
        string sourceRoot, string targetRoot, bool deleteSourceAfterSuccess = false,
        IProgress<string>? progress = null, CancellationToken ct = default)
    {
        long copied = 0, junctions = 0, skipped = 0, bytes = 0;
        var migratedEntries = new List<string>();
        var migratedDirectories = new List<string>();
        try
        {
            ct.ThrowIfCancellationRequested();
            if (RunningGameTracker.Shared.GetState().IsRunning)
                throw new IOException("Close the running game before migrating the data directory.");
            ValidateTarget(sourceRoot, targetRoot);
            string source = Normalize(sourceRoot);
            string target = Normalize(targetRoot);
            foreach (string entry in Directory.EnumerateFileSystemEntries(source))
            {
                string name = Path.GetFileName(entry);
                if (name.Equals(".cache", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals(".staging", StringComparison.OrdinalIgnoreCase) ||
                    entry.Equals(PortablePaths.BootstrapConfigPath, StringComparison.OrdinalIgnoreCase))
                    continue;
                string destination = Path.Combine(target, name);
                if (destination.Equals(PortablePaths.BootstrapConfigPath, StringComparison.OrdinalIgnoreCase))
                {
                    skipped++;
                    continue;
                }
                await CopyEntryAsync(entry, destination, source).ConfigureAwait(false);
            }

            string sourceStaging = Path.Combine(source, ".staging");
            string targetStaging = Path.Combine(target, ".staging");
            if (IsOrdinaryDirectory(sourceStaging))
            {
                foreach (string entry in Directory.EnumerateDirectories(sourceStaging))
                {
                    string name = Path.GetFileName(entry);
                    if (!IsDurableStagingEntry(name) || !IsOrdinaryDirectory(entry))
                        continue;
                    if (name.Equals(OnlineInstallQueue.TaskDirectoryName, StringComparison.OrdinalIgnoreCase))
                    {
                        foreach (string job in Directory.EnumerateDirectories(entry))
                        {
                            if (OnlineInstallQueue.ReadJournal(job) is null)
                                continue;
                            EnsureOrdinaryDirectory(targetStaging);
                            string targetJobs = Path.Combine(targetStaging, OnlineInstallQueue.TaskDirectoryName);
                            EnsureOrdinaryDirectory(targetJobs);
                            await CopyBundleAsync(job, Path.Combine(targetJobs, Path.GetFileName(job)), source).ConfigureAwait(false);
                        }
                    }
                    else
                    {
                        EnsureOrdinaryDirectory(targetStaging);
                        await CopyBundleAsync(entry, Path.Combine(targetStaging, name), source).ConfigureAwait(false);
                    }
                }
            }

            ct.ThrowIfCancellationRequested();
            if (deleteSourceAfterSuccess)
            {
                foreach (string entry in migratedEntries)
                    GameLibrary.SafeDeleteTree(entry);
                foreach (string directory in migratedDirectories)
                    if (!Directory.EnumerateFileSystemEntries(directory).Any())
                        GameLibrary.SafeDeleteTree(directory);
            }
            return new(copied, junctions, skipped, bytes, true, null);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException)
        {
            return new(copied, junctions, skipped, bytes, false, ex.Message);
        }

        async Task CopyBundleAsync(string entry, string destination, string source)
        {
            if (GetAttributesIfPresent(destination) is not null)
            {
                skipped++;
                return;
            }
            string temporary = Path.Combine(Path.GetDirectoryName(destination)!, $".migration-{Guid.NewGuid():N}.tmp");
            try
            {
                await CopyEntryAsync(entry, temporary, source, allowReparsePoints: false).ConfigureAwait(false);
                ct.ThrowIfCancellationRequested();
                Directory.Move(temporary, destination);
            }
            finally
            {
                GameLibrary.SafeDeleteTree(temporary);
            }
        }

        async Task CopyEntryAsync(string entry, string destination, string source, bool allowReparsePoints = true)
        {
            ct.ThrowIfCancellationRequested();
            FileAttributes attributes = File.GetAttributes(entry);
            FileAttributes? existing = GetAttributesIfPresent(destination);
            bool directory = attributes.HasFlag(FileAttributes.Directory);
            bool reparse = attributes.HasFlag(FileAttributes.ReparsePoint);
            bool ordinaryDirectory = directory && !reparse;
            if (existing is not null && (!ordinaryDirectory || !existing.Value.HasFlag(FileAttributes.Directory) ||
                existing.Value.HasFlag(FileAttributes.ReparsePoint)))
            {
                skipped++;
                return;
            }

            progress?.Report(Path.GetRelativePath(source, entry));
            if (ordinaryDirectory)
            {
                Directory.CreateDirectory(destination);
                foreach (string child in Directory.EnumerateFileSystemEntries(entry))
                    await CopyEntryAsync(child, Path.Combine(destination, Path.GetFileName(child)), source, allowReparsePoints).ConfigureAwait(false);
                if (deleteSourceAfterSuccess)
                    migratedDirectories.Add(entry);
                return;
            }

            if (reparse)
            {
                if (!allowReparsePoints || !directory || new DirectoryInfo(entry).LinkTarget is not string link)
                    throw new IOException($"Cannot migrate the reparse point: {entry}");
                string linkTarget = Normalize(Path.GetFullPath(link, Path.GetDirectoryName(entry)!));
                if (deleteSourceAfterSuccess && Overlaps(source, linkTarget))
                    throw new IOException($"Cannot remove source data referenced by a junction: {entry}");
                GameImporter.CreateDirectoryJunction(destination, linkTarget);
                junctions++;
            }
            else
            {
                bytes += await CopyFileAsync(entry, destination, ct).ConfigureAwait(false);
                copied++;
            }
            if (deleteSourceAfterSuccess)
                migratedEntries.Add(entry);
        }
    }

    internal static bool IsDurableStagingEntry(string name) =>
        name.Equals(OnlineInstallQueue.TaskDirectoryName, StringComparison.OrdinalIgnoreCase) ||
        name.StartsWith(BinaryInstaller.ReinstallRecoveryPrefix, StringComparison.OrdinalIgnoreCase);

    private static bool IsOrdinaryDirectory(string path) =>
        (GetAttributesIfPresent(path) & (FileAttributes.Directory | FileAttributes.ReparsePoint)) == FileAttributes.Directory;

    private static void EnsureOrdinaryDirectory(string path)
    {
        if (GetAttributesIfPresent(path) is null)
            Directory.CreateDirectory(path);
        if (!IsOrdinaryDirectory(path))
            throw new IOException($"Cannot migrate staging data into this folder: {path}");
    }

    private static async Task<long> CopyFileAsync(string source, string destination, CancellationToken ct)
    {
        string tmp = destination + $".{Guid.NewGuid():N}.tmp";
        try
        {
            long length;
            await using (var input = new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read, 65536, useAsync: true))
            {
                await using var output = new FileStream(tmp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536, useAsync: true);
                await input.CopyToAsync(output, ct).ConfigureAwait(false);
                length = output.Position;
            }
            ct.ThrowIfCancellationRequested();
            File.Move(tmp, destination);
            return length;
        }
        finally
        {
            File.Delete(tmp);
        }
    }

    internal static FileAttributes? GetAttributesIfPresent(string path)
    {
        try { return File.GetAttributes(path); }
        catch (FileNotFoundException) { return null; }
        catch (DirectoryNotFoundException) { return null; }
    }

    private static void ValidateUnlinkedPath(string path)
    {
        for (string? part = path; part is not null; part = Path.GetDirectoryName(part))
        {
            if (GetAttributesIfPresent(part)?.HasFlag(FileAttributes.ReparsePoint) == true)
                throw new IOException($"Storage folders cannot be reached through a junction or symbolic link: {part}");
        }
    }

    private static string Normalize(string path) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));

    private static bool Overlaps(string first, string second) =>
        Contains(first, second) || Contains(second, first);

    private static bool Contains(string parent, string candidate) =>
        candidate.Equals(parent, StringComparison.OrdinalIgnoreCase) ||
        candidate.StartsWith(Path.EndsInDirectorySeparator(parent) ? parent : parent + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase);
}
