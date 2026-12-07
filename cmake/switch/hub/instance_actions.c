#include "hub.h"
#include "install_transaction.h"
#include "instances.h"
#include "online_download.h"
#include "platform.h"

#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

#define PROGRESS_ID "instances.operation"
#define COPY_SCREEN "instances.copy"
#define DELETE_SCREEN "instances.delete"
#define SAVES_SCREEN "instances.delete-saves"

typedef enum { COPY, DELETE_KEEP_SAVES, DELETE_WITH_SAVES } OperationKind;

static struct {
    pthread_t thread;
    atomic_bool cancelled;
    bool running, exit_locked;
    OperationKind kind;
    HubGame game;
    char name[HUB_NAME_SIZE];
    HubInstanceResult result;
} operation;

static const char *result_message(HubInstanceResult result, OperationKind kind)
{
    switch (result) {
    case HUB_INSTANCE_OK:
        if (kind == COPY)
            return hub_tr("已创建副本并分配独立存档目录。", "独立したセーブフォルダー付きのコピーを作成しました。", "Copy created with its own save folder.");
        return kind == DELETE_KEEP_SAVES
            ? hub_tr("游戏已删除，存档已保留。", "ゲームを削除しました（セーブは保持）。", "Game deleted. Saves kept.")
            : hub_tr("游戏及存档已删除。", "ゲームとセーブを削除しました。", "Game and saves deleted.");
    case HUB_INSTANCE_INVALID_NAME: return hub_tr("请输入有效的目录名称。", "有効なフォルダー名を指定してください。", "Choose a valid folder name.");
    case HUB_INSTANCE_NAME_TAKEN: return hub_tr("该名称已被其他游戏或存档占用。", "その名前は既にインストールまたはセーブで使用されています。", "An install or save folder already uses that name.");
    case HUB_INSTANCE_COPY_FAILED: return hub_tr("复制游戏失败，请检查存储空间。", "ゲームをコピーできませんでした。空き容量を確認してください。", "Could not copy the game. Check storage and free space.");
    case HUB_INSTANCE_DELETE_FAILED: return hub_tr("删除游戏失败，存档未受影响。", "ゲームを削除できませんでした。セーブは変更されていません。", "Could not delete the game. Saves were not touched.");
    case HUB_INSTANCE_SAVE_DELETE_FAILED: return hub_tr("游戏已删除，但存档未能完全删除。", "ゲームは削除されましたが、セーブを削除できませんでした。", "Game deleted, but its saves could not be removed.");
    }
    return hub_tr("存储操作失败。", "ストレージ操作に失敗しました。", "Storage operation failed.");
}

static bool copy_cancelled(void)
{
    return atomic_load(&operation.cancelled);
}

static void *perform_operation(void *unused)
{
    (void)unused;
    OperationKind kind = operation.kind;
    operation.result = kind == COPY
        ? hub_instance_copy(hub_root(), &operation.game, operation.name, copy_cancelled)
        : hub_instance_delete(hub_root(), &operation.game, kind == DELETE_WITH_SAVES);
    HubProgress progress = {
        .id = PROGRESS_ID,
        .permille = operation.result == HUB_INSTANCE_OK ? 1000 : 0,
        .state = operation.result == HUB_INSTANCE_OK ? HUB_PROGRESS_DONE : HUB_PROGRESS_FAILED,
    };
    snprintf(progress.title, sizeof(progress.title), "%s",
             kind == COPY
                 ? (progress.state == HUB_PROGRESS_DONE
                     ? hub_tr("复制完成", "コピー完了", "Copy complete")
                     : hub_tr("复制失败", "コピー失敗", "Copy failed"))
                 : (progress.state == HUB_PROGRESS_DONE
                     ? hub_tr("删除完成", "削除完了", "Delete complete")
                     : hub_tr("删除失败", "削除失敗", "Delete failed")));
    snprintf(progress.detail, sizeof(progress.detail), "%s", result_message(operation.result, kind));
    hub_progress_publish(&progress);
    return NULL;
}

static void stop_worker(void)
{
    if (!operation.running)
        return;
    atomic_store(&operation.cancelled, true);
    pthread_join(operation.thread, NULL);
    operation.running = false;
    hub_progress_remove(PROGRESS_ID);
    if (operation.exit_locked) {
        hub_exit_unlock();
        operation.exit_locked = false;
    }
}

static void on_lifecycle(bool exiting, void *unused)
{
    (void)unused;
    if (exiting)
        stop_worker();
}

