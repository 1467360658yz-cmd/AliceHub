#pragma once
/* Umbrella header for the shared C core used by the Qt desktop client.
 * C++ callers must build with C++23 so that <stdatomic.h> maps atomic_bool to
 * std::atomic<bool>, which is layout-compatible with the C11 type. */
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif
#include "model.h"
#include "platform.h"
#include "local_import.h"
#include "save_store.h"
#include "allcg_saves.h"
#include "instances.h"
#include "online_download.h"
#include "online_install.h"
#include "update_check.h"
#include "webdav_sync.h"
#include "mods.h"
#include "controller_profile.h"

/* xsystem4/src/modifier.c, compiled with MODIFIER_OFFLINE_ONLY + ALICEHUB_DESKTOP_POSIX */
char *modifier_api_read_local_save_summary(const char *path);
bool modifier_api_write_local_save_mod(const char *path, const char *mod_json);
char *modifier_api_read_global_save_summary(const char *global_path, const char *collection_path);
bool modifier_api_write_global_save_mod(const char *global_path, const char *collection_path, const char *mod_json);
char *modifier_api_read_rsm_comments(const char *path, const char *encoding);
bool modifier_api_write_rsm_comments(const char *path, const char *encoding, const char *mod_json);

void alicehub_desktop_set_online_consent(bool enabled);
void alicehub_desktop_set_online_busy(bool busy);
typedef struct { const char *id, *title; } DesktopOnlineGame;
size_t alicehub_desktop_online_count(void);
const DesktopOnlineGame *alicehub_desktop_online_at(size_t index);

typedef struct {
    bool available;
    int file_count;
    uint64_t size_bytes;
    char game_id[64];
    char source[64];
    char error[160];
} DesktopAllCgInfo;

typedef struct {
    bool ok;
    int file_count;
    char message[160];
} DesktopAllCgInstallResult;

bool alicehub_desktop_allcg_lookup(const char *root, HubEngine engine, const char *name,
                                   DesktopAllCgInfo *out);
bool alicehub_desktop_allcg_install(const char *root, HubEngine engine, const char *name,
                                    const atomic_bool *cancelled,
                                    DesktopAllCgInstallResult *out);

typedef struct {
    const char *store;
    const char *lang;
    const char *url;
} DesktopOfficialStoreLink;

size_t alicehub_desktop_official_stores_lookup(const char *game_id,
                                               const char *install_dir,
                                               int engine,
                                               DesktopOfficialStoreLink *out_links,
                                               size_t max_links,
                                               char *slug_out,
                                               size_t slug_cap);
#ifdef __cplusplus
}
#endif
