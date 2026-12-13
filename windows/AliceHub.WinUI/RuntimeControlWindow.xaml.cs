using AliceHub.Core;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Graphics;

namespace AliceHub.WinUI;

public sealed partial class RuntimeControlWindow : Window
{
    private const int ExpandedWidth = 392;
    private const int ExpandedHeight = 620;
    private const int CompactWidth = 360;
    private const int CompactHeight = 114;

    private readonly RuntimeGameSession _session;
    private readonly DispatcherTimer _pollTimer;
    private readonly Dictionary<int, ToggleSwitch> _lockToggles = new();

    private bool _isCollapsed;
    private bool _suppressEvents;
    private bool _pollInFlight;
    private bool _isClosed;
    private string? _renderedGameId;
    private int _currentLockMask;

    public RuntimeControlWindow(RuntimeGameSession session)
    {
        _session = session;
        InitializeComponent();

        ConfigureWindowChrome();
        ApplyLocalization(App.Language);
        InitializeControlsFromSession();

        _pollTimer = new DispatcherTimer
        {
            Interval = TimeSpan.FromMilliseconds(500),
        };
        _pollTimer.Tick += async (_, _) => await PollLiveStateAsync();

        Closed += OnWindowClosed;

        if (_session.SupportsRuntimeIpc)
        {
            _pollTimer.Start();
            _ = PollLiveStateAsync();
        }
    }

    public string LaunchId => _session.LaunchId;
    public string InstanceId => _session.InstanceId;

    public void ApplyTheme(string? theme)
    {
        RootGrid.RequestedTheme = (theme ?? "system").Trim().ToLowerInvariant() switch
        {
            "light" => ElementTheme.Light,
            "dark" => ElementTheme.Dark,
            _ => ElementTheme.Default,
        };
    }

    private void ConfigureWindowChrome()
    {
        ExtendsContentIntoTitleBar = true;
        SetTitleBar(HeaderBar);

        if (AppWindow.Presenter is OverlappedPresenter presenter)
        {
            presenter.IsAlwaysOnTop = true;
            presenter.IsMaximizable = false;
            presenter.IsMinimizable = false;
            presenter.IsResizable = true;
        }

        AppWindow.Resize(new SizeInt32(ExpandedWidth, ExpandedHeight));

        if (_session.Preferences.OverlayLeft is double left &&
            _session.Preferences.OverlayTop is double top &&
            left >= 0 && top >= 0)
        {
            try
            {
                AppWindow.Move(new PointInt32((int)Math.Round(left), (int)Math.Round(top)));
            }
            catch
            {
                // Ignore out-of-bounds saved position on changed monitor layout.
            }
        }
    }

    internal void RefreshLanguage(string lang)
    {
        ApplyLocalization(lang);
        FeedbackBar.IsOpen = false;
        RebuildGameSpecificControls(ModifierGameCatalog.FindByGameId(_renderedGameId));
        _ = PollLiveStateAsync();
    }

