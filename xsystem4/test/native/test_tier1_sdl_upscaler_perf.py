"""Tier 1 performance, bit-accuracy, and active-state tests for cmake/sdl_upscaler.{h,c}."""

import os
from pathlib import Path
import re
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

ACCURACY_AND_ACTIVE_HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_upscaler.h"

static Uint8 ref_ch(Uint32 c, int shift) { return (Uint8)(c >> shift); }
static int ref_clamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static int ref_min(int a, int b) { return a < b ? a : b; }
static int ref_max(int a, int b) { return a > b ? a : b; }
static int ref_interp(int c, int x, int y, int d) { return 9 * c + 3 * (x + y) + d; }
static int ref_luma(Uint32 c) {
    return (306 * ref_ch(c, 16) + 601 * ref_ch(c, 8) + 117 * ref_ch(c, 0) + 512) >> 10;
}
static int ref_lanczos(int a, int b, int c, int d) { return -86 * a + 889 * b + 239 * c - 18 * d; }
static int ref_catmull(int a, int b, int c, int d) { return -72 * a + 888 * b + 232 * c - 24 * d; }
static int ref_gauss(int a, int b, int c, int d, int e) {
    return (63 * (a + e) + 251 * (b + d) + 396 * c + 512) >> 10;
}
static int ref_blend_soft(int val, int bi, int softness) {
    if (softness <= 0) return val;
    int w = (softness * 65) / 100;
    if (w > 85) w = 85;
    return val + ((bi - val) * w) / 100;
}
static Uint32 ref_apply_tone(const SdlUpscaler *st, int r, int g, int b) {
    r = ref_clamp(r, 0, 255);
    g = ref_clamp(g, 0, 255);
    b = ref_clamp(b, 0, 255);
    if (st->vibrance != 0) {
        int y = (306 * r + 601 * g + 117 * b + 512) >> 10;
        int mx = ref_max(r, ref_max(g, b));
        int mn = ref_min(r, ref_min(g, b));
        int sat = mx - mn;
        float vib = (float)st->vibrance / 100.0f;
        float factor = 1.0f + vib * (1.0f - ((float)sat / 255.0f) * (vib > 0.0f ? 0.65f : 0.25f));
        r = ref_clamp((int)((float)y + ((float)(r - y)) * factor + 0.5f), 0, 255);
        g = ref_clamp((int)((float)y + ((float)(g - y)) * factor + 0.5f), 0, 255);
        b = ref_clamp((int)((float)y + ((float)(b - y)) * factor + 0.5f), 0, 255);
    }
    if (st->gamma_pct != 100) {
        r = st->gamma_lut[r];
        g = st->gamma_lut[g];
        b = st->gamma_lut[b];
    }
    return 0xff000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
}

static const Uint32 *srow(const SDL_Surface *s, int y) {
    return (const Uint32 *)((const Uint8 *)s->pixels + (size_t)y * s->pitch);
}

static void ref_cas_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst) {
    int w = st->width, h = st->height;
    float peak_max = -0.20f * (st->strength / 200.0f < 0.0f ? 0.0f : (st->strength / 200.0f > 1.0f ? 1.0f : st->strength / 200.0f));
    int thr = (st->edge_threshold * 64) / 100;
    for (int dy = 0; dy < h * 2; dy++) {
        int y = dy / 2;
        int ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
        int py = ref_max(0, y - 1), qy = ref_min(h - 1, y + 1);
        const Uint32 *r_c = srow(src, y), *r_ny = srow(src, ny);
        const Uint32 *r_n = srow(src, py), *r_s = srow(src, qy);
        Uint32 *out = dst + (size_t)dy * (w * 2);
        for (int dx = 0; dx < w * 2; dx++) {
            int x = dx / 2;
            int nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
            int lx = ref_max(0, x - 1), rx = ref_min(w - 1, x + 1);
            int rgb[3];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int base = (ref_interp(ref_ch(r_c[x], sh), ref_ch(r_c[nx], sh),
                                       ref_ch(r_ny[x], sh), ref_ch(r_ny[nx], sh)) + 8) >> 4;
                int n = ref_ch(r_n[x], sh), s = ref_ch(r_s[x], sh);
                int we = ref_ch(r_c[lx], sh), ea = ref_ch(r_c[rx], sh);
                int mn = ref_min(base, ref_min(ref_min(n, s), ref_min(we, ea)));
                int mx = ref_max(base, ref_max(ref_max(n, s), ref_max(we, ea)));
                int span = mx - mn;
                float gate = thr > 0 ? ((float)(span - thr) / 24.0f) : 1.0f;
                if (gate < 0.0f) gate = 0.0f;
                if (gate > 1.0f) gate = 1.0f;
                int denom = mx > 0 ? mx : 1;
                float ratio = (float)ref_min(mn, 255 - mx) / (float)denom;
                float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
                float weight = amp * peak_max * gate;
                float sharpened = ((float)base + (float)(n + s + we + ea) * weight) / (1.0f + 4.0f * weight);
                int out_c = ref_clamp((int)(sharpened + 0.5f), 0, 255);
                rgb[i] = ref_blend_soft(out_c, base, st->softness);
            }
            out[dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
        }
    }
}

