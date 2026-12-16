#include "mods.h"
#include "online_download.h"
#include "platform.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define TASK_ID "mods.overlay"

typedef enum { BROWSE, INSTALL, LOCAL, REMOVE } ModJob;

static struct {
    const ModsGame *descriptor;
    ModsKind kind;
    ModsCatalog catalog;
    ModsInstalled installed[3];
    bool state_ok[3];
    char installed_text[3][112];
    char local[HUB_PATH_SIZE], error[160], network_error[160];
    HubGame game;
    ModsRelease release, base;
    ModJob operation;
    pthread_t thread;
    bool live, locked, ok;
    atomic_bool canceled, done;
    HubLifecycleNode lifecycle;
} screen;

static const char *kind_label(ModsKind kind)
{
    if (kind == MODS_TRANSLATION) return hub_tr("汉化补丁", "中国語化パッチ", "Chinese translation");
    if (kind == MODS_UNCENSORED) return hub_tr("去码补丁", "無修正CGパッチ", "Uncensored CG patch");
    return hub_tr("MOD 与补丁", "MOD・パッチ", "Mods and patches");
}

static void clear_catalog(void)
{
    free(screen.catalog.rows);
    screen.catalog = (ModsCatalog){0};
}

static void read_state(const HubGame *game)
{
    char path[HUB_PATH_SIZE];
    screen.descriptor = NULL;
    memset(screen.installed, 0, sizeof(screen.installed));
    memset(screen.state_ok, 0, sizeof(screen.state_ok));
    memset(screen.installed_text, 0, sizeof(screen.installed_text));
    if (!hub_game_path(hub_root(), game, path))
        return;
    screen.descriptor = mods_game(path, game->engine);
    for (ModsKind k = MODS_ARCHIVE; k <= MODS_UNCENSORED; ++k) {
        ModsInstalled *state = &screen.installed[k];
        screen.state_ok[k] = mods_installed(path, k, state);
        if (!screen.state_ok[k])
            snprintf(screen.installed_text[k], sizeof(screen.installed_text[k]), "%s",
                     hub_tr("无法读取还原记录", "復元記録を読み込めません", "Restore record unreadable"));
        else if (!state->installed)
            snprintf(screen.installed_text[k], sizeof(screen.installed_text[k]), "%s",
                     hub_tr("未安装", "未インストール", "Not installed"));
        else if (*state->version)
            snprintf(screen.installed_text[k], sizeof(screen.installed_text[k]),
                     hub_tr("已安装：%s", "インストール済み: %s", "Installed: %s"), state->version);
        else
            snprintf(screen.installed_text[k], sizeof(screen.installed_text[k]), "%s",
                     hub_tr("已安装", "インストール済み", "Installed"));
    }
}

static bool stopping(void *unused)
{
    (void)unused;
    return atomic_load(&screen.canceled);
}

static bool progress(void *unused, const char *detail, uint64_t n, uint64_t total)
{
    if (stopping(unused)) return false;
    static uint64_t last;
    uint64_t now = hub_monotonic_ns();
    if (now - last < UINT64_C(100000000) && n != total) return true;
    static char previous[160];
    if (!total && !strcmp(previous, detail) && now - last < UINT64_C(100000000)) return true;
    last = now;
    snprintf(previous, sizeof(previous), "%s", detail);
    HubProgress snapshot = {.id = TASK_ID, .state = HUB_PROGRESS_ACTIVE};
    snprintf(snapshot.title, sizeof(snapshot.title), "%s", kind_label(screen.kind));
    snprintf(snapshot.detail, sizeof(snapshot.detail), "%s", detail);
    if (total)
        snapshot.permille = (unsigned)(1000 * (n <= total ? n : total) / total);
    hub_progress_publish(&snapshot);
    return true;
}

typedef struct {
    OnlineTransfer transfer;
    const ModsRelease *release;
} ModTransfer;

static void report(void *context, uint64_t present, uint64_t received)
{
    (void)received;
    ModTransfer *run = context;
    progress(NULL, "Downloading overlay", present, run->release->size);
}

static bool fetch(void *context, const ModsRelease *release, const char *path)
{
    ModTransfer *run = context;
    run->release = release;
    OnlineEntry entry = {.path = (char *)release->name, .key = (char *)release->key, .size = release->size};
    memcpy(entry.sha256, release->sha256, sizeof(entry.sha256));
    progress(NULL, "Downloading overlay", 0, entry.size);
    return online_fetch_verified_to(release->id, &entry, path, &run->transfer);
}

