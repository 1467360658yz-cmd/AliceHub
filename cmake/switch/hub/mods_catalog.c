#include "mods.h"
#include "install_transaction.h"
#include "online_manifest.h"
#include "cJSON.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#ifdef ALICEHUB_VITA
#include <psp2/io/stat.h>
#endif

static const ModsGame games[] = {
    {"rance10", MODS_ARCHIVE, {"Rance10.ain"}},
    {"evenicle", MODS_TRANSLATION, {"Evenicle.ain", "EvenicleCG.afa"}},
    {"evenicle2", MODS_TRANSLATION, {"Evenicle2.ain"}},
    {"dohnadohna", MODS_UNCENSORED, {"dohnadohna.ain", "DohnaDohnaCG.afa"}},
    {"haruka", MODS_UNCENSORED, {"超昂閃忍ハルカ.ain", "超昂閃忍ハルカGA.ald",
                                 "超昂闪忍遥.ain", "超昂闪忍遥GA.ald",
                                 "超昂閃忍遥.ain", "ハルカ.ain", "haruka.ain",
                                 "BeatBladesHaruka.ain", "ChoukouSenninHaruka.ain",
                                 "挻峍慚擡僴儖僇.ain", "挻峍慚擡僴儖僇GA.ald"}},
    {"rance01", MODS_UNCENSORED, {"Rance01.ain"}},
    {"rance02", MODS_UNCENSORED, {"Rance02.ain", "ランス０２.ain", "ランス０２GA.ald",
                                 "儔儞僗俷俲.ain", "儔儞僗俷俲GA.ald"}},
    {"rance03", MODS_UNCENSORED, {"Rance03.ain"}},
    {"rance5d", MODS_UNCENSORED, {"R5D_SA.ald"}},
    {"rance06", MODS_UNCENSORED, {"Rance6.ain", "Rance06.ain", "Rance6.chs", "Rance6GA.ald"}},
    {"sengokurance", MODS_ARCHIVE, {"Rance7.ain", "SengokuRance.ain",
                                    "DaiSengoku.ain", "DaiSengokuGA.ald",
                                    "戦国ランス.ain", "戦国ランスGA.ald",
                                    "愴崙儔儞僗.ain", "愴崙儔儞僗GA.ald",
                                    "战国兰斯.ain", "战国兰斯GA.ald"}},
    {"rance08", MODS_UNCENSORED, {"Rance08.ain", "Rance8.ain", "RanceQuest.ain",
                                 "ランス・クエスト.ain", "儔儞僗丒僋僄僗僩.ain"}},
    {"rance09", MODS_UNCENSORED, {"Rance9.ain", "Rance09.ain"}},
};

bool mods_path(char out[HUB_PATH_SIZE], const char *dir, const char *name)
{
    return (size_t)snprintf(out, HUB_PATH_SIZE, "%s/%s", dir, name) < HUB_PATH_SIZE;
}

static bool consider_top_level_name(const char *name, HubEngine engine, const ModsGame **match)
{
    if (!strcasecmp(name, "Rance6After.ain") ||
        !strcasecmp(name, "Rance1.ain") ||
        !strcasecmp(name, "Evenicle2Rance.ain") ||
        !strcasecmp(name, "EvenicleRance.ain") ||
        !strcasecmp(name, "EvenicleAPC.ain") ||
        !strcasecmp(name, "EvenicleGaiden.ain") ||
        !strcasecmp(name, "EvenicleGaiten.ain") ||
        !strcasecmp(name, "ハルカvs.ain") ||
        !strcasecmp(name, "疾風!?忍者大作戦.ain")) {
        *match = NULL;
        return false;
    }
    for (size_t i = 0; i < sizeof(games) / sizeof(*games); ++i)
        for (size_t j = 0; j < sizeof(games[i].markers) / sizeof(*games[i].markers) &&
                           games[i].markers[j]; ++j)
            if (engine == (!strcmp(games[i].id, "rance5d") ? HUB_XSYSTEM35 : HUB_XSYSTEM4) &&
                !strcasecmp(name, games[i].markers[j]) && (!*match || *match > &games[i]))
                *match = &games[i];
    return true;
}

