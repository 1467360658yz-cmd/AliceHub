#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "archive_ohos.h"

#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC visibility push(hidden)
#endif
#include "system4/s2utbl.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC visibility pop
#endif
#include "gbk_table.h"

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

/* Extra GB18030 2-byte non-PUA entries beyond gbk_table.h (sorted by code) */
static const struct { uint16_t code; uint16_t cp; } g_gb18030_2b_extras[81] = {
    {0xA2E3, 0x20AC}, {0xA8BF, 0x01F9}, {0xA989, 0x303E}, {0xA98A, 0x2FF0}, {0xA98B, 0x2FF1}, {0xA98C, 0x2FF2},
    {0xA98D, 0x2FF3}, {0xA98E, 0x2FF4}, {0xA98F, 0x2FF5}, {0xA990, 0x2FF6}, {0xA991, 0x2FF7}, {0xA992, 0x2FF8},
    {0xA993, 0x2FF9}, {0xA994, 0x2FFA}, {0xA995, 0x2FFB}, {0xFE50, 0x2E81}, {0xFE54, 0x2E84}, {0xFE55, 0x3473},
    {0xFE56, 0x3447}, {0xFE57, 0x2E88}, {0xFE58, 0x2E8B}, {0xFE5A, 0x359E}, {0xFE5B, 0x361A}, {0xFE5C, 0x360E},
    {0xFE5D, 0x2E8C}, {0xFE5E, 0x2E97}, {0xFE5F, 0x396E}, {0xFE60, 0x3918}, {0xFE62, 0x39CF}, {0xFE63, 0x39DF},
    {0xFE64, 0x3A73}, {0xFE65, 0x39D0}, {0xFE68, 0x3B4E}, {0xFE69, 0x3C6E}, {0xFE6A, 0x3CE0}, {0xFE6B, 0x2EA7},
    {0xFE6E, 0x2EAA}, {0xFE6F, 0x4056}, {0xFE70, 0x415F}, {0xFE71, 0x2EAE}, {0xFE72, 0x4337}, {0xFE73, 0x2EB3},
    {0xFE74, 0x2EB6}, {0xFE75, 0x2EB7}, {0xFE77, 0x43B1}, {0xFE78, 0x43AC}, {0xFE79, 0x2EBB}, {0xFE7A, 0x43DD},
    {0xFE7B, 0x44D6}, {0xFE7C, 0x4661}, {0xFE7D, 0x464C}, {0xFE80, 0x4723}, {0xFE81, 0x4729}, {0xFE82, 0x477C},
    {0xFE83, 0x478D}, {0xFE84, 0x2ECA}, {0xFE85, 0x4947}, {0xFE86, 0x497A}, {0xFE87, 0x497D}, {0xFE88, 0x4982},
    {0xFE89, 0x4983}, {0xFE8A, 0x4985}, {0xFE8B, 0x4986}, {0xFE8C, 0x499F}, {0xFE8D, 0x499B}, {0xFE8E, 0x49B7},
    {0xFE8F, 0x49B6}, {0xFE92, 0x4CA3}, {0xFE93, 0x4C9F}, {0xFE94, 0x4CA0}, {0xFE95, 0x4CA1}, {0xFE96, 0x4C77},
    {0xFE97, 0x4CA2}, {0xFE98, 0x4D13}, {0xFE99, 0x4D14}, {0xFE9A, 0x4D15}, {0xFE9B, 0x4D16}, {0xFE9C, 0x4D17},
    {0xFE9D, 0x4D18}, {0xFE9E, 0x4D19}, {0xFE9F, 0x4DAE},
};

