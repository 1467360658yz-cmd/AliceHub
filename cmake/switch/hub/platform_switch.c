#include "platform.h"
#include "hub.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#ifndef ALICEHUB_GIT_COMMIT
#define ALICEHUB_GIT_COMMIT "unknown"
#endif

static bool switch_is_dir(const char *path)
{
    struct stat st;
    return path && *path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool switch_mkdir_p(const char *path)
{
    if (!path || !*path)
        return false;
    char buf[HUB_PATH_SIZE];
    int n = snprintf(buf, sizeof(buf), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(buf))
        return false;
    char *p = buf;
    if (strncmp(buf, "sdmc:/", 6) == 0)
        p = buf + 6;
    else if (buf[0] == '/')
        p = buf + 1;
    for (; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buf, 0777) != 0 && errno != EEXIST && !switch_is_dir(buf))
                return false;
            *p = '/';
        }
    }
    if (mkdir(buf, 0777) != 0 && errno != EEXIST && !switch_is_dir(buf))
        return false;
    return switch_is_dir(buf);
}

static bool switch_file_nonempty(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0;
}

static bool switch_stamp_matches(const char *stamp_path, const char *commit)
{
    if (!stamp_path || !commit || !*commit)
        return false;
    FILE *fp = fopen(stamp_path, "rb");
    if (!fp)
        return false;
    char buf[128];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    bool ok = !ferror(fp);
    fclose(fp);
    if (!ok)
        return false;
    buf[n] = '\0';
    buf[strcspn(buf, "\r\n")] = '\0';
    return strcmp(buf, commit) == 0;
}

static bool switch_atomic_replace(const char *tmp_path, const char *dst_path)
{
    if (rename(tmp_path, dst_path) == 0)
        return true;
    char old_path[HUB_PATH_SIZE];
    int n = snprintf(old_path, sizeof(old_path), "%s.old", dst_path);
    if (n < 0 || (size_t)n >= sizeof(old_path)) {
        unlink(tmp_path);
        return false;
    }
    unlink(old_path);
    bool backed_up = rename(dst_path, old_path) == 0;
    if (rename(tmp_path, dst_path) == 0) {
        if (backed_up)
            unlink(old_path);
        return true;
    }
    if (backed_up)
        (void)rename(old_path, dst_path);
    unlink(tmp_path);
    return false;
}

static bool switch_stage_copy_file(const char *src_path, const char *dst_path)
{
    char tmp_path[HUB_PATH_SIZE];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dst_path);
    if (n < 0 || (size_t)n >= sizeof(tmp_path))
        return false;
    FILE *in = fopen(src_path, "rb");
    if (!in)
        return false;
    FILE *out = fopen(tmp_path, "wb");
    unsigned char *buf = out ? malloc(64 * 1024) : NULL;
    bool ok = out && buf;
    size_t total = 0;
    while (ok) {
        size_t got = fread(buf, 1, 64 * 1024, in);
        if (got > 0) {
            if (fwrite(buf, 1, got, out) != got) {
                ok = false;
                break;
            }
            total += got;
        }
        if (got < 64 * 1024) {
            if (ferror(in))
                ok = false;
            break;
        }
    }
    free(buf);
    fclose(in);
    if (out && fclose(out) != 0)
        ok = false;
    if (!ok || total == 0) {
        unlink(tmp_path);
        return false;
    }
    return switch_atomic_replace(tmp_path, dst_path);
}

static bool switch_stage_gunzip_file(const char *src_gz, const char *dst_path)
{
    char tmp_path[HUB_PATH_SIZE];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dst_path);
    if (n < 0 || (size_t)n >= sizeof(tmp_path))
        return false;
    gzFile in = gzopen(src_gz, "rb");
    if (!in)
        return false;
    FILE *out = fopen(tmp_path, "wb");
    unsigned char *buf = out ? malloc(64 * 1024) : NULL;
    bool ok = out && buf;
    size_t total = 0;
    while (ok) {
        int got = gzread(in, buf, 64 * 1024);
        if (got < 0) {
            ok = false;
            break;
        }
        if (got == 0)
            break;
        if (fwrite(buf, 1, (size_t)got, out) != (size_t)got) {
            ok = false;
            break;
        }
        total += (size_t)got;
    }
    free(buf);
    if (gzclose(in) != Z_OK)
        ok = false;
    if (out && fclose(out) != 0)
        ok = false;
    if (!ok || total == 0) {
        unlink(tmp_path);
        return false;
    }
    return switch_atomic_replace(tmp_path, dst_path);
}

