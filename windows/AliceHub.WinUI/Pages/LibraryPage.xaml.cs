using System.ComponentModel;
using AliceHub.Core;
using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.System;

namespace AliceHub.WinUI.Pages;

public sealed class LibraryCardViewModel : INotifyPropertyChanged
{
    private string _primaryBadgeText = string.Empty;

    public event PropertyChangedEventHandler? PropertyChanged;

    public required UnifiedLibraryItem Item { get; init; }
    public required string Title { get; init; }
    public required string PrimaryBadgeText
    {
        get => _primaryBadgeText;
        set
        {
            if (string.Equals(_primaryBadgeText, value, StringComparison.Ordinal))
                return;
            _primaryBadgeText = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(PrimaryBadgeText)));
        }
    }
    public string SecondaryBadgeText { get; init; } = string.Empty;
    public Visibility SecondaryBadgeVisibility =>
        string.IsNullOrWhiteSpace(SecondaryBadgeText) ? Visibility.Collapsed : Visibility.Visible;
    public string FavoriteGlyph => Item.IsFavorite ? "\uE735" : "\uE734";
    public string FavoriteActionLabel => Item.IsFavorite
        ? App.T("取消收藏", "Remove from Favorites", "お気に入りから削除")
        : App.T("添加收藏", "Add to Favorites", "お気に入りに追加");
    public string GameActionsLabel => App.T("游戏操作", "Game actions", "ゲーム操作");
    public string? OnlineInstallText => Item.PrimaryInstance?.OnlineInstall?.DisplayText;
    public Visibility OnlineInstallVisibility => OnlineInstallText is null ? Visibility.Collapsed : Visibility.Visible;
    public string TooltipText => Item.PrimaryInstance?.FolderPath ?? Item.DisplayTitle;
}

public sealed partial class LibraryPage : Page
{
    private List<UnifiedLibraryItem> _allItems = [];
    private List<LibraryCardViewModel> _visibleCards = [];
    private LibraryCategoryFilter _activeCategory;
    private GameSortMode _sortMode;
    private bool _suppressSortEvent = true;
    private int _loadGeneration;
    private readonly Microsoft.UI.Dispatching.DispatcherQueueTimer _searchDebounceTimer;

    public LibraryPage()
    {
        InitializeComponent();
        CategoryScrollViewer.AddHandler(PointerWheelChangedEvent,
            new PointerEventHandler(CategoryScrollViewer_PointerWheelChanged), true);
        _searchDebounceTimer = DispatcherQueue.CreateTimer();
        _searchDebounceTimer.Interval = TimeSpan.FromMilliseconds(120);
        _searchDebounceTimer.IsRepeating = false;
        _searchDebounceTimer.Tick += (_, _) => ApplyFilter();
        _activeCategory = UnifiedGameCatalog.ParseCategory(App.Settings.DefaultHomeCategory);
        _sortMode = UnifiedGameCatalog.ParseSortMode(App.Settings.LibrarySortMode);
        SelectSortCombo(_sortMode);
        _suppressSortEvent = false;
        Loaded += LibraryPage_Loaded;
        Unloaded += LibraryPage_Unloaded;
        ApplyLocalization();
    }

    private void LibraryPage_Loaded(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.StateChanged -= RunningTracker_StateChanged;
        RunningGameTracker.Shared.StateChanged += RunningTracker_StateChanged;
        ApplyLocalization();
        LoadGames();
    }

    private void LibraryPage_Unloaded(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.StateChanged -= RunningTracker_StateChanged;
        _searchDebounceTimer.Stop();
        _loadGeneration++;
    }

    private void RunningTracker_StateChanged(object? sender, RunningGameState state)
    {
        DispatcherQueue.TryEnqueue(() => ApplyRunningState(state));
    }

