#include "mods.h"
#include "install_transaction.h"
#include "local_import.h"
#include "cJSON.h"

#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define LEDGER ".hub-mod-v1.json"
#define BACKUP ".vanilla.bak"
#define BUFFER (256 * 1024)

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

static bool copy_file(const char *from, const char *to, const ModsCallbacks *cb)
{
    unsigned char *buffer = malloc(BUFFER);
    FILE *in = buffer ? fopen(from, "rb") : NULL;
    FILE *out = in ? fopen(to, "wbx") : NULL;
    bool ok = out != NULL;
    while (ok) {
        size_t len = fread(buffer, 1, BUFFER, in);
        ok = fwrite(buffer, 1, len, out) == len && update(cb, "Copying installed files");
        if (len < BUFFER) {
            ok = ok && feof(in) && !ferror(in);
            break;
        }
    }
    if (out && fclose(out)) ok = false;
    if (in) fclose(in);
    free(buffer);
    return ok;
}

static bool copy_tree(HubInstallTransaction *tx, const char *source, char *relative,
                      unsigned depth, const ModsCallbacks *cb)
{
    DIR *dir = opendir(source);
    if (!dir) return false;
    size_t n = strlen(relative);
    bool ok = true;
    while (ok) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) { ok = !errno; break; }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        char from[HUB_PATH_SIZE], to[HUB_PATH_SIZE];
        struct stat st;
        size_t len = snprintf(relative + n, HUB_PATH_SIZE - n, "%s%s", n ? "/" : "", entry->d_name);
        if (len >= HUB_PATH_SIZE - n || !hub_install_relative_path(relative) ||
            !mods_path(from, source, entry->d_name) || lstat(from, &st) ||
            !update(cb, "Copying installed files")) {
            ok = false;
        } else if (S_ISDIR(st.st_mode)) {
            ok = depth < IMPORT_DEPTH && mods_path(to, hub_install_stage(tx), relative) &&
                 !mkdir(to, 0777) && copy_tree(tx, from, relative, depth + 1, cb);
        } else {
            ok = S_ISREG(st.st_mode) && hub_install_stage_file(tx, relative, to) &&
                 copy_file(from, to, cb);
        }
        relative[n] = 0;
    }
    closedir(dir);
    return ok;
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

