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
#include <string.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "xsystem4.h"
#include "parts.h"
#include "parts_internal.h"

static int s_modifier_font_scale_pct = 100;
static bool s_mixed_display_text = false;
static bool s_allow_mixed_display_text = true;

void parts_set_mixed_display_text(bool enable)
{
	s_mixed_display_text = enable;
}

void parts_set_allow_mixed_display_text(bool allow)
{
	s_allow_mixed_display_text = allow;
}

bool parts_uses_mixed_display_text(void)
{
	return s_allow_mixed_display_text
		&& (game_evenicle_rance_cn || s_mixed_display_text)
		&& sys4_text_is_gbk && !sys4_source_is_utf8;
}

char *parts_prepare_display_text(const char *text)
{
	return s_allow_mixed_display_text
		&& sys4_text_is_gbk && !sys4_source_is_utf8
		? cjk_mixed_display_to_gbk(text, parts_uses_mixed_display_text()) : NULL;
}

void parts_set_modifier_font_scale(int pct)
{
	if (pct < 70) pct = 70;
	if (pct > 180) pct = 180;
	s_modifier_font_scale_pct = pct;
}

int parts_get_modifier_font_scale(void)
{
	return s_modifier_font_scale_pct;
}

struct text_style parts_get_effective_text_style_pct(const struct text_style *src, int pct)
{
	struct text_style eff = *src;
	if (pct != 100 && eff.size > 0.0f) {
		float scaled = roundf(eff.size * ((float)pct / 100.0f));
		if (scaled < 8.0f)
			scaled = 8.0f;
		if (fabsf(scaled - eff.size) > 0.01f) {
			eff.size = scaled;
			eff.font_size = NULL;
		}
	}
	return eff;
}

struct text_style parts_get_effective_text_style(const struct text_style *src)
{
	return parts_get_effective_text_style_pct(src, s_modifier_font_scale_pct);
}

static int extract_sjis_char(const char *src, char *dst)
{
	if (SJIS_2BYTE(*src) && src[1] != '\0') {
		dst[0] = src[0];
		dst[1] = src[1];
		dst[2] = '\0';
		return 2;
	}
	dst[0] = src[0];
	dst[1] = '\0';
	return 1;
}

struct string *parts_text_line_get(struct parts_text_line *line)
{
	struct string *s = make_string("", 0);
	for (int i = 0; i < line->nr_chars; i++) {
		string_append_cstr(&s, line->chars[i].ch, strlen(line->chars[i].ch));
	}
	return s;
}

struct string *parts_text_get(struct parts_text *t)
{
	struct string *s = make_string("", 0);
	for (int i = 0; i < t->nr_lines; i++) {
		if (i > 0)
			string_push_back(&s, '\n');
		struct parts_text_line *line = &t->lines[i];
		for (int i = 0; i < line->nr_chars; i++) {
			string_append_cstr(&s, line->chars[i].ch, strlen(line->chars[i].ch));
		}
	}
	return s;
}

static Point text_style_offset(struct text_style *ts)
{
	int x = max(ts->bold_width, ts->edge_left) * ts->scale_x;
	int y = max(ts->bold_width, ts->edge_up);
	return (Point){x,y};
}

#define PARTS_GLYPH_CACHE_SIZE 2048
#define PARTS_GLYPH_HASH_BUCKETS 4096
#define PARTS_ATLAS_PAGE_SIZE 1024
#define PARTS_ATLAS_PADDING 1
#define PARTS_ATLAS_MAX_TILE 512
#define PARTS_ATLAS_MAX_SHELVES 128
#define PARTS_ATLAS_MAX_PAGES 8

struct parts_atlas_shelf {
	int y;
	int height;
	int next_x;
};

struct parts_atlas_page {
	Texture tex;
	struct parts_atlas_shelf shelves[PARTS_ATLAS_MAX_SHELVES];
	int nr_shelves;
	int used_y;
	int active_refs;
	int nr_entries;
	uint64_t last_used;
};

struct parts_glyph_key {
	char ch[4];
	unsigned face;
	float size;
	float bold_width;
	int weight;
	float edge_left;
	float edge_up;
	float edge_right;
	float edge_down;
	SDL_Color color;
	SDL_Color edge_color;
	float scale_x;
	float space_scale_x;
	float font_spacing;
	bool advance_edges;
	bool outer_only_edges;
	int letter_spacing_pct;
};

struct parts_glyph_cache_entry {
	bool valid;
	uint32_t hash;
	uint32_t gen;
	struct parts_glyph_key key;
	Texture t;
	Texture t_edge;
	Rectangle rect;
	Rectangle edge_rect;
	int page_idx;
	int edge_page_idx;
	Point pad;
	int advance;
	int height;
	int refcount;
	int prev_lru;
	int next_lru;
	int next_hash;
};

static struct parts_glyph_cache_entry glyph_cache[PARTS_GLYPH_CACHE_SIZE];
static struct parts_atlas_page atlas_pages[PARTS_ATLAS_MAX_PAGES];
static int atlas_max_pages = PARTS_ATLAS_MAX_PAGES;
static uint64_t atlas_use_clock = 0;
static uint32_t glyph_entry_gen = 0;
static int glyph_hash_buckets[PARTS_GLYPH_HASH_BUCKETS];
static int glyph_lru_head = -1;
static int glyph_lru_tail = -1;
static int glyph_free_head = -1;
static int glyph_cache_used = 0;
static int glyph_cache_limit = PARTS_GLYPH_CACHE_SIZE;
static bool glyph_cache_initialized = false;
static void glyph_hash_remove(int idx);
static void glyph_lru_remove(int idx);

static uint32_t next_glyph_entry_gen(void)
{
	glyph_entry_gen++;
	if (glyph_entry_gen == 0)
		glyph_entry_gen = 1;
	return glyph_entry_gen;
}

