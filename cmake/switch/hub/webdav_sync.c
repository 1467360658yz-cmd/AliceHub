#include "webdav_sync.h"
#include "cJSON.h"
#include "fs_util.h"
#include "platform.h"
#include "save_store.h"
#include "save_storage.h"
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
#include "sync_transport.h"
#endif

#include <ctype.h>
#include <curl/curl.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define WEBDAV_CONFIG_FILE "webdav_sync.json"
#define WEBDAV_STATE_DIR "webdav_sync_state"
#define WEBDAV_MAX_SCAN_DEPTH 16
#define WEBDAV_MAX_PROPFIND_BYTES (4u * 1024u * 1024u)
#define WEBDAV_MAX_FILE_BYTES (64u * 1024u * 1024u)
#define WEBDAV_URL_BUF 2048
#define WEBDAV_PATH_BUF 1024

static const char PROPFIND_BODY[] =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
    "<D:propfind xmlns:D=\"DAV:\">"
    "<D:prop><D:resourcetype/><D:getcontentlength/><D:getetag/><D:getlastmodified/></D:prop>"
    "</D:propfind>";

static pthread_mutex_t sync_mutex = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
    size_t limit;
    bool overflow;
    const atomic_bool *stop;
} MemBuf;

typedef struct {
    char etag[192];
    char last_modified[96];
    char location[WEBDAV_URL_BUF];
    bool content_range;
} RespHeaders;

typedef struct {
    char rel_path[512];
    char full_path[WEBDAV_PATH_BUF];
} LocalFileEntry;

typedef struct {
    LocalFileEntry *items;
    size_t count;
    size_t capacity;
} LocalFileList;

typedef struct {
    char rel_path[512];
    char hash[65];
    char etag[192];
    char last_modified[96];
    int64_t size;
    bool has_conflict;
    char conflict_local[65];
    char conflict_remote[65];
    char conflict_copy[512];
} SyncRecord;

typedef struct {
    const char *path;
    size_t index;
} PathSlot;

typedef struct {
    SyncRecord *items;
    PathSlot *slots;
    bool incomplete;
    size_t count;
    size_t capacity;
} SyncRecordList;

typedef struct {
    char **items;
    size_t count;
    size_t capacity;
} StrList;

static void set_error(char out[160], const char *msg)
{
    if (!out)
        return;
    snprintf(out, 160, "%s", msg ? msg : "");
}

static bool is_stopped(const atomic_bool *stop)
{
    return stop && atomic_load(stop);
}

static void sha256_finish_hex(HubSha256 *ctx, char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    uint8_t digest[32];
    hub_sha256_final(ctx, digest);
    for (int i = 0; i < 32; ++i) {
        hex[i * 2] = digits[digest[i] >> 4];
        hex[i * 2 + 1] = digits[digest[i] & 0x0f];
    }
    hex[64] = '\0';
}

static void sha256_hex_bytes(const void *data, size_t len, char hex[65])
{
    HubSha256 ctx;
    hub_sha256_init(&ctx);
    if (len > 0)
        hub_sha256_update(&ctx, data, len);
    sha256_finish_hex(&ctx, hex);
}

/* An empty expected hash means the destination must still be absent. */
static bool local_save_matches(const char *path, const char *expected_hash)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return !*expected_hash && errno == ENOENT;
    if (!*expected_hash || !S_ISREG(st.st_mode) || (uint64_t)st.st_size > WEBDAV_MAX_FILE_BYTES)
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    HubSha256 ctx;
    hub_sha256_init(&ctx);
    unsigned char buf[8192];
    size_t total = 0, len;
    while ((len = fread(buf, 1, sizeof(buf), fp)) != 0) {
        total += len;
        if (total > (size_t)st.st_size)
            break;
        hub_sha256_update(&ctx, buf, len);
    }
    bool ok = !ferror(fp) && total == (size_t)st.st_size;
    if (fclose(fp) != 0 || !ok)
        return false;
    char hash[65];
    sha256_finish_hex(&ctx, hash);
    return !strcmp(hash, expected_hash);
}


static void trim_inplace(char *s)
{
    if (!s)
        return;
    char *start = s;
    while (*start && isspace((unsigned char)*start))
        ++start;
    size_t len = strlen(start);
    while (len > 0 && isspace((unsigned char)start[len - 1]))
        --len;
    if (start != s)
        memmove(s, start, len);
    s[len] = '\0';
}

static bool is_safe_segment(const char *seg)
{
    if (!seg || !*seg)
        return false;
    if (!strcmp(seg, ".") || !strcmp(seg, ".."))
        return false;
    return !strchr(seg, '/') && !strchr(seg, '\\');
}

bool hub_webdav_should_ignore_name(const char *name)
{
    if (!name || !*name || name[0] == '.')
        return true;
    if (!strcasecmp(name, "crash.log") ||
        !strcasecmp(name, "crash_history.log") ||
        !strcasecmp(name, "last_error.log"))
        return true;
    size_t len = strlen(name);
    if ((len >= 13 && !strcasecmp(name + len - 13, ".hub-edit.bak")) ||
        (len >= 8 && !strcasecmp(name + len - 8, ".hub-old")) ||
        (len >= 8 && !strcasecmp(name + len - 8, ".hub-tmp")) ||
        (len >= 4 && !strcasecmp(name + len - 4, ".tmp")) ||
        (len >= 5 && !strcasecmp(name + len - 5, ".part")))
        return true;
    /* Match ".conflict-" case-insensitively */
    for (const char *p = name; *p; ++p) {
        if (*p == '.' && !strncasecmp(p, ".conflict-", 10))
            return true;
    }
    return false;
}

void hub_webdav_config_defaults(HubWebDavConfig *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->protocol = HUB_SYNC_WEBDAV;
    cfg->enabled = false;
    cfg->auto_sync = true;
    cfg->sync_all_games = true;
    cfg->tls_insecure = false;
    snprintf(cfg->remote_path, sizeof(cfg->remote_path), "%s", HUB_WEBDAV_DEFAULT_REMOTE_PATH);
}

const char *hub_sync_protocol_id(HubSyncProtocol proto)
{
    switch (proto) {
    case HUB_SYNC_SMB:  return "smb";
    case HUB_SYNC_SFTP: return "sftp";
    case HUB_SYNC_FTP:  return "ftp";
    case HUB_SYNC_NFS:  return "nfs";
    case HUB_SYNC_WEBDAV:
    default:            return "webdav";
    }
}

HubSyncProtocol hub_sync_protocol_from_id(const char *id)
{
    if (!id || !*id)
        return HUB_SYNC_WEBDAV;
    if (!strcasecmp(id, "smb") || !strcasecmp(id, "smb2") || !strcasecmp(id, "smb3"))
        return HUB_SYNC_SMB;
    if (!strcasecmp(id, "sftp") || !strcasecmp(id, "ssh"))
        return HUB_SYNC_SFTP;
    if (!strcasecmp(id, "ftp") || !strcasecmp(id, "ftps") || !strcasecmp(id, "ftpes"))
        return HUB_SYNC_FTP;
    if (!strcasecmp(id, "nfs") || !strcasecmp(id, "nfs3") || !strcasecmp(id, "nfs4"))
        return HUB_SYNC_NFS;
    return HUB_SYNC_WEBDAV;
}

HubSyncProtocol hub_sync_protocol_from_url(const char *url)
{
    if (!url)
        return HUB_SYNC_WEBDAV;
    while (*url && isspace((unsigned char)*url))
        ++url;
    if (!strncasecmp(url, "smb://", 6))
        return HUB_SYNC_SMB;
    if (!strncasecmp(url, "sftp://", 7))
        return HUB_SYNC_SFTP;
    if (!strncasecmp(url, "ftp://", 6) || !strncasecmp(url, "ftps://", 7) || !strncasecmp(url, "ftpes://", 8))
        return HUB_SYNC_FTP;
    if (!strncasecmp(url, "nfs://", 6))
        return HUB_SYNC_NFS;
    return HUB_SYNC_WEBDAV;
}

bool hub_sync_protocol_supported(HubSyncProtocol proto)
{
    if (proto == HUB_SYNC_WEBDAV)
        return true;
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
    return alice_sync_protocol_is_supported((AliceSyncProtocol)proto);
#else
    return false;
#endif
}

bool hub_webdav_is_game_selected(const HubWebDavConfig *cfg, const char *game_key)
{
    if (!cfg || !game_key || !*game_key)
        return false;
    for (size_t i = 0; i < cfg->selected_count && i < HUB_WEBDAV_MAX_SELECTED; ++i) {
        if (!strcmp(cfg->selected_games[i], game_key))
            return true;
    }
    return false;
}

bool hub_webdav_should_sync_game(const HubWebDavConfig *cfg, const char *game_key)
{
    if (!cfg || !game_key || !*game_key)
        return false;
    if (cfg->sync_all_games)
        return true;
    return hub_webdav_is_game_selected(cfg, game_key);
}

bool hub_webdav_toggle_selected_game(HubWebDavConfig *cfg, const char *game_key)
{
    if (!cfg || !game_key || !is_safe_segment(game_key) || game_key[0] == '.')
        return false;
    for (size_t i = 0; i < cfg->selected_count && i < HUB_WEBDAV_MAX_SELECTED; ++i) {
        if (!strcmp(cfg->selected_games[i], game_key)) {
            for (size_t j = i + 1; j < cfg->selected_count; ++j)
                memcpy(cfg->selected_games[j - 1], cfg->selected_games[j], HUB_WEBDAV_KEY_SIZE);
            cfg->selected_count--;
            cfg->selected_games[cfg->selected_count][0] = '\0';
            return true;
        }
    }
    if (cfg->selected_count >= HUB_WEBDAV_MAX_SELECTED)
        return false;
    snprintf(cfg->selected_games[cfg->selected_count], HUB_WEBDAV_KEY_SIZE, "%s", game_key);
    cfg->selected_count++;
    return true;
}

bool hub_webdav_derive_game_key(const char *save_dir, const char *fallback_name, char out[HUB_WEBDAV_KEY_SIZE])
{
    out[0] = '\0';
    if (save_dir && *save_dir) {
        static const char marker[] = "/" HUB_ENTRY_SAVES "/";
        const char *hit = strstr(save_dir, marker);
        if (hit) {
            const char *game_start = hit + sizeof(marker) - 1;
            const char *sep = strchr(game_start, '/');
            if (sep && sep > game_start && sep[1]) {
                size_t glen = (size_t)(sep - game_start);
                const char *hash_start = sep + 1;
                const char *hash_end = strchr(hash_start, '/');
                size_t hlen = hash_end ? (size_t)(hash_end - hash_start) : strlen(hash_start);
                if (glen > 0 && hlen > 0) {
                    char gbuf[HUB_WEBDAV_KEY_SIZE];
                    char hbuf[HUB_WEBDAV_KEY_SIZE];
                    if (glen >= sizeof(gbuf)) glen = sizeof(gbuf) - 1;
                    if (hlen >= sizeof(hbuf)) hlen = sizeof(hbuf) - 1;
                    memcpy(gbuf, game_start, glen);
                    gbuf[glen] = '\0';
                    memcpy(hbuf, hash_start, hlen);
                    hbuf[hlen] = '\0';
                    if (is_safe_segment(gbuf) && is_safe_segment(hbuf)) {
                        int n = snprintf(out, HUB_WEBDAV_KEY_SIZE, "%s__%s", gbuf, hbuf);
                        if (n > 0 && (size_t)n < HUB_WEBDAV_KEY_SIZE)
                            return true;
                    }
                }
            }
        }
        /* Strip trailing slashes before taking leaf */
        size_t len = strlen(save_dir);
        while (len > 1 && save_dir[len - 1] == '/')
            --len;
        const char *leaf = save_dir;
        for (size_t i = len; i > 0; --i) {
            if (save_dir[i - 1] == '/') {
                leaf = save_dir + i;
                break;
            }
        }
        size_t llen = (size_t)(save_dir + len - leaf);
        if (llen > 0 && llen < HUB_WEBDAV_KEY_SIZE) {
            memcpy(out, leaf, llen);
            out[llen] = '\0';
            if (is_safe_segment(out))
                return true;
            out[0] = '\0';
        }
    }
    if (fallback_name && is_safe_segment(fallback_name)) {
        snprintf(out, HUB_WEBDAV_KEY_SIZE, "%s", fallback_name);
        return true;
    }
    return false;
}

bool hub_sync_normalize_url(HubSyncProtocol proto, const char *raw, char out[HUB_WEBDAV_URL_SIZE])
{
    out[0] = '\0';
    if (!raw)
        return false;
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
    if (proto != HUB_SYNC_WEBDAV)
        return alice_sync_normalize_url((AliceSyncProtocol)proto, raw, out, HUB_WEBDAV_URL_SIZE);
#else
    if (proto != HUB_SYNC_WEBDAV)
        return false;
#endif
    char tmp[HUB_WEBDAV_URL_SIZE];
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s", raw) >= sizeof(tmp))
        return false;
    trim_inplace(tmp);
    if (!tmp[0])
        return true;
    const char *sep = strstr(tmp, "://");
    if (sep) {
        size_t slen = (size_t)(sep - tmp);
        if (!((slen == 4 && !strncasecmp(tmp, "http", 4)) ||
              (slen == 5 && !strncasecmp(tmp, "https", 5))))
            return false;
        snprintf(out, HUB_WEBDAV_URL_SIZE, "%s", tmp);
    } else {
        if ((size_t)snprintf(out, HUB_WEBDAV_URL_SIZE, "https://%s", tmp) >= HUB_WEBDAV_URL_SIZE)
            return false;
    }
    size_t len = strlen(out);
    while (len > 0 && out[len - 1] == '/') {
        if (len >= 3 && out[len - 2] == '/' && out[len - 3] == ':')
            break;
        out[--len] = '\0';
    }
    /* Verify non-empty host after scheme:// */
    const char *host = strstr(out, "://");
    if (!host || !host[3] || host[3] == '/')
        return false;
    return true;
}

bool hub_webdav_normalize_url(const char *raw, char out[HUB_WEBDAV_URL_SIZE])
{
    return hub_sync_normalize_url(HUB_SYNC_WEBDAV, raw, out);
}

bool hub_webdav_normalize_remote_path(const char *raw, char out[HUB_WEBDAV_PATH_SIZE])
{
    out[0] = '\0';
    if (!raw || !*raw)
        return true;
    char copy[HUB_WEBDAV_PATH_SIZE];
    if ((size_t)snprintf(copy, sizeof(copy), "%s", raw) >= sizeof(copy))
        return false;
    for (char *p = copy; *p; ++p) {
        if (*p == '\\')
            *p = '/';
    }
    size_t pos = 0;
    char *saveptr = NULL;
    for (char *tok = strtok_r(copy, "/", &saveptr); tok; tok = strtok_r(NULL, "/", &saveptr)) {
        trim_inplace(tok);
        if (!*tok || !strcmp(tok, ".") || !strcmp(tok, ".."))
            continue;
        int n = snprintf(out + pos, HUB_WEBDAV_PATH_SIZE - pos, "/%s", tok);
        if (n < 0 || (size_t)n >= HUB_WEBDAV_PATH_SIZE - pos)
            return false;
        pos += (size_t)n;
    }
    return true;
}

bool hub_webdav_config_is_configured(const HubWebDavConfig *cfg)
{
    return cfg && cfg->server_url[0] != '\0';
}

bool hub_webdav_config_is_active(const HubWebDavConfig *cfg)
{
    return cfg && cfg->enabled && cfg->server_url[0] != '\0';
}

bool hub_webdav_config_is_auto_active(const HubWebDavConfig *cfg)
{
    return hub_webdav_config_is_active(cfg) && cfg->auto_sync;
}

static bool write_file_atomic(const char *path, const void *data, size_t len, mode_t mode,
                              const char *expected_hash)
{
    char parent[WEBDAV_PATH_BUF];
    if ((size_t)snprintf(parent, sizeof(parent), "%s", path) >= sizeof(parent))
        return false;
    for (char *p = parent + 1; (p = strchr(p, '/')); ++p) {
        if (p[-1] == ':')
            continue;
        *p = '\0';
        if (mkdir(parent, 0777) != 0 && errno != EEXIST)
            return false;
        *p = '/';
    }
    char tmp[WEBDAV_PATH_BUF + 32];
    if ((size_t)snprintf(tmp, sizeof(tmp), "%s.webdav.tmp", path) >= sizeof(tmp))
        return false;
    if (unlink(tmp) != 0 && errno != ENOENT)
        return false;
    FILE *fp = fopen(tmp, "wb");
    if (!fp)
        return false;
    bool ok = (len == 0 || fwrite(data, 1, len, fp) == len);
    if (ok && fflush(fp) != 0)
        ok = false;
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
    if (ok && fsync(fileno(fp)) != 0 && errno != EINVAL && errno != ENOSYS)
        ok = false;
#endif
    if (fclose(fp) != 0)
        ok = false;
    /* Recheck after slow GET, backup and flush, just before publishing. */
    if (ok && expected_hash && !local_save_matches(path, expected_hash))
        ok = false;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
    (void)mode;
    /* Switch fsdev and PS Vita ux0: cannot replace an existing file with a single rename. */
    ok = ok && hub_save_replace_file(tmp, path, expected_hash && !*expected_hash);
#else
    if (ok && mode && chmod(tmp, mode) != 0)
        ok = false;
    ok = ok && rename(tmp, path) == 0;
#endif
    if (!ok)
        unlink(tmp);
    return ok;
}

