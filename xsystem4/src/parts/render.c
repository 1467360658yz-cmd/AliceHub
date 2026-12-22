/* Copyright (C) 2019 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#include <limits.h>
#include <math.h>
#include <assert.h>
#include <stddef.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "system4/flat.h"

#include "gfx/gfx.h"
#include "gfx/private.h"
#include "sact.h"
#include "scene.h"
#include "sprite.h"
#include "reign.h"
#include "xsystem4.h"

#include "parts.h"
#include "parts_internal.h"

static struct {
	struct shader shader;
	GLint uv_rect;
	GLint blend_rate;
	GLint add_color;
	GLint multiply_color;
	GLint draw_filter;
	GLint use_clipper;
	GLint clipper_tex;
	GLint inv_clipper_transform;
	bool supports_instances;
} parts_shader;

#define PARTS_QUAD_BATCH_CAP 512
#define PARTS_QUAD_VBO_RING_SIZE 6

struct parts_quad_vertex {
	float pos[2];
	float uv[2];
	float alpha;
	float add[3];
	float mul[3];
};
_Static_assert(sizeof(struct parts_quad_vertex) == 44, "parts_quad_vertex must be 44 bytes");

static const char quad_vs_src[] =
	"uniform mat4 view_transform;\n"
	"uniform mat4 inv_clipper_transform;\n"
	"in vec2 a_pos;\n"
	"in vec2 a_uv;\n"
	"in float a_alpha;\n"
	"in vec3 a_add;\n"
	"in vec3 a_mul;\n"
	"out vec2 tex_coord;\n"
	"out vec2 clip_coord;\n"
	"flat out float v_alpha;\n"
	"flat out vec3 v_add;\n"
	"flat out vec3 v_mul;\n"
	"void main() {\n"
	"\tvec4 world_pos = vec4(a_pos, 0.0, 1.0);\n"
	"\tgl_Position = view_transform * world_pos;\n"
	"\ttex_coord = a_uv;\n"
	"\tv_alpha = a_alpha;\n"
	"\tv_add = a_add;\n"
	"\tv_mul = a_mul;\n"
	"\tclip_coord = (inv_clipper_transform * world_pos).xy;\n"
	"}\n";

static const char quad_fs_src[] =
	"uniform sampler2D tex;\n"
	"uniform int draw_filter;\n"
	"uniform int use_clipper;\n"
	"uniform sampler2D clipper_tex;\n"
	"in vec2 tex_coord;\n"
	"in vec2 clip_coord;\n"
	"flat in float v_alpha;\n"
	"flat in vec3 v_add;\n"
	"flat in vec3 v_mul;\n"
	"out vec4 frag_color;\n"
	"const int DRAW_FILTER_MULTIPLY = 2;\n"
	"const int DRAW_FILTER_SCREEN = 3;\n"
	"void main() {\n"
	"\tfloat clip_alpha = 1.0;\n"
	"\tif (use_clipper != 0) {\n"
	"\t\tif (clip_coord.x < 0.0 || clip_coord.y < 0.0 || clip_coord.x >= 1.0 || clip_coord.y >= 1.0)\n"
	"\t\t\tdiscard;\n"
	"\t\tclip_alpha = texture(clipper_tex, clip_coord).a;\n"
	"\t}\n"
	"\tvec4 tex_color = texture(tex, tex_coord);\n"
	"\tvec3 mod_color = clamp(tex_color.rgb * v_mul + v_add, 0.0, 1.0);\n"
	"\tfloat alpha = tex_color.a * v_alpha * clip_alpha;\n"
	"\tif (draw_filter == DRAW_FILTER_MULTIPLY) {\n"
	"\t\tfrag_color = vec4(mix(vec3(1.0), mod_color, alpha), 1.0);\n"
	"\t} else if (draw_filter == DRAW_FILTER_SCREEN) {\n"
	"\t\tfrag_color = vec4(mod_color * alpha, 1.0);\n"
	"\t} else {\n"
	"\t\tfrag_color = vec4(mod_color, alpha);\n"
	"\t}\n"
	"}\n";

static struct {
	GLuint program;
	GLuint vao;
	GLuint vbo;
	GLuint vaos[PARTS_QUAD_VBO_RING_SIZE];
	GLuint vbos[PARTS_QUAD_VBO_RING_SIZE];
	int vbo_ring_idx;
	GLuint ebo;
	GLint view_transform;
	GLint inv_clipper_transform;
	GLint tex;
	GLint draw_filter;
	GLint use_clipper;
	GLint clipper_tex;
} quad_shader;

static struct {
	int count;
	GLuint tex;
	int draw_filter;
	bool want_blend;
	bool has_clipper;
	GLuint clip_tex;
	int clip_no;
	uint64_t clip_gen;
	struct parts_context *clip_ctx;
	mat4 clip_inv;
	struct parts_quad_vertex verts[PARTS_QUAD_BATCH_CAP * 4];
} quad_batch;

uint64_t parts_render_gen = 1;
float parts_message_window_mul_color_rate = 1.0f;
float parts_message_window_alpha_rate = 1.0f;

static bool parts_has_message_window_effect_link(struct parts *parts)
{
	for (struct parts *a = parts; a; a = a->parent) {
		if (a->message_window_effect_link)
			return true;
	}
	return false;
}

static uint8_t scale_u8_rate(uint8_t value, float rate)
{
	long scaled = lroundf((float)value * rate);
	if (scaled < 0)
		return 0;
	if (scaled > 255)
		return 255;
	return (uint8_t)scaled;
}

static void apply_message_window_effect(struct parts_params *params)
{
	params->alpha = scale_u8_rate(params->alpha, parts_message_window_alpha_rate);
	params->multiply_color.r = scale_u8_rate(params->multiply_color.r, parts_message_window_mul_color_rate);
	params->multiply_color.g = scale_u8_rate(params->multiply_color.g, parts_message_window_mul_color_rate);
	params->multiply_color.b = scale_u8_rate(params->multiply_color.b, parts_message_window_mul_color_rate);
}

static bool parts_pass_active = false;
static bool pass_using_quad_shader = false;
static bool quad_shader_view_dirty = true;
static GLuint pass_tex0 = 0;
static GLuint pass_tex1 = 0;
static int pass_blend_filter = -1;
static int pass_draw_filter = -1;
static int pass_use_clipper = -1;
static bool pass_blend_enabled = true;
static bool pass_flash_blend = false;
static bool in_flat_render = false;
static int pass_clip_no = 0;
static uint64_t pass_clip_gen = 0;
static struct parts_context *pass_clip_ctx = NULL;
static int quad_shader_draw_filter = -1;
static int quad_shader_use_clipper = -1;
static int quad_shader_clip_no = 0;
static uint64_t quad_shader_clip_gen = 0;
static struct parts_context *quad_shader_clip_ctx = NULL;

// FLAT timelines and emitters produce runs of quads from one atlas. Keep their
// traversal order, including overlapping transparent particles. A run never
// crosses a FLAT, a pass boundary or a change to shared GL state.
#define FLAT_BATCH_CAPACITY 24
static struct {
	bool active;
	int count;
	mat4 world[FLAT_BATCH_CAPACITY];
	vec4 uv[FLAT_BATCH_CAPACITY];
	float alpha[FLAT_BATCH_CAPACITY];
	float add[FLAT_BATCH_CAPACITY][3];
	float multiply[FLAT_BATCH_CAPACITY][3];
} flat_batch;

static void flush_flat_batch(void)
{
	int n = flat_batch.count;
	if (!n)
		return;
	glUniformMatrix4fv(parts_shader.shader.world_transform, n, GL_FALSE, flat_batch.world[0][0]);
	glUniform4fv(parts_shader.uv_rect, n, flat_batch.uv[0]);
	glUniform1fv(parts_shader.blend_rate, n, flat_batch.alpha);
	glUniform3fv(parts_shader.add_color, n, flat_batch.add[0]);
	glUniform3fv(parts_shader.multiply_color, n, flat_batch.multiply[0]);
	if (n == 1)
		glDrawElements(GL_TRIANGLE_FAN, 4, GL_UNSIGNED_INT, NULL);
	else
		glDrawElementsInstanced(GL_TRIANGLE_FAN, 4, GL_UNSIGNED_INT, NULL, n);
	flat_batch.count = 0;
}

static void apply_draw_filter_blend_func(int draw_filter)
{
	switch (draw_filter) {
	case PARTS_DRAW_FILTER_ADDITIVE:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		break;
	case PARTS_DRAW_FILTER_MULTIPLY:
		glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
		break;
	case PARTS_DRAW_FILTER_SCREEN:
		glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
		break;
	default:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
		break;
	}
}

static void restore_parts_shader_state(void)
{
	if (!pass_using_quad_shader)
		return;
	glUseProgram(parts_shader.shader.program);
	glBindVertexArray(sdl.gl.vao);
	glBindBuffer(GL_ARRAY_BUFFER, sdl.gl.vbo);
	GLint pos = parts_shader.shader.vertex_pos;
	GLint uv = parts_shader.shader.vertex_uv;
	if (pos >= 0) {
		glEnableVertexAttribArray(pos);
		glVertexAttribPointer(pos, 4, GL_FLOAT, GL_FALSE, sizeof(struct gfx_vertex), NULL);
	}
	if (uv >= 0) {
		glEnableVertexAttribArray(uv);
		glVertexAttribPointer(uv, 2, GL_FLOAT, GL_FALSE, sizeof(struct gfx_vertex), (void*)offsetof(struct gfx_vertex, u));
	}
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sdl.gl.rect_ibo);
	pass_using_quad_shader = false;
}

static void flush_quad_batch(void)
{
	int n = quad_batch.count;
	if (!n)
		return;
	quad_batch.count = 0;
	if (!quad_shader.program)
		return;

	int slot = quad_shader.vbo_ring_idx;
	quad_shader.vbo_ring_idx = (slot + 1) % PARTS_QUAD_VBO_RING_SIZE;
	GLuint slot_vao = quad_shader.vaos[slot];
	GLuint slot_vbo = quad_shader.vbos[slot];
	quad_shader.vao = slot_vao;
	quad_shader.vbo = slot_vbo;

	if (!pass_using_quad_shader) {
		glUseProgram(quad_shader.program);
		pass_using_quad_shader = true;
		if (quad_shader_view_dirty) {
			mat4 wv_transform = WV_TRANSFORM(config.view_width, config.view_height);
			glUniformMatrix4fv(quad_shader.view_transform, 1, GL_FALSE, wv_transform[0]);
			glUniform1i(quad_shader.tex, 0);
			glUniform1i(quad_shader.clipper_tex, 1);
			quad_shader_view_dirty = false;
		}
	}
	glBindVertexArray(slot_vao);

	if (quad_batch.want_blend != pass_blend_enabled) {
		if (quad_batch.want_blend)
			glEnable(GL_BLEND);
		else
			glDisable(GL_BLEND);
		pass_blend_enabled = quad_batch.want_blend;
	}

	if (quad_batch.draw_filter != pass_blend_filter) {
		apply_draw_filter_blend_func(quad_batch.draw_filter);
		pass_blend_filter = quad_batch.draw_filter;
	}
	if (quad_batch.draw_filter != quad_shader_draw_filter) {
		glUniform1i(quad_shader.draw_filter, quad_batch.draw_filter);
		quad_shader_draw_filter = quad_batch.draw_filter;
	}

	if (pass_tex0 != quad_batch.tex) {
		glBindTexture(GL_TEXTURE_2D, quad_batch.tex);
		pass_tex0 = quad_batch.tex;
	}

	if (quad_batch.has_clipper) {
		if (pass_tex1 != quad_batch.clip_tex) {
			glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, quad_batch.clip_tex);
			glActiveTexture(GL_TEXTURE0);
			pass_tex1 = quad_batch.clip_tex;
		}
		if (quad_shader_use_clipper != 1) {
			glUniform1i(quad_shader.use_clipper, 1);
			quad_shader_use_clipper = 1;
		}
		if (quad_shader_clip_no != quad_batch.clip_no ||
				quad_shader_clip_gen != quad_batch.clip_gen ||
				quad_shader_clip_ctx != quad_batch.clip_ctx) {
			glUniformMatrix4fv(quad_shader.inv_clipper_transform, 1, GL_FALSE, quad_batch.clip_inv[0]);
			quad_shader_clip_no = quad_batch.clip_no;
			quad_shader_clip_gen = quad_batch.clip_gen;
			quad_shader_clip_ctx = quad_batch.clip_ctx;
		}
	} else if (quad_shader_use_clipper != 0) {
		glUniform1i(quad_shader.use_clipper, 0);
		quad_shader_use_clipper = 0;
	}

	glBindBuffer(GL_ARRAY_BUFFER, slot_vbo);
	glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)((size_t)n * 4 * sizeof(struct parts_quad_vertex)),
			quad_batch.verts);
	glDrawElements(GL_TRIANGLES, n * 6, GL_UNSIGNED_SHORT, NULL);
}

void parts_render_pass_begin(void)
{
	mat4 wv_transform = WV_TRANSFORM(config.view_width, config.view_height);
	glUseProgram(parts_shader.shader.program);
	glUniformMatrix4fv(parts_shader.shader.view_transform, 1, GL_FALSE, wv_transform[0]);
	glUniform1i(parts_shader.shader.texture, 0);
	glUniform1i(parts_shader.clipper_tex, 1);

	glEnable(GL_BLEND);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);

	glBindVertexArray(sdl.gl.vao);
	glBindBuffer(GL_ARRAY_BUFFER, sdl.gl.vbo);
	GLint pos = parts_shader.shader.vertex_pos;
	GLint uv = parts_shader.shader.vertex_uv;
	if (pos >= 0) {
		glEnableVertexAttribArray(pos);
		glVertexAttribPointer(pos, 4, GL_FLOAT, GL_FALSE, sizeof(struct gfx_vertex), NULL);
	}
	if (uv >= 0) {
		glEnableVertexAttribArray(uv);
		glVertexAttribPointer(uv, 2, GL_FLOAT, GL_FALSE, sizeof(struct gfx_vertex), (void*)offsetof(struct gfx_vertex, u));
	}
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sdl.gl.rect_ibo);

	glActiveTexture(GL_TEXTURE0);

	pass_tex0 = 0;
	pass_tex1 = 0;
	pass_blend_enabled = true;
	pass_blend_filter = PARTS_DRAW_FILTER_NORMAL;
	pass_draw_filter = PARTS_DRAW_FILTER_NORMAL;
	glUniform1i(parts_shader.draw_filter, PARTS_DRAW_FILTER_NORMAL);
	pass_use_clipper = 0;
	glUniform1i(parts_shader.use_clipper, 0);
	pass_clip_no = 0;
	pass_clip_gen = 0;
	pass_clip_ctx = NULL;
	pass_using_quad_shader = false;
	quad_shader_view_dirty = true;
	quad_shader_draw_filter = -1;
	quad_shader_use_clipper = -1;
	quad_shader_clip_no = 0;
	quad_shader_clip_gen = 0;
	quad_shader_clip_ctx = NULL;
	quad_batch.count = 0;
	parts_pass_active = true;
}

void parts_render_pass_end(void)
{
	if (!parts_pass_active)
		return;
	flush_flat_batch();
	flush_quad_batch();
	parts_pass_active = false;
	if (!pass_blend_enabled) {
		glEnable(GL_BLEND);
		pass_blend_enabled = true;
	}
	if (pass_blend_filter != PARTS_DRAW_FILTER_NORMAL) {
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
		pass_blend_filter = PARTS_DRAW_FILTER_NORMAL;
	}
	if (pass_tex1 != 0) {
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, 0);
		pass_tex1 = 0;
	}
	glActiveTexture(GL_TEXTURE0);
	if (pass_using_quad_shader) {
		glBindVertexArray(sdl.gl.vao);
		pass_using_quad_shader = false;
	}
	if (parts_shader.shader.vertex_pos >= 0)
		glDisableVertexAttribArray(parts_shader.shader.vertex_pos);
	if (parts_shader.shader.vertex_uv >= 0)
		glDisableVertexAttribArray(parts_shader.shader.vertex_uv);
	glBindVertexArray(0);
	glUseProgram(0);
}

bool parts_render_pass_suspend(void)
{
	if (!parts_pass_active)
		return false;
	parts_render_pass_end();
	return true;
}

void parts_render_pass_resume(bool was_active)
{
	if (was_active)
		parts_render_pass_begin();
}

static void quad_screen_aabb(mat4 m, float *min_x, float *max_x, float *min_y, float *max_y)
{
	float x0 = m[3][0], y0 = m[3][1];
	float dx0 = m[0][0], dy0 = m[0][1];
	float dx1 = m[1][0], dy1 = m[1][1];
	*min_x = x0 + (dx0 < 0.0f ? dx0 : 0.0f) + (dx1 < 0.0f ? dx1 : 0.0f);
	*max_x = x0 + (dx0 > 0.0f ? dx0 : 0.0f) + (dx1 > 0.0f ? dx1 : 0.0f);
	*min_y = y0 + (dy0 < 0.0f ? dy0 : 0.0f) + (dy1 < 0.0f ? dy1 : 0.0f);
	*max_y = y0 + (dy0 > 0.0f ? dy0 : 0.0f) + (dy1 > 0.0f ? dy1 : 0.0f);
}

static bool crop_quad_transform(mat4 mw_transform, int tex_w, int tex_h, const Rectangle *rect,
		mat4 out_mw, vec4 out_uv)
{
	if (tex_w <= 0 || tex_h <= 0)
		return false;
	if (!rect || (rect->x <= 0 && rect->y <= 0 &&
			rect->x + rect->w >= tex_w && rect->y + rect->h >= tex_h)) {
		if (rect && (rect->w <= 0 || rect->h <= 0))
			return false;
		glm_mat4_copy(mw_transform, out_mw);
		out_uv[0] = 0.0f;
		out_uv[1] = 0.0f;
		out_uv[2] = 1.0f;
		out_uv[3] = 1.0f;
		return true;
	}
	int rx0 = max(0, rect->x);
	int ry0 = max(0, rect->y);
	int rx1 = min(tex_w, rect->x + rect->w);
	int ry1 = min(tex_h, rect->y + rect->h);
	if (rx1 <= rx0 || ry1 <= ry0)
		return false;

	float u0 = (float)rx0 / (float)tex_w;
	float v0 = (float)ry0 / (float)tex_h;
	float du = (float)(rx1 - rx0) / (float)tex_w;
	float dv = (float)(ry1 - ry0) / (float)tex_h;
	out_uv[0] = u0;
	out_uv[1] = v0;
	out_uv[2] = du;
	out_uv[3] = dv;

	for (int r = 0; r < 4; r++) {
		float m0 = mw_transform[0][r];
		float m1 = mw_transform[1][r];
		out_mw[0][r] = du * m0;
		out_mw[1][r] = dv * m1;
		out_mw[2][r] = mw_transform[2][r];
		out_mw[3][r] = mw_transform[3][r] + u0 * m0 + v0 * m1;
	}
	return true;
}

static void apply_sprite_deform_uv(int sprite_deform, vec4 uv_rect)
{
	switch (sprite_deform) {
	// Flip horizontally (mirrors the full texture, matching PartsEngine's CopyReverseLR semantics)
	case 1:
		uv_rect[0] = 1.0f - uv_rect[0];
		uv_rect[2] = -uv_rect[2];
		break;
	// Flip vertically (mirrors the full texture, matching PartsEngine's CopyReverseUD semantics)
	case 2:
		uv_rect[1] = 1.0f - uv_rect[1];
		uv_rect[3] = -uv_rect[3];
		break;
	case 0:
		break;
	default:
		WARNING("Invalid sprite_deform: %d", sprite_deform);
		break;
	}
}

static bool get_alpha_clipper_info(int alpha_clipper, GLuint *tex_out, vec4 **inv_out,
		float *min_x, float *max_x, float *min_y, float *max_y)
{
	if (alpha_clipper <= 0)
		return false;
	struct parts *clipper = parts_try_get(alpha_clipper);
	if (!clipper)
		return false;

	static uint64_t cached_clip_gen = 0;
	static int cached_clip_no = 0;
	static struct parts_context *cached_clip_ctx = NULL;
	static mat4 cached_clip_inv;
	static GLuint cached_clip_tex = 0;
	static float clip_min_x, clip_max_x, clip_min_y, clip_max_y;

	struct parts_state *c_state = &clipper->states[clipper->state];
	bool needs_cproc_build = (c_state->type == PARTS_CONSTRUCTION_PROCESS &&
			c_state->cproc.needs_build && !clipper->textures_suspended);
	if (cached_clip_gen != parts_render_gen || cached_clip_no != alpha_clipper ||
			cached_clip_ctx != parts_current || needs_cproc_build) {
		if (needs_cproc_build) {
			flush_flat_batch();
			flush_quad_batch();
			parts_build_construction_process(clipper, &c_state->cproc);
		}
		struct parts_common *c_common = &c_state->common;
		mat4 clip_mw;
		parts_world_matrix(clipper, clip_mw);
		glm_translate(clip_mw, (vec3){ c_common->origin_offset.x, c_common->origin_offset.y, 0 });
		glm_scale(clip_mw, (vec3){ c_common->w, c_common->h, 1.0 });
		glm_mat4_inv(clip_mw, cached_clip_inv);
		quad_screen_aabb(clip_mw, &clip_min_x, &clip_max_x, &clip_min_y, &clip_max_y);
		gfx_remap_texture(&c_common->texture);
		cached_clip_tex = c_common->texture.handle;
		cached_clip_gen = parts_render_gen;
		cached_clip_no = alpha_clipper;
		cached_clip_ctx = parts_current;
	}

	if (tex_out) *tex_out = cached_clip_tex;
	if (inv_out) *inv_out = cached_clip_inv;
	*min_x = clip_min_x;
	*max_x = clip_max_x;
	*min_y = clip_min_y;
	*max_y = clip_max_y;
	return true;
}

static void parts_render_texture_deform(struct texture *texture, mat4 mw_transform, Rectangle *rect, int sprite_deform, float blend_rate, vec3 add_color, vec3 multiply_color, int draw_filter, int alpha_clipper)
{
	if (!texture || !gfx_remap_texture(texture) || !texture->handle || blend_rate <= 0.0f)
		return;

	mat4 sub_mw;
	vec4 uv_rect;
	if (!crop_quad_transform(mw_transform, texture->w, texture->h, rect, sub_mw, uv_rect))
		return;
	apply_sprite_deform_uv(sprite_deform, uv_rect);

	float q_min_x, q_max_x, q_min_y, q_max_y;
	quad_screen_aabb(sub_mw, &q_min_x, &q_max_x, &q_min_y, &q_max_y);
	if (q_max_x <= 0.0f || q_min_x >= (float)config.view_width ||
			q_max_y <= 0.0f || q_min_y >= (float)config.view_height)
		return;

	GLuint clip_tex = 0;
	vec4 *clip_inv = NULL;
	float clip_min_x, clip_max_x, clip_min_y, clip_max_y;
	bool has_clipper = get_alpha_clipper_info(alpha_clipper, &clip_tex, &clip_inv,
			&clip_min_x, &clip_max_x, &clip_min_y, &clip_max_y);
	if (has_clipper) {
		if (q_max_x <= clip_min_x || q_min_x >= clip_max_x ||
				q_max_y <= clip_min_y || q_min_y >= clip_max_y)
			return;
	}

	bool can_quad_batch = (sprite_deform == 0
			&& !flat_batch.active
			&& !in_flat_render
			&& !pass_flash_blend
			&& quad_shader.program != 0
			&& fabsf(sub_mw[0][2]) < 1e-6f
			&& fabsf(sub_mw[1][2]) < 1e-6f
			&& fabsf(sub_mw[3][2]) < 1e-6f
			&& fabsf(sub_mw[0][3]) < 1e-6f
			&& fabsf(sub_mw[1][3]) < 1e-6f
			&& fabsf(sub_mw[3][3] - 1.0f) < 1e-6f);
	if (can_quad_batch) {
		bool auto_pass = !parts_pass_active;
		if (auto_pass)
			parts_render_pass_begin();
		bool want_blend = !(texture->opaque && blend_rate >= 1.0f &&
				draw_filter == PARTS_DRAW_FILTER_NORMAL && !has_clipper);
		if (quad_batch.count > 0 && (
				quad_batch.tex != texture->handle ||
				quad_batch.draw_filter != draw_filter ||
				quad_batch.want_blend != want_blend ||
				quad_batch.has_clipper != has_clipper ||
				(has_clipper && (quad_batch.clip_tex != clip_tex ||
					quad_batch.clip_no != alpha_clipper ||
					quad_batch.clip_gen != parts_render_gen ||
					quad_batch.clip_ctx != parts_current)))) {
			flush_quad_batch();
		}
		if (quad_batch.count == 0) {
			quad_batch.tex = texture->handle;
			quad_batch.draw_filter = draw_filter;
			quad_batch.want_blend = want_blend;
			quad_batch.has_clipper = has_clipper;
			if (has_clipper) {
				quad_batch.clip_tex = clip_tex;
				quad_batch.clip_no = alpha_clipper;
				quad_batch.clip_gen = parts_render_gen;
				quad_batch.clip_ctx = parts_current;
				memcpy(quad_batch.clip_inv, clip_inv, sizeof(mat4));
			}
		}
		float b00 = sub_mw[0][0], b01 = sub_mw[0][1];
		float b10 = sub_mw[1][0], b11 = sub_mw[1][1];
		float b30 = sub_mw[3][0], b31 = sub_mw[3][1];
		float u0 = uv_rect[0], v0 = uv_rect[1];
		float u1 = u0 + uv_rect[2], v1 = v0 + uv_rect[3];
		struct parts_quad_vertex *v = &quad_batch.verts[quad_batch.count * 4];
		v[0] = (struct parts_quad_vertex){
			{ b30, b31 }, { u0, v0 }, blend_rate,
			{ add_color[0], add_color[1], add_color[2] },
			{ multiply_color[0], multiply_color[1], multiply_color[2] }
		};
		v[1] = (struct parts_quad_vertex){
			{ b00 + b30, b01 + b31 }, { u1, v0 }, blend_rate,
			{ add_color[0], add_color[1], add_color[2] },
			{ multiply_color[0], multiply_color[1], multiply_color[2] }
		};
		v[2] = (struct parts_quad_vertex){
			{ b10 + b30, b11 + b31 }, { u0, v1 }, blend_rate,
			{ add_color[0], add_color[1], add_color[2] },
			{ multiply_color[0], multiply_color[1], multiply_color[2] }
		};
		v[3] = (struct parts_quad_vertex){
			{ b00 + b10 + b30, b01 + b11 + b31 }, { u1, v1 }, blend_rate,
			{ add_color[0], add_color[1], add_color[2] },
			{ multiply_color[0], multiply_color[1], multiply_color[2] }
		};
		quad_batch.count++;
		if (quad_batch.count == PARTS_QUAD_BATCH_CAP)
			flush_quad_batch();
		if (auto_pass)
			parts_render_pass_end();
		return;
	}

	bool auto_pass = !parts_pass_active;
	if (auto_pass)
		parts_render_pass_begin();

	flush_quad_batch();
	restore_parts_shader_state();

	sub_mw[0][2] = 0.0f;
	sub_mw[1][2] = 0.0f;
	sub_mw[2][2] = 0.0f;
	sub_mw[3][2] = 0.0f;

	bool want_blend = pass_flash_blend || !(texture->opaque && blend_rate >= 1.0f &&
			draw_filter == PARTS_DRAW_FILTER_NORMAL && !has_clipper);
	bool clip_changed = has_clipper && (pass_clip_no != alpha_clipper ||
			pass_clip_gen != parts_render_gen || pass_clip_ctx != parts_current);
	if (flat_batch.count && (pass_tex0 != texture->handle || draw_filter != pass_draw_filter ||
			draw_filter != pass_blend_filter || want_blend != pass_blend_enabled ||
			has_clipper != pass_use_clipper ||
			(has_clipper && pass_tex1 != clip_tex) || clip_changed))
		flush_flat_batch();

	if (want_blend != pass_blend_enabled) {
		if (want_blend)
			glEnable(GL_BLEND);
		else
			glDisable(GL_BLEND);
		pass_blend_enabled = want_blend;
	}

	if (draw_filter != pass_blend_filter) {
		apply_draw_filter_blend_func(draw_filter);
		pass_blend_filter = draw_filter;
	}
	if (draw_filter != pass_draw_filter) {
		glUniform1i(parts_shader.draw_filter, draw_filter);
		pass_draw_filter = draw_filter;
	}

	if (pass_tex0 != texture->handle) {
		glBindTexture(GL_TEXTURE_2D, texture->handle);
		pass_tex0 = texture->handle;
	}

	if (has_clipper) {
		if (pass_tex1 != clip_tex) {
			glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, clip_tex);
			glActiveTexture(GL_TEXTURE0);
			pass_tex1 = clip_tex;
		}
		if (pass_use_clipper != 1) {
			glUniform1i(parts_shader.use_clipper, 1);
			pass_use_clipper = 1;
		}
		if (clip_changed) {
			glUniformMatrix4fv(parts_shader.inv_clipper_transform, 1, GL_FALSE, clip_inv[0]);
			pass_clip_no = alpha_clipper;
			pass_clip_gen = parts_render_gen;
			pass_clip_ctx = parts_current;
		}
	} else if (pass_use_clipper != 0) {
		glUniform1i(parts_shader.use_clipper, 0);
		pass_use_clipper = 0;
	}

	if (flat_batch.active) {
		int i = flat_batch.count++;
		glm_mat4_copy(sub_mw, flat_batch.world[i]);
		glm_vec4_copy(uv_rect, flat_batch.uv[i]);
		flat_batch.alpha[i] = blend_rate;
		glm_vec3_copy(add_color, flat_batch.add[i]);
		glm_vec3_copy(multiply_color, flat_batch.multiply[i]);
		if (flat_batch.count == FLAT_BATCH_CAPACITY)
			flush_flat_batch();
	} else {
		glUniformMatrix4fv(parts_shader.shader.world_transform, 1, GL_FALSE, sub_mw[0]);
		glUniform4fv(parts_shader.uv_rect, 1, uv_rect);
		glUniform1f(parts_shader.blend_rate, blend_rate);
		glUniform3fv(parts_shader.add_color, 1, add_color);
		glUniform3fv(parts_shader.multiply_color, 1, multiply_color);
		glDrawElements(GL_TRIANGLE_FAN, 4, GL_UNSIGNED_INT, NULL);
	}

	if (auto_pass)
		parts_render_pass_end();
}

static void parts_render_texture(struct texture *texture, mat4 mw_transform, Rectangle *rect, float blend_rate, vec3 add_color, vec3 multiply_color, int draw_filter, int alpha_clipper)
{
	parts_render_texture_deform(texture, mw_transform, rect, 0, blend_rate, add_color, multiply_color, draw_filter, alpha_clipper);
}

static void parts_get_effective_add_color(struct parts *parts, vec3 out)
{
	float r = 0.0f, g = 0.0f, b = 0.0f;
	for (struct parts *p = parts; p; p = p->parent) {
		float sign = p->sub_color_mode ? -1.0f : 1.0f;
		r += sign * (p->local.add_color.r / 255.0f);
		g += sign * (p->local.add_color.g / 255.0f);
		b += sign * (p->local.add_color.b / 255.0f);
	}
	out[0] = min(1.0f, max(-1.0f, r));
	out[1] = min(1.0f, max(-1.0f, g));
	out[2] = min(1.0f, max(-1.0f, b));
}

static uint64_t font_scale_layout_gen = 0;
static struct parts_context *font_scale_layout_ctx = NULL;
static int font_scale_layout_pct = 100;
static int font_scale_layout_letter_spacing = 100;
static int font_scale_layout_line_spacing = 100;
static int font_scale_layout_overflow_guard = 1;
static struct parts_mixed_display_ops s_mixed_display_ops = {0};
static uint64_t mixed_display_layout_gen = 0;
static struct parts_context *mixed_display_layout_ctx = NULL;

void parts_register_mixed_display_ops(const struct parts_mixed_display_ops *ops)
{
	if (ops)
		s_mixed_display_ops = *ops;
	else
		memset(&s_mixed_display_ops, 0, sizeof(s_mixed_display_ops));
	mixed_display_layout_gen = 0;
	mixed_display_layout_ctx = NULL;
}

struct fs_text_item {
	struct parts *p;
	struct parts_text *t;
	SDL_FPoint pos;
	float sx, sy;
	float orig_x0, orig_y0, orig_x1, orig_y1;
	float eff_x0, eff_y0, eff_x1, eff_y1;
	float orig_w, orig_h;
	float eff_w, eff_h;
	bool is_char_part;
	bool in_run;
};

struct fs_text_run {
	int start;
	int count;
	float orig_x0, orig_y0, orig_x1, orig_y1;
	float orig_h, eff_h;
};

static struct fs_text_item *fs_scratch_items = NULL;
static int fs_scratch_items_cap = 0;
static struct fs_text_run *fs_scratch_runs = NULL;
static int fs_scratch_runs_cap = 0;
static float *fs_scratch_out_x = NULL;
static float *fs_scratch_out_y = NULL;
static int fs_scratch_out_cap = 0;

static Point fs_origin_offset(int mode, int w, int h)
{
	switch (mode) {
	case 0:
	case 1:  return (Point){    0,    0 };
	case 2:  return (Point){ -w/2,    0 };
	case 3:  return (Point){   -w,    0 };
	case 4:  return (Point){    0, -h/2 };
	case 5:  return (Point){ -w/2, -h/2 };
	case 6:  return (Point){   -w, -h/2 };
	case 7:  return (Point){    0,   -h };
	case 8:  return (Point){ -w/2,   -h };
	case 9:  return (Point){   -w,   -h };
	default: return (Point){ mode, (3*h)/4 };
	}
}

static bool fs_is_dash_glyph(const char *ch)
{
	const unsigned char *u = (const unsigned char *)ch;
	if (!u[0])
		return false;
	if (u[0] == '-' && u[1] == '\0')
		return true;
	// SJIS '―' (81 5C), GBK '—' (A1 AA) / '―' (A8 44)
	if ((u[0] == 0x81 && u[1] == 0x5c && u[2] == '\0') ||
			(u[0] == 0xa1 && u[1] == 0xaa && u[2] == '\0') ||
			(u[0] == 0xa8 && u[1] == 0x44 && u[2] == '\0'))
		return true;
	// UTF-8 '—' (E2 80 94) / '―' (E2 80 95)
	if (u[0] == 0xe2 && u[1] == 0x80 && (u[2] == 0x94 || u[2] == 0x95) && u[3] == '\0')
		return true;
	return false;
}

static bool fs_is_char_run_part(const struct parts *p, const struct parts_text *t)
{
	if (p->clickable || (p->origin_mode != 0 && p->origin_mode != 1))
		return false;
	if (t->nr_lines != 1 || !t->lines || t->lines[0].nr_chars <= 0)
		return false;
	if (t->lines[0].nr_chars == 1)
		return true;
	// Evenicle/Rance03/Rance09 merge consecutive '―' dashes into one CMessageDrawParts.
	for (int i = 0; i < t->lines[0].nr_chars; i++) {
		if (!fs_is_dash_glyph(t->lines[0].chars[i].ch))
			return false;
	}
	return true;
}

static bool fs_is_closing_punct(const struct parts_text *t)
{
	if (!t || t->nr_lines != 1 || !t->lines || t->lines[0].nr_chars != 1)
		return false;
	const unsigned char *u = (const unsigned char *)t->lines[0].chars[0].ch;
	if (!u[0])
		return false;
	if (u[1] == '\0') {
		return u[0] == '.' || u[0] == ',' || u[0] == '!' || u[0] == '?' ||
			u[0] == ':' || u[0] == ';' || u[0] == ')' || u[0] == ']';
	}
	if (u[2] == '\0') {
		if (u[0] == 0x81) {
			return u[1] == 0x41 || u[1] == 0x42 || u[1] == 0x43 || u[1] == 0x44 ||
				u[1] == 0x48 || u[1] == 0x49 || u[1] == 0x5b || u[1] == 0x6a ||
				u[1] == 0x72 || u[1] == 0x74 || u[1] == 0x76 || u[1] == 0x78 ||
				u[1] == 0x7a;
		}
		if (u[0] == 0xa1) {
			return u[1] == 0xa2 || u[1] == 0xa3 || u[1] == 0xaf || u[1] == 0xb1 ||
				u[1] == 0xb7 || u[1] == 0xb9 || u[1] == 0xbb || u[1] == 0xbf;
		}
		if (u[0] == 0xa3) {
			return u[1] == 0xa1 || u[1] == 0xa9 || u[1] == 0xac || u[1] == 0xba ||
				u[1] == 0xbb || u[1] == 0xbf;
		}
		return false;
	}
	if (u[3] == '\0') {
		if (u[0] == 0xe3 && u[1] == 0x80) {
			return u[2] == 0x81 || u[2] == 0x82 || u[2] == 0x8b ||
				u[2] == 0x8d || u[2] == 0x8f || u[2] == 0x91;
		}
		if (u[0] == 0xef && u[1] == 0xbc) {
			return u[2] == 0x81 || u[2] == 0x89 || u[2] == 0x8c ||
				u[2] == 0x9a || u[2] == 0x9b || u[2] == 0x9f;
		}
		if (u[0] == 0xe2 && u[1] == 0x80)
			return u[2] == 0x99 || u[2] == 0x9d;
	}
	return false;
}

static int fs_cmp_layer_key(const struct fs_text_item *a, const struct fs_text_item *b)
{
	if (a->p->parent != b->p->parent)
		return (uintptr_t)a->p->parent < (uintptr_t)b->p->parent ? -1 : 1;
	if (a->p->sp.z != b->p->sp.z)
		return a->p->sp.z < b->p->sp.z ? -1 : 1;
	if (a->p->controller_no != b->p->controller_no)
		return a->p->controller_no < b->p->controller_no ? -1 : 1;
	if (a->p->message_window != b->p->message_window)
		return a->p->message_window < b->p->message_window ? -1 : 1;
	if (a->p->alpha_clipper_parts_no != b->p->alpha_clipper_parts_no)
		return a->p->alpha_clipper_parts_no < b->p->alpha_clipper_parts_no ? -1 : 1;
	if (a->p->enable_clip_area != b->p->enable_clip_area)
		return a->p->enable_clip_area < b->p->enable_clip_area ? -1 : 1;
	if (a->p->enable_clip_area) {
		if (a->p->clip_area.x != b->p->clip_area.x)
			return a->p->clip_area.x < b->p->clip_area.x ? -1 : 1;
		if (a->p->clip_area.y != b->p->clip_area.y)
			return a->p->clip_area.y < b->p->clip_area.y ? -1 : 1;
		if (a->p->clip_area.w != b->p->clip_area.w)
			return a->p->clip_area.w < b->p->clip_area.w ? -1 : 1;
		if (a->p->clip_area.h != b->p->clip_area.h)
			return a->p->clip_area.h < b->p->clip_area.h ? -1 : 1;
	}
	int qsx_a = (int)lroundf(a->sx * 100.0f);
	int qsx_b = (int)lroundf(b->sx * 100.0f);
	if (qsx_a != qsx_b)
		return qsx_a < qsx_b ? -1 : 1;
	int qsy_a = (int)lroundf(a->sy * 100.0f);
	int qsy_b = (int)lroundf(b->sy * 100.0f);
	if (qsy_a != qsy_b)
		return qsy_a < qsy_b ? -1 : 1;
	return 0;
}

static int fs_cmp_item_group(const void *va, const void *vb)
{
	const struct fs_text_item *a = va;
	const struct fs_text_item *b = vb;
	int c = fs_cmp_layer_key(a, b);
	if (c)
		return c;
	if (a->orig_y0 != b->orig_y0)
		return a->orig_y0 < b->orig_y0 ? -1 : 1;
	if (a->orig_x0 != b->orig_x0)
		return a->orig_x0 < b->orig_x0 ? -1 : 1;
	return a->p->no < b->p->no ? -1 : (a->p->no > b->p->no ? 1 : 0);
}

static int fs_cmp_item_x(const void *va, const void *vb)
{
	const struct fs_text_item *a = va;
	const struct fs_text_item *b = vb;
	if (a->orig_x0 != b->orig_x0)
		return a->orig_x0 < b->orig_x0 ? -1 : 1;
	if (a->orig_y0 != b->orig_y0)
		return a->orig_y0 < b->orig_y0 ? -1 : 1;
	return a->p->no < b->p->no ? -1 : (a->p->no > b->p->no ? 1 : 0);
}

static int fs_cmp_run_pos(const void *va, const void *vb)
{
	const struct fs_text_run *a = va;
	const struct fs_text_run *b = vb;
	if (a->orig_y0 != b->orig_y0)
		return a->orig_y0 < b->orig_y0 ? -1 : 1;
	if (a->orig_x0 != b->orig_x0)
		return a->orig_x0 < b->orig_x0 ? -1 : 1;
	return a->start < b->start ? -1 : (a->start > b->start ? 1 : 0);
}

static float fs_simulate_paragraph(const struct fs_text_item *items,
		const struct fs_text_run *runs, int p0, int p1,
		float para_x0, float para_y0, int pct, float right_limit,
		float fit, bool tighten_gaps, float *out_x, float *out_y)
{
	float cur_y = para_y0;
	float prev_line_h = 0.0f;
	float total_bottom = para_y0;
	float default_wrap_gap = 2.0f;
	if (p1 - p0 >= 2) {
		float g = runs[p0 + 1].orig_y0 - runs[p0].orig_y1;
		if (g >= 0.0f)
			default_wrap_gap = g;
	}
	int out_base = 0;

	for (int r = p0; r < p1; r++) {
		const struct fs_text_run *run = &runs[r];
		float run_ratio = (run->orig_h > 0.0f ? (run->eff_h / run->orig_h) : ((float)pct / 100.0f)) * fit;
		if (r > p0) {
			float orig_vgap = run->orig_y0 - runs[r - 1].orig_y1;
			// In line-spacing mode keep the original (possibly negative) gap so the scaled
			// pitch is relative to the real original pitch, not to a clamped one, while
			// clamping pitch >= 1 so line 2 can never jump upwards above line 1.
			float vgap = tighten_gaps ? 0.0f
				: (gfx_get_line_spacing_pct() != 100 ? orig_vgap : fmaxf(0.0f, orig_vgap));
			cur_y += gfx_scale_line_pitch(fmaxf(1.0f, prev_line_h + vgap));
		}
		float orig_indent = fmaxf(0.0f, run->orig_x0 - para_x0);
		// Only scale small paragraph-style indents (e.g. 1-char "「" hanging indent);
		// keep larger distinct horizontal offsets anchored at their original x.
		float run_start_x = (orig_indent <= run->orig_h * 1.5f)
			? (para_x0 + orig_indent * run_ratio)
			: run->orig_x0;
		float cur_x = run_start_x;
		float line_h = 0.0f;
		int line_start = 0;

		for (int k = 0; k < run->count; k++) {
			const struct fs_text_item *it = &items[run->start + k];
			float w_k = it->eff_w * fit;
			float h_k = it->eff_h * fit;
			float gap = 0.0f;
			if (k > line_start) {
				const struct fs_text_item *prev = &items[run->start + k - 1];
				float orig_gap = it->orig_x0 - prev->orig_x1;
				if (orig_gap > 0.0f) {
					gap = orig_gap <= 4.0f ? orig_gap * fit : orig_gap * run_ratio;
				}
			}

			if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && k > line_start && cur_x + gap + w_k > right_limit) {
				bool hang_punct = fs_is_closing_punct(it->t) &&
					cur_x + gap + w_k <= right_limit + 20.0f;
				if (!hang_punct) {
					for (int m = line_start; m < k; m++) {
						const struct fs_text_item *mi = &items[run->start + m];
						float orig_rel = mi->orig_y0 - run->orig_y0;
						float orig_slack = run->orig_h - mi->orig_h;
						float eff_slack = line_h - mi->eff_h * fit;
						float rel_y = (orig_slack > 0.5f && eff_slack > 0.0f)
							? fminf(eff_slack, fmaxf(0.0f, orig_rel * eff_slack / orig_slack)) : 0.0f;
						out_y[out_base + m] = cur_y + rel_y;
					}
					float wrap_gap = tighten_gaps ? 0.0f : fmaxf(2.0f, default_wrap_gap);
					cur_y += gfx_scale_line_pitch(line_h + wrap_gap);
					cur_x = run_start_x;
					line_h = 0.0f;
					line_start = k;
					gap = 0.0f;
				}
			}

			out_x[out_base + k] = cur_x + gap;
			cur_x = out_x[out_base + k] + w_k;
			if (h_k > line_h)
				line_h = h_k;
		}

		for (int m = line_start; m < run->count; m++) {
			const struct fs_text_item *mi = &items[run->start + m];
			float orig_rel = mi->orig_y0 - run->orig_y0;
			float orig_slack = run->orig_h - mi->orig_h;
			float eff_slack = line_h - mi->eff_h * fit;
			float rel_y = (orig_slack > 0.5f && eff_slack > 0.0f)
				? fminf(eff_slack, fmaxf(0.0f, orig_rel * eff_slack / orig_slack)) : 0.0f;
			out_y[out_base + m] = cur_y + rel_y;
		}
		prev_line_h = line_h;
		total_bottom = cur_y + line_h;
		out_base += run->count;
	}
	return total_bottom;
}

static void fs_layout_layer_group(struct fs_text_item *items, int count, int pct)
{
	if (count < 2)
		return;

	// 1. Group items into visual rows by overlapping original vertical spans,
	//    then sort each row left-to-right and extract per-character text runs.
	if (count > fs_scratch_runs_cap) {
		int new_cap = fs_scratch_runs_cap ? fs_scratch_runs_cap * 2 : 64;
		while (new_cap < count)
			new_cap *= 2;
		fs_scratch_runs = xrealloc_array(fs_scratch_runs, (size_t)fs_scratch_runs_cap,
			(size_t)new_cap, sizeof(*fs_scratch_runs));
		fs_scratch_runs_cap = new_cap;
	}
	struct fs_text_run *runs = fs_scratch_runs;
	memset(runs, 0, (size_t)count * sizeof(*runs));
	int nr_runs = 0;

	int row_start = 0;
	while (row_start < count) {
		float row_y0 = items[row_start].orig_y0;
		float row_y1 = items[row_start].orig_y1;
		int row_end = row_start + 1;
		while (row_end < count) {
			float y_ov = fminf(row_y1, items[row_end].orig_y1)
				- fmaxf(row_y0, items[row_end].orig_y0);
			float min_h = fminf(row_y1 - row_y0, items[row_end].orig_h);
			if (min_h <= 0.0f || y_ov < min_h * 0.5f)
				break;
			if (items[row_end].orig_y0 < row_y0)
				row_y0 = items[row_end].orig_y0;
			if (items[row_end].orig_y1 > row_y1)
				row_y1 = items[row_end].orig_y1;
			row_end++;
		}
		if (row_end - row_start > 1)
			qsort(&items[row_start], (size_t)(row_end - row_start), sizeof(*items), fs_cmp_item_x);

		int i = row_start;
		while (i < row_end) {
			if (!items[i].is_char_part) {
				i++;
				continue;
			}
			int j = i + 1;
			while (j < row_end && items[j].is_char_part) {
				float orig_gap = items[j].orig_x0 - items[j - 1].orig_x1;
				float ref_h = fmaxf(items[j - 1].orig_h, items[j].orig_h);
				float min_h = fminf(items[j - 1].orig_h, items[j].orig_h);
				if (orig_gap < -4.0f || orig_gap > ref_h * 1.25f + 8.0f || ref_h > min_h * 3.0f)
					break;
				j++;
			}
			if (j - i >= 2) {
				struct fs_text_run *r = &runs[nr_runs++];
				r->start = i;
				r->count = j - i;
				r->orig_x0 = items[i].orig_x0;
				r->orig_x1 = items[j - 1].orig_x1;
				r->orig_y0 = items[i].orig_y0;
				r->orig_y1 = items[i].orig_y1;
				r->orig_h = items[i].orig_h;
				r->eff_h = items[i].eff_h;
				for (int k = i; k < j; k++) {
					items[k].in_run = true;
					if (items[k].orig_y0 < r->orig_y0) r->orig_y0 = items[k].orig_y0;
					if (items[k].orig_y1 > r->orig_y1) r->orig_y1 = items[k].orig_y1;
					if (items[k].orig_h > r->orig_h) r->orig_h = items[k].orig_h;
					if (items[k].eff_h > r->eff_h) r->eff_h = items[k].eff_h;
				}
				if (r->orig_y1 - r->orig_y0 > r->orig_h)
					r->orig_h = r->orig_y1 - r->orig_y0;
			}
			i = j;
		}
		row_start = row_end;
	}

	// Promote single-char continuation lines directly aligned with a multi-char run
	// (e.g. a 1-char final line like "！" or "。" in a multi-line dialogue box).
	int base_runs = nr_runs;
	if (base_runs > 0) {
		for (int i = 0; i < count; i++) {
			if (!items[i].is_char_part || items[i].in_run)
				continue;
			for (int r = 0; r < base_runs; r++) {
				float ref_h = fmaxf(runs[r].orig_h, items[i].orig_h);
				float min_h = fminf(runs[r].orig_h, items[i].orig_h);
				if (ref_h > min_h * 3.0f)
					continue;
				float vgap_below = items[i].orig_y0 - runs[r].orig_y1;
				float vgap_above = runs[r].orig_y0 - items[i].orig_y1;
				bool vert_adj = (vgap_below >= -4.0f && vgap_below <= ref_h * 1.6f + 8.0f) ||
					(vgap_above >= -4.0f && vgap_above <= ref_h * 1.6f + 8.0f);
				bool x_aligned = items[i].orig_x0 >= runs[r].orig_x0 - ref_h &&
					items[i].orig_x0 <= runs[r].orig_x0 + ref_h * 2.5f;
				if (vert_adj && x_aligned) {
					items[i].in_run = true;
					struct fs_text_run *nr = &runs[nr_runs++];
					nr->start = i;
					nr->count = 1;
					nr->orig_x0 = items[i].orig_x0;
					nr->orig_x1 = items[i].orig_x1;
					nr->orig_y0 = items[i].orig_y0;
					nr->orig_y1 = items[i].orig_y1;
					nr->orig_h = items[i].orig_h;
					nr->eff_h = items[i].eff_h;
					break;
				}
			}
		}
	}


	// 2. Group runs into multi-line paragraphs and reflow each paragraph.
	if (nr_runs > 0) {
		if (nr_runs > 1)
			qsort(runs, (size_t)nr_runs, sizeof(*runs), fs_cmp_run_pos);

		if (count > fs_scratch_out_cap) {
			int new_cap = fs_scratch_out_cap ? fs_scratch_out_cap * 2 : 64;
			while (new_cap < count)
				new_cap *= 2;
			fs_scratch_out_x = xrealloc_array(fs_scratch_out_x, (size_t)fs_scratch_out_cap,
				(size_t)new_cap, sizeof(float));
			fs_scratch_out_y = xrealloc_array(fs_scratch_out_y, (size_t)fs_scratch_out_cap,
				(size_t)new_cap, sizeof(float));
			fs_scratch_out_cap = new_cap;
		}
		float *out_x = fs_scratch_out_x;
		float *out_y = fs_scratch_out_y;

		int p0 = 0;
		while (p0 < nr_runs) {
			int p1 = p0 + 1;
			while (p1 < nr_runs) {
				const struct fs_text_run *prev = &runs[p1 - 1];
				const struct fs_text_run *cur = &runs[p1];
				float vgap = cur->orig_y0 - prev->orig_y1;
				float ref_h = fmaxf(prev->orig_h, cur->orig_h);
				bool horiz = (fminf(cur->orig_x1, prev->orig_x1) > fmaxf(cur->orig_x0, prev->orig_x0)) ||
					fabsf(cur->orig_x0 - prev->orig_x0) <= ref_h * 2.5f;
				// When the user changes line spacing, tightly packed rows (negative vgap) still
				// belong to the same paragraph; otherwise they are split into single-run
				// paragraphs and the scaled line pitch is never applied.
				float min_vgap = gfx_get_line_spacing_pct() != 100 ? -ref_h : -4.0f;
				if (vgap < min_vgap || vgap > ref_h * 1.6f + 8.0f || !horiz)
					break;
				p1++;
			}


			float para_x0 = runs[p0].orig_x0;
			float para_x1 = runs[p0].orig_x1;
			float para_y0 = runs[p0].orig_y0;
			float para_y1 = runs[p0].orig_y1;
			for (int r = p0 + 1; r < p1; r++) {
				if (runs[r].orig_x0 < para_x0) para_x0 = runs[r].orig_x0;
				if (runs[r].orig_x1 > para_x1) para_x1 = runs[r].orig_x1;
				if (runs[r].orig_y1 > para_y1) para_y1 = runs[r].orig_y1;
			}

			struct parts *rep = items[runs[p0].start].p;
			float bound_r = (config.view_width > 0 ? (float)config.view_width : 1280.0f) - 24.0f;
			float bound_b = (config.view_height > 0 ? (float)config.view_height : 720.0f) - 4.0f;
			if (rep->enable_clip_area && rep->clip_area.w > 0 && rep->clip_area.h > 0) {
				bound_r = (float)(rep->clip_area.x + rep->clip_area.w);
				bound_b = (float)(rep->clip_area.y + rep->clip_area.h);
			} else if (rep->parent) {
				int pst = (rep->parent->state >= 0 && rep->parent->state < PARTS_NR_STATES)
					? rep->parent->state : 0;
				struct parts_common *pc = &rep->parent->states[pst].common;
				if (pc->w > 0 && pc->h > 0) {
					bound_r = (float)(pc->origin_offset.x + pc->w - 4);
					bound_b = (float)(pc->origin_offset.y + pc->h - 4);
				} else {
					float off_x = 0.0f, off_y = 0.0f;
					for (struct parts *anc = rep->parent; anc; anc = anc->parent) {
						SDL_FPoint ap = anc->local.pos;
						if (anc->position_is_ratio) {
							ap.x *= config.view_width;
							ap.y *= config.view_height;
						}
						off_x += ap.x;
						off_y += ap.y;
					}
					bound_r -= off_x;
					bound_b -= off_y;
				}
			}
			float right_limit = fmaxf(bound_r, para_x1);
			float bottom_limit = fmaxf(bound_b, para_y1);

			float fit = 1.0f;
			bool tighten = false;
			float bottom = fs_simulate_paragraph(items, runs, p0, p1,
					para_x0, para_y0, pct, right_limit, fit, tighten, out_x, out_y);
			if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && bottom > bottom_limit) {
				tighten = true;
				bottom = fs_simulate_paragraph(items, runs, p0, p1,
						para_x0, para_y0, pct, right_limit, fit, tighten, out_x, out_y);
				if (bottom > bottom_limit) {
					float lo = fminf(1.0f, 100.0f / (float)pct);
					float hi = 1.0f;
					for (int iter = 0; iter < 6; iter++) {
						float mid = (lo + hi) * 0.5f;
						float b = fs_simulate_paragraph(items, runs, p0, p1,
								para_x0, para_y0, pct, right_limit, mid, true, out_x, out_y);
						if (b <= bottom_limit)
							lo = mid;
						else
							hi = mid;
					}
					fit = lo;
					fs_simulate_paragraph(items, runs, p0, p1,
							para_x0, para_y0, pct, right_limit, fit, true, out_x, out_y);
				}
			}

			int out_base = 0;
			for (int r = p0; r < p1; r++) {
				for (int k = 0; k < runs[r].count; k++) {
					struct fs_text_item *it = &items[runs[r].start + k];
					float nx = out_x[out_base + k];
					float ny = out_y[out_base + k];
					it->p->font_scale_offset.x = (nx - it->orig_x0) / it->sx;
					it->p->font_scale_offset.y = (ny - it->orig_y0) / it->sy;
					it->p->font_scale_fit_x = fit;
					it->p->font_scale_fit_y = fit;
					it->eff_x0 = nx;
					it->eff_y0 = ny;
					it->eff_x1 = nx + it->eff_w * fit;
					it->eff_y1 = ny + it->eff_h * fit;
				}
				out_base += runs[r].count;
			}
			p0 = p1;
		}
	}

	// 3. For standalone (non-run) text labels, prevent scaled text from overlapping
	//    adjacent siblings that did not overlap at 100% scale.
	if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100))) {
		float min_scale = fminf(1.0f, 100.0f / (float)pct);
		for (int i = 0; i < count; i++) {
			struct fs_text_item *a = &items[i];
			if (a->in_run)
				continue;
			float fit_x = 1.0f;
			float fit_y = 1.0f;
			for (int j = 0; j < count; j++) {
				if (i == j)
					continue;
				const struct fs_text_item *b = &items[j];

				// Horizontal neighbor (originally vertically overlapping, horizontally disjoint)
				if (fminf(a->orig_y1, b->orig_y1) > fmaxf(a->orig_y0, b->orig_y0)) {
					if (b->orig_x0 >= a->orig_x1 - 1.0f) {
						float orig_gap = fmaxf(0.0f, b->orig_x0 - a->orig_x1);
						float keep_gap = fminf(2.0f, orig_gap);
						float limit_r = (!b->in_run && b->eff_x0 < b->orig_x0)
							? (a->orig_x1 + orig_gap * 0.5f - keep_gap * 0.5f)
							: (b->eff_x0 - keep_gap);
						float span_r = a->eff_x1 - a->pos.x;
						if (a->eff_x1 > limit_r && span_r > 1.0f) {
							float need = (limit_r - a->pos.x) / span_r;
							// Letter spacing legitimately widens the text. When the
							// un-spaced width would not have reached the neighbor, the
							// overlap is our own doing: do not squash the glyphs
							// horizontally, otherwise bigger spacing makes text tiny.
							int ls_pct = gfx_get_letter_spacing_pct();
							bool spacing_only = ls_pct > 100
								&& a->pos.x + span_r * 100.0f / (float)ls_pct <= limit_r + 0.5f;
							if (!spacing_only && need < fit_x)
								fit_x = fmaxf(min_scale, need);
						}
					} else if (a->orig_x0 >= b->orig_x1 - 1.0f && a->eff_x0 < a->orig_x0) {
						float orig_gap = fmaxf(0.0f, a->orig_x0 - b->orig_x1);
						float keep_gap = fminf(2.0f, orig_gap);
						float limit_l = (!b->in_run && b->eff_x1 > b->orig_x1)
							? (b->orig_x1 + orig_gap * 0.5f + keep_gap * 0.5f)
							: (b->eff_x1 + keep_gap);
						float span_l = a->pos.x - a->eff_x0;
						if (a->eff_x0 < limit_l && span_l > 1.0f) {
							float need = (a->pos.x - limit_l) / span_l;
							int ls_pct = gfx_get_letter_spacing_pct();
							bool spacing_only = ls_pct > 100
								&& a->pos.x - span_l * 100.0f / (float)ls_pct >= limit_l - 0.5f;
							if (!spacing_only && need < fit_x)
								fit_x = fmaxf(min_scale, need);
						}
					}
				}

				// Vertical neighbor (horizontally overlapping, originally vertically disjoint)
				if (fminf(a->eff_x1, b->eff_x1) > fmaxf(a->eff_x0, b->eff_x0)) {
					if (b->orig_y0 >= a->orig_y1 - 1.0f) {
						float orig_gap = fmaxf(0.0f, b->orig_y0 - a->orig_y1);
						float keep_gap = fminf(2.0f, orig_gap);
						float limit_b = (!b->in_run && b->eff_y0 < b->orig_y0)
							? (a->orig_y1 + orig_gap * 0.5f - keep_gap * 0.5f)
							: (b->eff_y0 - keep_gap);
						float span_b = a->eff_y1 - a->pos.y;
						if (a->eff_y1 > limit_b && span_b > 1.0f) {
							float need = (limit_b - a->pos.y) / span_b;
							if (need < fit_y)
								fit_y = fmaxf(min_scale, need);
						}
					} else if (a->orig_y0 >= b->orig_y1 - 1.0f && a->eff_y0 < a->orig_y0) {
						float orig_gap = fmaxf(0.0f, a->orig_y0 - b->orig_y1);
						float keep_gap = fminf(2.0f, orig_gap);
						float limit_t = (!b->in_run && b->eff_y1 > b->orig_y1)
							? (b->orig_y1 + orig_gap * 0.5f + keep_gap * 0.5f)
							: (b->eff_y1 + keep_gap);
						float span_t = a->pos.y - a->eff_y0;
						if (a->eff_y0 < limit_t && span_t > 1.0f) {
							float need = (a->pos.y - limit_t) / span_t;
							if (need < fit_y)
								fit_y = fmaxf(min_scale, need);
						}
					}
				}
			}
			if (fit_y < fit_x)
				fit_x = fit_y;
			a->p->font_scale_fit_x = fit_x;
			a->p->font_scale_fit_y = fit_y;
		}
	}
}

static void parts_ensure_font_scale_layout(void)
{
	int pct = parts_get_modifier_font_scale();
	int letter_spacing = gfx_get_letter_spacing_pct();
	int line_spacing = gfx_get_line_spacing_pct();
	int overflow_guard = gfx_overflow_guard_enabled();
	// Letter spacing widens (>100%) or tightens (<100%) per-character text runs, so
	// the same reflow layout is needed even when the font size is still 100%.
	bool spacing_layout = letter_spacing != 100 || line_spacing != 100;
	if (pct <= 0 || !parts_current || (pct == 100 && !spacing_layout))
		return;
	uint64_t text_gen = parts_get_text_layout_gen();
	static int font_scale_layout_view_w = 0;
	static int font_scale_layout_view_h = 0;
	if (font_scale_layout_gen == text_gen &&
			font_scale_layout_ctx == parts_current &&
			font_scale_layout_pct == pct &&
			font_scale_layout_letter_spacing == letter_spacing &&
			font_scale_layout_line_spacing == line_spacing &&
			font_scale_layout_overflow_guard == overflow_guard &&
			font_scale_layout_view_w == config.view_width &&
			font_scale_layout_view_h == config.view_height)
		return;

	font_scale_layout_gen = text_gen;
	font_scale_layout_ctx = parts_current;
	font_scale_layout_pct = pct;
	font_scale_layout_letter_spacing = letter_spacing;
	font_scale_layout_line_spacing = line_spacing;
	font_scale_layout_overflow_guard = overflow_guard;
	font_scale_layout_view_w = config.view_width;
	font_scale_layout_view_h = config.view_height;

	int count = 0;
	parts_list_ensure_sorted(parts_current);
	struct parts *p;
	PARTS_LIST_FOREACH(p) {
		if (p->textures_suspended || !parts_is_visible(p))
			continue;
		if (p->message_box || p->scrollbar || p->widget || p->panel || p->component_type == 4)
			continue;
		int st_idx = (p->state >= 0 && p->state < PARTS_NR_STATES) ? p->state : 0;
		struct parts_state *st = &p->states[st_idx];
		if (st->type != PARTS_TEXT)
			continue;
		struct parts_text *t = &st->text;
		if (!t->nr_lines || t->common.w <= 0 || t->common.h <= 0 || t->orig_w <= 0 || t->orig_h <= 0)
			continue;
		if (p->reverse_lr || p->reverse_tb)
			continue;
		if (fabsf(p->local.rotation.x) > 0.01f || fabsf(p->local.rotation.y) > 0.01f ||
				fabsf(p->local.rotation.z) > 0.01f)
			continue;
		float sx = p->local.scale.x;
		float sy = p->local.scale.y;
		if (sx <= 0.01f || sy <= 0.01f)
			continue;

		p->font_scale_offset = (SDL_FPoint){ 0.0f, 0.0f };
		p->font_scale_fit_x = 1.0f;
		p->font_scale_fit_y = 1.0f;
		p->font_scale_layout_gen = text_gen;

		if (count >= fs_scratch_items_cap) {
			int new_cap = fs_scratch_items_cap ? fs_scratch_items_cap * 2 : 64;
			fs_scratch_items = xrealloc_array(fs_scratch_items,
				(size_t)fs_scratch_items_cap, (size_t)new_cap,
				sizeof(*fs_scratch_items));
			fs_scratch_items_cap = new_cap;
		}
		SDL_FPoint pos = p->local.pos;
		if (p->position_is_ratio) {
			pos.x *= config.view_width;
			pos.y *= config.view_height;
		}
		Point orig_off = fs_origin_offset(p->origin_mode, t->orig_w, t->orig_h);
		Point eff_off = t->common.origin_offset;
		struct fs_text_item *it = &fs_scratch_items[count++];
		memset(it, 0, sizeof(*it));
		it->p = p;
		it->t = t;
		it->pos = pos;
		it->sx = sx;
		it->sy = sy;
		it->orig_w = t->orig_w * sx;
		it->orig_h = t->orig_h * sy;
		it->eff_w = t->common.w * sx;
		it->eff_h = t->common.h * sy;
		it->orig_x0 = pos.x + orig_off.x * sx;
		it->orig_y0 = pos.y + orig_off.y * sy;
		it->orig_x1 = it->orig_x0 + it->orig_w;
		it->orig_y1 = it->orig_y0 + it->orig_h;
		it->eff_x0 = pos.x + eff_off.x * sx;
		it->eff_y0 = pos.y + eff_off.y * sy;
		it->eff_x1 = it->eff_x0 + it->eff_w;
		it->eff_y1 = it->eff_y0 + it->eff_h;
		it->is_char_part = fs_is_char_run_part(p, t);
	}

	if (count < 2)
		return;

	struct fs_text_item *items = fs_scratch_items;
	qsort(items, (size_t)count, sizeof(*items), fs_cmp_item_group);

	int g0 = 0;
	while (g0 < count) {
		int g1 = g0 + 1;
		while (g1 < count && fs_cmp_layer_key(&items[g0], &items[g1]) == 0)
			g1++;
		fs_layout_layer_group(&items[g0], g1 - g0, pct);
		g0 = g1;
	}
}

struct mixed_char_item {
	struct parts *p;
	struct parts_text *t;
	struct parts_construction_process *cproc;
	float sx, sy;
	float orig_x0, orig_y0, orig_x1, orig_y1;
	float orig_h;
	char raw[16];
	char cur_disp[16];
	uint8_t raw_len;
	bool in_run;
};

struct mixed_char_run {
	int start;
	int count;
	float orig_x0, orig_y0, orig_x1, orig_y1;
	float orig_h;
};

static struct mixed_char_item *mixed_scratch_items = NULL;
static int mixed_scratch_items_cap = 0;
static struct mixed_char_run *mixed_scratch_runs = NULL;
static int mixed_scratch_runs_cap = 0;

static bool mixed_extract_text_part(const struct parts_text *t, char raw[16],
		char disp[16], uint8_t *len_out)
{
	if (!t || t->nr_lines != 1 || !t->lines || t->lines[0].nr_chars <= 0)
		return false;
	const struct parts_text_line *line = &t->lines[0];
	if (line->nr_chars > 1) {
		for (int i = 0; i < line->nr_chars; i++) {
			if (!fs_is_dash_glyph(line->chars[i].ch))
				return false;
		}
	}
	size_t off = 0;
	for (int i = 0; i < line->nr_chars; i++) {
		size_t clen = strlen(line->chars[i].ch);
		if (!clen || line->chars[i].ch[0] == '\r' || line->chars[i].ch[0] == '\n')
			return false;
		if (off + clen >= 16)
			return false;
		memcpy(raw + off, line->chars[i].ch, clen);
		const char *d = line->chars[i].display_ch[0] ? line->chars[i].display_ch : line->chars[i].ch;
		memcpy(disp + off, d, clen);
		off += clen;
	}
	if (!off)
		return false;
	raw[off] = '\0';
	disp[off] = '\0';
	*len_out = (uint8_t)off;
	return true;
}

static int mixed_cmp_layer_key(const struct mixed_char_item *a, const struct mixed_char_item *b)
{
	if (a->p->sp.z != b->p->sp.z)
		return a->p->sp.z < b->p->sp.z ? -1 : 1;
	if (a->p->controller_no != b->p->controller_no)
		return a->p->controller_no < b->p->controller_no ? -1 : 1;
	if (a->p->message_window != b->p->message_window)
		return a->p->message_window < b->p->message_window ? -1 : 1;
	if (a->p->clickable != b->p->clickable)
		return a->p->clickable < b->p->clickable ? -1 : 1;
	if (a->p->alpha_clipper_parts_no != b->p->alpha_clipper_parts_no)
		return a->p->alpha_clipper_parts_no < b->p->alpha_clipper_parts_no ? -1 : 1;
	if (a->p->enable_clip_area != b->p->enable_clip_area)
		return a->p->enable_clip_area < b->p->enable_clip_area ? -1 : 1;
	if (a->p->enable_clip_area) {
		if (a->p->clip_area.x != b->p->clip_area.x)
			return a->p->clip_area.x < b->p->clip_area.x ? -1 : 1;
		if (a->p->clip_area.y != b->p->clip_area.y)
			return a->p->clip_area.y < b->p->clip_area.y ? -1 : 1;
		if (a->p->clip_area.w != b->p->clip_area.w)
			return a->p->clip_area.w < b->p->clip_area.w ? -1 : 1;
		if (a->p->clip_area.h != b->p->clip_area.h)
			return a->p->clip_area.h < b->p->clip_area.h ? -1 : 1;
	}
	int qsx_a = (int)lroundf(a->sx * 100.0f);
	int qsx_b = (int)lroundf(b->sx * 100.0f);
	if (qsx_a != qsx_b)
		return qsx_a < qsx_b ? -1 : 1;
	int qsy_a = (int)lroundf(a->sy * 100.0f);
	int qsy_b = (int)lroundf(b->sy * 100.0f);
	if (qsy_a != qsy_b)
		return qsy_a < qsy_b ? -1 : 1;
	return 0;
}

static int mixed_cmp_item_group(const void *va, const void *vb)
{
	const struct mixed_char_item *a = va;
	const struct mixed_char_item *b = vb;
	int c = mixed_cmp_layer_key(a, b);
	if (c)
		return c;
	if (a->orig_y0 != b->orig_y0)
		return a->orig_y0 < b->orig_y0 ? -1 : 1;
	if (a->orig_x0 != b->orig_x0)
		return a->orig_x0 < b->orig_x0 ? -1 : 1;
	return a->p->no < b->p->no ? -1 : (a->p->no > b->p->no ? 1 : 0);
}

static int mixed_cmp_item_x(const void *va, const void *vb)
{
	const struct mixed_char_item *a = va;
	const struct mixed_char_item *b = vb;
	if (a->orig_x0 != b->orig_x0)
		return a->orig_x0 < b->orig_x0 ? -1 : 1;
	if (a->orig_y0 != b->orig_y0)
		return a->orig_y0 < b->orig_y0 ? -1 : 1;
	return a->p->no < b->p->no ? -1 : (a->p->no > b->p->no ? 1 : 0);
}

static int mixed_cmp_run_pos(const void *va, const void *vb)
{
	const struct mixed_char_run *a = va;
	const struct mixed_char_run *b = vb;
	if (a->orig_y0 != b->orig_y0)
		return a->orig_y0 < b->orig_y0 ? -1 : 1;
	if (a->orig_x0 != b->orig_x0)
		return a->orig_x0 < b->orig_x0 ? -1 : 1;
	return a->start < b->start ? -1 : (a->start > b->start ? 1 : 0);
}

static bool mixed_apply_item_display(struct mixed_char_item *it, const char *want,
		bool *pass_suspended, bool *resume_pass)
{
	if (memcmp(it->cur_disp, want, it->raw_len) == 0)
		return false;
	char buf[16];
	memcpy(buf, want, it->raw_len);
	buf[it->raw_len] = '\0';
	if (!*pass_suspended) {
		*resume_pass = parts_render_pass_suspend();
		*pass_suspended = true;
	}
	bool changed = false;
	if (it->t && s_mixed_display_ops.set_text_display) {
		changed = s_mixed_display_ops.set_text_display(it->p, it->t, buf);
	} else if (it->cproc && s_mixed_display_ops.set_cproc_display) {
		changed = s_mixed_display_ops.set_cproc_display(it->p, it->cproc, buf);
	}
	if (changed)
		memcpy(it->cur_disp, buf, (size_t)it->raw_len + 1u);
	return changed;
}

static void mixed_resolve_layer_group(struct mixed_char_item *items, int count,
		bool *pass_suspended, bool *resume_pass, bool *any_changed)
{
	if (count > mixed_scratch_runs_cap) {
		int new_cap = mixed_scratch_runs_cap ? mixed_scratch_runs_cap * 2 : 64;
		while (new_cap < count)
			new_cap *= 2;
		mixed_scratch_runs = xrealloc_array(mixed_scratch_runs,
			(size_t)mixed_scratch_runs_cap, (size_t)new_cap,
			sizeof(*mixed_scratch_runs));
		mixed_scratch_runs_cap = new_cap;
	}
	struct mixed_char_run *runs = mixed_scratch_runs;
	memset(runs, 0, (size_t)count * sizeof(*runs));
	int nr_runs = 0;

	int row_start = 0;
	while (row_start < count) {
		float row_y0 = items[row_start].orig_y0;
		float row_y1 = items[row_start].orig_y1;
		int row_end = row_start + 1;
		while (row_end < count) {
			float y_ov = fminf(row_y1, items[row_end].orig_y1)
				- fmaxf(row_y0, items[row_end].orig_y0);
			float min_h = fminf(row_y1 - row_y0, items[row_end].orig_h);
			if (min_h <= 0.0f || y_ov < min_h * 0.5f)
				break;
			if (items[row_end].orig_y0 < row_y0) row_y0 = items[row_end].orig_y0;
			if (items[row_end].orig_y1 > row_y1) row_y1 = items[row_end].orig_y1;
			row_end++;
		}
		if (row_end - row_start > 1)
			qsort(&items[row_start], (size_t)(row_end - row_start), sizeof(*items), mixed_cmp_item_x);

		int i = row_start;
		while (i < row_end) {
			int j = i + 1;
			while (j < row_end) {
				float orig_gap = items[j].orig_x0 - items[j - 1].orig_x1;
				float ref_h = fmaxf(items[j - 1].orig_h, items[j].orig_h);
				float min_h = fminf(items[j - 1].orig_h, items[j].orig_h);
				if (orig_gap < -ref_h * 0.5f || orig_gap > ref_h * 2.5f + 8.0f || ref_h > min_h * 2.0f)
					break;
				j++;
			}
			if (j - i >= 2) {
				struct mixed_char_run *r = &runs[nr_runs++];
				r->start = i;
				r->count = j - i;
				r->orig_x0 = items[i].orig_x0;
				r->orig_x1 = items[j - 1].orig_x1;
				r->orig_y0 = items[i].orig_y0;
				r->orig_y1 = items[i].orig_y1;
				r->orig_h = items[i].orig_h;
				for (int k = i; k < j; k++) {
					items[k].in_run = true;
					if (items[k].orig_y0 < r->orig_y0) r->orig_y0 = items[k].orig_y0;
					if (items[k].orig_y1 > r->orig_y1) r->orig_y1 = items[k].orig_y1;
					if (items[k].orig_h > r->orig_h) r->orig_h = items[k].orig_h;
				}
			}
			i = j;
		}
		row_start = row_end;
	}

	// Promote single-char continuation lines directly aligned with a multi-char run.
	int base_runs = nr_runs;
	for (int i = 0; i < count && base_runs > 0; i++) {
		if (items[i].in_run)
			continue;
		for (int r = 0; r < base_runs; r++) {
			float ref_h = fmaxf(runs[r].orig_h, items[i].orig_h);
			float min_h = fminf(runs[r].orig_h, items[i].orig_h);
			if (ref_h > min_h * 1.4f)
				continue;
			float vgap_below = items[i].orig_y0 - runs[r].orig_y1;
			float vgap_above = runs[r].orig_y0 - items[i].orig_y1;
			bool vert_adj = (vgap_below >= -ref_h * 0.5f && vgap_below <= ref_h * 1.15f + 8.0f) ||
				(vgap_above >= -ref_h * 0.5f && vgap_above <= ref_h * 1.15f + 8.0f);
			bool x_aligned = items[i].orig_x0 >= runs[r].orig_x0 - ref_h &&
				items[i].orig_x0 <= runs[r].orig_x0 + ref_h * 2.5f;
			if (vert_adj && x_aligned) {
				items[i].in_run = true;
				struct mixed_char_run *nr = &runs[nr_runs++];
				nr->start = i;
				nr->count = 1;
				nr->orig_x0 = items[i].orig_x0;
				nr->orig_x1 = items[i].orig_x1;
				nr->orig_y0 = items[i].orig_y0;
				nr->orig_y1 = items[i].orig_y1;
				nr->orig_h = items[i].orig_h;
				break;
			}
		}
	}

	if (nr_runs > 0) {
		if (nr_runs > 1)
			qsort(runs, (size_t)nr_runs, sizeof(*runs), mixed_cmp_run_pos);

		size_t *offs = xmalloc((size_t)count * sizeof(*offs));
		int p0 = 0;
		while (p0 < nr_runs) {
			int p1 = p0 + 1;
			while (p1 < nr_runs) {
				const struct mixed_char_run *prev = &runs[p1 - 1];
				const struct mixed_char_run *cur = &runs[p1];
				float vgap = cur->orig_y0 - prev->orig_y1;
				float ref_h = fmaxf(prev->orig_h, cur->orig_h);
				float min_h = fminf(prev->orig_h, cur->orig_h);
				bool horiz = (fminf(cur->orig_x1, prev->orig_x1) > fmaxf(cur->orig_x0, prev->orig_x0)) ||
					fabsf(cur->orig_x0 - prev->orig_x0) <= ref_h * 2.5f;
				if (ref_h > min_h * 1.4f || vgap < -ref_h * 0.5f || vgap > ref_h * 1.15f + 8.0f || !horiz)
					break;
				p1++;
			}
			size_t total_cap = 1;
			int total_items = 0;
			for (int r = p0; r < p1; r++) {
				for (int k = 0; k < runs[r].count; k++) {
					total_cap += (size_t)items[runs[r].start + k].raw_len + 2u;
					total_items++;
				}
			}
			if (total_items >= 2) {
				char *joined = xmalloc(total_cap);
				size_t pos = 0;
				int seq = 0;
				for (int r = p0; r < p1; r++) {
					if (r > p0)
						joined[pos++] = '\n';
					for (int k = 0; k < runs[r].count; k++) {
						const struct mixed_char_item *it = &items[runs[r].start + k];
						if (k > 0) {
							const struct mixed_char_item *prev = &items[runs[r].start + k - 1];
							float gap = it->orig_x0 - prev->orig_x1;
							float ref_h = fmaxf(prev->orig_h, it->orig_h);
							if (gap > ref_h * 0.65f)
								joined[pos++] = ' ';
						}
						offs[seq++] = pos;
						memcpy(joined + pos, it->raw, it->raw_len);
						pos += it->raw_len;
					}
				}
				joined[pos] = '\0';
				char *display = s_mixed_display_ops.prepare_display(joined);
				const char *target = (display && strlen(display) == pos) ? display : joined;
				seq = 0;
				for (int r = p0; r < p1; r++) {
					for (int k = 0; k < runs[r].count; k++) {
						struct mixed_char_item *it = &items[runs[r].start + k];
						if (mixed_apply_item_display(it, target + offs[seq], pass_suspended, resume_pass))
							*any_changed = true;
						seq++;
					}
				}
				free(display);
				free(joined);
			}
			p0 = p1;
		}
		free(offs);
	}

	// Standalone char parts that are not in any multi-char run must reflect their standalone display.
	for (int i = 0; i < count; i++) {
		if (items[i].in_run)
			continue;
		char *standalone = s_mixed_display_ops.prepare_display(items[i].raw);
		const char *target = (standalone && strlen(standalone) == items[i].raw_len)
			? standalone : items[i].raw;
		if (mixed_apply_item_display(&items[i], target, pass_suspended, resume_pass))
			*any_changed = true;
		free(standalone);
	}
}

// Resolve full-line/paragraph mixed GBK/CP932 display text for per-character Parts
// (e.g. Rance 08 / Rance 01 / Rance 03 / Evenicle CMessageTextView char-by-char dialogue)
// without mutating canonical raw bytes stored in each part.
static void parts_ensure_mixed_char_run_display(void)
{
	if (!parts_current || !s_mixed_display_ops.uses_mixed || !s_mixed_display_ops.prepare_display)
		return;
	if (!s_mixed_display_ops.uses_mixed())
		return;
	uint64_t text_gen = parts_get_text_layout_gen();
	if (mixed_display_layout_gen == text_gen && mixed_display_layout_ctx == parts_current)
		return;
	mixed_display_layout_gen = text_gen;
	mixed_display_layout_ctx = parts_current;

	int count = 0;
	parts_list_ensure_sorted(parts_current);
	struct parts *p;
	PARTS_LIST_FOREACH(p) {
		if (p->textures_suspended || !parts_is_visible(p))
			continue;
		if (p->message_box || p->scrollbar || p->widget || p->panel || p->component_type == 4)
			continue;
		int st_idx = (p->state >= 0 && p->state < PARTS_NR_STATES) ? p->state : 0;
		struct parts_state *st = &p->states[st_idx];
		struct parts_text *t = NULL;
		struct parts_construction_process *cproc = NULL;
		char raw[16], cur_disp[16];
		uint8_t raw_len = 0;
		int orig_w = 0, orig_h = 0;
		if (st->type == PARTS_TEXT) {
			t = &st->text;
			if (!t->nr_lines || t->orig_w <= 0 || t->orig_h <= 0)
				continue;
			if (!mixed_extract_text_part(t, raw, cur_disp, &raw_len))
				continue;
			orig_w = t->orig_w;
			orig_h = t->orig_h;
		} else if (st->type == PARTS_CONSTRUCTION_PROCESS && st->cproc.single_char_valid) {
			cproc = &st->cproc;
			size_t rlen = strlen(cproc->single_char_raw);
			if (!rlen || rlen >= sizeof(raw) || cproc->common.w <= 0 || cproc->common.h <= 0)
				continue;
			memcpy(raw, cproc->single_char_raw, rlen + 1);
			const char *d = cproc->single_char_display[0] ? cproc->single_char_display : cproc->single_char_raw;
			memcpy(cur_disp, d, rlen + 1);
			raw_len = (uint8_t)rlen;
			orig_w = cproc->common.w;
			orig_h = cproc->common.h;
		} else {
			continue;
		}
		if (p->reverse_lr || p->reverse_tb)
			continue;
		mat4 wm;
		parts_world_matrix(p, wm);
		if (fabsf(wm[0][1]) > 0.01f || fabsf(wm[1][0]) > 0.01f)
			continue;
		float sx = wm[0][0];
		float sy = wm[1][1];
		if (sx <= 0.01f || sy <= 0.01f)
			continue;

		if (count >= mixed_scratch_items_cap) {
			int new_cap = mixed_scratch_items_cap ? mixed_scratch_items_cap * 2 : 64;
			mixed_scratch_items = xrealloc_array(mixed_scratch_items,
				(size_t)mixed_scratch_items_cap, (size_t)new_cap,
				sizeof(*mixed_scratch_items));
			mixed_scratch_items_cap = new_cap;
		}
		Point orig_off = fs_origin_offset(p->origin_mode, orig_w, orig_h);
		struct mixed_char_item *it = &mixed_scratch_items[count++];
		memset(it, 0, sizeof(*it));
		it->p = p;
		it->t = t;
		it->cproc = cproc;
		it->sx = sx;
		it->sy = sy;
		it->orig_h = (float)orig_h * sy;
		it->orig_x0 = wm[3][0] + (float)orig_off.x * sx;
		it->orig_y0 = wm[3][1] + (float)orig_off.y * sy;
		it->orig_x1 = it->orig_x0 + (float)orig_w * sx;
		it->orig_y1 = it->orig_y0 + it->orig_h;
		memcpy(it->raw, raw, (size_t)raw_len + 1u);
		memcpy(it->cur_disp, cur_disp, (size_t)raw_len + 1u);
		it->raw_len = raw_len;
	}

	if (count <= 0)
		return;

	struct mixed_char_item *items = mixed_scratch_items;
	if (count > 1)
		qsort(items, (size_t)count, sizeof(*items), mixed_cmp_item_group);

	bool pass_suspended = false;
	bool resume_pass = false;
	bool any_changed = false;
	int g0 = 0;
	while (g0 < count) {
		int g1 = g0 + 1;
		while (g1 < count && mixed_cmp_layer_key(&items[g0], &items[g1]) == 0)
			g1++;
		mixed_resolve_layer_group(&items[g0], g1 - g0, &pass_suspended, &resume_pass, &any_changed);
		g0 = g1;
	}
	if (pass_suspended)
		parts_render_pass_resume(resume_pass);
	if (any_changed)
		font_scale_layout_gen = 0;
}

static void quad_batch_push_affine(struct texture *texture, mat4 base,
		float lx0, float ly0, float lx1, float ly1,
		float u0, float v0, float u1, float v1,
		float blend_rate, vec3 add_color, vec3 multiply_color,
		int draw_filter, int alpha_clipper)
{
	float b00 = base[0][0], b01 = base[0][1];
	float b10 = base[1][0], b11 = base[1][1];
	float b30 = base[3][0], b31 = base[3][1];
	float x0 = b00 * lx0 + b10 * ly0 + b30;
	float y0 = b01 * lx0 + b11 * ly0 + b31;
	float x1 = b00 * lx1 + b10 * ly0 + b30;
	float y1 = b01 * lx1 + b11 * ly0 + b31;
	float x2 = b00 * lx0 + b10 * ly1 + b30;
	float y2 = b01 * lx0 + b11 * ly1 + b31;
	float x3 = b00 * lx1 + b10 * ly1 + b30;
	float y3 = b01 * lx1 + b11 * ly1 + b31;

	float q_min_x = min(min(x0, x1), min(x2, x3));
	float q_max_x = max(max(x0, x1), max(x2, x3));
	float q_min_y = min(min(y0, y1), min(y2, y3));
	float q_max_y = max(max(y0, y1), max(y2, y3));
	if (q_max_x <= 0.0f || q_min_x >= (float)config.view_width ||
			q_max_y <= 0.0f || q_min_y >= (float)config.view_height)
		return;

	GLuint clip_tex = 0;
	vec4 *clip_inv = NULL;
	float clip_min_x, clip_max_x, clip_min_y, clip_max_y;
	bool has_clipper = get_alpha_clipper_info(alpha_clipper, &clip_tex, &clip_inv,
			&clip_min_x, &clip_max_x, &clip_min_y, &clip_max_y);
	if (has_clipper) {
		if (q_max_x <= clip_min_x || q_min_x >= clip_max_x ||
				q_max_y <= clip_min_y || q_min_y >= clip_max_y)
			return;
	}

	bool want_blend = pass_flash_blend || !(texture->opaque && blend_rate >= 1.0f &&
			draw_filter == PARTS_DRAW_FILTER_NORMAL && !has_clipper);

	if (quad_batch.count > 0 && (
			quad_batch.tex != texture->handle ||
			quad_batch.draw_filter != draw_filter ||
			quad_batch.want_blend != want_blend ||
			quad_batch.has_clipper != has_clipper ||
			(has_clipper && (quad_batch.clip_tex != clip_tex ||
				quad_batch.clip_no != alpha_clipper ||
				quad_batch.clip_gen != parts_render_gen ||
				quad_batch.clip_ctx != parts_current)))) {
		flush_quad_batch();
	}

	if (quad_batch.count == 0) {
		quad_batch.tex = texture->handle;
		quad_batch.draw_filter = draw_filter;
		quad_batch.want_blend = want_blend;
		quad_batch.has_clipper = has_clipper;
		if (has_clipper) {
			quad_batch.clip_tex = clip_tex;
			quad_batch.clip_no = alpha_clipper;
			quad_batch.clip_gen = parts_render_gen;
			quad_batch.clip_ctx = parts_current;
			memcpy(quad_batch.clip_inv, clip_inv, sizeof(mat4));
		}
	}

	struct parts_quad_vertex *v = &quad_batch.verts[quad_batch.count * 4];
	v[0] = (struct parts_quad_vertex){
		{ x0, y0 }, { u0, v0 }, blend_rate,
		{ add_color[0], add_color[1], add_color[2] },
		{ multiply_color[0], multiply_color[1], multiply_color[2] }
	};
	v[1] = (struct parts_quad_vertex){
		{ x1, y1 }, { u1, v0 }, blend_rate,
		{ add_color[0], add_color[1], add_color[2] },
		{ multiply_color[0], multiply_color[1], multiply_color[2] }
	};
	v[2] = (struct parts_quad_vertex){
		{ x2, y2 }, { u0, v1 }, blend_rate,
		{ add_color[0], add_color[1], add_color[2] },
		{ multiply_color[0], multiply_color[1], multiply_color[2] }
	};
	v[3] = (struct parts_quad_vertex){
		{ x3, y3 }, { u1, v1 }, blend_rate,
		{ add_color[0], add_color[1], add_color[2] },
		{ multiply_color[0], multiply_color[1], multiply_color[2] }
	};
	quad_batch.count++;
	if (quad_batch.count == PARTS_QUAD_BATCH_CAP)
		flush_quad_batch();
}

static void parts_render_text(struct parts *parts, struct parts_text *t,
		struct parts_message_window *message)
{
	if (!t->nr_lines)
		return;
	vec3 add_color;
	parts_get_effective_add_color(parts, add_color);
	vec3 multiply_color = {
		parts->global.multiply_color.r / 255.0f,
		parts->global.multiply_color.g / 255.0f,
		parts->global.multiply_color.b / 255.0f,
	};
	float blend_rate = parts->global.alpha / 255.0;
	int alpha_clipper = parts_get_effective_alpha_clipper(parts);

	mat4 base;
	parts_world_matrix(parts, base);
	if (!message && !parts->widget && parts->component_type != 4)
		parts_ensure_mixed_char_run_display();
	if (!message && !parts->widget && parts->component_type != 4 &&
			(parts_get_modifier_font_scale() != 100 || gfx_get_letter_spacing_pct() != 100
				|| gfx_get_line_spacing_pct() != 100)) {
		parts_ensure_font_scale_layout();
		if (parts->font_scale_layout_gen == parts_get_text_layout_gen()) {
			if (parts->font_scale_offset.x != 0.0f || parts->font_scale_offset.y != 0.0f) {
				glm_translate(base, (vec3){
					parts->font_scale_offset.x,
					parts->font_scale_offset.y,
					0.0f
				});
			}
			if (parts->font_scale_fit_x < 0.999f || parts->font_scale_fit_y < 0.999f) {
				glm_scale(base, (vec3){
					parts->font_scale_fit_x,
					parts->font_scale_fit_y,
					1.0f
				});
			}
		}
	}
	bool any_edge = false;
	for (unsigned i = 0; i < t->nr_lines && !any_edge; i++) {
		struct parts_text_line *line = &t->lines[i];
		for (int j = 0; j < line->nr_chars; j++) {
			if (line->chars[j].t_edge.handle) {
				any_edge = true;
				break;
			}
		}
	}

	bool auto_pass = !parts_pass_active;
	if (auto_pass)
		parts_render_pass_begin();

	bool use_quad_batch = quad_shader.program != 0;

	for (int pass = any_edge ? 0 : 1; pass < 2; pass++) {
		int x = t->common.origin_offset.x;
		int y = t->common.origin_offset.y;
		for (unsigned i = 0; i < t->nr_lines; i++) {
			struct parts_text_line *line = &t->lines[i];
			for (int j = 0; j < line->nr_chars; j++) {
				struct parts_text_char *ch = &line->chars[j];
				Texture *tex = (pass == 0) ? &ch->t_edge : &ch->t;
				if (!tex->handle || !gfx_remap_texture(tex) || !tex->handle || tex->w <= 0 || tex->h <= 0) {
					x += ch->advance;
					continue;
				}
				Rectangle tile = (pass == 0) ? ch->t_edge_rect : ch->t_rect;
				if (tile.w <= 0 || tile.h <= 0)
					tile = (Rectangle){ 0, 0, tex->w, tex->h };

				float alpha = blend_rate;
				if (message && !message->fixed) {
					double time = message->elapsed - ch->fade_start;
					alpha *= time < 0 ? 0 : ch->fade_time > 0 ? min(1., time / ch->fade_time) : 1.;
				}
				int draw_x = x - ch->pad.x;
				int draw_y = y - ch->pad.y;
				Rectangle r = { 0, 0, tile.w, tile.h };
				if (message) {
					Rectangle a = message->text_area;
					if (a.h > 0 && (parts_get_modifier_font_scale() > 100 || gfx_get_line_spacing_pct() > 100)) {
						int bg_avail = parts->states[0].common.h - message->text_area.y;
						if (bg_avail > a.h)
							a.h = bg_avail;
					}
					a.x += parts->states[0].common.origin_offset.x;
					a.y += parts->states[0].common.origin_offset.y;
					if (a.w > 0) {
						int ax0 = a.x - ch->pad.x;
						int ax1 = a.x + a.w + ch->pad.x;
						r.x = max(0, ax0 - draw_x);
						r.w = min(tile.w, ax1 - draw_x) - r.x;
					}
					if (a.h > 0) {
						int ay0 = a.y - ch->pad.y;
						int ay1 = a.y + a.h + ch->pad.y;
						r.y = max(0, ay0 - draw_y);
						r.h = min(tile.h, ay1 - draw_y) - r.y;
					}
				}
				if (alpha > 0.0f && r.w > 0 && r.h > 0) {
					int sx0 = max(0, tile.x + r.x);
					int sy0 = max(0, tile.y + r.y);
					int sx1 = min(tex->w, tile.x + r.x + r.w);
					int sy1 = min(tex->h, tile.y + r.y + r.h);
					if (sx1 > sx0 && sy1 > sy0) {
						if (use_quad_batch) {
							float lx0 = (float)(draw_x + (sx0 - tile.x));
							float ly0 = (float)(draw_y + (sy0 - tile.y));
							float lx1 = (float)(draw_x + (sx1 - tile.x));
							float ly1 = (float)(draw_y + (sy1 - tile.y));
							float u0 = (float)sx0 / (float)tex->w;
							float v0 = (float)sy0 / (float)tex->h;
							float u1 = (float)sx1 / (float)tex->w;
							float v1 = (float)sy1 / (float)tex->h;
							quad_batch_push_affine(tex, base, lx0, ly0, lx1, ly1,
									u0, v0, u1, v1, alpha, add_color, multiply_color,
									PARTS_DRAW_FILTER_NORMAL, alpha_clipper);
						} else {
							Rectangle atlas_r = { sx0, sy0, sx1 - sx0, sy1 - sy0 };
							int origin_x = draw_x - tile.x;
							int origin_y = draw_y - tile.y;
							mat4 mw_transform;
							for (int row = 0; row < 4; row++) {
								float b0 = base[0][row];
								float b1 = base[1][row];
								mw_transform[0][row] = tex->w * b0;
								mw_transform[1][row] = tex->h * b1;
								mw_transform[2][row] = base[2][row];
								mw_transform[3][row] = base[3][row] + origin_x * b0 + origin_y * b1;
							}
							parts_render_texture(tex, mw_transform, &atlas_r, alpha, add_color,
									multiply_color, 0, alpha_clipper);
						}
					}
				}
				x += ch->advance;
			}
			x = t->common.origin_offset.x;
			y += gfx_scale_line_pitch((float)line->height + line->line_space);
		}
	}

	if (auto_pass)
		parts_render_pass_end();
}

static void parts_render_cg(struct parts *parts, struct parts_common *common)
{
	mat4 mw_transform;
	parts_world_matrix(parts, mw_transform);
	glm_translate(mw_transform, (vec3){ common->origin_offset.x, common->origin_offset.y, 0 });
	glm_scale(mw_transform, (vec3){ common->w, common->h, 1.0f });

	Rectangle r = common->surface_area;
	if (!r.w && !r.h) {
		r = (Rectangle) { 0, 0, common->texture.w, common->texture.h };
	}

	vec3 add_color;
	parts_get_effective_add_color(parts, add_color);
	vec3 multiply_color = {
		parts->global.multiply_color.r / 255.0f,
		parts->global.multiply_color.g / 255.0f,
		parts->global.multiply_color.b / 255.0f,
	};
	parts_render_texture_deform(&common->texture, mw_transform, &r, parts->sprite_deform, parts->global.alpha / 255.0, add_color, multiply_color, parts->draw_filter, parts_get_effective_alpha_clipper(parts));
}

struct emitter_render_ud {
	struct parts_flat *f;
	mat4 transform;       // root * base * layer for this emitter+birth_frame
	float parent_alpha;
	vec2 align;
	int alpha_clipper;
	int draw_filter;
	vec3 add_color;
	vec3 mul_color;
};

static void resolve_flat_cg_draw_tex(struct parts_flat *f, int cg_idx,
		Texture *out_tex, Rectangle *out_sub)
{
	Texture *tex = &f->textures[cg_idx];
	*out_tex = *tex;
	*out_sub = (Rectangle){ 0, 0, tex->w, tex->h };
	if (!f->asset || !f->asset->base_atlas_idx || !f->asset->base_rects
			|| (f->owns_texture && f->owns_texture[cg_idx]))
		return;
	int src_idx = cg_idx;
	if (f->proxy_cg_names && f->proxy_cg_names[cg_idx]) {
		int resolved = parts_flat_find_library(f->flat, f->proxy_cg_names[cg_idx]->text);
		if (resolved >= 0 && (size_t)resolved < f->asset->nr_libraries)
			src_idx = resolved;
	}
	if ((size_t)src_idx >= f->asset->nr_libraries)
		return;
	int aidx = f->asset->base_atlas_idx[src_idx];
	if (aidx < 0 || (size_t)aidx >= f->asset->nr_talt_atlases)
		return;
	Texture *atlas = &f->asset->talt_atlases[aidx];
	if (gfx_remap_texture(tex)) {
		atlas->handle = tex->handle;
		atlas->ctx_gen = tex->ctx_gen;
	}
	*out_tex = (Texture){
		.handle = tex->handle,
		.w = atlas->w,
		.h = atlas->h,
		.opaque = tex->opaque,
		.ctx_gen = tex->ctx_gen,
	};
	*out_sub = f->asset->base_rects[src_idx];
}

static void render_emitter_particle_cb(const struct flat_emitter_particle *p,
		void *ud)
{
	struct emitter_render_ud *d = ud;
	if (p->cg_lib_idx < 0 || (size_t)p->cg_lib_idx >= d->f->nr_libraries)
		return;
	Texture draw_tex;
	Rectangle sub;
	resolve_flat_cg_draw_tex(d->f, p->cg_lib_idx, &draw_tex, &sub);
	if (!draw_tex.handle || sub.w <= 0 || sub.h <= 0)
		return;

	mat4 m = GLM_MAT4_IDENTITY_INIT;
	glm_translate(m, (vec3){ p->pos[0], p->pos[1], 0 });
	if (p->rot[2] != 0)
		glm_rotate_z(m, glm_rad(p->rot[2]), m);
	if (p->rot[0] != 0)
		glm_rotate_x(m, glm_rad(-p->rot[0]), m);
	if (p->rot[1] != 0)
		glm_rotate_y(m, glm_rad(p->rot[1]), m);
	glm_scale(m, (vec3){ p->scale[0], p->scale[1], 1.0f });
	glm_translate(m, (vec3){ -d->align[0], -d->align[1], 0 });

	// Bring particle into screen space, then kill the Z-output row so
	// clip_z stays at the near plane.
	glm_mat4_mul(d->transform, m, m);
	m[0][2] = m[1][2] = m[2][2] = m[3][2] = 0.0f;
	if (sub.x || sub.y)
		glm_translate(m, (vec3){ -(float)sub.x, -(float)sub.y, 0.0f });
	glm_scale(m, (vec3){ (float)draw_tex.w, (float)draw_tex.h, 1.0f });

	float blend_rate = d->parent_alpha * p->fade_alpha;
	parts_render_texture(&draw_tex, m, &sub, blend_rate,
			d->add_color, d->mul_color, d->draw_filter, d->alpha_clipper);
}

static void render_flat_emitter(struct parts *parts, struct parts_flat *f,
		int emitter_lib_idx, int tl_idx, int local, int frame_count,
		const struct flat_timeline *timeline,
		struct flat_layer_state *state,
		mat4 root, float parent_alpha,
		struct flat_key_stack *key_stack)
{
	vec2 align;
	if (!parts_flat_emitter_get_align_offset(f, emitter_lib_idx, align))
		return;

	struct flat_emitter *em = &f->flat->libraries[emitter_lib_idx].emitter;
	int active_frames = max(1, frame_count - em->particle_lifetime + 1);
	float parts_alpha = parts->global.alpha / 255.0f;

	mat4 current_base;
	parts_flat_build_emitter_base_matrix(em, key_stack, current_base);

	int min_birth = max(0, local - em->particle_lifetime + 1);
	int max_birth = min(active_frames - 1, local);
	// Retain only live birth positions, rather than growing a history for
	// every frame of long animations.
	for (struct flat_emitter_birth **at = &state->emitter_births; *at;) {
		struct flat_emitter_birth *birth = *at;
		if ((birth->timeline == timeline || birth->timeline_idx == tl_idx)
				&& (birth->frame < min_birth || birth->frame > local)) {
			*at = birth->next;
			free(birth);
		} else {
			at = &birth->next;
		}
	}
	for (int birth_frame = min_birth; birth_frame <= max_birth; birth_frame++) {
		int age = local - birth_frame;
		for (unsigned instance = 0; instance < parts_flat_key_count(timeline, birth_frame); instance++) {

		// Color, opacity and inherited scale/rotation follow the current key.
		// Position tracking is independent: 0 = FLAT-local origin, 1 = current
		// emitter position, 2 = emitter position when the particle was born.
		const struct flat_key_data_graphic *birth_key = parts_flat_key(timeline, birth_frame, instance);
		const struct flat_key_data_graphic *key = parts_flat_key(timeline, local, instance);
		if (!key)
			continue;

		bool need_birth_record = (em->pos_track_mode == 2)
				|| (key_stack->count > 0 && em->parent_key_mode == 2);
		struct flat_emitter_birth *birth = parts_flat_get_emitter_birth(
				state, timeline, tl_idx, birth_frame, instance, need_birth_record);
		if (birth && !birth->has_ancestor_keys && key_stack->count > 0) {
			birth->ancestor_count = key_stack->count;
			for (int d = 0; d < key_stack->count; d++) {
				const struct flat_key_data_graphic *ak = NULL;
				const struct flat_timeline *atl = key_stack->timelines[d];
				if (atl && atl->frame_count > 0) {
					int anc_local = key_stack->locals[d] - age;
					anc_local = min(max(0, anc_local), (int)atl->frame_count - 1);
					ak = parts_flat_key(atl, anc_local, key_stack->instances[d]);
				}
				birth->ancestor_keys[d] = ak ? *ak : *key_stack->keys[d];
			}
			birth->has_ancestor_keys = true;
		}

		mat4 base;
		if (em->parent_key_mode == 2 && birth && birth->has_ancestor_keys) {
			struct flat_key_stack birth_stack = { .count = birth->ancestor_count };
			for (int d = 0; d < birth->ancestor_count; d++)
				birth_stack.keys[d] = &birth->ancestor_keys[d];
			parts_flat_build_emitter_base_matrix(em, &birth_stack, base);
		} else {
			glm_mat4_copy(current_base, base);
		}

		float layer_alpha = parent_alpha * key->alpha / 255.0f;

		struct flat_emitter_layer_effective eff;
		parts_flat_emitter_resolve_layer(em, key,
				parts_alpha, layer_alpha, &eff);
		if (em->pos_track_mode == 2 && birth_key) {
			eff.pos[0] = birth_key->pos_x;
			eff.pos[1] = birth_key->pos_y;
		}

		// Build the layer matrix with the selected position and the current
		// key's remaining properties, filtered by the inherit_* flags.
		mat4 layer_m;
		parts_flat_build_layer_matrix(key, eff.pos,
				eff.use_rotation, eff.use_scale, eff.use_origin,
				eff.reverse_lr, eff.reverse_tb,
				layer_m);

		struct emitter_render_ud ud = {
			.f = f,
			.parent_alpha = eff.alpha,
			.alpha_clipper = parts_get_effective_alpha_clipper(parts),
			.draw_filter = eff.draw_filter,
		};
		glm_vec2_copy(align, ud.align);
		glm_vec3_copy(eff.add_color, ud.add_color);
		glm_vec3_copy(eff.mul_color, ud.mul_color);
		glm_mat4_mul(base, layer_m, ud.transform);
		if (em->pos_track_mode == 0) {
			ud.transform[3][0] = 0;
			ud.transform[3][1] = 0;
			ud.transform[3][2] = 0;
		}
		// Tracking must not discard the owning Parts placement/origin offset.
		glm_mat4_mul(root, ud.transform, ud.transform);
		if (em->pos_track_mode == 2 && birth) {
			if (!birth->has_position) {
				if (key_stack->count > 0 && birth->has_ancestor_keys && em->parent_key_mode != 2) {
					struct flat_key_stack birth_stack = { .count = birth->ancestor_count };
					for (int d = 0; d < birth->ancestor_count; d++)
						birth_stack.keys[d] = &birth->ancestor_keys[d];
					mat4 birth_base, birth_transform;
					parts_flat_build_emitter_base_matrix(em, &birth_stack, birth_base);
					glm_mat4_mul(birth_base, layer_m, birth_transform);
					glm_mat4_mul(root, birth_transform, birth_transform);
					glm_vec3_copy(birth_transform[3], birth->position);
				} else {
					glm_vec3_copy(ud.transform[3], birth->position);
				}
				birth->has_position = true;
			}
			glm_vec3_copy(birth->position, ud.transform[3]);
		}
		parts_flat_foreach_emitter_particle(f, emitter_lib_idx, timeline, instance,
				birth_frame, age, frame_count,
				render_emitter_particle_cb, &ud);
		}
	}
}

struct flat_draw_ctx {
	mat4 matrix;
	float alpha;
	vec3 add_color;
	vec3 mul_color;
	int draw_filter;
	bool rgb_scene;
};

static struct flat_regions *flat_cg_regions(struct parts_flat *f, int i, const Texture *texture)
{
	struct parts_flat_asset *asset = f->asset;
	if (!asset || !asset->regions || (size_t)i >= asset->nr_libraries || !asset->regions[i] ||
			(f->owns_texture && f->owns_texture[i]) || (f->proxy_cg_names && f->proxy_cg_names[i]))
		return NULL;
	const Texture *base = &asset->base_textures[i];
	if (texture->opaque || texture->handle != base->handle || texture->ctx_gen != base->ctx_gen ||
			texture->w != base->w || texture->h != base->h)
		return NULL;
	return asset->regions[i];
}

static void render_flat_layer(struct parts *parts, struct parts_flat *f,
		struct flat_layer_state *state,
		struct flat_timeline *timelines, size_t nr_timelines,
		const int *timeline_lib_idx,
		struct flat_draw_ctx *ctx, mat4 root,
		struct flat_key_stack *key_stack);

static void render_flat_cg(struct parts *parts, struct parts_flat *f, int cg_idx,
		const struct flat_key_data_graphic *key, struct flat_draw_ctx *ctx)
{
	Texture draw_tex;
	Rectangle sub;
	resolve_flat_cg_draw_tex(f, cg_idx, &draw_tex, &sub);
	if (!draw_tex.handle || sub.w <= 0 || sub.h <= 0)
		return;

	mat4 render_m;
	glm_mat4_copy(ctx->matrix, render_m);
	// uk2 is the texture anchor in the 1..9 grid, independent of explicit origin.
	if (key->uk2 >= 1 && key->uk2 <= 9) {
		int width = key->area_width > 0 ? key->area_width : sub.w;
		int height = key->area_height > 0 ? key->area_height : sub.h;
		int anchor = key->uk2 - 1;
		glm_translate(render_m, (vec3){-(anchor % 3) * width / 2.0f,
				-(anchor / 3) * height / 2.0f, 0});
	}
	// Kill the Z-output row to pin clip_z at the near plane, avoiding
	// near/far clipping of 3D-rotated sprites.
	render_m[0][2] = render_m[1][2] = render_m[2][2] = render_m[3][2] = 0.0f;

	Rectangle local_rect;
	if (key->area_width && key->area_height) {
		local_rect = (Rectangle){ key->area_x, key->area_y, key->area_width, key->area_height };
	} else {
		local_rect = (Rectangle){ 0, 0, sub.w, sub.h };
	}
	int lx0 = max(0, local_rect.x);
	int ly0 = max(0, local_rect.y);
	int lx1 = min(sub.w, local_rect.x + local_rect.w);
	int ly1 = min(sub.h, local_rect.y + local_rect.h);
	if (lx1 <= lx0 || ly1 <= ly0)
		return;

	// area_x/area_y select a sub-rectangle of the sprite (and sub.x/sub.y
	// locate the sprite inside a shared TALT atlas), without shifting the
	// on-screen position.
	glm_translate(render_m, (vec3){ -(float)(key->area_x + sub.x), -(float)(key->area_y + sub.y), 0.0f });
	glm_scale(render_m, (vec3){ (float)draw_tex.w, (float)draw_tex.h, 1.0f });

	Rectangle atlas_rect = { sub.x + lx0, sub.y + ly0, lx1 - lx0, ly1 - ly0 };
	// Only the scene's RGB target may omit alpha-zero fragments. An
	// offscreen RGBA target can still need the source alpha written.
	int clipper = parts_get_effective_alpha_clipper(parts);
	struct flat_regions *regions = ctx->rgb_scene ? flat_cg_regions(f, cg_idx, &draw_tex) : NULL;
	if (regions && !clipper && ctx->draw_filter == PARTS_DRAW_FILTER_NORMAL &&
			!atlas_rect.x && !atlas_rect.y && atlas_rect.w == draw_tex.w && atlas_rect.h == draw_tex.h &&
			render_m[0][1] == 0 && render_m[1][0] == 0 &&
			fabsf(render_m[0][0]) == draw_tex.w && fabsf(render_m[1][1]) == draw_tex.h) {
		for (int i = 0; i < regions->count; i++)
			parts_render_texture(&draw_tex, render_m, &regions->rects[i], ctx->alpha,
					ctx->add_color, ctx->mul_color, ctx->draw_filter, 0);
		return;
	}
	parts_render_texture(&draw_tex, render_m, &atlas_rect, ctx->alpha, ctx->add_color, ctx->mul_color,
			ctx->draw_filter, clipper);
}

static void render_flat_item(struct parts *parts, struct parts_flat *f,
		int lib_idx, struct flat_layer_state *state, size_t tl_idx,
		struct flat_timeline *tl, int local,
		const struct flat_key_data_graphic *key,
		struct flat_draw_ctx *parent, mat4 root,
		struct flat_key_stack *key_stack)
{
	if (lib_idx < 0 || (size_t)lib_idx >= f->flat->nr_libraries)
		return;

	struct flat_library *lib = &f->flat->libraries[lib_idx];
	mat4 layer_m;
	vec2 pos = { key->pos_x, key->pos_y };
	parts_flat_build_layer_matrix(key, pos,
			true, true, true,
			key->reverse_lr, key->reverse_tb,
			layer_m);

	struct flat_draw_ctx ctx;
	ctx.rgb_scene = parent->rgb_scene;
	glm_mat4_mul(parent->matrix, layer_m, ctx.matrix);
	ctx.alpha = parent->alpha * key->alpha / 255.0f;
	vec3 key_add = { key->add_r / 255.0f, key->add_g / 255.0f, key->add_b / 255.0f };
	vec3 key_mul = { key->mul_r / 255.0f, key->mul_g / 255.0f, key->mul_b / 255.0f };
	glm_vec3_add(parent->add_color, key_add, ctx.add_color);
	glm_vec3_mul(parent->mul_color, key_mul, ctx.mul_color);
	ctx.draw_filter = key->draw_filter != PARTS_DRAW_FILTER_NORMAL
			? key->draw_filter : parent->draw_filter;

	switch (lib->type) {
	case FLAT_LIB_CG:
		render_flat_cg(parts, f, lib_idx, key, &ctx);
		break;
	case FLAT_LIB_TIMELINE: {
		struct flat_layer_state *child = state->children[tl_idx];
		if (child && key_stack->count < FLAT_MAX_ANCESTOR_DEPTH) {
			int d = key_stack->count++;
			key_stack->keys[d] = key;
			key_stack->timelines[d] = tl;
			key_stack->locals[d] = local;
			key_stack->instances[d] = 0;
			const int *child_lib_idx = (f->asset && f->asset->lib_timeline_lib_idx
					&& (size_t)lib_idx < f->asset->nr_libraries)
					? f->asset->lib_timeline_lib_idx[lib_idx] : NULL;
			render_flat_layer(parts, f, child,
					lib->timeline.timelines, lib->timeline.nr_timelines,
					child_lib_idx, &ctx, root, key_stack);
			key_stack->count--;
		}
		break;
	}
	case FLAT_LIB_STOP_MOTION: {
		int cg_idx = parts_flat_stop_motion_get_cg_lib(f, lib_idx, local);
		if (cg_idx >= 0 && (size_t)cg_idx < f->nr_libraries)
			render_flat_cg(parts, f, cg_idx, key, &ctx);
		break;
	}
	case FLAT_LIB_EMITTER:
		// cannot happen, handled above
		break;
	case FLAT_LIB_MEMORY:
		// not implemented
		break;
	}
}

static void render_flat_layer(struct parts *parts, struct parts_flat *f,
		struct flat_layer_state *state,
		struct flat_timeline *timelines, size_t nr_timelines,
		const int *timeline_lib_idx,
		struct flat_draw_ctx *ctx, mat4 root,
		struct flat_key_stack *key_stack)
{
	if (state->current_frame < state->last_rendered_frame)
		parts_flat_clear_emitter_births(state);
	state->last_rendered_frame = state->current_frame;
	// reverse order for correct z-ordering
	for (size_t i = nr_timelines; i-- > 0;) {
		if (state->disabled_timelines && i < state->nr_timelines && state->disabled_timelines[i])
			continue;
		struct flat_timeline *tl = &timelines[i];
		if (tl->type != FLAT_TIMELINE_GRAPHIC)
			continue;
		int local = state->current_frame - tl->begin_frame;
		if (local < 0 || local >= tl->frame_count)
			continue;

		int lib_idx = timeline_lib_idx
				? timeline_lib_idx[i]
				: parts_flat_find_library(f->flat, tl->library_name->text);
		if (lib_idx < 0)
			continue;
		if (f->flat->libraries[lib_idx].type == FLAT_LIB_EMITTER) {
			render_flat_emitter(parts, f, lib_idx, (int)i, local, tl->frame_count, tl, state,
					root, ctx->alpha, key_stack);
			continue;
		}
		for (unsigned instance = 0; instance < parts_flat_key_count(tl, local); instance++)
			render_flat_item(parts, f, lib_idx, state, i, tl, local, parts_flat_key(tl, local, instance),
					ctx, root, key_stack);
	}
}

static void parts_render_flat_target(struct parts *parts, struct parts_flat *f, bool rgb_scene)
{
	if (!f->flat || !f->root_state)
		return;

	struct flat_draw_ctx ctx;
	parts_world_matrix(parts, ctx.matrix);
	glm_translate(ctx.matrix, (vec3){f->common.origin_offset.x, f->common.origin_offset.y, 0});
	ctx.alpha = parts->global.alpha / 255.0f;
	parts_get_effective_add_color(parts, ctx.add_color);
	ctx.mul_color[0] = parts->global.multiply_color.r / 255.0f;
	ctx.mul_color[1] = parts->global.multiply_color.g / 255.0f;
	ctx.mul_color[2] = parts->global.multiply_color.b / 255.0f;
	ctx.draw_filter = parts->draw_filter;

	bool auto_pass = !parts_pass_active;
	if (auto_pass)
		parts_render_pass_begin();
	in_flat_render = true;
	flat_batch.active = parts_shader.supports_instances;
	ctx.rgb_scene = rgb_scene && flat_batch.active && !pass_flash_blend;
	struct flat_key_stack key_stack = { .count = 0 };
	render_flat_layer(parts, f, f->root_state,
			f->flat->timelines, f->flat->nr_timelines,
			f->asset ? f->asset->root_timeline_lib_idx : NULL,
			&ctx, ctx.matrix, &key_stack);
	flush_flat_batch();
	flat_batch.active = false;
	in_flat_render = false;
	if (auto_pass)
		parts_render_pass_end();
}

static void parts_render_flat(struct parts *parts, struct parts_flat *f)
{
	parts_render_flat_target(parts, f, false);
}

static void parts_render_3dlayer(struct parts *parts, struct parts_3dlayer *l)
{
	if (l->sprite_no < 0)
		return;
	if (l->plugin >= 0) {
		struct RE_plugin *p = RE_get_plugin(l->plugin);
		if (p && p->suspended)
			return;
	}
	struct sact_sprite *sp = sact_try_get_sprite(l->sprite_no);
	if (!sp)
		return;
	bool resume_pass = parts_render_pass_suspend();
	struct texture *tex = sprite_get_texture(sp);
	parts_render_pass_resume(resume_pass);
	if (!tex || !tex->handle)
		return;
	// The bound sprite's texture is recreated by RE_set_viewport, so
	// refresh the parts_common's view of it each frame, and apply the
	// viewport offset set on the backing sprite via RE_set_viewport.
	l->common.texture = *tex;
	l->common.w = tex->w;
	l->common.h = tex->h;
	struct parts_common common = l->common;
	common.origin_offset.x += sp->rect.x;
	common.origin_offset.y += sp->rect.y;
	parts_render_cg(parts, &common);
}

static void parts_render_flash_shape(struct parts *parts, struct parts_flash *f, struct parts_flash_object *obj, struct swf_tag_define_shape *tag)
{
	struct texture *src = ht_get_int(f->bitmaps, tag->fill_style.bitmap_id, NULL);
	if (!src) {
		WARNING("undefined bitmap id %d", tag->fill_style.bitmap_id);
		return;
	}

	mat4 mw_transform = GLM_MAT4_IDENTITY_INIT;
	glm_translate(mw_transform, (vec3) { parts->global.pos.x, parts->global.pos.y, 0 });
	glm_rotate_z(mw_transform, parts->local.rotation.z, mw_transform);
	glm_scale(mw_transform, (vec3){ parts->global.scale.x, parts->global.scale.y, 1.0 });
	glm_translate(mw_transform, (vec3){ f->common.origin_offset.x, f->common.origin_offset.y, 0 });

	glm_mul(mw_transform, obj->matrix, mw_transform);

	glm_translate(mw_transform, (vec3){
		twips_to_float(tag->bounds.x_min),
		twips_to_float(tag->bounds.y_min),
		0});
	glm_scale(mw_transform, (vec3){
		twips_to_float(tag->bounds.x_max - tag->bounds.x_min),
		twips_to_float(tag->bounds.y_max - tag->bounds.y_min),
		1.0});

	Rectangle r = { 0, 0, src->w, src->h };

	float blend_rate = (parts->global.alpha / 255.0f) * fixed16_to_float(obj->color_transform.mult_terms[3]);
	vec3 add_color = {
		(parts->global.add_color.r + obj->color_transform.add_terms[0]) / 255.0f,
		(parts->global.add_color.g + obj->color_transform.add_terms[1]) / 255.0f,
		(parts->global.add_color.b + obj->color_transform.add_terms[2]) / 255.0f
	};
	vec3 multiply_color = {
		(parts->global.multiply_color.r / 255.0f) * fixed16_to_float(obj->color_transform.mult_terms[0]),
		(parts->global.multiply_color.g / 255.0f) * fixed16_to_float(obj->color_transform.mult_terms[1]),
		(parts->global.multiply_color.b / 255.0f) * fixed16_to_float(obj->color_transform.mult_terms[2])
	};
	parts_render_texture(src, mw_transform, &r, blend_rate, add_color, multiply_color, 0, parts_get_effective_alpha_clipper(parts));
}

static void parts_render_flash_sprite(struct parts *parts, struct parts_flash *f, struct parts_flash_object *obj, struct swf_tag_define_sprite *tag)
{
	struct parts_flash_object *obj2 = ht_get_int(f->sprites, tag->sprite_id, NULL);
	if (!obj2)
		return;  // sprite has no visual elements.

	struct swf_tag *child = ht_get_int(f->dictionary, obj2->character_id, NULL);
	if (!child) {
		WARNING("character %d is not defined", obj2->character_id);
		return;
	}
	if (child->type != TAG_DEFINE_SHAPE) {
		WARNING("unexpected child type %d", child->type);
		return;
	}

	struct parts_flash_object transform;
	glm_mul(obj->matrix, obj2->matrix, transform.matrix);
	for (int i = 0; i < 4; i++) {
		transform.color_transform.add_terms[i] =
			obj->color_transform.add_terms[i] + obj2->color_transform.add_terms[i];
	}
	for (int i = 0; i < 4; i++) {
		transform.color_transform.mult_terms[i] =
			fixed16_mul(obj->color_transform.mult_terms[i], obj2->color_transform.mult_terms[i]);
	}
	parts_render_flash_shape(parts, f, &transform, (struct swf_tag_define_shape*)child);
}

static void parts_render_flash(struct parts *parts, struct parts_flash *f)
{
	flush_quad_batch();
	if (parts_pass_active)
		restore_parts_shader_state();
	struct parts_flash_object *obj;
	TAILQ_FOREACH(obj, &f->display_list, entry) {
		struct swf_tag *tag = ht_get_int(f->dictionary, obj->character_id, NULL);
		if (!tag) {
			WARNING("character %d is not defined", obj->character_id);
			continue;
		}
		if (parts_pass_active && (pass_draw_filter != PARTS_DRAW_FILTER_NORMAL ||
				pass_blend_filter != PARTS_DRAW_FILTER_NORMAL)) {
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
			glUniform1i(parts_shader.draw_filter, PARTS_DRAW_FILTER_NORMAL);
			pass_blend_filter = PARTS_DRAW_FILTER_NORMAL;
			pass_draw_filter = PARTS_DRAW_FILTER_NORMAL;
		}
		// set blend mode
		pass_flash_blend = false;
		switch (obj->blend_mode) {
		case PARTS_FLASH_BLEND_MULTIPLY:
			glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
			pass_flash_blend = true;
			break;
		case PARTS_FLASH_BLEND_SCREEN:
			glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
			pass_flash_blend = true;
			break;
		case PARTS_FLASH_BLEND_ADD:
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
			pass_flash_blend = true;
			break;
		default:
			break;
		}
		// render object
		switch (tag->type) {
		case TAG_DEFINE_SHAPE:
			parts_render_flash_shape(parts, f, obj, (struct swf_tag_define_shape*)tag);
			break;
		case TAG_DEFINE_SPRITE:
			parts_render_flash_sprite(parts, f, obj, (struct swf_tag_define_sprite*)tag);
			break;
		default:
			WARNING("unknown tag %d", tag->type);
			break;
		}
		pass_flash_blend = false;
		if (parts_pass_active) {
			if (!pass_blend_enabled) {
				glEnable(GL_BLEND);
				pass_blend_enabled = true;
			}
			pass_blend_filter = PARTS_DRAW_FILTER_NORMAL;
			pass_draw_filter = PARTS_DRAW_FILTER_NORMAL;
			glUniform1i(parts_shader.draw_filter, PARTS_DRAW_FILTER_NORMAL);
		}
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
		glActiveTexture(GL_TEXTURE0);
	}
}

bool parts_cg_on_screen(struct parts *parts, struct parts_common *common)
{
	if (!parts || !common || common->w <= 0 || common->h <= 0 || parts->global.alpha <= 0)
		return false;

	mat4 mw_transform;
	parts_world_matrix(parts, mw_transform);
	glm_translate(mw_transform, (vec3){ common->origin_offset.x, common->origin_offset.y, 0 });
	glm_scale(mw_transform, (vec3){ common->w, common->h, 1.0f });

	Rectangle r = common->surface_area;
	if (!r.w && !r.h) {
		r = (Rectangle){ 0, 0, common->w, common->h };
	}

	mat4 sub_mw;
	vec4 uv_rect;
	if (!crop_quad_transform(mw_transform, common->w, common->h, &r, sub_mw, uv_rect))
		return false;

	float q_min_x, q_max_x, q_min_y, q_max_y;
	quad_screen_aabb(sub_mw, &q_min_x, &q_max_x, &q_min_y, &q_max_y);
	if (q_max_x <= 0.0f || q_min_x >= (float)config.view_width ||
			q_max_y <= 0.0f || q_min_y >= (float)config.view_height)
		return false;

	int alpha_clipper = parts_get_effective_alpha_clipper(parts);
	if (alpha_clipper > 0) {
		float clip_min_x, clip_max_x, clip_min_y, clip_max_y;
		if (get_alpha_clipper_info(alpha_clipper, NULL, NULL,
				&clip_min_x, &clip_max_x, &clip_min_y, &clip_max_y)) {
			if (q_max_x <= clip_min_x || q_min_x >= clip_max_x ||
					q_max_y <= clip_min_y || q_min_y >= clip_max_y)
				return false;
		}
	}
	return true;
}

bool parts_sprite_is_fullscreen_opaque(struct sprite *sp)
{
	if (!sp || sp->render != parts_sprite_render)
		return false;
	struct parts *parts = (struct parts *)sp;
	if (parts->textures_suspended || !parts_is_visible(parts))
		return false;
	if (parts->scrollbar || parts->message_box)
		return false;
	if (parts->component_type == 1 && parts->widget)
		return false;
	if (parts->global.alpha < 255 || parts->draw_filter != PARTS_DRAW_FILTER_NORMAL)
		return false;
	if ((parts->message_box || parts_has_message_window_effect_link(parts)) &&
			parts_message_window_alpha_rate < 1.0f)
		return false;
	if (parts_get_effective_alpha_clipper(parts) > 0)
		return false;

	struct parts_state *state = parts_display_state(parts);
	if (state->type == PARTS_CG || state->type == PARTS_ANIMATION ||
			state->type == PARTS_CONSTRUCTION_PROCESS) {
		struct parts_common *common = &state->common;
		if (!common->texture.handle || !common->texture.opaque ||
				common->w <= 0 || common->h <= 0)
			return false;
		if (common->surface_area.w || common->surface_area.h || parts->sprite_deform != 0)
			return false;
		mat4 m;
		parts_world_matrix(parts, m);
		if (m[0][1] != 0.0f || m[1][0] != 0.0f || m[0][0] <= 0.0f || m[1][1] <= 0.0f)
			return false;
		float x0 = m[3][0] + m[0][0] * common->origin_offset.x;
		float y0 = m[3][1] + m[1][1] * common->origin_offset.y;
		float x1 = x0 + m[0][0] * common->w;
		float y1 = y0 + m[1][1] * common->h;
		return x0 <= 0.0f && y0 <= 0.0f &&
			x1 >= (float)config.view_width && y1 >= (float)config.view_height;
	}

	if (state->type == PARTS_FLAT && state->flat.flat && state->flat.root_state) {
		struct parts_flat *f = &state->flat;
		mat4 root_m;
		parts_world_matrix(parts, root_m);
		glm_translate(root_m, (vec3){ f->common.origin_offset.x, f->common.origin_offset.y, 0 });
		if (root_m[0][1] != 0.0f || root_m[1][0] != 0.0f ||
				root_m[0][0] <= 0.0f || root_m[1][1] <= 0.0f)
			return false;

		for (size_t i = f->flat->nr_timelines; i-- > 0;) {
			if (f->root_state->disabled_timelines && i < f->root_state->nr_timelines &&
					f->root_state->disabled_timelines[i])
				continue;
			struct flat_timeline *tl = &f->flat->timelines[i];
			if (tl->type != FLAT_TIMELINE_GRAPHIC)
				continue;
			int local = f->root_state->current_frame - tl->begin_frame;
			if (local < 0 || local >= tl->frame_count || parts_flat_key_count(tl, local) == 0)
				continue;
			const struct flat_key_data_graphic *key = parts_flat_key(tl, local, 0);
			if (!key || key->alpha < 255 || key->draw_filter != PARTS_DRAW_FILTER_NORMAL ||
					key->reverse_lr || key->reverse_tb ||
					key->area_width != 0 || key->area_height != 0)
				continue;
			int lib_idx = (f->asset && f->asset->root_timeline_lib_idx && f->asset->flat == f->flat)
				? f->asset->root_timeline_lib_idx[i]
				: parts_flat_find_library(f->flat, tl->library_name->text);
			if (lib_idx < 0 || (size_t)lib_idx >= f->nr_libraries)
				continue;
			if (f->flat->libraries[lib_idx].type == FLAT_LIB_STOP_MOTION) {
				lib_idx = parts_flat_stop_motion_get_cg_lib(f, lib_idx, local);
				if (lib_idx < 0 || (size_t)lib_idx >= f->nr_libraries)
					continue;
			} else if (f->flat->libraries[lib_idx].type != FLAT_LIB_CG) {
				continue;
			}
			Texture *tex = &f->textures[lib_idx];
			if (!tex->handle || !tex->opaque || tex->w <= 0 || tex->h <= 0)
				continue;

			mat4 layer_m, render_m;
			vec2 pos = { key->pos_x, key->pos_y };
			parts_flat_build_layer_matrix(key, pos, true, true, true, false, false, layer_m);
			glm_mat4_mul(root_m, layer_m, render_m);
			if (key->uk2 >= 1 && key->uk2 <= 9) {
				int anchor = key->uk2 - 1;
				glm_translate(render_m, (vec3){ -(anchor % 3) * tex->w / 2.0f,
						-(anchor / 3) * tex->h / 2.0f, 0 });
			}
			render_m[0][2] = render_m[1][2] = render_m[2][2] = render_m[3][2] = 0.0f;
			glm_translate(render_m, (vec3){ -(float)key->area_x, -(float)key->area_y, 0.0f });
			glm_scale(render_m, (vec3){ tex->w, tex->h, 1.0f });
			if (render_m[0][1] == 0.0f && render_m[1][0] == 0.0f &&
					render_m[0][0] >= (float)config.view_width &&
					render_m[1][1] >= (float)config.view_height &&
					render_m[3][0] <= 0.0f && render_m[3][1] <= 0.0f &&
					render_m[3][0] + render_m[0][0] >= (float)config.view_width &&
					render_m[3][1] + render_m[1][1] >= (float)config.view_height) {
				return true;
			}
		}
	}
	return false;
}

static void parts_render_state(struct parts *parts, struct parts_state *state, bool rgb_scene)
{
	switch (state->type) {
	case PARTS_UNINITIALIZED:
	case PARTS_RECT_DETECTION:
	case PARTS_LAYOUT_BOX:
		break;
	case PARTS_CONSTRUCTION_PROCESS:
		if (state->cproc.needs_build && !parts->textures_suspended) {
			if (!parts_cg_on_screen(parts, &state->common))
				break;
			parts_build_construction_process(parts, &state->cproc);
		}
		if (state->cproc.single_char_valid)
			parts_ensure_mixed_char_run_display();
		if (state->common.texture.handle)
			parts_render_cg(parts, &state->common);
		break;
	case PARTS_CG:
	case PARTS_ANIMATION:
	case PARTS_NUMERAL:
	case PARTS_HGAUGE:
	case PARTS_VGAUGE:
	case PARTS_MOVIE:
		if (state->common.texture.handle)
			parts_render_cg(parts, &state->common);
		break;
	case PARTS_TEXT:
		parts_render_text(parts, &state->text, NULL);
		break;
	case PARTS_FLASH:
		parts_render_flash(parts, &state->flash);
		break;
	case PARTS_FLAT:
		if (rgb_scene)
			parts_render_flat_target(parts, &state->flat, true);
		else
			parts_render_flat(parts, &state->flat);
		break;
	case PARTS_3DLAYER:
		parts_render_3dlayer(parts, &state->layer3d);
		break;
	}
}

static void parts_render_message_key(struct parts *parts)
{
	struct parts_message_window *w = parts->message_box;
	if (!w->key_show) return;
	Point saved_offset = w->key_wait.common.origin_offset;
	w->key_wait.common.origin_offset.x = parts->states[0].common.origin_offset.x + w->key_x;
	w->key_wait.common.origin_offset.y = parts->states[0].common.origin_offset.y + w->key_y;
	parts_render_state(parts, &w->key_wait, false);
	w->key_wait.common.origin_offset = saved_offset;
}

static void parts_render_scrollbar(struct parts *parts)
{
	struct parts_scrollbar *s = parts->scrollbar;
	Rectangle rects[4] = {0};
	parts_scrollbar_rects(parts, rects);
	bool custom_scale = parts_get_modifier_scrollbar_scale() != 100;
	const int order[] = {3, 0, 1, 2};
	for (int i = 0; i < 4; i++) {
		int piece = order[i], index = parts_scrollbar_skin_state(s, piece);
		Rectangle rect = rects[piece];
		if (rect.w <= 0 || rect.h <= 0 || (piece == 2 && !parts_scrollbar_range(s))) continue;
		struct parts_state *state = &s->skins[piece][index];
		int skin_w = (state->type == PARTS_FLAT && state->flat.flat && state->flat.flat->hdr.width > 0)
			? state->flat.flat->hdr.width : state->common.w;
		int skin_h = (state->type == PARTS_FLAT && state->flat.flat && state->flat.flat->hdr.height > 0)
			? state->flat.flat->hdr.height : state->common.h;
		if (skin_w <= 0 || skin_h <= 0) continue;
		Point saved_offset = state->common.origin_offset;
		Rectangle saved_area = state->common.surface_area;
		struct parts proxy = *parts;
		proxy.parent = parts;
		proxy.position_is_ratio = false;
		memset(proxy.scroll_links, 0, sizeof(proxy.scroll_links));
		proxy.local.pos = (SDL_FPoint){rect.x + parts->states[0].common.origin_offset.x,
			rect.y + parts->states[0].common.origin_offset.y};
		proxy.local.rotation.x = proxy.local.rotation.y = proxy.local.rotation.z = 0;
		if (!s->loaded[piece][index]) {
			proxy.local.scale.x = (float)rect.w / skin_w;
			proxy.local.scale.y = (float)rect.h / skin_h;
		} else if (!custom_scale) {
			proxy.local.scale.x = 1.f;
			proxy.local.scale.y = 1.f;
			if (piece == 3 && state->type == PARTS_CG) {
				// Sys43 clips a background skin to the track; it does not stretch it.
				state->common.surface_area = (Rectangle){0, 0,
					min(rect.w, state->common.w), min(rect.h, state->common.h)};
			}
		} else if (piece == 3 && state->type == PARTS_CG) {
			if (!s->horizontal) {
				proxy.local.scale.x = (float)rect.w / skin_w;
				if (state->common.h >= rect.h) {
					proxy.local.scale.y = 1.f;
					state->common.surface_area = (Rectangle){0, 0, state->common.w, rect.h};
				} else {
					proxy.local.scale.y = (float)rect.h / skin_h;
				}
			} else {
				proxy.local.scale.y = (float)rect.h / skin_h;
				if (state->common.w >= rect.w) {
					proxy.local.scale.x = 1.f;
					state->common.surface_area = (Rectangle){0, 0, rect.w, state->common.h};
				} else {
					proxy.local.scale.x = (float)rect.w / skin_w;
				}
			}
		} else {
			proxy.local.scale.x = (float)rect.w / skin_w;
			proxy.local.scale.y = (float)rect.h / skin_h;
		}
		state->common.origin_offset = (Point){0, 0};
		parts_render_state(&proxy, state, false);
		state->common.origin_offset = saved_offset;
		state->common.surface_area = saved_area;
	}
}

static bool place_button_label(struct parts_text *label, struct parts_text_line *line,
		Rectangle area, Point origin)
{
	if (area.w <= 0 || area.h <= 0 || !label->nr_lines)
		return false;
	unsigned first = 0;
	while (first < label->nr_lines && !label->lines[first].nr_chars)
		first++;
	if (first != label->nr_lines - 1)
		return false;
	*line = label->lines[first];
	while (line->nr_chars && (!strcmp(line->chars->ch, " ")
			|| !strcmp(line->chars->ch, sys4_text_is_gbk ? "\xa1\xa1" : "\x81\x40"))) {
		line->width -= line->chars->advance;
		line->nr_chars--;
		line->chars++;
	}
	if (!line->nr_chars)
		return false;
	label->lines = line;
	label->nr_lines = 1;
	label->common.origin_offset.x = origin.x + area.x + (area.w - (int)ceilf(line->width)) / 2;
	label->common.origin_offset.y = origin.y + area.y + (area.h - (int)line->height) / 2;
	return true;
}

static void parts_render_target(struct parts *parts, bool rgb_scene)
{
	if (parts->textures_suspended || !parts_is_visible(parts))
		return;
	if (parts->message_box) {
		struct parts_state *state = parts_display_state(parts);
		struct parts_message_window *w = parts->message_box;
		struct parts_params saved_global = parts->global;
		if (!w->active) {
			parts->global.multiply_color.r = parts->global.multiply_color.r * min(255, max(0, w->inactive_color[0])) / 255;
			parts->global.multiply_color.g = parts->global.multiply_color.g * min(255, max(0, w->inactive_color[1])) / 255;
			parts->global.multiply_color.b = parts->global.multiply_color.b * min(255, max(0, w->inactive_color[2])) / 255;
		}
		if (w->key_z < 0) parts_render_message_key(parts);
		struct parts_params fg_global = parts->global;
		apply_message_window_effect(&parts->global);
		if (parts->global.alpha > 0)
			parts_render_state(parts, state, rgb_scene);
		parts->global = fg_global;
		struct parts_text label = w->label.text;
		int mode = w->text_origin >= 1 && w->text_origin <= 9 ? w->text_origin - 1 : 0;
		label.common.origin_offset.x = state->common.origin_offset.x + w->text_area.x
			+ (w->text_area.w - label.common.w) * (mode % 3) / 2;
		label.common.origin_offset.y = state->common.origin_offset.y + w->text_area.y
			+ (w->text_area.h - label.common.h) * (mode / 3) / 2;
		parts_render_text(parts, &label, w);
		if (w->key_z >= 0) parts_render_message_key(parts);
		parts->global = saved_global;
		return;
	}
	bool effect_link = parts_has_message_window_effect_link(parts);
	struct parts_params saved_global = parts->global;
	if (effect_link) {
		apply_message_window_effect(&parts->global);
		if (parts->global.alpha == 0) {
			parts->global = saved_global;
			return;
		}
	}
	if (parts->scrollbar) {
		parts_render_scrollbar(parts);
		if (effect_link)
			parts->global = saved_global;
		return;
	}
	struct parts_state *state = parts_display_state(parts);
	struct parts_common *label_box = &state->common;
	int label_width = state->common.w, label_height = state->common.h;
	bool restore_checkbox_offset = false;
	Point saved_checkbox_offset = {0};
	if (parts->component_type == 1 && parts->widget) {
		struct parts_widget *w = parts->widget;
		struct parts_state *normal = w->enabled ? &parts->states[parts->state] : &w->disabled;
		label_box = &normal->common;
		parts_widget_get_size(parts, &label_width, &label_height);
		saved_checkbox_offset = state->common.origin_offset;
		state->common.origin_offset = normal->common.origin_offset;
		state->common.origin_offset.y += (label_height - state->common.h) / 2;
		restore_checkbox_offset = true;
	}
	parts_render_state(parts, state, rgb_scene);
	if (restore_checkbox_offset)
		state->common.origin_offset = saved_checkbox_offset;
	if (parts->component_type == 4 && parts->text_box_text->size && !parts->text_box_label) {
		bool resume_pass = parts_render_pass_suspend();
		parts_text_box_set_display(parts, NULL);
		parts_render_pass_resume(resume_pass);
	}
	if (parts->component_type == 4 && parts->text_box_label) {
		struct parts_text label = parts->text_box_label->text;
		label.common.origin_offset.x = label_box->origin_offset.x + 3;
		label.common.origin_offset.y = label_box->origin_offset.y + (label_height - label.common.h) / 2;
		parts_render_text(parts, &label, NULL);
	}
	if (parts->widget && parts->widget->text->size) {
		struct parts_widget *w = parts->widget;
		bool has_skin = w->cg_name->size || w->flat_name->size
			|| (parts->component_type == 1 && (w->override_cg[w->checked]->size || w->override_flat[w->checked]->size));
		if (parts->component_type == 0 || !w->button_mode || !has_skin) {
			struct parts_text label = w->label.text;
			int mode = w->text_origin >= 1 && w->text_origin <= 9 ? w->text_origin - 1 : 4;
			label.common.origin_offset.x = label_box->origin_offset.x
				+ (parts->component_type == 1 && !w->button_mode ? label_box->w
					: (label_width - label.common.w) * (mode % 3) / 2);
			label.common.origin_offset.y = label_box->origin_offset.y
				+ (label_height - label.common.h) * (mode / 3) / 2;
			struct parts_text_line line;
			if (game_okusama && parts->component_type == 0)
				place_button_label(&label, &line, w->label_area, label_box->origin_offset);
			parts_render_text(parts, &label, NULL);
		}
	}
	if (effect_link)
		parts->global = saved_global;
}

void parts_render(struct parts *parts)
{
	parts_render_target(parts, false);
}

void parts_render_family(struct parts *parts)
{
	parts_render(parts);

	struct parts *child;
	PARTS_FOREACH_CHILD(child, parts) {
		parts_render_family(child);
	}
}

void parts_engine_render(possibly_unused struct sprite *_)
{
	parts_list_ensure_sorted(parts_current);
	struct parts *parts;
	PARTS_LIST_FOREACH(parts) {
		parts_render(parts);
	}
}

void parts_sprite_render(struct sprite *sp)
{
	// Only scene_render invokes the sprite callback on the main RGB surface.
	parts_render_target((struct parts*)sp, true);
}

static bool pe_dirty = false;

void parts_render_end_session(void)
{
	pe_dirty = false;
	free(fs_scratch_items);
	fs_scratch_items = NULL;
	fs_scratch_items_cap = 0;
	free(fs_scratch_runs);
	fs_scratch_runs = NULL;
	fs_scratch_runs_cap = 0;
	free(fs_scratch_out_x);
	fs_scratch_out_x = NULL;
	free(fs_scratch_out_y);
	fs_scratch_out_y = NULL;
	fs_scratch_out_cap = 0;
	free(mixed_scratch_items);
	mixed_scratch_items = NULL;
	mixed_scratch_items_cap = 0;
	free(mixed_scratch_runs);
	mixed_scratch_runs = NULL;
	mixed_scratch_runs_cap = 0;
	mixed_display_layout_gen = 0;
	mixed_display_layout_ctx = NULL;
}

bool parts_is_dirty(void)
{
	return pe_dirty;
}

void parts_render_update(void)
{
	if (pe_dirty) {
		scene_dirty();
		pe_dirty = false;
	}
}

void parts_engine_dirty(void)
{
	pe_dirty = true;
	parts_render_gen++;
	parts_text_layout_dirty();
}

void parts_engine_clean(void)
{
	pe_dirty = false;
}

void parts_dirty(struct parts *parts)
{
	pe_dirty = true;
	parts_render_gen++;
	if (parts) {
		parts_mark_transform_dirty(parts);
		if (parts_subtree_has_text(parts))
			parts_text_layout_dirty();
	} else {
		parts_text_layout_dirty();
	}
}

static void parts_render_load_shader(void)
{
	gfx_load_shader(&parts_shader.shader, "shaders/parts.v.glsl", "shaders/parts.f.glsl");
	parts_shader.uv_rect = glGetUniformLocation(parts_shader.shader.program, "uv_rect");
	parts_shader.blend_rate = glGetUniformLocation(parts_shader.shader.program, "blend_rate");
	parts_shader.add_color = glGetUniformLocation(parts_shader.shader.program, "add_color");
	parts_shader.multiply_color = glGetUniformLocation(parts_shader.shader.program, "multiply_color");
	parts_shader.draw_filter = glGetUniformLocation(parts_shader.shader.program, "draw_filter");
	parts_shader.use_clipper = glGetUniformLocation(parts_shader.shader.program, "use_clipper");
	parts_shader.clipper_tex = glGetUniformLocation(parts_shader.shader.program, "clipper_tex");
	parts_shader.inv_clipper_transform = glGetUniformLocation(parts_shader.shader.program, "inv_clipper_transform");
	// Older external shader packs only accept single-quad uniforms.
	char last[32];
	snprintf(last, sizeof(last), "world_transform[%d]", FLAT_BATCH_CAPACITY - 1);
	parts_shader.supports_instances = GFX_UNIFORM_VALID(glGetUniformLocation(parts_shader.shader.program, last));
}

static void parts_render_load_quad_shader(void)
{
	static const char *const attribs[] = {
		"a_pos", "a_uv", "a_alpha", "a_add", "a_mul",
	};
	memset(&quad_shader, 0, sizeof(quad_shader));
	quad_shader.program = gfx_load_inline_shader(
			"parts_quad", quad_vs_src, quad_fs_src, attribs, 5);
	if (!quad_shader.program)
		return;
	quad_shader.view_transform = glGetUniformLocation(quad_shader.program, "view_transform");
	quad_shader.inv_clipper_transform = glGetUniformLocation(quad_shader.program, "inv_clipper_transform");
	quad_shader.tex = glGetUniformLocation(quad_shader.program, "tex");
	quad_shader.draw_filter = glGetUniformLocation(quad_shader.program, "draw_filter");
	quad_shader.use_clipper = glGetUniformLocation(quad_shader.program, "use_clipper");
	quad_shader.clipper_tex = glGetUniformLocation(quad_shader.program, "clipper_tex");

	uint16_t indices[PARTS_QUAD_BATCH_CAP * 6];
	for (int i = 0; i < PARTS_QUAD_BATCH_CAP; i++) {
		uint16_t base = (uint16_t)(i * 4);
		indices[i * 6 + 0] = base + 0;
		indices[i * 6 + 1] = base + 1;
		indices[i * 6 + 2] = base + 3;
		indices[i * 6 + 3] = base + 0;
		indices[i * 6 + 4] = base + 3;
		indices[i * 6 + 5] = base + 2;
	}

	glGenBuffers(1, &quad_shader.ebo);
	glGenVertexArrays(PARTS_QUAD_VBO_RING_SIZE, quad_shader.vaos);
	glGenBuffers(PARTS_QUAD_VBO_RING_SIZE, quad_shader.vbos);

	for (int r = 0; r < PARTS_QUAD_VBO_RING_SIZE; r++) {
		glBindVertexArray(quad_shader.vaos[r]);
		glBindBuffer(GL_ARRAY_BUFFER, quad_shader.vbos[r]);
		glBufferData(GL_ARRAY_BUFFER, sizeof(quad_batch.verts), NULL, GL_STREAM_DRAW);

		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(struct parts_quad_vertex),
				(void *)offsetof(struct parts_quad_vertex, pos));
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(struct parts_quad_vertex),
				(void *)offsetof(struct parts_quad_vertex, uv));
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(struct parts_quad_vertex),
				(void *)offsetof(struct parts_quad_vertex, alpha));
		glEnableVertexAttribArray(3);
		glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(struct parts_quad_vertex),
				(void *)offsetof(struct parts_quad_vertex, add));
		glEnableVertexAttribArray(4);
		glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(struct parts_quad_vertex),
				(void *)offsetof(struct parts_quad_vertex, mul));

		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_shader.ebo);
		if (r == 0)
			glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
	}

	quad_shader.vao = quad_shader.vaos[0];
	quad_shader.vbo = quad_shader.vbos[0];
	quad_shader.vbo_ring_idx = 0;

	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void parts_render_on_gl_reset(possibly_unused void *user)
{
	parts_pass_active = false;
	pass_using_quad_shader = false;
	quad_shader_view_dirty = true;
	in_flat_render = false;
	flat_batch.count = 0;
	flat_batch.active = false;
	quad_batch.count = 0;
	pass_tex0 = 0;
	pass_tex1 = 0;
	pass_blend_filter = -1;
	pass_draw_filter = -1;
	pass_use_clipper = -1;
	pass_clip_no = 0;
	pass_clip_gen = 0;
	pass_clip_ctx = NULL;
	quad_shader_draw_filter = -1;
	quad_shader_use_clipper = -1;
	quad_shader_clip_no = 0;
	quad_shader_clip_gen = 0;
	quad_shader_clip_ctx = NULL;
	font_scale_layout_gen = 0;
	font_scale_layout_ctx = NULL;
	font_scale_layout_pct = 100;
	font_scale_layout_letter_spacing = 100;
	font_scale_layout_line_spacing = 100;
	font_scale_layout_overflow_guard = 1;
	mixed_display_layout_gen = 0;
	mixed_display_layout_ctx = NULL;
	parts_render_load_shader();
	parts_render_load_quad_shader();
	parts_dirty(NULL);
}

void parts_render_init(void)
{
	parts_pass_active = false;
	parts_render_on_gl_reset(NULL);
	gfx_register_reset_callback(parts_render_on_gl_reset, NULL);
}
