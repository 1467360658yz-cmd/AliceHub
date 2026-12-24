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

#define GFX_DRAW_IMPL
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <string.h>
#include <SDL.h>
#include "gfx/gl.h"
#include <cglm/cglm.h>

#include "gfx/gfx.h"
#include "gfx/font.h"
#include "gfx/private.h"
#include "gfx/shader_cache.h"
#include "system4.h"

#ifndef M_PI
#define M_PI (3.14159265358979323846)
#endif

struct copy_shader {
	Shader s;
	GLint bot_left;
	GLint top_right;
	// optional
	GLint color;
	GLint threshold;
	GLint threshold2;
};

struct copy_data {
	int dx, dy, sx, sy, w, h;
	int vpx, vpy, vpw, vph;
	int sw, sh; // used to compute scale factor for stretch
	// optional
	float r, g, b, a;
	float threshold;
	float threshold2;
	GLuint dst_texture;
	int blur_dx, blur_dy, blur_radius, blur_mode;
#ifdef __vita__
	float vita_mul[4];
	float vita_add[4];
	int vita_use_tex;
#endif
};

#define ROTATE_DATA(dst, _sx, _sy, _w, _h)		\
	{ .dx = 0, .dy = 0, .sx=_sx, .sy=_sy, .w=_w, .h=_h, .sw=_w, .sh=_h, .vpx=0, .vpy=0, .vpw=dst->w, .vph=dst->h }

// set copy_data required for a stretch operation
#define STRETCH_DATA(_dx, _dy, _dw, _dh, _sx, _sy, _sw, _sh)		\
	{ .dx=_dx, .dy=_dy, .sx=_sx, .sy=_sy, .w=_dw, .h=_dh, .sw=_sw, .sh=_sh, .vpx=_dx, .vpy=_dy, .vpw=_dw, .vph=_dh }

// set copy_data required for a simple copy operation
#define COPY_DATA(_dx, _dy, _sx, _sy, _w, _h)			\
	STRETCH_DATA(_dx, _dy, _w, _h, _sx, _sy, _w, _h)

static struct copy_shader copy_shader;
static Shader copy_straight_alpha_shader;
static GLint copy_straight_alpha_dst;
static GLint copy_straight_alpha_origin;
static struct copy_shader copy_color_reverse_shader;
static struct copy_shader copy_key_shader;
static struct copy_shader copy_alpha_key_shader;
static struct copy_shader copy_use_amap_under_shader;
static struct copy_shader copy_use_amap_border_shader;
static struct copy_shader copy_grayscale_shader;
static struct copy_shader blend_amap_color_shader;
static struct copy_shader blend_amap_alpha_bright_shader;
static struct copy_shader blend_use_amap_color_shader;
static struct copy_shader fill_shader;
static struct copy_shader fill_amap_over_border_shader;
static struct copy_shader fill_amap_under_border_shader;
static struct copy_shader fill_amap_gradation_ud_shader;
static struct copy_shader hitbox_shader;
static struct copy_shader hitbox_noblend_shader;
static struct copy_shader amap_saturate_shader;
static struct copy_shader blend_rmap_color_shader;
static struct copy_shader dilate_shader;

struct box_blur_shader {
	Shader s;
	GLint rect_min;
	GLint rect_max;
	GLint blur_dir;
	GLint blur_radius;
	GLint blur_mode;
};
static struct box_blur_shader box_blur_shader;

#define GLYPH_ATLAS_SIZE 1024
#define GLYPH_ATLAS_PAD 1
#define GLYPH_ATLAS_MAX_TILE 512
#ifdef __vita__
#define GLYPH_ATLAS_MAX_PAGES 2
#elif defined(__SWITCH__)
#define GLYPH_ATLAS_MAX_PAGES 4
#else
#define GLYPH_ATLAS_MAX_PAGES 8
#endif
#define GLYPH_ATLAS_MAX_SHELVES 128

struct glyph_atlas_shelf {
	int y;
	int h;
	int next_x;
};

struct glyph_atlas_page {
	Texture tex;
	uint32_t gen;
	uint64_t last_used;
	int next_y;
	int nr_shelves;
	struct glyph_atlas_shelf shelves[GLYPH_ATLAS_MAX_SHELVES];
};

static struct glyph_atlas_page glyph_atlas_pages[GLYPH_ATLAS_MAX_PAGES];
static uint64_t glyph_atlas_lru_clock = 0;
static struct {
	bool valid;
	int page;
	uint32_t gen;
	Rectangle rect;
} glyph_atlas_last_alloc;

#define GLYPH_BATCH_CAP 256
#define GLYPH_BATCH_VBO_RING_SIZE 6

struct glyph_batch_vertex {
	float pos[2];
	float uv[2];
	float uv_bounds[4];
};
_Static_assert(sizeof(struct glyph_batch_vertex) == 32, "glyph_batch_vertex must be 32 bytes");

struct glyph_batch_shader {
	GLuint program;
	GLint view_transform;
	GLint tex;
	GLint color;
	GLint threshold;
#ifdef __vita__
	GLint vita_tex_size;
#endif
};

static struct glyph_batch_shader glyph_batch_rmap_shader;
static struct glyph_batch_shader glyph_batch_dilate_shader;

static struct {
	bool initialized;
	GLuint vaos[GLYPH_BATCH_VBO_RING_SIZE];
	GLuint vbos[GLYPH_BATCH_VBO_RING_SIZE];
	GLuint ebo;
	int vbo_ring_idx;
} glyph_batch_gl;

static struct {
	bool active;
	bool clipped_empty;
	Texture *dst;
	SDL_Color color;
	float bold_width;
	int render_mode;
	int sc_x0, sc_y0, sc_x1, sc_y1;
	GLuint tex;
	int tex_w, tex_h;
	int count;
	struct glyph_batch_vertex verts[GLYPH_BATCH_CAP * 4];
} glyph_batch;

static const GLchar glyph_batch_vs_src[] =
	"uniform mat4 view_transform;\n"
	"in vec2 a_pos;\n"
	"in vec2 a_uv;\n"
	"in vec4 a_uv_bounds;\n"
	"out vec2 tex_coord;\n"
	"flat out vec4 v_uv_bounds;\n"
	"void main() {\n"
	"\tgl_Position = view_transform * vec4(a_pos, 0.0, 1.0);\n"
	"\ttex_coord = a_uv;\n"
	"\tv_uv_bounds = a_uv_bounds;\n"
	"}\n";

static const GLchar glyph_batch_rmap_fs_src[] =
	"uniform sampler2D tex;\n"
	"uniform vec4 color;\n"
	"in vec2 tex_coord;\n"
	"flat in vec4 v_uv_bounds;\n"
	"out vec4 frag_color;\n"
	"void main() {\n"
	"\tvec2 sc = clamp(tex_coord, v_uv_bounds.xy, v_uv_bounds.zw);\n"
	"\tfloat a = texture(tex, sc).r;\n"
	"\tif (a < color.a)\n"
	"\t\tdiscard;\n"
	"\tfrag_color = vec4(color.rgb, a);\n"
	"}\n";

static const GLchar glyph_batch_dilate_fs_src[] =
	"uniform sampler2D tex;\n"
	"uniform float threshold;\n"
	"uniform vec4 color;\n"
	"in vec2 tex_coord;\n"
	"flat in vec4 v_uv_bounds;\n"
	"out vec4 frag_color;\n"
	"void main() {\n"
	"\tint size = int(floor(threshold));\n"
	"\tint cutoff = size + 1;\n"
	"\tfloat edge_weight = fract(threshold) / 4.0;\n"
	"\tvec2 tex_size = vec2(textureSize(tex, 0).xy);\n"
	"\tfloat max_dist = ceil(threshold);\n"
	"\tfloat a_out = 0.0;\n"
	"\tfor (int x = -cutoff; x <= cutoff; x++) {\n"
	"\t\tfor (int y = -cutoff; y <= cutoff; y++) {\n"
	"\t\t\tfloat d = distance(vec2(x, y), vec2(0.0, 0.0));\n"
	"\t\t\tif (d > max_dist)\n"
	"\t\t\t\tcontinue;\n"
	"\t\t\tvec2 sc = clamp(tex_coord + vec2(x, y) / tex_size, v_uv_bounds.xy, v_uv_bounds.zw);\n"
	"\t\t\tfloat a = texture(tex, sc).r;\n"
	"\t\t\tif (d > float(size))\n"
	"\t\t\t\ta *= edge_weight;\n"
	"\t\t\ta_out += a;\n"
	"\t\t}\n"
	"\t}\n"
	"\tif (a_out < color.a)\n"
	"\t\tdiscard;\n"
	"\tfrag_color = vec4(color.rgb, min(a_out, 1.0));\n"
	"}\n";

static const struct gfx_shader_attrib glyph_batch_attribs[] = {
	{ 0, "a_pos" },
	{ 1, "a_uv" },
	{ 2, "a_uv_bounds" },
};

#define FILL_BATCH_CAP 1024
#define FILL_BATCH_VBO_RING_SIZE 6

struct fill_batch_vertex {
	float pos[2];
	float color[4];
};
_Static_assert(sizeof(struct fill_batch_vertex) == 24, "fill_batch_vertex must be 24 bytes");

struct fill_batch_shader {
	GLuint program;
	GLint view_transform;
};

static struct fill_batch_shader fill_batch_shader;

static struct {
	bool initialized;
	GLuint vaos[FILL_BATCH_VBO_RING_SIZE];
	GLuint vbos[FILL_BATCH_VBO_RING_SIZE];
	GLuint ebo;
	int vbo_ring_idx;
	struct fill_batch_vertex verts[FILL_BATCH_CAP * 4];
} fill_batch_gl;

static const GLchar fill_batch_vs_src[] =
	"uniform mat4 view_transform;\n"
	"in vec2 a_pos;\n"
	"in vec4 a_color;\n"
	"out vec4 v_color;\n"
	"void main() {\n"
	"\tgl_Position = view_transform * vec4(a_pos, 0.0, 1.0);\n"
	"\tv_color = a_color;\n"
	"}\n";

static const GLchar fill_batch_fs_src[] =
	"in vec4 v_color;\n"
	"out vec4 frag_color;\n"
	"void main() {\n"
	"\tfrag_color = v_color;\n"
	"}\n";

static const struct gfx_shader_attrib fill_batch_attribs[] = {
	{ 0, "a_pos" },
	{ 1, "a_color" },
};

static void glyph_atlas_on_gl_reset(void);

static void prepare_copy_shader(struct gfx_render_job *job, void *data)
{
	struct copy_shader *s = (struct copy_shader*)job->shader;
	struct copy_data *d = (struct copy_data*)data;
	glUniform2f(s->bot_left, d->sx, d->sy);
	glUniform2f(s->top_right, d->sx + d->w, d->sy + d->h);

	glUniform4f(s->color, d->r, d->g, d->b, d->a);
	glUniform1f(s->threshold, d->threshold);
	glUniform1f(s->threshold2, d->threshold2);
}

static GLuint shared_render_vs = 0;
static char *shared_render_vs_src = NULL;

static const char *get_shared_render_vs_src(void)
{
	if (!shared_render_vs_src) {
		shared_render_vs_src = gfx_read_shader_source("shaders/render.v.glsl");
		if (!shared_render_vs_src)
			ERROR("Failed to load shader file shaders/render.v.glsl: %s", strerror(errno));
	}
	return shared_render_vs_src;
}

static GLuint get_shared_render_vs(void)
{
	if (!shared_render_vs)
		shared_render_vs = gfx_load_shader_file("shaders/render.v.glsl", GL_VERTEX_SHADER, NULL);
	return shared_render_vs;
}

static const struct gfx_shader_attrib draw_shader_attribs[] = {
	{ 0, "vertex_pos" },
	{ 1, "vertex_uv" },
};

static void link_shader_with_shared_vs(Shader *dst, const char *f_path)
{
	GLuint program = 0;
	char cache_key[33] = { 0 };
	bool have_key = false;
	char *fs_body = NULL;

	if (gfx_shader_cache_is_enabled()) {
		const char *vs_body = get_shared_render_vs_src();
		fs_body = gfx_read_shader_source(f_path);
		if (!fs_body)
			ERROR("Failed to load shader file %s: %s", f_path, strerror(errno));
		const char *preamble = gfx_glsl_preamble();
		const char *vs_parts[3] = { preamble, "", vs_body };
		const char *fs_parts[3] = { preamble, "", fs_body };
		have_key = gfx_shader_cache_compute_key(vs_parts, 3, fs_parts, 3, draw_shader_attribs, 2, cache_key);
		if (have_key)
			program = gfx_shader_cache_load_program(cache_key);
	}

	if (!program) {
		program = glCreateProgram();
		GLuint vertex_shader = get_shared_render_vs();
		GLuint fragment_shader = fs_body
			? gfx_compile_shader_source(f_path, GL_FRAGMENT_SHADER, NULL, fs_body, false)
			: gfx_load_shader_file(f_path, GL_FRAGMENT_SHADER, NULL);

		glAttachShader(program, vertex_shader);
		glAttachShader(program, fragment_shader);
		glBindAttribLocation(program, 0, "vertex_pos");
		glBindAttribLocation(program, 1, "vertex_uv");
		if (have_key)
			gfx_shader_cache_prepare_program(program);
		glLinkProgram(program);
		glDetachShader(program, vertex_shader);
		glDetachShader(program, fragment_shader);
		glDeleteShader(fragment_shader);

		GLint link_success = GL_FALSE;
		glGetProgramiv(program, GL_LINK_STATUS, &link_success);
		if (!link_success) {
			GLint len = 0;
			glGetProgramiv(program, GL_INFO_LOG_LENGTH, &len);
			char *infolog = xcalloc((size_t)len + 1, 1);
			glGetProgramInfoLog(program, len, NULL, infolog);
			SDL_free(fs_body);
			ERROR("Failed to link shader shaders/render.v.glsl, %s: %s", f_path, infolog);
		}
		if (have_key)
			gfx_shader_cache_store_program(cache_key, program);
	}

	SDL_free(fs_body);

	dst->program = program;
	dst->world_transform = glGetUniformLocation(program, "world_transform");
	dst->view_transform = glGetUniformLocation(program, "view_transform");
	dst->texture = glGetUniformLocation(program, "tex");
	dst->vertex_pos = glGetAttribLocation(program, "vertex_pos");
	dst->vertex_uv = glGetAttribLocation(program, "vertex_uv");
#ifdef __vita__
	dst->vita_tex_size = glGetUniformLocation(program, "vita_tex_size");
	dst->vita_dst_size = glGetUniformLocation(program, "vita_dst_size");
#endif
	dst->prepare = NULL;
}

