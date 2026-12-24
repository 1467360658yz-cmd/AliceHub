/* Copyright (C) 2026 AliceHub Contributors
 *
 * PlayStation Vita platform layer for AliceHub Hub and bundled engines.
 */

#include "platform.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <netdb.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/system_param.h>
#include <psp2/sysmodule.h>

#ifdef ALICEHUB_HUB_APP
#include "fs_util.h"
#include "hub.h"
#include "model.h"
#include "update_screen.h"
#include <SDL.h>
#include <curl/curl.h>
#if defined(__vita__) || defined(ALICEHUB_VITA_USE_OPENSSL_CA_STORE)
#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#endif
#endif

#ifndef ALICEHUB_GIT_COMMIT
#define ALICEHUB_GIT_COMMIT "unknown"
#endif

#define VITA_HUB_ROOT        "ux0:data/AliceHub"
#define VITA_ASSET_ROOT      "app0:/assets"
#define VITA_SHADER_CACHE    "ux0:data/shader_cache"
#define VITA_CACERT_PATH     "app0:/assets/cacert.pem"

/* VitaSDK pthreads-embedded defaults new pthread stacks to only 32 KiB, which is
 * dangerously small for libcurl/OpenSSL TLS handshakes, libarchive, and audio/CG workers.
 * Override the weak symbol across Hub and all bundled engines to 256 KiB. */
unsigned int _pthread_stack_default_user = 256 * 1024;

#ifdef ALICEHUB_HUB_APP
/* Hub uses native SDL2 VITA_GXM renderer (no vitaGL pool contention):
 * 2 MiB main thread stack and 160 MiB newlib heap for ZIP/7z/artwork/online downloads. */
unsigned int sceUserMainThreadStackSize = 2 * 1024 * 1024;
int _newlib_heap_size_user = 160 * 1024 * 1024;
#endif

static char vita_launch_error[512];
static bool vita_runtime_initialized;

static bool vita_is_dir(const char *path)
{
    struct stat st;
    return path && *path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool vita_mkdir_p(const char *path)
{
    if (!path || !*path)
        return false;
    char buf[HUB_PATH_SIZE];
    int n = snprintf(buf, sizeof(buf), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(buf))
        return false;
    char *p = buf;
    char *colon = strchr(buf, ':');
    if (colon) {
        p = colon + 1;
        if (*p == '/')
            p++;
    } else if (buf[0] == '/') {
        p = buf + 1;
    }
    for (; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buf, 0777) != 0 && errno != EEXIST && !vita_is_dir(buf))
                return false;
            *p = '/';
        }
    }
    if (mkdir(buf, 0777) != 0 && errno != EEXIST && !vita_is_dir(buf))
        return false;
    return vita_is_dir(buf);
}

void hub_vita_init_runtime(void)
{
    if (vita_runtime_initialized)
        return;
    vita_runtime_initialized = true;

    /* Standard Vita homebrew full-speed clocks for smooth VN/3D & archive extraction. */
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    SceAppUtilInitParam init_param;
    SceAppUtilBootParam boot_param;
    memset(&init_param, 0, sizeof(init_param));
    memset(&boot_param, 0, sizeof(boot_param));
    sceAppUtilInit(&init_param, &boot_param);

    SceCommonDialogConfigParam cdlg_param;
    sceCommonDialogConfigParamInit(&cdlg_param);
    sceCommonDialogSetConfigParam(&cdlg_param);

    (void)vita_mkdir_p("ux0:data");
    (void)vita_mkdir_p(VITA_HUB_ROOT);
    (void)vita_mkdir_p(VITA_SHADER_CACHE);
}

bool hub_vita_confirm_is_circle(void)
{
    static bool cached = false;
    static bool circle_confirm = false;
    if (!cached) {
        hub_vita_init_runtime();
        int enter_btn = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
        if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter_btn) == 0)
            circle_confirm = (enter_btn == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE);
        cached = true;
    }
    return circle_confirm;
}

int hub_system_language(void)
{
    static bool cached = false;
    static int lang = 0;
    if (cached)
        return lang;
    hub_vita_init_runtime();
    int sys_lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &sys_lang) == 0) {
        if (sys_lang == SCE_SYSTEM_PARAM_LANG_JAPANESE)
            lang = 1;
        else if (sys_lang == SCE_SYSTEM_PARAM_LANG_CHINESE_S ||
                 sys_lang == SCE_SYSTEM_PARAM_LANG_CHINESE_T)
            lang = 2;
        else
            lang = 0;
    }
    cached = true;
    return lang;
}

DIR *__real_opendir(const char *path);

DIR *__wrap_opendir(const char *path)
{
    DIR *d = __real_opendir(path);
    if (!d && errno == ENOTDIR && path && *path) {
        /* VitaSDK newlib's _open_r(O_DIRECTORY) sets errno=ENOTDIR even when the
         * directory does not exist. Disambiguate with stat() so POSIX callers
         * checking errno == ENOENT behave correctly across Hub and all engines. */
        struct stat st;
        if (stat(path, &st) == 0)
            errno = ENOTDIR;
    }
    return d;
}

/* VitaSDK's libc.a statvfs() omits `return 0;`, returning non-zero f_bavail in r0
 * on success (breaking every POSIX `if (statvfs(...) != 0)` check such as Online
 * Install's free-space probe) and leaks __realpath(). Wrap statvfs() using
 * sceIoDevctl(0x3001) with sceAppMgrGetDevInfo() fallback and return 0 cleanly. */
int __wrap_statvfs(const char *path, struct statvfs *buf)
{
    if (!path || !buf) {
        errno = EFAULT;
        return -1;
    }
    char dev[32];
    const char *colon = strchr(path, ':');
    if (colon && colon > path && (size_t)(colon - path + 1) < sizeof(dev)) {
        size_t len = (size_t)(colon - path + 1);
        memcpy(dev, path, len);
        dev[len] = '\0';
    } else {
        strcpy(dev, "ux0:");
    }
    memset(buf, 0, sizeof(*buf));
    uint64_t unit = 0;
    uint64_t max_bytes = 0;
    uint64_t free_bytes = 0;
    bool ok = false;
    SceIoDevInfo info;
    memset(&info, 0, sizeof(info));
    if (sceIoDevctl(dev, 0x3001, NULL, 0, &info, sizeof(info)) >= 0 &&
        info.cluster_size > 0 && info.max_size >= 0 && info.free_size >= 0) {
        unit = (uint64_t)info.cluster_size;
        max_bytes = (uint64_t)info.max_size;
        free_bytes = (uint64_t)info.free_size;
        ok = true;
    } else {
        uint64_t app_max = 0, app_free = 0;
        if (sceAppMgrGetDevInfo(dev, &app_max, &app_free) >= 0) {
            unit = 4096;
            max_bytes = app_max;
            free_bytes = app_free;
            ok = true;
        }
    }
    if (!ok || unit == 0) {
        errno = EIO;
        return -1;
    }
    buf->f_bsize = (unsigned long)unit;
    buf->f_frsize = (unsigned long)unit;
    buf->f_blocks = (fsblkcnt_t)(max_bytes / unit);
    buf->f_bfree = (fsblkcnt_t)(free_bytes / unit);
    buf->f_bavail = (fsblkcnt_t)(free_bytes / unit);
    buf->f_flag = ST_NOSUID;
    buf->f_namemax = 256;
    return 0;
}

