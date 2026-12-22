using System.Text.Json;
using System.Text.Json.Serialization;

namespace AliceHub.Core;

/// <summary>
/// Per-instance persisted runtime control preferences (floating overlay visibility,
/// game speed, quick buttons, System 3.5 / System 1–3 lock masks, and saved overlay coordinates).
/// System 4 live locks are persisted natively by xsystem4 in the instance's own
/// XSYS4_MOD_CONFIG_FILE (modifier_config.json).
/// </summary>
public sealed class RuntimeControlPreferences
{
    public const int MinSpeedPercent = 50;
    public const int MaxSpeedPercent = 500;
    public const int DefaultSpeedPercent = 100;

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
    };

    public static readonly IReadOnlyList<string> DefaultMenuSectionOrder = Array.AsReadOnly(
    [
        "playback",
        "quicksave",
        "restart",
        "mixer",
        "uiscale",
        "upscaler",
        "livestate",
        "locks",
        "resources",
        "characters",
        "items",
        "actions",
    ]);

    public bool FloatingControlsEnabled { get; set; }
    public int GameSpeedPercent { get; set; } = DefaultSpeedPercent;
    public bool ShowCtrlShortcutPill { get; set; } = true;
    public bool ShowMovieSkipButton { get; set; } = true;
    public int System35LockMask { get; set; }
    public int System3LockMask { get; set; }
    public double? OverlayLeft { get; set; }
    public double? OverlayTop { get; set; }
    public List<string>? MenuSectionOrder { get; set; }

    public static List<string> NormalizeMenuSectionOrder(IReadOnlyList<string>? raw)
    {
        var valid = new HashSet<string>(DefaultMenuSectionOrder, StringComparer.OrdinalIgnoreCase);
        var result = new List<string>(DefaultMenuSectionOrder.Count);
        if (raw is not null)
        {
            foreach (string item in raw)
            {
                string key = (item ?? string.Empty).Trim().ToLowerInvariant();
                if (valid.Contains(key) && !result.Contains(key, StringComparer.OrdinalIgnoreCase))
                    result.Add(key);
            }
        }
        foreach (string defKey in DefaultMenuSectionOrder)
        {
            if (!result.Contains(defKey, StringComparer.OrdinalIgnoreCase))
                result.Add(defKey);
        }
        return result;
    }

    public static int ClampSpeed(int speedPercent) =>
        Math.Clamp(speedPercent, MinSpeedPercent, MaxSpeedPercent);

    public void Normalize()
    {
        GameSpeedPercent = ClampSpeed(GameSpeedPercent);
        if (MenuSectionOrder is { Count: > 0 })
            MenuSectionOrder = NormalizeMenuSectionOrder(MenuSectionOrder);
    }

    public static RuntimeControlPreferences Load(string dataRoot, string instanceId)
    {
        var path = RuntimeInstanceIdentity.GetInstancePreferencesPath(dataRoot, instanceId);
        return LoadFromPath(path);
    }

    public static RuntimeControlPreferences LoadFromPath(string path)
    {
        try
        {
            if (File.Exists(path))
            {
                var json = File.ReadAllText(path);
                var prefs = JsonSerializer.Deserialize<RuntimeControlPreferences>(json, JsonOptions);
                if (prefs is not null)
                {
                    prefs.Normalize();
                    return prefs;
                }
            }
        }
        catch
        {
            // Fall back to defaults on corrupt file.
        }
        return new RuntimeControlPreferences();
    }

    public void Save(string dataRoot, string instanceId)
    {
        var path = RuntimeInstanceIdentity.GetInstancePreferencesPath(dataRoot, instanceId);
        SaveToPath(path);
    }

    public void SaveToPath(string path)
    {
        Normalize();
        var dir = Path.GetDirectoryName(path);
        if (!string.IsNullOrEmpty(dir))
            Directory.CreateDirectory(dir);

        var tmpPath = path + "." + Environment.ProcessId + ".tmp";
        var json = JsonSerializer.Serialize(this, JsonOptions);
        File.WriteAllText(tmpPath, json);
        File.Move(tmpPath, path, overwrite: true);
    }
}
