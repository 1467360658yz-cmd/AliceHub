#include "webdav_sync.h"
#include "cJSON.h"
#include "fs_util.h"
#include "platform.h"
#include "save_store.h"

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
} SyncRecord;

typedef struct {
    SyncRecord *items;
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

static void sha256_hex_bytes(const void *data, size_t len, char hex[65])
{
    static const char digits[] = "0123456789abcdef";
    HubSha256 ctx;
    uint8_t digest[32];
    hub_sha256_init(&ctx);
    if (len > 0)
        hub_sha256_update(&ctx, data, len);
    hub_sha256_final(&ctx, digest);
    for (int i = 0; i < 32; ++i) {
        hex[i * 2] = digits[digest[i] >> 4];
        hex[i * 2 + 1] = digits[digest[i] & 0x0f];
    }
    hex[64] = '\0';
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
    cfg->enabled = false;
    cfg->auto_sync = true;
    snprintf(cfg->remote_path, sizeof(cfg->remote_path), "%s", HUB_WEBDAV_DEFAULT_REMOTE_PATH);
}

bool hub_webdav_normalize_url(const char *raw, char out[HUB_WEBDAV_URL_SIZE])
{
    out[0] = '\0';
    if (!raw)
        return false;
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

static bool write_file_atomic(const char *path, const void *data, size_t len, mode_t mode)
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
    FILE *fp = fopen(tmp, "wb");
    if (!fp)
        return false;
    bool ok = (len == 0 || fwrite(data, 1, len, fp) == len);
    if (ok && fflush(fp) != 0)
        ok = false;
#ifndef __SWITCH__
    if (ok)
        (void)fsync(fileno(fp));
#endif
    if (fclose(fp) != 0)
        ok = false;
    if (!ok) {
        unlink(tmp);
        return false;
    }
#ifndef __SWITCH__
    if (mode)
        (void)chmod(tmp, mode);
#else
    (void)mode;
#endif
    if (rename(tmp, path) != 0) {
        unlink(path);
        if (rename(tmp, path) != 0) {
            unlink(tmp);
            return false;
        }
    }
    return true;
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
    const cJSON *en = cJSON_GetObjectItemCaseSensitive(json, "enabled");
    const cJSON *au = cJSON_GetObjectItemCaseSensitive(json, "autoSync");
    const cJSON *url = cJSON_GetObjectItemCaseSensitive(json, "serverUrl");
    const cJSON *usr = cJSON_GetObjectItemCaseSensitive(json, "username");
    const cJSON *pwd = cJSON_GetObjectItemCaseSensitive(json, "password");
    const cJSON *rp = cJSON_GetObjectItemCaseSensitive(json, "remotePath");
    const cJSON *ts = cJSON_GetObjectItemCaseSensitive(json, "lastSyncTime");
    if (cJSON_IsBool(en))
        cfg->enabled = cJSON_IsTrue(en);
    if (cJSON_IsBool(au))
        cfg->auto_sync = cJSON_IsTrue(au);
    if (cJSON_IsString(url) && url->valuestring)
        (void)hub_webdav_normalize_url(url->valuestring, cfg->server_url);
    if (cJSON_IsString(usr) && usr->valuestring)
        snprintf(cfg->username, sizeof(cfg->username), "%s", usr->valuestring);
    if (cJSON_IsString(pwd) && pwd->valuestring)
        snprintf(cfg->password, sizeof(cfg->password), "%s", pwd->valuestring);
    if (cJSON_IsString(rp) && rp->valuestring && rp->valuestring[0]) {
        char norm[HUB_WEBDAV_PATH_SIZE];
        if (hub_webdav_normalize_remote_path(rp->valuestring, norm) && norm[0])
            snprintf(cfg->remote_path, sizeof(cfg->remote_path), "%s", norm);
    }
    if (cJSON_IsNumber(ts))
        cfg->last_sync_time = (int64_t)ts->valuedouble;
    cJSON_Delete(json);
    return true;
}

bool hub_webdav_config_save(const char *root, const HubWebDavConfig *cfg)
{
    if (!root || !*root || !cfg)
        return false;
    char norm_url[HUB_WEBDAV_URL_SIZE];
    char norm_path[HUB_WEBDAV_PATH_SIZE];
    if (!hub_webdav_normalize_url(cfg->server_url, norm_url))
        return false;
    if (!hub_webdav_normalize_remote_path(cfg->remote_path, norm_path))
        return false;
    if (!norm_path[0])
        snprintf(norm_path, sizeof(norm_path), "%s", HUB_WEBDAV_DEFAULT_REMOTE_PATH);

    cJSON *json = cJSON_CreateObject();
    if (!json)
        return false;
    cJSON_AddBoolToObject(json, "enabled", cfg->enabled);
    cJSON_AddBoolToObject(json, "autoSync", cfg->auto_sync);
    cJSON_AddStringToObject(json, "serverUrl", norm_url);
    cJSON_AddStringToObject(json, "username", cfg->username);
    cJSON_AddStringToObject(json, "password", cfg->password);
    cJSON_AddStringToObject(json, "remotePath", norm_path);
    cJSON_AddNumberToObject(json, "lastSyncTime", (double)cfg->last_sync_time);

    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text)
        return false;

    char path[WEBDAV_PATH_BUF];
    bool ok = (size_t)snprintf(path, sizeof(path), "%s/%s", root, WEBDAV_CONFIG_FILE) < sizeof(path) &&
              write_file_atomic(path, text, strlen(text), 0600);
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
                const char *c = strstr(p + 4, "-->");
                if (!c || c >= end) return false;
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

static bool entry_list_push(HubWebDavEntryList *list, const HubWebDavEntry *entry)
{
    for (size_t i = 0; i < list->count; ++i) {
        if (!strcmp(list->items[i].rel_path, entry->rel_path))
            return true;
    }
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 16;
        HubWebDavEntry *next = realloc(list->items, n * sizeof(*next));
        if (!next)
            return false;
        list->items = next;
        list->capacity = n;
    }
    list->items[list->count++] = *entry;
    return true;
}

