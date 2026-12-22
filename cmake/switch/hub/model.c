#include "model.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#if (defined(__SWITCH__) && (defined(ALICEHUB_SWITCH_HUB) || defined(ALICEHUB_SWITCH_XSYSTEM4))) || \
    (defined(ALICEHUB_LINUX) && (defined(ALICEHUB_HUB_APP) || defined(ALICEHUB_LINUX_XSYSTEM4)))
#define ALICEHUB_USE_UTFSJIS 1
#include "system4/utfsjis.h"
#elif !defined(__SWITCH__)
#include <iconv.h>
#endif

const HubEngineInfo hub_engines[HUB_ENGINE_COUNT] = {
    [HUB_SYSTEM3] = {"system3", "System 3", "sdmc:/switch/system3.nro"},
    [HUB_XSYSTEM35] = {"xsystem35", "System 3.5", "sdmc:/switch/xsystem35.nro"},
    [HUB_XSYSTEM4] = {"xsystem4", "System 4", "sdmc:/switch/xsystem4.nro"},
};

bool hub_game_init(HubGame *game, HubEngine engine, const char *name)
{
    size_t n = strlen(name);
    if ((unsigned)engine >= HUB_ENGINE_COUNT || !n || n >= sizeof(game->name) || *name == '.')
        return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p == 127 || *p == '/' || *p == '\\' || *p == ':')
            return false;
    game->engine = engine;
    memcpy(game->name, name, n + 1);
    snprintf(game->game_id, sizeof(game->game_id), "%s:%s", hub_engines[engine].id, name);
    snprintf(game->instance_id, sizeof(game->instance_id), "local:%s:%s", hub_engines[engine].id, name);
    return true;
}

static bool game_path(const char *root, const HubGame *game, const char *base,
                      char path[HUB_PATH_SIZE])
{
    return (unsigned)game->engine < HUB_ENGINE_COUNT &&
           (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s/%s/%s", root,
                            hub_engines[game->engine].id, base, game->name) < HUB_PATH_SIZE;
}

bool hub_game_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE])
{
    return game_path(root, game, "games", path);
}

static char *ini_value(const char *ini_path, const char *key, bool quoted)
{
    struct stat st;
    if (lstat(ini_path, &st) || !S_ISREG(st.st_mode) || st.st_size > 256 * 1024)
        return NULL;
    FILE *fp = fopen(ini_path, "rb");
    if (!fp)
        return NULL;
    size_t size = (size_t)st.st_size;
    char *contents = malloc(size + 1);
    if (contents)
        contents[fread(contents, 1, size, fp)] = '\0';
    fclose(fp);
    if (!contents)
        return NULL;
    char *state, *value = NULL;
    size_t key_len = strlen(key);
    for (char *line = strtok_r(contents, "\n", &state); line; line = strtok_r(NULL, "\n", &state)) {
        char *p = !strncmp(line, "\xef\xbb\xbf", 3) ? line + 3 : line;
        while (*p && isspace((unsigned char)*p))
            ++p;
        if (!*p || *p == ';' || *p == '#' || (p[0] == '/' && p[1] == '/'))
            continue;
        char *eq = strchr(p, '=');
        if (!eq)
            continue;
        char *kend = eq;
        while (kend > p && isspace((unsigned char)kend[-1]))
            --kend;
        if ((size_t)(kend - p) != key_len ||
            (quoted ? strncmp(p, key, key_len) : strncasecmp(p, key, key_len)))
            continue;
        char *v = eq + 1;
        while (*v && isspace((unsigned char)*v))
            ++v;
        char *vend = v + strlen(v);
        if (*v == '"') {
            ++v;
            char *q = strchr(v, '"');
            vend = q ? q : v;
        } else if (!quoted) {
            for (char *c = v; *c; ++c) {
                if (*c == ';' || *c == '#' || (*c == '/' && c[1] == '/')) {
                    vend = c;
                    break;
                }
            }
            while (vend > v && isspace((unsigned char)vend[-1]))
                --vend;
        } else {
            vend = v;
        }
        free(value);
        value = vend > v ? strndup(v, (size_t)(vend - v)) : NULL;
    }
    free(contents);
    return value;
}

static const char *const standard_ini[] = {"System40.ini", "AliceStart.ini", "AliceStart2.ini", "AliceStart.CHS"};

static bool suffix(const char *name, const char *end)
{
    size_t n = strlen(name), len = strlen(end);
    return n >= len && !strcasecmp(name + n - len, end);
}

static bool boot_leaf(const char *name)
{
    if (!*name || *name == '.' || strlen(name) >= HUB_NAME_SIZE)
        return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (*p < 32 || *p == 127 || *p == '/' || *p == '\\' || *p == ':')
            return false;
    return true;
}

