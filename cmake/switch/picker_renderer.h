#ifndef ALICEHUB_PICKER_RENDERER_H
#define ALICEHUB_PICKER_RENDERER_H

#ifdef ALICEHUB_LINUX
#include <SDL.h>
#include <png.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>
#include "hub/platform.h"
#ifndef ALICEHUB_LINUX_U_TYPES
#define ALICEHUB_LINUX_U_TYPES
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#endif
#ifndef RGB565_FROM_RGB8
#define RGB565_FROM_RGB8(r, g, b) \
    ((u16)((((unsigned)(r) & 0xf8u) << 8) | (((unsigned)(g) & 0xfcu) << 3) | (((unsigned)(b) & 0xf8u) >> 3)))
#endif
#else
#include <switch.h>
#endif
#include <ctype.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdlib.h>
#include <string.h>
#include "hub/ui_font.h"
#if defined(ALICEHUB_PICKER_COMPRESSED_FONT_SIZE) || defined(ALICEHUB_LINUX)
#include <zlib.h>
#endif

#ifdef ALICEHUB_VITA
enum {
    PICKER_DESIGN_WIDTH = 1280, PICKER_DESIGN_HEIGHT = 720,
    PICKER_WIDTH = 960, PICKER_HEIGHT = 544, CARD_COUNT = 4,
    CARD_WIDTH = 274, ART_WIDTH = 250, ART_HEIGHT = 194,
    PICKER_GLYPH_CACHE_SIZE = 512,
};
#else
enum {
    PICKER_DESIGN_WIDTH = 1280, PICKER_DESIGN_HEIGHT = 720,
    PICKER_WIDTH = 1280, PICKER_HEIGHT = 720, CARD_COUNT = 4,
    CARD_WIDTH = 274, ART_WIDTH = 250, ART_HEIGHT = 194,
    PICKER_GLYPH_CACHE_SIZE = 512,
};
#endif

static inline int picker_sx(int v)
{
#ifdef ALICEHUB_VITA
    return (v * PICKER_WIDTH + (v >= 0 ? PICKER_DESIGN_WIDTH / 2 : -PICKER_DESIGN_WIDTH / 2)) / PICKER_DESIGN_WIDTH;
#else
    return v;
#endif
}

static inline int picker_sy(int v)
{
#ifdef ALICEHUB_VITA
    return (v * PICKER_HEIGHT + (v >= 0 ? PICKER_DESIGN_HEIGHT / 2 : -PICKER_DESIGN_HEIGHT / 2)) / PICKER_DESIGN_HEIGHT;
#else
    return v;
#endif
}

static inline int picker_sdim_x(int v)
{
#ifdef ALICEHUB_VITA
    if (v <= 0)
        return v;
    int s = (v * PICKER_WIDTH + PICKER_DESIGN_WIDTH / 2) / PICKER_DESIGN_WIDTH;
    return s > 0 ? s : 1;
#else
    return v;
#endif
}

static inline int picker_sdim_y(int v)
{
#ifdef ALICEHUB_VITA
    if (v <= 0)
        return v;
    int s = (v * PICKER_HEIGHT + PICKER_DESIGN_HEIGHT / 2) / PICKER_DESIGN_HEIGHT;
    return s > 0 ? s : 1;
#else
    return v;
#endif
}

typedef struct {
    u32 codepoint;
    uint16_t size;
    int16_t advance_x;
    int16_t bitmap_left;
    int16_t bitmap_top;
    uint16_t width;
    uint16_t rows;
    u8 *bitmap;
    uint32_t cap;
    bool valid;
} PickerCachedGlyph;

enum {
    INK = 0xF2F4FA, MUTED = 0x99A3B8, PRIMARY = 0x8EA4FF,
    ON_PRIMARY = 0x0B1238, SURFACE = 0x151926, SURFACE_HI = 0x1D2335,
    VARIANT = 0x20273B, CHIP = 0x253057, OUTLINE = 0x313C56,
    WARN = 0xFFCB6B,
    ACCENT_ROSE = 0xE14B86, ACCENT_CYAN = 0x38BDF8,
    ACCENT_AMBER = 0xF59E0B, ACCENT_GREEN = 0x4ADE80,
    BG_TOP = 0x131729, BG_BOTTOM = 0x0A0C12,
};

#ifdef ALICEHUB_LINUX
enum { PICKER_MAX_FACES = 16 };

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    uint16_t *staging;
    bool quit_requested;
    bool fullscreen;
    FT_Library library;
    FT_Face faces[PICKER_MAX_FACES];
    int face_sizes[PICKER_MAX_FACES];
    size_t face_count;
    unsigned char *fallback_data;
    bool prefer_jp;
    int text_size;
    PickerCachedGlyph *glyph_cache;
    u16 *pixels;
    u32 stride;
} Picker;

static inline ssize_t decode_utf8(u32 *out, const u8 *in)
{
    u8 b0 = in[0];
    if (b0 < 0x80) {
        *out = b0;
        return 1;
    }
    if ((b0 & 0xe0u) == 0xc0u) {
        u8 b1 = in[1];
        if ((b1 & 0xc0u) != 0x80u)
            return -1;
        u32 cp = ((u32)(b0 & 0x1fu) << 6) | (u32)(b1 & 0x3fu);
        if (cp < 0x80u)
            return -1;
        *out = cp;
        return 2;
    }
    if ((b0 & 0xf0u) == 0xe0u) {
        u8 b1 = in[1], b2 = in[2];
        if ((b1 & 0xc0u) != 0x80u || (b2 & 0xc0u) != 0x80u)
            return -1;
        u32 cp = ((u32)(b0 & 0x0fu) << 12) | ((u32)(b1 & 0x3fu) << 6) | (u32)(b2 & 0x3fu);
        if (cp < 0x800u || (cp >= 0xd800u && cp <= 0xdfffu))
            return -1;
        *out = cp;
        return 3;
    }
    if ((b0 & 0xf8u) == 0xf0u) {
        u8 b1 = in[1], b2 = in[2], b3 = in[3];
        if ((b1 & 0xc0u) != 0x80u || (b2 & 0xc0u) != 0x80u || (b3 & 0xc0u) != 0x80u)
            return -1;
        u32 cp = ((u32)(b0 & 0x07u) << 18) | ((u32)(b1 & 0x3fu) << 12) |
                 ((u32)(b2 & 0x3fu) << 6) | (u32)(b3 & 0x3fu);
        if (cp < 0x10000u || cp > 0x10ffffu)
            return -1;
        *out = cp;
        return 4;
    }
    return -1;
}

static inline void picker_add_face(Picker *picker, FT_Face face)
{
    if (!face)
        return;
    if (picker->face_count >= PICKER_MAX_FACES) {
        FT_Done_Face(face);
        return;
    }
    int sz = picker->text_size > 0 ? picker->text_size : 24;
    FT_Set_Pixel_Sizes(face, 0, (FT_UInt)sz);
    picker->face_sizes[picker->face_count] = sz;
    picker->faces[picker->face_count++] = face;
}

static inline void picker_add_font_file(Picker *picker, const char *path)
{
    if (!path || !*path || picker->face_count >= PICKER_MAX_FACES)
        return;
    FT_Face face = NULL;
    if (ui_font_open_face(picker->library, path, picker->prefer_jp, &face))
        picker_add_face(picker, face);
}

static inline void picker_free_faces(Picker *picker)
{
    for (size_t i = 0; i < picker->face_count; ++i) {
        if (picker->faces[i])
            FT_Done_Face(picker->faces[i]);
        picker->faces[i] = NULL;
        picker->face_sizes[i] = 0;
    }
    picker->face_count = 0;
}

static inline void picker_set_window_icon(SDL_Window *window, const char *path)
{
    if (!window || !path)
        return;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return;
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (png_image_begin_read_from_stdio(&image, fp) &&
        image.width > 0 && image.height > 0 && image.width <= 512 && image.height <= 512) {
        image.format = PNG_FORMAT_RGBA;
        unsigned char *pixels = malloc(PNG_IMAGE_SIZE(image));
        if (pixels && png_image_finish_read(&image, NULL, pixels, 0, NULL)) {
            SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormatFrom(
                pixels, (int)image.width, (int)image.height, 32,
                (int)(image.width * 4), SDL_PIXELFORMAT_RGBA32);
            if (surf) {
                SDL_SetWindowIcon(window, surf);
                SDL_FreeSurface(surf);
            }
        }
        free(pixels);
    }
    png_image_free(&image);
    fclose(fp);
}
#else
typedef struct {
    Framebuffer fb;
    FT_Library library;
    FT_Face bundled[2];
    int bundled_sizes[2];
    unsigned char *fallback_data;
    FT_Face shared[PlSharedFontType_Total];
    int shared_sizes[PlSharedFontType_Total];
    bool shared_attempted;
    bool shared_open;
    bool bundled_attempted;
    bool prefer_jp;
    int text_size;
    PickerCachedGlyph *glyph_cache;
    u16 *pixels;
    u32 stride;
} Picker;
#endif

