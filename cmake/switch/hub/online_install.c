#if !defined(__SWITCH__) && defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "online_install.h"
#include "install_transaction.h"
#include "local_import.h"
#include "platform.h"

#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <sys/statvfs.h>
#endif
#include <time.h>
#include <unistd.h>

#define HEADROOM UINT64_C(67108864)
#define EXPANSION_LIMIT (UINT64_C(8) * 1024 * 1024 * 1024)
#define ONLINE_IO_BUFFER (256 * 1024)
#define ONLINE_SPACE_CHECK_BYTES (UINT64_C(16) * 1024 * 1024)
#define ONLINE_SPACE_CHECK_FILES 64u
#define ONLINE_PROGRESS_BYTES (UINT64_C(2) * 1024 * 1024)
#define ONLINE_PROGRESS_MS UINT64_C(200)

static uint64_t online_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * UINT64_C(1000) + (uint64_t)ts.tv_nsec / UINT64_C(1000000);
}

static bool write_all(int fd, const unsigned char *buf, size_t len)
{
    size_t offset = 0;
    while (offset < len) {
        ssize_t written = write(fd, buf + offset, len - offset);
        if (written < 0) {
            if (errno == EINTR)
                continue;
            return false;
        }
        if (written == 0)
            return false;
        offset += (size_t)written;
    }
    return true;
}

static bool fail(OnlineTransfer *transfer, const char *reason)
{
    snprintf(transfer->error, sizeof(transfer->error), "%s", reason);
    return false;
}

