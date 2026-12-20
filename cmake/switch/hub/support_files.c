#include "support_files.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <sys/statvfs.h>
#endif
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
#endif
#ifdef ALICEHUB_VITA
#include <psp2/io/stat.h>
#endif

enum { SUPPORT_REMOVE_BATCH = 64, SUPPORT_MAX_DEPTH = 64 };

static bool make_path(char out[HUB_PATH_SIZE], const char *dir, const char *name)
{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", dir, name);
    return n >= 0 && n < HUB_PATH_SIZE;
}

static bool walk_size(const char *path, uint64_t *bytes, unsigned depth)
{
#ifdef ALICEHUB_VITA
    /* VitaSDK newlib struct stat.st_size is 32-bit signed off_t (overflows >= 2 GiB).
     * Query 64-bit SceOff st_size directly via sceIoGetstat(). */
    SceIoStat io_st;
    if (sceIoGetstat(path, &io_st) < 0) {
        struct stat st;
        return lstat(path, &st) && errno == ENOENT;
    }
    if (!SCE_S_ISDIR(io_st.st_mode)) {
        if (bytes && SCE_S_ISREG(io_st.st_mode) && io_st.st_size > 0)
            *bytes += (uint64_t)io_st.st_size;
        return true;
    }
#else
    struct stat st;
    if (lstat(path, &st))
        return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) {
        if (bytes && S_ISREG(st.st_mode) && st.st_size > 0)
            *bytes += (uint64_t)st.st_size;
        return true;
    }
#endif
    if (depth >= 32)
        return false;
    DIR *dir = opendir(path);
    if (!dir)
        return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = ok && !errno;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char child[HUB_PATH_SIZE];
        if (!make_path(child, path, entry->d_name) || !walk_size(child, bytes, depth + 1))
            ok = false;
    }
    if (closedir(dir))
        ok = false;
    return ok;
}

static bool unlink_entry(const char *path, mode_t mode)
{
    if (!unlink(path) || errno == ENOENT)
        return true;
    if ((errno == EACCES || errno == EPERM) && !S_ISLNK(mode)) {
        int saved = errno;
        if (!chmod(path, 0777)) {
            if (!unlink(path) || errno == ENOENT)
                return true;
            saved = errno;
        }
        errno = saved;
    }
    return false;
}

static bool clear_tree_rec(char *path, size_t len, unsigned depth)
{
    struct stat st;
    if (lstat(path, &st))
        return errno == ENOENT;
    if (depth == 0 && !S_ISDIR(st.st_mode))
        return false;
    if (!S_ISDIR(st.st_mode))
        return unlink_entry(path, st.st_mode);
    if (depth > SUPPORT_MAX_DEPTH) {
        errno = ELOOP;
        return false;
    }
#ifdef __SWITCH__
    if (depth > 0 && strncmp(path, "sdmc:/", 6) == 0 && path[6] != '\0') {
        if (!R_FAILED(fsdevDeleteDirectoryRecursively(path))) {
            struct stat after;
            if (lstat(path, &after) != 0 && errno == ENOENT)
                return true;
        }
    }
#endif
    if ((st.st_mode & 0700) != 0700)
        (void)chmod(path, 0777);
    for (;;) {
        DIR *dir = opendir(path);
        if (!dir)
            return errno == ENOENT;
        char **batch = calloc(SUPPORT_REMOVE_BATCH, sizeof(*batch));
        if (!batch) {
            closedir(dir);
            errno = ENOMEM;
            return false;
        }
        size_t count = 0;
        bool read_ok = true;
        while (count < SUPPORT_REMOVE_BATCH) {
            errno = 0;
            struct dirent *entry = readdir(dir);
            if (!entry) {
                if (errno)
                    read_ok = false;
                break;
            }
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                continue;
            size_t nlen = strlen(entry->d_name) + 1;
            batch[count] = malloc(nlen);
            if (!batch[count]) {
                errno = ENOMEM;
                read_ok = false;
                break;
            }
            memcpy(batch[count++], entry->d_name, nlen);
        }
        if (closedir(dir))
            read_ok = false;
        if (!read_ok) {
            for (size_t i = 0; i < count; ++i)
                free(batch[i]);
            free(batch);
            return false;
        }
        if (count == 0) {
            free(batch);
            break;
        }
        bool batch_ok = true;
        for (size_t i = 0; i < count; ++i) {
            if (batch_ok) {
                int n = snprintf(path + len, HUB_PATH_SIZE - len, "/%s", batch[i]);
                if (n < 0 || (size_t)n >= HUB_PATH_SIZE - len ||
                    !clear_tree_rec(path, len + (size_t)n, depth + 1))
                    batch_ok = false;
                path[len] = '\0';
            }
            free(batch[i]);
        }
        free(batch);
        if (!batch_ok)
            return false;
    }
    if (depth > 0) {
        if (!rmdir(path) || errno == ENOENT)
            return true;
        if (errno == EACCES || errno == EPERM) {
            if (!chmod(path, 0777) && (!rmdir(path) || errno == ENOENT))
                return true;
        }
        return false;
    }
    return true;
}

