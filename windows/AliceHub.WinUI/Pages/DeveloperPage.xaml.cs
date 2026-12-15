using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Line = Microsoft.UI.Xaml.Shapes.Line;
using Polyline = Microsoft.UI.Xaml.Shapes.Polyline;

namespace AliceHub.WinUI.Pages;

public sealed partial class DeveloperPage : Page
{
    private readonly string _language = Strings.ResolveLanguage(App.Settings.Language);
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromSeconds(1) };
    private bool _loading = true;
    private BenchmarkResult? _lastBenchmark;
    private LiveEngineTelemetry? _liveTelemetry;
    private CancellationTokenSource? _benchmarkCancellation;

    public DeveloperPage()
    {
        InitializeComponent();
        Localize();
        LoadControls();
        _lastBenchmark = PerformanceBenchmark.LoadLatest(App.DataRoot);
        RefreshBenchmark();
        _timer.Tick += (_, _) => RefreshLiveStatus();
        Loaded += (_, _) =>
        {
            RefreshEnvironment();
            RefreshLiveStatus();
            _timer.Start();
        };
        ActualThemeChanged += (_, _) => DrawChart();
        Unloaded += (_, _) =>
        {
            _timer.Stop();
            _benchmarkCancellation?.Cancel();
        };
    }

    private string L(string zh, string en, string ja) => Strings.T(_language, zh, en, ja);

    private void Localize()
    {
        HeaderTitle.Text = L("开发者与诊断", "Developer & Diagnostics", "開発者と診断");
        LoggingTitle.Text = L("日志与诊断", "Logging & Diagnostics", "ログと診断");
        FullLogToggle.Header = L("完整日志", "Full Log", "完全ログ");
        SdlVerboseToggle.Header = L("SDL 详细日志", "SDL Verbose Logging", "SDL 詳細ログ");
        GlesDebugToggle.Header = L("GLES 调试", "GLES Debug", "GLES デバッグ");
        ResumeTraceToggle.Header = L("恢复存档追踪", "Resume Save Trace", "再開セーブのトレース");
        EchoToggle.Header = L("输出 System 4 消息", "Echo System 4 Messages", "System 4 メッセージ出力");
        LogLevelCombo.Header = L("引擎日志级别", "Engine Log Level", "エンジンログレベル");
        LogLevelCombo.ItemsSource = new[]
        {
            L("0 · 默认", "0 · Default", "0 · 既定"), L("1 · 错误", "1 · Error", "1 · エラー"),
            L("2 · 警告", "2 · Warning", "2 · 警告"), L("3 · 信息", "3 · Info", "3 · 情報"),
            L("4 · 调试", "4 · Debug", "4 · デバッグ"), L("5 · 详细", "5 · Verbose", "5 · 詳細"),
        };
        ViewLogButton.Content = L("查看完整日志", "View Full Log", "全ログを表示");
        ExportButton.Content = L("导出诊断 ZIP", "Export Diagnostic ZIP", "診断 ZIP をエクスポート");
        ClearLogsButton.Content = L("清除日志", "Clear Logs", "ログを消去");
        PerformanceTitle.Text = L("性能监视与基准测试", "Performance HUD & Benchmark", "パフォーマンス表示とベンチマーク");
        HudToggle.Header = L("显示引擎进程性能", "Show Engine Performance HUD", "エンジンのパフォーマンスを表示");
        FpsCombo.Header = L("目标帧率", "Target FPS", "目標 FPS");
        FpsCombo.ItemsSource = DeveloperConfig.TargetFpsOptions;
        PresetCombo.Header = L("原生渲染基准预设", "Native Render Benchmark Preset", "ネイティブ描画ベンチマーク設定");
        PresetCombo.ItemsSource = new[]
        {
            L("快速 · 480p", "Quick · 480p", "クイック · 480p"),
            L("标准 · 720p", "Standard · 720p", "標準 · 720p"),
            L("高画质 · 1080p", "High · 1080p", "高画質 · 1080p"),
        };
        PresetCombo.SelectedIndex = (int)BenchmarkPreset.Quick480p;
        RunButton.Content = L("运行基准测试", "Run Benchmark", "ベンチマークを実行");
        ChartTitle.Text = L("帧时间 (ms) · 虚线为目标", "Frame Time (ms) · dashed line is the target", "フレーム時間 (ms) · 破線は目標");
        OverridesTitle.Text = L("引擎调试覆盖", "Engine Debug Overrides", "エンジンのデバッグ設定");
        ShaderCacheToggle.Header = L("OpenGL 着色器二进制缓存", "OpenGL Shader Binary Cache", "OpenGL シェーダーキャッシュ");
        ClearShaderCacheButton.Content = L("清空着色器缓存", "Clear Shader Cache", "シェーダーキャッシュを消去");
        RgbaToggle.Header = L("强制 RGBA FBO", "Force RGBA FBO", "RGBA FBO を強制");
        VsyncCombo.Header = L("垂直同步", "VSync", "垂直同期");
        VsyncCombo.ItemsSource = new[] { L("自动", "Auto", "自動"), L("开启", "On", "オン"), L("关闭", "Off", "オフ") };
        AudioCombo.Header = L("音频驱动", "Audio Driver", "オーディオドライバー");
        AudioCombo.ItemsSource = DeveloperConfig.AudioDriverOptions;
        RendererCombo.Header = L("System 3.5 渲染器", "System 3.5 Renderer", "System 3.5 レンダラー");
        RendererCombo.ItemsSource = DeveloperConfig.Sys35RendererOptions;
        SaveFormatCombo.Header = L("System 4 存档格式", "System 4 Save Format", "System 4 セーブ形式");
        SaveFormatCombo.ItemsSource = DeveloperConfig.Sys4SaveFormatOptions;
        ArgsBox.Header = L("附加命令行参数", "Extra Command-line Arguments", "追加コマンドライン引数");
        RecoveryTitle.Text = L("运行环境与恢复工具", "Environment & Recovery Tools", "実行環境と復旧ツール");
        TerminateButton.Content = L("终止运行中的引擎进程", "Terminate Running Engine Processes", "実行中のエンジンを終了");
        TestErrorButton.Content = L("生成测试错误报告", "Trigger Test Error Report", "テストエラーレポートを生成");
        ResetButton.Content = L("重置开发者选项（保留目标帧率）", "Reset Developer Options (Keep Target FPS)", "開発者オプションをリセット（目標 FPS は保持）");
    }

    private void LoadControls()
    {
        _loading = true;
        DeveloperConfig config = App.DevConfig;
        FullLogToggle.IsOn = config.FullLogEnabled;
        SdlVerboseToggle.IsOn = config.SdlVerboseLog;
        GlesDebugToggle.IsOn = config.GlesDebugEnabled;
        ResumeTraceToggle.IsOn = config.ResumeTraceEnabled;
        EchoToggle.IsOn = config.Xsystem4EchoMessages;
        LogLevelCombo.SelectedIndex = config.EngineLogLevel;
        HudToggle.IsOn = config.ShowPerfHud;
        FpsCombo.SelectedItem = config.TargetFps;
        ShaderCacheToggle.IsOn = config.GlesShaderCacheEnabled;
        RgbaToggle.IsOn = config.ForceRgbaFbo;
        VsyncCombo.SelectedIndex = DeveloperConfig.VsyncOptions.ToList().IndexOf(config.VsyncOverride);
        AudioCombo.SelectedItem = config.AudioDriverOverride;
        RendererCombo.SelectedItem = config.Sys35RendererOverride;
        SaveFormatCombo.SelectedItem = config.Sys4SaveFormatOverride;
        ArgsBox.Text = config.ExtraEngineArgs;
        _loading = false;
        RefreshArgsPreview();
        RefreshOverrideTags();
        RefreshShaderCacheSummary();
    }

    private void Option_Changed(object sender, RoutedEventArgs e)
    {
        if (_loading)
            return;
        try
        {
            DeveloperConfig config = new()
            {
                FullLogEnabled = FullLogToggle.IsOn,
                SdlVerboseLog = SdlVerboseToggle.IsOn,
                GlesDebugEnabled = GlesDebugToggle.IsOn,
                ResumeTraceEnabled = ResumeTraceToggle.IsOn,
                Xsystem4EchoMessages = EchoToggle.IsOn,
                EngineLogLevel = LogLevelCombo.SelectedIndex,
                ShowPerfHud = HudToggle.IsOn,
                TargetFps = FpsCombo.SelectedItem is int fps ? fps : DeveloperConfig.DefaultTargetFps,
                GlesShaderCacheEnabled = ShaderCacheToggle.IsOn,
                ForceRgbaFbo = RgbaToggle.IsOn,
                VsyncOverride = DeveloperConfig.VsyncOptions[Math.Max(0, VsyncCombo.SelectedIndex)],
                AudioDriverOverride = AudioCombo.SelectedItem as string ?? "auto",
                Sys35RendererOverride = RendererCombo.SelectedItem as string ?? "auto",
                Sys4SaveFormatOverride = SaveFormatCombo.SelectedItem as string ?? "rsm",
                ExtraEngineArgs = ArgsBox.Text,
            };
            config.Save(App.DataRoot);
            App.DevConfig = config;
            RefreshOverrideTags();
            RefreshEnvironment();
            RefreshLiveStatus();
        }
        catch (Exception ex)
        {
            LoadControls();
            ReportFailure(ex);
        }
    }

    private void Args_TextChanged(object sender, TextChangedEventArgs e)
    {
        if (!_loading)
            RefreshArgsPreview();
    }

    private void Args_LostFocus(object sender, RoutedEventArgs e)
    {
        if (ArgsBox.Text.Trim() != App.DevConfig.ExtraEngineArgs)
            Option_Changed(sender, e);
    }

    private void RefreshArgsPreview()
    {
        var tokens = DeveloperConfig.ParseExtraArgs(ArgsBox.Text);
        ArgsPreview.Text = tokens.Count == 0 ? L("无参数", "No arguments", "引数なし") :
            string.Join(" · ", tokens.Select(token => $"[{token}]"));
    }

    private void RefreshOverrideTags()
    {
        var tags = App.DevConfig.ActiveOverrideTags();
        OverrideTagsText.Text = tags.Count == 0 ? L("没有生效的覆盖设置", "No active overrides", "有効な上書き設定なし") :
            string.Join(" · ", tags);
    }

    private void RefreshEnvironment()
    {
        try
        {
            EnvironmentText.Text = DiagnosticBundle.BuildEnvironmentSnapshot(
                App.DataRoot, App.Settings, App.DevConfig, gitCommit: AliceHubBuildInfo.GitCommit);
        }
        catch (Exception ex)
        {
            EnvironmentText.Text = ex.Message;
            ReportFailure(ex);
        }
    }

    private void RefreshLiveStatus()
    {
        try
        {
            LogSummary summary = App.Logger.GetSummary();
            LogSummaryText.Text = L(
                $"{summary.FileCount} 个日志 · {summary.TotalBytes:N0} 字节",
                $"{summary.FileCount} log files · {summary.TotalBytes:N0} bytes",
                $"{summary.FileCount} 件のログ · {summary.TotalBytes:N0} バイト");
            if (summary.LatestCrashFile is not null)
                LogSummaryText.Text += $" · {summary.LatestCrashFile}";
        }
        catch (Exception ex)
        {
            LogSummaryText.Text = ex.Message;
        }

        try
        {
            RefreshShaderCacheSummary();
        }
        catch (Exception ex)
        {
            ShaderCacheSummaryText.Text = ex.Message;
        }

        if (!App.DevConfig.ShowPerfHud)
        {
            ProcessText.Text = L("性能监视已关闭", "Performance HUD is off", "パフォーマンス表示はオフです");
            _liveTelemetry = null;
            DrawChart();
            return;
        }
        var processes = PerformanceBenchmark.SampleEngineProcesses();
        ProcessText.Text = processes.Count == 0 ? L("没有运行中的引擎", "No running engines", "実行中のエンジンなし") :
            string.Join(Environment.NewLine, processes.Select(process =>
                $"{process.Name} · PID {process.Pid} · {process.WorkingSetMb:F1} MiB · " +
                L($"{process.ThreadCount} 线程", $"{process.ThreadCount} threads", $"{process.ThreadCount} スレッド") +
                $" · {process.Uptime:g}"));
        _liveTelemetry = PerformanceBenchmark.ReadLiveTelemetry(App.DataRoot, activeProcesses: processes);
        if (_liveTelemetry is { } live)
        {
            ProcessText.Text += $"\n{live.Engine} · PID {live.Pid} · {live.Renderer}\n" +
                $"{live.Fps:F1} FPS · 1% low {live.OnePercentLowFps:F1} FPS\n" +
                $"ms: avg {live.AvgFrameMs:F2} · P95 {live.P95FrameMs:F2} · max {live.MaxFrameMs:F2}";
        }
        else
        {
            _liveTelemetry = null;
            if (processes.Count > 0)
                ProcessText.Text += "\n" + L("暂无实时帧数据", "No fresh frame samples", "最新のフレーム測定なし");
        }
        DrawChart();
    }

    private async void ViewLog_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            string logs = await Task.Run(() => App.Logger.ReadRecentLogs(int.MaxValue));
            await ShowTextAsync((string)ViewLogButton.Content, logs.Length == 0 ? L("暂无日志", "No logs yet", "ログはまだありません") : logs);
        }
        catch (Exception ex) { ReportFailure(ex); }
    }

    private async void Export_Click(object sender, RoutedEventArgs e)
    {
        ExportButton.IsEnabled = false;
        try
        {
            string path = Path.Combine(PortablePaths.GetLogsDirectory(App.DataRoot), $"alicehub-diag-{DateTime.Now:yyyyMMdd-HHmmss}.zip");
            AppSettings settings = App.Settings;
            DeveloperConfig config = App.DevConfig;
            BenchmarkResult? benchmark = _lastBenchmark;
            await Task.Run(() => DiagnosticBundle.ExportBundleZip(App.DataRoot, path, settings, config,
                benchmark, gitCommit: AliceHubBuildInfo.GitCommit));
            EngineLauncher.OpenInExplorer(Path.GetDirectoryName(path)!);
            App.MainAppWindow?.ShowBanner(path);
        }
        catch (Exception ex) { ReportFailure(ex); }
        finally { ExportButton.IsEnabled = true; }
    }

    private void RefreshShaderCacheSummary()
    {
        ShaderCacheStats stats = DeveloperConfig.GetShaderCacheStats(App.DataRoot);
        ShaderCacheSummaryText.Text = stats.FileCount > 0
            ? L($"{stats.FileCount} 项着色器缓存 · {stats.TotalBytes:N0} 字节",
                $"{stats.FileCount} cached shaders · {stats.TotalBytes:N0} bytes",
                $"{stats.FileCount} 件のシェーダーキャッシュ · {stats.TotalBytes:N0} バイト")
            : L("着色器缓存为空", "Shader cache is empty", "シェーダーキャッシュは空です");
    }

    private void ClearShaderCache_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            int removed = DeveloperConfig.ClearShaderCache(App.DataRoot);
            RefreshShaderCacheSummary();
            App.MainAppWindow?.ShowBanner(removed > 0
                ? L($"已清空 {removed} 项着色器缓存", $"Cleared {removed} cached shader(s)", $"シェーダーキャッシュを {removed} 件削除しました")
                : L("着色器缓存为空", "Shader cache is empty", "シェーダーキャッシュは空です"));
        }
        catch (Exception ex) { ReportFailure(ex); }
    }

    private void ClearLogs_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            App.Logger.ClearLogs();
            RefreshLiveStatus();
        }
        catch (Exception ex) { ReportFailure(ex); }
    }

    private async void Terminate_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            var dialog = new ContentDialog
            {
                XamlRoot = XamlRoot,
                Title = TerminateButton.Content,
                Content = L("强制终止引擎可能会丢失未保存的进度。", "Force-closing engines can lose unsaved progress.", "強制終了すると未保存の進行状況を失うことがあります。"),
                PrimaryButtonText = L("终止", "Terminate", "終了"),
                CloseButtonText = L("取消", "Cancel", "キャンセル"),
                DefaultButton = ContentDialogButton.Close,
            };
            if (await dialog.ShowAsync() != ContentDialogResult.Primary)
                return;
            int count = PerformanceBenchmark.TerminateEngineProcesses();
            App.MainAppWindow?.ShowBanner(L($"已终止 {count} 个引擎进程", $"Terminated {count} engine processes", $"{count} 件のエンジンを終了しました"));
            RefreshLiveStatus();
        }
        catch (Exception ex) { ReportFailure(ex); }
    }

    private async void TestError_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            var ex = new InvalidOperationException("Synthetic AliceHub diagnostic test error.");
            App.Logger.LogCrash("Developer test", ex);
            RefreshLiveStatus();
            await ShowTextAsync((string)TestErrorButton.Content, DiagnosticBundle.FormatErrorReport(
                "Developer test", ex, App.DataRoot, App.Settings, App.DevConfig, AliceHubBuildInfo.GitCommit));
        }
        catch (Exception ex) { ReportFailure(ex); }
    }

    private void Reset_Click(object sender, RoutedEventArgs e)
    {
        try
        {
            App.DevConfig = DeveloperConfig.Reset(App.DataRoot);
            LoadControls();
            RefreshEnvironment();
            RefreshLiveStatus();
        }
        catch (Exception ex) { ReportFailure(ex); }
    }

    private async void Run_Click(object sender, RoutedEventArgs e)
    {
        using var cancellation = new CancellationTokenSource();
        _benchmarkCancellation = cancellation;
        RunButton.IsEnabled = false;
        BenchmarkProgress.Value = 0;
        DrawChart();
        BenchmarkText.Text = L("正在运行基准测试…", "Running benchmark…", "ベンチマーク実行中…");
        string? benchmarkError = null;
        try
        {
            var progress = new Progress<double>(value =>
            {
                if (_benchmarkCancellation == cancellation && !cancellation.IsCancellationRequested)
                    BenchmarkProgress.Value = value * 100;
            });
            BenchmarkResult result = await PerformanceBenchmark.RunBenchmarkAsync(
                (BenchmarkPreset)PresetCombo.SelectedIndex, App.DevConfig.TargetFps, progress, cancellation.Token,
                baseDir: null, dataRoot: App.DataRoot, devConfig: App.DevConfig);
            cancellation.Token.ThrowIfCancellationRequested();
            PerformanceBenchmark.SaveLatest(App.DataRoot, result);
            _lastBenchmark = result;
            RefreshBenchmark();
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested) { }
        catch (Exception ex)
        {
            benchmarkError = ex.Message;
            ReportFailure(ex);
        }
        finally
        {
            _benchmarkCancellation = null;
            RunButton.IsEnabled = true;
            RefreshBenchmark();
            if (benchmarkError is not null)
                BenchmarkText.Text = benchmarkError;
        }
    }

    private void RefreshBenchmark()
    {
        BenchmarkProgress.Value = _lastBenchmark is null ? 0 : 100;
        if (_lastBenchmark is { } result)
        {
            FrameStats stats = result.Stats;
            string preset = (int)result.Preset >= 0 && (int)result.Preset < PresetCombo.Items.Count
                ? (string)PresetCombo.Items[(int)result.Preset] : result.Preset.ToString();
            BenchmarkText.Text = $"{preset} · {result.TargetFps} FPS · {result.CompletedAtUtc.ToLocalTime():g}\n" +
                $"{result.Backend}{(result.RendererName is null ? "" : $" · {result.RendererName}")}\n" +
                L($"得分 {result.Score:N1} · {stats.SampleCount} 帧 · 超预算 {stats.DroppedFrames} 帧",
                    $"Score {result.Score:N1} · {stats.SampleCount} frames · {stats.DroppedFrames} over budget",
                    $"スコア {result.Score:N1} · {stats.SampleCount} フレーム · 予算超過 {stats.DroppedFrames}") + "\n" +
                $"{stats.AvgFps:F1} FPS · 1% low {stats.OnePercentLowFps:F1} FPS\n" +
                $"ms: avg {stats.AvgFrameMs:F2} · min {stats.MinFrameMs:F2} · P95 {stats.P95FrameMs:F2} · " +
                $"P99 {stats.P99FrameMs:F2} · max {stats.MaxFrameMs:F2} · σ {stats.JitterMs:F2}";
        }
        else
        {
            BenchmarkText.Text = L("尚无基准测试结果", "No benchmark results yet", "ベンチマーク結果はまだありません");
        }
        DrawChart();
    }

    private void FrameChart_SizeChanged(object sender, SizeChangedEventArgs e) => DrawChart();

    private void DrawChart()
    {
        FrameChart.Children.Clear();
        LiveEngineTelemetry? live = _benchmarkCancellation is null ? _liveTelemetry : null;
        IReadOnlyList<double>? times = live?.RecentFrameTimesMs ?? _lastBenchmark?.FrameTimesMs;
        ChartTitle.Text = live is null
            ? L("基准帧时间 (ms) · 虚线为目标", "Benchmark frame time (ms) · dashed line is the target", "ベンチマークのフレーム時間 (ms) · 破線は目標")
            : L("游戏实时帧时间 (ms) · 虚线为目标", "Live game frame time (ms) · dashed line is the target", "ゲームのフレーム時間 (ms) · 破線は目標");
        if (times is not { Count: > 0 } || FrameChart.ActualWidth <= 0 || FrameChart.ActualHeight <= 0)
            return;

        double width = FrameChart.ActualWidth, height = FrameChart.ActualHeight;
        double target = 1000.0 / (live is null ? _lastBenchmark!.TargetFps : App.DevConfig.TargetFps);
        double scale = Math.Max(live?.MaxFrameMs ?? _lastBenchmark!.Stats.MaxFrameMs, target) * 1.1;
        double Y(double time) => height * (1 - Math.Clamp(time / scale, 0, 1));
        Brush accent = ChartTitle.Foreground;
        FrameChart.Children.Add(new Line
        {
            X2 = width, Y1 = Y(target), Y2 = Y(target), Stroke = accent,
            StrokeThickness = 1, StrokeDashArray = new DoubleCollection { 5, 4 }, Opacity = 0.65,
        });
        var line = new Polyline { Stroke = accent, StrokeThickness = 2, Points = new PointCollection() };
        for (int i = 0; i < times.Count; i++)
            line.Points.Add(new Windows.Foundation.Point(width * i / Math.Max(1, times.Count - 1), Y(times[i])));
        FrameChart.Children.Add(line);
    }

    private async Task ShowTextAsync(string title, string text)
    {
        if (XamlRoot is null)
            return;
        var dialog = new ContentDialog
        {
            XamlRoot = XamlRoot,
            Title = title,
            CloseButtonText = L("关闭", "Close", "閉じる"),
            Content = new ScrollViewer
            {
                MaxHeight = 420,
                Content = new TextBlock
                {
                    Text = text, FontFamily = new FontFamily("Consolas"),
                    TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true,
                },
            },
        };
        await dialog.ShowAsync();
    }

    private static void ReportFailure(Exception ex)
    {
        App.Logger.Log("ERROR", "Developer", ex.Message, ex);
        App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
    }
}