const ModsGame *mods_game_virtual(const char *directory, HubEngine engine,
                                  const ModsTopLevelOverride *overrides, size_t count)
{
    if (engine == HUB_SYSTEM3)
        return NULL;
    DIR *dir = opendir(directory);
    if (!dir)
        return NULL;
    const ModsGame *match = NULL;
    bool excluded = false;
    for (const struct dirent *entry; (entry = readdir(dir));) {
        bool overridden = false;
        for (size_t k = 0; k < count; ++k) {
            if (overrides[k].name && !strcasecmp(entry->d_name, overrides[k].name)) {
                overridden = true;
                break;
            }
        }
        if (overridden)
            continue;
        char path[HUB_PATH_SIZE];
        if (!mods_path(path, directory, entry->d_name))
            continue;
#ifdef ALICEHUB_VITA
        /* VitaSDK newlib struct stat.st_size is 32-bit signed off_t (overflows >= 2 GiB .afa files). */
        SceIoStat io_st;
        if (sceIoGetstat(path, &io_st) < 0 || !SCE_S_ISREG(io_st.st_mode) || io_st.st_size <= 0)
            continue;
#else
        struct stat st;
        if (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0)
            continue;
#endif
        if (!consider_top_level_name(entry->d_name, engine, &match)) {
            excluded = true;
            break;
        }
    }
    closedir(dir);
    if (excluded)
        return NULL;
    for (size_t k = 0; k < count; ++k) {
        if (!overrides[k].name || !overrides[k].present)
            continue;
        if (!consider_top_level_name(overrides[k].name, engine, &match))
            return NULL;
    }
    return match;
}

const ModsGame *mods_game(const char *directory, HubEngine engine)
{
    return mods_game_virtual(directory, engine, NULL, 0);
}

bool mods_game_has_uncensored(const ModsGame *game)
{
    return game && (game->kind == MODS_UNCENSORED ||
                    !strcmp(game->id, "rance10") ||
                    !strcmp(game->id, "sengokurance") ||
                    !strcmp(game->id, "evenicle"));
}

bool mods_game_has_catalog(const ModsGame *game, ModsKind kind)
{
    if (!game)
        return false;
    switch (kind) {
    case MODS_ARCHIVE:
    case MODS_TRANSLATION:
        return game->kind == kind;
    case MODS_UNCENSORED:
        return mods_game_has_uncensored(game);
    }
    return false;
}

const char *mods_catalog_path(ModsKind kind)
{
    switch (kind) {
    case MODS_ARCHIVE: return "mods/index.json";
    case MODS_TRANSLATION: return "cn-patch/index.json";
    case MODS_UNCENSORED: return "uncensored/manifest.json";
    }
    return NULL;
}

static bool suffix(const char *name, const char *ext)
{
    size_t n = strlen(name), m = strlen(ext);
    return n >= m && !strcasecmp(name + n - m, ext);
}

bool mods_archive_name(const char *name)
{
    return name && (suffix(name, ".zip") || suffix(name, ".rar") || suffix(name, ".7z") ||
                    suffix(name, ".tar") || suffix(name, ".tar.gz") || suffix(name, ".tar.xz") ||
                    suffix(name, ".tgz") || suffix(name, ".txz"));
}

bool mods_uncensored_name(const char *name)
{
    return !strcasecmp(name, "AliceHubUncensoredCG.afa") ||
           !strcasecmp(name, "AliceHubUncensoredCG.ald");
}

static bool field(const cJSON *obj, const char *key, char *out, size_t max, const char *fallback)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
    if (!s || !*s) s = fallback;
    if (!s || strlen(s) >= max) return false;
    strcpy(out, s);
    return true;
}

