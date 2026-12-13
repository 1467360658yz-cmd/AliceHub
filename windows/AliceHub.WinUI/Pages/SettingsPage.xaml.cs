using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

public sealed partial class SettingsPage : Page
{
    private bool _loading = true;
    private UpdateReleaseInfo? _latestRelease;
    private int _cacheScanVersion;
    private string Lang => Strings.ResolveLanguage(App.Settings.Language);

    public SettingsPage()
    {
        InitializeComponent();
        LoadFromSettings();
        ApplyLocalization();
        ApplyOnlineFeaturesState();
        _loading = false;
        Loaded += async (_, _) => await RefreshCacheSizeAsync();
        _ = LoadWebDavAsync();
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
        OnlineFeaturesToggle.IsOn = App.Settings.OnlineFeaturesEnabled;
        AutoCheckUpdatesToggle.IsOn = App.Settings.AutoCheckUpdates;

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
        DataDirLabel.Text = Strings.T(lang, "数据目录", "Data Directory", "データフォルダー");
        OpenDataDirButton.Content = Strings.T(lang, "打开目录", "Open");
        ChangeDataDirButton.Content = T("更改并迁移…", "Change & Migrate…", "変更して移行…");
        bool environmentOverride = PortablePaths.GetEnvironmentDataRoot() is not null;
        ChangeDataDirButton.IsEnabled = !environmentOverride;
        DataDirNote.Visibility = environmentOverride ? Visibility.Visible : Visibility.Collapsed;
        DataDirNote.Text = OnboardingDialog.EnvironmentOverrideMessage(lang);
        CacheLabel.Text = T("可重建缓存", "Rebuildable Cache", "再生成可能なキャッシュ");
        ClearCacheButton.Content = T("清理缓存", "Clear Cache", "キャッシュを消去");
        LanguageLabel.Text = Strings.T(lang, "界面语言", "Language", "言語");
        ThemeLabel.Text = Strings.T(lang, "外观主题", "Theme", "テーマ");
        EncodingLabel.Text = Strings.T(lang, "默认游戏编码", "Default Text Encoding");
        FullscreenToggle.Header = Strings.T(lang, "全屏启动游戏", "Launch Games Fullscreen");
        LegacySaveToggle.Header = Strings.T(lang, "兼容旧版 Windows PC 存档路径", "Preserve Legacy Windows PC Save Paths");
        OnlineFeaturesToggle.Header = Strings.T(lang, "启用在线功能（在线商店与自动更新检查）", "Enable Online Features (Store & Update Checks)", "オンライン機能を有効化（ストアと更新確認）");
        AutoCheckUpdatesToggle.Header = Strings.T(lang, "启动时自动检查更新", "Automatically Check for Updates on Startup", "起動時に自動で更新を確認");
        UpdateHeader.Text = Strings.T(lang, "版本更新", "Updates", "アップデート");
        CheckUpdatesButton.Content = Strings.T(lang, "检查更新", "Check for Updates", "更新を確認");
        InstallUpdateButton.Content = Strings.T(lang, "下载并安装", "Download & Install", "ダウンロードしてインストール");
        OpenReleaseButton.Content = Strings.T(lang, "打开发布页", "Open Release Page", "リリースページを開く");
        WebDavHeader.Text = WebDavText.Title;
        WebDavEnabled.Header = WebDavText.T("启用 WebDAV", "Enable WebDAV", "WebDAV を有効化");
        WebDavServer.Header = WebDavText.T("服务器地址", "Server URL", "サーバー URL");
        WebDavPath.Header = WebDavText.T("远程存档目录", "Remote save folder", "リモートのセーブフォルダー");
        WebDavUser.Header = WebDavText.T("用户名", "Username", "ユーザー名");
        WebDavPassword.Header = WebDavText.T("密码", "Password", "パスワード");
        WebDavTest.Content = WebDavText.T("测试连接", "Test Connection", "接続をテスト");
        WebDavSave.Content = WebDavText.T("保存", "Save", "保存");
        LinkedFoldersTitle.Text = Strings.T(lang, "已链接文件夹", "Linked Folders", "リンク済みフォルダー");
        RefreshLinksButton.Content = Strings.T(lang, "刷新", "Refresh", "更新");
        LoadLinkedFolders();
    }