static unsigned char *read_file_all(const char *path, size_t *out_len)
{
    *out_len = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return NULL;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    long sz = ftell(fp);
    if (sz < 0 || (uint64_t)sz > WEBDAV_MAX_FILE_BYTES) {
        fclose(fp);
        return NULL;
    }
    rewind(fp);
    size_t len = (size_t)sz;
    unsigned char *buf = malloc(len + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    if (len > 0 && fread(buf, 1, len, fp) != len) {
        free(buf);
        fclose(fp);
        return NULL;
    }
    buf[len] = '\0';
    fclose(fp);
    *out_len = len;
    return buf;
}

bool hub_webdav_config_load(const char *root, HubWebDavConfig *cfg)
{
    hub_webdav_config_defaults(cfg);
    if (!root || !*root)
        return false;
    char path[WEBDAV_PATH_BUF];
    if ((size_t)snprintf(path, sizeof(path), "%s/%s", root, WEBDAV_CONFIG_FILE) >= sizeof(path))
        return false;
    size_t len = 0;
    unsigned char *raw = read_file_all(path, &len);
    if (!raw)
        return false;
    cJSON *json = cJSON_Parse((const char *)raw);
    (void)len;
    free(raw);
    if (!json || !cJSON_IsObject(json)) {
        cJSON_Delete(json);
        return false;
    }
    const cJSON *pr = cJSON_GetObjectItemCaseSensitive(json, "protocol");
    const cJSON *en = cJSON_GetObjectItemCaseSensitive(json, "enabled");
    const cJSON *au = cJSON_GetObjectItemCaseSensitive(json, "autoSync");
    const cJSON *ti = cJSON_GetObjectItemCaseSensitive(json, "tlsInsecure");
    const cJSON *url = cJSON_GetObjectItemCaseSensitive(json, "serverUrl");
    const cJSON *usr = cJSON_GetObjectItemCaseSensitive(json, "username");
    const cJSON *pwd = cJSON_GetObjectItemCaseSensitive(json, "password");
    const cJSON *dom = cJSON_GetObjectItemCaseSensitive(json, "smbDomain");
    const cJSON *rp = cJSON_GetObjectItemCaseSensitive(json, "remotePath");
    const cJSON *ts = cJSON_GetObjectItemCaseSensitive(json, "lastSyncTime");
    const cJSON *sa = cJSON_GetObjectItemCaseSensitive(json, "syncAllGames");
    const cJSON *sg = cJSON_GetObjectItemCaseSensitive(json, "selectedGames");
    if (cJSON_IsString(pr) && pr->valuestring)
        cfg->protocol = hub_sync_protocol_from_id(pr->valuestring);
    else if (cJSON_IsString(url) && url->valuestring)
        cfg->protocol = hub_sync_protocol_from_url(url->valuestring);
    if (cJSON_IsBool(en))
        cfg->enabled = cJSON_IsTrue(en);
    if (cJSON_IsBool(au))
        cfg->auto_sync = cJSON_IsTrue(au);
    if (cJSON_IsBool(sa))
        cfg->sync_all_games = cJSON_IsTrue(sa);
    if (cJSON_IsBool(ti))
        cfg->tls_insecure = cJSON_IsTrue(ti);
    if (cJSON_IsString(url) && url->valuestring)
        (void)hub_sync_normalize_url(cfg->protocol, url->valuestring, cfg->server_url);
    if (cJSON_IsString(usr) && usr->valuestring)
        snprintf(cfg->username, sizeof(cfg->username), "%s", usr->valuestring);
    if (cJSON_IsString(pwd) && pwd->valuestring)
        snprintf(cfg->password, sizeof(cfg->password), "%s", pwd->valuestring);
    if (cJSON_IsString(dom) && dom->valuestring)
        snprintf(cfg->smb_domain, sizeof(cfg->smb_domain), "%s", dom->valuestring);
    if (cJSON_IsString(rp) && rp->valuestring && rp->valuestring[0]) {
        char norm[HUB_WEBDAV_PATH_SIZE];
        if (hub_webdav_normalize_remote_path(rp->valuestring, norm) && norm[0])
            snprintf(cfg->remote_path, sizeof(cfg->remote_path), "%s", norm);
    }
    if (cJSON_IsNumber(ts))
        cfg->last_sync_time = (int64_t)ts->valuedouble;
    if (cJSON_IsArray(sg)) {
        for (const cJSON *item = sg->child; item; item = item->next) {
            if (cJSON_IsString(item) && item->valuestring &&
                is_safe_segment(item->valuestring) && item->valuestring[0] != '.' &&
                !hub_webdav_is_game_selected(cfg, item->valuestring) &&
                cfg->selected_count < HUB_WEBDAV_MAX_SELECTED) {
                snprintf(cfg->selected_games[cfg->selected_count], HUB_WEBDAV_KEY_SIZE, "%s", item->valuestring);
                cfg->selected_count++;
            }
        }
    }
    cJSON_Delete(json);
    return true;
}

bool hub_webdav_config_save(const char *root, const HubWebDavConfig *cfg)
{
    if (!root || !*root || !cfg)
        return false;
    char norm_url[HUB_WEBDAV_URL_SIZE];
    char norm_path[HUB_WEBDAV_PATH_SIZE];
    if (!hub_sync_normalize_url(cfg->protocol, cfg->server_url, norm_url))
        return false;
    if (!hub_webdav_normalize_remote_path(cfg->remote_path, norm_path))
        return false;
    if (!norm_path[0])
        snprintf(norm_path, sizeof(norm_path), "%s", HUB_WEBDAV_DEFAULT_REMOTE_PATH);

    cJSON *json = cJSON_CreateObject();
    if (!json)
        return false;
    cJSON_AddStringToObject(json, "protocol", hub_sync_protocol_id(cfg->protocol));
    cJSON_AddBoolToObject(json, "enabled", cfg->enabled);
    cJSON_AddBoolToObject(json, "autoSync", cfg->auto_sync);
    cJSON_AddBoolToObject(json, "syncAllGames", cfg->sync_all_games);
    cJSON_AddBoolToObject(json, "tlsInsecure", cfg->tls_insecure);
    cJSON_AddStringToObject(json, "serverUrl", norm_url);
    cJSON_AddStringToObject(json, "username", cfg->username);
    cJSON_AddStringToObject(json, "password", cfg->password);
    if (cfg->smb_domain[0])
        cJSON_AddStringToObject(json, "smbDomain", cfg->smb_domain);
    cJSON_AddStringToObject(json, "remotePath", norm_path);
    cJSON_AddNumberToObject(json, "lastSyncTime", (double)cfg->last_sync_time);
    cJSON *arr = cJSON_AddArrayToObject(json, "selectedGames");
    if (arr) {
        for (size_t i = 0; i < cfg->selected_count && i < HUB_WEBDAV_MAX_SELECTED; ++i) {
            if (cfg->selected_games[i][0])
                cJSON_AddItemToArray(arr, cJSON_CreateString(cfg->selected_games[i]));
        }
    }

    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text)
        return false;

    char path[WEBDAV_PATH_BUF];
    bool ok = (size_t)snprintf(path, sizeof(path), "%s/%s", root, WEBDAV_CONFIG_FILE) < sizeof(path) &&
              write_file_atomic(path, text, strlen(text), 0600, NULL);
    free(text);
    return ok;
}

void hub_webdav_config_clear(const char *root)
{
    if (!root || !*root)
        return;
    char path[WEBDAV_PATH_BUF];
    if ((size_t)snprintf(path, sizeof(path), "%s/%s", root, WEBDAV_CONFIG_FILE) < sizeof(path))
        unlink(path);
}

/* ---------------- URL encoding/decoding & XML PROPFIND parser ---------------- */

static bool append_percent_encoded_segment(char *dst, size_t cap, size_t *pos, const char *seg)
{
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *p = (const unsigned char *)seg; *p; ++p) {
        unsigned char c = *p;
        bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
        if (unreserved) {
            if (*pos + 1 >= cap)
                return false;
            dst[(*pos)++] = (char)c;
        } else {
            if (*pos + 3 >= cap)
                return false;
            dst[(*pos)++] = '%';
            dst[(*pos)++] = hex[c >> 4];
            dst[(*pos)++] = hex[c & 0x0f];
        }
    }
    dst[*pos] = '\0';
    return true;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void decode_href_path(const char *href, char *out, size_t cap)
{
    out[0] = '\0';
    if (!href || cap < 2)
        return;
    const char *p = href;
    if (!strncasecmp(p, "http://", 7) || !strncasecmp(p, "https://", 8)) {
        p = strstr(p, "://") + 3;
        p = strchr(p, '/');
        if (!p) {
            strcpy(out, "/");
            return;
        }
    }
    char raw[WEBDAV_URL_BUF];
    size_t rlen = 0;
    while (*p && *p != '?' && *p != '#' && rlen + 1 < sizeof(raw)) {
        if (*p == '%' && p[1] && p[2]) {
            int hi = hex_val(p[1]), lo = hex_val(p[2]);
            if (hi >= 0 && lo >= 0) {
                raw[rlen++] = (char)((hi << 4) | lo);
                p += 3;
                continue;
            }
        }
        raw[rlen++] = *p++;
    }
    raw[rlen] = '\0';

    /* Normalize slashes: "/a/b/" -> "/a/b", "/" -> "/" */
    size_t pos = 0;
    char *saveptr = NULL;
    for (char *tok = strtok_r(raw, "/", &saveptr); tok; tok = strtok_r(NULL, "/", &saveptr)) {
        if (!*tok)
            continue;
        int n = snprintf(out + pos, cap - pos, "/%s", tok);
        if (n < 0 || (size_t)n >= cap - pos)
            break;
        pos += (size_t)n;
    }
    if (pos == 0)
        strcpy(out, "/");
}

static void decode_xml_entities(const char *src, size_t len, char *out, size_t cap)
{
    size_t pos = 0;
    for (size_t i = 0; i < len && pos + 1 < cap;) {
        if (src[i] == '&') {
            if (i + 5 <= len && !strncmp(src + i, "&amp;", 5)) {
                out[pos++] = '&'; i += 5; continue;
            }
            if (i + 4 <= len && !strncmp(src + i, "&lt;", 4)) {
                out[pos++] = '<'; i += 4; continue;
            }
            if (i + 4 <= len && !strncmp(src + i, "&gt;", 4)) {
                out[pos++] = '>'; i += 4; continue;
            }
            if (i + 6 <= len && !strncmp(src + i, "&quot;", 6)) {
                out[pos++] = '"'; i += 6; continue;
            }
            if (i + 6 <= len && !strncmp(src + i, "&apos;", 6)) {
                out[pos++] = '\''; i += 6; continue;
            }
            if (i + 4 <= len && src[i + 1] == '#') {
                size_t semi = i + 2;
                while (semi < len && src[semi] != ';' && semi - i < 12)
                    ++semi;
                if (semi < len && src[semi] == ';') {
                    unsigned long cp = 0;
                    if (src[i + 2] == 'x' || src[i + 2] == 'X')
                        cp = strtoul(src + i + 3, NULL, 16);
                    else
                        cp = strtoul(src + i + 2, NULL, 10);
                    if (cp > 0 && cp < 0x80) {
                        out[pos++] = (char)cp;
                        i = semi + 1;
                        continue;
                    }
                }
            }
        }
        out[pos++] = src[i++];
    }
    out[pos] = '\0';
}

/* Finds the next XML tag (matching local name case-insensitively) within [cur, end). */
static bool xml_next_tag(const char *cur, const char *end,
                         const char **tag_start, const char **tag_end,
                         bool *is_close, bool *is_self_close,
                         char local_name[64])
{
    const char *p = cur;
    while (p < end) {
        p = memchr(p, '<', (size_t)(end - p));
        if (!p || p + 1 >= end)
            return false;
        /* Skip comments, PI, CDATA, DOCTYPE */
        if (p[1] == '!') {
            if (p + 4 <= end && !memcmp(p, "<!--", 4)) {
                const char *q = p + 4;
                const char *c = NULL;
                while (q + 3 <= end) {
                    const char *dash = memchr(q, '-', (size_t)(end - q - 2));
                    if (!dash)
                        break;
                    if (dash[1] == '-' && dash[2] == '>') {
                        c = dash;
                        break;
                    }
                    q = dash + 1;
                }
                if (!c)
                    return false;
                p = c + 3;
                continue;
            }
            const char *gt = memchr(p + 2, '>', (size_t)(end - (p + 2)));
            if (!gt) return false;
            p = gt + 1;
            continue;
        }
        if (p[1] == '?') {
            const char *gt = memchr(p + 2, '>', (size_t)(end - (p + 2)));
            if (!gt) return false;
            p = gt + 1;
            continue;
        }
        const char *gt = memchr(p + 1, '>', (size_t)(end - (p + 1)));
        if (!gt)
            return false;
        *tag_start = p;
        *tag_end = gt + 1;
        const char *n = p + 1;
        *is_close = (*n == '/');
        if (*is_close)
            ++n;
        *is_self_close = (!*is_close && gt > n && gt[-1] == '/');
        while (n < gt && isspace((unsigned char)*n))
            ++n;
        const char *nend = n;
        while (nend < gt && !isspace((unsigned char)*nend) && *nend != '/' && *nend != '>')
            ++nend;
        const char *colon = memchr(n, ':', (size_t)(nend - n));
        const char *ln = colon ? colon + 1 : n;
        size_t lnl = (size_t)(nend - ln);
        if (lnl >= 64)
            lnl = 63;
        for (size_t i = 0; i < lnl; ++i)
            local_name[i] = (char)tolower((unsigned char)ln[i]);
        local_name[lnl] = '\0';
        return true;
    }
    return false;
}

/* Arrays grow in powers of two. Keep the table at most half full and
 * rebuild its borrowed path pointers whenever the backing array moves. */
static PathSlot *path_slot(PathSlot *slots, size_t capacity, const char *path)
{
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)path; *p; ++p)
        hash = (hash ^ *p) * 16777619u;
    size_t mask = 2 * capacity - 1;
    size_t pos = hash & mask;
    while (slots[pos].path && strcmp(slots[pos].path, path))
        pos = (pos + 1) & mask;
    return &slots[pos];
}

/* A PROPFIND can list the same child more than once. The recursive scan
 * appends already deduplicated children from disjoint directories. */
static bool entry_list_push(HubWebDavEntryList *list, const HubWebDavEntry *entry, PathSlot **seen)
{
    if (seen && *seen && path_slot(*seen, list->capacity, entry->rel_path)->path)
        return true;
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 16;
        PathSlot *slots = seen ? calloc(2 * n, sizeof(*slots)) : NULL;
        if (seen && !slots)
            return false;
        HubWebDavEntry *next = realloc(list->items, n * sizeof(*next));
        if (!next) {
            free(slots);
            return false;
        }
        list->items = next;
        list->capacity = n;
        if (seen) {
            free(*seen);
            *seen = slots;
            for (size_t i = 0; i < list->count; ++i) {
                const char *path = next[i].rel_path;
                path_slot(slots, n, path)->path = path;
            }
        }
    }
    HubWebDavEntry *added = &list->items[list->count++];
    *added = *entry;
    if (seen)
        path_slot(*seen, list->capacity, added->rel_path)->path = added->rel_path;
    return true;
}