static void glyph_entry_unlink_and_discard(int idx, bool gl_valid, int skip_page_idx, bool push_free)
{
	struct parts_glyph_cache_entry *e = &glyph_cache[idx];
	if (!e->valid)
		return;
	glyph_hash_remove(idx);
	glyph_lru_remove(idx);
	int p_core = e->page_idx;
	int p_edge = e->edge_page_idx;
	if (p_core >= 0 && p_core < PARTS_ATLAS_MAX_PAGES) {
		if (p_core != skip_page_idx) {
			if (atlas_pages[p_core].nr_entries > 0)
				atlas_pages[p_core].nr_entries--;
			if (e->refcount > 0) {
				atlas_pages[p_core].active_refs -= e->refcount;
				if (atlas_pages[p_core].active_refs < 0)
					atlas_pages[p_core].active_refs = 0;
			}
		}
	} else if (gl_valid && e->t.handle) {
		gfx_delete_texture(&e->t);
	}
	if (p_edge >= 0 && p_edge < PARTS_ATLAS_MAX_PAGES) {
		if (p_edge != skip_page_idx && p_edge != p_core) {
			if (atlas_pages[p_edge].nr_entries > 0)
				atlas_pages[p_edge].nr_entries--;
			if (e->refcount > 0) {
				atlas_pages[p_edge].active_refs -= e->refcount;
				if (atlas_pages[p_edge].active_refs < 0)
					atlas_pages[p_edge].active_refs = 0;
			}
		}
	} else if (gl_valid && e->t_edge.handle) {
		gfx_delete_texture(&e->t_edge);
	}
	memset(&e->t, 0, sizeof(e->t));
	memset(&e->t_edge, 0, sizeof(e->t_edge));
	e->rect = (Rectangle){0};
	e->edge_rect = (Rectangle){0};
	e->page_idx = -1;
	e->edge_page_idx = -1;
	e->valid = false;
	e->hash = 0;
	e->gen = 0;
	e->refcount = 0;
	if (push_free) {
		e->next_hash = glyph_free_head;
		glyph_free_head = idx;
	}
}

static void atlas_purge_page(int page_idx, bool delete_tex)
{
	if (page_idx < 0 || page_idx >= PARTS_ATLAS_MAX_PAGES)
		return;
	for (int i = 0; i < glyph_cache_used; i++) {
		struct parts_glyph_cache_entry *e = &glyph_cache[i];
		if (e->valid && (e->page_idx == page_idx || e->edge_page_idx == page_idx))
			glyph_entry_unlink_and_discard(i, delete_tex, page_idx, true);
	}
	if (delete_tex && atlas_pages[page_idx].tex.handle)
		gfx_delete_texture(&atlas_pages[page_idx].tex);
	memset(&atlas_pages[page_idx], 0, sizeof(atlas_pages[page_idx]));
}

static bool atlas_verify_live_page(int p)
{
	if (p < 0 || p >= PARTS_ATLAS_MAX_PAGES)
		return false;
	struct parts_atlas_page *page = &atlas_pages[p];
	if (!page->tex.handle)
		return false;
	GLuint old_handle = page->tex.handle;
	uint32_t old_gen = page->tex.ctx_gen;
	if (!gfx_remap_texture(&page->tex)) {
		atlas_purge_page(p, false);
		return false;
	}
	if (page->tex.handle != old_handle || page->tex.ctx_gen != old_gen) {
		for (int i = 0; i < glyph_cache_used; i++) {
			struct parts_glyph_cache_entry *e = &glyph_cache[i];
			if (!e->valid)
				continue;
			if (e->page_idx == p)
				e->t = page->tex;
			if (e->edge_page_idx == p)
				e->t_edge = page->tex;
		}
	}
	return true;
}

static bool atlas_init_page(int p)
{
	struct parts_atlas_page *page = &atlas_pages[p];
	memset(page, 0, sizeof(*page));
	page->used_y = PARTS_ATLAS_PADDING;
	gfx_init_texture_rgba(&page->tex, PARTS_ATLAS_PAGE_SIZE, PARTS_ATLAS_PAGE_SIZE,
			(SDL_Color){0, 0, 0, 0});
	if (!page->tex.handle) {
		memset(page, 0, sizeof(*page));
		return false;
	}
	page->last_used = ++atlas_use_clock;
	return true;
}

static int atlas_acquire_fresh_page(int avoid_page)
{
	int live_count = 0;
	int empty_idx = -1;
	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (atlas_pages[p].tex.handle) {
			live_count++;
		} else if (empty_idx < 0) {
			empty_idx = p;
		}
	}

	while (live_count > atlas_max_pages) {
		int excess = -1;
		for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
			if (p == avoid_page || !atlas_pages[p].tex.handle || atlas_pages[p].active_refs > 0)
				continue;
			if (excess < 0 || atlas_pages[p].last_used < atlas_pages[excess].last_used)
				excess = p;
		}
		if (excess < 0)
			break;
		atlas_purge_page(excess, true);
		live_count--;
		if (empty_idx < 0)
			empty_idx = excess;
	}

	if (live_count < atlas_max_pages && empty_idx >= 0)
		return atlas_init_page(empty_idx) ? empty_idx : -1;

	int victim = -1;
	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (p == avoid_page || !atlas_pages[p].tex.handle || atlas_pages[p].active_refs > 0)
			continue;
		if (victim < 0 || atlas_pages[p].last_used < atlas_pages[victim].last_used)
			victim = p;
	}
	if (victim < 0)
		return -1;
	atlas_purge_page(victim, true);
	return atlas_init_page(victim) ? victim : -1;
}

static bool atlas_page_try_alloc_tile(struct parts_atlas_page *page, int w, int h, Rectangle *out)
{
	if (w <= 0 || h <= 0 || w > PARTS_ATLAS_MAX_TILE || h > PARTS_ATLAS_MAX_TILE)
		return false;
	int tight_max = h + max(8, h / 2);
	int best = -1;
	int best_diff = INT_MAX;
	for (int i = 0; i < page->nr_shelves; i++) {
		struct parts_atlas_shelf *s = &page->shelves[i];
		if (h <= s->height && s->height <= tight_max &&
				s->next_x + w + PARTS_ATLAS_PADDING <= PARTS_ATLAS_PAGE_SIZE) {
			int diff = s->height - h;
			if (diff < best_diff) {
				best_diff = diff;
				best = i;
			}
		}
	}
	if (best < 0 && page->nr_shelves < PARTS_ATLAS_MAX_SHELVES &&
			page->used_y + h + PARTS_ATLAS_PADDING <= PARTS_ATLAS_PAGE_SIZE) {
		best = page->nr_shelves++;
		page->shelves[best].y = page->used_y;
		page->shelves[best].height = h;
		page->shelves[best].next_x = PARTS_ATLAS_PADDING;
		page->used_y += h + PARTS_ATLAS_PADDING;
	}
	if (best < 0) {
		for (int i = 0; i < page->nr_shelves; i++) {
			struct parts_atlas_shelf *s = &page->shelves[i];
			if (h <= s->height &&
					s->next_x + w + PARTS_ATLAS_PADDING <= PARTS_ATLAS_PAGE_SIZE) {
				int diff = s->height - h;
				if (diff < best_diff) {
					best_diff = diff;
					best = i;
				}
			}
		}
	}
	if (best < 0)
		return false;
	struct parts_atlas_shelf *s = &page->shelves[best];
	*out = (Rectangle){ s->next_x, s->y, w, h };
	s->next_x += w + PARTS_ATLAS_PADDING;
	return true;
}

static bool atlas_page_try_alloc_pair(struct parts_atlas_page *page, int w, int h,
		Rectangle *r1_out, Rectangle *r2_out)
{
	struct parts_atlas_page trial = *page;
	Rectangle r1, r2;
	if (!atlas_page_try_alloc_tile(&trial, w, h, &r1))
		return false;
	if (!atlas_page_try_alloc_tile(&trial, w, h, &r2))
		return false;
	*page = trial;
	*r1_out = r1;
	*r2_out = r2;
	return true;
}

