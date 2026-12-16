using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record AllCgSavePack(
    string GameId,
    string Engine,
    string Key,
    long Size,
    string Sha256,
    int FileCount,
    IReadOnlyList<string> Files,
    string Source,
    string DownloadUrl);

public sealed record AllCgSaveManifest(
    int Version,
    string UpdatedAt,
    int Count,
    long TotalBytes,
    IReadOnlyList<AllCgSavePack> Packs)
{
    public AllCgSavePack? FindPack(string? gameId)
    {
        string? normalized = AllCgSaveCatalog.NormalizeGameId(gameId);
        if (normalized is null)
            return null;
        foreach (AllCgSavePack pack in Packs)
        {
            if (string.Equals(pack.GameId, normalized, StringComparison.OrdinalIgnoreCase))
                return pack;
        }
        return null;
    }
}

public sealed record AllCgSaveInstallResult(
    int ImportedFileCount,
    IReadOnlyList<string> ImportedFiles,
    SaveBackup? Backup,
    string? BackupPath,
    int OverwrittenCount);

public static class AllCgSaveCatalog
{
    public const string ManifestSlug = "allcgsaves";
    public const string ManifestCacheFileName = "allcgsaves_manifest.json";
    public const long MaxPackBytes = 64L * 1024 * 1024;
    public const int MaxManifestBytes = 4 * 1024 * 1024;
    public const int MaxExtractedFiles = 256;
    public static readonly TimeSpan CacheTtl = TimeSpan.FromMinutes(5);

    private static readonly HashSet<string> Rance10MirrorFileNames = new(
        OfflineSaveEditor.UnlockFiles.Append("CommonSystemData.sav"),
        StringComparer.OrdinalIgnoreCase);

    private static readonly object CacheLock = new();
    private static readonly Dictionary<string, CachedManifest> ManifestCache = new(StringComparer.OrdinalIgnoreCase);

    private sealed record CachedManifest(AllCgSaveManifest Manifest, DateTimeOffset ExpiresUtc);

    public static string GetDefaultManifestCachePath(string dataRoot)
    {
        ArgumentException.ThrowIfNullOrWhiteSpace(dataRoot);
        return Path.Combine(PortablePaths.GetCacheDirectory(dataRoot), ManifestCacheFileName);
    }

    public static bool IsOnlineConsentGranted(AppSettings? settings) =>
        settings is { OnlineFeaturesEnabled: true, OnlineInstallAgreementAccepted: true };

    public static string? NormalizeGameId(string? id)
    {
        if (string.IsNullOrWhiteSpace(id))
            return null;
        string normalized = id.Trim().ToLowerInvariant();
        return normalized == "escalayer_reboot" ? "escalayerreboot" : normalized;
    }

    public static string? ResolveGameId(GameEntry? game)
    {
        if (game is null)
            return null;
        string? raw = !string.IsNullOrWhiteSpace(game.CatalogGameId)
            ? game.CatalogGameId
            : GameCatalogMetadata.MatchCatalogGameId(game.FolderPath, game.Title, game.Engine);
        return NormalizeGameId(raw);
    }

    public static string BuildManifestUrl(string? cdnBaseUrl = null) =>
        $"{NormalizeBaseUrl(cdnBaseUrl)}/{ManifestSlug}/manifest.json";

    public static string BuildPayloadUrl(string key, string? cdnBaseUrl = null)
    {
        if (!IsSafeFlatKey(key))
            throw new ArgumentException($"Unsafe all-CG save object key: '{key}'.", nameof(key));
        return $"{NormalizeBaseUrl(cdnBaseUrl)}/{ManifestSlug}/files/{Uri.EscapeDataString(key)}";
    }

    public static void ClearCache()
    {
        lock (CacheLock)
            ManifestCache.Clear();
    }

