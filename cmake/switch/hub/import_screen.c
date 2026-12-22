#include "local_import.h"
#include "platform.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TASK_ID "local-import.copy"

typedef struct {
    char *name;
    bool folder;
} FileItem;

static struct {
    char dir[HUB_PATH_SIZE], source[HUB_PATH_SIZE], error[160];
    FileItem *files;
    size_t count;
    pthread_t thread;
    bool running, locked, ok;
    atomic_bool cancel, done;
    uint64_t last_progress_ns;
    char last_progress_detail[160];
    HubLifecycleNode lifecycle;
    HubGame game;
} screen;

static bool at_fs_root(const char *dir)
{
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_VITA)
    return !dir || dir[0] == '\0';
#elif defined(ALICEHUB_LINUX)
    return !strcmp(dir, "/");
#else
    return !strcmp(dir, "sdmc:/");
#endif
}

static bool can_import_dir(const char *dir)
{
    if (at_fs_root(dir))
        return false;
#ifdef ALICEHUB_WINDOWS
    if (strlen(dir) == 3 && dir[1] == ':' && dir[2] == '/')
        return false;
#elif defined(ALICEHUB_VITA)
    if (!strcmp(dir, "ux0:/") || !strcmp(dir, "uma0:/") || !strcmp(dir, "imc0:/"))
        return false;
#endif
    return true;
}

static void clear_files(void)
{
    for (size_t i = 0; i < screen.count; ++i)
        free(screen.files[i].name);
    free(screen.files);
    screen.files = NULL;
    screen.count = 0;
}

static int file_order(const void *a, const void *b)
{
    const FileItem *x = a, *y = b;
    return x->folder == y->folder ? strcasecmp(x->name, y->name) : x->folder ? -1 : 1;
}

static bool read_files(void)
{
    clear_files();
#ifdef ALICEHUB_WINDOWS
    if (screen.dir[0] == '\0') {
        for (char drv = 'A'; drv <= 'Z'; ++drv) {
            char root[4] = {drv, ':', '/', '\0'};
            struct stat st;
            if (stat(root, &st) != 0 || !S_ISDIR(st.st_mode))
                continue;
            FileItem *files = realloc(screen.files, (screen.count + 1) * sizeof(*files));
            if (!files) {
                clear_files();
                return false;
            }
            screen.files = files;
            char *name = strdup(root);
            if (!name) {
                clear_files();
                return false;
            }
            screen.files[screen.count++] = (FileItem){name, true};
        }
        return true;
    }
#elif defined(ALICEHUB_VITA)
    if (screen.dir[0] == '\0') {
        static const char *const vita_drives[] = { "ux0:/", "uma0:/", "imc0:/" };
        for (size_t i = 0; i < sizeof(vita_drives) / sizeof(*vita_drives); ++i) {
            DIR *probe = opendir(vita_drives[i]);
            if (!probe)
                continue;
            closedir(probe);
            FileItem *files = realloc(screen.files, (screen.count + 1) * sizeof(*files));
            if (!files) {
                clear_files();
                return false;
            }
            screen.files = files;
            char *name = strdup(vita_drives[i]);
            if (!name) {
                clear_files();
                return false;
            }
            screen.files[screen.count++] = (FileItem){name, true};
        }
        return true;
    }
#endif
    DIR *d = opendir(screen.dir);
    if (!d) return false;
    size_t capacity = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            ok = !errno;
            break;
        }
        if (!import_leaf(e->d_name) || import_skip(e->d_name, true)) continue;
#if defined(DT_DIR) && defined(DT_REG) && defined(DT_UNKNOWN)
        bool folder = e->d_type == DT_DIR;
        bool regular = e->d_type == DT_REG;
        if (e->d_type == DT_UNKNOWN) {
            char path[HUB_PATH_SIZE];
            struct stat st;
            if (!import_path(path, screen.dir, e->d_name) || lstat(path, &st)) continue;
            folder = S_ISDIR(st.st_mode);
            regular = S_ISREG(st.st_mode);
        }
#else
        char path[HUB_PATH_SIZE];
        struct stat st;
        if (!import_path(path, screen.dir, e->d_name) || lstat(path, &st)) continue;
        bool folder = S_ISDIR(st.st_mode);
        bool regular = S_ISREG(st.st_mode);
