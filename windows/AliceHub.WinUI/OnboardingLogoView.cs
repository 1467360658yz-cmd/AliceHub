using System.Diagnostics;
using Microsoft.UI.Dispatching;
using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Microsoft.UI.Xaml.Shapes;
using SkiaSharp;
using Windows.Foundation;
using Windows.UI.ViewManagement;

namespace AliceHub.WinUI;

/// <summary>The Android 1750 ms pixel assembly, overshoot settle and sparkle intro.</summary>
internal sealed class OnboardingLogoView : Canvas
{
    private const double LogoSize = 112;
    private const double Inset = 29;
    private readonly List<Tile> _tiles = [];
    private readonly Canvas _logo = new() { Width = 170, Height = 170 };
    private readonly Canvas _glint = new() { Width = 170, Height = 170, Opacity = 0 };
    private readonly ScaleTransform _scale = new() { CenterX = 85, CenterY = 85 };
    private readonly Stopwatch _clock = new();
    private readonly DispatcherQueueTimer _timer;
    internal event Action<double>? Frame;

    private sealed record Tile(Image Image, TranslateTransform Offset, double Start, int X, int Y);

    internal OnboardingLogoView()
    {
        // Rendering can stop when every tile starts transparent. A UI timer keeps
        // the intro advancing even while WinUI has no visible frame to redraw.
        _timer = DispatcherQueue.CreateTimer();
        _timer.Interval = TimeSpan.FromMilliseconds(16);
        _timer.IsRepeating = true;
        _timer.Tick += (_, _) => Render();
        Width = Height = 170;
        IsHitTestVisible = false;
        _logo.RenderTransform = _scale;
        Children.Add(_logo);
        Children.Add(_glint);
        string path = System.IO.Path.Combine(AppContext.BaseDirectory, "Assets", "AliceHub.png");
        if (File.Exists(path))
        {
            var source = new BitmapImage(new Uri(path));
            using var bitmap = SKBitmap.Decode(path);
            if (bitmap is not null)
            {
                var random = new Random(42);
                double pixelScale = LogoSize / bitmap.Width;
                for (int y = 0; y < bitmap.Height; y += 16)
                for (int x = 0; x < bitmap.Width; x += 16)
                {
                    int right = Math.Min(x + 16, bitmap.Width), bottom = Math.Min(y + 16, bitmap.Height);
                    bool visible = false;
                    for (int row = y; row < bottom && !visible; row++)
                    for (int col = x; col < right; col++)
                        if (bitmap.GetPixel(col, row).Alpha != 0) { visible = true; break; }
                    if (!visible) continue;
                    var offset = new TranslateTransform();
                    var tile = new Image
                    {
                        Source = source, Width = LogoSize, Height = LogoSize,
                        Clip = new RectangleGeometry { Rect = new Rect(x * pixelScale, y * pixelScale,
                            (right - x) * pixelScale, (bottom - y) * pixelScale) },
                        RenderTransform = offset,
                    };
                    SetLeft(tile, Inset);
                    SetTop(tile, Inset);
                    _logo.Children.Add(tile);
                    _tiles.Add(new Tile(tile, offset, 360.0 * (x + y) / (bitmap.Width + bitmap.Height) + random.Next(125),
                        random.Next(-20, 21), random.Next(-20, 21)));
                }
            }
        }
    }

    internal void Play()
    {
        Stop();
        if (!new UISettings().AnimationsEnabled || _tiles.Count == 0)
        {
            Draw(1750);
            return;
        }
        Draw(0);
        _clock.Restart();
        _timer.Start();
    }

    internal void Stop()
    {
        _timer.Stop();
        _clock.Stop();
    }

    private void Render()
    {
        double time = Math.Min(1750, _clock.Elapsed.TotalMilliseconds);
        Draw(time);
        if (time >= 1750) Stop();
    }

    private static double Phase(double time, double start, double end) => Math.Clamp((time - start) / (end - start), 0, 1);

    private void Draw(double time)
    {
        foreach (var tile in _tiles)
        {
            double remaining = 1 - Phase(time, tile.Start, tile.Start + 450);
            tile.Image.Opacity = 1 - remaining * remaining;
            tile.Offset.X = tile.X * remaining * remaining;
            tile.Offset.Y = tile.Y * remaining * remaining;
        }
        double settle = Phase(time, 940, 1220) - 1;
        double overshoot = settle * settle * (3 * settle + 2); // Android OvershootInterpolator(2).
        _scale.ScaleX = _scale.ScaleY = time < 940 ? 1 : 1 + 0.14 * overshoot * Phase(time, 940, 990);
        double glint = Phase(time, 1140, 1390);
        double peak = glint is > 0 and < 1 ? 1 - Math.Abs(2 * glint - 1) : 0;
        _glint.Children.Clear();
        _glint.Opacity = peak;
        if (peak > 0)
        {
            double pixel = LogoSize / 38, arm = pixel * (1 + 2 * peak);
            double cx = 85 + .48 * LogoSize, cy = 85 - .46 * LogoSize;
            Sparkle(cx - arm, cy - pixel, arm * 2, pixel * 2, Colors.DimGray);
            Sparkle(cx - pixel, cy - arm, pixel * 2, arm * 2, Colors.DimGray);
            Sparkle(cx - arm, cy - pixel / 2, arm * 2, pixel, Colors.White);
            Sparkle(cx - pixel / 2, cy - arm, pixel, arm * 2, Colors.White);
        }
        Frame?.Invoke(time);
    }

    private void Sparkle(double x, double y, double width, double height, Windows.UI.Color color)
    {
        var rect = new Rectangle { Width = width, Height = height, Fill = new SolidColorBrush(color) };
        SetLeft(rect, x);
        SetTop(rect, y);
        _glint.Children.Add(rect);
    }
}