    private void ApplyLocalization(string lang)
    {
        Title = Strings.T(lang, $"运行时控制 · {_session.Game.Title}", $"Runtime Controls · {_session.Game.Title}", $"実行時コントロール · {_session.Game.Title}");
        GameTitleText.Text = _session.Game.Title;
        EngineBadgeText.Text = _session.Game.EngineDisplayName;
        InstanceIdText.Text = _session.InstanceId;

        CollapseToggleButton.Content = _isCollapsed
            ? Strings.T(lang, "展开", "Expand", "展開")
            : Strings.T(lang, "收起", "Compact", "折りたたむ");
        CloseOverlayButton.Content = Strings.T(lang, "关闭", "Close", "閉じる");

        PlaybackSectionTitle.Text = Strings.T(lang, "快进与跳片", "Fast-Forward & Movie Skip", "早送りと動画スキップ");
        CtrlSkipTitle.Text = Strings.T(lang, "Ctrl 快进", "Ctrl Fast-Forward", "Ctrl 早送り");
        CtrlSkipSubtitle.Text = _session.SupportsSpeedAndSkip
            ? Strings.T(lang, "持续模拟 Ctrl 加速文本与演出", "Hold virtual Ctrl to fast-forward text", "仮想 Ctrl を押し続けてテキストを早送りします")
            : Strings.T(lang, "当前引擎不支持实时快进 IPC", "Live fast-forward IPC is not available for this engine", "このエンジンは実行中の早送り制御に対応していません");
        CompactCtrlSkipButton.Content = Strings.T(lang, "Ctrl 快进", "Ctrl Skip", "Ctrl 早送り");

        SpeedTitle.Text = Strings.T(lang, "游戏速度", "Game Speed", "ゲーム速度");
        ResetSpeedButton.Content = "100%";

        MovieSkipTitle.Text = Strings.T(lang, "视频跳片", "Movie Skip", "動画スキップ");
        MovieSkipButton.Content = Strings.T(lang, "跳过视频", "Skip Movie", "動画をスキップ");
        CompactMovieSkipButton.Content = Strings.T(lang, "跳片", "Skip Movie", "動画をスキップ");
        MovieStatusText.Text = _session.SupportsMovieSkip
            ? Strings.T(lang, "当前无视频播放", "No active movie playback", "再生中の動画はありません")
            : Strings.T(lang, "当前引擎不支持视频跳片 IPC", "Movie skip IPC is not available for this engine", "このエンジンは実行中の動画スキップに対応していません");

        AutoOpenTitle.Text = Strings.T(lang, "此实例启动时自动打开控制浮窗", "Auto-open controls for this instance", "このインスタンスの起動時にコントロールを自動で開く");

        LiveStateSectionTitle.Text = Strings.T(lang, "实时状态反馈", "Live VM Feedback", "VM のリアルタイム状態");
        LiveStateSummaryText.Text = _session.SupportsRuntimeIpc
            ? Strings.T(lang, "正在连接运行中的游戏引擎...", "Connecting to running game engine...", "実行中のゲームエンジンに接続しています…")
            : Strings.T(lang, "System 1–3 当前仅支持基础启动，无实时内存修改。", "System 1–3 runs without live VM modifier IPC.", "System 1–3 は VM のリアルタイム変更に対応していません。");

        LocksSectionTitle.Text = Strings.T(lang, "实时锁定", "Live Locks", "リアルタイム固定");
        DisableAllLocksButton.Content = Strings.T(lang, "全部关闭", "Disable All", "すべて解除");

        ActionsSectionTitle.Text = Strings.T(lang, "快捷修改与作弊码", "Quick Actions & Cheat Codes", "クイック操作とチートコード");
        CheatCodeBox.PlaceholderText = Strings.T(lang, "输入作弊码（如 whosyourdaddy）", "Enter cheat code...", "チートコードを入力…");
        ApplyCheatCodeButton.Content = Strings.T(lang, "执行", "Apply", "適用");

        RestartGameButton.Content = Strings.T(lang, "重启游戏", "Restart Game", "ゲームを再起動");
        ConnectionStatusText.Text = _session.SupportsRuntimeIpc
            ? Strings.T(lang, "连接中...", "Connecting...", "接続中…")
            : Strings.T(lang, "运行中", "Running", "実行中");
    }

    private void InitializeControlsFromSession()
    {
        _suppressEvents = true;
        try
        {
            AutoOpenToggle.IsOn = _session.Preferences.FloatingControlsEnabled;
            int speed = RuntimeControlPreferences.ClampSpeed(_session.Preferences.GameSpeedPercent);
            SpeedSlider.Value = speed;
            SpeedValueText.Text = $"{speed}%";
            CompactSpeedText.Text = $"{speed}%";

            CtrlSkipToggle.IsEnabled = _session.SupportsSpeedAndSkip;
            CompactCtrlSkipButton.IsEnabled = _session.SupportsSpeedAndSkip;
            SpeedPanel.Visibility = _session.SupportsSpeedAndSkip ? Visibility.Visible : Visibility.Collapsed;
            MovieSkipPanel.Visibility = _session.SupportsMovieSkip ? Visibility.Visible : Visibility.Collapsed;
            RestartGameButton.IsEnabled = _session.SupportsRuntimeIpc;

            if (_session.Game.Engine == GameEngine.System35)
                _currentLockMask = _session.Preferences.System35LockMask;
        }
        finally
        {
            _suppressEvents = false;
        }
    }

