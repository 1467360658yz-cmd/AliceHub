#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "archive_ohos.h"

#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <limits.h>
#include <locale.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define OHOS_EXTRACT_WBUF_SIZE            (256 * 1024)
#define OHOS_EXTRACT_PROGRESS_BYTES       (512 * 1024)
#define OHOS_EXTRACT_PROGRESS_MS          150
#define OHOS_EXTRACT_MAX_HARDLINK_ENTRIES 131072U

static uint64_t extract_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static bool is_cancelled(const volatile int *cancel_flag)
{
    if (!cancel_flag)
        return false;
#if defined(__GNUC__) || defined(__clang__)
    return __atomic_load_n((const int *)(const void *)cancel_flag, __ATOMIC_ACQUIRE) != 0;
#else
    return *cancel_flag != 0;
#endif
}

static int write_all(int fd, const void *buf, size_t len)
{
    const unsigned char *p = (const unsigned char *)buf;
    size_t remaining = len;
    while (remaining > 0) {
        ssize_t n = write(fd, p, remaining);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        if (n == 0) {
            errno = EIO;
            return -1;
        }
        p += (size_t)n;
        remaining -= (size_t)n;
    }
    return 0;
}

static int is_zip_format(struct archive *a)
{
#if defined(ARCHIVE_FORMAT_ZIP) && defined(ARCHIVE_FORMAT_BASE_MASK)
    return (archive_format(a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_ZIP;
#else
    (void)a;
    return 0;
#endif
}

static bool format_may_have_hardlinks(struct archive *a)
{
#if defined(ARCHIVE_FORMAT_BASE_MASK)
    int base = archive_format(a) & ARCHIVE_FORMAT_BASE_MASK;
#  if defined(ARCHIVE_FORMAT_ZIP)
    if (base == ARCHIVE_FORMAT_ZIP)
        return false;
#  endif
#  if defined(ARCHIVE_FORMAT_7ZIP)
    if (base == ARCHIVE_FORMAT_7ZIP)
        return false;
#  endif
#  if defined(ARCHIVE_FORMAT_ISO9660)
    if (base == ARCHIVE_FORMAT_ISO9660)
        return false;
#  endif
#endif
    (void)a;
    return true;
}

static bool is_valid_utf8(const unsigned char *s, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80) {
            i++;
        } else if ((c & 0xE0) == 0xC0) {
            if (i + 1 >= len)
                return false;
            unsigned char c1 = s[i + 1];
            if ((c1 & 0xC0) != 0x80)
                return false;
            unsigned int cp = ((unsigned int)(c & 0x1F) << 6) | (unsigned int)(c1 & 0x3F);
            if (cp < 0x80)
                return false;
            i += 2;
        } else if ((c & 0xF0) == 0xE0) {
            if (i + 2 >= len)
                return false;
            unsigned char c1 = s[i + 1];
            unsigned char c2 = s[i + 2];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80)
                return false;
            unsigned int cp = ((unsigned int)(c & 0x0F) << 12) |
                              ((unsigned int)(c1 & 0x3F) << 6) |
                              (unsigned int)(c2 & 0x3F);
            if (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))
                return false;
            i += 3;
        } else if ((c & 0xF8) == 0xF0) {
            if (i + 3 >= len)
                return false;
            unsigned char c1 = s[i + 1];
            unsigned char c2 = s[i + 2];
            unsigned char c3 = s[i + 3];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80)
                return false;
            unsigned int cp = ((unsigned int)(c & 0x07) << 18) |
                              ((unsigned int)(c1 & 0x3F) << 12) |
                              ((unsigned int)(c2 & 0x3F) << 6) |
                              (unsigned int)(c3 & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF)
                return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

static bool looks_like_sjis(const unsigned char *s, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80) {
            i++;
        } else if (c >= 0xA1 && c <= 0xDF) {
            i++; /* half-width katakana */
        } else if ((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xFC)) {
            if (i + 1 >= len)
                return false;
            unsigned char c2 = s[i + 1];
            if (!((c2 >= 0x40 && c2 <= 0x7E) || (c2 >= 0x80 && c2 <= 0xFC)))
                return false;
            i += 2;
        } else {
            return false;
        }
    }
    return true;
}

