"""Tier 3 performance, SIMD/MT bit-exactness, row-hash skip, compat, and sanitizer tests for cmake/sdl_upscaler.{h,c}."""

import os
from pathlib import Path
import platform
import shlex
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
CMAKE_DIR = ROOT / "cmake"
IS_X86_64 = platform.machine().lower() in ("x86_64", "amd64")


def sdl2_flags():
    return shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "sdl2"], text=True
    ))


def sdl2_cflags():
    return shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "sdl2"], text=True
    ))


# Strict baseline-SSE2-only mock <emmintrin.h> for compile-checking AND functionally
# testing the x86_64 SSE2 code paths on non-x86_64 hosts (e.g., ARM64).
# Deliberately omits ALL SSSE3/SSE4.1/AVX2 intrinsics so accidental use fails compilation.
MOCK_SSE2_HEADER = r"""
#ifndef ALICEHUB_MOCK_EMMINTRIN_H
#define ALICEHUB_MOCK_EMMINTRIN_H

#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t b[16];
} __m128i;

#define _MM_SHUFFLE(z, y, x, w) (((z) << 6) | ((y) << 4) | ((x) << 2) | (w))

static inline __m128i _mm_setzero_si128(void) {
    __m128i r;
    memset(&r, 0, sizeof(r));
    return r;
}

static inline __m128i _mm_loadu_si128(const __m128i *p) {
    __m128i r;
    memcpy(&r, p, 16);
    return r;
}

static inline void _mm_storeu_si128(__m128i *p, __m128i a) {
    memcpy(p, &a, 16);
}

static inline __m128i _mm_loadl_epi64(const __m128i *p) {
    __m128i r = _mm_setzero_si128();
    memcpy(&r, p, 8);
    return r;
}

static inline void _mm_storel_epi64(__m128i *p, __m128i a) {
    memcpy(p, &a, 8);
}

static inline __m128i _mm_cvtsi32_si128(int a) {
    __m128i r = _mm_setzero_si128();
    memcpy(&r, &a, 4);
    return r;
}

static inline int _mm_cvtsi128_si32(__m128i a) {
    int r;
    memcpy(&r, &a, 4);
    return r;
}

static inline __m128i _mm_set1_epi8(char b) {
    __m128i r;
    memset(&r, (unsigned char)b, 16);
    return r;
}

static inline __m128i _mm_set1_epi16(short w) {
    __m128i r;
    int16_t v[8];
    for (int i = 0; i < 8; i++) v[i] = w;
    memcpy(&r, v, 16);
    return r;
}

static inline __m128i _mm_set1_epi32(int i) {
    __m128i r;
    int32_t v[4] = {i, i, i, i};
    memcpy(&r, v, 16);
    return r;
}

static inline __m128i _mm_set_epi16(short e7, short e6, short e5, short e4,
                                    short e3, short e2, short e1, short e0) {
    __m128i r;
    int16_t v[8] = {e0, e1, e2, e3, e4, e5, e6, e7};
    memcpy(&r, v, 16);
    return r;
}

static inline __m128i _mm_set_epi32(int e3, int e2, int e1, int e0) {
    __m128i r;
    int32_t v[4] = {e0, e1, e2, e3};
    memcpy(&r, v, 16);
    return r;
}

static inline __m128i _mm_unpacklo_epi8(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 8; i++) {
        r.b[2 * i] = a.b[i];
        r.b[2 * i + 1] = b.b[i];
    }
    return r;
}

static inline __m128i _mm_unpackhi_epi8(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 8; i++) {
        r.b[2 * i] = a.b[8 + i];
        r.b[2 * i + 1] = b.b[8 + i];
    }
    return r;
}

static inline __m128i _mm_unpacklo_epi16(__m128i a, __m128i b) {
    int16_t va[8], vb[8], vr[8];
    memcpy(va, &a, 16);
    memcpy(vb, &b, 16);
    for (int i = 0; i < 4; i++) {
        vr[2 * i] = va[i];
        vr[2 * i + 1] = vb[i];
    }
    __m128i r;
    memcpy(&r, vr, 16);
    return r;
}

static inline __m128i _mm_unpacklo_epi32(__m128i a, __m128i b) {
    int32_t va[4], vb[4], vr[4];
    memcpy(va, &a, 16);
    memcpy(vb, &b, 16);
    vr[0] = va[0]; vr[1] = vb[0]; vr[2] = va[1]; vr[3] = vb[1];
    __m128i r;
    memcpy(&r, vr, 16);
    return r;
}

static inline __m128i _mm_unpackhi_epi32(__m128i a, __m128i b) {
    int32_t va[4], vb[4], vr[4];
    memcpy(va, &a, 16);
    memcpy(vb, &b, 16);
    vr[0] = va[2]; vr[1] = vb[2]; vr[2] = va[3]; vr[3] = vb[3];
    __m128i r;
    memcpy(&r, vr, 16);
    return r;
}

static inline __m128i _mm_unpacklo_epi64(__m128i a, __m128i b) {
    __m128i r;
    memcpy(r.b, a.b, 8);
    memcpy(r.b + 8, b.b, 8);
    return r;
}

static inline __m128i _mm_unpackhi_epi64(__m128i a, __m128i b) {
    __m128i r;
    memcpy(r.b, a.b + 8, 8);
    memcpy(r.b + 8, b.b + 8, 8);
    return r;
}

static inline __m128i _mm_shuffle_epi32(__m128i a, int imm) {
    int32_t va[4], vr[4];
    memcpy(va, &a, 16);
    vr[0] = va[(imm >> 0) & 3];
    vr[1] = va[(imm >> 2) & 3];
    vr[2] = va[(imm >> 4) & 3];
    vr[3] = va[(imm >> 6) & 3];
    __m128i r;
    memcpy(&r, vr, 16);
    return r;
}

static inline __m128i _mm_add_epi16(__m128i a, __m128i b) {
    uint16_t va[8], vb[8], vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 8; i++) vr[i] = (uint16_t)(va[i] + vb[i]);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_sub_epi16(__m128i a, __m128i b) {
    uint16_t va[8], vb[8], vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 8; i++) vr[i] = (uint16_t)(va[i] - vb[i]);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_add_epi32(__m128i a, __m128i b) {
    uint32_t va[4], vb[4], vr[4];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 4; i++) vr[i] = va[i] + vb[i];
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_mullo_epi16(__m128i a, __m128i b) {
    int16_t va[8], vb[8]; uint16_t vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 8; i++) vr[i] = (uint16_t)((int32_t)va[i] * (int32_t)vb[i]);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_mulhi_epu16(__m128i a, __m128i b) {
    uint16_t va[8], vb[8], vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 8; i++) vr[i] = (uint16_t)(((uint32_t)va[i] * (uint32_t)vb[i]) >> 16);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_madd_epi16(__m128i a, __m128i b) {
    int16_t va[8], vb[8]; int32_t vr[4];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 4; i++)
        vr[i] = (int32_t)va[2 * i] * (int32_t)vb[2 * i] +
                (int32_t)va[2 * i + 1] * (int32_t)vb[2 * i + 1];
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_slli_epi16(__m128i a, int imm) {
    uint16_t va[8], vr[8];
    memcpy(va, &a, 16);
    for (int i = 0; i < 8; i++) vr[i] = imm >= 16 ? 0 : (uint16_t)(va[i] << imm);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_srli_epi16(__m128i a, int imm) {
    uint16_t va[8], vr[8];
    memcpy(va, &a, 16);
    for (int i = 0; i < 8; i++) vr[i] = imm >= 16 ? 0 : (uint16_t)(va[i] >> imm);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_srai_epi16(__m128i a, int imm) {
    int16_t va[8], vr[8];
    memcpy(va, &a, 16);
    int sh = imm > 15 ? 15 : imm;
    for (int i = 0; i < 8; i++) vr[i] = (int16_t)(va[i] >> sh);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_srli_epi32(__m128i a, int imm) {
    uint32_t va[4], vr[4];
    memcpy(va, &a, 16);
    for (int i = 0; i < 4; i++) vr[i] = imm >= 32 ? 0 : (va[i] >> imm);
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_srai_epi32(__m128i a, int imm) {
    int32_t va[4], vr[4];
    memcpy(va, &a, 16);
    int sh = imm > 31 ? 31 : imm;
    for (int i = 0; i < 4; i++) vr[i] = va[i] >> sh;
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_min_epu8(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = a.b[i] < b.b[i] ? a.b[i] : b.b[i];
    return r;
}

static inline __m128i _mm_max_epu8(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = a.b[i] > b.b[i] ? a.b[i] : b.b[i];
    return r;
}

static inline __m128i _mm_subs_epu8(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = a.b[i] > b.b[i] ? (uint8_t)(a.b[i] - b.b[i]) : 0;
    return r;
}

static inline __m128i _mm_cmpeq_epi8(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = (a.b[i] == b.b[i]) ? 0xffu : 0x00u;
    return r;
}

static inline int _mm_movemask_epi8(__m128i a) {
    int m = 0;
    for (int i = 0; i < 16; i++) {
        if (a.b[i] & 0x80u) m |= (1 << i);
    }
    return m;
}

static inline __m128i _mm_min_epi16(__m128i a, __m128i b) {
    int16_t va[8], vb[8], vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 8; i++) vr[i] = va[i] < vb[i] ? va[i] : vb[i];
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_max_epi16(__m128i a, __m128i b) {
    int16_t va[8], vb[8], vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 8; i++) vr[i] = va[i] > vb[i] ? va[i] : vb[i];
    __m128i r; memcpy(&r, vr, 16); return r;
}

static inline __m128i _mm_and_si128(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = (uint8_t)(a.b[i] & b.b[i]);
    return r;
}

static inline __m128i _mm_or_si128(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = (uint8_t)(a.b[i] | b.b[i]);
    return r;
}

static inline __m128i _mm_xor_si128(__m128i a, __m128i b) {
    __m128i r;
    for (int i = 0; i < 16; i++) r.b[i] = (uint8_t)(a.b[i] ^ b.b[i]);
    return r;
}

static inline __m128i _mm_packus_epi16(__m128i a, __m128i b) {
    int16_t va[8], vb[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    __m128i r;
    for (int i = 0; i < 8; i++) {
        int v0 = va[i] < 0 ? 0 : (va[i] > 255 ? 255 : va[i]);
        int v1 = vb[i] < 0 ? 0 : (vb[i] > 255 ? 255 : vb[i]);
        r.b[i] = (uint8_t)v0;
        r.b[8 + i] = (uint8_t)v1;
    }
    return r;
}

static inline __m128i _mm_packs_epi32(__m128i a, __m128i b) {
    int32_t va[4], vb[4];
    int16_t vr[8];
    memcpy(va, &a, 16); memcpy(vb, &b, 16);
    for (int i = 0; i < 4; i++) {
        int32_t v0 = va[i] < -32768 ? -32768 : (va[i] > 32767 ? 32767 : va[i]);
        int32_t v1 = vb[i] < -32768 ? -32768 : (vb[i] > 32767 ? 32767 : vb[i]);
        vr[i] = (int16_t)v0;
        vr[4 + i] = (int16_t)v1;
    }
    __m128i r; memcpy(&r, vr, 16); return r;
}

#endif
"""


