#include "fs_util.h"
#include "model.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
#endif
#ifdef ALICEHUB_VITA
#include <psp2/io/fcntl.h>
#endif

enum { TREE_PATH_SIZE = 1024, TREE_MAX_DEPTH = 64, REMOVE_BATCH_SIZE = 64 };

static bool child_path(char path[TREE_PATH_SIZE], const char *base, const char *name)
{
    int n = snprintf(path, TREE_PATH_SIZE, "%s/%s", base, name);
    if (n >= 0 && (size_t)n < TREE_PATH_SIZE)
        return true;
    errno = ENAMETOOLONG;
    return false;
}

static bool append_child(char *path, size_t base_len, const char *name)
{
    int n = snprintf(path + base_len, TREE_PATH_SIZE - base_len, "/%s", name);
    if (n >= 0 && (size_t)n < TREE_PATH_SIZE - base_len)
        return true;
    path[base_len] = '\0';
    errno = ENAMETOOLONG;
    return false;
}

static bool copy_file(const char *src, const char *dst, unsigned char *buffer, size_t capacity)
{
    FILE *in = fopen(src, "rb");
    if (!in) return false;
    FILE *out = fopen(dst, "wbx");
    bool ok = out != NULL;
    while (ok) {
        size_t n = fread(buffer, 1, capacity, in);
        ok = fwrite(buffer, 1, n, out) == n && !ferror(in);
        if (n < capacity) break;
    }
    if (out && fclose(out)) ok = false;
    fclose(in);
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

static char *dup_entry_name(const char *name)
{
    size_t len = strlen(name) + 1;
    char *copy = malloc(len);
    if (copy)
        memcpy(copy, name, len);
    return copy;
}

static bool remove_tree_rec(char *path, size_t len, unsigned depth)
{
    struct stat st;
    if (lstat(path, &st))
        return errno == ENOENT;
    if (!S_ISDIR(st.st_mode))
        return unlink_entry(path, st.st_mode);
    if (depth > TREE_MAX_DEPTH) {
        errno = ELOOP;
        return false;
    }
#ifdef __SWITCH__
    if (strncmp(path, "sdmc:/", 6) == 0 && path[6] != '\0') {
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
        if (!dir) {
            if (errno == ENOENT)
                return true;
            if (errno == EACCES || errno == EPERM) {
                int saved = errno;
                if (!chmod(path, 0777))
                    dir = opendir(path);
                if (!dir) {
                    if (errno == ENOENT)
                        return true;
                    errno = saved;
                    return false;
                }
            } else {
                return false;
            }
        }
        char **batch = calloc(REMOVE_BATCH_SIZE, sizeof(*batch));
        if (!batch) {
            closedir(dir);
            errno = ENOMEM;
            return false;
        }
        size_t count = 0;
        bool read_ok = true;
        while (count < REMOVE_BATCH_SIZE) {
            errno = 0;
            struct dirent *entry = readdir(dir);
            if (!entry) {
                if (errno)
                    read_ok = false;
                break;
            }
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
                continue;
            batch[count] = dup_entry_name(entry->d_name);
            if (!batch[count]) {
                errno = ENOMEM;
                read_ok = false;
                break;
            }
            ++count;
        }
        int read_err = errno;
        if (closedir(dir) && read_ok) {
            read_err = errno;
            read_ok = false;
        }
        if (!read_ok) {
            for (size_t i = 0; i < count; ++i)
                free(batch[i]);
            free(batch);
            errno = read_err ? read_err : EIO;
            return false;
        }
        if (count == 0) {
            free(batch);
            break;
        }
        bool batch_ok = true;
        int child_err = 0;
        for (size_t i = 0; i < count; ++i) {
            if (batch_ok) {
                if (!append_child(path, len, batch[i])) {
                    child_err = errno;
                    batch_ok = false;
                } else {
                    size_t child_len = len + 1 + strlen(batch[i]);
                    if (!remove_tree_rec(path, child_len, depth + 1)) {
                        child_err = errno;
                        batch_ok = false;
                    }
                    path[len] = '\0';
                }
            }
            free(batch[i]);
        }
        free(batch);
        if (!batch_ok) {
            errno = child_err ? child_err : EIO;
            return false;
        }
    }
    if (!rmdir(path) || errno == ENOENT)
        return true;
    if (errno == EACCES || errno == EPERM) {
        int saved = errno;
        if (!chmod(path, 0777)) {
            if (!rmdir(path) || errno == ENOENT)
                return true;
            saved = errno;
        }
        errno = saved;
    }
    return false;
}

static bool is_device_root_path(const char *path, size_t len)
{
    if (len == 1 && path[0] == '/')
        return true;
    if (len == 6 && strncmp(path, "sdmc:/", 6) == 0)
        return true;
    if (len == 5 && strncmp(path, "sdmc:", 5) == 0)
        return true;
    /* Guard PS Vita / drive device roots (ux0:/, uma0:/, imc0:/, app0:/, ur0:/) without matching "/dir/foo:" */
    if (len >= 2 && path[len - 1] == ':' && !memchr(path, '/', len - 1))
        return true;
    if (len >= 3 && path[len - 2] == ':' && path[len - 1] == '/' && !memchr(path, '/', len - 2))
        return true;
    return false;
}

bool hub_remove_tree(const char *path)
{
    if (!path || !*path) {
        errno = EINVAL;
        return false;
    }
    size_t len = strlen(path);
    while (len > 1 && path[len - 1] == '/' &&
           !(len == 6 && strncmp(path, "sdmc:/", 6) == 0) &&
           !(len >= 3 && path[len - 2] == ':'))
        --len;
    if (is_device_root_path(path, len)) {
        errno = EINVAL;
        return false;
    }
    if (len >= TREE_PATH_SIZE) {
        errno = ENAMETOOLONG;
        return false;
    }
    char *buf = malloc(TREE_PATH_SIZE);
    if (!buf) {
        errno = ENOMEM;
        return false;
    }
    memcpy(buf, path, len);
    buf[len] = '\0';
    bool ok = remove_tree_rec(buf, len, 0);
    int saved = errno;
    free(buf);
    errno = saved;
    return ok;
}

static bool walk_rec(char *src, char *dst, unsigned char *buffer, size_t capacity, unsigned depth)
{
    if (depth > TREE_MAX_DEPTH) {
        errno = ELOOP;
        return false;
    }
    DIR *dir = opendir(src);
    if (!dir) return false;
    size_t src_len = strlen(src);
    size_t dst_len = strlen(dst);
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = !errno && ok;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."))
            continue;
        struct stat st;
        bool done = append_child(src, src_len, entry->d_name) && !lstat(src, &st);
        if (done && append_child(dst, dst_len, entry->d_name)) {
            if (S_ISDIR(st.st_mode)) {
                if (depth >= TREE_MAX_DEPTH) {
                    errno = ELOOP;
                    done = false;
                } else {
                    done = !mkdir(dst, 0777) && walk_rec(src, dst, buffer, capacity, depth + 1);
                }
            } else if (S_ISREG(st.st_mode))
                done = copy_file(src, dst, buffer, capacity);
            else {
                errno = EINVAL;
                done = false;
            }
        } else {
            done = false;
        }
        int saved_err = errno;
        src[src_len] = '\0';
        dst[dst_len] = '\0';
        errno = saved_err;
        if (!done) {
            ok = false;
            break;
        }
    }
    int saved = errno;
    closedir(dir);
    errno = saved;
    return ok;
}

