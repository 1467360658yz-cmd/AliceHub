using System.Runtime.InteropServices;
using AliceHub.Core;
using AliceHub.WinUI.Pages;
using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace AliceHub.WinUI;

public sealed partial class MainWindow : Window
{
    private const int DwmBorderColor = 34;
    private const uint DwmColorNone = 0xFFFFFFFE;
    private const double DefaultCaptionWidth = 138;
    private const double FullNavigationWidth = 622;
    private const double CompactNavigationWidth = 280;

    [DllImport("dwmapi.dll", ExactSpelling = true)]
    private static extern int DwmSetWindowAttribute(nint hwnd, int attribute, in uint value, int size);

    private static readonly HttpClient UpdateHttp = new() { Timeout = TimeSpan.FromSeconds(15) };
    private CancellationTokenSource _onlineRequests = new();
    private Task<UpdateCheckResult>? _updateCheck;
    private UpdateReleaseInfo? _notifiedRelease;
    private bool _showingUpdateDialog;
    private string _activeTab = "library";
    private bool _separateNavigationRow;
    private readonly DispatcherQueueTimer _perfHudTimer;
    private PerfHudWindow? _perfHud;
    private bool _perfHudSampling;
    private int _perfHudGeneration;
    private bool _windowClosed;
    private OnlineInstallQueue? _subscribedDownloads;
    private string? _cachedTelemetryPath;
    private long _cachedTelemetryWriteTicks;
    private long _cachedTelemetryLength;
    private LiveEngineTelemetry? _cachedTelemetry;

    public MainWindow()
    {
        InitializeComponent();
        string iconPath = Path.Combine(AppContext.BaseDirectory, "Assets", "AliceHub.ico");
        if (File.Exists(iconPath))
            AppWindow.SetIcon(iconPath);
        string pngIconPath = Path.Combine(AppContext.BaseDirectory, "Assets", "AliceHub.png");
        if (File.Exists(pngIconPath))
            TitleBarAppIcon.Source = new BitmapImage(new Uri(pngIconPath));
        ConfigureBorderlessTitleBar();
        HideWindowOutline();
        ApplyLocalization();
        RootGrid.Loaded += RootGrid_Loaded;
        RootGrid.ActualThemeChanged += (_, _) => UpdateTitleBarChrome();
        RootGrid.SizeChanged += (_, e) => UpdateNavigationLayout(e.NewSize.Width);
        _perfHudTimer = DispatcherQueue.CreateTimer();
        _perfHudTimer.Interval = TimeSpan.FromMilliseconds(500);
        _perfHudTimer.Tick += (_, _) => _ = RefreshPerfHudAsync();
        RuntimeSessionManager.Shared.SessionStarted += OnRuntimeSessionChanged;
        RuntimeSessionManager.Shared.SessionEnded += OnRuntimeSessionChanged;
        RunningGameTracker.Shared.StateChanged += OnRunningGameStateChanged;
        App.DevConfigChanged += OnDevConfigChanged;
        SyncPerfHudMonitoring();
        RebindDownloadQueue(App.Downloads);
        Closed += (_, _) =>
        {
            _windowClosed = true;
            RebindDownloadQueue(null);
            RuntimeSessionManager.Shared.SessionStarted -= OnRuntimeSessionChanged;
            RuntimeSessionManager.Shared.SessionEnded -= OnRuntimeSessionChanged;
            RunningGameTracker.Shared.StateChanged -= OnRunningGameStateChanged;
            App.DevConfigChanged -= OnDevConfigChanged;
            _onlineRequests.Cancel();
            _perfHudGeneration++;
            _perfHudTimer.Stop();
            _perfHud?.Close();
            _perfHud = null;
            App.ShutdownServices();
        };
        NavigateTo("library");
    }

    public nint WindowHandle => WinRT.Interop.WindowNative.GetWindowHandle(this);

