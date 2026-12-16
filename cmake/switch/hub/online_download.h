#ifndef ALICEHUB_ONLINE_DOWNLOAD_H
#define ALICEHUB_ONLINE_DOWNLOAD_H

#include "online_manifest.h"

typedef struct {
    bool (*stopping)(void *);
    void (*report)(void *, uint64_t present, uint64_t received);
    void *context;
    char error[160];
    bool rollback_failed;
    bool reuse_connection;
    void *curl_handle;
} OnlineTransfer;

void online_transfer_cleanup(OnlineTransfer *transfer);

bool hub_online_access_enabled(void);
bool hub_online_worker_busy(void);

bool online_fetch_manifest(const char *id, OnlineManifest *, OnlineTransfer *);
bool online_fetch_json(const char *id, const char *key, size_t limit, char **json, OnlineTransfer *);
bool online_fetch_verified_to(const char *id, const OnlineEntry *, const char *path, OnlineTransfer *);
bool online_fetch_file(const char *id, const OnlineEntry *, const char *cache,
                       char path[HUB_PATH_SIZE], OnlineTransfer *);
uint64_t online_cached_bytes(const char *id, const OnlineEntry *, const char *cache);
bool online_verified_file(const char *path, const OnlineEntry *, OnlineTransfer *);

#define ONLINE_LOW_SPEED_THRESHOLD_BPS UINT64_C(16384)
#define ONLINE_LOW_SPEED_RECOVERY_BPS UINT64_C(32768)
#define ONLINE_LOW_SPEED_RECOVERY_MIN_BYTES UINT64_C(131072)
#define ONLINE_LOW_SPEED_RAMP_UP_GRACE_MS UINT64_C(5000)
#define ONLINE_LOW_SPEED_SAMPLE_WINDOW_MS UINT64_C(1000)
#define ONLINE_MAX_STALL_RECONNECTS 64u
#define ONLINE_PROGRESS_RESET_BYTES UINT64_C(524288)
#define ONLINE_STALL_RECONNECT_WAIT_MS 400u

typedef struct {
    unsigned consecutive_unrecovered_stalls;
    bool last_connection_recovered;
    bool connection_enabled;
    bool in_low_speed;
    bool stall_fired_for_connection;
    uint64_t connection_start_ms;
    uint64_t connection_bytes;
    uint64_t window_start_ms;
    uint64_t window_bytes;
    uint64_t low_speed_since_ms;
    uint64_t low_speed_bytes;
    unsigned consecutive_healthy_windows;
    bool pending_recovery;
    uint64_t last_sample_ms;
} OnlineStallDetector;

void online_stall_detector_init(OnlineStallDetector *detector);
void online_stall_detector_start(OnlineStallDetector *detector, uint64_t now_ms, bool enabled);
bool online_stall_detector_sample(OnlineStallDetector *detector, uint64_t bytes_read, uint64_t now_ms);
uint64_t online_stall_detector_window_ms(const OnlineStallDetector *detector);

#endif
