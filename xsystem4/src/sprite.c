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

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "asset_manager.h"
#include "audio.h"
#include "input.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "json.h"
#include "plugin.h"
#include "sprite.h"
#include "vm.h"
#include "vm/page.h"
#include "xsystem4.h"

bool sact_dirty = true;

LIST_HEAD(listhead, sact_sprite) sprites_with_plugins =
	LIST_HEAD_INITIALIZER(sprites_with_plugins);

void RE_plugin_detach_sprite(struct draw_plugin *plugin);

// XXX: sprites should typically be set to zero and then initialized with this
//      function upon allocation.
void sprite_init(struct sact_sprite *sp)
{
	sp->blend_rate = 255;
	sp->multiply_color = (SDL_Color){255,255,255,255};
}

static void sprite_text_ops_free(struct sact_sprite *sp);

void sprite_free(struct sact_sprite *sp)
{
	scene_unregister_sprite(&sp->sp);
	gfx_delete_texture(&sp->texture);
	gfx_delete_texture(&sp->text.texture);
	sprite_text_ops_free(sp);
	if (sp->plugin) {
		struct draw_plugin *plugin = sp->plugin;
		sp->plugin = NULL;
		LIST_REMOVE(sp, entry);
		if (plugin->free)
			plugin->free(plugin);
		else if (plugin->name && !strcmp(plugin->name, "ReignEngine"))
			RE_plugin_detach_sprite(plugin);
	}
	// restore to initial state
	memset(sp, 0, sizeof(struct sact_sprite));
	sprite_init(sp);
}

static void sprite_init_texture(struct sact_sprite *sp)
{
	gfx_remap_texture(&sp->texture);
	if (!sp->texture.handle) {
		if (sp->sp.has_alpha)
			gfx_init_texture_rgba(&sp->texture, sp->rect.w, sp->rect.h, sp->color);
		else
			gfx_init_texture_rgb(&sp->texture, sp->rect.w, sp->rect.h, sp->color);
		if (sp->plugin)
			gfx_invalidate_texture_alpha(&sp->texture);
	}
}

static struct sprite_shader {
	struct shader s;
	GLuint blend_rate;
	GLuint multiply_color;
	GLuint add_color;
	GLuint draw_filter;
	GLuint uv_rect;
} sprite_shader = {0};

static enum {
	SPRITE_SHADER_NONE,
	SPRITE_SHADER_SACT,
	SPRITE_SHADER_CHIPMUNK,
} sprite_shader_mode = SPRITE_SHADER_NONE;

struct sprite_render_data {
	struct sact_sprite *sp;
	float uv_rect[4];
};

static void prepare_sact_shader(struct gfx_render_job *job, void *data)
{
	struct sprite_shader *s = (struct sprite_shader*)job->shader;
	struct sprite_render_data *rd = (struct sprite_render_data*)data;
	struct sact_sprite *sp = rd->sp;
	glUniform1f(s->blend_rate, sp->blend_rate / 255.0f);
	glUniform3f(s->multiply_color,
			sp->multiply_color.r / 255.0f,
			sp->multiply_color.g / 255.0f,
			sp->multiply_color.b / 255.0f);
}

static void prepare_chipmunk_shader(struct gfx_render_job *job, void *data)
{
	struct sprite_shader *s = (struct sprite_shader*)job->shader;
	struct sprite_render_data *rd = (struct sprite_render_data*)data;
	struct sact_sprite *sp = rd->sp;
	glUniform1f(s->blend_rate, sp->blend_rate / 255.0f);
	glUniform3f(s->multiply_color,
			sp->multiply_color.r / 255.0f,
			sp->multiply_color.g / 255.0f,
			sp->multiply_color.b / 255.0f);
	glUniform3f(s->add_color,
			sp->add_color.r / 255.0f,
			sp->add_color.g / 255.0f,
			sp->add_color.b / 255.0f);
	int filter = 0;
	if (sp->draw_method == DRAW_METHOD_MULTIPLY)
		filter = 2;
	else if (sp->draw_method == DRAW_METHOD_SCREEN)
		filter = 3;
	glUniform1i(s->draw_filter, filter);
	glUniform4fv(s->uv_rect, 1, rd->uv_rect);
}

static void sprite_load_sact_shader(void)
{
	gfx_load_shader(&sprite_shader.s, "shaders/render.v.glsl", "shaders/sprite.f.glsl");
	sprite_shader.blend_rate = glGetUniformLocation(sprite_shader.s.program, "blend_rate");
	sprite_shader.multiply_color = glGetUniformLocation(sprite_shader.s.program, "multiply_color");
	sprite_shader.s.prepare = prepare_sact_shader;
}

static void sprite_load_chipmunk_shader(void)
{
	gfx_load_shader(&sprite_shader.s, "shaders/parts.v.glsl", "shaders/parts.f.glsl");
	sprite_shader.blend_rate = glGetUniformLocation(sprite_shader.s.program, "blend_rate");
	sprite_shader.multiply_color = glGetUniformLocation(sprite_shader.s.program, "multiply_color");
	sprite_shader.add_color = glGetUniformLocation(sprite_shader.s.program, "add_color");
	sprite_shader.draw_filter = glGetUniformLocation(sprite_shader.s.program, "draw_filter");
	sprite_shader.uv_rect = glGetUniformLocation(sprite_shader.s.program, "uv_rect");
	sprite_shader.s.prepare = prepare_chipmunk_shader;
	glUseProgram(sprite_shader.s.program);
	glUniform1i(glGetUniformLocation(sprite_shader.s.program, "use_clipper"), 0);
	glUseProgram(0);
}

static void sprite_on_gl_reset(possibly_unused void *user)
{
	if (sprite_shader_mode == SPRITE_SHADER_SACT)
		sprite_load_sact_shader();
	else if (sprite_shader_mode == SPRITE_SHADER_CHIPMUNK)
		sprite_load_chipmunk_shader();
}

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
void sprite_end_session(void)
{
	sprite_cg_cache_reset();
	sprite_shader = (struct sprite_shader){0};
	sprite_shader_mode = SPRITE_SHADER_NONE;
	sact_dirty = true;
}
#endif

void sprite_init_sact(void)
{
	if (sprite_shader.s.prepare) {
		if (sprite_shader.s.prepare != prepare_sact_shader) {
			WARNING("mixed SACT2/ChipmunkSpriteEngine initialization");
		}
		return;
	}
	sprite_shader_mode = SPRITE_SHADER_SACT;
	sprite_load_sact_shader();
	gfx_register_reset_callback(sprite_on_gl_reset, NULL);
}

void sprite_init_chipmunk(void)
{
	if (sprite_shader.s.prepare) {
		if (sprite_shader.s.prepare != prepare_chipmunk_shader) {
			WARNING("mixed SACT2/ChipmunkSpriteEngine initialization");
		} else {
			return;
		}
	}
	sprite_shader_mode = SPRITE_SHADER_CHIPMUNK;
	sprite_load_chipmunk_shader();
	gfx_register_reset_callback(sprite_on_gl_reset, NULL);
}

static void sprite_render_tex(struct sact_sprite *sp, struct texture *t)
{
	gfx_remap_texture(t);
	if (!t || !t->handle || t->w <= 0 || t->h <= 0)
		return;

	struct sprite_render_data rd = {
		.sp = sp,
		.uv_rect = { 0.0f, 0.0f, 1.0f, 1.0f }
	};

	if (sprite_shader.s.prepare == prepare_chipmunk_shader
			&& (sp->surface_area.w > 0 || sp->surface_area.h > 0)) {
		int cx0 = max(0, sp->surface_area.x);
		int cy0 = max(0, sp->surface_area.y);
		int cx1 = min(t->w, sp->surface_area.x + sp->surface_area.w);
		int cy1 = min(t->h, sp->surface_area.y + sp->surface_area.h);
		if (cx1 <= cx0 || cy1 <= cy0)
			return;
		float cw = (float)(cx1 - cx0);
		float ch = (float)(cy1 - cy0);
		rd.uv_rect[0] = (float)cx0 / (float)t->w;
		rd.uv_rect[1] = (float)cy0 / (float)t->h;
		rd.uv_rect[2] = cw / (float)t->w;
		rd.uv_rect[3] = ch / (float)t->h;
		mat4 world_transform = WORLD_TRANSFORM(cw, ch,
			sp->rect.x + cx0 - sp->surface_area.x,
			sp->rect.y + cy0 - sp->surface_area.y);
		mat4 view_transform = WV_TRANSFORM(config.view_width, config.view_height);
		struct gfx_render_job job = {
			.shader = &sprite_shader.s,
			.shape = GFX_RECTANGLE,
			.texture = t->handle,
			.world_transform = world_transform[0],
			.view_transform = view_transform[0],
			.data = &rd
		};
		gfx_render(&job);
		return;
	}

	Rectangle r = sp->rect;
	if (sp->surface_area.x || sp->surface_area.y) {
		r.x -= sp->surface_area.x;
		r.y -= sp->surface_area.y;
	}
	_gfx_render_texture(&sprite_shader.s, t, &r, &rd);
}

