/* Copyright (C) 2022 kichikuou <KichikuouChrome@gmail.com>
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

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/hashtable.h"

#include "gfx/shader_cache.h"
#include "3d_internal.h"
#include "asset_manager.h"
#include "reign.h"
#include "sact.h"
#include "vm.h"

// TODO: Respect RE_plugin.shadow_map_resolution_level
#define SHADOW_WIDTH 512
#define SHADOW_HEIGHT 512

enum {
	COLOR_TEXTURE_UNIT,
	SPECULAR_TEXTURE_UNIT,
	ALPHA_TEXTURE_UNIT,
	LIGHT_TEXTURE_UNIT,
	NORMAL_TEXTURE_UNIT,
	SHADOW_TEXTURE_UNIT,
	BLEND_TEXTURE_UNIT,
	BONE_TEXTURE_UNIT,
};

_Static_assert(BONE_TEXTURE_UNIT + 1 == RE_NR_TEXTURE_UNITS,
		"RE_NR_TEXTURE_UNITS must match texture unit enum");

enum {
	DIFFUSE_EMISSIVE = 0,
	DIFFUSE_NORMAL = 1,
	DIFFUSE_LIGHT_MAP = 2,
	DIFFUSE_ENV_MAP = 3,
};

enum {
	ALPHA_BLEND = 0,
	ALPHA_TEST = 1,
	ALPHA_MAP_BLEND = 2,
	ALPHA_MAP_TEST = 3,
};

enum draw_phase {
	DRAW_OPAQUE,
	DRAW_TRANSPARENT,
};

// Sort entry for per-object ordering (reused across frames).
struct s3de_obj_sort_key {
	float key;
	int idx;
};

static struct s3de_obj_sort_key *s3de_sort_keys = NULL;
static int s3de_sort_keys_cap = 0;
static int active_re_renderers = 0;

static GLuint load_shader_ex(const char *vertex_shader_path, const char *fragment_shader_path,
		enum RE_plugin_version version, const char *extra_fs_defines)
{
	static const struct gfx_shader_attrib reign_attribs[] = {
		{ VATTR_POS, "vertex_pos" },
		{ VATTR_NORMAL, "vertex_normal" },
		{ VATTR_UV, "vertex_uv" },
		{ VATTR_BONE_INDEX, "vertex_bone_index" },
		{ VATTR_BONE_WEIGHT, "vertex_bone_weight" },
		{ VATTR_LIGHT_UV, "vertex_light_uv" },
		{ VATTR_COLOR, "vertex_color" },
		{ VATTR_TANGENT, "vertex_tangent" },
		{ VATTR_BLEND_WEIGHT, "vertex_blend_weight" },
		{ VATTR_BLEND_UV, "vertex_blend_uv" },
	};
	const size_t nr_reign_attribs = sizeof(reign_attribs) / sizeof(reign_attribs[0]);

	char vs_defines[256];
	snprintf(vs_defines, sizeof(vs_defines),
			 "#define REIGN_ENGINE %d\n"
			 "#define TAPIR_ENGINE %d\n"
			 "#define SEAL_ENGINE %d\n"
			 "#define ENGINE %d\n",
			 RE_REIGN_PLUGIN,
			 RE_TAPIR_PLUGIN,
			 RE_SEAL_PLUGIN,
			 version);

	char fs_defines[320];
	snprintf(fs_defines, sizeof(fs_defines), "%s%s",
			 vs_defines, extra_fs_defines ? extra_fs_defines : "");

	GLuint program = 0;
	char cache_key[33] = { 0 };
	bool have_key = false;
	char *vs_body = NULL;
	char *fs_body = NULL;

	if (gfx_shader_cache_is_enabled()) {
		vs_body = gfx_read_shader_source(vertex_shader_path);
		if (!vs_body)
			ERROR("Failed to load shader file %s: %s", vertex_shader_path, strerror(errno));
		fs_body = gfx_read_shader_source(fragment_shader_path);
		if (!fs_body) {
			SDL_free(vs_body);
			ERROR("Failed to load shader file %s: %s", fragment_shader_path, strerror(errno));
		}
		const char *preamble = gfx_glsl_preamble();
		const char *vs_parts[3] = { preamble, vs_defines, vs_body };
		const char *fs_parts[3] = { preamble, fs_defines, fs_body };
		have_key = gfx_shader_cache_compute_key(
			vs_parts, 3, fs_parts, 3, reign_attribs, nr_reign_attribs, cache_key);
		if (have_key)
			program = gfx_shader_cache_load_program(cache_key);
	}

	if (!program) {
		program = glCreateProgram();
		GLuint vertex_shader = vs_body
			? gfx_compile_shader_source(vertex_shader_path, GL_VERTEX_SHADER, vs_defines, vs_body, false)
			: gfx_load_shader_file(vertex_shader_path, GL_VERTEX_SHADER, vs_defines);
		GLuint fragment_shader = fs_body
			? gfx_compile_shader_source(fragment_shader_path, GL_FRAGMENT_SHADER, fs_defines, fs_body, false)
			: gfx_load_shader_file(fragment_shader_path, GL_FRAGMENT_SHADER, fs_defines);

		glAttachShader(program, vertex_shader);
		glAttachShader(program, fragment_shader);

		// Bind vertex attributes to fixed locations, so that common VAO can be used
		// by multiple programs.
		for (size_t i = 0; i < nr_reign_attribs; i++)
			glBindAttribLocation(program, reign_attribs[i].index, reign_attribs[i].name);

		if (have_key)
			gfx_shader_cache_prepare_program(program);
		glLinkProgram(program);
		glDetachShader(program, vertex_shader);
		glDetachShader(program, fragment_shader);
		glDeleteShader(vertex_shader);
		glDeleteShader(fragment_shader);

		GLint link_success;
		glGetProgramiv(program, GL_LINK_STATUS, &link_success);
		if (!link_success) {
			GLint len;
			glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
			char *infolog = xmalloc(len + 1);
			glGetProgramInfoLog(program, len, NULL, infolog);
			SDL_free(vs_body);
			SDL_free(fs_body);
			ERROR("Failed to link shader %s, %s: %s", vertex_shader_path, fragment_shader_path, infolog);
		}
		if (have_key)
			gfx_shader_cache_store_program(cache_key, program);
	}

	SDL_free(vs_body);
	SDL_free(fs_body);

	GLint bone_texture = glGetUniformLocation(program, "bone_texture");
	if (GFX_UNIFORM_VALID(bone_texture)) {
		glUseProgram(program);
		glUniform1i(bone_texture, BONE_TEXTURE_UNIT);
		glUseProgram(0);
	}
	return program;
}

static GLuint load_shader(const char *vertex_shader_path, const char *fragment_shader_path, enum RE_plugin_version version)
{
	return load_shader_ex(vertex_shader_path, fragment_shader_path, version, NULL);
}

static void bind_bone_texture(GLuint texture)
{
	glActiveTexture(GL_TEXTURE0 + BONE_TEXTURE_UNIT);
	glBindTexture(GL_TEXTURE_2D, texture);
	glActiveTexture(GL_TEXTURE0);
}

static void init_shadow_renderer(struct shadow_renderer *sr, enum RE_plugin_version version)
{
	GLint orig_draw_fbo = 0, orig_read_fbo = 0;
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &orig_draw_fbo);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &orig_read_fbo);

	sr->program = load_shader("shaders/reign_shadow.v.glsl", "shaders/reign_shadow.f.glsl", version);
	sr->local_transform = glGetUniformLocation(sr->program, "local_transform");
	sr->view_transform = glGetUniformLocation(sr->program, "view_transform");
	sr->has_bones = glGetUniformLocation(sr->program, "has_bones");

	glGenFramebuffers(1, &sr->fbo);
	glGenTextures(1, &sr->texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, sr->texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, SHADOW_WIDTH, SHADOW_HEIGHT, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
	glBindTexture(GL_TEXTURE_2D, 0);

	glBindFramebuffer(GL_FRAMEBUFFER, sr->fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, sr->texture, 0);
	GLenum none = GL_NONE;
	glDrawBuffers(1, &none);
	glReadBuffer(GL_NONE);

	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)orig_draw_fbo);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)orig_read_fbo);
}

static void destroy_shadow_renderer(struct shadow_renderer *sr)
{
	glDeleteTextures(1, &sr->texture);
	glDeleteFramebuffers(1, &sr->fbo);
	glDeleteProgram(sr->program);
}

static void init_outline_renderer(struct outline_renderer *or, enum RE_plugin_version version)
{
	if (version < RE_TAPIR_PLUGIN) {
		or->program = 0;
		return;
	}
	or->program = load_shader("shaders/reign_outline.v.glsl", "shaders/reign_outline.f.glsl", version);
	or->local_transform = glGetUniformLocation(or->program, "local_transform");
	or->view_transform = glGetUniformLocation(or->program, "view_transform");
	or->proj_transform = glGetUniformLocation(or->program, "proj_transform");
	or->normal_transform = glGetUniformLocation(or->program, "normal_transform");
	or->has_bones = glGetUniformLocation(or->program, "has_bones");
	or->outline_color = glGetUniformLocation(or->program, "outline_color");
	or->outline_thickness = glGetUniformLocation(or->program, "outline_thickness");
}

static void destroy_outline_renderer(struct outline_renderer *or)
{
	if (or->program)
		glDeleteProgram(or->program);
}

static void init_billboard_unused_vertex_attrs(void)
{
	glDisableVertexAttribArray(VATTR_LIGHT_UV);
	glVertexAttrib2f(VATTR_LIGHT_UV, 0.0, 0.0);
	glDisableVertexAttribArray(VATTR_COLOR);
	glVertexAttrib4f(VATTR_COLOR, 1.0, 1.0, 1.0, 1.0);
	glDisableVertexAttribArray(VATTR_TANGENT);
	glVertexAttrib3f(VATTR_TANGENT, 1.0, 0.0, 0.0);
	glDisableVertexAttribArray(VATTR_BONE_INDEX);
#ifdef __vita__
	glVertexAttrib4f(VATTR_BONE_INDEX, 0.0f, 0.0f, 0.0f, 0.0f);
#else
	glVertexAttribI4i(VATTR_BONE_INDEX, 0, 0, 0, 0);
#endif
	glDisableVertexAttribArray(VATTR_BONE_WEIGHT);
	glVertexAttrib4f(VATTR_BONE_WEIGHT, 0.0, 0.0, 0.0, 0.0);
	glDisableVertexAttribArray(VATTR_BLEND_WEIGHT);
	glVertexAttrib1f(VATTR_BLEND_WEIGHT, 0.0);
	glDisableVertexAttribArray(VATTR_BLEND_UV);
	glVertexAttrib2f(VATTR_BLEND_UV, 0.0, 0.0);
}

static void init_billboard_mesh(struct RE_renderer *r)
{
	_Static_assert(sizeof(struct particle_batch_vertex) == 48,
			"particle_batch_vertex must be 48 bytes");
	_Static_assert(PARTICLE_BATCH_VBO_QUADS * 4 <= 65535,
			"particle batch ring buffer must fit in GLushort indices");

	GLushort *indices = xmalloc((size_t)PARTICLE_BATCH_VBO_QUADS * 6 * sizeof(GLushort));
	for (int k = 0; k < PARTICLE_BATCH_VBO_QUADS; k++) {
		GLushort base = (GLushort)(k * 4);
		// Match original GL_TRIANGLE_STRIP winding for vertices 0,1,2,3:
		// tri 0 = (0, 1, 2), tri 1 = (2, 1, 3).
		indices[k * 6 + 0] = (GLushort)(base + 0);
		indices[k * 6 + 1] = (GLushort)(base + 1);
		indices[k * 6 + 2] = (GLushort)(base + 2);
		indices[k * 6 + 3] = (GLushort)(base + 2);
		indices[k * 6 + 4] = (GLushort)(base + 1);
		indices[k * 6 + 5] = (GLushort)(base + 3);
	}

	glGenBuffers(1, &r->billboard_particle_attr_buffer);
	glGenBuffers(1, &r->billboard_particle_ebo);
	glGenBuffers(1, &r->billboard_instance_attr_buffer);

	glGenVertexArrays(1, &r->billboard_particle_vao);
	glBindVertexArray(r->billboard_particle_vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->billboard_particle_attr_buffer);
	glBufferData(GL_ARRAY_BUFFER,
			(GLsizeiptr)((size_t)PARTICLE_BATCH_VBO_QUADS * 4 * sizeof(struct particle_batch_vertex)),
			NULL, GL_STREAM_DRAW);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r->billboard_particle_ebo);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER,
			(GLsizeiptr)((size_t)PARTICLE_BATCH_VBO_QUADS * 6 * sizeof(GLushort)),
			indices, GL_STATIC_DRAW);
	free(indices);

	const GLsizei pstride = (GLsizei)sizeof(struct particle_batch_vertex);
	glEnableVertexAttribArray(VATTR_POS);
	glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, pstride,
			(const void *)offsetof(struct particle_batch_vertex, pos));
	glEnableVertexAttribArray(VATTR_NORMAL);
	glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, pstride,
			(const void *)offsetof(struct particle_batch_vertex, normal));
	glEnableVertexAttribArray(VATTR_UV);
	glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, pstride,
			(const void *)offsetof(struct particle_batch_vertex, uv));
	init_billboard_unused_vertex_attrs();
	glEnableVertexAttribArray(VATTR_COLOR);
	glVertexAttribPointer(VATTR_COLOR, 4, GL_FLOAT, GL_FALSE, pstride,
			(const void *)offsetof(struct particle_batch_vertex, color));

	glGenVertexArrays(1, &r->billboard_instance_vao);
	glBindVertexArray(r->billboard_instance_vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->billboard_instance_attr_buffer);
	glBufferData(GL_ARRAY_BUFFER, sizeof(GLfloat) * 4 * 8, NULL, GL_STREAM_DRAW);
	glEnableVertexAttribArray(VATTR_POS);
	glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, 32, (const void *)0);
	glEnableVertexAttribArray(VATTR_NORMAL);
	glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, 32, (const void *)12);
	glEnableVertexAttribArray(VATTR_UV);
	glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, 32, (const void *)24);
	init_billboard_unused_vertex_attrs();

	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	if (!r->particle_batch.vertices) {
		r->particle_batch.vertices = xmalloc(
				(size_t)PARTICLE_BATCH_MAX_QUADS * 4 * sizeof(struct particle_batch_vertex));
	}
	r->particle_batch.nr_quads = 0;
	r->particle_batch.vbo_quad_offset = 0;
	r->particle_batch.vbo_needs_orphan = false;
}

static void destroy_billboard_mesh(struct RE_renderer *r)
{
	glDeleteVertexArrays(1, &r->billboard_particle_vao);
	glDeleteVertexArrays(1, &r->billboard_instance_vao);
	glDeleteBuffers(1, &r->billboard_particle_attr_buffer);
	glDeleteBuffers(1, &r->billboard_particle_ebo);
	glDeleteBuffers(1, &r->billboard_instance_attr_buffer);
}

static void re_gl_state_reset(struct RE_renderer *r)
{
	memset(&r->gl_state, 0, sizeof(r->gl_state));
	r->gl_state.active_program = -1;
}

static void init_reign_program(struct reign_program *p, enum RE_plugin_version version, const char *extra_fs_defines)
{
	memset(p, 0, sizeof(*p));
	p->program = load_shader_ex("shaders/reign.v.glsl", "shaders/reign.f.glsl", version, extra_fs_defines);
	p->view_transform = glGetUniformLocation(p->program, "view_transform");
	p->texture = glGetUniformLocation(p->program, "tex");
	p->local_transform = glGetUniformLocation(p->program, "local_transform");
	p->proj_transform = glGetUniformLocation(p->program, "proj_transform");
	p->normal_transform = glGetUniformLocation(p->program, "normal_transform");
	p->alpha_mod = glGetUniformLocation(p->program, "alpha_mod");
	p->has_bones = glGetUniformLocation(p->program, "has_bones");
	p->global_ambient = glGetUniformLocation(p->program, "global_ambient");
	p->instance_ambient = glGetUniformLocation(p->program, "instance_ambient");
	p->diffuse_mod = glGetUniformLocation(p->program, "diffuse_mod");
	for (int i = 0; i < NR_DIR_LIGHTS; i++) {
		char buf[64];
		sprintf(buf, "dir_lights[%d].dir", i);
		p->dir_lights[i].dir = glGetUniformLocation(p->program, buf);
		sprintf(buf, "dir_lights[%d].diffuse", i);
		p->dir_lights[i].diffuse = glGetUniformLocation(p->program, buf);
		sprintf(buf, "dir_lights[%d].globe_diffuse", i);
		p->dir_lights[i].globe_diffuse = glGetUniformLocation(p->program, buf);
	}
	p->specular_light_dir = glGetUniformLocation(p->program, "specular_light_dir");
	p->specular_color = glGetUniformLocation(p->program, "specular_color");
	p->specular_shininess = glGetUniformLocation(p->program, "specular_shininess");
	p->use_specular_map = glGetUniformLocation(p->program, "use_specular_map");
	p->specular_texture = glGetUniformLocation(p->program, "specular_texture");
	p->rim_exponent = glGetUniformLocation(p->program, "rim_exponent");
	p->rim_color = glGetUniformLocation(p->program, "rim_color");
	p->camera_pos = glGetUniformLocation(p->program, "camera_pos");
	p->diffuse_type = glGetUniformLocation(p->program, "diffuse_type");
	p->light_texture = glGetUniformLocation(p->program, "light_texture");
	p->use_normal_map = glGetUniformLocation(p->program, "use_normal_map");
	p->normal_texture = glGetUniformLocation(p->program, "normal_texture");
	p->shadow_darkness = glGetUniformLocation(p->program, "shadow_darkness");
	p->shadow_transform = glGetUniformLocation(p->program, "shadow_transform");
	p->shadow_texture = glGetUniformLocation(p->program, "shadow_texture");
	p->shadow_bias = glGetUniformLocation(p->program, "shadow_bias");
	p->fog_type = glGetUniformLocation(p->program, "fog_type");
	p->fog_near = glGetUniformLocation(p->program, "fog_near");
	p->fog_far = glGetUniformLocation(p->program, "fog_far");
	p->fog_color = glGetUniformLocation(p->program, "fog_color");
	p->ls_params = glGetUniformLocation(p->program, "ls_params");
	p->ls_light_dir = glGetUniformLocation(p->program, "ls_light_dir");
	p->ls_light_color = glGetUniformLocation(p->program, "ls_light_color");
	p->ls_sun_color = glGetUniformLocation(p->program, "ls_sun_color");
	p->hemi_light_dir = glGetUniformLocation(p->program, "hemi_light_dir");
	p->hemi_sky_color = glGetUniformLocation(p->program, "hemi_sky_color");
	p->hemi_mid_color = glGetUniformLocation(p->program, "hemi_mid_color");
	p->hemi_ground_color = glGetUniformLocation(p->program, "hemi_ground_color");
	p->tonemap_param = glGetUniformLocation(p->program, "tonemap_param");
	p->tonemap_param2 = glGetUniformLocation(p->program, "tonemap_param2");
	p->tonemap_inv_white = glGetUniformLocation(p->program, "tonemap_inv_white");
	p->nolighting = glGetUniformLocation(p->program, "nolighting");
	p->grayscale_rate = glGetUniformLocation(p->program, "grayscale_rate");
	p->alpha_mode = glGetUniformLocation(p->program, "alpha_mode");
	p->alpha_texture = glGetUniformLocation(p->program, "alpha_texture");
	p->uv_scroll = glGetUniformLocation(p->program, "uv_scroll");
	p->uv_tiling = glGetUniformLocation(p->program, "uv_tiling");
	p->blend_tex = glGetUniformLocation(p->program, "blend_tex");
	p->use_blend_texture = glGetUniformLocation(p->program, "use_blend_texture");
	p->use_vertex_color = glGetUniformLocation(p->program, "use_vertex_color");

	glUseProgram(p->program);
	if (GFX_UNIFORM_VALID(p->texture)) glUniform1i(p->texture, COLOR_TEXTURE_UNIT);
	if (GFX_UNIFORM_VALID(p->specular_texture)) glUniform1i(p->specular_texture, SPECULAR_TEXTURE_UNIT);
	if (GFX_UNIFORM_VALID(p->alpha_texture)) glUniform1i(p->alpha_texture, ALPHA_TEXTURE_UNIT);
	if (GFX_UNIFORM_VALID(p->light_texture)) glUniform1i(p->light_texture, LIGHT_TEXTURE_UNIT);
	if (GFX_UNIFORM_VALID(p->normal_texture)) glUniform1i(p->normal_texture, NORMAL_TEXTURE_UNIT);
	if (GFX_UNIFORM_VALID(p->shadow_texture)) glUniform1i(p->shadow_texture, SHADOW_TEXTURE_UNIT);
	if (GFX_UNIFORM_VALID(p->blend_tex)) glUniform1i(p->blend_tex, BLEND_TEXTURE_UNIT);
	glUseProgram(0);
}

static void init_renderer_gl_resources(struct RE_renderer *r)
{
	init_reign_program(&r->programs[REIGN_PROG_DISCARD], r->version, NULL);
	init_reign_program(&r->programs[REIGN_PROG_NO_DISCARD], r->version, "#define NO_DISCARD 1\n");
	r->program = r->programs[REIGN_PROG_DISCARD].program;
	r->use_vertex_color = r->programs[REIGN_PROG_DISCARD].use_vertex_color;
	re_gl_state_reset(r);

	glGenRenderbuffers(1, &r->depth_buffer);

	init_shadow_renderer(&r->shadow, r->version);
	init_outline_renderer(&r->outline, r->version);
	init_billboard_mesh(r);
}

GLuint RE_create_texture_from_cg(struct cg *cg, GLint wrap, bool *has_alpha_out)
{
	GLuint texture;
	glGenTextures(1, &texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, cg->metrics.w, cg->metrics.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, cg->pixels);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
	glGenerateMipmap(GL_TEXTURE_2D);
	glBindTexture(GL_TEXTURE_2D, 0);
	if (has_alpha_out)
		*has_alpha_out = cg->metrics.has_alpha;
	return texture;
}

static struct billboard_texture *create_billboard_texture(struct cg *cg);

static void reload_billboard_texture_no_cb(struct ht_slot *slot, void *data)
{
	(void)data;
	struct billboard_texture *bt = slot->value;
	if (!bt)
		return;
	bt->texture = 0;
	struct cg *cg = asset_cg_load(slot->ikey);
	if (!cg)
		return;
	bt->texture = RE_create_texture_from_cg(cg, GL_CLAMP_TO_EDGE, &bt->has_alpha);
	cg_free(cg);
}

static void reload_billboard_texture_path_cb(struct ht_slot *slot, void *data)
{
	struct archive *aar = data;
	struct billboard_texture *bt = slot->value;
	if (!bt)
		return;
	bt->texture = 0;
	if (!aar || !slot->key)
		return;
	struct archive_data *dfile = archive_get_by_name(aar, slot->key);
	if (!dfile)
		return;
	struct cg *cg = cg_load_data(dfile);
	archive_free_data(dfile);
	if (!cg)
		return;
	bt->texture = RE_create_texture_from_cg(cg, GL_CLAMP_TO_EDGE, &bt->has_alpha);
	cg_free(cg);
}

void RE_renderer_reload_billboard_textures_by_path(struct RE_renderer *r, struct archive *aar)
{
	if (!r || !r->billboard_textures_by_path)
		return;
	ht_foreach(r->billboard_textures_by_path, reload_billboard_texture_path_cb, aar);
}

static void re_renderer_on_gl_reset(void *user)
{
	struct RE_renderer *r = user;
	if (!r)
		return;
	r->program = 0;
	r->use_vertex_color = -1;
	memset(r->programs, 0, sizeof(r->programs));
	re_gl_state_reset(r);
	r->fbo = 0;
	r->fbo_color_tex = 0;
	r->fbo_depth_rbo = 0;
	r->fbo_w = 0;
	r->fbo_h = 0;
	r->depth_buffer = 0;
	memset(&r->shadow, 0, sizeof(r->shadow));
	memset(&r->outline, 0, sizeof(r->outline));
	r->billboard_particle_vao = 0;
	r->billboard_particle_attr_buffer = 0;
	r->billboard_particle_ebo = 0;
	r->billboard_instance_vao = 0;
	r->billboard_instance_attr_buffer = 0;
	r->particle_batch.nr_quads = 0;
	r->particle_batch.vbo_quad_offset = 0;
	r->particle_batch.vbo_needs_orphan = true;
	init_renderer_gl_resources(r);
	if (r->viewport_width > 0 && r->viewport_height > 0)
		RE_renderer_set_viewport_size(r, r->viewport_width, r->viewport_height);
	if (r->billboard_textures_by_no)
		ht_foreach(r->billboard_textures_by_no, reload_billboard_texture_no_cb, NULL);
}

struct RE_renderer *RE_renderer_new(enum RE_plugin_version version)
{
	struct RE_renderer *r = xcalloc(1, sizeof(struct RE_renderer));
	active_re_renderers++;
	r->version = version;
	init_renderer_gl_resources(r);
	r->billboard_textures_by_no = ht_create(256);
	r->billboard_textures_by_path = ht_create(256);
	r->last_frame_timestamp = (uint32_t)vm_time();
	gfx_register_reset_callback(re_renderer_on_gl_reset, r);
	return r;
}

void RE_renderer_set_viewport_size(struct RE_renderer *r, int width, int height)
{
	r->viewport_width = width;
	r->viewport_height = height;
	r->fbo_w = 0;
	r->fbo_h = 0;
	glBindRenderbuffer(GL_RENDERBUFFER, r->depth_buffer);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
	glBindRenderbuffer(GL_RENDERBUFFER, 0);
}

static struct billboard_texture *create_billboard_texture(struct cg *cg)
{
	struct billboard_texture *bt = xcalloc(1, sizeof(struct billboard_texture));
	bt->texture = RE_create_texture_from_cg(cg, GL_CLAMP_TO_EDGE, &bt->has_alpha);
	return bt;
}

bool RE_renderer_load_billboard_texture_by_no(struct RE_renderer *r, int cg_no)
{
	if (ht_get_int(r->billboard_textures_by_no, cg_no, NULL))
		return true;

	struct cg *cg = asset_cg_load(cg_no);
	if (!cg)
		return false;

	ht_put_int(r->billboard_textures_by_no, cg_no, create_billboard_texture(cg));
	cg_free(cg);
	return true;
}

struct billboard_texture *RE_renderer_load_billboard_texture_by_path(struct RE_renderer *r, struct archive *aar, const char *path)
{
	struct billboard_texture *bt = ht_get(r->billboard_textures_by_path, path, NULL);
	if (bt)
		return bt;

	struct archive_data *dfile = archive_get_by_name(aar, path);
	if (!dfile)
		return NULL;
	struct cg *cg = cg_load_data(dfile);
	archive_free_data(dfile);
	if (!cg) {
		WARNING("cg_load_data failed: %s", path);
		return NULL;
	}

	bt = create_billboard_texture(cg);
	cg_free(cg);
	ht_put(r->billboard_textures_by_path, path, bt);
	return bt;
}

static void free_billboard_texture(void *value)
{
	struct billboard_texture *bt = value;
	glDeleteTextures(1, &bt->texture);
	free(bt);
}

void RE_renderer_free(struct RE_renderer *r)
{
	gfx_unregister_reset_callback(re_renderer_on_gl_reset, r);
	for (int i = 0; i < NR_REIGN_PROGRAMS; i++) {
		if (r->programs[i].program)
			glDeleteProgram(r->programs[i].program);
	}
	if (r->fbo)
		glDeleteFramebuffers(1, &r->fbo);
	glDeleteRenderbuffers(1, &r->depth_buffer);
	free(r->sorted_instances);
	ht_foreach_value(r->billboard_textures_by_no, free_billboard_texture);
	ht_free_int(r->billboard_textures_by_no);
	ht_foreach_value(r->billboard_textures_by_path, free_billboard_texture);
	ht_free(r->billboard_textures_by_path);
	destroy_billboard_mesh(r);
	free(r->particle_batch.vertices);
	destroy_shadow_renderer(&r->shadow);
	destroy_outline_renderer(&r->outline);
	free(r);
	if (active_re_renderers > 0 && --active_re_renderers == 0) {
		free(s3de_sort_keys);
		s3de_sort_keys = NULL;
		s3de_sort_keys_cap = 0;
	}
}

void RE_calc_view_matrix(struct RE_camera *camera, vec3 up, mat4 out)
{
	vec3 front = { 0.0, 0.0, -1.0 };
	vec3 euler;
	float *pos;
	if (camera->override_active) {
		euler[0] = glm_rad(camera->override_pitch);
		euler[1] = glm_rad(camera->override_yaw);
		euler[2] = glm_rad(camera->override_roll);
		pos = camera->override_pos;
	} else {
		euler[0] = glm_rad(camera->pitch + camera->quake_pitch);
		euler[1] = glm_rad(camera->yaw + camera->quake_yaw);
		euler[2] = glm_rad(camera->roll);
		pos = camera->pos;
	}
	mat4 rot;
	glm_euler_yxz(euler, rot);
	glm_mat4_mulv3(rot, front, 0.0, front);
	vec3 up_v;
	if (up) {
		glm_vec3_copy(up, up_v);  // Use the provided up vector.
	} else {
		// Derive the camera's up by rotating world-Y with the same orientation.
		glm_mat4_mulv3(rot, GLM_YUP, 0.0, up_v);
	}
	glm_look(pos, front, up_v, out);
}

static bool extract_frustum_planes(mat4 vp, float planes[6][4])
{
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) {
			if (!isfinite(vp[c][r]))
				return false;
		}
	}

	// Gribb-Hartmann extraction for column-major OpenGL VP matrix (NDC [-1, 1]^3).
	// Planes are inward-pointing: dot(n, p) + d >= 0 is inside.
	// Order: Left, Right, Bottom, Top, Near, Far.
	static const int row_idx[6] = { 0, 0, 1, 1, 2, 2 };
	static const float sign[6]  = { 1.0f, -1.0f, 1.0f, -1.0f, 1.0f, -1.0f };

	for (int i = 0; i < 6; i++) {
		int row = row_idx[i];
		float s = sign[i];
		float a = vp[0][3] + s * vp[0][row];
		float b = vp[1][3] + s * vp[1][row];
		float c = vp[2][3] + s * vp[2][row];
		float d = vp[3][3] + s * vp[3][row];
		float len = sqrtf(a * a + b * b + c * c);
		if (!isfinite(len) || len <= 1e-6f) {
			planes[i][0] = 0.0f;
			planes[i][1] = 0.0f;
			planes[i][2] = 0.0f;
			planes[i][3] = 0.0f;
		} else {
			float inv = 1.0f / len;
			planes[i][0] = a * inv;
			planes[i][1] = b * inv;
			planes[i][2] = c * inv;
			planes[i][3] = d * inv;
			if (!isfinite(planes[i][3])) {
				planes[i][0] = 0.0f;
				planes[i][1] = 0.0f;
				planes[i][2] = 0.0f;
				planes[i][3] = 0.0f;
			}
		}
	}
	return true;
}

static bool aabb_is_valid_finite(const vec3 aabb[2])
{
	for (int i = 0; i < 3; i++) {
		if (!isfinite(aabb[0][i]) || !isfinite(aabb[1][i]) || aabb[0][i] > aabb[1][i])
			return false;
	}
	return true;
}

static bool aabb_in_frustum_n(const vec3 aabb[2], const float (*planes)[4], int nr_planes, float pad)
{
	if (!aabb_is_valid_finite(aabb))
		return true;  // fail-open on inverted or non-finite bounds
	if (!isfinite(pad) || pad < 0.0f)
		pad = 0.0f;
	for (int i = 0; i < nr_planes; i++) {
		const float *p = planes[i];
		if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f)
			continue;  // degenerate pass-through plane
		float px = p[0] >= 0.0f ? aabb[1][0] : aabb[0][0];
		float py = p[1] >= 0.0f ? aabb[1][1] : aabb[0][1];
		float pz = p[2] >= 0.0f ? aabb[1][2] : aabb[0][2];
		if (p[0] * px + p[1] * py + p[2] * pz + p[3] < -pad)
			return false;
	}
	return true;
}

static bool aabb_in_frustum(const vec3 aabb[2], const float planes[6][4], float pad)
{
	return aabb_in_frustum_n(aabb, planes, 6, pad);
}

static bool should_draw_shadow(struct mesh *mesh, struct material *material)
{
	return !(mesh->flags & (MESH_ALPHA | MESH_BOTH | MESH_SPRITE | MESH_NO_DRAWSHADOW))
	    && !(material->flags & (MATERIAL_ALPHA | MATERIAL_SPRITE));
}

static bool lighting_disabled(struct RE_plugin *plugin)
{
	return plugin->draw_options[RE_DRAW_OPTION_LIGHTING] <= 0;
}

static bool is_nolighting(struct RE_plugin *plugin, struct mesh *mesh)
{
	return lighting_disabled(plugin) || (mesh->flags & MESH_NOLIGHTING);
}

enum re_uniform_bit {
	RE_U_HAS_BONES          = 1u << 0,
	RE_U_USE_VERTEX_COLOR   = 1u << 1,
	RE_U_ALPHA_MOD          = 1u << 2,
	RE_U_INSTANCE_AMBIENT   = 1u << 3,
	RE_U_DIFFUSE_MOD        = 1u << 4,
	RE_U_FOG_TYPE           = 1u << 5,
	RE_U_NOLIGHTING         = 1u << 6,
	RE_U_GRAYSCALE_RATE     = 1u << 7,
	RE_U_SPECULAR_COLOR     = 1u << 8,
	RE_U_SPECULAR_SHININESS = 1u << 9,
	RE_U_USE_SPECULAR_MAP   = 1u << 10,
	RE_U_RIM_EXPONENT       = 1u << 11,
	RE_U_RIM_COLOR          = 1u << 12,
	RE_U_SHADOW_DARKNESS    = 1u << 13,
	RE_U_DIFFUSE_TYPE       = 1u << 14,
	RE_U_USE_NORMAL_MAP     = 1u << 15,
	RE_U_ALPHA_MODE         = 1u << 16,
	RE_U_USE_BLEND_TEXTURE  = 1u << 17,
	RE_U_UV_SCROLL          = 1u << 18,
	RE_U_UV_TILING          = 1u << 19,
};

static bool floats_equal(const float *a, const float *b, int n)
{
	for (int i = 0; i < n; i++) {
		if (a[i] != b[i])
			return false;
	}
	return true;
}

static void re_upload_frame_uniforms(struct RE_renderer *r, enum reign_program_variant variant)
{
	struct reign_program *p = &r->programs[variant];
	const struct re_frame_uniforms *f = &r->frame_uniforms;

	if (GFX_UNIFORM_VALID(p->view_transform))
		glUniformMatrix4fv(p->view_transform, 1, GL_FALSE, f->view_transform);
	if (GFX_UNIFORM_VALID(p->proj_transform))
		glUniformMatrix4fv(p->proj_transform, 1, GL_FALSE, f->proj_transform);
	if (GFX_UNIFORM_VALID(p->shadow_transform))
		glUniformMatrix4fv(p->shadow_transform, 1, GL_FALSE, f->shadow_transform);
	if (GFX_UNIFORM_VALID(p->shadow_bias))
		glUniform1f(p->shadow_bias, f->shadow_bias);

	if (f->fog_mode) {
		switch (f->fog_type) {
		case RE_FOG_NONE:
			break;
		case RE_FOG_LINEAR:
			if (GFX_UNIFORM_VALID(p->fog_near)) glUniform1f(p->fog_near, f->fog_near);
			if (GFX_UNIFORM_VALID(p->fog_far)) glUniform1f(p->fog_far, f->fog_far);
			if (GFX_UNIFORM_VALID(p->fog_color)) glUniform3fv(p->fog_color, 1, f->fog_color);
			break;
		case RE_FOG_LIGHT_SCATTERING:
			if (GFX_UNIFORM_VALID(p->ls_params)) glUniform4fv(p->ls_params, 1, f->ls_params);
			if (GFX_UNIFORM_VALID(p->ls_light_dir)) glUniform3fv(p->ls_light_dir, 1, f->ls_light_dir);
			if (GFX_UNIFORM_VALID(p->ls_light_color)) glUniform3fv(p->ls_light_color, 1, f->ls_light_color);
			if (GFX_UNIFORM_VALID(p->ls_sun_color)) glUniform3fv(p->ls_sun_color, 1, f->ls_sun_color);
			break;
		}
	}

	if (GFX_UNIFORM_VALID(p->camera_pos))
		glUniform3fv(p->camera_pos, 1, f->camera_pos);
	if (GFX_UNIFORM_VALID(p->global_ambient))
		glUniform3fv(p->global_ambient, 1, f->global_ambient);
	for (int i = 0; i < NR_DIR_LIGHTS; i++) {
		if (GFX_UNIFORM_VALID(p->dir_lights[i].dir))
			glUniform3fv(p->dir_lights[i].dir, 1, f->dir_lights[i].dir);
		if (GFX_UNIFORM_VALID(p->dir_lights[i].diffuse))
			glUniform3fv(p->dir_lights[i].diffuse, 1, f->dir_lights[i].diffuse);
		if (GFX_UNIFORM_VALID(p->dir_lights[i].globe_diffuse))
			glUniform3fv(p->dir_lights[i].globe_diffuse, 1, f->dir_lights[i].globe_diffuse);
	}
	if (f->has_specular_light_dir && GFX_UNIFORM_VALID(p->specular_light_dir))
		glUniform3fv(p->specular_light_dir, 1, f->specular_light_dir);
	if (f->has_hemi_light) {
		if (GFX_UNIFORM_VALID(p->hemi_light_dir)) glUniform3fv(p->hemi_light_dir, 1, f->hemi_light_dir);
		if (GFX_UNIFORM_VALID(p->hemi_sky_color)) glUniform3fv(p->hemi_sky_color, 1, f->hemi_sky_color);
		if (GFX_UNIFORM_VALID(p->hemi_mid_color)) glUniform3fv(p->hemi_mid_color, 1, f->hemi_mid_color);
		if (GFX_UNIFORM_VALID(p->hemi_ground_color)) glUniform3fv(p->hemi_ground_color, 1, f->hemi_ground_color);
	}
	if (f->has_tonemap) {
		bool dirty = !p->tonemap_cached
			|| !floats_equal(p->cached_tonemap_param, f->tonemap_param, 4)
			|| !floats_equal(p->cached_tonemap_param2, f->tonemap_param2, 4)
			|| p->cached_tonemap_inv_white != f->tonemap_inv_white;
		if (dirty) {
			if (GFX_UNIFORM_VALID(p->tonemap_param)) glUniform4fv(p->tonemap_param, 1, f->tonemap_param);
			if (GFX_UNIFORM_VALID(p->tonemap_param2)) glUniform4fv(p->tonemap_param2, 1, f->tonemap_param2);
			if (GFX_UNIFORM_VALID(p->tonemap_inv_white)) glUniform1f(p->tonemap_inv_white, f->tonemap_inv_white);
			memcpy(p->cached_tonemap_param, f->tonemap_param, sizeof(p->cached_tonemap_param));
			memcpy(p->cached_tonemap_param2, f->tonemap_param2, sizeof(p->cached_tonemap_param2));
			p->cached_tonemap_inv_white = f->tonemap_inv_white;
			p->tonemap_cached = true;
		}
	}
}

static struct reign_program *re_use_program(struct RE_renderer *r, enum reign_program_variant variant)
{
	struct reign_program *p = &r->programs[variant];
	if (r->gl_state.active_program != (int)variant) {
		glUseProgram(p->program);
		r->gl_state.active_program = (int)variant;
	}
	if (!r->gl_state.frame_uniforms_uploaded[variant]) {
		re_upload_frame_uniforms(r, variant);
		r->gl_state.frame_uniforms_uploaded[variant] = true;
	}
	return p;
}

static void re_bind_vao(struct RE_renderer *r, GLuint vao)
{
	if (!r->gl_state.vao_valid || r->gl_state.bound_vao != vao) {
		glBindVertexArray(vao);
		r->gl_state.bound_vao = vao;
		r->gl_state.vao_valid = true;
	}
}

static void re_bind_texture(struct RE_renderer *r, int unit, GLuint tex)
{
	if (r->gl_state.tex_valid[unit] && r->gl_state.bound_tex[unit] == tex)
		return;
	if (!r->gl_state.active_tex_unit_valid || r->gl_state.active_tex_unit != unit) {
		glActiveTexture(GL_TEXTURE0 + unit);
		r->gl_state.active_tex_unit = unit;
		r->gl_state.active_tex_unit_valid = true;
	}
	glBindTexture(GL_TEXTURE_2D, tex);
	r->gl_state.bound_tex[unit] = tex;
	r->gl_state.tex_valid[unit] = true;
}

static void re_set_blend(struct RE_renderer *r, bool enable)
{
	if (!r->gl_state.blend_enabled_valid || r->gl_state.blend_enabled != enable) {
		if (enable)
			glEnable(GL_BLEND);
		else
			glDisable(GL_BLEND);
		r->gl_state.blend_enabled = enable;
		r->gl_state.blend_enabled_valid = true;
	}
}

static void re_set_blend_additive(struct RE_renderer *r, bool additive)
{
	if (!r->gl_state.blend_additive_valid || r->gl_state.blend_additive != additive) {
		if (additive)
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		else
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		r->gl_state.blend_additive = additive;
		r->gl_state.blend_additive_valid = true;
	}
}

static void re_set_depth_mask(struct RE_renderer *r, bool write)
{
	if (!r->gl_state.depth_mask_valid || r->gl_state.depth_mask != write) {
		glDepthMask(write ? GL_TRUE : GL_FALSE);
		r->gl_state.depth_mask = write;
		r->gl_state.depth_mask_valid = true;
	}
}

static void re_set_depth_func(struct RE_renderer *r, GLenum func)
{
	if (!r->gl_state.depth_func_valid || r->gl_state.depth_func != func) {
		glDepthFunc(func);
		r->gl_state.depth_func = func;
		r->gl_state.depth_func_valid = true;
	}
}

static void re_set_cull_face(struct RE_renderer *r, bool enable)
{
	if (!r->gl_state.cull_face_valid || r->gl_state.cull_face != enable) {
		if (enable)
			glEnable(GL_CULL_FACE);
		else
			glDisable(GL_CULL_FACE);
		r->gl_state.cull_face = enable;
		r->gl_state.cull_face_valid = true;
	}
}

static void re_end_main_pass(struct RE_renderer *r)
{
	re_set_blend(r, true);
	re_set_depth_mask(r, true);
	re_set_depth_func(r, GL_LESS);
	re_set_cull_face(r, true);
	re_bind_vao(r, 0);
	for (int u = 0; u < RE_NR_TEXTURE_UNITS; u++) {
		if (r->gl_state.tex_valid[u] && r->gl_state.bound_tex[u] != 0)
			re_bind_texture(r, u, 0);
	}
	if (r->gl_state.active_tex_unit_valid && r->gl_state.active_tex_unit != 0)
		glActiveTexture(GL_TEXTURE0);
	re_gl_state_reset(r);
}

static inline struct reign_program *re_active_prog(struct RE_renderer *r)
{
	return &r->programs[r->gl_state.active_program];
}

static inline struct re_program_uniform_cache *re_active_ucache(struct RE_renderer *r)
{
	return &r->gl_state.prog_uniforms[r->gl_state.active_program];
}

static void re_set_u1i(struct RE_renderer *r, GLint loc, uint32_t bit, int *slot, int val)
{
	if (!GFX_UNIFORM_VALID(loc))
		return;
	struct re_program_uniform_cache *c = re_active_ucache(r);
	if ((c->valid_mask & bit) && *slot == val)
		return;
	glUniform1i(loc, val);
	*slot = val;
	c->valid_mask |= bit;
}

static void re_set_u1f(struct RE_renderer *r, GLint loc, uint32_t bit, float *slot, float val)
{
	if (!GFX_UNIFORM_VALID(loc))
		return;
	struct re_program_uniform_cache *c = re_active_ucache(r);
	if ((c->valid_mask & bit) && *slot == val)
		return;
	glUniform1f(loc, val);
	*slot = val;
	c->valid_mask |= bit;
}

static void re_set_u2f(struct RE_renderer *r, GLint loc, uint32_t bit, float slot[2], float x, float y)
{
	if (!GFX_UNIFORM_VALID(loc))
		return;
	struct re_program_uniform_cache *c = re_active_ucache(r);
	if ((c->valid_mask & bit) && slot[0] == x && slot[1] == y)
		return;
	glUniform2f(loc, x, y);
	slot[0] = x;
	slot[1] = y;
	c->valid_mask |= bit;
}

static void re_set_u3f(struct RE_renderer *r, GLint loc, uint32_t bit, float slot[3], float x, float y, float z)
{
	if (!GFX_UNIFORM_VALID(loc))
		return;
	struct re_program_uniform_cache *c = re_active_ucache(r);
	if ((c->valid_mask & bit) && slot[0] == x && slot[1] == y && slot[2] == z)
		return;
	glUniform3f(loc, x, y, z);
	slot[0] = x;
	slot[1] = y;
	slot[2] = z;
	c->valid_mask |= bit;
}

static void re_set_u4f(struct RE_renderer *r, GLint loc, uint32_t bit, float slot[4], float x, float y, float z, float w)
{
	if (!GFX_UNIFORM_VALID(loc))
		return;
	struct re_program_uniform_cache *c = re_active_ucache(r);
	if ((c->valid_mask & bit) && slot[0] == x && slot[1] == y && slot[2] == z && slot[3] == w)
		return;
	glUniform4f(loc, x, y, z, w);
	slot[0] = x;
	slot[1] = y;
	slot[2] = z;
	slot[3] = w;
	c->valid_mask |= bit;
}

static bool can_mesh_use_no_discard(const struct mesh *mesh, const struct material *material,
		GLuint color_tex, bool is_transparent, bool use_blend_texture, float alpha_mod)
{
	if (is_transparent)
		return true;
	return !material->alpha_map
		&& color_tex != 0
		&& material->color_maps_opaque
		&& (!use_blend_texture || material->blend_texture_opaque)
		&& (!mesh->has_vertex_colors || mesh->vertex_alpha_opaque)
		&& alpha_mod >= 1.0f;
}

static void render_model(struct RE_instance *inst, struct RE_renderer *r, enum draw_phase phase, bool use_bones)
{
	struct model *model = inst->model;
	if (!inst->model)
		return;

	// NOTE: next_motion's .mpr is not sampled.
	const struct mpr *mpr = (inst->motion && inst->motion->mot) ? inst->motion->mot->mpr : NULL;
	float frame = inst->motion ? inst->motion->current_frame : 0.f;
	struct mpr_modulation obj_mod;
	mpr_evaluate_object(mpr, frame, inst, &obj_mod);

	bool all_transparent = obj_mod.alpha < 1.0f;
	bool all_opaque = !model->has_transparent_mesh && obj_mod.alpha >= 1.0f
		&& !(mpr && mpr->has_mesh_alpha);
	if ((phase == DRAW_OPAQUE && all_transparent) || (phase == DRAW_TRANSPARENT && all_opaque))
		return;

	int mat_tex_index[model->nr_materials > 0 ? model->nr_materials : 1];
	if (model->nr_materials > 0)
		mpr_build_mat_tex_index(model, inst, mpr, frame, mat_tex_index);

	if (inst->local_transform_needs_update)
		RE_instance_update_local_transform(inst);

	bool draw_shadow = inst->draw_shadow && inst->plugin->shadow_mode && r->frame_uniforms.shadow_map_valid;
	bool cull_meshes = r->cam_frustum_valid && model->nr_meshes > 1;
	bool xform_uploaded[NR_REIGN_PROGRAMS] = { false, false };

	for (int i = 0; i < model->nr_meshes; i++) {
		struct mesh *mesh = &model->meshes[i];
		if (mesh->hidden || RE_instance_is_mesh_hidden(inst, i))
			continue;
		if (mesh->material < 0 || mesh->material >= model->nr_materials)
			continue;
		struct material *material = &model->materials[mesh->material];

		const struct mpr_track_set *mt = (mpr && i < mpr->nr_meshes) ? mpr->mesh_tracks[i] : NULL;
		struct mpr_modulation mesh_mod;
		mpr_evaluate_mesh(mt, frame, &obj_mod, &mesh_mod);
		if (mesh_mod.alpha <= 0.0f)
			continue;

		bool is_transparent = mesh->is_transparent || mesh_mod.alpha < 1.0f;
		if (phase != (is_transparent ? DRAW_TRANSPARENT : DRAW_OPAQUE))
			continue;

		if (cull_meshes && (!use_bones || !mesh->has_bones) && aabb_is_valid_finite(mesh->aabb)) {
			vec3 mesh_world_aabb[2];
			glm_aabb_transform(mesh->aabb, inst->local_transform, mesh_world_aabb);
			if (!aabb_in_frustum(mesh_world_aabb, r->cam_frustum, 0.0f))
				continue;
		}

		int tex_index = mat_tex_index[mesh->material];
		int animation_index = (tex_index >= 0 && tex_index < material->nr_color_maps) ? tex_index : 0;
		GLuint color_tex = (material->color_maps && material->nr_color_maps > 0) ? material->color_maps[animation_index] : 0;
		bool use_blend_texture = material->blend_texture && mesh->has_blend;
		bool can_skip_discard = can_mesh_use_no_discard(
			mesh, material, color_tex, is_transparent, use_blend_texture, mesh_mod.alpha);

		enum reign_program_variant variant = can_skip_discard ? REIGN_PROG_NO_DISCARD : REIGN_PROG_DISCARD;
		struct reign_program *p = re_use_program(r, variant);
		struct re_program_uniform_cache *uc = re_active_ucache(r);

		if (!xform_uploaded[variant]) {
			if (GFX_UNIFORM_VALID(p->local_transform))
				glUniformMatrix4fv(p->local_transform, 1, GL_FALSE, inst->local_transform[0]);
			if (GFX_UNIFORM_VALID(p->normal_transform))
				glUniformMatrix3fv(p->normal_transform, 1, GL_FALSE, inst->normal_transform[0]);
			xform_uploaded[variant] = true;
		}

		re_set_u1i(r, p->has_bones, RE_U_HAS_BONES, &uc->has_bones, (use_bones && mesh->has_bones) ? GL_TRUE : GL_FALSE);
		re_set_u1i(r, p->use_vertex_color, RE_U_USE_VERTEX_COLOR, &uc->use_vertex_color, mesh->has_vertex_colors ? GL_TRUE : GL_FALSE);
		re_set_u1f(r, p->alpha_mod, RE_U_ALPHA_MOD, &uc->alpha_mod, mesh_mod.alpha);
		re_set_u3f(r, p->instance_ambient, RE_U_INSTANCE_AMBIENT, uc->instance_ambient,
			mesh_mod.ambient[0], mesh_mod.ambient[1], mesh_mod.ambient[2]);
		re_set_u3f(r, p->diffuse_mod, RE_U_DIFFUSE_MOD, uc->diffuse_mod,
			mesh_mod.diffuse[0], mesh_mod.diffuse[1], mesh_mod.diffuse[2]);
		re_set_u1f(r, p->grayscale_rate, RE_U_GRAYSCALE_RATE, &uc->grayscale_rate, inst->grayscale_rate);

		bool is_additive = (mesh->flags & MESH_BLEND_ADDITIVE) != 0;
		bool need_blend = is_transparent || is_additive || !can_skip_discard;
		re_set_blend(r, need_blend);
		if (need_blend)
			re_set_blend_additive(r, is_additive);

		bool nolighting = is_nolighting(inst->plugin, mesh);
		int fog_type = inst->plugin->fog_type;
		if (!inst->plugin->fog_mode || (inst->plugin->version == RE_REIGN_PLUGIN && nolighting)) {
			fog_type = RE_FOG_NONE;
		}
		re_set_u1i(r, p->fog_type, RE_U_FOG_TYPE, &uc->fog_type, fog_type);
		re_set_u1i(r, p->nolighting, RE_U_NOLIGHTING, &uc->nolighting, nolighting ? GL_TRUE : GL_FALSE);

		GLboolean use_specular_map = GL_FALSE;
		float shininess = (mesh->flags & MESH_HAS_SPECULAR_POWER) ? mesh->specular_power : material->specular_shininess;
		if (inst->plugin->specular_mode && !nolighting && shininess > 0.0f) {
			if (mesh->flags & MESH_HAS_SPECULAR_COLOR) {
				re_set_u3f(r, p->specular_color, RE_U_SPECULAR_COLOR, uc->specular_color,
					mesh->specular_color[0], mesh->specular_color[1], mesh->specular_color[2]);
			} else {
				re_set_u3f(r, p->specular_color, RE_U_SPECULAR_COLOR, uc->specular_color,
					material->specular_strength, material->specular_strength, material->specular_strength);
			}
			re_set_u1f(r, p->specular_shininess, RE_U_SPECULAR_SHININESS, &uc->specular_shininess, shininess);
			if (material->specular_map) {
				re_bind_texture(r, SPECULAR_TEXTURE_UNIT, material->specular_map);
				use_specular_map = GL_TRUE;
			}
		} else {
			re_set_u3f(r, p->specular_color, RE_U_SPECULAR_COLOR, uc->specular_color, 0.0f, 0.0f, 0.0f);
			re_set_u1f(r, p->specular_shininess, RE_U_SPECULAR_SHININESS, &uc->specular_shininess, 0.0f);
		}
		re_set_u1i(r, p->use_specular_map, RE_U_USE_SPECULAR_MAP, &uc->use_specular_map, use_specular_map);

		re_set_u1f(r, p->rim_exponent, RE_U_RIM_EXPONENT, &uc->rim_exponent, material->rim_exponent);
		re_set_u3f(r, p->rim_color, RE_U_RIM_COLOR, uc->rim_color,
			material->rim_color[0], material->rim_color[1], material->rim_color[2]);

		re_bind_texture(r, COLOR_TEXTURE_UNIT, color_tex);

		if (draw_shadow && should_draw_shadow(mesh, material)) {
			re_bind_texture(r, SHADOW_TEXTURE_UNIT, r->shadow.texture);
			re_set_u1f(r, p->shadow_darkness, RE_U_SHADOW_DARKNESS, &uc->shadow_darkness, material->shadow_darkness);
		} else {
			re_set_u1f(r, p->shadow_darkness, RE_U_SHADOW_DARKNESS, &uc->shadow_darkness, 0.0f);
		}

		if (mesh->flags & MESH_ENVMAP) {
			re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type, DIFFUSE_ENV_MAP);
		} else if (nolighting) {
			re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type, DIFFUSE_EMISSIVE);
		} else if (material->light_map && mesh->has_light_map && (mesh->flags & MESH_HAS_LIGHT_UV) && inst->plugin->light_map_mode) {
			re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type, DIFFUSE_LIGHT_MAP);
			re_bind_texture(r, LIGHT_TEXTURE_UNIT, material->light_map);
		} else {
			re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type, DIFFUSE_NORMAL);
		}

		if (material->normal_map && mesh->has_normal_map && inst->draw_bump && inst->plugin->bump_mode) {
			re_set_u1i(r, p->use_normal_map, RE_U_USE_NORMAL_MAP, &uc->use_normal_map, GL_TRUE);
			re_bind_texture(r, NORMAL_TEXTURE_UNIT, material->normal_map);
		} else {
			re_set_u1i(r, p->use_normal_map, RE_U_USE_NORMAL_MAP, &uc->use_normal_map, GL_FALSE);
		}

		if (material->alpha_map) {
			re_set_u1i(r, p->alpha_mode, RE_U_ALPHA_MODE, &uc->alpha_mode, is_transparent ? ALPHA_MAP_BLEND : ALPHA_MAP_TEST);
			re_bind_texture(r, ALPHA_TEXTURE_UNIT, material->alpha_map);
		} else {
			re_set_u1i(r, p->alpha_mode, RE_U_ALPHA_MODE, &uc->alpha_mode, is_transparent ? ALPHA_BLEND : ALPHA_TEST);
		}

		if (use_blend_texture) {
			re_set_u1i(r, p->use_blend_texture, RE_U_USE_BLEND_TEXTURE, &uc->use_blend_texture, GL_TRUE);
			re_bind_texture(r, BLEND_TEXTURE_UNIT, material->blend_texture);
		} else {
			re_set_u1i(r, p->use_blend_texture, RE_U_USE_BLEND_TEXTURE, &uc->use_blend_texture, GL_FALSE);
		}

		vec2 uv_scroll;
		glm_vec2_scale(mesh->uv_scroll, r->last_frame_timestamp / 1000.f, uv_scroll);
		re_set_u2f(r, p->uv_scroll, RE_U_UV_SCROLL, uc->uv_scroll, uv_scroll[0], uv_scroll[1]);
		re_set_u4f(r, p->uv_tiling, RE_U_UV_TILING, uc->uv_tiling,
			material->uv_tiling[0], material->uv_tiling[1],
			material->blend_uv_tiling[0], material->blend_uv_tiling[1]);

		re_bind_vao(r, mesh->vao);
		re_set_cull_face(r, !(mesh->flags & MESH_BOTH));
		re_set_depth_mask(r, phase != DRAW_TRANSPARENT && !(mesh->flags & MESH_NO_ZWRITE));
		re_set_depth_func(r, GL_LESS);

		if (mesh->nr_indices)
			glDrawElements(GL_TRIANGLES, mesh->nr_indices, GL_UNSIGNED_SHORT, NULL);
		else
			glDrawArrays(GL_TRIANGLES, 0, mesh->nr_vertices);
	}
}

static void render_static_model(struct RE_instance *inst, struct RE_renderer *r, enum draw_phase phase)
{
	if (!inst->draw || inst->culled_main)
		return;
	render_model(inst, r, phase, false);
}

static void render_skinned_model(struct RE_instance *inst, struct RE_renderer *r, enum draw_phase phase)
{
	if (!inst->draw)
		return;
	struct model *model = inst->model;
	if (!model)
		return;

	if (!inst->culled_main) {
		bool use_bones = model->nr_bones > 0 && inst->motion;
		if (use_bones) {
			bool will_upload = !inst->bone_transforms_texture || inst->bone_texture_dirty;
			RE_instance_upload_bones(inst);
			if (will_upload) {
				// RE_instance_upload_bones binds GL_TEXTURE0 and unbinds tex 0.
				r->gl_state.active_tex_unit_valid = false;
				r->gl_state.tex_valid[COLOR_TEXTURE_UNIT] = false;
			}
			re_bind_texture(r, BONE_TEXTURE_UNIT, inst->bone_transforms_texture);
		}
		render_model(inst, r, phase, use_bones);
	}

	if (inst->shadow_volume_instance && phase == DRAW_TRANSPARENT)
		render_static_model(inst->shadow_volume_instance, r, phase);
}

static void reset_draw_uniforms(struct RE_renderer *r, struct RE_plugin *plugin)
{
	struct reign_program *p = re_active_prog(r);
	struct re_program_uniform_cache *uc = re_active_ucache(r);
	bool nolighting = lighting_disabled(plugin);
	re_set_u1f(r, p->alpha_mod, RE_U_ALPHA_MOD, &uc->alpha_mod, 1.0f);
	re_set_u3f(r, p->diffuse_mod, RE_U_DIFFUSE_MOD, uc->diffuse_mod, 1.0f, 1.0f, 1.0f);
	re_set_u2f(r, p->uv_scroll, RE_U_UV_SCROLL, uc->uv_scroll, 0.0f, 0.0f);
	re_set_u4f(r, p->uv_tiling, RE_U_UV_TILING, uc->uv_tiling, 1.0f, 1.0f, 1.0f, 1.0f);
	re_set_u1i(r, p->has_bones, RE_U_HAS_BONES, &uc->has_bones, GL_FALSE);
	re_set_u3f(r, p->specular_color, RE_U_SPECULAR_COLOR, uc->specular_color, 0.0f, 0.0f, 0.0f);
	re_set_u1f(r, p->specular_shininess, RE_U_SPECULAR_SHININESS, &uc->specular_shininess, 0.0f);
	re_set_u1i(r, p->use_specular_map, RE_U_USE_SPECULAR_MAP, &uc->use_specular_map, GL_FALSE);
	re_set_u1f(r, p->rim_exponent, RE_U_RIM_EXPONENT, &uc->rim_exponent, 0.0f);
	re_set_u3f(r, p->rim_color, RE_U_RIM_COLOR, uc->rim_color, 0.0f, 0.0f, 0.0f);
	re_set_u1i(r, p->use_normal_map, RE_U_USE_NORMAL_MAP, &uc->use_normal_map, GL_FALSE);
	re_set_u1i(r, p->use_blend_texture, RE_U_USE_BLEND_TEXTURE, &uc->use_blend_texture, GL_FALSE);
	re_set_u1i(r, p->use_vertex_color, RE_U_USE_VERTEX_COLOR, &uc->use_vertex_color, GL_FALSE);
	re_set_u1f(r, p->shadow_darkness, RE_U_SHADOW_DARKNESS, &uc->shadow_darkness, 0.0f);
	re_set_u1i(r, p->alpha_mode, RE_U_ALPHA_MODE, &uc->alpha_mode, ALPHA_BLEND);
	re_set_u1i(r, p->fog_type, RE_U_FOG_TYPE, &uc->fog_type, 0);
	re_set_u1i(r, p->nolighting, RE_U_NOLIGHTING, &uc->nolighting, nolighting ? GL_TRUE : GL_FALSE);
	re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type, nolighting ? DIFFUSE_EMISSIVE : DIFFUSE_NORMAL);
}

static bool particle_batch_key_equal(const struct particle_batch_key *a, const struct particle_batch_key *b)
{
	return a->texture == b->texture
		&& a->blend_type == b->blend_type
		&& a->cull_face == b->cull_face
		&& a->nolighting == b->nolighting
		&& a->grayscale_rate == b->grayscale_rate
		&& a->instance_ambient[0] == b->instance_ambient[0]
		&& a->instance_ambient[1] == b->instance_ambient[1]
		&& a->instance_ambient[2] == b->instance_ambient[2];
}

static void particle_batch_flush(struct RE_renderer *r, struct RE_plugin *plugin)
{
	struct particle_batch *b = &r->particle_batch;
	if (b->nr_quads <= 0)
		return;

	static const mat4 ident4 = GLM_MAT4_IDENTITY_INIT;
	static const mat3 ident3 = GLM_MAT3_IDENTITY_INIT;

	struct reign_program *p = re_use_program(r, REIGN_PROG_NO_DISCARD);
	struct re_program_uniform_cache *uc = re_active_ucache(r);

	reset_draw_uniforms(r, plugin);
	re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type, DIFFUSE_EMISSIVE);
	re_set_u1i(r, p->fog_type, RE_U_FOG_TYPE, &uc->fog_type, 0);
	re_set_u1i(r, p->use_vertex_color, RE_U_USE_VERTEX_COLOR, &uc->use_vertex_color, GL_TRUE);
	re_set_u1i(r, p->nolighting, RE_U_NOLIGHTING, &uc->nolighting, b->key.nolighting ? GL_TRUE : GL_FALSE);
	re_set_u1f(r, p->grayscale_rate, RE_U_GRAYSCALE_RATE, &uc->grayscale_rate, b->key.grayscale_rate);
	re_set_u3f(r, p->instance_ambient, RE_U_INSTANCE_AMBIENT, uc->instance_ambient,
		b->key.instance_ambient[0], b->key.instance_ambient[1], b->key.instance_ambient[2]);
	if (GFX_UNIFORM_VALID(p->local_transform))
		glUniformMatrix4fv(p->local_transform, 1, GL_FALSE, ident4[0]);
	if (GFX_UNIFORM_VALID(p->normal_transform))
		glUniformMatrix3fv(p->normal_transform, 1, GL_FALSE, ident3[0]);

	re_set_blend(r, true);
	re_set_blend_additive(r, b->key.blend_type == PARTICLE_BLEND_ADDITIVE);
	re_set_depth_mask(r, false);
	re_set_depth_func(r, GL_LESS);
	re_set_cull_face(r, b->key.cull_face);

	re_bind_texture(r, COLOR_TEXTURE_UNIT, b->key.texture);
	re_bind_vao(r, r->billboard_particle_vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->billboard_particle_attr_buffer);

	if (b->vbo_needs_orphan || b->vbo_quad_offset + b->nr_quads > PARTICLE_BATCH_VBO_QUADS) {
		glBufferData(GL_ARRAY_BUFFER,
				(GLsizeiptr)((size_t)PARTICLE_BATCH_VBO_QUADS * 4 * sizeof(struct particle_batch_vertex)),
				NULL, GL_STREAM_DRAW);
		b->vbo_quad_offset = 0;
		b->vbo_needs_orphan = false;
	}

	GLintptr byte_off = (GLintptr)((size_t)b->vbo_quad_offset * 4 * sizeof(struct particle_batch_vertex));
	GLsizeiptr byte_sz = (GLsizeiptr)((size_t)b->nr_quads * 4 * sizeof(struct particle_batch_vertex));
	glBufferSubData(GL_ARRAY_BUFFER, byte_off, byte_sz, b->vertices);

	glDrawElements(GL_TRIANGLES, b->nr_quads * 6, GL_UNSIGNED_SHORT,
			(const void *)(uintptr_t)((size_t)b->vbo_quad_offset * 6 * sizeof(GLushort)));

	b->vbo_quad_offset += b->nr_quads;
	b->nr_quads = 0;

	glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void particle_batch_push_quad(struct RE_renderer *r, struct RE_plugin *plugin,
		const struct particle_batch_key *key, mat4 world, const float color[4])
{
	vec3 rx = { world[0][0], world[0][1], world[0][2] };
	vec3 ry = { world[1][0], world[1][1], world[1][2] };
	vec3 rz = { world[2][0], world[2][1], world[2][2] };
	vec3 o  = { world[3][0], world[3][1], world[3][2] };

	vec3 cross_xy;
	glm_vec3_cross(rx, ry, cross_xy);
	float area2 = glm_vec3_norm2(cross_xy);
	if (!isfinite(area2) || !(area2 > 1e-24f))
		return;

	if (r->cam_frustum_valid) {
		float ex = fabsf(rx[0]) + fabsf(ry[0]);
		float ey = fabsf(rx[1]) + fabsf(ry[1]);
		float ez = fabsf(rx[2]) + fabsf(ry[2]);
		vec3 quad_aabb[2] = {
			{ o[0] - ex, o[1] - ey, o[2] - ez },
			{ o[0] + ex, o[1] + ey, o[2] + ez },
		};
		if (!aabb_in_frustum(quad_aabb, r->cam_frustum, 0.0f))
			return;
	}

	struct particle_batch *b = &r->particle_batch;
	if (b->nr_quads > 0 && (!particle_batch_key_equal(&b->key, key) || b->nr_quads >= PARTICLE_BATCH_MAX_QUADS))
		particle_batch_flush(r, plugin);
	if (b->nr_quads == 0)
		b->key = *key;

	struct particle_batch_vertex *v = &b->vertices[b->nr_quads * 4];

	// v0: local (-1, +1, 0), uv (0, 0)
	v[0].pos[0] = o[0] - rx[0] + ry[0];
	v[0].pos[1] = o[1] - rx[1] + ry[1];
	v[0].pos[2] = o[2] - rx[2] + ry[2];
	v[0].uv[0] = 0.0f; v[0].uv[1] = 0.0f;

	// v1: local (-1, -1, 0), uv (0, 1)
	v[1].pos[0] = o[0] - rx[0] - ry[0];
	v[1].pos[1] = o[1] - rx[1] - ry[1];
	v[1].pos[2] = o[2] - rx[2] - ry[2];
	v[1].uv[0] = 0.0f; v[1].uv[1] = 1.0f;

	// v2: local (+1, +1, 0), uv (1, 0)
	v[2].pos[0] = o[0] + rx[0] + ry[0];
	v[2].pos[1] = o[1] + rx[1] + ry[1];
	v[2].pos[2] = o[2] + rx[2] + ry[2];
	v[2].uv[0] = 1.0f; v[2].uv[1] = 0.0f;

	// v3: local (+1, -1, 0), uv (1, 1)
	v[3].pos[0] = o[0] + rx[0] - ry[0];
	v[3].pos[1] = o[1] + rx[1] - ry[1];
	v[3].pos[2] = o[2] + rx[2] - ry[2];
	v[3].uv[0] = 1.0f; v[3].uv[1] = 1.0f;

	for (int i = 0; i < 4; i++) {
		v[i].normal[0] = rz[0];
		v[i].normal[1] = rz[1];
		v[i].normal[2] = rz[2];
		v[i].color[0] = color[0];
		v[i].color[1] = color[1];
		v[i].color[2] = color[2];
		v[i].color[3] = color[3];
	}

	b->nr_quads++;
}

static void render_billboard(struct RE_instance *inst, struct RE_renderer *r, mat4 view_mat, enum draw_phase phase)
{
	if (!inst->draw || !inst->motion || inst->culled_main)
		return;
	int frame = inst->motion->current_frame;
	struct billboard_texture *bt;
	if (inst->nr_billboard_frames > 0) {
		if (frame < 0 || frame >= inst->nr_billboard_frames)
			return;
		bt = inst->billboard_frames[frame];
	} else {
		bt = ht_get_int(r->billboard_textures_by_no, frame, NULL);
	}
	if (!bt)
		return;
	bool is_transparent = bt->has_alpha || inst->alpha < 1.0f;
	if (phase != (is_transparent ? DRAW_TRANSPARENT : DRAW_OPAQUE))
		return;

	mat4 local_transform;
	glm_translate_make(local_transform, inst->pos);
	mat3 rot;
	glm_mat4_pick3t(view_mat, rot);
	glm_mat4_ins3(rot, local_transform);
	glm_scale(local_transform, inst->scale);
	mat3 normal_transform;
	// This should be safe because billboards do not have non-uniform scaling.
	glm_mat4_pick3(local_transform, normal_transform);

	struct reign_program *p = re_use_program(r, REIGN_PROG_NO_DISCARD);
	struct re_program_uniform_cache *uc = re_active_ucache(r);

	re_set_u1f(r, p->grayscale_rate, RE_U_GRAYSCALE_RATE, &uc->grayscale_rate, inst->grayscale_rate);
	re_set_u3f(r, p->instance_ambient, RE_U_INSTANCE_AMBIENT, uc->instance_ambient,
		inst->ambient[0], inst->ambient[1], inst->ambient[2]);
	if (GFX_UNIFORM_VALID(p->local_transform))
		glUniformMatrix4fv(p->local_transform, 1, GL_FALSE, local_transform[0]);
	if (GFX_UNIFORM_VALID(p->normal_transform))
		glUniformMatrix3fv(p->normal_transform, 1, GL_FALSE, normal_transform[0]);

	reset_draw_uniforms(r, inst->plugin);
	re_set_u1f(r, p->alpha_mod, RE_U_ALPHA_MOD, &uc->alpha_mod, inst->alpha);
	re_set_u1i(r, p->fog_type, RE_U_FOG_TYPE, &uc->fog_type, inst->plugin->fog_mode ? inst->plugin->fog_type : 0);
	re_set_blend(r, true);
	if (inst->draw_type == RE_DRAW_TYPE_ADDITIVE)
		re_set_blend_additive(r, true);
	else if (inst->draw_type == RE_DRAW_TYPE_NORMAL)
		re_set_blend_additive(r, false);

	re_set_depth_mask(r, phase != DRAW_TRANSPARENT);
	re_set_cull_face(r, true);
	re_set_depth_func(r, GL_LEQUAL);
	re_bind_texture(r, COLOR_TEXTURE_UNIT, bt->texture);
	GLfloat vertices[4][8];
	for (int i = 0; i < 4; i++) {
		glm_vec3_copy(inst->vertex_pos[i], vertices[i]);
		vertices[i][3] = 0.0f;
		vertices[i][4] = 0.0f;
		vertices[i][5] = 1.0f;
		glm_vec2_copy(inst->vertex_uv[i], vertices[i] + 6);
	}
	re_bind_vao(r, r->billboard_instance_vao);
	glBindBuffer(GL_ARRAY_BUFFER, r->billboard_instance_attr_buffer);
	glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), NULL, GL_STREAM_DRAW);
	glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

static void render_billboard_particles(struct RE_renderer *r, struct RE_instance *inst, struct particle_object *po, float frame)
{
	struct pae_object *pae_obj = po->pae_obj;
	if (pae_obj->nr_textures <= 0)
		return;

	struct billboard_texture *single_bt = NULL;
	if (pae_obj->nr_textures == 1) {
		single_bt = ht_get(inst->effect->pae->textures, pae_obj->textures[0], NULL);
		if (!single_bt)
			return;
	}

	struct particle_billboard_camera cam_cache;
	particle_billboard_camera_init(&inst->plugin->camera, &cam_cache);

	struct particle_batch_key key = {
		.texture = 0,
		.blend_type = pae_obj->blend_type == PARTICLE_BLEND_ADDITIVE
			? PARTICLE_BLEND_ADDITIVE : PARTICLE_BLEND_NORMAL,
		.cull_face = true,
		.nolighting = lighting_disabled(inst->plugin),
		.instance_ambient = { inst->ambient[0], inst->ambient[1], inst->ambient[2] },
		.grayscale_rate = inst->grayscale_rate,
	};

	for (int index = 0; index < pae_obj->nr_particles; index++) {
		struct particle_instance *pi = &po->instances[index];
		if (frame < pi->begin_frame || pi->end_frame <= frame)
			continue;

		float alpha = pae_object_calc_alpha(pae_obj, pi, frame);
		if (!isfinite(alpha) || alpha <= 0.0f)
			continue;

		struct billboard_texture *bt = single_bt;
		if (!bt) {
			int step = pae_obj->texture_anime_frame > 0.0f
				? (int)((frame - pi->begin_frame) / pae_obj->texture_anime_frame)
				: 0;
			if (step < 0)
				step = 0;
			bt = ht_get(inst->effect->pae->textures, pae_obj->textures[step % pae_obj->nr_textures], NULL);
			if (!bt)
				continue;
		}
		if (pae_obj->blend_type == PARTICLE_BLEND_ADDITIVE && !bt->has_alpha)
			alpha *= alpha;  // why...

		mat4 local_transform;
		particle_object_calc_local_transform_cached(inst, po, pi, frame, &cam_cache, local_transform);

		key.texture = bt->texture;
		float color[4] = { 1.0f, 1.0f, 1.0f, alpha };
		particle_batch_push_quad(r, inst->plugin, &key, local_transform, color);
	}
}

static void render_polygon_particles(struct RE_renderer *r, struct RE_instance *inst, struct particle_object *po, float frame)
{
	struct pae_object *pae_obj = po->pae_obj;
	struct model *model = pae_obj->model;
	if (!model)
		return;

	struct reign_program *p = re_active_prog(r);
	struct re_program_uniform_cache *uc = re_active_ucache(r);

	re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type,
		lighting_disabled(inst->plugin) ? DIFFUSE_EMISSIVE : DIFFUSE_NORMAL);
	re_set_u1i(r, p->fog_type, RE_U_FOG_TYPE, &uc->fog_type, inst->plugin->fog_mode ? inst->plugin->fog_type : 0);

	bool can_cull = r->cam_frustum_valid && aabb_is_valid_finite(model->aabb);

	for (int index = 0; index < pae_obj->nr_particles; index++) {
		struct particle_instance *pi = &po->instances[index];
		if (frame < pi->begin_frame || pi->end_frame <= frame)
			continue;

		float alpha = pae_object_calc_alpha(pae_obj, pi, frame);
		if (!isfinite(alpha) || alpha <= 0.0f)
			continue;

		mat4 local_transform;
		mat3 normal_transform;
		particle_object_calc_local_transform(inst, po, pi, frame, local_transform);
		if (can_cull) {
			vec3 world_aabb[2];
			glm_aabb_transform(model->aabb, local_transform, world_aabb);
			if (!aabb_in_frustum(world_aabb, r->cam_frustum, 0.0f))
				continue;
		}
		re_set_u1f(r, p->alpha_mod, RE_U_ALPHA_MOD, &uc->alpha_mod, alpha);
		glm_mat4_pick3(local_transform, normal_transform);
		if (GFX_UNIFORM_VALID(p->local_transform))
			glUniformMatrix4fv(p->local_transform, 1, GL_FALSE, local_transform[0]);
		if (GFX_UNIFORM_VALID(p->normal_transform))
			glUniformMatrix3fv(p->normal_transform, 1, GL_FALSE, normal_transform[0]);

		for (int i = 0; i < model->nr_meshes; i++) {
			struct mesh *mesh = &model->meshes[i];
			if (mesh->hidden || mesh->material < 0 || mesh->material >= model->nr_materials)
				continue;
			struct material *material = &model->materials[mesh->material];
			re_set_u1i(r, p->use_vertex_color, RE_U_USE_VERTEX_COLOR, &uc->use_vertex_color, mesh->has_vertex_colors ? GL_TRUE : GL_FALSE);
			re_set_u4f(r, p->uv_tiling, RE_U_UV_TILING, uc->uv_tiling,
				material->uv_tiling[0], material->uv_tiling[1],
				material->blend_uv_tiling[0], material->blend_uv_tiling[1]);

			re_bind_texture(r, COLOR_TEXTURE_UNIT, (material->color_maps && material->nr_color_maps > 0) ? material->color_maps[0] : 0);
			re_bind_vao(r, mesh->vao);
			glDrawArrays(GL_TRIANGLES, 0, mesh->nr_vertices);
		}
	}
}

static void render_s3de_billboard_particles(struct RE_renderer *r, struct RE_instance *inst,
					    struct s3de_object *obj, struct s3de_object_state *st,
					    mat3 camera_rot, float frame, vec3 ambient)
{
	if (!obj->texture || obj->particle_count == 0)
		return;

	struct billboard_texture *bt = ht_get(
		inst->s3de_effect->s3de->textures, obj->texture, NULL);
	if (!bt)
		return;

	struct particle_batch_key key = {
		.texture = bt->texture,
		.blend_type = obj->blend_type == S3DE_BLEND_ADDITIVE
			? PARTICLE_BLEND_ADDITIVE : PARTICLE_BLEND_NORMAL,
		.cull_face = false,
		.nolighting = lighting_disabled(inst->plugin),
		.instance_ambient = { ambient[0], ambient[1], ambient[2] },
		.grayscale_rate = inst->grayscale_rate,
	};

	for (int i = 0; i < obj->particle_count; i++) {
		struct s3de_particle *p = &st->particles[i];
		float alpha;
		if (!s3de_particle_alpha(st, p, frame, &alpha))
			continue;
		if (!isfinite(alpha) || alpha <= 0.0f)
			continue;

		mat4 world;
		if (!s3de_billboard_world_transform(inst, obj, st, p, frame, camera_rot, world))
			continue;

		float color[4] = {
			st->multiply_color[0],
			st->multiply_color[1],
			st->multiply_color[2],
			alpha,
		};
		particle_batch_push_quad(r, inst->plugin, &key, world, color);
	}
}

static void render_s3de_polygon_particles(struct RE_renderer *r, struct RE_instance *inst,
					  struct s3de_object *obj, struct s3de_object_state *st,
					  mat3 camera_rot, vec3 camera_pos, float frame,
					  enum draw_phase phase)
{
	struct model *model = obj->model;
	if (!model || obj->particle_count == 0)
		return;

	if (phase == DRAW_OPAQUE && st->emitter_alpha < 1.0f)
		return;

	struct reign_program *p = re_active_prog(r);
	struct re_program_uniform_cache *uc = re_active_ucache(r);

	re_set_u1i(r, p->diffuse_type, RE_U_DIFFUSE_TYPE, &uc->diffuse_type,
		lighting_disabled(inst->plugin) ? DIFFUSE_EMISSIVE : DIFFUSE_NORMAL);
	// The .3de blend_type is ignored for polygon objects. Per-mesh additive
	// blend modes are not yet handled.
	re_set_blend(r, true);
	re_set_blend_additive(r, false);
	re_set_depth_func(r, GL_LESS);

	bool can_cull = r->cam_frustum_valid && aabb_is_valid_finite(model->aabb);

	for (int i = 0; i < obj->particle_count; i++) {
		struct s3de_particle *p_part = &st->particles[i];
		float alpha;
		if (!s3de_particle_alpha(st, p_part, frame, &alpha))
			continue;
		if (!isfinite(alpha) || alpha <= 0.0f)
			continue;
		if (phase == DRAW_OPAQUE && alpha < 1.0f)
			continue;

		mat4 world;
		if (!s3de_mesh_world_transform(inst, obj, st, p_part, frame, camera_rot, camera_pos, world))
			continue;
		if (can_cull) {
			vec3 world_aabb[2];
			glm_aabb_transform(model->aabb, world, world_aabb);
			if (!aabb_in_frustum(world_aabb, r->cam_frustum, 0.0f))
				continue;
		}

		mat3 normal_transform;
		glm_mat4_pick3(world, normal_transform);
		re_set_u1f(r, p->alpha_mod, RE_U_ALPHA_MOD, &uc->alpha_mod, alpha);
		if (GFX_UNIFORM_VALID(p->local_transform))
			glUniformMatrix4fv(p->local_transform, 1, GL_FALSE, world[0]);
		if (GFX_UNIFORM_VALID(p->normal_transform))
			glUniformMatrix3fv(p->normal_transform, 1, GL_FALSE, normal_transform[0]);

		for (int j = 0; j < model->nr_meshes; j++) {
			struct mesh *mesh = &model->meshes[j];
			if (mesh->hidden || mesh->material < 0 || mesh->material >= model->nr_materials)
				continue;
			bool is_transparent = mesh->is_transparent || alpha < 1.0f;
			if (phase != (is_transparent ? DRAW_TRANSPARENT : DRAW_OPAQUE))
				continue;
			struct material *material = &model->materials[mesh->material];
			re_set_u1i(r, p->use_vertex_color, RE_U_USE_VERTEX_COLOR, &uc->use_vertex_color, mesh->has_vertex_colors ? GL_TRUE : GL_FALSE);
			re_set_u4f(r, p->uv_tiling, RE_U_UV_TILING, uc->uv_tiling,
				material->uv_tiling[0], material->uv_tiling[1],
				material->blend_uv_tiling[0], material->blend_uv_tiling[1]);

			re_bind_texture(r, COLOR_TEXTURE_UNIT, (material->color_maps && material->nr_color_maps > 0) ? material->color_maps[0] : 0);
			re_bind_vao(r, mesh->vao);
			re_set_cull_face(r, !(mesh->flags & MESH_BOTH));
			glDrawArrays(GL_TRIANGLES, 0, mesh->nr_vertices);
		}
	}
}

static int cmp_s3de_obj(const void *lhs, const void *rhs)
{
	const struct s3de_obj_sort_key *l = lhs;
	const struct s3de_obj_sort_key *r = rhs;
	if (l->key != r->key)
		return (l->key > r->key) - (l->key < r->key);
	// Fall back to declaration order to keep the sort stable.
	return (l->idx > r->idx) - (l->idx < r->idx);
}

static void render_s3de_effect(struct RE_instance *inst, struct RE_renderer *r, mat4 view_mat, enum draw_phase phase)
{
	if (!inst->s3de_effect || !inst->draw || !inst->motion)
		return;

	struct s3de *s = inst->s3de_effect->s3de;
	if (!s || s->nr_objects <= 0)
		return;

	if (inst->local_transform_needs_update)
		RE_instance_update_local_transform(inst);

	mat3 camera_rot;
	glm_mat4_pick3t(view_mat, camera_rot);

	// Sort objects by their emitter's world-space distance to the camera.
	// The transparent phase draws back-to-front, the opaque phase draws
	// front-to-back. Particles inside one object are not sorted; they stay
	// in spawn order.
	float *camera_pos = inst->plugin->camera.override_active
		? inst->plugin->camera.override_pos : inst->plugin->camera.pos;
	float key_sign = phase == DRAW_OPAQUE ? 1.0f : -1.0f;
	if (s->nr_objects > s3de_sort_keys_cap) {
		s3de_sort_keys_cap = s->nr_objects;
		s3de_sort_keys = xrealloc(s3de_sort_keys, (size_t)s3de_sort_keys_cap * sizeof(*s3de_sort_keys));
	}
	struct s3de_obj_sort_key *keys = s3de_sort_keys;
	for (int i = 0; i < s->nr_objects; i++) {
		keys[i].idx = i;
		vec3 emitter_world;
		glm_mat4_mulv3(inst->local_transform,
			inst->s3de_effect->objects[i].emitter_pos, 1.0f,
			emitter_world);
		vec3 d;
		glm_vec3_sub(emitter_world, camera_pos, d);
		keys[i].key = key_sign * glm_vec3_norm2(d);
	}
	qsort(keys, s->nr_objects, sizeof(*keys), cmp_s3de_obj);

	float frame = inst->motion->current_frame;

	for (int k = 0; k < s->nr_objects; k++) {
		int i = keys[k].idx;
		struct s3de_object *obj = &s->objects[i];
		struct s3de_object_state *st = &inst->s3de_effect->objects[i];

		vec3 ambient;
		glm_vec3_add(inst->ambient, st->additive_color, ambient);

		switch (obj->type) {
		case S3DE_OBJ_BILLBOARD:
			// Billboards are transparent-phase only.
			if (phase == DRAW_TRANSPARENT)
				render_s3de_billboard_particles(r, inst, obj, st, camera_rot, frame, ambient);
			break;
		case S3DE_OBJ_POLYGON: {
			if (phase == DRAW_TRANSPARENT)
				particle_batch_flush(r, inst->plugin);
			struct reign_program *p = re_use_program(r, REIGN_PROG_NO_DISCARD);
			struct re_program_uniform_cache *uc = re_active_ucache(r);
			reset_draw_uniforms(r, inst->plugin);
			re_set_u1f(r, p->grayscale_rate, RE_U_GRAYSCALE_RATE, &uc->grayscale_rate, inst->grayscale_rate);
			re_set_u3f(r, p->instance_ambient, RE_U_INSTANCE_AMBIENT, uc->instance_ambient,
				ambient[0], ambient[1], ambient[2]);
			re_set_u3f(r, p->diffuse_mod, RE_U_DIFFUSE_MOD, uc->diffuse_mod,
				st->multiply_color[0], st->multiply_color[1], st->multiply_color[2]);
			re_set_depth_mask(r, phase != DRAW_TRANSPARENT);
			render_s3de_polygon_particles(r, inst, obj, st, camera_rot, camera_pos, frame, phase);
			break;
		}
		case S3DE_OBJ_CAMERA:
			break;
		}
	}
}

static void render_particle_effect(struct RE_instance *inst, struct RE_renderer *r, enum draw_phase phase)
{
	// NOTE: inst->draw flag has no effect for particle effects.
	if (!inst->effect || !inst->motion || phase == DRAW_OPAQUE)
		return;

	for (int i = 0; i < inst->effect->pae->nr_objects; i++) {
		struct particle_object *po = &inst->effect->objects[i];

		switch (po->pae_obj->type) {
		case PARTICLE_TYPE_BILLBOARD:
			render_billboard_particles(r, inst, po, inst->motion->current_frame);
			break;
		case PARTICLE_TYPE_POLYGON_OBJECT: {
			particle_batch_flush(r, inst->plugin);
			struct reign_program *p = re_use_program(r, REIGN_PROG_NO_DISCARD);
			struct re_program_uniform_cache *uc = re_active_ucache(r);
			re_set_u3f(r, p->instance_ambient, RE_U_INSTANCE_AMBIENT, uc->instance_ambient,
				inst->ambient[0], inst->ambient[1], inst->ambient[2]);
			re_set_u1f(r, p->grayscale_rate, RE_U_GRAYSCALE_RATE, &uc->grayscale_rate, inst->grayscale_rate);
			reset_draw_uniforms(r, inst->plugin);
			re_set_depth_mask(r, false);
			re_set_depth_func(r, GL_LESS);
			re_set_cull_face(r, true);
			re_set_blend(r, true);
			if (po->pae_obj->blend_type == PARTICLE_BLEND_ADDITIVE)
				re_set_blend_additive(r, true);
			else if (po->pae_obj->blend_type == PARTICLE_BLEND_NORMAL)
				re_set_blend_additive(r, false);
			render_polygon_particles(r, inst, po, inst->motion->current_frame);
			break;
		}
		case PARTICLE_TYPE_SWORD_BLUR:   // unused
		case PARTICLE_TYPE_CAMERA_QUAKE: // handled in particle_effect_update()
			break;
		}
	}
}

static void render_instance(struct RE_instance *inst, struct RE_renderer *r, mat4 view_mat, enum draw_phase phase)
{
	if (phase == DRAW_TRANSPARENT && inst->type != RE_ITYPE_PARTICLE_EFFECT)
		particle_batch_flush(r, inst->plugin);

	switch (inst->type) {
	case RE_ITYPE_STATIC:
		render_static_model(inst, r, phase);
		break;
	case RE_ITYPE_SKINNED:
		render_skinned_model(inst, r, phase);
		break;
	case RE_ITYPE_BILLBOARD:
		render_billboard(inst, r, view_mat, phase);
		break;
	case RE_ITYPE_PARTICLE_EFFECT:
		if (inst->s3de_effect)
			render_s3de_effect(inst, r, view_mat, phase);
		else
			render_particle_effect(inst, r, phase);
		break;
	default:
		break;
	}
}

static void merge_spheres(vec4 s1, vec4 s2, vec4 dest)
{
	// glm_sphere_merge() doesn't make the smallest possible sphere, so do it manually.
	float distance = glm_vec3_distance(s1, s2);
	float r1 = s1[3];
	float r2 = s2[3];
	if (distance + r2 <= r1) {
		glm_vec4_copy(s1, dest);
	} else if (distance + r1 <= r2) {
		glm_vec4_copy(s2, dest);
	} else {
		float radius = (distance + r1 + r2) / 2.f;
		vec3 v12;
		glm_vec3_sub(s2, s1, v12);
		glm_vec3_copy(s1, dest);
		glm_vec3_muladds(v12, (radius - r1) / distance, dest);
		dest[3] = radius;
	}
}

static bool calc_shadow_light_transform(struct RE_plugin *plugin, mat4 dest)
{
	// Compute a bounding sphere of shadow casters.
	vec4 bounding_sphere = {};
	for (int i = 0; i < plugin->nr_instances; i++) {
		struct RE_instance *inst = plugin->instances[i];
		if (!inst || !inst->draw || !inst->make_shadow || !inst->model)
			continue;
		vec4 sphere;
		if (inst->bounding_sphere[3] > 0.0f && isfinite(inst->bounding_sphere[3])) {
			glm_vec4_copy(inst->bounding_sphere, sphere);
		} else {
			vec3 aabb[2];
			memcpy(aabb, inst->model->aabb, sizeof(aabb));
			if (aabb[0][0] > aabb[1][0] || aabb[0][1] > aabb[1][1] || aabb[0][2] > aabb[1][2])
				continue;
			if (inst->local_transform_needs_update)
				RE_instance_update_local_transform(inst);
			glm_aabb_transform(aabb, inst->local_transform, aabb);
			vec3 center;
			glm_aabb_center(aabb, center);
			float r = glm_aabb_radius(aabb);
			if (r <= 0.0f || !isfinite(r))
				continue;
			glm_vec3_copy(center, sphere);
			sphere[3] = r;
		}
		if (bounding_sphere[3] > 0.0f)
			merge_spheres(sphere, bounding_sphere, bounding_sphere);
		else
			glm_vec4_copy(sphere, bounding_sphere);
	}

	float radius = bounding_sphere[3] * 1.2f;  // Add some padding.
	if (radius <= 0.0f)
		return false;

	// Create a orthographic frustum that contains the bounding sphere.
	mat4 view_matrix;
	glm_look_anyup(bounding_sphere, plugin->shadow_map_light_dir, view_matrix);
	mat4 proj_matrix;
	glm_ortho(-radius, radius, -radius, radius, -radius, radius, proj_matrix);
	glm_mat4_mul(proj_matrix, view_matrix, dest);
	return true;
}

static int build_shadow_cam_planes(const float cam_frustum[6][4], vec3 light_dir, float out[6][4])
{
	float len = glm_vec3_norm(light_dir);
	if (!isfinite(len) || len <= 1e-6f)
		return 0;
	float inv = 1.0f / len;
	float lx = light_dir[0] * inv;
	float ly = light_dir[1] * inv;
	float lz = light_dir[2] * inv;

	int nr = 0;
	for (int i = 0; i < 6; i++) {
		const float *p = cam_frustum[i];
		if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f)
			continue;
		// Retain only camera planes facing away from light propagation:
		// any point outside such a plane has shadow ray P + t*L (t >= 0) moving
		// strictly further outside and can never enter the camera frustum.
		float dot = p[0] * lx + p[1] * ly + p[2] * lz;
		if (dot <= -1e-4f) {
			out[nr][0] = p[0];
			out[nr][1] = p[1];
			out[nr][2] = p[2];
			out[nr][3] = p[3];
			nr++;
		}
	}
	return nr;
}

static bool render_shadow_map(struct RE_plugin *plugin, mat4 light_space_transform)
{
	bool has_shadow_frustum = calc_shadow_light_transform(plugin, light_space_transform);
	if (!has_shadow_frustum) {
		glm_mat4_identity(light_space_transform);
		return false;
	}

	struct RE_renderer *r = plugin->renderer;

	float light_frustum[6][4];
	bool light_frustum_valid = extract_frustum_planes(light_space_transform, light_frustum);
	float shadow_cam_planes[6][4];
	int nr_shadow_cam_planes = r->cam_frustum_valid
		? build_shadow_cam_planes(r->cam_frustum, plugin->shadow_map_light_dir, shadow_cam_planes)
		: 0;

	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r->shadow.fbo);
	glViewport(0, 0, SHADOW_WIDTH, SHADOW_HEIGHT);
	glDepthMask(GL_TRUE);
	glClear(GL_DEPTH_BUFFER_BIT);
	glUseProgram(r->shadow.program);

	glUniformMatrix4fv(r->shadow.view_transform, 1, GL_FALSE, light_space_transform[0]);

	glEnable(GL_DEPTH_TEST);

	// Render the shadow casters.
	for (int i = 0; i < plugin->nr_instances; i++) {
		struct RE_instance *inst = plugin->instances[i];
		if (!inst || !inst->draw || !inst->make_shadow || !inst->model)
			continue;
		if (inst->cull_world_aabb_valid) {
			if (light_frustum_valid && !aabb_in_frustum(inst->cull_world_aabb, light_frustum, 0.0f))
				continue;
			if (nr_shadow_cam_planes > 0 &&
			    !aabb_in_frustum_n(inst->cull_world_aabb, shadow_cam_planes, nr_shadow_cam_planes, 0.0f))
				continue;
		}
		struct model *model = inst->model;
		bool want_bones = inst->type == RE_ITYPE_SKINNED && model->nr_bones > 0 && inst->motion;
		if (want_bones) {
			RE_instance_upload_bones(inst);
			bind_bone_texture(inst->bone_transforms_texture);
		}
		glUniformMatrix4fv(r->shadow.local_transform, 1, GL_FALSE, inst->local_transform[0]);
		bool cull_meshes = (light_frustum_valid || nr_shadow_cam_planes > 0) && model->nr_meshes > 1;
		for (int j = 0; j < model->nr_meshes; j++) {
			struct mesh *mesh = &model->meshes[j];
			if ((mesh->flags & MESH_NOMAKESHADOW) || mesh->hidden || RE_instance_is_mesh_hidden(inst, j))
				continue;
			if (cull_meshes && (!want_bones || !mesh->has_bones) && aabb_is_valid_finite(mesh->aabb)) {
				vec3 mesh_world_aabb[2];
				glm_aabb_transform(mesh->aabb, inst->local_transform, mesh_world_aabb);
				if (light_frustum_valid && !aabb_in_frustum(mesh_world_aabb, light_frustum, 0.0f))
					continue;
				if (nr_shadow_cam_planes > 0 &&
				    !aabb_in_frustum_n(mesh_world_aabb, shadow_cam_planes, nr_shadow_cam_planes, 0.0f))
					continue;
			}
			glUniform1i(r->shadow.has_bones, (want_bones && mesh->has_bones) ? GL_TRUE : GL_FALSE);
			glBindVertexArray(mesh->vao);
			if (mesh->nr_indices > 0)
				glDrawElements(GL_TRIANGLES, mesh->nr_indices, GL_UNSIGNED_SHORT, NULL);
			else
				glDrawArrays(GL_TRIANGLES, 0, mesh->nr_vertices);
		}
		glBindVertexArray(0);
	}

	glDisable(GL_DEPTH_TEST);
	glUseProgram(0);
	return true;
}

static void render_outlines(struct RE_plugin *plugin, mat4 view_transform)
{
	if (plugin->draw_options[RE_DRAW_OPTION_EDGE] == 0)
		return;
	struct RE_renderer *r = plugin->renderer;
	struct outline_renderer *or = &r->outline;
	if (!or->program)
		return;
	glUseProgram(or->program);
	glUniformMatrix4fv(or->view_transform, 1, GL_FALSE, view_transform[0]);
	glUniformMatrix4fv(or->proj_transform, 1, GL_FALSE, plugin->proj_transform[0]);

	// SealEngine ignores the per-mesh edge parameters from .opr and uses
	// a single plugin-wide edge length and color.
	bool seal_edge = plugin->version >= RE_SEAL_PLUGIN;
	float seal_thickness = 0.0f;
	if (seal_edge) {
		glUniform3fv(or->outline_color, 1, plugin->edge_color);
		seal_thickness = plugin->edge_length * (1.f - plugin->edge_reduction_rate);
		glUniform1f(or->outline_thickness, seal_thickness);
	}

	glCullFace(GL_FRONT);
	for (int i = 0; i < plugin->nr_instances; i++) {
		struct RE_instance *inst = plugin->instances[i];
		if (!inst || !inst->draw || !inst->draw_edge || !inst->model || inst->culled_outline)
			continue;
		struct model *model = inst->model;
		bool want_bones = inst->type == RE_ITYPE_SKINNED && model->nr_bones > 0 && inst->motion;
		if (want_bones) {
			RE_instance_upload_bones(inst);
			bind_bone_texture(inst->bone_transforms_texture);
		}
		glUniformMatrix4fv(or->local_transform, 1, GL_FALSE, inst->local_transform[0]);
		glUniformMatrix3fv(or->normal_transform, 1, GL_FALSE, inst->normal_transform[0]);
		bool cull_meshes = r->cam_frustum_valid && model->nr_meshes > 1;
		for (int j = 0; j < model->nr_meshes; j++) {
			struct mesh *mesh = &model->meshes[j];
			if ((mesh->flags & MESH_NO_EDGE) || mesh->hidden || RE_instance_is_mesh_hidden(inst, j))
				continue;
			if (cull_meshes && (!want_bones || !mesh->has_bones) && aabb_is_valid_finite(mesh->aabb)) {
				float mesh_pad = seal_edge ? fabsf(seal_thickness) : fabsf(mesh->outline_thickness);
				if (isfinite(mesh_pad)) {
					vec3 mesh_world_aabb[2];
					glm_aabb_transform(mesh->aabb, inst->local_transform, mesh_world_aabb);
					if (!aabb_in_frustum(mesh_world_aabb, r->cam_frustum, mesh_pad))
						continue;
				}
			}
			glUniform1i(or->has_bones, (want_bones && mesh->has_bones) ? GL_TRUE : GL_FALSE);
			if (!seal_edge) {
				glUniform3fv(or->outline_color, 1, mesh->outline_color);
				glUniform1f(or->outline_thickness, mesh->outline_thickness);
			}
			glBindVertexArray(mesh->vao);
			if (mesh->nr_indices > 0)
				glDrawElements(GL_TRIANGLES, mesh->nr_indices, GL_UNSIGNED_SHORT, NULL);
			else
				glDrawArrays(GL_TRIANGLES, 0, mesh->nr_vertices);
		}
		glBindVertexArray(0);
	}
	glCullFace(GL_BACK);
	glUseProgram(r->program);
}

static void render_back_cg(struct texture *dst, struct RE_back_cg *bcg, struct RE_renderer *r)
{
	if (!bcg->show || !bcg->texture.handle)
		return;
	int sw = bcg->texture.w;
	int sh = bcg->texture.h;
	gfx_copy_stretch_blend_amap_alpha(dst, bcg->x, bcg->y, sw * bcg->mag, sh * bcg->mag, &bcg->texture, 0, 0, sw, sh, bcg->blend_rate * 255);
}

static void setup_light_scattering(struct RE_plugin *plugin)
{
	struct re_frame_uniforms *f = &plugin->renderer->frame_uniforms;
	if (plugin->version >= RE_SEAL_PLUGIN) {
		const float *lp = plugin->light_params;
		f->ls_params[0] = lp[SEAL_LP_LS_BETA_R];
		f->ls_params[1] = lp[SEAL_LP_LS_BETA_M];
		f->ls_params[2] = lp[SEAL_LP_LS_G];
		f->ls_params[3] = lp[SEAL_LP_LS_DISTANCE];
		f->ls_light_dir[0] = lp[SEAL_LP_LS_LIGHT_VEC];
		f->ls_light_dir[1] = lp[SEAL_LP_LS_LIGHT_VEC + 1];
		f->ls_light_dir[2] = -lp[SEAL_LP_LS_LIGHT_VEC + 2];
		memcpy(f->ls_light_color, &lp[SEAL_LP_LS_LIGHT_COLOR], sizeof(f->ls_light_color));
		memcpy(f->ls_sun_color, &lp[SEAL_LP_LS_SUN_COLOR], sizeof(f->ls_sun_color));
	} else {
		f->ls_params[0] = plugin->ls_beta_r;
		f->ls_params[1] = plugin->ls_beta_m;
		f->ls_params[2] = plugin->ls_g;
		f->ls_params[3] = plugin->ls_distance;
		memcpy(f->ls_light_dir, plugin->ls_light_dir, sizeof(f->ls_light_dir));
		memcpy(f->ls_light_color, plugin->ls_light_color, sizeof(f->ls_light_color));
		memcpy(f->ls_sun_color, plugin->ls_sun_color, sizeof(f->ls_sun_color));
	}
}

static void setup_hemisphere_light(struct RE_plugin *plugin)
{
	struct re_frame_uniforms *f = &plugin->renderer->frame_uniforms;
	const float *lp = plugin->light_params;
	vec3 hemi_dir = {
		-lp[SEAL_LP_HEMI_VEC], -lp[SEAL_LP_HEMI_VEC + 1], lp[SEAL_LP_HEMI_VEC + 2]
	};
	if (glm_vec3_norm2(hemi_dir) > 1e-12f)
		glm_vec3_normalize(hemi_dir);
	else
		glm_vec3_copy((vec3){ 0.0f, 1.0f, 0.0f }, hemi_dir);
	f->has_hemi_light = true;
	memcpy(f->hemi_light_dir, hemi_dir, sizeof(f->hemi_light_dir));
	memcpy(f->hemi_sky_color, &lp[SEAL_LP_HEMI_SKY_COLOR], sizeof(f->hemi_sky_color));
	memcpy(f->hemi_mid_color, &lp[SEAL_LP_HEMI_MID_COLOR], sizeof(f->hemi_mid_color));
	memcpy(f->hemi_ground_color, &lp[SEAL_LP_HEMI_GROUND_COLOR], sizeof(f->hemi_ground_color));
	// SealEngine's specular uses the hemisphere light vector. hemi_dir points
	// toward the light, but the shader's specular formula expects the light
	// propagation direction.
	vec3 spec_dir;
	glm_vec3_negate_to(hemi_dir, spec_dir);
	f->has_specular_light_dir = true;
	memcpy(f->specular_light_dir, spec_dir, sizeof(f->specular_light_dir));
}

static float compute_tonemap_inv_white(const float *lp)
{
	float wp = lp[SEAL_LP_TONEMAP_WHITE_POINT];
	float a = lp[SEAL_LP_TONEMAP_A];
	float b = lp[SEAL_LP_TONEMAP_B];
	float c = lp[SEAL_LP_TONEMAP_C];
	float d = lp[SEAL_LP_TONEMAP_D];
	float e = lp[SEAL_LP_TONEMAP_E];
	float f = lp[SEAL_LP_TONEMAP_F];
	float white;
	if (fabsf(f) <= 1e-6f) {
		white = wp;
	} else {
		float denom = wp * (a * wp + b) + d * f;
		if (fabsf(denom) < 1e-6f)
			denom = 1.0f;
		white = ((wp * (a * wp + c * b) + d * e) / denom) - e / f;
	}
	if (!isfinite(white) || fabsf(white) < 1e-6f)
		return 0.0f;
	return 1.0f / white;
}

static void setup_tone_mapping(struct RE_plugin *plugin)
{
	struct re_frame_uniforms *f = &plugin->renderer->frame_uniforms;
	const float *lp = plugin->light_params;
	f->has_tonemap = true;
	memcpy(f->tonemap_param, &lp[SEAL_LP_TONEMAP_EXPOSURE_BIAS], sizeof(f->tonemap_param));
	memcpy(f->tonemap_param2, &lp[SEAL_LP_TONEMAP_C], sizeof(f->tonemap_param2));
	f->tonemap_inv_white = compute_tonemap_inv_white(lp);
}

static void setup_lights(struct RE_plugin *plugin)
{
	struct re_frame_uniforms *f = &plugin->renderer->frame_uniforms;
	const float *cam_pos = plugin->camera.override_active
		? plugin->camera.override_pos : plugin->camera.pos;
	memcpy(f->camera_pos, cam_pos, sizeof(f->camera_pos));
	memcpy(f->global_ambient, plugin->global_ambient, sizeof(f->global_ambient));
	int light_index = 0;
	for (int i = 0; i < plugin->nr_instances; i++) {
		struct RE_instance *inst = plugin->instances[i];
		if (!inst)
			continue;
		switch (inst->type) {
		case RE_ITYPE_DIRECTIONAL_LIGHT:
			if (light_index >= NR_DIR_LIGHTS) {
				WARNING("too many directional lights");
				break;
			}
			memcpy(f->dir_lights[light_index].dir, inst->vec, sizeof(f->dir_lights[light_index].dir));
			memcpy(f->dir_lights[light_index].diffuse, inst->diffuse, sizeof(f->dir_lights[light_index].diffuse));
			memcpy(f->dir_lights[light_index].globe_diffuse, inst->globe_diffuse, sizeof(f->dir_lights[light_index].globe_diffuse));
			light_index++;
			break;
		case RE_ITYPE_SPECULAR_LIGHT:
			f->has_specular_light_dir = true;
			memcpy(f->specular_light_dir, inst->vec, sizeof(f->specular_light_dir));
			break;
		default:
			break;
		}
	}
	for (; light_index < NR_DIR_LIGHTS; light_index++) {
		memset(&f->dir_lights[light_index], 0, sizeof(f->dir_lights[light_index]));
	}

	if (plugin->version >= RE_SEAL_PLUGIN)
		setup_hemisphere_light(plugin);
}

static int cmp_instances_by_z(const void *lhs, const void *rhs)
{
	struct RE_instance *l = *(struct RE_instance **)lhs;
	struct RE_instance *r = *(struct RE_instance **)rhs;
	float lz = l ? l->z_from_camera : FLT_MAX;
	float rz = r ? r->z_from_camera : FLT_MAX;
	return (lz > rz) - (lz < rz);  // ascending order.
}

static int sort_instances(struct RE_plugin *plugin, mat4 view_transform)
{
	struct RE_renderer *r = plugin->renderer;
	if (plugin->nr_instances > r->sorted_instances_cap) {
		r->sorted_instances_cap = plugin->nr_instances;
		r->sorted_instances = xrealloc(r->sorted_instances,
				(size_t)r->sorted_instances_cap * sizeof(struct RE_instance *));
	}
	struct RE_instance **instances = r->sorted_instances;
	int nr_visible = 0;

	for (int i = 0; i < plugin->nr_instances; i++) {
		struct RE_instance *inst = plugin->instances[i];
		if (!inst)
			continue;
		switch (inst->type) {
		case RE_ITYPE_STATIC:
		case RE_ITYPE_BILLBOARD:
			if (!inst->draw || inst->culled_main)
				continue;
			break;
		case RE_ITYPE_SKINNED:
			if (!inst->draw)
				continue;
			if (inst->culled_main && !(inst->shadow_volume_instance && inst->shadow_volume_instance->draw))
				continue;
			break;
		case RE_ITYPE_PARTICLE_EFFECT:
			if (inst->s3de_effect) {
				if (!inst->draw)
					continue;
			} else if (!inst->effect) {
				continue;
			}
			break;
		default:
			continue;
		}
		vec3 center;
		if (inst->model) {
			glm_aabb_center(inst->model->aabb, center);
			if (inst->local_transform_needs_update)
				RE_instance_update_local_transform(inst);
			glm_mat4_mulv3(inst->local_transform, center, 1.0, center);
		} else {
			glm_vec3_copy(inst->pos, center);
		}
		glm_mat4_mulv3(view_transform, center, 1.0f, center);
		inst->z_from_camera = center[2];
		instances[nr_visible++] = inst;
	}

	if (nr_visible > 1)
		qsort(instances, nr_visible, sizeof(struct RE_instance *), cmp_instances_by_z);
	return nr_visible;
}

void RE_update_model(struct RE_plugin *plugin)
{
	struct RE_renderer *r = plugin->renderer;
	if (!r || plugin->suspended)
		return;
	uint32_t timestamp = (uint32_t)vm_time();
	uint32_t elapsed = timestamp - r->last_frame_timestamp;
	if (elapsed > 250u)
		elapsed = 250u;
	RE_build_model(plugin, elapsed);
	r->last_frame_timestamp = timestamp;
}

static void reset_default_vertex_attribs(void)
{
	glVertexAttrib3f(VATTR_NORMAL, 0.0f, 0.0f, 1.0f);
	glVertexAttrib2f(VATTR_UV, 0.0f, 0.0f);
#ifdef __vita__
	glVertexAttrib4f(VATTR_BONE_INDEX, -1.0f, -1.0f, -1.0f, -1.0f);
#else
	glVertexAttribI4i(VATTR_BONE_INDEX, -1, -1, -1, -1);
#endif
	glVertexAttrib4f(VATTR_BONE_WEIGHT, 0.0f, 0.0f, 0.0f, 0.0f);
	glVertexAttrib2f(VATTR_LIGHT_UV, 0.0f, 0.0f);
	glVertexAttrib4f(VATTR_COLOR, 1.0f, 1.0f, 1.0f, 1.0f);
	glVertexAttrib4f(VATTR_TANGENT, 1.0f, 0.0f, 0.0f, 1.0f);
	glVertexAttrib1f(VATTR_BLEND_WEIGHT, 0.0f);
	glVertexAttrib2f(VATTR_BLEND_UV, 0.0f, 0.0f);
}

void RE_render(struct sact_sprite *sp)
{
	struct RE_plugin *plugin = (struct RE_plugin *)sp->plugin;
	struct RE_renderer *r = plugin->renderer;
	if (!r || plugin->suspended)
		return;

	reset_default_vertex_attribs();

	r->particle_batch.nr_quads = 0;
	r->particle_batch.vbo_needs_orphan = true;

	sprite_dirty(sp);
	struct texture *texture = sprite_get_texture(sp);
	if (!texture || texture->w <= 0 || texture->h <= 0 || !texture->handle || !r->depth_buffer) {
		WARNING("Skipping 3D render with incomplete target texture/depth buffer");
		return;
	}

	mat4 view_transform;
	RE_calc_view_matrix(&plugin->camera, NULL, view_transform);
	mat4 vp_transform;
	glm_mat4_mul(plugin->proj_transform, view_transform, vp_transform);
	r->cam_frustum_valid = extract_frustum_planes(vp_transform, r->cam_frustum);

	mat3 bb_rot;
	glm_mat4_pick3t(view_transform, bb_rot);
	bool seal_edge = plugin->version >= RE_SEAL_PLUGIN;
	float seal_outline_pad = fabsf(plugin->edge_length * (1.f - plugin->edge_reduction_rate));

	for (int i = 0; i < plugin->nr_instances; i++) {
		struct RE_instance *inst = plugin->instances[i];
		if (!inst)
			continue;
		inst->cull_world_aabb_valid = false;
		inst->culled_main = false;
		inst->culled_outline = false;

		if (!inst->draw && inst->type != RE_ITYPE_PARTICLE_EFFECT)
			continue;
		if (inst->type == RE_ITYPE_PARTICLE_EFFECT && inst->s3de_effect && !inst->draw)
			continue;

		if (inst->local_transform_needs_update)
			RE_instance_update_local_transform(inst);
		if (inst->type == RE_ITYPE_SKINNED && inst->motion && inst->bones_dirty)
			RE_instance_sync_bones(inst);

		if (inst->type == RE_ITYPE_STATIC || inst->type == RE_ITYPE_SKINNED) {
			if (!inst->model)
				continue;
			bool use_anim = (inst->type == RE_ITYPE_SKINNED && inst->motion &&
					inst->model->nr_bones > 0 && inst->anim_aabb_valid);
			vec3 local_aabb[2];
			if (use_anim) {
				glm_vec3_copy(inst->anim_aabb[0], local_aabb[0]);
				glm_vec3_copy(inst->anim_aabb[1], local_aabb[1]);
			} else {
				glm_vec3_copy(inst->model->aabb[0], local_aabb[0]);
				glm_vec3_copy(inst->model->aabb[1], local_aabb[1]);
			}
			if (aabb_is_valid_finite(local_aabb)) {
				glm_aabb_transform(local_aabb, inst->local_transform, inst->cull_world_aabb);
				if (aabb_is_valid_finite(inst->cull_world_aabb)) {
					inst->cull_world_aabb_valid = true;
					if (r->cam_frustum_valid) {
						inst->culled_main = !aabb_in_frustum(inst->cull_world_aabb, r->cam_frustum, 0.0f);
						float outline_pad = seal_edge ? seal_outline_pad : inst->model->max_outline_thickness;
						if (isfinite(outline_pad))
							inst->culled_outline = !aabb_in_frustum(inst->cull_world_aabb, r->cam_frustum, outline_pad);
					}
				}
			}
		} else if (inst->type == RE_ITYPE_BILLBOARD) {
			mat4 bb_transform;
			glm_translate_make(bb_transform, inst->pos);
			glm_mat4_ins3(bb_rot, bb_transform);
			glm_scale(bb_transform, inst->scale);

			vec3 local_aabb[2];
			glm_aabb_invalidate(local_aabb);
			for (int v = 0; v < 4; v++) {
				glm_vec3_minv(local_aabb[0], inst->vertex_pos[v], local_aabb[0]);
				glm_vec3_maxv(local_aabb[1], inst->vertex_pos[v], local_aabb[1]);
			}
			if (aabb_is_valid_finite(local_aabb)) {
				glm_aabb_transform(local_aabb, bb_transform, inst->cull_world_aabb);
				if (aabb_is_valid_finite(inst->cull_world_aabb)) {
					inst->cull_world_aabb_valid = true;
					if (r->cam_frustum_valid)
						inst->culled_main = !aabb_in_frustum(inst->cull_world_aabb, r->cam_frustum, 0.0f);
				}
			}
		}
	}

	mat4 shadow_transform;
	bool shadow_map_valid = false;
	if (plugin->shadow_mode)
		shadow_map_valid = render_shadow_map(plugin, shadow_transform);
	else
		glm_mat4_identity(shadow_transform);

	bool has_back_cg = false;
	for (int i = 0; i < RE_NR_BACK_CGS; i++) {
		if (plugin->back_cg[i].show && plugin->back_cg[i].texture.handle) {
			has_back_cg = true;
			break;
		}
	}
	if (has_back_cg) {
		gfx_begin_draw_target(texture);
		glDisable(GL_DEPTH_TEST);
		glViewport(0, 0, texture->w, texture->h);
		glClearColor(0.f, 0.f, 0.f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT);
		for (int i = 0; i < RE_NR_BACK_CGS; i++)
			render_back_cg(texture, &plugin->back_cg[i], r);
		gfx_end_draw_target();
	}
	reset_default_vertex_attribs();

	if (!r->fbo)
		glGenFramebuffers(1, &r->fbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, r->fbo);
	if (r->fbo_color_tex != texture->handle || r->fbo_depth_rbo != r->depth_buffer ||
	    r->fbo_w != texture->w || r->fbo_h != texture->h) {
		glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture->handle, 0);
		glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, r->depth_buffer);
		GLenum fbo_status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
		if (fbo_status != GL_FRAMEBUFFER_COMPLETE) {
			WARNING("Incomplete 3D framebuffer: 0x%x", fbo_status);
			r->fbo_color_tex = 0;
			r->fbo_depth_rbo = 0;
			gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, 0);
			return;
		}
		r->fbo_color_tex = texture->handle;
		r->fbo_depth_rbo = r->depth_buffer;
		r->fbo_w = texture->w;
		r->fbo_h = texture->h;
	}
	glViewport(0, 0, texture->w, texture->h);
	glDepthMask(GL_TRUE);
	if (has_back_cg) {
		glClear(GL_DEPTH_BUFFER_BIT);
	} else {
		glClearColor(0.f, 0.f, 0.f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	}

	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glDepthFunc(GL_LESS);
	glEnable(GL_BLEND);

	// Tweak the projection transform so that the rendering result is vertically
	// flipped. If we render the scene normally, the resulting image will be
	// bottom-up (the first pixel is at the bottom-left), but we want a top-down
	// image (the first pixel is at the top-left). This changes the coordinate
	// system from right-handed to left-handed, we also need to reverse the
	// winding order.
	plugin->proj_transform[1][1] *= -1;
	glFrontFace(GL_CW);

	// Reset and prime the per-pass GL state cache and frame-constant uniforms.
	re_gl_state_reset(r);
	r->gl_state.cull_face = true;
	r->gl_state.cull_face_valid = true;
	r->gl_state.depth_mask = true;
	r->gl_state.depth_mask_valid = true;
	r->gl_state.depth_func = GL_LESS;
	r->gl_state.depth_func_valid = true;
	r->gl_state.blend_enabled = true;
	r->gl_state.blend_enabled_valid = true;

	memset(&r->frame_uniforms, 0, sizeof(r->frame_uniforms));
	memcpy(r->frame_uniforms.view_transform, view_transform[0], sizeof(r->frame_uniforms.view_transform));
	memcpy(r->frame_uniforms.proj_transform, plugin->proj_transform[0], sizeof(r->frame_uniforms.proj_transform));
	memcpy(r->frame_uniforms.shadow_transform, shadow_transform[0], sizeof(r->frame_uniforms.shadow_transform));
	r->frame_uniforms.shadow_bias = plugin->shadow_bias;
	r->frame_uniforms.shadow_map_valid = shadow_map_valid;
	r->frame_uniforms.fog_mode = plugin->fog_mode;
	r->frame_uniforms.fog_type = plugin->fog_type;
	if (plugin->fog_mode) {
		switch (plugin->fog_type) {
		case RE_FOG_NONE:
			break;
		case RE_FOG_LINEAR:
			r->frame_uniforms.fog_near = plugin->fog_near;
			r->frame_uniforms.fog_far = plugin->fog_far;
			memcpy(r->frame_uniforms.fog_color, plugin->fog_color, sizeof(r->frame_uniforms.fog_color));
			break;
		case RE_FOG_LIGHT_SCATTERING:
			setup_light_scattering(plugin);
			break;
		}
	}

	setup_lights(plugin);
	if (plugin->version >= RE_SEAL_PLUGIN)
		setup_tone_mapping(plugin);

	// Sort visible instances by z-order.
	int nr_sorted = sort_instances(plugin, view_transform);
	struct RE_instance **sorted_instances = r->sorted_instances;

	// Render opaque instances, from nearest to farthest.
	for (int i = nr_sorted - 1; i >= 0; i--) {
		struct RE_instance *inst = sorted_instances[i];
		if (!inst)
			continue;
		render_instance(inst, r, view_transform, DRAW_OPAQUE);
	}

	// Render transparent instances, from farthest to nearest.
	for (int i = 0; i < nr_sorted; i++) {
		struct RE_instance *inst = sorted_instances[i];
		if (!inst)
			continue;
		render_instance(inst, r, view_transform, DRAW_TRANSPARENT);
	}
	particle_batch_flush(r, plugin);

	// Cleanly unbind main-pass resources and invalidate the state cache before
	// outlines and 2D/Parts teardown.
	re_end_main_pass(r);

	// Restore standard alpha blend before outlines (additive transparent draws change blend func).
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);

	// Render outlines.
	render_outlines(plugin, view_transform);

	plugin->proj_transform[1][1] *= -1;
	glFrontFace(GL_CCW);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glUseProgram(0);
#ifdef USE_GLES
	const GLenum depth_att = GL_DEPTH_ATTACHMENT;
	glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &depth_att);
#elif defined(GL_VERSION_4_3)
	if (glInvalidateFramebuffer) {
		const GLenum depth_att = GL_DEPTH_ATTACHMENT;
		glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &depth_att);
	}
#endif
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, 0);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glActiveTexture(GL_TEXTURE0);
}

struct height_detector {
	GLushort *buf;
	vec3 aabb[2];
};

struct height_detector *RE_renderer_create_height_detector(struct RE_renderer *r, struct model *model)
{
	if (!r || !model)
		return NULL;
	vec3 aabb[2];
	memcpy(aabb, model->aabb, sizeof(aabb));
	if (aabb[0][0] > aabb[1][0] || aabb[0][1] > aabb[1][1] || aabb[0][2] > aabb[1][2])
		return NULL;

	struct height_detector *hd = xcalloc(1, sizeof(struct height_detector));
	// Add some Y padding.
	aabb[0][1] -= 1.0f;
	aabb[1][1] += 1.0f;
	memcpy(hd->aabb, aabb, sizeof(aabb));

	// Set up an orthographic projection matrix looking down the instance from
	// right above.
	mat4 view_matrix, proj_matrix;
	glm_mat4_identity(view_matrix);
	glm_rotate_x(view_matrix, glm_rad(90.0f), view_matrix);
	glm_aabb_transform(aabb, view_matrix, aabb);
	glm_ortho_aabb(aabb, proj_matrix);

	GLint orig_draw_fbo = 0, orig_read_fbo = 0, orig_viewport[4];
	GLint orig_active_tex = GL_TEXTURE0, orig_program = 0, orig_depth_func = GL_LESS;
	GLboolean orig_cull = glIsEnabled(GL_CULL_FACE);
	GLboolean orig_scissor = glIsEnabled(GL_SCISSOR_TEST);
	GLboolean orig_blend = glIsEnabled(GL_BLEND);
	GLboolean orig_depth_test = glIsEnabled(GL_DEPTH_TEST);
	GLboolean orig_depth_mask = GL_TRUE;
	GLboolean orig_color_mask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &orig_draw_fbo);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &orig_read_fbo);
	glGetIntegerv(GL_VIEWPORT, orig_viewport);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &orig_active_tex);
	glGetIntegerv(GL_CURRENT_PROGRAM, &orig_program);
	glGetIntegerv(GL_DEPTH_FUNC, &orig_depth_func);
	glGetBooleanv(GL_DEPTH_WRITEMASK, &orig_depth_mask);
	glGetBooleanv(GL_COLOR_WRITEMASK, orig_color_mask);

	// Since OpenGL ES does not allow reading from depth textures, create an
	// unsigned integer color texture and render quantized depth values into it.
	GLuint color_texture = 0;
	glGenTextures(1, &color_texture);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, color_texture);
#ifdef __vita__
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, SHADOW_WIDTH, SHADOW_HEIGHT, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
#else
	glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, SHADOW_WIDTH, SHADOW_HEIGHT, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
#endif
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
	glBindTexture(GL_TEXTURE_2D, 0);

	glBindFramebuffer(GL_FRAMEBUFFER, r->shadow.fbo);
	GLenum draw_buffers[1] = { GL_COLOR_ATTACHMENT0 };
	glDrawBuffers(1, draw_buffers);
	glReadBuffer(GL_COLOR_ATTACHMENT0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_texture, 0);

	GLenum fbo_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if (fbo_status != GL_FRAMEBUFFER_COMPLETE) {
		WARNING("Incomplete height detector framebuffer: 0x%x", fbo_status);
		free(hd);
		hd = NULL;
		goto restore;
	}

	glViewport(0, 0, SHADOW_WIDTH, SHADOW_HEIGHT);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_TRUE);
	glDepthFunc(GL_LESS);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

#ifdef __vita__
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
#else
	GLuint zero[4] = { 0, 0, 0, 0 };
	glClearBufferuiv(GL_COLOR, 0, zero);
	glClear(GL_DEPTH_BUFFER_BIT);
#endif
	glUseProgram(r->shadow.program);
	glUniformMatrix4fv(r->shadow.local_transform, 1, GL_FALSE, view_matrix[0]);
	glUniformMatrix4fv(r->shadow.view_transform, 1, GL_FALSE, proj_matrix[0]);
	glUniform1i(r->shadow.has_bones, GL_FALSE);

	// Render the model.
	for (int i = 0; i < model->nr_meshes; i++) {
		struct mesh *mesh = &model->meshes[i];
		if ((mesh->flags & MESH_NO_HEIGHT_DETECTION) || mesh->hidden)
			continue;
		glBindVertexArray(mesh->vao);
		if (mesh->nr_indices > 0)
			glDrawElements(GL_TRIANGLES, mesh->nr_indices, GL_UNSIGNED_SHORT, NULL);
		else
			glDrawArrays(GL_TRIANGLES, 0, mesh->nr_vertices);
	}
	glBindVertexArray(0);
	glFinish();

	// OpenGL ES 3.0.6 Table 4.5 only guarantees (GL_RGBA_INTEGER, GL_UNSIGNED_INT)
	// for unsigned-integer color buffer readback; unpack the R channel to uint16.
	size_t nr_pixels = (size_t)SHADOW_WIDTH * SHADOW_HEIGHT;
	hd->buf = xcalloc(nr_pixels, sizeof(GLushort));
#ifdef __vita__
	GLubyte *rgba_buf = xcalloc(nr_pixels * 4, sizeof(GLubyte));
	glReadPixels(0, 0, SHADOW_WIDTH, SHADOW_HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, rgba_buf);
	for (size_t i = 0; i < nr_pixels; i++)
		hd->buf[i] = (GLushort)(((unsigned)rgba_buf[i * 4] << 8) | (unsigned)rgba_buf[i * 4 + 1]);
	free(rgba_buf);
#else
	GLuint *rgba_buf = xcalloc(nr_pixels * 4, sizeof(GLuint));
	glReadPixels(0, 0, SHADOW_WIDTH, SHADOW_HEIGHT, GL_RGBA_INTEGER, GL_UNSIGNED_INT, rgba_buf);
	for (size_t i = 0; i < nr_pixels; i++)
		hd->buf[i] = (GLushort)rgba_buf[i * 4];
	free(rgba_buf);
#endif

restore:
	if (orig_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
	if (orig_scissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
	if (orig_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
	if (orig_depth_test) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
	glDepthMask(orig_depth_mask);
	glDepthFunc((GLenum)orig_depth_func);
	glColorMask(orig_color_mask[0], orig_color_mask[1], orig_color_mask[2], orig_color_mask[3]);
	glUseProgram((GLuint)orig_program);
	GLenum none = GL_NONE;
	glDrawBuffers(1, &none);
	glReadBuffer(GL_NONE);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)orig_draw_fbo);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)orig_read_fbo);
	glViewport(orig_viewport[0], orig_viewport[1], orig_viewport[2], orig_viewport[3]);

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, 0);
	glDeleteTextures(1, &color_texture);
	glActiveTexture((GLenum)orig_active_tex);
	return hd;
}

void RE_renderer_free_height_detector(struct height_detector *hd)
{
	if (!hd)
		return;
	free(hd->buf);
	free(hd);
}

bool RE_renderer_detect_height(struct height_detector *hd, float x, float z, float *y_out)
{
	if (!hd || !hd->buf)
		return false;
	float minx = hd->aabb[0][0];
	float maxx = hd->aabb[1][0];
	float miny = hd->aabb[0][1];
	float maxy = hd->aabb[1][1];
	float minz = hd->aabb[0][2];
	float maxz = hd->aabb[1][2];
	if (maxx <= minx || maxz <= minz)
		return false;
	if (x < minx || x > maxx || z < minz || z > maxz)
		return false;
	int px = glm_percent(minx, maxx, x) * SHADOW_WIDTH;
	int pz = glm_percent(maxz, minz, z) * SHADOW_HEIGHT;
	if (px < 0)
		px = 0;
	else if (px >= SHADOW_WIDTH)
		px = SHADOW_WIDTH - 1;
	if (pz < 0)
		pz = 0;
	else if (pz >= SHADOW_HEIGHT)
		pz = SHADOW_HEIGHT - 1;
	GLushort val = hd->buf[pz * SHADOW_WIDTH + px];
	if (!val)
		return false;
	*y_out = glm_lerp(maxy, miny, val / 65535.0f);
	return true;
}