/* VitaSDK's getaddrinfo() delegates to gethostbyname() using unprotected static
 * buffers; serialize it so background update checks / WebDAV never race Online CDN. */
static pthread_mutex_t vita_dns_lock = PTHREAD_MUTEX_INITIALIZER;
int __real_getaddrinfo(const char *node, const char *service,
                       const struct addrinfo *hints, struct addrinfo **res);

int __wrap_getaddrinfo(const char *node, const char *service,
                       const struct addrinfo *hints, struct addrinfo **res)
{
    pthread_mutex_lock(&vita_dns_lock);
    int rc = __real_getaddrinfo(node, service, hints, res);
    pthread_mutex_unlock(&vita_dns_lock);
    return rc;
}

/* VitaSDK's libc.a inet_pton(AF_INET, host, dst) returns -1 instead of POSIX 0
 * whenever sceNetInetPton() fails to parse a hostname (SCE_NET_ERROR_EINVAL).
 * libcurl 8.17's Curl_ssl_peer_init() checks `if (inet_pton(AF_INET, host, ...))`
 * (nonzero), which misclassifies every DNS hostname as an IPv4 literal, disables
 * TLS SNI, and causes Cloudflare/HTTPS servers to reject the handshake with
 * SSL alert 40 (handshake failure). Implement strict POSIX AF_INET parsing here. */
int __real_inet_pton(int af, const char *src, void *dst);

int __wrap_inet_pton(int af, const char *src, void *dst)
{
    if (af == AF_INET) {
        if (!src || !*src)
            return 0;
        unsigned char octets[4];
        const char *p = src;
        for (int part = 0; part < 4; ++part) {
            if (part > 0) {
                if (*p != '.')
                    return 0;
                ++p;
            }
            if (*p < '0' || *p > '9')
                return 0;
            if (*p == '0' && p[1] >= '0' && p[1] <= '9')
                return 0;
            unsigned val = 0;
            while (*p >= '0' && *p <= '9') {
                val = val * 10u + (unsigned)(*p - '0');
                if (val > 255u)
                    return 0;
                ++p;
            }
            octets[part] = (unsigned char)val;
        }
        if (*p != '\0')
            return 0;
        if (dst)
            memcpy(dst, octets, sizeof(octets));
        return 1;
    }
#ifdef AF_INET6
    if (af == AF_INET6) {
        if (!src || !*src)
            return 0;
        int rc = __real_inet_pton(af, src, dst);
        return rc > 0 ? 1 : 0;
    }
#endif
    errno = EAFNOSUPPORT;
    return -1;
}

/* VitaSDK's pthreads-embedded creates 7 SceKernelSema objects per pthread_rwlock_init()
 * (2 mutexes = 2 semas + 1 condvar = 5 semas). OpenSSL 1.1.1 calls CRYPTO_THREAD_lock_new()
 * -> pthread_rwlock_init() for every parsed X509 CA certificate in the 112-cert Mozilla CA
 * bundle (~784+ kernel semaphores per handshake, ~1,700+ if update check overlaps online CDN),
 * exhausting real PS Vita SceThreadmgr's per-process semaphore limit and causing libcurl to fail
 * with CURLE_SSL_CACERT_BADFILE ("error adding trust anchors from certificate blob: 77").
 *
 * Replace pthread_rwlock_* with a zero-kernel-object, zero-heap inline C11 atomic RWLock stored
 * directly inside the 32-bit pthread_rwlock_t slot (sizeof == 4 on ARM Vita):
 *   - VITA_RW_UNINIT (0xFFFFFFFF): matches VitaSDK _PTHREAD_RWLOCK_INITIALIZER ((void *)-1)
 *   - bit 31     (0x80000000): exclusive writer holds lock
 *   - bits 20..30 (0x7FF00000): waiting writer count (prevents writer starvation)
 *   - bits  0..19 (0x000FFFFF): active reader count
 */
#define VITA_RW_UNINIT       0xFFFFFFFFu
#define VITA_RW_WRITE_BIT    0x80000000u
#define VITA_RW_WWAIT_UNIT   0x00100000u
#define VITA_RW_WWAIT_MASK   0x7FF00000u
#define VITA_RW_READERS_MASK 0x000FFFFFu

#ifdef __vita__
_Static_assert(sizeof(pthread_rwlock_t) == sizeof(_Atomic uint32_t),
               "Vita pthread_rwlock_t must be 32-bit");
_Static_assert(_Alignof(pthread_rwlock_t) >= _Alignof(_Atomic uint32_t),
               "Vita pthread_rwlock_t must be 4-byte aligned");
#else
_Static_assert(sizeof(pthread_rwlock_t) >= sizeof(_Atomic uint32_t),
               "pthread_rwlock_t must hold inline 32-bit atomic state");
#endif

static bool vita_rwlock_timespec_expired(const struct timespec *abstime)
{
    struct timespec now;
    if (clock_gettime(CLOCK_REALTIME, &now) != 0)
        return false;
    return now.tv_sec > abstime->tv_sec ||
           (now.tv_sec == abstime->tv_sec && now.tv_nsec >= abstime->tv_nsec);
}

static int vita_rwlock_init_u32(_Atomic uint32_t *st)
{
    if (!st)
        return EINVAL;
    atomic_store_explicit(st, 0u, memory_order_release);
    return 0;
}

static int vita_rwlock_destroy_u32(_Atomic uint32_t *st)
{
    if (!st)
        return EINVAL;
    uint32_t cur = atomic_load_explicit(st, memory_order_acquire);
    if (cur != 0u && cur != VITA_RW_UNINIT)
        return EBUSY;
    atomic_store_explicit(st, 0u, memory_order_release);
    return 0;
}

static int vita_rwlock_tryrdlock_u32(_Atomic uint32_t *st)
{
    if (!st)
        return EINVAL;
    for (;;) {
        uint32_t cur = atomic_load_explicit(st, memory_order_relaxed);
        if (cur == VITA_RW_UNINIT) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, 1u, memory_order_acquire, memory_order_relaxed))
                return 0;
            continue;
        }
        if ((cur & (VITA_RW_WRITE_BIT | VITA_RW_WWAIT_MASK)) != 0u)
            return EBUSY;
        if ((cur & VITA_RW_READERS_MASK) == VITA_RW_READERS_MASK)
            return EAGAIN;
        if (atomic_compare_exchange_weak_explicit(
                st, &cur, cur + 1u, memory_order_acquire, memory_order_relaxed))
            return 0;
    }
}

