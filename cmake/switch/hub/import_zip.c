#include "local_import.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#if (defined(__SWITCH__) && (defined(ALICEHUB_SWITCH_HUB) || defined(ALICEHUB_SWITCH_XSYSTEM4))) || \
    (defined(ALICEHUB_LINUX) && (defined(ALICEHUB_HUB_APP) || defined(ALICEHUB_LINUX_XSYSTEM4)))
#define ALICEHUB_USE_UTFSJIS 1
#include "system4/utfsjis.h"
#elif !defined(__SWITCH__)
#include <iconv.h>
#endif

#define ZIP_CHUNK 32768
#define ZIP_RAW_NAME_MAX 1024
#define ZIP_NAME_BUF_SIZE 4096

static bool is_valid_utf8_bytes(const unsigned char *s, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80) {
            ++i;
        } else if (c >= 0xc2 && c <= 0xdf && i + 1 < len && (s[i + 1] & 0xc0) == 0x80) {
            i += 2;
        } else if (c >= 0xe0 && c <= 0xef && i + 2 < len &&
                   (s[i + 1] & 0xc0) == 0x80 && (s[i + 2] & 0xc0) == 0x80 &&
                   !(c == 0xe0 && s[i + 1] < 0xa0) && !(c == 0xed && s[i + 1] >= 0xa0)) {
            i += 3;
        } else if (c >= 0xf0 && c <= 0xf4 && i + 3 < len &&
                   (s[i + 1] & 0xc0) == 0x80 && (s[i + 2] & 0xc0) == 0x80 && (s[i + 3] & 0xc0) == 0x80 &&
                   !(c == 0xf0 && s[i + 1] < 0x90) && !(c == 0xf4 && s[i + 1] >= 0x90)) {
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

static bool utf8_has_kana(const char *s);

static bool is_ascii_letter(unsigned char b)
{
    return (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z');
}

static bool is_cp1252_punct_or_accented(unsigned char b)
{
    return b == 0x85 || (b >= 0x91 && b <= 0x94) || b == 0x96 || b == 0x97 || b == 0x99 ||
           b == 0xa9 || b == 0xae || b == 0xb0 ||
           (b >= 0xc0 && b != 0xd7 && b != 0xf7);
}

static bool is_english_contraction_after_apostrophe(const unsigned char *s, size_t len, size_t idx)
{
    if (idx < 1 || !is_ascii_letter(s[idx - 1]) || idx + 1 >= len)
        return false;
    bool has_two_letters = idx >= 2 && is_ascii_letter(s[idx - 2]);
    bool is_standalone_i = s[idx - 1] == 'I' && (idx == 1 || !is_ascii_letter(s[idx - 2]));
    if (!has_two_letters && !is_standalone_i)
        return false;
    unsigned char n1 = s[idx + 1];
    unsigned char l1 = (n1 >= 'A' && n1 <= 'Z') ? (unsigned char)(n1 + 32) : n1;
    int n2 = idx + 2 < len ? (int)s[idx + 2] : -1;
    int l2 = (n2 >= 'A' && n2 <= 'Z') ? (n2 + 32) : n2;
    int n3 = idx + 3 < len ? (int)s[idx + 3] : -1;
    bool n2_not_letter = n2 < 0 || !is_ascii_letter((unsigned char)n2);
    bool n3_not_letter = n3 < 0 || !is_ascii_letter((unsigned char)n3);
    if (is_standalone_i) {
        if (l1 == 'm' || l1 == 'd')
            return n2_not_letter;
        if (l1 == 'v')
            return l2 == 'e' && n3_not_letter;
        if (l1 == 'l')
            return l2 == 'l' && n3_not_letter;
        return false;
    }
    if (l1 == 's' || l1 == 't' || l1 == 'd' || l1 == 'm')
        return n2_not_letter;
    if (l1 == 'r' || l1 == 'v')
        return l2 == 'e' && n3_not_letter;
    if (l1 == 'l')
        return l2 == 'l' && n3_not_letter;
    return false;
}

static size_t stem_ascii_letters_around(const unsigned char *s, size_t len, size_t idx)
{
    size_t seg_start = idx;
    while (seg_start > 0 && s[seg_start - 1] != '/' && s[seg_start - 1] != '\\')
        --seg_start;
    size_t seg_end = idx;
    while (seg_end < len && s[seg_end] != '/' && s[seg_end] != '\\')
        ++seg_end;
    size_t stem_end = seg_end;
    for (size_t k = seg_end; k > seg_start; --k) {
        if (s[k - 1] == '.') {
            if (k - 1 > seg_start)
                stem_end = k - 1;
            break;
        }
    }
    size_t count = 0;
    for (size_t k = seg_start; k < stem_end; ++k)
        if (is_ascii_letter(s[k]))
            ++count;
    return count;
}

static bool looks_like_cp1252(const unsigned char *s, size_t len, const char *sjis, const char *gbk)
{
    size_t high = 0, ascii_letters = 0;
    bool adj_high = false, all_cp1252 = true, all_strict = true;
    for (size_t i = 0; i < len; ++i) {
        unsigned char b = s[i];
        if (b < 0x80) {
            if (is_ascii_letter(b))
                ++ascii_letters;
            continue;
        }
        ++high;
        int prev = i > 0 ? (int)s[i - 1] : -1;
        int next = i + 1 < len ? (int)s[i + 1] : -1;
        if (prev >= 0x80 || next >= 0x80) {
            adj_high = true;
            all_cp1252 = false;
        }
        if (!is_cp1252_punct_or_accented(b))
            all_cp1252 = false;
        bool byte_ok;
        if (b >= 0x80 && b <= 0x9f) {
            if (next >= 0x40)
                byte_ok = b == 0x92 && is_english_contraction_after_apostrophe(s, len, i);
            else
                byte_ok = is_cp1252_punct_or_accented(b);
        } else if (b >= 0xe0 && b <= 0xef) {
            size_t stem = stem_ascii_letters_around(s, len, i);
            bool next_ok = next < 0 || (next >= 'a' && next <= 'z') || next == ' ' ||
                           next == '.' || next == '-' || next == '_' || next == '/' || next == '\\';
            byte_ok = next_ok && stem >= 2 && (
                (prev >= 0 && is_ascii_letter((unsigned char)prev)) ||
                (next >= 'a' && next <= 'z' && i + 2 < len && is_ascii_letter(s[i + 2]))
            );
        } else {
            size_t stem = stem_ascii_letters_around(s, len, i);
            byte_ok = is_cp1252_punct_or_accented(b) && stem >= 2 && (
                (prev >= 0 && is_ascii_letter((unsigned char)prev)) ||
                (next >= 'a' && next <= 'z' && (prev < 0 || prev == ' ' || prev == '/' || prev == '\\' || prev == '-' || prev == '_'))
            );
        }
        if (!byte_ok)
            all_strict = false;
    }
    if (!high)
        return false;
    if (!sjis && !gbk)
        return all_cp1252 || (ascii_letters >= 2 && !adj_high);
    if (!adj_high && all_cp1252 && all_strict && ascii_letters >= 2)
        return !sjis || !utf8_has_kana(sjis);
    return false;
}

static bool cp1252_to_utf8_buf(const unsigned char *s, size_t len, char *out, size_t out_cap)
{
    static const uint16_t map80[32] = {
        0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
        0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
        0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
        0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178,
    };
    size_t pos = 0;
    for (size_t i = 0; i < len; ++i) {
        uint32_t cp = s[i] < 0x80 ? s[i] : (s[i] < 0xa0 ? map80[s[i] - 0x80] : s[i]);
        if (cp < 0x80) {
            if (pos + 1 >= out_cap) return false;
            out[pos++] = (char)cp;
        } else if (cp < 0x800) {
            if (pos + 2 >= out_cap) return false;
            out[pos++] = (char)(0xc0 | (cp >> 6));
            out[pos++] = (char)(0x80 | (cp & 0x3f));
        } else {
            if (pos + 3 >= out_cap) return false;
            out[pos++] = (char)(0xe0 | (cp >> 12));
            out[pos++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            out[pos++] = (char)(0x80 | (cp & 0x3f));
        }
    }
    out[pos] = '\0';
    return true;
}

static bool cjk_to_utf8_buf(const char *raw, size_t len, bool gbk, char *out, size_t out_cap)
{
#ifdef ALICEHUB_USE_UTFSJIS
    bool valid = false;
    char *converted = cjk2utf_strict_buf(raw, len, gbk, out, out_cap, &valid);
    if (converted != out) {
        valid = valid && strlen(converted) < out_cap;
        if (valid)
            strcpy(out, converted);
        free(converted);
    }
    return valid;
#elif !defined(__SWITCH__)
    iconv_t cvt = iconv_open("UTF-8", gbk ? "GBK" : "CP932");
    if (cvt == (iconv_t)-1)
        return false;
    char *in = (char *)raw;
    char *dst = out;
    size_t in_left = len, out_left = out_cap - 1;
    bool ok = iconv(cvt, &in, &in_left, &dst, &out_left) != (size_t)-1 && in_left == 0;
    *dst = '\0';
    iconv_close(cvt);
    return ok;
#else
    (void)raw; (void)len; (void)gbk; (void)out; (void)out_cap;
    return false;
#endif
}

static bool utf8_has_kana(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        if (p[0] == 0xe3 && (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80) {
            uint32_t cp = ((uint32_t)(p[0] & 0x0f) << 12) | ((uint32_t)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
            if ((cp >= 0x3041 && cp <= 0x309f) || (cp >= 0x30a1 && cp <= 0x30ff))
                return true;
            p += 3;
        } else {
            ++p;
        }
    }
    return false;
}

static void normalize_slashes(char *s)
{
    for (char *p = s; *p; ++p)
        if (*p == '\\')
            *p = '/';
}

static bool decode_zip_name_buf(const char *raw, size_t len, bool utf8_flag, char *out, size_t out_cap)
{
    (void)utf8_flag;
    if (!len || !out_cap || len >= out_cap)
        return false;
    if (is_valid_utf8_bytes((const unsigned char *)raw, len)) {
        memcpy(out, raw, len);
        out[len] = '\0';
    } else {
        char sjis_stack[HUB_PATH_SIZE], gbk_stack[HUB_PATH_SIZE];
        bool use_stack = out_cap <= sizeof(sjis_stack) || len <= (sizeof(sjis_stack) - 1) / 3;
        size_t tmp_cap = use_stack ? (out_cap < sizeof(sjis_stack) ? out_cap : sizeof(sjis_stack)) : out_cap;
        char *sjis = use_stack ? sjis_stack : malloc(tmp_cap);
        char *gbk = use_stack ? gbk_stack : malloc(tmp_cap);
        if (!sjis || !gbk) {
            if (sjis != sjis_stack) free(sjis);
            if (gbk != gbk_stack) free(gbk);
            return false;
        }
        bool ok = true;
        bool ok_sjis = cjk_to_utf8_buf(raw, len, false, sjis, tmp_cap);
        bool ok_gbk = cjk_to_utf8_buf(raw, len, true, gbk, tmp_cap);
        if (looks_like_cp1252((const unsigned char *)raw, len, ok_sjis ? sjis : NULL, ok_gbk ? gbk : NULL)) {
            ok = cp1252_to_utf8_buf((const unsigned char *)raw, len, out, out_cap);
        } else if (ok_sjis && !ok_gbk) {
            strcpy(out, sjis);
        } else if (ok_gbk && !ok_sjis) {
            strcpy(out, gbk);
        } else if (ok_sjis && ok_gbk) {
            size_t gb2312_pairs = 0;
            for (size_t i = 0; i < len; ) {
                unsigned char a = (unsigned char)raw[i];
                if (a < 0x80) { ++i; continue; }
                if (i + 1 < len) {
                    unsigned char b = (unsigned char)raw[i + 1];
                    if (a >= 0xb0 && a <= 0xf7 && b >= 0xa1 && b <= 0xfe)
                        ++gb2312_pairs;
                    i += 2;
                } else {
                    break;
                }
            }
            strcpy(out, (gb2312_pairs > 0 && !utf8_has_kana(sjis)) ? gbk : sjis);
        } else {
            ok = cp1252_to_utf8_buf((const unsigned char *)raw, len, out, out_cap);
        }
        if (sjis != sjis_stack) free(sjis);
        if (gbk != gbk_stack) free(gbk);
        if (!ok)
            return false;
    }
    normalize_slashes(out);
    return true;
}

bool import_decode_archive_name(const char *raw, size_t len, bool utf8_flag, char out[HUB_PATH_SIZE])
{
    return decode_zip_name_buf(raw, len, utf8_flag, out, HUB_PATH_SIZE);
}

static uint64_t le64(const unsigned char *p)
{
    return import_le32(p) | (uint64_t)import_le32(p + 4) << 32;
}

static bool at(ImportReader *f, uint64_t pos, void *buf, size_t n)
{
    return import_reader_seek(f, pos) && import_reader_read(f, buf, n);
}

static bool central_directory(ImportReader *f, uint64_t size, uint64_t *start, uint64_t *end,
                              uint64_t *count)
{
    size_t n = size < 65557 ? size : 65557;
    if (n < 22)
        return false;
    unsigned char *tail = malloc(n);
    if (!tail)
        return false;
    bool ok = false;
    if (!at(f, size - n, tail, n))
        goto done;
    for (size_t i = n - 22 + 1; i-- > 0;) {
        const unsigned char *p = tail + i;
        if (import_le32(p) != 0x06054b50 || i + 22 + import_le16(p + 20) != n)
            continue;
        uint16_t disk_num = import_le16(p + 4);
        uint16_t cd_disk = import_le16(p + 6);
        uint16_t disk_entries = import_le16(p + 8);
        uint64_t limit = size - n + i, length = import_le32(p + 12);
        *start = import_le32(p + 16);
        *count = import_le16(p + 10);
        bool need_zip64 = *count == UINT16_MAX || *start == UINT32_MAX || length == UINT32_MAX ||
                          disk_num == UINT16_MAX || cd_disk == UINT16_MAX || disk_entries == UINT16_MAX;
        if (need_zip64) {
            unsigned char locator[20], zip64[56];
            if (limit < sizeof(locator) || !at(f, limit - sizeof(locator), locator, sizeof(locator)) ||
                import_le32(locator) != 0x07064b50 || import_le32(locator + 4) != 0)
                break;
            uint32_t total_disks = import_le32(locator + 16);
            if (total_disks != 1 && total_disks != 0)
                break;
            uint64_t record = le64(locator + 8);
            if (record > limit - sizeof(locator) || limit - sizeof(locator) - record < sizeof(zip64) ||
                !at(f, record, zip64, sizeof(zip64)) || import_le32(zip64) != 0x06064b50 ||
                import_le32(zip64 + 16) != 0 || import_le32(zip64 + 20) != 0 ||
                le64(zip64 + 24) != le64(zip64 + 32))
                break;
            limit = record;
            *count = le64(zip64 + 32);
            length = le64(zip64 + 40);
            *start = le64(zip64 + 48);
        } else if (disk_num != 0 || cd_disk != 0 || disk_entries != *count) {
            break;
        }
        if (*start > limit || length > limit - *start || *count > length / 46)
            break;
        *end = *start + length;
        ok = true;
        break;
    }
done:
    free(tail);
    return ok;
}

static bool parse_extra_fields(ImportReader *f, size_t length, bool parse_zip64,
                               uint64_t *size, uint64_t *packed,
                               uint64_t *offset, uint32_t *disk_start,
                               const char *raw_name, size_t raw_name_len,
                               char *unicode_name, size_t unicode_cap, bool *has_unicode)
{
    if (has_unicode)
        *has_unicode = false;
    bool need_size = parse_zip64 && *size == UINT32_MAX;
    bool need_packed = parse_zip64 && *packed == UINT32_MAX;
    bool need_offset = parse_zip64 && *offset == UINT32_MAX;
    bool need_disk = parse_zip64 && *disk_start == UINT16_MAX;
    bool need_zip64 = need_size || need_packed || need_offset || need_disk;
    bool found_zip64 = !need_zip64;
    size_t expected = (need_size ? 8 : 0) + (need_packed ? 8 : 0) +
                      (need_offset ? 8 : 0) + (need_disk ? 4 : 0);
    bool want_unicode = raw_name && unicode_name && unicode_cap > 1 && has_unicode && raw_name_len <= (size_t)UINT_MAX;
    uint32_t raw_crc = want_unicode ? crc32(0, (const unsigned char *)raw_name, (uInt)raw_name_len) : 0;
    unsigned char field[4], buf[28];
    while (length >= 4) {
        if (!import_reader_read(f, field, 4))
            return false;
        length -= 4;
        uint16_t id = import_le16(field);
        size_t n = import_le16(field + 2);
        if (n > length)
            return found_zip64;
        if (id == 1 && need_zip64) {
            if (found_zip64)
                return false;
            if (n == expected) {
                if (!import_reader_read(f, buf, n))
                    return false;
                size_t pos = 0;
                if (need_size) {
                    *size = le64(buf + pos);
                    pos += 8;
                }
                if (need_packed) {
                    *packed = le64(buf + pos);
                    pos += 8;
                }
                if (need_offset) {
                    *offset = le64(buf + pos);
                    pos += 8;
                }
                if (need_disk)
                    *disk_start = import_le32(buf + pos);
                found_zip64 = true;
                length -= n;
                continue;
            }
            if ((n == 24 && !need_disk) || n == 28) {
                if (!import_reader_read(f, buf, n))
                    return false;
                uint64_t full_size = le64(buf);
                uint64_t full_packed = le64(buf + 8);
                uint64_t full_offset = le64(buf + 16);
                uint32_t full_disk = n == 28 ? import_le32(buf + 24) : *disk_start;
                if ((!need_size && full_size != *size) ||
                    (!need_packed && full_packed != *packed) ||
                    (!need_offset && full_offset != *offset) ||
                    (n == 28 && !need_disk && full_disk != *disk_start))
                    return false;
                if (need_size) *size = full_size;
                if (need_packed) *packed = full_packed;
                if (need_offset) *offset = full_offset;
                if (need_disk) *disk_start = full_disk;
                found_zip64 = true;
                length -= n;
                continue;
            }
            if (n == 16 && !need_offset && !need_disk) {
                if (!import_reader_read(f, buf, n))
                    return false;
                uint64_t full_size = le64(buf);
                uint64_t full_packed = le64(buf + 8);
                if ((!need_size && full_size != *size) ||
                    (!need_packed && full_packed != *packed))
                    return false;
                if (need_size) *size = full_size;
                if (need_packed) *packed = full_packed;
                found_zip64 = true;
                length -= n;
                continue;
            }
            return false;
        }
        if (id == 0x7075 && want_unicode && !*has_unicode && n > 5 && n - 5 < unicode_cap) {
            unsigned char hdr[5];
            size_t uname_len = n - 5;
            if (!import_reader_read(f, hdr, sizeof(hdr)) ||
                !import_reader_read(f, unicode_name, uname_len))
                return false;
            if (hdr[0] == 1 && import_le32(hdr + 1) == raw_crc &&
                !memchr(unicode_name, 0, uname_len) &&
                is_valid_utf8_bytes((const unsigned char *)unicode_name, uname_len)) {
                unicode_name[uname_len] = '\0';
                normalize_slashes(unicode_name);
                *has_unicode = true;
            } else {
                unicode_name[0] = '\0';
            }
            length -= n;
            continue;
        }
        if (!import_reader_skip(f, n))
            return false;
        length -= n;
    }
    return found_zip64;
}

static bool suffix_n(const char *name, size_t len, const char *suffix)
{
    size_t b = strlen(suffix);
    return len >= b && !strncasecmp(name + len - b, suffix, b);
}

static bool is_excluded_aux_dir(const char *seg)
{
    static const char *const names[] = {
        "backup", "backdata", "patchcn", "patchwm", "补丁", "汉化补丁", "备份", "备份文件",
        "広告", "广告", "原版有码备份", "无码补丁备份", "汉化补丁备份", "特典相关", "全CG存档", "解答集"
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i)
        if (!strcasecmp(seg, names[i]))
            return true;
    return false;
}

static bool is_auxiliary_non_game_file(const char *name, size_t len)
{
    while (len > 0 && (name[len - 1] == ' ' || name[len - 1] == '.'))
        --len;
    static const char *const aux_ext[] = {
        ".txt", ".md", ".rtf", ".pdf", ".doc", ".docx", ".xls", ".xlsx",
        ".ppt", ".pptx", ".chm", ".htm", ".html", ".mht", ".mhtml",
        ".nfo", ".diz", ".log", ".url", ".webloc", ".desktop", ".torrent",
        ".sfv", ".md5", ".sha1", ".sha256", ".rar", ".7z", ".tar", ".gz",
        ".bz2", ".xz", ".msi", ".cab", ".bak", ".old", ".orig", ".tmp",
        ".asd", ".sav"
    };
    for (size_t i = 0; i < sizeof(aux_ext) / sizeof(*aux_ext); ++i)
        if (suffix_n(name, len, aux_ext[i]))
            return true;
    if (suffix_n(name, len, ".exe") && !(len == 9 && !strncasecmp(name, "alice.exe", 9)))
        return true;
    return false;
}

static bool segment_has_security_violation(const char *seg)
{
    for (const unsigned char *p = (const unsigned char *)seg; *p; ++p)
        if (*p < 32 || *p == 127 || *p == ':' || *p == '\\')
            return true;
    return false;
}

static bool is_fs_name_error(int err)
{
    return err == EINVAL || err == ENAMETOOLONG || err == EILSEQ;
}

static bool zip_check_hard_skip(char *name, bool directory, bool *hard_skip)
{
    size_t depth = 0;
    *hard_skip = false;
    for (char *p = name; ; ) {
        char *slash = strchr(p, '/');
        if (slash)
            *slash = 0;
        bool last = !slash || !slash[1];
        if (!strcmp(p, ".")) {
            if (slash) *slash = '/';
            if (last) break;
            p = slash + 1;
            continue;
        }
        if (!*p || !strcmp(p, "..") || ++depth > IMPORT_DEPTH) {
            if (slash) *slash = '/';
            return false;
        }
        if (!strcasecmp(p, "__MACOSX") || !strcasecmp(p, ".DS_Store") ||
            import_skip(p, !last || directory))
            *hard_skip = true;
        if (slash) *slash = '/';
        if (last) break;
        p = slash + 1;
    }
    return true;
}

static bool zip_path(const char *dest, char *name, bool directory, char path[HUB_PATH_SIZE],
                     bool *skip, bool *soft_skip, bool *aux_out)
{
    char clean[HUB_PATH_SIZE];
    size_t depth = 0, clean_len = 0, leaf_len = 0;
    const char *leaf_start = NULL;
    bool in_excluded_dir = false, fat_quirk = false;
    *skip = false;
    *soft_skip = false;
    *aux_out = false;
    errno = 0;
    for (char *p = name; ; ) {
        char *slash = strchr(p, '/');
        if (slash)
            *slash = 0;
        bool last = !slash || !slash[1];
        if (!strcmp(p, ".")) {
            if (slash) *slash = '/';
            if (last) break;
            p = slash + 1;
            continue;
        }
        if (!*p || !strcmp(p, "..") || ++depth > IMPORT_DEPTH) {
            if (slash) *slash = '/';
            return false;
        }
        size_t part_len = strlen(p);
        leaf_start = p;
        leaf_len = part_len;
        if ((!last || directory) && is_excluded_aux_dir(p))
            in_excluded_dir = true;
        if (!strcasecmp(p, "__MACOSX") || !strcasecmp(p, ".DS_Store") ||
            import_skip(p, !last || directory)) {
            *skip = true;
        } else if (!*skip) {
            if (segment_has_security_violation(p)) {
                if (slash) *slash = '/';
                return false;
            }
            if (!import_leaf(p)) {
                fat_quirk = true;
            } else if (!fat_quirk) {
                if (clean_len + (clean_len ? 1 : 0) + part_len >= sizeof(clean)) {
                    fat_quirk = true;
                } else {
                    if (clean_len)
                        clean[clean_len++] = '/';
                    memcpy(clean + clean_len, p, part_len);
                    clean_len += part_len;
                }
            }
        }
        if (slash) *slash = '/';
        if (last) break;
        p = slash + 1;
    }
    clean[clean_len] = '\0';
    if (*skip)
        return true;
    bool aux_skippable = directory || in_excluded_dir ||
                         (!directory && leaf_start && is_auxiliary_non_game_file(leaf_start, leaf_len));
    *aux_out = aux_skippable;
    if (!fat_quirk) {
        if (!clean_len) {
            if (directory) {
                *skip = true;
                return true;
            }
            return false;
        }
        if (!import_path(path, dest, clean))
            fat_quirk = true;
    }
    if (fat_quirk) {
        if (aux_skippable) {
            *soft_skip = true;
            return true;
        }
        return false;
    }
    for (char *p = path + strlen(dest) + 1; (p = strchr(p, '/')); ++p) {
        *p = 0;
        errno = 0;
        bool ok = import_mkdir(path);
        int err = errno;
        *p = '/';
        if (!ok) {
            if (aux_skippable && is_fs_name_error(err)) {
                *soft_skip = true;
                return true;
            }
            errno = err;
            return false;
        }
    }
    if (directory) {
        errno = 0;
        if (!import_mkdir(path)) {
            int err = errno;
            if (aux_skippable && is_fs_name_error(err)) {
                *soft_skip = true;
                return true;
            }
            errno = err;
            return false;
        }
    }
    return true;
}

static bool extract(ImportReader *f, const char *path, const char *detail_name, uint64_t packed, uint64_t size,
                    unsigned method, uint32_t crc, unsigned char *buffer,
                    const ImportCallbacks *cb, uint64_t offset, uint64_t total,
                    bool *open_failed)
{
    if (open_failed)
        *open_failed = false;
    FILE *out = NULL;
    if (path) {
        uint64_t existing_size = 0;
        if (import_file_size(path, &existing_size)) {
            if (unlink(path) != 0)
                return false;
        }
        errno = 0;
        out = fopen(path, "wbx");
        if (!out) {
            if (open_failed)
                *open_failed = true;
            return false;
        }
    }
    const char *progress_detail = path ? path : (detail_name ? detail_name : "");
    unsigned char *output = buffer + ZIP_CHUNK;
    z_stream stream = {0};
    uint32_t actual = crc32(0, Z_NULL, 0);
    uint64_t written = 0;
    bool ready = method == 8 && inflateInit2(&stream, -MAX_WBITS) == Z_OK;
    bool ok = false;
    int status = Z_OK;
    int fail_errno = 0;
    if (method == 8 && !ready)
        goto done;
    while (packed || stream.avail_in || (method == 8 && status != Z_STREAM_END)) {
        if (!stream.avail_in && packed) {
            size_t n = packed < ZIP_CHUNK ? (size_t)packed : ZIP_CHUNK;
            if (!import_reader_read(f, buffer, n))
                goto done;
            packed -= n;
            offset += n;
            stream.next_in = buffer;
            stream.avail_in = n;
        }
        size_t n;
        const unsigned char *bytes;
        if (method == 8) {
            stream.next_out = output;
            stream.avail_out = ZIP_CHUNK;
            status = inflate(&stream, Z_NO_FLUSH);
            if (status != Z_OK && status != Z_STREAM_END)
                goto done;
            n = ZIP_CHUNK - stream.avail_out;
            bytes = output;
        } else {
            n = stream.avail_in;
            stream.avail_in = 0;
            bytes = buffer;
        }
        if (n > size - written)
            goto done;
        if (out) {
            errno = 0;
            if (fwrite(bytes, 1, n, out) != n) {
                fail_errno = errno ? errno : EIO;
                goto done;
            }
        }
        if (!import_update(cb, progress_detail, offset, total))
            goto done;
        written += n;
        actual = crc32(actual, bytes, n);
        if (status == Z_STREAM_END)
            break;
    }
    ok = !packed && !stream.avail_in && written == size && actual == crc;
done:
    if (ready) inflateEnd(&stream);
    if (out) {
        errno = 0;
        if (fclose(out)) {
            if (!fail_errno)
                fail_errno = errno ? errno : EIO;
            ok = false;
        }
    }
    if (!ok)
        errno = fail_errno;
    return ok;
}

typedef struct {
    char raw_name[ZIP_RAW_NAME_MAX];
    char raw_local_name[ZIP_RAW_NAME_MAX];
    char name[ZIP_NAME_BUF_SIZE];
    char local_name[ZIP_NAME_BUF_SIZE];
    char fallback[ZIP_NAME_BUF_SIZE];
} ZipScratch;

bool import_zip(const char *source, const char *dest, const ImportCallbacks *cb)
{
    ImportReader reader;
    if (!import_reader_open(&reader, source))
        return false;
    ImportReader *f = &reader;
    unsigned char *buffer = malloc(2 * ZIP_CHUNK);
    ZipScratch *scratch = malloc(sizeof(*scratch));
    uint64_t pos, end, count;
    bool ok = false;
    int fail_errno = 0;
    if (!buffer || !scratch ||
        !central_directory(f, f->size, &pos, &end, &count))
        goto done;
    const uint64_t start = pos;
    for (uint64_t i = 0; i < count; ++i) {
        unsigned char h[46], local[30];
        char path[HUB_PATH_SIZE];
        if (!import_update(cb, source, i, count) || end - pos < sizeof(h) ||
            !at(f, pos, h, sizeof(h)) || import_le32(h) != 0x02014b50)
            goto done;
        size_t n = import_le16(h + 28), extra = import_le16(h + 30);
        size_t record = sizeof(h) + n + extra + import_le16(h + 32);
        unsigned flags = import_le16(h + 8), method = import_le16(h + 10);
        uint64_t size = import_le32(h + 24), packed = import_le32(h + 20), offset = import_le32(h + 42);
        uint32_t disk_start = import_le16(h + 34);
        if (!n || n >= sizeof(scratch->raw_name) || record > end - pos ||
            (disk_start != 0 && disk_start != UINT16_MAX) ||
            !import_reader_read(f, scratch->raw_name, n) || memchr(scratch->raw_name, 0, n))
            goto done;
        bool has_cd_unicode = false;
        if (!parse_extra_fields(f, extra, true, &size, &packed, &offset, &disk_start,
                                scratch->raw_name, n, scratch->name, sizeof(scratch->name), &has_cd_unicode) ||
            disk_start != 0)
            goto done;
        if (!has_cd_unicode &&
            !decode_zip_name_buf(scratch->raw_name, n, (flags & 0x0800) != 0,
                                 scratch->name, sizeof(scratch->name)))
            goto done;
        pos += record;
        size_t name_len = strlen(scratch->name);
        unsigned mode = h[5] == 3 ? (import_le32(h + 38) >> 16) & 0170000 : 0;
        bool directory = (name_len > 0 && scratch->name[name_len - 1] == '/') || mode == 0040000;
        bool hard_skip = false;
        if (!zip_check_hard_skip(scratch->name, directory, &hard_skip))
            goto done;
        if (hard_skip)
            continue;
        if (mode && mode != 0100000 && mode != 0040000)
            goto done;
        if (directory) {
            if (!has_cd_unicode && offset <= start && start - offset >= sizeof(local) &&
                at(f, offset, local, sizeof(local)) && import_le32(local) == 0x04034b50) {
                unsigned local_flags = import_le16(local + 6);
                size_t local_n = import_le16(local + 26);
                size_t local_extra = import_le16(local + 28);
                if (local_n && local_n < sizeof(scratch->raw_local_name) &&
                    local_extra > 0 &&
                    start - offset - sizeof(local) >= local_n &&
                    start - offset - sizeof(local) - local_n >= local_extra &&
                    import_reader_read(f, scratch->raw_local_name, local_n) &&
                    !memchr(scratch->raw_local_name, 0, local_n)) {
                    bool has_local_unicode = false;
                    if (parse_extra_fields(f, local_extra, false, NULL, NULL, NULL, NULL,
                                           scratch->raw_local_name, local_n,
                                           scratch->local_name, sizeof(scratch->local_name),
                                           &has_local_unicode) &&
                        has_local_unicode &&
                        decode_zip_name_buf(scratch->raw_local_name, local_n,
                                            (local_flags & 0x0800) != 0,
                                            scratch->fallback, sizeof(scratch->fallback)) &&
                        !strcmp(scratch->name, scratch->fallback)) {
                        strcpy(scratch->name, scratch->local_name);
                    }
                }
            }
            bool skip = false, soft_skip = false, aux_skippable = false;
            if (!zip_path(dest, scratch->name, true, path, &skip, &soft_skip, &aux_skippable)) {
                fail_errno = errno;
                goto done;
            }
            continue;
        }
        if ((flags & 0x2041) || (method != 0 && method != 8) || (method == 0 && packed != size) ||
            offset > start || start - offset < sizeof(local) ||
            !at(f, offset, local, sizeof(local)) || import_le32(local) != 0x04034b50)
            goto done;
        unsigned local_flags = import_le16(local + 6);
        size_t local_n = import_le16(local + 26);
        size_t local_extra = import_le16(local + 28);
        if ((local_flags & 0x2041) || (local_flags & ~0x080eU) != (flags & ~0x080eU) ||
            import_le16(local + 8) != method || !local_n || local_n >= sizeof(scratch->raw_local_name) ||
            start - offset - sizeof(local) < local_n ||
            start - offset - sizeof(local) - local_n < local_extra ||
            !import_reader_read(f, scratch->raw_local_name, local_n) ||
            memchr(scratch->raw_local_name, 0, local_n))
            goto done;
        bool has_local_unicode = false;
        if (local_extra > 0 &&
            !parse_extra_fields(f, local_extra, false, NULL, NULL, NULL, NULL,
                                scratch->raw_local_name, local_n,
                                scratch->local_name, sizeof(scratch->local_name), &has_local_unicode))
            goto done;
        if (!has_local_unicode &&
            !decode_zip_name_buf(scratch->raw_local_name, local_n, (local_flags & 0x0800) != 0,
                                 scratch->local_name, sizeof(scratch->local_name)))
            goto done;
        offset += sizeof(local) + local_n + local_extra;
        bool names_match = !strcmp(scratch->name, scratch->local_name);
        if (!names_match && has_cd_unicode && !has_local_unicode) {
            if (decode_zip_name_buf(scratch->raw_name, n, (flags & 0x0800) != 0,
                                    scratch->fallback, sizeof(scratch->fallback)) &&
                !strcmp(scratch->fallback, scratch->local_name))
                names_match = true;
        } else if (!names_match && !has_cd_unicode && has_local_unicode) {
            if (decode_zip_name_buf(scratch->raw_local_name, local_n, (local_flags & 0x0800) != 0,
                                    scratch->fallback, sizeof(scratch->fallback)) &&
                !strcmp(scratch->name, scratch->fallback)) {
                size_t ulen = strlen(scratch->local_name);
                if (!ulen || scratch->local_name[ulen - 1] == '/')
                    goto done;
                strcpy(scratch->name, scratch->local_name);
                names_match = true;
            }
        }
        if (!names_match || offset > start || packed > start - offset)
            goto done;
        bool skip = false, soft_skip = false, aux_skippable = false;
        if (!zip_path(dest, scratch->name, false, path, &skip, &soft_skip, &aux_skippable)) {
            fail_errno = errno;
            goto done;
        }
        if (skip)
            continue;
        if (!import_reader_seek(f, offset))
            goto done;
        uint32_t expected_crc = import_le32(h + 16);
        if (soft_skip) {
            if (!extract(f, NULL, scratch->name, packed, size, method, expected_crc, buffer, cb, 0, 0, NULL)) {
                fail_errno = errno;
                goto done;
            }
            continue;
        }
        bool open_failed = false;
        if (!extract(f, path, scratch->name, packed, size, method, expected_crc, buffer, cb, 0, 0, &open_failed)) {
            if (open_failed && aux_skippable && is_fs_name_error(errno)) {
                if (!import_reader_seek(f, offset) ||
                    !extract(f, NULL, scratch->name, packed, size, method, expected_crc, buffer, cb, 0, 0, NULL)) {
                    fail_errno = errno;
                    goto done;
                }
                continue;
            }
            fail_errno = errno;
            goto done;
        }
    }
    ok = pos == end;
done:
    free(scratch);
    free(buffer);
    import_reader_close(f);
    if (!ok)
        errno = fail_errno;
    return ok;
}