static void *work(void *unused)
{
    (void)unused;
    bool online = screen.operation == BROWSE || screen.operation == INSTALL;
    bool socket = false, curl = false;
    ModTransfer run = {.transfer = {.stopping = stopping, .report = report, .reuse_connection = true}};
    run.transfer.context = &run;
    if (online) {
        socket = hub_socket_acquire();
        curl = socket && hub_https_ready();
    }
    if (online && !curl) {
        strcpy(screen.error, socket ? "Could not initialize HTTPS." : "Network unavailable.");
    } else if (screen.operation == BROWSE) {
        if (!mods_game_has_catalog(screen.descriptor, screen.kind)) {
            screen.ok = false;
            strcpy(screen.error, "No online catalog for this game.");
        } else {
            progress(NULL, "Fetching available releases", 0, 0);
            char *json = NULL;
            screen.ok = online_fetch_json(screen.descriptor->id, mods_catalog_path(screen.kind),
                                          MODS_MAX_MANIFEST, &json, &run.transfer) &&
                        mods_catalog_parse(&screen.catalog, &(ModsGame){
                            .id = screen.descriptor->id, .kind = screen.kind}, json);
            free(json);
            if (!screen.ok) strcpy(screen.error, "No valid overlay releases were found.");
        }
    } else {
        const ModsCallbacks cb = {.update = progress, .fetch = fetch, .data = &run};
        screen.ok = mods_apply(hub_root(), &screen.game, screen.kind,
                               screen.operation == INSTALL ? &screen.release : NULL,
                               screen.base.file_id ? &screen.base : NULL,
                               screen.operation == LOCAL ? screen.local : NULL, &cb, screen.error);
    }
    online_transfer_cleanup(&run.transfer);
    if (socket) hub_socket_release();
    snprintf(screen.network_error, sizeof(screen.network_error), "%s", run.transfer.error);
    atomic_store(&screen.done, true);
    hub_notify_redraw();
    return NULL;
}

static void join(void)
{
    pthread_join(screen.thread, NULL);
    screen.live = false;
    hub_progress_remove(TASK_ID);
    if (screen.locked) {
        hub_exit_unlock();
        screen.locked = false;
    }
}

static void on_lifecycle(bool exiting, void *unused)
{
    (void)unused;
    if (screen.live) {
        atomic_store(&screen.canceled, true);
        if (exiting) join();
    }
}

static void finish(void)
{
    hub_lifecycle_unregister(&screen.lifecycle);
    if (screen.live) {
        atomic_store(&screen.canceled, true);
        join();
    }
    clear_catalog();
}

static bool start(HubApp *app, const HubGame *game, ModJob operation)
{
    if (operation == BROWSE && !mods_game_has_catalog(screen.descriptor, screen.kind))
        return false;
    if ((operation == BROWSE || operation == INSTALL) &&
        (!hub_online_access_enabled() || hub_online_worker_busy())) {
        hub_toast(app, hub_tr("请先开启在线下载或等待其他下载完成。",
                              "オンラインダウンロードを有効にするか、他のダウンロードの完了をお待ちください。",
                              "Enable Online access or wait for the other download."));
        return false;
    }
    screen.game = *game;
    screen.operation = operation;
    screen.ok = false;
    *screen.error = *screen.network_error = 0;
    atomic_store(&screen.canceled, false);
    atomic_store(&screen.done, false);
    hub_exit_lock();
    screen.locked = true;
    pthread_attr_t attr;
    bool started = false;
    if (pthread_attr_init(&attr) == 0) {
        started = pthread_attr_setstacksize(&attr, 512 * 1024) == 0 &&
                  pthread_create(&screen.thread, &attr, work, NULL) == 0;
        pthread_attr_destroy(&attr);
    }
    if (started) {
        screen.live = true;
        return true;
    }
    if (screen.locked) {
        hub_exit_unlock();
        screen.locked = false;
    }
    hub_toast(app, hub_tr("无法启动补丁后台任务。", "パッチ処理を開始できませんでした。", "Could not start the overlay worker."));
    return false;
}

static HubItem one_item(const void *data, size_t i)
{
    (void)i;
    return *(const HubItem *)data;
}

