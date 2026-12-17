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

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "system4.h"
#include "system4/buffer.h"
#include "system4/cg.h"

#include "asset_manager.h"
#include "cJSON.h"
#include "gfx/gfx.h"
#include "json.h"
#include "queue.h"
#include "scene.h"
#include "sprite.h"
#include "parts/parts_internal.h"
#include "xsystem4.h"

static int id_counter = 0;

bool scene_is_dirty = true;

static TAILQ_HEAD(listhead, sprite) sprite_list = TAILQ_HEAD_INITIALIZER(sprite_list);
static bool sprite_list_dirty = false;

static inline bool sprite_z_le(const struct sprite *a, const struct sprite *b)
{
	return a->z < b->z || (a->z == b->z && a->z2 <= b->z2);
}

static void scene_ensure_sorted(void)
{
	if (!sprite_list_dirty)
		return;
	sprite_list_dirty = false;

	struct sprite *head = sprite_list.tqh_first;
	if (!head || !head->entry.tqe_next)
		return;

	int insize = 1;
	for (;;) {
		struct sprite *p = head;
		struct sprite *tail = NULL;
		head = NULL;
		int nmerges = 0;

		while (p) {
			nmerges++;
			struct sprite *q = p;
			int psize = 0;
			for (int i = 0; i < insize && q; i++) {
				psize++;
				q = q->entry.tqe_next;
			}
			int qsize = insize;

			while (psize > 0 || (qsize > 0 && q)) {
				struct sprite *e;
				if (psize == 0) {
					e = q;
					q = q->entry.tqe_next;
					qsize--;
				} else if (qsize == 0 || !q) {
					e = p;
					p = p->entry.tqe_next;
					psize--;
				} else if (sprite_z_le(p, q)) {
					e = p;
					p = p->entry.tqe_next;
					psize--;
				} else {
					e = q;
					q = q->entry.tqe_next;
					qsize--;
				}
				if (tail)
					tail->entry.tqe_next = e;
				else
					head = e;
				tail = e;
			}
			p = q;
		}
		tail->entry.tqe_next = NULL;
		if (nmerges <= 1)
			break;
		insize *= 2;
	}

	sprite_list.tqh_first = head;
	struct sprite **prev = &sprite_list.tqh_first;
	for (struct sprite *cur = head; cur; cur = cur->entry.tqe_next) {
		cur->entry.tqe_prev = prev;
		prev = &cur->entry.tqe_next;
	}
	sprite_list.tqh_last = prev;
}

static Texture wp = {0};
static bool scene_reset_registered = false;

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
void scene_end_session(void)
{
	while (!TAILQ_EMPTY(&sprite_list))
		scene_unregister_sprite(TAILQ_FIRST(&sprite_list));
	sprite_list_dirty = false;
	gfx_delete_texture(&wp);
	scene_reset_registered = false;
	id_counter = 0;
	scene_dirty();
}
#endif

static void scene_on_gl_reset(void *user)
{
	(void)user;
	gfx_remap_texture(&wp);
	scene_dirty();
}

void scene_register_sprite(struct sprite *sp)
{
	if (!sp || sp->in_scene)
		return;

	if (!sp->id)
		sp->id = ++id_counter;

	struct sprite *tail = TAILQ_LAST(&sprite_list, listhead);
	TAILQ_INSERT_TAIL(&sprite_list, sp, entry);
	sp->in_scene = true;
	if (tail && !sprite_list_dirty && !sprite_z_le(tail, sp))
		sprite_list_dirty = true;
	scene_dirty();
}

void scene_unregister_sprite(struct sprite *sp)
{
	if (!sp || !sp->in_scene)
		return;
	TAILQ_REMOVE(&sprite_list, sp, entry);
	sp->in_scene = false;
	scene_dirty();
}

void scene_render(void)
{
	scene_ensure_sorted();

	struct sprite *start_sp = NULL;
	struct sprite *sp;
	TAILQ_FOREACH_REVERSE(sp, &sprite_list, listhead, entry) {
		if (sp->render == parts_sprite_render && parts_sprite_is_fullscreen_opaque(sp)) {
			start_sp = sp;
			break;
		}
	}

	if (!start_sp) {
		gfx_clear();
		gfx_remap_texture(&wp);
		if (wp.handle) {
			Rectangle r = RECT(0, 0, wp.w, wp.h);
			gfx_render_texture(&wp, &r);
		}
		start_sp = TAILQ_FIRST(&sprite_list);
	}

	bool in_parts_pass = false;
	struct sprite *next;
	for (sp = start_sp; sp; sp = next) {
		next = TAILQ_NEXT(sp, entry);
		if (sp->render) {
			bool is_parts = (sp->render == parts_sprite_render || sp->render == parts_background_render);
			if (is_parts && !in_parts_pass) {
				parts_render_pass_begin();
				in_parts_pass = true;
			} else if (!is_parts && in_parts_pass) {
				parts_render_pass_end();
				in_parts_pass = false;
			}
			sp->render(sp);
		} else {
			WARNING("sprite in scene without render function");
		}
	}
	if (in_parts_pass)
		parts_render_pass_end();
}

