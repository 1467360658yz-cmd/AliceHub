#include "mods.h"
#include "fs_util.h"
#include "install_transaction.h"
#include "local_import.h"
#include "cJSON.h"

#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef ALICEHUB_VITA
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#endif

#define LEDGER ".hub-mod-v1.json"
#define BACKUP ".vanilla.bak"
#define BUFFER (256 * 1024)
#define MODS_MAX_ARCHIVE_FILES 65536u
#define MODS_MAX_FILE_BYTES UINT64_C(4294967295)
#define MODS_MAX_EXTRACT_BYTES (UINT64_C(8) * 1024 * 1024 * 1024)

static bool update_progress(const ModsCallbacks *cb, const char *message, uint64_t done, uint64_t total)
{
    return !cb || !cb->update || cb->update(cb->data, message, done, total);
}

static bool update(const ModsCallbacks *cb, const char *message)
{
    return update_progress(cb, message, 0, 0);
}

static bool present(const char *path, bool *found)
{
    struct stat st;
    if (lstat(path, &st)) {
        *found = false;
        return errno == ENOENT;
    }
    *found = true;
    return S_ISREG(st.st_mode);
}

static bool remove_file(const char *path)
{
    bool found;
    return present(path, &found) && (!found || !unlink(path));
}

static const char *path_leaf(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *bslash = strrchr(path, '\\');
    if (bslash && (!slash || bslash > slash))
        slash = bslash;
    return slash ? slash + 1 : path;
}

static bool is_ascii_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool is_allowed_dotfile(const char *name)
{
    return !strcasecmp(name, ".xsys35rc") || !strcasecmp(name, ".xsys4rc");
}

static bool is_save_dir(const char *name)
{
    return !strcasecmp(name, "save") || !strcasecmp(name, "saves") ||
           !strncasecmp(name, "savedata", 8);
}

static bool is_system3_save_dat(const char *name)
{
    if (!strcasecmp(name, "asleep.dat") || !strcasecmp(name, "psleep.dat") ||
        !strcasecmp(name, "msgskip.dat") || !strcasecmp(name, "keyfile.dat") ||
        !strcasecmp(name, "key0104.dat"))
        return true;
    return !strncasecmp(name, "asleep_", 7) && strlen(name) == 12 &&
           is_ascii_alpha(name[7]) && !strcasecmp(name + 8, ".dat");
}
static bool safe_overlay_path(const char *path)
{
    if (!hub_install_relative_path(path)) return false;
    for (const char *p = path; p && *p; ) {
        char name[256];
        size_t n = strcspn(p, "/");
        memcpy(name, p, n);
        name[n] = 0;
        bool dir = p[n] != 0;
        if ((*p == '.' && (dir || !is_allowed_dotfile(name))) ||
            (dir && is_save_dir(name)) ||
            import_skip(name, dir) || mods_uncensored_name(name) ||
            import_suffix(name, BACKUP) || import_suffix(name, BACKUP ".tmp") ||
            import_suffix(name, ".asd") || import_suffix(name, ".sav") ||
            import_suffix(name, ".rsm") || import_suffix(name, ".xpe") ||
            import_suffix(name, ".vsf") || import_suffix(name, ".msgskip") ||
            is_system3_save_dat(name) ||
            import_suffix(name, ".exe") || import_suffix(name, ".torrent") ||
            !strcasecmp(name, "staff.png") ||
            (!strncmp(name, "请读我", strlen("请读我")) && import_suffix(name, ".png")))
            return false;
        p = dir ? p + n + 1 : NULL;
    }
    return true;
}

static const char *string_field(const cJSON *obj, const char *key)
{
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
}

static cJSON *load_ledger(const char *dir, bool *found)
{
    char path[HUB_PATH_SIZE];
    *found = false;
    if (!mods_path(path, dir, LEDGER) || !present(path, found)) {
        *found = true;
        return NULL;
    }
    if (!*found) return NULL;
    FILE *in = fopen(path, "rb");
    if (!in) return NULL;
    char *data = malloc(MODS_MAX_MANIFEST + 1);
    size_t n = data ? fread(data, 1, MODS_MAX_MANIFEST + 1, in) : 0;
    cJSON *ledger = NULL;
    if (data && n <= MODS_MAX_MANIFEST && feof(in) && !ferror(in)) {
        data[n] = 0;
        if (!memchr(data, 0, n)) ledger = cJSON_ParseWithOpts(data, NULL, true);
    }
    free(data);
    fclose(in);
    if (!cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(ledger, "files")) ||
        !string_field(ledger, "version")) {
        cJSON_Delete(ledger);
        return NULL;
    }
    return ledger;
}

bool mods_installed(const char *directory, ModsKind kind, ModsInstalled *installed)
{
    *installed = (ModsInstalled){0};
    if (kind == MODS_UNCENSORED) {
        DIR *dir = opendir(directory);
        if (!dir) return false;
        for (const struct dirent *entry; (entry = readdir(dir));) {
            char path[HUB_PATH_SIZE];
            bool found;
            if (mods_uncensored_name(entry->d_name) && mods_path(path, directory, entry->d_name) &&
                present(path, &found) && found) {
                installed->installed = true;
                break;
            }
        }
        closedir(dir);
        return true;
    }
    bool found;
    cJSON *ledger = load_ledger(directory, &found);
    if (!ledger) return !found;
    installed->installed = true;
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(ledger, "id");
    const cJSON *base = cJSON_GetObjectItemCaseSensitive(ledger, "base");
    installed->file_id = cJSON_IsNumber(id) ? id->valueint : 0;
    installed->base_id = cJSON_IsNumber(base) ? base->valueint : 0;
    snprintf(installed->version, sizeof(installed->version), "%s", string_field(ledger, "version"));
    cJSON_Delete(ledger);
    return true;
}

static bool backup_path(char out[HUB_PATH_SIZE], const char *path)
{
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s" BACKUP, path) < HUB_PATH_SIZE;
}

static bool collect_uncensored(const char *target, char ***out_names, size_t *out_count)
{
    *out_names = NULL;
    *out_count = 0;
    DIR *dir = opendir(target);
    if (!dir) return false;
    char **names = NULL;
    size_t count = 0, cap = 0;
    bool ok = true;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        if (!mods_uncensored_name(entry->d_name)) continue;
        if (count == cap) {
            size_t next = cap ? cap * 2 : 8;
            char **grown = realloc(names, next * sizeof(*names));
            if (!grown) { ok = false; break; }
            names = grown;
            cap = next;
        }
        char *copy = strdup(entry->d_name);
        if (!copy) { ok = false; break; }
        names[count++] = copy;
    }
    closedir(dir);
    for (size_t i = 0; ok && i < count; ++i) {
        char path[HUB_PATH_SIZE];
        bool found;
        if (!mods_path(path, target, names[i]) || !present(path, &found) || !found)
            ok = false;
    }
    if (!ok) {
        for (size_t i = 0; i < count; ++i)
            free(names[i]);
        free(names);
        return false;
    }
    *out_names = names;
    *out_count = count;
    return true;
}