static bool switch_stage_write_stamp(const char *stamp_path, const char *commit)
{
    char tmp_path[HUB_PATH_SIZE];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", stamp_path);
    if (n < 0 || (size_t)n >= sizeof(tmp_path))
        return false;
    FILE *out = fopen(tmp_path, "wb");
    if (!out)
        return false;
    bool ok = fprintf(out, "%s\n", commit) > 0;
    if (fclose(out) != 0)
        ok = false;
    if (!ok) {
        unlink(tmp_path);
        return false;
    }
    return switch_atomic_replace(tmp_path, stamp_path);
}

static bool sync_shared_switch_assets_at(const char *romfs_fonts_dir, const char *dest_dir, const char *commit)
{
    if (!romfs_fonts_dir || !dest_dir || !commit || !*commit)
        return false;
    char stamp_path[HUB_PATH_SIZE];
    char src_hana[HUB_PATH_SIZE], dst_hana[HUB_PATH_SIZE];
    char src_vl[HUB_PATH_SIZE], dst_vl[HUB_PATH_SIZE];
    char src_mtl[HUB_PATH_SIZE], dst_mtl[HUB_PATH_SIZE];
    if ((size_t)snprintf(stamp_path, sizeof(stamp_path), "%s/.stamp", dest_dir) >= sizeof(stamp_path) ||
        (size_t)snprintf(src_hana, sizeof(src_hana), "%s/HanaMinA.ttf.gz", romfs_fonts_dir) >= sizeof(src_hana) ||
        (size_t)snprintf(dst_hana, sizeof(dst_hana), "%s/HanaMinA.ttf", dest_dir) >= sizeof(dst_hana) ||
        (size_t)snprintf(src_vl, sizeof(src_vl), "%s/VL-Gothic-Regular.ttf", romfs_fonts_dir) >= sizeof(src_vl) ||
        (size_t)snprintf(dst_vl, sizeof(dst_vl), "%s/VL-Gothic-Regular.ttf", dest_dir) >= sizeof(dst_vl) ||
        (size_t)snprintf(src_mtl, sizeof(src_mtl), "%s/MTLc3m.ttf", romfs_fonts_dir) >= sizeof(src_mtl) ||
        (size_t)snprintf(dst_mtl, sizeof(dst_mtl), "%s/MTLc3m.ttf", dest_dir) >= sizeof(dst_mtl))
        return false;

    if (switch_stamp_matches(stamp_path, commit) &&
        switch_file_nonempty(dst_hana) &&
        switch_file_nonempty(dst_vl) &&
        switch_file_nonempty(dst_mtl))
        return true;

    if (!switch_mkdir_p(dest_dir))
        return false;

    bool ok_hana = switch_stage_gunzip_file(src_hana, dst_hana);
    bool ok_vl = switch_stage_copy_file(src_vl, dst_vl);
    bool ok_mtl = switch_stage_copy_file(src_mtl, dst_mtl);
    if (!ok_hana || !ok_vl || !ok_mtl)
        return false;
    return switch_stage_write_stamp(stamp_path, commit);
}

static bool sync_shared_switch_assets(void)
{
    return sync_shared_switch_assets_at("romfs:/fonts", "sdmc:/switch/alicehub/assets/fonts", ALICEHUB_GIT_COMMIT);
}

bool hub_sync_shared_switch_assets(void)
{
    return sync_shared_switch_assets();
}

const char *hub_root(void)
{
    return "sdmc:/switch/alicehub";
}

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    if (!out || !rel)
        return false;
    if (!strncmp(rel, "romfs:/", 7))
        rel += 7;
    while (*rel == '/')
        ++rel;
    int n = snprintf(out, HUB_PATH_SIZE, "romfs:/%s", rel);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

void hub_report_launch_error(const char *message)
{
    (void)message;
}

