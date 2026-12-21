#include "hub.h"
#include "install_transaction.h"
#include "official_store.h"
#include "online_install.h"
#include "platform.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef __SWITCH__
#include <switch.h>
#endif
#include <unistd.h>

#define TERMS_URL "https://github.com/TomorrowX6/AliceHub/blob/main/docs/online-download-terms.md"
#define TASK_ID "online.install"
#define COUNT(array) (sizeof(array) / sizeof(*(array)))

typedef struct { const char *id, *title; } OnlineGame;
#include "online_catalog.inc"

typedef enum { INSPECT, INSTALL, CLEAR } JobKind;
typedef enum { IDLE, ACTIVE, PAUSED, FAILED, COMPLETED, CANCELED } TaskState;
enum { RUN, PAUSE, CANCEL };

static struct {
    pthread_t thread;
    atomic_bool done;
    atomic_int stop;
    bool live, locked, okay, rollback_failed;
    JobKind kind;
    const OnlineGame *game;
    OnlinePlan plan;
    char error[160];
} job;

static struct {
    const OnlineGame *game;
    OnlinePlan plan;
    bool ready, okay;
    char error[160];
} preview;

static struct {
    const OnlineGame *game;
    OnlinePlan plan;
    TaskState state;
    bool clearing;
} task;

static bool consent, recovery_ok;
static HubLifecycleNode lifecycle;
static char query[65];

