#!/usr/bin/env python3
"""GLES 3.0 tests for dynamic RGBA8 glyph atlas and batched quad text rendering."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

if __package__:
    from .test_flat_and_blur_perf_regressions import CC, ROOT, find_gles_env
else:
    from test_flat_and_blur_perf_regressions import CC, ROOT, find_gles_env


HARNESS = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/font.h"
#include "gfx/shader_cache.h"
#include "sact.h"
#include "scene.h"
#include "sprite.h"
#include "reign.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts/parts_internal.h"

struct config config = {
	.game_name = "text-atlas-batch-gles",
	.view_width = 512,
	.view_height = 256,
	.text_x_scale = 1.0f,
};
struct ain *ain = NULL;
bool game_evenicle_rance_cn = false;
bool game_rance03_mg = false;
bool game_okusama = false;
bool parts_v2 = true;
bool parts_hierarchical_matrix = true;
bool parts_multi_controller = false;
bool parts_message_window_show = true;
bool gfx_text_advance_edges = true;
bool scene_is_dirty = false;

static struct parts_context g_ctx = {
	.list = TAILQ_HEAD_INITIALIZER(g_ctx.list),
	.dirty = TAILQ_HEAD_INITIALIZER(g_ctx.dirty),
};
struct parts_context *parts_current = &g_ctx;

// External symbols required by video.c / draw.c / parts
void modifier_on_frame(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
struct RE_plugin *RE_get_plugin(int p) { (void)p; return NULL; }
void parts_text_box_set_display(struct parts *p, const char *c) { (void)p; (void)c; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
int parts_scrollbar_range(struct parts_scrollbar *s) { (void)s; return 0; }
int parts_scrollbar_skin_state(struct parts_scrollbar *s, int piece) { (void)s; (void)piece; return 0; }
void parts_scrollbar_rects(struct parts *p, Rectangle rects[4]) { (void)p; memset(rects, 0, sizeof(Rectangle) * 4); }
void parts_flat_clear_emitter_births(struct flat_layer_state *s) { (void)s; }
struct flat_emitter_birth *parts_flat_get_emitter_birth(struct flat_layer_state *s,
		const struct flat_timeline *tl, int idx, int frame, unsigned inst, bool c)
{
	(void)s; (void)tl; (void)idx; (void)frame; (void)inst; (void)c;
	return NULL;
}
unsigned parts_flat_key_count(const struct flat_timeline *tl, int frame) { (void)tl; (void)frame; return 0; }
const struct flat_key_data_graphic *parts_flat_key(const struct flat_timeline *tl, int frame, unsigned inst)
{
	(void)tl; (void)frame; (void)inst;
	return NULL;
}
int parts_flat_find_library(struct flat *fl, const char *n) { (void)fl; (void)n; return -1; }
int parts_flat_stop_motion_get_cg_lib(struct parts_flat *f, int sm, int loc) { (void)f; (void)sm; (void)loc; return -1; }
bool parts_flat_emitter_get_align_offset(struct parts_flat *f, int idx, vec2 out) { (void)f; (void)idx; (void)out; return false; }
void parts_flat_foreach_emitter_particle(struct parts_flat *f, int idx, const struct flat_timeline *tl,
		unsigned inst, int bf, int age, int fc, flat_emitter_particle_fn fn, void *ud)
{
	(void)f; (void)idx; (void)tl; (void)inst; (void)bf; (void)age; (void)fc; (void)fn; (void)ud;
}
void parts_flat_build_layer_matrix(const struct flat_key_data_graphic *k, vec2 pos,
		bool ur, bool us, bool uo, bool rl, bool rt, mat4 out)
{
	(void)k; (void)pos; (void)ur; (void)us; (void)uo; (void)rl; (void)rt;
	glm_mat4_identity(out);
}
void parts_flat_build_emitter_base_matrix(const struct flat_emitter *em,
		const struct flat_key_stack *stack, mat4 out)
{
	(void)em; (void)stack;
	glm_mat4_identity(out);
}
void parts_flat_emitter_resolve_layer(const struct flat_emitter *em,
		const struct flat_key_data_graphic *k, float pa, float la,
		struct flat_emitter_layer_effective *out)
{
	(void)em; (void)k; (void)pa; (void)la;
	memset(out, 0, sizeof(*out));
}
void parts_component_dirty(struct parts *p) { (void)p; }
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h)
{
	(void)p;
	c->surface_area = (Rectangle){ x, y, w, h };
}
bool parts_is_visible(struct parts *p) { return p && p->global.show && p->global.alpha > 0; }
struct parts_state *parts_display_state(struct parts *p) { return &p->states[p->state]; }
int parts_get_modifier_scrollbar_scale(void) { return 100; }
bool parts_build_construction_process(struct parts *p, struct parts_construction_process *cp)
{
	(void)p; (void)cp;
	return false;
}

static struct parts *g_extra_clipper = NULL;

struct parts *parts_try_get(int no)
{
	if (g_extra_clipper && g_extra_clipper->no == no)
		return g_extra_clipper;
	struct parts *p;
	PARTS_LIST_FOREACH(p) {
		if (p->no == no)
			return p;
	}
	return NULL;
}
struct parts *parts_get(int no) { return parts_try_get(no); }
struct parts_text *parts_get_text(struct parts *p, int s) { return &p->states[s].text; }

void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h)
{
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

void parts_world_matrix(struct parts *p, mat4 out)
{
	if (p->parent) {
		parts_world_matrix(p->parent, out);
	} else {
		glm_mat4_identity(out);
	}
	glm_translate(out, (vec3){ p->local.pos.x, p->local.pos.y, 0.0f });
	if (p->local.rotation.z != 0.0f)
		glm_rotate_z(out, glm_rad(p->local.rotation.z), out);
	if (p->local.rotation.x != 0.0f)
		glm_rotate_x(out, glm_rad(-p->local.rotation.x), out);
	if (p->local.rotation.y != 0.0f)
		glm_rotate_y(out, glm_rad(p->local.rotation.y), out);
	glm_scale(out, (vec3){ p->local.scale.x, p->local.scale.y, 1.0f });
}

// Wrap GL / gfx counters
static int g_draw_calls = 0;
static int g_draw_quads = 0;
static int g_rgba_allocs = 0;
static int g_rgba_deletes = 0;
static int g_gl_delete_tex_calls = 0;
static bool g_ignore_tex_count = false;

void __real_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices);
void __wrap_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
	g_draw_calls++;
	if (mode == GL_TRIANGLES)
		g_draw_quads += count / 6;
	else
		g_draw_quads++;
	__real_glDrawElements(mode, count, type, indices);
}

void __real_glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei n);
void __wrap_glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei n)
{
	g_draw_calls++;
	g_draw_quads += n;
	__real_glDrawElementsInstanced(mode, count, type, indices, n);
}

void __real_gfx_init_texture_rgba(struct texture *t, int w, int h, SDL_Color color);
void __wrap_gfx_init_texture_rgba(struct texture *t, int w, int h, SDL_Color color)
{
	if (!g_ignore_tex_count)
		g_rgba_allocs++;
	__real_gfx_init_texture_rgba(t, w, h, color);
}

void __real_gfx_delete_texture(struct texture *t);
void __wrap_gfx_delete_texture(struct texture *t)
{
	if (!g_ignore_tex_count && t && t->handle)
		g_rgba_deletes++;
	__real_gfx_delete_texture(t);
}

void __real_glDeleteTextures(GLsizei n, const GLuint *textures);
void __wrap_glDeleteTextures(GLsizei n, const GLuint *textures)
{
	g_gl_delete_tex_calls += n;
	__real_glDeleteTextures(n, textures);
}

// Deterministic procedural glyph renderer using REAL gfx_draw_glyph_mode + dilate_shader!
static bool g_force_overhang = false;

static uint32_t glyph_code_id(const char *ch)
{
	const unsigned char *u = (const unsigned char *)ch;
	if (!u[0])
		return 0;
	if (SJIS_2BYTE(u[0]) && u[1])
		return ((uint32_t)u[0] << 8) | u[1];
	return u[0];
}

float gfx_size_char(struct text_style *ts, const char *ch)
{
	const unsigned char *u = (const unsigned char *)ch;
	bool wide = u && u[0] && SJIS_2BYTE(u[0]) && u[1];
	float base = wide ? ts->size : (ts->size * 0.6f);
	if (gfx_text_advance_edges)
		base += text_style_side_pad(ts->edge_left, ts->bold_width)
			+ text_style_side_pad(ts->edge_right, ts->bold_width);
	float sx = ts->scale_x > 0.0f ? ts->scale_x : 1.0f;
	return max(1.0f, base * sx);
}

static void render_procedural_glyph(Texture *dst, float x, int y, const char *msg,
		struct text_style *ts, SDL_Color color, float dilate_w)
{
	if (!dst || !dst->handle || !msg || !msg[0])
		return;
	uint32_t id = glyph_code_id(msg);
	bool wide = (id > 0xff);
	int gw = max(4, (int)roundf(ts->size * (wide ? 0.85f : 0.55f)));
	int gh = max(4, (int)roundf(ts->size * 0.85f));
	int overhang = g_force_overhang ? 6 : 0;
	int bw = gw + overhang * 2;
	int bh = gh + overhang * 2;
	uint8_t *rmap = calloc((size_t)bw * (size_t)bh, 1);
	assert(rmap);

	// Build a rich asymmetric anti-aliased stroke pattern unique per glyph id.
	uint32_t h = id * 2654435761u;
	float cx = (float)bw * (0.35f + 0.30f * ((h & 15u) / 15.0f));
	float cy = (float)bh * (0.35f + 0.30f * (((h >> 4) & 15u) / 15.0f));
	float r_outer = (float)min(gw, gh) * 0.42f;
	int diag_mode = (int)((h >> 8) & 3u);
	for (int py = 0; py < bh; py++) {
		for (int px = 0; px < bw; px++) {
			uint8_t v = 0;
			if (g_force_overhang && (px < overhang || py < overhang ||
					px >= bw - overhang || py >= bh - overhang)) {
				// Intentional overhang outside the tile bounds to verify gfx_set_draw_clip!
				v = 220;
			} else {
				float dx = (float)px - cx;
				float dy = (float)py - cy;
				float dist = sqrtf(dx * dx + dy * dy);
				if (fabsf(dist - r_outer * 0.65f) < 1.8f) {
					float cov = 1.0f - fabsf(dist - r_outer * 0.65f) / 1.8f;
					v = (uint8_t)min(255, max(0, (int)lroundf(cov * 255.0f)));
				}
				// Add vertical/horizontal/diagonal strokes varying by glyph id
				int bar_x = overhang + (int)((h >> 12) % (uint32_t)max(1, gw - 2)) + 1;
				int bar_y = overhang + (int)((h >> 16) % (uint32_t)max(1, gh - 2)) + 1;
				if (abs(px - bar_x) <= 1 && py >= overhang + 1 && py < bh - overhang - 1)
					v = max(v, (uint8_t)(px == bar_x ? 255 : 140));
				if (abs(py - bar_y) <= 1 && px >= overhang + 1 && px < bw - overhang - 1)
					v = max(v, (uint8_t)(py == bar_y ? 255 : 140));
				if (diag_mode == 1 && abs((px - overhang) - (py - overhang)) <= 1)
					v = max(v, (uint8_t)190);
				if (diag_mode == 2 && abs((px - overhang) + (py - overhang) - min(gw, gh)) <= 1)
					v = max(v, (uint8_t)210);
			}
			rmap[(size_t)py * (size_t)bw + (size_t)px] = v;
		}
	}

	bool prev_ignore = g_ignore_tex_count;
	g_ignore_tex_count = true;
	Texture glyph_tex = {0};
	gfx_init_texture_rmap(&glyph_tex, bw, bh, rmap);
	free(rmap);

	float sx = ts->scale_x > 0.0f ? ts->scale_x : 1.0f;
	gfx_begin_draw_target(dst);
	gfx_draw_glyph_mode(dst, x - (float)overhang * sx, y - overhang, &glyph_tex,
			color, sx, dilate_w, GLYPH_COPY);
	gfx_end_draw_target();
	gfx_delete_texture(&glyph_tex);
	g_ignore_tex_count = prev_ignore;
}

float gfx_render_text_edge_only(Texture *dst, float x, int y, char *msg, struct text_style *ts)
{
	float edge_w = text_style_edge_width(ts);
	if (edge_w <= 0.01f)
		return 0.0f;
	render_procedural_glyph(dst, x, y, msg, ts, ts->edge_color, edge_w);
	return gfx_size_char(ts, msg) + ts->font_spacing;
}

float gfx_render_text_core_only(Texture *dst, float x, int y, char *msg, struct text_style *ts)
{
	render_procedural_glyph(dst, x, y, msg, ts, ts->color, ts->bold_width);
	return gfx_size_char(ts, msg) + ts->font_spacing;
}

int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_get_line_spacing_pct(void) { return 100; }
float gfx_scale_line_pitch(float pitch) { return pitch; }
int gfx_overflow_guard_enabled(void) { return 1; }

#include "parts/text.c"
#include "parts/render.c"

static void make_distinct_char(int idx, char out[4])
{
	// Generate 2-byte Shift-JIS-compatible distinct codes (0x81..0x9f, 0x40..0x7e)
	// plus ASCII for idx < 64.
	if (idx < 64) {
		out[0] = (char)('!' + idx);
		out[1] = '\0';
		out[2] = '\0';
		out[3] = '\0';
	} else {
		int k = idx - 64;
		out[0] = (char)(0x81 + (k / 60));
		out[1] = (char)(0x40 + (k % 60));
		out[2] = '\0';
		out[3] = '\0';
	}
}

static struct parts *create_text_part(int no, float x, float y, float size,
		float edge, float bold, SDL_Color color, SDL_Color edge_color, const char *str)
{
	struct parts *p = calloc(1, sizeof(*p));
	assert(p);
	p->no = no;
	p->sp.render = parts_sprite_render;
	p->origin_mode = 1;
	p->local.pos = (SDL_FPoint){ x, y };
	p->local.scale.x = 1.0f;
	p->local.scale.y = 1.0f;
	p->local.show = true;
	p->local.alpha = 255;
	p->local.multiply_color = (SDL_Color){ 255, 255, 255, 255 };
	p->global = p->local;
	p->states[0].type = PARTS_TEXT;
	struct parts_text *t = &p->states[0].text;
	t->ts.size = size;
	t->ts.scale_x = 1.0f;
	t->ts.space_scale_x = 1.0f;
	t->ts.color = color;
	t->ts.edge_color = edge_color;
	t->ts.bold_width = bold;
	t->line_space = 4;
	text_style_set_edge_width(&t->ts, edge);
	struct string *s = make_string(str, (unsigned)strlen(str));
	parts_text_append(p, t, s);
	free_string(s);
	return p;
}

static void free_text_part(struct parts *p)
{
	if (!p)
		return;
	if (p->states[0].type == PARTS_TEXT)
		parts_text_free(&p->states[0].text);
	free(p);
}

static int compare_rgba(const uint8_t *a, const uint8_t *b, int w, int h, int *diff_pixels_out)
{
	int max_diff = 0;
	int diff_px = 0;
	for (int i = 0; i < w * h; i++) {
		int px_max = 0;
		for (int c = 0; c < 4; c++) {
			int d = abs((int)a[i * 4 + c] - (int)b[i * 4 + c]);
			if (d > px_max)
				px_max = d;
		}
		if (px_max > 0)
			diff_px++;
		if (px_max > max_diff)
			max_diff = px_max;
	}
	if (diff_pixels_out)
		*diff_pixels_out = diff_px;
	return max_diff;
}

static void assert_has_visible_pixels(const uint8_t *px, int w, int h, const char *label)
{
	int nonbg = 0;
	for (int i = 0; i < w * h; i++) {
		if (px[i * 4 + 3] > 0 && (px[i * 4 + 0] != 12 || px[i * 4 + 1] != 18 || px[i * 4 + 2] != 26))
			nonbg++;
	}
	if (nonbg == 0) {
		fprintf(stderr, "FAIL: %s rendered zero visible pixels!\n", label);
		abort();
	}
}

static uint8_t *render_parts_to_target(Texture *dst, struct parts **plist, int count,
		struct parts_message_window *mw, bool use_batch, bool use_pass,
		int *out_calls, int *out_quads)
{
	GLuint saved_quad_prog = quad_shader.program;
	if (!use_batch)
		quad_shader.program = 0;

	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
	glClearColor(12.0f / 255.0f, 18.0f / 255.0f, 26.0f / 255.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	g_draw_calls = 0;
	g_draw_quads = 0;
	if (use_pass)
		parts_render_pass_begin();
	for (int i = 0; i < count; i++) {
		if (mw) {
			parts_render_text(plist[i], &plist[i]->states[0].text, mw);
		} else {
			parts_render(plist[i]);
		}
	}
	if (use_pass)
		parts_render_pass_end();
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);

	quad_shader.program = saved_quad_prog;
	if (out_calls) *out_calls = g_draw_calls;
	if (out_quads) *out_quads = g_draw_quads;

	uint8_t *pixels = gfx_get_pixels(dst);
	assert(pixels != NULL);
	assert(glGetError() == GL_NO_ERROR);
	return pixels;
}

// 1. Test gfx_set_draw_clip + gfx_load_inline_shader directly
static void test_draw_clip_and_inline_shader(void)
{
	assert(quad_shader.program != 0);
	assert(quad_shader.vao != 0 && quad_shader.vbo != 0 && quad_shader.ebo != 0);
	assert(glGetError() == GL_NO_ERROR);

	g_ignore_tex_count = true;
	Texture dst = {0};
	gfx_init_texture_rgba(&dst, 64, 64, (SDL_Color){0, 0, 0, 0});

	// Clipped fill inside [10, 30) x [12, 28)
	Rectangle clip = { 10, 12, 20, 16 };
	gfx_set_draw_clip(&clip);
	gfx_fill_with_alpha(&dst, 0, 0, 64, 64, 200, 100, 50, 255);

	// Empty intersection must skip draw call completely
	Rectangle disjoint = { 40, 40, 10, 10 };
	gfx_set_draw_clip(&disjoint);
	g_draw_calls = 0;
	gfx_fill_with_alpha(&dst, 0, 0, 20, 20, 255, 255, 255, 255);
	assert(g_draw_calls == 0);
	gfx_set_draw_clip(NULL);

	uint8_t *px = gfx_get_pixels(&dst);
	for (int y = 0; y < 64; y++) {
		for (int x = 0; x < 64; x++) {
			uint8_t *p = px + (y * 64 + x) * 4;
			bool inside = (x >= 10 && x < 30 && y >= 12 && y < 28);
			if (inside) {
				assert(p[0] == 200 && p[1] == 100 && p[2] == 50 && p[3] == 255);
			} else {
				assert(p[0] == 0 && p[1] == 0 && p[2] == 0 && p[3] == 0);
			}
		}
	}
	free(px);
	gfx_delete_texture(&dst);
	g_ignore_tex_count = false;
	assert(glGetError() == GL_NO_ERROR);

	// Verify gfx_load_inline_shader integrates with gfx_shader_cache when enabled
	struct gfx_shader_cache_stats st0 = {0}, st1 = {0}, st2 = {0};
	gfx_shader_cache_get_stats(&st0);
	if (st0.enabled) {
		static const char *const attribs[] = { "a_pos", "a_uv", "a_alpha", "a_add", "a_mul" };
		GLuint p1 = gfx_load_inline_shader("parts_quad_cache_test", quad_vs_src, quad_fs_src, attribs, 5);
		assert(p1 != 0);
		gfx_shader_cache_get_stats(&st1);
		assert(st1.stores >= st0.stores + 1);
		glDeleteProgram(p1);

		GLuint p2 = gfx_load_inline_shader("parts_quad_cache_test", quad_vs_src, quad_fs_src, attribs, 5);
		assert(p2 != 0);
		gfx_shader_cache_get_stats(&st2);
		assert(st2.hits >= st1.hits + 1);
		glDeleteProgram(p2);
		printf("inline_shader_cache: stores=%u hits=%u\n", st2.stores, st2.hits);
	}
	assert(glGetError() == GL_NO_ERROR);
	printf("PASS: test_draw_clip_and_inline_shader\n");
}

// 2. Test 80 outlined 1-char PARTS_TEXT parts: draw call & texture reduction + gutter isolation
static void test_draw_call_and_texture_reduction(void)
{
	parts_text_end_session();
	g_ignore_tex_count = true;
	Texture dst = {0};
	gfx_init_texture_rgba(&dst, config.view_width, config.view_height, (SDL_Color){0, 0, 0, 0});
	g_ignore_tex_count = false;

	enum { N = 80 };
	struct parts *atlas_parts[N];
	struct parts *standalone_parts[N];

	// Build 80 distinct 1-char outlined PARTS_TEXT parts using atlas (with intentional overhang!)
	g_rgba_allocs = 0;
	g_force_overhang = true;
	for (int i = 0; i < N; i++) {
		char ch[4];
		make_distinct_char(i, ch);
		float x = 8.0f + (float)((i % 20) * 24);
		float y = 12.0f + (float)((i / 20) * 32);
		atlas_parts[i] = create_text_part(1000 + i, x, y, 20.0f, 2.0f, 0.5f,
				(SDL_Color){ 245, 240, 220, 255 }, (SDL_Color){ 30, 20, 60, 255 }, ch);
	}
	int atlas_tex_count = g_rgba_allocs;
	assert(atlas_tex_count == 1);
	assert(atlas_pages[0].tex.handle != 0);
	assert(atlas_pages[1].tex.handle == 0);

	// Verify EVERY 1px transparent gutter around ALL 160 tiles on atlas page 0 is strictly (0,0,0,0)!
	uint8_t *atlas_px = gfx_get_pixels(&atlas_pages[0].tex);
	assert(atlas_px != NULL);
	for (int i = 0; i < N; i++) {
		struct parts_text_char *ch = &atlas_parts[i]->states[0].text.lines[0].chars[0];
		Rectangle rects[2] = { ch->t_edge_rect, ch->t_rect };
		assert(ch->t.handle == atlas_pages[0].tex.handle);
		assert(ch->t_edge.handle == atlas_pages[0].tex.handle);
		for (int k = 0; k < 2; k++) {
			Rectangle r = rects[k];
			assert(r.x >= 1 && r.y >= 1 && r.x + r.w <= PARTS_ATLAS_PAGE_SIZE - 1 &&
					r.y + r.h <= PARTS_ATLAS_PAGE_SIZE - 1);
			// Top & bottom gutter rows
			for (int gx = r.x - 1; gx <= r.x + r.w; gx++) {
				const uint8_t *top = atlas_px + ((r.y - 1) * PARTS_ATLAS_PAGE_SIZE + gx) * 4;
				const uint8_t *bot = atlas_px + ((r.y + r.h) * PARTS_ATLAS_PAGE_SIZE + gx) * 4;
				assert((top[0] | top[1] | top[2] | top[3]) == 0);
				assert((bot[0] | bot[1] | bot[2] | bot[3]) == 0);
			}
			// Left & right gutter columns
			for (int gy = r.y; gy < r.y + r.h; gy++) {
				const uint8_t *lft = atlas_px + (gy * PARTS_ATLAS_PAGE_SIZE + (r.x - 1)) * 4;
				const uint8_t *rgt = atlas_px + (gy * PARTS_ATLAS_PAGE_SIZE + (r.x + r.w)) * 4;
				assert((lft[0] | lft[1] | lft[2] | lft[3]) == 0);
				assert((rgt[0] | rgt[1] | rgt[2] | rgt[3]) == 0);
			}
		}
	}
	free(atlas_px);

	int batched_calls = 0, batched_quads = 0;
	uint8_t *px_batched = render_parts_to_target(&dst, atlas_parts, N, NULL, true, true,
			&batched_calls, &batched_quads);
	assert(batched_calls == 1);
	assert(batched_quads == N * 2);
	assert_has_visible_pixels(px_batched, dst.w, dst.h, "80 outlined 1-char parts batched");

	int fallback_calls = 0, fallback_quads = 0;
	uint8_t *px_fallback = render_parts_to_target(&dst, atlas_parts, N, NULL, false, true,
			&fallback_calls, &fallback_quads);
	assert(fallback_calls == N * 2);
	assert(fallback_quads == N * 2);
	assert(!memcmp(px_batched, px_fallback, (size_t)dst.w * (size_t)dst.h * 4));

	// Now build standalone unatlased reference (temporarily disable atlas pages)
	for (int i = 0; i < N; i++)
		free_text_part(atlas_parts[i]);
	parts_text_end_session();

	int saved_max_pages = atlas_max_pages;
	atlas_max_pages = 0;
	g_rgba_allocs = 0;
	for (int i = 0; i < N; i++) {
		char ch[4];
		make_distinct_char(i, ch);
		float x = 8.0f + (float)((i % 20) * 24);
		float y = 12.0f + (float)((i / 20) * 32);
		standalone_parts[i] = create_text_part(2000 + i, x, y, 20.0f, 2.0f, 0.5f,
				(SDL_Color){ 245, 240, 220, 255 }, (SDL_Color){ 30, 20, 60, 255 }, ch);
	}
	int standalone_tex_count = g_rgba_allocs;
	assert(standalone_tex_count == N * 2);
	atlas_max_pages = saved_max_pages;
	g_force_overhang = false;

	int ref_calls = 0, ref_quads = 0;
	uint8_t *px_ref = render_parts_to_target(&dst, standalone_parts, N, NULL, false, true,
			&ref_calls, &ref_quads);
	assert(ref_calls == N * 2);
	assert(ref_quads == N * 2);
	int diff_px = 0;
	int max_d = compare_rgba(px_ref, px_batched, dst.w, dst.h, &diff_px);
	assert(max_d == 0 && diff_px == 0);

	printf("metrics_80_outlined: atlas_textures=%d standalone_textures=%d batched_calls=%d unbatched_calls=%d quads=%d max_diff=%d\n",
			atlas_tex_count, standalone_tex_count, batched_calls, ref_calls, batched_quads, max_d);

	free(px_batched);
	free(px_fallback);
	free(px_ref);
	for (int i = 0; i < N; i++)
		free_text_part(standalone_parts[i]);
	parts_text_end_session();

	// Also verify batch capacity overflow (> 512 quads: 300 outlined parts = 600 quads -> 2 calls)
	enum { M = 300 };
	struct parts *many[M];
	for (int i = 0; i < M; i++) {
		char ch[4];
		make_distinct_char(i % 60, ch);
		many[i] = create_text_part(3000 + i, 4.0f + (float)((i % 30) * 16),
				4.0f + (float)((i / 30) * 20), 16.0f, 1.5f, 0.0f,
				(SDL_Color){ 255, 255, 255, 255 }, (SDL_Color){ 0, 0, 0, 255 }, ch);
	}
	int over_calls = 0, over_quads = 0;
	uint8_t *px_over_b = render_parts_to_target(&dst, many, M, NULL, true, true, &over_calls, &over_quads);
	assert(over_calls == 2 && over_quads == M * 2);
	int over_ref_calls = 0, over_ref_quads = 0;
	uint8_t *px_over_u = render_parts_to_target(&dst, many, M, NULL, false, true, &over_ref_calls, &over_ref_quads);
	assert(over_ref_calls == M * 2);
	assert(!memcmp(px_over_b, px_over_u, (size_t)dst.w * (size_t)dst.h * 4));
	printf("metrics_600_quads: batched_calls=%d unbatched_calls=%d quads=%d\n",
			over_calls, over_ref_calls, over_quads);

	free(px_over_b);
	free(px_over_u);
	for (int i = 0; i < M; i++)
		free_text_part(many[i]);
	parts_text_end_session();

	g_ignore_tex_count = true;
	gfx_delete_texture(&dst);
	g_ignore_tex_count = false;
}

// 3. Test pixel-exact parity across ALL rendering features
static void test_all_rendering_modes_pixel_exact(void)
{
	parts_text_end_session();
	g_ignore_tex_count = true;
	Texture dst = {0};
	gfx_init_texture_rgba(&dst, config.view_width, config.view_height, (SDL_Color){0, 0, 0, 0});
	g_ignore_tex_count = false;

	// Helper macro-like check: compare batched vs unbatched (atlas) AND assert exact match
	// 3a. Plain + outlined + bold multi-line text with add_color, sub_color_mode, multiply_color, rotation/skew/scale
	struct parts parent_skew = {0};
	parent_skew.local.pos = (SDL_FPoint){ 180.0f, 40.0f };
	parent_skew.local.scale.x = 1.25f;
	parent_skew.local.scale.y = 0.85f;
	parent_skew.local.rotation.z = 12.0f;
	parent_skew.local.show = true;
	parent_skew.local.alpha = 255;
	parent_skew.local.multiply_color = (SDL_Color){ 255, 255, 255, 255 };
	parent_skew.global = parent_skew.local;

	struct parts *p_plain = create_text_part(10, 12.0f, 10.0f, 22.0f, 0.0f, 0.0f,
			(SDL_Color){ 240, 220, 180, 255 }, (SDL_Color){ 0, 0, 0, 255 }, "Hello\nWorld!");
	struct parts *p_outlined = create_text_part(11, 12.0f, 75.0f, 22.0f, 2.0f, 0.0f,
			(SDL_Color){ 255, 250, 200, 255 }, (SDL_Color){ 40, 10, 90, 255 }, "ABCDE");
	p_outlined->local.add_color = (SDL_Color){ 60, 20, 10, 0 };
	p_outlined->global.add_color = p_outlined->local.add_color;
	p_outlined->global.multiply_color = (SDL_Color){ 220, 180, 140, 255 };

	struct parts *p_sub = create_text_part(12, 12.0f, 115.0f, 22.0f, 2.0f, 1.5f,
			(SDL_Color){ 250, 230, 210, 255 }, (SDL_Color){ 80, 120, 160, 255 }, "BOLD!");
	p_sub->sub_color_mode = true;
	p_sub->local.add_color = (SDL_Color){ 90, 40, 25, 0 };
	p_sub->global.add_color = p_sub->local.add_color;
	p_sub->global.alpha = 200;

	struct parts *p_rot = create_text_part(13, 20.0f, 15.0f, 24.0f, 2.0f, 1.0f,
			(SDL_Color){ 180, 255, 190, 255 }, (SDL_Color){ 20, 50, 20, 255 }, "RotScale");
	p_rot->parent = &parent_skew;
	p_rot->local.rotation.z = -24.5f;
	p_rot->local.scale.x = 1.15f;
	p_rot->local.scale.y = 0.9f;

	// Axis-aligned plain + outlined + bold + add_color + sub_color_mode + multiply_color: bit-exact!
	struct parts *batch_aligned[] = { p_plain, p_outlined, p_sub };
	int c_b = 0, q_b = 0, c_u = 0, q_u = 0;
	uint8_t *px_b = render_parts_to_target(&dst, batch_aligned, 3, NULL, true, true, &c_b, &q_b);
	uint8_t *px_u = render_parts_to_target(&dst, batch_aligned, 3, NULL, false, true, &c_u, &q_u);
	assert(c_b == 1 && c_u == q_b);
	assert_has_visible_pixels(px_b, dst.w, dst.h, "plain/outlined/bold/sub");
	int diff_px = 0;
	int max_d = compare_rgba(px_b, px_u, dst.w, dst.h, &diff_px);
	assert(max_d == 0 && diff_px == 0);
	free(px_b);
	free(px_u);

	// Rotated + scaled + parent-skewed text (batched + axis-aligned together in 1 draw call!)
	struct parts *batch1[] = { p_plain, p_outlined, p_sub, p_rot };
	px_b = render_parts_to_target(&dst, batch1, 4, NULL, true, true, &c_b, &q_b);
	px_u = render_parts_to_target(&dst, batch1, 4, NULL, false, true, &c_u, &q_u);
	assert(c_b == 1 && c_u == q_b);
	max_d = compare_rgba(px_b, px_u, dst.w, dst.h, &diff_px);
	assert(max_d <= 1 && diff_px <= 4);
	free(px_b);
	free(px_u);

	// 3b. Standalone auto_pass (render outside parts_render_pass_begin/end)
	uint8_t *px_auto = render_parts_to_target(&dst, &p_outlined, 1, NULL, true, false, &c_b, &q_b);
	uint8_t *px_auto_ref = render_parts_to_target(&dst, &p_outlined, 1, NULL, false, false, &c_u, &q_u);
	assert(c_b == 1 && c_u == q_b);
	assert(!memcmp(px_auto, px_auto_ref, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_auto);
	free(px_auto_ref);

	// 3c. Per-char typewriter fade + message->text_area crop
	struct parts *p_msg = create_text_part(14, 40.0f, 30.0f, 24.0f, 2.0f, 0.0f,
			(SDL_Color){ 255, 255, 255, 255 }, (SDL_Color){ 10, 30, 80, 255 }, "FadeCrop01\nSecondLine");
	p_msg->states[0].common.h = 80;
	struct parts_text *mt = &p_msg->states[0].text;
	for (unsigned li = 0; li < mt->nr_lines; li++) {
		for (int ci = 0; ci < mt->lines[li].nr_chars; ci++) {
			mt->lines[li].chars[ci].fade_start = (double)(ci * 25 + li * 40);
			mt->lines[li].chars[ci].fade_time = 80.0;
		}
	}
	struct parts_message_window mw = {0};
	mw.active = true;
	mw.fixed = false;
	mw.elapsed = 140;
	mw.text_area = (Rectangle){ 14, 6, 96, 40 }; // crops left, right, top, bottom mid-glyph!

	uint8_t *px_mw_b = render_parts_to_target(&dst, &p_msg, 1, &mw, true, true, &c_b, &q_b);
	uint8_t *px_mw_u = render_parts_to_target(&dst, &p_msg, 1, &mw, false, true, &c_u, &q_u);
	assert(c_b == 1 && c_u == q_b && q_b > 0);
	assert_has_visible_pixels(px_mw_b, dst.w, dst.h, "fade + text_area crop");
	assert(!memcmp(px_mw_b, px_mw_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_mw_b);
	free(px_mw_u);

	// 3d. Alpha clipper (semi-transparent gradient alpha mask + outside discard)
	g_ignore_tex_count = true;
	struct parts clipper = {0};
	clipper.no = 900;
	clipper.local.pos = (SDL_FPoint){ 35.0f, 20.0f };
	clipper.local.scale.x = 1.0f;
	clipper.local.scale.y = 1.0f;
	clipper.local.show = true;
	clipper.local.alpha = 255;
	clipper.global = clipper.local;
	clipper.states[0].type = PARTS_CG;
	clipper.states[0].common.w = 120;
	clipper.states[0].common.h = 90;
	uint8_t *mask_px = calloc(120 * 90, 4);
	assert(mask_px);
	for (int y = 0; y < 90; y++) {
		for (int x = 0; x < 120; x++) {
			mask_px[(y * 120 + x) * 4 + 3] = (uint8_t)((x * 255) / 119);
		}
	}
	gfx_init_texture_with_pixels(&clipper.states[0].common.texture, 120, 90, mask_px);
	free(mask_px);
	g_extra_clipper = &clipper;
	g_ignore_tex_count = false;

	p_plain->alpha_clipper_parts_no = 900;
	p_outlined->alpha_clipper_parts_no = 900;
	parts_render_gen++;
	struct parts *clipped[] = { p_plain, p_outlined };
	uint8_t *px_cl_b = render_parts_to_target(&dst, clipped, 2, NULL, true, true, &c_b, &q_b);
	uint8_t *px_cl_u = render_parts_to_target(&dst, clipped, 2, NULL, false, true, &c_u, &q_u);
	assert(c_b == 1 && c_u == q_b);
	assert_has_visible_pixels(px_cl_b, dst.w, dst.h, "alpha_clipper");
	assert(!memcmp(px_cl_b, px_cl_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_cl_b);
	free(px_cl_u);
	p_plain->alpha_clipper_parts_no = 0;
	p_outlined->alpha_clipper_parts_no = 0;
	g_extra_clipper = NULL;
	g_ignore_tex_count = true;
	gfx_delete_texture(&clipper.states[0].common.texture);
	g_ignore_tex_count = false;

	// 3e. Interleaved PARTS_CG (parts_shader with additive/multiply/screen) + PARTS_TEXT (quad_shader)
	g_ignore_tex_count = true;
	struct parts cg1 = {0}, cg2 = {0};
	cg1.no = 901;
	cg1.sp.render = parts_sprite_render;
	cg1.local.pos = (SDL_FPoint){ 10.0f, 10.0f };
	cg1.local.scale.x = 1.0f; cg1.local.scale.y = 1.0f;
	cg1.local.show = true; cg1.local.alpha = 180;
	cg1.local.multiply_color = (SDL_Color){ 255, 255, 255, 255 };
	cg1.global = cg1.local;
	cg1.draw_filter = PARTS_DRAW_FILTER_ADDITIVE;
	cg1.states[0].type = PARTS_CG;
	cg1.states[0].common.w = 180; cg1.states[0].common.h = 120;
	gfx_init_texture_rgba(&cg1.states[0].common.texture, 180, 120, (SDL_Color){ 40, 80, 120, 180 });

	cg2 = cg1;
	cg2.no = 902;
	cg2.local.pos = (SDL_FPoint){ 30.0f, 40.0f };
	cg2.global.pos = cg2.local.pos;
	cg2.draw_filter = PARTS_DRAW_FILTER_MULTIPLY;
	gfx_init_texture_rgba(&cg2.states[0].common.texture, 180, 120, (SDL_Color){ 220, 190, 240, 200 });
	g_ignore_tex_count = false;

	struct parts *interleaved[] = { &cg1, p_outlined, &cg2, p_sub };
	uint8_t *px_il_b = render_parts_to_target(&dst, interleaved, 4, NULL, true, true, &c_b, &q_b);
	uint8_t *px_il_u = render_parts_to_target(&dst, interleaved, 4, NULL, false, true, &c_u, &q_u);
	// 4 calls batched: cg1 (1) + p_outlined (1) + cg2 (1) + p_sub (1)
	assert(c_b == 4 && c_u > c_b);
	assert(!memcmp(px_il_b, px_il_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_il_b);
	free(px_il_u);
	g_ignore_tex_count = true;
	gfx_delete_texture(&cg1.states[0].common.texture);
	gfx_delete_texture(&cg2.states[0].common.texture);
	g_ignore_tex_count = false;

	// 3f. Modifier font_scale reflow (font_scale_offset + font_scale_fit_{x,y})
	parts_set_modifier_font_scale(140);
	enum { FS_N = 14 };
	struct parts *fs_parts[FS_N];
	float fx = 20.0f;
	for (int i = 0; i < FS_N; i++) {
		char ch[4];
		make_distinct_char(i, ch);
		fs_parts[i] = create_text_part(500 + i, fx, 60.0f, 20.0f, 1.5f, 0.0f,
				(SDL_Color){ 255, 255, 255, 255 }, (SDL_Color){ 20, 20, 20, 255 }, ch);
		TAILQ_INSERT_TAIL(&parts_list, fs_parts[i], parts_list_entry);
		fx += (float)fs_parts[i]->states[0].text.orig_w;
	}
	parts_render_gen++;
	uint8_t *px_fs_b = render_parts_to_target(&dst, fs_parts, FS_N, NULL, true, true, &c_b, &q_b);
	uint8_t *px_fs_u = render_parts_to_target(&dst, fs_parts, FS_N, NULL, false, true, &c_u, &q_u);
	assert(c_b == 1 && c_u == FS_N * 2);
	assert(fs_parts[FS_N - 1]->font_scale_offset.x > 0.5f); // reflow actually shifted chars!
	assert(!memcmp(px_fs_b, px_fs_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_fs_b);
	free(px_fs_u);
	while (!TAILQ_EMPTY(&parts_list)) {
		struct parts *p = TAILQ_FIRST(&parts_list);
		TAILQ_REMOVE(&parts_list, p, parts_list_entry);
		free_text_part(p);
	}
	parts_set_modifier_font_scale(100);

	free_text_part(p_plain);
	free_text_part(p_outlined);
	free_text_part(p_sub);
	free_text_part(p_rot);
	free_text_part(p_msg);

	// 3g. Verify ALL 4 draw_filter modes (NORMAL, ADDITIVE, MULTIPLY, SCREEN) match parts_shader 100% identically!
	g_ignore_tex_count = true;
	Texture src_pat = {0};
	uint8_t pat_px[32 * 32 * 4];
	for (int y = 0; y < 32; y++) {
		for (int x = 0; x < 32; x++) {
			uint8_t *p = pat_px + (y * 32 + x) * 4;
			p[0] = (uint8_t)(40 + x * 6);
			p[1] = (uint8_t)(60 + y * 5);
			p[2] = (uint8_t)(220 - x * 4);
			p[3] = (uint8_t)(80 + ((x + y) * 3) % 175);
		}
	}
	gfx_init_texture_with_pixels(&src_pat, 32, 32, pat_px);
	const int filters[4] = {
		PARTS_DRAW_FILTER_NORMAL,
		PARTS_DRAW_FILTER_ADDITIVE,
		PARTS_DRAW_FILTER_MULTIPLY,
		PARTS_DRAW_FILTER_SCREEN,
	};
	for (int fi = 0; fi < 4; fi++) {
		uint8_t *f_px[2] = { NULL, NULL };
		for (int batched = 0; batched < 2; batched++) {
			GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, &dst, 0, 0, dst.w, dst.h);
			glClearColor(0.35f, 0.45f, 0.55f, 1.0f);
			glClear(GL_COLOR_BUFFER_BIT);
			parts_render_pass_begin();
			mat4 base = GLM_MAT4_IDENTITY_INIT;
			vec3 add_c = { 0.1f, -0.05f, 0.15f };
			vec3 mul_c = { 0.9f, 0.8f, 0.7f };
			if (batched) {
				quad_batch_push_affine(&src_pat, base, 20.0f, 20.0f, 52.0f, 52.0f,
						0.0f, 0.0f, 1.0f, 1.0f, 0.75f, add_c, mul_c, filters[fi], 0);
			} else {
				mat4 mw = MAT4(32, 0, 0, 20,  0, 32, 0, 20,  0, 0, 1, 0,  0, 0, 0, 1);
				Rectangle r = { 0, 0, 32, 32 };
				parts_render_texture(&src_pat, mw, &r, 0.75f, add_c, mul_c, filters[fi], 0);
			}
			parts_render_pass_end();
			gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
			f_px[batched] = gfx_get_pixels(&dst);
			assert(glGetError() == GL_NO_ERROR);
		}
		assert(!memcmp(f_px[0], f_px[1], (size_t)dst.w * (size_t)dst.h * 4));
		free(f_px[0]);
		free(f_px[1]);
	}
	gfx_delete_texture(&src_pat);
	parts_text_end_session();
	gfx_delete_texture(&dst);
	g_ignore_tex_count = false;
	printf("PASS: test_all_rendering_modes_pixel_exact\n");
}

// 4. Test oversized fallback, cache limit scaling, LRU page reclamation, all-busy fallback, flush & end_session
static void test_atlas_lifecycle_and_reclamation(void)
{
	parts_text_end_session();
	g_ignore_tex_count = true;
	Texture dst = {0};
	gfx_init_texture_rgba(&dst, config.view_width, config.view_height, (SDL_Color){0, 0, 0, 0});
	g_ignore_tex_count = false;

	// 4a. Cache limit dynamic page budget scaling
	parts_text_set_cache_limit(512);
	assert(atlas_max_pages == 2);
	parts_text_set_cache_limit(1024);
	assert(atlas_max_pages == 4);
	parts_text_set_cache_limit(2048);
	assert(atlas_max_pages == 8);

	// 4b. Oversized (> 512px) glyph falls back cleanly to standalone texture
	g_rgba_allocs = 0;
	g_rgba_deletes = 0;
	struct parts *big = create_text_part(700, 0.0f, 0.0f, 520.0f, 2.0f, 0.0f,
			(SDL_Color){ 255, 200, 100, 255 }, (SDL_Color){ 20, 40, 80, 255 }, "\x81\x41");
	struct parts_text_char *bch = &big->states[0].text.lines[0].chars[0];
	assert(bch->cache_idx >= 0);
	assert(glyph_cache[bch->cache_idx].page_idx == -1);
	assert(glyph_cache[bch->cache_idx].edge_page_idx == -1);
	assert(bch->t.w > PARTS_ATLAS_MAX_TILE && bch->t.h > PARTS_ATLAS_MAX_TILE);
	assert(bch->t_rect.w == bch->t.w && bch->t_rect.h == bch->t.h);
	assert(g_rgba_allocs == 2); // 1 standalone edge + 1 standalone core, 0 atlas pages!
	assert(atlas_pages[0].tex.handle == 0);

	int c_b = 0, q_b = 0, c_u = 0, q_u = 0;
	uint8_t *px_big_b = render_parts_to_target(&dst, &big, 1, NULL, true, true, &c_b, &q_b);
	uint8_t *px_big_u = render_parts_to_target(&dst, &big, 1, NULL, false, true, &c_u, &q_u);
	assert(c_b == 2 && c_u == 2); // distinct standalone edge + core textures -> 2 draws
	assert(!memcmp(px_big_b, px_big_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_big_b);
	free(px_big_u);
	free_text_part(big);
	parts_text_flush_idle_glyphs();
	assert(g_rgba_deletes == 2); // both standalone textures deleted!

	// 4c. Fill 2 pages (atlas_max_pages = 2) with 240x240 tiles (4x4 = 16 tiles/page),
	//     verify LRU page reclamation when active_refs == 0, and standalone fallback when all busy!
	parts_text_set_cache_limit(512);
	assert(atlas_max_pages == 2);
	g_rgba_allocs = 0;
	g_rgba_deletes = 0;

	// Each plain 240px wide char -> tex_w ~ 244, tex_h ~ 244 -> 4 per shelf, 4 shelves = 16 per page.
	struct parts *page0_parts[16];
	struct parts *page1_parts[16];
	int char_seq = 64; // 2-byte wide glyphs so w ~ size
	for (int i = 0; i < 16; i++) {
		char ch[4];
		make_distinct_char(char_seq++, ch);
		page0_parts[i] = create_text_part(800 + i, 0.0f, 0.0f, 240.0f, 0.0f, 0.0f,
				(SDL_Color){ 255, 255, 255, 255 }, (SDL_Color){ 0, 0, 0, 255 }, ch);
		assert(glyph_cache[page0_parts[i]->states[0].text.lines[0].chars[0].cache_idx].page_idx == 0);
	}
	assert(g_rgba_allocs == 1);
	assert(atlas_pages[0].tex.handle != 0 && atlas_pages[0].active_refs == 16);
	assert(atlas_pages[1].tex.handle == 0);

	for (int i = 0; i < 16; i++) {
		char ch[4];
		make_distinct_char(char_seq++, ch);
		page1_parts[i] = create_text_part(820 + i, 0.0f, 0.0f, 240.0f, 0.0f, 0.0f,
				(SDL_Color){ 200, 240, 255, 255 }, (SDL_Color){ 0, 0, 0, 255 }, ch);
		assert(glyph_cache[page1_parts[i]->states[0].text.lines[0].chars[0].cache_idx].page_idx == 1);
	}
	assert(g_rgba_allocs == 2);
	assert(atlas_pages[1].tex.handle != 0 && atlas_pages[1].active_refs == 16);

	// 4d. All 2 pages are full AND pinned (active_refs > 0) -> MUST fall back to standalone!
	char ch_busy[4];
	make_distinct_char(char_seq++, ch_busy);
	struct parts *p_busy = create_text_part(850, 10.0f, 10.0f, 240.0f, 0.0f, 0.0f,
			(SDL_Color){ 255, 120, 120, 255 }, (SDL_Color){ 0, 0, 0, 255 }, ch_busy);
	assert(glyph_cache[p_busy->states[0].text.lines[0].chars[0].cache_idx].page_idx == -1);
	assert(g_rgba_allocs == 3); // 2 atlas pages + 1 standalone fallback
	uint8_t *px_busy_b = render_parts_to_target(&dst, &p_busy, 1, NULL, true, true, &c_b, &q_b);
	uint8_t *px_busy_u = render_parts_to_target(&dst, &p_busy, 1, NULL, false, true, &c_u, &q_u);
	assert(c_b == 1 && !memcmp(px_busy_b, px_busy_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_busy_b);
	free(px_busy_u);
	free_text_part(p_busy);

	// 4e. Free all page0_parts -> page 0 active_refs drops to 0 while page 1 stays active (16)!
	for (int i = 0; i < 16; i++)
		free_text_part(page0_parts[i]);
	assert(atlas_pages[0].active_refs == 0);
	assert(atlas_pages[1].active_refs == 16);

	// Allocating a new 240px glyph MUST reclaim Page 0 (delete old page 0 tex + allocate fresh tex)!
	int del_before = g_rgba_deletes;
	int alloc_before = g_rgba_allocs;
	char ch_reclaim[4];
	make_distinct_char(char_seq++, ch_reclaim);
	struct parts *p_reclaimed = create_text_part(860, 20.0f, 10.0f, 240.0f, 0.0f, 0.0f,
			(SDL_Color){ 120, 255, 180, 255 }, (SDL_Color){ 0, 0, 0, 255 }, ch_reclaim);
	assert(glyph_cache[p_reclaimed->states[0].text.lines[0].chars[0].cache_idx].page_idx == 0);
	assert(g_rgba_deletes == del_before + 1); // old page 0 texture deleted
	assert(g_rgba_allocs == alloc_before + 1); // fresh page 0 texture created
	assert(atlas_pages[0].active_refs == 1);
	assert(atlas_pages[1].active_refs == 16);

	// Both reclaimed page 0 AND surviving page 1 render pixel-exact!
	struct parts *both[2] = { page1_parts[0], p_reclaimed };
	uint8_t *px_both_b = render_parts_to_target(&dst, both, 2, NULL, true, true, &c_b, &q_b);
	uint8_t *px_both_u = render_parts_to_target(&dst, both, 2, NULL, false, true, &c_u, &q_u);
	assert(c_b == 2); // page 1 then page 0
	assert(!memcmp(px_both_b, px_both_u, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_both_b);
	free(px_both_u);

	// 4f. parts_text_flush_idle_glyphs() deletes idle pages AND standalone entries, keeps active page!
	for (int i = 0; i < 16; i++)
		free_text_part(page1_parts[i]);
	assert(atlas_pages[1].active_refs == 0);
	del_before = g_rgba_deletes;
	parts_text_flush_idle_glyphs();
	assert(atlas_pages[1].tex.handle == 0); // Page 1 VRAM reclaimed!
	assert(atlas_pages[0].tex.handle != 0 && atlas_pages[0].active_refs == 1); // Page 0 still alive!
	assert(g_rgba_deletes == del_before + 2); // standalone p_busy + idle page 1!

	// 4g. parts_text_end_session() deletes remaining active page cleanly with zero leaks!
	free_text_part(p_reclaimed);
	parts_text_end_session();
	assert(g_rgba_allocs == g_rgba_deletes);
	assert(atlas_pages[0].tex.handle == 0 && atlas_pages[1].tex.handle == 0);

	parts_text_set_cache_limit(2048);
	g_ignore_tex_count = true;
	gfx_delete_texture(&dst);
	g_ignore_tex_count = false;
	printf("PASS: test_atlas_lifecycle_and_reclamation\n");
}

// 5. Test GL context reset recovery (both WITH backup and WITHOUT backup)
static void test_gl_context_reset_recovery(void)
{
	parts_text_end_session();
	g_ignore_tex_count = true;
	Texture dst = {0};
	gfx_init_texture_rgba(&dst, config.view_width, config.view_height, (SDL_Color){0, 0, 0, 0});
	g_ignore_tex_count = false;

	enum { N = 12 };
	struct parts *tp[N];
	for (int i = 0; i < N; i++) {
		char ch[4];
		make_distinct_char(i, ch);
		tp[i] = create_text_part(950 + i, 16.0f + (float)(i * 28), 32.0f, 22.0f, 2.0f, 0.5f,
				(SDL_Color){ 250, 230, 190, 255 }, (SDL_Color){ 40, 20, 70, 255 }, ch);
	}
	int c_b = 0, q_b = 0;
	uint8_t *ref_px = render_parts_to_target(&dst, tp, N, NULL, true, true, &c_b, &q_b);
	assert(c_b == 1 && q_b == N * 2);
	assert_has_visible_pixels(ref_px, dst.w, dst.h, "pre-reset text");

	// 5a. Context loss WITH backup: atlas page is remapped & preserved, renders identically in 1 call!
	gfx_prepare_context_backup();
	SDL_GLContext old1 = SDL_GL_GetCurrentContext();
	SDL_GLContext rep1 = SDL_GL_CreateContext(sdl.window);
	assert(rep1 && rep1 != old1);
	gfx_restore_window();
	SDL_GL_DeleteContext(old1);

	assert(quad_shader.program != 0);
	assert(atlas_pages[0].tex.handle != 0);
	assert(gfx_remap_texture(&dst));
	uint8_t *px_after_backup = render_parts_to_target(&dst, tp, N, NULL, true, true, &c_b, &q_b);
	assert(c_b == 1 && q_b == N * 2);
	assert(!memcmp(ref_px, px_after_backup, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_after_backup);

	// 5b. Context loss WITHOUT backup: lost atlas page purged cleanly, NO stale gfx_delete_texture,
	//     draw_clip_active reset in draw_on_gl_reset(), re-rendered parts recover and batch in 1 draw call!
	Rectangle tiny_clip = { 0, 0, 1, 1 };
	gfx_set_draw_clip(&tiny_clip);
	int rgba_del_before = g_rgba_deletes;
	SDL_GLContext old2 = SDL_GL_GetCurrentContext();
	SDL_GLContext rep2 = SDL_GL_CreateContext(sdl.window);
	assert(rep2 && rep2 != old2);
	gfx_restore_window();
	SDL_GL_DeleteContext(old2);

	assert(quad_shader.program != 0);
	assert(atlas_pages[0].tex.handle == 0);
	assert(g_rgba_deletes == rgba_del_before); // parts_text_on_gl_reset must NEVER delete stale handles!
	// Recreate offscreen dst (was not backed up) and confirm draw_clip_active was cleared on GL reset
	g_ignore_tex_count = true;
	memset(&dst, 0, sizeof(dst));
	gfx_init_texture_rgba(&dst, config.view_width, config.view_height, (SDL_Color){0, 0, 0, 0});
	Texture clip_check = {0};
	gfx_init_texture_rgba(&clip_check, 16, 16, (SDL_Color){0, 0, 0, 0});
	gfx_fill_with_alpha(&clip_check, 0, 0, 16, 16, 99, 88, 77, 255);
	uint8_t *cc_px = gfx_get_pixels(&clip_check);
	assert(cc_px[(10 * 16 + 10) * 4 + 0] == 99 && cc_px[(10 * 16 + 10) * 4 + 3] == 255);
	free(cc_px);
	gfx_delete_texture(&clip_check);
	g_ignore_tex_count = false;

	// Simulate recover_text_state() + parts_text_rerender_all() on all parts (including freeing stale refs!)
	for (int i = 0; i < N; i++) {
		struct parts_text *t = &tp[i]->states[0].text;
		struct parts_text_char *ch = &t->lines[0].chars[0];
		assert(!gfx_remap_texture(&ch->t));
		parts_text_rerender_all(tp[i], t);
	}
	assert(atlas_pages[0].tex.handle != 0);
	assert(atlas_pages[0].active_refs == N);

	uint8_t *px_after_lost = render_parts_to_target(&dst, tp, N, NULL, true, true, &c_b, &q_b);
	assert(c_b == 1 && q_b == N * 2);
	assert(!memcmp(ref_px, px_after_lost, (size_t)dst.w * (size_t)dst.h * 4));
	free(px_after_lost);

	// 5c. Out-of-order EGL context loss (stale atlas page detected during allocation before reset callback)
	atlas_pages[0].tex.ctx_gen = 999999u; // simulate stale generation
	rgba_del_before = g_rgba_deletes;
	struct parts *p_after_stale = create_text_part(999, 10.0f, 10.0f, 22.0f, 1.5f, 0.0f,
			(SDL_Color){ 255, 255, 255, 255 }, (SDL_Color){ 0, 0, 0, 255 }, "Z");
	assert(g_rgba_deletes == rgba_del_before); // stale lost page purged WITHOUT gfx_delete_texture!
	assert(atlas_pages[0].tex.handle != 0 && atlas_pages[0].active_refs == 1);
	free_text_part(p_after_stale);
	free(ref_px);

	for (int i = 0; i < N; i++)
		free_text_part(tp[i]);
	parts_text_end_session();
	g_ignore_tex_count = true;
	gfx_delete_texture(&dst);
	g_ignore_tex_count = false;
	assert(glGetError() == GL_NO_ERROR);
	printf("PASS: test_gl_context_reset_recovery\n");
}

int main(void)
{
	gfx_init();
	gfx_draw_init();
	parts_render_init();

	test_draw_clip_and_inline_shader();
	test_draw_call_and_texture_reduction();
	test_all_rendering_modes_pixel_exact();
	test_atlas_lifecycle_and_reclamation();
	test_gl_context_reset_recovery();

	assert(glGetError() == GL_NO_ERROR);
	printf("ALL_TESTS_PASSED\n");
	return 0;
}
"""


