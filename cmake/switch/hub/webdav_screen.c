#include "hub.h"
#include "platform.h"
#include "webdav_sync.h"

#include <dirent.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

typedef enum {
    WD_JOB_NONE = 0,
    WD_JOB_TEST,
    WD_JOB_SYNC_ALL,
    WD_JOB_EXIT_UPLOAD,
} WebDavJobKind;

enum {
    ROW_ENABLE = 0,
    ROW_AUTO,
    ROW_GAMES,
    ROW_URL,
    ROW_USER,
    ROW_PASS,
    ROW_REMOTE_PATH,
    ROW_TEST,
    ROW_SYNC_NOW,
    ROW_CLEAR,
    ROW_COUNT_MAX
};

static pthread_t worker;
static bool worker_running;
static WebDavJobKind active_job = WD_JOB_NONE;
static atomic_bool worker_done;
static atomic_bool worker_stop;
static bool worker_ok;
static HubWebDavSummary worker_summary;
static char worker_status[160];
static HubLifecycleNode lifecycle_node;

/* Snapshots passed to background thread */
static HubWebDavConfig job_cfg;
static char job_root[HUB_PATH_SIZE];
static HubGame job_game;
static char job_save_dir[HUB_PATH_SIZE];
static char job_game_key[HUB_WEBDAV_KEY_SIZE];
static HubGame *job_lib_games;
static size_t job_lib_count;

static HubWebDavConfig ui_cfg;
static bool ui_cfg_loaded;
static char ui_test_status[160];
static char ui_sync_status[160];
static char ui_games_summary[64];
static char (*picker_keys)[HUB_WEBDAV_KEY_SIZE];
static size_t picker_count;
static size_t picker_cap;

static void picker_clear(void)
{
    free(picker_keys);
    picker_keys = NULL;
    picker_count = 0;
    picker_cap = 0;
}

static void picker_add_unique(const char *key)
{
    if (!key || !*key || key[0] == '.')
        return;
    for (size_t i = 0; i < picker_count; ++i) {
        if (!strcmp(picker_keys[i], key))
            return;
    }
    if (picker_count == picker_cap) {
        size_t next_cap = picker_cap ? picker_cap * 2 : 16;
        char (*next)[HUB_WEBDAV_KEY_SIZE] = realloc(picker_keys, next_cap * sizeof(*next));
        if (!next)
            return;
        picker_keys = next;
        picker_cap = next_cap;
    }
    snprintf(picker_keys[picker_count], HUB_WEBDAV_KEY_SIZE, "%s", key);
    picker_count++;
}