static void ref_fsr_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst) {
    int w = st->width, h = st->height;
    float boost_base = (float)st->strength / 100.0f * 0.55f;
    if (boost_base < 0.0f) boost_base = 0.0f;
    if (boost_base > 1.2f) boost_base = 1.2f;
    int thr = (st->edge_threshold * 64) / 100;
    for (int dy = 0; dy < h * 2; dy++) {
        int y = dy / 2;
        int ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
        const Uint32 *r_c = srow(src, y), *r_ny = srow(src, ny);
        Uint32 *out = dst + (size_t)dy * (w * 2);
        for (int dx = 0; dx < w * 2; dx++) {
            int x = dx / 2;
            int nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
            Uint32 c0 = r_c[x], cx = r_c[nx], cy = r_ny[x], cd = r_ny[nx];
            int l0 = ref_luma(c0), lx = ref_luma(cx), ly = ref_luma(cy), ld = ref_luma(cd);
            int dir_diff = abs(lx - ly) - abs(l0 - ld);
            int w0 = 9, wx = 3, wy = 3, wd = 1;
            if (dir_diff > 10) { w0 = 10; wd = 3; wx = 2; wy = 1; }
            else if (dir_diff < -10) { w0 = 7; wx = 4; wy = 4; wd = 1; }
            int rgb[3];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int v0 = ref_ch(c0, sh), vx = ref_ch(cx, sh);
                int vy = ref_ch(cy, sh), vd = ref_ch(cd, sh);
                int bi = (ref_interp(v0, vx, vy, vd) + 8) >> 4;
                int val = (w0 * v0 + wx * vx + wy * vy + wd * vd + 8) >> 4;
                int mn = ref_min(ref_min(v0, vx), ref_min(vy, vd));
                int mx = ref_max(ref_max(v0, vx), ref_max(vy, vd));
                int span = mx - mn;
                if (st->strength > 0 && span > thr) {
                    int avg = (v0 + vx + vy + vd + 2) >> 2;
                    float gate = thr > 0 ? ((float)(span - thr) / 24.0f) : 1.0f;
                    if (gate < 0.0f) gate = 0.0f;
                    if (gate > 1.0f) gate = 1.0f;
                    int denom = mx > 0 ? mx : 1;
                    float ratio = (float)ref_min(mn, 255 - mx) / (float)denom;
                    float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
                    val = (int)((float)val + (float)(val - avg) * amp * boost_base * gate + 0.5f);
                    if (st->anti_ring) val = ref_clamp(val, mn, mx);
                }
                rgb[i] = ref_blend_soft(val, bi, st->softness);
            }
            out[dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
        }
    }
}

static void ref_cubic_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst, bool use_catmull) {
    int w = st->width, h = st->height, stride = w * 2;
    int16_t *horiz = (int16_t *)malloc((size_t)w * 2 * h * 3 * sizeof(int16_t));
    assert(horiz);
    for (int y = 0; y < h; y++) {
        const Uint32 *row = srow(src, y);
        for (int x = 0; x < w; x++) {
            Uint32 a = row[ref_max(0, x - 2)], b = row[ref_max(0, x - 1)];
            Uint32 c = row[x], d = row[ref_min(w - 1, x + 1)], e = row[ref_min(w - 1, x + 2)];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int ca = ref_ch(a, sh), cb = ref_ch(b, sh), cc = ref_ch(c, sh);
                int cd = ref_ch(d, sh), ce = ref_ch(e, sh);
                int left = use_catmull ? ref_catmull(cd, cc, cb, ca) : ref_lanczos(cd, cc, cb, ca);
                int right = use_catmull ? ref_catmull(cb, cc, cd, ce) : ref_lanczos(cb, cc, cd, ce);
                horiz[((size_t)y * stride + x * 2) * 3 + i] = (int16_t)((left + 8) >> 4);
                horiz[((size_t)y * stride + x * 2 + 1) * 3 + i] = (int16_t)((right + 8) >> 4);
            }
        }
    }
    int sharp_scale = use_catmull ? 40 : 45;
    for (int y = 0; y < h; y++) {
        const int16_t *a = horiz + (size_t)ref_max(0, y - 2) * stride * 3;
        const int16_t *b = horiz + (size_t)ref_max(0, y - 1) * stride * 3;
        const int16_t *c = horiz + (size_t)y * stride * 3;
        const int16_t *d = horiz + (size_t)ref_min(h - 1, y + 1) * stride * 3;
        const int16_t *e = horiz + (size_t)ref_min(h - 1, y + 2) * stride * 3;
        const Uint32 *s_cur = srow(src, y);
        const Uint32 *s_prev = srow(src, ref_max(0, y - 1));
        const Uint32 *s_next = srow(src, ref_min(h - 1, y + 1));
        Uint32 *top = dst + (size_t)(y * 2) * stride;
        Uint32 *bot = dst + (size_t)(y * 2 + 1) * stride;
        for (int x = 0; x < stride; x++) {
            int sx = x >> 1;
            int nx = ref_clamp(sx + ((x & 1) ? 1 : -1), 0, w - 1);
            int up_ch[3], down_ch[3];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int up = ((use_catmull ? ref_catmull(d[x*3+i], c[x*3+i], b[x*3+i], a[x*3+i])
                                       : ref_lanczos(d[x*3+i], c[x*3+i], b[x*3+i], a[x*3+i])) + 32768) >> 16;
                int down = ((use_catmull ? ref_catmull(b[x*3+i], c[x*3+i], d[x*3+i], e[x*3+i])
                                         : ref_lanczos(b[x*3+i], c[x*3+i], d[x*3+i], e[x*3+i])) + 32768) >> 16;
                if (st->anti_ring || st->strength > 0 || st->softness > 0) {
                    int c0 = ref_ch(s_cur[sx], sh), cx = ref_ch(s_cur[nx], sh);
                    int pu = ref_ch(s_prev[sx], sh), pux = ref_ch(s_prev[nx], sh);
                    int pd = ref_ch(s_next[sx], sh), pdx = ref_ch(s_next[nx], sh);
                    if (st->strength > 0) {
                        int avg_u = (c0 + cx + pu + pux + 2) >> 2;
                        int avg_d = (c0 + cx + pd + pdx + 2) >> 2;
                        up += (st->strength * sharp_scale * (up - avg_u)) / 10000;
                        down += (st->strength * sharp_scale * (down - avg_d)) / 10000;
                    }
                    if (st->anti_ring) {
                        int lo_u = ref_min(ref_min(c0, cx), ref_min(pu, pux));
                        int hi_u = ref_max(ref_max(c0, cx), ref_max(pu, pux));
                        int lo_d = ref_min(ref_min(c0, cx), ref_min(pd, pdx));
                        int hi_d = ref_max(ref_max(c0, cx), ref_max(pd, pdx));
                        up = ref_clamp(up, lo_u, hi_u);
                        down = ref_clamp(down, lo_d, hi_d);
                    }
                    if (st->softness > 0) {
                        int bi_u = (ref_interp(c0, cx, pu, pux) + 8) >> 4;
                        int bi_d = (ref_interp(c0, cx, pd, pdx) + 8) >> 4;
                        up = ref_blend_soft(up, bi_u, st->softness);
                        down = ref_blend_soft(down, bi_d, st->softness);
                    }
                }
                up_ch[i] = up;
                down_ch[i] = down;
            }
            top[x] = ref_apply_tone(st, up_ch[2], up_ch[1], up_ch[0]);
            bot[x] = ref_apply_tone(st, down_ch[2], down_ch[1], down_ch[0]);
        }
    }
    free(horiz);
}