static bool consent_path(char out[HUB_PATH_SIZE])
{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/.online-consent-v1", hub_root());
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

bool hub_online_access_enabled(void)
{
    return consent;
}

bool hub_online_worker_busy(void)
{
    return job.live && !atomic_load(&job.done);
}

typedef struct {
    OnlineTransfer transfer;
    char step[128];
    uint64_t base, total, start, last;
    unsigned cached_permille;
} InstallRun;

static bool stopping(void *unused)
{
    (void)unused;
    return atomic_load(&job.stop) != RUN;
}

static void publish(const char *detail, HubProgressState state, unsigned permille)
{
    HubProgress p = {.id = TASK_ID, .permille = permille, .state = state};
    snprintf(p.title, sizeof(p.title), "%s", job.game->title);
    snprintf(p.detail, sizeof(p.detail), "%s", detail);
    hub_progress_publish(&p);
}

static unsigned position(uint64_t done, uint64_t total)
{
    if (!total)
        return 0;
    return (unsigned)((done > total ? total : done) * 1000 / total);
}

static void stage(void *arg, const char *name, uint64_t done, uint64_t total)
{
    InstallRun *run = arg;
    run->base = done;
    run->total = total;
    run->start = run->last = hub_monotonic_ns();
    snprintf(run->step, sizeof(run->step), "%s", name);
    unsigned current = position(done, total);
    if (current >= run->cached_permille)
        run->cached_permille = 0;
    publish(run->step, HUB_PROGRESS_ACTIVE, run->cached_permille ? run->cached_permille : current);
}

static void report(void *arg, uint64_t present, uint64_t received)
{
    InstallRun *run = arg;
    uint64_t now = hub_monotonic_ns();
    if (!received && present) {
        unsigned current = position(run->base + present, run->total);
        publish(hub_tr("正在校验已下载的数据", "ダウンロード済みデータを確認中", "Checking cached download"),
                HUB_PROGRESS_ACTIVE, current > run->cached_permille ? current : run->cached_permille);
        run->start = now;
        return;
    }
    if (now - run->last < UINT64_C(200000000))
        return;
    run->cached_permille = 0;
    run->last = now;
    double elapsed = (now - run->start) / 1e9;
    if (elapsed <= 0.0)
        elapsed = 0.001;
    char detail[160];
    snprintf(detail, sizeof(detail), "%.105s · %.1f MiB/s", run->step, received / elapsed / 1048576);
    publish(detail, HUB_PROGRESS_ACTIVE, position(run->base + present, run->total));
}

static void *work(void *unused)
{
    (void)unused;
    InstallRun run = {.transfer = {.stopping = stopping, .report = report, .reuse_connection = true}};
    run.transfer.context = &run;
    if (job.kind == INSTALL)
        run.cached_permille = job.plan.cached_permille;
    if (job.kind != INSPECT)
        publish(job.kind == CLEAR
                    ? hub_tr("正在清理下载缓存", "キャッシュを削除中", "Removing cached downloads")
                    : hub_tr("正在获取下载清单", "マニフェストを取得中", "Fetching manifest"),
                HUB_PROGRESS_ACTIVE, run.cached_permille);
    if (job.kind == CLEAR) {
        job.okay = online_clear_cache(job.game->id);
    } else if (!hub_socket_acquire()) {
        snprintf(run.transfer.error, sizeof(run.transfer.error), "%s",
                 hub_tr("网络不可用", "ネットワークを利用できません", "Network unavailable"));
    } else {
        if (!hub_https_ready())
            snprintf(run.transfer.error, sizeof(run.transfer.error), "%s",
                     hub_tr("HTTPS 初始化失败", "HTTPS を初期化できませんでした", "Could not initialize HTTPS"));
        else if (job.kind == INSPECT)
            job.okay = online_inspect(job.game->id, &job.plan, &run.transfer);
        else
            job.okay = online_install(job.game->id, &job.plan, &run.transfer, stage);
        online_transfer_cleanup(&run.transfer);
        hub_socket_release();
    }
    if (!job.okay && job.kind == INSTALL && !run.transfer.rollback_failed &&
        atomic_load(&job.stop) == CANCEL) {
        job.okay = online_clear_cache(job.game->id);
        job.kind = CLEAR;
    }
    job.rollback_failed = run.transfer.rollback_failed;
    snprintf(job.error, sizeof(job.error), "%s", *run.transfer.error ? run.transfer.error :
             job.kind == CLEAR
                 ? hub_tr("无法清理下载缓存", "ダウンロードキャッシュを削除できませんでした", "Could not remove the download cache")
                 : hub_tr("操作未能完成", "操作を完了できませんでした", "Operation could not finish"));
    atomic_store(&job.done, true);
    hub_notify_redraw();
    return NULL;
}

static void join_job(void)
{
    if (!job.live)
        return;
    pthread_join(job.thread, NULL);
    job.live = false;
    if (job.locked) {
        hub_exit_unlock();
        job.locked = false;
    }
}

static void collect(HubApp *app)
{
    if (!job.live || !atomic_load(&job.done))
        return;
    join_job();
    if (job.kind == INSPECT) {
        preview.ready = true;
        preview.okay = job.okay;
        preview.plan = job.plan;
        snprintf(preview.error, sizeof(preview.error), "%s", atomic_load(&job.stop) == PAUSE
#ifdef ALICEHUB_VITA
                 ? hub_tr("清单请求已暂停，按确认键重试", "マニフェスト取得を一時停止しました。決定で再試行", "Manifest request paused; press Confirm to retry")
#else
                 ? hub_tr("清单请求已暂停，按确认键重试", "マニフェスト取得を一時停止しました。決定で再試行", "Manifest request paused; press A to retry")
#endif
                 : job.error);
        return;
    }
    task.clearing = false;
    unsigned permille = 0;
    HubProgress items[16];
    size_t count = hub_progress_snapshot(items, COUNT(items));
    for (size_t i = 0; i < count; ++i)
        if (!strcmp(items[i].id, TASK_ID))
            permille = items[i].permille;
    if (job.kind == INSTALL && !job.okay)
        task.plan.cached_permille = permille;
    if (job.rollback_failed) {
        recovery_ok = false;
        task.state = FAILED;
        publish(job.error, HUB_PROGRESS_FAILED, permille);
    } else if (job.kind == CLEAR && job.okay) {
        task.state = CANCELED;
        publish(hub_tr("已取消并清理未完成文件", "キャンセルし一時ファイルを削除しました", "Canceled; partial files removed"), HUB_PROGRESS_DONE, 0);
    } else if (job.kind == INSTALL && job.okay) {
        task.state = COMPLETED;
        publish(hub_tr("校验通过并已安装", "検証完了・インストール済み", "Verified and installed"), HUB_PROGRESS_DONE, 1000);
        if (preview.game == job.game) {
            preview.plan.installed = true;
            preview.plan.conflict = false;
        }
        if (!hub_refresh_library(app))
            hub_toast(app, hub_tr("已安装，但游戏库刷新失败", "インストールしましたが、ライブラリの更新に失敗しました", "Installed, but the library could not be refreshed"));
    } else if (atomic_load(&job.stop) == PAUSE) {
        task.state = PAUSED;
        publish(hub_tr("已暂停，已保留断点数据", "一時停止中（途中データを保持）", "Paused; partial files kept"), HUB_PROGRESS_DONE, permille);
    } else {
        task.state = FAILED;
        publish(job.kind == CLEAR
                    ? hub_tr("无法清理下载缓存", "ダウンロードキャッシュを削除できませんでした", "Could not remove the download cache")
                    : job.error,
                HUB_PROGRESS_FAILED, permille);
    }
}

static bool start(HubApp *app, JobKind kind, const OnlineGame *game, const OnlinePlan *plan)
{
    collect(app);
    if (job.live) {
        hub_toast(app, hub_tr("已有其他在线任务正在运行", "別のオンライン処理が実行中です", "Another online operation is running"));
        return false;
    }
    if (kind != CLEAR && (!consent || !recovery_ok)) {
        hub_toast(app, hub_tr("在线访问未启用或安装恢复不可用", "オンラインアクセスまたは復旧機能が利用できません", "Online access or install recovery is unavailable"));
        return false;
    }
    atomic_store(&job.stop, RUN);
    atomic_store(&job.done, false);
    job.okay = false;
    job.kind = kind;
    job.game = game;
    job.plan = plan ? *plan : (OnlinePlan){0};
    hub_exit_lock();
    job.locked = true;
    pthread_attr_t attr;
    bool started = false;
    if (pthread_attr_init(&attr) == 0) {
        started = pthread_attr_setstacksize(&attr, 512 * 1024) == 0 &&
                  pthread_create(&job.thread, &attr, work, NULL) == 0;
        pthread_attr_destroy(&attr);
    }
    if (!started) {
        if (job.locked) {
            hub_exit_unlock();
            job.locked = false;
        }
        hub_toast(app, hub_tr("无法启动在线下载线程", "オンライン処理を開始できませんでした", "Could not start the online worker"));
        return false;
    }
    job.live = true;
    if (kind != INSPECT) {
        task.game = game;
        if (plan)
            task.plan = *plan;
        task.state = ACTIVE;
        task.clearing = kind == CLEAR;
    }
    return true;
}

static void pause_work(void)
{
    int running = RUN;
    atomic_compare_exchange_strong(&job.stop, &running, PAUSE);
}

static void finish(void)
{
    hub_lifecycle_unregister(&lifecycle);
    if (job.live) {
        pause_work();
        join_job();
    }
}

static void on_lifecycle(bool exiting, void *unused)
{
    (void)unused;
    pause_work();
    if (exiting && job.live)
        join_job();
}

static bool save_consent(bool enabled)
{
    char path[HUB_PATH_SIZE];
    if (!consent_path(path))
        return false;
    if (!enabled)
        return !unlink(path) || errno == ENOENT;
    FILE *file = fopen(path, "wb");
    if (!file)
        return false;
    bool okay = fputc('1', file) != EOF && !fflush(file);
#ifndef ALICEHUB_VITA
    if (okay && fsync(fileno(file)) != 0 && errno != EINVAL && errno != ENOSYS)
        okay = false;
#endif
    okay = !fclose(file) && okay;
    if (!okay)
        unlink(path);
    return okay;
}

static bool load_consent(void)
{
    char path[HUB_PATH_SIZE];
    if (!consent_path(path))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    bool okay = fgetc(file) == '1' && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return okay;
}

static void terms_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)focus;
    (void)unused;
    hub_heading(app,
                hub_tr("在线下载条款", "オンラインダウンロード規約", "Online Download terms"),
                hub_tr("免责声明与使用条款", "免責事項と利用規約", "DISCLAIMER & TERMS OF USE"));
    hub_link_card(app,
                  hub_tr("开启在线下载前，请在 GitHub 阅读完整条款。",
                         "オンラインダウンロードを有効にする前に GitHub で全文をご確認ください。",
                         "Read the full terms on GitHub before enabling online downloads."),
                  TERMS_URL);
    hub_hints_extra(app,
                    hub_tr("已阅读并同意", "同意して有効化", "Read & Agree"),
                    hub_tr("拒绝", "同意しない", "Decline"),
                    hub_tr("浏览器打开", "ブラウザーで開く", "Open in browser"),
                    NULL, false);
}

