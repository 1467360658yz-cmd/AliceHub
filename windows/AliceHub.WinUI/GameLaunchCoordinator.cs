using AliceHub.Core;

namespace AliceHub.WinUI;

internal sealed record GameLaunchOutcome(
    RunningGameState RunningState,
    RuntimeGameSession? RuntimeSession,
    bool FocusedExisting,
    string? SyncError);

/// <summary>
/// Unified WinUI launch orchestrator shared by LibraryPage and GameHubPage so
/// F23 (runtime session + floating overlay), F24 (WebDAV pre-launch sync), and
/// F25 (AI translation pipeline) always execute consistently from every entry point.
/// </summary>
internal static class GameLaunchCoordinator
{
    // Library and details can both request a launch while the async probe is in flight.
    private static readonly SemaphoreSlim LaunchGate = new(1, 1);

    internal static async Task<GameLaunchOutcome> LaunchOrReturnAsync(GameEntry game)
    {
        ArgumentNullException.ThrowIfNull(game);
        await LaunchGate.WaitAsync();
        try { return await LaunchOrReturnCoreAsync(game); }
        finally { LaunchGate.Release(); }
    }

    private static async Task<GameLaunchOutcome> LaunchOrReturnCoreAsync(GameEntry game)
    {
        RunningGameState current = RunningGameTracker.Shared.GetState();
        if (current.IsRunning)
        {
            bool sameInstance =
                string.Equals(current.InstanceId, game.InstanceId, StringComparison.OrdinalIgnoreCase) ||
                PathsEqual(current.FolderPath, game.FolderPath);
            if (sameInstance)
            {
                if (EngineLauncher.TryFocusRunningGame(game, App.DataRoot) is { } focused)
                    return new GameLaunchOutcome(focused.RunningState, focused.RuntimeSession, FocusedExisting: true, SyncError: null);
            }
            else
            {
                throw new GameInstanceBusyException(
                    current.InstanceId ?? string.Empty,
                    isRunning: true,
                    operation: "launch",
                    $"Another game is already running (PID {current.ProcessId}). Return to or close it first.");
            }
        }

        if (game.Engine == GameEngine.System4)
            await System4GraphicsProbe.EnsureOpenGlReadyAsync(PortablePaths.FindEngineExecutable(GameEngine.System4));

        string? syncError = null;
        try
        {
            await App.WebDav.BeforeLaunchAsync(game);
        }
        catch (Exception ex)
        {
            syncError = WebDavText.Failed(ex);
        }

        EngineLauncher.EngineLaunchResult launch = TranslationUi.LaunchWithSession(game);
        if (!launch.FocusedExisting)
        {
            if (game.Engine == GameEngine.System4 && launch.RuntimeSession is { } session)
                await System4GraphicsProbe.WaitForGraphicsAsync(session);
            App.Logger.Log("INFO", "Engine", $"Launched {game.Title} ({game.EngineDisplayName})");
            if (launch.RuntimeSession is { SupportsRuntimeIpc: true } runtimeSession &&
                runtimeSession.Preferences.FloatingControlsEnabled)
            {
                App.OpenOrFocusRuntimeControls(runtimeSession);
            }
        }

        return new GameLaunchOutcome(launch.RunningState, launch.RuntimeSession, launch.FocusedExisting, syncError);
    }

    internal static void OpenOrToggleRuntimeControls(GameEntry game)
    {
        ArgumentNullException.ThrowIfNull(game);

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, App.DataRoot);
        RuntimeGameSession? session = RuntimeSessionManager.Shared.GetSessionForInstance(instanceId);
        if (session is not null)
        {
            App.OpenOrFocusRuntimeControls(session);
            return;
        }

        RuntimeControlPreferences prefs = RuntimeControlPreferences.Load(App.DataRoot, instanceId);
        prefs.FloatingControlsEnabled = !prefs.FloatingControlsEnabled;
        prefs.Save(App.DataRoot, instanceId);
        string displayTitle = game.GetDisplayTitle(lang);
        App.MainAppWindow?.ShowBanner(prefs.FloatingControlsEnabled
            ? Strings.T(lang,
                $"已为「{displayTitle}」开启启动时运行时控制浮窗",
                $"Enabled floating runtime controls for {displayTitle}",
                $"「{displayTitle}」の起動時ランタイム制御フロートを有効にしました")
            : Strings.T(lang,
                $"已为「{displayTitle}」关闭启动时运行时控制浮窗",
                $"Disabled floating runtime controls for {displayTitle}",
                $"「{displayTitle}」の起動時ランタイム制御フロートを無効にしました"));
    }

    private static bool PathsEqual(string? a, string? b) =>
        !string.IsNullOrWhiteSpace(a) &&
        !string.IsNullOrWhiteSpace(b) &&
        string.Equals(
            GameInstanceIdentity.NormalizePath(a),
            GameInstanceIdentity.NormalizePath(b),
            StringComparison.OrdinalIgnoreCase);
}
