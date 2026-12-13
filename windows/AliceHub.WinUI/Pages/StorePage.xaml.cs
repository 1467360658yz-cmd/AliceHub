using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class StorePage : Page
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromMinutes(10) };
    private IReadOnlyList<OnlineCatalogItem> _catalog = [];

    public StorePage()
    {
        InitializeComponent();
        ApplyLocalization();
        LoadBuiltInCatalog();
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "在线商店", "Online Store", "オンラインストア");
        RefreshStoreButton.Content = Strings.T(lang, "刷新目录", "Refresh Catalog", "カタログを更新");
        StoreSearchBox.PlaceholderText = Strings.T(lang, "搜索在线目录...", "Search online catalog...", "カタログを検索...");
    }

    private void LoadBuiltInCatalog()
    {
        _catalog = BinaryInstaller.GetBuiltInCatalog();
        ApplyFilter();
    }

    private void ApplyFilter()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string query = StoreSearchBox.Text?.Trim() ?? string.Empty;
        var filtered = string.IsNullOrEmpty(query)
            ? _catalog
            : _catalog.Where(i =>
                i.Title.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                i.Id.Contains(query, StringComparison.OrdinalIgnoreCase)).ToList();

        CatalogList.ItemsSource = filtered;
        StoreStatusText.Text = Strings.T(
            lang,
            $"共 {filtered.Count} / {_catalog.Count} 款内置在线目录游戏（清单源：alicehub.000.moe，二进制安全暂存 + SHA-256 校验）。",
            $"Showing {filtered.Count} of {_catalog.Count} built-in online titles (manifests from alicehub.000.moe with binary-exact staging and SHA-256 verification).");
    }

    private void RefreshStoreButton_Click(object sender, RoutedEventArgs e) => LoadBuiltInCatalog();

    private void StoreSearchBox_TextChanged(object sender, TextChangedEventArgs e) => ApplyFilter();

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

    private async void InstallCatalogButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: OnlineCatalogItem item } button)
            return;

        button.IsEnabled = false;
        StoreStatusText.Text = $"Fetching manifest for {item.Title}...";
        try
        {
            OnlineManifest manifest = await BinaryInstaller.FetchManifestAsync(Http, item.Id);
            var progress = new Progress<string>(msg => StoreStatusText.Text = $"{item.Title}: {msg}");
            GameEntry installed = await BinaryInstaller.InstallFromManifestAsync(
                App.DataRoot,
                manifest,
                async (file, ct) =>
                {
                    HttpResponseMessage resp = await Http.GetAsync(file.DownloadUrl, HttpCompletionOption.ResponseHeadersRead, ct);
                    resp.EnsureSuccessStatusCode();
                    return await resp.Content.ReadAsStreamAsync(ct);
                },
                progress);

            StoreStatusText.Text = $"Installed {installed.Title} ({installed.EngineDisplayName}).";
            App.MainAppWindow?.ShowBanner($"Installed {installed.Title}");
        }
        catch (Exception ex)
        {
            StoreStatusText.Text = $"Install failed for {item.Title}: {ex.Message}";
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            button.IsEnabled = true;
        }
    }
}