static bool terms_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput input)
{
    (void)focus;
    (void)unused;
    if (input == HUB_ACTION) {
#ifdef ALICEHUB_LINUX
        bool ok = hub_open_url(TERMS_URL);
        hub_wait_for_release(app);
        if (!ok)
            hub_toast(app, hub_tr("浏览器不可用，请使用其他设备查看。", "ブラウザーを利用できません。他の端末でご確認ください。", "Browser unavailable. Use another device."));
#else
        WebCommonConfig config;
        WebCommonReply reply;
        WebExitReason reason;
        Result rc = webPageCreate(&config, TERMS_URL);
        if (R_SUCCEEDED(rc))
            rc = webConfigShow(&config, &reply);
        hub_wait_for_release(app);
        if (R_FAILED(rc) || R_FAILED(webReplyGetExitReason(&reply, &reason)) ||
            reason == WebExitReason_ErrorDialog)
            hub_toast(app, hub_tr("浏览器不可用，请使用其他设备查看。", "ブラウザーを利用できません。他の端末でご確認ください。", "Browser unavailable. Use another device."));
#endif
        return true;
    }
    if (input != HUB_CONFIRM)
        return false;
    if (save_consent(true)) {
        consent = true;
        hub_pop(app);
    } else
        hub_toast(app, hub_tr("无法保存在线下载同意状态", "オンラインダウンロードの同意状態を保存できません", "Could not save Online Install consent"));
    return true;
}