static bool looks_like_gbk(const unsigned char *s, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80) {
            i++;
        } else if (c >= 0x81 && c <= 0xFE) {
            if (i + 1 >= len)
                return false;
            unsigned char c2 = s[i + 1];
            if (c2 < 0x40 || c2 == 0x7F || c2 > 0xFE)
                return false;
            i += 2;
        } else {
            return false;
        }
    }
    return true;
}

static char *try_iconv_decode(const unsigned char *bytes, size_t len, const char *encoding)
{
    if (!bytes || len == 0 || len > (SIZE_MAX - 1) / 4)
        return NULL;
    iconv_t cd = iconv_open("UTF-8", encoding);
    if (cd == (iconv_t)-1)
        return NULL;

    size_t cap = len * 4 + 4;
    char *out = (char *)malloc(cap);
    if (!out) {
        iconv_close(cd);
        return NULL;
    }

    char *in_ptr = (char *)bytes;
    size_t in_left = len;
    char *out_ptr = out;
    size_t out_left = cap - 1;

    while (in_left > 0) {
        size_t res = iconv(cd, &in_ptr, &in_left, &out_ptr, &out_left);
        if (res == (size_t)-1) {
            free(out);
            iconv_close(cd);
            return NULL;
        }
    }
    *out_ptr = '\0';
    iconv_close(cd);

    if (!is_valid_utf8((const unsigned char *)out, (size_t)(out_ptr - out))) {
        free(out);
        return NULL;
    }
    return out;
}

/* Fallback when musl lacks CJK iconv tables: preserve ASCII, decode half-width
 * Shift-JIS katakana (0xA1-0xDF -> U+FF61..U+FF9F), and percent-escape remaining
 * raw bytes so the resulting filename is always valid UTF-8 and filesystem-safe. */
static char *fallback_sanitize_legacy_bytes(const unsigned char *bytes, size_t len)
{
    if (len > (SIZE_MAX - 1) / 3)
        return NULL;
    char *out = (char *)malloc(len * 3 + 1);
    if (!out)
        return NULL;
    char *p = out;
    static const char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < len; i++) {
        unsigned char c = bytes[i];
        if (c < 0x80) {
            *p++ = (char)c;
        } else if (c >= 0xA1 && c <= 0xDF) {
            unsigned int cp = 0xFF61U + (unsigned int)(c - 0xA1);
            *p++ = (char)(0xE0 | ((cp >> 12) & 0x0F));
            *p++ = (char)(0x80 | ((cp >> 6) & 0x3F));
            *p++ = (char)(0x80 | (cp & 0x3F));
        } else {
            *p++ = '_';
            *p++ = hex[(c >> 4) & 0x0F];
            *p++ = hex[c & 0x0F];
        }
    }
    *p = '\0';
    return out;
}

static char *decode_entry_name_utf8(const char *utf8_cand, const char *raw_cand)
{
    if (utf8_cand && utf8_cand[0]) {
        size_t len = strlen(utf8_cand);
        if (is_valid_utf8((const unsigned char *)utf8_cand, len))
            return strdup(utf8_cand);
    }
    const char *src = (raw_cand && raw_cand[0]) ? raw_cand : utf8_cand;
    if (!src || !src[0])
        return NULL;

    size_t len = strlen(src);
    const unsigned char *bytes = (const unsigned char *)src;
    if (is_valid_utf8(bytes, len))
        return strdup(src);

    bool sjis_ok = looks_like_sjis(bytes, len);
    bool gbk_ok = looks_like_gbk(bytes, len);

    const char *order_sjis_first[] = { "CP932", "SHIFT_JIS", "GB18030", "GBK", "CP1252", NULL };
    const char *order_gbk_first[]  = { "GB18030", "GBK", "CP932", "SHIFT_JIS", "CP1252", NULL };
    const char **order = (!sjis_ok && gbk_ok) ? order_gbk_first : order_sjis_first;

    for (int i = 0; order[i] != NULL; i++) {
        char *decoded = try_iconv_decode(bytes, len, order[i]);
        if (decoded)
            return decoded;
    }

    return fallback_sanitize_legacy_bytes(bytes, len);
}

/* Normalize an archive relative path and reject traversal/absolute/drive paths.
 * Returns newly allocated normalized relative path (no leading/trailing '/'),
 * or NULL if invalid/unsafe. Returns empty string "" for root "." directory entries. */
