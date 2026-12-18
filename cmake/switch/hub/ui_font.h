#ifndef ALICEHUB_UI_FONT_H
#define ALICEHUB_UI_FONT_H

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * Shared unified CJK UI font discovery & TTC sub-face selection for
 * AliceHub Hub/Launcher (picker_renderer.h) and In-Game Menu (runtime_menu.c).
 *
 * Ensures Chinese, Japanese, and English UI text render with consistent stroke
 * weight and style instead of mixing Japanese-only bold Gothic (VL-Gothic /
 * MTLc3m) with thin MingTi fallback (HanaMinA).
 */

static inline bool ui_font_has_tag(const char *str, const char *tag)
{
    if (!str || !tag || !*tag)
        return false;
    size_t tag_len = strlen(tag);
    for (const char *p = str; *p; ++p) {
        if (strncmp(p, tag, tag_len) != 0)
            continue;
        bool left_ok = (p == str) || !isalnum((unsigned char)p[-1]);
        bool right_ok = !p[tag_len] || !isalnum((unsigned char)p[tag_len]);
        if (left_ok && right_ok)
            return true;
    }
    return false;
}

#if defined(FREETYPE_MAJOR) && defined(FREETYPE_MINOR)
static inline int ui_font_score_ttc_face(FT_Face face, bool prefer_jp)
{
    const char *fam = (face && face->family_name) ? face->family_name : "";
    const char *sty = (face && face->style_name) ? face->style_name : "";

    bool is_sc = ui_font_has_tag(fam, "SC") || ui_font_has_tag(fam, "CN") ||
                 ui_font_has_tag(fam, "Hans") || strstr(fam, "Simplified") != NULL;
    bool is_jp = ui_font_has_tag(fam, "JP") || ui_font_has_tag(fam, "Japan") ||
                 ui_font_has_tag(fam, "Jpan");
    bool is_mono = strstr(fam, "Mono") != NULL || ui_font_has_tag(fam, "HW") ||
                   strstr(fam, "Sharp") != NULL;
    bool is_regular = strstr(sty, "Regular") != NULL || strstr(sty, "Normal") != NULL ||
                      strstr(sty, "Book") != NULL;
    bool is_non_regular = (face && (face->style_flags & (FT_STYLE_FLAG_BOLD | FT_STYLE_FLAG_ITALIC)) != 0) ||
                          strstr(sty, "Bold") != NULL || strstr(sty, "Italic") != NULL ||
                          strstr(sty, "Oblique") != NULL || strstr(sty, "Thin") != NULL ||
                          strstr(sty, "Light") != NULL || strstr(sty, "Ultra") != NULL ||
                          strstr(sty, "Semi") != NULL || strstr(sty, "Demi") != NULL ||
                          strstr(sty, "Heavy") != NULL || strstr(sty, "Black") != NULL;

    int score = 0;
    if (prefer_jp) {
        if (is_jp)
            score += 100;
        else if (is_sc)
            score += 50;
    } else {
        if (is_sc)
            score += 100;
        else if (is_jp)
            score += 50;
    }

    if (is_regular && !is_non_regular)
        score += 30;
    else if (!is_non_regular && strstr(sty, "Medium") != NULL)
        score += 15;
    else if (!is_non_regular)
        score += 20;
    else
        score -= 25;

    if (is_mono)
        score -= 40;

    return score;
}
#endif

static inline bool ui_font_open_face(FT_Library lib, const char *path,
                                     bool prefer_jp, FT_Face *face_out)
{
    if (!lib || !path || !*path || !face_out)
        return false;
    *face_out = NULL;
    FT_Face best = NULL;
    if (FT_New_Face(lib, path, 0, &best) != 0 || !best)
        return false;

#if defined(FREETYPE_MAJOR) && defined(FREETYPE_MINOR)
    if (!best->charmap)
        (void)FT_Select_Charmap(best, FT_ENCODING_UNICODE);
    if (best->num_faces > 1) {
        int best_score = ui_font_score_ttc_face(best, prefer_jp);
        FT_Long limit = best->num_faces > 32 ? 32 : best->num_faces;
        for (FT_Long i = 1; i < limit; ++i) {
            FT_Face cand = NULL;
            if (FT_New_Face(lib, path, i, &cand) != 0 || !cand)
                continue;
            if (!cand->charmap && FT_Select_Charmap(cand, FT_ENCODING_UNICODE) != 0) {
                FT_Done_Face(cand);
                continue;
            }
            int score = ui_font_score_ttc_face(cand, prefer_jp);
            if (score > best_score) {
                FT_Done_Face(best);
                best = cand;
                best_score = score;
            } else {
                FT_Done_Face(cand);
            }
        }
    }
#else
    (void)prefer_jp;
#endif

    *face_out = best;
    return true;
}

