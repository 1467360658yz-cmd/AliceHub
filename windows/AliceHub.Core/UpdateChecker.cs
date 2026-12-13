using System.Text.Json;
using System.Text.RegularExpressions;

namespace AliceHub.Core;

public sealed record UpdateReleaseInfo(string TagName, string AssetName, string DownloadUrl, long SizeBytes, string HtmlUrl,
    string Title = "", string Notes = "", string? Sha256 = null);

public enum UpdateCheckStatus { MissingCommit, NoWindowsPackage, CannotCompare, LatestRelease, UpdateAvailable, UpToDate }

public sealed record UpdateCheckResult(bool UpdateAvailable, string CurrentCommit, UpdateReleaseInfo? LatestRelease, UpdateCheckStatus Status)
{
    public bool ComparisonSucceeded { get; init; }
    public string Message => GetMessage("en");

    public string GetMessage(string lang) => Status switch
    {
        UpdateCheckStatus.MissingCommit => Strings.T(lang, "当前构建没有提交信息。",
            "Current build commit metadata is unavailable.", "現在のビルドのコミット情報がありません。"),
        UpdateCheckStatus.NoWindowsPackage => Strings.T(lang, "最新版本没有 Windows x64 安装包。",
            "No Windows x64 package found in the latest release yet.", "最新リリースに Windows x64 パッケージがありません。"),
        UpdateCheckStatus.CannotCompare => Strings.T(lang, "无法比较版本。",
            "Unable to compare release version.", "リリースのバージョンを比較できません。"),
        UpdateCheckStatus.LatestRelease => Strings.T(lang, $"最新版本：{LatestRelease?.TagName}",
            $"Latest release: {LatestRelease?.TagName}", $"最新リリース：{LatestRelease?.TagName}"),
        UpdateCheckStatus.UpdateAvailable => Strings.T(lang, $"有新版本：{LatestRelease?.TagName}",
            $"New version available: {LatestRelease?.TagName}", $"新しいバージョンがあります：{LatestRelease?.TagName}"),
        _ => Strings.T(lang, $"已是最新版本（{CurrentCommit[..7]}）。",
            $"Up to date ({CurrentCommit[..7]}).", $"最新版です（{CurrentCommit[..7]}）。"),
    };
}

public static class UpdateChecker
{
    public const string RepoApiBase = "https://api.github.com/repos/TomorrowX6/AliceHub";
    public const string InstallerSuffix = "-windows-x86_64-setup.exe";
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