static int vita_rwlock_rdlock_impl(_Atomic uint32_t *st, const struct timespec *abstime)
{
    if (!st)
        return EINVAL;
    if (abstime && (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1000000000L))
        return EINVAL;
    unsigned spins = 0;
    for (;;) {
        uint32_t cur = atomic_load_explicit(st, memory_order_relaxed);
        if (cur == VITA_RW_UNINIT) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, 1u, memory_order_acquire, memory_order_relaxed))
                return 0;
            continue;
        }
        if ((cur & (VITA_RW_WRITE_BIT | VITA_RW_WWAIT_MASK)) == 0u &&
            (cur & VITA_RW_READERS_MASK) < VITA_RW_READERS_MASK) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, cur + 1u, memory_order_acquire, memory_order_relaxed))
                return 0;
            continue;
        }
        if (abstime && vita_rwlock_timespec_expired(abstime))
            return ETIMEDOUT;
        if (++spins < 16u)
            continue;
        sceKernelDelayThread(100);
    }
}

static int vita_rwlock_trywrlock_u32(_Atomic uint32_t *st)
{
    if (!st)
        return EINVAL;
    for (;;) {
        uint32_t cur = atomic_load_explicit(st, memory_order_relaxed);
        if (cur == VITA_RW_UNINIT) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, VITA_RW_WRITE_BIT,
                    memory_order_acquire, memory_order_relaxed))
                return 0;
            continue;
        }
        if ((cur & (VITA_RW_WRITE_BIT | VITA_RW_READERS_MASK)) != 0u)
            return EBUSY;
        if (atomic_compare_exchange_weak_explicit(
                st, &cur, cur | VITA_RW_WRITE_BIT,
                memory_order_acquire, memory_order_relaxed))
            return 0;
    }
}

static int vita_rwlock_wrlock_impl(_Atomic uint32_t *st, const struct timespec *abstime)
{
    if (!st)
        return EINVAL;
    if (abstime && (abstime->tv_nsec < 0 || abstime->tv_nsec >= 1000000000L))
        return EINVAL;

    uint32_t cur = atomic_load_explicit(st, memory_order_relaxed);
    if (cur == 0u || cur == VITA_RW_UNINIT) {
        if (atomic_compare_exchange_strong_explicit(
                st, &cur, VITA_RW_WRITE_BIT,
                memory_order_acquire, memory_order_relaxed))
            return 0;
    }

    bool registered = false;
    unsigned spins = 0;
    for (;;) {
        cur = atomic_load_explicit(st, memory_order_relaxed);
        if (cur == VITA_RW_UNINIT) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, VITA_RW_WRITE_BIT,
                    memory_order_acquire, memory_order_relaxed))
                return 0;
            continue;
        }
        if ((cur & (VITA_RW_WRITE_BIT | VITA_RW_READERS_MASK)) == 0u) {
            uint32_t base = cur;
            if (registered && (base & VITA_RW_WWAIT_MASK) != 0u)
                base -= VITA_RW_WWAIT_UNIT;
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, base | VITA_RW_WRITE_BIT,
                    memory_order_acquire, memory_order_relaxed))
                return 0;
            continue;
        }
        if (!registered && (cur & VITA_RW_WWAIT_MASK) != VITA_RW_WWAIT_MASK) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, cur + VITA_RW_WWAIT_UNIT,
                    memory_order_relaxed, memory_order_relaxed))
                registered = true;
            continue;
        }
        if (abstime && vita_rwlock_timespec_expired(abstime)) {
            if (registered)
                atomic_fetch_sub_explicit(st, VITA_RW_WWAIT_UNIT, memory_order_relaxed);
            return ETIMEDOUT;
        }
        if (++spins < 16u)
            continue;
        sceKernelDelayThread(100);
    }
}

static int vita_rwlock_unlock_u32(_Atomic uint32_t *st)
{
    if (!st)
        return EINVAL;
    for (;;) {
        uint32_t cur = atomic_load_explicit(st, memory_order_relaxed);
        if (cur == VITA_RW_UNINIT || cur == 0u)
            return EPERM;
        if ((cur & VITA_RW_WRITE_BIT) != 0u) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, cur & ~VITA_RW_WRITE_BIT,
                    memory_order_release, memory_order_relaxed))
                return 0;
            continue;
        }
        if ((cur & VITA_RW_READERS_MASK) > 0u) {
            if (atomic_compare_exchange_weak_explicit(
                    st, &cur, cur - 1u,
                    memory_order_release, memory_order_relaxed))
                return 0;
            continue;
        }
        return EPERM;
    }
}

int __wrap_pthread_rwlock_init(pthread_rwlock_t *lock, const pthread_rwlockattr_t *attr)
{
    (void)attr;
    return vita_rwlock_init_u32((_Atomic uint32_t *)(void *)lock);
}

int __wrap_pthread_rwlock_destroy(pthread_rwlock_t *lock)
{
    return vita_rwlock_destroy_u32((_Atomic uint32_t *)(void *)lock);
}

int __wrap_pthread_rwlock_rdlock(pthread_rwlock_t *lock)
{
    return vita_rwlock_rdlock_impl((_Atomic uint32_t *)(void *)lock, NULL);
}

int __wrap_pthread_rwlock_tryrdlock(pthread_rwlock_t *lock)
{
    return vita_rwlock_tryrdlock_u32((_Atomic uint32_t *)(void *)lock);
}

int __wrap_pthread_rwlock_timedrdlock(pthread_rwlock_t *lock, const struct timespec *abstime)
{
    if (!abstime)
        return EINVAL;
    return vita_rwlock_rdlock_impl((_Atomic uint32_t *)(void *)lock, abstime);
}

int __wrap_pthread_rwlock_wrlock(pthread_rwlock_t *lock)
{
    return vita_rwlock_wrlock_impl((_Atomic uint32_t *)(void *)lock, NULL);
}

int __wrap_pthread_rwlock_trywrlock(pthread_rwlock_t *lock)
{
    return vita_rwlock_trywrlock_u32((_Atomic uint32_t *)(void *)lock);
}

int __wrap_pthread_rwlock_timedwrlock(pthread_rwlock_t *lock, const struct timespec *abstime)
{
    if (!abstime)
        return EINVAL;
    return vita_rwlock_wrlock_impl((_Atomic uint32_t *)(void *)lock, abstime);
}

int __wrap_pthread_rwlock_unlock(pthread_rwlock_t *lock)
{
    return vita_rwlock_unlock_u32((_Atomic uint32_t *)(void *)lock);
}

