#!/usr/bin/env python3
"""Regression tests for Issue #354 (Rance 03 ENG):
1. libsys4 flat.c: auto-detect flat vs per-frame-count graphic timelines when header version
   disagrees with MTLC/LIBL layout (e.g. Rance 03 v15/v1 flat-key timelines), and guard all
   timeline reads against fatal Out of bounds buffer read crashes.
2. PartsEngine / GUIEngine / GoatGUIEngine: export Parts_AddAlphaBlendTextToPartsConstructionProcess
   and sibling construction process HLL functions so Rance 03 main menu button labels render.
"""

from __future__ import annotations

import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
XSYS4 = REPO_ROOT / "xsystem4"
LIBSYS4 = XSYS4 / "subprojects" / "libsys4"


class Issue354Rance03RegressionTests(unittest.TestCase):
    def test_parts_engine_alpha_blend_text_and_construction_exports(self) -> None:
        parts_c = (XSYS4 / "src/hll/PartsEngine.c").read_text(encoding="utf-8")
        gui_c = (XSYS4 / "src/hll/GUIEngine.c").read_text(encoding="utf-8")
        goat_c = (XSYS4 / "src/hll/GoatGUIEngine.c").read_text(encoding="utf-8")

        required_parts = [
            "HLL_EXPORT(Parts_AddAlphaBlendTextToPartsConstructionProcess, PE_AddAlphaBlendTextToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddOnlyAlphaTextToPartsConstructionProcess, PE_AddOnlyAlphaTextToPartsConstructionProcess)",
            "HLL_EXPORT(AddAlphaBlendTextToPartsConstructionProcess, PE_AddAlphaBlendTextToPartsConstructionProcess)",
            "HLL_EXPORT(AddOnlyAlphaTextToPartsConstructionProcess, PE_AddOnlyAlphaTextToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddMulAMapGradationHorizonToPartsConstructionProcess, PE_AddMulAMapGradationHorizonToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddMulAMapGradationVerticalToPartsConstructionProcess, PE_AddMulAMapGradationVerticalToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddHBlurFilterToPartsConstructionProcess, PE_AddHBlurFilterToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddVBlurFilterToPartsConstructionProcess, PE_AddVBlurFilterToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddCGBlendToPartsConstructionProcess, PE_AddCGBlendToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddCutCGAlphaBlendToPartsConstructionProcess, PartsEngine_AddCutCGAlphaBlendToPartsConstructionProcess)",
            "HLL_EXPORT(Parts_AddCutCGOnlyAlphaToPartsConstructionProcess, PartsEngine_AddCutCGOnlyAlphaToPartsConstructionProcess)",
        ]
        for needle in required_parts:
            self.assertIn(needle, parts_c)

        self.assertIn(
            "HLL_EXPORT(Parts_AddAlphaBlendTextToPartsConstructionProcess, PE_AddAlphaBlendTextToPartsConstructionProcess)",
            gui_c,
        )
        self.assertIn(
            "HLL_EXPORT(Parts_AddOnlyAlphaTextToPartsConstructionProcess, PE_AddOnlyAlphaTextToPartsConstructionProcess)",
            gui_c,
        )
        self.assertIn(
            "HLL_EXPORT(AddAlphaBlendTextToPartsConstructionProcess, PE_AddAlphaBlendTextToPartsConstructionProcess)",
            goat_c,
        )
        self.assertIn(
            "HLL_EXPORT(AddOnlyAlphaTextToPartsConstructionProcess, PE_AddOnlyAlphaTextToPartsConstructionProcess)",
            goat_c,
        )

    def test_flat_parser_rance03_layout_and_oob_protection_native_c(self) -> None:
        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "A C compiler is required to run native libsys4 flat tests")
        assert cc is not None

        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "system4.h"
#include "system4/buffer.h"
#include "system4/flat.h"
#include "system4/string.h"
#include "system4/zlib.h"

static int g_error_calls = 0;
static int g_warning_calls = 0;

void sys_warning(const char *fmt, ...)
{
    g_warning_calls++;
    (void)fmt;
}

_Noreturn void sys_error(const char *fmt, ...)
{
    g_error_calls++;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    abort();
}

void *_xmalloc(size_t size, const char *func)
{
    (void)func;
    void *p = malloc(size ? size : 1);
    assert(p != NULL);
    return p;
}