static void sprite_render(struct sprite *_sp)
{
	struct sact_sprite *sp = (struct sact_sprite*)_sp;
	if (sp->plugin && sp->plugin->render) {
		sp->plugin->render(sp);
		return;
	}

	sprite_init_texture(sp);

	switch (sp->draw_method) {
	case DRAW_METHOD_SCREEN:
		glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
		break;
	case DRAW_METHOD_MULTIPLY:
		glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
		break;
	case DRAW_METHOD_ADDITIVE:
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
		break;
	case DRAW_METHOD_NORMAL:
		break;
	}

	sprite_render_tex(sp, &sp->texture);
	if (sp->text.texture.handle) {
		sprite_render_tex(sp, &sp->text.texture);
	}

	if (sp->draw_method != DRAW_METHOD_NORMAL)
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
}

struct texture *sprite_get_texture(struct sact_sprite *sp)
{
	sprite_init_texture(sp);
	return &sp->texture;
}

static cJSON *_sprite_to_json(struct sprite *sp, bool verbose)
{
	return sprite_to_json((struct sact_sprite*)sp, verbose);
}

void sprite_set_cg(struct sact_sprite *sp, struct cg *cg)
{
	gfx_delete_texture(&sp->texture);
	gfx_init_texture_with_cg(&sp->texture, cg);
	sp->rect.w = cg->metrics.w;
	sp->rect.h = cg->metrics.h;
	sp->sp.has_pixel = true;
	sp->sp.has_alpha = cg->metrics.has_alpha;
	sp->sp.render = sprite_render;
	sp->sp.to_json = _sprite_to_json;
	sprite_dirty(sp);
}

// XXX: Only used in English Rance VI
void sprite_set_cg_2x(struct sact_sprite *sp, struct cg *cg)
{
	// load CG at 1x
	Texture tmp;
	gfx_init_texture_with_cg(&tmp, cg);

	SDL_Color c = { 0, 0, 0, 255 };
	int w = cg->metrics.w*2;
	int h = cg->metrics.h*2;

	// upscale into sprite texture
	gfx_delete_texture(&sp->texture);
	if (cg->metrics.has_alpha) {
		gfx_init_texture_rgba(&sp->texture, w, h, c);
	} else {
		gfx_init_texture_rgb(&sp->texture, w, h, c);
	}
	gfx_copy_stretch_with_alpha_map(&sp->texture, 0, 0, w, h, &tmp, 0, 0, cg->metrics.w, cg->metrics.h);

	sp->rect.w = w;
	sp->rect.h = h;
	sp->sp.has_pixel = true;
	sp->sp.has_alpha = cg->metrics.has_alpha;
	sp->sp.render = sprite_render;
	sp->sp.to_json = _sprite_to_json;
	sprite_dirty(sp);
	gfx_delete_texture(&tmp);
}

#define SPRITE_CG_CACHE_BUCKETS 256
#define SPRITE_CG_CACHE_SAVE_ID_TAG 0x7f000000u
#define SPRITE_CG_CACHE_MIB ((size_t)1024u * 1024u)

struct sprite_cg_cache_entry {
	struct cg *cg;
	size_t bytes;
	int cg_no;
	bool indexed_by_id;
	char *name;
	uint32_t name_hash;
	struct sprite_cg_cache_entry *lru_prev;
	struct sprite_cg_cache_entry *lru_next;
	struct sprite_cg_cache_entry *id_next;
	struct sprite_cg_cache_entry *name_next;
};

static struct {
	struct sprite_cg_cache_entry *by_id[SPRITE_CG_CACHE_BUCKETS];
	struct sprite_cg_cache_entry *by_name[SPRITE_CG_CACHE_BUCKETS];
	struct sprite_cg_cache_entry *lru_head;
	struct sprite_cg_cache_entry *lru_tail;
	size_t bytes_used;
	int count;
	size_t hard_max_bytes;
	int hard_max_count;
	size_t max_bytes;
	int max_count;
	uint64_t archive_gen;
	bool initialized;
} sprite_cg_cache = {0};

static void sprite_cg_cache_platform_defaults(size_t *hard_bytes, int *hard_count, size_t *default_bytes)
{
#if defined(__vita__)
	*hard_bytes = 8u * SPRITE_CG_CACHE_MIB;
	*hard_count = 32;
	*default_bytes = 8u * SPRITE_CG_CACHE_MIB;
#elif defined(__SWITCH__)
	*hard_bytes = 16u * SPRITE_CG_CACHE_MIB;
	*hard_count = 64;
	*default_bytes = 16u * SPRITE_CG_CACHE_MIB;
#elif defined(__ANDROID__) || defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	*hard_bytes = 24u * SPRITE_CG_CACHE_MIB;
	*hard_count = 96;
	*default_bytes = 24u * SPRITE_CG_CACHE_MIB;
#else
	*hard_bytes = 64u * SPRITE_CG_CACHE_MIB;
	*hard_count = 256;
	*default_bytes = 48u * SPRITE_CG_CACHE_MIB;
#endif
}

static void sprite_cg_cache_ensure_init(void)
{
	if (sprite_cg_cache.initialized)
		return;
	size_t hard_bytes = 0, default_bytes = 0;
	int hard_count = 0;
	sprite_cg_cache_platform_defaults(&hard_bytes, &hard_count, &default_bytes);
	sprite_cg_cache.hard_max_bytes = hard_bytes;
	sprite_cg_cache.hard_max_count = hard_count;
	sprite_cg_cache.max_bytes = default_bytes <= hard_bytes ? default_bytes : hard_bytes;
	sprite_cg_cache.max_count = hard_count;
	sprite_cg_cache.archive_gen = asset_cg_archive_gen();
	sprite_cg_cache.initialized = true;
}

static inline unsigned sprite_cg_cache_id_bucket(int cg_no)
{
	uint32_t x = (uint32_t)cg_no;
	x ^= x >> 16;
	x *= 0x45d9f3bu;
	x ^= x >> 16;
	return x & (SPRITE_CG_CACHE_BUCKETS - 1);
}

static uint32_t sprite_cg_cache_hash_name(const char *name)
{
	uint32_t h = 2166136261u;
	for (const unsigned char *p = (const unsigned char *)name; *p; p++) {
		h ^= *p;
		h *= 16777619u;
	}
	return h;
}

static inline bool sprite_cg_cache_id_cacheable(int cg_no)
{
	if (cg_no <= 0)
		return false;
	if (((uint32_t)cg_no & SPRITE_CG_CACHE_SAVE_ID_TAG) == SPRITE_CG_CACHE_SAVE_ID_TAG)
		return false;
	return true;
}

static inline bool sprite_cg_cache_name_cacheable(const char *name)
{
	if (!name || !name[0])
		return false;
	if (strncmp(name, "<save>", 6) == 0)
		return false;
	return true;
}

static bool sprite_cg_cache_compute_bytes(const struct cg *cg, size_t *bytes_out)
{
	if (!cg || !cg->pixels || cg->metrics.w <= 0 || cg->metrics.h <= 0)
		return false;
	size_t w = (size_t)cg->metrics.w;
	size_t h = (size_t)cg->metrics.h;
	if (w > SIZE_MAX / 4u / h)
		return false;
	*bytes_out = w * h * 4u;
	return true;
}

static struct sprite_cg_cache_entry *sprite_cg_cache_find_by_id(int cg_no)
{
	unsigned b = sprite_cg_cache_id_bucket(cg_no);
	for (struct sprite_cg_cache_entry *e = sprite_cg_cache.by_id[b]; e; e = e->id_next) {
		if (e->cg_no == cg_no)
			return e;
	}
	return NULL;
}

