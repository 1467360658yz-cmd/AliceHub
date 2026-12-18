#!/usr/bin/env python3
"""Native C regression tests for modifier font scaling across all non-PartsEngine
System 4 text renderers:
  1. CharSpriteManager (per-char run reflow, multi-line spacing, wrap, bottom fit,
     sibling column guard, canonical Save/Load, live refresh)
  2. SACT2 / sprite_text_draw (typewriter draw, scaled newline, right-edge wrap,
     bottom fit, tight UI label fit, SET_POS sibling guard, copy & live refresh)
  3. StoatSpriteEngine (SP_SetTextSprite, SP_SetDashTextSprite, MultiSprite type 5
     accurate measurement, alignment, viewport clamp & live refresh)
  4. SengokuRanceFont (GetTextWidth, GetActualFontSize*, SP_TextNewLine, wrap & fit)
  5. Gpx2Plus_MsgDraw (scaled tags, line height, wrap & bounded fit)
  6. vmDrawMsg_Draw (scaled shadow/bold/text alignment, scaled <R>, right-edge wrap)
  7. NewFont (scaled SetTextMetrics, aligned DrawShadowChar/DrawChar, multi-line guard)
  8. gfx_draw_text (DrawGraph/DrawSimpleText multi-line guard, PMAP/AMAP & shadow
     alignment, and tight button boundary fit)

Run: python3 xsystem4/test/native/test_non_parts_font_scale_regressions.py
"""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "src"
INC = ROOT / "include"
LIBSYS4_INC = ROOT / "subprojects" / "libsys4" / "include"
LIBSYS4_SRC = ROOT / "subprojects" / "libsys4" / "src"


def compile_and_run(c_source: str, extra_sources=None, extra_flags=None) -> str:
    extra_sources = extra_sources or []
    extra_flags = extra_flags or []
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        src_path = tmp / "test.c"
        bin_path = tmp / "test_bin"
        src_path.write_text(c_source, encoding="utf-8")
        cmd = [
            "gcc",
            "-std=gnu11",
            "-O2",
            "-Wall",
            "-Wno-unused-function",
            "-Wno-unused-variable",
            "-ffunction-sections",
            "-fdata-sections",
            "-Wl,--gc-sections",
            f"-I{INC}",
            f"-I{SRC}",
            f"-I{SRC / 'hll'}",
            f"-I{LIBSYS4_INC}",
            "-I/usr/include/SDL2",
            str(src_path),
            *(str(p) for p in extra_sources),
            *extra_flags,
            "-lm",
            "-o",
            str(bin_path),
        ]
        res_c = subprocess.run(cmd, capture_output=True, text=True)
        if res_c.returncode != 0:
            raise AssertionError(
                f"Compile failed ({res_c.returncode}):\n{res_c.stderr}\nCMD: {' '.join(cmd)}"
            )
        res_r = subprocess.run([str(bin_path)], capture_output=True, text=True)
        if res_r.returncode != 0:
            raise AssertionError(
                f"Test binary failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}"
            )
        return res_r.stdout


SHARED_SCALE_RUNTIME = r"""
static int g_mod_font_scale_pct = 100;
static int g_mod_letter_spacing_pct = 100;
static int g_mod_line_spacing_pct = 100;
static int g_mod_overflow_guard = 1;
static void (*g_refresh_cbs[8])(void);
static int g_nr_refresh_cbs = 0;

void gfx_set_modifier_font_scale(int pct) {
    if (pct < 70) pct = 70;
    if (pct > 180) pct = 180;
    g_mod_font_scale_pct = pct;
}
int gfx_get_modifier_font_scale(void) { return g_mod_font_scale_pct; }
void gfx_set_letter_spacing_pct(int pct) {
    if (pct < 50) pct = 50;
    if (pct > 200) pct = 200;
    g_mod_letter_spacing_pct = pct;
}
int gfx_get_letter_spacing_pct(void) { return g_mod_letter_spacing_pct; }
void gfx_set_line_spacing_pct(int pct) {
    if (pct < 50) pct = 50;
    if (pct > 200) pct = 200;
    g_mod_line_spacing_pct = pct;
}
int gfx_get_line_spacing_pct(void) { return g_mod_line_spacing_pct; }
float gfx_scale_line_pitch(float pitch) {
    if (g_mod_line_spacing_pct == 100 || pitch <= 0.0f) return pitch;
    return pitch * (float)g_mod_line_spacing_pct / 100.0f;
}
void gfx_set_overflow_guard_enabled(int enabled) { g_mod_overflow_guard = enabled ? 1 : 0; }
int gfx_overflow_guard_enabled(void) { return g_mod_overflow_guard; }
void gfx_register_font_scale_refresh_callback(void (*cb)(void)) {
    if (!cb) return;
    for (int i = 0; i < g_nr_refresh_cbs; i++) {
        if (g_refresh_cbs[i] == cb) return;
    }
    if (g_nr_refresh_cbs < 8)
        g_refresh_cbs[g_nr_refresh_cbs++] = cb;
}
void gfx_refresh_live_font_scale(void) {
    for (int i = 0; i < g_nr_refresh_cbs; i++)
        g_refresh_cbs[i]();
}
"""


class NonPartsFontScaleRegressionTests(unittest.TestCase):
    def test_charsprite_manager_scale_reflow_save_and_live_refresh(self) -> None:
        harness = (
            r"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/font.h"
#include "gfx/gfx.h"
#include "sprite.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "xsystem4.h"

struct config config = { .view_width = 640, .view_height = 480 };
struct ain *ain = NULL;
struct vm_pointer *heap = NULL;
bool game_rance02_mg = false;
bool scene_is_dirty = false;

"""
            + SHARED_SCALE_RUNTIME
            + r"""

struct draw_rec {
    float size;
    char ch[8];
};
static struct draw_rec g_draws[256];
static int g_nr_draws = 0;

/* Minimal VM page/heap stubs for CharSprite_SetChar & Save/Load */
static struct page *g_pages[64];
static int g_next_page = 1;

static struct page *make_page(enum page_type type, int index, int nr_vars) {
    struct page *p = calloc(1, sizeof(*p) + (size_t)nr_vars * sizeof(union vm_value));
    p->type = type;
    p->index = index;
    p->nr_vars = nr_vars;
    return p;
}

struct page *alloc_page(enum page_type type, int type_index, int nr_vars) {
    return make_page(type, type_index, nr_vars);
}
struct page *alloc_array(int rank, union vm_value *dimensions, enum ain_data_type data_type, int struct_type, bool init_structs) {
    (void)init_structs;
    int len = (rank > 0 && dimensions) ? dimensions[0].i : 0;
    struct page *p = make_page(ARRAY_PAGE, struct_type, len);
    p->a_type = data_type;
    p->array.rank = rank;
    return p;
}
void free_page(struct page *p) { free(p); }
void delete_page_vars(struct page *p) { (void)p; }
struct page *heap_get_page(int slot) { return (slot >= 0 && slot < 64) ? g_pages[slot] : NULL; }
struct string *heap_get_string(int slot) { (void)slot; return &EMPTY_STRING; }
int heap_alloc_page(struct page *p) { (void)p; return 0; }
int heap_alloc_string(struct string *s) { (void)s; return 0; }
int heap_alloc_slot(enum vm_pointer_type t) { (void)t; return 0; }
enum ain_data_type array_type(enum ain_data_type t) { return t; }
void variable_set(struct page *p, int v, enum ain_data_type t, union vm_value val) { (void)p;(void)v;(void)t;(void)val; }
enum ain_data_type variable_type(struct page *p, int v, int *st, int *r) { (void)p;(void)v;(void)st;(void)r; return AIN_INT; }
struct page *array_pushback(struct page *a, union vm_value v, enum ain_data_type t, int st) { (void)a;(void)v;(void)t;(void)st; return NULL; }
struct page *copy_page(struct page *p) { return p; }
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }

