using System.Diagnostics;
using System.Runtime.InteropServices;

namespace AliceHub.Core;

public sealed record RunningGameState(
    bool IsRunning,
    string? InstanceId,
    string? TitleKey,
    string? FolderPath,
    string? SaveDirectory,
    string? LaunchTarget,
    GameEngine Engine,
    int? ProcessId,
    DateTimeOffset? StartedAtUtc)
{
    public static RunningGameState Idle { get; } = new(
        IsRunning: false,
        InstanceId: null,
        TitleKey: null,
        FolderPath: null,
        SaveDirectory: null,
        LaunchTarget: null,
        Engine: GameEngine.Unknown,
        ProcessId: null,
        StartedAtUtc: null);
}

public sealed class GameInstanceBusyException : InvalidOperationException
{
    public string InstanceId { get; }
    public string? Operation { get; }
    public bool IsRunning { get; }

    public GameInstanceBusyException(string instanceId, bool isRunning, string? operation, string message)
        : base(message)
    {
        InstanceId = instanceId;
        IsRunning = isRunning;
        Operation = operation;
    }
}

public interface IRunningGameTracker
{
    RunningGameState GetState();
    bool IsInstanceRunning(string instanceId);
    bool IsPathRunning(string folderOrSavePath);
    event EventHandler<RunningGameState>? StateChanged;

    RunningGameState LaunchOrFocus(GameEntry game, AppSettings settings, string? dataRoot = null, string? baseDir = null);
    bool TryFocusRunningWindow();
    Task<bool> StopRunningAsync(TimeSpan? timeout = null, CancellationToken ct = default);

    IDisposable AcquireMutationLock(string instanceId, string? folderPath = null, string? saveDirectory = null, string? operation = null);
    bool TryAcquireMutationLock(string instanceId, out IDisposable? guard, string? folderPath = null, string? saveDirectory = null, string? operation = null);
    bool IsMutating(string instanceId);
}

public sealed class RunningGameTracker : IRunningGameTracker
{
    public static RunningGameTracker Shared { get; } = new();

    private sealed record ActiveMutation(
        Guid Token,
        string InstanceId,
        string? FolderPath,
        string? SaveDirectory,
        string? Operation);

    private readonly object _gate = new();
    private readonly Func<ProcessStartInfo, Process> _processStarter;
    private Task? _outputDrain;
    private readonly Func<int, bool> _windowFocuser;
    private readonly List<ActiveMutation> _mutations = [];

    private Process? _activeProcess;
    private RunningGameState _state = RunningGameState.Idle;

    public RunningGameTracker(
        Func<ProcessStartInfo, Process>? processStarter = null,
        Func<int, bool>? windowFocuser = null)
    {
        _processStarter = processStarter ?? DefaultStartProcess;
        _windowFocuser = windowFocuser ?? FocusProcessWindow;
    }

    public event EventHandler<RunningGameState>? StateChanged;

    public RunningGameState GetState()
    {
        RunningGameState? changedTo = null;
        RunningGameState current;
        lock (_gate)
        {
            if (ReconcileProcessLocked())
                changedTo = _state;
            current = _state;
        }
        if (changedTo is not null)
            RaiseStateChanged(changedTo);
        return current;
    }

    public bool IsInstanceRunning(string instanceId)
    {
        if (string.IsNullOrWhiteSpace(instanceId))
            return false;
        RunningGameState state = GetState();
        return state.IsRunning &&
               string.Equals(state.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase);
    }

    public bool IsPathRunning(string folderOrSavePath)
    {
        if (string.IsNullOrWhiteSpace(folderOrSavePath))
            return false;
        RunningGameState state = GetState();
        if (!state.IsRunning)
            return false;
        return PathsOverlap(folderOrSavePath, state.FolderPath) ||
               PathsOverlap(folderOrSavePath, state.SaveDirectory);
    }

    public bool IsMutating(string instanceId)
    {
        if (string.IsNullOrWhiteSpace(instanceId))
            return false;
        lock (_gate)
        {
            return _mutations.Any(m => string.Equals(m.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase));
        }
    }

    public RunningGameState LaunchOrFocus(
        GameEntry game,
        AppSettings settings,
        string? dataRoot = null,
        string? baseDir = null) =>
        EngineLauncher.LaunchWithRuntimeSession(
            game,
            settings,
            dataRoot,
            baseDir,
            tracker: this).RunningState;

