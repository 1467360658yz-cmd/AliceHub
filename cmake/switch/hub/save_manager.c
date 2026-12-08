#include "hub.h"
#include "platform.h"
#include "save_store.h"

#include <pthread.h>
#include <string.h>

#define SAVE_SCREEN "saves.manager"
#define SAVE_CONFIRM "saves.confirm"
#define SAVE_PROGRESS "saves.operation"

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
    pthread_t thread;
    HubLifecycleNode lifecycle;
    atomic_bool cancel, done;
    bool running, exit_locked;
} job;
static HubSaveOp pending;

static void *work(void *unused)
{
    (void)unused;
    HubProgress progress = {.id = SAVE_PROGRESS, .state = HUB_PROGRESS_ACTIVE};
    snprintf(progress.title, sizeof(progress.title), "%s", save_op_label(job.op));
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

static void join_work(void)
{
    pthread_join(job.thread, NULL);
    job.running = false;
    if (job.exit_locked) {
        hub_exit_unlock();
        job.exit_locked = false;
    }
}

static void save_lifecycle_hook(bool exiting, void *unused)
{
    (void)unused;
    if (exiting && job.running) {
        atomic_store(&job.cancel, true);
        join_work();
        hub_progress_remove(SAVE_PROGRESS);
    }
}

static void start_work(HubApp *app, const HubGame *game, HubSaveOp op)
{
    pthread_attr_t attr;
    int error = pthread_attr_init(&attr);
    if (!error) {
        job.game = *game;
        job.op = op;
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
                          : save_op_label(job.op),
                       have_progress ? progress.detail
                          : hub_tr("存档操作已结束。", "セーブ操作が終了しました。", "Save operation ended."));
        } else {
            hub_heading(app, save_op_label(job.op), atomic_load(&job.cancel)
                        ? hub_tr("正在取消…", "キャンセル中…", "Cancelling...")
                        : have_progress ? progress.detail
                        : hub_tr("正在启动…", "開始中…", "Starting..."));
            hub_hints_extra(app, NULL, hub_tr("取消", "キャンセル", "Cancel"), NULL, NULL, false);
            return;
        }
    }
    hub_heading(app, save_manager_action_label(), game->name);
    hub_list(app, HUB_SAVE_OP_COUNT, *focus, action_item, NULL);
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
    if (event == HUB_ACTION) {
        char path[HUB_PATH_SIZE];
        if (hub_game_save_manager_path(hub_root(), game, path))
            hub_dialog(app, hub_tr("存档管理目录", "セーブ管理フォルダー", "Save manager folder"), path);
        return true;
    }
    if (event == HUB_CONFIRM && *focus < HUB_SAVE_OP_COUNT) {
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
    return hub_move_focus(focus, HUB_SAVE_OP_COUNT, 1, 5, event);
}

static void confirm_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)focus;
    (void)game;
    hub_heading(app, save_op_label(pending), save_op_confirmation(pending));
    hub_hints_extra(app, hub_tr("继续", "続ける", "Continue"), hub_tr("取消", "キャンセル", "Cancel"), NULL, NULL, false);
}

static bool confirm_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)focus;
    if (event != HUB_CONFIRM || !game)
        return false;
    HubGame selected = *game;
    hub_pop(app);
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
}
