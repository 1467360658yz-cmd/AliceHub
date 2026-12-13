using AliceHub.Core;
using AliceHub.WinUI.Pages;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI;

public sealed partial class MainWindow : Window
{
    public MainWindow()
    {
        InitializeComponent();
        ExtendsContentIntoTitleBar = false;
        ApplyLocalization();
        NavView.SelectedItem = NavLibrary;
        if (ContentFrame.CurrentSourcePageType is null)
            ContentFrame.Navigate(typeof(LibraryPage));
    }

    public nint WindowHandle => WinRT.Interop.WindowNative.GetWindowHandle(this);

    public void ApplyTheme(string theme)
    {
        RootGrid.RequestedTheme = theme switch
        {
            "light" => ElementTheme.Light,
            "dark" => ElementTheme.Dark,
            _ => ElementTheme.Default,
        };
    }

    public void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        Title = "AliceHub";
        NavLibrary.Content = Strings.T(lang, "游戏库", "Library", "ライブラリ");
        NavImport.Content = Strings.T(lang, "导入游戏", "Import", "インポート");
        ImportShortcutLabel.Text = Strings.T(lang, "导入游戏", "Import Game", "ゲームのインポート");
        NavStore.Content = Strings.T(lang, "在线商店", "Store", "ストア");
        NavSaves.Content = Strings.T(lang, "存档管理", "Saves", "セーブ管理");
        NavSettings.Content = Strings.T(lang, "设置与更新", "Settings", "設定");
    }

    private void ImportShortcut_Click(object sender, RoutedEventArgs e)
    {
        NavView.SelectedItem = NavImport;
        if (ContentFrame.CurrentSourcePageType != typeof(ImportPage))
            ContentFrame.Navigate(typeof(ImportPage));
    }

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

    private void NavView_SelectionChanged(NavigationView sender, NavigationViewSelectionChangedEventArgs args)
    {
        if (args.SelectedItemContainer?.Tag is not string tag)
            return;

        Type pageType = tag switch
        {
            "library" => typeof(LibraryPage),
            "import" => typeof(ImportPage),
            "store" => typeof(StorePage),
            "saves" => typeof(SavesPage),
            "settings" => typeof(SettingsPage),
            _ => typeof(LibraryPage),
        };

        if (ContentFrame.CurrentSourcePageType != pageType)
            ContentFrame.Navigate(pageType);
    }
}
