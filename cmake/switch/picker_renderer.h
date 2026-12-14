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
#if defined(ALICEHUB_PICKER_COMPRESSED_FONT_SIZE) || defined(ALICEHUB_LINUX)
#include <zlib.h>
#endif

enum {
    PICKER_WIDTH = 1280, PICKER_HEIGHT = 720, CARD_COUNT = 4,
    CARD_WIDTH = 274, ART_WIDTH = 250, ART_HEIGHT = 194,
    PICKER_GLYPH_CACHE_SIZE = 512,
};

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
    INK = 0xECEEF4, MUTED = 0xA4AAB8, PRIMARY = 0xA9B6FF,
    ON_PRIMARY = 0x0F1A5C, SURFACE = 0x181B21, VARIANT = 0x242832,
    CHIP = 0x2B3568, OUTLINE = 0x383F4F, WARN = 0xFFCB6B,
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

static inline void picker_add_font_file(Picker *picker, const char *path)
{
    if (!path || !*path || picker->face_count >= PICKER_MAX_FACES)
        return;
    FT_Face face = NULL;
    if (!FT_New_Face(picker->library, path, 0, &face)) {
        FT_Set_Pixel_Sizes(face, 0, (FT_UInt)picker->text_size);
        picker->face_sizes[picker->face_count] = picker->text_size;
        picker->faces[picker->face_count++] = face;
    }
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
    int text_size;
    PickerCachedGlyph *glyph_cache;
    u16 *pixels;
    u32 stride;
} Picker;
#endif

