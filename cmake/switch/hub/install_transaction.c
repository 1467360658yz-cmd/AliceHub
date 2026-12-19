#include "install_transaction.h"
#include "fs_util.h"

#include <dirent.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __SWITCH__
#include <switch.h>
#endif
#ifdef ALICEHUB_VITA
#include <psp2/io/fcntl.h>
#endif

#define INSTALL_DIR ".install-v1"

struct HubInstallTransaction {
    char target[HUB_PATH_SIZE], work[HUB_PATH_SIZE];
    char stage[HUB_PATH_SIZE], backup[HUB_PATH_SIZE], publishing[HUB_PATH_SIZE];
    char replacing[HUB_PATH_SIZE];
    char overlay_journal[HUB_PATH_SIZE], rollback_dir[HUB_PATH_SIZE];
    bool verified, overlay_verified, backed_up, promoted, publishing_new, replacing_copy;
    bool overlay_journal_written;
};

static atomic_flag lock = ATOMIC_FLAG_INIT;

static bool join(char out[HUB_PATH_SIZE], const char *base, const char *part)
{
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s/%s", base, part) < HUB_PATH_SIZE;
}

static bool paths(HubInstallTransaction *tx, const char *root, const HubGame *game)
{
    char engine[HUB_PATH_SIZE], installs[HUB_PATH_SIZE];
    return hub_game_path(root, game, tx->target) &&
           join(engine, root, hub_engines[game->engine].id) &&
           join(installs, engine, INSTALL_DIR) && join(tx->work, installs, game->name) &&
           join(tx->stage, tx->work, "stage") && join(tx->backup, tx->work, "backup") &&
           join(tx->publishing, tx->work, "publishing") &&
           join(tx->replacing, tx->work, "replacing") &&
           join(tx->overlay_journal, tx->work, "overlay-journal") &&
           join(tx->rollback_dir, tx->work, "rollback");
}

static bool commit_device(void)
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

static bool stat_optional(const char *path, struct stat *st)
{
    if (!lstat(path, st))
        return true;
    if (errno != ENOENT)
        return false;
    st->st_mode = 0;
    return true;
}

static bool directory(const char *path, bool *exists)
{
    struct stat st;
    if (!stat_optional(path, &st))
        return false;
    *exists = S_ISDIR(st.st_mode);
    if (st.st_mode && !*exists) {
        errno = ENOTDIR;
        return false;
    }
    return true;
}

static bool mkdir_ok(const char *path)
{
    bool exists;
    return directory(path, &exists) && (exists || !mkdir(path, 0777));
}

static bool mkdir_parents(char *path)
{
    for (char *p = strchr(path, '/'); p; p = strchr(p + 1, '/')) {
        if (p == path || p[-1] == ':')
            continue;
        *p = '\0';
        bool ok = mkdir_ok(path);
        *p = '/';
        if (!ok)
            return false;
    }
    return true;
}

static bool dot_entry(const char *name)
{
    return !strcmp(name, ".") || !strcmp(name, "..");
}

static bool tree(const char *path, bool remove)
{
    if (remove)
        return hub_remove_tree(path);
    struct stat st;
    if (!stat_optional(path, &st))
        return false;
    if (!st.st_mode)
        return false;
    if (!S_ISDIR(st.st_mode)) {
        if (S_ISREG(st.st_mode))
            return true;
        errno = EINVAL;
        return false;
    }
    DIR *dir = opendir(path);
    if (!dir)
        return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = !errno;
            break;
        }
        if (dot_entry(entry->d_name))
            continue;
        char child[HUB_PATH_SIZE];
        if (!join(child, path, entry->d_name) || !tree(child, false)) {
            ok = false;
            break;
        }
    }
    closedir(dir);
    return ok;
}

static bool create_marker(const char *path)
{
    FILE *marker = fopen(path, "wbx");
    return marker && !fclose(marker);
}

static bool restore_copy(const HubInstallTransaction *tx)
{
    bool backup, target;
    struct stat marker;
    return directory(tx->backup, &backup) && backup && tree(tx->backup, false) &&
           stat_optional(tx->replacing, &marker) &&
           (marker.st_mode ? S_ISREG(marker.st_mode) : create_marker(tx->replacing)) &&
           commit_device() &&
           directory(tx->target, &target) && (!target || tree(tx->target, true)) &&
           !hub_copy_dir(tx->backup, tx->target) && commit_device() &&
           !unlink(tx->replacing) && commit_device();
}