static bool boot_path(char path[HUB_PATH_SIZE], const char *dir, const char *name)
{
    if ((size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s", dir, name) < HUB_PATH_SIZE)
        return true;
    *path = '\0';
    return false;
}

static bool boot_regular(const char *path)
{
    struct stat st;
    return !lstat(path, &st) && S_ISREG(st.st_mode);
}

static bool boot_match(char path[HUB_PATH_SIZE], const char *dir, const char *name, bool directory)
{
    DIR *d = opendir(dir);
    if (!d)
        return false;
    char match[HUB_NAME_SIZE] = "";
    for (struct dirent *e; (e = readdir(d)); ) {
        if (strlen(e->d_name) >= sizeof(match))
            continue;
        if (!strcmp(e->d_name, name)) {
            strcpy(match, e->d_name);
            break;
        }
        if (!*match && !strcasecmp(e->d_name, name))
            strcpy(match, e->d_name);
    }
    closedir(d);
    struct stat st;
    return *match && boot_path(path, dir, match) && !lstat(path, &st) &&
           (directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
}

bool hub_system4_standard_ini(const char *name)
{
    for (size_t i = 0; i < sizeof(standard_ini) / sizeof(*standard_ini); ++i)
        if (!strcasecmp(name, standard_ini[i]))
            return true;
    return false;
}

static bool script_name(const char *name, bool chs)
{
    return (suffix(name, ".ain") && strcasecmp(name, "system39.ain")) ||
           (chs && suffix(name, ".chs") && strcasecmp(name, "AliceStart.CHS"));
}

static bool config_name(const char *name)
{
    return !strcasecmp(name, "AliceStart.CHS") || (suffix(name, ".ini") &&
           strcasecmp(name, "system3.ini") && strcasecmp(name, "system39.ini"));
}

typedef struct {
    char *name;
    int8_t kind; /* -1 = unprobed, 0 = other/symlink, 1 = regular, 2 = directory */
} BootDirEntry;

typedef struct {
    BootDirEntry *items;
    size_t count;
    size_t capacity;
} BootDirCache;

static void boot_dir_cache_free(BootDirCache *cache)
{
    for (size_t i = 0; i < cache->count; ++i)
        free(cache->items[i].name);
    free(cache->items);
    *cache = (BootDirCache){0};
}

static bool boot_dir_cache_load(const char *dir, BootDirCache *cache)
{
    *cache = (BootDirCache){0};
    DIR *d = opendir(dir);
    if (!d)
        return false;
    bool ok = true;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            ok = !errno;
            break;
        }
        if (strlen(e->d_name) >= HUB_NAME_SIZE)
            continue;
        if (cache->count == cache->capacity) {
            size_t next = cache->capacity ? cache->capacity * 2 : 32;
            BootDirEntry *p = realloc(cache->items, next * sizeof(*p));
            if (!p) {
                ok = false;
                break;
            }
            cache->items = p;
            cache->capacity = next;
        }
        char *copy = strdup(e->d_name);
        if (!copy) {
            ok = false;
            break;
        }
        cache->items[cache->count++] = (BootDirEntry){.name = copy, .kind = -1};
    }
    closedir(d);
    if (!ok)
        boot_dir_cache_free(cache);
    return ok;
}

static bool boot_dir_cache_probe(const char *dir, BootDirEntry *entry, char path[HUB_PATH_SIZE])
{
    if (!boot_path(path, dir, entry->name))
        return false;
    if (entry->kind < 0) {
        struct stat st;
        if (lstat(path, &st))
            entry->kind = 0;
        else if (S_ISREG(st.st_mode))
            entry->kind = 1;
        else if (S_ISDIR(st.st_mode))
            entry->kind = 2;
        else
            entry->kind = 0;
    }
    return true;
}

static bool boot_dir_cache_match(BootDirCache *cache, char path[HUB_PATH_SIZE],
                                 const char *dir, const char *name, bool directory)
{
    BootDirEntry *match = NULL;
    for (size_t i = 0; i < cache->count; ++i) {
        BootDirEntry *e = &cache->items[i];
        if (!strcmp(e->name, name)) {
            match = e;
            break;
        }
        if (!match && !strcasecmp(e->name, name))
            match = e;
    }
    if (!match || !boot_dir_cache_probe(dir, match, path))
        return false;
    return match->kind == (directory ? 2 : 1);
}

static bool configured_path_cached(BootDirCache *cache, const char *dir, char *code, char path[HUB_PATH_SIZE])
{
    if (*code == '/' || *code == '\\' || strchr(code, ':'))
        return false;
    char current[HUB_PATH_SIZE];
    if ((size_t)snprintf(current, sizeof(current), "%s", dir) >= sizeof(current))
        return false;
    bool at_root = true;
    char *state;
    for (char *p = strtok_r(code, "/\\", &state); p; ) {
        char *next = strtok_r(NULL, "/\\", &state);
        if (strcmp(p, ".")) {
            if (!strcmp(p, "..") || (!next && !script_name(p, true)))
                return false;
            bool matched = (cache && at_root)
                ? boot_dir_cache_match(cache, path, current, p, next != NULL)
                : boot_match(path, current, p, next != NULL);
            if (!matched)
                return false;
            if (!next)
                return true;
            strcpy(current, path);
            at_root = false;
        }
        p = next;
    }
    return false;
}

static bool decoded_path_cached(BootDirCache *cache, const char *dir, const char *code, char path[HUB_PATH_SIZE])
{
    char decoded[HUB_PATH_SIZE];
    if (strlen(code) >= sizeof(decoded))
        return false;
    strcpy(decoded, code);
    if (configured_path_cached(cache, dir, decoded, path))
        return true;
#if defined(ALICEHUB_USE_UTFSJIS) || !defined(__SWITCH__)
    for (int gbk = 0; gbk <= 1; ++gbk) {
        bool valid = false;
#ifdef ALICEHUB_USE_UTFSJIS
        char *converted = cjk2utf_strict_buf(code, strlen(code), gbk, decoded, sizeof(decoded), &valid);
        bool found = valid && strcmp(code, converted) && configured_path_cached(cache, dir, converted, path);
        if (converted != decoded)
            free(converted);
#else
        iconv_t cvt = iconv_open("UTF-8", gbk ? "GBK" : "CP932");
        if (cvt != (iconv_t)-1) {
            char *in = (char *)code, *out = decoded;
            size_t remaining = strlen(code), space = sizeof(decoded) - 1;
            valid = iconv(cvt, &in, &remaining, &out, &space) != (size_t)-1;
            *out = '\0';
            iconv_close(cvt);
        }
        bool found = valid && strcmp(code, decoded) && configured_path_cached(cache, dir, decoded, path);
#endif
        if (found)
            return true;
    }
#endif
    return false;
}

static bool configured_script_cached(BootDirCache *cache, const char *dir, const char *ini,
                                     char script[HUB_PATH_SIZE])
{
    char path[HUB_PATH_SIZE];
    if (!boot_leaf(ini) || !config_name(ini) || !boot_path(path, dir, ini))
        return false;
    char *code = ini_value(path, "CodeName", false);
    bool found = code && decoded_path_cached(cache, dir, code, script);
    free(code);
    return found;
}

bool hub_system4_configured_script(const char *dir, const char *ini, char script[HUB_PATH_SIZE])
{
    return configured_script_cached(NULL, dir, ini, script);
}

static bool default_ini_cached(BootDirCache *cache, const char *dir, char path[HUB_PATH_SIZE])
{
    char unused[HUB_PATH_SIZE];
    if ((boot_dir_cache_match(cache, unused, dir, "CHS.TBL", false) &&
         boot_dir_cache_match(cache, path, dir, standard_ini[3], false)) ||
        (boot_dir_cache_match(cache, unused, dir, "haru_c.ain", false) &&
         boot_dir_cache_match(cache, path, dir, standard_ini[2], false)))
        return true;
    for (size_t i = 0; i < sizeof(standard_ini) / sizeof(*standard_ini); ++i)
        if (boot_dir_cache_match(cache, path, dir, standard_ini[i], false))
            return true;
    return false;
}

static bool default_ini(const char *dir, char path[HUB_PATH_SIZE])
{
    BootDirCache cache;
    if (!boot_dir_cache_load(dir, &cache))
        return false;
    bool found = default_ini_cached(&cache, dir, path);
    boot_dir_cache_free(&cache);
    return found;
}

static bool ini_uses_dsr(const char *path)
{
    char *value = ini_value(path, "SaveFolder", false);
    bool dsr = value && !strcasecmp(value, "SaveDataDSR");
    free(value);
    return dsr;
}

typedef struct {
    char *name;
    char *script;
    bool listed;
} BootFile;

static int boot_order(const void *a, const void *b)
{
    return strcmp(((const BootFile *)a)->name, ((const BootFile *)b)->name);
}

static bool scan_boot(const char *dir, HubBootEntries *entries, char target[HUB_PATH_SIZE],
                      bool *uses_dsr, bool *has_dsr)
{
    *entries = (HubBootEntries){0};
    *target = '\0';
    *uses_dsr = false;
    BootDirCache cache;
    if (!boot_dir_cache_load(dir, &cache))
        return false;
    char path[HUB_PATH_SIZE], preferred[HUB_PATH_SIZE];
    bool standard = default_ini_cached(&cache, dir, preferred);
    bool isolated = standard && ini_uses_dsr(preferred);
    *uses_dsr = isolated;
    if (standard && strlen(dir) >= HUB_PATH_SIZE) {
        boot_dir_cache_free(&cache);
        return false;
    }
    bool chs = boot_dir_cache_match(&cache, path, dir, "CHS.TBL", false);
    size_t count = 0, capacity = 0;
    BootFile *files = NULL;
    bool ok = true;
    for (size_t i = 0; i < cache.count; ++i) {
        BootDirEntry *e = &cache.items[i];
        const char *name = e->name;
        if (!boot_leaf(name) || (!config_name(name) && !script_name(name, chs)) ||
            !boot_dir_cache_probe(dir, e, path) || e->kind != 1)
            continue;
        char script[HUB_PATH_SIZE];
        bool ini = config_name(name);
        if (ini && !configured_script_cached(&cache, dir, name, script))
            continue;
        if (count == capacity) {
            size_t next = capacity ? capacity * 2 : 8;
            BootFile *p = realloc(files, next * sizeof(*p));
            if (!p) { ok = false; break; }
            files = p;
            capacity = next;
        }
        BootFile *file = &files[count++];
        *file = (BootFile){.name = strdup(name), .script = ini ? strdup(script) : NULL};
        if (!file->name || (ini && !file->script)) { ok = false; break; }
        isolated |= ini && ini_uses_dsr(path);
    }
    boot_dir_cache_free(&cache);
    if (ok && count) {
        entries->names = calloc(count, sizeof(*entries->names));
        ok = entries->names != NULL;
    }
    if (ok) {
        if (count > 1)
            qsort(files, count, sizeof(*files), boot_order);
        const char *config = NULL, *ain = NULL, *other_script = NULL;
        bool alternate = false;
        for (size_t i = 0; i < count; ++i) {
            BootFile *file = &files[i];
            if (file->script) {
                if (!config) config = file->name;
                file->listed = true;
                entries->names[entries->count++] = file->name;
                alternate |= standard && strcmp(strrchr(preferred, '/') + 1, file->name);
            }
        }
        for (size_t i = 0; i < count; ++i) {
            BootFile *file = &files[i];
            if (file->script)
                continue;
            if (!other_script) other_script = file->name;
            if (!ain && suffix(file->name, ".ain")) ain = file->name;
            if (isolated && strcasecmp(file->name, "AliceCN.ain"))
                continue;
            if (!boot_path(path, dir, file->name))
                continue;
            bool configured = false;
            for (size_t j = 0; j < count; ++j)
                if (files[j].script && !strcmp(path, files[j].script)) {
                    configured = true;
                    break;
                }
            if (!configured) {
                file->listed = true;
                entries->names[entries->count++] = file->name;
                alternate = true;
            }
        }
        const char *automatic = config ? config : ain ? ain : other_script;
        if (standard)
            strcpy(target, dir);
        else if (automatic && boot_path(target, dir, automatic)) {
            *uses_dsr = config && ini_uses_dsr(target);
        }
        if (entries->count < 2 && !(standard && alternate))
            hub_boot_entries_free(entries);
        if (has_dsr)
            *has_dsr = isolated;
    }
    for (size_t i = 0; i < count; ++i) {
        if (!files[i].listed)
            free(files[i].name);
        free(files[i].script);
    }
    free(files);
    return ok;
}

bool hub_system4_boot_entries(const char *dir, HubBootEntries *entries)
{
    char target[HUB_PATH_SIZE];
    bool uses_dsr;
    return scan_boot(dir, entries, target, &uses_dsr, NULL);
}

void hub_boot_entries_free(HubBootEntries *entries)
{
    for (size_t i = 0; i < entries->count; ++i)
        free(entries->names[i]);
    free(entries->names);
    *entries = (HubBootEntries){0};
}

bool hub_system4_resolve(const char *dir, char target[HUB_PATH_SIZE], bool *uses_dsr)
{
    HubBootEntries entries;
    if (!scan_boot(dir, &entries, target, uses_dsr, NULL))
        return false;
    char selected[HUB_NAME_SIZE];
    if (hub_game_boot_get(dir, selected))
        for (size_t i = 0; i < entries.count; ++i)
            if (!strcmp(selected, entries.names[i])) {
                if (boot_path(target, dir, selected))
                    *uses_dsr = config_name(selected) && ini_uses_dsr(target);
                break;
            }
    hub_boot_entries_free(&entries);
    return *target != '\0';
}

bool hub_game_uses_daisengoku_save_folder(const char *game_dir)
{
    char target[HUB_PATH_SIZE];
    bool uses_dsr;
    return game_dir && *game_dir && hub_system4_resolve(game_dir, target, &uses_dsr) && uses_dsr;
}

bool hub_system4_has_daisengoku_entry(const char *dir, bool *has_dsr)
{
    HubBootEntries entries;
    char target[HUB_PATH_SIZE];
    bool uses_dsr;
    bool ok = scan_boot(dir, &entries, target, &uses_dsr, has_dsr);
    hub_boot_entries_free(&entries);
    return ok;
}

static const char *path_leaf(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

bool hub_system4_save_key(const char *name, const char *dir, const char *target,
                          char key[HUB_PATH_SIZE])
{
    char *folder = NULL, ini[HUB_PATH_SIZE];
    if (target && !strcmp(dir, target) && default_ini(dir, ini))
        folder = ini_value(ini, "SaveFolder", false);
    else if (target && strcmp(dir, target) && config_name(path_leaf(target)))
        folder = ini_value(target, "SaveFolder", false);
    int length;
    if (folder && !strcasecmp(folder, "SaveDataDSR")) {
        length = snprintf(key, HUB_PATH_SIZE, "%s" HUB_DSR_SUFFIX, name);
    } else if (!folder || !strcasecmp(folder, "SaveData")) {
        length = snprintf(key, HUB_PATH_SIZE, "%s", name);
    } else {
        uint64_t hash = UINT64_C(14695981039346656037);
        for (const unsigned char *p = (const unsigned char *)folder; *p; ++p)
            hash = (hash ^ *p) * UINT64_C(1099511628211);
        length = snprintf(key, HUB_PATH_SIZE, HUB_ENTRY_SAVES "/%s/%016" PRIx64, name, hash);
    }
    free(folder);
    return (size_t)length < HUB_PATH_SIZE;
}

bool hub_system4_save_folder(const char *dir, char folder[HUB_NAME_SIZE])
{
    strcpy(folder, "SaveData");
    if (!dir || !*dir)
        return false;
    char target[HUB_PATH_SIZE], ini[HUB_PATH_SIZE];
    bool uses_dsr = false;
    if (!hub_system4_resolve(dir, target, &uses_dsr))
        return false;
    char *value = NULL;
    if (!strcmp(dir, target) && default_ini(dir, ini))
        value = ini_value(ini, "SaveFolder", false);
    else if (strcmp(dir, target) && config_name(path_leaf(target)))
        value = ini_value(target, "SaveFolder", false);
    bool valid = value && boot_leaf(value);
    if (valid)
        snprintf(folder, HUB_NAME_SIZE, "%s", value);
    free(value);
    return valid;
}

bool hub_system4_active_script(const char *dir, char script[HUB_PATH_SIZE])
{
    *script = '\0';
    if (!dir || !*dir)
        return false;
    char target[HUB_PATH_SIZE], ini[HUB_PATH_SIZE];
    bool uses_dsr = false;
    if (!hub_system4_resolve(dir, target, &uses_dsr))
        return false;
    if (!strcmp(dir, target)) {
        if (default_ini(dir, ini) && hub_system4_configured_script(dir, path_leaf(ini), script))
            return true;
    } else if (config_name(path_leaf(target))) {
        if (hub_system4_configured_script(dir, path_leaf(target), script))
            return true;
    } else if (script_name(path_leaf(target), true) && boot_regular(target)) {
        snprintf(script, HUB_PATH_SIZE, "%s", target);
        return true;
    }
    DIR *d = opendir(dir);
    if (!d)
        return false;
    char best[HUB_NAME_SIZE] = "";
    char path[HUB_PATH_SIZE];
    for (struct dirent *e; (e = readdir(d)); ) {
        const char *name = e->d_name;
        if (!boot_leaf(name) || !suffix(name, ".ain") || !strcasecmp(name, "system39.ain") ||
            !boot_path(path, dir, name) || !boot_regular(path))
            continue;
        if (!*best || strcmp(name, best) < 0)
            strcpy(best, name);
    }
    closedir(d);
    return *best && boot_path(script, dir, best);
}

static bool selected_save_key(const char *root, const HubGame *game, char key[HUB_PATH_SIZE])
{
    if ((unsigned)game->engine >= HUB_ENGINE_COUNT)
        return false;
    if (game->engine != HUB_XSYSTEM4)
        return (size_t)snprintf(key, HUB_PATH_SIZE, "%s", game->name) < HUB_PATH_SIZE;
    char dir[HUB_PATH_SIZE], target[HUB_PATH_SIZE];
    bool uses_dsr;
    if (!hub_game_path(root, game, dir))
        return false;
    bool found = hub_system4_resolve(dir, target, &uses_dsr);
    return hub_system4_save_key(game->name, dir, found ? target : NULL, key);
}

bool hub_game_save_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE])
{
    char key[HUB_PATH_SIZE];
    return selected_save_key(root, game, key) &&
           (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s/saves/%s", root,
                            hub_engines[game->engine].id, key) < HUB_PATH_SIZE;
}

