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
        if (!GameTextEncoding.SupportsFontScale(game.Engine))
            return (DefaultFontScalePct, DefaultScrollbarScalePct);

        string key = GamePreferenceKey.Get(game, dataRoot);
        bool hasFont = settings.PerGameFontScales.TryGetValue(key, out int font);
        if (!GameTextEncoding.SupportsScrollbarScale(game.Engine))
            return (ClampFontScale(hasFont ? font : DefaultFontScalePct), DefaultScrollbarScalePct);

        bool hasScrollbar = settings.PerGameScrollbarScales.TryGetValue(key, out int scrollbar);
        JsonObject? config = hasFont && hasScrollbar ? null : ReadConfig(GetConfigPath(dataRoot));
        return (
            ClampFontScale(hasFont ? font : ReadScale(config, FontMap, key) ?? DefaultFontScalePct),
            ClampScrollbarScale(hasScrollbar ? scrollbar : ReadScale(config, ScrollbarMap, key) ?? DefaultScrollbarScalePct));
    }

    public static bool Sync(AppSettings settings, GameEntry game, string dataRoot, string? configPath = null)
    {
        if (!GameTextEncoding.SupportsScrollbarScale(game.Engine))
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

    private static int? ReadScale(JsonObject? config, string mapName, string key)
    {
        if (config?[mapName] is not JsonObject map)
            return null;
        if (TryReadScaleExactOrIgnoreCase(map, key, out int direct))
            return direct;
        if (GameInstanceIdentity.TryGetLegacyExternalInstanceId(key, out string legacyKey) &&
            TryReadScaleExactOrIgnoreCase(map, legacyKey, out int legacy))
            return legacy;
        return null;
    }

    private static bool TryReadScaleExactOrIgnoreCase(JsonObject map, string key, out int value)
    {
        if (map[key] is JsonValue exact && exact.TryGetValue(out value))
            return true;
        foreach (KeyValuePair<string, JsonNode?> entry in map)
        {
            if (string.Equals(entry.Key, key, StringComparison.OrdinalIgnoreCase) &&
                entry.Value is JsonValue candidate && candidate.TryGetValue(out value))
                return true;
        }
        value = default;
        return false;
    }

    private static bool RemoveMatchingKeys(JsonObject map, string key, string? keepExactKey = null)
    {
        bool hasLegacy = GameInstanceIdentity.TryGetLegacyExternalInstanceId(key, out string legacyKey);
        List<string>? toRemove = null;
        foreach (KeyValuePair<string, JsonNode?> entry in map)
        {
            if (keepExactKey is not null && string.Equals(entry.Key, keepExactKey, StringComparison.Ordinal))
                continue;
            if (string.Equals(entry.Key, key, StringComparison.OrdinalIgnoreCase) ||
                (hasLegacy && string.Equals(entry.Key, legacyKey, StringComparison.OrdinalIgnoreCase)))
            {
                (toRemove ??= []).Add(entry.Key);
            }
        }
        if (toRemove is null)
            return false;
        foreach (string stale in toRemove)
            map.Remove(stale);
        return true;
    }

    private static bool SetScale(JsonObject config, string mapName, string key, int value, int defaultValue)
    {
        if (value == defaultValue)
            return config[mapName] is JsonObject existing && RemoveMatchingKeys(existing, key);

        if (config[mapName] is not JsonObject map)
            config[mapName] = map = new JsonObject();

        bool removedStale = RemoveMatchingKeys(map, key, keepExactKey: key);
        if (map[key] is JsonValue current && current.TryGetValue(out int existingValue) && existingValue == value)
            return removedStale;

        map[key] = value;
        return true;
    }
}
