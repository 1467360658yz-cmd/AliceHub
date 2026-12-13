using System.Text.Json;

namespace AliceHub.Core;

public sealed record OnlineInstallMetadata(string? Version, long SizeBytes)
{
    private const string FileName = ".alicehub-online.json";

    public string DisplayText => string.IsNullOrWhiteSpace(Version)
        ? FormatSize(SizeBytes) : $"v{Version} · {FormatSize(SizeBytes)}";

    public static string FormatSize(long bytes) => bytes >= 1024L * 1024 * 1024
        ? $"{bytes / (1024.0 * 1024 * 1024):0.##} GiB" : $"{bytes / (1024.0 * 1024):0.##} MiB";

    internal static OnlineInstallMetadata? Read(string gameDir)
    {
        try
        {
            var metadata = JsonSerializer.Deserialize<OnlineInstallMetadata>(
                File.ReadAllText(Path.Combine(gameDir, FileName)));
            return metadata is { SizeBytes: >= 0 } ? metadata : null;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }

    internal void Write(string gameDir) => File.WriteAllText(Path.Combine(gameDir, FileName),
        JsonSerializer.Serialize(new { Version, SizeBytes }));
}
