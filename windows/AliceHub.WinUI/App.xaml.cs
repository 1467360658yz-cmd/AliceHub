using AliceHub.Core;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;

namespace AliceHub.WinUI;

public partial class App : Application
{
    internal static string Language => Strings.ResolveLanguage(Settings.Language);

    internal static string T(string zh, string en, string ja) => Strings.T(Language, zh, en, ja);
    private static readonly Dictionary<string, RuntimeControlWindow> RuntimeWindows = new(StringComparer.Ordinal);
    public static string DataRoot { get; private set; } = string.Empty;
    public static AppSettings Settings { get; private set; } = new();
    public static OnlineInstallQueue Downloads { get; private set; } = null!;
    internal static WebDavCoordinator WebDav { get; private set; } = null!;
    public static DeveloperConfig DevConfig { get; internal set; } = new();
    public static DeveloperLogger Logger { get; private set; } = null!;
    public static MainWindow? MainAppWindow { get; private set; }
    internal static SemaphoreSlim StorageOperations { get; } = new(1);
    public static UpdateCheckResult? LatestUpdateCheck { get; set; }

    public App()
    {
        InitializeComponent();
        UpdateDataRoot(PortablePaths.ResolveDataRoot(), persistBootstrap: false);
        RuntimeSessionManager.CleanupStaleIpcDirectories(DataRoot);
        RuntimeSessionManager.Shared.SessionEnded += OnRuntimeSessionEnded;
        UnhandledException += OnUnhandledException;
        AppDomain.CurrentDomain.UnhandledException += (_, e) =>
            Logger.LogCrash("AppDomain", e.ExceptionObject as Exception ?? new Exception(e.ExceptionObject?.ToString()));
        TaskScheduler.UnobservedTaskException += (_, e) => Logger.LogCrash("TaskScheduler", e.Exception);
    }

    public static void UpdateDataRoot(string newDataRoot, bool persistBootstrap = true)
    {
        string root = Path.GetFullPath(newDataRoot);
        if (persistBootstrap)
            PortablePaths.SaveConfiguredDataRoot(root);
        Settings = AppSettings.Load(root);
        DevConfig = DeveloperConfig.Load(root);
        Logger = new DeveloperLogger(root);
        ApplyPalette();
        DataRoot = root;
        Downloads = new OnlineInstallQueue(
            root,
            new HttpClient(),
            Settings.DownloadConcurrency,
            acquireMutationLock: (targetDir, manifest) =>
            {
                string instanceId = GameInstanceIdentity.ComputeInstanceId(targetDir, root, GameLibrary.IsReparsePoint(targetDir));
                return RunningGameTracker.Shared.AcquireMutationLock(instanceId, targetDir, null, "online-install");
            },
            stageOnlineIdentity: (stageDir, targetDir, manifest) =>
                GameInstanceIdentity.WriteSourceMetadata(stageDir, new GameSourceMetadata(GameSourceKind.Online, manifest.Slug)));
        WebDav?.Dispose();
        WebDav = new WebDavCoordinator(root);
        (Pages.SavesPage.EditorStore as IDisposable)?.Dispose();
        Pages.SavesPage.EditorStore = new OfflineSaveEditorStore(root, RunningGameTracker.Shared, () => Settings.TextEncoding);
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

    internal static void ApplyPalette()
    {
        Apply("Light", false);
        Apply("Default", true);

        void Apply(string key, bool dark)
        {
            var dictionary = (ResourceDictionary)Current.Resources.ThemeDictionaries[key];
            var colors = AppearancePalette.Resolve(Settings.Palette, Settings.CustomPaletteColor, dark);
            Set("HubBackgroundBrush", colors.Background);
            Set("HubSurfaceBrush", colors.Surface);
            Set("HubVariantBrush", colors.Variant);
            Set("HubPrimaryBrush", colors.Primary);
            Set("HubOnPrimaryBrush", colors.OnPrimary);
            Set("HubChipBrush", colors.Chip);
            Set("HubChipTextBrush", colors.ChipText);

            void Set(string resource, uint rgb) => ((SolidColorBrush)dictionary[resource]).Color =
                ColorHelper.FromArgb(255, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb);
        }
    }

    public static void OpenOrFocusRuntimeControls(RuntimeGameSession session)
    {
        if (RuntimeWindows.TryGetValue(session.LaunchId, out var existing))
        {
            existing.Activate();
            return;
        }

        var win = new RuntimeControlWindow(session);
        win.ApplyTheme(Settings.Theme);
        win.Closed += (_, _) => RuntimeWindows.Remove(session.LaunchId);
        RuntimeWindows[session.LaunchId] = win;
        win.Activate();
    }

    private static void OnRuntimeSessionEnded(object? sender, RuntimeGameSession session)
    {
        if (!RuntimeWindows.TryGetValue(session.LaunchId, out var win))
            return;

        win.DispatcherQueue.TryEnqueue(() =>
        {
            RuntimeWindows.Remove(session.LaunchId);
            try { win.Close(); } catch { }
        });
    }

    private void OnUnhandledException(object sender, Microsoft.UI.Xaml.UnhandledExceptionEventArgs e)
    {
        Logger.LogCrash("WinUI", e.Exception);
        e.Handled = true;
        System.Diagnostics.Trace.TraceError(e.Exception.ToString());
        MainAppWindow?.ShowBanner(T("操作未能完成。", "The operation could not be completed.", "操作を完了できませんでした。"), isError: true);
    }
}