# Strict SDL3 mock header matching real SDL3 API signatures (no SDL2 names leaked!).
MOCK_SDL3_HEADER = r"""
#ifndef MOCK_SDL3_SDL_H
#define MOCK_SDL3_SDL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define SDL_MAJOR_VERSION 3
#define SDL_LIL_ENDIAN 1234
#define SDL_BIG_ENDIAN 4321
#define SDL_BYTEORDER SDL_LIL_ENDIAN
#define SDLCALL

typedef uint8_t Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef int32_t Sint32;

typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Mutex SDL_Mutex;
typedef struct SDL_Condition SDL_Condition;
typedef struct SDL_Thread SDL_Thread;
typedef int (SDLCALL *SDL_ThreadFunction)(void *data);
typedef int SDL_SpinLock;

typedef struct { int value; } SDL_AtomicInt;

typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { float x, y, w, h; } SDL_FRect;
typedef struct { Uint8 r, g, b, a; } SDL_Color;
typedef struct { int ncolors; SDL_Color *colors; } SDL_Palette;

typedef enum {
    SDL_SCALEMODE_NEAREST = 0,
    SDL_SCALEMODE_LINEAR = 1
} SDL_ScaleMode;

typedef enum {
    SDL_TEXTUREACCESS_STREAMING = 1
} SDL_TextureAccess;

enum {
    SDL_PIXELFORMAT_XRGB8888 = 1,
    SDL_PIXELFORMAT_ARGB8888 = 2,
    SDL_PIXELFORMAT_INDEX8 = 3
};

typedef struct {
    Uint32 format;
    int w;
    int h;
    int pitch;
    void *pixels;
} SDL_Surface;

#define SDL_min(a, b) ((a) < (b) ? (a) : (b))
#define SDL_max(a, b) ((a) > (b) ? (a) : (b))
#define SDL_clamp(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))
#define SDL_zero(x) memset(&(x), 0, sizeof((x)))
#define SDL_malloc malloc
#define SDL_calloc calloc
#define SDL_free free
#define SDL_memcpy memcpy
#define SDL_memset memset
#define SDL_strcmp strcmp
#define SDL_getenv getenv

static inline bool SDL_RectEmpty(const SDL_Rect *r) { return !r || r->w <= 0 || r->h <= 0; }
void SDL_DestroySurface(SDL_Surface *s);
SDL_Surface *SDL_CreateSurface(int w, int h, Uint32 format);
SDL_Palette *SDL_GetSurfacePalette(SDL_Surface *s);
bool SDL_GetTextureSize(SDL_Texture *tex, float *w, float *h);
bool SDL_GetTextureScaleMode(SDL_Texture *tex, SDL_ScaleMode *mode);
bool SDL_SetTextureScaleMode(SDL_Texture *tex, SDL_ScaleMode mode);
void SDL_DestroyTexture(SDL_Texture *tex);
SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, Uint32 fmt, int access, int w, int h);
bool SDL_GetRectUnion(const SDL_Rect *a, const SDL_Rect *b, SDL_Rect *out);
bool SDL_BlitSurface(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr);
bool SDL_LockTexture(SDL_Texture *tex, const SDL_Rect *rect, void **pixels, int *pitch);
void SDL_UnlockTexture(SDL_Texture *tex);
bool SDL_GetRenderLogicalPresentationRect(SDL_Renderer *r, SDL_FRect *rect);
bool SDL_GetCurrentRenderOutputSize(SDL_Renderer *r, int *w, int *h);

SDL_Mutex *SDL_CreateMutex(void);
void SDL_DestroyMutex(SDL_Mutex *m);
void SDL_LockMutex(SDL_Mutex *m);
void SDL_UnlockMutex(SDL_Mutex *m);
SDL_Condition *SDL_CreateCondition(void);
void SDL_DestroyCondition(SDL_Condition *c);
void SDL_WaitCondition(SDL_Condition *c, SDL_Mutex *m);
void SDL_SignalCondition(SDL_Condition *c);
void SDL_BroadcastCondition(SDL_Condition *c);
int SDL_GetAtomicInt(SDL_AtomicInt *a);
int SDL_SetAtomicInt(SDL_AtomicInt *a, int v);
int SDL_AddAtomicInt(SDL_AtomicInt *a, int v);
void SDL_LockSpinlock(SDL_SpinLock *l);
void SDL_UnlockSpinlock(SDL_SpinLock *l);
int SDL_GetNumLogicalCPUCores(void);
SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn, const char *name, void *data);
void SDL_WaitThread(SDL_Thread *t, int *status);

#endif
"""


PARITY_AND_ACCURACY_HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_upscaler.h"

// Dump raw output pixels to file for cross-build bit-exact comparison (SIMD 4T vs 1T vs Scalar vs SSE2),
// AND verify accuracy vs exact upstream/main reference implementation.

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

static int ref_yuv_dist(Uint32 a, Uint32 b) {
    int dr = abs((int)ref_ch(a, 16) - (int)ref_ch(b, 16));
    int dg = abs((int)ref_ch(a, 8) - (int)ref_ch(b, 8));
    int db = abs((int)ref_ch(a, 0) - (int)ref_ch(b, 0));
    int dy = (306 * dr + 601 * dg + 117 * db) >> 10;
    int du = abs(((int)ref_ch(a, 0) - (int)ref_ch(a, 8)) - ((int)ref_ch(b, 0) - (int)ref_ch(b, 8)));
    int dv = abs(((int)ref_ch(a, 16) - (int)ref_ch(a, 8)) - ((int)ref_ch(b, 16) - (int)ref_ch(b, 8)));
    return 4 * dy + (du >> 1) + (dv >> 1);
}

