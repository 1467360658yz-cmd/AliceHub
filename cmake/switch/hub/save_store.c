#include "save_store.h"
#include "fs_util.h"
#include "savedata.h"

#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum CopyMode { COPY_ALL, COPY_BACKUP, COPY_PUBLIC, COPY_PC, COPY_MISSING };
enum { SAVE_PATH_SIZE = 1024, SAVE_TREE_DEPTH = 32 };
typedef struct {
    const atomic_bool *cancelled;
    HubSaveResult *result;
    char ain_path[HUB_PATH_SIZE];
    unsigned char buffer[16384], compare[16384];
} Store;

static bool is_excluded_from_pc_export(const char *name)
{
    const char *suffix = strrchr(name, '.');
    if (suffix && (!strcasecmp(suffix, ".bak") || !strcasecmp(suffix, ".log") ||
                   !strcasecmp(suffix, ".comment")))
        return true;
    size_t len = strlen(name);
    return len >= 11 && !strcasecmp(name + len - 11, ".mod.absent");
}

static bool path_join(char out[SAVE_PATH_SIZE], const char *dir, const char *name)
{
    if ((size_t)snprintf(out, SAVE_PATH_SIZE, "%s/%s", dir, name) < SAVE_PATH_SIZE)
        return true;
    errno = ENAMETOOLONG;
    return false;
}

