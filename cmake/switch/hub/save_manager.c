#include "allcg_saves.h"
#include "hub.h"
#include "online_download.h"
#include "platform.h"
#include "save_store.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define SAVE_SCREEN "saves.manager"
#define SAVE_CONFIRM "saves.confirm"
#define SAVE_PROGRESS "saves.operation"

static const char *allcg_action_label(void)
{
    return hub_tr("在线全CG存档", "オンライン全CGセーブ", "Online All-CG Saves");
}

static void format_bytes(char out[32], uint64_t bytes)
{
    if (bytes >= UINT64_C(1048576))
        snprintf(out, 32, "%.2f MiB", (double)bytes / 1048576.0);
    else if (bytes >= UINT64_C(1024))
        snprintf(out, 32, "%.1f KiB", (double)bytes / 1024.0);
    else
        snprintf(out, 32, "%u B", (unsigned)bytes);
}

static const char *save_op_label(HubSaveOp op)
{
    switch (op) {
    case HUB_SAVE_PREPARE: return hub_tr("准备存档同步目录", "セーブ用フォルダーを準備", "Prepare folders");
    case HUB_SAVE_IMPORT: return hub_tr("导入存档", "セーブをインポート", "Import saves");
    case HUB_SAVE_EXPORT: return hub_tr("导出原始存档", "元のセーブをエクスポート", "Export original saves");
    case HUB_SAVE_EXPORT_PC: return hub_tr("导出 PC 兼容存档", "PC互換セーブをエクスポート", "Export PC-compatible saves");
    case HUB_SAVE_BACKUP: return hub_tr("创建存档备份", "バックアップを作成", "Create backup");
    case HUB_SAVE_RESTORE: return hub_tr("恢复最新备份", "最新バックアップを復元", "Restore latest backup");
    case HUB_SAVE_SYNC: return hub_tr("双向同步新增存档", "新規ファイルを双方向同期", "Sync new files both ways");
    case HUB_SAVE_PULL: return hub_tr("从同步目录拉取", "同期フォルダーから取得", "Pull from sync folder");
    case HUB_SAVE_PUSH: return hub_tr("推送到同步目录", "同期フォルダーへ送信", "Push to sync folder");
    default: return "";
    }
}

static const char *save_op_folder(HubSaveOp op)
{
    switch (op) {
    case HUB_SAVE_PREPARE: return "Import / Sync";
    case HUB_SAVE_IMPORT: return "Import";
    case HUB_SAVE_EXPORT: return "SaveData";
    case HUB_SAVE_EXPORT_PC: return "PC_SaveData";
    case HUB_SAVE_BACKUP:
    case HUB_SAVE_RESTORE: return "Backups";
    case HUB_SAVE_SYNC:
    case HUB_SAVE_PULL:
    case HUB_SAVE_PUSH: return "Sync";
    default: return NULL;
    }
}

static const char *save_op_confirmation(HubSaveOp op)
{
    switch (op) {
    case HUB_SAVE_IMPORT:
        return hub_tr("合并导入的存档？现有存档会先自动备份。",
                      "インポートしたセーブを統合しますか？既存ファイルは先にバックアップされます。",
                      "Merge imported saves? Existing files are backed up first.");
    case HUB_SAVE_EXPORT:
        return hub_tr("替换 SaveData 导出目录中的文件？",
                      "SaveData エクスポートフォルダーを上書きしますか？",
                      "Replace the SaveData export folder?");
    case HUB_SAVE_EXPORT_PC:
        return hub_tr("替换 PC_SaveData 导出目录中的文件？",
                      "PC_SaveData エクスポートフォルダーを上書きしますか？",
                      "Replace the PC_SaveData export folder?");
    case HUB_SAVE_RESTORE:
        return hub_tr("替换当前全部存档？现有存档会先自动备份。",
                      "現在のセーブをすべて置き換えますか？既存ファイルは先にバックアップされます。",
                      "Replace all active saves? Existing files are backed up first.");
    case HUB_SAVE_SYNC:
        return hub_tr("双向复制缺失文件？内容不同的文件将保持不变。",
                      "不足ファイルを双方向コピーしますか？差分ファイルはそのまま保持されます。",
                      "Copy missing files both ways? Different files are left untouched.");
    case HUB_SAVE_PULL:
        return hub_tr("用同步目录的文件覆盖同名存档？当前存档会先备份。",
                      "同期フォルダーのファイルで上書きしますか？現在のセーブは先にバックアップされます。",
                      "Use sync copies for matching files? Active saves are backed up first.");
    case HUB_SAVE_PUSH:
        return hub_tr("用当前存档覆盖同步目录中的同名文件？",
                      "現在のセーブで同期フォルダー内の同名ファイルを上書きしますか？",
                      "Use active saves for matching files in the sync folder?");
    default:
        return NULL;
    }
}