static struct sprite_cg_cache_entry *sprite_cg_cache_find_by_name(const char *name, uint32_t hash)
{
	unsigned b = hash & (SPRITE_CG_CACHE_BUCKETS - 1);
	for (struct sprite_cg_cache_entry *e = sprite_cg_cache.by_name[b]; e; e = e->name_next) {
		if (e->name_hash == hash && e->name && strcmp(e->name, name) == 0)
			return e;
	}
	return NULL;
}

static void sprite_cg_cache_promote(struct sprite_cg_cache_entry *e)
{
	if (sprite_cg_cache.lru_head == e)
		return;
	if (e->lru_prev)
		e->lru_prev->lru_next = e->lru_next;
	if (e->lru_next)
		e->lru_next->lru_prev = e->lru_prev;
	else
		sprite_cg_cache.lru_tail = e->lru_prev;
	e->lru_prev = NULL;
	e->lru_next = sprite_cg_cache.lru_head;
	if (sprite_cg_cache.lru_head)
		sprite_cg_cache.lru_head->lru_prev = e;
	else
		sprite_cg_cache.lru_tail = e;
	sprite_cg_cache.lru_head = e;
}

static void sprite_cg_cache_evict_entry(struct sprite_cg_cache_entry *e)
{
	if (e->lru_prev)
		e->lru_prev->lru_next = e->lru_next;
	else
		sprite_cg_cache.lru_head = e->lru_next;
	if (e->lru_next)
		e->lru_next->lru_prev = e->lru_prev;
	else
		sprite_cg_cache.lru_tail = e->lru_prev;

	if (e->indexed_by_id) {
		unsigned b = sprite_cg_cache_id_bucket(e->cg_no);
		struct sprite_cg_cache_entry **pp = &sprite_cg_cache.by_id[b];
		while (*pp) {
			if (*pp == e) {
				*pp = e->id_next;
				break;
			}
			pp = &(*pp)->id_next;
		}
	}

	if (e->name) {
		unsigned b = e->name_hash & (SPRITE_CG_CACHE_BUCKETS - 1);
		struct sprite_cg_cache_entry **pp = &sprite_cg_cache.by_name[b];
		while (*pp) {
			if (*pp == e) {
				*pp = e->name_next;
				break;
			}
			pp = &(*pp)->name_next;
		}
	}

	assert(sprite_cg_cache.bytes_used >= e->bytes);
	assert(sprite_cg_cache.count > 0);
	sprite_cg_cache.bytes_used -= e->bytes;
	sprite_cg_cache.count--;
	cg_free(e->cg);
	free(e->name);
	free(e);
}

static void sprite_cg_cache_evict_to_budget(void)
{
	while (sprite_cg_cache.lru_tail &&
	       (sprite_cg_cache.bytes_used > sprite_cg_cache.max_bytes ||
	        sprite_cg_cache.count > sprite_cg_cache.max_count)) {
		sprite_cg_cache_evict_entry(sprite_cg_cache.lru_tail);
	}
}

void sprite_cg_cache_clear(void)
{
	struct sprite_cg_cache_entry *e = sprite_cg_cache.lru_head;
	while (e) {
		struct sprite_cg_cache_entry *next = e->lru_next;
		cg_free(e->cg);
		free(e->name);
		free(e);
		e = next;
	}
	memset(sprite_cg_cache.by_id, 0, sizeof(sprite_cg_cache.by_id));
	memset(sprite_cg_cache.by_name, 0, sizeof(sprite_cg_cache.by_name));
	sprite_cg_cache.lru_head = NULL;
	sprite_cg_cache.lru_tail = NULL;
	sprite_cg_cache.bytes_used = 0;
	sprite_cg_cache.count = 0;
	if (sprite_cg_cache.initialized)
		sprite_cg_cache.archive_gen = asset_cg_archive_gen();
}

void sprite_cg_cache_reset(void)
{
	sprite_cg_cache_clear();
	sprite_cg_cache.hard_max_bytes = 0;
	sprite_cg_cache.hard_max_count = 0;
	sprite_cg_cache.max_bytes = 0;
	sprite_cg_cache.max_count = 0;
	sprite_cg_cache.archive_gen = 0;
	sprite_cg_cache.initialized = false;
}

static void sprite_cg_cache_sync_gen(void)
{
	sprite_cg_cache_ensure_init();
	uint64_t gen = asset_cg_archive_gen();
	if (sprite_cg_cache.archive_gen != gen) {
		sprite_cg_cache_clear();
		sprite_cg_cache.archive_gen = gen;
	}
}

void sprite_cg_cache_configure_switch_budget(bool applet_mode)
{
	sprite_cg_cache_ensure_init();
	sprite_cg_cache.hard_max_bytes = (applet_mode ? 8u : 16u) * SPRITE_CG_CACHE_MIB;
	sprite_cg_cache.hard_max_count = applet_mode ? 32 : 64;
	if (sprite_cg_cache.max_bytes > sprite_cg_cache.hard_max_bytes)
		sprite_cg_cache.max_bytes = sprite_cg_cache.hard_max_bytes;
	if (sprite_cg_cache.max_count > sprite_cg_cache.hard_max_count)
		sprite_cg_cache.max_count = sprite_cg_cache.hard_max_count;
	sprite_cg_cache_evict_to_budget();
}

void sprite_cg_cache_configure(int cg_cache_size)
{
	sprite_cg_cache_ensure_init();
	size_t hard_max = sprite_cg_cache.hard_max_bytes;
	size_t min_bytes = 4u * SPRITE_CG_CACHE_MIB;
	if (min_bytes > hard_max)
		min_bytes = hard_max;

	size_t target;
	if (cg_cache_size <= 0) {
		size_t unused_hb = 0, def_bytes = 0;
		int unused_hc = 0;
		sprite_cg_cache_platform_defaults(&unused_hb, &unused_hc, &def_bytes);
		target = def_bytes;
		if (target > hard_max)
			target = hard_max;
	} else if (cg_cache_size <= 512) {
		target = (size_t)cg_cache_size * SPRITE_CG_CACHE_MIB;
		if (target < min_bytes)
			target = min_bytes;
		if (target > hard_max)
			target = hard_max;
	} else {
		if ((size_t)cg_cache_size >= SPRITE_CG_CACHE_MIB) {
			target = (size_t)cg_cache_size;
			if (target < min_bytes)
				target = min_bytes;
			if (target > hard_max)
				target = hard_max;
		} else {
			target = hard_max;
		}
	}
	sprite_cg_cache.max_bytes = target;
	sprite_cg_cache.max_count = sprite_cg_cache.hard_max_count;
	sprite_cg_cache_evict_to_budget();
}

void sprite_cg_cache_set_budget(size_t max_bytes, int max_count)
{
	sprite_cg_cache_ensure_init();
	if (max_count < 0)
		max_count = 0;
	if (max_bytes > sprite_cg_cache.hard_max_bytes)
		max_bytes = sprite_cg_cache.hard_max_bytes;
	if (max_count > sprite_cg_cache.hard_max_count)
		max_count = sprite_cg_cache.hard_max_count;
	sprite_cg_cache.max_bytes = max_bytes;
	sprite_cg_cache.max_count = max_count;
	sprite_cg_cache_evict_to_budget();
}

static struct sprite_cg_cache_entry *sprite_cg_cache_insert(struct cg *cg, size_t bytes,
		int cg_no, bool index_by_id, const char *name, uint32_t name_hash)
{
	while (sprite_cg_cache.lru_tail &&
	       (sprite_cg_cache.bytes_used > sprite_cg_cache.max_bytes - bytes ||
	        sprite_cg_cache.count >= sprite_cg_cache.max_count)) {
		sprite_cg_cache_evict_entry(sprite_cg_cache.lru_tail);
	}

	struct sprite_cg_cache_entry *e = xcalloc(1, sizeof(*e));
	e->cg = cg;
	e->bytes = bytes;
	e->cg_no = cg_no;

	if (name) {
		e->name = xstrdup(name);
		e->name_hash = name_hash;
		unsigned nb = name_hash & (SPRITE_CG_CACHE_BUCKETS - 1);
		e->name_next = sprite_cg_cache.by_name[nb];
		sprite_cg_cache.by_name[nb] = e;
	}

	if (index_by_id && sprite_cg_cache_id_cacheable(cg_no) && !sprite_cg_cache_find_by_id(cg_no)) {
		unsigned ib = sprite_cg_cache_id_bucket(cg_no);
		e->id_next = sprite_cg_cache.by_id[ib];
		sprite_cg_cache.by_id[ib] = e;
		e->indexed_by_id = true;
	}

	e->lru_prev = NULL;
	e->lru_next = sprite_cg_cache.lru_head;
	if (sprite_cg_cache.lru_head)
		sprite_cg_cache.lru_head->lru_prev = e;
	else
		sprite_cg_cache.lru_tail = e;
	sprite_cg_cache.lru_head = e;
	sprite_cg_cache.bytes_used += bytes;
	sprite_cg_cache.count++;
	return e;
}