static void load_copy_shader(struct copy_shader *s, const char *f_path)
{
	link_shader_with_shared_vs(&s->s, f_path);
	s->bot_left = glGetUniformLocation(s->s.program, "bot_left");
	s->top_right = glGetUniformLocation(s->s.program, "top_right");
	s->color = glGetUniformLocation(s->s.program, "color");
	s->threshold = glGetUniformLocation(s->s.program, "threshold");
	s->threshold2 = glGetUniformLocation(s->s.program, "threshold2");
	s->s.prepare = prepare_copy_shader;
}

static void prepare_copy_straight_alpha_shader(possibly_unused struct gfx_render_job *job, void *data);

static void load_copy_straight_alpha_shader(void)
{
	link_shader_with_shared_vs(&copy_straight_alpha_shader, "shaders/copy_straight_alpha.f.glsl");
	copy_straight_alpha_shader.prepare = prepare_copy_straight_alpha_shader;
	copy_straight_alpha_dst = glGetUniformLocation(copy_straight_alpha_shader.program, "dst_tex");
	copy_straight_alpha_origin = glGetUniformLocation(copy_straight_alpha_shader.program, "dst_origin");
}

static void prepare_copy_straight_alpha_shader(possibly_unused struct gfx_render_job *job, void *data)
{
	struct copy_data *d = data;
	glUniform1i(copy_straight_alpha_dst, 1);
	glUniform2i(copy_straight_alpha_origin, d->dx, d->dy);
#ifdef __vita__
	if (GFX_UNIFORM_VALID(copy_straight_alpha_shader.vita_dst_size))
		glUniform2f(copy_straight_alpha_shader.vita_dst_size,
			(GLfloat)(d->w > 0 ? d->w : 1),
			(GLfloat)(d->h > 0 ? d->h : 1));
#endif
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D, d->dst_texture);
	glActiveTexture(GL_TEXTURE0);
}

static const GLchar draw_glsl_preamble[] =
#ifdef USE_GLES
	"#version 300 es\n"
	"precision highp float;\n"
	"precision highp int;\n"
	"precision highp sampler2D;\n";
#else
#ifdef ALICEHUB_MACOS
	"#version 150\n";
#else
	"#version 140\n";
#endif
#endif

static const GLchar box_blur_frag_src[] =
	"uniform sampler2D tex;\n"
	"uniform ivec2 rect_min;\n"
	"uniform ivec2 rect_max;\n"
	"uniform ivec2 blur_dir;\n"
	"uniform int blur_radius;\n"
	"uniform int blur_mode;\n"
	"in vec2 tex_coord;\n"
	"out vec4 frag_color;\n"
	"void main() {\n"
	"\tivec2 tex_size = textureSize(tex, 0);\n"
	"\tivec2 base = ivec2(floor(tex_coord * vec2(tex_size)));\n"
	"\tivec2 valid_min = max(rect_min, ivec2(0));\n"
	"\tivec2 valid_max = min(rect_max, tex_size);\n"
	"\tvec4 sum = vec4(0.0);\n"
	"\tbool ortho_ok = (blur_dir.x != 0)\n"
	"\t\t? (base.y >= valid_min.y && base.y < valid_max.y)\n"
	"\t\t: (base.x >= valid_min.x && base.x < valid_max.x);\n"
	"\tif (ortho_ok) {\n"
	"\t\tint lo = (blur_dir.x != 0) ? max(-blur_radius, valid_min.x - base.x)\n"
	"\t\t                           : max(-blur_radius, valid_min.y - base.y);\n"
	"\t\tint hi = (blur_dir.x != 0) ? min(blur_radius, valid_max.x - 1 - base.x)\n"
	"\t\t                           : min(blur_radius, valid_max.y - 1 - base.y);\n"
	"\t\tfor (int i = lo; i <= hi; i++) {\n"
	"\t\t\tsum += texelFetch(tex, base + blur_dir * i, 0);\n"
	"\t\t}\n"
	"\t}\n"
	"\tvec4 blurred = sum / (float(blur_radius) * 2.0 + 1.0);\n"
	"\tif (blur_mode == 1) {\n"
	"\t\tfloat src_a = (base.x >= 0 && base.y >= 0 && base.x < tex_size.x && base.y < tex_size.y)\n"
	"\t\t\t? texelFetch(tex, base, 0).a : 0.0;\n"
	"\t\tfrag_color = vec4(blurred.rgb, src_a);\n"
	"\t} else {\n"
	"\t\tfrag_color = blurred;\n"
	"\t}\n"
	"}\n";

static GLuint compile_inline_shader(const char *label, GLenum type, const GLchar *body)
{
#ifdef __vita__
	char *translated = vita_glsl_translate(label, (unsigned)type, NULL, body);
	if (!translated)
		ERROR("Failed to translate inline shader %s for vitaGL", label);
	const GLchar *src[1] = { translated };
	GLuint sh = glCreateShader(type);
	glShaderSource(sh, 1, src, NULL);
	glCompileShader(sh);
	free(translated);
#else
	const GLchar *src[2] = { draw_glsl_preamble, body };
	GLuint sh = glCreateShader(type);
	glShaderSource(sh, 2, src, NULL);
	glCompileShader(sh);
#endif
	GLint ok = GL_FALSE;
	glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[512] = {0};
		glGetShaderInfoLog(sh, sizeof(log) - 1, NULL, log);
		ERROR("Failed to compile inline shader %s: %s", label, log);
	}
	return sh;
}

static GLint clamp_i64_to_glint(int64_t v)
{
	if (v < INT_MIN)
		return INT_MIN;
	if (v > INT_MAX)
		return INT_MAX;
	return (GLint)v;
}

static void prepare_box_blur_shader(possibly_unused struct gfx_render_job *job, void *data)
{
	struct copy_data *d = data;
	glUniform2i(box_blur_shader.rect_min, d->sx, d->sy);
	glUniform2i(box_blur_shader.rect_max,
			clamp_i64_to_glint((int64_t)d->sx + d->w),
			clamp_i64_to_glint((int64_t)d->sy + d->h));
	glUniform2i(box_blur_shader.blur_dir, d->blur_dx, d->blur_dy);
	glUniform1i(box_blur_shader.blur_radius, d->blur_radius);
	glUniform1i(box_blur_shader.blur_mode, d->blur_mode);
}

static void load_box_blur_shader(void)
{
	GLuint program = 0;
	char cache_key[33] = { 0 };
	bool have_key = false;

	if (gfx_shader_cache_is_enabled()) {
		const char *vs_body = get_shared_render_vs_src();
		const char *vs_parts[3] = { gfx_glsl_preamble(), "", vs_body };
		const char *fs_parts[2] = { draw_glsl_preamble, box_blur_frag_src };
		have_key = gfx_shader_cache_compute_key(vs_parts, 3, fs_parts, 2, draw_shader_attribs, 2, cache_key);
		if (have_key)
			program = gfx_shader_cache_load_program(cache_key);
	}

	if (!program) {
		program = glCreateProgram();
		GLuint vs = get_shared_render_vs();
		GLuint fs = compile_inline_shader("box_blur.f", GL_FRAGMENT_SHADER, box_blur_frag_src);
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		glBindAttribLocation(program, 0, "vertex_pos");
		glBindAttribLocation(program, 1, "vertex_uv");
		if (have_key)
			gfx_shader_cache_prepare_program(program);
		glLinkProgram(program);
		glDetachShader(program, vs);
		glDetachShader(program, fs);
		glDeleteShader(fs);
		GLint ok = GL_FALSE;
		glGetProgramiv(program, GL_LINK_STATUS, &ok);
		if (!ok) {
			char log[512] = {0};
			glGetProgramInfoLog(program, sizeof(log) - 1, NULL, log);
			ERROR("Failed to link inline box_blur shader: %s", log);
		}
		if (have_key)
			gfx_shader_cache_store_program(cache_key, program);
	}
	box_blur_shader.s.program = program;
	box_blur_shader.s.world_transform = glGetUniformLocation(program, "world_transform");
	box_blur_shader.s.view_transform = glGetUniformLocation(program, "view_transform");
	box_blur_shader.s.texture = glGetUniformLocation(program, "tex");
	box_blur_shader.s.vertex_pos = glGetAttribLocation(program, "vertex_pos");
	box_blur_shader.s.vertex_uv = glGetAttribLocation(program, "vertex_uv");
#ifdef __vita__
	box_blur_shader.s.vita_tex_size = glGetUniformLocation(program, "vita_tex_size");
	box_blur_shader.s.vita_dst_size = -1;
#endif
	box_blur_shader.s.prepare = prepare_box_blur_shader;
	box_blur_shader.rect_min = glGetUniformLocation(program, "rect_min");
	box_blur_shader.rect_max = glGetUniformLocation(program, "rect_max");
	box_blur_shader.blur_dir = glGetUniformLocation(program, "blur_dir");
	box_blur_shader.blur_radius = glGetUniformLocation(program, "blur_radius");
	box_blur_shader.blur_mode = glGetUniformLocation(program, "blur_mode");
}

struct copy_shader_desc {
	struct copy_shader *shader;
	const char *f_path;
};

static const struct copy_shader_desc copy_shader_table[] = {
	// generic copy shader; discards fragments outside of a given rectangle
	{ &copy_shader,                    "shaders/copy.f.glsl" },
	// copy shader which inverts colors
	{ &copy_color_reverse_shader,      "shaders/copy_color_reverse.f.glsl" },
	// copy shader which also discards fragments matching a color key
	{ &copy_key_shader,                "shaders/copy_key.f.glsl" },
	// copy shader which also discards fragments matching an alpha key
	{ &copy_alpha_key_shader,          "shaders/copy_alpha_key.f.glsl" },
	// copy shader that only keeps fragments below a certain alpha threshold
	{ &copy_use_amap_under_shader,     "shaders/copy_use_amap_under.f.glsl" },
	// copy shader that only keeps fragments above a certain alpha threshold
	{ &copy_use_amap_border_shader,    "shaders/copy_use_amap_border.f.glsl" },
	// copy shader with grayscale conversion
	{ &copy_grayscale_shader,          "shaders/copy_grayscale.f.glsl" },
	// copy shader that sets source RGB to a constant
	{ &blend_amap_color_shader,        "shaders/blend_amap_color.f.glsl" },
	// copy shader that multiples the source color and alpha by a constant
	{ &blend_amap_alpha_bright_shader, "shaders/blend_amap_alpha_bright.f.glsl" },
	{ &blend_use_amap_color_shader,    "shaders/blend_use_amap_color.f.glsl" },
	// basic fill shader
	{ &fill_shader,                    "shaders/fill.f.glsl" },
	// fill shader that only fills fragments above a certain alpha threshold
	{ &fill_amap_over_border_shader,   "shaders/fill_amap_over_border.f.glsl" },
	// fill shader that only fills fragments below a certain alpha threshold
	{ &fill_amap_under_border_shader,  "shaders/fill_amap_under_border.f.glsl" },
	// fill shader that fills the alpha map with a gradient
	{ &fill_amap_gradation_ud_shader,  "shaders/fill_amap_gradation_ud.f.glsl" },
	// shader that discards texels that fail a hitbox test
	{ &hitbox_shader,                  "shaders/hitbox.f.glsl" },
	// hitbox shader which ignores alpha component of texture (a=1)
	{ &hitbox_noblend_shader,          "shaders/hitbox_noblend.f.glsl" },
	// shader that sets the color to black or white depending on alpha value
	{ &amap_saturate_shader,           "shaders/amap_saturate.f.glsl" },
	// shader that sets source RGB to a constant, using source red channel as alpha
	{ &blend_rmap_color_shader,        "shaders/blend_rmap_color.f.glsl" },
	// shader that dilates every pixel (for bold/outline text rendering)
	{ &dilate_shader,                  "shaders/dilate.f.glsl" },
};

#ifdef __vita__
/* Exact shader-based replacement for GL_CONSTANT_COLOR / GL_CONSTANT_ALPHA
 * blending (absent from SceGxm / vitaGL). Computes:
 *   out = vec4(src.rgb * vita_mul.rgb + vita_add.rgb, src.a * vita_mul.a + vita_add.a)
 */
