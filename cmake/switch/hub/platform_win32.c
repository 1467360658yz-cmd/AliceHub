#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include "platform.h"

#include <ctype.h>
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef ALICEHUB_HUB_APP
#include "hub.h"
#include "fs_util.h"
#include <SDL.h>
#include <curl/curl.h>
#include <dirent.h>
#include <stdatomic.h>
#include <strings.h>
#endif

/* =========================================================================
 * UTF-8 <-> UTF-16 & Windows POSIX compatibility helpers
 * ========================================================================= */

static wchar_t *utf8_to_wide(const char *s)
{
    if (!s)
        return NULL;
    int needed = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (needed <= 0)
        return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)needed * sizeof(wchar_t));
    if (!w)
        return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, s, -1, w, needed) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

static bool wide_to_utf8(const wchar_t *w, char *out, size_t cap)
{
    if (!w || !out || cap == 0)
        return false;
    int needed = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (needed <= 0 || (size_t)needed > cap)
        return false;
    return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)cap, NULL, NULL) > 0;
}

static void normalize_slashes(char *path)
{
    if (!path)
        return;
    for (char *p = path; *p; ++p) {
        if (*p == '\\')
            *p = '/';
    }
}

static void trim_trailing_slashes(char *path)
{
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/') {
        if (len == 3 && isalpha((unsigned char)path[0]) && path[1] == ':')
            break;
        path[--len] = '\0';
    }
}

static int win32_err_to_errno(DWORD err)
{
    switch (err) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
        return ENOENT;
    case ERROR_ACCESS_DENIED:
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
        return EACCES;
    case ERROR_ALREADY_EXISTS:
    case ERROR_FILE_EXISTS:
        return EEXIST;
    case ERROR_NOT_SAME_DEVICE:
        return EXDEV;
    case ERROR_DIR_NOT_EMPTY:
        return ENOTEMPTY;
    case ERROR_DISK_FULL:
        return ENOSPC;
    case ERROR_FILENAME_EXCED_RANGE:
        return ENAMETOOLONG;
    default:
        return EIO;
    }
}

int hub_win32_lstat(const char *path, struct stat *st)
{
    if (!path || !*path || !st) {
        errno = EINVAL;
        return -1;
    }
    char cleaned[HUB_PATH_SIZE];
    int n = snprintf(cleaned, sizeof(cleaned), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(cleaned)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    normalize_slashes(cleaned);
    trim_trailing_slashes(cleaned);

    wchar_t *wpath = utf8_to_wide(cleaned);
    if (!wpath) {
        errno = ENOMEM;
        return -1;
    }
    DWORD attrs = GetFileAttributesW(wpath);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        free(wpath);
        errno = win32_err_to_errno(err);
        return -1;
    }
    memset(st, 0, sizeof(*st));
    struct _stat64 tmp;
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        if (_wstat64(wpath, &tmp) == 0) {
            st->st_dev = tmp.st_dev;
            st->st_ino = tmp.st_ino;
            st->st_nlink = tmp.st_nlink;
            st->st_uid = tmp.st_uid;
            st->st_gid = tmp.st_gid;
            st->st_rdev = tmp.st_rdev;
            st->st_atime = tmp.st_atime;
            st->st_mtime = tmp.st_mtime;
            st->st_ctime = tmp.st_ctime;
        }
        st->st_mode = (mode_t)(S_IFLNK | 0777);
        free(wpath);
        return 0;
    }
    int rc = _wstat64(wpath, &tmp);
    free(wpath);
    if (rc != 0)
        return -1;
    st->st_dev = tmp.st_dev;
    st->st_ino = tmp.st_ino;
    st->st_mode = tmp.st_mode;
    st->st_nlink = tmp.st_nlink;
    st->st_uid = tmp.st_uid;
    st->st_gid = tmp.st_gid;
    st->st_rdev = tmp.st_rdev;
    st->st_size = tmp.st_size;
    st->st_atime = tmp.st_atime;
    st->st_mtime = tmp.st_mtime;
    st->st_ctime = tmp.st_ctime;
    return 0;
}