/* GB18030 4-byte BMP ranges (linear ptr 0..39419, zero gaps) */
static const struct { uint16_t ptr; uint16_t cp; } g_gb18030_4b_bmp_ranges[206] = {
    {0U, 0x0080}, {36U, 0x00A5}, {38U, 0x00A9}, {45U, 0x00B2}, {50U, 0x00B8}, {81U, 0x00D8},
    {89U, 0x00E2}, {95U, 0x00EB}, {96U, 0x00EE}, {100U, 0x00F4}, {103U, 0x00F8}, {104U, 0x00FB},
    {105U, 0x00FD}, {109U, 0x0102}, {126U, 0x0114}, {133U, 0x011C}, {148U, 0x012C}, {172U, 0x0145},
    {175U, 0x0149}, {179U, 0x014E}, {208U, 0x016C}, {306U, 0x01CF}, {307U, 0x01D1}, {308U, 0x01D3},
    {309U, 0x01D5}, {310U, 0x01D7}, {311U, 0x01D9}, {312U, 0x01DB}, {313U, 0x01DD}, {341U, 0x01FA},
    {428U, 0x0252}, {443U, 0x0262}, {544U, 0x02C8}, {545U, 0x02CC}, {558U, 0x02DA}, {741U, 0x03A2},
    {742U, 0x03AA}, {749U, 0x03C2}, {750U, 0x03CA}, {805U, 0x0402}, {819U, 0x0450}, {820U, 0x0452},
    {7922U, 0x2011}, {7924U, 0x2017}, {7925U, 0x201A}, {7927U, 0x201E}, {7934U, 0x2027}, {7943U, 0x2031},
    {7944U, 0x2034}, {7945U, 0x2036}, {7950U, 0x203C}, {8062U, 0x20AD}, {8148U, 0x2104}, {8149U, 0x2106},
    {8152U, 0x210A}, {8164U, 0x2117}, {8174U, 0x2122}, {8236U, 0x216C}, {8240U, 0x217A}, {8262U, 0x2194},
    {8264U, 0x219A}, {8374U, 0x2209}, {8380U, 0x2210}, {8381U, 0x2212}, {8384U, 0x2216}, {8388U, 0x221B},
    {8390U, 0x2221}, {8392U, 0x2224}, {8393U, 0x2226}, {8394U, 0x222C}, {8396U, 0x222F}, {8401U, 0x2238},
    {8406U, 0x223E}, {8416U, 0x2249}, {8419U, 0x224D}, {8424U, 0x2253}, {8437U, 0x2262}, {8439U, 0x2268},
    {8445U, 0x2270}, {8482U, 0x2296}, {8485U, 0x229A}, {8496U, 0x22A6}, {8521U, 0x22C0}, {8603U, 0x2313},
    {8936U, 0x246A}, {8946U, 0x249C}, {9046U, 0x254C}, {9050U, 0x2574}, {9063U, 0x2590}, {9066U, 0x2596},
    {9076U, 0x25A2}, {9092U, 0x25B4}, {9100U, 0x25BE}, {9108U, 0x25C8}, {9111U, 0x25CC}, {9113U, 0x25D0},
    {9131U, 0x25E6}, {9162U, 0x2607}, {9164U, 0x260A}, {9218U, 0x2641}, {9219U, 0x2643}, {11329U, 0x2E82},
    {11331U, 0x2E85}, {11334U, 0x2E89}, {11336U, 0x2E8D}, {11346U, 0x2E98}, {11361U, 0x2EA8}, {11363U, 0x2EAB},
    {11366U, 0x2EAF}, {11370U, 0x2EB4}, {11372U, 0x2EB8}, {11375U, 0x2EBC}, {11389U, 0x2ECB}, {11682U, 0x2FFC},
    {11686U, 0x3004}, {11687U, 0x3018}, {11692U, 0x301F}, {11694U, 0x302A}, {11714U, 0x303F}, {11716U, 0x3094},
    {11723U, 0x309F}, {11725U, 0x30F7}, {11730U, 0x30FF}, {11736U, 0x312A}, {11982U, 0x322A}, {11989U, 0x3232},
    {12102U, 0x32A4}, {12336U, 0x3390}, {12348U, 0x339F}, {12350U, 0x33A2}, {12384U, 0x33C5}, {12393U, 0x33CF},
    {12395U, 0x33D3}, {12397U, 0x33D6}, {12510U, 0x3448}, {12553U, 0x3474}, {12851U, 0x359F}, {12962U, 0x360F},
    {12973U, 0x361B}, {13738U, 0x3919}, {13823U, 0x396F}, {13919U, 0x39D1}, {13933U, 0x39E0}, {14080U, 0x3A74},
    {14298U, 0x3B4F}, {14585U, 0x3C6F}, {14698U, 0x3CE1}, {15583U, 0x4057}, {15847U, 0x4160}, {16318U, 0x4338},
    {16434U, 0x43AD}, {16438U, 0x43B2}, {16481U, 0x43DE}, {16729U, 0x44D7}, {17102U, 0x464D}, {17122U, 0x4662},
    {17315U, 0x4724}, {17320U, 0x472A}, {17402U, 0x477D}, {17418U, 0x478E}, {17859U, 0x4948}, {17909U, 0x497B},
    {17911U, 0x497E}, {17915U, 0x4984}, {17916U, 0x4987}, {17936U, 0x499C}, {17939U, 0x49A0}, {17961U, 0x49B8},
    {18664U, 0x4C78}, {18703U, 0x4CA4}, {18814U, 0x4D1A}, {18962U, 0x4DAF}, {19043U, 0x9FA6}, {33469U, 0xE76C},
    {33470U, 0xE7C8}, {33471U, 0xE7E7}, {33484U, 0xE815}, {33485U, 0xE819}, {33490U, 0xE81F}, {33497U, 0xE827},
    {33501U, 0xE82D}, {33505U, 0xE833}, {33513U, 0xE83C}, {33520U, 0xE844}, {33536U, 0xE856}, {33550U, 0xE865},
    {37845U, 0xF92D}, {37921U, 0xF97A}, {37948U, 0xF996}, {38029U, 0xF9E8}, {38038U, 0xF9F2}, {38064U, 0xFA10},
    {38065U, 0xFA12}, {38066U, 0xFA15}, {38069U, 0xFA19}, {38075U, 0xFA22}, {38076U, 0xFA25}, {38078U, 0xFA2A},
    {39108U, 0xFE32}, {39109U, 0xFE45}, {39113U, 0xFE53}, {39114U, 0xFE58}, {39115U, 0xFE67}, {39116U, 0xFE6C},
    {39265U, 0xFF5F}, {39394U, 0xFFE6},
};

