using AliceHub.Core;
using Microsoft.UI.Xaml;

namespace AliceHub.WinUI.Pages;

internal static class GameSettingsActions
{
    internal static IEnumerable<(string Label, RoutedEventHandler Click)> ForInstance(
        GameEntry game, FrameworkElement owner, Action reload)
    {
        yield return (App.T("MOD 管理", "Manage MODs", "MOD 管理"), ShowOverlay(patch: false));
        if (SupportsPatch(game))
            yield return (App.T("无码补丁", "Uncensored Patch", "無修正パッチ"), ShowOverlay(patch: true));
        yield return (App.T("字体与编码", "Fonts & Encoding", "フォントと文字コード"),
            Show(root => App.MainAppWindow is { } window
                ? GameFontEncodingDialog.ShowAsync(game, root, window.WindowHandle)
                : Task.CompletedTask));
        yield return (InputProfileDialog.Title, Show(root => InputProfileDialog.ShowAsync(root, game)));
        if (GameTranslation.Supports(game.Engine))
            yield return (TranslationUi.Label, Show(root => TranslationUi.EditGameAsync(root, game)));

        RoutedEventHandler ShowOverlay(bool patch) => Show(async root =>
        {
            await OverlayDialog.ShowAsync(game, root, patch);
            if (owner.IsLoaded)
                reload();
        });

        RoutedEventHandler Show(Func<XamlRoot, Task> showDialog) => async (_, _) =>
        {
            // The details page builds its buttons before it has a XamlRoot.
            if (owner.XamlRoot is not { } root)
                return;
            try
            {
                await showDialog(root);
            }
            catch (Exception ex)
            {
                App.Logger.Log("ERROR", "GameSettings", $"Could not configure {game.Title}", ex);
                App.MainAppWindow?.ShowBanner(ex.Message, isError: true);
            }
        };
    }

    private static bool SupportsPatch(GameEntry game)
    {
        try { return OverlayCatalog.HasUncensoredPatch(OverlayCatalog.IdentifyGame(game)); }
        catch (IOException) { return false; }
        catch (UnauthorizedAccessException) { return false; }
    }
}