static bool vanilla_backup_path(char out[HUB_PATH_SIZE], const char *target_path)
{
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s.vanilla.bak", target_path) < HUB_PATH_SIZE;
}

static bool rollback_file_path(char out[HUB_PATH_SIZE], const HubInstallTransaction *tx, size_t idx)
{
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s/%zu.bak", tx->rollback_dir, idx) < HUB_PATH_SIZE;
}

static void prune_empty_dirs(const char *root, const char *file_path)
{
    size_t stop_len = strlen(root);
    char dir[HUB_PATH_SIZE];
    if (strlen(file_path) >= sizeof(dir))
        return;
    strcpy(dir, file_path);
    for (;;) {
        char *slash = strrchr(dir, '/');
        if (!slash || (size_t)(slash - dir) <= stop_len)
            break;
        *slash = '\0';
        if (rmdir(dir) != 0)
            break;
    }
}

static bool copy_file_exclusive(const char *src, const char *dst)
{
    enum { COPY_BUF = 256 * 1024 };
    unsigned char *buf = malloc(COPY_BUF);
    if (!buf) {
        errno = ENOMEM;
        return false;
    }
    FILE *in = fopen(src, "rb");
    if (!in) {
        int err = errno;
        free(buf);
        errno = err;
        return false;
    }
    FILE *out = fopen(dst, "wbx");
    if (!out) {
        int err = errno;
        fclose(in);
        free(buf);
        errno = err;
        return false;
    }
    bool ok = true;
    for (;;) {
        size_t n = fread(buf, 1, COPY_BUF, in);
        if (n > 0 && fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
        if (n < COPY_BUF) {
            if (ferror(in))
                ok = false;
            break;
        }
    }
    int err = errno;
    if (fclose(out) && ok) {
        err = errno;
        ok = false;
    }
    fclose(in);
    free(buf);
    if (!ok) {
        unlink(dst);
        errno = err ? err : EIO;
    }
    return ok;
}

static bool move_file(const char *src, const char *dst)
{
    if (!rename(src, dst))
        return true;
    if (errno != EXDEV)
        return false;
    if (!copy_file_exclusive(src, dst))
        return false;
    if (unlink(src)) {
        int err = errno;
        unlink(dst);
        errno = err;
        return false;
    }
    return true;
}

typedef struct {
    HubOverlayOpKind kind;
    size_t idx;
    bool had_target;
    char *relative;
} OverlayJournalOp;

static bool parse_size_token(const char **cursor, size_t *out)
{
    const char *p = *cursor;
    if (*p < '0' || *p > '9')
        return false;
    size_t val = 0;
    for (; *p >= '0' && *p <= '9'; ++p) {
        size_t digit = (size_t)(*p - '0');
        if (val > (SIZE_MAX - digit) / 10)
            return false;
        val = val * 10 + digit;
    }
    *cursor = p;
    *out = val;
    return true;
}

static void free_journal_ops(OverlayJournalOp *ops, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        free(ops[i].relative);
    free(ops);
}

static bool parse_overlay_journal(const char *path, OverlayJournalOp **out_ops, size_t *out_count)
{
    *out_ops = NULL;
    *out_count = 0;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    char line[HUB_PATH_SIZE + 64];
    if (!fgets(line, sizeof(line), fp) || strcmp(line, "OVERLAY-V1\n") != 0) {
        fclose(fp);
        errno = EINVAL;
        return false;
    }
    OverlayJournalOp *ops = NULL;
    size_t count = 0, cap = 0;
    bool saw_end = false, ok = true;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        if (!len || line[len - 1] != '\n') {
            ok = false;
            break;
        }
        line[len - 1] = '\0';
        if (strchr(line, '\r')) {
            ok = false;
            break;
        }
        if (!strcmp(line, "END")) {
            saw_end = true;
            break;
        }
        OverlayJournalOp op = {0};
        const char *p = line;
        const char *rel = NULL;
        switch (p[0]) {
        case 'A':
            if (p[1] != ' ') { ok = false; break; }
            op.kind = HUB_OVERLAY_ADD;
            rel = p + 2;
            break;
        case 'B':
            if (p[1] != ' ') { ok = false; break; }
            op.kind = HUB_OVERLAY_BACKUP_REPLACE;
            rel = p + 2;
            break;
        case 'R':
            if (p[1] != ' ') { ok = false; break; }
            p += 2;
            if (!parse_size_token(&p, &op.idx) || *p != ' ') { ok = false; break; }
            op.kind = HUB_OVERLAY_REPLACE;
            rel = p + 1;
            break;
        case 'V':
            if (p[1] != ' ') { ok = false; break; }
            p += 2;
            if (!parse_size_token(&p, &op.idx) || p[0] != ' ' ||
                (p[1] != '0' && p[1] != '1') || p[2] != ' ') {
                ok = false;
                break;
            }
            op.kind = HUB_OVERLAY_RESTORE;
            op.had_target = (p[1] == '1');
            rel = p + 3;
            break;
        case 'D':
            if (p[1] != ' ') { ok = false; break; }
            p += 2;
            if (!parse_size_token(&p, &op.idx) || *p != ' ') { ok = false; break; }
            op.kind = HUB_OVERLAY_DELETE;
            rel = p + 1;
            break;
        default:
            ok = false;
            break;
        }
        if (!ok || !rel || !hub_install_relative_path(rel)) {
            ok = false;
            break;
        }
        if (count == cap) {
            size_t next = cap ? cap * 2 : 16;
            OverlayJournalOp *grown = realloc(ops, next * sizeof(*grown));
            if (!grown) {
                ok = false;
                errno = ENOMEM;
                break;
            }
            ops = grown;
            cap = next;
        }
        op.relative = strdup(rel);
        if (!op.relative) {
            ok = false;
            errno = ENOMEM;
            break;
        }
        ops[count++] = op;
    }
    if (ok && (!saw_end || fgetc(fp) != EOF || ferror(fp)))
        ok = false;
    fclose(fp);
    if (!ok) {
        free_journal_ops(ops, count);
        if (!errno)
            errno = EINVAL;
        return false;
    }
    *out_ops = ops;
    *out_count = count;
    return true;
}

