#ifndef ALICEHUB_UI_ANIM_H
#define ALICEHUB_UI_ANIM_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static inline float ui_absf(float v)
{
    return v < 0.0f ? -v : v;
}

static inline float ui_clamp01(float t)
{
    if (t <= 0.0f)
        return 0.0f;
    if (t >= 1.0f)
        return 1.0f;
    return t;
}

static inline float ui_ease_out_cubic(float t)
{
    float u = 1.0f - ui_clamp01(t);
    return 1.0f - u * u * u;
}

static inline float ui_ease_out_quint(float t)
{
    float u = 1.0f - ui_clamp01(t);
    float u2 = u * u;
    return 1.0f - u2 * u2 * u;
}

static inline float ui_ease_in_out_cubic(float t)
{
    t = ui_clamp01(t);
    if (t < 0.5f)
        return 4.0f * t * t * t;
    float u = -2.0f * t + 2.0f;
    return 1.0f - (u * u * u) * 0.5f;
}

static inline float ui_lerp_f(float a, float b, float t)
{
    t = ui_clamp01(t);
    return a + (b - a) * t;
}

static inline int ui_lerp_i(int a, int b, float t)
{
    float v = ui_lerp_f((float)a, (float)b, t);
    return (int)(v >= 0.0f ? (v + 0.5f) : (v - 0.5f));
}

/* Frame-rate-independent exponential ease toward target (no <math.h> required). */
static inline bool ui_step_exp_f(float *current, float target, uint64_t dt_ms, float half_life_ms, float eps)
{
    float diff = target - *current;
    if (ui_absf(diff) <= eps) {
        *current = target;
        return false;
    }
    if (dt_ms == 0)
        return true;
    if (dt_ms > 100u)
        dt_ms = 100u;
    float hl = half_life_ms > 1.0f ? half_life_ms : 1.0f;
    /* 0.5^(dt/hl) = exp(-ln(2) * dt / hl), approximated via 4th-order Taylor reciprocal. */
    float x = ((float)dt_ms * 0.69314718f) / hl;
    float factor;
    if (x >= 7.0f) {
        factor = 1.0f;
    } else {
        float exp_x = 1.0f + x * (1.0f + x * (0.5f + x * (0.16666667f + x * 0.04166667f)));
        factor = 1.0f - (1.0f / exp_x);
    }
    *current += diff * factor;
    if (ui_absf(target - *current) <= eps) {
        *current = target;
        return false;
    }
    return true;
}

static inline unsigned ui_lerp_rgb24(unsigned from, unsigned to, unsigned alpha)
{
    if (alpha == 0u)
        return from & 0xffffffu;
    if (alpha >= 255u)
        return to & 0xffffffu;
    unsigned inv = 255u - alpha;
    unsigned r = (((from >> 16) & 0xffu) * inv + ((to >> 16) & 0xffu) * alpha + 127u) / 255u;
    unsigned g = (((from >> 8) & 0xffu) * inv + ((to >> 8) & 0xffu) * alpha + 127u) / 255u;
    unsigned b = ((from & 0xffu) * inv + (to & 0xffu) * alpha + 127u) / 255u;
    return (r << 16) | (g << 8) | b;
}

/* Fast integer RGB565 blend: alpha in [0, 32] (0 = a, 32 = b). */
static inline uint16_t ui_blend_rgb565_32(uint16_t a, uint16_t b, unsigned alpha32)
{
    if (alpha32 == 0u)
        return a;
    if (alpha32 >= 32u)
        return b;
    unsigned inv = 32u - alpha32;
    uint32_t ax = ((uint32_t)a | ((uint32_t)a << 16)) & 0x07e0f81fu;
    uint32_t bx = ((uint32_t)b | ((uint32_t)b << 16)) & 0x07e0f81fu;
    uint32_t res = ((ax * inv + bx * alpha32) >> 5) & 0x07e0f81fu;
    return (uint16_t)(res | (res >> 16));
}

/* Darken an RGB565 pixel by factor in [0, 32] (32 = unchanged, 0 = black). */
static inline uint16_t ui_scale_rgb565_32(uint16_t c, unsigned scale32)
{
    if (scale32 >= 32u)
        return c;
    if (scale32 == 0u)
        return 0;
    uint32_t cx = ((uint32_t)c | ((uint32_t)c << 16)) & 0x07e0f81fu;
    uint32_t res = ((cx * scale32) >> 5) & 0x07e0f81fu;
    return (uint16_t)(res | (res >> 16));
}

/*
 * Extract a harmonious accent color (RGB888) from an RGB565 cover image.
 * Prefers rich, vibrant mid-tone pixels and softly blends toward a refined
 * AliceHub indigo/rose fallback when artwork is mostly monochrome or dark.
 */
