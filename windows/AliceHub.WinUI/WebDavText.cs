using AliceHub.Core;
using Microsoft.UI.Xaml.Controls;

namespace AliceHub.WinUI;

internal static class WebDavText
{
    public static string T(string zh, string en, string ja) =>
        Strings.T(Strings.ResolveLanguage(App.Settings.Language), zh, en, ja);

    public static string Title => T("WebDAV 存档同步", "WebDAV Save Sync", "WebDAV セーブ同期");
    public static string Sync => T("立即同步", "Sync Now", "今すぐ同期");
    public static string Automatic => T("自动同步", "Auto Sync", "自動同期");
    public static string Configure => T("请先在设置中启用 WebDAV 并填写服务器地址。",
        "Enable WebDAV and enter a server address in Settings first.",
        "先に設定で WebDAV を有効にしてサーバーアドレスを入力してください。");
    public static string Unavailable => UnavailableMessage(App.Language);
    public static string UnavailableMessage(string lang) => Strings.T(lang,
        "当前版本尚未接入存档同步服务。", "The save sync service is not available in this build.",
        "このビルドではセーブ同期サービスを利用できません。");
    public static string Failed(Exception error) => WebDavSyncStatus.FailureMessage(App.Language, error);
    public static void ShowStatus(WebDavSyncStatus status) =>
        App.MainAppWindow?.ShowBanner(status.Message, status.Severity switch
        {
            WebDavStatusSeverity.Success => InfoBarSeverity.Success,
            WebDavStatusSeverity.Warning => InfoBarSeverity.Warning,
            WebDavStatusSeverity.Error => InfoBarSeverity.Error,
            _ => InfoBarSeverity.Informational,
        });
}