    private async Task PollLiveStateAsync()
    {
        if (_isClosed || _pollInFlight || _session.Client is null)
            return;

        if (!_session.IsAlive)
        {
            Close();
            return;
        }

        _pollInFlight = true;
        try
        {
            var snapshot = await _session.Client.GetStateAsync();
            if (_isClosed)
                return;

            string lang = Strings.ResolveLanguage(App.Settings.Language);
            if (snapshot is null)
            {
                ConnectionStatusText.Text = Strings.T(lang, "等待引擎响应...", "Waiting for engine...", "エンジンの応答を待っています…");
                return;
            }

            ConnectionStatusText.Text = Strings.T(lang, "已连接", "Connected", "接続済み");
            DetectedGameIdText.Text = string.IsNullOrWhiteSpace(snapshot.GameId)
                ? snapshot.Engine
                : $"{snapshot.Engine} · {snapshot.GameId}";

            _suppressEvents = true;
            try
            {
                if (_session.SupportsSpeedAndSkip)
                {
                    CtrlSkipToggle.IsOn = snapshot.CtrlSkipEnabled;
                    CompactCtrlSkipButton.IsChecked = snapshot.CtrlSkipEnabled;

                    int speed = RuntimeControlPreferences.ClampSpeed(snapshot.SpeedPercent);
                    if ((int)Math.Round(SpeedSlider.Value) != speed)
                        SpeedSlider.Value = speed;
                    SpeedValueText.Text = $"{speed}%";
                    CompactSpeedText.Text = $"{speed}%";
                }

                if (_session.SupportsMovieSkip)
                {
                    MovieSkipButton.IsEnabled = snapshot.MovieActive;
                    CompactMovieSkipButton.IsEnabled = snapshot.MovieActive;
                    MovieStatusText.Text = snapshot.MovieActive
                        ? Strings.T(lang, $"视频播放中 (#{snapshot.MoviePlaybackSeq})，可立即跳过", $"Movie playing (#{snapshot.MoviePlaybackSeq}) — ready to skip", $"動画を再生中 (#{snapshot.MoviePlaybackSeq}) · スキップできます")
                        : Strings.T(lang, "当前无视频播放", "No active movie playback", "再生中の動画はありません");
                }
            }
            finally
            {
                _suppressEvents = false;
            }

            LiveStateSummaryText.Text = RuntimeControlText.FormatLiveStateSummary(snapshot, lang);
            UpdateGameSpecificUi(snapshot.GameId, snapshot.LockMask);
        }
        finally
        {
            _pollInFlight = false;
        }
    }

    private void UpdateGameSpecificUi(string? gameId, int lockMask)
    {
        _currentLockMask = lockMask;
        var def = ModifierGameCatalog.FindByGameId(gameId);

        if (!string.Equals(_renderedGameId, def?.GameId, StringComparison.OrdinalIgnoreCase))
        {
            _renderedGameId = def?.GameId;
            RebuildGameSpecificControls(def);
        }

        if (def is null)
            return;

        _suppressEvents = true;
        try
        {
            foreach (var kv in _lockToggles)
                kv.Value.IsOn = (lockMask & kv.Key) != 0;
        }
        finally
        {
            _suppressEvents = false;
        }
    }

