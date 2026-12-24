#include "mods.h"
#include "online_download.h"
#include "platform.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define TASK_ID "mods.overlay"

typedef enum { BROWSE, INSTALL, LOCAL, REMOVE } ModJob;
typedef enum { UID_CONFIRM_NONE, UID_CONFIRM_GENERATE, UID_CONFIRM_CLEAR } UidConfirmOp;

static struct {
    const ModsGame *descriptor;
    ModsKind kind;
    ModsCatalog catalog;
    ModsInstalled installed[3];
    bool state_ok[3];
    char installed_text[3][112];
    ModsRance10Uid uid_state;
    char uid_summary[112];
    UidConfirmOp uid_confirm_op;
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

static bool has_rance10_uid(void)
{
    return screen.descriptor && !strcmp(screen.descriptor->id, "rance10");
}

static void refresh_uid_state(const char *game_path)
{
    memset(&screen.uid_state, 0, sizeof(screen.uid_state));
    screen.uid_summary[0] = '\0';
    if (!has_rance10_uid() || !game_path || !*game_path)
        return;
    mods_rance10_uid_read(game_path, &screen.uid_state);
    if (screen.uid_state.is_launch_config_conflict)
        snprintf(screen.uid_summary, sizeof(screen.uid_summary), "%s",
                 hub_tr("启动配置冲突（已保护）", "起動設定と競合（保護済み）", "Launch config conflict (protected)"));
    else if (screen.uid_state.has_uid)
        snprintf(screen.uid_summary, sizeof(screen.uid_summary),
                 screen.uid_state.is_bound_locally
                     ? hub_tr("UID: %s · 已绑定", "UID: %s · 連携済", "UID: %s · Bound")
                     : "UID: %s",
                 screen.uid_state.uid);
    else if (screen.uid_state.is_malformed)
        snprintf(screen.uid_summary, sizeof(screen.uid_summary), "%s",
                 hub_tr("AsraTest.ini 格式异常", "AsraTest.ini 形式不正", "AsraTest.ini invalid"));
    else
        snprintf(screen.uid_summary, sizeof(screen.uid_summary), "%s",
                 hub_tr("未生成", "未生成", "Not generated"));
}

static void read_state(const HubGame *game)
{
    char path[HUB_PATH_SIZE];
    screen.descriptor = NULL;
    memset(screen.installed, 0, sizeof(screen.installed));
    memset(screen.state_ok, 0, sizeof(screen.state_ok));
    memset(screen.installed_text, 0, sizeof(screen.installed_text));
    memset(&screen.uid_state, 0, sizeof(screen.uid_state));
    screen.uid_summary[0] = '\0';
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
    refresh_uid_state(path);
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

static size_t overlay_category_count(void)
{
    return mods_game_has_uncensored(screen.descriptor) ? 2 : 1;
}

static size_t categories(void)
{
    return overlay_category_count() + (has_rance10_uid() ? 1 : 0);
}

static HubItem category_item(const void *unused, size_t i)
{
    (void)unused;
    if (has_rance10_uid() && i == overlay_category_count())
        return (HubItem){hub_tr("MOD UID 管理", "MOD UID 管理", "MOD UID Manager"), screen.uid_summary};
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
        if (has_rance10_uid() && *focus == overlay_category_count())
            return hub_push(app, "mods.uid", game);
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
                 hub_browse_root());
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

static void refresh_uid_for_game(const HubGame *game)
{
    char path[HUB_PATH_SIZE];
    if (hub_game_path(hub_root(), game, path))
        refresh_uid_state(path);
}

static HubItem uid_item(const void *unused, size_t i)
{
    (void)unused;
    static char bind_detail[128];
    const ModsRance10Uid *u = &screen.uid_state;
    switch (i) {
    case 0:
        if (u->is_bound_locally)
            snprintf(bind_detail, sizeof(bind_detail),
                     hub_tr("本地绑定缓存：已绑定（%s）", "ローカル連携：連携済（%s）", "Local bind cache: Bound (%s)"),
                     u->bound_uid);
        else if (u->has_bound)
            snprintf(bind_detail, sizeof(bind_detail),
                     hub_tr("本地绑定缓存：不一致（%s）", "ローカル連携：不一致（%s）", "Local bind cache: Mismatched (%s)"),
                     u->bound_uid);
        else
            snprintf(bind_detail, sizeof(bind_detail), "%s",
                     hub_tr("本地绑定缓存：未缓存 · AsraTest.ini", "ローカル連携：なし · AsraTest.ini", "Local bind cache: None · AsraTest.ini"));
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)
        return (HubItem){
            u->has_uid ? hub_tr("复制当前 UID", "現在のUIDをコピー", "Copy current UID")
                       : hub_tr("当前 UID 状态", "現在のUID状態", "Current UID status"),
            u->has_uid ? u->uid : screen.uid_summary
        };
#else
        return (HubItem){
            u->has_uid ? screen.uid_summary : hub_tr("当前 UID 状态", "現在のUID状態", "Current UID status"),
            bind_detail
        };
#endif
    case 1:
        return (HubItem){
            hub_tr("编辑 / 导入 UID", "UIDを編集・入力", "Edit / Import UID"),
            u->is_launch_config_conflict
                ? hub_tr("AsraTest.ini 为启动配置，禁止写入", "起動設定のため書き込み不可", "Protected: AsraTest.ini is a launch config")
                : hub_tr("输入 1–32 位纯数字（或 DKuid:…）", "1〜32桁の数字（または DKuid:…）", "Enter 1–32 digits (or DKuid:…)")
        };
    case 2:
        return (HubItem){
            hub_tr("随机生成新 UID", "ランダムUID生成", "Generate Random UID"),
            hub_tr("按日不落 MOD 规则生成 12 位 UID", "MOD規則で12桁のUIDを生成", "Generate 12-digit MOD UID")
        };
    case 3:
        return (HubItem){
            hub_tr("重置本地绑定缓存", "ローカル連携キャッシュ削除", "Reset Local Bind Cache"),
            u->has_bound_file
                ? hub_tr("删除 AsraBound.ini，保留当前 UID", "AsraBound.ini を削除（UIDは保持）", "Delete AsraBound.ini, keep UID")
                : hub_tr("当前无 AsraBound.ini 缓存", "AsraBound.ini はありません", "No AsraBound.ini present")
        };
    default:
        return (HubItem){
            hub_tr("清除 UID", "UIDを削除", "Clear UID"),
            hub_tr("删除 AsraTest.ini 与 AsraBound.ini", "AsraTest.ini と AsraBound.ini を削除", "Delete AsraTest.ini and AsraBound.ini")
        };
    }
}

static void uid_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    if (*focus == (size_t)-1) {
        *focus = 0;
        refresh_uid_for_game(game);
    }
    if (*focus >= 5) *focus = 0;
    hub_heading(app, hub_tr("MOD UID 管理", "MOD UID 管理", "MOD UID Manager"), screen.uid_summary);
    hub_list(app, 5, *focus, uid_item, NULL);
    hub_hints_extra(app, hub_tr("选择", "決定", "Select"), hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
}

static void uid_report_error(HubApp *app, ModsUidResult r)
{
    if (r == MODS_UID_INVALID)
        hub_toast(app, hub_tr("UID 格式无效：请输入 1–32 位纯数字（或 DKuid:数字）",
                              "無効なUIDです：1〜32桁の数字を入力してください",
                              "Invalid UID: enter 1–32 digits (or DKuid:digits)"));
    else if (r == MODS_UID_CONFLICT)
        hub_dialog(app, hub_tr("已保护启动配置", "起動設定を保護しました", "Launch config protected"),
                   hub_tr("AsraTest.ini 包含 System 4 启动配置（CodeName=），为防损坏未执行修改。",
                          "AsraTest.ini は System 4 起動設定（CodeName=）のため変更されませんでした。",
                          "AsraTest.ini contains a System 4 launch config (CodeName=) and was not modified."));
    else
        hub_toast(app, hub_tr("操作失败。", "操作に失敗しました。", "Operation failed."));
}

static bool uid_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    if (input != HUB_CONFIRM)
        return hub_move_focus(focus, 5, 1, 5, input);