    public static AllCgSaveManifest ParseManifest(string json, string? cdnBaseUrl = null)
    {
        if (string.IsNullOrWhiteSpace(json))
            throw new InvalidDataException("All-CG save manifest is empty.");
        if (Encoding.UTF8.GetByteCount(json) > MaxManifestBytes)
            throw new InvalidDataException("All-CG save manifest exceeds the maximum allowed size.");

        using JsonDocument doc = JsonDocument.Parse(json);
        JsonElement root = doc.RootElement;
        if (root.ValueKind != JsonValueKind.Object)
            throw new InvalidDataException("All-CG save manifest root must be a JSON object.");

        if (!root.TryGetProperty("version", out JsonElement versionEl) ||
            versionEl.ValueKind != JsonValueKind.Number ||
            !versionEl.TryGetInt32(out int version) ||
            version < 1)
        {
            throw new InvalidDataException("All-CG save manifest has an invalid or missing version.");
        }

        string updatedAt = root.TryGetProperty("updatedAt", out JsonElement updatedEl) &&
                           updatedEl.ValueKind == JsonValueKind.String
            ? (updatedEl.GetString() ?? string.Empty).Trim()
            : string.Empty;

        if (!root.TryGetProperty("packs", out JsonElement packsEl) || packsEl.ValueKind != JsonValueKind.Array)
            throw new InvalidDataException("All-CG save manifest is missing a valid 'packs' array.");

        var packs = new List<AllCgSavePack>();
        var seenIds = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        long computedTotalBytes = 0;

        foreach (JsonElement item in packsEl.EnumerateArray())
        {
            if (item.ValueKind != JsonValueKind.Object)
                throw new InvalidDataException("Each all-CG save pack entry must be a JSON object.");

            string? rawGameId = item.TryGetProperty("gameId", out JsonElement idEl) && idEl.ValueKind == JsonValueKind.String
                ? idEl.GetString()
                : null;
            string? gameId = NormalizeGameId(rawGameId);
            if (gameId is null || !IsSafeGameId(gameId))
                throw new InvalidDataException($"Invalid all-CG save gameId: '{rawGameId}'.");
            if (!seenIds.Add(gameId))
                throw new InvalidDataException($"Duplicate all-CG save pack gameId: '{gameId}'.");

            string key = item.TryGetProperty("key", out JsonElement keyEl) && keyEl.ValueKind == JsonValueKind.String
                ? (keyEl.GetString() ?? string.Empty).Trim()
                : string.Empty;
            if (!IsSafeFlatKey(key))
                throw new InvalidDataException($"Unsafe all-CG save key for '{gameId}': '{key}'.");

            if (!item.TryGetProperty("size", out JsonElement sizeEl) ||
                sizeEl.ValueKind != JsonValueKind.Number ||
                !sizeEl.TryGetInt64(out long size) ||
                size <= 0 ||
                size > MaxPackBytes)
            {
                throw new InvalidDataException($"Invalid all-CG save size for '{gameId}'.");
            }

            string sha256 = item.TryGetProperty("sha256", out JsonElement shaEl) && shaEl.ValueKind == JsonValueKind.String
                ? (shaEl.GetString() ?? string.Empty).Trim().ToLowerInvariant()
                : string.Empty;
            if (!IsValidSha256(sha256))
                throw new InvalidDataException($"Invalid all-CG save SHA-256 for '{gameId}'.");

            string engine = item.TryGetProperty("engine", out JsonElement engEl) && engEl.ValueKind == JsonValueKind.String
                ? (engEl.GetString() ?? string.Empty).Trim().ToLowerInvariant()
                : string.Empty;

            string source = item.TryGetProperty("source", out JsonElement srcEl) && srcEl.ValueKind == JsonValueKind.String
                ? (srcEl.GetString() ?? string.Empty).Trim()
                : string.Empty;

            var files = new List<string>();
            if (item.TryGetProperty("files", out JsonElement filesEl))
            {
                if (filesEl.ValueKind != JsonValueKind.Array)
                    throw new InvalidDataException($"Invalid 'files' field for '{gameId}'.");
                var seenFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                var seenDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (JsonElement fileEl in filesEl.EnumerateArray())
                {
                    if (fileEl.ValueKind != JsonValueKind.String)
                        throw new InvalidDataException($"Invalid file entry for '{gameId}'.");
                    string rawFileName = (fileEl.GetString() ?? string.Empty).Trim();
                    string validatedPath = ValidateSafeArchiveRelativePath(rawFileName, allowTrailingSlash: false, out _);
                    RegisterArchivePath(validatedPath, isDirectory: false, seenFiles, seenDirs);
                    files.Add(validatedPath);
                }
            }

            int fileCount = files.Count;
            if (item.TryGetProperty("fileCount", out JsonElement countEl))
            {
                if (countEl.ValueKind != JsonValueKind.Number || !countEl.TryGetInt32(out int parsedCount) || parsedCount < 0)
                    throw new InvalidDataException($"Invalid fileCount for '{gameId}'.");
                fileCount = parsedCount > 0 ? parsedCount : files.Count;
            }
            if (fileCount <= 0)
                throw new InvalidDataException($"All-CG save pack '{gameId}' must report at least one file.");

            string downloadUrl = BuildPayloadUrl(key, cdnBaseUrl);
            packs.Add(new AllCgSavePack(
                GameId: gameId,
                Engine: engine,
                Key: key,
                Size: size,
                Sha256: sha256,
                FileCount: fileCount,
                Files: Array.AsReadOnly(files.ToArray()),
                Source: source,
                DownloadUrl: downloadUrl));
            computedTotalBytes = checked(computedTotalBytes + size);
        }

        long totalBytes = root.TryGetProperty("totalBytes", out JsonElement totalEl) &&
                          totalEl.ValueKind == JsonValueKind.Number &&
                          totalEl.TryGetInt64(out long parsedTotal) &&
                          parsedTotal >= 0
            ? parsedTotal
            : computedTotalBytes;

        return new AllCgSaveManifest(
            Version: version,
            UpdatedAt: updatedAt,
            Count: packs.Count,
            TotalBytes: totalBytes,
            Packs: Array.AsReadOnly(packs.ToArray()));
    }

