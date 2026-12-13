using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.System;

namespace AliceHub.WinUI.Pages;

public sealed partial class LibraryPage : Page
{
    private List<GameEntry> _allGames = [];

    public LibraryPage()
    {
        InitializeComponent();
        ApplyLocalization();
        LoadGames();
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        HeaderTitle.Text = Strings.T(lang, "游戏库", "Library", "ライブラリ");
        RefreshButton.Content = Strings.T(lang, "刷新", "Refresh", "更新");
        SearchBox.PlaceholderText = Strings.T(lang, "搜索游戏...", "Search games...", "ゲームを検索...");
        EmptyTitle.Text = Strings.T(lang, "暂无游戏", "No games found", "ゲームがありません");
        EmptySubtitle.Text = Strings.T(
            lang,
            "请前往「导入游戏」添加本地文件夹或 ZIP 压缩包，或直接将游戏放入 AliceHub-data\\games 目录。",
            "Use Import to add a local game folder or ZIP archive, or place games in AliceHub-data\\games.",
            "「インポート」からフォルダやZIPを追加するか、AliceHub-data\\games に配置してください。");
    }

    internal void LoadGames()
    {
        _allGames = GameLibrary.ScanGames(App.DataRoot);
        ApplyFilter();
    }

    private void ApplyFilter()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string query = SearchBox.Text?.Trim() ?? string.Empty;
        var filtered = string.IsNullOrEmpty(query)
            ? _allGames
            : _allGames.Where(g => g.Title.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                                   g.Id.Contains(query, StringComparison.OrdinalIgnoreCase) ||
                                   g.EngineDisplayName.Contains(query, StringComparison.OrdinalIgnoreCase)).ToList();

        GamesList.ItemsSource = filtered;
        bool isEmpty = filtered.Count == 0;
        if (isEmpty && _allGames.Count > 0 && !string.IsNullOrEmpty(query))
        {
            EmptyTitle.Text = Strings.T(lang, "未找到匹配游戏", "No matching games", "一致するゲームがありません");
            EmptySubtitle.Text = Strings.T(
                lang,
                $"未找到与「{query}」匹配的游戏，请尝试其他关键词或按 Esc 清空搜索。",
                $"No games match \"{query}\". Try another keyword or press Esc to clear.",
                $"「{query}」に一致するゲームはありません。別のキーワードを試すか Esc でクリアしてください。");
        }
        else if (isEmpty)
        {
            EmptyTitle.Text = Strings.T(lang, "暂无游戏", "No games found", "ゲームがありません");
            EmptySubtitle.Text = Strings.T(
                lang,
                "请前往「导入游戏」添加本地文件夹或 ZIP 压缩包，或直接将游戏放入 AliceHub-data\\games 目录。",
                "Use Import to add a local game folder or ZIP archive, or place games in AliceHub-data\\games.",
                "「インポート」からフォルダやZIPを追加するか、AliceHub-data\\games に配置してください。");
        }