static int ref_yuv_dist(Uint32 a, Uint32 b) {
    int dr = abs((int)ref_ch(a, 16) - (int)ref_ch(b, 16));
    int dg = abs((int)ref_ch(a, 8) - (int)ref_ch(b, 8));
    int db = abs((int)ref_ch(a, 0) - (int)ref_ch(b, 0));
    int dy = (306 * dr + 601 * dg + 117 * db) >> 10;
    int du = abs(((int)ref_ch(a, 0) - (int)ref_ch(a, 8)) - ((int)ref_ch(b, 0) - (int)ref_ch(b, 8)));
    int dv = abs(((int)ref_ch(a, 16) - (int)ref_ch(a, 8)) - ((int)ref_ch(b, 16) - (int)ref_ch(b, 8)));
    return 4 * dy + (du >> 1) + (dv >> 1);
}

static void ref_xbrz_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst) {
    int w = st->width, h = st->height;
    int tol = 50 + ((100 - st->edge_threshold) * 260) / 100;
    int str = ref_clamp(st->strength, 0, 150);
    for (int dy = 0; dy < h * 2; dy++) {
        int y = dy / 2;
        int vy = dy % 2 ? ref_min(h - 1, y + 1) : ref_max(0, y - 1);
        const Uint32 *r_c = srow(src, y), *r_v = srow(src, vy);
        Uint32 *out = dst + (size_t)dy * (w * 2);
        for (int dx = 0; dx < w * 2; dx++) {
            int x = dx / 2;
            int hx = dx % 2 ? ref_min(w - 1, x + 1) : ref_max(0, x - 1);
            Uint32 mc = r_c[x], h_nb = r_c[hx], v_nb = r_v[x], diag = r_v[hx];
            int d_hv = ref_yuv_dist(h_nb, v_nb);
            int d_ch = ref_yuv_dist(mc, h_nb);
            int d_cv = ref_yuv_dist(mc, v_nb);
            int min_c = ref_min(d_ch, d_cv);
            int blend = 0;
            if (min_c > d_hv && d_hv < tol) {
                int ratio = ((min_c - d_hv) * 100) / ref_max(tol, 16);
                if (ratio > 100) ratio = 100;
                blend = (ratio * str) / 150;
                if (blend > 90) blend = 90;
            }
            int rgb[3];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int c = ref_ch(mc, sh);
                int edge = (ref_ch(h_nb, sh) + ref_ch(v_nb, sh) + 1) >> 1;
                int val = c + ((edge - c) * blend) / 100;
                if (st->softness > 0) {
                    int bi = (ref_interp(c, ref_ch(h_nb, sh), ref_ch(v_nb, sh), ref_ch(diag, sh)) + 8) >> 4;
                    val = val + ((bi - val) * st->softness * 35) / 10000;
                }
                rgb[i] = val;
            }
            out[dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
        }
    }
}

static void ref_sharp_bilinear_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst) {
    int w = st->width, h = st->height;
    int blend_bi = 12 + (st->softness * 88) / 100;
    for (int dy = 0; dy < h * 2; dy++) {
        int y = dy / 2;
        int ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
        const Uint32 *r_c = srow(src, y), *r_ny = srow(src, ny);
        Uint32 *out = dst + (size_t)dy * (w * 2);
        for (int dx = 0; dx < w * 2; dx++) {
            int x = dx / 2;
            int nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
            int rgb[3];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int c = ref_ch(r_c[x], sh);
                int bi = (ref_interp(c, ref_ch(r_c[nx], sh), ref_ch(r_ny[x], sh), ref_ch(r_ny[nx], sh)) + 8) >> 4;
                rgb[i] = c + ((bi - c) * blend_bi) / 100;
            }
            out[dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
        }
    }
}

typedef struct { Uint8 luma, blur, low, high; } RefLuma;

