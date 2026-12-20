#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA) && defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "allcg_saves.h"
#include "fs_util.h"
#include "mods.h"
#include "online_manifest.h"
#include "platform.h"
#include "save_store.h"
#include "cJSON.h"

#include <archive.h>
#include <archive_entry.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#if defined(__APPLE__)
#include <xlocale.h>
#elif defined(__linux__) && !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
#include <locale.h>
#endif
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__has_include)
#if __has_include("online_catalog.inc")
#define ALICEHUB_HAVE_ONLINE_CATALOG 1
#endif
#endif

#ifdef ALICEHUB_HAVE_ONLINE_CATALOG
#define ALICEHUB_ONLINE_ALIASES_ONLY 1
#define ALICEHUB_ONLINE_ALIASES 1
#include "online_catalog.inc"
#endif

#define ALLCG_CDN_ID "allcgsaves"
#define ALLCG_MANIFEST_CACHE_FILE "allcgsaves_manifest.json"
#define ALLCG_MAX_PACKS 2048
#define ALLCG_EXTRACT_BUF (64 * 1024)
#define ALLCG_MAX_DEPTH 8

typedef struct {
    HubAllCgPack *packs;
    size_t count;
    bool loaded;
    bool from_disk_fallback;
    uint64_t fetched_sec;
} AllCgCache;

static pthread_mutex_t g_cache_mutex = PTHREAD_MUTEX_INITIALIZER;
static AllCgCache g_cache;

static void set_err(char *err, size_t cap, const char *msg)
{
    if (err && cap)
        snprintf(err, cap, "%s", msg ? msg : "");
}

static uint64_t monotonic_sec(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0 || ts.tv_sec < 0)
        return 0;
    return (uint64_t)ts.tv_sec;
}

typedef struct {
    OnlineTransfer *outer;
} TransferProxy;

static bool proxy_stopping(void *ctx)
{
    const TransferProxy *p = ctx;
    if (p && p->outer && p->outer->stopping)
        return p->outer->stopping(p->outer->context);
    return false;
}

static void proxy_report(void *ctx, uint64_t present, uint64_t received)
{
    const TransferProxy *p = ctx;
    if (p && p->outer && p->outer->report)
        p->outer->report(p->outer->context, present, received);
}

static void init_transfer_proxy(OnlineTransfer *local, TransferProxy *proxy, OnlineTransfer *outer)
{
    memset(local, 0, sizeof(*local));
    proxy->outer = outer;
    local->stopping = proxy_stopping;
    local->report = proxy_report;
    local->context = proxy;
}

static void sync_transfer_error(OnlineTransfer *outer, const OnlineTransfer *local)
{
    if (outer && local->error[0])
        snprintf(outer->error, sizeof(outer->error), "%s", local->error);
}

static bool valid_sha256_norm(const char *raw, char out[65])
{
    if (!raw || strlen(raw) != 64)
        return false;
    for (size_t i = 0; i < 64; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (c >= 'A' && c <= 'F')
            c = (unsigned char)(c - 'A' + 'a');
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
        out[i] = (char)c;
    }
    out[64] = '\0';
    return true;
}

static bool canonicalize_slug(const char *raw, char *out, size_t cap)
{
    if (!raw || !out || cap < 2)
        return false;
    while (*raw == ' ' || *raw == '\t' || *raw == '\r' || *raw == '\n')
        ++raw;
    size_t len = strcspn(raw, "\r\n");
    while (len > 0 && (raw[len - 1] == ' ' || raw[len - 1] == '\t'))
        --len;
    if (!len || len >= cap)
        return false;
    char tmp[64];
    if (len >= sizeof(tmp))
        return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (c >= 'A' && c <= 'Z')
            c = (unsigned char)(c - 'A' + 'a');
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
        tmp[i] = (char)c;
    }
    tmp[len] = '\0';
    const char *canon = !strcmp(tmp, "escalayer_reboot") ? "escalayerreboot" : tmp;
    if (strlen(canon) >= cap)
        return false;
    strcpy(out, canon);
    return true;
}

static bool valid_pack_key(const char *key)
{
    if (!key || !*key || key[0] == '.')
        return false;
    size_t len = strlen(key);
    if (len >= 128)
        return false;
    if (strstr(key, "..") != NULL)
        return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)key[i];
        if (c < 32 || c == 127 || c == '/' || c == '\\' || c == ':')
            return false;
    }
    return true;
}

static bool engine_matches(HubEngine game_engine, const char *pack_engine)
{
    if (!pack_engine || !*pack_engine)
        return true;
    if (!strcmp(pack_engine, "system4") || !strcmp(pack_engine, "xsystem4"))
        return game_engine == HUB_XSYSTEM4;
    if (!strcmp(pack_engine, "system35") || !strcmp(pack_engine, "xsystem35"))
        return game_engine == HUB_XSYSTEM35;
    if (!strcmp(pack_engine, "system3"))
        return game_engine == HUB_SYSTEM3;
    return false;
}