static const char *online_access_label(void)
{
    return hub_tr("在线下载开关", "オンラインアクセス", "Online access");
}

static void access_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)focus;
    (void)unused;
    collect(app);
    hub_heading(app, online_access_label(),
                consent ? hub_tr("已开启", "有効", "Enabled") : hub_tr("已关闭", "無効", "Disabled"));
    hub_empty(app,
              consent ? hub_tr("关闭在线下载", "オンラインインストールを無効化", "Stop Online Install")
                      : hub_tr("在线下载已关闭", "オンラインインストールはオフです", "Online Install is off"),
              consent ? hub_tr("关闭后会暂停进行中的下载，本地游戏不受影响。",
                               "無効にすると進行中の作業を一時停止します。ローカルゲームは引き続き利用できます。",
                               "Disabling pauses active work. Local games remain available.")
                      : hub_tr("在线下载为可选功能，同意条款后即可浏览在线目录。",
                               "オンライン機能は任意です。規約に同意するとカタログを利用できます。",
                               "Online access is optional. Accept the terms to use the catalog."));
    hub_hints(app,
              consent ? hub_tr("关闭", "無効化", "Disable") : hub_tr("阅读条款", "規約を読む", "Read terms"),
              hub_tr("返回", "戻る", "Back"), NULL);
}

static bool access_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput input)
{
    (void)focus;
    (void)unused;
    if (input != HUB_CONFIRM)
        return false;
    if (!consent)
        hub_push(app, "online.terms", NULL);
    else if (save_consent(false)) {
        pause_work();
        consent = false;
    } else
        hub_toast(app, hub_tr("无法保存关闭状态", "無効化を保存できませんでした", "Could not disable Online Install"));
    return true;
}

static bool contains(const char *s, const char *token)
{
    size_t n = strlen(token);
    for (; *s; ++s)
        if (!strncasecmp(s, token, n))
            return true;
    return !n;
}

