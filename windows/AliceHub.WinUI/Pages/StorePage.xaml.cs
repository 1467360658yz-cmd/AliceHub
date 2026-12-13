using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.System;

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
                i.Id.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                i.Engine.Contains(query, StringComparison.OrdinalIgnoreCase)).ToList();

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
                $"Showing {filtered.Count} of {_catalog.Count} built-in online titles (manifests from alicehub.000.moe with binary-exact staging and SHA-256 verification).");
    }

    private void RefreshStoreButton_Click(object sender, RoutedEventArgs e) => LoadBuiltInCatalog();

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

    private async void InstallCatalogButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: OnlineCatalogItem item } button)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        button.IsEnabled = false;
        StoreStatusText.Text = Strings.T(lang, $"正在获取「{item.Title}」的安装清单...", $"Fetching manifest for {item.Title}...", $"「{item.Title}」のマニフェストを取得中...");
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

            StoreStatusText.Text = Strings.T(lang, $"已安装「{installed.Title}」（{installed.EngineDisplayName}）。", $"Installed {installed.Title} ({installed.EngineDisplayName}).", $"「{installed.Title}」をインストールしました。");
            App.MainAppWindow?.ShowBanner(Strings.T(lang, $"已安装「{installed.Title}」", $"Installed {installed.Title}", $"「{installed.Title}」をインストールしました"));
        }
        catch (Exception ex)
        {
            StoreStatusText.Text = Strings.T(lang, $"安装「{item.Title}」失败：{ex.Message}", $"Install failed for {item.Title}: {ex.Message}", $"「{item.Title}」のインストールに失敗しました: {ex.Message}");
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            button.IsEnabled = true;
        }
    }
}