    private void ApplyRunningState(RunningGameState running)
    {
        if (!IsLoaded)
            return;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        if (_allItems.Count > 0)
            UnifiedGameCatalog.UpdateRunningState(_allItems, running);
        UpdateRunningBanner(lang, running);
        foreach (LibraryCardViewModel card in _visibleCards)
            card.PrimaryBadgeText = ComputePrimaryBadgeText(card.Item, lang);
    }

    private void SelectSortCombo(GameSortMode mode)
    {
        string tag = UnifiedGameCatalog.SerializeSortMode(mode);
        foreach (object item in SortModeCombo.Items)
        {
            if (item is ComboBoxItem cbi && string.Equals(cbi.Tag as string, tag, StringComparison.OrdinalIgnoreCase))
            {
                SortModeCombo.SelectedItem = cbi;
                return;
            }
        }
        SortModeCombo.SelectedIndex = 0;
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "游戏库", "Library", "ライブラリ");
        RefreshButton.Content = Strings.T(lang, "刷新", "Refresh", "更新");
        SearchBox.PlaceholderText = Strings.T(lang, "搜索游戏...", "Search games...", "ゲームを検索...");
        ReturnToRunningButton.Content = Strings.T(lang, "返回游戏", "Return to Game", "ゲームに戻る");
        StopRunningButton.Content = Strings.T(lang, "结束运行", "Stop", "終了");

