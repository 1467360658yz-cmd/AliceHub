#ifndef ALICEHUB_HUB_PLATFORM_H
#define ALICEHUB_HUB_PLATFORM_H

#include "model.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* =========================================================================
 * Engine-usable APIs (compiled unconditionally in both Hub and Engines;
 * NO curl, libarchive, or Hub-UI dependencies!)
 * ========================================================================= */

const char *hub_root(void);
bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel);
void hub_report_launch_error(const char *message);
#ifdef ALICEHUB_MODIFIER_SYSTEM4
void alicehub_windows_graphics_ready(void);
#endif
uint64_t hub_monotonic_ns(void);

#ifdef ALICEHUB_LINUX
void alicehub_switch_set_launch_error(const char *message);
#endif
#ifdef ALICEHUB_VITA
void hub_vita_init_runtime(void);
bool hub_vita_confirm_is_circle(void);
bool hub_vita_exit_locked(void);
void hub_vita_keep_awake(void);
#endif

/* =========================================================================
 * Hub-only APIs (implemented in platform_switch.c and under
 * #ifdef ALICEHUB_HUB_APP in platform_linux.c)
 * ========================================================================= */

typedef struct HubApp HubApp;

const char *hub_browse_root(void);
bool hub_is_absolute_browse_path(const char *path);
bool hub_engine_path(char out[HUB_PATH_SIZE], HubEngine engine);
const char *hub_platform_badge(void);
const char *hub_platform_name(void);
const char *hub_storage_label(void);

bool hub_socket_acquire(void);
void hub_socket_release(void);

#ifdef __SWITCH__
typedef Sha256Context HubSha256;
#else
typedef struct {
    uint32_t state[8];
    uint64_t count;
    uint8_t buf[64];
} HubSha256;
#endif

void hub_sha256_init(HubSha256 *ctx);
void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len);
void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32]);

bool hub_open_url(const char *url);
bool hub_set_clipboard_text(const char *text);
/* Returns 0 = EN, 1 = JA, 2 = ZH */
int hub_system_language(void);

void hub_exit_lock(void);
void hub_exit_unlock(void);

typedef void (*HubLifecycleCallback)(bool exiting, void *userdata);

typedef struct HubLifecycleNode {
#ifdef __SWITCH__
    AppletHookCookie cookie;
#endif
    HubLifecycleCallback callback;
    void *userdata;
    struct HubLifecycleNode *next;
    bool registered;
} HubLifecycleNode;

void hub_lifecycle_register(HubLifecycleNode *node, HubLifecycleCallback cb, void *userdata);
void hub_lifecycle_unregister(HubLifecycleNode *node);
void hub_lifecycle_notify_exit(void);

void hub_curl_apply_ca(void *curl_handle);

bool hub_text_prompt(HubApp *app, const char *header, const char *guide,
                     const char *initial, bool numeric, char *out, size_t cap);

bool hub_launch_game(HubApp *app, const HubGame *game, char error[160]);

#ifdef ALICEHUB_LINUX
/* Linux signal & Hub modal/child hooks */
void hub_platform_install_signals(void);
bool hub_platform_quit_requested(void);
#else
bool hub_sync_shared_switch_assets(void);
#endif

#ifdef __cplusplus
}
#endif

#endif
