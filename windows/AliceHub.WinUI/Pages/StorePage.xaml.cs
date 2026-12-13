using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.System;

namespace AliceHub.WinUI.Pages;

public sealed partial class StorePage : Page
{
    private readonly SemaphoreSlim _metadataSlots = new(3);
    private readonly Dictionary<string, Task<OnlineManifest>> _metadata = [];
    private CancellationTokenSource _metadataStop = new();
    private IReadOnlyList<OnlineCatalogItem> _catalog = [];

    public StorePage()
    {
        InitializeComponent();
        ApplyLocalization();
        LoadBuiltInCatalog();
        Unloaded += (_, _) => ResetMetadata();
        ApplyOnlineFeaturesState();
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "在线商店", "Online Store", "オンラインストア");
        RefreshStoreButton.Content = Strings.T(lang, "刷新目录", "Refresh Catalog", "カタログを更新");
        StoreSearchBox.PlaceholderText = Strings.T(lang, "搜索在线目录...", "Search online catalog...", "カタログを検索...");
        StoreDisabledTitle.Text = Strings.T(lang, "在线功能已关闭", "Online features are disabled", "オンライン機能は無効です");
        StoreDisabledMessage.Text = Strings.T(lang, "在设置中启用在线功能后即可浏览和安装在线游戏。", "Enable online features in Settings to browse and install games from the store.", "設定でオンライン機能を有効にすると、ストアのゲームを閲覧・インストールできます。");
        StoreSettingsButton.Content = Strings.T(lang, "打开设置", "Open Settings", "設定を開く");
    }

    internal void ApplyOnlineFeaturesState()
    {
        bool enabled = App.Settings.OnlineFeaturesEnabled;
        if (!enabled)
            ResetMetadata();
        Visibility catalogVisibility = enabled ? Visibility.Visible : Visibility.Collapsed;
        RefreshStoreButton.Visibility = catalogVisibility;
        StoreSearchPanel.Visibility = catalogVisibility;
        StoreStatusText.Visibility = catalogVisibility;
        CatalogList.Visibility = catalogVisibility;
        StoreDisabledCard.Visibility = enabled ? Visibility.Collapsed : Visibility.Visible;
    }

    private void StoreSettingsButton_Click(object sender, RoutedEventArgs e) => App.MainAppWindow?.NavigateToSettings();

    private void LoadBuiltInCatalog()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        _catalog = BinaryInstaller.GetBuiltInCatalog()
            .Select(i => i with { Title = GameCatalogMetadata.GetDisplayTitle(i.Id, i.Title, lang) })
            .ToList();
        ApplyFilter();
    }

    private void ApplyFilter()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string query = StoreSearchBox.Text?.Trim() ?? string.Empty;
        var filtered = string.IsNullOrEmpty(query)
            ? _catalog
            : _catalog.Where(i =>
            {
                if (i.Title.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                    i.Id.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                    i.Engine.Contains(query, StringComparison.OrdinalIgnoreCase))
                    return true;
                CatalogGameDescriptor? desc = GameCatalogMetadata.FindById(i.Id);
                return desc is not null && (
                    desc.TitleEn.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                    desc.TitleZh.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                    desc.TitleJa.Contains(query, StringComparison.OrdinalIgnoreCase));
            }).ToList();

        CatalogList.ItemsSource = filtered;
        StoreStatusText.Text = filtered.Count == 0 && !string.IsNullOrEmpty(query)
            ? Strings.T(
                lang,
                $"未找到与「{query}」匹配的在线目录游戏，请尝试其他关键词或按 Esc 清空搜索。",
                $"No online titles match \"{query}\". Try another keyword or press Esc to clear.",
                $"「{query}」に一致するカタログ項目がありません。別のキーワードを試すか Esc でクリアしてください。")
            : Strings.T(
                lang,
                $"共 {filtered.Count} / {_catalog.Count} 款内置在线目录游戏（清单源：alicehub.000.moe，二进制安全暂存 + SHA-256 校验）。",
                $"Showing {filtered.Count} of {_catalog.Count} built-in online titles (manifests from alicehub.000.moe with binary-exact staging and SHA-256 verification).",
                $"オンラインカタログ全 {_catalog.Count} 件中 {filtered.Count} 件を表示（alicehub.000.moe のマニフェストを使用し、SHA-256 で検証します）。");
    }

    private void RefreshStoreButton_Click(object sender, RoutedEventArgs e)
    {
        ResetMetadata();
        CatalogList.ItemsSource = null;
        LoadBuiltInCatalog();
    }

    private void StoreSearchBox_TextChanged(object sender, TextChangedEventArgs e) => ApplyFilter();

    private void StoreSearchBox_KeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key == VirtualKey.Escape && !string.IsNullOrEmpty(StoreSearchBox.Text))
        {
            StoreSearchBox.Text = string.Empty;
            e.Handled = true;
        }
    }

    private void GameCards_SizeChanged(object sender, SizeChangedEventArgs e) =>
        GameCardLayout.Resize(CatalogList, e.NewSize.Width);

    private void InstallButton_Loaded(object sender, RoutedEventArgs e)
    {
        if (sender is Button btn)
        {
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            btn.Content = Strings.T(lang, "安装", "Install", "インストール");
        }
    }

    private void ResetMetadata()
    {
        _metadataStop.Cancel();
        _metadataStop.Dispose();
        _metadataStop = new();
        _metadata.Clear();
    }

    private void ManifestDetails_Loaded(object sender, RoutedEventArgs e) => LoadManifestDetails((TextBlock)sender);

    private void ManifestDetails_Changed(FrameworkElement sender, DataContextChangedEventArgs e) =>
        LoadManifestDetails((TextBlock)sender);

    private async void LoadManifestDetails(TextBlock text)
    {
        if (!App.Settings.OnlineFeaturesEnabled || text.DataContext is not OnlineCatalogItem item || !text.IsLoaded)
            return;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        text.Text = item.SizeBytes > 0 ? OnlineInstallMetadata.FormatSize(item.SizeBytes) : string.Empty;
        CancellationToken ct = _metadataStop.Token;
        try
        {
            if (!_metadata.TryGetValue(item.Id, out Task<OnlineManifest>? request))
                _metadata[item.Id] = request = FetchDetailsAsync(item.Id, ct);
            OnlineManifest manifest = await request;
            if (!ct.IsCancellationRequested && ReferenceEquals(text.DataContext, item))
                text.Text = new OnlineInstallMetadata(manifest.Version, manifest.TotalBytes).DisplayText;
        }
        catch (Exception)
        {
            if (!ct.IsCancellationRequested && ReferenceEquals(text.DataContext, item))
                text.Text = Strings.T(lang, "无法获取清单", "Manifest unavailable", "マニフェストを取得できません");
        }
    }

    private async Task<OnlineManifest> FetchDetailsAsync(string slug, CancellationToken ct)
    {
        await _metadataSlots.WaitAsync(ct);
        try { return await App.Downloads.FetchManifestAsync(slug, ct); }
        finally { _metadataSlots.Release(); }
    }

    private async void InstallCatalogButton_Click(object sender, RoutedEventArgs e)
    {
        if (!App.Settings.OnlineFeaturesEnabled || sender is not Button { Tag: OnlineCatalogItem item } button)
            return;
        if (App.StorageOperations.CurrentCount == 0)
        {
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            App.MainAppWindow?.ShowBanner(Strings.T(lang, "请等待当前存储操作完成。", "Wait for the current storage operation to finish.",
                "現在のストレージ操作が終わるまでお待ちください。"), isError: true);
            return;
        }
        var queue = App.Downloads;
        button.IsEnabled = false;
        try
        {
            var (proceed, consent) = await ConfirmLinkedReinstallAsync(XamlRoot, queue, item.Id);
            if (!proceed || queue != App.Downloads || App.StorageOperations.CurrentCount == 0)
                return;
            queue.Enqueue(item, consent);
            App.MainAppWindow?.OpenDownloads();
        }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            string displayTitle = GameCatalogMetadata.GetDisplayTitle(item.Id, item.Title, Strings.ResolveLanguage(App.Settings.Language));
            App.MainAppWindow?.ShowBanner(App.T($"无法将《{displayTitle}》加入下载队列。",
                $"Could not queue {displayTitle} for download.", $"「{displayTitle}」をダウンロード待ちに追加できませんでした。"), isError: true);
        }
        finally { button.IsEnabled = true; }
    }

    internal static async Task<(bool Proceed, string? Consent)> ConfirmLinkedReinstallAsync(
        XamlRoot root, OnlineInstallQueue queue, string slug)
    {
        string games = Path.Combine(App.DataRoot, "games");
        if (!Directory.Exists(games) || !Directory.EnumerateDirectories(games).Any(GameLibrary.IsReparsePoint))
            return (true, null);

        OnlineManifest manifest = await queue.FetchManifestAsync(slug);
        if (queue != App.Downloads)
            return (false, null);

        var link = LinkedReinstall.Inspect(Path.Combine(games, manifest.BaseName));
        if (link is null)
            return (true, null);

        var dialog = new ContentDialog
        {
            XamlRoot = root,
            Title = App.T("改为库内副本？", "Replace link with a library copy?", "リンクをライブラリ内のコピーに置き換えますか？"),
            Content = new TextBlock
            {
                TextWrapping = TextWrapping.Wrap,
                Text = App.T(
                    $"将移除库中的关联并安装独立副本，不会修改外部文件夹：\n{link.ExternalPath}\n\n现有存档将复制到新副本的存档目录，原存档和备份保留。取消将保留关联，不会开始下载。",
                    $"This replaces the library link with a separate installation. The external folder stays untouched:\n{link.ExternalPath}\n\nExisting saves are copied to the new copy’s save folder. Original saves and backups are kept. Cancel keeps the link and does not start the download.",
                    $"ライブラリのリンクを独立したインストールに置き換えます。外部フォルダーは変更しません：\n{link.ExternalPath}\n\n既存のセーブは新しいコピーのセーブフォルダーに引き継がれます。元のセーブとバックアップは残ります。キャンセルするとリンクは残り、ダウンロードは始まりません。"),
            },
            PrimaryButtonText = App.T("安装副本", "Install copy", "コピーをインストール"),
            CloseButtonText = App.T("取消", "Cancel", "キャンセル"),
            DefaultButton = ContentDialogButton.Close,
        };
        return await dialog.ShowAsync() == ContentDialogResult.Primary ? (true, link.Consent) : (false, null);
    }
}