static inline void picker_invalidate_glyph_cache(Picker *picker)
{
    if (!picker || !picker->glyph_cache)
        return;
    for (size_t i = 0; i < PICKER_GLYPH_CACHE_SIZE; ++i)
        picker->glyph_cache[i].valid = false;
}

#ifdef ALICEHUB_LINUX
static inline bool picker_load_faces(Picker *picker)
{
    picker_free_faces(picker);

    /* Tier 1: Unified system/user CJK sans-serif (SC or JP proportional Regular sub-face). */
    FT_Face sys_cjk = NULL;
    if (ui_font_open_system_cjk(picker->library, picker->prefer_jp, &sys_cjk))
        picker_add_face(picker, sys_cjk);

    /* Tier 2: Bundled fonts — unified CJK (HanaMinA) BEFORE Japanese-only Gothic (VL-Gothic /
     * MTLc3m) so even on minimal systems without Noto/WQY/SourceHan, CJK strings never mix
     * bold Gothic with thin MingTi. Opened via file-backed FT_New_Face (FT_Stream) so the
     * 22 MiB HanaMinA.ttf is never read wholly into heap RAM (critical on PS Vita). */
    static const char *const bundled_rels[] = {
        "fonts/HanaMinA.ttf",
        "fonts/VL-Gothic-Regular.ttf",
        "fonts/MTLc3m.ttf",
    };
    for (size_t i = 0; i < sizeof(bundled_rels) / sizeof(*bundled_rels); ++i) {
        char path[HUB_PATH_SIZE];
        if (hub_asset_path(path, bundled_rels[i]))
            picker_add_font_file(picker, path);
    }

#ifndef ALICEHUB_VITA
    static const char *const system_fallback_fonts[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    };
    for (size_t i = 0; i < sizeof(system_fallback_fonts) / sizeof(*system_fallback_fonts); ++i)
        picker_add_font_file(picker, system_fallback_fonts[i]);
#endif
    return picker->face_count > 0;
}
#else
static inline bool picker_load_shared_fonts(Picker *picker)
{
    if (!picker->shared_attempted) {
        picker->shared_attempted = true;
        picker->shared_open = R_SUCCEEDED(plInitialize(PlServiceType_User));
        if (picker->shared_open) {
            for (int i = 0; i < PlSharedFontType_Total; ++i) {
                PlFontData font;
                if (R_SUCCEEDED(plGetSharedFontByType(&font, i)) &&
                    !FT_New_Memory_Face(picker->library, font.address, font.size, 0, &picker->shared[i])) {
                    FT_Set_Pixel_Sizes(picker->shared[i], 0, (FT_UInt)picker->text_size);
                    picker->shared_sizes[i] = picker->text_size;
                }
            }
        }
    }
    for (int i = 0; i < PlSharedFontType_Total; ++i) {
        if (picker->shared[i])
            return true;
    }
    return false;
}

static inline void picker_load_bundled_fonts(Picker *picker)
{
    if (picker->bundled_attempted)
        return;
    picker->bundled_attempted = true;
    int sz = picker->text_size > 0 ? picker->text_size : 24;

    /* Slot 0: Unified CJK (HanaMinA) first so fallback never mixes bold Gothic + thin MingTi.
     * Prefer file-backed FT_New_Face (FT_Stream) before decompressing the 22 MiB .gz into heap. */
    static const char *const unified_candidates[] = {
        "romfs:/fonts/HanaMinA.ttf",
        "sdmc:/switch/alicehub/assets/fonts/HanaMinA.ttf",
    };
    for (size_t i = 0; i < sizeof(unified_candidates) / sizeof(*unified_candidates); ++i) {
        if (!FT_New_Face(picker->library, unified_candidates[i], 0, &picker->bundled[0]))
            break;
    }
#ifdef ALICEHUB_PICKER_COMPRESSED_FONT_SIZE
    if (!picker->bundled[0]) {
        gzFile compressed = gzopen("romfs:/fonts/HanaMinA.ttf.gz", "rb");
        if (compressed) {
            const int size = ALICEHUB_PICKER_COMPRESSED_FONT_SIZE;
            unsigned char *data = malloc(size);
            int bytes = data ? gzread(compressed, data, size) : -1;
            if (gzclose(compressed) == Z_OK && bytes == size &&
                !FT_New_Memory_Face(picker->library, data, size, 0, &picker->bundled[0]))
                picker->fallback_data = data;
            else
                free(data);
        }
    }
#endif
    if (picker->bundled[0]) {
        FT_Set_Pixel_Sizes(picker->bundled[0], 0, (FT_UInt)sz);
        picker->bundled_sizes[0] = sz;
    }

    /* Slot 1: Last-resort bundled Japanese Gothic when HanaMinA is unavailable. */
#if defined(ALICEHUB_SWITCH_XSYSTEM4) || defined(ALICEHUB_SWITCH_HUB)
    static const char *const secondary_candidates[] = {
        "romfs:/fonts/VL-Gothic-Regular.ttf",
        "sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf",
        "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
    };
#else
    static const char *const secondary_candidates[] = {
        "romfs:/fonts/MTLc3m.ttf",
        "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
        "sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf",
    };
#endif
    for (size_t i = 0; i < sizeof(secondary_candidates) / sizeof(*secondary_candidates); ++i) {
        if (!FT_New_Face(picker->library, secondary_candidates[i], 0, &picker->bundled[1])) {
            FT_Set_Pixel_Sizes(picker->bundled[1], 0, (FT_UInt)sz);
            picker->bundled_sizes[1] = sz;
            break;
        }
    }
}
#endif

static inline bool picker_load_fonts(Picker *picker)
{
    picker->text_size = picker_sdim_y(24);
    if (!picker->glyph_cache)
        picker->glyph_cache = calloc(PICKER_GLYPH_CACHE_SIZE, sizeof(*picker->glyph_cache));
    if (!picker->library && FT_Init_FreeType(&picker->library))
        return false;
#ifdef ALICEHUB_LINUX
    return picker_load_faces(picker);
#else
    /* Prefer Nintendo Switch's unified OS shared sans-serif font family FIRST! */
    if (picker_load_shared_fonts(picker))
        return true;
    picker_load_bundled_fonts(picker);
    return picker->bundled[0] || picker->bundled[1];
#endif
}

static inline void picker_set_prefer_jp(Picker *picker, bool prefer_jp)
{
    if (!picker || picker->prefer_jp == prefer_jp)
        return;
    picker->prefer_jp = prefer_jp;
    picker_invalidate_glyph_cache(picker);
#ifdef ALICEHUB_LINUX
    if (picker->library)
        (void)picker_load_faces(picker);
#endif
}

static inline void picker_ensure_face_size(FT_Face face, int *cached_size, int target_size)
{
    if (*cached_size != target_size) {
        FT_Set_Pixel_Sizes(face, 0, (FT_UInt)target_size);
        *cached_size = target_size;
    }
}