bool hub_game_save_manager_path(const char *root, const HubGame *game, char path[HUB_PATH_SIZE])
{
    char key[HUB_PATH_SIZE];
    return selected_save_key(root, game, key) &&
           (size_t)snprintf(path, HUB_PATH_SIZE, "%s/save-manager/%s/%s", root,
                            hub_engines[game->engine].id, key) < HUB_PATH_SIZE;
}

static int by_name(const void *a, const void *b)
{
    const HubGame *x = a, *y = b;
    int order = strcasecmp(x->name, y->name);
    return order ? order : strcmp(x->instance_id, y->instance_id);
}

static int by_engine(const void *a, const void *b)
{
    const HubGame *x = a, *y = b;
    return x->engine == y->engine ? by_name(a, b) : (int)x->engine - (int)y->engine;
}

void hub_library_sort(HubLibrary *library, HubSort sort)
{
    if (library->count > 1)
        qsort(library->games, library->count, sizeof(*library->games),
              sort == HUB_SORT_ENGINE ? by_engine : by_name);
}

static unsigned char fold_ascii(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

bool hub_game_matches(const HubGame *game, const char *query)
{
    if (!*query)
        return true;
    for (const char *start = game->name; *start; ++start) {
        const char *title = start;
        const char *term = query;
        while (*title && *term && fold_ascii(*title) == fold_ascii(*term)) {
            ++title;
            ++term;
        }
        if (!*term)
            return true;
    }
    return false;
}

bool hub_library_scan(HubLibrary *library, const char *root)
{
    HubLibrary next = {0};
    size_t capacity = 0;
    for (HubEngine i = 0; i < HUB_ENGINE_COUNT; ++i) {
        char base[HUB_PATH_SIZE];
        if ((size_t)snprintf(base, sizeof(base), "%s/%s/games", root, hub_engines[i].id) >= sizeof(base))
            goto fail;
        DIR *dir = opendir(base);
        if (!dir) {
            if (errno == ENOENT)
                continue;
            goto fail;
        }
        for (;;) {
            errno = 0;
            struct dirent *ent = readdir(dir);
            if (!ent) {
                int error = errno;
                closedir(dir);
                if (error)
                    goto fail;
                break;
            }
            HubGame game = {0};
            char path[HUB_PATH_SIZE];
            struct stat st;
            if (!hub_game_init(&game, i, ent->d_name) || !hub_game_path(root, &game, path) ||
                stat(path, &st) || !S_ISDIR(st.st_mode))
                continue;
            if (next.count == capacity) {
                size_t grown = capacity ? capacity * 2 : 32;
                HubGame *games = realloc(next.games, grown * sizeof(*games));
                if (!games) {
                    closedir(dir);
                    goto fail;
                }
                next.games = games;
                capacity = grown;
            }
            next.games[next.count++] = game;
        }
    }
    hub_library_sort(&next, HUB_SORT_NAME);
    hub_library_free(library);
    *library = next;
    return true;
fail:
    hub_library_free(&next);
    return false;
}

void hub_library_free(HubLibrary *library)
{
    free(library->games);
    *library = (HubLibrary){0};
}

static bool read_line(FILE *file, char *buffer, size_t size)
{
    size_t used = 0;
    for (int c; (c = fgetc(file)) != EOF;) {
        if (c == '\n') {
            buffer[used] = '\0';
            return true;
        }
        if (c < 32 || c == 127 || used + 1 == size)
            return false;
        buffer[used++] = c;
    }
    return false;
}

static bool storage_path(char path[HUB_PATH_SIZE], const char *root, const char *name, const char *suffix)
{
    return (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s%s", root, name, suffix) < HUB_PATH_SIZE;
}

static bool publish(const char *root, const char *name, const char *record)
{
    char path[HUB_PATH_SIZE], temp[HUB_PATH_SIZE], backup[HUB_PATH_SIZE];
    if (!storage_path(path, root, name, "") || !storage_path(temp, root, name, ".tmp") ||
        !storage_path(backup, root, name, ".bak"))
        return false;
#if !defined(__SWITCH__) && defined(O_NOFOLLOW)
    unlink(temp);
    int fd = open(temp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0644);
    if (fd < 0)
        return false;
    FILE *file = fdopen(fd, "wb");
    if (!file) {
        close(fd);
        remove(temp);
        return false;
    }
#else
    FILE *file = fopen(temp, "wb");
    if (!file)
        return false;
#endif
    bool ok = fputs(record, file) >= 0;
    if (fclose(file) || !ok) {
        remove(temp);
        return false;
    }
#if defined(__vita__) || defined(ALICEHUB_VITA)
    /* VitaSDK newlib _rename_r() unlinks dst before renaming src -> dst;
     * move any existing file aside to .bak first so a power loss never leaves no file. */
    struct stat st;
    if (stat(path, &st) == 0) {
        if (!S_ISREG(st.st_mode)) {
            remove(temp);
            return false;
        }
        remove(backup);
        if (rename(path, backup)) {
            remove(temp);
            return false;
        }
        if (rename(temp, path)) {
            rename(backup, path);
            remove(temp);
            return false;
        }
        remove(backup);
        return true;
    }
    if (errno != ENOENT || rename(temp, path)) {
        remove(temp);
        return false;
    }
    remove(backup);
    return true;
#else
    if (!rename(temp, path))
        return true;
    remove(backup);
    if (rename(path, backup)) {
        remove(temp);
        return false;
    }
    if (rename(temp, path)) {
        rename(backup, path);
        remove(temp);
        return false;
    }
    remove(backup);
    return true;
#endif
}

static bool read_game_setting(const char *dir, const char *name, char *value, size_t size)
{
    char path[HUB_PATH_SIZE];
    if (!dir || !*dir || !storage_path(path, dir, name, ""))
        return false;
    FILE *file = boot_regular(path) ? fopen(path, "rb") : NULL;
    if (!file && storage_path(path, dir, name, ".bak") && boot_regular(path))
        file = fopen(path, "rb");
    if (!file)
        return false;
    bool ok = read_line(file, value, size) && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return ok;
}

bool hub_game_boot_get(const char *dir, char entry[HUB_NAME_SIZE])
{
    char saved[HUB_NAME_SIZE];
    *entry = '\0';
    bool ok = read_game_setting(dir, HUB_BOOT_SETTING, saved, sizeof(saved)) &&
              (!*saved || boot_leaf(saved));
    if (ok)
        strcpy(entry, saved);
    return ok;
}

bool hub_game_boot_set(const char *dir, const char *entry)
{
    char record[HUB_NAME_SIZE + 1];
    if (*entry && !boot_leaf(entry))
        return false;
    snprintf(record, sizeof(record), "%s\n", entry);
    return publish(dir, HUB_BOOT_SETTING, record);
}

const char *hub_text_encoding_cli(HubTextEncoding encoding)
{
    switch (encoding) {
    case HUB_ENCODING_SJIS: return "sjis";
    case HUB_ENCODING_GBK: return "gbk";
    case HUB_ENCODING_UTF8: return "utf8";
    default: return NULL;
    }
}

const char *hub_text_encoding_label(HubTextEncoding encoding)
{
    switch (encoding) {
    case HUB_ENCODING_SJIS: return "Shift-JIS";
    case HUB_ENCODING_GBK: return "GBK";
    case HUB_ENCODING_UTF8: return "UTF-8";
    default: return "自动";
    }
}

HubTextEncoding hub_game_encoding_get(const char *dir)
{
    char saved[32];
    if (!read_game_setting(dir, HUB_ENCODING_SETTING, saved, sizeof(saved)))
        return HUB_ENCODING_AUTO;
    if (!strcasecmp(saved, "sjis") || !strcasecmp(saved, "shift_jis") ||
        !strcasecmp(saved, "shift-jis") || !strcasecmp(saved, "cp932"))
        return HUB_ENCODING_SJIS;
    if (!strcasecmp(saved, "gbk") || !strcasecmp(saved, "gb2312") ||
        !strcasecmp(saved, "gb18030") || !strcasecmp(saved, "cp936"))
        return HUB_ENCODING_GBK;
    if (!strcasecmp(saved, "utf8") || !strcasecmp(saved, "utf-8"))
        return HUB_ENCODING_UTF8;
    return HUB_ENCODING_AUTO;
}

bool hub_game_encoding_set(const char *dir, HubTextEncoding encoding)
{
    if (!dir || !*dir)
        return false;
    switch (encoding) {
    case HUB_ENCODING_AUTO: return publish(dir, HUB_ENCODING_SETTING, "\n");
    case HUB_ENCODING_SJIS: return publish(dir, HUB_ENCODING_SETTING, "sjis\n");
    case HUB_ENCODING_GBK: return publish(dir, HUB_ENCODING_SETTING, "gbk\n");
    case HUB_ENCODING_UTF8: return publish(dir, HUB_ENCODING_SETTING, "utf8\n");
    default: return false;
    }
}

const char *hub_upscaler_value(HubUpscaler upscaler)
{
    static const char *const values[HUB_UPSCALER_COUNT] = {
        [HUB_UPSCALER_DEFAULT] = "default",
        [HUB_UPSCALER_ANIME4K] = "anime4k",
        [HUB_UPSCALER_FSR] = "fsr",
        [HUB_UPSCALER_CAS] = "cas",
        [HUB_UPSCALER_LANCZOS] = "lanczos",
        [HUB_UPSCALER_CATMULL_ROM] = "catmull_rom",
        [HUB_UPSCALER_XBRZ] = "xbrz",
        [HUB_UPSCALER_SHARP_BILINEAR] = "sharp_bilinear",
        [HUB_UPSCALER_NEAREST] = "nearest",
    };
    return (unsigned)upscaler < HUB_UPSCALER_COUNT ? values[upscaler] : NULL;
}

bool hub_upscaler_supports_strength(HubUpscaler mode)
{
    return mode == HUB_UPSCALER_ANIME4K || mode == HUB_UPSCALER_FSR ||
           mode == HUB_UPSCALER_CAS || mode == HUB_UPSCALER_LANCZOS ||
           mode == HUB_UPSCALER_CATMULL_ROM || mode == HUB_UPSCALER_XBRZ;
}

bool hub_upscaler_supports_deblur(HubUpscaler mode)
{
    return mode == HUB_UPSCALER_ANIME4K;
}

bool hub_upscaler_supports_edge_threshold(HubUpscaler mode)
{
    return mode == HUB_UPSCALER_ANIME4K || mode == HUB_UPSCALER_FSR ||
           mode == HUB_UPSCALER_CAS || mode == HUB_UPSCALER_XBRZ;
}

bool hub_upscaler_supports_softness(HubUpscaler mode)
{
    return mode != HUB_UPSCALER_DEFAULT && mode != HUB_UPSCALER_NEAREST &&
           (unsigned)mode < HUB_UPSCALER_COUNT;
}

bool hub_upscaler_supports_anti_ring(HubUpscaler mode)
{
    return mode == HUB_UPSCALER_ANIME4K || mode == HUB_UPSCALER_FSR ||
           mode == HUB_UPSCALER_LANCZOS || mode == HUB_UPSCALER_CATMULL_ROM;
}

HubUpscalingConfig hub_upscaler_defaults(HubUpscaler mode)
{
    HubUpscalingConfig cfg = {
        .mode = (unsigned)mode < HUB_UPSCALER_COUNT ? mode : HUB_UPSCALER_DEFAULT,
        .strength = 0,
        .deblur = 0,
        .edge_threshold = 0,
        .softness = 0,
        .anti_ring = false,
        .vibrance = 0,
        .gamma_pct = 100,
        .min_scale_pct = 100,
    };
    switch (cfg.mode) {
    case HUB_UPSCALER_ANIME4K:
        cfg.strength = 80;
        cfg.edge_threshold = 15;
        cfg.anti_ring = true;
        cfg.min_scale_pct = 120;
        break;
    case HUB_UPSCALER_FSR:
        cfg.strength = 85;
        cfg.edge_threshold = 15;
        cfg.anti_ring = true;
        break;
    case HUB_UPSCALER_CAS:
        cfg.strength = 75;
        cfg.edge_threshold = 10;
        break;
    case HUB_UPSCALER_LANCZOS:
    case HUB_UPSCALER_CATMULL_ROM:
        cfg.strength = 0;
        cfg.anti_ring = true;
        break;
    case HUB_UPSCALER_XBRZ:
        cfg.strength = 100;
        cfg.edge_threshold = 20;
        break;
    case HUB_UPSCALER_SHARP_BILINEAR:
        cfg.softness = 25;
        break;
    default:
        break;
    }
    return cfg;
}

void hub_upscaler_normalize(HubUpscalingConfig *cfg)
{
    if (!cfg)
        return;
    if ((unsigned)cfg->mode >= HUB_UPSCALER_COUNT || cfg->mode == HUB_UPSCALER_DEFAULT) {
        *cfg = hub_upscaler_defaults(HUB_UPSCALER_DEFAULT);
        return;
    }
    if (hub_upscaler_supports_strength(cfg->mode)) {
        if (cfg->strength < 0) cfg->strength = 0;
        if (cfg->strength > 200) cfg->strength = 200;
    } else {
        cfg->strength = 0;
    }
    if (hub_upscaler_supports_deblur(cfg->mode)) {
        if (cfg->deblur < 0) cfg->deblur = 0;
        if (cfg->deblur > 100) cfg->deblur = 100;
    } else {
        cfg->deblur = 0;
    }
    if (hub_upscaler_supports_edge_threshold(cfg->mode)) {
        if (cfg->edge_threshold < 0) cfg->edge_threshold = 0;
        if (cfg->edge_threshold > 100) cfg->edge_threshold = 100;
    } else {
        cfg->edge_threshold = 0;
    }
    if (hub_upscaler_supports_softness(cfg->mode)) {
        if (cfg->softness < 0) cfg->softness = 0;
        if (cfg->softness > 100) cfg->softness = 100;
    } else {
        cfg->softness = 0;
    }
    if (!hub_upscaler_supports_anti_ring(cfg->mode))
        cfg->anti_ring = false;
    if (cfg->vibrance < -50) cfg->vibrance = -50;
    if (cfg->vibrance > 50) cfg->vibrance = 50;
    if (cfg->gamma_pct < 70) cfg->gamma_pct = 70;
    if (cfg->gamma_pct > 130) cfg->gamma_pct = 130;
    if (cfg->min_scale_pct < 100) cfg->min_scale_pct = 100;
    if (cfg->min_scale_pct > 200) cfg->min_scale_pct = 200;
}

static bool upscaler_config_is_mode_defaults(const HubUpscalingConfig *cfg)
{
    HubUpscalingConfig norm = *cfg;
    hub_upscaler_normalize(&norm);
    HubUpscalingConfig def = hub_upscaler_defaults(norm.mode);
    return norm.mode == def.mode &&
           norm.strength == def.strength &&
           norm.deblur == def.deblur &&
           norm.edge_threshold == def.edge_threshold &&
           norm.softness == def.softness &&
           norm.anti_ring == def.anti_ring &&
           norm.vibrance == def.vibrance &&
           norm.gamma_pct == def.gamma_pct &&
           norm.min_scale_pct == def.min_scale_pct;
}

HubUpscalingConfig hub_game_upscaler_config_get(const char *dir)
{
    char saved[256];
    if (!read_game_setting(dir, HUB_UPSCALER_SETTING, saved, sizeof(saved)))
        return hub_upscaler_defaults(HUB_UPSCALER_DEFAULT);

    char *semi = strchr(saved, ';');
    if (semi)
        *semi = '\0';

    HubUpscaler mode = HUB_UPSCALER_DEFAULT;
    for (HubUpscaler m = HUB_UPSCALER_ANIME4K; m < HUB_UPSCALER_COUNT; ++m) {
        if (!strcmp(saved, hub_upscaler_value(m))) {
            mode = m;
            break;
        }
    }
    HubUpscalingConfig cfg = hub_upscaler_defaults(mode);
    if (mode == HUB_UPSCALER_DEFAULT || !semi)
        return cfg;

    char *p = semi + 1;
    while (p && *p) {
        char *next = strchr(p, ';');
        if (next)
            *next++ = '\0';
        char *eq = strchr(p, '=');
        if (eq && eq > p && eq[1] != '\0') {
            *eq = '\0';
            const char *k = p;
            const char *v = eq + 1;
            char *end = NULL;
            if (!strcmp(k, "strength")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.strength = (int)n;
            } else if (!strcmp(k, "deblur")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.deblur = (int)n;
            } else if (!strcmp(k, "edge") || !strcmp(k, "edge_threshold")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.edge_threshold = (int)n;
            } else if (!strcmp(k, "soft") || !strcmp(k, "softness")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.softness = (int)n;
            } else if (!strcmp(k, "ar") || !strcmp(k, "antiring") || !strcmp(k, "anti_ring")) {
                if (!strcmp(v, "1") || !strcasecmp(v, "true")) cfg.anti_ring = true;
                else if (!strcmp(v, "0") || !strcasecmp(v, "false")) cfg.anti_ring = false;
            } else if (!strcmp(k, "vib") || !strcmp(k, "vibrance")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.vibrance = (int)n;
            } else if (!strcmp(k, "gamma")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.gamma_pct = (int)n;
            } else if (!strcmp(k, "min") || !strcmp(k, "minscale") || !strcmp(k, "min_scale")) {
                long n = strtol(v, &end, 10);
                if (end != v && *end == '\0') cfg.min_scale_pct = (int)n;
            }
        }
        p = next;
    }
    hub_upscaler_normalize(&cfg);
    return cfg;
}

bool hub_game_upscaler_config_set(const char *dir, const HubUpscalingConfig *cfg)
{
    if (!dir || !*dir || !cfg || (unsigned)cfg->mode >= HUB_UPSCALER_COUNT)
        return false;
    HubUpscalingConfig norm = *cfg;
    hub_upscaler_normalize(&norm);
    const char *value = hub_upscaler_value(norm.mode);
    if (!value)
        return false;

    char record[256];
    if (norm.mode == HUB_UPSCALER_DEFAULT || upscaler_config_is_mode_defaults(&norm)) {
        snprintf(record, sizeof(record), "%s\n", value);
    } else {
        int len = snprintf(record, sizeof(record), "%s", value);
        if (hub_upscaler_supports_strength(norm.mode) && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";strength=%d", norm.strength);
        if (hub_upscaler_supports_deblur(norm.mode) && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";deblur=%d", norm.deblur);
        if (hub_upscaler_supports_edge_threshold(norm.mode) && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";edge=%d", norm.edge_threshold);
        if (hub_upscaler_supports_softness(norm.mode) && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";soft=%d", norm.softness);
        if (hub_upscaler_supports_anti_ring(norm.mode) && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";ar=%d", norm.anti_ring ? 1 : 0);
        if (norm.vibrance != 0 && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";vib=%d", norm.vibrance);
        if (norm.gamma_pct != 100 && len > 0 && (size_t)len < sizeof(record))
            len += snprintf(record + len, sizeof(record) - (size_t)len, ";gamma=%d", norm.gamma_pct);
        if (len > 0 && (size_t)len < sizeof(record))
            snprintf(record + len, sizeof(record) - (size_t)len, ";min=%d\n", norm.min_scale_pct);
    }
    return publish(dir, HUB_UPSCALER_SETTING, record);
}

HubUpscaler hub_game_upscaler_get(const char *dir)
{
    return hub_game_upscaler_config_get(dir).mode;
}

bool hub_game_upscaler_set(const char *dir, HubUpscaler mode)
{
    if ((unsigned)mode >= HUB_UPSCALER_COUNT)
        return false;
    HubUpscalingConfig cfg = hub_upscaler_defaults(mode);
    return hub_game_upscaler_config_set(dir, &cfg);
}

int hub_game_font_scale_get(const char *dir)
{
    char saved[32];
    if (!read_game_setting(dir, HUB_FONT_SCALE_SETTING, saved, sizeof(saved)) || !*saved)
        return HUB_FONT_SCALE_DEFAULT;
    char *end = NULL;
    long val = strtol(saved, &end, 10);
    if (end == saved || *end != '\0')
        return HUB_FONT_SCALE_DEFAULT;
    if (val < HUB_FONT_SCALE_MIN)
        val = HUB_FONT_SCALE_MIN;
    if (val > HUB_FONT_SCALE_MAX)
        val = HUB_FONT_SCALE_MAX;
    return (int)val;
}

bool hub_game_font_scale_set(const char *dir, int pct)
{
    if (!dir || !*dir)
        return false;
    if (pct < HUB_FONT_SCALE_MIN)
        pct = HUB_FONT_SCALE_MIN;
    if (pct > HUB_FONT_SCALE_MAX)
        pct = HUB_FONT_SCALE_MAX;
    if (pct == HUB_FONT_SCALE_DEFAULT) {
        struct stat st;
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
            return false;
        char path[HUB_PATH_SIZE], bak[HUB_PATH_SIZE], tmp[HUB_PATH_SIZE];
        if (!storage_path(path, dir, HUB_FONT_SCALE_SETTING, "") ||
            !storage_path(bak, dir, HUB_FONT_SCALE_SETTING, ".bak") ||
            !storage_path(tmp, dir, HUB_FONT_SCALE_SETTING, ".tmp"))
            return false;
        bool ok = (unlink(path) == 0 || errno == ENOENT);
        if (unlink(bak) != 0 && errno != ENOENT)
            ok = false;
        (void)unlink(tmp);
        return ok;
    }
    char record[32];
    snprintf(record, sizeof(record), "%d\n", pct);
    return publish(dir, HUB_FONT_SCALE_SETTING, record);
}

static int clamp_int(int value, int lo, int hi)
{
    if (value < lo)
        return lo;
    if (value > hi)
        return hi;
    return value;
}

HubAudioMixerConfig hub_audio_mixer_defaults(void)
{
    return (HubAudioMixerConfig){100, 100, 100, 100, 0u};
}

void hub_audio_mixer_normalize(HubAudioMixerConfig *cfg)
{
    if (!cfg)
        return;
    cfg->master_pct = clamp_int(cfg->master_pct, 0, 150);
    cfg->bgm_pct = clamp_int(cfg->bgm_pct, 0, 200);
    cfg->se_pct = clamp_int(cfg->se_pct, 0, 200);
    cfg->voice_pct = clamp_int(cfg->voice_pct, 0, 200);
    cfg->mute_mask &= 0x0fu;
}

bool hub_audio_mixer_is_default(const HubAudioMixerConfig *cfg)
{
    if (!cfg)
        return true;
    HubAudioMixerConfig norm = *cfg;
    hub_audio_mixer_normalize(&norm);
    return norm.master_pct == 100 &&
           norm.bgm_pct == 100 &&
           norm.se_pct == 100 &&
           norm.voice_pct == 100 &&
           norm.mute_mask == 0u;
}

HubAudioMixerConfig hub_game_audio_mixer_get(const char *dir)
{
    HubAudioMixerConfig cfg = hub_audio_mixer_defaults();
    char saved[64];
    if (!read_game_setting(dir, HUB_AUDIO_MIXER_SETTING, saved, sizeof(saved)) || !*saved)
        return cfg;
    int m = 100, b = 100, s = 100, v = 100;
    unsigned mask = 0u;
    if (sscanf(saved, "%d,%d,%d,%d,%u", &m, &b, &s, &v, &mask) == 5) {
        cfg.master_pct = m;
        cfg.bgm_pct = b;
        cfg.se_pct = s;
        cfg.voice_pct = v;
        cfg.mute_mask = mask;
        hub_audio_mixer_normalize(&cfg);
    }
    return cfg;
}

bool hub_game_audio_mixer_set(const char *dir, const HubAudioMixerConfig *cfg)
{
    if (!dir || !*dir || !cfg)
        return false;
    HubAudioMixerConfig norm = *cfg;
    hub_audio_mixer_normalize(&norm);
    if (hub_audio_mixer_is_default(&norm)) {
        struct stat st;
        if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode))
            return false;
        char path[HUB_PATH_SIZE], bak[HUB_PATH_SIZE], tmp[HUB_PATH_SIZE];
        if (!storage_path(path, dir, HUB_AUDIO_MIXER_SETTING, "") ||
            !storage_path(bak, dir, HUB_AUDIO_MIXER_SETTING, ".bak") ||
            !storage_path(tmp, dir, HUB_AUDIO_MIXER_SETTING, ".tmp"))
            return false;
        bool ok = (unlink(path) == 0 || errno == ENOENT);
        if (unlink(bak) != 0 && errno != ENOENT)
            ok = false;
        (void)unlink(tmp);
        return ok;
    }
    char record[64];
    snprintf(record, sizeof(record), "%d,%d,%d,%d,%u\n",
             norm.master_pct, norm.bgm_pct, norm.se_pct, norm.voice_pct, norm.mute_mask);
    return publish(dir, HUB_AUDIO_MIXER_SETTING, record);
}

