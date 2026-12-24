using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.ApplicationModel.DataTransfer;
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
        var styles = new ResourceDictionary { Source = new Uri("ms-appx:///Pages/OverlayStyles.xaml") };
        Style OverlayStyle(string key) => (Style)styles[key];
        TextBlock Muted(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap, Style = OverlayStyle("OverlayMuted") };
        Border Group(UIElement child) => new() { Child = child, Style = OverlayStyle("OverlayGroup") };
        Border Chip(string label) => Badge(new TextBlock { Text = label, FontSize = 11, Style = OverlayStyle("OverlayAccentText") });

        var installedName = Heading("", "HubPageTitle");
        var state = Muted("");
        var versionText = new TextBlock
        {
            FontSize = 13, MaxWidth = 96, TextWrapping = TextWrapping.Wrap, Style = OverlayStyle("OverlayAccentText"),
        };
        var versionBadge = Badge(versionText);
        var heroLabels = new StackPanel { Spacing = 3, VerticalAlignment = VerticalAlignment.Center };
        heroLabels.Children.Add(Muted(patch ? T("补丁状态", "Patch status", "パッチの状態") :
            T("当前 MOD", "Current MOD", "現在の MOD")));
        heroLabels.Children.Add(installedName);
        heroLabels.Children.Add(state);
        var heroRow = new Grid { ColumnSpacing = 10 };
        heroRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        heroRow.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        heroRow.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        heroRow.Children.Add(new GameArtworkView { DataContext = game, Width = 52, Height = 66, VerticalAlignment = VerticalAlignment.Top });
        Grid.SetColumn(heroLabels, 1);
        heroRow.Children.Add(heroLabels);
        versionBadge.VerticalAlignment = VerticalAlignment.Top;
        Grid.SetColumn(versionBadge, 2);
        heroRow.Children.Add(versionBadge);
        var hero = new StackPanel { Spacing = 8 };
        hero.Children.Add(heroRow);

        var notice = new InfoBar { IsClosable = false, Margin = new Thickness(0, 0, 0, 4) };
        var activity = new ProgressBar { IsIndeterminate = true, Visibility = Visibility.Collapsed };
        var feedback = new StackPanel { Children = { notice, activity } };
        var planText = Muted("");
        var stack = new StackPanel { Spacing = 8, Padding = new Thickness(0, 0, 10, 0) };
        stack.Children.Add(new Border { Child = hero, Style = OverlayStyle("OverlayHero") });
        var scroller = new ScrollViewer { Content = stack, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        var content = new Grid();
        content.Resources.MergedDictionaries.Add(styles);
        void FitDialog()
        {
            content.Width = Math.Clamp(root.Size.Width - 112, 0, 480);
            content.MaxHeight = Math.Clamp(root.Size.Height - 144, 180, 620);
        }
        FitDialog();
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        content.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        content.Children.Add(feedback);
        Grid.SetRow(scroller, 1);
        content.Children.Add(scroller);
        var dialog = new ContentDialog
        {
            XamlRoot = root,
            RequestedTheme = (root.Content as FrameworkElement)?.RequestedTheme ?? ElementTheme.Default,
            Title = title,
            Content = content,
            CloseButtonText = T("关闭", "Close", "閉じる"),
        };
        var controls = new List<Control>();
        CancellationTokenSource? operation = null;
        bool pickingLocal = false;
        var series = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch, MinWidth = 124 };
        AutomationProperties.SetName(series, T("版本系列", "Series", "シリーズ"));
        var versions = new ListView { SelectionMode = ListViewSelectionMode.Single, MaxHeight = 186 };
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
        var updateText = Muted("");
        var updatePanel = new Border { Style = OverlayStyle("OverlayUpdate"), Visibility = Visibility.Collapsed };
        OverlayPlan? selectedPlan = null;
        OverlayPlan? latestPlan = null;
        OverlayRelease[]? renderedReleases = null;
        OverlayVersion? renderedInstalled = null;
        bool renderingReleases = false;
        bool showRance10Uid = !patch && string.Equals(titleId, "rance10", StringComparison.OrdinalIgnoreCase);
        bool showingUidPage = false;
        StackPanel? uidPageStack = null;
        TextBlock? uidEntrySummaryText = null;
        Button? uidOpenBtn = null;
        Button? uidBackBtn = null;
        TextBlock? uidValueText = null;
        TextBlock? uidBindText = null;
        TextBox? uidInputBox = null;
        Button? uidCopyBtn = null;
        Button? uidSaveBtn = null;
        Button? uidGenerateBtn = null;
        Button? uidResetBindBtn = null;
        Button? uidClearBtn = null;
        string? uidPendingConfirm = null;
        string? lastLoadedUid = null;
        string installFolderLabel = T("安装文件夹…", "Install folder…", "フォルダを選択…");
        string installArchiveLabel = T("安装压缩包…", "Install archive…", "アーカイブを選択…");

        void SetStatus(string message, InfoBarSeverity severity = InfoBarSeverity.Informational, string? details = null)
        {
            notice.Severity = severity;
            notice.Message = message;
            ToolTipService.SetToolTip(notice, details);
            notice.IsOpen = true;
        }

        async Task RunActionAsync(Func<Task> action)
        {
            try { await action(); }
            catch (Exception ex)
            {
                SetStatus(OverlayErrorMessage(lang, ex), InfoBarSeverity.Error, ex.Message);
            }
        }

        Button ActionButton(string label, Func<Task> action, bool primary = false)
        {
            var button = new Button { Content = label, Style = ResourceStyle(primary ? "HubPrimaryButton" : "HubSecondaryButton") };
            button.Click += async (_, _) => await RunActionAsync(action);
            controls.Add(button);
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
                    var chips = new StackPanel
                    {
                        Orientation = Orientation.Horizontal, Spacing = 5,
                        HorizontalAlignment = HorizontalAlignment.Left, VerticalAlignment = VerticalAlignment.Center,
                    };
                    if (active)
                        chips.Children.Add(Chip(T("已启用", "Active", "有効")));
                    if (i == 0)
                        chips.Children.Add(Chip(T("最新", "Latest", "最新")));
                    chips.Children.Add(Chip(release.IsPatch
                        ? T("增量", "Incremental", "差分") : T("完整包", "Full release", "完全版")));
                    if (!active && OverlayCatalog.PlanSelected(releases, release, installed) is null)
                        chips.Children.Add(Chip(T("不可安装", "Blocked", "適用不可")));

                    var releaseTitle = new TextBlock
                    {
                        Text = release.Version, Style = ResourceStyle("HubCardTitle"),
                        TextWrapping = TextWrapping.NoWrap, TextTrimming = TextTrimming.CharacterEllipsis,
                        TextAlignment = TextAlignment.Right, VerticalAlignment = VerticalAlignment.Center,
                    };
                    var row = new Grid { ColumnSpacing = 8 };
                    row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
                    row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                    row.Children.Add(chips);
                    Grid.SetColumn(releaseTitle, 1);
                    row.Children.Add(releaseTitle);
                    var item = new ListViewItem
                    {
                        Content = row,
                        Style = OverlayStyle("OverlayReleaseRow"),
                    };
                    ToolTipService.SetToolTip(item, release.Version);
                    AutomationProperties.SetName(item, release.Version + " · " +
                        string.Join(" · ", chips.Children.Cast<Border>().Select(chip => ((TextBlock)chip.Child).Text)));
                    versions.Items.Add(item);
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
            string status = installed is not null ? T("已启用", "Active", "有効") :
                unmanaged ? T("非托管", "Unmanaged", "管理対象外") :
                patch ? T("未安装", "Not installed", "未インストール") : "";
            string gameTitle = game.GetDisplayTitle(Strings.ResolveLanguage(App.Settings.Language));
            state.Text = string.IsNullOrEmpty(status) ? gameTitle : status + " · " + gameTitle;
            installedName.Text = patch ? title :
                installed is null ? T("原版游戏", "Vanilla game", "オリジナル") :
                installed.ReleaseId < 0 ? installed.Version :
                installed.Group.Length > 0 ? installed.Group :
                releases.FirstOrDefault(r => !r.IsPatch && r.Id > 0 && r.Id == installed.BaseId)?.FileName
                    ?? (translation ? title : T("在线 MOD", "Online MOD", "オンライン MOD"));
            versionBadge.Visibility = installed is null ? Visibility.Collapsed : Visibility.Visible;
            versionText.Text = installed is { ReleaseId: < 0 } ? T("本地", "Local", "ローカル") : installed?.Version ?? "";
            if (unmanaged)
                state.Text += " · " + T("AliceHub 不会修改此补丁。", "AliceHub won't modify this patch.", "このパッチは変更されません。");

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
                    updateText.Text = installed.Version + " → " + updatePlan.Version.Version;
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
                installLatest.Visibility = updatePlan is not null && latestPlan?.Version == updatePlan.Version
                    ? Visibility.Collapsed : Visibility.Visible;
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
            if (showRance10Uid && uidValueText is not null && uidBindText is not null)
            {
                Rance10UidState uidState = Rance10UidManager.ReadState(game.FolderPath);
                string uidDisplayLine = uidState.IsLaunchConfigConflict
                    ? T("UID：AsraTest.ini 为启动配置（CodeName=），已保护禁止写入",
                        "UID: AsraTest.ini is a launch config (CodeName=); edits disabled",
                        "UID：AsraTest.ini は起動設定（CodeName=）のため編集できません")
                    : uidState.Uid is not null
                        ? T($"UID：{uidState.Uid}", $"UID: {uidState.Uid}", $"UID：{uidState.Uid}")
                        : uidState.IsMalformedUidFile
                            ? T("UID：AsraTest.ini 内容格式异常",
                                "UID: AsraTest.ini has an invalid format",
                                "UID：AsraTest.ini の形式が不正です")
                            : T("UID：未生成（首次启动日不落 MOD 时自动创建）",
                                "UID: Not generated (created on first MOD launch)",
                                "UID：未生成（MOD初回起動時に自動作成されます）");
                uidValueText.Text = uidDisplayLine;
                if (uidEntrySummaryText is not null)
                    uidEntrySummaryText.Text = uidDisplayLine;
                uidBindText.Text = uidState.IsBoundLocally && uidState.BoundUid is not null
                    ? T($"本地绑定缓存：已绑定（{uidState.BoundUid}）",
                        $"Local bind cache: Bound ({uidState.BoundUid})",
                        $"ローカル連携キャッシュ：連携済（{uidState.BoundUid}）")
                    : uidState.BoundUid is not null
                        ? T($"本地绑定缓存：UID 不一致（{uidState.BoundUid}）",
                            $"Local bind cache: Mismatched ({uidState.BoundUid})",
                            $"ローカル連携キャッシュ：不一致（{uidState.BoundUid}）")
                        : T("本地绑定缓存：未缓存 · 保存在 AsraTest.ini",
                            "Local bind cache: Not cached · stored in AsraTest.ini",
                            "ローカル連携キャッシュ：なし · AsraTest.ini に保存");

                if (uidOpenBtn is not null)
                    uidOpenBtn.IsEnabled = idle;
                if (uidBackBtn is not null)
                    uidBackBtn.IsEnabled = idle;
                if (uidInputBox is not null && uidInputBox.FocusState == FocusState.Unfocused && lastLoadedUid != (uidState.Uid ?? ""))
                {
                    uidInputBox.Text = uidState.Uid ?? "";
                    lastLoadedUid = uidState.Uid ?? "";
                }
                if (uidInputBox is not null)
                    uidInputBox.IsEnabled = idle && !uidState.IsLaunchConfigConflict;
                if (uidCopyBtn is not null)
                    uidCopyBtn.IsEnabled = uidState.Uid is not null;
                if (uidSaveBtn is not null)
                    uidSaveBtn.IsEnabled = idle && !uidState.IsLaunchConfigConflict;
                if (uidGenerateBtn is not null)
                {
                    uidGenerateBtn.IsEnabled = idle && !uidState.IsLaunchConfigConflict;
                    uidGenerateBtn.Content = uidPendingConfirm == "generate"
                        ? T("再次点击确认生成", "Click again to replace", "もう一度押して上書き")
                        : T("随机生成新 UID", "Generate Random UID", "ランダムUID生成");
                }
                if (uidResetBindBtn is not null)
                    uidResetBindBtn.IsEnabled = idle && uidState.HasBoundFile;
                if (uidClearBtn is not null)
                {
                    uidClearBtn.IsEnabled = idle && !uidState.IsLaunchConfigConflict && (uidState.HasUidFile || uidState.HasBoundFile);
                    uidClearBtn.Content = uidPendingConfirm == "clear"
                        ? T("再次点击确认清除", "Click again to clear", "もう一度押して削除")
                        : T("清除 UID", "Clear UID", "UIDを削除");
                }
            }
            dialog.IsPrimaryButtonEnabled = dialog.IsSecondaryButtonEnabled = !showingUidPage && idle && !pickingLocal;
            dialog.CloseButtonText = idle ? T("关闭", "Close", "閉じる") : T("取消", "Cancel", "キャンセル");
        }

        async Task RunAsync(Func<CancellationToken, Task> action, string pending, bool reportSuccess = true)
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
                if (reportSuccess)
                    SetStatus(T("操作完成。", "Done.", "完了しました。"), InfoBarSeverity.Success);
                else
                    notice.IsOpen = false;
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
            stack.Children.Add(Group(patchCard));
            installPatch = ActionButton(T("安装补丁", "Install patch", "パッチをインストール"), () =>
                RunAsync(async ct =>
                {
                    var release = await OverlayCatalog.FetchPatchAsync(Http, titleId!, ct);
                    await manager.InstallPatchAsync(Http, release, ct);
                }, installing), primary: true);
            restore = ActionButton(T("卸载补丁", "Uninstall patch", "パッチをアンインストール"), () =>
                RunAsync(manager.UninstallPatchAsync, restoring));
            patchCard.Children.Add(Split(installPatch, restore, 270));
        }
        else
        {
            Button? browse = null;
            if (OverlayCatalog.HasMods(titleId))
            {
                var updateLabel = new StackPanel { VerticalAlignment = VerticalAlignment.Center };
                updateLabel.Children.Add(new TextBlock
                {
                    Text = T("有可用更新", "Update available", "アップデートあり"),
                    TextWrapping = TextWrapping.Wrap,
                    Style = OverlayStyle("OverlayAccentText"),
                });
                updateLabel.Children.Add(updateText);
                updateInstalled = ActionButton(T("立即更新", "Update now", "今すぐ更新"),
                    () => InstallAsync(updatePlan), primary: true);
                updatePanel.Child = Split(updateLabel, updateInstalled, 216);
                hero.Children.Add(updatePanel);

                var catalogHeader = Heading(T("在线版本", "Online releases", "オンラインリリース"));
                catalogHeader.VerticalAlignment = VerticalAlignment.Center;
                var catalogCard = new StackPanel { Spacing = 6 };
                var catalogSurface = Group(catalogCard);
                catalogSurface.Visibility = Visibility.Collapsed;
                stack.Children.Add(catalogSurface);
                browse = ActionButton(T("浏览在线版本", "Browse online releases", "オンラインリリースを表示"), () =>
                    RunAsync(async ct =>
                    {
                        releases = await OverlayCatalog.FetchModsAsync(Http, titleId!, ct);
                        groups = releases.Select(r => r.Group).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
                        series.ItemsSource = groups.Select(g => g.Length > 0 ? g : defaultSeries).ToArray();
                        int installedGroup = Array.FindIndex(groups, g => g.Equals(manager.InstalledMod?.Group, StringComparison.OrdinalIgnoreCase));
                        series.SelectedIndex = installedGroup >= 0 ? installedGroup : 0;
                        catalogSurface.Visibility = Visibility.Visible;
                    }, T("正在读取目录…", "Loading catalog…", "カタログを読み込んでいます…"), reportSuccess: false));

                controls.Add(series);
                controls.Add(versions);
                catalogCard.Children.Add(Split(catalogHeader, series, 336));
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

                installRelease = ActionButton(T("安装所选版本", "Install selected release", "選択したリリースをインストール"),
                    () => InstallAsync(selectedPlan), primary: true);
                installLatest = ActionButton(T("更新至最新版本", "Update to latest", "最新版に更新"), () => InstallAsync(latestPlan));
                catalogCard.Children.Add(Split(installRelease, installLatest, 320));
            }

            async Task PickLocalAsync(bool folder)
            {
                if (pickingLocal || operation is not null)
                    return;
                pickingLocal = true;
                dialog.IsPrimaryButtonEnabled = dialog.IsSecondaryButtonEnabled = false;
                try
                {
                    await RunActionAsync(async () =>
                    {
                        if (App.MainAppWindow is null)
                            return;
                        string staging = T("正在暂存本地文件…", "Staging local files…", "ローカルファイルを準備しています…");
                        if (folder)
                        {
                            var folderPicker = new FolderPicker();
                            folderPicker.FileTypeFilter.Add("*");
                            InitializeWithWindow.Initialize(folderPicker, App.MainAppWindow.WindowHandle);
                            if (await folderPicker.PickSingleFolderAsync() is { } source)
                                await RunAsync(ct => manager.InstallLocalFolderAsync(source.Path, ct), staging);
                            return;
                        }
                        var picker = new FileOpenPicker();
                        foreach (string extension in OverlayCatalog.ArchiveExtensions.Where(ext => ext.Count(c => c == '.') == 1))
                            picker.FileTypeFilter.Add(extension);
                        picker.FileTypeFilter.Add(".gz");
                        picker.FileTypeFilter.Add(".xz");
                        InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);
                        var file = await picker.PickSingleFileAsync();
                        if (file is not null)
                            await RunAsync(ct => manager.InstallLocalAsync(file.Path, ct), staging);
                    });
                }
                finally
                {
                    pickingLocal = false;
                    dialog.IsPrimaryButtonEnabled = dialog.IsSecondaryButtonEnabled = operation is null;
                }
            }
            dialog.PrimaryButtonText = installFolderLabel;
            dialog.SecondaryButtonText = installArchiveLabel;
            dialog.PrimaryButtonClick += async (_, args) =>
            {
                args.Cancel = true;
                if (!showingUidPage)
                    await PickLocalAsync(true);
            };
            dialog.SecondaryButtonClick += async (_, args) =>
            {
                args.Cancel = true;
                if (!showingUidPage)
                    await PickLocalAsync(false);
            };
            restore = ActionButton(T("恢复原版", "Restore vanilla", "オリジナルに戻す"), () =>
                RunAsync(manager.RestoreVanillaAsync, restoring));
            ToolTipService.SetToolTip(restore, T("恢复原始文件并保留存档。", "Restore the original files without removing saves.",
                "セーブデータを残して元のファイルに戻します。"));
            if (browse is not null)
                hero.Children.Add(Split(browse, restore, 248));
            else
                hero.Children.Add(restore);

            if (showRance10Uid)
            {
                void SetUidPageVisible(bool show)
                {
                    if (uidPageStack is null)
                        return;
                    showingUidPage = show;
                    uidPendingConfirm = null;
                    notice.IsOpen = false;
                    scroller.Content = show ? uidPageStack : stack;
                    scroller.ChangeView(null, 0, null, true);
                    dialog.Title = show ? T("MOD UID 管理", "MOD UID Manager", "MOD UID 管理") : title;
                    dialog.PrimaryButtonText = show ? "" : installFolderLabel;
                    dialog.SecondaryButtonText = show ? "" : installArchiveLabel;
                    Refresh();
                }

                // Compact entry card on the primary MOD management page.
                uidEntrySummaryText = new TextBlock
                {
                    FontFamily = new FontFamily("Consolas"),
                    FontSize = 12,
                    TextTrimming = TextTrimming.CharacterEllipsis,
                    Style = OverlayStyle("OverlayMuted"),
                };
                var uidEntryLabels = new StackPanel { Spacing = 3, VerticalAlignment = VerticalAlignment.Center };
                uidEntryLabels.Children.Add(Heading(T("MOD UID 管理", "MOD UID Manager", "MOD UID 管理")));
                uidEntryLabels.Children.Add(uidEntrySummaryText);
                uidOpenBtn = ActionButton(T("管理 UID", "Manage UID", "UID 管理"), () =>
                {
                    SetUidPageVisible(true);
                    return Task.CompletedTask;
                });
                stack.Children.Add(Group(Split(uidEntryLabels, uidOpenBtn, 260)));

                // Dedicated secondary MOD UID management page inside the dialog.
                uidPageStack = new StackPanel { Spacing = 8, Padding = new Thickness(0, 0, 10, 0) };
                uidBackBtn = ActionButton(T("← 返回 MOD 管理", "← Back to MODs", "← MOD 管理へ戻る"), () =>
                {
                    SetUidPageVisible(false);
                    return Task.CompletedTask;
                });
                uidBackBtn.HorizontalAlignment = HorizontalAlignment.Left;
                var uidPageTop = new StackPanel { Spacing = 4 };
                uidPageTop.Children.Add(Split(
                    uidBackBtn,
                    Muted(game.GetDisplayTitle(Strings.ResolveLanguage(App.Settings.Language))),
                    260));
                uidPageStack.Children.Add(uidPageTop);

                var uidStatusCard = Section(T("当前状态", "Current Status", "現在の状態"));
                uidValueText = new TextBlock
                {
                    FontFamily = new FontFamily("Consolas"),
                    FontSize = 13,
                    IsTextSelectionEnabled = true,
                    TextWrapping = TextWrapping.Wrap,
                };
                uidBindText = Muted("");
                uidStatusCard.Children.Add(uidValueText);
                uidStatusCard.Children.Add(uidBindText);
                uidPageStack.Children.Add(Group(uidStatusCard));

                var uidActionsCard = Section(T("常用操作", "Actions", "よく使う操作"),
                    T("修改 UID 后会自动清除本地绑定缓存（AsraBound.ini），下次进入游戏将重新校验绑定状态。",
                      "Changing the UID clears the local bind cache (AsraBound.ini) so the MOD re-verifies binding on next launch.",
                      "UIDを変更するとローカル連携キャッシュ（AsraBound.ini）が削除され、次回起動時に再確認されます。"));
                uidInputBox = new TextBox
                {
                    PlaceholderText = T("输入 1–32 位纯数字（或粘贴 DKuid:…）",
                        "Enter 1–32 digits (or paste DKuid:…)",
                        "1〜32桁の数字（または DKuid:…）を入力"),
                    FontFamily = new FontFamily("Consolas"),
                };
                AutomationProperties.SetName(uidInputBox, T("MOD UID 输入框", "MOD UID input", "MOD UID 入力"));
                uidInputBox.TextChanged += (_, _) =>
                {
                    if (uidPendingConfirm is not null)
                    {
                        uidPendingConfirm = null;
                        Refresh();
                    }
                };
                uidSaveBtn = ActionButton(T("保存 UID", "Save UID", "UIDを保存"), () =>
                {
                    uidPendingConfirm = null;
                    string raw = uidInputBox.Text ?? "";
                    if (Rance10UidManager.NormalizeUidInput(raw) is null)
                    {
                        SetStatus(
                            T("UID 格式无效：请输入 1–32 位纯数字（或 DKuid:数字）",
                              "Invalid UID: enter 1–32 digits (or DKuid:digits)",
                              "無効なUIDです：1〜32桁の数字（または DKuid:数字）を入力してください"),
                            InfoBarSeverity.Warning);
                        Refresh();
                        return Task.CompletedTask;
                    }
                    Rance10UidState saved = Rance10UidManager.WriteUid(game, raw);
                    lastLoadedUid = saved.Uid ?? "";
                    uidInputBox.Text = lastLoadedUid;
                    SetStatus(
                        T($"已保存 UID：{saved.Uid}", $"Saved UID: {saved.Uid}", $"UIDを保存しました：{saved.Uid}"),
                        InfoBarSeverity.Success);
                    Refresh();
                    return Task.CompletedTask;
                }, primary: true);
                uidCopyBtn = ActionButton(T("复制 UID", "Copy UID", "UIDをコピー"), () =>
                {
                    uidPendingConfirm = null;
                    string? uid = Rance10UidManager.ReadState(game.FolderPath).Uid;
                    if (uid is null)
                        return Task.CompletedTask;
                    var package = new DataPackage();
                    package.SetText(uid);
                    Clipboard.SetContent(package);
                    Clipboard.Flush();
                    SetStatus(
                        T($"已复制 UID：{uid}", $"Copied UID: {uid}", $"UIDをコピーしました：{uid}"),
                        InfoBarSeverity.Success);
                    Refresh();
                    return Task.CompletedTask;
                });
                uidGenerateBtn = ActionButton(T("随机生成新 UID", "Generate Random UID", "ランダムUID生成"), () =>
                {
                    Rance10UidState current = Rance10UidManager.ReadState(game.FolderPath);
                    if (current.Uid is not null && uidPendingConfirm != "generate")
                    {
                        uidPendingConfirm = "generate";
                        SetStatus(
                            T($"再次点击以覆盖当前 UID（{current.Uid}）并清除本地绑定缓存。",
                              $"Click again to replace current UID ({current.Uid}) and clear local bind cache.",
                              $"もう一度押すと現在の UID（{current.Uid}）を上書きし、ローカル連携キャッシュを削除します。"),
                            InfoBarSeverity.Warning);
                        Refresh();
                        return Task.CompletedTask;
                    }
                    uidPendingConfirm = null;
                    Rance10UidState generated = Rance10UidManager.GenerateAndWriteUid(game);
                    lastLoadedUid = generated.Uid ?? "";
                    uidInputBox.Text = lastLoadedUid;
                    SetStatus(
                        T($"已生成新 UID：{generated.Uid}", $"Generated UID: {generated.Uid}", $"新しいUIDを生成しました：{generated.Uid}"),
                        InfoBarSeverity.Success);
                    Refresh();
                    return Task.CompletedTask;
                });
                uidResetBindBtn = ActionButton(T("重置绑定缓存", "Reset Bind Cache", "連携キャッシュ削除"), () =>
                {
                    uidPendingConfirm = null;
                    Rance10UidManager.ClearBoundCache(game);
                    SetStatus(
                        T("已清除本地绑定缓存（AsraBound.ini）。",
                          "Local bind cache (AsraBound.ini) cleared.",
                          "ローカル連携キャッシュ（AsraBound.ini）を削除しました。"),
                        InfoBarSeverity.Success);
                    Refresh();
                    return Task.CompletedTask;
                });
                uidClearBtn = ActionButton(T("清除 UID", "Clear UID", "UIDを削除"), () =>
                {
                    if (uidPendingConfirm != "clear")
                    {
                        uidPendingConfirm = "clear";
                        SetStatus(
                            T("再次点击以删除 AsraTest.ini 与 AsraBound.ini（下次启动 MOD 将自动生成新 UID）。",
                              "Click again to delete AsraTest.ini and AsraBound.ini (the MOD will generate a new UID on next launch).",
                              "もう一度押すと AsraTest.ini と AsraBound.ini を削除します（次回起動時に新規生成されます）。"),
                            InfoBarSeverity.Warning);
                        Refresh();
                        return Task.CompletedTask;
                    }
                    uidPendingConfirm = null;
                    Rance10UidManager.ClearUid(game);
                    lastLoadedUid = "";
                    uidInputBox.Text = "";
                    SetStatus(
                        T("已清除 UID 文件。", "UID files cleared.", "UIDファイルを削除しました。"),
                        InfoBarSeverity.Success);
                    Refresh();
                    return Task.CompletedTask;
                });

                uidActionsCard.Children.Add(Split(uidInputBox, uidSaveBtn, 260));
                uidActionsCard.Children.Add(Split(uidCopyBtn, uidGenerateBtn, 260));
                uidActionsCard.Children.Add(Split(uidResetBindBtn, uidClearBtn, 260));
                uidPageStack.Children.Add(Group(uidActionsCard));
            }
        }

        Refresh();
        void RootChanged(XamlRoot sender, XamlRootChangedEventArgs args) => FitDialog();
        root.Changed += RootChanged;
        try
        {
            await dialog.ShowAsync();
        }
        finally
        {
            root.Changed -= RootChanged;
        }
    }

    private static string OverlayErrorMessage(string lang, Exception error)
    {
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        if (error is AggregateException { InnerException: { } failure })
            return OverlayErrorMessage(lang, failure) + " " + T(
                "未能完整恢复原文件。恢复文件已保留，请查看错误详情。",
                "The original files could not all be restored. Recovery files were kept; see error details.",
                "元のファイルをすべて復元できませんでした。復旧用ファイルは保持されています。エラーの詳細を確認してください。");

        return error switch
        {
            Rance10UidConflictException =>
                T("AsraTest.ini 包含 System 4 启动配置，为防损坏未执行写入。",
                    "AsraTest.ini contains a System 4 launch config and was not modified.",
                    "AsraTest.ini はSystem 4起動設定のため変更されませんでした。"),
            GameInstanceBusyException =>
                T("游戏正在运行或正在执行其他操作，请先关闭游戏后重试。",
                    "The game is currently running or busy. Close the game and try again.",
                    "ゲームが実行中または処理中です。終了してからもう一度お試しください。"),
            UnauthorizedAccessException or IOException { HResult: unchecked((int)0x80070005) or unchecked((int)0x80070020) or unchecked((int)0x80070021) } =>
                T("文件被占用或没有访问权限。请关闭正在使用该文件的程序，或检查文件权限后重试。",
                    "A file is in use or access was denied. Close the program using the file or check its permissions and try again.",
                    "ファイルが使用中か、アクセスが拒否されました。使用中のアプリを閉じるか、アクセス権を確認して、もう一度お試しください。"),
            FileNotFoundException or DirectoryNotFoundException =>
                T("找不到所需的文件或文件夹。请检查路径后重试。",
                    "A required file or folder is missing. Check the path and try again.",
                    "必要なファイルまたはフォルダーが見つかりません。パスを確認して、もう一度お試しください。"),
            IOException { HResult: unchecked((int)0x80070027) or unchecked((int)0x80070070) } =>
                T("磁盘空间不足。请释放空间后重试。", "Not enough disk space. Free up space and try again.",
                    "ディスクの空き容量が不足しています。空き容量を確保して、もう一度お試しください。"),
            HttpRequestException or OperationCanceledException or System.Net.Sockets.SocketException =>
                T("无法连接下载服务。请检查网络连接，稍后重试。",
                    "Could not reach the download service. Check your connection and try again.",
                    "ダウンロードサービスに接続できませんでした。ネットワーク接続を確認して、もう一度お試しください。"),
            IOException when error.Message.StartsWith("SHA-256 mismatch:", StringComparison.Ordinal) =>
                T("文件校验失败（SHA-256 不匹配）。请重新下载后重试。",
                    "File verification failed (SHA-256 mismatch). Download the file again and retry.",
                    "ファイルの検証に失敗しました（SHA-256 が一致しません）。再ダウンロードして、もう一度お試しください。"),
            _ => T("操作失败。请查看错误详情。", "The operation failed. See error details.",
                "操作に失敗しました。エラーの詳細を確認してください。"),
        };
    }

    private static Style ResourceStyle(string key) => (Style)Application.Current.Resources[key];

    private static TextBlock Body(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };

    private static TextBlock Heading(string text, string style = "HubCardTitle") =>
        new() { Text = text, TextWrapping = TextWrapping.Wrap, Style = ResourceStyle(style) };

    private static Border Badge(TextBlock text) => new() { Style = ResourceStyle("HubBadge"), Child = text };

    private static Grid Split(FrameworkElement leading, FrameworkElement trailing, double breakpoint)
    {
        var grid = new Grid { ColumnSpacing = 8, RowSpacing = 4 };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        grid.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        grid.Children.Add(leading);
        grid.Children.Add(trailing);

        void Arrange(bool narrow)
        {
            Grid.SetRow(trailing, narrow ? 1 : 0);
            Grid.SetColumn(trailing, narrow ? 0 : 1);
        }

        Arrange(false);
        grid.SizeChanged += (_, args) => Arrange(args.NewSize.Width < breakpoint);
        return grid;
    }

    private static StackPanel Section(string heading, string? description = null)
    {
        var section = new StackPanel { Spacing = 6 };
        section.Children.Add(Heading(heading));
        if (description is not null)
            section.Children.Add(Body(description));
        return section;
    }
}