static inline FT_GlyphSlot picker_glyph(Picker *picker, u32 codepoint)
{
#ifdef FT_LOAD_NO_BITMAP
    const int load_flags = FT_LOAD_RENDER | FT_LOAD_NO_BITMAP;
#else
    const int load_flags = FT_LOAD_RENDER;
#endif
#ifdef ALICEHUB_LINUX
    for (size_t i = 0; i < picker->face_count; ++i) {
        FT_Face face = picker->faces[i];
        if (face && FT_Get_Char_Index(face, codepoint)) {
            picker_ensure_face_size(face, &picker->face_sizes[i], picker->text_size);
            if (!FT_Load_Char(face, codepoint, load_flags))
                return face->glyph;
        }
    }
    if (picker->face_count && picker->faces[0]) {
        picker_ensure_face_size(picker->faces[0], &picker->face_sizes[0], picker->text_size);
        if (!FT_Load_Char(picker->faces[0], '?', load_flags))
            return picker->faces[0]->glyph;
    }
    return NULL;
#else
    if (!picker->shared_attempted)
        (void)picker_load_shared_fonts(picker);
    int order[PlSharedFontType_Total];
    ui_font_switch_shared_order(picker->prefer_jp, codepoint < 0x80u, order);
    for (int i = 0; i < PlSharedFontType_Total; ++i) {
        int slot = order[i];
        FT_Face face = picker->shared[slot];
        if (face && FT_Get_Char_Index(face, codepoint)) {
            picker_ensure_face_size(face, &picker->shared_sizes[slot], picker->text_size);
            if (!FT_Load_Char(face, codepoint, load_flags))
                return face->glyph;
        }
    }
    if (!picker->bundled_attempted)
        picker_load_bundled_fonts(picker);
    for (size_t i = 0; i < sizeof(picker->bundled) / sizeof(*picker->bundled); ++i) {
        FT_Face face = picker->bundled[i];
        if (face && FT_Get_Char_Index(face, codepoint)) {
            picker_ensure_face_size(face, &picker->bundled_sizes[i], picker->text_size);
            if (!FT_Load_Char(face, codepoint, load_flags))
                return face->glyph;
        }
    }
    for (int i = 0; i < PlSharedFontType_Total; ++i) {
        int slot = order[i];
        if (picker->shared[slot]) {
            picker_ensure_face_size(picker->shared[slot], &picker->shared_sizes[slot], picker->text_size);
            return !FT_Load_Char(picker->shared[slot], '?', load_flags) ? picker->shared[slot]->glyph : NULL;
        }
    }
    if (picker->bundled[0]) {
        picker_ensure_face_size(picker->bundled[0], &picker->bundled_sizes[0], picker->text_size);
        return !FT_Load_Char(picker->bundled[0], '?', load_flags) ? picker->bundled[0]->glyph : NULL;
    }
    if (picker->bundled[1]) {
        picker_ensure_face_size(picker->bundled[1], &picker->bundled_sizes[1], picker->text_size);
        return !FT_Load_Char(picker->bundled[1], '?', load_flags) ? picker->bundled[1]->glyph : NULL;
    }
    return NULL;
#endif
}

static inline const PickerCachedGlyph *picker_glyph_cached(Picker *picker, u32 codepoint)
{
    if (!picker->glyph_cache || picker->text_size <= 0 || picker->text_size > 0xffff)
        return NULL;
    size_t idx = ((codepoint * 2654435761u) ^ ((u32)picker->text_size * 40503u)) & (PICKER_GLYPH_CACHE_SIZE - 1);
    PickerCachedGlyph *e = &picker->glyph_cache[idx];
    if (e->valid && e->codepoint == codepoint && e->size == (uint16_t)picker->text_size)
        return e;
    FT_GlyphSlot slot = picker_glyph(picker, codepoint);
    if (!slot)
        return NULL;
    const FT_Bitmap *bmp = &slot->bitmap;
    unsigned w = 0, h = 0;
    bool is_mono = false;
    if (bmp->buffer && bmp->pitch > 0 && bmp->width <= 0xffffu && bmp->rows <= 0xffffu) {
        if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY && bmp->pitch >= (int)bmp->width) {
            w = bmp->width;
            h = bmp->rows;
#ifdef FT_LOAD_NO_BITMAP
        } else if (bmp->pixel_mode == FT_PIXEL_MODE_MONO &&
                   bmp->pitch >= (int)((bmp->width + 7u) / 8u)) {
            w = bmp->width;
            h = bmp->rows;
            is_mono = true;
#endif
        }
    }
    uint32_t need = (uint32_t)w * (uint32_t)h;
    if (need > e->cap) {
        u8 *buf = realloc(e->bitmap, need);
        if (!buf) {
            e->valid = false;
            return NULL;
        }
        e->bitmap = buf;
        e->cap = need;
    }
    if (is_mono) {
        for (unsigned r = 0; r < h; ++r) {
            const u8 *src_row = bmp->buffer + (size_t)r * (size_t)bmp->pitch;
            u8 *dst_row = e->bitmap + (size_t)r * w;
            for (unsigned c = 0; c < w; ++c)
                dst_row[c] = (src_row[c >> 3] & (0x80u >> (c & 7u))) ? 255u : 0u;
        }
    } else {
        for (unsigned r = 0; r < h; ++r)
            memcpy(e->bitmap + (size_t)r * w, bmp->buffer + (size_t)r * (size_t)bmp->pitch, w);
    }
    e->codepoint = codepoint;
    e->size = (uint16_t)picker->text_size;
    e->advance_x = (int16_t)(slot->advance.x >> 6);
    e->bitmap_left = (int16_t)slot->bitmap_left;
    e->bitmap_top = (int16_t)slot->bitmap_top;
    e->width = (uint16_t)w;
    e->rows = (uint16_t)h;
    e->valid = true;
    return e;
}

static inline void picker_font_size(Picker *picker, int size)
{
    picker->text_size = picker_sdim_y(size);
}

static inline u16 picker_rgb(unsigned color)
{
    return RGB565_FROM_RGB8((color >> 16) & 255, (color >> 8) & 255, color & 255);
}

static inline u16 picker_rgb_dither(unsigned color, int x, int y)
{
    static const unsigned bayer[4] = {0u, 4u, 6u, 2u};
    unsigned d = bayer[((y & 1) << 1) | (x & 1)];
    unsigned r = ((color >> 16) & 255u) + d;
    unsigned g = ((color >> 8) & 255u) + (d >> 1);
    unsigned b = (color & 255u) + d;
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    return RGB565_FROM_RGB8(r, g, b);
}

static inline unsigned picker_mix(unsigned from, unsigned to, unsigned alpha)
{
    unsigned rb = ((from & 0xff00ff) * (255 - alpha) + (to & 0xff00ff) * alpha) >> 8;
    unsigned g = ((from & 0x00ff00) * (255 - alpha) + (to & 0x00ff00) * alpha) >> 8;
    return (rb & 0xff00ff) | (g & 0x00ff00);
}

static inline unsigned picker_unpack_rgb565(u16 c)
{
    unsigned r = ((unsigned)(c >> 11) * 255u) / 31u;
    unsigned g = (((unsigned)(c >> 5) & 0x3fu) * 255u) / 63u;
    unsigned b = ((unsigned)(c & 0x1fu) * 255u) / 31u;
    return (r << 16) | (g << 8) | b;
}

static inline u16 picker_blend_rgb565(u16 dst, u16 src, unsigned alpha255)
{
    if (alpha255 == 0u)
        return dst;
    if (alpha255 >= 255u)
        return src;
    unsigned a = (alpha255 + 4u) >> 3;
    if (a == 0u)
        return dst;
    if (a >= 32u)
        return src;
    unsigned inv = 32u - a;
    u32 d = ((u32)dst | ((u32)dst << 16)) & 0x07e0f81fu;
    u32 s = ((u32)src | ((u32)src << 16)) & 0x07e0f81fu;
    u32 out = ((d * inv + s * a) >> 5) & 0x07e0f81fu;
    return (u16)(out | (out >> 16));
}

static inline unsigned picker_isqrt32(u32 v)
{
    u32 res = 0;
    u32 bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit != 0) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return (unsigned)res;
}

static inline unsigned picker_corner_alpha(int col, int row, int w, int h, int radius)
{
    if (radius <= 0)
        return 255u;
    int max_r = (w < h ? w : h) / 2;
    if (radius > max_r)
        radius = max_r;
    if (radius <= 0)
        return 255u;
    int dx_px = 0, dy_px = 0;
    if (col < radius)
        dx_px = radius - col - 1;
    else if (col >= w - radius)
        dx_px = col - (w - radius);
    else
        return 255u;
    if (row < radius)
        dy_px = radius - row - 1;
    else if (row >= h - radius)
        dy_px = row - (h - radius);
    else
        return 255u;
    /* Evaluate Euclidean distance at pixel center in 1/16 px fixed point for crisp AA corners. */
    u32 dx = (u32)(dx_px * 16 + 8);
    u32 dy = (u32)(dy_px * 16 + 8);
    unsigned dist = picker_isqrt32(dx * dx + dy * dy);
    unsigned r16 = (unsigned)radius * 16u;
    if (dist <= r16 - 8u)
        return 255u;
    if (dist >= r16 + 8u)
        return 0u;
    return ((r16 + 8u - dist) * 255u) / 16u;
}