static void prune_empty_parents(const char *stage, const char *file_path)
{
    size_t stop_len = strlen(stage);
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

static bool restore(const char *stage, const cJSON *ledger, const ModsCallbacks *cb)
{
    const cJSON *record;
    cJSON_ArrayForEach(record, cJSON_GetObjectItemCaseSensitive(ledger, "files")) {
        const char *relative = string_field(record, "path");
        const cJSON *original = cJSON_GetObjectItemCaseSensitive(record, "original");
        char path[HUB_PATH_SIZE], backup[HUB_PATH_SIZE];
        bool found;
        if (!update(cb, "Restoring original files") || !relative || !safe_overlay_path(relative) ||
            !cJSON_IsBool(original) || !mods_path(path, stage, relative))
            return false;
        if (cJSON_IsTrue(original)) {
            if (!backup_path(backup, path) || !present(backup, &found) || !found ||
                !remove_file(path) || rename(backup, path))
                return false;
        } else {
            if (!remove_file(path))
                return false;
            prune_empty_parents(stage, path);
        }
    }
    char path[HUB_PATH_SIZE];
    return mods_path(path, stage, LEDGER) && remove_file(path);
}

static bool clear_uncensored(const char *stage)
{
    DIR *dir = opendir(stage);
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
    for (size_t i = 0; i < count; ++i) {
        char path[HUB_PATH_SIZE];
        if (ok && (!mods_path(path, stage, names[i]) || !remove_file(path)))
            ok = false;
        free(names[i]);
    }
    free(names);
    return ok;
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

static bool resolve_relative(const char *stage, char path[HUB_PATH_SIZE])
{
    char dir[HUB_PATH_SIZE];
    size_t n = strlen(stage);
    memcpy(dir, stage, n + 1);
    for (char *p = path; *p;) {
        size_t len = strcspn(p, "/");
        if (n + len + 2 > sizeof(dir)) return false;
        char name[256];
        memcpy(name, p, len);
        name[len] = 0;
        DIR *d = opendir(dir);
        if (!d) return errno == ENOENT;
        unsigned matches = 0;
        for (;;) {
            errno = 0;
            const struct dirent *entry = readdir(d);
            if (!entry) break;
            if (!strcasecmp(entry->d_name, name)) {
                ++matches;
                if (strlen(entry->d_name) == len) memcpy(p, entry->d_name, len);
                else matches = 2;
            }
        }
        bool ok = !errno && matches <= 1;
        closedir(d);
        if (!ok) return false;
        if (!matches || !p[len]) return true;
        dir[n++] = '/';
        memcpy(dir + n, p, len);
        n += len;
        dir[n] = 0;
        p += len + 1;
    }
    return false;
}

static bool overlay_destination(HubInstallTransaction *tx, cJSON *files, char relative[HUB_PATH_SIZE],
                                char path[HUB_PATH_SIZE], const ModsCallbacks *cb)
{
    const char *stage = hub_install_stage(tx);
    if (!resolve_relative(stage, relative) || !hub_install_stage_file(tx, relative, path))
        return false;
    const cJSON *record;
    cJSON_ArrayForEach(record, files) {
        const char *name = string_field(record, "path");
        if (!name) return false;
        if (!strcasecmp(name, relative)) return true;
    }
    bool original, found;
    char backup[HUB_PATH_SIZE];
    if (!present(path, &original) ||
        (original && (!backup_path(backup, path) || !present(backup, &found) || found ||
                      !copy_file(path, backup, cb)))) return false;
    cJSON *entry = cJSON_CreateObject();
    if (!entry || !cJSON_AddStringToObject(entry, "path", relative) ||
        !cJSON_AddBoolToObject(entry, "original", original)) {
        cJSON_Delete(entry);
        return false;
    }
    cJSON_AddItemToArray(files, entry);
    return true;
}

static struct archive *open_archive(const char *path)
{
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode)) return NULL;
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
    if (archive_read_open_filename(a, path, BUFFER) != ARCHIVE_OK) {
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

static bool archive_root(const char *source, bool evenicle2, char root[HUB_PATH_SIZE],
                         bool *is_daisengoku, uint64_t *total_bytes, const ModsCallbacks *cb)
{
    if (is_daisengoku) *is_daisengoku = false;
    if (total_bytes) *total_bytes = 0;
    struct archive *a = open_archive(source);
    if (!a) return false;
    struct archive_entry *entry;
    unsigned best = IMPORT_DEPTH + 1;
    bool best_daisengoku = false;
    uint64_t regular_bytes = 0;
    size_t safe_files = 0;
    bool common_valid = true;
    char common_top[256] = "";
    int rc;
    while ((rc = archive_read_next_header(a, &entry)) == ARCHIVE_OK || rc == ARCHIVE_WARN) {
        if (!update(cb, "Reading archive")) { rc = ARCHIVE_FATAL; break; }
        if (archive_entry_filetype(entry) != AE_IFREG) continue;
        char path[HUB_PATH_SIZE];
        ArchivePathResult pr = archive_path(entry, path);
        if (pr == ARCHIVE_PATH_UNSAFE) { rc = ARCHIVE_FATAL; break; }
        if (pr == ARCHIVE_PATH_SKIP) continue;
        if (archive_entry_size_is_set(entry)) {
            int64_t sz = archive_entry_size(entry);
            if (sz > 0) regular_bytes += (uint64_t)sz;
        }
        if (!safe_overlay_path(path)) continue;
        ++safe_files;
        if (common_valid) {
            const char *slash = strchr(path, '/');
            if (!slash) {
                common_valid = false;
            } else {
                size_t top_len = (size_t)(slash - path);
                if (top_len >= sizeof(common_top)) {
                    common_valid = false;
                } else if (!*common_top) {
                    memcpy(common_top, path, top_len);
                    common_top[top_len] = 0;
                } else if (strlen(common_top) != top_len || memcmp(common_top, path, top_len)) {
                    common_valid = false;
                }
            }
        }
        if (!asset(path)) continue;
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
    archive_read_free(a);
    if (rc != ARCHIVE_EOF)
        return false;
    if (best <= IMPORT_DEPTH) {
        if (is_daisengoku) *is_daisengoku = best_daisengoku;
        if (total_bytes) *total_bytes = regular_bytes;
        return true;
    }
    if (!safe_files)
        return false;
    if (common_valid && *common_top && !is_game_asset_subdir(common_top))
        snprintf(root, HUB_PATH_SIZE, "%s/", common_top);
    else
        root[0] = 0;
    if (total_bytes) *total_bytes = regular_bytes;
    return true;
}

static bool apply_archive(HubInstallTransaction *tx, cJSON *files, const char *source,
                          bool evenicle2, const ModsCallbacks *cb)
{
    char root[HUB_PATH_SIZE];
    bool is_daisengoku = false;
    uint64_t total_bytes = 0, done_bytes = 0;
    if (!archive_root(source, evenicle2, root, &is_daisengoku, &total_bytes, cb)) return false;
    struct archive *a = open_archive(source);
    if (!a) return false;
    struct archive_entry *entry;
    unsigned char *buffer = malloc(BUFFER);
    size_t prefix = strlen(root), count = 0;
    int rc = ARCHIVE_FATAL;
    while (buffer && ((rc = archive_read_next_header(a, &entry)) == ARCHIVE_OK || rc == ARCHIVE_WARN)) {
        if (!update_progress(cb, "Applying archive", done_bytes, total_bytes)) break;
        if (archive_entry_filetype(entry) != AE_IFREG) continue;
        char name[HUB_PATH_SIZE], relative[HUB_PATH_SIZE], path[HUB_PATH_SIZE];
        ArchivePathResult pr = archive_path(entry, name);
        if (pr == ARCHIVE_PATH_UNSAFE) break;
        if (pr == ARCHIVE_PATH_SKIP) continue;
        if (strncmp(name, root, prefix) || !safe_overlay_path(name)) continue;
        const char *start = name + prefix;
        if (evenicle2 && !strncasecmp(start, "mai/sc/", 7) && !strchr(start + 7, '/'))
            start += 7;
        if (!safe_overlay_path(start)) continue;
        if (is_daisengoku && !strncasecmp(start, "NSPic/", 6)) {
            if ((size_t)snprintf(relative, sizeof(relative), "NSPicDSR/%s", start + 6) >= sizeof(relative) ||
                !safe_overlay_path(relative))
                break;
        } else {
            strcpy(relative, start);
        }
        if (!overlay_destination(tx, files, relative, path, cb)) break;
        FILE *out = fopen(path, "wb");
        if (!out) break;
        char detail[160];
        snprintf(detail, sizeof(detail), "Applying: %.120s", relative);
        la_ssize_t n;
        bool ok = true;
        while ((n = archive_read_data(a, buffer, BUFFER)) > 0) {
            done_bytes += (uint64_t)n;
            if (fwrite(buffer, 1, n, out) != (size_t)n ||
                !update_progress(cb, detail, done_bytes, total_bytes)) {
                ok = false;
                break;
            }
        }
        if (fclose(out) || !ok || n < 0) break;
        ++count;
    }
    free(buffer);
    archive_read_free(a);
    return rc == ARCHIVE_EOF && count;
}

static bool apply_download(HubInstallTransaction *tx, cJSON *files, const ModsRelease *release,
                           const ModsCallbacks *cb)
{
    char temp[HUB_PATH_SIZE];
    const char *name = release->kind == MODS_UNCENSORED ? release->name : ".hub-mod-download";
    bool found;
    if (!cb || !cb->fetch || (release->kind == MODS_UNCENSORED && !mods_uncensored_name(name)) ||
        !hub_install_stage_file(tx, name, temp) || !present(temp, &found) || found ||
        !cb->fetch(cb->data, release, temp))
        return false;
    if (release->kind == MODS_UNCENSORED) return true;
    return apply_archive(tx, files, temp, !strcmp(release->id, "evenicle2"), cb) && !unlink(temp);
}

typedef struct {
    const ModsGame *game;
    HubEngine engine;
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

static bool valid_system3_disk(const char *path, off_t size)
{
    unsigned char h[4];
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fread(h, 1, sizeof(h), f) == sizeof(h);
    fclose(f);
    if (!ok) return false;
    unsigned link = import_le16(h), data = import_le16(h + 2);
    return link > 0 && data > link && (int64_t)(data - 1) * 256LL < (int64_t)size;
}

static bool verify_engine_boot(const char *stage, HubEngine engine)
{
    if (engine == HUB_XSYSTEM4) {
        char script[HUB_PATH_SIZE];
        struct stat st;
        return hub_system4_active_script(stage, script) &&
               !lstat(script, &st) && S_ISREG(st.st_mode) && st.st_size > 0;
    }
    if (engine != HUB_XSYSTEM35 && engine != HUB_SYSTEM3)
        return false;
    DIR *dir = opendir(stage);
    if (!dir) return false;
    bool ok = false;
    for (const struct dirent *entry; (entry = readdir(dir)); ) {
        char path[HUB_PATH_SIZE];
        struct stat st;
        if (engine == HUB_XSYSTEM35) {
            if (!is_xsystem35_boot_name(entry->d_name)) continue;
            if (mods_path(path, stage, entry->d_name) &&
                !lstat(path, &st) && S_ISREG(st.st_mode) && st.st_size > 0) {
                ok = true;
                break;
            }
        } else {
            if (strcasecmp(entry->d_name, "ADISK.DAT") &&
                strcasecmp(entry->d_name, "GDISK.DAT") &&
                strcasecmp(entry->d_name, "AGAME.DAT"))
                continue;
            if (mods_path(path, stage, entry->d_name) &&
                !lstat(path, &st) && S_ISREG(st.st_mode) &&
                valid_system3_disk(path, st.st_size)) {
                ok = true;
                break;
            }
        }
    }
    closedir(dir);
    return ok;
}

static bool verify_game(const char *stage, void *context)
{
    VerifyGame *verify = context;
    if (verify->game)
        return mods_game(stage, verify->engine) == verify->game;
    return verify_engine_boot(stage, verify->engine);
}

bool mods_apply(const char *root, const HubGame *game, ModsKind kind,
                const ModsRelease *release, const ModsRelease *base,
                const char *local_archive, const ModsCallbacks *cb, char error[160])
{
    char source[HUB_PATH_SIZE], rel[HUB_PATH_SIZE] = "";
    HubInstallTransaction *tx = NULL;
    cJSON *ledger = NULL;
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
    why = "Could not stage the installed game. Check free SD space.";
    if (!copy_tree(tx, source, rel, 0, cb)) goto done;
    const char *stage = hub_install_stage(tx);
    if (kind == MODS_UNCENSORED) {
        why = "Could not update the standalone CG patch.";
        if (!clear_uncensored(stage) || (release && !apply_download(tx, NULL, release, cb)))
            goto done;
    } else {
        bool found;
        ledger = load_ledger(stage, &found);
        why = "The installed overlay's restore record is unreadable.";
        if (found && !ledger) goto done;
        bool keep = false;
        if (release && release->patch && release->base_id && ledger) {
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(ledger, "id");
            keep = cJSON_IsNumber(id) && id->valueint == release->base_id;
        }
        why = "Could not restore the previous overlay.";
        if (ledger && !keep) {
            if (!restore(stage, ledger, cb)) goto done;
            cJSON_Delete(ledger);
            ledger = NULL;
        }
        if (release || local_archive) {
            why = "Could not apply the archive. The installed game was not changed.";
            if (!ledger) {
                ledger = cJSON_CreateObject();
                if (!ledger || !cJSON_AddArrayToObject(ledger, "files")) goto done;
            }
            cJSON *files = cJSON_GetObjectItemCaseSensitive(ledger, "files");
            if (release && release->patch && !keep) {
                why = "Could not install the required full release.";
                if (!base || !release->base_id || base->patch || base->file_id != release->base_id ||
                    base->kind != kind || strcmp(base->id, release->id) ||
                    strcmp(base->group, release->group) || !apply_download(tx, files, base, cb))
                    goto done;
            }
            why = "Could not download, verify or apply the overlay archive.";
            bool is_evenicle2 = descriptor && !strcmp(descriptor->id, "evenicle2");
            if (!(release ? apply_download(tx, files, release, cb) :
                  apply_archive(tx, files, local_archive, is_evenicle2, cb)) ||
                !save_ledger(stage, ledger, release, local_archive))
                goto done;
        }
    }
    why = "The staged game did not pass verification or could not be published.";
    VerifyGame verify = {descriptor, game->engine};
    if (!update(cb, "Verifying staged game") || !hub_install_verify(tx, verify_game, &verify) ||
        !update(cb, "Publishing on SD") || !hub_install_commit(tx))
        goto done;
    tx = NULL;
    ok = true;
done:
    cJSON_Delete(ledger);
    if (tx && !hub_install_rollback(tx))
        why = "Rollback is incomplete. Restart AliceHub to recover this game.";
    snprintf(error, 160, "%s", ok ? "" : why);
    return ok;
}