void hub_webdav_entry_list_free(HubWebDavEntryList *list)
{
    if (!list)
        return;
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static bool parse_propfind_internal(const char *xml, size_t xml_len,
                                    const char *requested_encoded_path,
                                    const char *parent_rel_path,
                                    HubWebDavEntryList *out,
                                    bool *out_matched)
{
    memset(out, 0, sizeof(*out));
    if (out_matched)
        *out_matched = true;
    if (!xml || !xml_len || !requested_encoded_path)
        return true;

    char req_decoded[WEBDAV_URL_BUF];
    decode_href_path(requested_encoded_path, req_decoded, sizeof(req_decoded));
    size_t req_len = strlen(req_decoded);

    const char *cur = xml;
    const char *end = xml + xml_len;

    bool in_response = false, in_propstat = false, in_prop = false, in_resourcetype = false;
    bool has_propstat = false, chosen_ok = false, chosen_dir = false;
    PathSlot *seen = NULL;
    size_t response_count = 0;
    bool matched_collection = false;
    int64_t chosen_size = -1;
    char chosen_etag[192] = {0}, chosen_lm[96] = {0};

    char href_raw[WEBDAV_URL_BUF] = {0};
    char ps_status[96] = {0};
    bool ps_dir = false;
    int64_t ps_size = -1;
    char ps_etag[192] = {0}, ps_lm[96] = {0};

    const char *text_capture_start = NULL;
    char text_capture_tag[64] = {0};

    const char *ts, *te;
    bool is_close, is_self;
    char lname[64];
    while (xml_next_tag(cur, end, &ts, &te, &is_close, &is_self, lname)) {
        if (text_capture_start && is_close && !strcmp(lname, text_capture_tag)) {
            char val[WEBDAV_URL_BUF];
            decode_xml_entities(text_capture_start, (size_t)(ts - text_capture_start), val, sizeof(val));
            trim_inplace(val);
            if (!strcmp(text_capture_tag, "href") && in_response && !in_propstat) {
                snprintf(href_raw, sizeof(href_raw), "%s", val);
            } else if (!strcmp(text_capture_tag, "status") && in_propstat && !in_prop) {
                snprintf(ps_status, sizeof(ps_status), "%.95s", val);
            } else if (!strcmp(text_capture_tag, "getcontentlength") && in_prop) {
                if (val[0] && val[strspn(val, "0123456789")] == '\0')
                    ps_size = strtoll(val, NULL, 10);
            } else if (!strcmp(text_capture_tag, "getetag") && in_prop) {
                snprintf(ps_etag, sizeof(ps_etag), "%.191s", val);
            } else if (!strcmp(text_capture_tag, "getlastmodified") && in_prop) {
                snprintf(ps_lm, sizeof(ps_lm), "%.95s", val);
            }
            text_capture_start = NULL;
            text_capture_tag[0] = '\0';
        }

        if (!is_close) {
            if (!strcmp(lname, "response")) {
                in_response = true;
                in_propstat = in_prop = in_resourcetype = false;
                has_propstat = chosen_ok = chosen_dir = false;
                chosen_size = -1;
                chosen_etag[0] = chosen_lm[0] = href_raw[0] = '\0';
            } else if (in_response && !strcmp(lname, "propstat")) {
                in_propstat = true;
                in_prop = in_resourcetype = false;
                ps_status[0] = ps_etag[0] = ps_lm[0] = '\0';
                ps_dir = false;
                ps_size = -1;
            } else if (in_propstat && !strcmp(lname, "prop")) {
                in_prop = true;
            } else if (in_prop && !strcmp(lname, "resourcetype")) {
                if (!is_self)
                    in_resourcetype = true;
            } else if (in_resourcetype && !strcmp(lname, "collection")) {
                ps_dir = true;
            } else if (!is_self &&
                       ((in_response && !in_propstat && !strcmp(lname, "href")) ||
                        (in_propstat && !in_prop && !strcmp(lname, "status")) ||
                        (in_prop && (!strcmp(lname, "getcontentlength") ||
                                     !strcmp(lname, "getetag") ||
                                     !strcmp(lname, "getlastmodified"))))) {
                text_capture_start = te;
                snprintf(text_capture_tag, sizeof(text_capture_tag), "%s", lname);
            }
        } else {
            if (!strcmp(lname, "resourcetype")) {
                in_resourcetype = false;
            } else if (!strcmp(lname, "prop")) {
                in_prop = false;
            } else if (!strcmp(lname, "propstat") && in_propstat) {
                bool ok = !ps_status[0] || strstr(ps_status, " 200 ") != NULL ||
                          (strlen(ps_status) >= 4 && !strcmp(ps_status + strlen(ps_status) - 4, " 200"));
                if (!has_propstat || (ok && !chosen_ok)) {
                    has_propstat = true;
                    chosen_ok = ok;
                    chosen_dir = ps_dir;
                    chosen_size = ps_size;
                    snprintf(chosen_etag, sizeof(chosen_etag), "%s", ps_etag);
                    snprintf(chosen_lm, sizeof(chosen_lm), "%s", ps_lm);
                }
                in_propstat = false;
            } else if (!strcmp(lname, "response") && in_response) {
                if (href_raw[0] && has_propstat) {
                    response_count++;
                    char decoded[WEBDAV_URL_BUF];
                    decode_href_path(href_raw, decoded, sizeof(decoded));
                    if (strcmp(decoded, req_decoded) == 0) {
                        matched_collection = true;
                    } else {
                        const char *child = NULL;
                        if (req_len == 1 && req_decoded[0] == '/') {
                            if (decoded[0] == '/' && decoded[1] && !strchr(decoded + 1, '/'))
                                child = decoded + 1;
                        } else if (!strncmp(decoded, req_decoded, req_len) &&
                                   decoded[req_len] == '/' &&
                                   decoded[req_len + 1] &&
                                   !strchr(decoded + req_len + 1, '/')) {
                            child = decoded + req_len + 1;
                        }
                        if (child && is_safe_segment(child)) {
                            matched_collection = true;
                            HubWebDavEntry e;
                            memset(&e, 0, sizeof(e));
                            int n = parent_rel_path && *parent_rel_path
                                ? snprintf(e.rel_path, sizeof(e.rel_path), "%s/%s", parent_rel_path, child)
                                : snprintf(e.rel_path, sizeof(e.rel_path), "%s", child);
                            if (n < 0 || (size_t)n >= sizeof(e.rel_path) ||
                                (size_t)snprintf(e.name, sizeof(e.name), "%s", child) >= sizeof(e.name)) {
                                free(seen);
                                hub_webdav_entry_list_free(out);
                                return false;
                            }
                            size_t hlen = strlen(href_raw);
                            e.is_dir = chosen_dir || (hlen > 0 && href_raw[hlen - 1] == '/');
                            e.size = chosen_size;
                            snprintf(e.etag, sizeof(e.etag), "%s", chosen_etag);
                            snprintf(e.last_modified, sizeof(e.last_modified), "%s", chosen_lm);
                            if (!entry_list_push(out, &e, &seen)) {
                                free(seen);
                                hub_webdav_entry_list_free(out);
                                return false;
                            }
                        }
                    }
                }
                in_response = false;
            }
        }
        cur = te;
    }
    free(seen);
    if (out_matched)
        *out_matched = (response_count == 0 || matched_collection);
    return true;
}

bool hub_webdav_parse_propfind(const char *xml, size_t xml_len,
                               const char *requested_encoded_path,
                               const char *parent_rel_path,
                               HubWebDavEntryList *out)
{
    return parse_propfind_internal(xml, xml_len, requested_encoded_path, parent_rel_path, out, NULL);
}

/* ---------------- libcurl WebDAV HTTP transport ---------------- */

static size_t write_membuf(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    MemBuf *b = userdata;
    size_t n = size * nmemb;
    if (is_stopped(b->stop))
        return 0;
    if (b->len + n > b->limit) {
        b->overflow = true;
        return 0;
    }
    if (b->len + n + 1 > b->cap) {
        size_t next = b->cap ? b->cap * 2 : 4096;
        while (next < b->len + n + 1)
            next *= 2;
        unsigned char *p = realloc(b->data, next);
        if (!p)
            return 0;
        b->data = p;
        b->cap = next;
    }
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    b->data[b->len] = '\0';
    return n;
}

static size_t header_callback(char *buf, size_t size, size_t nitems, void *userdata)
{
    RespHeaders *h = userdata;
    size_t n = size * nitems;
    if (n >= 5 && !strncasecmp(buf, "HTTP/", 5)) {
        /* libcurl can deliver several header blocks during authentication. */
        memset(h, 0, sizeof(*h));
    } else if (n >= 14 && !strncasecmp(buf, "content-range:", 14)) {
        h->content_range = true;
    } else if (n > 5 && !strncasecmp(buf, "etag:", 5)) {
        size_t len = n - 5;
        if (len >= sizeof(h->etag)) len = sizeof(h->etag) - 1;
        memcpy(h->etag, buf + 5, len);
        h->etag[len] = '\0';
        trim_inplace(h->etag);
    } else if (n > 14 && !strncasecmp(buf, "last-modified:", 14)) {
        size_t len = n - 14;
        if (len >= sizeof(h->last_modified)) len = sizeof(h->last_modified) - 1;
        memcpy(h->last_modified, buf + 14, len);
        h->last_modified[len] = '\0';
        trim_inplace(h->last_modified);
    } else if (n > 9 && !strncasecmp(buf, "location:", 9)) {
        size_t len = n - 9;
        if (len >= sizeof(h->location)) len = sizeof(h->location) - 1;
        memcpy(h->location, buf + 9, len);
        h->location[len] = '\0';
        trim_inplace(h->location);
    }
    return n;
}

typedef struct {
    char scheme[16];
    char host[256];
    int port;
} UrlOrigin;

static bool parse_url_origin(const char *url, UrlOrigin *out, const char **out_path)
{
    memset(out, 0, sizeof(*out));
    const char *sep = strstr(url, "://");
    if (!sep)
        return false;
    size_t slen = (size_t)(sep - url);
    if (slen == 0 || slen >= sizeof(out->scheme))
        return false;
    for (size_t i = 0; i < slen; ++i)
        out->scheme[i] = (char)tolower((unsigned char)url[i]);
    if (strcmp(out->scheme, "http") != 0 && strcmp(out->scheme, "https") != 0)
        return false;
    out->port = !strcmp(out->scheme, "https") ? 443 : 80;

    const char *auth = sep + 3;
    const char *path = strchr(auth, '/');
    const char *q = strchr(auth, '?');
    const char *h = strchr(auth, '#');
    const char *auth_end = auth + strlen(auth);
    if (path && path < auth_end) auth_end = path;
    if (q && q < auth_end) auth_end = q;
    if (h && h < auth_end) auth_end = h;
    if (auth_end <= auth)
        return false;

    /* Reject userinfo (@) in authority so redirected credentials can never be spoofed across origins */
    if (memchr(auth, '@', (size_t)(auth_end - auth)) != NULL)
        return false;

    const char *host_start = auth;
    const char *host_end = auth_end;
    if (*host_start == '[') {
        const char *rb = memchr(host_start, ']', (size_t)(auth_end - host_start));
        if (!rb)
            return false;
        host_end = rb + 1;
        if (rb + 1 < auth_end && rb[1] == ':')
            out->port = atoi(rb + 2);
    } else {
        const char *colon = memchr(host_start, ':', (size_t)(auth_end - host_start));
        if (colon) {
            host_end = colon;
            out->port = atoi(colon + 1);
        }
    }
    size_t hlen = (size_t)(host_end - host_start);
    if (hlen == 0 || hlen >= sizeof(out->host) || out->port <= 0 || out->port > 65535)
        return false;
    for (size_t i = 0; i < hlen; ++i)
        out->host[i] = (char)tolower((unsigned char)host_start[i]);
    if (out_path)
        *out_path = path ? path : "/";
    return true;
}

static bool resolve_same_origin_redirect(const char *current_url, const char *location,
                                         char next_url[WEBDAV_URL_BUF],
                                         char next_encoded_path[WEBDAV_URL_BUF])
{
    if (!location || !*location)
        return false;
    UrlOrigin cur_orig;
    const char *cur_path = NULL;
    if (!parse_url_origin(current_url, &cur_orig, &cur_path))
        return false;

#if LIBCURL_VERSION_NUM >= 0x073E00
    CURLU *u = curl_url();
    if (!u)
        return false;
    bool ok = false;
    if (curl_url_set(u, CURLUPART_URL, current_url, 0) == CURLUE_OK) {
        char *cur_scheme = NULL, *cur_host = NULL, *cur_port_str = NULL;
        bool cur_ok = curl_url_get(u, CURLUPART_SCHEME, &cur_scheme, 0) == CURLUE_OK && cur_scheme &&
                      curl_url_get(u, CURLUPART_HOST, &cur_host, 0) == CURLUE_OK && cur_host;
        int cur_port = (cur_ok && !strcasecmp(cur_scheme, "https")) ? 443 : 80;
        if (cur_ok && curl_url_get(u, CURLUPART_PORT, &cur_port_str, 0) == CURLUE_OK && cur_port_str && *cur_port_str)
            cur_port = atoi(cur_port_str);

        if (cur_ok && curl_url_set(u, CURLUPART_URL, location, 0) == CURLUE_OK) {
            char *user = NULL, *pass = NULL, *scheme = NULL, *host = NULL, *port_str = NULL, *path = NULL, *full = NULL;
            bool has_userinfo = (curl_url_get(u, CURLUPART_USER, &user, 0) == CURLUE_OK && user && *user) ||
                                (curl_url_get(u, CURLUPART_PASSWORD, &pass, 0) == CURLUE_OK && pass && *pass);
            if (!has_userinfo &&
                curl_url_get(u, CURLUPART_SCHEME, &scheme, 0) == CURLUE_OK && scheme &&
                curl_url_get(u, CURLUPART_HOST, &host, 0) == CURLUE_OK && host &&
                curl_url_get(u, CURLUPART_PATH, &path, 0) == CURLUE_OK && path &&
                curl_url_get(u, CURLUPART_URL, &full, 0) == CURLUE_OK && full) {
                int port = !strcasecmp(scheme, "https") ? 443 : 80;
                if (curl_url_get(u, CURLUPART_PORT, &port_str, 0) == CURLUE_OK && port_str && *port_str)
                    port = atoi(port_str);
                if (!strcasecmp(cur_scheme, scheme) &&
                    !strcasecmp(cur_host, host) &&
                    cur_port == port &&
                    (size_t)snprintf(next_url, WEBDAV_URL_BUF, "%s", full) < WEBDAV_URL_BUF &&
                    (size_t)snprintf(next_encoded_path, WEBDAV_URL_BUF, "%s", path) < WEBDAV_URL_BUF) {
                    ok = true;
                }
            }
            curl_free(user);
            curl_free(pass);
            curl_free(scheme);
            curl_free(host);
            curl_free(port_str);
            curl_free(path);
            curl_free(full);
        }
        curl_free(cur_scheme);
        curl_free(cur_host);
        curl_free(cur_port_str);
    }
    curl_url_cleanup(u);
    return ok;
#else
    const char *cur_origin_end = strstr(current_url, "://");
    cur_origin_end = strchr(cur_origin_end + 3, '/');
    size_t orig_len = cur_origin_end ? (size_t)(cur_origin_end - current_url) : strlen(current_url);
    char origin_prefix[HUB_WEBDAV_URL_SIZE];
    if (orig_len >= sizeof(origin_prefix))
        return false;
    memcpy(origin_prefix, current_url, orig_len);
    origin_prefix[orig_len] = '\0';

    if (strstr(location, "://")) {
        UrlOrigin target_orig;
        const char *target_path = NULL;
        if (!parse_url_origin(location, &target_orig, &target_path))
            return false;
        if (strcmp(cur_orig.scheme, target_orig.scheme) != 0 ||
            strcmp(cur_orig.host, target_orig.host) != 0 ||
            cur_orig.port != target_orig.port)
            return false;
        if ((size_t)snprintf(next_url, WEBDAV_URL_BUF, "%s", location) >= WEBDAV_URL_BUF)
            return false;
        size_t plen = strcspn(target_path, "?#");
        if (plen == 0) {
            strcpy(next_encoded_path, "/");
        } else {
            if (plen >= WEBDAV_URL_BUF) plen = WEBDAV_URL_BUF - 1;
            memcpy(next_encoded_path, target_path, plen);
            next_encoded_path[plen] = '\0';
        }
        return true;
    }
    if (location[0] == '/' && location[1] == '/')
        return false;
    if (location[0] == '?') {
        size_t cplen = strcspn(cur_path, "?#");
        char base_path[WEBDAV_URL_BUF];
        if (cplen >= sizeof(base_path)) cplen = sizeof(base_path) - 1;
        memcpy(base_path, cur_path, cplen);
        base_path[cplen] = '\0';
        if ((size_t)snprintf(next_url, WEBDAV_URL_BUF, "%s%s%s", origin_prefix, base_path, location) >= WEBDAV_URL_BUF)
            return false;
        snprintf(next_encoded_path, WEBDAV_URL_BUF, "%s", base_path);
        return true;
    }
    if (location[0] == '/') {
        if ((size_t)snprintf(next_url, WEBDAV_URL_BUF, "%s%s", origin_prefix, location) >= WEBDAV_URL_BUF)
            return false;
        size_t plen = strcspn(location, "?#");
        if (plen >= WEBDAV_URL_BUF) plen = WEBDAV_URL_BUF - 1;
        memcpy(next_encoded_path, location, plen);
        next_encoded_path[plen] = '\0';
        return true;
    }
    char base_dir[WEBDAV_URL_BUF];
    size_t cplen = strcspn(cur_path, "?#");
    if (cplen >= sizeof(base_dir)) cplen = sizeof(base_dir) - 1;
    memcpy(base_dir, cur_path, cplen);
    base_dir[cplen] = '\0';
    char *slash = strrchr(base_dir, '/');
    if (slash)
        slash[1] = '\0';
    else
        strcpy(base_dir, "/");
    char combined[WEBDAV_URL_BUF];
    if ((size_t)snprintf(combined, sizeof(combined), "%s%s", base_dir, location) >= sizeof(combined))
        return false;
    if ((size_t)snprintf(next_url, WEBDAV_URL_BUF, "%s%s", origin_prefix, combined) >= WEBDAV_URL_BUF)
        return false;
    size_t plen = strcspn(combined, "?#");
    if (plen >= WEBDAV_URL_BUF) plen = WEBDAV_URL_BUF - 1;
    memcpy(next_encoded_path, combined, plen);
    next_encoded_path[plen] = '\0';
    return true;
#endif
}

static bool is_strong_etag(const char *etag)
{
    if (!etag || !*etag)
        return false;
    size_t len = strlen(etag);
    if (len < 2)
        return false;
    if ((etag[0] == 'W' || etag[0] == 'w') && etag[1] == '/')
        return false;
    return etag[0] == '"' && etag[len - 1] == '"';
}

static int xfer_progress(void *userdata, curl_off_t dlt, curl_off_t dln, curl_off_t ult, curl_off_t uln)
{
    (void)dlt; (void)dln; (void)ult; (void)uln;
    const atomic_bool *stop = userdata;
    return is_stopped(stop) ? 1 : 0;
}

static bool build_full_url(const HubWebDavConfig *cfg, const char *rel_path, bool trailing_slash,
                           char full_url[WEBDAV_URL_BUF], char encoded_path[WEBDAV_URL_BUF])
{
    char norm_url[HUB_WEBDAV_URL_SIZE];
    if (!hub_webdav_normalize_url(cfg->server_url, norm_url) || !norm_url[0])
        return false;

    const char *scheme_end = strstr(norm_url, "://");
    if (!scheme_end)
        return false;
    const char *host_start = scheme_end + 3;
    const char *path_start = strchr(host_start, '/');

    char origin[HUB_WEBDAV_URL_SIZE];
    char base_path_decoded[WEBDAV_URL_BUF];
    if (path_start) {
        size_t olen = (size_t)(path_start - norm_url);
        if (olen >= sizeof(origin))
            return false;
        memcpy(origin, norm_url, olen);
        origin[olen] = '\0';
        decode_href_path(path_start, base_path_decoded, sizeof(base_path_decoded));
    } else {
        snprintf(origin, sizeof(origin), "%s", norm_url);
        strcpy(base_path_decoded, "/");
    }

    size_t pos = 0;
    encoded_path[0] = '\0';
    char *saveptr = NULL;
    char tmp[WEBDAV_URL_BUF];
    snprintf(tmp, sizeof(tmp), "%s", base_path_decoded);
    for (char *tok = strtok_r(tmp, "/", &saveptr); tok; tok = strtok_r(NULL, "/", &saveptr)) {
        if (!*tok)
            continue;
        if (pos + 1 >= WEBDAV_URL_BUF)
            return false;
        encoded_path[pos++] = '/';
        if (!append_percent_encoded_segment(encoded_path, WEBDAV_URL_BUF, &pos, tok))
            return false;
    }

    if (rel_path && *rel_path) {
        snprintf(tmp, sizeof(tmp), "%s", rel_path);
        for (char *p = tmp; *p; ++p) {
            if (*p == '\\')
                *p = '/';
        }
        saveptr = NULL;
        for (char *tok = strtok_r(tmp, "/", &saveptr); tok; tok = strtok_r(NULL, "/", &saveptr)) {
            if (!*tok || !strcmp(tok, ".") || !strcmp(tok, ".."))
                continue;
            if (pos + 1 >= WEBDAV_URL_BUF)
                return false;
            encoded_path[pos++] = '/';
            if (!append_percent_encoded_segment(encoded_path, WEBDAV_URL_BUF, &pos, tok))
                return false;
        }
    }

    if (pos == 0) {
        encoded_path[pos++] = '/';
        encoded_path[pos] = '\0';
    } else if (trailing_slash && encoded_path[pos - 1] != '/') {
        if (pos + 1 >= WEBDAV_URL_BUF)
            return false;
        encoded_path[pos++] = '/';
        encoded_path[pos] = '\0';
    }

    return (size_t)snprintf(full_url, WEBDAV_URL_BUF, "%s%s", origin, encoded_path) < WEBDAV_URL_BUF;
}

typedef struct {
    CURL *curl;
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
    AliceSyncSession *transport;
#endif
} WebDavSession;

static void webdav_session_close(WebDavSession *sess)
{
    if (!sess)
        return;
    if (sess->curl) {
        curl_easy_cleanup(sess->curl);
        sess->curl = NULL;
    }
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
    if (sess->transport) {
        alice_sync_session_close(sess->transport);
        sess->transport = NULL;
    }
#endif
}

#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
static bool transport_cancel_cb(void *ctx)
{
    return is_stopped((const atomic_bool *)ctx);
}

static void fill_transport_endpoint(const HubWebDavConfig *cfg, AliceSyncEndpoint *ep)
{
    memset(ep, 0, sizeof(*ep));
    ep->protocol = (AliceSyncProtocol)cfg->protocol;
    snprintf(ep->server_url, sizeof(ep->server_url), "%s", cfg->server_url);
    snprintf(ep->username, sizeof(ep->username), "%s", cfg->username);
    snprintf(ep->password, sizeof(ep->password), "%s", cfg->password);
    snprintf(ep->remote_path, sizeof(ep->remote_path), "%s", cfg->remote_path);
    snprintf(ep->smb_domain, sizeof(ep->smb_domain), "%s", cfg->smb_domain);
    snprintf(ep->ssh_private_key, sizeof(ep->ssh_private_key), "%s", cfg->ssh_private_key);
    ep->tls_insecure = cfg->tls_insecure;
    ep->timeout_ms = 20000;
}

static AliceSyncSession *ensure_transport_session(WebDavSession *sess,
                                                  const HubWebDavConfig *cfg,
                                                  const atomic_bool *stop,
                                                  char error[160])
{
    if (!sess)
        return NULL;
    if (sess->transport)
        return sess->transport;
    AliceSyncEndpoint ep;
    fill_transport_endpoint(cfg, &ep);
    char terr[ALICE_SYNC_ERR_SIZE] = {0};
    sess->transport = alice_sync_session_open(&ep, transport_cancel_cb, (void *)stop, terr, sizeof(terr));
    memset(ep.password, 0, sizeof(ep.password));
    memset(ep.ssh_private_key, 0, sizeof(ep.ssh_private_key));
    if (!sess->transport) {
        set_error(error, terr[0] ? terr : "Failed to connect to sync server");
        return NULL;
    }
    return sess->transport;
}
#endif

static bool webdav_request_ex(WebDavSession *sess,
                              const HubWebDavConfig *cfg,
                              const char *method,
                              const char *rel_path,
                              bool trailing_slash,
                              const char *depth_header,
                              const char *content_type,
                              const char *extra_header,
                              const void *req_body,
                              size_t req_len,
                              size_t max_resp_bytes,
                              const atomic_bool *stop,
                              long *out_http_code,
                              MemBuf *out_body,
                              RespHeaders *out_headers,
                              char out_encoded_path[WEBDAV_URL_BUF],
                              char error[160])
{
    if (out_http_code) *out_http_code = 0;
    if (out_headers) memset(out_headers, 0, sizeof(*out_headers));
    if (out_body) {
        memset(out_body, 0, sizeof(*out_body));
        out_body->limit = max_resp_bytes;
        out_body->stop = stop;
    }
    if (is_stopped(stop)) {
        set_error(error, "Sync cancelled");
        return false;
    }

    char current_url[WEBDAV_URL_BUF];
    char current_enc_path[WEBDAV_URL_BUF];
    if (!build_full_url(cfg, rel_path, trailing_slash, current_url, current_enc_path)) {
        set_error(error, "Invalid WebDAV URL");
        return false;
    }

    for (int hop = 0; hop <= 3; ++hop) {
        if (is_stopped(stop)) {
            set_error(error, "Sync cancelled");
            return false;
        }
        CURL *curl = NULL;
        bool owns_curl = false;
        if (sess) {
            if (!sess->curl)
                sess->curl = curl_easy_init();
            else
                curl_easy_reset(sess->curl);
            curl = sess->curl;
        } else {
            curl = curl_easy_init();
            owns_curl = true;
        }
        if (!curl) {
            set_error(error, "Could not initialize HTTP client");
            return false;
        }

        struct curl_slist *hdrs = NULL;
        if (depth_header) {
            char line[64];
            snprintf(line, sizeof(line), "Depth: %s", depth_header);
            hdrs = curl_slist_append(hdrs, line);
        }
        if (content_type) {
            char line[128];
            snprintf(line, sizeof(line), "Content-Type: %s", content_type);
            hdrs = curl_slist_append(hdrs, line);
        }
        if (extra_header && *extra_header) {
            hdrs = curl_slist_append(hdrs, extra_header);
        }
        /* Disable Expect: 100-continue which stalls some WebDAV servers on PUT */
        hdrs = curl_slist_append(hdrs, "Expect:");

        curl_easy_setopt(curl, CURLOPT_URL, current_url);
        curl_easy_setopt(curl, CURLOPT_USERAGENT, "AliceHub-WebDAV/1.0");
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
#ifdef ALICEHUB_VITA
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 20L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
#else
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
#endif
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        /* Handle redirects manually so cross-origin redirects never receive upload payloads */
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
#else
        curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
        hub_curl_apply_ca(curl);

        if (cfg->username[0] || cfg->password[0]) {
            curl_easy_setopt(curl, CURLOPT_HTTPAUTH, (long)(CURLAUTH_BASIC | CURLAUTH_DIGEST));
            curl_easy_setopt(curl, CURLOPT_USERNAME, cfg->username);
            curl_easy_setopt(curl, CURLOPT_PASSWORD, cfg->password);
        }

        if (req_body && req_len > 0) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req_body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)req_len);
        } else if (!strcmp(method, "PUT")) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "");
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)0);
        }

        MemBuf body_buf = {.limit = out_body ? max_resp_bytes : 65536, .stop = stop};
        RespHeaders rh = {0};
        char errbuf[CURL_ERROR_SIZE] = {0};
        curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errbuf);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_membuf);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body_buf);
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_callback);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &rh);
        if (stop) {
            curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
            curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, xfer_progress);
            curl_easy_setopt(curl, CURLOPT_XFERINFODATA, (void *)stop);
        }

        CURLcode rc = curl_easy_perform(curl);
        long code = 0;
        if (rc == CURLE_OK)
            curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        curl_slist_free_all(hdrs);
        if (owns_curl)
            curl_easy_cleanup(curl);
        else
            curl_easy_reset(curl);

        if (rc != CURLE_OK) {
            free(body_buf.data);
            if (is_stopped(stop))
                set_error(error, "Sync cancelled");
            else if (body_buf.overflow)
                set_error(error, "Remote file exceeds 64 MB limit");
            else if (errbuf[0]) {
                char msg[512];
                snprintf(msg, sizeof(msg), "%.160s (%.320s)", curl_easy_strerror(rc), errbuf);
                set_error(error, msg);
            } else
                set_error(error, curl_easy_strerror(rc));
            return false;
        }

        if ((code == 301 || code == 302 || code == 307 || code == 308) && rh.location[0] && hop < 3) {
            char next_url[WEBDAV_URL_BUF];
            char next_enc[WEBDAV_URL_BUF];
            if (resolve_same_origin_redirect(current_url, rh.location, next_url, next_enc)) {
                free(body_buf.data);
                snprintf(current_url, sizeof(current_url), "%s", next_url);
                snprintf(current_enc_path, sizeof(current_enc_path), "%s", next_enc);
                continue;
            }
        }

        if (out_encoded_path)
            snprintf(out_encoded_path, WEBDAV_URL_BUF, "%s", current_enc_path);
        if (out_headers)
            *out_headers = rh;
        if (out_body) {
            *out_body = body_buf;
        } else {
            free(body_buf.data);
        }
        if (out_http_code)
            *out_http_code = code;
        return true;
    }

    set_error(error, "Too many WebDAV redirects");
    return false;
}