        string[] sortLabels =
        [
            Strings.T(lang, "官方目录顺序", "Catalog Order", "カタログ順"),
            Strings.T(lang, "名称排序 (A-Z)", "Name (A-Z)", "名前順 (A-Z)"),
            Strings.T(lang, "VNDB 评分", "VNDB Rating", "VNDB 評価順"),
            Strings.T(lang, "发售日：最新", "Release: Newest", "発売日：新しい順"),
            Strings.T(lang, "发售日：最早", "Release: Oldest", "発売日：古い順"),
        ];
        for (int i = 0; i < SortModeCombo.Items.Count && i < sortLabels.Length; i++)
        {
            if (SortModeCombo.Items[i] is ComboBoxItem cbi)
                cbi.Content = sortLabels[i];
        }
    }

    internal void LoadGames() => _ = LoadGamesAsync();

    private async Task LoadGamesAsync()
    {
        int generation = ++_loadGeneration;
        string dataRoot = App.DataRoot;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        List<GameEntry> scanned;
        try
        {
            scanned = await Task.Run(() => GameLibrary.ScanGames(dataRoot));
        }
        catch (Exception ex)
        {
            App.Logger.Log("ERROR", "Library", "Failed to scan games.", ex);
            return;
        }

        if (generation != _loadGeneration || !IsLoaded ||
            !string.Equals(dataRoot, App.DataRoot, StringComparison.OrdinalIgnoreCase))
            return;

        RunningGameState running = RunningGameTracker.Shared.GetState();
        _allItems = UnifiedGameCatalog.BuildAll(scanned, App.Settings, lang, running);

        UpdateRunningBanner(lang, running);
        UpdateCategoryButtons(lang);
        ApplyFilter();
    }

    private void UpdateRunningBanner(string lang, RunningGameState running)
    {
        if (!running.IsRunning)
        {
            RunningBanner.Visibility = Visibility.Collapsed;
            return;
        }

        UnifiedLibraryItem? match = _allItems.FirstOrDefault(i =>
            string.Equals(i.TitleKey, running.TitleKey, StringComparison.OrdinalIgnoreCase) ||
            i.Instances.Any(inst => string.Equals(inst.InstanceId, running.InstanceId, StringComparison.OrdinalIgnoreCase)));
        string name = match?.DisplayTitle ?? running.InstanceId ?? App.T("游戏", "Game", "ゲーム");
        RunningBannerText.Text = Strings.T(lang,
            $"正在运行：{name} (PID {running.ProcessId})",
            $"Running: {name} (PID {running.ProcessId})",
            $"実行中：{name} (PID {running.ProcessId})");
        RunningBanner.Visibility = Visibility.Visible;
    }

    private void UpdateCategoryButtons(string lang)
    {
        LibraryCategoryCounts counts = UnifiedGameCatalog.ComputeCounts(_allItems);
        CatAllButton.Content = $"{Strings.T(lang, "全部", "All", "すべて")} ({counts.All})";
        CatFavoritesButton.Content = $"{Strings.T(lang, "收藏", "Favorites", "お気に入り")} ({counts.Favorites})";
        CatInstalledButton.Content = $"{Strings.T(lang, "已安装", "Installed", "インストール済み")} ({counts.Installed})";
        CatSystem4Button.Content = $"System 4 ({counts.System4})";
        CatSystem35Button.Content = $"System 3.5 ({counts.System35})";
        CatSystem3Button.Content = $"System 1–3 ({counts.System3})";

        var chipBrush = Application.Current.Resources.TryGetValue("HubChipBrush", out object? chip) ? chip as Brush : null;
        var primaryBrush = Application.Current.Resources.TryGetValue("HubPrimaryBrush", out object? prim) ? prim as Brush : null;

        (Button Btn, LibraryCategoryFilter Filter)[] buttons =
        [
            (CatAllButton, LibraryCategoryFilter.All),
            (CatFavoritesButton, LibraryCategoryFilter.Favorites),
            (CatInstalledButton, LibraryCategoryFilter.Installed),
            (CatSystem4Button, LibraryCategoryFilter.System4),
            (CatSystem35Button, LibraryCategoryFilter.System35),
            (CatSystem3Button, LibraryCategoryFilter.System3),
        ];

        foreach ((Button btn, LibraryCategoryFilter filter) in buttons)
        {
            bool active = _activeCategory == filter;
            if (active && chipBrush is not null)
                btn.Background = chipBrush;
            else
                btn.ClearValue(Button.BackgroundProperty);

            if (active && primaryBrush is not null)
                btn.Foreground = primaryBrush;
            else
                btn.ClearValue(Button.ForegroundProperty);
        }
    }

    private void ApplyFilter()
    {
        _searchDebounceTimer.Stop();
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string query = SearchBox.Text?.Trim() ?? string.Empty;
        List<UnifiedLibraryItem> filtered = UnifiedGameCatalog.FilterAndSort(
            _allItems,
            _activeCategory,
            _sortMode,
            query,
            pinInstalledFirstInCatalogMode: _activeCategory == LibraryCategoryFilter.All);

        var cards = filtered.Select(item => BuildCardViewModel(item, lang)).ToList();
        _visibleCards = cards;
        GamesList.ItemsSource = cards;

        bool isEmpty = cards.Count == 0;
        EmptyState.Visibility = isEmpty ? Visibility.Visible : Visibility.Collapsed;
        GamesList.Visibility = isEmpty ? Visibility.Collapsed : Visibility.Visible;

        if (isEmpty)
        {
            EmptyTitle.Text = _activeCategory == LibraryCategoryFilter.Favorites
                ? Strings.T(lang, "暂无收藏游戏", "No favorite games yet", "お気に入りのゲームはまだありません")
                : Strings.T(lang, "暂无匹配游戏", "No matching games", "ゲームがありません");
            EmptySubtitle.Text = _activeCategory == LibraryCategoryFilter.Installed
                ? Strings.T(lang,
                    "请前往「导入游戏」或「在线商店」安装游戏，或将游戏放入 AliceHub-data\\games 目录。",
                    "Use Import or Store to install games, or place them in AliceHub-data\\games.",
                    "インポートまたはストアからゲームを追加するか、AliceHub-data\\games に配置してください。")
                : Strings.T(lang,
                    "请尝试切换分类或清空搜索关键词。",
                    "Try switching categories or clearing your search query.",
                    "カテゴリを切り替えるか、検索語を消してみてください。");
        }
    }

    private static string ComputePrimaryBadgeText(UnifiedLibraryItem item, string lang) =>
        item.IsRunning
            ? Strings.T(lang, "运行中", "Running", "実行中")
            : item.IsInstalled
                ? (item.Instances.Count > 1
                    ? $"{item.EngineDisplayName} · ×{item.Instances.Count}"
                    : (item.PrimaryInstance?.IsLinked == true
                        ? $"{item.EngineDisplayName} · {Strings.T(lang, "链接", "Linked", "リンク済み")}"
                        : item.EngineDisplayName))
                : $"{item.EngineDisplayName} · {Strings.T(lang, "未安装", "Online", "オンライン")}";

    private static LibraryCardViewModel BuildCardViewModel(UnifiedLibraryItem item, string lang)
    {
        string primary = ComputePrimaryBadgeText(item, lang);

        string secondary = item.Rating.HasValue
            ? $"★ {item.Rating.Value:0.0}"
            : (item.IsUnknownGame ? Strings.T(lang, "未知/自定义", "Custom", "カスタム") : string.Empty);

        return new LibraryCardViewModel
        {
            Item = item,
            Title = item.DisplayTitle,
            PrimaryBadgeText = primary,
            SecondaryBadgeText = secondary,
        };
    }

    private void RefreshButton_Click(object sender, RoutedEventArgs e) => LoadGames();

    private void GameBadge_DataContextChanged(FrameworkElement sender, DataContextChangedEventArgs e)
    {
        if (sender is TextBlock badge)
            badge.Text = (e.NewValue as GameEntry)?.GetBadgeText(App.Language) ?? "";
    }

    private void SearchBox_TextChanged(object sender, TextChangedEventArgs e)
    {
        if (string.IsNullOrEmpty(SearchBox.Text))
        {
            _searchDebounceTimer.Stop();
            ApplyFilter();
            return;
        }
        _searchDebounceTimer.Stop();
        _searchDebounceTimer.Start();
    }

    private void SearchBox_KeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key == VirtualKey.Escape && !string.IsNullOrEmpty(SearchBox.Text))
        {
            SearchBox.Text = string.Empty;
            e.Handled = true;
        }
    }

    private void CategoryButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string tag })
            return;
        _activeCategory = UnifiedGameCatalog.ParseCategory(tag);
        UpdateCategoryButtons(Strings.ResolveLanguage(App.Settings.Language));
        ApplyFilter();
    }

    private void CategoryScrollViewer_PointerWheelChanged(object sender, PointerRoutedEventArgs e)
    {
        var properties = e.GetCurrentPoint(CategoryScrollViewer).Properties;
        if (properties.IsHorizontalMouseWheel || CategoryScrollViewer.ScrollableWidth <= 0)
            return;

        double offset = CategoryScrollViewer.HorizontalOffset - properties.MouseWheelDelta;
        CategoryScrollViewer.ChangeView(Math.Clamp(offset, 0, CategoryScrollViewer.ScrollableWidth), null, null, true);
        e.Handled = true;
    }

    private void SortModeCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressSortEvent)
            return;
        string? tag = (SortModeCombo.SelectedItem as ComboBoxItem)?.Tag as string;
        _sortMode = UnifiedGameCatalog.ParseSortMode(tag);
        App.Settings.LibrarySortMode = UnifiedGameCatalog.SerializeSortMode(_sortMode);
        App.Settings.Save(App.DataRoot);
        ApplyFilter();
    }
    private void GameCards_SizeChanged(object sender, SizeChangedEventArgs e) =>
        GameCardLayout.Resize(GamesList, e.NewSize.Width);

    private void GamesList_ItemClick(object sender, ItemClickEventArgs e)
    {
        if (e.ClickedItem is LibraryCardViewModel card)
            App.MainAppWindow?.OpenGameHub(card.Item.TitleKey);
    }

    private void FavoriteToggleButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: LibraryCardViewModel card })
            return;
        string titleKey = card.Item.TitleKey;
        bool isFavorite = App.Settings.ToggleFavorite(titleKey);
        App.Settings.Save(App.DataRoot);
        foreach (UnifiedLibraryItem item in _allItems)
        {
            if (string.Equals(item.TitleKey, titleKey, StringComparison.OrdinalIgnoreCase))
                item.IsFavorite = isFavorite;
        }
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        UpdateCategoryButtons(lang);
        ApplyFilter();
    }

    private void ReturnToRunningButton_Click(object sender, RoutedEventArgs e)
    {
        RunningGameTracker.Shared.TryFocusRunningWindow();
    }

    private async void StopRunningButton_Click(object sender, RoutedEventArgs e)
    {
        StopRunningButton.IsEnabled = false;
        try
        {
            await RunningGameTracker.Shared.StopRunningAsync();
            ApplyRunningState(RunningGameTracker.Shared.GetState());
        }
        finally
        {
            StopRunningButton.IsEnabled = true;
        }
    }

    private void GameActionsButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { DataContext: LibraryCardViewModel card } button)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var flyout = new MenuFlyout();
        AddItem(Strings.T(lang, "游戏详情与实例", "Manage & Instances", "詳細・インスタンス"), DetailsMenuItem_Click);
        AddItem(
            card.Item.IsRunning
                ? Strings.T(lang, "返回游戏窗口", "Return to Game", "ゲームに戻る")
                : Strings.T(lang, "启动", "Play", "起動"),
            PlayButton_Click,
            enabled: card.Item.IsInstalled);
        AddItem(Strings.T(lang, "运行时控制", "Runtime Controls", "ランタイム制御"), RuntimeControlsButton_Click, enabled: card.Item.IsInstalled);
        AddItem(Strings.T(lang, "打开目录", "Folder", "フォルダ"), OpenFolderButton_Click, enabled: card.Item.IsInstalled);
        AddItem(Strings.T(lang, "卸载 / 删除", "Uninstall", "削除"), DeleteButton_Click, enabled: card.Item.IsInstalled && !card.Item.IsRunning);

        if (card.Item.PrimaryInstance is GameEntry game)
        {
            foreach (var (label, click) in GameSettingsActions.ForInstance(game, this, LoadGames))
                AddItem(label, click);
        }

        flyout.ShowAt(button);

        void AddItem(string text, RoutedEventHandler click, bool enabled = true)
        {
            var item = new MenuFlyoutItem { Text = text, Tag = card, IsEnabled = enabled };
            item.Click += click;
            flyout.Items.Add(item);
        }
    }

    private void DetailsMenuItem_Click(object sender, RoutedEventArgs e)
    {
        if (sender is MenuFlyoutItem { Tag: LibraryCardViewModel card })
            App.MainAppWindow?.OpenGameHub(card.Item.TitleKey);
    }

    private async void PlayButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuFlyoutItem { Tag: LibraryCardViewModel card } item || card.Item.PrimaryInstance is null)
            return;
        GameEntry game = card.Item.PrimaryInstance;
        item.IsEnabled = false;
        try
        {
            GameLaunchOutcome outcome = await GameLaunchCoordinator.LaunchOrReturnAsync(game);
            string title = $"{card.Title} ({game.EngineDisplayName})";
            string message = outcome.SyncError ?? (outcome.FocusedExisting
                ? App.T($"已切换到 {title}。", $"Switched to {title}.", $"{title} に切り替えました。")
                : App.T($"已启动 {title}。", $"Launched {title}.", $"{title} を起動しました。"));
            App.MainAppWindow?.ShowBanner(message, isError: outcome.SyncError is not null);
            ApplyRunningState(RunningGameTracker.Shared.GetState());
        }
        catch (System4GraphicsException ex)
        {
            App.Logger.Log("ERROR", "Engine", $"System 4 graphics initialization failed for {game.Title}", ex);
            App.MainAppWindow?.ShowBanner(ex.GetLocalizedMessage(Strings.ResolveLanguage(App.Settings.Language)), isError: true);
        }
        catch (Exception ex)
        {
            App.Logger.Log("ERROR", "Engine", $"Could not launch {game.Title}", ex);
            System.Diagnostics.Trace.TraceError(ex.ToString());
            string displayTitle = game.GetDisplayTitle(Strings.ResolveLanguage(App.Settings.Language));
            App.MainAppWindow?.ShowBanner(App.T($"无法启动《{displayTitle}》。请检查引擎和游戏文件。",
                $"Could not launch {displayTitle}. Check the engine and game files.",
                $"「{displayTitle}」を起動できませんでした。エンジンとゲームのファイルを確認してください。"), isError: true);
        }
        finally { item.IsEnabled = true; }
    }

    private void RuntimeControlsButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuFlyoutItem { Tag: LibraryCardViewModel card } || card.Item.PrimaryInstance is null)
            return;
        GameLaunchCoordinator.OpenOrToggleRuntimeControls(card.Item.PrimaryInstance);
    }
    private void OpenFolderButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is MenuFlyoutItem { Tag: LibraryCardViewModel card } && card.Item.PrimaryInstance is not null)
            EngineLauncher.OpenInExplorer(card.Item.PrimaryInstance.FolderPath);
    }

    private async void DeleteButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuFlyoutItem { Tag: LibraryCardViewModel card } || card.Item.PrimaryInstance is null)
            return;
        GameEntry game = card.Item.PrimaryInstance;

        string dataRoot = App.DataRoot;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string displayTitle = game.GetDisplayTitle(lang);
        string warning = game.IsLinked
            ? Strings.T(lang,
                $"将仅移除「{displayTitle}」的目录链接，不会删除原始目标目录中的任何文件。",
                $"This removes only the link for '{displayTitle}'. Target files will NOT be touched.",
                $"「{displayTitle}」のリンクのみ削除します。リンク先のファイルは変更されません。")
            : Strings.T(lang,
                $"确定要删除游戏目录「{displayTitle}」吗？",
                $"Delete '{displayTitle}' from the library?", $"「{displayTitle}」をライブラリから削除しますか？");

        var dialog = new ContentDialog
        {
            Title = Strings.T(lang, "确认删除", "Confirm Delete", "削除の確認"),
            Content = warning,
            PrimaryButtonText = Strings.T(lang, "删除", "Delete", "削除"),
            CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
            DefaultButton = ContentDialogButton.Close,
            XamlRoot = XamlRoot,
        };

        try
        {
            if (await dialog.ShowAsync() == ContentDialogResult.Primary)
                DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () => RemoveGame(game, dataRoot));
        }
        catch (Exception ex)
        {
            ShowRemoveError(game, ex);
        }
    }

    private void RemoveGame(GameEntry game, string dataRoot)
    {
        if (!IsLoaded || !ReferenceEquals(Frame?.Content, this) || !string.Equals(dataRoot, App.DataRoot, StringComparison.OrdinalIgnoreCase))
            return;

        try
        {
            string displayTitle = game.GetDisplayTitle(App.Language);
            if (game.IsLinked)
                LinkedFolders.Unlink(dataRoot, game.FolderPath);
            else
                GameLibrary.UninstallGame(game, RunningGameTracker.Shared);
            App.Logger.Log("INFO", "Library", $"Removed instance {game.InstanceId}; refreshing library.");
            LoadGames();
            App.MainAppWindow?.ShowBanner(App.T($"已移除 {displayTitle}。", $"Removed {displayTitle}.", $"{displayTitle} を削除しました。"));
        }
        catch (Exception ex)
        {
            ShowRemoveError(game, ex);
        }
    }

    private static void ShowRemoveError(GameEntry game, Exception error)
    {
        string displayTitle = game.GetDisplayTitle(App.Language);
        App.Logger.Log("ERROR", "Library", $"Could not remove {game.InstanceId}.", error);
        App.MainAppWindow?.ShowBanner(App.T($"无法移除《{displayTitle}》。", $"Could not remove {displayTitle}.",
            $"「{displayTitle}」を削除できませんでした。"), isError: true);
    }
}