    public static Task<AllCgSaveManifest> FetchManifestAsync(
        HttpClient http,
        AppSettings settings,
        string? cdnBaseUrl = null,
        bool forceRefresh = false,
        CancellationToken ct = default,
        string? diskCachePath = null)
    {
        ArgumentNullException.ThrowIfNull(settings);
        return FetchManifestAsync(http, IsOnlineConsentGranted(settings), cdnBaseUrl, forceRefresh, ct, clock: null, diskCachePath: diskCachePath);
    }

    public static async Task<AllCgSaveManifest> FetchManifestAsync(
        HttpClient http,
        bool onlineConsentGranted,
        string? cdnBaseUrl = null,
        bool forceRefresh = false,
        CancellationToken ct = default,
        TimeProvider? clock = null,
        string? diskCachePath = null)
    {
        ArgumentNullException.ThrowIfNull(http);
        if (!onlineConsentGranted)
            throw new InvalidOperationException("Online features are disabled or the online install agreement has not been accepted.");

        string normalizedBase = NormalizeBaseUrl(cdnBaseUrl);
        TimeProvider effectiveClock = clock ?? TimeProvider.System;
        DateTimeOffset now = effectiveClock.GetUtcNow();

        if (!forceRefresh)
        {
            lock (CacheLock)
            {
                if (ManifestCache.TryGetValue(normalizedBase, out CachedManifest? cached) && now < cached.ExpiresUtc)
                    return cached.Manifest;
            }
        }

        string url = BuildManifestUrl(normalizedBase);
        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, url);
            request.Headers.Accept.ParseAdd("application/json");
            using HttpResponseMessage response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct).ConfigureAwait(false);
            response.EnsureSuccessStatusCode();

            if (response.Content.Headers.ContentLength is long contentLength && contentLength > MaxManifestBytes)
                throw new InvalidDataException($"All-CG save manifest exceeds the maximum allowed size ({MaxManifestBytes} bytes).");

            string json = await ReadCappedUtf8Async(response.Content, MaxManifestBytes, ct).ConfigureAwait(false);
            AllCgSaveManifest manifest = ParseManifest(json, normalizedBase);

            if (!string.IsNullOrWhiteSpace(diskCachePath))
                TryWriteDiskCacheAtomically(diskCachePath, json);

            DateTimeOffset expires = effectiveClock.GetUtcNow() + CacheTtl;
            lock (CacheLock)
                ManifestCache[normalizedBase] = new CachedManifest(manifest, expires);

            return manifest;
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            throw;
        }
        catch (Exception) when (!string.IsNullOrWhiteSpace(diskCachePath))
        {
            if (TryReadDiskCache(diskCachePath, normalizedBase) is { } fallback)
                return fallback;
            throw;
        }
    }

    public static Task DownloadAndVerifyAsync(
        HttpClient http,
        AppSettings settings,
        AllCgSavePack pack,
        string destZipPath,
        IProgress<long>? progress = null,
        CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(settings);
        if (!IsOnlineConsentGranted(settings))
            throw new InvalidOperationException("Online features are disabled or the online install agreement has not been accepted.");
        return DownloadAndVerifyAsync(http, pack, destZipPath, progress, ct);
    }

    public static Task DownloadAndVerifyAsync(
        HttpClient http,
        AllCgSavePack pack,
        string destZipPath,
        CancellationToken ct = default) =>
        DownloadAndVerifyAsync(http, pack, destZipPath, progress: null, ct);

    public static async Task DownloadAndVerifyAsync(
        HttpClient http,
        AllCgSavePack pack,
        string destZipPath,
        IProgress<long>? progress,
        CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(http);
        ArgumentNullException.ThrowIfNull(pack);
        if (string.IsNullOrWhiteSpace(destZipPath))
            throw new ArgumentException("Destination ZIP path is required.", nameof(destZipPath));
        if (pack.Size <= 0 || pack.Size > MaxPackBytes)
            throw new InvalidDataException($"Invalid all-CG save pack size: {pack.Size}.");
        if (!IsValidSha256(pack.Sha256))
            throw new InvalidDataException("Invalid expected SHA-256 digest.");
        if (!Uri.TryCreate(pack.DownloadUrl, UriKind.Absolute, out Uri? uri) ||
            (uri.Scheme != Uri.UriSchemeHttp && uri.Scheme != Uri.UriSchemeHttps))
        {
            throw new InvalidDataException($"Invalid all-CG save download URL: '{pack.DownloadUrl}'.");
        }

        string fullDest = Path.GetFullPath(destZipPath);
        string? dir = Path.GetDirectoryName(fullDest);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);

        string tempPath = fullDest + $".part-{Guid.NewGuid():N}";
        string expectedSha = pack.Sha256.Trim().ToLowerInvariant();

        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, uri);
            using HttpResponseMessage response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct).ConfigureAwait(false);
            response.EnsureSuccessStatusCode();

            if (response.Content.Headers.ContentLength is long contentLength)
            {
                if (contentLength > MaxPackBytes)
                    throw new InvalidDataException($"Payload exceeds maximum allowed size ({MaxPackBytes} bytes).");
                if (contentLength != pack.Size)
                    throw new InvalidDataException($"Payload size mismatch: expected {pack.Size} bytes, server reported {contentLength} bytes.");
            }

            long totalWritten = 0;
            using IncrementalHash sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);

            await using (Stream input = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false))
            await using (var output = new FileStream(tempPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, 64 * 1024, useAsync: true))
            {
                byte[] buffer = new byte[64 * 1024];
                int read;
                while ((read = await input.ReadAsync(buffer, ct).ConfigureAwait(false)) > 0)
                {
                    if (totalWritten + read > MaxPackBytes)
                        throw new InvalidDataException($"Payload exceeds maximum allowed size ({MaxPackBytes} bytes).");
                    if (totalWritten + read > pack.Size)
                        throw new InvalidDataException($"Payload exceeds expected size of {pack.Size} bytes.");

                    await output.WriteAsync(buffer.AsMemory(0, read), ct).ConfigureAwait(false);
                    sha.AppendData(buffer, 0, read);
                    totalWritten += read;
                    progress?.Report(totalWritten);
                }
                await output.FlushAsync(ct).ConfigureAwait(false);
            }

            if (totalWritten != pack.Size)
                throw new InvalidDataException($"Downloaded size mismatch: expected {pack.Size} bytes, received {totalWritten} bytes.");

            string actualSha = Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant();
            if (!string.Equals(actualSha, expectedSha, StringComparison.Ordinal))
                throw new InvalidDataException($"SHA-256 mismatch: expected {expectedSha}, got {actualSha}.");

            File.Move(tempPath, fullDest, overwrite: true);
        }
        catch
        {
            TryDeleteFile(tempPath);
            throw;
        }
    }

    public static Task<AllCgSaveInstallResult> InstallVerifiedZipAsync(
        ISaveManagementService saveService,
        GameEntry game,
        SaveTarget target,
        string verifiedZipPath,
        CancellationToken ct = default) =>
        InstallVerifiedZipAsync(saveService, game, target, verifiedZipPath, pack: null, ct);

    public static async Task<AllCgSaveInstallResult> InstallVerifiedZipAsync(
        ISaveManagementService saveService,
        GameEntry game,
        SaveTarget target,
        string verifiedZipPath,
        AllCgSavePack? pack,
        CancellationToken ct = default)
    {
        ArgumentNullException.ThrowIfNull(saveService);
        ArgumentNullException.ThrowIfNull(game);
        ArgumentNullException.ThrowIfNull(target);
        if (string.IsNullOrWhiteSpace(verifiedZipPath))
            throw new ArgumentException("Verified ZIP path is required.", nameof(verifiedZipPath));

        string fullZip = Path.GetFullPath(verifiedZipPath);
        if (!File.Exists(fullZip))
            throw new FileNotFoundException("Verified all-CG save archive was not found.", fullZip);
        SaveManager.CheckLinks(fullZip);

        string stagingDir = Path.Combine(Path.GetTempPath(), $"alicehub-allcgsave-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stagingDir);

        try
        {
            IReadOnlyList<string> extractedRelatives = await ValidateAndExtractZipAsync(fullZip, stagingDir, ct).ConfigureAwait(false);

            IReadOnlyList<SaveTarget> targets = saveService.ListTargets(game);
            if (!targets.Any(item => item.Id == target.Id))
                throw new ArgumentException("The selected save target does not belong to this game instance.", nameof(target));

            bool isRance10 =
                string.Equals(NormalizeGameId(pack?.GameId), "rance10", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(ResolveGameId(game), "rance10", StringComparison.OrdinalIgnoreCase) ||
                string.Equals(game.TitleKey, "rance10", StringComparison.OrdinalIgnoreCase);

            if (isRance10 && HasOwnedRealSaveDataSubdir(game, target, targets))
            {
                var extractedSet = new HashSet<string>(extractedRelatives, StringComparer.OrdinalIgnoreCase);
                foreach (string relPath in extractedRelatives)
                {
                    ct.ThrowIfCancellationRequested();
                    if (relPath.Contains('/') || !Rance10MirrorFileNames.Contains(relPath))
                        continue;
                    string mirroredRel = $"SaveData/{relPath}";
                    if (extractedSet.Contains(mirroredRel) || extractedSet.Contains("SaveData"))
                        continue;
                    string srcPath = SaveManager.CheckedPath(stagingDir, relPath);
                    string mirrorPath = SaveManager.CheckedPath(stagingDir, mirroredRel);
                    Directory.CreateDirectory(Path.GetDirectoryName(mirrorPath)!);
                    File.Copy(srcPath, mirrorPath, overwrite: false);
                }
            }

            // Preserve validated nested relative paths and non-loose extensions (.qnt, etc.) while
            // still running SaveManagementService ownership, InGameRoot, and symlink checks.
            await File.WriteAllBytesAsync(Path.Combine(stagingDir, SaveImportPaths.FolderMarker), [], ct).ConfigureAwait(false);

            SaveChangePlan plan = await saveService.PlanImportAsync(
                target.Id,
                new SaveImportSource.Directory(stagingDir),
                ct).ConfigureAwait(false);

            SaveBackup? backup = null;
            string? backupPath = null;
            if (saveService.ListFiles(target.Id).Count > 0)
            {
                backup = await saveService.CreateBackupAsync(target.Id, ct).ConfigureAwait(false);
                backupPath = saveService is SaveManagementService concrete
                    ? concrete.GetBackupPath(backup)
                    : backup.Id.Name;
            }

            SaveChangeResult applied = await saveService.ApplyAsync(plan, SaveConflictPolicy.Overwrite, ct).ConfigureAwait(false);
            string[] importedFiles = plan.DestinationFiles.ToArray();

            return new AllCgSaveInstallResult(
                ImportedFileCount: applied.Written,
                ImportedFiles: Array.AsReadOnly(importedFiles),
                Backup: backup,
                BackupPath: backupPath,
                OverwrittenCount: plan.Conflicts.Count);
        }
        finally
        {
            TryDeleteDirectory(stagingDir);
        }
    }

    private static bool HasOwnedRealSaveDataSubdir(GameEntry game, SaveTarget target, IReadOnlyList<SaveTarget> targets)
    {
        if (SaveManager.InGameRoot(target.Directory, game))
            return false;
        string saveDataDir;
        try
        {
            saveDataDir = SaveManager.CheckedPath(target.Directory, "SaveData");
        }
        catch (IOException)
        {
            return false;
        }
        if (!Directory.Exists(saveDataDir))
            return false;
        try
        {
            if ((File.GetAttributes(saveDataDir) & FileAttributes.ReparsePoint) != 0)
                return false;
        }
        catch (IOException)
        {
            return false;
        }
        catch (UnauthorizedAccessException)
        {
            return false;
        }
        return !targets.Any(other =>
            other.Id != target.Id &&
            !SaveManager.SamePath(other.Directory, target.Directory) &&
            SaveManager.IsWithin(other.Directory, target.Directory) &&
            SaveManager.IsWithin(saveDataDir, other.Directory));
    }

    private static async Task<IReadOnlyList<string>> ValidateAndExtractZipAsync(
        string zipPath,
        string stagingDir,
        CancellationToken ct)
    {
        var seenFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var seenDirs = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var extractedRelatives = new List<string>();
        long totalUncompressed = 0;

        using var fs = new FileStream(zipPath, FileMode.Open, FileAccess.Read, FileShare.Read);
        using var zip = new ZipArchive(fs, ZipArchiveMode.Read, leaveOpen: false, entryNameEncoding: Encoding.UTF8);

        foreach (ZipArchiveEntry entry in zip.Entries)
        {
            ct.ThrowIfCancellationRequested();

            string rawName = entry.FullName;
            string validated = ValidateSafeArchiveRelativePath(rawName, allowTrailingSlash: true, out bool isDirectory);
            if (isDirectory)
            {
                if (entry.Length != 0)
                    throw new InvalidDataException($"All-CG save archive directory entry has unexpected payload: '{rawName}'.");
                RegisterArchivePath(validated, isDirectory: true, seenFiles, seenDirs);
                continue;
            }

            if (extractedRelatives.Count >= MaxExtractedFiles)
                throw new InvalidDataException($"All-CG save archive exceeds maximum file count ({MaxExtractedFiles}).");

            RegisterArchivePath(validated, isDirectory: false, seenFiles, seenDirs);

            if (entry.Length > MaxPackBytes)
                throw new InvalidDataException($"All-CG save archive entry exceeds maximum size: '{validated}'.");

            string destPath = SaveManager.CheckedPath(stagingDir, validated);
            string? destParent = Path.GetDirectoryName(destPath);
            if (string.IsNullOrEmpty(destParent))
                throw new InvalidDataException($"Invalid all-CG save archive entry parent: '{rawName}'.");
            if (File.Exists(destParent))
                throw new InvalidDataException($"Path conflict in all-CG save archive: '{validated}'.");
            Directory.CreateDirectory(destParent);
            SaveManager.CheckLinks(destPath);
            if (Directory.Exists(destPath))
                throw new InvalidDataException($"Path conflict in all-CG save archive: '{validated}'.");

            await using Stream entryStream = entry.Open();
            await using var outStream = new FileStream(destPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, 64 * 1024, useAsync: true);
            byte[] buffer = new byte[64 * 1024];
            int read;
            while ((read = await entryStream.ReadAsync(buffer, ct).ConfigureAwait(false)) > 0)
            {
                totalUncompressed += read;
                if (totalUncompressed > MaxPackBytes)
                    throw new InvalidDataException($"All-CG save archive uncompressed size exceeds {MaxPackBytes} bytes.");
                await outStream.WriteAsync(buffer.AsMemory(0, read), ct).ConfigureAwait(false);
            }
            await outStream.FlushAsync(ct).ConfigureAwait(false);
            extractedRelatives.Add(validated);
        }

        if (extractedRelatives.Count == 0)
            throw new InvalidDataException("All-CG save archive is empty.");

        return extractedRelatives;
    }

    private static string ValidateSafeArchiveRelativePath(string rawName, bool allowTrailingSlash, out bool isDirectory)
    {
        isDirectory = false;
        if (string.IsNullOrWhiteSpace(rawName))
            throw new InvalidDataException("All-CG save archive contains an empty entry name.");
        if (rawName.Contains('\\'))
            throw new InvalidDataException($"Unsafe all-CG save archive entry (backslash): '{rawName}'.");
        if (rawName.StartsWith('/') || rawName.Contains(':') || Path.IsPathRooted(rawName))
            throw new InvalidDataException($"Unsafe all-CG save archive entry (rooted path): '{rawName}'.");
        if (rawName.Any(char.IsControl))
            throw new InvalidDataException($"Unsafe all-CG save archive entry (control character): '{rawName}'.");

        string cleaned = rawName;
        if (cleaned.EndsWith('/'))
        {
            if (!allowTrailingSlash)
                throw new InvalidDataException($"Unsafe all-CG save archive entry (trailing slash): '{rawName}'.");
            isDirectory = true;
            cleaned = cleaned[..^1];
            if (cleaned.Length == 0 || cleaned.EndsWith('/'))
                throw new InvalidDataException($"Unsafe all-CG save archive entry path: '{rawName}'.");
        }

        string[] segments = cleaned.Split('/');
        foreach (string seg in segments)
        {
            if (string.IsNullOrEmpty(seg) || seg is "." or ".." || seg.StartsWith('.') ||
                string.Equals(seg, "__MACOSX", StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException($"Unsafe all-CG save archive entry path: '{rawName}'.");
            }
            try
            {
                string validatedSeg = SaveManager.ValidateRelative(seg);
                if (validatedSeg.Contains('/'))
                    throw new InvalidDataException($"Unsafe all-CG save archive entry segment: '{rawName}'.");
            }
            catch (IOException ex)
            {
                throw new InvalidDataException($"Invalid all-CG save archive entry '{rawName}': {ex.Message}", ex);
            }
        }

        try
        {
            return SaveManager.ValidateRelative(cleaned);
        }
        catch (IOException ex)
        {
            throw new InvalidDataException($"Invalid all-CG save archive entry '{rawName}': {ex.Message}", ex);
        }
    }

    private static void RegisterArchivePath(string validatedPath, bool isDirectory,
        HashSet<string> seenFiles, HashSet<string> seenDirs)
    {
        int slash = validatedPath.IndexOf('/');
        while (slash >= 0)
        {
            string prefix = validatedPath[..slash];
            if (seenFiles.Contains(prefix))
                throw new InvalidDataException($"Path conflict in all-CG save archive: '{validatedPath}'.");
            seenDirs.Add(prefix);
            slash = validatedPath.IndexOf('/', slash + 1);
        }

        if (isDirectory)
        {
            if (seenFiles.Contains(validatedPath))
                throw new InvalidDataException($"Path conflict in all-CG save archive: '{validatedPath}'.");
            seenDirs.Add(validatedPath);
        }
        else
        {
            if (seenDirs.Contains(validatedPath))
                throw new InvalidDataException($"Path conflict in all-CG save archive: '{validatedPath}'.");
            if (!seenFiles.Add(validatedPath))
                throw new InvalidDataException($"Duplicate or case-colliding all-CG save archive entry: '{validatedPath}'.");
        }
    }

    private static AllCgSaveManifest? TryReadDiskCache(string cachePath, string normalizedBase)
    {
        try
        {
            string fullPath = Path.GetFullPath(cachePath);
            SaveManager.CheckLinks(fullPath);
            if (!File.Exists(fullPath))
                return null;
            FileAttributes attrs = File.GetAttributes(fullPath);
            if ((attrs & (FileAttributes.ReparsePoint | FileAttributes.Directory)) != 0)
                return null;
            var info = new FileInfo(fullPath);
            if (info.Length <= 0 || info.Length > MaxManifestBytes)
                return null;
            string cachedJson = File.ReadAllText(fullPath, Encoding.UTF8);
            return ParseManifest(cachedJson, normalizedBase);
        }
        catch (Exception)
        {
            return null;
        }
    }

    private static void TryWriteDiskCacheAtomically(string cachePath, string json)
    {
        try
        {
            string fullPath = Path.GetFullPath(cachePath);
            string? parent = Path.GetDirectoryName(fullPath);
            if (string.IsNullOrEmpty(parent))
                return;
            SaveManager.CheckLinks(parent);
            Directory.CreateDirectory(parent);
            if (File.Exists(fullPath) && (File.GetAttributes(fullPath) & FileAttributes.ReparsePoint) != 0)
                return;
            string tempPath = fullPath + $".{Guid.NewGuid():N}.tmp";
            try
            {
                File.WriteAllText(tempPath, json, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
                File.Move(tempPath, fullPath, overwrite: true);
            }
            finally
            {
                TryDeleteFile(tempPath);
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException)
        {
            // Disk cache failure must not fail a valid manifest fetch.
        }
    }

    private static async Task<string> ReadCappedUtf8Async(HttpContent content, int maxBytes, CancellationToken ct)
    {
        await using Stream input = await content.ReadAsStreamAsync(ct).ConfigureAwait(false);
        using var ms = new MemoryStream();
        byte[] buffer = new byte[16 * 1024];
        int read;
        while ((read = await input.ReadAsync(buffer, ct).ConfigureAwait(false)) > 0)
        {
            if (ms.Length + read > maxBytes)
                throw new InvalidDataException($"All-CG save manifest exceeds the maximum allowed size ({maxBytes} bytes).");
            ms.Write(buffer, 0, read);
        }
        return Encoding.UTF8.GetString(ms.GetBuffer(), 0, (int)ms.Length);
    }

    private static string NormalizeBaseUrl(string? cdnBaseUrl) =>
        (string.IsNullOrWhiteSpace(cdnBaseUrl) ? BinaryInstaller.DefaultCdnBaseUrl : cdnBaseUrl).Trim().TrimEnd('/');

    private static bool IsSafeGameId(string gameId) =>
        gameId.Length is > 0 and <= 64 &&
        gameId.All(c => char.IsAsciiLetterOrDigit(c) || c is '_' or '-');

    private static bool IsSafeFlatKey(string key) =>
        !string.IsNullOrWhiteSpace(key) &&
        key.Length <= 128 &&
        !key.StartsWith('.') &&
        !key.EndsWith('.') &&
        !key.EndsWith(' ') &&
        !key.Contains('/') &&
        !key.Contains('\\') &&
        !key.Contains(':') &&
        !key.Contains("..", StringComparison.Ordinal) &&
        !key.Any(c => char.IsControl(c) || "<>\"|?*".Contains(c));

    private static bool IsValidSha256(string sha256) =>
        sha256.Length == 64 && sha256.All(char.IsAsciiHexDigit);

    private static void TryDeleteFile(string path)
    {
        try
        {
            if (File.Exists(path))
                File.Delete(path);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    private static void TryDeleteDirectory(string path)
    {
        try
        {
            GameLibrary.SafeDeleteTree(path);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }
}
