using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Text.Json;
using AliceHub.Core;
using Microsoft.UI;
using Microsoft.UI.Input;
using Microsoft.UI.Text;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.Graphics;
using Windows.Storage.Streams;
using Windows.System;
using Windows.UI.Core;

namespace AliceHub.WinUI;

public sealed partial class RuntimeControlWindow : Window
{
    private const double DefaultCaptionInsetWidth = 48;
    private const int DefaultQuickSaveSlots = 10;

    private sealed class QuickSaveSlotRow
    {
        public QuickSaveSlotRow(
            int slot,
            Border container,
            Image thumbnailImage,
            TextBlock thumbnailPlaceholderText,
            TextBlock titleText,
            TextBlock metaText,
            Border statusBadge,
            TextBlock statusBadgeText,
            Border incompatibleBadge,
            TextBlock incompatibleBadgeText,
            Button saveButton,
            Button loadButton,
            Button deleteButton)
        {
            Slot = slot;
            Container = container;
            ThumbnailImage = thumbnailImage;
            ThumbnailPlaceholderText = thumbnailPlaceholderText;
            TitleText = titleText;
            MetaText = metaText;
            StatusBadge = statusBadge;
            StatusBadgeText = statusBadgeText;
            IncompatibleBadge = incompatibleBadge;
            IncompatibleBadgeText = incompatibleBadgeText;
            SaveButton = saveButton;
            LoadButton = loadButton;
            DeleteButton = deleteButton;
        }

        public int Slot { get; }
        public Border Container { get; }
        public Image ThumbnailImage { get; }
        public TextBlock ThumbnailPlaceholderText { get; }
        public TextBlock TitleText { get; }
        public TextBlock MetaText { get; }
        public Border StatusBadge { get; }
        public TextBlock StatusBadgeText { get; }
        public Border IncompatibleBadge { get; }
        public TextBlock IncompatibleBadgeText { get; }
        public Button SaveButton { get; }
        public Button LoadButton { get; }
        public Button DeleteButton { get; }

        public string? LoadedThumbnailPath { get; set; }
        public long LoadedThumbnailTimestampMs { get; set; }
        public int ThumbnailLoadSeq { get; set; }
    }

    private sealed record SrItemEntry(
        int ItemId,
        string Name,
        string Desc,
        int Type,
        int Count,
        bool Found,
        bool Stackable,
        string Owner,
        string ModId = "",
        int MaxCount = 99,
        string Category = "");

    private static readonly int[] SrItemCategoryValues = { 0, 1, 2, 3, 9, -1 };

    private readonly RuntimeGameSession _session;
    private readonly DispatcherTimer _pollTimer;
    private readonly DispatcherTimer _compactStatusTimer;
    private readonly DispatcherTimer _persistTimer;
    private readonly QuickSaveSlotRow[] _quickSaveSlotRows;
    private readonly Dictionary<int, ToggleSwitch> _lockToggles = new();
    private readonly Dictionary<string, TextBox> _resourceInputs = new(StringComparer.Ordinal);
    private readonly Dictionary<string, TextBox> _charInputs = new(StringComparer.Ordinal);
    private readonly List<(int Index, int Scope, string Label, Dictionary<string, int> Values)> _liveCharacters = new();
    private int _selectedCharGroupIndex;
    private string? _lastRawStateJson;
    private readonly List<SrItemEntry> _liveSrItems = new();
    private readonly List<SrItemEntry> _filteredSrItems = new();
    private int _selectedSrItemId = -1;
    private int _srItemCategory;
    private DateTime _lastSrItemUserEditUtc = DateTime.MinValue;
    private bool _srItemsRebuildDeferred;

    private bool _isCollapsed;
    private bool _suppressEvents = true;
    private bool _updatingControls = true;
    private bool _pollInFlight;
    private bool _isClosed;
    private int _pollTickCount;
    private bool _quickSaveLoaded;
    private bool _quickSaveBusy;
    private bool _confirmDialogOpen;
    private bool _screenshotInFlight;
    private string? _lastScreenshotPath;
    private QuickSaveListState? _quickSaveList;
    private bool _audioMixerLoaded;
    private bool _audioMixerSupported;
    private bool _audioMixerSyncRunning;
    private bool _audioMixerDirty;
    private DateTime _lastAudioMixerUserEditUtc = DateTime.MinValue;
    private AudioMixerState? _audioMixerState;
    private int _mixerMaster = AudioMixerState.DefaultVolume;
    private int _mixerBgm = AudioMixerState.DefaultVolume;
    private int _mixerSe = AudioMixerState.DefaultVolume;
    private int _mixerVoice = AudioMixerState.DefaultVolume;
    private int _mixerMuteMask;
    private string? _renderedGameId;
    private ModifierGameDefinition? _renderedDef;
    private int _currentLockMask;
    private int _selectedCharTarget = -1;
    private int _selectedCharScope = -1;
    private (int Font, int LetterSpacing, int LineSpacing, bool OverflowGuard, int Scrollbar)? _pendingFontAdj;
    private bool _uiScaleSending;
    private GameUpscalingConfig? _pendingUpscaler;
    private bool _upscalerSending;
    private int _desiredSpeedPercent = RuntimeControlPreferences.DefaultSpeedPercent;
    private bool _speedSyncRunning;
    private bool _speedDirty;
    private DateTime _lastSpeedUserEditUtc = DateTime.MinValue;
    private bool _prefsDirty;
    private bool _appSettingsDirty;

    public RuntimeControlWindow(RuntimeGameSession session)
    {
        _session = session;
        _lastScreenshotPath = session.LastScreenshotPath;
        InitializeComponent();

        _quickSaveSlotRows = new QuickSaveSlotRow[DefaultQuickSaveSlots];
        for (int slot = 1; slot <= DefaultQuickSaveSlots; slot++)
        {
            var row = BuildQuickSaveSlotRow(slot);
            _quickSaveSlotRows[slot - 1] = row;
            QuickSaveSlotsPanel.Children.Add(row.Container);
        }

        ConfigureWindowChrome();
        ConfigureKeyboardShortcuts();
        ApplyLocalization(App.Language);
        InitializeControlsFromSession();

        _pollTimer = new DispatcherTimer
        {
            Interval = TimeSpan.FromMilliseconds(500),
        };
        _pollTimer.Tick += async (_, _) =>
        {
            try
            {
                await PollLiveStateAsync();
            }
            catch (COMException)
            {
            }
            catch (ObjectDisposedException)
            {
            }
            catch
            {
            }
        };

        _compactStatusTimer = new DispatcherTimer
        {
            Interval = TimeSpan.FromSeconds(4),
        };
        _compactStatusTimer.Tick += (_, _) =>
        {
            _compactStatusTimer.Stop();
            if (!_isClosed && !_screenshotInFlight && !_quickSaveBusy)
                SetCompactStatus(null);
        };

        _persistTimer = new DispatcherTimer
        {
            Interval = TimeSpan.FromMilliseconds(250),
        };
        _persistTimer.Tick += (_, _) => FlushPendingPersist();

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

    private void ConfigureKeyboardShortcuts()
    {
        // Do NOT attach KeyboardAccelerators directly to RootGrid: WinUI 3 defaults
        // KeyboardAcceleratorPlacementMode to Auto and synthesizes a bare "F5" ToolTip
        // covering the entire window. Hovering near the extended titlebar edge repeatedly
        // pops that "F5" ToolTip and can trigger WinUI 3's WM_NCMOUSELEAVE input freeze.
        RootGrid.KeyboardAcceleratorPlacementMode = KeyboardAcceleratorPlacementMode.Hidden;
        RootGrid.PreviewKeyDown += RootGrid_PreviewKeyDown;
    }

    private static bool IsAnyModifierKeyDown()
    {
        static bool IsDown(VirtualKey key) =>
            (InputKeyboardSource.GetKeyStateForCurrentThread(key) & CoreVirtualKeyStates.Down) != 0;

        return IsDown(VirtualKey.Control) ||
               IsDown(VirtualKey.Menu) ||
               IsDown(VirtualKey.Shift) ||
               IsDown(VirtualKey.LeftWindows) ||
               IsDown(VirtualKey.RightWindows);
    }

    private bool IsTextInputFocused()
    {
        XamlRoot? xamlRoot = Content?.XamlRoot ?? RootGrid.XamlRoot;
        if (xamlRoot is null)
            return false;
        DependencyObject? current = FocusManager.GetFocusedElement(xamlRoot) as DependencyObject;
        while (current is not null)
        {
            if (current is TextBox or PasswordBox or RichEditBox or NumberBox or AutoSuggestBox)
                return true;
            current = VisualTreeHelper.GetParent(current);
        }
        return false;
    }

    private bool CanTriggerQuickSaveShortcut() =>
        !_isClosed &&
        !_confirmDialogOpen &&
        _session.Client is not null &&
        _quickSaveList is { Supported: true } &&
        !IsTextInputFocused();

    private async void RootGrid_PreviewKeyDown(object sender, KeyRoutedEventArgs e)
    {
        try
        {
            if (e.Key is not (VirtualKey.F5 or VirtualKey.F7))
                return;
            if (e.KeyStatus.WasKeyDown || IsAnyModifierKeyDown() || !CanTriggerQuickSaveShortcut())
                return;

            e.Handled = true;
            if (e.Key == VirtualKey.F5)
                await QuickSaveDefaultSlotAsync();
            else
                await QuickLoadDefaultSlotAsync();
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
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
        FeedbackBar.ActionButton = null;
        FeedbackBar.IsOpen = false;
        if (!_quickSaveBusy)
            SetQuickSaveStatus(null);
        if (!_screenshotInFlight && !_quickSaveBusy)
            SetCompactStatus(null);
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

        string screenshotLabel = Strings.T(lang, "纯净截图", "Clean Shot", "クリーン撮影");
        string screenshotTooltip = Strings.T(
            lang,
            "一键纯净截图（仅截取游戏画面，不含浮窗）",
            "One-tap clean screenshot (game frame only, no overlays)",
            "ワンタップでゲーム画面のみをクリーン撮影");
        HeaderScreenshotButtonText.Text = screenshotLabel;
        CompactScreenshotButtonText.Text = screenshotLabel;
        ToolTipService.SetToolTip(HeaderScreenshotButton, screenshotTooltip);
        ToolTipService.SetToolTip(CompactScreenshotButton, screenshotTooltip);

        string openScreenshotsLabel = Strings.T(
            lang,
            "打开截图目录",
            "Open Screenshots Folder",
            "スクリーンショットフォルダを開く");
        ToolTipService.SetToolTip(HeaderOpenScreenshotsButton, openScreenshotsLabel);
        ToolTipService.SetToolTip(CompactOpenScreenshotsButton, openScreenshotsLabel);
        AutomationProperties.SetName(HeaderOpenScreenshotsButton, openScreenshotsLabel);
        AutomationProperties.SetName(CompactOpenScreenshotsButton, openScreenshotsLabel);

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

        UiScaleSectionTitle.Text = Strings.T(lang, "界面与字体微调", "UI Scale & Typography", "UI スケールとフォント調整");
        FontScaleTitle.Text = Strings.T(lang, "字体大小", "Font Size", "フォントサイズ");
        LetterSpacingTitle.Text = Strings.T(lang, "字间距", "Letter Spacing", "文字間隔");
        LineSpacingTitle.Text = Strings.T(lang, "行间距", "Line Spacing", "行間");
        OverflowGuardTitle.Text = Strings.T(lang, "字体溢出保护", "Overflow Guard", "はみ出し防止");
        ScrollbarScaleTitle.Text = Strings.T(lang, "滚动条缩放", "Scrollbar Scale", "スクロールバー倍率");
        ResetUiScaleButton.Content = Strings.T(lang, "重置 (100%)", "Reset (100%)", "リセット (100%)");
        MenuOrderSectionTitle.Text = Strings.T(lang, "菜单卡片排序", "Menu Section Order", "メニュー並び替え");
        ResetMenuOrderButton.Content = Strings.T(lang, "恢复默认", "Reset Order", "既定に戻す");
        RebuildMenuOrderList(lang);

        UpscalerSectionTitle.Text = Strings.T(lang, "画面超分", "Image Upscaling", "画面アップスケーリング");
        string engineName = _session.Game.EngineDisplayName;
        UpscalerSubtitle.Text = Strings.T(
            lang,
            $"{engineName} 实时切换超分算法，无需重启游戏（自动保存为此游戏配置）",
            $"Switch upscaling live for {engineName} without restarting (saved per game)",
            $"{engineName} で再起動せずにアップスケーリングを即時切替（ゲームごとに保存）");
        PopulateUpscalerCombo(lang);

        QuickSaveSectionTitle.Text = Strings.T(lang, "即时存档", "Quick Save", "クイックセーブ");
        QuickSaveSubtitle.Text = Strings.T(
            lang,
            "即时保存或恢复当前进度、画面与背景音乐（10 个独立槽位，不影响游戏自带存档；快捷键：F5 保存槽位 1 / F7 读取槽位 1）",
            "Save or restore current progress, visuals, and BGM (10 slots, separate from in-game saves; shortcuts: F5 Save Slot 1 / F7 Load Slot 1)",
            "現在の進行・画面・BGM を即座に保存・復元します（10 スロット、ゲーム内セーブとは独立；ショートカット：F5 スロット 1 保存 / F7 読込）");
        QuickSaveRefreshButton.Content = Strings.T(lang, "刷新", "Refresh", "更新");
        RenderQuickSaveSlots(lang);

        AudioMixerSectionTitle.Text = Strings.T(lang, "独立混音器", "Audio Mixer", "オーディオミキサー");
        AudioMixerSubtitle.Text = Strings.T(
            lang,
            "实时生效并按游戏自动记忆，不修改游戏自带音量设置",
            "Applies live and remembered per game without changing in-game audio settings",
            "即時適用されゲームごとに記憶されます（ゲーム内音量設定は変更しません）");
        ResetAudioMixerButton.Content = Strings.T(lang, "恢复默认", "Reset", "標準に戻す");
        UpdateAudioMixerLabels(lang);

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

        SrItemsSectionTitle.Text = Strings.T(lang, "自选物品", "Item Picker", "アイテム選択");
        SrItemSearchBox.PlaceholderText = Strings.T(lang, "搜索物品名称 / 说明 / 编号…", "Search name, description, or ID...", "アイテム名・説明・ID で検索...");
        SrItemSetCountButton.Content = Strings.T(lang, "应用", "Apply", "適用");
        SrItemClearButton.Content = Strings.T(lang, "清0", "Clear", "0にする");
        SrItemGiveButton.Content = Strings.T(lang, "获得", "Give", "入手");
        SrItemRemoveButton.Content = Strings.T(lang, "移除", "Remove", "削除");
        SrAllConsumablesButton.Content = Strings.T(lang, "全部消耗品 ×99", "All Consumables ×99", "全消費 ×99");
        SrAllEquipsButton.Content = Strings.T(lang, "全部普通装备", "All Equippable", "全通常装備");
        RebuildSrItemCategoryCombo(lang);

        ActionsSectionTitle.Text = Strings.T(lang, "快捷修改与作弊码", "Quick Actions & Cheat Codes", "クイック操作とチートコード");
        CheatCodeBox.PlaceholderText = Strings.T(lang, "输入作弊码（如 whosyourdaddy）", "Enter cheat code...", "チートコードを入力...");
        ApplyCheatCodeButton.Content = Strings.T(lang, "执行", "Apply", "実行");

        RestartGameButton.Content = Strings.T(lang, "重启游戏", "Restart Game", "ゲームを再起動");
        CloseGameButton.Content = Strings.T(lang, "快速关闭游戏…", "Quick Close Game…", "ゲームを終了…");
        ConnectionStatusText.Text = _session.SupportsRuntimeIpc
            ? Strings.T(lang, "连接中...", "Connecting...", "接続中…")
            : Strings.T(lang, "运行中", "Running", "実行中");
    }

    private void InitializeControlsFromSession()
    {
        _suppressEvents = true;
        _updatingControls = true;
        try
        {
            AutoOpenToggle.IsOn = _session.Preferences.FloatingControlsEnabled;
            int speed = RuntimeControlPreferences.ClampSpeed(_session.Preferences.GameSpeedPercent);
            _desiredSpeedPercent = speed;
            SpeedSlider.Value = speed;
            SpeedValueText.Text = $"{speed}%";
            CompactSpeedText.Text = $"{speed}%";

            CtrlSkipToggle.IsEnabled = _session.SupportsSpeedAndSkip;
            CompactCtrlSkipButton.IsEnabled = _session.SupportsSpeedAndSkip;
            SpeedPanel.Visibility = _session.SupportsSpeedAndSkip ? Visibility.Visible : Visibility.Collapsed;
            MovieSkipPanel.Visibility = _session.SupportsMovieSkip ? Visibility.Visible : Visibility.Collapsed;
            UiScaleCard.Visibility = _session.SupportsFontScale ? Visibility.Visible : Visibility.Collapsed;
            ScrollbarScalePanel.Visibility = _session.SupportsScrollbarScale ? Visibility.Visible : Visibility.Collapsed;
            UpscalerCard.Visibility = _session.SupportsLiveUpscaler ? Visibility.Visible : Visibility.Collapsed;
            RestartGameButton.IsEnabled = _session.SupportsRuntimeIpc;
            CloseGameButton.IsEnabled = _session.Process is not null;
            UpdateScreenshotButtonState();

            if (_session.SupportsFontScale)
            {
                var (savedFont, savedScrollbar) = ReadSavedUiScale();
                FontAdjustmentConfig savedAdj = GameUiScaleSettings.ReadFontAdjustments(App.Settings, _session.Game, _session.DataRoot);
                FontScaleSlider.Value = savedAdj.FontSizePercent;
                FontScaleValueText.Text = $"{savedAdj.FontSizePercent}%";
                LetterSpacingSlider.Value = savedAdj.LetterSpacingPercent;
                LetterSpacingValueText.Text = $"{savedAdj.LetterSpacingPercent}%";
                LineSpacingSlider.Value = savedAdj.LineSpacingPercent;
                LineSpacingValueText.Text = $"{savedAdj.LineSpacingPercent}%";
                OverflowGuardToggle.IsOn = savedAdj.OverflowGuard;
                if (_session.SupportsScrollbarScale)
                {
                    ScrollbarScaleSlider.Value = savedScrollbar;
                    ScrollbarScaleValueText.Text = $"{savedScrollbar}%";
                }
            }
            ApplyMenuSectionOrder();
            if (_session.SupportsLiveUpscaler)
            {
                SelectUpscalerModeInCombo(GameUpscalingSettings.Read(App.Settings, _session.Game, _session.DataRoot));
            }
            AudioMixerConfig savedMixer = GameAudioMixerSettings.Read(App.Settings, _session.Game, _session.DataRoot);
            _mixerMaster = savedMixer.Master;
            _mixerBgm = savedMixer.Bgm;
            _mixerSe = savedMixer.Se;
            _mixerVoice = savedMixer.Voice;
            _mixerMuteMask = savedMixer.MuteMask;
            MasterVolumeSlider.Value = _mixerMaster;
            BgmVolumeSlider.Value = _mixerBgm;
            SeVolumeSlider.Value = _mixerSe;
            VoiceVolumeSlider.Value = _mixerVoice;
            MasterMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteMaster) != 0;
            BgmMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteBgm) != 0;
            SeMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteSe) != 0;
            VoiceMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteVoice) != 0;
            UpdateAudioMixerLabels(Strings.ResolveLanguage(App.Settings.Language));

