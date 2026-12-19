#!/usr/bin/env python3
"""Native C regression tests for Issue #378 (Rance 01 ENG black bar on UI text)
and Issue #377 (Rance 03 ENG clipped outlined UI text + shifted cooldown badge).

Compiles the real production C sources (src/parts/construction.c, src/hacks.c,
src/text.c) directly against minimal in-memory stubs without requiring a GL
context or game assets.

Run: python3 xsystem4/test/native/test_rance01_rance03_ui_text_regressions.py
"""

from __future__ import annotations

import unittest

from test_evenicle2_regressions import LIBSYS4_CORE, ROOT, compile_and_run


class Rance01AndRance03UITextRegressionTests(unittest.TestCase):
    def test_issue378_cproc_create_copy_text_clears_unpainted_black_bar(self) -> None:
        """Issue #378: PARTS_CP_CREATE + COPY_TEXT / ALPHA_BLEND_TEXT / ONLY_ALPHA_TEXT
        must clear an unpainted RGBA canvas to transparent so fractional-width margins
        do not remain opaque black, while preserving Create+Fill, Create+Fill+CopyText,
        CreatePixelOnly, Create+DrawText, and multi-op CopyText."""
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "asset_manager.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "parts.h"
#include "parts_internal.h"
#include "xsystem4.h"

/* Stub GL calls invoked by parts_build_construction_process() */
#define glEnable(x) ((void)(x))
#define glBlendEquationSeparate(a, b) ((void)(a), (void)(b))
#define glBlendFuncSeparate(a, b, c, d) ((void)(a), (void)(b), (void)(c), (void)(d))

struct config config = { .text_x_scale = 1.0f };
struct ain *ain = NULL;
bool game_okusama = false;
bool parts_v2 = false;
bool parts_frame_did_heavy_load = false;

#define MAX_MOCK_TEX 32
struct mock_tex {
    bool used;
    int w, h;
    SDL_Color *px;
};
static struct mock_tex g_tex[MAX_MOCK_TEX];
static int g_next_tex_id = 1;

static struct mock_tex *get_tex(const Texture *t) {
    if (!t || t->handle == 0 || t->handle >= MAX_MOCK_TEX) return NULL;
    return g_tex[t->handle].used ? &g_tex[t->handle] : NULL;
}

static GLuint alloc_tex(int w, int h, SDL_Color fill) {
    assert(g_next_tex_id < MAX_MOCK_TEX);
    GLuint id = (GLuint)g_next_tex_id++;
    g_tex[id].used = true;
    g_tex[id].w = w;
    g_tex[id].h = h;
    g_tex[id].px = calloc((size_t)w * (size_t)h, sizeof(SDL_Color));
    assert(g_tex[id].px != NULL);
    for (int i = 0; i < w * h; i++)
        g_tex[id].px[i] = fill;
    return id;
}

static SDL_Color px_at(const Texture *t, int x, int y) {
    struct mock_tex *mt = get_tex(t);
    assert(mt != NULL && x >= 0 && x < mt->w && y >= 0 && y < mt->h);
    return mt->px[(size_t)y * (size_t)mt->w + (size_t)x];
}

void gfx_delete_texture(Texture *t) {
    if (t && t->handle > 0 && t->handle < MAX_MOCK_TEX && g_tex[t->handle].used) {
        free(g_tex[t->handle].px);
        memset(&g_tex[t->handle], 0, sizeof(g_tex[t->handle]));
    }
    if (t) memset(t, 0, sizeof(*t));
}

void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color color) {
    memset(t, 0, sizeof(*t));
    t->w = w;
    t->h = h;
    t->handle = alloc_tex(w, h, color);
}

void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color color) {
    memset(t, 0, sizeof(*t));
    t->w = w;
    t->h = h;
    t->opaque = true;
    t->handle = alloc_tex(w, h, (SDL_Color){color.r, color.g, color.b, 255});
}

void gfx_init_texture_blank(Texture *t, int w, int h) {
    gfx_init_texture_rgba(t, w, h, (SDL_Color){0, 0, 0, 0});
}

void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *pixels) {
    gfx_init_texture_rgba(t, w, h, (SDL_Color){0, 0, 0, 0});
    struct mock_tex *mt = get_tex(t);
    memcpy(mt->px, pixels, (size_t)w * (size_t)h * sizeof(SDL_Color));
}

void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)t; (void)cg; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_register_reset_callback(void (*cb)(void *), void *user) { (void)cb; (void)user; }
void gfx_begin_draw_target(Texture *dst) { (void)dst; }
void gfx_end_draw_target(void) {}

void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    struct mock_tex *mt = get_tex(dst);
    assert(mt != NULL);
    for (int yy = max(0, y); yy < min(mt->h, y + h); yy++) {
        for (int xx = max(0, x); xx < min(mt->w, x + w); xx++) {
            SDL_Color *p = &mt->px[(size_t)yy * (size_t)mt->w + (size_t)xx];
            p->r = (uint8_t)r; p->g = (uint8_t)g; p->b = (uint8_t)b; /* preserves dst alpha, matching draw.c */
        }
    }
}