static char *sanitize_relative_path(const char *name)
{
    if (!name || !name[0])
        return NULL;
    if (name[0] == '/' || name[0] == '\\')
        return NULL;

    size_t name_len = strlen(name);
    char *result = (char *)malloc(name_len + 1);
    if (!result)
        return NULL;

    char *out = result;
    const char *p = name;
    while (*p) {
        while (*p == '/' || *p == '\\')
            p++;
        if (!*p)
            break;
        const char *seg_start = p;
        while (*p && *p != '/' && *p != '\\') {
            if (*p == ':') {
                free(result);
                return NULL;
            }
            p++;
        }
        size_t seg_len = (size_t)(p - seg_start);
        if (seg_len == 0 || (seg_len == 1 && seg_start[0] == '.'))
            continue;
        if (seg_len == 2 && seg_start[0] == '.' && seg_start[1] == '.') {
            free(result);
            return NULL;
        }
        if (out != result)
            *out++ = '/';
        memcpy(out, seg_start, seg_len);
        out += seg_len;
    }
    *out = '\0';
    return result;
}

static int mkdir_p(const char *path)
{
    if (!path || !path[0])
        return 0;
    char *copy = strdup(path);
    if (!copy) {
        errno = ENOMEM;
        return -1;
    }
    size_t len = strlen(copy);
    while (len > 1 && copy[len - 1] == '/')
        copy[--len] = '\0';

    for (char *p = copy + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(copy, 0755) < 0 && errno != EEXIST) {
                int saved = errno;
                free(copy);
                errno = saved;
                return -1;
            }
            *p = '/';
        }
    }
    if (mkdir(copy, 0755) < 0 && errno != EEXIST) {
        int saved = errno;
        free(copy);
        errno = saved;
        return -1;
    }
    free(copy);
    return 0;
}

static int ensure_parent_dirs(const char *file_path)
{
    const char *slash = strrchr(file_path, '/');
    if (!slash || slash == file_path)
        return 0;
    size_t dir_len = (size_t)(slash - file_path);
    char *dir = (char *)malloc(dir_len + 1);
    if (!dir) {
        errno = ENOMEM;
        return -1;
    }
    memcpy(dir, file_path, dir_len);
    dir[dir_len] = '\0';
    int rc = mkdir_p(dir);
    int saved = errno;
    free(dir);
    errno = saved;
    return rc;
}

static char *join_dest_path(const char *dest_dir, const char *rel_path)
{
    size_t dlen = strlen(dest_dir);
    while (dlen > 1 && dest_dir[dlen - 1] == '/')
        dlen--;
    size_t rlen = strlen(rel_path);
    char *full = (char *)malloc(dlen + 1 + rlen + 1);
    if (!full)
        return NULL;
    memcpy(full, dest_dir, dlen);
    full[dlen] = '/';
    memcpy(full + dlen + 1, rel_path, rlen);
    full[dlen + 1 + rlen] = '\0';
    return full;
}

struct extracted_path {
    char *rel_name;
    char *full_path;
    uint64_t hash;
    struct extracted_path *next;
};

struct extracted_path_table {
    struct extracted_path **buckets;
    size_t bucket_count;
    size_t count;
};

static uint64_t hash_string_fnv1a(const char *s)
{
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint64_t)(*p);
        h *= 1099511628211ULL;
    }
    return h;
}

static struct extracted_path *extracted_table_find(
    const struct extracted_path_table *table, const char *rel_name)
{
    if (!table || !table->buckets || table->bucket_count == 0 || !rel_name)
        return NULL;
    uint64_t h = hash_string_fnv1a(rel_name);
    size_t idx = (size_t)(h & (uint64_t)(table->bucket_count - 1));
    struct extracted_path *node = table->buckets[idx];
    while (node) {
        if (node->hash == h && strcmp(node->rel_name, rel_name) == 0)
            return node;
        node = node->next;
    }
    return NULL;
}