void *_xcalloc(size_t nmemb, size_t size, const char *func)
{
    (void)func;
    void *p = calloc(nmemb ? nmemb : 1, size ? size : 1);
    assert(p != NULL);
    return p;
}

void *_xrealloc(void *ptr, size_t size, const char *func)
{
    (void)func;
    void *p = realloc(ptr, size ? size : 1);
    assert(p != NULL);
    return p;
}

char *_xstrdup(const char *s, const char *func)
{
    (void)func;
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    assert(p != NULL);
    memcpy(p, s, n);
    return p;
}

bool sys4_text_is_gbk = false;

char *sjis_index(const char *str, int idx)
{
    return (char *)(str + idx);
}

char *sjis2utf(const char *str, size_t len)
{
    char *out = xmalloc(len + 1);
    memcpy(out, str, len);
    out[len] = '\0';
    return out;
}

bool zlib_decompress_exact(void *dst, size_t dst_len, const void *src, size_t src_len)
{
    uLongf dlen = (uLongf)dst_len;
    int rc = uncompress((Bytef *)dst, &dlen, (const Bytef *)src, (uLong)src_len);
    return rc == Z_OK && dlen == (uLongf)dst_len;
}

size_t zlib_compress_bound(size_t src_len)
{
    return (size_t)compressBound((uLong)src_len);
}

size_t zlib_compress(void *dst, size_t dst_len, const void *src, size_t src_len, int level)
{
    uLongf dlen = (uLongf)dst_len;
    int rc = compress2((Bytef *)dst, &dlen, (const Bytef *)src, (uLong)src_len, level);
    return rc == Z_OK ? (size_t)dlen : 0;
}

static void write_section(struct buffer *dst, const char tag[4], const uint8_t *body, size_t body_len)
{
    buffer_write_bytes(dst, (const uint8_t *)tag, 4);
    buffer_write_int32(dst, (uint32_t)body_len);
    if (body_len)
        buffer_write_bytes(dst, body, body_len);
}

static void write_flat_str(struct buffer *b, const char *s)
{
    uint32_t len = (uint32_t)strlen(s);
    buffer_write_int32(b, len);
    if (len)
        buffer_write_bytes(b, (const uint8_t *)s, len);
    while (b->index & 3)
        buffer_write_int8(b, 0);
}

static void write_v9_key(struct buffer *b, float pos_x, float pos_y)
{
    buffer_write_float(b, pos_x);
    buffer_write_float(b, pos_y);
    buffer_write_float(b, 1.0f);
    buffer_write_float(b, 1.0f);
    buffer_write_float(b, 0.0f);
    buffer_write_float(b, 0.0f);
    buffer_write_float(b, 0.0f);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 255);
    buffer_write_int32(b, 255);
    buffer_write_int32(b, 255);
    buffer_write_int32(b, 255);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 1); /* uk1 */
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 1); /* uk2 */
    buffer_write_int32(b, 0);
    buffer_write_int32(b, 0);
}

static uint8_t *wrap_flat_file(bool v1_hdr, int version, const uint8_t *mtlc_plain, size_t mtlc_plain_len, size_t *out_len)
{
    struct buffer hdr;
    buffer_init(&hdr, NULL, 0);
    if (v1_hdr) {
        buffer_write_int32(&hdr, 30);
        buffer_write_int32(&hdr, 1024);
        buffer_write_int32(&hdr, 768);
        buffer_write_float(&hdr, 4.0f);
        buffer_write_float(&hdr, 2.0f);
        buffer_write_int32(&hdr, 1024);
        buffer_write_int32(&hdr, 768);
        buffer_write_int32(&hdr, version);
        assert(hdr.index == 32);
    } else {
        buffer_write_int32(&hdr, version);
        buffer_write_int32(&hdr, 30);
        buffer_write_int32(&hdr, 1024);
        buffer_write_int32(&hdr, 768);
        buffer_write_float(&hdr, 4.0f);
        buffer_write_float(&hdr, 2.0f);
        buffer_write_int32(&hdr, 1024);
        buffer_write_int32(&hdr, 768);
        buffer_write_int32(&hdr, 1);
        while (hdr.index < 64)
            buffer_write_int8(&hdr, 0);
        assert(hdr.index == 64);
    }

    struct buffer mtlc;
    buffer_init(&mtlc, NULL, 0);
    if (version >= 4) {
        size_t bound = zlib_compress_bound(mtlc_plain_len);
        uint8_t *cbuf = xmalloc(bound);
        size_t clen = zlib_compress(cbuf, bound, mtlc_plain, mtlc_plain_len, Z_DEFAULT_COMPRESSION);
        assert(clen > 0);
        buffer_write_int32(&mtlc, (uint32_t)mtlc_plain_len);
        buffer_write_bytes(&mtlc, cbuf, clen);
        while (mtlc.index & 3)
            buffer_write_int8(&mtlc, 0);
        free(cbuf);
    } else {
        buffer_write_bytes(&mtlc, mtlc_plain, mtlc_plain_len);
    }

    struct buffer libl;
    buffer_init(&libl, NULL, 0);
    buffer_write_int32(&libl, 0);

    struct buffer file;
    buffer_init(&file, NULL, 0);
    write_section(&file, "FLAT", hdr.buf, hdr.index);
    write_section(&file, "MTLC", mtlc.buf, mtlc.index);
    write_section(&file, "LIBL", libl.buf, libl.index);

    free(hdr.buf);
    free(mtlc.buf);
    free(libl.buf);

    *out_len = file.index;
    return file.buf;
}