static void ref_upscale(const SdlUpscaler *st, const char *mode_name,
                        const Uint32 *src, int w, int h, Uint32 *dst) {
    int ow = w * 2;
    if (!strcmp(mode_name, "lanczos") || !strcmp(mode_name, "catmull_rom")) {
        int cat = !strcmp(mode_name, "catmull_rom");
        int16_t *hz = (int16_t *)malloc((size_t)w * 2 * (size_t)h * 3 * sizeof(int16_t));
        assert(hz);
        for (int y = 0; y < h; y++) {
            const Uint32 *row = src + (size_t)y * w;
            for (int x = 0; x < w; x++) {
                Uint32 a = row[ref_max(0, x - 2)], b = row[ref_max(0, x - 1)];
                Uint32 c = row[x], d = row[ref_min(w - 1, x + 1)], e = row[ref_min(w - 1, x + 2)];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int ca = ref_ch(a, sh), cb = ref_ch(b, sh), cc = ref_ch(c, sh), cd = ref_ch(d, sh), ce = ref_ch(e, sh);
                    int l = cat ? ref_catmull(cd, cc, cb, ca) : ref_lanczos(cd, cc, cb, ca);
                    int r = cat ? ref_catmull(cb, cc, cd, ce) : ref_lanczos(cb, cc, cd, ce);
                    hz[((size_t)y * ow + x * 2) * 3 + i] = (int16_t)((l + 8) >> 4);
                    hz[((size_t)y * ow + x * 2 + 1) * 3 + i] = (int16_t)((r + 8) >> 4);
                }
            }
        }
        int sharp_scale = cat ? 40 : 45;
        for (int y = 0; y < h; y++) {
            int y0 = ref_max(0, y - 2), y1 = ref_max(0, y - 1), y3 = ref_min(h - 1, y + 1), y4 = ref_min(h - 1, y + 2);
            const Uint32 *sc = src + (size_t)y * w, *sp = src + (size_t)y1 * w, *sn = src + (size_t)y3 * w;
            for (int x = 0; x < ow; x++) {
                int sx = x >> 1;
                int nx = ref_clamp(sx + ((x & 1) ? 1 : -1), 0, w - 1);
                int uc[3], dc[3];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int va = hz[((size_t)y0 * ow + x) * 3 + i];
                    int vb = hz[((size_t)y1 * ow + x) * 3 + i];
                    int vc = hz[((size_t)y * ow + x) * 3 + i];
                    int vd = hz[((size_t)y3 * ow + x) * 3 + i];
                    int ve = hz[((size_t)y4 * ow + x) * 3 + i];
                    int up = ((cat ? ref_catmull(vd, vc, vb, va) : ref_lanczos(vd, vc, vb, va)) + 32768) >> 16;
                    int dn = ((cat ? ref_catmull(vb, vc, vd, ve) : ref_lanczos(vb, vc, vd, ve)) + 32768) >> 16;
                    if (st->anti_ring || st->strength > 0 || st->softness > 0) {
                        int c0 = ref_ch(sc[sx], sh), cx = ref_ch(sc[nx], sh);
                        int pu = ref_ch(sp[sx], sh), pux = ref_ch(sp[nx], sh);
                        int pd = ref_ch(sn[sx], sh), pdx = ref_ch(sn[nx], sh);
                        if (st->strength > 0) {
                            int au = (c0 + cx + pu + pux + 2) >> 2;
                            int ad = (c0 + cx + pd + pdx + 2) >> 2;
                            up += (st->strength * sharp_scale * (up - au)) / 10000;
                            dn += (st->strength * sharp_scale * (dn - ad)) / 10000;
                        }
                        if (st->anti_ring) {
                            up = ref_clamp(up, ref_min(ref_min(c0, cx), ref_min(pu, pux)), ref_max(ref_max(c0, cx), ref_max(pu, pux)));
                            dn = ref_clamp(dn, ref_min(ref_min(c0, cx), ref_min(pd, pdx)), ref_max(ref_max(c0, cx), ref_max(pd, pdx)));
                        }
                        if (st->softness > 0) {
                            up = ref_blend_soft(up, (ref_interp(c0, cx, pu, pux) + 8) >> 4, st->softness);
                            dn = ref_blend_soft(dn, (ref_interp(c0, cx, pd, pdx) + 8) >> 4, st->softness);
                        }
                    }
                    uc[i] = up; dc[i] = dn;
                }
                dst[(size_t)(y * 2) * ow + x] = ref_apply_tone(st, uc[2], uc[1], uc[0]);
                dst[(size_t)(y * 2 + 1) * ow + x] = ref_apply_tone(st, dc[2], dc[1], dc[0]);
            }
        }
        free(hz);
    } else if (!strcmp(mode_name, "anime4k")) {
        Uint8 *hl = (Uint8 *)malloc((size_t)w * h * 8);
        assert(hl);
        Uint8 *hb = hl + (size_t)w * h, *hlo = hb + (size_t)w * h, *hhi = hlo + (size_t)w * h;
        Uint8 *sl = hhi + (size_t)w * h, *sb = sl + (size_t)w * h, *slo = sb + (size_t)w * h, *shi = slo + (size_t)w * h;
        for (int y = 0; y < h; y++) {
            const Uint32 *row = src + (size_t)y * w;
            for (int x = 0; x < w; x++) {
                int a = ref_luma(row[ref_max(0, x - 2)]), b = ref_luma(row[ref_max(0, x - 1)]);
                int c = ref_luma(row[x]), d = ref_luma(row[ref_min(w - 1, x + 1)]), e = ref_luma(row[ref_min(w - 1, x + 2)]);
                size_t idx = (size_t)y * w + x;
                hl[idx] = (Uint8)c; hb[idx] = (Uint8)ref_gauss(a, b, c, d, e);
                hlo[idx] = (Uint8)ref_min(b, ref_min(c, d)); hhi[idx] = (Uint8)ref_max(b, ref_max(c, d));
            }
        }
        for (int y = 0; y < h; y++) {
            int y0 = ref_max(0, y - 2), y1 = ref_max(0, y - 1), y3 = ref_min(h - 1, y + 1), y4 = ref_min(h - 1, y + 2);
            for (int x = 0; x < w; x++) {
                size_t idx = (size_t)y * w + x;
                sl[idx] = hl[idx];
                sb[idx] = (Uint8)ref_gauss(hb[(size_t)y0 * w + x], hb[(size_t)y1 * w + x], hb[idx], hb[(size_t)y3 * w + x], hb[(size_t)y4 * w + x]);
                slo[idx] = (Uint8)ref_min(hlo[(size_t)y1 * w + x], ref_min(hlo[idx], hlo[(size_t)y3 * w + x]));
                shi[idx] = (Uint8)ref_max(hhi[(size_t)y1 * w + x], ref_max(hhi[idx], hhi[(size_t)y3 * w + x]));
            }
        }
        int thr16 = (st->edge_threshold * 816) / 100;
        for (int dy = 0; dy < h * 2; dy++) {
            int y = dy / 2, ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
            for (int dx = 0; dx < w * 2; dx++) {
                int x = dx / 2, nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
                size_t i0 = (size_t)y * w + x, i1 = (size_t)y * w + nx, i2 = (size_t)ny * w + x, i3 = (size_t)ny * w + nx;
                int val = ref_interp(sl[i0], sl[i1], sl[i2], sl[i3]);
                int blur = ref_interp(sb[i0], sb[i1], sb[i2], sb[i3]);
                int low = ref_interp(slo[i0], slo[i1], slo[i2], slo[i3]);
                int high = ref_interp(shi[i0], shi[i1], shi[i2], shi[i3]);
                int span = high - low, gate = 1024;
                if (thr16 > 0) {
                    int lg = (thr16 * 35) / 100, hg = thr16 + 163;
                    if (span <= lg) gate = 0;
                    else if (span < hg) gate = ((span - lg) * 1024) / (hg - lg);
                }
                int enh = val + ((((st->strength * (val - blur)) / 100) * gate) >> 10);
                if (st->deblur > 0) {
                    int le = ref_max(122, thr16), he = ref_max(653, thr16 + 490);
                    if (span > le) {
                        int ew = span >= he ? 1024 : ((span - le) * 1024) / (he - le);
                        int mid = (low + high) >> 1;
                        int tgt = enh < mid ? low : high;
                        int bw = (st->deblur * 45 * ew) / 10000;
                        enh += ((tgt - enh) * bw) >> 10;
                    }
                }
                int fv = st->anti_ring ? ref_clamp(enh, low, high) : ref_clamp(enh, 0, 255 * 16);
                int det = fv - val;
                int rgb[3];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int b16 = ref_interp(ref_ch(src[i0], sh), ref_ch(src[i1], sh), ref_ch(src[i2], sh), ref_ch(src[i3], sh));
                    int e8 = ref_clamp((b16 + det + 8) >> 4, 0, 255);
                    rgb[i] = ref_blend_soft(e8, (b16 + 8) >> 4, st->softness);
                }
                dst[(size_t)dy * ow + dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
            }
        }
        free(hl);
    } else if (!strcmp(mode_name, "fsr")) {
        float boost_base = (float)st->strength / 100.0f * 0.55f;
        if (boost_base < 0.0f) boost_base = 0.0f;
        if (boost_base > 1.2f) boost_base = 1.2f;
        int thr = (st->edge_threshold * 64) / 100;
        for (int dy = 0; dy < h * 2; dy++) {
            int y = dy / 2, ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
            for (int dx = 0; dx < w * 2; dx++) {
                int x = dx / 2, nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
                Uint32 c0 = src[(size_t)y * w + x], cx = src[(size_t)y * w + nx];
                Uint32 cy = src[(size_t)ny * w + x], cd = src[(size_t)ny * w + nx];
                int dir_diff = abs(ref_luma(cx) - ref_luma(cy)) - abs(ref_luma(c0) - ref_luma(cd));
                int w0 = 9, wx = 3, wy = 3, wd = 1;
                if (dir_diff > 10) { w0 = 10; wd = 3; wx = 2; wy = 1; }
                else if (dir_diff < -10) { w0 = 7; wx = 4; wy = 4; wd = 1; }
                int rgb[3];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int v0 = ref_ch(c0, sh), vx = ref_ch(cx, sh), vy = ref_ch(cy, sh), vd = ref_ch(cd, sh);
                    int bi = (ref_interp(v0, vx, vy, vd) + 8) >> 4;
                    int val = (w0 * v0 + wx * vx + wy * vy + wd * vd + 8) >> 4;
                    int mn = ref_min(ref_min(v0, vx), ref_min(vy, vd));
                    int mx = ref_max(ref_max(v0, vx), ref_max(vy, vd));
                    int span = mx - mn;
                    if (st->strength > 0 && span > thr) {
                        int avg = (v0 + vx + vy + vd + 2) >> 2;
                        float gate = thr > 0 ? fminf(1.0f, fmaxf(0.0f, (float)(span - thr) / 24.0f)) : 1.0f;
                        int denom = mx > 0 ? mx : 1;
                        float ratio = (float)ref_min(mn, 255 - mx) / (float)denom;
                        float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
                        val = (int)((float)val + (float)(val - avg) * amp * boost_base * gate + 0.5f);
                        if (st->anti_ring) val = ref_clamp(val, mn, mx);
                    }
                    rgb[i] = ref_blend_soft(val, bi, st->softness);
                }
                dst[(size_t)dy * ow + dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
            }
        }
    } else if (!strcmp(mode_name, "cas")) {
        float peak_max = -0.20f * fminf(1.0f, fmaxf(0.0f, st->strength / 200.0f));
        int thr = (st->edge_threshold * 64) / 100;
        for (int dy = 0; dy < h * 2; dy++) {
            int y = dy / 2, ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
            int py = ref_max(0, y - 1), qy = ref_min(h - 1, y + 1);
            for (int dx = 0; dx < w * 2; dx++) {
                int x = dx / 2, nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
                int lx = ref_max(0, x - 1), rx = ref_min(w - 1, x + 1);
                int rgb[3];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int base = (ref_interp(ref_ch(src[(size_t)y * w + x], sh), ref_ch(src[(size_t)y * w + nx], sh),
                        ref_ch(src[(size_t)ny * w + x], sh), ref_ch(src[(size_t)ny * w + nx], sh)) + 8) >> 4;
                    int n = ref_ch(src[(size_t)py * w + x], sh), s = ref_ch(src[(size_t)qy * w + x], sh);
                    int we = ref_ch(src[(size_t)y * w + lx], sh), ea = ref_ch(src[(size_t)y * w + rx], sh);
                    int mn = ref_min(base, ref_min(ref_min(n, s), ref_min(we, ea)));
                    int mx = ref_max(base, ref_max(ref_max(n, s), ref_max(we, ea)));
                    float gate = thr > 0 ? fminf(1.0f, fmaxf(0.0f, (float)((mx - mn) - thr) / 24.0f)) : 1.0f;
                    int denom = mx > 0 ? mx : 1;
                    float ratio = (float)ref_min(mn, 255 - mx) / (float)denom;
                    float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
                    float weight = amp * peak_max * gate;
                    float sh_v = ((float)base + (float)(n + s + we + ea) * weight) / (1.0f + 4.0f * weight);
                    int oc = ref_clamp((int)(sh_v + 0.5f), 0, 255);
                    rgb[i] = ref_blend_soft(oc, base, st->softness);
                }
                dst[(size_t)dy * ow + dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
            }
        }
    } else if (!strcmp(mode_name, "xbrz")) {
        int tol = 50 + ((100 - st->edge_threshold) * 260) / 100;
        int str = ref_clamp(st->strength, 0, 150);
        for (int dy = 0; dy < h * 2; dy++) {
            int y = dy / 2, vy = dy % 2 ? ref_min(h - 1, y + 1) : ref_max(0, y - 1);
            for (int dx = 0; dx < w * 2; dx++) {
                int x = dx / 2, hx = dx % 2 ? ref_min(w - 1, x + 1) : ref_max(0, x - 1);
                Uint32 mc = src[(size_t)y * w + x], hn = src[(size_t)y * w + hx];
                Uint32 vn = src[(size_t)vy * w + x], dg = src[(size_t)vy * w + hx];
                int d_hv = ref_yuv_dist(hn, vn), d_ch = ref_yuv_dist(mc, hn), d_cv = ref_yuv_dist(mc, vn);
                int min_c = ref_min(d_ch, d_cv), blend = 0;
                if (min_c > d_hv && d_hv < tol) {
                    int ratio = ((min_c - d_hv) * 100) / ref_max(tol, 16);
                    if (ratio > 100) ratio = 100;
                    blend = (ratio * str) / 150;
                    if (blend > 90) blend = 90;
                }
                int rgb[3];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int c = ref_ch(mc, sh), edge = (ref_ch(hn, sh) + ref_ch(vn, sh) + 1) >> 1;
                    int val = c + ((edge - c) * blend) / 100;
                    if (st->softness > 0) {
                        int bi = (ref_interp(c, ref_ch(hn, sh), ref_ch(vn, sh), ref_ch(dg, sh)) + 8) >> 4;
                        val += ((bi - val) * st->softness * 35) / 10000;
                    }
                    rgb[i] = val;
                }
                dst[(size_t)dy * ow + dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
            }
        }
    } else if (!strcmp(mode_name, "sharp_bilinear")) {
        int blend_bi = 12 + (st->softness * 88) / 100;
        for (int dy = 0; dy < h * 2; dy++) {
            int y = dy / 2, ny = ref_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
            for (int dx = 0; dx < w * 2; dx++) {
                int x = dx / 2, nx = ref_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
                int rgb[3];
                for (int i = 0; i < 3; i++) {
                    int sh = i * 8;
                    int c = ref_ch(src[(size_t)y * w + x], sh);
                    int bi = (ref_interp(c, ref_ch(src[(size_t)y * w + nx], sh),
                        ref_ch(src[(size_t)ny * w + x], sh), ref_ch(src[(size_t)ny * w + nx], sh)) + 8) >> 4;
                    rgb[i] = c + ((bi - c) * blend_bi) / 100;
                }
                dst[(size_t)dy * ow + dx] = ref_apply_tone(st, rgb[2], rgb[1], rgb[0]);
            }
        }
    } else if (!strcmp(mode_name, "nearest")) {
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                Uint32 p = src[(size_t)y * w + x];
                Uint32 t = ref_apply_tone(st, ref_ch(p, 16), ref_ch(p, 8), ref_ch(p, 0));
                dst[(size_t)(y * 2) * ow + x * 2] = t;
                dst[(size_t)(y * 2) * ow + x * 2 + 1] = t;
                dst[(size_t)(y * 2 + 1) * ow + x * 2] = t;
                dst[(size_t)(y * 2 + 1) * ow + x * 2 + 1] = t;
            }
        }
    }
}

