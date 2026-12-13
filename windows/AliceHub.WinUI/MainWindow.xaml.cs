using System.Runtime.InteropServices;
using AliceHub.Core;
using AliceHub.WinUI.Pages;
using Microsoft.UI;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;

namespace AliceHub.WinUI;

public sealed partial class MainWindow : Window
{
    private const int DwmBorderColor = 34;
    private const uint DwmColorNone = 0xFFFFFFFE;

    [DllImport("dwmapi.dll", ExactSpelling = true)]
    private static extern int DwmSetWindowAttribute(nint hwnd, int attribute, in uint value, int size);

    private string _activeTab = "library";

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
        SizeChanged += (_, _) => UpdateCaptionInset();
        App.Downloads.Installed += OnlineGameInstalled;
        Closed += (_, _) => App.Downloads.Installed -= OnlineGameInstalled;
        NavigateTo("library");
    }

    public nint WindowHandle => WinRT.Interop.WindowNative.GetWindowHandle(this);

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

    private void UpdateCaptionInset()
    {
        double widthDip = RootGrid.ActualWidth > 0 ? RootGrid.ActualWidth : Bounds.Width;
        bool compact = widthDip > 0 && widthDip < 760;
        Visibility labelVis = compact ? Visibility.Collapsed : Visibility.Visible;
        NavLibraryLabel.Visibility = labelVis;
        NavStoreLabel.Visibility = labelVis;
        NavDownloadsLabel.Visibility = labelVis;
        NavSavesLabel.Visibility = labelVis;
        NavSettingsLabel.Visibility = labelVis;

        if (!AppWindowTitleBar.IsCustomizationSupported())
            return;
        double scale = RootGrid.XamlRoot?.RasterizationScale ?? 1.0;
        if (scale <= 0)
            scale = 1.0;
        double rightDip = AppWindow.TitleBar.RightInset / scale;
        RightCaptionInsetColumn.Width = new GridLength(Math.Max(138, rightDip));
    }

    private void UpdateTitleBarChrome()
    {
        UpdateCaptionInset();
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
        ToolTipService.SetToolTip(NavLibraryButton, NavLibraryLabel.Text);
        ToolTipService.SetToolTip(NavStoreButton, NavStoreLabel.Text);
        ToolTipService.SetToolTip(NavDownloadsButton, NavDownloadsLabel.Text);
        ToolTipService.SetToolTip(NavSavesButton, NavSavesLabel.Text);
        ToolTipService.SetToolTip(NavSettingsButton, NavSettingsLabel.Text);
        ImportShortcutLabel.Text = Strings.T(lang, "导入游戏", "Import Game", "ゲームのインポート");
    }

    private void UpdateActiveTabStyles()
    {
        var activeBrush = Application.Current.Resources.TryGetValue("HubChipBrush", out object? chip)
            ? chip as Brush
            : null;
        var primaryBrush = Application.Current.Resources.TryGetValue("HubPrimaryBrush", out object? prim)
            ? prim as Brush
            : null;
        var secondaryFg = Application.Current.Resources.TryGetValue("TextFillColorSecondaryBrush", out object? sec)
            ? sec as Brush
            : null;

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
            btn.Background = active ? (activeBrush ?? new SolidColorBrush(ColorHelper.FromArgb(30, 63, 81, 181))) : new SolidColorBrush(Colors.Transparent);
            if (active && primaryBrush is not null)
                btn.Foreground = primaryBrush;
            else if (!active && secondaryFg is not null)
                btn.Foreground = secondaryFg;
        }
    }

    private void NavigateTo(string tag)
    {
        _activeTab = tag;
        UpdateActiveTabStyles();

        Type pageType = tag switch
        {
            "library" => typeof(LibraryPage),
            "import" => typeof(ImportPage),
            "store" => typeof(StorePage),
            "downloads" => typeof(DownloadsPage),
            "saves" => typeof(SavesPage),
            "settings" => typeof(SettingsPage),
            _ => typeof(LibraryPage),
        };

        if (ContentFrame.CurrentSourcePageType != pageType)
            ContentFrame.Navigate(pageType);
    }

    private void NavTabButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: string tag })
            NavigateTo(tag);
    }

    private void ImportShortcut_Click(object sender, RoutedEventArgs e) => NavigateTo("import");

    internal void OpenDownloads() => NavigateTo("downloads");

    private void OnlineGameInstalled(GameEntry game) => DispatcherQueue.TryEnqueue(() =>
    {
        if (ContentFrame.Content is LibraryPage library)
            library.LoadGames();
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ShowBanner(Strings.T(lang, $"已安装 {game.Title}", $"Installed {game.Title}", $"{game.Title} をインストールしました"));
    });

    public void ShowBanner(string message, bool isError = false)
    {
        DispatcherQueue.TryEnqueue(() =>
        {
            StatusBanner.Severity = isError ? InfoBarSeverity.Error : InfoBarSeverity.Success;
            StatusBanner.Title = isError ? "Error" : "AliceHub";
            StatusBanner.Message = message;
            StatusBanner.IsOpen = true;
        });
    }
}
