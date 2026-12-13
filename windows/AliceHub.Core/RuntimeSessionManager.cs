using System.Diagnostics;

namespace AliceHub.Core;

/// <summary>
/// Represents one launched game process with isolated per-instance preferences,
/// per-instance modifier config, and a per-launch IPC mailbox directory.
/// </summary>
public sealed class RuntimeGameSession : IDisposable
{
    private bool _disposed;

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
        ProcessId = process?.Id;
        StartedAtUtc = DateTimeOffset.UtcNow;
        Client = SupportsRuntimeIpc ? new RuntimeControlClient(ipcDirectory) : null;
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
        Game.Engine is GameEngine.System4 or GameEngine.System35;

    public bool SupportsSpeedAndSkip =>
        Game.Engine == GameEngine.System4;

    public bool SupportsMovieSkip =>
        Game.Engine == GameEngine.System4;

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
            lock (_lock)
            {
                PruneExitedLocked();
                if (_activeLaunchId is not null && _sessions.TryGetValue(_activeLaunchId, out var active))
                    return active;
                return _sessions.Values.LastOrDefault();
            }
        }
    }

    public IReadOnlyList<RuntimeGameSession> GetActiveSessions()
    {
        lock (_lock)
        {
            PruneExitedLocked();
            return _sessions.Values.ToList();
        }
    }

    public RuntimeGameSession? GetSessionForInstance(string instanceId)
    {
        lock (_lock)
        {
            PruneExitedLocked();
            return _sessions.Values.FirstOrDefault(
                s => string.Equals(s.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase));
        }
    }

    public RuntimeGameSession LaunchGame(
        GameEntry game,
        AppSettings settings,
        string dataRoot,
        string? baseDir = null)
    {
        var instanceId = RuntimeInstanceIdentity.ComputeInstanceId(game, dataRoot);
        var prefs = RuntimeControlPreferences.Load(dataRoot, instanceId);
        var launchId = $"{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}-{Guid.NewGuid().ToString("N")[..8]}";
        var ipcDir = RuntimeInstanceIdentity.CreateLaunchIpcDirectory(dataRoot, launchId);
        var modConfigPath = RuntimeInstanceIdentity.GetInstanceModifierConfigPath(dataRoot, instanceId);

        Process? process;
        try
        {
            var psi = EngineLauncher.BuildLaunchInfo(
                game,
                settings,
                dataRoot,
                baseDir,
                ipcDirectory: ipcDir,
                instanceId: instanceId,
                preferences: prefs);
            process = Process.Start(psi)
                ?? throw new InvalidOperationException("Failed to start engine process.");
        }
        catch
        {
            try { if (Directory.Exists(ipcDir)) Directory.Delete(ipcDir, recursive: true); } catch { }
            throw;
        }

        var session = new RuntimeGameSession(
            launchId,
            instanceId,
            game,
            dataRoot,
            ipcDir,
            modConfigPath,
            prefs,
            process);

        RegisterSession(session);
        return session;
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

    private void PruneExitedLocked()
    {
        var dead = _sessions.Values.Where(s => !s.IsAlive).ToList();
        foreach (var s in dead)
        {
            _sessions.Remove(s.LaunchId);
            if (string.Equals(_activeLaunchId, s.LaunchId, StringComparison.Ordinal))
                _activeLaunchId = _sessions.Keys.LastOrDefault();
            s.Dispose();
        }
    }
}
