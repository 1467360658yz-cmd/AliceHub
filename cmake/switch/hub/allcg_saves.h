#ifndef ALICEHUB_ALLCG_SAVES_H
#define ALICEHUB_ALLCG_SAVES_H

#include "model.h"
#include "online_download.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_ALLCG_MAX_ZIP_BYTES     (UINT64_C(64) * 1024 * 1024)
#define HUB_ALLCG_MAX_UNPACK_BYTES  (UINT64_C(128) * 1024 * 1024)
#define HUB_ALLCG_MAX_FILES         256
#define HUB_ALLCG_CACHE_TTL_SEC     300

typedef struct {
    char game_id[64];
    char engine[16];
    char key[128];
    char sha256[65];
    uint64_t size;
    int file_count;
    char source[64];
} HubAllCgPack;

bool hub_allcg_parse_manifest(const char *json, HubAllCgPack **out_packs, size_t *out_count);
bool hub_allcg_resolve_game_slug(const HubGame *game, const char *root,
                                 char *slug_out, size_t slug_cap);
bool hub_allcg_fetch_catalog(OnlineTransfer *transfer, bool force_refresh);
bool hub_allcg_find_pack_for_game(const HubGame *game, const char *root,
                                  HubAllCgPack *out, OnlineTransfer *transfer);
bool hub_allcg_extract_zip_to_dir(const char *zip_path, const char *dest_dir,
                                  int *out_count, char *err, size_t err_cap);
bool hub_allcg_install_pack(const char *root, const HubGame *game, const HubAllCgPack *pack,
                            OnlineTransfer *transfer, int *out_files,
                            char *err, size_t err_cap);
void hub_allcg_clear_cache(void);

#ifdef __cplusplus
}
#endif

#endif
