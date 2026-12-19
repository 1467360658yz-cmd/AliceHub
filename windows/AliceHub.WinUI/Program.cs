using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using System.Runtime.InteropServices;

namespace AliceHub.WinUI;

public static class Program
{
    internal const string SingleInstanceMutexName = @"Local\AliceHub_SingleInstance_Mutex";

    [DllImport("kernel32.dll")]
    private static extern bool AttachConsole(int dwProcessId);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern nint FindWindowW(string? lpClassName, string? lpWindowName);

    [DllImport("user32.dll")]
    private static extern bool IsIconic(nint hWnd);

    [DllImport("user32.dll")]
    private static extern bool ShowWindow(nint hWnd, int nCmdShow);

    [DllImport("user32.dll")]
    private static extern bool SetForegroundWindow(nint hWnd);

    private const int ATTACH_PARENT_PROCESS = -1;
    private const int SW_RESTORE = 9;

    private static readonly object MutexLock = new();
    private static Mutex? _singleInstanceMutex;
    private static bool _mutexOwned;

    internal static void ReleaseSingleInstanceMutex()
    {
        Mutex? mutex;
        bool owned;
        lock (MutexLock)
        {
            mutex = _singleInstanceMutex;
            owned = _mutexOwned;
            _singleInstanceMutex = null;
            _mutexOwned = false;
        }
        if (mutex is null)
            return;
        if (owned)
        {
            try { mutex.ReleaseMutex(); } catch { }
        }
        try { mutex.Dispose(); } catch { }
    }

    internal static void TryReacquireSingleInstanceMutex()
    {
        lock (MutexLock)
        {
            if (_singleInstanceMutex is not null)
                return;
        }
        Mutex? mutex = null;
        try
        {
            mutex = new Mutex(initiallyOwned: false, SingleInstanceMutexName, out _);
            bool owned;
            try
            {
                owned = mutex.WaitOne(0, exitContext: false);
            }
            catch (AbandonedMutexException)
            {
                owned = true;
            }
            if (!owned)
            {
                mutex.Dispose();
                return;
            }
            lock (MutexLock)
            {
                if (_singleInstanceMutex is null)
                {
                    _singleInstanceMutex = mutex;
                    _mutexOwned = true;
                    mutex = null;
                }
            }
            if (mutex is not null)
            {
                try { mutex.ReleaseMutex(); } catch { }
                try { mutex.Dispose(); } catch { }
            }
        }
        catch
        {
            try { mutex?.Dispose(); } catch { }
        }
    }

    private static void TryFocusExistingInstance()
    {
        try
        {
            nint hwnd = FindWindowW(null, "AliceHub");
            if (hwnd != 0)
            {
                if (IsIconic(hwnd))
                    ShowWindow(hwnd, SW_RESTORE);
                SetForegroundWindow(hwnd);
            }
        }
        catch
        {
        }
    }

    [STAThread]
    public static int Main(string[] args)
    {
        if (args.Any(a => a is "--version" or "-v" or "-version"))
        {
            AttachConsole(ATTACH_PARENT_PROCESS);
            string commit = AliceHubBuildInfo.GitCommit;
            string shortSha = commit.Length >= 7 ? commit[..7] : commit;
            Console.WriteLine($"AliceHub WinUI 3 ({shortSha})");
            return 0;
        }

        var mutex = new Mutex(initiallyOwned: false, SingleInstanceMutexName, out _);
        bool owned = false;
        try
        {
            owned = mutex.WaitOne(0, exitContext: false);
        }
        catch (AbandonedMutexException)
        {
            // Previous instance terminated unexpectedly; this instance now owns the mutex.
            owned = true;
        }

        if (!owned)
        {
            mutex.Dispose();
            TryFocusExistingInstance();
            return 0;
        }

        lock (MutexLock)
        {
            _singleInstanceMutex = mutex;
            _mutexOwned = true;
        }

        try
        {
            WinRT.ComWrappersSupport.InitializeComWrappers();
            Application.Start(p =>
            {
                var context = new DispatcherQueueSynchronizationContext(DispatcherQueue.GetForCurrentThread());
                SynchronizationContext.SetSynchronizationContext(context);
                new App();
            });
            return 0;
        }
        finally
        {
            ReleaseSingleInstanceMutex();
        }
    }
}