    char path[HUB_PATH_SIZE];
    if (!hub_game_path(hub_root(), game, path))
        return true;
    refresh_uid_state(path);
    const ModsRance10Uid *u = &screen.uid_state;

    switch (*focus) {
    case 0:
        if (u->has_uid && hub_set_clipboard_text(u->uid)) {
            char msg[96];
            snprintf(msg, sizeof(msg), hub_tr("已复制 UID：%s", "UIDをコピーしました：%s", "Copied UID: %s"), u->uid);
            hub_toast(app, msg);
            return true;
        }
        {
            char detail[256];
            snprintf(detail, sizeof(detail), "%s\n%s",
                     screen.uid_summary,
                     u->is_bound_locally
                         ? hub_tr("本地绑定缓存（AsraBound.ini）：已绑定", "ローカル連携キャッシュ：連携済", "Local bind cache (AsraBound.ini): Bound")
                         : hub_tr("本地绑定缓存（AsraBound.ini）：未缓存", "ローカル連携キャッシュ：未キャッシュ", "Local bind cache (AsraBound.ini): Not cached"));
            hub_dialog(app, hub_tr("MOD UID 状态", "MOD UID 状態", "MOD UID Status"), detail);
        }
        return true;
    case 1: {
        if (u->is_launch_config_conflict) {
            uid_report_error(app, MODS_UID_CONFLICT);
            return true;
        }
        char buf[64];
        if (!hub_text_prompt(app,
                             hub_tr("编辑 / 导入 MOD UID", "MOD UID の編集・入力", "Edit / Import MOD UID"),
                             hub_tr("输入 1–32 位纯数字（或粘贴 DKuid:…）", "1〜32桁の数字（または DKuid:…）", "Enter 1–32 digits (or paste DKuid:…)"),
                             u->has_uid ? u->uid : "", false, buf, sizeof(buf)))
            return true;
        ModsUidResult r = mods_rance10_uid_write(path, buf, &screen.uid_state);
        refresh_uid_state(path);
        if (r == MODS_UID_OK) {
            char msg[96];
            snprintf(msg, sizeof(msg), hub_tr("已保存 UID：%s", "UIDを保存しました：%s", "Saved UID: %s"), screen.uid_state.uid);
            hub_toast(app, msg);
        } else {
            uid_report_error(app, r);
        }
        return true;
    }
    case 2:
        if (u->is_launch_config_conflict) {
            uid_report_error(app, MODS_UID_CONFLICT);
            return true;
        }
        if (u->has_uid) {
            screen.uid_confirm_op = UID_CONFIRM_GENERATE;
            return hub_push(app, "mods.uid.confirm", game);
        }
        {
            ModsUidResult r = mods_rance10_uid_generate_and_write(path, &screen.uid_state);
            refresh_uid_state(path);
            if (r == MODS_UID_OK) {
                char msg[96];
                snprintf(msg, sizeof(msg), hub_tr("已生成新 UID：%s", "新しいUIDを生成しました：%s", "Generated UID: %s"), screen.uid_state.uid);
                hub_toast(app, msg);
            } else {
                uid_report_error(app, r);
            }
        }
        return true;
    case 3:
        if (!u->has_bound_file) {
            hub_toast(app, hub_tr("当前没有本地绑定缓存。", "ローカル連携キャッシュはありません。", "No local bind cache to reset."));
            return true;
        }
        {
            ModsUidResult r = mods_rance10_uid_clear_bound(path, &screen.uid_state);
            refresh_uid_state(path);
            if (r == MODS_UID_OK)
                hub_toast(app, hub_tr("已清除本地绑定缓存。", "ローカル連携キャッシュを削除しました。", "Local bind cache cleared."));
            else
                uid_report_error(app, r);
        }
        return true;
    default:
        if (u->is_launch_config_conflict) {
            uid_report_error(app, MODS_UID_CONFLICT);
            return true;
        }
        if (!u->has_uid_file && !u->has_bound_file) {
            hub_toast(app, hub_tr("当前没有可清除的 UID 文件。", "削除できるUIDファイルがありません。", "No UID files to clear."));
            return true;
        }
        screen.uid_confirm_op = UID_CONFIRM_CLEAR;
        return hub_push(app, "mods.uid.confirm", game);
    }
}

