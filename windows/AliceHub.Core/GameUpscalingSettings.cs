namespace AliceHub.Core;

public static class GameUpscalingSettings
{
    public const string Default = "default";
    public const string Anime4K = "anime4k";
    public const string Lanczos = "lanczos";
    public const string Nearest = "nearest";
    public static IReadOnlyList<string> Options { get; } = [Default, Anime4K, Lanczos, Nearest];

    public static bool IsSupported(GameEngine engine) =>
        engine is GameEngine.System3 or GameEngine.System35 or GameEngine.System4;

    public static string Read(AppSettings settings, GameEntry game, string dataRoot) =>
        IsSupported(game.Engine) && settings.PerGameUpscalers.TryGetValue(GamePreferenceKey.Get(game, dataRoot), out string? mode)
            ? Normalize(mode)
            : Default;

    public static void Set(AppSettings settings, GameEntry game, string dataRoot, string mode)
    {
        if (!IsSupported(game.Engine))
            return;

        string key = GamePreferenceKey.Get(game, dataRoot);
        string normalizedMode = Normalize(mode);
        if (normalizedMode == Default)
            settings.PerGameUpscalers.Remove(key);
        else
            settings.PerGameUpscalers[key] = normalizedMode;
    }

    private static string Normalize(string? mode) => mode?.Trim().ToLowerInvariant() switch
    {
        Anime4K => Anime4K,
        Lanczos => Lanczos,
        Nearest => Nearest,
        _ => Default,
    };
}
