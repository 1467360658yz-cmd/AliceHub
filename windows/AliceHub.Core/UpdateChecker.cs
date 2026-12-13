using System.Text.Json;

namespace AliceHub.Core;

public sealed record UpdateReleaseInfo(string TagName, string AssetName, string DownloadUrl, long SizeBytes, string HtmlUrl);

public sealed record UpdateCheckResult(bool UpdateAvailable, string CurrentCommit, UpdateReleaseInfo? LatestRelease, string Message);

public static class UpdateChecker
{
    public const string RepoApiBase = "https://api.github.com/repos/TomorrowX6/AliceHub";
    public const string WindowsAssetSuffix = "windows-x86_64.zip";

    public static bool IsValidCommitSha(string? commit)
    {
        if (string.IsNullOrWhiteSpace(commit) || commit.Length != 40)
            return false;
        foreach (char c in commit)
        {
            bool isHex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
            if (!isHex)
                return false;
        }
        return true;
    }

    public static UpdateReleaseInfo? ParseLatestReleaseJson(string json, string assetSuffix = WindowsAssetSuffix)
    {
        using JsonDocument doc = JsonDocument.Parse(json);
        JsonElement root = doc.RootElement;
        if (!root.TryGetProperty("tag_name", out JsonElement tagEl))
            return null;
        string? tag = tagEl.GetString();
        if (string.IsNullOrWhiteSpace(tag))
            return null;

        string htmlUrl = root.TryGetProperty("html_url", out JsonElement htmlEl)
            ? htmlEl.GetString() ?? $"https://github.com/TomorrowX6/AliceHub/releases/tag/{tag}"
            : $"https://github.com/TomorrowX6/AliceHub/releases/tag/{tag}";

        if (root.TryGetProperty("assets", out JsonElement assets) && assets.ValueKind == JsonValueKind.Array)
        {
            foreach (JsonElement asset in assets.EnumerateArray())
            {
                string? name = asset.TryGetProperty("name", out JsonElement nameEl) ? nameEl.GetString() : null;
                if (string.IsNullOrWhiteSpace(name) || !name.EndsWith(assetSuffix, StringComparison.OrdinalIgnoreCase))
                    continue;
                string? url = asset.TryGetProperty("browser_download_url", out JsonElement urlEl) ? urlEl.GetString() : null;
                long size = asset.TryGetProperty("size", out JsonElement sizeEl) && sizeEl.TryGetInt64(out long sz) ? sz : 0;
                if (!string.IsNullOrWhiteSpace(url))
                    return new UpdateReleaseInfo(tag, name, url, size, htmlUrl);
            }
        }

        return null;
    }

    public static string? BuildCompareUrl(string currentCommit, string targetTag)
    {
        if (!IsValidCommitSha(currentCommit) || string.IsNullOrWhiteSpace(targetTag))
            return null;
        return $"{RepoApiBase}/compare/{Uri.EscapeDataString(targetTag)}...{currentCommit}";
    }

    public static bool IsCompareBehind(string compareJson)
    {
        using JsonDocument doc = JsonDocument.Parse(compareJson);
        if (doc.RootElement.TryGetProperty("status", out JsonElement statusEl))
        {
            string? status = statusEl.GetString();
            return string.Equals(status, "behind", StringComparison.OrdinalIgnoreCase) ||
                   string.Equals(status, "diverged", StringComparison.OrdinalIgnoreCase);
        }
        return false;
    }

    public static async Task<UpdateCheckResult> CheckForUpdatesAsync(HttpClient http, string currentCommit, CancellationToken ct = default)
    {
        if (!IsValidCommitSha(currentCommit))
            return new UpdateCheckResult(false, currentCommit, null, "Current build commit metadata is unavailable.");

        using var req = new HttpRequestMessage(HttpMethod.Get, $"{RepoApiBase}/releases/latest");
        req.Headers.UserAgent.ParseAdd("AliceHub-WinUI/1.0");
        using HttpResponseMessage resp = await http.SendAsync(req, ct);
        resp.EnsureSuccessStatusCode();

        string releaseJson = await resp.Content.ReadAsStringAsync(ct);
        UpdateReleaseInfo? release = ParseLatestReleaseJson(releaseJson);
        if (release is null)
            return new UpdateCheckResult(false, currentCommit, null, "No Windows x64 package found in the latest release yet.");

        string? compareUrl = BuildCompareUrl(currentCommit, release.TagName);
        if (compareUrl is null)
            return new UpdateCheckResult(false, currentCommit, release, "Unable to compare release version.");

        using var cmpReq = new HttpRequestMessage(HttpMethod.Get, compareUrl);
        cmpReq.Headers.UserAgent.ParseAdd("AliceHub-WinUI/1.0");
        using HttpResponseMessage cmpResp = await http.SendAsync(cmpReq, ct);
        if (!cmpResp.IsSuccessStatusCode)
            return new UpdateCheckResult(false, currentCommit, release, $"Latest release: {release.TagName}");

        string cmpJson = await cmpResp.Content.ReadAsStringAsync(ct);
        bool behind = IsCompareBehind(cmpJson);
        return behind
            ? new UpdateCheckResult(true, currentCommit, release, $"New version available: {release.TagName}")
            : new UpdateCheckResult(false, currentCommit, release, $"Up to date ({currentCommit[..7]}).");
    }
}