static bool save_ledger(const char *stage, cJSON *ledger, const ModsRelease *release,
                        const char *local_archive)
{
    char path[HUB_PATH_SIZE];
    const char *version = release ? release->version : NULL;
    if (!version && local_archive) {
        const char *base = path_leaf(local_archive);
        if (base && *base)
            version = base;
    }
    if (!version || !*version)
        version = "Local archive";
    cJSON_DeleteItemFromObjectCaseSensitive(ledger, "version");
    cJSON_DeleteItemFromObjectCaseSensitive(ledger, "id");
    cJSON_DeleteItemFromObjectCaseSensitive(ledger, "base");
    if (!cJSON_AddStringToObject(ledger, "version", version) ||
        !cJSON_AddNumberToObject(ledger, "id", release ? release->file_id : 0) ||
        !cJSON_AddNumberToObject(ledger, "base", release && release->patch ? release->base_id : 0) ||
        !mods_path(path, stage, LEDGER)) return false;
    char *json = cJSON_PrintUnformatted(ledger);
    FILE *out = json && strlen(json) <= MODS_MAX_MANIFEST ? fopen(path, "wb") : NULL;
    bool ok = out && fputs(json, out) != EOF;
    if (out && fclose(out)) ok = false;
    cJSON_free(json);
    return ok;
}

static bool resolve_component_in_dir(const char *dir, const char *name, size_t len,
                                     char *out_component, bool *active, unsigned *out_matches)
{
    *out_matches = 0;
    if (!*active)
        return true;
    DIR *d = opendir(dir);
    if (!d) {
        if (errno == ENOENT) {
            *active = false;
            return true;
        }
        return false;
    }
    unsigned matches = 0;
    for (;;) {
        errno = 0;
        const struct dirent *entry = readdir(d);
        if (!entry) break;
        if (!strcasecmp(entry->d_name, name)) {
            ++matches;
            if (strlen(entry->d_name) == len)
                memcpy(out_component, entry->d_name, len);
            else
                matches = 2;
        }
    }
    bool ok = !errno && matches <= 1;
    closedir(d);
    if (!ok)
        return false;
    *out_matches = matches;
    return true;
}

static bool resolve_relative(const char *target, const char *stage, char path[HUB_PATH_SIZE])
{
    char tdir[HUB_PATH_SIZE], sdir[HUB_PATH_SIZE];
    size_t tn = strlen(target), sn = strlen(stage);
    if (tn >= sizeof(tdir) || sn >= sizeof(sdir))
        return false;
    memcpy(tdir, target, tn + 1);
    memcpy(sdir, stage, sn + 1);
    bool tactive = true, sactive = true;
    for (char *p = path; *p;) {
        size_t len = strcspn(p, "/");
        if (len >= 256)
            return false;
        char name[256];
        memcpy(name, p, len);
        name[len] = 0;
        unsigned tmatches = 0, smatches = 0;
        if (!resolve_component_in_dir(tdir, name, len, p, &tactive, &tmatches))
            return false;
        if (!tmatches && !resolve_component_in_dir(sdir, name, len, p, &sactive, &smatches))
            return false;
        if (!p[len] || (!tmatches && !smatches))
            return true;
        if (tactive) {
            if (tmatches) {
                if (tn + len + 2 > sizeof(tdir)) return false;
                tdir[tn++] = '/';
                memcpy(tdir + tn, p, len);
                tn += len;
                tdir[tn] = 0;
                struct stat tst;
                if (lstat(tdir, &tst) != 0 || !S_ISDIR(tst.st_mode))
                    return false;
            } else {
                tactive = false;
            }
        }
        if (sactive) {
            if (sn + len + 2 > sizeof(sdir)) return false;
            sdir[sn++] = '/';
            memcpy(sdir + sn, p, len);
            sn += len;
            sdir[sn] = 0;
        }
        p += len + 1;
    }
    return false;
}

typedef struct {
    char **paths;
    size_t count, cap;
} StagedList;

static void staged_free(StagedList *list)
{
    for (size_t i = 0; i < list->count; ++i)
        free(list->paths[i]);
    free(list->paths);
    *list = (StagedList){0};
}

static bool staged_contains(const StagedList *list, const char *relative)
{
    for (size_t i = 0; i < list->count; ++i)
        if (!strcasecmp(list->paths[i], relative))
            return true;
    return false;
}

static bool staged_add(StagedList *list, const char *relative)
{
    if (staged_contains(list, relative))
        return true;
    if (list->count == list->cap) {
        size_t next = list->cap ? list->cap * 2 : 16;
        char **grown = realloc(list->paths, next * sizeof(*grown));
        if (!grown)
            return false;
        list->paths = grown;
        list->cap = next;
    }
    char *copy = strdup(relative);
    if (!copy)
        return false;
    list->paths[list->count++] = copy;
    return true;
}

typedef struct {
    HubOverlayOp *ops;
    size_t count, cap;
} OverlayPlan;

static void plan_free(OverlayPlan *plan)
{
    for (size_t i = 0; i < plan->count; ++i)
        free(plan->ops[i].relative);
    free(plan->ops);
    *plan = (OverlayPlan){0};
}

static bool plan_push(OverlayPlan *plan, HubOverlayOpKind kind, const char *relative, bool had_target)
{
    if (plan->count == plan->cap) {
        size_t next = plan->cap ? plan->cap * 2 : 16;
        HubOverlayOp *grown = realloc(plan->ops, next * sizeof(*grown));
        if (!grown)
            return false;
        plan->ops = grown;
        plan->cap = next;
    }
    char *copy = strdup(relative);
    if (!copy)
        return false;
    plan->ops[plan->count++] = (HubOverlayOp){
        .kind = kind,
        .relative = copy,
        .had_target = had_target,
    };
    return true;
}

static bool mods_stat_reg(const char *path, uint64_t *out_size)
{
#ifdef ALICEHUB_VITA
    SceIoStat io_st;
    if (sceIoGetstat(path, &io_st) < 0 || !SCE_S_ISREG(io_st.st_mode) || io_st.st_size < 0)
        return false;
    if (out_size)
        *out_size = (uint64_t)io_st.st_size;
    return true;
#else
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size < 0)
        return false;
    if (out_size)
        *out_size = (uint64_t)st.st_size;
    return true;
