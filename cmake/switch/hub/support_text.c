#include "support_text.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <system4/utfsjis.h>

enum { TEXT_LIMIT = 256 * 1024, LINE_WIDTH = 50 };

void support_text_free(SupportText *doc)
{
    free(doc->text);
    free(doc->lines);
    *doc = (SupportText){0};
}

static bool is_ascii_alpha(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool is_ascii_alnum(unsigned char c)
{
    return is_ascii_alpha(c) || (c >= '0' && c <= '9');
}

static bool is_ascii_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static unsigned char ascii_lower(unsigned char c)
{
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c - 'A' + 'a') : c;
}

static bool name_ieq(const char *a, size_t a_len, const char *lit)
{
    size_t i = 0;
    for (; i < a_len && lit[i]; ++i) {
        if (ascii_lower((unsigned char)a[i]) != (unsigned char)lit[i])
            return false;
    }
    return i == a_len && lit[i] == '\0';
}

static bool is_block_tag(const char *name, size_t len)
{
    static const char *const tags[] = {
        "p", "br", "div", "li", "tr", "td", "th", "hr", "pre",
        "h1", "h2", "h3", "h4", "h5", "h6", "section"
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(*tags); ++i) {
        if (name_ieq(name, len, tags[i]))
            return true;
    }
    return false;
}

static bool is_ignored_tag(const char *name, size_t len)
{
    return name_ieq(name, len, "head") ||
           name_ieq(name, len, "script") ||
           name_ieq(name, len, "style");
}

static size_t encode_utf8(uint32_t cp, char out[4])
{
    if (cp == 0 || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu))
        return 0;
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    out[0] = (char)(0xF0u | (cp >> 18));
    out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
    out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
    out[3] = (char)(0x80u | (cp & 0x3Fu));
    return 4;
}