static void fill_scene(SDL_Surface *surf, uint32_t seed) {
    uint32_t s = seed;
    for (int y = 0; y < surf->h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + (size_t)y * surf->pitch);
        for (int x = 0; x < surf->w; x++) {
            // Mix flat anime cel regions, diagonal edges, text-like high contrast, and noisy gradients.
            if (y < surf->h / 4 && x < surf->w / 3) {
                row[x] = 0xff305898u;
            } else if (y < surf->h / 2) {
                int diag = (x * 3 + y * 5) & 63;
                if (diag < 6) row[x] = 0xff141820u;
                else if (diag < 28) row[x] = 0xffe8c8a0u;
                else row[x] = 0xff6088d0u;
            } else if (y < (surf->h * 3) / 4) {
                int r = (x * 255) / (surf->w > 1 ? surf->w - 1 : 1);
                int g = (y * 255) / (surf->h > 1 ? surf->h - 1 : 1);
                int b = ((x ^ y) * 3) & 255;
                row[x] = 0xff000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
            } else {
                s = s * 1664525u + 1013904223u;
                row[x] = 0xff000000u | (s >> 8);
            }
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

static uint64_t hash_buf(const Uint32 *buf, size_t n) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < n; i++) {
        h ^= (uint64_t)(buf[i] & 0x00ffffffu);
        h *= 0x100000001b3ULL;
    }
    return h;
}

