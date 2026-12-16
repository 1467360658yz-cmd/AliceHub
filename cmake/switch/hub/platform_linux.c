#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "platform.h"

#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef ALICEHUB_MACOS
#include <mach-o/dyld.h>
#endif

#ifdef ALICEHUB_HUB_APP
#include "hub.h"
#include "fs_util.h"
#include <SDL.h>
#include <curl/curl.h>
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <strings.h>
#include <sys/wait.h>
extern char **environ;
#endif

/* =========================================================================
 * Common path & directory helpers (engine-safe, zero Hub/SDL/curl deps)
 * ========================================================================= */

static bool is_dir(const char *path)
{
    struct stat st;
    return path && *path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool mkdir_p(const char *path)
{
    if (!path || !*path)
        return false;
    char buf[HUB_PATH_SIZE];
    int n = snprintf(buf, sizeof(buf), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(buf))
        return false;
    for (char *p = buf + 1; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buf, 0777) != 0 && errno != EEXIST)
                return false;
            *p = '/';
        }
    }
    if (mkdir(buf, 0777) != 0 && errno != EEXIST)
        return false;
    return is_dir(buf);
}

static void trim_trailing_slashes(char *path)
{
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/')
        path[--len] = '\0';
}

static bool get_exe_dir(char out[HUB_PATH_SIZE])
{
    char exe[HUB_PATH_SIZE];
#ifdef ALICEHUB_MACOS
    char raw_exe[PATH_MAX];
    uint32_t size = (uint32_t)sizeof(raw_exe);
    if (_NSGetExecutablePath(raw_exe, &size) != 0)
        return false;
    char resolved[PATH_MAX];
    if (!realpath(raw_exe, resolved))
        return false;
    size_t rlen = strlen(resolved);
    if (rlen == 0 || rlen >= sizeof(exe))
        return false;
    memcpy(exe, resolved, rlen + 1);
    ssize_t len = (ssize_t)rlen;
#else
    ssize_t len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
#endif
    if (len <= 0 || (size_t)len >= sizeof(exe))
        return false;
    exe[len] = '\0';
    char *slash = strrchr(exe, '/');
    if (!slash)
        return false;
    if (slash == exe)
        slash[1] = '\0';
    else
        *slash = '\0';
    int n = snprintf(out, HUB_PATH_SIZE, "%s", exe);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

static bool get_appimage_dir(char out[HUB_PATH_SIZE])
{
    const char *appimage = getenv("APPIMAGE");
    if (!appimage || appimage[0] != '/')
        return false;
    int n = snprintf(out, HUB_PATH_SIZE, "%s", appimage);
    if (n < 0 || (size_t)n >= HUB_PATH_SIZE)
        return false;
    char *slash = strrchr(out, '/');
    if (!slash)
        return false;
    if (slash == out)
        slash[1] = '\0';
    else
        *slash = '\0';
    return true;
}

/* =========================================================================
 * Engine-usable APIs
 * ========================================================================= */

static pthread_once_t root_once = PTHREAD_ONCE_INIT;
static char resolved_root[HUB_PATH_SIZE];
static bool root_resolve_failed;

static bool normalize_abs_path(const char *raw, char out[HUB_PATH_SIZE])
{
    if (!raw || raw[0] != '/')
        return false;
    const char *segs[256];
    size_t lens[256];
    size_t depth = 0;
    const char *p = raw;
    while (*p) {
        while (*p == '/')
            ++p;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != '/')
            ++p;
        size_t len = (size_t)(p - start);
        if (len == 1 && start[0] == '.')
            continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (depth > 0)
                --depth;
            continue;
        }
        if (depth >= sizeof(segs) / sizeof(*segs))
            return false;
        segs[depth] = start;
        lens[depth] = len;
        ++depth;
    }
    if (depth == 0) {
        out[0] = '/';
        out[1] = '\0';
        return true;
    }
    size_t pos = 0;
    for (size_t i = 0; i < depth; ++i) {
        if (pos + 1 + lens[i] >= HUB_PATH_SIZE)
            return false;
        out[pos++] = '/';
        memcpy(out + pos, segs[i], lens[i]);
        pos += lens[i];
    }
    out[pos] = '\0';
    return true;
}

static bool resolve_absolute_path(const char *input, char out[HUB_PATH_SIZE])
{
    if (!input || !*input)
        return false;
    char raw[PATH_MAX];
    if (input[0] == '/') {
        if ((size_t)snprintf(raw, sizeof(raw), "%s", input) >= sizeof(raw))
            return false;
    } else {
        char cwd[PATH_MAX];
        if (!getcwd(cwd, sizeof(cwd)))
            return false;
        if ((size_t)snprintf(raw, sizeof(raw), "%s/%s", cwd, input) >= sizeof(raw))
            return false;
    }
    char real[PATH_MAX];
    if (realpath(raw, real) && strlen(real) < HUB_PATH_SIZE) {
        strcpy(out, real);
        trim_trailing_slashes(out);
        return true;
    }
    return normalize_abs_path(raw, out);
}

static bool is_owned_private_dir(const char *path, uid_t uid)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return false;
    if (!S_ISDIR(st.st_mode) || st.st_uid != uid)
        return false;
    return chmod(path, 0700) == 0;
}

