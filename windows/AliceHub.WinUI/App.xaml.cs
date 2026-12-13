using AliceHub.Core;
using Microsoft.UI.Xaml;

namespace AliceHub.WinUI;

public partial class App : Application
{
    public static string DataRoot { get; private set; } = string.Empty;
    public static AppSettings Settings { get; private set; } = new();
    public static OnlineInstallQueue Downloads { get; private set; } = null!;
    public static MainWindow? MainAppWindow { get; private set; }

    public App()
    {
        InitializeComponent();
        DataRoot = PortablePaths.ResolveDataRoot();
        Settings = AppSettings.Load(DataRoot);
        Downloads = new OnlineInstallQueue(DataRoot, new HttpClient(), Settings.DownloadConcurrency);
        UnhandledException += OnUnhandledException;
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        MainAppWindow = new MainWindow();
        MainAppWindow.ApplyTheme(Settings.Theme);
        MainAppWindow.Activate();
        Downloads.Start();
    }

    private void OnUnhandledException(object sender, Microsoft.UI.Xaml.UnhandledExceptionEventArgs e)
    {
        e.Handled = true;
        MainAppWindow?.ShowBanner(e.Exception.Message, isError: true);
    }
}