HubFontAdjustmentConfig hub_font_adj_defaults(void)
{
    return (HubFontAdjustmentConfig){
        HUB_FONT_SCALE_DEFAULT,
        HUB_FONT_SPACING_DEFAULT,
        HUB_FONT_SPACING_DEFAULT,
        true
    };
}

void hub_font_adj_normalize(HubFontAdjustmentConfig *cfg)
{
    if (!cfg)
        return;
    cfg->font_scale_pct = clamp_int(cfg->font_scale_pct, HUB_FONT_SCALE_MIN, HUB_FONT_SCALE_MAX);
    cfg->letter_spacing_pct = clamp_int(cfg->letter_spacing_pct, HUB_FONT_SPACING_MIN, HUB_FONT_SPACING_MAX);
    cfg->line_spacing_pct = clamp_int(cfg->line_spacing_pct, HUB_FONT_SPACING_MIN, HUB_FONT_SPACING_MAX);
}

bool hub_font_adj_is_default(const HubFontAdjustmentConfig *cfg)
{
    if (!cfg)
        return true;
    HubFontAdjustmentConfig norm = *cfg;
    hub_font_adj_normalize(&norm);
    return norm.font_scale_pct == HUB_FONT_SCALE_DEFAULT &&
           norm.letter_spacing_pct == HUB_FONT_SPACING_DEFAULT &&
           norm.line_spacing_pct == HUB_FONT_SPACING_DEFAULT &&
           norm.overflow_guard;
}

