using AliceHub.Core;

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
    public static string Unavailable => T("当前版本尚未接入存档同步服务。", "The save sync service is not available in this build.",
        "このビルドではセーブ同期サービスを利用できません。");
    public static string Failed(Exception error) => T($"WebDAV 失败：{error.Message}",
        $"WebDAV failed: {error.Message}", $"WebDAV に失敗しました：{error.Message}");
    public static string Summary(WebDavSyncResult result) => T(
        $"WebDAV：上传 {result.Uploaded}，下载 {result.Downloaded}，冲突 {result.Conflicts}。",
        $"WebDAV: {result.Uploaded} uploaded, {result.Downloaded} downloaded, {result.Conflicts} conflicts.",
        $"WebDAV：アップロード {result.Uploaded}、ダウンロード {result.Downloaded}、競合 {result.Conflicts}。");
}