int scene_set_wp(int cg_no) {
	if (!cg_no) {
		gfx_delete_texture(&wp);
		scene_dirty();
		return 1;
	}

	bool owned = false;
	const struct cg *cg = sprite_cg_cache_load_by_id(cg_no, &owned);
	if (!cg)
		return 0;

	if (!scene_reset_registered) {
		gfx_register_reset_callback(scene_on_gl_reset, NULL);
		scene_reset_registered = true;
	}
	gfx_delete_texture(&wp);
	gfx_init_texture_with_cg(&wp, (struct cg *)cg);
	if (owned)
		cg_free((struct cg *)cg);
	scene_dirty();
	return 1;
}

int scene_set_wp_color(int r, int g, int b)
{
	gfx_set_clear_color(r, g, b, 255);
	scene_dirty();
	return 1;
}

int scene_set_wp_texture(Texture *tex)
{
	if (!scene_reset_registered) {
		gfx_register_reset_callback(scene_on_gl_reset, NULL);
		scene_reset_registered = true;
	}
	gfx_delete_texture(&wp);
	if (!tex || !tex->handle || tex->w <= 0 || tex->h <= 0) {
		scene_dirty();
		return 0;
	}
	gfx_init_texture_rgb(&wp, tex->w, tex->h, (SDL_Color){ 0, 0, 0, 255 });
	gfx_copy(&wp, 0, 0, tex, 0, 0, tex->w, tex->h);

	scene_dirty();
	return 1;
}

void scene_set_sprite_z(struct sprite *sp, int z)
{
	if (!sp)
		return;
	scene_set_sprite_z2(sp, z, sp->z2);
}

void scene_set_sprite_z2(struct sprite *sp, int z, int z2)
{
	if (!sp)
		return;
	sp->z = z;
	sp->z2 = z2;
	if (sp->in_scene) {
		TAILQ_REMOVE(&sprite_list, sp, entry);
		struct sprite *tail = TAILQ_LAST(&sprite_list, listhead);
		TAILQ_INSERT_TAIL(&sprite_list, sp, entry);
		if (tail && !sprite_list_dirty && !sprite_z_le(tail, sp))
			sprite_list_dirty = true;
		scene_dirty();
	}
}

bool scene_sprite_check_z_order(struct sprite *sp, int z, int z2)
{
	if (!sp || !sp->in_scene || sprite_list_dirty)
		return false;
	struct sprite *prev = TAILQ_PREV(sp, listhead, entry);
	struct sprite *next = TAILQ_NEXT(sp, entry);
	if (prev && !(prev->z < z || (prev->z == z && prev->z2 <= z2)))
		return false;
	if (next && !(z < next->z || (z == next->z && z2 <= next->z2)))
		return false;
	return true;
}

void scene_print(void)
{
	scene_ensure_sorted();
	struct sprite *p;
	TAILQ_FOREACH(p, &sprite_list, entry) {
		cJSON *json = p->to_json ? p->to_json(p, false) : scene_sprite_to_json(p, false);
		char *text = cJSON_Print(json);
		sys_message("%s\n", text);
		free(text);
		cJSON_Delete(json);
	}
}

cJSON *scene_to_json(bool verbose)
{
	scene_ensure_sorted();
	cJSON *ar = cJSON_CreateArray();
	struct sprite *p;
	TAILQ_FOREACH(p, &sprite_list, entry) {
		cJSON *sprite = p->to_json ? p->to_json(p, verbose) : scene_sprite_to_json(p, verbose);
		cJSON_AddItemToArray(ar, sprite);
	}
	return ar;
}

struct sprite *scene_get(int id)
{
	struct sprite *p;
	TAILQ_FOREACH(p, &sprite_list, entry) {
		if (p->id == id)
			return p;
	}
	return NULL;
}

uint8_t *scene_quicksave_wp(size_t *len_out)
{
	if (!len_out)
		return NULL;
	*len_out = 0;
	gfx_remap_texture(&wp);
	if (!wp.handle || wp.w <= 0 || wp.h <= 0 || wp.w > 4096 || wp.h > 4096)
		return NULL;
	void *pixels = gfx_get_pixels(&wp);
	if (!pixels)
		return NULL;
	struct buffer w;
	buffer_init(&w, NULL, 0);
	buffer_write_int32(&w, 1);
	buffer_write_int32(&w, wp.w);
	buffer_write_int32(&w, wp.h);
	buffer_write_bytes(&w, (const uint8_t *)pixels, (size_t)wp.w * (size_t)wp.h * 4);
	free(pixels);
	*len_out = w.index;
	return w.buf;
}

bool scene_quickload_wp(const uint8_t *data, size_t len)
{
	if (!data || len == 0) {
		gfx_delete_texture(&wp);
		scene_dirty();
		return true;
	}
	struct buffer r;
	buffer_init(&r, (uint8_t *)data, len);
	if (buffer_remaining(&r) < 12)
		return false;
	int32_t ver = buffer_read_int32(&r);
	int32_t w = buffer_read_int32(&r);
	int32_t h = buffer_read_int32(&r);
	if (ver != 1 || w <= 0 || h <= 0 || w > 4096 || h > 4096)
		return false;
	size_t pixel_bytes = (size_t)w * (size_t)h * 4;
	if (buffer_remaining(&r) != pixel_bytes)
		return false;
	if (!scene_reset_registered) {
		gfx_register_reset_callback(scene_on_gl_reset, NULL);
		scene_reset_registered = true;
	}
	gfx_delete_texture(&wp);
	gfx_init_texture_with_pixels(&wp, w, h, buffer_data(&r));
	scene_dirty();
	return true;
}