static const char *json_str(const cJSON *obj, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

bool hub_allcg_parse_manifest(const char *json, HubAllCgPack **out_packs, size_t *out_count)
{
    if (!json || !out_packs || !out_count)
        return false;
    *out_packs = NULL;
    *out_count = 0;
    if (strlen(json) > ONLINE_MANIFEST_LIMIT)
        return false;

    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }

    const cJSON *packs = cJSON_GetObjectItemCaseSensitive(root, "packs");
    if (!cJSON_IsArray(packs)) {
        cJSON_Delete(root);
        return false;
    }

    int count = cJSON_GetArraySize(packs);
    if (count < 0 || count > ALLCG_MAX_PACKS) {
        cJSON_Delete(root);
        return false;
    }
    if (count == 0) {
        cJSON_Delete(root);
        return true;
    }

    HubAllCgPack *list = calloc((size_t)count, sizeof(*list));
    if (!list) {
        cJSON_Delete(root);
        return false;
    }

    size_t idx = 0;
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, packs) {
        if (!cJSON_IsObject(item))
            goto fail;
        HubAllCgPack *p = &list[idx++];
        const char *game_id = json_str(item, "gameId");
        const char *key = json_str(item, "key");
        const char *sha = json_str(item, "sha256");
        const cJSON *size_item = cJSON_GetObjectItemCaseSensitive(item, "size");
        const cJSON *engine_item = cJSON_GetObjectItemCaseSensitive(item, "engine");
        const cJSON *fc_item = cJSON_GetObjectItemCaseSensitive(item, "fileCount");
        const cJSON *source_item = cJSON_GetObjectItemCaseSensitive(item, "source");

        if (!canonicalize_slug(game_id, p->game_id, sizeof(p->game_id)) ||
            !valid_pack_key(key) || strlen(key) >= sizeof(p->key) ||
            !valid_sha256_norm(sha, p->sha256) ||
            !cJSON_IsNumber(size_item) ||
            !(size_item->valuedouble > 0 && size_item->valuedouble <= (double)HUB_ALLCG_MAX_ZIP_BYTES))
            goto fail;
        uint64_t sz = (uint64_t)size_item->valuedouble;
        if ((double)sz != size_item->valuedouble || sz == 0 || sz > HUB_ALLCG_MAX_ZIP_BYTES)
            goto fail;
        strcpy(p->key, key);
        p->size = sz;

        if (engine_item && !cJSON_IsNull(engine_item)) {
            if (!cJSON_IsString(engine_item) || strlen(engine_item->valuestring) >= sizeof(p->engine))
                goto fail;
            strcpy(p->engine, engine_item->valuestring);
        }

        if (fc_item && !cJSON_IsNull(fc_item)) {
            if (!cJSON_IsNumber(fc_item) || fc_item->valueint <= 0 ||
                fc_item->valueint > HUB_ALLCG_MAX_FILES ||
                (double)fc_item->valueint != fc_item->valuedouble)
                goto fail;
            p->file_count = fc_item->valueint;
        }

        if (source_item && !cJSON_IsNull(source_item)) {
            if (!cJSON_IsString(source_item))
                goto fail;
            snprintf(p->source, sizeof(p->source), "%s", source_item->valuestring);
        }
    }

    cJSON_Delete(root);
    *out_packs = list;
    *out_count = idx;
    return true;

fail:
    free(list);
    cJSON_Delete(root);
    return false;
}

static bool normalize_lookup_key(const char *name, char *out, size_t cap)
{
    if (!name || !out || cap < 2)
        return false;
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (*p >= 'A' && *p <= 'Z') {
            if (n + 1 >= cap)
                return false;
            out[n++] = (char)(*p - 'A' + 'a');
        } else if (*p >= 0x80 || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9')) {
            if (n + 1 >= cap)
                return false;
            out[n++] = (char)*p;
        }
    }
    out[n] = '\0';
    return n > 0;
}

#ifdef ALICEHUB_HAVE_ONLINE_CATALOG
static int compare_slug_alias(const void *key, const void *entry)
{
    return strcmp((const char *)key, ((const OnlineSlugAlias *)entry)->alias);
}

static int compare_file_alias(const void *key, const void *entry)
{
    return strcasecmp((const char *)key, ((const OnlineFileAlias *)entry)->file);
}
#endif

static const char *lookup_extra_alias(const char *norm, HubEngine engine)
{
    if (!strcmp(norm, "escalayerreboot"))
        return "escalayerreboot";
    if (!strcmp(norm, "rance4"))
        return "rance04";
    if (!strcmp(norm, "rance6"))
        return "rance06";
    if (!strcmp(norm, "rance7"))
        return "sengokurance";
    if (!strcmp(norm, "rance8") || !strcmp(norm, "rancequest"))
        return "rance08";
    if (!strcmp(norm, "rance9"))
        return "rance09";
    if (!strcmp(norm, "\xe5\xa4\x9a\xe5\xa8\x9c\xe5\xa4\x9a\xe5\xa8\x9c")) /* 多娜多娜 */
        return "dohnadohna";
    if (engine == HUB_XSYSTEM4) {
        if (!strcmp(norm, "rance1"))
            return "rance01";
        if (!strcmp(norm, "rance2"))
            return "rance02";
        if (!strcmp(norm, "rance3"))
            return "rance03";
    }
    return NULL;
}

