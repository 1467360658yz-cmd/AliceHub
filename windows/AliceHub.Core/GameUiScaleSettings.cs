using System.Text.Json;
using System.Text.Json.Nodes;

namespace AliceHub.Core;

public static class GameUiScaleSettings
{
    public const int DefaultFontScalePct = 100;
    public const int MinFontScalePct = 75;
    public const int MaxFontScalePct = 160;
    public const int DefaultScrollbarScalePct = 100;
    public const int MinScrollbarScalePct = 100;
    public const int MaxScrollbarScalePct = 300;

    private const string FontMap = "game_font_scale_pct";
    private const string ScrollbarMap = "game_scrollbar_scale_pct";
    private static readonly object ConfigLock = new();
    private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

    public static int ClampFontScale(int value) => Math.Clamp(value, MinFontScalePct, MaxFontScalePct);
    public static int ClampScrollbarScale(int value) => Math.Clamp(value, MinScrollbarScalePct, MaxScrollbarScalePct);

    internal static string GetConfigPath(string dataRoot) =>
        Path.GetFullPath(Path.Combine(dataRoot, "xsystem4", "modifier_config.json"));

    public static (int Font, int Scrollbar) Read(AppSettings settings, GameEntry game, string dataRoot)
    {
        if (!GameTextEncoding.SupportsUiScale(game.Engine))
            return (DefaultFontScalePct, DefaultScrollbarScalePct);

        string key = GamePreferenceKey.Get(game, dataRoot);
        bool hasFont = settings.PerGameFontScales.TryGetValue(key, out int font);
        bool hasScrollbar = settings.PerGameScrollbarScales.TryGetValue(key, out int scrollbar);
        JsonObject? config = hasFont && hasScrollbar ? null : ReadConfig(GetConfigPath(dataRoot));
        return (
            ClampFontScale(hasFont ? font : ReadScale(config, FontMap, key) ?? DefaultFontScalePct),
            ClampScrollbarScale(hasScrollbar ? scrollbar : ReadScale(config, ScrollbarMap, key) ?? DefaultScrollbarScalePct));
    }

    public static bool Sync(AppSettings settings, GameEntry game, string dataRoot, string? configPath = null)
    {
        if (!GameTextEncoding.SupportsUiScale(game.Engine))
            return false;

        string key = GamePreferenceKey.Get(game, dataRoot);
        bool hasFont = settings.PerGameFontScales.TryGetValue(key, out int font);
        bool hasScrollbar = settings.PerGameScrollbarScales.TryGetValue(key, out int scrollbar);
        if (!hasFont && !hasScrollbar)
            return false;

        string path = string.IsNullOrWhiteSpace(configPath) ? GetConfigPath(dataRoot) : Path.GetFullPath(configPath);
        lock (ConfigLock)
        {
            JsonObject config = ReadConfig(path);
            bool changed = false;
            if (hasFont)
                changed |= SetScale(config, FontMap, key, ClampFontScale(font), DefaultFontScalePct);
            if (hasScrollbar)
                changed |= SetScale(config, ScrollbarMap, key, ClampScrollbarScale(scrollbar), DefaultScrollbarScalePct);
            if (!changed)
                return true;

            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            string temp = path + $".{Guid.NewGuid():N}.tmp";
            try
            {
                File.WriteAllText(temp, config.ToJsonString(JsonOptions));
                File.Move(temp, path, overwrite: true);
            }
            finally
            {
                File.Delete(temp);
            }
            return true;
        }
    }

    private static JsonObject ReadConfig(string path)
    {
        try
        {
            return JsonNode.Parse(File.ReadAllText(path)) as JsonObject
                ?? throw new JsonException("The modifier config must be a JSON object.");
        }
        catch (FileNotFoundException)
        {
            return new JsonObject();
        }
        catch (DirectoryNotFoundException)
        {
            return new JsonObject();
        }
    }

    private static int? ReadScale(JsonObject? config, string mapName, string key) =>
        config?[mapName] is JsonObject map && map[key] is JsonValue scale && scale.TryGetValue(out int value)
            ? value
            : null;

    private static bool SetScale(JsonObject config, string mapName, string key, int value, int defaultValue)
    {
        if (value == defaultValue)
            return config[mapName] is JsonObject existing && existing.Remove(key);

        if (ReadScale(config, mapName, key) == value)
            return false;
        if (config[mapName] is not JsonObject map)
            config[mapName] = map = new JsonObject();
        map[key] = value;
        return true;
    }
}
