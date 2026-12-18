#include "ArchiveExtract.h"
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define AH_EXTRACT_WBUF_SIZE (256 * 1024)
#define AH_EXTRACT_PROGRESS_BYTES (512 * 1024)
#define AH_EXTRACT_PROGRESS_MS 150

static uint64_t extract_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static int extract_write_all(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    size_t remaining = len;
    while (remaining) {
        ssize_t n = write(fd, p, remaining);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return -1;
        if (n == 0) { errno = EIO; return -1; }
        p += n;
        remaining -= (size_t)n;
    }
    return 0;
}

static int extract_is_zip_format(struct archive *a)
{
#if defined(ARCHIVE_FORMAT_ZIP) && defined(ARCHIVE_FORMAT_BASE_MASK)
    return (archive_format(a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_ZIP;
#else
    (void)a;
    return 0;
#endif
}

static int extract_tracks_hardlinks(struct archive *a)
{
#ifdef ARCHIVE_FORMAT_BASE_MASK
    int fmt = archive_format(a) & ARCHIVE_FORMAT_BASE_MASK;
#ifdef ARCHIVE_FORMAT_ZIP
    if (fmt == ARCHIVE_FORMAT_ZIP) return 0;
#endif
#ifdef ARCHIVE_FORMAT_7ZIP
    if (fmt == ARCHIVE_FORMAT_7ZIP) return 0;
#endif
    (void)fmt;
#else
    (void)a;
#endif
    return 1;
}

static int extract_skip_entry(struct archive *a, AHArchiveProgress progress, void *context,
                              int64_t total, uint64_t *last_progress_ms, int *cancelled)
{
    if (extract_is_zip_format(a)) {
        int r = archive_read_data_skip(a);
        return r < ARCHIVE_WARN ? -1 : 0;
    }
    int64_t skipped_since_report = 0;
    for (;;) {
        const void *block;
        size_t length;
        la_int64_t offset;
        int r = archive_read_data_block(a, &block, &length, &offset);
        if (r == ARCHIVE_EOF) return 0;
        if (r < ARCHIVE_WARN) return -1;
        skipped_since_report += (int64_t)length;
        uint64_t now_ms = extract_monotonic_ms();
        if (progress && (skipped_since_report >= AH_EXTRACT_PROGRESS_BYTES ||
                         (now_ms >= *last_progress_ms && now_ms - *last_progress_ms >= AH_EXTRACT_PROGRESS_MS))) {
            *last_progress_ms = now_ms;
            skipped_since_report = 0;
            if (!progress(context, total)) {
                *cancelled = 1;
                return -1;
            }
        }
    }
}

char *AHDecodeLegacyText(const unsigned char *bytes, size_t size, const char *encoding)
{
    if (size > (SIZE_MAX - 1) / 4) return NULL;
    iconv_t converter = iconv_open("UTF-8", encoding);
    if (converter == (iconv_t)-1) return NULL;
    size_t capacity = size * 4, remaining = size, room = capacity;
    char *result = malloc(capacity + 1);
    if (!result) { iconv_close(converter); return NULL; }
    char *input = (char *)bytes, *output = result;
    while (remaining) {
        if (iconv(converter, &input, &remaining, &output, &room) != (size_t)-1) break;
        if (errno != EILSEQ && errno != EINVAL) { free(result); iconv_close(converter); return NULL; }
        memcpy(output, "\xEF\xBF\xBD", 3);
        output += 3;
        room -= 3;
        input++;
        remaining--;
        iconv(converter, NULL, NULL, NULL, NULL);
    }
    *output = 0;
    iconv_close(converter);
    return result;
}

struct extracted_path {
    char *name;
    char *path;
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
    const struct extracted_path_table *table, const char *name)
{
    if (!table || !table->buckets || table->bucket_count == 0 || !name)
        return NULL;
    uint64_t h = hash_string_fnv1a(name);
    size_t idx = (size_t)(h & (uint64_t)(table->bucket_count - 1));
    struct extracted_path *node = table->buckets[idx];
    while (node) {
        if (node->hash == h && strcmp(node->name, name) == 0)
            return node;
        node = node->next;
    }
    return NULL;
}

static int extracted_table_grow(struct extracted_path_table *table, size_t new_buckets)
{
    struct extracted_path **nb = calloc(new_buckets, sizeof(*nb));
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

/* Takes ownership of name and path on success (returns 0). Returns -1 on OOM without freeing. */
static int extracted_table_insert(
    struct extracted_path_table *table, char *name, char *path)
{
    if (!table || !name || !path)
        return -1;
    if (table->bucket_count == 0) {
        if (extracted_table_grow(table, 256) < 0)
            return -1;
    } else if (table->count <= SIZE_MAX / 4 &&
               table->bucket_count <= SIZE_MAX / 4 &&
               table->count * 4 >= table->bucket_count * 3 &&
               table->bucket_count < (1U << 20)) {
        if (extracted_table_grow(table, table->bucket_count * 2) < 0)
            return -1;
    }

    uint64_t h = hash_string_fnv1a(name);
    size_t idx = (size_t)(h & (uint64_t)(table->bucket_count - 1));
    struct extracted_path *existing = table->buckets[idx];
    while (existing) {
        if (existing->hash == h && strcmp(existing->name, name) == 0) {
            if (existing->path != path) {
                free(existing->path);
                existing->path = path;
            }
            free(name);
            return 0;
        }
        existing = existing->next;
    }

    struct extracted_path *node = malloc(sizeof(*node));
    if (!node)
        return -1;
    node->name = name;
    node->path = path;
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
            free(node->name);
            free(node->path);
            free(node);
            node = next;
        }
    }
    free(table->buckets);
    table->buckets = NULL;
    table->bucket_count = 0;
    table->count = 0;
}

static char *relative_link_name(const char *name)
{
    if (!name || !*name || *name == '/' || *name == '\\' || strchr(name, ':')) return NULL;
    char *result = strdup(name);
    if (!result) return NULL;
    char *out = result;
    const char *p = name;
    while (*p) {
        const char *start = p;
        while (*p && *p != '/' && *p != '\\') p++;
        size_t length = (size_t)(p - start);
        if (length == 2 && start[0] == '.' && start[1] == '.') { free(result); return NULL; }
        if (length && !(length == 1 && start[0] == '.')) {
            if (out != result) *out++ = '/';
            memcpy(out, start, length);
            out += length;
        }
        if (*p) p++;
    }
    *out = 0;
    return result;
}

static int replace_hard_link(const char *source, const char *destination)
{
    size_t length = strlen(destination) + sizeof(".link.XXXXXX");
    char *temporary = malloc(length);
    if (!temporary) { errno = ENOMEM; return -1; }
    snprintf(temporary, length, "%s.link.XXXXXX", destination);
    int fd = mkstemp(temporary);
    if (fd < 0) { free(temporary); return -1; }
    close(fd);
    unlink(temporary);
    int result = link(source, temporary);
    if (!result) result = rename(temporary, destination);
    int saved_errno = errno;
    unlink(temporary);
    free(temporary);
    errno = saved_errno;
    return result;
}

int AHExtractArchiveFD(int fd, void *context, AHArchiveEntry on_entry,
                       AHArchiveProgress progress, char *error, size_t error_size)
{
    locale_t utf8_locale = newlocale(LC_CTYPE_MASK, "UTF-8", NULL);
    if (!utf8_locale) utf8_locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", NULL);
    if (!utf8_locale) utf8_locale = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", NULL);
    locale_t previous_locale = utf8_locale ? uselocale(utf8_locale) : (locale_t)0;
    struct archive *a = archive_read_new();
    char *path = NULL;
    char *wbuf = malloc(AH_EXTRACT_WBUF_SIZE);
    int out = -1, count = -1, files = 0, cancelled = 0;
    int64_t total = 0, last_progress_total = 0;
    uint64_t last_progress_ms = extract_monotonic_ms();
    const char *failure = NULL;
    struct extracted_path_table paths = {0};
    if (!a || !wbuf) { failure = "内存不足"; goto done; }
    archive_read_support_filter_all(a);
    archive_read_support_format_zip(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    archive_read_support_format_7zip(a);
    archive_read_support_format_tar(a);
    if (lseek(fd, 0, SEEK_SET) < 0) { failure = strerror(errno); goto done; }
    if (archive_read_open_fd(a, fd, AH_EXTRACT_WBUF_SIZE) != ARCHIVE_OK) goto archive_error;
    for (;;) {
        struct archive_entry *entry;
        int r = archive_read_next_header(a, &entry);
        if (r == ARCHIVE_EOF) break;
        if (r < ARCHIVE_WARN) goto archive_error;
        if (archive_entry_is_encrypted(entry)) { failure = "压缩包已加密，暂不支持密码"; goto done; }
        mode_t type = archive_entry_filetype(entry);
        if ((type != AE_IFREG && type != AE_IFDIR && type != 0) ||
            archive_entry_symlink(entry)) {
            if (extract_skip_entry(a, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { failure = "已取消解压"; goto done; }
                goto archive_error;
            }
            continue;
        }
        /* Prefer UTF-8 pathnames (RAR5/7z/UTF-8 ZIP), falling back to raw bytes for legacy SJIS/GBK ZIPs. */
        const char *raw = archive_entry_pathname_utf8(entry);
        if (!raw || !*raw) raw = archive_entry_pathname(entry);
        if (!raw || !*raw) { failure = "无法解码压缩包文件名"; goto done; }
        int64_t size = archive_entry_size_is_set(entry) ? archive_entry_size(entry) : -1;
        size_t raw_length = strlen(raw);
        char *directory_path = NULL;
        if (type == AE_IFDIR && raw[raw_length - 1] != '/') {
            directory_path = malloc(raw_length + 2);
            if (!directory_path) { failure = "内存不足"; goto done; }
            memcpy(directory_path, raw, raw_length);
            directory_path[raw_length++] = '/';
            directory_path[raw_length] = 0;
        }
        int accepted = on_entry(context, (const unsigned char *)(directory_path ? directory_path : raw), raw_length, size, &path);
        free(directory_path);
        if (accepted < 0) { failure = "已取消解压"; goto done; }
        if (!accepted || !path) {
            if (extract_skip_entry(a, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { failure = "已取消解压"; goto done; }
                goto archive_error;
            }
            continue;
        }
        const char *hardlink = archive_entry_hardlink_utf8(entry);
        if (!hardlink || !*hardlink) hardlink = archive_entry_hardlink(entry);
        if (hardlink) {
            char *target = relative_link_name(hardlink);
            if (!target) { failure = "压缩包包含不安全的硬链接"; goto done; }
            struct extracted_path *source = extracted_table_find(&paths, target);
            free(target);
            if (!source) { failure = "压缩包硬链接的目标尚未解压"; goto done; }
            if (replace_hard_link(source->path, path) < 0) goto system_error;
            if (extract_skip_entry(a, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { failure = "已取消解压"; goto done; }
                goto archive_error;
            }
            goto entry_complete;
        }
        if (unlink(path) < 0 && errno != ENOENT) goto system_error;
        out = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (out < 0) goto system_error;
        la_int64_t cur_off = 0;
        size_t buffered = 0;
        for (;;) {
            const void *block;
            size_t length;
            la_int64_t offset;
            r = archive_read_data_block(a, &block, &length, &offset);
            if (r == ARCHIVE_EOF) break;
            if (r < ARCHIVE_WARN) goto archive_error;
            if (offset != cur_off) {
                if (buffered > 0) {
                    if (extract_write_all(out, wbuf, buffered) < 0) goto system_error;
                    buffered = 0;
                }
                if (lseek(out, offset, SEEK_SET) < 0) goto system_error;
                cur_off = offset;
            }
            if (length > 0) {
                if (buffered + length <= AH_EXTRACT_WBUF_SIZE) {
                    memcpy(wbuf + buffered, block, length);
                    buffered += length;
                } else {
                    if (buffered > 0) {
                        if (extract_write_all(out, wbuf, buffered) < 0) goto system_error;
                        buffered = 0;
                    }
                    if (length >= AH_EXTRACT_WBUF_SIZE) {
                        if (extract_write_all(out, block, length) < 0) goto system_error;
                    } else {
                        memcpy(wbuf, block, length);
                        buffered = length;
                    }
                }
                cur_off += (la_int64_t)length;
                total += (int64_t)length;
            }
            if (progress) {
                uint64_t now_ms = extract_monotonic_ms();
                if (total - last_progress_total >= AH_EXTRACT_PROGRESS_BYTES ||
                    (now_ms >= last_progress_ms && now_ms - last_progress_ms >= AH_EXTRACT_PROGRESS_MS)) {
                    last_progress_total = total;
                    last_progress_ms = now_ms;
                    if (!progress(context, total)) { failure = "已取消解压"; goto done; }
                }
            }
        }
        if (buffered > 0 && extract_write_all(out, wbuf, buffered) < 0) goto system_error;
        if (size >= 0 && cur_off != size && ftruncate(out, size) < 0) goto system_error;
        if (close(out) < 0) { out = -1; goto system_error; }
        out = -1;
entry_complete:;
        if (extract_tracks_hardlinks(a)) {
            char *name = relative_link_name(raw);
            if (name) {
                if (extracted_table_insert(&paths, name, path) < 0) {
                    free(name);
                    failure = "内存不足";
                    goto done;
                }
                path = NULL;
            }
        }
        free(path);
        path = NULL;
        files++;
    }
    if (progress && !progress(context, total)) { failure = "已取消解压"; goto done; }
    count = files;
    goto done;
system_error:
    failure = (errno == ENOSPC || errno == EDQUOT) ? "存储空间不足" : strerror(errno);
    goto done;
archive_error:
    failure = archive_error_string(a);
done:
    if (count < 0) snprintf(error, error_size, "%s", failure ? failure : "压缩包损坏或格式不受支持");
    if (out >= 0) close(out);
    if (count < 0 && path) unlink(path);
    free(path);
    free(wbuf);
    extracted_table_free(&paths);
    archive_read_free(a);
    if (utf8_locale) { uselocale(previous_locale); freelocale(utf8_locale); }
    return count;
}