static bool parse_release(ModsRelease *r, const ModsGame *game, const cJSON *row, int ordinal)
{
    const cJSON *size = cJSON_GetObjectItemCaseSensitive(row, "size");
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(row, "fileId");
    const cJSON *patch = cJSON_GetObjectItemCaseSensitive(row, "isPatch");
    const char *prefix = game->kind == MODS_ARCHIVE ? "mods/" :
                         game->kind == MODS_TRANSLATION ? "cn-patch/" : "uncensored/";
    r->kind = game->kind;
    if (strlen(game->id) >= sizeof(r->id)) return false;
    strcpy(r->id, game->id);
    if (!cJSON_IsObject(row) || !field(row, "fileName", r->name, sizeof(r->name), NULL) ||
        !field(row, "key", r->key, sizeof(r->key), NULL) ||
        !field(row, "version", r->version, sizeof(r->version),
               game->kind == MODS_UNCENSORED ? "1.0" : NULL) ||
        !field(row, "group", r->group, sizeof(r->group), "") ||
        !field(row, "sha256", r->sha256, sizeof(r->sha256), NULL) ||
        strlen(r->sha256) != 64 || strspn(r->sha256, "0123456789abcdefABCDEF") != 64 ||
        !hub_install_relative_path(r->key) || strncmp(r->key, prefix, strlen(prefix)) ||
        !hub_install_relative_path(r->name) || strchr(r->name, '/') ||
        !cJSON_IsNumber(size) || !(size->valuedouble > 0 && size->valuedouble <= ONLINE_FILE_LIMIT))
        return false;
    for (char *p = r->sha256; *p; ++p) *p = tolower((unsigned char)*p);
    r->size = (uint64_t)size->valuedouble;
    if ((double)r->size != size->valuedouble) return false;
    if (game->kind == MODS_UNCENSORED) {
        const char *game_id = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(row, "gameId"));
        return game_id && !strcmp(game_id, game->id) && mods_uncensored_name(r->name);
    }
    if (!mods_archive_name(r->name)) return false;
    if (id && (!cJSON_IsNumber(id) || id->valueint <= 0 || id->valuedouble != id->valueint))
        return false;
    r->file_id = id ? id->valueint : 1000 - ordinal;
    r->patch = cJSON_IsBool(patch) ? cJSON_IsTrue(patch) :
               strstr(r->version, "补丁") || strstr(r->name, "补丁");
    return true;
}

bool mods_catalog_parse(ModsCatalog *catalog, const ModsGame *game, const char *json)
{
    if (!json || strlen(json) > MODS_MAX_MANIFEST)
        return false;
    cJSON *root = cJSON_ParseWithOpts(json, NULL, true);
    const cJSON *array = cJSON_GetObjectItemCaseSensitive(root, "releases");
    int count = game->kind == MODS_UNCENSORED ? 1 : cJSON_GetArraySize(array);
    ModsCatalog result = {0};
    if (root && count > 0 && count <= 128 && (game->kind == MODS_UNCENSORED || cJSON_IsArray(array)))
        result.rows = calloc(count, sizeof(*result.rows));
    if (result.rows)
        for (int i = 0; i < count; ++i) {
            ModsRelease release = {0};
            const cJSON *row = game->kind == MODS_UNCENSORED ? root : cJSON_GetArrayItem(array, i);
            if (parse_release(&release, game, row, i))
                result.rows[result.count++] = release;
        }
    cJSON_Delete(root);
    if (!result.count) {
        free(result.rows);
        return false;
    }
    for (size_t i = 0; i < result.count; ++i) {
        ModsRelease *row = &result.rows[i];
        if (!row->patch) continue;
        for (size_t j = i + 1; j < result.count; ++j)
            if (!result.rows[j].patch && !strcmp(row->group, result.rows[j].group)) {
                row->base_id = result.rows[j].file_id;
                break;
            }
    }
    *catalog = result;
    return true;
}

#define R10_UID_FILE "AsraTest.ini"
#define R10_BOUND_FILE "AsraBound.ini"
#define R10_UID_PREFIX "DKuid:"
#define R10_BOUND_PREFIX "bound:"
#define R10_UID_MAX_READ 65536

static bool uid_is_digits(const char *s, size_t len)
{
    if (!s || len == 0 || len > MODS_UID_MAX_LEN)
        return false;
    for (size_t i = 0; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9')
            return false;
    }
    return true;
}