static inline void picker_text(Picker *picker, int x, int baseline, int right, unsigned color, const char *text)
{
    if (!text)
        return;
    x = picker_sx(x);
    baseline = picker_sy(baseline);
    right = picker_sx(right);
    const int ellipsis_pad = picker_sdim_x(12);
    u16 fg_rgb = picker_rgb(color);
    while (*text && x < right) {
        u32 codepoint;
        ssize_t bytes = decode_utf8(&codepoint, (const u8 *)text);
        if (bytes <= 0) {
            codepoint = '?';
            bytes = 1;
        }
        text += bytes;
        if (codepoint < 0x20 || codepoint == 0x7f)
            codepoint = '?';
        const PickerCachedGlyph *cached = picker_glyph_cached(picker, codepoint);
        if (cached) {
            bool cropped = x + cached->advance_x + (*text ? ellipsis_pad : 0) > right;
            if (cropped && !(cached = picker_glyph_cached(picker, 0x2026)))
                break;
            for (unsigned row = 0; row < cached->rows; ++row) {
                int y = baseline - cached->bitmap_top + (int)row;
                if (y < 0 || y >= PICKER_HEIGHT)
                    continue;
                u16 *dst = picker->pixels + y * picker->stride;
                const u8 *src = cached->bitmap + (size_t)row * cached->width;
                for (unsigned col = 0; col < cached->width; ++col) {
                    int px = x + cached->bitmap_left + (int)col;
                    u8 shade = src[col];
                    if (px >= 0 && px < right && px < PICKER_WIDTH && shade) {
                        if (shade == 255) {
                            dst[px] = fg_rgb;
                        } else {
                            u16 bg = dst[px];
                            unsigned background = ((bg & 0xf800u) << 8) | ((bg & 0x07e0u) << 5) | ((bg & 0x001fu) << 3);
                            dst[px] = picker_rgb(picker_mix(background, color, shade));
                        }
                    }
                }
            }
            x += cached->advance_x;
            if (cropped)
                break;
            continue;
        }
        FT_GlyphSlot glyph = picker_glyph(picker, codepoint);
        if (!glyph)
            continue;
        bool cropped = x + (glyph->advance.x >> 6) + (*text ? ellipsis_pad : 0) > right;
        if (cropped && !(glyph = picker_glyph(picker, 0x2026)))
            break;
        const FT_Bitmap *bitmap = &glyph->bitmap;
        bool is_gray = bitmap->buffer && bitmap->pixel_mode == FT_PIXEL_MODE_GRAY &&
                       bitmap->pitch > 0 && bitmap->pitch >= (int)bitmap->width;
        bool is_mono = false;
#ifdef FT_LOAD_NO_BITMAP
        is_mono = !is_gray && bitmap->buffer && bitmap->pixel_mode == FT_PIXEL_MODE_MONO &&
                  bitmap->pitch > 0 && bitmap->pitch >= (int)((bitmap->width + 7u) / 8u);
#endif
        if (is_gray || is_mono) {
            for (unsigned row = 0; row < bitmap->rows; ++row) {
                int y = baseline - glyph->bitmap_top + (int)row;
                if (y < 0 || y >= PICKER_HEIGHT)
                    continue;
                u16 *dst = picker->pixels + y * picker->stride;
                const u8 *src = bitmap->buffer + (size_t)row * (size_t)bitmap->pitch;
                for (unsigned col = 0; col < bitmap->width; ++col) {
                    int px = x + glyph->bitmap_left + (int)col;
                    u8 shade = is_mono
                        ? ((src[col >> 3] & (0x80u >> (col & 7u))) ? 255u : 0u)
                        : src[col];
                    if (px >= 0 && px < right && px < PICKER_WIDTH && shade) {
                        if (shade == 255) {
                            dst[px] = fg_rgb;
                        } else {
                            u16 bg = dst[px];
                            unsigned background = ((bg & 0xf800u) << 8) | ((bg & 0x07e0u) << 5) | ((bg & 0x001fu) << 3);
                            dst[px] = picker_rgb(picker_mix(background, color, shade));
                        }
                    }
                }
            }
        }
        x += glyph->advance.x >> 6;
        if (cropped)
            break;
    }
}

static inline void picker_begin(Picker *picker, bool clear)
{
#ifdef ALICEHUB_LINUX
    picker->pixels = picker->staging;
    picker->stride = PICKER_WIDTH;
    if (clear && picker->pixels)
        memset(picker->pixels, 0, PICKER_WIDTH * PICKER_HEIGHT * sizeof(*picker->pixels));
#else
    u32 stride;
    picker->pixels = framebufferBegin(&picker->fb, &stride);
    picker->stride = stride / sizeof(*picker->pixels);
    if (clear)
        memset(picker->pixels, 0, stride * PICKER_HEIGHT);
#endif
}

static inline void picker_present_buffer(Picker *picker, const u16 *src)
{
#ifdef ALICEHUB_LINUX
    if (!picker->renderer || !picker->texture || !src)
        return;
    SDL_UpdateTexture(picker->texture, NULL, src, PICKER_WIDTH * (int)sizeof(uint16_t));
    SDL_SetRenderDrawColor(picker->renderer, 0x0e, 0x10, 0x14, 0xff);
    SDL_RenderClear(picker->renderer);
    SDL_RenderCopy(picker->renderer, picker->texture, NULL, NULL);
    SDL_RenderPresent(picker->renderer);
#else
    (void)src;
    framebufferEnd(&picker->fb);
#endif
}

static inline void picker_present(Picker *picker)
{
#ifdef ALICEHUB_LINUX
    picker_present_buffer(picker, picker->staging);
#else
    framebufferEnd(&picker->fb);
#endif
}

static inline void picker_label(Picker *picker, int x, int baseline, int right, int size, unsigned color, const char *text)
{
    picker_font_size(picker, size);
    picker_text(picker, x, baseline, right, color, text);
}

static inline int picker_text_width(Picker *picker, int size, const char *text)
{
    if (!text || !*text)
        return 0;
    picker_font_size(picker, size);
    int w = 0;
    while (*text) {
        u32 codepoint;
        ssize_t bytes = decode_utf8(&codepoint, (const u8 *)text);
        if (bytes <= 0) {
            codepoint = '?';
            bytes = 1;
        }
        text += bytes;
        if (codepoint < 0x20 || codepoint == 0x7f)
            codepoint = '?';
        const PickerCachedGlyph *cached = picker_glyph_cached(picker, codepoint);
        if (cached) {
            w += cached->advance_x;
        } else {
            FT_GlyphSlot glyph = picker_glyph(picker, codepoint);
            if (glyph)
                w += (int)(glyph->advance.x >> 6);
        }
    }
#ifdef ALICEHUB_VITA
    return (w * PICKER_DESIGN_WIDTH + PICKER_WIDTH - 1) / PICKER_WIDTH;
#else
    return w;
#endif
}

static inline void picker_label_centered(Picker *picker, int x, int y, int w, int h,
                                         int size, unsigned color, const char *text)
{
    if (!text || !*text || w <= 0 || h <= 0)
        return;
    int tw = picker_text_width(picker, size, text);
    bool fits = tw <= w - 8;
    int tx = fits ? x + (w - tw) / 2 : x + 4;
    int right = fits ? x + w + 14 : x + w - 4;
    if (right > PICKER_DESIGN_WIDTH)
        right = PICKER_DESIGN_WIDTH;
    int baseline = y + (h + (size * 7) / 10) / 2;
    picker_label(picker, tx, baseline, right, size, color, text);
}

static inline int rounded_inset(int w, int h, int radius, int y)
{
    int dy = radius - (y < h / 2 ? y : h - y - 1);
    int inset = 0;
    if (dy > 0)
        while (inset < w / 2 && (radius - inset) * (radius - inset) + dy * dy > radius * radius)
            ++inset;
    return inset;
}