static struct {
    HubGame game;
    HubSaveOp op;
    bool is_allcg;
    HubAllCgPack allcg_pack;
    pthread_t thread;
    HubLifecycleNode lifecycle;
    atomic_bool cancel, done;
    bool running, exit_locked;
} job;

static struct {
    HubGame game;
    pthread_t thread;
    atomic_bool cancel, done;
    bool running, exit_locked, stale;
    bool result_ok;
    HubAllCgPack result_pack;
} allcg_lookup;

static struct {
    char instance_id[HUB_ID_SIZE];
    bool probed;
    bool available;
    HubAllCgPack pack;
    char subtitle[128];
} allcg_ui;

static HubSaveOp pending;
static bool pending_allcg;
static HubAllCgPack pending_pack;

static const char *active_job_label(void)
{
    return job.is_allcg ? allcg_action_label() : save_op_label(job.op);
}

static bool job_stopping(void *unused)
{
    (void)unused;
    return atomic_load(&job.cancel);
}

static void job_report(void *unused, uint64_t present, uint64_t received)
{
    (void)unused;
    (void)received;
    static uint64_t last_ns;
    uint64_t now = hub_monotonic_ns();
    if (now >= last_ns && now - last_ns < UINT64_C(100000000) && present < job.allcg_pack.size)
        return;
    last_ns = now;
    HubProgress progress = {.id = SAVE_PROGRESS, .state = HUB_PROGRESS_ACTIVE};
    snprintf(progress.title, sizeof(progress.title), "%s", allcg_action_label());
    if (job.allcg_pack.size > 0) {
        uint64_t clamped = present <= job.allcg_pack.size ? present : job.allcg_pack.size;
        progress.permille = (unsigned)((clamped * 1000) / job.allcg_pack.size);
        snprintf(progress.detail, sizeof(progress.detail),
                 hub_tr("正在下载并校验全CG存档（%u%%）…",
                        "全CGセーブをダウンロード中（%u%%）…",
                        "Downloading All-CG saves (%u%%)..."),
                 progress.permille / 10);
    } else {
        snprintf(progress.detail, sizeof(progress.detail), "%s",
                 hub_tr("正在下载并校验全CG存档…", "全CGセーブをダウンロード・検証中…", "Downloading & verifying All-CG saves..."));
    }
    hub_progress_publish(&progress);
}