const char *display_utf0(const char *s) { return s ? s : ""; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void scene_set_sprite_z(struct sprite *sp, int z) { sp->z = z; }
Texture *sprite_get_texture(struct sact_sprite *sp) { return &sp->texture; }
void sprite_init(struct sact_sprite *sp) { memset(sp, 0, sizeof(*sp)); sp->blend_rate = 255; }
void sprite_free(struct sact_sprite *sp) { memset(sp, 0, sizeof(*sp)); sp->blend_rate = 255; }
void sprite_set_pos(struct sact_sprite *sp, int x, int y) { sp->rect.x = x; sp->rect.y = y; }
void sprite_set_blend_rate(struct sact_sprite *sp, int r) { sp->blend_rate = r; }
void sprite_init_color(struct sact_sprite *sp, int w, int h, int r, int g, int b, int a) {
    (void)r;(void)g;(void)b;(void)a;
    sp->rect.w = w; sp->rect.h = h;
    sp->texture.w = w; sp->texture.h = h; sp->texture.handle = 1;
}

/* Proportional glyph sizing: ASCII = size, full-width = size */
float gfx_size_char(struct text_style *ts, const char *ch) {
    (void)ch;
    return ts->size * (ts->scale_x > 0.f ? ts->scale_x : 1.f)
        * ((float)gfx_get_letter_spacing_pct() / 100.0f);
}
float gfx_size_text(struct text_style *ts, const char *s) {
    float w = 0.f;
    for (const char *p = s; *p; p = sjis_skip_char(p)) {
        w += gfx_size_char(ts, p) + ts->font_spacing;
    }
    return w;
}
int gfx_render_text(Texture *t, float x, int y, char *s, struct text_style *ts, bool b) {
    (void)t;(void)x;(void)y;(void)b;
    if (g_nr_draws < 256) {
        g_draws[g_nr_draws].size = ts->size;
        snprintf(g_draws[g_nr_draws].ch, sizeof(g_draws[g_nr_draws].ch), "%s", s);
        g_nr_draws++;
    }
    return lroundf(gfx_size_text(ts, s));
}

#include "hll/iarray.c"
#include "hll/CharSpriteManager.c"

static struct page *make_prop(int size) {
    struct page *color = make_page(STRUCT_PAGE, 1, 4);
    color->values[0].i = 255; color->values[1].i = 255; color->values[2].i = 255; color->values[3].i = 255;
    int cslot = g_next_page++;
    g_pages[cslot] = color;

    struct page *prop = make_page(STRUCT_PAGE, 2, 6);
    prop->values[0].i = FONT_GOTHIC;
    prop->values[1].i = size;
    prop->values[2].i = cslot;
    prop->values[3].f = 0.f;
    prop->values[4].f = 0.f;
    prop->values[5].i = cslot;
    return prop;
}

static int add_char(const char *s, int x, int y, int z, struct page *prop) {
    int h = CharSpriteManager_CreateHandle();
    struct string *st = cstr_to_string(s);
    CharSprite_SetChar(h, &st, &prop);
    CharSprite_SetZ(h, z);
    CharSprite_SetPos(h, x, y);
    CharSprite_SetShow(h, true);
    free_string(st);
    return h;
}

int main(void) {
    struct page *prop20 = make_prop(20);

    /* 1. Per-char 2-line paragraph reflow at 150% (20 -> 30) */
    gfx_set_modifier_font_scale(150);
    int r1[6], r2[6];
    for (int i = 0; i < 6; i++) {
        char buf[2] = { (char)('A' + i), 0 };
        r1[i] = add_char(buf, 40 + i * 20, 300, 10, prop20);
        r2[i] = add_char(buf, 40 + i * 20, 324, 10, prop20);
    }
    for (int i = 0; i < 6; i++) {
        struct charsprite *c1 = chars.sprites[r1[i]];
        struct charsprite *c2 = chars.sprites[r2[i]];
        assert(c1->eff_w == 30 && c1->eff_h == 30);
        assert(c2->eff_w == 30 && c2->eff_h == 30);
        if (i > 0) {
            struct charsprite *p1 = chars.sprites[r1[i - 1]];
            assert(c1->sp.rect.x >= p1->sp.rect.x + p1->eff_w);
        }
        /* Row 2 pushed down below row 1 + original 4px gap: >= 334 */
        assert(c2->sp.rect.y >= c1->sp.rect.y + c1->eff_h + 4);
    }

    /* 2. Save while scaled at 150% must preserve canonical unscaled base_pos */
    struct page *saved = NULL;
    assert(CharSpriteManager_Save(&saved));
    gfx_set_modifier_font_scale(100);
    assert(CharSpriteManager_Load(&saved));
    CharSpriteManager_Rebuild();
    for (int i = 0; i < 6; i++) {
        assert(chars.sprites[r1[i]]->sp.rect.x == 40 + i * 20);
        assert(chars.sprites[r1[i]]->sp.rect.y == 300);
        assert(chars.sprites[r2[i]]->sp.rect.x == 40 + i * 20);
        assert(chars.sprites[r2[i]]->sp.rect.y == 324);
    }

    /* 3. Live slider round-trip 100% -> 150% -> 80% -> 100% via callback */
    gfx_set_modifier_font_scale(150);
    gfx_refresh_live_font_scale();
    assert(chars.sprites[r1[1]]->sp.rect.x == 70);
    assert(chars.sprites[r2[0]]->sp.rect.y >= 334);

    gfx_set_modifier_font_scale(80);
    gfx_refresh_live_font_scale();
    assert(chars.sprites[r1[0]]->eff_w == 16);
    assert(chars.sprites[r1[1]]->sp.rect.x == 56);

    gfx_set_modifier_font_scale(100);
    gfx_refresh_live_font_scale();
    assert(chars.sprites[r1[0]]->eff_w == 20);
    assert(chars.sprites[r1[1]]->sp.rect.x == 60);
    assert(chars.sprites[r2[0]]->sp.rect.y == 324);

    /* 4. Right-edge wrap + closing punctuation hanging at 160% (20 -> 32) */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(160);
    /* Viewport width = 640, right_limit = 628. Start x = 40 => 18 chars * 32 = 576 => 616 <= 628,
       char 18 ('.') hangs on line 1, char 19 wraps onto line 2! */
    int wchars[22];
    for (int i = 0; i < 22; i++) {
        char buf[2] = { i == 18 ? '.' : 'X', 0 };
        wchars[i] = add_char(buf, 40 + i * 20, 100, 20, prop20);
    }
    /* Char 18 ('.') hangs on line 1 */
    assert(chars.sprites[wchars[18]]->sp.rect.y == 100);
    /* Char 19 wraps cleanly to x = 40 below line 1 */
    assert(chars.sprites[wchars[19]]->sp.rect.x == 40);
    assert(chars.sprites[wchars[19]]->sp.rect.y >= 100 + 32);

    /* 5. Bottom-edge uniform fit: 3 lines near bottom of 640x480 at 180% */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(180);
    int bchars[3];
    bchars[0] = add_char("A", 40, 400, 30, prop20);
    bchars[1] = add_char("B", 40, 422, 30, prop20);
    bchars[2] = add_char("C", 40, 444, 30, prop20);
    for (int i = 0; i < 3; i++) {
        struct charsprite *c = chars.sprites[bchars[i]];
        assert(c->sp.rect.y + c->eff_h <= 472);
        if (i > 0) {
            struct charsprite *p = chars.sprites[bchars[i - 1]];
            assert(c->sp.rect.y >= p->sp.rect.y + p->eff_h);
        }
    }

    /* 6. Sibling column collision guard on same Z */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(160);
    int col1[3], col2[3];
    for (int i = 0; i < 3; i++) {
        col1[i] = add_char("L", 40 + i * 20, 200, 40, prop20);   /* orig 40..100 */
        col2[i] = add_char("R", 120 + i * 20, 200, 40, prop20);  /* orig 120..180 */
    }
    int col1_right = chars.sprites[col1[2]]->sp.rect.x + chars.sprites[col1[2]]->eff_w;
    int col2_left = chars.sprites[col2[0]]->sp.rect.x;
    assert(col1_right <= col2_left);

    /* 7. Letter spacing > 100% at pct == 100: no infinite recursion and no O(N^2) re-render! */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(100);
    gfx_set_letter_spacing_pct(150);
    g_nr_draws = 0;
    int ls0 = add_char("A", 40, 100, 50, prop20);
    int draws_after_ls0 = g_nr_draws;
    int ls1 = add_char("B", 60, 100, 50, prop20);
    /* Adding ls1 should only render ls1 once (not re-render ls0!) */
    assert(g_nr_draws == draws_after_ls0 + 1);
    assert(chars.sprites[ls0]->orig_w == 20 && chars.sprites[ls0]->eff_w == 30);
    assert(chars.sprites[ls1]->sp.rect.x >= chars.sprites[ls0]->sp.rect.x + 30);

    /* 8. Letter spacing < 100% (50%) tightens advance without clipping glyph texture width! */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(100);
    gfx_set_letter_spacing_pct(50);
    int tight = add_char("W", 40, 100, 51, prop20);
    assert(chars.sprites[tight]->eff_w == 10);
    assert(chars.sprites[tight]->sp.texture.w >= 20);

    /* 9. pct < 100 (80%) + letter_spacing > 100 (150%) must NEVER enlarge shrunk text! */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(80);
    gfx_set_letter_spacing_pct(150);
    int sh1[3], sh2[3];
    for (int i = 0; i < 3; i++) {
        sh1[i] = add_char("L", 40 + i * 20, 200, 52, prop20);
        sh2[i] = add_char("R", 104 + i * 20, 200, 52, prop20);
    }
    assert(chars.sprites[sh1[0]]->rendered_pct <= 80);
    assert(chars.sprites[sh2[0]]->rendered_pct <= 80);
    gfx_set_letter_spacing_pct(100);
    gfx_set_modifier_font_scale(100);

    /* 10. CharSprite_Release() frees/NULLs ch & clears base_pos_set so RefreshFontScale never resurrects it! */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(100);
    int rel = add_char("Z", 40, 100, 60, prop20);
    assert(chars.sprites[rel]->ch != NULL);
    assert(chars.sprites[rel]->base_pos_set == true);
    assert(chars.sprites[rel]->sp.texture.handle != 0);
    CharSprite_Release(rel);
    assert(chars.sprites[rel]->ch == NULL);
    assert(chars.sprites[rel]->base_pos_set == false);
    assert(chars.sprites[rel]->sp.texture.handle == 0);
    g_nr_draws = 0;
    gfx_set_modifier_font_scale(140);
    gfx_refresh_live_font_scale();
    assert(g_nr_draws == 0);
    assert(chars.sprites[rel]->ch == NULL);
    assert(chars.sprites[rel]->sp.texture.handle == 0);

    /* 11. Letter spacing < 100% (75%) at pct == 100 pulls per-char run closer without clipping texture */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(100);
    gfx_set_letter_spacing_pct(75);
    int ts0 = add_char("A", 40, 100, 61, prop20);
    int ts1 = add_char("B", 60, 100, 61, prop20);
    assert(chars.sprites[ts0]->eff_w == 15);
    assert(chars.sprites[ts0]->sp.texture.w >= 20);
    assert(chars.sprites[ts1]->sp.rect.x == 55);
    gfx_set_letter_spacing_pct(100);

    /* 12. Line spacing != 100% at pct == 100 expands (150%) and tightens (75%) vertical pitch */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(100);
    gfx_set_line_spacing_pct(150);
    int lp0 = add_char("A", 40, 100, 62, prop20);
    int lp1 = add_char("B", 40, 124, 62, prop20);
    assert(chars.sprites[lp0]->sp.rect.y == 100);
    assert(chars.sprites[lp1]->sp.rect.y == 136);
    gfx_set_line_spacing_pct(75);
    gfx_refresh_live_font_scale();
    assert(chars.sprites[lp1]->sp.rect.y == 118);
    gfx_set_line_spacing_pct(100);

    /* 13. Overflow binary search does NOT churn GPU textures on intermediate probes! */
    CharSpriteManager_Clear();
    gfx_set_modifier_font_scale(100);
    int bs_chars[12];
    for (int row = 0; row < 6; row++) {
        bs_chars[row * 2 + 0] = add_char("A", 40, 340 + row * 22, 63, prop20);
        bs_chars[row * 2 + 1] = add_char("B", 60, 340 + row * 22, 63, prop20);
    }
    /* Trigger binary-search bottom fit at 180% via live refresh: each of the 12 chars
       must be rendered AT MOST ONCE at the final chosen percentage (not 6x during search)! */
    g_nr_draws = 0;
    gfx_set_modifier_font_scale(180);
    gfx_refresh_live_font_scale();
    assert(g_nr_draws <= 12);
    assert(chars.sprites[bs_chars[11]]->sp.rect.y + chars.sprites[bs_chars[11]]->eff_h <= 472);
    assert(chars.sprites[bs_chars[0]]->rendered_pct < 180);
    gfx_set_modifier_font_scale(100);

    CharSpriteManager_Clear();
    printf("OK\n");
    return 0;
}
"""
        )
        out = compile_and_run(
            harness,
            extra_sources=[LIBSYS4_SRC / "string.c", LIBSYS4_SRC / "utfsjis.c", LIBSYS4_SRC / "system.c"],
        )
        self.assertEqual(out.strip(), "OK")

    def test_sact2_sprite_text_draw_wrap_newline_sibling_and_live_refresh(self) -> None:
        harness = (
            r"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/font.h"
#include "gfx/gfx.h"
#include "sprite.h"
#include "xsystem4.h"

struct config config = { .view_width = 800, .view_height = 600 };
bool scene_is_dirty = false;

"""
            + SHARED_SCALE_RUNTIME
            + r"""

struct render_call {
    float x;
    int y;
    float size;
    float scale_x;
    int adv;
    char text[64];
};
static struct render_call g_calls[512];
static int g_nr_calls = 0;

static void reset_calls(void) { g_nr_calls = 0; }

/* Minimal stubs for sprite.c */
void RE_plugin_detach_sprite(struct draw_plugin *p) { (void)p; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void scene_set_sprite_z(struct sprite *sp, int z) { sp->z = z; }
void scene_set_sprite_z2(struct sprite *sp, int z, int z2) { sp->z = z; sp->z2 = z2; }
void gfx_load_shader(struct shader *s, const char *v, const char *f) { (void)s;(void)v;(void)f; }
void gfx_register_reset_callback(gfx_reset_callback cb, void *u) { (void)cb;(void)u; }
void gfx_render(struct gfx_render_job *j) { (void)j; }
void _gfx_render_texture(struct shader *s, struct texture *t, Rectangle *r, void *d) { (void)s;(void)t;(void)r;(void)d; }
bool gfx_remap_texture(Texture *t) { (void)t; return true; }
void gfx_delete_texture(Texture *t) { memset(t, 0, sizeof(*t)); }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)c; t->handle = 1; t->w = w; t->h = h; }
void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color c) { (void)c; t->handle = 1; t->w = w; t->h = h; }
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)cg; t->handle = 1; }
void gfx_invalidate_texture_alpha(Texture *t) { (void)t; }
void gfx_copy(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
int gfx_texture_test_alpha(Texture *t, int x, int y) { (void)t;(void)x;(void)y; return 0; }
SDL_Color gfx_get_pixel(Texture *t, int x, int y) { (void)t;(void)x;(void)y; return COLOR(0,0,0,0); }
int gfx_save_texture(Texture *t, const char *p, enum cg_type ty) { (void)t;(void)p;(void)ty; return 0; }
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
struct cg *asset_cg_load_by_name(const char *n, int *no) { (void)n;(void)no; return NULL; }
uint64_t asset_cg_archive_gen(void) { return 1; }
struct cg *cg_load_file(const char *p) { (void)p; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
char *gamedir_path(const char *p) { return strdup(p); }
char *unix_path(const char *p) { return strdup(p); }

float gfx_size_char(struct text_style *ts, const char *ch) {
    (void)ch;
    return ts->size * (ts->scale_x > 0.f ? ts->scale_x : 1.f)
        * ((float)gfx_get_letter_spacing_pct() / 100.0f);
}
float gfx_size_text(struct text_style *ts, const char *s) {
    float w = 0.f;
    for (const char *p = s; *p; p = sjis_skip_char(p)) {
        w += gfx_size_char(ts, p) + ts->font_spacing;
    }
    return w;
}
int gfx_render_text(Texture *t, float x, int y, char *s, struct text_style *ts, bool b) {
    (void)t;(void)b;
    int adv = lroundf(gfx_size_text(ts, s));
    if (g_nr_calls < 512) {
        g_calls[g_nr_calls].x = x;
        g_calls[g_nr_calls].y = y;
        g_calls[g_nr_calls].size = ts->size;
        g_calls[g_nr_calls].scale_x = ts->scale_x;
        g_calls[g_nr_calls].adv = adv;
        snprintf(g_calls[g_nr_calls].text, sizeof(g_calls[g_nr_calls].text), "%s", s);
        g_nr_calls++;
    }
    return adv;
}

#include "sprite.c"

static struct text_style make_ts(float size) {
    return (struct text_style){
        .face = FONT_GOTHIC,
        .size = size,
        .color = COLOR(255, 255, 255, 255),
        .scale_x = 1.0f,
        .space_scale_x = 1.0f,
    };
}

int main(void) {
    /* 1. Dialogue typewriter + SP_TextNewLine(24) at 150% => no vertical overlap */
    struct sact_sprite sp = {0};
    sprite_init(&sp);
    sp.rect = (Rectangle){ 0, 0, 600, 200 };
    gfx_set_modifier_font_scale(150);
    sprite_set_text_home(&sp, 10, 10);
    sprite_set_text_line_space(&sp, 4);
    sprite_text_home(&sp, 24);
    struct text_style ts24 = make_ts(24.0f);
    reset_calls();
    struct string *s1 = cstr_to_string("Hello");
    struct string *s2 = cstr_to_string("World");
    sprite_text_draw(&sp, s1, &ts24);
    sprite_text_new_line(&sp, 24); /* unscaled 24 passed by script! */
    sprite_text_draw(&sp, s2, &ts24);
    assert(g_nr_calls == 2);
    assert(g_calls[0].size == 36.0f && g_calls[0].y == 10);
    assert(g_calls[1].size == 36.0f && g_calls[1].y >= 10 + 36 + 4);

    /* 2. Live refresh 150% -> 80% -> 100% -> 150% */
    reset_calls();
    gfx_set_modifier_font_scale(80);
    sprite_text_refresh_font_scale(&sp);
    assert(g_nr_calls == 2);
    assert(g_calls[0].size == 19.0f && g_calls[1].size == 19.0f);
    assert(g_calls[1].y == 10 + 19 + 4);

    reset_calls();
    gfx_set_modifier_font_scale(100);
    sprite_text_refresh_font_scale(&sp);
    assert(g_nr_calls == 2);
    assert(g_calls[0].size == 24.0f && g_calls[1].y == 10 + 24 + 4);

    /* 3. sprite_text_copy preserves replay log */
    struct sact_sprite sp_copy = {0};
    sprite_init(&sp_copy);
    sp_copy.rect = (Rectangle){ 0, 0, 600, 200 };
    sprite_text_copy(&sp_copy, &sp);
    reset_calls();
    gfx_set_modifier_font_scale(140);
    sprite_text_refresh_font_scale(&sp_copy);
    assert(g_nr_calls == 2 && g_calls[0].size == 34.0f);
    assert(g_calls[1].y >= 10 + 34 + 4);
    sprite_free(&sp_copy);

    /* 4. Right-edge auto-wrap & bottom fit on dialogue canvas at 170% */
    sprite_text_clear(&sp);
    sp.rect = (Rectangle){ 0, 0, 260, 110 };
    gfx_set_modifier_font_scale(170);
    sprite_set_text_home(&sp, 10, 10);
    sprite_set_text_line_space(&sp, 2);
    sprite_text_home(&sp, 20);
    struct text_style ts20 = make_ts(20.0f);
    struct string *long_line = cstr_to_string("ABCDEFGHIJKLMNOP"); /* 16 chars */
    reset_calls();
    sprite_text_draw(&sp, long_line, &ts20);
    assert(g_nr_calls >= 2); /* wrapped into at least 2 visual lines */
    for (int i = 0; i < g_nr_calls; i++) {
        assert(g_calls[i].x + g_calls[i].adv <= 260);
        assert(g_calls[i].y + g_calls[i].size <= 110);
        if (i > 0) {
            assert(g_calls[i].y >= g_calls[i - 1].y + g_calls[i - 1].size);
        }
    }
    free_string(long_line);

    /* 5. Tight single-line UI button (140x28) at 160% clamps without clipping */
    sprite_text_clear(&sp);
    sp.rect = (Rectangle){ 0, 0, 140, 28 };
    gfx_set_modifier_font_scale(160);
    sprite_set_text_pos(&sp, 4, 2);
    struct text_style ts18 = make_ts(18.0f);
    struct string *btn = cstr_to_string("ATK999"); /* 6 chars, orig 108px */
    reset_calls();
    sprite_text_draw(&sp, btn, &ts18);
    assert(g_nr_calls >= 1);
    struct render_call *last = &g_calls[g_nr_calls - 1];
    assert(last->y + last->size <= 28.0f);
    assert(last->x + last->adv <= 140.0f);
    free_string(btn);

    /* 6. Multiple SET_POS sibling blocks (status table) must NEVER overlap */
    sprite_text_clear(&sp);
    sp.rect = (Rectangle){ 0, 0, 400, 200 };
    gfx_set_modifier_font_scale(160);
    struct text_style ts16 = make_ts(16.0f);
    struct string *c00 = cstr_to_string("HP100");  /* orig w=80, h=16 at (10,10) */
    struct string *c01 = cstr_to_string("MP050");  /* orig w=80, h=16 at (10,30) */
    struct string *c10 = cstr_to_string("ATK99");  /* orig w=80, h=16 at (104,10) */
    sprite_set_text_pos(&sp, 10, 10);
    sprite_text_draw(&sp, c00, &ts16);
    sprite_set_text_pos(&sp, 10, 30);
    sprite_text_draw(&sp, c01, &ts16);
    reset_calls();
    sprite_set_text_pos(&sp, 104, 10);
    sprite_text_draw(&sp, c10, &ts16);
    /* Replay emits all 3 blocks: verify c00 does not overlap c01 vertically or c10 horizontally */
    assert(g_nr_calls == 3);
    assert(g_calls[0].y + g_calls[0].size <= g_calls[1].y);
    assert(g_calls[0].x + g_calls[0].adv <= g_calls[2].x);

    free_string(c00); free_string(c01); free_string(c10);
    free_string(s1); free_string(s2);
    sprite_free(&sp);
    printf("OK\n");
    return 0;
}
"""
        )
        out = compile_and_run(
            harness,
            extra_sources=[LIBSYS4_SRC / "string.c", LIBSYS4_SRC / "utfsjis.c", LIBSYS4_SRC / "system.c"],
            extra_flags=["-lGL"],
        )
        self.assertEqual(out.strip(), "OK")

    def test_stoat_sprite_engine_text_sprite_and_multisprite_live_refresh(self) -> None:
        harness = (
            r"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/font.h"
#include "gfx/gfx.h"
#include "hll/iarray.h"
#include "input.h"
#include "sact.h"
#include "sprite.h"
#include "xsystem4.h"

struct config config = { .view_width = 640, .view_height = 480 };
bool scene_is_dirty = false;
bool game_rance02_mg = false;

"""
            + SHARED_SCALE_RUNTIME
            + r"""

static struct sact_sprite g_sp_pool[32];
static float g_last_render_size = 0.f;
static float g_last_render_scale_x = 1.f;
static float g_last_dash_size = 0.f;

/* Stubs for StoatSpriteEngine.c */
struct sact_sprite *sact_get_sprite(int n) { return (n >= 0 && n < 32) ? &g_sp_pool[n] : NULL; }
struct sact_sprite *sact_try_get_sprite(int n) { return sact_get_sprite(n); }
struct sact_sprite *sact_create_sprite(int n, int w, int h, int r, int g, int b, int a) {
    (void)r;(void)g;(void)b;(void)a;
    struct sact_sprite *sp = sact_get_sprite(n);
    if (!sp) return NULL;
    memset(sp, 0, sizeof(*sp));
    sp->rect.w = w; sp->rect.h = h;
    sp->texture.w = w; sp->texture.h = h; sp->texture.handle = 1;
    return sp;
}
int sact_init(int c, enum sprite_engine_type t) { (void)c;(void)t; return 1; }
void sact_ModuleFini(void) {}
int sact_SP_GetMaxZ(void) { return 0; }
int sact_CG_IsExist(int no) { (void)no; return 0; }
void sprite_init(struct sact_sprite *sp) { memset(sp, 0, sizeof(*sp)); sp->blend_rate = 255; }
void sprite_free(struct sact_sprite *sp) { memset(sp, 0, sizeof(*sp)); }
void sprite_init_color(struct sact_sprite *sp, int w, int h, int r, int g, int b, int a) {
    (void)r;(void)g;(void)b;(void)a;
    sp->rect.w = w; sp->rect.h = h;
    sp->texture.w = w; sp->texture.h = h; sp->texture.handle = 1;
}
Texture *sprite_get_texture(struct sact_sprite *sp) { return &sp->texture; }
void sprite_set_pos(struct sact_sprite *sp, int x, int y) { sp->rect.x = x; sp->rect.y = y; }
void sprite_set_blend_rate(struct sact_sprite *sp, int r) { sp->blend_rate = r; }
int sprite_set_draw_method(struct sact_sprite *sp, enum draw_method m) { sp->draw_method = m; return 1; }
enum draw_method sprite_get_draw_method(struct sact_sprite *sp) { return sp->draw_method; }
int sprite_set_cg_from_asset(struct sact_sprite *sp, int no) { (void)sp;(void)no; return 1; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void scene_set_sprite_z(struct sprite *sp, int z) { sp->z = z; }
float gfx_get_frame_rate(void) { return 60.f; }
void gfx_set_view_offset(int x, int y) { (void)x;(void)y; }
int wav_prepare_from_file(int ch, char *p) { (void)ch;(void)p; return 0; }
char *gamedir_path(const char *p) { return strdup(p); }
void CharSpriteManager_Clear(void) {}
int CharSpriteManager_CreateHandle(void) { return 0; }
bool CharSpriteManager_ReleaseHandle(int h) { (void)h; return true; }
void CharSpriteManager_Rebuild(void) {}
bool CharSpriteManager_Save(struct page **a) { (void)a; return true; }
bool CharSpriteManager_Load(struct page **a) { (void)a; return true; }
void CharSprite_Release(int h) { (void)h; }
void CharSprite_SetChar(int h, struct string **s, struct page **p) { (void)h;(void)s;(void)p; }
void CharSprite_SetPos(int h, int x, int y) { (void)h;(void)x;(void)y; }
void CharSprite_SetZ(int h, int z) { (void)h;(void)z; }
void CharSprite_SetAlphaRate(int h, int r) { (void)h;(void)r; }
void CharSprite_SetShow(int h, bool s) { (void)h;(void)s; }
void CharSprite_GetChar(int h, struct string **s) { (void)h;(void)s; }
int CharSprite_GetAlphaRate(int h) { (void)h; return 255; }
bool AnteaterADVEngine_ADVSceneKeeper_IsShowMessageFrame(void) { return true; }
struct page *iarray_to_page(struct iarray_writer *w) { (void)w; return NULL; }
void iarray_init_writer(struct iarray_writer *w, const char *h) { memset(w, 0, sizeof(*w)); (void)h; }
void iarray_free_writer(struct iarray_writer *w) { (void)w; }
void iarray_write(struct iarray_writer *w, int v) { (void)w;(void)v; }
void iarray_write_float(struct iarray_writer *w, float v) { (void)w;(void)v; }
bool iarray_init_reader(struct iarray_reader *r, struct page *p, const char *h) { (void)r;(void)p;(void)h; return false; }
int iarray_read(struct iarray_reader *r) { (void)r; return 0; }
float iarray_read_float(struct iarray_reader *r) { (void)r; return 0.f; }
void delete_page_vars(struct page *p) { (void)p; }
void free_page(struct page *p) { (void)p; }
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
Uint32 SDL_GetTicks(void) { return 0; }
void handle_events(void) {}
void vm_sleep(int ms) { (void)ms; }
void scene_render(void) {}
void gfx_swap(void) {}
bool key_is_down(enum sact_keycode k) { (void)k; return false; }
int sact_SP_Update(void) { return 1; }
int sact_SP_Effect(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_SP_SetShow(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_GetShow(int a) { (void)a; return 1; }
int sact_SP_SetPos(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_SP_GetPosX(int a) { (void)a; return 0; }
int sact_SP_GetPosY(int a) { (void)a; return 0; }
int sact_SP_GetWidth(int a) { (void)a; return 0; }
int sact_SP_GetHeight(int a) { (void)a; return 0; }
int sact_SP_SetZ(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_GetZ(int a) { (void)a; return 0; }
int sact_SP_SetBlendRate(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_GetBlendRate(int a) { (void)a; return 255; }
int sact_SP_Create(int a, int b, int c, int d, int e, int f, int g) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; return 1; }
int sact_SP_CreatePixelOnly(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_SP_CreateCustom(int a) { (void)a; return 1; }
int sact_SP_CreateCopy(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_Delete(int a) { (void)a; return 1; }
int sact_SP_DeleteAll(void) { return 1; }
int sact_SP_SetCG(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_SetCGFromFile(int a, struct string *b) { (void)a;(void)b; return 1; }
int sact_SP_SaveCG(int a, struct string *b) { (void)a;(void)b; return 1; }
int sact_SP_GetUnuseNum(int a) { (void)a; return 1; }
int sact_SP_Count(void) { return 0; }
int sact_SP_Enum(struct page **a) { (void)a; return 0; }
int sact_SP_ExistAlpha(int a) { (void)a; return 0; }
int sact_SP_IsUsing(int a) { (void)a; return 0; }
int sact_SP_IsPtIn(int a, int b, int c) { (void)a;(void)b;(void)c; return 0; }
int sact_SP_IsPtInRect(int a, int b, int c) { (void)a;(void)b;(void)c; return 0; }
int sact_SP_SetTextHome(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_SP_SetTextLineSpace(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_SetTextCharSpace(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_SetTextPos(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_SP_TextDraw(int a, struct string *b, struct page *c) { (void)a;(void)b;(void)c; return 1; }
int sact_SP_TextClear(int a) { (void)a; return 1; }
int sact_SP_TextHome(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_TextNewLine(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_TextCopy(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_GetTextHomeX(int a) { (void)a; return 0; }
int sact_SP_GetTextHomeY(int a) { (void)a; return 0; }
int sact_SP_GetTextCharSpace(int a) { (void)a; return 0; }
int sact_SP_GetTextPosX(int a) { (void)a; return 0; }
int sact_SP_GetTextPosY(int a) { (void)a; return 0; }
int sact_SP_GetTextLineSpace(int a) { (void)a; return 0; }
int sact_SP_GetAMapValue(int a, int b, int c) { (void)a;(void)b;(void)c; return 0; }
int sact_SP_GetPixelValue(int a, int b, int c, int *d, int *e, int *f) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f; return 0; }
int sact_SP_SetBrightness(int a, int b) { (void)a;(void)b; return 1; }
int sact_SP_GetBrightness(int a) { (void)a; return 255; }
int sact_SP_SetMultiplyColor(int a, int b, int c, int d) { (void)a;(void)b;(void)c;(void)d; return 1; }
int sact_SP_SetAddColor(int a, int b, int c, int d) { (void)a;(void)b;(void)c;(void)d; return 1; }
int sact_SP_SetSurfaceArea(int a, int b, int c, int d, int e) { (void)a;(void)b;(void)c;(void)d;(void)e; return 1; }
int sact_SP_GetSurfaceArea(int a, int *b, int *c, int *d, int *e) { (void)a;(void)b;(void)c;(void)d;(void)e; return 1; }
int sact_CG_GetMetrics(int a, struct page **b) { (void)a;(void)b; return 0; }
int sact_GetScreenWidth(void) { return 640; }
int sact_GetScreenHeight(void) { return 480; }
int sact_Update(void) { return 1; }
int sact_Effect(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_EffectSetMask(int a) { (void)a; return 1; }
int sact_EffectSetMaskSP(int a) { (void)a; return 1; }
int sact_QuakeScreen(int a, int b, int c, int d) { (void)a;(void)b;(void)c;(void)d; return 1; }
int sact_Wait(int a) { (void)a; return 1; }
int sact_KEY_IsDown(int a) { (void)a; return 0; }
int sact_KEY_ClearFlag(void) { return 1; }
int sact_KEY_ClearFlagNoCtrl(void) { return 1; }
int sact_KEY_ClearFlagOne(int a) { (void)a; return 1; }
int sact_MOUSE_GetPos(int *a, int *b) { (void)a;(void)b; return 0; }
int sact_MOUSE_SetPos(int a, int b) { (void)a;(void)b; return 0; }
int sact_MOUSE_ClearWheel(void) { return 1; }
int sact_MOUSE_GetWheel(int *a, int *b) { (void)a;(void)b; return 0; }
int sact_JOYPAD_ClearKeyDownFlag(int a) { (void)a; return 1; }
int sact_JOYPAD_IsKeyDown(int a, int b) { (void)a;(void)b; return 0; }
int sact_JOYPAD_GetNumof(void) { return 0; }
float sact_JOYPAD_GetAnalogStickStatus(int a, int b) { (void)a;(void)b; return 0.f; }
int sact_JOYPAD_GetDigitalStickStatus(int a, int b) { (void)a;(void)b; return 0; }
int sact_Sound_IsPlay(int a) { (void)a; return 0; }
int sact_Sound_GetUnuseChannel(void) { return 0; }
int sact_Sound_Prepare(int a, int b) { (void)a;(void)b; return 0; }
int sact_Sound_Unprepare(int a) { (void)a; return 0; }
int sact_Sound_Play(int a) { (void)a; return 0; }
int sact_Sound_Stop(int a) { (void)a; return 0; }
int sact_Sound_Fade(int a, int b, int c, int d) { (void)a;(void)b;(void)c;(void)d; return 0; }
int sact_Sound_IsFade(int a) { (void)a; return 0; }
int sact_Sound_StopFade(int a) { (void)a; return 0; }
int sact_Sound_GetGroupNum(int a) { (void)a; return 0; }
int sact_Sound_GetGroupNumFromDataNum(int a) { (void)a; return 0; }
int sact_Sound_GetTimeLength(int a) { (void)a; return 0; }
int sact_Sound_PrepareFromFile(int a, struct string *b) { (void)a;(void)b; return 0; }
int sact_Sound_ReverseLR(int a) { (void)a; return 0; }
int sact_Sound_GetVolume(int a) { (void)a; return 100; }
int sact_Music_IsExist(int a) { (void)a; return 0; }
int sact_Music_Prepare(int a, int b) { (void)a;(void)b; return 0; }
int sact_Music_Unprepare(int a) { (void)a; return 0; }
int sact_Music_Play(int a) { (void)a; return 0; }
int sact_Music_Stop(int a) { (void)a; return 0; }
int sact_Music_IsPlay(int a) { (void)a; return 0; }
int sact_Music_SetLoopCount(int a, int b) { (void)a;(void)b; return 0; }
int sact_Music_GetLoopCount(int a) { (void)a; return 0; }
int sact_Music_SetLoopStartPos(int a, int b) { (void)a;(void)b; return 0; }
int sact_Music_SetLoopEndPos(int a, int b) { (void)a;(void)b; return 0; }
int sact_Music_Fade(int a, int b, int c, int d) { (void)a;(void)b;(void)c;(void)d; return 0; }
int sact_Music_StopFade(int a) { (void)a; return 0; }
int sact_Music_IsFade(int a) { (void)a; return 0; }
int sact_Music_Pause(int a) { (void)a; return 0; }
int sact_Music_Restart(int a) { (void)a; return 0; }
int sact_Music_IsPause(int a) { (void)a; return 0; }
int sact_Music_GetPos(int a) { (void)a; return 0; }
int sact_Music_GetLength(int a) { (void)a; return 0; }
int sact_Music_GetSamplePos(int a) { (void)a; return 0; }
int sact_Music_GetSampleLength(int a) { (void)a; return 0; }
int sact_Music_Seek(int a, int b) { (void)a;(void)b; return 0; }
int sact_Music_PrepareFromFile(int a, struct string *b) { (void)a;(void)b; return 0; }
int sact_SYSTEM_SetReadMessageSkipping(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetReadMessageSkipping(void) { return 0; }
int sact_SYSTEM_IsResetOnce(void) { return 0; }
int sact_SYSTEM_SetConfigOverFrameRateSleep(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigOverFrameRateSleep(void) { return 0; }
int sact_SYSTEM_SetConfigSleepByInactiveWindow(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSleepByInactiveWindow(void) { return 0; }
int sact_SYSTEM_SetConfigFrameSkipWhileMessageSkip(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigFrameSkipWhileMessageSkip(void) { return 0; }
int sact_SYSTEM_SetConfigFrameSkipAllWhileMessageSkip(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigFrameSkipAllWhileMessageSkip(void) { return 0; }
int sact_SYSTEM_SetConfigDisplayAspectRatio(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigDisplayAspectRatio(void) { return 0; }
int sact_SYSTEM_SetConfigEdgeSmoothing(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigEdgeSmoothing(void) { return 0; }
int sact_SYSTEM_SetConfigFullScreen(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigFullScreen(void) { return 0; }
int sact_SYSTEM_SetConfigScreenSize(int a, int b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_SetConfigFontType(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigFontType(void) { return 0; }
int sact_SYSTEM_SetConfigBoldWeight(float a) { (void)a; return 1; }
float sact_SYSTEM_GetConfigBoldWeight(void) { return 0.f; }
int sact_SYSTEM_SetConfigEdgeWeight(float a) { (void)a; return 1; }
float sact_SYSTEM_GetConfigEdgeWeight(void) { return 0.f; }
int sact_SYSTEM_SetConfigMessageWindowUnderCursor(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageWindowUnderCursor(void) { return 0; }
int sact_SYSTEM_SetConfigCursorAutoHide(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigCursorAutoHide(void) { return 0; }
int sact_SYSTEM_SetConfigCursorAutoHideTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigCursorAutoHideTime(void) { return 0; }
int sact_SYSTEM_SetConfigAutoModeTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAutoModeTime(void) { return 0; }
int sact_SYSTEM_SetConfigAutoModeByVoice(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAutoModeByVoice(void) { return 0; }
int sact_SYSTEM_SetConfigDrawQuality(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigDrawQuality(void) { return 0; }
int sact_SYSTEM_SetConfigVolume(int a, int b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_GetConfigVolume(int a) { (void)a; return 100; }
int sact_SYSTEM_SetConfigMute(int a, bool b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_GetConfigMute(int a) { (void)a; return 0; }
int sact_SYSTEM_GetReadMessageSkipFlag(void) { return 0; }
int sact_SYSTEM_SetReadMessageSkipFlag(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigQuickSaveEnable(void) { return 0; }
int sact_SYSTEM_SetConfigQuickSaveEnable(bool a) { (void)a; return 1; }
int sact_SYSTEM_SetConfigMessageSpeedRate(float a) { (void)a; return 1; }
float sact_SYSTEM_GetConfigMessageSpeedRate(void) { return 1.f; }
int sact_SYSTEM_SetConfigVoiceStopOnClick(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceStopOnClick(void) { return 0; }
int sact_SYSTEM_SetConfigWheelForward(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigWheelForward(void) { return 0; }
int sact_SYSTEM_SetConfigDisableInactiveSound(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigDisableInactiveSound(void) { return 0; }
int sact_SYSTEM_SetConfigAspectRatio(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAspectRatio(void) { return 0; }
int sact_SYSTEM_SetConfigUsePower2Texture(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUsePower2Texture(void) { return 0; }
int sact_SYSTEM_SetConfigAntiAlias(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAntiAlias(void) { return 0; }
int sact_SYSTEM_SetConfigWaitVSync(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigWaitVSync(void) { return 0; }
int sact_SYSTEM_SetConfigScreenMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigScreenMode(void) { return 0; }
int sact_SYSTEM_SetConfigScreenSizeMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigScreenSizeMode(void) { return 0; }
int sact_SYSTEM_SetConfigWindowSize(int a, int b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_SetConfigWindowPos(int a, int b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_SetConfigDisplayNumber(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigDisplayNumber(void) { return 0; }
int sact_SYSTEM_SetConfigDrawMethod(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigDrawMethod(void) { return 0; }
int sact_SYSTEM_SetConfigMessageFrameAlpha(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageFrameAlpha(void) { return 255; }
int sact_SYSTEM_SetConfigMessageSkipAll(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageSkipAll(void) { return 0; }
int sact_SYSTEM_SetConfigAutoMode(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAutoMode(void) { return 0; }
int sact_SYSTEM_SetConfigVoicePlay(int a, bool b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_GetConfigVoicePlay(int a) { (void)a; return 1; }
int sact_SYSTEM_SetConfigVoiceVolume(int a, int b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_GetConfigVoiceVolume(int a) { (void)a; return 100; }
int sact_SYSTEM_SetConfigVoiceMute(int a, bool b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_GetConfigVoiceMute(int a) { (void)a; return 0; }
int sact_SYSTEM_SetConfigSoundMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundMute(void) { return 0; }
int sact_SYSTEM_SetConfigMusicMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicMute(void) { return 0; }
int sact_SYSTEM_SetConfigEffectMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigEffectMute(void) { return 0; }
int sact_SYSTEM_SetConfigMasterVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMasterVolume(void) { return 100; }
int sact_SYSTEM_SetConfigMasterMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMasterMute(void) { return 0; }
int sact_SYSTEM_SetConfigKeyRepeat(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigKeyRepeat(void) { return 0; }
int sact_SYSTEM_SetConfigSkipUnread(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSkipUnread(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmQuit(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmQuit(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmSave(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmSave(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmLoad(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmLoad(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmQuickSave(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmQuickSave(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmQuickLoad(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmQuickLoad(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmReturnTitle(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmReturnTitle(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmDeleteSave(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmDeleteSave(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmOverwriteSave(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmOverwriteSave(void) { return 0; }
int sact_SYSTEM_SetConfigConfirmInit(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigConfirmInit(void) { return 0; }
int sact_SYSTEM_SetConfigMessageFrameHide(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageFrameHide(void) { return 0; }
int sact_SYSTEM_SetConfigMessageFrameShow(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageFrameShow(void) { return 0; }
int sact_SYSTEM_SetConfigAutoModeWaitTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAutoModeWaitTime(void) { return 0; }
int sact_SYSTEM_SetConfigTextSpeed(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigTextSpeed(void) { return 0; }
int sact_SYSTEM_SetConfigWindowMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigWindowMode(void) { return 0; }
int sact_SYSTEM_SetConfigRenderMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigRenderMode(void) { return 0; }
int sact_SYSTEM_SetConfigTextureFilter(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigTextureFilter(void) { return 0; }
int sact_SYSTEM_SetConfigTextAntialias(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigTextAntialias(void) { return 0; }
int sact_SYSTEM_SetConfigFontBold(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigFontBold(void) { return 0; }
int sact_SYSTEM_SetConfigFontEdge(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigFontEdge(void) { return 0; }
int sact_SYSTEM_SetConfigScreenEffect(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigScreenEffect(void) { return 0; }
int sact_SYSTEM_SetConfigVoiceContinue(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceContinue(void) { return 0; }
int sact_SYSTEM_SetConfigMouseCursorAutoHide(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMouseCursorAutoHide(void) { return 0; }
int sact_SYSTEM_SetConfigMouseCursorAutoHideTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMouseCursorAutoHideTime(void) { return 0; }
int sact_SYSTEM_SetConfigJoypadEnable(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigJoypadEnable(void) { return 0; }
int sact_SYSTEM_SetConfigJoypadButton(int a, int b) { (void)a;(void)b; return 1; }
int sact_SYSTEM_GetConfigJoypadButton(int a) { (void)a; return 0; }
int sact_SYSTEM_SetConfigJoypadVibration(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigJoypadVibration(void) { return 0; }
int sact_SYSTEM_SetConfigBgmVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigBgmVolume(void) { return 100; }
int sact_SYSTEM_SetConfigSeVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSeVolume(void) { return 100; }
int sact_SYSTEM_SetConfigMovieVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMovieVolume(void) { return 100; }
int sact_SYSTEM_SetConfigBgmMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigBgmMute(void) { return 0; }
int sact_SYSTEM_SetConfigSeMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSeMute(void) { return 0; }
int sact_SYSTEM_SetConfigMovieMute(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMovieMute(void) { return 0; }
int sact_SYSTEM_SetConfigScreenBright(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigScreenBright(void) { return 255; }
int sact_SYSTEM_SetConfigShowFps(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigShowFps(void) { return 0; }
int sact_SYSTEM_SetConfigWaitVSyncMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigWaitVSyncMode(void) { return 0; }
int sact_SYSTEM_SetConfigAspectRatioMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigAspectRatioMode(void) { return 0; }
int sact_SYSTEM_SetConfigScreenScaleMode(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigScreenScaleMode(void) { return 0; }
int sact_SYSTEM_SetConfigQuickLoadEnable(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigQuickLoadEnable(void) { return 0; }
int sact_SYSTEM_SetConfigSaveThumbnail(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSaveThumbnail(void) { return 0; }
int sact_SYSTEM_SetConfigMessageBackLogMax(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageBackLogMax(void) { return 0; }
int sact_SYSTEM_SetConfigMessageReadColor(int a, int b, int c) { (void)a;(void)b;(void)c; return 1; }
int sact_SYSTEM_SetConfigMessageReadColorEnable(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageReadColorEnable(void) { return 0; }
int sact_SYSTEM_SetConfigMessageShadow(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageShadow(void) { return 0; }
int sact_SYSTEM_SetConfigMessageOutline(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageOutline(void) { return 0; }
int sact_SYSTEM_SetConfigMessageFontName(struct string *a) { (void)a; return 1; }
int sact_SYSTEM_SetConfigMessageFontSize(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageFontSize(void) { return 20; }
int sact_SYSTEM_SetConfigMessageWaitTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageWaitTime(void) { return 0; }
int sact_SYSTEM_SetConfigMessageSkipWaitTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageSkipWaitTime(void) { return 0; }
int sact_SYSTEM_SetConfigMessageAutoWaitTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageAutoWaitTime(void) { return 0; }
int sact_SYSTEM_SetConfigMessageKeyWaitAnime(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMessageKeyWaitAnime(void) { return 0; }
int sact_SYSTEM_SetConfigVoiceStopOnNext(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceStopOnNext(void) { return 0; }
int sact_SYSTEM_SetConfigVoicePlayInSkip(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoicePlayInSkip(void) { return 0; }
int sact_SYSTEM_SetConfigMovieSubtitle(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMovieSubtitle(void) { return 0; }
int sact_SYSTEM_SetConfigMovieSkip(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMovieSkip(void) { return 0; }
int sact_SYSTEM_SetConfigShowMouseCursor(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigShowMouseCursor(void) { return 1; }
int sact_SYSTEM_SetConfigUseDirect3D(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUseDirect3D(void) { return 0; }
int sact_SYSTEM_SetConfigUseSoftwareRender(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUseSoftwareRender(void) { return 0; }
int sact_SYSTEM_SetConfigDisableScreenSaver(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigDisableScreenSaver(void) { return 0; }
int sact_SYSTEM_SetConfigSleepTime(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSleepTime(void) { return 0; }
int sact_SYSTEM_SetConfigActiveWindowOnly(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigActiveWindowOnly(void) { return 0; }
int sact_SYSTEM_SetConfigUseMMX(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUseMMX(void) { return 0; }
int sact_SYSTEM_SetConfigUseSSE(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUseSSE(void) { return 0; }
int sact_SYSTEM_SetConfigUseSSE2(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUseSSE2(void) { return 0; }
int sact_SYSTEM_SetConfigUse3DNow(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUse3DNow(void) { return 0; }
int sact_SYSTEM_SetConfigUseMultiThread(bool a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigUseMultiThread(void) { return 0; }
int sact_SYSTEM_SetConfigSoundDriver(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundDriver(void) { return 0; }
int sact_SYSTEM_SetConfigSoundBufferSize(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundBufferSize(void) { return 0; }
int sact_SYSTEM_SetConfigSoundSampleRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundSampleRate(void) { return 44100; }
int sact_SYSTEM_SetConfigSoundBitRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundBitRate(void) { return 16; }
int sact_SYSTEM_SetConfigSoundChannels(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundChannels(void) { return 2; }
int sact_SYSTEM_SetConfigSoundMixRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundMixRate(void) { return 0; }
int sact_SYSTEM_SetConfigSoundVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigSoundVolume(void) { return 100; }
int sact_SYSTEM_SetConfigVoiceDriver(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceDriver(void) { return 0; }
int sact_SYSTEM_SetConfigVoiceBufferSize(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceBufferSize(void) { return 0; }
int sact_SYSTEM_SetConfigVoiceSampleRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceSampleRate(void) { return 44100; }
int sact_SYSTEM_SetConfigVoiceBitRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceBitRate(void) { return 16; }
int sact_SYSTEM_SetConfigVoiceChannels(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigVoiceChannels(void) { return 2; }
int sact_SYSTEM_SetConfigMusicDriver(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicDriver(void) { return 0; }
int sact_SYSTEM_SetConfigMusicBufferSize(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicBufferSize(void) { return 0; }
int sact_SYSTEM_SetConfigMusicSampleRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicSampleRate(void) { return 44100; }
int sact_SYSTEM_SetConfigMusicBitRate(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicBitRate(void) { return 16; }
int sact_SYSTEM_SetConfigMusicChannels(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicChannels(void) { return 2; }
int sact_SYSTEM_SetConfigMusicVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigMusicVolume(void) { return 100; }
int sact_SYSTEM_SetConfigEffectVolume(int a) { (void)a; return 1; }
int sact_SYSTEM_GetConfigEffectVolume(void) { return 100; }

float gfx_size_char(struct text_style *ts, const char *ch) {
    (void)ch;
    return ts->size * (ts->scale_x > 0.f ? ts->scale_x : 1.f)
        * ((float)gfx_get_letter_spacing_pct() / 100.0f);
}
float gfx_size_text(struct text_style *ts, const char *s) {
    float w = 0.f;
    for (const char *p = s; *p; p = sjis_skip_char(p)) {
        w += gfx_size_char(ts, p) + ts->font_spacing;
    }
    return w;
}
int gfx_render_text(Texture *t, float x, int y, char *s, struct text_style *ts, bool b) {
    (void)t;(void)x;(void)y;(void)b;
    g_last_render_size = ts->size;
    g_last_render_scale_x = ts->scale_x;
    return lroundf(gfx_size_text(ts, s));
}
void gfx_render_dash_text(Texture *t, struct text_style *ts) {
    (void)t;
    g_last_dash_size = ts->size;
}

/* Strip HLL_LIBRARY registration so we only test real StoatSpriteEngine functions cleanly */
#undef HLL_LIBRARY
#define HLL_LIBRARY(name, ...) static int _dummy_lib_##name = 0

#include "hll/StoatSpriteEngine.c"

int main(void) {
    StoatSpriteEngine_Init(NULL, 0);

    /* 1. SP_SetTextSprite scales glyph size & sprite dimensions */
    StoatSpriteEngine_SP_SetTextSpriteSize(20);
    struct string *ch = cstr_to_string("A");
    gfx_set_modifier_font_scale(150);
    assert(StoatSpriteEngine_SP_SetTextSprite(1, ch));
    assert(g_sp_pool[1].rect.w == 30 && g_sp_pool[1].rect.h == 30);
    assert(g_last_render_size == 30.0f);

    /* 2. SP_SetDashTextSprite scales dash dimensions & style */
    assert(StoatSpriteEngine_SP_SetDashTextSprite(2, 40, 20));
    assert(g_sp_pool[2].rect.w == 60 && g_sp_pool[2].rect.h == 30);
    assert(g_last_dash_size == 30.0f);

    /* 3. MultiSprite type 5: accurate measurement, centered origin, live refresh, viewport clamp */
    gfx_set_modifier_font_scale(100);
    StoatSpriteEngine_MultiSprite_CharSpriteProperty_SetSize(5, 0, 20);
    StoatSpriteEngine_MultiSprite_SetPos(5, 0, 320, 100);
    StoatSpriteEngine_MultiSprite_SetOriginPosMode(5, 0, 2); /* top-center */
    struct string *label = cstr_to_string("HelloWorld"); /* 10 chars => w = 200 at 100% */
    assert(StoatSpriteEngine_MultiSprite_SetText(5, 0, label));
    struct multisprite *ms = sp_types[5].sprites[0];
    assert(ms->sp.rect.w == 200 && ms->sp.rect.h == 20);
    assert(ms->sp.rect.x == 220); /* 320 - 200/2 */

    /* Live scale up to 150% => w = 300, h = 30, re-centered to x = 170 */
    gfx_set_modifier_font_scale(150);
    gfx_refresh_live_font_scale();
    assert(ms->sp.rect.w == 300 && ms->sp.rect.h == 30);
    assert(ms->sp.rect.x == 170);
    assert(g_last_render_size == 30.0f);

    /* Very long text at 180% clamps to view_width (640) via scale_x without clipping */
    struct string *huge = cstr_to_string("012345678901234567890123456789"); /* 30 chars => 1080 > 640 */
    gfx_set_modifier_font_scale(180);
    assert(StoatSpriteEngine_MultiSprite_SetText(5, 0, huge));
    assert(ms->sp.rect.w == 640);
    assert(g_last_render_scale_x < 0.7f);

    /* Live reset back to 100% */
    assert(StoatSpriteEngine_MultiSprite_SetText(5, 0, label));
    gfx_set_modifier_font_scale(100);
    gfx_refresh_live_font_scale();
    assert(ms->sp.rect.w == 200 && ms->sp.rect.x == 220);

    /* Letter spacing < 100% (50%) tightens inter-char advance without clipping last glyph */
    gfx_set_letter_spacing_pct(50);
    gfx_refresh_live_font_scale();
    /* 10 chars * 10px advance = 100, plus 10px unspaced tail for final glyph => 110 */
    assert(ms->sp.rect.w == 110);
    gfx_set_letter_spacing_pct(100);
    gfx_refresh_live_font_scale();
    assert(ms->sp.rect.w == 200);

    free_string(ch); free_string(label); free_string(huge);
    StoatSpriteEngine_ModuleFini();
    printf("OK\n");
    return 0;
}
"""
        )
        out = compile_and_run(
            harness,
            extra_sources=[LIBSYS4_SRC / "string.c", LIBSYS4_SRC / "utfsjis.c", LIBSYS4_SRC / "system.c"],
        )
        self.assertEqual(out.strip(), "OK")

    def test_sengoku_rance_font_scale_newline_width_and_fit(self) -> None:
        harness = (
            r"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/font.h"
#include "gfx/gfx.h"
#include "sact.h"
#include "sprite.h"
#include "xsystem4.h"

struct config config = { .view_width = 800, .view_height = 600 };
bool scene_is_dirty = false;

"""
            + SHARED_SCALE_RUNTIME
            + r"""

static struct sact_sprite g_sp[8];
struct rec { float x; int y; float size; int adv; };
static struct rec g_recs[64];
static int g_nr_recs = 0;

struct sact_sprite *sact_try_get_sprite(int n) { return (n >= 0 && n < 8) ? &g_sp[n] : NULL; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void sprite_text_clear(struct sact_sprite *sp) { (void)sp; }
void sprite_text_copy(struct sact_sprite *d, struct sact_sprite *s) { (void)d;(void)s; }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)c; t->handle = 1; t->w = w; t->h = h; }
float gfx_get_actual_font_size(unsigned f, float s) { (void)f; return s; }
float gfx_get_actual_font_size_round_down(unsigned f, float s) { (void)f; return floorf(s); }

float gfx_size_char(struct text_style *ts, const char *ch) {
    (void)ch;
    return ts->size * (ts->scale_x > 0.f ? ts->scale_x : 1.f)
        * ((float)gfx_get_letter_spacing_pct() / 100.0f);
}
float gfx_size_text(struct text_style *ts, const char *s) {
    float w = 0.f;
    for (const char *p = s; *p; p = sjis_skip_char(p)) {
        w += gfx_size_char(ts, p) + ts->font_spacing;
    }
    return w;
}
int gfx_render_text(Texture *t, float x, int y, char *s, struct text_style *ts, bool b) {
    (void)t;(void)b;
    int adv = lroundf(gfx_size_text(ts, s));
    if (g_nr_recs < 64) {
        g_recs[g_nr_recs++] = (struct rec){ x, y, ts->size, adv };
    }
    return adv;
}

#undef HLL_LIBRARY
#define HLL_LIBRARY(name, ...) static int _dummy_lib_##name = 0

#include "hll/SengokuRanceFont.c"

int main(void) {
    SengokuRanceFont_ModuleInit();
    g_sp[1].rect = (Rectangle){ 0, 0, 300, 160 };
    g_sp[2].rect = (Rectangle){ 0, 0, 120, 26 };

    /* 1. GetTextWidth and GetActualFontSize scale cleanly */
    SengokuRanceFont_SetFontSize(20.0f);
    struct string *word = cstr_to_string("ABCD");
    gfx_set_modifier_font_scale(100);
    assert(fabsf(SengokuRanceFont_GetTextWidth(word) - 80.0f) < 0.1f);
    assert(fabsf(SengokuRanceFont_GetActualFontSize(0, 20.0f) - 20.0f) < 0.1f);

    gfx_set_modifier_font_scale(150);
    assert(fabsf(SengokuRanceFont_GetTextWidth(word) - 120.0f) < 0.1f);
    assert(fabsf(SengokuRanceFont_GetActualFontSize(0, 20.0f) - 30.0f) < 0.1f);

    /* 2. SP_TextDraw + SP_TextNewLine(20) at 150%: no vertical overlap */
    SengokuRanceFont_SP_SetFontSize(1, 20.0f);
    SengokuRanceFont_SP_SetTextHome(1, 10.0f, 10);
    SengokuRanceFont_SP_TextHome(1, 20.0f);
    g_nr_recs = 0;
    SengokuRanceFont_SP_TextDraw(1, word);
    SengokuRanceFont_SP_TextNewLine(1, 20.0f);
    SengokuRanceFont_SP_TextDraw(1, word);
    assert(g_nr_recs == 2);
    assert(g_recs[0].size == 30.0f && g_recs[0].y == 10);
    assert(g_recs[1].size == 30.0f && g_recs[1].y >= 40);

    /* 3. Right-edge wrap when next word overflows multi-line sprite width (300) */
    struct string *w2 = cstr_to_string("EFGHIJ"); /* 6 * 30 = 180; pos.x=130 => 310 > 300 => wraps! */
    SengokuRanceFont_SP_TextDraw(1, w2);
    assert(g_nr_recs == 3);
    assert(g_recs[2].x == 10.0f && g_recs[2].y >= g_recs[1].y + 30);

    /* 4. Tight single-line card (120x26) clamps height and width cleanly */
    SengokuRanceFont_SP_SetFontSize(2, 18.0f);
    SengokuRanceFont_SP_SetTextHome(2, 4.0f, 2);
    SengokuRanceFont_SP_TextHome(2, 18.0f);
    struct string *card = cstr_to_string("Oda123"); /* 6 chars, orig 108px */
    SengokuRanceFont_SP_TextDraw(2, card);
    assert(g_nr_recs == 4);
    assert(g_recs[3].y + g_recs[3].size <= 26.0f);
    assert(g_recs[3].x + g_recs[3].adv <= 120.0f);

    free_string(word); free_string(w2); free_string(card);
    SengokuRanceFont_ModuleFini();
    printf("OK\n");
    return 0;
}
"""
        )
        out = compile_and_run(
            harness,
            extra_sources=[
                LIBSYS4_SRC / "hashtable.c",
                LIBSYS4_SRC / "string.c",
                LIBSYS4_SRC / "utfsjis.c",
                LIBSYS4_SRC / "system.c",
            ],
        )
        self.assertEqual(out.strip(), "OK")

    def test_gpx2plus_vmdrawmsg_newfont_and_drawgraph_text(self) -> None:
        harness = (
            r"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/font.h"
#include "gfx/gfx.h"
#include "sact.h"
#include "sprite.h"
#include "vmSurface.h"
#include "vm/page.h"
#include "xsystem4.h"

struct config config = { .view_width = 800, .view_height = 600 };
bool scene_is_dirty = false;
bool game_daibanchou_en = false;

"""
            + SHARED_SCALE_RUNTIME
            + r"""

/* Captured draws for Gpx2Plus + vmDrawMsg */
struct draw_ev {
    const Texture *dst;
    float x;
    int y;
    float size;
    int adv;
    char text[64];
};
static struct draw_ev g_evs[128];
static int g_nr_evs = 0;

/* Captured low-level _gfx_render_text calls for NewFont */
struct nf_ev {
    float x;
    int y;
    float size;
    float edge;
    char text[8];
};
static struct nf_ev g_nf_evs[64];
static int g_nr_nf_evs = 0;

static struct font_size g_fs_pool[16];
static int g_nr_fs = 0;
static float g_last_font_get_size = 0.f;

struct font_size *gfx_font_get_size(unsigned face, float size) {
    (void)face;
    g_last_font_get_size = size;
    struct font_size *fs = &g_fs_pool[g_nr_fs++ % 16];
    memset(fs, 0, sizeof(*fs));
    fs->size = size;
    return fs;
}
int gfx_get_fnl_substitute_y_pad(unsigned face, float size) { (void)face;(void)size; return 0; }
enum font_weight gfx_int_to_font_weight(int w) { (void)w; return FONT_WEIGHT_NORMAL; }

float _gfx_render_text(Texture *dst, char *msg, struct text_render_metrics *tm) {
    (void)dst;
    float sz = tm->font_size ? tm->font_size->size : 16.f;
    if (g_nr_nf_evs < 64) {
        g_nf_evs[g_nr_nf_evs].x = tm->x;
        g_nf_evs[g_nr_nf_evs].y = tm->y;
        g_nf_evs[g_nr_nf_evs].size = sz;
        g_nf_evs[g_nr_nf_evs].edge = tm->edge_width;
        snprintf(g_nf_evs[g_nr_nf_evs].text, sizeof(g_nf_evs[g_nr_nf_evs].text), "%s", msg);
        g_nr_nf_evs++;
    }
    return (float)strlen(msg) * sz * tm->scale_x;
}

float gfx_size_char(struct text_style *ts, const char *ch) {
    (void)ch;
    return ts->size * (ts->scale_x > 0.f ? ts->scale_x : 1.f)
        * ((float)gfx_get_letter_spacing_pct() / 100.0f);
}
float gfx_size_text(struct text_style *ts, const char *s) {
    float w = 0.f;
    for (const char *p = s; *p; p = sjis_skip_char(p)) {
        w += gfx_size_char(ts, p) + ts->font_spacing;
    }
    return w;
}
int gfx_render_text(Texture *t, float x, int y, char *s, struct text_style *ts, bool b) {
    (void)b;
    int adv = lroundf(gfx_size_text(ts, s));
    if (g_nr_evs < 128) {
        g_evs[g_nr_evs].dst = t;
        g_evs[g_nr_evs].x = x;
        g_evs[g_nr_evs].y = y;
        g_evs[g_nr_evs].size = ts->size;
        g_evs[g_nr_evs].adv = adv;
        snprintf(g_evs[g_nr_evs].text, sizeof(g_evs[g_nr_evs].text), "%s", s);
        g_nr_evs++;
    }
    return adv;
}

/* Stubs for Gpx2Plus, vmDrawMsg, NewFont */
static struct vm_surface g_vm_sfs[16];
static int g_next_vm_sf = 1;
struct vm_surface *vm_surface_create(int w, int h) {
    struct vm_surface *sf = &g_vm_sfs[g_next_vm_sf];
    memset(sf, 0, sizeof(*sf));
    sf->no = g_next_vm_sf++;
    sf->w = w; sf->h = h;
    sf->texture.w = w; sf->texture.h = h; sf->texture.handle = (GLuint)sf->no;
    return sf;
}
struct vm_surface *vm_surface_get(int no) { return (no > 0 && no < 16) ? &g_vm_sfs[no] : NULL; }
void vm_surface_delete(int no) { (void)no; }

static struct sact_sprite g_nf_sp;
struct sact_sprite *sact_get_sprite(int no) { (void)no; return &g_nf_sp; }
Texture *sprite_get_texture(struct sact_sprite *sp) { return &sp->texture; }

static Texture g_main_surf = { .handle = 1, .w = 800, .h = 600 };
int gfx_init(void) { return 0; }
void gfx_font_init(void) {}
void audio_init(void) {}
Texture *gfx_main_surface(void) { return &g_main_surf; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
void gfx_clear(void) {}
void gfx_swap(void) {}
void gfx_render_texture(Texture *t, Rectangle *r) { (void)t;(void)r; }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)c; t->handle = 1; t->w = w; t->h = h; }
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)cg; t->handle = 1; }
void gfx_delete_texture(Texture *t) { memset(t, 0, sizeof(*t)); }
void gfx_copy(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_bright(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int r) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)r; }
void gfx_copy_sprite(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, SDL_Color c) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)c; }
void gfx_copy_stretch(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_blend_amap(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_blend(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int a) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)a; }
void gfx_blend_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_blend_amap_alpha(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h, int a) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;(void)a; }
void gfx_fill(Texture *d, int x, int y, int w, int h, int r, int g, int b) { (void)d;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_fill_alpha_color(Texture *d, int x, int y, int w, int h, int r, int g, int b, int a) { (void)d;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a; }
void gfx_fill_amap(Texture *d, int x, int y, int w, int h, int a) { (void)d;(void)x;(void)y;(void)w;(void)h;(void)a; }
SDL_Color gfx_get_pixel(Texture *t, int x, int y) { (void)t;(void)x;(void)y; return COLOR(0,0,0,0); }
void gfx_draw_text_to_pmap(Texture *d, int x, int y, char *m) { (void)d;(void)x;(void)y;(void)m; }
void gfx_draw_text_to_amap(Texture *d, int x, int y, char *m) { (void)d;(void)x;(void)y;(void)m; }
bool gfx_set_font_size(unsigned int s) { (void)s; return true; }
bool gfx_set_font_face(enum font_face f) { (void)f; return true; }
bool gfx_set_font_weight(int w) { (void)w; return true; }
bool gfx_set_font_underline(bool u) { (void)u; return true; }
bool gfx_set_font_strikeout(bool s) { (void)s; return true; }
bool gfx_set_font_space(int s) { (void)s; return true; }
bool gfx_set_font_color(SDL_Color c) { (void)c; return true; }
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
void effect_update_texture(int t, Texture *d, Texture *o, Texture *n, float r) { (void)t;(void)d;(void)o;(void)n;(void)r; }
void handle_events(void) {}
int vm_time(void) { return 0; }
void vm_sleep(int ms) { (void)ms; }

#include "hll/hll.h"
#undef HLL_LIBRARY
#define HLL_LIBRARY(name, ...) static int _dummy_lib_##name = 0

#include "id_pool.c"
#include "hll/Gpx2Plus.c"
#include "hll/vmDrawMsg.c"
#include "hll/NewFont.c"

int main(void) {
    /* 1. Gpx2Plus_MsgDraw: scaled line height & no vertical overlap on <R>, plus bounded fit */
    Gpx2Plus_Init(NULL, NULL);
    int s_big = Gpx2Plus_Create(400, 200, 32);
    struct string *m1 = cstr_to_string("<S20>Line1<R><S24>Line2</S>");
    Gpx2Plus_MsgClearText();
    Gpx2Plus_MsgAddText(m1);
    gfx_set_modifier_font_scale(150);
    g_nr_evs = 0;
    Gpx2Plus_MsgDraw(s_big, 10, 10);
    assert(g_nr_evs == 2);
    assert(g_evs[0].size == 30.0f && g_evs[0].y == 10);
    assert(g_evs[1].size == 36.0f && g_evs[1].y >= 10 + 30);

    /* Tight surface (120x60) at 170% fits cleanly without overflowing 60px height */
    int s_tight = Gpx2Plus_Create(120, 60, 32);
    struct string *m2 = cstr_to_string("<S16>Hello<R>World");
    Gpx2Plus_MsgClearText();
    Gpx2Plus_MsgAddText(m2);
    gfx_set_modifier_font_scale(170);
    g_nr_evs = 0;
    Gpx2Plus_MsgDraw(s_tight, 4, 4);
    assert(g_nr_evs == 2);
    assert(g_evs[1].y >= g_evs[0].y + g_evs[0].size);
    assert(g_evs[1].y + g_evs[1].size <= 60);
    assert(g_evs[0].x + g_evs[0].adv <= 120);
    free_string(m1); free_string(m2);
    Gpx2Plus_ModuleFini();

    /* 2. vmDrawMsg_Draw: aligned shadow/bold/text, scaled <R>, and right-edge wrap */
    vmDrawMsg_New(NULL);
    int dm = vmDrawMsg_Open(300, 160);
    gfx_set_modifier_font_scale(150);
    struct string *vm_msg = cstr_to_string("<@P10,10><@S20><@K2><@E1>ABCD<R>EFGH");
    vmDrawMsg_AddMsg(dm, vm_msg);
    g_nr_evs = 0;
    vmDrawMsg_Draw(dm);
    /* 3 surfaces per segment * 2 lines = 6 events */
    assert(g_nr_evs == 6);
    /* Line 1: shadow at (12,12), bold at (10,10), text at (10,10), all size 30 */
    assert(g_evs[0].size == 30.0f && g_evs[0].x == 12.0f && g_evs[0].y == 12);
    assert(g_evs[1].size == 30.0f && g_evs[1].x == 10.0f && g_evs[1].y == 10);
    assert(g_evs[2].size == 30.0f && g_evs[2].x == 10.0f && g_evs[2].y == 10);
    /* Line 2: pushed down by scaled 30 + 2 = 32 -> y = 42, aligned across all 3 surfaces */
    assert(g_evs[3].size == 30.0f && g_evs[3].y == 44);
    assert(g_evs[4].size == 30.0f && g_evs[4].y == 42);
    assert(g_evs[5].size == 30.0f && g_evs[5].y == 42);

    /* Long line wraps inside 300px canvas */
    struct string *vm_wrap = cstr_to_string("<WCR><@P10,10><@S20><@K0><@E0>0123456789ABCD");
    vmDrawMsg_AddMsg(dm, vm_wrap);
    g_nr_evs = 0;
    vmDrawMsg_Draw(dm);
    assert(g_nr_evs >= 2);
    assert(g_evs[0].x + g_evs[0].adv <= 300);
    assert(g_evs[1].x == 10.0f && g_evs[1].y >= 10 + 30 + 2);
    free_string(vm_msg); free_string(vm_wrap);
    vmDrawMsg_ModuleFini();

    /* 3. NewFont: scaled metrics + shadow/glyph alignment + multi-line overlap guard */
    g_nf_sp.texture = (Texture){ .handle = 1, .w = 400, .h = 200 };
    struct page *tm = calloc(1, sizeof(*tm) + 13 * sizeof(union vm_value));
    tm->nr_vars = 13;
    tm->values[3].i = 20; /* size = 20 */
    tm->values[4].i = FW_NORMAL;
    tm->values[5].i = FONT_GOTHIC;
    gfx_set_modifier_font_scale(150);
    NewFont_SetTextMetrics(&tm);
    assert(g_last_font_get_size == 30.0f);

    g_nr_nf_evs = 0;
    NewFont_SetTextPos(10, 10);
    NewFont_DrawShadowChar(1, 'A');
    NewFont_DrawChar(1, 'A');
    /* Script steps Y by unscaled 22px (raw_y = 32) for line 2 */
    NewFont_SetTextPos(10, 32);
    NewFont_DrawShadowChar(1, 'B');
    NewFont_DrawChar(1, 'B');
    assert(g_nr_nf_evs == 4);
    /* Line 1 shadow & char aligned at y = 10 */
    assert(g_nf_evs[0].y == 10 && g_nf_evs[1].y == 10 && g_nf_evs[0].size == 30.0f);
    /* Line 2 pushed down to >= 10 + 30 + 2 = 42, shadow & char aligned! */
    assert(g_nf_evs[2].y >= 42 && g_nf_evs[3].y == g_nf_evs[2].y);
    /* Canonical cursor getter still returns script's 32 */
    assert(NewFont_GetTextY() == 32);

    free(tm);
    NewFont_ModuleFini();
    printf("OK\n");
    return 0;
}
"""
        )
        out = compile_and_run(
            harness,
            extra_sources=[LIBSYS4_SRC / "string.c", LIBSYS4_SRC / "utfsjis.c", LIBSYS4_SRC / "system.c"],
        )
        self.assertEqual(out.strip(), "OK")

    def test_gfx_draw_text_multiline_paired_and_tight_fit(self) -> None:
        """Tests real gfx_draw_text() from src/text.c (used by DrawGraph, DrawSimpleText, Gpx2Plus.DrawText)."""
        text_src = (SRC / "text.c").read_text(encoding="utf-8")
        start = text_src.index("static _Atomic int s_modifier_font_scale_pct = 100;")
        end = text_src.index("bool gfx_set_font_size(unsigned int size)")
        snippet = text_src[start:end]
        # Strip #ifdef ALICEHUB_IOS block from snippet if present
        if "#ifdef ALICEHUB_IOS" in snippet:
            pre, rest = snippet.split("#ifdef ALICEHUB_IOS", 1)
            _, post = rest.split("#endif", 1)
            snippet = pre + post

        harness = (
            r"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/utfsjis.h"
#include "gfx/font.h"
#include "gfx/gfx.h"

struct font_metrics {
    int size;
    enum font_face face;
    int weight;
    bool underline;
    bool strikeout;
    int space;
    SDL_Color color;
    char name[128];
};
static struct font_metrics font_metrics = { .size = 14, .face = FONT_GOTHIC, .weight = FW_NORMAL };
static int s_modifier_letter_spacing_pct = 100;
static int s_modifier_line_spacing_pct = 100;
static int s_overflow_guard_enabled = 1;

static struct font_size g_fs[16];
static int g_fs_idx = 0;

struct dt_ev {
    float x;
    int y;
    float size;
    float scale_x;
    enum text_render_mode mode;
    char text[64];
};
static struct dt_ev g_dt[64];
static int g_nr_dt = 0;

struct font_size *gfx_font_get_size(unsigned face, float size) {
    (void)face;
    struct font_size *fs = &g_fs[g_fs_idx++ % 16];
    fs->size = size;
    return fs;
}
int gfx_get_fnl_substitute_y_pad(unsigned face, float size) { (void)face;(void)size; return 0; }
enum font_weight gfx_int_to_font_weight(int w) { (void)w; return FONT_WEIGHT_NORMAL; }
float gfx_size_text(struct text_style *ts, const char *s) {
    return (float)strlen(s) * ts->size * (ts->scale_x > 0.f ? ts->scale_x : 1.f);
}
float _gfx_render_text(Texture *dst, char *msg, struct text_render_metrics *tm) {
    (void)dst;
    float sz = tm->font_size ? tm->font_size->size : 14.f;
    if (g_nr_dt < 64) {
        g_dt[g_nr_dt].x = tm->x;
        g_dt[g_nr_dt].y = tm->y;
        g_dt[g_nr_dt].size = sz;
        g_dt[g_nr_dt].scale_x = tm->scale_x;
        g_dt[g_nr_dt].mode = tm->mode;
        snprintf(g_dt[g_nr_dt].text, sizeof(g_dt[g_nr_dt].text), "%s", msg);
        g_nr_dt++;
    }
    return (float)strlen(msg) * sz * tm->scale_x;
}

"""
            + snippet
            + r"""

int main(void) {
    /* 1. Multi-line tooltip loop with hardcoded y += 16 at 150% (14 -> 21) */
    Texture tooltip = { .handle = 10, .ctx_gen = 1, .w = 300, .h = 200 };
    font_metrics.size = 14;
    gfx_set_modifier_font_scale(150);
    g_nr_dt = 0;
    gfx_draw_text_to_pmap(&tooltip, 8, 8, "LineZero");
    gfx_draw_text_to_pmap(&tooltip, 8, 24, "LineOne");
    gfx_draw_text_to_pmap(&tooltip, 8, 40, "LineTwo");
    assert(g_nr_dt == 3);
    assert(g_dt[0].size == 21.0f && g_dt[0].y == 8);
    assert(g_dt[1].size == 21.0f && g_dt[1].y >= 8 + 21 + 2);
    assert(g_dt[2].size == 21.0f && g_dt[2].y >= g_dt[1].y + 21 + 2);

    /* 2. Paired PMAP + AMAP and drop-shadow (+1,+1) stay pixel-aligned */
    Texture paired = { .handle = 11, .ctx_gen = 1, .w = 200, .h = 80 };
    g_nr_dt = 0;
    gfx_draw_text_to_pmap(&paired, 10, 10, "Header");
    gfx_draw_text_to_amap(&paired, 10, 10, "Header");
    assert(g_nr_dt == 2);
    assert(g_dt[0].y == g_dt[1].y && g_dt[0].size == g_dt[1].size);

    Texture shadow = { .handle = 12, .ctx_gen = 1, .w = 200, .h = 80 };
    g_nr_dt = 0;
    gfx_draw_text_to_pmap(&shadow, 11, 11, "Shadow");
    gfx_draw_text_to_pmap(&shadow, 10, 10, "Shadow");
    assert(g_nr_dt == 2);
    assert(g_dt[0].y == g_dt[1].y + 1 && g_dt[0].size == g_dt[1].size);

    /* 3. Tight single-line button (100x20) at 160% clamps height & width cleanly */
    Texture btn = { .handle = 13, .ctx_gen = 1, .w = 100, .h = 20 };
    font_metrics.size = 14;
    gfx_set_modifier_font_scale(160);
    g_nr_dt = 0;
    gfx_draw_text_to_pmap(&btn, 4, 2, "Status"); /* 6 chars, orig 84px */
    assert(g_nr_dt == 1);
    assert(g_dt[0].y + g_dt[0].size <= 20.0f);
    assert(g_dt[0].x + 6.0f * g_dt[0].size * g_dt[0].scale_x <= 100.5f);

    printf("OK\n");
    return 0;
}
"""
        )
        out = compile_and_run(harness)
        self.assertEqual(out.strip(), "OK")


if __name__ == "__main__":
    unittest.main()
