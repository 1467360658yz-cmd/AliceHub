using System.IO.Compression;
using System.Text;

namespace AliceHub.Core;

public static class SaveManager
{
    internal const string LayoutMarker = ".alicehub-save-layout-v1";

    internal static bool SamePath(string a, string b) =>
        string.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(a)),
            Path.TrimEndingDirectorySeparator(Path.GetFullPath(b)), StringComparison.OrdinalIgnoreCase);

    internal static bool IsWithin(string path, string root) =>
        SamePath(path, root) || Path.GetFullPath(path).StartsWith(
            Path.EndsInDirectorySeparator(Path.GetFullPath(root)) ? Path.GetFullPath(root) :
                Path.GetFullPath(root) + Path.DirectorySeparatorChar,
            StringComparison.OrdinalIgnoreCase);

    internal static bool InGameRoot(string saveDir, GameEntry game) =>
        SamePath(saveDir, SaveManagementService.ResolveKnownGameLink(game, game.FolderPath)) ||
        SamePath(saveDir, SaveManagementService.ResolveKnownGameLink(game, GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath)));

    internal static string ValidateRelative(string path)
    {
        string normalized = path.Replace('\\', '/');
        foreach (string part in normalized.Split('/'))
        {
            if (string.IsNullOrWhiteSpace(part) || part is "." or ".." || part.EndsWith('.') || part.EndsWith(' ') ||
                part.Any(c => c < 32 || "<>:\"|?*".Contains(c)) || IsDeviceName(part.Split('.')[0].TrimEnd()))
                throw new IOException($"Unsafe Windows save path: {path}");
        }
        return normalized;
    }

    private static bool IsDeviceName(string stem)
    {
        stem = stem.ToUpperInvariant();
        return stem is "CON" or "PRN" or "AUX" or "NUL" or "CONIN$" or "CONOUT$" ||
            (stem.Length == 4 && (stem.StartsWith("COM") || stem.StartsWith("LPT")) &&
             "123456789¹²³".Contains(stem[3]));
    }

    internal static string CheckedPath(string root, string relative)
    {
        string full = Path.GetFullPath(Path.Combine(root, ValidateRelative(relative)));
        if (!IsWithin(full, root) || SamePath(full, root))
            throw new IOException($"Save path escapes the target: {relative}");
        CheckLinks(full);
        return full;
    }

    internal static void CheckLinks(string path)
    {
        for (string? part = Path.GetFullPath(path); part is not null; part = Path.GetDirectoryName(part))
        {
            try
            {
                if ((File.GetAttributes(part) & FileAttributes.ReparsePoint) != 0)
                    throw new IOException($"Save operations do not follow links: {part}");
            }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { }
        }
    }

    internal static IEnumerable<string> Files(string root, bool recursive)
    {
        CheckLinks(root);
        if (!Directory.Exists(root))
            yield break;
        foreach (string file in Directory.EnumerateFiles(root, "*", new EnumerationOptions
        {
            RecurseSubdirectories = recursive,
            AttributesToSkip = FileAttributes.ReparsePoint,
            IgnoreInaccessible = false,
        }))
            yield return Path.GetRelativePath(root, file).Replace('\\', '/');
    }

    internal static ZipArchive OpenRead(string path)
    {
        return ZipFile.Open(path, ZipArchiveMode.Read, Encoding.Latin1);
    }

    internal static Dictionary<string, ZipArchiveEntry> ZipEntries(ZipArchive zip)
    {
        var entries = new Dictionary<string, ZipArchiveEntry>(StringComparer.OrdinalIgnoreCase);
        foreach (var entry in zip.Entries)
        {
            string name = SaveImportPaths.DecodeZipName(entry.FullName).Replace('\\', '/');
            string relative = ValidateRelative(name.EndsWith('/') ? name[..^1] : name);
            if (!name.EndsWith('/') && !entries.TryAdd(relative, entry))
                throw new IOException($"Duplicate or case-colliding archive entry: {name}");
        }
        return entries;
    }

    internal static void WriteZip(string path, IEnumerable<(string Source, string Relative)> files, bool marker = false)
    {
        using var zip = ZipFile.Open(path, ZipArchiveMode.Create);
        if (marker)
            zip.CreateEntry(LayoutMarker);
        foreach (var (source, relative) in files)
            zip.CreateEntryFromFile(source, relative, CompressionLevel.Optimal);
    }

    internal sealed class Transaction : IDisposable
    {
        private readonly string work, stage, rollback;
        private bool preserve;
        public Transaction(string destination)
        {
            CheckLinks(destination);
            string full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(destination));
            string parent = Path.GetDirectoryName(full) ?? full;
            work = Path.Combine(parent, $".alicehub-save-{Guid.NewGuid():N}");
            stage = Path.Combine(work, "stage");
            rollback = Path.Combine(work, "rollback");
            Directory.CreateDirectory(stage);
        }

        public string Stage(string relative)
        {
            string path = CheckedPath(stage, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            return path;
        }

        public void Commit(string target, IEnumerable<string> writes, IEnumerable<string> removals, bool overwrite)
        {
            var originals = new List<(string Backup, string Destination)>();
            var committed = new List<string>();
            var createdDirs = new List<string>();

            void EnsureDirectory(string path)
            {
                if (Directory.Exists(path))
                    return;
                EnsureDirectory(Path.GetDirectoryName(path)!);
                Directory.CreateDirectory(path);
                createdDirs.Add(path);
            }

            void Preserve(string relative, string destination)
            {
                string old = CheckedPath(rollback, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(old)!);
                File.Move(destination, old);
                originals.Add((old, destination));
            }

            try
            {
                foreach (string relative in removals)
                {
                    string dst = CheckedPath(target, relative);
                    Preserve(relative, dst);
                }
                foreach (string relative in writes)
                {
                    string dst = CheckedPath(target, relative);
                    EnsureDirectory(Path.GetDirectoryName(dst)!);
                    if (File.Exists(dst) && overwrite)
                        Preserve(relative, dst);
                    File.Move(CheckedPath(stage, relative), dst);
                    committed.Add(dst);
                }
            }
            catch (Exception failure)
            {
                var errors = new List<Exception> { failure };
                foreach (string path in committed.AsEnumerable().Reverse())
                    try { File.Delete(path); } catch (Exception error) { errors.Add(error); }
                foreach (var (old, dst) in originals.AsEnumerable().Reverse())
                    try { File.Move(old, dst); } catch (Exception error) { errors.Add(error); }
                foreach (string dir in createdDirs.AsEnumerable().Reverse())
                    try { Directory.Delete(dir); } catch (Exception error) { errors.Add(error); }
                if (errors.Count != 1)
                {
                    preserve = true;
                    throw new AggregateException($"Save rollback incomplete. Recovery files: {rollback}", errors);
                }
                throw;
            }
        }

        public void Dispose()
        {
            if (preserve)
                return;
            try { GameLibrary.SafeDeleteTree(work); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }

    public static string BackupGameSaves(string dataRoot, GameEntry game)
    {
        string root = SaveManagementService.DefaultDirectory(dataRoot, game);
        using (RunningGameTracker.Shared.AcquireMutationLock(game.InstanceId, game.FolderPath, root, "backing up saves"))
        {
            bool loose = InGameRoot(root, game);
            var files = Files(root, !loose)
                .Where(rel => !loose || GameLibrary.IsAllowedRootSaveRestorePath(rel, game.Engine)).ToArray();
            if (files.Length == 0)
                throw new InvalidOperationException($"No save files found to back up for {game.Title}.");

            string dir = PortablePaths.GetSavesBackupDirectory(dataRoot);
            string safeId = string.Concat(game.Id.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
            string name = $"{safeId}-saves-{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.zip";
            using var transaction = new Transaction(dir);
            WriteZip(transaction.Stage(name), files.Select(rel => (CheckedPath(root, rel), rel)));
            transaction.Commit(dir, [name], [], false);
            return Path.Combine(dir, name);
        }
    }

    public static int RestoreGameSaves(GameEntry game, string zipPath, string? dataRoot = null)
    {
        string root = SaveManagementService.DefaultDirectory(dataRoot ?? PortablePaths.ResolveDataRoot(), game);
        using (RunningGameTracker.Shared.AcquireMutationLock(game.InstanceId, game.FolderPath, root, "restoring saves"))
        {
            bool loose = InGameRoot(root, game);
            using var zip = OpenRead(zipPath);
            var entries = ZipEntries(zip);
            if (entries.Count == 0)
                throw new InvalidOperationException("Save archive contains no files to restore.");

            using var transaction = new Transaction(root);
            foreach (var (rel, entry) in entries)
            {
                if (loose && !GameLibrary.IsAllowedRootSaveRestorePath(rel, game.Engine))
                    throw new IOException($"Refusing to overwrite non-save file in game directory: {rel}");
                entry.ExtractToFile(transaction.Stage(rel));
            }
            transaction.Commit(root, entries.Keys, [], true);
            return entries.Count;
        }
    }
}
