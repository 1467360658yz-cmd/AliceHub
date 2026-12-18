using System.Diagnostics;

namespace AliceHub.Core;

/// <summary>
/// Represents one launched game process with isolated per-instance preferences,
/// per-instance modifier config, and a per-launch IPC mailbox directory.
/// </summary>
public sealed class RuntimeGameSession : IDisposable
{
    private bool _disposed;
    private int _quitRequested;

    public bool TryMarkQuitRequested() =>
        Interlocked.Exchange(ref _quitRequested, 1) == 0;

    public RuntimeGameSession(
        string launchId,
        string instanceId,
        GameEntry game,
        string dataRoot,
        string ipcDirectory,
        string modifierConfigPath,
        RuntimeControlPreferences preferences,
        Process? process)
    {
        LaunchId = launchId;
        InstanceId = instanceId;
        Game = game;
        DataRoot = dataRoot;
        IpcDirectory = ipcDirectory;
        ModifierConfigPath = modifierConfigPath;
        Preferences = preferences;
        Process = process;
        ProcessId = TryGetPid(process);
        StartedAtUtc = DateTimeOffset.UtcNow;
        Client = SupportsRuntimeIpc && !string.IsNullOrWhiteSpace(ipcDirectory)
            ? new RuntimeControlClient(ipcDirectory)
            : null;
    }

    private static int? TryGetPid(Process? process)
    {
        if (process is null)
            return null;
        try { return process.Id; } catch { return null; }
    }

    public string LaunchId { get; }
    public string InstanceId { get; }
    public GameEntry Game { get; }
    public string DataRoot { get; }
    public string IpcDirectory { get; }
    public string ModifierConfigPath { get; }
    public RuntimeControlPreferences Preferences { get; }
    public Process? Process { get; }
    public int? ProcessId { get; }
    public DateTimeOffset StartedAtUtc { get; }
    public RuntimeControlClient? Client { get; }

    public bool SupportsRuntimeIpc =>
        Game.Engine is GameEngine.System4 or GameEngine.System35 or GameEngine.System3;

    public bool SupportsSpeedAndSkip =>
        Game.Engine is GameEngine.System4 or GameEngine.System35;

    public bool SupportsMovieSkip =>
        Game.Engine == GameEngine.System4;

    public bool SupportsFontScale =>
        Game.Engine is GameEngine.System4 or GameEngine.System35;

    public bool SupportsScrollbarScale =>
        Game.Engine == GameEngine.System4;

    public bool SupportsUiScale => SupportsFontScale;

    public bool SupportsLiveUpscaler =>
        Game.Engine is GameEngine.System4 or GameEngine.System35;

    public bool SupportsScreenshot => SupportsRuntimeIpc;

    public string? LastScreenshotPath { get; private set; }

    public string GetScreenshotsDirectory(string? preferredPicturesDir = null) =>
        RuntimeControlClient.ResolveScreenshotsFolderToOpen(DataRoot, LastScreenshotPath, preferredPicturesDir);

    public string BuildOpenScreenshotsArguments(string? preferredPicturesDir = null) =>
        RuntimeControlClient.BuildExplorerRevealArguments(DataRoot, LastScreenshotPath, preferredPicturesDir);

    public async Task<bool> SetUpscalerAsync(GameUpscalingConfig config, CancellationToken ct = default)
    {
        if (!SupportsLiveUpscaler || Client is null || !IsAlive)
            return false;
        return await Client.SetUpscalerAsync(config, ct).ConfigureAwait(false);
    }

    public Task<ScreenshotResult> TakeCleanScreenshotAsync(CancellationToken ct = default) =>
        TakeCleanScreenshotAsync(preferredPicturesDir: null, ct: ct);

    public async Task<ScreenshotResult> TakeCleanScreenshotAsync(
        string? preferredPicturesDir,
        CancellationToken ct = default)
    {
        if (!SupportsScreenshot)
            return new ScreenshotResult(false, string.Empty, "unsupported");
        if (Client is null || !IsAlive)
            return new ScreenshotResult(false, string.Empty, "not_running");

        string outputPath = RuntimeControlClient.PickScreenshotFilePath(
            Game.Title,
            Game.Engine,
            DataRoot,
            preferredPicturesDir: preferredPicturesDir);

        string? parentDir = Path.GetDirectoryName(outputPath);
        if (!string.IsNullOrEmpty(parentDir))
        {
            try
            {
                Directory.CreateDirectory(parentDir);
            }
            catch
            {
                return new ScreenshotResult(false, string.Empty, "mkdir_failed");
            }
        }

        ScreenshotResult result = await Client.TakeScreenshotAsync(outputPath, ct).ConfigureAwait(false);
        if (result.Ok && !string.IsNullOrWhiteSpace(result.Path))
            LastScreenshotPath = result.Path;
        return result;
    }

    public bool IsAlive
    {
        get
        {
            if (_disposed)
                return false;
            if (Process is null)
                return true;
            try
            {
                return !Process.HasExited;
            }
            catch
            {
                return false;
            }
        }
    }

    public void SavePreferences()
    {
        Preferences.Save(DataRoot, InstanceId);
    }

    public void Dispose()
    {
        if (_disposed)
            return;
        _disposed = true;
        Client?.Dispose();
        try
        {
            if (Directory.Exists(IpcDirectory))
                Directory.Delete(IpcDirectory, recursive: true);
        }
        catch
        {
            // Best-effort cleanup of stale IPC directory.
        }
    }
}