static bool lookup_name_alias(const char *name, HubEngine engine, char *slug_out, size_t slug_cap)
{
    char key[256];
    if (!normalize_lookup_key(name, key, sizeof(key)))
        return false;
#ifdef ALICEHUB_HAVE_ONLINE_CATALOG
    const OnlineSlugAlias *found = bsearch(key, online_slug_aliases,
                                           sizeof(online_slug_aliases) / sizeof(*online_slug_aliases),
                                           sizeof(*online_slug_aliases), compare_slug_alias);
    if (found)
        return canonicalize_slug(found->slug, slug_out, slug_cap);
#endif
    const char *extra = lookup_extra_alias(key, engine);
    if (extra)
        return canonicalize_slug(extra, slug_out, slug_cap);
    return false;
}

static bool strip_clone_suffix(const char *name, char *out, size_t cap)
{
    size_t len = strlen(name);
    if (!len || len >= cap)
        return false;
    /* Strip trailing "-<digits>" (hub_instance_suggest) */
    size_t i = len;
    while (i > 0 && isdigit((unsigned char)name[i - 1]))
        --i;
    if (i < len && i > 1 && name[i - 1] == '-') {
        size_t base = i - 1;
        while (base > 0 && name[base - 1] == ' ')
            --base;
        if (base > 0) {
            memcpy(out, name, base);
            out[base] = '\0';
            return true;
        }
    }
    /* Strip trailing " (<digits>)" */
    if (len >= 4 && name[len - 1] == ')') {
        size_t j = len - 1;
        while (j > 0 && isdigit((unsigned char)name[j - 1]))
            --j;
        if (j < len - 1 && j > 1 && name[j - 1] == '(') {
            size_t base = j - 1;
            while (base > 0 && name[base - 1] == ' ')
                --base;
            if (base > 0) {
                memcpy(out, name, base);
                out[base] = '\0';
                return true;
            }
        }
    }
    return false;
}

static bool read_online_marker(const char *game_dir, char *slug_out, size_t slug_cap)
{
    char marker_path[HUB_PATH_SIZE];
    if ((size_t)snprintf(marker_path, sizeof(marker_path), "%s/" ONLINE_MARKER, game_dir) >= sizeof(marker_path))
        return false;
    struct stat st;
    if (stat(marker_path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size >= 128)
        return false;
    FILE *fp = fopen(marker_path, "rb");
    if (!fp)
        return false;
    char buf[128];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    bool err = ferror(fp) != 0;
    fclose(fp);
    if (err || n == 0)
        return false;
    buf[n] = '\0';
    return canonicalize_slug(buf, slug_out, slug_cap);
}

#ifdef ALICEHUB_HAVE_ONLINE_CATALOG
static bool lookup_dir_file_aliases(const char *game_dir, char *slug_out, size_t slug_cap)
{
    DIR *dir = opendir(game_dir);
    if (!dir)
        return false;
    bool matched = false;
    for (const struct dirent *e; (e = readdir(dir));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        const OnlineFileAlias *found = bsearch(e->d_name, online_file_aliases,
                                               sizeof(online_file_aliases) / sizeof(*online_file_aliases),
                                               sizeof(*online_file_aliases), compare_file_alias);
        if (!found)
            continue;
        char full[HUB_PATH_SIZE];
        struct stat st;
        if ((size_t)snprintf(full, sizeof(full), "%s/%s", game_dir, e->d_name) < sizeof(full) &&
            stat(full, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
            if (canonicalize_slug(found->slug, slug_out, slug_cap)) {
                matched = true;
                break;
            }
        }
    }
    closedir(dir);
    return matched;
}
#endif

bool hub_allcg_resolve_game_slug(const HubGame *game, const char *root,
                                 char *slug_out, size_t slug_cap)
{
    if (!game || !game->name[0] || !slug_out || slug_cap < 2)
        return false;
    slug_out[0] = '\0';

    char game_dir[HUB_PATH_SIZE] = "";
    bool have_dir = root && *root && hub_game_path(root, game, game_dir);

    /* 1. Authoritative online install marker (.alicehub-online-v1) */
    if (have_dir && read_online_marker(game_dir, slug_out, slug_cap))
        return true;

    /* 2. Exact normalized name / title / defaultDirName / slug lookup */
    if (lookup_name_alias(game->name, game->engine, slug_out, slug_cap))
        return true;

    /* 3. File-marker detection inside game_dir (handles renamed local installs & spin-off exclusions) */
    if (have_dir) {
        const ModsGame *mg = mods_game(game_dir, game->engine);
        if (mg && canonicalize_slug(mg->id, slug_out, slug_cap))
            return true;
#ifdef ALICEHUB_HAVE_ONLINE_CATALOG
        if (lookup_dir_file_aliases(game_dir, slug_out, slug_cap))
            return true;
#endif
    }

    /* 4. Strip cloned-instance suffix (e.g. "Evenicle-1", "Evenicle (2)") and retry alias lookup */
    char stripped[HUB_NAME_SIZE];
    if (strip_clone_suffix(game->name, stripped, sizeof(stripped)) &&
        lookup_name_alias(stripped, game->engine, slug_out, slug_cap))
        return true;

#ifndef ALICEHUB_HAVE_ONLINE_CATALOG
    /* Standalone build without generated online_catalog.inc: canonicalize ASCII folder names directly */
    if (canonicalize_slug(game->name, slug_out, slug_cap))
        return true;
#endif
    return false;
}

void hub_allcg_clear_cache(void)
{
    pthread_mutex_lock(&g_cache_mutex);
    free(g_cache.packs);
    g_cache.packs = NULL;
    g_cache.count = 0;
    g_cache.loaded = false;
    g_cache.from_disk_fallback = false;
    g_cache.fetched_sec = 0;
    pthread_mutex_unlock(&g_cache_mutex);
}

static bool ensure_dir_exists(const char *path)
{
    struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
    if (stat(path, &st) == 0)
        return S_ISDIR(st.st_mode);
#else
    if (lstat(path, &st) == 0)
        return !S_ISLNK(st.st_mode) && S_ISDIR(st.st_mode);
#endif
    return errno == ENOENT && mkdir(path, 0777) == 0;
}

static bool atomic_replace_file(const char *tmp, const char *dst)
{
#if defined(__vita__) || defined(ALICEHUB_VITA)
    /* VitaSDK newlib _rename_r() unlinks dst before renaming src -> dst;
     * move any existing file aside to .old first so a power loss never leaves no file. */
    struct stat st;
    if (stat(dst, &st) == 0) {
        if (!S_ISREG(st.st_mode))
            return false;
        char old[HUB_PATH_SIZE * 2];
        if ((size_t)snprintf(old, sizeof(old), "%s.old", dst) >= sizeof(old))
            return false;
        (void)unlink(old);
        if (rename(dst, old) != 0)
            return false;
        if (rename(tmp, dst) == 0) {
            (void)unlink(old);
            return true;
        }
        (void)rename(old, dst);
        return false;
    }
    if (errno != ENOENT)
        return false;
    return rename(tmp, dst) == 0;
#elif defined(__SWITCH__)
    if (rename(tmp, dst) == 0)
        return true;
    char old[HUB_PATH_SIZE * 2];
    if ((size_t)snprintf(old, sizeof(old), "%s.old", dst) >= sizeof(old))
        return false;
    (void)unlink(old);
    if (rename(dst, old) != 0)
        return false;
    if (rename(tmp, dst) == 0) {
        (void)unlink(old);
        return true;
    }
    (void)rename(old, dst);
    return false;
#else
    return rename(tmp, dst) == 0;
#endif
}

static bool manifest_cache_path(const char *root, char out[HUB_PATH_SIZE])
{
    if (!root || !*root)
        return false;
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s/.online-v1/%s",
                            root, ALLCG_MANIFEST_CACHE_FILE) < HUB_PATH_SIZE;
}

static void write_manifest_disk_cache(const char *root, const char *json, size_t len)
{
    if (!root || !*root || !json || len == 0 || len > ONLINE_MANIFEST_LIMIT)
        return;
    char cache_dir[HUB_PATH_SIZE];
    char dst[HUB_PATH_SIZE];
    char tmp[HUB_PATH_SIZE + 32];
    if ((size_t)snprintf(cache_dir, sizeof(cache_dir), "%s/.online-v1", root) >= sizeof(cache_dir) ||
        !ensure_dir_exists(cache_dir) ||
        !manifest_cache_path(root, dst) ||
        (size_t)snprintf(tmp, sizeof(tmp), "%s/.%s.tmp", cache_dir, ALLCG_MANIFEST_CACHE_FILE) >= sizeof(tmp))
        return;

    (void)unlink(tmp);
    FILE *fp = fopen(tmp, "wb");
    if (!fp)
        return;
    bool ok = fwrite(json, 1, len, fp) == len && fflush(fp) == 0;
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
    if (ok && fsync(fileno(fp)) != 0 && errno != EINVAL && errno != ENOSYS)
        ok = false;
#endif
    if (fclose(fp) != 0)
        ok = false;
    if (!ok || !atomic_replace_file(tmp, dst))
        (void)unlink(tmp);
}

static bool load_manifest_disk_cache(const char *root, HubAllCgPack **out_packs, size_t *out_count)
{
    char path[HUB_PATH_SIZE];
    if (!manifest_cache_path(root, path))
        return false;
    struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return false;
#else
    if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode))
        return false;