static void test_rance03_exact_16996_flat_layout_in_v15_header(void)
{
    /* Exact Issue #354 geometry:
     * - version == 15 header
     * - tl[0]: 100 flat keys (10,000 bytes), Frame 0 pos_x = 731.0f (0x4436C000 = 1144438784)
     * - tl[1]: 96-byte header + 69 flat keys (6,900 bytes) -> 16,996 bytes from tl[0] keys to EOF!
     */
    struct buffer plain;
    buffer_init(&plain, NULL, 0);
    buffer_write_int32(&plain, 2);

    /* tl[0] */
    write_flat_str(&plain, "dungeon_layer_0");
    write_flat_str(&plain, "dungeon_bg.png");
    buffer_write_int32(&plain, FLAT_TIMELINE_GRAPHIC);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 100);
    size_t tl0_keys_off = plain.index;
    for (int i = 0; i < 100; i++)
        write_v9_key(&plain, 731.0f + (float)i, 120.0f);

    /* tl[1]: craft header length == 96 bytes (4+36 + 4+40 + 12 = 96) */
    size_t tl1_hdr_start = plain.index;
    write_flat_str(&plain, "dungeon_overlay_layer_name_36_bytes!"); /* 36 bytes */
    write_flat_str(&plain, "dungeon_overlay_library_asset_40_bytes!!"); /* 40 bytes */
    buffer_write_int32(&plain, FLAT_TIMELINE_GRAPHIC);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 69);
    assert(plain.index - tl1_hdr_start == 96);
    for (int i = 0; i < 69; i++)
        write_v9_key(&plain, 10.0f + (float)i, 20.0f);

    assert(plain.index - tl0_keys_off == 16996);

    /* Test both v2_64 (ver=15) and v1_32 (word[7]=15) */
    for (int v1 = 0; v1 <= 1; v1++) {
        size_t flen = 0;
        uint8_t *fdata = wrap_flat_file(v1 != 0, 15, plain.buf, plain.index, &flen);
        int err = 0;
        struct flat *fl = flat_open(fdata, flen, &err);
        assert(fl != NULL && err == FLAT_SUCCESS);
        assert(fl->nr_timelines == 2);
        assert(fl->timelines[0].graphic.frames == NULL);
        assert(fl->timelines[0].graphic.keys != NULL);
        assert(fl->timelines[0].graphic.count == 100);
        assert(fabsf(fl->timelines[0].graphic.keys[0].pos_x - 731.0f) < 0.001f);
        assert(fabsf(fl->timelines[0].graphic.keys[99].pos_x - 830.0f) < 0.001f);
        assert(fl->timelines[1].graphic.frames == NULL);
        assert(fl->timelines[1].graphic.keys != NULL);
        assert(fl->timelines[1].graphic.count == 69);
        assert(fabsf(fl->timelines[1].graphic.keys[68].pos_x - 78.0f) < 0.001f);
        assert(fl->timelines[1].graphic.keys[68].uk1 == 1);
        assert(fl->timelines[1].graphic.keys[68].uk2 == 1);

        /* Also verify flat_write_timelines does not dereference NULL frames */
        struct buffer rewritten;
        buffer_init(&rewritten, NULL, 0);
        flat_write_timelines(&rewritten, fl->timelines, fl->nr_timelines, fl->hdr.version);
        assert(rewritten.index > 0);
        free(rewritten.buf);

        fl->needs_free = true;
        flat_free(fl);
    }

    free(plain.buf);
}