/* VitaSDK's newlib is built without _WANT_IO_C99_FORMATS (so %zu/%zd/%tu/%ju/%hhu
 * print literal "zu"/"hhu" instead of formatting the integer), while _WANT_IO_LONG_LONG
 * IS enabled and sizeof(size_t)==sizeof(ptrdiff_t)==sizeof(long)==4 on ARM Vita.
 * Rewrite C99 z/t/j/hh length modifiers in _vfprintf_r/_svfprintf_r so all Hub and
 * engine printf/snprintf/fprintf calls format C99 specifiers accurately. */
static bool vita_is_int_conv(char c)
{
    return c == 'd' || c == 'i' || c == 'u' || c == 'o' || c == 'x' || c == 'X';
}

static const char *vita_rewrite_c99_printf_fmt(const char *fmt, char *stack_buf,
                                               size_t stack_cap, char **heap_out)
{
    *heap_out = NULL;
    if (!fmt || !strchr(fmt, '%'))
        return fmt;

    /* Fast check: does fmt actually contain %...{z,t,j,hh}{d,i,u,o,x,X}? */
    bool needs_rewrite = false;
    size_t extra_bytes = 0;
    for (const char *p = fmt; *p; ++p) {
        if (*p != '%')
            continue;
        ++p;
        if (*p == '%')
            continue;
        if (!*p)
            break;
        /* Optional positional index: digits + '$' */
        const char *q = p;
        while (*q >= '0' && *q <= '9')
            ++q;
        if (q > p && *q == '$')
            p = q + 1;
        /* Flags */
        while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0' || *p == '\'')
            ++p;
        /* Width */
        if (*p == '*') {
            ++p;
            q = p;
            while (*q >= '0' && *q <= '9')
                ++q;
            if (q > p && *q == '$')
                p = q + 1;
        } else {
            while (*p >= '0' && *p <= '9')
                ++p;
        }
        /* Precision */
        if (*p == '.') {
            ++p;
            if (*p == '*') {
                ++p;
                q = p;
                while (*q >= '0' && *q <= '9')
                    ++q;
                if (q > p && *q == '$')
                    p = q + 1;
            } else {
                while (*p >= '0' && *p <= '9')
                    ++p;
            }
        }
        if ((*p == 'z' || *p == 't' || *p == 'j') && vita_is_int_conv(p[1])) {
            needs_rewrite = true;
            if (*p == 'j')
                extra_bytes++;
            ++p; /* skip conv char */
        } else if (p[0] == 'h' && p[1] == 'h' && vita_is_int_conv(p[2])) {
            needs_rewrite = true;
            p += 2; /* skip second 'h' and conv char */
        } else if (!*p) {
            break;
        }
    }
    if (!needs_rewrite)
        return fmt;

    size_t out_cap = strlen(fmt) + extra_bytes + 1;
    char *dst = stack_buf;
    if (out_cap > stack_cap) {
        dst = (char *)malloc(out_cap);
        if (!dst)
            return fmt;
        *heap_out = dst;
    }

    char *w = dst;
    for (const char *p = fmt; *p; ) {
        if (*p != '%') {
            *w++ = *p++;
            continue;
        }
        const char *start = p++;
        if (*p == '%') {
            *w++ = '%';
            *w++ = *p++;
            continue;
        }
        const char *q = p;
        while (*q >= '0' && *q <= '9')
            ++q;
        if (q > p && *q == '$')
            p = q + 1;
        while (*p == '-' || *p == '+' || *p == ' ' || *p == '#' || *p == '0' || *p == '\'')
            ++p;
        if (*p == '*') {
            ++p;
            q = p;
            while (*q >= '0' && *q <= '9')
                ++q;
            if (q > p && *q == '$')
                p = q + 1;
        } else {
            while (*p >= '0' && *p <= '9')
                ++p;
        }
        if (*p == '.') {
            ++p;
            if (*p == '*') {
                ++p;
                q = p;
                while (*q >= '0' && *q <= '9')
                    ++q;
                if (q > p && *q == '$')
                    p = q + 1;
            } else {
                while (*p >= '0' && *p <= '9')
                    ++p;
            }
        }
        size_t prefix_len = (size_t)(p - start);
        memcpy(w, start, prefix_len);
        w += prefix_len;
        if ((*p == 'z' || *p == 't') && vita_is_int_conv(p[1])) {
            *w++ = 'l';
            *w++ = p[1];
            p += 2;
        } else if (*p == 'j' && vita_is_int_conv(p[1])) {
            *w++ = 'l';
            *w++ = 'l';
            *w++ = p[1];
            p += 2;
        } else if (p[0] == 'h' && p[1] == 'h' && vita_is_int_conv(p[2])) {
            /* C variadic default promotion promotes char/unsigned char to int */
            *w++ = p[2];
            p += 3;
        } else if (*p) {
            *w++ = *p++;
        }
    }
    *w = '\0';
    return dst;
}

int __real__vfprintf_r(struct _reent *ptr, FILE *fp, const char *fmt, va_list ap);
int __real__svfprintf_r(struct _reent *ptr, FILE *fp, const char *fmt, va_list ap);

int __wrap__vfprintf_r(struct _reent *ptr, FILE *fp, const char *fmt, va_list ap)
{
    char stack_buf[512];
    char *heap_buf = NULL;
    const char *eff = vita_rewrite_c99_printf_fmt(fmt, stack_buf, sizeof(stack_buf), &heap_buf);
    int rc = __real__vfprintf_r(ptr, fp, eff, ap);
    free(heap_buf);
    return rc;
}

int __wrap__svfprintf_r(struct _reent *ptr, FILE *fp, const char *fmt, va_list ap)
{
    char stack_buf[512];
    char *heap_buf = NULL;
    const char *eff = vita_rewrite_c99_printf_fmt(fmt, stack_buf, sizeof(stack_buf), &heap_buf);
    int rc = __real__svfprintf_r(ptr, fp, eff, ap);
    free(heap_buf);
    return rc;
}

const char *hub_vita_get_launch_error(void)
{
    return vita_launch_error;
}

void hub_vita_clear_launch_error(void)
{
    vita_launch_error[0] = '\0';
}

const char *hub_root(void)
{
    return VITA_HUB_ROOT;
}

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    if (!out || !rel)
        return false;
    if (!strncmp(rel, "romfs:/", 7))
        rel += 7;
    if (!strncmp(rel, "app0:/assets/", 13))
        rel += 13;
    while (*rel == '/')
        ++rel;
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", VITA_ASSET_ROOT, rel);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

void alicehub_switch_set_launch_error(const char *message)
{
    if (!message || !*message) {
        snprintf(vita_launch_error, sizeof(vita_launch_error), "Engine startup failed");
        return;
    }
    size_t len = strcspn(message, "\r\n");
    if (len > 0)
        snprintf(vita_launch_error, sizeof(vita_launch_error), "%.*s", (int)len, message);
    else
        snprintf(vita_launch_error, sizeof(vita_launch_error), "Engine startup failed");
}

void hub_report_launch_error(const char *message)
{
    alicehub_switch_set_launch_error(message);
}

