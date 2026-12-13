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
    private static string T(string zh, string en, string ja) =>
        Strings.T(Strings.ResolveLanguage(App.Settings.Language), zh, en, ja);
    internal static string Label => T("AI 翻译", "AI Translation", "AI 翻訳");
    private static string CredentialResource => "AliceHub:Translation:" +
        Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(Path.GetFullPath(App.DataRoot).ToUpperInvariant())));

    private static PasswordCredential? ReadCredential(PasswordVault vault)
    {
        try { return vault.Retrieve(CredentialResource, "provider"); }
        catch (Exception ex) when (ex.HResult == unchecked((int)0x80070490)) { return null; }
    }

    private static string ReadKey()
    {
        var credential = ReadCredential(new PasswordVault());
        credential?.RetrievePassword();
        return credential?.Password ?? "";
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
        var endpoint = Field(T("接口地址", "OpenAI-compatible endpoint", "OpenAI 互換 API の URL"), settings.Endpoint);
        var model = Field(T("模型", "Model", "モデル"), settings.Model);
        var key = new PasswordBox { Header = T("API 密钥", "API key", "API キー"), Password = ReadKey(), MaxLength = 256 };
        var target = Field(T("目标语言", "Target language", "翻訳先の言語"), settings.Target);
        var timeout = Number(T("超时（秒）", "Timeout (seconds)", "タイムアウト（秒）"), settings.TimeoutSeconds, 5, 60);
        var context = Number(T("上下文轮数", "Context turns", "文脈に含める発言数"), settings.ContextTurns, 0, 10);
        var original = new CheckBox { Content = T("显示原文", "Show original text", "原文も表示"), IsChecked = settings.ShowOriginal };
        var opacity = Number(T("字幕不透明度 (%)", "Subtitle opacity (%)", "字幕の不透明度 (%)"), settings.Opacity, 35, 100);
        var size = Number(T("字幕字号", "Subtitle font size", "字幕の文字サイズ"), settings.FontSize, 11, 24);
        var locked = new CheckBox { Content = T("锁定字幕（鼠标穿透）", "Lock subtitles (click-through)", "字幕を固定（クリックを透過）"), IsChecked = settings.Locked };
        var test = new Button { Content = T("测试连接", "Test connection", "接続をテスト") };
        var clear = new Button { Content = T("清除翻译缓存", "Clear translation cache", "翻訳キャッシュを消去") };
        var status = new TextBlock { TextWrapping = TextWrapping.Wrap };
        var buttons = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { test, clear } };
        var controls = new StackPanel { Spacing = 8, Children = { endpoint, model, key, target, timeout, context, original, opacity, size, locked, buttons, status } };
        var dialog = Dialog(root, Label, controls);
        using var cancel = new CancellationTokenSource();

        TranslationSettings Read() => settings with
        {
            Endpoint = endpoint.Text.Trim(), Model = model.Text.Trim(), Target = target.Text.Trim(),
            TimeoutSeconds = double.IsNaN(timeout.Value) ? settings.TimeoutSeconds : (int)timeout.Value,
            ContextTurns = double.IsNaN(context.Value) ? settings.ContextTurns : (int)context.Value,
            ShowOriginal = original.IsChecked == true, Locked = locked.IsChecked == true,
            Opacity = double.IsNaN(opacity.Value) ? settings.Opacity : (int)opacity.Value,
            FontSize = double.IsNaN(size.Value) ? settings.FontSize : (int)size.Value,
        };

        test.Click += async (_, _) =>
        {
            test.IsEnabled = false;
            try
            {
                var client = new TranslationClient(App.DataRoot, "", Read(), new(), key.Password);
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
                if (updated.Model.Length == 0 || updated.Target.Length == 0)
                    throw new ArgumentException(T("请输入模型和目标语言", "Enter a model and target language.", "モデルと翻訳先を入力してください。"));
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

        var client = new TranslationClient(App.DataRoot, instanceId, settings, entry, ReadKey());
        var session = new TranslationSession();
        var end = new CancellationTokenSource();
        int finished = 0;
        SubtitleWindow? overlay = null;
        var dispatcher = App.MainAppWindow?.DispatcherQueue;
        Task listening = Task.CompletedTask;
        void ShowSubtitle(string source, string translation)
        {
            dispatcher?.TryEnqueue(() =>
            {
                if (Volatile.Read(ref finished) == 0)
                    overlay?.ShowLine(source, translation);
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
                    listening = session.RunAsync(client, entry.Mode, ShowSubtitle, end.Token);
                });
        }
        catch
        {
            _ = FinishAsync();
            throw;
        }

        if (launchResult.FocusedExisting)
        {
            _ = FinishAsync();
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
                if (entry.Mode == TranslationMode.Subtitles && pid.HasValue)
                    overlay = new SubtitleWindow(pid.Value, settings,
                        paused => session.SetSubtitlePausedAsync(paused, client, ShowSubtitle, end.Token),
                        () => session.RetranslateSubtitleAsync(client, ShowSubtitle, end.Token),
                        locked =>
                        {
                            try { (TranslationSettings.Load(App.DataRoot) with { Locked = locked }).Save(App.DataRoot); }
                            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
                            {
                                App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
                            }
                        });
                try
                {
                    await gameProcess.WaitForExitAsync();
                }
                catch (Exception ex) when (ex is ObjectDisposedException or InvalidOperationException)
                {
                    // Process was already exited/disposed by RunningGameTracker.
                }
            }
            catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }
            finally { await FinishAsync(); }
        }

        async Task FinishAsync()
        {
            Volatile.Write(ref finished, 1);
            await end.CancelAsync();
            overlay?.Dismiss();
            try { await listening; }
            catch (Exception ex) { App.MainAppWindow?.ShowBanner(ex.Message, isError: true); }
            finally { end.Dispose(); }
        }
    }
}