static bool is_valid_utf8(const unsigned char *s, size_t len)
{
    size_t i = 0;
    while (i < len) {
        unsigned char c = s[i];
        if (c < 0x80u) {
            ++i;
        } else if (c >= 0xC2u && c <= 0xDFu) {
            if (i + 1 >= len || (s[i + 1] & 0xC0u) != 0x80u)
                return false;
            i += 2;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            if (i + 2 >= len ||
                (s[i + 1] & 0xC0u) != 0x80u || (s[i + 2] & 0xC0u) != 0x80u ||
                (c == 0xE0u && s[i + 1] < 0xA0u) || (c == 0xEDu && s[i + 1] >= 0xA0u))
                return false;
            i += 3;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            if (i + 3 >= len ||
                (s[i + 1] & 0xC0u) != 0x80u || (s[i + 2] & 0xC0u) != 0x80u ||
                (s[i + 3] & 0xC0u) != 0x80u ||
                (c == 0xF0u && s[i + 1] < 0x90u) || (c == 0xF4u && s[i + 1] >= 0x90u))
                return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

static char *decode_utf16_to_utf8(const unsigned char *src, size_t n, bool big_endian, size_t *out_len)
{
    size_t units = n >= 2 ? (n - 2) / 2 : 0;
    char *dst = malloc(units * 3 + 1);
    if (!dst)
        return NULL;
    size_t pos = 0;
    for (size_t i = 0; i < units; ++i) {
        size_t off = 2 + i * 2;
        uint32_t u = big_endian
            ? (((uint32_t)src[off] << 8) | (uint32_t)src[off + 1])
            : (((uint32_t)src[off + 1] << 8) | (uint32_t)src[off]);
        if (u == 0)
            continue;
        uint32_t cp = u;
        if (u >= 0xD800u && u <= 0xDBFFu) {
            if (i + 1 < units) {
                size_t next_off = 2 + (i + 1) * 2;
                uint32_t u2 = big_endian
                    ? (((uint32_t)src[next_off] << 8) | (uint32_t)src[next_off + 1])
                    : (((uint32_t)src[next_off + 1] << 8) | (uint32_t)src[next_off]);
                if (u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                    cp = 0x10000u + (((u - 0xD800u) << 10) | (u2 - 0xDC00u));
                    ++i;
                } else {
                    cp = 0xFFFDu;
                }
            } else {
                cp = 0xFFFDu;
            }
        } else if (u >= 0xDC00u && u <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        char buf[4];
        size_t bytes = encode_utf8(cp, buf);
        if (bytes) {
            memcpy(dst + pos, buf, bytes);
            pos += bytes;
        }
    }
    dst[pos] = '\0';
    *out_len = pos;
    return dst;
}

static void paragraph(char *out, size_t *pos)
{
    if (*pos && out[*pos - 1] == ' ')
        --*pos;
    if (*pos && out[*pos - 1] != '\n' && *pos < TEXT_LIMIT)
        out[(*pos)++] = '\n';
}

static void emit_byte(char *out, size_t *pos, unsigned char ch)
{
    if (ch == '\0')
        return;
    if (ch == '\n' || ch == '\r' || ch == '\t' || ch == ' ') {
        if (*pos && out[*pos - 1] != ' ' && out[*pos - 1] != '\n' && *pos < TEXT_LIMIT)
            out[(*pos)++] = ' ';
    } else if (*pos < TEXT_LIMIT) {
        out[(*pos)++] = (char)ch;
    }
}

static void emit_utf8(char *out, size_t *pos, const char *bytes, size_t len)
{
    if (len == 1) {
        emit_byte(out, pos, (unsigned char)bytes[0]);
    } else if (len > 1 && *pos + len <= TEXT_LIMIT) {
        memcpy(out + *pos, bytes, len);
        *pos += len;
    }
}

static size_t decode_entity(const char *p, const char *end, uint32_t *cp_out)
{
    if (end - p < 3 || *p != '&')
        return 0;
    const char *s = p + 1;
    if (*s == '#') {
        ++s;
        if (s >= end)
            return 0;
        bool hex = false;
        if (*s == 'x' || *s == 'X') {
            hex = true;
            ++s;
        }
        const char *digits_start = s;
        uint32_t val = 0;
        bool overflow = false;
        while (s < end && *s != ';') {
            unsigned char c = (unsigned char)*s;
            uint32_t d;
            if (c >= '0' && c <= '9') {
                d = (uint32_t)(c - '0');
            } else if (hex && c >= 'a' && c <= 'f') {
                d = (uint32_t)(10 + (c - 'a'));
            } else if (hex && c >= 'A' && c <= 'F') {
                d = (uint32_t)(10 + (c - 'A'));
            } else {
                return 0;
            }
            if (val > 0x10FFFFu) {
                overflow = true;
            } else {
                val = val * (hex ? 16u : 10u) + d;
                if (val > 0x10FFFFu)
                    overflow = true;
            }
            ++s;
        }
        if (s == digits_start || s >= end || *s != ';' || overflow)
            return 0;
        if (val == 0 || val > 0x10FFFFu || (val >= 0xD800u && val <= 0xDFFFu))
            return 0;
        *cp_out = val;
        return (size_t)((s + 1) - p);
    }

    const char *name_start = s;
    while (s < end && is_ascii_alnum((unsigned char)*s) && (size_t)(s - name_start) < 16)
        ++s;
    if (s == name_start || s >= end || *s != ';')
        return 0;
    size_t name_len = (size_t)(s - name_start);
static const struct { const char *name; uint32_t cp; } html4_entities[] = {
    {"AElig", 0x00C6u}, {"Aacute", 0x00C1u}, {"Acirc", 0x00C2u}, {"Agrave", 0x00C0u},
    {"Alpha", 0x0391u}, {"Aring", 0x00C5u}, {"Atilde", 0x00C3u}, {"Auml", 0x00C4u},
    {"Beta", 0x0392u}, {"Ccedil", 0x00C7u}, {"Chi", 0x03A7u}, {"Dagger", 0x2021u},
    {"Delta", 0x0394u}, {"ETH", 0x00D0u}, {"Eacute", 0x00C9u}, {"Ecirc", 0x00CAu},
    {"Egrave", 0x00C8u}, {"Epsilon", 0x0395u}, {"Eta", 0x0397u}, {"Euml", 0x00CBu},
    {"Gamma", 0x0393u}, {"Iacute", 0x00CDu}, {"Icirc", 0x00CEu}, {"Igrave", 0x00CCu},
    {"Iota", 0x0399u}, {"Iuml", 0x00CFu}, {"Kappa", 0x039Au}, {"Lambda", 0x039Bu},
    {"Mu", 0x039Cu}, {"Ntilde", 0x00D1u}, {"Nu", 0x039Du}, {"OElig", 0x0152u},
    {"Oacute", 0x00D3u}, {"Ocirc", 0x00D4u}, {"Ograve", 0x00D2u}, {"Omega", 0x03A9u},
    {"Omicron", 0x039Fu}, {"Oslash", 0x00D8u}, {"Otilde", 0x00D5u}, {"Ouml", 0x00D6u},
    {"Phi", 0x03A6u}, {"Pi", 0x03A0u}, {"Prime", 0x2033u}, {"Psi", 0x03A8u},
    {"Rho", 0x03A1u}, {"Scaron", 0x0160u}, {"Sigma", 0x03A3u}, {"THORN", 0x00DEu},
    {"Tau", 0x03A4u}, {"Theta", 0x0398u}, {"Uacute", 0x00DAu}, {"Ucirc", 0x00DBu},
    {"Ugrave", 0x00D9u}, {"Upsilon", 0x03A5u}, {"Uuml", 0x00DCu}, {"Xi", 0x039Eu},
    {"Yacute", 0x00DDu}, {"Yuml", 0x0178u}, {"Zeta", 0x0396u}, {"aacute", 0x00E1u},
    {"acirc", 0x00E2u}, {"acute", 0x00B4u}, {"aelig", 0x00E6u}, {"agrave", 0x00E0u},
    {"alefsym", 0x2135u}, {"alpha", 0x03B1u}, {"amp", 0x0026u}, {"and", 0x2227u},
    {"ang", 0x2220u}, {"apos", 0x0027u}, {"aring", 0x00E5u}, {"asymp", 0x2248u},
    {"atilde", 0x00E3u}, {"auml", 0x00E4u}, {"bdquo", 0x201Eu}, {"beta", 0x03B2u},
    {"brvbar", 0x00A6u}, {"bull", 0x2022u}, {"cap", 0x2229u}, {"ccedil", 0x00E7u},
    {"cedil", 0x00B8u}, {"cent", 0x00A2u}, {"chi", 0x03C7u}, {"circ", 0x02C6u},
    {"clubs", 0x2663u}, {"cong", 0x2245u}, {"copy", 0x00A9u}, {"crarr", 0x21B5u},
    {"cup", 0x222Au}, {"curren", 0x00A4u}, {"dArr", 0x21D3u}, {"dagger", 0x2020u},
    {"darr", 0x2193u}, {"deg", 0x00B0u}, {"delta", 0x03B4u}, {"diams", 0x2666u},
    {"divide", 0x00F7u}, {"eacute", 0x00E9u}, {"ecirc", 0x00EAu}, {"egrave", 0x00E8u},
    {"empty", 0x2205u}, {"emsp", 0x2003u}, {"ensp", 0x2002u}, {"epsilon", 0x03B5u},
    {"equiv", 0x2261u}, {"eta", 0x03B7u}, {"eth", 0x00F0u}, {"euml", 0x00EBu},
    {"euro", 0x20ACu}, {"exist", 0x2203u}, {"fnof", 0x0192u}, {"forall", 0x2200u},
    {"frac12", 0x00BDu}, {"frac14", 0x00BCu}, {"frac34", 0x00BEu}, {"frasl", 0x2044u},
    {"gamma", 0x03B3u}, {"ge", 0x2265u}, {"gt", 0x003Eu}, {"hArr", 0x21D4u},
    {"harr", 0x2194u}, {"hearts", 0x2665u}, {"hellip", 0x2026u}, {"iacute", 0x00EDu},
    {"icirc", 0x00EEu}, {"iexcl", 0x00A1u}, {"igrave", 0x00ECu}, {"image", 0x2111u},
    {"infin", 0x221Eu}, {"int", 0x222Bu}, {"iota", 0x03B9u}, {"iquest", 0x00BFu},
    {"isin", 0x2208u}, {"iuml", 0x00EFu}, {"kappa", 0x03BAu}, {"lArr", 0x21D0u},
    {"lambda", 0x03BBu}, {"lang", 0x2329u}, {"laquo", 0x00ABu}, {"larr", 0x2190u},
    {"lceil", 0x2308u}, {"ldquo", 0x201Cu}, {"le", 0x2264u}, {"lfloor", 0x230Au},
    {"lowast", 0x2217u}, {"loz", 0x25CAu}, {"lrm", 0x200Eu}, {"lsaquo", 0x2039u},
    {"lsquo", 0x2018u}, {"lt", 0x003Cu}, {"macr", 0x00AFu}, {"mdash", 0x2014u},
    {"micro", 0x00B5u}, {"middot", 0x00B7u}, {"minus", 0x2212u}, {"mu", 0x03BCu},
    {"nabla", 0x2207u}, {"nbsp", 0x00A0u}, {"ndash", 0x2013u}, {"ne", 0x2260u},
    {"ni", 0x220Bu}, {"not", 0x00ACu}, {"notin", 0x2209u}, {"nsub", 0x2284u},
    {"ntilde", 0x00F1u}, {"nu", 0x03BDu}, {"oacute", 0x00F3u}, {"ocirc", 0x00F4u},
    {"oelig", 0x0153u}, {"ograve", 0x00F2u}, {"oline", 0x203Eu}, {"omega", 0x03C9u},
    {"omicron", 0x03BFu}, {"oplus", 0x2295u}, {"or", 0x2228u}, {"ordf", 0x00AAu},
    {"ordm", 0x00BAu}, {"oslash", 0x00F8u}, {"otilde", 0x00F5u}, {"otimes", 0x2297u},
    {"ouml", 0x00F6u}, {"para", 0x00B6u}, {"part", 0x2202u}, {"permil", 0x2030u},
    {"perp", 0x22A5u}, {"phi", 0x03C6u}, {"pi", 0x03C0u}, {"piv", 0x03D6u},
    {"plusmn", 0x00B1u}, {"pound", 0x00A3u}, {"prime", 0x2032u}, {"prod", 0x220Fu},
    {"prop", 0x221Du}, {"psi", 0x03C8u}, {"quot", 0x0022u}, {"rArr", 0x21D2u},
    {"radic", 0x221Au}, {"rang", 0x232Au}, {"raquo", 0x00BBu}, {"rarr", 0x2192u},
    {"rceil", 0x2309u}, {"rdquo", 0x201Du}, {"real", 0x211Cu}, {"reg", 0x00AEu},
    {"rfloor", 0x230Bu}, {"rho", 0x03C1u}, {"rlm", 0x200Fu}, {"rsaquo", 0x203Au},
    {"rsquo", 0x2019u}, {"sbquo", 0x201Au}, {"scaron", 0x0161u}, {"sdot", 0x22C5u},
    {"sect", 0x00A7u}, {"shy", 0x00ADu}, {"sigma", 0x03C3u}, {"sigmaf", 0x03C2u},
    {"sim", 0x223Cu}, {"spades", 0x2660u}, {"sub", 0x2282u}, {"sube", 0x2286u},
    {"sum", 0x2211u}, {"sup", 0x2283u}, {"sup1", 0x00B9u}, {"sup2", 0x00B2u},
    {"sup3", 0x00B3u}, {"supe", 0x2287u}, {"szlig", 0x00DFu}, {"tau", 0x03C4u},
    {"there4", 0x2234u}, {"theta", 0x03B8u}, {"thetasym", 0x03D1u}, {"thinsp", 0x2009u},
    {"thorn", 0x00FEu}, {"tilde", 0x02DCu}, {"times", 0x00D7u}, {"trade", 0x2122u},
    {"uArr", 0x21D1u}, {"uacute", 0x00FAu}, {"uarr", 0x2191u}, {"ucirc", 0x00FBu},
    {"ugrave", 0x00F9u}, {"uml", 0x00A8u}, {"upsih", 0x03D2u}, {"upsilon", 0x03C5u},
    {"uuml", 0x00FCu}, {"weierp", 0x2118u}, {"xi", 0x03BEu}, {"yacute", 0x00FDu},
    {"yen", 0x00A5u}, {"yuml", 0x00FFu}, {"zeta", 0x03B6u}, {"zwj", 0x200Du},
    {"zwnj", 0x200Cu},
};
    size_t lo = 0, hi = sizeof(html4_entities) / sizeof(*html4_entities);
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const char *cand = html4_entities[mid].name;
        size_t cand_len = strlen(cand);
        size_t cmp_len = name_len < cand_len ? name_len : cand_len;
        int cmp = memcmp(name_start, cand, cmp_len);
        if (cmp == 0)
            cmp = (name_len < cand_len) ? -1 : (name_len > cand_len ? 1 : 0);
        if (cmp == 0) {
            *cp_out = html4_entities[mid].cp;
            return (size_t)((s + 1) - p);
        }
        if (cmp < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}

static bool tag_boundary(const char *p, const char *end)
{
    return p >= end || is_ascii_space((unsigned char)*p) || *p == '>' || *p == '/';
}

static const char *skip_comment(const char *p, const char *end)
{
    /* p points right after "<!--" */
    while (end - p >= 3) {
        if (p[0] == '-' && p[1] == '-' && p[2] == '>')
            return p + 3;
        ++p;
    }
    return end;
}

static const char *skip_tag_end(const char *p, const char *end, bool *self_closing)
{
    const char *scan = p;
    char quote = 0;
    char last_non_ws = 0;
    while (scan < end) {
        char c = *scan;
        if (quote) {
            if (c == quote)
                quote = 0;
        } else {
            if (c == '"' || c == '\'') {
                quote = c;
                last_non_ws = c;
            } else if (c == '>') {
                if (self_closing)
                    *self_closing = (last_non_ws == '/');
                return scan + 1;
            } else if (!is_ascii_space((unsigned char)c)) {
                last_non_ws = c;
            }
        }
        ++scan;
    }
    /* Unclosed quote fallback: recover at first '>' if present so malformed HTML stays readable. */
    if (quote) {
        for (const char *fb = p; fb < end; ++fb) {
            if (*fb == '>') {
                if (self_closing)
                    *self_closing = (fb > p && fb[-1] == '/');
                return fb + 1;
            }
        }
    }
    if (self_closing)
        *self_closing = false;
    return end;
}

static bool is_head_container_tag(const char *tag, size_t len)
{
    return name_ieq(tag, len, "title") || name_ieq(tag, len, "script") ||
           name_ieq(tag, len, "style") || name_ieq(tag, len, "noscript") ||
           name_ieq(tag, len, "noframes") || name_ieq(tag, len, "template");
}

static bool is_head_void_tag(const char *tag, size_t len)
{
    return name_ieq(tag, len, "base") || name_ieq(tag, len, "basefont") ||
           name_ieq(tag, len, "bgsound") || name_ieq(tag, len, "link") ||
           name_ieq(tag, len, "meta") || name_ieq(tag, len, "head");
}

static const char *skip_raw_element(const char *p, const char *end, const char *tag, size_t tag_len)
{
    while (p < end) {
        if (*p == '<' && p + 2 < end && p[1] == '/') {
            const char *name = p + 2;
            if ((size_t)(end - name) >= tag_len) {
                bool match = true;
                for (size_t i = 0; i < tag_len; ++i) {
                    if (ascii_lower((unsigned char)name[i]) != ascii_lower((unsigned char)tag[i])) {
                        match = false;
                        break;
                    }
                }
                if (match && tag_boundary(name + tag_len, end))
                    return skip_tag_end(name + tag_len, end, NULL);
            }
        }
        ++p;
    }
    return end;
}

static const char *skip_ignored_element(const char *p, const char *end, const char *tag, size_t tag_len)
{
    if (!name_ieq(tag, tag_len, "head"))
        return skip_raw_element(p, end, tag, tag_len);

    while (p < end) {
        if (is_ascii_space((unsigned char)*p)) {
            ++p;
            continue;
        }
        if (*p != '<') {
            /* Non-whitespace text outside head elements implicitly starts <body>. */
            return p;
        }
        if (end - p >= 4 && memcmp(p, "<!--", 4) == 0) {
            p = skip_comment(p + 4, end);
            continue;
        }
        if (p + 1 < end && (p[1] == '!' || p[1] == '?')) {
            p = skip_tag_end(p + 2, end, NULL);
            continue;
        }
        const char *t = p + 1;
        bool closing = false;
        if (t < end && *t == '/') {
            closing = true;
            ++t;
        }
        if (t >= end || !is_ascii_alpha((unsigned char)*t)) {
            /* Literal '<' text implicitly starts <body>. */
            return p;
        }
        const char *name_start = t;
        while (t < end && is_ascii_alnum((unsigned char)*t))
            ++t;
        size_t name_len = (size_t)(t - name_start);
        if (closing) {
            if (name_ieq(name_start, name_len, "head"))
                return skip_tag_end(t, end, NULL);
            if (is_head_container_tag(name_start, name_len) || is_head_void_tag(name_start, name_len)) {
                p = skip_tag_end(t, end, NULL);
                continue;
            }
            /* Closing a body/html tag implies <head> ended already. */
            return p;
        }
        if (is_head_container_tag(name_start, name_len)) {
            bool self_closing = false;
            p = skip_tag_end(t, end, &self_closing);
            if (!self_closing)
                p = skip_raw_element(p, end, name_start, name_len);
            continue;
        }
        if (is_head_void_tag(name_start, name_len)) {
            p = skip_tag_end(t, end, NULL);
            continue;
        }
        /* Any non-head opening tag (including <body>, <h1>, <p>, etc.) implicitly closes <head>. */
        return p;
    }
    return end;
}

static size_t utf8_chars(const unsigned char *p)
{
    if (*p < 0x80)
        return 1;
    size_t n = *p >= 0xF0 ? 4 : *p >= 0xE0 ? 3 : *p >= 0xC2 ? 2 : 1;
    for (size_t i = 1; i < n; i++)
        if ((p[i] & 0xC0) != 0x80)
            return 1;
    return n;
}

static size_t utf8_chars_bounded(const unsigned char *p, const unsigned char *end)
{
    if (p >= end)
        return 0;
    if (*p < 0x80)
        return 1;
    size_t n = *p >= 0xF0 ? 4 : *p >= 0xE0 ? 3 : *p >= 0xC2 ? 2 : 1;
    if ((size_t)(end - p) < n)
        return 1;
    for (size_t i = 1; i < n; i++)
        if ((p[i] & 0xC0) != 0x80)
            return 1;
    return n;
}

static void flatten_html_text(const char *in, size_t in_len, char *out, size_t *pos)
{
    const char *p = in;
    const char *end = in + in_len;

    while (p < end && *pos < TEXT_LIMIT) {
        if (*p == '<') {
            if (end - p >= 4 && memcmp(p, "<!--", 4) == 0) {
                p = skip_comment(p + 4, end);
                continue;
            }
            if (end - p >= 9 && name_ieq(p, 9, "<![cdata[")) {
                p += 9;
                while (p < end && *pos < TEXT_LIMIT) {
                    if (end - p >= 3 && p[0] == ']' && p[1] == ']' && p[2] == '>') {
                        p += 3;
                        break;
                    }
                    size_t clen = utf8_chars_bounded((const unsigned char *)p, (const unsigned char *)end);
                    emit_utf8(out, pos, p, clen);
                    p += clen;
                }
                continue;
            }
            if (p + 1 < end && (p[1] == '!' || p[1] == '?')) {
                p = skip_tag_end(p + 2, end, NULL);
                continue;
            }
            const char *t = p + 1;
            bool closing = false;
            if (t < end && *t == '/') {
                closing = true;
                ++t;
            }
            if (t < end && is_ascii_alpha((unsigned char)*t)) {
                const char *name_start = t;
                while (t < end && (is_ascii_alnum((unsigned char)*t) || *t == '-' || *t == ':'))
                    ++t;
                size_t name_len = (size_t)(t - name_start);
                bool self_closing = false;
                p = skip_tag_end(t, end, &self_closing);
                if (is_block_tag(name_start, name_len)) {
                    paragraph(out, pos);
                } else if (!closing && !self_closing && is_ignored_tag(name_start, name_len)) {
                    p = skip_ignored_element(p, end, name_start, name_len);
                }
                continue;
            }
            emit_byte(out, pos, '<');
            ++p;
            continue;
        }
        if (*p == '&') {
            uint32_t cp = 0;
            size_t consumed = decode_entity(p, end, &cp);
            if (consumed > 0) {
                char buf[4];
                size_t bytes = encode_utf8(cp, buf);
                if (bytes)
                    emit_utf8(out, pos, buf, bytes);
                p += consumed;
                continue;
            }
            emit_byte(out, pos, '&');
            ++p;
            continue;
        }
        size_t clen = utf8_chars_bounded((const unsigned char *)p, (const unsigned char *)end);
        emit_utf8(out, pos, p, clen);
        p += clen;
    }
}

static bool build_lines(SupportText *doc, const char *source)
{
    size_t length = strlen(source);
    doc->text = malloc(2 * length + 1);
    doc->lines = malloc((length + 1) * sizeof(*doc->lines));
    if (!doc->text || !doc->lines)
        return false;
    char *out = doc->text;
    while (*source) {
        const char *end = source, *space = NULL;
        size_t width = 0;
        while (*end && *end != '\n') {
            size_t n = utf8_chars((const unsigned char *)end);
            size_t cells = n >= 3 || *end == 'W' || *end == 'M' ? 2 : 1;
            if (width + cells > LINE_WIDTH)
                break;
            width += cells;
            if (*end == ' ' && end != source)
                space = end;
            end += n;
        }
        if (*end && *end != '\n' && *end != ' ' && space)
            end = space;
        doc->lines[doc->count++] = out;
        for (const char *p = source; p < end; ) {
            size_t n = utf8_chars((const unsigned char *)p);
            if (n == 1 && ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x80))
                *out++ = ' ';
            else {
                memcpy(out, p, n);
                out += n;
            }
            p += n;
        }
        *out++ = '\0';
        source = end;
        if (*source == '\n')
            ++source;
        else
            while (*source == ' ')
                ++source;
    }
    return doc->count > 0;
}

bool support_text_load(SupportText *doc, const char *path, bool html)
{
    support_text_free(doc);
    FILE *in = fopen(path, "rb");
    if (!in)
        return false;
    char *source = malloc(TEXT_LIMIT + 1);
    size_t n = source ? fread(source, 1, TEXT_LIMIT, in) : 0;
    bool ok = n && !ferror(in);
    fclose(in);
    if (ok) {
        source[n] = '\0';
        if (html) {
            char *decoded = NULL;
            const char *html_in = source;
            size_t html_len = n;
            if (n >= 2 && (unsigned char)source[0] == 0xFF && (unsigned char)source[1] == 0xFE) {
                decoded = decode_utf16_to_utf8((const unsigned char *)source, n, false, &html_len);
                html_in = decoded;
                ok = decoded != NULL;
            } else if (n >= 2 && (unsigned char)source[0] == 0xFE && (unsigned char)source[1] == 0xFF) {
                decoded = decode_utf16_to_utf8((const unsigned char *)source, n, true, &html_len);
                html_in = decoded;
                ok = decoded != NULL;
            } else if (n >= 3 && (unsigned char)source[0] == 0xEF && (unsigned char)source[1] == 0xBB &&
                       (unsigned char)source[2] == 0xBF &&
                       is_valid_utf8((const unsigned char *)source + 3, n - 3)) {
                html_in = source + 3;
                html_len = n - 3;
            } else if (!is_valid_utf8((const unsigned char *)source, n)) {
                decoded = cjk2utf(source, n, false);
                html_in = decoded;
                html_len = decoded ? strlen(decoded) : 0;
                ok = decoded != NULL;
            }
            char *flat = ok ? malloc(TEXT_LIMIT + 1) : NULL;
            ok = ok && flat != NULL;
            if (ok) {
                size_t pos = 0;
                flatten_html_text(html_in, html_len, flat, &pos);
                flat[pos] = '\0';
                ok = build_lines(doc, flat);
            }
            free(flat);
            free(decoded);
        } else {
            ok = build_lines(doc, source);
        }
    }
    free(source);
    if (!ok)
        support_text_free(doc);
    return ok;
}
