using System.Security.Cryptography;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record OnlineCatalogItem(string Id, string Title, string Summary, string Engine, long SizeBytes);

public sealed record OnlineManifestFile(string RelativePath, string DownloadUrl, long SizeBytes, string ExpectedSha256, bool ExtractZip);

public static class BinaryInstaller
{
    public const string DefaultCatalogUrl = "https://store.000.moe/catalog.json";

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

    public static async Task<List<OnlineCatalogItem>> FetchCatalogAsync(HttpClient http, string? catalogUrl = null, CancellationToken ct = default)
    {
        string url = string.IsNullOrWhiteSpace(catalogUrl) ? DefaultCatalogUrl : catalogUrl;
        using HttpResponseMessage resp = await http.GetAsync(url, ct);
        resp.EnsureSuccessStatusCode();
        string json = await resp.Content.ReadAsStringAsync(ct);
        return ParseCatalogJson(json);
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
}
