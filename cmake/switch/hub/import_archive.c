#include "local_import.h"
#include "install_transaction.h"

#include <archive.h>
#include <archive_entry.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef ALICEHUB_VITA
#include <psp2/io/fcntl.h>
#endif

#define IMPORT_ARC_BUF 65536u
#define IMPORT_ARC_FAT32_LIMIT UINT64_C(4294967295)

static int import_fseek64(FILE *fp, uint64_t off)
{
#ifdef _WIN32
    return _fseeki64(fp, (__int64)off, SEEK_SET);
#else
    return fseeko(fp, (off_t)off, SEEK_SET);
#endif
}

static bool import_zero_fill(FILE *out, uint64_t *written, uint64_t target,
                             struct archive *a, const ImportCallbacks *cb,
                             const char *rel, uint64_t total_size)
{
    unsigned char zero_buf[4096];
    memset(zero_buf, 0, sizeof(zero_buf));
    uint64_t since_check = 0;
    while (*written < target) {
        uint64_t gap = target - *written;
        size_t step = gap > sizeof(zero_buf) ? sizeof(zero_buf) : (size_t)gap;
        if (fwrite(zero_buf, 1, step, out) != step)
            return false;
        *written += step;
        since_check += step;
        if (since_check >= IMPORT_ARC_BUF) {
            since_check = 0;
            if (!import_update(cb, rel, (uint64_t)archive_filter_bytes(a, -1), total_size))
                return false;
        }
    }
    return true;
}

#ifdef ALICEHUB_VITA
typedef struct {
    SceUID fd;
    unsigned char buf[IMPORT_ARC_BUF];
} ImportVitaArcReader;

static la_ssize_t import_vita_arc_read(struct archive *a, void *client_data, const void **buffer)
{
    ImportVitaArcReader *r = (ImportVitaArcReader *)client_data;
    *buffer = r->buf;
    int got = sceIoRead(r->fd, r->buf, (SceSize)sizeof(r->buf));
    if (got < 0) {
        archive_set_error(a, EIO, "sceIoRead failed");
        return -1;
    }
    return (la_ssize_t)got;
}

static la_int64_t import_vita_arc_skip(struct archive *a, void *client_data, la_int64_t request)
{
    (void)a;
    ImportVitaArcReader *r = (ImportVitaArcReader *)client_data;
    SceOff cur = sceIoLseek(r->fd, 0, SCE_SEEK_CUR);
    if (cur < 0)
        return 0;
    SceOff landed = sceIoLseek(r->fd, (SceOff)request, SCE_SEEK_CUR);
    return landed >= cur ? (la_int64_t)(landed - cur) : 0;
}

static la_int64_t import_vita_arc_seek(struct archive *a, void *client_data, la_int64_t offset, int whence)
{
    (void)a;
    ImportVitaArcReader *r = (ImportVitaArcReader *)client_data;
    int sce_w = whence == SEEK_CUR ? SCE_SEEK_CUR : (whence == SEEK_END ? SCE_SEEK_END : SCE_SEEK_SET);
    SceOff landed = sceIoLseek(r->fd, (SceOff)offset, sce_w);
    return landed < 0 ? ARCHIVE_FATAL : (la_int64_t)landed;
}

static int import_vita_arc_close(struct archive *a, void *client_data)
{
    (void)a;
    ImportVitaArcReader *r = (ImportVitaArcReader *)client_data;
    if (r) {
        if (r->fd >= 0)
            sceIoClose(r->fd);
        free(r);
    }
    return ARCHIVE_OK;
}

static int open_archive_file(struct archive *a, const char *path)
{
    ImportVitaArcReader *r = calloc(1, sizeof(*r));
    if (!r)
        return ARCHIVE_FATAL;
    r->fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (r->fd < 0) {
        free(r);
        return ARCHIVE_FATAL;
    }
    if (archive_read_set_read_callback(a, import_vita_arc_read) != ARCHIVE_OK ||
        archive_read_set_skip_callback(a, import_vita_arc_skip) != ARCHIVE_OK ||
        archive_read_set_seek_callback(a, import_vita_arc_seek) != ARCHIVE_OK ||
        archive_read_set_close_callback(a, import_vita_arc_close) != ARCHIVE_OK ||
        archive_read_set_callback_data(a, r) != ARCHIVE_OK) {
        import_vita_arc_close(a, r);
        return ARCHIVE_FATAL;
    }
    return archive_read_open1(a);
}
#endif