static bool encode_utf8_cp(uint32_t cp, char **dstp)
{
    if (cp == 0 || cp > 0x10FFFFU || (cp >= 0xD800U && cp <= 0xDFFFU))
        return false;
    char *p = *dstp;
    if (cp < 0x80U) {
        *p++ = (char)cp;
    } else if (cp < 0x800U) {
        *p++ = (char)(0xC0U | (cp >> 6));
        *p++ = (char)(0x80U | (cp & 0x3FU));
    } else if (cp < 0x10000U) {
        *p++ = (char)(0xE0U | (cp >> 12));
        *p++ = (char)(0x80U | ((cp >> 6) & 0x3FU));
        *p++ = (char)(0x80U | (cp & 0x3FU));
    } else {
        *p++ = (char)(0xF0U | (cp >> 18));
        *p++ = (char)(0x80U | ((cp >> 12) & 0x3FU));
        *p++ = (char)(0x80U | ((cp >> 6) & 0x3FU));
        *p++ = (char)(0x80U | (cp & 0x3FU));
    }
    *dstp = p;
    return true;
}

static char *try_sjis_decode(const unsigned char *bytes, size_t len)
{
    if (!bytes || len == 0 || len > (SIZE_MAX - 1) / 4)
        return NULL;
    char *out = (char *)malloc(len * 4 + 1);
    if (!out)
        return NULL;
    char *p = out;
    size_t i = 0;
    while (i < len) {
        unsigned char b0 = bytes[i];
        if (b0 < 0x80) {
            *p++ = (char)b0;
            i++;
        } else if (b0 >= 0xA1 && b0 <= 0xDF) {
            uint32_t cp = 0xFF61U + (uint32_t)(b0 - 0xA1);
            if (!encode_utf8_cp(cp, &p)) {
                free(out);
                return NULL;
            }
            i++;
        } else if ((b0 >= 0x81 && b0 <= 0x9F) || (b0 >= 0xE0 && b0 <= 0xFC)) {
            if (i + 1 >= len) {
                free(out);
                return NULL;
            }
            unsigned char b1 = bytes[i + 1];
            if (!((b1 >= 0x40 && b1 <= 0x7E) || (b1 >= 0x80 && b1 <= 0xFC))) {
                free(out);
                return NULL;
            }
            size_t r = (size_t)(b0 - 0x80);
            size_t c = (size_t)(b1 - 0x40);
            if (r >= sizeof(s2u) / sizeof(s2u[0]) || c >= sizeof(s2u_80) / sizeof(s2u_80[0])) {
                free(out);
                return NULL;
            }
            uint32_t cp = s2u[r][c];
            if (cp == 0x30FBU && (b0 != 0x81 || b1 != 0x45)) {
                free(out);
                return NULL;
            }
            if (!encode_utf8_cp(cp, &p)) {
                free(out);
                return NULL;
            }
            i += 2;
        } else {
            free(out);
            return NULL;
        }
    }
    *p = '\0';
    return out;
}