#endif
}

#ifdef ALICEHUB_VITA
typedef struct {
    SceUID fd;
    unsigned char *buf;
    size_t buf_size;
} ModsVitaArchiveReader;

static la_ssize_t mods_vita_arc_read(struct archive *a, void *client_data, const void **buffer)
{
    ModsVitaArchiveReader *r = (ModsVitaArchiveReader *)client_data;
    *buffer = r->buf;
    int n = sceIoRead(r->fd, r->buf, (SceSize)r->buf_size);
    if (n < 0) {
        archive_set_error(a, EIO, "sceIoRead failed (0x%08x)", (unsigned)n);
        return -1;
    }
    return (la_ssize_t)n;
}

static la_int64_t mods_vita_arc_seek(struct archive *a, void *client_data,
                                     la_int64_t offset, int whence)
{
    ModsVitaArchiveReader *r = (ModsVitaArchiveReader *)client_data;
    int sce_whence = SCE_SEEK_SET;
    if (whence == SEEK_CUR)
        sce_whence = SCE_SEEK_CUR;
    else if (whence == SEEK_END)
        sce_whence = SCE_SEEK_END;
    SceOff pos = sceIoLseek(r->fd, (SceOff)offset, sce_whence);
    if (pos < 0) {
        archive_set_error(a, EIO, "sceIoLseek failed (0x%08x)", (unsigned)pos);
        return ARCHIVE_FATAL;
    }
    return (la_int64_t)pos;
}

static la_int64_t mods_vita_arc_skip(struct archive *a, void *client_data, la_int64_t request)
{
    ModsVitaArchiveReader *r = (ModsVitaArchiveReader *)client_data;
    if (request <= 0)
        return 0;
    SceOff before = sceIoLseek(r->fd, 0, SCE_SEEK_CUR);
    if (before < 0)
        return 0;
    SceOff after = sceIoLseek(r->fd, (SceOff)request, SCE_SEEK_CUR);
    if (after < 0) {
        archive_set_error(a, EIO, "sceIoLseek skip failed");
        return 0;
    }
    return (la_int64_t)(after - before);
}

static int mods_vita_arc_close(struct archive *a, void *client_data)
{
    (void)a;
    ModsVitaArchiveReader *r = (ModsVitaArchiveReader *)client_data;
    if (r) {
        if (r->fd >= 0) {
            sceIoClose(r->fd);
            r->fd = -1;
        }
        free(r->buf);
        free(r);
    }
    return ARCHIVE_OK;
}

static int mods_open_archive_file(struct archive *a, const char *path, size_t buf_size)
{
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return ARCHIVE_FATAL;
    ModsVitaArchiveReader *r = (ModsVitaArchiveReader *)calloc(1, sizeof(*r));
    unsigned char *buf = r ? (unsigned char *)malloc(buf_size) : NULL;
    if (!r || !buf) {
        free(buf);
        free(r);
        sceIoClose(fd);
        return ARCHIVE_FATAL;
    }
    r->fd = fd;
    r->buf = buf;
    r->buf_size = buf_size;
    if (archive_read_set_read_callback(a, mods_vita_arc_read) != ARCHIVE_OK ||
        archive_read_set_skip_callback(a, mods_vita_arc_skip) != ARCHIVE_OK ||
        archive_read_set_seek_callback(a, mods_vita_arc_seek) != ARCHIVE_OK ||
        archive_read_set_close_callback(a, mods_vita_arc_close) != ARCHIVE_OK ||
        archive_read_set_callback_data(a, r) != ARCHIVE_OK) {
        mods_vita_arc_close(a, r);
        return ARCHIVE_FATAL;
    }
    return archive_read_open1(a);
}
#endif

static struct archive *open_archive(const char *path, uint64_t *out_size)
{
    uint64_t fsize = 0;
    if (!mods_stat_reg(path, &fsize)) return NULL;
    if (out_size)
        *out_size = fsize;
    struct archive *a = archive_read_new();
    if (!a) return NULL;
    if (archive_read_support_format_zip(a) != ARCHIVE_OK ||
        archive_read_support_format_rar(a) != ARCHIVE_OK ||
        archive_read_support_format_rar5(a) != ARCHIVE_OK ||
        archive_read_support_format_7zip(a) != ARCHIVE_OK ||
        archive_read_support_format_tar(a) != ARCHIVE_OK) {
        archive_read_free(a);
        return NULL;
    }
    archive_read_support_filter_gzip(a);
    archive_read_support_filter_xz(a);
#ifdef ALICEHUB_VITA
    if (mods_open_archive_file(a, path, BUFFER) != ARCHIVE_OK) {
#else
    if (archive_read_open_filename(a, path, BUFFER) != ARCHIVE_OK) {
#endif
        archive_read_free(a);
        return NULL;
    }
    return a;
}

static bool asset(const char *name)
{
    const char *base = path_leaf(name);
    static const char *const ext[] = {
        ".ain", ".afa", ".ex", ".ald", ".alk", ".alm", ".bgi", ".wai", ".fnl",
        ".chs", ".tbl", ".kld", ".s3l", ".gr", ".hel", ".inc", ".bmp",
    };
    for (size_t i = 0; i < sizeof(ext) / sizeof(*ext); ++i)
        if (import_suffix(base, ext[i])) return true;
    if (import_suffix(base, ".dat") && !is_system3_save_dat(base))
        return true;
    static const char *const configs[] = {
        "alicestart.ini", "alicestart2.ini", "system40.ini", "system39.ini",
        "system3.ini", "asratest.ini", "uif_config.json", "font.bmp",
        ".xsys35rc", ".xsys4rc",
    };
    for (size_t i = 0; i < sizeof(configs) / sizeof(*configs); ++i)
        if (!strcasecmp(base, configs[i])) return true;
    return false;
}

static bool is_game_asset_subdir(const char *name)
{
    static const char *const dirs[] = {
        "data", "nspic", "nspicdsr", "mai", "bgm", "cg", "movie", "music",
        "voice", "sound", "script", "font", "fonts", "pic", "graph", "se",
        "midi", "wav", "ogg", "flat", "resource", "resources", "system",
    };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); ++i)
        if (!strcasecmp(name, dirs[i]))
            return true;
    return false;
}

typedef enum {
    ARCHIVE_PATH_OK,
    ARCHIVE_PATH_SKIP,
    ARCHIVE_PATH_UNSAFE
} ArchivePathResult;

