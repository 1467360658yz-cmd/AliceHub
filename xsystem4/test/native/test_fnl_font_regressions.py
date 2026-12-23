"""Real-C regression tests for xsystem4/src/font_fnl.c.

Verifies:
1. Corrupted smaller .fnl bitmap faces with oversized patched kanji glyphs
   (such as Tsuma3SO_JunaiFont.fnl / Tsuma3SO_NetorareFont.fnl) are detected
   and skipped in favor of clean high-resolution face(s).
2. Sizes originally supplied by skipped corrupted faces (e.g. 30, 36, 40, 44)
   remain available at exact target size via fractional area-box downscaling
   from the largest clean face, with matching size_char() and glyph.advance.
3. Exact size ties (e.g. 48/1 vs 96/2 vs 192/4 vs 384/8) prefer higher integer
   supersampling denominators for smooth anti-aliasing on both clean and
   filtered .fnl libraries.
4. Clean .fnl fonts keep every face, all-corrupted fallback keeps faces instead
   of producing an empty font, and ALICEHUB_OHOS/ALICEHUB_IOS fnl_font_free()
   compiles and frees cleanly.
"""

from __future__ import annotations

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[3]
XS4_ROOT = REPO_ROOT / "xsystem4"
LIBSYS4_ROOT = XS4_ROOT / "subprojects" / "libsys4"
LIBSYS4_CORE = [
    LIBSYS4_ROOT / "src" / "buffer.c",
    LIBSYS4_ROOT / "src" / "file.c",
    LIBSYS4_ROOT / "src" / "fnl.c",
    LIBSYS4_ROOT / "src" / "hashtable.c",
    LIBSYS4_ROOT / "src" / "string.c",
    LIBSYS4_ROOT / "src" / "system.c",
    LIBSYS4_ROOT / "src" / "utfsjis.c",
    LIBSYS4_ROOT / "src" / "zlib.c",
]


def _pkg_cflags(pkg: str) -> list[str]:
    out = subprocess.check_output(["pkg-config", "--cflags", pkg], text=True)
    return out.strip().split()


def _compile_and_run(harness_c: str, extra_flags: list[str] | None = None) -> str:
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if not cc:
        raise unittest.SkipTest("No C compiler available")
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        harness = tmp_path / "harness.c"
        harness.write_text(harness_c, encoding="utf-8")
        exe = tmp_path / "test_fnl"
        cmd = [
            cc,
            "-O2",
            "-Wall",
            "-Wextra",
            "-I",
            str(XS4_ROOT / "include"),
            "-I",
            str(XS4_ROOT / "src"),
            "-I",
            str(LIBSYS4_ROOT / "include"),
            *_pkg_cflags("sdl2"),
            *(extra_flags or []),
            str(harness),
            *(str(p) for p in LIBSYS4_CORE),
            "-lz",
            "-lm",
            "-o",
            str(exe),
        ]
        res_c = subprocess.run(cmd, capture_output=True, text=True)
        if res_c.returncode != 0:
            raise AssertionError(
                f"Compile failed ({res_c.returncode}):\n{res_c.stderr}"
            )
        res_r = subprocess.run([str(exe)], capture_output=True, text=True)
        if res_r.returncode != 0:
            raise AssertionError(
                f"Test binary failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}"
            )
        return res_r.stdout


COMMON_HARNESS_PREFIX = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "system4.h"
#include "system4/buffer.h"
#include "system4/fnl.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "xsystem4.h"

bool game_rance7_mg = false;
bool gfx_text_advance_edges = false;
static int g_mock_modifier_font_scale = 100;
int gfx_get_modifier_font_scale(void) { return g_mock_modifier_font_scale; }

struct rmap_cap {
    int w;
    int h;
    uint8_t *px;
};
static struct rmap_cap g_caps[256];
static GLuint g_next_tex = 1;
static int g_fini_calls = 0;

