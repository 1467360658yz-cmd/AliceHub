using AliceHub.Core;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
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
    private int _reloadGeneration;

    public GameHubPage()
    {
        InitializeComponent();
        Loaded += GameHubPage_Loaded;
        Unloaded += GameHubPage_Unloaded;
    }

    private void DetailsViewport_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        DetailsContent.Width = Math.Min(e.NewSize.Width, DetailsContent.MaxWidth);
    }

    protected override void OnNavigatedTo(NavigationEventArgs e)
    {
        base.OnNavigatedTo(e);
        _titleKey = e.Parameter as string ?? string.Empty;
        if (IsLoaded)
            _ = ReloadAsync();
    }

    private void GameHubPage_Loaded(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.StateChanged -= RunningTracker_StateChanged;
        RunningGameTracker.Shared.StateChanged += RunningTracker_StateChanged;
        _ = ReloadAsync();
    }

    private void GameHubPage_Unloaded(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.StateChanged -= RunningTracker_StateChanged;
        Interlocked.Increment(ref _reloadGeneration);
    }

    private void RunningTracker_StateChanged(object? sender, RunningGameState state)
    {
        DispatcherQueue.TryEnqueue(() => RefreshRunningStateUi(state));
    }

    private void RefreshRunningStateUi(RunningGameState? runningState = null)
    {
        if (!IsLoaded || !ReferenceEquals(Frame?.Content, this))
            return;
        if (_item is null)
        {
            _ = ReloadAsync();
            return;
        }
        RunningGameState running = runningState ?? RunningGameTracker.Shared.GetState();
        UnifiedGameCatalog.UpdateRunningState([_item], running);
        RenderUi(Strings.ResolveLanguage(App.Settings.Language), running);
    }

    private void Reload() => _ = ReloadAsync();

    private async Task ReloadAsync()
    {
        int generation = Interlocked.Increment(ref _reloadGeneration);
        string titleKey = _titleKey;
        string dataRoot = App.DataRoot;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        RunningGameState running = RunningGameTracker.Shared.GetState();
        var settingsSnapshot = new AppSettings
        {
            FavoriteTitleKeys = [.. App.Settings.FavoriteTitleKeys],
            SelectedInstancesByTitle = new Dictionary<string, string>(
                App.Settings.SelectedInstancesByTitle,
                StringComparer.OrdinalIgnoreCase),
        };

        UnifiedLibraryItem? item;
        try
        {
            item = await Task.Run(() =>
            {
                List<GameEntry> scanned = GameLibrary.ScanGames(dataRoot);
                List<UnifiedLibraryItem> all = UnifiedGameCatalog.BuildAll(scanned, settingsSnapshot, lang, running);
                return all.FirstOrDefault(i => string.Equals(i.TitleKey, titleKey, StringComparison.OrdinalIgnoreCase));
            });
        }
        catch (Exception ex)
        {
            if (generation == Volatile.Read(ref _reloadGeneration))
                App.Logger.Log("ERROR", "GameHub", "Failed to reload game details.", ex);
            return;
        }

        if (generation != Volatile.Read(ref _reloadGeneration) || !IsLoaded ||
            !ReferenceEquals(Frame?.Content, this) ||
            !string.Equals(dataRoot, App.DataRoot, StringComparison.OrdinalIgnoreCase))
            return;

        _item = item;
        if (_item is null)
        {
            App.MainAppWindow?.NavigateToLibrary();
            return;
        }

        _activeInstance = _item.PrimaryInstance;
        RunningGameState latestRunning = RunningGameTracker.Shared.GetState();
        UnifiedGameCatalog.UpdateRunningState([_item], latestRunning);
        RenderUi(lang, latestRunning);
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
            StatusBadgeText.Text = Strings.T(lang, $"已安装 · {_item.Instances.Count} 个实例", $"Installed · {_item.Instances.Count} instances", $"インストール済み · {_item.Instances.Count} 件のインスタンス");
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
        if (_item.HasChinese && App.Settings.OnlineFeaturesEnabled)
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
            ?? Strings.T(lang, "可通过在线商店下载或导入本地文件夹。", "Download from Store or import a local folder.", "ストアからダウンロードするか、ローカルフォルダーをインポートしてください。");

        // F07: Actions
        ActionsHeader.Text = Strings.T(lang, "游戏操作", "Game Actions", "操作");
        OfficialStoreButtonLabel.Text = Strings.T(lang, "支持正版", "Support Official", "正規品を応援");
        ManageFilesHeader.Text = Strings.T(lang, "本地文件管理", "Local Files", "ローカルファイル");
        GameToolsHeader.Text = Strings.T(lang, "游戏工具", "Game Tools", "ゲームツール");
        bool installed = _activeInstance is not null;
        PrimaryActionsCard.Visibility = installed ? Visibility.Visible : Visibility.Collapsed;
        InstalledActionsPanel.Visibility = installed ? Visibility.Visible : Visibility.Collapsed;
        InstalledFileActionsPanel.Visibility = installed ? Visibility.Visible : Visibility.Collapsed;
        FileSettingsPanel.Visibility = installed ? Visibility.Visible : Visibility.Collapsed;
        FileSettingsPanel.Children.Clear();
        NotInstalledActionsPanel.Visibility = installed ? Visibility.Collapsed : Visibility.Visible;
        GameToolsCard.Visibility = installed ? Visibility.Visible : Visibility.Collapsed;
        ToolSettingsPanel.Children.Clear();

        GoToStoreButton.Content = Strings.T(lang, "前往在线商店安装", "Install from Store", "ストアからインストール");
        GoToImportButton.Content = Strings.T(lang, "导入本地文件夹", "Import Local Folder", "ローカルからインポート");

        if (_activeInstance is not null)
        {
            PlayOrReturnButton.Content = activeIsRunning
                ? Strings.T(lang, "返回游戏窗口", "Return to Game", "ゲームに戻る")
                : Strings.T(lang, "启动游戏", "Play", "起動");
            PlayOrReturnButton.IsEnabled = !anotherIsRunning;

            RuntimeControlsButton.Content = Strings.T(lang, "运行时控制", "Runtime Controls", "ランタイム制御");
            RuntimeControlsButton.Visibility = Visibility.Visible;

            StopGameButton.Content = Strings.T(lang, "结束运行", "Stop Game", "終了");
            StopGameButton.Visibility = activeIsRunning ? Visibility.Visible : Visibility.Collapsed;

            OpenFolderButton.Content = Strings.T(lang, "打开安装目录", "Open Folder", "フォルダを開く");
            UninstallButton.Content = _activeInstance.IsLinked
                ? Strings.T(lang, "移除链接", "Remove Link", "リンク解除")
                : Strings.T(lang, "卸载实例", "Uninstall", "アンインストール");
            UninstallButton.IsEnabled = !activeIsRunning;

            foreach (var (label, click) in GameSettingsActions.ForLocalFiles(_activeInstance, this, Reload))
            {
                var button = new Button { Content = label, Style = (Style)Application.Current.Resources["HubSecondaryButton"] };
                button.Click += click;
                FileSettingsPanel.Children.Add(button);
            }

            foreach (var (label, click) in GameSettingsActions.ForGameTools(_activeInstance, this, Reload))
            {
                var button = new Button { Content = label, Style = (Style)Application.Current.Resources["HubSecondaryButton"] };
                button.Click += click;
                ToolSettingsPanel.Children.Add(button);
            }

            if (activeIsRunning)
            {
                RunningHintText.Text = Strings.T(lang,
                    "游戏正在运行：已锁定卸载、克隆与启动项修改，可点击「返回游戏窗口」切回。",
                    "Game is running: uninstall, cloning, and boot-entry edits are locked. Click 'Return to Game' to focus.",
                    "ゲームの実行中はアンインストール、複製、起動エントリの変更はできません。「ゲームに戻る」でウィンドウに切り替えられます。");
                RunningHintText.Visibility = Visibility.Visible;
            }
            else if (anotherIsRunning)
            {
                RunningHintText.Text = Strings.T(lang,
                    $"当前已有另一游戏实例运行中（{running.InstanceId}），请先关闭后再启动此游戏。",
                    $"Another game instance ({running.InstanceId}) is running. Stop it before launching this game.",
                    $"別のインスタンス（{running.InstanceId}）が実行中です。このゲームを起動する前に終了してください。");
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
                "Each instance keeps isolated paths, save identity, and MOD state.",
                "インスタンスごとにパス、セーブ識別キー、MOD の状態が分かれています。");
            CloneInstanceButton.Content = Strings.T(lang, "新建克隆实例", "Clone Instance", "インスタンスを複製");
            CloneInstanceButton.IsEnabled = !activeIsRunning;

            var rows = _item.Instances.Select(inst =>
            {
                bool instRunning = running.IsRunning &&
                                   string.Equals(running.InstanceId, inst.InstanceId, StringComparison.OrdinalIgnoreCase);
                string sourceTag = inst.SourceKind switch
                {
                    GameSourceKind.Linked => Strings.T(lang, "链接", "Linked", "リンク"),
                    GameSourceKind.Cloned => Strings.T(lang, "克隆", "Cloned", "複製"),
                    GameSourceKind.Online => Strings.T(lang, "在线", "Online", "オンライン"),
                    _ => Strings.T(lang, "本地", "Local", "ローカル"),
                };
                string status = instRunning
                    ? Strings.T(lang, "运行中", "Running", "実行中")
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

        RenderUpscaling(lang);

        // F09: System 4 multi-AIN / INI launch entry selector
        if (_activeInstance is { Engine: GameEngine.System4 })
        {
            _bootEntries = System4BootEntryManager.ListEntries(_activeInstance.FolderPath);
            BootEntryCard.Visibility = _bootEntries.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            if (_bootEntries.Count > 0)
            {
                BootEntryHeader.Text = Strings.T(lang, "System 4 启动入口 (.ini / .ain)", "System 4 Launch Entry (.ini / .ain)", "System 4 の起動エントリ (.ini / .ain)");
                BootEntryHint.Text = Strings.T(lang,
                    "选择此实例启动时使用的 INI 或 AIN 脚本（持久化到 .alicehub-launch-entry）。",
                    "Choose the INI or AIN entry used when launching this instance (persisted to .alicehub-launch-entry).",
                    "このインスタンスの起動に使う INI または AIN を選択してください（.alicehub-launch-entry に保存されます）。");
                ResetBootEntryButton.Content = Strings.T(lang, "恢复默认", "Reset Default", "デフォルト");
                BootEntryCombo.IsEnabled = !activeIsRunning;
                ResetBootEntryButton.IsEnabled = !activeIsRunning;

                _suppressSelectionEvents = true;
                BootEntryCombo.Items.Clear();
                int selectedIdx = 0;
                for (int i = 0; i < _bootEntries.Count; i++)
                {
                    System4BootEntryOption opt = _bootEntries[i];
                    string suffix = opt.IsDefault ? Strings.T(lang, " [默认]", " [Default]", " [既定]") : string.Empty;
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
            DetailsHeader.Text = Strings.T(lang, "实例标识与路径", "Instance Identity & Paths", "インスタンスの識別情報とパス");
            InstanceIdText.Text = $"{App.T("实例 ID", "Instance ID", "インスタンス ID")}: {_activeInstance.InstanceId}";
            SaveIdentityText.Text = $"{App.T("存档识别键", "Save identity key", "セーブ識別キー")}: {_activeInstance.SaveIdentityKey}";
            string saveDir = SaveManagementService.ResolveSelectedDirectory(App.DataRoot, _activeInstance);
            SaveDirText.Text = $"{Strings.T(lang, "存档目录", "Save Directory", "セーブフォルダー")}: {saveDir}";
        }
        else
        {
            DetailsCard.Visibility = Visibility.Collapsed;
        }
    }

    private void RenderUpscaling(string lang)
    {
        if (_activeInstance is not { } game || !GameUpscalingSettings.IsSupported(game.Engine))
        {
            UpscalingButton.Visibility = Visibility.Collapsed;
            return;
        }

        UpscalingButton.Content = Strings.T(lang, "画面超分", "Upscaling", "アップスケーリング");
        UpscalingButton.Visibility = Visibility.Visible;
    }

    private async void UpscalingButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is not { } game || !GameUpscalingSettings.IsSupported(game.Engine))
            return;

        bool saved = await GameUpscalingDialog.ShowAsync(game, XamlRoot);
        if (saved)
            RenderUpscaling(Strings.ResolveLanguage(App.Settings.Language));
    }

    private void BackButton_Click(object sender, RoutedEventArgs e) =>
        App.MainAppWindow?.NavigateToLibrary();

    private void FavoriteButton_Click(object sender, RoutedEventArgs e)
    {
        if (_item is null)
            return;
        _item.IsFavorite = App.Settings.ToggleFavorite(_item.TitleKey);
        App.Settings.Save(App.DataRoot);
        RenderUi(Strings.ResolveLanguage(App.Settings.Language), RunningGameTracker.Shared.GetState());
    }

    private async void PlayOrReturnButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is null)
            return;
        GameEntry game = _activeInstance;
        PlayOrReturnButton.IsEnabled = false;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        try
        {
            GameLaunchOutcome outcome = await GameLaunchCoordinator.LaunchOrReturnAsync(game);
            string displayTitle = game.GetDisplayTitle(lang);
            string message = outcome.SyncError ?? (outcome.FocusedExisting
                ? Strings.T(lang,
                    $"已切换到 {displayTitle} (PID {outcome.RunningState.ProcessId})",
                    $"Switched to {displayTitle} (PID {outcome.RunningState.ProcessId})",
                    $"{displayTitle} に切り替えました (PID {outcome.RunningState.ProcessId})")
                : Strings.T(lang,
                    $"已启动 {displayTitle} (PID {outcome.RunningState.ProcessId})",
                    $"Launched {displayTitle} (PID {outcome.RunningState.ProcessId})",
                    $"{displayTitle} を起動しました (PID {outcome.RunningState.ProcessId})"));
            App.MainAppWindow?.ShowBanner(message, isError: outcome.SyncError is not null);
        }
        catch (System4GraphicsException ex)
        {
            App.Logger.Log("ERROR", "Engine", $"System 4 graphics initialization failed for {game.Title}", ex);
            App.MainAppWindow?.ShowBanner(ex.GetLocalizedMessage(lang), isError: true);
        }
        catch (Exception ex)
        {
            App.Logger.Log("ERROR", "Engine", $"Could not launch {game.Title}", ex);
            ShowError(ex, "无法启动或切换到游戏。", "Could not start or switch to the game.", "ゲームの起動または切り替えに失敗しました。");
        }
        finally
        {
            RefreshRunningStateUi();
        }
    }

    private void RuntimeControlsButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is null)
            return;
        GameLaunchCoordinator.OpenOrToggleRuntimeControls(_activeInstance);
    }

    private async void StopGameButton_Click(object sender, RoutedEventArgs e)
    {
        StopGameButton.IsEnabled = false;
        try
        {
            await RunningGameTracker.Shared.StopRunningAsync();
            RefreshRunningStateUi();
        }
        catch (Exception ex)
        {
            ShowError(ex, "无法结束游戏。", "Could not stop the game.", "ゲームを終了できませんでした。");
        }
        finally
        {
            if (IsLoaded)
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

    private async void OfficialStoreButton_Click(object sender, RoutedEventArgs e)
    {
        if (_item is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        IReadOnlyList<OfficialStoreLink> links = OfficialStoreCatalog.GetLinks(_item.CatalogDescriptor?.Id);

        var secondaryBrush = Application.Current.Resources.TryGetValue("TextFillColorSecondaryBrush", out object? brushObj)
            ? brushObj as Brush
            : null;
        var bodyStrongStyle = Application.Current.Resources.TryGetValue("BodyStrongTextBlockStyle", out object? bodyStrong)
            ? bodyStrong as Style
            : null;
        var captionStyle = Application.Current.Resources.TryGetValue("CaptionTextBlockStyle", out object? caption)
            ? caption as Style
            : null;

        var listPanel = new StackPanel { Spacing = 8 };
        var subtitle = new TextBlock
        {
            Text = Strings.T(
                lang,
                $"选择「{_item.DisplayTitle}」的官方正版购买页面：",
                $"Choose an official store page for \"{_item.DisplayTitle}\":",
                $"「{_item.DisplayTitle}」の公式ストアページを選択してください："),
            TextWrapping = TextWrapping.Wrap,
            Margin = new Thickness(0, 0, 0, 4),
        };
        if (captionStyle is not null)
            subtitle.Style = captionStyle;
        if (secondaryBrush is not null)
            subtitle.Foreground = secondaryBrush;
        else
            subtitle.Opacity = 0.72;
        listPanel.Children.Add(subtitle);

        ContentDialog? dialog = null;
        foreach (OfficialStoreLink link in links)
        {
            OfficialStoreLink current = link;
            var labelText = new TextBlock
            {
                Text = current.FormatLabel(lang),
                FontWeight = FontWeights.SemiBold,
                TextWrapping = TextWrapping.Wrap,
            };
            if (bodyStrongStyle is not null)
                labelText.Style = bodyStrongStyle;

            var hostText = new TextBlock
            {
                Text = current.Host,
                TextTrimming = TextTrimming.CharacterEllipsis,
            };
            if (captionStyle is not null)
                hostText.Style = captionStyle;
            if (secondaryBrush is not null)
                hostText.Foreground = secondaryBrush;
            else
                hostText.Opacity = 0.7;

            var textStack = new StackPanel { Spacing = 2 };
            textStack.Children.Add(labelText);
            textStack.Children.Add(hostText);

            var arrowIcon = new FontIcon
            {
                Glyph = "\uE8A7",
                FontSize = 14,
                VerticalAlignment = VerticalAlignment.Center,
            };
            if (secondaryBrush is not null)
                arrowIcon.Foreground = secondaryBrush;
            else
                arrowIcon.Opacity = 0.7;

            var rowGrid = new Grid { ColumnSpacing = 12 };
            rowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            rowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            rowGrid.Children.Add(textStack);
            Grid.SetColumn(arrowIcon, 1);
            rowGrid.Children.Add(arrowIcon);

            var storeButton = new Button
            {
                Content = rowGrid,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Padding = new Thickness(14, 10, 14, 10),
                CornerRadius = new CornerRadius(12),
            };
            storeButton.Click += (_, _) =>
            {
                try
                {
                    EngineLauncher.OpenUrl(current.Url);
                }
                catch (Exception ex)
                {
                    ShowError(ex, "无法打开商店链接。", "Could not open the store link.", "ストアリンクを開けませんでした。");
                }
                finally
                {
                    dialog?.Hide();
                }
            };
            listPanel.Children.Add(storeButton);
        }

        var scroll = new ScrollViewer
        {
            Content = listPanel,
            VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
            HorizontalScrollMode = ScrollMode.Disabled,
            HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled,
            MaxHeight = 420,
            MinWidth = 360,
        };

        dialog = new ContentDialog
        {
            Title = Strings.T(lang, "支持正版", "Support Official", "正規品を応援"),
            Content = scroll,
            CloseButtonText = Strings.T(lang, "关闭", "Close", "閉じる"),
            DefaultButton = ContentDialogButton.Close,
            XamlRoot = XamlRoot,
        };

        try
        {
            await dialog.ShowAsync();
        }
        catch (Exception ex)
        {
            ShowError(ex, "无法显示正版商店列表。", "Could not open the official stores dialog.", "公式ストア一覧を表示できませんでした。");
        }
    }

    private async void UninstallButton_Click(object sender, RoutedEventArgs e)
    {
        if (_activeInstance is not { } instance)
            return;
        string dataRoot = App.DataRoot;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string warning = instance.IsLinked
            ? Strings.T(lang,
                $"将仅移除「{instance.Id}」的目录链接，不会删除原始目标目录中的任何文件。",
                $"This removes only the link for '{instance.Id}'. Target files will NOT be touched.",
                $"「{instance.Id}」のリンクのみを解除します。リンク先のファイルは削除されません。")
            : Strings.T(lang,
                $"确定要卸载实例「{instance.Id}」吗？\n路径：{instance.FolderPath}",
                $"Uninstall instance '{instance.Id}'?\nPath: {instance.FolderPath}",
                $"インスタンス「{instance.Id}」をアンインストールしますか？\nパス：{instance.FolderPath}");

        var dialog = new ContentDialog
        {
            Title = Strings.T(lang, "确认卸载", "Confirm Uninstall", "アンインストールの確認"),
            Content = warning,
            PrimaryButtonText = Strings.T(lang, "确认", "Uninstall", "削除"),
            CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
            DefaultButton = ContentDialogButton.Close,
            XamlRoot = XamlRoot,
        };

        try
        {
            if (await dialog.ShowAsync() == ContentDialogResult.Primary)
                DispatcherQueue.TryEnqueue(DispatcherQueuePriority.Low, () => RemoveInstance(instance, dataRoot, lang));
        }
        catch (Exception ex)
        {
            ShowError(ex, "无法卸载或取消链接。", "Could not uninstall or unlink the instance.", "インスタンスをアンインストールまたはリンク解除できませんでした。");
        }
    }

    private void RemoveInstance(GameEntry instance, string dataRoot, string lang)
    {
        if (!IsLoaded || !ReferenceEquals(Frame?.Content, this) || !string.Equals(dataRoot, App.DataRoot, StringComparison.OrdinalIgnoreCase))
            return;

        try
        {
            if (instance.IsLinked)
                LinkedFolders.Unlink(dataRoot, instance.FolderPath);
            else
                GameLibrary.UninstallGame(instance, RunningGameTracker.Shared);
            App.Logger.Log("INFO", "GameHub", $"Removed instance {instance.InstanceId}; refreshing details.");
            App.MainAppWindow?.ShowBanner(Strings.T(lang, $"已卸载 {instance.Id}", $"Uninstalled {instance.Id}", $"{instance.Id} をアンインストールしました。"));
            Reload();
        }
        catch (Exception ex)
        {
            ShowError(ex, "无法卸载或取消链接。", "Could not uninstall or unlink the instance.", "インスタンスをアンインストールまたはリンク解除できませんでした。");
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
        _activeInstance = row.Entry;
        RenderUi(Strings.ResolveLanguage(App.Settings.Language), RunningGameTracker.Shared.GetState());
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
            Header = Strings.T(lang, "新实例目录名", "New Instance Folder Name", "新しいインスタンスのフォルダー名"),
            Text = suggested,
        };
        var copySavesCheck = new CheckBox
        {
            Content = Strings.T(lang, "同时复制存档（不勾选则从独立空存档开始）", "Copy saves (uncheck for isolated fresh saves)", "セーブをコピーする（オフの場合は独立した空のセーブから開始）"),
            IsChecked = false,
        };
        var stripModCheck = new CheckBox
        {
            Content = Strings.T(lang, "清理 MOD 状态标记（用于多 MOD 隔离）", "Clear MOD state markers (for isolated MOD setup)", "MOD の状態マーカーを消去する（MOD の状態を分離）"),
            IsChecked = true,
        };

        var panel = new StackPanel { Spacing = 10 };
        panel.Children.Add(nameBox);
        panel.Children.Add(copySavesCheck);
        panel.Children.Add(stripModCheck);

        var dialog = new ContentDialog
        {
            Title = Strings.T(lang, "新建独立实例", "Create Cloned Instance", "インスタンスの複製"),
            Content = panel,
            PrimaryButtonText = Strings.T(lang, "开始克隆", "Clone", "複製"),
            CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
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
                $"Created instance {Path.GetFileName(result.FolderPath)} ({result.FilesCopied} files)",
                $"{Path.GetFileName(result.FolderPath)} を作成しました（{result.FilesCopied} ファイル）。"));
            Reload();
        }
        catch (Exception ex)
        {
            ShowError(ex, "无法克隆实例。", "Could not clone the instance.", "インスタンスを複製できませんでした。");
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
            ShowError(ex, "无法保存启动入口。", "Could not save the launch entry.", "起動エントリを保存できませんでした。");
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
            ShowError(ex, "无法恢复默认启动入口。", "Could not restore the default launch entry.", "既定の起動エントリに戻せませんでした。");
        }
    }

    private static void ShowError(Exception error, string zh, string en, string ja)
    {
        App.Logger.Log("ERROR", "GameHub", en, error);
        App.MainAppWindow?.ShowBanner(App.T(zh, en, ja), isError: true);
    }
}