static inline bool picker_load_fonts(Picker *picker)
{
    picker->text_size = 24;
    if (!picker->glyph_cache)
        picker->glyph_cache = calloc(PICKER_GLYPH_CACHE_SIZE, sizeof(*picker->glyph_cache));
    if (FT_Init_FreeType(&picker->library))
        return false;
#ifdef ALICEHUB_LINUX
    static const char *const system_cjk_fonts[] = {
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/wenquanyi/wqy-zenhei/wqy-zenhei.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
    };
    for (size_t i = 0; i < sizeof(system_cjk_fonts) / sizeof(*system_cjk_fonts); ++i)
        picker_add_font_file(picker, system_cjk_fonts[i]);
    static const char *const bundled_rels[] = {
        "fonts/VL-Gothic-Regular.ttf",
        "fonts/HanaMinA.ttf",
        "fonts/MTLc3m.ttf",
    };
    for (size_t i = 0; i < sizeof(bundled_rels) / sizeof(*bundled_rels); ++i) {
        char path[HUB_PATH_SIZE];
        if (hub_asset_path(path, bundled_rels[i]))
            picker_add_font_file(picker, path);
    }
    static const char *const system_fallback_fonts[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    };
    for (size_t i = 0; i < sizeof(system_fallback_fonts) / sizeof(*system_fallback_fonts); ++i)
        picker_add_font_file(picker, system_fallback_fonts[i]);
    return picker->face_count > 0;
#else
#if defined(ALICEHUB_SWITCH_XSYSTEM4) || defined(ALICEHUB_SWITCH_HUB)
    static const char *const primary_candidates[] = {
        "romfs:/fonts/VL-Gothic-Regular.ttf",
        "sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf",
        "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
    };
#else
    static const char *const primary_candidates[] = {
        "romfs:/fonts/MTLc3m.ttf",
        "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
        "sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf",
    };
#endif
    for (size_t i = 0; i < sizeof(primary_candidates) / sizeof(*primary_candidates); ++i) {
        if (!FT_New_Face(picker->library, primary_candidates[i], 0, &picker->bundled[0])) {
            FT_Set_Pixel_Sizes(picker->bundled[0], 0, 24);
            picker->bundled_sizes[0] = 24;
            break;
        }
    }

#ifdef ALICEHUB_PICKER_COMPRESSED_FONT_SIZE
    gzFile compressed = gzopen("romfs:/fonts/HanaMinA.ttf.gz", "rb");
    if (compressed) {
        const int size = ALICEHUB_PICKER_COMPRESSED_FONT_SIZE;
        unsigned char *data = malloc(size);
        int bytes = data ? gzread(compressed, data, size) : -1;
        if (gzclose(compressed) == Z_OK && bytes == size &&
            !FT_New_Memory_Face(picker->library, data, size, 0, &picker->bundled[1]))
            picker->fallback_data = data;
        else
            free(data);
    }
#endif
    if (!picker->bundled[1]) {
        static const char *const fallback_candidates[] = {
            "romfs:/fonts/HanaMinA.ttf",
            "sdmc:/switch/alicehub/assets/fonts/HanaMinA.ttf",
        };
        for (size_t i = 0; i < sizeof(fallback_candidates) / sizeof(*fallback_candidates); ++i) {
            if (!FT_New_Face(picker->library, fallback_candidates[i], 0, &picker->bundled[1]))
                break;
        }
    }
    if (picker->bundled[1]) {
        FT_Set_Pixel_Sizes(picker->bundled[1], 0, 24);
        picker->bundled_sizes[1] = 24;
    }
    if (picker->bundled[0] || picker->bundled[1])
        return true;

    if (!picker->shared_attempted) {
        picker->shared_attempted = true;
        picker->shared_open = R_SUCCEEDED(plInitialize(PlServiceType_User));
        if (picker->shared_open) {
            for (int i = 0; i < PlSharedFontType_Total; ++i) {
                PlFontData font;
                if (R_SUCCEEDED(plGetSharedFontByType(&font, i)) &&
                    !FT_New_Memory_Face(picker->library, font.address, font.size, 0, &picker->shared[i])) {
                    FT_Set_Pixel_Sizes(picker->shared[i], 0, picker->text_size);
                    picker->shared_sizes[i] = picker->text_size;
                }
            }
        }
    }
    for (int i = 0; i < PlSharedFontType_Total; ++i)
        if (picker->shared[i])
            return true;
    return false;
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
#ifdef ALICEHUB_LINUX
    for (size_t i = 0; i < picker->face_count; ++i) {
        FT_Face face = picker->faces[i];
        if (face && FT_Get_Char_Index(face, codepoint)) {
            picker_ensure_face_size(face, &picker->face_sizes[i], picker->text_size);
            if (!FT_Load_Char(face, codepoint, FT_LOAD_RENDER))
                return face->glyph;
        }
    }
    if (picker->face_count && picker->faces[0]) {
        picker_ensure_face_size(picker->faces[0], &picker->face_sizes[0], picker->text_size);
        if (!FT_Load_Char(picker->faces[0], '?', FT_LOAD_RENDER))
            return picker->faces[0]->glyph;
    }
    return NULL;
#else
    for (size_t i = 0; i < sizeof(picker->bundled) / sizeof(*picker->bundled); ++i) {
        FT_Face face = picker->bundled[i];
        if (face && FT_Get_Char_Index(face, codepoint)) {
            picker_ensure_face_size(face, &picker->bundled_sizes[i], picker->text_size);
            if (!FT_Load_Char(face, codepoint, FT_LOAD_RENDER))
                return face->glyph;
        }
    }
    if (!picker->shared_attempted) {
        picker->shared_attempted = true;
        picker->shared_open = R_SUCCEEDED(plInitialize(PlServiceType_User));
        if (picker->shared_open) {
            for (int i = 0; i < PlSharedFontType_Total; ++i) {
                PlFontData font;
                if (R_SUCCEEDED(plGetSharedFontByType(&font, i)) &&
                    !FT_New_Memory_Face(picker->library, font.address, font.size, 0, &picker->shared[i])) {
                    FT_Set_Pixel_Sizes(picker->shared[i], 0, picker->text_size);
                    picker->shared_sizes[i] = picker->text_size;
                }
            }
        }
    }
    for (int i = 0; i < PlSharedFontType_Total; ++i) {
        FT_Face face = picker->shared[i];
        if (face && FT_Get_Char_Index(face, codepoint)) {
            picker_ensure_face_size(face, &picker->shared_sizes[i], picker->text_size);
            if (!FT_Load_Char(face, codepoint, FT_LOAD_RENDER))
                return face->glyph;
        }
    }
    if (picker->bundled[0]) {
        picker_ensure_face_size(picker->bundled[0], &picker->bundled_sizes[0], picker->text_size);
        return !FT_Load_Char(picker->bundled[0], '?', FT_LOAD_RENDER) ? picker->bundled[0]->glyph : NULL;
    }
    if (picker->bundled[1]) {
        picker_ensure_face_size(picker->bundled[1], &picker->bundled_sizes[1], picker->text_size);
        return !FT_Load_Char(picker->bundled[1], '?', FT_LOAD_RENDER) ? picker->bundled[1]->glyph : NULL;
    }
    for (int i = 0; i < PlSharedFontType_Total; ++i) {
        if (picker->shared[i]) {
            picker_ensure_face_size(picker->shared[i], &picker->shared_sizes[i], picker->text_size);
            return !FT_Load_Char(picker->shared[i], '?', FT_LOAD_RENDER) ? picker->shared[i]->glyph : NULL;
        }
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
    if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY && bmp->pitch >= 0 && bmp->width <= 0xffffu && bmp->rows <= 0xffffu) {
        w = bmp->width;
        h = bmp->rows;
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
    for (unsigned r = 0; r < h; ++r)
        memcpy(e->bitmap + (size_t)r * w, bmp->buffer + (size_t)r * (size_t)bmp->pitch, w);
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
    picker->text_size = size;
}

static inline u16 picker_rgb(unsigned color)
{
    return RGB565_FROM_RGB8((color >> 16) & 255, (color >> 8) & 255, color & 255);
}

static inline unsigned picker_mix(unsigned from, unsigned to, unsigned alpha)
{
    unsigned rb = ((from & 0xff00ff) * (255 - alpha) + (to & 0xff00ff) * alpha) >> 8;
    unsigned g = ((from & 0x00ff00) * (255 - alpha) + (to & 0x00ff00) * alpha) >> 8;
    return (rb & 0xff00ff) | (g & 0x00ff00);
}

static inline void picker_text(Picker *picker, int x, int baseline, int right, unsigned color, const char *text)
{
    if (!text)
        return;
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
            bool cropped = x + cached->advance_x + (*text ? 12 : 0) > right;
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
        bool cropped = x + (glyph->advance.x >> 6) + (*text ? 12 : 0) > right;
        if (cropped && !(glyph = picker_glyph(picker, 0x2026)))
            break;
        const FT_Bitmap *bitmap = &glyph->bitmap;
        if (bitmap->pixel_mode == FT_PIXEL_MODE_GRAY && bitmap->pitch >= 0) {
            for (unsigned row = 0; row < bitmap->rows; ++row) {
                int y = baseline - glyph->bitmap_top + (int)row;
                if (y < 0 || y >= PICKER_HEIGHT)
                    continue;
                u16 *dst = picker->pixels + y * picker->stride;
                const u8 *src = bitmap->buffer + row * bitmap->pitch;
                for (unsigned col = 0; col < bitmap->width; ++col) {
                    int px = x + glyph->bitmap_left + (int)col;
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

static inline void picker_present(Picker *picker)
{
#ifdef ALICEHUB_LINUX
    if (!picker->renderer || !picker->texture || !picker->staging)
        return;
    SDL_UpdateTexture(picker->texture, NULL, picker->staging, PICKER_WIDTH * (int)sizeof(uint16_t));
    SDL_SetRenderDrawColor(picker->renderer, 0x0e, 0x10, 0x14, 0xff);
    SDL_RenderClear(picker->renderer);
    SDL_RenderCopy(picker->renderer, picker->texture, NULL, NULL);
    SDL_RenderPresent(picker->renderer);
#else
    framebufferEnd(&picker->fb);
#endif
}

static inline void picker_label(Picker *picker, int x, int baseline, int right, int size, unsigned color, const char *text)
{
    picker_font_size(picker, size);
    picker_text(picker, x, baseline, right, color, text);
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

static inline void picker_panel(Picker *picker, int x, int y, int w, int h, int radius, unsigned color)
{
    u16 fill = picker_rgb(color);
    for (int row = 0; row < h; row++) {
        int inset = rounded_inset(w, h, radius, row);
        u16 *pixels = picker->pixels + (y + row) * picker->stride + x;
        for (int col = inset; col < w - inset; col++)
            pixels[col] = fill;
    }
}

static inline void picker_image(Picker *picker, int x, int y, int w, int h, int radius, const u16 *image)
{
    for (int row = 0; row < h; row++) {
        int inset = rounded_inset(w, h, radius, row);
        memcpy(picker->pixels + (y + row) * picker->stride + x + inset,
               image + row * w + inset, (w - 2 * inset) * sizeof(*image));
    }
}

static inline void picker_placeholder(Picker *picker, int x, int y, const char *name)
{
    static const unsigned tones[][2] = {
        { 0x483B88, 0x211B45 }, { 0x246152, 0x143533 },
        { 0x743F59, 0x3A223D }, { 0x345D87, 0x192D4E },
    };
    unsigned hash = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        hash = hash * 31 + *p;
    const unsigned *tone = tones[hash % 4];
    for (int row = 0; row < ART_HEIGHT; ++row) {
        int inset = rounded_inset(ART_WIDTH, ART_HEIGHT, 16, row);
        unsigned gradient = picker_mix(tone[0], tone[1], row * 255 / ART_HEIGHT);
        u16 normal = picker_rgb(gradient), ring = picker_rgb(picker_mix(gradient, PRIMARY, 32));
        u16 *pixels = picker->pixels + (y + row) * picker->stride + x;
        for (int col = inset; col < ART_WIDTH - inset; ++col) {
            int dx = col - 187, dy = row - 65;
            int d2 = dx * dx + dy * dy;
            pixels[col] = (d2 >= 70 * 70 && d2 <= 72 * 72) ||
                          (d2 >= 100 * 100 && d2 <= 102 * 102) ? ring : normal;
        }
    }
    const u8 *initial = (const u8 *)name;
    u32 cp;
    ssize_t bytes = decode_utf8(&cp, initial);
    char monogram[5] = "?";
    if (bytes > 0 && bytes <= 4) {
        memcpy(monogram, initial, bytes);
        monogram[bytes] = '\0';
        if (bytes == 1)
            monogram[0] = toupper((unsigned char)monogram[0]);
    }
    picker_label(picker, x + 22, y + 136, x + ART_WIDTH - 20, 78, INK, monogram);
}

static inline void picker_hint(Picker *picker, int x, const char *key, const char *label, bool accent)
{
    picker_panel(picker, x, 652, 34, 34, 17, accent ? PRIMARY : VARIANT);
    picker_label(picker, x + 10, 676, x + 32, 18, accent ? ON_PRIMARY : INK, key);
    picker_label(picker, x + 44, 676, x + 240, 21, INK, label);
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
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) != 0)
        return false;
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    picker->window = SDL_CreateWindow(
#ifdef ALICEHUB_MACOS
        "AliceHub",
#else
        "AliceHub Steam Deck",
#endif
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        PICKER_WIDTH, PICKER_HEIGHT, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!picker->window)
        return false;
    char icon_path[HUB_PATH_SIZE];
    if (hub_asset_path(icon_path, "alicehub.png"))
        picker_set_window_icon(picker->window, icon_path);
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
