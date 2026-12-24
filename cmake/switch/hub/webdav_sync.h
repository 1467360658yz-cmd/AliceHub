#ifndef ALICEHUB_HUB_WEBDAV_SYNC_H
#define ALICEHUB_HUB_WEBDAV_SYNC_H

#include "model.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HUB_WEBDAV_URL_SIZE 512
#define HUB_WEBDAV_USER_SIZE 160
#define HUB_WEBDAV_PASS_SIZE 256
#define HUB_WEBDAV_PATH_SIZE 256
#define HUB_WEBDAV_DOMAIN_SIZE 128
#define HUB_WEBDAV_SSH_KEY_SIZE 8192
#define HUB_WEBDAV_KEY_SIZE 192
#define HUB_WEBDAV_MAX_SELECTED 64
#define HUB_WEBDAV_DEFAULT_REMOTE_PATH "/AliceHub/Saves"

typedef enum {
    HUB_SYNC_WEBDAV = 0,
    HUB_SYNC_SMB = 1,
    HUB_SYNC_SFTP = 2,
    HUB_SYNC_FTP = 3,
    HUB_SYNC_NFS = 4,
} HubSyncProtocol;

typedef struct {
    HubSyncProtocol protocol;
    bool enabled;
    bool auto_sync;
    bool sync_all_games;
    bool tls_insecure;
    char server_url[HUB_WEBDAV_URL_SIZE];
    char username[HUB_WEBDAV_USER_SIZE];
    char password[HUB_WEBDAV_PASS_SIZE];
    char remote_path[HUB_WEBDAV_PATH_SIZE];
    char smb_domain[HUB_WEBDAV_DOMAIN_SIZE];
    char ssh_private_key[HUB_WEBDAV_SSH_KEY_SIZE];
    int64_t last_sync_time;
    size_t selected_count;
    char selected_games[HUB_WEBDAV_MAX_SELECTED][HUB_WEBDAV_KEY_SIZE];
} HubWebDavConfig;

typedef enum {
    HUB_WEBDAV_TWO_WAY = 0,
    HUB_WEBDAV_UPLOAD_ONLY = 1,
} HubWebDavMode;

typedef struct {
    unsigned pulled;
    unsigned pushed;
    unsigned conflicts;
    unsigned skipped;
    char error[160];
} HubWebDavSummary;

typedef struct {
    char name[256];
    char rel_path[512];
    bool is_dir;
    int64_t size;
    char etag[192];
    char last_modified[96];
} HubWebDavEntry;

typedef struct {
    HubWebDavEntry *items;
    size_t count;
    size_t capacity;
} HubWebDavEntryList;

typedef enum {
    HUB_WEBDAV_KEEP_LOCAL = 0,
    HUB_WEBDAV_KEEP_CLOUD = 1,
} HubWebDavConflictResolution;

typedef struct {
    char rel_path[512];
    char conflict_copy[512];
    char local_hash[65];
    char remote_hash[65];
    int64_t local_size;
    int64_t cloud_size;
} HubWebDavConflict;

typedef struct {
    HubWebDavConflict *items;
    size_t count;
    size_t capacity;
} HubWebDavConflictList;

void hub_webdav_config_defaults(HubWebDavConfig *cfg);
bool hub_webdav_config_is_configured(const HubWebDavConfig *cfg);
bool hub_webdav_config_is_active(const HubWebDavConfig *cfg);
bool hub_webdav_config_is_auto_active(const HubWebDavConfig *cfg);
bool hub_webdav_should_sync_game(const HubWebDavConfig *cfg, const char *game_key);
bool hub_webdav_is_game_selected(const HubWebDavConfig *cfg, const char *game_key);
bool hub_webdav_toggle_selected_game(HubWebDavConfig *cfg, const char *game_key);
bool hub_webdav_derive_game_key(const char *save_dir, const char *fallback_name, char out[HUB_WEBDAV_KEY_SIZE]);
const char *hub_sync_protocol_id(HubSyncProtocol proto);
HubSyncProtocol hub_sync_protocol_from_id(const char *id);
HubSyncProtocol hub_sync_protocol_from_url(const char *url);
bool hub_sync_protocol_supported(HubSyncProtocol proto);
bool hub_sync_normalize_url(HubSyncProtocol proto, const char *raw, char out[HUB_WEBDAV_URL_SIZE]);
bool hub_webdav_normalize_url(const char *raw, char out[HUB_WEBDAV_URL_SIZE]);
bool hub_webdav_normalize_remote_path(const char *raw, char out[HUB_WEBDAV_PATH_SIZE]);

bool hub_webdav_config_load(const char *root, HubWebDavConfig *cfg);
bool hub_webdav_config_save(const char *root, const HubWebDavConfig *cfg);
void hub_webdav_config_clear(const char *root);

bool hub_webdav_should_ignore_name(const char *name);
bool hub_webdav_parse_propfind(const char *xml, size_t xml_len,
                               const char *requested_encoded_path,
                               const char *parent_rel_path,
                               HubWebDavEntryList *out);
void hub_webdav_entry_list_free(HubWebDavEntryList *list);

bool hub_webdav_test_connection(const HubWebDavConfig *cfg,
                                const atomic_bool *stop,
                                char error[160]);

bool hub_webdav_sync_dir(const char *root,
                         const HubWebDavConfig *cfg,
                         const char *game_name,
                         const char *local_dir,
                         const HubGame *backup_game,
                         HubWebDavMode mode,
                         const atomic_bool *stop,
                         HubWebDavSummary *summary);

bool hub_webdav_sync_all(const char *root,
                         const HubLibrary *library,
                         const HubWebDavConfig *cfg,
                         HubWebDavMode mode,
                         const atomic_bool *stop,
                         HubWebDavSummary *summary);

void hub_webdav_conflict_list_free(HubWebDavConflictList *list);

bool hub_webdav_list_conflicts(const char *root,
                               const HubWebDavConfig *cfg,
                               const char *game_name,
                               const char *local_dir,
                               HubWebDavConflictList *out);

bool hub_webdav_resolve_conflict(const char *root,
                                 const HubWebDavConfig *cfg,
                                 const char *game_name,
                                 const char *local_dir,
                                 const HubGame *backup_game,
                                 const char *rel_path,
                                 HubWebDavConflictResolution resolution,
                                 const atomic_bool *stop,
                                 char error[160]);

/* Hub screen & background worker hooks */
typedef struct HubApp HubApp;
bool hub_register_webdav(HubApp *app);
bool hub_webdav_worker_busy(void);
void hub_webdav_sync_before_launch(const char *root, const HubGame *game);
void hub_webdav_start_exit_upload(const char *root, const HubGame *game);

#ifdef __cplusplus
}
#endif

#endif /* ALICEHUB_HUB_WEBDAV_SYNC_H */
