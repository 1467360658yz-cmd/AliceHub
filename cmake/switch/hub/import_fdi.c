#include "local_import.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_FDI_HEADER 65536u
#define MAX_DISK_DATA (512u * 1024u * 1024u)
#define MAX_HDM_DATA (32u * 1024u * 1024u)
#define MAX_DIR_BYTES (4u * 1024u * 1024u)
#define MAX_FAT_BYTES (512u * 1024u)
#define MAX_VOLUMES 16u

typedef struct {
    uint64_t volume_offset;
    uint64_t vol_size;
    unsigned bps;
    unsigned spc;
    uint64_t fat_offset;
    size_t fat_bytes;
    uint64_t root_offset;
    size_t root_bytes;
    uint64_t data_offset;
    unsigned total_clusters;
    bool fat16;
    unsigned char *fat;
} Volume;

typedef struct {
    FILE *file;
    uint64_t file_size;
    uint64_t extracted_bytes;
    uint64_t max_total_extract;
    uint64_t progress_total;
} ExtractState;

bool import_is_pc98_image(const char *name)
{
    return import_suffix(name, ".fdi") || import_suffix(name, ".hdm") || import_suffix(name, ".hdi");
}

static bool read_at(FILE *file, uint64_t file_size, uint64_t offset, void *buf, size_t n)
{
    return offset <= file_size && n <= file_size - offset &&
           import_seek(file, offset) && fread(buf, 1, n, file) == n;
}

static bool parse_fat_volume(FILE *file, uint64_t file_size, uint64_t vol_offset,
                             uint64_t vol_size, bool strict_raw, Volume *v)
{
    memset(v, 0, sizeof(*v));
    if (vol_size < 512u || vol_offset > file_size || vol_size > file_size - vol_offset)
        return false;

    unsigned char boot[64];
    if (!read_at(file, file_size, vol_offset, boot, sizeof(boot)))
        return false;

    unsigned bps = import_le16(boot + 11);
    unsigned spc = boot[13];
    unsigned rsv = import_le16(boot + 14);
    unsigned nfats = boot[16];
    unsigned root_ent = import_le16(boot + 17);
    unsigned tot16 = import_le16(boot + 19);
    unsigned media = boot[21];
    unsigned spf = import_le16(boot + 22);
    unsigned spt = import_le16(boot + 24);
    unsigned heads = import_le16(boot + 26);
    uint32_t tot32 = import_le32(boot + 32);

    if ((bps != 256u && bps != 512u && bps != 1024u) ||
        !spc || spc > 128u || (spc & (spc - 1u)) != 0 ||
        rsv < 1u || nfats < 1u || nfats > 2u || root_ent < 1u || spf < 1u)
        return false;

    uint64_t tot_sec = tot16 ? (uint64_t)tot16 : (uint64_t)tot32;
    if (!tot_sec || tot_sec > vol_size / bps)
        return false;

    if (strict_raw) {
        if ((boot[0] != 0xeb && boot[0] != 0xe9) ||
            rsv > 32u || root_ent < 16u || ((uint64_t)root_ent * 32u) % bps != 0 ||
            media < 0xf0u || spt < 1u || spt > 64u || heads < 1u || heads > 2u ||
            tot_sec * bps != vol_size)
            return false;
    }

    uint64_t fat_offset = vol_offset + (uint64_t)rsv * bps;
    uint64_t fat_bytes = (uint64_t)spf * bps;
    if (!fat_bytes || fat_bytes > MAX_FAT_BYTES)
        return false;
    uint64_t root_offset = fat_offset + (uint64_t)nfats * fat_bytes;
    uint64_t root_bytes = (uint64_t)root_ent * 32u;
    uint64_t root_secs = (root_bytes + bps - 1u) / bps;
    uint64_t data_offset = root_offset + root_secs * bps;
    uint64_t non_data = (uint64_t)rsv + (uint64_t)nfats * spf + root_secs;
    if (tot_sec <= non_data || data_offset >= vol_offset + vol_size)
        return false;
    uint64_t total_clusters = (tot_sec - non_data) / spc;
    if (total_clusters < 2u || total_clusters >= 65525u)
        return false;

    unsigned char *fat = malloc((size_t)fat_bytes);
    if (!fat || !read_at(file, file_size, fat_offset, fat, (size_t)fat_bytes)) {
        free(fat);
        return false;
    }
    if (strict_raw && (fat_bytes < 3u || fat[0] < 0xf0u || fat[1] != 0xffu || fat[2] != 0xffu)) {
        free(fat);
        return false;
    }

    v->volume_offset = vol_offset;
    v->vol_size = tot_sec * bps;
    v->bps = bps;
    v->spc = spc;
    v->fat_offset = fat_offset;
    v->fat_bytes = (size_t)fat_bytes;
    v->root_offset = root_offset;
    v->root_bytes = (size_t)root_bytes;
    v->data_offset = data_offset;
    v->total_clusters = (unsigned)total_clusters;
    v->fat16 = total_clusters >= 4085u;
    v->fat = fat;
    return true;
}