struct vita_const_copy_shader_s {
	Shader s;
	GLint mul;
	GLint add;
	GLint use_tex;
};
static struct vita_const_copy_shader_s vita_const_copy_shader;

static const GLchar vita_const_copy_fs_src[] =
	"uniform sampler2D tex;\n"
	"uniform vec4 vita_mul;\n"
	"uniform vec4 vita_add;\n"
	"uniform int vita_use_tex;\n"
	"in vec2 tex_coord;\n"
	"out vec4 frag_color;\n"
	"void main() {\n"
	"\tvec4 src = (vita_use_tex != 0) ? texture(tex, tex_coord) : vec4(0.0);\n"
	"\tfrag_color = vec4(src.rgb * vita_mul.rgb + vita_add.rgb, src.a * vita_mul.a + vita_add.a);\n"
	"}\n";

static void prepare_vita_const_copy_shader(possibly_unused struct gfx_render_job *job, void *data)
{
	struct copy_data *d = data;
	glUniform4fv(vita_const_copy_shader.mul, 1, d->vita_mul);
	glUniform4fv(vita_const_copy_shader.add, 1, d->vita_add);
	glUniform1i(vita_const_copy_shader.use_tex, d->vita_use_tex);
}

static void load_vita_const_copy_shader(void)
{
	if (vita_const_copy_shader.s.program)
		return;
	GLuint vs = get_shared_render_vs();
	GLuint fs = compile_inline_shader("vita_const_copy.f", GL_FRAGMENT_SHADER, vita_const_copy_fs_src);
	GLuint program = glCreateProgram();
	glAttachShader(program, vs);
	glAttachShader(program, fs);
	glBindAttribLocation(program, 0, "vertex_pos");
	glBindAttribLocation(program, 1, "vertex_uv");
	glLinkProgram(program);
	glDeleteShader(fs);
	GLint ok = GL_FALSE;
	glGetProgramiv(program, GL_LINK_STATUS, &ok);
	if (!ok) {
		char log[512] = {0};
		glGetProgramInfoLog(program, sizeof(log) - 1, NULL, log);
		ERROR("Failed to link vita_const_copy shader: %s", log);
	}
	vita_const_copy_shader.s.program = program;
	vita_const_copy_shader.s.world_transform = glGetUniformLocation(program, "world_transform");
	vita_const_copy_shader.s.view_transform = glGetUniformLocation(program, "view_transform");
	vita_const_copy_shader.s.texture = glGetUniformLocation(program, "tex");
	vita_const_copy_shader.s.vertex_pos = glGetAttribLocation(program, "vertex_pos");
	vita_const_copy_shader.s.vertex_uv = glGetAttribLocation(program, "vertex_uv");
	vita_const_copy_shader.s.vita_tex_size = -1;
	vita_const_copy_shader.s.vita_dst_size = -1;
	vita_const_copy_shader.s.prepare = prepare_vita_const_copy_shader;
	vita_const_copy_shader.mul = glGetUniformLocation(program, "vita_mul");
	vita_const_copy_shader.add = glGetUniformLocation(program, "vita_add");
	vita_const_copy_shader.use_tex = glGetUniformLocation(program, "vita_use_tex");
}
#endif

static void ensure_draw_shader(Shader *s)
{
	if (!s || s->program)
		return;
#ifdef __vita__
	if (s == &vita_const_copy_shader.s) {
		load_vita_const_copy_shader();
		return;
	}
#endif
	if (s == &copy_straight_alpha_shader) {
		load_copy_straight_alpha_shader();
		return;
	}
	if (s == &box_blur_shader.s) {
		load_box_blur_shader();
		return;
	}
	for (size_t i = 0; i < sizeof(copy_shader_table) / sizeof(copy_shader_table[0]); i++) {
		if (&copy_shader_table[i].shader->s == s) {
			load_copy_shader(copy_shader_table[i].shader, copy_shader_table[i].f_path);
			return;
		}
	}
}

static void draw_reset_shaders(void)
{
	shared_render_vs = 0;
	memset(&copy_straight_alpha_shader, 0, sizeof(copy_straight_alpha_shader));
	copy_straight_alpha_dst = -1;
	copy_straight_alpha_origin = -1;
	memset(&box_blur_shader, 0, sizeof(box_blur_shader));
#ifdef __vita__
	memset(&vita_const_copy_shader, 0, sizeof(vita_const_copy_shader));
#endif
	memset(&glyph_batch_rmap_shader, 0, sizeof(glyph_batch_rmap_shader));
	memset(&glyph_batch_dilate_shader, 0, sizeof(glyph_batch_dilate_shader));
	memset(&glyph_batch_gl, 0, sizeof(glyph_batch_gl));
	memset(&fill_batch_shader, 0, sizeof(fill_batch_shader));
	memset(&fill_batch_gl, 0, sizeof(fill_batch_gl));
	glyph_batch.active = false;
	glyph_batch.count = 0;
	glyph_batch.tex = 0;
	glyph_atlas_on_gl_reset();
	for (size_t i = 0; i < sizeof(copy_shader_table) / sizeof(copy_shader_table[0]); i++) {
		memset(copy_shader_table[i].shader, 0, sizeof(struct copy_shader));
	}
}

// load core shaders eagerly; compile specialized draw shaders lazily on first use
static void draw_load_shaders(void)
{
	draw_reset_shaders();
	load_copy_shader(&copy_shader, "shaders/copy.f.glsl");
}

static bool draw_clip_active = false;
static Rectangle draw_clip_rect = {0};

void gfx_set_draw_clip(const Rectangle *clip)
{
	if (clip) {
		draw_clip_active = true;
		draw_clip_rect = *clip;
	} else {
		draw_clip_active = false;
		draw_clip_rect = (Rectangle){0};
	}
}

static void draw_on_gl_reset(possibly_unused void *user)
{
	draw_clip_active = false;
	draw_load_shaders();
}

void gfx_draw_init(void)
{
	draw_clip_active = false;
	draw_clip_rect = (Rectangle){0};
	draw_load_shaders();
	gfx_register_reset_callback(draw_on_gl_reset, NULL);
}

static void run_copy_shader(Shader *s, Texture *dst, Texture *src, struct copy_data *data);

static bool snapshot_self_copy_src(Texture *dst, Texture *src, Texture *snapshot_out)
{
	*snapshot_out = (Texture){0};
	if (!src || !dst || !src->handle || src->handle != dst->handle)
		return true;
	if (src->w <= 0 || src->h <= 0)
		return false;

	// Avoid GLES 3.0 / WebGL 2.0 rendering feedback loops (spec 4.4.3) when
	// drawing from a texture into itself: render an exact RGBA snapshot of
	// `src` into a temporary texture without disturbing caller blend state.
	gfx_flush_draw_target(dst);

	GLint min_filter = GL_LINEAR;
	GLint mag_filter = GL_LINEAR;
	GLint wrap_s = GL_CLAMP_TO_EDGE;
	GLint wrap_t = GL_CLAMP_TO_EDGE;
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, src->handle);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, &min_filter);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, &mag_filter);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, &wrap_s);
	glGetTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, &wrap_t);
	if (min_filter != GL_NEAREST)
		min_filter = GL_LINEAR;
	if (mag_filter != GL_NEAREST)
		mag_filter = GL_LINEAR;
	if (!wrap_s)
		wrap_s = GL_CLAMP_TO_EDGE;
	if (!wrap_t)
		wrap_t = GL_CLAMP_TO_EDGE;

	gfx_init_texture_blank(snapshot_out, src->w, src->h);
	if (!snapshot_out->handle)
		return false;
	glBindTexture(GL_TEXTURE_2D, snapshot_out->handle);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min_filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mag_filter);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_s);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_t);

	GLboolean was_blend = glIsEnabled(GL_BLEND);
	bool prev_clip = draw_clip_active;
	if (was_blend)
		glDisable(GL_BLEND);
	draw_clip_active = false;

	struct copy_data snap = COPY_DATA(0, 0, 0, 0, src->w, src->h);
	run_copy_shader(&copy_shader.s, snapshot_out, src, &snap);

	draw_clip_active = prev_clip;
	if (was_blend)
		glEnable(GL_BLEND);
	return true;
}

static void run_draw_shader(Shader *s, Texture *dst, Texture *src, mat4 mw_transform, mat4 wv_transform, struct copy_data *data)
{
	if (!dst || (!gfx_remap_texture(dst) && !dst->handle))
		return;
	if (src && !gfx_remap_texture(src) && !src->handle)
		return;
	if (data->vpw <= 0 || data->vph <= 0)
		return;
	int64_t sc_x0 = data->vpx;
	int64_t sc_y0 = data->vpy;
	int64_t sc_x1 = sc_x0 + data->vpw;
	int64_t sc_y1 = sc_y0 + data->vph;
	if (dst) {
		if (sc_x0 < 0) sc_x0 = 0;
		if (sc_y0 < 0) sc_y0 = 0;
		if (sc_x1 > dst->w) sc_x1 = dst->w;
		if (sc_y1 > dst->h) sc_y1 = dst->h;
	}
	if (draw_clip_active) {
		int64_t cx0 = draw_clip_rect.x;
		int64_t cy0 = draw_clip_rect.y;
		int64_t cx1 = cx0 + draw_clip_rect.w;
		int64_t cy1 = cy0 + draw_clip_rect.h;
		if (cx0 > sc_x0) sc_x0 = cx0;
		if (cy0 > sc_y0) sc_y0 = cy0;
		if (cx1 < sc_x1) sc_x1 = cx1;
		if (cy1 < sc_y1) sc_y1 = cy1;
	}
	if (sc_x1 <= sc_x0 || sc_y1 <= sc_y0)
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, data->vpx, data->vpy, data->vpw, data->vph);
	glEnable(GL_SCISSOR_TEST);
	glScissor((GLint)sc_x0, (GLint)sc_y0, (GLsizei)(sc_x1 - sc_x0), (GLsizei)(sc_y1 - sc_y0));

	struct gfx_render_job job = {
		.shader = s,
		.shape = GFX_RECTANGLE,
		.texture = self_src.handle ? self_src.handle : (src ? src->handle : 0),
		.world_transform = mw_transform[0],
		.view_transform = wv_transform[0],
		.data = data
	};
	gfx_render(&job);

	glDisable(GL_SCISSOR_TEST);
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
}

static void _run_copy_shader(Shader *s, Texture *dst, Texture *src, GLfloat src_w, GLfloat src_h, struct copy_data *data)
{
	if (data->w <= 0 || data->h <= 0 || data->sw <= 0 || data->sh <= 0)
		return;
	GLfloat scale_x = (GLfloat)data->w / data->sw;
	GLfloat scale_y = (GLfloat)data->h / data->sh;

	mat4 mw_transform = MAT4(
	     src_w * scale_x, 0,               0, -data->sx * scale_x,
	     0,               src_h * scale_y, 0, -data->sy * scale_y,
	     0,               0,               1, 0,
	     0,               0,               0, 1);
	mat4 wv_transform = WV_TRANSFORM(data->w, data->h);
	run_draw_shader(s, dst, src, mw_transform, wv_transform, data);
}

static void run_copy_shader(Shader *s, Texture *dst, Texture *src, struct copy_data *data)
{
	ensure_draw_shader(s);
	GLfloat src_w = src ? src->w : data->w;
	GLfloat src_h = src ? src->h : data->h;
	_run_copy_shader(s, dst, src, src_w, src_h, data);
}

static void run_fill_shader(Shader *s, Texture *dst, struct copy_data *data)
{
	if (!dst || !dst->handle || data->w <= 0 || data->h <= 0)
		return;
	ensure_draw_shader(&copy_shader.s);
	ensure_draw_shader(s);
	// Copy the target sub-region of `dst` into a temporary texture first so `dst`
	// is never simultaneously bound as the draw FBO attachment and GL_TEXTURE0
	// (avoiding GLES 3.0 feedback loops) and UVs map directly to `(dx, dy, w, h)`.
	Texture tmp = {0};
	if (data->dx < 0 || data->dy < 0 ||
			(int64_t)data->dx + data->w > dst->w ||
			(int64_t)data->dy + data->h > dst->h) {
		gfx_init_texture_rgba(&tmp, data->w, data->h, (SDL_Color){0, 0, 0, 0});
	} else {
		gfx_init_texture_blank(&tmp, data->w, data->h);
	}
	glBindTexture(GL_TEXTURE_2D, tmp.handle);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	struct copy_data copy = COPY_DATA(0, 0, data->dx, data->dy, data->w, data->h);
	run_copy_shader(&copy_shader.s, &tmp, dst, &copy);
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
	_run_copy_shader(s, dst, &tmp, data->w, data->h, data);
	gfx_delete_texture(&tmp);
}

static void restore_blend_mode(void)
{
	glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
	glBlendColor(0, 0, 0 ,0);
}