static inline bool ui_font_face_covers_unified_cjk(FT_Face face)
{
    if (!face)
        return false;
#ifdef FREETYPE_MAJOR
    /* Probe common JIS+SC ('游') plus SC-only UI glyphs missing in VL-Gothic / MTLc3m. */
    static const unsigned long probe[] = {
        0x6E38ul, /* 游 */
        0x620Ful, /* 戏 */
        0x7EE7ul, /* 继 */
        0x5170ul, /* 兰 */
        0x8FD9ul, /* 这 */
    };
    for (size_t i = 0; i < sizeof(probe) / sizeof(*probe); ++i) {
        if (FT_Get_Char_Index(face, probe[i]) == 0)
            return false;
    }
#endif
    return true;
}

#ifdef ALICEHUB_LINUX
static inline bool ui_font_try_unified_cjk_path(FT_Library lib, const char *path,
                                                bool prefer_jp, FT_Face *face_out)
{
    FT_Face cand = NULL;
    if (!ui_font_open_face(lib, path, prefer_jp, &cand))
        return false;
    if (!ui_font_face_covers_unified_cjk(cand)) {
        FT_Done_Face(cand);
        return false;
    }
#ifdef FREETYPE_MAJOR
    if (FT_Get_Char_Index(cand, 'A') == 0) {
        FT_Done_Face(cand);
        return false;
    }
#endif
    *face_out = cand;
    return true;
}