class TextAtlasBatchGlesTests(unittest.TestCase):
    def test_glyph_atlas_and_batched_quad_rendering_gles3(self):
        includes = find_gles_env()
        if not includes:
            self.skipTest("SDL2, cglm or GLES3 headers unavailable")
        lib = ROOT / "subprojects/libsys4"
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            src = directory / "text_atlas_batch.c"
            src.write_text(HARNESS, encoding="utf-8")
            exe = directory / "text_atlas_batch"
            # Compile with strict -Wall -Wextra -Werror on our modified code + GLES3 harness
            subprocess.run([
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-type-limits",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                *(f"-I{path}" for path in includes),
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'src/parts'}", f"-I{lib / 'include'}",
                str(src),
                str(ROOT / "src/video.c"),
                str(ROOT / "src/draw.c"),
                str(ROOT / "src/shader_cache.c"),
                str(lib / "src/system.c"),
                str(lib / "src/string.c"),
                str(lib / "src/file.c"),
                str(lib / "src/utfsjis.c"),
                str(lib / "src/hashtable.c"),
                str(lib / "src/mt19937int.c"),
                "-Wl,--gc-sections",
                "-Wl,--wrap=glDrawElements",
                "-Wl,--wrap=glDrawElementsInstanced",
                "-Wl,--wrap=glDeleteTextures",
                "-Wl,--wrap=gfx_init_texture_rgba",
                "-Wl,--wrap=gfx_delete_texture",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lz", "-lm",
                "-o", str(exe),
            ], check=True)
            try:
                env = os.environ.copy()
                env["SDL_VIDEODRIVER"] = "offscreen"
                env["ALICEHUB_SHADER_CACHE"] = "1"
                env["ALICEHUB_SHADER_CACHE_DIR"] = str(directory / "shader_cache")
                env.pop("LIBGL_ALWAYS_SOFTWARE", None)
                result = subprocess.run(
                    [str(exe)],
                    cwd=str(directory),
                    env=env,
                    capture_output=True,
                    text=True,
                    check=True,
                )
            except subprocess.CalledProcessError as error:
                self.fail(f"{error.stdout}\n{error.stderr}")
            self.assertIn("PASS: test_draw_clip_and_inline_shader", result.stdout)
            self.assertIn(
                "metrics_80_outlined: atlas_textures=1 standalone_textures=160 "
                "batched_calls=1 unbatched_calls=160 quads=160 max_diff=0",
                result.stdout,
            )
            self.assertIn("metrics_600_quads: batched_calls=2 unbatched_calls=600 quads=600", result.stdout)
            self.assertIn("PASS: test_all_rendering_modes_pixel_exact", result.stdout)
            self.assertIn("PASS: test_atlas_lifecycle_and_reclamation", result.stdout)
            self.assertIn("PASS: test_gl_context_reset_recovery", result.stdout)
            self.assertIn("ALL_TESTS_PASSED", result.stdout)


if __name__ == "__main__":
    unittest.main()