static bool inspect(const char *path, mode_t *kind)
{
    struct stat st;
#ifdef __SWITCH__
    if (!stat(path, &st)) {
#else
    if (!lstat(path, &st)) {
#endif
        *kind = st.st_mode & S_IFMT;
        if (*kind == S_IFDIR || *kind == S_IFREG)
            return true;
        errno = EINVAL;
        return false;
    }
    *kind = 0;
    return errno == ENOENT;
}

static bool ensure_dir(const char *path)
{
    mode_t kind;
    if (!inspect(path, &kind))
        return false;
    if (kind == S_IFDIR)
        return true;
    if (kind) {
        errno = ENOTDIR;
        return false;
    }
    return !mkdir(path, 0777);
}

static bool check_parents(const char *path, bool create)
{
    char parent[SAVE_PATH_SIZE];
    if ((size_t)snprintf(parent, sizeof(parent), "%s", path) >= sizeof(parent)) {
        errno = ENAMETOOLONG;
        return false;
    }
    for (char *p = parent + 1; (p = strchr(p, '/')); ++p) {
        if (p[-1] == ':')
            continue;
        *p = '\0';
        if (create) {
            if (!ensure_dir(parent))
                return false;
        } else {
            mode_t kind;
            if (!inspect(parent, &kind))
                return false;
            if (kind != S_IFDIR) {
                errno = kind ? ENOTDIR : ENOENT;
                return false;
            }
        }
        *p = '/';
    }
    return true;
}

static bool should_continue(const Store *store)
{
    if (!store->cancelled || !atomic_load(store->cancelled))
        return true;
    errno = ECANCELED;
    return false;
}

static void discard_tree(const char *path, unsigned depth)
{
    (void)depth;
    (void)hub_remove_tree(path);
}

static bool copy_file(Store *store, const char *src, const char *dst)
{
    FILE *in = fopen(src, "rb");
    if (!in)
        return false;
    FILE *out = fopen(dst, "wb");
    bool ok = out != NULL;
    size_t n;
    while (ok && (ok = should_continue(store)) &&
           (n = fread(store->buffer, 1, sizeof(store->buffer), in))) {
        ok = fwrite(store->buffer, 1, n, out) == n;
    }
    if (ferror(in))
        ok = false;
    fclose(in);
    if (out && fclose(out))
        ok = false;
    return ok;
}

static bool same_file(Store *store, const char *a, const char *b, bool *same)
{
    FILE *left = fopen(a, "rb");
    if (!left)
        return false;
    FILE *right = fopen(b, "rb");
    bool ok = right != NULL;
    *same = false;
    while (ok && (ok = should_continue(store))) {
        size_t n = fread(store->buffer, 1, sizeof(store->buffer), left);
        size_t m = fread(store->compare, 1, sizeof(store->compare), right);
        if (ferror(left) || ferror(right)) {
            ok = false;
            break;
        }
        if (n != m || memcmp(store->buffer, store->compare, n))
            break;
        if (n < sizeof(store->buffer)) {
            *same = true;
            break;
        }
    }
    if (right)
        fclose(right);
    fclose(left);
    return ok;
}

static bool copy_tree(Store *store, const char *source, const char *dest,
                      enum CopyMode mode, unsigned depth, unsigned *count)
{
    if (depth > SAVE_TREE_DEPTH) {
        errno = ELOOP;
        return false;
    }
    DIR *dir = opendir(source);
    if (!dir)
        return false;
    bool ok = true;
    struct dirent *entry;
    while ((ok = should_continue(store))) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            ok = !errno;
            break;
        }
        const char *name = entry->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") ||
            ((mode == COPY_PUBLIC || mode == COPY_PC || mode == COPY_MISSING) && *name == '.') ||
            (mode == COPY_BACKUP && !strcmp(name, HUB_SAVE_QUICKSAVE_DIR)))
            continue;
        if (strpbrk(name, "\\:")) {
            errno = EINVAL;
            ok = false;
            break;
        }
        char src[SAVE_PATH_SIZE], dst[SAVE_PATH_SIZE];
        mode_t sk, dk;
        if (!(ok = path_join(src, source, name) && path_join(dst, dest, name) &&
                   inspect(src, &sk) && inspect(dst, &dk)))
            break;
        if (!sk) {
            errno = ENOENT;
            ok = false;
            break;
        }
        if (dk && dk != sk) {
            if (mode == COPY_MISSING) {
                ++store->result->conflicts;
                continue;
            }
            errno = EINVAL;
            ok = false;
            break;
        }
        if (sk == S_IFDIR) {
            if (!(ok = ensure_dir(dst) && copy_tree(store, src, dst, mode, depth + 1, count)))
                break;
            continue;
        }
        if (mode == COPY_MISSING && dk) {
            bool same;
            if (!(ok = same_file(store, src, dst, &same)))
                break;
            if (!same)
                ++store->result->conflicts;
            continue;
        }
        if (mode == COPY_PC && is_excluded_from_pc_export(name))
            continue;
        errno = 0;
        if (mode == COPY_PC) {
            bool was_x4ss = x4ss_is_container_file(src);
            const char *ain = store->ain_path[0] ? store->ain_path : NULL;
            if (!(ok = savedata_export_pc_file_with_ain(src, dst, ain))) {
                if (!errno)
                    errno = EIO;
                snprintf(store->result->error, sizeof(store->result->error),
                         "Could not convert %.115s to PC format.", name);
                break;
            }
            bool same = false;
            if (was_x4ss || (same_file(store, src, dst, &same) && !same))
                ++store->result->converted;
        } else if (!(ok = copy_file(store, src, dst))) {
            if (!errno)
                errno = EIO;
            break;
        }
        ++*count;
    }
    int failure = errno;
    closedir(dir);
    errno = failure;
    return ok;
}

static bool start_stage(const char *dest, char stage[SAVE_PATH_SIZE], char next[SAVE_PATH_SIZE])
{
    const char *slash = strrchr(dest, '/');
    for (unsigned i = 0; i < 10000; ++i) {
        if (!slash || (size_t)snprintf(stage, SAVE_PATH_SIZE, "%.*s/.save-stage-%04u",
                                       (int)(slash - dest), dest, i) >= SAVE_PATH_SIZE) {
            errno = ENAMETOOLONG;
            break;
        }
        if (!mkdir(stage, 0700))
            return path_join(next, stage, "next") && ensure_dir(next);
        if (errno != EEXIST)
            break;
    }
    *stage = '\0';
    return false;
}