uint64_t hub_monotonic_ns(void)
{
    return armTicksToNs(armGetSystemTick());
}

const char *hub_browse_root(void)
{
    return "sdmc:/";
}

bool hub_is_absolute_browse_path(const char *path)
{
    return path && strncmp(path, "sdmc:/", 6) == 0;
}

bool hub_engine_path(char out[HUB_PATH_SIZE], HubEngine engine)
{
    if (!out || (unsigned)engine >= HUB_ENGINE_COUNT)
        return false;
    int n = snprintf(out, HUB_PATH_SIZE, "%s", hub_engines[engine].nro);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

const char *hub_platform_badge(void)
{
    return "SWITCH HUB";
}

const char *hub_platform_name(void)
{
    return "Nintendo Switch";
}

const char *hub_storage_label(void)
{
    return hub_tr("SD 卡", "SD カード", "SD card");
}

static pthread_mutex_t socket_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned socket_users;

bool hub_socket_acquire(void)
{
    pthread_mutex_lock(&socket_lock);
    bool ready = socket_users || R_SUCCEEDED(socketInitializeDefault());
    if (ready)
        socket_users++;
    pthread_mutex_unlock(&socket_lock);
    return ready;
}

void hub_socket_release(void)
{
    pthread_mutex_lock(&socket_lock);
    if (socket_users && !--socket_users)
        socketExit();
    pthread_mutex_unlock(&socket_lock);
}

void hub_sha256_init(HubSha256 *ctx)
{
    sha256ContextCreate(ctx);
}

void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len)
{
    sha256ContextUpdate(ctx, data, len);
}

void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32])
{
    sha256ContextGetHash(ctx, hash);
}

bool hub_open_url(const char *url)
{
    if (!url || !*url)
        return false;
    WebCommonConfig config;
    WebCommonReply reply;
    WebExitReason reason = WebExitReason_BackButton;
    Result rc = webPageCreate(&config, url);
    if (R_SUCCEEDED(rc))
        rc = webConfigShow(&config, &reply);
    return R_SUCCEEDED(rc) && R_SUCCEEDED(webReplyGetExitReason(&reply, &reason)) &&
           reason != WebExitReason_ErrorDialog;
}

bool hub_set_clipboard_text(const char *text)
{
    (void)text;
    return false;
}

int hub_system_language(void)
{
    static bool cached;
    static int lang;
    if (cached)
        return lang;
    if (R_SUCCEEDED(setInitialize())) {
        u64 code;
        SetLanguage system;
        if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &system))) {
            if (system == SetLanguage_JA)
                lang = 1;
            else if (system == SetLanguage_ZHCN || system == SetLanguage_ZHTW ||
                     system == SetLanguage_ZHHANS || system == SetLanguage_ZHHANT)
                lang = 2;
        }
        setExit();
        cached = true;
    }
    return lang;
}

static pthread_mutex_t exit_lock_mutex = PTHREAD_MUTEX_INITIALIZER;
static unsigned exit_lock_depth;

void hub_exit_lock(void)
{
    pthread_mutex_lock(&exit_lock_mutex);
    if (R_SUCCEEDED(appletLockExit()))
        ++exit_lock_depth;
    pthread_mutex_unlock(&exit_lock_mutex);
}

void hub_exit_unlock(void)
{
    pthread_mutex_lock(&exit_lock_mutex);
    if (exit_lock_depth) {
        --exit_lock_depth;
        appletUnlockExit();
    }
    pthread_mutex_unlock(&exit_lock_mutex);
}

static pthread_mutex_t lifecycle_mutex = PTHREAD_MUTEX_INITIALIZER;
static HubLifecycleNode *lifecycle_head = NULL;

static void switch_applet_bridge(AppletHookType type, void *userdata)
{
    HubLifecycleNode *node = userdata;
    if (!node || !node->callback)
        return;
    if (type == AppletHookType_OnExitRequest)
        node->callback(true, node->userdata);
    else if (type == AppletHookType_OnFocusState &&
             appletGetFocusState() == AppletFocusState_Background)
        node->callback(false, node->userdata);
}

