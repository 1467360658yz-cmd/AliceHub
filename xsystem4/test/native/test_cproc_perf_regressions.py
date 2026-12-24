#!/usr/bin/env python3
"""Native regression tests for Evenicle 1 dungeon minimap FPS (incremental & batched
PartsConstructionProcess builds) and 3D WebGL2/Metal guards.

Run: python3 -B xsystem4/test/native/test_cproc_perf_regressions.py
"""

import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

if __package__:
    from .test_flat_and_blur_perf_regressions import find_gles_env
else:
    from test_flat_and_blur_perf_regressions import find_gles_env

ROOT = Path(__file__).resolve().parents[2]
LIBSYS4_INC = ROOT / "subprojects/libsys4/include"
LIBSYS4_SRC = ROOT / "subprojects/libsys4/src"
CC = os.environ.get("CC", "cc")


def pkg_flags(*pkgs):
    try:
        out = subprocess.check_output(["pkg-config", "--cflags", "--libs", *pkgs], text=True)
        return out.split()
    except (FileNotFoundError, subprocess.CalledProcessError):
        return None


def extract_c_function(path: Path, signature_prefix: str) -> str:
    src = path.read_text(encoding="utf-8")
    idx = src.find(signature_prefix)
    if idx < 0:
        raise AssertionError(f"Could not find {signature_prefix!r} in {path}")
    brace_open = src.index("{", idx)
    depth = 0
    pos = brace_open
    while pos < len(src):
        ch = src[pos]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return src[idx : pos + 1]
        pos += 1
    raise AssertionError(f"Unclosed brace for {signature_prefix!r} in {path}")


class CprocAnd3DPerfRegressionsTest(unittest.TestCase):
    def test_cproc_incremental_noop_and_fill_batching(self):
        """Real construction.c: no-op skip, incremental tail execution, and batched fill runs."""
        sdl_flags = pkg_flags("sdl2")
        if sdl_flags is None:
            self.skipTest("SDL2 dev libraries not installed")

        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "gfx/gl.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "system4.h"
#include "system4/string.h"
#include "xsystem4.h"
#include "asset_manager.h"
#include "parts.h"
#include "parts/parts_internal.h"

struct config config = { .text_x_scale = 1.0f };
bool game_okusama = false;
bool game_evenicle_rance_cn = false;
bool game_rance03_mg = false;
bool parts_v2 = false;
bool parts_frame_did_heavy_load = false;
const char *display_sjis0(const char *s) { return s ? s : ""; }

static GLuint g_next_tex = 100;
static uint32_t g_cur_ctx_gen = 1;
static int g_init_rgba_calls = 0;
static int g_init_rgb_calls = 0;
static int g_delete_tex_calls = 0;
static int g_fill_calls = 0;
static int g_fill_amap_calls = 0;
static int g_fill_alpha_color_calls = 0;
static int g_fill_with_alpha_calls = 0;
static int g_batch_calls = 0;
static int g_batch_total_rects = 0;
static int g_last_batch_count = 0;
static enum gfx_fill_rect_mode g_last_batch_mode = GFX_FILL_RECT_RGB;
static struct gfx_fill_rect g_last_batch_first = {0};
static struct gfx_fill_rect g_last_batch_last = {0};
static int g_dirty_calls = 0;
static int g_suspend_calls = 0;
static int g_font_scale = 100;
static int g_letter_spacing = 100;
static bool g_overflow_guard = false;
static int g_text_draw_calls = 0;

void glEnable(GLenum cap) { (void)cap; }
void glBlendEquationSeparate(GLenum a, GLenum b) { (void)a; (void)b; }
void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { (void)a; (void)b; (void)c; (void)d; }

