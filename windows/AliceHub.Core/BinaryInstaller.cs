using System.Buffers;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record OnlineCatalogItem(string Id, string Title, string Summary, string Engine, long SizeBytes);

public sealed record OnlineManifestFile(string RelativePath, string Key, string DownloadUrl, long SizeBytes, string ExpectedSha256, bool ExtractZip);

public sealed record OnlineManifest(string Slug, string BaseName, IReadOnlyList<OnlineManifestFile> Files, long TotalBytes)
{
    public string? Version { get; init; }
}

public static class BinaryInstaller
{
    private static int _activeInstalls;
    internal const string ReinstallRecoveryPrefix = "reinstall-prev-";
    public const string DefaultCdnBaseUrl = "https://alicehub.000.moe";

    static BinaryInstaller()
    {
        Encoding.RegisterProvider(CodePagesEncodingProvider.Instance);
    }

    public static IReadOnlyList<OnlineCatalogItem> GetBuiltInCatalog() => BuiltInOnlineCatalog.Items;

    public static string BuildManifestUrl(string slug, string? cdnBaseUrl = null)
    {
        string baseUrl = (string.IsNullOrWhiteSpace(cdnBaseUrl) ? DefaultCdnBaseUrl : cdnBaseUrl).TrimEnd('/');
        return $"{baseUrl}/{slug.Trim('/')}/manifest.json";
    }

    public static string BuildPayloadUrl(string slug, string key, string? cdnBaseUrl = null)
    {
        string baseUrl = (string.IsNullOrWhiteSpace(cdnBaseUrl) ? DefaultCdnBaseUrl : cdnBaseUrl).TrimEnd('/');
        string encodedKey = string.Join("/", key.Split('/').Select(Uri.EscapeDataString));
        return $"{baseUrl}/{slug.Trim('/')}/files/{encodedKey}";
    }

    public static async Task<string> ComputeSha256Async(string filePath, CancellationToken ct = default)
    {
        await using FileStream fs = new(filePath, FileMode.Open, FileAccess.Read, FileShare.Read, 64 * 1024,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        byte[] hash = await SHA256.HashDataAsync(fs, ct);
        return Convert.ToHexString(hash).ToLowerInvariant();
    }

    /// <summary>
    /// Writes a binary stream atomically to destinationPath (staged via a temporary file),
    /// verifying exact byte length and optional SHA-256 without any text-mode newline conversion.
    /// </summary>
    public static async Task StageAndVerifyFileAsync(
        Stream source,
        string destinationPath,
        long? expectedSize = null,
        string? expectedSha256 = null,
        CancellationToken ct = default)
    {
        string? dir = Path.GetDirectoryName(destinationPath);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);

        string tempPath = destinationPath + $".stage-{Guid.NewGuid():N}";
        long written = 0;

        try
        {
            string? normalizedExpectedSha = string.IsNullOrWhiteSpace(expectedSha256) ? null : expectedSha256.Trim();
            using IncrementalHash? sha = normalizedExpectedSha is not null
                ? IncrementalHash.CreateHash(HashAlgorithmName.SHA256)
                : null;
            byte[] buffer = ArrayPool<byte>.Shared.Rent(64 * 1024);
            try
            {
                await using FileStream output = new(tempPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, 64 * 1024, useAsync: true);
                int read;
                while ((read = await source.ReadAsync(buffer.AsMemory(0, 64 * 1024), ct)) > 0)
                {
                    await output.WriteAsync(buffer.AsMemory(0, read), ct);
                    sha?.AppendData(buffer, 0, read);
                    written += read;
                }
                await output.FlushAsync(ct);
            }
            finally
            {
                ArrayPool<byte>.Shared.Return(buffer);
            }

            if (expectedSize.HasValue && written != expectedSize.Value)
                throw new IOException($"Staged size mismatch: expected {expectedSize.Value} bytes, wrote {written} bytes.");

            if (sha is not null && normalizedExpectedSha is not null)
            {
                string actual = Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant();
                if (!actual.Equals(normalizedExpectedSha, StringComparison.OrdinalIgnoreCase))
                    throw new IOException($"SHA-256 mismatch: expected {expectedSha256}, got {actual}.");
            }

            File.Move(tempPath, destinationPath, overwrite: true);
        }
        catch
        {
            if (File.Exists(tempPath))
            {
                try { File.Delete(tempPath); } catch { }
            }
            throw;
        }
    }

    public static Task<OnlineManifest> FetchManifestAsync(
        HttpClient http,
        string slug,
        string? cdnBaseUrl = null,
        CancellationToken ct = default) => FetchManifestAsync(http, slug, cdnBaseUrl, ct, null);

    internal static async Task<OnlineManifest> FetchManifestAsync(HttpClient http, string slug, string? cdnBaseUrl,
        CancellationToken ct, Action<OnlineInstallRetry?>? reportRetry)
    {
        string url = BuildManifestUrl(slug, cdnBaseUrl);
        string json = await OnlineTransfer.GetManifestAsync(http, url, ct, reportRetry);
        return ParseManifestJson(json, slug, cdnBaseUrl);
    }

