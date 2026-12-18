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
    private readonly Border _surface;
    private readonly Border _toolbarBorder;
    private readonly TextBlock _text;
    private readonly TextBlock _status;
    private readonly Button _pauseButton;
    private readonly Button _retryButton;
    private readonly Button _toggleTransparentButton;
    private readonly Button _toggleLockButton;
    private readonly Button _exitTransparentButton;
    private readonly Window _toolbar = new();
    private readonly DispatcherQueueTimer _visibility;
    private readonly nint _handle;
    private readonly nint _toolbarHandle;
    private readonly int _processId;
    private readonly int _opacity;
    private readonly bool _showOriginal;
    private readonly string _lang;
    private bool _locked;
    private bool _transparent;
    private bool _paused;
    private bool _ended;
    private bool _toolbarClosed;
    private bool _placed;
    private string _lastSource = "";
    private string _lastTranslated = "";

    internal SubtitleWindow(int processId, TranslationSettings settings, Func<bool, Task> setPaused, Func<Task> retranslate,
        Action<bool> saveLocked, Action<bool> saveTransparent)
    {
        _processId = processId;
        _opacity = Math.Clamp(settings.Opacity, 35, 100);
        _showOriginal = settings.ShowOriginal;
        _transparent = settings.TransparentSubtitles;
        _lang = Strings.ResolveLanguage(App.Settings.Language);
        _handle = ConfigureWindow(this, _opacity);
        _toolbarHandle = ConfigureWindow(_toolbar, _opacity);

        _text = new TextBlock
        {
            FontSize = Math.Clamp(settings.FontSize, 11, 24), Foreground = new SolidColorBrush(Colors.White),
            TextWrapping = TextWrapping.Wrap, TextTrimming = TextTrimming.CharacterEllipsis, MaxLines = 5,
        };
        _pauseButton = MakeButton(T("暂停翻译", "Pause translation", "翻訳を一時停止"));
        _retryButton = MakeButton(T("重译当前句", "Retranslate line", "現在の文を再翻訳"));
        _retryButton.IsEnabled = false;
        _toggleTransparentButton = MakeButton("");
        _toggleLockButton = MakeButton("");
        _exitTransparentButton = MakeCompactButton(T("退出透明", "Show bar", "バー表示"));

        void UpdateLockLabel() => _toggleLockButton.Content = _locked
            ? T("解锁位置", "Unlock position", "ロック解除")
            : T("锁定位置", "Lock position", "位置をロック");

        void ToggleTransparent()
        {
            _transparent = !_transparent;
            ApplyVisualState();
            RenderCurrentLine();
            if (_placed)
                PositionToolbar();
            UpdateVisibility();
            saveTransparent(_transparent);
        }

        SetLocked(settings.Locked);
        UpdateLockLabel();
        _toggleLockButton.Click += (_, _) =>
        {
            SetLocked(!_locked);
            UpdateLockLabel();
            ApplyVisualState();
            if (_placed)
                PositionToolbar();
            UpdateVisibility();
            saveLocked(_locked);
        };
        _toggleTransparentButton.Click += (_, _) => ToggleTransparent();
        _exitTransparentButton.Click += (_, _) => ToggleTransparent();

        _status = new TextBlock { Foreground = new SolidColorBrush(Colors.White), FontSize = 12, Visibility = Visibility.Collapsed };
        bool retrying = false;
        void UpdateRetry() => _retryButton.IsEnabled = !_paused && !retrying && _lastSource.Length != 0;
        _text.RegisterPropertyChangedCallback(TextBlock.TextProperty, (_, _) => UpdateRetry());
        _pauseButton.Click += async (_, _) =>
        {
            if (_ended)
                return;
            _paused = !_paused;
            _pauseButton.Content = _paused
                ? T("继续翻译", "Resume translation", "翻訳を再開")
                : T("暂停翻译", "Pause translation", "翻訳を一時停止");
            _status.Text = _paused ? T("已暂停", "Paused", "一時停止") : "";
            _status.Visibility = _paused && !_transparent ? Visibility.Visible : Visibility.Collapsed;
            UpdateRetry();
            try
            {
                await setPaused(_paused);
            }
            catch (ObjectDisposedException) { }
            catch (OperationCanceledException) { }
            catch (Exception) { }
        };
        _retryButton.Click += async (_, _) =>
        {
            if (_ended)
                return;
            retrying = true;
            UpdateRetry();
            try
            {
                await retranslate();
            }
            catch (ObjectDisposedException) { }
            catch (OperationCanceledException) { }
            catch (Exception) { }
            finally
            {
                retrying = false;
                if (!_ended)
                    UpdateRetry();
            }
        };

        _toolbarBorder = new Border
        {
            Background = new SolidColorBrush(Colors.Black), Padding = new Thickness(12, 6, 12, 0),
            CornerRadius = new CornerRadius(10, 10, 0, 0),
            Child = new StackPanel
            {
                Orientation = Orientation.Horizontal,
                Spacing = 6,
                Children = { _pauseButton, _retryButton, _toggleTransparentButton, _toggleLockButton },
            },
        };
        _toolbar.Content = _toolbarBorder;

        var bodyGrid = new Grid { ColumnSpacing = 6 };
        bodyGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        bodyGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var textStack = new StackPanel { Spacing = 3, Children = { _status, _text } };
        Grid.SetColumn(textStack, 0);
        Grid.SetColumn(_exitTransparentButton, 1);
        bodyGrid.Children.Add(textStack);
        bodyGrid.Children.Add(_exitTransparentButton);

        _surface = new Border
        {
            Background = new SolidColorBrush(Colors.Black), Padding = new Thickness(12, 6, 12, 6),
            CornerRadius = new CornerRadius(0, 0, 10, 10),
            Child = bodyGrid,
        };
        Content = _surface;
        ApplyVisualState();

        _surface.PointerPressed += (_, e) =>
        {
            if (_locked || !e.GetCurrentPoint(_surface).Properties.IsLeftButtonPressed)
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
            try { _visibility.Stop(); } catch { }
            CloseToolbarSafely();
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

        static Button MakeCompactButton(string label) => new()
        {
            Content = label,
            Foreground = new SolidColorBrush(Colors.White),
            Background = new SolidColorBrush(ColorHelper.FromArgb(48, 255, 255, 255)),
            BorderThickness = new Thickness(0),
            CornerRadius = new CornerRadius(8),
            FontSize = 11,
            Padding = new Thickness(7, 2, 7, 2),
            VerticalAlignment = VerticalAlignment.Top,
            Visibility = Visibility.Collapsed,
        };
    }

    private string T(string zh, string en, string ja) => Strings.T(_lang, zh, en, ja);

    private static byte OpacityToAlpha(int opacityPercent) =>
        (byte)(Math.Clamp(opacityPercent, 35, 100) * 255 / 100);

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
        SetLayeredWindowAttributes(handle, 0, OpacityToAlpha(opacity), 2);
        return handle;
    }

    private void ApplyVisualState()
    {
        if (_transparent)
        {
            byte alpha = OpacityToAlpha(Math.Min(_opacity, 52));
            SetLayeredWindowAttributes(_handle, 0, alpha, 2);
            SetLayeredWindowAttributes(_toolbarHandle, 0, alpha, 2);
            var subtleColor = ColorHelper.FromArgb(140, 12, 12, 16);
            _surface.Background = new SolidColorBrush(subtleColor);
            _surface.CornerRadius = new CornerRadius(10);
            _surface.Padding = new Thickness(10, 4, 8, 4);
            _toolbarBorder.Background = new SolidColorBrush(subtleColor);
            _toolbarBorder.CornerRadius = new CornerRadius(10);
            _toolbarBorder.Padding = new Thickness(6, 4, 6, 4);
            _pauseButton.Visibility = Visibility.Collapsed;
            _retryButton.Visibility = Visibility.Collapsed;
            _toggleLockButton.Visibility = Visibility.Collapsed;
            _toggleTransparentButton.Content = T("退出透明", "Show bar", "バー表示");
            _exitTransparentButton.Visibility = _locked ? Visibility.Collapsed : Visibility.Visible;
            _status.Visibility = Visibility.Collapsed;
        }
        else
        {
            byte alpha = OpacityToAlpha(_opacity);
            SetLayeredWindowAttributes(_handle, 0, alpha, 2);
            SetLayeredWindowAttributes(_toolbarHandle, 0, alpha, 2);
            _surface.Background = new SolidColorBrush(Colors.Black);
            _surface.CornerRadius = new CornerRadius(0, 0, 10, 10);
            _surface.Padding = new Thickness(12, 6, 12, 6);
            _toolbarBorder.Background = new SolidColorBrush(Colors.Black);
            _toolbarBorder.CornerRadius = new CornerRadius(10, 10, 0, 0);
            _toolbarBorder.Padding = new Thickness(12, 6, 12, 0);
            _pauseButton.Visibility = Visibility.Visible;
            _retryButton.Visibility = Visibility.Visible;
            _toggleLockButton.Visibility = Visibility.Visible;
            _toggleTransparentButton.Content = T("透明模式", "Transparent", "透明モード");
            _exitTransparentButton.Visibility = Visibility.Collapsed;
            _status.Visibility = _paused ? Visibility.Visible : Visibility.Collapsed;
        }
    }

    private void RenderCurrentLine()
    {
        if (_lastSource.Length == 0 && _lastTranslated.Length == 0)
        {
            _text.Text = "";
            return;
        }
        if (_lastTranslated.Length == 0)
            _text.Text = _lastSource;
        else if (_transparent || !_showOriginal)
            _text.Text = _lastTranslated;
        else
            _text.Text = _lastTranslated + "\n" + _lastSource;
    }

    private void SetLocked(bool locked)
    {
        _locked = locked;
        nint style = GetWindowLongPtr(_handle, ExtendedStyle);
        SetWindowLongPtr(_handle, ExtendedStyle, locked ? style | TransparentStyle : style & ~TransparentStyle);
    }

    private void PositionToolbar()
    {
        if (_ended || !GetWindowRect(_handle, out var rect))
            return;
        uint dpi = GetDpiForWindow(_handle);
        int height = (int)(ToolbarHeight * dpi / 96);
        int fullWidth = rect.Right - rect.Left;
        if (_transparent)
        {
            int compactWidth = Math.Min(fullWidth, (int)(116 * dpi / 96));
            _toolbar.AppWindow.MoveAndResize(new RectInt32(rect.Right - compactWidth, rect.Top - height, compactWidth, height));
        }
        else
        {
            _toolbar.AppWindow.MoveAndResize(new RectInt32(rect.Left, rect.Top - height, fullWidth, height));
        }
    }

    internal void ShowLine(string source, string translated)
    {
        if (_ended)
            return;
        _lastSource = source;
        _lastTranslated = translated;
        RenderCurrentLine();
        UpdateVisibility();
    }

    private void CloseToolbarSafely()
    {
        if (_toolbarClosed)
            return;
        _toolbarClosed = true;
        try { _toolbar.Close(); } catch { }
    }

    internal void Dismiss()
    {
        if (_ended)
            return;
        void CloseNow()
        {
            if (_ended)
                return;
            _ended = true;
            try { _visibility.Stop(); } catch { }
            CloseToolbarSafely();
            try { Close(); } catch { }
        }
        if (DispatcherQueue.HasThreadAccess)
            CloseNow();
        else
            DispatcherQueue.TryEnqueue(CloseNow);
    }

    private void UpdateVisibility()
    {
        if (_ended)
            return;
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
        bool showToolbar = !_transparent || _locked;
        if (showToolbar)
        {
            if (!_toolbar.AppWindow.IsVisible)
                _toolbar.AppWindow.Show(false);
        }
        else if (_toolbar.AppWindow.IsVisible)
        {
            _toolbar.AppWindow.Hide();
        }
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