static bool join(char path[HUB_PATH_SIZE], const char *base, const char *name)
{
    return (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s", base, name) < HUB_PATH_SIZE;
}

static bool cache_root_path(char path[HUB_PATH_SIZE])
{
    return join(path, hub_root(), ".online-v1");
}

static bool cache_path(const char *id, char path[HUB_PATH_SIZE])
{
    char root[HUB_PATH_SIZE];
    return *id && strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789_-") == strlen(id) &&
           cache_root_path(root) && join(path, root, id);
}

static bool ensure_dir(const char *path)
{
    if (!mkdir(path, 0777))
        return true;
    struct stat st;
    return errno == EEXIST && !lstat(path, &st) && S_ISDIR(st.st_mode);
}

bool online_clear_cache(const char *id)
{
    char cache[HUB_PATH_SIZE];
    if (!cache_path(id, cache))
        return false;
    DIR *dir = opendir(cache);
    if (!dir)
        return errno == ENOENT;
    char **names = NULL;
    size_t count = 0, cap = 0;
    bool okay = true;
    for (;;) {
        errno = 0;
        const struct dirent *e = readdir(dir);
        if (!e) {
            okay = okay && !errno;
            break;
        }
        size_t len = strspn(e->d_name, "0123456789abcdef");
        if (len != ONLINE_SHA_SIZE - 1 ||
            (strcmp(e->d_name + len, ".part") && strcmp(e->d_name + len, ".resume")))
            continue;
        if (count == cap) {
            size_t next = cap ? cap * 2 : 16;
            char **grown = realloc(names, next * sizeof(*names));
            if (!grown) {
                okay = false;
                break;
            }
            names = grown;
            cap = next;
        }
        char *copy = strdup(e->d_name);
        if (!copy) {
            okay = false;
            break;
        }
        names[count++] = copy;
    }
    closedir(dir);
    for (size_t i = 0; i < count; ++i) {
        char path[HUB_PATH_SIZE];
        if (!join(path, cache, names[i]) || (unlink(path) && errno != ENOENT))
            okay = false;
        free(names[i]);
    }
    free(names);
    return okay && (!rmdir(cache) || errno == ENOENT);
}

static bool available(uint64_t *bytes)
{
    struct statvfs st;
    if (statvfs(hub_root(), &st))
        return false;
    uint64_t unit = st.f_frsize ? (uint64_t)st.f_frsize : (uint64_t)st.f_bsize;
    if (!unit)
        return false;
    uint64_t avail = (uint64_t)st.f_bavail;
    *bytes = avail > UINT64_MAX / unit ? UINT64_MAX : avail * unit;
    return true;
}

static bool owned(const char *root, const char *id)
{
    char path[HUB_PATH_SIZE], owner[256];
    if (!join(path, root, ONLINE_MARKER))
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    size_t n = fread(owner, 1, sizeof(owner), f);
    bool okay = n == strlen(id) && !memcmp(owner, id, n) && !ferror(f);
    fclose(f);
    return okay;
}

static bool plan_target(const char *id, const OnlineManifest *manifest,
                        OnlinePlan *plan, OnlineTransfer *transfer)
{
    HubEngine engine = HUB_ENGINE_COUNT;
    for (size_t i = 0; i < manifest->count; ++i) {
        const OnlineEntry *entry = &manifest->files[i];
        plan->archives |= entry->extract;
        HubEngine candidate = online_boot_marker(entry->path);
        if (candidate != HUB_ENGINE_COUNT && (engine == HUB_ENGINE_COUNT || candidate > engine))
            engine = candidate;
    }
    char path[HUB_PATH_SIZE];
    if (engine == HUB_ENGINE_COUNT || !hub_game_init(&plan->game, engine, manifest->folder) ||
        !hub_game_path(hub_root(), &plan->game, path))
        return fail(transfer, "No supported engine or install path in this manifest");
    struct stat st;
    plan->conflict = plan->installed = false;
    if (!lstat(path, &st)) {
        plan->installed = S_ISDIR(st.st_mode) && owned(path, id);
        plan->conflict = !plan->installed;
    } else if (errno != ENOENT) {
        return fail(transfer, "Could not check the SD install path");
    }
    plan->stage_bytes = manifest->direct_bytes;
    if (!available(&plan->available_bytes))
        return fail(transfer, "Could not read free SD space");
    return true;
}

bool online_inspect(const char *id, OnlinePlan *plan, OnlineTransfer *transfer)
{
    OnlineManifest manifest = {0};
    char cache[HUB_PATH_SIZE];
    *plan = (OnlinePlan){0};
    if (!cache_path(id, cache) || !online_fetch_manifest(id, &manifest, transfer))
        return false;
    bool okay = plan_target(id, &manifest, plan, transfer);
    if (okay)
        for (size_t i = 0; i < manifest.count; ++i)
            plan->download_bytes += manifest.files[i].size - online_cached_bytes(id, &manifest.files[i], cache);
    online_manifest_free(&manifest);
    return okay;
}

static int open_stage_output(const char *dest)
{
    struct stat st;
    if (!lstat(dest, &st)) {
        if (!S_ISREG(st.st_mode) || unlink(dest))
            return -1;
    } else if (errno != ENOENT) {
        return -1;
    }
#ifdef O_BINARY
    return open(dest, O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0666);
#else
    return open(dest, O_WRONLY | O_CREAT | O_TRUNC, 0666);
#endif
}

static bool copy_payload(const char *source, const char *dest, const OnlineEntry *entry,
                         OnlineTransfer *transfer, OnlineStep step,
                         uint64_t done_base, uint64_t total_bytes)
{
    unsigned char *block = malloc(ONLINE_IO_BUFFER);
    if (!block)
        return fail(transfer, "Out of memory while staging game file");
    FILE *in = fopen(source, "rb");
    if (!in) {
        free(block);
        return fail(transfer, "Could not read verified payload");
    }
    int fd = open_stage_output(dest);
    bool okay = fd >= 0;
    uint64_t bytes = 0, last_report_bytes = 0;
    uint64_t last_report_ms = online_monotonic_ms();
    if (okay) {
        while (!transfer->stopping(transfer->context)) {
            size_t n = fread(block, 1, ONLINE_IO_BUFFER, in);
            if (n > 0) {
                if (!write_all(fd, block, n)) {
                    okay = false;
                    break;
                }
                bytes += n;
                if (step) {
                    uint64_t now_ms = online_monotonic_ms();
                    if (bytes - last_report_bytes >= ONLINE_PROGRESS_BYTES ||
                        (now_ms >= last_report_ms && now_ms - last_report_ms >= ONLINE_PROGRESS_MS)) {
                        last_report_bytes = bytes;
                        last_report_ms = now_ms;
                        char msg[160];
                        snprintf(msg, sizeof(msg), "Staging (%" PRIu64 " MB): %.80s",
                                 bytes / UINT64_C(1048576), entry->path);
                        step(transfer->context, msg, done_base + bytes, total_bytes);
                    }
                }
            }
            if (n < ONLINE_IO_BUFFER)
                break;
        }
        okay = okay && !transfer->stopping(transfer->context) && !ferror(in) && bytes == entry->size;
        if (close(fd) != 0)
            okay = false;
    }
    fclose(in);
    free(block);
    if (!okay) {
        unlink(dest);
        return fail(transfer, "Could not stage and verify game file");
    }
    return online_verified_file(dest, entry, transfer) ||
           fail(transfer, "Could not stage and verify game file");
}

typedef struct {
    OnlineStep step;
    uint64_t done_base;
    uint64_t total_bytes;
    uint64_t extracted_bytes;
    uint64_t last_report_bytes;
    uint64_t last_report_ms;
} UnpackProgress;

static bool unpack_file(struct archive *arc, int fd, uint64_t bytes, unsigned char *block,
                        OnlineTransfer *transfer, UnpackProgress *prog, const char *name)
{
    for (;;) {
        if (transfer->stopping(transfer->context))
            return false;
        la_ssize_t n = archive_read_data(arc, block, ONLINE_IO_BUFFER);
        if (n <= 0)
            return n == 0 && !bytes;
        if ((uint64_t)n > bytes)
            return false;
        if (!write_all(fd, block, (size_t)n))
            return false;
        bytes -= (uint64_t)n;
        if (prog && prog->step) {
            prog->extracted_bytes += (uint64_t)n;
            uint64_t now_ms = online_monotonic_ms();
            if (prog->extracted_bytes - prog->last_report_bytes >= ONLINE_PROGRESS_BYTES ||
                (now_ms >= prog->last_report_ms && now_ms - prog->last_report_ms >= ONLINE_PROGRESS_MS)) {
                prog->last_report_bytes = prog->extracted_bytes;
                prog->last_report_ms = now_ms;
                char msg[160];
                snprintf(msg, sizeof(msg), "Unpacking (%" PRIu64 " MB): %.80s",
                         prog->extracted_bytes / UINT64_C(1048576), name ? name : "");
                prog->step(transfer->context, msg, prog->done_base, prog->total_bytes);
            }
        }
    }
}

static bool unpack(const char *path, HubInstallTransaction *tx, OnlineTransfer *transfer,
                   uint64_t *expansion_budget, OnlineStep step,
                   uint64_t done_base, uint64_t total_bytes)
{
    unsigned char *block = malloc(ONLINE_IO_BUFFER);
    if (!block)
        return fail(transfer, "Out of memory while unpacking archive");
    struct archive *arc = archive_read_new();
    if (!arc) {
        free(block);
        return fail(transfer, "Could not open archive");
    }
    bool okay = archive_read_support_format_zip(arc) == ARCHIVE_OK &&
                archive_read_support_format_7zip(arc) == ARCHIVE_OK &&
                archive_read_open_filename(arc, path, ONLINE_IO_BUFFER) == ARCHIVE_OK;
    size_t count = 0;
    struct archive_entry *entry;
    int result = ARCHIVE_FATAL;
    bool have_space = false;
    uint64_t cached_space = 0, bytes_since_space = 0;
    unsigned files_since_space = 0;
    UnpackProgress prog = {
        .step = step,
        .done_base = done_base,
        .total_bytes = total_bytes,
        .last_report_ms = online_monotonic_ms(),
    };
    while (okay && !transfer->stopping(transfer->context) &&
           ((result = archive_read_next_header(arc, &entry)) == ARCHIVE_OK ||
            result == ARCHIVE_WARN)) {
        bool utf8 = true;
        const char *name = archive_entry_pathname_utf8(entry);
        if (!name) {
            utf8 = false;
            name = archive_entry_pathname(entry);
        }
        char relative[HUB_PATH_SIZE], dest[HUB_PATH_SIZE];
        size_t n = name ? strlen(name) : 0;
        if (++count > 65536 || !n || n >= sizeof(relative) ||
            !import_decode_archive_name(name, n, utf8, relative)) {
            okay = false;
            break;
        }
        size_t decoded_len = strlen(relative);
        if (!decoded_len) {
            okay = false;
            break;
        }
        int type = archive_entry_filetype(entry);
        if (type == AE_IFDIR && relative[decoded_len - 1] == '/')
            relative[decoded_len - 1] = 0;
        if (!hub_install_relative_path(relative) ||
            !strncasecmp(relative, ONLINE_MARKER, sizeof(ONLINE_MARKER) - 1) ||
            archive_entry_symlink(entry) || archive_entry_hardlink(entry)) {
            okay = false;
            break;
        }
        if (type == AE_IFDIR)
            continue;
        int64_t size = archive_entry_size(entry);
        if (type != AE_IFREG || !archive_entry_size_is_set(entry) || size < 0 ||
            (uint64_t)size > ONLINE_FILE_LIMIT || (uint64_t)size > *expansion_budget) {
            okay = false;
            break;
        }
        uint64_t need = (uint64_t)size + HEADROOM;
        if (!have_space || bytes_since_space >= ONLINE_SPACE_CHECK_BYTES ||
            files_since_space >= ONLINE_SPACE_CHECK_FILES || cached_space < need) {
            if (!available(&cached_space)) {
                okay = false;
                break;
            }
            have_space = true;
            bytes_since_space = 0;
            files_since_space = 0;
        }
        if (cached_space < need || !hub_install_stage_file(tx, relative, dest)) {
            okay = false;
            break;
        }
        cached_space -= (uint64_t)size;
        bytes_since_space += (uint64_t)size;
        ++files_since_space;
        int fd = open_stage_output(dest);
        okay = fd >= 0 && unpack_file(arc, fd, (uint64_t)size, block, transfer, &prog, relative);
        if (fd >= 0)
            okay = !close(fd) && okay;
        if (!okay)
            unlink(dest);
        *expansion_budget -= (uint64_t)size;
    }
    archive_read_free(arc);
    free(block);
    return (okay && result == ARCHIVE_EOF) ||
           fail(transfer, "Archive is unsupported, unsafe or too large for the SD card");
}

static bool verify_boot(const char *stage, void *context)
{
    HubEngine engine = *(const HubEngine *)context;
    DIR *dir = opendir(stage);
    if (!dir)
        return false;
    bool okay = false;
    for (const struct dirent *e; !okay && (e = readdir(dir));) {
        char path[HUB_PATH_SIZE];
        struct stat st;
        if (online_boot_marker(e->d_name) != engine || !join(path, stage, e->d_name) ||
            stat(path, &st) || !S_ISREG(st.st_mode))
            continue;
        FILE *f = fopen(path, "rb");
        if (!f)
            continue;
        if (engine == HUB_SYSTEM3) {
            unsigned char b[4];
            if (fread(b, 1, sizeof(b), f) == sizeof(b)) {
                int link = b[0] | b[1] << 8, data = b[2] | b[3] << 8;
                okay = link > 0 && data > link && (data - 1) * 256LL < st.st_size;
            }
        } else {
            okay = fgetc(f) != EOF;
        }
        fclose(f);
    }
    closedir(dir);
    return okay;
}

bool online_install(const char *id, const OnlinePlan *expected, OnlineTransfer *transfer,
                    OnlineStep step)
{
    OnlineManifest manifest = {0};
    OnlinePlan plan = {0};
    char cache[HUB_PATH_SIZE], target[HUB_PATH_SIZE];
    HubInstallTransaction *tx = NULL;
    size_t *order = NULL;
    bool *reuse = NULL, okay = false;
    if (!cache_path(id, cache) || !online_fetch_manifest(id, &manifest, transfer))
        return false;
    if (!plan_target(id, &manifest, &plan, transfer))
        goto done;
    if (plan.conflict || plan.installed != expected->installed ||
        strcmp(plan.game.instance_id, expected->game.instance_id)) {
        fail(transfer, "Install target changed or contains a different game; reopen the catalog entry");
        goto done;
    }
    if (!hub_game_path(hub_root(), &plan.game, target) || !(tx = hub_install_begin(hub_root(), &plan.game))) {
        fail(transfer, "Could not begin the install transaction");
        goto done;
    }
    if (!plan_target(id, &manifest, &plan, transfer) || plan.conflict || plan.installed != expected->installed) {
        fail(transfer, "Install target changed during staging");
        goto done;
    }
    order = calloc(manifest.count, sizeof(*order));
    reuse = calloc(manifest.count, sizeof(*reuse));
    char cache_root[HUB_PATH_SIZE];
    if (!order || !reuse || !cache_root_path(cache_root) || !ensure_dir(cache_root) || !ensure_dir(cache)) {
        fail(transfer, "Could not prepare download cache");
        goto done;
    }
    for (size_t i = 0; i < manifest.count; ++i) {
        if (manifest.files[i].order >= manifest.count) {
            fail(transfer, "Invalid manifest entry order");
            goto done;
        }
        order[manifest.files[i].order] = i;
    }
    step(transfer->context, "Checking installed files and free space", 0, manifest.total);
    for (size_t i = 0; i < manifest.count; ++i) {
        const OnlineEntry *entry = &manifest.files[i];
        char old[HUB_PATH_SIZE];
        reuse[i] = plan.installed && !entry->extract && join(old, target, entry->path) &&
                   online_verified_file(old, entry, transfer);
        if (!reuse[i])
            plan.download_bytes += entry->size - online_cached_bytes(id, entry, cache);
        if (transfer->stopping(transfer->context))
            goto done;
    }
    if (plan.available_bytes < plan.stage_bytes + plan.download_bytes + HEADROOM) {
        fail(transfer, "Not enough SD space for remaining downloads and staged files");
        goto done;
    }
    uint64_t completed = 0, expansion_budget = EXPANSION_LIMIT;
    for (size_t pos = 0; pos < manifest.count; ++pos) {
        size_t i = order[pos];
        const OnlineEntry *entry = &manifest.files[i];
        if (transfer->stopping(transfer->context))
            goto done;
        char payload[HUB_PATH_SIZE], dest[HUB_PATH_SIZE];
        step(transfer->context, entry->path, completed, manifest.total);
        if (reuse[i]) {
            if (!join(payload, target, entry->path))
                goto done;
        } else if (!online_fetch_file(id, entry, cache, payload, transfer)) {
            goto done;
        }
        if (entry->extract) {
            step(transfer->context, "Unpacking verified archive", completed + entry->size, manifest.total);
            if (!unpack(payload, tx, transfer, &expansion_budget, step,
                        completed + entry->size, manifest.total))
                goto done;
        } else {
            if (!hub_install_stage_file(tx, entry->path, dest) ||
                !copy_payload(payload, dest, entry, transfer, step, completed, manifest.total))
                goto done;
        }
        completed += entry->size;
    }
    char marker[HUB_PATH_SIZE];
    FILE *owner = hub_install_stage_file(tx, ONLINE_MARKER, marker) ? fopen(marker, "wb") : NULL;
    bool marked = owner && fputs(id, owner) >= 0 && !fflush(owner) && !fsync(fileno(owner));
#if !defined(__SWITCH__) && defined(__linux__)
    if (marked && syncfs(fileno(owner)) != 0)
        marked = false;
#endif
    if (owner)
        marked = !fclose(owner) && marked;
    if (!marked || !hub_install_verify(tx, verify_boot, &plan.game.engine)) {
        fail(transfer, "Staged game failed the engine startup check");
        goto done;
    }
    if (transfer->stopping(transfer->context))
        goto done;
    step(transfer->context, "Committing verified install", completed, manifest.total);
    if (!(okay = hub_install_commit(tx))) {
        fail(transfer, "Could not commit the game transaction");
        goto done;
    }
    tx = NULL;
    online_clear_cache(id);
done:
    if (tx && !hub_install_rollback(tx)) {
        transfer->rollback_failed = true;
        fail(transfer, "SD rollback incomplete; restart the Hub to recover");
    }
    free(order);
    free(reuse);
    online_manifest_free(&manifest);
    return okay;
}