static bool has_traversal_or_absolute(const char *path)
{
    if (!path || !*path || path[0] == '/' ||
        (path[0] && path[1] == ':'))
        return true;
    for (const char *p = path; *p; ) {
        const char *slash = strchr(p, '/');
        size_t len = slash ? (size_t)(slash - p) : strlen(p);
        if (len == 2 && p[0] == '.' && p[1] == '.')
            return true;
        if (!slash) break;
        p = slash + 1;
    }
    return false;
}

static ArchivePathResult archive_path(struct archive_entry *entry, char path[HUB_PATH_SIZE])
{
    if (archive_entry_symlink(entry) || archive_entry_hardlink(entry))
        return ARCHIVE_PATH_UNSAFE;
    bool utf8 = true;
    const char *name = archive_entry_pathname_utf8(entry);
    if (!name) {
        utf8 = false;
        name = archive_entry_pathname(entry);
    }
    if (!name) return ARCHIVE_PATH_UNSAFE;
    size_t len = strlen(name);
    if (!len || len >= HUB_PATH_SIZE) return ARCHIVE_PATH_SKIP;
    if (!import_decode_archive_name(name, len, utf8, path))
        return asset(name) ? ARCHIVE_PATH_UNSAFE : ARCHIVE_PATH_SKIP;
    if (has_traversal_or_absolute(path))
        return ARCHIVE_PATH_UNSAFE;
    while (path[0] == '.' && path[1] == '/')
        memmove(path, path + 2, strlen(path + 2) + 1);
    if (!*path)
        return ARCHIVE_PATH_SKIP;
    if (!hub_install_relative_path(path))
        return asset(path) ? ARCHIVE_PATH_UNSAFE : ARCHIVE_PATH_SKIP;
    return ARCHIVE_PATH_OK;
}

static bool is_daisengoku_marker(const char *name)
{
    return !strcasecmp(name, "DaiSengoku.ain") ||
           !strcasecmp(name, "DaiSengokuGA.ald") ||
           !strcasecmp(name, "DaiSengokuGM.ald") ||
           !strcasecmp(name, "愴崙儔儞僗GM.ald") ||
           !strcasecmp(name, "戦国ランスGM.ald") ||
           !strcasecmp(name, "战国兰斯GM.ald") ||
           !strcasecmp(name, "SengokuRanceGM.ald") ||
           !strcasecmp(name, "Rance7GM.ald") ||
           !strcasecmp(name, "AliceCNGM.ald");
}

typedef struct {
    char *archive_path;
    size_t index;
} ExtractedEntry;

typedef struct {
    ExtractedEntry *items;
    size_t count, cap;
} ExtractedList;

static void extracted_free(ExtractedList *list)
{
    for (size_t i = 0; i < list->count; ++i)
        free(list->items[i].archive_path);
    free(list->items);
    *list = (ExtractedList){0};
}

static bool extracted_push(ExtractedList *list, const char *archive_path, size_t index)
{
    if (list->count == list->cap) {
        size_t next = list->cap ? list->cap * 2 : 32;
        ExtractedEntry *grown = realloc(list->items, next * sizeof(*grown));
        if (!grown)
            return false;
        list->items = grown;
        list->cap = next;
    }
    char *copy = strdup(archive_path);
    if (!copy)
        return false;
    list->items[list->count++] = (ExtractedEntry){
        .archive_path = copy,
        .index = index,
    };
    return true;
}

static uint64_t archive_done_bytes(struct archive *a, uint64_t total_bytes)
{
    la_int64_t raw = archive_filter_bytes(a, -1);
    if (raw <= 0)
        return 0;
    uint64_t done = (uint64_t)raw;
    return total_bytes && done > total_bytes ? total_bytes : done;
}

static bool detect_extracted_root(const ExtractedList *list, bool evenicle2,
                                  char root[HUB_PATH_SIZE], bool *is_daisengoku)
{
    if (is_daisengoku) *is_daisengoku = false;
    root[0] = 0;
    if (!list->count)
        return false;
    unsigned best = IMPORT_DEPTH + 1;
    bool best_daisengoku = false;
    bool common_valid = true;
    char common_top[256] = "";
    for (size_t i = 0; i < list->count; ++i) {
        const char *orig = list->items[i].archive_path;
        if (common_valid) {
            const char *slash = strchr(orig, '/');
            if (!slash) {
                common_valid = false;
            } else {
                size_t top_len = (size_t)(slash - orig);
                if (top_len >= sizeof(common_top)) {
                    common_valid = false;
                } else if (!*common_top) {
                    memcpy(common_top, orig, top_len);
                    common_top[top_len] = 0;
                } else if (strlen(common_top) != top_len || memcmp(common_top, orig, top_len)) {
                    common_valid = false;
                }
            }
        }
        if (!asset(orig)) continue;
        char path[HUB_PATH_SIZE];
        if (strlen(orig) >= sizeof(path)) continue;
        strcpy(path, orig);
        char *leaf = strrchr(path, '/');
        const char *base = leaf ? leaf + 1 : path;
        bool marker = is_daisengoku_marker(base);
        size_t n = leaf ? (size_t)(leaf - path + 1) : 0;
        if (evenicle2 && n >= 7 && !strncasecmp(path + n - 7, "mai/sc/", 7) &&
            (n == 7 || path[n - 8] == '/'))
            n -= 7;
        /* Preserve known game asset subdirectory prefixes (e.g. cg/, Data/, BGM/)
           so archives like cg/image.bmp or MyMod/cg/image.bmp keep those subdirs. */
        {
            size_t prefix_end = 0;
            size_t pos = 0;
            while (pos < n) {
                const char *slash = memchr(path + pos, '/', n - pos);
                if (!slash) break;
                size_t seg_len = (size_t)(slash - (path + pos));
                if (seg_len > 0 && seg_len < 64) {
                    char seg[64];
                    memcpy(seg, path + pos, seg_len);
                    seg[seg_len] = 0;
                    if (is_game_asset_subdir(seg))
                        break;
                }
                prefix_end = (size_t)(slash - path + 1);
                pos = prefix_end;
            }
            n = prefix_end;
        }
        path[n] = 0;
        unsigned depth = 0;
        for (char *p = path; *p; ++p) depth += *p == '/';
        if (depth < best) {
            best = depth;
            strcpy(root, path);
            best_daisengoku = marker;
        } else if (depth == best && !strcmp(root, path) && marker) {
            best_daisengoku = true;
        }
    }
    if (best <= IMPORT_DEPTH) {
        if (is_daisengoku) *is_daisengoku = best_daisengoku;
        return true;
    }
    if (common_valid && *common_top && !is_game_asset_subdir(common_top))
        snprintf(root, HUB_PATH_SIZE, "%s/", common_top);
    else
        root[0] = 0;
    return true;
}

