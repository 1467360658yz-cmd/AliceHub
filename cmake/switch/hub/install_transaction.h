#ifndef ALICEHUB_INSTALL_TRANSACTION_H
#define ALICEHUB_INSTALL_TRANSACTION_H

#include "model.h"

typedef struct HubInstallTransaction HubInstallTransaction;
typedef bool (*HubInstallVerify)(const char *stage, void *context);

typedef enum {
    HUB_OVERLAY_ADD,
    HUB_OVERLAY_BACKUP_REPLACE,
    HUB_OVERLAY_REPLACE,
    HUB_OVERLAY_RESTORE,
    HUB_OVERLAY_DELETE,
} HubOverlayOpKind;

typedef struct {
    HubOverlayOpKind kind;
    char *relative;
    bool had_target;
} HubOverlayOp;

/* Call at startup before scanning the library. No transaction may be active. */
bool hub_install_recover(const char *root);
bool hub_install_pending(const char *root, const HubGame *game);

/* Serializes all game-tree replacements in the Hub. The stage starts empty.
 * For an overlay, stage only modified/new files and commit with hub_install_overlay_commit().
 * Do not stage saves: the separate save directory is never touched. */
HubInstallTransaction *hub_install_begin(const char *root, const HubGame *game);
const char *hub_install_stage(const HubInstallTransaction *transaction);
const char *hub_install_work(const HubInstallTransaction *transaction);
bool hub_install_relative_path(const char *path);
/* Creates any missing parent directories, not the file itself. */
bool hub_install_stage_file(HubInstallTransaction *, const char *relative,
                            char path[HUB_PATH_SIZE]);

/* Close all writing handles before verification and do not write afterwards.
 * The callback checks the staged content/boot files for the specific engine. */
bool hub_install_verify(HubInstallTransaction *, HubInstallVerify, void *context);
/* Validates the stage tree and invokes verify(target, context) for an overlay transaction. */
bool hub_install_verify_overlay(HubInstallTransaction *, HubInstallVerify, void *context);
/* Success consumes the transaction; on failure call rollback. */
bool hub_install_commit(HubInstallTransaction *);
/* Same as commit, but never replace a destination that already exists. */
bool hub_install_commit_new(HubInstallTransaction *);
/* Commits a crash-safe per-file overlay plan in place without cloning the base game.
 * Success consumes the transaction; on failure call rollback. */
bool hub_install_overlay_commit(HubInstallTransaction *, const HubOverlayOp *ops, size_t count);
/* Always consumes the transaction. If false, leave recovery to the next run. */
bool hub_install_rollback(HubInstallTransaction *);

#endif
