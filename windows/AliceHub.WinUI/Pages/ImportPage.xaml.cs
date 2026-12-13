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
            "支持导入 AliceSoft System 1–4 本地游戏文件夹（复制或 NTFS 目录链接）以及大于 2 GiB 的 ZIP64 压缩包。",
            "Import local AliceSoft System 1-4 folders (copy or NTFS directory junction) or large ZIP/ZIP64 archives (>2 GiB supported).");
        ImportFolderCopyButton.Content = Strings.T(lang, "复制文件夹导入", "Copy Folder");
        ImportFolderLinkButton.Content = Strings.T(lang, "链接文件夹 (Junction)", "Link Folder (Junction)");
        ImportZipButton.Content = Strings.T(lang, "导入 ZIP 压缩包", "Import ZIP Archive");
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

    private async void ImportZipButton_Click(object sender, RoutedEventArgs e)
    {
        var picker = new FileOpenPicker();
        picker.FileTypeFilter.Add(".zip");
        if (App.MainAppWindow is not null)
            InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);

        var file = await picker.PickSingleFileAsync();
        if (file is null)
            return;

        await RunImportAsync(progress => GameImporter.ImportZipAsync(App.DataRoot, file.Path, progress));
    }

    private async Task RunImportAsync(Func<IProgress<ImportProgress>, Task<GameEntry>> work)
    {
        SetBusy(true);
        try
        {
            var progress = new Progress<ImportProgress>(p =>
            {
                ProgressLabel.Text = p.Stage;
                ImportProgressBar.Value = p.TotalBytes > 0 ? Math.Min(100.0, (double)p.CompletedBytes * 100.0 / p.TotalBytes) : 0;
            });
            GameEntry imported = await work(progress);
            ResultText.Text = $"Imported: {imported.Title} ({imported.BadgeText})\n{imported.FolderPath}";
            App.MainAppWindow?.ShowBanner($"Imported {imported.Title}");
        }
        catch (Exception ex)
        {
            ResultText.Text = ex.Message;
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            SetBusy(false);
        }
    }

    private void SetBusy(bool busy)
    {
        ImportFolderCopyButton.IsEnabled = !busy;
        ImportFolderLinkButton.IsEnabled = !busy;
        ImportZipButton.IsEnabled = !busy;
        ProgressPanel.Visibility = busy ? Visibility.Visible : Visibility.Collapsed;
    }
}
