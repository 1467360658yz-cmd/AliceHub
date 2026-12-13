using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

public sealed partial class SavesPage : Page
{
    public SavesPage()
    {
        InitializeComponent();
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "存档管理", "Save Manager", "セーブ管理");
        DescriptionText.Text = Strings.T(
            lang,
            "自动兼容旧版 Windows PC 存档（SaveData / save / 游戏根目录 .asd / .sav）与 AliceHub XPE 存档。",
            "Preserves compatibility with existing Windows PC saves (SaveData / save / game root .asd / .sav) and AliceHub XPE saves.");
        SavesList.ItemsSource = GameLibrary.ScanGames(App.DataRoot);
    }

    private void BackupButton_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is Button btn)
        {
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            btn.Content = Strings.T(lang, "备份 ZIP", "Backup ZIP", "ZIPバックアップ");
        }
    }

    private void SyncButton_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is Button button)
        {
            button.Content = WebDavText.Sync;
            button.IsEnabled = App.WebDav.IntegrationAvailable;
        }
    }

    private async void SyncButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: GameEntry game } button)
            return;
        button.IsEnabled = false;
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromMinutes(5));
            var result = await App.WebDav.SyncAsync(game, timeout.Token);
            App.MainAppWindow?.ShowBanner(WebDavText.Summary(result));
        }
        catch (Exception ex) { App.MainAppWindow?.ShowBanner(WebDavText.Failed(ex), isError: true); }
        finally { button.IsEnabled = true; }
    }

    private void AutoSync_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is CheckBox { Tag: GameEntry game } box)
        {
            box.Content = WebDavText.Automatic;
            box.IsEnabled = App.WebDav.IntegrationAvailable;
            box.IsChecked = App.WebDav.IsAutomatic(game);
        }
    }

    private void AutoSync_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not CheckBox { Tag: GameEntry game } box)
            return;
        try { App.WebDav.SetAutomatic(game, box.IsChecked == true); }
        catch (Exception ex)
        {
            box.IsChecked = App.WebDav.IsAutomatic(game);
            App.MainAppWindow?.ShowBanner(WebDavText.Failed(ex), isError: true);
        }
    }

    private void RestoreButton_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is Button btn)
        {
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            btn.Content = Strings.T(lang, "恢复 ZIP", "Restore ZIP", "ZIP復元");
        }
    }

    private void OpenSaveButton_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is Button btn)
        {
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            btn.Content = Strings.T(lang, "打开", "Open", "開く");
        }
    }

    private void BackupButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: GameEntry game })
            return;
        try
        {
            string zip = SaveManager.BackupGameSaves(App.DataRoot, game);
            App.MainAppWindow?.ShowBanner($"Saved backup: {Path.GetFileName(zip)}");
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
    }

    private async void RestoreButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: GameEntry game })
            return;
        var picker = new FileOpenPicker();
        picker.FileTypeFilter.Add(".zip");
        if (App.MainAppWindow is not null)
            InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);

        var file = await picker.PickSingleFileAsync();
        if (file is null)
            return;

        try
        {
            int count = SaveManager.RestoreGameSaves(game, file.Path);
            App.MainAppWindow?.ShowBanner($"Restored {count} save file(s) for {game.Title}.");
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
    }

    private void OpenSaveFolderButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: GameEntry game } && !string.IsNullOrWhiteSpace(game.SaveDirectory))
        {
            Directory.CreateDirectory(game.SaveDirectory);
            EngineLauncher.OpenInExplorer(game.SaveDirectory);
        }
    }
}