const struct cg *sprite_cg_cache_load_by_id(int cg_no, bool *owned_out)
{
	if (owned_out)
		*owned_out = false;
	sprite_cg_cache_sync_gen();

	if (!sprite_cg_cache_id_cacheable(cg_no)) {
		struct cg *cg = asset_cg_load(cg_no);
		if (cg && owned_out)
			*owned_out = true;
		return cg;
	}

	struct sprite_cg_cache_entry *hit = sprite_cg_cache_find_by_id(cg_no);
	if (hit) {
		sprite_cg_cache_promote(hit);
		return hit->cg;
	}

	uint64_t gen_before = sprite_cg_cache.archive_gen;
	struct cg *cg = asset_cg_load(cg_no);
	if (!cg)
		return NULL;

	if (asset_cg_archive_gen() != gen_before) {
		sprite_cg_cache_sync_gen();
		if (owned_out)
			*owned_out = true;
		return cg;
	}

	size_t bytes = 0;
	if (sprite_cg_cache.max_bytes == 0 || sprite_cg_cache.max_count <= 0
			|| !sprite_cg_cache_compute_bytes(cg, &bytes)
			|| bytes > sprite_cg_cache.max_bytes
			|| sprite_cg_cache_find_by_id(cg_no)) {
		if (owned_out)
			*owned_out = true;
		return cg;
	}

	struct sprite_cg_cache_entry *e = sprite_cg_cache_insert(cg, bytes, cg_no, true, NULL, 0);
	return e->cg;
}

const struct cg *sprite_cg_cache_load_by_name(const char *name, int *id_out, bool *owned_out)
{
	if (owned_out)
		*owned_out = false;
	sprite_cg_cache_sync_gen();

	if (!name)
		return NULL;

	if (!sprite_cg_cache_name_cacheable(name)) {
		int resolved_id = 0;
		struct cg *cg = asset_cg_load_by_name(name, &resolved_id);
		if (!cg)
			return NULL;
		if (id_out)
			*id_out = resolved_id;
		if (owned_out)
			*owned_out = true;
		return cg;
	}

	uint32_t hash = sprite_cg_cache_hash_name(name);
	struct sprite_cg_cache_entry *hit = sprite_cg_cache_find_by_name(name, hash);
	if (hit) {
		sprite_cg_cache_promote(hit);
		if (id_out)
			*id_out = hit->cg_no;
		return hit->cg;
	}

	uint64_t gen_before = sprite_cg_cache.archive_gen;
	int resolved_id = 0;
	struct cg *cg = asset_cg_load_by_name(name, &resolved_id);
	if (!cg)
		return NULL;
	if (id_out)
		*id_out = resolved_id;

	if (resolved_id > 0 && !sprite_cg_cache_id_cacheable(resolved_id)) {
		if (owned_out)
			*owned_out = true;
		return cg;
	}

	if (asset_cg_archive_gen() != gen_before) {
		sprite_cg_cache_sync_gen();
		if (owned_out)
			*owned_out = true;
		return cg;
	}

	size_t bytes = 0;
	if (sprite_cg_cache.max_bytes == 0 || sprite_cg_cache.max_count <= 0
			|| !sprite_cg_cache_compute_bytes(cg, &bytes)
			|| bytes > sprite_cg_cache.max_bytes
			|| sprite_cg_cache_find_by_name(name, hash)) {
		if (owned_out)
			*owned_out = true;
		return cg;
	}

	struct sprite_cg_cache_entry *e = sprite_cg_cache_insert(
			cg, bytes, resolved_id, sprite_cg_cache_id_cacheable(resolved_id), name, hash);
	return e->cg;
}

bool sprite_cg_cache_get_metrics_by_id(int cg_no, struct cg_metrics *metrics_out)
{
	if (!metrics_out || !sprite_cg_cache_id_cacheable(cg_no))
		return false;
	sprite_cg_cache_sync_gen();
	struct sprite_cg_cache_entry *hit = sprite_cg_cache_find_by_id(cg_no);
	if (!hit)
		return false;
	sprite_cg_cache_promote(hit);
	*metrics_out = hit->cg->metrics;
	return true;
}

bool sprite_cg_cache_get_metrics_by_name(const char *name, struct cg_metrics *metrics_out)
{
	if (!metrics_out || !sprite_cg_cache_name_cacheable(name))
		return false;
	sprite_cg_cache_sync_gen();
	uint32_t hash = sprite_cg_cache_hash_name(name);
	struct sprite_cg_cache_entry *hit = sprite_cg_cache_find_by_name(name, hash);
	if (!hit)
		return false;
	sprite_cg_cache_promote(hit);
	*metrics_out = hit->cg->metrics;
	return true;
}

int sprite_set_cg_from_asset(struct sact_sprite *sp, int cg_no)
{
	bool owned = false;
	const struct cg *cg = sprite_cg_cache_load_by_id(cg_no, &owned);
	if (!cg)
		return 0;
	sprite_set_cg(sp, (struct cg *)cg);
	sp->cg_no = cg_no;
	if (owned)
		cg_free((struct cg *)cg);
	return 1;
}

int sprite_set_cg_2x_from_asset(struct sact_sprite *sp, int cg_no)
{
	bool owned = false;
	const struct cg *cg = sprite_cg_cache_load_by_id(cg_no, &owned);
	if (!cg)
		return 0;
	sprite_set_cg_2x(sp, (struct cg *)cg);
	sp->cg_no = cg_no;
	if (owned)
		cg_free((struct cg *)cg);
	return 1;
}

int sprite_set_cg_by_name(struct sact_sprite *sp, const char *name)
{
	bool owned = false;
	int cg_no = 0;
	const struct cg *cg = sprite_cg_cache_load_by_name(name, &cg_no, &owned);
	if (!cg)
		return 0;
	sp->cg_no = cg_no;
	sprite_set_cg(sp, (struct cg *)cg);
	if (owned)
		cg_free((struct cg *)cg);
	return 1;
}

int sprite_set_cg_from_file(struct sact_sprite *sp, const char *path)
{
	struct cg *cg = cg_load_file(path);
	if (!cg)
		return 0;
	sprite_set_cg(sp, cg);
	cg_free(cg);
	return 1;
}

int sprite_save_cg(struct sact_sprite *sp, const char *path)
{
	return gfx_save_texture(sprite_get_texture(sp), path, ALCG_QNT);
}

/*
 * Attach pixel data to a sprite. The texture is initialized lazily.
 */
void sprite_init_color(struct sact_sprite *sp, int w, int h, int r, int g, int b, int a)
{
	sp->color = (SDL_Color) { .r = r, .g = g, .b = b, .a = (a >= 0 ? a : 255) };
	sp->rect.w = w;
	sp->rect.h = h;
	gfx_delete_texture(&sp->texture);

	sp->sp.has_pixel = true;
	sp->sp.has_alpha = a >= 0;
	sp->sp.render = sprite_render;
	sp->sp.to_json = _sprite_to_json;
	sprite_dirty(sp);
}

