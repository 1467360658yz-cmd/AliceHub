using System.Globalization;

namespace AliceHub.Core;

public readonly record struct GameUpscalingConfig(
    string Mode,
    int Strength,
    int Deblur,
    bool AntiRinging,
    int MinScalePercent)
{
    public static GameUpscalingConfig Default { get; } = new(
        GameUpscalingSettings.Default, 0, 0, false, 100);

    public static GameUpscalingConfig ForMode(string? mode)
    {
        string normalized = GameUpscalingSettings.NormalizeMode(mode);
        if (normalized == GameUpscalingSettings.Default)
            return Default;
        return new GameUpscalingConfig(
            normalized,
            GameUpscalingSettings.DefaultStrength(normalized),
            0,
            GameUpscalingSettings.SupportsAntiRinging(normalized),
            GameUpscalingSettings.DefaultMinScalePercent(normalized));
    }

    public GameUpscalingConfig Normalized()
    {
        string mode = GameUpscalingSettings.NormalizeMode(Mode);
        if (mode == GameUpscalingSettings.Default)
            return Default;
        return new GameUpscalingConfig(
            mode,
            GameUpscalingSettings.SupportsStrength(mode) ? Math.Clamp(Strength, 0, 200) : 0,
            GameUpscalingSettings.SupportsDeblur(mode) ? Math.Clamp(Deblur, 0, 100) : 0,
            GameUpscalingSettings.SupportsAntiRinging(mode) && AntiRinging,
            Math.Clamp(MinScalePercent, 100, 200));
    }

    public bool IsModeDefaults => Normalized() == ForMode(Mode);

    public string Serialize()
    {
        GameUpscalingConfig n = Normalized();
        if (n.Mode == GameUpscalingSettings.Default)
            return GameUpscalingSettings.Default;
        if (n.IsModeDefaults)
            return n.Mode;

        var parts = new List<string> { n.Mode };
        if (GameUpscalingSettings.SupportsStrength(n.Mode))
            parts.Add($"strength={n.Strength.ToString(CultureInfo.InvariantCulture)}");
        if (GameUpscalingSettings.SupportsDeblur(n.Mode))
            parts.Add($"deblur={n.Deblur.ToString(CultureInfo.InvariantCulture)}");
        if (GameUpscalingSettings.SupportsAntiRinging(n.Mode))
            parts.Add($"ar={(n.AntiRinging ? "1" : "0")}");
        parts.Add($"min={n.MinScalePercent.ToString(CultureInfo.InvariantCulture)}");
        return string.Join(';', parts);
    }

    public static GameUpscalingConfig Parse(string? raw)
    {
        if (string.IsNullOrWhiteSpace(raw))
            return Default;
        string[] parts = raw.Trim().Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
        if (parts.Length == 0)
            return Default;
        string mode = GameUpscalingSettings.NormalizeMode(parts[0]);
        if (mode == GameUpscalingSettings.Default)
            return Default;

        GameUpscalingConfig cfg = ForMode(mode);
        for (int i = 1; i < parts.Length; i++)
        {
            int eq = parts[i].IndexOf('=');
            if (eq <= 0 || eq >= parts[i].Length - 1)
                continue;
            string k = parts[i][..eq].Trim().ToLowerInvariant();
            string v = parts[i][(eq + 1)..].Trim();
            switch (k)
            {
                case "strength" when int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int s):
                    cfg = cfg with { Strength = s };
                    break;
                case "deblur" when int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int d):
                    cfg = cfg with { Deblur = d };
                    break;
                case "ar":
                case "antiring":
                case "anti_ring":
                    if (v == "1" || string.Equals(v, "true", StringComparison.OrdinalIgnoreCase))
                        cfg = cfg with { AntiRinging = true };
                    else if (v == "0" || string.Equals(v, "false", StringComparison.OrdinalIgnoreCase))
                        cfg = cfg with { AntiRinging = false };
                    break;
                case "min":
                case "minscale":
                case "min_scale":
                    if (int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int m))
                        cfg = cfg with { MinScalePercent = m };
                    break;
            }
        }
        return cfg.Normalized();
    }

    public IReadOnlyDictionary<string, string> BuildEnvironment()
    {
        GameUpscalingConfig n = Normalized();
        var env = new Dictionary<string, string>(StringComparer.Ordinal);
        if (n.Mode == GameUpscalingSettings.Default)
            return env;

        env[GameUpscalingSettings.EnvMode] = n.Mode;
        if (GameUpscalingSettings.SupportsStrength(n.Mode))
            env[GameUpscalingSettings.EnvStrength] = n.Strength.ToString(CultureInfo.InvariantCulture);
        if (GameUpscalingSettings.SupportsDeblur(n.Mode))
            env[GameUpscalingSettings.EnvDeblur] = n.Deblur.ToString(CultureInfo.InvariantCulture);
        if (GameUpscalingSettings.SupportsAntiRinging(n.Mode))
            env[GameUpscalingSettings.EnvAntiRing] = n.AntiRinging ? "1" : "0";
        env[GameUpscalingSettings.EnvMinScale] = n.MinScalePercent.ToString(CultureInfo.InvariantCulture);
        return env;
    }
}