void gfx_init_texture_rmap(Texture *t, int w, int h, uint8_t *pixels) {
    GLuint id = g_next_tex++;
    assert(id < 256);
    g_caps[id].w = w;
    g_caps[id].h = h;
    g_caps[id].px = malloc((size_t)w * (size_t)h);
    assert(g_caps[id].px != NULL);
    memcpy(g_caps[id].px, pixels, (size_t)w * (size_t)h);
    memset(t, 0, sizeof(*t));
    t->handle = id;
    t->w = w;
    t->h = h;
}

void gfx_font_size_fini(struct font_size *fs) {
    if (fs && fs->glyph_table) {
        ht_free_int(fs->glyph_table);
        fs->glyph_table = NULL;
    }
    g_fini_calls++;
}

static void free_caps(void) {
    for (GLuint i = 1; i < g_next_tex; i++) {
        free(g_caps[i].px);
        g_caps[i].px = NULL;
    }
    g_next_tex = 1;
}

#define ALICEHUB_IOS 1
#include "font_fnl.c"

struct synth_glyph {
    uint16_t width;
    uint8_t *comp;
    uint32_t comp_size;
};

struct synth_face {
    uint32_t height;
    uint32_t uk;
    uint32_t nr_glyphs;
    struct synth_glyph *glyphs;
};

static void fill_solid_box_glyph(struct synth_glyph *sg, uint32_t face_h, uint16_t w,
                                 uint32_t y0, uint32_t y1, uint32_t x0, uint32_t x1) {
    sg->width = w;
    uint32_t stride_bytes = ((w + 31u) / 32u) * 4u;
    if (stride_bytes == 0)
        stride_bytes = 4u;
    size_t raw_sz = (size_t)stride_bytes * (size_t)face_h;
    uint8_t *raw = calloc(1, raw_sz);
    assert(raw != NULL);
    for (uint32_t y = y0; y < y1 && y < face_h; y++) {
        // .fnl stores rows bottom-to-top
        uint32_t raw_row = (face_h - 1u) - y;
        uint8_t *row_ptr = raw + (size_t)raw_row * stride_bytes;
        for (uint32_t x = x0; x < x1 && x < w; x++) {
            row_ptr[x >> 3] |= (uint8_t)(1u << (7u - (x & 7u)));
        }
    }
    uLongf dest_len = compressBound((uLong)raw_sz);
    sg->comp = malloc(dest_len);
    assert(sg->comp != NULL);
    int rc = compress2(sg->comp, &dest_len, raw, (uLong)raw_sz, Z_BEST_SPEED);
    assert(rc == Z_OK);
    sg->comp_size = (uint32_t)dest_len;
    free(raw);
}

static void write_synth_fnl(const char *path, struct synth_face *faces, uint32_t nr_faces) {
    // Compute index size: 4 (nr_fonts) + 4 (nr_faces) + sum(12 + nr_glyphs * 10)
    uint32_t index_size = 8;
    for (uint32_t i = 0; i < nr_faces; i++)
        index_size += 12u + faces[i].nr_glyphs * 10u;

    uint32_t data_cursor = 16u + index_size;
    // Assign offsets
    uint32_t **offsets = calloc(nr_faces, sizeof(uint32_t*));
    for (uint32_t i = 0; i < nr_faces; i++) {
        offsets[i] = calloc(faces[i].nr_glyphs, sizeof(uint32_t));
        for (uint32_t g = 0; g < faces[i].nr_glyphs; g++) {
            if (faces[i].glyphs[g].comp && faces[i].glyphs[g].comp_size > 0) {
                offsets[i][g] = data_cursor;
                data_cursor += faces[i].glyphs[g].comp_size;
            }
        }
    }
    uint32_t total_size = data_cursor;

    struct buffer hdr, idx;
    buffer_init(&hdr, NULL, 0);
    buffer_write_bytes(&hdr, (const uint8_t*)"FNA\0", 4);
    buffer_write_int32(&hdr, 0);
    buffer_write_int32(&hdr, (int32_t)total_size);
    buffer_write_int32(&hdr, (int32_t)index_size);

    buffer_init(&idx, NULL, 0);
    buffer_write_int32(&idx, 1); // nr_fonts = 1
    buffer_write_int32(&idx, (int32_t)nr_faces);
    for (uint32_t i = 0; i < nr_faces; i++) {
        buffer_write_int32(&idx, (int32_t)faces[i].height);
        buffer_write_int32(&idx, (int32_t)faces[i].uk);
        buffer_write_int32(&idx, (int32_t)faces[i].nr_glyphs);
        for (uint32_t g = 0; g < faces[i].nr_glyphs; g++) {
            buffer_write_int16(&idx, (int16_t)faces[i].glyphs[g].width);
            buffer_write_int32(&idx, (int32_t)offsets[i][g]);
            buffer_write_int32(&idx, (int32_t)faces[i].glyphs[g].comp_size);
        }
    }
    assert(idx.index == index_size);

    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(hdr.buf, 1, hdr.index, f) == hdr.index);
    assert(fwrite(idx.buf, 1, idx.index, f) == idx.index);
    for (uint32_t i = 0; i < nr_faces; i++) {
        for (uint32_t g = 0; g < faces[i].nr_glyphs; g++) {
            if (faces[i].glyphs[g].comp && faces[i].glyphs[g].comp_size > 0) {
                assert(fwrite(faces[i].glyphs[g].comp, 1, faces[i].glyphs[g].comp_size, f)
                       == faces[i].glyphs[g].comp_size);
            }
        }
        free(offsets[i]);
    }
    free(offsets);
    free(hdr.buf);
    free(idx.buf);
    fclose(f);
}