static bool validate_no_symlink_ancestors(const char *root_dir, const char *relative, bool allow_missing)
{
    char prefix[HUB_PATH_SIZE];
    size_t pos = strlen(root_dir);
    if (pos >= sizeof(prefix)) {
        errno = ENAMETOOLONG;
        return false;
    }
    memcpy(prefix, root_dir, pos + 1);
    for (const char *p = relative; *p;) {
        const char *slash = strchr(p, '/');
        if (!slash)
            break;
        size_t len = (size_t)(slash - p);
        if (pos + 1 + len >= sizeof(prefix)) {
            errno = ENAMETOOLONG;
            return false;
        }
        prefix[pos++] = '/';
        memcpy(prefix + pos, p, len);
        pos += len;
        prefix[pos] = '\0';
        struct stat st;
        if (!stat_optional(prefix, &st))
            return false;
        if (!st.st_mode) {
            if (allow_missing)
                return true;
            errno = ENOENT;
            return false;
        }
        if (!S_ISDIR(st.st_mode)) {
            errno = S_ISLNK(st.st_mode) ? ELOOP : ENOTDIR;
            return false;
        }
        p = slash + 1;
    }
    return true;
}

static bool rollback_overlay_op(const HubInstallTransaction *tx, const OverlayJournalOp *op)
{
    char target_path[HUB_PATH_SIZE], bak_path[HUB_PATH_SIZE], rb_path[HUB_PATH_SIZE];
    struct stat tgt_st, bak_st, rb_st;
    if (!validate_no_symlink_ancestors(tx->target, op->relative, true) ||
        !join(target_path, tx->target, op->relative))
        return false;
    switch (op->kind) {
    case HUB_OVERLAY_ADD:
        if (!stat_optional(target_path, &tgt_st))
            return false;
        if (tgt_st.st_mode) {
            if (!S_ISREG(tgt_st.st_mode) || unlink(target_path))
                return false;
        }
        prune_empty_dirs(tx->target, target_path);
        return true;

    case HUB_OVERLAY_BACKUP_REPLACE:
        if (!vanilla_backup_path(bak_path, target_path) ||
            !stat_optional(bak_path, &bak_st) || !stat_optional(target_path, &tgt_st))
            return false;
        if (!bak_st.st_mode)
            return true;
        if (!S_ISREG(bak_st.st_mode)) {
            errno = EINVAL;
            return false;
        }
        if (tgt_st.st_mode) {
            if (!S_ISREG(tgt_st.st_mode) || unlink(target_path))
                return false;
        }
        return move_file(bak_path, target_path);

    case HUB_OVERLAY_REPLACE:
        if (!rollback_file_path(rb_path, tx, op->idx) ||
            !stat_optional(rb_path, &rb_st) || !stat_optional(target_path, &tgt_st))
            return false;
        if (!rb_st.st_mode)
            return true;
        if (!S_ISREG(rb_st.st_mode)) {
            errno = EINVAL;
            return false;
        }
        if (tgt_st.st_mode) {
            if (!S_ISREG(tgt_st.st_mode) || unlink(target_path))
                return false;
        }
        return mkdir_parents(target_path) && move_file(rb_path, target_path);

    case HUB_OVERLAY_RESTORE:
        if (!vanilla_backup_path(bak_path, target_path) ||
            !rollback_file_path(rb_path, tx, op->idx) ||
            !stat_optional(bak_path, &bak_st) ||
            !stat_optional(target_path, &tgt_st) ||
            !stat_optional(rb_path, &rb_st))
            return false;
        if (!bak_st.st_mode) {
            if (!tgt_st.st_mode || !S_ISREG(tgt_st.st_mode)) {
                errno = EINVAL;
                return false;
            }
            if (!move_file(target_path, bak_path))
                return false;
            tgt_st.st_mode = 0;
        }
        if (op->had_target && rb_st.st_mode) {
            if (!S_ISREG(rb_st.st_mode) || tgt_st.st_mode) {
                errno = EINVAL;
                return false;
            }
            if (!mkdir_parents(target_path) || !move_file(rb_path, target_path))
                return false;
        }
        return true;

    case HUB_OVERLAY_DELETE:
        if (!rollback_file_path(rb_path, tx, op->idx) ||
            !stat_optional(rb_path, &rb_st) || !stat_optional(target_path, &tgt_st))
            return false;
        if (!rb_st.st_mode)
            return true;
        if (!S_ISREG(rb_st.st_mode) || tgt_st.st_mode) {
            errno = EINVAL;
            return false;
        }
        return mkdir_parents(target_path) && move_file(rb_path, target_path);
    }
    errno = EINVAL;
    return false;
}

