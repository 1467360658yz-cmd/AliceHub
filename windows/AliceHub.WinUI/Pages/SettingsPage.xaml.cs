using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class SettingsPage : Page
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(15) };
    private bool _loading = true;
    private string? _latestReleaseUrl;

    public SettingsPage()
    {
        InitializeComponent();
        LoadFromSettings();
        ApplyLocalization();
        _loading = false;
    }

    private void LoadFromSettings()
    {
        DataDirValue.Text = App.DataRoot;
        SelectByTag(LanguageCombo, App.Settings.Language);
        SelectByTag(ThemeCombo, App.Settings.Theme);
        SelectByTag(EncodingCombo, App.Settings.DefaultEncoding);
        FullscreenToggle.IsOn = App.Settings.Fullscreen;
        LegacySaveToggle.IsOn = App.Settings.PreserveLegacyPcSaves;
        DownloadConcurrencyCombo.ItemsSource = Enumerable.Range(OnlineInstallQueue.MinConcurrency,
            OnlineInstallQueue.MaxConcurrency - OnlineInstallQueue.MinConcurrency + 1).ToArray();
        DownloadConcurrencyCombo.SelectedItem = Math.Clamp(App.Settings.DownloadConcurrency,
            OnlineInstallQueue.MinConcurrency, OnlineInstallQueue.MaxConcurrency);

        string commit = AliceHubBuildInfo.GitCommit;
        string shortSha = commit.Length >= 7 ? commit[..7] : commit;
        VersionText.Text = $"AliceHub WinUI 3 · commit {shortSha}";
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        DownloadConcurrencyLabel.Text = Strings.T(lang, "同时下载数", "Concurrent Downloads", "同時ダウンロード数");
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(DownloadConcurrencyCombo, DownloadConcurrencyLabel.Text);
        HeaderTitle.Text = Strings.T(lang, "设置与更新", "Settings & Updates", "設定と更新");
        DataDirLabel.Text = Strings.T(lang, "便携数据目录", "Portable Data Directory");
        OpenDataDirButton.Content = Strings.T(lang, "打开目录", "Open");
        LanguageLabel.Text = Strings.T(lang, "界面语言", "Language", "言語");
        ThemeLabel.Text = Strings.T(lang, "外观主题", "Theme", "テーマ");
        EncodingLabel.Text = Strings.T(lang, "默认游戏编码", "Default Text Encoding");
        FullscreenToggle.Header = Strings.T(lang, "全屏启动游戏", "Launch Games Fullscreen");
        LegacySaveToggle.Header = Strings.T(lang, "兼容旧版 Windows PC 存档路径", "Preserve Legacy Windows PC Save Paths");
        UpdateHeader.Text = Strings.T(lang, "版本更新", "Updates", "アップデート");
        CheckUpdatesButton.Content = Strings.T(lang, "检查更新", "Check for Updates", "更新を確認");
        OpenReleaseButton.Content = Strings.T(lang, "打开发布页", "Open Release Page");
    }

    private static void SelectByTag(ComboBox combo, string value)
    {
        foreach (object item in combo.Items)
        {
            if (item is ComboBoxItem cbi && string.Equals(cbi.Tag as string, value, StringComparison.OrdinalIgnoreCase))
            {
                combo.SelectedItem = cbi;
                return;
            }
        }
        combo.SelectedIndex = 0;
    }

    private void SettingsControl_Changed(object sender, RoutedEventArgs e)
    {
        if (_loading)
            return;

        App.Settings.Language = (LanguageCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "auto";
        App.Settings.Theme = (ThemeCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "system";
        App.Settings.DefaultEncoding = (EncodingCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "auto";
        App.Settings.Fullscreen = FullscreenToggle.IsOn;
        App.Settings.PreserveLegacyPcSaves = LegacySaveToggle.IsOn;
        App.Settings.Save(App.DataRoot);

        App.MainAppWindow?.ApplyTheme(App.Settings.Theme);
        App.MainAppWindow?.ApplyLocalization();
        ApplyLocalization();
    }

    private void DownloadConcurrency_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || DownloadConcurrencyCombo.SelectedItem is not int limit)
            return;
        App.Settings.DownloadConcurrency = limit;
        App.Settings.Save(App.DataRoot);
        App.Downloads.SetConcurrency(limit);
    }

    private void OpenDataDirButton_Click(object sender, RoutedEventArgs e)
    {
        EngineLauncher.OpenInExplorer(App.DataRoot);
    }

    private async void CheckUpdatesButton_Click(object sender, RoutedEventArgs e)
    {
        CheckUpdatesButton.IsEnabled = false;
        UpdateStatusText.Text = "Checking GitHub releases...";
        OpenReleaseButton.Visibility = Visibility.Collapsed;
        try
        {
            UpdateCheckResult res = await UpdateChecker.CheckForUpdatesAsync(Http, AliceHubBuildInfo.GitCommit);
            UpdateStatusText.Text = res.Message;
            if (res.LatestRelease is not null)
            {
                _latestReleaseUrl = res.LatestRelease.HtmlUrl;
                OpenReleaseButton.Visibility = Visibility.Visible;
            }
        }
        catch (Exception ex)
        {
            UpdateStatusText.Text = $"Update check failed: {ex.Message}";
        }
        finally
        {
            CheckUpdatesButton.IsEnabled = true;
        }
    }

    private void OpenReleaseButton_Click(object sender, RoutedEventArgs e)
    {
        if (!string.IsNullOrWhiteSpace(_latestReleaseUrl))
            EngineLauncher.OpenUrl(_latestReleaseUrl);
    }
}
