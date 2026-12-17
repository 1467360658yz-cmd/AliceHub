using AliceHub.Core;
using Microsoft.UI.Xaml;

namespace AliceHub.WinUI.Pages;

internal static class GameSettingsActions
{
    internal static IEnumerable<(string Label, RoutedEventHandler Click)> ForInstance(
        GameEntry game, FrameworkElement owner, Action reload)
    {
        foreach (var action in ForLocalFiles(game, owner, reload))
            yield return action;
        foreach (var action in ForGameTools(game, owner, reload))
            yield return action;
    }

    internal static IEnumerable<(string Label, RoutedEventHandler Click)> ForLocalFiles(
        GameEntry game, FrameworkElement owner, Action reload)
    {
        yield return (App.T("MOD 管理", "Manage MODs", "MOD 管理"), ShowOverlay(game, owner, reload, patch: false));
        if (SupportsPatch(game))
            yield return (App.T("无码补丁", "Uncensored Patch", "無修正パッチ"), ShowOverlay(game, owner, reload, patch: true));
        yield return (App.T("字体与编码", "Fonts & Encoding", "フォントと文字コード"),
            Show(game, owner, root => App.MainAppWindow is { } window
                ? GameFontEncodingDialog.ShowAsync(game, root, window.WindowHandle)
                : Task.CompletedTask));
    }

    internal static IEnumerable<(string Label, RoutedEventHandler Click)> ForGameTools(
        GameEntry game, FrameworkElement owner, Action reload)
    {
        yield return (InputProfileDialog.Title, Show(game, owner, root => InputProfileDialog.ShowAsync(root, game)));
        if (GameTranslation.Supports(game.Engine))
            yield return (TranslationUi.Label, Show(game, owner, root => TranslationUi.EditGameAsync(root, game)));
    }

    private static RoutedEventHandler ShowOverlay(GameEntry game, FrameworkElement owner, Action reload, bool patch) =>
        Show(game, owner, async root =>
        {
            await OverlayDialog.ShowAsync(game, root, patch);
            if (owner.IsLoaded)
                reload();
        });

    private static RoutedEventHandler Show(
        GameEntry game, FrameworkElement owner, Func<XamlRoot, Task> showDialog) => async (_, _) =>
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

    private static bool SupportsPatch(GameEntry game)
    {
        try { return OverlayCatalog.HasUncensoredPatch(OverlayCatalog.IdentifyGame(game)); }
        catch (IOException) { return false; }
        catch (UnauthorizedAccessException) { return false; }
    }
}
