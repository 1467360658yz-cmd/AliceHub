using AliceHub.Core;
using Microsoft.UI.Xaml;

namespace AliceHub.WinUI;

public partial class App : Application
{
    public static string DataRoot { get; private set; } = string.Empty;
    public static AppSettings Settings { get; private set; } = new();
    public static OnlineInstallQueue Downloads { get; private set; } = null!;
    internal static WebDavCoordinator WebDav { get; private set; } = null!;
    public static MainWindow? MainAppWindow { get; private set; }
    internal static SemaphoreSlim StorageOperations { get; } = new(1);
    public static UpdateCheckResult? LatestUpdateCheck { get; set; }

    public App()
    {
        InitializeComponent();
        UpdateDataRoot(PortablePaths.ResolveDataRoot(), persistBootstrap: false);
        UnhandledException += OnUnhandledException;
    }

    public static void UpdateDataRoot(string newDataRoot, bool persistBootstrap = true)
    {
        string root = Path.GetFullPath(newDataRoot);
        if (persistBootstrap)
            PortablePaths.SaveConfiguredDataRoot(root);
        Settings = AppSettings.Load(root);
        DataRoot = root;
        Downloads = new OnlineInstallQueue(root, new HttpClient(), Settings.DownloadConcurrency);
        WebDav?.Dispose();
        WebDav = new WebDavCoordinator(root);
        if (MainAppWindow is not null)
        {
            Downloads.Start();
            _ = WebDav.RetryPendingAsync();
        }
    }

    internal static bool TryBeginStorageOperation()
    {
        if (StorageOperations.Wait(0))
            return true;
        string lang = Strings.ResolveLanguage(Settings.Language);
        MainAppWindow?.ShowBanner(Strings.T(lang, "请等待当前存储操作完成。", "Wait for the current storage operation to finish.",
            "現在のストレージ操作が終わるまでお待ちください。"), isError: true);
        return false;
    }

    protected override void OnLaunched(LaunchActivatedEventArgs args)
    {
        MainAppWindow = new MainWindow();
        MainAppWindow.ApplyTheme(Settings.Theme);
        MainAppWindow.Activate();
        Downloads.Start();
        _ = WebDav.RetryPendingAsync();
        if (Settings.OnlineFeaturesEnabled && Settings.AutoCheckUpdates)
            _ = MainAppWindow.RunStartupUpdateCheckAsync();
    }

    private void OnUnhandledException(object sender, Microsoft.UI.Xaml.UnhandledExceptionEventArgs e)
    {
        e.Handled = true;
        MainAppWindow?.ShowBanner(e.Exception.Message, isError: true);
    }
}