void sprite_init_copy(struct sact_sprite *dst, struct sact_sprite *src)
{
	if (!dst || !src || dst == src)
		return;
	struct texture *src_tex = sprite_get_texture(src);
	SDL_Color c = { 0, 0, 0, src->sp.has_alpha ? 0 : 255 };
	sprite_bind_plugin(dst, NULL);
	gfx_delete_texture(&dst->texture);
	if (src->rect.w > 0 && src->rect.h > 0) {
		if (src->sp.has_alpha)
			gfx_init_texture_rgba(&dst->texture, src->rect.w, src->rect.h, c);
		else
			gfx_init_texture_rgb(&dst->texture, src->rect.w, src->rect.h, c);
		if (src_tex && src_tex->handle) {
			gfx_copy(&dst->texture, 0, 0, src_tex, 0, 0, src->rect.w, src->rect.h);
			if (src->sp.has_alpha)
				gfx_copy_amap(&dst->texture, 0, 0, src_tex, 0, 0, src->rect.w, src->rect.h);
		}
	}
	dst->color = src->color;
	dst->blend_rate = src->blend_rate;
	dst->multiply_color = src->multiply_color;
	dst->add_color = src->add_color;
	dst->draw_method = src->draw_method;
	dst->rect.w = src->rect.w;
	dst->rect.h = src->rect.h;
	dst->surface_area = src->surface_area;
	dst->cg_no = src->cg_no;
	dst->sp.has_pixel = src->sp.has_pixel;
	dst->sp.has_alpha = src->sp.has_alpha;
	dst->sp.render = sprite_render;
	dst->sp.to_json = _sprite_to_json;
	sprite_text_copy(dst, src);
}

void sprite_init_custom(struct sact_sprite *sp)
{
	sp->sp.render = sprite_render;
	sp->sp.to_json = _sprite_to_json;
}

void sprite_set_pos(struct sact_sprite *sp, int x, int y)
{
	sp->rect.x = x;
	sp->rect.y = y;
	sprite_dirty(sp);
}

void sprite_set_x(struct sact_sprite *sp, int x)
{
	sp->rect.x = x;
	sprite_dirty(sp);
}

void sprite_set_y(struct sact_sprite *sp, int y)
{
	sp->rect.y = y;
	sprite_dirty(sp);
}

void sprite_set_blend_rate(struct sact_sprite *sp, int rate)
{
	sp->blend_rate = max(0, min(255, rate));
	sprite_dirty(sp);
}

void sprite_set_multiply_color(struct sact_sprite *sp, int r, int g, int b)
{
	sp->multiply_color.r = max(0, min(255, r));
	sp->multiply_color.g = max(0, min(255, g));
	sp->multiply_color.b = max(0, min(255, b));
}

void sprite_set_add_color(struct sact_sprite *sp, int r, int g, int b)
{
	sp->add_color.r = max(0, min(255, r));
	sp->add_color.g = max(0, min(255, g));
	sp->add_color.b = max(0, min(255, b));
}

void sprite_set_surface_area(struct sact_sprite *sp, int x, int y, int w, int h)
{
	sp->surface_area = (Rectangle) { x, y, w, h };
}

int sprite_set_draw_method(struct sact_sprite *sp, enum draw_method method)
{
	sp->draw_method = method;
	sprite_dirty(sp);
	return 1;
}

enum draw_method sprite_get_draw_method(struct sact_sprite *sp)
{
	return sp->draw_method;
}

enum sprite_text_op_type {
	SPRITE_TEXT_OP_HOME,
	SPRITE_TEXT_OP_SET_POS,
	SPRITE_TEXT_OP_NEW_LINE,
	SPRITE_TEXT_OP_DRAW,
};

struct sprite_text_op {
	enum sprite_text_op_type type;
	int x;
	int y;
	int size;
	int space;
	struct string *text;
	struct text_style ts;
};

#define SPRITE_TEXT_MAX_OPS 512

static void sprite_text_ops_free(struct sact_sprite *sp)
{
	if (!sp)
		return;
	for (int i = 0; i < sp->text.nr_ops; i++) {
		if (sp->text.ops[i].text)
			free_string(sp->text.ops[i].text);
	}
	free(sp->text.ops);
	sp->text.ops = NULL;
	sp->text.nr_ops = 0;
	sp->text.cap_ops = 0;
	sp->text.applied_pct = 0;
	sp->text.active_fit_pct = 0;
	sp->text.cur_orig_line_h = 0;
	sp->text.cur_eff_line_h = 0;
	sp->text.has_multiple_blocks = false;
}

static bool sprite_text_style_equal(const struct text_style *a, const struct text_style *b)
{
	return a->face == b->face
		&& fabsf(a->size - b->size) < 0.01f
		&& fabsf(a->bold_width - b->bold_width) < 0.01f
		&& a->weight == b->weight
		&& fabsf(a->edge_left - b->edge_left) < 0.01f
		&& fabsf(a->edge_up - b->edge_up) < 0.01f
		&& fabsf(a->edge_right - b->edge_right) < 0.01f
		&& fabsf(a->edge_down - b->edge_down) < 0.01f
		&& a->color.r == b->color.r && a->color.g == b->color.g
		&& a->color.b == b->color.b && a->color.a == b->color.a
		&& a->edge_color.r == b->edge_color.r && a->edge_color.g == b->edge_color.g
		&& a->edge_color.b == b->edge_color.b && a->edge_color.a == b->edge_color.a
		&& fabsf(a->scale_x - b->scale_x) < 0.001f
		&& fabsf(a->space_scale_x - b->space_scale_x) < 0.001f
		&& fabsf(a->font_spacing - b->font_spacing) < 0.01f;
}

static bool sprite_text_has_draw_op(const struct sact_sprite *sp)
{
	for (int i = 0; i < sp->text.nr_ops; i++) {
		if (sp->text.ops[i].type == SPRITE_TEXT_OP_DRAW)
			return true;
	}
	return false;
}

static void sprite_text_ops_push(struct sact_sprite *sp, const struct sprite_text_op *op)
{
	if (!sp)
		return;
	// Coalesce consecutive DRAW ops with identical style to keep typewriter runs tiny.
	if (op->type == SPRITE_TEXT_OP_DRAW && sp->text.nr_ops > 0) {
		struct sprite_text_op *prev = &sp->text.ops[sp->text.nr_ops - 1];
		if (prev->type == SPRITE_TEXT_OP_DRAW && prev->text && op->text
				&& prev->space == op->space
				&& sprite_text_style_equal(&prev->ts, &op->ts)) {
			string_append(&prev->text, op->text);
			return;
		}
	}
	// Collapse redundant consecutive SET_POS ops before any DRAW.
	if (op->type == SPRITE_TEXT_OP_SET_POS && sp->text.nr_ops > 0) {
		struct sprite_text_op *prev = &sp->text.ops[sp->text.nr_ops - 1];
		if (prev->type == SPRITE_TEXT_OP_SET_POS) {
			prev->x = op->x;
			prev->y = op->y;
			return;
		}
	}
	if (sp->text.nr_ops >= SPRITE_TEXT_MAX_OPS)
		return;
	if (sp->text.nr_ops >= sp->text.cap_ops) {
		int new_cap = sp->text.cap_ops ? sp->text.cap_ops * 2 : 16;
		if (new_cap > SPRITE_TEXT_MAX_OPS)
			new_cap = SPRITE_TEXT_MAX_OPS;
		sp->text.ops = xrealloc_array(sp->text.ops, sp->text.cap_ops, new_cap, sizeof(struct sprite_text_op));
		sp->text.cap_ops = new_cap;
	}
	struct sprite_text_op dst = *op;
	if (op->text)
		dst.text = string_dup(op->text);
	sp->text.ops[sp->text.nr_ops++] = dst;
}

static int sprite_text_decode_codepoint(const char *ch)
{
	if (!ch || !*ch)
		return 0;
	if ((unsigned char)ch[0] < 0x80)
		return (unsigned char)ch[0];
	int code = 0;
	if (mai_sjis_char2unicode(ch, &code) && code > 0)
		return code;
	return 0;
}