static void test_ambiguous_single_frame_zero_pos_disambiguated_by_whole_block(void)
{
    /* Edge case: tl[0] has 1 frame with pos_x == 0.0f (looks like n=0 in per-frame layout),
     * followed by tl[1]. Whole-block validation must still identify flat single-key layout. */
    struct buffer plain;
    buffer_init(&plain, NULL, 0);
    buffer_write_int32(&plain, 2);

    write_flat_str(&plain, "tl0");
    write_flat_str(&plain, "cg0");
    buffer_write_int32(&plain, FLAT_TIMELINE_GRAPHIC);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 1);
    write_v9_key(&plain, 0.0f, 0.0f);

    write_flat_str(&plain, "tl1");
    write_flat_str(&plain, "cg1");
    buffer_write_int32(&plain, FLAT_TIMELINE_GRAPHIC);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 2);
    write_v9_key(&plain, 50.0f, 60.0f);
    write_v9_key(&plain, 55.0f, 65.0f);

    size_t flen = 0;
    uint8_t *fdata = wrap_flat_file(false, 15, plain.buf, plain.index, &flen);
    int err = 0;
    struct flat *fl = flat_open(fdata, flen, &err);
    assert(fl != NULL && err == FLAT_SUCCESS);
    assert(fl->nr_timelines == 2);
    assert(fl->timelines[0].graphic.keys != NULL && fl->timelines[0].graphic.count == 1);
    assert(fl->timelines[1].graphic.keys != NULL && fl->timelines[1].graphic.count == 2);
    assert(fabsf(fl->timelines[1].graphic.keys[1].pos_x - 55.0f) < 0.001f);
    fl->needs_free = true;
    flat_free(fl);
    free(plain.buf);
}

static void test_genuine_v15_per_frame_counts_and_script_timeline(void)
{
    struct buffer plain;
    buffer_init(&plain, NULL, 0);
    buffer_write_int32(&plain, 2);

    write_flat_str(&plain, "gfx");
    write_flat_str(&plain, "sprite");
    buffer_write_int32(&plain, FLAT_TIMELINE_GRAPHIC);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 3);
    /* Frame 0: 0 keys */
    buffer_write_int32(&plain, 0);
    /* Frame 1: 2 keys */
    buffer_write_int32(&plain, 2);
    write_v9_key(&plain, 100.0f, 200.0f);
    write_v9_key(&plain, 300.0f, 400.0f);
    /* Frame 2: 1 key */
    buffer_write_int32(&plain, 1);
    write_v9_key(&plain, 500.0f, 600.0f);

    /* Script timeline */
    write_flat_str(&plain, "script");
    write_flat_str(&plain, "");
    buffer_write_int32(&plain, FLAT_TIMELINE_SCRIPT);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 3);
    buffer_write_int32(&plain, 1); /* 1 key */
    buffer_write_int32(&plain, 2); /* frame_index */
    buffer_write_int32(&plain, 2); /* is_stop */
    buffer_write_int32(&plain, 3); /* text */
    write_flat_str(&plain, "END");
    buffer_write_int32(&plain, 0); /* end ops */

    int prev_warn = g_warning_calls;
    size_t flen = 0;
    uint8_t *fdata = wrap_flat_file(false, 15, plain.buf, plain.index, &flen);
    int err = 0;
    struct flat *fl = flat_open(fdata, flen, &err);
    assert(fl != NULL && err == FLAT_SUCCESS);
    assert(g_warning_calls == prev_warn);
    assert(fl->nr_timelines == 2);
    assert(fl->timelines[0].graphic.keys == NULL);
    assert(fl->timelines[0].graphic.frames != NULL);
    assert(fl->timelines[0].graphic.frames[0].count == 0);
    assert(fl->timelines[0].graphic.frames[0].keys == NULL);
    assert(fl->timelines[0].graphic.frames[1].count == 2);
    assert(fabsf(fl->timelines[0].graphic.frames[1].keys[1].pos_x - 300.0f) < 0.001f);
    assert(fl->timelines[0].graphic.frames[2].count == 1);
    assert(fabsf(fl->timelines[0].graphic.frames[2].keys[0].pos_y - 600.0f) < 0.001f);
    assert(fl->timelines[1].type == FLAT_TIMELINE_SCRIPT);
    assert(fl->timelines[1].script.count == 1);
    assert(fl->timelines[1].script.keys[0].is_stop == true);
    assert(strcmp(fl->timelines[1].script.keys[0].text->text, "END") == 0);

    fl->needs_free = true;
    flat_free(fl);
    free(plain.buf);
}