static bool webdav_request(WebDavSession *sess,
                           const HubWebDavConfig *cfg,
                           const char *method,
                           const char *rel_path,
                           bool trailing_slash,
                           const char *depth_header,
                           const char *content_type,
                           const void *req_body,
                           size_t req_len,
                           size_t max_resp_bytes,
                           const atomic_bool *stop,
                           long *out_http_code,
                           MemBuf *out_body,
                           RespHeaders *out_headers,
                           char out_encoded_path[WEBDAV_URL_BUF],
                           char error[160])
{
    return webdav_request_ex(sess, cfg, method, rel_path, trailing_slash, depth_header, content_type,
                             NULL, req_body, req_len, max_resp_bytes, stop,
                             out_http_code, out_body, out_headers, out_encoded_path, error);
}

/* A partial response must never be published or cached under the listing's ETag. */
static bool download_save(WebDavSession *sess, const HubWebDavConfig *cfg, const char *remote_file,
                          const HubWebDavEntry *listed, const atomic_bool *stop,
                          MemBuf *body, char error[160])
{
    if (cfg->protocol != HUB_SYNC_WEBDAV) {
        memset(body, 0, sizeof(*body));
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
        AliceSyncSession *ts = ensure_transport_session(sess, cfg, stop, error);
        if (!ts)
            return false;
        unsigned char *raw = NULL;
        size_t raw_len = 0;
        char terr[ALICE_SYNC_ERR_SIZE] = {0};
        AliceSyncResult rc = alice_sync_download(ts, remote_file, WEBDAV_MAX_FILE_BYTES,
                                                 &raw, &raw_len,
                                                 transport_cancel_cb, (void *)stop,
                                                 terr, sizeof(terr));
        if (rc != ALICE_SYNC_OK) {
            set_error(error, terr[0] ? terr : "Remote download failed");
            return false;
        }
        if (listed && listed->size >= 0 && listed->size != (int64_t)raw_len) {
            alice_sync_free(raw);
            set_error(error, "Incomplete remote download or file size changed");
            return false;
        }
        body->data = raw;
        body->len = raw_len;
        body->cap = raw_len + 1;
        return true;
#else
        set_error(error, "Selected sync protocol is not enabled in this build");
        return false;
#endif
    }
    long code = 0;
    RespHeaders headers;
    if (!webdav_request(sess, cfg, "GET", remote_file, false, NULL, NULL, NULL, 0,
                        WEBDAV_MAX_FILE_BYTES, stop, &code, body, &headers, NULL, error))
        return false;
    if (code != 200) {
        snprintf(error, 160, "GET failed (HTTP %ld)", code);
    } else if (headers.content_range || (listed->size >= 0 && listed->size != (int64_t)body->len)) {
        set_error(error, "Incomplete WebDAV download or file size changed");
    } else if (is_strong_etag(listed->etag) && is_strong_etag(headers.etag) &&
               strcmp(listed->etag, headers.etag)) {
        set_error(error, "Remote save changed during download");
    } else {
        return true;
    }
    free(body->data);
    return false;
}

static bool webdav_ensure_dir(WebDavSession *sess, const HubWebDavConfig *cfg, const char *rel_dir,
                              const atomic_bool *stop, char error[160])
{
    if (!rel_dir || !*rel_dir)
        return true;
    if (cfg->protocol != HUB_SYNC_WEBDAV) {
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
        AliceSyncSession *ts = ensure_transport_session(sess, cfg, stop, error);
        if (!ts)
            return false;
        char terr[ALICE_SYNC_ERR_SIZE] = {0};
        AliceSyncResult rc = alice_sync_ensure_dir(ts, rel_dir,
                                                   transport_cancel_cb, (void *)stop,
                                                   terr, sizeof(terr));
        if (rc != ALICE_SYNC_OK) {
            set_error(error, terr[0] ? terr : "Could not create remote directory");
            return false;
        }
        return true;
#else
        set_error(error, "Selected sync protocol is not enabled in this build");
        return false;
#endif
    }
    char copy[WEBDAV_PATH_BUF];
    if ((size_t)snprintf(copy, sizeof(copy), "%s", rel_dir) >= sizeof(copy)) {
        set_error(error, "Remote path too long");
        return false;
    }
    char built[WEBDAV_PATH_BUF] = {0};
    char *saveptr = NULL;
    for (char *tok = strtok_r(copy, "/", &saveptr); tok; tok = strtok_r(NULL, "/", &saveptr)) {
        if (!is_safe_segment(tok))
            continue;
        size_t blen = strlen(built);
        int n = snprintf(built + blen, sizeof(built) - blen, "%s%s", blen ? "/" : "", tok);
        if (n < 0 || (size_t)n >= sizeof(built) - blen) {
            set_error(error, "Remote path too long");
            return false;
        }
        long code = 0;
        if (!webdav_request(sess, cfg, "MKCOL", built, true, NULL, NULL, NULL, 0,
                            65536, stop, &code, NULL, NULL, NULL, error))
            return false;
        if (code == 200 || code == 201 || code == 204 || code == 301 || code == 405)
            continue;
        if (code == 401 || code == 403) {
            snprintf(error, 160, "Authentication failed (HTTP %ld)", code);
            return false;
        }
        /* Fallback probe for servers that return 400/409 when directory already exists */
        long probe_code = 0;
        if (!webdav_request(sess, cfg, "PROPFIND", built, true, "0", "application/xml; charset=utf-8",
                            PROPFIND_BODY, sizeof(PROPFIND_BODY) - 1,
                            WEBDAV_MAX_PROPFIND_BYTES, stop, &probe_code, NULL, NULL, NULL, error))
            return false;
        if (probe_code == 207 || (probe_code >= 200 && probe_code < 300))
            continue;
        snprintf(error, 160, "MKCOL failed (HTTP %ld)", code);
        return false;
    }
    return true;
}

static bool webdav_list_dir(WebDavSession *sess, const HubWebDavConfig *cfg, const char *rel_dir,
                            const char *parent_rel, const atomic_bool *stop,
                            HubWebDavEntryList *out, bool *found, char error[160])
{
    memset(out, 0, sizeof(*out));
    *found = false;
    if (cfg->protocol != HUB_SYNC_WEBDAV) {
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
        AliceSyncSession *ts = ensure_transport_session(sess, cfg, stop, error);
        if (!ts)
            return false;
        AliceSyncEntryList list = {0};
        char terr[ALICE_SYNC_ERR_SIZE] = {0};
        AliceSyncResult rc = alice_sync_list_dir(ts, rel_dir, parent_rel, &list,
                                                 transport_cancel_cb, (void *)stop,
                                                 terr, sizeof(terr));
        if (rc == ALICE_SYNC_ERR_NOT_FOUND) {
            alice_sync_entry_list_free(&list);
            *found = false;
            return true;
        }
        if (rc != ALICE_SYNC_OK) {
            alice_sync_entry_list_free(&list);
            set_error(error, terr[0] ? terr : "Failed to list remote directory");
            return false;
        }
        PathSlot *seen = NULL;
        for (size_t i = 0; i < list.count; ++i) {
            const AliceSyncEntry *src = &list.items[i];
            HubWebDavEntry dst;
            memset(&dst, 0, sizeof(dst));
            snprintf(dst.name, sizeof(dst.name), "%s", src->name);
            snprintf(dst.rel_path, sizeof(dst.rel_path), "%s", src->rel_path);
            dst.is_dir = src->is_dir;
            dst.size = src->size;
            snprintf(dst.etag, sizeof(dst.etag), "%s", src->meta_tag);
            if (!entry_list_push(out, &dst, &seen)) {
                free(seen);
                alice_sync_entry_list_free(&list);
                hub_webdav_entry_list_free(out);
                set_error(error, "Out of memory");
                return false;
            }
        }
        free(seen);
        alice_sync_entry_list_free(&list);
        *found = true;
        return true;
#else
        set_error(error, "Selected sync protocol is not enabled in this build");
        return false;
#endif
    }
    long code = 0;
    MemBuf body;
    char enc_path[WEBDAV_URL_BUF];
    if (!webdav_request(sess, cfg, "PROPFIND", rel_dir, true, "1", "application/xml; charset=utf-8",
                        PROPFIND_BODY, sizeof(PROPFIND_BODY) - 1,
                        WEBDAV_MAX_PROPFIND_BYTES, stop, &code, &body, NULL, enc_path, error))
        return false;
    if (code == 404) {
        free(body.data);
        *found = false;
        return true;
    }
    if (code == 401 || code == 403) {
        free(body.data);
        snprintf(error, 160, "Authentication failed (HTTP %ld)", code);
        return false;
    }
    if (code != 207 && (code < 200 || code >= 300)) {
        free(body.data);
        snprintf(error, 160, "PROPFIND failed (HTTP %ld)", code);
        return false;
    }
    bool matched = false;
    bool ok = parse_propfind_internal((const char *)body.data, body.len, enc_path, parent_rel, out, &matched);
    free(body.data);
    if (!ok) {
        set_error(error, "Cannot parse WebDAV listing or path is too long");
        return false;
    }
    if (!matched) {
        hub_webdav_entry_list_free(out);
        set_error(error, "WebDAV listing path mismatch");
        return false;
    }
    *found = true;
    return true;
}

bool hub_webdav_test_connection(const HubWebDavConfig *cfg,
                                const atomic_bool *stop,
                                char error[160])
{
    set_error(error, "");
    if (!hub_webdav_config_is_configured(cfg)) {
        set_error(error, "Sync server address is empty");
        return false;
    }
    if (cfg->protocol != HUB_SYNC_WEBDAV) {
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
        if (!hub_socket_acquire()) {
            set_error(error, "Network is unavailable");
            return false;
        }
        AliceSyncEndpoint ep;
        fill_transport_endpoint(cfg, &ep);
        char terr[ALICE_SYNC_ERR_SIZE] = {0};
        AliceSyncResult rc = alice_sync_test(&ep, transport_cancel_cb, (void *)stop, terr, sizeof(terr));
        memset(ep.password, 0, sizeof(ep.password));
        memset(ep.ssh_private_key, 0, sizeof(ep.ssh_private_key));
        hub_socket_release();
        if (rc != ALICE_SYNC_OK) {
            set_error(error, terr[0] ? terr : "Connection test failed");
            return false;
        }
        return true;
#else
        set_error(error, "Selected sync protocol is not enabled in this build");
        return false;
#endif
    }
    if (!hub_socket_acquire()) {
        set_error(error, "Network is unavailable");
        return false;
    }
    WebDavSession sess = {0};
    bool ok = false;
    long code = 0;
    if (!webdav_request(&sess, cfg, "PROPFIND", "", true, "0", "application/xml; charset=utf-8",
                        PROPFIND_BODY, sizeof(PROPFIND_BODY) - 1,
                        WEBDAV_MAX_PROPFIND_BYTES, stop, &code, NULL, NULL, NULL, error))
        goto done;
    if (code == 401 || code == 403) {
        snprintf(error, 160, "Authentication failed (HTTP %ld)", code);
        goto done;
    }
    if (code != 207 && (code < 200 || code >= 300)) {
        long opt_code = 0;
        if (!webdav_request(&sess, cfg, "OPTIONS", "", true, NULL, NULL, NULL, 0,
                            65536, stop, &opt_code, NULL, NULL, NULL, error))
            goto done;
        if (opt_code == 401 || opt_code == 403) {
            snprintf(error, 160, "Authentication failed (HTTP %ld)", opt_code);
            goto done;
        }
        if (opt_code < 200 || opt_code >= 300) {
            snprintf(error, 160, "Server returned HTTP %ld", code);
            goto done;
        }
    }
    char norm_remote[HUB_WEBDAV_PATH_SIZE];
    if (!hub_webdav_normalize_remote_path(cfg->remote_path, norm_remote)) {
        set_error(error, "Invalid remote path");
        goto done;
    }
    const char *rel_remote = norm_remote[0] == '/' ? norm_remote + 1 : norm_remote;
    if (*rel_remote && !webdav_ensure_dir(&sess, cfg, rel_remote, stop, error))
        goto done;
    ok = true;
done:
    webdav_session_close(&sess);
    hub_socket_release();
    return ok;
}