bool mods_rance10_uid_normalize(const char *raw, char out[MODS_UID_MAX_LEN + 1])
{
    if (!raw || !out)
        return false;
    const char *p = raw;
    while (*p && isspace((unsigned char)*p))
        ++p;
    if (!strncasecmp(p, R10_UID_PREFIX, 6)) {
        p += 6;
        while (*p && isspace((unsigned char)*p))
            ++p;
    }
    size_t len = strlen(p);
    while (len > 0 && isspace((unsigned char)p[len - 1]))
        --len;
    if (!uid_is_digits(p, len))
        return false;
    memcpy(out, p, len);
    out[len] = '\0';
    return true;
}

static uint64_t uid_prng_state = 0;

static void uid_random_digits(int digits[3])
{
    unsigned char raw[3];
    bool got = false;
    FILE *ur = fopen("/dev/urandom", "rb");
    if (ur) {
        got = fread(raw, 1, sizeof(raw), ur) == sizeof(raw);
        fclose(ur);
    }
    if (got) {
        for (int i = 0; i < 3; ++i)
            digits[i] = raw[i] % 10;
        return;
    }
    uint64_t x = uid_prng_state;
    if (x == 0) {
        x = (uint64_t)time(NULL) ^ ((uint64_t)clock() << 17) ^ (uint64_t)(uintptr_t)&digits;
        if (x == 0) x = UINT64_C(0x9e3779b97f4a7c15);
    }
    for (int i = 0; i < 3; ++i) {
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        uint64_t v = x * UINT64_C(2685821657736338717);
        digits[i] = (int)(v % 10);
    }
    uid_prng_state = x;
}

bool mods_rance10_uid_generate_at(const struct tm *tm_local, const int random_digits[3], char out[13])
{
    if (!tm_local || !random_digits || !out)
        return false;
    int d0 = random_digits[0] < 0 ? 0 : (random_digits[0] > 9 ? 9 : random_digits[0]);
    int d2 = random_digits[1] < 0 ? 0 : (random_digits[1] > 9 ? 9 : random_digits[1]);
    int d11 = random_digits[2] < 0 ? 0 : (random_digits[2] > 9 ? 9 : random_digits[2]);
    int month = (tm_local->tm_mon + 1) + 10;
    int day = tm_local->tm_mday + 10;
    int hour = tm_local->tm_hour + 10;
    if (month < 11 || month > 22) month = 11;
    if (day < 11 || day > 41) day = 11;
    if (hour < 10 || hour > 33) hour = 10;
    int n = snprintf(out, 13, "%d0%d49%02d%02d%02d%d", d0, d2, month, day, hour, d11);
    return n == 12;
}

bool mods_rance10_uid_generate(char out[13])
{
    if (!out)
        return false;
    time_t now = time(NULL);
    struct tm tm_buf;
#ifdef _WIN32
    if (localtime_s(&tm_buf, &now) != 0)
        return false;
#else
    if (!localtime_r(&now, &tm_buf))
        return false;
#endif
    int digits[3];
    uid_random_digits(digits);
    return mods_rance10_uid_generate_at(&tm_buf, digits, out);
}

static bool uid_is_regular_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool uid_resolve_path(const char *game_dir, const char *canonical, char out[HUB_PATH_SIZE])
{
    if (!game_dir || !*game_dir || !canonical)
        return false;
    if (snprintf(out, HUB_PATH_SIZE, "%s/%s", game_dir, canonical) >= HUB_PATH_SIZE)
        return false;
    if (uid_is_regular_file(out))
        return true;
    DIR *dir = opendir(game_dir);
    if (!dir)
        return true;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (!strcasecmp(ent->d_name, canonical)) {
            char cand[HUB_PATH_SIZE];
            if (snprintf(cand, sizeof(cand), "%s/%s", game_dir, ent->d_name) < (int)sizeof(cand) &&
                uid_is_regular_file(cand)) {
                strcpy(out, cand);
                break;
            }
        }
    }
    closedir(dir);
    return true;
}

