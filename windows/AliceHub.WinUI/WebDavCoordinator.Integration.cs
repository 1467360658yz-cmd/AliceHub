using AliceHub.Core;

namespace AliceHub.WinUI;

internal sealed partial class WebDavCoordinator
{
    static partial void ConnectSharedServices(string dataRoot, ref IWebDavIntegration? bridge)
    {
        bridge = new SharedWebDavIntegration(dataRoot, RunningGameTracker.Shared);
    }

    private sealed class SharedWebDavIntegration : IWebDavIntegration, IDisposable
    {
        private readonly string dataRoot;
        private readonly IRunningGameTracker tracker;
        private string? lastRunningInstanceId;
        private int disposed;

        public event Action<string>? GameExited;

        public SharedWebDavIntegration(string dataRoot, IRunningGameTracker tracker)
        {
            this.dataRoot = dataRoot;
            this.tracker = tracker;
            lastRunningInstanceId = tracker.GetState() is { IsRunning: true, InstanceId: { } id } ? id : null;
            this.tracker.StateChanged += OnTrackerStateChanged;
        }

        private void OnTrackerStateChanged(object? sender, RunningGameState state)
        {
            if (Volatile.Read(ref disposed) != 0)
                return;
            string? previous = lastRunningInstanceId;
            lastRunningInstanceId = state.IsRunning ? state.InstanceId : null;
            if (!state.IsRunning && !string.IsNullOrWhiteSpace(previous))
                GameExited?.Invoke(previous);
        }

        public string GetInstanceId(GameEntry game) => game.InstanceId;

        public IWebDavSaveTarget OpenTarget(GameEntry game, IReadOnlyList<GameEntry> library) =>
            new SharedWebDavSaveTarget(dataRoot, tracker, game, library);

        public bool IsRunning(GameEntry game) =>
            tracker.IsInstanceRunning(game.InstanceId) || tracker.IsPathRunning(game.FolderPath);

        public void Dispose()
        {
            if (Interlocked.Exchange(ref disposed, 1) != 0)
                return;
            tracker.StateChanged -= OnTrackerStateChanged;
            GameExited = null;
        }
    }
}