uint64_t hub_monotonic_ns(void)
{
    return (uint64_t)sceKernelGetProcessTimeWide() * 1000ULL;
}

static atomic_int vita_exit_lock_count = 0;
static atomic_uint_fast64_t vita_last_power_tick_ns = 0;

bool hub_vita_exit_locked(void)
{
    return atomic_load_explicit(&vita_exit_lock_count, memory_order_relaxed) > 0;
}

void hub_vita_keep_awake(void)
{
    uint64_t now = hub_monotonic_ns();
    uint64_t prev = atomic_load_explicit(&vita_last_power_tick_ns, memory_order_relaxed);
    if (prev != 0 && now >= prev && (now - prev) < 10000000000ULL)
        return;
    if (atomic_compare_exchange_strong_explicit(
            &vita_last_power_tick_ns, &prev, now ? now : 1ULL,
            memory_order_relaxed, memory_order_relaxed)) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    }
}

#ifdef ALICEHUB_HUB_APP

extern SDL_Renderer *hub_app_get_renderer(HubApp *app);
extern void hub_app_present_current_frame(HubApp *app);

static atomic_bool vita_quit_flag = false;

void hub_platform_install_signals(void)
{
    hub_vita_init_runtime();
    atomic_store(&vita_quit_flag, false);
}

bool hub_platform_quit_requested(void)
{
    return atomic_load(&vita_quit_flag);
}

const char *hub_browse_root(void)
{
    return "ux0:/";
}

bool hub_is_absolute_browse_path(const char *path)
{
    if (!path)
        return false;
    return strncmp(path, "ux0:/", 5) == 0 ||
           strncmp(path, "uma0:/", 6) == 0 ||
           strncmp(path, "imc0:/", 6) == 0 ||
           strncmp(path, "app0:/", 6) == 0;
}

bool hub_engine_path(char out[HUB_PATH_SIZE], HubEngine engine)
{
    if (!out || (unsigned)engine >= HUB_ENGINE_COUNT)
        return false;
    const char *self_name = NULL;
    switch (engine) {
    case HUB_SYSTEM3:   self_name = "app0:/system3.self"; break;
    case HUB_XSYSTEM35: self_name = "app0:/xsystem35.self"; break;
    case HUB_XSYSTEM4:  self_name = "app0:/xsystem4.self"; break;
    default: return false;
    }
    int n = snprintf(out, HUB_PATH_SIZE, "%s", self_name);
    return n >= 0 && (size_t)n < HUB_PATH_SIZE;
}

const char *hub_platform_badge(void)
{
    return "PS VITA HUB";
}

const char *hub_platform_name(void)
{
    return "PlayStation Vita";
}

const char *hub_storage_label(void)
{
    return hub_tr("记忆棒 (ux0)", "メモリーカード (ux0)", "Memory Card (ux0)");
}

/* =========================================================================
 * PS Vita Networking (sceNet + sceNetCtl)
 * ========================================================================= */

static pthread_mutex_t vita_net_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned vita_net_users = 0;
static void *vita_net_mem = NULL;
static bool vita_net_ready = false;

bool hub_socket_acquire(void)
{
    pthread_mutex_lock(&vita_net_lock);
    if (!vita_net_ready) {
        if (sceSysmoduleIsLoaded(SCE_SYSMODULE_NET) != SCE_SYSMODULE_LOADED)
            sceSysmoduleLoadModule(SCE_SYSMODULE_NET);

        bool net_ok = (sceNetShowNetstat() != (int)SCE_NET_ERROR_ENOTINIT);
        if (!net_ok) {
            SceNetInitParam param;
            param.size = 2 * 1024 * 1024;
            vita_net_mem = malloc((size_t)param.size);
            if (vita_net_mem) {
                param.memory = vita_net_mem;
                param.flags = 0;
                int rc = sceNetInit(&param);
                if (rc >= 0) {
                    net_ok = true;
                } else {
                    free(vita_net_mem);
                    vita_net_mem = NULL;
                    /* 0x80410110 = SCE_NET_ERROR_EBUSY (already initialized) */
                    if ((unsigned)rc == (unsigned)SCE_NET_ERROR_EBUSY)
                        net_ok = true;
                }
            }
        }
        if (net_ok) {
            int ctl_rc = sceNetCtlInit();
            if (ctl_rc >= 0 || (unsigned)ctl_rc == 0x80412102u)
                vita_net_ready = true;
        }
    }
    bool ok = vita_net_ready;
    if (ok)
        vita_net_users++;
    pthread_mutex_unlock(&vita_net_lock);
    return ok;
}

void hub_socket_release(void)
{
    pthread_mutex_lock(&vita_net_lock);
    if (vita_net_users > 0)
        vita_net_users--;
    /* Keep sceNet initialized for process lifetime to avoid Vita driver teardown glitches. */
    pthread_mutex_unlock(&vita_net_lock);
}

static pthread_mutex_t vita_ca_lock = PTHREAD_MUTEX_INITIALIZER;
#ifdef ALICEHUB_VITA_EMBEDDED_CACERT
extern const unsigned char hub_vita_cacert_pem[];
extern const size_t hub_vita_cacert_pem_len;
#endif

static unsigned char *vita_ca_pem_buf = NULL;
static size_t vita_ca_pem_len = 0;
static bool vita_ca_pem_loaded = false;

static bool vita_read_ca_file_sceio(const char *path)
{
    SceIoStat st;
    if (sceIoGetstat(path, &st) < 0 || st.st_size <= 0 || st.st_size > 4 * 1024 * 1024)
        return false;
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    size_t want = (size_t)st.st_size;
    unsigned char *buf = (unsigned char *)malloc(want);
    if (!buf) {
        sceIoClose(fd);
        return false;
    }
    size_t got = 0;
    while (got < want) {
        int n = sceIoRead(fd, buf + got, (SceSize)(want - got));
        if (n <= 0)
            break;
        got += (size_t)n;
    }
    sceIoClose(fd);
    if (got == want) {
        vita_ca_pem_buf = buf;
        vita_ca_pem_len = want;
        return true;
    }
    free(buf);
    return false;
}

static void vita_load_ca_bundle_once(void)
{
    if (vita_ca_pem_loaded)
        return;
    vita_ca_pem_loaded = true;
    static const char *const ca_paths[] = {
        "app0:assets/cacert.pem",
        VITA_CACERT_PATH,
    };
    for (size_t i = 0; i < sizeof(ca_paths) / sizeof(ca_paths[0]); ++i) {
        if (vita_read_ca_file_sceio(ca_paths[i]))
            return;
    }
}

#if defined(__vita__) || defined(ALICEHUB_VITA_USE_OPENSSL_CA_STORE)
static X509_STORE *vita_ca_x509_store = NULL;
static bool vita_ca_store_built = false;

