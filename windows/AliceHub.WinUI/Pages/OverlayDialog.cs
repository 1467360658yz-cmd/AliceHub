using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

internal static class OverlayDialog
{
    private static readonly HttpClient Http = new();

    public static async Task ShowAsync(GameEntry game, XamlRoot root, bool patch)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        string? titleId = OverlayCatalog.IdentifyGame(game);
        if (patch && !OverlayCatalog.HasUncensoredPatch(titleId))
            return;

        var manager = new OverlayManager(game);
        bool translation = titleId is not null && OverlayCatalog.IsTranslation(titleId);
        string title = patch ? T("无码补丁", "Uncensored Patch", "無修正パッチ") :
            translation ? T("汉化补丁管理", "Translation Patch", "翻訳パッチ") : T("MOD 管理", "Manage MODs", "MOD 管理");
        string defaultSeries = T("默认", "Default", "既定");
        var stateBadge = Caption("");
        var installedName = Heading("");
        var installedDetails = Caption("");
        var heroLabels = new StackPanel { Spacing = 4, VerticalAlignment = VerticalAlignment.Center };
        heroLabels.Children.Add(Heading(game.Title, "HubPageTitle"));
        heroLabels.Children.Add(Badge(stateBadge));
        heroLabels.Children.Add(installedName);
        heroLabels.Children.Add(installedDetails);
        var heroRow = new Grid { ColumnSpacing = 14 };
        heroRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        heroRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        heroRow.Children.Add(new GameArtworkView { DataContext = game, Width = 68, Height = 92, VerticalAlignment = VerticalAlignment.Top });
        Grid.SetColumn(heroLabels, 1);
        heroRow.Children.Add(heroLabels);
        var hero = new StackPanel { Spacing = 12 };
        hero.Children.Add(heroRow);

        var notice = new InfoBar { IsClosable = false, Margin = new Thickness(0, 0, 0, 8) };
        var activity = new ProgressBar { IsIndeterminate = true, Visibility = Visibility.Collapsed };
        var feedback = new StackPanel { Children = { notice, activity } };
        var planText = Body("");
        var stack = new StackPanel { Spacing = 12, Padding = new Thickness(0, 0, 14, 0) };
        stack.Children.Add(Card(hero));
        var scroller = new ScrollViewer { Content = stack, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        var content = new Grid
        {
            MinWidth = Math.Clamp(root.Size.Width - 96, 0, 420),
            MaxHeight = Math.Clamp(root.Size.Height - 168, 180, 580),
        };
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        content.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        content.Children.Add(feedback);
        Grid.SetRow(scroller, 1);
        content.Children.Add(scroller);
        var dialog = new ContentDialog
        {
            XamlRoot = root,
            Title = title,
            Content = content,
            CloseButtonText = T("关闭", "Close", "閉じる"),
        };
        var controls = new List<Control>();
        CancellationTokenSource? operation = null;
        var series = new ComboBox { Header = T("版本系列", "Series", "シリーズ"), HorizontalAlignment = HorizontalAlignment.Stretch };
        var versions = new ListView { SelectionMode = ListViewSelectionMode.Single, MaxHeight = 210 };
        AutomationProperties.SetName(versions, T("版本", "Release", "リリース"));
        IReadOnlyList<OverlayRelease> releases = [];
        string[] groups = [];
        OverlayRelease[] visible = [];
        Button? installRelease = null;
        Button? installLatest = null;
        Button? restore = null;
        Button? installPatch = null;
        Button? updateInstalled = null;
        OverlayPlan? updatePlan = null;
        var updateText = Heading("");
        var updatePanel = new StackPanel { Spacing = 6, Visibility = Visibility.Collapsed };
        OverlayPlan? selectedPlan = null;
        OverlayPlan? latestPlan = null;
        OverlayRelease[]? renderedReleases = null;
        OverlayVersion? renderedInstalled = null;
        bool renderingReleases = false;

        void SetStatus(string message, InfoBarSeverity severity = InfoBarSeverity.Informational)
        {
            notice.Severity = severity;
            notice.Message = message;
            notice.IsOpen = true;
        }

        Button AddButton(Panel target, string label, Func<Task> action, bool primary = false)
        {
            var button = new Button { Content = label, Style = ResourceStyle(primary ? "HubPrimaryButton" : "HubSecondaryButton") };
            button.Click += async (_, _) =>
            {
                try { await action(); }
                catch (Exception ex)
                {
                    SetStatus(T("操作失败：", "Operation failed: ", "操作に失敗しました: ") + ex.Message, InfoBarSeverity.Error);
                }
            };
            controls.Add(button);
            target.Children.Add(button);
            return button;
        }

        bool IsInstalled(OverlayRelease release, OverlayVersion? installed) =>
            installed is not null && release.Version == installed.Version && release.Id == installed.ReleaseId &&
            release.Group.Equals(installed.Group, StringComparison.OrdinalIgnoreCase);

        void RenderReleases(OverlayVersion? installed)
        {
            if (ReferenceEquals(renderedReleases, visible) && renderedInstalled == installed)
                return;

            int index = ReferenceEquals(renderedReleases, visible) ? versions.SelectedIndex : 0;
            renderedReleases = visible;
            renderedInstalled = installed;
            renderingReleases = true;
            try
            {
                versions.Items.Clear();
                for (int i = 0; i < visible.Length; i++)
                {
                    var release = visible[i];
                    bool active = IsInstalled(release, installed);
                    var chips = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 5 };
                    if (active)
                        chips.Children.Add(Badge(Caption(T("已启用", "Active", "有効"))));
                    if (i == 0)
                        chips.Children.Add(Badge(Caption(T("最新", "Latest", "最新"))));
                    chips.Children.Add(Badge(Caption(release.IsPatch
                        ? T("增量", "Incremental", "差分") : T("完整包", "Full release", "完全版"))));
                    if (!active && OverlayCatalog.PlanSelected(releases, release, installed) is null)
                        chips.Children.Add(Badge(Caption(T("不可安装", "Blocked", "適用不可"))));

                    var row = new StackPanel { Spacing = 5, Children = { Heading(release.Version), chips } };
                    versions.Items.Add(new ListViewItem { Content = row, Padding = new Thickness(10, 7, 10, 7) });
                }
                versions.SelectedIndex = visible.Length == 0 ? -1 : Math.Clamp(index, 0, visible.Length - 1);
            }
            finally
            {
                renderingReleases = false;
            }
        }