static inline bool ui_font_open_system_cjk(FT_Library lib, bool prefer_jp, FT_Face *face_out)
{
    if (!lib || !face_out)
        return false;
    *face_out = NULL;

    const char *override_font = getenv("ALICEHUB_UI_FONT");
    if (override_font && *override_font) {
        if (ui_font_open_face(lib, override_font, prefer_jp, face_out))
            return true;
    }

    const char *no_sys = getenv("ALICEHUB_NO_SYSTEM_FONTS");
    if (no_sys && strcmp(no_sys, "1") == 0)
        return false;

#ifdef ALICEHUB_VITA
    /* PS Vita has no Linux /usr/share/fonts tree; check optional user override then fall through
     * directly to bundled app0:/assets/fonts/ without spamming missing-file syscalls. */
    if (ui_font_try_unified_cjk_path(lib, "ux0:data/AliceHub/ui_font.ttf", prefer_jp, face_out))
        return true;
    return false;
#endif

    /* Check user-installed font directories first (standard SteamOS read-only rootfs flow). */
    const char *home = getenv("HOME");
    if (home && home[0] == '/') {
        static const char *const user_subdirs[] = {
            ".local/share/fonts",
            ".fonts",
        };
        static const char *const user_files[] = {
            "NotoSansCJK-Regular.ttc",
            "NotoSansCJKsc-Regular.otf",
            "NotoSansSC-Regular.otf",
            "NotoSansSC-Regular.ttf",
            "SourceHanSans-Regular.ttc",
            "SourceHanSansCN-Regular.otf",
            "wqy-zenhei.ttc",
            "wqy-microhei.ttc",
        };
        char path[1024];
        for (size_t d = 0; d < sizeof(user_subdirs) / sizeof(*user_subdirs); ++d) {
            for (size_t f = 0; f < sizeof(user_files) / sizeof(*user_files); ++f) {
                int n = snprintf(path, sizeof(path), "%s/%s/%s",
                                 home, user_subdirs[d], user_files[f]);
                if (n > 0 && (size_t)n < sizeof(path) &&
                    ui_font_try_unified_cjk_path(lib, path, prefer_jp, face_out))
                    return true;
            }
        }
    }

#ifdef ALICEHUB_MACOS
    static const char *const macos_cjk[] = {
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/STHeiti Medium.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/Library/Fonts/Arial Unicode.ttf",
    };
    for (size_t i = 0; i < sizeof(macos_cjk) / sizeof(*macos_cjk); ++i) {
        if (ui_font_try_unified_cjk_path(lib, macos_cjk[i], prefer_jp, face_out))
            return true;
    }
#elif defined(ALICEHUB_WINDOWS)
    static const char *const win_cjk[] = {
        "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/msyh.ttf",
        "C:/Windows/Fonts/simhei.ttf",
        "C:/Windows/Fonts/YuGothR.ttc",
        "C:/Windows/Fonts/meiryo.ttc",
    };
    for (size_t i = 0; i < sizeof(win_cjk) / sizeof(*win_cjk); ++i) {
        if (ui_font_try_unified_cjk_path(lib, win_cjk[i], prefer_jp, face_out))
            return true;
    }
#endif

    static const char *const linux_cjk[] = {
        /* Arch / SteamOS */
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        /* Debian / Ubuntu */
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc",
        /* Fedora / RHEL / Bazzite / openSUSE */
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/TTF/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/OTF/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-sans-cjk-vf-fonts/NotoSansCJK-VF.otf.ttc",
        "/usr/share/fonts/google-noto-sans-cjk-vf-fonts/NotoSansCJK-VF.ttf.ttc",
        /* Adobe Source Han Sans & split Noto SC */
        "/usr/share/fonts/adobe-source-han-sans/SourceHanSans-Regular.ttc",
        "/usr/share/fonts/adobe-source-han-sans/SourceHanSansCN-Regular.otf",
        "/usr/share/fonts/opentype/noto/NotoSansCJKsc-Regular.otf",
        "/usr/share/fonts/noto-cjk/NotoSansCJKsc-Regular.otf",
        "/usr/share/fonts/truetype/noto/NotoSansSC-Regular.otf",
        "/usr/share/fonts/truetype/noto/NotoSansSC-Regular.ttf",
        /* WenQuanYi & Droid Sans Fallback */
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
        "/usr/share/fonts/wqy-microhei/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/droid/DroidSansFallbackFull.ttf",
    };
    for (size_t i = 0; i < sizeof(linux_cjk) / sizeof(*linux_cjk); ++i) {
        if (ui_font_try_unified_cjk_path(lib, linux_cjk[i], prefer_jp, face_out))
            return true;
    }

    return false;
}
#else
static inline void ui_font_switch_shared_order(bool prefer_jp, bool ascii,
                                               int order_out[PlSharedFontType_Total])
{
    size_t pos = 0;
#if defined(__SWITCH__) || defined(SDL_MAJOR_VERSION)
    static const int sc_order[] = {
        PlSharedFontType_ChineseSimplified,
        PlSharedFontType_ExtChineseSimplified,
        PlSharedFontType_Standard,
        PlSharedFontType_ChineseTraditional,
        PlSharedFontType_KO,
    };
    static const int jp_or_ascii_order[] = {
        PlSharedFontType_Standard,
        PlSharedFontType_ChineseSimplified,
        PlSharedFontType_ExtChineseSimplified,
        PlSharedFontType_ChineseTraditional,
        PlSharedFontType_KO,
    };
    const int *pref = (ascii || prefer_jp) ? jp_or_ascii_order : sc_order;
    const size_t pref_count = sizeof(sc_order) / sizeof(*sc_order);
    for (size_t i = 0; i < pref_count && pos < (size_t)PlSharedFontType_Total; ++i) {
        int t = pref[i];
        if (t >= 0 && t < PlSharedFontType_Total)
            order_out[pos++] = t;
    }
#else
    (void)prefer_jp;
    (void)ascii;
#endif
    for (int t = 0; t < PlSharedFontType_Total && pos < (size_t)PlSharedFontType_Total; ++t) {
        bool seen = false;
        for (size_t j = 0; j < pos; ++j) {
            if (order_out[j] == t) {
                seen = true;
                break;
            }
        }
        if (!seen)
            order_out[pos++] = t;
    }
}
#endif

#endif /* ALICEHUB_UI_FONT_H */
