using System.ComponentModel;
using System.Diagnostics;
using System.Text.Json;

namespace AliceHub.Core;

public sealed record FrameStats(int SampleCount, double AvgFps, double OnePercentLowFps,
    double AvgFrameMs, double MinFrameMs, double P95FrameMs, double P99FrameMs, double MaxFrameMs,
    double JitterMs, int DroppedFrames);

public enum BenchmarkPreset { Quick480p, Standard720p, High1080p }

public sealed record BenchmarkResult(BenchmarkPreset Preset, int TargetFps, double Score, FrameStats Stats,
    IReadOnlyList<double> FrameTimesMs, DateTimeOffset CompletedAtUtc, double DurationMs);

public sealed record ProcessPerfSnapshot(int Pid, string Name, double WorkingSetMb, int ThreadCount, TimeSpan Uptime);

public static class PerformanceBenchmark
{
    private const string LatestFileName = "benchmark_latest.json";
    private static readonly string[] EngineNames = ["xsystem4", "xsystem35", "system3"];
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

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
        IProgress<double>? progress = null, CancellationToken ct = default)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(targetFps);
        (int width, int height, int frames, int layers) = preset switch
        {
            BenchmarkPreset.Quick480p => (854, 480, 90, 3),
            BenchmarkPreset.Standard720p => (1280, 720, 150, 4),
            BenchmarkPreset.High1080p => (1920, 1080, 210, 5),
            _ => throw new ArgumentOutOfRangeException(nameof(preset)),
        };
        return Task.Run(() =>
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
            FrameStats stats = ComputeFrameStats(timings, targetFps);
            double score = Math.Round((stats.AvgFps + stats.OnePercentLowFps) * 500 / targetFps, 1);
            return new BenchmarkResult(preset, targetFps, score, stats, timings, DateTimeOffset.UtcNow, duration.Elapsed.TotalMilliseconds);
        }, ct);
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
