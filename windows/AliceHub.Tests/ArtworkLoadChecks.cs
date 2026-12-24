using AliceHub.Core;

internal static class ArtworkLoadChecks
{
    public static async Task RunAsync(Action<bool, string> check)
    {
        var bothStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        int starts = 0;
        async Task<int> Decode(CancellationToken token)
        {
            if (Interlocked.Increment(ref starts) == 2)
                bothStarted.TrySetResult();
            await release.Task.WaitAsync(token);
            return 1;
        }

        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(15));
        using var offscreen = CancellationTokenSource.CreateLinkedTokenSource(timeout.Token);
        Task<int> first = GameArtwork.LoadAsync(Decode, timeout.Token);
        Task<int> second = GameArtwork.LoadAsync(Decode, timeout.Token);
        await bothStarted.Task.WaitAsync(timeout.Token);
        Task<int> skipped = GameArtwork.LoadAsync(Decode, offscreen.Token);
        Task<int> visible = GameArtwork.LoadAsync(Decode, timeout.Token);
        offscreen.Cancel();
        try
        {
            await skipped;
            check(false, "Offscreen artwork request should be cancelled");
        }
        catch (OperationCanceledException) when (offscreen.IsCancellationRequested)
        {
            check(starts == 2, "Only two artwork reads run while the viewport changes");
        }
        release.SetResult();
        await Task.WhenAll(first, second, visible);
        check(starts == 3, "The next visible tile loads without decoding the recycled row");
    }
}