#endif
    if (st.st_size <= 0 || (uint64_t)st.st_size > ONLINE_MANIFEST_LIMIT)
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    size_t sz = (size_t)st.st_size;
    char *buf = malloc(sz + 1);
    if (!buf) {
        fclose(fp);
        return false;
    }
    size_t n = fread(buf, 1, sz, fp);
    bool err = ferror(fp) != 0;
    fclose(fp);
    if (err || n != sz) {
        free(buf);
        return false;
    }
    buf[n] = '\0';
    bool parsed = hub_allcg_parse_manifest(buf, out_packs, out_count);
    free(buf);
    return parsed;
}

static bool fetch_catalog_with_root(const char *root, OnlineTransfer *transfer, bool force_refresh)
{
    if (!hub_online_access_enabled()) {
        if (transfer)
            snprintf(transfer->error, sizeof(transfer->error), "Online access is disabled");
        return false;
    }

    const char *eff_root = (root && *root) ? root : hub_root();
    uint64_t now = monotonic_sec();
    pthread_mutex_lock(&g_cache_mutex);
    bool fresh = !force_refresh && g_cache.loaded && !g_cache.from_disk_fallback &&
                 now >= g_cache.fetched_sec &&
                 (now - g_cache.fetched_sec) < HUB_ALLCG_CACHE_TTL_SEC;
    pthread_mutex_unlock(&g_cache_mutex);
    if (fresh)
        return true;

    OnlineTransfer local;
    TransferProxy proxy;
    init_transfer_proxy(&local, &proxy, transfer);

    char *json = NULL;
    HubAllCgPack *packs = NULL;
    size_t count = 0;
    bool fetched = online_fetch_json(ALLCG_CDN_ID, NULL, ONLINE_MANIFEST_LIMIT, &json, &local);
    bool parsed = fetched && json && hub_allcg_parse_manifest(json, &packs, &count);
    if (parsed) {
        write_manifest_disk_cache(eff_root, json, strlen(json));
        free(json);
        uint64_t fetched_at = monotonic_sec();
        pthread_mutex_lock(&g_cache_mutex);
        free(g_cache.packs);
        g_cache.packs = packs;
        g_cache.count = count;
        g_cache.loaded = true;
        g_cache.from_disk_fallback = false;
        g_cache.fetched_sec = fetched_at;
        pthread_mutex_unlock(&g_cache_mutex);
        return true;
    }
    free(json);

    /* Fall back to cached manifest on disk on network/manifest failure (unless cancelled). */
    if (!local.stopping(local.context) && load_manifest_disk_cache(eff_root, &packs, &count)) {
        pthread_mutex_lock(&g_cache_mutex);
        free(g_cache.packs);
        g_cache.packs = packs;
        g_cache.count = count;
        g_cache.loaded = true;
        g_cache.from_disk_fallback = true;
        g_cache.fetched_sec = 0;
        pthread_mutex_unlock(&g_cache_mutex);
        if (transfer)
            transfer->error[0] = '\0';
        return true;
    }

    if (!fetched) {
        sync_transfer_error(transfer, &local);
    } else if (transfer) {
        snprintf(transfer->error, sizeof(transfer->error), "Invalid All-CG saves manifest");
    }
    return false;
}