void gfx_register_reset_callback(gfx_reset_callback cb, void *user) { (void)cb; (void)user; }
bool gfx_remap_texture(Texture *t) {
    if (!t || !t->handle)
        return false;
    return t->ctx_gen == g_cur_ctx_gen;
}
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color color) {
    (void)color;
    g_init_rgba_calls++;
    t->handle = g_next_tex++;
    t->w = w;
    t->h = h;
    t->opaque = false;
    t->ctx_gen = g_cur_ctx_gen;
}
void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color color) {
    (void)color;
    g_init_rgb_calls++;
    t->handle = g_next_tex++;
    t->w = w;
    t->h = h;
    t->opaque = true;
    t->ctx_gen = g_cur_ctx_gen;
}
void gfx_init_texture_blank(Texture *t, int w, int h) {
    t->handle = g_next_tex++;
    t->w = w;
    t->h = h;
    t->opaque = false;
    t->ctx_gen = g_cur_ctx_gen;
}
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)t; (void)cg; }
void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *p) { (void)p; gfx_init_texture_blank(t, w, h); }
void gfx_delete_texture(Texture *t) {
    if (t && t->handle)
        g_delete_tex_calls++;
    if (t) {
        t->handle = 0;
        t->ctx_gen = 0;
    }
}
void gfx_begin_draw_target(Texture *t) { (void)t; }
void gfx_end_draw_target(void) {}
void gfx_set_draw_clip(const Rectangle *clip) { (void)clip; }
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;
    g_fill_calls++;
}
void gfx_fill_alpha_color(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a;
    g_fill_alpha_color_calls++;
}
void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a) {
    (void)dst;(void)x;(void)y;(void)w;(void)h;(void)a;
    g_fill_amap_calls++;
}
void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a;
    g_fill_with_alpha_calls++;
}
void gfx_fill_rects_batch(Texture *dst, enum gfx_fill_rect_mode mode,
        const struct gfx_fill_rect *rects, int count) {
    assert(dst && dst->handle && rects && count > 0);
    g_batch_calls++;
    g_batch_total_rects += count;
    g_last_batch_count = count;
    g_last_batch_mode = mode;
    g_last_batch_first = rects[0];
    g_last_batch_last = rects[count - 1];
}
void gfx_copy(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_color_reverse(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_blend_alpha(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_with_alpha_map(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch_blend_amap(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_blend_straight_alpha(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_with_alpha_map(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_blend_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_blend_da_daxsa(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_draw_line(Texture *d, int x0, int y0, int x1, int y1, int r, int g, int b) { (void)d;(void)x0;(void)y0;(void)x1;(void)y1;(void)r;(void)g;(void)b; }
void gfx_draw_line_to_amap(Texture *d, int x0, int y0, int x1, int y1, int a) { (void)d;(void)x0;(void)y0;(void)x1;(void)y1;(void)a; }
void gfx_copy_grayscale(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_fill_add(Texture *d, int x, int y, int w, int h, int r, int g, int b) { (void)d;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_fill_multiply(Texture *d, int x, int y, int w, int h, int r, int g, int b) { (void)d;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_copy_width_blur(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int b) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)b; }
void gfx_copy_height_blur(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int b) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)b; }
void gfx_blur_rgb_to_fresh(Texture *d, Texture *s, int b, bool v) { (void)d;(void)s;(void)b;(void)v; }
void gfx_draw_shape_mask(Texture *d, int dx, int dy, int w, int h, const uint8_t *cov, SDL_Color c, int mode) { (void)d;(void)dx;(void)dy;(void)w;(void)h;(void)cov;(void)c;(void)mode; }
float gfx_size_text(struct text_style *ts, const char *text) { (void)ts; return (float)strlen(text) * 8.0f; }
float gfx_render_text_mode(Texture *dst, float x, int y, char *msg, struct text_style *ts, enum text_render_mode mode) {
    (void)dst;(void)x;(void)y;(void)msg;(void)ts;(void)mode;
    g_text_draw_calls++;
    return 16.0f;
}
int gfx_overflow_guard_enabled(void) { return g_overflow_guard ? 1 : 0; }
int gfx_get_letter_spacing_pct(void) { return g_letter_spacing; }
int parts_get_modifier_font_scale(void) { return g_font_scale; }
struct text_style parts_get_effective_text_style_pct(const struct text_style *in, int pct) { (void)pct; return *in; }
bool parts_uses_mixed_display_text(void) { return false; }
char *parts_prepare_display_text(const char *s) { (void)s; return NULL; }
char *parts_prepare_display_text_for_run(const char *s) { (void)s; return NULL; }
bool asset_exists_by_name(enum asset_type t, const char *n, int *no) { (void)t;(void)n;(void)no; return false; }
struct cg *asset_cg_load_by_name(const char *n, int *no) { (void)n;(void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }

static struct parts g_part;
struct parts *parts_get(int no) { assert(no == 1); return &g_part; }
struct parts *parts_try_get(int no) { return no == 1 ? &g_part : NULL; }
struct parts_construction_process *parts_get_construction_process(struct parts *p, int s) {
    p->states[s].type = PARTS_CONSTRUCTION_PROCESS;
    return &p->states[s].cproc;
}
void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) { (void)p; c->w = w; c->h = h; }
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h) { (void)p;(void)c;(void)x;(void)y;(void)w;(void)h; }
void parts_dirty(struct parts *p) { (void)p; g_dirty_calls++; }
bool parts_render_pass_suspend(void) { g_suspend_calls++; return true; }
void parts_render_pass_resume(bool r) { (void)r; }
void parts_common_free_alpha_mask(struct parts_common *c) {
    free(c->alpha_mask);
    c->alpha_mask = NULL;
}

#include "parts/construction.c"

int main(void) {
    memset(&g_part, 0, sizeof(g_part));
    TAILQ_INIT(&g_part.states[0].cproc.ops);
    g_part.states[0].type = PARTS_CONSTRUCTION_PROCESS;
    struct parts_construction_process *cproc = &g_part.states[0].cproc;

    // 1. Evenicle T_NaviMap@Create: Create(310, 620) + FillWithAlpha + FillAMap(0)
    assert(PE_AddCreateToPartsConstructionProcess(1, 310, 620, 1));
    assert(PE_AddFillWithAlphaToPartsConstructionProcess(1, 0, 0, 310, 620, 0, 0, 0, 255, 1));
    assert(PE_AddFillAMapToPartsConstructionProcess(1, 0, 0, 310, 620, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    GLuint tex1 = cproc->common.texture.handle;
    assert(tex1 != 0);
    assert(g_init_rgba_calls == 1 && g_delete_tex_calls == 0);
    assert(g_fill_with_alpha_calls == 1 && g_fill_amap_calls == 1 && g_batch_calls == 0);
    assert(g_dirty_calls == 1);

    // 2. Evenicle T_NaviMap@UpdateMapAlpha every 100ms with 0 newly revealed cells -> NO-OP!
    cproc->common.alpha_mask = xcalloc(16, 1);
    parts_frame_did_heavy_load = false;
    int susp_before = g_suspend_calls;
    for (int i = 0; i < 20; i++) {
        assert(PE_BuildPartsConstructionProcess(1, 1));
    }
    assert(cproc->common.texture.handle == tex1);
    assert(cproc->common.alpha_mask != NULL);
    assert(!parts_frame_did_heavy_load);
    assert(g_suspend_calls == susp_before);
    assert(g_init_rgba_calls == 1 && g_delete_tex_calls == 0);
    assert(g_fill_amap_calls == 1 && g_batch_calls == 0 && g_dirty_calls == 1);

    // 3. Reveal 1 dungeon cell -> 40 vertical FILL_AMAP strips -> INCREMENTAL + 1 BATCH CALL!
    for (int col = 0; col < 40; col++) {
        assert(PE_AddFillAMapToPartsConstructionProcess(1, 10 + col, 20, 1, 39, 255, 1));
    }
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(cproc->common.texture.handle == tex1);
    assert(cproc->common.alpha_mask == NULL); // invalidated because alpha changed
    assert(g_init_rgba_calls == 1 && g_delete_tex_calls == 0);
    assert(g_fill_amap_calls == 1);
    assert(g_batch_calls == 1 && g_last_batch_count == 40);
    assert(g_last_batch_mode == GFX_FILL_RECT_AMAP);
    assert(g_last_batch_first.x == 10 && g_last_batch_last.x == 49 && g_last_batch_last.a == 255);
    assert(g_dirty_calls == 2);

    // 4. Reveal full map (2,000 more strips) -> ONLY the 2,000 new strips batched, NOT 2,040!
    for (int i = 0; i < 2000; i++) {
        assert(PE_AddFillAMapToPartsConstructionProcess(1, i % 300, i % 600, 1, 20, 180, 1));
    }
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(cproc->common.texture.handle == tex1);
    assert(g_delete_tex_calls == 0 && g_init_rgba_calls == 1);
    assert(g_batch_calls == 2 && g_last_batch_count == 2000);
    assert(g_batch_total_rects == 2040);

    // 5. Repeat build with 0 new ops -> NO-OP again!
    susp_before = g_suspend_calls;
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_suspend_calls == susp_before && g_batch_calls == 2);

    // 6. Mutating last op via parts_cp_set_last_fill_full_size invalidates cache -> full rebuild!
    parts_cp_set_last_fill_full_size(1, 1, true);
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_delete_tex_calls == 1 && g_init_rgba_calls == 2);
    assert(g_batch_calls == 3 && g_last_batch_count == 2041); // initial FillAMap + 40 + 2000!
    assert(g_last_batch_last.x == 0 && g_last_batch_last.y == 0 &&
           g_last_batch_last.w == 310 && g_last_batch_last.h == 620);
    GLuint tex2 = cproc->common.texture.handle;
    assert(tex2 != tex1);

    // 7. GL context generation change invalidates cache -> full rebuild!
    g_cur_ctx_gen++;
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_init_rgba_calls == 3);
    assert(cproc->common.texture.ctx_gen == g_cur_ctx_gen);

    // 8. PE_BuildPartsConstructionProcessThread invalidates cache and defers full build!
    assert(PE_BuildPartsConstructionProcessThread(1, 1));
    assert(cproc->needs_build && !cproc->built_valid);
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(!cproc->needs_build && cproc->built_valid && g_init_rgba_calls == 4);

    // 9. Mixed fill modes batch independently (FILL, FILL_ALPHA_COLOR, FILL_WITH_ALPHA)
    assert(PE_ClearPartsConstructionProcess(1, 1));
    assert(!cproc->built_valid);
    assert(PE_AddCreateToPartsConstructionProcess(1, 100, 100, 1));
    assert(PE_AddFillToPartsConstructionProcess(1, 1, 2, 10, 10, 300, -5, 128, 1));
    assert(PE_AddFillToPartsConstructionProcess(1, 3, 4, 10, 10, 10, 20, 30, 1));
    int bc = g_batch_calls;
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_batch_calls == bc + 1 && g_last_batch_mode == GFX_FILL_RECT_RGB && g_last_batch_count == 2);
    assert(g_last_batch_first.r == 255 && g_last_batch_first.g == 0 && g_last_batch_first.b == 128);

    // 10. Text cproc: font-scale change invalidates no-op cache -> rebuilds text!
    assert(PE_ClearPartsConstructionProcess(1, 1));
    assert(PE_AddCreateToPartsConstructionProcess(1, 120, 40, 1));
    struct string *txt = make_string("HP", 2);
    assert(PE_AddDrawTextToPartsConstructionProcess(1, 0, 0, txt, 0, 16, 255, 255, 255, 0.0f, 0, 0, 0, 0.0f, 0, 0, 1));
    free_string(txt);
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_text_draw_calls == 1);
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_text_draw_calls == 1); // no-op when font scale unchanged
    g_font_scale = 125;
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_text_draw_calls == 2); // rebuilt when font scale changed

    // 11. Relative (non-CREATE) op list after Clear must NOT skip repeated builds!
    assert(PE_ClearPartsConstructionProcess(1, 1));
    assert(PE_AddFillAlphaColorToPartsConstructionProcess(1, 0, 0, 10, 10, 255, 0, 0, 128, 1));
    int alpha_before = g_fill_alpha_color_calls;
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    assert(g_fill_alpha_color_calls == alpha_before + 2);

    assert(PE_ClearPartsConstructionProcess(1, 1));
    puts("CPROC_INCREMENTAL_BATCH_OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            tdp = Path(td)
            (tdp / "gfx").mkdir()
            (tdp / "gfx/gl.h").write_text(
                "typedef unsigned int GLuint;\n"
                "typedef unsigned int GLenum;\n"
                "typedef int GLint;\n"
                "typedef int GLsizei;\n"
                "typedef float GLfloat;\n"
                "typedef unsigned char GLboolean;\n"
                "typedef char GLchar;\n"
                "#define GL_BLEND 0x0BE2\n"
                "#define GL_FUNC_ADD 0x8006\n"
                "#define GL_SRC_ALPHA 0x0302\n"
                "#define GL_ONE_MINUS_SRC_ALPHA 0x0303\n"
                "#define GL_ONE 1\n"
                "#define GL_ZERO 0\n"
                "void glEnable(GLenum);\n"
                "void glBlendEquationSeparate(GLenum, GLenum);\n"
                "void glBlendFuncSeparate(GLenum, GLenum, GLenum, GLenum);\n",
                encoding="utf-8",
            )
            harness_c = tdp / "cproc_test.c"
            harness_c.write_text(harness, encoding="utf-8")
            exe = tdp / "cproc_test"
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
                "-Wno-unused-function",
                f"-I{tdp}", f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{LIBSYS4_INC}", "-I/usr/include/cglm",
                str(harness_c),
                str(LIBSYS4_SRC / "system.c"),
                str(LIBSYS4_SRC / "file.c"),
                str(LIBSYS4_SRC / "string.c"),
                str(LIBSYS4_SRC / "utfsjis.c"),
                *sdl_flags, "-lm", "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(exe)], text=True, timeout=20)
            self.assertEqual(out.strip().splitlines()[-1], "CPROC_INCREMENTAL_BATCH_OK")

    def test_fill_rects_batch_clipping_modes_ring_and_vita_shader(self):
        """Verify gfx_fill_rects_batch clipping, blend modes, ring orphan, and vitaGL translation."""
        draw_src = (ROOT / "src/draw.c").read_text(encoding="utf-8")
        self.assertIn("void gfx_fill_rects_batch(", draw_src)
        self.assertIn("memset(&fill_batch_shader, 0, sizeof(fill_batch_shader));", draw_src)
        self.assertIn("memset(&fill_batch_gl, 0, sizeof(fill_batch_gl));", draw_src)

        sdl_flags = pkg_flags("sdl2")
        if sdl_flags is None:
            self.skipTest("SDL2 dev libraries not installed")

        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "gfx/gl.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/shader_cache.h"
#include "system4.h"
#include "xsystem4.h"

struct config config = {0};

static int g_draw_elements_calls = 0;
static int g_total_indices_drawn = 0;
static int g_buffer_orphan_calls = 0;
static int g_set_fb_calls = 0;
static int g_reset_fb_calls = 0;
static GLenum g_last_blend[4] = {0};
static GLenum g_blend_at_draw[4] = {0};
static float g_last_uploaded_verts[4096 * 6];
static int g_last_uploaded_bytes = 0;
static GLuint g_next_id = 1;

void glGenBuffers(GLsizei n, GLuint *b) { for (GLsizei i = 0; i < n; i++) b[i] = g_next_id++; }
void glGenVertexArrays(GLsizei n, GLuint *a) { for (GLsizei i = 0; i < n; i++) a[i] = g_next_id++; }
void glBindVertexArray(GLuint a) { (void)a; }
void glBindBuffer(GLenum t, GLuint b) { (void)t; (void)b; }
void glBufferData(GLenum t, GLsizeiptr sz, const void *d, GLenum u) {
    (void)sz; (void)u;
    if (t == GL_ARRAY_BUFFER && d == NULL)
        g_buffer_orphan_calls++;
}
void glBufferSubData(GLenum t, GLintptr off, GLsizeiptr sz, const void *d) {
    (void)t; (void)off;
    g_last_uploaded_bytes = (int)sz;
    if ((size_t)sz <= sizeof(g_last_uploaded_verts))
        memcpy(g_last_uploaded_verts, d, (size_t)sz);
}
void glEnableVertexAttribArray(GLuint i) { (void)i; }
void glVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *p) { (void)i;(void)s;(void)t;(void)n;(void)st;(void)p; }
void glDrawElements(GLenum m, GLsizei c, GLenum t, const void *i) {
    (void)m; (void)t; (void)i;
    g_draw_elements_calls++;
    g_total_indices_drawn += c;
    memcpy(g_blend_at_draw, g_last_blend, sizeof(g_blend_at_draw));
}
GLuint glCreateProgram(void) { return g_next_id++; }
GLuint glCreateShader(GLenum t) { (void)t; return g_next_id++; }
void glShaderSource(GLuint s, GLsizei c, const GLchar *const *src, const GLint *l) { (void)s;(void)c;(void)src;(void)l; }
void glCompileShader(GLuint s) { (void)s; }
void glGetShaderiv(GLuint s, GLenum p, GLint *v) { (void)s;(void)p; *v = GL_TRUE; }
void glGetShaderInfoLog(GLuint s, GLsizei m, GLsizei *l, GLchar *b) { (void)s;(void)m;(void)l; if (b) b[0] = 0; }
void glAttachShader(GLuint p, GLuint s) { (void)p;(void)s; }
void glDetachShader(GLuint p, GLuint s) { (void)p;(void)s; }
void glDeleteShader(GLuint s) { (void)s; }
void glBindAttribLocation(GLuint p, GLuint i, const GLchar *n) { (void)p;(void)i;(void)n; }
void glLinkProgram(GLuint p) { (void)p; }
void glGetProgramiv(GLuint p, GLenum pn, GLint *v) { (void)p;(void)pn; *v = GL_TRUE; }
void glGetProgramInfoLog(GLuint p, GLsizei m, GLsizei *l, GLchar *b) { (void)p;(void)m;(void)l; if (b) b[0] = 0; }
GLint glGetUniformLocation(GLuint p, const GLchar *n) { (void)p;(void)n; return 1; }
void glUseProgram(GLuint p) { (void)p; }
void glUniformMatrix4fv(GLint l, GLsizei c, GLboolean t, const GLfloat *v) { (void)l;(void)c;(void)t;(void)v; }
void glUniform1i(GLint l, GLint v) { (void)l;(void)v; }
void glUniform1f(GLint l, GLfloat v) { (void)l;(void)v; }
void glUniform2i(GLint l, GLint a, GLint b) { (void)l;(void)a;(void)b; }
void glUniform2f(GLint l, GLfloat a, GLfloat b) { (void)l;(void)a;(void)b; }
void glUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { (void)l;(void)a;(void)b;(void)c;(void)d; }
void glEnable(GLenum c) { (void)c; }
void glDisable(GLenum c) { (void)c; }
GLboolean glIsEnabled(GLenum c) { (void)c; return GL_TRUE; }
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x;(void)y;(void)w;(void)h; }
void glBlendEquationSeparate(GLenum a, GLenum b) { (void)a;(void)b; }
void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) {
    g_last_blend[0] = a; g_last_blend[1] = b; g_last_blend[2] = c; g_last_blend[3] = d;
}
void glBlendColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r;(void)g;(void)b;(void)a; }
void glActiveTexture(GLenum u) { (void)u; }
void glBindTexture(GLenum t, GLuint id) { (void)t;(void)id; }
void glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t;(void)p;(void)v; }
void glGetTexParameteriv(GLenum t, GLenum p, GLint *v) { (void)t;(void)p; *v = 0; }
void glGetIntegerv(GLenum p, GLint *v) { (void)p; *v = 0; }
void glPixelStorei(GLenum p, GLint v) { (void)p;(void)v; }
void glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum ty, const void *d) { (void)t;(void)l;(void)x;(void)y;(void)w;(void)h;(void)f;(void)ty;(void)d; }
GLint glGetAttribLocation(GLuint p, const GLchar *n) { (void)p;(void)n; return 0; }
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r;(void)g;(void)b;(void)a; }
void glClear(GLbitfield m) { (void)m; }

