#ifndef ALICEHUB_UPDATE_CHECK_H
#define ALICEHUB_UPDATE_CHECK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HUB_UPDATE_TAG_SIZE 41
#define HUB_UPDATE_COMPARE_URL_SIZE 160
#define HUB_UPDATE_URL_SIZE 512
#define HUB_UPDATE_SHA256_SIZE 65
#define HUB_UPDATE_API "https://api.github.com/repos/TomorrowX6/AliceHub"
/* Steam Deck build (the SDL / gamepad AppImage, formerly "Linux"). linux/latest.json stays
 * published as a legacy alias of steamdeck/latest.json for builds released before the rename. */
#define HUB_STORE_STEAMDECK_URL "https://store.000.moe/steamdeck/latest.json"
#define HUB_STORE_LINUX_URL "https://store.000.moe/linux/latest.json"
#define HUB_STEAMDECK_ASSET_SUFFIX "steamdeck-x86_64.AppImage"
#define HUB_LEGACY_APPIMAGE_SUFFIX ".AppImage"
#define HUB_STORE_HBAS_REPO_URL "https://store.000.moe/hbas/repo.json"
#define HUB_STORE_HBAS_ZIP_URL "https://store.000.moe/hbas/zips/alicehub.zip"

typedef struct {
    char tag[HUB_UPDATE_TAG_SIZE];
    char primary_url[HUB_UPDATE_URL_SIZE];
    char fallback_url[HUB_UPDATE_URL_SIZE];
    char sha256[HUB_UPDATE_SHA256_SIZE];
    uint64_t size;
    int64_t published_epoch;
} HubUpdateRelease;

bool hub_update_enabled(const char *root);
bool hub_update_set_enabled(const char *root, bool enabled);
bool hub_update_valid_commit(const char *commit);
bool hub_update_release_tag(const char *json, char tag[HUB_UPDATE_TAG_SIZE]);
bool hub_update_compare_url(const char *commit, const char *tag,
                            char url[HUB_UPDATE_COMPARE_URL_SIZE]);
bool hub_update_is_behind(const char *json);

bool hub_update_parse_github_release(const char *json, const char *asset_suffix,
                                     HubUpdateRelease *out);
/* Steam Deck asset: prefer "*-steamdeck-x86_64.AppImage"; releases made before the rename only
 * carry "*-x86_64.AppImage", so fall back to any AppImage when no Steam Deck asset is listed. */
bool hub_update_parse_steamdeck_release(const char *json, HubUpdateRelease *out);
bool hub_update_parse_linux_mirror(const char *json, HubUpdateRelease *out);
bool hub_update_parse_hbas_mirror(const char *json, HubUpdateRelease *out);
bool hub_update_mirror_is_newer(const HubUpdateRelease *mirror, const char *current_commit,
                                int64_t build_epoch);
bool hub_update_valid_elf_header(const uint8_t *buf, size_t len);
bool hub_update_valid_nro_header(const uint8_t *buf, size_t len);

#endif