static bool is_valid_backup_name(const char *name)
{
    if (!name || strlen(name) != sizeof("SaveData-20260101-000000-0000") - 1)
        return false;
    if (strncmp(name, "SaveData-", 9) != 0)
        return false;
    for (size_t i = 9; i < 29; ++i) {
        if (i == 17 || i == 24) {
            if (name[i] != '-')
                return false;
        } else if (name[i] < '0' || name[i] > '9') {
            return false;
        }
    }
    return true;
}

static bool backup_path(const char *backups, char path[SAVE_PATH_SIZE])
{
    char id[48], stamp[24], prefix[36];
    time_t now = time(NULL);
    struct tm tm;
    if (!gmtime_r(&now, &tm) || !strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm))
        strcpy(stamp, "00000000-000000");
    snprintf(prefix, sizeof(prefix), "SaveData-%s-", stamp);
    size_t prefix_len = strlen(prefix);
    unsigned start = 0;
    DIR *dir = opendir(backups);
    if (dir) {
        for (struct dirent *entry; (entry = readdir(dir)); ) {
            const char *name = entry->d_name;
            if (!is_valid_backup_name(name) || strncmp(name, prefix, prefix_len) != 0)
                continue;
            unsigned seq = (unsigned)strtoul(name + prefix_len, NULL, 10);
            if (seq + 1 > start)
                start = seq + 1;
        }
        closedir(dir);
    }
    for (unsigned i = start; i < 10000; ++i) {
        snprintf(id, sizeof(id), "%s%04u", prefix, i);
        mode_t kind;
        if (!path_join(path, backups, id) || !inspect(path, &kind))
            return false;
        if (!kind)
            return true;
    }
    errno = ENOSPC;
    return false;
}

static int compare_backup_desc(const void *a, const void *b)
{
    const char *const *left = a;
    const char *const *right = b;
    return strcmp(*right, *left);
}

void hub_save_free_backups(char **names, size_t count)
{
    if (!names)
        return;
    for (size_t i = 0; i < count; ++i)
        free(names[i]);
    free(names);
}

static bool collect_backups(const char *backups, char ***out_names, size_t *out_count)
{
    *out_names = NULL;
    *out_count = 0;
    mode_t kind = 0;
    if (!check_parents(backups, false)) {
        if (errno == ENOENT)
            return true;
        return false;
    }
    if (!inspect(backups, &kind))
        return false;
    if (!kind)
        return true;
    if (kind != S_IFDIR) {
        errno = ENOTDIR;
        return false;
    }
    DIR *dir = opendir(backups);
    if (!dir)
        return errno == ENOENT;
    char **candidates = NULL;
    size_t count = 0, cap = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = !errno;
            break;
        }
        const char *name = entry->d_name;
        if (!is_valid_backup_name(name))
            continue;
        if (count == cap) {
            size_t next = cap ? cap * 2 : 16;
            char **grown = realloc(candidates, next * sizeof(*candidates));
            if (!grown) {
                errno = ENOMEM;
                ok = false;
                break;
            }
            candidates = grown;
            cap = next;
        }
        char *copy = strdup(name);
        if (!copy) {
            errno = ENOMEM;
            ok = false;
            break;
        }
        candidates[count++] = copy;
    }
    int failure = errno;
    closedir(dir);
    if (!ok) {
        hub_save_free_backups(candidates, count);
        errno = failure;
        return false;
    }
    if (count > 1)
        qsort(candidates, count, sizeof(*candidates), compare_backup_desc);

    char path[SAVE_PATH_SIZE];
    size_t kept = 0;
    for (size_t i = 0; i < count; ++i) {
        if (!(ok = path_join(path, backups, candidates[i]))) {
            failure = errno;
            for (size_t j = i; j < count; ++j)
                free(candidates[j]);
            break;
        }
        if (!hub_save_recover(path)) {
            free(candidates[i]);
            continue;
        }
        if (!(ok = inspect(path, &kind))) {
            failure = errno;
            for (size_t j = i; j < count; ++j)
                free(candidates[j]);
            break;
        }
        if (kind == S_IFDIR) {
            candidates[kept++] = candidates[i];
        } else {
            free(candidates[i]);
        }
    }
    if (!ok) {
        hub_save_free_backups(candidates, kept);
        errno = failure;
        return false;
    }
    if (kept == 0) {
        free(candidates);
        return true;
    }
    *out_names = candidates;
    *out_count = kept;
    return true;
}

