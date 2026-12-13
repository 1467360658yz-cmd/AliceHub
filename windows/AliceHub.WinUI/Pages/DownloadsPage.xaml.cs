using AliceHub.Core;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI.Pages;

public sealed partial class DownloadsPage : Page
{
    private sealed record Row(OnlineInstallTask Task, ProgressBar Progress, TextBlock Status);

    private readonly DispatcherQueueTimer _timer;
    private List<Row> _rows = [];
    private OnlineInstallQueue? _renderedQueue;

    public DownloadsPage()
    {
        InitializeComponent();
        HeaderTitle.Text = T("下载任务", "Downloads", "ダウンロード");
        _timer = DispatcherQueue.CreateTimer();
        _timer.Interval = TimeSpan.FromMilliseconds(500);
        _timer.Tick += (_, _) => RefreshTasks();
        Loaded += (_, _) => { RefreshTasks(); _timer.Start(); };
        Unloaded += (_, _) => _timer.Stop();
    }

    private static string T(string zh, string en, string ja) =>
        Strings.T(Strings.ResolveLanguage(App.Settings.Language), zh, en, ja);

    private void RefreshTasks()
    {
        OnlineInstallQueue queue = App.Downloads;
        var tasks = queue.Snapshot();
        if (_renderedQueue != queue || tasks.Count != _rows.Count ||
            tasks.Where((task, i) => task.Id != _rows[i].Task.Id || task.State != _rows[i].Task.State).Any())
        {
            _renderedQueue = queue;
            _rows = [];
            TaskList.Children.Clear();
            foreach (var task in tasks)
                _rows.Add(AddTask(task, queue));
            if (tasks.Count == 0)
                TaskList.Children.Add(new TextBlock { Text = T("暂无下载任务。", "No download tasks.", "ダウンロードはありません。") });
        }

        for (int i = 0; i < tasks.Count; i++)
        {
            var task = tasks[i];
            var row = _rows[i];
            row.Progress.IsIndeterminate = task.State is OnlineInstallState.Preparing or OnlineInstallState.Installing ||
                (task.State == OnlineInstallState.Downloading && task.TotalBytes == 0);
            row.Progress.Value = task.TotalBytes > 0 ? 100.0 * task.DownloadedBytes / task.TotalBytes : 0;
            row.Status.Text = (task.Retry is { } retry ? RetryLabel(retry) : StateLabel(task.State)) +
                (task.TotalBytes > 0 ? $" · {OnlineInstallMetadata.FormatSize(task.DownloadedBytes)} / {OnlineInstallMetadata.FormatSize(task.TotalBytes)}" : "") +
                (task.FailedAtLowSpeed ? " · " + T(
                    "连接速度持续过低，下载已停止。请在网络好转后重试。",
                    "The download stopped because the connection stayed too slow. Retry when it improves.",
                    "通信速度が低い状態が続いたため、ダウンロードを停止しました。接続が改善してから再試行してください。")
                : task.UnreadableExistingItem is { } item ? " · " + T(
                    $"无法读取现有游戏文件或存档（{item}）。请关闭正在使用它的程序，检查读取权限后重试。",
                    $"Could not read an existing game file or save ({item}). Close any program using it, check read permissions, and retry.",
                    $"既存のゲームファイルまたはセーブ（{item}）を読み取れませんでした。使用中のプログラムを閉じ、読み取り権限を確認してから再試行してください。")
                : task.NeedsLinkedReinstallConfirmation ? " · " + T(
                    "将关联更换为库内副本需要确认。请选择重试以查看详情。",
                    "Replacing the library link requires confirmation. Select Retry to review the change.",
                    "ライブラリのリンクを置き換えるには確認が必要です。再試行を選んで内容を確認してください。")
                : task.Error is not null ? " · " + T(
                    "请检查网络、可用空间和目录权限后重试。",
                    "Check your connection, available space, and folder permissions, then try again.",
                    "接続、空き容量、フォルダーの権限を確認して再試行してください。") : "");
        }
    }