static bool walk(const char *src, const char *dst, unsigned char *buffer, size_t capacity)
{
    size_t src_len = strlen(src);
    size_t dst_len = strlen(dst);
    if (src_len >= TREE_PATH_SIZE || dst_len >= TREE_PATH_SIZE) {
        errno = ENAMETOOLONG;
        return false;
    }
    char *src_buf = malloc(TREE_PATH_SIZE);
    char *dst_buf = malloc(TREE_PATH_SIZE);
    if (!src_buf || !dst_buf) {
        free(src_buf);
        free(dst_buf);
        errno = ENOMEM;
        return false;
    }
    memcpy(src_buf, src, src_len + 1);
    memcpy(dst_buf, dst, dst_len + 1);
    bool ok = walk_rec(src_buf, dst_buf, buffer, capacity, 0);
    int saved = errno;
    free(src_buf);
    free(dst_buf);
    errno = saved;
    return ok;
}

static int check_directory_destination(const char *source, const char *destination)
{
    struct stat st;
    if (lstat(source, &st)) return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return -1;
    }
    size_t prefix = strlen(source);
    while (prefix > 1 && source[prefix - 1] == '/')
        --prefix;
    if (prefix > 0 && !strncmp(source, destination, prefix) &&
        (destination[prefix] == '/' || (prefix == 1 && source[0] == '/' && destination[1] != '\0'))) {
        errno = EINVAL;
        return -1;
    }
    if (!lstat(destination, &st)) {
        errno = EEXIST;
        return -1;
    }
    return errno == ENOENT ? 0 : -1;
}