static bool atlas_alloc_tile(int w, int h, int preferred_page, int avoid_page,
		int *page_out, Rectangle *rect_out)
{
	*page_out = -1;
	*rect_out = (Rectangle){0};
	if (w <= 0 || h <= 0 || w > PARTS_ATLAS_MAX_TILE || h > PARTS_ATLAS_MAX_TILE)
		return false;

	if (preferred_page >= 0 && preferred_page < PARTS_ATLAS_MAX_PAGES &&
			atlas_pages[preferred_page].tex.handle &&
			atlas_verify_live_page(preferred_page) &&
			atlas_page_try_alloc_tile(&atlas_pages[preferred_page], w, h, rect_out)) {
		atlas_pages[preferred_page].last_used = ++atlas_use_clock;
		*page_out = preferred_page;
		return true;
	}

	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (p == preferred_page || !atlas_pages[p].tex.handle)
			continue;
		if (!atlas_verify_live_page(p))
			continue;
		if (atlas_page_try_alloc_tile(&atlas_pages[p], w, h, rect_out)) {
			atlas_pages[p].last_used = ++atlas_use_clock;
			*page_out = p;
			return true;
		}
	}

	int fresh = atlas_acquire_fresh_page(avoid_page);
	if (fresh >= 0 && atlas_page_try_alloc_tile(&atlas_pages[fresh], w, h, rect_out)) {
		atlas_pages[fresh].last_used = ++atlas_use_clock;
		*page_out = fresh;
		return true;
	}
	return false;
}

static void atlas_alloc_pair(int w, int h, int *core_page_out, Rectangle *core_rect_out,
		int *edge_page_out, Rectangle *edge_rect_out)
{
	*core_page_out = -1;
	*edge_page_out = -1;
	*core_rect_out = (Rectangle){0};
	*edge_rect_out = (Rectangle){0};
	if (w <= 0 || h <= 0 || w > PARTS_ATLAS_MAX_TILE || h > PARTS_ATLAS_MAX_TILE)
		return;

	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (!atlas_pages[p].tex.handle)
			continue;
		if (!atlas_verify_live_page(p))
			continue;
		if (atlas_page_try_alloc_pair(&atlas_pages[p], w, h, edge_rect_out, core_rect_out)) {
			atlas_pages[p].last_used = ++atlas_use_clock;
			*edge_page_out = p;
			*core_page_out = p;
			return;
		}
	}

	bool pair_fits_fresh = (2 * (w + PARTS_ATLAS_PADDING) + PARTS_ATLAS_PADDING <= PARTS_ATLAS_PAGE_SIZE) ||
		(2 * (h + PARTS_ATLAS_PADDING) + PARTS_ATLAS_PADDING <= PARTS_ATLAS_PAGE_SIZE);
	if (pair_fits_fresh) {
		int fresh = atlas_acquire_fresh_page(-1);
		if (fresh >= 0 && atlas_page_try_alloc_pair(&atlas_pages[fresh], w, h, edge_rect_out, core_rect_out)) {
			atlas_pages[fresh].last_used = ++atlas_use_clock;
			*edge_page_out = fresh;
			*core_page_out = fresh;
			return;
		}
	}

	// Fallback: allocate edge and core individually (e.g. >510px tile or fragmented busy pages).
	if (atlas_alloc_tile(w, h, -1, -1, edge_page_out, edge_rect_out)) {
		atlas_alloc_tile(w, h, *edge_page_out, *edge_page_out, core_page_out, core_rect_out);
	} else {
		atlas_alloc_tile(w, h, -1, -1, core_page_out, core_rect_out);
	}
}

static void parts_text_on_gl_reset(void *user)
{
	(void)user;
	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (!atlas_pages[p].tex.handle)
			continue;
		if (gfx_remap_texture(&atlas_pages[p].tex)) {
			for (int i = 0; i < glyph_cache_used; i++) {
				struct parts_glyph_cache_entry *e = &glyph_cache[i];
				if (!e->valid)
					continue;
				if (e->page_idx == p)
					e->t = atlas_pages[p].tex;
				if (e->edge_page_idx == p)
					e->t_edge = atlas_pages[p].tex;
			}
		} else {
			atlas_purge_page(p, false);
		}
	}
	for (int i = 0; i < glyph_cache_used; i++) {
		struct parts_glyph_cache_entry *e = &glyph_cache[i];
		if (!e->valid)
			continue;
		bool ok_t = (e->page_idx >= 0)
			? (atlas_pages[e->page_idx].tex.handle != 0)
			: (!e->t.handle || gfx_remap_texture(&e->t));
		bool ok_e = (e->edge_page_idx >= 0)
			? (atlas_pages[e->edge_page_idx].tex.handle != 0)
			: (!e->t_edge.handle || gfx_remap_texture(&e->t_edge));
		if (!ok_t || !ok_e)
			glyph_entry_unlink_and_discard(i, false, -1, true);
	}
}

static void glyph_cache_init(void)
{
	if (glyph_cache_initialized)
		return;
	memset(atlas_pages, 0, sizeof(atlas_pages));
	for (int i = 0; i < PARTS_GLYPH_HASH_BUCKETS; i++)
		glyph_hash_buckets[i] = -1;
	for (int i = 0; i < PARTS_GLYPH_CACHE_SIZE; i++) {
		glyph_cache[i].page_idx = -1;
		glyph_cache[i].edge_page_idx = -1;
		glyph_cache[i].prev_lru = -1;
		glyph_cache[i].next_lru = -1;
		glyph_cache[i].next_hash = -1;
	}
	glyph_cache_initialized = true;
	gfx_register_reset_callback(parts_text_on_gl_reset, NULL);
}

void parts_text_flush_idle_glyphs(void)
{
	if (!glyph_cache_initialized)
		return;
	int idx = glyph_lru_tail;
	while (idx >= 0) {
		int prev = glyph_cache[idx].prev_lru;
		struct parts_glyph_cache_entry *e = &glyph_cache[idx];
		if (e->valid && e->refcount <= 0)
			glyph_entry_unlink_and_discard(idx, true, -1, true);
		idx = prev;
	}
	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (atlas_pages[p].tex.handle && atlas_pages[p].active_refs == 0)
			atlas_purge_page(p, true);
	}
}

void parts_text_set_cache_limit(int max_entries)
{
	if (max_entries < 128)
		max_entries = 128;
	if (max_entries > PARTS_GLYPH_CACHE_SIZE)
		max_entries = PARTS_GLYPH_CACHE_SIZE;
	glyph_cache_limit = max_entries;
	if (max_entries <= 512)
		atlas_max_pages = 2;
	else if (max_entries <= 1024)
		atlas_max_pages = 4;
	else
		atlas_max_pages = PARTS_ATLAS_MAX_PAGES;
	parts_text_flush_idle_glyphs();
}