static uint32_t gb18030_lookup_2b(unsigned char lead, unsigned char trail)
{
    uint32_t u = gbk_to_unicode[lead - 0x81][trail - 0x40];
    if (u != 0)
        return u;
    uint16_t key = (uint16_t)(((uint16_t)lead << 8) | (uint16_t)trail);
    size_t lo = 0;
    size_t hi = sizeof(g_gb18030_2b_extras) / sizeof(g_gb18030_2b_extras[0]);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (g_gb18030_2b_extras[mid].code < key)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < sizeof(g_gb18030_2b_extras) / sizeof(g_gb18030_2b_extras[0]) &&
        g_gb18030_2b_extras[lo].code == key) {
        return g_gb18030_2b_extras[lo].cp;
    }
    return 0;
}

static uint32_t gb18030_lookup_4b(unsigned char b0, unsigned char b1, unsigned char b2, unsigned char b3)
{
    uint32_t ptr = (((uint32_t)(b0 - 0x81) * 10U + (uint32_t)(b1 - 0x30)) * 1260U) +
                   (uint32_t)(b2 - 0x81) * 10U + (uint32_t)(b3 - 0x30);
    if (ptr <= 39419U) {
        size_t lo = 0;
        size_t hi = sizeof(g_gb18030_4b_bmp_ranges) / sizeof(g_gb18030_4b_bmp_ranges[0]);
        while (lo + 1 < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (g_gb18030_4b_bmp_ranges[mid].ptr <= ptr)
                lo = mid;
            else
                hi = mid;
        }
        uint32_t cp = (uint32_t)g_gb18030_4b_bmp_ranges[lo].cp +
                      (ptr - (uint32_t)g_gb18030_4b_bmp_ranges[lo].ptr);
        if (cp <= 0xFFFFU && !(cp >= 0xD800U && cp <= 0xDFFFU))
            return cp;
        return 0;
    }
    if (ptr >= 189000U && ptr <= 1237575U) {
        return ptr - 189000U + 0x10000U;
    }
    return 0;
}

static char *try_gb18030_decode(const unsigned char *bytes, size_t len)
{
    if (!bytes || len == 0 || len > (SIZE_MAX - 1) / 4)
        return NULL;
    char *out = (char *)malloc(len * 4 + 1);
    if (!out)
        return NULL;
    char *p = out;
    size_t i = 0;
    while (i < len) {
        unsigned char b0 = bytes[i];
        if (b0 < 0x80) {
            *p++ = (char)b0;
            i++;
        } else if (b0 == 0x80) {
            if (!encode_utf8_cp(0x20ACU, &p)) {
                free(out);
                return NULL;
            }
            i++;
        } else if (b0 >= 0x81 && b0 <= 0xFE) {
            if (i + 1 >= len) {
                free(out);
                return NULL;
            }
            unsigned char b1 = bytes[i + 1];
            if (b1 >= 0x40 && b1 != 0x7F && b1 <= 0xFE) {
                uint32_t cp = gb18030_lookup_2b(b0, b1);
                if (!encode_utf8_cp(cp, &p)) {
                    free(out);
                    return NULL;
                }
                i += 2;
            } else if (b1 >= 0x30 && b1 <= 0x39) {
                if (i + 3 >= len) {
                    free(out);
                    return NULL;
                }
                unsigned char b2 = bytes[i + 2];
                unsigned char b3 = bytes[i + 3];
                if (b2 < 0x81 || b2 > 0xFE || b3 < 0x30 || b3 > 0x39) {
                    free(out);
                    return NULL;
                }
                uint32_t cp = gb18030_lookup_4b(b0, b1, b2, b3);
                if (!encode_utf8_cp(cp, &p)) {
                    free(out);
                    return NULL;
                }
                i += 4;
            } else {
                free(out);
                return NULL;
            }
        } else {
            free(out);
            return NULL;
        }
    }
    *p = '\0';
    return out;
}