bool gfx_shader_cache_is_enabled(void) { return false; }
bool gfx_shader_cache_compute_key(const char *const *v, size_t nv, const char *const *f, size_t nf, const struct gfx_shader_attrib *a, size_t na, char out[33]) { (void)v;(void)nv;(void)f;(void)nf;(void)a;(void)na;(void)out; return false; }
GLuint gfx_shader_cache_load_program(const char *k) { (void)k; return 0; }
void gfx_shader_cache_prepare_program(GLuint p) { (void)p; }
bool gfx_shader_cache_store_program(const char *k, GLuint p) { (void)k;(void)p; return true; }
const char *gfx_glsl_preamble(void) { return ""; }
char *gfx_read_shader_source(const char *p) { (void)p; return strdup(""); }
GLuint gfx_load_shader_file(const char *p, GLenum t, const char *d) { (void)p;(void)t;(void)d; return 1; }
GLuint gfx_compile_shader_source(const char *l, GLenum t, const char *d, const char *b, bool o) { (void)l;(void)t;(void)d;(void)b;(void)o; return 1; }
void gfx_register_reset_callback(gfx_reset_callback cb, void *u) { (void)cb;(void)u; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_flush_draw_target(Texture *t) { (void)t; }
GLuint gfx_set_framebuffer(GLenum tgt, Texture *t, int x, int y, int w, int h) { (void)tgt;(void)t;(void)x;(void)y;(void)w;(void)h; g_set_fb_calls++; return 7; }
void gfx_reset_framebuffer(GLenum tgt, GLuint fbo) { (void)tgt;(void)fbo; g_reset_fb_calls++; }
void gfx_render(struct gfx_render_job *j) { (void)j; }
void gfx_render_quadrilateral(struct texture *t, struct gfx_vertex v[4]) { (void)t;(void)v; }
void _gfx_render_quadrilateral(struct shader *s, struct texture *t, struct gfx_vertex v[4], void *d) { (void)s;(void)t;(void)v;(void)d; }
void gfx_init_texture_blank(Texture *t, int w, int h) { t->handle = 50; t->w = w; t->h = h; }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)c; gfx_init_texture_blank(t, w, h); }
void gfx_init_texture_rmap(Texture *t, int w, int h, uint8_t *r) { (void)r; gfx_init_texture_blank(t, w, h); }
void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *p) { (void)p; gfx_init_texture_blank(t, w, h); }
void gfx_delete_texture(Texture *t) { if (t) t->handle = 0; }