static int extracted_table_grow(struct extracted_path_table *table, size_t new_buckets)
{
    struct extracted_path **nb = (struct extracted_path **)calloc(new_buckets, sizeof(*nb));
    if (!nb)
        return -1;
    if (table->buckets) {
        for (size_t i = 0; i < table->bucket_count; i++) {
            struct extracted_path *node = table->buckets[i];
            while (node) {
                struct extracted_path *next = node->next;
                size_t idx = (size_t)(node->hash & (uint64_t)(new_buckets - 1));
                node->next = nb[idx];
                nb[idx] = node;
                node = next;
            }
        }
        free(table->buckets);
    }
    table->buckets = nb;
    table->bucket_count = new_buckets;
    return 0;
}

/* Takes ownership of rel_name and full_path on success (returns 0), or frees
 * them if capped (returns 0). Returns -1 on allocation failure without freeing. */
static int extracted_table_insert(
    struct extracted_path_table *table, char *rel_name, char *full_path)
{
    if (table->count >= OHOS_EXTRACT_MAX_HARDLINK_ENTRIES) {
        free(rel_name);
        free(full_path);
        return 0;
    }
    if (table->bucket_count == 0) {
        if (extracted_table_grow(table, 256) < 0)
            return -1;
    } else if (table->count * 4 >= table->bucket_count * 3 && table->bucket_count < 65536) {
        if (extracted_table_grow(table, table->bucket_count * 2) < 0)
            return -1;
    }

    uint64_t h = hash_string_fnv1a(rel_name);
    size_t idx = (size_t)(h & (uint64_t)(table->bucket_count - 1));
    struct extracted_path *existing = table->buckets[idx];
    while (existing) {
        if (existing->hash == h && strcmp(existing->rel_name, rel_name) == 0) {
            free(existing->full_path);
            existing->full_path = full_path;
            free(rel_name);
            return 0;
        }
        existing = existing->next;
    }

    struct extracted_path *node = (struct extracted_path *)malloc(sizeof(*node));
    if (!node)
        return -1;
    node->rel_name = rel_name;
    node->full_path = full_path;
    node->hash = h;
    node->next = table->buckets[idx];
    table->buckets[idx] = node;
    table->count++;
    return 0;
}

static void extracted_table_free(struct extracted_path_table *table)
{
    if (!table || !table->buckets)
        return;
    for (size_t i = 0; i < table->bucket_count; i++) {
        struct extracted_path *node = table->buckets[i];
        while (node) {
            struct extracted_path *next = node->next;
            free(node->rel_name);
            free(node->full_path);
            free(node);
            node = next;
        }
    }
    free(table->buckets);
    table->buckets = NULL;
    table->bucket_count = 0;
    table->count = 0;
}

static int remove_dir_recursive(const char *dir_path)
{
    DIR *d = opendir(dir_path);
    if (!d)
        return (errno == ENOENT) ? 0 : -1;
    struct dirent *ent = NULL;
    int rc = 0;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char *child = join_dest_path(dir_path, ent->d_name);
        if (!child) {
            errno = ENOMEM;
            rc = -1;
            break;
        }
        struct stat st;
        if (lstat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
            if (remove_dir_recursive(child) < 0)
                rc = -1;
        } else {
            if (unlink(child) < 0 && errno != ENOENT)
                rc = -1;
        }
        free(child);
        if (rc < 0)
            break;
    }
    int saved = errno;
    closedir(d);
    if (rc < 0) {
        errno = saved;
        return -1;
    }
    return (rmdir(dir_path) < 0 && errno != ENOENT) ? -1 : 0;
}

static int remove_existing_for_file(const char *path)
{
    if (unlink(path) == 0 || errno == ENOENT)
        return 0;
    if (errno == EISDIR || errno == EPERM) {
        struct stat st;
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            return remove_dir_recursive(path);
        }
    }
    return -1;
}

static int replace_hard_link(const char *source, const char *destination)
{
    size_t length = strlen(destination) + sizeof(".link.XXXXXX");
    char *temporary = (char *)malloc(length);
    if (!temporary) {
        errno = ENOMEM;
        return -1;
    }
    snprintf(temporary, length, "%s.link.XXXXXX", destination);
    int fd = mkstemp(temporary);
    if (fd < 0) {
        free(temporary);
        return -1;
    }
    close(fd);
    unlink(temporary);

    int rc = link(source, temporary);
    if (rc == 0)
        rc = rename(temporary, destination);
    int saved_errno = errno;
    unlink(temporary);
    free(temporary);
    errno = saved_errno;
    return rc;
}

