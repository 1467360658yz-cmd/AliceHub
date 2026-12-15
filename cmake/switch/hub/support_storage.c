#include "hub.h"
#include "platform.h"
#include "support_files.h"
#include "support_ui.h"

#include <pthread.h>
#include <stdlib.h>

static pthread_t worker;
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static HubLifecycleNode lifecycle;
static HubStorage result, display;
static bool running, done, operation_ok;

enum {
    STORAGE_JOB_SCAN = 0,
    STORAGE_JOB_CLEAR_CACHE = 1,
    STORAGE_JOB_CLEAR_SHADER_CACHE = 2,
};

enum {
    STORAGE_ROW_CLEAR_CACHE = 0,
    STORAGE_ROW_SHADER_CACHE_TOGGLE = 1,
    STORAGE_ROW_CLEAR_SHADER_CACHE = 2,
    STORAGE_ROW_FREE = 3,
    STORAGE_ROW_CAPACITY = 4,
    STORAGE_ROW_GAMES = 5,
    STORAGE_ROW_SAVES = 6,
    STORAGE_ROW_COUNT = 7,
};

static void *storage_job(void *arg)
{
    int mode = *(const int *)arg;
    bool ok = true;
    if (mode == STORAGE_JOB_CLEAR_CACHE)
        ok = hub_support_clear_cache(hub_root());
    else if (mode == STORAGE_JOB_CLEAR_SHADER_CACHE)
        ok = hub_support_clear_shader_cache(hub_root());
    HubStorage storage = hub_support_storage(hub_root());
    pthread_mutex_lock(&mutex);
    result = storage;
    operation_ok = ok;
    done = true;
    pthread_mutex_unlock(&mutex);
    hub_notify_redraw();
    return NULL;
}

static void join_storage(void)
{
    pthread_mutex_lock(&mutex);
    bool was_running = running;
    running = false;
    pthread_mutex_unlock(&mutex);
    if (was_running)
        pthread_join(worker, NULL);
}

static void on_storage_lifecycle(bool exiting, void *userdata)
{
    (void)userdata;
    if (exiting)
        join_storage();
}

static bool start_storage(HubApp *app, int mode)
{
    static const int job_modes[3] = {
        STORAGE_JOB_SCAN,
        STORAGE_JOB_CLEAR_CACHE,
        STORAGE_JOB_CLEAR_SHADER_CACHE,
    };
    if (mode < 0 || mode > 2)
        mode = STORAGE_JOB_SCAN;
    pthread_mutex_lock(&mutex);
    if (running) {
        pthread_mutex_unlock(&mutex);
        return false;
    }
    pthread_mutex_unlock(&mutex);
    pthread_attr_t attr;
    if (pthread_attr_init(&attr))
        return false;
    pthread_mutex_lock(&mutex);
    done = false;
    running = !pthread_attr_setstacksize(&attr, 128 * 1024) &&
              !pthread_create(&worker, &attr, storage_job, (void *)&job_modes[mode]);
    bool started = running;
    pthread_mutex_unlock(&mutex);
    pthread_attr_destroy(&attr);
    if (!started)
        hub_toast(app, support_tr("无法读取存储", "ストレージを読み込めません", "Could not read storage"));
    return started;
}

static void poll_storage(HubApp *app)
{
    pthread_mutex_lock(&mutex);
    bool ready = running && done;
    pthread_mutex_unlock(&mutex);
    if (!ready)
        return;
    join_storage();
    display = result;
    if (!operation_ok)
        hub_toast(app, support_tr("部分缓存无法清理", "一部のキャッシュを削除できません", "Some cache files could not be cleared"));
}

static void size_label(char text[32], uint64_t bytes)
{
    static const char *const units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    unsigned i = 0;
    double value = bytes;
    while (i < 4 && value >= 1024) {
        value /= 1024;
        i++;
    }
    if (i)
        snprintf(text, 32, "%.1f %s", value, units[i]);
    else
        snprintf(text, 32, "%llu B", (unsigned long long)bytes);
}