            if (_session.Game.Engine == GameEngine.System35)
                _currentLockMask = _session.Preferences.System35LockMask;
            else if (_session.Game.Engine == GameEngine.System3)
                _currentLockMask = _session.Preferences.System3LockMask;
        }
        finally
        {
            _updatingControls = false;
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

        if (_pollInFlight || _quickSaveBusy || _screenshotInFlight)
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

                    bool allowSpeedSync = !_speedSyncRunning && !_speedDirty &&
                        (DateTime.UtcNow - _lastSpeedUserEditUtc).TotalMilliseconds >= 1000;
                    if (allowSpeedSync)
                    {
                        int speed = RuntimeControlPreferences.ClampSpeed(snapshot.SpeedPercent);
                        _desiredSpeedPercent = speed;
                        if ((int)Math.Round(SpeedSlider.Value) != speed)
                            SpeedSlider.Value = speed;
                        SpeedValueText.Text = $"{speed}%";
                        CompactSpeedText.Text = $"{speed}%";
                    }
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

            _pollTickCount++;

            if (!_quickSaveLoaded && !_quickSaveBusy)
            {
                var quickSaveList = await client.GetQuickSaveListAsync();
                if (_isClosed)
                    return;
                if (quickSaveList is not null)
                {
                    _quickSaveLoaded = true;
                    ApplyQuickSaveList(quickSaveList);
                }
            }

            bool shouldPollAudioMixer = !_audioMixerLoaded ||
                (_audioMixerSupported &&
                 !_audioMixerSyncRunning &&
                 !_audioMixerDirty &&
                 (_pollTickCount % 4 == 0) &&
                 (DateTime.UtcNow - _lastAudioMixerUserEditUtc).TotalMilliseconds >= 1000);

            if (shouldPollAudioMixer && !_quickSaveBusy)
            {
                var mixer = await client.GetAudioMixerAsync();
                if (_isClosed)
                    return;
                if (mixer is not null && !_audioMixerSyncRunning && !_audioMixerDirty)
                {
                    _audioMixerLoaded = true;
                    ApplyAudioMixerState(mixer);
                }
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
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
        {
            RefreshLiveFieldsFromState(def, rawStateJson);
            RefreshSrItemsFromState(def, rawStateJson);
        }
    }

    private void RebuildGameSpecificControls(ModifierGameDefinition? def)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        _lockToggles.Clear();
        _resourceInputs.Clear();
        _charInputs.Clear();
        _liveCharacters.Clear();
        _liveSrItems.Clear();
        _filteredSrItems.Clear();
        _selectedCharGroupIndex = 0;
        _selectedCharTarget = -1;
        _selectedCharScope = -1;
        _selectedSrItemId = -1;
        LocksListPanel.Children.Clear();
        ResourcesFieldsPanel.Children.Clear();
        CharacterFieldsPanel.Children.Clear();
        CharacterGroupCombo.Items.Clear();
        CharacterGroupCombo.Visibility = Visibility.Collapsed;
        CharacterSelectorCombo.Items.Clear();
        SrItemSelectorCombo.Items.Clear();
        SrItemsCard.Visibility = Visibility.Collapsed;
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

        if (!def.UsesStringActions && def.EffectiveCharGroups.Count > 0)
        {
            if (def.EffectiveCharGroups.Count > 1)
            {
                foreach (var g in def.EffectiveCharGroups)
                    CharacterGroupCombo.Items.Add(g.GetLabel(lang));
                CharacterGroupCombo.SelectedIndex = 0;
                CharacterGroupCombo.Visibility = Visibility.Visible;
            }
            RebuildActiveCharacterGroupInputs(def, lang);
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

    private ModifierCharGroup? GetActiveCharGroup(ModifierGameDefinition? def)
    {
        if (def is null || def.EffectiveCharGroups.Count == 0)
            return null;
        int idx = Math.Clamp(_selectedCharGroupIndex, 0, def.EffectiveCharGroups.Count - 1);
        return def.EffectiveCharGroups[idx];
    }

    private void RebuildActiveCharacterGroupInputs(ModifierGameDefinition def, string lang)
    {
        _charInputs.Clear();
        _liveCharacters.Clear();
        _selectedCharTarget = -1;
        _selectedCharScope = -1;
        CharacterFieldsPanel.Children.Clear();
        CharacterSelectorCombo.Items.Clear();

        var group = GetActiveCharGroup(def);
        if (group is null)
            return;

        foreach (var field in group.Fields)
        {
            var (row, box) = CreateFieldInputRow(field.GetLabel(lang));
            CharacterFieldsPanel.Children.Add(row);
            _charInputs[field.Key] = box;
        }
        BoostCharacterButton.Visibility =
            string.Equals(group.EditKey, "exCharEdit", StringComparison.Ordinal) && def.CharacterBoost.Count > 0
                ? Visibility.Visible
                : Visibility.Collapsed;
    }

    private void CharacterGroupCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressEvents || _renderedDef is null)
            return;
        int idx = CharacterGroupCombo.SelectedIndex;
        if (idx < 0 || idx >= _renderedDef.EffectiveCharGroups.Count || idx == _selectedCharGroupIndex)
            return;
        _selectedCharGroupIndex = idx;
        RebuildActiveCharacterGroupInputs(_renderedDef, Strings.ResolveLanguage(App.Settings.Language));
        if (!string.IsNullOrWhiteSpace(_lastRawStateJson))
            RefreshLiveFieldsFromState(_renderedDef, _lastRawStateJson);
    }

    private void RefreshLiveFieldsFromState(ModifierGameDefinition def, string rawStateJson)
    {
        _lastRawStateJson = rawStateJson;
        var activeGroup = GetActiveCharGroup(def);
        if (def.ResourceFields.Count == 0 && activeGroup is null)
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
                    (doc.RootElement.TryGetProperty(field.EffectiveStateKey, out var val) ||
                     doc.RootElement.TryGetProperty(field.Key, out val)) &&
                    val.ValueKind == JsonValueKind.Number &&
                    val.TryGetInt32(out int num))
                {
                    string next = num.ToString();
                    if (box.Text != next)
                        box.Text = next;
                }
            }

            if (activeGroup is not null &&
                doc.RootElement.TryGetProperty(activeGroup.ListKey, out var arr) &&
                arr.ValueKind == JsonValueKind.Array)
            {
                string lang = Strings.ResolveLanguage(App.Settings.Language);
                bool supportsBatch = !string.Equals(activeGroup.EditKey, "ddWorkerEdit", StringComparison.Ordinal);
                var updated = new List<(int Index, int Scope, string Label, Dictionary<string, int> Values)>();
                if (supportsBatch)
                {
                    updated.Add((-1, -1, Strings.T(lang, "全体角色（批量修改）", "All Characters (Batch)", "全キャラ一括編集"), new Dictionary<string, int>(StringComparer.Ordinal)));
                }
                int fallbackSeq = 0;
                foreach (var item in arr.EnumerateArray())
                {
                    if (item.ValueKind != JsonValueKind.Object)
                        continue;
                    int idx;
                    if (item.TryGetProperty("charIdx", out var ciProp) && ciProp.TryGetInt32(out int ciVal))
                        idx = ciVal;
                    else if (item.TryGetProperty("index", out var idxProp) && idxProp.TryGetInt32(out int idxVal))
                        idx = idxVal;
                    else
                        idx = fallbackSeq;
                    fallbackSeq++;
                    if (idx < 0)
                        continue;

                    int scope = -1;
                    if (activeGroup.ScopeKey is not null &&
                        item.TryGetProperty(activeGroup.ScopeKey, out var scProp) &&
                        scProp.TryGetInt32(out int scVal))
                    {
                        scope = scVal;
                    }

                    string name = item.TryGetProperty("name", out var nProp) && nProp.ValueKind == JsonValueKind.String
                        ? (nProp.GetString() ?? string.Empty).Trim()
                        : (item.TryGetProperty("charName", out var cnProp) && cnProp.ValueKind == JsonValueKind.String
                            ? (cnProp.GetString() ?? string.Empty).Trim()
                            : string.Empty);
                    if (string.IsNullOrEmpty(name))
                        name = $"#{idx}";
                    string scopeTag = string.Equals(activeGroup.EditKey, "ddWorkerEdit", StringComparison.Ordinal) && scope == 1
                        ? " [Garage]"
                        : string.Empty;
                    string lv = item.TryGetProperty("lv", out var lvProp) && lvProp.TryGetInt32(out int lvVal)
                        ? $" Lv{lvVal}"
                        : string.Empty;
                    string hp = item.TryGetProperty("hp", out var hpProp) && hpProp.TryGetInt32(out int hpVal)
                        ? (item.TryGetProperty("hpMax", out var hpMaxProp) && hpMaxProp.TryGetInt32(out int hpMaxVal)
                            ? $" HP {hpVal}/{hpMaxVal}"
                            : $" HP {hpVal}")
                        : string.Empty;

                    var values = new Dictionary<string, int>(StringComparer.Ordinal);
                    foreach (var f in activeGroup.Fields)
                    {
                        if (item.TryGetProperty(f.Key, out var fp) && fp.TryGetInt32(out int fv))
                            values[f.Key] = fv;
                    }
                    updated.Add((idx, scope, $"{name}{scopeTag}{lv}{hp}", values));
                }

                bool listChanged = updated.Count != _liveCharacters.Count ||
                    updated.Where((c, i) => _liveCharacters[i].Index != c.Index || _liveCharacters[i].Scope != c.Scope || _liveCharacters[i].Label != c.Label).Any();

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
                            if (_liveCharacters[i].Index == _selectedCharTarget &&
                                _liveCharacters[i].Scope == _selectedCharScope)
                                selectedComboIdx = i;
                        }
                        if (CharacterSelectorCombo.Items.Count > 0)
                        {
                            CharacterSelectorCombo.SelectedIndex = selectedComboIdx;
                            _selectedCharTarget = _liveCharacters[selectedComboIdx].Index;
                            _selectedCharScope = _liveCharacters[selectedComboIdx].Scope;
                        }
                    }
                    finally
                    {
                        _suppressEvents = false;
                    }
                }

                if (_selectedCharTarget >= 0)
                {
                    var selected = _liveCharacters.FirstOrDefault(c =>
                        c.Index == _selectedCharTarget && c.Scope == _selectedCharScope);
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
        _selectedCharScope = selected.Scope;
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
        try
        {
            if (_isClosed || _session.Client is null || _renderedDef is null)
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
            if (_isClosed)
                return;
            ShowFeedback(
                ok ? Strings.T(lang, "数值与资源已更新", "Resources updated", "数値・リソースを更新しました")
                   : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
                ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void ApplyCharacterButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || _session.Client is null || _renderedDef is null)
                return;

            var activeGroup = GetActiveCharGroup(_renderedDef);
            if (activeGroup is null)
                return;

            string lang = Strings.ResolveLanguage(App.Settings.Language);
            int comboIdx = CharacterSelectorCombo.SelectedIndex;
            int scopeVal = (comboIdx >= 0 && comboIdx < _liveCharacters.Count) ? _liveCharacters[comboIdx].Scope : -1;
            var charEdit = new Dictionary<string, object?> { [activeGroup.IndexKey] = _selectedCharTarget };
            if (activeGroup.ScopeKey is not null && scopeVal >= 0)
                charEdit[activeGroup.ScopeKey] = scopeVal;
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
                new Dictionary<string, object?> { [activeGroup.EditKey] = charEdit });
            if (_isClosed)
                return;
            ShowFeedback(
                ok ? Strings.T(lang, "角色属性已更新", "Character updated", "キャラ属性を更新しました")
                   : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
                ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void BoostCharacterButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || _session.Client is null || _renderedDef is null || _renderedDef.CharacterBoost.Count == 0)
                return;

            string lang = Strings.ResolveLanguage(App.Settings.Language);
            var charEdit = new Dictionary<string, object?> { ["target"] = _selectedCharTarget };
            foreach (var kv in _renderedDef.CharacterBoost)
                charEdit[kv.Key] = kv.Value;

            bool ok = await _session.Client.ApplySystem4ActionAsync(
                new Dictionary<string, object?> { ["exCharEdit"] = charEdit });
            if (_isClosed)
                return;
            ShowFeedback(
                ok ? Strings.T(lang, "已强化角色属性", "Character boosted", "キャラ属性を強化しました")
                   : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
                ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private static string GetSrItemTypeLabel(int type, string lang) => type switch
    {
        1 => Strings.T(lang, "消耗品", "Consumable", "消費"),
        2 => Strings.T(lang, "可装备", "Equippable", "装備"),
        3 => Strings.T(lang, "固定装备", "Fixed Equip", "固定装備"),
        9 => Strings.T(lang, "事件物品", "Event Item", "イベント"),
        _ => Strings.T(lang, "其他", "Other", "その他"),
    };

    private void RebuildSrItemCategoryCombo(string lang)
    {
        bool prevSuppress = _suppressEvents;
        _suppressEvents = true;
        try
        {
            int idx = Array.IndexOf(SrItemCategoryValues, _srItemCategory);
            if (idx < 0) idx = 0;
            SrItemCategoryCombo.Items.Clear();
            SrItemCategoryCombo.Items.Add(Strings.T(lang, "全部", "All", "すべて"));
            SrItemCategoryCombo.Items.Add(Strings.T(lang, "消耗品", "Consumables", "消費アイテム"));
            SrItemCategoryCombo.Items.Add(Strings.T(lang, "可装备", "Equippable", "装備可能"));
            SrItemCategoryCombo.Items.Add(Strings.T(lang, "固定装备", "Fixed Equip", "固定装備"));
            SrItemCategoryCombo.Items.Add(Strings.T(lang, "事件物品", "Event Items", "イベント"));
            SrItemCategoryCombo.Items.Add(Strings.T(lang, "已持有", "Owned", "所持中"));
            SrItemCategoryCombo.SelectedIndex = idx;
        }
        finally
        {
            _suppressEvents = prevSuppress;
        }
    }

    private static readonly HashSet<string> UnifiedItemPickerGames = new(StringComparer.OrdinalIgnoreCase)
    {
        "sengokurance", "dohnadohna", "evenicle", "eveniclerance", "eveniclegaiden", "evenicle2", "evenicle2rance", "rance01", "rance03", "rance10",
    };

    private void RefreshSrItemsFromState(ModifierGameDefinition def, string rawStateJson)
    {
        if (!UnifiedItemPickerGames.Contains(def.GameId))
        {
            SrItemsCard.Visibility = Visibility.Collapsed;
            return;
        }

        try
        {
            using var doc = JsonDocument.Parse(rawStateJson);
            if (doc.RootElement.ValueKind != JsonValueKind.Object)
            {
                SrItemsCard.Visibility = Visibility.Collapsed;
                return;
            }
            bool readingMod = false;
            JsonElement arr;
            if (doc.RootElement.TryGetProperty("srItems", out var srArr) && srArr.ValueKind == JsonValueKind.Array)
            {
                arr = srArr;
            }
            else if (doc.RootElement.TryGetProperty("modItems", out var modArr) && modArr.ValueKind == JsonValueKind.Array)
            {
                arr = modArr;
                readingMod = true;
            }
            else
            {
                SrItemsCard.Visibility = Visibility.Collapsed;
                return;
            }

            var updated = new List<SrItemEntry>();
            int seqId = 1;
            foreach (var el in arr.EnumerateArray())
            {
                if (el.ValueKind != JsonValueKind.Object)
                    continue;
                string modId = readingMod && el.TryGetProperty("id", out var midProp) && midProp.ValueKind == JsonValueKind.String
                    ? (midProp.GetString() ?? string.Empty).Trim()
                    : string.Empty;
                int id = el.TryGetProperty("itemId", out var idProp) && idProp.TryGetInt32(out int parsedId)
                    ? parsedId
                    : (readingMod ? seqId : -1);
                seqId++;
                if (readingMod && string.IsNullOrEmpty(modId))
                    continue;
                if (!readingMod && id < 1)
                    continue;
                string name = el.TryGetProperty("name", out var nProp) && nProp.ValueKind == JsonValueKind.String
                    ? (nProp.GetString() ?? string.Empty).Trim()
                    : string.Empty;
                if (string.IsNullOrEmpty(name))
                    continue;
                string desc = el.TryGetProperty("desc", out var dProp) && dProp.ValueKind == JsonValueKind.String
                    ? (dProp.GetString() ?? string.Empty).Trim()
                    : string.Empty;
                int type = el.TryGetProperty("type", out var tProp) && tProp.TryGetInt32(out int tv) ? tv : 0;
                int count = el.TryGetProperty("count", out var cProp) && cProp.TryGetInt32(out int cv) ? cv : 0;
                bool found = (el.TryGetProperty("found", out var fProp) && fProp.ValueKind == JsonValueKind.True) || count > 0;
                bool stackable = el.TryGetProperty("stackable", out var sProp)
                    ? sProp.ValueKind == JsonValueKind.True
                    : (readingMod || type == 1 || (id == 5 && type == 9));
                int maxCnt = el.TryGetProperty("maxCount", out var mProp) && mProp.TryGetInt32(out int mv) && mv > 0
                    ? mv
                    : (stackable ? 99 : 1);
                string owner = el.TryGetProperty("owner", out var oProp) && oProp.ValueKind == JsonValueKind.String
                    ? (oProp.GetString() ?? string.Empty).Trim()
                    : string.Empty;
                string category = el.TryGetProperty("category", out var catProp) && catProp.ValueKind == JsonValueKind.String
                    ? (catProp.GetString() ?? string.Empty).Trim()
                    : string.Empty;
                updated.Add(new SrItemEntry(id, name, desc, type, count, found, stackable, owner, modId, maxCnt, category));
            }

            if (updated.Count == 0)
            {
                SrItemsCard.Visibility = Visibility.Collapsed;
                return;
            }
            SrBatchRow.Visibility = readingMod ? Visibility.Collapsed : Visibility.Visible;

            bool changed = updated.Count != _liveSrItems.Count ||
                updated.Where((item, idx) => !_liveSrItems[idx].Equals(item)).Any();
            if (changed || SrItemsCard.Visibility != Visibility.Visible)
            {
                if ((DateTime.UtcNow - _lastSrItemUserEditUtc).TotalMilliseconds < 1000 && SrItemsCard.Visibility == Visibility.Visible)
                    return;
                _liveSrItems.Clear();
                _liveSrItems.AddRange(updated);
                SrItemsCard.Visibility = Visibility.Visible;
                if (SrItemSelectorCombo.IsDropDownOpen)
                {
                    _srItemsRebuildDeferred = true;
                }
                else
                {
                    _srItemsRebuildDeferred = false;
                    RebuildFilteredSrItems(preserveFocusedCount: true);
                }
            }
        }
        catch
        {
            // Ignore malformed state JSON while polling.
        }
    }

    private void RebuildFilteredSrItems(bool preserveFocusedCount)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string q = (SrItemSearchBox.Text ?? string.Empty).Trim().ToLowerInvariant();
        _filteredSrItems.Clear();
        int ownedCount = 0;
        foreach (var item in _liveSrItems)
        {
            if (item.Count > 0) ownedCount++;
            bool catOk = !string.IsNullOrEmpty(item.ModId)
                ? _srItemCategory switch
                {
                    0 => true,
                    -1 => item.Count > 0,
                    1 => item.Category == "consumable",
                    2 => item.Category == "equip",
                    3 => item.Category == "badge" || item.Category == "card",
                    9 => item.Category == "key" || item.Category == "item",
                    _ => false,
                }
                : _srItemCategory switch
                {
                    0 => true,
                    -1 => item.Count > 0,
                    _ => item.Type == _srItemCategory,
                };
            if (!catOk) continue;
            if (!string.IsNullOrEmpty(q))
            {
                string idStr = item.ItemId.ToString();
                bool hit = item.Name.ToLowerInvariant().Contains(q) ||
                    item.Desc.ToLowerInvariant().Contains(q) ||
                    idStr == q ||
                    ($"#{idStr}") == q;
                if (!hit) continue;
            }
            _filteredSrItems.Add(item);
        }

        SrItemsSummaryText.Text = Strings.T(
            lang,
            $"已持有 {ownedCount}/{_liveSrItems.Count} · 显示 {_filteredSrItems.Count}",
            $"Owned {ownedCount}/{_liveSrItems.Count} · Showing {_filteredSrItems.Count}",
            $"所持 {ownedCount}/{_liveSrItems.Count} · 表示 {_filteredSrItems.Count}");

        bool prevSuppress = _suppressEvents;
        _suppressEvents = true;
        try
        {
            SrItemSelectorCombo.Items.Clear();
            int selIdx = -1;
            for (int i = 0; i < _filteredSrItems.Count; i++)
            {
                var it = _filteredSrItems[i];
                string status = it.Count <= 0
                    ? Strings.T(lang, "未持有", "None", "未所持")
                    : (it.Stackable ? $"×{it.Count}" : Strings.T(lang, "已持有", "Owned", "所持中"));
                SrItemSelectorCombo.Items.Add($"#{it.ItemId} {it.Name} · {status}");
                if (it.ItemId == _selectedSrItemId)
                    selIdx = i;
            }
            if (_filteredSrItems.Count > 0)
            {
                if (selIdx < 0)
                {
                    selIdx = 0;
                    _selectedSrItemId = _filteredSrItems[0].ItemId;
                }
                SrItemSelectorCombo.SelectedIndex = selIdx;
            }
            else
            {
                _selectedSrItemId = -1;
            }
        }
        finally
        {
            _suppressEvents = prevSuppress;
        }

        UpdateSelectedSrItemPanel(preserveFocusedCount);
    }

    private SrItemEntry? GetSelectedSrItem()
    {
        int idx = SrItemSelectorCombo.SelectedIndex;
        if (idx >= 0 && idx < _filteredSrItems.Count)
            return _filteredSrItems[idx];
        return null;
    }

    private void UpdateSelectedSrItemPanel(bool preserveFocusedCount)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        var item = GetSelectedSrItem();
        if (item is null)
        {
            SrItemDetailText.Text = Strings.T(lang, "没有匹配的物品", "No matching items", "一致するアイテムがありません");
            SrItemStackablePanel.Visibility = Visibility.Collapsed;
            SrItemUniquePanel.Visibility = Visibility.Collapsed;
            return;
        }

        var parts = new List<string> { GetSrItemTypeLabel(item.Type, lang) };
        if (item.Count > 0 && !string.IsNullOrEmpty(item.Owner))
            parts.Add(Strings.T(lang, $"装备中：{item.Owner}", $"Equipped: {item.Owner}", $"装備中：{item.Owner}"));
        if (!string.IsNullOrEmpty(item.Desc))
            parts.Add(item.Desc);
        SrItemDetailText.Text = string.Join(" · ", parts);

        if (item.Stackable)
        {
            SrItemStackablePanel.Visibility = Visibility.Visible;
            SrItemUniquePanel.Visibility = Visibility.Collapsed;
            if (!preserveFocusedCount || SrItemCountBox.FocusState == FocusState.Unfocused)
                SrItemCountBox.Text = item.Count.ToString();
            SrItemClearButton.IsEnabled = item.Count > 0;
            SrItemAdd1Button.IsEnabled = item.Count < item.MaxCount;
            SrItemAdd10Button.IsEnabled = item.Count < item.MaxCount;
            SrItemMax99Button.Content = item.MaxCount.ToString();
            SrItemMax99Button.IsEnabled = item.Count < item.MaxCount;
        }
        else
        {
            SrItemStackablePanel.Visibility = Visibility.Collapsed;
            SrItemUniquePanel.Visibility = Visibility.Visible;
            SrItemGiveButton.IsEnabled = item.Count <= 0;
            SrItemRemoveButton.IsEnabled = item.Count > 0;
        }
    }

    private async Task ApplySelectedSrItemCountAsync(int nextCount)
    {
        _lastSrItemUserEditUtc = DateTime.UtcNow;
        if (_isClosed || _session.Client is null)
            return;
        var item = GetSelectedSrItem();
        if (item is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        int clamped = Math.Clamp(nextCount, 0, item.MaxCount);
        Dictionary<string, object?> payload = !string.IsNullOrEmpty(item.ModId)
            ? new Dictionary<string, object?>
            {
                ["modItemEdit"] = new Dictionary<string, object?>
                {
                    ["id"] = item.ModId,
                    ["count"] = clamped,
                },
            }
            : new Dictionary<string, object?>
            {
                ["srItemEdit"] = new Dictionary<string, object?>
                {
                    ["itemId"] = item.ItemId,
                    ["count"] = clamped,
                },
            };
        bool ok = await _session.Client.ApplySystem4ActionAsync(payload);
        if (_isClosed)
            return;

        if (ok)
        {
            int idx = _liveSrItems.FindIndex(x => x.ItemId == item.ItemId);
            if (idx >= 0)
            {
                _liveSrItems[idx] = item with
                {
                    Count = clamped,
                    Found = clamped > 0 || item.Found,
                    Owner = clamped == 0 ? string.Empty : item.Owner,
                };
                RebuildFilteredSrItems(preserveFocusedCount: false);
            }
        }

        ShowFeedback(
            ok ? (clamped == 0
                    ? Strings.T(lang, $"已移除：{item.Name}", $"Removed: {item.Name}", $"削除しました：{item.Name}")
                    : (item.Stackable
                        ? $"{item.Name} → ×{clamped}"
                        : Strings.T(lang, $"已获得：{item.Name}", $"Obtained: {item.Name}", $"入手しました：{item.Name}")))
               : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
    }

    private async Task ApplySrItemBatchWithConfirmAsync(string actionKey, string zhLabel, string enLabel, string jaLabel)
    {
        if (_isClosed || _session.Client is null || _confirmDialogOpen)
            return;
        XamlRoot? xamlRoot = Content?.XamlRoot ?? RootGrid.XamlRoot;
        if (xamlRoot is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string title = Strings.T(lang, zhLabel, enLabel, jaLabel);
        ContentDialogResult confirmResult;
        _confirmDialogOpen = true;
        try
        {
            var dialog = new ContentDialog
            {
                XamlRoot = xamlRoot,
                RequestedTheme = RootGrid.RequestedTheme,
                Title = Strings.T(lang, "确认批量获取物品", "Confirm Batch Item Grant", "アイテム一括入手の確認"),
                Content = new TextBlock
                {
                    Text = Strings.T(
                        lang,
                        $"即将执行「{title}」，此操作会批量修改物品栏，建议先手动保存。确定继续吗？",
                        $"Run \"{title}\"? This modifies your inventory in bulk. Continue?",
                        $"「{title}」を実行しますか？アイテム所持数が一括変更されます。"),
                    TextWrapping = TextWrapping.Wrap,
                },
                PrimaryButtonText = Strings.T(lang, "确认执行", "Confirm", "実行"),
                CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
                DefaultButton = ContentDialogButton.Close,
            };
            confirmResult = await dialog.ShowAsync();
        }
        catch
        {
            return;
        }
        finally
        {
            _confirmDialogOpen = false;
        }

        if (confirmResult != ContentDialogResult.Primary || _isClosed || _session.Client is null)
            return;

        bool ok = await _session.Client.ApplySystem4ActionAsync(
            new Dictionary<string, object?> { [actionKey] = true });
        if (_isClosed)
            return;
        ShowFeedback(
            ok ? Strings.T(lang, $"已执行：{title}", $"Applied: {title}", $"実行しました：{title}")
               : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
            ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        _ = PollLiveStateAsync();
    }

    private void SrItemSearchBox_TextChanged(object sender, TextChangedEventArgs e)
    {
        if (_suppressEvents) return;
        RebuildFilteredSrItems(preserveFocusedCount: false);
    }

    private void SrItemCategoryCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressEvents) return;
        int idx = SrItemCategoryCombo.SelectedIndex;
        if (idx >= 0 && idx < SrItemCategoryValues.Length)
        {
            _srItemCategory = SrItemCategoryValues[idx];
            RebuildFilteredSrItems(preserveFocusedCount: false);
        }
    }

    private void SrItemSelectorCombo_DropDownClosed(object? sender, object e)
    {
        if (_srItemsRebuildDeferred)
        {
            _srItemsRebuildDeferred = false;
            RebuildFilteredSrItems(preserveFocusedCount: true);
        }
    }

    private void SrItemSelectorCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressEvents) return;
        var item = GetSelectedSrItem();
        _selectedSrItemId = item?.ItemId ?? -1;
        UpdateSelectedSrItemPanel(preserveFocusedCount: false);
    }

    private async void SrItemSetCountButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (int.TryParse((SrItemCountBox.Text ?? string.Empty).Trim(), out int count))
                await ApplySelectedSrItemCountAsync(count);
        }
        catch { }
    }

    private async void SrItemClearButton_Click(object sender, RoutedEventArgs e)
    {
        try { await ApplySelectedSrItemCountAsync(0); } catch { }
    }

    private async void SrItemAdd1Button_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            var item = GetSelectedSrItem();
            if (item is not null) await ApplySelectedSrItemCountAsync(item.Count + 1);
        }
        catch { }
    }

    private async void SrItemAdd10Button_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            var item = GetSelectedSrItem();
            if (item is not null) await ApplySelectedSrItemCountAsync(item.Count + 10);
        }
        catch { }
    }

    private async void SrItemMax99Button_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            var item = GetSelectedSrItem();
            if (item is not null) await ApplySelectedSrItemCountAsync(item.MaxCount);
        }
        catch { }
    }

    private async void SrItemGiveButton_Click(object sender, RoutedEventArgs e)
    {
        try { await ApplySelectedSrItemCountAsync(1); } catch { }
    }

    private async void SrItemRemoveButton_Click(object sender, RoutedEventArgs e)
    {
        try { await ApplySelectedSrItemCountAsync(0); } catch { }
    }

    private async void SrAllConsumablesButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            await ApplySrItemBatchWithConfirmAsync(
                "srGiveAllConsumables", "全部消耗品 ×99", "All Consumables ×99", "全消費アイテム ×99");
        }
        catch { }
    }

    private async void SrAllEquipsButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            await ApplySrItemBatchWithConfirmAsync(
                "srGiveAllEquips", "全部普通装备", "All Equippable Items", "全通常装備");
        }
        catch { }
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

    private void ShowFeedback(
        string message,
        InfoBarSeverity severity = InfoBarSeverity.Informational,
        ButtonBase? actionButton = null)
    {
        FeedbackBar.ActionButton = actionButton;
        FeedbackBar.Message = message;
        FeedbackBar.Severity = severity;
        FeedbackBar.IsOpen = true;
    }

    private void SetCompactStatus(string? message, bool autoHide = false)
    {
        _compactStatusTimer.Stop();
        if (string.IsNullOrWhiteSpace(message))
        {
            CompactStatusText.Text = string.Empty;
            CompactStatusText.Visibility = Visibility.Collapsed;
            return;
        }

        CompactStatusText.Text = message;
        CompactStatusText.Visibility = Visibility.Visible;
        if (autoHide)
            _compactStatusTimer.Start();
    }

    private void UpdateScreenshotButtonState()
    {
        bool supported = _session.SupportsScreenshot;
        bool enabled = supported && !_screenshotInFlight && !_isClosed;
        bool openEnabled = supported && !_isClosed;
        HeaderScreenshotActions.Visibility = supported && !_isCollapsed ? Visibility.Visible : Visibility.Collapsed;
        HeaderScreenshotButton.Visibility = supported && !_isCollapsed ? Visibility.Visible : Visibility.Collapsed;
        HeaderOpenScreenshotsButton.Visibility = supported && !_isCollapsed ? Visibility.Visible : Visibility.Collapsed;
        CompactScreenshotButton.Visibility = supported ? Visibility.Visible : Visibility.Collapsed;
        CompactOpenScreenshotsButton.Visibility = supported ? Visibility.Visible : Visibility.Collapsed;
        HeaderScreenshotButton.IsEnabled = enabled;
        CompactScreenshotButton.IsEnabled = enabled;
        HeaderOpenScreenshotsButton.IsEnabled = openEnabled;
        CompactOpenScreenshotsButton.IsEnabled = openEnabled;
    }

    private static string FormatScreenshotError(string lang, string? error) => error switch
    {
        "busy" => Strings.T(lang, "正在截图中，请稍候", "Screenshot already in progress", "撮影処理中です"),
        "timeout" => Strings.T(lang, "截图超时，请确认游戏画面正在渲染", "Screenshot timed out — check that the game is rendering", "タイムアウトしました。ゲームが描画中か確認してください"),
        "mkdir_failed" => Strings.T(lang, "无法创建截图保存目录", "Could not create screenshot directory", "保存先フォルダーを作成できませんでした"),
        "invalid_path" or "Missing path" => Strings.T(lang, "无效的截图保存路径", "Invalid screenshot path", "無効な保存先パスです"),
        "vm_stopped" or "not_running" => Strings.T(lang, "游戏进程已停止", "Game process has stopped", "ゲームプロセスが停止しました"),
        "unsupported" => Strings.T(lang, "当前引擎不支持纯净截图", "Clean screenshot is not supported by this engine", "このエンジンはクリーン撮影に対応していません"),
        "capture_failed" or "failed" or null or "" => Strings.T(lang, "纯净截图失败，请稍后重试", "Clean screenshot failed", "クリーン撮影に失敗しました"),
        _ => Strings.T(lang, $"纯净截图失败（{error}）", $"Clean screenshot failed ({error})", $"クリーン撮影に失敗しました（{error}）"),
    };

    private async void ScreenshotButton_Click(object sender, RoutedEventArgs e)
    {
        if (_screenshotInFlight || _isClosed || !_session.SupportsScreenshot)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        _screenshotInFlight = true;
        UpdateScreenshotButtonState();
        SetCompactStatus(
            Strings.T(lang, "正在截取纯净画面...", "Capturing clean screenshot...", "クリーン撮影中…"),
            autoHide: false);
        try
        {
            var result = await _session.TakeCleanScreenshotAsync();
            if (_isClosed)
                return;

            if (result.Ok)
            {
                if (!string.IsNullOrWhiteSpace(result.Path))
                    _lastScreenshotPath = result.Path;
                string fileName = Path.GetFileName(result.Path);
                if (string.IsNullOrWhiteSpace(fileName))
                    fileName = result.Path;
                string msg = Strings.T(
                    lang,
                    $"纯净截图已保存：{fileName}",
                    $"Clean screenshot saved: {fileName}",
                    $"スクリーンショットを保存しました：{fileName}");
                var openFolderButton = new Button
                {
                    Content = Strings.T(lang, "打开截图目录", "Open Screenshots Folder", "スクリーンショットフォルダを開く"),
                    Style = (Style)Application.Current.Resources["HubSecondaryButton"],
                };
                openFolderButton.Click += OpenScreenshotsFolderButton_Click;
                ShowFeedback(msg, InfoBarSeverity.Success, openFolderButton);
                SetCompactStatus(msg, autoHide: true);
            }
            else
            {
                string errMsg = FormatScreenshotError(lang, result.Error);
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
                SetCompactStatus(errMsg, autoHide: true);
            }
        }
        catch
        {
            if (!_isClosed)
            {
                string errMsg = FormatScreenshotError(lang, null);
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
                SetCompactStatus(errMsg, autoHide: true);
            }
        }
        finally
        {
            _screenshotInFlight = false;
            if (!_isClosed)
                UpdateScreenshotButtonState();
        }
    }

    private async void OpenScreenshotsFolderButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            await OpenScreenshotsFolderAsync();
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async Task OpenScreenshotsFolderAsync()
    {
        if (_isClosed)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        try
        {
            string? lastPath = _lastScreenshotPath ?? _session.LastScreenshotPath;
            string dataRoot = _session.DataRoot;
            IReadOnlyList<string> args = await Task.Run(() =>
                RuntimeControlClient.BuildExplorerRevealArgumentList(dataRoot, lastPath));
            if (_isClosed)
                return;
            if (args.Count == 0)
                throw new InvalidOperationException("Screenshot directory unavailable.");

            var psi = new ProcessStartInfo
            {
                FileName = EngineLauncher.ResolveExplorerExecutablePath(),
                UseShellExecute = false,
            };
            foreach (string arg in args)
                psi.ArgumentList.Add(arg);
            using var _ = Process.Start(psi);
        }
        catch
        {
            if (!_isClosed)
            {
                string errMsg = Strings.T(
                    lang,
                    "无法打开截图目录",
                    "Could not open screenshots folder",
                    "スクリーンショットフォルダを開けませんでした");
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
                SetCompactStatus(errMsg, autoHide: true);
            }
        }
    }

    private QuickSaveSlotRow BuildQuickSaveSlotRow(int slot)
    {
        var slotCardStyle = (Style)RootGrid.Resources["QuickSaveSlotCardStyle"];
        var badgeTextStyle = (Style)RootGrid.Resources["QuickSaveBadgeTextStyle"];
        var badgeStyle = (Style)Application.Current.Resources["HubBadge"];
        var primaryButtonStyle = (Style)Application.Current.Resources["HubPrimaryButton"];
        var secondaryButtonStyle = (Style)Application.Current.Resources["HubSecondaryButton"];

        var titleText = new TextBlock
        {
            FontSize = 13,
            FontWeight = FontWeights.SemiBold,
            VerticalAlignment = VerticalAlignment.Center,
        };
        Grid.SetColumn(titleText, 0);

        var metaText = new TextBlock
        {
            FontSize = 11,
            Opacity = 0.74,
            VerticalAlignment = VerticalAlignment.Center,
            TextTrimming = TextTrimming.CharacterEllipsis,
        };
        Grid.SetColumn(metaText, 1);

        var statusBadgeText = new TextBlock
        {
            Style = badgeTextStyle,
        };
        var statusBadge = new Border
        {
            Style = badgeStyle,
            Padding = new Thickness(8, 2, 8, 2),
            VerticalAlignment = VerticalAlignment.Center,
            Child = statusBadgeText,
        };
        Grid.SetColumn(statusBadge, 2);

        var incompatibleBadgeText = new TextBlock
        {
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(0xFF, 0xF4, 0x51, 0x1E)),
        };
        var incompatibleBadge = new Border
        {
            Background = new SolidColorBrush(ColorHelper.FromArgb(0x2E, 0xD8, 0x43, 0x15)),
            CornerRadius = new CornerRadius(12),
            Padding = new Thickness(8, 2, 8, 2),
            VerticalAlignment = VerticalAlignment.Center,
            Visibility = Visibility.Collapsed,
            Child = incompatibleBadgeText,
        };
        Grid.SetColumn(incompatibleBadge, 2);

        var headerGrid = new Grid { ColumnSpacing = 8 };
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        headerGrid.Children.Add(titleText);
        headerGrid.Children.Add(metaText);
        headerGrid.Children.Add(statusBadge);
        headerGrid.Children.Add(incompatibleBadge);

        var saveButton = new Button
        {
            Tag = slot,
            Style = primaryButtonStyle,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            MinHeight = 30,
            Padding = new Thickness(10, 4, 10, 4),
            FontSize = 12,
        };
        saveButton.Click += QuickSaveSaveButton_Click;
        Grid.SetColumn(saveButton, 0);

        var loadButton = new Button
        {
            Tag = slot,
            Style = secondaryButtonStyle,
            HorizontalAlignment = HorizontalAlignment.Stretch,
            MinHeight = 30,
            Padding = new Thickness(10, 4, 10, 4),
            FontSize = 12,
            IsEnabled = false,
        };
        loadButton.Click += QuickSaveLoadButton_Click;
        Grid.SetColumn(loadButton, 1);

        var deleteButton = new Button
        {
            Tag = slot,
            Style = secondaryButtonStyle,
            MinWidth = 34,
            MinHeight = 30,
            Padding = new Thickness(8, 2, 8, 2),
            Foreground = new SolidColorBrush(ColorHelper.FromArgb(0xFF, 0xE5, 0x39, 0x35)),
            IsEnabled = false,
            Content = new FontIcon
            {
                Glyph = "\uE74D",
                FontSize = 14,
            },
        };
        deleteButton.Click += QuickSaveDeleteButton_Click;
        Grid.SetColumn(deleteButton, 2);

        var buttonGrid = new Grid { ColumnSpacing = 6 };
        buttonGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        buttonGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        buttonGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        buttonGrid.Children.Add(saveButton);
        buttonGrid.Children.Add(loadButton);
        buttonGrid.Children.Add(deleteButton);

        var contentStack = new StackPanel
        {
            Spacing = 8,
            VerticalAlignment = VerticalAlignment.Center,
        };
        contentStack.Children.Add(headerGrid);
        contentStack.Children.Add(buttonGrid);
        Grid.SetColumn(contentStack, 1);

        var thumbnailImage = new Image
        {
            Stretch = Stretch.UniformToFill,
            Visibility = Visibility.Collapsed,
        };
        var thumbnailPlaceholderText = new TextBlock
        {
            FontSize = 11,
            FontWeight = FontWeights.SemiBold,
            Opacity = 0.56,
            HorizontalAlignment = HorizontalAlignment.Center,
            VerticalAlignment = VerticalAlignment.Center,
        };
        var thumbnailContent = new Grid();
        thumbnailContent.Children.Add(thumbnailPlaceholderText);
        thumbnailContent.Children.Add(thumbnailImage);

        var thumbnailBorder = new Border
        {
            Width = 104,
            Height = 62,
            CornerRadius = new CornerRadius(8),
            Background = new SolidColorBrush(ColorHelper.FromArgb(0x22, 0x80, 0x80, 0x80)),
            BorderBrush = new SolidColorBrush(ColorHelper.FromArgb(0x33, 0x80, 0x80, 0x80)),
            BorderThickness = new Thickness(1),
            VerticalAlignment = VerticalAlignment.Center,
            Child = thumbnailContent,
        };
        Grid.SetColumn(thumbnailBorder, 0);

        var rowGrid = new Grid { ColumnSpacing = 10 };
        rowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        rowGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        rowGrid.Children.Add(thumbnailBorder);
        rowGrid.Children.Add(contentStack);

        var container = new Border
        {
            Style = slotCardStyle,
            Child = rowGrid,
        };

        return new QuickSaveSlotRow(
            slot,
            container,
            thumbnailImage,
            thumbnailPlaceholderText,
            titleText,
            metaText,
            statusBadge,
            statusBadgeText,
            incompatibleBadge,
            incompatibleBadgeText,
            saveButton,
            loadButton,
            deleteButton);
    }

    private void ApplyQuickSaveList(QuickSaveListState list)
    {
        _quickSaveList = list;
        QuickSaveCard.Visibility = list.Supported ? Visibility.Visible : Visibility.Collapsed;
        RenderQuickSaveSlots(Strings.ResolveLanguage(App.Settings.Language));
    }

    private void RenderQuickSaveSlots(string lang)
    {
        var slotMap = new Dictionary<int, QuickSaveSlotInfo>();
        if (_quickSaveList is not null)
        {
            foreach (var info in _quickSaveList.Slots)
                slotMap[info.Slot] = info;
        }

        int visibleSlots = _quickSaveList is { MaxSlots: > 0 }
            ? Math.Min(_quickSaveSlotRows.Length, _quickSaveList.MaxSlots)
            : _quickSaveSlotRows.Length;

        string saveLabel = Strings.T(lang, "保存", "Save", "保存");
        string loadLabel = Strings.T(lang, "读取", "Load", "読込");
        string deleteTooltip = Strings.T(lang, "删除槽位", "Delete slot", "スロットを削除");
        string emptyBadge = Strings.T(lang, "空槽位", "Empty", "空き");
        string savedBadge = Strings.T(lang, "已保存", "Saved", "保存済み");
        string incompatibleBadge = Strings.T(lang, "不兼容", "Incompatible", "非互換");

        foreach (var row in _quickSaveSlotRows)
        {
            row.Container.Visibility = row.Slot <= visibleSlots ? Visibility.Visible : Visibility.Collapsed;
            row.TitleText.Text = Strings.T(lang, $"槽位 {row.Slot}", $"Slot {row.Slot}", $"スロット {row.Slot}");
            bool isDefaultSlot = row.Slot == QuickSaveListState.DefaultSlot;
            row.SaveButton.Content = isDefaultSlot ? $"{saveLabel} (F5)" : saveLabel;
            row.LoadButton.Content = isDefaultSlot ? $"{loadLabel} (F7)" : loadLabel;
            ToolTipService.SetToolTip(
                row.SaveButton,
                isDefaultSlot
                    ? Strings.T(lang, "即时保存到槽位 1（快捷键 F5）", "Quick Save to Slot 1 (Shortcut: F5)", "スロット 1 にクイックセーブ（ショートカット: F5）")
                    : null);
            ToolTipService.SetToolTip(
                row.LoadButton,
                isDefaultSlot
                    ? Strings.T(lang, "读取槽位 1（快捷键 F7）", "Quick Load Slot 1 (Shortcut: F7)", "スロット 1 をクイックロード（ショートカット: F7）")
                    : null);
            ToolTipService.SetToolTip(row.DeleteButton, deleteTooltip);
            AutomationProperties.SetName(
                row.DeleteButton,
                Strings.T(lang, $"删除槽位 {row.Slot}", $"Delete Slot {row.Slot}", $"スロット {row.Slot} を削除"));

            slotMap.TryGetValue(row.Slot, out var info);
            bool exists = info?.Exists == true;
            bool compatible = info?.Compatible == true;

            if (!exists)
            {
                row.MetaText.Text = Strings.T(lang, "尚未保存", "Empty slot", "未保存");
                row.StatusBadge.Visibility = Visibility.Visible;
                row.StatusBadge.Opacity = 0.72;
                row.StatusBadgeText.Text = emptyBadge;
                row.IncompatibleBadge.Visibility = Visibility.Collapsed;
            }
            else if (!compatible)
            {
                string ts = FormatQuickSaveTimestamp(info!.TimestampMs);
                row.MetaText.Text = string.IsNullOrEmpty(ts)
                    ? Strings.T(lang, "版本不匹配（不可读取）", "Version mismatch", "バージョン不一致")
                    : ts;
                row.StatusBadge.Visibility = Visibility.Collapsed;
                row.IncompatibleBadge.Visibility = Visibility.Visible;
                row.IncompatibleBadgeText.Text = incompatibleBadge;
            }
            else
            {
                string ts = FormatQuickSaveTimestamp(info!.TimestampMs);
                row.MetaText.Text = string.IsNullOrEmpty(ts) ? savedBadge : ts;
                row.StatusBadge.Visibility = Visibility.Visible;
                row.StatusBadge.Opacity = 1.0;
                row.StatusBadgeText.Text = savedBadge;
                row.IncompatibleBadge.Visibility = Visibility.Collapsed;
            }

            row.SaveButton.IsEnabled = !_quickSaveBusy;
            row.LoadButton.IsEnabled = !_quickSaveBusy && exists && compatible;
            row.DeleteButton.IsEnabled = !_quickSaveBusy && exists;

            row.ThumbnailPlaceholderText.Text = exists
                ? $"#{row.Slot}"
                : Strings.T(lang, "空", "Empty", "空");
            UpdateQuickSaveThumbnail(row, exists, info?.ThumbnailPath, info?.TimestampMs ?? 0);
        }

        QuickSaveRefreshButton.IsEnabled = !_quickSaveBusy;
    }

    private void UpdateQuickSaveThumbnail(QuickSaveSlotRow row, bool exists, string? thumbnailPath, long timestampMs)
    {
        if (!exists || string.IsNullOrWhiteSpace(thumbnailPath))
        {
            row.ThumbnailLoadSeq++;
            row.LoadedThumbnailPath = null;
            row.LoadedThumbnailTimestampMs = 0;
            row.ThumbnailImage.Source = null;
            row.ThumbnailImage.Visibility = Visibility.Collapsed;
            row.ThumbnailPlaceholderText.Visibility = Visibility.Visible;
            return;
        }

        if (string.Equals(row.LoadedThumbnailPath, thumbnailPath, StringComparison.OrdinalIgnoreCase) &&
            row.LoadedThumbnailTimestampMs == timestampMs &&
            row.ThumbnailImage.Source is not null)
        {
            return;
        }

        int seq = ++row.ThumbnailLoadSeq;
        _ = LoadQuickSaveThumbnailAsync(row, seq, thumbnailPath, timestampMs);
    }

    private async Task LoadQuickSaveThumbnailAsync(QuickSaveSlotRow row, int seq, string path, long timestampMs)
    {
        try
        {
            byte[]? bytes = await Task.Run(() => TryReadFileBytesUnshared(path));
            if (_isClosed || seq != row.ThumbnailLoadSeq)
                return;

            if (bytes is null || bytes.Length == 0)
            {
                row.LoadedThumbnailPath = null;
                row.LoadedThumbnailTimestampMs = 0;
                row.ThumbnailImage.Source = null;
                row.ThumbnailImage.Visibility = Visibility.Collapsed;
                row.ThumbnailPlaceholderText.Visibility = Visibility.Visible;
                return;
            }

            using var stream = new InMemoryRandomAccessStream();
            using (var writer = new DataWriter(stream))
            {
                writer.WriteBytes(bytes);
                await writer.StoreAsync();
                writer.DetachStream();
            }
            stream.Seek(0);

            var bitmap = new BitmapImage { DecodePixelWidth = 208 };
            await bitmap.SetSourceAsync(stream);
            if (_isClosed || seq != row.ThumbnailLoadSeq)
                return;

            row.LoadedThumbnailPath = path;
            row.LoadedThumbnailTimestampMs = timestampMs;
            row.ThumbnailImage.Source = bitmap;
            row.ThumbnailImage.Visibility = Visibility.Visible;
            row.ThumbnailPlaceholderText.Visibility = Visibility.Collapsed;
        }
        catch
        {
            if (_isClosed || seq != row.ThumbnailLoadSeq)
                return;
            row.LoadedThumbnailPath = null;
            row.LoadedThumbnailTimestampMs = 0;
            row.ThumbnailImage.Source = null;
            row.ThumbnailImage.Visibility = Visibility.Collapsed;
            row.ThumbnailPlaceholderText.Visibility = Visibility.Visible;
        }
    }

    private static byte[]? TryReadFileBytesUnshared(string path)
    {
        try
        {
            if (!File.Exists(path))
                return null;
            return File.ReadAllBytes(path);
        }
        catch
        {
            return null;
        }
    }

    private void SetQuickSaveStatus(string? message)
    {
        if (string.IsNullOrWhiteSpace(message))
        {
            QuickSaveStatusText.Text = string.Empty;
            QuickSaveStatusText.Visibility = Visibility.Collapsed;
        }
        else
        {
            QuickSaveStatusText.Text = message;
            QuickSaveStatusText.Visibility = Visibility.Visible;
        }
    }

    private void SetQuickSaveBusy(bool busy, string? statusMessage = null)
    {
        _quickSaveBusy = busy;
        RestartGameButton.IsEnabled = _session.SupportsRuntimeIpc && !busy;
        if (statusMessage is not null)
            SetQuickSaveStatus(statusMessage);
        RenderQuickSaveSlots(Strings.ResolveLanguage(App.Settings.Language));
    }

    private static bool TryGetSlotTag(object sender, out int slot)
    {
        slot = 0;
        if (sender is not FrameworkElement fe)
            return false;
        if (fe.Tag is int i)
        {
            slot = i;
            return slot > 0;
        }
        return fe.Tag is string s && int.TryParse(s, out slot) && slot > 0;
    }

    private static string FormatQuickSaveTimestamp(long timestampMs)
    {
        if (timestampMs <= 0)
            return string.Empty;
        try
        {
            return DateTimeOffset.FromUnixTimeMilliseconds(timestampMs)
                .ToLocalTime()
                .ToString("yyyy-MM-dd HH:mm:ss");
        }
        catch
        {
            return string.Empty;
        }
    }

    private static string FormatQuickSaveError(string lang, string? error) => error switch
    {
        "movie_playing" => Strings.T(lang, "视频播放期间无法即时存档", "Unavailable during movie playback", "動画再生中はクイックセーブできません"),
        "ain_mismatch" => Strings.T(lang, "该存档与当前游戏版本不匹配", "Incompatible with current game version", "現在のゲームとバージョンが一致しません"),
        "slot_empty" => Strings.T(lang, "该槽位为空", "Slot is empty", "スロットが空です"),
        "timeout" => Strings.T(lang, "游戏正忙，请稍后重试", "Game is busy, please try again", "ゲームがビジー状態です。再試行してください"),
        "busy" => Strings.T(lang, "操作进行中，请稍候", "Operation in progress", "処理中です"),
        "unsupported" => Strings.T(lang, "当前引擎不支持即时存档", "Not supported by this engine", "このエンジンでは未対応です"),
        "no_save_dir" => Strings.T(lang, "未找到存档目录", "Save directory unavailable", "セーブフォルダが見つかりません"),
        "not_ready" => Strings.T(lang, "游戏尚未就绪，请稍后重试", "Game is not ready yet", "ゲームの初期化が完了していません"),
        "invalid_slot" => Strings.T(lang, "无效的存档槽位", "Invalid quick save slot", "無効なスロットです"),
        "invalid_header" or "unsupported_version" => Strings.T(lang, "存档文件损坏或版本不兼容", "Save state is corrupted or incompatible", "セーブデータが破損しているか非対応です"),
        "vm_stopped" => Strings.T(lang, "游戏进程已停止", "Game process has stopped", "ゲームプロセスが停止しました"),
        null or "" => Strings.T(lang, "操作超时或无法连接游戏引擎", "Timed out or engine unavailable", "タイムアウトしたか、ゲームエンジンに接続できません"),
        _ => Strings.T(lang, $"操作失败（{error}）", $"Operation failed ({error})", $"操作に失敗しました ({error})"),
    };

    private async void QuickSaveRefreshButton_Click(object sender, RoutedEventArgs e)
    {
        if (_quickSaveBusy || _confirmDialogOpen || _isClosed || _session.Client is not { } client)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        SetQuickSaveBusy(true, Strings.T(lang, "正在刷新即时存档槽位...", "Refreshing quick save slots...", "クイックセーブ一覧を更新中…"));
        try
        {
            var list = await client.GetQuickSaveListAsync();
            if (_isClosed)
                return;

            if (list is not null)
            {
                _quickSaveLoaded = true;
                ApplyQuickSaveList(list);
                SetQuickSaveStatus(Strings.T(lang, "已刷新即时存档列表", "Quick save slots refreshed", "クイックセーブ一覧を更新しました"));
            }
            else
            {
                string errMsg = FormatQuickSaveError(lang, null);
                SetQuickSaveStatus(errMsg);
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            if (!_isClosed)
                SetQuickSaveBusy(false);
            else
                _quickSaveBusy = false;
        }
    }

    private async void QuickSaveSaveButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (!TryGetSlotTag(sender, out int slot))
                return;
            await QuickSaveSlotAsync(slot);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private Task QuickSaveDefaultSlotAsync() => QuickSaveSlotAsync(QuickSaveListState.DefaultSlot);

    private async Task QuickSaveSlotAsync(int slot)
    {
        if (_quickSaveBusy || _confirmDialogOpen || _isClosed || _session.Client is not { } client)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string savingMsg = Strings.T(lang, $"正在保存到槽位 {slot}...", $"Saving to Slot {slot}...", $"スロット {slot} に保存中…");
        SetQuickSaveBusy(true, savingMsg);
        SetCompactStatus(savingMsg, autoHide: false);
        try
        {
            var result = await client.QuickSaveAsync(slot);
            if (_isClosed)
                return;

            if (result is { Ok: true })
            {
                if (slot >= 1 && slot <= _quickSaveSlotRows.Length)
                    _quickSaveSlotRows[slot - 1].LoadedThumbnailPath = null;
                var list = await client.GetQuickSaveListAsync();
                if (_isClosed)
                    return;
                if (list is not null)
                {
                    _quickSaveLoaded = true;
                    ApplyQuickSaveList(list);
                }

                string msg = Strings.T(lang, $"已保存到槽位 {slot}", $"Saved to Slot {slot}", $"スロット {slot} に保存しました");
                SetQuickSaveStatus(msg);
                ShowFeedback(msg, InfoBarSeverity.Success);
                SetCompactStatus(msg, autoHide: true);
            }
            else
            {
                string errMsg = FormatQuickSaveError(lang, result?.Error);
                SetQuickSaveStatus(errMsg);
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
                SetCompactStatus(errMsg, autoHide: true);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            if (!_isClosed)
                SetQuickSaveBusy(false);
            else
                _quickSaveBusy = false;
        }
    }

    private async void QuickSaveLoadButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (!TryGetSlotTag(sender, out int slot))
                return;
            await QuickLoadSlotAsync(slot);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private Task QuickLoadDefaultSlotAsync() => QuickLoadSlotAsync(QuickSaveListState.DefaultSlot);

    private async Task QuickLoadSlotAsync(int slot)
    {
        if (_quickSaveBusy || _confirmDialogOpen || _isClosed || _session.Client is not { } client)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string loadingMsg = Strings.T(lang, $"正在读取槽位 {slot}...", $"Loading Slot {slot}...", $"スロット {slot} を読込中…");
        SetQuickSaveBusy(true, loadingMsg);
        SetCompactStatus(loadingMsg, autoHide: false);
        try
        {
            var result = await client.QuickLoadAsync(slot);
            if (_isClosed)
                return;

            if (result is { Ok: true })
            {
                string msg = Strings.T(lang, $"已读取槽位 {slot}", $"Loaded Slot {slot}", $"スロット {slot} を復元しました");
                SetQuickSaveStatus(msg);
                ShowFeedback(msg, InfoBarSeverity.Success);
                SetCompactStatus(msg, autoHide: true);
            }
            else
            {
                string errMsg = FormatQuickSaveError(lang, result?.Error);
                SetQuickSaveStatus(errMsg);
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
                SetCompactStatus(errMsg, autoHide: true);
            }

            if (result is not null)
            {
                if (slot >= 1 && slot <= _quickSaveSlotRows.Length)
                    _quickSaveSlotRows[slot - 1].LoadedThumbnailPath = null;
                var list = await client.GetQuickSaveListAsync();
                if (_isClosed)
                    return;
                if (list is not null)
                {
                    _quickSaveLoaded = true;
                    ApplyQuickSaveList(list);
                }
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            if (!_isClosed)
                SetQuickSaveBusy(false);
            else
                _quickSaveBusy = false;
        }
    }

    private async void QuickSaveDeleteButton_Click(object sender, RoutedEventArgs e)
    {
        if (_quickSaveBusy || _confirmDialogOpen || _isClosed || _session.Client is not { } || !TryGetSlotTag(sender, out int slot))
            return;

        XamlRoot? xamlRoot = Content?.XamlRoot ?? RootGrid.XamlRoot;
        if (xamlRoot is null)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ContentDialogResult confirmResult;
        _confirmDialogOpen = true;
        try
        {
            var dialog = new ContentDialog
            {
                XamlRoot = xamlRoot,
                RequestedTheme = RootGrid.RequestedTheme,
                Title = Strings.T(lang, "确认删除即时存档", "Delete Quick Save", "クイックセーブを削除"),
                Content = new TextBlock
                {
                    Text = Strings.T(
                        lang,
                        $"确定要删除槽位 {slot} 的即时存档吗？此操作无法撤销。",
                        $"Delete quick save in Slot {slot}? This cannot be undone.",
                        $"スロット {slot} のクイックセーブを削除しますか？この操作は取り消せません。"),
                    TextWrapping = TextWrapping.Wrap,
                },
                PrimaryButtonText = Strings.T(lang, "删除", "Delete", "削除"),
                CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
                DefaultButton = ContentDialogButton.Close,
            };
            confirmResult = await dialog.ShowAsync();
        }
        catch
        {
            return;
        }
        finally
        {
            _confirmDialogOpen = false;
        }

        if (confirmResult != ContentDialogResult.Primary || _quickSaveBusy || _isClosed || _session.Client is not { } client)
            return;

        lang = Strings.ResolveLanguage(App.Settings.Language);
        SetQuickSaveBusy(true, Strings.T(lang, $"正在删除槽位 {slot}...", $"Deleting Slot {slot}...", $"スロット {slot} を削除中…"));
        try
        {
            var result = await client.DeleteQuickSaveAsync(slot);
            if (_isClosed)
                return;

            if (result is { Ok: true })
            {
                if (slot >= 1 && slot <= _quickSaveSlotRows.Length)
                    _quickSaveSlotRows[slot - 1].LoadedThumbnailPath = null;
                var list = await client.GetQuickSaveListAsync();
                if (_isClosed)
                    return;
                if (list is not null)
                {
                    _quickSaveLoaded = true;
                    ApplyQuickSaveList(list);
                }

                string msg = Strings.T(lang, $"已删除槽位 {slot}", $"Deleted Slot {slot}", $"スロット {slot} を削除しました");
                SetQuickSaveStatus(msg);
                ShowFeedback(msg, InfoBarSeverity.Success);
            }
            else
            {
                string errMsg = FormatQuickSaveError(lang, result?.Error);
                SetQuickSaveStatus(errMsg);
                ShowFeedback(errMsg, InfoBarSeverity.Warning);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            if (!_isClosed)
                SetQuickSaveBusy(false);
            else
                _quickSaveBusy = false;
        }
    }

    private void ApplyAudioMixerState(AudioMixerState state)
    {
        _audioMixerState = state;
        _audioMixerSupported = state.Supported;
        AudioMixerCard.Visibility = state.Supported ? Visibility.Visible : Visibility.Collapsed;
        if (!state.Supported)
            return;

        _mixerMaster = Math.Clamp(state.Master, 0, AudioMixerState.MasterMax);
        _mixerBgm = Math.Clamp(state.Bgm, 0, AudioMixerState.ChannelMax);
        _mixerSe = Math.Clamp(state.Se, 0, AudioMixerState.ChannelMax);
        _mixerVoice = Math.Clamp(state.Voice, 0, AudioMixerState.ChannelMax);
        _mixerMuteMask = state.MuteMask & AudioMixerState.MuteAllMask;

        VoiceMixerRow.Visibility = state.HasVoice ? Visibility.Visible : Visibility.Collapsed;
        SyncAudioMixerControlsFromFields();
    }

    private void SyncAudioMixerControlsFromFields()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        _updatingControls = true;
        try
        {
            if ((int)Math.Round(MasterVolumeSlider.Value) != _mixerMaster)
                MasterVolumeSlider.Value = _mixerMaster;
            if ((int)Math.Round(BgmVolumeSlider.Value) != _mixerBgm)
                BgmVolumeSlider.Value = _mixerBgm;
            if ((int)Math.Round(SeVolumeSlider.Value) != _mixerSe)
                SeVolumeSlider.Value = _mixerSe;
            if ((int)Math.Round(VoiceVolumeSlider.Value) != _mixerVoice)
                VoiceVolumeSlider.Value = _mixerVoice;

            MasterMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteMaster) != 0;
            BgmMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteBgm) != 0;
            SeMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteSe) != 0;
            VoiceMuteToggle.IsChecked = (_mixerMuteMask & AudioMixerState.MuteVoice) != 0;

            UpdateAudioMixerLabels(lang);
        }
        finally
        {
            _updatingControls = false;
        }
    }

    private void UpdateAudioMixerLabels(string lang)
    {
        bool hasVoice = _audioMixerState?.HasVoice ?? false;
        MasterVolumeTitle.Text = Strings.T(lang, "主音量", "Master", "マスター音量");
        BgmVolumeTitle.Text = Strings.T(lang, "背景音乐 (BGM)", "BGM", "BGM");
        SeVolumeTitle.Text = hasVoice
            ? Strings.T(lang, "音效 (SE)", "SE", "効果音 (SE)")
            : Strings.T(lang, "音效与语音", "SE & Voice", "効果音・音声");
        VoiceVolumeTitle.Text = Strings.T(lang, "角色语音", "Voice", "キャラクター音声");

        ApplyMixerRowState(
            lang,
            _mixerMaster,
            (_mixerMuteMask & AudioMixerState.MuteMaster) != 0,
            MasterVolumeValueText,
            MasterMuteToggle,
            MasterVolumeSlider);
        ApplyMixerRowState(
            lang,
            _mixerBgm,
            (_mixerMuteMask & AudioMixerState.MuteBgm) != 0,
            BgmVolumeValueText,
            BgmMuteToggle,
            BgmVolumeSlider);
        ApplyMixerRowState(
            lang,
            _mixerSe,
            (_mixerMuteMask & AudioMixerState.MuteSe) != 0,
            SeVolumeValueText,
            SeMuteToggle,
            SeVolumeSlider);
        ApplyMixerRowState(
            lang,
            _mixerVoice,
            (_mixerMuteMask & AudioMixerState.MuteVoice) != 0,
            VoiceVolumeValueText,
            VoiceMuteToggle,
            VoiceVolumeSlider);
    }

    private static void ApplyMixerRowState(
        string lang,
        int volumePercent,
        bool muted,
        TextBlock valueText,
        ToggleButton muteToggle,
        Slider slider)
    {
        valueText.Text = $"{volumePercent}%";
        valueText.Opacity = muted ? 0.45 : 1.0;
        slider.Opacity = muted ? 0.45 : 1.0;
        muteToggle.Content = muted
            ? Strings.T(lang, "已静音", "Muted", "消音中")
            : Strings.T(lang, "静音", "Mute", "消音");
    }

    private void ScheduleDebouncedPersist(bool savePreferences, bool saveAppSettings)
    {
        if (savePreferences)
            _prefsDirty = true;
        if (saveAppSettings)
            _appSettingsDirty = true;
        if (_isClosed)
        {
            FlushPendingPersist();
            return;
        }
        _persistTimer.Stop();
        _persistTimer.Start();
    }

    private void FlushPendingPersist()
    {
        _persistTimer.Stop();
        if (_prefsDirty)
        {
            _prefsDirty = false;
            try
            {
                _session.SavePreferences();
            }
            catch
            {
            }
        }
        if (_appSettingsDirty)
        {
            _appSettingsDirty = false;
            try
            {
                App.Settings.Save(_session.DataRoot);
            }
            catch
            {
            }
        }
    }

    private void PersistAudioMixerSettings()
    {
        if (!GameAudioMixerSettings.IsSupported(_session.Game.Engine))
            return;
        try
        {
            GameAudioMixerSettings.Set(
                App.Settings,
                _session.Game,
                _session.DataRoot,
                _mixerMaster,
                _mixerBgm,
                _mixerSe,
                _mixerVoice,
                _mixerMuteMask);
            ScheduleDebouncedPersist(savePreferences: false, saveAppSettings: true);
        }
        catch
        {
            // Best-effort persistence; still apply live mixer below.
        }
    }

    private void ScheduleAudioMixerSync()
    {
        PersistAudioMixerSettings();
        _lastAudioMixerUserEditUtc = DateTime.UtcNow;
        _audioMixerDirty = true;
        EnsureAudioMixerSyncAsync();
    }

    private async void EnsureAudioMixerSyncAsync()
    {
        if (_audioMixerSyncRunning || _isClosed || _session.Client is null)
            return;

        _audioMixerSyncRunning = true;
        try
        {
            while (_audioMixerDirty && !_isClosed && _session.Client is { } client)
            {
                _audioMixerDirty = false;
                int master = _mixerMaster;
                int bgm = _mixerBgm;
                int se = _mixerSe;
                int voice = _mixerVoice;
                int muteMask = _mixerMuteMask;

                var updated = await client.SetAudioMixerAsync(master, bgm, se, voice, muteMask);
                if (_isClosed)
                    return;

                if (updated is not null && !_audioMixerDirty)
                    ApplyAudioMixerState(updated);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            _audioMixerSyncRunning = false;
        }
    }

    private void AudioMixerSlider_ValueChanged(object sender, RangeBaseValueChangedEventArgs e)
    {
        if (_updatingControls || _suppressEvents)
            return;
        if (sender is not Slider slider)
            return;

        int value = (int)Math.Round(e.NewValue);
        int muteBit;
        if (ReferenceEquals(slider, MasterVolumeSlider))
        {
            _mixerMaster = Math.Clamp(value, 0, AudioMixerState.MasterMax);
            muteBit = AudioMixerState.MuteMaster;
        }
        else if (ReferenceEquals(slider, BgmVolumeSlider))
        {
            _mixerBgm = Math.Clamp(value, 0, AudioMixerState.ChannelMax);
            muteBit = AudioMixerState.MuteBgm;
        }
        else if (ReferenceEquals(slider, SeVolumeSlider))
        {
            _mixerSe = Math.Clamp(value, 0, AudioMixerState.ChannelMax);
            muteBit = AudioMixerState.MuteSe;
        }
        else if (ReferenceEquals(slider, VoiceVolumeSlider))
        {
            _mixerVoice = Math.Clamp(value, 0, AudioMixerState.ChannelMax);
            muteBit = AudioMixerState.MuteVoice;
        }
        else
        {
            return;
        }

        // Automatically unmute the channel when the user drags its slider above 0.
        if (value > 0 && (_mixerMuteMask & muteBit) != 0)
        {
            _mixerMuteMask &= ~muteBit;
            SyncAudioMixerControlsFromFields();
        }
        else
        {
            UpdateAudioMixerLabels(Strings.ResolveLanguage(App.Settings.Language));
        }

        ScheduleAudioMixerSync();
    }

    private void AudioMixerMuteToggle_Click(object sender, RoutedEventArgs e)
    {
        if (_updatingControls || _suppressEvents)
            return;
        if (sender is not ToggleButton toggle)
            return;

        int muteBit;
        if (ReferenceEquals(toggle, MasterMuteToggle))
            muteBit = AudioMixerState.MuteMaster;
        else if (ReferenceEquals(toggle, BgmMuteToggle))
            muteBit = AudioMixerState.MuteBgm;
        else if (ReferenceEquals(toggle, SeMuteToggle))
            muteBit = AudioMixerState.MuteSe;
        else if (ReferenceEquals(toggle, VoiceMuteToggle))
            muteBit = AudioMixerState.MuteVoice;
        else
            return;

        if (toggle.IsChecked == true)
            _mixerMuteMask |= muteBit;
        else
            _mixerMuteMask &= ~muteBit;

        UpdateAudioMixerLabels(Strings.ResolveLanguage(App.Settings.Language));
        ScheduleAudioMixerSync();
    }

    private void ResetAudioMixerButton_Click(object sender, RoutedEventArgs e)
    {
        if (_updatingControls || _suppressEvents)
            return;

        _mixerMaster = AudioMixerState.DefaultVolume;
        _mixerBgm = AudioMixerState.DefaultVolume;
        _mixerSe = AudioMixerState.DefaultVolume;
        _mixerVoice = AudioMixerState.DefaultVolume;
        _mixerMuteMask = 0;

        SyncAudioMixerControlsFromFields();
        ScheduleAudioMixerSync();

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ShowFeedback(
            Strings.T(lang, "独立混音器已恢复默认设置", "Audio mixer reset to defaults", "オーディオミキサーを標準に戻しました"),
            InfoBarSeverity.Informational);
    }

    private async void CtrlSkipToggle_Toggled(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_suppressEvents || _isClosed || _session.Client is null)
                return;
            bool target = CtrlSkipToggle.IsOn;
            var applied = await _session.Client.SetCtrlSkipAsync(target);
            if (_isClosed)
                return;
            if (applied is bool actual)
            {
                _suppressEvents = true;
                CtrlSkipToggle.IsOn = actual;
                CompactCtrlSkipButton.IsChecked = actual;
                _suppressEvents = false;
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void CompactCtrlSkipButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_suppressEvents || _isClosed || _session.Client is null)
                return;
            bool target = CompactCtrlSkipButton.IsChecked == true;
            var applied = await _session.Client.SetCtrlSkipAsync(target);
            if (_isClosed)
                return;
            if (applied is bool actual)
            {
                _suppressEvents = true;
                CtrlSkipToggle.IsOn = actual;
                CompactCtrlSkipButton.IsChecked = actual;
                _suppressEvents = false;
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private void SpeedSlider_ValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        if (_suppressEvents || _isClosed)
            return;

        int speed = RuntimeControlPreferences.ClampSpeed((int)Math.Round(e.NewValue));
        SpeedValueText.Text = $"{speed}%";
        CompactSpeedText.Text = $"{speed}%";
        _desiredSpeedPercent = speed;
        _session.Preferences.GameSpeedPercent = speed;
        ScheduleDebouncedPersist(savePreferences: true, saveAppSettings: false);

        _lastSpeedUserEditUtc = DateTime.UtcNow;
        _speedDirty = true;
        EnsureSpeedSyncAsync();
    }

    private async void EnsureSpeedSyncAsync()
    {
        if (_speedSyncRunning || _isClosed || _session.Client is null)
            return;

        _speedSyncRunning = true;
        try
        {
            while (_speedDirty && !_isClosed && _session.Client is { } client)
            {
                _speedDirty = false;
                int speed = _desiredSpeedPercent;
                await client.SetSpeedAsync(speed);
                if (_isClosed)
                    return;
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            _speedSyncRunning = false;
        }
    }

    private void ResetSpeedButton_Click(object sender, RoutedEventArgs e)
    {
        SpeedSlider.Value = RuntimeControlPreferences.DefaultSpeedPercent;
    }

    private async void MovieSkipButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || _session.Client is null)
                return;
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            var result = await _session.Client.RequestMovieSkipAsync();
            if (_isClosed)
                return;
            if (result is not null && result.Requested)
            {
                ShowFeedback(Strings.T(lang, "已发送跳过视频指令", "Movie skip requested", "動画スキップを要求しました"), InfoBarSeverity.Success);
            }
            else
            {
                ShowFeedback(Strings.T(lang, "当前没有正在播放的视频", "No active movie to skip", "スキップできる再生中の動画がありません"), InfoBarSeverity.Informational);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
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
        if (_session.SupportsScrollbarScale)
        {
            string prefKey = GamePreferenceKey.Get(_session.Game, _session.DataRoot);
            if (App.Settings.PerGameScrollbarScales.TryGetValue(prefKey, out int rawScrollbar))
                scrollbar = RuntimeControlClient.ClampScrollbarScale(rawScrollbar);
        }
        else
        {
            scrollbar = RuntimeControlClient.DefaultUiScalePercent;
        }
        return (RuntimeControlClient.ClampFontScale(font), RuntimeControlClient.ClampScrollbarScale(scrollbar));
    }

    private async void UiScaleSlider_ValueChanged(object sender, Microsoft.UI.Xaml.Controls.Primitives.RangeBaseValueChangedEventArgs e)
    {
        try
        {
            if (_suppressEvents || _isClosed || !_session.SupportsFontScale)
                return;

            await ApplyCurrentFontAdjustmentsAsync();
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void OverflowGuardToggle_Toggled(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_suppressEvents || _isClosed || !_session.SupportsFontScale)
                return;

            await ApplyCurrentFontAdjustmentsAsync();
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private Task ApplyCurrentFontAdjustmentsAsync()
    {
        int font = RuntimeControlClient.ClampFontScale((int)Math.Round(FontScaleSlider.Value));
        int letter = GameUiScaleSettings.ClampSpacingPercent((int)Math.Round(LetterSpacingSlider.Value));
        int line = GameUiScaleSettings.ClampSpacingPercent((int)Math.Round(LineSpacingSlider.Value));
        bool guard = OverflowGuardToggle.IsOn;
        int scrollbar = _session.SupportsScrollbarScale
            ? RuntimeControlClient.ClampScrollbarScale((int)Math.Round(ScrollbarScaleSlider.Value))
            : RuntimeControlClient.DefaultUiScalePercent;
        return ApplyFontAdjustmentsAsync(font, letter, line, guard, scrollbar);
    }

    private async void ResetUiScaleButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || !_session.SupportsFontScale)
                return;

            _suppressEvents = true;
            try
            {
                FontScaleSlider.Value = RuntimeControlClient.DefaultUiScalePercent;
                LetterSpacingSlider.Value = FontAdjustmentConfig.DefaultSpacingPercent;
                LineSpacingSlider.Value = FontAdjustmentConfig.DefaultSpacingPercent;
                OverflowGuardToggle.IsOn = true;
                if (_session.SupportsScrollbarScale)
                    ScrollbarScaleSlider.Value = RuntimeControlClient.DefaultUiScalePercent;
            }
            finally
            {
                _suppressEvents = false;
            }
            await ApplyFontAdjustmentsAsync(
                RuntimeControlClient.DefaultUiScalePercent,
                FontAdjustmentConfig.DefaultSpacingPercent,
                FontAdjustmentConfig.DefaultSpacingPercent,
                true,
                RuntimeControlClient.DefaultUiScalePercent);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async Task ApplyFontAdjustmentsAsync(int font, int letterSpacing, int lineSpacing, bool overflowGuard, int scrollbar)
    {
        if (_isClosed)
            return;
        font = RuntimeControlClient.ClampFontScale(font);
        letterSpacing = GameUiScaleSettings.ClampSpacingPercent(letterSpacing);
        lineSpacing = GameUiScaleSettings.ClampSpacingPercent(lineSpacing);
        scrollbar = _session.SupportsScrollbarScale
            ? RuntimeControlClient.ClampScrollbarScale(scrollbar)
            : RuntimeControlClient.DefaultUiScalePercent;
        FontScaleValueText.Text = $"{font}%";
        LetterSpacingValueText.Text = $"{letterSpacing}%";
        LineSpacingValueText.Text = $"{lineSpacing}%";
        if (_session.SupportsScrollbarScale)
            ScrollbarScaleValueText.Text = $"{scrollbar}%";

        try
        {
            GameUiScaleSettings.WriteFontAdjustments(App.Settings, _session.Game, _session.DataRoot, new FontAdjustmentConfig
            {
                FontSizePercent = font,
                LetterSpacingPercent = letterSpacing,
                LineSpacingPercent = lineSpacing,
                OverflowGuard = overflowGuard,
            });
            string prefKey = GamePreferenceKey.Get(_session.Game, _session.DataRoot);
            if (_session.SupportsScrollbarScale)
                App.Settings.PerGameScrollbarScales[prefKey] = scrollbar;
            ScheduleDebouncedPersist(savePreferences: false, saveAppSettings: true);
        }
        catch
        {
            // Best-effort persistence; still apply live scale below.
        }

        if (_session.Client is null)
            return;

        _pendingFontAdj = (font, letterSpacing, lineSpacing, overflowGuard, scrollbar);
        if (_uiScaleSending)
            return;

        _uiScaleSending = true;
        try
        {
            while (!_isClosed && _pendingFontAdj is { } next)
            {
                _pendingFontAdj = null;
                bool ok = await _session.Client.SetFontAdjustmentsAsync(
                    next.Font,
                    next.LetterSpacing,
                    next.LineSpacing,
                    next.OverflowGuard,
                    next.Scrollbar);
                if (!ok && !_isClosed)
                    await _session.Client.SetUiScaleAsync(next.Font, next.Scrollbar);
                if (_isClosed)
                    return;
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            _uiScaleSending = false;
        }
    }

    private UIElement? ResolveSectionElement(string id) => id switch
    {
        "playback" => PlaybackCard,
        "quicksave" => QuickSaveCard,
        "restart" => RestartGameButton,
        "mixer" => AudioMixerCard,
        "uiscale" => UiScaleCard,
        "upscaler" => UpscalerCard,
        "livestate" => LiveStateCard,
        "locks" => LocksCard,
        "resources" => ResourcesCard,
        "characters" => CharactersCard,
        "items" => SrItemsCard,
        "actions" => ActionsCard,
        _ => null,
    };

    private static string GetSectionTitle(string id, string lang) => id switch
    {
        "playback" => Strings.T(lang, "快进与跳片", "Fast-Forward & Skip", "早送りとスキップ"),
        "quicksave" => Strings.T(lang, "即时存档", "Quick Save", "クイックセーブ"),
        "restart" => Strings.T(lang, "重启游戏", "Restart Game", "ゲーム再起動"),
        "mixer" => Strings.T(lang, "独立混音器", "Audio Mixer", "ミキサー"),
        "uiscale" => Strings.T(lang, "界面与字体微调", "UI Scale & Typography", "UI・フォント"),
        "upscaler" => Strings.T(lang, "画面超分", "Image Upscaling", "超解像"),
        "livestate" => Strings.T(lang, "实时状态反馈", "Live VM Feedback", "リアルタイム状態"),
        "locks" => Strings.T(lang, "实时锁定", "Live Locks", "リアルタイムロック"),
        "resources" => Strings.T(lang, "数值与资源", "Resources", "数値・リソース"),
        "characters" => Strings.T(lang, "角色属性", "Characters", "キャラ属性"),
        "items" => Strings.T(lang, "自选物品", "Item Picker", "アイテム選択"),
        "actions" => Strings.T(lang, "快捷修改与作弊码", "Quick Actions", "クイック操作"),
        _ => id,
    };

    private void ApplyMenuSectionOrder()
    {
        var order = RuntimeControlPreferences.NormalizeMenuSectionOrder(_session.Preferences.MenuSectionOrder);
        var ordered = new List<UIElement> { FeedbackBar };
        foreach (string id in order)
        {
            if (ResolveSectionElement(id) is { } el)
                ordered.Add(el);
        }
        ordered.Add(MenuOrderCard);
        ordered.Add(InstanceIdText);
        ordered.Add(CloseGameButton);

        ExpandedCardsPanel.Children.Clear();
        foreach (var el in ordered)
            ExpandedCardsPanel.Children.Add(el);
    }

    private void RebuildMenuOrderList(string lang)
    {
        MenuOrderListPanel.Children.Clear();
        var order = RuntimeControlPreferences.NormalizeMenuSectionOrder(_session.Preferences.MenuSectionOrder);
        for (int i = 0; i < order.Count; i++)
        {
            int idx = i;
            string id = order[i];
            var row = new Grid { ColumnSpacing = 6 };
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });

            var lbl = new TextBlock
            {
                Text = GetSectionTitle(id, lang),
                FontSize = 12,
                VerticalAlignment = VerticalAlignment.Center,
            };
            Grid.SetColumn(lbl, 0);

            var upBtn = new Button
            {
                Content = "↑",
                Style = (Style)Application.Current.Resources["HubSecondaryButton"],
                MinHeight = 24,
                Padding = new Thickness(8, 0, 8, 0),
                FontSize = 11,
                IsEnabled = idx > 0,
            };
            upBtn.Click += (_, _) => MoveMenuSection(idx, -1);
            Grid.SetColumn(upBtn, 1);

            var downBtn = new Button
            {
                Content = "↓",
                Style = (Style)Application.Current.Resources["HubSecondaryButton"],
                MinHeight = 24,
                Padding = new Thickness(8, 0, 8, 0),
                FontSize = 11,
                IsEnabled = idx < order.Count - 1,
            };
            downBtn.Click += (_, _) => MoveMenuSection(idx, 1);
            Grid.SetColumn(downBtn, 2);

            row.Children.Add(lbl);
            row.Children.Add(upBtn);
            row.Children.Add(downBtn);
            MenuOrderListPanel.Children.Add(row);
        }
    }

    private void MoveMenuSection(int index, int delta)
    {
        var order = RuntimeControlPreferences.NormalizeMenuSectionOrder(_session.Preferences.MenuSectionOrder);
        int target = index + delta;
        if (index < 0 || index >= order.Count || target < 0 || target >= order.Count)
            return;
        (order[index], order[target]) = (order[target], order[index]);
        _session.Preferences.MenuSectionOrder = order;
        ScheduleDebouncedPersist(savePreferences: true, saveAppSettings: false);
        ApplyMenuSectionOrder();
        RebuildMenuOrderList(Strings.ResolveLanguage(App.Settings.Language));
    }

    private void ResetMenuOrderButton_Click(object sender, RoutedEventArgs e)
    {
        _session.Preferences.MenuSectionOrder = null;
        ScheduleDebouncedPersist(savePreferences: true, saveAppSettings: false);
        ApplyMenuSectionOrder();
        RebuildMenuOrderList(Strings.ResolveLanguage(App.Settings.Language));
    }

    internal void SyncUpscalerFromSettings()
    {
        if (_isClosed || !_session.SupportsLiveUpscaler)
            return;
        SelectUpscalerModeInCombo(GameUpscalingSettings.Read(App.Settings, _session.Game, _session.DataRoot));
    }

    private void PopulateUpscalerCombo(string lang)
    {
        string currentMode = _session.SupportsLiveUpscaler
            ? GameUpscalingSettings.Read(App.Settings, _session.Game, _session.DataRoot)
            : GameUpscalingSettings.Default;
        bool prevSuppress = _suppressEvents;
        _suppressEvents = true;
        try
        {
            UpscalerModeCombo.Items.Clear();
            foreach (string mode in GameUpscalingSettings.Options)
            {
                UpscalerModeCombo.Items.Add(new ComboBoxItem
                {
                    Tag = mode,
                    Content = Pages.GameUpscalingDialog.FormatModeLabel(mode, lang),
                });
            }
            SelectUpscalerModeInComboCore(currentMode);
        }
        finally
        {
            _suppressEvents = prevSuppress;
        }
    }

    private void SelectUpscalerModeInCombo(string mode)
    {
        bool prevSuppress = _suppressEvents;
        _suppressEvents = true;
        try
        {
            SelectUpscalerModeInComboCore(mode);
        }
        finally
        {
            _suppressEvents = prevSuppress;
        }
    }

    private void SelectUpscalerModeInComboCore(string mode)
    {
        string normalized = GameUpscalingSettings.NormalizeMode(mode);
        foreach (ComboBoxItem item in UpscalerModeCombo.Items.OfType<ComboBoxItem>())
        {
            if (string.Equals(item.Tag as string, normalized, StringComparison.Ordinal))
            {
                UpscalerModeCombo.SelectedItem = item;
                return;
            }
        }
        if (UpscalerModeCombo.Items.Count > 0)
            UpscalerModeCombo.SelectedIndex = 0;
    }

    private async void UpscalerModeCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_suppressEvents || _updatingControls || _isClosed || !_session.SupportsLiveUpscaler)
            return;
        if (UpscalerModeCombo.SelectedItem is not ComboBoxItem { Tag: string selectedMode })
            return;

        string normalized = GameUpscalingSettings.NormalizeMode(selectedMode);
        GameUpscalingConfig current = GameUpscalingSettings.ReadConfig(App.Settings, _session.Game, _session.DataRoot);
        GameUpscalingConfig next = string.Equals(current.Mode, normalized, StringComparison.Ordinal)
            ? current
            : GameUpscalingConfig.ForMode(normalized);

        try
        {
            GameUpscalingSettings.SetConfig(App.Settings, _session.Game, _session.DataRoot, next);
            App.Settings.Save(_session.DataRoot);
        }
        catch
        {
            // Best-effort persistence; still apply live upscaler below.
        }

        if (_session.Client is null)
            return;

        _pendingUpscaler = next;
        if (_upscalerSending)
            return;

        _upscalerSending = true;
        try
        {
            bool lastOk = false;
            GameUpscalingConfig lastApplied = next;
            while (!_isClosed && _pendingUpscaler is { } target)
            {
                _pendingUpscaler = null;
                lastApplied = target;
                lastOk = await _session.SetUpscalerAsync(target);
                if (_isClosed)
                    return;
            }
            if (!_isClosed)
            {
                string lang = Strings.ResolveLanguage(App.Settings.Language);
                string label = Pages.GameUpscalingDialog.FormatModeLabel(lastApplied.Mode, lang);
                ShowFeedback(
                    lastOk
                        ? Strings.T(lang, $"已实时切换画面超分：{label}", $"Image upscaling applied live: {label}", $"画面アップスケーリングを即時適用しました：{label}")
                        : Strings.T(lang, "画面超分热切换失败，请确认游戏正在运行", "Failed to hot-reload upscaling — check that the game is running", "アップスケーリングの即時切替に失敗しました"),
                    lastOk ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
        finally
        {
            _upscalerSending = false;
        }
    }

    private async void LockToggle_Toggled(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_suppressEvents || _isClosed || _session.Client is null || sender is not ToggleSwitch { Tag: int bit } toggle)
                return;

            string gameId = _renderedGameId ?? string.Empty;
            if (string.IsNullOrWhiteSpace(gameId))
                return;

            int nextMask = toggle.IsOn ? (_currentLockMask | bit) : (_currentLockMask & ~bit);
            await ApplyLockMaskAsync(gameId, nextMask);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void DisableAllLocksButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || _session.Client is null || string.IsNullOrWhiteSpace(_renderedGameId))
                return;
            await ApplyLockMaskAsync(_renderedGameId, 0);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async Task ApplyLockMaskAsync(string gameId, int mask)
    {
        if (_isClosed || _session.Client is null)
            return;

        var applied = await _session.Client.SetGameLocksAsync(gameId, mask);
        if (_isClosed)
            return;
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
        try
        {
            if (_isClosed || _session.Client is null || sender is not Button { Tag: ModifierActionItem item })
                return;

            bool ok = false;
            if (item.System4Action is not null)
                ok = await _session.Client.ApplySystem4ActionAsync(item.System4Action);
            else if (!string.IsNullOrWhiteSpace(item.System35Action))
                ok = await _session.Client.ApplySystem35ActionAsync(item.System35Action);

            if (_isClosed)
                return;

            string lang = Strings.ResolveLanguage(App.Settings.Language);
            ShowFeedback(
                ok ? item.GetDone(lang) : Strings.T(lang, "指令发送失败，请确认游戏正在运行", "Failed to apply action", "コマンドの送信に失敗しました"),
                ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void ApplyCheatCodeButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || _session.Client is null)
                return;
            string code = CheatCodeBox.Text?.Trim() ?? string.Empty;
            if (string.IsNullOrEmpty(code))
                return;

            bool ok = await _session.Client.ApplySystem4ActionAsync(new Dictionary<string, object?> { ["cheatCode"] = code });
            if (_isClosed)
                return;
            string lang = Strings.ResolveLanguage(App.Settings.Language);
            ShowFeedback(
                ok ? Strings.T(lang, $"已执行作弊码：{code}", $"Applied cheat code: {code}", $"チートコードを適用しました：{code}")
                   : Strings.T(lang, "作弊码发送失败", "Failed to send cheat code", "チートコードを送信できませんでした"),
                ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async Task<bool> ConfirmSessionActionAsync(string lang, string title, string warning)
    {
        if (_isClosed || _confirmDialogOpen)
            return false;

        XamlRoot? xamlRoot = Content?.XamlRoot ?? RootGrid.XamlRoot;
        if (xamlRoot is null)
            return false;

        _confirmDialogOpen = true;
        try
        {
            var dialog = new ContentDialog
            {
                XamlRoot = xamlRoot,
                RequestedTheme = RootGrid.RequestedTheme,
                Title = title,
                Content = new TextBlock
                {
                    Text = warning,
                    TextWrapping = TextWrapping.Wrap,
                },
                PrimaryButtonText = title,
                CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
                DefaultButton = ContentDialogButton.Close,
            };
            return await dialog.ShowAsync() == ContentDialogResult.Primary && !_isClosed;
        }
        catch
        {
            return false;
        }
        finally
        {
            _confirmDialogOpen = false;
        }
    }

    private async void RestartGameButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            if (_isClosed || _quickSaveBusy || _session.Client is null)
                return;

            string lang = Strings.ResolveLanguage(App.Settings.Language);
            bool confirmed = await ConfirmSessionActionAsync(
                lang,
                Strings.T(lang, "重启游戏", "Restart Game", "ゲームを再起動"),
                Strings.T(lang,
                    "要重新开始当前游戏吗？未保存的进度将会丢失。",
                    "Restart the current game? Any unsaved progress will be lost.",
                    "現在のゲームを再起動しますか？未保存のデータは失われます。"));
            if (!confirmed || _isClosed || _quickSaveBusy || _session.Client is not { } client)
                return;

            bool ok = await client.RestartGameAsync();
            if (_isClosed)
                return;
            ShowFeedback(
                ok ? Strings.T(lang, "已发送重启指令", "Restart requested", "再起動を要求しました")
                   : Strings.T(lang, "重启指令发送失败", "Failed to restart game", "ゲームの再起動を要求できませんでした"),
                ok ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
        }
    }

    private async void CloseGameButton_Click(object sender, RoutedEventArgs e)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        bool confirmed = await ConfirmSessionActionAsync(
            lang,
            Strings.T(lang, "关闭游戏", "Close Game", "ゲームを終了"),
            Strings.T(lang,
                "要关闭当前游戏吗？未保存的进度将会丢失。",
                "Close the current game? Any unsaved progress will be lost.",
                "現在のゲームを終了しますか？未保存のデータは失われます。"));
        if (!confirmed || _isClosed)
            return;

        // Ask the engine for a clean direct quit via IPC first (flushing saves/audio
        // without triggering an in-game quit dialog), then fall back to StopRunningAsync.
        CloseGameButton.IsEnabled = false;
        try
        {
            if (_session.Client is { } client && _session.IsAlive && _session.TryMarkQuitRequested())
            {
                bool quitSent = await client.QuitGameAsync();
                if (quitSent && _session.Process is { } proc && !proc.HasExited)
                {
                    using var quitCts = new CancellationTokenSource(TimeSpan.FromMilliseconds(600));
                    try
                    {
                        await proc.WaitForExitAsync(quitCts.Token);
                    }
                    catch
                    {
                    }
                }
            }

            bool stopped = await RunningGameTracker.Shared.StopRunningAsync();
            if (!stopped && !_isClosed)
            {
                ShowFeedback(
                    Strings.T(lang, "关闭游戏失败，请重试", "Failed to close game", "ゲームの終了に失敗しました"),
                    InfoBarSeverity.Warning);
            }
        }
        catch (COMException)
        {
        }
        catch (ObjectDisposedException)
        {
        }
        catch
        {
            if (!_isClosed)
            {
                ShowFeedback(
                    Strings.T(lang, "关闭游戏失败，请重试", "Failed to close game", "ゲームの終了に失敗しました"),
                    InfoBarSeverity.Warning);
            }
        }
        finally
        {
            if (!_isClosed)
                CloseGameButton.IsEnabled = _session.IsAlive;
        }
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
        UpdateScreenshotButtonState();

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
        _compactStatusTimer.Stop();
        _persistTimer.Stop();
        try
        {
            var pos = AppWindow.Position;
            _session.Preferences.OverlayLeft = pos.X;
            _session.Preferences.OverlayTop = pos.Y;
            _prefsDirty = true;
        }
        catch
        {
            // Ignore position read failures on close.
        }
        FlushPendingPersist();
    }
}