    private void RefreshLinksButton_Click(object sender, RoutedEventArgs e) => LoadLinkedFolders();

    private void LoadLinkedFolders()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        LinkedFoldersList.Children.Clear();
        try
        {
            foreach (LinkedFolder link in LinkedFolders.List(App.DataRoot))
            {
                var row = new StackPanel { Spacing = 6 };
                row.Children.Add(new TextBlock
                {
                    Text = Path.GetFileName(link.Path),
                    Style = (Style)Application.Current.Resources["HubCardTitle"],
                });
                row.Children.Add(new TextBlock { Text = link.Target, TextWrapping = TextWrapping.Wrap });
                if (!link.IsAvailable)
                    row.Children.Add(new TextBlock
                    {
                        Text = Strings.T(lang, "找不到源文件夹", "Source folder unavailable", "リンク先が見つかりません"),
                    });

                var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                var locate = Button(Strings.T(lang, "打开源目录", "Open Source", "リンク先を開く"));
                locate.IsEnabled = link.IsAvailable;
                locate.Click += (_, _) => EngineLauncher.OpenInExplorer(link.Target);
                actions.Children.Add(locate);
                var repair = Button(Strings.T(lang, "重新定位", "Relink", "再リンク"));
                repair.Click += async (_, _) => await RunLinkActionAsync(async () =>
                {
                    var picker = new FolderPicker();
                    picker.FileTypeFilter.Add("*");
                    if (App.MainAppWindow is not null)
                        InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);
                    var folder = await picker.PickSingleFolderAsync();
                    if (folder is not null)
                        LinkedFolders.Repair(App.DataRoot, link.Path, folder.Path);
                });
                actions.Children.Add(repair);
                var unlink = Button(Strings.T(lang, "解除链接", "Unlink", "リンク解除"));
                unlink.Click += async (_, _) => await RunLinkActionAsync(async () =>
                {
                    var dialog = new ContentDialog
                    {
                        XamlRoot = XamlRoot,
                        Title = unlink.Content,
                        Content = Strings.T(lang, "只移除链接，保留源目录和存档。",
                            "Remove the link without deleting the source folder or saves.",
                            "リンクだけを解除します。元のフォルダーとセーブデータは削除されません。"),
                        PrimaryButtonText = (string)unlink.Content,
                        CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
                        DefaultButton = ContentDialogButton.Close,
                    };
                    if (await dialog.ShowAsync() == ContentDialogResult.Primary)
                        LinkedFolders.Unlink(App.DataRoot, link.Path);
                });
                actions.Children.Add(unlink);
                row.Children.Add(actions);
                LinkedFoldersList.Children.Add(row);
            }
            if (LinkedFoldersList.Children.Count == 0)
                LinkedFoldersList.Children.Add(new TextBlock
                {
                    Text = Strings.T(lang, "没有已链接的游戏文件夹。", "No linked game folders.", "リンク済みのゲームフォルダーはありません。"),
                });
        }
        catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }

        static Button Button(string caption) => new()
        {
            Content = caption,
            Style = (Style)Application.Current.Resources["HubSecondaryButton"],
        };
    }

    private async Task RunLinkActionAsync(Func<Task> action)
    {
        try { await action(); }
        catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }
        finally { LoadLinkedFolders(); }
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

    private async Task LoadWebDavAsync()
    {
        var settings = App.WebDav.Preferences;
        WebDavEnabled.IsOn = settings.Enabled;
        WebDavServer.Text = settings.Server;
        WebDavPath.Text = settings.RemotePath;
        WebDavUser.Text = settings.User;
        WebDavSave.IsEnabled = WebDavTest.IsEnabled = false;
        try
        {
            WebDavPassword.Password = await App.WebDav.PasswordAsync();
            if (!App.WebDav.IntegrationAvailable)
                WebDavStatus.Text = WebDavText.Unavailable;
        }
        catch (Exception ex) { WebDavStatus.Text = WebDavText.Failed(ex); }
        finally { WebDavSave.IsEnabled = WebDavTest.IsEnabled = true; }
    }

    private WebDavEndpoint WebDavDraft() =>
        new(WebDavServer.Text, WebDavUser.Text, WebDavPassword.Password, WebDavPath.Text);

    private async void WebDavTest_Click(object sender, RoutedEventArgs e)
    {
        WebDavTest.IsEnabled = false;
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            await App.WebDav.TestAsync(WebDavDraft(), timeout.Token);
            WebDavStatus.Text = WebDavText.T("连接成功。", "Connection successful.", "接続しました。");
        }
        catch (Exception ex) { WebDavStatus.Text = WebDavText.Failed(ex); }
        finally { WebDavTest.IsEnabled = true; }
    }

    private async void WebDavSave_Click(object sender, RoutedEventArgs e)
    {
        WebDavSave.IsEnabled = false;
        try
        {
            await App.WebDav.SaveAsync(WebDavDraft(), WebDavEnabled.IsOn);
            WebDavStatus.Text = WebDavText.T("设置已保存。", "Settings saved.", "設定を保存しました。");
        }
        catch (Exception ex) { WebDavStatus.Text = WebDavText.Failed(ex); }
        finally { WebDavSave.IsEnabled = true; }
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
        App.Settings.OnlineFeaturesEnabled = OnlineFeaturesToggle.IsOn;
        App.Settings.AutoCheckUpdates = AutoCheckUpdatesToggle.IsOn;
        App.Settings.Save(App.DataRoot);

        App.MainAppWindow?.ApplyTheme(App.Settings.Theme);
        App.MainAppWindow?.ApplyLocalization();
        ApplyLocalization();
        App.MainAppWindow?.ApplyOnlineFeaturesState();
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

    private async void ChangeDataDirButton_Click(object sender, RoutedEventArgs e)
    {
        if (App.MainAppWindow is not MainWindow window || PortablePaths.GetEnvironmentDataRoot() is not null)
            return;

        try
        {
            string? target = await OnboardingDialog.PickFolderAsync(window);
            if (target is null)
                return;
            string source = App.DataRoot;
            StorageMigration.ValidateTarget(source, target);
            string? message = await ConfirmStorageActionAsync(
                T("迁移数据目录", "Migrate Data Directory", "データフォルダーを移行"),
                T($"将游戏、存档和设置复制到以下位置？原文件及目标位置已有的文件会保留。\n\n{target}",
                  $"Copy games, saves and settings to the folder below? Originals and existing destination files will be kept.\n\n{target}",
                  $"以下のフォルダーにゲーム、セーブ、設定をコピーしますか？元のファイルと保存先にあるファイルは残ります。\n\n{target}"),
                T("迁移", "Migrate", "移行"),
                T("正在复制数据…", "Copying data…", "データをコピー中…"),
                async () =>
                {
                    StorageMigrationResult result = await Task.Run(() => StorageMigration.MigrateDataRootAsync(source, target));
                    if (!result.Success)
                        throw new IOException(result.ErrorMessage);
                    App.UpdateDataRoot(target);
                    return result.SkippedExisting == 0
                        ? T("已迁移数据目录。原文件未删除。", "Data directory migrated. Originals were not deleted.", "保存先を移行しました。元のファイルは削除していません。")
                        : T($"已迁移数据目录，保留了目标中已有的 {result.SkippedExisting} 项。原文件未删除。",
                            $"Data directory migrated. Kept {result.SkippedExisting} existing destination items and left the originals in place.",
                            $"保存先を移行しました。保存先にあった {result.SkippedExisting} 件と元のファイルはそのまま残しました。");
                });
            if (message is null)
                return;
            _loading = true;
            try
            {
                LoadFromSettings();
                ApplyLocalization();
            }
            finally
            {
                _loading = false;
            }
            window.ApplyTheme(App.Settings.Theme);
            window.ApplyLocalization();
            window.ShowBanner(message);
            await RefreshCacheSizeAsync();
        }
        catch (Exception ex)
        {
            window.ShowBanner(T($"无法迁移数据：{ex.Message}", $"Could not migrate data: {ex.Message}",
                $"データを移行できませんでした：{ex.Message}"), isError: true);
        }
    }

    private async void ClearCacheButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            string root = App.DataRoot;
            string? message = await ConfirmStorageActionAsync(
                T("清理缓存", "Clear Cache", "キャッシュを消去"),
                T("删除可重建缓存和暂存下载？游戏、备份和设置不会被删除。",
                  "Delete rebuildable caches and staged downloads? Games, backups and settings will be kept.",
                  "再生成可能なキャッシュと一時ダウンロードを削除しますか？ゲーム、バックアップ、設定は残ります。"),
                T("清理", "Clear", "消去"),
                T("正在清理缓存…", "Clearing cache…", "キャッシュを消去中…"),
                async () =>
                {
                    CacheCleanResult result = await Task.Run(() => CacheCleaner.Clear(root));
                    string size = CacheCleaner.FormatBytes(result.FreedBytes);
                    return T($"已释放 {size}。", $"Freed {size}.", $"{size} 解放しました。");
                });
            if (message is not null)
                App.MainAppWindow?.ShowBanner(message);
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(T($"清理缓存失败：{ex.Message}", $"Could not clear cache: {ex.Message}",
                $"キャッシュを消去できませんでした：{ex.Message}"), isError: true);
        }
        finally
        {
            await RefreshCacheSizeAsync();
        }
    }

    private async Task<string?> ConfirmStorageActionAsync(string title, string prompt, string confirm, string busyText,
        Func<Task<string>> work)
    {
        if (!App.TryBeginStorageOperation())
            return null;
        try
        {
            string? message = null;
            Exception? failure = null;
            bool busy = false;
            var content = new TextBlock { Text = prompt, TextWrapping = TextWrapping.Wrap };
            var dialog = new ContentDialog
            {
                XamlRoot = XamlRoot, Title = title, Content = content, PrimaryButtonText = confirm,
                CloseButtonText = T("取消", "Cancel", "キャンセル"), DefaultButton = ContentDialogButton.Close,
            };
            dialog.Closing += (_, args) => args.Cancel = busy;
            dialog.PrimaryButtonClick += async (_, args) =>
            {
                var deferral = args.GetDeferral();
                busy = true;
                dialog.IsPrimaryButtonEnabled = false;
                content.Text = busyText;
                try { message = await work(); }
                catch (Exception ex) { failure = ex; }
                finally
                {
                    busy = false;
                    deferral.Complete();
                }
            };
            await dialog.ShowAsync();
            if (failure is not null)
                throw failure;
            return message;
        }
        finally
        {
            App.StorageOperations.Release();
        }
    }

    private async Task RefreshCacheSizeAsync()
    {
        string root = App.DataRoot;
        int version = ++_cacheScanVersion;
        CacheSizeText.Text = T("正在计算缓存大小…", "Measuring cache…", "キャッシュサイズを計測中…");
        try
        {
            CacheScanResult result = await Task.Run(() => CacheCleaner.Scan(root));
            if (version == _cacheScanVersion && root == App.DataRoot)
            {
                string size = CacheCleaner.FormatBytes(result.TotalBytes);
                CacheSizeText.Text = T($"可清理：{size}", $"{size} can be cleared", $"{size} を消去できます");
            }
        }
        catch (Exception)
        {
            if (version == _cacheScanVersion && root == App.DataRoot)
                CacheSizeText.Text = T("无法计算缓存大小。", "Could not measure cache.", "キャッシュサイズを計測できませんでした。");
        }
    }

    private string T(string zh, string en, string ja) => Strings.T(Lang, zh, en, ja);

    internal void ApplyOnlineFeaturesState() => DisplayUpdateResult(App.LatestUpdateCheck);

    private void DisplayUpdateResult(UpdateCheckResult? result)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        bool enabled = App.Settings.OnlineFeaturesEnabled;
        AutoCheckUpdatesToggle.IsEnabled = enabled;
        _latestRelease = enabled ? result?.LatestRelease : null;
        InstallUpdateButton.Visibility = _latestRelease is not null && result!.UpdateAvailable ? Visibility.Visible : Visibility.Collapsed;
        OpenReleaseButton.Visibility = _latestRelease is not null ? Visibility.Visible : Visibility.Collapsed;
        ReleaseNotesPreview.Text = UpdateChecker.FormatReleaseNotes(_latestRelease?.Notes);
        ReleaseNotesPreview.Visibility = ReleaseNotesPreview.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;

        if (!enabled)
        {
            UpdateStatusText.Text = T("在线功能已关闭。", "Online features are disabled.", "オンライン機能は無効です。");
        }
        else if (result is null)
        {
            UpdateStatusText.Text = "";
        }
        else if (!UpdateChecker.IsValidCommitSha(result.CurrentCommit))
        {
            UpdateStatusText.Text = T("当前构建没有版本信息。", "Current build version metadata is unavailable.", "現在のビルドのバージョン情報がありません。");
        }
        else if (_latestRelease is not { } release)
        {
            UpdateStatusText.Text = T("最新版本没有 Windows x64 安装包。", "The latest release has no Windows x64 package.", "最新リリースには Windows x64 パッケージがありません。");
        }
        else if (result.UpdateAvailable)
        {
            UpdateStatusText.Text = T($"发现新版本：{release.TagName}", $"Update available: {release.TagName}", $"新しいバージョン: {release.TagName}");
        }
        else if (result.ComparisonSucceeded)
        {
            UpdateStatusText.Text = T("当前已是最新版本。", "You’re up to date.", "最新版です。");
        }
        else
        {
            UpdateStatusText.Text = T($"无法比较版本。最新发布：{release.TagName}", $"Could not compare versions. Latest release: {release.TagName}", $"バージョンを比較できません。最新リリース: {release.TagName}");
        }
    }

    private async void CheckUpdatesButton_Click(object sender, RoutedEventArgs e)
    {
        if (!App.Settings.OnlineFeaturesEnabled)
        {
            ApplyOnlineFeaturesState();
            return;
        }
        if (App.MainAppWindow is not { } window)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        CancellationToken ct = window.OnlineRequestsToken;
        CheckUpdatesButton.IsEnabled = false;
        UpdateStatusText.Text = Strings.T(lang, "正在检查 GitHub 发布…", "Checking GitHub releases…", "GitHub リリースを確認中…");
        try
        {
            await window.CheckForUpdatesAsync();
        }
        catch (Exception ex)
        {
            if (!ct.IsCancellationRequested)
                UpdateStatusText.Text = Strings.T(lang, $"检查更新失败：{ex.Message}", $"Update check failed: {ex.Message}", $"更新を確認できませんでした: {ex.Message}");
        }
        finally
        {
            CheckUpdatesButton.IsEnabled = true;
        }
    }

    private void OpenReleaseButton_Click(object sender, RoutedEventArgs e)
    {
        if (App.Settings.OnlineFeaturesEnabled && _latestRelease is { } release)
            EngineLauncher.OpenUrl(release.HtmlUrl);
    }

    private async void InstallUpdateButton_Click(object sender, RoutedEventArgs e)
    {
        if (App.Settings.OnlineFeaturesEnabled && _latestRelease is { } release && App.MainAppWindow is { } window)
            await window.ShowUpdateDialogAsync(release);
    }
}
