#ifndef ALICEHUB_HUB_MODS_H
#define ALICEHUB_HUB_MODS_H

#include "hub.h"

#include <stdint.h>
#include <time.h>

#define MODS_MAX_MANIFEST (1024 * 1024)

typedef enum { MODS_ARCHIVE, MODS_TRANSLATION, MODS_UNCENSORED } ModsKind;

typedef struct {
    const char *id;
    ModsKind kind;
    const char *markers[12];
} ModsGame;

typedef struct {
    ModsKind kind;
    char id[24], version[96], group[96], name[256], key[HUB_PATH_SIZE], sha256[65];
    uint64_t size;
    bool patch;
    int file_id, base_id;
} ModsRelease;

typedef struct {
    ModsRelease *rows;
    size_t count;
} ModsCatalog;

typedef struct {
    const char *name;
    bool present;
} ModsTopLevelOverride;

const ModsGame *mods_game(const char *directory, HubEngine engine);
const ModsGame *mods_game_virtual(const char *directory, HubEngine engine,
                                  const ModsTopLevelOverride *overrides, size_t count);
bool mods_game_has_uncensored(const ModsGame *game);
bool mods_game_has_catalog(const ModsGame *game, ModsKind kind);
const char *mods_catalog_path(ModsKind kind);
bool mods_catalog_parse(ModsCatalog *, const ModsGame *, const char *json);
bool mods_archive_name(const char *);
bool mods_uncensored_name(const char *);
bool mods_path(char out[HUB_PATH_SIZE], const char *dir, const char *name);

typedef bool (*ModsProgress)(void *, const char *detail, uint64_t done, uint64_t total);
typedef bool (*ModsFetch)(void *, const ModsRelease *, const char *destination);
typedef struct {
    void *data;
    ModsProgress update;
    ModsFetch fetch;
} ModsCallbacks;

typedef struct {
    bool installed;
    int file_id, base_id;
    char version[96];
} ModsInstalled;

bool mods_installed(const char *directory, ModsKind kind, ModsInstalled *);
bool mods_apply(const char *root, const HubGame *, ModsKind kind,
                const ModsRelease *release, const ModsRelease *base,
                const char *local_archive, const ModsCallbacks *, char error[160]);

#define MODS_UID_MAX_LEN 32

typedef enum {
    MODS_UID_OK = 0,
    MODS_UID_INVALID = 1,
    MODS_UID_CONFLICT = 2,
    MODS_UID_IO_ERROR = 3,
} ModsUidResult;

typedef struct {
    char uid[MODS_UID_MAX_LEN + 1];
    char bound_uid[MODS_UID_MAX_LEN + 1];
    bool has_uid;
    bool has_bound;
    bool has_uid_file;
    bool has_bound_file;
    bool is_bound_locally;
    bool is_launch_config_conflict;
    bool is_malformed;
} ModsRance10Uid;

bool mods_rance10_uid_normalize(const char *raw, char out[MODS_UID_MAX_LEN + 1]);
bool mods_rance10_uid_generate(char out[13]);
bool mods_rance10_uid_generate_at(const struct tm *tm_local, const int random_digits[3], char out[13]);
void mods_rance10_uid_read(const char *game_dir, ModsRance10Uid *out);
ModsUidResult mods_rance10_uid_write(const char *game_dir, const char *raw_input, ModsRance10Uid *out);
ModsUidResult mods_rance10_uid_generate_and_write(const char *game_dir, ModsRance10Uid *out);
ModsUidResult mods_rance10_uid_clear_bound(const char *game_dir, ModsRance10Uid *out);
ModsUidResult mods_rance10_uid_clear(const char *game_dir, ModsRance10Uid *out);

#endif
