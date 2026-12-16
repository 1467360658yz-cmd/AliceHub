#ifndef ALICEHUB_HUB_SAVE_STORE_H
#define ALICEHUB_HUB_SAVE_STORE_H

#include "model.h"
#include <stdatomic.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_SAVE_MAX_BACKUPS 5
#define HUB_SAVE_QUICKSAVE_DIR ".alicehub_quicksave"
#define HUB_SAVE_BACKUP_NAME_SIZE 48

typedef enum {
    HUB_SAVE_PREPARE, HUB_SAVE_IMPORT, HUB_SAVE_EXPORT, HUB_SAVE_EXPORT_PC,
    HUB_SAVE_BACKUP, HUB_SAVE_RESTORE, HUB_SAVE_SYNC, HUB_SAVE_PULL, HUB_SAVE_PUSH,
    HUB_SAVE_OP_COUNT
} HubSaveOp;

typedef struct {
    unsigned copied, converted, conflicts;
    char error[160];
} HubSaveResult;

bool hub_save_run(const char *root, const HubGame *game, HubSaveOp op,
                  const atomic_bool *cancelled, HubSaveResult *result);
bool hub_save_import_from_dir(const char *root, const HubGame *game, const char *source_dir,
                              const atomic_bool *cancelled, HubSaveResult *result);

/* List available backup folder names sorted newest-first (SaveData-YYYYMMDD-HHMMSS-NNNN).
 * Caller frees *out_names with hub_save_free_backups(*out_names, *out_count). */
bool hub_save_list_backups(const char *root, const HubGame *game,
                           char ***out_names, size_t *out_count);
void hub_save_free_backups(char **names, size_t count);

/* Delete a specific backup directory after strictly validating its SaveData-... basename. */
bool hub_save_delete_backup(const char *root, const HubGame *game,
                            const char *backup_name);

/* Restore a specific backup directory (strictly validated SaveData-... basename),
 * preserving any existing .alicehub_quicksave directory and backing up active saves first. */
bool hub_save_restore_backup(const char *root, const HubGame *game,
                             const char *backup_name,
                             const atomic_bool *cancelled, HubSaveResult *result);

#ifdef __cplusplus
}
#endif

#endif