static bool has_seen_offset(const uint64_t *seen, size_t count, uint64_t offset)
{
    for (size_t i = 0; i < count; ++i) {
        if (seen[i] == offset)
            return true;
    }
    return false;
}

static bool open_volumes(FILE *file, uint64_t file_size, Volume vols[MAX_VOLUMES], size_t *out_count)
{
    *out_count = 0;
    if (file_size < 512u)
        return false;

    unsigned char hdr[32];
    if (read_at(file, file_size, 0, hdr, sizeof(hdr))) {
        uint32_t zero = import_le32(hdr + 0);
        uint32_t disk_type = import_le32(hdr + 4);
        uint32_t hdr_size = import_le32(hdr + 8);
        uint32_t data_size = import_le32(hdr + 12);
        uint32_t sec_size = import_le32(hdr + 16);
        uint32_t sectors = import_le32(hdr + 20);
        uint32_t heads = import_le32(hdr + 24);
        uint32_t cyls = import_le32(hdr + 28);

        bool valid_anex = zero == 0 && disk_type <= 0xffffu &&
                          hdr_size >= 32u && hdr_size <= MAX_FDI_HEADER &&
                          data_size > 0 && data_size <= MAX_DISK_DATA &&
                          (uint64_t)hdr_size + (uint64_t)data_size <= file_size &&
                          (sec_size == 256u || sec_size == 512u || sec_size == 1024u) &&
                          sectors >= 1u && sectors <= 255u &&
                          heads >= 1u && heads <= 255u &&
                          cyls >= 1u && cyls <= 65535u;
        if (valid_anex) {
            uint64_t geom = (uint64_t)sec_size * sectors * heads * cyls;
            if (geom > 0 && geom <= data_size) {
                if (parse_fat_volume(file, file_size, hdr_size, data_size, false, &vols[0])) {
                    *out_count = 1;
                    return true;
                }
                uint64_t disk_end = (uint64_t)hdr_size + (uint64_t)data_size;
                uint64_t seen[MAX_VOLUMES];
                size_t seen_count = 0;
                uint64_t pt_off = (uint64_t)hdr_size + sec_size;
                size_t pt_len = (pt_off < disk_end) ? (size_t)((disk_end - pt_off) < 512u ? (disk_end - pt_off) : 512u) : 0;
                unsigned char pt[512];
                if (pt_len >= 32u && read_at(file, file_size, pt_off, pt, pt_len)) {
                    size_t nent = pt_len / 32u;
                    for (size_t i = 0; i < nent && *out_count < MAX_VOLUMES; ++i) {
                        const unsigned char *ent = pt + i * 32u;
                        if (ent[0] == 0 && ent[1] == 0)
                            continue;
                        uint64_t st_s = ent[8];
                        uint64_t st_h = ent[9];
                        uint64_t st_c = import_le16(ent + 10);
                        uint64_t lba = (st_c * heads + st_h) * sectors + st_s;
                        uint64_t part_off = (uint64_t)hdr_size + lba * sec_size;
                        if (part_off <= hdr_size || part_off >= disk_end)
                            continue;
                        if (has_seen_offset(seen, seen_count, part_off))
                            continue;
                        if (seen_count < MAX_VOLUMES)
                            seen[seen_count++] = part_off;
                        if (parse_fat_volume(file, file_size, part_off, disk_end - part_off, false, &vols[*out_count]))
                            (*out_count)++;
                    }
                }
                if (*out_count > 0)
                    return true;

                unsigned char ipl[512];
                if (data_size >= 512u && read_at(file, file_size, hdr_size, ipl, sizeof(ipl)) &&
                    ipl[510] == 0x55 && ipl[511] == 0xaa) {
                    uint64_t visited_ebrs[MAX_VOLUMES];
                    size_t ebr_count = 0;
                    for (size_t i = 0; i < 4u && *out_count < MAX_VOLUMES; ++i) {
                        const unsigned char *ent = ipl + 446u + i * 16u;
                        unsigned ptype = ent[4];
                        if (!ptype)
                            continue;
                        uint64_t lba = import_le32(ent + 8);
                        uint64_t lba_count = import_le32(ent + 12);
                        uint64_t total_disk_secs = (uint64_t)data_size / sec_size;
                        if (!lba || lba >= total_disk_secs)
                            continue;
                        if (ptype == 0x05u || ptype == 0x0fu || ptype == 0x85u) {
                            uint64_t ext_base = lba;
                            uint64_t ext_end = disk_end;
                            if (lba_count && lba_count <= total_disk_secs - lba) {
                                uint64_t cand_end = (uint64_t)hdr_size + (lba + lba_count) * sec_size;
                                if (cand_end < ext_end)
                                    ext_end = cand_end;
                            }
                            uint64_t cur_ebr = ext_base;
                            for (size_t hop = 0; hop < MAX_VOLUMES && *out_count < MAX_VOLUMES; ++hop) {
                                if (cur_ebr >= total_disk_secs)
                                    break;
                                uint64_t ebr_off = (uint64_t)hdr_size + cur_ebr * sec_size;
                                if (ebr_off <= hdr_size || ebr_off + 512u > ext_end ||
                                    has_seen_offset(visited_ebrs, ebr_count, ebr_off))
                                    break;
                                if (ebr_count < MAX_VOLUMES)
                                    visited_ebrs[ebr_count++] = ebr_off;
                                unsigned char ebr[512];
                                if (!read_at(file, file_size, ebr_off, ebr, sizeof(ebr)) ||
                                    ebr[510] != 0x55 || ebr[511] != 0xaa)
                                    break;
                                unsigned log_type = ebr[446u + 4u];
                                uint64_t log_rel = import_le32(ebr + 446u + 8u);
                                if (log_type && log_type != 0x05u && log_type != 0x0fu && log_type != 0x85u &&
                                    log_rel && log_rel < total_disk_secs && cur_ebr < total_disk_secs - log_rel) {
                                    uint64_t log_off = (uint64_t)hdr_size + (cur_ebr + log_rel) * sec_size;
                                    if (log_off > ebr_off && log_off < ext_end &&
                                        !has_seen_offset(seen, seen_count, log_off)) {
                                        if (seen_count < MAX_VOLUMES)
                                            seen[seen_count++] = log_off;
                                        if (parse_fat_volume(file, file_size, log_off, ext_end - log_off, false, &vols[*out_count]))
                                            (*out_count)++;
                                    }
                                }
                                unsigned next_type = ebr[462u + 4u];
                                uint64_t next_rel = import_le32(ebr + 462u + 8u);
                                if ((next_type != 0x05u && next_type != 0x0fu && next_type != 0x85u) ||
                                    !next_rel || next_rel >= total_disk_secs - ext_base)
                                    break;
                                cur_ebr = ext_base + next_rel;
                            }
                        } else {
                            uint64_t part_off = (uint64_t)hdr_size + lba * sec_size;
                            if (part_off <= hdr_size || part_off >= disk_end)
                                continue;
                            if (has_seen_offset(seen, seen_count, part_off))
                                continue;
                            if (seen_count < MAX_VOLUMES)
                                seen[seen_count++] = part_off;
                            if (parse_fat_volume(file, file_size, part_off, disk_end - part_off, false, &vols[*out_count]))
                                (*out_count)++;
                        }
                    }
                }
                if (*out_count > 0)
                    return true;
            }
        }
    }

    if (file_size <= MAX_HDM_DATA &&
        parse_fat_volume(file, file_size, 0, file_size, true, &vols[0])) {
        *out_count = 1;
        return true;
    }
    return false;
}