static bool draw_progress(HubApp *app, bool close_after)
{
    if (!screen.live) return false;
    if (atomic_load(&screen.done)) {
        join();
        if (close_after)
            hub_pop(app);
        if (screen.ok) {
            if (screen.operation != BROWSE) {
                read_state(&screen.game);
                hub_details_invalidate();
                if (!hub_refresh_library(app))
                    hub_toast(app, hub_tr("补丁已更新，但游戏库刷新失败。", "パッチを更新しましたが、ライブラリの更新に失敗しました。", "Overlay updated; library refresh failed."));
                else
                    hub_toast(app, screen.operation == REMOVE
                        ? hub_tr("补丁已卸载。", "パッチを削除しました。", "Overlay removed.")
                        : hub_tr("补丁已安装。", "パッチをインストールしました。", "Overlay installed."));
            }
        } else if (strstr(screen.error, "Rollback is incomplete")) {
            hub_dialog(app, hub_tr("需要恢复存储状态", "ストレージの復旧が必要です", "SD recovery needed"), screen.error);
        } else if (atomic_load(&screen.canceled)) {
            hub_toast(app, hub_tr("已取消。", "キャンセルしました。", "Canceled."));
        } else {
            const char *detail = *screen.network_error ? screen.network_error : screen.error;
            hub_dialog(app, hub_tr("补丁操作失败", "パッチ操作に失敗しました", "Overlay operation failed"), detail);
        }
        return close_after;
    }
    HubProgress snapshots[16];
    char percent[16] = "";
    const char *detail = hub_tr("正在准备…", "準備中…", "Preparing...");
    size_t n = hub_progress_snapshot(snapshots, sizeof(snapshots) / sizeof(*snapshots));
    for (size_t i = 0; i < n; ++i) {
        if (strcmp(snapshots[i].id, TASK_ID)) continue;
        detail = snapshots[i].detail;
        if (snapshots[i].permille)
            snprintf(percent, sizeof(percent), "%u%%", snapshots[i].permille / 10);
        break;
    }
    bool canceled = atomic_load(&screen.canceled);
    HubItem item = {canceled ? hub_tr("正在取消…", "キャンセル中…", "Canceling...") : detail, percent};
    hub_heading(app, kind_label(screen.kind),
                hub_tr("请保持此页面开启", "この画面を閉じないでください", "KEEP THIS SCREEN OPEN"));
    hub_list(app, 1, 0, one_item, &item);
    hub_hints_extra(app, NULL,
                    hub_tr(canceled ? "请稍候" : "取消", canceled ? "待機中" : "キャンセル", canceled ? "Wait" : "Cancel"),
                    NULL, NULL, false);
    return true;
}

static bool working_input(HubInput input)
{
    if (!screen.live) return false;
    if (input == HUB_BACK) atomic_store(&screen.canceled, true);
    return true;
}

static ModsKind primary_kind(void)
{
    return (screen.descriptor && screen.descriptor->kind == MODS_TRANSLATION)
               ? MODS_TRANSLATION : MODS_ARCHIVE;
}

static bool kind_has_online_catalog(void)
{
    return mods_game_has_catalog(screen.descriptor, screen.kind);
}

static ModsKind category(size_t row)
{
    return row ? MODS_UNCENSORED : primary_kind();
}

static size_t categories(void)
{
    return mods_game_has_uncensored(screen.descriptor) ? 2 : 1;
}

static HubItem category_item(const void *unused, size_t i)
{
    (void)unused;
    ModsKind k = category(i);
    return (HubItem){kind_label(k), screen.installed_text[k]};
}

static const char *mods_action_label(void)
{
    return hub_tr("MOD、汉化与补丁", "MOD・翻訳・パッチ", "Mods, translation and patches");
}

static void categories_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus == (size_t)-1) {
        *focus = 0;
        read_state(game);
    }
    hub_heading(app, mods_action_label(), game->name);
    if (categories())
        hub_list(app, categories(), *focus, category_item, NULL);
    else
        hub_empty(app,
                  hub_tr("此游戏暂无可用补丁目录", "このゲームのパッチカタログがありません", "No overlay catalog for this game"),
                  hub_tr("无法将已安装的游戏文件匹配到受支持的作品。", "インストール済みのゲームを対応タイトルと照合できませんでした。", "Could not match the installed game files to a supported title."));
    hub_hints_extra(app, categories() ? hub_tr("打开", "開く", "Open") : NULL,
                    hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
}

static bool categories_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (!categories()) return false;
    if (input == HUB_CONFIRM && *focus < categories()) {
        screen.kind = category(*focus);
        clear_catalog();
        return hub_push(app, "mods.releases", game);
    }
    return hub_move_focus(focus, categories(), 1, 5, input);
}

