#!/usr/bin/env python3
"""Host regression tests for FLAT TALT signed/out-of-bounds rectangle clamping.

Verifies parts_flat_load_atlases() intersects signed TALT sub-rectangles with
[0, atlas_w] x [0, atlas_h] so custom/MOD flats (e.g. Rance 10 ribuluo MOD
Feliss secretary body/eyes and battle flats with negative offsets or width/height
overflow) render at their exact cropped dimensions without dropping layers or
reading out-of-bounds atlas pixels.

Run: python3 xsystem4/test/native/test_flat_talt_rect_clamp_regressions.py
"""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[3]
XS4_ROOT = REPO_ROOT / "xsystem4"


def extract_function(rel_path: str, name: str) -> str:
    source = (REPO_ROOT / rel_path).read_text(encoding="utf-8")
    match = re.search(
        r"^(?:static\s+)?[\w *]+\b" + re.escape(name) + r"\([^;]*?\)\s*\{",
        source,
        re.MULTILINE,
    )
    if not match:
        raise AssertionError(f"Function {name!r} not found in {rel_path}")
    start = match.start()
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        ch = source[end]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        end += 1
    return source[start:end]


HARNESS_PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/flat.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "parts/parts_internal.h"
#include "xsystem4.h"

struct config config = {
    .view_width = 32,
    .view_height = 24,
};

struct string EMPTY_STRING = { .size = 0, .ref = 1 };

static int g_warnings = 0;
static GLuint g_next_tex_handle = 100;

void *_xcalloc(size_t n, size_t s, const char *f) { (void)f; return calloc(n, s); }
void *_xmalloc(size_t n, const char *f) { (void)f; return malloc(n); }
struct string *make_string(const char *str, size_t len)
{
    struct string *s = calloc(1, sizeof(*s) + len + 1);
    s->size = (int)len;
    s->ref = 1;
    memcpy(s->text, str, len);
    return s;
}
struct string *string_ref(struct string *s) { return s; }
void free_string(struct string *s) { if (s && s != &EMPTY_STRING) free(s); }
void sys_warning(const char *fmt, ...) { (void)fmt; g_warnings++; }
const char *display_sjis0(const char *str) { return str; }

struct fake_atlas_header {
    uint32_t magic;
    int32_t w;
    int32_t h;
    uint32_t alpha;
};

struct cg *cg_load_buffer(uint8_t *buf, size_t size)
{
    if (!buf || size < sizeof(struct fake_atlas_header))
        return NULL;
    struct fake_atlas_header hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != 0x54414C54u)
        return NULL;
    struct cg *cg = calloc(1, sizeof(*cg));
    cg->metrics.w = hdr.w;
    cg->metrics.h = hdr.h;
    cg->metrics.bpp = 32;
    cg->metrics.has_pixel = true;
    cg->metrics.has_alpha = true;
    size_t npx = (size_t)hdr.w * (size_t)hdr.h;
    cg->pixels = malloc(npx * 4);
    for (size_t i = 0; i < npx; i++) {
        ((uint8_t *)cg->pixels)[i * 4 + 0] = 10;
        ((uint8_t *)cg->pixels)[i * 4 + 1] = 20;
        ((uint8_t *)cg->pixels)[i * 4 + 2] = 30;
        ((uint8_t *)cg->pixels)[i * 4 + 3] = (uint8_t)hdr.alpha;
    }
    return cg;
}

void cg_free(struct cg *cg)
{
    if (!cg)
        return;
    free(cg->pixels);
    free(cg);
}

void gfx_init_texture_with_cg(Texture *t, struct cg *cg)
{
    t->handle = g_next_tex_handle++;
    t->w = cg->metrics.w;
    t->h = cg->metrics.h;
    t->ctx_gen = 7;
}
"""

HARNESS_MAIN = r"""
struct case_spec {
    const char *name;
    int32_t x, y, w, h;
};

static void run_atlas_test(int32_t aw, int32_t ah, uint32_t alpha,
        const struct case_spec *specs, size_t nr_specs,
        struct parts_flat_asset *out_asset, struct flat *out_flat)
{
    struct fake_atlas_header hdr = { 0x54414C54u, aw, ah, alpha };
    size_t total = sizeof(hdr);
    for (size_t i = 0; i < nr_specs; i++)
        total += strlen(specs[i].name);