    private void RebuildGameSpecificControls(ModifierGameDefinition? def)
    {
        _lockToggles.Clear();
        LocksListPanel.Children.Clear();
        QuickActionsPanel.Children.Clear();

        if (def is null)
        {
            LocksCard.Visibility = Visibility.Collapsed;
            ActionsCard.Visibility = Visibility.Collapsed;
            return;
        }

        if (def.Locks.Count > 0)
        {
            foreach (var lockItem in def.Locks)
            {
                var row = new Grid { ColumnSpacing = 8 };
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

                var label = new TextBlock
                {
                    Text = lockItem.GetTitle(App.Language),
                    FontSize = 12,
                    TextWrapping = TextWrapping.Wrap,
                    VerticalAlignment = VerticalAlignment.Center,
                };
                Grid.SetColumn(label, 0);

                var toggle = new ToggleSwitch
                {
                    MinWidth = 0,
                    OnContent = "",
                    OffContent = "",
                    IsOn = (_currentLockMask & lockItem.Bit) != 0,
                    Tag = lockItem.Bit,
                };
                toggle.Toggled += LockToggle_Toggled;
                Grid.SetColumn(toggle, 1);

                row.Children.Add(label);
                row.Children.Add(toggle);
                LocksListPanel.Children.Add(row);
                _lockToggles[lockItem.Bit] = toggle;
            }
            LocksCard.Visibility = Visibility.Visible;
        }
        else
        {
            LocksCard.Visibility = Visibility.Collapsed;
        }

        bool hasActions = def.QuickActions.Count > 0 || def.SupportsCheatCodes;
        if (hasActions)
        {
            foreach (var actionItem in def.QuickActions)
            {
                var btn = new Button
                {
                    Content = actionItem.GetTitle(App.Language),
                    HorizontalAlignment = HorizontalAlignment.Stretch,
                    Style = (Style)Application.Current.Resources["HubSecondaryButton"],
                    Tag = actionItem,
                };
                btn.Click += QuickActionButton_Click;
                QuickActionsPanel.Children.Add(btn);
            }
            CheatCodePanel.Visibility = def.SupportsCheatCodes ? Visibility.Visible : Visibility.Collapsed;
            ActionsCard.Visibility = Visibility.Visible;
        }
        else
        {
            ActionsCard.Visibility = Visibility.Collapsed;
        }
    }

    private void ShowFeedback(string message, InfoBarSeverity severity = InfoBarSeverity.Informational)
    {
        FeedbackBar.Message = message;
        FeedbackBar.Severity = severity;
        FeedbackBar.IsOpen = true;
    }

    private async void CtrlSkipToggle_Toggled(object sender, RoutedEventArgs e)
    {
        if (_suppressEvents || _session.Client is null)
            return;
        bool target = CtrlSkipToggle.IsOn;
        var applied = await _session.Client.SetCtrlSkipAsync(target);
        if (applied is bool actual)
        {
            _suppressEvents = true;
            CtrlSkipToggle.IsOn = actual;
            CompactCtrlSkipButton.IsChecked = actual;
            _suppressEvents = false;
        }
    }

    private async void CompactCtrlSkipButton_Click(object sender, RoutedEventArgs e)
    {
        if (_suppressEvents || _session.Client is null)
            return;
        bool target = CompactCtrlSkipButton.IsChecked == true;
        var applied = await _session.Client.SetCtrlSkipAsync(target);
        if (applied is bool actual)
        {
            _suppressEvents = true;
            CtrlSkipToggle.IsOn = actual;
            CompactCtrlSkipButton.IsChecked = actual;
            _suppressEvents = false;
        }
    }

    private async void SpeedSlider_ValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (_suppressEvents)
            return;

        int speed = RuntimeControlPreferences.ClampSpeed((int)Math.Round(e.NewValue));
        SpeedValueText.Text = $"{speed}%";
        CompactSpeedText.Text = $"{speed}%";
        _session.Preferences.GameSpeedPercent = speed;
        _session.SavePreferences();

