#include "update_check.h"
#include "model.h"
#include "cJSON.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool preference_path(char path[HUB_PATH_SIZE], const char *root)
{
    int n = snprintf(path, HUB_PATH_SIZE, "%s/update-check-disabled-v1", root);
    return n > 0 && n < HUB_PATH_SIZE;
}

bool hub_update_enabled(const char *root)
{
    char path[HUB_PATH_SIZE];
    return preference_path(path, root) && access(path, F_OK) != 0 && errno == ENOENT;
}

bool hub_update_set_enabled(const char *root, bool enabled)
{
    char path[HUB_PATH_SIZE];
    if (!preference_path(path, root))
        return false;
    if (enabled)
        return unlink(path) == 0 || errno == ENOENT;
    FILE *file = fopen(path, "ab");
    return file && !fclose(file);
}

static bool is_sha(const char *value, size_t min)
{
    if (!value)
        return false;
    size_t size = strlen(value);
    return size >= min && size < HUB_UPDATE_TAG_SIZE &&
           strspn(value, "0123456789abcdefABCDEF") == size;
}

static bool is_sha256_hex(const char *value)
{
    if (!value)
        return false;
    return strlen(value) == 64 && strspn(value, "0123456789abcdefABCDEF") == 64;
}

static bool copy_sha256_lower(const char *hex, char out[HUB_UPDATE_SHA256_SIZE])
{
    if (!is_sha256_hex(hex))
        return false;
    for (size_t i = 0; i < 64; ++i)
        out[i] = (char)tolower((unsigned char)hex[i]);
    out[64] = '\0';
    return true;
}

static bool is_https_url(const char *url)
{
    return url && strncmp(url, "https://", 8) == 0 && strlen(url) < HUB_UPDATE_URL_SIZE;
}

static bool ends_with_ci(const char *str, const char *suffix)
{
    if (!str || !suffix)
        return false;
    size_t slen = strlen(str), flen = strlen(suffix);
    if (flen == 0 || flen > slen)
        return false;
    const char *tail = str + slen - flen;
    for (size_t i = 0; i < flen; ++i) {
        if (tolower((unsigned char)tail[i]) != tolower((unsigned char)suffix[i]))
            return false;
    }
    return true;
}

static bool parse_uint_fixed(const char *s, size_t digits, int *out)
{
    int val = 0;
    for (size_t i = 0; i < digits; ++i) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        val = val * 10 + (s[i] - '0');
    }
    *out = val;
    return true;
}