static void free_synth_faces(struct synth_face *faces, uint32_t nr_faces) {
    for (uint32_t i = 0; i < nr_faces; i++) {
        for (uint32_t g = 0; g < faces[i].nr_glyphs; g++)
            free(faces[i].glyphs[g].comp);
        free(faces[i].glyphs);
    }
}
"""


class FnlFontRegressionTests(unittest.TestCase):
    def test_corrupted_faces_filtered_and_fractional_downscale_exact(self) -> None:
        harness = COMMON_HARNESS_PREFIX + r"""
int main(void) {
    const unsigned nr_glyphs = 4100;
    const unsigned idx_ren = fnl_char_to_index(0x906c);   // U+4EBA (normal kanji)
    const unsigned idx_de  = fnl_char_to_index(0x9349);   // U+7684
    const unsigned idx_yi  = fnl_char_to_index(0x88ea);   // U+4E00
    const unsigned idx_que = fnl_char_to_index(0x8a6d);   // U+78BA
    const unsigned idx_ya  = fnl_char_to_index(0x889f);   // U+4E9C (kanji start)
    const unsigned idx_zhe = fnl_char_to_index(0x8f91);   // patched kanji slot
    const unsigned idx_tab = fnl_char_to_index('\t');
    assert(idx_ren < nr_glyphs && idx_zhe < nr_glyphs);

    // Build 3 faces mirroring Tsuma3SO_JunaiFont.fnl:
    // Face 0 (h=96):  normal=64, 30 patched kanji oversized at w=96 (1.5x!)
    // Face 1 (h=120): normal=80, 30 patched kanji oversized at w=104 (1.3x!)
    // Face 2 (h=192): clean! normal=128, patched kanji=124 (0.97x)
    struct synth_face faces[3] = {
        { .height = 96,  .uk = 21, .nr_glyphs = nr_glyphs },
        { .height = 120, .uk = 27, .nr_glyphs = nr_glyphs },
        { .height = 192, .uk = 43, .nr_glyphs = nr_glyphs },
    };
    uint16_t norm_w[3] = { 64, 80, 128 };
    uint16_t bad_w[3]  = { 96, 104, 124 };
    for (int fi = 0; fi < 3; fi++) {
        faces[fi].glyphs = calloc(nr_glyphs, sizeof(struct synth_glyph));
        uint32_t h = faces[fi].height;
        uint16_t nw = norm_w[fi];
        // Normal reference kanji
        unsigned refs[5] = { idx_ren, idx_de, idx_yi, idx_que, idx_ya };
        for (int r = 0; r < 5; r++)
            fill_solid_box_glyph(&faces[fi].glyphs[refs[r]], h, nw, h / 4, (h * 3) / 4, 4, nw - 4);
        // 30 patched kanji slots (including idx_zhe)
        uint16_t pw = bad_w[fi];
        fill_solid_box_glyph(&faces[fi].glyphs[idx_zhe], h, pw,
                             fi < 2 ? 0 : h / 4, fi < 2 ? h - 8 : (h * 3) / 4, 4, pw - 4);
        for (unsigned k = 0; k < 30; k++) {
            unsigned slot = idx_ya + 20 + k;
            if (slot == idx_ren || slot == idx_de || slot == idx_yi || slot == idx_que || slot == idx_zhe)
                continue;
            fill_solid_box_glyph(&faces[fi].glyphs[slot], h, pw, h / 4, (h * 3) / 4, 4, pw - 4);
        }
        // Tab glyph
        fill_solid_box_glyph(&faces[fi].glyphs[idx_tab], h, nw / 2, h / 2, h / 2 + 4, 0, 4);
    }

    const char *path = "test_corrupted.fnl";
    write_synth_fnl(path, faces, 3);
    free_synth_faces(faces, 3);

    struct fnl *fnl = fnl_open(path);
    assert(fnl != NULL);
    struct font *base = fnl_font_load(fnl, 0);
    assert(base != NULL);
    struct font_fnl *ff = (struct font_fnl*)base;

    // Only Face 2 (h=192) should survive filtering.
    assert(ff->nr_bitmap_sizes == 1);
    assert(ff->bitmap_sizes[0].face->height == 192);

    // 1. size = 48: exact integer denominator 4 from clean Face 2 (192/4 = 48), NOT corrupted 96/2!
    struct fnl_font_size *fs48 = (struct fnl_font_size*)base->get_size(base, 48.0f);
    assert(fs48 != NULL);
    assert(fabsf(fs48->super.size - 48.0f) < 0.01f);
    assert(fs48->denominator == 4);
    assert(fs48->bitmap_size->face->height == 192);
    float adv_ren48 = base->size_char(&fs48->super, 0x906c);
    float adv_zhe48 = base->size_char(&fs48->super, 0x8f91);
    assert(fabsf(adv_ren48 - 32.0f) < 0.01f);
    assert(fabsf(adv_zhe48 - 31.0f) < 0.01f);

    struct glyph g48 = {0};
    assert(base->get_glyph(&fs48->super, &g48, 0x8f91, FONT_WEIGHT_NORMAL));
    assert(fabsf(g48.advance - adv_zhe48) < 0.01f);
    assert(g48.rect[FONT_WEIGHT_NORMAL].h == 48);
    // Verify top margin [0..11] is blank and middle ink [14..33] is lit (bottom-to-top flip intact!)
    struct rmap_cap *c48 = &g_caps[g48.t[FONT_WEIGHT_NORMAL].handle];
    Rectangle r48 = g48.rect[FONT_WEIGHT_NORMAL];
    assert(c48->px[(r48.y + 2) * c48->w + (r48.x + 15)] == 0);
    assert(c48->px[(r48.y + 24) * c48->w + (r48.x + 15)] == 255);
    assert(c48->px[(r48.y + 45) * c48->w + (r48.x + 15)] == 0);

    // 2. size = 30 (from skipped Face 1: 120/4 = 30): fractional area-box downscale from Face 2 (h=192)!
    struct fnl_font_size *fs30 = (struct fnl_font_size*)base->get_size(base, 30.0f);
    assert(fs30 != NULL);
    assert(fabsf(fs30->super.size - 30.0f) < 0.01f);
    assert(fs30->denominator == 0);
    assert(fs30->bitmap_size->face->height == 192);
    float adv_ren30 = base->size_char(&fs30->super, 0x906c);
    float adv_zhe30 = base->size_char(&fs30->super, 0x8f91);
    assert(fabsf(adv_ren30 - (128.0f * 30.0f / 192.0f)) < 0.01f);
    assert(fabsf(adv_zhe30 - (124.0f * 30.0f / 192.0f)) < 0.01f);

    struct glyph g30 = {0};
    assert(base->get_glyph(&fs30->super, &g30, 0x8f91, FONT_WEIGHT_BOLD));
    assert(fabsf(g30.advance - adv_zhe30) < 0.01f);
    assert(g30.rect[FONT_WEIGHT_BOLD].h == 30);
    assert(g30.rect[FONT_WEIGHT_BOLD].w == (int)ceilf(adv_zhe30));
    struct rmap_cap *c30 = &g_caps[g30.t[FONT_WEIGHT_BOLD].handle];
    Rectangle r30 = g30.rect[FONT_WEIGHT_BOLD];
    assert(c30->px[(r30.y + 1) * c30->w + (r30.x + 10)] == 0);
    assert(c30->px[(r30.y + 15) * c30->w + (r30.x + 10)] == 255);
    assert(c30->px[(r30.y + 28) * c30->w + (r30.x + 10)] == 0);

    // 3. size_char('\t') scaling works in fractional mode too
    float tab30 = base->size_char(&fs30->super, '\t');
    assert(fabsf(tab30 - (64.0f * 30.0f / 192.0f) * 2.88f) < 0.02f);

    // 4. get_actual_size & get_actual_size_round_down
    assert(fabsf(base->get_actual_size(base, 30.0f) - 30.0f) < 0.01f);
    assert(fabsf(base->get_actual_size_round_down(base, 31.0f) - 30.0f) < 0.01f);
    // When smaller than all sizes, round_down falls back to smallest available size (not sizes[0]=192!)
    assert(base->get_actual_size_round_down(base, 2.0f) <= 16.01f);

    fnl_font_free(base);
    assert(g_fini_calls > 0);
    fnl_free(fnl);
    free_caps();
    remove(path);
    puts("CORRUPTED_FILTER_OK");
    return 0;
}
"""
        out = _compile_and_run(harness)
        self.assertEqual(out.strip(), "CORRUPTED_FILTER_OK")

    def test_clean_fnl_prefers_higher_supersampling_and_all_corrupted_fallback(self) -> None:
        harness = COMMON_HARNESS_PREFIX + r"""