bool hub_allcg_fetch_catalog(OnlineTransfer *transfer, bool force_refresh)
{
    return fetch_catalog_with_root(hub_root(), transfer, force_refresh);
}

bool hub_allcg_find_pack_for_game(const HubGame *game, const char *root,
                                  HubAllCgPack *out, OnlineTransfer *transfer)
{
    if (out)
        memset(out, 0, sizeof(*out));
    if (!hub_online_access_enabled()) {
        if (transfer)
            snprintf(transfer->error, sizeof(transfer->error), "Online access is disabled");
        return false;
    }
    if (!game || !out)
        return false;

    char slug[64];
    if (!hub_allcg_resolve_game_slug(game, root, slug, sizeof(slug)))
        return false;

    if (!fetch_catalog_with_root(root, transfer, false))
        return false;

    bool found = false;
    pthread_mutex_lock(&g_cache_mutex);
    for (size_t i = 0; i < g_cache.count; ++i) {
        if (!strcmp(g_cache.packs[i].game_id, slug) &&
            engine_matches(game->engine, g_cache.packs[i].engine)) {
            *out = g_cache.packs[i];
            found = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_cache_mutex);
    return found;
}

static bool safe_extract_relpath(const char *raw, bool is_dir, char *out, size_t out_cap)
{
    if (!raw || !*raw || !out || out_cap < 2)
        return false;
    size_t len = strlen(raw);
    if (len >= out_cap)
        return false;
    if (raw[0] == '/' || (len >= 2 && isalpha((unsigned char)raw[0]) && raw[1] == ':'))
        return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (c < 32 || c == 127 || c == '\\' || c == ':')
            return false;
    }
    while (is_dir && len > 0 && raw[len - 1] == '/')
        --len;
    if (len == 0 || (!is_dir && raw[len - 1] == '/'))
        return false;

    unsigned depth = 0;
    size_t pos = 0;
    while (pos < len) {
        const char *slash = memchr(raw + pos, '/', len - pos);
        size_t seg_len = slash ? (size_t)(slash - (raw + pos)) : (len - pos);
        if (seg_len == 0 || seg_len >= 255)
            return false;
        if (raw[pos] == '.') /* rejects ".", "..", and dotfiles */
            return false;
        if (++depth > ALLCG_MAX_DEPTH)
            return false;
        if (!slash)
            break;
        pos += seg_len + 1;
    }

    memcpy(out, raw, len);
    out[len] = '\0';
    return true;
}

static bool ensure_safe_parent_dirs(const char *dest_dir, const char *relpath, bool create_leaf)
{
    char cur[HUB_PATH_SIZE * 2];
    size_t base_len = strlen(dest_dir);
    if (base_len + 1 + strlen(relpath) >= sizeof(cur))
        return false;
    memcpy(cur, dest_dir, base_len);
    cur[base_len] = '\0';

    const char *p = relpath;
    for (;;) {
        const char *slash = strchr(p, '/');
        if (!slash && !create_leaf)
            return true;
        size_t seg_len = slash ? (size_t)(slash - p) : strlen(p);
        cur[base_len++] = '/';
        memcpy(cur + base_len, p, seg_len);
        base_len += seg_len;
        cur[base_len] = '\0';

        struct stat st;
        if (lstat(cur, &st) != 0) {
            if (errno != ENOENT || mkdir(cur, 0777) != 0)
                return false;
        } else if (!S_ISDIR(st.st_mode)) {
            return false;
        }
        if (!slash)
            return true;
        p = slash + 1;
    }
}