/* ---------------- Local & Remote recursive scans (Switch fsdev safe!) ---------------- */

static void str_list_free(StrList *l)
{
    for (size_t i = 0; i < l->count; ++i)
        free(l->items[i]);
    free(l->items);
    memset(l, 0, sizeof(*l));
}

static bool str_list_append(StrList *l, const char *s)
{
    if (l->count == l->capacity) {
        size_t n = l->capacity ? l->capacity * 2 : 16;
        char **next = realloc(l->items, n * sizeof(*next));
        if (!next)
            return false;
        l->items = next;
        l->capacity = n;
    }
    char *dup = strdup(s);
    if (!dup)
        return false;
    l->items[l->count++] = dup;
    return true;
}

static bool str_list_add_unique(StrList *l, const char *s)
{
    for (size_t i = 0; i < l->count; ++i) {
        if (!strcmp(l->items[i], s))
            return true;
    }
    return str_list_append(l, s);
}

static void local_list_free(LocalFileList *list)
{
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static bool scan_local_recursive(const char *dir, const char *prefix, unsigned depth, LocalFileList *out)
{
    if (depth > WEBDAV_MAX_SCAN_DEPTH)
        return true;
    DIR *dp = opendir(dir);
    if (!dp)
        return errno == ENOENT;

    /* Switch fsdev rule: collect names first, closedir() BEFORE recursing or statting subdirs */
    StrList names = {0};
    for (struct dirent *ent; (ent = readdir(dp));) {
        if (hub_webdav_should_ignore_name(ent->d_name) || !is_safe_segment(ent->d_name))
            continue;
        if (!str_list_append(&names, ent->d_name)) {
            closedir(dp);
            str_list_free(&names);
            return false;
        }
    }
    closedir(dp);

    for (size_t i = 0; i < names.count; ++i) {
        const char *name = names.items[i];
        char full[WEBDAV_PATH_BUF];
        char rel[512];
        if ((size_t)snprintf(full, sizeof(full), "%s/%s", dir, name) >= sizeof(full))
            continue;
        if (prefix && *prefix) {
            if ((size_t)snprintf(rel, sizeof(rel), "%s/%s", prefix, name) >= sizeof(rel))
                continue;
        } else {
            if ((size_t)snprintf(rel, sizeof(rel), "%s", name) >= sizeof(rel))
                continue;
        }
        struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
        if (stat(full, &st) != 0)
            continue;
#else
        if (lstat(full, &st) != 0)
            continue;
        if (S_ISLNK(st.st_mode))
            continue;
#endif
        if (S_ISDIR(st.st_mode)) {
            if (!scan_local_recursive(full, rel, depth + 1, out)) {
                str_list_free(&names);
                return false;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (out->count == out->capacity) {
                size_t n = out->capacity ? out->capacity * 2 : 16;
                LocalFileEntry *next = realloc(out->items, n * sizeof(*next));
                if (!next) {
                    str_list_free(&names);
                    return false;
                }
                out->items = next;
                out->capacity = n;
            }
            LocalFileEntry *e = &out->items[out->count++];
            snprintf(e->rel_path, sizeof(e->rel_path), "%s", rel);
            snprintf(e->full_path, sizeof(e->full_path), "%s", full);
        }
    }
    str_list_free(&names);
    return true;
}

static bool scan_remote_recursive(WebDavSession *sess,
                                  const HubWebDavConfig *cfg,
                                  const char *remote_dir,
                                  const char *rel_prefix,
                                  unsigned depth,
                                  const atomic_bool *stop,
                                  HubWebDavEntryList *out,
                                  char error[160])
{
    if (depth > WEBDAV_MAX_SCAN_DEPTH || is_stopped(stop))
        return true;
    HubWebDavEntryList children = {0};
    bool found = false;
    if (!webdav_list_dir(sess, cfg, remote_dir, rel_prefix, stop, &children, &found, error))
        return false;
    if (!found) {
        hub_webdav_entry_list_free(&children);
        return true;
    }
    for (size_t i = 0; i < children.count; ++i) {
        if (is_stopped(stop))
            break;
        const HubWebDavEntry *e = &children.items[i];
        if (!is_safe_segment(e->name) || hub_webdav_should_ignore_name(e->name))
            continue;
        if (e->is_dir) {
            char sub[WEBDAV_PATH_BUF];
            if ((size_t)snprintf(sub, sizeof(sub), "%s/%s", remote_dir, e->name) >= sizeof(sub))
                continue;
            if (!scan_remote_recursive(sess, cfg, sub, e->rel_path, depth + 1, stop, out, error)) {
                hub_webdav_entry_list_free(&children);
                return false;
            }
        } else {
            if (!entry_list_push(out, e, NULL)) {
                hub_webdav_entry_list_free(&children);
                set_error(error, "Out of memory");
                return false;
            }
        }
    }
    hub_webdav_entry_list_free(&children);
    return true;
}

/* ---------------- Per-game sync state persistence ---------------- */

static void sync_record_list_free(SyncRecordList *list)
{
    free(list->slots);
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static SyncRecord *sync_record_find(SyncRecordList *list, const char *rel_path)
{
    if (!list->slots)
        return NULL;
    const PathSlot *slot = path_slot(list->slots, list->capacity, rel_path);
    return slot->path ? &list->items[slot->index] : NULL;
}

static SyncRecord *sync_record_upsert(SyncRecordList *list, const char *rel_path)
{
    SyncRecord *existing = sync_record_find(list, rel_path);
    if (existing)
        return existing;
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 16;
        PathSlot *slots = calloc(2 * n, sizeof(*slots));
        if (!slots) {
            list->incomplete = true;
            return NULL;
        }
        SyncRecord *next = realloc(list->items, n * sizeof(*next));
        if (!next) {
            free(slots);
            list->incomplete = true;
            return NULL;
        }
        free(list->slots);
        list->slots = slots;
        list->items = next;
        list->capacity = n;
        for (size_t i = 0; i < list->count; ++i) {
            const char *path = next[i].rel_path;
            *path_slot(slots, n, path) = (PathSlot){path, i};
        }
    }
    SyncRecord *rec = &list->items[list->count];
    memset(rec, 0, sizeof(*rec));
    rec->size = -1;
    snprintf(rec->rel_path, sizeof(rec->rel_path), "%s", rel_path);
    *path_slot(list->slots, list->capacity, rec->rel_path) = (PathSlot){rec->rel_path, list->count};
    list->count++;
    return rec;
}

static void state_file_path(const char *root, const HubWebDavConfig *cfg,
                            const char *game_name, char out[WEBDAV_PATH_BUF])
{
    char norm_url[HUB_WEBDAV_URL_SIZE] = {0};
    char norm_path[HUB_WEBDAV_PATH_SIZE] = {0};
    (void)hub_sync_normalize_url(cfg->protocol, cfg->server_url, norm_url);
    (void)hub_webdav_normalize_remote_path(cfg->remote_path, norm_path);
    if (!norm_path[0])
        snprintf(norm_path, sizeof(norm_path), "%s", HUB_WEBDAV_DEFAULT_REMOTE_PATH);

    char key[1024];
    snprintf(key, sizeof(key), "%s|%s|%s", norm_url, cfg->username, norm_path);
    char srv_hash[65], game_hash[65];
    sha256_hex_bytes(key, strlen(key), srv_hash);
    sha256_hex_bytes(game_name, strlen(game_name), game_hash);
    srv_hash[16] = '\0';
    game_hash[24] = '\0';
    snprintf(out, WEBDAV_PATH_BUF, "%s/%s/%s/%s.json", root, WEBDAV_STATE_DIR, srv_hash, game_hash);
}

static void load_sync_state(const char *path, SyncRecordList *out)
{
    memset(out, 0, sizeof(*out));
    size_t len = 0;
    unsigned char *raw = read_file_all(path, &len);
    if (!raw)
        return;
    cJSON *json = cJSON_Parse((const char *)raw);
    (void)len;
    free(raw);
    if (!json)
        return;
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(json, "files");
    if (cJSON_IsObject(files)) {
        for (const cJSON *item = files->child; item; item = item->next) {
            if (!item->string || strlen(item->string) >= sizeof(out->items->rel_path) || !cJSON_IsObject(item))
                continue;
            SyncRecord *rec = sync_record_upsert(out, item->string);
            if (!rec)
                break;
            const cJSON *h = cJSON_GetObjectItemCaseSensitive(item, "hash");
            const cJSON *et = cJSON_GetObjectItemCaseSensitive(item, "etag");
            const cJSON *lm = cJSON_GetObjectItemCaseSensitive(item, "lastModified");
            const cJSON *sz = cJSON_GetObjectItemCaseSensitive(item, "size");
            const cJSON *cf = cJSON_GetObjectItemCaseSensitive(item, "conflict");
            const cJSON *cc = cJSON_GetObjectItemCaseSensitive(item, "conflictCopy");
            if (cJSON_IsString(h) && h->valuestring)
                snprintf(rec->hash, sizeof(rec->hash), "%s", h->valuestring);
            if (cJSON_IsString(et) && et->valuestring)
                snprintf(rec->etag, sizeof(rec->etag), "%s", et->valuestring);
            if (cJSON_IsString(lm) && lm->valuestring)
                snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", lm->valuestring);
            if (cJSON_IsNumber(sz))
                rec->size = (int64_t)sz->valuedouble;
            if (cJSON_IsArray(cf) && cJSON_GetArraySize(cf) == 2) {
                const cJSON *c0 = cJSON_GetArrayItem(cf, 0);
                const cJSON *c1 = cJSON_GetArrayItem(cf, 1);
                if (cJSON_IsString(c0) && cJSON_IsString(c1) && c0->valuestring && c1->valuestring) {
                    rec->has_conflict = true;
                    snprintf(rec->conflict_local, sizeof(rec->conflict_local), "%s", c0->valuestring);
                    snprintf(rec->conflict_remote, sizeof(rec->conflict_remote), "%s", c1->valuestring);
                    if (cJSON_IsString(cc) && cc->valuestring)
                        snprintf(rec->conflict_copy, sizeof(rec->conflict_copy), "%s", cc->valuestring);
                }
            }
        }
    }
    cJSON_Delete(json);
}

static bool save_sync_state(const char *path, const SyncRecordList *list)
{
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return false;
    cJSON *files = cJSON_AddObjectToObject(root, "files");
    if (!files)
        goto fail;

    /* Bundled cJSON walks the entire sibling chain on each append. Keep a
     * tail here and borrow keys from records until serialization finishes. */
    cJSON *tail = NULL;
    for (size_t i = 0; i < list->count; ++i) {
        const SyncRecord *rec = &list->items[i];
        cJSON *obj = cJSON_CreateObject();
        if (!obj)
            goto fail;
        obj->type |= cJSON_StringIsConst;
        obj->string = (char *)rec->rel_path;
        obj->prev = tail;
        if (tail)
            tail->next = obj;
        else
            files->child = obj;
        tail = obj;

        if (!cJSON_AddStringToObject(obj, "hash", rec->hash) ||
            (rec->etag[0] && !cJSON_AddStringToObject(obj, "etag", rec->etag)) ||
            (rec->last_modified[0] && !cJSON_AddStringToObject(obj, "lastModified", rec->last_modified)) ||
            (rec->size >= 0 && !cJSON_AddNumberToObject(obj, "size", (double)rec->size)))
            goto fail;
        if (rec->has_conflict) {
            const char *pair[] = {rec->conflict_local, rec->conflict_remote};
            cJSON *arr = cJSON_CreateStringArray(pair, 2);
            if (!arr)
                goto fail;
            cJSON_AddItemToObjectCS(obj, "conflict", arr);
            if (rec->conflict_copy[0] && !cJSON_AddStringToObject(obj, "conflictCopy", rec->conflict_copy))
                goto fail;
        }
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text)
        return false;
    bool ok = write_file_atomic(path, text, strlen(text), 0600, NULL);
    free(text);
    return ok;

fail:
    cJSON_Delete(root);
    return false;
}

static bool remote_meta_matches(const HubWebDavEntry *entry, const SyncRecord *rec)
{
    if (!rec || rec->has_conflict)
        return false;
    /* Older versions could cache a short GET under the full file's ETag. */
    if (entry->size >= 0 && rec->size >= 0 && entry->size != rec->size)
        return false;
    if (entry->etag[0] && rec->etag[0])
        return !strcmp(entry->etag, rec->etag);
    if (entry->last_modified[0] && rec->last_modified[0] && entry->size >= 0 && rec->size >= 0)
        return !strcmp(entry->last_modified, rec->last_modified) && entry->size == rec->size;
    return false;
}

static bool make_conflict_path(const char *local_dir, const char *rel_path,
                               char out_full[WEBDAV_PATH_BUF], char out_rel[512])
{
    time_t now = time(NULL);
    struct tm tm_buf;
    gmtime_r(&now, &tm_buf);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm_buf);

    const char *slash = strrchr(rel_path, '/');
    char parent[WEBDAV_PATH_BUF];
    char rel_parent[512] = "";
    const char *leaf = slash ? slash + 1 : rel_path;
    if (slash) {
        size_t plen = (size_t)(slash - rel_path);
        if (plen >= sizeof(parent) || plen >= sizeof(rel_parent))
            return false;
        memcpy(rel_parent, rel_path, plen);
        rel_parent[plen] = '\0';
        if ((size_t)snprintf(parent, sizeof(parent), "%s/%s", local_dir, rel_parent) >= sizeof(parent))
            return false;
    } else {
        if ((size_t)snprintf(parent, sizeof(parent), "%s", local_dir) >= sizeof(parent))
            return false;
    }

    const char *dot = strrchr(leaf, '.');
    char stem[256];
    const char *ext = "";
    if (dot && dot != leaf) {
        size_t slen = (size_t)(dot - leaf);
        if (slen >= sizeof(stem)) slen = sizeof(stem) - 1;
        memcpy(stem, leaf, slen);
        stem[slen] = '\0';
        ext = dot;
    } else {
        snprintf(stem, sizeof(stem), "%s", leaf);
    }

    for (int idx = 1; idx < 100; ++idx) {
        char cname[320];
        int cn;
        if (idx == 1)
            cn = snprintf(cname, sizeof(cname), "%s.conflict-%s%s", stem, stamp, ext);
        else
            cn = snprintf(cname, sizeof(cname), "%s.conflict-%s-%d%s", stem, stamp, idx, ext);
        if (cn < 0 || (size_t)cn >= sizeof(cname))
            return false;
        int n = snprintf(out_full, WEBDAV_PATH_BUF, "%s/%s", parent, cname);
        if (n < 0 || (size_t)n >= WEBDAV_PATH_BUF)
            return false;
        if (out_rel) {
            int rn = rel_parent[0]
                ? snprintf(out_rel, 512, "%s/%s", rel_parent, cname)
                : snprintf(out_rel, 512, "%s", cname);
            if (rn < 0 || (size_t)rn >= 512)
                return false;
        }
        struct stat st;
        if (stat(out_full, &st) != 0)
            return true;
    }
    return false;
}

static bool ensure_safe_local_target(const char *local_dir, const char *rel_path, char out_full[WEBDAV_PATH_BUF])
{
    out_full[0] = '\0';
    if (!local_dir || !*local_dir || !rel_path || !*rel_path)
        return false;

    /* Ensure local_dir itself exists and is not a symlink */
    char dir_copy[WEBDAV_PATH_BUF];
    if ((size_t)snprintf(dir_copy, sizeof(dir_copy), "%s", local_dir) >= sizeof(dir_copy))
        return false;
    for (char *p = dir_copy + 1; (p = strchr(p, '/')); ++p) {
        if (p[-1] == ':')
            continue;
        *p = '\0';
        if (mkdir(dir_copy, 0777) != 0 && errno != EEXIST)
            return false;
        *p = '/';
    }
    if (mkdir(dir_copy, 0777) != 0 && errno != EEXIST)
        return false;

#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
    struct stat base_st;
    if (lstat(local_dir, &base_st) != 0 || S_ISLNK(base_st.st_mode) || !S_ISDIR(base_st.st_mode))
        return false;
    char *base_real = realpath(local_dir, NULL);
    if (!base_real)
        return false;
    size_t base_real_len = strlen(base_real);
#endif

    char cur[WEBDAV_PATH_BUF];
    if ((size_t)snprintf(cur, sizeof(cur), "%s", local_dir) >= sizeof(cur)) {
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
        free(base_real);
#endif
        return false;
    }

    char rel_copy[512];
    if ((size_t)snprintf(rel_copy, sizeof(rel_copy), "%s", rel_path) >= sizeof(rel_copy)) {
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
        free(base_real);
#endif
        return false;
    }

    char *saveptr = NULL;
    char *tok = strtok_r(rel_copy, "/", &saveptr);
    if (!tok) {
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
        free(base_real);
#endif
        return false;
    }
    while (tok) {
        char *next = strtok_r(NULL, "/", &saveptr);
        if (!is_safe_segment(tok)) {
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
            free(base_real);
#endif
            return false;
        }
        size_t clen = strlen(cur);
        int n = snprintf(cur + clen, sizeof(cur) - clen, "/%s", tok);
        if (n < 0 || (size_t)n >= sizeof(cur) - clen) {
#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
            free(base_real);
#endif
            return false;
        }
        if (next) {
            /* Intermediate directory: reject symlink, create if missing, check containment */
            struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
            if (stat(cur, &st) == 0) {
                if (!S_ISDIR(st.st_mode))
                    return false;
            } else if (mkdir(cur, 0777) != 0 && errno != EEXIST) {
                return false;
            }
#else
            if (lstat(cur, &st) == 0) {
                if (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode)) {
                    free(base_real);
                    return false;
                }
            } else if (errno == ENOENT) {
                if (mkdir(cur, 0777) != 0 && errno != EEXIST) {
                    free(base_real);
                    return false;
                }
                if (lstat(cur, &st) != 0 || S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode)) {
                    free(base_real);
                    return false;
                }
            } else {
                free(base_real);
                return false;
            }
            char *sub_real = realpath(cur, NULL);
            if (!sub_real) {
                free(base_real);
                return false;
            }
            bool inside = !strncmp(sub_real, base_real, base_real_len) &&
                          (sub_real[base_real_len] == '/' || sub_real[base_real_len] == '\0');
            free(sub_real);
            if (!inside) {
                free(base_real);
                return false;
            }
#endif
        } else {
            /* Final target leaf: reject if symlink or directory */
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
            struct stat st;
            if (stat(cur, &st) == 0 && S_ISDIR(st.st_mode))
                return false;
#else
            struct stat st;
            if (lstat(cur, &st) == 0 && (S_ISLNK(st.st_mode) || S_ISDIR(st.st_mode))) {
                free(base_real);
                return false;
            }
#endif
        }
        tok = next;
    }