static inline void picker_panel_alpha(Picker *picker, int x, int y, int w, int h,
                                      int radius, unsigned color, unsigned alpha255)
{
    if (!picker->pixels || w <= 0 || h <= 0 || alpha255 == 0u)
        return;
#ifdef ALICEHUB_VITA
    int sx0 = picker_sx(x);
    int sy0 = picker_sy(y);
    int sx1 = picker_sx(x + w);
    int sy1 = picker_sy(y + h);
    x = sx0;
    y = sy0;
    w = sx1 > sx0 ? (sx1 - sx0) : 1;
    h = sy1 > sy0 ? (sy1 - sy0) : 1;
    radius = radius > 0 ? picker_sdim_x(radius) : 0;
#endif
    int max_r = (w < h ? w : h) / 2;
    if (radius > max_r)
        radius = max_r;
    if (radius < 0)
        radius = 0;
    u16 fill = picker_rgb(color);
    int row_start = y < 0 ? -y : 0;
    int row_end = y + h > PICKER_HEIGHT ? PICKER_HEIGHT - y : h;
    int col_min = x < 0 ? -x : 0;
    int col_max = x + w > PICKER_WIDTH ? PICKER_WIDTH - x : w;
    if (row_start >= row_end || col_min >= col_max)
        return;
    for (int row = row_start; row < row_end; ++row) {
        u16 *pixels = picker->pixels + (size_t)(y + row) * picker->stride + x;
        bool in_corner_band = radius > 0 && (row < radius || row >= h - radius);
        if (!in_corner_band) {
            if (alpha255 >= 255u) {
                for (int col = col_min; col < col_max; ++col)
                    pixels[col] = fill;
            } else {
                for (int col = col_min; col < col_max; ++col)
                    pixels[col] = picker_blend_rgb565(pixels[col], fill, alpha255);
            }
            continue;
        }
        int mid_l = radius > col_min ? radius : col_min;
        int mid_r = (w - radius) < col_max ? (w - radius) : col_max;
        for (int col = col_min; col < mid_l && col < col_max; ++col) {
            unsigned cov = picker_corner_alpha(col, row, w, h, radius);
            if (!cov)
                continue;
            unsigned a = (cov * alpha255 + 127u) / 255u;
            pixels[col] = a >= 255u ? fill : picker_blend_rgb565(pixels[col], fill, a);
        }
        if (mid_l < mid_r) {
            if (alpha255 >= 255u) {
                for (int col = mid_l; col < mid_r; ++col)
                    pixels[col] = fill;
            } else {
                for (int col = mid_l; col < mid_r; ++col)
                    pixels[col] = picker_blend_rgb565(pixels[col], fill, alpha255);
            }
        }
        int right_start = mid_r > col_min ? mid_r : col_min;
        for (int col = right_start; col < col_max; ++col) {
            unsigned cov = picker_corner_alpha(col, row, w, h, radius);
            if (!cov)
                continue;
            unsigned a = (cov * alpha255 + 127u) / 255u;
            pixels[col] = a >= 255u ? fill : picker_blend_rgb565(pixels[col], fill, a);
        }
    }
}

static inline void picker_panel(Picker *picker, int x, int y, int w, int h, int radius, unsigned color)
{
    picker_panel_alpha(picker, x, y, w, h, radius, color, 255u);
}

static inline void picker_gradient_panel(Picker *picker, int x, int y, int w, int h, int radius,
                                         unsigned top_color, unsigned bottom_color, unsigned alpha255)
{
    if (!picker->pixels || w <= 0 || h <= 0 || alpha255 == 0u)
        return;
#ifdef ALICEHUB_VITA
    int sx0 = picker_sx(x);
    int sy0 = picker_sy(y);
    int sx1 = picker_sx(x + w);
    int sy1 = picker_sy(y + h);
    x = sx0;
    y = sy0;
    w = sx1 > sx0 ? (sx1 - sx0) : 1;
    h = sy1 > sy0 ? (sy1 - sy0) : 1;
    radius = radius > 0 ? picker_sdim_x(radius) : 0;
#endif
    int max_r = (w < h ? w : h) / 2;
    if (radius > max_r)
        radius = max_r;
    if (radius < 0)
        radius = 0;
    int row_start = y < 0 ? -y : 0;
    int row_end = y + h > PICKER_HEIGHT ? PICKER_HEIGHT - y : h;
    int col_min = x < 0 ? -x : 0;
    int col_max = x + w > PICKER_WIDTH ? PICKER_WIDTH - x : w;
    if (row_start >= row_end || col_min >= col_max)
        return;
    int denom = h > 1 ? h - 1 : 1;
    for (int row = row_start; row < row_end; ++row) {
        unsigned t = (unsigned)(row * 255 / denom);
        unsigned row_rgb = picker_mix(top_color, bottom_color, t);
        int py = y + row;
        u16 fill0 = picker_rgb_dither(row_rgb, 0, py);
        u16 fill1 = picker_rgb_dither(row_rgb, 1, py);
        u16 *pixels = picker->pixels + (size_t)py * picker->stride + x;
        bool in_corner_band = radius > 0 && (row < radius || row >= h - radius);
        if (!in_corner_band) {
            if (alpha255 >= 255u) {
                for (int col = col_min; col < col_max; ++col)
                    pixels[col] = ((x + col) & 1) ? fill1 : fill0;
            } else {
                for (int col = col_min; col < col_max; ++col) {
                    u16 fill = ((x + col) & 1) ? fill1 : fill0;
                    pixels[col] = picker_blend_rgb565(pixels[col], fill, alpha255);
                }
            }
            continue;
        }
        int mid_l = radius > col_min ? radius : col_min;
        int mid_r = (w - radius) < col_max ? (w - radius) : col_max;
        for (int col = col_min; col < mid_l && col < col_max; ++col) {
            unsigned cov = picker_corner_alpha(col, row, w, h, radius);
            if (!cov)
                continue;
            unsigned a = (cov * alpha255 + 127u) / 255u;
            u16 fill = ((x + col) & 1) ? fill1 : fill0;
            pixels[col] = a >= 255u ? fill : picker_blend_rgb565(pixels[col], fill, a);
        }
        if (mid_l < mid_r) {
            if (alpha255 >= 255u) {
                for (int col = mid_l; col < mid_r; ++col)
                    pixels[col] = ((x + col) & 1) ? fill1 : fill0;
            } else {
                for (int col = mid_l; col < mid_r; ++col) {
                    u16 fill = ((x + col) & 1) ? fill1 : fill0;
                    pixels[col] = picker_blend_rgb565(pixels[col], fill, alpha255);
                }
            }
        }
        int right_start = mid_r > col_min ? mid_r : col_min;
        for (int col = right_start; col < col_max; ++col) {
            unsigned cov = picker_corner_alpha(col, row, w, h, radius);
            if (!cov)
                continue;
            unsigned a = (cov * alpha255 + 127u) / 255u;
            u16 fill = ((x + col) & 1) ? fill1 : fill0;
            pixels[col] = a >= 255u ? fill : picker_blend_rgb565(pixels[col], fill, a);
        }
    }
}

static inline void picker_gradient_h_bar(Picker *picker, int x, int y, int w, int h,
                                         unsigned left_color, unsigned mid_color, unsigned right_color)
{
    if (!picker->pixels || w <= 0 || h <= 0)
        return;
#ifdef ALICEHUB_VITA
    int sx0 = picker_sx(x);
    int sy0 = picker_sy(y);
    int sx1 = picker_sx(x + w);
    int sy1 = picker_sy(y + h);
    x = sx0;
    y = sy0;
    w = sx1 > sx0 ? (sx1 - sx0) : 1;
    h = sy1 > sy0 ? (sy1 - sy0) : 1;
#endif
    int col_min = x < 0 ? -x : 0;
    int col_max = x + w > PICKER_WIDTH ? PICKER_WIDTH - x : w;
    int row_min = y < 0 ? -y : 0;
    int row_max = y + h > PICKER_HEIGHT ? PICKER_HEIGHT - y : h;
    if (col_min >= col_max || row_min >= row_max)
        return;
    int half = w > 2 ? w / 2 : 1;
    for (int row = row_min; row < row_max; ++row) {
        u16 *pixels = picker->pixels + (size_t)(y + row) * picker->stride + x;
        for (int col = col_min; col < col_max; ++col) {
            unsigned c;
            if (col < half)
                c = picker_mix(left_color, mid_color, (unsigned)(col * 255 / half));
            else
                c = picker_mix(mid_color, right_color, (unsigned)((col - half) * 255 / (w - half > 0 ? w - half : 1)));
            pixels[col] = picker_rgb(c);
        }
    }
}