    private sealed record PerfHudSample(
        int ProcessCount,
        (nint Window, ProcessPerfSnapshot Process)? ForegroundGame,
        LiveEngineTelemetry? Telemetry,
        string? TelemetryPath,
        long TelemetryWriteTicks,
        long TelemetryLength,
        LiveEngineTelemetry? RawCachedTelemetry);

    private void OnRuntimeSessionChanged(object? sender, RuntimeGameSession session) =>
        DispatcherQueue.TryEnqueue(SyncPerfHudMonitoring);

    private void OnRunningGameStateChanged(object? sender, RunningGameState state) =>
        DispatcherQueue.TryEnqueue(SyncPerfHudMonitoring);

    private void OnDevConfigChanged(object? sender, EventArgs e) =>
        DispatcherQueue.TryEnqueue(SyncPerfHudMonitoring);

    private static bool HasActiveGameSession() =>
        RuntimeSessionManager.Shared.GetActiveSessions().Count > 0 ||
        RunningGameTracker.Shared.GetState().IsRunning;

    internal void SyncPerfHudMonitoring()
    {
        if (_windowClosed)
            return;

        if (!App.DevConfig.ShowPerfHud || !HasActiveGameSession())
        {
            _perfHudGeneration++;
            _perfHudTimer.Stop();
            _perfHud?.Close();
            _perfHud = null;
            _cachedTelemetryPath = null;
            _cachedTelemetryWriteTicks = 0;
            _cachedTelemetryLength = 0;
            _cachedTelemetry = null;
            return;
        }

        if (!_perfHudTimer.IsRunning)
        {
            _perfHudTimer.Start();
            _ = RefreshPerfHudAsync();
        }
    }

    private async Task RefreshPerfHudAsync()
    {
        if (_windowClosed || _perfHudSampling)
            return;

        if (!App.DevConfig.ShowPerfHud || !HasActiveGameSession())
        {
            SyncPerfHudMonitoring();
            return;
        }

        _perfHudSampling = true;
        int generation = _perfHudGeneration;
        string dataRoot = App.DataRoot;
        string? prevTelemetryPath = _cachedTelemetryPath;
        long prevWriteTicks = _cachedTelemetryWriteTicks;
        long prevLength = _cachedTelemetryLength;
        LiveEngineTelemetry? prevTelemetry = _cachedTelemetry;

        try
        {
            PerfHudSample sample = await Task.Run(() =>
                SamplePerfHud(dataRoot, prevTelemetryPath, prevWriteTicks, prevLength, prevTelemetry));

            if (_windowClosed || generation != _perfHudGeneration || !App.DevConfig.ShowPerfHud)
                return;

            _cachedTelemetryPath = sample.TelemetryPath;
            _cachedTelemetryWriteTicks = sample.TelemetryWriteTicks;
            _cachedTelemetryLength = sample.TelemetryLength;
            _cachedTelemetry = sample.RawCachedTelemetry;

            if (sample.ProcessCount == 0)
            {
                _perfHud?.Close();
                _perfHud = null;
                if (!HasActiveGameSession())
                    SyncPerfHudMonitoring();
                return;
            }

            if (sample.ForegroundGame is not { } game)
            {
                _perfHud?.Hide();
                return;
            }

            _perfHud ??= new PerfHudWindow();
            _perfHud.Update(game.Window, game.Process, sample.Telemetry);
        }
        catch (Exception ex)
        {
            App.Logger.Log("WARN", "PerfHud", "Failed to sample performance HUD.", ex);
        }
        finally
        {
            _perfHudSampling = false;
        }
    }