static bool ensure_parent_dirs(const char *root, const char *rel_path)
{
    char cur[HUB_PATH_SIZE];
    if (strlen(root) >= sizeof(cur))
        return false;
    strcpy(cur, root);
    const char *p = rel_path;
    for (;;) {
        const char *slash = strchr(p, '/');
        if (!slash)
            return true;
        size_t part_len = (size_t)(slash - p);
        if (part_len == 0 || part_len >= HUB_NAME_SIZE)
            return false;
        char seg[HUB_NAME_SIZE];
        memcpy(seg, p, part_len);
        seg[part_len] = '\0';
        char next[HUB_PATH_SIZE];
        if (!import_leaf(seg) || !import_path(next, cur, seg) || !import_mkdir(next))
            return false;
        strcpy(cur, next);
        p = slash + 1;
    }
}

static bool sanitize_rel_entry(struct archive_entry *entry, char out[HUB_PATH_SIZE], bool *is_dir_out, bool *skip_out)
{
    *is_dir_out = false;
    *skip_out = false;
    if (archive_entry_symlink(entry) || archive_entry_hardlink(entry))
        return false;
    mode_t ftype = archive_entry_filetype(entry);
    if (ftype == AE_IFLNK)
        return false;
    bool is_dir = (ftype == AE_IFDIR);
    bool utf8 = true;
    const char *raw = archive_entry_pathname_utf8(entry);
    if (!raw || !*raw) {
        utf8 = false;
        raw = archive_entry_pathname(entry);
    }
    if (!raw || !*raw) {
        *skip_out = true;
        return true;
    }
    char decoded[HUB_PATH_SIZE];
    if (!import_decode_archive_name(raw, strlen(raw), utf8, decoded))
        return false;
    for (char *p = decoded; *p; ++p) {
        if (*p == '\\')
            *p = '/';
    }
    const char *src = decoded;
    while (*src == '/')
        ++src;
    size_t slen = strlen(src);
    while (slen > 0 && src[slen - 1] == '/') {
        is_dir = true;
        --slen;
    }
    if (slen == 0) {
        *skip_out = true;
        return true;
    }
    if (slen >= HUB_PATH_SIZE)
        return false;
    char norm[HUB_PATH_SIZE];
    memcpy(norm, src, slen);
    norm[slen] = '\0';
    if (!hub_install_relative_path(norm))
        return false;

    const char *seg = norm;
    unsigned depth = 0;
    while (*seg) {
        const char *slash = strchr(seg, '/');
        size_t len = slash ? (size_t)(slash - seg) : strlen(seg);
        if (len == 0 || len >= HUB_NAME_SIZE)
            return false;
        char part[HUB_NAME_SIZE];
        memcpy(part, seg, len);
        part[len] = '\0';
        bool seg_dir = slash != NULL || is_dir;
        if (import_skip(part, seg_dir)) {
            *skip_out = true;
            return true;
        }
        if (!import_leaf(part))
            return false;
        if (++depth > IMPORT_DEPTH)
            return false;
        if (!slash)
            break;
        seg = slash + 1;
    }
    strcpy(out, norm);
    *is_dir_out = is_dir;
    return true;
}