static bool rollback_overlay_journal(const HubInstallTransaction *tx)
{
    OverlayJournalOp *ops = NULL;
    size_t count = 0;
    if (!parse_overlay_journal(tx->overlay_journal, &ops, &count))
        return false;
    bool ok = true;
    for (size_t i = count; i-- > 0;) {
        if (!rollback_overlay_op(tx, &ops[i])) {
            ok = false;
            break;
        }
    }
    free_journal_ops(ops, count);
    if (!ok)
        return false;
    return commit_device() && !unlink(tx->overlay_journal) && commit_device();
}

static bool recover_one(const HubInstallTransaction *tx)
{
    bool work, backup, target;
    if (!directory(tx->work, &work) || !directory(tx->backup, &backup))
        return false;
    if (!work)
        return true;
    struct stat journal, replacing, overlay;
    if (!stat_optional(tx->publishing, &journal) || !stat_optional(tx->replacing, &replacing) ||
        !stat_optional(tx->overlay_journal, &overlay))
        return false;
    if (overlay.st_mode)
        return !journal.st_mode && !replacing.st_mode && !backup &&
               S_ISREG(overlay.st_mode) && rollback_overlay_journal(tx) &&
               tree(tx->work, true) && commit_device();
    if (replacing.st_mode)
        return !journal.st_mode && S_ISREG(replacing.st_mode) && restore_copy(tx) &&
               tree(tx->work, true) && commit_device();
    if (journal.st_mode && (backup || !S_ISREG(journal.st_mode) ||
        !directory(tx->target, &target) || (target && !tree(tx->target, true)) || !commit_device()))
        return false;
    if (backup) {
        if (!directory(tx->target, &target))
            return false;
        if (!target && (rename(tx->backup, tx->target) || !commit_device()))
            return false;
    }
    return tree(tx->work, true) && commit_device();
}

static bool collect_dir_names(const char *folder, bool copies_only, char ***out_names, size_t *out_count)
{
    *out_names = NULL;
    *out_count = 0;
    DIR *dir = opendir(folder);
    if (!dir)
        return false;
    char **names = NULL;
    size_t count = 0, capacity = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = !errno;
            break;
        }
        const char *name = entry->d_name;
        if (dot_entry(name))
            continue;
        if (copies_only && (strncmp(name, ".hub-copy-", 10) != 0 || !name[10] ||
            strspn(name + 10, "0123456789") != strlen(name + 10)))
            continue;
        if (count == capacity) {
            size_t next = capacity ? capacity * 2 : 16;
            char **grown = realloc(names, next * sizeof(*grown));
            if (!grown) {
                errno = ENOMEM;
                ok = false;
                break;
            }
            names = grown;
            capacity = next;
        }
        size_t len = strlen(name) + 1;
        names[count] = malloc(len);
        if (!names[count]) {
            errno = ENOMEM;
            ok = false;
            break;
        }
        memcpy(names[count++], name, len);
    }
    int saved = errno;
    if (closedir(dir) && ok) {
        saved = errno;
        ok = false;
    }
    if (!ok) {
        for (size_t i = 0; i < count; ++i)
            free(names[i]);
        free(names);
        errno = saved;
        return false;
    }
    *out_names = names;
    *out_count = count;
    return true;
}

