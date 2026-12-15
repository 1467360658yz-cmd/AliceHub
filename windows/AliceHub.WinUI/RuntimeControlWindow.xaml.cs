using System.Runtime.InteropServices;
using System.Text.Json;
using AliceHub.Core;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Graphics;

namespace AliceHub.WinUI;

public sealed partial class RuntimeControlWindow : Window
{
    private const double DefaultCaptionInsetWidth = 48;

    private readonly RuntimeGameSession _session;
    private readonly DispatcherTimer _pollTimer;
    private readonly Dictionary<int, ToggleSwitch> _lockToggles = new();
    private readonly Dictionary<string, TextBox> _resourceInputs = new(StringComparer.Ordinal);
    private readonly Dictionary<string, TextBox> _charInputs = new(StringComparer.Ordinal);
    private readonly List<(int Index, string Label, Dictionary<string, int> Values)> _liveCharacters = new();

    private bool _isCollapsed;
    private bool _suppressEvents = true;
    private bool _pollInFlight;
    private bool _isClosed;
    private string? _renderedGameId;
    private ModifierGameDefinition? _renderedDef;
    private int _currentLockMask;
    private int _selectedCharTarget = -1;
    private (int Font, int Scrollbar)? _pendingUiScale;
    private bool _uiScaleSending;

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
    }

    internal void StartPolling()
    {
        if (!_isClosed && _session.SupportsRuntimeIpc)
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

        if (AppWindowTitleBar.IsCustomizationSupported())
        {
            AppWindowTitleBar titleBar = AppWindow.TitleBar;
            titleBar.ButtonBackgroundColor = Microsoft.UI.Colors.Transparent;
            titleBar.ButtonInactiveBackgroundColor = Microsoft.UI.Colors.Transparent;
        }

        RootGrid.Loaded += (_, _) => UpdateHeaderCaptionInset();
        RootGrid.SizeChanged += (_, _) => UpdateHeaderCaptionInset();
        UpdateHeaderCaptionInset();

        FitWindow(restorePosition: true);
    }

    [DllImport("user32.dll")]
    private static extern uint GetDpiForWindow(nint hwnd);

    private void FitWindow(bool restorePosition = false)
    {
        var position = AppWindow.Position;
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Nearest);
        if (restorePosition && _session.Preferences.OverlayLeft is double left &&
            _session.Preferences.OverlayTop is double top)
        {
            position = new PointInt32((int)Math.Round(left), (int)Math.Round(top));
            area = DisplayArea.GetFromPoint(position, DisplayAreaFallback.Nearest);
        }

        // WorkArea is display-relative, while AppWindow.Position uses screen coordinates.
        var work = area.WorkArea;
        var bounds = area.OuterBounds;
        var desktop = new System.Drawing.Rectangle(bounds.X + work.X, bounds.Y + work.Y, work.Width, work.Height);
        void Place(uint dpi)
        {
            var rect = RuntimeControlLayout.Fit(desktop, position.X, position.Y, dpi, _isCollapsed);
            AppWindow.MoveAndResize(new RectInt32(rect.X, rect.Y, rect.Width, rect.Height));
        }

        // XamlRoot may not exist yet. Restoring to a different monitor can change the window DPI.
        nint hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        uint dpi = GetDpiForWindow(hwnd);
        Place(dpi);
        uint targetDpi = GetDpiForWindow(hwnd);
        if (targetDpi != dpi)
            Place(targetDpi);
    }

    private void UpdateHeaderCaptionInset()
    {
        try
        {
            double scale = RootGrid.XamlRoot?.RasterizationScale ?? 1.0;
            if (scale <= 0)
                scale = 1.0;
            double captionWidth = AppWindowTitleBar.IsCustomizationSupported()
                ? Math.Max(DefaultCaptionInsetWidth, Math.Ceiling(AppWindow.TitleBar.RightInset / scale))
                : DefaultCaptionInsetWidth;
            RightCaptionInsetColumn.Width = new GridLength(captionWidth);
        }
        catch
        {
            RightCaptionInsetColumn.Width = new GridLength(DefaultCaptionInsetWidth);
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
        string displayTitle = _session.Game.GetDisplayTitle(lang);
        Title = Strings.T(lang, $"运行时控制 · {displayTitle}", $"Runtime Controls · {displayTitle}", $"実行時コントロール · {displayTitle}");
        GameTitleText.Text = displayTitle;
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

        UiScaleSectionTitle.Text = Strings.T(lang, "界面缩放", "UI Scale", "UI スケール");
        FontScaleTitle.Text = Strings.T(lang, "文本缩放", "Text Scale", "テキスト倍率");
        ScrollbarScaleTitle.Text = Strings.T(lang, "滚动条缩放", "Scrollbar Scale", "スクロールバー倍率");
        ResetUiScaleButton.Content = Strings.T(lang, "重置 (100%)", "Reset (100%)", "リセット (100%)");

        LiveStateSectionTitle.Text = Strings.T(lang, "实时状态反馈", "Live VM Feedback", "VM のリアルタイム状態");
        LiveStateSummaryText.Text = _session.SupportsRuntimeIpc
            ? Strings.T(lang, "正在连接运行中的游戏引擎...", "Connecting to running game engine...", "実行中のゲームエンジンに接続しています…")
            : Strings.T(lang, "当前引擎不支持实时控制 IPC。", "Live runtime control IPC is not available for this engine.", "このエンジンはリアルタイム制御 IPC に対応していません。");

        LocksSectionTitle.Text = Strings.T(lang, "实时锁定", "Live Locks", "リアルタイムロック");
        DisableAllLocksButton.Content = Strings.T(lang, "全部关闭", "Disable All", "すべてオフ");

        ResourcesSectionTitle.Text = Strings.T(lang, "数值与资源", "Resources", "数値・リソース");
        ApplyResourcesButton.Content = Strings.T(lang, "应用", "Apply", "適用");

        CharactersSectionTitle.Text = Strings.T(lang, "角色属性", "Characters", "キャラ属性");
        BoostCharacterButton.Content = Strings.T(lang, "一键强化", "Boost", "一括強化");
        ApplyCharacterButton.Content = Strings.T(lang, "应用角色修改", "Apply Character Changes", "キャラ変更を適用");

        ActionsSectionTitle.Text = Strings.T(lang, "快捷修改与作弊码", "Quick Actions & Cheat Codes", "クイック操作とチートコード");
        CheatCodeBox.PlaceholderText = Strings.T(lang, "输入作弊码（如 whosyourdaddy）", "Enter cheat code...", "チートコードを入力...");
        ApplyCheatCodeButton.Content = Strings.T(lang, "执行", "Apply", "実行");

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
            UiScaleCard.Visibility = _session.SupportsUiScale ? Visibility.Visible : Visibility.Collapsed;
            RestartGameButton.IsEnabled = _session.SupportsRuntimeIpc;

            if (_session.SupportsUiScale)
            {
                var (savedFont, savedScrollbar) = ReadSavedUiScale();
                FontScaleSlider.Value = savedFont;
                FontScaleValueText.Text = $"{savedFont}%";
                ScrollbarScaleSlider.Value = savedScrollbar;
                ScrollbarScaleValueText.Text = $"{savedScrollbar}%";
            }

            if (_session.Game.Engine == GameEngine.System35)
                _currentLockMask = _session.Preferences.System35LockMask;
            else if (_session.Game.Engine == GameEngine.System3)
                _currentLockMask = _session.Preferences.System3LockMask;
        }
        finally
        {
            _suppressEvents = false;
        }
    }

    private async Task PollLiveStateAsync()
    {
        if (_isClosed || _session.Client is not { } client)
            return;

        if (!_session.IsAlive)
        {
            Close();
            return;
        }

        if (_pollInFlight)
            return;

        _pollInFlight = true;
        try
        {
            var snapshot = await client.GetStateAsync();
            if (_isClosed)
                return;
            if (!_session.IsAlive)
            {
                Close();
                return;
            }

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

            UpdateGameSpecificUi(snapshot.GameId, snapshot.LockMask, snapshot.RawStateJson);
            LiveStateSummaryText.Text = FormatLiveStateSummary(snapshot, _renderedDef, lang);
        }
        finally
        {
            _pollInFlight = false;
        }
    }

    private void UpdateGameSpecificUi(string? gameId, int lockMask, string? rawStateJson = null)
    {
        _currentLockMask = lockMask;
        var def = ModifierGameCatalog.FindByGameId(gameId);

        if (!string.Equals(_renderedGameId, def?.GameId, StringComparison.OrdinalIgnoreCase))
        {
            _renderedGameId = def?.GameId;
            _renderedDef = def;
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

        if (!string.IsNullOrWhiteSpace(rawStateJson))
            RefreshLiveFieldsFromState(def, rawStateJson);
    }

    private void RebuildGameSpecificControls(ModifierGameDefinition? def)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        _lockToggles.Clear();
        _resourceInputs.Clear();
        _charInputs.Clear();
        _liveCharacters.Clear();
        _selectedCharTarget = -1;
        LocksListPanel.Children.Clear();
        ResourcesFieldsPanel.Children.Clear();
        CharacterFieldsPanel.Children.Clear();
        CharacterSelectorCombo.Items.Clear();
        QuickActionsPanel.Children.Clear();

        if (def is null)
        {
            LocksCard.Visibility = Visibility.Collapsed;
            ResourcesCard.Visibility = Visibility.Collapsed;
            CharactersCard.Visibility = Visibility.Collapsed;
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
                    Text = lockItem.GetTitle(lang),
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

        if (!def.UsesStringActions && def.ResourceFields.Count > 0)
        {
            foreach (var field in def.ResourceFields)
            {
                var (row, box) = CreateFieldInputRow(field.GetLabel(lang));
                ResourcesFieldsPanel.Children.Add(row);
                _resourceInputs[field.Key] = box;
            }
            ResourcesCard.Visibility = Visibility.Visible;
        }
        else
        {
            ResourcesCard.Visibility = Visibility.Collapsed;
        }

        if (!def.UsesStringActions && def.CharacterFields.Count > 0)
        {
            foreach (var field in def.CharacterFields)
            {
                var (row, box) = CreateFieldInputRow(field.GetLabel(lang));
                CharacterFieldsPanel.Children.Add(row);
                _charInputs[field.Key] = box;
            }
            BoostCharacterButton.Visibility = def.CharacterBoost.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            CharactersCard.Visibility = Visibility.Visible;
        }
        else
        {
            CharactersCard.Visibility = Visibility.Collapsed;
        }

        bool hasActions = def.QuickActions.Count > 0 || def.SupportsCheatCodes;
        if (hasActions)
        {
            foreach (var actionItem in def.QuickActions)
            {
                var btn = new Button
                {
                    Content = actionItem.GetTitle(lang),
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

    private static (Grid Row, TextBox Input) CreateFieldInputRow(string labelText)
    {
        var row = new Grid { ColumnSpacing = 8 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(120) });

        var label = new TextBlock
        {
            Text = labelText,
            FontSize = 12,
            TextWrapping = TextWrapping.Wrap,
            VerticalAlignment = VerticalAlignment.Center,
        };
        Grid.SetColumn(label, 0);

        var input = new TextBox
        {
            CornerRadius = new CornerRadius(10),
            FontSize = 12,
            MinHeight = 30,
        };
        Grid.SetColumn(input, 1);

        row.Children.Add(label);
        row.Children.Add(input);
        return (row, input);
    }

    private void RefreshLiveFieldsFromState(ModifierGameDefinition def, string rawStateJson)
    {
        if (def.ResourceFields.Count == 0 && def.CharacterFields.Count == 0)
            return;

        try
        {
            using var doc = JsonDocument.Parse(rawStateJson);
            if (doc.RootElement.ValueKind != JsonValueKind.Object)
                return;

            foreach (var field in def.ResourceFields)
            {
                if (_resourceInputs.TryGetValue(field.Key, out var box) &&
                    box.FocusState == FocusState.Unfocused &&
                    doc.RootElement.TryGetProperty(field.Key, out var val) &&
                    val.ValueKind == JsonValueKind.Number &&
                    val.TryGetInt32(out int num))
                {
                    string next = num.ToString();
                    if (box.Text != next)
                        box.Text = next;
                }
            }

            if (def.CharacterFields.Count > 0 &&
                doc.RootElement.TryGetProperty("exCharacters", out var arr) &&
                arr.ValueKind == JsonValueKind.Array)
            {
                string lang = Strings.ResolveLanguage(App.Settings.Language);
                var updated = new List<(int Index, string Label, Dictionary<string, int> Values)>
                {
                    (-1, Strings.T(lang, "全体角色（批量修改）", "All Characters (Batch)", "全キャラ一括編集"), new Dictionary<string, int>(StringComparer.Ordinal)),
                };
                foreach (var item in arr.EnumerateArray())
                {
                    if (item.ValueKind != JsonValueKind.Object ||
                        !item.TryGetProperty("index", out var idxProp) ||
                        !idxProp.TryGetInt32(out int idx) ||
                        idx < 0)
                        continue;

                    string name = item.TryGetProperty("name", out var nProp) && nProp.ValueKind == JsonValueKind.String
                        ? (nProp.GetString() ?? string.Empty).Trim()
                        : string.Empty;
                    if (string.IsNullOrEmpty(name))
                        name = $"#{idx}";
                    string lv = item.TryGetProperty("lv", out var lvProp) && lvProp.TryGetInt32(out int lvVal)
                        ? $" Lv{lvVal}"
                        : string.Empty;
                    string hp = item.TryGetProperty("hp", out var hpProp) && hpProp.TryGetInt32(out int hpVal)
                        ? (item.TryGetProperty("hpMax", out var hpMaxProp) && hpMaxProp.TryGetInt32(out int hpMaxVal)
                            ? $" HP {hpVal}/{hpMaxVal}"
                            : $" HP {hpVal}")
                        : string.Empty;

                    var values = new Dictionary<string, int>(StringComparer.Ordinal);
                    foreach (var f in def.CharacterFields)
                    {
                        if (item.TryGetProperty(f.Key, out var fp) && fp.TryGetInt32(out int fv))
                            values[f.Key] = fv;
                    }
                    updated.Add((idx, $"{name}{lv}{hp}", values));
                }

                bool listChanged = updated.Count != _liveCharacters.Count ||
                    updated.Where((c, i) => _liveCharacters[i].Index != c.Index || _liveCharacters[i].Label != c.Label).Any();

                _liveCharacters.Clear();
                _liveCharacters.AddRange(updated);

                if (listChanged)
                {
                    _suppressEvents = true;
                    try
                    {
                        CharacterSelectorCombo.Items.Clear();
                        int selectedComboIdx = 0;
                        for (int i = 0; i < _liveCharacters.Count; i++)
                        {
                            CharacterSelectorCombo.Items.Add(_liveCharacters[i].Label);
                            if (_liveCharacters[i].Index == _selectedCharTarget)
                                selectedComboIdx = i;
                        }
                        if (CharacterSelectorCombo.Items.Count > 0)
                            CharacterSelectorCombo.SelectedIndex = selectedComboIdx;
                    }
                    finally
                    {
                        _suppressEvents = false;
                    }
                }

                if (_selectedCharTarget >= 0)
                {
                    var selected = _liveCharacters.FirstOrDefault(c => c.Index == _selectedCharTarget);
                    if (selected.Values is not null)
                    {
                        foreach (var kv in _charInputs)
                        {
                            if (kv.Value.FocusState == FocusState.Unfocused &&
                                selected.Values.TryGetValue(kv.Key, out int val))
                            {
                                string next = val.ToString();
                                if (kv.Value.Text != next)
                                    kv.Value.Text = next;
                            }
                        }
                    }
                }
            }
        }
        catch
        {
            // Ignore malformed state JSON while polling.
        }
    }

    private void CharacterSelectorCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressEvents)
            return;
        int comboIdx = CharacterSelectorCombo.SelectedIndex;
        if (comboIdx < 0 || comboIdx >= _liveCharacters.Count)
            return;

        var selected = _liveCharacters[comboIdx];
        _selectedCharTarget = selected.Index;
        foreach (var kv in _charInputs)
        {
            if (_selectedCharTarget < 0)
                kv.Value.Text = string.Empty;
            else if (selected.Values.TryGetValue(kv.Key, out int val))
                kv.Value.Text = val.ToString();
            else
                kv.Value.Text = string.Empty;
        }
    }

    private async void ApplyResourcesButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null || _renderedDef is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var payload = new Dictionary<string, object?>();
        foreach (var kv in _resourceInputs)
        {
            string text = kv.Value.Text?.Trim() ?? string.Empty;
            if (int.TryParse(text, out int num))
                payload[kv.Key] = num;
        }
        if (payload.Count == 0)
            return;

        bool ok = await _session.Client.ApplySystem4ActionAsync(payload);
        ShowFeedback(
            ok ? Strings.T(lang, "数值与资源已更新", "Resources updated", "数値・リソースを更新しました")
               : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private async void ApplyCharacterButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null || _renderedDef is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var charEdit = new Dictionary<string, object?> { ["target"] = _selectedCharTarget };
        int fieldCount = 0;
        foreach (var kv in _charInputs)
        {
            string text = kv.Value.Text?.Trim() ?? string.Empty;
            if (int.TryParse(text, out int num))
            {
                charEdit[kv.Key] = num;
                fieldCount++;
            }
        }
        if (fieldCount == 0)
            return;

        bool ok = await _session.Client.ApplySystem4ActionAsync(
            new Dictionary<string, object?> { ["exCharEdit"] = charEdit });
        ShowFeedback(
            ok ? Strings.T(lang, "角色属性已更新", "Character updated", "キャラ属性を更新しました")
               : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private async void BoostCharacterButton_Click(object sender, RoutedEventArgs e)
    {
        if (_session.Client is null || _renderedDef is null || _renderedDef.CharacterBoost.Count == 0)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var charEdit = new Dictionary<string, object?> { ["target"] = _selectedCharTarget };
        foreach (var kv in _renderedDef.CharacterBoost)
            charEdit[kv.Key] = kv.Value;

        bool ok = await _session.Client.ApplySystem4ActionAsync(
            new Dictionary<string, object?> { ["exCharEdit"] = charEdit });
        ShowFeedback(
            ok ? Strings.T(lang, "已强化角色属性", "Character boosted", "キャラ属性を強化しました")
               : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private static string FormatLiveStateSummary(RuntimeLiveSnapshot snapshot, ModifierGameDefinition? def, string lang)
    {
        if (string.IsNullOrWhiteSpace(snapshot.RawStateJson) || snapshot.RawStateJson == "{}")
        {
            return FormatConnectedFallback(snapshot, lang);
        }

        try
        {
            using var doc = JsonDocument.Parse(snapshot.RawStateJson);
            if (doc.RootElement.ValueKind != JsonValueKind.Object)
                return snapshot.RawStateJson;

            var parts = new List<string>();
            if (def is not null && def.SummarySpecFields.Count > 0)
            {
                foreach (var field in def.SummarySpecFields)
                {
                    if (doc.RootElement.TryGetProperty(field.Key, out var val) &&
                        val.ValueKind is JsonValueKind.Number or JsonValueKind.String or JsonValueKind.True or JsonValueKind.False)
                    {
                        parts.Add($"{field.GetLabel(lang)}: {val}");
                    }
                }
            }
            if (parts.Count > 0)
                return string.Join("  ·  ", parts);
        }
        catch
        {
            // Ignore malformed state JSON and show fallback summary.
        }

        return FormatConnectedFallback(snapshot, lang);
    }

    private static string FormatConnectedFallback(RuntimeLiveSnapshot snapshot, string lang)
    {
        if (string.Equals(snapshot.Engine, "system3", StringComparison.OrdinalIgnoreCase))
            return Strings.T(lang, "引擎已连接", "Connected", "接続済み");

        return Strings.T(
            lang,
            $"引擎已连接 · 速度 {snapshot.SpeedPercent}% · Ctrl 快进 {(snapshot.CtrlSkipEnabled ? "开启" : "关闭")}",
            $"Connected · Speed {snapshot.SpeedPercent}% · Ctrl Skip {(snapshot.CtrlSkipEnabled ? "ON" : "OFF")}",
            $"接続済み · 速度 {snapshot.SpeedPercent}% · Ctrl 早送り {(snapshot.CtrlSkipEnabled ? "オン" : "オフ")}");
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

    private (int Font, int Scrollbar) ReadSavedUiScale()
    {
        var (font, scrollbar) = GameUiScaleSettings.Read(App.Settings, _session.Game, _session.DataRoot);
        string prefKey = GamePreferenceKey.Get(_session.Game, _session.DataRoot);
        if (App.Settings.PerGameScrollbarScales.TryGetValue(prefKey, out int rawScrollbar))
            scrollbar = RuntimeControlClient.ClampScrollbarScale(rawScrollbar);
        return (RuntimeControlClient.ClampFontScale(font), RuntimeControlClient.ClampScrollbarScale(scrollbar));
    }

    private async void UiScaleSlider_ValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (_suppressEvents || !_session.SupportsUiScale)
            return;

        int font = RuntimeControlClient.ClampFontScale((int)Math.Round(FontScaleSlider.Value));
        int scrollbar = RuntimeControlClient.ClampScrollbarScale((int)Math.Round(ScrollbarScaleSlider.Value));
        await ApplyUiScaleAsync(font, scrollbar);
    }

    private async void ResetUiScaleButton_Click(object sender, RoutedEventArgs e)
    {
        if (!_session.SupportsUiScale)
            return;

        _suppressEvents = true;
        try
        {
            FontScaleSlider.Value = RuntimeControlClient.DefaultUiScalePercent;
            ScrollbarScaleSlider.Value = RuntimeControlClient.DefaultUiScalePercent;
        }
        finally
        {
            _suppressEvents = false;
        }
        await ApplyUiScaleAsync(RuntimeControlClient.DefaultUiScalePercent, RuntimeControlClient.DefaultUiScalePercent);
    }

    private async Task ApplyUiScaleAsync(int font, int scrollbar)
    {
        font = RuntimeControlClient.ClampFontScale(font);
        scrollbar = RuntimeControlClient.ClampScrollbarScale(scrollbar);
        FontScaleValueText.Text = $"{font}%";
        ScrollbarScaleValueText.Text = $"{scrollbar}%";

        try
        {
            string prefKey = GamePreferenceKey.Get(_session.Game, _session.DataRoot);
            App.Settings.PerGameFontScales[prefKey] = font;
            App.Settings.PerGameScrollbarScales[prefKey] = scrollbar;
            App.Settings.Save(_session.DataRoot);
        }
        catch
        {
            // Best-effort persistence; still apply live scale below.
        }

        if (_session.Client is null)
            return;

        _pendingUiScale = (font, scrollbar);
        if (_uiScaleSending)
            return;

        _uiScaleSending = true;
        try
        {
            while (!_isClosed && _pendingUiScale is { } next)
            {
                _pendingUiScale = null;
                await _session.Client.SetUiScaleAsync(next.Font, next.Scrollbar);
            }
        }
        finally
        {
            _uiScaleSending = false;
        }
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
            else if (_session.Game.Engine == GameEngine.System3)
            {
                _session.Preferences.System3LockMask = actual;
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
            ok ? item.GetDone(lang) : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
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

        FitWindow();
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
            _session.Preferences.OverlayLeft = pos.X;
            _session.Preferences.OverlayTop = pos.Y;
            _session.SavePreferences();
        }
        catch
        {
            // Ignore position save failures on close.
        }
    }
}