void gfx_copy(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_bright(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int rate)
{
	GLfloat f_rate = rate / 255.0f;
	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
#ifdef __vita__
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);
	data.vita_mul[0] = f_rate; data.vita_mul[1] = f_rate; data.vita_mul[2] = f_rate; data.vita_mul[3] = 0.0f;
	data.vita_add[0] = 0.0f;   data.vita_add[1] = 0.0f;   data.vita_add[2] = 0.0f;   data.vita_add[3] = 1.0f;
	data.vita_use_tex = 1;
	run_copy_shader(&vita_const_copy_shader.s, dst, src, &data);
#else
	glBlendFuncSeparate(GL_CONSTANT_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
	glBlendColor(f_rate, f_rate, f_rate, f_rate);
	run_copy_shader(&copy_shader.s, dst, src, &data);
#endif

	restore_blend_mode();
}

void gfx_copy_sprite(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, SDL_Color color)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = color.r / 255.0;
	data.g = color.g / 255.0;
	data.b = color.b / 255.0;
	run_copy_shader(&copy_key_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_sprite_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int alpha_key)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.a = alpha_key / 255.0;
	run_copy_shader(&copy_alpha_key_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_color_reverse(struct texture *dst, int dx, int dy, struct texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_color_reverse_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_use_amap_under(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int threshold)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.threshold = threshold / 255.0;
	run_copy_shader(&copy_use_amap_under_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_use_amap_border(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int threshold)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.threshold = threshold / 255.0;
	run_copy_shader(&copy_use_amap_border_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_amap_max(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_amap_min(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendEquationSeparate(GL_FUNC_ADD, GL_MIN);
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a)
{
	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
#ifdef __vita__
	GLfloat fa = a / 255.0f;
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	data.vita_mul[0] = 1.0f; data.vita_mul[1] = 1.0f; data.vita_mul[2] = 1.0f; data.vita_mul[3] = 0.0f;
	data.vita_add[0] = 0.0f; data.vita_add[1] = 0.0f; data.vita_add[2] = 0.0f; data.vita_add[3] = fa;
	data.vita_use_tex = 1;
	run_copy_shader(&vita_const_copy_shader.s, dst, src, &data);
#else
	glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ZERO, GL_ONE);
	glBlendColor(0, 0, 0, a / 255.0);
	run_copy_shader(&copy_shader.s, dst, src, &data);
#endif

	restore_blend_mode();
}

void gfx_blend_src_bright(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a, int rate)
{
	GLfloat fa = a / 255.0f;
	GLfloat f_rate = (rate / 255.0f) * fa;
	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
#ifdef __vita__
	glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	data.vita_mul[0] = f_rate; data.vita_mul[1] = f_rate; data.vita_mul[2] = f_rate; data.vita_mul[3] = 0.0f;
	data.vita_add[0] = 0.0f;   data.vita_add[1] = 0.0f;   data.vita_add[2] = 0.0f;   data.vita_add[3] = fa;
	data.vita_use_tex = 1;
	run_copy_shader(&vita_const_copy_shader.s, dst, src, &data);
#else
	glBlendFuncSeparate(GL_CONSTANT_COLOR, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ZERO, GL_ONE);
	glBlendColor(f_rate, f_rate, f_rate, fa);
	run_copy_shader(&copy_shader.s, dst, src, &data);
#endif

	restore_blend_mode();
}

void gfx_blend_add_satur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_DST_ALPHA, GL_ONE, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap_src_only(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap_color(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int r, int g, int b)
{
	// color = (r,g,b) * src_alpha + dst_color * (1 - src_alpha)
	// alpha = dst_alpha
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = 1.0;
	run_copy_shader(&blend_amap_color_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap_color_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int r, int g, int b, int a)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = a / 255.0;
	run_copy_shader(&blend_amap_color_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = 1.0;
	data.g = 1.0;
	data.b = 1.0;
	data.a = a / 255.0;
	run_copy_shader(&blend_amap_alpha_bright_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap_bright(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int rate)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = rate / 255.0;
	data.g = rate / 255.0;
	data.b = rate / 255.0;
	data.a = 1.0;
	run_copy_shader(&blend_amap_alpha_bright_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_amap_alpha_src_bright(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int alpha, int rate)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = rate / 255.0;
	data.g = rate / 255.0;
	data.b = rate / 255.0;
	data.a = alpha / 255.0;
	run_copy_shader(&blend_amap_alpha_bright_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_use_amap_color(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int r, int g, int b, int rate)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = 1.0;
	data.threshold = rate / 255.0;
	run_copy_shader(&blend_use_amap_color_shader.s, dst, src, &data);

	restore_blend_mode();

}

void gfx_blend_screen(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_multiply(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_screen_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a)
{
	glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	data.r = a / 255.0;
	data.g = a / 255.0;
	data.b = a / 255.0;
	data.a = 1.0;
	run_copy_shader(&blend_amap_alpha_bright_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = 1;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_fill_alpha_color(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = a / 255.0;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.a = a / 255.0;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_fill_amap_over_border(Texture *dst, int x, int y, int w, int h, int alpha, int border)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.a = alpha / 255.0;
	data.threshold = border / 255.0;
	run_fill_shader(&fill_amap_over_border_shader.s, dst, &data);

	restore_blend_mode();
}

void gfx_fill_amap_under_border(Texture *dst, int x, int y, int w, int h, int alpha, int border)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.a = alpha / 255.0;
	data.threshold = border / 255.0;
	run_fill_shader(&fill_amap_under_border_shader.s, dst, &data);

	restore_blend_mode();
}

void gfx_fill_amap_gradation_ud(Texture *dst, int x, int y, int w, int h, int up_a, int down_a)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.threshold = up_a / 255.0;
	data.threshold2 = down_a / 255.0;
	run_fill_shader(&fill_amap_gradation_ud_shader.s, dst, &data);

	restore_blend_mode();
}

void gfx_fill_screen(Texture *dst, int x, int y, int w, int h, int r, int g, int b)
{
	glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = 1.0;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_fill_add(Texture *dst, int x, int y, int w, int h, int r, int g, int b)
{
	glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = 1.0;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_fill_multiply(Texture *dst, int x, int y, int w, int h, int r, int g, int b)
{
	glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = 1.0;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_satur_dp_dpxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&amap_saturate_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_screen_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_add_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	// color = dst_color
	// alpha = src_alpha + dst_alpha
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_blend_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	// color = dst_color
	// alpha = src_alpha * dst_alpha
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ZERO, GL_SRC_ALPHA);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_sub_da_daxsa(struct texture *dst, int dx, int dy, struct texture *src, int sx, int sy, int w, int h)
{
	// color = dst_color
	// alpha = dst_alpha - src_alpha
	glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_REVERSE_SUBTRACT);
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_bright_dest_only(Texture *dst, int x, int y, int w, int h, int rate)
{
	GLfloat f_rate = rate / 255.0f;
	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
#ifdef __vita__
	glBlendFuncSeparate(GL_ZERO, GL_SRC_COLOR, GL_ZERO, GL_ONE);
	data.vita_mul[0] = 0.0f;   data.vita_mul[1] = 0.0f;   data.vita_mul[2] = 0.0f;   data.vita_mul[3] = 0.0f;
	data.vita_add[0] = f_rate; data.vita_add[1] = f_rate; data.vita_add[2] = f_rate; data.vita_add[3] = 1.0f;
	data.vita_use_tex = 0;
	run_copy_shader(&vita_const_copy_shader.s, dst, NULL, &data);
#else
	glBlendFuncSeparate(GL_ZERO, GL_CONSTANT_COLOR, GL_ZERO, GL_ONE);
	glBlendColor(f_rate, f_rate, f_rate, 1.0);
	run_copy_shader(&copy_shader.s, dst, NULL, &data);
#endif

	restore_blend_mode();
}

// FIXME: DrawGraph.dll does some really strange clipping on the src/dst rectangles
//        before drawing. This implementation does what you would normally expect
//        a stretch function to do when passed negative (x,y) coordinates.
//        Probably no games depend on this behavior, but we'll see.
void gfx_copy_stretch(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

// FIXME: as above
void gfx_copy_stretch_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_stretch_blend(struct texture *dst, int dx, int dy, int dw, int dh, struct texture *src, int sx, int sy, int sw, int sh, int a)
{
	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
#ifdef __vita__
	GLfloat fa = a / 255.0f;
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	data.vita_mul[0] = 1.0f; data.vita_mul[1] = 1.0f; data.vita_mul[2] = 1.0f; data.vita_mul[3] = 0.0f;
	data.vita_add[0] = 0.0f; data.vita_add[1] = 0.0f; data.vita_add[2] = 0.0f; data.vita_add[3] = fa;
	data.vita_use_tex = 1;
	run_copy_shader(&vita_const_copy_shader.s, dst, src, &data);
#else
	glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ZERO, GL_ONE);
	glBlendColor(0, 0, 0, a / 255.0);
	run_copy_shader(&copy_shader.s, dst, src, &data);
#endif

	restore_blend_mode();
}

void gfx_copy_stretch_blend_screen(struct texture *dst, int dx, int dy, int dw, int dh, struct texture *src, int sx, int sy, int sw, int sh)
{
	glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);

	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_stretch_blend_amap(struct texture *dst, int dx, int dy, int dw, int dh, struct texture *src, int sx, int sy, int sw, int sh)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_stretch_blend_amap_alpha(struct texture *dst, int dx, int dy, int dw, int dh, struct texture *src, int sx, int sy, int sw, int sh, int a)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	data.r = 1.0;
	data.g = 1.0;
	data.b = 1.0;
	data.a = a / 255.0;
	run_copy_shader(&blend_amap_alpha_bright_shader.s, dst, src, &data);

	restore_blend_mode();
}

// FIXME: this doesn't work correctly when the src rectangle crosses the edge of the CG.
static void copy_rot_zoom(Texture *dst, Texture *src, int sx, int sy, int w, int h, float rotate, float mag, Shader *shader)
{
	if (!dst || !src || dst->w <= 0 || dst->h <= 0 || w <= 0 || h <= 0)
		return;
	if (!gfx_remap_texture(dst) || !gfx_remap_texture(src))
		return;
	w = min(w, src->w - sx);
	h = min(h, src->h - sy);
	// 1. scale src vertices to texture size
	// 2. translate so that center point of copy region is at origin
	// 3. rotate
	// 4. scale
	// 4. tranlate to center of dst texture
	// (applied in reverse order)
	mat4 mw_transform = GLM_MAT4_IDENTITY_INIT;
	glm_translate(mw_transform, (vec3){ dst->w/2.0, dst->h/2.0, 0 });
	glm_scale(mw_transform, (vec3){ mag, mag, 0 });
	glm_rotate_z(mw_transform, -rotate * (M_PI/180.0), mw_transform);
	glm_translate(mw_transform, (vec3){ -(sx+w/2.0), -(sy+h/2.0), 0 });
	glm_scale(mw_transform, (vec3){ src->w, src->h, 1 });

	mat4 wv_transform = WV_TRANSFORM(dst->w, dst->h);

	struct copy_data data = ROTATE_DATA(dst, sx, sy, w, h);
	ensure_draw_shader(shader);
	run_draw_shader(shader, dst, src, mw_transform, wv_transform, &data);
}

void gfx_copy_rot_zoom(Texture *dst, Texture *src, int sx, int sy, int w, int h, float rotate, float mag)
{
	if (!dst || !src || dst->w <= 0 || dst->h <= 0)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	gfx_fill_amap(dst, 0, 0, dst->w, dst->h, 0);
	copy_rot_zoom(dst, self_src.handle ? &self_src : src, sx, sy, w, h, rotate, mag, &hitbox_noblend_shader.s);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
}

void gfx_copy_rot_zoom_amap(Texture *dst, Texture *src, int sx, int sy, int w, int h, float rotate, float mag)
{
	if (!dst || !src || dst->w <= 0 || dst->h <= 0)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	gfx_fill_amap(dst, 0, 0, dst->w, dst->h, 0);

	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
	copy_rot_zoom(dst, self_src.handle ? &self_src : src, sx, sy, w, h, rotate, mag, &hitbox_shader.s);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
	restore_blend_mode();
}

void gfx_copy_rot_zoom_use_amap(Texture *dst, Texture *src, int sx, int sy, int w, int h, float rotate, float mag)
{
	copy_rot_zoom(dst, src, sx, sy, w, h, rotate, mag, &hitbox_shader.s);
}

void gfx_copy_rot_zoom2(Texture *dst, float cx, float cy, Texture *src, float scx, float scy, float rot, float mag)
{
	if (!dst || !src || dst->w <= 0 || dst->h <= 0)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	Texture *rot_src = self_src.handle ? &self_src : src;
	gfx_fill_amap(dst, 0, 0, dst->w, dst->h, 0);
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	// 1. scale src vertices to texture size
	// 2. translate so that center point of copy region is at origin
	// 3. rotate
	// 4. scale
	// 4. tranlate to center point of dst texture
	// (applied in reverse order)
	mat4 mw_transform = GLM_MAT4_IDENTITY_INIT;
	glm_translate(mw_transform, (vec3){ cx, cy, 0 });
	glm_scale(mw_transform, (vec3){ mag, mag, 0 });
	glm_rotate_z(mw_transform, -rot * (M_PI/180.0), mw_transform);
	glm_translate(mw_transform, (vec3){ -scx, -scy, 0 });
	glm_scale(mw_transform, (vec3){ rot_src->w, rot_src->h, 1 });

	mat4 wv_transform = WV_TRANSFORM(dst->w, dst->h);

	struct copy_data data = ROTATE_DATA(dst, 0, 0, rot_src->w, rot_src->h);
	ensure_draw_shader(&hitbox_shader.s);
	run_draw_shader(&hitbox_shader.s, dst, rot_src, mw_transform, wv_transform, &data);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
	restore_blend_mode();
}

static void copy_rotate_y(Texture *dst, Texture *front, Texture *back, int sx, int sy, int w, int h, float rot, float mag, Shader *shader)
{
	if (!dst || !front || !back || dst->w <= 0 || dst->h <= 0)
		return;
	Texture *src = front;
	vec3 scale = { src->w * mag, src->h * mag, 0 };
	if (rot > 90.0 && rot <= 270.0) {
		src = back;
		scale[0] *= -1.0f;
	}
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	Texture *rot_src = self_src.handle ? &self_src : src;

	gfx_fill_amap(dst, 0, 0, dst->w, dst->h, 0);

	mat4 mw_transform = GLM_MAT4_IDENTITY_INIT;
	glm_rotate_y(mw_transform, rot * (M_PI/180.0), mw_transform);
	glm_scale(mw_transform, scale);
	glm_translate(mw_transform, (vec3){ -0.5, -0.5, 0});

	mat4 proj_transform;
	float fov = 45.0 * (M_PI / 180.0);
	// calculate the camera distance such that the height at the pivot is unchanged
	float cam_off = ((float)dst->h * 0.5) / tanf(fov * 0.5);
	glm_perspective(fov, (float)dst->w / dst->h, 0.1, cam_off + w * mag, proj_transform);
	glm_translate(proj_transform, (vec3){ 0, 0, -cam_off });

	struct copy_data data = ROTATE_DATA(dst, sx, sy, w, h);
	ensure_draw_shader(shader);
	run_draw_shader(shader, dst, rot_src, mw_transform, proj_transform, &data);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
}

void gfx_copy_rotate_y(Texture *dst, Texture *front, Texture *back, int sx, int sy, int w, int h, float rot, float mag)
{
	copy_rotate_y(dst, front, back, sx, sy, w, h, rot, mag, &hitbox_noblend_shader.s);
}

void gfx_copy_rotate_y_use_amap(Texture *dst, Texture *front, Texture *back, int sx, int sy, int w, int h, float rot, float mag)
{
	copy_rotate_y(dst, front, back, sx, sy, w, h, rot, mag, &hitbox_shader.s);
}

static void copy_rotate_x(Texture *dst, Texture *front, Texture *back, int sx, int sy, int w, int h, float rot, float mag, Shader *shader)
{
	if (!dst || !front || !back || dst->w <= 0 || dst->h <= 0)
		return;
	Texture *src = front;
	float flip_y = 1.0;
	rot = 360.0 - rot;
	if (rot > 90.0 && rot <= 270.0) {
		src = back;
		flip_y = -1.0;
	}
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	Texture *rot_src = self_src.handle ? &self_src : src;

	gfx_fill_amap(dst, 0, 0, dst->w, dst->h, 0);

	mat4 mw_transform = GLM_MAT4_IDENTITY_INIT;
	glm_rotate_x(mw_transform, rot * (M_PI/180.0), mw_transform);
	glm_scale(mw_transform, (vec3){ rot_src->w * mag, rot_src->h * mag * flip_y, 0 });
	glm_translate(mw_transform, (vec3){ -0.5, -0.5, 0});

	mat4 proj_transform;
	float fov = 22.5 * (M_PI / 180.0);
	// calculate the camera distance such that the height at the pivot is unchanged
	float cam_off = ((float)dst->h * 0.5) / tanf(fov * 0.5);
	glm_perspective(fov, (float)dst->w / dst->h, 0.1, cam_off + w * mag, proj_transform);
	glm_translate(proj_transform, (vec3){ 0, 0, -cam_off });

	struct copy_data data = ROTATE_DATA(dst, sx, sy, w, h);
	ensure_draw_shader(shader);
	run_draw_shader(shader, dst, rot_src, mw_transform, proj_transform, &data);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
}

void gfx_copy_rotate_x(Texture *dst, Texture *front, Texture *back, int sx, int sy, int w, int h, float rot, float mag)
{
	copy_rotate_x(dst, front, back, sx, sy, w, h, rot, mag, &hitbox_noblend_shader.s);
}

void gfx_copy_rotate_x_use_amap(Texture *dst, Texture *front, Texture *back, int sx, int sy, int w, int h, float rot, float mag)
{
	copy_rotate_x(dst, front, back, sx, sy, w, h, rot, mag, &hitbox_shader.s);
}

void gfx_copy_reverse_LR(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	mat4 mw_transform = MAT4(
	     -src->w, 0,      0, sx + w,
	     0,       src->h, 0, -sy,
	     0,       0,      1, 0,
	     0,       0,      0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_draw_shader(&copy_shader.s, dst, src, mw_transform, wv_transform, &data);

	restore_blend_mode();
}

void gfx_copy_reverse_UD(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	mat4 mw_transform = MAT4(
	     src->w, 0,       0, -sx,
	     0,      -src->h, 0, sy + h,
	     0,      0,       1, 0,
	     0,      0,       0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_draw_shader(&copy_shader.s, dst, src, mw_transform, wv_transform, &data);

	restore_blend_mode();
}

void gfx_copy_reverse_amap_LR(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	mat4 mw_transform = MAT4(
	     -src->w, 0,      0, sx + w,
	     0,       src->h, 0, -sy,
	     0,       0,      1, 0,
	     0,       0,      0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_draw_shader(&copy_shader.s, dst, src, mw_transform, wv_transform, &data);

	restore_blend_mode();
}

void gfx_copy_reverse_amap_UD(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	mat4 mw_transform = MAT4(
	     src->w, 0,       0, -sx,
	     0,      -src->h, 0, sy + h,
	     0,      0,       1, 0,
	     0,      0,       0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_draw_shader(&copy_shader.s, dst, src, mw_transform, wv_transform, &data);

	restore_blend_mode();
}

void gfx_copy_reverse_LR_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	mat4 mw_transform = MAT4(
	     -src->w, 0,      0, sx + w,
	     0,       src->h, 0, -sy,
	     0,       0,      1, 0,
	     0,       0,      0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_draw_shader(&copy_shader.s, dst, src, mw_transform, wv_transform, &data);

	restore_blend_mode();
}

static void run_box_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy,
		int w, int h, int blur, int blur_dx, int blur_dy, bool amap)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;

	Texture tmp = {0};
	Texture *blur_src = src;
	int blur_sx = sx;
	int blur_sy = sy;
	if (src->handle == dst->handle) {
		int64_t cx0 = max((int64_t)sx, (int64_t)0);
		int64_t cy0 = max((int64_t)sy, (int64_t)0);
		int64_t cx1 = min((int64_t)sx + w, (int64_t)src->w);
		int64_t cy1 = min((int64_t)sy + h, (int64_t)src->h);
		if (cx1 <= cx0 || cy1 <= cy0)
			return;
		int cw = (int)(cx1 - cx0);
		int ch = (int)(cy1 - cy0);
		gfx_init_texture_blank(&tmp, cw, ch);
		gfx_copy_with_alpha_map(&tmp, 0, 0, src, (int)cx0, (int)cy0, cw, ch);
		blur_src = &tmp;
		blur_sx = sx - (int)cx0;
		blur_sy = sy - (int)cy0;
	}

	if (blur <= 0) {
		if (amap)
			gfx_copy_amap(dst, dx, dy, blur_src, blur_sx, blur_sy, w, h);
		else
			gfx_copy(dst, dx, dy, blur_src, blur_sx, blur_sy, w, h);
		if (tmp.handle)
			gfx_delete_texture(&tmp);
		return;
	}

	if (amap)
		glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
	else
		glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, blur_sx, blur_sy, w, h);
	data.blur_dx = blur_dx;
	data.blur_dy = blur_dy;
	data.blur_radius = blur;
	data.blur_mode = 0;
	run_copy_shader(&box_blur_shader.s, dst, blur_src, &data);

	if (tmp.handle)
		gfx_delete_texture(&tmp);
	restore_blend_mode();
}

void gfx_copy_width_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur)
{
	run_box_blur(dst, dx, dy, src, sx, sy, w, h, blur, 1, 0, false);
}

void gfx_copy_height_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur)
{
	run_box_blur(dst, dx, dy, src, sx, sy, w, h, blur, 0, 1, false);
}

void gfx_copy_amap_width_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur)
{
	run_box_blur(dst, dx, dy, src, sx, sy, w, h, blur, 1, 0, true);
}

void gfx_copy_amap_height_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur)
{
	run_box_blur(dst, dx, dy, src, sx, sy, w, h, blur, 0, 1, true);
}

void gfx_blur_rgb_to_fresh(Texture *dst, Texture *src, int blur, bool vertical)
{
	if (!dst || !src || src->w <= 0 || src->h <= 0 || dst->w != src->w || dst->h != src->h)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	if (src->handle == dst->handle) {
		run_box_blur(dst, 0, 0, src, 0, 0, src->w, src->h, blur, vertical ? 0 : 1, vertical ? 1 : 0, false);
		return;
	}
	if (blur <= 0) {
		gfx_copy_with_alpha_map(dst, 0, 0, src, 0, 0, src->w, src->h);
		return;
	}
	GLboolean was_blend = glIsEnabled(GL_BLEND);
	if (was_blend)
		glDisable(GL_BLEND);
	struct copy_data data = COPY_DATA(0, 0, 0, 0, src->w, src->h);
	data.blur_dx = vertical ? 0 : 1;
	data.blur_dy = vertical ? 1 : 0;
	data.blur_radius = blur;
	data.blur_mode = 1;
	run_copy_shader(&box_blur_shader.s, dst, src, &data);
	if (was_blend)
		glEnable(GL_BLEND);
}

void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(x, y, 0, 0, w, h);
	data.r = r / 255.0;
	data.g = g / 255.0;
	data.b = b / 255.0;
	data.a = a / 255.0;
	run_copy_shader(&fill_shader.s, dst, NULL, &data);

	restore_blend_mode();
}

void gfx_copy_stretch_with_alpha_map(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	run_copy_shader(&copy_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_grayscale(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_grayscale_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_grayscale_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_grayscale_shader.s, dst, src, &data);

	restore_blend_mode();
}

void gfx_copy_grayscale_reverse_LR_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	if (!dst || !src || w <= 0 || h <= 0)
		return;
	mat4 mw_transform = MAT4(
	     -src->w, 0,      0, sx + w,
	     0,       src->h, 0, -sy,
	     0,       0,      1, 0,
	     0,       0,      0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);

	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	ensure_draw_shader(&copy_grayscale_shader.s);
	run_draw_shader(&copy_grayscale_shader.s, dst, src, mw_transform, wv_transform, &data);

	restore_blend_mode();
}

static void draw_line(Texture *dst, int x0, int y0, int x1, int y1, struct copy_data *data)
{
	if (!dst || dst->w <= 0 || dst->h <= 0)
		return;
	GLfloat w = dst->w;
	GLfloat h = dst->h;

	mat4 mw_transform = MAT4(
	     x1 - x0, 0,       0, x0,
	     0,       y1 - y0, 0, y0,
	     0,       0,       1, 0,
	     0,       0,       0, 1);
	mat4 wv_transform = WV_TRANSFORM(w, h);

	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, w, h);

	ensure_draw_shader(&fill_shader.s);
	struct gfx_render_job job = {
		.shader = &fill_shader.s,
		.shape = GFX_LINE,
		.texture = 0,
		.world_transform = mw_transform[0],
		.view_transform = wv_transform[0],
		.data = data
	};
	gfx_render(&job);

	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
}

void gfx_draw_line(Texture *dst, int x0, int y0, int x1, int y1, int r, int g, int b)
{
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);

	struct copy_data data = {
		.r = r / 255.0,
		.g = g / 255.0,
		.b = b / 255.0,
		.a = 1
	};
	draw_line(dst, x0, y0, x1, y1, &data);

	restore_blend_mode();
}

void gfx_draw_line_to_amap(Texture *dst, int x0, int y0, int x1, int y1, int a)
{
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);

	struct copy_data data = { .a = a / 255.0 };
	draw_line(dst, x0, y0, x1, y1, &data);

	restore_blend_mode();
}

void gfx_draw_quadrilateral(Texture *dst, Texture *src, struct gfx_vertex vertices[4])
{
	if (!dst || !src)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);
	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
	gfx_render_quadrilateral(self_src.handle ? &self_src : src, vertices);
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
	restore_blend_mode();
}

void gfx_blend_quadrilateral(Texture *dst, Texture *src, struct gfx_vertex vertices[4], int a)
{
	if (!dst || !src)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	Texture *render_src = self_src.handle ? &self_src : src;
	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
#ifdef __vita__
	load_vita_const_copy_shader();
	struct copy_data data = {0};
	data.vita_mul[0] = 1.0f; data.vita_mul[1] = 1.0f; data.vita_mul[2] = 1.0f; data.vita_mul[3] = 0.0f;
	data.vita_add[0] = 0.0f; data.vita_add[1] = 0.0f; data.vita_add[2] = 0.0f; data.vita_add[3] = a / 255.0f;
	data.vita_use_tex = 1;
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	_gfx_render_quadrilateral(&vita_const_copy_shader.s, render_src, vertices, &data);
#else
	glBlendFuncSeparate(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA, GL_ZERO, GL_ONE);
	glBlendColor(0, 0, 0, a / 255.0);
	gfx_render_quadrilateral(render_src, vertices);
#endif
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
	restore_blend_mode();
}

void gfx_blend_amap_quadrilateral(Texture *dst, Texture *src, struct gfx_vertex vertices[4])
{
	if (!dst || !src)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
	gfx_render_quadrilateral(self_src.handle ? &self_src : src, vertices);
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
	restore_blend_mode();
}

void gfx_blend_amap_alpha_quadrilateral(Texture *dst, Texture *src, struct gfx_vertex vertices[4], int a)
{
	if (!dst || !src)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || (!gfx_remap_texture(src) && !src->handle))
		return;
	Texture self_src = {0};
	if (!snapshot_self_copy_src(dst, src, &self_src))
		return;
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	struct copy_data data = { .r = 1.0f, .g = 1.0f, .b = 1.0f, .a = a / 255.0f };
	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
	ensure_draw_shader(&blend_amap_alpha_bright_shader.s);
	_gfx_render_quadrilateral(&blend_amap_alpha_bright_shader.s, self_src.handle ? &self_src : src, vertices, &data);
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	if (self_src.handle)
		gfx_delete_texture(&self_src);
	restore_blend_mode();
}

// XXX: Not an actual DrawGraph function; used for rendering text
void gfx_draw_glyph_mode(Texture *dst, float dx, int dy, Texture *glyph, SDL_Color color, float scale_x, float bold_width, enum glyph_blend_mode mode)
{
	switch (mode) {
	case GLYPH_BLEND:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		break;
	case GLYPH_COPY:
		/* GL_MAX ignores blend factors in OpenGL/GLES, while SceGxm requires
		 * alphaSrc=ONE and alphaDst=ONE when alphaFunc is MAX/MIN. */
		glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ONE);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
		break;
	case GLYPH_BLEND_ALPHA:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
		break;
	case GLYPH_ALPHA_ONLY:
		glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
		break;
	}

	dx = roundf(dx);
	struct copy_data data = STRETCH_DATA(
			dx, dy, glyph->w * scale_x, glyph->h,
			0,  0,  glyph->w,           glyph->h);
	data.r = color.r / 255.0;
	data.g = color.g / 255.0;
	data.b = color.b / 255.0;
	data.a = 0.01;  // discard threshold

	if (bold_width < 0.01) {
		run_copy_shader(&blend_rmap_color_shader.s, dst, glyph, &data);
	} else {
		data.threshold = bold_width;
		run_copy_shader(&dilate_shader.s, dst, glyph, &data);
	}

	restore_blend_mode();
}

void gfx_draw_glyph(Texture *dst, float dx, int dy, Texture *glyph, SDL_Color color, float scale_x, float bold_width, bool blend)
{
	gfx_draw_glyph_mode(dst, dx, dy, glyph, color, scale_x, bold_width,
			blend ? GLYPH_BLEND : GLYPH_COPY);
}

void gfx_draw_glyph_to_pmap(Texture *dst, float dx, int dy, Texture *glyph, Rectangle glyph_pos, SDL_Color color, float scale_x)
{
	struct copy_data data = STRETCH_DATA(
			dx,          dy,          glyph_pos.w * scale_x, glyph_pos.h,
			glyph_pos.x, glyph_pos.y, glyph_pos.w,           glyph_pos.h);
	data.r = color.r / 255.0;
	data.g = color.g / 255.0;
	data.b = color.b / 255.0;
	data.a = 0.01;  // discard threshold
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
	run_copy_shader(&blend_rmap_color_shader.s, dst, glyph, &data);
	restore_blend_mode();
}

void gfx_draw_glyph_to_amap(Texture *dst, float dx, int dy, Texture *glyph, Rectangle glyph_pos, float scale_x)
{
	struct copy_data data = STRETCH_DATA(
			dx,          dy,          glyph_pos.w * scale_x, glyph_pos.h,
			glyph_pos.x, glyph_pos.y, glyph_pos.w,           glyph_pos.h);
	data.r = 1.0;
	data.g = 1.0;
	data.b = 1.0;
	data.a = 0.0;  // discard threshold
	glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
	run_copy_shader(&blend_rmap_color_shader.s, dst, glyph, &data);
	restore_blend_mode();
}

static void glyph_atlas_on_gl_reset(void)
{
	for (int i = 0; i < GLYPH_ATLAS_MAX_PAGES; i++) {
		struct glyph_atlas_page *p = &glyph_atlas_pages[i];
		p->gen++;
		if (p->gen == 0)
			p->gen = 1;
		p->tex = (Texture){0};
		p->last_used = 0;
		p->next_y = GLYPH_ATLAS_PAD;
		p->nr_shelves = 0;
	}
	glyph_atlas_last_alloc.valid = false;
}

static bool glyph_atlas_page_alloc_rect(struct glyph_atlas_page *p, int w, int h,
		int *out_x, int *out_y)
{
	int best_idx = -1;
	int best_h = INT_MAX;
	int max_waste = max(8, h / 4);
	for (int i = 0; i < p->nr_shelves; i++) {
		struct glyph_atlas_shelf *s = &p->shelves[i];
		if (s->h >= h && s->h <= h + max_waste &&
				s->next_x + w + GLYPH_ATLAS_PAD <= GLYPH_ATLAS_SIZE &&
				s->h < best_h) {
			best_h = s->h;
			best_idx = i;
		}
	}
	if (best_idx >= 0) {
		struct glyph_atlas_shelf *s = &p->shelves[best_idx];
		*out_x = s->next_x;
		*out_y = s->y;
		s->next_x += w + GLYPH_ATLAS_PAD;
		return true;
	}
	if (p->nr_shelves < GLYPH_ATLAS_MAX_SHELVES &&
			p->next_y + h + GLYPH_ATLAS_PAD <= GLYPH_ATLAS_SIZE) {
		struct glyph_atlas_shelf *s = &p->shelves[p->nr_shelves++];
		s->y = p->next_y;
		s->h = h;
		s->next_x = GLYPH_ATLAS_PAD + w + GLYPH_ATLAS_PAD;
		p->next_y += h + GLYPH_ATLAS_PAD;
		*out_x = GLYPH_ATLAS_PAD;
		*out_y = s->y;
		return true;
	}
	return false;
}

static bool glyph_atlas_init_or_clear_page(struct glyph_atlas_page *p, bool clear_existing)
{
	uint8_t *zeros = xcalloc(1, (size_t)GLYPH_ATLAS_SIZE * GLYPH_ATLAS_SIZE);
	if (clear_existing && p->tex.handle && gfx_remap_texture(&p->tex)) {
#ifndef __EMSCRIPTEN__
		GLint prev_align = 4;
		GLint prev_row_len = 0;
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_align);
		glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prev_row_len);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
#endif
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, p->tex.handle);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GLYPH_ATLAS_SIZE, GLYPH_ATLAS_SIZE,
#ifdef __vita__
				GL_LUMINANCE, GL_UNSIGNED_BYTE, zeros);
