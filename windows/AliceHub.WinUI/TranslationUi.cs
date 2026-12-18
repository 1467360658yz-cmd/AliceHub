using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Security.Credentials;

namespace AliceHub.WinUI;

internal static class TranslationUi
{
    private static readonly object ActiveSessionsLock = new();
    private static readonly HashSet<ActiveSession> ActiveSessions = new();

    private sealed class ActiveSession
    {
        private readonly object _gate = new();
        private readonly object _endLock = new();
        private readonly CancellationTokenSource _end = new();
        private readonly CancellationToken _token;
        private SubtitleWindow? _overlay;
        private Task _listening = Task.CompletedTask;
        private Task? _finishTask;
        private int _finished;
        private bool _disposed;

        internal ActiveSession()
        {
            _token = _end.Token;
        }

        internal CancellationToken Token => _token;
        internal bool IsFinished => Volatile.Read(ref _finished) != 0;

        internal void SetListening(Task listening)
        {
            lock (_gate)
                _listening = listening;
        }

        internal bool TryAttachOverlay(SubtitleWindow overlay)
        {
            lock (_gate)
            {
                if (Volatile.Read(ref _finished) != 0)
                    return false;
                _overlay = overlay;
                return true;
            }
        }

        internal SubtitleWindow? GetOverlay()
        {
            lock (_gate)
                return _overlay;
        }

        private void CancelEndSafely()
        {
            lock (_endLock)
            {
                if (!_disposed && !_end.IsCancellationRequested)
                {
                    try { _end.Cancel(); }
                    catch (ObjectDisposedException) { }
                }
            }
        }

        private void DisposeEndSafely()
        {
            lock (_endLock)
            {
                if (!_disposed)
                {
                    _disposed = true;
                    _end.Dispose();
                }
            }
        }

        internal void CancelAndDismissNow()
        {
            Volatile.Write(ref _finished, 1);
            SubtitleWindow? overlay;
            lock (_gate)
            {
                overlay = _overlay;
                _overlay = null;
            }
            CancelEndSafely();
            overlay?.Dismiss();
        }

        internal Task FinishAsync(bool reportErrors)
        {
            lock (_gate)
            {
                _finishTask ??= FinishCoreAsync(reportErrors);
                return _finishTask;
            }
        }

        private async Task FinishCoreAsync(bool reportErrors)
        {
            try
            {
                Volatile.Write(ref _finished, 1);
                SubtitleWindow? overlay;
                Task listening;
                lock (_gate)
                {
                    overlay = _overlay;
                    _overlay = null;
                    listening = _listening;
                }
                CancelEndSafely();
                overlay?.Dismiss();
                try { await listening; }
                catch (OperationCanceledException) { }
                catch (Exception ex)
                {
                    if (reportErrors)
                        App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
                }
            }
            finally
            {
                UnregisterSession(this);
                DisposeEndSafely();
            }
        }
    }

    private static void RegisterSession(ActiveSession active)
    {
        lock (ActiveSessionsLock)
            ActiveSessions.Add(active);
    }

    private static void UnregisterSession(ActiveSession active)
    {
        lock (ActiveSessionsLock)
            ActiveSessions.Remove(active);
    }

    internal static void ShutdownAll()
    {
        ActiveSession[] snapshot;
        lock (ActiveSessionsLock)
        {
            snapshot = ActiveSessions.ToArray();
            ActiveSessions.Clear();
        }
        foreach (var active in snapshot)
        {
            try
            {
                active.CancelAndDismissNow();
                _ = active.FinishAsync(reportErrors: false);
            }
            catch { }
        }
    }

