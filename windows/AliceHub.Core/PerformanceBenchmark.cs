using System.ComponentModel;
using System.Diagnostics;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record FrameStats(int SampleCount, double AvgFps, double OnePercentLowFps,
    double AvgFrameMs, double MinFrameMs, double P95FrameMs, double P99FrameMs, double MaxFrameMs,
    double JitterMs, int DroppedFrames);

public enum BenchmarkPreset { Quick480p, Standard720p, High1080p }

public sealed record BenchmarkResult(BenchmarkPreset Preset, int TargetFps, double Score, FrameStats Stats,
    IReadOnlyList<double> FrameTimesMs, DateTimeOffset CompletedAtUtc, double DurationMs,
    string Backend = "Software Fallback", string? RendererName = null);

public sealed record LiveEngineTelemetry(string Engine, int Pid, string Renderer, double Fps, double AvgFrameMs,
    double OnePercentLowFps, double P95FrameMs, double MaxFrameMs, long TotalFrames,
    IReadOnlyList<double> RecentFrameTimesMs, DateTimeOffset UpdatedAtUtc);

public sealed record ProcessPerfSnapshot(int Pid, string Name, double WorkingSetMb, int ThreadCount, TimeSpan Uptime);

public static class PerformanceBenchmark
{
    private const string LatestFileName = "benchmark_latest.json";
    internal const string TelemetryFileName = "perf_telemetry.json";
    private static readonly string[] EngineNames = ["xsystem4", "xsystem35", "system3"];
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };
    private static readonly JsonSerializerOptions NativeJsonOptions = new() { PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower };

    private sealed record TelemetryOutput(string Engine, int Pid, string Renderer, double Fps, double AvgFrameMs,
        double OnePercentLowFps, double P95FrameMs, double MaxFrameMs, long TotalFrames, long UpdatedAtMs,
        double[] RecentFrameTimesMs);

    private sealed record NativeBenchmarkOutput(string Backend, string Engine, string Renderer, string Preset,
        int Width, int Height, int Frames, double DurationMs, double[] FrameTimesMs);

    public static LiveEngineTelemetry? ReadLiveTelemetry(string dataRoot, TimeSpan? staleAfter = null,
        IReadOnlyList<ProcessPerfSnapshot>? activeProcesses = null)
    {
        activeProcesses ??= SampleEngineProcesses();
        if (activeProcesses.Count == 0)
            return null;
        try
        {
            string path = Path.Combine(dataRoot, "logs", TelemetryFileName);
            using var input = File.Open(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
            if (input.Length > 64 * 1024)
                return null;
            var value = JsonSerializer.Deserialize<TelemetryOutput>(input, NativeJsonOptions);
            if (value is null || !EngineNames.Contains(value.Engine) || value.Pid <= 0 ||
                string.IsNullOrWhiteSpace(value.Renderer) || value.UpdatedAtMs <= 0 ||
                value.RecentFrameTimesMs is not { Length: > 0 and <= 120 } samples ||
                value.TotalFrames <= samples.Length || samples.Any(sample => !Positive(sample)) ||
                !Positive(value.Fps) || !Positive(value.AvgFrameMs) || !Positive(value.OnePercentLowFps) ||
                !Positive(value.P95FrameMs) || !Positive(value.MaxFrameMs))
                return null;
            DateTimeOffset updatedAt = DateTimeOffset.FromUnixTimeMilliseconds(value.UpdatedAtMs);
            TimeSpan age = DateTimeOffset.UtcNow - updatedAt;
            if (age < TimeSpan.Zero || age > (staleAfter ?? TimeSpan.FromSeconds(3)) ||
                !activeProcesses.Any(process => process.Pid == value.Pid && process.Uptime >= age &&
                    string.Equals(process.Name, value.Engine, StringComparison.OrdinalIgnoreCase)))
                return null;
            return new(value.Engine, value.Pid, value.Renderer, value.Fps, value.AvgFrameMs, value.OnePercentLowFps,
                value.P95FrameMs, value.MaxFrameMs, value.TotalFrames, samples, updatedAt);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or ArgumentOutOfRangeException)
        {
            return null;
        }
    }

    private static bool Positive(double value) => double.IsFinite(value) && value > 0;

    private static (string Name, int Width, int Height, int Frames, int Layers) PresetParameters(BenchmarkPreset preset) => preset switch
    {
        BenchmarkPreset.Quick480p => ("quick", 854, 480, 90, 3),
        BenchmarkPreset.Standard720p => ("standard", 1280, 720, 150, 4),
        BenchmarkPreset.High1080p => ("high", 1920, 1080, 210, 5),
        _ => throw new ArgumentOutOfRangeException(nameof(preset)),
    };

    public static BenchmarkResult ParseNativeBenchmarkOutput(string json, BenchmarkPreset preset, int targetFps)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(targetFps);
        var expected = PresetParameters(preset);
        NativeBenchmarkOutput? output = JsonSerializer.Deserialize<NativeBenchmarkOutput>(json, NativeJsonOptions);
        if (output is null || output.Backend != "native-opengl" || output.Engine != "xsystem4" ||
            output.Preset != expected.Name || output.Width != expected.Width || output.Height != expected.Height ||
            output.Frames != expected.Frames || output.FrameTimesMs?.Length != expected.Frames ||
            output.FrameTimesMs.Any(sample => !Positive(sample)) || !Positive(output.DurationMs) ||
            string.IsNullOrWhiteSpace(output.Renderer))
            throw new InvalidDataException("The native render benchmark returned invalid or incomplete frame measurements.");
        return MakeResult(preset, targetFps, output.FrameTimesMs, output.DurationMs, output.Backend, output.Renderer);
    }

    public static FrameStats ComputeFrameStats(IReadOnlyList<double> frameTimesMs, int targetFps = 60)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(targetFps);
        double[] sorted = frameTimesMs.Where(time => double.IsFinite(time) && time > 0).Order().ToArray();
        if (sorted.Length == 0)
            return new(0, 0, 0, 0, 0, 0, 0, 0, 0, 0);

        double avg = sorted.Average();
        double slowest = sorted.TakeLast((int)Math.Ceiling(sorted.Length * 0.01)).Average();
        double jitter = Math.Sqrt(sorted.Average(time => (time - avg) * (time - avg)));
        double budget = 1000.0 / targetFps;
        double Percentile(double fraction) => sorted[(int)Math.Ceiling(sorted.Length * fraction) - 1];
        return new(sorted.Length, 1000.0 / avg, 1000.0 / slowest, avg, sorted[0], Percentile(0.95),
            Percentile(0.99), sorted[^1], jitter, sorted.Count(time => time > budget));
    }

    public static Task<BenchmarkResult> RunBenchmarkAsync(BenchmarkPreset preset, int targetFps,
        IProgress<double>? progress = null, CancellationToken ct = default) =>
        RunBenchmarkAsync(preset, targetFps, progress, ct, baseDir: null);

    public static async Task<BenchmarkResult> RunBenchmarkAsync(BenchmarkPreset preset, int targetFps,
        IProgress<double>? progress, CancellationToken ct, string? baseDir, string? dataRoot = null,
        DeveloperConfig? devConfig = null)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(targetFps);
        ct.ThrowIfCancellationRequested();
        var (name, width, height, frames, layers) = PresetParameters(preset);
        string? executable = PortablePaths.FindEngineExecutable(GameEngine.System4, baseDir);
        if (executable is not null)
        {
            BenchmarkResult result = await RunNativeAsync(executable, name, preset, targetFps, dataRoot, devConfig, ct);
            progress?.Report(1);
            return result;
        }
        return await Task.Run(() =>
        {
            int[] surface = new int[width * height];
            for (int i = 0; i < 4; i++)
            {
                ct.ThrowIfCancellationRequested();
                CompositeFrame(surface, width, height, layers, i);
            }

            double[] timings = new double[frames];
            var duration = Stopwatch.StartNew();
            for (int i = 0; i < frames; i++)
            {
                ct.ThrowIfCancellationRequested();
                long start = Stopwatch.GetTimestamp();
                CompositeFrame(surface, width, height, layers, i);
                timings[i] = Stopwatch.GetElapsedTime(start).TotalMilliseconds;
                if (i % 5 == 4 || i == frames - 1)
                    progress?.Report((i + 1.0) / frames);
            }
            return MakeResult(preset, targetFps, timings, duration.Elapsed.TotalMilliseconds,
                "Software Fallback (xsystem4.exe not found)");
        }, ct);
    }

    private static BenchmarkResult MakeResult(BenchmarkPreset preset, int targetFps, double[] timings,
        double duration, string backend, string? renderer = null)
    {
        FrameStats stats = ComputeFrameStats(timings, targetFps);
        double score = Math.Round((stats.AvgFps + stats.OnePercentLowFps) * 500 / targetFps, 1);
        return new(preset, targetFps, score, stats, timings, DateTimeOffset.UtcNow, duration, backend, renderer);
    }

    private static async Task<BenchmarkResult> RunNativeAsync(string executable, string name, BenchmarkPreset preset,
        int targetFps, string? dataRoot, DeveloperConfig? devConfig, CancellationToken ct)
    {
        string directory = dataRoot is null ? Path.GetTempPath() : PortablePaths.GetLogsDirectory(dataRoot);
        string output = Path.Combine(directory, $"render-benchmark-{Guid.NewGuid():N}.tmp");
        var start = new ProcessStartInfo(executable)
        {
            WorkingDirectory = Path.GetDirectoryName(executable)!,
            UseShellExecute = false,
            RedirectStandardError = true,
        };
        start.ArgumentList.Add($"--render-benchmark={name}");
        start.ArgumentList.Add("--benchmark-out");
        start.ArgumentList.Add(output);
        if (devConfig?.VsyncOverride is "on" or "off")
            start.Environment["ALICEHUB_FORCE_VSYNC"] = devConfig.VsyncOverride;
        if (devConfig?.ForceRgbaFbo == true)
            start.Environment["ALICEHUB_FORCE_RGBA_FBO"] = "1";
        bool shaderCacheEnabled = devConfig?.GlesShaderCacheEnabled ?? true;
        start.Environment["ALICEHUB_SHADER_CACHE"] = shaderCacheEnabled ? "1" : "0";
        if (shaderCacheEnabled && dataRoot is not null)
            start.Environment["ALICEHUB_SHADER_CACHE_DIR"] = PortablePaths.GetShaderCacheDirectory(dataRoot);
        else
            start.Environment.Remove("ALICEHUB_SHADER_CACHE_DIR");
        start.Environment.Remove("ALICEHUB_PERF_TELEMETRY_FILE");

        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(ct);
        timeout.CancelAfter(TimeSpan.FromMinutes(2));
        try
        {
            using Process process = Process.Start(start) ?? throw new InvalidOperationException("Could not start xsystem4.");
            Task<string> error = process.StandardError.ReadToEndAsync();
            try
            {
                await process.WaitForExitAsync(timeout.Token);
            }
            catch (OperationCanceledException)
            {
                try { process.Kill(entireProcessTree: true); }
                catch (InvalidOperationException) { }
                await process.WaitForExitAsync();
                ct.ThrowIfCancellationRequested();
                throw new TimeoutException("The native render benchmark timed out.");
            }
            if (process.ExitCode != 0 || !File.Exists(output))
                throw new InvalidOperationException($"Native render benchmark failed (exit code {process.ExitCode}): {(await error).Trim()}");
            return ParseNativeBenchmarkOutput(await File.ReadAllTextAsync(output, ct), preset, targetFps);
        }
        finally
        {
            File.Delete(output);
        }
    }

    public static void SaveLatest(string dataRoot, BenchmarkResult result)
    {
        string path = Path.Combine(PortablePaths.GetLogsDirectory(dataRoot), LatestFileName);
        string temporary = path + $".{Guid.NewGuid():N}.tmp";
        try
        {
            File.WriteAllText(temporary, JsonSerializer.Serialize(result, JsonOptions));
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            File.Delete(temporary);
        }
    }

    public static BenchmarkResult? LoadLatest(string dataRoot)
    {
        try
        {
            string path = Path.Combine(PortablePaths.GetLogsDirectory(dataRoot), LatestFileName);
            BenchmarkResult? result = JsonSerializer.Deserialize<BenchmarkResult>(File.ReadAllText(path), JsonOptions);
            return result is { Stats: not null, FrameTimesMs: not null, TargetFps: > 0 } ? result : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }

    public static IReadOnlyList<ProcessPerfSnapshot> SampleEngineProcesses()
    {
        List<ProcessPerfSnapshot> results = [];
        ForEachEngineProcess(process => results.Add(new(process.Id, process.ProcessName,
            process.WorkingSet64 / (1024.0 * 1024), process.Threads.Count, DateTime.UtcNow - process.StartTime.ToUniversalTime())));
        return results;
    }

    public static int TerminateEngineProcesses()
    {
        int count = 0;
        ForEachEngineProcess(process =>
        {
            process.Kill();
            count++;
        });
        return count;
    }

    private static void ForEachEngineProcess(Action<Process> action)
    {
        foreach (string name in EngineNames)
        {
            foreach (Process process in Process.GetProcessesByName(name))
            {
                using (process)
                {
                    try
                    {
                        action(process);
                    }
                    catch (Exception ex) when (ex is InvalidOperationException or Win32Exception)
                    {
                        Trace.TraceWarning($"{name}: {ex.Message}");
                    }
                }
            }
        }
    }

    private static void CompositeFrame(int[] surface, int width, int height, int layers, int frame)
    {
        Array.Fill(surface, 0x142638);
        int spriteWidth = width * 3 / 5, spriteHeight = height * 3 / 5;
        for (int layer = 0; layer < layers; layer++)
        {
            int x = (frame * (3 + layer) + layer * 71) % (width - spriteWidth);
            int y = (frame * (5 + layer) + layer * 43) % (height - spriteHeight);
            int alpha = 120 + layer * 20, inverse = 256 - alpha;
            int red = (231 - layer * 41) * alpha;
            int green = (42 + layer * 35) * alpha;
            int blue = (96 + layer * 25) * alpha;
            for (int row = y; row < y + spriteHeight; row++)
            {
                int start = row * width + x;
                for (int i = start; i < start + spriteWidth; i++)
                {
                    int pixel = surface[i];
                    int r = (red + (pixel >> 16) * inverse) >> 8;
                    int g = (green + ((pixel >> 8) & 255) * inverse) >> 8;
                    int b = (blue + (pixel & 255) * inverse) >> 8;
                    surface[i] = (r << 16) | (g << 8) | b;
                }
            }
        }
    }
}