typedef struct {
    const OnlineGame *games[COUNT(online_games)];
    size_t count;
} CatalogView;

static CatalogView view_catalog(void)
{
    CatalogView view = {0};
    for (size_t i = 0; i < COUNT(online_games); ++i)
        if (contains(online_games[i].title, query) || contains(online_games[i].id, query))
            view.games[view.count++] = &online_games[i];
    return view;
}

static HubItem catalog_item(const void *data, size_t i)
{
    const OnlineGame *game = ((const CatalogView *)data)->games[i];
    return (HubItem){game->title, game->id};
}

static bool catalog_artwork(const void *data, size_t i, char key[HUB_PATH_SIZE])
{
    const OnlineGame *game = ((const CatalogView *)data)->games[i];
    return (size_t)snprintf(key, HUB_PATH_SIZE, "%s", game->id) < HUB_PATH_SIZE;
}

static const char *online_catalog_label(void)
{
    return hub_tr("在线目录", "オンラインカタログ", "Online catalog");
}

static const char *online_tasks_label(void)
{
    return hub_tr("下载任务", "ダウンロードタスク", "Download tasks");
}

static void catalog_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    collect(app);
    hub_heading(app, online_catalog_label(), *query && consent ? query : "ALICEHUB CDN");
    if (!recovery_ok) {
        hub_empty(app,
                  hub_tr("需要恢复存储安装状态", "インストールの復旧が必要です", "Install recovery needed"),
                  hub_tr("在线安装暂不可用，本地游戏仍可正常运行。",
                         "オンラインインストールは現在利用できませんが、ローカルゲームは起動できます。",
                         "Online installs are unavailable. Local games can still be used."));
        hub_hints(app, NULL, hub_tr("返回", "戻る", "Back"), hub_tr("任务", "タスク", "Tasks"));
    } else if (!consent) {
        hub_empty(app,
                  hub_tr("在线下载已关闭", "オンラインインストールはオフです", "Online Install is off"),
                  hub_tr("连接 CDN 前请先阅读并同意条款。",
                         "CDN に接続する前に利用規約を確認して同意してください。",
                         "Read and accept the terms before contacting the CDN."));
        hub_hints(app, hub_tr("阅读条款", "規約を読む", "Read terms"),
                  hub_tr("返回", "戻る", "Back"), hub_tr("任务", "タスク", "Tasks"));
    } else {
        CatalogView view = view_catalog();
        if (*focus >= view.count)
            *focus = 0;
        if (view.count)
            hub_list_art(app, view.count, *focus, catalog_item, catalog_artwork, &view);
        else
            hub_empty(app,
                      hub_tr("没有匹配的游戏", "一致するゲームがありません", "No matching games"),
#ifdef ALICEHUB_VITA
                      hub_tr("按 △ 修改搜索关键词。", "△ で検索語を変更します。", "Press △ to change the search."));
#else
                      hub_tr("按 Y 修改搜索关键词。", "Y で検索語を変更します。", "Press Y to change the search."));
#endif
        hub_hints_extra(app, view.count ? hub_tr("详情", "詳細", "Details") : NULL,
                        hub_tr("返回", "戻る", "Back"),
                        hub_tr("任务", "タスク", "Tasks"),
                        hub_tr("搜索", "検索", "Search"), view.count > 5);
    }
}

static void search(HubApp *app, size_t *focus)
{
    char input[sizeof(query)] = {0};
    if (hub_text_prompt(app,
                        hub_tr("搜索在线目录", "オンラインカタログを検索", "Search the online catalog"),
                        hub_tr("输入游戏名称的一部分", "ゲーム名の一部を入力", "Enter part of a game name"),
                        query, false, input, sizeof(input))) {
        strcpy(query, input);
        *focus = 0;
    }
}