/* Self-contained RFC 1321 MD5 for per-font profile hashing without external crypto libs. */
static void hub_md5_transform(uint32_t state[4], const uint8_t block[64])
{
    static const uint32_t k[64] = {
        0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
        0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
        0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
        0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
        0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
        0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
        0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
        0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u
    };
    static const unsigned s[64] = {
        7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
        5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
        4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
        6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
    };
    uint32_t m[16];
    for (unsigned i = 0; i < 16; ++i) {
        m[i] = (uint32_t)block[i * 4] |
               ((uint32_t)block[i * 4 + 1] << 8) |
               ((uint32_t)block[i * 4 + 2] << 16) |
               ((uint32_t)block[i * 4 + 3] << 24);
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t f, g;
        if (i < 16) {
            f = (b & c) | ((~b) & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | ((~d) & c);
            g = (5u * i + 1u) & 15u;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3u * i + 5u) & 15u;
        } else {
            f = c ^ (b | (~d));
            g = (7u * i) & 15u;
        }
        uint32_t tmp = d;
        d = c;
        c = b;
        uint32_t x = a + f + k[i] + m[g];
        b = b + ((x << s[i]) | (x >> (32u - s[i])));
        a = tmp;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

bool hub_compute_file_md5_hex(const char *path, char out[33])
{
    if (!out)
        return false;
    snprintf(out, 33, "%s", "default");
    if (!path || !*path)
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    uint32_t state[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    uint8_t buf[4096];
    uint8_t tail[64];
    size_t tail_len = 0;
    uint64_t total = 0;
    for (;;) {
        size_t n = fread(buf, 1, sizeof(buf), fp);
        if (n == 0)
            break;
        total += (uint64_t)n;
        size_t off = 0;
        if (tail_len > 0) {
            size_t take = 64u - tail_len;
            if (take > n) take = n;
            memcpy(tail + tail_len, buf, take);
            tail_len += take;
            off += take;
            if (tail_len == 64u) {
                hub_md5_transform(state, tail);
                tail_len = 0;
            }
        }
        while (off + 64u <= n) {
            hub_md5_transform(state, buf + off);
            off += 64u;
        }
        if (off < n) {
            tail_len = n - off;
            memcpy(tail, buf + off, tail_len);
        }
    }
    bool io_err = ferror(fp) != 0;
    fclose(fp);
    if (io_err)
        return false;
    tail[tail_len++] = 0x80u;
    if (tail_len > 56u) {
        memset(tail + tail_len, 0, 64u - tail_len);
        hub_md5_transform(state, tail);
        tail_len = 0;
    }
    memset(tail + tail_len, 0, 56u - tail_len);
    uint64_t bits = total * 8u;
    for (unsigned i = 0; i < 8; ++i)
        tail[56u + i] = (uint8_t)((bits >> (i * 8u)) & 0xffu);
    hub_md5_transform(state, tail);
    uint8_t digest[16];
    for (unsigned i = 0; i < 4; ++i) {
        digest[i * 4 + 0] = (uint8_t)(state[i] & 0xffu);
        digest[i * 4 + 1] = (uint8_t)((state[i] >> 8) & 0xffu);
        digest[i * 4 + 2] = (uint8_t)((state[i] >> 16) & 0xffu);
        digest[i * 4 + 3] = (uint8_t)((state[i] >> 24) & 0xffu);
    }
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 16; ++i) {
        out[i * 2] = hex[(digest[i] >> 4) & 0x0fu];
        out[i * 2 + 1] = hex[digest[i] & 0x0fu];
    }
    out[32] = '\0';
    return true;
}

static bool sanitize_font_id_token(const char *raw, char out[40])
{
    if (!raw || !*raw) {
        snprintf(out, 40, "%s", "default");
        return true;
    }
    size_t len = 0;
    for (const char *p = raw; *p && len < 39; ++p) {
        unsigned char ch = (unsigned char)*p;
        if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '-') {
            out[len++] = (char)(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch);
        }
    }
    if (len == 0) {
        snprintf(out, 40, "%s", "default");
        return true;
    }
    out[len] = '\0';
    return true;
}

HubFontAdjustmentConfig hub_game_font_adj_get(const char *dir, const char *font_id)
{
    HubFontAdjustmentConfig cfg = hub_font_adj_defaults();
    if (!dir || !*dir)
        return cfg;
    char fid[40];
    sanitize_font_id_token(font_id, fid);
    char path[HUB_PATH_SIZE];
    if (storage_path(path, dir, HUB_FONT_ADJ_SETTING, "")) {
        FILE *fp = fopen(path, "rb");
        if (!fp && storage_path(path, dir, HUB_FONT_ADJ_SETTING, ".bak"))
            fp = fopen(path, "rb");
        if (fp) {
            char line[128];
            bool matched = false;
            while (fgets(line, sizeof(line), fp)) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                *eq = '\0';
                if (strcmp(line, fid) != 0) continue;
                int fs = 100, ls = 100, ln = 100, og = 1;
                if (sscanf(eq + 1, "%d,%d,%d,%d", &fs, &ls, &ln, &og) == 4) {
                    cfg.font_scale_pct = fs;
                    cfg.letter_spacing_pct = ls;
                    cfg.line_spacing_pct = ln;
                    cfg.overflow_guard = (og != 0);
                    hub_font_adj_normalize(&cfg);
                    matched = true;
                    break;
                }
            }
            fclose(fp);
            if (matched)
                return cfg;
        }
    }
    cfg.font_scale_pct = hub_game_font_scale_get(dir);
    hub_font_adj_normalize(&cfg);
    return cfg;
}