void parts_text_end_session(void)
{
	if (glyph_cache_initialized)
		gfx_unregister_reset_callback(parts_text_on_gl_reset, NULL);
	for (int i = 0; i < glyph_cache_used; i++) {
		struct parts_glyph_cache_entry *e = &glyph_cache[i];
		if (!e->valid)
			continue;
		if (e->page_idx < 0 && e->t.handle)
			gfx_delete_texture(&e->t);
		if (e->edge_page_idx < 0 && e->t_edge.handle)
			gfx_delete_texture(&e->t_edge);
	}
	for (int p = 0; p < PARTS_ATLAS_MAX_PAGES; p++) {
		if (atlas_pages[p].tex.handle)
			gfx_delete_texture(&atlas_pages[p].tex);
	}
	memset(atlas_pages, 0, sizeof(atlas_pages));
	memset(glyph_cache, 0, sizeof(glyph_cache));
	for (int i = 0; i < PARTS_GLYPH_HASH_BUCKETS; i++)
		glyph_hash_buckets[i] = -1;
	for (int i = 0; i < PARTS_GLYPH_CACHE_SIZE; i++) {
		glyph_cache[i].page_idx = -1;
		glyph_cache[i].edge_page_idx = -1;
		glyph_cache[i].prev_lru = -1;
		glyph_cache[i].next_lru = -1;
		glyph_cache[i].next_hash = -1;
	}
	glyph_lru_head = -1;
	glyph_lru_tail = -1;
	glyph_free_head = -1;
	glyph_cache_used = 0;
	glyph_cache_initialized = false;
	s_modifier_font_scale_pct = 100;
	s_mixed_display_text = false;
}

static void glyph_lru_remove(int idx)
{
	int prev = glyph_cache[idx].prev_lru;
	int next = glyph_cache[idx].next_lru;
	if (prev >= 0)
		glyph_cache[prev].next_lru = next;
	else if (glyph_lru_head == idx)
		glyph_lru_head = next;
	if (next >= 0)
		glyph_cache[next].prev_lru = prev;
	else if (glyph_lru_tail == idx)
		glyph_lru_tail = prev;
	glyph_cache[idx].prev_lru = -1;
	glyph_cache[idx].next_lru = -1;
}

static void glyph_lru_insert_head(int idx)
{
	glyph_cache[idx].prev_lru = -1;
	glyph_cache[idx].next_lru = glyph_lru_head;
	if (glyph_lru_head >= 0)
		glyph_cache[glyph_lru_head].prev_lru = idx;
	else
		glyph_lru_tail = idx;
	glyph_lru_head = idx;
}

static void glyph_hash_remove(int idx)
{
	uint32_t bucket = glyph_cache[idx].hash & (PARTS_GLYPH_HASH_BUCKETS - 1);
	int *at = &glyph_hash_buckets[bucket];
	while (*at >= 0) {
		if (*at == idx) {
			*at = glyph_cache[idx].next_hash;
			glyph_cache[idx].next_hash = -1;
			return;
		}
		at = &glyph_cache[*at].next_hash;
	}
}

static uint32_t glyph_key_hash(const struct parts_glyph_key *k)
{
	const uint8_t *bytes = (const uint8_t *)k;
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < sizeof(*k); i++) {
		h ^= bytes[i];
		h *= 16777619u;
	}
	return h;
}

static inline float canon_zero(float v)
{
	return v == 0.0f ? 0.0f : v;
}

static void parts_text_char_orig_metrics(struct text_style *ts, const char *glyph_bytes,
		int eff_adv, int eff_h, float *out_adv, unsigned *out_h)
{
	// The "orig" metrics describe the unscaled 100% layout used for run grouping and
	// original-gap comparisons. They must NOT include the modifier letter spacing:
	// gfx_size_char() already multiplies by it, which would make orig_w wider than the
	// game's original positions, turn orig_gap negative and split every character run
	// (so the font-scale reflow never runs and enlarged text overlaps itself).
	int ls_pct = gfx_get_letter_spacing_pct();
	float ls_scale = (ls_pct > 0 && ls_pct != 100) ? (float)ls_pct / 100.0f : 1.0f;
	if (s_modifier_font_scale_pct == 100 || ts->size <= 0.0f) {
		*out_adv = (float)eff_adv / ls_scale;
		*out_h = (unsigned)max(1, eff_h);
		return;
	}
	struct text_style orig_ts = *ts;
	float cfg_sx = config.text_x_scale > 0.0f ? config.text_x_scale : 1.0f;
	float base_sx = glyph_bytes[0] == ' ' ? orig_ts.space_scale_x : orig_ts.scale_x;
	if (base_sx <= 0.0f)
		base_sx = orig_ts.scale_x > 0.0f ? orig_ts.scale_x : 1.0f;
	orig_ts.scale_x = base_sx * cfg_sx;
	float raw = gfx_size_char(&orig_ts, glyph_bytes) / ls_scale;
	ts->font_size = orig_ts.font_size;
	*out_adv = max(1.0f, ceilf(raw + orig_ts.font_spacing));
	*out_h = (unsigned)max(1, (int)ceilf(text_style_height(&orig_ts)));
}

