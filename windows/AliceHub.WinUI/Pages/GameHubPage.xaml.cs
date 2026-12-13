using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Navigation;

namespace AliceHub.WinUI.Pages;

public sealed class InstanceRowViewModel
{
    public required GameEntry Entry { get; init; }
    public required string DisplayName { get; init; }
    public required string Subline { get; init; }
    public required string StatusLabel { get; init; }
}

public sealed partial class GameHubPage : Page
{
    private string _titleKey = string.Empty;
    private UnifiedLibraryItem? _item;
    private GameEntry? _activeInstance;
    private IReadOnlyList<System4BootEntryOption> _bootEntries = [];
    private bool _suppressSelectionEvents;

    public GameHubPage()
    {
        InitializeComponent();
        Loaded += GameHubPage_Loaded;
        Unloaded += GameHubPage_Unloaded;
    }

    protected override void OnNavigatedTo(NavigationEventArgs e)
    {
        base.OnNavigatedTo(e);
        _titleKey = e.Parameter as string ?? string.Empty;
        Reload();
    }

    private void GameHubPage_Loaded(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.StateChanged += RunningTracker_StateChanged;
        Reload();
    }

    private void GameHubPage_Unloaded(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.StateChanged -= RunningTracker_StateChanged;
    }

    private void RunningTracker_StateChanged(object? sender, RunningGameState state)
    {
        DispatcherQueue.TryEnqueue(Reload);
    }

    private void Reload()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        List<GameEntry> scanned = GameLibrary.ScanGames(App.DataRoot);
        RunningGameState running = RunningGameTracker.Shared.GetState();
        List<UnifiedLibraryItem> all = UnifiedGameCatalog.BuildAll(scanned, App.Settings, lang, running);

        _item = all.FirstOrDefault(i => string.Equals(i.TitleKey, _titleKey, StringComparison.OrdinalIgnoreCase));
        if (_item is null)
        {
            App.MainAppWindow?.NavigateToLibrary();
            return;
        }

