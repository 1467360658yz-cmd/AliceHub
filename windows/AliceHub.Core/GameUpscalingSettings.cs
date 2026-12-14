using System.Globalization;

namespace AliceHub.Core;

public readonly record struct GameUpscalingConfig(
    string Mode,
    int Strength,
    int Deblur,
    int EdgeThreshold,
    int Softness,
    bool AntiRinging,
    int Vibrance,
    int GammaPercent,
    int MinScalePercent)
{
    public static GameUpscalingConfig Default { get; } = new(
        GameUpscalingSettings.Default, 0, 0, 0, 0, false, 0, 100, 100);

    public static GameUpscalingConfig ForMode(string? mode)
    {
        string normalized = GameUpscalingSettings.NormalizeMode(mode);
        if (normalized == GameUpscalingSettings.Default)
            return Default;
        return new GameUpscalingConfig(
            normalized,
            GameUpscalingSettings.DefaultStrength(normalized),
            0,
            GameUpscalingSettings.DefaultEdgeThreshold(normalized),
            GameUpscalingSettings.DefaultSoftness(normalized),
            GameUpscalingSettings.SupportsAntiRinging(normalized),
            0,
            100,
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
            GameUpscalingSettings.SupportsEdgeThreshold(mode) ? Math.Clamp(EdgeThreshold, 0, 100) : 0,
            GameUpscalingSettings.SupportsSoftness(mode) ? Math.Clamp(Softness, 0, 100) : 0,
            GameUpscalingSettings.SupportsAntiRinging(mode) && AntiRinging,
            Math.Clamp(Vibrance, -50, 50),
            Math.Clamp(GammaPercent, 70, 130),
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
        if (GameUpscalingSettings.SupportsEdgeThreshold(n.Mode))
            parts.Add($"edge={n.EdgeThreshold.ToString(CultureInfo.InvariantCulture)}");
        if (GameUpscalingSettings.SupportsSoftness(n.Mode))
            parts.Add($"soft={n.Softness.ToString(CultureInfo.InvariantCulture)}");
        if (GameUpscalingSettings.SupportsAntiRinging(n.Mode))
            parts.Add($"ar={(n.AntiRinging ? "1" : "0")}");
        if (n.Vibrance != 0)
            parts.Add($"vib={n.Vibrance.ToString(CultureInfo.InvariantCulture)}");
        if (n.GammaPercent != 100)
            parts.Add($"gamma={n.GammaPercent.ToString(CultureInfo.InvariantCulture)}");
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
                case "edge":
                case "edge_threshold":
                    if (int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int e))
                        cfg = cfg with { EdgeThreshold = e };
                    break;
                case "soft":
                case "softness":
                    if (int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int so))
                        cfg = cfg with { Softness = so };
                    break;
                case "ar":
                case "antiring":
                case "anti_ring":
                    if (v == "1" || string.Equals(v, "true", StringComparison.OrdinalIgnoreCase))
                        cfg = cfg with { AntiRinging = true };
                    else if (v == "0" || string.Equals(v, "false", StringComparison.OrdinalIgnoreCase))
                        cfg = cfg with { AntiRinging = false };
                    break;
                case "vib":
                case "vibrance":
                    if (int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int vb))
                        cfg = cfg with { Vibrance = vb };
                    break;
                case "gamma" when int.TryParse(v, NumberStyles.Integer, CultureInfo.InvariantCulture, out int g):
                    cfg = cfg with { GammaPercent = g };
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
        if (GameUpscalingSettings.SupportsEdgeThreshold(n.Mode))
            env[GameUpscalingSettings.EnvEdgeThreshold] = n.EdgeThreshold.ToString(CultureInfo.InvariantCulture);
        if (GameUpscalingSettings.SupportsSoftness(n.Mode))
            env[GameUpscalingSettings.EnvSoftness] = n.Softness.ToString(CultureInfo.InvariantCulture);
        if (GameUpscalingSettings.SupportsAntiRinging(n.Mode))
            env[GameUpscalingSettings.EnvAntiRing] = n.AntiRinging ? "1" : "0";
        env[GameUpscalingSettings.EnvVibrance] = n.Vibrance.ToString(CultureInfo.InvariantCulture);
        env[GameUpscalingSettings.EnvGamma] = n.GammaPercent.ToString(CultureInfo.InvariantCulture);
        env[GameUpscalingSettings.EnvMinScale] = n.MinScalePercent.ToString(CultureInfo.InvariantCulture);
        return env;
    }
}