#include "draw.c"
#include "vita_glsl.c"

int main(void) {
    Texture dst = { .handle = 42, .w = 100, .h = 80, .ctx_gen = 1 };

    // 1. All rects clipped or empty -> 0 GL calls, 0 FBO binds!
    struct gfx_fill_rect clipped[] = {
        { -20, 0, 20, 10, 0, 0, 0, 255 },
        { 100, 0, 10, 10, 0, 0, 0, 255 },
        { 10, 10, 0, 10, 0, 0, 0, 255 },
        { 10, 10, 10, -5, 0, 0, 0, 255 },
    };
    gfx_fill_rects_batch(&dst, GFX_FILL_RECT_AMAP, clipped, 4);
    assert(g_draw_elements_calls == 0 && g_set_fb_calls == 0 && g_reset_fb_calls == 0);

    // 2. Partial clipping + AMAP blend mode
    struct gfx_fill_rect amap_rects[] = {
        { -10, -5, 25, 20, 99, 88, 77, 128 },
    };
    gfx_fill_rects_batch(&dst, GFX_FILL_RECT_AMAP, amap_rects, 1);
    assert(g_draw_elements_calls == 1 && g_total_indices_drawn == 6);
    assert(g_set_fb_calls == 1 && g_reset_fb_calls == 1);
    assert(g_blend_at_draw[0] == GL_ZERO && g_blend_at_draw[1] == GL_ONE &&
           g_blend_at_draw[2] == GL_ONE && g_blend_at_draw[3] == GL_ZERO);
    // Clipped to [0, 15] x [0, 15]
    assert(g_last_uploaded_verts[0] == 0.0f && g_last_uploaded_verts[1] == 0.0f);
    assert(g_last_uploaded_verts[6] == 15.0f && g_last_uploaded_verts[7] == 0.0f);
    assert(g_last_uploaded_verts[12] == 0.0f && g_last_uploaded_verts[13] == 15.0f);
    assert(g_last_uploaded_verts[18] == 15.0f && g_last_uploaded_verts[19] == 15.0f);
    assert(g_last_uploaded_verts[2] == 0.0f && g_last_uploaded_verts[3] == 0.0f &&
           g_last_uploaded_verts[4] == 0.0f && fabsf(g_last_uploaded_verts[5] - (128.0f / 255.0f)) < 1e-5f);

    // 3. Large run (> FILL_BATCH_CAP * FILL_BATCH_VBO_RING_SIZE = 6144) triggers ring orphan on 7th chunk
    int big_n = FILL_BATCH_CAP * FILL_BATCH_VBO_RING_SIZE + 50;
    struct gfx_fill_rect *big = xcalloc((size_t)big_n, sizeof(*big));
    for (int i = 0; i < big_n; i++)
        big[i] = (struct gfx_fill_rect){ i % 90, i % 70, 5, 5, 10, 20, 30, 200 };
    int orphans_before = g_buffer_orphan_calls;
    int draws_before = g_draw_elements_calls;
    int fbs_before = g_set_fb_calls;
    gfx_fill_rects_batch(&dst, GFX_FILL_RECT_WITH_ALPHA, big, big_n);
    free(big);
    assert(g_set_fb_calls == fbs_before + 1); // single FBO bind for all 7 chunks!
    assert(g_draw_elements_calls == draws_before + FILL_BATCH_VBO_RING_SIZE + 1);
    assert(g_buffer_orphan_calls == orphans_before + 1); // 7th chunk orphaned!
    assert(g_blend_at_draw[0] == GL_ONE && g_blend_at_draw[1] == GL_ZERO &&
           g_blend_at_draw[2] == GL_ONE && g_blend_at_draw[3] == GL_ZERO);

    // 4. Vita GLSL translation succeeds cleanly on fill_batch shaders
    char *vvs = vita_glsl_translate("fill_batch.v", 0x8B31u, NULL, fill_batch_vs_src);
    char *vfs = vita_glsl_translate("fill_batch.f", 0x8B30u, NULL, fill_batch_fs_src);
    assert(vvs && vfs);
    assert(strstr(vvs, "attribute vec2 a_pos;") != NULL);
    assert(strstr(vvs, "attribute vec4 a_color;") != NULL);
    assert(strstr(vvs, "varying vec4 v_color;") != NULL);
    assert(strstr(vfs, "varying vec4 v_color;") != NULL);
    assert(strstr(vfs, "gl_FragColor") != NULL);
    free(vvs);
    free(vfs);

    puts("FILL_BATCH_AND_VITA_OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            tdp = Path(td)
            (tdp / "gfx").mkdir()
            (tdp / "gfx/gl.h").write_text(
                "typedef unsigned int GLuint;\n"
                "typedef unsigned int GLenum;\n"
                "typedef unsigned int GLbitfield;\n"
                "typedef int GLint;\n"
                "typedef int GLsizei;\n"
                "typedef ptrdiff_t GLintptr;\n"
                "typedef ptrdiff_t GLsizeiptr;\n"
                "typedef float GLfloat;\n"
                "typedef unsigned char GLboolean;\n"
                "typedef char GLchar;\n"
                "#define GL_FALSE 0\n"
                "#define GL_TRUE 1\n"
                "#define GL_ZERO 0\n"
                "#define GL_ONE 1\n"
                "#define GL_SRC_ALPHA 0x0302\n"
                "#define GL_ONE_MINUS_SRC_ALPHA 0x0303\n"
                "#define GL_DST_ALPHA 0x0304\n"
                "#define GL_DST_COLOR 0x0306\n"
                "#define GL_ONE_MINUS_SRC_COLOR 0x0301\n"
                "#define GL_CONSTANT_COLOR 0x8001\n"
                "#define GL_CONSTANT_ALPHA 0x8003\n"
                "#define GL_ONE_MINUS_CONSTANT_ALPHA 0x8004\n"
                "#define GL_FUNC_ADD 0x8006\n"
                "#define GL_MIN 0x8007\n"
                "#define GL_MAX 0x8008\n"
                "#define GL_FUNC_REVERSE_SUBTRACT 0x800B\n"
                "#define GL_BLEND 0x0BE2\n"
                "#define GL_SCISSOR_TEST 0x0C11\n"
                "#define GL_TEXTURE_2D 0x0DE1\n"
                "#define GL_TEXTURE0 0x84C0\n"
                "#define GL_TEXTURE1 0x84C1\n"
                "#define GL_TEXTURE_MAG_FILTER 0x2800\n"
                "#define GL_TEXTURE_MIN_FILTER 0x2801\n"
                "#define GL_TEXTURE_WRAP_S 0x2802\n"
                "#define GL_TEXTURE_WRAP_T 0x2803\n"
                "#define GL_NEAREST 0x2600\n"
                "#define GL_LINEAR 0x2601\n"
                "#define GL_CLAMP_TO_EDGE 0x812F\n"
                "#define GL_UNPACK_ALIGNMENT 0x0CF5\n"
                "#define GL_UNPACK_ROW_LENGTH 0x0CF2\n"
                "#define GL_RED 0x1903\n"
                "#define GL_UNSIGNED_BYTE 0x1401\n"
                "#define GL_UNSIGNED_SHORT 0x1403\n"
                "#define GL_FLOAT 0x1406\n"
                "#define GL_TRIANGLES 0x0004\n"
                "#define GL_ARRAY_BUFFER 0x8892\n"
                "#define GL_ELEMENT_ARRAY_BUFFER 0x8893\n"
                "#define GL_STATIC_DRAW 0x88E4\n"
                "#define GL_STREAM_DRAW 0x88E0\n"
                "#define GL_VERTEX_SHADER 0x8B31\n"
                "#define GL_FRAGMENT_SHADER 0x8B30\n"
                "#define GL_COMPILE_STATUS 0x8B81\n"
                "#define GL_LINK_STATUS 0x8B82\n"
                "#define GL_INFO_LOG_LENGTH 0x8B84\n"
                "#define GL_DRAW_FRAMEBUFFER 0x8CA9\n"
                "#define GL_COLOR_BUFFER_BIT 0x4000\n"
                "#define GFX_UNIFORM_VALID(loc) ((loc) >= 0)\n"
                "void glGenBuffers(GLsizei, GLuint *);\n"
                "void glGenVertexArrays(GLsizei, GLuint *);\n"
                "void glBindVertexArray(GLuint);\n"
                "void glBindBuffer(GLenum, GLuint);\n"
                "void glBufferData(GLenum, GLsizeiptr, const void *, GLenum);\n"
                "void glBufferSubData(GLenum, GLintptr, GLsizeiptr, const void *);\n"
                "void glEnableVertexAttribArray(GLuint);\n"
                "void glVertexAttribPointer(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);\n"
                "void glDrawElements(GLenum, GLsizei, GLenum, const void *);\n"
                "GLuint glCreateProgram(void);\n"
                "GLuint glCreateShader(GLenum);\n"
                "void glShaderSource(GLuint, GLsizei, const GLchar *const *, const GLint *);\n"
                "void glCompileShader(GLuint);\n"
                "void glGetShaderiv(GLuint, GLenum, GLint *);\n"
                "void glGetShaderInfoLog(GLuint, GLsizei, GLsizei *, GLchar *);\n"
                "void glAttachShader(GLuint, GLuint);\n"
                "void glDetachShader(GLuint, GLuint);\n"
                "void glDeleteShader(GLuint);\n"
                "void glBindAttribLocation(GLuint, GLuint, const GLchar *);\n"
                "void glLinkProgram(GLuint);\n"
                "void glGetProgramiv(GLuint, GLenum, GLint *);\n"
                "void glGetProgramInfoLog(GLuint, GLsizei, GLsizei *, GLchar *);\n"
                "GLint glGetUniformLocation(GLuint, const GLchar *);\n"
                "void glUseProgram(GLuint);\n"
                "void glUniformMatrix4fv(GLint, GLsizei, GLboolean, const GLfloat *);\n"
                "void glUniform1i(GLint, GLint);\n"
                "void glUniform1f(GLint, GLfloat);\n"
                "void glUniform2i(GLint, GLint, GLint);\n"
                "void glUniform2f(GLint, GLfloat, GLfloat);\n"
                "void glUniform4f(GLint, GLfloat, GLfloat, GLfloat, GLfloat);\n"
                "void glEnable(GLenum);\n"
                "void glDisable(GLenum);\n"
                "GLboolean glIsEnabled(GLenum);\n"
                "void glScissor(GLint, GLint, GLsizei, GLsizei);\n"
                "void glBlendEquationSeparate(GLenum, GLenum);\n"
                "void glBlendFuncSeparate(GLenum, GLenum, GLenum, GLenum);\n"
                "void glBlendColor(GLfloat, GLfloat, GLfloat, GLfloat);\n"
                "void glActiveTexture(GLenum);\n"
                "void glBindTexture(GLenum, GLuint);\n"
                "void glTexParameteri(GLenum, GLenum, GLint);\n"
                "void glGetTexParameteriv(GLenum, GLenum, GLint *);\n"
                "void glGetIntegerv(GLenum, GLint *);\n"
                "void glPixelStorei(GLenum, GLint);\n"
                "void glTexSubImage2D(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);\n"
                "GLint glGetAttribLocation(GLuint, const GLchar *);\n"
                "void glClearColor(GLfloat, GLfloat, GLfloat, GLfloat);\n"
                "void glClear(GLbitfield);\n",
                encoding="utf-8",
            )
            harness_c = tdp / "fill_batch_test.c"
            harness_c.write_text(harness, encoding="utf-8")
            exe = tdp / "fill_batch_test"
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
                "-Wno-unused-function",
                f"-I{tdp}", f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{LIBSYS4_INC}", "-I/usr/include/cglm",
                str(harness_c),
                str(LIBSYS4_SRC / "system.c"),
                *sdl_flags, "-lm", "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(exe)], text=True, timeout=20)
            self.assertEqual(out.strip().splitlines()[-1], "FILL_BATCH_AND_VITA_OK")

    def test_3d_height_detector_retry_guard_and_empty_shadow_skip(self):
        """Verify 3D height_detector_failed caching, empty shadow pass skip, and billboard VBO orphan."""
        reign_fn = extract_c_function(ROOT / "src/3d/reign.c", "bool RE_instance_calc_height_ex(")
        self.assertIn("instance->height_detector_failed", reign_fn)
        reign_src = (ROOT / "src/3d/reign.c").read_text(encoding="utf-8")
        self.assertGreaterEqual(reign_src.count("height_detector_failed = false;"), 2)

        shadow_fn = extract_c_function(ROOT / "src/3d/renderer.c", "static bool render_shadow_map(")
        self.assertIn("if (!has_shadow_frustum)", shadow_fn)
        self.assertIn("return false;", shadow_fn)
        self.assertIn("return true;", shadow_fn)

        render_model_fn = extract_c_function(ROOT / "src/3d/renderer.c", "static void render_model(")
        self.assertIn("r->frame_uniforms.shadow_map_valid", render_model_fn)

        billboard_fn = extract_c_function(ROOT / "src/3d/renderer.c", "static void render_billboard(")
        self.assertRegex(
            billboard_fn,
            r"glBufferData\s*\(\s*GL_ARRAY_BUFFER\s*,\s*sizeof\s*\(\s*vertices\s*\)\s*,\s*NULL\s*,\s*GL_STREAM_DRAW\s*\)\s*;\s*glBufferSubData",
        )

    def test_fill_rects_batch_gles3_pixel_exact(self):
        """Real Mesa GLES 3.0 pixel-for-pixel equivalence between gfx_fill_rects_batch and scalar gfx_fill*."""
        includes = find_gles_env()
        if not includes:
            self.skipTest("SDL2, cglm or GLES3 headers unavailable")

        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "system4.h"
#include "gfx/gl.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/shader_cache.h"
#include "xsystem4.h"

struct config config = {
	.game_name = "fill-batch-gles3",
	.view_width = 320,
	.view_height = 240,
};
bool scene_is_dirty = false;
void modifier_on_frame(void) {}
void icon_init(void) {}
void icon_fini(void) {}

static void fill_pattern_bg(Texture *t)
{
	int w = t->w, h = t->h;
	uint8_t *px = xmalloc((size_t)w * (size_t)h * 4);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			size_t i = ((size_t)y * (size_t)w + (size_t)x) * 4;
			px[i + 0] = (uint8_t)((x * 7 + y * 3) & 255);
			px[i + 1] = (uint8_t)((x * 5 + y * 11) & 255);
			px[i + 2] = (uint8_t)((x * 13 + y * 2) & 255);
			px[i + 3] = (uint8_t)(40 + ((x + y) % 180));
		}
	}
	gfx_init_texture_with_pixels(t, w, h, px);
	free(px);
}