    private Row AddTask(OnlineInstallTask task, OnlineInstallQueue queue)
    {
        var body = new StackPanel { Spacing = 8 };
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var title = new TextBlock
        {
            Text = GameCatalogMetadata.GetDisplayTitle(task.Slug, task.Title, lang),
            TextWrapping = TextWrapping.Wrap,
            Style = (Style)Application.Current.Resources["HubCardTitle"],
        };
        var progress = new ProgressBar();
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var controls = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        body.Children.Add(title);
        body.Children.Add(progress);
        body.Children.Add(status);
        body.Children.Add(controls);
        TaskList.Children.Add(new Border { Style = (Style)Application.Current.Resources["HubCard"], Child = body });

        if (task.State is OnlineInstallState.Downloading or OnlineInstallState.Reconnecting or
            OnlineInstallState.Queued or OnlineInstallState.Preparing)
            AddAction(T("暂停", "Pause", "一時停止"), queue.Pause);
        if (task.State == OnlineInstallState.Paused)
            AddAction(T("继续", "Resume", "再開"), queue.Resume, needsOnline: true);
        if (task.State == OnlineInstallState.Failed)
            AddAction(T("重试", "Retry", "再試行"), queue.Resume, needsOnline: true,
                confirmLink: task.NeedsLinkedReinstallConfirmation);
        if (task.State is OnlineInstallState.Installed or OnlineInstallState.Canceled)
            AddAction(T("移除记录", "Dismiss", "履歴から削除"), queue.Dismiss);
        else if (task.State is not (OnlineInstallState.Installing or OnlineInstallState.Canceling))
            AddAction(T("取消", "Cancel", "キャンセル"), queue.Cancel);

        return new Row(task, progress, status);

        void AddAction(string label, Action<Guid> action, bool needsOnline = false, bool confirmLink = false)
        {
            var button = new Button
            {
                Content = label,
                Style = (Style)Application.Current.Resources["HubSecondaryButton"],
            };
            button.Click += async (_, _) =>
            {
                if (needsOnline && !App.Settings.OnlineFeaturesEnabled)
                {
                    App.MainAppWindow?.NavigateToSettings();
                    return;
                }
                try
                {
                    if (confirmLink)
                    {
                        button.IsEnabled = false;
                        var (proceed, consent) = await StorePage.ConfirmLinkedReinstallAsync(XamlRoot, queue, task.Slug);
                        if (proceed && queue == App.Downloads && App.StorageOperations.CurrentCount != 0)
                            queue.Resume(task.Id, consent);
                    }
                    else if (queue == App.Downloads)
                        action(task.Id);
                    RefreshTasks();
                }
                catch (Exception ex)
                {
                    System.Diagnostics.Trace.TraceError(ex.ToString());
                    App.MainAppWindow?.ShowBanner(T("无法更改下载任务。", "Could not change the download task.",
                        "ダウンロードタスクを変更できませんでした。"), isError: true);
                }
                finally { if (confirmLink) button.IsEnabled = true; }
            };
            controls.Children.Add(button);
        }
    }

    private static string RetryLabel(OnlineInstallRetry retry)
    {
        double seconds = Math.Ceiling(retry.Remaining.TotalSeconds);
        string reason = retry.IsLowSpeed ? T("连接速度过低", "Slow connection", "通信速度が低下しています") + " · " : "";
        return reason + (seconds > 0
            ? T($"第 {retry.Attempt} 次重连将在 {seconds:0} 秒后开始", $"Reconnect {retry.Attempt} in {seconds:0} s", $"{seconds:0} 秒後に再接続（{retry.Attempt} 回目）")
            : T($"正在第 {retry.Attempt} 次重连", $"Reconnecting (attempt {retry.Attempt})", $"再接続中（{retry.Attempt} 回目）"));
    }

    private static string StateLabel(OnlineInstallState state) => state switch
    {
        OnlineInstallState.Queued => T("已排队", "Queued", "待機中"),
        OnlineInstallState.Downloading => T("正在下载", "Downloading", "ダウンロード中"),
        OnlineInstallState.Pausing => T("正在暂停", "Pausing", "一時停止中"),
        OnlineInstallState.Paused => T("已暂停", "Paused", "一時停止"),
        OnlineInstallState.Canceling => T("正在取消", "Canceling", "キャンセル中"),
        OnlineInstallState.Preparing => T("正在验证和解包", "Verifying and unpacking", "検証・展開中"),
        OnlineInstallState.Installing => T("正在安装", "Installing", "インストール中"),
        OnlineInstallState.Installed => T("已安装", "Installed", "インストール済み"),
        OnlineInstallState.Failed => T("失败", "Failed", "失敗"),
        OnlineInstallState.Canceled => T("已取消", "Canceled", "キャンセル済み"),
        _ => state.ToString(),
    };
}
