#include "ArchiveBridge.h"
#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <locale.h>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define AH_ARCHIVE_COPY_BUFFER_SIZE (256 * 1024)
#define AH_ARCHIVE_PROGRESS_BYTES (512 * 1024)
#define AH_ARCHIVE_PROGRESS_MS 150

static uint64_t ah_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0;
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)ts.tv_nsec / 1000000ULL;
}

static int ah_write_all(int fd, const char *buf, size_t len)
{
    size_t offset = 0;
    while (offset < len) {
        ssize_t written = write(fd, buf + offset, len - offset);
        if (written < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (written == 0) {
            errno = EIO;
            return -1;
        }
        offset += (size_t)written;
    }
    return 0;
}

static int ah_is_zip_format(struct archive *a)
{
#if defined(ARCHIVE_FORMAT_ZIP) && defined(ARCHIVE_FORMAT_BASE_MASK)
    return (archive_format(a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_ZIP;
#else
    (void)a;
    return 0;
#endif
}

static int ah_tracks_hardlinks(struct archive *a)
{
#ifdef ARCHIVE_FORMAT_BASE_MASK
    int fmt = archive_format(a) & ARCHIVE_FORMAT_BASE_MASK;
#ifdef ARCHIVE_FORMAT_ZIP
    if (fmt == ARCHIVE_FORMAT_ZIP) return 0;
#endif
#ifdef ARCHIVE_FORMAT_7ZIP
    if (fmt == ARCHIVE_FORMAT_7ZIP) return 0;
#endif
#ifdef ARCHIVE_FORMAT_ISO9660
    if (fmt == ARCHIVE_FORMAT_ISO9660) return 0;
#endif
    (void)fmt;
#else
    (void)a;
#endif
    return 1;
}

static int ah_skip_entry_data(struct archive *a, char *buffer, AHModArchiveProgress progress,
                              void *context, int64_t total, uint64_t *last_progress_ms,
                              int *cancelled)
{
    if (ah_is_zip_format(a)) {
        int r = archive_read_data_skip(a);
        return r < ARCHIVE_WARN ? -1 : 0;
    }
    int64_t skipped_since_report = 0;
    for (;;) {
        la_ssize_t n = archive_read_data(a, buffer, AH_ARCHIVE_COPY_BUFFER_SIZE);
        if (n < 0) return -1;
        if (n == 0) return 0;
        skipped_since_report += n;
        uint64_t now_ms = ah_monotonic_ms();
        if (skipped_since_report >= AH_ARCHIVE_PROGRESS_BYTES ||
            (now_ms >= *last_progress_ms && now_ms - *last_progress_ms >= AH_ARCHIVE_PROGRESS_MS)) {
            *last_progress_ms = now_ms;
            skipped_since_report = 0;
            if (progress(context, total)) {
                *cancelled = 1;
                return -1;
            }
        }
    }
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

char *ah_archive_decode(const uint8_t *bytes, size_t size, const char *encoding)
{
    if (size > (SIZE_MAX - 1) / 4) return NULL;
    iconv_t converter = iconv_open("UTF-8", encoding);
    if (converter == (iconv_t)-1) return NULL;
    char *result = malloc(size * 4 + 1);
    if (!result) { iconv_close(converter); return NULL; }
    char *input = (char *)bytes, *output = result;
    size_t remaining = size, available = size * 4;
    while (remaining) {
        if (iconv(converter, &input, &remaining, &output, &available) != (size_t)-1) break;
        if (errno != EILSEQ && errno != EINVAL) {
            free(result); iconv_close(converter); return NULL;
        }
        memcpy(output, "\xef\xbf\xbd", 3);
        output += 3; available -= 3; input++; remaining--;
        iconv(converter, NULL, NULL, NULL, NULL);
    }
    *output = 0;
    iconv_close(converter);
    return result;
}

int ah_archive_extract(const char *file, AHModArchiveEntry accept, AHModArchiveProgress progress,
                       void *context, char *error, size_t error_size)
{
    locale_t utf8_locale = newlocale(LC_CTYPE_MASK, "UTF-8", (locale_t)0);
    if (!utf8_locale) utf8_locale = newlocale(LC_CTYPE_MASK, "C.UTF-8", (locale_t)0);
    if (!utf8_locale) utf8_locale = newlocale(LC_CTYPE_MASK, "en_US.UTF-8", (locale_t)0);
    locale_t previous_locale = utf8_locale ? uselocale(utf8_locale) : (locale_t)0;
    struct archive *a = archive_read_new();
    if (!a) {
        snprintf(error, error_size, "Cannot allocate archive reader");
        if (utf8_locale) { uselocale(previous_locale); freelocale(utf8_locale); }
        return -1;
    }
    archive_read_support_format_zip(a);
    archive_read_support_format_rar(a);
    archive_read_support_format_rar5(a);
    archive_read_support_format_7zip(a);
    archive_read_support_format_tar(a);
    archive_read_support_format_iso9660(a);
    archive_read_support_filter_all(a);
    int result = -1, fd = -1, source_fd = -1, count = 0, opened = 0, cancelled = 0;
    struct extracted_path_table paths = {0};
    int64_t total = 0, last_progress_total = 0;
    uint64_t last_progress_ms = ah_monotonic_ms();
    char *path = NULL;
    char *buffer = malloc(AH_ARCHIVE_COPY_BUFFER_SIZE);
    const char *message = NULL;
    if (!buffer) { message = "Cannot allocate copy buffer"; goto cleanup; }
    if (archive_read_open_filename(a, file, AH_ARCHIVE_COPY_BUFFER_SIZE) != ARCHIVE_OK) goto archive_error;
    for (;;) {
        if (progress(context, total)) { message = "Extraction cancelled"; goto cleanup; }
        struct archive_entry *entry;
        int status = archive_read_next_header(a, &entry);
        if (status == ARCHIVE_EOF) break;
        if (status != ARCHIVE_OK && status != ARCHIVE_WARN) goto archive_error;
        if (archive_entry_is_encrypted(entry)) { message = "ENCRYPTED: Archive is password-protected"; goto cleanup; }
        mode_t type = archive_entry_filetype(entry);
        if ((type != AE_IFREG && type != 0) || archive_entry_symlink(entry)) {
            if (ah_skip_entry_data(a, buffer, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { message = "Extraction cancelled"; goto cleanup; }
                goto archive_error;
            }
            continue;
        }
        const char *raw = archive_entry_pathname_utf8(entry);
        if (!raw || !*raw) raw = archive_entry_pathname(entry);
        if (!raw || !*raw) {
            if (ah_skip_entry_data(a, buffer, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { message = "Extraction cancelled"; goto cleanup; }
                goto archive_error;
            }
            continue;
        }
        path = accept(context, (const uint8_t *)raw, strlen(raw),
                      archive_entry_size_is_set(entry) ? archive_entry_size(entry) : -1);
        if (progress(context, total)) { message = "Extraction cancelled"; goto cleanup; }
        if (!path) {
            if (ah_skip_entry_data(a, buffer, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { message = "Extraction cancelled"; goto cleanup; }
                goto archive_error;
            }
            continue;
        }
        const char *hardlink = archive_entry_hardlink_utf8(entry);
        if (!hardlink || !*hardlink) hardlink = archive_entry_hardlink(entry);
        int same_file = 0;
        if (hardlink) {
            struct extracted_path *source = extracted_table_find(&paths, hardlink);
            if (!source || !strcmp(source->path, path)) {
                message = "Archive hard link target was not previously extracted or is invalid";
                goto cleanup;
            }
            source_fd = open(source->path, O_RDONLY | O_NOFOLLOW);
            if (source_fd < 0) goto system_error;
            struct stat src_st, dst_st;
            if (fstat(source_fd, &src_st) != 0) goto system_error;
            if (lstat(path, &dst_st) == 0) {
                if (src_st.st_dev == dst_st.st_dev && src_st.st_ino == dst_st.st_ino) {
                    same_file = 1;
                }
            } else if (errno != ENOENT) {
                goto system_error;
            }
        }
        if (!same_file) {
            fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
            if (fd < 0) goto system_error;
            opened = 1;
            size_t buffered = 0;
            for (;;) {
                size_t room = AH_ARCHIVE_COPY_BUFFER_SIZE - buffered;
                la_ssize_t n = source_fd >= 0 ? read(source_fd, buffer + buffered, room)
                                              : archive_read_data(a, buffer + buffered, room);
                if (n < 0) {
                    if (source_fd >= 0) {
                        if (errno == EINTR) continue;
                        goto system_error;
                    }
                    goto archive_error;
                }
                if (!n) {
                    if (buffered > 0 && ah_write_all(fd, buffer, buffered) < 0) goto system_error;
                    break;
                }
                buffered += (size_t)n;
                total += n;
                if (buffered >= AH_ARCHIVE_COPY_BUFFER_SIZE) {
                    if (ah_write_all(fd, buffer, buffered) < 0) goto system_error;
                    buffered = 0;
                }
                uint64_t now_ms = ah_monotonic_ms();
                if (total - last_progress_total >= AH_ARCHIVE_PROGRESS_BYTES ||
                    (now_ms >= last_progress_ms && now_ms - last_progress_ms >= AH_ARCHIVE_PROGRESS_MS)) {
                    last_progress_total = total;
                    last_progress_ms = now_ms;
                    if (progress(context, total)) { message = "Extraction cancelled"; goto cleanup; }
                }
            }
            if (close(fd) != 0) { fd = -1; goto system_error; }
            fd = -1;
        }
        if (source_fd >= 0) {
            close(source_fd); source_fd = -1;
            if (ah_skip_entry_data(a, buffer, progress, context, total, &last_progress_ms, &cancelled) < 0) {
                if (cancelled) { message = "Extraction cancelled"; goto cleanup; }
                goto archive_error;
            }
        }
        if (ah_tracks_hardlinks(a)) {
            char *name = strdup(raw);
            if (!name) { message = "Cannot allocate extracted path"; goto cleanup; }
            if (extracted_table_insert(&paths, name, path) < 0) {
                free(name);
                message = "Cannot allocate extracted path";
                goto cleanup;
            }
            path = NULL;
        } else {
            free(path);
            path = NULL;
        }
        opened = 0;
        count++;
    }
    if (progress(context, total)) { message = "Extraction cancelled"; goto cleanup; }
    result = count;
    goto cleanup;
archive_error:
    message = archive_error_string(a);
    if (!message) message = "Corrupt or unsupported archive";
    goto cleanup;
system_error:
    message = strerror(errno);
cleanup:
    if (result < 0) snprintf(error, error_size, "%s", message ? message : "Extraction failed");
    if (fd >= 0) close(fd);
    if (source_fd >= 0) close(source_fd);
    if (path) { if (opened) unlink(path); free(path); }
    free(buffer);
    extracted_table_free(&paths);
    archive_read_free(a);
    if (utf8_locale) { uselocale(previous_locale); freelocale(utf8_locale); }
    return result;
}
