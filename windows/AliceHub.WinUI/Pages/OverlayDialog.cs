using AliceHub.Core;
using Microsoft.UI.Xaml;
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
        var installedText = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var statusText = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 8) };
        var planText = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var spinner = new ProgressRing { IsActive = false, Width = 20, Height = 20, Visibility = Visibility.Collapsed };
        var feedback = new StackPanel { Spacing = 8, Visibility = Visibility.Collapsed };
        feedback.Children.Add(statusText);
        feedback.Children.Add(spinner);
        var stack = new StackPanel { Spacing = 10, Padding = new Thickness(0, 0, 16, 0) };
        stack.Children.Add(installedText);
        var scroller = new ScrollViewer { Content = stack, VerticalScrollBarVisibility = ScrollBarVisibility.Auto };
        var content = new Grid { MaxHeight = 420 };
        content.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        content.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
        content.Children.Add(feedback);
        Grid.SetRow(scroller, 1);
        content.Children.Add(scroller);
        var dialog = new ContentDialog
        {
            XamlRoot = root,
            Title = patch ? T("无码补丁", "Uncensored Patch", "無修正パッチ") :
                titleId is not null && OverlayCatalog.IsTranslation(titleId) ?
                T("汉化补丁管理", "Translation Patch", "翻訳パッチ") : T("MOD 管理", "Manage MODs", "MOD 管理"),
            Content = content,
            CloseButtonText = T("关闭", "Close", "閉じる"),
        };
        var controls = new List<Control>();
        CancellationTokenSource? operation = null;
        var series = new ComboBox { Header = T("版本系列", "Series", "シリーズ"), MinWidth = 230 };
        var versions = new ComboBox { Header = T("版本", "Release", "リリース"), MinWidth = 230 };
        IReadOnlyList<OverlayRelease> releases = [];
        string[] groups = [];
        OverlayRelease[] visible = [];
        Button? installRelease = null;
        Button? installLatest = null;
        Button? restore = null;
        Button? installPatch = null;
        OverlayPlan? selectedPlan = null;
        OverlayPlan? latestPlan = null;

        void SetStatus(string message)
        {
            statusText.Text = message;
            feedback.Visibility = Visibility.Visible;
        }

        Button AddButton(string label, Func<Task> action)
        {
            var button = new Button { Content = label };
            button.Click += async (_, _) =>
            {
                try { await action(); }
                catch (Exception ex)
                {
                    SetStatus(T("操作失败：", "Operation failed: ", "操作に失敗しました: ") + ex.Message);
                }
            };
            controls.Add(button);
            stack.Children.Add(button);
            return button;
        }

        void Refresh()
        {
            OverlayVersion? installed = patch ? manager.InstalledPatch : manager.InstalledMod;
            bool unmanaged = patch && manager.HasUnmanagedPatch;
            installedText.Text = installed is not null
                ? T("已安装：", "Installed: ", "インストール済み: ") +
                    (installed.Group.Length > 0 ? installed.Group + " · " : "") + installed.Version
                : unmanaged ? T("检测到未受管理的补丁；AliceHub 不会修改它。",
                    "An unmanaged patch is present. AliceHub won't modify it.",
                    "管理対象外のパッチが見つかりました。AliceHub は変更しません。")
                : T("未安装", "Not installed", "未インストール");

            bool idle = operation is null;
            foreach (var control in controls)
                control.IsEnabled = idle;
            if (restore is not null)
                restore.IsEnabled = idle && installed is not null;
            if (installPatch is not null)
                installPatch.IsEnabled = idle && !unmanaged;
            if (installRelease is not null && installLatest is not null)
            {
                OverlayRelease? release = versions.SelectedIndex >= 0 && versions.SelectedIndex < visible.Length ?
                    visible[versions.SelectedIndex] : null;
                selectedPlan = release is not null ? OverlayCatalog.PlanSelected(releases, release, installed) : null;
                if (release is not null && installed is not null && release.Version == installed.Version &&
                    release.Group.Equals(installed.Group, StringComparison.OrdinalIgnoreCase) && release.Id == installed.ReleaseId)
                    selectedPlan = null;
                latestPlan = series.SelectedIndex >= 0 && series.SelectedIndex < groups.Length ?
                    OverlayCatalog.PlanLatest(releases, groups[series.SelectedIndex], installed) : null;
                installRelease.IsEnabled = idle && selectedPlan is not null;
                installLatest.IsEnabled = idle && latestPlan is not null;
                string notes = release?.Notes ?? "";
                if (notes.Length > 1000)
                    notes = notes[..1000] + "…";
                planText.Text = release is null ? "" :
                    selectedPlan is null
                    ? T("无需安装，或此增量补丁与当前版本不兼容。", "Already installed, or this incremental patch isn't compatible with the current version.",
                        "適用済み、または現在のバージョンと互換性のない差分パッチです。")
                    : T("安装顺序：", "Install order: ", "適用順序: ") +
                        string.Join(" → ", selectedPlan.Steps.Select(step => step.Version));
                if (notes.Length > 0)
                    planText.Text += "\n" + notes;
            }
            spinner.IsActive = !idle;
            spinner.Visibility = idle ? Visibility.Collapsed : Visibility.Visible;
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
                SetStatus(T("操作完成。", "Done.", "完了しました。"));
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
        dialog.Closing += (_, args) =>
        {
            if (operation is null)
                return;
            args.Cancel = true;
            operation.Cancel();
        };

        if (patch)
        {
            installPatch = AddButton(T("安装补丁", "Install patch", "パッチをインストール"), () =>
                RunAsync(async ct =>
                {
                    var release = await OverlayCatalog.FetchPatchAsync(Http, titleId!, ct);
                    await manager.InstallPatchAsync(Http, release, ct);
                }, installing));
            restore = AddButton(T("卸载补丁", "Uninstall patch", "パッチをアンインストール"), () =>
                RunAsync(manager.UninstallPatchAsync, restoring));
        }
        else
        {
            AddButton(T("安装本地压缩包…", "Install local archive…", "ローカルアーカイブをインストール…"), async () =>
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
            restore = AddButton(T("恢复原版", "Restore vanilla", "オリジナルに戻す"), () =>
                RunAsync(manager.RestoreVanillaAsync, restoring));

            if (OverlayCatalog.HasMods(titleId))
            {
                AddButton(T("浏览在线版本", "Browse online releases", "オンラインリリースを表示"), () =>
                    RunAsync(async ct =>
                    {
                        releases = await OverlayCatalog.FetchModsAsync(Http, titleId!, ct);
                        groups = releases.Select(r => r.Group).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
                        series.ItemsSource = groups.Select(g => g.Length > 0 ? g : T("默认", "Default", "既定")).ToArray();
                        int installedGroup = Array.FindIndex(groups, g => g.Equals(manager.InstalledMod?.Group, StringComparison.OrdinalIgnoreCase));
                        series.SelectedIndex = installedGroup >= 0 ? installedGroup : 0;
                        series.Visibility = versions.Visibility = Visibility.Visible;
                    }, T("正在读取目录…", "Loading catalog…", "カタログを読み込んでいます…")));

                series.Visibility = versions.Visibility = Visibility.Collapsed;
                controls.Add(series);
                controls.Add(versions);
                stack.Children.Add(series);
                stack.Children.Add(versions);
                stack.Children.Add(planText);
                series.SelectionChanged += (_, _) =>
                {
                    visible = series.SelectedIndex >= 0 && series.SelectedIndex < groups.Length ?
                        releases.Where(r => r.Group.Equals(groups[series.SelectedIndex], StringComparison.OrdinalIgnoreCase)).ToArray() : [];
                    versions.ItemsSource = visible.Select(r => r.Version + (r.IsPatch ?
                        T("（增量）", " (incremental)", "（差分）") : "")).ToArray();
                    versions.SelectedIndex = visible.Length > 0 ? 0 : -1;
                    Refresh();
                };
                versions.SelectionChanged += (_, _) => Refresh();

                Task InstallAsync(OverlayPlan? plan) => plan is null ? Task.CompletedTask :
                    RunAsync(ct => manager.InstallOnlineAsync(Http, plan,
                        new Progress<string>(version => SetStatus(installing + " " + version)), ct), installing);
                installRelease = AddButton(T("安装所选版本", "Install selected release", "選択したリリースをインストール"), () => InstallAsync(selectedPlan));
                installLatest = AddButton(T("更新至最新版本", "Update to latest", "最新版に更新"), () => InstallAsync(latestPlan));
            }
        }

        Refresh();
        await dialog.ShowAsync();
    }
}
