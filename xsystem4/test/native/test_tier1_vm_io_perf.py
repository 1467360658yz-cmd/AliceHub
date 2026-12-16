#!/usr/bin/env python3
"""Native C regression & correctness tests for Tier 1 VM + I/O performance optimizations:
1. libsys4/src/zlib.c: TLS libdeflate compressor/decompressor reuse, level switching, multi-thread zero-leak.
2. libsys4/src/qnt.c: Single-buffer RGBA decode bit-exact parity vs. reference across all dimension/channel edge cases.
3. libsys4/src/savefile.c: gsave_read_comments_only() parity with gsave_read() on v7/v8/v9 without parsing body.
4. quicksave.c + libsys4/src/png.c: zlib_compress RFC 1950 wire compatibility & png_cg_write_fast validity/round-trip.
5. vm.h/vm.c: VM safepoint interrupt bitmask concurrency & safepoint table completeness.
6. vm_v12.c: Pre-resolved built-in HLL function ID dispatch across all 6 libraries & AIN pointer swap rebuild.
"""

import os
import struct
import subprocess
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIBSYS4_SRC = ROOT / "subprojects/libsys4/src"
LIBSYS4_INC = ROOT / "subprojects/libsys4/include"


def pkg_flags(*pkgs: str) -> list[str]:
    return subprocess.check_output(["pkg-config", "--cflags", "--libs", *pkgs], text=True).split()


def pkg_cflags(*pkgs: str) -> list[str]:
    return subprocess.check_output(["pkg-config", "--cflags", *pkgs], text=True).split()