static const char *parts_text_append_display_char(struct parts_text *t, const char *str, const char *display)
{
	struct text_style eff_ts = parts_get_effective_text_style(&t->ts);
	if (!t->nr_lines) {
		t->lines = xcalloc(1, sizeof(struct parts_text_line));
		t->lines[0].line_space = t->line_space;
		t->nr_lines = 1;
	}
	if (*str == '\n') {
		t->lines = xrealloc_array(t->lines, t->nr_lines, t->nr_lines + 1,
				sizeof(struct parts_text_line));
		t->lines[t->nr_lines].height = text_style_height(&eff_ts);
		t->lines[t->nr_lines].orig_height = (unsigned)max(1, (int)ceilf(text_style_height(&t->ts)));
		t->lines[t->nr_lines].line_space = t->line_space;
		t->nr_lines++;
		return str + 1;
	}

	struct parts_text_line *line = &t->lines[t->nr_lines - 1];
	if (line->nr_chars >= line->cap_chars) {
		int new_cap = line->cap_chars ? line->cap_chars * 2 : 16;
		line->chars = xrealloc_array(line->chars, line->cap_chars, new_cap,
				sizeof(struct parts_text_char));
		line->cap_chars = new_cap;
	}
	struct parts_text_char *ch = &line->chars[line->nr_chars++];

	ch->off = text_style_offset(&eff_ts);
	memset(ch->ch, 0, sizeof(ch->ch));
	memset(ch->display_ch, 0, sizeof(ch->display_ch));
	int len = extract_sjis_char(str, ch->ch);
	if (*str == '\r' && parts_uses_mixed_display_text()) {
		*ch = (struct parts_text_char){ .ch = {'\r'}, .display_ch = {'\r'}, .cache_idx = -1 };
		return str + len;
	}
	char glyph_bytes[4] = {0};
	memcpy(glyph_bytes, display, len);
	memcpy(ch->display_ch, glyph_bytes, sizeof(ch->display_ch));

	glyph_cache_init();
	struct parts_glyph_key key;
	memset(&key, 0, sizeof(key));
	memcpy(key.ch, glyph_bytes, sizeof(key.ch));
	key.face = eff_ts.face;
	key.size = canon_zero(eff_ts.size);
	key.bold_width = canon_zero(eff_ts.bold_width);
	key.weight = eff_ts.weight;
	key.edge_left = canon_zero(eff_ts.edge_left);
	key.edge_up = canon_zero(eff_ts.edge_up);
	key.edge_right = canon_zero(eff_ts.edge_right);
	key.edge_down = canon_zero(eff_ts.edge_down);
	key.color = eff_ts.color;
	key.edge_color = eff_ts.edge_color;
	key.scale_x = canon_zero(eff_ts.scale_x);
	key.space_scale_x = canon_zero(eff_ts.space_scale_x);
	key.font_spacing = canon_zero(eff_ts.font_spacing);
	key.advance_edges = gfx_text_advance_edges;
	key.outer_only_edges = game_rance03_mg && gfx_text_advance_edges;
	key.letter_spacing_pct = gfx_get_letter_spacing_pct();

	uint32_t hash = glyph_key_hash(&key);
	uint32_t bucket = hash & (PARTS_GLYPH_HASH_BUCKETS - 1);
	for (int idx = glyph_hash_buckets[bucket]; idx >= 0; idx = glyph_cache[idx].next_hash) {
		struct parts_glyph_cache_entry *e = &glyph_cache[idx];
		if (e->hash == hash && !memcmp(&e->key, &key, sizeof(key))) {
			bool ok_t = true;
			bool ok_e = true;
			if (e->page_idx >= 0) {
				ok_t = atlas_verify_live_page(e->page_idx);
				if (ok_t)
					e->t = atlas_pages[e->page_idx].tex;
			} else if (e->t.handle) {
				ok_t = gfx_remap_texture(&e->t);
			} else {
				ok_t = false;
			}
			if (ok_t && e->valid) {
				if (e->edge_page_idx >= 0) {
					ok_e = atlas_verify_live_page(e->edge_page_idx);
					if (ok_e)
						e->t_edge = atlas_pages[e->edge_page_idx].tex;
				} else if (e->t_edge.handle) {
					ok_e = gfx_remap_texture(&e->t_edge);
				}
			}
			if (ok_t && ok_e && e->valid && e->t.handle) {
				glyph_lru_remove(idx);
				glyph_lru_insert_head(idx);
				e->refcount++;
				if (e->page_idx >= 0) {
					atlas_pages[e->page_idx].active_refs++;
					atlas_pages[e->page_idx].last_used = ++atlas_use_clock;
				}
				if (e->edge_page_idx >= 0 && e->edge_page_idx != e->page_idx) {
					atlas_pages[e->edge_page_idx].active_refs++;
					atlas_pages[e->edge_page_idx].last_used = ++atlas_use_clock;
				}
				ch->t = e->t;
				ch->t_edge = e->t_edge;
				ch->t_rect = e->rect;
				ch->t_edge_rect = e->edge_rect;
				ch->pad = e->pad;
				ch->advance = e->advance;
				ch->cache_idx = idx;
				ch->cache_gen = e->gen;
				line->width += ch->advance;
				line->height = max(line->height, e->height);
				float orig_adv = 0.0f;
				unsigned orig_h = 0;
				parts_text_char_orig_metrics(&t->ts, glyph_bytes, ch->advance, e->height, &orig_adv, &orig_h);
				line->orig_width += orig_adv;
				line->orig_height = max(line->orig_height, orig_h);
				return str + len;
			}
			if (e->valid) {
				if (ok_t && e->page_idx < 0 && e->t.handle) {
					gfx_delete_texture(&e->t);
					e->t = (Texture){0};
				}
				if (ok_e && e->edge_page_idx < 0 && e->t_edge.handle) {
					gfx_delete_texture(&e->t_edge);
					e->t_edge = (Texture){0};
				}
				glyph_entry_unlink_and_discard(idx, false, -1, true);
			}
			break;
		}
	}

	int slot = -1;
	int *free_link = &glyph_free_head;
	while (*free_link >= 0) {
		int cand = *free_link;
		if (cand < glyph_cache_limit && !glyph_cache[cand].valid) {
			*free_link = glyph_cache[cand].next_hash;
			glyph_cache[cand].next_hash = -1;
			slot = cand;
			break;
		}
		if (glyph_cache[cand].valid) {
			*free_link = glyph_cache[cand].next_hash;
			glyph_cache[cand].next_hash = -1;
		} else {
			free_link = &glyph_cache[cand].next_hash;
		}
	}
	if (slot < 0 && glyph_cache_used < glyph_cache_limit) {
		slot = glyph_cache_used++;
	} else if (slot < 0) {
		for (int idx = glyph_lru_tail; idx >= 0; idx = glyph_cache[idx].prev_lru) {
			if (glyph_cache[idx].refcount <= 0) {
				slot = idx;
				break;
			}
		}
	}

	float edge_w = text_style_edge_width(&eff_ts);
	bool has_edge = edge_w > 0.01f;
	float sx = max(1.0f, eff_ts.scale_x);
	int pad_x = (int)ceilf(text_style_edge_pad(&eff_ts) * sx) + 2;
	int pad_y = (int)ceilf(max(text_style_side_pad(eff_ts.edge_up, eff_ts.bold_width),
			text_style_side_pad(eff_ts.edge_down, eff_ts.bold_width))) + 2;
	float char_w = gfx_size_char(&eff_ts, glyph_bytes);
	int ls_pct = gfx_get_letter_spacing_pct();
	float unspaced_w = (ls_pct > 0 && ls_pct < 100) ? (char_w * 100.0f / (float)ls_pct) : char_w;
	int base_w = max(1, (int)ceilf(max(char_w, unspaced_w)));
	int height = max(1, (int)ceilf(text_style_height(&eff_ts)));
	int tex_w = base_w + pad_x * 2;
	int tex_h = height + pad_y * 2;
	Point pad = { pad_x, pad_y };

	if (slot >= 0) {
		struct parts_glyph_cache_entry *e = &glyph_cache[slot];
		if (e->valid)
			glyph_entry_unlink_and_discard(slot, true, -1, false);

		int core_page = -1, edge_page = -1;
		Rectangle core_rect = {0}, edge_rect = {0};
		if (has_edge) {
			atlas_alloc_pair(tex_w, tex_h, &core_page, &core_rect, &edge_page, &edge_rect);
		} else {
			atlas_alloc_tile(tex_w, tex_h, -1, -1, &core_page, &core_rect);
		}

		memset(&e->t, 0, sizeof(e->t));
		memset(&e->t_edge, 0, sizeof(e->t_edge));
		e->rect = (Rectangle){0};
		e->edge_rect = (Rectangle){0};
		e->page_idx = core_page;
		e->edge_page_idx = has_edge ? edge_page : -1;

		if (has_edge) {
			if (edge_page >= 0) {
				e->t_edge = atlas_pages[edge_page].tex;
				e->edge_rect = edge_rect;
				gfx_set_draw_clip(&edge_rect);
				gfx_render_text_edge_only(&e->t_edge, (float)(edge_rect.x + pad_x),
						edge_rect.y + pad_y, glyph_bytes, &eff_ts);
				gfx_set_draw_clip(NULL);
			} else {
				gfx_init_texture_rgba(&e->t_edge, tex_w, tex_h, (SDL_Color){0,0,0,0});
				gfx_render_text_edge_only(&e->t_edge, (float)pad_x, pad_y, glyph_bytes, &eff_ts);
				e->edge_rect = (Rectangle){ 0, 0, tex_w, tex_h };
			}
		}

		if (core_page >= 0) {
			e->t = atlas_pages[core_page].tex;
			e->rect = core_rect;
			gfx_set_draw_clip(&core_rect);
			e->advance = ceilf(gfx_render_text_core_only(&e->t, (float)(core_rect.x + pad_x),
					core_rect.y + pad_y, glyph_bytes, &eff_ts));
			gfx_set_draw_clip(NULL);
		} else {
			gfx_init_texture_rgba(&e->t, tex_w, tex_h, (SDL_Color){0,0,0,0});
			e->advance = ceilf(gfx_render_text_core_only(&e->t, (float)pad_x, pad_y, glyph_bytes, &eff_ts));
			e->rect = (Rectangle){ 0, 0, tex_w, tex_h };
		}

		if (e->page_idx >= 0) {
			atlas_pages[e->page_idx].nr_entries++;
			atlas_pages[e->page_idx].active_refs++;
			atlas_pages[e->page_idx].last_used = ++atlas_use_clock;
		}
		if (e->edge_page_idx >= 0 && e->edge_page_idx != e->page_idx) {
			atlas_pages[e->edge_page_idx].nr_entries++;
			atlas_pages[e->edge_page_idx].active_refs++;
			atlas_pages[e->edge_page_idx].last_used = ++atlas_use_clock;
		}

		e->pad = pad;
		e->height = height;
		e->key = key;
		e->hash = hash;
		e->gen = next_glyph_entry_gen();
		e->valid = true;
		e->refcount = 1;
		e->next_hash = glyph_hash_buckets[bucket];
		glyph_hash_buckets[bucket] = slot;
		glyph_lru_insert_head(slot);
		ch->t = e->t;
		ch->t_edge = e->t_edge;
		ch->t_rect = e->rect;
		ch->t_edge_rect = e->edge_rect;
		ch->pad = pad;
		ch->advance = e->advance;
		ch->cache_idx = slot;
		ch->cache_gen = e->gen;
	} else {
		memset(&ch->t_edge, 0, sizeof(ch->t_edge));
		ch->t_edge_rect = (Rectangle){0};
		if (has_edge) {
			gfx_init_texture_rgba(&ch->t_edge, tex_w, tex_h, (SDL_Color){0,0,0,0});
			gfx_render_text_edge_only(&ch->t_edge, (float)pad_x, pad_y, glyph_bytes, &eff_ts);
			ch->t_edge_rect = (Rectangle){ 0, 0, tex_w, tex_h };
		}
		gfx_init_texture_rgba(&ch->t, tex_w, tex_h, (SDL_Color){0,0,0,0});
		ch->advance = ceilf(gfx_render_text_core_only(&ch->t, (float)pad_x, pad_y, glyph_bytes, &eff_ts));
		ch->t_rect = (Rectangle){ 0, 0, tex_w, tex_h };
		ch->pad = pad;
		ch->cache_idx = -1;
		ch->cache_gen = 0;
	}
	line->width += ch->advance;
	line->height = max(line->height, height);
	float orig_adv = 0.0f;
	unsigned orig_h = 0;
	parts_text_char_orig_metrics(&t->ts, glyph_bytes, ch->advance, height, &orig_adv, &orig_h);
	line->orig_width += orig_adv;
	line->orig_height = max(line->orig_height, orig_h);
	return str + len;
}