static void test_truncated_v15_and_script_never_abort_oob(void)
{
    /* Truncated v15 graphic timeline: declares 30 frames, only provides 2 frames -> must NOT abort */
    struct buffer plain;
    buffer_init(&plain, NULL, 0);
    buffer_write_int32(&plain, 1);
    write_flat_str(&plain, "trunc");
    write_flat_str(&plain, "cg");
    buffer_write_int32(&plain, FLAT_TIMELINE_GRAPHIC);
    buffer_write_int32(&plain, 0);
    buffer_write_int32(&plain, 30);
    buffer_write_int32(&plain, 1);
    write_v9_key(&plain, 12.0f, 34.0f);
    buffer_write_int32(&plain, 0);
    /* EOF here: frames 2..29 missing */

    size_t flen = 0;
    uint8_t *fdata = wrap_flat_file(false, 15, plain.buf, plain.index, &flen);
    int err = 0;
    struct flat *fl = flat_open(fdata, flen, &err);
    assert(fl != NULL && err == FLAT_SUCCESS);
    assert(g_error_calls == 0);
    assert(fl->nr_timelines == 1);
    assert(fl->timelines[0].graphic.frames != NULL);
    assert(fl->timelines[0].graphic.frames[0].count == 1);
    assert(fl->timelines[0].graphic.frames[2].count == 0);
    fl->needs_free = true;
    flat_free(fl);
    free(plain.buf);

    /* Truncated script timeline with unknown op -> must NOT abort */
    struct buffer splay;
    buffer_init(&splay, NULL, 0);
    buffer_write_int32(&splay, 1);
    write_flat_str(&splay, "bad_script");
    write_flat_str(&splay, "");
    buffer_write_int32(&splay, FLAT_TIMELINE_SCRIPT);
    buffer_write_int32(&splay, 0);
    buffer_write_int32(&splay, 1);
    buffer_write_int32(&splay, 1);
    buffer_write_int32(&splay, 0);
    buffer_write_int32(&splay, 99); /* invalid op */

    fdata = wrap_flat_file(false, 14, splay.buf, splay.index, &flen);
    fl = flat_open(fdata, flen, &err);
    assert(fl != NULL && err == FLAT_SUCCESS);
    assert(g_error_calls == 0);
    fl->needs_free = true;
    flat_free(fl);
    free(splay.buf);
}

int main(void)
{
    test_rance03_exact_16996_flat_layout_in_v15_header();
    test_ambiguous_single_frame_zero_pos_disambiguated_by_whole_block();
    test_genuine_v15_per_frame_counts_and_script_timeline();
    test_truncated_v15_and_script_never_abort_oob();
    assert(g_error_calls == 0);
    printf("ISSUE354_FLAT_HARNESS_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="alicehub-issue354-") as tmp:
            harness_c = Path(tmp) / "harness.c"
            exe = Path(tmp) / "harness"
            harness_c.write_text(harness, encoding="utf-8")

            sources = [
                str(harness_c),
                str(LIBSYS4 / "src/flat.c"),
                str(LIBSYS4 / "src/buffer.c"),
                str(LIBSYS4 / "src/string.c"),
            ]
            compile_proc = subprocess.run(
                [
                    cc,
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-Wno-unused-parameter",
                    f"-I{LIBSYS4 / 'include'}",
                    *sources,
                    "-lz",
                    "-lm",
                    "-o",
                    str(exe),
                ],
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(compile_proc.returncode, 0, compile_proc.stdout + compile_proc.stderr)

            run_proc = subprocess.run(
                [str(exe)],
                capture_output=True,
                text=True,
                timeout=15,
                check=False,
            )
            self.assertEqual(run_proc.returncode, 0, run_proc.stdout + run_proc.stderr)
            self.assertIn("ISSUE354_FLAT_HARNESS_OK", run_proc.stdout)


if __name__ == "__main__":
    unittest.main()