static void uid_confirm_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)focus;
    bool gen = screen.uid_confirm_op == UID_CONFIRM_GENERATE;
    hub_heading(app,
                gen ? hub_tr("确定生成新 UID 覆盖当前值？", "新しいUIDで上書きしますか？", "Replace current UID?")
                    : hub_tr("确定清除 UID 文件？", "UIDファイルを削除しますか？", "Clear UID files?"),
                game->name);
    hub_empty(app,
              screen.uid_summary,
              gen ? hub_tr("将写入新的 12 位随机 UID，并清除本地绑定缓存（AsraBound.ini）。",
                           "新しいランダム12桁UIDを書き込み、AsraBound.ini を削除します。",
                           "Writes a new 12-digit random UID and clears local bind cache (AsraBound.ini).")
                  : hub_tr("将删除 AsraTest.ini 与 AsraBound.ini，下次启动 MOD 时自动生成新 UID。",
                           "AsraTest.ini と AsraBound.ini を削除します。次回起動時に新規作成されます。",
                           "Deletes AsraTest.ini and AsraBound.ini. The MOD will generate a new UID on next launch."));
    hub_hints_extra(app, hub_tr("确认", "決定", "Confirm"), hub_tr("返回", "戻る", "Back"), NULL, NULL, false);
}