static bool recover_orphaned_copies(const char *folder)
{
    bool exists;
    if (!directory(folder, &exists))
        return false;
    if (!exists)
        return true;
    char **names = NULL;
    size_t count = 0;
    if (!collect_dir_names(folder, true, &names, &count))
        return false;
    bool ok = true;
    for (size_t i = 0; i < count; ++i) {
        char child[HUB_PATH_SIZE];
        if (!join(child, folder, names[i]) || !hub_remove_tree(child) || !commit_device())
            ok = false;
        free(names[i]);
    }
    free(names);
    return ok;
}

static bool recover_engine(const char *root, HubEngine engine)
{
    char folder[HUB_PATH_SIZE], installs[HUB_PATH_SIZE];
    bool exists;
    if (!join(folder, root, hub_engines[engine].id) || !join(installs, folder, INSTALL_DIR))
        return false;
    bool copies_ok = recover_orphaned_copies(folder);
    if (!directory(installs, &exists))
        return false;
    if (!exists)
        return copies_ok;
    char **names = NULL;
    size_t count = 0;
    if (!collect_dir_names(installs, false, &names, &count))
        return false;
    bool ok = copies_ok;
    for (size_t i = 0; i < count; ++i) {
        HubGame game;
        HubInstallTransaction tx;
        if (!hub_install_relative_path(names[i]) || !hub_game_init(&game, engine, names[i]) ||
            !paths(&tx, root, &game) || !recover_one(&tx))
            ok = false;
        free(names[i]);
    }
    free(names);
    return ok;
}

bool hub_install_recover(const char *root)
{
    if (atomic_flag_test_and_set(&lock)) {
        errno = EBUSY;
        return false;
    }
    bool ok = true;
    for (HubEngine engine = 0; engine < HUB_ENGINE_COUNT; ++engine)
        if (!recover_engine(root, engine))
            ok = false;
    char local_work[HUB_PATH_SIZE];
    if (!join(local_work, root, ".local-import-v1")) {
        ok = false;
    } else {
        struct stat st;
        if (!lstat(local_work, &st)) {
            if (!hub_remove_tree(local_work) || !commit_device())
                ok = false;
        } else if (errno != ENOENT) {
            ok = false;
        }
    }
    atomic_flag_clear(&lock);
    return ok;
}

bool hub_install_pending(const char *root, const HubGame *game)
{
    HubInstallTransaction tx;
    struct stat st;
    if (!paths(&tx, root, game))
        return false;
    return !lstat(tx.work, &st) || errno != ENOENT;
}

static void release(HubInstallTransaction *tx)
{
    free(tx);
    atomic_flag_clear(&lock);
}

bool hub_install_relative_path(const char *path)
{
    const char *start = path;
    for (const char *p = path;; ++p) {
        if (!*p || *p == '/') {
            if (p == start || p[-1] == '.' || p[-1] == ' ' || p - start > 255)
                return false;
            if (!*p)
                return true;
            start = p + 1;
        } else if ((unsigned char)*p < 32 || *p == 127 || strchr("\\:*?\"<>|", *p)) {
            return false;
        }
    }
}

HubInstallTransaction *hub_install_begin(const char *root, const HubGame *game)
{
    HubGame validated;
    if (!memchr(game->name, 0, sizeof(game->name)) || !hub_install_relative_path(game->name) ||
        !hub_game_init(&validated, game->engine, game->name)) {
        errno = EINVAL;
        return NULL;
    }
    if (atomic_flag_test_and_set(&lock)) {
        errno = EBUSY;
        return NULL;
    }
    HubInstallTransaction *tx = calloc(1, sizeof(*tx));
    bool exists;
    if (!tx || !paths(tx, root, &validated) || !mkdir_parents(tx->target) ||
        !directory(tx->target, &exists) || !recover_one(tx) ||
        !mkdir_parents(tx->stage) || !mkdir_ok(tx->stage)) {
        release(tx);
        return NULL;
    }
    return tx;
}

const char *hub_install_stage(const HubInstallTransaction *tx)
{
    return tx->stage;
}

const char *hub_install_work(const HubInstallTransaction *tx)
{
    return tx->work;
}