static void ref_anime4k_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst) {
    int w = st->width, h = st->height;
    RefLuma *horiz = (RefLuma *)malloc((size_t)w * h * sizeof(RefLuma));
    RefLuma *stats = (RefLuma *)malloc((size_t)w * h * sizeof(RefLuma));
    assert(horiz && stats);
    for (int y = 0; y < h; y++) {
        const Uint32 *row = srow(src, y);
        for (int x = 0; x < w; x++) {
            int a = ref_luma(row[ref_max(0, x - 2)]), b = ref_luma(row[ref_max(0, x - 1)]);
            int c = ref_luma(row[x]), d = ref_luma(row[ref_min(w - 1, x + 1)]), e = ref_luma(row[ref_min(w - 1, x + 2)]);
            horiz[(size_t)y * w + x] = (RefLuma){(Uint8)c, (Uint8)ref_gauss(a, b, c, d, e),
                (Uint8)ref_min(b, ref_min(c, d)), (Uint8)ref_max(b, ref_max(c, d))};
        }
    }
    for (int y = 0; y < h; y++) {
        const RefLuma *a = horiz + (size_t)ref_max(0, y - 2) * w;
        const RefLuma *b = horiz + (size_t)ref_max(0, y - 1) * w;
        const RefLuma *c = horiz + (size_t)y * w;
        const RefLuma *d = horiz + (size_t)ref_min(h - 1, y + 1) * w;
        const RefLuma *e = horiz + (size_t)ref_min(h - 1, y + 2) * w;
        for (int x = 0; x < w; x++) {
            stats[(size_t)y * w + x] = (RefLuma){c[x].luma,
                (Uint8)ref_gauss(a[x].blur, b[x].blur, c[x].blur, d[x].blur, e[x].blur),
                (Uint8)ref_min(b[x].low, ref_min(c[x].low, d[x].low)),
                (Uint8)ref_max(b[x].high, ref_max(c[x].high, d[x].high))};
        }
    }
    int thr_16 = (st->edge_threshold * 816) / 100;
    for (int dy = 0; dy < h * 2; dy++) {
        int y = dy / 2;
        int ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
        const Uint32 *row = srow(src, y), *other = srow(src, ny);
        const RefLuma *top = stats + (size_t)y * w, *adj = stats + (size_t)ny * w;
        Uint32 *out = dst + (size_t)dy * (w * 2);
        for (int dx = 0; dx < w * 2; dx++) {
            int x = dx / 2;
            int nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
            RefLuma a = top[x], b = top[nx], c = adj[x], d = adj[nx];
            int value = ref_interp(a.luma, b.luma, c.luma, d.luma);
            int blur = ref_interp(a.blur, b.blur, c.blur, d.blur);
            int low = ref_interp(a.low, b.low, c.low, d.low);
            int high = ref_interp(a.high, b.high, c.high, d.high);
            int span = high - low;
            int gate = 1024;
            if (thr_16 > 0) {
                int lo_g = (thr_16 * 35) / 100;
                int hi_g = thr_16 + 163;
                if (span <= lo_g) gate = 0;
                else if (span < hi_g) gate = ((span - lo_g) * 1024) / (hi_g - lo_g);
            }
            int enhanced = value + ((((st->strength * (value - blur)) / 100) * gate) >> 10);
            if (st->deblur > 0) {
                int lo_e = ref_max(122, thr_16);
                int hi_e = ref_max(653, thr_16 + 490);
                if (span > lo_e) {
                    int edge_w = span >= hi_e ? 1024 : ((span - lo_e) * 1024) / (hi_e - lo_e);
                    int mid = (low + high) >> 1;
                    int target = enhanced < mid ? low : high;
                    int blend_w = (st->deblur * 45 * edge_w) / 10000;
                    enhanced += ((target - enhanced) * blend_w) >> 10;
                }
            }
            int final_v = st->anti_ring ? ref_clamp(enhanced, low, high) : ref_clamp(enhanced, 0, 255 * 16);
            int detail = final_v - value;
            int rgb[3];
            for (int i = 0; i < 3; i++) {
                int sh = i * 8;
                int base16 = ref_interp(ref_ch(row[x], sh), ref_ch(row[nx], sh),
                                        ref_ch(other[x], sh), ref_ch(other[nx], sh));
                int base8 = (base16 + 8) >> 4;
                int enh8 = ref_clamp((base16 + detail + 8) >> 4, 0, 255);
                rgb[i] = ref_blend_soft(enh8, base8, st->softness);
            }
            out[dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
        }
    }
    free(horiz);
    free(stats);
}

static void ref_nearest_tone_2x(const SdlUpscaler *st, const SDL_Surface *src, Uint32 *dst) {
    int w = st->width, h = st->height;
    for (int y = 0; y < h; y++) {
        const Uint32 *row = srow(src, y);
        Uint32 *top = dst + (size_t)(y * 2) * (w * 2);
        Uint32 *bot = dst + (size_t)(y * 2 + 1) * (w * 2);
        for (int x = 0; x < w; x++) {
            Uint32 p = row[x];
            Uint32 t = ref_apply_tone(st, ref_ch(p, 16), ref_ch(p, 8), ref_ch(p, 0));
            top[x * 2] = t; top[x * 2 + 1] = t;
            bot[x * 2] = t; bot[x * 2 + 1] = t;
        }
    }
}

static void fill_synthetic_image(SDL_Surface *surf) {
    int w = surf->w, h = surf->h;
    for (int y = 0; y < h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + (size_t)y * surf->pitch);
        for (int x = 0; x < w; x++) {
            int r, g, b;
            if (y < h / 2) {
                // Smooth 2D color gradient + diagonal high-contrast edge stripes.
                r = (x * 255) / (w - 1);
                g = (y * 255) / (h / 2 - 1);
                b = ((x + y) * 191) / (w + h / 2) + 32;
                if (((x - y) & 15) == 0 || ((x + y) & 31) == 0) {
                    r = 240; g = 30; b = 200;
                }
            } else if (y < (h * 3) / 4) {
                // Fine 1px text-like glyph strokes on dark dialogue box + checkerboard patch.
                r = 24; g = 34; b = 64;
                if (x >= 10 && x < w - 10) {
                    int gx = (x - 10) % 10;
                    int gy = (y - h / 2) % 12;
                    if ((gy == 2 && gx >= 1 && gx <= 7) ||
                        (gx == 4 && gy >= 2 && gy <= 9) ||
                        (gy == 6 && gx >= 2 && gx <= 6) ||
                        (gx == gy && gx >= 1 && gx <= 7)) {
                        r = 245; g = 242; b = 230;
                    }
                }
                if (x >= w - 24 && y >= h / 2 + 4 && y < h / 2 + 24) {
                    int v = ((x ^ y) & 1) ? 210 : 45;
                    r = v; g = 255 - v; b = (v + 80) & 255;
                }
            } else {
                // Solid flat region + extreme RGB corner values (0, 1, 127, 128, 254, 255).
                r = 128; g = 128; b = 128;
                if (x < 6) {
                    static const int vals[6] = {0, 1, 127, 128, 254, 255};
                    r = vals[x];
                    g = vals[(x + y) % 6];
                    b = vals[(x * 2 + y) % 6];
                }
            }
            row[x] = 0xff000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
        }
    }
}

static void clear_env(void) {
    SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "", 1);
    SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "100", 1);
}

