using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;

namespace AliceHub.Core;

public static class DiagnosticBundle
{
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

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
        string[] files = Directory.GetFiles(logs, "*", SearchOption.AllDirectories);
        try
        {
            using (ZipArchive zip = ZipFile.Open(temp, ZipArchiveMode.Create))
            {
                WriteText(zip, "environment.txt", BuildEnvironmentSnapshot(dataRoot, settings, devConfig, baseDir, gitCommit));
                WriteText(zip, "settings.json", JsonSerializer.Serialize(settings, JsonOptions));
                WriteText(zip, "developer_settings.json", JsonSerializer.Serialize(devConfig, JsonOptions));
                lastBenchmark ??= PerformanceBenchmark.LoadLatest(dataRoot);
                if (lastBenchmark is not null)
                    WriteText(zip, "benchmark_latest.json", JsonSerializer.Serialize(lastBenchmark, JsonOptions));
                foreach (string file in files)
                {
                    if (string.Equals(file, output, StringComparison.OrdinalIgnoreCase))
                        continue;
                    FileStream input;
                    try
                    {
                        input = File.Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                    }
                    catch (FileNotFoundException)
                    {
                        continue;
                    }
                    using (input)
                    using (Stream entry = zip.CreateEntry("logs/" + Path.GetRelativePath(logs, file).Replace('\\', '/')).Open())
                        input.CopyTo(entry);
                }
            }
            File.Move(temp, output, overwrite: true);
        }
        finally
        {
            File.Delete(temp);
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