bool hub_allcg_extract_zip_to_dir(const char *zip_path, const char *dest_dir,
                                  int *out_count, char *err, size_t err_cap)
{
    if (out_count)
        *out_count = 0;
    set_err(err, err_cap, "");
    if (!zip_path || !*zip_path || !dest_dir || !*dest_dir) {
        set_err(err, err_cap, "Invalid extract arguments");
        return false;
    }

    struct stat st;
    if (lstat(zip_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        set_err(err, err_cap, "Downloaded save archive not found");
        return false;
    }
    if (lstat(dest_dir, &st) != 0) {
        if (errno != ENOENT || mkdir(dest_dir, 0777) != 0) {
            set_err(err, err_cap, "Could not create staging directory");
            return false;
        }
    } else if (!S_ISDIR(st.st_mode)) {
        set_err(err, err_cap, "Staging destination is not a directory");
        return false;
    }

    struct archive *a = archive_read_new();
    if (!a) {
        set_err(err, err_cap, "Out of memory opening archive");
        return false;
    }
#if (defined(__linux__) && !defined(__SWITCH__) && !defined(ALICEHUB_VITA)) || defined(__APPLE__)
    locale_t utf8_loc = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!utf8_loc)
        utf8_loc = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", (locale_t)0);
    if (!utf8_loc)
        utf8_loc = newlocale(LC_CTYPE_MASK, "", (locale_t)0);
    locale_t prev_loc = utf8_loc ? uselocale(utf8_loc) : (locale_t)0;
#endif
    if (archive_read_support_format_zip(a) != ARCHIVE_OK ||
        archive_read_open_filename(a, zip_path, ALLCG_EXTRACT_BUF) != ARCHIVE_OK) {
        set_err(err, err_cap, "Could not open ZIP archive");
        archive_read_free(a);
#if (defined(__linux__) && !defined(__SWITCH__) && !defined(ALICEHUB_VITA)) || defined(__APPLE__)
        if (utf8_loc) {
            uselocale(prev_loc);
            freelocale(utf8_loc);
        }
#endif
        return false;
    }

    unsigned char *buf = malloc(ALLCG_EXTRACT_BUF);
    if (!buf) {
        set_err(err, err_cap, "Out of memory during extraction");
        archive_read_free(a);
#if (defined(__linux__) && !defined(__SWITCH__) && !defined(ALICEHUB_VITA)) || defined(__APPLE__)
        if (utf8_loc) {
            uselocale(prev_loc);
            freelocale(utf8_loc);
        }
#endif
        return false;
    }

    struct archive_entry *entry = NULL;
    int rc = ARCHIVE_OK;
    int extracted = 0;
    uint64_t total_bytes = 0;
    bool ok = true;

    while ((rc = archive_read_next_header(a, &entry)) == ARCHIVE_OK || rc == ARCHIVE_WARN) {
#if defined(ARCHIVE_FORMAT_ZIP) && defined(ARCHIVE_FORMAT_BASE_MASK)
        int fmt = archive_format(a);
        if (fmt && (fmt & ARCHIVE_FORMAT_BASE_MASK) != ARCHIVE_FORMAT_ZIP) {
            set_err(err, err_cap, "Archive is not a ZIP file");
            ok = false;
            break;
        }
#endif
        if (archive_entry_symlink(entry) || archive_entry_hardlink(entry)) {
            set_err(err, err_cap, "Archive contains disallowed symlink or hardlink");
            ok = false;
            break;
        }

        const char *raw = archive_entry_pathname_utf8(entry);
        if (!raw)
            raw = archive_entry_pathname(entry);

        mode_t ftype = archive_entry_filetype(entry);
        if (ftype == AE_IFDIR) {
            char rel[256];
            if (!safe_extract_relpath(raw, true, rel, sizeof(rel)) ||
                !ensure_safe_parent_dirs(dest_dir, rel, true)) {
                set_err(err, err_cap, "Archive contains unsafe directory path");
                ok = false;
                break;
            }
            continue;
        }
        if (ftype != AE_IFREG) {
            set_err(err, err_cap, "Archive contains unsupported special file");
            ok = false;
            break;
        }

        char rel[256];
        if (!safe_extract_relpath(raw, false, rel, sizeof(rel))) {
            set_err(err, err_cap, "Archive contains unsafe file path");
            ok = false;
            break;
        }
        if (extracted >= HUB_ALLCG_MAX_FILES) {
            set_err(err, err_cap, "Archive exceeds maximum file count");
            ok = false;
            break;
        }
        if (archive_entry_size_is_set(entry)) {
            int64_t declared = archive_entry_size(entry);
            if (declared < 0 || (uint64_t)declared > HUB_ALLCG_MAX_UNPACK_BYTES - total_bytes) {
                set_err(err, err_cap, "Archive exceeds uncompressed size limit");
                ok = false;
                break;
            }
        }
        if (!ensure_safe_parent_dirs(dest_dir, rel, false)) {
            set_err(err, err_cap, "Could not create staging subdirectory");
            ok = false;
            break;
        }

        char dst[HUB_PATH_SIZE * 2];
        if ((size_t)snprintf(dst, sizeof(dst), "%s/%s", dest_dir, rel) >= sizeof(dst)) {
            set_err(err, err_cap, "Extracted file path is too long");
            ok = false;
            break;
        }
        FILE *fp = fopen(dst, "wbx");
        if (!fp) {
            set_err(err, err_cap, "Could not create staged save file");
            ok = false;
            break;
        }

        la_ssize_t n;
        bool write_ok = true;
        while ((n = archive_read_data(a, buf, ALLCG_EXTRACT_BUF)) > 0) {
            if ((uint64_t)n > HUB_ALLCG_MAX_UNPACK_BYTES - total_bytes) {
                set_err(err, err_cap, "Archive exceeds uncompressed size limit");
                write_ok = false;
                break;
            }
            total_bytes += (uint64_t)n;
            if (fwrite(buf, 1, (size_t)n, fp) != (size_t)n) {
                set_err(err, err_cap, "Could not write staged save file");
                write_ok = false;
                break;
            }
        }
        if (n < 0 && write_ok) {
            set_err(err, err_cap, "Corrupt ZIP data");
            write_ok = false;
        }
        if (fclose(fp) != 0 && write_ok) {
            set_err(err, err_cap, "Could not close staged save file");
            write_ok = false;
        }
        if (!write_ok) {
            unlink(dst);
            ok = false;
            break;
        }
        ++extracted;
    }

    free(buf);
    archive_read_free(a);
#if (defined(__linux__) && !defined(__SWITCH__) && !defined(ALICEHUB_VITA)) || defined(__APPLE__)
    if (utf8_loc) {
        uselocale(prev_loc);
        freelocale(utf8_loc);
    }
#endif

    if (!ok)
        return false;
    if (rc != ARCHIVE_EOF) {
        set_err(err, err_cap, "Truncated or invalid ZIP archive");
        return false;
    }
    if (extracted <= 0) {
        set_err(err, err_cap, "Archive contains no save files");
        return false;
    }
    if (out_count)
        *out_count = extracted;
    return true;
}