int main(void) {
    const unsigned nr_glyphs = 4100;
    const unsigned idx_ren = fnl_char_to_index(0x906c);
    const unsigned idx_ya  = fnl_char_to_index(0x889f);

    // Case A: Clean multi-face .fnl (48, 192, 384) -> all 3 kept, ties pick highest denom!
    {
        struct synth_face faces[3] = {
            { .height = 48,  .uk = 10, .nr_glyphs = nr_glyphs },
            { .height = 192, .uk = 40, .nr_glyphs = nr_glyphs },
            { .height = 384, .uk = 80, .nr_glyphs = nr_glyphs },
        };
        uint16_t widths[3] = { 34, 134, 268 };
        for (int fi = 0; fi < 3; fi++) {
            faces[fi].glyphs = calloc(nr_glyphs, sizeof(struct synth_glyph));
            fill_solid_box_glyph(&faces[fi].glyphs[idx_ren], faces[fi].height, widths[fi],
                                 faces[fi].height / 4, (faces[fi].height * 3) / 4, 2, widths[fi] - 2);
            // A few wide non-kanji punctuation slots (< idx_ya) must NOT trigger corruption!
            for (unsigned p = 160; p < 190; p++) {
                fill_solid_box_glyph(&faces[fi].glyphs[p], faces[fi].height,
                                     (uint16_t)(widths[fi] + 20), 0, 8, 0, widths[fi]);
            }
        }
        const char *path = "test_clean.fnl";
        write_synth_fnl(path, faces, 3);
        free_synth_faces(faces, 3);

        struct fnl *fnl = fnl_open(path);
        assert(fnl != NULL);
        struct font *base = fnl_font_load(fnl, 0);
        struct font_fnl *ff = (struct font_fnl*)base;
        assert(ff->nr_bitmap_sizes == 3);

        // size=48 matches 48/1, 192/4, and 384/8 -> must pick 384/8 (denom=8)!
        struct fnl_font_size *fs48 = (struct fnl_font_size*)base->get_size(base, 48.0f);
        assert(fabsf(fs48->super.size - 48.0f) < 0.01f);
        assert(fs48->denominator == 8 && fs48->bitmap_size->face->height == 384);

        // round_down(48.0f) also prefers 384/8
        struct fnl_font_size *rd48 = (struct fnl_font_size*)base->get_size(base, 48.0f);
        assert(rd48->denominator == 8);
        struct fnl_font_size *rd48b = (struct fnl_font_size*)fnl_font_get_size_round_down(base, 48.0f);
        assert(rd48b->denominator == 8 && rd48b->bitmap_size->face->height == 384);

        // Arbitrarily large requested size still resolves to largest face (384/1)
        struct fnl_font_size *huge = (struct fnl_font_size*)base->get_size(base, 50000.0f);
        assert(fabsf(huge->super.size - 384.0f) < 0.01f);

        fnl_font_free(base);
        fnl_free(fnl);
        remove(path);
    }

    // Case B: Every face has oversized kanji -> fallback keeps all faces (never 0 faces!)
    {
        struct synth_face faces[2] = {
            { .height = 72, .uk = 16, .nr_glyphs = nr_glyphs },
            { .height = 96, .uk = 21, .nr_glyphs = nr_glyphs },
        };
        for (int fi = 0; fi < 2; fi++) {
            faces[fi].glyphs = calloc(nr_glyphs, sizeof(struct synth_glyph));
            uint16_t nw = fi == 0 ? 48 : 64;
            fill_solid_box_glyph(&faces[fi].glyphs[idx_ren], faces[fi].height, nw, 8, 40, 2, nw - 2);
            for (unsigned k = 0; k < 25; k++) {
                fill_solid_box_glyph(&faces[fi].glyphs[idx_ya + 10 + k], faces[fi].height,
                                     (uint16_t)(nw + 30), 0, 40, 2, nw + 20);
            }
        }
        const char *path = "test_all_bad.fnl";
        write_synth_fnl(path, faces, 2);
        free_synth_faces(faces, 2);

        struct fnl *fnl = fnl_open(path);
        assert(fnl != NULL);
        struct font *base = fnl_font_load(fnl, 0);
        struct font_fnl *ff = (struct font_fnl*)base;
        assert(ff->nr_bitmap_sizes == 2);
        assert(base->get_size(base, 48.0f) != NULL);

        fnl_font_free(base);
        fnl_free(fnl);
        remove(path);
    }

    free_caps();
    puts("CLEAN_AND_FALLBACK_OK");
    return 0;
}
"""
        out = _compile_and_run(harness)
        self.assertEqual(out.strip(), "CLEAN_AND_FALLBACK_OK")

    def test_fnl_modifier_font_scale_smooth_fractional_sizing(self) -> None:
        """Issue #445: .fnl bitmap fonts (e.g. Japanese Dohna Dohna) must scale smoothly
        at arbitrary user font percentages instead of snapping back to coarse H/d steps."""
        harness = COMMON_HARNESS_PREFIX + r"""