static unsigned next_cluster(const Volume *v, unsigned c)
{
    if (v->fat16) {
        size_t off = (size_t)c * 2u;
        return off + 2u > v->fat_bytes ? 0xffffu : import_le16(v->fat + off);
    }
    size_t off = ((size_t)c * 3u) / 2u;
    if (off + 2u > v->fat_bytes)
        return 0xfffu;
    unsigned raw = import_le16(v->fat + off);
    return (c & 1u) ? (raw >> 4) : (raw & 0x0fffu);
}

static unsigned char *read_chain(const ExtractState *st, const Volume *v, unsigned start,
                                 uint64_t limit, size_t *out_len)
{
    *out_len = 0;
    uint64_t max_bytes = limit ? limit : (v->vol_size < MAX_DIR_BYTES ? v->vol_size : MAX_DIR_BYTES);
    if (max_bytes > v->vol_size)
        return NULL;
    size_t cluster_bytes = (size_t)v->spc * v->bps;
    unsigned eof = v->fat16 ? 0xfff8u : 0x0ff8u;
    unsigned char *visited = calloc(v->total_clusters + 2u, 1);
    size_t cap = limit ? (size_t)max_bytes : (cluster_bytes < (size_t)max_bytes ? cluster_bytes : (size_t)max_bytes);
    if (!cap)
        cap = 1;
    unsigned char *buf = malloc(cap + 1u);
    if (!visited || !buf) {
        free(visited);
        free(buf);
        return NULL;
    }
    size_t pos = 0;
    unsigned c = start;
    bool ok = true;
    while (c >= 2u && c < eof && pos < (size_t)max_bytes) {
        if (c >= v->total_clusters + 2u || visited[c]) {
            ok = false;
            break;
        }
        visited[c] = 1;
        uint64_t off = v->data_offset + (uint64_t)(c - 2u) * cluster_bytes;
        size_t rem = (size_t)max_bytes - pos;
        size_t n = cluster_bytes < rem ? cluster_bytes : rem;
        if (pos + n > cap) {
            size_t next_cap = cap * 2u;
            if (next_cap < pos + n)
                next_cap = pos + n;
            if (next_cap > (size_t)max_bytes)
                next_cap = (size_t)max_bytes;
            unsigned char *grown = realloc(buf, next_cap + 1u);
            if (!grown) {
                ok = false;
                break;
            }
            buf = grown;
            cap = next_cap;
        }
        if (!read_at(st->file, st->file_size, off, buf + pos, n)) {
            ok = false;
            break;
        }
        pos += n;
        c = next_cluster(v, c);
    }
    free(visited);
    if (!ok) {
        free(buf);
        return NULL;
    }
    *out_len = pos;
    return buf;
}

