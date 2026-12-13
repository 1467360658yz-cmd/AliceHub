using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class StorePage : Page
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(20) };

    public StorePage()
    {
        InitializeComponent();
        ApplyLocalization();
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "在线商店", "Online Store", "オンラインストア");
        RefreshStoreButton.Content = Strings.T(lang, "加载目录", "Load Catalog", "カタログを読み込む");
        StoreStatusText.Text = Strings.T(
            lang,
            "点击「加载目录」从 store.000.moe 获取在线游戏列表（所有下载均使用二进制安全写入与 SHA-256 校验）。",
            "Click 'Load Catalog' to fetch online titles from store.000.moe (all downloads use binary-exact staging and SHA-256 verification).");
    }

    private async void RefreshStoreButton_Click(object sender, RoutedEventArgs e)
    {
        RefreshStoreButton.IsEnabled = false;
        StoreStatusText.Text = "Loading catalog...";
        try
        {
            var items = await BinaryInstaller.FetchCatalogAsync(Http);
            CatalogList.ItemsSource = items;
            StoreStatusText.Text = $"Loaded {items.Count} item(s).";
        }
        catch (Exception ex)
        {
            StoreStatusText.Text = $"Could not load catalog: {ex.Message}";
        }
        finally
        {
            RefreshStoreButton.IsEnabled = true;
        }
    }
}
