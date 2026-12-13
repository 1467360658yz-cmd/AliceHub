using System.Runtime.InteropServices;
using Microsoft.UI;
using Microsoft.UI.Dispatching;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;
using AliceHub.Core;

namespace AliceHub.WinUI;

internal sealed class SubtitleWindow : Window
{
    private readonly TextBlock _text;
    private readonly DispatcherQueueTimer _visibility;
    private readonly nint _handle;
    private readonly int _processId;
    private readonly bool _showOriginal;
    private readonly bool _locked;
    private bool _ended;
    private bool _placed;

    internal SubtitleWindow(int processId, TranslationSettings settings, Func<bool, Task> setPaused, Func<Task> retranslate)
    {
        _processId = processId;
        _showOriginal = settings.ShowOriginal;
        _locked = settings.Locked;
        _handle = WinRT.Interop.WindowNative.GetWindowHandle(this);
        Title = TranslationUi.Label;
        var presenter = (OverlappedPresenter)AppWindow.Presenter;
        presenter.SetBorderAndTitleBar(false, false);
        presenter.IsAlwaysOnTop = true;
        presenter.IsResizable = false;
        AppWindow.IsShownInSwitchers = false;

        _text = new TextBlock
        {
            FontSize = Math.Clamp(settings.FontSize, 11, 24), Foreground = new SolidColorBrush(Colors.White),
            TextWrapping = TextWrapping.Wrap, TextTrimming = TextTrimming.CharacterEllipsis, MaxLines = 5,
        };
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        var content = new StackPanel { Spacing = 6 };
        if (!settings.Locked)
        {
            var pause = MakeButton(T("暂停翻译", "Pause translation", "翻訳を一時停止"));
            var retry = MakeButton(T("重译当前句", "Retranslate line", "現在の文を再翻訳"));
            retry.IsEnabled = false;
            var status = new TextBlock { Foreground = new SolidColorBrush(Colors.White), FontSize = 12 };
            var toolbar = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Children = { pause, retry } };
            content.Children.Add(toolbar);
            content.Children.Add(status);
            bool paused = false;
            bool retrying = false;
            void UpdateRetry() => retry.IsEnabled = !paused && !retrying && _text.Text.Length != 0;
            _text.RegisterPropertyChangedCallback(TextBlock.TextProperty, (_, _) => UpdateRetry());
            pause.Click += async (_, _) =>
            {
                paused = !paused;
                pause.Content = paused
                    ? T("继续翻译", "Resume translation", "翻訳を再開")
                    : T("暂停翻译", "Pause translation", "翻訳を一時停止");
                status.Text = paused ? T("已暂停", "Paused", "一時停止") : "";
                UpdateRetry();
                await setPaused(paused);
            };
            retry.Click += async (_, _) =>
            {
                retrying = true;
                UpdateRetry();
                try { await retranslate(); }
                finally
                {
                    retrying = false;
                    UpdateRetry();
                }
            };
        }
        content.Children.Add(_text);
        var surface = new Border
        {
            Background = new SolidColorBrush(Colors.Black), Child = content,
            Padding = new Thickness(12, 6, 12, 6), CornerRadius = new CornerRadius(10),
        };
        Content = surface;
        if (!settings.Locked)
            _text.PointerPressed += (_, e) =>
            {
                if (!e.GetCurrentPoint(surface).Properties.IsLeftButtonPressed)
                    return;
                ReleaseCapture();
                SendMessage(_handle, 0x00A1, 2, 0);
                e.Handled = true;
            };

        const int exStyle = -20;
        nint flags = GetWindowLongPtr(_handle, exStyle);
        flags |= 0x00080000 | 0x08000000 | 0x00000080;
        if (settings.Locked)
            flags |= 0x00000020;
        SetWindowLongPtr(_handle, exStyle, flags);
        SetLayeredWindowAttributes(_handle, 0, (byte)(Math.Clamp(settings.Opacity, 35, 100) * 255 / 100), 2);

        _visibility = DispatcherQueue.CreateTimer();
        _visibility.Interval = TimeSpan.FromMilliseconds(100);
        _visibility.Tick += (_, _) => UpdateVisibility();
        _visibility.Start();
        Closed += (_, _) => { _ended = true; _visibility.Stop(); };

        static Button MakeButton(string label) => new()
        {
            Content = label,
            Foreground = new SolidColorBrush(Colors.White),
            Background = new SolidColorBrush(ColorHelper.FromArgb(42, 255, 255, 255)),
            BorderThickness = new Thickness(0),
            CornerRadius = new CornerRadius(8),
            FontSize = 12,
            Padding = new Thickness(8, 4, 8, 4),
        };
    }

    internal void ShowLine(string source, string translated)
    {
        if (_ended)
            return;
        _text.Text = translated.Length == 0 ? source :
            _showOriginal ? translated + "\n" + source : translated;
        UpdateVisibility();
    }

    internal void Dismiss()
    {
        if (!_ended)
            Close();
    }

    private void UpdateVisibility()
    {
        nint foreground = GetForegroundWindow();
        GetWindowThreadProcessId(foreground, out uint processId);
        const uint ownerWindow = 4;
        bool gameInForeground = processId == _processId;
        nint owner = gameInForeground ? GetWindow(foreground, ownerWindow) : 0;
        bool gameModalInForeground = owner != 0 && !IsWindowEnabled(owner);
        if (_text.Text.Length == 0 || gameModalInForeground || (!gameInForeground && foreground != _handle))
        {
            if (AppWindow.IsVisible)
                AppWindow.Hide();
            return;
        }

        if (!_placed && GetWindowRect(foreground, out var window))
        {
            uint dpi = GetDpiForWindow(_handle);
            int minWidth = _locked ? 220 : Math.Min((int)(250 * dpi / 96), 760);
            int width = Math.Clamp(window.Right - window.Left - 36, minWidth, 760);
            int height = (int)((_locked ? 155 : 210) * dpi / 96);
            AppWindow.MoveAndResize(new RectInt32(window.Left + (window.Right - window.Left - width) / 2,
                Math.Max(window.Top, window.Bottom - height - 36), width, height));
            _placed = true;
        }
        if (!AppWindow.IsVisible)
            AppWindow.Show(false);
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern nint GetWindow(nint hwnd, uint command);
    [DllImport("user32.dll")] private static extern bool IsWindowEnabled(nint hwnd);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd, out uint processId);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(nint hwnd);
    [DllImport("user32.dll")] private static extern bool GetWindowRect(nint hwnd, out Rect rect);
    [DllImport("user32.dll")] private static extern bool ReleaseCapture();
    [DllImport("user32.dll", EntryPoint = "SendMessageW")] private static extern nint SendMessage(nint hwnd, uint msg, nint wParam, nint lParam);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] private static extern nint GetWindowLongPtr(nint hwnd, int index);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] private static extern nint SetWindowLongPtr(nint hwnd, int index, nint value);
    [DllImport("user32.dll")] private static extern bool SetLayeredWindowAttributes(nint hwnd, uint key, byte alpha, uint flags);
}