    private static PerfHudSample SamplePerfHud(
        string dataRoot,
        string? prevTelemetryPath,
        long prevWriteTicks,
        long prevLength,
        LiveEngineTelemetry? prevTelemetry)
    {
        var processes = PerformanceBenchmark.SampleEngineProcesses();
        if (processes.Count == 0)
            return new PerfHudSample(0, null, null, null, 0, 0, null);

        var foreground = PerfHudWindow.FindForegroundGame(processes);
        if (foreground is not { } game)
            return new PerfHudSample(processes.Count, null, null, prevTelemetryPath, prevWriteTicks, prevLength, prevTelemetry);

        string telemetryPath = Path.Combine(dataRoot, "logs", PerformanceBenchmark.TelemetryFileName);
        long writeTicks = 0;
        long length = 0;
        bool exists = false;
        try
        {
            var info = new FileInfo(telemetryPath);
            if (info.Exists)
            {
                exists = true;
                writeTicks = info.LastWriteTimeUtc.Ticks;
                length = info.Length;
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
        }

        if (!exists)
            return new PerfHudSample(processes.Count, game, null, telemetryPath, 0, 0, null);

        LiveEngineTelemetry? rawCached;
        if (string.Equals(telemetryPath, prevTelemetryPath, StringComparison.OrdinalIgnoreCase) &&
            writeTicks == prevWriteTicks &&
            length == prevLength)
        {
            rawCached = prevTelemetry;
        }
        else
        {
            rawCached = PerformanceBenchmark.ReadLiveTelemetry(dataRoot, activeProcesses: [game.Process]);
        }

        LiveEngineTelemetry? effective = rawCached;
        if (effective is not null)
        {
            TimeSpan age = DateTimeOffset.UtcNow - effective.UpdatedAtUtc;
            if (age < TimeSpan.Zero || age > TimeSpan.FromSeconds(3) ||
                effective.Pid != game.Process.Pid || game.Process.Uptime < age ||
                !string.Equals(effective.Engine, game.Process.Name, StringComparison.OrdinalIgnoreCase))
            {
                effective = null;
            }
        }

        return new PerfHudSample(processes.Count, game, effective, telemetryPath, writeTicks, length, rawCached);
    }

    private void HideWindowOutline()
    {
        if (!OperatingSystem.IsWindowsVersionAtLeast(10, 0, 22000))
            return;

        _ = DwmSetWindowAttribute(WindowHandle, DwmBorderColor, DwmColorNone, sizeof(uint));
    }

    private async void RootGrid_Loaded(object sender, RoutedEventArgs e)
    {
        UpdateTitleBarChrome();
        RootGrid.Loaded -= RootGrid_Loaded;
        if (App.Settings.OnboardingCompleted)
            return;

        if (await new OnboardingDialog(this, RootGrid.XamlRoot).ShowAsync())
        {
            ApplyTheme(App.Settings.Theme);
            ApplyLocalization();
            ContentFrame.Navigate(typeof(LibraryPage));
        }
    }

    private void ConfigureBorderlessTitleBar()
    {
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(AppTitleBar);
        if (AppWindowTitleBar.IsCustomizationSupported())
        {
            AppWindowTitleBar titleBar = AppWindow.TitleBar;
            titleBar.ExtendsContentIntoTitleBar = true;
            titleBar.PreferredHeightOption = TitleBarHeightOption.Tall;
            titleBar.ButtonBackgroundColor = Colors.Transparent;
            titleBar.ButtonInactiveBackgroundColor = Colors.Transparent;
        }
    }

    private void UpdateNavigationLayout(double widthDip)
    {
        double scale = RootGrid.XamlRoot?.RasterizationScale ?? 1.0;
        if (scale <= 0)
            scale = 1.0;
        double captionWidth = AppWindowTitleBar.IsCustomizationSupported()
            ? Math.Max(DefaultCaptionWidth, Math.Ceiling(AppWindow.TitleBar.RightInset / scale))
            : DefaultCaptionWidth;
        RightCaptionInsetColumn.Width = new GridLength(captionWidth);

        double navigationWidth = widthDip - captionWidth;
        bool compact = navigationWidth < FullNavigationWidth;
        bool separateRow = navigationWidth < CompactNavigationWidth;
        bool showIcon = !separateRow || widthDip >= CompactNavigationWidth;
        Visibility labelVis = compact ? Visibility.Collapsed : Visibility.Visible;
        NavLibraryLabel.Visibility = labelVis;
        NavStoreLabel.Visibility = labelVis;
        NavDownloadsLabel.Visibility = labelVis;
        NavSavesLabel.Visibility = labelVis;
        NavSettingsLabel.Visibility = labelVis;
        TitleBarIconContainer.Visibility = showIcon ? Visibility.Visible : Visibility.Collapsed;
        Thickness padding = new(compact ? 6 : 12, 6, compact ? 6 : 12, 6);
        NavLibraryButton.Padding = NavStoreButton.Padding = NavDownloadsButton.Padding =
            NavSavesButton.Padding = NavSettingsButton.Padding = padding;
        if (_separateNavigationRow != separateRow)
        {
            _separateNavigationRow = separateRow;
            Grid.SetRow(NavigationBar, separateRow ? 1 : 0);
            Grid.SetColumnSpan(NavigationBar, separateRow ? 2 : 1);
            SetTitleBar(separateRow ? NarrowTitleBar : AppTitleBar);
        }
    }

    private void UpdateTitleBarChrome()
    {
        UpdateNavigationLayout(RootGrid.ActualWidth > 0 ? RootGrid.ActualWidth : Bounds.Width);
        if (!AppWindowTitleBar.IsCustomizationSupported())
            return;
        bool isDark = RootGrid.ActualTheme == ElementTheme.Dark;
        AppWindowTitleBar titleBar = AppWindow.TitleBar;
        titleBar.ButtonBackgroundColor = Colors.Transparent;
        titleBar.ButtonInactiveBackgroundColor = Colors.Transparent;
        titleBar.ButtonForegroundColor = isDark ? Colors.White : ColorHelper.FromArgb(255, 28, 30, 38);
        titleBar.ButtonInactiveForegroundColor = isDark
            ? ColorHelper.FromArgb(160, 255, 255, 255)
            : ColorHelper.FromArgb(140, 28, 30, 38);
        titleBar.ButtonHoverForegroundColor = isDark ? Colors.White : Colors.Black;
        titleBar.ButtonHoverBackgroundColor = isDark
            ? ColorHelper.FromArgb(24, 255, 255, 255)
            : ColorHelper.FromArgb(16, 0, 0, 0);
        titleBar.ButtonPressedForegroundColor = titleBar.ButtonHoverForegroundColor;
        titleBar.ButtonPressedBackgroundColor = isDark
            ? ColorHelper.FromArgb(40, 255, 255, 255)
            : ColorHelper.FromArgb(28, 0, 0, 0);
        UpdateActiveTabStyles();
    }

    public void ApplyTheme(string theme)
    {
        RootGrid.RequestedTheme = theme switch
        {
            "light" => ElementTheme.Light,
            "dark" => ElementTheme.Dark,
            _ => ElementTheme.Default,
        };
        UpdateTitleBarChrome();
    }

    public void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        Title = "AliceHub";
        NavLibraryLabel.Text = Strings.T(lang, "游戏库", "Library", "ライブラリ");
        NavStoreLabel.Text = Strings.T(lang, "在线商店", "Store", "ストア");
        NavDownloadsLabel.Text = Strings.T(lang, "下载任务", "Downloads", "ダウンロード");
        NavSavesLabel.Text = Strings.T(lang, "存档管理", "Saves", "セーブ管理");
        NavSettingsLabel.Text = Strings.T(lang, "设置与更新", "Settings", "設定");
        UpdateBanner.Title = Strings.T(lang, "发现新版本", "Update available", "新しいバージョンがあります");
        ViewUpdateButton.Content = Strings.T(lang, "查看更新", "View Update", "更新を表示");
        SetNavigationName(NavLibraryButton, NavLibraryLabel.Text);
        SetNavigationName(NavStoreButton, NavStoreLabel.Text);
        SetNavigationName(NavDownloadsButton, NavDownloadsLabel.Text);
        SetNavigationName(NavSavesButton, NavSavesLabel.Text);
        SetNavigationName(NavSettingsButton, NavSettingsLabel.Text);
        ImportShortcutLabel.Text = Strings.T(lang, "导入游戏", "Import Game", "ゲームのインポート");
        StatusBanner.IsOpen = false;
        App.RefreshRuntimeControlLanguage(lang);
    }