static inline void picker_stroke_aa(Picker *picker, int x, int y, int w, int h,
                                    int radius, int thickness, unsigned color, unsigned alpha255)
{
    if (!picker->pixels || w <= 0 || h <= 0 || thickness <= 0 || alpha255 == 0u)
        return;
#ifdef ALICEHUB_VITA
    int sx0 = picker_sx(x);
    int sy0 = picker_sy(y);
    int sx1 = picker_sx(x + w);
    int sy1 = picker_sy(y + h);
    x = sx0;
    y = sy0;
    w = sx1 > sx0 ? (sx1 - sx0) : 1;
    h = sy1 > sy0 ? (sy1 - sy0) : 1;
    radius = radius > 0 ? picker_sdim_x(radius) : 0;
    thickness = picker_sdim_x(thickness);
#endif
    int max_r = (w < h ? w : h) / 2;
    if (radius > max_r)
        radius = max_r;
    if (radius < 0)
        radius = 0;
    int iw = w - thickness * 2;
    int ih = h - thickness * 2;
    int ir = radius > thickness ? radius - thickness : 0;
    u16 stroke = picker_rgb(color);
    int row_start = y < 0 ? -y : 0;
    int row_end = y + h > PICKER_HEIGHT ? PICKER_HEIGHT - y : h;
    int col_min = x < 0 ? -x : 0;
    int col_max = x + w > PICKER_WIDTH ? PICKER_WIDTH - x : w;
    for (int row = row_start; row < row_end; ++row) {
        u16 *pixels = picker->pixels + (size_t)(y + row) * picker->stride + x;
        bool top_or_bot = row < thickness || row >= h - thickness;
        bool corner_row = radius > 0 && (row < radius || row >= h - radius);
        if (!top_or_bot && !corner_row) {
            /* Fast vertical side edges only */
            int le = thickness < col_max ? thickness : col_max;
            for (int col = col_min; col < le; ++col)
                pixels[col] = alpha255 >= 255u ? stroke : picker_blend_rgb565(pixels[col], stroke, alpha255);
            int rs = (w - thickness) > col_min ? (w - thickness) : col_min;
            for (int col = rs; col < col_max; ++col)
                pixels[col] = alpha255 >= 255u ? stroke : picker_blend_rgb565(pixels[col], stroke, alpha255);
            continue;
        }
        for (int col = col_min; col < col_max; ++col) {
            if (!top_or_bot && col >= radius && col < w - radius)
                continue;
            unsigned outer = picker_corner_alpha(col, row, w, h, radius);
            if (!outer)
                continue;
            unsigned inner = 0u;
            if (iw > 0 && ih > 0 && col >= thickness && col < w - thickness &&
                row >= thickness && row < h - thickness) {
                inner = picker_corner_alpha(col - thickness, row - thickness, iw, ih, ir);
            }
            if (outer <= inner)
                continue;
            unsigned cov = outer - inner;
            unsigned a = (cov * alpha255 + 127u) / 255u;
            if (a)
                pixels[col] = a >= 255u ? stroke : picker_blend_rgb565(pixels[col], stroke, a);
        }
    }
}

static inline void picker_shadow(Picker *picker, int x, int y, int w, int h,
                                 int radius, int spread, int offset_y, unsigned max_alpha)
{
    if (!picker->pixels || w <= 0 || h <= 0 || max_alpha == 0u)
        return;
    int rings = spread >= 8 ? 3 : 2;
    for (int i = rings; i >= 1; --i) {
        int pad = (spread * i) / rings;
        unsigned a = (max_alpha * (unsigned)(rings - i + 1)) / (unsigned)(rings * 2);
        if (a)
            picker_panel_alpha(picker, x - pad, y + offset_y - pad / 2,
                               w + pad * 2, h + pad + pad / 2,
                               radius + pad, 0x040509, a);
    }
}

static inline void picker_ambient_bg(u16 *buf, int w, int h, unsigned accent)
{
    if (!buf || w <= 0 || h <= 0)
        return;
    unsigned left_glow = accent ? accent : ACCENT_ROSE;
    unsigned right_glow = ACCENT_CYAN;
    /* Pre-scale coordinates for fast radial falloff without float math or 64-bit divisions. */
    const int lx = (w * 15) / 100, ly = (h * 6) / 100;
    const int rx = (w * 86) / 100, ry = (h * 10) / 100;
    const int r_max = (460 * w + 640) / 1280;
    const int r_max2 = r_max > 0 ? r_max * r_max : 1;
    /* Reciprocal multiplier: ((u64)k * inv_r2_mul) >> 24 maps k in [0, r_max2] -> [0, 256]. */
    const u64 inv_r2_mul = ((256ULL << 24) + (u64)r_max2 / 2u) / (u64)r_max2;
    for (int y = 0; y < h; ++y) {
        unsigned base = picker_mix(BG_TOP, BG_BOTTOM, (unsigned)(y * 255 / (h > 1 ? h - 1 : 1)));
        u16 *row = buf + (size_t)y * (size_t)w;
        int dy_l = y - ly;
        int dy_r = y - ry;
        int dy_l2 = dy_l * dy_l;
        int dy_r2 = dy_r * dy_r;
        /* Only evaluate radial glow on rows within radius. */
        bool near_l = dy_l2 < r_max2;
        bool near_r = dy_r2 < r_max2;
        if (!near_l && !near_r) {
            u16 f0 = picker_rgb_dither(base, 0, y);
            u16 f1 = picker_rgb_dither(base, 1, y);
            for (int x = 0; x < w; ++x)
                row[x] = (x & 1) ? f1 : f0;
            continue;
        }
        for (int x = 0; x < w; ++x) {
            unsigned c = base;
            if (near_l) {
                int dx = x - lx;
                int d2 = dx * dx + dy_l2;
                if (d2 < r_max2) {
                    u32 t = (u32)(((u64)(unsigned)(r_max2 - d2) * inv_r2_mul) >> 24);
                    /* Quadratic smooth falloff, max ~17% tint for subtle obsidian depth */
                    unsigned a = (unsigned)((t * t * 44u) >> 16);
                    if (a)
                        c = picker_mix(c, left_glow, a);
                }
            }
            if (near_r) {
                int dx = x - rx;
                int d2 = dx * dx + dy_r2;
                if (d2 < r_max2) {
                    u32 t = (u32)(((u64)(unsigned)(r_max2 - d2) * inv_r2_mul) >> 24);
                    unsigned a = (unsigned)((t * t * 30u) >> 16);
                    if (a)
                        c = picker_mix(c, right_glow, a);
                }
            }
            row[x] = picker_rgb_dither(c, x, y);
        }
    }
}

typedef struct {
    int w, h;
    int lx0, ly0, lx1, ly1;
    u16 *bg_base;   /* w * h RGB565 static vertical gradient + constant cyan right glow */
    u8 *left_alpha; /* (lx1 - lx0) * (ly1 - ly0) radial alpha LUT [0..44] for left glow */
} PickerAmbientBg;

static inline void picker_ambient_bg_free(PickerAmbientBg *bg)
{
    if (!bg)
        return;
    free(bg->bg_base);
    free(bg->left_alpha);
    memset(bg, 0, sizeof(*bg));
}

static inline bool picker_ambient_bg_init(PickerAmbientBg *bg, int w, int h)
{
    if (!bg || w <= 0 || h <= 0)
        return false;
    memset(bg, 0, sizeof(*bg));
    const int lx = (w * 15) / 100, ly = (h * 6) / 100;
    const int rx = (w * 86) / 100, ry = (h * 10) / 100;
    const int r_max = (460 * w + 640) / 1280;
    const int r_max2 = r_max > 0 ? r_max * r_max : 1;
    const u64 inv_r2_mul = ((256ULL << 24) + (u64)r_max2 / 2u) / (u64)r_max2;

    /* Tight bounding box where left glow quadratic alpha >= 1 (scaled with canvas width). */
    const int eff_r = (425 * w + 640) / 1280;
    int lx0 = lx - eff_r;
    int ly0 = ly - eff_r;
    int lx1 = lx + eff_r + 1;
    int ly1 = ly + eff_r + 1;
    if (lx0 < 0) lx0 = 0;
    if (ly0 < 0) ly0 = 0;
    if (lx1 > w) lx1 = w;
    if (ly1 > h) ly1 = h;
    /* Guard disjointness from right cyan glow (always true at 1280x720: 617 < 680). */
    if (lx1 > rx - eff_r)
        return false;

    u16 *base_buf = malloc((size_t)w * (size_t)h * sizeof(u16));
    int bw = lx1 - lx0;
    int bh = ly1 - ly0;
    u8 *alpha_lut = (bw > 0 && bh > 0) ? malloc((size_t)bw * (size_t)bh) : NULL;
    if (!base_buf || !alpha_lut) {
        free(base_buf);
        free(alpha_lut);
        return false;
    }

    for (int y = 0; y < h; ++y) {
        unsigned base = picker_mix(BG_TOP, BG_BOTTOM, (unsigned)(y * 255 / (h > 1 ? h - 1 : 1)));
        u16 *row = base_buf + (size_t)y * (size_t)w;
        int dy_r = y - ry;
        int dy_r2 = dy_r * dy_r;
        if (dy_r2 >= r_max2) {
            u16 f0 = picker_rgb_dither(base, 0, y);
            u16 f1 = picker_rgb_dither(base, 1, y);
            for (int x = 0; x < w; ++x)
                row[x] = (x & 1) ? f1 : f0;
            continue;
        }
        for (int x = 0; x < w; ++x) {
            unsigned c = base;
            int dx = x - rx;
            int d2 = dx * dx + dy_r2;
            if (d2 < r_max2) {
                u32 t = (u32)(((u64)(unsigned)(r_max2 - d2) * inv_r2_mul) >> 24);
                unsigned a = (unsigned)((t * t * 30u) >> 16);
                if (a)
                    c = picker_mix(c, ACCENT_CYAN, a);
            }
            row[x] = picker_rgb_dither(c, x, y);
        }
    }

    for (int y = ly0; y < ly1; ++y) {
        int dy = y - ly;
        int dy2 = dy * dy;
        u8 *arow = alpha_lut + (size_t)(y - ly0) * (size_t)bw;
        for (int x = lx0; x < lx1; ++x) {
            int dx = x - lx;
            int d2 = dx * dx + dy2;
            unsigned a = 0u;
            if (d2 < r_max2) {
                u32 t = (u32)(((u64)(unsigned)(r_max2 - d2) * inv_r2_mul) >> 24);
                a = (unsigned)((t * t * 44u) >> 16);
            }
            arow[x - lx0] = (u8)a;
        }
    }

    bg->w = w;
    bg->h = h;
    bg->lx0 = lx0;
    bg->ly0 = ly0;
    bg->lx1 = lx1;
    bg->ly1 = ly1;
    bg->bg_base = base_buf;
    bg->left_alpha = alpha_lut;
    return true;
}