static int copy_directory(const char *source, const char *destination)
{
    size_t capacity = 64 * 1024;
    unsigned char *buffer = malloc(capacity);
    if (!buffer) return -1;
    if (mkdir(destination, 0777)) {
        free(buffer);
        return -1;
    }
    bool ok = walk(source, destination, buffer, capacity);
    int saved = errno;
    free(buffer);
    if (!ok) {
        hub_remove_tree(destination);
        errno = saved ? saved : EIO;
        return -1;
    }
    return 0;
}

int hub_copy_dir(const char *source, const char *destination)
{
    return check_directory_destination(source, destination) ? -1 : copy_directory(source, destination);
}

int hub_rename_dir(const char *source, const char *destination)
{
    if (check_directory_destination(source, destination)) return -1;
    if (!rename(source, destination)) return 0;
    if (copy_directory(source, destination)) return -1;
    hub_remove_tree(source);
    return 0;
}

static bool save_flush(void)
{
#ifdef __SWITCH__
    if (R_FAILED(fsdevCommitDevice("sdmc"))) {
        errno = EIO;
        return false;
    }
#elif defined(ALICEHUB_VITA)
    (void)sceIoSync("ux0:", 0);
#endif
    return true;
}

static bool remove_save_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st))
        return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) {
        errno = ENOTDIR;
        return false;
    }
    return hub_remove_tree(path);
}

static bool finish_save_publish(const char *journal)
{
    return save_flush() && !unlink(journal) && save_flush();
}

static bool rollback_save_publish(const char *destination, const char *previous,
                                  const char *journal, bool existed)
{
    struct stat st;
    if (existed && (lstat(previous, &st) || !S_ISDIR(st.st_mode)))
        return false;
    return remove_save_tree(destination) &&
           (!existed || !hub_copy_dir(previous, destination)) &&
           finish_save_publish(journal);
}

bool hub_save_publish(const char *stage, const char *destination, bool existed, bool *pending)
{
    char next[TREE_PATH_SIZE], previous[TREE_PATH_SIZE], journal[TREE_PATH_SIZE], temp[TREE_PATH_SIZE];
    *pending = false;
    if (!child_path(next, stage, "next") || !child_path(previous, stage, "previous") ||
        !child_path(journal, stage, "publishing") || !child_path(temp, stage, "intent"))
        return false;
    const char *leaf = strrchr(destination, '/');
    leaf = leaf ? leaf + 1 : destination;
    if (existed && hub_copy_dir(destination, previous))
        return false;
    FILE *file = fopen(temp, "wbx");
    if (!file)
        return false;
    bool written = fputc(existed ? '1' : '0', file) != EOF && fputs(leaf, file) != EOF;
    if (fclose(file) || !written || !save_flush() || rename(temp, journal))
        return false;
    *pending = true;
    if (!save_flush())
        return false;
    if ((!existed || remove_save_tree(destination)) &&
        (!rename(next, destination) || !hub_copy_dir(next, destination))) {
        if (!finish_save_publish(journal))
            return false;
        *pending = false;
        return true;
    }
    int failure = errno;
    if (rollback_save_publish(destination, previous, journal, existed))
        *pending = false;
    errno = failure;
    return false;
}