bool hub_install_stage_file(HubInstallTransaction *tx, const char *relative,
                            char path[HUB_PATH_SIZE])
{
    struct stat st;
    tx->verified = false;
    tx->overlay_verified = false;
    return hub_install_relative_path(relative) && join(path, tx->stage, relative) &&
           mkdir_parents(path) && stat_optional(path, &st) &&
           (!st.st_mode || S_ISREG(st.st_mode));
}

bool hub_install_verify(HubInstallTransaction *tx, HubInstallVerify verify, void *context)
{
    bool exists;
    tx->overlay_verified = false;
    tx->verified = verify && directory(tx->stage, &exists) && exists &&
                   tree(tx->stage, false) && verify(tx->stage, context);
    return tx->verified;
}

bool hub_install_verify_overlay(HubInstallTransaction *tx, HubInstallVerify verify, void *context)
{
    bool stage_exists, target_exists;
    tx->verified = false;
    tx->overlay_verified = verify && directory(tx->stage, &stage_exists) && stage_exists &&
                           tree(tx->stage, false) &&
                           directory(tx->target, &target_exists) && target_exists &&
                           verify(tx->target, context);
    return tx->overlay_verified;
}

static bool commit(HubInstallTransaction *tx, bool replace)
{
    if (!tx->verified || tx->backed_up || tx->promoted || tx->publishing_new || tx->replacing_copy) {
        errno = EINVAL;
        return false;
    }
    bool exists;
    if (!directory(tx->target, &exists) || !commit_device())
        return false;
    if (exists && !replace) {
        errno = EEXIST;
        return false;
    }
    if (exists) {
        if (!rename(tx->target, tx->backup)) {
            tx->backed_up = true;
            if (!commit_device() || rename(tx->stage, tx->target))
                return false;
            tx->promoted = true;
            if (!commit_device())
                return false;
        } else {
            if (hub_copy_dir(tx->target, tx->backup) || !commit_device())
                return false;
            if (!create_marker(tx->replacing))
                return false;
            tx->replacing_copy = true;
            if (!commit_device() || !tree(tx->target, true) ||
                hub_copy_dir(tx->stage, tx->target) || !commit_device() ||
                unlink(tx->replacing) || !commit_device())
                return false;
            tx->replacing_copy = false;
        }
    } else {
        struct stat st;
        if (!lstat(tx->target, &st)) {
            errno = EEXIST;
            return false;
        }
        if (errno != ENOENT)
            return false;
        FILE *journal = fopen(tx->publishing, "wbx");
        if (!journal) return false;
        if (fclose(journal) || !commit_device()) {
            int err = errno;
            unlink(tx->publishing);
            commit_device();
            errno = err;
            return false;
        }
        tx->publishing_new = true;
        if (hub_rename_dir(tx->stage, tx->target)) {
            int err = errno;
            if (err == EEXIST) {
                tx->publishing_new = false;
                unlink(tx->publishing);
                commit_device();
            }
            errno = err;
            return false;
        }
        if (!commit_device() || unlink(tx->publishing) || !commit_device())
            return false;
        tx->publishing_new = false;
    }
    if (tree(tx->work, true))
        commit_device();
    release(tx);
    return true;
}

static int compare_strcasecmp(const void *a, const void *b)
{
    const char *const *x = a;
    const char *const *y = b;
    return strcasecmp(*x, *y);
}