static bool uid_confirm_input(HubApp *app, size_t *focus, const HubGame *game, HubInput input)
{
    (void)focus;
    if (input != HUB_CONFIRM)
        return false;
    char path[HUB_PATH_SIZE];
    if (!hub_game_path(hub_root(), game, path))
        return true;
    ModsUidResult r = screen.uid_confirm_op == UID_CONFIRM_GENERATE
        ? mods_rance10_uid_generate_and_write(path, &screen.uid_state)
        : mods_rance10_uid_clear(path, &screen.uid_state);
    refresh_uid_state(path);
    hub_pop(app);
    if (r == MODS_UID_OK) {
        if (screen.uid_confirm_op == UID_CONFIRM_GENERATE) {
            char msg[96];
            snprintf(msg, sizeof(msg), hub_tr("已生成新 UID：%s", "新しいUIDを生成しました：%s", "Generated UID: %s"), screen.uid_state.uid);
            hub_toast(app, msg);
        } else {
            hub_toast(app, hub_tr("已清除 UID 文件。", "UIDファイルを削除しました。", "UID files cleared."));
        }
    } else {
        uid_report_error(app, r);
    }
    screen.uid_confirm_op = UID_CONFIRM_NONE;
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
        {"mods.uid", uid_draw, uid_input},
        {"mods.uid.confirm", uid_confirm_draw, uid_confirm_input},
    };
    static const HubActionEntry action = {.screen_id = "mods.categories", .available = available, .label_fn = mods_action_label};
    for (size_t i = 0; i < sizeof(screens) / sizeof(*screens); ++i)
        hub_register_screen(app, &screens[i]);
    hub_register_action(app, HUB_DETAIL_ACTION, &action);
    hub_lifecycle_register(&screen.lifecycle, on_lifecycle, NULL);
    atexit(finish);
}