static bool stream_chain_to_file(const ExtractState *st, const Volume *v, unsigned start,
                                 uint32_t size, const char *path, const char *name,
                                 const ImportCallbacks *cb)
{
    if (size > 0 && start < 2u)
        return false;

    FILE *out = fopen(path, "wbx");
    if (!out)
        return false;
    if (size == 0)
        return fclose(out) == 0;

    const size_t cluster_bytes = (size_t)v->spc * v->bps;
    const size_t chunk_cap = cluster_bytes < 65536u ? cluster_bytes : 65536u;
    const unsigned eof = v->fat16 ? 0xfff8u : 0x0ff8u;
    const size_t visited_bytes = ((size_t)v->total_clusters + 2u + 7u) / 8u;
    unsigned char *visited = calloc(visited_bytes, 1);
    unsigned char *chunk = malloc(chunk_cap);
    if (!visited || !chunk) {
        free(visited);
        free(chunk);
        fclose(out);
        remove(path);
        return false;
    }

    uint32_t pos = 0;
    unsigned c = start;
    bool ok = true;
    while (c >= 2u && c < eof && pos < size) {
        if (c >= v->total_clusters + 2u || (visited[c >> 3] & (1u << (c & 7u)))) {
            ok = false;
            break;
        }
        visited[c >> 3] |= (unsigned char)(1u << (c & 7u));
        uint64_t cluster_off = v->data_offset + (uint64_t)(c - 2u) * cluster_bytes;
        size_t cluster_rem = (size_t)(size - pos);
        if (cluster_rem > cluster_bytes)
            cluster_rem = cluster_bytes;
        size_t in_cluster = 0;
        while (in_cluster < cluster_rem) {
            size_t n = cluster_rem - in_cluster;
            if (n > chunk_cap)
                n = chunk_cap;
            if (!read_at(st->file, st->file_size, cluster_off + in_cluster, chunk, n) ||
                fwrite(chunk, 1, n, out) != n) {
                ok = false;
                break;
            }
            in_cluster += n;
            pos += (uint32_t)n;
            if (!import_update(cb, name, st->extracted_bytes + pos, st->progress_total)) {
                ok = false;
                break;
            }
        }
        if (!ok)
            break;
        c = next_cluster(v, c);
    }

    free(visited);
    free(chunk);
    if (fclose(out) != 0)
        ok = false;
    if (!ok || pos < size) {
        remove(path);
        return false;
    }
    return true;
}