    private static void SetNavigationName(Button button, string name)
    {
        ToolTipService.SetToolTip(button, name);
        AutomationProperties.SetName(button, name);
    }

    private void UpdateActiveTabStyles()
    {
        string theme = new global::Windows.UI.ViewManagement.AccessibilitySettings().HighContrast ? "HighContrast"
            : RootGrid.ActualTheme == ElementTheme.Dark ? "Default" : "Light";
        var palette = (ResourceDictionary)Application.Current.Resources.ThemeDictionaries[theme];

        (Button Button, string Tag)[] tabs =
        [
            (NavLibraryButton, "library"),
            (NavStoreButton, "store"),
            (NavDownloadsButton, "downloads"),
            (NavSavesButton, "saves"),
            (NavSettingsButton, "settings"),
        ];

        foreach ((Button btn, string tag) in tabs)
        {
            bool active = string.Equals(_activeTab, tag, StringComparison.OrdinalIgnoreCase);
            btn.Background = active ? (Brush)palette["HubChipBrush"] : new SolidColorBrush(Colors.Transparent);
            if (active)
                btn.Foreground = (Brush)palette["HubChipTextBrush"];
            else
                btn.ClearValue(Control.ForegroundProperty);
        }
    }

    public void NavigateTo(string tag)
    {
        _activeTab = tag is "developer" or "savesync" ? "settings" : tag;
        UpdateActiveTabStyles();

        Type pageType = tag switch
        {
            "library" => typeof(LibraryPage),
            "import" => typeof(ImportPage),
            "store" => typeof(StorePage),
            "downloads" => typeof(DownloadsPage),
            "saves" => typeof(SavesPage),
            "settings" => typeof(SettingsPage),
            "savesync" => typeof(SaveSyncPage),
            "help" => typeof(HelpPage),
            "developer" => typeof(DeveloperPage),
            _ => typeof(LibraryPage),
        };

        if (ContentFrame.CurrentSourcePageType != pageType)
            ContentFrame.Navigate(pageType);
    }