    internal bool TryFocusSameInstance(GameEntry game, out Process? existingProcess, out RunningGameState state, string? dataRoot = null)
    {
        string normalizedFolder = GameInstanceIdentity.NormalizePath(game.FolderPath);
        string resolvedInstanceId = GameInstanceIdentity.ResolveInstanceId(game, dataRoot);

        RunningGameState? changedTo = null;
        int? focusPid = null;
        existingProcess = null;

        lock (_gate)
        {
            if (ReconcileProcessLocked())
                changedTo = _state;

            if (_state.IsRunning && _activeProcess is not null)
            {
                bool sameInstance =
                    string.Equals(_state.InstanceId, resolvedInstanceId, StringComparison.OrdinalIgnoreCase) ||
                    PathsOverlap(normalizedFolder, _state.FolderPath);
                if (sameInstance)
                {
                    existingProcess = _activeProcess;
                    focusPid = _state.ProcessId;
                    state = _state;
                }
                else
                {
                    state = _state;
                }
            }
            else
            {
                state = _state;
            }
        }

        if (changedTo is not null)
            RaiseStateChanged(changedTo);

        if (existingProcess is not null)
        {
            if (focusPid.HasValue)
                _windowFocuser(focusPid.Value);
            return true;
        }

        return false;
    }

    internal Process LaunchProcessInternal(
        GameEntry game,
        AppSettings settings,
        string resolvedDataRoot,
        string? baseDir,
        ProcessStartInfo? customStartInfo,
        DeveloperLogger? capture,
        out bool focusedExisting)
    {
        focusedExisting = false;
        string normalizedFolder = GameInstanceIdentity.NormalizePath(game.FolderPath);
        string resolvedInstanceId = GameInstanceIdentity.ResolveInstanceId(game, resolvedDataRoot);

        RunningGameState? changedTo = null;
        Process? started = null;
        Process? existing = null;
        int? focusPid = null;
        GameInstanceBusyException? busyError = null;

        lock (_gate)
        {
            if (ReconcileProcessLocked())
                changedTo = _state;

            if (_state.IsRunning)
            {
                bool sameInstance =
                    string.Equals(_state.InstanceId, resolvedInstanceId, StringComparison.OrdinalIgnoreCase) ||
                    PathsOverlap(normalizedFolder, _state.FolderPath);
                if (sameInstance && _activeProcess is not null)
                {
                    focusPid = _state.ProcessId;
                    existing = _activeProcess;
                }
                else
                {
                    busyError = new GameInstanceBusyException(
                        _state.InstanceId ?? string.Empty,
                        isRunning: true,
                        operation: "launch",
                        $"Another game is already running (PID {_state.ProcessId}). Return to or close it first.");
                }
            }
            else
            {
                string resolvedSaveDir = SaveManagementService.ResolveSelectedDirectory(resolvedDataRoot, game);
                ActiveMutation? conflict = FindConflictingMutationLocked(resolvedInstanceId, normalizedFolder, resolvedSaveDir);
                if (conflict is not null)
                {
                    busyError = new GameInstanceBusyException(
                        resolvedInstanceId,
                        isRunning: false,
                        operation: conflict.Operation,
                        $"Cannot launch while '{conflict.Operation ?? "file operation"}' is in progress for this instance.");
                }
                else
                {
                    ProcessStartInfo psi = customStartInfo ?? EngineLauncher.BuildLaunchInfo(game, settings, resolvedDataRoot, baseDir);
                    string launchTarget = psi.ArgumentList.Count > 0 ? psi.ArgumentList[^1] : normalizedFolder;
                    if (capture is not null)
                    {
                        psi.RedirectStandardOutput = true;
                        psi.RedirectStandardError = true;
                    }
                    started = _processStarter(psi);
                    if (capture is not null)
                    {
                        capture.BeginEngineCapture(Path.GetFileName(psi.FileName));
                        _outputDrain = CaptureOutput(started, capture);
                    }
                    AttachProcessLocked(started, game, resolvedInstanceId, normalizedFolder, resolvedSaveDir, launchTarget);
                    changedTo = _state;
                }
            }
        }

        if (changedTo is not null)
            RaiseStateChanged(changedTo);

        if (busyError is not null)
            throw busyError;

        if (existing is not null)
        {
            focusedExisting = true;
            if (focusPid.HasValue)
                _windowFocuser(focusPid.Value);
            return existing;
        }

        return started!;
    }