static bool prune_backups(const char *backups, size_t max_keep)
{
    char **names = NULL;
    size_t count = 0;
    if (!collect_backups(backups, &names, &count))
        return false;
    bool ok = true;
    char path[SAVE_PATH_SIZE];
    for (size_t i = max_keep; i < count; ++i) {
        if (!path_join(path, backups, names[i]) || !hub_remove_tree(path))
            ok = false;
    }
    hub_save_free_backups(names, count);
    return ok;
}

static bool latest_backup(const char *backups, char path[SAVE_PATH_SIZE])
{
    char **names = NULL;
    size_t count = 0;
    if (!collect_backups(backups, &names, &count))
        return false;
    if (count == 0) {
        errno = ENOENT;
        return false;
    }
    bool ok = path_join(path, backups, names[0]);
    int saved = errno;
    hub_save_free_backups(names, count);
    errno = saved;
    return ok;
}

static bool transfer(Store *store, const char *src, const char *dest, const char *backups,
                     enum CopyMode mode, bool merge, bool replace_empty, bool preserve_quicksave,
                     unsigned *copied)
{
    char stage[SAVE_PATH_SIZE] = "", next[SAVE_PATH_SIZE];
    bool pending = false;
    mode_t source, kind;
    if (!check_parents(src, false) || !hub_save_recover(src) || !inspect(src, &source))
        return false;
    if (source != S_IFDIR) {
        errno = source ? ENOTDIR : ENOENT;
        return false;
    }
    bool ok = check_parents(dest, true) && hub_save_recover(dest) && inspect(dest, &kind);
    if (ok && kind && kind != S_IFDIR) {
        errno = ENOTDIR;
        return false;
    }
    if (ok)
        ok = start_stage(dest, stage, next);
    unsigned old_count = 0;
    if (ok && merge && kind) {
        ok = copy_tree(store, dest, next, COPY_ALL, 0, &old_count);
    } else if (ok && preserve_quicksave && kind) {
        char qs_src[SAVE_PATH_SIZE], qs_dst[SAVE_PATH_SIZE];
        mode_t qs_kind = 0;
        if (!(ok = path_join(qs_src, dest, HUB_SAVE_QUICKSAVE_DIR) &&
                   path_join(qs_dst, next, HUB_SAVE_QUICKSAVE_DIR) &&
                   inspect(qs_src, &qs_kind))) {
            /* inspect/path_join failed */
        } else if (qs_kind == S_IFDIR) {
            unsigned qs_copied = 0;
            ok = ensure_dir(qs_dst) && copy_tree(store, qs_src, qs_dst, COPY_ALL, 0, &qs_copied);
        }
    }
    if (ok)
        ok = copy_tree(store, src, next, mode, 0, copied);
    if (ok && (*copied || replace_empty)) {
        bool created_backup = false;
        if (backups && kind) {
            char backup[SAVE_PATH_SIZE];
            unsigned count = 0;
            ok = backup_path(backups, backup) &&
                 transfer(store, dest, backup, NULL, COPY_BACKUP, false, false, false, &count);
            if (ok && count > 0)
                created_backup = true;
        }
        if (ok)
            ok = should_continue(store) && hub_save_publish(stage, dest, kind != 0, &pending);
        if (ok && created_backup)
            (void)prune_backups(backups, HUB_SAVE_MAX_BACKUPS);
    }
    int failure = errno;
    if (pending)
        snprintf(store->result->error, sizeof(store->result->error),
                 "Save publication is pending recovery in %.110s.", stage);
    else if (*stage)
        discard_tree(stage, 0);
    errno = failure;
    return ok;
}