        _activeInstance = _item.PrimaryInstance;
        RenderUi(lang, running);
    }

    private void RenderUi(string lang, RunningGameState running)
    {
        if (_item is null)
            return;

        BackButtonLabel.Text = Strings.T(lang, "游戏库", "Library", "ライブラリ");
        FavoriteGlyph.Glyph = _item.IsFavorite ? "\uE735" : "\uE734";
        FavoriteButtonLabel.Text = _item.IsFavorite
            ? Strings.T(lang, "已收藏", "Favorited", "お気に入り済み")
            : Strings.T(lang, "收藏", "Favorite", "お気に入り");

        HeroArtwork.DataContext = _item;
        GameTitleText.Text = _item.DisplayTitle;
        EngineBadgeText.Text = _item.EngineDisplayName;

        bool activeIsRunning = _activeInstance is not null &&
                               running.IsRunning &&
                               string.Equals(running.InstanceId, _activeInstance.InstanceId, StringComparison.OrdinalIgnoreCase);
        bool anotherIsRunning = running.IsRunning && !activeIsRunning;

        if (!_item.IsInstalled)
        {
            StatusBadgeText.Text = Strings.T(lang, "未安装", "Not Installed", "未インストール");
        }
        else if (activeIsRunning)
        {
            StatusBadgeText.Text = Strings.T(lang, $"运行中 (PID {running.ProcessId})", $"Running (PID {running.ProcessId})", $"実行中 (PID {running.ProcessId})");
        }
        else if (_item.Instances.Count > 1)
        {
            StatusBadgeText.Text = Strings.T(lang, $"已安装 · {_item.Instances.Count} 个实例", $"Installed · {_item.Instances.Count} instances");
        }
        else
        {
            StatusBadgeText.Text = Strings.T(lang, "已安装", "Installed", "インストール済み");
        }

        var metaParts = new List<string>();
        if (_item.Rating.HasValue)
            metaParts.Add($"★ {_item.Rating.Value:0.0}");
        if (!string.IsNullOrWhiteSpace(_item.ReleaseDate))
            metaParts.Add(_item.ReleaseDate);
        if (_item.HasChinese)
            metaParts.Add(Strings.T(lang, "含中文", "CN", "中文対応"));
        if (metaParts.Count > 0)
        {
            MetaBadgeText.Text = string.Join(" · ", metaParts);
            MetaBadge.Visibility = Visibility.Visible;
        }
        else
        {
            MetaBadge.Visibility = Visibility.Collapsed;
        }

        SubtitlePathText.Text = _activeInstance?.FolderPath
            ?? Strings.T(lang, "可通过在线商店下载或导入本地文件夹。", "Download from Store or import a local folder.");

        // F07: Actions
        ActionsHeader.Text = Strings.T(lang, "游戏操作", "Game Actions", "操作");
        InstalledActionsPanel.Visibility = _activeInstance is not null ? Visibility.Visible : Visibility.Collapsed;
        NotInstalledActionsPanel.Visibility = _activeInstance is null ? Visibility.Visible : Visibility.Collapsed;

        GoToStoreButton.Content = Strings.T(lang, "前往在线商店安装", "Install from Store", "ストアからインストール");
        GoToImportButton.Content = Strings.T(lang, "导入本地文件夹", "Import Local Folder", "ローカルからインポート");

        if (_activeInstance is not null)
        {
            PlayOrReturnButton.Content = activeIsRunning
                ? Strings.T(lang, "返回游戏窗口", "Return to Game", "ゲームに戻る")
                : Strings.T(lang, "启动游戏", "Play", "起動");
            PlayOrReturnButton.IsEnabled = !anotherIsRunning;

            StopGameButton.Content = Strings.T(lang, "结束运行", "Stop Game", "終了");
            StopGameButton.Visibility = activeIsRunning ? Visibility.Visible : Visibility.Collapsed;

            OpenFolderButton.Content = Strings.T(lang, "打开安装目录", "Open Folder", "フォルダを開く");
            UninstallButton.Content = _activeInstance.IsLinked
                ? Strings.T(lang, "移除链接", "Remove Link", "リンク解除")
                : Strings.T(lang, "卸载实例", "Uninstall", "アンインストール");
            UninstallButton.IsEnabled = !activeIsRunning;

            if (activeIsRunning)
            {
                RunningHintText.Text = Strings.T(lang,
                    "游戏正在运行：已锁定卸载、克隆与启动项修改，可点击「返回游戏窗口」切回。",
                    "Game is running: uninstall, cloning, and boot-entry edits are locked. Click 'Return to Game' to focus.");
                RunningHintText.Visibility = Visibility.Visible;
            }
            else if (anotherIsRunning)
            {
                RunningHintText.Text = Strings.T(lang,
                    $"当前已有另一游戏实例运行中（{running.InstanceId}），请先关闭后再启动此游戏。",
                    $"Another game instance ({running.InstanceId}) is running. Stop it before launching this game.");
                RunningHintText.Visibility = Visibility.Visible;
            }
            else
            {
                RunningHintText.Visibility = Visibility.Collapsed;
            }
        }
        else
        {
            RunningHintText.Visibility = Visibility.Collapsed;
        }

        // F08: Multi-instance management
        bool showInstances = _activeInstance is not null && (_item.SupportsMultiInstance || _item.Instances.Count > 1);
        InstancesCard.Visibility = showInstances ? Visibility.Visible : Visibility.Collapsed;
        if (showInstances)
        {
            InstancesHeader.Text = Strings.T(lang, "多实例管理", "Instances", "インスタンス管理");
            InstancesSubtitle.Text = Strings.T(lang,
                "每个实例拥有独立的路径、存档隔离键与 MOD 状态。",
                "Each instance keeps isolated paths, save identity, and MOD state.");
            CloneInstanceButton.Content = Strings.T(lang, "新建克隆实例", "Clone Instance", "インスタンスを複製");
            CloneInstanceButton.IsEnabled = !activeIsRunning;

            var rows = _item.Instances.Select(inst =>
            {
                bool instRunning = running.IsRunning &&
                                   string.Equals(running.InstanceId, inst.InstanceId, StringComparison.OrdinalIgnoreCase);
                string sourceTag = inst.SourceKind switch
                {
                    GameSourceKind.Linked => Strings.T(lang, "链接", "Linked"),
                    GameSourceKind.Cloned => Strings.T(lang, "克隆", "Cloned"),
                    GameSourceKind.Online => Strings.T(lang, "在线", "Online"),
                    _ => Strings.T(lang, "本地", "Local"),
                };
                string status = instRunning
                    ? Strings.T(lang, "运行中", "Running")
                    : (inst.HasInstalledMod ? $"{sourceTag} · {inst.ModSummary ?? "MOD"}" : sourceTag);

                return new InstanceRowViewModel
                {
                    Entry = inst,
                    DisplayName = inst.Id,
                    Subline = inst.FolderPath,
                    StatusLabel = status,
                };
            }).ToList();

            _suppressSelectionEvents = true;
            InstancesList.ItemsSource = rows;
            int activeIdx = rows.FindIndex(r =>
                _activeInstance is not null &&
                string.Equals(r.Entry.InstanceId, _activeInstance.InstanceId, StringComparison.OrdinalIgnoreCase));
            InstancesList.SelectedIndex = activeIdx >= 0 ? activeIdx : 0;
            _suppressSelectionEvents = false;
        }

        // F09: System 4 multi-AIN / INI launch entry selector
        if (_activeInstance is { Engine: GameEngine.System4 })
        {
            _bootEntries = System4BootEntryManager.ListEntries(_activeInstance.FolderPath);
            BootEntryCard.Visibility = _bootEntries.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            if (_bootEntries.Count > 0)
            {
                BootEntryHeader.Text = Strings.T(lang, "System 4 启动入口 (.ini / .ain)", "System 4 Launch Entry (.ini / .ain)");
                BootEntryHint.Text = Strings.T(lang,
                    "选择此实例启动时使用的 INI 或 AIN 脚本（持久化到 .alicehub-launch-entry）。",
                    "Choose the INI or AIN entry used when launching this instance (persisted to .alicehub-launch-entry).");
                ResetBootEntryButton.Content = Strings.T(lang, "恢复默认", "Reset Default", "デフォルト");
                BootEntryCombo.IsEnabled = !activeIsRunning;
                ResetBootEntryButton.IsEnabled = !activeIsRunning;

                _suppressSelectionEvents = true;
                BootEntryCombo.Items.Clear();
                int selectedIdx = 0;
                for (int i = 0; i < _bootEntries.Count; i++)
                {
                    System4BootEntryOption opt = _bootEntries[i];
                    string suffix = opt.IsDefault ? Strings.T(lang, " [默认]", " [Default]") : string.Empty;
                    BootEntryCombo.Items.Add(new ComboBoxItem
                    {
                        Tag = opt.FileName,
                        Content = opt.DisplayLabel + suffix,
                    });
                    if (opt.IsSelected)
                        selectedIdx = i;
                }
                if (BootEntryCombo.Items.Count > 0)
                    BootEntryCombo.SelectedIndex = selectedIdx;
                _suppressSelectionEvents = false;
            }
        }
        else
        {
            BootEntryCard.Visibility = Visibility.Collapsed;
        }

        // Instance Details Card
        if (_activeInstance is not null)
        {
            DetailsCard.Visibility = Visibility.Visible;
            DetailsHeader.Text = Strings.T(lang, "实例标识与路径", "Instance Identity & Paths");
            InstanceIdText.Text = $"InstanceId: {_activeInstance.InstanceId}";
            SaveIdentityText.Text = $"SaveIdentityKey: {_activeInstance.SaveIdentityKey}";
            SaveDirText.Text = $"{Strings.T(lang, "存档目录", "Save Directory")}: {_activeInstance.SaveDirectory}";
        }
        else
        {
            DetailsCard.Visibility = Visibility.Collapsed;
        }
    }

    private void BackButton_Click(object sender, RoutedEventArgs e) =>
        App.MainAppWindow?.NavigateToLibrary();

    private void FavoriteButton_Click(object sender, RoutedEventArgs e)
    {
        if (_item is null)
            return;
        App.Settings.ToggleFavorite(_item.TitleKey);
        App.Settings.Save(App.DataRoot);
        Reload();
    }

    private void PlayOrReturnButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is null)
            return;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        try
        {
            RunningGameState state = RunningGameTracker.Shared.LaunchOrFocus(
                _activeInstance,
                App.Settings,
                App.DataRoot);
            App.MainAppWindow?.ShowBanner(
                Strings.T(lang,
                    $"已启动 / 切换到 {_activeInstance.Title} (PID {state.ProcessId})",
                    $"Running {_activeInstance.Title} (PID {state.ProcessId})"));
            Reload();
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
    }

    private async void StopGameButton_Click(object sender, RoutedEventArgs e)
    {
        StopGameButton.IsEnabled = false;
        try
        {
            await RunningGameTracker.Shared.StopRunningAsync();
            Reload();
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            StopGameButton.IsEnabled = true;
        }
    }

    private void OpenFolderButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is not null)
            EngineLauncher.OpenInExplorer(_activeInstance.FolderPath);
    }

    private void GoToStoreButton_Click(object sender, RoutedEventArgs e) =>
        App.MainAppWindow?.NavigateToStore();

    private void GoToImportButton_Click(object sender, RoutedEventArgs e) =>
        App.MainAppWindow?.NavigateToImport();

    private async void UninstallButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is null)
            return;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string warning = _activeInstance.IsLinked
            ? Strings.T(lang,
                $"将仅移除「{_activeInstance.Id}」的目录链接，不会删除原始目标目录中的任何文件。",
                $"This removes only the link for '{_activeInstance.Id}'. Target files will NOT be touched.")
            : Strings.T(lang,
                $"确定要卸载实例「{_activeInstance.Id}」吗？\n路径：{_activeInstance.FolderPath}",
                $"Uninstall instance '{_activeInstance.Id}'?\nPath: {_activeInstance.FolderPath}");

        var dialog = new ContentDialog
        {
            Title = Strings.T(lang, "确认卸载", "Confirm Uninstall", "アンインストールの確認"),
            Content = warning,
            PrimaryButtonText = Strings.T(lang, "确认", "Uninstall", "削除"),
            CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
            DefaultButton = ContentDialogButton.Close,
            XamlRoot = XamlRoot,
        };

        if (await dialog.ShowAsync() != ContentDialogResult.Primary)
            return;

        try
        {
            GameLibrary.UninstallGame(_activeInstance, RunningGameTracker.Shared);
            App.MainAppWindow?.ShowBanner(Strings.T(lang, $"已卸载 {_activeInstance.Id}", $"Uninstalled {_activeInstance.Id}"));
            Reload();
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
    }

    private void InstancesList_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressSelectionEvents || _item is null)
            return;
        if (InstancesList.SelectedItem is not InstanceRowViewModel row)
            return;

        App.Settings.SetSelectedInstanceId(_item.TitleKey, row.Entry.InstanceId);
        App.Settings.Save(App.DataRoot);
        Reload();
    }

    private async void CloneInstanceButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is null || _item is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string gamesDir = PortablePaths.GetGamesDirectory(App.DataRoot);
        string baseName = _item.CatalogDescriptor?.DefaultDirName ?? _activeInstance.Id;
        string suggested = GameInstanceManager.NextCloneDirectoryName(gamesDir, baseName);

        var nameBox = new TextBox
        {
            Header = Strings.T(lang, "新实例目录名", "New Instance Folder Name"),
            Text = suggested,
        };
        var copySavesCheck = new CheckBox
        {
            Content = Strings.T(lang, "同时复制存档（不勾选则从独立空存档开始）", "Copy saves (uncheck for isolated fresh saves)"),
            IsChecked = false,
        };
        var stripModCheck = new CheckBox
        {
            Content = Strings.T(lang, "清理 MOD 状态标记（用于多 MOD 隔离）", "Clear MOD state markers (for isolated MOD setup)"),
            IsChecked = true,
        };

        var panel = new StackPanel { Spacing = 10 };
        panel.Children.Add(nameBox);
        panel.Children.Add(copySavesCheck);
        panel.Children.Add(stripModCheck);

        var dialog = new ContentDialog
        {
            Title = Strings.T(lang, "新建独立实例", "Create Cloned Instance"),
            Content = panel,
            PrimaryButtonText = Strings.T(lang, "开始克隆", "Clone"),
            CloseButtonText = Strings.T(lang, "取消", "Cancel"),
            DefaultButton = ContentDialogButton.Primary,
            XamlRoot = XamlRoot,
        };

        if (await dialog.ShowAsync() != ContentDialogResult.Primary)
            return;

        CloneInstanceButton.IsEnabled = false;
        CloneProgressBar.Value = 0;
        CloneProgressBar.Visibility = Visibility.Visible;
        try
        {
            var progress = new Progress<double>(p =>
            {
                DispatcherQueue.TryEnqueue(() => CloneProgressBar.Value = p * 100.0);
            });
            CloneInstanceResult result = await GameInstanceManager.CloneInstanceAsync(
                _activeInstance,
                App.DataRoot,
                new CloneInstanceOptions(
                    CustomFolderName: nameBox.Text?.Trim(),
                    CopySaves: copySavesCheck.IsChecked == true,
                    StripModMarkers: stripModCheck.IsChecked != false),
                progress,
                RunningGameTracker.Shared);

            App.Settings.SetSelectedInstanceId(_item.TitleKey, result.InstanceId);
            App.Settings.Save(App.DataRoot);
            App.MainAppWindow?.ShowBanner(Strings.T(lang,
                $"已创建实例 {Path.GetFileName(result.FolderPath)}（共 {result.FilesCopied} 个文件）",
                $"Created instance {Path.GetFileName(result.FolderPath)} ({result.FilesCopied} files)"));
            Reload();
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            CloneProgressBar.Visibility = Visibility.Collapsed;
            CloneInstanceButton.IsEnabled = true;
        }
    }

    private void BootEntryCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressSelectionEvents || _activeInstance is null)
            return;
        if (BootEntryCombo.SelectedItem is not ComboBoxItem { Tag: string fileName })
            return;

        try
        {
            System4BootEntryManager.SetSelectedEntry(_activeInstance, fileName, RunningGameTracker.Shared);
            Reload();
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
            Reload();
        }
    }

    private void ResetBootEntryButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is null)
            return;
        try
        {
            System4BootEntryManager.SetSelectedEntry(_activeInstance, null, RunningGameTracker.Shared);
            Reload();
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
    }
}