int main(int argc, char **argv) {
    const char *dump_path = argc > 1 ? argv[1] : NULL;
    FILE *dump = dump_path ? fopen(dump_path, "wb") : NULL;
    assert(!dump_path || dump);
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);

    typedef struct { int w, h; } Size;
    const Size sizes[] = {{640, 400}, {800, 600}, {333, 217}, {193, 131}};
    const char *modes[] = {"anime4k", "fsr", "cas", "lanczos", "catmull_rom", "xbrz", "sharp_bilinear", "nearest"};

    for (unsigned si = 0; si < sizeof(sizes) / sizeof(sizes[0]); si++) {
        int W = sizes[si].w, H = sizes[si].h, OW = W * 2, OH = H * 2;
        SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, OW, OH, 32, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *argb = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ARGB8888);
        SDL_Surface *indexed = SDL_CreateRGBSurfaceWithFormat(0, W, H, 8, SDL_PIXELFORMAT_INDEX8);
        assert(target && source && argb && indexed);
        fill_scene(source, 0x12345678u + si * 997u);
        for (int y = 0; y < H; y++) {
            memcpy((Uint8 *)argb->pixels + (size_t)y * argb->pitch,
                   (const Uint8 *)source->pixels + (size_t)y * source->pitch, (size_t)W * 4);
        }
        SDL_Color pal[256];
        for (int i = 0; i < 256; i++) {
            pal[i].r = (Uint8)((i * 37 + 13) & 255);
            pal[i].g = (Uint8)((i * 73 + 41) & 255);
            pal[i].b = (Uint8)((i * 113 + 7) & 255);
            pal[i].a = 255;
        }
        assert(SDL_SetPaletteColors(indexed->format->palette, pal, 0, 256) == 0);
        for (int y = 0; y < H; y++) {
            Uint8 *r = (Uint8 *)indexed->pixels + (size_t)y * indexed->pitch;
            for (int x = 0; x < W; x++) r[x] = (Uint8)((x * 3 + y * 5 + (x ^ y)) & 255);
        }

        SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
        assert(renderer && SDL_RenderSetLogicalSize(renderer, W, H) == 0);
        SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                                SDL_TEXTUREACCESS_STREAMING, W, H);
        assert(native);
        SdlUpscaler filter = {0};
        Uint32 *got = (Uint32 *)malloc((size_t)OW * OH * sizeof(Uint32));
        Uint32 *ref = (Uint32 *)malloc((size_t)OW * OH * sizeof(Uint32));
        assert(got && ref);

        for (unsigned mi = 0; mi < sizeof(modes) / sizeof(modes[0]); mi++) {
            // Test default knobs (cfg=0), extreme filter knobs with gamma=100/vib=0 (cfg=1, strict 0-LSB on integer modes),
            // and extreme tone knobs (cfg=2, vibrance + gamma) on first & odd sizes.
            int max_cfg = (si == 0 || si == 2) ? 3 : 1;
            for (int cfg = 0; cfg < max_cfg; cfg++) {
                clear_env();
                SDL_setenv("ALICEHUB_UPSCALER", modes[mi], 1);
                if (!strcmp(modes[mi], "nearest")) {
                    // Nearest only activates CPU path when gamma != 100 or vibrance != 0.
                    if (cfg == 0) {
                        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "115", 1);
                    } else if (cfg == 1) {
                        SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "-30", 1);
                    } else {
                        SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "35", 1);
                        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "115", 1);
                    }
                } else if (cfg == 1) {
                    SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "175", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "70", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", "25", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "40", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "0", 1);
                } else if (cfg == 2) {
                    SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "150", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "60", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "35", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "-30", 1);
                    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "115", 1);
                }
                sdl_upscaler_reset(&filter, native);
                assert(sdl_upscaler_is_active(&filter));
                SDL_Texture *tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
                assert(tex && tex != native);
                assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
                assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, got, OW * 4) == 0);

                // Verify accuracy against exact upstream/main reference on smaller/odd sizes (and 640x400).
                if (si == 0 || si == 2 || si == 3) {
                    // Copy source tightly packed for ref_upscale
                    Uint32 *src_tight = (Uint32 *)malloc((size_t)W * H * 4);
                    for (int y = 0; y < H; y++)
                        memcpy(src_tight + (size_t)y * W, (const Uint8 *)source->pixels + (size_t)y * source->pitch, (size_t)W * 4);
                    ref_upscale(&filter, modes[mi], src_tight, W, H, ref);
                    free(src_tight);

                    int max_diff = 0;
                    for (size_t i = 0; i < (size_t)OW * OH; i++) {
                        int dr = abs((int)ref_ch(got[i], 16) - (int)ref_ch(ref[i], 16));
                        int dg = abs((int)ref_ch(got[i], 8) - (int)ref_ch(ref[i], 8));
                        int db = abs((int)ref_ch(got[i], 0) - (int)ref_ch(ref[i], 0));
                        int dm = ref_max(dr, ref_max(dg, db));
                        if (dm > max_diff) max_diff = dm;
                    }
                    // Exact integer modes have 0 LSB diff; Q14 LUT modes (fsr/cas/vibrance) have <= 1 LSB diff per Q14 stage
                    // (or amplified by gamma_lut max step=2 when gamma > 100, so stacked fsr/cas + vibrance + gamma=115 <= 3 LSB).
                    int q14_filter = (!strcmp(modes[mi], "fsr") || !strcmp(modes[mi], "cas")) ? 1 : 0;
                    int q14_vib = (filter.vibrance != 0) ? 1 : 0;
                    int allowed = q14_filter + q14_vib;
                    if (allowed > 0 && filter.gamma_pct > 100)
                        allowed *= 2;
                    if (max_diff > allowed) {
                        fprintf(stderr, "ACCURACY FAIL size=%dx%d mode=%s cfg=%d max_diff=%d allowed=%d\n",
                                W, H, modes[mi], cfg, max_diff, allowed);
                        return 2;
                    }
                }

                uint64_t h_full = hash_buf(got, (size_t)OW * OH);
                if (dump) {
                    fwrite(&h_full, sizeof(h_full), 1, dump);
                    fwrite(got, sizeof(Uint32), (size_t)OW * OH, dump);
                }

                // Also test partial dirty rect parity + ARGB8888 direct path + INDEX8 path on 193x131
                if (si == 3 && cfg == 0) {
                    // Partial dirty rect update must match fresh full rebuild to 0 LSB.
                    SDL_Rect patch = {37, 41, 53, 39};
                    SDL_FillRect(source, &patch, 0xffd04070u);
                    sdl_upscaler_dirty(&filter, &patch);
                    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
                    assert(tex && tex != native && SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
                    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, got, OW * 4) == 0);

                    sdl_upscaler_reset(&filter, native);
                    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
                    assert(tex && tex != native && SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
                    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, ref, OW * 4) == 0);
                    assert(memcmp(got, ref, (size_t)OW * OH * 4) == 0);
                    // Restore source
                    fill_scene(source, 0x12345678u + si * 997u);

                    // ARGB8888 direct path: filter.converted MUST be NULL!
                    sdl_upscaler_reset(&filter, native);
                    tex = sdl_upscaler_texture(&filter, renderer, native, argb, NULL);
                    assert(tex && tex != native && filter.converted == NULL);
                    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
                    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, got, OW * 4) == 0);
                    if (dump) {
                        uint64_t h_argb = hash_buf(got, (size_t)OW * OH);
                        fwrite(&h_argb, sizeof(h_argb), 1, dump);
                    }

                    // INDEX8 fast converter path
                    sdl_upscaler_reset(&filter, native);
                    tex = sdl_upscaler_texture(&filter, renderer, native, indexed, NULL);
                    assert(tex && tex != native && filter.converted != NULL);
                    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
                    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, got, OW * 4) == 0);
                    if (dump) {
                        uint64_t h_idx = hash_buf(got, (size_t)OW * OH);
                        fwrite(&h_idx, sizeof(h_idx), 1, dump);
                    }
                }
            }
        }

        sdl_upscaler_reset(&filter, NULL);
        assert(filter.pool == NULL);
        free(got);
        free(ref);
        SDL_DestroyTexture(native);
        SDL_DestroyRenderer(renderer);
        SDL_FreeSurface(indexed);
        SDL_FreeSurface(argb);
        SDL_FreeSurface(source);
        SDL_FreeSurface(target);
    }

    if (dump) fclose(dump);
    SDL_Quit();
    return 0;
}
"""


ROW_HASH_AND_LIFECYCLE_HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_upscaler.h"

// Link with -Wl,--wrap=SDL_LockTexture to count exact lock calls & locked rects!
extern int __real_SDL_LockTexture(SDL_Texture *texture, const SDL_Rect *rect, void **pixels, int *pitch);
static int g_lock_count = 0;
static SDL_Rect g_last_lock_rect = {0, 0, 0, 0};

int __wrap_SDL_LockTexture(SDL_Texture *texture, const SDL_Rect *rect, void **pixels, int *pitch) {
    g_lock_count++;
    if (rect) g_last_lock_rect = *rect;
    else g_last_lock_rect = (SDL_Rect){-1, -1, -1, -1};
    return __real_SDL_LockTexture(texture, rect, pixels, pitch);
}

static void fill_pattern(SDL_Surface *surf, uint32_t seed) {
    uint32_t s = seed;
    for (int y = 0; y < surf->h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + (size_t)y * surf->pitch);
        for (int x = 0; x < surf->w; x++) {
            s = s * 1664525u + 1013904223u;
            row[x] = 0xff000000u | (s >> 8);
        }
    }
}

int main(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    const int W = 800, H = 600, OW = W * 2, OH = H * 2;
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, OW, OH, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *indexed = SDL_CreateRGBSurfaceWithFormat(0, W, H, 8, SDL_PIXELFORMAT_INDEX8);
    assert(target && source && indexed);
    fill_pattern(source, 0xabcdef01u);

    SDL_Color pal1[256], pal2[256];
    for (int i = 0; i < 256; i++) {
        pal1[i] = (SDL_Color){(Uint8)i, (Uint8)(255 - i), (Uint8)((i * 3) & 255), 255};
        pal2[i] = (SDL_Color){(Uint8)(255 - i), (Uint8)i, (Uint8)((i * 7 + 50) & 255), 255};
    }
    assert(SDL_SetPaletteColors(indexed->format->palette, pal1, 0, 256) == 0);
    for (int y = 0; y < H; y++) {
        Uint8 *r = (Uint8 *)indexed->pixels + (size_t)y * indexed->pitch;
        for (int x = 0; x < W; x++) r[x] = (Uint8)((x + y) & 255);
    }

    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    assert(renderer && SDL_RenderSetLogicalSize(renderer, W, H) == 0);
    SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                            SDL_TEXTUREACCESS_STREAMING, W, H);
    assert(native);
    Uint32 *frame_a = (Uint32 *)malloc((size_t)OW * OH * 4);
    Uint32 *frame_b = (Uint32 *)malloc((size_t)OW * OH * 4);
    assert(frame_a && frame_b);

    SDL_setenv("ALICEHUB_UPSCALER_THREADS", "4", 1);
    SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "100", 1);
    SDL_setenv("ALICEHUB_UPSCALER", "anime4k", 1);

    SdlUpscaler filter = {0};
    sdl_upscaler_reset(&filter, native);
    assert(filter.pool == NULL); // Lazy creation: NOT created yet!

    // 1. First frame: renders full frame, creates worker pool, populates row hashes.
    g_lock_count = 0;
    SDL_Texture *tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(tex && tex != native);
    assert(g_lock_count == 1);
    assert(filter.pool != NULL);
    assert(filter.output_valid == true);
    void *saved_pool = filter.pool;

    // 2. Unchanged full-frame dirty: MUST skip SDL_LockTexture completely!
    SDL_Rect full = {0, 0, W, H};
    sdl_upscaler_dirty(&filter, &full);
    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(tex && tex != native);
    assert(g_lock_count == 1); // ZERO new locks!

    // 3. Single-row change in middle of full-dirty frame: MUST tighten lock rect!
    Uint32 *mid_row = (Uint32 *)((Uint8 *)source->pixels + (size_t)300 * source->pitch);
    mid_row[400] ^= 0x00ffffffu;
    sdl_upscaler_dirty(&filter, &full);
    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(tex && tex != native);
    assert(g_lock_count == 2);
    // Anime4K radius = 3 -> rows 297..303 (7 source rows = 14 output rows at y=594)
    assert(g_last_lock_rect.y == 297 * 2 && g_last_lock_rect.h == 7 * 2);
    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, frame_a, OW * 4) == 0);

    // Verify tightened-band result is 100% bit-exact against a fresh full-frame upscale!
    sdl_upscaler_reset(&filter, native);
    assert(filter.pool == saved_pool); // Pool preserved across active reset!
    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(tex && SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, frame_b, OW * 4) == 0);
    assert(memcmp(frame_a, frame_b, (size_t)OW * OH * 4) == 0);

    // 4. Partial-width dirty patch invalidates row_hash_valid for those rows:
    //    reverting the patch and sending full-dirty MUST NOT falsely skip!
    SDL_Rect partial = {100, 200, 60, 40};
    Uint32 *backup = (Uint32 *)malloc(60 * 40 * 4);
    assert(backup);
    for (int y = 0; y < 40; y++) {
        const Uint32 *r = (const Uint32 *)((const Uint8 *)source->pixels + (size_t)(200 + y) * source->pitch) + 100;
        memcpy(backup + (size_t)y * 60, r, 60 * 4);
    }
    SDL_FillRect(source, &partial, 0xff11ee22u);
    sdl_upscaler_dirty(&filter, &partial);
    int locks_before = g_lock_count;
    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(g_lock_count == locks_before + 1);
    for (int y = 200; y < 240; y++) assert(filter.row_hash_valid[y] == 0);

    // Revert pixels back to original and mark full screen dirty: MUST re-upscale [200..239]!
    for (int y = 0; y < 40; y++) {
        Uint32 *r = (Uint32 *)((Uint8 *)source->pixels + (size_t)(200 + y) * source->pitch) + 100;
        memcpy(r, backup + (size_t)y * 60, 60 * 4);
    }
    free(backup);
    sdl_upscaler_dirty(&filter, &full);
    locks_before = g_lock_count;
    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(g_lock_count == locks_before + 1);
    assert(g_last_lock_rect.y == (200 - 3) * 2 && g_last_lock_rect.h == (40 + 6) * 2);
    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, frame_a, OW * 4) == 0);
    assert(memcmp(frame_a, frame_b, (size_t)OW * OH * 4) == 0);

    // 5. INDEX8 palette change WITHOUT index changes: MUST NOT skip!
    sdl_upscaler_reset(&filter, native);
    assert(filter.pool == saved_pool);
    tex = sdl_upscaler_texture(&filter, renderer, native, indexed, NULL);
    assert(tex && SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, frame_a, OW * 4) == 0);
    locks_before = g_lock_count;

    // Identical palette + identical indices -> skip!
    sdl_upscaler_dirty(&filter, &full);
    tex = sdl_upscaler_texture(&filter, renderer, native, indexed, NULL);
    assert(g_lock_count == locks_before);

    // Change ONLY palette -> MUST NOT skip and output MUST differ!
    assert(SDL_SetPaletteColors(indexed->format->palette, pal2, 0, 256) == 0);
    sdl_upscaler_dirty(&filter, &full);
    tex = sdl_upscaler_texture(&filter, renderer, native, indexed, NULL);
    assert(g_lock_count == locks_before + 1);
    assert(SDL_RenderCopy(renderer, tex, NULL, NULL) == 0);
    assert(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, frame_b, OW * 4) == 0);
    assert(memcmp(frame_a, frame_b, (size_t)OW * OH * 4) != 0);

    // 6. Pool lifecycle: preserve across all active modes, destroy immediately on OFF, clean NULL reset!
    const char *active_modes[] = {"fsr", "cas", "lanczos", "catmull_rom", "xbrz", "sharp_bilinear", "anime4k"};
    for (unsigned i = 0; i < sizeof(active_modes) / sizeof(active_modes[0]); i++) {
        SDL_setenv("ALICEHUB_UPSCALER", active_modes[i], 1);
        sdl_upscaler_reset(&filter, native);
        assert(filter.pool == saved_pool);
        tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
        assert(tex && tex != native);
    }

    // Active -> OFF destroys pool immediately!
    SDL_setenv("ALICEHUB_UPSCALER", "default", 1);
    sdl_upscaler_reset(&filter, native);
    assert(filter.pool == NULL);
    assert(!sdl_upscaler_is_active(&filter));

    // Re-enable -> lazily recreates pool -> NULL teardown joins & frees cleanly.
    SDL_setenv("ALICEHUB_UPSCALER", "anime4k", 1);
    sdl_upscaler_reset(&filter, native);
    assert(filter.pool == NULL);
    tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
    assert(tex && filter.pool != NULL);
    sdl_upscaler_reset(&filter, NULL);
    assert(filter.pool == NULL && filter.output == NULL && filter.row_hashes == NULL);

    free(frame_a);
    free(frame_b);
    SDL_DestroyTexture(native);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(indexed);
    SDL_FreeSurface(source);
    SDL_FreeSurface(target);
    SDL_Quit();
    return 0;
}
"""