static char *uid_read_small_file(const char *path, size_t *out_len)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > R10_UID_MAX_READ)
        return NULL;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return NULL;
    size_t sz = (size_t)st.st_size;
    char *buf = malloc(sz + 1);
    if (!buf) {
        fclose(fp);
        return NULL;
    }
    size_t got = sz > 0 ? fread(buf, 1, sz, fp) : 0;
    fclose(fp);
    buf[got] = '\0';
    if (out_len) *out_len = got;
    return buf;
}

static const char *uid_skip_bom(const char *s, size_t *len)
{
    if (*len >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        *len -= 3;
        return s + 3;
    }
    return s;
}

static bool uid_looks_like_launch_config(const char *text)
{
    const char *p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (!strncasecmp(p, "CodeName", 8)) {
            const char *q = p + 8;
            while (*q == ' ' || *q == '\t')
                ++q;
            if (*q == '=')
                return true;
        }
        while (*p && *p != '\r' && *p != '\n')
            ++p;
        while (*p == '\r' || *p == '\n')
            ++p;
    }
    return false;
}

static void uid_first_line(const char *text, char *line_out, size_t cap)
{
    const char *p = text;
    while (*p && isspace((unsigned char)*p))
        ++p;
    size_t n = 0;
    while (p[n] && p[n] != '\r' && p[n] != '\n')
        ++n;
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t'))
        --n;
    if (n >= cap)
        n = cap - 1;
    memcpy(line_out, p, n);
    line_out[n] = '\0';
}

void mods_rance10_uid_read(const char *game_dir, ModsRance10Uid *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!game_dir || !*game_dir)
        return;
    char uid_path[HUB_PATH_SIZE], bound_path[HUB_PATH_SIZE];
    if (!uid_resolve_path(game_dir, R10_UID_FILE, uid_path) ||
        !uid_resolve_path(game_dir, R10_BOUND_FILE, bound_path))
        return;

    out->has_uid_file = uid_is_regular_file(uid_path);
    out->has_bound_file = uid_is_regular_file(bound_path);

    if (out->has_uid_file) {
        size_t len = 0;
        char *raw = uid_read_small_file(uid_path, &len);
        if (!raw) {
            out->is_malformed = true;
        } else {
            const char *clean = uid_skip_bom(raw, &len);
            char first[128];
            uid_first_line(clean, first, sizeof(first));
            if (!strncmp(first, R10_UID_PREFIX, 6)) {
                const char *cand = first + 6;
                while (*cand == ' ' || *cand == '\t')
                    ++cand;
                size_t clen = strlen(cand);
                while (clen > 0 && (cand[clen - 1] == ' ' || cand[clen - 1] == '\t'))
                    --clen;
                if (uid_is_digits(cand, clen)) {
                    memcpy(out->uid, cand, clen);
                    out->uid[clen] = '\0';
                    out->has_uid = true;
                } else {
                    out->is_malformed = true;
                }
            } else if (uid_looks_like_launch_config(clean)) {
                out->is_launch_config_conflict = true;
            } else {
                out->is_malformed = true;
            }
            free(raw);
        }
    }

    if (out->has_bound_file) {
        size_t len = 0;
        char *raw = uid_read_small_file(bound_path, &len);
        if (raw) {
            const char *clean = uid_skip_bom(raw, &len);
            char first[128];
            uid_first_line(clean, first, sizeof(first));
            if (!strncmp(first, R10_BOUND_PREFIX, 6)) {
                const char *cand = first + 6;
                while (*cand == ' ' || *cand == '\t')
                    ++cand;
                size_t clen = strlen(cand);
                while (clen > 0 && (cand[clen - 1] == ' ' || cand[clen - 1] == '\t'))
                    --clen;
                if (uid_is_digits(cand, clen)) {
                    memcpy(out->bound_uid, cand, clen);
                    out->bound_uid[clen] = '\0';
                    out->has_bound = true;
                }
            }
            free(raw);
        }
    }

    out->is_bound_locally = out->has_uid && out->has_bound && !strcmp(out->uid, out->bound_uid);
}

