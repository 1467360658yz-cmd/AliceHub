#!/usr/bin/env python3
"""Native C regression tests for modifier font-scale text overlap prevention."""

import math
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def compile_and_run(harness: str, extra_flags: list[str] | None = None) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        src = d / "harness.c"
        exe = d / "harness"
        src.write_text(harness, encoding="utf-8")
        cflags = [
            "cc",
            "-O2",
            "-std=c11",
            "-D_DEFAULT_SOURCE",
            "-Wall",
            "-Wextra",
            "-Werror=implicit-function-declaration",
            "-ffunction-sections",
            "-fdata-sections",
            f"-I{ROOT / 'include'}",
            f"-I{ROOT / 'src'}",
            f"-I{ROOT / 'src/parts'}",
            f"-I{ROOT / 'subprojects/libsys4/include'}",
        ]
        for pkg in ("sdl2", "cglm", "gl", "glew"):
            p = subprocess.run(["pkg-config", "--cflags", pkg], capture_output=True, text=True)
            if p.returncode == 0 and p.stdout.strip():
                cflags.extend(p.stdout.strip().split())
        cmd = [
            *cflags,
            str(src),
            str(ROOT / "subprojects/libsys4/src/system.c"),
            str(ROOT / "subprojects/libsys4/src/string.c"),
            str(ROOT / "subprojects/libsys4/src/file.c"),
            str(ROOT / "subprojects/libsys4/src/utfsjis.c"),
            "-Wl,--gc-sections",
            "-lGLEW",
            "-lGL",
            "-lm",
            *(extra_flags or []),
            "-o",
            str(exe),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise AssertionError(f"Compile failed ({res.returncode}):\n{res.stderr}")
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        if run.returncode != 0:
            raise AssertionError(
                f"Run failed ({run.returncode}):\nSTDOUT:\n{run.stdout}\nSTDERR:\n{run.stderr}"
            )
        return run.stdout


RENDER_HARNESS = r'''
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/glew.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/font.h"
#include "sact.h"
#include "sprite.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts_internal.h"

struct config config = {
    .view_width = 1280,
    .view_height = 720,
    .text_x_scale = 1.0f,
};
struct ain *ain = NULL;
bool game_evenicle_rance_cn = false;
bool game_rance03_mg = false;
bool game_okusama = false;
bool parts_v2 = false;
bool parts_multi_controller = false;
bool parts_message_window_show = true;
bool gfx_text_advance_edges = true;

static struct parts_context g_ctx = {
    .list = TAILQ_HEAD_INITIALIZER(g_ctx.list),
    .dirty = TAILQ_HEAD_INITIALIZER(g_ctx.dirty),
};
struct parts_context *parts_current = &g_ctx;

// Minimal GL / gfx / parts stubs for compiling real parts/text.c + parts/render.c
static GLuint next_tex = 1;

void gfx_register_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
void gfx_unregister_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_delete_texture(Texture *t) { if (t) memset(t, 0, sizeof(*t)); }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) {
    (void)c;
    t->handle = next_tex++;
    t->w = w;
    t->h = h;
}
void gfx_init_texture_blank(Texture *t, int w, int h) {
    gfx_init_texture_rgba(t, w, h, (SDL_Color){0, 0, 0, 0});
}
void gfx_load_shader(struct shader *s, const char *v, const char *f) { (void)s; (void)v; (void)f; }
GLuint gfx_load_inline_shader(const char *l, const char *v, const char *f, const char *const *a, int n) {
    (void)l; (void)v; (void)f; (void)a; (void)n; return 0;
}
void gfx_set_draw_clip(const Rectangle *clip) { (void)clip; }
void gfx_prepare_job(struct gfx_render_job *j) { (void)j; }
void gfx_run_job(struct gfx_render_job *j) { (void)j; }
void gfx_draw_quad(struct gfx_render_job *j) { (void)j; }
void gfx_render_texture(Texture *t, Rectangle *r) { (void)t; (void)r; }
void gfx_set_projection(mat4 m) { (void)m; }
void gfx_begin_draw_target(Texture *t) { (void)t; }
void gfx_end_draw_target(void) {}
Texture *gfx_main_surface(void) { return NULL; }
bool scene_is_dirty = false;
static int g_letter_spacing_pct = 100;
static int g_line_spacing_pct = 100;
static int g_overflow_guard = 1;
void gfx_set_letter_spacing_pct(int pct) { g_letter_spacing_pct = pct; }
int gfx_get_letter_spacing_pct(void) { return g_letter_spacing_pct; }
void gfx_set_line_spacing_pct(int pct) { g_line_spacing_pct = pct; }
int gfx_get_line_spacing_pct(void) { return g_line_spacing_pct; }
float gfx_scale_line_pitch(float pitch) {
    if (g_line_spacing_pct == 100 || pitch <= 0.0f) return pitch;
    return pitch * (float)g_line_spacing_pct / 100.0f;
}
void gfx_set_overflow_guard_enabled(int enabled) { g_overflow_guard = enabled ? 1 : 0; }
int gfx_overflow_guard_enabled(void) { return g_overflow_guard; }

static float mock_glyph_width(struct text_style *ts, const char *ch) {
    float base = (ch && (unsigned char)ch[0] < 0x80) ? (ts->size * 0.5f) : ts->size;
    if (gfx_text_advance_edges)
        base += text_style_side_pad(ts->edge_left, ts->bold_width)
              + text_style_side_pad(ts->edge_right, ts->bold_width);
    float sx = ts->scale_x > 0.0f ? ts->scale_x : 1.0f;
    return base * sx * ((float)g_letter_spacing_pct / 100.0f);
}

float gfx_size_char(struct text_style *ts, const char *ch) {
    return mock_glyph_width(ts, ch);
}

float gfx_size_text(struct text_style *ts, const char *text) {
    float total = 0.0f;
    while (text && *text) {
        char buf[3] = { text[0], 0, 0 };
        int len = 1;
        if (SJIS_2BYTE(text[0]) && text[1]) {
            buf[1] = text[1];
            len = 2;
        }
        total += mock_glyph_width(ts, buf);
        text += len;
    }
    return total;
}

float gfx_render_text_edge_only(Texture *t, float x, int y, char *ch, struct text_style *ts) {
    (void)t; (void)x; (void)y;
    return mock_glyph_width(ts, ch) + ts->font_spacing;
}

float gfx_render_text_core_only(Texture *t, float x, int y, char *ch, struct text_style *ts) {
    (void)t; (void)x; (void)y;
    return mock_glyph_width(ts, ch) + ts->font_spacing;
}

void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) {
    c->w = w;
    c->h = h;
    int m = p ? p->origin_mode : 1;
    switch (m) {
    case 2: c->origin_offset = (Point){ -w / 2, 0 }; break;
    case 3: c->origin_offset = (Point){ -w, 0 }; break;
    case 4: c->origin_offset = (Point){ 0, -h / 2 }; break;
    case 5: c->origin_offset = (Point){ -w / 2, -h / 2 }; break;
    case 6: c->origin_offset = (Point){ -w, -h / 2 }; break;
    case 7: c->origin_offset = (Point){ 0, -h }; break;
    case 8: c->origin_offset = (Point){ -w / 2, -h }; break;
    case 9: c->origin_offset = (Point){ -w, -h }; break;
    default: c->origin_offset = (Point){ 0, 0 }; break;
    }
}
void parts_component_dirty(struct parts *p) { (void)p; }
struct parts *parts_try_get(int no) {
    struct parts *p;
    PARTS_LIST_FOREACH(p) {
        if (p->no == no) return p;
    }
    return NULL;
}
struct parts *parts_get(int no) { return parts_try_get(no); }
struct parts_text *parts_get_text(struct parts *p, int s) { return &p->states[s].text; }
struct parts_state *parts_display_state(struct parts *p) { return &p->states[p->state]; }
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h) {
    (void)p; (void)c; (void)x; (void)y; (void)w; (void)h;
}
bool parts_is_visible(struct parts *p) { return p && p->global.show && p->global.alpha > 0; }
void parts_world_matrix(struct parts *p, mat4 out) {
    glm_mat4_identity(out);
    glm_translate(out, (vec3){ p->local.pos.x, p->local.pos.y, 0.0f });
    glm_scale(out, (vec3){ p->local.scale.x, p->local.scale.y, 1.0f });
}
bool parts_build_construction_process(struct parts *p, struct parts_construction_process *c) {
    (void)p; (void)c; return false;
}
void parts_text_box_set_display(struct parts *p, const char *s) { (void)p; (void)s; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
void parts_flat_build_layer_matrix(const struct flat_key_data_graphic *k, vec2 p,
        bool r, bool s, bool o, bool rl, bool rt, mat4 out) {
    (void)k; (void)p; (void)r; (void)s; (void)o; (void)rl; (void)rt; glm_mat4_identity(out);
}
void parts_flat_build_emitter_base_matrix(const struct flat_emitter *e,
        const struct flat_key_stack *s, mat4 out) {
    (void)e; (void)s; glm_mat4_identity(out);
}
void parts_flat_emitter_resolve_layer(const struct flat_emitter *e,
        const struct flat_key_data_graphic *k, float pa, float la,
        struct flat_emitter_layer_effective *out) {
    (void)e; (void)k; (void)pa; (void)la; memset(out, 0, sizeof(*out));
}
unsigned parts_flat_key_count(const struct flat_timeline *tl, int f) { (void)tl; (void)f; return 0; }
const struct flat_key_data_graphic *parts_flat_key(const struct flat_timeline *tl, int f, unsigned i) {
    (void)tl; (void)f; (void)i; return NULL;
}
void parts_flat_foreach_emitter_particle(struct parts_flat *f, int idx,
        const struct flat_timeline *tl, unsigned inst, int bf, int age, int fc,
        flat_emitter_particle_fn fn, void *ud) {
    (void)f; (void)idx; (void)tl; (void)inst; (void)bf; (void)age; (void)fc; (void)fn; (void)ud;
}
int parts_flat_stop_motion_get_cg_lib(struct parts_flat *f, int idx, int loc) {
    (void)f; (void)idx; (void)loc; return -1;
}
struct sact_sprite *sact_try_get_sprite(int no) { (void)no; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
void RE_render_plugin_to_sprite(int p, int s) { (void)p; (void)s; }

void gfx_fill_rects_batch(Texture *dst, enum gfx_fill_rect_mode mode,
        const struct gfx_fill_rect *rects, int count) { (void)dst;(void)mode;(void)rects;(void)count; }

#include "parts/text.c"
#include "parts/render.c"

static struct parts *make_text_part(int no, float x, float y, int z, int origin_mode,
        float font_size, float edge, const char *str, bool clickable) {
    struct parts *p = calloc(1, sizeof(*p));
    p->no = no;
    p->sp.z = z;
    p->origin_mode = origin_mode;
    p->clickable = clickable;
    p->local.pos = (SDL_FPoint){ x, y };
    p->local.scale.x = 1.0f;
    p->local.scale.y = 1.0f;
    p->local.show = true;
    p->local.alpha = 255;
    p->global.pos = p->local.pos;
    p->global.scale = p->local.scale;
    p->global.show = true;
    p->global.alpha = 255;
    p->global.multiply_color = (SDL_Color){ 255, 255, 255, 255 };
    p->states[0].type = PARTS_TEXT;
    struct parts_text *t = &p->states[0].text;
    t->ts.size = font_size;
    t->ts.scale_x = 1.0f;
    t->ts.space_scale_x = 1.0f;
    t->ts.color = (SDL_Color){ 255, 255, 255, 255 };
    text_style_set_edge_width(&t->ts, edge);
    struct string *s = cstr_to_string(str);
    parts_text_append(p, t, s);
    free_string(s);
    TAILQ_INSERT_TAIL(&parts_list, p, parts_list_entry);
    parts_dirty(p);
    return p;
}

static void clear_parts_list(void) {
    while (!TAILQ_EMPTY(&parts_list)) {
        struct parts *p = TAILQ_FIRST(&parts_list);
        TAILQ_REMOVE(&parts_list, p, parts_list_entry);
        if (p->states[0].type == PARTS_TEXT)
            parts_text_free(&p->states[0].text);
        free(p);
    }
    parts_engine_dirty();
}

static void rerender_all_text_parts(void) {
    struct parts *p;
    PARTS_LIST_FOREACH(p) {
        if (p->states[0].type == PARTS_TEXT)
            parts_text_rerender_all(p, &p->states[0].text);
    }
    parts_engine_dirty();
}

static void get_rendered_box(struct parts *p, float *x0, float *y0, float *x1, float *y1) {
    struct parts_text *t = &p->states[0].text;
    mat4 base;
    parts_world_matrix(p, base);
    if (parts_get_modifier_font_scale() != 100 || gfx_get_letter_spacing_pct() != 100 || gfx_get_line_spacing_pct() != 100) {
        parts_ensure_font_scale_layout();
        if (p->font_scale_layout_gen == parts_get_text_layout_gen()) {
            if (p->font_scale_offset.x != 0.0f || p->font_scale_offset.y != 0.0f)
                glm_translate(base, (vec3){ p->font_scale_offset.x, p->font_scale_offset.y, 0.0f });
            if (p->font_scale_fit_x < 0.999f || p->font_scale_fit_y < 0.999f)
                glm_scale(base, (vec3){ p->font_scale_fit_x, p->font_scale_fit_y, 1.0f });
        }
    }
    vec4 tl = { (float)t->common.origin_offset.x, (float)t->common.origin_offset.y, 0.0f, 1.0f };
    vec4 br = { (float)(t->common.origin_offset.x + t->common.w),
                (float)(t->common.origin_offset.y + t->common.h), 0.0f, 1.0f };
    glm_mat4_mulv(base, tl, tl);
    glm_mat4_mulv(base, br, br);
    *x0 = tl[0]; *y0 = tl[1]; *x1 = br[0]; *y1 = br[1];
}

static bool approx(float a, float b, float tol) { return fabsf(a - b) <= tol; }

int main(void) {
    // Evenicle CN uses GBK encoding for 2-byte characters.
    sys4_set_text_gbk(true);

    // -------------------------------------------------------------------------
    // TEST 1: Evenicle-style single-line per-character dialogue run
    //         (including space + merged "--" dash + live slider up/down/reset)
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(100);
    // 10 CJK chars (2-byte GBK/SJIS), 1 ASCII space, 1 merged dash
    const char *chars1[] = {
        "\xa1\xb8", "\xc4\xc5", " ", "\xb0\xa2", "\xcb\xb9", "\xcb\xfe",
        "\xcf\xeb", "\xd7\xf6", "\xb5\xc4", "\xca\xc2", "\xc7\xe9", "\xa1\xaa\xa1\xaa"
    };
    const int n1 = (int)(sizeof(chars1) / sizeof(*chars1));
    struct parts *p1[16];
    float cur_x = 232.0f;
    for (int i = 0; i < n1; i++) {
        p1[i] = make_text_part(100 + i, cur_x, 636.0f, 10010, 1, 24.0f, 2.0f, chars1[i], false);
        cur_x += (float)p1[i]->states[0].text.orig_w;
    }

    // At 100%: zero offset, exact original coordinates
    for (int i = 0; i < n1; i++) {
        float x0, y0, x1, y1;
        get_rendered_box(p1[i], &x0, &y0, &x1, &y1);
        assert(approx(x0, p1[i]->local.pos.x, 0.01f));
        assert(approx(y0, 636.0f, 0.01f));
    }

    // Live scale up to 150%: every adjacent char must be non-overlapping and full 150% size!
    parts_set_modifier_font_scale(150);
    rerender_all_text_parts();
    for (int i = 0; i < n1; i++) {
        float x0, y0, x1, y1;
        get_rendered_box(p1[i], &x0, &y0, &x1, &y1);
        assert(approx(y0, 636.0f, 0.01f));
        assert(approx(p1[i]->font_scale_fit_x, 1.0f, 0.01f));
        if (i == 0) {
            assert(approx(x0, 232.0f, 0.01f));
        } else {
            float px0, py0, px1, py1;
            get_rendered_box(p1[i - 1], &px0, &py0, &px1, &py1);
            assert(x0 >= px1 - 0.01f); // ZERO horizontal overlap!
            assert(approx(x0, px1, 0.5f)); // Clean contiguous spacing!
        }
    }
    // Canonical local.pos must NEVER be mutated
    assert(approx(p1[1]->local.pos.x, 232.0f + p1[0]->states[0].text.orig_w, 0.01f));

    // Live scale down to 80%: characters tighten cleanly (no ugly wide gaps)
    parts_set_modifier_font_scale(80);
    rerender_all_text_parts();
    for (int i = 1; i < n1; i++) {
        float px0, py0, px1, py1, x0, y0, x1, y1;
        get_rendered_box(p1[i - 1], &px0, &py0, &px1, &py1);
        get_rendered_box(p1[i], &x0, &y0, &x1, &y1);
        assert(approx(x0, px1, 0.5f));
    }

    // Live reset back to 100%: exact restoration
    parts_set_modifier_font_scale(100);
    rerender_all_text_parts();
    for (int i = 0; i < n1; i++) {
        float x0, y0, x1, y1;
        get_rendered_box(p1[i], &x0, &y0, &x1, &y1);
        assert(approx(x0, p1[i]->local.pos.x, 0.01f));
        assert(approx(y0, 636.0f, 0.01f));
    }
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 2: Typewriter animation stability (char 0..k-1 never jump as char k appears)
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(150);
    struct parts *tw[10];
    float saved_x[10];
    for (int k = 0; k < 10; k++) {
        tw[k] = make_text_part(200 + k, 232.0f + k * 28.0f, 636.0f, 10010, 1, 24.0f, 2.0f, "\xb0\xa2", false);
        for (int i = 0; i <= k; i++) {
            float x0, y0, x1, y1;
            get_rendered_box(tw[i], &x0, &y0, &x1, &y1);
            if (i < k) {
                assert(approx(x0, saved_x[i], 0.01f));
            } else {
                saved_x[i] = x0;
            }
            if (i > 0) {
                float px0, py0, px1, py1;
                get_rendered_box(tw[i - 1], &px0, &py0, &px1, &py1);
                assert(x0 >= px1 - 0.01f);
            }
        }
    }
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 3: Multi-line per-char dialogue + hanging indent + 1-char final line
    //         + bottom overflow uniform fit (zero overlap both H and V!)
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(180);
    // Line 1 (y=600, 6 chars), Line 2 (y=634, 1-char indent +28, 6 chars), Line 3 (y=668, 1 char "!")
    struct parts *l1[6], *l2[6], *l3;
    for (int i = 0; i < 6; i++)
        l1[i] = make_text_part(300 + i, 232.0f + i * 28.0f, 600.0f, 10010, 1, 24.0f, 2.0f, "\xb0\xa2", false);
    for (int i = 0; i < 6; i++)
        l2[i] = make_text_part(310 + i, 260.0f + i * 28.0f, 634.0f, 10010, 1, 24.0f, 2.0f, "\xcb\xb9", false);
    l3 = make_text_part(320, 232.0f, 668.0f, 10010, 1, 24.0f, 2.0f, "\xa3\xa1", false);

    float l1_x0, l1_y0, l1_x1, l1_y1;
    float l2_x0, l2_y0, l2_x1, l2_y1;
    float l3_x0, l3_y0, l3_x1, l3_y1;
    get_rendered_box(l1[0], &l1_x0, &l1_y0, &l1_x1, &l1_y1);
    get_rendered_box(l2[0], &l2_x0, &l2_y0, &l2_x1, &l2_y1);
    get_rendered_box(l3, &l3_x0, &l3_y0, &l3_x1, &l3_y1);

    // Zero vertical overlap between lines AND fits inside 720px viewport!
    assert(l2_y0 >= l1_y1 - 0.01f);
    assert(l3_y0 >= l2_y1 - 0.01f);
    assert(l3_y1 <= 716.5f);
    // Still larger than original 100% height (28px)!
    assert((l1_y1 - l1_y0) > 28.5f);
    // Hanging indent on Line 2 scaled proportionally to align under Line 1 char 1!
    float l1c1_x0, l1c1_y0, l1c1_x1, l1c1_y1;
    get_rendered_box(l1[1], &l1c1_x0, &l1c1_y0, &l1c1_x1, &l1c1_y1);
    assert(approx(l2_x0, l1c1_x0, 2.0f));
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 4: Long single-line right-edge wrap + hanging closing punctuation
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(160);
    struct parts *long_line[30];
    for (int i = 0; i < 30; i++) {
        const char *ch = (i == 29) ? "\xa1\xb9" : "\xb0\xa2"; // trailing "」"
        long_line[i] = make_text_part(400 + i, 232.0f + i * 28.0f, 560.0f, 10010, 1, 24.0f, 2.0f, ch, false);
    }
    bool wrapped = false;
    for (int i = 0; i < 30; i++) {
        float x0, y0, x1, y1;
        get_rendered_box(long_line[i], &x0, &y0, &x1, &y1);
        assert(x1 <= 1276.0f);
        if (y0 > 565.0f) wrapped = true;
        if (i > 0) {
            float px0, py0, px1, py1;
            get_rendered_box(long_line[i - 1], &px0, &py0, &px1, &py1);
            if (approx(y0, py0, 1.0f))
                assert(x0 >= px1 - 0.01f); // same line: no H overlap
            else
                assert(y0 >= py1 - 0.01f); // wrapped line: no V overlap
        }
    }
    assert(wrapped);
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 5: Clickable single-char buttons and distant columns NOT merged as runs
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(150);
    struct parts *btn1 = make_text_part(500, 100.0f, 200.0f, 50, 1, 24.0f, 0.0f, "A", true);
    struct parts *btn2 = make_text_part(501, 114.0f, 200.0f, 50, 1, 24.0f, 0.0f, "B", true);
    struct parts *col1 = make_text_part(502, 100.0f, 300.0f, 50, 1, 24.0f, 0.0f, "X", false);
    struct parts *col2 = make_text_part(503, 260.0f, 300.0f, 50, 1, 24.0f, 0.0f, "Y", false);
    float bx0, by0, bx1, by1, cx0, cy0, cx1, cy1;
    get_rendered_box(btn2, &bx0, &by0, &bx1, &by1);
    assert(approx(bx0, 114.0f, 0.01f)); // Clickable button anchor not shifted
    get_rendered_box(btn1, &bx0, &by0, &bx1, &by1);
    assert(bx1 <= 114.01f);             // Standalone collision guard still prevented btn1 overlapping btn2!
    get_rendered_box(col2, &cx0, &cy0, &cx1, &cy1);
    assert(approx(cx0, 260.0f, 0.01f)); // Distant column untouched
    assert(approx(col1->font_scale_fit_x, 1.0f, 0.01f));
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 6: Standalone multi-char UI labels (horizontal + vertical + speaker name)
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(180);
    // Horizontal pair: "HP" at x=100 (orig_w=24) next to "9999" at x=130
    struct parts *hp_lbl = make_text_part(600, 100.0f, 100.0f, 80, 1, 24.0f, 0.0f, "HP", false);
    struct parts *hp_val = make_text_part(601, 130.0f, 100.0f, 80, 1, 24.0f, 0.0f, "9999", false);
    // Vertical pair: "ROW1" at y=200 (orig_h=24) above "ROW2" at y=228
    struct parts *row1 = make_text_part(602, 400.0f, 200.0f, 80, 1, 24.0f, 0.0f, "ROW1", false);
    struct parts *row2 = make_text_part(603, 400.0f, 228.0f, 80, 1, 24.0f, 0.0f, "ROW2", false);
    // Speaker name "???" at y=595 (orig_h=28) above Evenicle dialogue run at y=636
    struct parts *spk = make_text_part(610, 232.0f, 595.0f, 10010, 1, 24.0f, 2.0f, "\xa3\xbf\xa3\xbf\xa3\xbf", false);
    struct parts *dlg0 = make_text_part(611, 232.0f, 636.0f, 10010, 1, 24.0f, 2.0f, "\xa1\xb8", false);
    struct parts *dlg1 = make_text_part(612, 260.0f, 636.0f, 10010, 1, 24.0f, 2.0f, "\xc4\xc5", false);

    float ax0, ay0, ax1, ay1, b_x0, b_y0, b_x1, b_y1;
    get_rendered_box(hp_lbl, &ax0, &ay0, &ax1, &ay1);
    get_rendered_box(hp_val, &b_x0, &b_y0, &b_x1, &b_y1);
    assert(ax1 <= b_x0 - 1.9f); // ZERO horizontal overlap!

    get_rendered_box(row1, &ax0, &ay0, &ax1, &ay1);
    get_rendered_box(row2, &b_x0, &b_y0, &b_x1, &b_y1);
    assert(ay1 <= b_y0 - 1.9f); // ZERO vertical overlap!

    get_rendered_box(spk, &ax0, &ay0, &ax1, &ay1);
    get_rendered_box(dlg0, &b_x0, &b_y0, &b_x1, &b_y1);
    assert(ay1 <= b_y0 - 1.9f); // Speaker name never overlaps dialogue line below!
    float d1x0, d1y0, d1x1, d1y1;
    get_rendered_box(dlg1, &d1x0, &d1y0, &d1x1, &d1y1);
    assert(d1x0 >= b_x1 - 0.01f); // Dialogue chars still reflowed cleanly!
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 7: Mixed font sizes on the same per-char line (bottom-aligned) + Shift-JIS
    // -------------------------------------------------------------------------
    sys4_set_text_gbk(false);
    parts_set_modifier_font_scale(150);
    // Normal size=24 (edge=2 -> orig_h=28) at y=612..640; BIG size=36 (edge=2 -> orig_h=40) at y=600..640
    struct parts *m0 = make_text_part(700, 200.0f, 612.0f, 10010, 1, 24.0f, 2.0f, "\x82\xa0", false);
    struct parts *m1 = make_text_part(701, 228.0f, 600.0f, 10010, 1, 36.0f, 2.0f, "\x82\xa2", false);
    struct parts *m2 = make_text_part(702, 268.0f, 612.0f, 10010, 1, 24.0f, 2.0f, "\x82\xa4", false);
    float m0x0, m0y0, m0x1, m0y1, m1x0, m1y0, m1x1, m1y1, m2x0, m2y0, m2x1, m2y1;
    get_rendered_box(m0, &m0x0, &m0y0, &m0x1, &m0y1);
    get_rendered_box(m1, &m1x0, &m1y0, &m1x1, &m1y1);
    get_rendered_box(m2, &m2x0, &m2y0, &m2x1, &m2y1);
    assert(m1x0 >= m0x1 - 0.01f); // No horizontal overlap
    assert(m2x0 >= m1x1 - 0.01f); // No horizontal overlap
    assert(approx(m0y1, m1y1, 1.0f)); // Bottom baseline alignment preserved!
    assert(approx(m2y1, m1y1, 1.0f));
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 8: Centered (origin=2) and right-aligned (origin=3) UI labels never overlap
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(180);
    // Left label: origin=1 at x=100, orig_w=48 -> [100..148]
    // Right label: origin=3 (top-right) at x=210, orig_w=48 -> [162..210] (orig gap = 14px)
    struct parts *l_lbl = make_text_part(800, 100.0f, 120.0f, 90, 1, 24.0f, 0.0f, "ABCD", false);
    struct parts *r_lbl = make_text_part(801, 210.0f, 120.0f, 90, 3, 24.0f, 0.0f, "WXYZ", false);
    float lx0, ly0, lx1, ly1, rx0, ry0, rx1, ry1;
    get_rendered_box(l_lbl, &lx0, &ly0, &lx1, &ly1);
    get_rendered_box(r_lbl, &rx0, &ry0, &rx1, &ry1);
    assert(lx1 <= rx0 - 1.5f); // Symmetrically split gap, zero overlap!
    assert(approx(rx1, 210.0f, 0.5f)); // Right-aligned anchor preserved!
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 9: parts_text_update_dims must NOT double-count line heights (P0 #2)
    // -------------------------------------------------------------------------
    parts_set_modifier_font_scale(100);
    gfx_set_letter_spacing_pct(100);
    gfx_set_line_spacing_pct(100);
    gfx_set_overflow_guard_enabled(1);
    {
        struct parts *ml = make_text_part(900, 20.0f, 20.0f, 50, 1, 24.0f, 0.0f, "", false);
        struct parts_text *mt = &ml->states[0].text;
        parts_text_free(mt);
        mt->lines = NULL;
        mt->nr_lines = 0;
        mt->line_space = 4;
        struct string *s3 = cstr_to_string("A\nB\nC");
        parts_text_append(ml, mt, s3);
        free_string(s3);
        // 3 lines of height 24 with line_space=4 -> exact 24*3 + 4*2 = 80!
        assert(mt->nr_lines == 3);
        assert(mt->common.h == 80);
        assert(mt->orig_h == 80);
        // At 150% line spacing: 2 pitches of (24+4)*1.5=42 + final line 24 = 108!
        gfx_set_line_spacing_pct(150);
        parts_text_update_dims(ml, mt);
        assert(mt->common.h == 108);
        assert(mt->orig_h == 80);
        gfx_set_line_spacing_pct(100);
    }
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 10: <100% letter spacing tightens advance without clipping glyph tile
    //          AND parts_glyph_key tracks letter_spacing_pct (P1 #6, P1 #9)
    // -------------------------------------------------------------------------
    {
        gfx_set_letter_spacing_pct(50);
        struct parts *tp50 = make_text_part(901, 20.0f, 20.0f, 50, 1, 24.0f, 0.0f, "\x82\xa0", false);
        struct parts_text_char *ch50 = &tp50->states[0].text.lines[0].chars[0];
        assert(ch50->advance == 12);
        // Tile width must cover full unspaced glyph (24) + 2*pad_x so glyph is NOT clipped.
        assert(ch50->t_rect.w >= 24 + ch50->pad.x * 2);

        // Changing letter spacing must miss the old cache entry and update advance immediately.
        gfx_set_letter_spacing_pct(150);
        struct parts *tp150 = make_text_part(902, 20.0f, 60.0f, 50, 1, 24.0f, 0.0f, "\x82\xa0", false);
        struct parts_text_char *ch150 = &tp150->states[0].text.lines[0].chars[0];
        assert(ch150->advance == 36);
        gfx_set_letter_spacing_pct(100);
    }
    clear_parts_list();

    // -------------------------------------------------------------------------
    // TEST 11: pct < 100 + letter_spacing > 100 never enlarges shrunk text (P1 #7)
    // -------------------------------------------------------------------------
    {
        parts_set_modifier_font_scale(80);
        gfx_set_letter_spacing_pct(150);
        gfx_set_overflow_guard_enabled(1);
        struct parts *sa = make_text_part(903, 100.0f, 100.0f, 50, 1, 24.0f, 0.0f, "ABCD", false);
        struct parts *sb = make_text_part(904, 152.0f, 100.0f, 50, 1, 24.0f, 0.0f, "EFGH", false);
        float tx0, ty0, tx1, ty1;
        get_rendered_box(sa, &tx0, &ty0, &tx1, &ty1);
        get_rendered_box(sb, &tx0, &ty0, &tx1, &ty1);
        assert(sa->font_scale_fit_x <= 1.0001f);
        assert(sa->font_scale_fit_y <= 1.0001f);
        parts_set_modifier_font_scale(100);
        gfx_set_letter_spacing_pct(100);
    }

    // -------------------------------------------------------------------------
    // TEST 12: <100% letter spacing (75%) in per-char parts_text tightens advance
    //          without shrinking or wrapping, and dedicated text_layout_gen skips
    //          layout rebuild on unrelated non-text dirty while updating on text/parent dirty.
    // -------------------------------------------------------------------------
    {
        clear_parts_list();
        parts_set_modifier_font_scale(100);
        gfx_set_letter_spacing_pct(100);
        struct parts *parent = xcalloc(1, sizeof(*parent));
        parent->no = 900;
        parent->local.show = true;
        parent->global.show = true;
        parent->local.scale.x = 1.0f;
        parent->local.scale.y = 1.0f;
        parent->global.scale = parent->local.scale;
        parent->local.alpha = 255;
        parent->global.alpha = 255;
        parent->origin_mode = 1;
        parent->states[0].type = PARTS_UNINITIALIZED;
        TAILQ_INIT(&parent->children);
        TAILQ_INSERT_TAIL(&parts_list, parent, parts_list_entry);

        struct parts *non_text = xcalloc(1, sizeof(*non_text));
        non_text->no = 901;
        non_text->local.show = true;
        non_text->global.show = true;
        non_text->local.scale.x = 1.0f;
        non_text->local.scale.y = 1.0f;
        non_text->global.scale = non_text->local.scale;
        non_text->local.alpha = 255;
        non_text->global.alpha = 255;
        non_text->origin_mode = 1;
        non_text->states[0].type = PARTS_CG;
        TAILQ_INIT(&non_text->children);
        TAILQ_INSERT_TAIL(&parts_list, non_text, parts_list_entry);

        struct parts *tc[4];
        float cx = 100.0f;
        for (int i = 0; i < 4; i++) {
            tc[i] = make_text_part(910 + i, cx, 200.0f, 50, 1, 24.0f, 0.0f, "\x82\xa0", false);
            tc[i]->parent = parent;
            TAILQ_INSERT_TAIL(&parent->children, tc[i], child_list_entry);
            cx += (float)tc[i]->states[0].text.orig_w;
        }

        gfx_set_letter_spacing_pct(75);
        rerender_all_text_parts();
        float x0[4], y0[4], x1[4], y1[4];
        for (int i = 0; i < 4; i++)
            get_rendered_box(tc[i], &x0[i], &y0[i], &x1[i], &y1[i]);
        // At 75% letter spacing, 24px CJK advances become 18px -> chars pull closer without shrinking/wrapping!
        assert(approx(x0[0], 100.0f, 0.5f));
        assert(approx(x0[1], 118.0f, 0.5f));
        assert(approx(x0[3], 154.0f, 0.5f));
        assert(approx(y0[3], y0[0], 0.5f));
        assert(approx(tc[0]->font_scale_fit_x, 1.0f, 0.001f));

        // Dedicated text_layout_gen: dirtying an unrelated non-text CG part must NOT bump text_layout_gen,
        // while dirtying a text part OR its parent MUST bump text_layout_gen!
        uint64_t rgen_before = parts_render_gen;
        uint64_t tgen_before = parts_get_text_layout_gen();
        parts_dirty(non_text);
        assert(parts_render_gen == rgen_before + 1);
        assert(parts_get_text_layout_gen() == tgen_before);
        assert(tc[0]->font_scale_layout_gen == parts_get_text_layout_gen());

        parts_dirty(parent);
        assert(parts_get_text_layout_gen() == tgen_before + 1);
        uint64_t tgen_after_parent = parts_get_text_layout_gen();
        parts_dirty(tc[1]);
        assert(parts_get_text_layout_gen() == tgen_after_parent + 1);

        // Detach children before clear_parts_list()
        for (int i = 0; i < 4; i++) {
            TAILQ_REMOVE(&parent->children, tc[i], child_list_entry);
            tc[i]->parent = NULL;
        }
        gfx_set_letter_spacing_pct(100);
    }

    clear_parts_list();
    parts_text_end_session();
    puts("RENDER_LAYOUT_OK");
    return 0;
}
'''

CPROC_HARNESS = r'''
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <GL/glew.h>
#define glEnable(x) ((void)(x))
#define glBlendEquationSeparate(a, b) ((void)(a), (void)(b))
#define glBlendFuncSeparate(a, b, c, d) ((void)(a), (void)(b), (void)(c), (void)(d))

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/font.h"
#include "sact.h"
#include "sprite.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts_internal.h"

struct config config = {
    .view_width = 1280,
    .view_height = 720,
    .text_x_scale = 1.0f,
};
struct ain *ain = NULL;
bool game_evenicle_rance_cn = false;
bool game_rance03_mg = false;
bool game_okusama = false;
bool parts_v2 = false;
bool parts_frame_did_heavy_load = false;
bool gfx_text_advance_edges = true;

void gfx_register_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
void gfx_unregister_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_delete_texture(Texture *t) { if (t) memset(t, 0, sizeof(*t)); }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) {
    (void)c; t->handle = 1; t->w = w; t->h = h;
}
void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color c) {
    (void)c; t->handle = 1; t->w = w; t->h = h;
}
void gfx_init_texture_blank(Texture *t, int w, int h) { t->handle = 1; t->w = w; t->h = h; }
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)t; (void)cg; }
void gfx_init_texture_amap(Texture *t, int w, int h, uint8_t *a, SDL_Color c) {
    (void)a; (void)c; t->handle = 1; t->w = w; t->h = h;
}
void gfx_begin_draw_target(Texture *t) { (void)t; }
void gfx_end_draw_target(void) {}
void gfx_fill(Texture *t, int x, int y, int w, int h, int r, int g, int b) {
    (void)t; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_fill_with_alpha(Texture *t, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)t; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_fill_amap(Texture *t, int x, int y, int w, int h, int a) {
    (void)t; (void)x; (void)y; (void)w; (void)h; (void)a;
}
void gfx_fill_amap_gradation_ud(Texture *t, int x, int y, int w, int h, int a1, int a2) {
    (void)t; (void)x; (void)y; (void)w; (void)h; (void)a1; (void)a2;
}
void gfx_draw_line(Texture *t, int x0, int y0, int x1, int y1, int r, int g, int b) {
    (void)t; (void)x0; (void)y0; (void)x1; (void)y1; (void)r; (void)g; (void)b;
}
void gfx_copy(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_with_alpha_map(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_stretch(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) {
    (void)d; (void)dx; (void)dy; (void)dw; (void)dh; (void)s; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_stretch_with_alpha_map(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) {
    (void)d; (void)dx; (void)dy; (void)dw; (void)dh; (void)s; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_stretch_blend(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh, int a) {
    (void)d; (void)dx; (void)dy; (void)dw; (void)dh; (void)s; (void)sx; (void)sy; (void)sw; (void)sh; (void)a;
}
void gfx_copy_stretch_blend_amap(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) {
    (void)d; (void)dx; (void)dy; (void)dw; (void)dh; (void)s; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_stretch_amap(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) {
    (void)d; (void)dx; (void)dy; (void)dw; (void)dh; (void)s; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_copy_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_blend(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int a) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h; (void)a;
}
void gfx_blend_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_grayscale(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_blend_fill(Texture *t, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)t; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_copy_use_amap_under(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int a) {
    (void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h; (void)a;
}
void gfx_load_shader(struct shader *s, const char *v, const char *f) { (void)s; (void)v; (void)f; }
GLuint gfx_load_inline_shader(const char *l, const char *v, const char *f, const char *const *a, int n) {
    (void)l; (void)v; (void)f; (void)a; (void)n; return 0;
}
void gfx_set_draw_clip(const Rectangle *clip) { (void)clip; }
void gfx_prepare_job(struct gfx_render_job *j) { (void)j; }
void gfx_run_job(struct gfx_render_job *j) { (void)j; }
GLuint gfx_set_framebuffer(GLenum t, Texture *d, int x, int y, int w, int h) {
    (void)t; (void)d; (void)x; (void)y; (void)w; (void)h; return 0;
}
void gfx_reset_framebuffer(GLenum t, GLuint fb) { (void)t; (void)fb; }
void gfx_pixel_read_rgba(Texture *t, uint8_t *buf) { (void)t; (void)buf; }
struct cg *asset_cg_load_by_name(const char *n, int *no) { (void)n; (void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) { (void)p; c->w = w; c->h = h; }
void parts_dirty(struct parts *p) { (void)p; }
void parts_component_dirty(struct parts *p) { (void)p; }
void parts_common_free_alpha_mask(struct parts_common *c) { (void)c; }
void parts_common_set_alpha_from_cg(struct parts_common *c, const struct cg *cg) { (void)c; (void)cg; }
struct parts *parts_get(int no) { (void)no; return NULL; }
struct parts *parts_try_get(int no) { (void)no; return NULL; }
struct parts_text *parts_get_text(struct parts *p, int s) { (void)p; (void)s; return NULL; }
struct parts_construction_process *parts_get_construction_process(struct parts *p, int s) {
    return &p->states[s].cproc;
}
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h) {
    (void)p; (void)c; (void)x; (void)y; (void)w; (void)h;
}
bool parts_render_pass_suspend(void) { return false; }
void parts_render_pass_resume(bool w) { (void)w; }

void gfx_copy_height_blur(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int b) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)b; }
void gfx_copy_width_blur(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int b) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)b; }
void gfx_fill_alpha_color(Texture *t, int x, int y, int w, int h, int r, int g, int b, int a) { (void)t;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a; }
void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *p) { (void)p; t->handle=1; t->w=w; t->h=h; }
void gfx_draw_line_to_amap(Texture *t, int x0, int y0, int x1, int y1, int a) { (void)t;(void)x0;(void)y0;(void)x1;(void)y1;(void)a; }
void gfx_fill_add(Texture *t, int x, int y, int w, int h, int r, int g, int b) { (void)t;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_fill_multiply(Texture *t, int x, int y, int w, int h, int r, int g, int b) { (void)t;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_draw_shape_mask(Texture *dst, int dx, int dy, int w, int h, const uint8_t *cov, SDL_Color color, int mode) {
    (void)dst;(void)dx;(void)dy;(void)w;(void)h;(void)cov;(void)color;(void)mode;
}
void gfx_copy_color_reverse(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_blur_rgb_to_fresh(Texture *dst, Texture *src, int blur, bool vertical) { (void)dst;(void)src;(void)blur;(void)vertical; }
void gfx_blend_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_blend_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch_blend_straight_alpha(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }

static struct {
    int count;
    float x[64], y[64], w[64], h[64], size[64], sx[64];
} rendered;

static int g_letter_spacing_pct = 100;
static int g_line_spacing_pct = 100;
static int g_overflow_guard = 1;
void gfx_set_letter_spacing_pct(int pct) { g_letter_spacing_pct = pct; }
int gfx_get_letter_spacing_pct(void) { return g_letter_spacing_pct; }
void gfx_set_line_spacing_pct(int pct) { g_line_spacing_pct = pct; }
int gfx_get_line_spacing_pct(void) { return g_line_spacing_pct; }
float gfx_scale_line_pitch(float pitch) {
    if (g_line_spacing_pct == 100 || pitch <= 0.0f) return pitch;
    return pitch * (float)g_line_spacing_pct / 100.0f;
}
void gfx_set_overflow_guard_enabled(int enabled) { g_overflow_guard = enabled ? 1 : 0; }
int gfx_overflow_guard_enabled(void) { return g_overflow_guard; }

static float mock_w(struct text_style *ts, const char *s) {
    int n = sjis_count_char(s);
    float sx = ts->scale_x > 0.0f ? ts->scale_x : 1.0f;
    return n * (ts->size * 0.5f) * sx * ((float)g_letter_spacing_pct / 100.0f);
}

float gfx_size_char(struct text_style *ts, const char *ch) { return mock_w(ts, ch); }
float gfx_size_text(struct text_style *ts, const char *text) { return mock_w(ts, text); }
float gfx_render_text_edge_only(Texture *t, float x, int y, char *msg, struct text_style *ts) {
    (void)t; (void)x; (void)y; return mock_w(ts, msg);
}
float gfx_render_text_core_only(Texture *t, float x, int y, char *msg, struct text_style *ts) {
    (void)t; (void)x; (void)y; return mock_w(ts, msg);
}
float gfx_render_text_mode(Texture *t, float x, int y, char *msg, struct text_style *ts,
        enum text_render_mode mode) {
    (void)t; (void)mode;
    float w = mock_w(ts, msg);
    float h = ceilf(text_style_height(ts));
    if (rendered.count < 64) {
        int i = rendered.count;
        rendered.x[i] = x;
        rendered.y[i] = (float)y;
        rendered.w[i] = w;
        rendered.h[i] = h;
        rendered.size[i] = ts->size;
        rendered.sx[i] = ts->scale_x;
    }
    rendered.count++;
    return w;
}

void gfx_fill_rects_batch(Texture *dst, enum gfx_fill_rect_mode mode,
        const struct gfx_fill_rect *rects, int count) { (void)dst;(void)mode;(void)rects;(void)count; }

#include "parts/text.c"
#include "parts/construction.c"

static void add_text_op(struct parts_construction_process *cproc, int x, int y,
        float size, const char *txt) {
    struct parts_cp_op *op = xcalloc(1, sizeof(*op));
    op->type = PARTS_CP_DRAW_TEXT;
    op->text.x = x;
    op->text.y = y;
    op->text.text = cstr_to_string(txt);
    op->text.style.size = size;
    op->text.style.scale_x = 1.0f;
    op->text.style.space_scale_x = 1.0f;
    TAILQ_INSERT_TAIL(&cproc->ops, op, entry);
}

int main(void) {
    parts_set_modifier_font_scale(170);
    struct parts p;
    memset(&p, 0, sizeof(p));
    p.states[0].type = PARTS_CONSTRUCTION_PROCESS;
    struct parts_construction_process *cproc = &p.states[0].cproc;
    TAILQ_INIT(&cproc->ops);

    gfx_init_texture_rgba(&cproc->common.texture, 300, 120, (SDL_Color){0, 0, 0, 0});

    // Op 0: "ATK:" at (10, 10), orig w = 4 * 10 = 40 -> right edge 50, orig h = 20 -> bottom 30
    // Op 1: "999" at (56, 10) -> only 6px to the right of Op 0!
    // Op 2: "DEF:" at (10, 34) -> only 4px below Op 0!
    add_text_op(cproc, 10, 10, 20.0f, "ATK:");
    add_text_op(cproc, 56, 10, 20.0f, "999");
    add_text_op(cproc, 10, 34, 20.0f, "DEF:");

    rendered.count = 0;
    struct parts_cp_op *op;
    TAILQ_FOREACH(op, &cproc->ops, entry) {
        if (cproc_op_is_text(op->type))
            assert(build_text(cproc, &op->text, RENDER_BLENDED));
    }
    assert(rendered.count == 3);

    // Op 0 must NOT overlap Op 1 horizontally (x0 + w0 <= x1) or Op 2 vertically (y0 + h0 <= y2)!
    assert(rendered.x[0] + rendered.w[0] <= rendered.x[1] - 1.5f);
    assert(rendered.y[0] + rendered.h[0] <= rendered.y[2] - 1.5f);
    // Op 1 (has plenty of room to the right and below) gets larger scaled font!
    assert(rendered.size[1] > 20.5f);

    // Also verify pct == 100 + letter_spacing > 100 still invokes build_text collision guard!
    parts_set_modifier_font_scale(100);
    gfx_set_letter_spacing_pct(160);
    rendered.count = 0;
    TAILQ_FOREACH(op, &cproc->ops, entry) {
        if (cproc_op_is_text(op->type))
            assert(build_text(cproc, &op->text, RENDER_BLENDED));
    }
    assert(rendered.count == 3);
    assert(rendered.x[0] + rendered.w[0] <= rendered.x[1] - 1.5f);
    gfx_set_letter_spacing_pct(100);

    // Exercise O(M) pre-measured text boxes inside parts_build_construction_process()
    // with >32 text ops (covering heap fallback above stack_text_boxes[32]).
    parts_clear_construction_process(cproc);
    parts_set_modifier_font_scale(170);
    struct parts_cp_op *bg = xcalloc(1, sizeof(*bg));
    bg->type = PARTS_CP_CREATE;
    bg->create.w = 600;
    bg->create.h = 480;
    TAILQ_INSERT_TAIL(&cproc->ops, bg, entry);
    add_text_op(cproc, 10, 10, 20.0f, "ATK:");
    add_text_op(cproc, 56, 10, 20.0f, "999");
    add_text_op(cproc, 10, 34, 20.0f, "DEF:");
    for (int i = 0; i < 34; i++) {
        int row = i / 6;
        int col = i % 6;
        add_text_op(cproc, 10 + col * 90, 90 + row * 40, 16.0f, "VAL");
    }
    rendered.count = 0;
    parts_build_construction_process(&p, cproc);
    assert(rendered.count == 37);
    assert(rendered.x[0] + rendered.w[0] <= rendered.x[1] - 1.5f);
    assert(rendered.y[0] + rendered.h[0] <= rendered.y[2] - 1.5f);
    assert(rendered.size[1] > 20.5f);
    parts_set_modifier_font_scale(100);

    parts_clear_construction_process(cproc);
    parts_text_end_session();
    puts("CPROC_LAYOUT_OK");
    return 0;
}
'''


class TestFontScaleOverlapRegressions(unittest.TestCase):
    def test_parts_text_reflow_and_sibling_collision_guard(self):
        out = compile_and_run(RENDER_HARNESS)
        self.assertIn("RENDER_LAYOUT_OK", out)

    def test_construction_process_sibling_text_collision_guard(self):
        out = compile_and_run(CPROC_HARNESS)
        self.assertIn("CPROC_LAYOUT_OK", out)


if __name__ == "__main__":
    unittest.main()