static void check_mode(const char *mode, SDL_Renderer *renderer, SDL_Texture *native,
                       SDL_Surface *source, Uint32 *actual, Uint32 *expected,
                       int max_allowed_err, const char *label) {
    int ow = source->w * 2, oh = source->h * 2;
    SdlUpscaler st = {0};
    SDL_setenv("ALICEHUB_UPSCALER", mode, 1);
    sdl_upscaler_reset(&st, native);
    assert(sdl_upscaler_is_active(&st));

    SDL_Texture *tex = sdl_upscaler_texture(&st, renderer, native, source, NULL);
    assert(tex && tex != native);
    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888,
                                actual, ow * (int)sizeof(Uint32)) == 0);

    if (!strcmp(mode, "cas")) ref_cas_2x(&st, source, expected);
    else if (!strcmp(mode, "fsr")) ref_fsr_2x(&st, source, expected);
    else if (!strcmp(mode, "anime4k")) ref_anime4k_2x(&st, source, expected);
    else if (!strcmp(mode, "lanczos")) ref_cubic_2x(&st, source, expected, false);
    else if (!strcmp(mode, "catmull_rom")) ref_cubic_2x(&st, source, expected, true);
    else if (!strcmp(mode, "xbrz")) ref_xbrz_2x(&st, source, expected);
    else if (!strcmp(mode, "sharp_bilinear")) ref_sharp_bilinear_2x(&st, source, expected);
    else if (!strcmp(mode, "nearest")) ref_nearest_tone_2x(&st, source, expected);
    else assert(0);

    int max_err = 0;
    int diff_pixels = 0;
    for (int i = 0; i < ow * oh; i++) {
        Uint32 a = actual[i], e = expected[i];
        int er = abs((int)ref_ch(a, 16) - (int)ref_ch(e, 16));
        int eg = abs((int)ref_ch(a, 8) - (int)ref_ch(e, 8));
        int eb = abs((int)ref_ch(a, 0) - (int)ref_ch(e, 0));
        int m = ref_max(er, ref_max(eg, eb));
        if (m > max_err) max_err = m;
        if (m > 0) diff_pixels++;
    }
    if (max_err > max_allowed_err) {
        fprintf(stderr, "FAIL %s (%s): max_err=%d > %d (diff_pixels=%d)\n",
                mode, label, max_err, max_allowed_err, diff_pixels);
        exit(1);
    }

    // Verify dirty sub-rect update matches full rebuild bit-for-bit.
    SDL_Rect patch = {source->w / 4, source->h / 4, 17, 13};
    SDL_FillRect(source, &patch, 0xffd46a31u);
    sdl_upscaler_dirty(&st, &patch);
    tex = sdl_upscaler_texture(&st, renderer, native, source, NULL);
    assert(tex && tex != native);
    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888,
                                actual, ow * (int)sizeof(Uint32)) == 0);
    sdl_upscaler_reset(&st, native);
    tex = sdl_upscaler_texture(&st, renderer, native, source, NULL);
    assert(tex && tex != native);
    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888,
                                expected, ow * (int)sizeof(Uint32)) == 0);
    assert(memcmp(actual, expected, (size_t)ow * oh * sizeof(Uint32)) == 0);
    fill_synthetic_image(source);

    sdl_upscaler_reset(&st, NULL);
    assert(!sdl_upscaler_is_active(&st));
    printf("ACCURACY OK %-15s %-22s max_err=%d diff_px=%d\n", mode, label, max_err, diff_pixels);
}