static bool uid_write_file_atomic(const char *game_dir, const char *dest_path, const char *content)
{
    char tmp_path[HUB_PATH_SIZE];
    if (snprintf(tmp_path, sizeof(tmp_path), "%s/.AsraTest.ini.tmp", game_dir) >= (int)sizeof(tmp_path))
        return false;
    FILE *fp = fopen(tmp_path, "wb");
    if (!fp)
        return false;
    size_t len = strlen(content);
    bool ok = fwrite(content, 1, len, fp) == len && fflush(fp) == 0;
    if (fclose(fp) != 0)
        ok = false;
    if (!ok) {
        remove(tmp_path);
        return false;
    }
    if (rename(tmp_path, dest_path) != 0) {
        remove(dest_path);
        if (rename(tmp_path, dest_path) != 0) {
            remove(tmp_path);
            return false;
        }
    }
    return true;
}

ModsUidResult mods_rance10_uid_write(const char *game_dir, const char *raw_input, ModsRance10Uid *out)
{
    char normalized[MODS_UID_MAX_LEN + 1];
    if (!game_dir || !*game_dir || !mods_rance10_uid_normalize(raw_input, normalized))
        return MODS_UID_INVALID;
    ModsRance10Uid cur;
    mods_rance10_uid_read(game_dir, &cur);
    if (cur.is_launch_config_conflict) {
        if (out) *out = cur;
        return MODS_UID_CONFLICT;
    }
    char uid_path[HUB_PATH_SIZE], bound_path[HUB_PATH_SIZE];
    if (!uid_resolve_path(game_dir, R10_UID_FILE, uid_path) ||
        !uid_resolve_path(game_dir, R10_BOUND_FILE, bound_path))
        return MODS_UID_IO_ERROR;
    char payload[64];
    snprintf(payload, sizeof(payload), "%s%s", R10_UID_PREFIX, normalized);
    if (!uid_write_file_atomic(game_dir, uid_path, payload))
        return MODS_UID_IO_ERROR;
    if (cur.has_bound_file && (!cur.has_bound || strcmp(cur.bound_uid, normalized) != 0))
        remove(bound_path);
    if (out)
        mods_rance10_uid_read(game_dir, out);
    return MODS_UID_OK;
}

ModsUidResult mods_rance10_uid_generate_and_write(const char *game_dir, ModsRance10Uid *out)
{
    char generated[13];
    if (!mods_rance10_uid_generate(generated))
        return MODS_UID_IO_ERROR;
    return mods_rance10_uid_write(game_dir, generated, out);
}

ModsUidResult mods_rance10_uid_clear_bound(const char *game_dir, ModsRance10Uid *out)
{
    if (!game_dir || !*game_dir)
        return MODS_UID_IO_ERROR;
    char bound_path[HUB_PATH_SIZE];
    if (!uid_resolve_path(game_dir, R10_BOUND_FILE, bound_path))
        return MODS_UID_IO_ERROR;
    if (uid_is_regular_file(bound_path) && remove(bound_path) != 0)
        return MODS_UID_IO_ERROR;
    if (out)
        mods_rance10_uid_read(game_dir, out);
    return MODS_UID_OK;
}

ModsUidResult mods_rance10_uid_clear(const char *game_dir, ModsRance10Uid *out)
{
    if (!game_dir || !*game_dir)
        return MODS_UID_IO_ERROR;
    ModsRance10Uid cur;
    mods_rance10_uid_read(game_dir, &cur);
    if (cur.is_launch_config_conflict) {
        if (out) *out = cur;
        return MODS_UID_CONFLICT;
    }
    char uid_path[HUB_PATH_SIZE], bound_path[HUB_PATH_SIZE];
    if (!uid_resolve_path(game_dir, R10_UID_FILE, uid_path) ||
        !uid_resolve_path(game_dir, R10_BOUND_FILE, bound_path))
        return MODS_UID_IO_ERROR;
    if (uid_is_regular_file(uid_path) && remove(uid_path) != 0)
        return MODS_UID_IO_ERROR;
    if (uid_is_regular_file(bound_path) && remove(bound_path) != 0)
        return MODS_UID_IO_ERROR;
    if (out)
        mods_rance10_uid_read(game_dir, out);
    return MODS_UID_OK;
}