        void Refresh()
        {
            OverlayVersion? installed = patch ? manager.InstalledPatch : manager.InstalledMod;
            bool unmanaged = patch && manager.HasUnmanagedPatch;
            stateBadge.Text = installed is not null ? T("已启用", "Active", "有効") :
                unmanaged ? T("非托管", "Unmanaged", "管理対象外") :
                patch ? T("未安装", "Not installed", "未インストール") : T("原版", "Vanilla", "オリジナル");
            installedName.Text = patch ? title :
                installed is null ? T("未启用 MOD", "No active MOD", "有効な MOD なし") :
                installed.ReleaseId < 0 ? installed.Version :
                installed.Group.Length > 0 ? installed.Group :
                releases.FirstOrDefault(r => !r.IsPatch && r.Id > 0 && r.Id == installed.BaseId)?.FileName
                    ?? (translation ? title : T("在线 MOD", "Online MOD", "オンライン MOD"));
            installedDetails.Text = installed is not null
                ? patch ? T("版本：", "Version: ", "バージョン: ") + installed.Version
                    : installed.ReleaseId < 0 ? T("来源：本地压缩包", "Source: local archive", "ソース: ローカルアーカイブ")
                    : T("系列：", "Series: ", "シリーズ: ") + (installed.Group.Length > 0 ? installed.Group : defaultSeries)
                        + "  ·  " + T("版本：", "Version: ", "バージョン: ") + installed.Version
                : unmanaged ? T("检测到未受管理的补丁；AliceHub 不会修改它。",
                    "An unmanaged patch is present. AliceHub won't modify it.",
                    "管理対象外のパッチが見つかりました。AliceHub は変更しません。")
                : patch ? T("未安装独立资源补丁。", "No standalone resource patch is installed.", "独立したリソースパッチは未適用です。")
                : T("当前使用游戏原始文件。", "The game is using its original files.", "ゲームは元のファイルを使用しています。");

            bool idle = operation is null;
            foreach (var control in controls)
                control.IsEnabled = idle;
            if (restore is not null)
                restore.IsEnabled = idle && installed is not null;
            if (installPatch is not null)
                installPatch.IsEnabled = idle && !unmanaged;
            if (updateInstalled is not null)
            {
                updatePlan = installed is { ReleaseId: >= 0 } ? OverlayCatalog.PlanLatest(releases, installed.Group, installed) : null;
                updatePanel.Visibility = updatePlan is not null ? Visibility.Visible : Visibility.Collapsed;
                updateInstalled.IsEnabled = idle && updatePlan is not null;
                if (updatePlan is not null && installed is not null)
                    updateText.Text = T("有可用更新：", "Update available: ", "アップデートあり: ") +
                        installed.Version + " → " + updatePlan.Version.Version;
            }
            if (installRelease is not null && installLatest is not null)
            {
                RenderReleases(installed);
                OverlayRelease? release = versions.SelectedIndex >= 0 && versions.SelectedIndex < visible.Length ?
                    visible[versions.SelectedIndex] : null;
                bool active = release is not null && IsInstalled(release, installed);
                selectedPlan = release is not null && !active ? OverlayCatalog.PlanSelected(releases, release, installed) : null;
                latestPlan = series.SelectedIndex >= 0 && series.SelectedIndex < groups.Length ?
                    OverlayCatalog.PlanLatest(releases, groups[series.SelectedIndex], installed) : null;
                installRelease.IsEnabled = idle && selectedPlan is not null;
                installLatest.IsEnabled = idle && latestPlan is not null;
                string notes = release?.Notes ?? "";
                if (notes.Length > 1000)
                    notes = notes[..1000] + "…";
                planText.Text = release is null ? "" : active
                    ? T("游戏正在使用此版本。", "This release is active.", "このリリースは有効です。")
                    : selectedPlan is null
                        ? T("此增量包缺少基础版本或无法安全降级。", "This incremental release lacks a base or cannot be installed as a safe downgrade.",
                            "この差分版にはベース版がないか、安全にダウングレードできません。")
                        : T("安装顺序：", "Install order: ", "適用順序: ") +
                            string.Join(" → ", selectedPlan.Steps.Select(step => step.Version));
                if (notes.Length > 0)
                    planText.Text += "\n" + notes;
            }
            activity.Visibility = idle ? Visibility.Collapsed : Visibility.Visible;
            dialog.CloseButtonText = idle ? T("关闭", "Close", "閉じる") : T("取消", "Cancel", "キャンセル");
        }