/// <summary>
/// Manages launched runtime sessions, per-instance IPC isolation, and automatic
/// cleanup when a game exits.
/// </summary>
public sealed class RuntimeSessionManager
{
    public static RuntimeSessionManager Shared { get; } = new();

    private readonly object _lock = new();
    private readonly Dictionary<string, RuntimeGameSession> _sessions = new(StringComparer.Ordinal);
    private string? _activeLaunchId;

    public event EventHandler<RuntimeGameSession>? SessionStarted;
    public event EventHandler<RuntimeGameSession>? SessionEnded;

    public RuntimeGameSession? ActiveSession
    {
        get
        {
            RuntimeGameSession? result;
            List<RuntimeGameSession>? dead;
            lock (_lock)
            {
                dead = PruneExitedLocked();
                if (_activeLaunchId is not null && _sessions.TryGetValue(_activeLaunchId, out var active))
                    result = active;
                else
                    result = _sessions.Values.LastOrDefault();
            }
            FinalizeExited(dead);
            return result;
        }
    }

    public IReadOnlyList<RuntimeGameSession> GetActiveSessions()
    {
        List<RuntimeGameSession> result;
        List<RuntimeGameSession>? dead;
        lock (_lock)
        {
            dead = PruneExitedLocked();
            result = _sessions.Values.ToList();
        }
        FinalizeExited(dead);
        return result;
    }

    public RuntimeGameSession? GetSessionForInstance(string instanceId)
    {
        RuntimeGameSession? result;
        List<RuntimeGameSession>? dead;
        lock (_lock)
        {
            dead = PruneExitedLocked();
            result = _sessions.Values.FirstOrDefault(
                s => string.Equals(s.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase));
        }
        FinalizeExited(dead);
        return result;
    }

    public Task<ScreenshotResult> TakeCleanScreenshotAsync(CancellationToken ct = default)
    {
        var session = ActiveSession;
        if (session is null)
            return Task.FromResult(new ScreenshotResult(false, string.Empty, "no_active_session"));
        return session.TakeCleanScreenshotAsync(ct);
    }

    public Task<bool> TryApplyUpscalerForGameAsync(
        GameEntry game,
        string dataRoot,
        GameUpscalingConfig config,
        CancellationToken ct = default)
    {
        if (game.Engine is not (GameEngine.System4 or GameEngine.System35))
            return Task.FromResult(false);
        string instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, dataRoot);
        RuntimeGameSession? session = GetSessionForInstance(instanceId);
        if (session is null || !session.SupportsLiveUpscaler || !session.IsAlive)
            return Task.FromResult(false);
        return session.SetUpscalerAsync(config, ct);
    }

    public RuntimeGameSession LaunchGame(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir = null)
    {
        var result = EngineLauncher.LaunchWithRuntimeSession(
            game,
            settings,
            dataRoot,
            baseDir,
            sessionManager: this);
        if (result.RuntimeSession is not null)
            return result.RuntimeSession;

        string instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, dataRoot);
        return GetSessionForInstance(instanceId)
            ?? throw new InvalidOperationException("Failed to register runtime game session.");
    }

    public void RegisterSession(RuntimeGameSession session)
    {
        lock (_lock)
        {
            _sessions[session.LaunchId] = session;
            _activeLaunchId = session.LaunchId;
        }

        if (session.Process is not null)
        {
            try
            {
                session.Process.EnableRaisingEvents = true;
                session.Process.Exited += (_, _) => EndSession(session.LaunchId);
                if (session.Process.HasExited)
                {
                    EndSession(session.LaunchId);
                    return;
                }
            }
            catch
            {
                // Ignore if process already exited or cannot raise events.
            }
        }

        SessionStarted?.Invoke(this, session);
    }

    public bool EndSession(string launchId)
    {
        RuntimeGameSession? removed;
        lock (_lock)
        {
            if (!_sessions.Remove(launchId, out removed))
                return false;
            if (string.Equals(_activeLaunchId, launchId, StringComparison.Ordinal))
                _activeLaunchId = _sessions.Keys.LastOrDefault();
        }

        removed.Dispose();
        SessionEnded?.Invoke(this, removed);
        return true;
    }

    public static void CleanupStaleIpcDirectories(string dataRoot, IReadOnlySet<string>? activeIpcDirs = null)
    {
        var root = RuntimeInstanceIdentity.GetRuntimeIpcRoot(dataRoot);
        if (!Directory.Exists(root))
            return;

        foreach (var dir in Directory.EnumerateDirectories(root))
        {
            if (activeIpcDirs is not null && activeIpcDirs.Contains(Path.GetFullPath(dir)))
                continue;
            try
            {
                Directory.Delete(dir, recursive: true);
            }
            catch
            {
                // Best-effort cleanup.
            }
        }
    }

    private List<RuntimeGameSession>? PruneExitedLocked()
    {
        List<RuntimeGameSession>? dead = null;
        foreach (var s in _sessions.Values)
        {
            if (!s.IsAlive)
            {
                dead ??= [];
                dead.Add(s);
            }
        }
        if (dead is null)
            return null;
        foreach (var s in dead)
        {
            _sessions.Remove(s.LaunchId);
            if (string.Equals(_activeLaunchId, s.LaunchId, StringComparison.Ordinal))
                _activeLaunchId = _sessions.Keys.LastOrDefault();
        }
        return dead;
    }

    private void FinalizeExited(List<RuntimeGameSession>? dead)
    {
        if (dead is null)
            return;
        foreach (var s in dead)
        {
            s.Dispose();
            SessionEnded?.Invoke(this, s);
        }
    }
}
