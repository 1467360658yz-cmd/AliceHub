using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record OnlineCatalogItem(string Id, string Title, string Summary, string Engine, long SizeBytes);

public sealed record OnlineManifestFile(string RelativePath, string Key, string DownloadUrl, long SizeBytes, string ExpectedSha256, bool ExtractZip);

public sealed record OnlineManifest(string Slug, string BaseName, IReadOnlyList<OnlineManifestFile> Files, long TotalBytes);

public static class BinaryInstaller
{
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

    public static async Task<string> ComputeSha256Async(string filePath, CancellationToken ct = default)
    {
        await using FileStream fs = new(filePath, FileMode.Open, FileAccess.Read, FileShare.Read, 1024 * 256, useAsync: true);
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
            using IncrementalHash sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
            await using (FileStream output = new(tempPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, 1024 * 256, useAsync: true))
            {
                byte[] buffer = new byte[256 * 1024];
                int read;
                while ((read = await source.ReadAsync(buffer, ct)) > 0)
                {
                    await output.WriteAsync(buffer.AsMemory(0, read), ct);
                    sha.AppendData(buffer, 0, read);
                    written += read;
                }
                await output.FlushAsync(ct);
            }

            if (expectedSize.HasValue && written != expectedSize.Value)
                throw new IOException($"Staged size mismatch: expected {expectedSize.Value} bytes, wrote {written} bytes.");

            if (!string.IsNullOrWhiteSpace(expectedSha256))
            {
                string actual = Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant();
                if (!actual.Equals(expectedSha256.Trim(), StringComparison.OrdinalIgnoreCase))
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

    public static async Task<OnlineManifest> FetchManifestAsync(
        HttpClient http,
        string slug,
        string? cdnBaseUrl = null,
        CancellationToken ct = default)
    {
        string url = BuildManifestUrl(slug, cdnBaseUrl);
        using HttpResponseMessage resp = await http.GetAsync(url, ct);
        resp.EnsureSuccessStatusCode();
        string json = await resp.Content.ReadAsStringAsync(ct);
        return ParseManifestJson(json, slug, cdnBaseUrl);
    }

    /// <summary>
    /// Parses the real AliceHub online manifest schema (matching cmake/switch/hub/online_manifest.c):
    /// { "baseName": "...", "files": [ { "path": "...", "key": "...", "size": 123, "sha256": "...", "extract": false } ] }
    /// </summary>
    public static OnlineManifest ParseManifestJson(string json, string slug, string? cdnBaseUrl = null)
    {
        string baseUrl = (string.IsNullOrWhiteSpace(cdnBaseUrl) ? DefaultCdnBaseUrl : cdnBaseUrl).TrimEnd('/');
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
            string key = el.TryGetProperty("key", out var kEl) ? (kEl.GetString() ?? "").TrimStart('/') : relPath;
            long size = el.TryGetProperty("size", out var szEl) && szEl.TryGetInt64(out long s) ? s : -1;
            string sha256 = el.TryGetProperty("sha256", out var shEl) ? (shEl.GetString() ?? "").Trim().ToLowerInvariant() : "";
            bool extract = el.TryGetProperty("extract", out var exEl) && exEl.ValueKind == JsonValueKind.True;

            if (!IsSafeRelativeManifestPath(relPath))
                throw new InvalidOperationException($"Unsafe manifest file path: '{relPath}'.");
            if (size < 0)
                throw new InvalidOperationException($"Invalid file size for '{relPath}'.");
            if (!seen.Add(relPath))
                throw new InvalidOperationException($"Duplicate manifest file path: '{relPath}'.");

            string url = $"{baseUrl}/{slug.Trim('/')}/{key}";
            entries.Add(new OnlineManifestFile(relPath, key, url, size, sha256, extract));
            total += size;
        }

        if (entries.Count == 0)
            throw new InvalidOperationException("Manifest contains no files.");

        return new OnlineManifest(slug, baseName, entries, total);
    }

    public static async Task<GameEntry> InstallFromManifestAsync(
        string dataRoot,
        OnlineManifest manifest,
        Func<OnlineManifestFile, CancellationToken, Task<Stream>> openFileStream,
        IProgress<string>? progress = null,
        CancellationToken ct = default)
    {
        string gamesDir = PortablePaths.GetGamesDirectory(dataRoot);
        string stagingDir = Path.Combine(PortablePaths.GetStagingDirectory(dataRoot), $"online-{manifest.BaseName}-{Guid.NewGuid():N}");
        string targetDir = Path.Combine(gamesDir, manifest.BaseName);

        try
        {
            Directory.CreateDirectory(stagingDir);
            string fullStageRoot = Path.GetFullPath(stagingDir) + Path.DirectorySeparatorChar;

            foreach (OnlineManifestFile file in manifest.Files)
            {
                ct.ThrowIfCancellationRequested();
                progress?.Report($"Downloading {file.RelativePath}...");

                await using Stream src = await openFileStream(file, ct);
                if (file.ExtractZip)
                {
                    string tmpZip = Path.Combine(PortablePaths.GetCacheDirectory(dataRoot), $"{Guid.NewGuid():N}.zip");
                    try
                    {
                        await StageAndVerifyFileAsync(src, tmpZip, file.SizeBytes,
                            string.IsNullOrWhiteSpace(file.ExpectedSha256) ? null : file.ExpectedSha256, ct);
                        using FileStream zfs = new(tmpZip, FileMode.Open, FileAccess.Read, FileShare.Read);
                        using ZipArchive zip = new(zfs, ZipArchiveMode.Read, leaveOpen: false, entryNameEncoding: Encoding.GetEncoding(932));
                        foreach (ZipArchiveEntry entry in zip.Entries)
                        {
                            string norm = entry.FullName.Replace('\\', '/').TrimStart('/');
                            if (string.IsNullOrWhiteSpace(norm) || norm.EndsWith('/'))
                                continue;
                            string dest = Path.GetFullPath(Path.Combine(stagingDir, norm));
                            if (!dest.StartsWith(fullStageRoot, StringComparison.OrdinalIgnoreCase))
                                throw new InvalidOperationException($"Unsafe archive entry: {entry.FullName}");
                            await using Stream entryStream = entry.Open();
                            await StageAndVerifyFileAsync(entryStream, dest, null, null, ct);
                        }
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

            if (Directory.Exists(targetDir))
                GameLibrary.SafeDeleteTree(targetDir);

            Directory.Move(stagingDir, targetDir);

            return new GameEntry
            {
                Id = manifest.BaseName,
                Title = GameLibrary.ReadGameTitle(targetDir) ?? manifest.BaseName,
                FolderPath = targetDir,
                Engine = engine,
                CoverPath = GameLibrary.FindCoverImage(targetDir),
                SaveDirectory = GameLibrary.ResolveSaveDirectory(targetDir, engine),
                IsLinked = false,
                LastModifiedUtc = DateTime.UtcNow,
            };
        }
        catch
        {
            GameLibrary.SafeDeleteTree(stagingDir);
            throw;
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