static void sprite_text_run_block(struct sact_sprite *sp, int start, int end,
		int bx, int by, int avail_w, int avail_h, int pct, float extra_scale_x,
		bool allow_wrap, bool render,
		int *out_max_w, int *out_h, Point *out_pos, int *out_orig_lh, int *out_eff_lh)
{
	int cur_x = bx;
	int cur_y = by;
	int line_home_x = bx;
	int cur_orig_lh = 0;
	int cur_eff_lh = 0;
	int max_right = bx;
	int max_bottom = by;
	int last_line_space = sp->text.line_space;

	for (int i = start; i < end; i++) {
		const struct sprite_text_op *op = &sp->text.ops[i];
		if (op->type == SPRITE_TEXT_OP_HOME) {
			cur_x = op->x;
			cur_y = op->y;
			line_home_x = op->x;
			cur_orig_lh = op->size;
			cur_eff_lh = op->size > 0
				? (int)ceilf(gfx_scale_modifier_font_size_pct((float)op->size, pct)) : 0;
		} else if (op->type == SPRITE_TEXT_OP_SET_POS) {
			if (cur_y != op->y) {
				cur_orig_lh = 0;
				cur_eff_lh = 0;
			}
			cur_x = op->x;
			cur_y = op->y;
			line_home_x = op->x;
		} else if (op->type == SPRITE_TEXT_OP_NEW_LINE) {
			last_line_space = op->space;
			int raw_step = op->size > 0 ? op->size : cur_orig_lh;
			int scaled_step = raw_step > 0
				? (int)ceilf(gfx_scale_modifier_font_size_pct((float)raw_step, pct)) : 0;
			int step = ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) || op->size <= 0) ? max(scaled_step, cur_eff_lh) : scaled_step;
			cur_x = op->x;
			line_home_x = op->x;
			cur_y += step + op->space;
			cur_orig_lh = 0;
			cur_eff_lh = 0;
		} else if (op->type == SPRITE_TEXT_OP_DRAW && op->text && op->text->size > 0) {
			struct text_style eff_ts = gfx_effective_text_style_pct(&op->ts, pct);
			eff_ts.font_spacing = (float)op->space;
			if (extra_scale_x < 0.999f)
				eff_ts.scale_x *= extra_scale_x;
			eff_ts.font_size = NULL;
			struct text_style orig_ts = op->ts;
			orig_ts.font_spacing = (float)op->space;
			orig_ts.font_size = NULL;

			int orig_h = max(1, (int)ceilf(text_style_height(&orig_ts)));
			int eff_h = max(1, (int)ceilf(text_style_height(&eff_ts)));
			int right_limit = avail_w > 0 ? bx + avail_w : 0;
			bool can_wrap_here = allow_wrap && (gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && right_limit > line_home_x + eff_h
				&& avail_h >= eff_h * 2;

			if (!can_wrap_here) {
				int adv;
				if (render) {
					adv = gfx_render_text(&sp->text.texture, (float)cur_x, cur_y,
							op->text->text, &eff_ts, false);
				} else {
					adv = lroundf(gfx_size_text(&eff_ts, op->text->text));
				}
				cur_x += adv;
				if (cur_orig_lh < orig_h)
					cur_orig_lh = orig_h;
				if (cur_eff_lh < eff_h)
					cur_eff_lh = eff_h;
				if (cur_x > max_right)
					max_right = cur_x;
				if (cur_y + cur_eff_lh > max_bottom)
					max_bottom = cur_y + cur_eff_lh;
			} else {
				const char *p = op->text->text;
				while (*p) {
					const char *seg_start = p;
					int seg_x = cur_x;
					while (*p) {
						char ch[3] = { 0, 0, 0 };
						const char *next = sjis_skip_char(p);
						size_t clen = (size_t)(next - p);
						if (clen > 2)
							clen = 2;
						memcpy(ch, p, clen);
						int ch_w = lroundf(gfx_size_char(&eff_ts, ch) + eff_ts.font_spacing);
						int code = sprite_text_decode_codepoint(ch);
						if (seg_x > line_home_x && seg_x + ch_w > right_limit
								&& !gfx_is_closing_punct(code)) {
							break;
						}
						seg_x += ch_w;
						p = next;
					}
					if (p == seg_start) {
						// Always make progress by at least one character.
						p = sjis_skip_char(p);
					}
					size_t seg_len = (size_t)(p - seg_start);
					if (seg_len > 0) {
						char stack_buf[256];
						char *seg = seg_len < sizeof(stack_buf)
							? stack_buf : xmalloc(seg_len + 1);
						memcpy(seg, seg_start, seg_len);
						seg[seg_len] = '\0';
						int adv;
						if (render) {
							adv = gfx_render_text(&sp->text.texture, (float)cur_x, cur_y,
									seg, &eff_ts, false);
						} else {
							adv = lroundf(gfx_size_text(&eff_ts, seg));
						}
						if (seg != stack_buf)
							free(seg);
						cur_x += adv;
						if (cur_orig_lh < orig_h)
							cur_orig_lh = orig_h;
						if (cur_eff_lh < eff_h)
							cur_eff_lh = eff_h;
						if (cur_x > max_right)
							max_right = cur_x;
						if (cur_y + cur_eff_lh > max_bottom)
							max_bottom = cur_y + cur_eff_lh;
					}
					if (*p) {
						int step = max(cur_eff_lh, eff_h);
						cur_x = line_home_x;
						cur_y += step + max(0, last_line_space);
						cur_orig_lh = 0;
						cur_eff_lh = 0;
					}
				}
			}
		}
	}

	if (out_max_w)
		*out_max_w = max(0, max_right - bx);
	if (out_h)
		*out_h = max(0, max_bottom - by);
	if (out_pos)
		*out_pos = POINT(cur_x, cur_y);
	if (out_orig_lh)
		*out_orig_lh = cur_orig_lh;
	if (out_eff_lh)
		*out_eff_lh = cur_eff_lh;
}

struct sprite_text_block {
	int start;
	int end;
	int bx;
	int by;
	int orig_w;
	int orig_h;
	int avail_w;
	int avail_h;
	int fit_pct;
	float extra_scale_x;
	bool allow_wrap;
};

