namespace AliceHub.Core;

public static class GameArtwork
{
    public static string GetBundledFileName(string gameId)
    {
        string key = new(gameId.Where(char.IsAsciiLetterOrDigit).Select(char.ToLowerInvariant).ToArray());
        return $"ic_game_{(key == "escalayerreboot" ? "escalayer_reboot" : key)}.webp";
    }
}