static int cmp_picker_key(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

static void picker_refresh(HubApp *app)
{
    picker_count = 0;
    const char *root = hub_root();
    const HubLibrary *lib = hub_library(app);
    if (lib) {
        for (size_t i = 0; i < lib->count; ++i) {
            char save_path[HUB_PATH_SIZE];
            char key[HUB_WEBDAV_KEY_SIZE];
            if (hub_game_save_path(root, &lib->games[i], save_path) &&
                hub_webdav_derive_game_key(save_path, lib->games[i].name, key)) {
                picker_add_unique(key);
            }
        }
    }
    for (int eng = 0; eng < HUB_ENGINE_COUNT; ++eng) {
        char saves_dir[HUB_PATH_SIZE];
        if ((size_t)snprintf(saves_dir, sizeof(saves_dir), "%s/%s/saves",
                             root, hub_engines[eng].id) >= sizeof(saves_dir))
            continue;
        DIR *dp = opendir(saves_dir);
        if (!dp)
            continue;
        for (struct dirent *ent; (ent = readdir(dp));) {
            if (ent->d_name[0] == '.')
                continue;
            picker_add_unique(ent->d_name);
        }
        closedir(dp);

        /* Also include custom launch entry saves under <saves_dir>/.launch-entries/<game>/<hash> */
        char entry_root[HUB_PATH_SIZE];
        if ((size_t)snprintf(entry_root, sizeof(entry_root), "%s/%s", saves_dir, HUB_ENTRY_SAVES) < sizeof(entry_root)) {
            DIR *edp = opendir(entry_root);
            if (edp) {
                char (*egames)[HUB_WEBDAV_KEY_SIZE] = NULL;
                size_t ecount = 0, ecap = 0;
                for (struct dirent *ent; (ent = readdir(edp));) {
                    if (ent->d_name[0] == '.')
                        continue;
                    if (ecount == ecap) {
                        size_t next_cap = ecap ? ecap * 2 : 8;
                        char (*next)[HUB_WEBDAV_KEY_SIZE] = realloc(egames, next_cap * sizeof(*next));
                        if (!next)
                            break;
                        egames = next;
                        ecap = next_cap;
                    }
                    snprintf(egames[ecount++], HUB_WEBDAV_KEY_SIZE, "%s", ent->d_name);
                }
                closedir(edp);
                for (size_t i = 0; i < ecount; ++i) {
                    char gdir[HUB_PATH_SIZE];
                    if ((size_t)snprintf(gdir, sizeof(gdir), "%s/%s", entry_root, egames[i]) >= sizeof(gdir))
                        continue;
                    DIR *hdp = opendir(gdir);
                    if (!hdp)
                        continue;
                    for (struct dirent *ent; (ent = readdir(hdp));) {
                        if (ent->d_name[0] == '.')
                            continue;
                        char full[HUB_PATH_SIZE];
                        char key[HUB_WEBDAV_KEY_SIZE];
                        if ((size_t)snprintf(full, sizeof(full), "%s/%s", gdir, ent->d_name) < sizeof(full) &&
                            hub_webdav_derive_game_key(full, NULL, key)) {
                            picker_add_unique(key);
                        }
                    }
                    closedir(hdp);
                }
                free(egames);
            }
        }
    }
    for (size_t i = 0; i < ui_cfg.selected_count && i < HUB_WEBDAV_MAX_SELECTED; ++i) {
        picker_add_unique(ui_cfg.selected_games[i]);
    }
    if (picker_count > 1)
        qsort(picker_keys, picker_count, sizeof(*picker_keys), cmp_picker_key);
}

static void ensure_ui_cfg(void)
{
    if (!ui_cfg_loaded) {
        (void)hub_webdav_config_load(hub_root(), &ui_cfg);
        ui_cfg_loaded = true;
    }
}

static void save_ui_cfg(HubApp *app)
{
    if (!hub_webdav_config_save(hub_root(), &ui_cfg)) {
        hub_toast(app, hub_tr("无法保存 WebDAV 配置",
                              "WebDAV 設定を保存できません",
                              "Could not save WebDAV settings"));
    }
}

static void format_summary(const HubWebDavSummary *s, char out[160])
{
    if (s->pulled == 0 && s->pushed == 0 && s->conflicts == 0) {
        snprintf(out, 160, "%s",
                 hub_tr("存档已是最新", "セーブは最新です", "Saves are up to date"));
    } else if (s->conflicts > 0) {
        snprintf(out, 160,
                 hub_tr("同步完成：拉取 %u，上传 %u，冲突 %u",
                        "同期完了：取得 %u、送信 %u、競合 %u",
                        "Synced: %u pulled, %u pushed, %u conflicts"),
                 s->pulled, s->pushed, s->conflicts);
    } else {
        snprintf(out, 160,
                 hub_tr("同步完成：拉取 %u，上传 %u",
                        "同期完了：取得 %u、送信 %u",
                        "Synced: %u pulled, %u pushed"),
                 s->pulled, s->pushed);
    }
}

static void *worker_main(void *arg)
{
    (void)arg;
    HubWebDavSummary s = {0};
    bool ok = false;

    if (active_job == WD_JOB_TEST) {
        ok = hub_webdav_test_connection(&job_cfg, &worker_stop, s.error);
    } else if (active_job == WD_JOB_SYNC_ALL) {
        HubProgress p = {
            .id = "webdav",
            .permille = 500,
            .state = HUB_PROGRESS_ACTIVE,
        };
        snprintf(p.title, sizeof(p.title), "%s",
                 hub_tr("WebDAV 存档同步", "WebDAV セーブ同期", "WebDAV Save Sync"));
        snprintf(p.detail, sizeof(p.detail), "%s",
                 hub_tr("正在同步全部存档…", "全セーブを同期中…", "Syncing all saves..."));
        hub_progress_publish(&p);

        HubLibrary lib = {.games = job_lib_games, .count = job_lib_count};
        ok = hub_webdav_sync_all(job_root, &lib, &job_cfg, HUB_WEBDAV_TWO_WAY, &worker_stop, &s);
        hub_progress_remove("webdav");
    } else if (active_job == WD_JOB_EXIT_UPLOAD) {
        HubProgress p = {
            .id = "webdav",
            .permille = 500,
            .state = HUB_PROGRESS_ACTIVE,
        };
        snprintf(p.title, sizeof(p.title), "%s",
                 hub_tr("WebDAV 自动上传", "WebDAV 自動アップロード", "WebDAV Auto Upload"));
        snprintf(p.detail, sizeof(p.detail), "%s", job_game.name);
        hub_progress_publish(&p);

        ok = hub_webdav_sync_dir(job_root, &job_cfg, job_game_key, job_save_dir,
                                 &job_game, HUB_WEBDAV_UPLOAD_ONLY, &worker_stop, &s);
        hub_progress_remove("webdav");
    }

    worker_ok = ok;
    worker_summary = s;
    if (ok) {
        if (active_job == WD_JOB_TEST) {
            snprintf(worker_status, sizeof(worker_status), "%s",
                     hub_tr("连接成功", "接続に成功しました", "Connection successful"));
        } else {
            format_summary(&s, worker_status);
        }
    } else {
        snprintf(worker_status, sizeof(worker_status), "%s",
                 s.error[0] ? s.error : hub_tr("操作失败", "処理に失敗しました", "Operation failed"));
    }
    atomic_store(&worker_done, true);
    hub_notify_redraw();
    return NULL;
}

static void finish_worker_if_done(HubApp *app)
{
    if (!worker_running || !atomic_load(&worker_done))
        return;
    pthread_join(worker, NULL);
    worker_running = false;
    free(job_lib_games);
    job_lib_games = NULL;
    job_lib_count = 0;

    WebDavJobKind done_kind = active_job;
    active_job = WD_JOB_NONE;
    if (done_kind == WD_JOB_TEST) {
        snprintf(ui_test_status, sizeof(ui_test_status), "%s", worker_status);
    } else if (done_kind == WD_JOB_SYNC_ALL) {
        snprintf(ui_sync_status, sizeof(ui_sync_status), "%s", worker_status);
    }
    if (app && (done_kind == WD_JOB_TEST || done_kind == WD_JOB_SYNC_ALL))
        hub_toast(app, worker_status);
}

static void on_lifecycle(bool exiting, void *userdata)
{
    (void)userdata;
    if (!exiting)
        return;
    atomic_store(&worker_stop, true);
    if (worker_running) {
        pthread_join(worker, NULL);
        worker_running = false;
        active_job = WD_JOB_NONE;
        free(job_lib_games);
        job_lib_games = NULL;
        job_lib_count = 0;
        hub_progress_remove("webdav");
    }
    picker_clear();
}

static bool start_job(HubApp *app, WebDavJobKind kind)
{
    finish_worker_if_done(app);
    if (worker_running)
        return false;
    if (!hub_https_ready()) {
        if (app)
            hub_toast(app, hub_tr("网络模块未就绪", "ネットワークが利用できません", "Network not ready"));
        return false;
    }
    active_job = kind;
    atomic_store(&worker_done, false);
    atomic_store(&worker_stop, false);
    worker_ok = false;
    worker_status[0] = '\0';
    if (pthread_create(&worker, NULL, worker_main, NULL) != 0) {
        active_job = WD_JOB_NONE;
        free(job_lib_games);
        job_lib_games = NULL;
        job_lib_count = 0;
        return false;
    }
    worker_running = true;
    return true;
}

bool hub_webdav_worker_busy(void)
{
    if (worker_running && atomic_load(&worker_done))
        finish_worker_if_done(NULL);
    return worker_running;
}

void hub_webdav_sync_before_launch(const char *root, const HubGame *game)
{
    if (!root || !game || !hub_https_ready())
        return;
    HubWebDavConfig cfg;
    if (!hub_webdav_config_load(root, &cfg) || !hub_webdav_config_is_auto_active(&cfg))
        return;
    char save_dir[HUB_PATH_SIZE];
    if (!hub_game_save_path(root, game, save_dir))
        return;
    char key[HUB_WEBDAV_KEY_SIZE];
    if (!hub_webdav_derive_game_key(save_dir, game->name, key))
        return;
    if (!hub_webdav_should_sync_game(&cfg, key))
        return;
    HubWebDavSummary s = {0};
    atomic_bool stop = false;
    (void)hub_webdav_sync_dir(root, &cfg, key, save_dir, game, HUB_WEBDAV_TWO_WAY, &stop, &s);
}

void hub_webdav_start_exit_upload(const char *root, const HubGame *game)
{
    if (!root || !game || !hub_https_ready())
        return;
    finish_worker_if_done(NULL);
    if (worker_running)
        return;
    HubWebDavConfig cfg;
    if (!hub_webdav_config_load(root, &cfg) || !hub_webdav_config_is_auto_active(&cfg))
        return;
    char save_dir[HUB_PATH_SIZE];
    if (!hub_game_save_path(root, game, save_dir))
        return;
    char key[HUB_WEBDAV_KEY_SIZE];
    if (!hub_webdav_derive_game_key(save_dir, game->name, key))
        return;
    if (!hub_webdav_should_sync_game(&cfg, key))
        return;

    job_cfg = cfg;
    snprintf(job_root, sizeof(job_root), "%s", root);
    job_game = *game;
    snprintf(job_save_dir, sizeof(job_save_dir), "%s", save_dir);
    snprintf(job_game_key, sizeof(job_game_key), "%s", key);
    job_lib_games = NULL;
    job_lib_count = 0;
    (void)start_job(NULL, WD_JOB_EXIT_UPLOAD);
}

static size_t row_count(void)
{
    ensure_ui_cfg();
    return hub_webdav_config_is_configured(&ui_cfg) ? ROW_COUNT_MAX : (ROW_COUNT_MAX - 1);
}

static HubItem row_item(const void *data, size_t index)
{
    (void)data;
    ensure_ui_cfg();
    switch (index) {
    case ROW_ENABLE:
        return (HubItem){
            hub_tr("启用 WebDAV 同步", "WebDAV 同期を有効化", "Enable WebDAV Sync"),
            ui_cfg.enabled ? hub_tr("已开启", "ON", "Enabled") : hub_tr("已停用", "OFF", "Disabled")
        };
    case ROW_AUTO:
        return (HubItem){
            hub_tr("自动同步", "自動同期", "Auto Sync"),
            ui_cfg.auto_sync
                ? hub_tr("开启（启动前同步、退出时上传）", "ON（起動前同期・終了時送信）", "On (sync launch, upload exit)")
                : hub_tr("关闭（仅手动同步）", "OFF（手動のみ）", "Off (manual only)")
        };
    case ROW_GAMES:
        if (ui_cfg.sync_all_games) {
            snprintf(ui_games_summary, sizeof(ui_games_summary), "%s",
                     hub_tr("全部游戏", "すべてのゲーム", "All games"));
        } else {
            snprintf(ui_games_summary, sizeof(ui_games_summary),
                     hub_tr("已选 %zu 款", "%zu 件選択", "%zu selected"),
                     ui_cfg.selected_count);
        }
        return (HubItem){
            hub_tr("同步游戏", "同期対象ゲーム", "Sync Games"),
            ui_games_summary
        };
    case ROW_URL:
        return (HubItem){
            hub_tr("服务器地址", "サーバー URL", "Server URL"),
            ui_cfg.server_url[0] ? ui_cfg.server_url : hub_tr("未设置", "未設定", "Not set")
        };
    case ROW_USER:
        return (HubItem){
            hub_tr("用户名", "ユーザー名", "Username"),
            ui_cfg.username[0] ? ui_cfg.username : hub_tr("未设置", "未設定", "Not set")
        };
    case ROW_PASS:
        return (HubItem){
            hub_tr("密码", "パスワード", "Password"),
            ui_cfg.password[0] ? "••••••••" : hub_tr("未设置", "未設定", "Not set")
        };
    case ROW_REMOTE_PATH:
        return (HubItem){
            hub_tr("远程路径", "リモートパス", "Remote Path"),
            ui_cfg.remote_path[0] ? ui_cfg.remote_path : HUB_WEBDAV_DEFAULT_REMOTE_PATH
        };
    case ROW_TEST:
        return (HubItem){
            hub_tr("测试连接", "接続テスト", "Test Connection"),
            (worker_running && active_job == WD_JOB_TEST)
                ? hub_tr("正在测试…", "接続確認中…", "Testing...")
                : (ui_test_status[0] ? ui_test_status : NULL)
        };
    case ROW_SYNC_NOW:
        return (HubItem){
            hub_tr("立即同步存档", "セーブを今すぐ同期", "Sync Saves Now"),
            (worker_running && active_job == WD_JOB_SYNC_ALL)
                ? hub_tr("正在同步…", "同期中…", "Syncing...")
                : (ui_sync_status[0] ? ui_sync_status
                   : hub_tr("冲突保留副本，覆盖前自动备份", "競合時はコピー保持・上書き前バックアップ", "Keeps conflict copies & auto-backups"))
        };
    case ROW_CLEAR:
        return (HubItem){
            hub_tr("清除配置", "設定を削除", "Clear Settings"),
            hub_tr("仅移除本地配置，不删存档", "ローカル設定のみ削除", "Removes local settings only")
        };
    default:
        return (HubItem){"", NULL};
    }
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    finish_worker_if_done(app);
    ensure_ui_cfg();
    size_t count = row_count();
    if (*focus >= count)
        *focus = 0;
    hub_heading(app,
                hub_tr("WebDAV 存档同步", "WebDAV セーブ同期", "WebDAV Save Sync"),
                hub_tr("跨平台存档同步  /  ALICEHUB", "クロスプラットフォーム同期  /  ALICEHUB", "CLOUD SAVE SYNC  /  ALICEHUB"));
    hub_list(app, count, *focus, row_item, &app);
    const char *confirm = (*focus == ROW_ENABLE || *focus == ROW_AUTO)
        ? hub_tr("切换", "切替", "Toggle")
        : hub_tr("选择", "決定", "Select");
    hub_hints_extra(app, confirm, hub_tr("返回", "戻る", "Back"), NULL, NULL, count > 5);
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    finish_worker_if_done(app);
    ensure_ui_cfg();
    size_t count = row_count();
    if ((*focus == ROW_ENABLE || *focus == ROW_AUTO) && (event == HUB_LEFT || event == HUB_RIGHT)) {
        if (worker_running)
            return true;
        if (*focus == ROW_ENABLE)
            ui_cfg.enabled = !ui_cfg.enabled;
        else
            ui_cfg.auto_sync = !ui_cfg.auto_sync;
        if (hub_webdav_config_is_configured(&ui_cfg))
            save_ui_cfg(app);
        return true;
    }
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, count, 1, 5, event);
    if (worker_running) {
        hub_toast(app, hub_tr("后台同步任务正在运行，请稍候", "同期処理中です。お待ちください", "Sync is currently running"));
        return true;
    }

    if (*focus == ROW_ENABLE) {
        ui_cfg.enabled = !ui_cfg.enabled;
        if (hub_webdav_config_is_configured(&ui_cfg))
            save_ui_cfg(app);
    } else if (*focus == ROW_AUTO) {
        ui_cfg.auto_sync = !ui_cfg.auto_sync;
        if (hub_webdav_config_is_configured(&ui_cfg))
            save_ui_cfg(app);
    } else if (*focus == ROW_GAMES) {
        picker_refresh(app);
        hub_push(app, "settings.webdav.games", NULL);
    } else if (*focus == ROW_URL) {
        char buf[HUB_WEBDAV_URL_SIZE] = {0};
        if (hub_text_prompt(app,
                            hub_tr("WebDAV 服务器地址", "WebDAV サーバー URL", "WebDAV Server URL"),
                            "https://example.com/dav/",
                            ui_cfg.server_url, false, buf, sizeof(buf))) {
            char norm[HUB_WEBDAV_URL_SIZE];
            if (!hub_webdav_normalize_url(buf, norm)) {
                hub_toast(app, hub_tr("服务器地址无效", "サーバー URL が無効です", "Invalid server URL"));
            } else {
                snprintf(ui_cfg.server_url, sizeof(ui_cfg.server_url), "%s", norm);
                if (ui_cfg.server_url[0]) {
                    ui_cfg.enabled = true;
                    save_ui_cfg(app);
                }
            }
        }
    } else if (*focus == ROW_USER) {
        char buf[HUB_WEBDAV_USER_SIZE] = {0};
        if (hub_text_prompt(app,
                            hub_tr("WebDAV 用户名", "WebDAV ユーザー名", "WebDAV Username"),
                            hub_tr("输入用户名", "ユーザー名を入力", "Enter username"),
                            ui_cfg.username, false, buf, sizeof(buf))) {
            snprintf(ui_cfg.username, sizeof(ui_cfg.username), "%s", buf);
            if (hub_webdav_config_is_configured(&ui_cfg))
                save_ui_cfg(app);
        }
    } else if (*focus == ROW_PASS) {
        char buf[HUB_WEBDAV_PASS_SIZE] = {0};
        if (hub_text_prompt(app,
                            hub_tr("WebDAV 密码", "WebDAV パスワード", "WebDAV Password"),
                            hub_tr("输入密码或应用专用密码", "パスワードまたはアプリパスワードを入力", "Enter password or app password"),
                            "", false, buf, sizeof(buf))) {
            snprintf(ui_cfg.password, sizeof(ui_cfg.password), "%s", buf);
            if (hub_webdav_config_is_configured(&ui_cfg))
                save_ui_cfg(app);
        }
    } else if (*focus == ROW_REMOTE_PATH) {
        char buf[HUB_WEBDAV_PATH_SIZE] = {0};
        if (hub_text_prompt(app,
                            hub_tr("WebDAV 远程路径", "WebDAV リモートパス", "WebDAV Remote Path"),
                            HUB_WEBDAV_DEFAULT_REMOTE_PATH,
                            ui_cfg.remote_path, false, buf, sizeof(buf))) {
            char norm[HUB_WEBDAV_PATH_SIZE];
            if (hub_webdav_normalize_remote_path(buf, norm)) {
                snprintf(ui_cfg.remote_path, sizeof(ui_cfg.remote_path), "%s",
                         norm[0] ? norm : HUB_WEBDAV_DEFAULT_REMOTE_PATH);
                if (hub_webdav_config_is_configured(&ui_cfg))
                    save_ui_cfg(app);
            }
        }
    } else if (*focus == ROW_TEST) {
        if (!hub_webdav_config_is_configured(&ui_cfg)) {
            hub_toast(app, hub_tr("请先填写服务器地址", "先にサーバー URL を入力してください", "Set a server URL first"));
            return true;
        }
        job_cfg = ui_cfg;
        snprintf(job_root, sizeof(job_root), "%s", hub_root());
        job_lib_games = NULL;
        job_lib_count = 0;
        (void)start_job(app, WD_JOB_TEST);
    } else if (*focus == ROW_SYNC_NOW) {
        if (!hub_webdav_config_is_configured(&ui_cfg)) {
            hub_toast(app, hub_tr("请先填写服务器地址", "先にサーバー URL を入力してください", "Set a server URL first"));
            return true;
        }
        if (!ui_cfg.sync_all_games && ui_cfg.selected_count == 0) {
            hub_toast(app, hub_tr("请先选择至少一款要同步的游戏",
                                  "同期するゲームを1つ以上選択してください",
                                  "Select at least one game to sync"));
            return true;
        }
        save_ui_cfg(app);
        job_cfg = ui_cfg;
        snprintf(job_root, sizeof(job_root), "%s", hub_root());
        const HubLibrary *lib = hub_library(app);
        job_lib_games = NULL;
        job_lib_count = 0;
        if (lib && lib->count > 0) {
            job_lib_games = malloc(lib->count * sizeof(*job_lib_games));
            if (job_lib_games) {
                memcpy(job_lib_games, lib->games, lib->count * sizeof(*job_lib_games));
                job_lib_count = lib->count;
            }
        }
        (void)start_job(app, WD_JOB_SYNC_ALL);
    } else if (*focus == ROW_CLEAR) {
        hub_webdav_config_clear(hub_root());
        hub_webdav_config_defaults(&ui_cfg);
        ui_test_status[0] = '\0';
        ui_sync_status[0] = '\0';
        hub_toast(app, hub_tr("已清除 WebDAV 配置", "WebDAV 設定を削除しました", "WebDAV settings cleared"));
    }
    return true;
}