void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    struct mock_tex *mt = get_tex(dst);
    assert(mt != NULL);
    for (int yy = max(0, y); yy < min(mt->h, y + h); yy++) {
        for (int xx = max(0, x); xx < min(mt->w, x + w); xx++) {
            mt->px[(size_t)yy * (size_t)mt->w + (size_t)xx] = (SDL_Color){(uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a};
        }
    }
}

void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a) {
    struct mock_tex *mt = get_tex(dst);
    assert(mt != NULL);
    for (int yy = max(0, y); yy < min(mt->h, y + h); yy++) {
        for (int xx = max(0, x); xx < min(mt->w, x + w); xx++) {
            mt->px[(size_t)yy * (size_t)mt->w + (size_t)xx].a = (uint8_t)a;
        }
    }
}

void gfx_fill_alpha_color(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_fill_add(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_fill_multiply(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_draw_line(Texture *dst, int x0, int y0, int x1, int y1, int r, int g, int b) {
    (void)dst; (void)x0; (void)y0; (void)x1; (void)y1; (void)r; (void)g; (void)b;
}
void gfx_draw_line_to_amap(Texture *dst, int x0, int y0, int x1, int y1, int a) {
    (void)dst; (void)x0; (void)y0; (void)x1; (void)y1; (void)a;
}
void gfx_copy(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_blend_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_blend_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_blend_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_stretch_blend_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) {
    (void)dst; (void)dx; (void)dy; (void)dw; (void)dh; (void)src; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_stretch_blend_straight_alpha(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) {
    (void)dst; (void)dx; (void)dy; (void)dw; (void)dh; (void)src; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_stretch_with_alpha_map(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) {
    (void)dst; (void)dx; (void)dy; (void)dw; (void)dh; (void)src; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_stretch_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) {
    (void)dst; (void)dx; (void)dy; (void)dw; (void)dh; (void)src; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_grayscale(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_color_reverse(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_width_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h; (void)blur;
}
void gfx_copy_height_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h; (void)blur;
}
void gfx_blur_rgb_to_fresh(Texture *dst, Texture *src, int blur, bool vertical) {
    (void)dst; (void)src; (void)blur; (void)vertical;
}
void gfx_draw_shape_mask(Texture *dst, int x, int y, int w, int h, const uint8_t *cov, SDL_Color col, int mode) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)cov; (void)col; (void)mode;
}

float gfx_size_text(struct text_style *ts, const char *text) {
    /* Simulate fractional .fnl glyph width (7.4 px/char) so sum(ceil)=8*N > ceil(sum)=ceil(7.4*N). */
    (void)ts;
    return (float)strlen(text) * 7.4f;
}

float gfx_render_text_mode(Texture *dst, float x, int y, char *msg, struct text_style *ts, enum text_render_mode mode) {
    struct mock_tex *mt = get_tex(dst);
    assert(mt != NULL);
    int w = (int)ceilf(gfx_size_text(ts, msg));
    int h = (int)ceilf(ts->size);
    for (int yy = max(0, y); yy < min(mt->h, y + h); yy++) {
        for (int xx = max(0, (int)x); xx < min(mt->w, (int)x + w); xx++) {
            SDL_Color *p = &mt->px[(size_t)yy * (size_t)mt->w + (size_t)xx];
            if (mode == RENDER_ALPHA_ONLY) {
                p->a = 255;
            } else if (mode == RENDER_BLENDED) {
                p->r = ts->color.r; p->g = ts->color.g; p->b = ts->color.b;
            } else {
                p->r = ts->color.r; p->g = ts->color.g; p->b = ts->color.b; p->a = 255;
            }
        }
    }
    return (float)w;
}

int parts_get_modifier_font_scale(void) { return 100; }
int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_overflow_guard_enabled(void) { return 0; }
struct text_style parts_get_effective_text_style_pct(const struct text_style *src, int pct) { (void)pct; return *src; }
char *parts_prepare_display_text(const char *s) { (void)s; return NULL; }
bool parts_uses_mixed_display_text(void) { return false; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
bool asset_exists_by_name(enum asset_type type, const char *name, int *no) { (void)type; (void)name; (void)no; return false; }
struct cg *asset_cg_load_by_name(const char *name, int *no) { (void)name; (void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
bool parts_render_pass_suspend(void) { return false; }
void parts_render_pass_resume(bool r) { (void)r; }
void parts_common_free_alpha_mask(struct parts_common *c) { (void)c; }
void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) { (void)p; c->w = w; c->h = h; }
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h) {
    (void)p; (void)c; (void)x; (void)y; (void)w; (void)h;
}
void parts_dirty(struct parts *p) { (void)p; }
static struct parts g_part;
struct parts *parts_get(int no) { (void)no; return &g_part; }
struct parts *parts_try_get(int no) { (void)no; return &g_part; }
struct parts_construction_process *parts_get_construction_process(struct parts *p, int state) {
    p->states[state].type = PARTS_CONSTRUCTION_PROCESS;
    return &p->states[state].cproc;
}

#include "parts/construction.c"

static void reset_part(void) {
    parts_clear_construction_process(&g_part.states[0].cproc);
    gfx_delete_texture(&g_part.states[0].cproc.common.texture);
    memset(&g_part, 0, sizeof(g_part));
    TAILQ_INIT(&g_part.states[0].cproc.ops);
    g_part.states[0].type = PARTS_CONSTRUCTION_PROCESS;
}

int main(void) {
    /* 1. Rance 01 EN: Create(canvas_w > ceil(gfx_size_text)) + CopyText -> right margin MUST be alpha=0! */
    reset_part();
    struct string *s1 = make_string("Ribbit MkI stands before me!", 28);
    assert(PE_AddCreateToPartsConstructionProcess(1, 224, 24, 1));
    assert(PE_AddCopyTextToPartsConstructionProcess(1, 0, 0, s1, 256, 20, 255, 255, 255, 0.f, 0, 0, 0, 1.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    Texture *t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 10, 10).a == 255 && px_at(t, 10, 10).r == 255);
    for (int x = 208; x < 224; x++) {
        SDL_Color p = px_at(t, x, 10);
        assert(p.a == 0); /* No opaque black bar! */
    }
    free_string(s1);

    /* 2. Multi-op Create + CopyText (line 1) + CopyText (line 2): line 1 is NOT wiped, margins are alpha=0 */
    reset_part();
    struct string *l1 = make_string("Line1", 5);
    struct string *l2 = make_string("Line2", 5);
    assert(PE_AddCreateToPartsConstructionProcess(1, 120, 48, 1));
    assert(PE_AddCopyTextToPartsConstructionProcess(1, 4, 0, l1, 256, 20, 200, 10, 10, 0.f, 0, 0, 0, 0.f, 0, 0, 1));
    assert(PE_AddCopyTextToPartsConstructionProcess(1, 4, 24, l2, 256, 20, 10, 200, 10, 0.f, 0, 0, 0, 0.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 0, 10).a == 0);     /* Left margin transparent */
    assert(px_at(t, 10, 10).a == 255 && px_at(t, 10, 10).r == 200); /* Line 1 intact */
    assert(px_at(t, 10, 30).a == 255 && px_at(t, 10, 30).g == 200); /* Line 2 intact */
    assert(px_at(t, 100, 10).a == 0);   /* Right margin transparent */
    assert(px_at(t, 100, 30).a == 0);
    free_string(l1);
    free_string(l2);

    /* 3. Create + AlphaBlendText / OnlyAlphaText -> margins alpha=0 */
    reset_part();
    struct string *hi = make_string("Hi", 2);
    assert(PE_AddCreateToPartsConstructionProcess(1, 80, 24, 1));
    assert(PE_AddAlphaBlendTextToPartsConstructionProcess(1, 0, 0, hi, 256, 18, 255, 255, 255, 0.f, 0, 0, 0, 1.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 5, 5).a == 255);
    assert(px_at(t, 60, 5).a == 0);

    reset_part();
    assert(PE_AddCreateToPartsConstructionProcess(1, 80, 24, 1));
    assert(PE_AddOnlyAlphaTextToPartsConstructionProcess(1, 0, 0, hi, 256, 18, 255, 255, 255, 0.f, 0, 0, 0, 0.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 5, 5).a == 255);
    assert(px_at(t, 60, 5).a == 0);

    /* 4. Create + Fill (no FillAMap) -> MUST stay opaque (255, 0, 0, 255)! */
    reset_part();
    assert(PE_AddCreateToPartsConstructionProcess(1, 64, 32, 1));
    assert(PE_AddFillToPartsConstructionProcess(1, 0, 0, 64, 32, 255, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 32, 16).r == 255 && px_at(t, 32, 16).a == 255);

    /* 5. Create + Fill + CopyText -> filled background outside text rect MUST be preserved! */
    reset_part();
    assert(PE_AddCreateToPartsConstructionProcess(1, 100, 24, 1));
    assert(PE_AddFillToPartsConstructionProcess(1, 0, 0, 100, 24, 10, 20, 30, 1));
    assert(PE_AddCopyTextToPartsConstructionProcess(1, 0, 0, hi, 256, 18, 255, 255, 255, 0.f, 0, 0, 0, 0.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 80, 10).r == 10 && px_at(t, 80, 10).g == 20 && px_at(t, 80, 10).b == 30 && px_at(t, 80, 10).a == 255);

    /* 6. CreatePixelOnly + CopyText -> pixel-only surface stays opaque */
    reset_part();
    assert(PE_AddCreatePixelOnlyToPartsConstructionProcess(1, 100, 24, 1));
    assert(PE_AddCopyTextToPartsConstructionProcess(1, 0, 0, hi, 256, 18, 255, 255, 255, 0.f, 0, 0, 0, 0.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(t->opaque == true);
    assert(px_at(t, 80, 10).a == 255);

    /* 7. Create + DrawText (RENDER_BLENDED) -> preserves opaque Create canvas */
    reset_part();
    assert(PE_AddCreateToPartsConstructionProcess(1, 100, 24, 1));
    assert(PE_AddDrawTextToPartsConstructionProcess(1, 0, 0, hi, 256, 18, 255, 255, 255, 0.f, 0, 0, 0, 0.f, 0, 0, 1));
    assert(PE_BuildPartsConstructionProcess(1, 1));
    t = &g_part.states[0].cproc.common.texture;
    assert(px_at(t, 80, 10).a == 255);

    free_string(hi);
    reset_part();
    puts("ISSUE378_OK");
    return 0;
}
"""
        out = compile_and_run(harness, LIBSYS4_CORE, ["-lz", "-lm"])
        self.assertEqual(out.strip(), "ISSUE378_OK")

    def test_issue377_rance03_mg_detection_and_cooldown_bytecode_patches(self) -> None:
        """Issue #377 Parts A & B (hacks.c):
        - Detects game_rance03 across AIN v6..v11 and sets game_rance03_mg ONLY for
          English Rance 03 (not JP Shift-JIS with ASCII trail bytes, not CN GBK), even
          when ain->strings contains Japanese Shift-JIS asset paths.
        - Patches SkillSelector cooldown (-30, 18) -> (59, 16) across:
          * original JP/CN PUSH 8; REF; F_PUSH -30.f; F_PUSH 18.f; CALLMETHOD Parts@setPos
          * recompiled ENG PUSH 9; SR_REF; F_PUSH -30.f; F_PUSH 18.f; CALLMETHOD Parts@setPos#1 (nr_args=1)
          * integer PUSH -30; ITOF; PUSH 18; ITOF; CALLMETHOD Parts@setPos
          * AIN v11 function containing 14-byte CALLHLL before F_PUSH -30.f
          * fallback SkillSelector@init when SkillSelector@setPartsPos lacks the call
          * skips ambiguous duplicate sites without modifying bytecode.
        """
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/buffer.h"
#include "system4/hashtable.h"
#include "system4/instructions.h"
#include "system4/little_endian.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "xsystem4.h"

struct config config;
bool message_layout_init_rance03(struct ain *a) { (void)a; return false; }
void escalayer_reboot_replace_cn_ui_text(struct string **strings, int nr_strings) { (void)strings; (void)nr_strings; }
void apply_game_specific_hacks(struct ain *ain);

static void add_struct(struct ain *a, const char *name) {
    a->structures = xrealloc(a->structures, (size_t)(a->nr_structures + 1) * sizeof(*a->structures));
    memset(&a->structures[a->nr_structures], 0, sizeof(*a->structures));
    a->structures[a->nr_structures++].name = xstrdup(name);
}

static void add_global(struct ain *a, const char *name) {
    a->globals = xrealloc(a->globals, (size_t)(a->nr_globals + 1) * sizeof(*a->globals));
    memset(&a->globals[a->nr_globals], 0, sizeof(*a->globals));
    a->globals[a->nr_globals++].name = xstrdup(name);
}

static int add_func(struct ain *a, const char *name, uint32_t addr, int nr_args) {
    int idx = a->nr_functions;
    a->functions = xrealloc(a->functions, (size_t)(idx + 1) * sizeof(*a->functions));
    memset(&a->functions[idx], 0, sizeof(*a->functions));
    a->functions[idx].name = xstrdup(name);
    a->functions[idx].address = addr;
    a->functions[idx].nr_args = nr_args;
    a->nr_functions++;
    return idx;
}

static void add_string(struct ain *a, const char *s) {
    a->strings = xrealloc(a->strings, (size_t)(a->nr_strings + 1) * sizeof(*a->strings));
    a->strings[a->nr_strings++] = make_string(s, strlen(s));
}

static void add_message(struct ain *a, const char *s) {
    a->messages = xrealloc(a->messages, (size_t)(a->nr_messages + 1) * sizeof(*a->messages));
    a->messages[a->nr_messages++] = make_string(s, strlen(s));
}

static void emit_op0(struct buffer *b, enum opcode op) {
    buffer_write_int16(b, op);
}
static void emit_op1(struct buffer *b, enum opcode op, uint32_t a0) {
    buffer_write_int16(b, op);
    buffer_write_int32(b, a0);
}
static void emit_fpush(struct buffer *b, float f) {
    union { float f; uint32_t i; } u = { .f = f };
    emit_op1(b, F_PUSH, u.i);
}
static float read_f32(const uint8_t *code, uint32_t off) {
    union { float f; uint32_t i; } u = { .i = LittleEndian_getDW(code, off) };
    return u.f;
}

static void init_r03_base(struct ain *a, int version) {
    memset(a, 0, sizeof(*a));
    a->version = version;
    add_struct(a, "CMessageTextView");
    add_global(a, "g_playerCommonParam");
    add_func(a, "SceneCamp@onClickSaveLion", 0, 0);
}

static void run_hacks(struct ain *a) {
    if (a->_func_ht) { ht_free(a->_func_ht); a->_func_ht = NULL; }
    if (a->_struct_ht) { ht_free(a->_struct_ht); a->_struct_ht = NULL; }
    ain_index_functions(a);
    ain_index_structures(a);
    apply_game_specific_hacks(a);
}

static void free_mock_ain(struct ain *a) {
    if (a->_func_ht) ht_free(a->_func_ht);
    if (a->_struct_ht) ht_free(a->_struct_ht);
    for (int i = 0; i < a->nr_structures; i++) free(a->structures[i].name);
    for (int i = 0; i < a->nr_globals; i++) free(a->globals[i].name);
    for (int i = 0; i < a->nr_functions; i++) free(a->functions[i].name);
    for (int i = 0; i < a->nr_strings; i++) free_string(a->strings[i]);
    for (int i = 0; i < a->nr_messages; i++) free_string(a->messages[i]);
    free(a->structures); free(a->globals); free(a->functions);
    free(a->strings); free(a->messages); free(a->code);
    memset(a, 0, sizeof(*a));
}

int main(void) {
    /* 1. Rance 03 ENG (v8) with English messages AND Japanese SJIS asset paths in ain->strings,
     *    plus recompiled SkillSelector@setPartsPos (nr_args=1, parts[9] via SR_REF, Parts@setPos#1). */
    {
        struct ain a;
        init_r03_base(&a, 8);
        for (int i = 0; i < 40; i++) {
            add_string(&a, "\x83\x56\x83\x58\x81\x5e\x83\x4a\x81\x5b\x83\x68\x81\x5e\x83\x58\x83\x4c\x83\x8b");
        }
        add_message(&a, "I have to get out of here and rescue Sill from Leazas Castle!");
        add_message(&a, "Rance used Rance Slash! Helmanian Infantry Squad took 42 damage!");

        int set_pos_other = add_func(&a, "Parts@setPos", 0, 3);
        (void)set_pos_other;
        int set_pos_ov = add_func(&a, "Parts@setPos#1", 0, 2);

        struct buffer code;
        buffer_init(&code, NULL, 0);
        uint32_t fn_addr = (uint32_t)code.index;
        emit_op1(&code, PUSH, 9);
        emit_op1(&code, SR_REF, 3);
        uint32_t x_off = (uint32_t)code.index + 2;
        emit_fpush(&code, -30.f);
        uint32_t y_off = (uint32_t)code.index + 2;
        emit_fpush(&code, 18.f);
        emit_op1(&code, CALLMETHOD, (uint32_t)set_pos_ov);
        emit_op0(&code, RETURN);
        add_func(&a, "SkillSelector@setPartsPos", fn_addr, 1);
        a.code = code.buf;
        a.code_size = code.index;

        run_hacks(&a);
        assert(game_rance03 == true);
        assert(game_rance03_mg == true);
        assert(sys4_text_is_gbk == false);
        assert(fabsf(read_f32(a.code, x_off) - 59.f) < 0.001f);
        assert(fabsf(read_f32(a.code, y_off) - 16.f) < 0.001f);
        free_mock_ain(&a);
    }

    /* 2. Rance 03 JP (v6) with Shift-JIS messages (including ASCII trail bytes 0x41-0x7A)
     *    and original PUSH 8; REF; F_PUSH -30.f; F_PUSH 18.f; CALLMETHOD Parts@setPos. */
    {
        struct ain a;
        init_r03_base(&a, 6);
        for (int i = 0; i < 40; i++) {
            add_message(&a, "\x83\x4a\x81\x5b\x83\x68\x83\x58\x83\x4c\x83\x8b\x82\xa0\x82\xa2\x82\xa4\x82\xa6\x82\xa8");
        }
        int set_pos = add_func(&a, "Parts@setPos", 0, 2);

        struct buffer code;
        buffer_init(&code, NULL, 0);
        uint32_t fn_addr = (uint32_t)code.index;
        emit_op1(&code, PUSH, 8);
        emit_op0(&code, REF);
        uint32_t x_off = (uint32_t)code.index + 2;
        emit_fpush(&code, -30.f);
        uint32_t y_off = (uint32_t)code.index + 2;
        emit_fpush(&code, 18.f);
        emit_op1(&code, CALLMETHOD, (uint32_t)set_pos);
        emit_op0(&code, RETURN);
        add_func(&a, "SkillSelector@setPartsPos", fn_addr, 0);
        a.code = code.buf;
        a.code_size = code.index;

        run_hacks(&a);
        assert(game_rance03 == true);
        assert(game_rance03_mg == false);
        assert(sys4_text_is_gbk == false);
        assert(fabsf(read_f32(a.code, x_off) - 59.f) < 0.001f);
        assert(fabsf(read_f32(a.code, y_off) - 16.f) < 0.001f);
        free_mock_ain(&a);
    }

    /* 3. Rance 03 CN (v6, GBK) -> game_rance03=true, game_rance03_mg=false, sys4_text_is_gbk=true */
    {
        struct ain a;
        init_r03_base(&a, 6);
        for (int i = 0; i < 40; i++) {
            add_message(&a, "\xc0\xbc\xcb\xb9\xd5\xfd\xd4\xda\xc7\xb0\xcd\xf9\xc0\xfb\xc8\xf8\xcb\xb9\xb3\xc7");
        }
        run_hacks(&a);
        assert(game_rance03 == true);
        assert(game_rance03_mg == false);
        assert(sys4_text_is_gbk == true);
        free_mock_ain(&a);
    }

    /* 4. Integer PUSH -30; ITOF; PUSH 18; ITOF; CALLMETHOD Parts@setPos in fallback SkillSelector@init,
     *    preceded by a 14-byte v11 CALLHLL to prove hack_instruction_width stays aligned! */
    {
        struct ain a;
        init_r03_base(&a, 11);
        int set_pos = add_func(&a, "Parts@setPos", 0, 2);

        struct buffer code;
        buffer_init(&code, NULL, 0);
        uint32_t fn_addr = (uint32_t)code.index;
        buffer_write_int16(&code, CALLHLL);
        buffer_write_int32(&code, 0);
        buffer_write_int32(&code, 1);
        buffer_write_int32(&code, 2);
        uint32_t x_off = (uint32_t)code.index + 2;
        emit_op1(&code, PUSH, (uint32_t)-30);
        emit_op0(&code, ITOF);
        uint32_t y_off = (uint32_t)code.index + 2;
        emit_op1(&code, PUSH, 18u);
        emit_op0(&code, ITOF);
        emit_op1(&code, CALLMETHOD, (uint32_t)set_pos);
        emit_op0(&code, RETURN);
        add_func(&a, "SkillSelector@init", fn_addr, 0);
        a.code = code.buf;
        a.code_size = code.index;

        run_hacks(&a);
        assert(game_rance03 == true);
        assert((int32_t)LittleEndian_getDW(a.code, x_off) == 59);
        assert((int32_t)LittleEndian_getDW(a.code, y_off) == 16);
        free_mock_ain(&a);
    }

    /* 5. Ambiguous duplicate (-30.f, 18.f) -> must NOT patch either site. */
    {
        struct ain a;
        init_r03_base(&a, 6);
        int set_pos = add_func(&a, "Parts@setPos", 0, 2);

        struct buffer code;
        buffer_init(&code, NULL, 0);
        uint32_t fn_addr = (uint32_t)code.index;
        uint32_t x1 = (uint32_t)code.index + 2;
        emit_fpush(&code, -30.f);
        emit_fpush(&code, 18.f);
        emit_op1(&code, CALLMETHOD, (uint32_t)set_pos);
        uint32_t x2 = (uint32_t)code.index + 2;
        emit_fpush(&code, -30.f);
        emit_fpush(&code, 18.f);
        emit_op1(&code, CALLMETHOD, (uint32_t)set_pos);
        emit_op0(&code, RETURN);
        add_func(&a, "SkillSelector@setPartsPos", fn_addr, 0);
        a.code = code.buf;
        a.code_size = code.index;

        run_hacks(&a);
        assert(fabsf(read_f32(a.code, x1) - (-30.f)) < 0.001f);
        assert(fabsf(read_f32(a.code, x2) - (-30.f)) < 0.001f);
        free_mock_ain(&a);
    }

    /* 6. Next session with neutral AIN resets game_rance03 and game_rance03_mg. */
    {
        struct ain a = {0};
        a.version = 6;
        run_hacks(&a);
        assert(game_rance03 == false);
        assert(game_rance03_mg == false);
        free_mock_ain(&a);
    }

    puts("HACKS_OK");
    return 0;
}
"""
        out = compile_and_run(
            harness,
            [ROOT / "src" / "hacks.c"] + LIBSYS4_CORE,
            ["-lz", "-lm"],
        )
        self.assertEqual(out.strip(), "HACKS_OK")

    def test_issue377_rance03_mg_outer_only_edge_advance_text_layout(self) -> None:
        """Issue #377 Part A (src/text.c):
        When game_rance03_mg is true and gfx_text_advance_edges is true:
        - gfx_size_text adds edge_left + edge_right ONCE per string (not per char),
          preventing ~20% width inflation and right-edge clipping on outlined English UI text.
        - gfx_size_char & 1-char gfx_size_text still include 1x left+right edge pad so
          per-character dialogue sprites (CharSpriteManager) keep intact outlines.
        - gfx_render_text_mode shifts start_x by edge_left_pad ONCE and sets edge_spacing=0
          between characters, preserving the first character's left outline and top outline.
        - gfx_render_text_core_only / gfx_render_text_edge_only advance without per-char edge bloat.
        - When game_rance03_mg is false (JP Rance 03, Rance 9, Evenicle, etc.), behavior is unchanged.
        """
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "xsystem4.h"

struct ain *ain = NULL;
struct config config = { .text_x_scale = 1.0f };
bool game_rance02_mg = false;
bool game_rance6_mg = false;
bool game_rance7_mg = false;
bool game_night_remaster, game_evenicle2, game_evenicle2_rance;
bool game_evenicle, game_evenicle_rance, game_evenicle_gaiden;
bool game_ixseal, game_oyakorankan, game_tsumamigui3, game_tsumamigui3_jun, game_tsumamigui3_ntr;
bool game_haharanman, game_rance01, game_rance03, game_rance03_mg, game_rance8, game_rance9;
struct text_style text_sprite_ts;

struct fnl *fnl_open(const char *path) { (void)path; return NULL; }
struct font *fnl_font_load(struct fnl *lib, unsigned index) { (void)lib; (void)index; return NULL; }
void fnl_font_free(struct font *font) { (void)font; }
void fnl_free(struct fnl *lib) { (void)lib; }
unsigned fnl_char_to_index(uint16_t code) { (void)code; return 0; }
void ft_font_init(void) {}
void ft_font_fini(void) {}
struct font *ft_font_load(const char *path) { (void)path; return NULL; }
void ft_font_free(struct font *font) { (void)font; }
void ft_font_set_fallback(struct font *a, struct font *b) { (void)a; (void)b; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
const char *display_utf0(const char *s) { return s ? s : ""; }
char *gamedir_path(const char *p) { return xstrdup(p ? p : ""); }
char *xsystem4_data_path(const char *p) { return xstrdup(p ? p : ""); }
Texture *gfx_main_surface(void) { return NULL; }
void gfx_begin_draw_target(Texture *dst) { (void)dst; }
void gfx_end_draw_target(void) {}
void gfx_delete_texture(Texture *t) { (void)t; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)t; (void)w; (void)h; (void)c; }
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}

struct draw_call {
    float x;
    int y;
    float edge_width;
    int mode;
};
static struct draw_call g_draws[128];
static int g_nr_draws = 0;

void gfx_draw_glyph(Texture *dst, float x, int y, Texture *glyph, SDL_Color color, float scale_x, float edge_width, bool blend) {
    (void)dst; (void)glyph; (void)color; (void)scale_x;
    if (g_nr_draws < 128)
        g_draws[g_nr_draws++] = (struct draw_call){ x, y, edge_width, blend ? 1 : 0 };
}
void gfx_draw_glyph_to_pmap(Texture *dst, float x, int y, Texture *glyph, Rectangle r, SDL_Color color, float scale_x) {
    (void)dst; (void)x; (void)y; (void)glyph; (void)r; (void)color; (void)scale_x;
}
void gfx_draw_glyph_to_amap(Texture *dst, float x, int y, Texture *glyph, Rectangle r, float scale_x) {
    (void)dst; (void)x; (void)y; (void)glyph; (void)r; (void)scale_x;
}
void gfx_draw_glyph_mode(Texture *dst, float x, int y, Texture *glyph, SDL_Color color, float scale_x, float edge_width, enum glyph_blend_mode mode) {
    (void)dst; (void)glyph; (void)color; (void)scale_x;
    if (g_nr_draws < 128)
        g_draws[g_nr_draws++] = (struct draw_call){ x, y, edge_width, (int)mode + 10 };
}
static float g_batch_edge = 0.0f;
static int g_batch_mode = 0;

bool gfx_glyph_batch_begin(Texture *dst, SDL_Color color, float bold_width, int render_mode) {
    (void)dst; (void)color;
    g_batch_edge = bold_width;
    g_batch_mode = render_mode;
    return true;
}
void gfx_glyph_batch_push(Texture *tex, Rectangle src_rect, Rectangle tile_rect, int dx, int dy, int dw, int dh) {
    (void)tex; (void)src_rect; (void)tile_rect; (void)dw; (void)dh;
    if (g_nr_draws < 128)
        g_draws[g_nr_draws++] = (struct draw_call){ (float)dx, dy, g_batch_edge, g_batch_mode };
}
void gfx_glyph_batch_end(void) {}
void gfx_glyph_atlas_clear_last_alloc(void) {}
bool gfx_glyph_atlas_take_last_alloc(int *page, uint32_t *gen, Rectangle *rect) {
    (void)page; (void)gen; (void)rect; return false;
}
bool gfx_glyph_atlas_is_valid(int page, uint32_t gen, Texture *tex) {
    (void)page; (void)gen; (void)tex; return false;
}

#include "text.c"

static struct font mock_font;
static struct font_size mock_fs;

static struct font_size *mock_get_size(struct font *f, float sz) {
    (void)f;
    mock_fs.size = sz;
    mock_fs.font = &mock_font;
    return &mock_fs;
}
static float mock_size_char(struct font_size *s, uint32_t code) {
    (void)s;
    return code == ' ' ? 6.0f : 9.0f;
}
static bool mock_get_glyph(struct font_size *s, struct glyph *g, uint32_t code, enum font_weight w) {
    (void)s;
    g->advance = (code == ' ') ? 6.0f : 9.0f;
    g->t[w].handle = 1;
    g->t[w].w = 12;
    g->t[w].h = 20;
    g->rect[w] = (Rectangle){ 0, 0, 12, 20 };
    return true;
}

int main(void) {
    mock_font.charmap = CHARMAP_SJIS;
    mock_font.get_size = mock_get_size;
    mock_font.size_char = mock_size_char;
    mock_font.get_glyph = mock_get_glyph;
    mock_fs.font = &mock_font;
    mock_fs.size = 20.0f;
    font_ttf[0] = &mock_font;
    font_ttf[1] = &mock_font;

    gfx_text_advance_edges = true;

    struct text_style ts = {
        .face = 0,
        .size = 20.0f,
        .scale_x = 1.0f,
        .space_scale_x = 1.0f,
        .edge_left = 2.0f,
        .edge_right = 2.0f,
        .edge_up = 2.0f,
        .edge_down = 2.0f,
        .color = { 255, 255, 255, 255 },
        .edge_color = { 0, 0, 0, 255 },
        .font_size = &mock_fs,
    };

    const char *memo = "I have to get out of here..."; /* 28 chars: 6 spaces (6px) + 22 letters (9px) = 234px un-edged */
    Texture dst = { .handle = 1, .w = 256, .h = 32 };

    /* 1. Default (JP Rance 03 / non-MG): per-character edge advance (+4px per char = +112px). */
    game_rance03_mg = false;
    float w_jp = gfx_size_text(&ts, memo);
    assert(fabsf(w_jp - (234.0f + 28.0f * 4.0f)) < 0.01f);

    /* 2. Rance 03 ENG (game_rance03_mg = true): outer-only edge pad (+4px ONCE = 238px <= 256px!). */
    game_rance03_mg = true;
    float w_en = gfx_size_text(&ts, memo);
    assert(fabsf(w_en - (234.0f + 4.0f)) < 0.01f);

    /* Single-character size matches gfx_size_char (preserves CharSpriteManager dialogue outlines). */
    assert(fabsf(gfx_size_char(&ts, "A") - 13.0f) < 0.01f);
    assert(fabsf(gfx_size_text(&ts, "A") - 13.0f) < 0.01f);
    assert(fabsf(gfx_size_text(&ts, "") - 0.0f) < 0.01f);

    /* Render "A B" with RENDER_BLEND_ALPHA: check exact positions for edge pass (3 glyphs) and core pass (3 glyphs). */
    g_nr_draws = 0;
    float adv = gfx_render_text_mode(&dst, 0.0f, 0, "A B", &ts, RENDER_BLEND_ALPHA);
    assert(g_nr_draws == 6);
    assert(fabsf(g_draws[0].x - 2.0f) < 0.01f && g_draws[0].y == 2);
    assert(fabsf(g_draws[1].x - 11.0f) < 0.01f && g_draws[1].y == 2);
    assert(fabsf(g_draws[2].x - 17.0f) < 0.01f && g_draws[2].y == 2);
    assert(fabsf(g_draws[3].x - 2.0f) < 0.01f && g_draws[3].y == 2);
    assert(fabsf(g_draws[4].x - 11.0f) < 0.01f && g_draws[4].y == 2);
    assert(fabsf(g_draws[5].x - 17.0f) < 0.01f && g_draws[5].y == 2);
    assert(fabsf(adv - 24.0f) < 0.01f);

    /* Parts_SetText path (core_only / edge_only) also advances without per-char edge bloat */
    float core_adv = gfx_render_text_core_only(&dst, 4.0f, 4, "A", &ts);
    float edge_adv = gfx_render_text_edge_only(&dst, 4.0f, 4, "A", &ts);
    assert(fabsf(core_adv - 9.0f) < 0.01f);
    assert(fabsf(edge_adv - 9.0f) < 0.01f);

    /* Un-outlined text (edge == 0) is completely unchanged */
    struct text_style no_edge = ts;
    no_edge.edge_left = no_edge.edge_right = no_edge.edge_up = no_edge.edge_down = 0.0f;
    assert(fabsf(gfx_size_text(&no_edge, memo) - 234.0f) < 0.01f);
    g_nr_draws = 0;
    gfx_render_text_mode(&dst, 0.0f, 0, "AB", &no_edge, RENDER_BLEND_ALPHA);
    assert(g_nr_draws == 2);
    assert(fabsf(g_draws[0].x - 0.0f) < 0.01f && g_draws[0].y == 0);
    assert(fabsf(g_draws[1].x - 9.0f) < 0.01f && g_draws[1].y == 0);

    puts("TEXT_OK");
    return 0;
}
"""
        out = compile_and_run(harness, LIBSYS4_CORE, ["-lz", "-lm"])
        self.assertEqual(out.strip(), "TEXT_OK")


if __name__ == "__main__":
    unittest.main()