SANITIZER_STRESS_HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "sdl_upscaler.h"

// Stress worker pool lifecycle, rapid mode switches, dirty rects, and concurrent independent
// SdlUpscaler instances under ASan+UBSan and TSan!
typedef struct {
    SdlUpscaler *st;
    SDL_Renderer *renderer;
    SDL_Texture *native;
    SDL_Surface *source;
    int W, H;
} InstanceArg;

static int SDLCALL instance_thread(void *data) {
    InstanceArg *arg = (InstanceArg *)data;
    int W = arg->W, H = arg->H;
    for (int frame = 0; frame < 6; frame++) {
        SDL_Rect d = (frame % 2 == 0) ? (SDL_Rect){0, 0, W, H} : (SDL_Rect){17, 23, W / 2, H / 2};
        Uint32 *row = (Uint32 *)((Uint8 *)arg->source->pixels + (size_t)(frame * 13 % H) * arg->source->pitch);
        row[(frame * 29) % W] ^= 0x00123456u;
        sdl_upscaler_dirty(arg->st, &d);
        SDL_Texture *tex = sdl_upscaler_texture(arg->st, arg->renderer, arg->native, arg->source, NULL);
        assert(tex && tex != arg->native);
    }
    return 0;
}

int main(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    SDL_setenv("ALICEHUB_UPSCALER_THREADS", "4", 1);
    SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "100", 1);

    // Part 1: Rapid mode switching + pool reuse + active->off->active->NULL teardown
    const int W = 320, H = 240;
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, W * 2, H * 2, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
    assert(target && source);
    uint32_t s = 0x13579bdfu;
    for (int y = 0; y < H; y++) {
        Uint32 *r = (Uint32 *)((Uint8 *)source->pixels + (size_t)y * source->pitch);
        for (int x = 0; x < W; x++) {
            s = s * 1664525u + 1013904223u;
            r[x] = 0xff000000u | (s >> 8);
        }
    }
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    assert(renderer && SDL_RenderSetLogicalSize(renderer, W, H) == 0);
    SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                            SDL_TEXTUREACCESS_STREAMING, W, H);
    assert(native);
    SdlUpscaler filter = {0};

    const char *modes[] = {"anime4k", "fsr", "cas", "lanczos", "catmull_rom", "xbrz", "sharp_bilinear", "nearest", "default"};
    for (int round = 0; round < 3; round++) {
        for (unsigned m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
            SDL_setenv("ALICEHUB_UPSCALER", modes[m], 1);
            SDL_setenv("ALICEHUB_UPSCALER_GAMMA", (!strcmp(modes[m], "nearest") && round == 1) ? "115" : "100", 1);
            SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", round == 2 ? "60" : "0", 1);
            SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", round == 2 ? "35" : "0", 1);
            SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", round == 2 ? "20" : "0", 1);
            sdl_upscaler_reset(&filter, native);
            SDL_Texture *tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
            assert(tex);
            SDL_Rect full = {0, 0, W, H};
            sdl_upscaler_dirty(&filter, &full);
            tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
            assert(tex);
        }
    }
    sdl_upscaler_reset(&filter, NULL);
    SDL_DestroyTexture(native);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(source);
    SDL_FreeSurface(target);

    // Part 2: Concurrent independent SdlUpscaler instances (SDL objects created on main thread per SDL2 rules;
    // both instances lazily spawn & run their own independent worker pools concurrently under TSan!)
    SDL_setenv("ALICEHUB_UPSCALER", "fsr", 1);
    SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "100", 1);
    SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "0", 1);
    SDL_setenv("ALICEHUB_UPSCALER_THREADS", "2", 1);
    const int IW = 256, IH = 192;
    SDL_Surface *tgt[2], *src[2];
    SDL_Renderer *ren[2];
    SDL_Texture *nat[2];
    SdlUpscaler inst[2] = {{0}, {0}};
    InstanceArg args[2];
    for (int k = 0; k < 2; k++) {
        tgt[k] = SDL_CreateRGBSurfaceWithFormat(0, IW * 2, IH * 2, 32, SDL_PIXELFORMAT_XRGB8888);
        src[k] = SDL_CreateRGBSurfaceWithFormat(0, IW, IH, 32, SDL_PIXELFORMAT_XRGB8888);
        assert(tgt[k] && src[k]);
        uint32_t seed = 0x51a70001u + (uint32_t)k * 7919u;
        for (int y = 0; y < IH; y++) {
            Uint32 *r = (Uint32 *)((Uint8 *)src[k]->pixels + (size_t)y * src[k]->pitch);
            for (int x = 0; x < IW; x++) {
                seed = seed * 1664525u + 1013904223u;
                r[x] = 0xff000000u | (seed >> 8);
            }
        }
        ren[k] = SDL_CreateSoftwareRenderer(tgt[k]);
        assert(ren[k] && SDL_RenderSetLogicalSize(ren[k], IW, IH) == 0);
        nat[k] = SDL_CreateTexture(ren[k], SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, IW, IH);
        assert(nat[k]);
        sdl_upscaler_reset(&inst[k], nat[k]);
        // Prime SDL texture creation on main thread (SDL2 SDL_AllocFormat is main-thread-only)
        SDL_Texture *tex = sdl_upscaler_texture(&inst[k], ren[k], nat[k], src[k], NULL);
        assert(tex && tex != nat[k] && inst[k].pool != NULL);
        args[k] = (InstanceArg){&inst[k], ren[k], nat[k], src[k], IW, IH};
    }
    SDL_Thread *t0 = SDL_CreateThread(instance_thread, "Inst0", &args[0]);
    SDL_Thread *t1 = SDL_CreateThread(instance_thread, "Inst1", &args[1]);
    assert(t0 && t1);
    SDL_WaitThread(t0, NULL);
    SDL_WaitThread(t1, NULL);
    for (int k = 0; k < 2; k++) {
        sdl_upscaler_reset(&inst[k], NULL);
        assert(inst[k].pool == NULL);
        SDL_DestroyTexture(nat[k]);
        SDL_DestroyRenderer(ren[k]);
        SDL_FreeSurface(src[k]);
        SDL_FreeSurface(tgt[k]);
    }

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
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
}

