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
    private const int ExtendedStyle = -20;
    private const int TransparentStyle = 0x20;
    private const int ToolbarHeight = 38;
    private readonly TextBlock _text;
    private readonly Window _toolbar = new();
    private readonly DispatcherQueueTimer _visibility;
    private readonly nint _handle;
    private readonly nint _toolbarHandle;
    private readonly int _processId;
    private readonly bool _showOriginal;
    private bool _locked;
    private bool _ended;
    private bool _placed;

    internal SubtitleWindow(int processId, TranslationSettings settings, Func<bool, Task> setPaused, Func<Task> retranslate,
        Action<bool> saveLocked)
    {
        _processId = processId;
        _showOriginal = settings.ShowOriginal;
        _handle = ConfigureWindow(this, settings.Opacity);
        _toolbarHandle = ConfigureWindow(_toolbar, settings.Opacity);

        _text = new TextBlock
        {
            FontSize = Math.Clamp(settings.FontSize, 11, 24), Foreground = new SolidColorBrush(Colors.White),
            TextWrapping = TextWrapping.Wrap, TextTrimming = TextTrimming.CharacterEllipsis, MaxLines = 5,
        };
        string lang = Strings.ResolveLanguage(App.Settings.Language);
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        var pause = MakeButton(T("暂停翻译", "Pause translation", "翻訳を一時停止"));
        var retry = MakeButton(T("重译当前句", "Retranslate line", "現在の文を再翻訳"));
        retry.IsEnabled = false;
        var toggleLock = MakeButton("");
        void UpdateLockLabel() => toggleLock.Content = _locked
            ? T("解锁位置", "Unlock position", "ロック解除")
            : T("锁定位置", "Lock position", "位置をロック");
        SetLocked(settings.Locked);
        UpdateLockLabel();
        toggleLock.Click += (_, _) =>
        {
            SetLocked(!_locked);
            UpdateLockLabel();
            saveLocked(_locked);
        };
        var status = new TextBlock { Foreground = new SolidColorBrush(Colors.White), FontSize = 12, Visibility = Visibility.Collapsed };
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
            status.Visibility = paused ? Visibility.Visible : Visibility.Collapsed;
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
        _toolbar.Content = new Border
        {
            Background = new SolidColorBrush(Colors.Black), Padding = new Thickness(12, 6, 12, 0),
            CornerRadius = new CornerRadius(10, 10, 0, 0),
            Child = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Children = { pause, retry, toggleLock } },
        };
        var surface = new Border
        {
            Background = new SolidColorBrush(Colors.Black), Padding = new Thickness(12, 6, 12, 6),
            CornerRadius = new CornerRadius(0, 0, 10, 10),
            Child = new StackPanel { Spacing = 3, Children = { status, _text } },
        };
        Content = surface;
        surface.PointerPressed += (_, e) =>
        {
            if (_locked || !e.GetCurrentPoint(surface).Properties.IsLeftButtonPressed)
                return;
            ReleaseCapture();
            SendMessage(_handle, 0x00A1, 2, 0);
            e.Handled = true;
        };
        AppWindow.Changed += (_, args) =>
        {
            if (_placed && !_ended && (args.DidPositionChange || args.DidSizeChange))
                PositionToolbar();
        };

        _visibility = DispatcherQueue.CreateTimer();
        _visibility.Interval = TimeSpan.FromMilliseconds(100);
        _visibility.Tick += (_, _) => UpdateVisibility();
        _visibility.Start();
        Closed += (_, _) =>
        {
            _ended = true;
            _visibility.Stop();
            _toolbar.Close();
        };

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

    private static nint ConfigureWindow(Window window, int opacity)
    {
        nint handle = WinRT.Interop.WindowNative.GetWindowHandle(window);
        window.Title = TranslationUi.Label;
        var presenter = (OverlappedPresenter)window.AppWindow.Presenter;
        presenter.SetBorderAndTitleBar(false, false);
        presenter.IsAlwaysOnTop = true;
        presenter.IsResizable = false;
        window.AppWindow.IsShownInSwitchers = false;
        const int layeredNoActivateToolWindow = 0x00080000 | 0x08000000 | 0x00000080;
        SetWindowLongPtr(handle, ExtendedStyle, GetWindowLongPtr(handle, ExtendedStyle) | layeredNoActivateToolWindow);
        SetLayeredWindowAttributes(handle, 0, (byte)(Math.Clamp(opacity, 35, 100) * 255 / 100), 2);
        return handle;
    }

    private void SetLocked(bool locked)
    {
        _locked = locked;
        nint style = GetWindowLongPtr(_handle, ExtendedStyle);
        SetWindowLongPtr(_handle, ExtendedStyle, locked ? style | TransparentStyle : style & ~TransparentStyle);
    }

    private void PositionToolbar()
    {
        if (!GetWindowRect(_handle, out var rect))
            return;
        int height = (int)(ToolbarHeight * GetDpiForWindow(_handle) / 96);
        _toolbar.AppWindow.MoveAndResize(new RectInt32(rect.Left, rect.Top - height, rect.Right - rect.Left, height));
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
        if (_text.Text.Length == 0 || gameModalInForeground ||
            (!gameInForeground && foreground != _handle && foreground != _toolbarHandle))
        {
            if (_toolbar.AppWindow.IsVisible)
                _toolbar.AppWindow.Hide();
            if (AppWindow.IsVisible)
                AppWindow.Hide();
            return;
        }

        if (!_placed && GetWindowRect(foreground, out var window))
        {
            uint dpi = GetDpiForWindow(_handle);
            int minWidth = (int)(350 * dpi / 96);
            int width = Math.Clamp(window.Right - window.Left - 36, minWidth, Math.Max(760, minWidth));
            int height = (int)((210 - ToolbarHeight) * dpi / 96);
            int toolbarHeight = (int)(ToolbarHeight * dpi / 96);
            AppWindow.MoveAndResize(new RectInt32(window.Left + (window.Right - window.Left - width) / 2,
                Math.Max(window.Top + toolbarHeight, window.Bottom - height - 36), width, height));
            PositionToolbar();
            _placed = true;
        }
        if (!AppWindow.IsVisible)
            AppWindow.Show(false);
        if (!_toolbar.AppWindow.IsVisible)
            _toolbar.AppWindow.Show(false);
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