    private static Task CaptureOutput(Process process, DeveloperLogger capture)
    {
        var stdout = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var stderr = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        process.OutputDataReceived += (_, e) =>
        {
            if (e.Data is null) stdout.TrySetResult();
            else capture.AppendEngineOutput("stdout", e.Data);
        };
        process.ErrorDataReceived += (_, e) =>
        {
            if (e.Data is null) stderr.TrySetResult();
            else capture.AppendEngineOutput("stderr", e.Data);
        };
        process.BeginOutputReadLine();
        process.BeginErrorReadLine();
        return Task.WhenAll(stdout.Task, stderr.Task);
    }

    public bool TryFocusRunningWindow()
    {
        RunningGameState state = GetState();
        if (!state.IsRunning || !state.ProcessId.HasValue)
            return false;
        return _windowFocuser(state.ProcessId.Value);
    }

    public async Task<bool> StopRunningAsync(TimeSpan? timeout = null, CancellationToken ct = default)
    {
        Process? proc;
        RunningGameState? changedTo = null;
        lock (_gate)
        {
            if (ReconcileProcessLocked())
                changedTo = _state;
            proc = _activeProcess;
        }
        if (changedTo is not null)
            RaiseStateChanged(changedTo);
        if (proc is null)
            return true;

        TimeSpan effectiveTimeout = timeout ?? TimeSpan.FromSeconds(3);
        try
        {
            if (!proc.HasExited)
            {
                RuntimeGameSession? matchingSession = RuntimeSessionManager.Shared
                    .GetActiveSessions()
                    .FirstOrDefault(s => ReferenceEquals(s.Process, proc));
                if (matchingSession?.Client is { } client && matchingSession.TryMarkQuitRequested())
                {
                    try
                    {
                        bool quitRequested = await client.QuitGameAsync(ct).ConfigureAwait(false);
                        if (quitRequested && !proc.HasExited)
                        {
                            TimeSpan grace = effectiveTimeout < TimeSpan.FromMilliseconds(600)
                                ? effectiveTimeout
                                : TimeSpan.FromMilliseconds(600);
                            using var quitCts = CancellationTokenSource.CreateLinkedTokenSource(ct);
                            quitCts.CancelAfter(grace);
                            try
                            {
                                await proc.WaitForExitAsync(quitCts.Token).ConfigureAwait(false);
                            }
                            catch (OperationCanceledException) when (!ct.IsCancellationRequested)
                            {
                            }
                        }
                    }
                    catch (OperationCanceledException) when (ct.IsCancellationRequested)
                    {
                        throw;
                    }
                    catch
                    {
                    }
                }
            }

            if (!proc.HasExited)
            {
                try { proc.CloseMainWindow(); } catch { }
                using var cts = CancellationTokenSource.CreateLinkedTokenSource(ct);
                cts.CancelAfter(effectiveTimeout);
                try
                {
                    await proc.WaitForExitAsync(cts.Token).ConfigureAwait(false);
                }
                catch (OperationCanceledException) when (!ct.IsCancellationRequested)
                {
                    if (!proc.HasExited)
                    {
                        try { proc.Kill(entireProcessTree: true); } catch { }
                        try { await proc.WaitForExitAsync(ct).ConfigureAwait(false); } catch { }
                    }
                }
            }
        }
        catch
        {
        }

        RunningGameState after = GetState();
        return !after.IsRunning;
    }

    public IDisposable AcquireMutationLock(
        string instanceId,
        string? folderPath = null,
        string? saveDirectory = null,
        string? operation = null)
    {
        if (TryAcquireMutationLock(instanceId, out IDisposable? guard, folderPath, saveDirectory, operation) &&
            guard is not null)
        {
            return guard;
        }

        bool running = IsInstanceRunning(instanceId) ||
                       (!string.IsNullOrWhiteSpace(folderPath) && IsPathRunning(folderPath)) ||
                       (!string.IsNullOrWhiteSpace(saveDirectory) && IsPathRunning(saveDirectory));
        string reason = running
            ? $"Cannot run '{operation ?? "mutation"}' while the game instance is running."
            : $"Another operation is already modifying instance '{instanceId}'.";
        throw new GameInstanceBusyException(instanceId, running, operation, reason);
    }