    /// <summary>
    /// Parses the real AliceHub online manifest schema (matching cmake/switch/hub/online_manifest.c):
    /// { "baseName": "...", "files": [ { "path": "...", "key": "...", "size": 123, "sha256": "...", "extract": false } ] }
    /// </summary>
    public static OnlineManifest ParseManifestJson(string json, string slug, string? cdnBaseUrl = null)
    {
        using JsonDocument doc = JsonDocument.Parse(json);
        JsonElement root = doc.RootElement;

        string baseName = root.TryGetProperty("baseName", out var bnEl) ? (bnEl.GetString() ?? "").Trim() : "";
        if (string.IsNullOrWhiteSpace(baseName) || baseName.Contains('/') || baseName.Contains('\\') ||
            baseName.Contains(':') || baseName.StartsWith('.'))
        {
            throw new InvalidOperationException($"Invalid manifest baseName: '{baseName}'.");
        }

        if (!root.TryGetProperty("files", out var filesEl) || filesEl.ValueKind != JsonValueKind.Array)
            throw new InvalidOperationException("Manifest is missing 'files' array.");

        var entries = new List<OnlineManifestFile>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        long total = 0;

        foreach (JsonElement el in filesEl.EnumerateArray())
        {
            string relPath = el.TryGetProperty("path", out var pEl) ? (pEl.GetString() ?? "").Replace('\\', '/') : "";
            string key = el.TryGetProperty("key", out var kEl)
                ? (kEl.GetString() ?? "").Replace('\\', '/').TrimStart('/')
                : relPath;
            long size = el.TryGetProperty("size", out var szEl) && szEl.TryGetInt64(out long s) ? s : -1;
            string sha256 = el.TryGetProperty("sha256", out var shEl) ? (shEl.GetString() ?? "").Trim().ToLowerInvariant() : "";
            bool extract = el.TryGetProperty("extract", out var exEl) && exEl.ValueKind == JsonValueKind.True;

            if (!IsSafeRelativeManifestPath(relPath))
                throw new InvalidOperationException($"Unsafe manifest file path: '{relPath}'.");
            if (!IsSafeRelativeManifestPath(key))
                throw new InvalidOperationException($"Unsafe manifest object key: '{key}'.");
            if (size < 0)
                throw new InvalidOperationException($"Invalid file size for '{relPath}'.");
            if (sha256.Length != 0 && (sha256.Length != 64 || !sha256.All(Uri.IsHexDigit)))
                throw new InvalidOperationException($"Invalid SHA-256 for '{relPath}'.");
            if (!seen.Add(relPath))
                throw new InvalidOperationException($"Duplicate manifest file path: '{relPath}'.");

            string url = BuildPayloadUrl(slug, key, cdnBaseUrl);
            entries.Add(new OnlineManifestFile(relPath, key, url, size, sha256, extract));
            total = checked(total + size);
        }

        if (entries.Count == 0)
            throw new InvalidOperationException("Manifest contains no files.");

        return new OnlineManifest(slug, baseName, entries, total)
        {
            Version = root.TryGetProperty("version", out var version) && version.ValueKind == JsonValueKind.String
                ? version.GetString()?.Trim() : null,
        };
    }

    public static Task<GameEntry> InstallFromManifestAsync(
        string dataRoot,
        OnlineManifest manifest,
        Func<OnlineManifestFile, CancellationToken, Task<Stream>> openFileStream,
        IProgress<string>? progress = null,
        CancellationToken ct = default,
        Func<IDisposable?>? beforePublish = null,
        Action<string, string>? stageMetadata = null,
        string? linkedReinstallConsent = null) =>
        InstallFromManifestCoreAsync(
            dataRoot, manifest, openFileStream, getVerifiedLocalPath: null,
            progress, ct, beforePublish, stageMetadata, linkedReinstallConsent);

    internal static Task<GameEntry> InstallFromVerifiedFilesAsync(
        string dataRoot,
        OnlineManifest manifest,
        Func<OnlineManifestFile, string> getVerifiedLocalPath,
        IProgress<string>? progress = null,
        CancellationToken ct = default,
        Func<IDisposable?>? beforePublish = null,
        Action<string, string>? stageMetadata = null,
        string? linkedReinstallConsent = null) =>
        InstallFromManifestCoreAsync(
            dataRoot, manifest, openFileStream: null, getVerifiedLocalPath,
            progress, ct, beforePublish, stageMetadata, linkedReinstallConsent);

