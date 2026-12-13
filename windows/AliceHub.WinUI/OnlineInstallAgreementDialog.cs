using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI;

public static class OnlineInstallAgreementDialog
{
    private static bool _showing;

    public static async Task<bool> ShowAsync(XamlRoot xamlRoot, string? language = null)
    {
        if (_showing)
            return false;

        OnlineInstallAgreementContent agreement = OnlineInstallConsent.GetAgreementContent(language);
        var dialog = new ContentDialog
        {
            XamlRoot = xamlRoot,
            RequestedTheme = (xamlRoot.Content as FrameworkElement)?.RequestedTheme ?? ElementTheme.Default,
            Title = agreement.Title,
            PrimaryButtonText = agreement.AgreeButtonText,
            CloseButtonText = agreement.DeclineButtonText,
            DefaultButton = ContentDialogButton.Close,
            Content = new ScrollViewer
            {
                MaxHeight = 380,
                Content = new TextBlock
                {
                    Text = agreement.Body,
                    TextWrapping = TextWrapping.Wrap,
                    IsTextSelectionEnabled = true,
                    LineHeight = 22,
                },
            },
        };

        _showing = true;
        try { return await dialog.ShowAsync() == ContentDialogResult.Primary; }
        finally { _showing = false; }
    }

    public static async Task<bool> PromptAndApplyAsync(XamlRoot xamlRoot, bool persistOnDecline = true)
    {
        if (_showing)
            return false;

        AppSettings settings = App.Settings;
        string dataRoot = App.DataRoot;
        bool agreed = await ShowAsync(xamlRoot, settings.Language);
        if (!ReferenceEquals(settings, App.Settings))
            return false;

        if (agreed || persistOnDecline)
        {
            OnlineInstallConsent.ApplyDecision(settings, dataRoot, agreed);
            App.MainAppWindow?.ApplyOnlineFeaturesState();
        }
        return agreed;
    }
}
