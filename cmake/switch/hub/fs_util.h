#ifndef ALICEHUB_FS_UTIL_H
#define ALICEHUB_FS_UTIL_H

#include <stdbool.h>

#ifdef _WIN32
#include "hub_win32_compat.h"
#endif

/* Copy to a new path without removing the source. */
int hub_copy_dir(const char *source, const char *destination);

/* Publish a private staging directory to a new path. If directory rename is
 * unavailable, the destination is copied before the source is discarded. */
int hub_rename_dir(const char *source, const char *destination);

/* Recursively remove a file, symlink, or directory tree without mutating an
 * open directory stream. Returns true if the path is removed or absent. */
bool hub_remove_tree(const char *path);

bool hub_save_recover(const char *destination);
bool hub_save_publish(const char *stage, const char *destination, bool existed, bool *pending);

#endif