    private static async Task<GameEntry> InstallFromManifestCoreAsync(
        string dataRoot,
        OnlineManifest manifest,
        Func<OnlineManifestFile, CancellationToken, Task<Stream>>? openFileStream,
        Func<OnlineManifestFile, string>? getVerifiedLocalPath,
        IProgress<string>? progress,
        CancellationToken ct,
        Func<IDisposable?>? beforePublish,
        Action<string, string>? stageMetadata,
        string? linkedReinstallConsent)
    {
        string gamesDir = PortablePaths.GetGamesDirectory(dataRoot);
        string stagingRoot = PortablePaths.GetStagingDirectory(dataRoot);
        string installId = $"{manifest.BaseName}-{Guid.NewGuid():N}";
        string stagingDir = Path.Combine(stagingRoot, $"online-{installId}");
        string targetDir = Path.Combine(gamesDir, manifest.BaseName);
        CheckLinkedReinstallConsent(targetDir, linkedReinstallConsent);
        string? prevBackupDir = null;
        IDisposable? mutationLock = null;
        FileStream? installLock = null;
        bool movedToTarget = false;
        var movedPayloads = new List<(string SourcePath, string StagedPath)>();

        Interlocked.Increment(ref _activeInstalls);
        try
        {
            string installLockPath = Path.Combine(stagingRoot, $".{Path.GetFileName(stagingDir)}.lock");
            installLock = new FileStream(installLockPath, FileMode.Create, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
            Directory.CreateDirectory(stagingDir);
            string fullStageRoot = Path.GetFullPath(stagingDir) + Path.DirectorySeparatorChar;

            foreach (OnlineManifestFile file in manifest.Files)
            {
                ct.ThrowIfCancellationRequested();
                progress?.Report($"Downloading {file.RelativePath}...");

                if (getVerifiedLocalPath is not null)
                {
                    string localPath = getVerifiedLocalPath(file);
                    var info = new FileInfo(localPath);
                    if (!info.Exists || info.Length != file.SizeBytes)
                        throw new IOException($"Verified payload size mismatch for '{file.RelativePath}': expected {file.SizeBytes} bytes.");

                    if (file.ExtractZip)
                    {
                        // Extract directly from the already-verified downloaded archive (no extra copy to cache/<guid>.zip).
                        await ExtractZipToStagingAsync(localPath, stagingDir, fullStageRoot, ct);
                    }
                    else
                    {
                        string dest = Path.GetFullPath(Path.Combine(stagingDir, file.RelativePath));
                        if (!dest.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                            throw new InvalidOperationException($"Unsafe manifest path: {file.RelativePath}");
                        await StageVerifiedLocalFileAsync(localPath, dest, movedPayloads, ct);
                    }
                    continue;
                }

                await using Stream src = await openFileStream!(file, ct);
                if (file.ExtractZip)
                {
                    string tmpZip = Path.Combine(PortablePaths.GetCacheDirectory(dataRoot), $"{Guid.NewGuid():N}.zip");
                    try
                    {
                        await StageAndVerifyFileAsync(src, tmpZip, file.SizeBytes,
                            string.IsNullOrWhiteSpace(file.ExpectedSha256) ? null : file.ExpectedSha256, ct);
                        await ExtractZipToStagingAsync(tmpZip, stagingDir, fullStageRoot, ct);
                    }
                    finally
                    {
                        if (File.Exists(tmpZip))
                        {
                            try { File.Delete(tmpZip); } catch { }
                        }
                    }
                }
                else
                {
                    string dest = Path.GetFullPath(Path.Combine(stagingDir, file.RelativePath));
                    if (!dest.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidOperationException($"Unsafe manifest path: {file.RelativePath}");
                    await StageAndVerifyFileAsync(src, dest, file.SizeBytes,
                        string.IsNullOrWhiteSpace(file.ExpectedSha256) ? null : file.ExpectedSha256, ct);
                }
            }

            GameEngine engine = GameLibrary.DetectEngine(stagingDir);
            if (engine == GameEngine.Unknown)
                throw new InvalidOperationException($"Installed files for '{manifest.BaseName}' do not contain a recognized AliceSoft engine marker.");

            ct.ThrowIfCancellationRequested();
            var onlineInstall = new OnlineInstallMetadata(manifest.Version, manifest.TotalBytes);
            string? catalogGameId = GameCatalogMetadata.FindById(manifest.Slug)?.Id;
            GameInstanceIdentity.WriteSourceMetadata(stagingDir, new GameSourceMetadata(GameSourceKind.Online, catalogGameId));
            stageMetadata?.Invoke(stagingDir, targetDir);
            mutationLock = beforePublish?.Invoke();

            // A link may have appeared or changed while the game was being staged.
            bool targetIsLink = CheckLinkedReinstallConsent(targetDir, linkedReinstallConsent);

            if (targetIsLink || ExistingDirectory(targetDir))
            {
                GameEngine prevEngine = GameLibrary.DetectEngine(targetDir);
                if (prevEngine == GameEngine.Unknown)
                    prevEngine = engine;
                if (targetIsLink)
                {
                    onlineInstall = onlineInstall with
                    {
                        PreviousLinkedSaveIdentityKey = GameInstanceIdentity.ComputeSaveIdentityKey(targetDir, dataRoot, prevEngine, isLinked: true),
                    };
                }
                else
                {
                    onlineInstall = onlineInstall with
                    {
                        PreviousLinkedSaveIdentityKey = OnlineInstallMetadata.Read(targetDir)?.PreviousLinkedSaveIdentityKey,
                    };
                }
                CarryOverExistingSaves(targetDir, prevEngine, stagingDir, engine, dataRoot);
                onlineInstall.Write(stagingDir);
                // Both sides of the swap belong to the same cross-process install lock.
                prevBackupDir = Path.Combine(stagingRoot, $"{ReinstallRecoveryPrefix}{installId}");
                Directory.Move(targetDir, prevBackupDir);
            }
            else
                onlineInstall.Write(stagingDir);

            Directory.Move(stagingDir, targetDir);
            movedToTarget = true;

            if (prevBackupDir is not null)
                GameLibrary.SafeDeleteTree(prevBackupDir);

            return new GameEntry
            {
                Id = manifest.BaseName,
                Title = GameLibrary.ReadGameTitle(targetDir) ?? manifest.BaseName,
                FolderPath = targetDir,
                Engine = engine,
                CoverPath = GameLibrary.FindCoverImage(targetDir),
                SaveDirectory = GameLibrary.ResolveSaveDirectory(targetDir, engine, dataRoot),
                IsLinked = false,
                InstanceId = GameInstanceIdentity.ComputeInstanceId(targetDir, dataRoot, isLinked: false),
                CatalogGameId = catalogGameId,
                SourceKind = GameSourceKind.Online,
                SaveIdentityKey = GameInstanceIdentity.ComputeSaveIdentityKey(targetDir, dataRoot, engine, isLinked: false),
                OnlineInstall = onlineInstall,
                LastModifiedUtc = DateTime.UtcNow,
            };
        }
        catch
        {
            if (prevBackupDir is not null && !movedToTarget)
            {
                try { Directory.Move(prevBackupDir, targetDir); } catch { }
            }
            if (!movedToTarget)
            {
                foreach ((string sourcePath, string stagedPath) in movedPayloads)
                {
                    try
                    {
                        if (File.Exists(stagedPath) && !File.Exists(sourcePath))
                            File.Move(stagedPath, sourcePath);
                    }
                    catch { }
                }
            }
            GameLibrary.SafeDeleteTree(stagingDir);
            throw;
        }
        finally
        {
            try { mutationLock?.Dispose(); }
            finally
            {
                try { installLock?.Dispose(); } catch { }
                Interlocked.Decrement(ref _activeInstalls);
            }
        }
    }

    private static async Task StageVerifiedLocalFileAsync(
        string sourcePath,
        string destinationPath,
        List<(string SourcePath, string StagedPath)> movedPayloads,
        CancellationToken ct)
    {
        string? dir = Path.GetDirectoryName(destinationPath);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);

        // Prefer a same-volume hard link (O(1), zero bytes copied, preserves sourcePath for instant retry on failure).
        if (FileSystemLinks.TryCreateHardLink(destinationPath, sourcePath))
            return;

        // On filesystems without hard links (e.g. exFAT/FAT32), try same-volume File.Move and track for rollback.
        try
        {
            File.Move(sourcePath, destinationPath, overwrite: true);
            movedPayloads.Add((sourcePath, destinationPath));
            return;
        }
        catch (IOException)
        {
        }

        // Cross-volume fallback: stream copy with a pooled 64 KB buffer.
        byte[] buffer = ArrayPool<byte>.Shared.Rent(64 * 1024);
        try
        {
            await using FileStream input = new(sourcePath, FileMode.Open, FileAccess.Read, FileShare.Read, 64 * 1024,
                FileOptions.Asynchronous | FileOptions.SequentialScan);
            await using FileStream output = new(destinationPath, FileMode.Create, FileAccess.Write, FileShare.None, 64 * 1024, useAsync: true);
            int read;
            while ((read = await input.ReadAsync(buffer.AsMemory(0, 64 * 1024), ct)) > 0)
                await output.WriteAsync(buffer.AsMemory(0, read), ct);
            await output.FlushAsync(ct);
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    private static async Task ExtractZipToStagingAsync(
        string zipPath,
        string stagingDir,
        string fullStageRoot,
        CancellationToken ct)
    {
        byte[] buffer = ArrayPool<byte>.Shared.Rent(64 * 1024);
        try
        {
            using FileStream zfs = new(zipPath, FileMode.Open, FileAccess.Read, FileShare.Read, 64 * 1024, FileOptions.SequentialScan);
            using ZipArchive zip = new(zfs, ZipArchiveMode.Read, leaveOpen: false, entryNameEncoding: Encoding.GetEncoding(932));
            foreach (ZipArchiveEntry entry in zip.Entries)
            {
                ct.ThrowIfCancellationRequested();
                string norm = entry.FullName.Replace('\\', '/').TrimStart('/');
                if (string.IsNullOrWhiteSpace(norm) || norm.EndsWith('/'))
                    continue;
                string dest = Path.GetFullPath(Path.Combine(stagingDir, norm));
                if (!dest.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidOperationException($"Unsafe archive entry: {entry.FullName}");
                string? parent = Path.GetDirectoryName(dest);
                if (!string.IsNullOrEmpty(parent))
                    Directory.CreateDirectory(parent);

                await using Stream entryStream = entry.Open();
                await using FileStream output = new(dest, FileMode.Create, FileAccess.Write, FileShare.None, 64 * 1024, useAsync: true);
                int read;
                while ((read = await entryStream.ReadAsync(buffer.AsMemory(0, 64 * 1024), ct)) > 0)
                    await output.WriteAsync(buffer.AsMemory(0, read), ct);
            }
        }
        finally
        {
            ArrayPool<byte>.Shared.Return(buffer);
        }
    }

    internal sealed class ExistingInstallReadException(string path, Exception inner)
        : IOException($"Could not read existing installation item '{Path.GetFileName(path)}'.", inner)
    {
        public string ItemName { get; } = Path.GetFileName(path);
    }

    internal sealed class LinkedReinstallConfirmationException()
        : IOException("Replacing a linked installation requires confirmation.");

    internal static bool CheckLinkedReinstallConsent(string targetDir, string? consent)
    {
        string? expected = ReadExisting(targetDir, () =>
        {
            FileAttributes attributes;
            try { attributes = File.GetAttributes(targetDir); }
            catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return null; }
            return (attributes & FileAttributes.ReparsePoint) != 0 ? LinkedReinstall.GetConsent(targetDir) : null;
        });
        if (expected is null)
            return false;
        if (!string.Equals(consent, expected, StringComparison.Ordinal))
            throw new LinkedReinstallConfirmationException();
        return true;
    }

    private static T ReadExisting<T>(string path, Func<T> read)
    {
        try { return read(); }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            throw new ExistingInstallReadException(path, ex);
        }
    }

    internal static bool ExistingDirectory(string path) => ReadExisting(path, () =>
    {
        try { return (File.GetAttributes(path) & FileAttributes.Directory) != 0; }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return false; }
    });

    /// <summary>
    /// Copies existing local saves from a previously installed game folder into the newly staged
    /// folder before swapping, preserving both subdirectory saves (SaveData/SaveDataCN/save) and
    /// root loose save files (.asd/.sav/.xpe/System 3 .DAT checkpoints).
    /// </summary>
    private static void CarryOverExistingSaves(
        string oldGameDir,
        GameEngine oldEngine,
        string newStagedGameDir,
        GameEngine newEngine,
        string dataRoot)
    {
        bool oldIsLinked = GameLibrary.IsReparsePoint(oldGameDir);
        if (!oldIsLinked && !ExistingDirectory(oldGameDir))
            return;

        string oldGameFull = Path.GetFullPath(oldGameDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        string oldRootPrefix = oldGameFull + Path.DirectorySeparatorChar;
        string oldEffective = Path.GetFullPath(GameLibrary.ResolveEffectiveGameDirectory(oldGameDir))
            .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        bool oldEffectiveExists;
        try
        {
            oldEffectiveExists = ExistingDirectory(oldEffective);
            if (oldEffectiveExists)
                ReadExisting(oldEffective, () => Directory.GetFileSystemEntries(oldEffective));
        }
        catch (ExistingInstallReadException ex) when (oldIsLinked && ex.InnerException is DirectoryNotFoundException)
        {
            oldEffectiveExists = false;
        }

        string newStagedFull = Path.GetFullPath(newStagedGameDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        string newStagedPrefix = newStagedFull + Path.DirectorySeparatorChar;
        string newEffective = Path.GetFullPath(GameLibrary.ResolveEffectiveGameDirectory(newStagedGameDir))
            .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);

        string oldSaveDir = Path.GetFullPath(ReadExisting(oldGameDir, () => GameLibrary.ResolveSaveDirectory(oldGameDir, oldEngine, dataRoot)))
            .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        if (!oldEffectiveExists && !(oldIsLinked && ExistingDirectory(oldSaveDir)))
            return;
        bool oldSaveInsideOldGame =
            string.Equals(oldSaveDir, oldGameFull, StringComparison.OrdinalIgnoreCase) ||
            oldSaveDir.StartsWith(oldRootPrefix, StringComparison.OrdinalIgnoreCase);
        bool oldSameAsRoot =
            string.Equals(oldSaveDir, oldGameFull, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(oldSaveDir, oldEffective, StringComparison.OrdinalIgnoreCase);

        string newSaveDir = Path.GetFullPath(GameLibrary.ResolveSaveDirectory(newStagedGameDir, newEngine, dataRoot))
            .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
        bool newSaveInsideStaged =
            string.Equals(newSaveDir, newStagedFull, StringComparison.OrdinalIgnoreCase) ||
            newSaveDir.StartsWith(newStagedPrefix, StringComparison.OrdinalIgnoreCase);
        bool newSameAsRoot =
            string.Equals(newSaveDir, newStagedFull, StringComparison.OrdinalIgnoreCase) ||
            string.Equals(newSaveDir, newEffective, StringComparison.OrdinalIgnoreCase);

        static bool IsActualSaveFileName(string name, GameEngine engineA, GameEngine engineB) =>
            GameLibrary.IsLooseSaveFileName(name, engineA) ||
            GameLibrary.IsLooseSaveFileName(name, engineB) ||
            name.EndsWith(".xpe", StringComparison.OrdinalIgnoreCase) ||
            name.EndsWith(".dat", StringComparison.OrdinalIgnoreCase);

        string newSaveDirPrefix = newSaveDir + Path.DirectorySeparatorChar;
        IReadOnlyList<string> configuredDirs = oldEffectiveExists
            ? ReadExisting(oldEffective, () => GameLibrary.DiscoverConfiguredSaveFolders(oldEffective, strict: true))
            : [];

        // Separate configured save profiles that happen to live inside newSaveDir (e.g. Profiles/Classic
        // when newSaveDir is Profiles) must not be counted as saves belonging to newSaveDir itself.
        var nestedChildProfilePrefixes = new List<string>();
        void RegisterChildProfile(string oldDir)
        {
            string rel = Path.GetRelativePath(oldEffective, oldDir);
            if (rel.StartsWith("..", StringComparison.Ordinal) || Path.IsPathRooted(rel) || rel == ".")
                return;
            string mappedNew = Path.GetFullPath(Path.Combine(newEffective, rel))
                .TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            if (mappedNew.StartsWith(newSaveDirPrefix, StringComparison.OrdinalIgnoreCase))
                nestedChildProfilePrefixes.Add(mappedNew + Path.DirectorySeparatorChar);
        }
        foreach (string cfg in configuredDirs)
            RegisterChildProfile(cfg);
        if (oldSaveInsideOldGame && !oldSameAsRoot)
            RegisterChildProfile(oldSaveDir);

        var copiedLocalFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var buffer = new byte[64 * 1024];
        bool copiedLocalSaveToNewSaveDir = false;

        void CopyLocalFile(string src, string dst)
        {
            string dstFull = Path.GetFullPath(dst);
            if (copiedLocalFiles.Contains(dstFull))
                return;
            string? dstParent = Path.GetDirectoryName(dstFull);
            if (!string.IsNullOrEmpty(dstParent))
                Directory.CreateDirectory(dstParent);
            using var input = ReadExisting(src, () => File.OpenRead(src));
            using (var output = File.Create(dstFull))
            {
                int count;
                while ((count = ReadExisting(src, () => input.Read(buffer))) != 0)
                    output.Write(buffer.AsSpan(0, count));
            }
            File.SetLastWriteTimeUtc(dstFull, ReadExisting(src, () => File.GetLastWriteTimeUtc(src)));
            copiedLocalFiles.Add(dstFull);
            bool inSeparateChildProfile = nestedChildProfilePrefixes.Any(p =>
                dstFull.StartsWith(p, StringComparison.OrdinalIgnoreCase));
            if (!inSeparateChildProfile &&
                dstFull.StartsWith(newSaveDirPrefix, StringComparison.OrdinalIgnoreCase) &&
                IsActualSaveFileName(Path.GetFileName(dstFull), oldEngine, newEngine))
            {
                copiedLocalSaveToNewSaveDir = true;
            }
        }

        void CopyDirFiles(string srcDir, string dstDir)
        {
            if (!ExistingDirectory(srcDir))
                return;
            foreach (string src in ReadExisting(srcDir, () => Directory.GetFiles(srcDir, "*", SearchOption.AllDirectories)))
            {
                string rel = Path.GetRelativePath(srcDir, src);
                CopyLocalFile(src, Path.Combine(dstDir, rel));
            }
        }

        // 0. If the replaced installation was a linked folder (NTFS junction), its active saves live
        //    outside the game directory under <dataRoot>/linked-saves/. Copy them first so active
        //    linked progress takes precedence over any stale saves inside the external target folder.
        if (oldIsLinked && !oldSaveInsideOldGame && ExistingDirectory(oldSaveDir))
        {
            if (newSaveInsideStaged && !newSameAsRoot)
            {
                CopyDirFiles(oldSaveDir, newSaveDir);
            }
            else if (newSaveInsideStaged && newSameAsRoot)
            {
                foreach (string src in ReadExisting(oldSaveDir, () => Directory.GetFiles(oldSaveDir)))
                {
                    string fileName = Path.GetFileName(src);
                    if (IsActualSaveFileName(fileName, oldEngine, newEngine))
                        CopyLocalFile(src, Path.Combine(newEffective, fileName));
                }
            }
        }

        if (!oldEffectiveExists)
            return;

        // 1. Preserve all standard base-game save folders (even if the currently selected mod's
        //    SaveFolder has not been created yet).
        string[] standardSaveSubs = ["SaveData", "save", "Savedata", "SAVE"];
        foreach (string sub in standardSaveSubs)
        {
            string candidate = Path.Combine(oldEffective, sub);
            CopyDirFiles(candidate, Path.Combine(newEffective, sub));
        }

        // 2. Preserve all INI-configured custom save subfolders (e.g. SaveDataCN / mod SaveFolder).
        //    DiscoverConfiguredSaveFolders excludes oldEffective itself so old game files are never copied.
        foreach (string configuredDir in configuredDirs)
        {
            string relConfigured = Path.GetRelativePath(oldEffective, configuredDir);
            if (!relConfigured.StartsWith("..", StringComparison.Ordinal) &&
                !Path.IsPathRooted(relConfigured) &&
                relConfigured != ".")
            {
                CopyDirFiles(configuredDir, Path.Combine(newEffective, relConfigured));
            }
        }

        // 3. Preserve top-level loose save files from both oldEffective and (for wrapped games) oldGameFull.
        //    Copy the active loose source first so it always takes precedence over the inactive source
        //    and over any bundled replacement files, while never overwriting local saves already copied
        //    into newSaveDir by steps 1-2.
        bool replacementUsesSubfolder = newSaveInsideStaged && !newSameAsRoot && Directory.Exists(newSaveDir);
        if (!replacementUsesSubfolder && newEngine == GameEngine.System4 && newSaveInsideStaged && !newSameAsRoot)
        {
            string? configured = GameLibrary.ReadSystem4SaveFolder(newEffective);
            if (!string.IsNullOrWhiteSpace(configured) &&
                !configured.Equals("SaveData", StringComparison.OrdinalIgnoreCase))
            {
                replacementUsesSubfolder = true;
            }
        }
        string looseDestDir = (oldSameAsRoot && replacementUsesSubfolder) ? newSaveDir : newEffective;
        void CopyLooseSavesFrom(string srcDir)
        {
            if (!ExistingDirectory(srcDir))
                return;
            foreach (string src in ReadExisting(srcDir, () => Directory.GetFiles(srcDir)))
            {
                string fileName = Path.GetFileName(src);
                if (!GameLibrary.IsLooseSaveFileName(fileName, oldEngine))
                    continue;
                CopyLocalFile(src, Path.Combine(looseDestDir, fileName));
            }
        }
        bool hasDistinctOuter = !string.Equals(oldGameFull, oldEffective, StringComparison.OrdinalIgnoreCase);
        bool outerIsActive = hasDistinctOuter &&
                             string.Equals(oldSaveDir, oldGameFull, StringComparison.OrdinalIgnoreCase);
        if (outerIsActive)
        {
            CopyLooseSavesFrom(oldGameFull);
            CopyLooseSavesFrom(oldEffective);
        }
        else
        {
            CopyLooseSavesFrom(oldEffective);
            if (hasDistinctOuter)
                CopyLooseSavesFrom(oldGameFull);
        }

        // 4. Preserve the active oldSaveDir (if it is an existing subdirectory inside oldGameDir),
        //    and migrate it into newSaveDir when no local saves were already copied there
        //    (so non-save files like crash.log or bundled saves never block active save migration).
        //    When switching to a different save folder that already has its own saves (e.g. parent
        //    Profiles -> populated child Profiles/Classic), keep both folders unmixed AND write a
        //    recoverable pre-reinstall backup ZIP into <dataRoot>/backups/ for one-click restore.
        if (oldSaveInsideOldGame && !oldSameAsRoot && ExistingDirectory(oldSaveDir))
        {
            string oldRelSave = Path.GetRelativePath(oldEffective, oldSaveDir);
            if (!oldRelSave.StartsWith("..", StringComparison.Ordinal) &&
                !Path.IsPathRooted(oldRelSave) &&
                oldRelSave != ".")
            {
                CopyDirFiles(oldSaveDir, Path.Combine(newEffective, oldRelSave));
            }
            if (newSaveInsideStaged && !newSameAsRoot && !copiedLocalSaveToNewSaveDir)
            {
                CopyDirFiles(oldSaveDir, newSaveDir);
            }
            else if (newSaveInsideStaged && !newSameAsRoot && copiedLocalSaveToNewSaveDir)
            {
                string newRelSave = Path.GetRelativePath(newEffective, newSaveDir);
                if (!string.Equals(oldRelSave, newRelSave, StringComparison.OrdinalIgnoreCase))
                {
                    TryWritePreReinstallBackupZip(dataRoot, Path.GetFileName(oldGameFull), oldSaveDir, oldEffective, newRelSave, configuredDirs, oldEngine, newEngine);
                }
            }
        }
    }

    private static void TryWritePreReinstallBackupZip(
        string dataRoot,
        string gameId,
        string oldSaveDir,
        string oldEffective,
        string newRelSave,
        IReadOnlyList<string> configuredDirs,
        GameEngine oldEngine,
        GameEngine newEngine)
    {
        try
        {
            string oldSaveFull = Path.GetFullPath(oldSaveDir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
            string oldSavePrefix = oldSaveFull + Path.DirectorySeparatorChar;
            var excludedChildPrefixes = new List<string>();

            void ExcludeChildDir(string dir)
            {
                string full = Path.GetFullPath(dir).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar);
                if (full.StartsWith(oldSavePrefix, StringComparison.OrdinalIgnoreCase))
                    excludedChildPrefixes.Add(full + Path.DirectorySeparatorChar);
            }

            ExcludeChildDir(Path.Combine(oldEffective, newRelSave));
            foreach (string cfg in configuredDirs)
                ExcludeChildDir(cfg);

            var filesToPack = new List<(string FullPath, string RelPath)>();
            bool hasSave = false;
            foreach (string src in Directory.EnumerateFiles(oldSaveFull, "*", SearchOption.AllDirectories))
            {
                string srcFull = Path.GetFullPath(src);
                if (excludedChildPrefixes.Any(p => srcFull.StartsWith(p, StringComparison.OrdinalIgnoreCase)))
                    continue;
                string rel = Path.GetRelativePath(oldSaveFull, srcFull).Replace('\\', '/');
                filesToPack.Add((srcFull, rel));
                string name = Path.GetFileName(srcFull);
                if (GameLibrary.IsLooseSaveFileName(name, oldEngine) ||
                    GameLibrary.IsLooseSaveFileName(name, newEngine) ||
                    name.EndsWith(".xpe", StringComparison.OrdinalIgnoreCase) ||
                    name.EndsWith(".dat", StringComparison.OrdinalIgnoreCase))
                {
                    hasSave = true;
                }
            }
            if (!hasSave || filesToPack.Count == 0)
                return;

            string backupsDir = PortablePaths.GetSavesBackupDirectory(dataRoot);
            Directory.CreateDirectory(backupsDir);
            string safeName = string.Concat(gameId.Select(c => Path.GetInvalidFileNameChars().Contains(c) ? '_' : c));
            string zipPath = Path.Combine(backupsDir, $"{safeName}-pre-reinstall-{DateTime.UtcNow:yyyyMMdd-HHmmss}.zip");
            string tmpZip = zipPath + ".tmp";
            if (File.Exists(tmpZip))
                File.Delete(tmpZip);
            using (ZipArchive archive = ZipFile.Open(tmpZip, ZipArchiveMode.Create))
            {
                foreach ((string fullPath, string relPath) in filesToPack)
                    archive.CreateEntryFromFile(fullPath, relPath, CompressionLevel.Optimal);
            }
            File.Move(tmpZip, zipPath, overwrite: true);
        }
        catch
        {
            // Non-fatal: the original save directory is already preserved on disk inside the game folder.
        }
    }

    /// <summary>
    /// Recovers any reinstall that was interrupted mid-swap (a <c>reinstall-prev-*</c>
    /// directory exists in staging while its original game folder is missing) and cleans up
    /// orphaned <c>online-*</c> staging directories when no install is active.
    /// </summary>
    public static int RecoverInterruptedReinstalls(string dataRoot)
    {
        if (Volatile.Read(ref _activeInstalls) > 0)
            return 0;

        string stagingRoot = Path.Combine(Path.GetFullPath(dataRoot), ".staging");
        if (!Directory.Exists(stagingRoot))
            return 0;

        string gamesDir = Path.Combine(Path.GetFullPath(dataRoot), "games");

        int recovered = 0;
        foreach (string dir in Directory.EnumerateDirectories(stagingRoot))
        {
            string name = Path.GetFileName(dir);
            if (name.StartsWith(ReinstallRecoveryPrefix, StringComparison.OrdinalIgnoreCase) &&
                name.Length > ReinstallRecoveryPrefix.Length + 33 &&
                name[name.Length - 33] == '-')
            {
                string installId = name[ReinstallRecoveryPrefix.Length..];
                if (IsCrossProcessLockHeld(Path.Combine(stagingRoot, $".online-{installId}.lock")))
                    continue;
                string originalName = name.Substring(ReinstallRecoveryPrefix.Length, name.Length - ReinstallRecoveryPrefix.Length - 33);
                string targetDir = Path.Combine(gamesDir, originalName);
                try
                {
                    Directory.CreateDirectory(gamesDir);
                    if (!Directory.Exists(targetDir) && !GameLibrary.IsReparsePoint(targetDir))
                    {
                        Directory.Move(dir, targetDir);
                        recovered++;
                    }
                    else
                    {
                        GameLibrary.SafeDeleteTree(dir);
                    }
                }
                catch
                {
                    // Leave untouched if another process currently holds a handle.
                }
                continue;
            }

            if (name.StartsWith("online-", StringComparison.OrdinalIgnoreCase))
            {
                string lockPath = Path.Combine(stagingRoot, $".{name}.lock");
                if (IsCrossProcessLockHeld(lockPath))
                    continue;
                try { GameLibrary.SafeDeleteTree(dir); } catch { }
                try { if (File.Exists(lockPath)) File.Delete(lockPath); } catch { }
            }
        }
        return recovered;
    }

    private static bool IsCrossProcessLockHeld(string lockPath)
    {
        try
        {
            using var probe = new FileStream(lockPath, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
            return false;
        }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
        {
            return false;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            // If we cannot inspect the lock, do not move or delete potentially live data.
            return true;
        }
    }

    public static List<OnlineCatalogItem> ParseCatalogJson(string json)
    {
        var items = new List<OnlineCatalogItem>();
        using JsonDocument doc = JsonDocument.Parse(json);
        JsonElement root = doc.RootElement;
        JsonElement list = root.ValueKind == JsonValueKind.Array
            ? root
            : (root.TryGetProperty("games", out JsonElement games) && games.ValueKind == JsonValueKind.Array
                ? games
                : default);

        if (list.ValueKind != JsonValueKind.Array)
            return items;

        foreach (JsonElement el in list.EnumerateArray())
        {
            string id = el.TryGetProperty("id", out var idEl) ? idEl.GetString() ?? "" : "";
            string title = el.TryGetProperty("title", out var tEl) ? tEl.GetString() ?? id : id;
            string summary = el.TryGetProperty("summary", out var sEl) ? sEl.GetString() ?? "" : "";
            string engine = el.TryGetProperty("engine", out var eEl) ? eEl.GetString() ?? "System 4" : "System 4";
            long size = el.TryGetProperty("size", out var szEl) && szEl.TryGetInt64(out long v) ? v : 0;
            if (!string.IsNullOrWhiteSpace(id))
                items.Add(new OnlineCatalogItem(id, title, summary, engine, size));
        }
        return items;
    }

    private static bool IsSafeRelativeManifestPath(string relPath)
    {
        if (string.IsNullOrWhiteSpace(relPath) || relPath.StartsWith('/') || relPath.Contains('\0') || relPath.Contains(':'))
            return false;
        foreach (string segment in relPath.Split('/'))
        {
            if (segment.Length == 0 || segment == "." || segment == "..")
                return false;
        }
        return true;
    }
}