/* Howard Hinnant's civil-from-days inverse: UTC calendar date to Unix epoch seconds. */
static int64_t utc_to_epoch(int y, int m, int d, int hh, int mm, int ss)
{
    if (m < 1 || m > 12 || d < 1 || d > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60)
        return -1;
    int64_t yr = (int64_t)y - (m <= 2 ? 1 : 0);
    int64_t era = (yr >= 0 ? yr : yr - 399) / 400;
    int64_t yoe = yr - era * 400;
    int64_t mp = m + (m > 2 ? -3 : 9);
    int64_t doy = (153 * mp + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + (int64_t)hh * 3600 + (int64_t)mm * 60 + ss;
}

static bool parse_iso8601_utc(const char *s, int64_t *epoch_out)
{
    if (!s || strlen(s) < 20)
        return false;
    int y, m, d, hh, mm, ss;
    if (s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') ||
        s[13] != ':' || s[16] != ':')
        return false;
    if (!parse_uint_fixed(s, 4, &y) || !parse_uint_fixed(s + 5, 2, &m) ||
        !parse_uint_fixed(s + 8, 2, &d) || !parse_uint_fixed(s + 11, 2, &hh) ||
        !parse_uint_fixed(s + 14, 2, &mm) || !parse_uint_fixed(s + 17, 2, &ss))
        return false;
    const char *tail = s + 19;
    if (*tail == '.') {
        ++tail;
        while (*tail >= '0' && *tail <= '9')
            ++tail;
    }
    if (*tail != 'Z' && *tail != 'z')
        return false;
    int64_t epoch = utc_to_epoch(y, m, d, hh, mm, ss);
    if (epoch <= 0)
        return false;
    *epoch_out = epoch;
    return true;
}

static bool parse_dmy_utc(const char *s, int64_t *epoch_out)
{
    if (!s || strlen(s) != 10 || s[2] != '/' || s[5] != '/')
        return false;
    int d, m, y;
    if (!parse_uint_fixed(s, 2, &d) || !parse_uint_fixed(s + 3, 2, &m) ||
        !parse_uint_fixed(s + 6, 4, &y))
        return false;
    int64_t epoch = utc_to_epoch(y, m, d, 0, 0, 0);
    if (epoch <= 0)
        return false;
    *epoch_out = epoch;
    return true;
}

bool hub_update_valid_commit(const char *commit)
{
    return is_sha(commit, HUB_UPDATE_TAG_SIZE - 1);
}

bool hub_update_release_tag(const char *json, char tag[HUB_UPDATE_TAG_SIZE])
{
    cJSON *release = cJSON_ParseWithOpts(json, NULL, true);
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(release, "tag_name");
    const char *value = cJSON_IsString(item) ? item->valuestring : "";
    bool valid = is_sha(value, 7);
    if (valid)
        strcpy(tag, value);
    cJSON_Delete(release);
    return valid;
}

bool hub_update_compare_url(const char *commit, const char *tag,
                            char url[HUB_UPDATE_COMPARE_URL_SIZE])
{
    if (!hub_update_valid_commit(commit) || !is_sha(tag, 7))
        return false;
    int length = snprintf(url, HUB_UPDATE_COMPARE_URL_SIZE, HUB_UPDATE_API "/compare/%s...%s?per_page=1",
                          tag, commit);
    return length > 0 && length < HUB_UPDATE_COMPARE_URL_SIZE;
}

bool hub_update_is_behind(const char *json)
{
    cJSON *comparison = cJSON_ParseWithOpts(json, NULL, true);
    const cJSON *status = cJSON_GetObjectItemCaseSensitive(comparison, "status");
    bool behind = cJSON_IsString(status) && !strcmp(status->valuestring, "behind");
    cJSON_Delete(comparison);
    return behind;
}

bool hub_update_parse_github_release(const char *json, const char *asset_suffix,
                                     HubUpdateRelease *out)
{
    if (!json || !out)
        return false;
    memset(out, 0, sizeof(*out));
    cJSON *release = cJSON_ParseWithOpts(json, NULL, true);
    if (!release)
        return false;
    const cJSON *tag_item = cJSON_GetObjectItemCaseSensitive(release, "tag_name");
    const char *tag = cJSON_IsString(tag_item) ? tag_item->valuestring : "";
    if (!is_sha(tag, 7)) {
        cJSON_Delete(release);
        return false;
    }
    strcpy(out->tag, tag);

    const cJSON *assets = cJSON_GetObjectItemCaseSensitive(release, "assets");
    if (cJSON_IsArray(assets) && asset_suffix && *asset_suffix) {
        const cJSON *asset = NULL;
        cJSON_ArrayForEach(asset, assets) {
            const cJSON *name_item = cJSON_GetObjectItemCaseSensitive(asset, "name");
            const cJSON *url_item = cJSON_GetObjectItemCaseSensitive(asset, "browser_download_url");
            const cJSON *size_item = cJSON_GetObjectItemCaseSensitive(asset, "size");
            const cJSON *digest_item = cJSON_GetObjectItemCaseSensitive(asset, "digest");
            const char *name = cJSON_IsString(name_item) ? name_item->valuestring : "";
            const char *url = cJSON_IsString(url_item) ? url_item->valuestring : "";
            if (ends_with_ci(name, asset_suffix) && is_https_url(url)) {
                snprintf(out->primary_url, sizeof(out->primary_url), "%s", url);
                if (cJSON_IsNumber(size_item) && size_item->valuedouble > 0)
                    out->size = (uint64_t)size_item->valuedouble;
                if (cJSON_IsString(digest_item) &&
                    strncmp(digest_item->valuestring, "sha256:", 7) == 0) {
                    (void)copy_sha256_lower(digest_item->valuestring + 7, out->sha256);
                }
                break;
            }
        }
    }
    cJSON_Delete(release);
    return true;
}

bool hub_update_parse_steamdeck_release(const char *json, HubUpdateRelease *out)
{
    if (!hub_update_parse_github_release(json, HUB_STEAMDECK_ASSET_SUFFIX, out))
        return false;
    if (out->primary_url[0])
        return true;
    return hub_update_parse_github_release(json, HUB_LEGACY_APPIMAGE_SUFFIX, out);
}

bool hub_update_parse_linux_mirror(const char *json, HubUpdateRelease *out)
{
    if (!json || !out)
        return false;
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    if (!root)
        return false;
    const cJSON *ver = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON *pub = cJSON_GetObjectItemCaseSensitive(root, "published");
    const cJSON *dl = cJSON_GetObjectItemCaseSensitive(root, "downloadUrl");
    const cJSON *gh = cJSON_GetObjectItemCaseSensitive(root, "githubUrl");
    const cJSON *sha = cJSON_GetObjectItemCaseSensitive(root, "sha256");
    const cJSON *sz = cJSON_GetObjectItemCaseSensitive(root, "size");
    const char *tag = cJSON_IsString(ver) ? ver->valuestring : "";
    const char *dl_url = cJSON_IsString(dl) ? dl->valuestring : "";
    if (!is_sha(tag, 7) || !is_https_url(dl_url)) {
        cJSON_Delete(root);
        return false;
    }
    strcpy(out->tag, tag);
    snprintf(out->primary_url, sizeof(out->primary_url), "%s", dl_url);
    if (cJSON_IsString(gh) && is_https_url(gh->valuestring))
        snprintf(out->fallback_url, sizeof(out->fallback_url), "%s", gh->valuestring);
    if (cJSON_IsString(sha))
        (void)copy_sha256_lower(sha->valuestring, out->sha256);
    if (cJSON_IsNumber(sz) && sz->valuedouble > 0)
        out->size = (uint64_t)sz->valuedouble;
    if (cJSON_IsString(pub))
        parse_iso8601_utc(pub->valuestring, &out->published_epoch);
    cJSON_Delete(root);
    return true;
}

bool hub_update_parse_hbas_mirror(const char *json, HubUpdateRelease *out)
{
    if (!json || !out)
        return false;
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    if (!root)
        return false;
    const cJSON *pkgs = cJSON_GetObjectItemCaseSensitive(root, "packages");
    bool ok = false;
    if (cJSON_IsArray(pkgs)) {
        const cJSON *pkg = NULL;
        cJSON_ArrayForEach(pkg, pkgs) {
            const cJSON *name = cJSON_GetObjectItemCaseSensitive(pkg, "name");
            const cJSON *ver = cJSON_GetObjectItemCaseSensitive(pkg, "version");
            const cJSON *pub = cJSON_GetObjectItemCaseSensitive(pkg, "published");
            const cJSON *upd = cJSON_GetObjectItemCaseSensitive(pkg, "updated");
            if (cJSON_IsString(name) && !strcmp(name->valuestring, "alicehub") &&
                cJSON_IsString(ver) && is_sha(ver->valuestring, 7)) {
                strcpy(out->tag, ver->valuestring);
                snprintf(out->primary_url, sizeof(out->primary_url), "%s", HUB_STORE_HBAS_ZIP_URL);
                snprintf(out->fallback_url, sizeof(out->fallback_url),
                         "https://github.com/TomorrowX6/AliceHub/releases/download/%s/AliceHub-%s-switch.zip",
                         out->tag, out->tag);
                if (cJSON_IsString(pub))
                    parse_iso8601_utc(pub->valuestring, &out->published_epoch);
                else if (cJSON_IsString(upd))
                    parse_dmy_utc(upd->valuestring, &out->published_epoch);
                ok = true;
                break;
            }
        }
    }
    cJSON_Delete(root);
    return ok;
}

bool hub_update_mirror_is_newer(const HubUpdateRelease *mirror, const char *current_commit,
                                int64_t build_epoch)
{
    if (!mirror || !mirror->tag[0] || !current_commit || !*current_commit)
        return false;
    size_t tlen = strlen(mirror->tag);
    if (strlen(current_commit) >= tlen) {
        bool same_prefix = true;
        for (size_t i = 0; i < tlen; ++i) {
            if (tolower((unsigned char)current_commit[i]) != tolower((unsigned char)mirror->tag[i])) {
                same_prefix = false;
                break;
            }
        }
        if (same_prefix)
            return false;
    }
    /* Require positive proof that the mirror release was published strictly after this build's commit. */
    return build_epoch > 0 && mirror->published_epoch > build_epoch;
}

bool hub_update_valid_elf_header(const uint8_t *buf, size_t len)
{
    return buf && len >= 4 &&
           buf[0] == 0x7f && buf[1] == 'E' && buf[2] == 'L' && buf[3] == 'F';
}

bool hub_update_valid_nro_header(const uint8_t *buf, size_t len)
{
    return buf && len >= 0x14 && memcmp(buf + 0x10, "NRO0", 4) == 0;
}