        EmptyState.Visibility = isEmpty ? Visibility.Visible : Visibility.Collapsed;
        GamesList.Visibility = isEmpty ? Visibility.Collapsed : Visibility.Visible;
    }

    private void RefreshButton_Click(object sender, RoutedEventArgs e) => LoadGames();

    private void GameBadge_DataContextChanged(FrameworkElement sender, DataContextChangedEventArgs e)
    {
        if (sender is TextBlock badge)
            badge.Text = (e.NewValue as GameEntry)?.GetBadgeText(App.Language) ?? "";
    }

    private void SearchBox_TextChanged(object sender, TextChangedEventArgs e) => ApplyFilter();

    private void SearchBox_KeyDown(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key == VirtualKey.Escape && !string.IsNullOrEmpty(SearchBox.Text))
        {
            SearchBox.Text = string.Empty;
            e.Handled = true;
        }
    }

    private void GameCards_SizeChanged(object sender, SizeChangedEventArgs e) =>
        GameCardLayout.Resize(GamesList, e.NewSize.Width);

    private void GameActionsFlyout_Opening(object? sender, object e)
    {
        if (sender is not MenuFlyout flyout)
            return;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        if (flyout.Items.Count >= 3 &&
            flyout.Items[0] is MenuFlyoutItem playItem &&
            flyout.Items[1] is MenuFlyoutItem folderItem &&
            flyout.Items[2] is MenuFlyoutItem deleteItem)
        {
            playItem.Text = Strings.T(lang, "启动", "Play", "起動");
            folderItem.Text = Strings.T(lang, "打开目录", "Folder", "フォルダ");
            deleteItem.Text = Strings.T(lang, "删除", "Delete", "削除");
        }

        if (flyout.Items.Count >= 5 && flyout.Items[3] is MenuFlyoutItem modItem && flyout.Items[4] is MenuFlyoutItem patchItem)
        {
            modItem.Text = Strings.T(lang, "MOD 管理", "Manage MODs", "MOD 管理");
            patchItem.Text = Strings.T(lang, "无码补丁", "Uncensored Patch", "無修正パッチ");
            patchItem.Visibility = Visibility.Collapsed;
            if (patchItem.Tag is GameEntry game)
            {
                try
                {
                    if (OverlayCatalog.HasUncensoredPatch(OverlayCatalog.IdentifyGame(game)))
                        patchItem.Visibility = Visibility.Visible;
                }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
        if (flyout.Items.OfType<MenuFlyoutItem>().FirstOrDefault(item => item.Name == "InputProfileItem") is { } inputItem)
            inputItem.Text = InputProfileDialog.Title;
    }

    private async void ManageMods_Click(object sender, RoutedEventArgs e) => await ManageOverlayAsync(sender, patch: false);

    private async void ManagePatch_Click(object sender, RoutedEventArgs e) => await ManageOverlayAsync(sender, patch: true);

    private async Task ManageOverlayAsync(object sender, bool patch)
    {
        if (sender is not MenuFlyoutItem { Tag: GameEntry game })
            return;
        try
        {
            await OverlayDialog.ShowAsync(game, XamlRoot, patch);
            LoadGames();
        }
        catch (Exception ex)
        {
            App.Logger.Log("ERROR", "Overlay", $"Could not manage overlays for {game.Title}", ex);
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
    }

    private async void InputProfile_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuFlyoutItem { Tag: GameEntry game })
            return;
        try { await InputProfileDialog.ShowAsync(XamlRoot, game); }
        catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }
    }

    private async void PlayButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuFlyoutItem { Tag: GameEntry game } item)
            return;
        item.IsEnabled = false;
        string? syncError = null;
        try
        {
            try { await App.WebDav.BeforeLaunchAsync(game); }
            catch (Exception ex) { syncError = WebDavText.Failed(ex); }
            var process = EngineLauncher.LaunchGame(game, App.Settings, App.DataRoot, null, App.DevConfig, App.Logger);
            _ = ObserveEngineExitAsync(process);
            App.Logger.Log("INFO", "Engine", $"Launched {game.Title} ({game.EngineDisplayName})");
            string title = $"{game.Title} ({game.EngineDisplayName})";
            App.MainAppWindow?.ShowBanner(syncError ?? App.T($"已启动 {title}。", $"Launched {title}.",
                $"{title} を起動しました。"), isError: syncError is not null);
        }
        catch (Exception ex)
        {
            App.Logger.Log("ERROR", "Engine", $"Could not launch {game.Title}", ex);
            System.Diagnostics.Trace.TraceError(ex.ToString());
            App.MainAppWindow?.ShowBanner(App.T($"无法启动《{game.Title}》。请确认引擎和游戏文件完整。",
                $"Could not launch {game.Title}. Check that the engine and game files are present.",
                $"「{game.Title}」を起動できませんでした。エンジンとゲームのファイルを確認してください。"), isError: true);
        }
        finally { item.IsEnabled = true; }
    }

    private static async Task ObserveEngineExitAsync(System.Diagnostics.Process process)
    {
        using (process)
        {
            try
            {
                await process.WaitForExitAsync().ConfigureAwait(false);
                int code = process.ExitCode;
                App.Logger.Log(code == 0 ? "INFO" : "ERROR", "Engine", $"Process {process.Id} exited with code {code}.");
            }
            catch (Exception ex)
            {
                App.Logger.Log("ERROR", "Engine", "Could not monitor engine exit.", ex);
            }
        }
    }
    private void OpenFolderButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is MenuFlyoutItem { Tag: GameEntry game })
            EngineLauncher.OpenInExplorer(game.FolderPath);
    }

    private async void DeleteButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is not MenuFlyoutItem { Tag: GameEntry game })
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string warning = game.IsLinked
            ? Strings.T(lang,
                $"将仅移除「{game.Title}」的目录链接，不会删除原始目标目录中的任何文件。",
                $"This removes only the link for '{game.Title}'. Target files will NOT be touched.",
                $"「{game.Title}」のリンクのみ削除します。リンク先のファイルは変更されません。")
            : Strings.T(lang,
                $"确定要删除游戏目录「{game.Title}」吗？",
                $"Delete '{game.Title}' from the library?", $"「{game.Title}」をライブラリから削除しますか？");

        var dialog = new ContentDialog
        {
            Title = Strings.T(lang, "确认删除", "Confirm Delete", "削除の確認"),
            Content = warning,
            PrimaryButtonText = Strings.T(lang, "删除", "Delete", "削除"),
            CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
            DefaultButton = ContentDialogButton.Close,
            XamlRoot = XamlRoot,
        };

        if (await dialog.ShowAsync() != ContentDialogResult.Primary)
            return;

        try
        {
            if (game.IsLinked)
                LinkedFolders.Unlink(App.DataRoot, game.FolderPath);
            else
                GameLibrary.SafeDeleteTree(game.FolderPath);
            LoadGames();
            App.MainAppWindow?.ShowBanner(App.T($"已移除 {game.Title}。", $"Removed {game.Title}.", $"{game.Title} を削除しました。"));
        }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            App.MainAppWindow?.ShowBanner(App.T($"无法移除《{game.Title}》。", $"Could not remove {game.Title}.",
                $"「{game.Title}」を削除できませんでした。"), isError: true);
        }
    }
}