        async Task RunAsync(Func<CancellationToken, Task> action, string pending)
        {
            if (operation is not null)
                return;
            using var cancellation = new CancellationTokenSource();
            operation = cancellation;
            try
            {
                Refresh();
                SetStatus(pending);
                await action(cancellation.Token);
                SetStatus(T("操作完成。", "Done.", "完了しました。"), InfoBarSeverity.Success);
            }
            catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
            {
                SetStatus(T("操作已取消。", "Cancelled.", "キャンセルしました。"));
            }
            finally
            {
                operation = null;
                Refresh();
            }
        }

        string installing = T("正在下载并暂存文件…", "Downloading and staging files…", "ダウンロードして準備しています…");
        string restoring = T("正在还原文件…", "Restoring files…", "ファイルを復元しています…");
        Task InstallAsync(OverlayPlan? plan) => plan is null ? Task.CompletedTask :
            RunAsync(ct => manager.InstallOnlineAsync(Http, plan, new Progress<string>(version =>
            {
                if (operation?.Token == ct)
                    SetStatus(installing + " " + version);
            }), ct), installing);

        dialog.Closing += (_, args) =>
        {
            if (operation is null)
                return;
            args.Cancel = true;
            operation.Cancel();
        };

        if (patch)
        {
            var patchCard = Section(T("独立资源包", "Standalone resources", "独立リソース"),
                T("安装和卸载此补丁不会修改游戏本体、MOD 或存档。",
                  "Installing or uninstalling this patch leaves the base game, MODs and saves unchanged.",
                  "このパッチのインストールやアンインストールは、ゲーム本体・MOD・セーブデータを変更しません。"));
            stack.Children.Add(Card(patchCard));
            installPatch = AddButton(patchCard, T("安装补丁", "Install patch", "パッチをインストール"), () =>
                RunAsync(async ct =>
                {
                    var release = await OverlayCatalog.FetchPatchAsync(Http, titleId!, ct);
                    await manager.InstallPatchAsync(Http, release, ct);
                }, installing), primary: true);
            restore = AddButton(patchCard, T("卸载补丁", "Uninstall patch", "パッチをアンインストール"), () =>
                RunAsync(manager.UninstallPatchAsync, restoring));
        }
        else
        {
            if (OverlayCatalog.HasMods(titleId))
            {
                updatePanel.Children.Add(updateText);
                updateInstalled = AddButton(updatePanel, T("立即更新", "Update now", "今すぐ更新"),
                    () => InstallAsync(updatePlan), primary: true);
                hero.Children.Add(updatePanel);

                var catalogCard = Section(T("在线版本", "Online releases", "オンラインリリース"));
                var catalogSurface = Card(catalogCard);
                catalogSurface.Visibility = Visibility.Collapsed;
                stack.Children.Add(catalogSurface);
                AddButton(hero, T("浏览在线版本", "Browse online releases", "オンラインリリースを表示"), () =>
                    RunAsync(async ct =>
                    {
                        releases = await OverlayCatalog.FetchModsAsync(Http, titleId!, ct);
                        groups = releases.Select(r => r.Group).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
                        series.ItemsSource = groups.Select(g => g.Length > 0 ? g : defaultSeries).ToArray();
                        int installedGroup = Array.FindIndex(groups, g => g.Equals(manager.InstalledMod?.Group, StringComparison.OrdinalIgnoreCase));
                        series.SelectedIndex = installedGroup >= 0 ? installedGroup : 0;
                        catalogSurface.Visibility = Visibility.Visible;
                    }, T("正在读取目录…", "Loading catalog…", "カタログを読み込んでいます…")));

                controls.Add(series);
                controls.Add(versions);
                catalogCard.Children.Add(series);
                catalogCard.Children.Add(versions);
                catalogCard.Children.Add(planText);
                series.SelectionChanged += (_, _) =>
                {
                    visible = series.SelectedIndex >= 0 && series.SelectedIndex < groups.Length ?
                        releases.Where(r => r.Group.Equals(groups[series.SelectedIndex], StringComparison.OrdinalIgnoreCase)).ToArray() : [];
                    Refresh();
                };
                versions.SelectionChanged += (_, _) =>
                {
                    if (!renderingReleases)
                        Refresh();
                };

                installRelease = AddButton(catalogCard, T("安装所选版本", "Install selected release", "選択したリリースをインストール"),
                    () => InstallAsync(selectedPlan), primary: true);
                installLatest = AddButton(catalogCard, T("更新至最新版本", "Update to latest", "最新版に更新"), () => InstallAsync(latestPlan));
            }

            var localCard = Section(T("本地安装", "Local installation", "ローカルインストール"),
                T("从电脑中选择 MOD 压缩包。", "Choose a MOD archive from your computer.", "PC 上の MOD アーカイブを選択します。"));
            stack.Children.Add(Card(localCard));
            AddButton(localCard, T("安装本地压缩包…", "Install local archive…", "ローカルアーカイブをインストール…"), async () =>
            {
                if (App.MainAppWindow is null)
                    return;
                var picker = new FileOpenPicker();
                foreach (string extension in OverlayCatalog.ArchiveExtensions.Where(ext => ext.Count(c => c == '.') == 1))
                    picker.FileTypeFilter.Add(extension);
                picker.FileTypeFilter.Add(".gz");
                picker.FileTypeFilter.Add(".xz");
                InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);
                var file = await picker.PickSingleFileAsync();
                if (file is not null)
                    await RunAsync(ct => manager.InstallLocalAsync(file.Path, ct),
                        T("正在暂存本地文件…", "Staging local files…", "ローカルファイルを準備しています…"));
            });
            var restoreCard = Section(T("游戏文件", "Game files", "ゲームファイル"),
                T("恢复原始文件并保留存档。", "Restore the original files without removing saves.", "セーブデータを残して元のファイルに戻します。"));
            stack.Children.Add(Card(restoreCard));
            restore = AddButton(restoreCard, T("恢复原版", "Restore vanilla", "オリジナルに戻す"), () =>
                RunAsync(manager.RestoreVanillaAsync, restoring));
        }

        Refresh();
        await dialog.ShowAsync();
    }

    private static Style ResourceStyle(string key) => (Style)Application.Current.Resources[key];

    private static TextBlock Body(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };

    private static TextBlock Caption(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap, FontSize = 12 };

    private static TextBlock Heading(string text, string style = "HubCardTitle") =>
        new() { Text = text, TextWrapping = TextWrapping.Wrap, Style = ResourceStyle(style) };

    private static Border Card(UIElement content) => new() { Style = ResourceStyle("HubCard"), Child = content };

    private static Border Badge(TextBlock text) => new() { Style = ResourceStyle("HubBadge"), Child = text };

    private static StackPanel Section(string heading, string? description = null)
    {
        var section = new StackPanel { Spacing = 10 };
        section.Children.Add(Heading(heading));
        if (description is not null)
            section.Children.Add(Body(description));
        return section;
    }
}
