using System.Text.Json;

namespace AliceHub.Core;

public sealed class AppSettings
{
    public string Language { get; set; } = "auto";
    public string Theme { get; set; } = "system";
    public string Palette { get; set; } = "default";
    public string CustomPaletteColor { get; set; } = "#3F51B5";
    public string DefaultEncoding { get; set; } = "auto";
    public bool Fullscreen { get; set; }
    public bool PreserveLegacyPcSaves { get; set; } = true;
    public bool OnlineFeaturesEnabled { get; set; } = true;
    public bool AutoCheckUpdates { get; set; } = true;
    public int DownloadConcurrency { get; set; } = OnlineInstallQueue.DefaultConcurrency;
    public bool OnboardingCompleted { get; set; }
    public bool OnlineInstallEnabled { get; set; }
    public string? IgnoredUpdateTag { get; set; }

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true,
    };

    public static AppSettings Load(string dataRoot)
    {
        string path = PortablePaths.GetSettingsPath(dataRoot);
        if (!File.Exists(path))
            return new AppSettings();
        try
        {
            string json = File.ReadAllText(path);
            return JsonSerializer.Deserialize<AppSettings>(json, JsonOptions) ?? new AppSettings();
        }
        catch
        {
            return new AppSettings();
        }
    }

    public void Save(string dataRoot)
    {
        string path = PortablePaths.GetSettingsPath(dataRoot);
        string tmp = path + ".tmp";
        string json = JsonSerializer.Serialize(this, JsonOptions);
        File.WriteAllText(tmp, json);
        File.Move(tmp, path, overwrite: true);
    }
}