static void *work(void *unused)
{
    (void)unused;
    HubProgress progress = {.id = SAVE_PROGRESS, .state = HUB_PROGRESS_ACTIVE};
    snprintf(progress.title, sizeof(progress.title), "%s", active_job_label());
    if (job.is_allcg) {
        snprintf(progress.detail, sizeof(progress.detail), "%s",
                 hub_tr("正在下载并校验全CG存档…", "全CGセーブをダウンロード・検証中…", "Downloading & verifying All-CG saves..."));
        hub_progress_publish(&progress);
        char err[160] = "";
        int installed = 0;
        bool ok = false;
        if (!hub_online_access_enabled()) {
            snprintf(err, sizeof(err), "%s",
                     hub_tr("在线访问未开启。", "オンラインアクセスが無効です。", "Online access is disabled."));
        } else if (!hub_socket_acquire()) {
            snprintf(err, sizeof(err), "%s",
                     hub_tr("网络不可用。", "ネットワークを利用できません。", "Network unavailable."));
        } else {
            if (!hub_https_ready()) {
                snprintf(err, sizeof(err), "%s",
                         hub_tr("HTTPS 初始化失败。", "HTTPS を初期化できませんでした。", "Could not initialize HTTPS."));
            } else {
                OnlineTransfer transfer = {.stopping = job_stopping, .report = job_report};
                ok = hub_allcg_install_pack(hub_root(), &job.game, &job.allcg_pack,
                                            &transfer, &installed, err, sizeof(err));
                if (!ok && !err[0] && transfer.error[0])
                    snprintf(err, sizeof(err), "%s", transfer.error);
            }
            hub_socket_release();
        }
        progress.state = ok ? HUB_PROGRESS_DONE : HUB_PROGRESS_FAILED;
        progress.permille = ok ? 1000 : 0;
        if (ok) {
            snprintf(progress.detail, sizeof(progress.detail),
                     hub_tr("已写入 %d 个全CG存档文件（现有存档已自动备份）。",
                            "%d 件の全CGセーブを適用しました（既存セーブは自動バックアップ済み）。",
                            "Installed %d All-CG save files (existing saves backed up)."),
                     installed);
        } else if (atomic_load(&job.cancel)) {
            snprintf(progress.detail, sizeof(progress.detail), "%s",
                     hub_tr("已取消下载。", "ダウンロードをキャンセルしました。", "Download cancelled."));
        } else {
            snprintf(progress.detail, sizeof(progress.detail), "%s",
                     err[0] ? err : hub_tr("全CG存档安装失败。", "全CGセーブの適用に失敗しました。", "Failed to install All-CG saves."));
        }
        hub_progress_publish(&progress);
        atomic_store(&job.done, true);
        hub_notify_redraw();
        return NULL;
    }

    snprintf(progress.detail, sizeof(progress.detail),
             hub_tr("正在处理（%s）…", "%s を処理中…", "Working on %s..."),
             hub_storage_label());
    hub_progress_publish(&progress);
    HubSaveResult result;
    bool ok = hub_save_run(hub_root(), &job.game, job.op, &job.cancel, &result);
    progress.state = ok ? HUB_PROGRESS_DONE : HUB_PROGRESS_FAILED;
    progress.permille = ok ? 1000 : 0;
    if (!ok)
        snprintf(progress.detail, sizeof(progress.detail), "%s", result.error);
    else if (job.op == HUB_SAVE_PREPARE)
        snprintf(progress.detail, sizeof(progress.detail), "%s",
                 hub_tr("Import 与 Sync 目录已就绪。", "Import と Sync フォルダーを準備しました。", "Import and Sync folders are ready."));
    else if (job.op == HUB_SAVE_SYNC)
        snprintf(progress.detail, sizeof(progress.detail),
                 hub_tr("已复制 %u 个文件，%u 个冲突文件保持不变。",
                        "%u 件コピー、%u 件の競合は保持しました。",
                        "%u copied, %u conflicts left unchanged."),
                 result.copied, result.conflicts);
    else if (job.op == HUB_SAVE_EXPORT_PC)
        snprintf(progress.detail, sizeof(progress.detail),
                 hub_tr("已导出 %u 个文件，其中 %u 个转换为 PC 格式。",
                        "%u 件エクスポート、%u 件を PC 形式へ変換しました。",
                        "%u exported, %u converted to PC format."),
                 result.copied, result.converted);
    else
        snprintf(progress.detail, sizeof(progress.detail),
                 hub_tr("已复制 %u 个文件。", "%u 件のファイルをコピーしました。", "%u files copied."),
                 result.copied);
    hub_progress_publish(&progress);
    atomic_store(&job.done, true);
    hub_notify_redraw();
    return NULL;
}

static bool lookup_stopping(void *unused)
{
    (void)unused;
    return atomic_load(&allcg_lookup.cancel);
}

static void *lookup_work(void *unused)
{
    (void)unused;
    allcg_lookup.result_ok = false;
    memset(&allcg_lookup.result_pack, 0, sizeof(allcg_lookup.result_pack));
    if (hub_online_access_enabled() && hub_socket_acquire()) {
        if (hub_https_ready()) {
            OnlineTransfer transfer = {.stopping = lookup_stopping};
            allcg_lookup.result_ok = hub_allcg_find_pack_for_game(
                &allcg_lookup.game, hub_root(), &allcg_lookup.result_pack, &transfer);
        }
        hub_socket_release();
    }
    atomic_store(&allcg_lookup.done, true);
    hub_notify_redraw();
    return NULL;
}

static void join_work(void)
{
    if (!job.running)
        return;
    pthread_join(job.thread, NULL);
    job.running = false;
    if (job.exit_locked) {
        hub_exit_unlock();
        job.exit_locked = false;
    }
}

static void join_allcg_lookup(void)
{
    if (!allcg_lookup.running)
        return;
    pthread_join(allcg_lookup.thread, NULL);
    allcg_lookup.running = false;
    if (allcg_lookup.exit_locked) {
        hub_exit_unlock();
        allcg_lookup.exit_locked = false;
    }
}