bool import_archive(const char *source, const char *dest, const ImportCallbacks *cb)
{
    if (!source || !*source || !dest || !*dest)
        return false;
    uint64_t total_size = 0;
    (void)import_file_size(source, &total_size);

    struct archive *a = archive_read_new();
    if (!a)
        return false;
    bool formats_ok = false;
    if (archive_read_support_format_rar(a) == ARCHIVE_OK) formats_ok = true;
    if (archive_read_support_format_rar5(a) == ARCHIVE_OK) formats_ok = true;
    if (archive_read_support_format_7zip(a) == ARCHIVE_OK) formats_ok = true;
    if (archive_read_support_format_zip(a) == ARCHIVE_OK) formats_ok = true;
    if (archive_read_support_format_tar(a) == ARCHIVE_OK) formats_ok = true;
    if (!formats_ok) {
        archive_read_free(a);
        return false;
    }
    archive_read_support_filter_all(a);

#ifdef ALICEHUB_VITA
    int open_rc = open_archive_file(a, source);
#else
    int open_rc = archive_read_open_filename(a, source, IMPORT_ARC_BUF);
#endif
    if (open_rc != ARCHIVE_OK) {
        archive_read_free(a);
        return false;
    }

    bool ok = true;
    struct archive_entry *entry = NULL;
    for (;;) {
        int r = archive_read_next_header(a, &entry);
        if (r == ARCHIVE_EOF)
            break;
        if (r != ARCHIVE_OK && r != ARCHIVE_WARN) {
            ok = false;
            break;
        }
        char rel[HUB_PATH_SIZE];
        bool is_dir = false, skip = false;
        if (!sanitize_rel_entry(entry, rel, &is_dir, &skip)) {
            ok = false;
            break;
        }
        if (skip) {
            archive_read_data_skip(a);
            continue;
        }
        if (!import_update(cb, rel, (uint64_t)archive_filter_bytes(a, -1), total_size)) {
            ok = false;
            break;
        }
        if (is_dir) {
            char dir_path[HUB_PATH_SIZE];
            if (!ensure_parent_dirs(dest, rel) ||
                !import_path(dir_path, dest, rel) ||
                !import_mkdir(dir_path)) {
                ok = false;
                break;
            }
            continue;
        }
        if (archive_entry_size_is_set(entry)) {
            la_int64_t esz = archive_entry_size(entry);
            if (esz < 0 || (uint64_t)esz > IMPORT_ARC_FAT32_LIMIT) {
                errno = EFBIG;
                ok = false;
                break;
            }
        }
        char out_path[HUB_PATH_SIZE];
        if (!ensure_parent_dirs(dest, rel) || !import_path(out_path, dest, rel)) {
            ok = false;
            break;
        }
        FILE *out = fopen(out_path, "wb");
        if (!out) {
            ok = false;
            break;
        }
        uint64_t written = 0;
        uint64_t file_size = 0;
        const void *chunk = NULL;
        size_t chunk_len = 0;
        la_int64_t chunk_off = 0;
        for (;;) {
            int dr = archive_read_data_block(a, &chunk, &chunk_len, &chunk_off);
            if (dr == ARCHIVE_EOF)
                break;
            if (dr != ARCHIVE_OK && dr != ARCHIVE_WARN) {
                ok = false;
                break;
            }
            if (chunk_off < 0 || (uint64_t)chunk_off > IMPORT_ARC_FAT32_LIMIT ||
                chunk_len > IMPORT_ARC_FAT32_LIMIT - (uint64_t)chunk_off) {
                errno = EFBIG;
                ok = false;
                break;
            }
            uint64_t target_off = (uint64_t)chunk_off;
            if (target_off > file_size) {
                /* Materialize sparse holes explicitly with zeros so FAT32 / Switch /
                 * Vita filesystems never drop or misalign sparse archive blocks. */
                if (written != file_size) {
                    if (import_fseek64(out, file_size) != 0) {
                        ok = false;
                        break;
                    }
                    written = file_size;
                }
                if (!import_zero_fill(out, &written, target_off, a, cb, rel, total_size)) {
                    ok = false;
                    break;
                }
                file_size = written;
            } else if (target_off != written) {
                if (import_fseek64(out, target_off) != 0) {
                    ok = false;
                    break;
                }
                written = target_off;
            }
            if (chunk_len > 0) {
                if (fwrite(chunk, 1, chunk_len, out) != chunk_len) {
                    ok = false;
                    break;
                }
                written += chunk_len;
                if (written > file_size)
                    file_size = written;
            }
            if (!import_update(cb, rel, (uint64_t)archive_filter_bytes(a, -1), total_size)) {
                ok = false;
                break;
            }
        }
        if (ok && archive_entry_size_is_set(entry)) {
            la_int64_t esz = archive_entry_size(entry);
            if (esz > 0 && (uint64_t)esz > file_size) {
                if (written < file_size && import_fseek64(out, file_size) != 0) {
                    ok = false;
                } else {
                    written = file_size;
                    if (!import_zero_fill(out, &written, (uint64_t)esz, a, cb, rel, total_size))
                        ok = false;
                }
            }
        }
        if (fclose(out) != 0)
            ok = false;
        if (!ok)
            break;
    }

    archive_read_close(a);
    archive_read_free(a);
    return ok;
}