static void sprite_text_replay(struct sact_sprite *sp)
{
	if (!sp || sp->rect.w <= 0 || sp->rect.h <= 0 || sp->text.nr_ops <= 0)
		return;

	int pct = gfx_get_modifier_font_scale();

	// Reinitialize clean transparent text texture.
	gfx_delete_texture(&sp->text.texture);
	gfx_init_texture_rgba(&sp->text.texture, sp->rect.w, sp->rect.h, COLOR(0, 0, 0, 0));

	// Partition ops into SET_POS-delimited blocks.
	struct sprite_text_block blocks[64];
	int nr_blocks = 0;
	int cur_start = 0;
	int cur_bx = sp->text.home.x;
	int cur_by = sp->text.home.y;
	bool seen_draw_in_block = false;

	for (int i = 0; i < sp->text.nr_ops; i++) {
		const struct sprite_text_op *op = &sp->text.ops[i];
		if (op->type == SPRITE_TEXT_OP_SET_POS && seen_draw_in_block && nr_blocks < 63) {
			blocks[nr_blocks++] = (struct sprite_text_block){
				.start = cur_start, .end = i, .bx = cur_bx, .by = cur_by
			};
			cur_start = i;
			cur_bx = op->x;
			cur_by = op->y;
			seen_draw_in_block = false;
		} else if (!seen_draw_in_block && (op->type == SPRITE_TEXT_OP_SET_POS || op->type == SPRITE_TEXT_OP_HOME)) {
			cur_bx = op->x;
			cur_by = op->y;
		} else if (op->type == SPRITE_TEXT_OP_DRAW) {
			seen_draw_in_block = true;
		}
	}
	if (cur_start < sp->text.nr_ops && nr_blocks < 64) {
		blocks[nr_blocks++] = (struct sprite_text_block){
			.start = cur_start, .end = sp->text.nr_ops, .bx = cur_bx, .by = cur_by
		};
	}

	// Measure canonical 100% bounds for sibling collision checks.
	for (int b = 0; b < nr_blocks; b++) {
		sprite_text_run_block(sp, blocks[b].start, blocks[b].end,
				blocks[b].bx, blocks[b].by, 0, 0, 100, 1.0f, false, false,
				&blocks[b].orig_w, &blocks[b].orig_h, NULL, NULL, NULL);
		blocks[b].avail_w = sp->rect.w > blocks[b].bx ? sp->rect.w - blocks[b].bx : sp->rect.w;
		blocks[b].avail_h = sp->rect.h > blocks[b].by ? sp->rect.h - blocks[b].by : sp->rect.h;
		blocks[b].fit_pct = pct;
		blocks[b].extra_scale_x = 1.0f;
		blocks[b].allow_wrap = (nr_blocks == 1);
	}

	// Sibling SET_POS block collision guards (horizontal & vertical neighbors that did not overlap at 100%).
	if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && nr_blocks > 1) {
		for (int b = 0; b < nr_blocks; b++) {
			for (int o = 0; o < nr_blocks; o++) {
				if (o == b)
					continue;
				if (blocks[o].orig_w <= 0 || blocks[o].orig_h <= 0
						|| blocks[b].orig_w <= 0 || blocks[b].orig_h <= 0)
					continue;
				// Right neighbor on overlapping Y span
				if (blocks[o].bx >= blocks[b].bx + blocks[b].orig_w
						&& blocks[o].by < blocks[b].by + blocks[b].orig_h
						&& blocks[b].by < blocks[o].by + blocks[o].orig_h) {
					int max_w = max(blocks[b].orig_w, blocks[o].bx - blocks[b].bx - 2);
					if (max_w < blocks[b].avail_w)
						blocks[b].avail_w = max_w;
				}
				// Lower neighbor on overlapping X span
				if (blocks[o].by >= blocks[b].by + blocks[b].orig_h
						&& blocks[o].bx < blocks[b].bx + blocks[b].orig_w
						&& blocks[b].bx < blocks[o].bx + blocks[o].orig_w) {
					int max_h = max(blocks[b].orig_h, blocks[o].by - blocks[b].by - 1);
					if (max_h < blocks[b].avail_h)
						blocks[b].avail_h = max_h;
				}
			}
		}
	}

	// Find largest fitting scale per block when scaling > 100%.
	Point final_pos = sp->text.pos;
	int final_orig_lh = 0;
	int final_eff_lh = 0;
	int last_fit_pct = pct;

	for (int b = 0; b < nr_blocks; b++) {
		int fit_pct = pct;
		float extra_sx = 1.0f;
		if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && blocks[b].orig_w > 0 && blocks[b].orig_h > 0) {
			int meas_w = 0, meas_h = 0;
			int lo_bound = pct < 100 ? pct : 100;
			int lo = lo_bound, hi = pct, best = lo_bound;
			// Quick check at full pct first
			sprite_text_run_block(sp, blocks[b].start, blocks[b].end,
					blocks[b].bx, blocks[b].by, blocks[b].avail_w, blocks[b].avail_h,
					pct, 1.0f, blocks[b].allow_wrap, false,
					&meas_w, &meas_h, NULL, NULL, NULL);
			bool fits_full = (blocks[b].avail_h <= 0 || meas_h <= blocks[b].avail_h)
				&& (blocks[b].avail_w <= 0 || meas_w <= blocks[b].avail_w);
			if (fits_full) {
				fit_pct = pct;
			} else {
				// Binary search largest fit_pct in [100, pct]
				while (lo <= hi) {
					int mid = (lo + hi) / 2;
					sprite_text_run_block(sp, blocks[b].start, blocks[b].end,
							blocks[b].bx, blocks[b].by, blocks[b].avail_w, blocks[b].avail_h,
							mid, 1.0f, blocks[b].allow_wrap, false,
							&meas_w, &meas_h, NULL, NULL, NULL);
					bool ok = (blocks[b].avail_h <= 0 || meas_h <= blocks[b].avail_h)
						&& (blocks[b].avail_w <= 0 || meas_w <= blocks[b].avail_w);
					if (ok) {
						best = mid;
						lo = mid + 1;
					} else {
						hi = mid - 1;
					}
				}
				fit_pct = best;
				// If a tight single-line label fits vertically at a slightly higher scale
				// with gentle horizontal squeeze (>= 0.78), prefer readability without clipping.
				if (fit_pct < pct && !blocks[b].allow_wrap && blocks[b].avail_w > 0) {
					int try_pct = min(pct, fit_pct + 15);
					sprite_text_run_block(sp, blocks[b].start, blocks[b].end,
							blocks[b].bx, blocks[b].by, blocks[b].avail_w, blocks[b].avail_h,
							try_pct, 1.0f, false, false,
							&meas_w, &meas_h, NULL, NULL, NULL);
					if ((blocks[b].avail_h <= 0 || meas_h <= blocks[b].avail_h)
							&& meas_w > blocks[b].avail_w) {
						float sx = (float)blocks[b].avail_w / (float)meas_w;
						if (sx >= 0.78f) {
							fit_pct = try_pct;
							extra_sx = sx;
						}
					}
				}
			}
		}
		blocks[b].fit_pct = fit_pct;
		blocks[b].extra_scale_x = extra_sx;
		sprite_text_run_block(sp, blocks[b].start, blocks[b].end,
				blocks[b].bx, blocks[b].by, blocks[b].avail_w, blocks[b].avail_h,
				fit_pct, extra_sx, blocks[b].allow_wrap, true,
				NULL, NULL, &final_pos, &final_orig_lh, &final_eff_lh);
		last_fit_pct = fit_pct;
	}

	sp->text.pos = final_pos;
	sp->text.cur_orig_line_h = final_orig_lh;
	sp->text.cur_eff_line_h = final_eff_lh;
	sp->text.current_line_height = final_eff_lh;
	sp->text.applied_pct = pct;
	sp->text.active_fit_pct = last_fit_pct;
	sprite_dirty(sp);
}

void sprite_text_refresh_font_scale(struct sact_sprite *sp)
{
	if (!sp || sp->text.nr_ops <= 0 || sp->rect.w <= 0 || sp->rect.h <= 0)
		return;
	sprite_text_replay(sp);
}

void sprite_set_text_home(struct sact_sprite *sp, int x, int y)
{
	sp->text.home = (Point) { .x = x, .y = y };
	sprite_dirty(sp);
}

void sprite_set_text_line_space(struct sact_sprite *sp, int px)
{
	sp->text.line_space = px;
	sprite_dirty(sp);
}

void sprite_set_text_char_space(struct sact_sprite *sp, int px)
{
	sp->text.char_space = px;
	sprite_dirty(sp);
}

void sprite_set_text_pos(struct sact_sprite *sp, int x, int y)
{
	if (sp->text.pos.y != y) {
		sp->text.current_line_height = 0;
		sp->text.cur_orig_line_h = 0;
		sp->text.cur_eff_line_h = 0;
	}
	sp->text.pos = (Point) { .x = x, .y = y };
	if (sprite_text_has_draw_op(sp))
		sp->text.has_multiple_blocks = true;
	struct sprite_text_op op = {
		.type = SPRITE_TEXT_OP_SET_POS,
		.x = x,
		.y = y,
	};
	sprite_text_ops_push(sp, &op);
	sprite_dirty(sp);
}

void sprite_text_draw(struct sact_sprite *sp, struct string *text, struct text_style *ts)
{
	if (!sp || !text || !ts)
		return;
	if (!sp->text.texture.handle) {
		gfx_init_texture_rgba(&sp->text.texture, sp->rect.w, sp->rect.h, COLOR(0, 0, 0, 0));
	}

	ts->font_spacing = sp->text.char_space;
	struct text_style canon_ts = *ts;
	canon_ts.font_size = NULL;

	struct sprite_text_op op = {
		.type = SPRITE_TEXT_OP_DRAW,
		.space = sp->text.char_space,
		.text = text,
		.ts = canon_ts,
	};
	sprite_text_ops_push(sp, &op);

	int pct = gfx_get_modifier_font_scale();
	bool ls_guard = gfx_overflow_guard_enabled() && gfx_get_letter_spacing_pct() > 100;
	if (pct == 100 && !ls_guard && (!sp->text.applied_pct || sp->text.applied_pct == 100)) {
		sp->text.pos.x += gfx_render_text(&sp->text.texture, sp->text.pos.x, sp->text.pos.y, text->text, ts, false);
		int orig_h = max(1, (int)ceilf(text_style_height(ts)));
		if (sp->text.current_line_height < (int)ts->size)
			sp->text.current_line_height = (int)ts->size;
		if (sp->text.cur_orig_line_h < orig_h)
			sp->text.cur_orig_line_h = orig_h;
		if (sp->text.cur_eff_line_h < orig_h)
			sp->text.cur_eff_line_h = orig_h;
		sp->text.applied_pct = 100;
		sp->text.active_fit_pct = 100;
		sprite_dirty(sp);
		return;
	}

	// Incremental O(1) fast path for single-block typewriter drawing when no wrap/overflow occurs.
	int cur_fit = sp->text.active_fit_pct > 0 ? sp->text.active_fit_pct : pct;
	bool need_replay = (sp->text.applied_pct != pct) || sp->text.has_multiple_blocks;
	if (!need_replay) {
		struct text_style eff_ts = gfx_effective_text_style_pct(&canon_ts, cur_fit);
		int eff_h = max(1, (int)ceilf(text_style_height(&eff_ts)));
		int chunk_w = lroundf(gfx_size_text(&eff_ts, text->text));
		if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && ((sp->rect.w > 0 && sp->text.pos.x + chunk_w > sp->rect.w)
				|| (sp->rect.h > 0 && sp->text.pos.y + eff_h > sp->rect.h))) {
			need_replay = true;
		} else {
			int orig_h = max(1, (int)ceilf(text_style_height(&canon_ts)));
			sp->text.pos.x += gfx_render_text(&sp->text.texture, sp->text.pos.x, sp->text.pos.y,
					text->text, &eff_ts, false);
			if (sp->text.cur_orig_line_h < orig_h)
				sp->text.cur_orig_line_h = orig_h;
			if (sp->text.cur_eff_line_h < eff_h)
				sp->text.cur_eff_line_h = eff_h;
			if (sp->text.current_line_height < eff_h)
				sp->text.current_line_height = eff_h;
			sp->text.applied_pct = pct;
			sp->text.active_fit_pct = cur_fit;
			sprite_dirty(sp);
			return;
		}
	}

	sprite_text_replay(sp);
}