static inline void picker_ambient_bg_render(const PickerAmbientBg *bg, u16 *dst,
                                            unsigned accent, bool copy_base)
{
    if (!bg || !bg->bg_base || !bg->left_alpha || !dst)
        return;
    if (copy_base)
        memcpy(dst, bg->bg_base, (size_t)bg->w * (size_t)bg->h * sizeof(u16));
    unsigned left_glow = accent ? accent : ACCENT_ROSE;
    unsigned lr = (left_glow >> 16) & 255u;
    unsigned lg = (left_glow >> 8) & 255u;
    unsigned lb = left_glow & 255u;
    int bw = bg->lx1 - bg->lx0;
    static const unsigned bayer[4] = {0u, 4u, 6u, 2u};
    for (int y = bg->ly0; y < bg->ly1; ++y) {
        unsigned base = picker_mix(BG_TOP, BG_BOTTOM,
                                   (unsigned)(y * 255 / (bg->h > 1 ? bg->h - 1 : 1)));
        unsigned br = (base >> 16) & 255u;
        unsigned bg_c = (base >> 8) & 255u;
        unsigned bb = base & 255u;
        const u8 *arow = bg->left_alpha + (size_t)(y - bg->ly0) * (size_t)bw;
        u16 *drow = dst + (size_t)y * (size_t)bg->w + bg->lx0;
        unsigned d0 = bayer[(y & 1) << 1];
        unsigned d1 = bayer[((y & 1) << 1) | 1];
        for (int i = 0; i < bw; ++i) {
            unsigned a = arow[i];
            if (!a)
                continue;
            unsigned inv = 255u - a;
            unsigned d = ((bg->lx0 + i) & 1) ? d1 : d0;
            unsigned r = ((br * inv + lr * a) >> 8) + d;
            unsigned g = ((bg_c * inv + lg * a) >> 8) + (d >> 1);
            unsigned b = ((bb * inv + lb * a) >> 8) + d;
            if (r > 255u) r = 255u;
            if (g > 255u) g = 255u;
            if (b > 255u) b = 255u;
            drow[i] = RGB565_FROM_RGB8(r, g, b);
        }
    }
}

static inline void picker_dim_rect(Picker *picker, int x, int y, int w, int h, unsigned alpha255)
{
    if (!picker->pixels || w <= 0 || h <= 0 || alpha255 == 0u)
        return;
#ifdef ALICEHUB_VITA
    int sx0 = picker_sx(x);
    int sy0 = picker_sy(y);
    int sx1 = picker_sx(x + w);
    int sy1 = picker_sy(y + h);
    x = sx0;
    y = sy0;
    w = sx1 > sx0 ? (sx1 - sx0) : 1;
    h = sy1 > sy0 ? (sy1 - sy0) : 1;
#endif
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > PICKER_WIDTH ? PICKER_WIDTH : x + w;
    int y1 = y + h > PICKER_HEIGHT ? PICKER_HEIGHT : y + h;
    if (x0 >= x1 || y0 >= y1)
        return;
    unsigned keep = 32u - ((alpha255 + 4u) >> 3);
    if (keep > 32u)
        keep = 32u;
    for (int row = y0; row < y1; ++row) {
        u16 *p = picker->pixels + (size_t)row * picker->stride;
        for (int col = x0; col < x1; ++col) {
            u32 cx = ((u32)p[col] | ((u32)p[col] << 16)) & 0x07e0f81fu;
            u32 res = ((cx * keep) >> 5) & 0x07e0f81fu;
            p[col] = (u16)(res | (res >> 16));
        }
    }
}

static inline void picker_image(Picker *picker, int x, int y, int w, int h, int radius, const u16 *image)
{
    if (!picker->pixels || !image || w <= 0 || h <= 0)
        return;
#ifdef ALICEHUB_VITA
    x = picker_sx(x);
    y = picker_sy(y);
    w = picker_sdim_x(w);
    h = picker_sdim_y(h);
    radius = radius > 0 ? picker_sdim_x(radius) : 0;
#endif
    int max_r = (w < h ? w : h) / 2;
    if (radius > max_r)
        radius = max_r;
    if (radius < 0)
        radius = 0;
    int row_start = y < 0 ? -y : 0;
    int row_end = y + h > PICKER_HEIGHT ? PICKER_HEIGHT - y : h;
    int col_min = x < 0 ? -x : 0;
    int col_max = x + w > PICKER_WIDTH ? PICKER_WIDTH - x : w;
    if (row_start >= row_end || col_min >= col_max)
        return;
    for (int row = row_start; row < row_end; ++row) {
        u16 *dst = picker->pixels + (size_t)(y + row) * picker->stride + x;
        const u16 *src = image + (size_t)row * (size_t)w;
        bool in_corner = radius > 0 && (row < radius || row >= h - radius);
        if (!in_corner) {
            memcpy(dst + col_min, src + col_min, (size_t)(col_max - col_min) * sizeof(*image));
            continue;
        }
        int mid_l = radius > col_min ? radius : col_min;
        int mid_r = (w - radius) < col_max ? (w - radius) : col_max;
        for (int col = col_min; col < mid_l && col < col_max; ++col) {
            unsigned cov = picker_corner_alpha(col, row, w, h, radius);
            if (!cov)
                continue;
            dst[col] = cov >= 255u ? src[col] : picker_blend_rgb565(dst[col], src[col], cov);
        }
        if (mid_l < mid_r)
            memcpy(dst + mid_l, src + mid_l, (size_t)(mid_r - mid_l) * sizeof(*image));
        int right_start = mid_r > col_min ? mid_r : col_min;
        for (int col = right_start; col < col_max; ++col) {
            unsigned cov = picker_corner_alpha(col, row, w, h, radius);
            if (!cov)
                continue;
            dst[col] = cov >= 255u ? src[col] : picker_blend_rgb565(dst[col], src[col], cov);
        }
    }
}