int hub_win32_unlink(const char *path)
{
    if (!path || !*path) {
        errno = EINVAL;
        return -1;
    }
    char cleaned[HUB_PATH_SIZE];
    int n = snprintf(cleaned, sizeof(cleaned), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(cleaned)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    normalize_slashes(cleaned);
    trim_trailing_slashes(cleaned);

    wchar_t *wpath = utf8_to_wide(cleaned);
    if (!wpath) {
        errno = ENOMEM;
        return -1;
    }
    DWORD attrs = GetFileAttributesW(wpath);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        free(wpath);
        errno = win32_err_to_errno(err);
        return -1;
    }
    BOOL ok;
    if ((attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ==
        (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) {
        ok = RemoveDirectoryW(wpath);
    } else {
        ok = DeleteFileW(wpath);
    }
    if (!ok) {
        DWORD err = GetLastError();
        free(wpath);
        errno = win32_err_to_errno(err);
        return -1;
    }
    free(wpath);
    return 0;
}

int hub_win32_rename(const char *oldpath, const char *newpath)
{
    if (!oldpath || !newpath) {
        errno = EINVAL;
        return -1;
    }
    wchar_t *wold = utf8_to_wide(oldpath);
    wchar_t *wnew = utf8_to_wide(newpath);
    if (!wold || !wnew) {
        free(wold);
        free(wnew);
        errno = ENOMEM;
        return -1;
    }
    BOOL ok = MoveFileExW(wold, wnew, MOVEFILE_REPLACE_EXISTING);
    if (!ok) {
        DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED || err == ERROR_ALREADY_EXISTS) {
            DWORD attrs = GetFileAttributesW(wnew);
            if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY) &&
                (attrs & FILE_ATTRIBUTE_READONLY)) {
                SetFileAttributesW(wnew, attrs & ~FILE_ATTRIBUTE_READONLY);
                ok = MoveFileExW(wold, wnew, MOVEFILE_REPLACE_EXISTING);
                if (!ok)
                    err = GetLastError();
            }
        }
        if (!ok) {
            errno = win32_err_to_errno(err);
            free(wold);
            free(wnew);
            return -1;
        }
    }
    free(wold);
    free(wnew);
    return 0;
}

char *hub_win32_realpath(const char *path, char *resolved)
{
    if (!path || !*path) {
        errno = EINVAL;
        return NULL;
    }
    wchar_t *wpath = utf8_to_wide(path);
    if (!wpath) {
        errno = ENOMEM;
        return NULL;
    }
    wchar_t wfull[MAX_PATH * 4];
    DWORD len = GetFullPathNameW(wpath, (DWORD)(sizeof(wfull) / sizeof(wfull[0])), wfull, NULL);
    free(wpath);
    if (len == 0 || len >= sizeof(wfull) / sizeof(wfull[0])) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    if (GetFileAttributesW(wfull) == INVALID_FILE_ATTRIBUTES) {
        errno = ENOENT;
        return NULL;
    }
    char utf8[HUB_PATH_SIZE];
    if (!wide_to_utf8(wfull, utf8, sizeof(utf8))) {
        errno = ENAMETOOLONG;
        return NULL;
    }
    normalize_slashes(utf8);
    trim_trailing_slashes(utf8);
    if (resolved) {
        strcpy(resolved, utf8);
        return resolved;
    }
    size_t sz = strlen(utf8) + 1;
    char *dup = (char *)malloc(sz);
    if (!dup) {
        errno = ENOMEM;
        return NULL;
    }
    memcpy(dup, utf8, sz);
    return dup;
}

int hub_win32_statvfs(const char *path, struct hub_win32_statvfs *out)
{
    if (!path || !*path || !out) {
        errno = EINVAL;
        return -1;
    }
    wchar_t *wpath = utf8_to_wide(path);
    if (!wpath) {
        errno = ENOMEM;
        return -1;
    }
    ULARGE_INTEGER avail = {0}, total = {0}, free_bytes = {0};
    BOOL ok = GetDiskFreeSpaceExW(wpath, &avail, &total, &free_bytes);
    DWORD err = ok ? 0 : GetLastError();
    free(wpath);
    if (!ok) {
        errno = win32_err_to_errno(err);
        return -1;
    }
    out->f_bsize = 1;
    out->f_frsize = 1;
    out->f_blocks = total.QuadPart;
    out->f_bavail = avail.QuadPart;
    return 0;
}

/* =========================================================================
 * Common path & directory helpers (engine-safe, zero Hub/SDL/curl deps)
 * ========================================================================= */

