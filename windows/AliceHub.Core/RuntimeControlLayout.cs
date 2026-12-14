using System.Drawing;

namespace AliceHub.Core;

public static class RuntimeControlLayout
{
    // XAML uses logical units. AppWindow positions, sizes and the work area use screen pixels.
    public static Rectangle Fit(Rectangle workArea, int x, int y, uint dpi, bool compact)
    {
        double scale = dpi == 0 ? 1 : dpi / 96.0;
        int width = Math.Min(workArea.Width, (int)Math.Round((compact ? 400 : 480) * scale));
        int height = Math.Min(workArea.Height, (int)Math.Round((compact ? 136 : 720) * scale));
        return new Rectangle(
            Math.Clamp(x, workArea.Left, workArea.Right - width),
            Math.Clamp(y, workArea.Top, workArea.Bottom - height),
            width, height);
    }
}