static inline void picker_placeholder(Picker *picker, int x, int y, const char *name)
{
    static const unsigned tones[][2] = {
        { 0x4E397E, 0x1D173A }, { 0x1F5D6B, 0x102C39 },
        { 0x7A325A, 0x2F172F }, { 0x2F4E88, 0x152242 },
    };
    unsigned hash = 0;
    for (const unsigned char *p = (const unsigned char *)(name ? name : ""); *p; ++p)
        hash = hash * 31u + *p;
    const unsigned *tone = tones[hash % 4u];
    picker_gradient_panel(picker, x, y, ART_WIDTH, ART_HEIGHT, 16, tone[0], tone[1], 255u);
    /* Decorative subtle concentric rings clipped inside the AA cover frame */
    int px = picker_sx(x);
    int py = picker_sy(y);
    int pw = picker_sdim_x(ART_WIDTH);
    int ph = picker_sdim_y(ART_HEIGHT);
    int pr = picker_sdim_x(16);
    int ring_cx = picker_sdim_x(188);
    int ring_cy = picker_sdim_y(62);
    int r1_lo = picker_sdim_x(66), r1_hi = picker_sdim_x(68);
    int r2_lo = picker_sdim_x(98), r2_hi = picker_sdim_x(100);
    int row_start = py < 0 ? -py : 0;
    int row_end = py + ph > PICKER_HEIGHT ? PICKER_HEIGHT - py : ph;
    int col_min = px < 0 ? -px : 0;
    int col_max = px + pw > PICKER_WIDTH ? PICKER_WIDTH - px : pw;
    for (int row = row_start; row < row_end; ++row) {
        u16 *pixels = picker->pixels + (size_t)(py + row) * picker->stride + px;
        int dy = row - ring_cy;
        int dy2 = dy * dy;
        for (int col = col_min; col < col_max; ++col) {
            int dx = col - ring_cx;
            int d2 = dx * dx + dy2;
            if ((d2 >= r1_lo * r1_lo && d2 <= r1_hi * r1_hi) ||
                (d2 >= r2_lo * r2_lo && d2 <= r2_hi * r2_hi)) {
                unsigned cov = picker_corner_alpha(col, row, pw, ph, pr);
                if (cov)
                    pixels[col] = picker_blend_rgb565(pixels[col], picker_rgb(0xFFFFFF), (cov * 38u) / 255u);
            }
        }
    }
    const u8 *initial = (const u8 *)(name ? name : "?");
    u32 cp;
    ssize_t bytes = decode_utf8(&cp, initial);
    char monogram[5] = "?";
    if (bytes > 0 && bytes <= 4) {
        memcpy(monogram, initial, (size_t)bytes);
        monogram[bytes] = '\0';
        if (bytes == 1)
            monogram[0] = (char)toupper((unsigned char)monogram[0]);
    }
    picker_label(picker, x + 22, y + 138, x + ART_WIDTH - 20, 74, INK, monogram);
}

static inline int picker_pill(Picker *picker, int x, int y, int h, int font_size,
                              unsigned bg, unsigned border, unsigned fg, const char *text)
{
    int tw = picker_text_width(picker, font_size, text);
    int w = tw + 22;
    if (w < h)
        w = h;
    int r = h / 2;
    picker_panel(picker, x, y, w, h, r, bg);
    if (border)
        picker_stroke_aa(picker, x, y, w, h, r, 1, border, 165u);
    picker_label_centered(picker, x, y, w, h, font_size, fg, text);
    return w;
}

static inline void picker_hint(Picker *picker, int x, const char *key, const char *label, bool accent)
{
    int key_w = picker_text_width(picker, 16, key);
    int cap_w = key_w > 16 ? key_w + 18 : 34;
    int cap_y = 655;
    /* Subtle 2px tactile bottom rim under keycap */
    picker_panel_alpha(picker, x, cap_y + 2, cap_w, 34, 17, 0x05060A, 175u);
    if (accent) {
        picker_gradient_panel(picker, x, cap_y, cap_w, 34, 17, 0xA8B8FF, 0x7D92F8, 255u);
        picker_stroke_aa(picker, x, cap_y, cap_w, 34, 17, 1, 0xD2DCFF, 160u);
    } else {
        picker_gradient_panel(picker, x, cap_y, cap_w, 34, 17, 0x2A3248, 0x1E2436, 255u);
        picker_stroke_aa(picker, x, cap_y, cap_w, 34, 17, 1, 0x4A5676, 150u);
    }
    picker_label_centered(picker, x, cap_y, cap_w, 34, 16, accent ? ON_PRIMARY : INK, key);
    picker_label(picker, x + cap_w + 10, cap_y + 24, x + cap_w + 195, 20, accent ? INK : MUTED, label);
}

static inline void picker_close(Picker *picker)
{
    if (picker->glyph_cache) {
        for (size_t i = 0; i < PICKER_GLYPH_CACHE_SIZE; ++i)
            free(picker->glyph_cache[i].bitmap);
        free(picker->glyph_cache);
        picker->glyph_cache = NULL;
    }
#ifdef ALICEHUB_LINUX
    free(picker->staging);
    picker->staging = NULL;
    if (picker->texture) {
        SDL_DestroyTexture(picker->texture);
        picker->texture = NULL;
    }
    if (picker->renderer) {
        SDL_DestroyRenderer(picker->renderer);
        picker->renderer = NULL;
    }
    if (picker->window) {
        SDL_DestroyWindow(picker->window);
        picker->window = NULL;
    }
    for (size_t i = 0; i < picker->face_count; ++i) {
        if (picker->faces[i])
            FT_Done_Face(picker->faces[i]);
        picker->faces[i] = NULL;
    }
    picker->face_count = 0;
    if (picker->library) {
        FT_Done_FreeType(picker->library);
        picker->library = NULL;
    }
    free(picker->fallback_data);
    picker->fallback_data = NULL;
    SDL_Quit();
#else
    framebufferClose(&picker->fb);
    if (picker->library)
        FT_Done_FreeType(picker->library);
    free(picker->fallback_data);
    if (picker->shared_open)
        plExit();
#endif
}

static inline bool picker_open(Picker *picker)
{
#ifdef ALICEHUB_LINUX
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA) && !defined(ALICEHUB_WINDOWS) && !defined(ALICEHUB_MACOS)
    setenv("SDL_VIDEO_X11_WMCLASS", "AliceHub", 0);
#endif
#ifdef ALICEHUB_VITA
    /* Disable rear touchpad before SDL_Init so resting fingers never generate phantom touches,
     * and map ONLY the front touchscreen ("0") to SDL mouse events. */
    SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1);
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    SDL_SetHint("SDL_VITA_TOUCH_MOUSE_DEVICE", "0");
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0)
        return false;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
#ifdef ALICEHUB_VITA
    /* Force native SceGxm 2D renderer at native 960x544 instead of 1280x720 downscaled
     * (saves ~43% framebuffer/texture RAM and avoids libshacccg.suprx). */
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    SDL_SetHint("SDL_VITA_TOUCH_MOUSE_DEVICE", "0");
    picker->window = SDL_CreateWindow(
        "AliceHub PS Vita",
        SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
        PICKER_WIDTH, PICKER_HEIGHT, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_SHOWN);
    picker->fullscreen = true;
#else
#ifdef SDL_HINT_ENABLE_SCREEN_KEYBOARD
    SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1");
#endif
#ifdef SDL_HINT_IME_SHOW_UI
    SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");
#endif
    picker->window = SDL_CreateWindow(
#ifdef ALICEHUB_MACOS
        "AliceHub",
#else
        "AliceHub Steam Deck",
#endif
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        PICKER_WIDTH, PICKER_HEIGHT, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
#endif
    if (!picker->window)
        return false;
#ifndef ALICEHUB_VITA
    /* SDL2 starts text input automatically on desktop init; stop it until a text modal opens
     * so SteamOS/Gamescope OSK only pops up when text entry is requested. */
    SDL_StopTextInput();
    char icon_path[HUB_PATH_SIZE];
    if (hub_asset_path(icon_path, "alicehub.png"))
        picker_set_window_icon(picker->window, icon_path);
#endif
    picker->renderer = SDL_CreateRenderer(
        picker->window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!picker->renderer)
        picker->renderer = SDL_CreateRenderer(picker->window, -1, SDL_RENDERER_ACCELERATED);
    if (!picker->renderer)
        picker->renderer = SDL_CreateRenderer(picker->window, -1, SDL_RENDERER_SOFTWARE);
    if (!picker->renderer)
        return false;
    SDL_RenderSetLogicalSize(picker->renderer, PICKER_WIDTH, PICKER_HEIGHT);
    picker->texture = SDL_CreateTexture(
        picker->renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING,
        PICKER_WIDTH, PICKER_HEIGHT);
    picker->staging = calloc(PICKER_WIDTH * PICKER_HEIGHT, sizeof(*picker->staging));
    if (!picker->texture || !picker->staging)
        return false;
    return picker_load_fonts(picker);
#else
    NWindow *window = nwindowGetDefault();
    return picker_load_fonts(picker) && window &&
        R_SUCCEEDED(nwindowSetDimensions(window, PICKER_WIDTH, PICKER_HEIGHT)) &&
        R_SUCCEEDED(framebufferCreate(&picker->fb, window, PICKER_WIDTH, PICKER_HEIGHT, PIXEL_FORMAT_RGB_565, 2)) &&
        R_SUCCEEDED(framebufferMakeLinear(&picker->fb));
#endif
}

#endif
