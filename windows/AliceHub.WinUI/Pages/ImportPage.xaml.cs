using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

public sealed partial class ImportPage : Page
{
    public ImportPage()
    {
        InitializeComponent();
        ApplyLocalization();
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "导入游戏", "Import Game", "ゲームのインポート");
        DescriptionText.Text = Strings.T(
            lang,
            "支持复制或链接本地游戏文件夹，也可导入 ZIP64、RAR、7z、TAR、ISO/MDF 和 PC-98 磁盘镜像。多盘游戏请一次选中同一游戏的所有磁盘。",
            "Copy or link a local game folder, or import ZIP64, RAR, 7z, TAR, ISO/MDF, and PC-98 disk images. For a multi-disk game, select all its disks together.",
            "ゲームフォルダーのコピーやリンク、ZIP64・RAR・7z・TAR・ISO/MDF・PC-98 ディスクイメージのインポートに対応しています。複数枚組はすべてのディスクをまとめて選んでください。");
        ImportFolderCopyButton.Content = Strings.T(lang, "复制文件夹导入", "Copy Folder");
        ImportFolderLinkButton.Content = Strings.T(lang, "链接文件夹 (Junction)", "Link Folder (Junction)");
        ImportMediaButton.Content = Strings.T(lang, "导入压缩包或磁盘镜像", "Import Archive or Disk Image", "アーカイブ・ディスクイメージのインポート");
    }

    private async void ImportFolderCopyButton_Click(object sender, RoutedEventArgs e) => await PickAndImportFolderAsync(linkWithJunction: false);
    private async void ImportFolderLinkButton_Click(object sender, RoutedEventArgs e) => await PickAndImportFolderAsync(linkWithJunction: true);

    private async Task PickAndImportFolderAsync(bool linkWithJunction)
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        if (App.MainAppWindow is not null)
            InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);

        var folder = await picker.PickSingleFolderAsync();
        if (folder is null)
            return;

        await RunImportAsync(progress => GameImporter.ImportFolderAsync(App.DataRoot, folder.Path, linkWithJunction, progress));
    }

    private async void ImportMediaButton_Click(object sender, RoutedEventArgs e)
    {
        var picker = new FileOpenPicker();
        foreach (string extension in GameImporter.ArchiveFileTypes.Select(type => type[type.LastIndexOf('.')..]).Distinct())
            picker.FileTypeFilter.Add(extension);
        if (App.MainAppWindow is not null)
            InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);

        var files = await picker.PickMultipleFilesAsync();
        if (files.Count == 0)
            return;

        await RunImportAsync(progress => GameImporter.ImportMediaAsync(App.DataRoot, files.Select(file => file.Path).ToArray(), progress));
    }

    private async Task RunImportAsync(Func<IProgress<ImportProgress>, Task<GameEntry>> work)
    {
        if (!App.TryBeginStorageOperation())
            return;
        SetBusy(true);
        try
        {
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            var progress = new Progress<ImportProgress>(p =>
            {
                ProgressLabel.Text = p.Stage;
                ImportProgressBar.IsIndeterminate = p.TotalBytes <= 0;
                ImportProgressBar.Value = p.TotalBytes > 0 ? Math.Min(100.0, (double)p.CompletedBytes * 100.0 / p.TotalBytes) : 0;
            });
            GameEntry imported = await work(progress);
            string message = Strings.T(lang, $"已导入 {imported.Title}", $"Imported {imported.Title}", $"{imported.Title} をインポートしました");
            ResultText.Text = $"{message} ({imported.BadgeText})\n{imported.FolderPath}";
            App.MainAppWindow?.ShowBanner(message);
        }
        catch (Exception ex)
        {
            ResultText.Text = ex.Message;
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            App.StorageOperations.Release();
            SetBusy(false);
        }
    }

    private void SetBusy(bool busy)
    {
        ImportFolderCopyButton.IsEnabled = !busy;
        ImportFolderLinkButton.IsEnabled = !busy;
        ImportMediaButton.IsEnabled = !busy;
        ProgressPanel.Visibility = busy ? Visibility.Visible : Visibility.Collapsed;
    }
}
