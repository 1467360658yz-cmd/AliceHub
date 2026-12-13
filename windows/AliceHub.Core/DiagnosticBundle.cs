using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace AliceHub.Core;

public static class DiagnosticBundle
{
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };
    private const string Redacted = "[REDACTED]";
    private static readonly string[] CredentialNames =
        ["password", "secret", "token", "apikey", "api_key", "auth", "credential", "cookie", "webdav"];
    private static readonly Regex HeaderValue = new(
        @"\b(?:proxy-authorization|authorization|set-cookie|cookie)\s*:\s*[^\r\n]*",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
    private static readonly Regex CredentialValue = new(
        """\bbearer\s+[^\s,;"']+|\bsk-[a-z0-9_-]+|(?<![\w-])(?:--)?[\w-]*(?:password|secret|token|api[_-]?key|auth|credential|cookie)[\w-]*["']?(?:\s*[:=]\s*|\s+)(?:"[^"\r\n]*"|'[^'\r\n]*'|[^\s,;]+)|\bhttps?://[^/\s@]+@""",
        RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);

    public static string BuildEnvironmentSnapshot(
        string dataRoot, AppSettings settings, DeveloperConfig devConfig, string? baseDir = null, string? gitCommit = null)
    {
        var text = new StringBuilder();
        text.AppendLine($"OS: {RuntimeInformation.OSDescription} ({RuntimeInformation.OSArchitecture})");
        text.AppendLine($".NET: {RuntimeInformation.FrameworkDescription} ({RuntimeInformation.ProcessArchitecture})");
        text.AppendLine($"CPU: {Environment.GetEnvironmentVariable("PROCESSOR_IDENTIFIER") ?? RuntimeInformation.OSArchitecture.ToString()}; {Environment.ProcessorCount} logical processors");
        var memory = new MemoryStatus { Length = (uint)Marshal.SizeOf<MemoryStatus>() };
        ulong ram = OperatingSystem.IsWindows() && GlobalMemoryStatusEx(ref memory)
            ? memory.TotalPhysical : (ulong)GC.GetGCMemoryInfo().TotalAvailableMemoryBytes;
        text.AppendLine($"RAM: {ram / (1024 * 1024):N0} MiB");
        text.AppendLine($"Build commit: {gitCommit ?? "unknown"}");
        text.AppendLine($"Data root: {Path.GetFullPath(dataRoot)}");
        text.AppendLine($"Language / theme: {settings.Language} / {settings.Theme}");
        foreach ((GameEngine engine, string name) in new[]
        {
            (GameEngine.System4, "xsystem4.exe"), (GameEngine.System35, "xsystem35.exe"), (GameEngine.System3, "system3.exe"),
        })
        {
            string? path = PortablePaths.FindEngineExecutable(engine, baseDir);
            text.AppendLine($"{name}: {(path is null ? "missing" : $"present ({path})")}");
        }
        IReadOnlyList<string> tags = devConfig.ActiveOverrideTags();
        text.AppendLine($"Developer overrides: {(tags.Count == 0 ? "none" : string.Join(", ", tags))}");
        text.AppendLine($"Target FPS: {devConfig.TargetFps}");
        text.AppendLine($"Game count: {GameLibrary.ScanGames(dataRoot).Count}");
        return text.ToString();
    }

    public static string FormatErrorReport(
        string source, Exception ex, string dataRoot, AppSettings settings, DeveloperConfig devConfig, string? gitCommit = null) =>
        $"{DateTimeOffset.UtcNow:O} | {source}{Environment.NewLine}{ex}{Environment.NewLine}{Environment.NewLine}" +
        BuildEnvironmentSnapshot(dataRoot, settings, devConfig, gitCommit: gitCommit);

    public static void ExportBundleZip(
        string dataRoot, string outputZipPath, AppSettings settings, DeveloperConfig devConfig,
        BenchmarkResult? lastBenchmark = null, string? baseDir = null, string? gitCommit = null)
    {
        string logs = PortablePaths.GetLogsDirectory(dataRoot);
        string output = Path.GetFullPath(outputZipPath);
        string temp = output + $".{Guid.NewGuid():N}.tmp";
        string[] files = IsReparsePoint(logs) ? [] : Directory.GetFiles(logs);
        try
        {
            using (ZipArchive zip = ZipFile.Open(temp, ZipArchiveMode.Create))
            {
                WriteText(zip, "environment.txt", RedactText(BuildEnvironmentSnapshot(dataRoot, settings, devConfig, baseDir, gitCommit)));
                WriteText(zip, "settings.json", SanitizeJson(settings));
                WriteText(zip, "developer_settings.json", SanitizeJson(devConfig));
                lastBenchmark ??= PerformanceBenchmark.LoadLatest(dataRoot);
                if (lastBenchmark is not null)
                    WriteText(zip, "benchmark_latest.json", SanitizeJson(lastBenchmark));
                foreach (string file in files)
                {
                    string name = Path.GetFileName(file);
                    if (string.Equals(file, output, StringComparison.OrdinalIgnoreCase) || !IsDiagnosticLog(name))
                        continue;
                    FileStream input;
                    try
                    {
                        if (IsReparsePoint(file))
                            continue;
                        input = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                    }
                    catch (FileNotFoundException)
                    {
                        continue;
                    }
                    using (input)
                    using (var reader = new StreamReader(input))
                    {
                        string contents = reader.ReadToEnd();
                        if (!contents.Contains('\0'))
                            WriteText(zip, "logs/" + name, RedactText(contents));
                    }
                }
            }
            File.Move(temp, output, overwrite: true);
        }
        finally
        {
            File.Delete(temp);
        }
    }

    private static bool IsReparsePoint(string path) => (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0;

    private static bool IsDiagnosticLog(string name) =>
        name is "alicehub.log" or "alicehub.prev.log" or "engine-latest.log" ||
        (name.Length == 25 && name.StartsWith("crash-", StringComparison.Ordinal) &&
         name.EndsWith(".log", StringComparison.Ordinal) &&
         DateTime.TryParseExact(name[6..^4], "yyyyMMdd-HHmmss", System.Globalization.CultureInfo.InvariantCulture,
             System.Globalization.DateTimeStyles.None, out _));

    private static string RedactText(string value) => CredentialValue.Replace(HeaderValue.Replace(value, Redacted), Redacted);

    private static string SanitizeJson<T>(T value)
    {
        JsonNode node = JsonSerializer.SerializeToNode(value)!;
        SanitizeNode(node);
        return node.ToJsonString(JsonOptions);
    }

    private static void SanitizeNode(JsonNode node)
    {
        if (node is JsonObject obj)
        {
            foreach ((string name, JsonNode? value) in obj.ToArray())
            {
                if (CredentialNames.Any(fragment => name.Contains(fragment, StringComparison.OrdinalIgnoreCase)) ||
                    name == nameof(DeveloperConfig.ExtraEngineArgs))
                    obj[name] = Redacted;
                else if (value is JsonValue scalar && scalar.TryGetValue(out string? text))
                    obj[name] = RedactText(text);
                else if (value is not null)
                    SanitizeNode(value);
            }
        }
        else if (node is JsonArray array)
        {
            for (int i = 0; i < array.Count; i++)
            {
                if (array[i] is JsonValue scalar && scalar.TryGetValue(out string? text))
                    array[i] = RedactText(text);
                else if (array[i] is JsonNode child)
                    SanitizeNode(child);
            }
        }
    }

    private static void WriteText(ZipArchive zip, string name, string text)
    {
        using var writer = new StreamWriter(zip.CreateEntry(name).Open());
        writer.Write(text);
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GlobalMemoryStatusEx(ref MemoryStatus buffer);

    [StructLayout(LayoutKind.Sequential)]
    private struct MemoryStatus
    {
        public uint Length;
        public uint MemoryLoad;
        public ulong TotalPhysical;
        public ulong AvailablePhysical;
        public ulong TotalPageFile;
        public ulong AvailablePageFile;
        public ulong TotalVirtual;
        public ulong AvailableVirtual;
        public ulong AvailableExtendedVirtual;
    }
}
