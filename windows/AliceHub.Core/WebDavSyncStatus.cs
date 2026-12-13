using System.Net;
using System.Xml;

namespace AliceHub.Core;

public enum WebDavStatusSeverity { Informational, Success, Warning, Error }

public sealed record WebDavSyncStatus(string Message, WebDavStatusSeverity Severity)
{
    public static WebDavSyncStatus ForResult(string lang, WebDavSyncResult result) => new(
        Strings.T(lang,
            $"WebDAV：上传 {result.Uploaded}，下载 {result.Downloaded}，冲突 {result.Conflicts}。",
            $"WebDAV: {result.Uploaded} uploaded, {result.Downloaded} downloaded, {Conflicts(result.Conflicts)}.",
            $"WebDAV：アップロード {result.Uploaded}、ダウンロード {result.Downloaded}、競合 {result.Conflicts}。"),
        result.Conflicts > 0 ? WebDavStatusSeverity.Warning : WebDavStatusSeverity.Success);

    public static WebDavSyncStatus ForBatch(string lang, IReadOnlyList<WebDavGameSyncResult> results)
    {
        if (results.Count == 0)
            return new(Strings.T(lang, "没有可同步的游戏实例。", "No game instances to sync.",
                "同期対象のゲームがありません。"), WebDavStatusSeverity.Informational);

        int skipped = results.Count(result => result.SkippedBusy);
        int failed = results.Count - skipped - results.Count(result => result.Summary is not null);
        int conflicts = results.Sum(result => result.Summary?.Conflicts ?? 0);
        return new(Strings.T(lang,
            $"WebDAV：处理 {results.Count} 个游戏，跳过 {skipped}，失败 {failed}，冲突 {conflicts}。",
            $"WebDAV: {results.Count} {(results.Count == 1 ? "game" : "games")} processed, {skipped} skipped, {failed} failed, {Conflicts(conflicts)}.",
            $"WebDAV：処理したゲーム {results.Count}、スキップ {skipped}、失敗 {failed}、競合 {conflicts}。"),
            failed > 0 ? WebDavStatusSeverity.Error : skipped > 0 || conflicts > 0
                ? WebDavStatusSeverity.Warning : WebDavStatusSeverity.Success);
    }

    public static WebDavSyncStatus ForBatch(string lang, WebDavBatchResult batch)
    {
        var completed = ForBatch(lang, batch.Games);
        if (batch.Cancelled)
        {
            var cancelled = Cancelled(lang);
            return batch.Games.Count == 0 ? cancelled : cancelled with { Message = $"{cancelled.Message} {completed.Message}" };
        }
        if (batch.RemoteOnly.Count == 0)
            return completed;
        int count = batch.RemoteOnly.Count;
        string discovered = Strings.T(lang, $"发现 {count} 个仅远端存档目录。",
            $"Found {count} remote-only save {(count == 1 ? "collection" : "collections")}.",
            $"リモートにのみあるセーブフォルダー {count} 件を検出しました。");
        return completed with { Message = batch.Games.Count == 0 ? discovered : $"{completed.Message} {discovered}" };
    }

    public static WebDavSyncStatus Skipped(string lang) => new(
        Strings.T(lang, "已跳过：游戏正在运行或存档正在使用。", "Skipped: game running or saves in use.",
            "スキップ：ゲームが実行中、またはセーブを使用中です。"), WebDavStatusSeverity.Warning);

    public static WebDavSyncStatus Cancelled(string lang) => new(
        Strings.T(lang, "WebDAV 同步已取消。", "WebDAV sync canceled.", "WebDAV 同期をキャンセルしました。"),
        WebDavStatusSeverity.Informational);

    public static string ForGame(string lang, WebDavGameSyncResult result) => result.Summary is { } summary
        ? ForResult(lang, summary).Message
        : result.SkippedBusy ? Skipped(lang).Message : FailureMessage(lang, result.Failure);