static const char *storage_title(void)
{
    return support_tr("缓存与存储", "キャッシュとストレージ", "Cache & Storage");
}

static void storage_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (*focus == (size_t)-1) {
        *focus = 0;
        if (!running)
            start_storage(app, STORAGE_JOB_SCAN);
    }
    poll_storage(app);
    hub_heading(app, storage_title(),
#ifdef ALICEHUB_LINUX
                running ? support_tr("正在读取存储…", "ストレージを確認中…", "Reading storage…") :
#else
                running ? support_tr("正在读取 SD 卡…", "SD カードを確認中…", "Reading SD card…") :
#endif
                !display.sizes_ok ? support_tr("部分使用量不可用", "一部の使用量は取得できません", "Some usage figures are unavailable") :
                support_tr("不会删除游戏、存档或下载数据", "ゲーム・セーブ・ダウンロードは削除されません", "Games, saves and downloads are not deleted"));
    if (running) {
        hub_hints(app, NULL, support_back(), NULL);
        return;
    }
    char used[6][32];
    const uint64_t values[] = {
        display.cache, display.free, display.capacity,
        display.games, display.saves, display.shader_cache
    };
    for (size_t i = 0; i < 6; i++)
        size_label(used[i], values[i]);

    bool shader_enabled = !hub_settings(app)->shader_cache_disabled;
    char shader_stats[64];
    if (display.shader_cache_files > 0) {
        snprintf(shader_stats, sizeof(shader_stats), "%zu %s · %s",
                 display.shader_cache_files,
                 support_tr("项", "件", "shaders"),
                 used[5]);
    } else {
        snprintf(shader_stats, sizeof(shader_stats), "%s",
                 support_tr("空", "なし", "Empty"));
    }

    const HubItem rows[STORAGE_ROW_COUNT] = {
        {support_tr("清理缓存", "キャッシュを削除", "Clear Cache"), used[0]},
        {support_tr("OpenGL ES 着色器二进制缓存", "OpenGL ES シェーダーキャッシュ", "OpenGL ES Shader Binary Cache"),
         shader_enabled ? support_tr("开启", "オン", "On") : support_tr("关闭", "オフ", "Off")},
        {support_tr("清空着色器缓存", "シェーダーキャッシュを消去", "Clear Shader Cache"), shader_stats},
#ifdef ALICEHUB_LINUX
        {support_tr("可用空间", "空き容量", "Free space"), display.volume_ok ? used[1] : "—"},
        {support_tr("总容量", "総容量", "Total capacity"), display.volume_ok ? used[2] : "—"},
#else
        {support_tr("SD 卡可用空间", "SD カードの空き容量", "SD card free space"), display.volume_ok ? used[1] : "—"},
        {support_tr("SD 卡总容量", "SD カードの総容量", "SD card capacity"), display.volume_ok ? used[2] : "—"},
#endif
        {support_tr("游戏", "ゲーム", "Games"), used[3]},
        {support_tr("存档", "セーブ", "Saves"), used[4]},
    };
    hub_list(app, STORAGE_ROW_COUNT, *focus, support_item, rows);
    const char *confirm_hint = NULL;
    if (*focus == STORAGE_ROW_CLEAR_CACHE || *focus == STORAGE_ROW_CLEAR_SHADER_CACHE)
        confirm_hint = support_tr("清理", "削除", "Clear");
    else if (*focus == STORAGE_ROW_SHADER_CACHE_TOGGLE)
        confirm_hint = support_tr("切换", "切替", "Toggle");
    hub_hints(app, confirm_hint, support_back(),
              support_tr("刷新", "更新", "Refresh"));
}

