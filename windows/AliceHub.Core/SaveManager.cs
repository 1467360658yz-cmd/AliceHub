using System.IO.Compression;

namespace AliceHub.Core;

public static class SaveManager
{
    private static readonly HashSet<string> WindowsReservedDeviceNames = new(StringComparer.OrdinalIgnoreCase)
    {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };

    private static bool IsSameDirectory(string a, string b) =>
        string.Equals(
            Path.GetFullPath(a).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
            Path.GetFullPath(b).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar),
            StringComparison.OrdinalIgnoreCase);

    private static bool IsSaveDirInsideGameRoot(string saveDir, GameEntry game)
    {
        if (IsSameDirectory(saveDir, game.FolderPath))
            return true;
        string effectiveDir = GameLibrary.ResolveEffectiveGameDirectory(game.FolderPath);
        return IsSameDirectory(saveDir, effectiveDir);
    }

    private static bool IsSafeWindowsRelativePath(string normalized)
    {
        if (string.IsNullOrWhiteSpace(normalized) ||
            normalized.StartsWith('/') ||
            normalized.Contains('\0') ||
            normalized.Contains(':'))
        {
            return false;
        }

        string[] segments = normalized.Split('/');
        foreach (string seg in segments)
        {
            if (seg.Length == 0 || seg == "." || seg == "..")
                return false;
            // Reject ambiguous Windows trailing dots/spaces (silently stripped by Win32 APIs).
            if (seg.EndsWith(' ') || seg.EndsWith('.'))
                return false;
            string stem = seg.Split('.')[0];
            if (WindowsReservedDeviceNames.Contains(stem))
                return false;
        }

        return true;
    }

    public static string BackupGameSaves(string dataRoot, GameEntry game)
    {
        string saveDir = game.SaveDirectory ?? GameLibrary.ResolveSaveDirectory(game.FolderPath, game.Engine, dataRoot);
        if (!Directory.Exists(saveDir))
            throw new DirectoryNotFoundException($"No save directory found for {game.Title}.");

        string backupDir = PortablePaths.GetSavesBackupDirectory(dataRoot);
        string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss");
        string safeId = string.Concat(game.Id.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
        string zipPath = Path.Combine(backupDir, $"{safeId}-saves-{stamp}.zip");
        string tempZip = zipPath + $".tmp-{Guid.NewGuid():N}";

        bool sameAsGameRoot = IsSaveDirInsideGameRoot(saveDir, game);

        try
        {
            int count = 0;
            using (FileStream fs = new(tempZip, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            using (ZipArchive zip = new(fs, ZipArchiveMode.Create))
            {
                SearchOption searchOpt = sameAsGameRoot ? SearchOption.TopDirectoryOnly : SearchOption.AllDirectories;
                foreach (string file in Directory.EnumerateFiles(saveDir, "*", searchOpt))
                {
                    if (sameAsGameRoot && !GameLibrary.IsLooseSaveFileName(Path.GetFileName(file), game.Engine))
                        continue;

                    string rel = Path.GetRelativePath(saveDir, file).Replace('\\', '/');
                    zip.CreateEntryFromFile(file, rel, CompressionLevel.Optimal);
                    count++;
                }
            }

            if (count == 0)
                throw new InvalidOperationException($"No save files found to back up for {game.Title}.");

            File.Move(tempZip, zipPath, overwrite: true);
            return zipPath;
        }
        catch
        {
            if (File.Exists(tempZip))
            {
                try { File.Delete(tempZip); } catch { }
            }
            throw;
        }
    }

    /// <summary>
    /// Restores save files from a ZIP archive with full staging, duplicate/case-alias rejection,
    /// root-save game-file protection, and per-file rollback.
    /// If the archive is invalid, truncated, empty, contains unsafe/duplicate paths, tries to overwrite
    /// game files in root-save mode, or fails mid-commit, existing save files are preserved byte-for-byte.
    /// </summary>
    public static int RestoreGameSaves(GameEntry game, string zipPath, string? dataRoot = null)
    {
        if (!File.Exists(zipPath))
            throw new FileNotFoundException($"Backup archive not found: {zipPath}", zipPath);

        string saveDir = Path.GetFullPath(game.SaveDirectory ?? GameLibrary.ResolveSaveDirectory(game.FolderPath, game.Engine, dataRoot));
        bool sameAsGameRoot = IsSaveDirInsideGameRoot(saveDir, game);
        string parentDir = Path.GetDirectoryName(saveDir) ?? Path.GetTempPath();
        Directory.CreateDirectory(parentDir);

        string stageDir = Path.Combine(parentDir, $".restore-stage-{Guid.NewGuid():N}");
        string rollbackDir = Path.Combine(parentDir, $".restore-prev-{Guid.NewGuid():N}");
        var stagedRelativePaths = new List<string>();
        var seenCanonicalPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var backedUpRelativePaths = new List<string>();
        var committedNewPaths = new List<string>();

        try
        {
            Directory.CreateDirectory(stageDir);
            string fullStageRoot = Path.GetFullPath(stageDir) + Path.DirectorySeparatorChar;

            // Phase 1: Fully validate & decompress into isolated stageDir without touching live saves.
            using (FileStream fs = new(zipPath, FileMode.Open, FileAccess.Read, FileShare.Read))
            using (ZipArchive zip = new(fs, ZipArchiveMode.Read))
            {
                foreach (ZipArchiveEntry entry in zip.Entries)
                {
                    if (entry.FullName.Contains('\0'))
                        throw new InvalidOperationException("Invalid NUL character in save archive entry.");

                    string normalized = entry.FullName.Replace('\\', '/');
                    if (string.IsNullOrWhiteSpace(normalized) || normalized.EndsWith('/'))
                        continue;

                    if (!IsSafeWindowsRelativePath(normalized))
                        throw new InvalidOperationException($"Unsafe or ambiguous Windows path in save archive: {entry.FullName}");

                    if (sameAsGameRoot && !GameLibrary.IsAllowedRootSaveRestorePath(normalized, game.Engine))
                        throw new InvalidOperationException($"Refusing to overwrite non-save file in game directory: {entry.FullName}");

                    string stagedDest = Path.GetFullPath(Path.Combine(stageDir, normalized));
                    if (!stagedDest.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidOperationException($"Unsafe path in save archive: {entry.FullName}");

                    string canonicalRel = Path.GetRelativePath(stageDir, stagedDest);
                    if (!seenCanonicalPaths.Add(canonicalRel))
                        throw new InvalidOperationException($"Duplicate or case-colliding entry in save archive: {entry.FullName}");

                    string? entryParent = Path.GetDirectoryName(stagedDest);
                    if (!string.IsNullOrEmpty(entryParent))
                        Directory.CreateDirectory(entryParent);

                    entry.ExtractToFile(stagedDest, overwrite: false);
                    stagedRelativePaths.Add(canonicalRel);
                }
            }

            if (stagedRelativePaths.Count == 0)
                throw new InvalidOperationException("Save archive contains no files to restore.");

            // Phase 2: Commit staged files into live saveDir with per-file rollback snapshot.
            Directory.CreateDirectory(saveDir);
            Directory.CreateDirectory(rollbackDir);
            string fullSaveRoot = saveDir.TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;

            try
            {
                foreach (string rel in stagedRelativePaths)
                {
                    string src = Path.Combine(stageDir, rel);
                    string dst = Path.GetFullPath(Path.Combine(saveDir, rel));
                    if (!dst.StartsWith(fullSaveRoot, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidOperationException($"Unsafe destination path: {rel}");

                    string? dstParent = Path.GetDirectoryName(dst);
                    if (!string.IsNullOrEmpty(dstParent))
                        Directory.CreateDirectory(dstParent);

                    if (File.Exists(dst))
                    {
                        string bak = Path.Combine(rollbackDir, rel);
                        string? bakParent = Path.GetDirectoryName(bak);
                        if (!string.IsNullOrEmpty(bakParent))
                            Directory.CreateDirectory(bakParent);
                        File.Copy(dst, bak, overwrite: true);
                        backedUpRelativePaths.Add(rel);
                    }
                    else
                    {
                        committedNewPaths.Add(dst);
                    }

                    File.Move(src, dst, overwrite: true);
                }
            }
            catch
            {
                // Roll back any newly added files and restore all overwritten original saves.
                foreach (string created in committedNewPaths)
                {
                    try
                    {
                        if (File.Exists(created))
                            File.Delete(created);
                    }
                    catch { }
                }
                foreach (string rel in backedUpRelativePaths)
                {
                    try
                    {
                        string bak = Path.Combine(rollbackDir, rel);
                        string dst = Path.Combine(saveDir, rel);
                        if (File.Exists(bak))
                            File.Move(bak, dst, overwrite: true);
                    }
                    catch { }
                }
                throw;
            }

            return stagedRelativePaths.Count;
        }
        finally
        {
            GameLibrary.SafeDeleteTree(stageDir);
            GameLibrary.SafeDeleteTree(rollbackDir);
        }
    }
}