int main(void) {
    const unsigned nr_glyphs = 4100;
    const unsigned idx_ren = fnl_char_to_index(0x906c);

    // Single clean 96px face: integer divisors are 96, 48, 32, 24, 19.2, 16...
    // Base size 24px -> 90%=22px, 110%=26px, 115%=28px, 125%=30px, 150%=36px.
    struct synth_face faces[1] = {
        { .height = 96, .uk = 20, .nr_glyphs = nr_glyphs },
    };
    faces[0].glyphs = calloc(nr_glyphs, sizeof(struct synth_glyph));
    fill_solid_box_glyph(&faces[0].glyphs[idx_ren], 96, 64, 24, 72, 4, 60);

    const char *path = "test_scale_fnl.fnl";
    write_synth_fnl(path, faces, 1);
    free_synth_faces(faces, 1);

    struct fnl *fnl = fnl_open(path);
    assert(fnl != NULL);
    struct font *base = fnl_font_load(fnl, 0);
    assert(base != NULL);

    // At 100% scale, default integer-divisor selection is preserved (26px snaps to 96/4=24).
    g_mock_modifier_font_scale = 100;
    struct fnl_font_size *fs24 = (struct fnl_font_size*)base->get_size(base, 24.0f);
    assert(fs24->denominator == 4 && fabsf(fs24->super.size - 24.0f) < 0.01f);
    struct fnl_font_size *snap26 = (struct fnl_font_size*)base->get_size(base, 26.0f);
    assert(snap26->denominator == 4 && fabsf(snap26->super.size - 24.0f) < 0.01f);

    // At 115% scale, intermediate sizes (22, 26, 28, 30, 36, and upscaled 120) render at exact sizes.
    g_mock_modifier_font_scale = 115;
    struct fnl_font_size *fs28_a = (struct fnl_font_size*)base->get_size(base, 28.0f);
    struct fnl_font_size *fs28_b = (struct fnl_font_size*)base->get_size(base, 28.0f);
    assert(fs28_a != NULL && fs28_a == fs28_b); // pointer-stable cache hit!
    assert(fs28_a->denominator == 0 && fabsf(fs28_a->super.size - 28.0f) < 0.01f);

    struct glyph g28 = {0};
    assert(base->get_glyph(&fs28_a->super, &g28, 0x906c, FONT_WEIGHT_NORMAL));
    assert(g28.rect[FONT_WEIGHT_NORMAL].h == 28);
    assert(fabsf(g28.advance - (64.0f * 28.0f / 96.0f)) < 0.02f);
    struct rmap_cap *c28 = &g_caps[g28.t[FONT_WEIGHT_NORMAL].handle];
    Rectangle r28 = g28.rect[FONT_WEIGHT_NORMAL];
    assert(c28->px[(r28.y + 1) * c28->w + (r28.x + 8)] == 0);
    assert(c28->px[(r28.y + 14) * c28->w + (r28.x + 8)] == 255);
    assert(c28->px[(r28.y + 26) * c28->w + (r28.x + 8)] == 0);

    // 90% (22px), 125% (30px), 150% (36px) all resolve smoothly without snapping to 24px or 32px
    assert(fabsf(base->get_actual_size(base, 22.0f) - 22.0f) < 0.01f);
    assert(fabsf(base->get_actual_size(base, 30.0f) - 30.0f) < 0.01f);
    assert(fabsf(base->get_actual_size(base, 36.0f) - 36.0f) < 0.01f);
    assert(fabsf(base->get_actual_size_round_down(base, 27.8f) - 27.0f) < 0.01f);

    // Upscaling above source face height (96 -> 120px) also renders cleanly via area-box filter
    struct fnl_font_size *fs120 = (struct fnl_font_size*)base->get_size(base, 120.0f);
    assert(fs120->denominator == 0 && fabsf(fs120->super.size - 120.0f) < 0.01f);
    struct glyph g120 = {0};
    assert(base->get_glyph(&fs120->super, &g120, 0x906c, FONT_WEIGHT_NORMAL));
    assert(g120.rect[FONT_WEIGHT_NORMAL].h == 120);
    struct rmap_cap *c120 = &g_caps[g120.t[FONT_WEIGHT_NORMAL].handle];
    Rectangle r120 = g120.rect[FONT_WEIGHT_NORMAL];
    assert(c120->px[(r120.y + 5) * c120->w + (r120.x + 20)] == 0);
    assert(c120->px[(r120.y + 60) * c120->w + (r120.x + 20)] == 255);

    // Absurdly huge requested size still falls back safely to largest face (96)
    struct fnl_font_size *huge = (struct fnl_font_size*)base->get_size(base, 50000.0f);
    assert(fabsf(huge->super.size - 96.0f) < 0.01f);

    int before_fini = g_fini_calls;
    fnl_font_free(base);
    // 12 integer sizes + 6 dynamic fractional sizes (28, 22, 30, 36, 27, 120) = 18
    assert(g_fini_calls - before_fini == 18);
    fnl_free(fnl);
    free_caps();
    remove(path);
    puts("FNL_FRAC_SCALE_OK");
    return 0;
}
"""
        out = _compile_and_run(harness)
        self.assertEqual(out.strip(), "FNL_FRAC_SCALE_OK")


if __name__ == "__main__":
    unittest.main()