void hub_webdav_entry_list_free(HubWebDavEntryList *list)
{
    if (!list)
        return;
    free(list->items);
    memset(list, 0, sizeof(*list));
}

bool hub_webdav_parse_propfind(const char *xml, size_t xml_len,
                               const char *requested_encoded_path,
                               const char *parent_rel_path,
                               HubWebDavEntryList *out)
{
    memset(out, 0, sizeof(*out));
    if (!xml || !xml_len || !requested_encoded_path)
        return true;

    char req_decoded[WEBDAV_URL_BUF];
    decode_href_path(requested_encoded_path, req_decoded, sizeof(req_decoded));
    size_t req_len = strlen(req_decoded);

    const char *cur = xml;
    const char *end = xml + xml_len;

    bool in_response = false, in_propstat = false, in_prop = false, in_resourcetype = false;
    bool has_propstat = false, chosen_ok = false, chosen_dir = false;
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
                if (val[0])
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
                    char decoded[WEBDAV_URL_BUF];
                    decode_href_path(href_raw, decoded, sizeof(decoded));
                    if (strcmp(decoded, req_decoded) != 0) {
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
                            HubWebDavEntry e;
                            memset(&e, 0, sizeof(e));
                            snprintf(e.name, sizeof(e.name), "%s", child);
                            if (parent_rel_path && *parent_rel_path)
                                snprintf(e.rel_path, sizeof(e.rel_path), "%s/%s", parent_rel_path, child);
                            else
                                snprintf(e.rel_path, sizeof(e.rel_path), "%s", child);
                            size_t hlen = strlen(href_raw);
                            e.is_dir = chosen_dir || (hlen > 0 && href_raw[hlen - 1] == '/');
                            e.size = chosen_size;
                            snprintf(e.etag, sizeof(e.etag), "%s", chosen_etag);
                            snprintf(e.last_modified, sizeof(e.last_modified), "%s", chosen_lm);
                            if (!entry_list_push(out, &e)) {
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
    return true;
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
    if (n > 5 && !strncasecmp(buf, "etag:", 5)) {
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
    }
    return n;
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

static bool webdav_request(const HubWebDavConfig *cfg,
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

    char full_url[WEBDAV_URL_BUF];
    char enc_path[WEBDAV_URL_BUF];
    if (!build_full_url(cfg, rel_path, trailing_slash, full_url, enc_path)) {
        set_error(error, "Invalid WebDAV URL");
        return false;
    }
    if (out_encoded_path)
        snprintf(out_encoded_path, WEBDAV_URL_BUF, "%s", enc_path);

    CURL *curl = curl_easy_init();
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
    /* Disable Expect: 100-continue which stalls some WebDAV servers on PUT */
    hdrs = curl_slist_append(hdrs, "Expect:");

    curl_easy_setopt(curl, CURLOPT_URL, full_url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "AliceHub-WebDAV/1.0");
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
    curl_easy_setopt(curl, CURLOPT_UNRESTRICTED_AUTH, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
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

    MemBuf dummy = {.limit = 65536, .stop = stop};
    MemBuf *sink = out_body ? out_body : &dummy;
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_membuf);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, sink);
    if (out_headers) {
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, header_callback);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, out_headers);
    }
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
    curl_easy_cleanup(curl);
    if (!out_body)
        free(dummy.data);

    if (rc != CURLE_OK) {
        if (out_body) {
            free(out_body->data);
            memset(out_body, 0, sizeof(*out_body));
        }
        if (is_stopped(stop))
            set_error(error, "Sync cancelled");
        else if (sink->overflow)
            set_error(error, "Remote file exceeds 64 MB limit");
        else
            set_error(error, curl_easy_strerror(rc));
        return false;
    }
    if (out_http_code)
        *out_http_code = code;
    return true;
}