static bool is_dir(const char *path)
{
    if (!path || !*path)
        return false;
    wchar_t *wpath = utf8_to_wide(path);
    if (!wpath)
        return false;
    DWORD attrs = GetFileAttributesW(wpath);
    free(wpath);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static bool file_exists_w(const char *path)
{
    if (!path || !*path)
        return false;
    wchar_t *wpath = utf8_to_wide(path);
    if (!wpath)
        return false;
    DWORD attrs = GetFileAttributesW(wpath);
    free(wpath);
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static bool mkdir_single_w(const char *path)
{
    wchar_t *wpath = utf8_to_wide(path);
    if (!wpath)
        return false;
    BOOL ok = CreateDirectoryW(wpath, NULL);
    DWORD err = ok ? 0 : GetLastError();
    free(wpath);
    return ok || err == ERROR_ALREADY_EXISTS;
}

static bool mkdir_p(const char *path)
{
    if (!path || !*path)
        return false;
    char buf[HUB_PATH_SIZE];
    int n = snprintf(buf, sizeof(buf), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(buf))
        return false;
    normalize_slashes(buf);
    trim_trailing_slashes(buf);

    size_t start = 0;
    if (isalpha((unsigned char)buf[0]) && buf[1] == ':')
        start = buf[2] == '/' ? 3 : 2;
    else if (buf[0] == '/')
        start = 1;

    for (char *p = buf + start; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (!mkdir_single_w(buf))
                return false;
            *p = '/';
        }
    }
    if (!mkdir_single_w(buf))
        return false;
    return is_dir(buf);
}

static bool get_exe_dir(char out[HUB_PATH_SIZE])
{
    wchar_t wexe[MAX_PATH * 4];
    DWORD len = GetModuleFileNameW(NULL, wexe, (DWORD)(sizeof(wexe) / sizeof(wexe[0])));
    if (len == 0 || len >= sizeof(wexe) / sizeof(wexe[0]))
        return false;
    char exe[HUB_PATH_SIZE];
    if (!wide_to_utf8(wexe, exe, sizeof(exe)))
        return false;
    normalize_slashes(exe);
    char *slash = strrchr(exe, '/');
    if (!slash)
        return false;
    if (slash == exe + 2 && isalpha((unsigned char)exe[0]) && exe[1] == ':')
        slash[1] = '\0';
    else
        *slash = '\0';
    int n = snprintf(out, HUB_PATH_SIZE, "%s", exe);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

static bool resolve_absolute_path(const char *input, char out[HUB_PATH_SIZE])
{
    if (!input || !*input)
        return false;
    wchar_t *winput = utf8_to_wide(input);
    if (!winput)
        return false;
    wchar_t wfull[MAX_PATH * 4];
    DWORD len = GetFullPathNameW(winput, (DWORD)(sizeof(wfull) / sizeof(wfull[0])), wfull, NULL);
    free(winput);
    if (len == 0 || len >= sizeof(wfull) / sizeof(wfull[0]))
        return false;
    if (!wide_to_utf8(wfull, out, HUB_PATH_SIZE))
        return false;
    normalize_slashes(out);
    trim_trailing_slashes(out);
    return true;
}

static bool get_env_utf8(const wchar_t *name, char out[HUB_PATH_SIZE])
{
    wchar_t wval[MAX_PATH * 4];
    DWORD len = GetEnvironmentVariableW(name, wval, (DWORD)(sizeof(wval) / sizeof(wval[0])));
    if (len == 0 || len >= sizeof(wval) / sizeof(wval[0]))
        return false;
    if (!wide_to_utf8(wval, out, HUB_PATH_SIZE))
        return false;
    normalize_slashes(out);
    trim_trailing_slashes(out);
    return out[0] != '\0';
}

/* =========================================================================
 * Engine-usable APIs
 * ========================================================================= */

static pthread_once_t root_once = PTHREAD_ONCE_INIT;
static char resolved_root[HUB_PATH_SIZE];
static bool root_resolve_failed;

static void resolve_root_once(void)
{
    char env_override[HUB_PATH_SIZE];
    char candidate[HUB_PATH_SIZE];
    char dir[HUB_PATH_SIZE];

    if (get_env_utf8(L"ALICEHUB_DATA_DIR", env_override) ||
        get_env_utf8(L"ALICEHUB_ROOT", env_override)) {
        if (!resolve_absolute_path(env_override, resolved_root)) {
            root_resolve_failed = true;
            fprintf(stderr, "AliceHub: failed to resolve data directory override '%s'\n", env_override);
            strcpy(resolved_root, "C:/nonexistent-alicehub-root");
            return;
        }
    } else if (get_exe_dir(dir) &&
               (size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub-data", dir) < sizeof(candidate) &&
               is_dir(candidate)) {
        strcpy(resolved_root, candidate);
    } else {
        PWSTR known = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &known)) && known) {
            if (wide_to_utf8(known, dir, sizeof(dir))) {
                normalize_slashes(dir);
                trim_trailing_slashes(dir);
                if ((size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub", dir) < sizeof(candidate))
                    strcpy(resolved_root, candidate);
            }
            CoTaskMemFree(known);
        }
        if (!resolved_root[0] && get_env_utf8(L"LOCALAPPDATA", dir) &&
            (size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub", dir) < sizeof(candidate)) {
            strcpy(resolved_root, candidate);
        }
        if (!resolved_root[0] && get_env_utf8(L"USERPROFILE", dir) &&
            (size_t)snprintf(candidate, sizeof(candidate), "%s/AppData/Local/AliceHub", dir) < sizeof(candidate)) {
            strcpy(resolved_root, candidate);
        }
        if (!resolved_root[0]) {
            wchar_t wtmp[MAX_PATH * 2];
            DWORD tlen = GetTempPathW((DWORD)(sizeof(wtmp) / sizeof(wtmp[0])), wtmp);
            if (tlen > 0 && tlen < sizeof(wtmp) / sizeof(wtmp[0]) &&
                wide_to_utf8(wtmp, dir, sizeof(dir))) {
                normalize_slashes(dir);
                trim_trailing_slashes(dir);
                if ((size_t)snprintf(candidate, sizeof(candidate), "%s/AliceHub", dir) < sizeof(candidate))
                    strcpy(resolved_root, candidate);
            }
        }
        if (!resolved_root[0]) {
            root_resolve_failed = true;
            strcpy(resolved_root, "C:/nonexistent-alicehub-root");
            return;
        }
    }
    normalize_slashes(resolved_root);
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
    char env_assets[HUB_PATH_SIZE];
    char exe_dir[HUB_PATH_SIZE];
    char candidate[HUB_PATH_SIZE];

    if (get_env_utf8(L"ALICEHUB_ASSET_DIR", env_assets)) {
        if (resolve_absolute_path(env_assets, resolved_asset_dir))
            return;
    }
    if (get_exe_dir(exe_dir)) {
        if ((size_t)snprintf(candidate, sizeof(candidate), "%s/share/alicehub", exe_dir) < sizeof(candidate) &&
            is_dir(candidate)) {
            strcpy(resolved_asset_dir, candidate);
            return;
        }
        if ((size_t)snprintf(candidate, sizeof(candidate), "%s/../share/alicehub", exe_dir) < sizeof(candidate) &&
            is_dir(candidate)) {
            if (resolve_absolute_path(candidate, resolved_asset_dir))
                return;
        }
        if ((size_t)snprintf(candidate, sizeof(candidate), "%s/share", exe_dir) < sizeof(candidate) &&
            is_dir(candidate)) {
            strcpy(resolved_asset_dir, candidate);
            return;
        }
        strcpy(resolved_asset_dir, exe_dir);
        return;
    }
    strcpy(resolved_asset_dir, "share/alicehub");
}

static const char *hub_asset_base_dir(void)
{
    pthread_once(&asset_once, resolve_asset_dir_once);
    return resolved_asset_dir;
}

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    if (!rel)
        return false;
    if (strncmp(rel, "romfs:/", 7) == 0)
        rel += 7;
    else if (rel[0] == '/')
        ++rel;
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", hub_asset_base_dir(), rel);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

void hub_report_launch_error(const char *message)
{
    if (!message || !*message)
        return;
    char err_file[HUB_PATH_SIZE];
    if (!get_env_utf8(L"ALICEHUB_ERROR_FILE", err_file))
        return;
    wchar_t *wpath = utf8_to_wide(err_file);
    if (!wpath)
        return;
    FILE *fp = _wfopen(wpath, L"wb");
    free(wpath);
    if (!fp)
        return;
    fprintf(fp, "%s\n", message);
    fclose(fp);
}

void alicehub_switch_set_launch_error(const char *message)
{
    hub_report_launch_error(message);
}

uint64_t hub_monotonic_ns(void)
{
    static LARGE_INTEGER freq = {0};
    if (freq.QuadPart == 0)
        QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (freq.QuadPart <= 0)
        return 0;
    uint64_t ticks = (uint64_t)now.QuadPart;
    uint64_t f = (uint64_t)freq.QuadPart;
    uint64_t sec = ticks / f;
    uint64_t rem = ticks % f;
    return sec * 1000000000ULL + (rem * 1000000000ULL) / f;
}

/* =========================================================================
 * Hub-only APIs
 * ========================================================================= */
#ifdef ALICEHUB_HUB_APP

static pthread_once_t browse_once = PTHREAD_ONCE_INIT;
static char resolved_browse_root[HUB_PATH_SIZE];

static void resolve_browse_root_once(void)
{
    if (get_env_utf8(L"USERPROFILE", resolved_browse_root) && is_dir(resolved_browse_root))
        return;
    if (is_dir("C:/")) {
        strcpy(resolved_browse_root, "C:/");
        return;
    }
    strcpy(resolved_browse_root, "");
}

const char *hub_browse_root(void)
{
    pthread_once(&browse_once, resolve_browse_root_once);
    return resolved_browse_root;
}

bool hub_is_absolute_browse_path(const char *path)
{
    if (!path)
        return false;
    if (path[0] == '\0')
        return true; /* Virtual drive-list root */
    return isalpha((unsigned char)path[0]) && path[1] == ':' &&
           (path[2] == '/' || path[2] == '\\' || path[2] == '\0');
}

bool hub_engine_path(char out[HUB_PATH_SIZE], HubEngine engine)
{
    char exe_dir[HUB_PATH_SIZE];
    if (!get_exe_dir(exe_dir))
        return false;
    const char *name = engine == HUB_XSYSTEM4 ? "xsystem4.exe"
                     : engine == HUB_XSYSTEM35 ? "xsystem35.exe" : "system3.exe";
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", exe_dir, name);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

const char *hub_platform_badge(void)
{
    return "Windows";
}

const char *hub_platform_name(void)
{
    return "Windows x64";
}

const char *hub_storage_label(void)
{
    return "Local Storage";
}

bool hub_socket_acquire(void)
{
    return true;
}

void hub_socket_release(void)
{
}

/* --- Portable SHA-256 (FIPS 180-4) --- */

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t sha_rotr(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(HubSha256 *ctx, const uint8_t block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = sha_rotr(w[i - 15], 7) ^ sha_rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = sha_rotr(w[i - 2], 17) ^ sha_rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t s1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + s1 + ch + sha256_k[i] + w[i];
        uint32_t s0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = s0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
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
    const uint8_t *p = (const uint8_t *)data;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->count += len;
    if (idx) {
        size_t take = 64u - idx;
        if (len < take) {
            memcpy(ctx->buf + idx, p, len);
            return;
        }
        memcpy(ctx->buf + idx, p, take);
        sha256_transform(ctx, ctx->buf);
        p += take;
        len -= take;
    }
    while (len >= 64u) {
        sha256_transform(ctx, p);
        p += 64u;
        len -= 64u;
    }
    if (len)
        memcpy(ctx->buf, p, len);
}

void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32])
{
    uint64_t bits = ctx->count * 8u;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->buf[idx++] = 0x80u;
    if (idx > 56u) {
        memset(ctx->buf + idx, 0, 64u - idx);
        sha256_transform(ctx, ctx->buf);
        idx = 0;
    }
    memset(ctx->buf + idx, 0, 56u - idx);
    for (int i = 0; i < 8; ++i)
        ctx->buf[56 + i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_transform(ctx, ctx->buf);
    for (int i = 0; i < 8; ++i) {
        hash[i * 4] = (uint8_t)(ctx->state[i] >> 24);
        hash[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        hash[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        hash[i * 4 + 3] = (uint8_t)ctx->state[i];
    }
}

bool hub_open_url(const char *url)
{
    if (!url || (strncmp(url, "https://", 8) != 0 && strncmp(url, "http://", 7) != 0))
        return false;
    wchar_t *wurl = utf8_to_wide(url);
    if (!wurl)
        return false;
    HINSTANCE res = ShellExecuteW(NULL, L"open", wurl, NULL, NULL, SW_SHOWNORMAL);
    free(wurl);
    return (INT_PTR)res > 32;
}

int hub_system_language(void)
{
    char override_lang[HUB_PATH_SIZE];
    if (get_env_utf8(L"ALICEHUB_LANG", override_lang)) {
        if (strncasecmp(override_lang, "zh", 2) == 0)
            return 2;
        if (strncasecmp(override_lang, "ja", 2) == 0 || strncasecmp(override_lang, "jp", 2) == 0)
            return 1;
        if (strncasecmp(override_lang, "en", 2) == 0)
            return 0;
    }
    LANGID lid = GetUserDefaultUILanguage();
    WORD primary = PRIMARYLANGID(lid);
    if (primary == LANG_CHINESE)
        return 2;
    if (primary == LANG_JAPANESE)
        return 1;
    return 0;
}

void hub_exit_lock(void)
{
}

void hub_exit_unlock(void)
{
}

static atomic_bool g_quit_requested = false;

static BOOL WINAPI win32_ctrl_handler(DWORD ctrl_type)
{
    switch (ctrl_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_SHUTDOWN_EVENT:
        atomic_store(&g_quit_requested, true);
        return TRUE;
    default:
        return FALSE;
    }
}

void hub_platform_install_signals(void)
{
    SetConsoleCtrlHandler(win32_ctrl_handler, TRUE);
}

bool hub_platform_quit_requested(void)
{
    return atomic_load(&g_quit_requested);
}

static pthread_mutex_t g_lifecycle_mutex = PTHREAD_MUTEX_INITIALIZER;
static HubLifecycleNode *g_lifecycle_head = NULL;

void hub_lifecycle_register(HubLifecycleNode *node, HubLifecycleCallback cb, void *userdata)
{
    if (!node || !cb)
        return;
    pthread_mutex_lock(&g_lifecycle_mutex);
    if (!node->registered) {
        node->callback = cb;
        node->userdata = userdata;
        node->next = g_lifecycle_head;
        node->registered = true;
        g_lifecycle_head = node;
    }
    pthread_mutex_unlock(&g_lifecycle_mutex);
}

void hub_lifecycle_unregister(HubLifecycleNode *node)
{
    if (!node)
        return;
    pthread_mutex_lock(&g_lifecycle_mutex);
    if (node->registered) {
        HubLifecycleNode **pp = &g_lifecycle_head;
        while (*pp) {
            if (*pp == node) {
                *pp = node->next;
                break;
            }
            pp = &(*pp)->next;
        }
        node->next = NULL;
        node->registered = false;
    }
    pthread_mutex_unlock(&g_lifecycle_mutex);
}

void hub_lifecycle_notify_exit(void)
{
    HubLifecycleNode *snapshot[64];
    size_t count = 0;
    pthread_mutex_lock(&g_lifecycle_mutex);
    for (HubLifecycleNode *n = g_lifecycle_head; n && count < 64; n = n->next)
        snapshot[count++] = n;
    pthread_mutex_unlock(&g_lifecycle_mutex);
    for (size_t i = 0; i < count; ++i) {
        if (snapshot[i]->callback)
            snapshot[i]->callback(true, snapshot[i]->userdata);
    }
}

void hub_curl_apply_ca(void *curl_handle)
{
    if (!curl_handle)
        return;
    char env_ca[HUB_PATH_SIZE];
    if (get_env_utf8(L"CURL_CA_BUNDLE", env_ca) && file_exists_w(env_ca)) {
        curl_easy_setopt((CURL *)curl_handle, CURLOPT_CAINFO, env_ca);
        return;
    }
#ifdef CURLSSLOPT_NATIVE_CA
    curl_easy_setopt((CURL *)curl_handle, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA);
#endif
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
                found = link > 0 && data > link && (data - 1) * 256LL < st.st_size;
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
    if (file_exists_w(marker))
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
        FILE *out = fopen(dst, "wbx");
        if (!out) {
            int open_err = errno;
            fclose(in);
            if (open_err != EEXIST)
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
            _unlink(dst);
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

static bool prepare_win32_save(const HubGame *game, const char *game_dir, const char *target,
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

static const char *optional_asset(char out[HUB_PATH_SIZE], const char *rel, const char *alt_rel)
{
    if (rel && hub_asset_path(out, rel) && file_exists_w(out))
        return out;
    if (alt_rel && hub_asset_path(out, alt_rel) && file_exists_w(out))
        return out;
    return NULL;
}

typedef struct {
    const char *key;
    const char *value; /* NULL means unset */
} EnvOverride;

typedef struct {
    wchar_t *buf;
    size_t len;
    size_t cap;
} WBuf;

static bool wbuf_append_n(WBuf *b, const wchar_t *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t next = b->cap ? b->cap * 2 : 1024;
        while (next < b->len + n + 1)
            next *= 2;
        wchar_t *grown = (wchar_t *)realloc(b->buf, next * sizeof(wchar_t));
        if (!grown)
            return false;
        b->buf = grown;
        b->cap = next;
    }
    memcpy(b->buf + b->len, s, n * sizeof(wchar_t));
    b->len += n;
    b->buf[b->len] = L'\0';
    return true;
}

static bool wbuf_push(WBuf *b, wchar_t c)
{
    return wbuf_append_n(b, &c, 1);
}

static bool append_quoted_arg(WBuf *cmd, const char *arg)
{
    wchar_t *w = utf8_to_wide(arg);
    if (!w)
        return false;
    bool needs_quotes = w[0] == L'\0';
    for (const wchar_t *p = w; *p; ++p) {
        if (*p == L' ' || *p == L'\t' || *p == L'"') {
            needs_quotes = true;
            break;
        }
    }
    bool ok = true;
    if (!needs_quotes) {
        ok = wbuf_append_n(cmd, w, wcslen(w));
    } else {
        ok = wbuf_push(cmd, L'"');
        size_t bs = 0;
        for (const wchar_t *p = w; ok && *p; ++p) {
            if (*p == L'\\') {
                ++bs;
            } else if (*p == L'"') {
                for (size_t i = 0; ok && i < bs * 2 + 1; ++i)
                    ok = wbuf_push(cmd, L'\\');
                ok = ok && wbuf_push(cmd, L'"');
                bs = 0;
            } else {
                for (size_t i = 0; ok && i < bs; ++i)
                    ok = wbuf_push(cmd, L'\\');
                bs = 0;
                ok = ok && wbuf_push(cmd, *p);
            }
        }
        for (size_t i = 0; ok && i < bs * 2; ++i)
            ok = wbuf_push(cmd, L'\\');
        ok = ok && wbuf_push(cmd, L'"');
    }
    free(w);
    return ok;
}

static wchar_t *build_child_env_block(const EnvOverride *overrides, size_t count)
{
    LPWCH cur = GetEnvironmentStringsW();
    if (!cur)
        return NULL;
    WBuf out = {0};
    bool ok = true;

    for (const wchar_t *entry = cur; ok && *entry; entry += wcslen(entry) + 1) {
        const wchar_t *eq = wcschr(entry, L'=');
        if (!eq || eq == entry) {
            ok = wbuf_append_n(&out, entry, wcslen(entry) + 1);
            continue;
        }
        size_t klen = (size_t)(eq - entry);
        bool overridden = false;
        for (size_t i = 0; i < count; ++i) {
            wchar_t *wkey = utf8_to_wide(overrides[i].key);
            if (!wkey) {
                ok = false;
                break;
            }
            if (wcslen(wkey) == klen && _wcsnicmp(entry, wkey, klen) == 0)
                overridden = true;
            free(wkey);
            if (overridden)
                break;
        }
        if (ok && !overridden)
            ok = wbuf_append_n(&out, entry, wcslen(entry) + 1);
    }
    FreeEnvironmentStringsW(cur);

    for (size_t i = 0; ok && i < count; ++i) {
        if (!overrides[i].value)
            continue;
        wchar_t *wkey = utf8_to_wide(overrides[i].key);
        wchar_t *wval = utf8_to_wide(overrides[i].value);
        if (!wkey || !wval) {
            free(wkey);
            free(wval);
            ok = false;
            break;
        }
        ok = wbuf_append_n(&out, wkey, wcslen(wkey)) &&
             wbuf_push(&out, L'=') &&
             wbuf_append_n(&out, wval, wcslen(wval) + 1);
        free(wkey);
        free(wval);
    }

    if (ok)
        ok = wbuf_push(&out, L'\0');
    if (!ok) {
        free(out.buf);
        return NULL;
    }
    return out.buf;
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
    if (!hub_engine_path(engine_bin, game->engine) || !file_exists_w(engine_bin)) {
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
    if (!prepare_win32_save(game, game_dir, target, save)) {
        snprintf(error, 160, "Cannot create a writable save folder");
        return false;
    }

    char err_file[HUB_PATH_SIZE];
    if ((size_t)snprintf(err_file, sizeof(err_file), "%s/.launch-error-%lu",
                         hub_root(), (unsigned long)GetCurrentProcessId()) >= sizeof(err_file)) {
        snprintf(error, 160, "Data directory path is too long");
        return false;
    }
    _unlink(err_file);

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
    };
    wchar_t *env_block = build_child_env_block(overrides, sizeof(overrides) / sizeof(*overrides));
    if (!env_block) {
        snprintf(error, 160, "Out of memory preparing engine environment");
        return false;
    }

    char literal_save[HUB_PATH_SIZE + 2];
    snprintf(literal_save, sizeof(literal_save), "%s/", save);
    char xs35_gr_name[256] = {0};
    const char *enc = (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35)
        ? hub_text_encoding_cli(hub_game_encoding_get(game_dir)) : NULL;
    const char *argv_buf[12] = {0};
    int argc_out = 0;
    if (game->engine == HUB_XSYSTEM4) {
        argv_buf[argc_out++] = engine_bin;
        argv_buf[argc_out++] = "--save-folder";
        argv_buf[argc_out++] = save;
        argv_buf[argc_out++] = "--save-format=rsm";
        argv_buf[argc_out++] = "--joypad";
        if (enc) {
            argv_buf[argc_out++] = "--encoding";
            argv_buf[argc_out++] = enc;
        }
        argv_buf[argc_out++] = target;
    } else if (game->engine == HUB_XSYSTEM35) {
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
            argv_buf[argc_out++] = enc;
        }
    } else {
        argv_buf[argc_out++] = engine_bin;
        argv_buf[argc_out++] = "-gamedir";
        argv_buf[argc_out++] = target;
        argv_buf[argc_out++] = "-savedir";
        argv_buf[argc_out++] = literal_save;
    }

    WBuf cmd = {0};
    bool cmd_ok = true;
    for (int i = 0; cmd_ok && i < argc_out; ++i) {
        if (i > 0)
            cmd_ok = wbuf_push(&cmd, L' ');
        cmd_ok = cmd_ok && append_quoted_arg(&cmd, argv_buf[i]);
    }
    wchar_t *wexe = utf8_to_wide(engine_bin);
    if (!cmd_ok || !wexe) {
        free(cmd.buf);
        free(wexe);
        free(env_block);
        snprintf(error, 160, "Out of memory preparing engine command line");
        return false;
    }

    hub_app_suspend_for_child(app);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);

    BOOL created = CreateProcessW(
        wexe, cmd.buf, NULL, NULL, FALSE,
        CREATE_UNICODE_ENVIRONMENT, env_block, NULL, &si, &pi);

    free(cmd.buf);
    free(wexe);
    free(env_block);

    if (!created) {
        hub_app_resume_from_child(app);
        snprintf(error, 160, "Could not spawn engine process (error %lu)", (unsigned long)GetLastError());
        return false;
    }

    bool terminated_by_hub = false;
    for (;;) {
        DWORD wait_res = WaitForSingleObject(pi.hProcess, 50);
        if (wait_res == WAIT_OBJECT_0)
            break;
        if (wait_res != WAIT_TIMEOUT)
            break;
        if (hub_platform_quit_requested()) {
            terminated_by_hub = true;
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            break;
        }
    }

    DWORD exit_code = 0;
    BOOL got_code = GetExitCodeProcess(pi.hProcess, &exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (terminated_by_hub) {
        _unlink(err_file);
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
    _unlink(err_file);

    if (has_error)
        return false;
    if (!got_code) {
        snprintf(error, 160, "Lost contact with engine process");
        return false;
    }
    if (exit_code != 0) {
        snprintf(error, 160, "%s exited with status %lu",
                 hub_engines[game->engine].label, (unsigned long)exit_code);
        return false;
    }
    return true;
}

#endif /* ALICEHUB_HUB_APP */