static void poll_allcg_lookup(void)
{
    if (!allcg_lookup.running || !atomic_load(&allcg_lookup.done))
        return;
    join_allcg_lookup();
    if (!allcg_lookup.stale && hub_online_access_enabled()) {
        snprintf(allcg_ui.instance_id, sizeof(allcg_ui.instance_id), "%s", allcg_lookup.game.instance_id);
        allcg_ui.probed = true;
        allcg_ui.available = allcg_lookup.result_ok;
        allcg_ui.pack = allcg_lookup.result_pack;
    }
}

static void ensure_allcg_lookup(const HubGame *game)
{
    poll_allcg_lookup();
    if (!game || !hub_online_access_enabled()) {
        if (allcg_lookup.running) {
            allcg_lookup.stale = true;
            atomic_store(&allcg_lookup.cancel, true);
        }
        allcg_ui.probed = false;
        allcg_ui.available = false;
        allcg_ui.instance_id[0] = '\0';
        return;
    }
    if (allcg_ui.probed && !strcmp(allcg_ui.instance_id, game->instance_id))
        return;
    if (allcg_lookup.running) {
        if (strcmp(allcg_lookup.game.instance_id, game->instance_id) != 0) {
            allcg_lookup.stale = true;
            atomic_store(&allcg_lookup.cancel, true);
        }
        return;
    }

    char slug[64];
    if (!hub_allcg_resolve_game_slug(game, hub_root(), slug, sizeof(slug))) {
        snprintf(allcg_ui.instance_id, sizeof(allcg_ui.instance_id), "%s", game->instance_id);
        allcg_ui.probed = true;
        allcg_ui.available = false;
        return;
    }

    allcg_ui.probed = false;
    allcg_ui.available = false;
    allcg_lookup.game = *game;
    allcg_lookup.stale = false;
    allcg_lookup.result_ok = false;
    atomic_store(&allcg_lookup.cancel, false);
    atomic_store(&allcg_lookup.done, false);

    pthread_attr_t attr;
    if (pthread_attr_init(&attr) == 0) {
        bool started = false;
        if (pthread_attr_setstacksize(&attr, 512 * 1024) == 0) {
            hub_exit_lock();
            allcg_lookup.exit_locked = true;
            if (pthread_create(&allcg_lookup.thread, &attr, lookup_work, NULL) == 0) {
                allcg_lookup.running = true;
                started = true;
            } else {
                hub_exit_unlock();
                allcg_lookup.exit_locked = false;
            }
        }
        pthread_attr_destroy(&attr);
        if (!started) {
            snprintf(allcg_ui.instance_id, sizeof(allcg_ui.instance_id), "%s", game->instance_id);
            allcg_ui.probed = true;
            allcg_ui.available = false;
        }
    }
}

static bool allcg_available_for(const HubGame *game)
{
    return game && hub_online_access_enabled() && allcg_ui.probed && allcg_ui.available &&
           !strcmp(allcg_ui.instance_id, game->instance_id);
}

static void save_lifecycle_hook(bool exiting, void *unused)
{
    (void)unused;
    if (allcg_lookup.running) {
        allcg_lookup.stale = true;
        atomic_store(&allcg_lookup.cancel, true);
        if (exiting)
            join_allcg_lookup();
    }
    if (exiting && job.running) {
        atomic_store(&job.cancel, true);
        join_work();
        hub_progress_remove(SAVE_PROGRESS);
    }
}

static void save_finish(void)
{
    hub_lifecycle_unregister(&job.lifecycle);
    if (allcg_lookup.running) {
        allcg_lookup.stale = true;
        atomic_store(&allcg_lookup.cancel, true);
        join_allcg_lookup();
    }
    if (job.running) {
        atomic_store(&job.cancel, true);
        join_work();
        hub_progress_remove(SAVE_PROGRESS);
    }
}

static void start_job_thread(HubApp *app, const HubGame *game, HubSaveOp op,
                             bool is_allcg, const HubAllCgPack *pack)
{
    pthread_attr_t attr;
    int error = pthread_attr_init(&attr);
    if (!error) {
        job.game = *game;
        job.op = op;
        job.is_allcg = is_allcg;
        if (is_allcg && pack)
            job.allcg_pack = *pack;
        else
            memset(&job.allcg_pack, 0, sizeof(job.allcg_pack));
        atomic_store(&job.cancel, false);
        atomic_store(&job.done, false);
        error = pthread_attr_setstacksize(&attr, 512 * 1024);
        if (!error) {
            hub_exit_lock();
            job.exit_locked = true;
            error = pthread_create(&job.thread, &attr, work, NULL);
            if (!error) {
                job.running = true;
            } else if (job.exit_locked) {
                hub_exit_unlock();
                job.exit_locked = false;
            }
        }
        pthread_attr_destroy(&attr);
    }
    if (error)
        hub_dialog(app, hub_tr("无法启动存档操作", "セーブ操作を開始できません", "Could not start save operation"), strerror(error));
    hub_wait_for_release(app);
}