static bool apply_archive(HubInstallTransaction *tx, const char *target, StagedList *staged,
                          const char *source, bool evenicle2, const ModsCallbacks *cb)
{
    char extract_dir[HUB_PATH_SIZE];
    if (!mods_path(extract_dir, hub_install_work(tx), ".hub-mod-extract") ||
        !hub_remove_tree(extract_dir) || mkdir(extract_dir, 0777) != 0)
        return false;

    uint64_t total_bytes = 0;
    struct archive *a = open_archive(source, &total_bytes);
    if (!a) {
        (void)hub_remove_tree(extract_dir);
        return false;
    }

    unsigned char *buffer = malloc(BUFFER);
    char *io_buf = malloc(BUFFER);
    ExtractedList extracted = {0};
    struct archive_entry *entry;
    size_t file_count = 0;
    uint64_t total_extracted = 0;
    int rc = ARCHIVE_FATAL;

    while (buffer && ((rc = archive_read_next_header(a, &entry)) == ARCHIVE_OK || rc == ARCHIVE_WARN)) {
        if (!update_progress(cb, "Applying archive", archive_done_bytes(a, total_bytes), total_bytes)) {
            rc = ARCHIVE_FATAL;
            break;
        }
        if (archive_entry_symlink(entry) || archive_entry_hardlink(entry)) {
            rc = ARCHIVE_FATAL;
            break;
        }
        if (archive_entry_filetype(entry) != AE_IFREG)
            continue;
        if (++file_count > MODS_MAX_ARCHIVE_FILES) {
            rc = ARCHIVE_FATAL;
            break;
        }
        char path[HUB_PATH_SIZE];
        ArchivePathResult pr = archive_path(entry, path);
        if (pr == ARCHIVE_PATH_UNSAFE) {
            rc = ARCHIVE_FATAL;
            break;
        }
        if (pr == ARCHIVE_PATH_SKIP || !safe_overlay_path(path))
            continue;
        bool size_known = archive_entry_size_is_set(entry) != 0;
        int64_t declared_size = size_known ? archive_entry_size(entry) : 0;
        if (size_known && (declared_size < 0 || (uint64_t)declared_size > MODS_MAX_FILE_BYTES)) {
            rc = ARCHIVE_FATAL;
            break;
        }
        char tmp_path[HUB_PATH_SIZE];
        size_t idx = extracted.count;
        if ((size_t)snprintf(tmp_path, sizeof(tmp_path), "%s/%zu", extract_dir, idx) >= sizeof(tmp_path)) {
            rc = ARCHIVE_FATAL;
            break;
        }
        FILE *out = fopen(tmp_path, "wb");
        if (!out) {
            rc = ARCHIVE_FATAL;
            break;
        }
        if (io_buf)
            (void)setvbuf(out, io_buf, _IOFBF, BUFFER);
        char detail[160];
        snprintf(detail, sizeof(detail), "Applying: %.120s", path);
        la_ssize_t n = 0;
        uint64_t file_bytes = 0;
        bool write_ok = true;
        while ((n = archive_read_data(a, buffer, BUFFER)) > 0) {
            file_bytes += (uint64_t)n;
            total_extracted += (uint64_t)n;
            if (file_bytes > MODS_MAX_FILE_BYTES || total_extracted > MODS_MAX_EXTRACT_BYTES ||
                (size_known && file_bytes > (uint64_t)declared_size) ||
                fwrite(buffer, 1, (size_t)n, out) != (size_t)n ||
                !update_progress(cb, detail, archive_done_bytes(a, total_bytes), total_bytes)) {
                write_ok = false;
                break;
            }
        }
        if (fclose(out) || !write_ok || n < 0 || !extracted_push(&extracted, path, idx)) {
            rc = ARCHIVE_FATAL;
            break;
        }
    }
    free(io_buf);
    free(buffer);
    archive_read_free(a);

    char root[HUB_PATH_SIZE];
    bool is_daisengoku = false;
    bool ok = rc == ARCHIVE_EOF && detect_extracted_root(&extracted, evenicle2, root, &is_daisengoku);
    size_t prefix = ok ? strlen(root) : 0;
    size_t count = 0;
    for (size_t i = 0; ok && i < extracted.count; ++i) {
        const char *name = extracted.items[i].archive_path;
        if (strncmp(name, root, prefix))
            continue;
        const char *start = name + prefix;
        if (evenicle2 && !strncasecmp(start, "mai/sc/", 7) && !strchr(start + 7, '/'))
            start += 7;
        if (!safe_overlay_path(start))
            continue;
        char relative[HUB_PATH_SIZE], dest[HUB_PATH_SIZE], src[HUB_PATH_SIZE];
        if (is_daisengoku && !strncasecmp(start, "NSPic/", 6)) {
            if ((size_t)snprintf(relative, sizeof(relative), "NSPicDSR/%s", start + 6) >= sizeof(relative) ||
                !safe_overlay_path(relative)) {
                ok = false;
                break;
            }
        } else {
            if (strlen(start) >= sizeof(relative)) {
                ok = false;
                break;
            }
            strcpy(relative, start);
        }
        if (!resolve_relative(target, hub_install_stage(tx), relative) ||
            !hub_install_stage_file(tx, relative, dest) ||
            (size_t)snprintf(src, sizeof(src), "%s/%zu", extract_dir, extracted.items[i].index) >= sizeof(src)) {
            ok = false;
            break;
        }
        if (rename(src, dest) != 0) {
            struct stat dst_st;
            if (lstat(dest, &dst_st) != 0 || !S_ISREG(dst_st.st_mode) ||
                unlink(dest) != 0 || rename(src, dest) != 0) {
                ok = false;
                break;
            }
        }
        if (!staged_add(staged, relative)) {
            ok = false;
            break;
        }
        ++count;
    }
    extracted_free(&extracted);
    if (!hub_remove_tree(extract_dir))
        ok = false;
    return ok && count > 0;
}

static bool apply_download_archive(HubInstallTransaction *tx, const char *target, StagedList *staged,
                                   const ModsRelease *release, const ModsCallbacks *cb)
{
    char temp[HUB_PATH_SIZE];
    if (!cb || !cb->fetch || !mods_path(temp, hub_install_work(tx), ".hub-mod-download") ||
        !remove_file(temp) || !cb->fetch(cb->data, release, temp))
        return false;
    bool ok = apply_archive(tx, target, staged, temp, !strcmp(release->id, "evenicle2"), cb);
    if (unlink(temp) && errno != ENOENT)
        ok = false;
    return ok;
}