    uint8_t *buf = calloc(1, total);
    memcpy(buf, &hdr, sizeof(hdr));
    size_t off = sizeof(hdr);

    memset(out_flat, 0, sizeof(*out_flat));
    out_flat->data = buf;
    out_flat->data_size = total;
    out_flat->nr_libraries = nr_specs;
    out_flat->libraries = calloc(nr_specs, sizeof(struct flat_library));
    out_flat->nr_talt_entries = 1;
    out_flat->talt_entries = calloc(1, sizeof(struct talt_entry));
    out_flat->talt_entries[0].off = 0;
    out_flat->talt_entries[0].size = sizeof(hdr);
    out_flat->talt_entries[0].nr_meta = (uint32_t)nr_specs;
    out_flat->talt_entries[0].metadata = calloc(nr_specs, sizeof(struct talt_metadata));

    for (size_t i = 0; i < nr_specs; i++) {
        size_t len = strlen(specs[i].name);
        memcpy(buf + off, specs[i].name, len);
        out_flat->talt_entries[0].metadata[i] = (struct talt_metadata){
            .unknown1_size = (uint32_t)len,
            .unknown1_off = (uint32_t)off,
            .unknown2 = (uint32_t)specs[i].x,
            .unknown3 = (uint32_t)specs[i].y,
            .unknown4 = (uint32_t)specs[i].w,
            .unknown5 = (uint32_t)specs[i].h,
        };
        off += len;
    }

    memset(out_asset, 0, sizeof(*out_asset));
    out_asset->flat = out_flat;
    out_asset->nr_libraries = nr_specs;
    out_asset->base_textures = calloc(nr_specs, sizeof(Texture));
    out_asset->base_rects = calloc(nr_specs, sizeof(Rectangle));
    out_asset->base_atlas_idx = malloc(nr_specs * sizeof(int));
    for (size_t i = 0; i < nr_specs; i++)
        out_asset->base_atlas_idx[i] = -1;

    parts_flat_load_atlases(out_asset, 0);
}

static void free_atlas_test(struct parts_flat_asset *a, struct flat *fl)
{
    for (size_t i = 0; i < fl->nr_libraries; i++)
        free_string(fl->libraries[i].name);
    free(fl->libraries);
    free(fl->talt_entries[0].metadata);
    free(fl->talt_entries);
    free(fl->data);
    free(a->talt_atlases);
    free(a->base_textures);
    free(a->base_rects);
    free(a->base_atlas_idx);
}