static size_t release_count(void)
{
    if (kind_has_online_catalog())
        return screen.catalog.count ? screen.catalog.count : 1;
    return screen.installed[screen.kind].installed ? 2 : 1;
}

static HubItem release_item(const void *unused, size_t i)
{
    (void)unused;
    if (!kind_has_online_catalog()) {
        if (i == 0)
            return (HubItem){
                hub_tr("安装本地压缩包", "ローカル圧縮ファイルをインストール", "Install local archive"),
                screen.state_ok[screen.kind]
                    ? hub_tr("此游戏暂无在线目录，支持本地安装与无损还原",
                             "オンライン一覧なし（ローカル導入・復元に対応）",
                             "No online catalog; local install and lossless restore")
                    : screen.installed_text[screen.kind]
            };
        return (HubItem){
            hub_tr("卸载并还原原版", "削除してオリジナルに戻す", "Remove and restore original"),
            screen.installed_text[screen.kind]
        };
    }
    if (!screen.catalog.count)
        return (HubItem){
            hub_online_access_enabled()
                ? hub_tr("浏览在线版本列表", "オンライン版一覧を表示", "Browse online releases")
                : hub_tr("开启在线下载功能", "オンラインアクセスを有効化", "Enable online access"),
            hub_tr("本地安装与卸载无需联网", "ローカルインストールと削除はネット不要", "Local install and removal do not require internet")
        };
    const ModsRelease *r = &screen.catalog.rows[i];
    if (screen.installed[screen.kind].installed &&
        (screen.kind == MODS_UNCENSORED || screen.installed[screen.kind].file_id == r->file_id))
        return (HubItem){r->version, hub_tr("已安装", "インストール済み", "Installed")};
    return (HubItem){r->version, *r->group ? r->group : r->name};
}

static void releases_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (draw_progress(app, false)) return;
    bool has_online = kind_has_online_catalog();
    size_t count = release_count();
    if (*focus >= count) *focus = 0;
    hub_heading(app, kind_label(screen.kind), screen.installed_text[screen.kind]);
    hub_list(app, count, *focus, release_item, NULL);
    const char *confirm_hint = has_online
        ? (screen.catalog.count ? hub_tr("选择", "決定", "Select") : hub_tr("打开", "開く", "Open"))
        : ((*focus == 0 && !screen.state_ok[screen.kind]) ? NULL : hub_tr("选择", "決定", "Select"));
    hub_hints_extra(app,
                    confirm_hint,
                    hub_tr("返回", "戻る", "Back"),
                    screen.kind != MODS_UNCENSORED && screen.state_ok[screen.kind]
                        ? hub_tr("本地压缩包", "ローカル圧縮ファイル", "Local archive") : NULL,
                    screen.installed[screen.kind].installed ? hub_tr("卸载", "削除", "Remove") : NULL,
                    count > 5);
}

static bool get_local_path(HubApp *app)
{
    char header[96], guide[160];
    snprintf(header, sizeof(header),
             hub_tr("从%s安装本地补丁", "%sからローカルパッチをインストール", "Install an overlay from %s"),
             hub_storage_label());
    snprintf(guide, sizeof(guide), "%s",
             hub_tr("请输入 ZIP、RAR、7z 或 TAR 文件路径",
                    "ZIP・RAR・7z・TAR のパスを入力してください",
                    "Enter a ZIP, RAR, 7z or TAR path"));
    if (!hub_text_prompt(app, header, guide, hub_browse_root(), false,
                         screen.local, sizeof(screen.local)))
        return false;
    if (!hub_is_absolute_browse_path(screen.local) || !mods_archive_name(screen.local)) {
        char msg[160];
        snprintf(msg, sizeof(msg),
                 hub_tr("请输入以 %s 开头的 ZIP、RAR、7z 或 TAR 路径。",
                        "%s で始まる ZIP・RAR・7z・TAR のパスを入力してください。",
                        "Enter a ZIP, RAR, 7z or TAR path starting with %s."),
                 hub_is_absolute_browse_path("/") ? "/" : "sdmc:/");
        hub_toast(app, msg);
        return false;
    }
    return true;
}