int main(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    enum { W = 160, H = 120, OW = W * 2, OH = H * 2 };
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, OW, OH, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
    assert(target && source);
    fill_synthetic_image(source);

    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    assert(renderer && SDL_RenderSetLogicalSize(renderer, W, H) == 0);
    SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                           SDL_TEXTUREACCESS_STREAMING, W, H);
    assert(native);
    assert(SDL_UpdateTexture(native, NULL, source->pixels, source->pitch) == 0);

    // 1. Verify sdl_upscaler_is_active() semantics
    assert(!sdl_upscaler_is_active(NULL));
    SdlUpscaler st = {0};
    assert(!sdl_upscaler_is_active(&st));

    clear_env();
    SDL_setenv("ALICEHUB_UPSCALER", "default", 1);
    sdl_upscaler_reset(&st, native);
    assert(!sdl_upscaler_is_active(&st));
    assert(sdl_upscaler_texture(&st, renderer, native, source, NULL) == native);

    clear_env();
    SDL_setenv("ALICEHUB_UPSCALER", "nearest", 1);
    sdl_upscaler_reset(&st, native);
    assert(!sdl_upscaler_is_active(&st));
    assert(sdl_upscaler_texture(&st, renderer, native, source, NULL) == native);

    clear_env();
    SDL_setenv("ALICEHUB_UPSCALER", "nearest", 1);
    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "25", 1);
    sdl_upscaler_reset(&st, native);
    assert(sdl_upscaler_is_active(&st));

    clear_env();
    SDL_setenv("ALICEHUB_UPSCALER", "nearest", 1);
    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "115", 1);
    sdl_upscaler_reset(&st, native);
    assert(sdl_upscaler_is_active(&st));
    sdl_upscaler_reset(&st, NULL);
    assert(!sdl_upscaler_is_active(&st));

    // 2. Bit-accuracy across ALL modes and parameter profiles
    Uint32 *actual = (Uint32 *)malloc((size_t)OW * OH * sizeof(Uint32));
    Uint32 *expected = (Uint32 *)malloc((size_t)OW * OH * sizeof(Uint32));
    assert(actual && expected);

    const char *modes_2x[] = {
        "cas", "fsr", "anime4k", "lanczos", "catmull_rom", "xbrz", "sharp_bilinear"
    };
    for (unsigned m = 0; m < sizeof(modes_2x) / sizeof(modes_2x[0]); m++) {
        // Default settings
        clear_env();
        check_mode(modes_2x[m], renderer, native, source, actual, expected, 1, "default");

        // Tuned: high strength, deblur, softness, edge_threshold=0, anti_ring=0
        clear_env();
        SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "175", 1);
        SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "65", 1);
        SDL_setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", "0", 1);
        SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "35", 1);
        SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "0", 1);
        check_mode(modes_2x[m], renderer, native, source, actual, expected, 1, "tuned_thr0_ar0");

        // Positive vibrance + gamma
        clear_env();
        SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "120", 1);
        SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "40", 1);
        SDL_setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", "20", 1);
        SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "20", 1);
        SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "35", 1);
        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "115", 1);
        check_mode(modes_2x[m], renderer, native, source, actual, expected, 2, "vib+35_gamma115");

        // Negative vibrance + lower gamma
        clear_env();
        SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "-40", 1);
        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "85", 1);
        check_mode(modes_2x[m], renderer, native, source, actual, expected, 2, "vib-40_gamma85");
    }

    // Nearest with tone adjustments
    clear_env();
    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "30", 1);
    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "115", 1);
    check_mode("nearest", renderer, native, source, actual, expected, 2, "tone_vib+30_g115");

    clear_env();
    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "-35", 1);
    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "100", 1);
    check_mode("nearest", renderer, native, source, actual, expected, 1, "tone_vib-35_g100");

    free(actual);
    free(expected);
    SDL_DestroyTexture(native);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(source);
    SDL_FreeSurface(target);
    SDL_Quit();
    return 0;
}
"""

BENCHMARK_HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sdl_upscaler.h"

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void fill_vn_frame(SDL_Surface *surf) {
    int w = surf->w, h = surf->h;
    for (int y = 0; y < h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + (size_t)y * surf->pitch);
        for (int x = 0; x < w; x++) {
            Uint8 r, g, b;
            if (y >= (h * 7) / 10) {
                // Flat dialogue box with crisp text strokes (~30% of VN frame)
                r = 18; g = 24; b = 46;
                if (x >= 40 && x < w - 40 && y >= (h * 7) / 10 + 20 && y < h - 20) {
                    int gx = (x - 40) % 14, gy = (y - (h * 7) / 10 - 20) % 18;
                    if ((gy == 3 && gx >= 2 && gx <= 10) || (gx == 6 && gy >= 3 && gy <= 14)) {
                        r = 240; g = 240; b = 235;
                    }
                }
            } else if (x < w / 3) {
                // Smooth gradient background
                r = (Uint8)((x * 180) / (w / 3));
                g = (Uint8)((y * 200) / ((h * 7) / 10));
                b = (Uint8)(120 + ((x + y) & 63));
            } else if (x < (w * 2) / 3) {
                // Cel-shaded anime sprite region: flat color fills with sharp diagonal outlines
                int dx = x - w / 2, dy = y - h / 3;
                int dist2 = dx * dx + dy * dy;
                if (abs(dist2 - 120 * 120) < 420 || abs(dx - dy) <= 1) {
                    r = 32; g = 24; b = 28;
                } else if (dist2 < 120 * 120) {
                    r = 244; g = 206; b = 184;
                } else {
                    r = 96; g = 148; b = 212;
                }
            } else {
                // High-detail texture/edges
                r = (Uint8)((x * 3 + y * 5) & 255);
                g = (Uint8)((x * 7 - y * 2) & 255);
                b = (Uint8)(((x ^ y) * 5) & 255);
            }
            row[x] = 0xff000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
        }
    }
}

int main(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    enum { W = 800, H = 600, OW = W * 2, OH = H * 2, ITERS = 10 };
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, OW, OH, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
    assert(target && source);
    fill_vn_frame(source);

    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    assert(renderer && SDL_RenderSetLogicalSize(renderer, W, H) == 0);
    SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                           SDL_TEXTUREACCESS_STREAMING, W, H);
    assert(native);
    SDL_Rect full = {0, 0, W, H};

    struct { const char *mode; const char *vib; const char *gamma; const char *deblur; const char *label; } cases[] = {
        {"cas", "0", "100", "0", "cas"},
        {"fsr", "0", "100", "0", "fsr"},
        {"anime4k", "0", "100", "0", "anime4k"},
        {"anime4k", "0", "100", "50", "anime4k+deblur"},
        {"lanczos", "0", "100", "0", "lanczos"},
        {"catmull_rom", "0", "100", "0", "catmull_rom"},
        {"xbrz", "0", "100", "0", "xbrz"},
        {"sharp_bilinear", "0", "100", "0", "sharp_bilinear"},
        {"nearest", "30", "115", "0", "nearest+tone"},
    };

    printf("BENCH 800x600->1600x1200 (%d iters):\n", ITERS);
    for (unsigned c = 0; c < sizeof(cases) / sizeof(cases[0]); c++) {
        SDL_setenv("ALICEHUB_UPSCALER", cases[c].mode, 1);
        SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", cases[c].deblur, 1);
        SDL_setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", cases[c].vib, 1);
        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", cases[c].gamma, 1);
        SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "100", 1);

        SdlUpscaler st = {0};
        sdl_upscaler_reset(&st, native);
        // Warmup (allocates output texture + LUT init)
        SDL_Texture *tex = sdl_upscaler_texture(&st, renderer, native, source, NULL);
        assert(tex && tex != native);

        double t0 = now_ms();
        for (int it = 0; it < ITERS; it++) {
            sdl_upscaler_dirty(&st, &full);
            tex = sdl_upscaler_texture(&st, renderer, native, source, NULL);
            assert(tex && tex != native);
        }
        double elapsed = now_ms() - t0;
        printf("  %-16s : %6.2f ms/frame\n", cases[c].label, elapsed / ITERS);
        sdl_upscaler_reset(&st, NULL);
    }

    SDL_DestroyTexture(native);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(source);
    SDL_FreeSurface(target);
    SDL_Quit();
    return 0;
}
"""