static bool webdav_ensure_dir(const HubWebDavConfig *cfg, const char *rel_dir,
                              const atomic_bool *stop, char error[160])
{
    if (!rel_dir || !*rel_dir)
        return true;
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
        if (!webdav_request(cfg, "MKCOL", built, true, NULL, NULL, NULL, 0,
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
        if (!webdav_request(cfg, "PROPFIND", built, true, "0", "application/xml; charset=utf-8",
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

static bool webdav_list_dir(const HubWebDavConfig *cfg, const char *rel_dir,
                            const char *parent_rel, const atomic_bool *stop,
                            HubWebDavEntryList *out, bool *found, char error[160])
{
    memset(out, 0, sizeof(*out));
    *found = false;
    long code = 0;
    MemBuf body;
    char enc_path[WEBDAV_URL_BUF];
    if (!webdav_request(cfg, "PROPFIND", rel_dir, true, "1", "application/xml; charset=utf-8",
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
    bool ok = hub_webdav_parse_propfind((const char *)body.data, body.len, enc_path, parent_rel, out);
    free(body.data);
    if (!ok) {
        set_error(error, "Out of memory parsing WebDAV listing");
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
        set_error(error, "WebDAV server URL is empty");
        return false;
    }
    if (!hub_socket_acquire()) {
        set_error(error, "Network is unavailable");
        return false;
    }
    bool ok = false;
    long code = 0;
    if (!webdav_request(cfg, "PROPFIND", "", true, "0", "application/xml; charset=utf-8",
                        PROPFIND_BODY, sizeof(PROPFIND_BODY) - 1,
                        WEBDAV_MAX_PROPFIND_BYTES, stop, &code, NULL, NULL, NULL, error))
        goto done;
    if (code == 401 || code == 403) {
        snprintf(error, 160, "Authentication failed (HTTP %ld)", code);
        goto done;
    }
    if (code != 207 && (code < 200 || code >= 300)) {
        long opt_code = 0;
        if (!webdav_request(cfg, "OPTIONS", "", true, NULL, NULL, NULL, 0,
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
    if (*rel_remote && !webdav_ensure_dir(cfg, rel_remote, stop, error))
        goto done;
    ok = true;
done:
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

static bool str_list_add_unique(StrList *l, const char *s)
{
    for (size_t i = 0; i < l->count; ++i) {
        if (!strcmp(l->items[i], s))
            return true;
    }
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
        if (!str_list_add_unique(&names, ent->d_name)) {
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
#ifdef __SWITCH__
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

static bool scan_remote_recursive(const HubWebDavConfig *cfg,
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
    if (!webdav_list_dir(cfg, remote_dir, rel_prefix, stop, &children, &found, error))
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
            if (!scan_remote_recursive(cfg, sub, e->rel_path, depth + 1, stop, out, error)) {
                hub_webdav_entry_list_free(&children);
                return false;
            }
        } else {
            if (!entry_list_push(out, e)) {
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
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static SyncRecord *sync_record_find(SyncRecordList *list, const char *rel_path)
{
    for (size_t i = 0; i < list->count; ++i) {
        if (!strcmp(list->items[i].rel_path, rel_path))
            return &list->items[i];
    }
    return NULL;
}

static SyncRecord *sync_record_upsert(SyncRecordList *list, const char *rel_path)
{
    SyncRecord *existing = sync_record_find(list, rel_path);
    if (existing)
        return existing;
    if (list->count == list->capacity) {
        size_t n = list->capacity ? list->capacity * 2 : 16;
        SyncRecord *next = realloc(list->items, n * sizeof(*next));
        if (!next)
            return NULL;
        list->items = next;
        list->capacity = n;
    }
    SyncRecord *rec = &list->items[list->count++];
    memset(rec, 0, sizeof(*rec));
    rec->size = -1;
    snprintf(rec->rel_path, sizeof(rec->rel_path), "%s", rel_path);
    return rec;
}

static void state_file_path(const char *root, const HubWebDavConfig *cfg,
                            const char *game_name, char out[WEBDAV_PATH_BUF])
{
    char norm_url[HUB_WEBDAV_URL_SIZE] = {0};
    char norm_path[HUB_WEBDAV_PATH_SIZE] = {0};
    (void)hub_webdav_normalize_url(cfg->server_url, norm_url);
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
            if (!item->string || !cJSON_IsObject(item))
                continue;
            SyncRecord *rec = sync_record_upsert(out, item->string);
            if (!rec)
                break;
            const cJSON *h = cJSON_GetObjectItemCaseSensitive(item, "hash");
            const cJSON *et = cJSON_GetObjectItemCaseSensitive(item, "etag");
            const cJSON *lm = cJSON_GetObjectItemCaseSensitive(item, "lastModified");
            const cJSON *sz = cJSON_GetObjectItemCaseSensitive(item, "size");
            const cJSON *cf = cJSON_GetObjectItemCaseSensitive(item, "conflict");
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
                }
            }
        }
    }
    cJSON_Delete(json);
}

static void save_sync_state(const char *path, const SyncRecordList *list)
{
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return;
    cJSON *files = cJSON_AddObjectToObject(root, "files");
    if (!files) {
        cJSON_Delete(root);
        return;
    }
    for (size_t i = 0; i < list->count; ++i) {
        const SyncRecord *rec = &list->items[i];
        cJSON *obj = cJSON_AddObjectToObject(files, rec->rel_path);
        if (!obj)
            continue;
        cJSON_AddStringToObject(obj, "hash", rec->hash);
        if (rec->etag[0])
            cJSON_AddStringToObject(obj, "etag", rec->etag);
        if (rec->last_modified[0])
            cJSON_AddStringToObject(obj, "lastModified", rec->last_modified);
        if (rec->size >= 0)
            cJSON_AddNumberToObject(obj, "size", (double)rec->size);
        if (rec->has_conflict) {
            cJSON *arr = cJSON_AddArrayToObject(obj, "conflict");
            if (arr) {
                cJSON_AddItemToArray(arr, cJSON_CreateString(rec->conflict_local));
                cJSON_AddItemToArray(arr, cJSON_CreateString(rec->conflict_remote));
            }
        }
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!text)
        return;
    (void)write_file_atomic(path, text, strlen(text), 0600);
    free(text);
}

static bool remote_meta_matches(const HubWebDavEntry *entry, const SyncRecord *rec)
{
    if (!rec || rec->has_conflict)
        return false;
    if (entry->etag[0] && rec->etag[0])
        return !strcmp(entry->etag, rec->etag);
    if (entry->last_modified[0] && rec->last_modified[0] && entry->size >= 0 && rec->size >= 0)
        return !strcmp(entry->last_modified, rec->last_modified) && entry->size == rec->size;
    return false;
}

static bool make_conflict_path(const char *local_dir, const char *rel_path, char out[WEBDAV_PATH_BUF])
{
    time_t now = time(NULL);
    struct tm tm_buf;
    gmtime_r(&now, &tm_buf);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm_buf);

    const char *slash = strrchr(rel_path, '/');
    char parent[WEBDAV_PATH_BUF];
    const char *leaf = slash ? slash + 1 : rel_path;
    if (slash) {
        size_t plen = (size_t)(slash - rel_path);
        if (plen >= sizeof(parent))
            return false;
        char rel_parent[512];
        if (plen >= sizeof(rel_parent))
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
        int n;
        if (idx == 1)
            n = snprintf(out, WEBDAV_PATH_BUF, "%s/%s.conflict-%s%s", parent, stem, stamp, ext);
        else
            n = snprintf(out, WEBDAV_PATH_BUF, "%s/%s.conflict-%s-%d%s", parent, stem, stamp, idx, ext);
        if (n < 0 || (size_t)n >= WEBDAV_PATH_BUF)
            return false;
        struct stat st;
        if (stat(out, &st) != 0)
            return true;
    }
    return false;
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
            continue;
        char dst[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(dst, sizeof(dst), "%s/webdav_backups/%s/%s/%s",
                             root, game_name, stamp, locals->items[i].rel_path) < sizeof(dst)) {
            (void)write_file_atomic(dst, bytes, len, 0);
        }
        free(bytes);
    }
    return true;
}

static int cmp_str_ptr(const void *a, const void *b)
{
    const char *sa = *(const char *const *)a;
    const char *sb = *(const char *const *)b;
    return strcmp(sa, sb);
}

static bool sync_dir_locked(const char *root,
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
    StrList all_paths = {0};
    StrList ensured_dirs = {0};
    bool ok = false;

    if (!scan_local_recursive(local_dir, "", 0, &locals)) {
        set_error(summary->error, "Could not scan local save directory");
        goto cleanup;
    }
    if (!scan_remote_recursive(cfg, remote_game, "", 0, stop, &remotes, summary->error))
        goto cleanup;
    if (is_stopped(stop) || (locals.count == 0 && remotes.count == 0)) {
        ok = !is_stopped(stop);
        if (!ok) set_error(summary->error, "Sync cancelled");
        goto cleanup;
    }

    for (size_t i = 0; i < locals.count; ++i)
        if (!str_list_add_unique(&all_paths, locals.items[i].rel_path))
            goto oom;
    for (size_t i = 0; i < remotes.count; ++i)
        if (!str_list_add_unique(&all_paths, remotes.items[i].rel_path))
            goto oom;
    if (all_paths.count > 1)
        qsort(all_paths.items, all_paths.count, sizeof(char *), cmp_str_ptr);

    char st_path[WEBDAV_PATH_BUF];
    state_file_path(root, cfg, game_name, st_path);
    load_sync_state(st_path, &records);

    bool state_dirty = false;
    bool backed_up = false;

    for (size_t i = 0; i < all_paths.count; ++i) {
        if (is_stopped(stop)) {
            set_error(summary->error, "Sync cancelled");
            goto cleanup;
        }
        const char *rel = all_paths.items[i];
        const LocalFileEntry *loc = NULL;
        for (size_t j = 0; j < locals.count; ++j) {
            if (!strcmp(locals.items[j].rel_path, rel)) {
                loc = &locals.items[j];
                break;
            }
        }
        const HubWebDavEntry *rem = NULL;
        for (size_t j = 0; j < remotes.count; ++j) {
            if (!strcmp(remotes.items[j].rel_path, rel)) {
                rem = &remotes.items[j];
                break;
            }
        }
        if (mode == HUB_WEBDAV_UPLOAD_ONLY && !loc)
            continue;

        char remote_file[WEBDAV_PATH_BUF];
        if ((size_t)snprintf(remote_file, sizeof(remote_file), "%s/%s", remote_game, rel) >= sizeof(remote_file))
            continue;

        SyncRecord *base = sync_record_find(&records, rel);

        if (loc && rem) {
            size_t loc_len = 0;
            unsigned char *loc_bytes = read_file_all(loc->full_path, &loc_len);
            if (!loc_bytes) {
                summary->skipped++;
                continue;
            }
            char loc_hash[65];
            sha256_hex_bytes(loc_bytes, loc_len, loc_hash);
            bool loc_changed = (!base || strcmp(loc_hash, base->hash) != 0);
            bool rem_unchanged = remote_meta_matches(rem, base);

            if (!loc_changed && rem_unchanged) {
                free(loc_bytes);
                continue;
            }
            if (loc_changed && rem_unchanged) {
                /* Only local changed -> push directly */
                char remote_parent[WEBDAV_PATH_BUF];
                const char *slash = strrchr(remote_file, '/');
                if (slash && (size_t)(slash - remote_file) < sizeof(remote_parent)) {
                    memcpy(remote_parent, remote_file, (size_t)(slash - remote_file));
                    remote_parent[slash - remote_file] = '\0';
                    bool already = false;
                    for (size_t d = 0; d < ensured_dirs.count; ++d)
                        if (!strcmp(ensured_dirs.items[d], remote_parent)) already = true;
                    if (!already) {
                        if (!webdav_ensure_dir(cfg, remote_parent, stop, summary->error)) {
                            free(loc_bytes);
                            goto cleanup;
                        }
                        str_list_add_unique(&ensured_dirs, remote_parent);
                    }
                }
                long code = 0;
                RespHeaders rh;
                bool req_ok = webdav_request(cfg, "PUT", remote_file, false, NULL, "application/octet-stream",
                                             loc_bytes, loc_len, 65536, stop, &code, NULL, &rh, NULL, summary->error);
                free(loc_bytes);
                if (!req_ok)
                    goto cleanup;
                if (code < 200 || code >= 300) {
                    snprintf(summary->error, sizeof(summary->error), "PUT failed (HTTP %ld)", code);
                    goto cleanup;
                }
                SyncRecord *rec = sync_record_upsert(&records, rel);
                if (rec) {
                    snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
                    snprintf(rec->etag, sizeof(rec->etag), "%s", rh.etag);
                    snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rh.last_modified);
                    rec->size = (int64_t)loc_len;
                    rec->has_conflict = false;
                    state_dirty = true;
                }
                summary->pushed++;
                continue;
            }

            /* Download remote file to compare exact SHA-256 */
            long code = 0;
            MemBuf rbuf;
            if (!webdav_request(cfg, "GET", remote_file, false, NULL, NULL, NULL, 0,
                                WEBDAV_MAX_FILE_BYTES, stop, &code, &rbuf, NULL, NULL, summary->error)) {
                free(loc_bytes);
                goto cleanup;
            }
            if (code < 200 || code >= 300) {
                free(loc_bytes);
                free(rbuf.data);
                snprintf(summary->error, sizeof(summary->error), "GET failed (HTTP %ld)", code);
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
                        char cpath[WEBDAV_PATH_BUF];
                        if (make_conflict_path(local_dir, rel, cpath))
                            (void)write_file_atomic(cpath, rbuf.data, rbuf.len, 0);
                        SyncRecord *rec = sync_record_upsert(&records, rel);
                        if (rec) {
                            snprintf(rec->etag, sizeof(rec->etag), "%s", rem->etag);
                            snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rem->last_modified);
                            rec->size = (int64_t)rbuf.len;
                            rec->has_conflict = true;
                            snprintf(rec->conflict_local, sizeof(rec->conflict_local), "%s", loc_hash);
                            snprintf(rec->conflict_remote, sizeof(rec->conflict_remote), "%s", rem_hash);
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
                    if (!backed_up) {
                        if (backup_game) {
                            HubSaveResult bres = {0};
                            (void)hub_save_run(root, backup_game, HUB_SAVE_BACKUP, stop, &bres);
                        } else {
                            (void)backup_local_dir_fallback(root, game_name, &locals);
                        }
                        backed_up = true;
                    }
                    if (!write_file_atomic(loc->full_path, rbuf.data, rbuf.len, 0)) {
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
                        state_dirty = true;
                    }
                    summary->pulled++;
                }
                free(loc_bytes);
                free(rbuf.data);
            } else if (loc_changed) {
                free(rbuf.data);
                char remote_parent[WEBDAV_PATH_BUF];
                const char *slash = strrchr(remote_file, '/');
                if (slash && (size_t)(slash - remote_file) < sizeof(remote_parent)) {
                    memcpy(remote_parent, remote_file, (size_t)(slash - remote_file));
                    remote_parent[slash - remote_file] = '\0';
                    bool already = false;
                    for (size_t d = 0; d < ensured_dirs.count; ++d)
                        if (!strcmp(ensured_dirs.items[d], remote_parent)) already = true;
                    if (!already) {
                        if (!webdav_ensure_dir(cfg, remote_parent, stop, summary->error)) {
                            free(loc_bytes);
                            goto cleanup;
                        }
                        str_list_add_unique(&ensured_dirs, remote_parent);
                    }
                }
                RespHeaders rh;
                bool req_ok = webdav_request(cfg, "PUT", remote_file, false, NULL, "application/octet-stream",
                                             loc_bytes, loc_len, 65536, stop, &code, NULL, &rh, NULL, summary->error);
                free(loc_bytes);
                if (!req_ok)
                    goto cleanup;
                if (code < 200 || code >= 300) {
                    snprintf(summary->error, sizeof(summary->error), "PUT failed (HTTP %ld)", code);
                    goto cleanup;
                }
                SyncRecord *rec = sync_record_upsert(&records, rel);
                if (rec) {
                    snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
                    snprintf(rec->etag, sizeof(rec->etag), "%s", rh.etag);
                    snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rh.last_modified);
                    rec->size = (int64_t)loc_len;
                    rec->has_conflict = false;
                    state_dirty = true;
                }
                summary->pushed++;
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

            char remote_parent[WEBDAV_PATH_BUF];
            const char *slash = strrchr(remote_file, '/');
            if (slash && (size_t)(slash - remote_file) < sizeof(remote_parent)) {
                memcpy(remote_parent, remote_file, (size_t)(slash - remote_file));
                remote_parent[slash - remote_file] = '\0';
                bool already = false;
                for (size_t d = 0; d < ensured_dirs.count; ++d)
                    if (!strcmp(ensured_dirs.items[d], remote_parent)) already = true;
                if (!already) {
                    if (!webdav_ensure_dir(cfg, remote_parent, stop, summary->error)) {
                        free(loc_bytes);
                        goto cleanup;
                    }
                    str_list_add_unique(&ensured_dirs, remote_parent);
                }
            }
            long code = 0;
            RespHeaders rh;
            bool req_ok = webdav_request(cfg, "PUT", remote_file, false, NULL, "application/octet-stream",
                                         loc_bytes, loc_len, 65536, stop, &code, NULL, &rh, NULL, summary->error);
            free(loc_bytes);
            if (!req_ok)
                goto cleanup;
            if (code < 200 || code >= 300) {
                snprintf(summary->error, sizeof(summary->error), "PUT failed (HTTP %ld)", code);
                goto cleanup;
            }
            SyncRecord *rec = sync_record_upsert(&records, rel);
            if (rec) {
                snprintf(rec->hash, sizeof(rec->hash), "%s", loc_hash);
                snprintf(rec->etag, sizeof(rec->etag), "%s", rh.etag);
                snprintf(rec->last_modified, sizeof(rec->last_modified), "%s", rh.last_modified);
                rec->size = (int64_t)loc_len;
                rec->has_conflict = false;
                state_dirty = true;
            }
            summary->pushed++;
        } else if (rem && mode == HUB_WEBDAV_TWO_WAY) {
            char dst[WEBDAV_PATH_BUF];
            if ((size_t)snprintf(dst, sizeof(dst), "%s/%s", local_dir, rel) >= sizeof(dst))
                continue;
            long code = 0;
            MemBuf rbuf;
            if (!webdav_request(cfg, "GET", remote_file, false, NULL, NULL, NULL, 0,
                                WEBDAV_MAX_FILE_BYTES, stop, &code, &rbuf, NULL, NULL, summary->error))
                goto cleanup;
            if (code < 200 || code >= 300) {
                free(rbuf.data);
                snprintf(summary->error, sizeof(summary->error), "GET failed (HTTP %ld)", code);
                goto cleanup;
            }
            if (!write_file_atomic(dst, rbuf.data, rbuf.len, 0)) {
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
                state_dirty = true;
            }
            free(rbuf.data);
            summary->pulled++;
        }
    }

    if (state_dirty)
        save_sync_state(st_path, &records);
    ok = true;
    goto cleanup;

oom:
    set_error(summary->error, "Out of memory");
cleanup:
    str_list_free(&ensured_dirs);
    str_list_free(&all_paths);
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
    bool ok = sync_dir_locked(root, cfg, game_name, local_dir, backup_game, mode, stop, summary);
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
            const char *slash = strrchr(save_path, '/');
            const char *key = slash ? slash + 1 : library->games[i].name;
            if (is_safe_segment(key))
                (void)target_list_add(&targets, &count, &cap, key, save_path, &library->games[i]);
        }
    }

    /* 2. Any populated save directories under <root>/<engine>/saves/ */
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
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode))
                (void)target_list_add(&targets, &count, &cap, names.items[i], full, NULL);
        }
        str_list_free(&names);
    }

    /* 3. Sync each target */
    for (size_t i = 0; i < count; ++i) {
        if (is_stopped(stop)) {
            set_error(summary->error, "Sync cancelled");
            ok = false;
            break;
        }
        HubWebDavSummary part = {0};
        if (!sync_dir_locked(root, cfg, targets[i].name, targets[i].local_dir,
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

    free(targets);
    pthread_mutex_unlock(&sync_mutex);
    hub_socket_release();
    return ok;
}