static bool releases_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (working_input(input)) return true;
    if (input == HUB_BACK) {
        clear_catalog();
        return false;
    }
    if (input == HUB_ACTION && screen.kind != MODS_UNCENSORED && screen.state_ok[screen.kind]) {
        if (get_local_path(app)) {
            screen.operation = LOCAL;
            hub_push(app, "mods.confirm", game);
        }
        return true;
    }
    if (input == HUB_SECONDARY && screen.installed[screen.kind].installed) {
        screen.operation = REMOVE;
        return hub_push(app, "mods.confirm", game);
    }
    if (input == HUB_CONFIRM) {
        if (!kind_has_online_catalog()) {
            if (*focus == 0 && screen.kind != MODS_UNCENSORED && screen.state_ok[screen.kind]) {
                if (get_local_path(app)) {
                    screen.operation = LOCAL;
                    hub_push(app, "mods.confirm", game);
                }
            } else if (*focus == 1 && screen.installed[screen.kind].installed) {
                screen.operation = REMOVE;
                hub_push(app, "mods.confirm", game);
            }
            return true;
        }
        if (!hub_online_access_enabled()) return hub_push(app, "online.access", NULL);
        if (!screen.catalog.count) {
            start(app, game, BROWSE);
        } else if (*focus < screen.catalog.count && screen.state_ok[screen.kind]) {
            screen.base = (ModsRelease){0};
            screen.release = screen.catalog.rows[*focus];
            if (screen.release.patch) {
                for (size_t i = *focus + 1; i < screen.catalog.count; ++i)
                    if (!screen.catalog.rows[i].patch &&
                        screen.catalog.rows[i].file_id == screen.release.base_id &&
                        !strcmp(screen.catalog.rows[i].group, screen.release.group)) {
                        screen.base = screen.catalog.rows[i];
                        break;
                    }
                if (!screen.base.file_id) {
                    hub_dialog(app,
                               hub_tr("缺少依赖的基础完整版", "必要なベース版が見つかりません", "Required full release unavailable"),
                               hub_tr("此增量补丁无法单独安装。", "この差分パッチは単独ではインストールできません。", "This patch cannot be installed by itself."));
                    return true;
                }
            }
            screen.operation = INSTALL;
            hub_push(app, "mods.confirm", game);
        }
        return true;
    }
    return hub_move_focus(focus, release_count(), 1, 5, input);
}

static void confirm_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)focus;
    if (draw_progress(app, true)) return;
    hub_heading(app,
                screen.operation == REMOVE
                    ? hub_tr("确定卸载此补丁？", "パッチを削除しますか？", "Remove overlay?")
                    : hub_tr("确定安装此补丁？", "パッチをインストールしますか？", "Install overlay?"),
                game->name);
    const char *name = screen.operation == INSTALL ? screen.release.version : kind_label(screen.kind);
    const char *detail = screen.operation == REMOVE ?
        (screen.kind == MODS_UNCENSORED
            ? hub_tr("仅会移除独立的去码补丁文件。", "単体の無修正CGパッチのみ削除されます。", "Only the standalone CG patch will be removed.")
            : hub_tr("将还原被此补丁替换的原版文件。", "このパッチで置換されたファイルを元に戻します。", "The files replaced by this overlay will be restored.")) :
        screen.operation == LOCAL ? screen.local : screen.base.file_id ?
        hub_tr("如有需要会先安装基础完整版，再覆盖此增量补丁。", "必要に応じてベース版をインストールしてからパッチを適用します。", "Installs the required full release if needed, followed by this patch.") :
        hub_tr("安装前会自动备份原版文件，存档不受影响。", "適用前に元ファイルをバックアップします。セーブは変更されません。", "The installed game is backed up before publishing. Saves are not changed.");
    hub_empty(app, name, detail);
    hub_hints_extra(app, hub_tr("确认", "決定", "Confirm"), hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
}

static bool confirm_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    (void)focus;
    if (working_input(input)) return true;
    if (input != HUB_CONFIRM) return false;
    start(app, game, screen.operation);
    return true;
}

static bool available(const HubGame *game)
{
    return game != NULL;
}

void hub_register_mods(HubApp *app)
{
    static const HubScreen screens[] = {
        {"mods.categories", categories_draw, categories_input},
        {"mods.releases", releases_draw, releases_input},
        {"mods.confirm", confirm_draw, confirm_input},
    };
    static const HubActionEntry action = {.screen_id = "mods.categories", .available = available, .label_fn = mods_action_label};
    for (size_t i = 0; i < sizeof(screens) / sizeof(*screens); ++i)
        hub_register_screen(app, &screens[i]);
    hub_register_action(app, HUB_DETAIL_ACTION, &action);
    hub_lifecycle_register(&screen.lifecycle, on_lifecycle, NULL);
    atexit(finish);
}