static int skip_entry(
    struct archive *a,
    ohos_archive_progress_cb progress_cb,
    void *userdata,
    const volatile int *cancel_flag,
    int files_done,
    int64_t bytes_done,
    const char *current_entry,
    uint64_t *last_progress_ms,
    int *cancelled)
{
    if (is_cancelled(cancel_flag)) {
        *cancelled = 1;
        return -1;
    }
    if (is_zip_format(a)) {
        int r = archive_read_data_skip(a);
        return r < ARCHIVE_WARN ? -1 : 0;
    }
    int64_t skipped_since_report = 0;
    for (;;) {
        const void *block = NULL;
        size_t length = 0;
        la_int64_t offset = 0;
        int r = archive_read_data_block(a, &block, &length, &offset);
        if (r == ARCHIVE_EOF)
            return 0;
        if (r < ARCHIVE_WARN)
            return -1;
        if (is_cancelled(cancel_flag)) {
            *cancelled = 1;
            return -1;
        }
        skipped_since_report += (int64_t)length;
        uint64_t now_ms = extract_monotonic_ms();
        if (progress_cb &&
            (skipped_since_report >= OHOS_EXTRACT_PROGRESS_BYTES ||
             (now_ms >= *last_progress_ms && now_ms - *last_progress_ms >= OHOS_EXTRACT_PROGRESS_MS))) {
            *last_progress_ms = now_ms;
            skipped_since_report = 0;
            if (!progress_cb(files_done, bytes_done, current_entry ? current_entry : "", userdata)) {
                *cancelled = 1;
                return -1;
            }
        }
    }
}

