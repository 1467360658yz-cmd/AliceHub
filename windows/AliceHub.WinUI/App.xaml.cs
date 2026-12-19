using AliceHub.Core;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Dispatching;

namespace AliceHub.WinUI;

public partial class App : Application
{
    internal static string Language => Strings.ResolveLanguage(Settings.Language);

    internal static string T(string zh, string en, string ja) => Strings.T(Language, zh, en, ja);
    private static readonly object RuntimeWindowsLock = new();
    private static readonly Dictionary<string, RuntimeControlWindow> RuntimeWindows = new(StringComparer.Ordinal);
    private readonly DispatcherQueue _dispatcher = DispatcherQueue.GetForCurrentThread();
    private static readonly HttpClient DownloadHttp = new();
    public static string DataRoot { get; private set; } = string.Empty;
    public static AppSettings Settings { get; private set; } = new();
    public static OnlineInstallQueue Downloads { get; private set; } = null!;
    internal static WebDavCoordinator WebDav { get; private set; } = null!;
    private static DeveloperConfig _devConfig = new();
    public static DeveloperConfig DevConfig
    {
        get => _devConfig;
        internal set
        {
            _devConfig = value;
            DevConfigChanged?.Invoke(null, EventArgs.Empty);
        }
    }
    public static event EventHandler? DevConfigChanged;
    public static DeveloperLogger Logger { get; private set; } = null!;
    public static MainWindow? MainAppWindow { get; private set; }
    private static App? _instance;
    private static bool _isLaunched;
    internal static SemaphoreSlim StorageOperations { get; } = new(1);
    public static UpdateCheckResult? LatestUpdateCheck { get; set; }

    public App()
    {
        _instance = this;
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
        bool sameRoot = OnboardingDialog.SameRoot(DataRoot, root);
        AppSettings settings = AppSettings.Load(root);
        OnlineInstallQueue downloads = sameRoot
            ? Downloads
            : new OnlineInstallQueue(
                root,
                DownloadHttp,
                settings.DownloadConcurrency,
                acquireMutationLock: (targetDir, manifest) =>
                {
                    string instanceId = GameInstanceIdentity.ComputeInstanceId(targetDir, root, GameLibrary.IsReparsePoint(targetDir));
                    return RunningGameTracker.Shared.AcquireMutationLock(instanceId, targetDir, null, "online-install");
                },
                stageOnlineIdentity: (stageDir, targetDir, manifest) =>
                    GameInstanceIdentity.WriteSourceMetadata(stageDir, new GameSourceMetadata(GameSourceKind.Online, manifest.Slug)));
        if (persistBootstrap)
            PortablePaths.SaveConfiguredDataRoot(OnboardingDialog.SameRoot(root, PortablePaths.GetDefaultPortableDataRoot()) ? null : root);
        if (sameRoot)
            downloads.SetConcurrency(settings.DownloadConcurrency);
        Settings = settings;
        DevConfig = DeveloperConfig.Load(root);
        Logger = new DeveloperLogger(root);
        if (_isLaunched)
            ApplyPalette();
        DataRoot = root;
        Downloads = downloads;
        WebDav?.Dispose();
        WebDav = new WebDavCoordinator(root);
        (Pages.SavesPage.EditorStore as IDisposable)?.Dispose();
        Pages.SavesPage.EditorStore = new OfflineSaveEditorStore(root, RunningGameTracker.Shared, () => Settings.DefaultEncoding);
        if (MainAppWindow is not null)
        {
            MainAppWindow.RebindDownloadQueue(downloads);
            MainAppWindow.ApplyOnlineFeaturesState();
            _ = WebDav.RetryPendingAsync();
        }
    }

    internal static void ApplyOnlineInstallState()
    {
        if (Settings.OnlineFeaturesEnabled)
            Downloads.Start();
        else
            foreach (OnlineInstallTask task in Downloads.Snapshot())
                Downloads.Pause(task.Id);
    }

    internal static void EnsureDownloadQueueIdle()
    {
        if (!Downloads.HasActiveWork)
            return;
        string lang = Strings.ResolveLanguage(Settings.Language);
        throw new InvalidOperationException(Strings.T(lang,
            "请先暂停正在下载的任务，或等待安装完成。",
            "Pause active downloads or wait for installation to finish first.",
            "進行中のダウンロードを一時停止するか、インストールの完了をお待ちください。"));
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
        _isLaunched = true;
        ApplyPalette();
        MainAppWindow = new MainWindow();
        MainAppWindow.ApplyTheme(Settings.Theme);
        MainAppWindow.Activate();
        MainAppWindow.ApplyOnlineFeaturesState();
        _ = WebDav.RetryPendingAsync();
        if (Settings.OnlineFeaturesEnabled && Settings.AutoCheckUpdates)
            _ = MainAppWindow.RunStartupUpdateCheckAsync();
    }