bool hub_save_recover(const char *destination)
{
    char parent[TREE_PATH_SIZE], stage[TREE_PATH_SIZE], journal[TREE_PATH_SIZE], previous[TREE_PATH_SIZE];
    const char *slash = strrchr(destination, '/');
    const char *leaf = slash ? slash + 1 : destination;
    int n = slash ? snprintf(parent, sizeof(parent), "%.*s", (int)(slash - destination), destination)
                  : snprintf(parent, sizeof(parent), ".");
    if (n < 0 || (size_t)n >= sizeof(parent)) {
        errno = ENAMETOOLONG;
        return false;
    }
    DIR *dir = opendir(*parent ? parent : "/");
    if (!dir)
        return errno == ENOENT;
    char **stage_names = NULL;
    size_t stage_count = 0, stage_cap = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = !errno;
            break;
        }
        const char *name = entry->d_name;
        if (strlen(name) != 16 || strncmp(name, ".save-stage-", 12) ||
            strspn(name + 12, "0123456789") != 4)
            continue;
        if (stage_count == stage_cap) {
            size_t next = stage_cap ? stage_cap * 2 : 8;
            char **grown = realloc(stage_names, next * sizeof(*stage_names));
            if (!grown) {
                errno = ENOMEM;
                ok = false;
                break;
            }
            stage_names = grown;
            stage_cap = next;
        }
        char *copy = strdup(name);
        if (!copy) {
            errno = ENOMEM;
            ok = false;
            break;
        }
        stage_names[stage_count++] = copy;
    }
    int saved = errno;
    closedir(dir);
    if (ok) {
        for (size_t i = 0; i < stage_count; ++i) {
            if (!child_path(stage, parent, stage_names[i]) || !child_path(journal, stage, "publishing") ||
                !child_path(previous, stage, "previous")) {
                saved = errno;
                ok = false;
                break;
            }
            FILE *file = fopen(journal, "rb");
            if (!file) {
                if (errno == ENOENT)
                    continue;
                saved = errno;
                ok = false;
                break;
            }
            int flag = fgetc(file);
            char target[HUB_NAME_SIZE];
            size_t length = fread(target, 1, sizeof(target), file);
            bool valid = (flag == '0' || flag == '1') && length && length < sizeof(target) && !ferror(file);
            fclose(file);
            if (!valid) {
                saved = EINVAL;
                ok = false;
                break;
            }
            if (strlen(leaf) != length || memcmp(leaf, target, length))
                continue;
            if (!rollback_save_publish(destination, previous, journal, flag == '1')) {
                saved = errno;
                ok = false;
                break;
            }
            remove_save_tree(stage);
        }
    }
    for (size_t i = 0; i < stage_count; ++i)
        free(stage_names[i]);
    free(stage_names);
    errno = saved;
    if (!ok)
        return false;

    /* Promote any interrupted atomic save (<file>.switch-old) if its target is missing. */
    DIR *dest_dir = opendir(destination);
    if (dest_dir) {
        static const char suffix[] = ".switch-old";
        const size_t suffix_len = sizeof(suffix) - 1;
        char **old_names = NULL;
        size_t old_count = 0, old_cap = 0;
        for (;;) {
            struct dirent *entry = readdir(dest_dir);
            if (!entry)
                break;
            size_t len = strlen(entry->d_name);
            if (len <= suffix_len || strcmp(entry->d_name + len - suffix_len, suffix) != 0)
                continue;
            if (old_count == old_cap) {
                size_t next = old_cap ? old_cap * 2 : 8;
                char **grown = realloc(old_names, next * sizeof(*old_names));
                if (!grown)
                    break;
                old_names = grown;
                old_cap = next;
            }
            char *copy = strdup(entry->d_name);
            if (!copy)
                break;
            old_names[old_count++] = copy;
        }
        closedir(dest_dir);
        bool recovered = false;
        for (size_t i = 0; i < old_count; ++i) {
            size_t len = strlen(old_names[i]);
            char old_path[TREE_PATH_SIZE], target_path[TREE_PATH_SIZE];
            char base[HUB_NAME_SIZE];
            size_t base_len = len - suffix_len;
            if (base_len < sizeof(base) &&
                (memcpy(base, old_names[i], base_len), base[base_len] = '\0', true) &&
                child_path(old_path, destination, old_names[i]) &&
                child_path(target_path, destination, base)) {
                struct stat st;
                if (lstat(target_path, &st) != 0 && errno == ENOENT) {
                    if (rename(old_path, target_path) == 0)
                        recovered = true;
                }
            }
            free(old_names[i]);
        }
        free(old_names);
        if (recovered)
            save_flush();
    }
    return true;
}