static void fill_anime_scene(SDL_Surface *surf) {
    // Realistic 800x600 visual novel frame: ~40% smooth/flat cel sky & dialogue bg,
    // ~40% character sprite edges & gradients, ~20% textured detail.
    uint32_t s = 0x42424242u;
    for (int y = 0; y < surf->h; y++) {
        Uint32 *row = (Uint32 *)((Uint8 *)surf->pixels + (size_t)y * surf->pitch);
        for (int x = 0; x < surf->w; x++) {
            if (y < 160) {
                row[x] = (x < 400) ? 0xff4878c0u : 0xff5888d0u;
            } else if (y < 460) {
                int dx = x - 400, dy = y - 310;
                int r2 = dx * dx + dy * dy;
                if (r2 < 12000) {
                    row[x] = ((x + y) & 15) == 0 ? 0xff221c18u : 0xfff4d4b4u;
                } else if (r2 < 14000) {
                    row[x] = 0xff181414u;
                } else {
                    int g = (y - 160) * 200 / 300;
                    row[x] = 0xff000000u | ((Uint32)(40 + (x & 63)) << 16) | ((Uint32)g << 8) | (Uint32)(180 - (g >> 1));
                }
            } else if (y < 540) {
                // Dialogue box with crisp glyphs
                if ((x & 7) == 0 || (y & 7) == 0) row[x] = 0xfff8f8f8u;
                else row[x] = 0xff182238u;
            } else {
                s = s * 1664525u + 1013904223u;
                row[x] = 0xff000000u | (s >> 8);
            }
        }
    }
}

