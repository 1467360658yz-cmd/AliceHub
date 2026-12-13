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

    private static string Conflicts(int count) => $"{count} {(count == 1 ? "conflict" : "conflicts")}";
}