static bool make_temp_work_dir(const char *root, char out[HUB_PATH_SIZE])
{
    char cache_root[HUB_PATH_SIZE];
    if ((size_t)snprintf(cache_root, sizeof(cache_root), "%s/.online-v1", root) >= sizeof(cache_root))
        return false;
    if (!ensure_dir_exists(cache_root))
        return false;
    for (unsigned i = 0; i < 10000; ++i) {
        if ((size_t)snprintf(out, HUB_PATH_SIZE, "%s/.allcg-tmp-%04u", cache_root, i) >= HUB_PATH_SIZE)
            return false;
        if (mkdir(out, 0700) == 0)
            return true;
        if (errno != EEXIST)
            return false;
    }
    return false;
}

static bool copy_file_atomic(const char *src, const char *dst, unsigned char *buf, size_t buf_cap)
{
    struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
    if (stat(dst, &st) == 0 && !S_ISREG(st.st_mode))
        return false;
#else
    if (lstat(dst, &st) == 0 && (S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode)))
        return false;
#endif
    char tmp[HUB_PATH_SIZE * 2];
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.allcg-tmp", dst) >= sizeof(tmp))
        return false;
    (void)unlink(tmp);
    FILE *in = fopen(src, "rb");
    if (!in)
        return false;
    FILE *out = fopen(tmp, "wb");
    if (!out) {
        fclose(in);
        return false;
    }
    bool ok = true;
    size_t n;
    while ((n = fread(buf, 1, buf_cap, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    if (ferror(in))
        ok = false;
    fclose(in);
    if (ok && fflush(out) != 0)
        ok = false;
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
    if (ok && fsync(fileno(out)) != 0 && errno != EINVAL && errno != ENOSYS)
        ok = false;
#endif
    if (fclose(out) != 0)
        ok = false;
    if (!ok || !atomic_replace_file(tmp, dst)) {
        (void)unlink(tmp);
        return false;
    }
    return true;
}

static bool mirror_dir_atomic(const char *src_dir, const char *dst_dir,
                              unsigned char *buf, size_t buf_cap, unsigned depth)
{
    if (depth > ALLCG_MAX_DEPTH)
        return false;
    DIR *dp = opendir(src_dir);
    if (!dp)
        return false;
    char **names = NULL;
    size_t count = 0, cap = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *ent = readdir(dp);
        if (!ent) {
            ok = !errno;
            break;
        }
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..") || ent->d_name[0] == '.')
            continue;
        if (depth == 0 && !strcasecmp(ent->d_name, "SaveData"))
            continue;
        if (count == cap) {
            size_t next = cap ? cap * 2 : 16;
            char **grown = realloc(names, next * sizeof(*grown));
            if (!grown) {
                ok = false;
                break;
            }
            names = grown;
            cap = next;
        }
        names[count] = strdup(ent->d_name);
        if (!names[count]) {
            ok = false;
            break;
        }
        ++count;
    }
    closedir(dp);

    for (size_t i = 0; ok && i < count; ++i) {
        char sfull[HUB_PATH_SIZE * 2], dfull[HUB_PATH_SIZE * 2];
        if ((size_t)snprintf(sfull, sizeof(sfull), "%s/%s", src_dir, names[i]) >= sizeof(sfull) ||
            (size_t)snprintf(dfull, sizeof(dfull), "%s/%s", dst_dir, names[i]) >= sizeof(dfull)) {
            ok = false;
            break;
        }
        struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
        if (stat(sfull, &st) != 0) {
            ok = false;
            break;
        }
#else
        if (lstat(sfull, &st) != 0 || S_ISLNK(st.st_mode)) {
            ok = false;
            break;
        }
#endif
        if (S_ISDIR(st.st_mode)) {
            if (!ensure_dir_exists(dfull) ||
                !mirror_dir_atomic(sfull, dfull, buf, buf_cap, depth + 1)) {
                ok = false;
                break;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (!copy_file_atomic(sfull, dfull, buf, buf_cap)) {
                ok = false;
                break;
            }
        }
    }
    for (size_t i = 0; i < count; ++i)
        free(names[i]);
    free(names);
    return ok;
}

bool hub_allcg_install_pack(const char *root, const HubGame *game, const HubAllCgPack *pack,
                            OnlineTransfer *transfer, int *out_files,
                            char *err, size_t err_cap)
{
    if (out_files)
        *out_files = 0;
    set_err(err, err_cap, "");

    if (!hub_online_access_enabled()) {
        set_err(err, err_cap, "Online access is disabled");
        if (transfer)
            snprintf(transfer->error, sizeof(transfer->error), "Online access is disabled");
        return false;
    }

    char sha_norm[65];
    if (!root || !*root || !game || !pack || !valid_pack_key(pack->key) ||
        pack->size == 0 || pack->size > HUB_ALLCG_MAX_ZIP_BYTES ||
        !valid_sha256_norm(pack->sha256, sha_norm) ||
        !engine_matches(game->engine, pack->engine)) {
        set_err(err, err_cap, "Invalid All-CG save pack metadata");
        return false;
    }

    char work_dir[HUB_PATH_SIZE] = "";
    char tmp_zip[HUB_PATH_SIZE * 2];
    char staging_dir[HUB_PATH_SIZE * 2];
    if (!make_temp_work_dir(root, work_dir) ||
        (size_t)snprintf(tmp_zip, sizeof(tmp_zip), "%s/pack.zip", work_dir) >= sizeof(tmp_zip) ||
        (size_t)snprintf(staging_dir, sizeof(staging_dir), "%s/extracted", work_dir) >= sizeof(staging_dir) ||
        mkdir(staging_dir, 0700) != 0) {
        if (work_dir[0])
            hub_remove_tree(work_dir);
        set_err(err, err_cap, "Could not prepare temporary staging directory");
        return false;
    }

    OnlineTransfer local;
    TransferProxy proxy;
    init_transfer_proxy(&local, &proxy, transfer);

    OnlineEntry entry = {0};
    entry.path = (char *)pack->key;
    entry.key = (char *)pack->key;
    entry.size = pack->size;
    memcpy(entry.sha256, sha_norm, sizeof(entry.sha256));

    bool ok = false;
    int extracted = 0;
    if (!online_fetch_verified_to(ALLCG_CDN_ID, &entry, tmp_zip, &local)) {
        sync_transfer_error(transfer, &local);
        set_err(err, err_cap, local.error[0] ? local.error : "Download or SHA-256 verification failed");
        goto cleanup;
    }

    if (local.stopping(local.context)) {
        set_err(err, err_cap, "Cancelled.");
        goto cleanup;
    }

    if (!hub_allcg_extract_zip_to_dir(tmp_zip, staging_dir, &extracted, err, err_cap))
        goto cleanup;

    if (local.stopping(local.context)) {
        set_err(err, err_cap, "Cancelled.");
        goto cleanup;
    }

    atomic_bool cancel_flag = false;
    HubSaveResult save_res = {0};
    if (!hub_save_import_from_dir(root, game, staging_dir, &cancel_flag, &save_res)) {
        set_err(err, err_cap, save_res.error[0] ? save_res.error : "Could not import extracted saves");
        goto cleanup;
    }
    if (save_res.copied == 0) {
        set_err(err, err_cap, "No save files were imported");
        goto cleanup;
    }

    /* Rance 10 legacy SaveData/ compatibility: if the game's save directory already has a
     * real non-symlink SaveData/ subdirectory, mirror extracted files there too so stale
     * GlobalSave.asd / Collection.asd inside SaveData/ never shadow the newly installed pack. */
    if (!strcmp(pack->game_id, "rance10")) {
        char save_dir[HUB_PATH_SIZE];
        char legacy_dir[HUB_PATH_SIZE * 2];
        HubGame validated;
        if (hub_game_init(&validated, game->engine, game->name) &&
            hub_game_save_path(root, &validated, save_dir) &&
            (size_t)snprintf(legacy_dir, sizeof(legacy_dir), "%s/SaveData", save_dir) < sizeof(legacy_dir)) {
            struct stat sd_st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
            bool has_legacy = (stat(legacy_dir, &sd_st) == 0 && S_ISDIR(sd_st.st_mode));
#else
            bool has_legacy = (lstat(legacy_dir, &sd_st) == 0 &&
                               !S_ISLNK(sd_st.st_mode) && S_ISDIR(sd_st.st_mode));
#endif
            if (has_legacy) {
                unsigned char *mbuf = malloc(ALLCG_EXTRACT_BUF);
                bool mirrored = mbuf && mirror_dir_atomic(staging_dir, legacy_dir, mbuf, ALLCG_EXTRACT_BUF, 0);
                free(mbuf);
                if (!mirrored) {
                    set_err(err, err_cap, "Could not mirror All-CG saves into SaveData/");
                    goto cleanup;
                }
            }
        }
    }

    if (out_files)
        *out_files = (int)save_res.copied;
    ok = true;

cleanup:
    if (work_dir[0])
        hub_remove_tree(work_dir);
    return ok;
}
