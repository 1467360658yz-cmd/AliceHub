using System.IO.Compression;

namespace AliceHub.Core;

public static class SaveManager
{
    public static string BackupGameSaves(string dataRoot, GameEntry game)
    {
        string saveDir = game.SaveDirectory ?? GameLibrary.ResolveSaveDirectory(game.FolderPath, game.Engine);
        if (!Directory.Exists(saveDir))
            throw new DirectoryNotFoundException($"No save directory found for {game.Title}.");

        string backupDir = PortablePaths.GetSavesBackupDirectory(dataRoot);
        string stamp = DateTime.Now.ToString("yyyyMMdd-HHmmss");
        string safeId = string.Concat(game.Id.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
        string zipPath = Path.Combine(backupDir, $"{safeId}-saves-{stamp}.zip");

        using FileStream fs = new(zipPath, FileMode.Create, FileAccess.Write, FileShare.None);
        using ZipArchive zip = new(fs, ZipArchiveMode.Create);

        bool sameAsGameRoot = string.Equals(
            Path.GetFullPath(saveDir).TrimEnd(Path.DirectorySeparatorChar),
            Path.GetFullPath(game.FolderPath).TrimEnd(Path.DirectorySeparatorChar),
            StringComparison.OrdinalIgnoreCase);

        int count = 0;
        foreach (string file in Directory.EnumerateFiles(saveDir, "*", SearchOption.AllDirectories))
        {
            if (sameAsGameRoot &&
                !file.EndsWith(".asd", StringComparison.OrdinalIgnoreCase) &&
                !file.EndsWith(".sav", StringComparison.OrdinalIgnoreCase) &&
                !file.EndsWith(".xpe", StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }

            string rel = Path.GetRelativePath(saveDir, file).Replace('\\', '/');
            zip.CreateEntryFromFile(file, rel, CompressionLevel.Optimal);
            count++;
        }

        if (count == 0)
        {
            fs.Dispose();
            File.Delete(zipPath);
            throw new InvalidOperationException($"No save files found to back up for {game.Title}.");
        }

        return zipPath;
    }

    public static int RestoreGameSaves(GameEntry game, string zipPath)
    {
        if (!File.Exists(zipPath))
            throw new FileNotFoundException($"Backup archive not found: {zipPath}", zipPath);

        string saveDir = game.SaveDirectory ?? GameLibrary.ResolveSaveDirectory(game.FolderPath, game.Engine);
        Directory.CreateDirectory(saveDir);
        string fullRoot = Path.GetFullPath(saveDir) + Path.DirectorySeparatorChar;

        using FileStream fs = new(zipPath, FileMode.Open, FileAccess.Read, FileShare.Read);
        using ZipArchive zip = new(fs, ZipArchiveMode.Read);

        int restored = 0;
        foreach (ZipArchiveEntry entry in zip.Entries)
        {
            string normalized = entry.FullName.Replace('\\', '/').TrimStart('/');
            if (string.IsNullOrWhiteSpace(normalized) || normalized.EndsWith('/'))
                continue;

            string dest = Path.GetFullPath(Path.Combine(saveDir, normalized));
            if (!dest.StartsWith(fullRoot, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException($"Unsafe path in save archive: {entry.FullName}");

            string? parent = Path.GetDirectoryName(dest);
            if (!string.IsNullOrEmpty(parent))
                Directory.CreateDirectory(parent);

            entry.ExtractToFile(dest, overwrite: true);
            restored++;
        }

        return restored;
    }
}