#else
				GL_RED, GL_UNSIGNED_BYTE, zeros);
#endif
#ifndef __EMSCRIPTEN__
		glPixelStorei(GL_UNPACK_ROW_LENGTH, prev_row_len);
		glPixelStorei(GL_UNPACK_ALIGNMENT, prev_align);
#endif
	} else {
		p->tex = (Texture){0};
		gfx_init_texture_rmap(&p->tex, GLYPH_ATLAS_SIZE, GLYPH_ATLAS_SIZE, zeros);
	}
	free(zeros);

	p->gen++;
	if (p->gen == 0)
		p->gen = 1;
	p->next_y = GLYPH_ATLAS_PAD;
	p->nr_shelves = 0;
	return p->tex.handle != 0;
}

bool gfx_glyph_atlas_upload(Texture *tex_out, int w, int h, const uint8_t *bitmap)
{
	glyph_atlas_last_alloc.valid = false;
	if (!tex_out || !bitmap || w <= 0 || h <= 0 ||
			w > GLYPH_ATLAS_MAX_TILE || h > GLYPH_ATLAS_MAX_TILE)
		return false;

	int chosen = -1;
	int ax = 0, ay = 0;

	// 1. Try existing live pages first.
	for (int i = 0; i < GLYPH_ATLAS_MAX_PAGES; i++) {
		struct glyph_atlas_page *p = &glyph_atlas_pages[i];
		if (!p->tex.handle)
			continue;
		if (!gfx_remap_texture(&p->tex)) {
			p->gen++;
			if (p->gen == 0)
				p->gen = 1;
			p->tex = (Texture){0};
			p->last_used = 0;
			p->next_y = GLYPH_ATLAS_PAD;
			p->nr_shelves = 0;
			continue;
		}
		if (p->next_y == 0)
			p->next_y = GLYPH_ATLAS_PAD;
		if (glyph_atlas_page_alloc_rect(p, w, h, &ax, &ay)) {
			chosen = i;
			break;
		}
	}

	// 2. Allocate a fresh unused page if available.
	if (chosen < 0) {
		for (int i = 0; i < GLYPH_ATLAS_MAX_PAGES; i++) {
			struct glyph_atlas_page *p = &glyph_atlas_pages[i];
			if (p->tex.handle)
				continue;
			if (!glyph_atlas_init_or_clear_page(p, false))
				return false;
			if (glyph_atlas_page_alloc_rect(p, w, h, &ax, &ay)) {
				chosen = i;
				break;
			}
		}
	}

	// 3. All pages are full: flush any queued glyph batch first, then reset LRU page.
	if (chosen < 0) {
		if (glyph_batch.active && glyph_batch.count > 0)
			gfx_glyph_batch_flush();
		int lru = 0;
		for (int i = 1; i < GLYPH_ATLAS_MAX_PAGES; i++) {
			if (glyph_atlas_pages[i].last_used < glyph_atlas_pages[lru].last_used)
				lru = i;
		}
		if (!glyph_atlas_init_or_clear_page(&glyph_atlas_pages[lru], true))
			return false;
		if (!glyph_atlas_page_alloc_rect(&glyph_atlas_pages[lru], w, h, &ax, &ay))
			return false;
		chosen = lru;
	}

	struct glyph_atlas_page *p = &glyph_atlas_pages[chosen];
#ifndef __EMSCRIPTEN__
	GLint prev_align = 4;
	GLint prev_row_len = 0;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_align);
	glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prev_row_len);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