static bool is_dos_boot_file(const char *name)
{
    return !strcasecmp(name, "IO.SYS") || !strcasecmp(name, "MSDOS.SYS") ||
           !strcasecmp(name, "COMMAND.COM") || !strcasecmp(name, "AUTOEXEC.BAT") ||
           !strcasecmp(name, "CONFIG.SYS") || !strcasecmp(name, "DBLSPACE.BIN") ||
           !strcasecmp(name, "DRVSPACE.BIN");
}

static bool decode_83(const unsigned char ent[32], char name[HUB_NAME_SIZE])
{
    unsigned char raw_name[8], raw_ext[3];
    memcpy(raw_name, ent, 8);
    memcpy(raw_ext, ent + 8, 3);
    if (raw_name[0] == 0x05)
        raw_name[0] = 0xe5;
    size_t nlen = 8, elen = 3;
    while (nlen && raw_name[nlen - 1] == ' ') --nlen;
    while (elen && raw_ext[elen - 1] == ' ') --elen;
    if (!nlen)
        return false;

    static const char hex[] = "0123456789abcdef";
    size_t out = 0;
    for (size_t i = 0; i < nlen; ++i) {
        unsigned char c = raw_name[i];
        if (c >= 0x20 && c < 0x7f && c != '/' && c != '\\') {
            if (out + 1 >= HUB_NAME_SIZE) return false;
            name[out++] = (char)c;
        } else {
            if (out + 3 >= HUB_NAME_SIZE) return false;
            name[out++] = '_';
            name[out++] = hex[c >> 4];
            name[out++] = hex[c & 15];
        }
    }
    if (elen) {
        if (out + 1 >= HUB_NAME_SIZE) return false;
        name[out++] = '.';
        for (size_t i = 0; i < elen; ++i) {
            unsigned char c = raw_ext[i];
            if (c >= 0x20 && c < 0x7f && c != '/' && c != '\\') {
                if (out + 1 >= HUB_NAME_SIZE) return false;
                name[out++] = (char)c;
            } else {
                if (out + 3 >= HUB_NAME_SIZE) return false;
                name[out++] = '_';
                name[out++] = hex[c >> 4];
                name[out++] = hex[c & 15];
            }
        }
    }
    name[out] = 0;
    return import_leaf(name);
}