#endif
        if (!folder && !(regular && (import_suffix(e->d_name, ".zip") ||
                         import_suffix(e->d_name, ".rar") || import_suffix(e->d_name, ".7z") ||
                         import_suffix(e->d_name, ".iso") || import_suffix(e->d_name, ".mdf") ||
                         import_is_pc98_image(e->d_name))))
            continue;
        if (screen.count == capacity) {
            size_t next = capacity ? capacity * 2 : 32;
            FileItem *files = realloc(screen.files, next * sizeof(*files));
            if (!files) {
                ok = false;
                break;
            }
            screen.files = files;
            capacity = next;
        }
        char *name = strdup(e->d_name);
        if (!name) {
            ok = false;
            break;
        }
        screen.files[screen.count++] = (FileItem){name, folder};
    }
    closedir(d);
    if (!ok) clear_files();
    if (screen.count > 1) qsort(screen.files, screen.count, sizeof(*screen.files), file_order);
    return ok;
}

static bool update(void *unused, const char *detail, uint64_t current, uint64_t total)
{
    (void)unused;
    if (atomic_load(&screen.cancel)) return false;
    const char *label = detail ? detail : "";
    const char *slash = strrchr(label, '/');
    const char *short_detail = slash ? slash + 1 : label;
    uint64_t now = hub_monotonic_ns();
    if (screen.last_progress_ns && now - screen.last_progress_ns < UINT64_C(100000000)) {
        if (total ? (current < total) : (strcmp(screen.last_progress_detail, short_detail) == 0))
            return true;
    }
    screen.last_progress_ns = now;
    snprintf(screen.last_progress_detail, sizeof(screen.last_progress_detail), "%s", short_detail);
    HubProgress progress = {.id = TASK_ID, .title = "Importing local game", .state = HUB_PROGRESS_ACTIVE};
    if (total)
        progress.permille = current >= total ? 1000 : (unsigned)(1000.0 * current / total);
    snprintf(progress.detail, sizeof(progress.detail), "%s", short_detail);
    hub_progress_publish(&progress);
    return true;
}

static void *worker(void *unused)
{
    (void)unused;
    const ImportCallbacks cb = {.update = update};
    screen.ok = hub_local_import(hub_root(), screen.source, &cb, &screen.game, screen.error);
    HubProgress progress = {.id = TASK_ID, .title = "Importing local game",
        .permille = screen.ok ? 1000 : 0, .state = screen.ok ? HUB_PROGRESS_DONE : HUB_PROGRESS_FAILED};
    bool rollback_error = !screen.ok && strstr(screen.error, "Could not clean up the install") != NULL;
    snprintf(progress.detail, sizeof(progress.detail), "%.159s",
             screen.ok ? screen.game.name : rollback_error ? screen.error :
             atomic_load(&screen.cancel) ? "Import canceled" : screen.error);
    hub_progress_publish(&progress);
    atomic_store(&screen.done, true);
    hub_notify_redraw();
    return NULL;
}

static void join_worker(void)
{
    pthread_join(screen.thread, NULL);
    screen.running = false;
    hub_progress_remove(TASK_ID);
    if (screen.locked) {
        hub_exit_unlock();
        screen.locked = false;
    }
}

static void on_lifecycle(bool exiting, void *unused)
{
    (void)unused;
    if (exiting && screen.running) {
        atomic_store(&screen.cancel, true);
        join_worker();
    }
}

static void start(HubApp *app, const char *path)
{
    strcpy(screen.source, path);
    screen.error[0] = '\0';
    screen.ok = false;
    screen.last_progress_ns = 0;
    screen.last_progress_detail[0] = '\0';
    atomic_store(&screen.cancel, false);
    atomic_store(&screen.done, false);
    hub_exit_lock();
    screen.locked = true;
    pthread_attr_t attr;
    bool started = false;
    if (pthread_attr_init(&attr) == 0) {
        started = pthread_attr_setstacksize(&attr, 0x40000) == 0 &&
                  pthread_create(&screen.thread, &attr, worker, NULL) == 0;
        pthread_attr_destroy(&attr);
    }
    if (started) {
        screen.running = true;
        return;
    }
    if (screen.locked) {
        hub_exit_unlock();
        screen.locked = false;
    }
    hub_dialog(app,
               hub_tr("无法开始导入", "インポートを開始できません", "Could not start import"),
               hub_tr("后台导入线程启动失败。", "バックグラウンド処理を開始できませんでした。", "The background worker could not be started."));
}