static bool storage_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)game;
    if (running)
        return event != HUB_BACK;
    if (event == HUB_ACTION)
        return start_storage(app, STORAGE_JOB_SCAN);
    if (*focus == STORAGE_ROW_SHADER_CACHE_TOGGLE &&
        (event == HUB_CONFIRM || event == HUB_LEFT || event == HUB_RIGHT)) {
        HubSettings next = *hub_settings(app);
        next.shader_cache_disabled = !next.shader_cache_disabled;
        if (!hub_apply_settings(app, &next)) {
            hub_dialog(app,
                       support_tr("无法保存设置", "設定を保存できません", "Could not save settings"),
                       support_tr("请检查存储目录是否可写。", "ストレージが書き込み可能か確認してください。", "Check that storage is writable."));
        }
        return true;
    }
    if (event == HUB_CONFIRM && *focus == STORAGE_ROW_CLEAR_CACHE)
        return hub_push(app, "support.clear-cache", NULL);
    if (event == HUB_CONFIRM && *focus == STORAGE_ROW_CLEAR_SHADER_CACHE)
        return hub_push(app, "support.clear-shader-cache", NULL);
    return hub_move_focus(focus, STORAGE_ROW_COUNT, 1, 5, event);
}

static void clear_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (*focus >= 2)
        *focus = 0;
    hub_heading(app, support_tr("清理缓存", "キャッシュを削除", "Clear Cache"),
                support_tr("仅删除临时缓存。保留游戏、存档和下载数据。",
                           "一時キャッシュのみ削除します。ゲーム・セーブ・ダウンロードは保持されます。",
                           "Only temporary cache files will be deleted. Games, saves and downloads are kept."));
    const HubItem rows[] = {
        {support_tr("取消", "キャンセル", "Cancel"), NULL},
        {support_tr("删除临时缓存", "一時キャッシュを削除", "Delete temporary cache"), NULL},
    };
    hub_list(app, 2, *focus, support_item, rows);
    hub_hints(app, support_tr("确定", "決定", "Select"), support_back(), NULL);
}

static bool clear_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)game;
    if (event == HUB_CONFIRM) {
        if (*focus == 1)
            start_storage(app, STORAGE_JOB_CLEAR_CACHE);
        hub_pop(app);
        return true;
    }
    return hub_move_focus(focus, 2, 1, 5, event);
}

static void clear_shader_draw(HubApp *app, size_t *focus, const HubGame *game)
{
    (void)game;
    if (*focus >= 2)
        *focus = 0;
    hub_heading(app, support_tr("清空着色器缓存", "シェーダーキャッシュを消去", "Clear Shader Cache"),
                support_tr("仅删除已编译的 OpenGL ES 着色器二进制，下次启动游戏会自动重建。",
                           "コンパイル済み OpenGL ES シェーダーキャッシュのみ削除します。次回起動時に自動生成されます。",
                           "Deletes compiled OpenGL ES shader binaries only. They will rebuild automatically on next launch."));
    const HubItem rows[] = {
        {support_tr("取消", "キャンセル", "Cancel"), NULL},
        {support_tr("删除着色器缓存", "シェーダーキャッシュを削除", "Delete shader cache"), NULL},
    };
    hub_list(app, 2, *focus, support_item, rows);
    hub_hints(app, support_tr("确定", "決定", "Select"), support_back(), NULL);
}

static bool clear_shader_input(HubApp *app, size_t *focus, const HubGame *game, HubInput event)
{
    (void)game;
    if (event == HUB_CONFIRM) {
        if (*focus == 1)
            start_storage(app, STORAGE_JOB_CLEAR_SHADER_CACHE);
        hub_pop(app);
        return true;
    }
    return hub_move_focus(focus, 2, 1, 5, event);
}

void support_register_storage(HubApp *app)
{
    static const HubScreen storage = {"support.storage", storage_draw, storage_input};
    static const HubScreen clear = {"support.clear-cache", clear_draw, clear_input};
    static const HubScreen clear_shader = {"support.clear-shader-cache", clear_shader_draw, clear_shader_input};
    static const HubActionEntry action = {.screen_id = "support.storage", .label_fn = storage_title};
    hub_lifecycle_register(&lifecycle, on_storage_lifecycle, NULL);
    if (atexit(join_storage))
        return;
    hub_register_screen(app, &storage);
    hub_register_screen(app, &clear);
    hub_register_screen(app, &clear_shader);
    hub_register_action(app, HUB_SETTING_ENTRY, &action);
}