static bool clear_tree(const char *path)
{
    size_t len = strlen(path);
    if (!len || len >= HUB_PATH_SIZE)
        return false;
    char *buf = malloc(HUB_PATH_SIZE);
    if (!buf)
        return false;
    memcpy(buf, path, len + 1);
    bool ok = clear_tree_rec(buf, len, 0);
    free(buf);
    return ok;
}

static bool scan_shader_cache_dir_rec(const char *dir_path, uint64_t *bytes, size_t *files, unsigned depth)
{
    struct stat st;
    if (lstat(dir_path, &st))
        return errno == ENOENT;
    if (!S_ISDIR(st.st_mode))
        return false;
    if (depth >= 8)
        return true;
    DIR *dir = opendir(dir_path);
    if (!dir)
        return false;
#ifdef ALICEHUB_VITA
    const char *ext = ".gxp";
#else
    const char *ext = ".bin";
#endif
    size_t ext_len = strlen(ext);
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno)
                ok = false;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        char child[HUB_PATH_SIZE];
        if (!make_path(child, dir_path, entry->d_name)) {
            ok = false;
            continue;
        }
#ifdef ALICEHUB_VITA
        SceIoStat io_st;
        if (sceIoGetstat(child, &io_st) < 0) {
            struct stat cst;
            if (!lstat(child, &cst) || errno != ENOENT)
                ok = false;
            continue;
        }
        if (SCE_S_ISDIR(io_st.st_mode)) {
            if (!scan_shader_cache_dir_rec(child, bytes, files, depth + 1))
                ok = false;
            continue;
        }
        size_t len = strlen(entry->d_name);
        if (len < ext_len || strcmp(entry->d_name + len - ext_len, ext) != 0)
            continue;
        if (SCE_S_ISREG(io_st.st_mode)) {
            if (bytes && io_st.st_size > 0)
                *bytes += (uint64_t)io_st.st_size;
            if (files)
                (*files)++;
        }
#else
        struct stat cst;
        if (lstat(child, &cst)) {
            if (errno != ENOENT)
                ok = false;
            continue;
        }
        if (S_ISDIR(cst.st_mode)) {
            if (!scan_shader_cache_dir_rec(child, bytes, files, depth + 1))
                ok = false;
            continue;
        }
        size_t len = strlen(entry->d_name);
        if (len < ext_len || strcmp(entry->d_name + len - ext_len, ext) != 0)
            continue;
        if (S_ISREG(cst.st_mode)) {
            if (bytes && cst.st_size > 0)
                *bytes += (uint64_t)cst.st_size;
            if (files)
                (*files)++;
        }
#endif
    }
    if (closedir(dir))
        ok = false;
    return ok;
}

static bool scan_shader_cache_dir(const char *dir_path, uint64_t *bytes, size_t *files)
{
    return scan_shader_cache_dir_rec(dir_path, bytes, files, 0);
}