    public static string FailureMessage(string lang, Exception? error)
    {
        string T(string zh, string en, string ja) => Strings.T(lang, zh, en, ja);
        return error switch
        {
            WebDavAmbiguousCollectionException =>
                T("WebDAV 存档目录归属不明确。未同步；请取回到独立文件夹。",
                    "WebDAV save collection ownership is ambiguous. Sync skipped; retrieve to a separate folder.",
                    "WebDAV セーブフォルダーの対応先が不明確です。同期をスキップしました。別フォルダーに取得してください。"),
            HttpRequestException { StatusCode: HttpStatusCode.Unauthorized or HttpStatusCode.Forbidden } http =>
                T($"WebDAV 访问被拒绝（HTTP {(int)http.StatusCode.GetValueOrDefault()}）。请检查账号和权限。",
                    $"WebDAV access was denied (HTTP {(int)http.StatusCode.GetValueOrDefault()}). Check your account and permissions.",
                    $"WebDAV へのアクセスが拒否されました（HTTP {(int)http.StatusCode.GetValueOrDefault()}）。アカウントと権限を確認してください。"),
            HttpRequestException { StatusCode: HttpStatusCode.Conflict or HttpStatusCode.PreconditionFailed } =>
                T("WebDAV 发生冲突。请检查远程存档后重试。",
                    "WebDAV reported a conflict. Check the remote save and try again.",
                    "WebDAV で競合が発生しました。リモートのセーブを確認して再試行してください。"),
            OperationCanceledException or TimeoutException or
                HttpRequestException { StatusCode: HttpStatusCode.RequestTimeout or HttpStatusCode.GatewayTimeout } =>
                T("WebDAV 请求超时。请检查连接后重试。",
                    "The WebDAV request timed out. Check your connection and try again.",
                    "WebDAV リクエストがタイムアウトしました。接続を確認して再試行してください。"),
            HttpRequestException { StatusCode: { } code } =>
                T($"WebDAV 服务器返回 HTTP {(int)code}。请检查服务器设置后重试。",
                    $"The WebDAV server returned HTTP {(int)code}. Check the server settings and try again.",
                    $"WebDAV サーバーが HTTP {(int)code} を返しました。サーバー設定を確認して再試行してください。"),
            HttpRequestException =>
                T("无法连接 WebDAV。请检查网络和服务器地址。",
                    "Could not connect to WebDAV. Check the network and server address.",
                    "WebDAV に接続できませんでした。ネットワークとサーバーアドレスを確認してください。"),
            XmlException or IOException { Message: "Expected a WebDAV multistatus response."
                or "Invalid WebDAV multistatus response." or "WebDAV could not read the properties of a save file."
                or "WebDAV did not list the requested collection." } =>
                T("WebDAV 服务器未返回有效的文件列表。请确认地址指向 WebDAV 目录。",
                    "The WebDAV server did not return a valid file listing. Check that the address points to a WebDAV collection.",
                    "WebDAV サーバーが有効なファイル一覧を返しませんでした。アドレスが WebDAV フォルダーを指しているか確認してください。"),
            IOException { Message: "Remote save changed during download." } =>
                T("远程存档在下载期间发生变化。请重试同步。",
                    "The remote save changed during download. Try syncing again.",
                    "ダウンロード中にリモートのセーブが変更されました。再同期してください。"),
            ArgumentException =>
                T("WebDAV 设置无效。请检查服务器地址和远程目录。",
                    "The WebDAV settings are invalid. Check the server address and remote folder.",
                    "WebDAV の設定が無効です。サーバーアドレスとリモートフォルダーを確認してください。"),
            UnauthorizedAccessException =>
                T("无法访问存档。请检查文件夹权限。",
                    "Could not access the saves. Check the folder permissions.",
                    "セーブにアクセスできませんでした。フォルダーの権限を確認してください。"),
            _ => T("WebDAV 操作失败。请检查存档和 WebDAV 设置后重试。",
                "The WebDAV operation failed. Check the saves and WebDAV settings, then try again.",
                "WebDAV の操作に失敗しました。セーブと WebDAV の設定を確認して再試行してください。"),
        };
    }

    private static string Conflicts(int count) => $"{count} {(count == 1 ? "conflict" : "conflicts")}";
}