#endif
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, p->tex.handle);
#ifdef __vita__
	glTexSubImage2D(GL_TEXTURE_2D, 0, ax, ay, w, h, GL_LUMINANCE, GL_UNSIGNED_BYTE, bitmap);
#else
	glTexSubImage2D(GL_TEXTURE_2D, 0, ax, ay, w, h, GL_RED, GL_UNSIGNED_BYTE, bitmap);
#endif
#ifndef __EMSCRIPTEN__
	glPixelStorei(GL_UNPACK_ROW_LENGTH, prev_row_len);
	glPixelStorei(GL_UNPACK_ALIGNMENT, prev_align);
#endif

	p->last_used = ++glyph_atlas_lru_clock;
	*tex_out = p->tex;
	glyph_atlas_last_alloc.valid = true;
	glyph_atlas_last_alloc.page = chosen;
	glyph_atlas_last_alloc.gen = p->gen;
	glyph_atlas_last_alloc.rect = (Rectangle){ ax, ay, w, h };
	return true;
}

void gfx_glyph_atlas_clear_last_alloc(void)
{
	glyph_atlas_last_alloc.valid = false;
}

bool gfx_glyph_atlas_take_last_alloc(int *page_out, uint32_t *gen_out, Rectangle *rect_out)
{
	if (!glyph_atlas_last_alloc.valid)
		return false;
	if (page_out)
		*page_out = glyph_atlas_last_alloc.page;
	if (gen_out)
		*gen_out = glyph_atlas_last_alloc.gen;
	if (rect_out)
		*rect_out = glyph_atlas_last_alloc.rect;
	glyph_atlas_last_alloc.valid = false;
	return true;
}

bool gfx_glyph_atlas_is_valid(int page, uint32_t gen, Texture *tex_out)
{
	if (page < 0 || page >= GLYPH_ATLAS_MAX_PAGES || gen == 0)
		return false;
	struct glyph_atlas_page *p = &glyph_atlas_pages[page];
	if (p->gen != gen || !p->tex.handle || !gfx_remap_texture(&p->tex))
		return false;
	p->last_used = ++glyph_atlas_lru_clock;
	if (tex_out)
		*tex_out = p->tex;
	return true;
}

void gfx_glyph_atlas_fini(void)
{
	if (glyph_batch.active && glyph_batch.count > 0)
		gfx_glyph_batch_flush();
	for (int i = 0; i < GLYPH_ATLAS_MAX_PAGES; i++) {
		struct glyph_atlas_page *p = &glyph_atlas_pages[i];
		if (p->tex.handle)
			gfx_delete_texture(&p->tex);
		p->gen++;
		if (p->gen == 0)
			p->gen = 1;
		p->tex = (Texture){0};
		p->last_used = 0;
		p->next_y = GLYPH_ATLAS_PAD;
		p->nr_shelves = 0;
	}
	glyph_atlas_lru_clock = 0;
	glyph_atlas_last_alloc.valid = false;
}

