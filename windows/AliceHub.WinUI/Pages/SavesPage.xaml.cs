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
            "Preserves compatibility with existing Windows PC saves (SaveData / save / game root .asd / .sav) and AliceHub XPE saves.",
            "従来の Windows PC セーブ（SaveData、save、ゲーム直下の .asd・.sav）と AliceHub XPE セーブに対応します。");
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
            string name = Path.GetFileName(zip);
            App.MainAppWindow?.ShowBanner(App.T($"已保存备份：{name}", $"Backup saved: {name}", $"バックアップを保存しました：{name}"));
        }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            App.MainAppWindow?.ShowBanner(App.T("无法备份存档。请检查可用空间和目录权限。",
                "Could not back up saves. Check available space and folder permissions.",
                "セーブをバックアップできませんでした。空き容量とフォルダーの権限を確認してください。"), isError: true);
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
            App.MainAppWindow?.ShowBanner(App.T($"已为《{game.Title}》恢复 {count} 个存档文件。",
                $"Restored {count} save file(s) for {game.Title}.", $"「{game.Title}」のセーブファイルを {count} 件復元しました。"));
        }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            App.MainAppWindow?.ShowBanner(App.T("无法恢复存档。请检查备份 ZIP 和目录权限。",
                "Could not restore saves. Check the backup ZIP and folder permissions.",
                "セーブを復元できませんでした。バックアップ ZIP とフォルダーの権限を確認してください。"), isError: true);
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