static void assert_same_pixels(Texture *a, Texture *b, const char *label)
{
	assert(a->w == b->w && a->h == b->h);
	uint8_t *pa = gfx_get_pixels(a);
	uint8_t *pb = gfx_get_pixels(b);
	assert(pa && pb);
	size_t n = (size_t)a->w * (size_t)a->h * 4;
	int max_diff = 0;
	for (size_t i = 0; i < n; i++) {
		int d = abs((int)pa[i] - (int)pb[i]);
		if (d > max_diff)
			max_diff = d;
	}
	if (max_diff != 0) {
		fprintf(stderr, "MISMATCH in %s: max_diff=%d\n", label, max_diff);
		assert(max_diff == 0);
	}
	free(pa);
	free(pb);
}

static void run_mode_test(enum gfx_fill_rect_mode mode, const char *label,
		const struct gfx_fill_rect *rects, int count, const Rectangle *clip)
{
	Texture ref = {0}, bat = {0};
	ref.w = bat.w = 160;
	ref.h = bat.h = 120;
	fill_pattern_bg(&ref);
	fill_pattern_bg(&bat);

	gfx_set_draw_clip(clip);
	gfx_begin_draw_target(&ref);
	for (int i = 0; i < count; i++) {
		const struct gfx_fill_rect *r = &rects[i];
		switch (mode) {
		case GFX_FILL_RECT_RGB:
			gfx_fill(&ref, r->x, r->y, r->w, r->h, r->r, r->g, r->b);
			break;
		case GFX_FILL_RECT_AMAP:
			gfx_fill_amap(&ref, r->x, r->y, r->w, r->h, r->a);
			break;
		case GFX_FILL_RECT_ALPHA_COLOR:
			gfx_fill_alpha_color(&ref, r->x, r->y, r->w, r->h, r->r, r->g, r->b, r->a);
			break;
		case GFX_FILL_RECT_WITH_ALPHA:
			gfx_fill_with_alpha(&ref, r->x, r->y, r->w, r->h, r->r, r->g, r->b, r->a);
			break;
		}
	}
	gfx_end_draw_target();

	gfx_begin_draw_target(&bat);
	gfx_fill_rects_batch(&bat, mode, rects, count);
	gfx_end_draw_target();
	gfx_set_draw_clip(NULL);

	assert_same_pixels(&ref, &bat, label);
	gfx_delete_texture(&ref);
	gfx_delete_texture(&bat);
}