static bool apply_download_uncensored(HubInstallTransaction *tx, const ModsRelease *release,
                                      const char *staged_name, const ModsCallbacks *cb)
{
    char temp[HUB_PATH_SIZE];
    bool found;
    if (!cb || !cb->fetch || !mods_uncensored_name(staged_name) ||
        !hub_install_stage_file(tx, staged_name, temp) || !present(temp, &found) || found ||
        !cb->fetch(cb->data, release, temp))
        return false;
    return true;
}

static bool validate_old_ledger(const cJSON *ledger)
{
    const cJSON *files = cJSON_GetObjectItemCaseSensitive(ledger, "files");
    if (!cJSON_IsArray(files))
        return false;
    const cJSON *record;
    cJSON_ArrayForEach(record, files) {
        const char *relative = string_field(record, "path");
        const cJSON *original = cJSON_GetObjectItemCaseSensitive(record, "original");
        if (!relative || !safe_overlay_path(relative) || !cJSON_IsBool(original))
            return false;
        for (const cJSON *prev = files->child; prev && prev != record; prev = prev->next) {
            const char *prev_rel = string_field(prev, "path");
            if (prev_rel && !strcasecmp(prev_rel, relative))
                return false;
        }
    }
    return true;
}

static const cJSON *find_ledger_entry(const cJSON *files, const char *relative, bool *original_out)
{
    if (!files)
        return NULL;
    const cJSON *record;
    cJSON_ArrayForEach(record, files) {
        const char *name = string_field(record, "path");
        const cJSON *orig = cJSON_GetObjectItemCaseSensitive(record, "original");
        if (name && !strcasecmp(name, relative)) {
            if (original_out)
                *original_out = cJSON_IsTrue(orig);
            return record;
        }
    }
    return NULL;
}

static bool add_ledger_record(cJSON *files, const char *relative, bool original)
{
    cJSON *entry = cJSON_CreateObject();
    if (!entry || !cJSON_AddStringToObject(entry, "path", relative) ||
        !cJSON_AddBoolToObject(entry, "original", original)) {
        cJSON_Delete(entry);
        return false;
    }
    cJSON_AddItemToArray(files, entry);
    return true;
}

typedef struct {
    const ModsGame *game;
    HubEngine engine;
    const char *stage;
    const OverlayPlan *plan;
    const ModsTopLevelOverride *overrides;
    size_t override_count;
} VerifyGame;

static bool is_xsystem35_boot_name(const char *name)
{
    if (!strcasecmp(name, "adisk.ald") || !strcasecmp(name, "xsystem35.gr") ||
        !strcasecmp(name, "system39.ini") || !strcasecmp(name, "system39.ain"))
        return true;
    size_t n = strlen(name);
    if (n >= 6 && import_suffix(name, ".ald") &&
        (name[n - 6] == 's' || name[n - 6] == 'S') && is_ascii_alpha(name[n - 5]))
        return true;
    if (n >= 10 && import_suffix(name, "_chs.ald") &&
        (name[n - 10] == 's' || name[n - 10] == 'S') && is_ascii_alpha(name[n - 9]))
        return true;
    return false;
}

static bool valid_system3_disk(const char *path, uint64_t size)
{
    unsigned char h[4];
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(h, 1, sizeof(h), f) == sizeof(h);
    fclose(f);
    if (!ok) return false;
    unsigned link = import_le16(h), data = import_le16(h + 2);
    return link > 0 && data > link && (uint64_t)(data - 1) * UINT64_C(256) < size;
}

static bool virtual_rel_file(const char *target, const char *stage, const OverlayPlan *plan,
                             const char *relative, char out_path[HUB_PATH_SIZE], uint64_t *out_size)
{
    uint64_t fsize = 0;
    if (plan) {
        for (size_t i = 0; i < plan->count; ++i) {
            const HubOverlayOp *op = &plan->ops[i];
            if (strcasecmp(op->relative, relative))
                continue;
            char bak[HUB_PATH_SIZE];
            switch (op->kind) {
            case HUB_OVERLAY_ADD:
            case HUB_OVERLAY_BACKUP_REPLACE:
            case HUB_OVERLAY_REPLACE:
                if (mods_path(out_path, stage, op->relative) &&
                    mods_stat_reg(out_path, &fsize)) {
                    if (out_size) *out_size = fsize;
                    return true;
                }
                return false;
            case HUB_OVERLAY_RESTORE:
                if (mods_path(out_path, target, op->relative) &&
                    backup_path(bak, out_path) &&
                    mods_stat_reg(bak, &fsize)) {
                    strcpy(out_path, bak);
                    if (out_size) *out_size = fsize;
                    return true;
                }
                return false;
            case HUB_OVERLAY_DELETE:
                return false;
            }
        }
    }
    if (mods_path(out_path, target, relative) && mods_stat_reg(out_path, &fsize)) {
        if (out_size) *out_size = fsize;
        return true;
    }
    return false;
}

static bool is_system3_boot_name(const char *name)
{
    return !strcasecmp(name, "ADISK.DAT") ||
           !strcasecmp(name, "GDISK.DAT") ||
           !strcasecmp(name, "AGAME.DAT");
}

static bool is_system4_ain_name(const char *name)
{
    return import_suffix(name, ".ain") && strcasecmp(name, "system39.ain") != 0;
}