static bool start_worker(HubApp *app, const HubGame *game, OperationKind kind, const char *name)
{
    if (operation.running || hub_online_worker_busy() || hub_install_pending(HUB_ROOT, game)) {
        hub_toast(app, hub_tr("请等待当前下载或安装完成。", "進行中のダウンロードまたはインストールが完了するまでお待ちください。", "Wait for active downloads or installs to finish."));
        return false;
    }
    if (kind == COPY && name) {
        HubGame dest;
        if (hub_game_init(&dest, game->engine, name) && hub_install_pending(hub_root(), &dest)) {
            hub_toast(app, hub_tr("请等待当前下载或安装完成。", "進行中のダウンロードまたはインストールが完了するまでお待ちください。", "Wait for active downloads or installs to finish."));
            return false;
        }
    }
    HubProgress progress = {.id = PROGRESS_ID, .state = HUB_PROGRESS_ACTIVE};
    snprintf(progress.title, sizeof(progress.title), "%s",
             kind == COPY ? hub_tr("正在复制游戏…", "ゲームをコピー中…", "Copying game...")
                          : hub_tr("正在删除游戏…", "ゲームを削除中…", "Deleting game..."));
    snprintf(progress.detail, sizeof(progress.detail), "%s", hub_tr("请稍候…", "お待ちください…", "Please wait..."));
    if (!hub_progress_publish(&progress)) {
        hub_toast(app, hub_tr("同时运行的任务过多。", "同時に実行中の操作が多すぎます。", "Too many operations are running."));
        return false;
    }
    operation.kind = kind;
    operation.game = *game;
    if (name)
        snprintf(operation.name, sizeof(operation.name), "%s", name);
    atomic_store(&operation.cancelled, false);
    pthread_attr_t attr;
    bool initialized = !pthread_attr_init(&attr);
    hub_exit_lock();
    operation.exit_locked = true;
    operation.running = initialized && !pthread_attr_setstacksize(&attr, 256 * 1024) &&
                        !pthread_create(&operation.thread, &attr, perform_operation, NULL);
    if (initialized)
        pthread_attr_destroy(&attr);
    if (!operation.running) {
        if (operation.exit_locked) {
            hub_exit_unlock();
            operation.exit_locked = false;
        }
        hub_progress_remove(PROGRESS_ID);
        hub_toast(app, hub_tr("无法启动存储操作。", "ストレージ操作を開始できませんでした。", "Could not start the storage operation."));
    }
    return operation.running;
}

static HubProgress operation_progress(void)
{
    HubProgress snapshots[16];
    size_t count = hub_progress_snapshot(snapshots, sizeof(snapshots) / sizeof(*snapshots));
    for (size_t i = 0; i < count; ++i)
        if (!strcmp(snapshots[i].id, PROGRESS_ID))
            return snapshots[i];
    return (HubProgress){.state = HUB_PROGRESS_ACTIVE};
}

static void draw_operation(HubApp *app)
{
    HubProgress progress = operation_progress();
    hub_heading(app, progress.title, progress.detail);
    if (progress.state != HUB_PROGRESS_ACTIVE) {
        const char *cont = hub_tr("继续", "続ける", "Continue");
        hub_hints_extra(app, cont, cont, NULL, NULL, false);
    }
}

static bool operation_input(HubApp *app, HubInput input)
{
    if ((input != HUB_CONFIRM && input != HUB_BACK) || operation_progress().state == HUB_PROGRESS_ACTIVE)
        return true;
    stop_worker();
    bool refreshed = hub_refresh_library(app);
    if (!refreshed)
        hub_toast(app, hub_tr("无法刷新游戏库。", "ライブラリを更新できませんでした。", "Could not refresh the library."));
    bool deleting = operation.kind != COPY;
    bool deleted = deleting && operation.result != HUB_INSTANCE_DELETE_FAILED;
    hub_pop(app);
    if (deleting)
        hub_pop(app);
    if (deleted)
        hub_pop(app);
    return true;
}

static HubItem list_item(const void *data, size_t index)
{
    const HubItem *items = data;
    return items[index];
}