    internal static void ApplyPalette()
    {
        if (!_isLaunched || Current?.Resources?.ThemeDictionaries is not { } themes)
            return;

        Apply("Light", false);
        Apply("Default", true);

        void Apply(string key, bool dark)
        {
            if (!themes.TryGetValue(key, out object? rawDict) || rawDict is not ResourceDictionary dictionary)
                return;
            var colors = AppearancePalette.Resolve(Settings.Palette, Settings.CustomPaletteColor, dark);
            Set("HubBackgroundBrush", colors.Background);
            Set("HubSurfaceBrush", colors.Surface);
            Set("HubVariantBrush", colors.Variant);
            Set("HubPrimaryBrush", colors.Primary);
            Set("HubOnPrimaryBrush", colors.OnPrimary);
            Set("HubChipBrush", colors.Chip);
            Set("HubChipTextBrush", colors.ChipText);

            void Set(string resource, uint rgb)
            {
                if (dictionary.TryGetValue(resource, out object? rawBrush) && rawBrush is SolidColorBrush brush)
                    brush.Color = ColorHelper.FromArgb(255, (byte)(rgb >> 16), (byte)(rgb >> 8), (byte)rgb);
            }
        }
    }

    internal static void RefreshRuntimeControlLanguage(string lang)
    {
        RuntimeControlWindow[] snapshot;
        lock (RuntimeWindowsLock)
            snapshot = RuntimeWindows.Values.ToArray();
        foreach (var window in snapshot)
            window.RefreshLanguage(lang);
    }

    internal static void RefreshRuntimeControlUpscaler(string instanceId)
    {
        if (string.IsNullOrWhiteSpace(instanceId))
            return;
        RuntimeControlWindow[] snapshot;
        lock (RuntimeWindowsLock)
            snapshot = RuntimeWindows.Values.ToArray();
        foreach (var window in snapshot)
        {
            if (string.Equals(window.InstanceId, instanceId, StringComparison.OrdinalIgnoreCase))
                window.SyncUpscalerFromSettings();
        }
    }

    public static void OpenOrFocusRuntimeControls(RuntimeGameSession session)
    {
        if (!session.IsAlive)
            return;

        RuntimeControlWindow? existing;
        lock (RuntimeWindowsLock)
            RuntimeWindows.TryGetValue(session.LaunchId, out existing);
        if (existing is not null)
        {
            existing.Activate();
            return;
        }

        var win = new RuntimeControlWindow(session);
        win.ApplyTheme(Settings.Theme);
        win.Closed += (_, _) =>
        {
            lock (RuntimeWindowsLock)
                RuntimeWindows.Remove(session.LaunchId);
        };
        lock (RuntimeWindowsLock)
            RuntimeWindows[session.LaunchId] = win;
        win.Activate();
        win.StartPolling();
    }

    internal static void ShutdownServices()
    {
        RuntimeControlWindow[] snapshot;
        lock (RuntimeWindowsLock)
        {
            snapshot = RuntimeWindows.Values.ToArray();
            RuntimeWindows.Clear();
        }
        foreach (var win in snapshot)
        {
            try { win.Close(); } catch { }
        }
        App? app = Interlocked.Exchange(ref _instance, null);
        if (app is not null)
            RuntimeSessionManager.Shared.SessionEnded -= app.OnRuntimeSessionEnded;
        try { TranslationUi.ShutdownAll(); } catch { }
        try { WebDav?.Dispose(); } catch { }
        try { (Pages.SavesPage.EditorStore as IDisposable)?.Dispose(); } catch { }
        try { Program.ReleaseSingleInstanceMutex(); } catch { }
    }

    private void OnRuntimeSessionEnded(object? sender, RuntimeGameSession session)
    {
        _dispatcher.TryEnqueue(() =>
        {
            RuntimeControlWindow? win;
            lock (RuntimeWindowsLock)
            {
                if (!RuntimeWindows.TryGetValue(session.LaunchId, out win))
                    return;
                RuntimeWindows.Remove(session.LaunchId);
            }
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