public sealed record GameUpscalingPreset(string Id, GameUpscalingConfig Config);

public static class GameUpscalingSettings
{
    public const string Default = "default";
    public const string Anime4K = "anime4k";
    public const string Fsr = "fsr";
    public const string Cas = "cas";
    public const string Lanczos = "lanczos";
    public const string CatmullRom = "catmull_rom";
    public const string Xbrz = "xbrz";
    public const string SharpBilinear = "sharp_bilinear";
    public const string Nearest = "nearest";

    public const string EnvMode = "ALICEHUB_UPSCALER";
    public const string EnvStrength = "ALICEHUB_UPSCALER_STRENGTH";
    public const string EnvDeblur = "ALICEHUB_UPSCALER_DEBLUR";
    public const string EnvEdgeThreshold = "ALICEHUB_UPSCALER_EDGE_THRESHOLD";
    public const string EnvSoftness = "ALICEHUB_UPSCALER_SOFTNESS";
    public const string EnvAntiRing = "ALICEHUB_UPSCALER_ANTI_RING";
    public const string EnvVibrance = "ALICEHUB_UPSCALER_VIBRANCE";
    public const string EnvGamma = "ALICEHUB_UPSCALER_GAMMA";
    public const string EnvMinScale = "ALICEHUB_UPSCALER_MIN_SCALE";

    public static IReadOnlyList<string> AllEnvironmentKeys { get; } =
        [EnvMode, EnvStrength, EnvDeblur, EnvEdgeThreshold, EnvSoftness, EnvAntiRing, EnvVibrance, EnvGamma, EnvMinScale];

    public static IReadOnlyList<string> Options { get; } =
        [Default, Anime4K, Fsr, Cas, Lanczos, CatmullRom, Xbrz, SharpBilinear, Nearest];

    public static IReadOnlyList<GameUpscalingPreset> Presets { get; } =
    [
        new("original", GameUpscalingConfig.Default),
        new("anime_balanced", new GameUpscalingConfig(Anime4K, 80, 0, 15, 0, true, 0, 100, 120)),
        new("anime_crisp", new GameUpscalingConfig(Anime4K, 130, 50, 20, 0, true, 10, 100, 110)),
        new("fsr_ultra", new GameUpscalingConfig(Fsr, 95, 0, 15, 0, true, 5, 100, 100)),
        new("sharp_text", new GameUpscalingConfig(Cas, 85, 0, 10, 0, false, 0, 100, 100)),
        new("soft_hd", new GameUpscalingConfig(CatmullRom, 15, 0, 0, 15, true, 5, 100, 100)),
        new("pixel_vector", new GameUpscalingConfig(Xbrz, 100, 0, 20, 10, false, 0, 100, 100)),
        new("retro_sharp", new GameUpscalingConfig(SharpBilinear, 0, 0, 0, 25, false, 0, 100, 100)),
    ];

    public static bool IsSupported(GameEngine engine) =>
        engine is GameEngine.System3 or GameEngine.System35 or GameEngine.System4;

    public static bool SupportsStrength(string mode) =>
        NormalizeMode(mode) is Anime4K or Fsr or Cas or Lanczos or CatmullRom or Xbrz;

    public static int DefaultStrength(string mode) => NormalizeMode(mode) switch
    {
        Anime4K => 80,
        Fsr => 85,
        Cas => 75,
        Xbrz => 100,
        _ => 0,
    };

    public static bool SupportsDeblur(string mode) => NormalizeMode(mode) == Anime4K;

    public static bool SupportsEdgeThreshold(string mode) =>
        NormalizeMode(mode) is Anime4K or Fsr or Cas or Xbrz;

    public static int DefaultEdgeThreshold(string mode) => NormalizeMode(mode) switch
    {
        Anime4K or Fsr => 15,
        Cas => 10,
        Xbrz => 20,
        _ => 0,
    };

    public static bool SupportsSoftness(string mode) =>
        NormalizeMode(mode) is not (Default or Nearest);

    public static int DefaultSoftness(string mode) =>
        NormalizeMode(mode) == SharpBilinear ? 25 : 0;

    public static bool SupportsAntiRinging(string mode) =>
        NormalizeMode(mode) is Anime4K or Fsr or Lanczos or CatmullRom;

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
            Fsr => Fsr,
            Cas => Cas,
            Lanczos => Lanczos,
            CatmullRom => CatmullRom,
            Xbrz => Xbrz,
            SharpBilinear => SharpBilinear,
            Nearest => Nearest,
            _ => Default,
        };
    }
}