int main(void)
{
    // 1. Feliss body/eyes overflow cases + in-bounds case on 2040x1000 atlas
    {
        const struct case_spec specs[] = {
            { "in_bounds", 400, 0, 960, 890 },
            { "feliss_eyes", 1090, 0, 1004, 1190 },
            { "feliss_body", 850, 0, 2000, 1000 },
        };
        struct parts_flat_asset a;
        struct flat fl;
        int w_before = g_warnings;
        run_atlas_test(2040, 1000, 128, specs, 3, &a, &fl);
        assert(g_warnings == w_before);

        assert(a.base_atlas_idx[0] == 0);
        assert(a.base_rects[0].x == 400 && a.base_rects[0].y == 0
                && a.base_rects[0].w == 960 && a.base_rects[0].h == 890);
        assert(a.base_textures[0].w == 960 && a.base_textures[0].h == 890);

        // (1090, 0, 1004, 1190) intersected with [0,2040]x[0,1000] -> (1090, 0, 950, 1000)
        assert(a.base_atlas_idx[1] == 0);
        assert(a.base_rects[1].x == 1090 && a.base_rects[1].y == 0
                && a.base_rects[1].w == 950 && a.base_rects[1].h == 1000);
        assert(a.base_textures[1].w == 950 && a.base_textures[1].h == 1000);

        // (850, 0, 2000, 1000) intersected with [0,2040]x[0,1000] -> (850, 0, 1190, 1000)
        assert(a.base_atlas_idx[2] == 0);
        assert(a.base_rects[2].x == 850 && a.base_rects[2].y == 0
                && a.base_rects[2].w == 1190 && a.base_rects[2].h == 1000);
        assert(a.base_textures[2].w == 1190 && a.base_textures[2].h == 1000);
        free_atlas_test(&a, &fl);
    }

    // 2. Feliss exact 2000x1000 body atlas
    {
        const struct case_spec specs[] = {
            { "feliss_body_2000", 850, 0, 2000, 1000 },
        };
        struct parts_flat_asset a;
        struct flat fl;
        run_atlas_test(2000, 1000, 255, specs, 1, &a, &fl);
        assert(a.base_atlas_idx[0] == 0);
        assert(a.base_rects[0].x == 850 && a.base_rects[0].y == 0
                && a.base_rects[0].w == 1150 && a.base_rects[0].h == 1000);
        assert(a.base_textures[0].w == 1150 && a.base_textures[0].h == 1000);
        assert(a.base_textures[0].opaque == true);
        free_atlas_test(&a, &fl);
    }

    // 3. Negative x / negative y signed TALT rects (m55 & m77 MOD flats)
    {
        const struct case_spec specs[] = {
            { "neg_x", -500, 0, 2500, 770 },
            { "neg_y", 0, -300, 1920, 1080 },
            { "both_neg", -10, -20, 50, 60 },
        };
        struct parts_flat_asset a;
        struct flat fl;
        int w_before = g_warnings;
        run_atlas_test(2000, 1080, 128, specs, 3, &a, &fl);
        assert(g_warnings == w_before);

        assert(a.base_rects[0].x == 0 && a.base_rects[0].y == 0
                && a.base_rects[0].w == 2000 && a.base_rects[0].h == 770);
        assert(a.base_textures[0].w == 2000 && a.base_textures[0].h == 770);

        assert(a.base_rects[1].x == 0 && a.base_rects[1].y == 0
                && a.base_rects[1].w == 1920 && a.base_rects[1].h == 780);
        assert(a.base_textures[1].w == 1920 && a.base_textures[1].h == 780);

        assert(a.base_rects[2].x == 0 && a.base_rects[2].y == 0
                && a.base_rects[2].w == 40 && a.base_rects[2].h == 40);
        assert(a.base_textures[2].w == 40 && a.base_textures[2].h == 40);
        free_atlas_test(&a, &fl);
    }

    // 4. Completely empty / disjoint / negative-dimension rects remain rejected
    {
        const struct case_spec specs[] = {
            { "zero_w", 0, 0, 0, 10 },
            { "neg_h", 0, 0, 10, -5 },
            { "disjoint_left", -100, 0, 50, 20 },
            { "disjoint_right", 64, 0, 20, 20 },
            { "disjoint_bottom", 0, 64, 20, 20 },
        };
        struct parts_flat_asset a;
        struct flat fl;
        int w_before = g_warnings;
        run_atlas_test(64, 64, 255, specs, 5, &a, &fl);
        assert(g_warnings == w_before + 5);
        for (size_t i = 0; i < 5; i++) {
            assert(a.base_atlas_idx[i] == -1);
            assert(a.base_textures[i].handle == 0);
            assert(a.base_rects[i].w == 0 && a.base_rects[i].h == 0);
        }
        free_atlas_test(&a, &fl);
    }

    puts("PASS");
    return 0;
}
"""


class TestFlatTaltRectClampRegressions(unittest.TestCase):
    def test_talt_signed_and_overflowing_rects_clamped_to_atlas(self):
        extracted = extract_function("xsystem4/src/parts/flat.c", "parts_flat_load_atlases")
        source = HARNESS_PREFIX + "\n" + extracted + "\n" + HARNESS_MAIN
        sdl_cflags = subprocess.check_output(
            ["pkg-config", "--cflags", "sdl2"], text=True
        ).split()
        with tempfile.TemporaryDirectory() as tmpdir:
            src_path = Path(tmpdir) / "test_talt_clamp.c"
            bin_path = Path(tmpdir) / "test_talt_clamp"
            src_path.write_text(source, encoding="utf-8")
            cmd = [
                "cc",
                "-std=gnu11",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-I",
                str(XS4_ROOT / "include"),
                "-I",
                str(XS4_ROOT / "src"),
                "-I",
                str(XS4_ROOT / "subprojects" / "libsys4" / "include"),
                *sdl_cflags,
                str(src_path),
                "-o",
                str(bin_path),
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(bin_path)], text=True)
            self.assertEqual(out.strip(), "PASS")


if __name__ == "__main__":
    unittest.main()
