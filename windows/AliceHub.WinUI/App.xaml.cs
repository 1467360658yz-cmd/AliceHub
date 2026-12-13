using AliceHub.Core;
using Microsoft.UI.Xaml;

namespace AliceHub.WinUI;

public partial class App : Application
{
    public static string DataRoot { get; private set; } = string.Empty;
    public static AppSettings Settings { get; private set; } = new();
    public static MainWindow? MainAppWindow { get; private set; }

    public App()
    {
        InitializeComponent();
        DataRoot = PortablePaths.ResolveDataRoot();
        Settings = AppSettings.Load(DataRoot);
        UnhandledException += OnUnhandledException;
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        MainAppWindow = new MainWindow();
        MainAppWindow.ApplyTheme(Settings.Theme);
        MainAppWindow.Activate();
    }

    private void OnUnhandledException(object sender, Microsoft.UI.Xaml.UnhandledExceptionEventArgs e)
    {
        e.Handled = true;
        MainAppWindow?.ShowBanner(e.Exception.Message, isError: true);
    }
}
