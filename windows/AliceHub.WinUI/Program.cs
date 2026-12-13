using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using System.Runtime.InteropServices;

namespace AliceHub.WinUI;

public static class Program
{
    [DllImport("kernel32.dll")]
    private static extern bool AttachConsole(int dwProcessId);

    private const int ATTACH_PARENT_PROCESS = -1;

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

        WinRT.ComWrappersSupport.InitializeComWrappers();
        Application.Start(_ =>
        {
            var context = new DispatcherQueueSynchronizationContext(DispatcherQueue.GetForCurrentThread());
            SynchronizationContext.SetSynchronizationContext(context);
            _ = new App();
        });
        return 0;
    }
}