static bool extract_dir(ExtractState *st, const Volume *v, const unsigned char *dir_bytes,
                        size_t dir_len, const char *dest, unsigned depth,
                        unsigned char *visited_dirs, const ImportCallbacks *cb)
{
    if (depth > IMPORT_DEPTH)
        return false;
    for (size_t off = 0; off + 32u <= dir_len; off += 32u) {
        const unsigned char *ent = dir_bytes + off;
        if (ent[0] == 0x00)
            break;
        if (ent[0] == 0xe5)
            continue;
        unsigned attr = ent[11];
        if (attr == 0x0f || (attr & 0x08))
            continue;
        char name[HUB_NAME_SIZE], path[HUB_PATH_SIZE];
        if (!decode_83(ent, name))
            continue;
        bool is_dir = (attr & 0x10) != 0;
        if (!is_dir && depth == 0 && is_dos_boot_file(name))
            continue;
        if (import_skip(name, is_dir))
            continue;
        if (!import_path(path, dest, name))
            return false;
        unsigned start = import_le16(ent + 26);
        uint32_t size = import_le32(ent + 28);
        if (is_dir) {
            if (!import_mkdir(path))
                return false;
            if (start >= 2u) {
                if (start >= v->total_clusters + 2u || visited_dirs[start])
                    return false;
                visited_dirs[start] = 1;
                size_t sub_len = 0;
                unsigned char *sub = read_chain(st, v, start, 0, &sub_len);
                if (!sub)
                    return false;
                bool ok = extract_dir(st, v, sub, sub_len, path, depth + 1, visited_dirs, cb);
                free(sub);
                if (!ok)
                    return false;
            }
        } else {
            if ((uint64_t)size > v->vol_size ||
                (uint64_t)size > st->max_total_extract - st->extracted_bytes)
                return false;
            if (!import_update(cb, name, st->extracted_bytes, st->progress_total))
                return false;
            if (!stream_chain_to_file(st, v, start, size, path, name, cb))
                return false;
            st->extracted_bytes += size;
        }
    }
    return true;
}

bool import_fdi(const char *source, const char *dest, const ImportCallbacks *cb)
{
    ExtractState st;
    memset(&st, 0, sizeof(st));
    st.file = fopen(source, "rb");
    if (!st.file)
        return false;
    struct stat sb;
    if (fstat(fileno(st.file), &sb) || sb.st_size < 512) {
        fclose(st.file);
        return false;
    }
    st.file_size = (uint64_t)sb.st_size;

    Volume vols[MAX_VOLUMES];
    memset(vols, 0, sizeof(vols));
    size_t vol_count = 0;
    bool ok = open_volumes(st.file, st.file_size, vols, &vol_count);
    if (ok) {
        uint64_t total_vol_bytes = 0;
        for (size_t i = 0; i < vol_count; ++i) {
            if (vols[i].vol_size > MAX_DISK_DATA - total_vol_bytes) {
                total_vol_bytes = MAX_DISK_DATA;
                break;
            }
            total_vol_bytes += vols[i].vol_size;
        }
        st.progress_total = total_vol_bytes;
        st.max_total_extract = total_vol_bytes * 2u;

        for (size_t i = 0; ok && i < vol_count; ++i) {
            char target[HUB_PATH_SIZE];
            const char *vol_dest = dest;
            if (vol_count > 1u) {
                char part_name[32];
                snprintf(part_name, sizeof(part_name), "part%zu", i);
                if (!import_path(target, dest, part_name) || !import_mkdir(target)) {
                    ok = false;
                    break;
                }
                vol_dest = target;
            }
            unsigned char *root = malloc(vols[i].root_bytes);
            unsigned char *visited = calloc(vols[i].total_clusters + 2u, 1);
            ok = root && visited &&
                 read_at(st.file, st.file_size, vols[i].root_offset, root, vols[i].root_bytes) &&
                 extract_dir(&st, &vols[i], root, vols[i].root_bytes, vol_dest, 0, visited, cb);
            free(root);
            free(visited);
        }
    }
    for (size_t i = 0; i < vol_count; ++i)
        free(vols[i].fat);
    fclose(st.file);
    return ok;
}
