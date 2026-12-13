#ifndef ALICEHUB_HUB_WIN32_COMPAT_H
#define ALICEHUB_HUB_WIN32_COMPAT_H

#ifdef _WIN32

#include <direct.h>
#include <errno.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif

#undef S_ISLNK
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)

#ifndef X_OK
#define X_OK 0
#endif

#ifndef R_OK
#define R_OK 4
#endif

#ifndef W_OK
#define W_OK 2
#endif

#ifndef F_OK
#define F_OK 0
#endif

int hub_win32_lstat(const char *path, struct stat *st);
int hub_win32_unlink(const char *path);

static inline int hub_win32_mkdir(const char *path, unsigned int mode)
{
    (void)mode;
    return _mkdir(path);
}

static inline int hub_win32_fsync(int fd)
{
    return _commit(fd);
}

static inline struct tm *hub_win32_gmtime_r(const time_t *timep, struct tm *result)
{
    return gmtime_s(result, timep) == 0 ? result : NULL;
}

static inline struct tm *hub_win32_localtime_r(const time_t *timep, struct tm *result)
{
    return localtime_s(result, timep) == 0 ? result : NULL;
}

static inline char *hub_win32_strtok_r(char *str, const char *delim, char **saveptr)
{
    return strtok_s(str, delim, saveptr);
}

int hub_win32_rename(const char *oldpath, const char *newpath);
char *hub_win32_realpath(const char *path, char *resolved);

struct hub_win32_statvfs {
    unsigned long long f_bsize;
    unsigned long long f_frsize;
    unsigned long long f_blocks;
    unsigned long long f_bavail;
};
int hub_win32_statvfs(const char *path, struct hub_win32_statvfs *out);

#define statvfs hub_win32_statvfs

#define lstat(path, st) hub_win32_lstat((path), (st))
#define unlink(path) hub_win32_unlink((path))
#define HUB_WIN32_MKDIR_1(p) _mkdir(p)
#define HUB_WIN32_MKDIR_2(p, m) hub_win32_mkdir((p), (m))
#define HUB_WIN32_MKDIR_PICK(_1, _2, NAME, ...) NAME
#define mkdir(...) HUB_WIN32_MKDIR_PICK(__VA_ARGS__, HUB_WIN32_MKDIR_2, HUB_WIN32_MKDIR_1)(__VA_ARGS__)
#define fsync(fd) hub_win32_fsync((fd))
#define gmtime_r(timep, result) hub_win32_gmtime_r((timep), (result))
#define localtime_r(timep, result) hub_win32_localtime_r((timep), (result))
#define strtok_r(str, delim, saveptr) hub_win32_strtok_r((str), (delim), (saveptr))
#define rename(oldpath, newpath) hub_win32_rename((oldpath), (newpath))
#define realpath(path, resolved) hub_win32_realpath((path), (resolved))

#ifdef __cplusplus
}
#endif

#endif /* _WIN32 */

#endif /* ALICEHUB_HUB_WIN32_COMPAT_H */