    public bool TryAcquireMutationLock(
        string instanceId,
        out IDisposable? guard,
        string? folderPath = null,
        string? saveDirectory = null,
        string? operation = null)
    {
        guard = null;
        string normalizedFolder = string.IsNullOrWhiteSpace(folderPath)
            ? string.Empty
            : GameInstanceIdentity.NormalizePath(folderPath);
        string normalizedSave = string.IsNullOrWhiteSpace(saveDirectory)
            ? string.Empty
            : GameInstanceIdentity.NormalizePath(saveDirectory);

        RunningGameState? changedTo = null;
        bool acquired = false;
        lock (_gate)
        {
            if (ReconcileProcessLocked())
                changedTo = _state;

            bool conflict = false;
            if (_state.IsRunning)
            {
                conflict =
                    string.Equals(_state.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase) ||
                    PathsOverlap(normalizedFolder, _state.FolderPath) ||
                    PathsOverlap(normalizedFolder, _state.SaveDirectory) ||
                    PathsOverlap(normalizedSave, _state.FolderPath) ||
                    PathsOverlap(normalizedSave, _state.SaveDirectory);
            }

            if (!conflict && FindConflictingMutationLocked(instanceId, normalizedFolder, normalizedSave) is null)
            {
                var mutation = new ActiveMutation(
                    Guid.NewGuid(),
                    instanceId,
                    string.IsNullOrEmpty(normalizedFolder) ? null : normalizedFolder,
                    string.IsNullOrEmpty(normalizedSave) ? null : normalizedSave,
                    operation);
                _mutations.Add(mutation);
                guard = new MutationGuard(this, mutation.Token);
                acquired = true;
            }
        }

        if (changedTo is not null)
            RaiseStateChanged(changedTo);
        return acquired;
    }

    private void ReleaseMutation(Guid token)
    {
        lock (_gate)
        {
            _mutations.RemoveAll(m => m.Token == token);
        }
    }

    private ActiveMutation? FindConflictingMutationLocked(string instanceId, string? folderPath, string? saveDirectory)
    {
        foreach (ActiveMutation m in _mutations)
        {
            if (string.Equals(m.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase))
                return m;
            if (PathsOverlap(folderPath, m.FolderPath) || PathsOverlap(folderPath, m.SaveDirectory))
                return m;
            if (PathsOverlap(saveDirectory, m.FolderPath) || PathsOverlap(saveDirectory, m.SaveDirectory))
                return m;
        }
        return null;
    }

    private void AttachProcessLocked(
        Process process,
        GameEntry game,
        string resolvedInstanceId,
        string normalizedFolder,
        string normalizedSaveDir,
        string launchTarget)
    {
        _activeProcess = process;
        _state = new RunningGameState(
            IsRunning: true,
            InstanceId: resolvedInstanceId,
            TitleKey: game.TitleKey,
            FolderPath: normalizedFolder,
            SaveDirectory: normalizedSaveDir,
            LaunchTarget: launchTarget,
            Engine: game.Engine,
            ProcessId: SafeGetPid(process),
            StartedAtUtc: DateTimeOffset.UtcNow);

        try
        {
            process.EnableRaisingEvents = true;
            process.Exited += (_, _) => OnTrackedProcessExited(process);
            if (process.HasExited)
            {
                ClearActiveProcessLocked();
            }
        }
        catch
        {
            if (IsProcessDead(process))
                ClearActiveProcessLocked();
        }
    }

    private void OnTrackedProcessExited(Process exitedProcess)
    {
        RunningGameState? changedTo = null;
        lock (_gate)
        {
            if (ReferenceEquals(_activeProcess, exitedProcess))
            {
                ClearActiveProcessLocked();
                changedTo = _state;
            }
        }
        if (changedTo is not null)
            RaiseStateChanged(changedTo);
    }

    private bool ReconcileProcessLocked()
    {
        if (_activeProcess is null)
        {
            if (_state.IsRunning)
            {
                _state = RunningGameState.Idle;
                return true;
            }
            return false;
        }

        if (IsProcessDead(_activeProcess))
        {
            ClearActiveProcessLocked();
            return true;
        }
        return false;
    }