static bool catalog_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput input)
{
    (void)unused;
    if (input == HUB_ACTION) {
        hub_push(app, "online.tasks", NULL);
        return true;
    }
    if (!recovery_ok)
        return false;
    if (!consent)
        return input == HUB_CONFIRM && hub_push(app, "online.terms", NULL);
    if (input == HUB_SECONDARY) {
        search(app, focus);
        return true;
    }
    CatalogView view = view_catalog();
    if (input == HUB_CONFIRM && *focus < view.count) {
        const OnlineGame *game = view.games[*focus];
        if (start(app, INSPECT, game, NULL)) {
            memset(&preview, 0, sizeof(preview));
            preview.game = game;
            hub_push(app, "online.detail", NULL);
        }
        return true;
    }
    return hub_move_focus(focus, view.count, 1, 5, input);
}

enum { ONLINE_DETAIL_SUPPORT_ROW = 5, ONLINE_DETAIL_ROW_COUNT = 6 };
typedef struct { HubItem rows[ONLINE_DETAIL_ROW_COUNT]; size_t count; } Detail;

static HubItem detail_item(const void *data, size_t i)
{
    return ((const Detail *)data)->rows[i];
}

static void size_text(char text[32], uint64_t bytes)
{
    snprintf(text, 32, "%.1f MiB", bytes / 1048576.0);
}

static void detail_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    collect(app);
    if (!preview.game)
        return;
    const OnlinePlan *plan = &preview.plan;
    hub_heading(app, preview.game->title,
                preview.ready && preview.okay ? plan->game.name
                                              : hub_tr("在线清单", "オンラインマニフェスト", "Online manifest"));
    if (!preview.ready) {
        hub_empty(app,
                  hub_tr("正在获取清单…", "マニフェストを取得中…", "Fetching manifest"),
                  hub_tr("可以随时返回，无需等待。", "完了を待たずに戻ることができます。", "You can go back without waiting."));
        hub_hints_extra(app, NULL, hub_tr("返回", "戻る", "Back"),
                        hub_tr("任务", "タスク", "Tasks"),
                        hub_official_store_hint_label(), false);
    } else if (!preview.okay) {
        hub_empty(app,
                  hub_tr("无法加载安装信息", "インストール詳細を読み込めません", "Could not load install details"),
                  preview.error);
        hub_hints_extra(app, hub_tr("重试", "再試行", "Retry"),
                        hub_tr("返回", "戻る", "Back"),
                        hub_tr("任务", "タスク", "Tasks"),
                        hub_official_store_hint_label(), false);
    } else {
        char download[32], stage_space[32], sd[32], stores[48];
        size_text(download, plan->download_bytes);
        size_text(stage_space, plan->stage_bytes);
        size_text(sd, plan->available_bytes);
        size_t store_count = hub_official_store_count_for_id(preview.game->id);
        snprintf(stores, sizeof(stores),
                 hub_tr("%zu 个官方渠道", "%zu 件の公式ストア",
                        store_count == 1 ? "%zu official store" : "%zu official stores"),
                 store_count);
        Detail detail = {.rows = {
            {hub_tr("引擎", "エンジン", "Engine"), hub_engines[plan->game.engine].label},
            {hub_tr("状态", "状態", "Status"),
             plan->installed ? hub_tr("已安装", "インストール済み", "Installed")
                             : plan->conflict ? hub_tr("目录已占用", "フォルダーが使用中", "Folder occupied")
                             : hub_tr("未安装", "未インストール", "Not installed")},
            {hub_tr("预计剩余下载量", "残りダウンロード量（目安）", "Remaining download (upper estimate)"), download},
            {plan->archives
                 ? hub_tr("暂存文件（另需解压空间）", "一時ファイル（展開容量別途）", "Staged files (plus archive expansion)")
                 : hub_tr("暂存文件大小", "一時ファイル容量", "Staged files"),
             stage_space},
            {hub_tr("可用空间（提交前保留旧版）", "空き容量（完了まで旧版を保持）", "Free space (old install stays until commit)"), sd},
            {hub_official_store_action_label(), stores}
        }, .count = ONLINE_DETAIL_ROW_COUNT};
        if (*focus >= detail.count)
            *focus = 0;
        hub_list(app, detail.count, *focus, detail_item, &detail);
        const char *confirm_hint = *focus == ONLINE_DETAIL_SUPPORT_ROW
            ? hub_tr("打开", "開く", "Open")
            : plan->conflict ? NULL
            : plan->installed ? hub_tr("确认更新", "更新を確認", "Review update")
                              : hub_tr("确认安装", "インストール確認", "Review install");
        hub_hints_extra(app, confirm_hint,
                        hub_tr("返回", "戻る", "Back"),
                        hub_tr("任务", "タスク", "Tasks"),
                        hub_official_store_hint_label(),
                        detail.count > 5);
    }
}