class Tier1SdlUpscalerPerfTests(unittest.TestCase):
    def _sdl2_flags(self):
        return shlex.split(subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "sdl2"], text=True))

    def test_bit_accuracy_and_is_active(self):
        cmake = ROOT / "cmake"
        flags = self._sdl2_flags()
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / "accuracy.c"
            executable = Path(directory) / "accuracy"
            fixture.write_text(ACCURACY_AND_ACTIVE_HARNESS, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", f"-I{cmake}",
                 str(fixture), str(cmake / "sdl_upscaler.c"), *flags, "-lm", "-o", str(executable)],
                check=True,
            )
            res = subprocess.run(
                [str(executable)],
                env={**os.environ, "SDL_VIDEODRIVER": "dummy"},
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertIn("ACCURACY OK cas", res.stdout)
            self.assertIn("ACCURACY OK fsr", res.stdout)
            self.assertIn("ACCURACY OK anime4k", res.stdout)
            self.assertIn("ACCURACY OK lanczos", res.stdout)
            self.assertIn("ACCURACY OK catmull_rom", res.stdout)
            self.assertIn("ACCURACY OK xbrz", res.stdout)
            self.assertIn("ACCURACY OK sharp_bilinear", res.stdout)
            self.assertIn("ACCURACY OK nearest", res.stdout)

    def test_benchmark_800x600_to_1600x1200(self):
        cmake = ROOT / "cmake"
        flags = self._sdl2_flags()
        with tempfile.TemporaryDirectory() as directory:
            fixture = Path(directory) / "bench.c"
            executable = Path(directory) / "bench"
            fixture.write_text(BENCHMARK_HARNESS, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", f"-I{cmake}",
                 str(fixture), str(cmake / "sdl_upscaler.c"), *flags, "-lm", "-o", str(executable)],
                check=True,
            )
            res = subprocess.run(
                [str(executable)],
                env={**os.environ, "SDL_VIDEODRIVER": "dummy"},
                check=True,
                capture_output=True,
                text=True,
            )
            print("\n" + res.stdout.strip())
            self.assertIn("BENCH 800x600->1600x1200", res.stdout)

    def test_native_upload_skip_wiring_in_sys35_and_sys3(self):
        gfx_draw = (ROOT / "xsystem35/src/gfx_draw.c").read_text(encoding="utf-8")
        self.assertIn("sdl_upscaler_is_active(&upscaler)", gfx_draw)
        self.assertIn("native_texture_dirty", gfx_draw)
        self.assertIn("upscaler_owns_present", gfx_draw)
        self.assertIn("if (display == gfx_texture && native_texture_dirty)", gfx_draw)

        sys3_cmake = (ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("sdl_upscaler_is_active(&upscaler)", sys3_cmake)
        self.assertIn("g_ags_native_texture_dirty", sys3_cmake)
        self.assertIn("if (display == sdlTexture && g_ags_native_texture_dirty)", sys3_cmake)

        # Runtime test of xsystem35/src/gfx_draw.c + cmake/sdl_upscaler.c
        gfx_harness = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <SDL.h>

static int g_update_texture_calls = 0;
static int g_redraw_calls = 0;
static int counted_SDL_UpdateTexture(SDL_Texture *tex, const SDL_Rect *rect, const void *pixels, int pitch) {
    g_update_texture_calls++;
    return SDL_UpdateTexture(tex, rect, pixels, pitch);
}
#define SDL_UpdateTexture counted_SDL_UpdateTexture
#include "gfx_draw.c"
#undef SDL_UpdateTexture

SDL_Renderer *gfx_renderer = NULL;
SDL_Texture *gfx_texture = NULL;
SDL_Surface *main_surface = NULL;
SDL_Palette *gfx_palette = NULL;
int view_w = 0, view_h = 0;
NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

void gfx_servicePendingScreenshot(void) {}
void modal_render_overlay(void) {}
void gfx_desktop_on_pre_swap(void) {}
void gfx_desktop_post_present_wait(void) {}
bool ags_clipCopyRect(const SDL_Rect *src_bounds, const SDL_Rect *dst_bounds,
                      int *sx, int *sy, int *dx, int *dy, int *w, int *h) {
    (void)src_bounds; (void)dst_bounds; (void)sx; (void)sy; (void)dx; (void)dy;
    return *w > 0 && *h > 0;
}

static void dummy_redraw(void *arg) {
    int *saw_uploads = (int *)arg;
    *saw_uploads = g_update_texture_calls;
    g_redraw_calls++;
    sdl_RenderTexture(gfx_renderer, gfx_texture, NULL, NULL);
}

int main(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    enum { W = 32, H = 32 };
    view_w = W;
    view_h = H;
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, W * 2, H * 2, 32, SDL_PIXELFORMAT_XRGB8888);
    main_surface = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
    assert(target && main_surface);
    gfx_renderer = SDL_CreateSoftwareRenderer(target);
    assert(gfx_renderer && SDL_RenderSetLogicalSize(gfx_renderer, W, H) == 0);
    gfx_texture = SDL_CreateTexture(gfx_renderer, SDL_PIXELFORMAT_XRGB8888,
                                    SDL_TEXTUREACCESS_STREAMING, W, H);
    assert(gfx_texture);

    SDL_setenv("ALICEHUB_UPSCALER", "fsr", 1);
    SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "100", 1);
    gfx_invalidateStaging();

    SDL_Rect full = {0, 0, W, H};
    SDL_Rect patch = {4, 4, 8, 8};
    SDL_Point origin = {0, 0};
    SDL_Point p4 = {4, 4};

    // Frame 1: initializes staging_texture = gfx_texture (1 initial upload).
    SDL_FillRect(main_surface, NULL, 0x112233);
    gfx_updateArea(&full, &origin);
    gfx_updateScreen();
    assert(g_update_texture_calls == 1);

    // Frames 2..5: upscaler owns present -> ZERO SDL_UpdateTexture(gfx_texture) calls!
    for (int f = 0; f < 4; f++) {
        SDL_FillRect(main_surface, &patch, 0x445566 + f * 0x010101);
        gfx_updateArea(&patch, &p4);
        gfx_updateScreen();
    }
    assert(g_update_texture_calls == 1);

    // Setting a redraw handler (effect start) MUST flush deferred native_texture_dirty first!
    int uploads_at_redraw = 0;
    gfx_setRedrawHandler(dummy_redraw, &uploads_at_redraw);
    assert(g_update_texture_calls == 2);
    gfx_requestRedraw();
    gfx_updateScreen();
    assert(g_redraw_calls == 1 && uploads_at_redraw == 2);
    gfx_setRedrawHandler(NULL, NULL);

    // Next normal frame skips native upload again.
    SDL_FillRect(main_surface, &patch, 0x8899aa);
    gfx_updateArea(&patch, &p4);
    gfx_updateScreen();
    assert(g_update_texture_calls == 2);

    // Fallback to native (1x scale <= min_scale_pct=100) MUST flush deferred native_texture_dirty!
    assert(SDL_RenderSetLogicalSize(gfx_renderer, W * 2, H * 2) == 0);
    SDL_FillRect(main_surface, &patch, 0xaabbcc);
    gfx_updateArea(&patch, &p4);
    gfx_updateScreen();
    assert(g_update_texture_calls == 3);
    assert(SDL_RenderSetLogicalSize(gfx_renderer, W, H) == 0);

    // Reloading upscaler from fsr -> nearest (inactive) MUST flush deferred native_texture_dirty!
    SDL_FillRect(main_surface, &patch, 0xddeeff);
    gfx_updateArea(&patch, &p4);
    gfx_updateScreen();
    assert(g_update_texture_calls == 3);
    SDL_setenv("ALICEHUB_UPSCALER", "nearest", 1);
    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "0", 1);
    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "100", 1);
    gfx_requestUpscalerReload();
    gfx_updateScreen();
    assert(g_update_texture_calls == 4);

    // Verify rendered native texture has the latest 0xddeeff pixels (not stale!).
    Uint32 pixel = 0;
    SDL_Rect read_pt = {4 * 2 + 1, 4 * 2 + 1, 1, 1};
    assert(SDL_RenderReadPixels(gfx_renderer, &read_pt, SDL_PIXELFORMAT_XRGB8888, &pixel, 4) == 0);
    assert((pixel & 0x00ffffffu) == 0xddeeffu);

    gfx_resetDrawState();
    SDL_DestroyTexture(gfx_texture);
    SDL_DestroyRenderer(gfx_renderer);
    SDL_FreeSurface(main_surface);
    SDL_FreeSurface(target);
    SDL_Quit();
    return 0;
}
"""
        flags = self._sdl2_flags()
        x35_src = ROOT / "xsystem35/src"
        cmake = ROOT / "cmake"
        with tempfile.TemporaryDirectory() as directory:
            tmp = Path(directory)
            (tmp / "config.h").write_text(
                '#define PACKAGE "xsystem35"\n'
                '#define VERSION "2.0"\n'
                '#define XSYSTEM35_SDL_VERSION 2\n'
                '#define DEFAULT_GOTHIC_TTF "MTLc3m.ttf"\n'
                '#define DEFAULT_MINCHO_TTF "mincho.ttf"\n',
                encoding="utf-8",
            )
            harness_c = tmp / "gfx_draw_skip_test.c"
            exe = tmp / "gfx_draw_skip_test"
            harness_c.write_text(gfx_harness, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Wno-sign-compare",
                 "-Wno-unused-function", "-ffunction-sections", "-fdata-sections",
                 "-DALICEHUB_SDL_UPSCALER",
                 f"-I{tmp}", f"-I{x35_src}", f"-I{cmake}",
                 str(harness_c), str(cmake / "sdl_upscaler.c"),
                 *flags, "-Wl,--gc-sections", "-lm", "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], env={**os.environ, "SDL_VIDEODRIVER": "dummy"}, check=True)

            # Verify system3 CMakeLists.txt patched AGS::update_screen compiles as valid C++17
            m_ns = re.search(
                r'(namespace \{\nstd::vector<uint8_t> g_font_data;.*?\} // namespace)',
                sys3_cmake, re.S,
            )
            m_upd = re.search(
                r'(void AGS::update_screen\(\)\n\{\n\tif \(g_ags_backgrounded.*?g_ags_last_scanline = scanline_texture;)',
                sys3_cmake, re.S,
            )
            m_ren = re.search(
                r'(\tSDL_Texture \*display = sdl_upscaler_texture.*?SDL_RenderCopy\(g_renderer, display, &src, &dest\);)',
                sys3_cmake, re.S,
            )
            self.assertIsNotNone(m_ns)
            self.assertIsNotNone(m_upd)
            self.assertIsNotNone(m_ren)
            sys3_cpp = tmp / "sys3_ags_check.cpp"
            sys3_cpp.write_text(
                '#include <SDL.h>\n#include <vector>\n#include <cstdint>\n#include "sdl_upscaler.h"\n'
                'SDL_Window* g_window = nullptr;\nSDL_Renderer* g_renderer = nullptr;\n'
                'SDL_Texture* create_scanline_texture(SDL_Renderer*, int, int) { return nullptr; }\n'
                + m_ns.group(1) + '\n'
                'struct AGS {\n'
                '    int screen_width = 640, screen_height = 400, window_width = 640, window_height = 400;\n'
                '    int fade_level = 0, fade_color = 0, scroll = 0;\n'
                '    SDL_Rect dirty_rect = {};\n'
                '    SDL_Texture *sdlTexture = nullptr, *scanline_texture = nullptr;\n'
                '    SDL_Surface *hBmpScreen[3] = {};\n'
                '    void update_screen();\n'
                '};\n'
                + m_upd.group(1) + '\n'
                '\tSDL_Rect src = {0, 0, screen_width, screen_height};\n'
                '\tSDL_Rect dest = {0, 0, window_width, window_height};\n'
                + m_ren.group(1) + '\n}\n',
                encoding="utf-8",
            )
            sdl_cflags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True))
            subprocess.run(
                ["c++", "-std=c++17", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-function", f"-I{cmake}", *sdl_cflags, str(sys3_cpp)],
                check=True,
            )


if __name__ == "__main__":
    unittest.main()