static HubItem file_item(const void *unused, size_t index)
{
    (void)unused;
    if (!screen.count)
        return (HubItem){hub_tr("当前目录没有文件夹或受支持的压缩包/镜像",
                                "フォルダーまたは対応アーカイブがありません",
                                "No folders or supported archives here"), NULL};
    const FileItem *file = &screen.files[index];
    return (HubItem){file->name, file->folder
        ? hub_tr("文件夹", "フォルダー", "Folder")
        : hub_tr("导入压缩包/镜像", "アーカイブをインポート", "Import archive")};
}

static HubItem progress_item(const void *data, size_t index)
{
    (void)index;
    return *(const HubItem *)data;
}

static void draw(HubApp *app, size_t *focus, const HubGame *unused)
{
    (void)unused;
    if (*focus == (size_t)-1) {
        snprintf(screen.dir, sizeof(screen.dir), "%s", hub_browse_root());
        if (!read_files()) hub_dialog(app, hub_tr("无法读取文件夹", "フォルダーを読み込めません", "Could not read folder"), screen.dir);
        *focus = 0;
    }
    if (screen.running && atomic_load(&screen.done)) {
        join_worker();
        if (screen.ok) {
            if (hub_refresh_library(app))
                hub_toast(app, hub_tr("游戏导入完成", "ゲームをインポートしました", "Game imported"));
            else
                hub_dialog(app,
                           hub_tr("游戏导入完成", "ゲームをインポートしました", "Game imported"),
                           hub_tr("无法刷新游戏库，请重新打开 AliceHub 查看。",
                                  "ライブラリを更新できませんでした。AliceHub を再起動して確認してください。",
                                  "Could not refresh the library. Reopen AliceHub to see it."));
        } else if (strstr(screen.error, "Could not clean up the install")) {
#ifdef ALICEHUB_LINUX
            hub_dialog(app, hub_tr("需要恢复安装目录", "インストールの復旧が必要です", "Install recovery needed"), screen.error);
#else
            hub_dialog(app, hub_tr("需要恢复 SD 卡安装", "SD カードの復旧が必要です", "SD recovery needed"), screen.error);
#endif
        } else if (atomic_load(&screen.cancel)) {
            hub_toast(app, hub_tr("已取消导入", "インポートをキャンセルしました", "Import canceled"));
        } else {
            hub_dialog(app, hub_tr("导入失败", "インポートに失敗しました", "Import failed"), screen.error);
        }
    }
    if (!screen.running) {
#ifdef ALICEHUB_VITA
        const char *dir_label = screen.dir[0] ? screen.dir
            : hub_tr("存储设备（选择分区）", "ストレージ（ドライブを選択）", "Storage (Select Partition)");
#else
        const char *dir_label = screen.dir[0] ? screen.dir
            : hub_tr("此电脑（选择磁盘）", "PC（ドライブを選択）", "This PC (Select Drive)");
#endif
        hub_heading(app, hub_tr("导入本地游戏", "ローカルゲームをインポート", "Import local game"), dir_label);
        hub_list(app, screen.count ? screen.count : 1, *focus, file_item, NULL);
        hub_hints_extra(app,
                        screen.count ? (screen.files[*focus].folder
                            ? hub_tr("打开", "開く", "Open")
                            : hub_tr("导入", "インポート", "Import")) : NULL,
                        hub_tr("返回", "戻る", "Back"),
                        can_import_dir(screen.dir) ? hub_tr("导入当前目录", "このフォルダーをインポート", "Import folder") : NULL,
                        NULL, screen.count > 5);
        return;
    }
    HubProgress progress[16];
    char percent[20] = "";
    const char *detail = hub_tr("正在准备导入…", "インポートを準備中…", "Preparing import");
    size_t count = hub_progress_snapshot(progress, 16);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(progress[i].id, TASK_ID)) continue;
        detail = progress[i].detail;
        if (progress[i].permille)
            snprintf(percent, sizeof(percent), "%u%%", progress[i].permille / 10);
        break;
    }
    bool canceling = atomic_load(&screen.cancel);
    HubItem item = {canceling ? hub_tr("正在取消导入…", "インポートをキャンセル中…", "Canceling import...") : detail, percent};
    hub_heading(app,
                hub_tr("正在导入本地游戏", "ローカルゲームをインポート中", "Importing local game"),
                hub_tr("请保持此页面开启直至导入完成", "インポートが完了するまでこの画面を閉じないでください", "KEEP THIS SCREEN OPEN UNTIL IMPORT FINISHES"));
    hub_list(app, 1, 0, progress_item, &item);
    hub_hints_extra(app, NULL,
                    hub_tr(canceling ? "请稍候" : "取消", canceling ? "待機中" : "キャンセル", canceling ? "Wait" : "Cancel"),
                    NULL, NULL, false);
}