static HubItem picker_row_item(const void *data, size_t index)
{
    (void)data;
    ensure_ui_cfg();
    if (index == 0) {
        return (HubItem){
            hub_tr("同步全部游戏", "すべてのゲームを同期", "Sync All Games"),
            ui_cfg.sync_all_games ? hub_tr("已开启", "ON", "Enabled") : hub_tr("已停用", "OFF", "Disabled")
        };
    }
    size_t gi = index - 1;
    if (gi < picker_count) {
        bool selected = hub_webdav_is_game_selected(&ui_cfg, picker_keys[gi]);
        return (HubItem){
            picker_keys[gi],
            selected ? hub_tr("已选择", "選択済み", "Selected") : hub_tr("未选择", "未選択", "Not selected")
        };
    }
    return (HubItem){"", NULL};
}

static void picker_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    ensure_ui_cfg();
    size_t count = ui_cfg.sync_all_games ? 1 : (1 + picker_count);
    if (*focus >= count)
        *focus = 0;
    hub_heading(app,
                hub_tr("选择同步游戏", "同期するゲームを選択", "Select Games to Sync"),
                hub_tr("WEBDAV  /  同步范围", "WEBDAV  /  同期範囲", "WEBDAV  /  SYNC SCOPE"));
    hub_list(app, count, *focus, picker_row_item, NULL);
    const char *action = (!ui_cfg.sync_all_games && picker_count > 0)
        ? hub_tr("全选/清空", "全選択/解除", "All / None")
        : NULL;
    hub_hints_extra(app, hub_tr("切换", "切替", "Toggle"), hub_tr("返回", "戻る", "Back"),
                    action, NULL, count > 5);
}