static void ensure_glyph_batch_buffers(void)
{
	if (glyph_batch_gl.initialized)
		return;
	uint16_t indices[GLYPH_BATCH_CAP * 6];
	for (int i = 0; i < GLYPH_BATCH_CAP; i++) {
		uint16_t base = (uint16_t)(i * 4);
		indices[i * 6 + 0] = base + 0;
		indices[i * 6 + 1] = base + 1;
		indices[i * 6 + 2] = base + 3;
		indices[i * 6 + 3] = base + 0;
		indices[i * 6 + 4] = base + 3;
		indices[i * 6 + 5] = base + 2;
	}
	glGenBuffers(1, &glyph_batch_gl.ebo);
	glGenVertexArrays(GLYPH_BATCH_VBO_RING_SIZE, glyph_batch_gl.vaos);
	glGenBuffers(GLYPH_BATCH_VBO_RING_SIZE, glyph_batch_gl.vbos);
	for (int r = 0; r < GLYPH_BATCH_VBO_RING_SIZE; r++) {
		glBindVertexArray(glyph_batch_gl.vaos[r]);
		glBindBuffer(GL_ARRAY_BUFFER, glyph_batch_gl.vbos[r]);
		glBufferData(GL_ARRAY_BUFFER, sizeof(glyph_batch.verts), NULL, GL_STREAM_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(struct glyph_batch_vertex),
				(void *)offsetof(struct glyph_batch_vertex, pos));
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(struct glyph_batch_vertex),
				(void *)offsetof(struct glyph_batch_vertex, uv));
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(struct glyph_batch_vertex),
				(void *)offsetof(struct glyph_batch_vertex, uv_bounds));
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, glyph_batch_gl.ebo);
		if (r == 0)
			glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
	}
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glyph_batch_gl.vbo_ring_idx = 0;
	glyph_batch_gl.initialized = true;
}

static struct glyph_batch_shader *ensure_glyph_batch_shader(bool use_dilate)
{
	struct glyph_batch_shader *sh = use_dilate ? &glyph_batch_dilate_shader : &glyph_batch_rmap_shader;
	if (sh->program)
		return sh;

	const GLchar *fs_src = use_dilate ? glyph_batch_dilate_fs_src : glyph_batch_rmap_fs_src;
	const char *label = use_dilate ? "glyph_batch_dilate" : "glyph_batch_rmap";
	GLuint program = 0;
	char cache_key[33] = { 0 };
	bool have_key = false;

	if (gfx_shader_cache_is_enabled()) {
		const char *vs_parts[2] = { draw_glsl_preamble, glyph_batch_vs_src };
		const char *fs_parts[2] = { draw_glsl_preamble, fs_src };
		have_key = gfx_shader_cache_compute_key(vs_parts, 2, fs_parts, 2, glyph_batch_attribs, 3, cache_key);
		if (have_key)
			program = gfx_shader_cache_load_program(cache_key);
	}

	if (!program) {
		program = glCreateProgram();
		GLuint vs = compile_inline_shader("glyph_batch.v", GL_VERTEX_SHADER, glyph_batch_vs_src);
		GLuint fs = compile_inline_shader(label, GL_FRAGMENT_SHADER, fs_src);
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		glBindAttribLocation(program, 0, "a_pos");
		glBindAttribLocation(program, 1, "a_uv");
		glBindAttribLocation(program, 2, "a_uv_bounds");
		if (have_key)
			gfx_shader_cache_prepare_program(program);
		glLinkProgram(program);
		glDetachShader(program, vs);
		glDetachShader(program, fs);
		glDeleteShader(vs);
		glDeleteShader(fs);
		GLint ok = GL_FALSE;
		glGetProgramiv(program, GL_LINK_STATUS, &ok);
		if (!ok) {
			char log[512] = {0};
			glGetProgramInfoLog(program, sizeof(log) - 1, NULL, log);
			ERROR("Failed to link inline shader %s: %s", label, log);
		}
		if (have_key)
			gfx_shader_cache_store_program(cache_key, program);
	}

	sh->program = program;
	sh->view_transform = glGetUniformLocation(program, "view_transform");
	sh->tex = glGetUniformLocation(program, "tex");
	sh->color = glGetUniformLocation(program, "color");
	sh->threshold = glGetUniformLocation(program, "threshold");
#ifdef __vita__
	sh->vita_tex_size = glGetUniformLocation(program, "vita_tex_size");
#endif
	return sh;
}

bool gfx_glyph_batch_begin(Texture *dst, SDL_Color color, float bold_width, int render_mode)
{
	if (glyph_batch.active)
		gfx_glyph_batch_end();
	if (!dst || (!gfx_remap_texture(dst) && !dst->handle) || dst->w <= 0 || dst->h <= 0)
		return false;

	int64_t sc_x0 = 0;
	int64_t sc_y0 = 0;
	int64_t sc_x1 = dst->w;
	int64_t sc_y1 = dst->h;
	if (draw_clip_active) {
		int64_t cx0 = draw_clip_rect.x;
		int64_t cy0 = draw_clip_rect.y;
		int64_t cx1 = cx0 + draw_clip_rect.w;
		int64_t cy1 = cy0 + draw_clip_rect.h;
		if (cx0 > sc_x0) sc_x0 = cx0;
		if (cy0 > sc_y0) sc_y0 = cy0;
		if (cx1 < sc_x1) sc_x1 = cx1;
		if (cy1 < sc_y1) sc_y1 = cy1;
	}

	glyph_batch.active = true;
	glyph_batch.clipped_empty = (sc_x1 <= sc_x0 || sc_y1 <= sc_y0);
	glyph_batch.dst = dst;
	glyph_batch.color = color;
	glyph_batch.bold_width = bold_width;
	glyph_batch.render_mode = render_mode;
	glyph_batch.sc_x0 = (int)sc_x0;
	glyph_batch.sc_y0 = (int)sc_y0;
	glyph_batch.sc_x1 = (int)sc_x1;
	glyph_batch.sc_y1 = (int)sc_y1;
	glyph_batch.tex = 0;
	glyph_batch.tex_w = 0;
	glyph_batch.tex_h = 0;
	glyph_batch.count = 0;
	return true;
}

void gfx_glyph_batch_flush(void)
{
	if (!glyph_batch.active || glyph_batch.count <= 0)
		return;
	int n = glyph_batch.count;
	glyph_batch.count = 0;

	Texture *dst = glyph_batch.dst;
	if (!dst || (!gfx_remap_texture(dst) && !dst->handle))
		return;
	if (glyph_batch.tex == dst->handle)
		gfx_flush_draw_target(dst);

	bool use_dilate = (glyph_batch.render_mode != RENDER_PMAP &&
			glyph_batch.render_mode != RENDER_AMAP &&
			glyph_batch.bold_width >= 0.01f);
	ensure_glyph_batch_buffers();
	struct glyph_batch_shader *sh = ensure_glyph_batch_shader(use_dilate);

	switch (glyph_batch.render_mode) {
	case RENDER_BLENDED:
	case RENDER_PMAP:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		break;
	case RENDER_COPY:
		/* GL_MAX ignores blend factors in OpenGL/GLES, while SceGxm requires
		 * alphaSrc=ONE and alphaDst=ONE when alphaFunc is MAX/MIN. */
		glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ONE);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
		break;
	case RENDER_BLEND_ALPHA:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
		break;
	case RENDER_ALPHA_ONLY:
		glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);
		glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
		break;
	case RENDER_AMAP:
		glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
		break;
	default:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		break;
	}

	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
	glEnable(GL_SCISSOR_TEST);
	glScissor(glyph_batch.sc_x0, glyph_batch.sc_y0,
			glyph_batch.sc_x1 - glyph_batch.sc_x0,
			glyph_batch.sc_y1 - glyph_batch.sc_y0);

	int slot = glyph_batch_gl.vbo_ring_idx;
	glyph_batch_gl.vbo_ring_idx = (slot + 1) % GLYPH_BATCH_VBO_RING_SIZE;

	glUseProgram(sh->program);
	mat4 wv = WV_TRANSFORM(dst->w, dst->h);
	glUniformMatrix4fv(sh->view_transform, 1, GL_FALSE, wv[0]);
	glUniform1i(sh->tex, 0);
	if (glyph_batch.render_mode == RENDER_AMAP) {
		glUniform4f(sh->color, 1.0f, 1.0f, 1.0f, 0.0f);
	} else {
		glUniform4f(sh->color,
				glyph_batch.color.r / 255.0f,
				glyph_batch.color.g / 255.0f,
				glyph_batch.color.b / 255.0f,
				0.01f);
	}
	if (use_dilate && GFX_UNIFORM_VALID(sh->threshold))
		glUniform1f(sh->threshold, glyph_batch.bold_width);
#ifdef __vita__
	if (GFX_UNIFORM_VALID(sh->vita_tex_size)) {
		GLfloat tw = (GLfloat)(glyph_batch.tex_w > 0 ? glyph_batch.tex_w : GLYPH_ATLAS_SIZE);
		GLfloat th = (GLfloat)(glyph_batch.tex_h > 0 ? glyph_batch.tex_h : GLYPH_ATLAS_SIZE);
		glUniform2f(sh->vita_tex_size, tw, th);
	}
#endif

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, glyph_batch.tex);
	glBindVertexArray(glyph_batch_gl.vaos[slot]);
	glBindBuffer(GL_ARRAY_BUFFER, glyph_batch_gl.vbos[slot]);
	glBufferSubData(GL_ARRAY_BUFFER, 0,
			(GLsizeiptr)((size_t)n * 4 * sizeof(struct glyph_batch_vertex)),
			glyph_batch.verts);
	glDrawElements(GL_TRIANGLES, n * 6, GL_UNSIGNED_SHORT, NULL);

	glBindVertexArray(0);
	glUseProgram(0);
	glDisable(GL_SCISSOR_TEST);
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	restore_blend_mode();
}

void gfx_glyph_batch_push(Texture *tex, Rectangle src_rect, Rectangle tile_rect,
		int dx, int dy, int dw, int dh)
{
	if (!glyph_batch.active || glyph_batch.clipped_empty ||
			dw <= 0 || dh <= 0 || src_rect.w <= 0 || src_rect.h <= 0 ||
			tile_rect.w <= 0 || tile_rect.h <= 0)
		return;
	if (!tex || (!gfx_remap_texture(tex) && !tex->handle) || tex->w <= 0 || tex->h <= 0)
		return;
	if (dx + dw <= glyph_batch.sc_x0 || dx >= glyph_batch.sc_x1 ||
			dy + dh <= glyph_batch.sc_y0 || dy >= glyph_batch.sc_y1)
		return;

	if (glyph_batch.count > 0 && glyph_batch.tex != tex->handle)
		gfx_glyph_batch_flush();
	if (glyph_batch.count == 0) {
		glyph_batch.tex = tex->handle;
		glyph_batch.tex_w = tex->w;
		glyph_batch.tex_h = tex->h;
	}

	float inv_w = 1.0f / (float)tex->w;
	float inv_h = 1.0f / (float)tex->h;
	float x0 = (float)dx;
	float y0 = (float)dy;
	float x1 = (float)(dx + dw);
	float y1 = (float)(dy + dh);
	float u0 = (float)src_rect.x * inv_w;
	float v0 = (float)src_rect.y * inv_h;
	float u1 = (float)(src_rect.x + src_rect.w) * inv_w;
	float v1 = (float)(src_rect.y + src_rect.h) * inv_h;
	float bx0 = ((float)tile_rect.x + 0.5f) * inv_w;
	float by0 = ((float)tile_rect.y + 0.5f) * inv_h;
	float bx1 = ((float)(tile_rect.x + tile_rect.w) - 0.5f) * inv_w;
	float by1 = ((float)(tile_rect.y + tile_rect.h) - 0.5f) * inv_h;
	if (bx0 > bx1)
		bx0 = bx1 = ((float)tile_rect.x + 0.5f * (float)tile_rect.w) * inv_w;
	if (by0 > by1)
		by0 = by1 = ((float)tile_rect.y + 0.5f * (float)tile_rect.h) * inv_h;

	struct glyph_batch_vertex *v = &glyph_batch.verts[glyph_batch.count * 4];
	v[0] = (struct glyph_batch_vertex){ { x0, y0 }, { u0, v0 }, { bx0, by0, bx1, by1 } };
	v[1] = (struct glyph_batch_vertex){ { x1, y0 }, { u1, v0 }, { bx0, by0, bx1, by1 } };
	v[2] = (struct glyph_batch_vertex){ { x0, y1 }, { u0, v1 }, { bx0, by0, bx1, by1 } };
	v[3] = (struct glyph_batch_vertex){ { x1, y1 }, { u1, v1 }, { bx0, by0, bx1, by1 } };
	glyph_batch.count++;
	if (glyph_batch.count == GLYPH_BATCH_CAP)
		gfx_glyph_batch_flush();
}

void gfx_glyph_batch_end(void)
{
	if (!glyph_batch.active)
		return;
	gfx_glyph_batch_flush();
	glyph_batch.active = false;
	glyph_batch.count = 0;
	glyph_batch.tex = 0;
	glyph_batch.tex_w = 0;
	glyph_batch.tex_h = 0;
}