static void start_work(HubApp *app, const HubGame *game, HubSaveOp op)
{
    start_job_thread(app, game, op, false, NULL);
}

static void start_allcg_work(HubApp *app, const HubGame *game, const HubAllCgPack *pack)
{
    if (!hub_online_access_enabled()) {
        hub_toast(app, hub_tr("请先在设置中开启在线下载功能。",
                              "設定でオンラインアクセスを有効にしてください。",
                              "Enable Online access in Settings first."));
        return;
    }
    start_job_thread(app, game, HUB_SAVE_IMPORT, true, pack);
}

static bool read_progress(HubProgress *progress)
{
    HubProgress entries[16];
    size_t n = hub_progress_snapshot(entries, sizeof(entries) / sizeof(*entries));
    for (size_t i = 0; i < n; ++i)
        if (!strcmp(entries[i].id, SAVE_PROGRESS)) {
            *progress = entries[i];
            return true;
        }
    return false;
}

static HubItem action_item(const void *data, size_t index)
{
    (void)data;
    if (index == HUB_SAVE_OP_COUNT) {
        char sz[32];
        format_bytes(sz, allcg_ui.pack.size);
        const char *src = allcg_ui.pack.source[0] ? allcg_ui.pack.source : "2DFan";
        snprintf(allcg_ui.subtitle, sizeof(allcg_ui.subtitle),
                 hub_tr("%d 个文件 · %s · %s", "%d 件 · %s · %s", "%d files · %s · %s"),
                 allcg_ui.pack.file_count, sz, src);
        return (HubItem){allcg_action_label(), allcg_ui.subtitle};
    }
    HubSaveOp op = (HubSaveOp)index;
    return (HubItem){save_op_label(op), save_op_folder(op)};
}

static HubItem game_item(const void *data, size_t index)
{
    const HubLibrary *library = data;
    const HubGame *game = &library->games[index];
    return (HubItem){game->name, hub_engines[game->engine].label};
}

static const char *save_manager_action_label(void)
{
    return hub_tr("存档管理", "セーブ管理", "Save manager");
}

static void draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus == (size_t)-1)
        *focus = 0;
    if (!game) {
        poll_allcg_lookup();
        const HubLibrary *library = hub_library(app);
        hub_heading(app, save_manager_action_label(), hub_tr("选择已安装的游戏", "インストール済みゲームを選択", "Choose an installed game"));
        if (library->count)
            hub_list(app, library->count, *focus, game_item, library);
        else
            hub_empty(app,
                      hub_tr("暂无已安装的游戏", "インストール済みゲームがありません", "No installed games"),
                      hub_tr("请先安装或导入游戏。", "先にゲームをインストールまたはインポートしてください。", "Add a game to its engine's games folder."));
        hub_hints_extra(app, library->count ? hub_tr("打开", "開く", "Open") : NULL,
                        hub_tr("返回", "戻る", "Back"), NULL, NULL, library->count > 5);
        return;
    }
    if (job.running) {
        HubProgress progress;
        bool have_progress = read_progress(&progress);
        if (atomic_load(&job.done)) {
            join_work();
            have_progress = read_progress(&progress);
            hub_progress_remove(SAVE_PROGRESS);
            hub_dialog(app, have_progress && progress.state == HUB_PROGRESS_FAILED
                          ? hub_tr("存档操作已停止", "セーブ操作を中断しました", "Save operation stopped")
                          : active_job_label(),
                       have_progress ? progress.detail
                          : hub_tr("存档操作已结束。", "セーブ操作が終了しました。", "Save operation ended."));
        } else {
            hub_heading(app, active_job_label(), atomic_load(&job.cancel)
                        ? hub_tr("正在取消…", "キャンセル中…", "Cancelling...")
                        : have_progress ? progress.detail
                        : hub_tr("正在启动…", "開始中…", "Starting..."));
            hub_hints_extra(app, NULL, hub_tr("取消", "キャンセル", "Cancel"), NULL, NULL, false);
            return;
        }
    }
    ensure_allcg_lookup(game);
    size_t count = HUB_SAVE_OP_COUNT + (allcg_available_for(game) ? 1 : 0);
    if (*focus >= count)
        *focus = count - 1;
    hub_heading(app, save_manager_action_label(), game->name);
    hub_list(app, count, *focus, action_item, NULL);
    hub_hints(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"),
              hub_tr("查看目录", "フォルダー", "Folder"));
}