static bool input(HubApp *app, size_t *focus, const HubGame *unused, HubInput event)
{
    (void)unused;
    if (screen.running) {
        if (event == HUB_BACK) atomic_store(&screen.cancel, true);
        return true;
    }
    if (event == HUB_BACK) {
        if (at_fs_root(screen.dir)) {
            clear_files();
            return false;
        }
        char *slash = strrchr(screen.dir, '/');
        *focus = 0;
#ifdef ALICEHUB_WINDOWS
        if (strlen(screen.dir) == 3 && screen.dir[1] == ':' && screen.dir[2] == '/')
            screen.dir[0] = 0;
        else if (slash == screen.dir + 2 && screen.dir[1] == ':')
            slash[1] = 0;
        else if (slash)
            *slash = 0;
        else
            screen.dir[0] = 0;
#elif defined(ALICEHUB_VITA)
        if (!strcmp(screen.dir, "ux0:/") || !strcmp(screen.dir, "uma0:/") || !strcmp(screen.dir, "imc0:/"))
            screen.dir[0] = 0;
        else if (slash && slash > screen.dir && slash[-1] == ':')
            slash[1] = 0;
        else if (slash)
            *slash = 0;
        else
            screen.dir[0] = 0;
#elif defined(ALICEHUB_LINUX)
        if (slash == screen.dir)
            slash[1] = 0;
        else if (slash)
            *slash = 0;
#else
        if (slash == screen.dir + 5) ++slash;
        if (slash) *slash = 0;
#endif
        if (!read_files()) hub_dialog(app, hub_tr("无法打开文件夹", "フォルダーを開けません", "Could not open folder"), screen.dir);
        return true;
    }
    if (event == HUB_ACTION && can_import_dir(screen.dir)) {
        start(app, screen.dir);
        return true;
    }
    if (event == HUB_CONFIRM && *focus < screen.count) {
        const FileItem *item = &screen.files[*focus];
        char path[HUB_PATH_SIZE];
        bool ok_path = false;
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_VITA)
        if (screen.dir[0] == '\0')
            ok_path = (size_t)snprintf(path, sizeof(path), "%s", item->name) < sizeof(path);
        else
            ok_path = import_path(path, screen.dir, item->name);
#else
        ok_path = import_path(path, screen.dir, item->name);
#endif
        if (!ok_path) {
            hub_dialog(app,
                       hub_tr("路径过长", "パスが長すぎます", "Path is too long"),
                       hub_tr("请将游戏移动到更短的路径。", "ゲームをより短いパスに移動してください。", "Move the game to a shorter path."));
        } else if (item->folder) {
            strcpy(screen.dir, path);
            *focus = 0;
            if (!read_files()) hub_dialog(app, hub_tr("无法打开文件夹", "フォルダーを開けません", "Could not open folder"), screen.dir);
        } else {
            start(app, path);
        }
        return true;
    }
    return hub_move_focus(focus, screen.count, 1, 5, event);
}

static const char *import_action_label(void)
{
    return hub_tr("导入本地游戏", "ローカルゲームをインポート", "Import local game");
}

void hub_register_local_import(HubApp *app)
{
    static const HubScreen page = {"local-import.files", draw, input};
    static const HubActionEntry settings = {.screen_id = "local-import.files", .label_fn = import_action_label};
    if (hub_register_screen(app, &page)) {
        hub_register_action(app, HUB_SETTING_ENTRY, &settings);
        hub_lifecycle_register(&screen.lifecycle, on_lifecycle, NULL);
    }
}