    public void OpenGameHub(string titleKey)
    {
        _activeTab = "library";
        UpdateActiveTabStyles();
        ContentFrame.Navigate(typeof(GameHubPage), titleKey);
    }

    public void NavigateToLibrary() => NavigateTo("library");

    public void NavigateToStore() => NavigateTo("store");

    public void NavigateToImport() => NavigateTo("import");

    private void NavTabButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string tag })
            NavigateTo(tag);
    }

    private void ImportShortcut_Click(object sender, RoutedEventArgs e) => NavigateTo("import");

    internal void OpenDownloads() => NavigateTo("downloads");

    internal void OpenHelp() => NavigateTo("help");

    internal void RebindDownloadQueue(OnlineInstallQueue? downloads)
    {
        if (ReferenceEquals(_subscribedDownloads, downloads))
            return;
        if (_subscribedDownloads is not null)
            _subscribedDownloads.Installed -= OnlineGameInstalled;
        _subscribedDownloads = null;
        if (!_windowClosed && downloads is not null)
        {
            downloads.Installed += OnlineGameInstalled;
            _subscribedDownloads = downloads;
        }
    }

    private void OnlineGameInstalled(GameEntry game) => DispatcherQueue.TryEnqueue(() =>
    {
        if (_windowClosed)
            return;
        if (ContentFrame.Content is LibraryPage library)
            library.LoadGames();
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string displayTitle = game.GetDisplayTitle(lang);
        ShowBanner(Strings.T(lang, $"已安装 {displayTitle}", $"Installed {displayTitle}", $"{displayTitle} をインストールしました"));
    });

    public void NavigateToSettings() => NavigateTo("settings");

    internal CancellationToken OnlineRequestsToken => _onlineRequests.Token;

    public void ApplyOnlineFeaturesState()
    {
        App.ApplyOnlineInstallState();
        if (!App.Settings.OnlineFeaturesEnabled)
        {
            _onlineRequests.Cancel();
            _updateCheck = null;
            UpdateBanner.IsOpen = false;
            AllCgSaveCatalog.ClearCache();
        }
        else if (_onlineRequests.IsCancellationRequested)
        {
            _onlineRequests.Dispose();
            _onlineRequests = new CancellationTokenSource();
        }

        if (ContentFrame.Content is StorePage store)
            store.ApplyOnlineFeaturesState();
        if (ContentFrame.Content is SettingsPage settings)
            settings.ApplyOnlineFeaturesState();
        if (ContentFrame.Content is SavesPage saves)
            saves.ApplyOnlineFeaturesState();
    }

    internal async Task<UpdateCheckResult?> CheckForUpdatesAsync()
    {
        if (!App.Settings.OnlineFeaturesEnabled)
            return null;

        CancellationToken ct = OnlineRequestsToken;
        Task<UpdateCheckResult> check = _updateCheck ??=
            UpdateChecker.CheckForUpdatesAsync(UpdateHttp, AliceHubBuildInfo.GitCommit, ct);
        try
        {
            UpdateCheckResult result = await check;
            if (ct.IsCancellationRequested)
                return null;
            App.LatestUpdateCheck = result;
            if (ContentFrame.Content is SettingsPage settings)
                settings.ApplyOnlineFeaturesState();
            return result;
        }
        catch (OperationCanceledException) when (ct.IsCancellationRequested)
        {
            return null;
        }
        finally
        {
            if (_updateCheck == check)
                _updateCheck = null;
        }
    }

    public async Task RunStartupUpdateCheckAsync()
    {
        if (!App.Settings.OnlineFeaturesEnabled || !App.Settings.AutoCheckUpdates)
            return;

        try
        {
            UpdateCheckResult? result = await CheckForUpdatesAsync();
            if (App.Settings.OnlineFeaturesEnabled && App.Settings.AutoCheckUpdates && result is not null
                && UpdateChecker.ShouldNotifyUpdate(result, App.Settings.IgnoredUpdateTag))
            {
                _notifiedRelease = result.LatestRelease;
                UpdateBanner.Message = _notifiedRelease?.Title;
                UpdateBanner.IsOpen = true;
            }
        }
        catch (HttpRequestException) { }
        catch (OperationCanceledException) { }
        catch (System.Text.Json.JsonException) { }
    }

    private async void ViewUpdateButton_Click(object sender, RoutedEventArgs e)
    {
        if (_notifiedRelease is { } release)
            await ShowUpdateDialogAsync(release);
    }

    public async Task ShowUpdateDialogAsync(UpdateReleaseInfo release)
    {
        if (_showingUpdateDialog || !App.Settings.OnlineFeaturesEnabled || RootGrid.XamlRoot is not { } xamlRoot)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        string notes = UpdateChecker.FormatReleaseNotes(release.Notes);
        string size = release.SizeBytes > 0 ? $"{release.SizeBytes / 1048576.0:N1} MiB" : T("未知大小", "Size unknown", "サイズ不明");
        var skip = new CheckBox { Content = T("忽略此版本", "Skip this version", "このバージョンをスキップ") };
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var progressBar = new ProgressBar { Visibility = Visibility.Collapsed };
        string later = T("稍后", "Later", "後で");
        var dialog = new ContentDialog
        {
            XamlRoot = xamlRoot,
            RequestedTheme = RootGrid.RequestedTheme,
            Title = string.IsNullOrWhiteSpace(release.Title) ? $"AliceHub {release.TagName}" : release.Title,
            PrimaryButtonText = T("下载并安装", "Download & Install", "ダウンロードしてインストール"),
            SecondaryButtonText = T("打开发布页", "Open Release Page", "リリースページを開く"),
            CloseButtonText = later,
            Content = new StackPanel
            {
                Spacing = 8,
                Children =
                {
                    new TextBlock { Text = $"{release.TagName} · {size}", TextWrapping = TextWrapping.Wrap },
                    new ScrollViewer
                    {
                        MaxHeight = 240,
                        Content = new TextBlock
                        {
                            Text = notes.Length == 0 ? T("暂无发行说明。", "No release notes.", "リリースノートはありません。") : notes,
                            TextWrapping = TextWrapping.Wrap,
                            IsTextSelectionEnabled = true,
                        },
                    },
                    progressBar, status, skip,
                },
            },
        };
        CancellationTokenSource? download = null;
        bool warnRunningGame = false;
        dialog.CloseButtonClick += (_, args) =>
        {
            if (download is not null)
            {
                args.Cancel = true;
                download.Cancel();
            }
        };
        dialog.SecondaryButtonClick += (_, args) =>
        {
            args.Cancel = true;
            if (App.Settings.OnlineFeaturesEnabled)
                EngineLauncher.OpenUrl(release.HtmlUrl);
        };
        dialog.PrimaryButtonClick += async (_, args) =>
        {
            if (!App.Settings.OnlineFeaturesEnabled)
            {
                args.Cancel = true;
                return;
            }
            if (RunningGameTracker.Shared.GetState().IsRunning || HasActiveGameSession())
            {
                warnRunningGame = true;
                return;
            }

            args.Cancel = true;
            var deferral = args.GetDeferral();
            using var cancellation = CancellationTokenSource.CreateLinkedTokenSource(OnlineRequestsToken);
            download = cancellation;
            dialog.IsPrimaryButtonEnabled = false;
            dialog.IsSecondaryButtonEnabled = false;
            dialog.CloseButtonText = T("取消下载", "Cancel Download", "ダウンロードをキャンセル");
            skip.IsEnabled = false;
            progressBar.Visibility = Visibility.Visible;
            progressBar.IsIndeterminate = true;
            status.Text = T("正在下载…", "Downloading…", "ダウンロード中…");
            try
            {
                var progress = new Progress<AppUpdateProgress>(p =>
                {
                    if (download != cancellation || cancellation.IsCancellationRequested)
                        return;
                    progressBar.IsIndeterminate = p.Percent is null;
                    progressBar.Value = p.Percent ?? 0;
                    if (p.Stage == "extract")
                        status.Text = T("正在解压更新…", "Extracting update…", "更新を展開中…");
                });
                if (release.AssetName.EndsWith(UpdateChecker.InstallerSuffix, StringComparison.OrdinalIgnoreCase))
                {
                    string installer = await AppUpdater.DownloadInstallerAsync(UpdateHttp, release, progress, cancellation.Token);
                    cancellation.Token.ThrowIfCancellationRequested();
                    if (RunningGameTracker.Shared.GetState().IsRunning || HasActiveGameSession())
                    {
                        TryDeleteUpdateTempDir(System.IO.Path.GetDirectoryName(installer));
                        warnRunningGame = true;
                        return;
                    }
                    Program.ReleaseSingleInstanceMutex();
                    try
                    {
                        using var setup = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
                        {
                            FileName = installer,
                            WorkingDirectory = System.IO.Path.GetDirectoryName(installer)!,
                            UseShellExecute = false,
                        }) ?? throw new InvalidOperationException("Could not launch Setup.");
                    }
                    catch
                    {
                        Program.TryReacquireSingleInstanceMutex();
                        throw;
                    }
                    Application.Current.Exit();
                    return;
                }
                StagedAppUpdate staged = await AppUpdater.DownloadAndStageUpdateAsync(UpdateHttp, release, App.DataRoot, progress, cancellation.Token);
                if (RunningGameTracker.Shared.GetState().IsRunning || HasActiveGameSession())
                {
                    TryDeleteUpdateTempDir(staged.StagingRoot);
                    warnRunningGame = true;
                    return;
                }
                string script = AppUpdater.CreateWindowsUpdateScript(staged, PortablePaths.GetExecutableDirectory(), App.DataRoot, Environment.ProcessId);
                AppUpdater.LaunchWindowsUpdateScript(script);
                Application.Current.Exit();
            }
            catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
            {
                status.Text = T("下载已取消。", "Download canceled.", "ダウンロードをキャンセルしました。");
            }
            catch (Exception ex)
            {
                status.Text = T($"无法准备安装：{ex.Message}", $"Could not prepare the update: {ex.Message}", $"更新を準備できませんでした: {ex.Message}");
            }
            finally
            {
                download = null;
                dialog.IsPrimaryButtonEnabled = true;
                dialog.IsSecondaryButtonEnabled = true;
                dialog.CloseButtonText = later;
                skip.IsEnabled = true;
                progressBar.Visibility = Visibility.Collapsed;
                deferral.Complete();
                if (warnRunningGame)
                    dialog.Hide();
            }
        };

        _showingUpdateDialog = true;
        try
        {
            await dialog.ShowAsync();
            if (warnRunningGame)
            {
                await ShowRunningGameBlocksUpdateDialogAsync(xamlRoot);
                return;
            }
            if (skip.IsChecked == true)
            {
                App.Settings.IgnoredUpdateTag = release.TagName;
                App.Settings.Save(App.DataRoot);
                if (string.Equals(_notifiedRelease?.TagName, release.TagName, StringComparison.OrdinalIgnoreCase))
                    UpdateBanner.IsOpen = false;
            }
        }
        finally
        {
            _showingUpdateDialog = false;
        }
    }

    private static void TryDeleteUpdateTempDir(string? path)
    {
        if (string.IsNullOrWhiteSpace(path))
            return;
        try
        {
            if (Directory.Exists(path))
                Directory.Delete(path, recursive: true);
        }
        catch { }
    }

    private async Task ShowRunningGameBlocksUpdateDialogAsync(XamlRoot xamlRoot)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        var warning = new ContentDialog
        {
            XamlRoot = xamlRoot,
            RequestedTheme = RootGrid.RequestedTheme,
            Title = T("请先关闭正在运行的游戏", "Close running games first", "実行中のゲームを先に終了してください"),
            Content = new TextBlock
            {
                Text = T(
                    "检测到仍有游戏正在运行。安装更新需要关闭 AliceHub 并替换引擎文件，请先在游戏内保存进度并关闭游戏后再尝试更新。",
                    "A game is currently running. Installing an update requires closing AliceHub and replacing engine files. Please save your progress and close all running games before updating.",
                    "ゲームが実行中です。更新の適用には AliceHub を終了してエンジンファイルを置き換える必要があります。ゲーム内でセーブしてから終了し、再度お試しください。"),
                TextWrapping = TextWrapping.Wrap,
            },
            CloseButtonText = T("知道了", "OK", "OK"),
        };
        await warning.ShowAsync();
    }

    public void ShowBanner(string message, bool isError = false) =>
        ShowBanner(message, isError ? InfoBarSeverity.Error : InfoBarSeverity.Success);

    public void ShowBanner(string message, InfoBarSeverity severity)
    {
        void Apply()
        {
            StatusBanner.Severity = severity;
            StatusBanner.Title = severity == InfoBarSeverity.Error ? App.T("错误", "Error", "エラー") : "AliceHub";
            StatusBanner.Message = message;
            StatusBanner.IsOpen = true;
        }

        if (DispatcherQueue.HasThreadAccess)
            Apply();
        else
            DispatcherQueue.TryEnqueue(Apply);
    }
}