static bool resolve_private_tmp_root(char out[HUB_PATH_SIZE])
{
    uid_t uid = getuid();
    char candidate[HUB_PATH_SIZE];
    const char *runtime_dir = getenv("XDG_RUNTIME_DIR");
    if (runtime_dir && runtime_dir[0] == '/') {
        struct stat st;
        if (lstat(runtime_dir, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == uid &&
            (size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub", runtime_dir) < sizeof(candidate)) {
            (void)mkdir(candidate, 0700);
            if (is_owned_private_dir(candidate, uid)) {
                strcpy(out, candidate);
                return true;
            }
        }
    }
    if ((size_t)snprintf(candidate, sizeof(candidate), "/tmp/AliceHub-%lu", (unsigned long)uid) < sizeof(candidate)) {
        (void)mkdir(candidate, 0700);
        if (is_owned_private_dir(candidate, uid)) {
            strcpy(out, candidate);
            return true;
        }
    }
    char tmpl[] = "/tmp/AliceHub-XXXXXX";
    char *created = mkdtemp(tmpl);
    if (created && strlen(created) < HUB_PATH_SIZE) {
        (void)chmod(created, 0700);
        strcpy(out, created);
        return true;
    }
    return false;
}

static void resolve_root_once(void)
{
    const char *env_data = getenv("ALICEHUB_DATA_DIR");
    const char *env_root = getenv("ALICEHUB_ROOT");
    const char *override = (env_data && *env_data) ? env_data
                         : (env_root && *env_root) ? env_root : NULL;
    char candidate[HUB_PATH_SIZE];
    char dir[HUB_PATH_SIZE];

    if (override) {
        if (!resolve_absolute_path(override, resolved_root)) {
            root_resolve_failed = true;
            fprintf(stderr, "AliceHub: failed to resolve data directory override '%s'\n", override);
            strcpy(resolved_root, "/nonexistent-alicehub-root");
            return;
        }
    } else if (get_appimage_dir(dir) &&
               (size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub-data", dir) < sizeof(candidate) &&
               is_dir(candidate)) {
        strcpy(resolved_root, candidate);
    } else if (get_exe_dir(dir) &&
               (size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub-data", dir) < sizeof(candidate) &&
               is_dir(candidate)) {
        strcpy(resolved_root, candidate);
    } else {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        if (xdg && xdg[0] == '/' &&
            (size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub", xdg) < sizeof(candidate)) {
            strcpy(resolved_root, candidate);
        } else if (home && home[0] == '/' &&
                   (size_t)snprintf(candidate, sizeof(candidate),
#ifdef ALICEHUB_MACOS
                     "%s/Library/Application Support/AliceHub", home
#else
                     "%s/.local/share/AliceHub", home
#endif
) < sizeof(candidate)) {
            strcpy(resolved_root, candidate);
        } else if (!resolve_private_tmp_root(resolved_root)) {
            root_resolve_failed = true;
            fprintf(stderr, "AliceHub: failed to create a private temporary data directory\n");
            strcpy(resolved_root, "/nonexistent-alicehub-root");
            return;
        }
    }
    trim_trailing_slashes(resolved_root);
    mkdir_p(resolved_root);
}

const char *hub_root(void)
{
    pthread_once(&root_once, resolve_root_once);
    return resolved_root;
}

static pthread_once_t asset_once = PTHREAD_ONCE_INIT;
static char resolved_asset_dir[HUB_PATH_SIZE];

static void resolve_asset_dir_once(void)
{
    const char *env_assets = getenv("ALICEHUB_ASSET_DIR");
    char exe_dir[HUB_PATH_SIZE];
    char candidate[HUB_PATH_SIZE];

    if (env_assets && *env_assets) {
        if (resolve_absolute_path(env_assets, resolved_asset_dir))
            return;
    }
    if (get_exe_dir(exe_dir)) {
#ifdef ALICEHUB_MACOS
        if ((size_t)snprintf(candidate, sizeof(candidate), "%s/../Resources", exe_dir) < sizeof(candidate) && is_dir(candidate)) {
            strcpy(resolved_asset_dir, candidate);
            return;
        }
#endif
        if ((size_t)snprintf(candidate, sizeof(candidate), "%s/../share/alicehub", exe_dir) < sizeof(candidate) &&
            is_dir(candidate)) {
            strcpy(resolved_asset_dir, candidate);
            return;
        }
        if ((size_t)snprintf(candidate, sizeof(candidate), "%s/share/alicehub", exe_dir) < sizeof(candidate) &&
            is_dir(candidate)) {
            strcpy(resolved_asset_dir, candidate);
            return;
        }
    }
    const char *appdir = getenv("APPDIR");
    if (appdir && *appdir &&
        (size_t)snprintf(candidate, sizeof(candidate), "%s/usr/share/alicehub", appdir) < sizeof(candidate) &&
        is_dir(candidate)) {
        strcpy(resolved_asset_dir, candidate);
        return;
    }
    if (get_exe_dir(exe_dir) &&
        (size_t)snprintf(candidate, sizeof(candidate), "%s/../share/alicehub", exe_dir) < sizeof(candidate)) {
        strcpy(resolved_asset_dir, candidate);
    } else {
        strcpy(resolved_asset_dir, "/usr/share/alicehub");
    }
}

static const char *hub_asset_base_dir(void)
{
    pthread_once(&asset_once, resolve_asset_dir_once);
    return resolved_asset_dir;
}

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    if (!out || !rel)
        return false;
    if (!strncmp(rel, "romfs:/", 7))
        rel += 7;
    while (*rel == '/')
        ++rel;
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", hub_asset_base_dir(), rel);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

void hub_report_launch_error(const char *message)
{
    const char *error_file = getenv("ALICEHUB_ERROR_FILE");
    if (!error_file || !*error_file)
        return;
    if (!message)
        message = "Engine startup failed";
    size_t len = strcspn(message, "\r\n");
    FILE *fp = fopen(error_file, "wb");
    if (!fp)
        return;
    if (len)
        fwrite(message, 1, len, fp);
    else
        fputs("Engine startup failed", fp);
    fputc('\n', fp);
    fclose(fp);
}

void alicehub_switch_set_launch_error(const char *message)
{
    hub_report_launch_error(message);
}

uint64_t hub_monotonic_ns(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

/* =========================================================================
 * Hub-only APIs
 * ========================================================================= */

#ifdef ALICEHUB_HUB_APP

static pthread_once_t browse_once = PTHREAD_ONCE_INIT;
static char resolved_browse_root[HUB_PATH_SIZE];

static void resolve_browse_root_once(void)
{
    const char *home = getenv("HOME");
    if (home && home[0] == '/' && strlen(home) < sizeof(resolved_browse_root) && is_dir(home)) {
        strcpy(resolved_browse_root, home);
        trim_trailing_slashes(resolved_browse_root);
    } else {
        strcpy(resolved_browse_root, "/");
    }
}

const char *hub_browse_root(void)
{
    pthread_once(&browse_once, resolve_browse_root_once);
    return resolved_browse_root;
}

bool hub_is_absolute_browse_path(const char *path)
{
    return path && path[0] == '/';
}

bool hub_engine_path(char out[HUB_PATH_SIZE], HubEngine engine)
{
    if (!out || (unsigned)engine >= HUB_ENGINE_COUNT)
        return false;
    char dir[HUB_PATH_SIZE];
    if (!get_exe_dir(dir))
        return false;
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", dir, hub_engines[engine].id);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

const char *hub_platform_badge(void)
{
#ifdef ALICEHUB_MACOS
    return "MACOS HUB";
#else
    return "STEAM DECK HUB";
#endif
}

const char *hub_platform_name(void)
{
#ifdef ALICEHUB_MACOS
    return "macOS";
#else
    return "Steam Deck";
#endif
}

const char *hub_storage_label(void)
{
    return hub_tr("本地存储", "ローカルストレージ", "Local storage");
}

bool hub_socket_acquire(void)
{
    return true;
}

void hub_socket_release(void)
{
}

/* --- Self-contained FIPS 180-4 SHA-256 --- */

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t sha_rotr(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

static void sha256_transform(HubSha256 *ctx, const uint8_t block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = sha_rotr(w[i - 15], 7) ^ sha_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = sha_rotr(w[i - 2], 17) ^ sha_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + sha256_k[i] + w[i];
        uint32_t S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

void hub_sha256_init(HubSha256 *ctx)
{
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->count = 0;
}

void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len)
{
    const uint8_t *p = data;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->count += len;
    if (idx && idx + len >= 64) {
        size_t take = 64 - idx;
        memcpy(ctx->buf + idx, p, take);
        sha256_transform(ctx, ctx->buf);
        p += take;
        len -= take;
        idx = 0;
    }
    while (len >= 64) {
        sha256_transform(ctx, p);
        p += 64;
        len -= 64;
    }
    if (len)
        memcpy(ctx->buf + idx, p, len);
}

void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32])
{
    uint64_t bits = ctx->count * 8u;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->buf[idx++] = 0x80u;
    if (idx > 56) {
        memset(ctx->buf + idx, 0, 64 - idx);
        sha256_transform(ctx, ctx->buf);
        idx = 0;
    }
    memset(ctx->buf + idx, 0, 56 - idx);
    for (int i = 0; i < 8; ++i)
        ctx->buf[56 + i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_transform(ctx, ctx->buf);
    for (int i = 0; i < 8; ++i) {
        hash[i * 4]     = (uint8_t)(ctx->state[i] >> 24);
        hash[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        hash[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        hash[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

bool hub_open_url(const char *url)
{
    return url && *url && SDL_OpenURL(url) == 0;
}

static bool locale_tag_matches(const char *s, size_t len, const char *tag)
{
    size_t tlen = strlen(tag);
    if (len < tlen || strncasecmp(s, tag, tlen) != 0)
        return false;
    if (len == tlen)
        return true;
    char next = s[tlen];
    return next == '_' || next == '-' || next == '.' || next == '@';
}

/* Returns 2 = ZH, 1 = JA, 0 = explicit EN, -2 = unsupported explicit language, -1 = empty/C/POSIX. */
static int parse_locale_token(const char *s, size_t len)
{
    while (len > 0 && (*s == ' ' || *s == '\t')) {
        ++s;
        --len;
    }
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t'))
        --len;
    if (len == 0)
        return -1;
    if (locale_tag_matches(s, len, "C") || locale_tag_matches(s, len, "POSIX"))
        return -1;
    if (locale_tag_matches(s, len, "zh"))
        return 2;
    if (locale_tag_matches(s, len, "ja"))
        return 1;
    if (locale_tag_matches(s, len, "en"))
        return 0;
    return -2;
}

static bool is_strict_c_locale(const char *val)
{
    if (!val)
        return false;
    while (*val == ' ' || *val == '\t')
        ++val;
    size_t len = strlen(val);
    while (len > 0 && (val[len - 1] == ' ' || val[len - 1] == '\t'))
        --len;
    return (len == 1 && (val[0] == 'C' || val[0] == 'c')) ||
           (len == 5 && strncasecmp(val, "POSIX", 5) == 0);
}

static const char *effective_message_locale(void)
{
    const char *vars[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (size_t i = 0; i < sizeof(vars) / sizeof(*vars); ++i) {
        const char *val = getenv(vars[i]);
        if (val && *val)
            return val;
    }
    return NULL;
}

int hub_system_language(void)
{
#ifdef ALICEHUB_MACOS
    /* Finder-launched apps do not inherit shell locale variables. SDL reads
     * the ordered AppleLanguages preference through the native macOS API. */
    SDL_Locale *locales = SDL_GetPreferredLocales();
    if (locales) {
        for (SDL_Locale *locale = locales; locale->language; ++locale) {
            int parsed = parse_locale_token(locale->language, strlen(locale->language));
            if (parsed >= 0) {
                SDL_free(locales);
                return parsed;
            }
        }
        SDL_free(locales);
        return 0;
    }
#endif
    /* GNU gettext disables translations when the effective message locale is strict C/POSIX. */
    if (is_strict_c_locale(effective_message_locale()))
        return 0;

    const char *language = getenv("LANGUAGE");
    if (language && *language) {
        bool saw_explicit = false;
        const char *p = language;
        while (*p) {
            const char *colon = strchr(p, ':');
            size_t len = colon ? (size_t)(colon - p) : strlen(p);
            int parsed = parse_locale_token(p, len);
            if (parsed >= 0)
                return parsed;
            if (parsed == -2)
                saw_explicit = true;
            if (!colon)
                break;
            p = colon + 1;
        }
        if (saw_explicit)
            return 0;
    }
    const char *vars[] = {"LC_ALL", "LC_MESSAGES", "LANG", "LC_CTYPE"};
    for (size_t i = 0; i < sizeof(vars) / sizeof(*vars); ++i) {
        const char *val = getenv(vars[i]);
        if (!val || !*val)
            continue;
        int parsed = parse_locale_token(val, strlen(val));
        if (parsed >= 0)
            return parsed;
        if (parsed == -2)
            return 0;
    }
    return 0;
}

static atomic_int exit_locks;

void hub_exit_lock(void)
{
    atomic_fetch_add(&exit_locks, 1);
}

void hub_exit_unlock(void)
{
    if (atomic_load(&exit_locks) > 0)
        atomic_fetch_sub(&exit_locks, 1);
}

static pthread_mutex_t lifecycle_mutex = PTHREAD_MUTEX_INITIALIZER;
static HubLifecycleNode *lifecycle_head;
static volatile sig_atomic_t quit_signal_received;

static void handle_termination_signal(int sig)
{
    (void)sig;
    quit_signal_received = 1;
}

void hub_platform_install_signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_termination_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
}

bool hub_platform_quit_requested(void)
{
    return quit_signal_received != 0;
}

void hub_lifecycle_register(HubLifecycleNode *node, HubLifecycleCallback cb, void *userdata)
{
    if (!node || !cb)
        return;
    pthread_mutex_lock(&lifecycle_mutex);
    if (!node->registered) {
        node->callback = cb;
        node->userdata = userdata;
        node->next = lifecycle_head;
        lifecycle_head = node;
        node->registered = true;
    }
    pthread_mutex_unlock(&lifecycle_mutex);
}

void hub_lifecycle_unregister(HubLifecycleNode *node)
{
    if (!node)
        return;
    pthread_mutex_lock(&lifecycle_mutex);
    if (node->registered) {
        HubLifecycleNode **curr = &lifecycle_head;
        while (*curr) {
            if (*curr == node) {
                *curr = node->next;
                break;
            }
            curr = &(*curr)->next;
        }
        node->next = NULL;
        node->registered = false;
    }
    pthread_mutex_unlock(&lifecycle_mutex);
}

void hub_lifecycle_notify_exit(void)
{
    HubLifecycleNode *snapshot[32];
    size_t count = 0;
    pthread_mutex_lock(&lifecycle_mutex);
    for (HubLifecycleNode *n = lifecycle_head; n && count < sizeof(snapshot) / sizeof(*snapshot); n = n->next)
        snapshot[count++] = n;
    pthread_mutex_unlock(&lifecycle_mutex);
    for (size_t i = 0; i < count; ++i) {
        if (snapshot[i]->callback)
            snapshot[i]->callback(true, snapshot[i]->userdata);
    }
}

void hub_curl_apply_ca(void *curl_handle)
{
    if (!curl_handle)
        return;
    static const char *const candidates[] = {
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/ssl/ca-bundle.pem",
        "/etc/ssl/cert.pem",
    };
    const char *env_ca = getenv("CURL_CA_BUNDLE");
    if (env_ca && *env_ca && access(env_ca, R_OK) == 0) {
        curl_easy_setopt((CURL *)curl_handle, CURLOPT_CAINFO, env_ca);
        return;
    }
    for (size_t i = 0; i < sizeof(candidates) / sizeof(*candidates); ++i) {
        if (access(candidates[i], R_OK) == 0) {
            curl_easy_setopt((CURL *)curl_handle, CURLOPT_CAINFO, candidates[i]);
            return;
        }
    }
}

bool hub_text_prompt(HubApp *app, const char *header, const char *guide,
                     const char *initial, bool numeric, char *out, size_t cap)
{
    return hub_app_text_prompt_modal(app, header, guide, initial, numeric, out, cap);
}

/* --- Game validation, save dir prep, modifier detection & process launch --- */

static const char *validate_engine_target(HubEngine engine, const char *game_dir,
                                          char target[HUB_PATH_SIZE], bool *uses_dsr)
{
    *uses_dsr = false;
    if (engine == HUB_XSYSTEM4)
        return hub_system4_resolve(game_dir, target, uses_dsr)
            ? NULL : "No readable System 4 launcher or script";

    if ((size_t)snprintf(target, HUB_PATH_SIZE, "%s", game_dir) >= HUB_PATH_SIZE)
        return "Game path is too long";
    DIR *dir = opendir(game_dir);
    if (!dir)
        return "Cannot open the game folder";
    bool found = false;
    for (struct dirent *ent = readdir(dir); ent; ent = readdir(dir)) {
        const char *name = ent->d_name;
        if (engine == HUB_XSYSTEM35) {
            if (strcasecmp(name, "xsystem35.gr") && strcasecmp(name, "adisk.ald")) {
                size_t len = strlen(name);
                size_t suffix = len >= 10 && !strcasecmp(name + len - 8, "_chs.ald") ? 8 : 4;
                if (len < suffix + 2 || strcasecmp(name + len - 4, ".ald") ||
                    toupper((unsigned char)name[len - suffix - 2]) != 'S' ||
                    toupper((unsigned char)name[len - suffix - 1]) < 'A' ||
                    toupper((unsigned char)name[len - suffix - 1]) > 'Z')
                    continue;
            }
        } else {
            if (strcasecmp(name, "ADISK.DAT") && strcasecmp(name, "GDISK.DAT") &&
                strcasecmp(name, "AGAME.DAT"))
                continue;
        }
        char path[768];
        struct stat st;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", game_dir, name) >= sizeof(path) ||
            stat(path, &st) || !S_ISREG(st.st_mode))
            continue;
        FILE *fp = fopen(path, "rb");
        if (!fp)
            continue;
        if (engine == HUB_SYSTEM3) {
            unsigned char header[4];
            if (fread(header, 1, sizeof(header), fp) == sizeof(header)) {
                int link = header[0] | (header[1] << 8);
                int data = header[2] | (header[3] << 8);
                found = link > 0 && data > link && (data - 1) * 256L < st.st_size;
            }
        } else {
            found = fgetc(fp) != EOF;
        }
        fclose(fp);
        if (found)
            break;
    }
    closedir(dir);
    if (found)
        return NULL;
    return engine == HUB_XSYSTEM35
        ? "No readable scenario ALD or xsystem35.gr"
        : "Missing or invalid System 3 scenario disk (ADISK.DAT, GDISK.DAT, or AGAME.DAT)";
}

/* Returns 1 if found, 0 if definitely absent, -1 if directory could not be enumerated. */
static int dir_has_file_icase(const char *dir_path, const char *filename)
{
    DIR *dir = opendir(dir_path);
    if (!dir)
        return -1;
    int found = 0;
    errno = 0;
    for (struct dirent *ent; (ent = readdir(dir)); ) {
        if (strcasecmp(ent->d_name, filename) == 0) {
            found = 1;
            break;
        }
    }
    if (!found && errno != 0)
        found = -1;
    closedir(dir);
    return found;
}

static void migrate_xsystem35_legacy_saves(const char *game_name, const char *game_dir,
                                           const char *save_dir)
{
    char marker_dir[HUB_PATH_SIZE], marker[HUB_PATH_SIZE];
    if ((size_t)snprintf(marker_dir, sizeof(marker_dir), "%s/xsystem35/.legacy-save-migrated",
                         hub_root()) >= sizeof(marker_dir) ||
        (size_t)snprintf(marker, sizeof(marker), "%s/%s", marker_dir, game_name) >= sizeof(marker))
        return;
    if (access(marker, F_OK) == 0)
        return;

    DIR *dir = opendir(game_dir);
    if (!dir)
        return;
    bool all_ok = true;
    for (struct dirent *ent; (ent = readdir(dir)); ) {
        const char *name = ent->d_name;
        if (strlen(name) != 10 || !isalpha((unsigned char)name[0]) ||
            strcasecmp(name + 1, "sleep.asd") != 0)
            continue;
        char src[HUB_PATH_SIZE], dst[HUB_PATH_SIZE];
        struct stat st;
        if ((size_t)snprintf(src, sizeof(src), "%s/%s", game_dir, name) >= sizeof(src) ||
            stat(src, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        char lower_name[12];
        snprintf(lower_name, sizeof(lower_name), "%csleep.asd",
                 (char)tolower((unsigned char)name[0]));
        if ((size_t)snprintf(dst, sizeof(dst), "%s/%s", save_dir, lower_name) >= sizeof(dst)) {
            all_ok = false;
            continue;
        }
        int exists = dir_has_file_icase(save_dir, lower_name);
        if (exists > 0)
            continue;
        if (exists < 0) {
            all_ok = false;
            continue;
        }
        FILE *in = fopen(src, "rb");
        if (!in) {
            all_ok = false;
            continue;
        }
        int fd = open(dst, O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0) {
            int open_err = errno;
            fclose(in);
            if (open_err != EEXIST)
                all_ok = false;
            continue;
        }
        FILE *out = fdopen(fd, "wb");
        if (!out) {
            close(fd);
            unlink(dst);
            fclose(in);
            all_ok = false;
            continue;
        }
        unsigned char buf[8192];
        size_t n;
        bool ok = true;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, n, out) != n) {
                ok = false;
                break;
            }
        }
        if (ferror(in))
            ok = false;
        fclose(in);
        if (fclose(out) != 0)
            ok = false;
        if (!ok) {
            unlink(dst);
            all_ok = false;
        }
    }
    closedir(dir);

    if (all_ok && mkdir_p(marker_dir)) {
        FILE *mf = fopen(marker, "wb");
        if (mf)
            fclose(mf);
    }
}

static bool find_xsystem35_descriptor(const char *game_dir, char out[256])
{
    DIR *dir = opendir(game_dir);
    if (!dir)
        return false;
    bool found = false;
    for (struct dirent *ent; (ent = readdir(dir)); ) {
        if (strcasecmp(ent->d_name, "xsystem35.gr") != 0)
            continue;
        char path[HUB_PATH_SIZE];
        struct stat st;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", game_dir, ent->d_name) < sizeof(path) &&
            stat(path, &st) == 0 && S_ISREG(st.st_mode) &&
            (size_t)snprintf(out, 256, "%s", ent->d_name) < 256) {
            found = true;
            if (strcmp(ent->d_name, "xsystem35.gr") == 0)
                break;
        }
    }
    closedir(dir);
    return found;
}

static bool prepare_linux_save(const HubGame *game, const char *game_dir, const char *target,
                               char save[HUB_PATH_SIZE])
{
    char key[HUB_PATH_SIZE];
    if (game->engine == HUB_XSYSTEM4) {
        if (!hub_system4_save_key(game->name, game_dir, target, key))
            return false;
    } else {
        if ((size_t)snprintf(key, sizeof(key), "%s", game->name) >= sizeof(key))
            return false;
    }
    if ((size_t)snprintf(save, HUB_PATH_SIZE, "%s/%s/saves/%s",
                         hub_root(), hub_engines[game->engine].id, key) >= HUB_PATH_SIZE)
        return false;
    if (!mkdir_p(save) || !hub_save_recover(save) || !mkdir_p(save))
        return false;
    if (game->engine == HUB_XSYSTEM35)
        migrate_xsystem35_legacy_saves(key, game_dir, save);
    return true;
}

static bool contains_icase(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle)
        return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            ++i;
        if (i == nlen)
            return true;
    }
    return false;
}

static bool has_word_icase(const char *hay, const char *word)
{
    if (!hay || !word || !*word)
        return false;
    size_t wlen = strlen(word);
    for (const char *p = hay; *p; ++p) {
        if (p > hay && isalnum((unsigned char)p[-1]))
            continue;
        size_t i = 0;
        while (i < wlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)word[i]))
            ++i;
        if (i == wlen && !isalnum((unsigned char)p[wlen]))
            return true;
    }
    return false;
}

static const char *match_xsystem35_modifier_game(const char *text)
{
    if (!text || !*text)
        return NULL;
    if (contains_icase(text, "kichiku") || strstr(text, "鬼畜王"))
        return "kichikuou";
    if ((contains_icase(text, "kaeru") || contains_icase(text, "panyo") ||
         strstr(text, "かえるにょ") || strstr(text, "ぱにょ") || strstr(text, "青蛙")) &&
        !contains_icase(text, "alice") && !strstr(text, "アリス") &&
        !strstr(text, "国にょ") && !strstr(text, "蛙国") && !strstr(text, "蛙國"))
        return "kaerunyo";
    if ((contains_icase(text, "escalayer") || contains_icase(text, "doki_sa") ||
         strstr(text, "エスカレイヤー") || strstr(text, "超昂")) &&
        !contains_icase(text, "reboot") && !contains_icase(text, "ixseal") &&
        !strstr(text, "エスカレイヤーR") && !strstr(text, "超昂神") &&
        !strstr(text, "超昂閃") && !strstr(text, "超昂闪") && !strstr(text, "超昂大"))
        return "escalayer";
    if (contains_icase(text, "daiakuji") || contains_icase(text, "daiaku") ||
        strstr(text, "大悪司") || strstr(text, "大恶司"))
        return "daiakuji";
    if (contains_icase(text, "rance5d") || contains_icase(text, "rance_5d") ||
        contains_icase(text, "r5d_") ||
        strstr(text, "兰斯5D") || strstr(text, "兰斯5d") ||
        strstr(text, "ランス5D") || strstr(text, "ランス5d"))
        return "rance5d";
    if (contains_icase(text, "tsumamigui2") || contains_icase(text, "tsumamigui_2") ||
        contains_icase(text, "tsumamigui 2") ||
        strstr(text, "妻みぐい2") || strstr(text, "妻みぐい２") ||
        strstr(text, "妻中蜜2") || strstr(text, "妻中蜜２"))
        return "tsumamigui2";
    if ((contains_icase(text, "tsumamigui") || strstr(text, "妻みぐい") || strstr(text, "妻中蜜")) &&
        !contains_icase(text, "tsumamigui2") && !contains_icase(text, "tsumamigui_2") &&
        !contains_icase(text, "tsumamigui 2") &&
        !contains_icase(text, "tsumamigui3") && !contains_icase(text, "tsumamigui_3") &&
        !contains_icase(text, "tsumamigui 3") &&
        !strstr(text, "妻みぐい2") && !strstr(text, "妻みぐい２") &&
        !strstr(text, "妻みぐい3") && !strstr(text, "妻みぐい３") &&
        !strstr(text, "妻中蜜2") && !strstr(text, "妻中蜜２") &&
        !strstr(text, "妻中蜜3") && !strstr(text, "妻中蜜３"))
        return "tsumamigui";
    if ((contains_icase(text, "rance04") || contains_icase(text, "rance_04") ||
         contains_icase(text, "rance4") || contains_icase(text, "rance_4") ||
         contains_icase(text, "rance 4") || contains_icase(text, "ranceiv") ||
         contains_icase(text, "rance iv") || contains_icase(text, "rance_iv") ||
         strstr(text, "兰斯4") || strstr(text, "兰斯04") ||
         strstr(text, "兰斯IV") || strstr(text, "兰斯iv") || strstr(text, "兰斯Ⅳ") ||
         strstr(text, "ランス4") || strstr(text, "ランス04") ||
         strstr(text, "ランスIV") || strstr(text, "ランスiv") || strstr(text, "ランスⅣ")) &&
        !contains_icase(text, "rance41") && !contains_icase(text, "rance42") &&
        !contains_icase(text, "rance_41") && !contains_icase(text, "rance_42") &&
        !contains_icase(text, "rance 41") && !contains_icase(text, "rance 42") &&
        !strstr(text, "兰斯41") && !strstr(text, "兰斯42") &&
        !strstr(text, "ランス41") && !strstr(text, "ランス42") &&
        !contains_icase(text, "4.1") && !contains_icase(text, "4.2") &&
        !contains_icase(text, "4_1") && !contains_icase(text, "4_2") &&
        !strstr(text, "４．１") && !strstr(text, "４．２") &&
        !contains_icase(text, "opt") && !contains_icase(text, "hint") &&
        !contains_icase(text, "5d"))
        return "rance04";
    if ((contains_icase(text, "tt2sa") || contains_icase(text, "toushin2") ||
         contains_icase(text, "toushin_2") || contains_icase(text, "toushin 2") ||
         contains_icase(text, "toushintoshi2") ||
         strstr(text, "闘神都市2") || strstr(text, "闘神都市２") || contains_icase(text, "闘神都市ii") ||
         strstr(text, "斗神都市2") || strstr(text, "斗神都市２") || contains_icase(text, "斗神都市ii")) &&
        !contains_icase(text, "toushin2sp") && !contains_icase(text, "toushin2_sp") &&
        !contains_icase(text, "toushin2-sp") && !contains_icase(text, "toushin 2 sp") &&
        !contains_icase(text, "2sp") && !contains_icase(text, "toushin2gd") &&
        !contains_icase(text, "toushin2_gd") && !contains_icase(text, "soshite") &&
        !strstr(text, "そして") && !strstr(text, "然后") && !strstr(text, "然後") &&
        !contains_icase(text, "iii"))
        return "toushin2";
    if ((contains_icase(text, "toushinsa") || contains_icase(text, "toushin1") ||
         contains_icase(text, "toushin_1") || contains_icase(text, "toushin 1") ||
         contains_icase(text, "toushintoshi") ||
         strstr(text, "闘神都市") || strstr(text, "斗神都市")) &&
        !contains_icase(text, "toushin2") && !contains_icase(text, "toushin_2") &&
        !contains_icase(text, "toushin 2") && !contains_icase(text, "toushin3") &&
        !contains_icase(text, "toushin_3") && !contains_icase(text, "toushin 3") &&
        !contains_icase(text, "tt2sa") && !contains_icase(text, "soshite") &&
        !contains_icase(text, "hint") &&
        !strstr(text, "2") && !strstr(text, "２") &&
        !strstr(text, "3") && !strstr(text, "３") &&
        !contains_icase(text, "ii") && !contains_icase(text, "iii"))
        return "toushin1";
    if (contains_icase(text, "onlyyourecross") || contains_icase(text, "onlyyou_recross") ||
        contains_icase(text, "recross") || contains_icase(text, "re-cross") ||
        contains_icase(text, "オンリーsa") ||
        strstr(text, "リ・クルス") || strstr(text, "リクルス"))
        return "onlyyourecross";
    if ((contains_icase(text, "pastelchime") || contains_icase(text, "pastel_chime") ||
         contains_icase(text, "pastel chime") || contains_icase(text, "ぱすてるsa") ||
         strstr(text, "ぱすてるチャイム") || strstr(text, "パステルチャイム") ||
         strstr(text, "粉彩铃音") || strstr(text, "帕斯蒂尔的铃音")) &&
        !contains_icase(text, "continue") && !contains_icase(text, "cpp") &&
        !contains_icase(text, "c++") && !strstr(text, "++") &&
        !contains_icase(text, "bind") &&
        !strstr(text, "2") && !strstr(text, "２") &&
        !strstr(text, "3") && !strstr(text, "３"))
        return "pastelchime";
    if ((has_word_icase(text, "dalk") || contains_icase(text, "dalk_sa") ||
         contains_icase(text, "dalk_base") || strstr(text, "ダルク")) &&
        !contains_icase(text, "gaiden") && !contains_icase(text, "hint") &&
        !strstr(text, "外伝") && !strstr(text, "外传") && !strstr(text, "外傳"))
        return "dalk";
    if (contains_icase(text, "oudouyuusha") || contains_icase(text, "oudou_yuusha") ||
        contains_icase(text, "oudou") || contains_icase(text, "王道sa") ||
        strstr(text, "王道勇者"))
        return "oudouyuusha";
    return NULL;
}

static const char *resolve_xsystem35_modifier_game(const char *game_dir, char buf[64])
{
    char marker[HUB_PATH_SIZE];
    if ((size_t)snprintf(marker, sizeof(marker), "%s/.alicehub-online-v1", game_dir) < sizeof(marker)) {
        FILE *fp = fopen(marker, "rb");
        if (fp) {
            size_t n = fread(buf, 1, 63, fp);
            fclose(fp);
            buf[n] = '\0';
            buf[strcspn(buf, "\r\n")] = '\0';
            if (buf[0])
                return buf;
        }
    }
    const char *base = strrchr(game_dir, '/');
    const char *matched = match_xsystem35_modifier_game(base ? base + 1 : game_dir);
    if (matched)
        return matched;
    DIR *dir = opendir(game_dir);
    if (!dir)
        return NULL;
    for (struct dirent *ent; (ent = readdir(dir)); ) {
        matched = match_xsystem35_modifier_game(ent->d_name);
        if (matched)
            break;
    }
    closedir(dir);
    return matched;
}

typedef struct {
    const char *key;
    const char *value; /* NULL means unset */
} EnvOverride;

/* Strip Steam's gameoverlayrenderer.so entries from LD_PRELOAD while preserving
 * any other preload libraries (glibc ld.so splits LD_PRELOAD on ':' and spaces).
 * Steam's overlay hooks GLX/EGL and can SIGSEGV on native OpenGL ES 3.0 contexts
 * (xsystem4 on Steam Deck Gaming Mode, where Gamescope provides the overlay). */
static bool strip_steam_overlay_preload(const char *preload, char *out, size_t cap)
{
    if (!out || !cap)
        return false;
    out[0] = '\0';
    if (!preload || !*preload)
        return false;
    bool removed = false;
    size_t pos = 0;
    const char *p = preload;
    while (*p) {
        while (*p == ':' || *p == ' ' || *p == '\t')
            ++p;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != ':' && *p != ' ' && *p != '\t')
            ++p;
        size_t len = (size_t)(p - start);
        const char *base = start;
        for (size_t i = 0; i < len; ++i) {
            if (start[i] == '/')
                base = start + i + 1;
        }
        size_t base_len = (size_t)((start + len) - base);
        if (base_len == strlen("gameoverlayrenderer.so") &&
            memcmp(base, "gameoverlayrenderer.so", base_len) == 0) {
            removed = true;
            continue;
        }
        size_t need = (pos ? 1u : 0u) + len;
        if (pos + need >= cap)
            continue;
        if (pos)
            out[pos++] = ':';
        memcpy(out + pos, start, len);
        pos += len;
        out[pos] = '\0';
    }
    return removed;
}

static char **build_child_envp(const EnvOverride *overrides, size_t count)
{
    size_t existing = 0;
    if (environ) {
        while (environ[existing])
            ++existing;
    }
    char **envp = calloc(existing + count + 1, sizeof(*envp));
    if (!envp)
        return NULL;
    size_t out = 0;
    for (size_t i = 0; i < existing; ++i) {
        const char *entry = environ[i];
        const char *eq = strchr(entry, '=');
        size_t klen = eq ? (size_t)(eq - entry) : strlen(entry);
        bool overridden = false;
        for (size_t j = 0; j < count; ++j) {
            if (strlen(overrides[j].key) == klen && memcmp(entry, overrides[j].key, klen) == 0) {
                overridden = true;
                break;
            }
        }
        if (!overridden) {
            envp[out] = strdup(entry);
            if (!envp[out])
                goto fail;
            ++out;
        }
    }
    for (size_t j = 0; j < count; ++j) {
        if (!overrides[j].value)
            continue;
        size_t need = strlen(overrides[j].key) + 1 + strlen(overrides[j].value) + 1;
        char *kv = malloc(need);
        if (!kv)
            goto fail;
        snprintf(kv, need, "%s=%s", overrides[j].key, overrides[j].value);
        envp[out++] = kv;
    }
    envp[out] = NULL;
    return envp;
fail:
    for (size_t i = 0; i < out; ++i)
        free(envp[i]);
    free(envp);
    return NULL;
}

static void free_child_envp(char **envp)
{
    if (!envp)
        return;
    for (size_t i = 0; envp[i]; ++i)
        free(envp[i]);
    free(envp);
}

static const char *optional_asset(char out[HUB_PATH_SIZE], const char *rel, const char *alt_rel)
{
    if (rel && hub_asset_path(out, rel) && access(out, R_OK) == 0)
        return out;
    if (alt_rel && hub_asset_path(out, alt_rel) && access(out, R_OK) == 0)
        return out;
    return NULL;
}

static void write_child_exec_error(const char *err_file, const char *msg)
{
    if (!err_file || !*err_file || !msg)
        return;
    int fd = open(err_file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return;
    size_t len = strlen(msg);
    while (len) {
        ssize_t w = write(fd, msg, len);
        if (w <= 0)
            break;
        msg += w;
        len -= (size_t)w;
    }
    (void)write(fd, "\n", 1);
    close(fd);
}

bool hub_launch_game(HubApp *app, const HubGame *game, char error[160])
{
    error[0] = '\0';
    (void)hub_root();
    if (root_resolve_failed) {
        snprintf(error, 160, "Failed to resolve AliceHub data directory");
        return false;
    }
    char engine_bin[HUB_PATH_SIZE] = {0};
    if (!hub_engine_path(engine_bin, game->engine) || access(engine_bin, X_OK) != 0) {
        snprintf(error, 160, "Engine executable not found: %.120s",
                 engine_bin[0] ? engine_bin : hub_engines[game->engine].id);
        return false;
    }
    char game_dir[HUB_PATH_SIZE], target[HUB_PATH_SIZE], save[HUB_PATH_SIZE];
    if (!hub_game_path(hub_root(), game, game_dir)) {
        snprintf(error, 160, "Game path is too long");
        return false;
    }
    bool uses_dsr = false;
    const char *reason = validate_engine_target(game->engine, game_dir, target, &uses_dsr);
    if (reason) {
        snprintf(error, 160, "%s", reason);
        return false;
    }
    if (!prepare_linux_save(game, game_dir, target, save)) {
        snprintf(error, 160, "Cannot create a writable save folder");
        return false;
    }

    char err_file[HUB_PATH_SIZE];
    if ((size_t)snprintf(err_file, sizeof(err_file), "%s/.launch-error-%ld",
                         hub_root(), (long)getpid()) >= sizeof(err_file)) {
        snprintf(error, 160, "Data directory path is too long");
        return false;
    }
    unlink(err_file);

    char xs4_home[HUB_PATH_SIZE];
    snprintf(xs4_home, sizeof(xs4_home), "%s/xsystem4", hub_root());
    mkdir_p(xs4_home);
    char xs4_mod_cfg[HUB_PATH_SIZE];
    bool has_xs4_mod_cfg =
        (size_t)snprintf(xs4_mod_cfg, sizeof(xs4_mod_cfg), "%s/modifier_config.json", xs4_home) < sizeof(xs4_mod_cfg);

    char xs4_gothic[HUB_PATH_SIZE], xs4_mincho[HUB_PATH_SIZE], xs4_fallback[HUB_PATH_SIZE];
    char xs35_sf[HUB_PATH_SIZE], xs35_gothic[HUB_PATH_SIZE], xs35_mincho[HUB_PATH_SIZE], xs35_fallback[HUB_PATH_SIZE];
    char mod_game_buf[64] = {0};
    const char *mod_game = game->engine == HUB_XSYSTEM35
        ? resolve_xsystem35_modifier_game(game_dir, mod_game_buf) : NULL;

    char filtered_preload[4096] = {0};
    bool override_preload = false;
    if (game->engine == HUB_XSYSTEM4) {
        const char *keep_overlay = getenv("ALICEHUB_KEEP_STEAM_OVERLAY");
        if (!keep_overlay || strcmp(keep_overlay, "1") != 0) {
            const char *cur_preload = getenv("LD_PRELOAD");
            if (cur_preload && strip_steam_overlay_preload(cur_preload, filtered_preload, sizeof(filtered_preload)))
                override_preload = true;
        }
    }

    HubSettings settings = {0};
    hub_settings_load(hub_root(), &settings);
    char target_fps_str[16] = {0};
    if (settings.target_fps > 0)
        snprintf(target_fps_str, sizeof(target_fps_str), "%d", settings.target_fps);
    const char *force_vsync = settings.vsync_mode == HUB_VSYNC_ON ? "on"
                            : settings.vsync_mode == HUB_VSYNC_OFF ? "off" : NULL;

    HubUpscalingConfig upscaler = hub_game_upscaler_config_get(game_dir);
    char up_strength[16] = {0}, up_deblur[16] = {0}, up_edge[16] = {0}, up_soft[16] = {0};
    char up_vibrance[16] = {0}, up_gamma[16] = {0}, up_min_scale[16] = {0};
    const char *up_anti_ring = NULL;
    if (upscaler.mode != HUB_UPSCALER_DEFAULT) {
        if (hub_upscaler_supports_strength(upscaler.mode))
            snprintf(up_strength, sizeof(up_strength), "%d", upscaler.strength);
        if (hub_upscaler_supports_deblur(upscaler.mode))
            snprintf(up_deblur, sizeof(up_deblur), "%d", upscaler.deblur);
        if (hub_upscaler_supports_edge_threshold(upscaler.mode))
            snprintf(up_edge, sizeof(up_edge), "%d", upscaler.edge_threshold);
        if (hub_upscaler_supports_softness(upscaler.mode))
            snprintf(up_soft, sizeof(up_soft), "%d", upscaler.softness);
        if (hub_upscaler_supports_anti_ring(upscaler.mode))
            up_anti_ring = upscaler.anti_ring ? "1" : "0";
        snprintf(up_vibrance, sizeof(up_vibrance), "%d", upscaler.vibrance);
        snprintf(up_gamma, sizeof(up_gamma), "%d", upscaler.gamma_pct);
        snprintf(up_min_scale, sizeof(up_min_scale), "%d", upscaler.min_scale_pct);
    }

    const char *asset_dir = hub_asset_base_dir();
    char xs35_font_scale[16] = {0};
    if (game->engine == HUB_XSYSTEM35) {
        int font_scale = hub_game_font_scale_get(game_dir);
        if (font_scale != HUB_FONT_SCALE_DEFAULT)
            snprintf(xs35_font_scale, sizeof(xs35_font_scale), "%d", font_scale);
    }
    char audio_mixer_env[64] = {0};
    if (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35) {
        HubAudioMixerConfig audio_mixer = hub_game_audio_mixer_get(game_dir);
        if (!hub_audio_mixer_is_default(&audio_mixer)) {
            snprintf(audio_mixer_env, sizeof(audio_mixer_env), "%d,%d,%d,%d,%u",
                     audio_mixer.master_pct, audio_mixer.bgm_pct,
                     audio_mixer.se_pct, audio_mixer.voice_pct, audio_mixer.mute_mask);
        }
    }
    HubSettings hub_cfg = {0};
    (void)hub_settings_load(hub_root(), &hub_cfg);
    char shader_cache_dir[HUB_PATH_SIZE] = {0};
    bool shader_cache_on = (game->engine == HUB_XSYSTEM4) && !hub_cfg.shader_cache_disabled &&
                           hub_shader_cache_dir(hub_root(), shader_cache_dir);
    const char *shader_cache_env = (game->engine == HUB_XSYSTEM4)
        ? (hub_cfg.shader_cache_disabled ? "0" : "1") : NULL;
    const EnvOverride overrides[] = {
        {"ALICEHUB_ROOT", hub_root()},
        {"ALICEHUB_ASSET_DIR", asset_dir},
        {"ALICEHUB_GAME_DIR", game_dir},
        {"ALICEHUB_UPSCALER", hub_upscaler_value(upscaler.mode)},
        {"ALICEHUB_UPSCALER_STRENGTH", up_strength[0] ? up_strength : NULL},
        {"ALICEHUB_UPSCALER_DEBLUR", up_deblur[0] ? up_deblur : NULL},
        {"ALICEHUB_UPSCALER_EDGE_THRESHOLD", up_edge[0] ? up_edge : NULL},
        {"ALICEHUB_UPSCALER_SOFTNESS", up_soft[0] ? up_soft : NULL},
        {"ALICEHUB_UPSCALER_ANTI_RING", up_anti_ring},
        {"ALICEHUB_UPSCALER_VIBRANCE", up_vibrance[0] ? up_vibrance : NULL},
        {"ALICEHUB_UPSCALER_GAMMA", up_gamma[0] ? up_gamma : NULL},
        {"ALICEHUB_UPSCALER_MIN_SCALE", up_min_scale[0] ? up_min_scale : NULL},
        {"ALICEHUB_ERROR_FILE", err_file},
        {"XSYSTEM4_HOME", xs4_home},
        {"XSYS4_MOD_CONFIG_FILE", has_xs4_mod_cfg ? xs4_mod_cfg : NULL},
        {"XSYS4_DATA_DIR", asset_dir},
        {"XSYSTEM4_FONT_GOTHIC", optional_asset(xs4_gothic, "fonts/VL-Gothic-Regular.ttf", NULL)},
        {"XSYSTEM4_FONT_MINCHO", optional_asset(xs4_mincho, "fonts/HanaMinA.ttf", "fonts/HanaMinA.ttf.gz")},
        {"XSYSTEM4_FONT_FALLBACK", optional_asset(xs4_fallback, "fonts/HanaMinA.ttf", "fonts/HanaMinA.ttf.gz")},
        {"XSYSTEM35_SOUNDFONT", optional_asset(xs35_sf, "soundfonts/TimGM6mb.sf2", NULL)},
        {"XSYSTEM35_FONT_GOTHIC", optional_asset(xs35_gothic, "fonts/MTLc3m.ttf", "fonts/VL-Gothic-Regular.ttf")},
        {"XSYSTEM35_FONT_MINCHO", optional_asset(xs35_mincho, "fonts/mincho.ttf", "fonts/HanaMinA.ttf")},
        {"XSYSTEM35_FONT_FALLBACK", optional_asset(xs35_fallback, "fonts/HanaMinA.ttf", "fonts/HanaMinA.ttf.gz")},
        {"XSYSTEM35_MODIFIER_GAME", (mod_game && *mod_game) ? mod_game : NULL},
        {"XSYS35_FONT_SCALE", xs35_font_scale[0] ? xs35_font_scale : NULL},
        {"ALICEHUB_AUDIO_MIXER", audio_mixer_env[0] ? audio_mixer_env : NULL},
        {"ALICEHUB_SYSTEM3_DATA_DIR", asset_dir},
        {"ALICEHUB_TARGET_FPS", target_fps_str[0] ? target_fps_str : NULL},
        {"ALICEHUB_FORCE_VSYNC", force_vsync},
        {"ALICEHUB_SHADER_CACHE", shader_cache_env},
        {"ALICEHUB_SHADER_CACHE_DIR", shader_cache_on ? shader_cache_dir : NULL},
        {"LD_PRELOAD", filtered_preload[0] ? filtered_preload : NULL},
    };
    size_t override_count = sizeof(overrides) / sizeof(*overrides) - (override_preload ? 0u : 1u);
    char **child_envp = build_child_envp(overrides, override_count);
    if (!child_envp) {
        snprintf(error, 160, "Out of memory preparing engine environment");
        return false;
    }

    char literal_save[HUB_PATH_SIZE + 2];
    snprintf(literal_save, sizeof(literal_save), "%s/", save);
    char xs35_gr_name[256] = {0};
    const char *enc = (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35)
        ? hub_text_encoding_cli(hub_game_encoding_get(game_dir)) : NULL;
    char *argv_buf[12] = {0};
    if (game->engine == HUB_XSYSTEM4) {
        int argc_out = 0;
        argv_buf[argc_out++] = engine_bin;
        argv_buf[argc_out++] = "--save-folder";
        argv_buf[argc_out++] = save;
        argv_buf[argc_out++] = "--save-format=rsm";
        argv_buf[argc_out++] = "--joypad";
        if (enc) {
            argv_buf[argc_out++] = "--encoding";
            argv_buf[argc_out++] = (char *)enc;
        }
        argv_buf[argc_out++] = target;
        argv_buf[argc_out] = NULL;
    } else if (game->engine == HUB_XSYSTEM35) {
        int argc_out = 0;
        argv_buf[argc_out++] = engine_bin;
        argv_buf[argc_out++] = "-gamedir";
        argv_buf[argc_out++] = target;
        argv_buf[argc_out++] = "-savedir";
        argv_buf[argc_out++] = save;
        if (find_xsystem35_descriptor(game_dir, xs35_gr_name)) {
            argv_buf[argc_out++] = "-gamefile";
            argv_buf[argc_out++] = xs35_gr_name;
        }
        if (enc) {
            argv_buf[argc_out++] = "-encoding";
            argv_buf[argc_out++] = (char *)enc;
        }
        argv_buf[argc_out] = NULL;
    } else {
        argv_buf[0] = engine_bin;
        argv_buf[1] = "-gamedir";
        argv_buf[2] = target;
        argv_buf[3] = "-savedir";
        argv_buf[4] = literal_save;
        argv_buf[5] = NULL;
    }

    hub_app_suspend_for_child(app);

    pid_t pid = fork();
    if (pid < 0) {
        free_child_envp(child_envp);
        hub_app_resume_from_child(app);
        snprintf(error, 160, "Could not spawn engine process");
        return false;
    }
    if (pid == 0) {
        signal(SIGINT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        execve(engine_bin, argv_buf, child_envp);
        write_child_exec_error(err_file, "Failed to execute engine binary");
        _exit(127);
    }

    free_child_envp(child_envp);

    int status = 0;
    bool terminated_by_hub = false;
    for (;;) {
        if (hub_platform_quit_requested()) {
            terminated_by_hub = true;
            kill(pid, SIGTERM);
            bool reaped = false;
            for (int i = 0; i < 40; ++i) {
                pid_t wr = waitpid(pid, &status, WNOHANG);
                if (wr == pid) {
                    reaped = true;
                    break;
                }
                if (wr < 0 && errno != EINTR) {
                    status = -1;
                    reaped = true;
                    break;
                }
                struct timespec ts = {0, 50 * 1000 * 1000};
                nanosleep(&ts, NULL);
            }
            if (!reaped) {
                kill(pid, SIGKILL);
                while (waitpid(pid, &status, 0) < 0) {
                    if (errno != EINTR) {
                        status = -1;
                        break;
                    }
                }
            }
            break;
        }
        pid_t r = waitpid(pid, &status, 0);
        if (r == pid)
            break;
        if (r < 0 && errno == EINTR)
            continue;
        status = -1;
        break;
    }

    if (terminated_by_hub) {
        unlink(err_file);
        return true;
    }

    hub_app_resume_from_child(app);

    bool has_error = false;
    FILE *ef = fopen(err_file, "rb");
    if (ef) {
        size_t n = fread(error, 1, 159, ef);
        fclose(ef);
        error[n] = '\0';
        error[strcspn(error, "\r\n")] = '\0';
        has_error = error[0] != '\0';
    }
    unlink(err_file);

    if (has_error)
        return false;
    if (status < 0) {
        snprintf(error, 160, "Lost contact with engine process");
        return false;
    }
    if (WIFSIGNALED(status)) {
        snprintf(error, 160, "%s terminated by signal %d",
                 hub_engines[game->engine].label, WTERMSIG(status));
        return false;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
        snprintf(error, 160, "%s exited with status %d",
                 hub_engines[game->engine].label, WEXITSTATUS(status));
        return false;
    }
    return true;
}

#endif /* ALICEHUB_HUB_APP */