/* Parse the embedded Mozilla CA bundle ONCE into a shared process-wide X509_STORE
 * and attach it to each TLS handshake via CURLOPT_SSL_CTX_FUNCTION (X509_STORE_up_ref).
 * Eliminates repeated 112-cert PEM parsing on PS Vita's 444 MHz ARM CPU and keeps
 * memory/lock usage constant regardless of concurrent curl handles. */
static X509_STORE *vita_get_ca_store(void)
{
    pthread_mutex_lock(&vita_ca_lock);
    if (!vita_ca_store_built) {
        vita_ca_store_built = true;
        const unsigned char *pem = NULL;
        size_t pem_len = 0;
#ifdef ALICEHUB_VITA_EMBEDDED_CACERT
        if (hub_vita_cacert_pem_len > 0) {
            pem = hub_vita_cacert_pem;
            pem_len = hub_vita_cacert_pem_len;
        }
#endif
        if (!pem || pem_len == 0) {
            vita_load_ca_bundle_once();
            pem = vita_ca_pem_buf;
            pem_len = vita_ca_pem_len;
        }
        if (pem && pem_len > 0 && pem_len <= (size_t)INT_MAX) {
            BIO *bio = BIO_new_mem_buf((const void *)pem, (int)pem_len);
            if (bio) {
                STACK_OF(X509_INFO) *inf = PEM_X509_INFO_read_bio(bio, NULL, NULL, NULL);
                BIO_free(bio);
                if (inf) {
                    X509_STORE *store = X509_STORE_new();
                    if (store) {
                        int added = 0;
                        int n = sk_X509_INFO_num(inf);
                        for (int i = 0; i < n; ++i) {
                            X509_INFO *it = sk_X509_INFO_value(inf, i);
                            if (it && it->x509 && X509_STORE_add_cert(store, it->x509) == 1)
                                added++;
                        }
                        if (added > 0) {
                            X509_STORE_set_flags(store, X509_V_FLAG_TRUSTED_FIRST | X509_V_FLAG_PARTIAL_CHAIN);
                            vita_ca_x509_store = store;
                        } else {
                            X509_STORE_free(store);
                        }
                    }
                    sk_X509_INFO_pop_free(inf, X509_INFO_free);
                }
            }
        }
    }
    X509_STORE *ret = vita_ca_x509_store;
    pthread_mutex_unlock(&vita_ca_lock);
    return ret;
}

static CURLcode vita_ssl_ctx_cb(CURL *curl, void *ssl_ctx, void *userptr)
{
    (void)curl;
    X509_STORE *store = (X509_STORE *)userptr;
    if (!ssl_ctx || !store)
        return CURLE_SSL_CACERT_BADFILE;
    if (!X509_STORE_up_ref(store))
        return CURLE_OUT_OF_MEMORY;
    SSL_CTX_set_cert_store((SSL_CTX *)ssl_ctx, store);
    return CURLE_OK;
}
#endif

void hub_curl_apply_ca(void *curl_handle)
{
    if (!curl_handle)
        return;
    CURL *curl = (CURL *)curl_handle;
    /* PS Vita SceNet is IPv4-only; avoid wasting time on IPv6 resolution attempts. */
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
#if defined(__vita__) || defined(ALICEHUB_VITA_USE_OPENSSL_CA_STORE)
    X509_STORE *store = vita_get_ca_store();
    if (store) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
        curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
#if LIBCURL_VERSION_NUM >= 0x074d00
        curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, NULL);
#endif
#if LIBCURL_VERSION_NUM >= 0x075700
        curl_easy_setopt(curl, CURLOPT_CA_CACHE_TIMEOUT, 0L);
#endif
        if (curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, vita_ssl_ctx_cb) == CURLE_OK &&
            curl_easy_setopt(curl, CURLOPT_SSL_CTX_DATA, store) == CURLE_OK)
            return;
    }
#endif
#if LIBCURL_VERSION_NUM >= 0x074d00
    /* CURLOPT_CAINFO_BLOB is a C enum in curl/curl.h (never a preprocessor macro),
     * so guard by LIBCURL_VERSION_NUM >= 7.77.0. Passing the Mozilla CA bundle in memory
     * completely avoids OpenSSL/newlib app0: path resolution failures (CURLE_SSL_CACERT_BADFILE). */
#ifdef ALICEHUB_VITA_EMBEDDED_CACERT
    if (hub_vita_cacert_pem_len > 0) {
        struct curl_blob blob = {
            .data = (void *)hub_vita_cacert_pem,
            .len = hub_vita_cacert_pem_len,
            .flags = CURL_BLOB_NOCOPY,
        };
        curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
        curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
        if (curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob) == CURLE_OK)
            return;
    }
#endif
    pthread_mutex_lock(&vita_ca_lock);
    vita_load_ca_bundle_once();
    unsigned char *pem_buf = vita_ca_pem_buf;
    size_t pem_len = vita_ca_pem_len;
    pthread_mutex_unlock(&vita_ca_lock);
    if (pem_buf && pem_len > 0) {
        struct curl_blob blob = {
            .data = pem_buf,
            .len = pem_len,
            .flags = CURL_BLOB_NOCOPY,
        };
        curl_easy_setopt(curl, CURLOPT_CAINFO, NULL);
        curl_easy_setopt(curl, CURLOPT_CAPATH, NULL);
        if (curl_easy_setopt(curl, CURLOPT_CAINFO_BLOB, &blob) == CURLE_OK)
            return;
    }
#endif
    static const char *const fallback_paths[] = {
        "app0:assets/cacert.pem",
        VITA_CACERT_PATH,
    };
    for (size_t i = 0; i < sizeof(fallback_paths) / sizeof(fallback_paths[0]); ++i) {
        SceIoStat st;
        if (sceIoGetstat(fallback_paths[i], &st) >= 0) {
            curl_easy_setopt(curl, CURLOPT_CAINFO, fallback_paths[i]);
            return;
        }
    }
}

/* =========================================================================
 * Portable FIPS 180-4 SHA-256
 * ========================================================================= */