static bool verify_engine_boot_virtual(const char *target, const char *stage,
                                       HubEngine engine, const OverlayPlan *plan)
{
    char eff_path[HUB_PATH_SIZE];
    uint64_t eff_size = 0;
    if (engine == HUB_XSYSTEM4) {
        char script[HUB_PATH_SIZE];
        size_t tlen = strlen(target);
        if (hub_system4_active_script(target, script) &&
            !strncmp(script, target, tlen) && script[tlen] == '/' &&
            virtual_rel_file(target, stage, plan, script + tlen + 1, eff_path, &eff_size) &&
            eff_size > 0)
            return true;
        if (plan) {
            for (size_t i = 0; i < plan->count; ++i) {
                const char *rel = plan->ops[i].relative;
                if (!strchr(rel, '/') && is_system4_ain_name(rel) &&
                    virtual_rel_file(target, stage, plan, rel, eff_path, &eff_size) &&
                    eff_size > 0)
                    return true;
            }
        }
        DIR *dir = opendir(target);
        if (!dir) return false;
        bool ok = false;
        for (const struct dirent *entry; (entry = readdir(dir)); ) {
            if (is_system4_ain_name(entry->d_name) &&
                virtual_rel_file(target, stage, plan, entry->d_name, eff_path, &eff_size) &&
                eff_size > 0) {
                ok = true;
                break;
            }
        }
        closedir(dir);
        return ok;
    }
    if (engine != HUB_XSYSTEM35 && engine != HUB_SYSTEM3)
        return false;
    if (plan) {
        for (size_t i = 0; i < plan->count; ++i) {
            const char *rel = plan->ops[i].relative;
            if (strchr(rel, '/')) continue;
            if (engine == HUB_XSYSTEM35) {
                if (is_xsystem35_boot_name(rel) &&
                    virtual_rel_file(target, stage, plan, rel, eff_path, &eff_size) &&
                    eff_size > 0)
                    return true;
            } else if (is_system3_boot_name(rel) &&
                       virtual_rel_file(target, stage, plan, rel, eff_path, &eff_size) &&
                       valid_system3_disk(eff_path, eff_size)) {
                return true;
            }
        }
    }
    DIR *dir = opendir(target);
    if (!dir) return false;
    bool ok = false;
    for (const struct dirent *entry; (entry = readdir(dir)); ) {
        if (engine == HUB_XSYSTEM35) {
            if (!is_xsystem35_boot_name(entry->d_name)) continue;
            if (virtual_rel_file(target, stage, plan, entry->d_name, eff_path, &eff_size) &&
                eff_size > 0) {
                ok = true;
                break;
            }
        } else {
            if (!is_system3_boot_name(entry->d_name)) continue;
            if (virtual_rel_file(target, stage, plan, entry->d_name, eff_path, &eff_size) &&
                valid_system3_disk(eff_path, eff_size)) {
                ok = true;
                break;
            }
        }
    }
    closedir(dir);
    return ok;
}

static bool verify_game(const char *target, void *context)
{
    VerifyGame *verify = context;
    if (verify->game)
        return mods_game_virtual(target, verify->engine, verify->overrides, verify->override_count) == verify->game;
    return verify_engine_boot_virtual(target, verify->stage, verify->engine, verify->plan);
}

static bool build_overrides(const char *target, const char *stage, const OverlayPlan *plan,
                            ModsTopLevelOverride **out_overrides, size_t *out_count)
{
    *out_overrides = NULL;
    *out_count = 0;
    if (!plan->count)
        return true;
    ModsTopLevelOverride *overrides = calloc(plan->count, sizeof(*overrides));
    if (!overrides)
        return false;
    size_t count = 0;
    for (size_t i = 0; i < plan->count; ++i) {
        const HubOverlayOp *op = &plan->ops[i];
        if (strchr(op->relative, '/'))
            continue;
        bool is_present = false;
        char path[HUB_PATH_SIZE], bak[HUB_PATH_SIZE];
        uint64_t fsize = 0;
        switch (op->kind) {
        case HUB_OVERLAY_ADD:
        case HUB_OVERLAY_BACKUP_REPLACE:
        case HUB_OVERLAY_REPLACE:
            if (mods_path(path, stage, op->relative) && mods_stat_reg(path, &fsize) && fsize > 0)
                is_present = true;
            break;
        case HUB_OVERLAY_RESTORE:
            if (mods_path(path, target, op->relative) && backup_path(bak, path) &&
                mods_stat_reg(bak, &fsize) && fsize > 0)
                is_present = true;
            break;
        case HUB_OVERLAY_DELETE:
            is_present = false;
            break;
        }
        overrides[count++] = (ModsTopLevelOverride){.name = op->relative, .present = is_present};
    }
    *out_overrides = overrides;
    *out_count = count;
    return true;
}

