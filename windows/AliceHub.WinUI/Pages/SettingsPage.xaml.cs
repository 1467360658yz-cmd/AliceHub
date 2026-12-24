using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace AliceHub.WinUI.Pages;

public sealed partial class SettingsPage : Page
{
    private const string GlobalScopeTag = "__global__";
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(15) };
    private bool _loading = true;
    private bool _syncingOnlineToggle;
    private UpdateReleaseInfo? _latestRelease;
    private int _cacheScanVersion;
    private string Lang => Strings.ResolveLanguage(App.Settings.Language);
    private Func<string, string>? _updateStatus;
    private Func<string, string>? _cacheStatus;
    private Func<string, string>? _webDavStatus;
    private SyncProtocol _syncProtocol = SyncProtocol.WebDav;
    private List<GameEntry> _installedGames = [];
    private AudioEnvironmentSnapshot? _lastAudioProbe;

    public SettingsPage()
    {
        InitializeComponent();
        PopulateEngineScopeChoices();
        LoadFromSettings();
        ApplyLocalization();
        ApplyOnlineFeaturesState();
        RefreshDiagnostics();
        _loading = false;
        Loaded += async (_, _) => await RefreshCacheSizeAsync();
        _ = LoadWebDavAsync();
    }

    private void SettingsViewport_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        SettingsContent.Width = Math.Min(e.NewSize.Width, SettingsContent.MaxWidth);
    }

    private void PopulateEngineScopeChoices()
    {
        _installedGames = GameLibrary.ScanGames(App.DataRoot);
        string lang = Strings.ResolveLanguage(App.Settings.Language);

        string? previousKey = (EngineScopeCombo.SelectedItem as ComboBoxItem)?.Tag as string;
        EngineScopeCombo.Items.Clear();

        EngineScopeCombo.Items.Add(new ComboBoxItem
        {
            Tag = GlobalScopeTag,
            Content = Strings.T(lang, "全局默认（所有引擎）", "Global Defaults (All Engines)", "グローバル既定（全エンジン）"),
        });

        foreach (GameEntry game in _installedGames)
        {
            string instanceKey = DisplayAudioSettings.ResolveInstanceKey(game, App.DataRoot);
            bool hasOverride = App.Settings.GameDisplayAudioOverrides.ContainsKey(instanceKey);
            string marker = hasOverride ? " *" : "";
            EngineScopeCombo.Items.Add(new ComboBoxItem
            {
                Tag = instanceKey,
                Content = $"{game.GetDisplayTitle(lang)} ({game.EngineDisplayName}){marker}",
                DataContext = game,
            });
        }

        if (!string.IsNullOrWhiteSpace(previousKey))
            SelectByTag(EngineScopeCombo, previousKey);
        else
            EngineScopeCombo.SelectedIndex = 0;
    }

    private GameEntry? GetSelectedScopeGame()
    {
        return (EngineScopeCombo.SelectedItem as ComboBoxItem)?.DataContext as GameEntry;
    }

    private string? GetSelectedInstanceKey()
    {
        string? tag = (EngineScopeCombo.SelectedItem as ComboBoxItem)?.Tag as string;
        return string.IsNullOrWhiteSpace(tag) || tag == GlobalScopeTag ? null : tag;
    }

    private void LoadFromSettings()
    {
        DataDirValue.Text = App.DataRoot;
        SelectByTag(LanguageCombo, App.Settings.Language);
        SelectByTag(ThemeCombo, App.Settings.Theme);
        SelectByTag(PaletteCombo, App.Settings.Palette);
        CustomColorInput.Text = App.Settings.CustomPaletteColor ?? "#3F51B5";
        SelectByTag(EncodingCombo, EngineLauncher.NormalizeEncodingCli(App.Settings.DefaultEncoding) ?? GameTextEncoding.Auto);
        SelectByTag(DefaultHomeCombo, App.Settings.DefaultHomeCategory);
        SelectByTag(DefaultSortCombo, App.Settings.LibrarySortMode);
        LegacySaveToggle.IsOn = App.Settings.PreserveLegacyPcSaves;
        DownloadConcurrencyCombo.ItemsSource = Enumerable.Range(OnlineInstallQueue.MinConcurrency,
            OnlineInstallQueue.MaxConcurrency - OnlineInstallQueue.MinConcurrency + 1).ToArray();
        DownloadConcurrencyCombo.SelectedItem = Math.Clamp(App.Settings.DownloadConcurrency,
            OnlineInstallQueue.MinConcurrency, OnlineInstallQueue.MaxConcurrency);
        OnlineFeaturesToggle.IsOn = App.Settings.OnlineFeaturesEnabled;
        AutoCheckUpdatesToggle.IsOn = App.Settings.AutoCheckUpdates;
        LoadDisplayAudioForCurrentScope();
    }

    private void LoadDisplayAudioForCurrentScope()
    {
        GameEntry? game = GetSelectedScopeGame();
        string? instanceKey = GetSelectedInstanceKey();
        GameDisplayAudioOverride? ov = null;
        if (instanceKey is not null)
            App.Settings.GameDisplayAudioOverrides.TryGetValue(instanceKey, out ov);

        int fps = DisplayAudioSettings.NormalizeTargetFps(ov?.TargetFps ?? App.Settings.TargetFps);
        string vsync = DisplayAudioSettings.NormalizeVsync(ov?.VsyncMode ?? App.Settings.VsyncMode);
        string renderer = DisplayAudioSettings.NormalizeRenderer2D(ov?.Renderer2D ?? App.Settings.Renderer2D);
        bool fullscreen = ov?.Fullscreen ?? App.Settings.Fullscreen;
        string audioDriver = DisplayAudioSettings.NormalizeAudioDriver(ov?.AudioDriver ?? App.Settings.AudioDriver);
        bool audioFallback = ov?.AutoFallbackToDummyAudio ?? App.Settings.AutoFallbackToDummyAudio;
        string midiMode = DisplayAudioSettings.NormalizeMidiMode(ov?.MidiMode ?? App.Settings.MidiMode);
        string? customSf2 = DisplayAudioSettings.NormalizeSoundFontPath(ov?.CustomSoundFontPath ?? App.Settings.CustomSoundFontPath);

        SelectByTag(TargetFpsCombo, fps.ToString());
        SelectByTag(VsyncCombo, vsync);
        SelectByTag(Renderer2DCombo, renderer);
        FullscreenToggle.IsOn = fullscreen;
        SelectByTag(AudioDriverCombo, audioDriver);
        AudioFallbackToggle.IsOn = audioFallback;
        SelectByTag(MidiModeCombo, midiMode);

        UpdateSoundFontUi(customSf2);
        ApplyEngineCapabilityState(game, ov is not null && !ov.IsEmpty);
        UpdateRunningGamePolicyBanner();
    }

    private void ApplyEngineCapabilityState(GameEntry? game, bool hasOverride)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        ResetScopeOverrideButton.Visibility = game is not null && hasOverride
            ? Visibility.Visible
            : Visibility.Collapsed;

        EngineDisplayAudioCapabilities caps = game is not null
            ? DisplayAudioSettings.GetCapabilities(game.Engine)
            : DisplayAudioSettings.GetCapabilities(GameEngine.Unknown);

        TargetFpsCombo.IsEnabled = caps.SupportsTargetFps;
        VsyncCombo.IsEnabled = caps.SupportsVsyncOverride;
        Renderer2DCombo.IsEnabled = caps.SupportsRenderer2D;
        FullscreenToggle.IsEnabled = caps.SupportsLaunchFullscreen;
        AudioDriverCombo.IsEnabled = caps.SupportsAudioDriver;
        AudioFallbackToggle.IsEnabled = caps.SupportsAudioDriver;
        MidiModeCombo.IsEnabled = caps.SupportsMidiSoundFont;
        BrowseSoundFontButton.IsEnabled = caps.SupportsMidiSoundFont;
        ClearSoundFontButton.IsEnabled = caps.SupportsMidiSoundFont &&
            !string.IsNullOrWhiteSpace(GetCurrentScopeCustomSoundFont());

        if (game is null)
        {
            DisplayScopeHint.Text = Strings.T(
                lang,
                "配置全局默认值；也可选择具体已安装游戏以按引擎能力单独覆盖。",
                "Configure global defaults, or select an installed game for per-instance engine overrides.",
                "グローバル既定値を設定します。インストール済みゲームを選ぶと個別に上書きできます。");
            TargetFpsHint.Text = Strings.T(
                lang,
                "通过 ALICEHUB_TARGET_FPS 传递给所有支持帧率上限的引擎。",
                "Passed via ALICEHUB_TARGET_FPS to engines that support frame pacing.",
                "ALICEHUB_TARGET_FPS 経由でフレーム上限対応エンジンに渡されます。");
            VsyncHint.Text = Strings.T(
                lang,
                "适用于 System 4 与 System 3.5（System 3 在 Windows 固定开启 VSync）。",
                "Applies to System 4 and System 3.5 (System 3 uses fixed VSync on Windows).",
                "System 4 と System 3.5 に適用（System 3 は Windows で VSync 固定）。");
            Renderer2DHint.Text = Strings.T(
                lang,
                "适用于 System 3.5 与 System 3（System 4 直接使用 OpenGL）。",
                "Applies to System 3.5 and System 3 (System 4 renders via OpenGL directly).",
                "System 3.5 と System 3 に適用（System 4 は OpenGL を直接使用）。");
            FullscreenHint.Text = Strings.T(
                lang,
                "适用于所有三个引擎（System 4、System 3.5 与 System 1–3），启动时直接进入全屏。",
                "Applies to all three engines (System 4, System 3.5, and System 1–3) at launch.",
                "3 エンジンすべて（System 4 / System 3.5 / System 1–3）の起動時にフルスクリーンを適用します。");
            AudioDriverHint.Text = Strings.T(
                lang,
                "适用于所有三个引擎（SDL_AUDIODRIVER），切换后下次启动生效。",
                "Applies to all three engines via SDL_AUDIODRIVER on next launch.",
                "3 エンジンすべてに SDL_AUDIODRIVER 経由で次回起動時から適用されます。");
            MidiModeHint.Text = Strings.T(
                lang,
                "适用于 System 3.5（TinySoundFont 合成器，默认使用内置 TimGM6mb.sf2）。",
                "Applies to System 3.5 (TinySoundFont synth, using bundled TimGM6mb.sf2 by default).",
                "System 3.5 に適用（TinySoundFont シンセ、既定で TimGM6mb.sf2 を使用）。");
            return;
        }

        string displayTitle = game.GetDisplayTitle(lang);
        DisplayScopeHint.Text = Strings.T(
            lang,
            $"当前作用域：{displayTitle}（{game.EngineDisplayName}），不支持的选项已自动禁用。",
            $"Active scope: {displayTitle} ({game.EngineDisplayName}). Unsupported options are disabled.",
            $"対象：{displayTitle}（{game.EngineDisplayName}）。未対応項目は自動的に無効化されます。");

        TargetFpsHint.Text = Strings.T(
            lang,
            "将通过 ALICEHUB_TARGET_FPS 应用于此实例。",
            "Applied to this instance via ALICEHUB_TARGET_FPS.",
            "ALICEHUB_TARGET_FPS 経由でこのインスタンスに適用されます。");
        VsyncHint.Text = caps.SupportsVsyncOverride
            ? Strings.T(lang, "已启用：启动时应用此 VSync 策略。", "Supported: applied at launch.", "対応：起動時に適用されます。")
            : caps.GetUnsupportedReason("vsync", lang);
        Renderer2DHint.Text = caps.SupportsRenderer2D
            ? Strings.T(lang, "已启用：启动时传递 SDL 2D 渲染驱动。", "Supported: sets SDL 2D render driver at launch.", "対応：起動時に SDL 2D レンダードライバーを指定します。")
            : caps.GetUnsupportedReason("renderer2d", lang);
        FullscreenHint.Text = caps.SupportsLaunchFullscreen
            ? Strings.T(lang, "已启用：启动时直接进入全屏。", "Supported: launches directly in fullscreen.", "対応：起動時に直接フルスクリーンで開始します。")
            : caps.GetUnsupportedReason("fullscreen", lang);
        AudioDriverHint.Text = Strings.T(
            lang,
            "已启用：启动时应用所选 Windows 音频驱动，并在无声卡时可自动回退。",
            "Supported: applies selected Windows audio driver with optional headless fallback.",
            "対応：選択した Windows オーディオドライバーを適用します。");
        MidiModeHint.Text = caps.SupportsMidiSoundFont
            ? Strings.T(lang, "已启用：控制 System 3.5 MIDI 合成器与 SoundFont。", "Supported: controls System 3.5 MIDI synth and SoundFont.", "対応：System 3.5 の MIDI シンセと SoundFont を設定します。")
            : caps.GetUnsupportedReason("midi", lang);
    }

    private string? GetCurrentScopeCustomSoundFont()
    {
        string? instanceKey = GetSelectedInstanceKey();
        if (instanceKey is not null &&
            App.Settings.GameDisplayAudioOverrides.TryGetValue(instanceKey, out GameDisplayAudioOverride? ov) &&
            ov.CustomSoundFontPath is not null)
        {
            return ov.CustomSoundFontPath;
        }
        return App.Settings.CustomSoundFontPath;
    }

    private void UpdateSoundFontUi(string? customSf2)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string? bundledSf2 = PortablePaths.FindSharedAsset(Path.Combine("soundfonts", "TimGM6mb.sf2"));

        if (!string.IsNullOrWhiteSpace(customSf2))
        {
            SoundFontPathText.Text = customSf2;
            SoundFontValidationResult check = AudioDiagnostics.ValidateSoundFont(customSf2);
            if (check.IsValid)
            {
                SoundFontStatusText.Text = Strings.T(
                    lang,
                    $"自定义 SoundFont 有效（{check.FileSizeBytes / 1024.0:F0} KB）",
                    $"Custom SoundFont valid ({check.FileSizeBytes / 1024.0:F0} KB)",
                    $"カスタム SoundFont は有効です（{check.FileSizeBytes / 1024.0:F0} KB）");
            }
            else
            {
                SoundFontStatusText.Text = Strings.T(
                    lang,
                    $"自定义 SoundFont 无效（{check.StatusCode}），启动时将回退到内置 TimGM6mb.sf2。",
                    $"Custom SoundFont invalid ({check.StatusCode}); will fall back to bundled TimGM6mb.sf2 at launch.",
                    $"カスタム SoundFont が無効です（{check.StatusCode}）。起動時は内蔵 TimGM6mb.sf2 にフォールバックします。");
            }
        }
        else if (!string.IsNullOrWhiteSpace(bundledSf2))
        {
            SoundFontValidationResult check = AudioDiagnostics.ValidateSoundFont(bundledSf2);
            SoundFontPathText.Text = Strings.T(
                lang,
                $"内置默认：{Path.GetFileName(bundledSf2)}",
                $"Bundled default: {Path.GetFileName(bundledSf2)}",
                $"内蔵既定：{Path.GetFileName(bundledSf2)}");
            SoundFontStatusText.Text = check.IsValid
                ? Strings.T(lang, $"内置 SoundFont 正常（{check.FileSizeBytes / 1024.0:F0} KB）", $"Bundled SoundFont ready ({check.FileSizeBytes / 1024.0:F0} KB)", $"内蔵 SoundFont 利用可能（{check.FileSizeBytes / 1024.0:F0} KB）")
                : Strings.T(lang, $"内置 SoundFont 校验异常：{check.StatusCode}", $"Bundled SoundFont check failed: {check.StatusCode}", $"内蔵 SoundFont 検証エラー：{check.StatusCode}");
        }
        else
        {
            SoundFontPathText.Text = Strings.T(lang, "未检测到内置 TimGM6mb.sf2", "Bundled TimGM6mb.sf2 not found", "内蔵 TimGM6mb.sf2 が見つかりません");
            SoundFontStatusText.Text = Strings.T(
                lang,
                "可手动选择本地 .sf2 文件以启用 System 3.5 MIDI 音乐。",
                "Browse for a local .sf2 file to enable System 3.5 MIDI music.",
                "ローカルの .sf2 ファイルを選択すると System 3.5 MIDI 音楽を有効化できます。");
        }
    }

    private void UpdateRunningGamePolicyBanner()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        bool drifted = EngineLauncher.HasDisplayAudioSettingsDrift(App.Settings, App.DataRoot);
        if (!drifted)
        {
            RunningRestartInfoBar.IsOpen = false;
            return;
        }

        ActiveRunningLaunch? active = EngineLauncher.GetActiveRunningLaunch();
        string gameName = active?.Game.GetDisplayTitle(lang) ?? "";
        RunningRestartInfoBar.Title = Strings.T(lang, "运行中策略提示", "Running Game Policy", "実行中ポリシー");
        RunningRestartInfoBar.Message = Strings.T(
            lang,
            $"设置已保存；“{gameName}”正在运行，重启游戏后将应用新的显示与音频设置。",
            $"Settings saved. \"{gameName}\" is currently running; restart the game to apply display/audio changes.",
            $"設定を保存しました。「{gameName}」の実行中のため、再起動後に表示・音声設定が反映されます。");
        RunningRestartInfoBar.IsOpen = true;
    }

    private void RefreshDiagnostics()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        _lastAudioProbe = AudioDiagnostics.ProbeAudioEnvironment();

        if (_lastAudioProbe.HasAudioOutput)
        {
            string names = string.Join(", ", _lastAudioProbe.OutputDevices.Select(d => d.Name));
            AudioDevicesText.Text = Strings.T(
                lang,
                $"检测到 {_lastAudioProbe.OutputDevices.Count} 个 Windows 音频输出设备：{names}",
                $"Detected {_lastAudioProbe.OutputDevices.Count} Windows audio output device(s): {names}",
                $"{_lastAudioProbe.OutputDevices.Count} 台の Windows 音声出力デバイスを検出：{names}");
        }
        else
        {
            string fallbackNote = App.Settings.AutoFallbackToDummyAudio
                ? Strings.T(lang, "已开启自动回退，启动时将使用 dummy 静音驱动。", "Auto-fallback enabled: launches will use dummy audio driver.", "自動フォールバック有効：起動時は dummy ドライバーを使用します。")
                : Strings.T(lang, "未开启自动回退。", "Auto-fallback disabled.", "自動フォールバック無効。");
            AudioDevicesText.Text = Strings.T(
                lang,
                $"未检测到 Windows 音频输出设备。{fallbackNote}",
                $"No Windows audio output device detected. {fallbackNote}",
                $"Windows 音声出力デバイスが検出されません。{fallbackNote}");
        }

        EngineLaunchDiagnostics? last = EngineLauncher.LastLaunchDiagnostics ?? EngineLaunchDiagnostics.LoadLast(App.DataRoot);
        if (last is not null)
        {
            LastLaunchConfigText.Text = Strings.T(lang, "最近一次实际启动配置：", "Last recorded launch config: ", "直近の起動設定：")
                + last.FormatSummary(lang);
        }
        else
        {
            LastLaunchConfigText.Text = Strings.T(
                lang,
                "最近一次实际启动配置：尚无启动记录。",
                "Last recorded launch config: no launches recorded yet.",
                "直近の起動設定：まだ起動履歴がありません。");
        }
    }

    private void ApplyLocalization()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        DownloadConcurrencyLabel.Text = Strings.T(lang, "同时下载数", "Concurrent Downloads", "同時ダウンロード数");
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(DownloadConcurrencyCombo, DownloadConcurrencyLabel.Text);
        HeaderTitle.Text = Strings.T(lang, "设置与更新", "Settings & Updates", "設定と更新");
        InputProfileButton.Content = InputProfileDialog.Title;
        DataDirLabel.Text = Strings.T(lang, "数据目录", "Data Directory", "データフォルダー");
        OpenDataDirButton.Content = Strings.T(lang, "打开目录", "Open", "フォルダーを開く");
        ChangeDataDirButton.Content = T("更改并迁移…", "Change & Migrate…", "変更して移行…");
        bool environmentOverride = PortablePaths.GetEnvironmentDataRoot() is not null;
        ChangeDataDirButton.IsEnabled = !environmentOverride;
        DataDirNote.Visibility = environmentOverride ? Visibility.Visible : Visibility.Collapsed;
        DataDirNote.Text = OnboardingDialog.EnvironmentOverrideMessage(lang);
        CacheLabel.Text = T("可重建缓存", "Rebuildable Cache", "再生成可能なキャッシュ");
        CacheSizeText.Text = _cacheStatus?.Invoke(lang) ?? "";
        ClearCacheButton.Content = T("清理缓存", "Clear Cache", "キャッシュを消去");
        GeneralHeader.Text = Strings.T(lang, "通用设置", "General", "一般");
        LanguageLabel.Text = Strings.T(lang, "界面语言", "Language", "言語");
        ThemeLabel.Text = Strings.T(lang, "外观主题", "Theme", "テーマ");
        PaletteLabel.Text = Strings.T(lang, "配色方案", "Palette", "カラーパレット");
        CustomPalettePanel.Visibility = App.Settings.Palette == "custom" ? Visibility.Visible : Visibility.Collapsed;
        CustomColorInput.Header = Strings.T(lang, "自定义颜色", "Custom color", "カスタム色");
        ApplyColorButton.Content = Strings.T(lang, "应用", "Apply", "適用");
        CustomColorError.Text = Strings.T(lang, "请输入十六进制 RGB 颜色，如 #3F51B5。",
            "Enter an RGB hex color such as #3F51B5.", "#3F51B5 のような16進数の RGB 色を入力してください。");
        string automatic = Strings.T(lang, "自动", "Automatic", "自動");
        UpdateComboItemLabel(LanguageCombo, (ComboBoxItem)LanguageCombo.Items[0], automatic);
        UpdateComboItemLabel(EncodingCombo, AutoEncodingItem, Strings.T(lang, "自动检测", "Auto Detect", "自動検出"));
        SetItems(ThemeCombo, Strings.T(lang, "跟随系统", "System", "システム"),
            Strings.T(lang, "浅色", "Light", "ライト"), Strings.T(lang, "深色", "Dark", "ダーク"));
        SetItems(PaletteCombo, Strings.T(lang, "默认", "Default", "既定"),
            Strings.T(lang, "玫瑰", "Rose", "ローズ"), Strings.T(lang, "翡翠", "Jade", "翡翠"),
            Strings.T(lang, "琥珀", "Amber", "琥珀"), Strings.T(lang, "自定义", "Custom", "カスタム"));
        EncodingLabel.Text = Strings.T(lang, "默认游戏编码", "Default Text Encoding", "既定のゲーム文字コード");
        FontLibraryLabel.Text = Strings.T(lang, "字体库", "Font Library", "フォントライブラリ");
        OpenFontsDirButton.Content = Strings.T(lang, "打开字体目录", "Open Fonts Folder", "フォントフォルダを開く");
        DefaultHomeLabel.Text = Strings.T(lang, "游戏库默认首页", "Default Library Home", "デフォルト表示");
        DefaultSortLabel.Text = Strings.T(lang, "游戏库默认排序", "Default Library Sort", "デフォルト並び替え");
        SetItems(DefaultHomeCombo, T("全部游戏", "All Games", "すべてのゲーム"),
            T("收藏", "Favorites", "お気に入り"), T("已安装", "Installed", "インストール済み"));
        SetItems(DefaultSortCombo, T("目录顺序", "Catalog", "カタログ順"),
            T("名称排序 (A-Z)", "Name (A-Z)", "名前順 (A-Z)"), T("VNDB 评分", "VNDB Rating", "VNDB 評価順"),
            T("发售日：最新", "Release: Newest", "発売日：新しい順"), T("发售日：最早", "Release: Oldest", "発売日：古い順"));
        FullscreenToggle.Header = Strings.T(lang, "全屏启动游戏", "Launch Games Fullscreen", "全画面でゲームを起動");
        LegacySaveToggle.Header = Strings.T(lang, "兼容旧版 Windows PC 存档路径", "Preserve Legacy Windows PC Save Paths",
            "従来の Windows PC セーブ先との互換性を維持");
        OnlineFeaturesToggle.Header = Strings.T(lang, "启用在线功能（在线商店与自动更新检查）", "Enable Online Features (Store & Update Checks)", "オンライン機能を有効化（ストアと更新確認）");
        AutoCheckUpdatesToggle.Header = Strings.T(lang, "启动时自动检查更新", "Automatically Check for Updates on Startup", "起動時に自動で更新を確認");
        foreach (ToggleSwitch toggle in new[] { FullscreenToggle, LegacySaveToggle, OnlineFeaturesToggle, AutoCheckUpdatesToggle, AudioFallbackToggle, WebDavEnabled })
        {
            toggle.OnContent = Strings.T(lang, "开", "On", "オン");
            toggle.OffContent = Strings.T(lang, "关", "Off", "オフ");
        }
        TranslationButton.Content = TranslationUi.Label;

        DisplayHeader.Text = Strings.T(lang, "显示与渲染", "Display & Rendering", "表示とレンダリング");
        EngineScopeLabel.Text = Strings.T(lang, "配置作用域", "Settings Scope", "設定スコープ");
        ResetScopeOverrideButton.Content = Strings.T(lang, "恢复全局默认", "Reset to Global", "既定に戻す");
        TargetFpsLabel.Text = Strings.T(lang, "目标帧率", "Target Frame Rate", "目標フレームレート");
        VsyncLabel.Text = Strings.T(lang, "垂直同步 (VSync)", "VSync", "垂直同期 (VSync)");
        Renderer2DLabel.Text = Strings.T(lang, "2D 渲染器", "2D Renderer", "2D レンダラー");

        LocalizeComboItem(VsyncCombo, DisplayAudioSettings.VsyncAuto, Strings.T(lang, "自动", "Auto", "自動"));
        LocalizeComboItem(VsyncCombo, DisplayAudioSettings.VsyncOn, Strings.T(lang, "强制开启", "Force On", "強制オン"));
        LocalizeComboItem(VsyncCombo, DisplayAudioSettings.VsyncOff, Strings.T(lang, "强制关闭", "Force Off", "強制オフ"));

        LocalizeComboItem(Renderer2DCombo, DisplayAudioSettings.RendererAuto, Strings.T(lang, "自动", "Auto", "自動"));
        LocalizeComboItem(Renderer2DCombo, DisplayAudioSettings.RendererSoftware, Strings.T(lang, "软件渲染 (Software)", "Software", "ソフトウェア"));

        AudioHeader.Text = Strings.T(lang, "音频、MIDI 与诊断", "Audio, MIDI & Diagnostics", "オーディオ・MIDI・診断");
        AudioDriverLabel.Text = Strings.T(lang, "音频驱动 (SDL)", "Audio Driver (SDL)", "オーディオドライバー (SDL)");
        LocalizeComboItem(AudioDriverCombo, DisplayAudioSettings.AudioAuto, Strings.T(lang, "自动", "Auto", "自動"));
        LocalizeComboItem(AudioDriverCombo, DisplayAudioSettings.AudioDummy, Strings.T(lang, "静音占位 (Dummy)", "Dummy (Silent)", "ダミー（無音）"));
        AudioFallbackToggle.Header = Strings.T(
            lang,
            "无声卡或设备断开时自动回退至 Dummy 静音驱动",
            "Auto-fallback to Dummy driver when no audio device is available",
            "音声デバイス未検出時に自動で Dummy ドライバーへフォールバック");

        MidiModeLabel.Text = Strings.T(lang, "MIDI 输出模式", "MIDI Output Mode", "MIDI 出力モード");
        LocalizeComboItem(MidiModeCombo, DisplayAudioSettings.MidiAuto, Strings.T(lang, "自动 (SoundFont)", "Auto (SoundFont)", "自動 (SoundFont)"));
        LocalizeComboItem(MidiModeCombo, DisplayAudioSettings.MidiSoundFont, Strings.T(lang, "内置 SoundFont 合成 (-Me)", "SoundFont Synth (-Me)", "SoundFont シンセ (-Me)"));
        LocalizeComboItem(MidiModeCombo, DisplayAudioSettings.MidiDisabled, Strings.T(lang, "禁用 MIDI (-M0)", "Disabled (-M0)", "MIDI 無効 (-M0)"));

        SoundFontLabel.Text = Strings.T(lang, "MIDI 音色库 (.sf2)", "MIDI SoundFont (.sf2)", "MIDI サウンドフォント (.sf2)");
        BrowseSoundFontButton.Content = Strings.T(lang, "选择 .sf2...", "Browse .sf2...", ".sf2 を選択...");
        ClearSoundFontButton.Content = Strings.T(lang, "恢复默认", "Reset", "既定に戻す");
        DiagnosticsHeader.Text = Strings.T(lang, "音频与启动诊断", "Audio & Launch Diagnostics", "オーディオ・起動診断");
        RefreshDiagnosticsButton.Content = Strings.T(lang, "刷新检测", "Refresh", "再検出");
        UpdateHeader.Text = Strings.T(lang, "版本更新", "Updates", "アップデート");
        CheckUpdatesButton.Content = Strings.T(lang, "检查更新", "Check for Updates", "更新を確認");
        InstallUpdateButton.Content = Strings.T(lang, "下载并安装", "Download & Install", "ダウンロードしてインストール");
        OpenReleaseButton.Content = Strings.T(lang, "打开发布页", "Open Release Page", "リリースページを開く");
        DeveloperHeader.Text = Strings.T(lang, "开发者与诊断", "Developer & Diagnostics", "開発者と診断");
        OpenDeveloperButton.Content = Strings.T(lang, "打开开发者选项", "Open Developer Options", "開発者オプションを開く");
        WebDavHeader.Text = WebDavText.Title;
        WebDavEnabled.Header = WebDavText.T("启用存档同步", "Enable Save Sync", "セーブ同期を有効化");
        SyncProtocolHeader.Text = WebDavText.T("同步协议", "PROTOCOLS", "同期プロトコル");
        SyncProtoSmbDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Smb);
        SyncProtoSftpDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Sftp);
        SyncProtoWebDavDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.WebDav);
        SyncProtoFtpDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Ftp);
        SyncProtoNfsDesc.Text = SyncProtocolInfo.Description(lang, SyncProtocol.Nfs);
        SyncProtocolHint.Text = WebDavText.T(
            "不确定选哪个？局域网内大多数 NAS 和电脑共享文件夹默认使用 SMB。",
            "Not sure? Most NAS drives and computers sharing folders on your network use SMB.",
            "迷ったら：ネットワーク上の多くの NAS や共有フォルダーは SMB を使用します。");
        WebDavPath.Header = WebDavText.T("远程存档目录", "Remote save folder", "リモートのセーブフォルダー");
        WebDavPath.PlaceholderText = WebDavEndpoint.DefaultRemotePath;
        WebDavSmbDomain.Header = WebDavText.T("域 / 工作组（可选）", "Domain / Workgroup (optional)", "ドメイン / ワークグループ（任意）");
        WebDavSmbDomain.PlaceholderText = "WORKGROUP";
        WebDavSshKey.Header = WebDavText.T("SSH 私钥 PEM（可选）", "SSH Private Key PEM (optional)", "SSH 秘密鍵 PEM（任意）");
        WebDavSshKey.PlaceholderText = "-----BEGIN OPENSSH PRIVATE KEY-----";
        WebDavTlsInsecure.Content = WebDavText.T(
            "允许自签名 / 未验证的 FTPS 证书",
            "Allow self-signed / unverified FTPS certificates",
            "自己署名または未検証の FTPS 証明書を許可");
        WebDavTest.Content = WebDavText.T("测试连接", "Test Connection", "接続をテスト");
        WebDavSave.Content = WebDavText.T("保存", "Save", "保存");
        WebDavStatus.Text = _webDavStatus?.Invoke(lang) ?? "";
        UpdateSyncProtocolUi();
        string commit = AliceHubBuildInfo.GitCommit;
        string shortSha = commit.Length >= 7 ? commit[..7] : commit;
        VersionText.Text = Strings.T(lang, $"AliceHub WinUI 3 · 提交 {shortSha}",
            $"AliceHub WinUI 3 · commit {shortSha}", $"AliceHub WinUI 3 · コミット {shortSha}");
        UpdateStatusText.Text = _updateStatus?.Invoke(lang) ?? "";
        HelpButton.Content = HelpPage.PageTitle;
        LinkedFoldersTitle.Text = Strings.T(lang, "已链接文件夹", "Linked Folders", "リンク済みフォルダー");
        RefreshLinksButton.Content = Strings.T(lang, "刷新", "Refresh", "更新");
        LoadLinkedFolders();

        bool prevLoading = _loading;
        _loading = true;
        PopulateEngineScopeChoices();
        LoadDisplayAudioForCurrentScope();
        _loading = prevLoading;
        RefreshDiagnostics();
    }

    private void RefreshLinksButton_Click(object sender, RoutedEventArgs e) => LoadLinkedFolders();

    private async void InputProfile_Click(object sender, RoutedEventArgs e)
    {
        try { await InputProfileDialog.ShowAsync(XamlRoot); }
        catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }
    }

    private void LoadLinkedFolders()
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        LinkedFoldersList.Children.Clear();
        try
        {
            foreach (LinkedFolder link in LinkedFolders.List(App.DataRoot))
            {
                var row = new StackPanel { Spacing = 6 };
                row.Children.Add(new TextBlock
                {
                    Text = Path.GetFileName(link.Path),
                    Style = (Style)Application.Current.Resources["HubCardTitle"],
                });
                row.Children.Add(new TextBlock { Text = link.Target, TextWrapping = TextWrapping.Wrap });
                if (!link.IsAvailable)
                    row.Children.Add(new TextBlock
                    {
                        Text = Strings.T(lang, "找不到源文件夹", "Source folder unavailable", "リンク先が見つかりません"),
                    });

                var actions = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                var locate = Button(Strings.T(lang, "打开源目录", "Open Source", "リンク先を開く"));
                locate.IsEnabled = link.IsAvailable;
                locate.Click += (_, _) => EngineLauncher.OpenInExplorer(link.Target);
                actions.Children.Add(locate);
                var repair = Button(Strings.T(lang, "重新定位", "Relink", "再リンク"));
                repair.Click += async (_, _) => await RunLinkActionAsync(async () =>
                {
                    var picker = new FolderPicker();
                    picker.FileTypeFilter.Add("*");
                    if (App.MainAppWindow is not null)
                        InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);
                    var folder = await picker.PickSingleFolderAsync();
                    if (folder is not null)
                        LinkedFolders.Repair(App.DataRoot, link.Path, folder.Path);
                });
                actions.Children.Add(repair);
                var unlink = Button(Strings.T(lang, "解除链接", "Unlink", "リンク解除"));
                unlink.Click += async (_, _) => await RunLinkActionAsync(async () =>
                {
                    var dialog = new ContentDialog
                    {
                        XamlRoot = XamlRoot,
                        Title = unlink.Content,
                        Content = Strings.T(lang, "只移除链接，保留源目录和存档。",
                            "Remove the link without deleting the source folder or saves.",
                            "リンクだけを解除します。元のフォルダーとセーブデータは削除されません。"),
                        PrimaryButtonText = (string)unlink.Content,
                        CloseButtonText = Strings.T(lang, "取消", "Cancel", "キャンセル"),
                        DefaultButton = ContentDialogButton.Close,
                    };
                    if (await dialog.ShowAsync() == ContentDialogResult.Primary)
                        LinkedFolders.Unlink(App.DataRoot, link.Path);
                });
                actions.Children.Add(unlink);
                row.Children.Add(actions);
                LinkedFoldersList.Children.Add(row);
            }
            if (LinkedFoldersList.Children.Count == 0)
                LinkedFoldersList.Children.Add(new TextBlock
                {
                    Text = Strings.T(lang, "没有已链接的游戏文件夹。", "No linked game folders.", "リンク済みのゲームフォルダーはありません。"),
                });
        }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            App.MainAppWindow?.ShowBanner(App.T("无法加载已链接文件夹。", "Could not load linked folders.",
                "リンク済みフォルダーを読み込めませんでした。"), isError: true);
        }

        static Button Button(string caption) => new()
        {
            Content = caption,
            Style = (Style)Application.Current.Resources["HubSecondaryButton"],
        };
    }

    private async Task RunLinkActionAsync(Func<Task> action)
    {
        try { await action(); }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            App.MainAppWindow?.ShowBanner(App.T("无法更改文件夹链接。请检查路径和目录权限。",
                "Could not change the folder link. Check the path and folder permissions.",
                "フォルダーのリンクを変更できませんでした。パスとフォルダーの権限を確認してください。"), isError: true);
        }
        finally { LoadLinkedFolders(); }
    }

    private void SetItems(ComboBox combo, params string[] labels)
    {
        for (int i = 0; i < labels.Length; i++)
            UpdateComboItemLabel(combo, (ComboBoxItem)combo.Items[i], labels[i]);
    }

    private void UpdateComboItemLabel(ComboBox combo, ComboBoxItem item, string label)
    {
        if (Equals(item.Content, label))
            return;

        item.Content = label;
        if (!ReferenceEquals(combo.SelectedItem, item))
            return;

        bool wasLoading = _loading;
        _loading = true;
        try
        {
            combo.SelectedItem = null;
            combo.SelectedItem = item;
        }
        finally { _loading = wasLoading; }
    }

    private void OpenDeveloperButton_Click(object sender, RoutedEventArgs e) =>
        App.MainAppWindow?.NavigateTo("developer");

    private void LocalizeComboItem(ComboBox combo, string tag, string content)
    {
        foreach (object item in combo.Items)
        {
            if (item is ComboBoxItem cbi && string.Equals(cbi.Tag as string, tag, StringComparison.OrdinalIgnoreCase))
            {
                UpdateComboItemLabel(combo, cbi, content);
                return;
            }
        }
    }
    private static void SelectByTag(ComboBox combo, string value)
    {
        foreach (object item in combo.Items)
        {
            if (item is ComboBoxItem cbi && string.Equals(cbi.Tag as string, value, StringComparison.OrdinalIgnoreCase))
            {
                combo.SelectedItem = cbi;
                return;
            }
        }
        if (combo.Items.Count > 0)
            combo.SelectedIndex = 0;
    }

    private void EngineScopeCombo_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (_loading)
            return;
        _loading = true;
        LoadDisplayAudioForCurrentScope();
        _loading = false;
    }

    private async Task LoadWebDavAsync()
    {
        var settings = App.WebDav.Preferences;
        _syncProtocol = settings.ResolvedProtocol;
        WebDavEnabled.IsOn = settings.Enabled;
        WebDavServer.Text = settings.Server;
        WebDavPath.Text = settings.RemotePath;
        WebDavUser.Text = settings.User;
        WebDavSmbDomain.Text = settings.SmbDomain ?? "";
        WebDavTlsInsecure.IsChecked = settings.TlsInsecure;
        UpdateSyncProtocolUi();
        WebDavSave.IsEnabled = WebDavTest.IsEnabled = false;
        try
        {
            WebDavPassword.Password = await App.WebDav.PasswordAsync();
            WebDavSshKey.Text = await App.WebDav.SshPrivateKeyAsync();
            if (!App.WebDav.IntegrationAvailable)
                SetWebDavStatus(WebDavText.UnavailableMessage);
        }
        catch (Exception ex) { SetWebDavStatus(lang => WebDavSyncStatus.FailureMessage(lang, ex)); }
        finally { WebDavSave.IsEnabled = WebDavTest.IsEnabled = true; }
    }

    private void SyncProtocolButton_Click(object sender, RoutedEventArgs e)
    {
        if (sender is FrameworkElement { Tag: string tag })
        {
            _syncProtocol = SyncProtocolInfo.FromWireName(tag);
            UpdateSyncProtocolUi();
        }
    }

    private void UpdateSyncProtocolUi()
    {
        string lang = Lang;
        var chipBrush = Application.Current.Resources.TryGetValue("HubChipBrush", out object? chip) ? chip as Brush : null;
        var primaryBrush = Application.Current.Resources.TryGetValue("HubPrimaryBrush", out object? prim) ? prim as Brush : null;
        var surfaceBrush = Application.Current.Resources.TryGetValue("HubSurfaceBrush", out object? surf) ? surf as Brush : null;

        (SyncProtocol Proto, Button Btn, FontIcon Check)[] cards =
        [
            (SyncProtocol.Smb, SyncProtoSmbButton, SyncProtoSmbCheck),
            (SyncProtocol.Sftp, SyncProtoSftpButton, SyncProtoSftpCheck),
            (SyncProtocol.WebDav, SyncProtoWebDavButton, SyncProtoWebDavCheck),
            (SyncProtocol.Ftp, SyncProtoFtpButton, SyncProtoFtpCheck),
            (SyncProtocol.Nfs, SyncProtoNfsButton, SyncProtoNfsCheck),
        ];

        foreach (var (proto, btn, check) in cards)
        {
            bool active = proto == _syncProtocol;
            if (active && chipBrush is not null)
                btn.Background = chipBrush;
            else if (surfaceBrush is not null)
                btn.Background = surfaceBrush;
            else
                btn.ClearValue(Control.BackgroundProperty);

            btn.BorderThickness = active ? new Thickness(1.5) : new Thickness(0);
            if (active && primaryBrush is not null)
                btn.BorderBrush = primaryBrush;
            else
                btn.ClearValue(Control.BorderBrushProperty);

            check.Glyph = active ? "\uE73E" : "\uE76C";
            if (active && primaryBrush is not null)
                check.Foreground = primaryBrush;
            else
                check.ClearValue(IconElement.ForegroundProperty);
        }

        WebDavServer.Header = _syncProtocol switch
        {
            SyncProtocol.Smb => Strings.T(lang, "SMB 共享地址", "SMB Share URL", "SMB 共有 URL"),
            SyncProtocol.Sftp => Strings.T(lang, "SFTP 服务器地址", "SFTP Server URL", "SFTP サーバー URL"),
            SyncProtocol.Ftp => Strings.T(lang, "FTP / FTPS 服务器地址", "FTP / FTPS Server URL", "FTP / FTPS サーバー URL"),
            SyncProtocol.Nfs => Strings.T(lang, "NFS 导出地址", "NFS Export URL", "NFS エクスポート URL"),
            _ => Strings.T(lang, "服务器地址", "Server URL", "サーバー URL"),
        };
        WebDavServer.PlaceholderText = SyncProtocolInfo.PlaceholderUrl(_syncProtocol);

        bool isNfs = _syncProtocol == SyncProtocol.Nfs;
        WebDavUser.Visibility = isNfs ? Visibility.Collapsed : Visibility.Visible;
        WebDavPassword.Visibility = isNfs ? Visibility.Collapsed : Visibility.Visible;
        WebDavSmbDomain.Visibility = _syncProtocol == SyncProtocol.Smb ? Visibility.Visible : Visibility.Collapsed;
        WebDavSshKey.Visibility = _syncProtocol == SyncProtocol.Sftp ? Visibility.Visible : Visibility.Collapsed;
        WebDavTlsInsecure.Visibility = _syncProtocol == SyncProtocol.Ftp ? Visibility.Visible : Visibility.Collapsed;

        WebDavUser.Header = _syncProtocol is SyncProtocol.Smb or SyncProtocol.Ftp
            ? Strings.T(lang, "用户名（可选，留空按访客/匿名登录）", "Username (optional, blank for guest/anonymous)", "ユーザー名（任意・空欄でゲスト/匿名）")
            : Strings.T(lang, "用户名", "Username", "ユーザー名");
        WebDavPassword.Header = _syncProtocol == SyncProtocol.Sftp
            ? Strings.T(lang, "密码 / 私钥口令", "Password / Key Passphrase", "パスワード / 鍵パスフレーズ")
            : Strings.T(lang, "密码", "Password", "パスワード");
    }

    private WebDavEndpoint WebDavDraft() => new(
        WebDavServer.Text,
        WebDavUser.Text,
        WebDavPassword.Password,
        WebDavPath.Text,
        _syncProtocol,
        WebDavSmbDomain.Text,
        WebDavSshKey.Text,
        WebDavTlsInsecure.IsChecked == true);

    private async void WebDavTest_Click(object sender, RoutedEventArgs e)
    {
        WebDavTest.IsEnabled = false;
        try
        {
            using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(30));
            await App.WebDav.TestAsync(WebDavDraft(), timeout.Token);
            SetWebDavStatus(lang => Strings.T(lang, "连接成功。", "Connection successful.", "接続しました。"));
        }
        catch (Exception ex) { SetWebDavStatus(lang => WebDavSyncStatus.FailureMessage(lang, ex)); }
        finally { WebDavTest.IsEnabled = true; }
    }

    private async void WebDavSave_Click(object sender, RoutedEventArgs e)
    {
        WebDavSave.IsEnabled = false;
        try
        {
            await App.WebDav.SaveAsync(WebDavDraft(), WebDavEnabled.IsOn);
            SetWebDavStatus(lang => Strings.T(lang, "设置已保存。", "Settings saved.", "設定を保存しました。"));
        }
        catch (Exception ex) { SetWebDavStatus(lang => WebDavSyncStatus.FailureMessage(lang, ex)); }
        finally { WebDavSave.IsEnabled = true; }
    }

    private void SetWebDavStatus(Func<string, string> status)
    {
        _webDavStatus = status;
        WebDavStatus.Text = status(Lang);
    }

    private void SettingsControl_Changed(object sender, RoutedEventArgs e)
    {
        if (_loading)
            return;

        App.Settings.Language = (LanguageCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "auto";
        App.Settings.Theme = (ThemeCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "system";
        App.Settings.Palette = (PaletteCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "default";
        App.Settings.DefaultEncoding = (EncodingCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "auto";
        App.Settings.DefaultHomeCategory = (DefaultHomeCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "all";
        App.Settings.LibrarySortMode = (DefaultSortCombo.SelectedItem as ComboBoxItem)?.Tag as string ?? "catalog";
        App.Settings.PreserveLegacyPcSaves = LegacySaveToggle.IsOn;
        App.Settings.AutoCheckUpdates = AutoCheckUpdatesToggle.IsOn;
        App.Settings.Save(App.DataRoot);

        App.ApplyPalette();
        App.MainAppWindow?.ApplyTheme(App.Settings.Theme);
        App.MainAppWindow?.ApplyLocalization();
        ApplyLocalization();
        App.MainAppWindow?.ApplyOnlineFeaturesState();
    }

    private async void OnlineFeaturesToggle_Toggled(object sender, RoutedEventArgs e)
    {
        if (_loading || _syncingOnlineToggle)
            return;

        try
        {
            if (OnlineFeaturesToggle.IsOn)
            {
                SyncOnlineFeaturesToggle();
                if (XamlRoot is { } xamlRoot)
                    await OnlineInstallAgreementDialog.PromptAndApplyAsync(xamlRoot);
            }
            else
            {
                OnlineInstallConsent.ApplyDecision(App.Settings, App.DataRoot, agreed: false);
                App.MainAppWindow?.ApplyOnlineFeaturesState();
            }
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
        }
        finally
        {
            SyncOnlineFeaturesToggle();
        }
    }

    private void SyncOnlineFeaturesToggle()
    {
        _syncingOnlineToggle = true;
        try { OnlineFeaturesToggle.IsOn = App.Settings.OnlineFeaturesEnabled; }
        finally { _syncingOnlineToggle = false; }
    }

    private void DownloadConcurrency_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (_loading || DownloadConcurrencyCombo.SelectedItem is not int limit)
            return;
        App.Settings.DownloadConcurrency = limit;
        App.Settings.Save(App.DataRoot);
        App.Downloads.SetConcurrency(limit);
    }

    private void ApplyColorButton_Click(object sender, RoutedEventArgs e)
    {
        bool valid = AppearancePalette.TryParseColor(CustomColorInput.Text, out uint color);
        CustomColorError.Visibility = valid ? Visibility.Collapsed : Visibility.Visible;
        if (!valid)
            return;
        App.Settings.CustomPaletteColor = CustomColorInput.Text = $"#{color:X6}";
        App.Settings.Save(App.DataRoot);
        App.ApplyPalette();
    }

    private void DisplayAudioControl_Changed(object sender, RoutedEventArgs e)
    {
        if (_loading)
            return;

        int fps = int.TryParse((TargetFpsCombo.SelectedItem as ComboBoxItem)?.Tag as string, out int parsedFps)
            ? DisplayAudioSettings.NormalizeTargetFps(parsedFps)
            : DisplayAudioSettings.DefaultTargetFps;
        string vsync = DisplayAudioSettings.NormalizeVsync((VsyncCombo.SelectedItem as ComboBoxItem)?.Tag as string);
        string renderer = DisplayAudioSettings.NormalizeRenderer2D((Renderer2DCombo.SelectedItem as ComboBoxItem)?.Tag as string);
        bool fullscreen = FullscreenToggle.IsOn;
        string audioDriver = DisplayAudioSettings.NormalizeAudioDriver((AudioDriverCombo.SelectedItem as ComboBoxItem)?.Tag as string);
        bool audioFallback = AudioFallbackToggle.IsOn;
        string midiMode = DisplayAudioSettings.NormalizeMidiMode((MidiModeCombo.SelectedItem as ComboBoxItem)?.Tag as string);

        string? instanceKey = GetSelectedInstanceKey();
        if (instanceKey is null)
        {
            App.Settings.TargetFps = fps;
            App.Settings.VsyncMode = vsync;
            App.Settings.Renderer2D = renderer;
            App.Settings.Fullscreen = fullscreen;
            App.Settings.AudioDriver = audioDriver;
            App.Settings.AutoFallbackToDummyAudio = audioFallback;
            App.Settings.MidiMode = midiMode;
        }
        else
        {
            if (!App.Settings.GameDisplayAudioOverrides.TryGetValue(instanceKey, out GameDisplayAudioOverride? ov))
            {
                ov = new GameDisplayAudioOverride();
                App.Settings.GameDisplayAudioOverrides[instanceKey] = ov;
            }
            ov.TargetFps = fps;
            ov.VsyncMode = vsync;
            ov.Renderer2D = renderer;
            ov.Fullscreen = fullscreen;
            ov.AudioDriver = audioDriver;
            ov.AutoFallbackToDummyAudio = audioFallback;
            ov.MidiMode = midiMode;
        }

        App.Settings.Save(App.DataRoot);

        _loading = true;
        PopulateEngineScopeChoices();
        LoadDisplayAudioForCurrentScope();
        _loading = false;
        RefreshDiagnostics();
    }

    private void ResetScopeOverrideButton_Click(object sender, RoutedEventArgs e)
    {
        string? instanceKey = GetSelectedInstanceKey();
        if (instanceKey is null)
            return;

        App.Settings.GameDisplayAudioOverrides.Remove(instanceKey);
        App.Settings.Save(App.DataRoot);

        _loading = true;
        PopulateEngineScopeChoices();
        LoadDisplayAudioForCurrentScope();
        _loading = false;
        RefreshDiagnostics();
    }

    private async void BrowseSoundFontButton_Click(object sender, RoutedEventArgs e)
    {
        var picker = new FileOpenPicker();
        picker.FileTypeFilter.Add(".sf2");
        if (App.MainAppWindow is not null)
            InitializeWithWindow.Initialize(picker, App.MainAppWindow.WindowHandle);

        var file = await picker.PickSingleFileAsync();
        if (file is null)
            return;

        string? instanceKey = GetSelectedInstanceKey();
        if (instanceKey is null)
        {
            App.Settings.CustomSoundFontPath = file.Path;
        }
        else
        {
            if (!App.Settings.GameDisplayAudioOverrides.TryGetValue(instanceKey, out GameDisplayAudioOverride? ov))
            {
                ov = new GameDisplayAudioOverride();
                App.Settings.GameDisplayAudioOverrides[instanceKey] = ov;
            }
            ov.CustomSoundFontPath = file.Path;
        }

        App.Settings.Save(App.DataRoot);
        _loading = true;
        PopulateEngineScopeChoices();
        LoadDisplayAudioForCurrentScope();
        _loading = false;
        RefreshDiagnostics();
    }

    private void ClearSoundFontButton_Click(object sender, RoutedEventArgs e)
    {
        string? instanceKey = GetSelectedInstanceKey();
        if (instanceKey is null)
        {
            App.Settings.CustomSoundFontPath = null;
        }
        else if (App.Settings.GameDisplayAudioOverrides.TryGetValue(instanceKey, out GameDisplayAudioOverride? ov))
        {
            ov.CustomSoundFontPath = null;
            if (ov.IsEmpty)
                App.Settings.GameDisplayAudioOverrides.Remove(instanceKey);
        }

        App.Settings.Save(App.DataRoot);
        _loading = true;
        PopulateEngineScopeChoices();
        LoadDisplayAudioForCurrentScope();
        _loading = false;
        RefreshDiagnostics();
    }

    private void RefreshDiagnosticsButton_Click(object sender, RoutedEventArgs e)
    {
        RefreshDiagnostics();
    }
    private void OpenDataDirButton_Click(object sender, RoutedEventArgs e)
    {
        EngineLauncher.OpenInExplorer(App.DataRoot);
    }

    private async void TranslationButton_Click(object sender, RoutedEventArgs e)
    {
        try { await TranslationUi.EditGlobalAsync(XamlRoot); }
        catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }
    }

    private void OpenFontsDirButton_Click(object sender, RoutedEventArgs e) =>
        EngineLauncher.OpenInExplorer(PortablePaths.GetFontsDirectory(App.DataRoot));
    private async void ChangeDataDirButton_Click(object sender, RoutedEventArgs e)
    {
        if (App.MainAppWindow is not MainWindow window || PortablePaths.GetEnvironmentDataRoot() is not null)
            return;

        try
        {
            string? target = await OnboardingDialog.PickFolderAsync(window);
            if (target is null)
                return;
            string source = App.DataRoot;
            StorageMigration.ValidateTarget(source, target);
            string? message = await ConfirmStorageActionAsync(
                T("迁移数据目录", "Migrate Data Directory", "データフォルダーを移行"),
                T($"将游戏、存档和设置复制到以下位置？原文件及目标位置已有的文件会保留。\n\n{target}",
                  $"Copy games, saves and settings to the folder below? Originals and existing destination files will be kept.\n\n{target}",
                  $"以下のフォルダーにゲーム、セーブ、設定をコピーしますか？元のファイルと保存先にあるファイルは残ります。\n\n{target}"),
                T("迁移", "Migrate", "移行"),
                T("正在复制数据…", "Copying data…", "データをコピー中…"),
                async () =>
                {
                    App.EnsureDownloadQueueIdle();
                    StorageMigrationResult result = await Task.Run(() => StorageMigration.MigrateDataRootAsync(source, target));
                    if (!result.Success)
                        throw new IOException(result.ErrorMessage);
                    App.UpdateDataRoot(target);
                    return result.SkippedExisting == 0
                        ? T("已迁移数据目录。原文件未删除。", "Data directory migrated. Originals were not deleted.", "保存先を移行しました。元のファイルは削除していません。")
                        : T($"已迁移数据目录，保留了目标中已有的 {result.SkippedExisting} 项。原文件未删除。",
                            $"Data directory migrated. Kept {result.SkippedExisting} existing destination items and left the originals in place.",
                            $"保存先を移行しました。保存先にあった {result.SkippedExisting} 件と元のファイルはそのまま残しました。");
                });
            if (message is null)
                return;
            _loading = true;
            try
            {
                LoadFromSettings();
                ApplyLocalization();
            }
            finally
            {
                _loading = false;
            }
            window.ApplyTheme(App.Settings.Theme);
            window.ApplyLocalization();
            window.ShowBanner(message);
            await RefreshCacheSizeAsync();
        }
        catch (Exception ex)
        {
            window.ShowBanner(T($"无法迁移数据：{ex.Message}", $"Could not migrate data: {ex.Message}",
                $"データを移行できませんでした：{ex.Message}"), isError: true);
        }
    }

    private async void ClearCacheButton_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            string root = App.DataRoot;
            string? message = await ConfirmStorageActionAsync(
                T("清理缓存", "Clear Cache", "キャッシュを消去"),
                T("删除可重建缓存和临时文件？游戏、备份、设置和可续传的下载不会被删除。",
                  "Delete rebuildable caches and temporary files? Games, backups, settings and resumable downloads will be kept.",
                  "再生成可能なキャッシュと一時ファイルを削除しますか？ゲーム、バックアップ、設定、再開可能なダウンロードは残ります。"),
                T("清理", "Clear", "消去"),
                T("正在清理缓存…", "Clearing cache…", "キャッシュを消去中…"),
                async () =>
                {
                    App.EnsureDownloadQueueIdle();
                    CacheCleanResult result = await Task.Run(() => CacheCleaner.Clear(root));
                    string size = CacheCleaner.FormatBytes(result.FreedBytes);
                    return T($"已释放 {size}。", $"Freed {size}.", $"{size} 解放しました。");
                });
            if (message is not null)
                App.MainAppWindow?.ShowBanner(message);
        }
        catch (Exception ex)
        {
            App.MainAppWindow?.ShowBanner(T($"清理缓存失败：{ex.Message}", $"Could not clear cache: {ex.Message}",
                $"キャッシュを消去できませんでした：{ex.Message}"), isError: true);
        }
        finally
        {
            await RefreshCacheSizeAsync();
        }
    }

    private async Task<string?> ConfirmStorageActionAsync(string title, string prompt, string confirm, string busyText,
        Func<Task<string>> work)
    {
        if (!App.TryBeginStorageOperation())
            return null;
        try
        {
            string? message = null;
            Exception? failure = null;
            bool busy = false;
            var content = new TextBlock { Text = prompt, TextWrapping = TextWrapping.Wrap };
            var dialog = new ContentDialog
            {
                XamlRoot = XamlRoot, Title = title, Content = content, PrimaryButtonText = confirm,
                CloseButtonText = T("取消", "Cancel", "キャンセル"), DefaultButton = ContentDialogButton.Close,
            };
            dialog.Closing += (_, args) => args.Cancel = busy;
            dialog.PrimaryButtonClick += async (_, args) =>
            {
                var deferral = args.GetDeferral();
                busy = true;
                dialog.IsPrimaryButtonEnabled = false;
                content.Text = busyText;
                try { message = await work(); }
                catch (Exception ex) { failure = ex; }
                finally
                {
                    busy = false;
                    deferral.Complete();
                }
            };
            await dialog.ShowAsync();
            if (failure is not null)
                throw failure;
            return message;
        }
        finally
        {
            App.StorageOperations.Release();
        }
    }

    private async Task RefreshCacheSizeAsync()
    {
        string root = App.DataRoot;
        int version = ++_cacheScanVersion;
        SetCacheStatus(l => Strings.T(l, "正在计算缓存大小…", "Measuring cache…", "キャッシュサイズを計測中…"));
        try
        {
            CacheScanResult result = await Task.Run(() => CacheCleaner.Scan(root));
            if (version == _cacheScanVersion && root == App.DataRoot)
            {
                string size = CacheCleaner.FormatBytes(result.TotalBytes);
                SetCacheStatus(l => Strings.T(l, $"可清理：{size}", $"{size} can be cleared", $"{size} を消去できます"));
            }
        }
        catch (Exception)
        {
            if (version == _cacheScanVersion && root == App.DataRoot)
                SetCacheStatus(l => Strings.T(l, "无法计算缓存大小。", "Could not measure cache.", "キャッシュサイズを計測できませんでした。"));
        }
    }

    private void SetCacheStatus(Func<string, string> status)
    {
        _cacheStatus = status;
        CacheSizeText.Text = status(Lang);
    }

    private string T(string zh, string en, string ja) => Strings.T(Lang, zh, en, ja);

    internal void ApplyOnlineFeaturesState()
    {
        SyncOnlineFeaturesToggle();
        DisplayUpdateResult(App.LatestUpdateCheck);
    }

    private void DisplayUpdateResult(UpdateCheckResult? result)
    {
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        bool enabled = App.Settings.OnlineFeaturesEnabled;
        AutoCheckUpdatesToggle.IsEnabled = enabled;
        _latestRelease = enabled ? result?.LatestRelease : null;
        InstallUpdateButton.Visibility = _latestRelease is not null && result!.UpdateAvailable ? Visibility.Visible : Visibility.Collapsed;
        OpenReleaseButton.Visibility = _latestRelease is not null ? Visibility.Visible : Visibility.Collapsed;
        ReleaseNotesPreview.Text = UpdateChecker.FormatReleaseNotes(_latestRelease?.Notes);
        ReleaseNotesPreview.Visibility = ReleaseNotesPreview.Text.Length > 0 ? Visibility.Visible : Visibility.Collapsed;

        if (!enabled)
        {
            UpdateStatusText.Text = T("在线功能已关闭。", "Online features are disabled.", "オンライン機能は無効です。");
        }
        else if (result is null)
        {
            UpdateStatusText.Text = "";
        }
        else if (!UpdateChecker.IsValidCommitSha(result.CurrentCommit))
        {
            UpdateStatusText.Text = T("当前构建没有版本信息。", "Current build version metadata is unavailable.", "現在のビルドのバージョン情報がありません。");
        }
        else if (_latestRelease is not { } release)
        {
            UpdateStatusText.Text = T("最新版本没有 Windows x64 安装包。", "The latest release has no Windows x64 package.", "最新リリースには Windows x64 パッケージがありません。");
        }
        else if (result.UpdateAvailable)
        {
            UpdateStatusText.Text = T($"发现新版本：{release.TagName}", $"Update available: {release.TagName}", $"新しいバージョン: {release.TagName}");
        }
        else if (result.ComparisonSucceeded)
        {
            UpdateStatusText.Text = T("当前已是最新版本。", "You’re up to date.", "最新版です。");
        }
        else
        {
            UpdateStatusText.Text = T($"无法比较版本。最新发布：{release.TagName}", $"Could not compare versions. Latest release: {release.TagName}", $"バージョンを比較できません。最新リリース: {release.TagName}");
        }
    }

    private async void CheckUpdatesButton_Click(object sender, RoutedEventArgs e)
    {
        if (!App.Settings.OnlineFeaturesEnabled)
        {
            ApplyOnlineFeaturesState();
            return;
        }
        if (App.MainAppWindow is not { } window)
            return;

        string lang = Strings.ResolveLanguage(App.Settings.Language);
        CancellationToken ct = window.OnlineRequestsToken;
        CheckUpdatesButton.IsEnabled = false;
        _updateStatus = l => Strings.T(l, "正在检查 GitHub 发布版本…", "Checking GitHub releases…", "GitHub のリリースを確認中…");
        UpdateStatusText.Text = _updateStatus(lang);
        OpenReleaseButton.Visibility = Visibility.Collapsed;
        try
        {
            await window.CheckForUpdatesAsync();
            _updateStatus = null;
        }
        catch (Exception ex)
        {
            System.Diagnostics.Trace.TraceError(ex.ToString());
            if (!ct.IsCancellationRequested)
            {
                _updateStatus = l => Strings.T(l, "检查更新失败。", "Could not check for updates.", "更新を確認できませんでした。");
                UpdateStatusText.Text = _updateStatus(lang);
            }
        }
        finally
        {
            CheckUpdatesButton.IsEnabled = true;
            ApplyLocalization();
        }
    }

    private void OpenReleaseButton_Click(object sender, RoutedEventArgs e)
    {
        if (App.Settings.OnlineFeaturesEnabled && _latestRelease is { } release)
            EngineLauncher.OpenUrl(release.HtmlUrl);
    }

    private async void InstallUpdateButton_Click(object sender, RoutedEventArgs e)
    {
        if (App.Settings.OnlineFeaturesEnabled && _latestRelease is { } release && App.MainAppWindow is { } window)
            await window.ShowUpdateDialogAsync(release);
    }

    private void HelpButton_Click(object sender, RoutedEventArgs e) => App.MainAppWindow?.OpenHelp();
}