class TestTier1VmIoPerf(unittest.TestCase):
    def test_zlib_tls_libdeflate_roundtrip_levels_threads_and_no_leaks(self):
        # Test both the standard zlib fallback and the HAVE_LIBDEFLATE TLS caching path
        # (using a zlib-backed libdeflate.h shim that counts alloc/free calls atomically).
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)

            # 1) Create zlib-backed libdeflate.h shim that tracks alloc/free calls
            shim_h = tmp_path / "libdeflate.h"
            shim_h.write_text(
                r"""
#ifndef TEST_MOCK_LIBDEFLATE_H
#define TEST_MOCK_LIBDEFLATE_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <zlib.h>

enum libdeflate_result {
    LIBDEFLATE_SUCCESS = 0,
    LIBDEFLATE_BAD_DATA = 1,
    LIBDEFLATE_SHORT_OUTPUT = 2,
    LIBDEFLATE_INSUFFICIENT_SPACE = 3,
};

struct libdeflate_decompressor { int magic; };
struct libdeflate_compressor { int level; };

extern atomic_int g_dec_allocs;
extern atomic_int g_dec_frees;
extern atomic_int g_comp_allocs;
extern atomic_int g_comp_frees;

static inline struct libdeflate_decompressor *libdeflate_alloc_decompressor(void) {
    struct libdeflate_decompressor *d = (struct libdeflate_decompressor *)malloc(sizeof(*d));
    if (d) {
        d->magic = 0x51525354;
        atomic_fetch_add(&g_dec_allocs, 1);
    }
    return d;
}

static inline void libdeflate_free_decompressor(struct libdeflate_decompressor *d) {
    if (!d) return;
    atomic_fetch_add(&g_dec_frees, 1);
    free(d);
}

static inline enum libdeflate_result libdeflate_zlib_decompress(
        struct libdeflate_decompressor *d, const void *in, size_t in_nbytes,
        void *out, size_t out_nbytes_avail, size_t *actual_out_nbytes_ret) {
    if (!d || d->magic != 0x51525354) return LIBDEFLATE_BAD_DATA;
    uLongf dest_len = (uLongf)out_nbytes_avail;
    int rc = uncompress((Bytef *)out, &dest_len, (const Bytef *)in, (uLong)in_nbytes);
    if (rc != Z_OK) return LIBDEFLATE_BAD_DATA;
    if (actual_out_nbytes_ret) *actual_out_nbytes_ret = (size_t)dest_len;
    return LIBDEFLATE_SUCCESS;
}

static inline struct libdeflate_compressor *libdeflate_alloc_compressor(int level) {
    if (level < 0 || level > 12) return NULL;
    struct libdeflate_compressor *c = (struct libdeflate_compressor *)malloc(sizeof(*c));
    if (c) {
        c->level = level > 9 ? 9 : level;
        atomic_fetch_add(&g_comp_allocs, 1);
    }
    return c;
}

static inline void libdeflate_free_compressor(struct libdeflate_compressor *c) {
    if (!c) return;
    atomic_fetch_add(&g_comp_frees, 1);
    free(c);
}

static inline size_t libdeflate_zlib_compress(
        struct libdeflate_compressor *c, const void *in, size_t in_nbytes,
        void *out, size_t out_nbytes_avail) {
    if (!c) return 0;
    uLongf dest_len = (uLongf)out_nbytes_avail;
    int rc = compress2((Bytef *)out, &dest_len, (const Bytef *)in, (uLong)in_nbytes, c->level);
    return rc == Z_OK ? (size_t)dest_len : 0;
}

static inline size_t libdeflate_zlib_compress_bound(struct libdeflate_compressor *c, size_t in_nbytes) {
    (void)c;
    return (size_t)compressBound((uLong)in_nbytes);
}

#endif
""",
                encoding="utf-8",
            )

            test_c = tmp_path / "test_zlib_tls.c"
            test_c.write_text(
                r"""
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system4/zlib.h"

#ifdef HAVE_LIBDEFLATE
atomic_int g_dec_allocs = 0;
atomic_int g_dec_frees = 0;
atomic_int g_comp_allocs = 0;
atomic_int g_comp_frees = 0;
#endif

static void fill_pattern(uint8_t *buf, size_t n, uint32_t seed) {
    uint32_t x = seed ? seed : 1;
    for (size_t i = 0; i < n; i++) {
        if ((i & 31) < 20) {
            buf[i] = (uint8_t)((i / 4 + seed) & 0xff);
        } else {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            buf[i] = (uint8_t)(x & 0xff);
        }
    }
}

static void verify_roundtrip(size_t len, int level, uint32_t seed) {
    uint8_t *src = (uint8_t *)malloc(len ? len : 1);
    assert(src);
    fill_pattern(src, len, seed);

    size_t bound = zlib_compress_bound(len);
    uint8_t *comp = (uint8_t *)malloc(bound);
    uint8_t *dst = (uint8_t *)malloc(len ? len : 1);
    assert(comp && dst);

    size_t comp_len = zlib_compress(comp, bound, src, len, level);
    assert(comp_len > 0 && comp_len <= bound);

    size_t actual_len = 0;
    assert(zlib_decompress(dst, len, comp, comp_len, &actual_len));
    assert(actual_len == len);
    if (len > 0)
        assert(memcmp(src, dst, len) == 0);

    // Also test NULL actual_len_out and zlib_decompress_exact
    memset(dst, 0xA5, len ? len : 1);
    assert(zlib_decompress(dst, len, comp, comp_len, NULL));
    if (len > 0)
        assert(memcmp(src, dst, len) == 0);

    memset(dst, 0x5A, len ? len : 1);
    assert(zlib_decompress_exact(dst, len, comp, comp_len));
    if (len > 0)
        assert(memcmp(src, dst, len) == 0);

    // Corrupt data must fail cleanly and leave TLS handles reusable
    if (comp_len >= 4) {
        comp[comp_len - 1] ^= 0xFF;
        assert(!zlib_decompress_exact(dst, len, comp, comp_len));
    }

    free(src);
    free(comp);
    free(dst);
}

static void *worker_thread(void *arg) {
    uint32_t tid = (uint32_t)(uintptr_t)arg;
    const int levels[4] = { 1, 1, 6, 9 };
    for (int iter = 0; iter < 40; iter++) {
        int lvl = levels[iter / 10];
        size_t len = (size_t)((iter % 5) * 4096 + 137);
        verify_roundtrip(len, lvl, tid * 1000u + (uint32_t)iter);
    }
    return NULL;
}

int main(void) {
    // 1. Main thread single-level reuse
    for (int i = 0; i < 30; i++) {
        verify_roundtrip(4096 + (size_t)i * 17, ZLIB_BEST_SPEED, (uint32_t)i);
    }
#ifdef HAVE_LIBDEFLATE
    assert(atomic_load(&g_dec_allocs) == 1);
    assert(atomic_load(&g_comp_allocs) == 1);
    assert(atomic_load(&g_comp_frees) == 0);
#endif

    // 2. Empty input + level switching
    verify_roundtrip(0, 0, 1);
    verify_roundtrip(8192, ZLIB_DEFAULT_COMPRESSION, 2);
    verify_roundtrip(8192, ZLIB_BEST_COMPRESSION, 3);
    verify_roundtrip(8192, ZLIB_BEST_SPEED, 4);
#ifdef HAVE_LIBDEFLATE
    // Levels changed: 1 -> 0 -> 6 -> 9 -> 1 (5 allocs, 4 frees on main thread)
    assert(atomic_load(&g_dec_allocs) == 1);
    assert(atomic_load(&g_comp_allocs) == 5);
    assert(atomic_load(&g_comp_frees) == 4);

    // Invalid level must fail cleanly and not break subsequent calls
    uint8_t dummy_in[16] = {1, 2, 3};
    uint8_t dummy_out[64];
    assert(zlib_compress(dummy_out, sizeof(dummy_out), dummy_in, sizeof(dummy_in), 99) == 0);
    assert(atomic_load(&g_comp_frees) == 5);
    verify_roundtrip(2048, ZLIB_BEST_SPEED, 5);
    assert(atomic_load(&g_comp_allocs) == 6);
    assert(atomic_load(&g_comp_frees) == 5);
#endif

    // 3. Multi-threaded workers: verify thread exit destructor frees every handle cleanly!
#ifdef HAVE_LIBDEFLATE
    int dec_before = atomic_load(&g_dec_allocs);
    int dec_free_before = atomic_load(&g_dec_frees);
    int comp_before = atomic_load(&g_comp_allocs);
    int comp_free_before = atomic_load(&g_comp_frees);
#endif

    pthread_t threads[8];
    for (int t = 0; t < 8; t++) {
        assert(pthread_create(&threads[t], NULL, worker_thread, (void *)(uintptr_t)(t + 1)) == 0);
    }
    for (int t = 0; t < 8; t++) {
        assert(pthread_join(threads[t], NULL) == 0);
    }

#ifdef HAVE_LIBDEFLATE
    int worker_dec_allocs = atomic_load(&g_dec_allocs) - dec_before;
    int worker_dec_frees = atomic_load(&g_dec_frees) - dec_free_before;
    int worker_comp_allocs = atomic_load(&g_comp_allocs) - comp_before;
    int worker_comp_frees = atomic_load(&g_comp_frees) - comp_free_before;
    // 8 threads * 1 decompressor each, 8 threads * 3 level transitions (1 -> 6 -> 9)
    assert(worker_dec_allocs == 8);
    assert(worker_dec_frees == 8);
    assert(worker_comp_allocs == 24);
    assert(worker_comp_frees == 24);
    printf("ZLIB_TLS_LIBDEFLATE_OK dec=%d/%d comp=%d/%d\n",
           worker_dec_allocs, worker_dec_frees, worker_comp_allocs, worker_comp_frees);
#else
    printf("ZLIB_FALLBACK_OK\n");
#endif
    return 0;
}
""",
                encoding="utf-8",
            )

            # Build & run HAVE_LIBDEFLATE path
            exe_deflate = tmp_path / "test_zlib_deflate"
            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-DHAVE_LIBDEFLATE",
                    f"-I{tmp_path}", f"-I{LIBSYS4_INC}",
                    str(test_c), str(LIBSYS4_SRC / "zlib.c"),
                    "-lz", "-lpthread", "-o", str(exe_deflate),
                ],
                check=True,
            )
            res1 = subprocess.run([str(exe_deflate)], capture_output=True, text=True, check=True)
            self.assertIn("ZLIB_TLS_LIBDEFLATE_OK dec=8/8 comp=24/24", res1.stdout)

            # Build & run standard zlib fallback path
            exe_fallback = tmp_path / "test_zlib_fallback"
            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wextra", "-Werror",
                    f"-I{LIBSYS4_INC}",
                    str(test_c), str(LIBSYS4_SRC / "zlib.c"),
                    "-lz", "-lpthread", "-o", str(exe_fallback),
                ],
                check=True,
            )
            res2 = subprocess.run([str(exe_fallback)], capture_output=True, text=True, check=True)
            self.assertIn("ZLIB_FALLBACK_OK", res2.stdout)

    def test_qnt_single_buffer_matches_reference_all_edge_cases(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            test_c = tmp_path / "test_qnt.c"
            exe = tmp_path / "test_qnt"

            test_c.write_text(
                r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "little_endian.h"
#include "system4.h"
#include "system4/cg.h"
#include "system4/qnt.h"
#include "system4/zlib.h"

/* Exact reference implementation of the original 3-buffer QNT decoder */
static bool ref_extract_pixel(struct qnt_header *qnt, uint8_t *pic, const uint8_t *b) {
    size_t w = (size_t)qnt->width;
    size_t h = (size_t)qnt->height;
    size_t ucbuf = ((w + 1) & ~(size_t)1) * ((h + 1) & ~(size_t)1) * 3;
    uint8_t *raw = xmalloc(ucbuf);
    if (!zlib_decompress_exact(raw, ucbuf, b, (size_t)qnt->pixel_size)) {
        free(raw);
        return false;
    }
    size_t j = 0;
    for (int i = 2; i >= 0; i--) {
        size_t y = 0, x = 0;
        for (y = 0; y + 1 < h; y += 2) {
            for (x = 0; x + 1 < w; x += 2) {
                pic[( y   *w+x)  *3 +i] = raw[j];
                pic[((y+1)*w+x)  *3 +i] = raw[j+1];
                pic[( y   *w+x+1)*3 +i] = raw[j+2];
                pic[((y+1)*w+x+1)*3 +i] = raw[j+3];
                j += 4;
            }
            if (x != w) {
                pic[( y   *w+x)*3 +i] = raw[j];
                pic[((y+1)*w+x)*3 +i] = raw[j+1];
                j += 4;
            }
        }
        if (y != h) {
            for (x = 0; x + 1 < w; x += 2) {
                pic[(y*w+x  )*3+i] = raw[j];
                pic[(y*w+x+1)*3+i] = raw[j+2];
                j += 4;
            }
            if (x != w) {
                pic[( y   *w+x)*3 +i] = raw[j];
                j += 4;
            }
        }
    }
    if (w > 1) {
        for (size_t x = 1; x < w; x++) {
            pic[x*3  ] = pic[(x-1)*3  ] - pic[x*3  ];
            pic[x*3+1] = pic[(x-1)*3+1] - pic[x*3+1];
            pic[x*3+2] = pic[(x-1)*3+2] - pic[x*3+2];
        }
    }
    if (h > 1) {
        for (size_t y = 1; y < h; y++) {
            pic[(y*w)*3  ] = pic[((y-1)*w)*3  ] - pic[(y*w)*3  ];
            pic[(y*w)*3+1] = pic[((y-1)*w)*3+1] - pic[(y*w)*3+1];
            pic[(y*w)*3+2] = pic[((y-1)*w)*3+2] - pic[(y*w)*3+2];
            for (size_t x = 1; x < w; x++) {
                int px, py;
                py = pic[((y-1)*w+x  )*3];
                px = pic[( y   *w+x-1)*3];
                pic[(y*w+x)*3] = ((py+px)>>1) - pic[(y*w+x)*3];
                py = pic[((y-1)*w+x  )*3+1];
                px = pic[( y   *w+x-1)*3+1];
                pic[(y*w+x)*3+1] = ((py+px)>>1) - pic[(y*w+x)*3+1];
                py = pic[((y-1)*w+x  )*3+2];
                px = pic[( y   *w+x-1)*3+2];
                pic[(y*w+x)*3+2] = ((py+px)>>1) - pic[(y*w+x)*3+2];
            }
        }
    }
    free(raw);
    return true;
}

static bool ref_extract_alpha(struct qnt_header *qnt, uint8_t *pic, const uint8_t *b) {
    size_t w = (size_t)qnt->width;
    size_t h = (size_t)qnt->height;
    size_t ucbuf = ((w + 1) & ~(size_t)1) * ((h + 1) & ~(size_t)1);
    uint8_t *raw = xmalloc(ucbuf);
    size_t actual_size;
    size_t required_size = ((w + 1) & ~(size_t)1) * h;
    if (!zlib_decompress(raw, ucbuf, b, (size_t)qnt->alpha_size, &actual_size)
            || actual_size < required_size) {
        free(raw);
        return false;
    }
    pic[0] = raw[0];
    size_t i = 1;
    for (size_t x = 1; x < w; x++) { pic[x] = pic[x-1] - raw[i++]; }
    if (w % 2) i++;
    if (h > 1) {
        for (size_t y = 1; y < h; y++) {
            pic[y*w] = pic[(y-1)*w] - raw[i++];
            for (size_t x = 1; x < w; x++) {
                int pax = pic[y*w + x - 1];
                int pay = pic[(y-1)*w + x];
                pic[y*w + x] = ((pax+pay) >> 1) - raw[i++];
            }
            if (w % 2) i++;
        }
    }
    free(raw);
    return true;
}

static uint8_t *ref_qnt_extract(const uint8_t *data, size_t size) {
    if (!data || size < 44) return NULL;
    struct qnt_header qnt;
    qnt_extract_header(data, &qnt);
    if (qnt.width <= 0 || qnt.height <= 0 || qnt.hdr_size < 44 || qnt.pixel_size < 0 || qnt.alpha_size < 0)
        return NULL;
    if ((size_t)qnt.hdr_size > size ||
        (size_t)qnt.pixel_size > size - (size_t)qnt.hdr_size ||
        (size_t)qnt.alpha_size > size - (size_t)qnt.hdr_size - (size_t)qnt.pixel_size)
        return NULL;
    size_t np = (size_t)qnt.width * (size_t)qnt.height;
    uint8_t *pixels = xcalloc(3, np);
    if (qnt.pixel_size && !ref_extract_pixel(&qnt, pixels, data + qnt.hdr_size)) {
        free(pixels);
        return NULL;
    }
    uint8_t *alpha = xmalloc(np);
    if (qnt.alpha_size) {
        if (!ref_extract_alpha(&qnt, alpha, data + (size_t)qnt.hdr_size + (size_t)qnt.pixel_size)) {
            free(alpha);
            free(pixels);
            return NULL;
        }
    } else {
        memset(alpha, 0xFF, np);
    }
    uint8_t *out = xmalloc(np * 4);
    for (size_t p = 0; p < np; p++) {
        out[p*4+0] = pixels[p*3+0];
        out[p*4+1] = pixels[p*3+1];
        out[p*4+2] = pixels[p*3+2];
        out[p*4+3] = alpha[p];
    }
    free(alpha);
    free(pixels);
    return out;
}

static uint8_t *build_synthetic_qnt(int w, int h, bool has_pixel, bool has_alpha,
                                    bool ald_odd_height_alpha, uint32_t seed, size_t *out_size) {
    size_t pw = ((size_t)w + 1) & ~(size_t)1;
    size_t ph = ((size_t)h + 1) & ~(size_t)1;
    uint32_t x = seed ? seed : 1;

    uint8_t *pcomp = NULL;
    size_t psize = 0;
    if (has_pixel) {
        size_t raw_sz = pw * ph * 3;
        uint8_t *raw = xmalloc(raw_sz);
        for (size_t i = 0; i < raw_sz; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            raw[i] = (uint8_t)(x & 0xff);
        }
        size_t bnd = zlib_compress_bound(raw_sz);
        pcomp = xmalloc(bnd);
        psize = zlib_compress(pcomp, bnd, raw, raw_sz, ZLIB_BEST_SPEED);
        assert(psize > 0);
        free(raw);
    }

    uint8_t *acomp = NULL;
    size_t asize = 0;
    if (has_alpha) {
        size_t raw_sz = ald_odd_height_alpha ? (pw * (size_t)h) : (pw * ph);
        uint8_t *raw = xmalloc(raw_sz);
        for (size_t i = 0; i < raw_sz; i++) {
            x ^= x << 13; x ^= x >> 17; x ^= x << 5;
            raw[i] = (uint8_t)(x & 0xff);
        }
        size_t bnd = zlib_compress_bound(raw_sz);
        acomp = xmalloc(bnd);
        asize = zlib_compress(acomp, bnd, raw, raw_sz, ZLIB_BEST_SPEED);
        assert(asize > 0);
        free(raw);
    }

    size_t hdr = 52;
    size_t total = hdr + psize + asize;
    uint8_t *buf = xcalloc(1, total);
    buf[0] = 'Q'; buf[1] = 'N'; buf[2] = 'T'; buf[3] = '\0';
    LittleEndian_putDW(buf, 4, 1);
    LittleEndian_putDW(buf, 8, (uint32_t)hdr);
    LittleEndian_putDW(buf, 12, 0);
    LittleEndian_putDW(buf, 16, 0);
    LittleEndian_putDW(buf, 20, (uint32_t)w);
    LittleEndian_putDW(buf, 24, (uint32_t)h);
    LittleEndian_putDW(buf, 28, 24);
    LittleEndian_putDW(buf, 32, 1);
    LittleEndian_putDW(buf, 36, (uint32_t)psize);
    LittleEndian_putDW(buf, 40, (uint32_t)asize);
    if (psize) memcpy(buf + hdr, pcomp, psize);
    if (asize) memcpy(buf + hdr + psize, acomp, asize);
    free(pcomp);
    free(acomp);
    *out_size = total;
    return buf;
}

static void check_case(int w, int h, bool has_pixel, bool has_alpha, bool ald_odd_h, uint32_t seed) {
    size_t sz = 0;
    uint8_t *qnt_buf = build_synthetic_qnt(w, h, has_pixel, has_alpha, ald_odd_h, seed, &sz);

    uint8_t *ref = ref_qnt_extract(qnt_buf, sz);
    assert(ref != NULL);

    struct cg got;
    memset(&got, 0, sizeof(got));
    qnt_extract_sized(qnt_buf, sz, &got);
    assert(got.pixels != NULL);
    assert(got.type == ALCG_QNT);
    assert(got.metrics.w == w && got.metrics.h == h);
    assert(memcmp(got.pixels, ref, (size_t)w * (size_t)h * 4) == 0);

    // Extra sanity checks on alpha=0 and pixel=0 cases
    if (!has_alpha) {
        const uint8_t *px = (const uint8_t *)got.pixels;
        for (size_t i = 0; i < (size_t)w * (size_t)h; i++)
            assert(px[i * 4 + 3] == 0xFF);
    }
    if (!has_pixel) {
        const uint8_t *px = (const uint8_t *)got.pixels;
        for (size_t i = 0; i < (size_t)w * (size_t)h; i++)
            assert(px[i * 4 + 0] == 0 && px[i * 4 + 1] == 0 && px[i * 4 + 2] == 0);
    }

    free(got.pixels);
    free(ref);
    free(qnt_buf);
}

int main(void) {
    const int dims[][2] = {
        {1, 1}, {2, 2}, {3, 2}, {2, 3}, {3, 3},
        {1, 7}, {7, 1}, {17, 13}, {64, 48}, {65, 49},
    };
    uint32_t seed = 100;
    for (size_t d = 0; d < sizeof(dims) / sizeof(dims[0]); d++) {
        int w = dims[d][0], h = dims[d][1];
        // All 4 combinations of (has_pixel, has_alpha)
        check_case(w, h, true,  true,  false, ++seed);
        check_case(w, h, true,  false, false, ++seed);
        check_case(w, h, false, true,  false, ++seed);
        check_case(w, h, false, false, false, ++seed);
        // ALDExplorer unpadded odd-height alpha stream
        if (h % 2 == 1)
            check_case(w, h, true, true, true, ++seed);

        // Full encode -> decode roundtrip via qnt_write_mem
        size_t np = (size_t)w * (size_t)h;
        uint8_t *orig = xmalloc(np * 4);
        for (size_t i = 0; i < np * 4; i++)
            orig[i] = (uint8_t)((i * 37 + w * 13 + h * 7) & 0xff);
        struct cg src = {
            .type = ALCG_QNT,
            .metrics = { .w = w, .h = h, .bpp = 24, .has_pixel = true, .has_alpha = true },
            .pixels = orig,
        };
        size_t enc_sz = 0;
        uint8_t *enc = qnt_write_mem(&src, &enc_sz);
        assert(enc && enc_sz > 44);
        struct cg dec;
        memset(&dec, 0, sizeof(dec));
        qnt_extract_sized(enc, enc_sz, &dec);
        assert(dec.pixels != NULL);
        assert(memcmp(dec.pixels, orig, np * 4) == 0);
        free(dec.pixels);
        free(enc);
        free(orig);
    }

    // Corrupt / truncated / invalid dimension inputs must return NULL pixels without leaks
    {
        struct cg bad;
        memset(&bad, 0, sizeof(bad));
        qnt_extract_sized(NULL, 0, &bad);
        assert(bad.pixels == NULL);

        size_t sz = 0;
        uint8_t *good = build_synthetic_qnt(9, 7, true, true, false, 999, &sz);
        // Truncated buffer
        memset(&bad, 0, sizeof(bad));
        qnt_extract_sized(good, sz - 5, &bad);
        assert(bad.pixels == NULL);

        // Corrupt pixel zlib payload
        good[52 + 4] ^= 0xFF;
        memset(&bad, 0, sizeof(bad));
        qnt_extract_sized(good, sz, &bad);
        assert(bad.pixels == NULL);
        free(good);

        // Corrupt alpha zlib payload (must free rgba cleanly!)
        good = build_synthetic_qnt(9, 7, true, true, false, 1001, &sz);
        good[sz - 2] ^= 0xFF;
        memset(&bad, 0, sizeof(bad));
        qnt_extract_sized(good, sz, &bad);
        assert(bad.pixels == NULL);
        free(good);

        // Zero width / zero height
        uint8_t hdr[52] = {0};
        hdr[0] = 'Q'; hdr[1] = 'N'; hdr[2] = 'T';
        LittleEndian_putDW(hdr, 4, 1);
        LittleEndian_putDW(hdr, 8, 52);
        LittleEndian_putDW(hdr, 20, 0);
        LittleEndian_putDW(hdr, 24, 10);
        memset(&bad, 0, sizeof(bad));
        qnt_extract_sized(hdr, sizeof(hdr), &bad);
        assert(bad.pixels == NULL);
    }

    printf("QNT_SINGLE_BUFFER_BIT_EXACT_OK\n");
    return 0;
}
""",
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wextra", "-Werror",
                    f"-I{LIBSYS4_INC}", f"-I{LIBSYS4_SRC}",
                    str(test_c),
                    str(LIBSYS4_SRC / "qnt.c"),
                    str(LIBSYS4_SRC / "zlib.c"),
                    str(LIBSYS4_SRC / "system.c"),
                    "-lz", "-lpthread", "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("QNT_SINGLE_BUFFER_BIT_EXACT_OK", res.stdout)

    def test_gsave_read_comments_only_v7_v8_v9_and_corrupt(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            test_c = tmp_path / "test_gsave_comments.c"
            exe = tmp_path / "test_gsave_comments"

            test_c.write_text(
                r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/little_endian.h"
#include "system4/savefile.h"
#include "system4/string.h"

static struct gsave *make_sample_gsave(int version, const char *key, const char *group, int nr_comments) {
    struct gsave *gs = gsave_create(version, key, 64, group);
    gsave_add_globals_record(gs, 2);
    gs->globals[0].name = xstrdup("g_gold");
    gs->globals[0].type = AIN_INT;
    gs->globals[0].value = 123456;
    gs->globals[1].name = xstrdup("g_hero");
    gs->globals[1].type = AIN_STRING;
    gs->globals[1].value = gsave_add_string(gs, make_string("Rance", 5));

    if (nr_comments > 0) {
        gs->nr_comments = nr_comments;
        gs->comments = xcalloc((size_t)nr_comments, sizeof(struct string *));
        gs->comments[0] = make_string("Chapter 3 - Castle", 18);
        if (nr_comments > 1)
            gs->comments[1] = make_string("", 0);
        if (nr_comments > 2)
            gs->comments[2] = make_string("Turn 42 / HP 999", 16);
    }
    return gs;
}

static void write_gsave_file(struct gsave *gs, const char *path) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    enum savefile_error err = gsave_write_and_free(gs, fp, false, 1);
    assert(err == SAVEFILE_SUCCESS);
    assert(fclose(fp) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *dir = argv[1];
    char p_v7[512], p_v8_comments[512], p_v8_empty[512], p_v9_comments[512];
    snprintf(p_v7, sizeof(p_v7), "%s/v7.asd", dir);
    snprintf(p_v8_comments, sizeof(p_v8_comments), "%s/v8_comments.asd", dir);
    snprintf(p_v8_empty, sizeof(p_v8_empty), "%s/v8_empty.asd", dir);
    snprintf(p_v9_comments, sizeof(p_v9_comments), "%s/v9_comments.asd", dir);

    write_gsave_file(make_sample_gsave(7, "GameKey7", "Grp7", 0), p_v7);
    write_gsave_file(make_sample_gsave(8, "GameKey8", "Grp8", 3), p_v8_comments);
    write_gsave_file(make_sample_gsave(8, "GameKey8Empty", "Grp8E", 0), p_v8_empty);
    write_gsave_file(make_sample_gsave(9, "GameKey9", "Grp9", 2), p_v9_comments);

    // 1. v7 save (no comments)
    {
        enum savefile_error e1 = SAVEFILE_INVALID, e2 = SAVEFILE_INVALID;
        struct gsave *full = gsave_read(p_v7, &e1);
        struct gsave *fast = gsave_read_comments_only(p_v7, &e2);
        assert(full && fast && e1 == SAVEFILE_SUCCESS && e2 == SAVEFILE_SUCCESS);
        assert(fast->version == full->version && fast->version == 7);
        assert(strcmp(fast->key, full->key) == 0);
        assert(strcmp(fast->group, full->group) == 0);
        assert(fast->nr_comments == 0 && fast->comments == NULL);
        // Body must NOT have been parsed/allocated
        assert(fast->records == NULL && fast->nr_records == 0);
        assert(fast->globals == NULL && fast->nr_globals == 0);
        assert(fast->strings == NULL && fast->nr_strings == 0);
        assert(fast->arrays == NULL && fast->nr_arrays == 0);
        assert(fast->keyvals == NULL && fast->nr_keyvals == 0);
        assert(fast->struct_defs == NULL && fast->nr_struct_defs == 0);
        gsave_free(full);
        gsave_free(fast);
    }

    // 2. v8 save WITH comments
    {
        enum savefile_error e1 = SAVEFILE_INVALID, e2 = SAVEFILE_INVALID;
        struct gsave *full = gsave_read(p_v8_comments, &e1);
        struct gsave *fast = gsave_read_comments_only(p_v8_comments, &e2);
        assert(full && fast && e1 == SAVEFILE_SUCCESS && e2 == SAVEFILE_SUCCESS);
        assert(fast->version == 8);
        assert(strcmp(fast->key, full->key) == 0);
        assert(strcmp(fast->group, full->group) == 0);
        assert(fast->nr_comments == full->nr_comments && fast->nr_comments == 3);
        for (int i = 0; i < full->nr_comments; i++) {
            assert(fast->comments[i]->size == full->comments[i]->size);
            assert(memcmp(fast->comments[i]->text, full->comments[i]->text, (size_t)full->comments[i]->size) == 0);
        }
        assert(fast->records == NULL && fast->globals == NULL && fast->strings == NULL && fast->arrays == NULL);
        gsave_free(full);
        gsave_free(fast);
    }

    // 3. v8 save with nr_comments == 0
    {
        enum savefile_error e2 = SAVEFILE_INVALID;
        struct gsave *fast = gsave_read_comments_only(p_v8_empty, &e2);
        assert(fast && e2 == SAVEFILE_SUCCESS);
        assert(fast->version == 8 && fast->nr_comments == 0 && fast->comments == NULL);
        assert(strcmp(fast->key, "GameKey8Empty") == 0 && strcmp(fast->group, "Grp8E") == 0);
        assert(fast->records == NULL && fast->globals == NULL);
        gsave_free(fast);
    }

    // 4. Prove body is truly skipped: corrupt the globals/records payload in a v9 buffer
    //    (between records_offset and comments_offset) and verify gsave_parse fails while
    //    gsave_parse_comments_only succeeds and returns the exact comments!
    {
        enum savefile_error err = SAVEFILE_INVALID;
        struct savefile *sf = savefile_read(p_v9_comments, &err);
        assert(sf && err == SAVEFILE_SUCCESS);

        // Locate records_offset and comments_offset from header:
        // key\0 + uk1(4) + version(4) + uk2(4) + nr_ain_globals(4) + rec_off(4) + ... + comments_off(4)
        size_t klen = strlen((const char *)sf->buf) + 1;
        size_t rec_off = (size_t)LittleEndian_getDW(sf->buf, klen + 16);
        size_t com_off = (size_t)LittleEndian_getDW(sf->buf, klen + 56);
        assert(com_off > rec_off + 8 && com_off < sf->len);

        // Overwrite body between rec_off and com_off with garbage 0xFF
        memset(sf->buf + rec_off, 0xFF, com_off - rec_off);

        struct gsave *gs_full = xcalloc(1, sizeof(struct gsave));
        assert(gsave_parse(sf->buf, sf->len, gs_full) == SAVEFILE_INVALID);
        gsave_free(gs_full);

        struct gsave *gs_fast = xcalloc(1, sizeof(struct gsave));
        assert(gsave_parse_comments_only(sf->buf, sf->len, gs_fast) == SAVEFILE_SUCCESS);
        assert(gs_fast->version == 9);
        assert(strcmp(gs_fast->key, "GameKey9") == 0);
        assert(strcmp(gs_fast->group, "Grp9") == 0);
        assert(gs_fast->nr_comments == 2);
        assert(strcmp(gs_fast->comments[0]->text, "Chapter 3 - Castle") == 0);
        assert(gs_fast->comments[1]->size == 0);
        gsave_free(gs_fast);

        // 5. Corrupt comments section (truncated comment payload) must fail cleanly
        struct gsave *gs_trunc = xcalloc(1, sizeof(struct gsave));
        assert(gsave_parse_comments_only(sf->buf, sf->len - 4, gs_trunc) == SAVEFILE_INVALID);
        gsave_free(gs_trunc);

        // 6. Corrupt comments_offset pointing inside header must fail cleanly
        LittleEndian_putDW(sf->buf, klen + 56, 4);
        struct gsave *gs_badoff = xcalloc(1, sizeof(struct gsave));
        assert(gsave_parse_comments_only(sf->buf, sf->len, gs_badoff) == SAVEFILE_INVALID);
        gsave_free(gs_badoff);

        savefile_free(sf);
    }

    printf("GSAVE_COMMENTS_ONLY_OK\n");
    return 0;
}
""",
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wextra", "-Werror",
                    f"-I{LIBSYS4_INC}", f"-I{LIBSYS4_SRC}",
                    str(test_c),
                    str(LIBSYS4_SRC / "savefile.c"),
                    str(LIBSYS4_SRC / "zlib.c"),
                    str(LIBSYS4_SRC / "buffer.c"),
                    str(LIBSYS4_SRC / "string.c"),
                    str(LIBSYS4_SRC / "file.c"),
                    str(LIBSYS4_SRC / "system.c"),
                    str(LIBSYS4_SRC / "mt19937int.c"),
                    str(LIBSYS4_SRC / "utfsjis.c"),
                    "-lz", "-lpthread", "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe), str(tmp_path)], capture_output=True, text=True, check=True)
            self.assertIn("GSAVE_COMMENTS_ONLY_OK", res.stdout)

    def test_quicksave_zlib_wire_compat_and_fast_png_thumbnail(self):
        # Source-level check that quicksave.c switched to libsys4 zlib_compress/zlib_decompress_exact & ALCG_PNG_FAST
        qs_src = (ROOT / "src/quicksave.c").read_text(encoding="utf-8")
        self.assertIn("zlib_compress(comp, dest_bound, raw, raw_size, ZLIB_BEST_SPEED)", qs_src)
        self.assertIn("zlib_decompress_exact(raw, raw_size, file_buf + pos, comp_size)", qs_src)
        self.assertIn("ALCG_PNG_FAST", qs_src)
        self.assertNotIn("compress2(", qs_src)
        self.assertNotIn("uncompress(", qs_src)

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            test_c = tmp_path / "test_qs_zlib_png.c"
            exe = tmp_path / "test_qs_zlib_png"
            fast_png = tmp_path / "thumb_fast.png"
            std_png = tmp_path / "thumb_std.png"

            test_c.write_text(
                r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/png.h"
#include "system4/zlib.h"

static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void verify_png_structure_and_pixels(const char *path, int w, int h, const uint8_t *expected_rgba) {
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    assert(fseek(fp, 0, SEEK_END) == 0);
    long fsz = ftell(fp);
    assert(fsz > 33);
    assert(fseek(fp, 0, SEEK_SET) == 0);
    uint8_t *buf = xmalloc((size_t)fsz);
    assert(fread(buf, 1, (size_t)fsz, fp) == (size_t)fsz);
    fclose(fp);

    // Verify 8-byte PNG signature
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    assert(memcmp(buf, sig, 8) == 0);

    // Walk chunks: must see IHDR (matching w, h, 8-bit RGBA), >=1 IDAT, and terminating IEND
    bool saw_ihdr = false, saw_idat = false, saw_iend = false;
    size_t pos = 8;
    while (pos + 12 <= (size_t)fsz) {
        uint32_t clen = read_be32(buf + pos);
        const char *ctype = (const char *)(buf + pos + 4);
        assert(pos + 12 + (size_t)clen <= (size_t)fsz);
        if (memcmp(ctype, "IHDR", 4) == 0) {
            assert(!saw_ihdr && clen == 13);
            assert((int)read_be32(buf + pos + 8) == w);
            assert((int)read_be32(buf + pos + 12) == h);
            assert(buf[pos + 16] == 8); // bit depth
            assert(buf[pos + 17] == 6); // RGBA
            saw_ihdr = true;
        } else if (memcmp(ctype, "IDAT", 4) == 0) {
            assert(saw_ihdr && clen > 0);
            saw_idat = true;
        } else if (memcmp(ctype, "IEND", 4) == 0) {
            assert(clen == 0);
            saw_iend = true;
        }
        pos += 12 + (size_t)clen;
    }
    assert(pos == (size_t)fsz);
    assert(saw_ihdr && saw_idat && saw_iend);

    // Round-trip decode via libsys4 png_cg_extract and verify pixel-exact match
    struct cg dec;
    memset(&dec, 0, sizeof(dec));
    png_cg_extract(buf, (size_t)fsz, &dec);
    assert(dec.pixels != NULL);
    assert(dec.metrics.w == w && dec.metrics.h == h);
    assert(memcmp(dec.pixels, expected_rgba, (size_t)w * (size_t)h * 4) == 0);
    free(dec.pixels);
    free(buf);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *fast_path = argv[1];
    const char *std_path = argv[2];

    // 1. Wire-compatibility between libsys4 zlib_compress(ZLIB_BEST_SPEED) and standard zlib uncompress()
    //    AND between standard zlib compress2() and libsys4 zlib_decompress_exact()
    const size_t sizes[4] = { 1, 64, 4096, 131072 };
    for (int s = 0; s < 4; s++) {
        size_t n = sizes[s];
        uint8_t *raw = xmalloc(n);
        for (size_t i = 0; i < n; i++)
            raw[i] = (uint8_t)((i * 13 + (i >> 4) * 7) & 0xff);

        // libsys4 compress -> standard zlib uncompress
        size_t bound = zlib_compress_bound(n);
        uint8_t *comp = xmalloc(bound);
        size_t clen = zlib_compress(comp, bound, raw, n, ZLIB_BEST_SPEED);
        assert(clen > 0);
        // Valid RFC 1950 zlib header check: (CMF * 256 + FLG) % 31 == 0 and CM == 8
        assert((comp[0] & 0x0F) == 8);
        assert((((unsigned)comp[0] << 8) | comp[1]) % 31 == 0);

        uint8_t *out = xmalloc(n);
        uLongf out_len = (uLongf)n;
        assert(uncompress(out, &out_len, comp, (uLong)clen) == Z_OK);
        assert(out_len == n && memcmp(out, raw, n) == 0);

        // standard zlib compress2 -> libsys4 zlib_decompress_exact
        uLongf zlen = compressBound((uLong)n);
        uint8_t *zcomp = xmalloc((size_t)zlen);
        assert(compress2(zcomp, &zlen, raw, (uLong)n, Z_BEST_COMPRESSION) == Z_OK);
        memset(out, 0, n);
        assert(zlib_decompress_exact(out, n, zcomp, (size_t)zlen));
        assert(memcmp(out, raw, n) == 0);

        free(zcomp);
        free(out);
        free(comp);
        free(raw);
    }

    // 2. Fast PNG thumbnail write & round-trip pixel verification (320x180)
    int w = 320, h = 180;
    uint8_t *rgba = xmalloc((size_t)w * (size_t)h * 4);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            size_t off = ((size_t)y * (size_t)w + (size_t)x) * 4;
            rgba[off + 0] = (uint8_t)((x * 255) / w);
            rgba[off + 1] = (uint8_t)((y * 255) / h);
            rgba[off + 2] = (uint8_t)(((x ^ y) * 5) & 0xff);
            rgba[off + 3] = 0xFF;
        }
    }
    struct cg cg = {
        .type = ALCG_PNG,
        .metrics = { .w = w, .h = h, .bpp = 24, .has_pixel = true, .has_alpha = true },
        .pixels = rgba,
    };

    FILE *fp_fast = fopen(fast_path, "wb");
    assert(fp_fast != NULL);
    assert(png_cg_write_fast(&cg, fp_fast) == 1);
    assert(fclose(fp_fast) == 0);

    FILE *fp_std = fopen(std_path, "wb");
    assert(fp_std != NULL);
    assert(png_cg_write(&cg, fp_std) == 1);
    assert(fclose(fp_std) == 0);

    verify_png_structure_and_pixels(fast_path, w, h, rgba);
    verify_png_structure_and_pixels(std_path, w, h, rgba);

    free(rgba);
    printf("QUICKSAVE_ZLIB_AND_FAST_PNG_OK\n");
    return 0;
}
""",
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wextra", "-Werror",
                    f"-I{LIBSYS4_INC}", f"-I{LIBSYS4_SRC}",
                    str(test_c),
                    str(LIBSYS4_SRC / "png.c"),
                    str(LIBSYS4_SRC / "zlib.c"),
                    str(LIBSYS4_SRC / "buffer.c"),
                    str(LIBSYS4_SRC / "file.c"),
                    str(LIBSYS4_SRC / "string.c"),
                    str(LIBSYS4_SRC / "utfsjis.c"),
                    str(LIBSYS4_SRC / "system.c"),
                    *pkg_flags("libpng"),
                    "-lz", "-lpthread", "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe), str(fast_png), str(std_png)], capture_output=True, text=True, check=True)
            self.assertIn("QUICKSAVE_ZLIB_AND_FAST_PNG_OK", res.stdout)

    def test_vm_safepoint_irq_bitmask_and_v12_hll_cache(self):
        # 1. Verify vm.c safepoint structure (no per-instruction cross-TU pending calls in vm_execute)
        vm_src = (ROOT / "src/vm.c").read_text(encoding="utf-8")
        vm_exec_start = vm_src.index("static void vm_execute(void)")
        vm_exec_end = vm_src.index("static void call_global_destructors(void)")
        vm_exec_body = vm_src[vm_exec_start:vm_exec_end]
        self.assertIn("vm_interrupt_flags", vm_exec_body)
        self.assertIn("vm_safepoint_table[opcode]", vm_exec_body)
        self.assertNotIn("quicksave_has_pending_request", vm_exec_body)
        self.assertNotIn("screenshot_has_pending_request", vm_exec_body)

        # Extract enum vm_safepoint_kind + vm_safepoint_table from vm.c to test every entry in C
        sp_start = vm_src.index("enum vm_safepoint_kind {")
        sp_end = vm_src.index("static bool vm_service_interrupts(void)")
        sp_snippet = vm_src[sp_start:sp_end]
        # Strip any __attribute__((noinline)) preprocessor lines trailing at the end of sp_snippet
        attr_pos = sp_snippet.find("#if defined(__GNUC__)")
        if attr_pos != -1:
            sp_snippet = sp_snippet[:attr_pos]

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            test_c = tmp_path / "test_vm_irq_and_v12.c"
            exe = tmp_path / "test_vm_irq_and_v12"

            test_c.write_text(
                f"""
#define VM_PRIVATE
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/instructions.h"
#include "system4/string.h"
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "vm/v12.h"
#include "xsystem4.h"

{sp_snippet}

atomic_uint vm_interrupt_flags = 0;

// Minimal VM runtime for testing real vm_v12.c v12_hll_call() end-to-end
struct config config;
struct ain *ain = NULL;
static union vm_value g_stack[256];
union vm_value *stack = g_stack;
int32_t stack_ptr = 0;
struct function_call call_stack[4096];
int32_t call_stack_ptr = 0;
size_t instr_ptr = 0;
bool dg_callbegin_pending = false;
bool game_rance10 = false;
static int g_last_syscall = -1;

_Noreturn void _vm_error(const char *fmt, ...) {{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\\n");
    va_end(ap);
    abort();
}}
union vm_value stack_pop(void) {{ assert(stack_ptr > 0); return stack[--stack_ptr]; }}
union vm_value stack_peek(int n) {{ assert(stack_ptr > n); return stack[stack_ptr - 1 - n]; }}
void vm_stack_ensure(size_t needed) {{ (void)needed; }}
void vm_call(int fno, int sp) {{ (void)fno; (void)sp; abort(); }}
void vm_system_call(int code) {{ g_last_syscall = code; }}
void vm_delegate_on_remove(struct page *p, int idx) {{ (void)p; (void)idx; }}
int vm_capture_environment(int fno) {{ (void)fno; return -1; }}
union vm_value vm_copy(union vm_value v, enum ain_data_type t) {{
    if (t == AIN_STRING && v.i > 0) heap_ref(v.i);
    return v;
}}
int vm_copy_page(int src) {{ (void)src; abort(); }}
const char *display_sjis0(const char *s) {{ return s ? s : ""; }}
void log_message(const char *log, const char *fmt, ...) {{ (void)log; (void)fmt; }}
char *savedir_path(const char *p) {{ return xstrdup(p ? p : ""); }}
int write_group_save_comment(const char *k, const char *f, const struct string *l) {{ (void)k; (void)f; (void)l; return 0; }}
int read_group_save_comment(const char *k, const char *f, struct string **l) {{ (void)k; (void)f; (void)l; return 0; }}
int serialize_structs(const char *f, struct page *p, bool s) {{ (void)f; (void)p; (void)s; return 0; }}
int deserialize_structs(const char *f, struct page *p, bool s) {{ (void)f; (void)p; (void)s; return 0; }}
int write_serialize_struct_comment(const char *f, const struct string *c, bool s) {{ (void)f; (void)c; (void)s; return 0; }}
int read_serialize_struct_comment(const char *f, struct string **c, bool s) {{ (void)f; (void)c; (void)s; return 0; }}
uint32_t SDL_GetTicks(void) {{ return 1234; }}

static void *irq_stress_worker(void *arg) {{
    unsigned bit = (unsigned)(uintptr_t)arg;
    for (int i = 0; i < 50000; i++) {{
        vm_irq_set(bit);
        assert((atomic_load_explicit(&vm_interrupt_flags, memory_order_acquire) & bit) != 0);
        vm_irq_clear(bit);
        assert((atomic_load_explicit(&vm_interrupt_flags, memory_order_acquire) & bit) == 0);
    }}
    return NULL;
}}

static void test_irq_bitmask_and_safepoint_table(void) {{
    // Concurrent independent bit set/clear across 3 threads
    atomic_store(&vm_interrupt_flags, 0);
    pthread_t t[3];
    unsigned bits[3] = {{ VM_IRQ_RESET, VM_IRQ_QUICKSAVE, VM_IRQ_SCREENSHOT }};
    for (int i = 0; i < 3; i++)
        assert(pthread_create(&t[i], NULL, irq_stress_worker, (void *)(uintptr_t)bits[i]) == 0);
    for (int i = 0; i < 3; i++)
        assert(pthread_join(t[i], NULL) == 0);
    assert(atomic_load(&vm_interrupt_flags) == 0);

    // Safepoint table classification verification
    assert(vm_safepoint_table[CALLFUNC] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[CALLFUNC2] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[CALLMETHOD] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[CALLHLL] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[CALLSYS] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[CALLONJUMP] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[SJUMP] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[_MSG] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[RETURN] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[ENDFUNC] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[S_MOD] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[DG_CALL] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[SH_STRUCTREF_CALLMETHOD_NO_PARAM] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[SH_STRUCTREF2_CALLMETHOD_NO_PARAM] == VM_SP_ALWAYS);
    assert(vm_safepoint_table[THISCALLMETHOD_NOPARAM] == VM_SP_ALWAYS);

    assert(vm_safepoint_table[JUMP] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[IFZ] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[IFNZ] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[SWITCH] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[STRSWITCH] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[SH_IF_LOC_LT_IMM] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[SH_IF_LOC_GE_IMM] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[SH_IF_STRUCTREF_Z] == VM_SP_BACKEDGE);
    assert(vm_safepoint_table[SH_IF_SREF_NE_STR0] == VM_SP_BACKEDGE);

    assert(vm_safepoint_table[PUSH] == VM_SP_NONE);
    assert(vm_safepoint_table[ADD] == VM_SP_NONE);
    assert(vm_safepoint_table[SH_LOCALREF] == VM_SP_NONE);
    assert(vm_safepoint_table[ASSIGN] == VM_SP_NONE);
}}

static struct ain_hll_function make_fn(const char *name, int nargs, enum ain_data_type a0, enum ain_data_type a1) {{
    struct ain_hll_function f;
    memset(&f, 0, sizeof(f));
    f.name = xstrdup(name);
    f.nr_arguments = nargs;
    if (nargs > 0) {{
        f.arguments = xcalloc((size_t)nargs, sizeof(struct ain_hll_argument));
        f.arguments[0].type = (struct ain_type){{ .data = a0, .struc = -1 }};
        if (nargs > 1)
            f.arguments[1].type = (struct ain_type){{ .data = a1, .struc = -1 }};
    }}
    return f;
}}

static void test_v12_hll_cache(void) {{
    heap_init();
    heap[0].ref = 1;
    heap_set_page(0, alloc_page(GLOBAL_PAGE, 0, 4));
    heap[0].page->values[0].i = 255;
    heap[0].page->values[1].f = 3.5f;

    // AIN #1: libraries in order [Array, String, Delegate, Int, Float, system]
    struct ain *a1 = ain_new(12, 0);
    a1->nr_libraries = 6;
    a1->libraries = xcalloc(6, sizeof(struct ain_library));

    a1->libraries[0].name = xstrdup("Array");
    a1->libraries[0].nr_functions = 3;
    a1->libraries[0].functions = xcalloc(3, sizeof(struct ain_hll_function));
    a1->libraries[0].functions[0] = make_fn("PushBack", 2, AIN_REF_ARRAY, AIN_HLL_PARAM);
    a1->libraries[0].functions[1] = make_fn("Numof", 1, AIN_REF_ARRAY, AIN_VOID);
    a1->libraries[0].functions[2] = make_fn("Empty", 1, AIN_REF_ARRAY, AIN_VOID);

    a1->libraries[1].name = xstrdup("String");
    a1->libraries[1].nr_functions = 4;
    a1->libraries[1].functions = xcalloc(4, sizeof(struct ain_hll_function));
    a1->libraries[1].functions[0] = make_fn("LengthByte", 1, AIN_REF_STRING, AIN_VOID);
    a1->libraries[1].functions[1] = make_fn("ToUpper", 1, AIN_REF_STRING, AIN_VOID);
    a1->libraries[1].functions[2] = make_fn("Int", 1, AIN_REF_STRING, AIN_VOID);
    a1->libraries[1].functions[3] = make_fn("EndsWith", 2, AIN_REF_STRING, AIN_STRING);

    a1->libraries[2].name = xstrdup("Delegate");
    a1->libraries[2].nr_functions = 3;
    a1->libraries[2].functions = xcalloc(3, sizeof(struct ain_hll_function));
    a1->libraries[2].functions[0] = make_fn("Numof", 1, AIN_DELEGATE, AIN_VOID);
    a1->libraries[2].functions[1] = make_fn("Add", 2, AIN_DELEGATE, AIN_HLL_FUNC);
    a1->libraries[2].functions[2] = make_fn("Clear", 1, AIN_DELEGATE, AIN_VOID);

    a1->libraries[3].name = xstrdup("Int");
    a1->libraries[3].nr_functions = 3;
    a1->libraries[3].functions = xcalloc(3, sizeof(struct ain_hll_function));
    a1->libraries[3].functions[0] = make_fn("ToHexString", 1, AIN_REF_INT, AIN_VOID);
    a1->libraries[3].functions[1] = make_fn("ToLowerHexString", 1, AIN_REF_INT, AIN_VOID);
    a1->libraries[3].functions[2] = make_fn("UnknownIntMethod", 1, AIN_REF_INT, AIN_VOID);

    a1->libraries[4].name = xstrdup("Float");
    a1->libraries[4].nr_functions = 2;
    a1->libraries[4].functions = xcalloc(2, sizeof(struct ain_hll_function));
    a1->libraries[4].functions[0] = make_fn("ToString", 2, AIN_REF_FLOAT, AIN_INT);
    a1->libraries[4].functions[1] = make_fn("UnknownFloatMethod", 1, AIN_REF_FLOAT, AIN_VOID);

    a1->libraries[5].name = xstrdup("system");
    a1->libraries[5].nr_functions = 3;
    a1->libraries[5].functions = xcalloc(3, sizeof(struct ain_hll_function));
    a1->libraries[5].functions[0] = make_fn("GetTime", 0, AIN_VOID, AIN_VOID);
    a1->libraries[5].functions[1] = make_fn("PeekAll", 0, AIN_VOID, AIN_VOID);
    a1->libraries[5].functions[2] = make_fn("ExistSaveFile", 0, AIN_VOID, AIN_VOID);

    ain = a1;

    // Exercise Array
    struct ain_type int_t = {{ .data = AIN_INT, .struc = -1 }};
    int arr_slot = heap_alloc_page(v12_array_new(&int_t, 0, false));
    stack_push(arr_slot);
    assert(v12_hll_call(0, 2, AIN_INT) && stack_pop().i == 1); // Empty == 1
    stack_push(arr_slot); stack_push(42);
    assert(v12_hll_call(0, 0, AIN_INT)); // PushBack(42)
    stack_push(arr_slot);
    assert(v12_hll_call(0, 1, AIN_INT) && stack_pop().i == 1); // Numof == 1

    // Exercise String
    int str_slot = heap_alloc_string(make_string("ab42", 4));
    stack_push(str_slot);
    assert(v12_hll_call(1, 0, 0) && stack_pop().i == 4); // LengthByte
    stack_push(str_slot);
    assert(v12_hll_call(1, 1, 0)); // ToUpper -> "AB42"
    int up_slot = stack_pop().i;
    assert(strcmp(heap_get_string(up_slot)->text, "AB42") == 0);
    heap_unref(up_slot);
    int suf_slot = heap_alloc_string(make_string("42", 2));
    stack_push(str_slot); stack_push(suf_slot);
    assert(v12_hll_call(1, 3, 0) && stack_pop().i == 1); // EndsWith("42") == 1

    // Exercise Delegate
    int dg_slot = heap_alloc_page(alloc_page(DELEGATE_PAGE, 0, 0));
    stack_push(dg_slot);
    assert(v12_hll_call(2, 0, 0) && stack_pop().i == 0); // Numof == 0
    stack_push(dg_slot); stack_push(-1); stack_push(7);
    assert(v12_hll_call(2, 1, 0)); // Add(-1, 7)
    stack_push(dg_slot);
    assert(v12_hll_call(2, 0, 0) && stack_pop().i == 1); // Numof == 1
    stack_push(dg_slot);
    assert(v12_hll_call(2, 2, 0)); // Clear
    stack_push(dg_slot);
    assert(v12_hll_call(2, 0, 0) && stack_pop().i == 0);

    // Exercise Int (known + unknown)
    stack_push(0); stack_push(0); // global[0] == 255
    assert(v12_hll_call(3, 0, 0));
    int hex_slot = stack_pop().i;
    assert(strcmp(heap_get_string(hex_slot)->text, "FF") == 0);
    heap_unref(hex_slot);
    stack_push(0); stack_push(0);
    assert(v12_hll_call(3, 1, 0));
    int lhex_slot = stack_pop().i;
    assert(strcmp(heap_get_string(lhex_slot)->text, "ff") == 0);
    heap_unref(lhex_slot);
    int sp_before = stack_ptr;
    assert(!v12_hll_call(3, 2, 0)); // UnknownIntMethod returns false cleanly
    assert(stack_ptr == sp_before);

    // Exercise Float (known + unknown)
    stack_push(0); stack_push(1); stack_push(2); // global[1] == 3.5f, decimal=2
    assert(v12_hll_call(4, 0, 0));
    int flt_slot = stack_pop().i;
    assert(strcmp(heap_get_string(flt_slot)->text, "3.50") == 0);
    heap_unref(flt_slot);
    assert(!v12_hll_call(4, 1, 0));

    // Exercise system (resolved syscall + special cases)
    g_last_syscall = -1;
    assert(v12_hll_call(5, 0, 0) && g_last_syscall == SYS_GET_TIME);
    assert(v12_hll_call(5, 1, 0) && g_last_syscall == SYS_PEEK);
    assert(v12_hll_call(5, 2, 0) && g_last_syscall == SYS_EXISTS_SAVE_FILE);

    // Swap to a SECOND AIN with completely different library/function indices (multi-game launch!)
    struct ain *a2 = ain_new(12, 0);
    a2->nr_libraries = 2;
    a2->libraries = xcalloc(2, sizeof(struct ain_library));
    a2->libraries[0].name = xstrdup("String");
    a2->libraries[0].nr_functions = 2;
    a2->libraries[0].functions = xcalloc(2, sizeof(struct ain_hll_function));
    a2->libraries[0].functions[0] = make_fn("Int", 1, AIN_REF_STRING, AIN_VOID);
    a2->libraries[0].functions[1] = make_fn("ToLower", 1, AIN_REF_STRING, AIN_VOID);
    a2->libraries[1].name = xstrdup("system");
    a2->libraries[1].nr_functions = 1;
    a2->libraries[1].functions = xcalloc(1, sizeof(struct ain_hll_function));
    a2->libraries[1].functions[0] = make_fn("GetGameName", 0, AIN_VOID, AIN_VOID);

    ain = a2;
    int num_slot = heap_alloc_string(make_string("789", 3));
    stack_push(num_slot);
    assert(v12_hll_call(0, 0, 0) && stack_pop().i == 789);
    int mix_slot = heap_alloc_string(make_string("XyZ", 3));
    stack_push(mix_slot);
    assert(v12_hll_call(0, 1, 0));
    int low_slot = stack_pop().i;
    assert(strcmp(heap_get_string(low_slot)->text, "xyz") == 0);
    heap_unref(low_slot);
    g_last_syscall = -1;
    assert(v12_hll_call(1, 0, 0) && g_last_syscall == SYS_GET_GAME_NAME);

    v12_reset_caches();
    ain_free(a1);
    ain_free(a2);
}}

int main(void) {{
    test_irq_bitmask_and_safepoint_table();
    test_v12_hll_cache();
    printf("VM_IRQ_AND_V12_HLL_CACHE_OK\\n");
    return 0;
}}
""",
                encoding="utf-8",
            )

            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-O2", "-Wall", "-Wno-unused-parameter",
                    f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{LIBSYS4_INC}",
                    *pkg_cflags("sdl2"),
                    str(test_c),
                    str(ROOT / "src/vm_v12.c"),
                    str(ROOT / "src/heap.c"),
                    str(ROOT / "src/page.c"),
                    str(LIBSYS4_SRC / "ain.c"),
                    str(LIBSYS4_SRC / "buffer.c"),
                    str(LIBSYS4_SRC / "file.c"),
                    str(LIBSYS4_SRC / "hashtable.c"),
                    str(LIBSYS4_SRC / "instructions.c"),
                    str(LIBSYS4_SRC / "mt19937int.c"),
                    str(LIBSYS4_SRC / "string.c"),
                    str(LIBSYS4_SRC / "system.c"),
                    str(LIBSYS4_SRC / "utfsjis.c"),
                    str(LIBSYS4_SRC / "zlib.c"),
                    "-lz", "-lm", "-lpthread", "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("VM_IRQ_AND_V12_HLL_CACHE_OK", res.stdout)


if __name__ == "__main__":
    unittest.main()
