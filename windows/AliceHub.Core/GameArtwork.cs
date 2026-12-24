namespace AliceHub.Core;

public static class GameArtwork
{
    private static readonly SemaphoreSlim LoadSlots = new(2, 2);

    // Wait without occupying a worker. Even an immediately available slot must
    // move synchronous file metadata access and native decoding off the UI thread.
    public static async Task<T> LoadAsync<T>(Func<CancellationToken, Task<T>> load, CancellationToken cancellation)
    {
        await LoadSlots.WaitAsync(cancellation).ConfigureAwait(false);
        try
        {
            return await Task.Run(() => load(cancellation), cancellation).ConfigureAwait(false);
        }
        finally
        {
            LoadSlots.Release();
        }
    }

    public static string GetBundledFileName(string gameId)
    {
        string key = new(gameId.Where(char.IsAsciiLetterOrDigit).Select(char.ToLowerInvariant).ToArray());
        return $"ic_game_{(key == "escalayerreboot" ? "escalayer_reboot" : key)}.webp";
    }
}