const char *parts_text_append_char(struct parts_text *t, const char *str)
{
	return parts_text_append_display_char(t, str, str);
}

const char *parts_text_append_display_char_raw(struct parts_text *t, const char *str, const char *display)
{
	return parts_text_append_display_char(t, str, display ? display : str);
}

static void parts_text_append_bytes(struct parts_text *t, const char *original, const char *display)
{
	const char *msgp = original;
	while (*msgp) {
		msgp = parts_text_append_display_char(t, msgp, display ? display + (msgp - original) : msgp);
	}
}

bool parts_text_set_display_override(struct parts *parts, struct parts_text *t, const char *display)
{
	if (!t || !display || t->nr_lines != 1 || !t->lines || t->lines[0].nr_chars <= 0)
		return false;

	struct parts_text_line *line = &t->lines[0];
	size_t total_len = 0;
	bool changed = false;
	for (int i = 0; i < line->nr_chars; i++) {
		size_t clen = strlen(line->chars[i].ch);
		if (!clen)
			continue;
		for (size_t k = 0; k < clen; k++) {
			if (!display[total_len + k])
				return false;
		}
		if (memcmp(line->chars[i].display_ch, display + total_len, clen) != 0)
			changed = true;
		total_len += clen;
	}
	if (display[total_len] != '\0' || !changed)
		return false;

	struct string *orig = parts_text_get(t);
	if (!orig || (size_t)orig->size != total_len) {
		if (orig)
			free_string(orig);
		return false;
	}

	parts_text_free(t);
	t->lines = NULL;
	t->nr_lines = 0;
	parts_text_append_bytes(t, orig->text, display);
	free_string(orig);
	parts_text_update_dims(parts, t);
	return true;
}

void parts_text_append(struct parts *parts, struct parts_text *t, struct string *text)
{
	char *dict_mapped = text ? sys4_text_dict_translate_lines(text->text) : NULL;
	const char *original = dict_mapped ? dict_mapped : (text ? text->text : "");
	char *display = parts_prepare_display_text(original);
	parts_text_append_bytes(t, original, display);
	free(display);
	free(dict_mapped);
	parts_text_update_dims(parts, t);
}