bool mods_apply(const char *root, const HubGame *game, ModsKind kind,
                const ModsRelease *release, const ModsRelease *base,
                const char *local_archive, const ModsCallbacks *cb, char error[160])
{
    char source[HUB_PATH_SIZE];
    HubInstallTransaction *tx = NULL;
    cJSON *old_ledger = NULL, *new_ledger = NULL;
    StagedList staged = {0};
    OverlayPlan plan = {0};
    ModsTopLevelOverride *overrides = NULL;
    size_t override_count = 0;
    char **existing_unc = NULL;
    size_t existing_unc_count = 0;
    const char *why = "The installed game could not be identified.";
    bool ok = false;
    if (!hub_game_path(root, game, source)) goto done;
    why = "Could not open an install transaction. SD storage may be busy.";
    tx = hub_install_begin(root, game);
    if (!tx) goto done;
    const ModsGame *descriptor = mods_game(source, game->engine);
    why = "The patch does not match this installed game.";
    if ((kind != MODS_ARCHIVE && kind != MODS_TRANSLATION && kind != MODS_UNCENSORED) ||
        (local_archive && release) || (local_archive && kind == MODS_UNCENSORED))
        goto done;
    if (kind == MODS_UNCENSORED) {
        if (!descriptor || !mods_game_has_uncensored(descriptor) ||
            (release && (release->kind != MODS_UNCENSORED || strcmp(release->id, descriptor->id))))
            goto done;
    } else if (release) {
        if (!descriptor || !mods_game_has_catalog(descriptor, kind) ||
            release->kind != kind || strcmp(release->id, descriptor->id))
            goto done;
    } else if (kind == MODS_TRANSLATION) {
        bool has_translation = descriptor && descriptor->kind == MODS_TRANSLATION;
        if (!has_translation) {
            if (local_archive)
                goto done;
            ModsInstalled existing;
            if (!mods_installed(source, MODS_TRANSLATION, &existing) || !existing.installed)
                goto done;
        }
    }
    const char *stage = hub_install_stage(tx);
    if (kind == MODS_UNCENSORED) {
        why = "Could not update the standalone CG patch.";
        if (!collect_uncensored(source, &existing_unc, &existing_unc_count))
            goto done;
        size_t matched_idx = SIZE_MAX;
        if (release) {
            if (!mods_uncensored_name(release->name))
                goto done;
            const char *staged_name = release->name;
            for (size_t i = 0; i < existing_unc_count; ++i) {
                if (!strcasecmp(existing_unc[i], release->name)) {
                    matched_idx = i;
                    staged_name = existing_unc[i];
                    break;
                }
            }
            if (!apply_download_uncensored(tx, release, staged_name, cb) ||
                !plan_push(&plan, matched_idx != SIZE_MAX ? HUB_OVERLAY_REPLACE : HUB_OVERLAY_ADD,
                           staged_name, matched_idx != SIZE_MAX))
                goto done;
        }
        for (size_t i = 0; i < existing_unc_count; ++i) {
            if (i == matched_idx)
                continue;
            if (!plan_push(&plan, HUB_OVERLAY_DELETE, existing_unc[i], true))
                goto done;
        }
    } else {
        bool found;
        old_ledger = load_ledger(source, &found);
        why = "The installed overlay's restore record is unreadable.";
        if (found && !old_ledger) goto done;
        why = "Could not restore the previous overlay.";
        if (old_ledger && !validate_old_ledger(old_ledger)) goto done;
        const cJSON *old_files = old_ledger ? cJSON_GetObjectItemCaseSensitive(old_ledger, "files") : NULL;
        if (!release && !local_archive) {
            if (old_ledger) {
                const cJSON *record;
                cJSON_ArrayForEach(record, old_files) {
                    const char *relative = string_field(record, "path");
                    bool is_orig = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(record, "original"));
                    char target_path[HUB_PATH_SIZE], bak[HUB_PATH_SIZE];
                    bool has_target, has_bak;
                    if (!update(cb, "Restoring original files") ||
                        !mods_path(target_path, source, relative) ||
                        !present(target_path, &has_target))
                        goto done;
                    if (is_orig) {
                        if (!backup_path(bak, target_path) || !present(bak, &has_bak) || !has_bak ||
                            !plan_push(&plan, HUB_OVERLAY_RESTORE, relative, has_target))
                            goto done;
                    } else if (has_target) {
                        if (!plan_push(&plan, HUB_OVERLAY_DELETE, relative, true))
                            goto done;
                    }
                }
                if (!plan_push(&plan, HUB_OVERLAY_DELETE, LEDGER, true))
                    goto done;
            }
        } else {
            bool keep = false;
            if (release && release->patch && release->base_id && old_ledger) {
                const cJSON *id = cJSON_GetObjectItemCaseSensitive(old_ledger, "id");
                keep = cJSON_IsNumber(id) && id->valueint == release->base_id;
            }
            if (release && release->patch && !keep) {
                why = "Could not install the required full release.";
                if (!base || !release->base_id || base->patch || base->file_id != release->base_id ||
                    base->kind != kind || strcmp(base->id, release->id) ||
                    strcmp(base->group, release->group) ||
                    !apply_download_archive(tx, source, &staged, base, cb))
                    goto done;
            }
            why = "Could not download, verify or apply the overlay archive.";
            bool is_evenicle2 = descriptor && !strcmp(descriptor->id, "evenicle2");
            if (!(release ? apply_download_archive(tx, source, &staged, release, cb) :
                  apply_archive(tx, source, &staged, local_archive, is_evenicle2, cb)))
                goto done;
            why = "Could not apply the archive. The installed game was not changed.";
            new_ledger = cJSON_CreateObject();
            cJSON *new_files = new_ledger ? cJSON_AddArrayToObject(new_ledger, "files") : NULL;
            if (!new_files) goto done;
            for (size_t i = 0; i < staged.count; ++i) {
                const char *relative = staged.paths[i];
                char target_path[HUB_PATH_SIZE], bak[HUB_PATH_SIZE];
                bool has_target, has_bak, old_orig = false;
                if (!mods_path(target_path, source, relative) || !present(target_path, &has_target))
                    goto done;
                const cJSON *old_rec = find_ledger_entry(old_files, relative, &old_orig);
                if (old_rec) {
                    if (old_orig) {
                        why = "Could not restore the previous overlay.";
                        if (!backup_path(bak, target_path) || !present(bak, &has_bak) || !has_bak)
                            goto done;
                        why = "Could not apply the archive. The installed game was not changed.";
                    }
                    if (!plan_push(&plan, has_target ? HUB_OVERLAY_REPLACE : HUB_OVERLAY_ADD,
                                   relative, has_target) ||
                        !add_ledger_record(new_files, relative, old_orig))
                        goto done;
                } else if (has_target) {
                    if (!backup_path(bak, target_path) || !present(bak, &has_bak) || has_bak ||
                        !plan_push(&plan, HUB_OVERLAY_BACKUP_REPLACE, relative, true) ||
                        !add_ledger_record(new_files, relative, true))
                        goto done;
                } else {
                    if (!plan_push(&plan, HUB_OVERLAY_ADD, relative, false) ||
                        !add_ledger_record(new_files, relative, false))
                        goto done;
                }
            }
            if (old_files) {
                const cJSON *record;
                cJSON_ArrayForEach(record, old_files) {
                    const char *old_rel = string_field(record, "path");
                    bool old_orig = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(record, "original"));
                    if (staged_contains(&staged, old_rel))
                        continue;
                    if (keep) {
                        if (!add_ledger_record(new_files, old_rel, old_orig))
                            goto done;
                    } else {
                        why = "Could not restore the previous overlay.";
                        char target_path[HUB_PATH_SIZE], bak[HUB_PATH_SIZE];
                        bool has_target, has_bak;
                        if (!update(cb, "Restoring original files") ||
                            !mods_path(target_path, source, old_rel) ||
                            !present(target_path, &has_target))
                            goto done;
                        if (old_orig) {
                            if (!backup_path(bak, target_path) || !present(bak, &has_bak) || !has_bak ||
                                !plan_push(&plan, HUB_OVERLAY_RESTORE, old_rel, has_target))
                                goto done;
                        } else if (has_target) {
                            if (!plan_push(&plan, HUB_OVERLAY_DELETE, old_rel, true))
                                goto done;
                        }
                    }
                }
            }
            why = "Could not apply the archive. The installed game was not changed.";
            if (!save_ledger(stage, new_ledger, release, local_archive) ||
                !plan_push(&plan, old_ledger ? HUB_OVERLAY_REPLACE : HUB_OVERLAY_ADD,
                           LEDGER, old_ledger != NULL))
                goto done;
        }
    }
    why = "The staged game did not pass verification or could not be published.";
    if (!build_overrides(source, stage, &plan, &overrides, &override_count))
        goto done;
    VerifyGame verify = {descriptor, game->engine, stage, &plan, overrides, override_count};
    if (!update(cb, "Verifying staged game") ||
        !hub_install_verify_overlay(tx, verify_game, &verify) ||
        !update(cb, "Publishing on SD") ||
        !hub_install_overlay_commit(tx, plan.ops, plan.count))
        goto done;
    tx = NULL;
    ok = true;
done:
    for (size_t i = 0; i < existing_unc_count; ++i)
        free(existing_unc[i]);
    free(existing_unc);
    free(overrides);
    plan_free(&plan);
    staged_free(&staged);
    cJSON_Delete(new_ledger);
    cJSON_Delete(old_ledger);
    if (tx && !hub_install_rollback(tx))
        why = "Rollback is incomplete. Restart AliceHub to recover this game.";
    snprintf(error, 160, "%s", ok ? "" : why);
    return ok;
}