static void ensure_fill_batch_buffers(void)
{
	if (fill_batch_gl.initialized)
		return;
	uint16_t indices[FILL_BATCH_CAP * 6];
	for (int i = 0; i < FILL_BATCH_CAP; i++) {
		uint16_t base = (uint16_t)(i * 4);
		indices[i * 6 + 0] = base + 0;
		indices[i * 6 + 1] = base + 1;
		indices[i * 6 + 2] = base + 3;
		indices[i * 6 + 3] = base + 0;
		indices[i * 6 + 4] = base + 3;
		indices[i * 6 + 5] = base + 2;
	}
	glGenBuffers(1, &fill_batch_gl.ebo);
	glGenVertexArrays(FILL_BATCH_VBO_RING_SIZE, fill_batch_gl.vaos);
	glGenBuffers(FILL_BATCH_VBO_RING_SIZE, fill_batch_gl.vbos);
	for (int r = 0; r < FILL_BATCH_VBO_RING_SIZE; r++) {
		glBindVertexArray(fill_batch_gl.vaos[r]);
		glBindBuffer(GL_ARRAY_BUFFER, fill_batch_gl.vbos[r]);
		glBufferData(GL_ARRAY_BUFFER, sizeof(fill_batch_gl.verts), NULL, GL_STREAM_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(struct fill_batch_vertex),
				(void *)offsetof(struct fill_batch_vertex, pos));
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(struct fill_batch_vertex),
				(void *)offsetof(struct fill_batch_vertex, color));
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, fill_batch_gl.ebo);
		if (r == 0)
			glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices, GL_STATIC_DRAW);
	}
	glBindVertexArray(0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	fill_batch_gl.vbo_ring_idx = 0;
	fill_batch_gl.initialized = true;
}

static struct fill_batch_shader *ensure_fill_batch_shader(void)
{
	if (fill_batch_shader.program)
		return &fill_batch_shader;

	GLuint program = 0;
	char cache_key[33] = { 0 };
	bool have_key = false;

	if (gfx_shader_cache_is_enabled()) {
		const char *vs_parts[2] = { draw_glsl_preamble, fill_batch_vs_src };
		const char *fs_parts[2] = { draw_glsl_preamble, fill_batch_fs_src };
		have_key = gfx_shader_cache_compute_key(vs_parts, 2, fs_parts, 2, fill_batch_attribs, 2, cache_key);
		if (have_key)
			program = gfx_shader_cache_load_program(cache_key);
	}

	if (!program) {
		program = glCreateProgram();
		GLuint vs = compile_inline_shader("fill_batch.v", GL_VERTEX_SHADER, fill_batch_vs_src);
		GLuint fs = compile_inline_shader("fill_batch.f", GL_FRAGMENT_SHADER, fill_batch_fs_src);
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		glBindAttribLocation(program, 0, "a_pos");
		glBindAttribLocation(program, 1, "a_color");
		if (have_key)
			gfx_shader_cache_prepare_program(program);
		glLinkProgram(program);
		glDetachShader(program, vs);
		glDetachShader(program, fs);
		glDeleteShader(vs);
		glDeleteShader(fs);
		GLint ok = GL_FALSE;
		glGetProgramiv(program, GL_LINK_STATUS, &ok);
		if (!ok) {
			char log[512] = {0};
			glGetProgramInfoLog(program, sizeof(log) - 1, NULL, log);
			ERROR("Failed to link inline shader fill_batch: %s", log);
		}
		if (have_key)
			gfx_shader_cache_store_program(cache_key, program);
	}

	fill_batch_shader.program = program;
	fill_batch_shader.view_transform = glGetUniformLocation(program, "view_transform");
	return &fill_batch_shader;
}

void gfx_fill_rects_batch(Texture *dst, enum gfx_fill_rect_mode mode,
		const struct gfx_fill_rect *rects, int count)
{
	if (!dst || !rects || count <= 0)
		return;
	if ((!gfx_remap_texture(dst) && !dst->handle) || dst->w <= 0 || dst->h <= 0)
		return;

	int64_t sc_x0 = 0;
	int64_t sc_y0 = 0;
	int64_t sc_x1 = dst->w;
	int64_t sc_y1 = dst->h;
	if (draw_clip_active) {
		int64_t cx0 = draw_clip_rect.x;
		int64_t cy0 = draw_clip_rect.y;
		int64_t cx1 = cx0 + draw_clip_rect.w;
		int64_t cy1 = cy0 + draw_clip_rect.h;
		if (cx0 > sc_x0) sc_x0 = cx0;
		if (cy0 > sc_y0) sc_y0 = cy0;
		if (cx1 < sc_x1) sc_x1 = cx1;
		if (cy1 < sc_y1) sc_y1 = cy1;
	}
	if (sc_x1 <= sc_x0 || sc_y1 <= sc_y0)
		return;

	bool state_bound = false;
	GLuint fbo = 0;
	int chunks_flushed = 0;
	int n = 0;

	for (int i = 0; i <= count; i++) {
		bool flush_now = (i == count) || (n == FILL_BATCH_CAP);
		if (flush_now && n > 0) {
			if (!state_bound) {
				ensure_fill_batch_buffers();
				struct fill_batch_shader *sh = ensure_fill_batch_shader();
				glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
				switch (mode) {
				case GFX_FILL_RECT_RGB:
					glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ZERO, GL_ONE);
					break;
				case GFX_FILL_RECT_AMAP:
					glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ZERO);
					break;
				case GFX_FILL_RECT_ALPHA_COLOR:
					glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA,
							GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
					break;
				case GFX_FILL_RECT_WITH_ALPHA:
					glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
					break;
				}
				fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
				glEnable(GL_SCISSOR_TEST);
				glScissor((GLint)sc_x0, (GLint)sc_y0,
						(GLsizei)(sc_x1 - sc_x0), (GLsizei)(sc_y1 - sc_y0));
				glUseProgram(sh->program);
				mat4 wv = WV_TRANSFORM(dst->w, dst->h);
				glUniformMatrix4fv(sh->view_transform, 1, GL_FALSE, wv[0]);
				state_bound = true;
			}

			int slot = fill_batch_gl.vbo_ring_idx;
			fill_batch_gl.vbo_ring_idx = (slot + 1) % FILL_BATCH_VBO_RING_SIZE;
			glBindVertexArray(fill_batch_gl.vaos[slot]);
			glBindBuffer(GL_ARRAY_BUFFER, fill_batch_gl.vbos[slot]);
			if (chunks_flushed >= FILL_BATCH_VBO_RING_SIZE) {
				glBufferData(GL_ARRAY_BUFFER, sizeof(fill_batch_gl.verts), NULL, GL_STREAM_DRAW);
			}
			glBufferSubData(GL_ARRAY_BUFFER, 0,
					(GLsizeiptr)((size_t)n * 4 * sizeof(struct fill_batch_vertex)),
					fill_batch_gl.verts);
			glDrawElements(GL_TRIANGLES, n * 6, GL_UNSIGNED_SHORT, NULL);
			chunks_flushed++;
			n = 0;
		}
		if (i == count)
			break;

		const struct gfx_fill_rect *r = &rects[i];
		if (r->w <= 0 || r->h <= 0)
			continue;
		int64_t rx0 = r->x;
		int64_t ry0 = r->y;
		int64_t rx1 = rx0 + r->w;
		int64_t ry1 = ry0 + r->h;
		if (rx0 < sc_x0) rx0 = sc_x0;
		if (ry0 < sc_y0) ry0 = sc_y0;
		if (rx1 > sc_x1) rx1 = sc_x1;
		if (ry1 > sc_y1) ry1 = sc_y1;
		if (rx1 <= rx0 || ry1 <= ry0)
			continue;

		float cr, cg, cb, ca;
		if (mode == GFX_FILL_RECT_AMAP) {
			cr = 0.0f;
			cg = 0.0f;
			cb = 0.0f;
			ca = r->a / 255.0f;
		} else if (mode == GFX_FILL_RECT_RGB) {
			cr = r->r / 255.0f;
			cg = r->g / 255.0f;
			cb = r->b / 255.0f;
			ca = 1.0f;
		} else {
			cr = r->r / 255.0f;
			cg = r->g / 255.0f;
			cb = r->b / 255.0f;
			ca = r->a / 255.0f;
		}

		float x0 = (float)rx0;
		float y0 = (float)ry0;
		float x1 = (float)rx1;
		float y1 = (float)ry1;
		struct fill_batch_vertex *v = &fill_batch_gl.verts[n * 4];
		v[0] = (struct fill_batch_vertex){ { x0, y0 }, { cr, cg, cb, ca } };
		v[1] = (struct fill_batch_vertex){ { x1, y0 }, { cr, cg, cb, ca } };
		v[2] = (struct fill_batch_vertex){ { x0, y1 }, { cr, cg, cb, ca } };
		v[3] = (struct fill_batch_vertex){ { x1, y1 }, { cr, cg, cb, ca } };
		n++;
	}

	if (state_bound) {
		glBindVertexArray(0);
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glUseProgram(0);
		glDisable(GL_SCISSOR_TEST);
		gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
		restore_blend_mode();
	}
}

void gfx_copy_stretch_blend_straight_alpha(Texture *dst, int dx, int dy, int dw, int dh,
		Texture *src, int sx, int sy, int sw, int sh)
{
	if (!dst || !dst->handle || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0)
		return;

	Texture under = {0};
	if (dx < 0 || dy < 0 ||
			(int64_t)dx + dw > dst->w ||
			(int64_t)dy + dh > dst->h) {
		gfx_init_texture_rgba(&under, dw, dh, (SDL_Color){0, 0, 0, 0});
	} else {
		gfx_init_texture_blank(&under, dw, dh);
	}
	gfx_copy_with_alpha_map(&under, 0, 0, dst, dx, dy, dw, dh);

	glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ZERO);
	struct copy_data data = STRETCH_DATA(dx, dy, dw, dh, sx, sy, sw, sh);
	data.dst_texture = under.handle;
	run_copy_shader(&copy_straight_alpha_shader, dst, src, &data);
	gfx_delete_texture(&under);
	restore_blend_mode();
}

void gfx_blend_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h)
{
	glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	struct copy_data data = COPY_DATA(dx, dy, sx, sy, w, h);
	run_copy_shader(&copy_shader.s, dst, src, &data);
	restore_blend_mode();
}

void gfx_draw_shape_mask(Texture *dst, int dx, int dy, int w, int h, const uint8_t *cov, SDL_Color color, int mode)
{
	if (!dst || (!gfx_remap_texture(dst) && !dst->handle) || w <= 0 || h <= 0 || !cov)
		return;
	size_t n = (size_t)w * h;
	SDL_Color *pixels = xmalloc(n * sizeof(SDL_Color));
	if (mode == 1 || mode == 2) {
		for (size_t i = 0; i < n; i++) {
			uint8_t c = cov[i];
			pixels[i] = (SDL_Color){ c, c, c, c };
		}
	} else if (mode == 3 || mode == 4) {
		for (size_t i = 0; i < n; i++) {
			uint8_t eff = (uint8_t)((cov[i] * (int)color.a + 127) / 255);
			pixels[i] = (SDL_Color){ color.r, color.g, color.b, eff };
		}
	} else {
		for (size_t i = 0; i < n; i++) {
			pixels[i] = (SDL_Color){ color.r, color.g, color.b, cov[i] };
		}
	}

	Texture src;
	gfx_init_texture_with_pixels(&src, w, h, pixels);
	free(pixels);

	struct copy_data data = COPY_DATA(dx, dy, 0, 0, w, h);
	if (mode == 1) {
		// WithAlpha: dst.rgba = mix(dst.rgba, color.rgba, cov)
		glBlendFuncSeparate(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
		run_copy_shader(&copy_shader.s, dst, &src, &data);
		if (color.r || color.g || color.b || color.a) {
#ifdef __vita__
			data.vita_mul[0] = color.r / 255.0f; data.vita_mul[1] = color.g / 255.0f;
			data.vita_mul[2] = color.b / 255.0f; data.vita_mul[3] = color.a / 255.0f;
			data.vita_add[0] = 0.0f; data.vita_add[1] = 0.0f; data.vita_add[2] = 0.0f; data.vita_add[3] = 0.0f;
			data.vita_use_tex = 1;
			glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
			run_copy_shader(&vita_const_copy_shader.s, dst, &src, &data);
#else
			glBlendColor(color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f);
			glBlendFuncSeparate(GL_CONSTANT_COLOR, GL_ONE, GL_CONSTANT_ALPHA, GL_ONE);
			run_copy_shader(&copy_shader.s, dst, &src, &data);
#endif
		}
	} else if (mode == 2) {
		// AMap: dst.a = mix(dst.a, color.a, cov), dst.rgb unchanged
		glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
		run_copy_shader(&copy_shader.s, dst, &src, &data);
		if (color.a) {
#ifdef __vita__
			data.vita_mul[0] = 0.0f; data.vita_mul[1] = 0.0f; data.vita_mul[2] = 0.0f; data.vita_mul[3] = color.a / 255.0f;
			data.vita_add[0] = 0.0f; data.vita_add[1] = 0.0f; data.vita_add[2] = 0.0f; data.vita_add[3] = 0.0f;
			data.vita_use_tex = 1;
			glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ONE, GL_ONE);
			run_copy_shader(&vita_const_copy_shader.s, dst, &src, &data);
#else
			glBlendColor(0.0f, 0.0f, 0.0f, color.a / 255.0f);
			glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_CONSTANT_ALPHA, GL_ONE);
			run_copy_shader(&copy_shader.s, dst, &src, &data);
#endif
		}
	} else if (mode == 4) {
		// AlphaBlend: Porter-Duff src-over
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		run_copy_shader(&copy_shader.s, dst, &src, &data);
	} else {
		// Mode 0 (RGB) & Mode 3 (Blend): blend RGB, preserve dst.a
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
		run_copy_shader(&copy_shader.s, dst, &src, &data);
	}

	restore_blend_mode();
	gfx_delete_texture(&src);
}