int main(int argc, char **argv) {
    int iters = argc > 1 ? atoi(argv[1]) : 25;
    int test_row_hash = argc > 2 ? atoi(argv[2]) : 0;
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    const int W = 800, H = 600, OW = W * 2, OH = H * 2;
    SDL_Surface *target = SDL_CreateRGBSurfaceWithFormat(0, OW, OH, 32, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *source = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_XRGB8888);
    assert(target && source);
    fill_anime_scene(source);

    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(target);
    assert(renderer && SDL_RenderSetLogicalSize(renderer, W, H) == 0);
    SDL_Texture *native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888,
                                            SDL_TEXTUREACCESS_STREAMING, W, H);
    assert(native);
    SdlUpscaler filter = {0};
    SDL_Rect full = {0, 0, W, H};

    const char *modes[] = {"anime4k", "fsr", "cas", "lanczos", "catmull_rom", "xbrz", "sharp_bilinear", "nearest"};
    for (unsigned m = 0; m < sizeof(modes) / sizeof(modes[0]); m++) {
        SDL_setenv("ALICEHUB_UPSCALER", modes[m], 1);
        SDL_setenv("ALICEHUB_UPSCALER_STRENGTH", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_DEBLUR", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_SOFTNESS", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_ANTI_RING", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_VIBRANCE", "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", !strcmp(modes[m], "nearest") ? "115" : "", 1);
        SDL_setenv("ALICEHUB_UPSCALER_MIN_SCALE", "100", 1);

        sdl_upscaler_reset(&filter, native);
        // Warmup (includes lazy pool + LUT init)
        SDL_Texture *tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
        assert(tex && tex != native);

        // Toggle top-left AND bottom-right pixel each frame so row-hash skip cannot fire during full-frame bench!
        Uint32 *top_row = (Uint32 *)source->pixels;
        Uint32 *bot_row = (Uint32 *)((Uint8 *)source->pixels + (size_t)(H - 1) * source->pitch);

        double t0 = now_ms();
        for (int i = 0; i < iters; i++) {
            top_row[0] ^= 0x00010101u;
            bot_row[W - 1] ^= 0x00010101u;
            sdl_upscaler_dirty(&filter, &full);
            tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
            assert(tex && tex != native);
        }
        double elapsed = (now_ms() - t0) / (double)iters;
        printf("%s %.4f\n", modes[m], elapsed);
    }

    if (test_row_hash) {
        SDL_setenv("ALICEHUB_UPSCALER", "anime4k", 1);
        SDL_setenv("ALICEHUB_UPSCALER_GAMMA", "", 1);
        sdl_upscaler_reset(&filter, native);
        SDL_Texture *tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
        assert(tex && tex != native);

        double t0 = now_ms();
        for (int i = 0; i < iters * 4; i++) {
            sdl_upscaler_dirty(&filter, &full);
            tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
            assert(tex && tex != native);
        }
        printf("row_hash_skip %.4f\n", (now_ms() - t0) / (double)(iters * 4));

        // 32-row dialogue band update inside full-frame dirty
        Uint32 *dlg_top = (Uint32 *)((Uint8 *)source->pixels + (size_t)480 * source->pitch);
        Uint32 *dlg_bot = (Uint32 *)((Uint8 *)source->pixels + (size_t)511 * source->pitch);
        t0 = now_ms();
        for (int i = 0; i < iters; i++) {
            dlg_top[100] ^= 0x00010101u;
            dlg_bot[700] ^= 0x00010101u;
            sdl_upscaler_dirty(&filter, &full);
            tex = sdl_upscaler_texture(&filter, renderer, native, source, NULL);
            assert(tex && tex != native);
        }
        printf("dirty_band_32rows %.4f\n", (now_ms() - t0) / (double)iters);
    }

    sdl_upscaler_reset(&filter, NULL);
    SDL_DestroyTexture(native);
    SDL_DestroyRenderer(renderer);
    SDL_FreeSurface(source);
    SDL_FreeSurface(target);
    SDL_Quit();
    return 0;
}
"""


class Tier3SdlUpscalerTests(unittest.TestCase):
    def test_01_multi_standard_and_compat_compiles(self):
        cflags = sdl2_cflags()
        src = str(CMAKE_DIR / "sdl_upscaler.c")
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            # 1. C99 -Wall -Wextra -Werror (xsystem35 standard)
            subprocess.run(
                ["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                 *cflags, f"-I{CMAKE_DIR}", "-c", src, "-o", str(tmp / "c99.o")],
                check=True,
            )
            # 2. C11 -Wall -Wextra -Werror
            subprocess.run(
                ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                 *cflags, f"-I{CMAKE_DIR}", "-c", src, "-o", str(tmp / "c11.o")],
                check=True,
            )
            # 3. Portable scalar fallback (-DALICEHUB_UPSCALER_NO_SIMD)
            subprocess.run(
                ["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-DALICEHUB_UPSCALER_NO_SIMD", *cflags, f"-I{CMAKE_DIR}",
                 "-c", src, "-o", str(tmp / "scalar.o")],
                check=True,
            )
            # 4. C++17 header check
            cpp_src = tmp / "header_check.cpp"
            cpp_src.write_text(
                '#include "sdl_upscaler.h"\n'
                "void check_api(SdlUpscaler *s) { (void)sdl_upscaler_is_active(s); }\n",
                encoding="utf-8",
            )
            subprocess.run(
                ["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 *cflags, f"-I{CMAKE_DIR}", "-c", str(cpp_src), "-o", str(tmp / "cpp17.o")],
                check=True,
            )
            # 5. Mock SDL3 compile check (strict C99 -Wall -Wextra -Werror)
            sdl3_inc = tmp / "mock_sdl3"
            (sdl3_inc / "SDL3").mkdir(parents=True)
            (sdl3_inc / "SDL3" / "SDL.h").write_text(MOCK_SSE2_HEADER[:0] + MOCK_SDL3_HEADER, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-DXSYSTEM35_SDL_VERSION=3", f"-I{sdl3_inc}", f"-I{CMAKE_DIR}",
                 "-c", src, "-o", str(tmp / "sdl3.o")],
                check=True,
            )
            # 6. SDL2 Switch stacksize path compile check (-D__SWITCH__)
            subprocess.run(
                ["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-D__SWITCH__", *cflags, f"-I{CMAKE_DIR}",
                 "-c", src, "-o", str(tmp / "switch.o")],
                check=True,
            )
            # 7. Baseline SSE2 compile check: native -msse2 -mno-sse3 on x86_64, or strict mock SSE2 header elsewhere
            if IS_X86_64:
                subprocess.run(
                    ["cc", "-std=c99", "-O2", "-msse2", "-mno-sse3", "-Wall", "-Wextra", "-Werror",
                     *cflags, f"-I{CMAKE_DIR}", "-c", src, "-o", str(tmp / "sse2_native.o")],
                    check=True,
                )
            else:
                sse2_inc = tmp / "mock_sse2"
                sse2_inc.mkdir()
                (sse2_inc / "emmintrin.h").write_text(MOCK_SSE2_HEADER, encoding="utf-8")
                subprocess.run(
                    ["cc", "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                     "-DALICEHUB_UPSCALER_FORCE_SSE2", f"-I{sse2_inc}",
                     *cflags, f"-I{CMAKE_DIR}", "-c", src, "-o", str(tmp / "sse2_mock.o")],
                    check=True,
                )
            x64_gcc = shutil.which("x86_64-linux-gnu-gcc")
            if x64_gcc:
                subprocess.run(
                    [x64_gcc, "-std=c99", "-O2", "-msse2", "-mno-sse3", "-Wall", "-Wextra", "-Werror",
                     "-DXSYSTEM35_SDL_VERSION=3", f"-I{sdl3_inc}", f"-I{CMAKE_DIR}",
                     "-c", src, "-o", str(tmp / "sse2_x64.o")],
                    check=True,
                )

    def test_02_bit_exact_parity_simd_mt_scalar_sse2_and_accuracy(self):
        flags = sdl2_flags()
        src = str(CMAKE_DIR / "sdl_upscaler.c")
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            harness = tmp / "parity.c"
            harness.write_text(PARITY_AND_ACCURACY_HARNESS, encoding="utf-8")

            bin_neon = tmp / "parity_neon"
            bin_scalar = tmp / "parity_scalar"
            bin_sse2 = tmp / "parity_sse2"

            subprocess.run(
                ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", f"-I{CMAKE_DIR}",
                 str(harness), src, *flags, "-lm", "-o", str(bin_neon)],
                check=True,
            )
            subprocess.run(
                ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-DALICEHUB_UPSCALER_NO_SIMD", f"-I{CMAKE_DIR}",
                 str(harness), src, *flags, "-lm", "-o", str(bin_scalar)],
                check=True,
            )
            if IS_X86_64:
                subprocess.run(
                    ["cc", "-std=c11", "-O2", "-msse2", "-mno-sse3", "-Wall", "-Wextra", "-Werror",
                     f"-I{CMAKE_DIR}", str(harness), src, *flags, "-lm", "-o", str(bin_sse2)],
                    check=True,
                )
            else:
                sse2_inc = tmp / "mock_sse2"
                sse2_inc.mkdir()
                (sse2_inc / "emmintrin.h").write_text(MOCK_SSE2_HEADER, encoding="utf-8")
                subprocess.run(
                    ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                     "-DALICEHUB_UPSCALER_FORCE_SSE2", f"-I{sse2_inc}", f"-I{CMAKE_DIR}",
                     str(harness), src, *flags, "-lm", "-o", str(bin_sse2)],
                    check=True,
                )

            dump_neon_4t = tmp / "neon_4t.bin"
            dump_neon_1t = tmp / "neon_1t.bin"
            dump_scalar_1t = tmp / "scalar_1t.bin"
            dump_sse2_1t = tmp / "sse2_1t.bin"

            base_env = {**os.environ, "SDL_VIDEODRIVER": "dummy"}
            subprocess.run([str(bin_neon), str(dump_neon_4t)],
                           env={**base_env, "ALICEHUB_UPSCALER_THREADS": "4"}, check=True)
            subprocess.run([str(bin_neon), str(dump_neon_1t)],
                           env={**base_env, "ALICEHUB_UPSCALER_THREADS": "1"}, check=True)
            subprocess.run([str(bin_scalar), str(dump_scalar_1t)],
                           env={**base_env, "ALICEHUB_UPSCALER_THREADS": "1"}, check=True)
            subprocess.run([str(bin_sse2), str(dump_sse2_1t)],
                           env={**base_env, "ALICEHUB_UPSCALER_THREADS": "1"}, check=True)

            b_scalar = dump_scalar_1t.read_bytes()
            b_neon_1t = dump_neon_1t.read_bytes()
            b_neon_4t = dump_neon_4t.read_bytes()
            b_sse2_1t = dump_sse2_1t.read_bytes()

            self.assertEqual(b_neon_1t, b_scalar, "NEON 1T diverged from Scalar 1T!")
            self.assertEqual(b_neon_4t, b_scalar, "NEON 4T diverged from Scalar 1T!")
            self.assertEqual(b_sse2_1t, b_scalar, "SSE2 1T diverged from Scalar 1T!")

    def test_03_row_hash_skip_dirty_band_and_pool_lifecycle(self):
        flags = sdl2_flags()
        src = str(CMAKE_DIR / "sdl_upscaler.c")
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            harness = tmp / "row_hash.c"
            harness.write_text(ROW_HASH_AND_LIFECYCLE_HARNESS, encoding="utf-8")
            exe = tmp / "row_hash"
            subprocess.run(
                ["cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", f"-I{CMAKE_DIR}",
                 str(harness), src, "-Wl,--wrap=SDL_LockTexture", *flags, "-lm", "-o", str(exe)],
                check=True,
            )
            subprocess.run([str(exe)], env={**os.environ, "SDL_VIDEODRIVER": "dummy"}, check=True)

    def test_04_sanitizers_asan_ubsan_and_tsan(self):
        flags = sdl2_flags()
        src = str(CMAKE_DIR / "sdl_upscaler.c")
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            harness = tmp / "stress.c"
            harness.write_text(SANITIZER_STRESS_HARNESS, encoding="utf-8")

            # ASan + UBSan
            exe_asan = tmp / "stress_asan"
            subprocess.run(
                ["cc", "-std=c11", "-O1", "-g", "-fsanitize=address,undefined",
                 "-fno-omit-frame-pointer", "-Wall", "-Wextra", "-Werror",
                 f"-I{CMAKE_DIR}", str(harness), src, *flags, "-lm", "-o", str(exe_asan)],
                check=True,
            )
            subprocess.run(
                [str(exe_asan)],
                env={**os.environ, "SDL_VIDEODRIVER": "dummy",
                     "ASAN_OPTIONS": "detect_leaks=1:halt_on_error=1",
                     "UBSAN_OPTIONS": "print_stacktrace=1:halt_on_error=1"},
                check=True,
            )

            # TSan
            exe_tsan = tmp / "stress_tsan"
            subprocess.run(
                ["cc", "-std=c11", "-O1", "-g", "-fsanitize=thread",
                 "-fno-omit-frame-pointer", "-Wall", "-Wextra", "-Werror",
                 f"-I{CMAKE_DIR}", str(harness), src, *flags, "-lm", "-o", str(exe_tsan)],
                check=True,
            )
            subprocess.run(
                [str(exe_tsan)],
                env={**os.environ, "SDL_VIDEODRIVER": "dummy",
                     "TSAN_OPTIONS": "halt_on_error=1"},
                check=True,
            )

    def test_05_ab_benchmark_800x600(self):
        flags = sdl2_flags()
        src = str(CMAKE_DIR / "sdl_upscaler.c")
        with tempfile.TemporaryDirectory() as d:
            tmp = Path(d)
            harness = tmp / "bench.c"
            harness.write_text(BENCHMARK_HARNESS, encoding="utf-8")

            # Build Tier 3 variants
            bin_t3_scalar = tmp / "bench_t3_scalar"
            bin_t3_simd = tmp / "bench_t3_simd"
            subprocess.run(
                ["cc", "-std=c11", "-O2", "-DALICEHUB_UPSCALER_NO_SIMD", f"-I{CMAKE_DIR}",
                 str(harness), src, *flags, "-lm", "-o", str(bin_t3_scalar)],
                check=True,
            )
            subprocess.run(
                ["cc", "-std=c11", "-O2", f"-I{CMAKE_DIR}",
                 str(harness), src, *flags, "-lm", "-o", str(bin_t3_simd)],
                check=True,
            )

            # Extract upstream/main baseline if git ref exists
            upstream_res = None
            git_h = subprocess.run(
                ["git", "-C", str(ROOT), "show", "upstream/main:cmake/sdl_upscaler.h"],
                capture_output=True, text=True,
            )
            git_c = subprocess.run(
                ["git", "-C", str(ROOT), "show", "upstream/main:cmake/sdl_upscaler.c"],
                capture_output=True, text=True,
            )
            base_env = {**os.environ, "SDL_VIDEODRIVER": "dummy"}

            def run_bench(exe, threads, extra_row_hash=0):
                out = subprocess.check_output(
                    [str(exe), "15", str(extra_row_hash)],
                    env={**base_env, "ALICEHUB_UPSCALER_THREADS": str(threads)},
                    text=True,
                )
                res = {}
                for line in out.strip().splitlines():
                    k, v = line.split()
                    res[k] = float(v)
                return res

            if git_h.returncode == 0 and git_c.returncode == 0:
                up_dir = tmp / "upstream"
                up_dir.mkdir()
                (up_dir / "sdl_upscaler.h").write_text(git_h.stdout, encoding="utf-8")
                (up_dir / "sdl_upscaler.c").write_text(git_c.stdout, encoding="utf-8")
                bin_up = tmp / "bench_upstream"
                subprocess.run(
                    ["cc", "-std=c11", "-O2", f"-I{up_dir}",
                     str(harness), str(up_dir / "sdl_upscaler.c"), *flags, "-lm", "-o", str(bin_up)],
                    check=True,
                )
                upstream_res = run_bench(bin_up, 1, 0)

            t3_scalar_1t = run_bench(bin_t3_scalar, 1, 0)
            t3_simd_1t = run_bench(bin_t3_simd, 1, 0)
            t3_simd_4t = run_bench(bin_t3_simd, 4, 1)

            print("\n=== Tier 3 SDL Upscaler Benchmark (800x600 -> 1600x1200, ms/frame) ===")
            modes = ["anime4k", "fsr", "cas", "lanczos", "catmull_rom", "xbrz", "sharp_bilinear", "nearest"]
            if upstream_res:
                print(f"{'Mode':<16} {'Upstream':>10} {'T3 Sc 1T':>10} {'T3 SIMD 1T':>12} {'T3 SIMD 4T':>12} {'Speedup(4T)':>12}")
                for m in modes:
                    u = upstream_res[m]
                    s1 = t3_scalar_1t[m]
                    n1 = t3_simd_1t[m]
                    n4 = t3_simd_4t[m]
                    print(f"{m:<16} {u:10.3f} {s1:10.3f} {n1:12.3f} {n4:12.3f} {u / n4:11.2f}x")
                    # Sanity check: Tier 3 4T must be dramatically faster than upstream/main
                    self.assertLess(n4, u, f"Expected Tier 3 4T to beat upstream/main on {m}")
            else:
                print(f"{'Mode':<16} {'T3 Sc 1T':>10} {'T3 SIMD 1T':>12} {'T3 SIMD 4T':>12}")
                for m in modes:
                    print(f"{m:<16} {t3_scalar_1t[m]:10.3f} {t3_simd_1t[m]:12.3f} {t3_simd_4t[m]:12.3f}")

            print(f"Row-hash unchanged frame skip (anime4k 800x600): {t3_simd_4t['row_hash_skip']:.4f} ms/frame")
            print(f"Dirty-band 32-row update (anime4k 800x600):      {t3_simd_4t['dirty_band_32rows']:.4f} ms/frame")
            self.assertLess(t3_simd_4t["row_hash_skip"], t3_simd_4t["anime4k"] * 0.5)


if __name__ == "__main__":
    unittest.main()