static bool find_dir_icase(const char *parent, const char *candidate, char out[SAVE_PATH_SIZE])
{
    if (!candidate || !*candidate)
        return false;
    DIR *dir = opendir(parent);
    if (!dir)
        return false;
    char match[HUB_NAME_SIZE] = "";
    for (struct dirent *entry; (entry = readdir(dir)); ) {
        if (strlen(entry->d_name) >= sizeof(match))
            continue;
        if (!strcmp(entry->d_name, candidate)) {
            strcpy(match, entry->d_name);
            break;
        }
        if (!*match && !strcasecmp(entry->d_name, candidate))
            strcpy(match, entry->d_name);
    }
    closedir(dir);
    mode_t kind;
    return *match && path_join(out, parent, match) && inspect(out, &kind) && kind == S_IFDIR;
}

static bool run(Store *store, const char *root, const HubGame *game, HubSaveOp op)
{
    char local[HUB_PATH_SIZE], game_dir[HUB_PATH_SIZE], game_root[HUB_PATH_SIZE],
         save_folder[HUB_NAME_SIZE] = "SaveData", target[SAVE_PATH_SIZE],
         sync[SAVE_PATH_SIZE], backups[SAVE_PATH_SIZE];
    HubGame validated;
    if (!hub_game_init(&validated, game->engine, game->name)) {
        errno = EINVAL;
        return false;
    }
    if (!hub_game_save_path(root, &validated, local)) {
        errno = ENAMETOOLONG;
        return false;
    }
    if (!hub_game_save_manager_path(root, &validated, game_dir) ||
        !path_join(backups, game_dir, "Backups") || !path_join(sync, game_dir, "Sync"))
        return false;

    store->ain_path[0] = '\0';
    if (validated.engine == HUB_XSYSTEM4 && hub_game_path(root, &validated, game_root)) {
        hub_system4_save_folder(game_root, save_folder);
        if (op == HUB_SAVE_EXPORT_PC)
            hub_system4_active_script(game_root, store->ain_path);
    }

    unsigned *copied = &store->result->copied;
    mode_t kind;
    switch (op) {
    case HUB_SAVE_PREPARE:
        return path_join(target, game_dir, "Import") && check_parents(target, true) &&
               ensure_dir(target) && ensure_dir(sync);
    case HUB_SAVE_IMPORT: {
        char nested[SAVE_PATH_SIZE];
        if (!path_join(target, game_dir, "Import") ||
            !check_parents(target, false) || !inspect(target, &kind))
            return false;
        if (kind != S_IFDIR) {
            errno = kind ? ENOTDIR : ENOENT;
            return false;
        }
        const char *candidates[] = {save_folder, "SaveData", "SaveDataCN", "SaveData_C", "SaveDataDSR"};
        const char *src_dir = target;
        for (size_t i = 0; i < sizeof(candidates) / sizeof(*candidates); ++i) {
            if (find_dir_icase(target, candidates[i], nested)) {
                src_dir = nested;
                break;
            }
        }
        return transfer(store, src_dir, local, backups,
                        COPY_PUBLIC, true, false, false, copied);
    }
    case HUB_SAVE_EXPORT:
    case HUB_SAVE_EXPORT_PC: {
        char export_dir[HUB_NAME_SIZE + 4];
        if (op == HUB_SAVE_EXPORT_PC) {
            if ((size_t)snprintf(export_dir, sizeof(export_dir), "PC_%s", save_folder) >= sizeof(export_dir)) {
                errno = ENAMETOOLONG;
                return false;
            }
        } else {
            strcpy(export_dir, "SaveData");
        }
        return path_join(target, game_dir, export_dir) &&
               transfer(store, local, target, NULL,
                        op == HUB_SAVE_EXPORT_PC ? COPY_PC : COPY_PUBLIC, false, false, false, copied);
    }
    case HUB_SAVE_BACKUP: {
        bool ok = backup_path(backups, target) &&
                  transfer(store, local, target, NULL, COPY_BACKUP, false, false, false, copied);
        if (ok && *copied > 0)
            (void)prune_backups(backups, HUB_SAVE_MAX_BACKUPS);
        return ok;
    }
    case HUB_SAVE_RESTORE:
        return latest_backup(backups, target) &&
               transfer(store, target, local, backups, COPY_BACKUP, false, true, true, copied);
    case HUB_SAVE_SYNC: {
        if (!check_parents(sync, true) || !hub_save_recover(sync) || !ensure_dir(sync) ||
            !hub_save_recover(local) || !inspect(local, &kind) ||
            !transfer(store, sync, local, backups, COPY_MISSING, true, false, false, copied))
            return false;
        if (!kind && !*copied)
            return true;
        unsigned conflicts = store->result->conflicts;
        unsigned sent = 0;
        bool ok = transfer(store, local, sync, NULL, COPY_MISSING, true, false, false, &sent);
        store->result->conflicts = conflicts;
        *copied += sent;
        return ok;
    }
    case HUB_SAVE_PULL:
        return transfer(store, sync, local, backups, COPY_PUBLIC, true, false, false, copied);
    case HUB_SAVE_PUSH:
        return transfer(store, local, sync, NULL, COPY_PUBLIC, true, false, false, copied);
    case HUB_SAVE_OP_COUNT:
        break;
    }
    errno = EINVAL;
    return false;
}