static void draw_choices(HubApp *app, size_t *focus, const HubGame *game, const char *title,
                         const HubItem *items, size_t count)
{
    if (operation.running) {
        draw_operation(app);
        return;
    }
    if (*focus >= count)
        *focus = 0;
    hub_heading(app, title, game->name);
    hub_list(app, count, *focus, list_item, items);
    hub_hints_extra(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
}

static void draw_copy(HubApp *app, size_t *focus, const HubGame *game)
{
    const HubItem items[] = {
        {hub_tr("创建自动编号副本", "連番コピーを作成", "Create a numbered copy"),
         hub_tr("从空白存档开始", "空のセーブで開始", "Starts with empty saves")},
        {hub_tr("自定义副本名称", "コピー名を指定", "Choose a name for the copy"),
         hub_tr("从空白存档开始", "空のセーブで開始", "Starts with empty saves")},
    };
    draw_choices(app, focus, game, hub_tr("复制游戏副本", "ゲームをコピー", "Copy game"), items, 2);
}

static bool copy_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (operation.running)
        return operation_input(app, input);
    if (input != HUB_CONFIRM)
        return hub_move_focus(focus, 2, 1, 5, input);
    char suggestion[HUB_NAME_SIZE], name[HUB_NAME_SIZE] = {0};
    if (!hub_instance_suggest(hub_root(), game, suggestion)) {
        hub_dialog(app,
                   hub_tr("无法创建副本", "コピーを作成できません", "Cannot make a copy"),
                   hub_tr("找不到可用的文件夹名称。", "使用可能なフォルダー名が見つかりませんでした。", "Could not find a free folder name."));
        return true;
    }
    if (*focus != 1) {
        start_worker(app, game, COPY, suggestion);
        return true;
    }
    if (hub_text_prompt(app,
                        hub_tr("命名游戏副本", "コピー名を入力", "Name this copy"),
                        hub_tr("该名称将用于游戏目录与存档目录。", "ゲームフォルダーとセーブフォルダーの名前に使用されます。", "This name identifies its game and save folders."),
                        suggestion, false, name, 81) && name[0]) {
        start_worker(app, game, COPY, name);
    }
    return true;
}

static void draw_delete(HubApp *app, size_t *focus, const HubGame *game)
{
    const HubItem items[] = {
        {hub_tr("取消", "キャンセル", "Cancel"), NULL},
        {hub_tr("继续选择存档处理方式", "セーブの扱いに進む", "Continue to save options"), NULL}
    };
    draw_choices(app, focus, game, hub_tr("确定删除此安装吗？", "このインストールを削除しますか？", "Delete this installation?"), items, 2);
}

static bool delete_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (input != HUB_CONFIRM)
        return hub_move_focus(focus, 2, 1, 5, input);
    if (*focus == 1)
        hub_push(app, SAVES_SCREEN, game);
    else
        hub_pop(app);
    return true;
}

static void draw_saves(HubApp *app, size_t *focus, const HubGame *game)
{
    const HubItem items[] = {
        {hub_tr("仅删除游戏，保留存档", "ゲームのみ削除（セーブを保持）", "Delete game, keep saves"),
         hub_tr("默认", "既定", "Default")},
        {hub_tr("同时删除游戏与存档", "ゲームとセーブを両方削除", "Delete game and saves"),
         hub_tr("不可撤销", "元に戻せません", "Cannot be undone")},
    };
    draw_choices(app, focus, game, hub_tr("是否同时删除存档？", "セーブも一緒に削除しますか？", "Also delete this installation's saves?"), items, 2);
}

static bool saves_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (operation.running)
        return operation_input(app, input);
    if (input != HUB_CONFIRM)
        return hub_move_focus(focus, 2, 1, 5, input);
    start_worker(app, game, *focus == 1 ? DELETE_WITH_SAVES : DELETE_KEEP_SAVES, NULL);
    return true;
}

static bool installed_game(const HubGame *game)
{
    return game != NULL;
}

static const char *copy_action_label(void)
{
    return hub_tr("复制游戏副本", "ゲームをコピー", "Copy game");
}

static const char *delete_action_label(void)
{
    return hub_tr("删除游戏", "インストールを削除", "Delete installation");
}

void hub_register_instances(HubApp *app)
{
    static HubLifecycleNode lifecycle;
    static const HubScreen copy = {COPY_SCREEN, draw_copy, copy_input};
    static const HubScreen delete = {DELETE_SCREEN, draw_delete, delete_input};
    static const HubScreen saves = {SAVES_SCREEN, draw_saves, saves_input};
    static const HubActionEntry copy_action = {.screen_id = COPY_SCREEN, .available = installed_game, .label_fn = copy_action_label};
    static const HubActionEntry delete_action = {.screen_id = DELETE_SCREEN, .available = installed_game, .label_fn = delete_action_label};
    hub_register_screen(app, &copy);
    hub_register_screen(app, &delete);
    hub_register_screen(app, &saves);
    hub_register_action(app, HUB_DETAIL_ACTION, &copy_action);
    hub_register_action(app, HUB_DETAIL_ACTION, &delete_action);
    hub_lifecycle_register(&lifecycle, on_lifecycle, NULL);
}