    public static UpdateReleaseInfo? ParseLatestReleaseJson(string json, string? assetSuffix = null)
    {
        using JsonDocument doc = JsonDocument.Parse(json);
        JsonElement root = doc.RootElement;
        if (!root.TryGetProperty("tag_name", out JsonElement tagEl))
            return null;
        string? tag = tagEl.GetString();
        if (string.IsNullOrWhiteSpace(tag))
            return null;

        string? releaseUrl = ReadString(root, "html_url");
        string htmlUrl = IsHttpsUrl(releaseUrl) ? releaseUrl!
            : $"https://github.com/TomorrowX6/AliceHub/releases/tag/{Uri.EscapeDataString(tag)}";
        string? title = ReadString(root, "name");
        string notes = ReadString(root, "body")?.Trim() ?? "";

        if (root.TryGetProperty("assets", out JsonElement assets) && assets.ValueKind == JsonValueKind.Array)
        {
            UpdateReleaseInfo? portable = null;
            foreach (JsonElement asset in assets.EnumerateArray())
            {
                string? name = asset.TryGetProperty("name", out JsonElement nameEl) ? nameEl.GetString() : null;
                if (string.IsNullOrWhiteSpace(name) || !(name.EndsWith(assetSuffix ?? WindowsAssetSuffix, StringComparison.OrdinalIgnoreCase)
                    || (assetSuffix is null && name.EndsWith(InstallerSuffix, StringComparison.OrdinalIgnoreCase)))
                    || name.Contains("..", StringComparison.Ordinal) || !AppUpdater.IsSafePathComponent(name))
                    continue;
                string? url = ReadString(asset, "browser_download_url");
                long size = asset.TryGetProperty("size", out JsonElement sizeEl) && sizeEl.TryGetInt64(out long sz) ? sz : 0;
                string? digest = ReadString(asset, "digest");
                string? sha256 = digest is not null && Regex.IsMatch(digest, @"\Asha256:[0-9a-f]{64}\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)
                    ? digest[7..] : null;
                if (!IsHttpsUrl(url))
                    continue;
                var info = new UpdateReleaseInfo(tag, name, url!, size, htmlUrl,
                    string.IsNullOrWhiteSpace(title) ? $"AliceHub {tag}" : title.Trim(), notes, sha256);
                if (assetSuffix is not null || name.EndsWith(InstallerSuffix, StringComparison.OrdinalIgnoreCase))
                    return info;
                portable ??= info;
            }
            return portable;
        }

        return null;
    }

    private static string? ReadString(JsonElement obj, string property) =>
        obj.TryGetProperty(property, out JsonElement value) && value.ValueKind == JsonValueKind.String ? value.GetString() : null;

    private static bool IsHttpsUrl(string? url) =>
        Uri.TryCreate(url, UriKind.Absolute, out Uri? uri) && uri.Scheme == Uri.UriSchemeHttps;

    public static bool ShouldNotifyUpdate(UpdateCheckResult result, string? ignoredTag) =>
        result.UpdateAvailable && result.LatestRelease is { } release
        && !string.Equals(release.TagName, ignoredTag, StringComparison.OrdinalIgnoreCase);

    public static string FormatReleaseNotes(string? markdown)
    {
        if (string.IsNullOrWhiteSpace(markdown))
            return "";

        string notes = markdown.ReplaceLineEndings("\n");
        notes = Regex.Replace(notes, @"(?m)^[ \t]*#{1,6}[ \t]+", "");
        notes = Regex.Replace(notes, @"!?\[([^\]\n]+)\]\([^\s)]+(?:[ \t]+""[^""\n]*"")?\)", "$1");
        notes = Regex.Replace(notes, @"(?m)^[ \t]*[-+*][ \t]+", "• ");
        notes = Regex.Replace(notes, @"(?m)[ \t]+$", "");
        return Regex.Replace(notes, @"\n{3,}", "\n\n").Trim();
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
            return new UpdateCheckResult(false, currentCommit, null, UpdateCheckStatus.MissingCommit);

        using var req = new HttpRequestMessage(HttpMethod.Get, $"{RepoApiBase}/releases/latest");
        req.Headers.UserAgent.ParseAdd("AliceHub-WinUI/1.0");
        using HttpResponseMessage resp = await http.SendAsync(req, ct);
        resp.EnsureSuccessStatusCode();

        string releaseJson = await resp.Content.ReadAsStringAsync(ct);
        UpdateReleaseInfo? release = ParseLatestReleaseJson(releaseJson);
        if (release is null)
            return new UpdateCheckResult(false, currentCommit, null, UpdateCheckStatus.NoWindowsPackage);

        string? compareUrl = BuildCompareUrl(currentCommit, release.TagName);
        if (compareUrl is null)
            return new UpdateCheckResult(false, currentCommit, release, UpdateCheckStatus.CannotCompare);

        using var cmpReq = new HttpRequestMessage(HttpMethod.Get, compareUrl);
        cmpReq.Headers.UserAgent.ParseAdd("AliceHub-WinUI/1.0");
        using HttpResponseMessage cmpResp = await http.SendAsync(cmpReq, ct);
        if (!cmpResp.IsSuccessStatusCode)
            return new UpdateCheckResult(false, currentCommit, release, UpdateCheckStatus.LatestRelease);

        string cmpJson = await cmpResp.Content.ReadAsStringAsync(ct);
        bool behind = IsCompareBehind(cmpJson);
        return new UpdateCheckResult(behind, currentCommit, release, behind ? UpdateCheckStatus.UpdateAvailable : UpdateCheckStatus.UpToDate)
            with { ComparisonSucceeded = true };
    }
}