void sprite_text_clear(struct sact_sprite *sp)
{
	gfx_delete_texture(&sp->text.texture);
	sprite_text_ops_free(sp);
	sprite_dirty(sp);
}

void sprite_text_home(struct sact_sprite *sp, int size)
{
	sp->text.pos = sp->text.home;
	int pct = gfx_get_modifier_font_scale();
	int eff_size = size > 0 ? (int)ceilf(gfx_scale_modifier_font_size_pct((float)size, pct)) : 0;
	sp->text.cur_orig_line_h = size;
	sp->text.cur_eff_line_h = eff_size;
	sp->text.current_line_height = pct == 100 ? size : eff_size;
	if (!sprite_text_has_draw_op(sp))
		sprite_text_ops_free(sp);
	struct sprite_text_op op = {
		.type = SPRITE_TEXT_OP_HOME,
		.x = sp->text.home.x,
		.y = sp->text.home.y,
		.size = size,
	};
	sprite_text_ops_push(sp, &op);
	sprite_dirty(sp);
}

void sprite_text_new_line(struct sact_sprite *sp, int size)
{
	int pct = gfx_get_modifier_font_scale();
	struct sprite_text_op op = {
		.type = SPRITE_TEXT_OP_NEW_LINE,
		.x = sp->text.home.x,
		.y = sp->text.home.y,
		.size = size,
		.space = sp->text.line_space,
	};
	sprite_text_ops_push(sp, &op);

	if (pct == 100) {
		if (!size)
			size = sp->text.current_line_height;
		sp->text.pos = POINT(sp->text.home.x, sp->text.pos.y + size + sp->text.line_space);
		sp->text.current_line_height = 0;
		sp->text.cur_orig_line_h = 0;
		sp->text.cur_eff_line_h = 0;
		sprite_dirty(sp);
		return;
	}

	int eff_pct = sp->text.active_fit_pct > 0 ? sp->text.active_fit_pct : pct;
	int raw_step = size > 0 ? size : sp->text.cur_orig_line_h;
	int scaled_step = raw_step > 0
		? (int)ceilf(gfx_scale_modifier_font_size_pct((float)raw_step, eff_pct)) : 0;
	int step = max(scaled_step, sp->text.cur_eff_line_h);
	sp->text.pos = POINT(sp->text.home.x, sp->text.pos.y + step + sp->text.line_space);
	sp->text.current_line_height = 0;
	sp->text.cur_orig_line_h = 0;
	sp->text.cur_eff_line_h = 0;
	sprite_dirty(sp);
}

void sprite_text_copy(struct sact_sprite *dsp, struct sact_sprite *ssp)
{
	sprite_text_clear(dsp);
	if (ssp->text.texture.handle) {
		SDL_Color c = { 0, 0, 0, 0 };
		gfx_init_texture_rgba(&dsp->text.texture, dsp->rect.w, dsp->rect.h, c);
		gfx_copy(&dsp->text.texture, 0, 0, &ssp->text.texture, 0, 0, ssp->text.texture.w, ssp->text.texture.h);
		gfx_copy_amap(&dsp->text.texture, 0, 0, &ssp->text.texture, 0, 0, ssp->text.texture.w, ssp->text.texture.h);
	}
	dsp->text.home = ssp->text.home;
	dsp->text.pos = ssp->text.pos;
	dsp->text.char_space = ssp->text.char_space;
	dsp->text.line_space = ssp->text.line_space;
	dsp->text.current_line_height = ssp->text.current_line_height;
	dsp->text.applied_pct = ssp->text.applied_pct;
	dsp->text.active_fit_pct = ssp->text.active_fit_pct;
	dsp->text.cur_orig_line_h = ssp->text.cur_orig_line_h;
	dsp->text.cur_eff_line_h = ssp->text.cur_eff_line_h;
	dsp->text.has_multiple_blocks = ssp->text.has_multiple_blocks;
	for (int i = 0; i < ssp->text.nr_ops; i++) {
		sprite_text_ops_push(dsp, &ssp->text.ops[i]);
	}
	sprite_dirty(dsp);
}

bool sprite_is_point_in_rect(struct sact_sprite *sp, int x, int y)
{
	Point p = POINT(x, y);
	return !!SDL_PointInRect(&p, &sp->rect);
}

bool sprite_is_point_in(struct sact_sprite *sp, int x, int y)
{
	if (!sprite_is_point_in_rect(sp, x, y))
		return false;

	struct texture *t = sprite_get_texture(sp);
	if (!t || !t->handle)
		return false;

	int lx = x - sp->rect.x;
	int ly = y - sp->rect.y;
	if (lx < 0 || ly < 0 || lx >= t->w || ly >= t->h)
		return false;

	if (!sp->plugin) {
		int alpha_hit = gfx_texture_test_alpha(t, lx, ly);
		if (alpha_hit >= 0)
			return alpha_hit != 0;
	}

	if (sp->hit_cache.valid &&
	    sp->hit_cache.handle == t->handle &&
	    sp->hit_cache.ctx_gen == t->ctx_gen &&
	    sp->hit_cache.x == lx &&
	    sp->hit_cache.y == ly) {
		return !!sp->hit_cache.alpha;
	}

	// check alpha
	SDL_Color c = gfx_get_pixel(t, lx, ly);
	sp->hit_cache.handle = t->handle;
	sp->hit_cache.ctx_gen = t->ctx_gen;
	sp->hit_cache.x = lx;
	sp->hit_cache.y = ly;
	sp->hit_cache.alpha = c.a;
	sp->hit_cache.valid = true;
	return !!c.a;
}

int sprite_get_amap_value(struct sact_sprite *sp, int x, int y)
{
	struct texture *t = sprite_get_texture(sp);
	if (!t->handle || x < 0 || y < 0 || x >= t->w || y >= t->h)
		return 0;
	// A hit mask proves a zero exactly. A nonzero bit can still be any
	// partial alpha, and plugin textures can change outside the tracker.
	if (!sp->plugin && gfx_texture_test_alpha(t, x, y) == 0)
		return 0;
	return gfx_get_pixel(t, x, y).a;
}

void sprite_get_pixel_value(struct sact_sprite *sp, int x, int y, int *r, int *g, int *b)
{
	SDL_Color c = gfx_get_pixel(sprite_get_texture(sp), x, y);
	*r = c.r;
	*g = c.g;
	*b = c.b;
}

void sprite_bind_plugin(struct sact_sprite *sp, struct draw_plugin *plugin)
{
	if (sp->plugin == plugin)
		return;
	struct draw_plugin *old = sp->plugin;
	if (!old && plugin)
		LIST_INSERT_HEAD(&sprites_with_plugins, sp, entry);
	else if (old && !plugin)
		LIST_REMOVE(sp, entry);
	sp->plugin = plugin;
	sp->hit_cache.valid = false;
	if (sp->texture.handle)
		gfx_invalidate_texture_alpha(&sp->texture);
	if (old) {
		if (old->free)
			old->free(old);
		else if (old->name && !strcmp(old->name, "ReignEngine"))
			RE_plugin_detach_sprite(old);
	}
}

void sprite_call_plugins(void)
{
	struct sact_sprite *sp, *next;
	for (sp = LIST_FIRST(&sprites_with_plugins); sp; sp = next) {
		next = LIST_NEXT(sp, entry);
		if (sp->plugin && sp->plugin->update) {
			sp->plugin->update(sp);
			if (sp->texture.handle)
				gfx_invalidate_texture_alpha(&sp->texture);
		}
	}
}
