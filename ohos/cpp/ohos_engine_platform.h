#ifndef ALICEHUB_OHOS_ENGINE_PLATFORM_H
#define ALICEHUB_OHOS_ENGINE_PLATFORM_H

#include <stdbool.h>
#include <stddef.h>
#include <hilog/log.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ALICEHUB_OHOS_LOG_DOMAIN
#define ALICEHUB_OHOS_LOG_DOMAIN 0xA11C
#endif

#ifndef ALICEHUB_OHOS_LOG_TAG
#define ALICEHUB_OHOS_LOG_TAG "AliceHubOHOS"
#endif

#define OHOS_LOGI(fmt, ...) \
    OH_LOG_Print(LOG_APP, LOG_INFO, ALICEHUB_OHOS_LOG_DOMAIN, ALICEHUB_OHOS_LOG_TAG, fmt, ##__VA_ARGS__)
#define OHOS_LOGW(fmt, ...) \
    OH_LOG_Print(LOG_APP, LOG_WARN, ALICEHUB_OHOS_LOG_DOMAIN, ALICEHUB_OHOS_LOG_TAG, fmt, ##__VA_ARGS__)
#define OHOS_LOGE(fmt, ...) \
    OH_LOG_Print(LOG_APP, LOG_ERROR, ALICEHUB_OHOS_LOG_DOMAIN, ALICEHUB_OHOS_LOG_TAG, fmt, ##__VA_ARGS__)

typedef void (*ohos_surface_destroyed_hook_t)(void);

/**
 * Store app files/cache paths and register SDL3 XComponent surface callbacks
 * via SDL_OpenHarmonySetSurfaceCallbacks (resolved dynamically from libSDL3.so).
 */
bool ohos_platform_init(const char *files_dir, const char *cache_dir);

/**
 * Re-attempt SDL_OpenHarmonySetSurfaceCallbacks registration (safe to call
 * after XComponent loads libSDL3.so).
 */
bool ohos_platform_ensure_surface_callbacks(void);

/**
 * Optional callback invoked whenever the XComponent surface is destroyed.
 */
void ohos_platform_set_destroy_hook(ohos_surface_destroyed_hook_t hook);

/**
 * Query whether an XComponent surface is currently alive.
 */
bool ohos_platform_is_surface_ready(void);

/**
 * Clear the cooperative stop flag before launching a new game session.
 */
void ohos_platform_reset_stop_flag(void);

/**
 * Signal cooperative stop to wake up any thread waiting for surface creation.
 */
void ohos_platform_request_stop(void);

/**
 * Wait until the XComponent surface is ready, stop is requested, or timeout_ms elapses.
 * Returns:
 *   1  -> surface is ready
 *   0  -> timed out
 *  -1  -> stop requested / aborted
 */
int ohos_platform_wait_for_surface(int timeout_ms);

/**
 * Copy configured app directories into caller buffers.
 */
bool ohos_platform_get_files_dir(char *buf, size_t size);
bool ohos_platform_get_cache_dir(char *buf, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* ALICEHUB_OHOS_ENGINE_PLATFORM_H */
