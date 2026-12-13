using System.Runtime.InteropServices;
using AliceHub.Core;
using Microsoft.UI;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Shapes;
using Windows.Foundation;
using Windows.Graphics;

namespace AliceHub.WinUI;

internal sealed class PerfHudWindow : Window
{
    private readonly TextBlock _engine = TextLine();
    private readonly TextBlock _fps = TextLine();
    private readonly TextBlock _frameTimes = TextLine();
    private readonly Polyline _sparkline = new()
    {
        Stroke = new SolidColorBrush(Colors.LightSkyBlue), StrokeThickness = 1.5,
    };
    private RectInt32? _placement;
    private LiveEngineTelemetry? _lastFrame;

    internal PerfHudWindow()
    {
        Title = App.T("实时性能", "Live performance", "リアルタイム性能");
        var presenter = (OverlappedPresenter)AppWindow.Presenter;
        presenter.SetBorderAndTitleBar(false, false);
        presenter.IsAlwaysOnTop = true;
        presenter.IsResizable = false;
        AppWindow.IsShownInSwitchers = false;
        var chart = new Canvas { Height = 24 };
        chart.Children.Add(_sparkline);
        Content = new Border
        {
            Background = new SolidColorBrush(Colors.Black),
            Padding = new Thickness(12, 8, 12, 8),
            Child = new StackPanel { Spacing = 3, Children = { _engine, _fps, _frameTimes, chart } },
        };

        nint hwnd = WinRT.Interop.WindowNative.GetWindowHandle(this);
        const int exStyle = -20;
        const int layered = 0x00080000, noActivate = 0x08000000, transparent = 0x00000020, toolWindow = 0x00000080;
        SetWindowLongPtr(hwnd, exStyle, GetWindowLongPtr(hwnd, exStyle) | layered | noActivate | transparent | toolWindow);
        SetLayeredWindowAttributes(hwnd, 0, 225, 2);
    }

    internal static (nint Window, ProcessPerfSnapshot Process)? FindForegroundGame(IReadOnlyList<ProcessPerfSnapshot> processes)
    {
        nint foreground = GetForegroundWindow();
        if (foreground == 0)
            return null;
        GetWindowThreadProcessId(foreground, out uint foregroundPid);
        if (processes.FirstOrDefault(process => process.Pid == foregroundPid) is not { } game)
            return null;

        nint window = 0;
        EnumWindows((hwnd, _) =>
        {
            const uint owner = 4;
            if (hwnd != foreground || GetWindow(hwnd, owner) != 0 || !IsWindowVisible(hwnd) || IsIconic(hwnd) ||
                !GetClientRect(hwnd, out var client) || client.Right <= 0 || client.Bottom <= 0)
                return true;
            window = hwnd;
            return false;
        }, 0);
        return window == 0 ? null : (window, game);
    }

    internal void Hide()
    {
        if (AppWindow.IsVisible)
            AppWindow.Hide();
    }

    internal void Update(nint gameWindow, ProcessPerfSnapshot game, LiveEngineTelemetry? live)
    {
        var origin = new ClientPoint();
        var dpi = GetDpiForWindow(gameWindow);
        if (GetForegroundWindow() != gameWindow || !IsWindowVisible(gameWindow) || IsIconic(gameWindow) ||
            !GetClientRect(gameWindow, out var client) || !ClientToScreen(gameWindow, ref origin) ||
            client.Right <= 0 || client.Bottom <= 0 || dpi == 0)
        {
            Hide();
            return;
        }

        int Px(int dip) => (int)Math.Round(dip * dpi / 96.0);
        int width = Math.Min(Px(340), client.Right);
        int height = Math.Min(Px(110), client.Bottom);
        var bounds = new RectInt32(origin.X + Math.Min(Px(12), client.Right - width),
            origin.Y + Math.Min(Px(12), client.Bottom - height), width, height);
        if (!_placement.Equals(bounds))
        {
            AppWindow.MoveAndResize(bounds);
            _placement = bounds;
        }

        if (live is null)
        {
            _engine.Text = game.Name;
            _fps.Text = App.T("暂无实时帧数据", "No fresh frame samples", "最新のフレーム測定なし");
            _frameTimes.Text = "";
            _sparkline.Points.Clear();
        }
        else if (_lastFrame?.Pid != live.Pid || _lastFrame.UpdatedAtUtc != live.UpdatedAtUtc)
        {
            _engine.Text = $"{live.Engine} · {live.Renderer}";
            _fps.Text = $"{live.Fps:F1} FPS · 1% low {live.OnePercentLowFps:F1} FPS";
            _frameTimes.Text = $"ms: avg {live.AvgFrameMs:F2} · P95 {live.P95FrameMs:F2} · max {live.MaxFrameMs:F2}";
            var points = new PointCollection();
            var samples = live.RecentFrameTimesMs;
            double scale = Math.Max(live.MaxFrameMs, 1);
            for (int i = 0; i < samples.Count; i++)
                points.Add(new Point(314.0 * i / Math.Max(1, samples.Count - 1), 23 - 21 * Math.Clamp(samples[i] / scale, 0, 1)));
            _sparkline.Points = points;
        }
        _lastFrame = live;

        if (!AppWindow.IsVisible)
            AppWindow.Show(false);
    }

    private static TextBlock TextLine() => new()
    {
        FontSize = 12, Foreground = new SolidColorBrush(Colors.White),
        TextTrimming = TextTrimming.CharacterEllipsis,
    };

    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd, out uint processId);
    [DllImport("user32.dll")] private static extern uint GetDpiForWindow(nint hwnd);
    private delegate bool EnumWindowsProc(nint hwnd, nint parameter);
    [StructLayout(LayoutKind.Sequential)]
    private struct ClientRect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    private struct ClientPoint { public int X, Y; }
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsProc callback, nint parameter);
    [DllImport("user32.dll")] private static extern nint GetWindow(nint hwnd, uint command);
    [DllImport("user32.dll")] private static extern bool IsWindowVisible(nint hwnd);
    [DllImport("user32.dll")] private static extern bool IsIconic(nint hwnd);
    [DllImport("user32.dll")] private static extern bool GetClientRect(nint hwnd, out ClientRect rect);
    [DllImport("user32.dll")] private static extern bool ClientToScreen(nint hwnd, ref ClientPoint point);
    [DllImport("user32.dll", EntryPoint = "GetWindowLongPtrW")] private static extern nint GetWindowLongPtr(nint hwnd, int index);
    [DllImport("user32.dll", EntryPoint = "SetWindowLongPtrW")] private static extern nint SetWindowLongPtr(nint hwnd, int index, nint value);
    [DllImport("user32.dll")] private static extern bool SetLayeredWindowAttributes(nint hwnd, uint key, byte alpha, uint flags);
}