public sealed record GameUpscalingPreset(string Id, GameUpscalingConfig Config);

public static class GameUpscalingSettings
{
    public const string Default = "default";
    public const string Anime4K = "anime4k";
    public const string Cas = "cas";
    public const string Lanczos = "lanczos";
    public const string Nearest = "nearest";

    public const string EnvMode = "ALICEHUB_UPSCALER";
    public const string EnvStrength = "ALICEHUB_UPSCALER_STRENGTH";
    public const string EnvDeblur = "ALICEHUB_UPSCALER_DEBLUR";
    public const string EnvAntiRing = "ALICEHUB_UPSCALER_ANTI_RING";
    public const string EnvMinScale = "ALICEHUB_UPSCALER_MIN_SCALE";

    public static IReadOnlyList<string> AllEnvironmentKeys { get; } =
        [EnvMode, EnvStrength, EnvDeblur, EnvAntiRing, EnvMinScale];

    public static IReadOnlyList<string> Options { get; } = [Default, Anime4K, Cas, Lanczos, Nearest];

    public static IReadOnlyList<GameUpscalingPreset> Presets { get; } =
    [
        new("original", GameUpscalingConfig.Default),
        new("anime_balanced", new GameUpscalingConfig(Anime4K, 80, 0, true, 120)),
        new("anime_crisp", new GameUpscalingConfig(Anime4K, 130, 50, true, 110)),
        new("sharp_text", new GameUpscalingConfig(Cas, 85, 0, false, 100)),
        new("hd_smooth", new GameUpscalingConfig(Lanczos, 20, 0, true, 100)),
        new("retro_pixel", new GameUpscalingConfig(Nearest, 0, 0, false, 100)),
    ];

    public static bool IsSupported(GameEngine engine) =>
        engine is GameEngine.System3 or GameEngine.System35 or GameEngine.System4;

    public static bool SupportsStrength(string mode) =>
        NormalizeMode(mode) is Anime4K or Cas or Lanczos;

    public static int DefaultStrength(string mode) => NormalizeMode(mode) switch
    {
        Anime4K => 80,
        Cas => 75,
        _ => 0,
    };

    public static bool SupportsDeblur(string mode) => NormalizeMode(mode) == Anime4K;

    public static bool SupportsAntiRinging(string mode) =>
        NormalizeMode(mode) is Anime4K or Lanczos;

    public static int DefaultMinScalePercent(string mode) =>
        NormalizeMode(mode) == Anime4K ? 120 : 100;

    public static string Read(AppSettings settings, GameEntry game, string dataRoot) =>
        ReadConfig(settings, game, dataRoot).Mode;

    public static GameUpscalingConfig ReadConfig(AppSettings settings, GameEntry game, string dataRoot) =>
        IsSupported(game.Engine) && settings.PerGameUpscalers.TryGetValue(GamePreferenceKey.Get(game, dataRoot), out string? raw)
            ? GameUpscalingConfig.Parse(raw)
            : GameUpscalingConfig.Default;

    public static void Set(AppSettings settings, GameEntry game, string dataRoot, string mode) =>
        SetConfig(settings, game, dataRoot, GameUpscalingConfig.ForMode(mode));

    public static void SetConfig(AppSettings settings, GameEntry game, string dataRoot, GameUpscalingConfig config)
    {
        if (!IsSupported(game.Engine))
            return;

        string key = GamePreferenceKey.Get(game, dataRoot);
        GameUpscalingConfig normalized = config.Normalized();
        if (normalized.Mode == Default)
            settings.PerGameUpscalers.Remove(key);
        else
            settings.PerGameUpscalers[key] = normalized.Serialize();
    }

    public static string NormalizeMode(string? mode)
    {
        if (string.IsNullOrWhiteSpace(mode))
            return Default;
        string token = mode.Trim();
        int semi = token.IndexOf(';');
        if (semi >= 0)
            token = token[..semi].Trim();
        return token.ToLowerInvariant() switch
        {
            Anime4K => Anime4K,
            Cas => Cas,
            Lanczos => Lanczos,
            Nearest => Nearest,
            _ => Default,
        };
    }
}