bool hub_save_run(const char *root, const HubGame *game, HubSaveOp op,
                  const atomic_bool *cancelled, HubSaveResult *result)
{
    *result = (HubSaveResult){0};
    Store *store = calloc(1, sizeof(*store));
    if (!store) {
        snprintf(result->error, sizeof(result->error), "Not enough memory for save transfer.");
        return false;
    }
    store->cancelled = cancelled;
    store->result = result;
    bool ok = should_continue(store) && run(store, root, game, op);
    int failure = errno;
    free(store);
    if (!ok && !*result->error)
        snprintf(result->error, sizeof(result->error), "%s",
                 failure == ECANCELED ? "Cancelled." : strerror(failure ? failure : EIO));
    return ok;
}

bool hub_save_import_from_dir(const char *root, const HubGame *game, const char *source_dir,
                              const atomic_bool *cancelled, HubSaveResult *result)
{
    *result = (HubSaveResult){0};
    if (!root || !*root || !game || !source_dir || !*source_dir) {
        snprintf(result->error, sizeof(result->error), "Invalid arguments for save import.");
        return false;
    }
    Store *store = calloc(1, sizeof(*store));
    if (!store) {
        snprintf(result->error, sizeof(result->error), "Not enough memory for save transfer.");
        return false;
    }
    store->cancelled = cancelled;
    store->result = result;
    bool ok = should_continue(store);
    if (ok) {
        char local[HUB_PATH_SIZE], game_dir[HUB_PATH_SIZE], backups[SAVE_PATH_SIZE];
        HubGame validated;
        if (!hub_game_init(&validated, game->engine, game->name)) {
            errno = EINVAL;
            ok = false;
        } else if (!hub_game_save_path(root, &validated, local)) {
            errno = ENAMETOOLONG;
            ok = false;
        } else if (!hub_game_save_manager_path(root, &validated, game_dir) ||
                   !path_join(backups, game_dir, "Backups")) {
            ok = false;
        } else {
            ok = transfer(store, source_dir, local, backups,
                          COPY_PUBLIC, true, false, false, &store->result->copied);
        }
    }
    int failure = errno;
    free(store);
    if (!ok && !*result->error)
        snprintf(result->error, sizeof(result->error), "%s",
                 failure == ECANCELED ? "Cancelled." : strerror(failure ? failure : EIO));
    return ok;
}