static bool input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    if (job.running) {
        if (event == HUB_BACK)
            atomic_store(&job.cancel, true);
        return true;
    }
    if (!game) {
        const HubLibrary *library = hub_library(app);
        if (event == HUB_CONFIRM && *focus < library->count) {
            hub_push(app, SAVE_SCREEN, &library->games[*focus]);
            return true;
        }
        return hub_move_focus(focus, library->count, 1, 5, event);
    }
    poll_allcg_lookup();
    if (event == HUB_ACTION) {
        char path[HUB_PATH_SIZE];
        if (hub_game_save_manager_path(hub_root(), game, path))
            hub_dialog(app, hub_tr("存档管理目录", "セーブ管理フォルダー", "Save manager folder"), path);
        return true;
    }
    bool show_allcg = allcg_available_for(game);
    size_t count = HUB_SAVE_OP_COUNT + (show_allcg ? 1 : 0);
    if (event == HUB_CONFIRM && *focus < count) {
        if (*focus == HUB_SAVE_OP_COUNT && show_allcg) {
            pending_allcg = true;
            pending_pack = allcg_ui.pack;
            hub_push(app, SAVE_CONFIRM, game);
            hub_wait_for_release(app);
            return true;
        }
        pending_allcg = false;
        HubSaveOp op = (HubSaveOp)*focus;
        if (save_op_confirmation(op)) {
            pending = op;
            hub_push(app, SAVE_CONFIRM, game);
            hub_wait_for_release(app);
        } else {
            start_work(app, game, op);
        }
        return true;
    }
    return hub_move_focus(focus, count, 1, 5, event);
}

static void confirm_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)focus;
    if (pending_allcg) {
        char sz[32], summary[160];
        format_bytes(sz, pending_pack.size);
        const char *src = pending_pack.source[0] ? pending_pack.source : "2DFan";
        snprintf(summary, sizeof(summary),
                 hub_tr("共 %d 个文件 · %s · 来源：%s",
                        "%d 件のファイル · %s · 提供：%s",
                        "%d files · %s · Source: %s"),
                 pending_pack.file_count, sz, src);
        hub_heading(app, allcg_action_label(), game ? game->name : "");
        hub_empty(app, summary,
                  hub_tr("下载并校验后将合并写入当前存档目录（覆盖同名文件）。现有存档会先自动备份。",
                         "ダウンロード検証後に現在のセーブへ統合（同名ファイルは上書き）します。既存セーブは先に自動バックアップされます。",
                         "Downloads, verifies, and merges into saves (overwriting matching files). Existing saves are backed up first."));
        hub_hints_extra(app, hub_tr("继续", "続ける", "Continue"), hub_tr("取消", "キャンセル", "Cancel"), NULL, NULL, false);
        return;
    }
    hub_heading(app, save_op_label(pending), save_op_confirmation(pending));
    hub_hints_extra(app, hub_tr("继续", "続ける", "Continue"), hub_tr("取消", "キャンセル", "Cancel"), NULL, NULL, false);
}

static bool confirm_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)focus;
    if (event != HUB_CONFIRM || !game)
        return false;
    HubGame selected = *game;
    bool is_allcg = pending_allcg;
    HubAllCgPack pack = pending_pack;
    hub_pop(app);
    if (is_allcg)
        start_allcg_work(app, &selected, &pack);
    else
        start_work(app, &selected, pending);
    return true;
}

void hub_register_save_manager(HubApp *app)
{
    static const HubScreen screen = {SAVE_SCREEN, draw, input};
    static const HubScreen confirm = {SAVE_CONFIRM, confirm_draw, confirm_input};
    static const HubActionEntry entry = {.screen_id = SAVE_SCREEN, .label_fn = save_manager_action_label};
    hub_register_screen(app, &screen);
    hub_register_screen(app, &confirm);
    hub_register_action(app, HUB_DETAIL_ACTION, &entry);
    hub_register_action(app, HUB_SETTING_ENTRY, &entry);
    hub_lifecycle_register(&job.lifecycle, save_lifecycle_hook, NULL);
    atexit(save_finish);
}