void parts_text_update_dims(struct parts *parts, struct parts_text *t)
{
	if (!t->nr_lines) {
		t->orig_w = 0;
		t->orig_h = 0;
		parts_set_dims(parts, &t->common, 0, 0);
		return;
	}
	// calculate dimensions of the text
	float outer_pad_x = 0.0f;
	float orig_outer_pad_x = 0.0f;
	if (game_rance03_mg && gfx_text_advance_edges) {
		float tx_scale = config.text_x_scale > 0.0f ? config.text_x_scale : 1.0f;
		struct text_style eff_ts = parts_get_effective_text_style(&t->ts);
		float extra_edge = text_style_outer_extra_side_pad(eff_ts.edge_left, eff_ts.bold_width, true)
			+ text_style_outer_extra_side_pad(eff_ts.edge_right, eff_ts.bold_width, true);
		outer_pad_x = extra_edge * eff_ts.scale_x * tx_scale
			+ (eff_ts.font_spacing < 0.0f ? -eff_ts.font_spacing : 0.0f);
		float orig_extra_edge = text_style_outer_extra_side_pad(t->ts.edge_left, t->ts.bold_width, true)
			+ text_style_outer_extra_side_pad(t->ts.edge_right, t->ts.bold_width, true);
		orig_outer_pad_x = orig_extra_edge * t->ts.scale_x * tx_scale
			+ (t->ts.font_spacing < 0.0f ? -t->ts.font_spacing : 0.0f);
	}
	float f_width = 0;
	float f_height = 0.0f;
	float f_orig_width = 0;
	int orig_height = 0;
	for (int i = 0; i < t->nr_lines; i++) {
		float line_w = t->lines[i].width;
		float orig_line_w = t->lines[i].orig_width;
		if (t->lines[i].nr_chars > 0) {
			line_w += outer_pad_x;
			orig_line_w += orig_outer_pad_x;
		}
		f_width = max(f_width, line_w);
		f_orig_width = max(f_orig_width, orig_line_w);
		if (i + 1 < t->nr_lines) {
			// Vertical pitch between this line and the next, scaled by the line-spacing setting.
			f_height += gfx_scale_line_pitch((float)t->lines[i].height + t->lines[i].line_space);
		} else {
			f_height += t->lines[i].height;
		}
		if (i > 0) {
			orig_height += t->lines[i - 1].line_space;
		}
		orig_height += t->lines[i].orig_height;
	}
	int height = (int)ceilf(f_height);
	int width = ceilf(f_width);
	t->orig_w = max(0, (int)ceilf(f_orig_width));
	t->orig_h = max(0, orig_height);
	if (!width || !height)
		return;

	parts_set_dims(parts, &t->common, width, height);
}

static void parts_text_line_free(struct parts_text_line *line)
{
	for (int j = 0; j < line->nr_chars; j++) {
		struct parts_text_char *ch = &line->chars[j];
		int idx = ch->cache_idx;
		if (idx >= 0) {
			if (idx < PARTS_GLYPH_CACHE_SIZE && glyph_cache[idx].valid &&
					glyph_cache[idx].gen == ch->cache_gen) {
				struct parts_glyph_cache_entry *e = &glyph_cache[idx];
				if (e->refcount > 0) {
					e->refcount--;
					if (e->page_idx >= 0 && atlas_pages[e->page_idx].active_refs > 0)
						atlas_pages[e->page_idx].active_refs--;
					if (e->edge_page_idx >= 0 && e->edge_page_idx != e->page_idx &&
							atlas_pages[e->edge_page_idx].active_refs > 0)
						atlas_pages[e->edge_page_idx].active_refs--;
				}
			}
		} else {
			gfx_delete_texture(&ch->t);
			gfx_delete_texture(&ch->t_edge);
		}
	}
	free(line->chars);
	line->chars = NULL;
	line->nr_chars = 0;
	line->cap_chars = 0;
}

void parts_text_free(struct parts_text *t)
{
	gfx_delete_texture(&t->common.texture);
	for (int i = 0; i < t->nr_lines; i++) {
		parts_text_line_free(&t->lines[i]);
	}
	free(t->lines);
}

static void parts_text_rerender(struct parts *parts, struct parts_text *t)
{
	if (!t->nr_lines)
		return;
	struct string *text = parts_text_get(t);
	parts_text_free(t);
	t->ts.font_size = NULL; // clear cached font
	t->lines = NULL;
	t->nr_lines = 0;
	parts_text_append(parts, t, text);
	free_string(text);
	parts_dirty(parts);
}

void parts_text_rerender_all(struct parts *parts, struct parts_text *t)
{
	parts_text_rerender(parts, t);
}

static void parts_text_clear(struct parts *parts, int state)
{
	struct parts_text *text = parts_get_text(parts, state);
	parts_text_free(text);
	text->lines = NULL;
	text->nr_lines = 0;
	text->cursor.x = 0;
	text->cursor.y = 0;
}

bool PE_SetText(int parts_no, struct string *text, int state)
{
	if (!parts_state_valid(--state))
		return false;

	char *dict_mapped = text ? sys4_text_dict_translate_lines(text->text) : NULL;
	struct string *effective = dict_mapped ? make_string(dict_mapped, strlen(dict_mapped)) : text;
	free(dict_mapped);

	struct parts *parts = parts_get(parts_no);
	if (parts->states[state].type == PARTS_TEXT) {
		struct parts_text *t = &parts->states[state].text;
		struct string *cur = parts_text_get(t);
		bool same = !strcmp(cur->text, effective->text) && (t->nr_lines > 0 || !effective->size);
		free_string(cur);
		if (same) {
			if (effective != text)
				free_string(effective);
			return true;
		}
	}
	parts_text_clear(parts, state);
	parts_text_append(parts, parts_get_text(parts, state), effective);
	if (effective != text)
		free_string(effective);
	parts_dirty(parts);
	return true;
}

static void parts_text_append_fragment(struct parts *parts, struct parts_text *t, struct string *text)
{
	if (!parts_uses_mixed_display_text() || !t->nr_lines ||
			!t->lines[t->nr_lines - 1].nr_chars || !text || !text->size) {
		parts_text_append(parts, t, text);
		return;
	}

	struct parts_text_line *line = &t->lines[t->nr_lines - 1];
	struct string *prefix = parts_text_line_get(line);
	char *prefix_display = parts_prepare_display_text(prefix->text);
	const char *old_display = prefix_display ? prefix_display : prefix->text;
	char *mapped = sys4_text_dict_translate_lines(text->text);
	const char *fragment = mapped ? mapped : text->text;
	struct string *joined = string_ref(prefix);
	string_append_cstr(&joined, fragment, strlen(fragment));
	char *display = parts_prepare_display_text(joined->text);
	const char *new_display = display ? display : joined->text;
	size_t offset = prefix->size;
	if (memcmp(old_display, new_display, offset)) {
		parts_text_line_free(line);
		line->width = 0;
		line->height = 0;
		line->orig_width = 0;
		line->orig_height = 0;
		offset = 0;
	}
	parts_text_append_bytes(t, joined->text + offset, new_display + offset);
	free(display);
	free(mapped);
	free(prefix_display);
	free_string(joined);
	free_string(prefix);
	parts_text_update_dims(parts, t);
}