void hub_lifecycle_register(HubLifecycleNode *node, HubLifecycleCallback cb, void *userdata)
{
    if (!node || !cb)
        return;
    pthread_mutex_lock(&lifecycle_mutex);
    if (node->registered) {
        pthread_mutex_unlock(&lifecycle_mutex);
        return;
    }
    node->callback = cb;
    node->userdata = userdata;
    node->next = lifecycle_head;
    lifecycle_head = node;
    appletHook(&node->cookie, switch_applet_bridge, node);
    node->registered = true;
    pthread_mutex_unlock(&lifecycle_mutex);
}

void hub_lifecycle_unregister(HubLifecycleNode *node)
{
    if (!node)
        return;
    pthread_mutex_lock(&lifecycle_mutex);
    if (!node->registered) {
        pthread_mutex_unlock(&lifecycle_mutex);
        return;
    }
    appletUnhook(&node->cookie);
    for (HubLifecycleNode **cur = &lifecycle_head; *cur; cur = &(*cur)->next) {
        if (*cur == node) {
            *cur = node->next;
            break;
        }
    }
    node->next = NULL;
    node->registered = false;
    pthread_mutex_unlock(&lifecycle_mutex);
}

void hub_lifecycle_notify_exit(void)
{
    for (;;) {
        HubLifecycleCallback cb = NULL;
        void *userdata = NULL;
        pthread_mutex_lock(&lifecycle_mutex);
        HubLifecycleNode *node = lifecycle_head;
        if (node) {
            lifecycle_head = node->next;
            appletUnhook(&node->cookie);
            node->next = NULL;
            node->registered = false;
            cb = node->callback;
            userdata = node->userdata;
        }
        pthread_mutex_unlock(&lifecycle_mutex);
        if (!node)
            break;
        if (cb)
            cb(true, userdata);
    }
}

void hub_curl_apply_ca(void *curl_handle)
{
    (void)curl_handle;
}

bool hub_text_prompt(HubApp *app, const char *header, const char *guide,
                     const char *initial, bool numeric, char *out, size_t cap)
{
    (void)numeric;
    if (!out || cap < 2)
        return false;
    SwkbdConfig keyboard;
    Result rc = swkbdCreate(&keyboard, 0);
    if (R_SUCCEEDED(rc)) {
        swkbdConfigMakePresetDefault(&keyboard);
        swkbdConfigSetType(&keyboard, SwkbdType_Normal);
        if (header && *header)
            swkbdConfigSetHeaderText(&keyboard, header);
        if (guide && *guide)
            swkbdConfigSetGuideText(&keyboard, guide);
        if (initial && *initial)
            swkbdConfigSetInitialText(&keyboard, initial);
        swkbdConfigSetStringLenMax(&keyboard, (u32)(cap - 1));
        rc = swkbdShow(&keyboard, out, cap);
        swkbdClose(&keyboard);
    }
    if (app)
        hub_wait_for_release(app);
    return R_SUCCEEDED(rc);
}

bool hub_launch_game(HubApp *app, const HubGame *game, char error[160])
{
    if (!envHasNextLoad()) {
        snprintf(error, 160, "This loader does not support launching another NRO.");
        return false;
    }
    char nro[HUB_PATH_SIZE] = {0};
    if (!hub_engine_path(nro, game->engine) || access(nro, R_OK) != 0) {
        snprintf(error, 160, "Engine NRO not found: %.120s",
                 nro[0] ? nro : hub_engines[game->engine].id);
        return false;
    }
    HubHandoff request = {.game = *game};
    hub_handoff_clear(hub_root(), true);
    if (!hub_handoff_write(hub_root(), false, &request)) {
        snprintf(error, 160, "Could not write the launch request to the SD card.");
        return false;
    }
    char args[HUB_PATH_SIZE + 32];
    snprintf(args, sizeof(args), "%s %s", nro, HUB_REQUEST_ARG);
    (void)sync_shared_switch_assets();
    if (R_FAILED(envSetNextLoad(nro, args))) {
        hub_handoff_clear(hub_root(), false);
        snprintf(error, 160, "The loader rejected the engine launch.");
        return false;
    }
    hub_request_quit(app);
    return true;
}