HubStorage hub_support_storage(const char *root)
{
    HubStorage result = {.sizes_ok = true};
    char path[HUB_PATH_SIZE];
    for (size_t i = 0; i < HUB_ENGINE_COUNT; i++) {
        char engine[HUB_PATH_SIZE];
        if (!make_path(engine, root, hub_engines[i].id)) {
            result.sizes_ok = false;
            continue;
        }
        struct stat st;
        if (lstat(engine, &st)) {
            if (errno != ENOENT)
                result.sizes_ok = false;
            continue;
        }
        if (!S_ISDIR(st.st_mode) ||
            !make_path(path, engine, "games") || !walk_size(path, &result.games, 0))
            result.sizes_ok = false;
        if (!S_ISDIR(st.st_mode) ||
            !make_path(path, engine, "saves") || !walk_size(path, &result.saves, 0))
            result.sizes_ok = false;
    }
    if (!make_path(path, root, HUB_SUPPORT_CACHE) || !walk_size(path, &result.cache, 0))
        result.sizes_ok = false;
    if (!hub_shader_cache_dir(root, path) ||
        !scan_shader_cache_dir(path, &result.shader_cache, &result.shader_cache_files))
        result.sizes_ok = false;
    struct statvfs volume;
    if (!statvfs(root, &volume)) {
        uint64_t unit = volume.f_frsize ? volume.f_frsize : volume.f_bsize;
        result.capacity = unit * volume.f_blocks;
        result.free = unit * volume.f_bavail;
        result.volume_ok = true;
    }
    return result;
}

bool hub_support_clear_cache(const char *root)
{
    char path[HUB_PATH_SIZE];
    return make_path(path, root, HUB_SUPPORT_CACHE) && clear_tree(path);
}

bool hub_support_clear_shader_cache(const char *root)
{
    char path[HUB_PATH_SIZE];
    return hub_shader_cache_dir(root, path) && clear_tree(path);
}

static bool publish_file(const char *root, const char *name, const char *text)
{
    char path[HUB_PATH_SIZE], temp[HUB_PATH_SIZE], backup[HUB_PATH_SIZE], leaf[64];
    if (!make_path(path, root, name))
        return false;
    snprintf(leaf, sizeof(leaf), "%s.tmp", name);
    if (!make_path(temp, root, leaf))
        return false;
    snprintf(leaf, sizeof(leaf), "%s.bak", name);
    if (!make_path(backup, root, leaf))
        return false;
    FILE *out = fopen(temp, "wb");
    if (!out)
        return false;
    bool ok = fputs(text, out) >= 0;
    if (!fclose(out) && ok) {
#if defined(__vita__) || defined(ALICEHUB_VITA)
        /* VitaSDK newlib _rename_r() unlinks dst before renaming src -> dst;
         * move any existing file aside to .bak first so a power loss never leaves no file. */
        struct stat st;
        if (!stat(path, &st)) {
            if (S_ISREG(st.st_mode)) {
                unlink(backup);
                if (!rename(path, backup)) {
                    if (!rename(temp, path)) {
                        unlink(backup);
                        return true;
                    }
                    rename(backup, path);
                }
            }
        } else if (errno == ENOENT && !rename(temp, path)) {
            unlink(backup);
            return true;
        }
#else
        if (!rename(temp, path))
            return true;
        struct stat st;
        if (!lstat(path, &st) && S_ISREG(st.st_mode)) {
            unlink(backup);
            if (!rename(path, backup)) {
                if (!rename(temp, path)) {
                    unlink(backup);
                    return true;
                }
                rename(backup, path);
            }
        }
#endif
    }
    unlink(temp);
    return false;
}

bool hub_support_record_error(const char *root, const HubGame *game, const char *error)
{
    if (!error[0] || (unsigned)game->engine >= HUB_ENGINE_COUNT)
        return false;
    char text[2048];
#ifdef ALICEHUB_VITA
    const char *platform = "PlayStation Vita";
#elif defined(ALICEHUB_WINDOWS)
    const char *platform = "Windows";
#elif defined(ALICEHUB_MACOS)
    const char *platform = "macOS";
#elif defined(ALICEHUB_LINUX)
    const char *platform = "Steam Deck";
#else
    const char *platform = "Nintendo Switch";
#endif
    int n = snprintf(text, sizeof(text), "AliceHub / %s\nEngine: %s\nGame: %s\n\n%s\n",
                     platform, hub_engines[game->engine].label, game->name, error);
    return n > 0 && n < (int)sizeof(text) && publish_file(root, HUB_SUPPORT_LOG, text);
}

bool hub_support_export_error(const char *root)
{
    char path[HUB_PATH_SIZE];
    if (!make_path(path, root, HUB_SUPPORT_LOG))
        return false;
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode))
        return false;
    FILE *in = fopen(path, "rb");
    if (!in)
        return false;
    char text[2048];
    size_t n = fread(text, 1, sizeof(text), in);
    bool ok = !ferror(in) && n && n < sizeof(text);
    fclose(in);
    if (!ok)
        return false;
    text[n] = '\0';
    return publish_file(root, HUB_SUPPORT_REPORT, text);
}
