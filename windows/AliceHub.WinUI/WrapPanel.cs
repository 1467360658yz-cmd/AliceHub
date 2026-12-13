using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Windows.Foundation;

namespace AliceHub.WinUI;

/// <summary>
/// Lightweight horizontal wrap panel for badge chips so secondary pills wrap cleanly
/// onto the next line instead of clipping against adjacent card controls.
/// </summary>
public sealed class WrapPanel : Panel
{
    public double HorizontalSpacing { get; set; } = 6;
    public double VerticalSpacing { get; set; } = 4;

    protected override Size MeasureOverride(Size availableSize)
    {
        double maxWidth = double.IsInfinity(availableSize.Width) ? double.MaxValue : availableSize.Width;
        double lineWidth = 0;
        double lineHeight = 0;
        double totalWidth = 0;
        double totalHeight = 0;
        bool hasVisibleInLine = false;

        foreach (UIElement child in Children)
        {
            if (child.Visibility == Visibility.Collapsed)
                continue;

            child.Measure(new Size(maxWidth, availableSize.Height));
            Size desired = child.DesiredSize;
            double spacing = hasVisibleInLine ? HorizontalSpacing : 0;

            if (hasVisibleInLine && lineWidth + spacing + desired.Width > maxWidth)
            {
                totalWidth = Math.Max(totalWidth, lineWidth);
                totalHeight += lineHeight + VerticalSpacing;
                lineWidth = desired.Width;
                lineHeight = desired.Height;
            }
            else
            {
                lineWidth += spacing + desired.Width;
                lineHeight = Math.Max(lineHeight, desired.Height);
                hasVisibleInLine = true;
            }
        }

        if (hasVisibleInLine)
        {
            totalWidth = Math.Max(totalWidth, lineWidth);
            totalHeight += lineHeight;
        }

        return new Size(totalWidth, totalHeight);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        double x = 0;
        double y = 0;
        double lineHeight = 0;
        bool hasVisibleInLine = false;

        foreach (UIElement child in Children)
        {
            if (child.Visibility == Visibility.Collapsed)
                continue;

            Size desired = child.DesiredSize;
            double spacing = hasVisibleInLine ? HorizontalSpacing : 0;

            if (hasVisibleInLine && x + spacing + desired.Width > finalSize.Width + 0.5)
            {
                x = 0;
                y += lineHeight + VerticalSpacing;
                lineHeight = 0;
                spacing = 0;
            }

            x += spacing;
            double arrangeWidth = Math.Min(desired.Width, Math.Max(0, finalSize.Width - x));
            child.Arrange(new Rect(x, y, arrangeWidth, desired.Height));
            x += arrangeWidth;
            lineHeight = Math.Max(lineHeight, desired.Height);
            hasVisibleInLine = true;
        }

        return finalSize;
    }
}