bool hub_game_font_adj_set(const char *dir, const char *font_id, const HubFontAdjustmentConfig *cfg)
{
    if (!dir || !*dir || !cfg)
        return false;
    HubFontAdjustmentConfig norm = *cfg;
    hub_font_adj_normalize(&norm);
    char fid[40];
    sanitize_font_id_token(font_id, fid);

    char out[4096];
    size_t pos = 0;
    out[0] = '\0';
    char path[HUB_PATH_SIZE];
    if (storage_path(path, dir, HUB_FONT_ADJ_SETTING, "")) {
        FILE *fp = fopen(path, "rb");
        if (fp) {
            char line[128];
            while (fgets(line, sizeof(line), fp)) {
                char *eq = strchr(line, '=');
                if (!eq) continue;
                size_t klen = (size_t)(eq - line);
                if (klen == strlen(fid) && memcmp(line, fid, klen) == 0)
                    continue;
                size_t llen = strlen(line);
                if (pos + llen + 2 < sizeof(out)) {
                    memcpy(out + pos, line, llen);
                    pos += llen;
                    if (llen > 0 && line[llen - 1] != '\n')
                        out[pos++] = '\n';
                    out[pos] = '\0';
                }
            }
            fclose(fp);
        }
    }
    if (!hub_font_adj_is_default(&norm)) {
        int n = snprintf(out + pos, sizeof(out) - pos, "%s=%d,%d,%d,%d\n",
                         fid, norm.font_scale_pct, norm.letter_spacing_pct,
                         norm.line_spacing_pct, norm.overflow_guard ? 1 : 0);
        if (n > 0 && (size_t)n < sizeof(out) - pos)
            pos += (size_t)n;
    }
    (void)hub_game_font_scale_set(dir, norm.font_scale_pct);
    if (pos == 0) {
        char bak[HUB_PATH_SIZE], tmp[HUB_PATH_SIZE];
        if (!storage_path(path, dir, HUB_FONT_ADJ_SETTING, "") ||
            !storage_path(bak, dir, HUB_FONT_ADJ_SETTING, ".bak") ||
            !storage_path(tmp, dir, HUB_FONT_ADJ_SETTING, ".tmp"))
            return false;
        bool ok = (unlink(path) == 0 || errno == ENOENT);
        if (unlink(bak) != 0 && errno != ENOENT)
            ok = false;
        (void)unlink(tmp);
        return ok;
    }
    return publish(dir, HUB_FONT_ADJ_SETTING, out);
}

static atomic_int active_language = HUB_LANG_EN;

void hub_language_apply(HubLanguage setting, int system_lang)
{
    HubLanguage resolved;
    switch (setting) {
    case HUB_LANG_ZH: resolved = HUB_LANG_ZH; break;
    case HUB_LANG_JA: resolved = HUB_LANG_JA; break;
    case HUB_LANG_EN: resolved = HUB_LANG_EN; break;
    default:
        resolved = system_lang == 2 ? HUB_LANG_ZH
                 : system_lang == 1 ? HUB_LANG_JA
                 : HUB_LANG_EN;
        break;
    }
    atomic_store_explicit(&active_language, (int)resolved, memory_order_relaxed);
}

HubLanguage hub_effective_language(void)
{
    return (HubLanguage)atomic_load_explicit(&active_language, memory_order_relaxed);
}

const char *hub_tr(const char *zh, const char *ja, const char *en)
{
    HubLanguage lang = hub_effective_language();
    return lang == HUB_LANG_ZH ? zh
         : lang == HUB_LANG_JA ? ja
         : en;
}

const char *hub_language_name(HubLanguage language)
{
    switch (language) {
    case HUB_LANG_ZH: return "简体中文";
    case HUB_LANG_JA: return "日本語";
    case HUB_LANG_EN: return "English";
    default: return hub_tr("跟随系统", "システムに従う", "Follow system");
    }
}

static bool parse_settings_language(const char *text, HubLanguage *out)
{
    if (!strcmp(text, "auto")) {
        *out = HUB_LANG_AUTO;
        return true;
    }
    if (!strcmp(text, "zh")) {
        *out = HUB_LANG_ZH;
        return true;
    }
    if (!strcmp(text, "ja")) {
        *out = HUB_LANG_JA;
        return true;
    }
    if (!strcmp(text, "en")) {
        *out = HUB_LANG_EN;
        return true;
    }
    return false;
}