static bool detail_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput input)
{
    (void)unused;
    collect(app);
    if (input == HUB_ACTION) {
        hub_push(app, "online.tasks", NULL);
        return true;
    }
    if (input == HUB_SECONDARY && preview.game) {
        hub_official_store_open_online(app, preview.game->id, preview.game->title);
        return true;
    }
    if (preview.ready && preview.okay && input != HUB_CONFIRM)
        return hub_move_focus(focus, ONLINE_DETAIL_ROW_COUNT, 1, 5, input);
    if (input != HUB_CONFIRM || !preview.ready)
        return false;
    if (!preview.okay) {
        if (start(app, INSPECT, preview.game, NULL))
            preview.ready = false;
    } else if (*focus == ONLINE_DETAIL_SUPPORT_ROW) {
        if (preview.game)
            hub_official_store_open_online(app, preview.game->id, preview.game->title);
    } else if (!preview.plan.conflict)
        hub_push(app, "online.confirm", NULL);
    return true;
}

static void confirm_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)focus;
    (void)unused;
    collect(app);
    bool update = preview.plan.installed;
    hub_heading(app,
                update ? hub_tr("更新游戏", "ゲームを更新", "Update game")
                       : hub_tr("安装游戏", "ゲームをインストール", "Install game"),
                preview.game->title);
    hub_empty(app,
              update ? hub_tr("覆盖现有游戏文件？", "インストール済みファイルを上書きしますか？", "Replace installed game files?")
                     : hub_tr("开始下载并安装？", "ダウンロードしてインストールしますか？", "Download and install?"),
              update ? hub_tr("MOD 和本地修改会被替换，独立存档会保留。",
                              "MOD や変更点は上書きされます。独立したセーブは保持されます。",
                              "Mods and game edits are replaced. Separate saves are kept.")
                     : hub_tr("下载完成后会自动校验并添加到游戏库。",
                              "ダウンロードは検証後にライブラリへ追加されます。",
                              "The download is verified before adding the game to your library."));
    hub_hints(app,
              update ? hub_tr("更新", "更新", "Update") : hub_tr("安装", "インストール", "Install"),
              hub_tr("返回", "戻る", "Back"), NULL);
}

static bool confirm_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput input)
{
    (void)focus;
    (void)unused;
    if (input != HUB_CONFIRM)
        return false;
    if (start(app, INSTALL, preview.game, &preview.plan)) {
        hub_pop(app);
        hub_push(app, "online.tasks", NULL);
    }
    return true;
}

typedef struct { HubProgress items[16]; size_t count; char percent[16][36]; } Drawer;

static Drawer drawer(void)
{
    Drawer view = {0};
    view.count = hub_progress_snapshot(view.items, COUNT(view.items));
    for (size_t i = 0; i < view.count; ++i) {
        const HubProgress *p = &view.items[i];
        const char *status = p->state == HUB_PROGRESS_ACTIVE
            ? hub_tr("进行中", "進行中", "Active")
            : p->state == HUB_PROGRESS_FAILED
            ? hub_tr("失败", "失敗", "Failed")
            : hub_tr("完成", "完了", "Done");
        if (!strcmp(p->id, TASK_ID))
            status = task.state == PAUSED
                ? hub_tr("已暂停", "一時停止", "Paused")
                : task.state == CANCELED
                ? hub_tr("已取消", "キャンセル", "Canceled")
                : status;
        snprintf(view.percent[i], sizeof(view.percent[i]), "%u%% %s", p->permille / 10, status);
    }
    return view;
}

