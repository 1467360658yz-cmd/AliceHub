namespace AliceHub.Core;

public static class GameTextEncoding
{
    public const string Inherit = "";
    public const string Auto = "auto";
    public const string Sjis = "sjis";
    public const string Gbk = "gbk";
    public const string Utf8 = "utf8";

    public static bool SupportsCustomFont(GameEngine engine) => engine is GameEngine.System4 or GameEngine.System35;
    public static bool SupportsFontScale(GameEngine engine) => engine is GameEngine.System4 or GameEngine.System35;
    public static bool SupportsScrollbarScale(GameEngine engine) => engine == GameEngine.System4;
    public static bool SupportsUiScale(GameEngine engine) => SupportsFontScale(engine);
    public static bool SupportsTextEncoding(GameEngine engine) => engine is GameEngine.System4 or GameEngine.System35;

    public static string GetOverride(AppSettings settings, GameEntry game, string dataRoot)
    {
        if (!SupportsTextEncoding(game.Engine) ||
            !settings.PerGameEncodings.TryGetValue(GamePreferenceKey.Get(game, dataRoot), out string? value))
            return Inherit;

        return string.Equals(value?.Trim(), Auto, StringComparison.OrdinalIgnoreCase)
            ? Auto
            : EngineLauncher.NormalizeEncodingCli(value) ?? Inherit;
    }

    public static string? ResolveEffectiveCliEncoding(AppSettings settings, GameEntry game, string dataRoot)
    {
        if (!SupportsTextEncoding(game.Engine))
            return null;

        return GetOverride(settings, game, dataRoot) switch
        {
            Auto => null,
            Inherit => EngineLauncher.NormalizeEncodingCli(settings.DefaultEncoding),
            string encoding => encoding,
        };
    }

    public static bool HasMaiRemapTable(string gameFolderPath) =>
        GameLibrary.FindRelativeFileIgnoreCase(GameLibrary.ResolveEffectiveGameDirectory(gameFolderPath), "mai/word.mai") is not null;
}