int main(void)
{
	gfx_init();
	gfx_draw_init();

	struct gfx_fill_rect mixed[] = {
		{ -10, -5, 40, 30, 220, 40, 80, 128 },
		{ 15, 10, 50, 40, 30, 200, 110, 192 },
		{ 40, 25, 45, 45, 90, 60, 250, 64 },
		{ 130, 95, 50, 50, 255, 255, 0, 255 },
		{ 20, 20, 0, 10, 10, 10, 10, 10 },
		{ 500, 500, 10, 10, 10, 10, 10, 10 },
	};
	Rectangle clip = { 12, 8, 120, 90 };

	run_mode_test(GFX_FILL_RECT_RGB, "RGB", mixed, 6, NULL);
	run_mode_test(GFX_FILL_RECT_AMAP, "AMAP", mixed, 6, NULL);
	run_mode_test(GFX_FILL_RECT_ALPHA_COLOR, "ALPHA_COLOR", mixed, 6, NULL);
	run_mode_test(GFX_FILL_RECT_WITH_ALPHA, "WITH_ALPHA", mixed, 6, NULL);
	run_mode_test(GFX_FILL_RECT_AMAP, "AMAP_CLIPPED", mixed, 6, &clip);
	run_mode_test(GFX_FILL_RECT_ALPHA_COLOR, "ALPHA_COLOR_CLIPPED", mixed, 6, &clip);

	// Evenicle 1 cave fog-of-war circular reveal: 40 vertical strips overlapping across 3 cells
	struct gfx_fill_rect circle[120];
	int nc = 0;
	for (int c = 0; c < 3; c++) {
		int cx = 40 + c * 14, cy = 60 + c * 5, rad = 19;
		for (int dx = -rad; dx <= rad && nc < 120; dx++) {
			int span = (int)floorf(sqrtf((float)(rad * rad - dx * dx)));
			circle[nc++] = (struct gfx_fill_rect){
				.x = cx + dx, .y = cy - span, .w = 1, .h = span * 2 + 1,
				.r = 0, .g = 0, .b = 0, .a = 255
			};
		}
	}
	run_mode_test(GFX_FILL_RECT_AMAP, "EVENICLE_CIRCLE_AMAP", circle, nc, NULL);

	assert(glGetError() == GL_NO_ERROR);
	puts("GLES3_FILL_BATCH_PIXEL_EXACT_OK");
	return 0;
}
"""
        lib = ROOT / "subprojects/libsys4"
        with tempfile.TemporaryDirectory() as td:
            directory = Path(td)
            src = directory / "fill_batch_gles3.c"
            src.write_text(harness, encoding="utf-8")
            exe = directory / "fill_batch_gles3"
            subprocess.run([
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-type-limits",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                *(f"-I{path}" for path in includes),
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{lib / 'include'}",
                str(src),
                str(ROOT / "src/video.c"),
                str(ROOT / "src/draw.c"),
                str(ROOT / "src/shader_cache.c"),
                str(lib / "src/system.c"),
                str(lib / "src/string.c"),
                str(lib / "src/file.c"),
                str(lib / "src/utfsjis.c"),
                str(lib / "src/hashtable.c"),
                "-Wl,--gc-sections",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lz", "-lm",
                "-o", str(exe),
            ], check=True)
            env = os.environ.copy()
            env["SDL_VIDEODRIVER"] = "offscreen"
            env.pop("LIBGL_ALWAYS_SOFTWARE", None)
            res = subprocess.run([str(exe)], cwd=str(directory), env=env,
                                 capture_output=True, text=True, check=True)
            self.assertIn("GLES3_FILL_BATCH_PIXEL_EXACT_OK", res.stdout)


if __name__ == "__main__":
    unittest.main()
