using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI;

internal static class GameCardLayout
{
    private const double MinimumCardWidth = 300;
    private const double CardGap = 14;

    public static void Resize(GridView cards, double width)
    {
        if (width <= CardGap || cards.ItemsPanelRoot is not ItemsWrapGrid panel)
            return;

        int columns = Math.Max(1, (int)((width + CardGap) / (MinimumCardWidth + CardGap)));
        panel.MaximumRowsOrColumns = columns;
        panel.ItemWidth = Math.Floor(width / columns);
    }
}