#if !defined(__SWITCH__) && !defined(ALICEHUB_VITA)
    free(base_real);
#endif
    snprintf(out_full, WEBDAV_PATH_BUF, "%s", cur);
    return true;
}

static bool backup_local_dir_fallback(const char *root, const char *game_name, const LocalFileList *locals)
{
    if (!locals || locals->count == 0)
        return true;
    time_t now = time(NULL);
    struct tm tm_buf;
    gmtime_r(&now, &tm_buf);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm_buf);

    for (size_t i = 0; i < locals->count; ++i) {
        size_t len = 0;
        unsigned char *bytes = read_file_all(locals->items[i].full_path, &len);
        if (!bytes)
            return false;
        char dst[WEBDAV_PATH_BUF];
        bool ok = (size_t)snprintf(dst, sizeof(dst), "%s/webdav_backups/%s/%s/%s",
                                   root, game_name, stamp, locals->items[i].rel_path) < sizeof(dst) &&
                  write_file_atomic(dst, bytes, len, 0, NULL);
        free(bytes);
        if (!ok)
            return false;
    }
    return true;
}

static bool preserve_conflict(const char *local_dir, const char *rel, const MemBuf *remote,
                              char out_rel[512], HubWebDavSummary *summary)
{
    char path[WEBDAV_PATH_BUF];
    if (out_rel)
        out_rel[0] = '\0';
    if (!ensure_safe_local_target(local_dir, rel, path) ||
        !make_conflict_path(local_dir, rel, path, out_rel) ||
        !write_file_atomic(path, remote->data, remote->len, 0, "")) {
        if (out_rel)
            out_rel[0] = '\0';
        set_error(summary->error, "Could not save WebDAV conflict copy");
        return false;
    }
    return true;
}

typedef struct {
    const char *rel;
    const LocalFileEntry *local;
    const HubWebDavEntry *remote;
} SyncPath;

static int compare_sync_paths(const void *a, const void *b)
{
    const SyncPath *left = a, *right = b;
    return strcmp(left->rel, right->rel);
}

/* Both scans have finished, so paths and entries stay valid throughout sync. */
static SyncPath *merge_sync_paths(const LocalFileList *locals, const HubWebDavEntryList *remotes,
                                  size_t *count)
{
    size_t n = locals->count + remotes->count;
    SyncPath *paths = calloc(n, sizeof(*paths));
    if (!paths)
        return NULL;
    for (size_t i = 0; i < locals->count; ++i)
        paths[i] = (SyncPath){locals->items[i].rel_path, &locals->items[i], NULL};
    for (size_t i = 0; i < remotes->count; ++i)
        paths[locals->count + i] = (SyncPath){remotes->items[i].rel_path, NULL, &remotes->items[i]};
    qsort(paths, n, sizeof(*paths), compare_sync_paths);
    size_t used = 0;
    for (size_t i = 0; i < n; ++i) {
        if (used && !strcmp(paths[used - 1].rel, paths[i].rel)) {
            SyncPath *prev = &paths[used - 1];
            if (!prev->local) prev->local = paths[i].local;
            if (!prev->remote) prev->remote = paths[i].remote;
        } else {
            paths[used++] = paths[i];
        }
    }
    *count = used;
    return paths;
}

/* The old listing is no longer authoritative after a failed conditional PUT. */
static bool refresh_remote_file(WebDavSession *sess, const HubWebDavConfig *cfg, const char *parent, const char *name,
                                const atomic_bool *stop, HubWebDavEntry *entry, char error[160])
{
    HubWebDavEntryList children = {0};
    bool found;
    if (!webdav_list_dir(sess, cfg, parent, "", stop, &children, &found, error))
        return false;
    for (size_t i = 0; i < children.count; ++i) {
        if (!children.items[i].is_dir && !strcmp(children.items[i].name, name)) {
            *entry = children.items[i];
            hub_webdav_entry_list_free(&children);
            return true;
        }
    }
    hub_webdav_entry_list_free(&children);
    set_error(error, "Remote save disappeared after a concurrent update");
    return false;
}

static bool upload_with_conflict_check(WebDavSession *sess,
                                       const HubWebDavConfig *cfg,
                                       const char *local_dir,
                                       const char *remote_file,
                                       const char *rel,
                                       const unsigned char *loc_bytes,
                                       size_t loc_len,
                                       const char loc_hash[65],
                                       const char *expected_etag,
                                       bool create_only,
                                       HubWebDavMode mode,
                                       StrList *ensured_dirs,
                                       SyncRecordList *records,
                                       SyncRecord *base,
                                       bool *state_dirty,
                                       const atomic_bool *stop,
                                       HubWebDavSummary *summary)
{
    char remote_parent[WEBDAV_PATH_BUF];
    const char *slash = strrchr(remote_file, '/');
    if (!slash || (size_t)(slash - remote_file) >= sizeof(remote_parent)) {
        set_error(summary->error, "Invalid remote file path");
        return false;
    }
    memcpy(remote_parent, remote_file, (size_t)(slash - remote_file));
    remote_parent[slash - remote_file] = '\0';
    bool already = false;
    for (size_t d = 0; d < ensured_dirs->count; ++d)
        if (!strcmp(ensured_dirs->items[d], remote_parent)) already = true;
    if (!already) {
        if (!webdav_ensure_dir(sess, cfg, remote_parent, stop, summary->error))
            return false;
        str_list_append(ensured_dirs, remote_parent);
    }

    long code = 0;
    RespHeaders rh = {0};
    if (cfg->protocol != HUB_SYNC_WEBDAV) {
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
        AliceSyncSession *ts = ensure_transport_session(sess, cfg, stop, summary->error);
        if (!ts)
            return false;
        AliceSyncEntry uploaded;
        memset(&uploaded, 0, sizeof(uploaded));
        char terr[ALICE_SYNC_ERR_SIZE] = {0};
        AliceSyncResult rc = alice_sync_upload(ts, remote_file, loc_bytes, loc_len,
                                               create_only ? NULL : expected_etag,
                                               create_only, &uploaded,
                                               transport_cancel_cb, (void *)stop,
                                               terr, sizeof(terr));
        if (rc == ALICE_SYNC_ERR_CONFLICT) {
            code = 412;
        } else if (rc != ALICE_SYNC_OK) {
            set_error(summary->error, terr[0] ? terr : "Remote upload failed");
            return false;
        } else {
            code = 200;
            snprintf(rh.etag, sizeof(rh.etag), "%s", uploaded.meta_tag);
        }
#else
        set_error(summary->error, "Selected sync protocol is not enabled in this build");
        return false;
#endif
    } else {
        char cond_hdr[256] = {0};
        if (create_only) {
            snprintf(cond_hdr, sizeof(cond_hdr), "If-None-Match: *");
        } else if (is_strong_etag(expected_etag)) {
            snprintf(cond_hdr, sizeof(cond_hdr), "If-Match: %.220s", expected_etag);
        }
        if (!webdav_request_ex(sess, cfg, "PUT", remote_file, false, NULL, "application/octet-stream",
                               cond_hdr[0] ? cond_hdr : NULL,
                               loc_bytes, loc_len, 65536, stop, &code, NULL, &rh, NULL, summary->error))
            return false;
    }

    if (code == 412) {
        HubWebDavEntry fresh;
        MemBuf rbuf;
        if (!refresh_remote_file(sess, cfg, remote_parent, slash + 1, stop, &fresh, summary->error) ||
            !download_save(sess, cfg, remote_file, &fresh, stop, &rbuf, summary->error))
            return false;
        char rem_hash[65];
        sha256_hex_bytes(rbuf.data, rbuf.len, rem_hash);
        if (!strcmp(rem_hash, loc_hash)) {
            SyncRecord *rec = sync_record_upsert(records, rel);
            if (rec) {
                snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
                snprintf(rec->etag, sizeof(rec->etag), "%s", fresh.etag);
                snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", fresh.last_modified);
                rec->size = (int64_t)rbuf.len;
                rec->has_conflict = false;
                rec->conflict_copy[0] = '\0';
                *state_dirty = true;
            }
            free(rbuf.data);
            return true;
        }
        if (mode == HUB_WEBDAV_TWO_WAY) {
            bool same_conflict = base && base->has_conflict &&
                                 !strcmp(base->conflict_local, loc_hash) &&
                                 !strcmp(base->conflict_remote, rem_hash);
            if (!same_conflict) {
                char copy_rel[512] = "";
                if (!preserve_conflict(local_dir, rel, &rbuf, copy_rel, summary)) {
                    free(rbuf.data);
                    return false;
                }
                SyncRecord *rec = sync_record_upsert(records, rel);
                if (rec) {
                    snprintf(rec->etag, sizeof(rec->etag), "%s", fresh.etag);
                    snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", fresh.last_modified);
                    rec->size = (int64_t)rbuf.len;
                    rec->has_conflict = true;
                    snprintf(rec->conflict_local, sizeof(rec->conflict_local), "%s", loc_hash);
                    snprintf(rec->conflict_remote, sizeof(rec->conflict_remote), "%s", rem_hash);
                    snprintf(rec->conflict_copy, sizeof(rec->conflict_copy), "%s", copy_rel);
                    *state_dirty = true;
                }
            }
        }
        free(rbuf.data);
        summary->conflicts++;
        return true;
    }

    if (code < 200 || code >= 300) {
        snprintf(summary->error, sizeof(summary->error), "PUT failed (HTTP %ld)", code);
        return false;
    }
    SyncRecord *rec = sync_record_upsert(records, rel);
    if (rec) {
        snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
        snprintf(rec->etag, sizeof(rec->etag), "%s", rh.etag);
        snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rh.last_modified);
        rec->size = (int64_t)loc_len;
        rec->has_conflict = false;
        rec->conflict_copy[0] = '\0';
        *state_dirty = true;
    }
    summary->pushed++;
    return true;
}

static bool sync_dir_locked(WebDavSession *sess,
                            const char *root,
                            const HubWebDavConfig *cfg,
                            const char *game_name,
                            const char *local_dir,
                            const HubGame *backup_game,
                            HubWebDavMode mode,
                            const atomic_bool *stop,
                            HubWebDavSummary *summary)
{
    if (!is_safe_segment(game_name) || is_stopped(stop))
        return true;

    char norm_remote[HUB_WEBDAV_PATH_SIZE];
    if (!hub_webdav_normalize_remote_path(cfg->remote_path, norm_remote)) {
        set_error(summary->error, "Invalid remote path");
        return false;
    }
    const char *rroot = norm_remote[0] == '/' ? norm_remote + 1 : norm_remote;
    char remote_game[WEBDAV_PATH_BUF];
    if (*rroot)
        snprintf(remote_game, sizeof(remote_game), "%s/%s", rroot, game_name);
    else
        snprintf(remote_game, sizeof(remote_game), "%s", game_name);

    LocalFileList locals = {0};
    HubWebDavEntryList remotes = {0};
    SyncRecordList records = {0};
    SyncPath *paths = NULL;
    size_t path_count = 0;
    StrList ensured_dirs = {0};
    char st_path[WEBDAV_PATH_BUF];
    bool state_dirty = false;
    bool ok = false;

    if (!scan_local_recursive(local_dir, "", 0, &locals)) {
        set_error(summary->error, "Could not scan local save directory");
        goto cleanup;
    }
    if (!scan_remote_recursive(sess, cfg, remote_game, "", 0, stop, &remotes, summary->error))
        goto cleanup;
    if (is_stopped(stop) || (locals.count == 0 && remotes.count == 0)) {
        ok = !is_stopped(stop);
        if (!ok) set_error(summary->error, "Sync cancelled");
        goto cleanup;
    }

    paths = merge_sync_paths(&locals, &remotes, &path_count);
    if (!paths)
        goto oom;

    state_file_path(root, cfg, game_name, st_path);
    load_sync_state(st_path, &records);
    if (records.incomplete)
        goto oom;

    bool backed_up = false;

    for (size_t i = 0; i < path_count; ++i) {
        if (is_stopped(stop)) {
            set_error(summary->error, "Sync cancelled");
            goto cleanup;
        }
        const char *rel = paths[i].rel;
        const LocalFileEntry *loc = paths[i].local;
        const HubWebDavEntry *rem = paths[i].remote;
        if (mode == HUB_WEBDAV_UPLOAD_ONLY && !loc)
            continue;

        char remote_file[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(remote_file, sizeof(remote_file), "%s/%s", remote_game, rel) >= sizeof(remote_file))
            continue;

        SyncRecord *base = sync_record_find(&records, rel);

        if (loc && rem) {
            bool rem_unchanged = remote_meta_matches(rem, base);
            if (rem_unchanged && base->hash[0] && local_save_matches(loc->full_path, base->hash))
                continue;

            size_t loc_len = 0;
            unsigned char *loc_bytes = read_file_all(loc->full_path, &loc_len);
            if (!loc_bytes) {
                summary->skipped++;
                continue;
            }
            char loc_hash[65];
            sha256_hex_bytes(loc_bytes, loc_len, loc_hash);
            bool loc_changed = (!base || strcmp(loc_hash, base->hash) != 0);

            if (!loc_changed && rem_unchanged) {
                free(loc_bytes);
                continue;
            }
            if (loc_changed && rem_unchanged) {
                bool up_ok = upload_with_conflict_check(
                    sess, cfg, local_dir, remote_file, rel, loc_bytes, loc_len, loc_hash,
                    rem->etag, false, mode, &ensured_dirs, &records, base, &state_dirty, stop, summary);
                free(loc_bytes);
                if (!up_ok)
                    goto cleanup;
                continue;
            }

            /* Download remote file to compare exact SHA-256 */
            MemBuf rbuf;
            if (!download_save(sess, cfg, remote_file, rem, stop, &rbuf, summary->error)) {
                free(loc_bytes);
                goto cleanup;
            }
            char rem_hash[65];
            sha256_hex_bytes(rbuf.data, rbuf.len, rem_hash);
            if (!strcmp(rem_hash, loc_hash)) {
                SyncRecord *rec = sync_record_upsert(&records, rel);
                if (rec) {
                    snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
                    snprintf(rec->etag, sizeof(rec->etag), "%s", rem->etag);
                    snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rem->last_modified);
                    rec->size = (int64_t)rbuf.len;
                    rec->has_conflict = false;
                    rec->conflict_copy[0] = '\0';
                    state_dirty = true;
                }
                free(loc_bytes);
                free(rbuf.data);
                continue;
            }

            bool rem_changed = (!base || strcmp(rem_hash, base->hash) != 0);
            if (loc_changed && rem_changed) {
                if (mode == HUB_WEBDAV_TWO_WAY) {
                    bool same_conflict = base && base->has_conflict &&
                                         !strcmp(base->conflict_local, loc_hash) &&
                                         !strcmp(base->conflict_remote, rem_hash);
                    if (!same_conflict) {
                        char copy_rel[512] = "";
                        if (!preserve_conflict(local_dir, rel, &rbuf, copy_rel, summary)) {
                            free(loc_bytes);
                            free(rbuf.data);
                            goto cleanup;
                        }
                        SyncRecord *rec = sync_record_upsert(&records, rel);
                        if (rec) {
                            snprintf(rec->etag, sizeof(rec->etag), "%s", rem->etag);
                            snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rem->last_modified);
                            rec->size = (int64_t)rbuf.len;
                            rec->has_conflict = true;
                            snprintf(rec->conflict_local, sizeof(rec->conflict_local), "%s", loc_hash);
                            snprintf(rec->conflict_remote, sizeof(rec->conflict_remote), "%s", rem_hash);
                            snprintf(rec->conflict_copy, sizeof(rec->conflict_copy), "%s", copy_rel);
                            state_dirty = true;
                        }
                    }
                }
                summary->conflicts++;
                free(loc_bytes);
                free(rbuf.data);
                continue;
            }

            if (rem_changed) {
                if (mode == HUB_WEBDAV_TWO_WAY) {
                    char safe_dst[WEBDAV_PATH_BUF];
                    if (!ensure_safe_local_target(local_dir, rel, safe_dst)) {
                        free(loc_bytes);
                        free(rbuf.data);
                        set_error(summary->error, "Unsafe local save path");
                        goto cleanup;
                    }
                    if (!backed_up) {
                        bool b_ok = false;
                        if (backup_game) {
                            HubSaveResult bres = {0};
                            b_ok = hub_save_run(root, backup_game, HUB_SAVE_BACKUP, stop, &bres);
                        } else {
                            b_ok = backup_local_dir_fallback(root, game_name, &locals);
                        }
                        if (!b_ok) {
                            free(loc_bytes);
                            free(rbuf.data);
                            set_error(summary->error, "Failed to create local save backup");
                            goto cleanup;
                        }
                        backed_up = true;
                    }
                    if (!write_file_atomic(safe_dst, rbuf.data, rbuf.len, 0, loc_hash)) {
                        free(loc_bytes);
                        free(rbuf.data);
                        set_error(summary->error, "Failed to write local save file");
                        goto cleanup;
                    }
                    SyncRecord *rec = sync_record_upsert(&records, rel);
                    if (rec) {
                        snprintf(rec->hash, sizeof(rec->hash), "%s", rem_hash);
                        snprintf(rec->etag, sizeof(rec->etag), "%s", rem->etag);
                        snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rem->last_modified);
                        rec->size = (int64_t)rbuf.len;
                        rec->has_conflict = false;
                        rec->conflict_copy[0] = '\0';
                        state_dirty = true;
                    }
                    summary->pulled++;
                }
                free(loc_bytes);
                free(rbuf.data);
            } else if (loc_changed) {
                free(rbuf.data);
                bool up_ok = upload_with_conflict_check(
                    sess, cfg, local_dir, remote_file, rel, loc_bytes, loc_len, loc_hash,
                    rem->etag, false, mode, &ensured_dirs, &records, base, &state_dirty, stop, summary);
                free(loc_bytes);
                if (!up_ok)
                    goto cleanup;
            } else {
                free(loc_bytes);
                free(rbuf.data);
            }
        } else if (loc) {
            size_t loc_len = 0;
            unsigned char *loc_bytes = read_file_all(loc->full_path, &loc_len);
            if (!loc_bytes) {
                summary->skipped++;
                continue;
            }
            char loc_hash[65];
            sha256_hex_bytes(loc_bytes, loc_len, loc_hash);
            bool up_ok = upload_with_conflict_check(
                sess, cfg, local_dir, remote_file, rel, loc_bytes, loc_len, loc_hash,
                NULL, true, mode, &ensured_dirs, &records, base, &state_dirty, stop, summary);
            free(loc_bytes);
            if (!up_ok)
                goto cleanup;
        } else if (rem && mode == HUB_WEBDAV_TWO_WAY) {
            char dst[WEBDAV_PATH_BUF];
            if (!ensure_safe_local_target(local_dir, rel, dst)) {
                set_error(summary->error, "Unsafe local save path");
                goto cleanup;
            }
            MemBuf rbuf;
            if (!download_save(sess, cfg, remote_file, rem, stop, &rbuf, summary->error))
                goto cleanup;
            if (!write_file_atomic(dst, rbuf.data, rbuf.len, 0, "")) {
                free(rbuf.data);
                set_error(summary->error, "Failed to write local save file");
                goto cleanup;
            }
            char rem_hash[65];
            sha256_hex_bytes(rbuf.data, rbuf.len, rem_hash);
            SyncRecord *rec = sync_record_upsert(&records, rel);
            if (rec) {
                snprintf(rec->hash, sizeof(rec->hash), "%s", rem_hash);
                snprintf(rec->etag, sizeof(rec->etag), "%s", rem->etag);
                snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rem->last_modified);
                rec->size = (int64_t)rbuf.len;
                rec->has_conflict = false;
                rec->conflict_copy[0] = '\0';
                state_dirty = true;
            }
            free(rbuf.data);
            summary->pulled++;
        }
    }

    if (records.incomplete)
        goto oom;
    ok = true;
    goto cleanup;