static bool picker_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    ensure_ui_cfg();
    size_t count = ui_cfg.sync_all_games ? 1 : (1 + picker_count);
    if (event == HUB_ACTION && !ui_cfg.sync_all_games && picker_count > 0) {
        size_t max_selectable = picker_count < HUB_WEBDAV_MAX_SELECTED ? picker_count : HUB_WEBDAV_MAX_SELECTED;
        if (ui_cfg.selected_count >= max_selectable) {
            ui_cfg.selected_count = 0;
        } else if (picker_count > HUB_WEBDAV_MAX_SELECTED) {
            ui_cfg.sync_all_games = true;
            ui_cfg.selected_count = 0;
        } else {
            ui_cfg.selected_count = 0;
            for (size_t i = 0; i < picker_count; ++i) {
                snprintf(ui_cfg.selected_games[ui_cfg.selected_count], HUB_WEBDAV_KEY_SIZE, "%s", picker_keys[i]);
                ui_cfg.selected_count++;
            }
        }
        if (hub_webdav_config_is_configured(&ui_cfg))
            save_ui_cfg(app);
        return true;
    }
    if (*focus == 0 && (event == HUB_LEFT || event == HUB_RIGHT || event == HUB_CONFIRM)) {
        ui_cfg.sync_all_games = !ui_cfg.sync_all_games;
        if (hub_webdav_config_is_configured(&ui_cfg))
            save_ui_cfg(app);
        return true;
    }
    if (event != HUB_CONFIRM)
        return hub_move_focus(focus, count, 1, 5, event);
    if (!ui_cfg.sync_all_games && *focus > 0 && (*focus - 1) < picker_count) {
        if (!hub_webdav_toggle_selected_game(&ui_cfg, picker_keys[*focus - 1])) {
            hub_toast(app, hub_tr("最多选择 64 款游戏，更多请开启“同步全部游戏”",
                                  "最大64件までです。「すべてのゲームを同期」を使用してください",
                                  "Max 64 games; enable Sync All Games for more"));
        } else if (hub_webdav_config_is_configured(&ui_cfg)) {
            save_ui_cfg(app);
        }
    }
    return true;
}

static const char *setting_label(void)
{
    return hub_tr("WebDAV 存档同步", "WebDAV セーブ同期", "WebDAV Save Sync");
}

bool hub_register_webdav(HubApp *app)
{
    static const HubScreen screen = {"settings.webdav", draw, input};
    static const HubScreen picker_screen = {"settings.webdav.games", picker_draw, picker_input};
    static const HubActionEntry entry = {NULL, "settings.webdav", NULL, setting_label};
    hub_lifecycle_register(&lifecycle_node, on_lifecycle, NULL);
    return hub_register_screen(app, &screen) &&
           hub_register_screen(app, &picker_screen) &&
           hub_register_action(app, HUB_SETTING_ENTRY, &entry);
}
