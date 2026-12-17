#ifndef ALICEHUB_ARCHIVE_OHOS_H
#define ALICEHUB_ARCHIVE_OHOS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Progress callback invoked periodically during extraction.
 * Return non-zero to continue, or 0 to cancel extraction.
 */
typedef int (*ohos_archive_progress_cb)(
    int files_done,
    int64_t bytes_done,
    const char *current_entry,
    void *userdata);

/**
 * Extract a ZIP / 7z / RAR / RAR5 / TAR / ISO archive to dest_dir using libarchive.
 *
 * Security & compatibility features:
 * - Rejects path traversal (".."), absolute paths, Windows drive letters, symlinks,
 *   and special device/FIFO entries.
 * - Safe hardlink handling restricted strictly to already-extracted entries inside dest_dir.
 * - Prefers UTF-8 entry names and decodes legacy Shift-JIS / GBK names safely.
 * - 256 KB heap-allocated write buffer (musl worker-thread stack safe).
 * - Throttled progress reporting and optional cooperative cancellation.
 *
 * Returns >= 0 (number of extracted files) on success, or -1 on error (with UTF-8
 * message written to error_buf if non-NULL and error_buf_size > 0).
 */
int ohos_extract_archive(
    const char *archive_path,
    const char *dest_dir,
    ohos_archive_progress_cb progress_cb,
    void *userdata,
    const volatile int *cancel_flag,
    char *error_buf,
    size_t error_buf_size);

#ifdef __cplusplus
}
#endif

#endif /* ALICEHUB_ARCHIVE_OHOS_H */