static bool validate_overlay_ops(const HubInstallTransaction *tx, const HubOverlayOp *ops, size_t count)
{
    if (count == 0)
        return true;
    const char **sorted = malloc(count * sizeof(*sorted));
    if (!sorted) {
        errno = ENOMEM;
        return false;
    }
    bool ok = true;
    for (size_t i = 0; i < count; ++i) {
        if (!ops[i].relative || !hub_install_relative_path(ops[i].relative)) {
            errno = EINVAL;
            ok = false;
            break;
        }
        sorted[i] = ops[i].relative;
    }
    if (ok) {
        qsort(sorted, count, sizeof(*sorted), compare_strcasecmp);
        for (size_t i = 1; i < count; ++i) {
            if (!strcasecmp(sorted[i - 1], sorted[i])) {
                errno = EINVAL;
                ok = false;
                break;
            }
        }
    }
    for (size_t i = 0; ok && i < count; ++i) {
        char stage_path[HUB_PATH_SIZE], target_path[HUB_PATH_SIZE];
        char bak_path[HUB_PATH_SIZE], rb_path[HUB_PATH_SIZE];
        struct stat st;
        if (!join(target_path, tx->target, ops[i].relative)) {
            errno = ENAMETOOLONG;
            ok = false;
            break;
        }
        if (!validate_no_symlink_ancestors(tx->target, ops[i].relative,
                                           ops[i].kind == HUB_OVERLAY_ADD)) {
            ok = false;
            break;
        }
        if ((ops[i].kind == HUB_OVERLAY_ADD || ops[i].kind == HUB_OVERLAY_BACKUP_REPLACE ||
             ops[i].kind == HUB_OVERLAY_REPLACE) &&
            !validate_no_symlink_ancestors(tx->stage, ops[i].relative, false)) {
            ok = false;
            break;
        }
        if (ops[i].kind == HUB_OVERLAY_BACKUP_REPLACE || ops[i].kind == HUB_OVERLAY_RESTORE) {
            char rel_bak[HUB_PATH_SIZE];
            if ((size_t)snprintf(rel_bak, sizeof(rel_bak), "%s.vanilla.bak", ops[i].relative) >= sizeof(rel_bak)) {
                errno = ENAMETOOLONG;
                ok = false;
                break;
            }
            const char *key = rel_bak;
            if (bsearch(&key, sorted, count, sizeof(*sorted), compare_strcasecmp)) {
                errno = EINVAL;
                ok = false;
                break;
            }
        }
        switch (ops[i].kind) {
        case HUB_OVERLAY_ADD:
            if (!join(stage_path, tx->stage, ops[i].relative) ||
                !stat_optional(stage_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(target_path, &st) || st.st_mode)
                ok = false;
            break;
        case HUB_OVERLAY_BACKUP_REPLACE:
            if (!join(stage_path, tx->stage, ops[i].relative) ||
                !vanilla_backup_path(bak_path, target_path) ||
                !stat_optional(stage_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(target_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(bak_path, &st) || st.st_mode)
                ok = false;
            break;
        case HUB_OVERLAY_REPLACE:
            if (!join(stage_path, tx->stage, ops[i].relative) ||
                !rollback_file_path(rb_path, tx, i) ||
                !stat_optional(stage_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(target_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(rb_path, &st) || st.st_mode)
                ok = false;
            break;
        case HUB_OVERLAY_RESTORE:
            if (!vanilla_backup_path(bak_path, target_path) ||
                !rollback_file_path(rb_path, tx, i) ||
                !stat_optional(bak_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(target_path, &st) ||
                (ops[i].had_target ? !S_ISREG(st.st_mode) : (st.st_mode != 0)) ||
                !stat_optional(rb_path, &st) || st.st_mode)
                ok = false;
            break;
        case HUB_OVERLAY_DELETE:
            if (!rollback_file_path(rb_path, tx, i) ||
                !stat_optional(target_path, &st) || !S_ISREG(st.st_mode) ||
                !stat_optional(rb_path, &st) || st.st_mode)
                ok = false;
            break;
        default:
            errno = EINVAL;
            ok = false;
            break;
        }
    }
    free(sorted);
    return ok;
}

static bool execute_overlay_op(const HubInstallTransaction *tx, const HubOverlayOp *op, size_t idx)
{
    char stage_path[HUB_PATH_SIZE], target_path[HUB_PATH_SIZE];
    char bak_path[HUB_PATH_SIZE], rb_path[HUB_PATH_SIZE];
    if (!validate_no_symlink_ancestors(tx->target, op->relative, op->kind == HUB_OVERLAY_ADD) ||
        !join(target_path, tx->target, op->relative))
        return false;
    switch (op->kind) {
    case HUB_OVERLAY_ADD:
        return join(stage_path, tx->stage, op->relative) &&
               mkdir_parents(target_path) &&
               move_file(stage_path, target_path);

    case HUB_OVERLAY_BACKUP_REPLACE:
        return join(stage_path, tx->stage, op->relative) &&
               vanilla_backup_path(bak_path, target_path) &&
               move_file(target_path, bak_path) &&
               move_file(stage_path, target_path);

    case HUB_OVERLAY_REPLACE:
        return join(stage_path, tx->stage, op->relative) &&
               rollback_file_path(rb_path, tx, idx) &&
               move_file(target_path, rb_path) &&
               move_file(stage_path, target_path);

    case HUB_OVERLAY_RESTORE:
        if (!vanilla_backup_path(bak_path, target_path) ||
            !rollback_file_path(rb_path, tx, idx))
            return false;
        if (op->had_target && !move_file(target_path, rb_path))
            return false;
        return move_file(bak_path, target_path);

    case HUB_OVERLAY_DELETE:
        if (!rollback_file_path(rb_path, tx, idx) ||
            !move_file(target_path, rb_path))
            return false;
        prune_empty_dirs(tx->target, target_path);
        return true;
    }
    errno = EINVAL;
    return false;
}

bool hub_install_overlay_commit(HubInstallTransaction *tx, const HubOverlayOp *ops, size_t count)
{
    if (!tx || !tx->overlay_verified || tx->backed_up || tx->promoted || tx->publishing_new ||
        tx->replacing_copy || tx->overlay_journal_written || (count && !ops)) {
        errno = EINVAL;
        return false;
    }
    bool target_exists;
    if (!directory(tx->target, &target_exists) || !target_exists) {
        if (!errno)
            errno = ENOENT;
        return false;
    }
    if (!validate_overlay_ops(tx, ops, count))
        return false;
    bool needs_rollback_dir = false;
    for (size_t i = 0; i < count; ++i) {
        if (ops[i].kind == HUB_OVERLAY_REPLACE || ops[i].kind == HUB_OVERLAY_DELETE ||
            (ops[i].kind == HUB_OVERLAY_RESTORE && ops[i].had_target)) {
            needs_rollback_dir = true;
            break;
        }
    }
    if (needs_rollback_dir && !mkdir_ok(tx->rollback_dir))
        return false;

    char tmp_journal[HUB_PATH_SIZE];
    if (!join(tmp_journal, tx->work, "overlay-journal.tmp")) {
        errno = ENAMETOOLONG;
        return false;
    }
    FILE *fp = fopen(tmp_journal, "wbx");
    if (!fp)
        return false;
    bool wrote = fputs("OVERLAY-V1\n", fp) != EOF;
    for (size_t i = 0; wrote && i < count; ++i) {
        int rc = -1;
        switch (ops[i].kind) {
        case HUB_OVERLAY_ADD:
            rc = fprintf(fp, "A %s\n", ops[i].relative);
            break;
        case HUB_OVERLAY_BACKUP_REPLACE:
            rc = fprintf(fp, "B %s\n", ops[i].relative);
            break;
        case HUB_OVERLAY_REPLACE:
            rc = fprintf(fp, "R %zu %s\n", i, ops[i].relative);
            break;
        case HUB_OVERLAY_RESTORE:
            rc = fprintf(fp, "V %zu %d %s\n", i, ops[i].had_target ? 1 : 0, ops[i].relative);
            break;
        case HUB_OVERLAY_DELETE:
            rc = fprintf(fp, "D %zu %s\n", i, ops[i].relative);
            break;
        }
        if (rc < 0)
            wrote = false;
    }
    if (wrote && fputs("END\n", fp) == EOF)
        wrote = false;
    if (wrote && fflush(fp))
        wrote = false;
#ifndef ALICEHUB_VITA
    if (wrote && fsync(fileno(fp)) != 0 && errno != EINVAL && errno != ENOSYS)
        wrote = false;
#endif
    if (fclose(fp))
        wrote = false;
    if (!wrote || !commit_device()) {
        int err = errno;
        unlink(tmp_journal);
        errno = err ? err : EIO;
        return false;
    }
    if (rename(tmp_journal, tx->overlay_journal)) {
        int err = errno;
        unlink(tmp_journal);
        errno = err;
        return false;
    }
    tx->overlay_journal_written = true;
    if (!commit_device())
        return false;

    for (size_t i = 0; i < count; ++i) {
        if (!execute_overlay_op(tx, &ops[i], i))
            return false;
    }

    if (!commit_device() || unlink(tx->overlay_journal) || !commit_device())
        return false;
    tx->overlay_journal_written = false;
    if (tree(tx->work, true))
        commit_device();
    release(tx);
    return true;
}

bool hub_install_commit(HubInstallTransaction *tx)
{
    return commit(tx, true);
}

bool hub_install_commit_new(HubInstallTransaction *tx)
{
    return commit(tx, false);
}

bool hub_install_rollback(HubInstallTransaction *tx)
{
    bool ok;
    if (tx->overlay_journal_written) {
        ok = rollback_overlay_journal(tx) && tree(tx->work, true) && commit_device();
    } else {
        ok = (!tx->replacing_copy || restore_copy(tx)) &&
             (!tx->publishing_new || tree(tx->target, true)) &&
             (!tx->promoted || !rename(tx->target, tx->stage)) &&
             (!tx->backed_up || !rename(tx->backup, tx->target)) &&
             commit_device() && tree(tx->work, true) && commit_device();
    }
    release(tx);
    return ok;
}
