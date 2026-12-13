using AliceHub.Core;

internal static class RuntimeControlShutdownChecks
{
    public static async Task RunAsync(string root, Action<bool, string> check)
    {
        string ipc = Path.Combine(root, "runtime-control-shutdown");
        Directory.CreateDirectory(ipc);
        using var client = new RuntimeControlClient(ipc, TimeSpan.FromSeconds(30));

        using (var cancel = new CancellationTokenSource())
        {
            Task<RuntimeLiveSnapshot?> canceled = client.GetStateAsync(cancel.Token);
            cancel.Cancel();
            bool canceledByCaller = false;
            try { await canceled; }
            catch (OperationCanceledException) { canceledByCaller = true; }
            check(canceledByCaller, "RuntimeControlClient preserves caller cancellation before shutdown");
        }

        File.Delete(Path.Combine(ipc, RuntimeControlClient.RequestFileName));
        Task<RuntimeLiveSnapshot?> inFlight = client.GetStateAsync();
        Task<RuntimeLiveSnapshot?> queued = client.GetStateAsync();
        check(File.Exists(Path.Combine(ipc, RuntimeControlClient.RequestFileName)) &&
              !inFlight.IsCompleted && !queued.IsCompleted,
            "RuntimeControlClient shutdown fixture has one in-flight poll and one gate waiter");

        client.Dispose();
        client.Dispose();
        var results = await Task.WhenAll(inFlight, queued).WaitAsync(TimeSpan.FromSeconds(5));
        check(results.All(result => result is null) && await client.GetStateAsync() is null &&
              !await client.RestartGameAsync(),
            "RuntimeControlClient shutdown cancels in-flight and queued polls and disconnects later calls");
    }
}
