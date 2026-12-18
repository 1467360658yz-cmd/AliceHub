using System.Diagnostics;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace AliceHub.Core;

public sealed record AppUpdateProgress(string Stage, long BytesReceived, long TotalBytes, double? Percent);
public sealed record StagedAppUpdate(string TagName, string ZipPath, string ExtractedRoot, string StagingRoot);

public static class AppUpdater
{
    private const string ExecutableName = "AliceHub.exe";
    private static readonly string[] ProtectedNames = ["AliceHub-data", "games", "backups", "saves", "SaveData", "settings.json"];
    private static readonly Regex ReservedWindowsName = new(
        @"\A(?:CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³]) *(?:\.|\z)", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex Sha256Hex = new(
        @"\A[0-9a-f]{64}\z", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

    internal static bool IsSafePathComponent(string name) =>
        !string.IsNullOrWhiteSpace(name) && name[^1] is not ('.' or ' ')
        && !name.Any(c => char.IsControl(c) || "<>:\"/\\|?*~".Contains(c))
        && !ReservedWindowsName.IsMatch(name);

    internal static bool IsValidSha256(string? sha256) =>
        !string.IsNullOrWhiteSpace(sha256) && Sha256Hex.IsMatch(sha256);

    internal static bool IsTrustedReleaseUrl(string? url)
    {
        if (string.IsNullOrWhiteSpace(url) || url.Contains("..", StringComparison.Ordinal))
            return false;
        if (!Uri.TryCreate(url, UriKind.Absolute, out Uri? uri)
            || !string.Equals(uri.Scheme, Uri.UriSchemeHttps, StringComparison.OrdinalIgnoreCase)
            || !uri.IsDefaultPort
            || !string.IsNullOrEmpty(uri.UserInfo)
            || !string.IsNullOrEmpty(uri.Fragment))
        {
            return false;
        }

        string host = uri.Host;
        string path = uri.AbsolutePath;
        if (string.Equals(host, "github.com", StringComparison.OrdinalIgnoreCase))
        {
            const string prefix = "/TomorrowX6/AliceHub/releases/download/";
            return path.StartsWith(prefix, StringComparison.Ordinal) && path.Length > prefix.Length;
        }

        if (string.Equals(host, "store.000.moe", StringComparison.OrdinalIgnoreCase))
            return path.Length > 1;

        return false;
    }

    public static async Task<StagedAppUpdate> DownloadAndStageUpdateAsync(HttpClient http, UpdateReleaseInfo release,
        string dataRoot, IProgress<AppUpdateProgress>? progress = null, CancellationToken ct = default)
    {
        if (!IsSafePathComponent(release.AssetName) || release.AssetName.Contains("..", StringComparison.Ordinal)
            || !release.AssetName.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Invalid update ZIP name.");
        if (!IsValidSha256(release.Sha256))
            throw new InvalidDataException("Update package SHA-256 is required.");
        if (!IsTrustedReleaseUrl(release.DownloadUrl))
            throw new InvalidDataException("Update package URL is not from a trusted release host.");

        string safeTag = IsSafePathComponent(release.TagName) && release.TagName.Length <= 80
            ? release.TagName
            : Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(release.TagName)));
        string staging = Path.GetFullPath(Path.Combine(dataRoot, ".staging", "app-update", safeTag));
        string zip = Path.Combine(staging, release.AssetName);
        string extracted = Path.Combine(staging, "extracted");

        RejectReparsePath(staging);
        Directory.CreateDirectory(staging);
        if (Directory.EnumerateFileSystemEntries(staging).Any())
            throw new IOException($"An update is already staged at {staging}.");

        using (File.Open(Path.Combine(staging, ".stage-lock"), FileMode.CreateNew, FileAccess.Write, FileShare.None)) { }
        try
        {
            long received = await DownloadAsync(http, release, zip, progress, ct).ConfigureAwait(false);
            progress?.Report(new("extract", received, received, null));
            await ExtractAsync(zip, extracted, ct).ConfigureAwait(false);
            string payload = ResolvePayloadRoot(extracted);
            return new StagedAppUpdate(release.TagName, zip, payload, staging);
        }
        catch
        {
            TryDeleteDirectory(staging);
            throw;
        }
    }

    public static async Task<string> DownloadInstallerAsync(HttpClient http, UpdateReleaseInfo release,
        IProgress<AppUpdateProgress>? progress = null, CancellationToken ct = default)
    {
        string name = $"AliceHub-{release.TagName}{UpdateChecker.InstallerSuffix}";
        string url = $"https://github.com/TomorrowX6/AliceHub/releases/download/{Uri.EscapeDataString(release.TagName)}/{name}";
        if (!IsSafePathComponent(name) || name.Contains("..", StringComparison.Ordinal)
            || release.AssetName != name || release.DownloadUrl != url || !IsTrustedReleaseUrl(release.DownloadUrl)
            || release.SizeBytes <= 0 || !IsValidSha256(release.Sha256))
            throw new InvalidDataException("Invalid installer metadata.");

        string staging = Directory.CreateTempSubdirectory("AliceHub-").FullName;
        string installer = Path.Combine(staging, name);
        try
        {
            await DownloadAsync(http, release, installer, progress, ct).ConfigureAwait(false);
            ct.ThrowIfCancellationRequested();
            return installer;
        }
        catch
        {
            TryDeleteDirectory(staging);
            throw;
        }
    }

    private static async Task<long> DownloadAsync(HttpClient http, UpdateReleaseInfo release, string destination,
        IProgress<AppUpdateProgress>? progress, CancellationToken ct)
    {
        if (!IsValidSha256(release.Sha256))
            throw new InvalidDataException("Update package SHA-256 is required.");
        if (!IsTrustedReleaseUrl(release.DownloadUrl))
            throw new InvalidDataException("Update package URL is not from a trusted release host.");

        string part = destination + ".part";
        using var request = new HttpRequestMessage(HttpMethod.Get, release.DownloadUrl);
        request.Headers.UserAgent.ParseAdd("AliceHub-WinUI/1.0");
        using HttpResponseMessage response = await http.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, ct).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        long total = release.SizeBytes > 0 ? release.SizeBytes : response.Content.Headers.ContentLength ?? 0;
        long received = 0;
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        await using (Stream input = await response.Content.ReadAsStreamAsync(ct).ConfigureAwait(false))
        await using (var output = new FileStream(part, FileMode.CreateNew, FileAccess.Write, FileShare.None, 81920, useAsync: true))
        {
            byte[] buffer = new byte[81920];
            progress?.Report(new("download", 0, total, total > 0 ? 0 : null));
            int count;
            while ((count = await input.ReadAsync(buffer, ct).ConfigureAwait(false)) != 0)
            {
                received += count;
                if (release.SizeBytes > 0 && received > release.SizeBytes)
                    throw new InvalidDataException("Update package size does not match the release.");
                hash.AppendData(buffer, 0, count);
                await output.WriteAsync(buffer.AsMemory(0, count), ct).ConfigureAwait(false);
                progress?.Report(new("download", received, total, total > 0 ? Math.Min(100, 100.0 * received / total) : null));
            }
        }

        if (received == 0 || (release.SizeBytes > 0 && received != release.SizeBytes))
            throw new InvalidDataException("Update package is empty or its size does not match the release.");
        if (!string.Equals(Convert.ToHexString(hash.GetHashAndReset()), release.Sha256, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Update package SHA-256 does not match the release.");

        File.Move(part, destination);
        return received;
    }

    private static async Task ExtractAsync(string zip, string extracted, CancellationToken ct)
    {
        Directory.CreateDirectory(extracted);
        using ZipArchive archive = ZipFile.OpenRead(zip);
        foreach (ZipArchiveEntry entry in archive.Entries)
        {
            ct.ThrowIfCancellationRequested();
            string relative = entry.FullName.Replace('\\', '/');
            bool isDirectory = relative.EndsWith('/');
            string[] parts = (isDirectory ? relative[..^1] : relative).Split('/');
            if (parts.Any(p => !IsSafePathComponent(p)) || ((entry.ExternalAttributes >> 16) & 0xf000) == 0xa000
                || (entry.ExternalAttributes & (int)FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException($"Unsafe update ZIP entry: {entry.FullName}");

            string path = Path.Combine(extracted, Path.Combine(parts));
            if (isDirectory)
            {
                Directory.CreateDirectory(path);
                continue;
            }

            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            await using Stream input = entry.Open();
            await using var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None, 81920, useAsync: true);
            await input.CopyToAsync(output, ct).ConfigureAwait(false);
        }
    }

    private static string ResolvePayloadRoot(string extracted)
    {
        if (File.Exists(Path.Combine(extracted, ExecutableName)))
            return extracted;

        string[] directories = Directory.GetDirectories(extracted);
        if (directories.Length == 1 && File.Exists(Path.Combine(directories[0], ExecutableName)))
            return directories[0];

        throw new InvalidDataException($"Update package does not contain {ExecutableName}.");
    }

    private static bool IsWithin(string relative, string parent) =>
        relative.Equals(parent, StringComparison.OrdinalIgnoreCase)
        || relative.StartsWith(parent + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);

    private static string[] GetProtectedPaths(string installDir, string dataRoot)
    {
        string relative = Path.GetRelativePath(installDir, Path.GetFullPath(dataRoot));
        if (relative == ".")
            throw new InvalidOperationException("Cannot update when the data directory is the installation directory.");
        return !Path.IsPathRooted(relative) && !IsWithin(relative, "..")
            ? [.. ProtectedNames, relative] : ProtectedNames;
    }

    private static bool IsReparsePoint(string path)
    {
        try { return (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0; }
        catch (FileNotFoundException) { return false; }
        catch (DirectoryNotFoundException) { return false; }
    }

    private static void RejectReparsePath(string path)
    {
        for (string? current = Path.TrimEndingDirectorySeparator(path); current is not null; current = Path.GetDirectoryName(current))
        {
            if (IsReparsePoint(current))
                throw new IOException($"Update path contains a symbolic link or junction: {current}");
        }
    }

    private static IEnumerable<string> EnumeratePayloadFiles(string root, string current, string[] protectedPaths)
    {
        foreach (string entry in Directory.EnumerateFileSystemEntries(current))
        {
            string relative = Path.GetRelativePath(root, entry);
            if (protectedPaths.Any(path => IsWithin(relative, path)))
                continue;
            if (IsReparsePoint(entry) || !IsSafePathComponent(Path.GetFileName(entry)))
                throw new InvalidDataException($"Unsafe staged update path: {relative}");
            if (Directory.Exists(entry))
            {
                foreach (string file in EnumeratePayloadFiles(root, entry, protectedPaths))
                    yield return file;
            }
            else if (!protectedPaths.Any(path => IsWithin(path, relative)))
            {
                yield return relative;
            }
        }
    }

    public static void ApplyStagedUpdateToDirectory(string stagedPayloadRoot, string installDir, string dataRoot)
    {
        string payload = Path.GetFullPath(stagedPayloadRoot);
        installDir = Path.GetFullPath(installDir);
        RejectReparsePath(payload);
        RejectReparsePath(installDir);
        if (!File.Exists(Path.Combine(payload, ExecutableName)) || !Directory.Exists(installDir))
            throw new InvalidDataException("The update payload or installation directory is missing.");

        string[] protectedPaths = GetProtectedPaths(installDir, dataRoot);
        string[] files = EnumeratePayloadFiles(payload, payload, protectedPaths).ToArray();
        if (!files.Contains(ExecutableName, StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("The update would overwrite the configured data directory.");

        string rollback = Path.Combine(installDir, $".alicehub-rollback-{Guid.NewGuid():N}");
        var applied = new Stack<(string Destination, string? Backup)>();
        var createdDirectories = new Stack<string>();
        try
        {
            foreach (string relative in files)
            {
                string destination = Path.Combine(installDir, relative);
                RejectReparsePath(destination);
                if (Directory.Exists(destination))
                    throw new IOException($"A directory blocks the update destination: {destination}");
                string? backup = null;
                if (File.Exists(destination))
                {
                    backup = Path.Combine(rollback, relative);
                    Directory.CreateDirectory(Path.GetDirectoryName(backup)!);
                    File.Move(destination, backup);
                }

                EnsureDestinationDirectory(Path.GetDirectoryName(destination)!, createdDirectories);
                applied.Push((destination, backup));
                File.Copy(Path.Combine(payload, relative), destination);
            }
        }
        catch (Exception error)
        {
            var errors = new List<Exception> { error };
            foreach (var (destination, backup) in applied)
            {
                try
                {
                    File.Delete(destination);
                    if (backup is not null)
                        File.Move(backup, destination);
                }
                catch (Exception restoreError)
                {
                    errors.Add(restoreError);
                }
            }
            foreach (string directory in createdDirectories)
            {
                try { Directory.Delete(directory); }
                catch (Exception restoreError) { errors.Add(restoreError); }
            }
            if (errors.Count > 1)
                throw new AggregateException($"Update rollback is incomplete. Backups: {rollback}", errors);
            TryDeleteDirectory(rollback);
            throw;
        }
        TryDeleteDirectory(rollback);
    }

    private static void EnsureDestinationDirectory(string directory, Stack<string> createdDirectories)
    {
        if (Directory.Exists(directory))
            return;
        EnsureDestinationDirectory(Path.GetDirectoryName(directory)!, createdDirectories);
        Directory.CreateDirectory(directory);
        createdDirectories.Push(directory);
    }

    private static void TryDeleteDirectory(string path)
    {
        try { if (Directory.Exists(path)) Directory.Delete(path, recursive: true); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    public static string CreateWindowsUpdateScript(StagedAppUpdate staged, string installDir, string dataRoot, int waitPid)
    {
        if (waitPid <= 0)
            throw new ArgumentOutOfRangeException(nameof(waitPid));

        installDir = Path.GetFullPath(installDir);
        string payload = Path.GetFullPath(staged.ExtractedRoot);
        string staging = Path.GetFullPath(staged.StagingRoot);
        RejectReparsePath(staging);
        RejectReparsePath(installDir);
        RejectReparsePath(payload);
        string relativePayload = Path.GetRelativePath(staging, payload);
        if (relativePayload == "." || IsWithin(relativePayload, "..") || Path.IsPathRooted(relativePayload)
            || !File.Exists(Path.Combine(payload, ExecutableName)) || !Directory.Exists(installDir))
            throw new InvalidDataException("The update payload or installation directory is invalid.");

        string[] protectedPaths = GetProtectedPaths(installDir, dataRoot);
        if (protectedPaths.Any(path => IsWithin(path, ExecutableName)))
            throw new InvalidDataException("The update would overwrite the configured data directory.");
        string scriptPath = Path.Combine(staging, "apply-update.ps1");
        RejectReparsePath(scriptPath);
        string preamble = $"$installDir = {QuotePowerShell(installDir)}\n"
            + $"$payload = Join-Path -Path $PSScriptRoot -ChildPath {QuotePowerShell(relativePayload)}\n"
            + $"$protectedPaths = @({string.Join(", ", protectedPaths.Select(QuotePowerShell))})\n"
            + $"$waitPid = {waitPid}\n";
        File.WriteAllText(scriptPath, preamble + WindowsScript, Encoding.UTF8);
        return scriptPath;
    }

    private static string QuotePowerShell(string value) => "'" + value.Replace("'", "''").Replace("‘", "‘‘").Replace("’", "’’") + "'";

    private const string WindowsScript = """
        $ErrorActionPreference = 'Stop'
        $rollback = Join-Path $installDir ('.alicehub-rollback-' + [guid]::NewGuid().ToString('N'))
        $applied = New-Object 'System.Collections.Generic.Stack[object]'
        $created = New-Object 'System.Collections.Generic.Stack[string]'

        function Test-Within($relative, $parent) {
            $relative.Equals($parent, [StringComparison]::OrdinalIgnoreCase) -or
                $relative.StartsWith($parent + '\', [StringComparison]::OrdinalIgnoreCase)
        }

        function Assert-NoReparsePoint($path) {
            for ($current = $path; $current; $current = [IO.Path]::GetDirectoryName($current)) {
                $item = Get-Item -LiteralPath $current -Force -ErrorAction SilentlyContinue
                if ($item -and ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
                    throw "Update path contains a symbolic link or junction: $current"
                }
            }
        }

        function Get-PayloadFiles($directory) {
            foreach ($item in Get-ChildItem -LiteralPath $directory -Force) {
                $relative = $item.FullName.Substring($payload.Length + 1)
                if ($protectedPaths | Where-Object { Test-Within $relative $_ }) { continue }
                if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) {
                    throw "Unsafe staged update path: $relative"
                }
                if ($item.PSIsContainer) { Get-PayloadFiles $item.FullName }
                elseif (-not ($protectedPaths | Where-Object { Test-Within $_ $relative })) { $relative }
            }
        }

        function New-DestinationDirectory($directory) {
            if ([IO.Directory]::Exists($directory)) { return }
            New-DestinationDirectory ([IO.Path]::GetDirectoryName($directory))
            [IO.Directory]::CreateDirectory($directory) | Out-Null
            $created.Push($directory)
        }

        try {
            $running = Get-Process -Id $waitPid -ErrorAction SilentlyContinue
            if ($running -and -not $running.WaitForExit(30000)) {
                throw 'AliceHub did not exit within 30 seconds.'
            }

            Assert-NoReparsePoint $installDir
            Assert-NoReparsePoint $payload
            $files = @(Get-PayloadFiles $payload)
            if ($files -notcontains 'AliceHub.exe') { throw 'Update payload does not contain AliceHub.exe.' }
            foreach ($relative in $files) {
                $destination = Join-Path $installDir $relative
                Assert-NoReparsePoint $destination
                if ([IO.Directory]::Exists($destination)) { throw "A directory blocks the update destination: $destination" }
                $backup = $null
                if ([IO.File]::Exists($destination)) {
                    $backup = Join-Path $rollback $relative
                    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($backup)) | Out-Null
                    [IO.File]::Move($destination, $backup)
                }
                New-DestinationDirectory ([IO.Path]::GetDirectoryName($destination))
                $applied.Push(@{ Path = $destination; Backup = $backup })
                [IO.File]::Copy((Join-Path $payload $relative), $destination)
            }
        }
        catch {
            $failure = $_
            $restoreErrors = @()
            foreach ($entry in $applied) {
                try {
                    [IO.File]::Delete($entry.Path)
                    if ($entry.Backup) { [IO.File]::Move($entry.Backup, $entry.Path) }
                }
                catch { $restoreErrors += $_ }
            }
            foreach ($directory in $created) {
                try { [IO.Directory]::Delete($directory) }
                catch { $restoreErrors += $_ }
            }
            if ($restoreErrors.Count -eq 0 -and [IO.Directory]::Exists($rollback)) {
                Remove-Item -LiteralPath $rollback -Recurse -Force -ErrorAction SilentlyContinue
            }
            $errorLog = Join-Path $PSScriptRoot 'update-error.log'
            @($failure; $restoreErrors) | Out-File -LiteralPath $errorLog -Encoding utf8
            $stillRunning = Get-Process -Id $waitPid -ErrorAction SilentlyContinue
            $exePath = Join-Path $installDir 'AliceHub.exe'
            if (-not $stillRunning -and [IO.File]::Exists($exePath)) {
                try { Start-Process -FilePath $exePath -WorkingDirectory $installDir } catch { }
            }
            if ([IO.File]::Exists($errorLog)) {
                try { Start-Process -FilePath 'notepad.exe' -ArgumentList ('"' + $errorLog + '"') } catch { }
            }
            throw $failure
        }

        if ([IO.Directory]::Exists($rollback)) {
            Remove-Item -LiteralPath $rollback -Recurse -Force -ErrorAction SilentlyContinue
        }
        Remove-Item -LiteralPath $PSScriptRoot -Recurse -Force -ErrorAction SilentlyContinue
        Start-Process -FilePath (Join-Path $installDir 'AliceHub.exe') -WorkingDirectory $installDir
        """;

    public static void LaunchWindowsUpdateScript(string scriptPath)
    {
        string powershell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
        var info = new ProcessStartInfo(powershell)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            ArgumentList = { "-NoProfile", "-ExecutionPolicy", "Bypass", "-WindowStyle", "Hidden", "-File", Path.GetFullPath(scriptPath) },
        };
        using Process process = Process.Start(info) ?? throw new InvalidOperationException("Unable to start the update script.");
    }
}