static const uint32_t vita_sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t vita_rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static void vita_sha256_block(HubSha256 *ctx, const uint8_t blk[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((uint32_t)blk[i * 4 + 0] << 24) |
               ((uint32_t)blk[i * 4 + 1] << 16) |
               ((uint32_t)blk[i * 4 + 2] << 8)  |
               ((uint32_t)blk[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = vita_rotr32(w[i - 15], 7) ^ vita_rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = vita_rotr32(w[i - 2], 17) ^ vita_rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = vita_rotr32(e, 6) ^ vita_rotr32(e, 11) ^ vita_rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + vita_sha256_k[i] + w[i];
        uint32_t S0 = vita_rotr32(a, 2) ^ vita_rotr32(a, 13) ^ vita_rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

void hub_sha256_init(HubSha256 *ctx)
{
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->count = 0;
}

void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->count += (uint64_t)len;
    if (idx > 0) {
        size_t take = 64u - idx;
        if (take > len)
            take = len;
        memcpy(ctx->buf + idx, p, take);
        p += take;
        len -= take;
        if (idx + take == 64u)
            vita_sha256_block(ctx, ctx->buf);
    }
    while (len >= 64u) {
        vita_sha256_block(ctx, p);
        p += 64u;
        len -= 64u;
    }
    if (len > 0)
        memcpy(ctx->buf, p, len);
}

void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32])
{
    uint64_t bits = ctx->count * 8u;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->buf[idx++] = 0x80u;
    if (idx > 56u) {
        memset(ctx->buf + idx, 0, 64u - idx);
        vita_sha256_block(ctx, ctx->buf);
        idx = 0;
    }
    memset(ctx->buf + idx, 0, 56u - idx);
    for (int i = 0; i < 8; ++i)
        ctx->buf[56 + i] = (uint8_t)(bits >> (56 - i * 8));
    vita_sha256_block(ctx, ctx->buf);
    for (int i = 0; i < 8; ++i) {
        hash[i * 4 + 0] = (uint8_t)(ctx->state[i] >> 24);
        hash[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        hash[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        hash[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

/* =========================================================================
 * System URL, Language, Lifecycle
 * ========================================================================= */

bool hub_open_url(const char *url)
{
    if (!url || !*url)
        return false;
    char uri[1024];
    int n = snprintf(uri, sizeof(uri), "webmodal: %s", url);
    if (n < 0 || (size_t)n >= sizeof(uri))
        return false;
    return sceAppMgrLaunchAppByUri(0x20000, uri) >= 0;
}

bool hub_set_clipboard_text(const char *text)
{
    (void)text;
    return false;
}

void hub_exit_lock(void)
{
    atomic_fetch_add_explicit(&vita_exit_lock_count, 1, memory_order_relaxed);
    hub_vita_keep_awake();
}

void hub_exit_unlock(void)
{
    int prev = atomic_fetch_sub_explicit(&vita_exit_lock_count, 1, memory_order_relaxed);
    if (prev <= 0)
        atomic_store_explicit(&vita_exit_lock_count, 0, memory_order_relaxed);
}

static pthread_mutex_t vita_lifecycle_mutex = PTHREAD_MUTEX_INITIALIZER;
static HubLifecycleNode *vita_lifecycle_head = NULL;

void hub_lifecycle_register(HubLifecycleNode *node, HubLifecycleCallback cb, void *userdata)
{
    if (!node || !cb)
        return;
    pthread_mutex_lock(&vita_lifecycle_mutex);
    if (!node->registered) {
        node->callback = cb;
        node->userdata = userdata;
        node->next = vita_lifecycle_head;
        vita_lifecycle_head = node;
        node->registered = true;
    }
    pthread_mutex_unlock(&vita_lifecycle_mutex);
}

void hub_lifecycle_unregister(HubLifecycleNode *node)
{
    if (!node)
        return;
    pthread_mutex_lock(&vita_lifecycle_mutex);
    if (node->registered) {
        for (HubLifecycleNode **cur = &vita_lifecycle_head; *cur; cur = &(*cur)->next) {
            if (*cur == node) {
                *cur = node->next;
                break;
            }
        }
        node->next = NULL;
        node->registered = false;
    }
    pthread_mutex_unlock(&vita_lifecycle_mutex);
}

void hub_lifecycle_notify_exit(void)
{
    for (;;) {
        HubLifecycleCallback cb = NULL;
        void *userdata = NULL;
        pthread_mutex_lock(&vita_lifecycle_mutex);
        HubLifecycleNode *node = vita_lifecycle_head;
        if (node) {
            vita_lifecycle_head = node->next;
            node->next = NULL;
            node->registered = false;
            cb = node->callback;
            userdata = node->userdata;
        }
        pthread_mutex_unlock(&vita_lifecycle_mutex);
        if (!node)
            break;
        if (cb)
            cb(true, userdata);
    }
}

/* =========================================================================
 * Native PS Vita SceImeDialog (UTF-8 <-> UTF-16LE)
 * ========================================================================= */

static size_t utf8_to_utf16(const char *src, uint16_t *dst, size_t max_units)
{
    if (!src || !dst || max_units == 0)
        return 0;
    size_t out = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p && out + 1 < max_units) {
        uint32_t cp = 0;
        if (*p < 0x80u) {
            cp = *p++;
        } else if ((*p & 0xe0u) == 0xc0u && p[1]) {
            cp = ((uint32_t)(p[0] & 0x1fu) << 6) | (uint32_t)(p[1] & 0x3fu);
            p += 2;
        } else if ((*p & 0xf0u) == 0xe0u && p[1] && p[2]) {
            cp = ((uint32_t)(p[0] & 0x0fu) << 12) |
                 ((uint32_t)(p[1] & 0x3fu) << 6) |
                 (uint32_t)(p[2] & 0x3fu);
            p += 3;
        } else if ((*p & 0xf8u) == 0xf0u && p[1] && p[2] && p[3]) {
            cp = ((uint32_t)(p[0] & 0x07u) << 18) |
                 ((uint32_t)(p[1] & 0x3fu) << 12) |
                 ((uint32_t)(p[2] & 0x3fu) << 6) |
                 (uint32_t)(p[3] & 0x3fu);
            p += 4;
        } else {
            p++;
            continue;
        }
        if (cp <= 0xffffu) {
            dst[out++] = (uint16_t)cp;
        } else if (out + 2 < max_units) {
            cp -= 0x10000u;
            dst[out++] = (uint16_t)(0xd800u + (cp >> 10));
            dst[out++] = (uint16_t)(0xdc00u + (cp & 0x3ffu));
        }
    }
    dst[out] = 0;
    return out;
}

static void utf16_to_utf8(const uint16_t *src, char *dst, size_t cap)
{
    if (!src || !dst || cap == 0)
        return;
    size_t out = 0;
    for (size_t i = 0; src[i] != 0; ++i) {
        uint32_t cp = src[i];
        if (cp >= 0xd800u && cp <= 0xdbffu && src[i + 1] >= 0xdc00u && src[i + 1] <= 0xdfffu) {
            cp = 0x10000u + (((cp - 0xd800u) << 10) | ((uint32_t)src[i + 1] - 0xdc00u));
            ++i;
        }
        if (cp < 0x80u) {
            if (out + 1 >= cap) break;
            dst[out++] = (char)cp;
        } else if (cp < 0x800u) {
            if (out + 2 >= cap) break;
            dst[out++] = (char)(0xc0u | (cp >> 6));
            dst[out++] = (char)(0x80u | (cp & 0x3fu));
        } else if (cp < 0x10000u) {
            if (out + 3 >= cap) break;
            dst[out++] = (char)(0xe0u | (cp >> 12));
            dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
            dst[out++] = (char)(0x80u | (cp & 0x3fu));
        } else {
            if (out + 4 >= cap) break;
            dst[out++] = (char)(0xf0u | (cp >> 18));
            dst[out++] = (char)(0x80u | ((cp >> 12) & 0x3fu));
            dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
            dst[out++] = (char)(0x80u | (cp & 0x3fu));
        }
    }
    dst[out] = '\0';
}

bool hub_text_prompt(HubApp *app, const char *header, const char *guide,
                     const char *initial, bool numeric, char *out, size_t cap)
{
    if (!out || cap < 2)
        return false;

    uint16_t title_u16[128] = {0};
    uint16_t init_u16[512] = {0};
    uint16_t result_u16[512] = {0};

    const char *prompt_title = (header && *header) ? header : ((guide && *guide) ? guide : "AliceHub");
    utf8_to_utf16(prompt_title, title_u16, sizeof(title_u16) / sizeof(title_u16[0]));
    if (initial && *initial)
        utf8_to_utf16(initial, init_u16, sizeof(init_u16) / sizeof(init_u16[0]));

    SceImeDialogParam param;
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0;
    param.languagesForced = SCE_FALSE;
    param.type = numeric ? SCE_IME_TYPE_NUMBER : SCE_IME_TYPE_BASIC_LATIN;
    if (!numeric)
        param.type = SCE_IME_TYPE_DEFAULT;
    param.option = 0;
    param.title = title_u16;
    param.maxTextLength = (uint32_t)((cap - 1) < 511 ? (cap - 1) : 511);
    param.initialText = init_u16;
    param.inputTextBuffer = result_u16;

    if (sceImeDialogInit(&param) < 0)
        return false;

    SDL_Renderer *ren = app ? hub_app_get_renderer(app) : NULL;
    bool aborted = false;
    for (;;) {
        SceCommonDialogStatus st = sceImeDialogGetStatus();
        if (st != SCE_COMMON_DIALOG_STATUS_RUNNING)
            break;
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT)
                atomic_store(&vita_quit_flag, true);
        }
        if (atomic_load(&vita_quit_flag) && !aborted) {
            sceImeDialogAbort();
            aborted = true;
        }
        if (app && ren)
            hub_app_present_current_frame(app);
        else
            sceKernelDelayThread(16 * 1000);
    }

    SceImeDialogResult res;
    memset(&res, 0, sizeof(res));
    if (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_FINISHED)
        sceImeDialogGetResult(&res);
    sceImeDialogTerm();

    if (app)
        hub_wait_for_release(app);

    if (!aborted && res.button == SCE_IME_DIALOG_BUTTON_ENTER) {
        utf16_to_utf8(result_u16, out, cap);
        return true;
    }
    return false;
}

/* =========================================================================
 * Multi-SELF Engine Launch via sceAppMgrLoadExec
 * ========================================================================= */

static bool vita_ensure_parent_dirs(const char *path)
{
    if (!path || !*path)
        return false;
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path)
        return true;
    char parent[HUB_PATH_SIZE];
    size_t len = (size_t)(slash - path);
    if (len >= sizeof(parent))
        return false;
    memcpy(parent, path, len);
    parent[len] = '\0';
    return vita_mkdir_p(parent);
}

bool hub_launch_game(HubApp *app, const HubGame *game, char error[160])
{
    if (!game)
        return false;

    char self_path[HUB_PATH_SIZE] = {0};
    if (!hub_engine_path(self_path, game->engine)) {
        snprintf(error, 160, "Unsupported engine for PS Vita.");
        return false;
    }
    SceIoStat st;
    if (sceIoGetstat(self_path, &st) < 0) {
        snprintf(error, 160, "Engine SELF not found: %.110s", self_path);
        return false;
    }
    if (game->engine == HUB_XSYSTEM4 &&
        sceIoGetstat("ur0:/data/libshacccg.suprx", &st) < 0 &&
        sceIoGetstat("ux0:/data/libshacccg.suprx", &st) < 0) {
        snprintf(error, 160, "%s",
                 hub_tr("缺少 ur0:data/libshacccg.suprx，请用 ShaRKBR33D 安装后再运行",
                        "ur0:data/libshacccg.suprx がありません（ShaRKBR33D で導入）",
                        "Missing ur0:data/libshacccg.suprx (install via ShaRKBR33D)"));
        return false;
    }

    char save_dir[HUB_PATH_SIZE] = {0};
    if (!hub_game_save_path(hub_root(), game, save_dir)) {
        snprintf(error, 160, "Save directory path is too long.");
        return false;
    }
    if (!vita_ensure_parent_dirs(save_dir)) {
        snprintf(error, 160, "Cannot create save parent directory.");
        return false;
    }
    if (!hub_save_recover(save_dir)) {
        snprintf(error, 160, "Could not recover interrupted save data.");
        return false;
    }
    if (!vita_mkdir_p(save_dir)) {
        snprintf(error, 160, "Cannot create a writable save folder.");
        return false;
    }

    HubHandoff request = {0};
    request.game = *game;
    hub_handoff_clear(hub_root(), true);
    if (!hub_handoff_write(hub_root(), false, &request)) {
        snprintf(error, 160, "Could not write launch request to ux0:data/AliceHub.");
        return false;
    }

    /* Stop and join active Hub workers before sceAppMgrLoadExec() replaces the process.
     * Snapshot registered lifecycle nodes so they can be restored if exec fails. */
    enum { VITA_MAX_LIFECYCLE_SAVE = 64 };
    HubLifecycleNode *saved_nodes[VITA_MAX_LIFECYCLE_SAVE];
    HubLifecycleCallback saved_cbs[VITA_MAX_LIFECYCLE_SAVE];
    void *saved_datas[VITA_MAX_LIFECYCLE_SAVE];
    size_t saved_count = 0;
    pthread_mutex_lock(&vita_lifecycle_mutex);
    for (HubLifecycleNode *cur = vita_lifecycle_head; cur && saved_count < VITA_MAX_LIFECYCLE_SAVE; cur = cur->next) {
        saved_nodes[saved_count] = cur;
        saved_cbs[saved_count] = cur->callback;
        saved_datas[saved_count] = cur->userdata;
        ++saved_count;
    }
    pthread_mutex_unlock(&vita_lifecycle_mutex);

    hub_lifecycle_notify_exit();
    hub_stop_update_check();
    fflush(NULL);

    char *argv[] = { (char *)HUB_REQUEST_ARG, NULL };
    int rc = sceAppMgrLoadExec(self_path, argv, NULL);
    if (rc < 0) {
        hub_handoff_clear(hub_root(), false);
        for (size_t i = saved_count; i-- > 0; )
            hub_lifecycle_register(saved_nodes[i], saved_cbs[i], saved_datas[i]);
        snprintf(error, 160, "sceAppMgrLoadExec failed (0x%08x).", (unsigned)rc);
        return false;
    }

    if (app)
        hub_request_quit(app);
    return true;
}

#endif /* ALICEHUB_HUB_APP */