bool hub_save_list_backups(const char *root, const HubGame *game,
                           char ***out_names, size_t *out_count)
{
    if (!out_names || !out_count) {
        errno = EINVAL;
        return false;
    }
    *out_names = NULL;
    *out_count = 0;
    if (!root || !*root || !game) {
        errno = EINVAL;
        return false;
    }
    HubGame validated;
    if (!hub_game_init(&validated, game->engine, game->name)) {
        errno = EINVAL;
        return false;
    }
    char game_dir[HUB_PATH_SIZE], backups[SAVE_PATH_SIZE];
    if (!hub_game_save_manager_path(root, &validated, game_dir) ||
        !path_join(backups, game_dir, "Backups"))
        return false;
    return collect_backups(backups, out_names, out_count);
}

bool hub_save_delete_backup(const char *root, const HubGame *game,
                            const char *backup_name)
{
    if (!root || !*root || !game || !is_valid_backup_name(backup_name)) {
        errno = EINVAL;
        return false;
    }
    HubGame validated;
    if (!hub_game_init(&validated, game->engine, game->name)) {
        errno = EINVAL;
        return false;
    }
    char game_dir[HUB_PATH_SIZE], backups[SAVE_PATH_SIZE], target[SAVE_PATH_SIZE];
    if (!hub_game_save_manager_path(root, &validated, game_dir) ||
        !path_join(backups, game_dir, "Backups") ||
        !path_join(target, backups, backup_name))
        return false;
    mode_t kind = 0;
    if (!check_parents(target, false) || !hub_save_recover(target) || !inspect(target, &kind))
        return false;
    if (kind != S_IFDIR) {
        errno = kind ? ENOTDIR : ENOENT;
        return false;
    }
    return hub_remove_tree(target);
}

bool hub_save_restore_backup(const char *root, const HubGame *game,
                             const char *backup_name,
                             const atomic_bool *cancelled, HubSaveResult *result)
{
    if (!result) {
        errno = EINVAL;
        return false;
    }
    *result = (HubSaveResult){0};
    if (!root || !*root || !game || !is_valid_backup_name(backup_name)) {
        snprintf(result->error, sizeof(result->error), "Invalid backup name.");
        errno = EINVAL;
        return false;
    }
    Store *store = calloc(1, sizeof(*store));
    if (!store) {
        snprintf(result->error, sizeof(result->error), "Not enough memory for save transfer.");
        errno = ENOMEM;
        return false;
    }
    store->cancelled = cancelled;
    store->result = result;
    bool ok = should_continue(store);
    if (ok) {
        char local[HUB_PATH_SIZE], game_dir[HUB_PATH_SIZE],
             backups[SAVE_PATH_SIZE], target[SAVE_PATH_SIZE];
        HubGame validated;
        if (!hub_game_init(&validated, game->engine, game->name)) {
            errno = EINVAL;
            ok = false;
        } else if (!hub_game_save_path(root, &validated, local)) {
            errno = ENAMETOOLONG;
            ok = false;
        } else if (!hub_game_save_manager_path(root, &validated, game_dir) ||
                   !path_join(backups, game_dir, "Backups") ||
                   !path_join(target, backups, backup_name)) {
            ok = false;
        } else {
            ok = transfer(store, target, local, backups,
                          COPY_BACKUP, false, true, true, &store->result->copied);
        }
    }
    int failure = errno;
    free(store);
    if (!ok && !*result->error)
        snprintf(result->error, sizeof(result->error), "%s",
                 failure == ECANCELED ? "Cancelled." : strerror(failure ? failure : EIO));
    return ok;
}