    private void ClearActiveProcessLocked()
    {
        Process? proc = _activeProcess;
        Task? drain = _outputDrain;
        _activeProcess = null;
        _outputDrain = null;
        _state = RunningGameState.Idle;
        if (proc is not null)
        {
            // Process.Close can wait for an Exited callback that needs _gate.
            // Never dispose inline under this lock, even if output has already drained.
            _ = (drain ?? Task.CompletedTask).ContinueWith(_ => DisposeProcess(proc), TaskScheduler.Default);
        }
    }

    private static void DisposeProcess(Process process)
    {
        try { process.Dispose(); } catch { }
    }

    private void RaiseStateChanged(RunningGameState state)
    {
        try
        {
            StateChanged?.Invoke(this, state);
        }
        catch
        {
        }
    }

    private static int? SafeGetPid(Process process)
    {
        try { return process.Id; } catch { return null; }
    }

    private static bool IsProcessDead(Process process)
    {
        try { return process.HasExited; } catch { return true; }
    }

    private static Process DefaultStartProcess(ProcessStartInfo psi) =>
        Process.Start(psi) ?? throw new InvalidOperationException($"Failed to start {Path.GetFileName(psi.FileName)}.");

    private static bool PathsOverlap(string? a, string? b)
    {
        if (string.IsNullOrWhiteSpace(a) || string.IsNullOrWhiteSpace(b))
            return false;
        string na = GameInstanceIdentity.NormalizePath(a);
        string nb = GameInstanceIdentity.NormalizePath(b);
        if (PathsOverlapNormalized(na, nb))
            return true;
        string ca = GameInstanceIdentity.ResolveCanonicalPath(na);
        string cb = GameInstanceIdentity.ResolveCanonicalPath(nb);
        return (!string.Equals(ca, na, StringComparison.OrdinalIgnoreCase) ||
                !string.Equals(cb, nb, StringComparison.OrdinalIgnoreCase)) &&
               PathsOverlapNormalized(ca, cb);
    }

    private static bool PathsOverlapNormalized(string na, string nb)
    {
        if (string.Equals(na, nb, StringComparison.OrdinalIgnoreCase))
            return true;
        string sep = Path.DirectorySeparatorChar.ToString();
        return na.StartsWith(nb + sep, StringComparison.OrdinalIgnoreCase) ||
               nb.StartsWith(na + sep, StringComparison.OrdinalIgnoreCase);
    }

    private static bool FocusProcessWindow(int processId)
    {
        if (!OperatingSystem.IsWindows())
            return false;
        try
        {
            nint hwnd = FindMainWindowForProcess(processId);
            if (hwnd == 0)
                return false;
            if (IsIconic(hwnd))
                ShowWindow(hwnd, SW_RESTORE);
            else
                ShowWindow(hwnd, SW_SHOW);
            return SetForegroundWindow(hwnd);
        }
        catch
        {
            return false;
        }
    }

    private static nint FindMainWindowForProcess(int processId)
    {
        try
        {
            using Process proc = Process.GetProcessById(processId);
            proc.Refresh();
            if (proc.MainWindowHandle != 0)
                return proc.MainWindowHandle;
        }
        catch
        {
        }

        nint found = 0;
        EnumWindows((hwnd, _) =>
        {
            if (!IsWindowVisible(hwnd))
                return true;
            GetWindowThreadProcessId(hwnd, out uint pid);
            if (pid == (uint)processId)
            {
                found = hwnd;
                return false;
            }
            return true;
        }, 0);
        return found;
    }

    private sealed class MutationGuard : IDisposable
    {
        private readonly RunningGameTracker _owner;
        private readonly Guid _token;
        private int _disposed;

        public MutationGuard(RunningGameTracker owner, Guid token)
        {
            _owner = owner;
            _token = token;
        }

        public void Dispose()
        {
            if (Interlocked.Exchange(ref _disposed, 1) == 0)
                _owner.ReleaseMutation(_token);
        }
    }

    private const int SW_SHOW = 5;
    private const int SW_RESTORE = 9;

    private delegate bool EnumWindowsProc(nint hwnd, nint lParam);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsProc lpEnumFunc, nint lParam);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(nint hWnd, out uint lpdwProcessId);

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(nint hWnd);

    [DllImport("user32.dll")]
    private static extern bool IsIconic(nint hWnd);

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(nint hWnd, int nCmdShow);

    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(nint hWnd);
}