    private static string T(string zh, string en, string ja) =>
        Strings.T(Strings.ResolveLanguage(App.Settings.Language), zh, en, ja);
    internal static string Label => T("AI 翻译", "AI Translation", "AI 翻訳");
    private static string CredentialResource => "AliceHub:Translation:" +
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Path.GetFullPath(App.DataRoot).ToUpperInvariant())));

    private static PasswordCredential? ReadCredential(PasswordVault vault)
    {
        try { return vault.Retrieve(CredentialResource, "provider"); }
        catch (CryptographicException) { return null; }
        catch (Exception) { return null; }
    }

    private static string ReadKey()
    {
        try
        {
            var credential = ReadCredential(new PasswordVault());
            credential?.RetrievePassword();
            return credential?.Password ?? "";
        }
        catch (CryptographicException)
        {
            return "";
        }
        catch (Exception)
        {
            return "";
        }
    }

    private static void SaveKey(string key)
    {
        var vault = new PasswordVault();
        var old = ReadCredential(vault);
        if (key.Length > 0)
            vault.Add(new PasswordCredential(CredentialResource, "provider", key));
        else if (old is not null)
            vault.Remove(old);
    }

    private static ContentDialog Dialog(XamlRoot root, string title, StackPanel controls) => new()
    {
        XamlRoot = root, Title = title,
        Content = new ScrollViewer { Content = controls, MaxHeight = 520 },
        PrimaryButtonText = T("保存", "Save", "保存"),
        CloseButtonText = T("取消", "Cancel", "キャンセル"),
    };

    private static TextBox Field(string title, string value) => new() { Header = title, Text = value };
    private static NumberBox Number(string title, double value, double min, double max) =>
        new() { Header = title, Value = value, Minimum = min, Maximum = max, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact };

    internal static async Task EditGlobalAsync(XamlRoot root)
    {
        TranslationSettings settings = TranslationSettings.Load(App.DataRoot);
        var presetCombo = new ComboBox
        {
            Header = T("服务商预设", "Provider preset", "プロバイダープリセット"),
            HorizontalAlignment = HorizontalAlignment.Stretch,
        };
        var customPresetItem = new ComboBoxItem { Content = T("自定义", "Custom", "カスタム") };
        presetCombo.Items.Add(customPresetItem);
        ComboBoxItem selectedPresetItem = customPresetItem;
        TranslationProviderPreset? matchedPreset = TranslationProviderPresets.MatchEndpoint(settings.Endpoint);
        foreach (var preset in TranslationProviderPresets.All)
        {
            var item = new ComboBoxItem
            {
                Content = preset.RequiresApiKey
                    ? preset.Label
                    : $"{preset.Label} ({T("本地 · 免密钥", "Local · no key", "ローカル · キー不要")})",
                Tag = preset,
            };
            presetCombo.Items.Add(item);
            if (matchedPreset is not null && string.Equals(matchedPreset.Id, preset.Id, StringComparison.OrdinalIgnoreCase))
                selectedPresetItem = item;
        }
        presetCombo.SelectedItem = selectedPresetItem;

        var endpoint = Field(T("接口地址", "OpenAI-compatible endpoint", "OpenAI 互換 API の URL"), settings.Endpoint);
        var model = Field(T("模型", "Model", "モデル"), settings.Model);
        var key = new PasswordBox
        {
            Header = T("API 密钥", "API key", "API キー"),
            Password = ReadKey(),
            MaxLength = 256,
            PlaceholderText = matchedPreset is { RequiresApiKey: false }
                ? T("本地服务可留空", "Optional for local endpoint", "ローカル API では空欄可")
                : T("输入 API 密钥", "Enter API key", "API キーを入力"),
        };
        presetCombo.SelectionChanged += (_, _) =>
        {
            if ((presetCombo.SelectedItem as ComboBoxItem)?.Tag is TranslationProviderPreset preset)
            {
                endpoint.Text = preset.Endpoint;
                model.Text = preset.DefaultModel;
                key.PlaceholderText = preset.RequiresApiKey
                    ? T("输入 API 密钥", "Enter API key", "API キーを入力")
                    : T("本地服务可留空", "Optional for local endpoint", "ローカル API では空欄可");
            }
        };

        string currentDefaultTarget = TranslationSettings.DefaultTargetForLanguage(App.Settings.Language);
        var target = Field(
            T("目标语言（留空跟随应用语言）", "Target language (blank = follow app language)", "翻訳先の言語（空欄でアプリ言語に従う）"),
            settings.Target);
        target.PlaceholderText = T(
            $"留空跟随应用语言（当前：{currentDefaultTarget}）",
            $"Follow app language ({currentDefaultTarget})",
            $"アプリ言語に従う（現在：{currentDefaultTarget}）");
        var timeout = Number(T("超时（秒）", "Timeout (seconds)", "タイムアウト（秒）"), settings.TimeoutSeconds, 5, 60);
        var context = Number(T("上下文轮数", "Context turns", "文脈に含める発言数"), settings.ContextTurns, 0, 10);
        var temperature = Number(
            T("温度 (0.0–1.0)", "Temperature (0.0–1.0)", "温度 (0.0–1.0)"),
            TranslationSettings.ClampTemperature(settings.Temperature),
            TranslationSettings.MinTemperature,
            TranslationSettings.MaxTemperature);
        temperature.SmallChange = 0.1;
        temperature.LargeChange = 0.2;
        var prefetch = Number(
            T("预翻译行数 (0–32)", "Prefetch lookahead lines (0–32)", "先読み翻訳行数 (0–32)"),
            TranslationSettings.ClampPrefetchCount(settings.PrefetchCount),
            TranslationSettings.MinPrefetchCount,
            TranslationSettings.MaxPrefetchCount);
        var original = new CheckBox { Content = T("显示原文", "Show original text", "原文も表示"), IsChecked = settings.ShowOriginal };
        var transparent = new CheckBox { Content = T("透明字幕模式（仅显示译文）", "Transparent subtitle mode (translated text only)", "透明字幕モード（訳文のみ表示）"), IsChecked = settings.TransparentSubtitles };
        var opacity = Number(T("字幕不透明度 (%)", "Subtitle opacity (%)", "字幕の不透明度 (%)"), settings.Opacity, 35, 100);
        var size = Number(T("字幕字号", "Subtitle font size", "字幕の文字サイズ"), settings.FontSize, 11, 24);
        var locked = new CheckBox { Content = T("锁定字幕（鼠标穿透）", "Lock subtitles (click-through)", "字幕を固定（クリックを透過）"), IsChecked = settings.Locked };
        var test = new Button { Content = T("测试连接", "Test connection", "接続をテスト") };
        var clear = new Button { Content = T("清除翻译缓存", "Clear translation cache", "翻訳キャッシュを消去") };
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { test, clear } };
        var controls = new StackPanel
        {
            Spacing = 8,
            Children = { presetCombo, endpoint, model, key, target, timeout, context, temperature, prefetch, original, transparent, opacity, size, locked, buttons, status },
        };
        var dialog = Dialog(root, Label, controls);
        using var cancel = new CancellationTokenSource();

        TranslationSettings Read() => settings with
        {
            Endpoint = endpoint.Text.Trim(), Model = model.Text.Trim(), Target = target.Text.Trim(),
            TimeoutSeconds = double.IsNaN(timeout.Value) ? settings.TimeoutSeconds : (int)timeout.Value,
            ContextTurns = double.IsNaN(context.Value) ? settings.ContextTurns : (int)context.Value,
            Temperature = double.IsNaN(temperature.Value)
                ? settings.Temperature
                : TranslationSettings.ClampTemperature(temperature.Value),
            PrefetchCount = double.IsNaN(prefetch.Value)
                ? settings.PrefetchCount
                : TranslationSettings.ClampPrefetchCount((int)Math.Round(prefetch.Value)),
            ShowOriginal = original.IsChecked == true,
            TransparentSubtitles = transparent.IsChecked == true,
            Locked = locked.IsChecked == true,
            Opacity = double.IsNaN(opacity.Value) ? settings.Opacity : (int)opacity.Value,
            FontSize = double.IsNaN(size.Value) ? settings.FontSize : (int)size.Value,
        };

        test.Click += async (_, _) =>
        {
            test.IsEnabled = false;
            try
            {
                var client = new TranslationClient(App.DataRoot, "", Read(), new(), key.Password, appLanguage: App.Settings.Language);
                status.Text = await client.TestAsync(cancel.Token);
            }
            catch (OperationCanceledException)
            {
                if (!cancel.IsCancellationRequested)
                    status.Text = T("连接超时", "Connection timed out", "接続がタイムアウトしました");
            }
            catch (Exception ex) { status.Text = ex.Message; }
            finally { test.IsEnabled = true; }
        };
        clear.Click += (_, _) =>
        {
            try
            {
                string path = TranslationClient.CacheRoot(App.DataRoot);
                if (Directory.Exists(path))
                    Directory.Delete(path, true);
                status.Text = T("翻译缓存已清除", "Translation cache cleared", "翻訳キャッシュを消去しました");
            }
            catch (IOException ex) { status.Text = ex.Message; }
        };
        dialog.PrimaryButtonClick += (_, e) =>
        {
            try
            {
                var updated = Read();
                new TranslationClient(App.DataRoot, "", updated, new(), "").GetEndpoint();
                if (updated.Model.Length == 0)
                    throw new ArgumentException(T("请输入模型名称", "Enter a model name.", "モデル名を入力してください。"));
                SaveKey(key.Password.Trim());
                updated.Save(App.DataRoot);
            }
            catch (Exception ex) { status.Text = ex.Message; e.Cancel = true; }
        };
        await dialog.ShowAsync();
        await cancel.CancelAsync();
    }

    internal static async Task EditGameAsync(XamlRoot root, GameEntry game)
    {
        var settings = TranslationSettings.Load(App.DataRoot);
        var instanceId = GameTranslation.InstanceKey(game);
        var entry = settings.ForGame(instanceId);
        var mode = new ComboBox
        {
            Header = T("翻译模式（下次启动生效）", "Translation mode (next launch)", "翻訳モード（次回起動時）"),
            ItemsSource = new[] { T("关闭", "Off", "オフ"), T("字幕", "Subtitles", "字幕"), T("游戏内文字", "In-game text", "ゲーム内テキスト") },
            SelectedIndex = (int)entry.Mode,
        };
        var source = Field(T("源语言（auto 为自动）", "Source language (auto to detect)", "原文の言語（auto で自動判定）"), entry.Source);
        var target = Field(T("目标语言（留空使用全局设置）", "Target language (blank for global default)", "翻訳先（空欄で既定値）"), entry.Target);
        target.PlaceholderText = settings.ResolveEffectiveTarget(App.Settings.Language);
        var glossary = Field(T("词汇表", "Glossary", "用語集"), entry.Glossary);
        var prompt = Field(T("自定义提示", "Custom instructions", "カスタム指示"), entry.Instructions);
        var controls = new StackPanel { Spacing = 8, Children = { mode, source, target, glossary, prompt } };
        string displayTitle = game.GetDisplayTitle(Strings.ResolveLanguage(App.Settings.Language));
        if (await Dialog(root, $"{Label} · {displayTitle}", controls).ShowAsync() == ContentDialogResult.Primary)
        {
            settings.Games[instanceId] = new((TranslationMode)mode.SelectedIndex, source.Text.Trim(),
                target.Text.Trim(), glossary.Text.Trim(), prompt.Text.Trim());
            settings.Save(App.DataRoot);
        }
    }

    internal static void Launch(GameEntry game) => _ = LaunchWithSession(game);

    internal static EngineLauncher.EngineLaunchResult LaunchWithSession(GameEntry game)
    {
        if (!GameTranslation.Supports(game.Engine))
            return EngineLauncher.LaunchWithRuntimeSession(game, App.Settings, App.DataRoot);

        var settings = TranslationSettings.Load(App.DataRoot);
        var instanceId = GameTranslation.InstanceKey(game);
        var entry = settings.ForGame(instanceId);
        if (entry.Mode is not (TranslationMode.Subtitles or TranslationMode.InGame))
            return EngineLauncher.LaunchWithRuntimeSession(game, App.Settings, App.DataRoot);

        var client = new TranslationClient(App.DataRoot, instanceId, settings, entry, ReadKey(), appLanguage: App.Settings.Language);
        var session = new TranslationSession();
        var active = new ActiveSession();
        RegisterSession(active);
        var dispatcher = App.MainAppWindow?.DispatcherQueue;
        void ShowSubtitle(string source, string translation)
        {
            if (active.IsFinished)
                return;
            dispatcher?.TryEnqueue(() =>
            {
                if (!active.IsFinished)
                    active.GetOverlay()?.ShowLine(source, translation);
            });
        }

        EngineLauncher.EngineLaunchResult launchResult;
        try
        {
            launchResult = EngineLauncher.LaunchWithRuntimeSession(
                game,
                App.Settings,
                App.DataRoot,
                configureLaunch: info =>
                {
                    session.ConfigureLaunch(info, entry.Mode, settings.TimeoutSeconds);
                    active.SetListening(session.RunAsync(client, entry.Mode, ShowSubtitle, active.Token));
                });
        }
        catch
        {
            _ = active.FinishAsync(reportErrors: false);
            throw;
        }

        if (launchResult.FocusedExisting)
        {
            _ = active.FinishAsync(reportErrors: false);
            return launchResult;
        }

        _ = WatchAsync(launchResult.Process, launchResult.RunningState.ProcessId);
        return launchResult;

        async Task WatchAsync(Process gameProcess, int? trackedPid)
        {
            try
            {
                int? pid = trackedPid;
                if (!pid.HasValue)
                {
                    try { pid = gameProcess.Id; } catch { }
                }
                if (entry.Mode == TranslationMode.Subtitles && pid.HasValue && !active.IsFinished)
                {
                    var created = new SubtitleWindow(pid.Value, settings,
                        paused => active.IsFinished
                            ? Task.CompletedTask
                            : session.SetSubtitlePausedAsync(paused, client, ShowSubtitle, active.Token),
                        () => active.IsFinished
                            ? Task.CompletedTask
                            : session.RetranslateSubtitleAsync(client, ShowSubtitle, active.Token),
                        locked =>
                        {
                            try { (TranslationSettings.Load(App.DataRoot) with { Locked = locked }).Save(App.DataRoot); }
                            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                            {
                                App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
                            }
                        },
                        transparent =>
                        {
                            try { (TranslationSettings.Load(App.DataRoot) with { TransparentSubtitles = transparent }).Save(App.DataRoot); }
                            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                            {
                                App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
                            }
                        });
                    if (!active.TryAttachOverlay(created))
                        created.Dismiss();
                }
                try
                {
                    await gameProcess.WaitForExitAsync(active.Token);
                }
                catch (Exception ex) when (ex is ObjectDisposedException or InvalidOperationException or OperationCanceledException)
                {
                    // Process was already exited/disposed by RunningGameTracker, or app is shutting down.
                }
            }
            catch (Exception ex)
            {
                if (!active.IsFinished)
                    App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
            }
            finally
            {
                await active.FinishAsync(reportErrors: !active.IsFinished);
            }
        }
    }
}