oom:
    set_error(summary->error, "Out of memory");
cleanup:
    /* Completed changes (especially conflict copies) survive later errors.
     * Keep the original error if persisting the partial progress also fails. */
    if (state_dirty && !records.incomplete && !save_sync_state(st_path, &records)) {
        if (ok)
            set_error(summary->error, "Could not persist WebDAV sync state");
        ok = false;
    }
    str_list_free(&ensured_dirs);
    free(paths);
    sync_record_list_free(&records);
    hub_webdav_entry_list_free(&remotes);
    local_list_free(&locals);
    return ok;
}

bool hub_webdav_sync_dir(const char *root,
                         const HubWebDavConfig *cfg,
                         const char *game_name,
                         const char *local_dir,
                         const HubGame *backup_game,
                         HubWebDavMode mode,
                         const atomic_bool *stop,
                         HubWebDavSummary *summary)
{
    memset(summary, 0, sizeof(*summary));
    if (!hub_webdav_config_is_configured(cfg)) {
        set_error(summary->error, "WebDAV is not configured");
        return false;
    }
    if (!hub_socket_acquire()) {
        set_error(summary->error, "Network is unavailable");
        return false;
    }
    pthread_mutex_lock(&sync_mutex);
    WebDavSession sess = {0};
    bool ok = sync_dir_locked(&sess, root, cfg, game_name, local_dir, backup_game, mode, stop, summary);
    webdav_session_close(&sess);
    pthread_mutex_unlock(&sync_mutex);
    hub_socket_release();
    return ok;
}

typedef struct {
    char name[HUB_NAME_SIZE];
    char local_dir[HUB_PATH_SIZE];
    bool has_game;
    HubGame game;
} SyncTarget;

static bool target_list_add(SyncTarget **items, size_t *count, size_t *cap,
                            const char *name, const char *local_dir, const HubGame *game)
{
    for (size_t i = 0; i < *count; ++i) {
        if (!strcmp((*items)[i].name, name))
            return true;
    }
    if (*count == *cap) {
        size_t n = *cap ? *cap * 2 : 16;
        SyncTarget *next = realloc(*items, n * sizeof(*next));
        if (!next)
            return false;
        *items = next;
        *cap = n;
    }
    SyncTarget *t = &(*items)[(*count)++];
    memset(t, 0, sizeof(*t));
    snprintf(t->name, sizeof(t->name), "%s", name);
    snprintf(t->local_dir, sizeof(t->local_dir), "%s", local_dir);
    if (game) {
        t->has_game = true;
        t->game = *game;
    }
    return true;
}

bool hub_webdav_sync_all(const char *root,
                         const HubLibrary *library,
                         const HubWebDavConfig *cfg,
                         HubWebDavMode mode,
                         const atomic_bool *stop,
                         HubWebDavSummary *summary)
{
    memset(summary, 0, sizeof(*summary));
    if (!hub_webdav_config_is_configured(cfg)) {
        set_error(summary->error, "WebDAV is not configured");
        return false;
    }
    if (!hub_socket_acquire()) {
        set_error(summary->error, "Network is unavailable");
        return false;
    }

    pthread_mutex_lock(&sync_mutex);
    SyncTarget *targets = NULL;
    size_t count = 0, cap = 0;
    bool ok = true;

    /* 1. All installed library games (guarantees exact engine save folder mapping) */
    if (library) {
        for (size_t i = 0; i < library->count; ++i) {
            char save_path[HUB_PATH_SIZE];
            if (!hub_game_save_path(root, &library->games[i], save_path))
                continue;
            char key[HUB_WEBDAV_KEY_SIZE];
            if (hub_webdav_derive_game_key(save_path, library->games[i].name, key) &&
                hub_webdav_should_sync_game(cfg, key))
                (void)target_list_add(&targets, &count, &cap, key, save_path, &library->games[i]);
        }
    }

    /* 2. Any populated save directories under <root>/<engine>/saves/ (including .launch-entries) */
    for (int eng = 0; eng < HUB_ENGINE_COUNT; ++eng) {
        char saves_dir[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(saves_dir, sizeof(saves_dir), "%s/%s/saves",
                             root, hub_engines[eng].id) >= sizeof(saves_dir))
            continue;
        DIR *dp = opendir(saves_dir);
        if (!dp)
            continue;
        StrList names = {0};
        for (struct dirent *ent; (ent = readdir(dp));) {
            if (ent->d_name[0] == '.' || !is_safe_segment(ent->d_name))
                continue;
            (void)str_list_add_unique(&names, ent->d_name);
        }
        closedir(dp);
        for (size_t i = 0; i < names.count; ++i) {
            char full[HUB_PATH_SIZE];
            if ((size_t)snprintf(full, sizeof(full), "%s/%s", saves_dir, names.items[i]) >= sizeof(full))
                continue;
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode) &&
                hub_webdav_should_sync_game(cfg, names.items[i]))
                (void)target_list_add(&targets, &count, &cap, names.items[i], full, NULL);
        }
        str_list_free(&names);

        /* Also scan custom launch entry saves under <saves_dir>/.launch-entries/<game>/<hash> */
        char entry_root[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(entry_root, sizeof(entry_root), "%s/%s", saves_dir, HUB_ENTRY_SAVES) < sizeof(entry_root)) {
            DIR *edp = opendir(entry_root);
            if (edp) {
                StrList egames = {0};
                for (struct dirent *ent; (ent = readdir(edp));) {
                    if (ent->d_name[0] == '.' || !is_safe_segment(ent->d_name))
                        continue;
                    (void)str_list_add_unique(&egames, ent->d_name);
                }
                closedir(edp);
                for (size_t i = 0; i < egames.count; ++i) {
                    char gdir[WEBDAV_PATH_BUF];
                    if ((size_t)snprintf(gdir, sizeof(gdir), "%s/%s", entry_root, egames.items[i]) >= sizeof(gdir))
                        continue;
                    DIR *hdp = opendir(gdir);
                    if (!hdp)
                        continue;
                    StrList hashes = {0};
                    for (struct dirent *ent; (ent = readdir(hdp));) {
                        if (ent->d_name[0] == '.' || !is_safe_segment(ent->d_name))
                            continue;
                        (void)str_list_add_unique(&hashes, ent->d_name);
                    }
                    closedir(hdp);
                    for (size_t j = 0; j < hashes.count; ++j) {
                        char full[HUB_PATH_SIZE];
                        if ((size_t)snprintf(full, sizeof(full), "%s/%s", gdir, hashes.items[j]) >= sizeof(full))
                            continue;
                        struct stat st;
                        char key[HUB_WEBDAV_KEY_SIZE];
                        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode) &&
                            hub_webdav_derive_game_key(full, NULL, key) &&
                            hub_webdav_should_sync_game(cfg, key)) {
                            (void)target_list_add(&targets, &count, &cap, key, full, NULL);
                        }
                    }
                    str_list_free(&hashes);
                }
                str_list_free(&egames);
            }
        }
    }

    /* 3. Sync each target */
    WebDavSession sess = {0};
    for (size_t i = 0; i < count; ++i) {
        if (is_stopped(stop)) {
            set_error(summary->error, "Sync cancelled");
            ok = false;
            break;
        }
        HubWebDavSummary part = {0};
        if (!sync_dir_locked(&sess, root, cfg, targets[i].name, targets[i].local_dir,
                             targets[i].has_game ? &targets[i].game : NULL,
                             mode, stop, &part)) {
            set_error(summary->error, part.error);
            ok = false;
            break;
        }
        summary->pulled += part.pulled;
        summary->pushed += part.pushed;
        summary->conflicts += part.conflicts;
        summary->skipped += part.skipped;
    }

    webdav_session_close(&sess);
    free(targets);
    pthread_mutex_unlock(&sync_mutex);
    hub_socket_release();
    return ok;
}

/* ---------------- WebDAV conflict listing & resolution ---------------- */

static const char *find_conflict_marker(const char *name)
{
    if (!name)
        return NULL;
    for (const char *p = name; *p; ++p) {
        if (*p == '.' && !strncasecmp(p, ".conflict-", 10))
            return p;
    }
    return NULL;
}

static bool is_safe_rel_path(const char *rel, bool allow_conflict)
{
    if (!rel || !*rel || strlen(rel) >= 512)
        return false;
    if (rel[0] == '/' || rel[strlen(rel) - 1] == '/')
        return false;
    char copy[512];
    snprintf(copy, sizeof(copy), "%s", rel);
    for (const char *p = copy; *p; ++p) {
        if (*p == '\\' || (p[0] == '/' && p[1] == '/'))
            return false;
    }
    char *saveptr = NULL;
    const char *last = NULL;
    for (char *tok = strtok_r(copy, "/", &saveptr); tok; tok = strtok_r(NULL, "/", &saveptr)) {
        if (!is_safe_segment(tok) || tok[0] == '.')
            return false;
        last = tok;
    }
    if (!last)
        return false;
    if (!allow_conflict && hub_webdav_should_ignore_name(last))
        return false;
    return true;
}

static bool stat_regular_size(const char *path, int64_t *out_size)
{
    struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode))
        return false;
#else
    if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode))
        return false;
#endif
    if (out_size)
        *out_size = (int64_t)st.st_size;
    return true;
}

static bool conflict_copy_matches_base(const char *base_leaf, const char *cand_name)
{
    if (!base_leaf || !*base_leaf || !cand_name || !*cand_name)
        return false;
    const char *dot = strrchr(base_leaf, '.');
    size_t stem_len = (dot && dot != base_leaf) ? (size_t)(dot - base_leaf) : strlen(base_leaf);
    const char *ext = (dot && dot != base_leaf) ? dot : "";
    size_t ext_len = strlen(ext);
    size_t cand_len = strlen(cand_name);
    if (cand_len <= stem_len + 10 + ext_len)
        return false;
    if (strncmp(cand_name, base_leaf, stem_len) != 0)
        return false;
    if (strncasecmp(cand_name + stem_len, ".conflict-", 10) != 0)
        return false;
    if (ext_len > 0 && strcmp(cand_name + cand_len - ext_len, ext) != 0)
        return false;
    const char *stamp = cand_name + stem_len + 10;
    size_t stamp_len = cand_len - ext_len - (stem_len + 10);
    if (stamp_len == 0)
        return false;
    for (size_t i = 0; i < stamp_len; ++i) {
        if (!((stamp[i] >= '0' && stamp[i] <= '9') || stamp[i] == '-'))
            return false;
    }
    return true;
}

static bool parse_orphan_conflict_base(const char *cand_name, char out_base[256])
{
    out_base[0] = '\0';
    const char *marker = find_conflict_marker(cand_name);
    if (!marker || marker == cand_name || cand_name[0] == '.')
        return false;
    size_t stem_len = (size_t)(marker - cand_name);
    const char *p = marker + 10;
    const char *stamp_start = p;
    while (*p && ((*p >= '0' && *p <= '9') || *p == '-'))
        ++p;
    if (p == stamp_start)
        return false;
    if (*p != '\0' && *p != '.')
        return false;
    size_t ext_len = strlen(p);
    if (stem_len + ext_len >= 256)
        return false;
    memcpy(out_base, cand_name, stem_len);
    memcpy(out_base + stem_len, p, ext_len + 1);
    return is_safe_segment(out_base) && !hub_webdav_should_ignore_name(out_base);
}

static bool scan_conflict_files_recursive(const char *dir, const char *prefix,
                                          unsigned depth, LocalFileList *out)
{
    if (depth > WEBDAV_MAX_SCAN_DEPTH)
        return true;
    DIR *dp = opendir(dir);
    if (!dp)
        return errno == ENOENT;
    StrList names = {0};
    for (struct dirent *ent; (ent = readdir(dp));) {
        if (ent->d_name[0] == '.' || !is_safe_segment(ent->d_name))
            continue;
        if (!str_list_append(&names, ent->d_name)) {
            closedir(dp);
            str_list_free(&names);
            return false;
        }
    }
    closedir(dp);

    for (size_t i = 0; i < names.count; ++i) {
        const char *name = names.items[i];
        char full[WEBDAV_PATH_BUF];
        char rel[512];
        if ((size_t)snprintf(full, sizeof(full), "%s/%s", dir, name) >= sizeof(full))
            continue;
        if (prefix && *prefix) {
            if ((size_t)snprintf(rel, sizeof(rel), "%s/%s", prefix, name) >= sizeof(rel))
                continue;
        } else {
            if ((size_t)snprintf(rel, sizeof(rel), "%s", name) >= sizeof(rel))
                continue;
        }
        struct stat st;
#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
        if (stat(full, &st) != 0)
            continue;
#else
        if (lstat(full, &st) != 0 || S_ISLNK(st.st_mode))
            continue;
#endif
        if (S_ISDIR(st.st_mode)) {
            if (!scan_conflict_files_recursive(full, rel, depth + 1, out)) {
                str_list_free(&names);
                return false;
            }
        } else if (S_ISREG(st.st_mode) && find_conflict_marker(name)) {
            if (out->count == out->capacity) {
                size_t n = out->capacity ? out->capacity * 2 : 8;
                LocalFileEntry *next = realloc(out->items, n * sizeof(*next));
                if (!next) {
                    str_list_free(&names);
                    return false;
                }
                out->items = next;
                out->capacity = n;
            }
            LocalFileEntry *e = &out->items[out->count++];
            snprintf(e->rel_path, sizeof(e->rel_path), "%s", rel);
            snprintf(e->full_path, sizeof(e->full_path), "%s", full);
        }
    }
    str_list_free(&names);
    return true;
}

static bool conflict_list_push(HubWebDavConflictList *list, const HubWebDavConflict *item)
{
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 8;
        HubWebDavConflict *next = realloc(list->items, n * sizeof(*next));
        if (!next)
            return false;
        list->items = next;
        list->capacity = n;
    }
    list->items[list->count++] = *item;
    return true;
}

static int compare_conflicts(const void *a, const void *b)
{
    const HubWebDavConflict *left = a, *right = b;
    return strcmp(left->rel_path, right->rel_path);
}

static void find_newest_conflict_copy_in_scan(const LocalFileList *scan, const char *rel_path,
                                              char out_rel[512], char out_full[WEBDAV_PATH_BUF])
{
    out_rel[0] = '\0';
    if (out_full)
        out_full[0] = '\0';
    const char *slash = strrchr(rel_path, '/');
    size_t parent_len = slash ? (size_t)(slash - rel_path) : 0;
    const char *leaf = slash ? slash + 1 : rel_path;

    for (size_t i = 0; i < scan->count; ++i) {
        const char *crel = scan->items[i].rel_path;
        const char *cslash = strrchr(crel, '/');
        size_t cparent_len = cslash ? (size_t)(cslash - crel) : 0;
        const char *cleaf = cslash ? cslash + 1 : crel;
        if (parent_len != cparent_len)
            continue;
        if (parent_len > 0 && strncmp(rel_path, crel, parent_len) != 0)
            continue;
        if (!conflict_copy_matches_base(leaf, cleaf))
            continue;
        if (!out_rel[0] || strcmp(crel, out_rel) > 0) {
            snprintf(out_rel, 512, "%s", crel);
            if (out_full)
                snprintf(out_full, WEBDAV_PATH_BUF, "%s", scan->items[i].full_path);
        }
    }
}

static void remove_conflict_copies(const char *local_dir, const char *rel_path,
                                   const char *recorded_copy)
{
    if (recorded_copy && *recorded_copy && is_safe_rel_path(recorded_copy, true) &&
        find_conflict_marker(recorded_copy)) {
        char safe_copy[WEBDAV_PATH_BUF];
        if (ensure_safe_local_target(local_dir, recorded_copy, safe_copy) &&
            stat_regular_size(safe_copy, NULL)) {
            (void)unlink(safe_copy);
        }
    }

    const char *slash = strrchr(rel_path, '/');
    const char *leaf = slash ? slash + 1 : rel_path;
    char parent[WEBDAV_PATH_BUF];
    if (slash) {
        size_t plen = (size_t)(slash - rel_path);
        if (plen >= 512)
            return;
        char rel_parent[512];
        memcpy(rel_parent, rel_path, plen);
        rel_parent[plen] = '\0';
        if ((size_t)snprintf(parent, sizeof(parent), "%s/%s", local_dir, rel_parent) >= sizeof(parent))
            return;
    } else {
        if ((size_t)snprintf(parent, sizeof(parent), "%s", local_dir) >= sizeof(parent))
            return;
    }

    DIR *dp = opendir(parent);
    if (!dp)
        return;
    StrList to_remove = {0};
    for (struct dirent *ent; (ent = readdir(dp));) {
        if (ent->d_name[0] == '.' || !is_safe_segment(ent->d_name))
            continue;
        if (conflict_copy_matches_base(leaf, ent->d_name))
            (void)str_list_append(&to_remove, ent->d_name);
    }
    closedir(dp);

    for (size_t i = 0; i < to_remove.count; ++i) {
        char full[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(full, sizeof(full), "%s/%s", parent, to_remove.items[i]) < sizeof(full) &&
            stat_regular_size(full, NULL)) {
            (void)unlink(full);
        }
    }
    str_list_free(&to_remove);
}