static bool valid_target_fps(int fps)
{
    return fps == 0 || fps == 30 || fps == 60 || fps == 90 || fps == 120 || fps == 144;
}

static bool parse_settings_kv(const char *line, HubSettings *parsed,
                              bool *seen_fps, bool *seen_vsync, bool *seen_shader_cache)
{
    if (!strncmp(line, "target_fps=", 11)) {
        if (*seen_fps)
            return false;
        const char *val = line + 11;
        if (!strcmp(val, "0")) parsed->target_fps = 0;
        else if (!strcmp(val, "30")) parsed->target_fps = 30;
        else if (!strcmp(val, "60")) parsed->target_fps = 60;
        else if (!strcmp(val, "90")) parsed->target_fps = 90;
        else if (!strcmp(val, "120")) parsed->target_fps = 120;
        else if (!strcmp(val, "144")) parsed->target_fps = 144;
        else return false;
        *seen_fps = true;
        return true;
    }
    if (!strncmp(line, "vsync=", 6)) {
        if (*seen_vsync)
            return false;
        const char *val = line + 6;
        if (!strcmp(val, "auto")) parsed->vsync_mode = HUB_VSYNC_AUTO;
        else if (!strcmp(val, "on")) parsed->vsync_mode = HUB_VSYNC_ON;
        else if (!strcmp(val, "off")) parsed->vsync_mode = HUB_VSYNC_OFF;
        else return false;
        *seen_vsync = true;
        return true;
    }
    if (!strncmp(line, "shader_cache=", 13)) {
        if (*seen_shader_cache)
            return false;
        const char *val = line + 13;
        if (!strcmp(val, "0")) parsed->shader_cache_disabled = true;
        else if (!strcmp(val, "1")) parsed->shader_cache_disabled = false;
        else return false;
        *seen_shader_cache = true;
        return true;
    }
    return false;
}

bool hub_settings_load(const char *root, HubSettings *settings)
{
    char path[HUB_PATH_SIZE], header[24], sort[16], line[64];
    *settings = (HubSettings){0};
    if (!storage_path(path, root, "settings", ""))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file && errno == ENOENT && storage_path(path, root, "settings", ".bak"))
        file = fopen(path, "rb");
    if (!file)
        return errno == ENOENT;
    HubSettings parsed = {0};
    bool ok = read_line(file, header, sizeof(header)) && !strcmp(header, "alicehub-settings 1") &&
              read_line(file, sort, sizeof(sort)) && !ferror(file);
    if (ok) {
        if (!strcmp(sort, "engine"))
            parsed.sort = HUB_SORT_ENGINE;
        else if (strcmp(sort, "name"))
            ok = false;
    }
    if (ok) {
        bool seen_fps = false, seen_vsync = false, seen_shader_cache = false;
        int next = fgetc(file);
        if (next != EOF) {
            if (ungetc(next, file) == EOF || !read_line(file, line, sizeof(line))) {
                ok = false;
            } else if (!parse_settings_language(line, &parsed.language) &&
                       !parse_settings_kv(line, &parsed, &seen_fps, &seen_vsync, &seen_shader_cache)) {
                ok = false;
            }
            while (ok) {
                next = fgetc(file);
                if (next == EOF) {
                    if (ferror(file))
                        ok = false;
                    break;
                }
                if (ungetc(next, file) == EOF || !read_line(file, line, sizeof(line)) ||
                    !parse_settings_kv(line, &parsed, &seen_fps, &seen_vsync, &seen_shader_cache))
                    ok = false;
            }
        } else if (ferror(file)) {
            ok = false;
        }
    }
    fclose(file);
    if (!ok)
        return false;
    *settings = parsed;
    return true;
}

bool hub_settings_save(const char *root, const HubSettings *settings)
{
    const char *sort;
    switch (settings->sort) {
    case HUB_SORT_NAME: sort = "name"; break;
    case HUB_SORT_ENGINE: sort = "engine"; break;
    default: return false;
    }
    const char *lang;
    switch (settings->language) {
    case HUB_LANG_AUTO: lang = "auto"; break;
    case HUB_LANG_ZH: lang = "zh"; break;
    case HUB_LANG_JA: lang = "ja"; break;
    case HUB_LANG_EN: lang = "en"; break;
    default: return false;
    }
    if (!valid_target_fps(settings->target_fps))
        return false;
    const char *vsync;
    switch (settings->vsync_mode) {
    case HUB_VSYNC_AUTO: vsync = NULL; break;
    case HUB_VSYNC_ON: vsync = "on"; break;
    case HUB_VSYNC_OFF: vsync = "off"; break;
    default: return false;
    }
    char record[160];
    size_t pos = 0;
    int n = snprintf(record, sizeof(record), "alicehub-settings 1\n%s\n", sort);
    if (n <= 0 || (size_t)n >= sizeof(record))
        return false;
    pos = (size_t)n;
    if (settings->language != HUB_LANG_AUTO || settings->target_fps != 0 || vsync || settings->shader_cache_disabled) {
        n = snprintf(record + pos, sizeof(record) - pos, "%s\n", lang ? lang : "auto");
        if (n <= 0 || pos + (size_t)n >= sizeof(record))
            return false;
        pos += (size_t)n;
    }
    if (settings->target_fps != 0) {
        n = snprintf(record + pos, sizeof(record) - pos, "target_fps=%d\n", settings->target_fps);
        if (n <= 0 || pos + (size_t)n >= sizeof(record))
            return false;
        pos += (size_t)n;
    }
    if (vsync) {
        n = snprintf(record + pos, sizeof(record) - pos, "vsync=%s\n", vsync);
        if (n <= 0 || pos + (size_t)n >= sizeof(record))
            return false;
        pos += (size_t)n;
    }
    if (settings->shader_cache_disabled) {
        n = snprintf(record + pos, sizeof(record) - pos, "shader_cache=0\n");
        if (n <= 0 || pos + (size_t)n >= sizeof(record))
            return false;
        pos += (size_t)n;
    }
    return publish(root, "settings", record);
}

bool hub_shader_cache_dir(const char *root, char path[HUB_PATH_SIZE])
{
#ifdef ALICEHUB_VITA
    (void)root;
    /* libvitaGL caches compiled .gxp shaders under ux0:data/shader_cache/v<N>/{v,f}/. */
    int n = snprintf(path, HUB_PATH_SIZE, "ux0:data/shader_cache");
    return n > 0 && n < HUB_PATH_SIZE;
#else
    if (!root || !*root)
        return false;
    int n = snprintf(path, HUB_PATH_SIZE, "%s/cache/shader_cache", root);
    return n > 0 && n < HUB_PATH_SIZE;
#endif
}

bool hub_handoff_parse(FILE *file, HubHandoff *handoff)
{
    char header[24], engine[16], name[HUB_NAME_SIZE];
    HubHandoff result = {0};
    if (!read_line(file, header, sizeof(header)) || strcmp(header, "alicehub-handoff 1") ||
        !read_line(file, engine, sizeof(engine)) || !read_line(file, name, sizeof(name)) ||
        !read_line(file, result.error, sizeof(result.error)) || fgetc(file) != EOF || ferror(file))
        return false;
    for (HubEngine i = 0; i < HUB_ENGINE_COUNT; ++i) {
        if (!strcmp(engine, hub_engines[i].id) && hub_game_init(&result.game, i, name)) {
            *handoff = result;
            return true;
        }
    }
    return false;
}

static const char *handoff_file(bool returning)
{
    return returning ? "hub.return" : "hub.request";
}

bool hub_handoff_write(const char *root, bool returning, const HubHandoff *handoff)
{
    const HubGame *game = &handoff->game;
    HubGame checked;
    if (!hub_game_init(&checked, game->engine, game->name) || (!returning && *handoff->error))
        return false;
    char error[sizeof(handoff->error)];
    size_t i = 0;
    for (; i + 1 < sizeof(error) && handoff->error[i]; ++i) {
        unsigned char c = handoff->error[i];
        error[i] = c < 32 || c == 127 ? ' ' : c;
    }
    error[i] = '\0';
    char record[HUB_NAME_SIZE + sizeof(error) + 64];
    int n = snprintf(record, sizeof(record), "alicehub-handoff 1\n%s\n%s\n%s\n",
                     hub_engines[game->engine].id, game->name, error);
    return n > 0 && n < (int)sizeof(record) && publish(root, handoff_file(returning), record);
}

bool hub_handoff_take(const char *root, bool returning, HubHandoff *handoff)
{
    char path[HUB_PATH_SIZE];
    if (!storage_path(path, root, handoff_file(returning), ""))
        return false;
    FILE *file = fopen(path, "rb");
    if (!file)
        return false;
    bool ok = hub_handoff_parse(file, handoff) && (returning || !*handoff->error);
    fclose(file);
    return remove(path) == 0 && ok;
}

void hub_handoff_clear(const char *root, bool returning)
{
    char path[HUB_PATH_SIZE];
    if (storage_path(path, root, handoff_file(returning), ""))
        remove(path);
}

static bool ah_contains_icase(const char *hay, const char *needle)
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

static bool ah_has_word_icase(const char *hay, const char *word)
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