static HubItem task_item(const void *data, size_t i)
{
    const Drawer *view = data;
    return (HubItem){view->items[i].title, view->percent[i]};
}

static void tasks_draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    collect(app);
    Drawer view = drawer();
    if (*focus >= view.count)
        *focus = 0;
    bool own = view.count && !strcmp(view.items[*focus].id, TASK_ID);
    hub_heading(app, online_tasks_label(), view.count ? view.items[*focus].detail : hub_platform_badge());
    if (view.count)
        hub_list(app, view.count, *focus, task_item, &view);
    else
        hub_empty(app,
                  hub_tr("暂无下载任务", "ダウンロードタスクはありません", "No download tasks"),
                  hub_tr("从在线目录选择游戏安装后，可在此查看进度。",
                         "オンラインカタログからインストールすると進捗がここに表示されます。",
                         "Install a title from the online catalog to see its progress here."));
    const char *confirm = NULL, *action = NULL;
    if (own) {
        if (task.state == ACTIVE && !task.clearing) {
            confirm = hub_tr("暂停", "一時停止", "Pause");
            action = hub_tr("取消", "キャンセル", "Cancel");
        } else if (task.state == PAUSED || task.state == FAILED) {
            if (consent && recovery_ok)
                confirm = task.state == PAUSED ? hub_tr("继续下载", "再開", "Resume")
                                               : hub_tr("重试", "再試行", "Retry");
            action = hub_tr("清除缓存", "キャッシュ削除", "Clear cache");
        } else if (task.state != ACTIVE)
            action = hub_tr("关闭", "閉じる", "Dismiss");
    }
    hub_hints_extra(app, confirm, hub_tr("返回", "戻る", "Back"), action, NULL, view.count > 5);
}

static bool tasks_input(HubApp *app, size_t *focus, const HubGame *unused, HubInput input)
{
    (void)unused;
    collect(app);
    Drawer view = drawer();
    bool own = *focus < view.count && !strcmp(view.items[*focus].id, TASK_ID);
    if (own && input == HUB_CONFIRM && !task.clearing) {
        if (task.state == ACTIVE)
            pause_work();
        else if (task.state == PAUSED || task.state == FAILED)
            start(app, INSTALL, task.game, &task.plan);
        return true;
    }
    if (own && input == HUB_ACTION && !(task.state == ACTIVE && task.clearing)) {
        if (task.state == ACTIVE)
            atomic_store(&job.stop, CANCEL);
        else if (task.state == PAUSED || task.state == FAILED)
            start(app, CLEAR, task.game, NULL);
        else {
            hub_progress_remove(TASK_ID);
            task.state = IDLE;
        }
        return true;
    }
    return hub_move_focus(focus, view.count, 1, 5, input);
}

void hub_register_online(HubApp *app)
{
    static const HubScreen screens[] = {
        {"online.catalog", catalog_draw, catalog_input},
        {"online.access", access_draw, access_input},
        {"online.terms", terms_draw, terms_input},
        {"online.detail", detail_draw, detail_input},
        {"online.confirm", confirm_draw, confirm_input},
        {"online.tasks", tasks_draw, tasks_input}
    };
    static const HubActionEntry entries[] = {
        {.screen_id = "online.catalog", .label_fn = online_catalog_label},
        {.screen_id = "online.tasks", .label_fn = online_tasks_label},
        {.screen_id = "online.access", .label_fn = online_access_label}
    };
    for (size_t i = 0; i < COUNT(screens); ++i)
        hub_register_screen(app, &screens[i]);
    for (size_t i = 0; i < COUNT(entries); ++i)
        hub_register_action(app, HUB_SETTING_ENTRY, &entries[i]);
    consent = load_consent();
    recovery_ok = hub_install_recover(hub_root());
    if (!recovery_ok)
        hub_toast(app, hub_tr("部分中断的安装未能恢复", "中断されたインストールの一部を復元できませんでした", "Some interrupted installs could not be recovered"));
    hub_lifecycle_register(&lifecycle, on_lifecycle, NULL);
    atexit(finish);
}