int ohos_extract_archive(
    const char *archive_path,
    const char *dest_dir,
    ohos_archive_progress_cb progress_cb,
    void *userdata,
    const volatile int *cancel_flag,
    char *error_buf,
    size_t error_buf_size)
{
    if (error_buf && error_buf_size > 0)
        error_buf[0] = '\0';

    if (!archive_path || !archive_path[0] || !dest_dir || !dest_dir[0]) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Invalid archive or destination path");
        return -1;
    }

    if (mkdir_p(dest_dir) < 0) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Failed to create destination directory: %s", strerror(errno));
        return -1;
    }

    int in_fd = open(archive_path, O_RDONLY | O_CLOEXEC);
    if (in_fd < 0) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Failed to open archive: %s", strerror(errno));
        return -1;
    }

    locale_t utf8_locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!utf8_locale)
        utf8_locale = newlocale(LC_CTYPE_MASK, "UTF-8", (locale_t)0);
    if (!utf8_locale)
        utf8_locale = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", (locale_t)0);
    locale_t prev_locale = utf8_locale ? uselocale(utf8_locale) : (locale_t)0;

    struct archive *a = archive_read_new();
    char *wbuf = (char *)malloc(OHOS_EXTRACT_WBUF_SIZE);
    char *decoded_name = NULL;
    char *rel_path = NULL;
    char *full_path = NULL;
    struct extracted_path_table paths = { NULL, 0, 0 };
    int out_fd = -1;
    int result_count = -1;
    int files_done = 0;
    int cancelled = 0;
    int64_t bytes_done = 0;
    int64_t last_progress_bytes = 0;
    uint64_t last_progress_ms = extract_monotonic_ms();
    const char *failure = NULL;
    char sys_err_buf[256];

    if (!a || !wbuf) {
        failure = "Out of memory";
        goto done;
    }

    archive_read_support_filter_all(a);
    archive_read_support_format_zip(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    archive_read_support_format_7zip(a);
    archive_read_support_format_tar(a);
    archive_read_support_format_iso9660(a);

    if (archive_read_open_fd(a, in_fd, OHOS_EXTRACT_WBUF_SIZE) != ARCHIVE_OK)
        goto archive_error;

    for (;;) {
        if (is_cancelled(cancel_flag)) {
            failure = "Extraction cancelled";
            goto done;
        }

        struct archive_entry *entry = NULL;
        int r = archive_read_next_header(a, &entry);
        if (r == ARCHIVE_EOF)
            break;
        if (r < ARCHIVE_WARN)
            goto archive_error;

        if (archive_entry_is_encrypted(entry)) {
            failure = "Encrypted archives are not supported";
            goto done;
        }

        mode_t ftype = archive_entry_filetype(entry);
        if ((ftype != AE_IFREG && ftype != AE_IFDIR && ftype != 0) ||
            archive_entry_symlink(entry) != NULL) {
            if (skip_entry(a, progress_cb, userdata, cancel_flag, files_done, bytes_done,
                           NULL, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) {
                    failure = "Extraction cancelled";
                    goto done;
                }
                goto archive_error;
            }
            continue;
        }

        free(decoded_name);
        decoded_name = decode_entry_name_utf8(
            archive_entry_pathname_utf8(entry),
            archive_entry_pathname(entry));
        if (!decoded_name || !decoded_name[0]) {
            failure = "Failed to decode archive entry pathname";
            goto done;
        }

        size_t decoded_len = strlen(decoded_name);
        bool trailing_slash = (decoded_len > 0 &&
            (decoded_name[decoded_len - 1] == '/' || decoded_name[decoded_len - 1] == '\\'));

        free(rel_path);
        rel_path = sanitize_relative_path(decoded_name);
        if (!rel_path) {
            /* Unsafe path traversal or absolute path - skip safely rather than writing outside dest_dir */
            if (skip_entry(a, progress_cb, userdata, cancel_flag, files_done, bytes_done,
                           NULL, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) {
                    failure = "Extraction cancelled";
                    goto done;
                }
                goto archive_error;
            }
            continue;
        }

        if (rel_path[0] == '\0') {
            /* Root "." directory entry */
            if (skip_entry(a, progress_cb, userdata, cancel_flag, files_done, bytes_done,
                           NULL, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) {
                    failure = "Extraction cancelled";
                    goto done;
                }
                goto archive_error;
            }
            continue;
        }

        free(full_path);
        full_path = join_dest_path(dest_dir, rel_path);
        if (!full_path) {
            failure = "Out of memory";
            goto done;
        }

        if (ftype == AE_IFDIR || (ftype == 0 && trailing_slash)) {
            if (mkdir_p(full_path) < 0)
                goto system_error;
            if (skip_entry(a, progress_cb, userdata, cancel_flag, files_done, bytes_done,
                           rel_path, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) {
                    failure = "Extraction cancelled";
                    goto done;
                }
                goto archive_error;
            }
            continue;
        }

        if (ensure_parent_dirs(full_path) < 0)
            goto system_error;

        const char *hardlink_raw = archive_entry_hardlink_utf8(entry);
        if (!hardlink_raw || !hardlink_raw[0])
            hardlink_raw = archive_entry_hardlink(entry);
        if (hardlink_raw && hardlink_raw[0]) {
            char *hl_decoded = decode_entry_name_utf8(
                archive_entry_hardlink_utf8(entry),
                archive_entry_hardlink(entry));
            char *hl_rel = hl_decoded ? sanitize_relative_path(hl_decoded) : NULL;
            free(hl_decoded);
            if (!hl_rel || !hl_rel[0]) {
                free(hl_rel);
                failure = "Archive contains an unsafe hardlink target";
                goto done;
            }
            struct extracted_path *src_node = extracted_table_find(&paths, hl_rel);
            free(hl_rel);
            if (!src_node) {
                failure = "Archive hardlink target was not extracted yet";
                goto done;
            }
            if (remove_existing_for_file(full_path) < 0)
                goto system_error;
            if (replace_hard_link(src_node->full_path, full_path) < 0)
                goto system_error;
            if (skip_entry(a, progress_cb, userdata, cancel_flag, files_done, bytes_done,
                           rel_path, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) {
                    failure = "Extraction cancelled";
                    goto done;
                }
                goto archive_error;
            }
            goto entry_complete;
        }

        if (remove_existing_for_file(full_path) < 0)
            goto system_error;

        out_fd = open(full_path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (out_fd < 0)
            goto system_error;

        int64_t expected_size = archive_entry_size_is_set(entry) ? archive_entry_size(entry) : -1;
        la_int64_t cur_off = 0;
        size_t buffered = 0;

        for (;;) {
            if (is_cancelled(cancel_flag)) {
                failure = "Extraction cancelled";
                goto done;
            }
            const void *block = NULL;
            size_t length = 0;
            la_int64_t offset = 0;
            r = archive_read_data_block(a, &block, &length, &offset);
            if (r == ARCHIVE_EOF)
                break;
            if (r < ARCHIVE_WARN)
                goto archive_error;

            if (offset != cur_off) {
                if (buffered > 0) {
                    if (write_all(out_fd, wbuf, buffered) < 0)
                        goto system_error;
                    buffered = 0;
                }
                if (lseek(out_fd, offset, SEEK_SET) < 0)
                    goto system_error;
                cur_off = offset;
            }

            if (length > 0) {
                if (buffered + length <= OHOS_EXTRACT_WBUF_SIZE) {
                    memcpy(wbuf + buffered, block, length);
                    buffered += length;
                } else {
                    if (buffered > 0) {
                        if (write_all(out_fd, wbuf, buffered) < 0)
                            goto system_error;
                        buffered = 0;
                    }
                    if (length >= OHOS_EXTRACT_WBUF_SIZE) {
                        if (write_all(out_fd, block, length) < 0)
                            goto system_error;
                    } else {
                        memcpy(wbuf, block, length);
                        buffered = length;
                    }
                }
                cur_off += (la_int64_t)length;
                bytes_done += (int64_t)length;
            }

            if (progress_cb) {
                uint64_t now_ms = extract_monotonic_ms();
                if (bytes_done - last_progress_bytes >= OHOS_EXTRACT_PROGRESS_BYTES ||
                    (now_ms >= last_progress_ms && now_ms - last_progress_ms >= OHOS_EXTRACT_PROGRESS_MS)) {
                    last_progress_bytes = bytes_done;
                    last_progress_ms = now_ms;
                    if (!progress_cb(files_done, bytes_done, rel_path, userdata)) {
                        failure = "Extraction cancelled";
                        goto done;
                    }
                }
            }
        }

        if (buffered > 0 && write_all(out_fd, wbuf, buffered) < 0)
            goto system_error;
        if (expected_size >= 0 && cur_off != expected_size && ftruncate(out_fd, (off_t)expected_size) < 0)
            goto system_error;
        if (close(out_fd) < 0) {
            out_fd = -1;
            goto system_error;
        }
        out_fd = -1;

entry_complete:
        files_done++;

        if (progress_cb) {
            uint64_t now_ms = extract_monotonic_ms();
            if (now_ms >= last_progress_ms && now_ms - last_progress_ms >= OHOS_EXTRACT_PROGRESS_MS) {
                last_progress_bytes = bytes_done;
                last_progress_ms = now_ms;
                const char *entry_label = rel_path ? rel_path : "";
                if (!progress_cb(files_done, bytes_done, entry_label, userdata)) {
                    failure = "Extraction cancelled";
                    goto done;
                }
            }
        }

        if (format_may_have_hardlinks(a)) {
            if (extracted_table_insert(&paths, rel_path, full_path) < 0) {
                failure = "Out of memory";
                goto done;
            }
            rel_path = NULL;
            full_path = NULL;
        }
    }

    if (progress_cb && !progress_cb(files_done, bytes_done, "", userdata)) {
        failure = "Extraction cancelled";
        goto done;
    }

    result_count = files_done;
    goto done;

system_error:
    if (errno == ENOSPC || errno == EDQUOT) {
        failure = "Insufficient storage space";
    } else {
        snprintf(sys_err_buf, sizeof(sys_err_buf), "%s", strerror(errno));
        failure = sys_err_buf;
    }
    goto done;

archive_error:
    failure = archive_error_string(a);
    if (!failure || !failure[0])
        failure = "Archive is corrupted or unsupported";

done:
    if (result_count < 0 && error_buf && error_buf_size > 0)
        snprintf(error_buf, error_buf_size, "%s", failure ? failure : "Archive extraction failed");

    if (out_fd >= 0) {
        close(out_fd);
        if (result_count < 0 && full_path)
            unlink(full_path);
    }

    free(decoded_name);
    free(rel_path);
    free(full_path);
    free(wbuf);

    extracted_table_free(&paths);

    if (a)
        archive_read_free(a);
    close(in_fd);

    if (utf8_locale) {
        uselocale(prev_locale);
        freelocale(utf8_locale);
    }

    return result_count;
}