const char *ah_match_xsystem35_modifier_game(const char *text)
{
    if (!text || !*text)
        return NULL;
    if (ah_contains_icase(text, "kichiku") || strstr(text, "鬼畜王"))
        return "kichikuou";
    if ((ah_contains_icase(text, "kaeru") || ah_contains_icase(text, "panyo") ||
         strstr(text, "かえるにょ") || strstr(text, "ぱにょ") || strstr(text, "青蛙")) &&
        !ah_contains_icase(text, "alice") && !strstr(text, "アリス") &&
        !strstr(text, "国にょ") && !strstr(text, "蛙国") && !strstr(text, "蛙國"))
        return "kaerunyo";
    if ((ah_contains_icase(text, "escalayer") || ah_contains_icase(text, "doki_sa") ||
         strstr(text, "エスカレイヤー") || strstr(text, "超昂")) &&
        !ah_contains_icase(text, "reboot") && !ah_contains_icase(text, "ixseal") &&
        !strstr(text, "エスカレイヤーR") && !strstr(text, "超昂神") &&
        !strstr(text, "超昂閃") && !strstr(text, "超昂闪") && !strstr(text, "超昂大"))
        return "escalayer";
    if (ah_contains_icase(text, "daiakuji") || ah_contains_icase(text, "daiaku") ||
        strstr(text, "大悪司") || strstr(text, "大恶司"))
        return "daiakuji";
    if (ah_contains_icase(text, "rance5d") || ah_contains_icase(text, "rance_5d") ||
        ah_contains_icase(text, "r5d_") ||
        strstr(text, "兰斯5D") || strstr(text, "兰斯5d") ||
        strstr(text, "ランス5D") || strstr(text, "ランス5d"))
        return "rance5d";
    if (ah_contains_icase(text, "tsumamigui2") || ah_contains_icase(text, "tsumamigui_2") ||
        ah_contains_icase(text, "tsumamigui 2") ||
        strstr(text, "妻みぐい2") || strstr(text, "妻みぐい２") ||
        strstr(text, "妻中蜜2") || strstr(text, "妻中蜜２"))
        return "tsumamigui2";
    if ((ah_contains_icase(text, "tsumamigui") || strstr(text, "妻みぐい") || strstr(text, "妻中蜜")) &&
        !ah_contains_icase(text, "tsumamigui2") && !ah_contains_icase(text, "tsumamigui_2") &&
        !ah_contains_icase(text, "tsumamigui 2") &&
        !ah_contains_icase(text, "tsumamigui3") && !ah_contains_icase(text, "tsumamigui_3") &&
        !ah_contains_icase(text, "tsumamigui 3") &&
        !strstr(text, "妻みぐい2") && !strstr(text, "妻みぐい２") &&
        !strstr(text, "妻みぐい3") && !strstr(text, "妻みぐい３") &&
        !strstr(text, "妻中蜜2") && !strstr(text, "妻中蜜２") &&
        !strstr(text, "妻中蜜3") && !strstr(text, "妻中蜜３"))
        return "tsumamigui";
    if ((ah_contains_icase(text, "rance04") || ah_contains_icase(text, "rance_04") ||
         ah_contains_icase(text, "rance4") || ah_contains_icase(text, "rance_4") ||
         ah_contains_icase(text, "rance 4") || ah_contains_icase(text, "ranceiv") ||
         ah_contains_icase(text, "rance iv") || ah_contains_icase(text, "rance_iv") ||
         strstr(text, "兰斯4") || strstr(text, "兰斯04") ||
         strstr(text, "兰斯IV") || strstr(text, "兰斯iv") || strstr(text, "兰斯Ⅳ") ||
         strstr(text, "ランス4") || strstr(text, "ランス04") ||
         strstr(text, "ランスIV") || strstr(text, "ランスiv") || strstr(text, "ランスⅣ")) &&
        !ah_contains_icase(text, "rance41") && !ah_contains_icase(text, "rance42") &&
        !ah_contains_icase(text, "rance_41") && !ah_contains_icase(text, "rance_42") &&
        !ah_contains_icase(text, "rance 41") && !ah_contains_icase(text, "rance 42") &&
        !strstr(text, "兰斯41") && !strstr(text, "兰斯42") &&
        !strstr(text, "ランス41") && !strstr(text, "ランス42") &&
        !ah_contains_icase(text, "4.1") && !ah_contains_icase(text, "4.2") &&
        !ah_contains_icase(text, "4_1") && !ah_contains_icase(text, "4_2") &&
        !strstr(text, "４．１") && !strstr(text, "４．２") &&
        !ah_contains_icase(text, "opt") && !ah_contains_icase(text, "hint") &&
        !ah_contains_icase(text, "5d"))
        return "rance04";
    if ((ah_contains_icase(text, "tt2sa") || ah_contains_icase(text, "toushin2") ||
         ah_contains_icase(text, "toushin_2") || ah_contains_icase(text, "toushin 2") ||
         ah_contains_icase(text, "toushintoshi2") ||
         strstr(text, "闘神都市2") || strstr(text, "闘神都市２") || ah_contains_icase(text, "闘神都市ii") ||
         strstr(text, "斗神都市2") || strstr(text, "斗神都市２") || ah_contains_icase(text, "斗神都市ii")) &&
        !ah_contains_icase(text, "toushin2sp") && !ah_contains_icase(text, "toushin2_sp") &&
        !ah_contains_icase(text, "toushin2-sp") && !ah_contains_icase(text, "toushin 2 sp") &&
        !ah_contains_icase(text, "2sp") && !ah_contains_icase(text, "toushin2gd") &&
        !ah_contains_icase(text, "toushin2_gd") && !ah_contains_icase(text, "soshite") &&
        !strstr(text, "そして") && !strstr(text, "然后") && !strstr(text, "然後") &&
        !ah_contains_icase(text, "iii"))
        return "toushin2";
    if ((ah_contains_icase(text, "toushinsa") || ah_contains_icase(text, "toushin1") ||
         ah_contains_icase(text, "toushin_1") || ah_contains_icase(text, "toushin 1") ||
         ah_contains_icase(text, "toushintoshi") ||
         strstr(text, "闘神都市") || strstr(text, "斗神都市")) &&
        !ah_contains_icase(text, "toushin2") && !ah_contains_icase(text, "toushin_2") &&
        !ah_contains_icase(text, "toushin 2") && !ah_contains_icase(text, "toushin3") &&
        !ah_contains_icase(text, "toushin_3") && !ah_contains_icase(text, "toushin 3") &&
        !ah_contains_icase(text, "tt2sa") && !ah_contains_icase(text, "soshite") &&
        !ah_contains_icase(text, "hint") &&
        !strstr(text, "2") && !strstr(text, "２") &&
        !strstr(text, "3") && !strstr(text, "３") &&
        !ah_contains_icase(text, "ii") && !ah_contains_icase(text, "iii"))
        return "toushin1";
    if (ah_contains_icase(text, "onlyyourecross") || ah_contains_icase(text, "onlyyou_recross") ||
        ah_contains_icase(text, "recross") || ah_contains_icase(text, "re-cross") ||
        ah_contains_icase(text, "オンリーsa") ||
        strstr(text, "リ・クルス") || strstr(text, "リクルス"))
        return "onlyyourecross";
    if ((ah_contains_icase(text, "pastelchime") || ah_contains_icase(text, "pastel_chime") ||
         ah_contains_icase(text, "pastel chime") || ah_contains_icase(text, "ぱすてるsa") ||
         strstr(text, "ぱすてるチャイム") || strstr(text, "パステルチャイム") ||
         strstr(text, "粉彩铃音") || strstr(text, "帕斯蒂尔的铃音")) &&
        !ah_contains_icase(text, "continue") && !ah_contains_icase(text, "cpp") &&
        !ah_contains_icase(text, "c++") && !strstr(text, "++") &&
        !ah_contains_icase(text, "bind") &&
        !strstr(text, "2") && !strstr(text, "２") &&
        !strstr(text, "3") && !strstr(text, "３"))
        return "pastelchime";
    if ((ah_has_word_icase(text, "dalk") || ah_contains_icase(text, "dalk_sa") ||
         ah_contains_icase(text, "dalk_base") || strstr(text, "ダルク")) &&
        !ah_contains_icase(text, "gaiden") && !ah_contains_icase(text, "hint") &&
        !strstr(text, "外伝") && !strstr(text, "外传") && !strstr(text, "外傳"))
        return "dalk";
    if (ah_contains_icase(text, "oudouyuusha") || ah_contains_icase(text, "oudou_yuusha") ||
        ah_contains_icase(text, "oudou") || ah_contains_icase(text, "王道sa") ||
        strstr(text, "王道勇者"))
        return "oudouyuusha";
    return NULL;
}

const char *ah_resolve_xsystem35_modifier_game(const char *game_dir)
{
    if (!game_dir || !*game_dir)
        return NULL;
    static char marker_buf[64];
    char marker[HUB_PATH_SIZE];
    if ((size_t)snprintf(marker, sizeof(marker), "%s/.alicehub-online-v1", game_dir) < sizeof(marker)) {
        FILE *fp = fopen(marker, "rb");
        if (fp) {
            size_t n = fread(marker_buf, 1, sizeof(marker_buf) - 1, fp);
            fclose(fp);
            marker_buf[n] = '\0';
            marker_buf[strcspn(marker_buf, "\r\n")] = '\0';
            if (marker_buf[0]) {
                const char *matched_marker = ah_match_xsystem35_modifier_game(marker_buf);
                return matched_marker ? matched_marker : marker_buf;
            }
        }
    }
    char trimmed[HUB_PATH_SIZE];
    const char *base_src = game_dir;
    size_t len = strlen(game_dir);
    while (len > 0 && (game_dir[len - 1] == '/' || game_dir[len - 1] == '\\'))
        --len;
    if (len > 0 && game_dir[len] != '\0' && len < sizeof(trimmed)) {
        memcpy(trimmed, game_dir, len);
        trimmed[len] = '\0';
        base_src = trimmed;
    }
    const char *slash = strrchr(base_src, '/');
    const char *backslash = strrchr(base_src, '\\');
    const char *sep = slash;
    if (backslash && (!sep || backslash > sep))
        sep = backslash;
    const char *matched = ah_match_xsystem35_modifier_game(sep ? sep + 1 : base_src);
    if (matched)
        return matched;
    DIR *dir = opendir(game_dir);
    if (!dir)
        return NULL;
    for (struct dirent *ent; (ent = readdir(dir)); ) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, ".."))
            continue;
        matched = ah_match_xsystem35_modifier_game(ent->d_name);
        if (matched)
            break;
    }
    closedir(dir);
    return matched;
}