static inline unsigned ui_extract_cover_accent(const uint16_t *rgb565, int w, int h, unsigned fallback)
{
    if (!rgb565 || w <= 0 || h <= 0)
        return fallback;
    uint64_t r_sum = 0, g_sum = 0, b_sum = 0, w_sum = 0;
    int step_x = w > 64 ? w / 28 : 2;
    int step_y = h > 64 ? h / 24 : 2;
    if (step_x < 1) step_x = 1;
    if (step_y < 1) step_y = 1;
    for (int y = step_y; y < h - step_y; y += step_y) {
        const uint16_t *row = rgb565 + (size_t)y * (size_t)w;
        for (int x = step_x; x < w - step_x; x += step_x) {
            uint16_t c = row[x];
            unsigned r = ((unsigned)(c >> 11) * 255u) / 31u;
            unsigned g = (((unsigned)(c >> 5) & 0x3fu) * 255u) / 63u;
            unsigned b = ((unsigned)(c & 0x1fu) * 255u) / 31u;
            unsigned hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
            unsigned lo = r < g ? (r < b ? r : b) : (g < b ? g : b);
            unsigned sat = hi - lo;
            if (hi < 48u || lo > 225u || sat < 26u)
                continue;
            unsigned weight = sat * sat;
            r_sum += (uint64_t)r * weight;
            g_sum += (uint64_t)g * weight;
            b_sum += (uint64_t)b * weight;
            w_sum += weight;
        }
    }
    if (w_sum == 0)
        return fallback;
    unsigned r = (unsigned)(r_sum / w_sum);
    unsigned g = (unsigned)(g_sum / w_sum);
    unsigned b = (unsigned)(b_sum / w_sum);
    /* Lift dark accents so they stay luminous on obsidian surfaces. */
    unsigned hi = r > g ? (r > b ? r : b) : (g > b ? g : b);
    if (hi > 0u && hi < 190u) {
        unsigned scale = (190u * 256u) / hi;
        r = (r * scale) >> 8;
        g = (g * scale) >> 8;
        b = (b * scale) >> 8;
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
    }
    unsigned extracted = (r << 16) | (g << 8) | b;
    /* Blend slightly with fallback for cohesive UI tone. */
    return ui_lerp_rgb24(extracted, fallback, 46u);
}

/*
 * Composite a smooth horizontal slide + cross-fade transition between `prev` and `curr`
 * within vertical band [y_start, y_end), leaving header/footer rows crisp from `curr`.
 *   dir > 0 : push / next page (curr enters from right, prev recedes left)
 *   dir < 0 : pop  / prev page (curr enters from left,  prev recedes right)
 */
static inline void ui_compose_slide_fade(uint16_t *dst, int dst_stride,
                                         const uint16_t *prev, const uint16_t *curr,
                                         int w, int h, int y_start, int y_end,
                                         float progress, int dir)
{
    if (!dst || !curr || w <= 0 || h <= 0)
        return;
    float p = ui_ease_out_cubic(progress);
    unsigned alpha32 = (unsigned)(p * 32.0f + 0.5f);
    if (!prev || alpha32 >= 32u) {
        for (int y = 0; y < h; ++y)
            memcpy(dst + (size_t)y * (size_t)dst_stride, curr + (size_t)y * (size_t)w, (size_t)w * sizeof(uint16_t));
        return;
    }
    if (y_start < 0) y_start = 0;
    if (y_end > h) y_end = h;
    if (y_start > y_end) y_start = y_end;

    /* Persistent header (above y_start) & footer (below y_end): cross-fade in place without sliding. */
    for (int y = 0; y < y_start; ++y) {
        uint16_t *out = dst + (size_t)y * (size_t)dst_stride;
        const uint16_t *pr = prev + (size_t)y * (size_t)w;
        const uint16_t *cr = curr + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x)
            out[x] = ui_blend_rgb565_32(pr[x], cr[x], alpha32);
    }
    for (int y = y_end; y < h; ++y) {
        uint16_t *out = dst + (size_t)y * (size_t)dst_stride;
        const uint16_t *pr = prev + (size_t)y * (size_t)w;
        const uint16_t *cr = curr + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x)
            out[x] = ui_blend_rgb565_32(pr[x], cr[x], alpha32);
    }

    int sign = dir >= 0 ? 1 : -1;
    int curr_shift = ui_lerp_i(sign * 44, 0, p);
    int prev_shift = ui_lerp_i(0, -sign * 22, p);
    for (int y = y_start; y < y_end; ++y) {
        uint16_t *out = dst + (size_t)y * (size_t)dst_stride;
        const uint16_t *pr = prev + (size_t)y * (size_t)w;
        const uint16_t *cr = curr + (size_t)y * (size_t)w;
        for (int x = 0; x < w; ++x) {
            int sx_prev = x - prev_shift;
            int sx_curr = x - curr_shift;
            if (sx_prev < 0) sx_prev = 0;
            else if (sx_prev >= w) sx_prev = w - 1;
            if (sx_curr < 0) sx_curr = 0;
            else if (sx_curr >= w) sx_curr = w - 1;
            out[x] = ui_blend_rgb565_32(pr[sx_prev], cr[sx_curr], alpha32);
        }
    }
}

#endif
