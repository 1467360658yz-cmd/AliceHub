#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "ohos_engine_platform.h"

#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef void (*sdl_ohos_surface_cb_t)(void);
typedef void (*sdl_ohos_set_surface_cbs_fn)(sdl_ohos_surface_cb_t on_created,
                                            sdl_ohos_surface_cb_t on_destroyed);

static pthread_mutex_t g_plat_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_plat_cond;
static bool g_cond_initialized = false;
static bool g_cond_uses_monotonic = false;

static bool g_surface_ready = false;
static bool g_stop_requested = false;
static bool g_callbacks_registered = false;
static ohos_surface_destroyed_hook_t g_destroy_hook = NULL;

static char g_files_dir[PATH_MAX] = { 0 };
static char g_cache_dir[PATH_MAX] = { 0 };

static void ensure_cond_initialized_locked(void)
{
    if (g_cond_initialized)
        return;

    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) == 0) {
#if defined(CLOCK_MONOTONIC)
        if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0 &&
            pthread_cond_init(&g_plat_cond, &attr) == 0) {
            g_cond_uses_monotonic = true;
            g_cond_initialized = true;
        }
#endif
        pthread_condattr_destroy(&attr);
    }

    if (!g_cond_initialized) {
        pthread_cond_init(&g_plat_cond, NULL);
        g_cond_uses_monotonic = false;
        g_cond_initialized = true;
    }
}

static void on_sdl_surface_created(void)
{
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();
    g_surface_ready = true;
    pthread_cond_broadcast(&g_plat_cond);
    pthread_mutex_unlock(&g_plat_mutex);
    OHOS_LOGI("XComponent surface created");
}

static void on_sdl_surface_destroyed(void)
{
    ohos_surface_destroyed_hook_t hook = NULL;
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();
    g_surface_ready = false;
    hook = g_destroy_hook;
    pthread_cond_broadcast(&g_plat_cond);
    pthread_mutex_unlock(&g_plat_mutex);

    OHOS_LOGI("XComponent surface destroyed");
    if (hook)
        hook();
}

static sdl_ohos_set_surface_cbs_fn resolve_set_surface_callbacks(void)
{
    void *sym = dlsym(RTLD_DEFAULT, "SDL_OpenHarmonySetSurfaceCallbacks");
    if (sym)
        return (sdl_ohos_set_surface_cbs_fn)sym;

    void *handle = dlopen("libSDL3.so", RTLD_NOW | RTLD_NOLOAD);
    if (!handle)
        handle = dlopen("libSDL3.so", RTLD_NOW | RTLD_GLOBAL);
    if (!handle) {
        OHOS_LOGW("libSDL3.so not loaded yet: %{public}s", dlerror() ? dlerror() : "unknown");
        return NULL;
    }

    sym = dlsym(handle, "SDL_OpenHarmonySetSurfaceCallbacks");
    if (!sym) {
        OHOS_LOGW("SDL_OpenHarmonySetSurfaceCallbacks symbol not found in libSDL3.so");
    }
    return (sdl_ohos_set_surface_cbs_fn)sym;
}

bool ohos_platform_ensure_surface_callbacks(void)
{
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();
    if (g_callbacks_registered) {
        pthread_mutex_unlock(&g_plat_mutex);
        return true;
    }
    pthread_mutex_unlock(&g_plat_mutex);

    sdl_ohos_set_surface_cbs_fn set_cbs = resolve_set_surface_callbacks();
    if (!set_cbs)
        return false;

    set_cbs(on_sdl_surface_created, on_sdl_surface_destroyed);

    pthread_mutex_lock(&g_plat_mutex);
    g_callbacks_registered = true;
    pthread_mutex_unlock(&g_plat_mutex);

    OHOS_LOGI("Registered SDL_OpenHarmonySetSurfaceCallbacks");
    return true;
}

bool ohos_platform_init(const char *files_dir, const char *cache_dir)
{
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();
    if (files_dir && files_dir[0]) {
        snprintf(g_files_dir, sizeof(g_files_dir), "%s", files_dir);
    }
    if (cache_dir && cache_dir[0]) {
        snprintf(g_cache_dir, sizeof(g_cache_dir), "%s", cache_dir);
    }
    pthread_mutex_unlock(&g_plat_mutex);

    /* Attempt callback registration now; if XComponent has not loaded libSDL3.so yet,
     * launchGame() will retry ohos_platform_ensure_surface_callbacks(). */
    (void)ohos_platform_ensure_surface_callbacks();
    OHOS_LOGI("Bridge initialized (filesDir=%{public}s)", files_dir ? files_dir : "");
    return true;
}

void ohos_platform_set_destroy_hook(ohos_surface_destroyed_hook_t hook)
{
    pthread_mutex_lock(&g_plat_mutex);
    g_destroy_hook = hook;
    pthread_mutex_unlock(&g_plat_mutex);
}

bool ohos_platform_is_surface_ready(void)
{
    pthread_mutex_lock(&g_plat_mutex);
    bool ready = g_surface_ready;
    pthread_mutex_unlock(&g_plat_mutex);
    return ready;
}

void ohos_platform_reset_stop_flag(void)
{
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();
    g_stop_requested = false;
    pthread_mutex_unlock(&g_plat_mutex);
}

void ohos_platform_request_stop(void)
{
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();
    g_stop_requested = true;
    pthread_cond_broadcast(&g_plat_cond);
    pthread_mutex_unlock(&g_plat_mutex);
}

int ohos_platform_wait_for_surface(int timeout_ms)
{
    pthread_mutex_lock(&g_plat_mutex);
    ensure_cond_initialized_locked();

    if (g_stop_requested) {
        pthread_mutex_unlock(&g_plat_mutex);
        return -1;
    }
    if (g_surface_ready) {
        pthread_mutex_unlock(&g_plat_mutex);
        return 1;
    }

    struct timespec deadline;
    clockid_t clk = g_cond_uses_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME;
    if (clock_gettime(clk, &deadline) != 0) {
        pthread_mutex_unlock(&g_plat_mutex);
        return g_surface_ready ? 1 : 0;
    }

    int64_t add_ns = (int64_t)(timeout_ms > 0 ? timeout_ms : 0) * 1000000LL;
    deadline.tv_sec += (time_t)(add_ns / 1000000000LL);
    deadline.tv_nsec += (long)(add_ns % 1000000000LL);
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec += 1;
        deadline.tv_nsec -= 1000000000L;
    }

    while (!g_surface_ready && !g_stop_requested) {
        int rc = pthread_cond_timedwait(&g_plat_cond, &g_plat_mutex, &deadline);
        if (rc == ETIMEDOUT)
            break;
    }

    int result = g_stop_requested ? -1 : (g_surface_ready ? 1 : 0);
    pthread_mutex_unlock(&g_plat_mutex);
    return result;
}

bool ohos_platform_get_files_dir(char *buf, size_t size)
{
    if (!buf || size == 0)
        return false;
    pthread_mutex_lock(&g_plat_mutex);
    bool ok = g_files_dir[0] != '\0';
    snprintf(buf, size, "%s", g_files_dir);
    pthread_mutex_unlock(&g_plat_mutex);
    return ok;
}

bool ohos_platform_get_cache_dir(char *buf, size_t size)
{
    if (!buf || size == 0)
        return false;
    pthread_mutex_lock(&g_plat_mutex);
    bool ok = g_cache_dir[0] != '\0';
    snprintf(buf, size, "%s", g_cache_dir);
    pthread_mutex_unlock(&g_plat_mutex);
    return ok;
}