        if (_session.Client is not null)
            await _session.Client.SetSpeedAsync(speed);
    }

    private void ResetSpeedButton_Click(object sender, RoutedEventArgs e)
    {
        SpeedSlider.Value = RuntimeControlPreferences.DefaultSpeedPercent;
    }

    private async void MovieSkipButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null)
            return;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var result = await _session.Client.RequestMovieSkipAsync();
        if (result is not null && result.Requested)
        {
            ShowFeedback(Strings.T(lang, "已发送跳过视频指令", "Movie skip requested", "動画スキップを要求しました"), InfoBarSeverity.Success);
        }
        else
        {
            ShowFeedback(Strings.T(lang, "当前没有正在播放的视频", "No active movie to skip", "スキップできる再生中の動画がありません"), InfoBarSeverity.Informational);
        }
    }

    private void AutoOpenToggle_Toggled(object sender, RoutedEventArgs e)
    {
        if (_suppressEvents)
            return;
        _session.Preferences.FloatingControlsEnabled = AutoOpenToggle.IsOn;
        _session.SavePreferences();
    }

    private async void LockToggle_Toggled(object sender, RoutedEventArgs e)
    {
        if (_suppressEvents || _session.Client is null || sender is not ToggleSwitch { Tag: int bit } toggle)
            return;

        string gameId = _renderedGameId ?? string.Empty;
        if (string.IsNullOrWhiteSpace(gameId))
            return;

        int nextMask = toggle.IsOn ? (_currentLockMask | bit) : (_currentLockMask & ~bit);
        await ApplyLockMaskAsync(gameId, nextMask);
    }

    private async void DisableAllLocksButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null || string.IsNullOrWhiteSpace(_renderedGameId))
            return;
        await ApplyLockMaskAsync(_renderedGameId, 0);
    }

    private async Task ApplyLockMaskAsync(string gameId, int mask)
    {
        if (_session.Client is null)
            return;

        var applied = await _session.Client.SetGameLocksAsync(gameId, mask);
        if (applied is int actual)
        {
            _currentLockMask = actual;
            if (_session.Game.Engine == GameEngine.System35)
            {
                _session.Preferences.System35LockMask = actual;
                _session.SavePreferences();
            }
            UpdateGameSpecificUi(gameId, actual);
        }
    }

    private async void QuickActionButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null || sender is not Button { Tag: ModifierActionItem item })
            return;

        bool ok = false;
        if (item.System4Action is not null)
            ok = await _session.Client.ApplySystem4ActionAsync(item.System4Action);
        else if (!string.IsNullOrWhiteSpace(item.System35Action))
            ok = await _session.Client.ApplySystem35ActionAsync(item.System35Action);

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ShowFeedback(
            ok ? item.GetDone(lang) : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "操作を適用できませんでした"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private async void ApplyCheatCodeButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null)
            return;
        string code = CheatCodeBox.Text?.Trim() ?? string.Empty;
        if (string.IsNullOrEmpty(code))
            return;

        bool ok = await _session.Client.ApplySystem4ActionAsync(new Dictionary<string, object?> { ["cheatCode"] = code });
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ShowFeedback(
            ok ? Strings.T(lang, $"已执行作弊码：{code}", $"Applied cheat code: {code}", $"チートコードを適用しました：{code}")
               : Strings.T(lang, "作弊码发送失败", "Failed to send cheat code", "チートコードを送信できませんでした"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private async void RestartGameButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null)
            return;
        bool ok = await _session.Client.RestartGameAsync();
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ShowFeedback(
            ok ? Strings.T(lang, "已发送重启指令", "Restart requested", "再起動を要求しました")
               : Strings.T(lang, "重启指令发送失败", "Failed to restart game", "ゲームの再起動を要求できませんでした"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private void CollapseToggleButton_Click(object sender, RoutedEventArgs e)
    {
        _isCollapsed = !_isCollapsed;
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        CollapseToggleButton.Content = _isCollapsed
            ? Strings.T(lang, "展开", "Expand", "展開")
            : Strings.T(lang, "收起", "Compact", "折りたたむ");

        CompactPillPanel.Visibility = _isCollapsed ? Visibility.Visible : Visibility.Collapsed;
        ExpandedScrollViewer.Visibility = _isCollapsed ? Visibility.Collapsed : Visibility.Visible;

        AppWindow.Resize(_isCollapsed
            ? new SizeInt32(CompactWidth, CompactHeight)
            : new SizeInt32(ExpandedWidth, ExpandedHeight));
    }

    private void CloseOverlayButton_Click(object sender, RoutedEventArgs e)
    {
        Close();
    }

    private void OnWindowClosed(object sender, WindowEventArgs args)
    {
        _isClosed = true;
        _pollTimer.Stop();
        try
        {
            var pos = AppWindow.Position;
            if (pos.X >= 0 && pos.Y >= 0)
            {
                _session.Preferences.OverlayLeft = pos.X;
                _session.Preferences.OverlayTop = pos.Y;
                _session.SavePreferences();
            }
        }
        catch
        {
            // Ignore position save failures on close.
        }
    }
}