void hub_webdav_conflict_list_free(HubWebDavConflictList *list)
{
    if (!list)
        return;
    free(list->items);
    memset(list, 0, sizeof(*list));
}

bool hub_webdav_list_conflicts(const char *root,
                               const HubWebDavConfig *cfg,
                               const char *game_name,
                               const char *local_dir,
                               HubWebDavConflictList *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    if (!root || !*root || !game_name || !is_safe_segment(game_name) || !local_dir || !*local_dir)
        return false;

    pthread_mutex_lock(&sync_mutex);
    LocalFileList scanned = {0};
    SyncRecordList records = {0};
    bool ok = scan_conflict_files_recursive(local_dir, "", 0, &scanned);
    if (!ok)
        goto cleanup;

    if (cfg && hub_webdav_config_is_configured(cfg)) {
        char st_path[WEBDAV_PATH_BUF];
        state_file_path(root, cfg, game_name, st_path);
        load_sync_state(st_path, &records);
        if (records.incomplete) {
            ok = false;
            goto cleanup;
        }
        for (size_t i = 0; i < records.count; ++i) {
            const SyncRecord *rec = &records.items[i];
            if (!rec->has_conflict || !is_safe_rel_path(rec->rel_path, false))
                continue;
            HubWebDavConflict item;
            memset(&item, 0, sizeof(item));
            snprintf(item.rel_path, sizeof(item.rel_path), "%s", rec->rel_path);
            snprintf(item.local_hash, sizeof(item.local_hash), "%s", rec->conflict_local);
            snprintf(item.remote_hash, sizeof(item.remote_hash), "%s", rec->conflict_remote);
            item.local_size = -1;
            item.cloud_size = rec->size;

            char local_full[WEBDAV_PATH_BUF];
            if ((size_t)snprintf(local_full, sizeof(local_full), "%s/%s", local_dir, rec->rel_path) < sizeof(local_full))
                (void)stat_regular_size(local_full, &item.local_size);

            bool have_copy = false;
            if (rec->conflict_copy[0] && is_safe_rel_path(rec->conflict_copy, true)) {
                char copy_full[WEBDAV_PATH_BUF];
                int64_t csz = -1;
                if ((size_t)snprintf(copy_full, sizeof(copy_full), "%s/%s", local_dir, rec->conflict_copy) < sizeof(copy_full) &&
                    stat_regular_size(copy_full, &csz)) {
                    snprintf(item.conflict_copy, sizeof(item.conflict_copy), "%s", rec->conflict_copy);
                    if (item.cloud_size < 0)
                        item.cloud_size = csz;
                    have_copy = true;
                }
            }
            if (!have_copy) {
                char found_full[WEBDAV_PATH_BUF];
                find_newest_conflict_copy_in_scan(&scanned, rec->rel_path, item.conflict_copy, found_full);
                if (item.conflict_copy[0] && item.cloud_size < 0)
                    (void)stat_regular_size(found_full, &item.cloud_size);
            }
            if (!conflict_list_push(out, &item)) {
                ok = false;
                goto cleanup;
            }
        }
    }

    /* Also surface any orphan .conflict-* files on disk not already tracked in sync state. */
    for (size_t i = 0; i < scanned.count; ++i) {
        const char *crel = scanned.items[i].rel_path;
        const char *cslash = strrchr(crel, '/');
        const char *cleaf = cslash ? cslash + 1 : crel;
        char base_leaf[256];
        if (!parse_orphan_conflict_base(cleaf, base_leaf))
            continue;
        char base_rel[512];
        if (cslash) {
            size_t plen = (size_t)(cslash - crel);
            if ((size_t)snprintf(base_rel, sizeof(base_rel), "%.*s/%s", (int)plen, crel, base_leaf) >= sizeof(base_rel))
                continue;
        } else {
            if ((size_t)snprintf(base_rel, sizeof(base_rel), "%s", base_leaf) >= sizeof(base_rel))
                continue;
        }
        bool exists = false;
        for (size_t j = 0; j < out->count; ++j) {
            if (!strcmp(out->items[j].rel_path, base_rel)) {
                exists = true;
                if (!out->items[j].conflict_copy[0] || strcmp(crel, out->items[j].conflict_copy) > 0) {
                    snprintf(out->items[j].conflict_copy, sizeof(out->items[j].conflict_copy), "%s", crel);
                    if (out->items[j].cloud_size < 0)
                        (void)stat_regular_size(scanned.items[i].full_path, &out->items[j].cloud_size);
                }
                break;
            }
        }
        if (exists)
            continue;
        HubWebDavConflict item;
        memset(&item, 0, sizeof(item));
        snprintf(item.rel_path, sizeof(item.rel_path), "%s", base_rel);
        snprintf(item.conflict_copy, sizeof(item.conflict_copy), "%s", crel);
        item.local_size = -1;
        item.cloud_size = -1;
        char local_full[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(local_full, sizeof(local_full), "%s/%s", local_dir, base_rel) < sizeof(local_full))
            (void)stat_regular_size(local_full, &item.local_size);
        (void)stat_regular_size(scanned.items[i].full_path, &item.cloud_size);
        if (!conflict_list_push(out, &item)) {
            ok = false;
            goto cleanup;
        }
    }

    if (out->count > 1)
        qsort(out->items, out->count, sizeof(*out->items), compare_conflicts);

cleanup:
    sync_record_list_free(&records);
    local_list_free(&scanned);
    pthread_mutex_unlock(&sync_mutex);
    if (!ok)
        hub_webdav_conflict_list_free(out);
    return ok;
}

bool hub_webdav_resolve_conflict(const char *root,
                                 const HubWebDavConfig *cfg,
                                 const char *game_name,
                                 const char *local_dir,
                                 const HubGame *backup_game,
                                 const char *rel_path,
                                 HubWebDavConflictResolution resolution,
                                 const atomic_bool *stop,
                                 char error[160])
{
    set_error(error, "");
    if (!root || !*root || !game_name || !is_safe_segment(game_name) ||
        !local_dir || !*local_dir || !is_safe_rel_path(rel_path, false) ||
        (resolution != HUB_WEBDAV_KEEP_LOCAL && resolution != HUB_WEBDAV_KEEP_CLOUD)) {
        set_error(error, "Invalid conflict resolution arguments");
        return false;
    }
    if (is_stopped(stop)) {
        set_error(error, "Sync cancelled");
        return false;
    }
    bool configured = hub_webdav_config_is_configured(cfg);
    if (resolution == HUB_WEBDAV_KEEP_LOCAL && !configured) {
        set_error(error, "WebDAV is not configured");
        return false;
    }

    bool have_socket = false;
    if (configured) {
        have_socket = hub_socket_acquire();
        if (!have_socket && resolution == HUB_WEBDAV_KEEP_LOCAL) {
            set_error(error, "Network is unavailable");
            return false;
        }
    }

    pthread_mutex_lock(&sync_mutex);
    WebDavSession sess = {0};
    SyncRecordList records = {0};
    char st_path[WEBDAV_PATH_BUF] = "";
    char recorded_copy[512] = "";
    bool ok = false;

    char remote_file[WEBDAV_PATH_BUF] = "";
    char remote_parent[WEBDAV_PATH_BUF] = "";
    const char *remote_leaf = NULL;
    if (configured) {
        char norm_remote[HUB_WEBDAV_PATH_SIZE];
        if (!hub_webdav_normalize_remote_path(cfg->remote_path, norm_remote)) {
            set_error(error, "Invalid remote path");
            goto cleanup;
        }
        const char *rroot = norm_remote[0] == '/' ? norm_remote + 1 : norm_remote;
        char remote_game[WEBDAV_PATH_BUF];
        if (*rroot) {
            if ((size_t)snprintf(remote_game, sizeof(remote_game), "%s/%s", rroot, game_name) >= sizeof(remote_game)) {
                set_error(error, "Remote path too long");
                goto cleanup;
            }
        } else {
            if ((size_t)snprintf(remote_game, sizeof(remote_game), "%s", game_name) >= sizeof(remote_game)) {
                set_error(error, "Remote path too long");
                goto cleanup;
            }
        }
        if ((size_t)snprintf(remote_file, sizeof(remote_file), "%s/%s", remote_game, rel_path) >= sizeof(remote_file)) {
            set_error(error, "Remote file path too long");
            goto cleanup;
        }
        const char *slash = strrchr(remote_file, '/');
        if (!slash || (size_t)(slash - remote_file) >= sizeof(remote_parent)) {
            set_error(error, "Invalid remote file path");
            goto cleanup;
        }
        memcpy(remote_parent, remote_file, (size_t)(slash - remote_file));
        remote_parent[slash - remote_file] = '\0';
        remote_leaf = slash + 1;

        state_file_path(root, cfg, game_name, st_path);
        load_sync_state(st_path, &records);
        if (records.incomplete) {
            set_error(error, "Out of memory");
            goto cleanup;
        }
        SyncRecord *existing = sync_record_find(&records, rel_path);
        if (existing && existing->conflict_copy[0])
            snprintf(recorded_copy, sizeof(recorded_copy), "%s", existing->conflict_copy);
    }

    if (resolution == HUB_WEBDAV_KEEP_LOCAL) {
        char safe_local[WEBDAV_PATH_BUF];
        if (!ensure_safe_local_target(local_dir, rel_path, safe_local) ||
            !stat_regular_size(safe_local, NULL)) {
            set_error(error, "Local save file not found");
            goto cleanup;
        }
        size_t loc_len = 0;
        unsigned char *loc_bytes = read_file_all(safe_local, &loc_len);
        if (!loc_bytes) {
            set_error(error, "Could not read local save file");
            goto cleanup;
        }
        char loc_hash[65];
        sha256_hex_bytes(loc_bytes, loc_len, loc_hash);

        if (!webdav_ensure_dir(&sess, cfg, remote_parent, stop, error)) {
            free(loc_bytes);
            goto cleanup;
        }

        long code = 0;
        RespHeaders rh = {0};
        if (cfg->protocol != HUB_SYNC_WEBDAV) {
#ifdef ALICEHUB_HAS_SYNC_TRANSPORT
            AliceSyncSession *ts = ensure_transport_session(&sess, cfg, stop, error);
            if (!ts) {
                free(loc_bytes);
                goto cleanup;
            }
            AliceSyncEntry uploaded;
            memset(&uploaded, 0, sizeof(uploaded));
            char terr[ALICE_SYNC_ERR_SIZE] = {0};
            AliceSyncResult rc = alice_sync_upload(ts, remote_file, loc_bytes, loc_len,
                                                   NULL, false, &uploaded,
                                                   transport_cancel_cb, (void *)stop,
                                                   terr, sizeof(terr));
            free(loc_bytes);
            if (rc != ALICE_SYNC_OK) {
                set_error(error, terr[0] ? terr : "Remote upload failed");
                goto cleanup;
            }
            code = 200;
            snprintf(rh.etag, sizeof(rh.etag), "%s", uploaded.meta_tag);
#else
            free(loc_bytes);
            set_error(error, "Selected sync protocol is not enabled in this build");
            goto cleanup;
#endif
        } else {
            if (!webdav_request_ex(&sess, cfg, "PUT", remote_file, false, NULL, "application/octet-stream",
                                   NULL, loc_bytes, loc_len, 65536, stop, &code, NULL, &rh, NULL, error)) {
                free(loc_bytes);
                goto cleanup;
            }
            free(loc_bytes);
        }

        if (code == 401 || code == 403) {
            snprintf(error, 160, "Authentication failed (HTTP %ld)", code);
            goto cleanup;
        }
        if (code < 200 || code >= 300) {
            snprintf(error, 160, "PUT failed (HTTP %ld)", code);
            goto cleanup;
        }

        char etag[192] = "", lm[96] = "";
        snprintf(etag, sizeof(etag), "%s", rh.etag);
        snprintf(lm, sizeof(lm), "%s", rh.last_modified);

        SyncRecord *rec = sync_record_upsert(&records, rel_path);
        if (!rec) {
            set_error(error, "Out of memory");
            goto cleanup;
        }
        snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
        snprintf(rec->etag, sizeof(rec->etag), "%s", etag);
        snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", lm);
        rec->size = (etag[0] || lm[0]) ? (int64_t)loc_len : -1;
        rec->has_conflict = false;
        rec->conflict_local[0] = '\0';
        rec->conflict_remote[0] = '\0';
        rec->conflict_copy[0] = '\0';

        if (!save_sync_state(st_path, &records)) {
            set_error(error, "Could not persist WebDAV sync state");
            goto cleanup;
        }
        remove_conflict_copies(local_dir, rel_path, recorded_copy);
        ok = true;
    } else {
        /* HUB_WEBDAV_KEEP_CLOUD */
        char safe_dst[WEBDAV_PATH_BUF];
        if (!ensure_safe_local_target(local_dir, rel_path, safe_dst)) {
            set_error(error, "Unsafe local save path");
            goto cleanup;
        }

        bool have_cloud = false;
        unsigned char *cloud_bytes = NULL;
        size_t cloud_len = 0;
        char cloud_etag[192] = "";
        char cloud_lm[96] = "";
        char remote_err[160] = "";

        if (configured && have_socket) {
            HubWebDavEntry fresh;
            MemBuf rbuf = {0};
            if (refresh_remote_file(&sess, cfg, remote_parent, remote_leaf, stop, &fresh, remote_err) &&
                download_save(&sess, cfg, remote_file, &fresh, stop, &rbuf, remote_err)) {
                have_cloud = true;
                cloud_bytes = rbuf.data;
                cloud_len = rbuf.len;
                snprintf(cloud_etag, sizeof(cloud_etag), "%s", fresh.etag);
                snprintf(cloud_lm, sizeof(cloud_lm), "%s", fresh.last_modified);
            } else if (is_stopped(stop)) {
                set_error(error, "Sync cancelled");
                goto cleanup;
            }
        }

        if (!have_cloud) {
            /* Fall back to local .conflict-* copy when remote is unreachable. */
            char copy_full[WEBDAV_PATH_BUF] = "";
            if (recorded_copy[0] && is_safe_rel_path(recorded_copy, true)) {
                char candidate[WEBDAV_PATH_BUF];
                if (ensure_safe_local_target(local_dir, recorded_copy, candidate) &&
                    stat_regular_size(candidate, NULL)) {
                    snprintf(copy_full, sizeof(copy_full), "%s", candidate);
                }
            }
            if (!copy_full[0]) {
                LocalFileList scanned = {0};
                if (scan_conflict_files_recursive(local_dir, "", 0, &scanned)) {
                    char found_rel[512];
                    find_newest_conflict_copy_in_scan(&scanned, rel_path, found_rel, copy_full);
                }
                local_list_free(&scanned);
            }
            if (!copy_full[0]) {
                set_error(error, remote_err[0] ? remote_err : "Cloud conflict copy not found");
                goto cleanup;
            }
            cloud_bytes = read_file_all(copy_full, &cloud_len);
            if (!cloud_bytes) {
                set_error(error, "Could not read conflict copy");
                goto cleanup;
            }
            have_cloud = true;
            char copy_hash[65];
            sha256_hex_bytes(cloud_bytes, cloud_len, copy_hash);
            SyncRecord *base = configured ? sync_record_find(&records, rel_path) : NULL;
            if (base && base->has_conflict && !strcmp(base->conflict_remote, copy_hash)) {
                snprintf(cloud_etag, sizeof(cloud_etag), "%s", base->etag);
                snprintf(cloud_lm, sizeof(cloud_lm), "%s", base->last_modified);
            }
        }

        char cloud_hash[65];
        sha256_hex_bytes(cloud_bytes, cloud_len, cloud_hash);

        char cur_loc_hash[65] = "";
        if (stat_regular_size(safe_dst, NULL)) {
            size_t cur_len = 0;
            unsigned char *cur_bytes = read_file_all(safe_dst, &cur_len);
            if (!cur_bytes) {
                free(cloud_bytes);
                set_error(error, "Could not read current local save");
                goto cleanup;
            }
            sha256_hex_bytes(cur_bytes, cur_len, cur_loc_hash);
            free(cur_bytes);
        }

        /* Back up current local saves before overwriting with cloud content. */
        bool b_ok = false;
        if (backup_game) {
            HubSaveResult bres = {0};
            b_ok = hub_save_run(root, backup_game, HUB_SAVE_BACKUP, stop, &bres);
        } else {
            LocalFileList locals = {0};
            if (scan_local_recursive(local_dir, "", 0, &locals)) {
                b_ok = backup_local_dir_fallback(root, game_name, &locals);
            }
            local_list_free(&locals);
        }
        if (!b_ok) {
            free(cloud_bytes);
            set_error(error, "Failed to create local save backup");
            goto cleanup;
        }

        if (!write_file_atomic(safe_dst, cloud_bytes, cloud_len, 0, cur_loc_hash)) {
            free(cloud_bytes);
            set_error(error, "Failed to write local save file");
            goto cleanup;
        }
        free(cloud_bytes);

        if (configured) {
            SyncRecord *rec = sync_record_upsert(&records, rel_path);
            if (!rec) {
                set_error(error, "Out of memory");
                goto cleanup;
            }
            snprintf(rec->hash, sizeof(rec->hash), "%s", cloud_hash);
            snprintf(rec->etag, sizeof(rec->etag), "%s", cloud_etag);
            snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", cloud_lm);
            rec->size = (int64_t)cloud_len;
            rec->has_conflict = false;
            rec->conflict_local[0] = '\0';
            rec->conflict_remote[0] = '\0';
            rec->conflict_copy[0] = '\0';
            if (!save_sync_state(st_path, &records)) {
                set_error(error, "Could not persist WebDAV sync state");
                goto cleanup;
            }
        }
        remove_conflict_copies(local_dir, rel_path, recorded_copy);
        ok = true;
    }

cleanup:
    webdav_session_close(&sess);
    sync_record_list_free(&records);
    pthread_mutex_unlock(&sync_mutex);
    if (have_socket)
        hub_socket_release();
    return ok;
}