static bool is_ascii_letter(unsigned char b)
{
    return (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z');
}

static bool is_cp1252_punct_or_accented(unsigned char b)
{
    return b == 0x85 || (b >= 0x91 && b <= 0x94) || b == 0x96 || b == 0x97 || b == 0x99 ||
           b == 0xA9 || b == 0xAE || b == 0xB0 ||
           (b >= 0xC0 && b != 0xD7 && b != 0xF7);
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
    for (size_t k = seg_start; k < stem_end; ++k) {
        if (is_ascii_letter(s[k]))
            ++count;
    }
    return count;
}

static bool utf8_has_kana(const char *s)
{
    if (!s)
        return false;
    for (const unsigned char *p = (const unsigned char *)s; *p; ) {
        if (p[0] == 0xE3 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
            uint32_t cp = ((uint32_t)(p[0] & 0x0F) << 12) |
                          ((uint32_t)(p[1] & 0x3F) << 6) |
                          (uint32_t)(p[2] & 0x3F);
            if ((cp >= 0x3041U && cp <= 0x309FU) || (cp >= 0x30A1U && cp <= 0x30FFU))
                return true;
            p += 3;
        } else {
            ++p;
        }
    }
    return false;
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
        if (b >= 0x80 && b <= 0x9F) {
            if (next >= 0x40)
                byte_ok = b == 0x92 && is_english_contraction_after_apostrophe(s, len, i);
            else
                byte_ok = is_cp1252_punct_or_accented(b);
        } else if (b >= 0xE0 && b <= 0xEF) {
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
                (next >= 'a' && next <= 'z' &&
                 (prev < 0 || prev == ' ' || prev == '/' || prev == '\\' || prev == '-' || prev == '_'))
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

static char *try_cp1252_decode(const unsigned char *bytes, size_t len)
{
    static const uint16_t map80[32] = {
        0x20AC, 0x0000, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x0000, 0x017D, 0x0000,
        0x0000, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x0000, 0x017E, 0x0178,
    };
    if (!bytes || len == 0 || len > (SIZE_MAX - 1) / 3)
        return NULL;
    char *out = (char *)malloc(len * 3 + 1);
    if (!out)
        return NULL;
    char *p = out;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = bytes[i];
        uint32_t cp = (c < 0x80) ? (uint32_t)c : ((c < 0xA0) ? (uint32_t)map80[c - 0x80] : (uint32_t)c);
        if (!encode_utf8_cp(cp, &p)) {
            free(out);
            return NULL;
        }
    }
    *p = '\0';
    return out;
}

/* Last-resort sanitizer for raw bytes that are not valid UTF-8, Shift-JIS, GB18030, or CP1252. */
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

    char *sjis = try_sjis_decode(bytes, len);
    char *gbk = try_gb18030_decode(bytes, len);

    if (looks_like_cp1252(bytes, len, sjis, gbk)) {
        char *cp1252 = try_cp1252_decode(bytes, len);
        if (cp1252) {
            free(sjis);
            free(gbk);
            return cp1252;
        }
    }
    if (sjis && !gbk)
        return sjis;
    if (gbk && !sjis)
        return gbk;
    if (sjis && gbk) {
        size_t gb2312_pairs = 0;
        for (size_t i = 0; i < len; ) {
            unsigned char a = bytes[i];
            if (a < 0x80) {
                i++;
                continue;
            }
            if (i + 1 < len) {
                unsigned char b = bytes[i + 1];
                if (((a >= 0xB0 && a <= 0xF7) || (a >= 0xA1 && a <= 0xA9)) &&
                    b >= 0xA1 && b <= 0xFE) {
                    gb2312_pairs++;
                }
                i += 2;
            } else {
                break;
            }
        }
        if (gb2312_pairs > 0 && !utf8_has_kana(sjis)) {
            free(sjis);
            return gbk;
        }
        free(gbk);
        return sjis;
    }

    char *cp1252 = try_cp1252_decode(bytes, len);
    if (cp1252)
        return cp1252;

    return fallback_sanitize_legacy_bytes(bytes, len);
}

char *ohos_decode_archive_entry_name_utf8(const char *utf8_cand, const char *raw_cand)
{
    return decode_entry_name_utf8(utf8_cand, raw_cand);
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

#define OHOS_ISO_SECTOR_SIZE 2048u

struct ohos_raw_disc_ctx {
    int fd;
    uint32_t stride;
    uint32_t offset;
    bool joliet;
    const char *dest_dir;
    ohos_archive_progress_cb progress_cb;
    void *userdata;
    const volatile int *cancel_flag;
    int files_done;
    int64_t bytes_done;
};

static uint32_t iso_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool raw_disc_read_sector(const struct ohos_raw_disc_ctx *ctx, uint64_t lba, uint8_t out[OHOS_ISO_SECTOR_SIZE])
{
    off_t pos = (off_t)(lba * (uint64_t)ctx->stride + (uint64_t)ctx->offset);
    size_t got = 0;
    while (got < OHOS_ISO_SECTOR_SIZE) {
        ssize_t n = pread(ctx->fd, out + got, OHOS_ISO_SECTOR_SIZE - got, pos + (off_t)got);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0)
            return false;
        got += (size_t)n;
    }
    return true;
}

static bool raw_disc_decode_name(const uint8_t *raw, size_t len, bool joliet, char *out, size_t cap)
{
    size_t pos = 0;
    if (joliet && len >= 2) {
        for (size_t i = 0; i + 1 < len; i += 2) {
            uint32_t cp = ((uint32_t)raw[i] << 8) | (uint32_t)raw[i + 1];
            if (cp == 0) break;
            if (cp < 0x80) {
                if (pos + 1 >= cap) break;
                out[pos++] = (char)cp;
            } else if (cp < 0x800) {
                if (pos + 2 >= cap) break;
                out[pos++] = (char)(0xC0 | (cp >> 6));
                out[pos++] = (char)(0x80 | (cp & 0x3F));
            } else {
                if (pos + 3 >= cap) break;
                out[pos++] = (char)(0xE0 | (cp >> 12));
                out[pos++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[pos++] = (char)(0x80 | (cp & 0x3F));
            }
        }
        out[pos] = '\0';
    } else {
        char tmp[512];
        size_t copy_len = len < sizeof(tmp) - 1 ? len : sizeof(tmp) - 1;
        memcpy(tmp, raw, copy_len);
        tmp[copy_len] = '\0';
        char *decoded = decode_entry_name_utf8(NULL, tmp);
        if (!decoded)
            return false;
        snprintf(out, cap, "%s", decoded);
        free(decoded);
    }
    char *semi = strchr(out, ';');
    if (semi) *semi = '\0';
    size_t slen = strlen(out);
    while (slen > 0 && out[slen - 1] == '.') {
        out[--slen] = '\0';
    }
    return out[0] != '\0';
}

static int raw_disc_extract_dir(struct ohos_raw_disc_ctx *ctx, uint32_t extent_lba, uint32_t data_len,
                                const char *prefix, int depth)
{
    if (depth > 32 || data_len == 0 || data_len > 32u * 1024u * 1024u)
        return -1;
    uint8_t sector[OHOS_ISO_SECTOR_SIZE];
    uint32_t pos = 0;
    while (pos < data_len) {
        if (is_cancelled(ctx->cancel_flag))
            return -2;
        uint32_t sec_idx = pos / OHOS_ISO_SECTOR_SIZE;
        uint32_t sec_off = pos % OHOS_ISO_SECTOR_SIZE;
        if (!raw_disc_read_sector(ctx, (uint64_t)extent_lba + sec_idx, sector))
            return -1;
        while (sec_off < OHOS_ISO_SECTOR_SIZE && pos < data_len) {
            uint8_t rec_len = sector[sec_off];
            if (rec_len == 0) {
                pos = (sec_idx + 1) * OHOS_ISO_SECTOR_SIZE;
                break;
            }
            if (rec_len < 34 || sec_off + rec_len > OHOS_ISO_SECTOR_SIZE)
                return -1;
            const uint8_t *rec = sector + sec_off;
            uint32_t child_lba = iso_le32(rec + 2);
            uint32_t child_len = iso_le32(rec + 10);
            uint8_t flags = rec[25];
            uint8_t name_len = rec[32];
            if (33u + name_len <= rec_len &&
                !(name_len == 1 && (rec[33] == 0x00 || rec[33] == 0x01))) {
                char leaf[512];
                if (raw_disc_decode_name(rec + 33, name_len, ctx->joliet, leaf, sizeof(leaf))) {
                    char combined[2048];
                    if (prefix && prefix[0])
                        snprintf(combined, sizeof(combined), "%s/%s", prefix, leaf);
                    else
                        snprintf(combined, sizeof(combined), "%s", leaf);
                    char *rel = sanitize_relative_path(combined);
                    if (rel && rel[0]) {
                        char *full = join_dest_path(ctx->dest_dir, rel);
                        if (!full) {
                            free(rel);
                            return -1;
                        }
                        if ((flags & 0x02) != 0) {
                            if (mkdir_p(full) < 0) {
                                free(full);
                                free(rel);
                                return -1;
                            }
                            int sub = raw_disc_extract_dir(ctx, child_lba, child_len, rel, depth + 1);
                            free(full);
                            free(rel);
                            if (sub < 0)
                                return sub;
                        } else {
                            if (ensure_parent_dirs(full) < 0) {
                                free(full);
                                free(rel);
                                return -1;
                            }
                            int out_fd = open(full, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
                            if (out_fd < 0) {
                                free(full);
                                free(rel);
                                return -1;
                            }
                            uint32_t rem = child_len;
                            uint64_t cur_lba = child_lba;
                            uint8_t fbuf[OHOS_ISO_SECTOR_SIZE];
                            bool write_ok = true;
                            while (rem > 0) {
                                if (is_cancelled(ctx->cancel_flag)) {
                                    close(out_fd);
                                    unlink(full);
                                    free(full);
                                    free(rel);
                                    return -2;
                                }
                                if (!raw_disc_read_sector(ctx, cur_lba++, fbuf)) {
                                    write_ok = false;
                                    break;
                                }
                                uint32_t chunk = rem > OHOS_ISO_SECTOR_SIZE ? OHOS_ISO_SECTOR_SIZE : rem;
                                if (write_all(out_fd, fbuf, chunk) < 0) {
                                    write_ok = false;
                                    break;
                                }
                                rem -= chunk;
                                ctx->bytes_done += (int64_t)chunk;
                            }
                            close(out_fd);
                            if (!write_ok) {
                                unlink(full);
                                free(full);
                                free(rel);
                                return -1;
                            }
                            ctx->files_done++;
                            if (ctx->progress_cb && !ctx->progress_cb(ctx->files_done, ctx->bytes_done, rel, ctx->userdata)) {
                                free(full);
                                free(rel);
                                return -2;
                            }
                            free(full);
                            free(rel);
                        }
                    } else {
                        free(rel);
                    }
                }
            }
            sec_off += rec_len;
            pos += rec_len;
        }
    }
    return 0;
}

static int try_extract_raw_disc_image_fd(
    int in_fd,
    const char *dest_dir,
    ohos_archive_progress_cb progress_cb,
    void *userdata,
    const volatile int *cancel_flag)
{
    static const uint32_t kFormats[][2] = {
        { 2048u, 0u },
        { 2352u, 16u },
        { 2352u, 24u },
        { 2448u, 16u },
        { 2448u, 24u }
    };
    struct ohos_raw_disc_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.fd = in_fd;
    ctx.dest_dir = dest_dir;
    ctx.progress_cb = progress_cb;
    ctx.userdata = userdata;
    ctx.cancel_flag = cancel_flag;

    uint8_t sec[OHOS_ISO_SECTOR_SIZE];
    bool found = false;
    uint32_t root_lba = 0;
    uint32_t root_len = 0;
    for (size_t fi = 0; fi < sizeof(kFormats) / sizeof(kFormats[0]); fi++) {
        ctx.stride = kFormats[fi][0];
        ctx.offset = kFormats[fi][1];
        bool has_pvd = false;
        uint32_t pvd_lba = 0, pvd_len = 0;
        bool has_joliet = false;
        uint32_t joliet_lba = 0, joliet_len = 0;
        for (uint64_t lba = 16; lba < 48; lba++) {
            if (!raw_disc_read_sector(&ctx, lba, sec))
                break;
            if (memcmp(sec + 1, "CD001", 5) != 0)
                break;
            if (sec[0] == 255)
                break;
            if (sec[0] == 1 && !has_pvd) {
                has_pvd = true;
                pvd_lba = iso_le32(sec + 156 + 2);
                pvd_len = iso_le32(sec + 156 + 10);
            } else if (sec[0] == 2 && !has_joliet) {
                if (sec[88] == '%' && sec[89] == '/' &&
                    (sec[90] == '@' || sec[90] == 'C' || sec[90] == 'E')) {
                    has_joliet = true;
                    joliet_lba = iso_le32(sec + 156 + 2);
                    joliet_len = iso_le32(sec + 156 + 10);
                }
            }
        }
        if (has_joliet) {
            ctx.joliet = true;
            root_lba = joliet_lba;
            root_len = joliet_len;
            found = true;
            break;
        }
        if (has_pvd) {
            ctx.joliet = false;
            root_lba = pvd_lba;
            root_len = pvd_len;
            found = true;
            break;
        }
    }
    if (!found)
        return -1;
    int rc = raw_disc_extract_dir(&ctx, root_lba, root_len, "", 0);
    if (rc == -2)
        return -2;
    if (rc < 0)
        return -1;
    return ctx.files_done;
}

static int extract_archive_from_owned_fd(
    int in_fd,
    const char *dest_dir,
    ohos_archive_progress_cb progress_cb,
    void *userdata,
    const volatile int *cancel_flag,
    char *error_buf,
    size_t error_buf_size)
{
    if (is_cancelled(cancel_flag)) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Extraction cancelled");
        close(in_fd);
        return -1;
    }

    if (mkdir_p(dest_dir) < 0) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Failed to create destination directory: %s", strerror(errno));
        close(in_fd);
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
            if (strcmp(src_node->full_path, full_path) != 0) {
                if (remove_existing_for_file(full_path) < 0)
                    goto system_error;
                if (replace_hard_link(src_node->full_path, full_path) < 0)
                    goto system_error;
            }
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
    if (files_done == 0 && !is_cancelled(cancel_flag)) {
        int raw_res = try_extract_raw_disc_image_fd(in_fd, dest_dir, progress_cb, userdata, cancel_flag);
        if (raw_res >= 0) {
            result_count = raw_res;
            goto done;
        }
        if (raw_res == -2) {
            failure = "Extraction cancelled";
            goto done;
        }
    }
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

int archive_ohos_extract_fd(
    int fd,
    const char *dest_dir,
    ohos_archive_progress_cb progress_cb,
    void *userdata,
    const volatile int *cancel_flag,
    char *error_buf,
    size_t error_buf_size)
{
    if (error_buf && error_buf_size > 0)
        error_buf[0] = '\0';

    if (fd < 0 || !dest_dir || !dest_dir[0]) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Invalid archive fd or destination path");
        return -1;
    }

    if (is_cancelled(cancel_flag)) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Extraction cancelled");
        return -1;
    }

    int dup_fd = dup(fd);
    if (dup_fd < 0) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Failed to duplicate archive fd: %s", strerror(errno));
        return -1;
    }

    int fd_flags = fcntl(dup_fd, F_GETFD);
    if (fd_flags >= 0)
        (void)fcntl(dup_fd, F_SETFD, fd_flags | FD_CLOEXEC);

    if (lseek(dup_fd, 0, SEEK_SET) < 0 && errno != ESPIPE) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Failed to seek archive fd: %s", strerror(errno));
        close(dup_fd);
        return -1;
    }

    return extract_archive_from_owned_fd(
        dup_fd, dest_dir, progress_cb, userdata, cancel_flag, error_buf, error_buf_size);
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

    if (is_cancelled(cancel_flag)) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Extraction cancelled");
        return -1;
    }

    int in_fd = open(archive_path, O_RDONLY | O_CLOEXEC);
    if (in_fd < 0) {
        if (error_buf && error_buf_size > 0)
            snprintf(error_buf, error_buf_size, "Failed to open archive: %s", strerror(errno));
        return -1;
    }

    return extract_archive_from_owned_fd(
        in_fd, dest_dir, progress_cb, userdata, cancel_flag, error_buf, error_buf_size);
}