bool PE_AddPartsText(int parts_no, struct string *text, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	parts_text_append_fragment(parts, parts_get_text(parts, state), text);
	parts_dirty(parts);
	return true;
}

bool PE_SetPartsTextSurfaceArea(int parts_no, int x, int y, int w, int h, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	parts_set_surface_area(parts, &text->common, x, y, w, h);
	return true;
}

bool PE_DeletePartsTopTextLine(int parts_no, int state)
{
	if (!parts_state_valid(--state))
		return false;
	struct parts *parts = parts_try_get(parts_no);
	if (!parts || parts->states[state].type != PARTS_TEXT || parts->states[state].text.nr_lines <= 0)
		return false;

	struct parts_text *t = &parts->states[state].text;
	parts_text_line_free(&t->lines[0]);
	t->nr_lines--;
	if (t->nr_lines > 0) {
		memmove(&t->lines[0], &t->lines[1], t->nr_lines * sizeof(struct parts_text_line));
	} else {
		free(t->lines);
		t->lines = NULL;
		t->cursor.x = 0;
		t->cursor.y = 0;
	}
	parts_text_update_dims(parts, t);
	parts_component_dirty(parts);
	parts_dirty(parts);
	return true;
}

bool PE_SetFont(int parts_no, int type, int size, int r, int g, int b, float bold_weight, int edge_r, int edge_g, int edge_b, float edge_weight, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	SDL_Color color = { r, g, b, 255 };
	SDL_Color edge_color = { edge_r, edge_g, edge_b, 255 };
	float old_left = text->ts.edge_left, old_up = text->ts.edge_up;
	float old_right = text->ts.edge_right, old_down = text->ts.edge_down;
	text_style_set_edge_width(&text->ts, edge_weight);
	if (text->ts.face == type && text->ts.size == size
			&& !memcmp(&text->ts.color, &color, sizeof(color))
			&& text->ts.bold_width == bold_weight
			&& !memcmp(&text->ts.edge_color, &edge_color, sizeof(edge_color))
			&& text->ts.edge_left == old_left && text->ts.edge_up == old_up
			&& text->ts.edge_right == old_right && text->ts.edge_down == old_down)
		return true;
	text->ts.face = type;
	text->ts.size = size;
	text->ts.font_size = NULL;
	text->ts.color = color;
	text->ts.weight = bold_weight * 1000;
	text->ts.edge_color = edge_color;
	text->ts.bold_width = bold_weight;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetPartsFontType(int parts_no, int type, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	if (text->ts.face == type)
		return true;
	text->ts.face = type;
	text->ts.font_size = NULL;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetPartsFontSize(int parts_no, int size, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	if (text->ts.size == size)
		return true;
	text->ts.size = size;
	text->ts.font_size = NULL;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetPartsFontColor(int parts_no, int r, int g, int b, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	SDL_Color color = { r, g, b, 255 };
	if (!memcmp(&text->ts.color, &color, sizeof(SDL_Color)))
		return true;
	text->ts.color = color;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetPartsFontBoldWeight(int parts_no, float bold_weight, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	if (text->ts.bold_width == bold_weight)
		return true;
	text->ts.bold_width = bold_weight;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetPartsFontEdgeColor(int parts_no, int r, int g, int b, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	SDL_Color color = { r, g, b, 255 };
	if (!memcmp(&text->ts.edge_color, &color, sizeof(SDL_Color)))
		return true;
	text->ts.edge_color = color;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetPartsFontEdgeWeight(int parts_no, float edge_weight, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	float old_left = text->ts.edge_left;
	float old_up = text->ts.edge_up;
	float old_right = text->ts.edge_right;
	float old_down = text->ts.edge_down;
	text_style_set_edge_width(&text->ts, edge_weight);
	if (text->ts.edge_left == old_left && text->ts.edge_up == old_up &&
	    text->ts.edge_right == old_right && text->ts.edge_down == old_down)
		return true;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetTextCharSpace(int parts_no, int char_space, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	if (text->ts.font_spacing == char_space)
		return true;
	text->ts.font_spacing = char_space;
	parts_text_rerender(parts, text);
	return true;
}

bool PE_SetTextLineSpace(int parts_no, int line_space, int state)
{
	if (!parts_state_valid(--state))
		return false;

	struct parts *parts = parts_get(parts_no);
	struct parts_text *text = parts_get_text(parts, state);
	if (text->line_space == line_space)
		return true;
	text->line_space = line_space;
	parts_text_rerender(parts, text);
	return true;
}

static struct parts_text *try_get_text(int no, int state)
{
	if (!parts_state_valid(--state)) return NULL;
	struct parts *p = parts_try_get(no);
	return p && p->states[state].type == PARTS_TEXT ? &p->states[state].text : NULL;
}

int PE_GetTextCharSpace(int no, int state)
{
	struct parts_text *t = try_get_text(no, state);
	return t ? t->ts.font_spacing : 0;
}

int PE_GetTextLineSpace(int no, int state)
{
	struct parts_text *t = try_get_text(no, state);
	return t ? t->line_space : 0;
}

struct string *PE_GetTextPartsText(int no, int state)
{
	struct parts_text *t = try_get_text(no, state);
	return t ? parts_text_get(t) : string_ref(&EMPTY_STRING);
}

void PE_GetPartsTextSurfaceArea(int no, int *x, int *y, int *w, int *h, int state)
{
	struct parts_text *t = try_get_text(no, state);
	Rectangle area = t ? t->common.surface_area : (Rectangle){0};
	*x = area.x; *y = area.y; *w = area.w; *h = area.h;
}

void PE_GetPartsTextFontProperty(int no, int *face, int *size, int *r, int *g, int *b,
		float *bold, int *er, int *eg, int *eb, float *edge, int state)
{
	struct parts_text *t = try_get_text(no, state);
	if (!t) {
		*face = 0; *size = 16;
		*r = 255; *g = 255; *b = 255;
		*bold = 0.0f;
		*er = 0; *eg = 0; *eb = 0;
		*edge = 0.0f;
		return;
	}
	struct text_style *ts = &t->ts;
	*face = ts->face; *size = ts->size;
	*r = ts->color.r; *g = ts->color.g; *b = ts->color.b;
	*bold = ts->bold_width;
	*er = ts->edge_color.r; *eg = ts->edge_color.g; *eb = ts->edge_color.b;
	*edge = ts->edge_left;
}

