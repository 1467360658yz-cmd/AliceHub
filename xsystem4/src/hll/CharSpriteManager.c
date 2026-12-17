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

#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <math.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "gfx/font.h"
#include "sprite.h"
#include "xsystem4.h"

static bool charsprite_reflow_enabled(void)
{
	return gfx_get_modifier_font_scale() != 100
		|| gfx_get_letter_spacing_pct() != 100
		|| gfx_get_line_spacing_pct() != 100;
}
#include "CharSpriteManager.h"
#include "iarray.h"

/*
 * NOTE: This is not a library on it's own, but rather part of
 *       StoatSpriteEngine/ChipmunkSpriteEngine.
 */

struct charsprite {
	struct sact_sprite sp;
	// NOTE: even though we only render a single character, we need to store an
	//       arbitrary string because CharSprite_GetChar returns it.
	struct string *ch;
	struct text_style ts;
	// Canonical unscaled position & metrics for reversible modifier font scaling.
	Point base_pos;
	bool base_pos_set;
	int orig_w;
	int orig_h;
	int eff_w;
	int eff_h;
	int rendered_pct;
	int rendered_letter_spacing_pct;
	int char_code;
	// NOTE: this is needed because we have to hide all sprites after loading
	//       regardless of their original visibility. When Rebuild is called,
	//       this value is used to correctly set the visibility.
	bool show;
};

struct charsprite_manager {
	unsigned size;
	struct charsprite **sprites;
	unsigned nr_free;
	int *free;
};

static struct charsprite_manager chars = {0};

// XXX: after CharSpriteManager_Load, CharSpriteManager_Rebuild must be called to
//      make the loaded data visible. It is stored here until then.
static struct charsprite_manager load_chars = {0};
static bool loaded = false;
static bool csm_refresh_cb_registered = false;

static void charsprite_reflow_z(int z);
static void charsprite_reflow_all(void);

static void charsprite_ensure_refresh_cb(void)
{
	if (!csm_refresh_cb_registered) {
		csm_refresh_cb_registered = true;
		gfx_register_font_scale_refresh_callback(CharSpriteManager_RefreshFontScale);
	}
}

static void grow_chars(unsigned new_size) {
	assert(new_size > chars.size);
	chars.sprites = xrealloc_array(chars.sprites, chars.size, new_size, sizeof(struct charsprite*));
	chars.free = xrealloc_array(chars.free, chars.size, new_size, sizeof(int));

	for (unsigned i = chars.size; i < new_size; i++) {
		chars.free[chars.nr_free++] = i;
	}

	chars.size = new_size;
}

static int get_handle(void)
{
	if (!chars.nr_free) {
		grow_chars(chars.size ? chars.size*2 : 256);
	}
	return chars.free[--chars.nr_free];
}

static bool handle_valid(int handle)
{
	return handle >= 0 && (unsigned)handle < chars.size && chars.sprites[handle];
}

static void check_handle(int handle)
{
	if (!handle_valid(handle))
		VM_ERROR("Invalid CharSprite handle: %d", handle);
}

static struct charsprite *charsprite_get(int handle)
{
	check_handle(handle);
	return chars.sprites[handle];
}

static bool charsprite_allocated(struct charsprite *cs)
{
	return cs->ch != NULL;
}

int CharSpriteManager_CreateHandle(void)
{
	charsprite_ensure_refresh_cb();
	int handle = get_handle();
	assert(!chars.sprites[handle]);
	chars.sprites[handle] = xcalloc(1, sizeof(struct charsprite));
	sprite_init(&chars.sprites[handle]->sp);
	chars.sprites[handle]->ts.scale_x = 1.0f;
	chars.sprites[handle]->ts.space_scale_x = 1.0f;
	return handle;
}

static void charsprite_free(struct charsprite *cs)
{
	sprite_free(&cs->sp);
	if (cs->ch) {
		free_string(cs->ch);
	}
	free(cs);
}

bool CharSpriteManager_ReleaseHandle(int handle)
{
	if (!handle_valid(handle))
		return false;

	int z = sprite_get_z(&chars.sprites[handle]->sp);
	bool had_ch = chars.sprites[handle]->ch != NULL;
	charsprite_free(chars.sprites[handle]);
	chars.sprites[handle] = NULL;
	chars.free[chars.nr_free++] = handle;
	if (had_ch && charsprite_reflow_enabled())
		charsprite_reflow_z(z);
	return true;
}

static void charsprite_manager_free(struct charsprite_manager *csm)
{
	for (unsigned i = 0; i < csm->size; i++) {
		if (csm->sprites[i])
			charsprite_free(csm->sprites[i]);
	}
	free(csm->sprites);
	free(csm->free);
	memset(csm, 0, sizeof(*csm));
}

bool CharSpriteManager_HasActive(void)
{
	for (unsigned i = 0; i < chars.size; i++) {
		if (chars.sprites[i])
			return true;
	}
	return false;
}

void CharSpriteManager_Clear(void)
{
	charsprite_manager_free(&chars);
	charsprite_manager_free(&load_chars);
	loaded = false;
}

static int extract_sjis_char(char *src, char *dst)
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

static int charsprite_decode_codepoint(const char *ch)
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

static void charsprite_extract_glyph(const struct charsprite *cs, char ch_out[3])
{
	extract_sjis_char(cs->ch->text, ch_out);
	// XXX: this is handled here and not in gfx_render_text because of the
	//      width calculation below
	if (ch_out[0] == '}' && game_rance02_mg) {
		ch_out[0] = 0x81;
		ch_out[1] = 0x5c;
		ch_out[2] = 0;
	}
}

static void charsprite_measure_pct(const struct charsprite *cs, int pct,
		int *out_adv_w, int *out_eff_h)
{
	char ch[3];
	charsprite_extract_glyph(cs, ch);
	struct text_style eff_ts = gfx_effective_text_style_pct(&cs->ts, pct);
	float eff_adv_f = gfx_size_char(&eff_ts, ch);
	int adv_w = max(1, (int)ceilf(eff_adv_f));
	int eff_h = max(1, (int)ceilf(text_style_height(&eff_ts)));
	if (out_adv_w)
		*out_adv_w = adv_w;
	if (out_eff_h)
		*out_eff_h = eff_h;
}

static void charsprite_render_pct(struct charsprite *cs, int pct)
{
	if (!cs || !cs->ch || !cs->ch->size)
		return;
	char ch[3];
	charsprite_extract_glyph(cs, ch);

	cs->char_code = charsprite_decode_codepoint(ch);

	int ls_pct = gfx_get_letter_spacing_pct();
	float ls_scale = (ls_pct > 0 && ls_pct != 100) ? (float)ls_pct / 100.0f : 1.0f;

	struct text_style orig_ts = cs->ts;
	orig_ts.font_size = NULL;
	cs->orig_w = max(1, (int)ceilf(gfx_size_char(&orig_ts, ch) / ls_scale));
	cs->orig_h = max(1, (int)ceilf(text_style_height(&orig_ts)));

	struct text_style eff_ts = gfx_effective_text_style_pct(&cs->ts, pct);
	float eff_adv_f = gfx_size_char(&eff_ts, ch);
	float unspaced_w_f = (ls_pct > 0 && ls_pct < 100) ? (eff_adv_f / ls_scale) : eff_adv_f;
	int adv_w = max(1, (int)ceilf(eff_adv_f));
	int tex_w = max(adv_w, max(1, (int)ceilf(unspaced_w_f)));
	int h = max((int)ceilf(eff_ts.size + eff_ts.size / 2.0f),
		    (int)ceilf(text_style_height(&eff_ts)));
	if (h < 1)
		h = 1;
	cs->eff_w = adv_w;
	cs->eff_h = max(1, (int)ceilf(text_style_height(&eff_ts)));
	cs->rendered_pct = pct;
	cs->rendered_letter_spacing_pct = ls_pct;

	sprite_init_color(&cs->sp, tex_w, h, 0, 0, 0, 0);
	sprite_get_texture(&cs->sp); // XXX: force initialization of texture
	gfx_render_text(&cs->sp.texture, 0.0f, 0, ch, &eff_ts, false);
	if (cs->base_pos_set)
		sprite_set_pos(&cs->sp, cs->base_pos.x, cs->base_pos.y);
	sprite_dirty(&cs->sp);
}

static void charsprite_render(struct charsprite *cs)
{
	charsprite_render_pct(cs, gfx_get_modifier_font_scale());
}

struct csm_item {
	struct charsprite *cs;
	int handle;
	int base_x;
	int base_y;
	int eff_w;
	int eff_h;
	int target_pct;
};

struct csm_run {
	int start;
	int count;
	int base_x;
	int base_y;
	int orig_w;
	int orig_h;
	int eff_h;
	int para_id;
};

struct csm_para {
	int first_run;
	int nr_runs;
	int base_x;
	int base_y;
	int orig_right;
	int orig_bottom;
	int right_limit;
	int bottom_limit;
	bool has_right_neighbor;
};

static int cmp_csm_item_y(const void *pa, const void *pb)
{
	const struct csm_item *a = pa;
	const struct csm_item *b = pb;
	if (a->base_y != b->base_y)
		return a->base_y - b->base_y;
	if (a->base_x != b->base_x)
		return a->base_x - b->base_x;
	return a->handle - b->handle;
}

static int cmp_csm_item_x(const void *pa, const void *pb)
{
	const struct csm_item *a = pa;
	const struct csm_item *b = pb;
	if (a->base_x != b->base_x)
		return a->base_x - b->base_x;
	if (a->base_y != b->base_y)
		return a->base_y - b->base_y;
	return a->handle - b->handle;
}

static void charsprite_layout_para(struct csm_item *items, struct csm_run *runs,
		const struct csm_para *para, int pct, bool compress_gap, bool allow_wrap,
		Point *out_pos, int *out_max_right, int *out_bottom)
{
	int line_sp_pct = gfx_get_line_spacing_pct();
	bool guard_active = gfx_overflow_guard_enabled()
		&& (pct > 100 || gfx_get_letter_spacing_pct() > 100);
	int cur_y = para->base_y;
	int prev_line_y = para->base_y;
	int prev_line_h = 0;
	int prev_orig_bottom = para->base_y;
	int prev_rendered_bottom = para->base_y;
	int max_right = para->base_x;
	int max_bottom = para->base_y;

	for (int r = 0; r < para->nr_runs; r++) {
		const struct csm_run *run = &runs[para->first_run + r];
		int raw_orig_gap = r > 0 ? (run->base_y - prev_orig_bottom) : 0;
		int orig_line_gap = max(0, raw_orig_gap);
		int eff_line_gap = compress_gap ? min(orig_line_gap, 1) : orig_line_gap;
		if (r > 0) {
			if (line_sp_pct != 100) {
				int vgap = compress_gap ? min(orig_line_gap, 1) : raw_orig_gap;
				int base_pitch = max(1, prev_line_h + vgap);
				int scaled_pitch = max(1, (int)lroundf(gfx_scale_line_pitch((float)base_pitch)));
				cur_y = prev_line_y + scaled_pitch;
			} else if (guard_active) {
				cur_y = max(run->base_y, prev_rendered_bottom + eff_line_gap);
			} else {
				cur_y = run->base_y;
			}
		} else {
			cur_y = run->base_y;
		}

		int cur_x = run->base_x;
		int line_max_h = 0;
		for (int k = 0; k < run->count; k++) {
			int idx = run->start + k;
			struct charsprite *cs = items[idx].cs;
			int item_w = items[idx].eff_w;
			int item_h = items[idx].eff_h;
			int gap = 0;
			if (k > 0) {
				struct charsprite *prev = items[idx - 1].cs;
				int raw_gap = items[idx].base_x - (items[idx - 1].base_x + prev->orig_w);
				gap = raw_gap > 0 ? raw_gap : 0;
			}
			int next_x = (k == 0) ? run->base_x : (cur_x + gap);
			if (allow_wrap && guard_active && k > 0 && para->right_limit > run->base_x + item_w
					&& next_x + item_w > para->right_limit
					&& !gfx_is_closing_punct(cs->char_code)) {
				int wrap_gap = compress_gap ? 1 : max(2, orig_line_gap);
				int wrap_step = max(line_max_h, item_h) + wrap_gap;
				if (line_sp_pct != 100)
					wrap_step = max(1, (int)lroundf(gfx_scale_line_pitch((float)wrap_step)));
				cur_y += wrap_step;
				next_x = run->base_x;
				line_max_h = 0;
			}
			int dy = items[idx].base_y - run->base_y;
			out_pos[idx] = POINT(next_x, cur_y + dy);
			cur_x = next_x + item_w;
			if (item_h > line_max_h)
				line_max_h = item_h;
			if (cur_x > max_right)
				max_right = cur_x;
			if (cur_y + dy + item_h > max_bottom)
				max_bottom = cur_y + dy + item_h;
		}
		int run_line_h = max(line_max_h, run->eff_h);
		prev_line_y = cur_y;
		prev_line_h = run_line_h;
		prev_orig_bottom = run->base_y + run->orig_h;
		prev_rendered_bottom = max(prev_rendered_bottom, cur_y + run_line_h);
	}

	if (out_max_right)
		*out_max_right = max_right;
	if (out_bottom)
		*out_bottom = max_bottom;
}

static void charsprite_reflow_z(int z)
{
	int pct = gfx_get_modifier_font_scale();
	int ls_pct = gfx_get_letter_spacing_pct();

	if (!charsprite_reflow_enabled()) {
		for (unsigned i = 0; i < chars.size; i++) {
			struct charsprite *cs = chars.sprites[i];
			if (!cs || !cs->ch || sprite_get_z(&cs->sp) != z)
				continue;
			if (cs->rendered_pct != 100 || cs->rendered_letter_spacing_pct != ls_pct)
				charsprite_render_pct(cs, 100);
			else if (cs->base_pos_set)
				sprite_set_pos(&cs->sp, cs->base_pos.x, cs->base_pos.y);
		}
		return;
	}

	unsigned count = 0;
	for (unsigned i = 0; i < chars.size; i++) {
		struct charsprite *cs = chars.sprites[i];
		if (!cs || !cs->ch || cs->orig_w <= 0 || !sprite_get_show(&cs->sp)
				|| sprite_get_z(&cs->sp) != z)
			continue;
		count++;
	}
	if (!count)
		return;

	struct csm_item *items = xcalloc(count, sizeof(*items));
	unsigned n = 0;
	for (unsigned i = 0; i < chars.size; i++) {
		struct charsprite *cs = chars.sprites[i];
		if (!cs || !cs->ch || cs->orig_w <= 0 || !sprite_get_show(&cs->sp)
				|| sprite_get_z(&cs->sp) != z)
			continue;
		int eff_w = cs->eff_w;
		int eff_h = cs->eff_h;
		if (cs->rendered_pct != pct || cs->rendered_letter_spacing_pct != ls_pct)
			charsprite_measure_pct(cs, pct, &eff_w, &eff_h);
		int bx = cs->base_pos_set ? cs->base_pos.x : sprite_get_pos_x(&cs->sp);
		int by = cs->base_pos_set ? cs->base_pos.y : sprite_get_pos_y(&cs->sp);
		items[n++] = (struct csm_item){
			.cs = cs,
			.handle = (int)i,
			.base_x = bx,
			.base_y = by,
			.eff_w = eff_w,
			.eff_h = eff_h,
			.target_pct = pct,
		};
	}


	// Sort by Y, cluster into visual rows, then sort each row by X.
	qsort(items, n, sizeof(*items), cmp_csm_item_y);
	unsigned row_start = 0;
	while (row_start < n) {
		int row_y = items[row_start].base_y;
		int row_h = items[row_start].cs->orig_h;
		unsigned row_end = row_start + 1;
		while (row_end < n) {
			int tol = max(4, min(row_h, items[row_end].cs->orig_h) / 3);
			if (abs(items[row_end].base_y - row_y) > tol)
				break;
			row_end++;
		}
		if (row_end - row_start > 1)
			qsort(&items[row_start], row_end - row_start, sizeof(*items), cmp_csm_item_x);
		row_start = row_end;
	}

	// Split sorted items into horizontal runs.
	struct csm_run *runs = xcalloc(n, sizeof(*runs));
	int nr_runs = 0;
	unsigned idx = 0;
	while (idx < n) {
		int r_start = (int)idx;
		int r_base_y = items[idx].base_y;
		int r_orig_h = items[idx].cs->orig_h;
		int r_eff_h = items[idx].eff_h;
		int r_right = items[idx].base_x + items[idx].cs->orig_w;
		idx++;
		while (idx < n) {
			struct charsprite *prev = items[idx - 1].cs;
			struct charsprite *cur = items[idx].cs;
			int y_tol = max(4, min(r_orig_h, cur->orig_h) / 3);
			if (abs(items[idx].base_y - r_base_y) > y_tol)
				break;
			int orig_gap = items[idx].base_x - (items[idx - 1].base_x + prev->orig_w);
			int min_gap = -max(4, prev->orig_w / 2);
			int max_gap = max(prev->orig_w, cur->orig_w) * 2 + 12;
			if (orig_gap < min_gap || orig_gap > max_gap)
				break;
			if (cur->orig_h > r_orig_h)
				r_orig_h = cur->orig_h;
			if (items[idx].eff_h > r_eff_h)
				r_eff_h = items[idx].eff_h;
			int cur_r = items[idx].base_x + cur->orig_w;
			if (cur_r > r_right)
				r_right = cur_r;
			idx++;
		}
		runs[nr_runs++] = (struct csm_run){
			.start = r_start,
			.count = (int)idx - r_start,
			.base_x = items[r_start].base_x,
			.base_y = r_base_y,
			.orig_w = max(1, r_right - items[r_start].base_x),
			.orig_h = r_orig_h,
			.eff_h = r_eff_h,
			.para_id = -1,
		};
	}

	// Group vertically consecutive runs into paragraphs.
	struct csm_para *paras = xcalloc((size_t)nr_runs, sizeof(*paras));
	int nr_paras = 0;
	int r = 0;
	while (r < nr_runs) {
		struct csm_para *p = &paras[nr_paras];
		p->first_run = r;
		p->nr_runs = 1;
		p->base_x = runs[r].base_x;
		p->base_y = runs[r].base_y;
		p->orig_right = runs[r].base_x + runs[r].orig_w;
		p->orig_bottom = runs[r].base_y + runs[r].orig_h;
		runs[r].para_id = nr_paras;
		int prev_r = r;
		r++;
		while (r < nr_runs) {
			int vgap = runs[r].base_y - (runs[prev_r].base_y + runs[prev_r].orig_h);
			int max_vgap = max(runs[prev_r].orig_h, runs[r].orig_h) * 2 + 24;
			int min_vgap = gfx_get_line_spacing_pct() != 100
				? -max(runs[prev_r].orig_h, runs[r].orig_h) : -4;
			if (vgap < min_vgap || vgap > max_vgap)
				break;
			int run_right = runs[r].base_x + runs[r].orig_w;
			bool x_aligned = abs(runs[r].base_x - p->base_x) <= max(runs[prev_r].orig_h * 2, 48);
			bool x_overlap = runs[r].base_x < p->orig_right && p->base_x < run_right;
			if (!x_aligned && !x_overlap)
				break;
			runs[r].para_id = nr_paras;
			if (runs[r].base_x < p->base_x)
				p->base_x = runs[r].base_x;
			if (run_right > p->orig_right)
				p->orig_right = run_right;
			if (runs[r].base_y + runs[r].orig_h > p->orig_bottom)
				p->orig_bottom = runs[r].base_y + runs[r].orig_h;
			p->nr_runs++;
			prev_r = r;
			r++;
		}
		nr_paras++;
	}

	// Determine right/bottom limits per paragraph (viewport + non-overlapping sibling columns/rows).
	int view_w = config.view_width;
	int view_h = config.view_height;
	for (int pi = 0; pi < nr_paras; pi++) {
		struct csm_para *p = &paras[pi];
		p->right_limit = (view_w > 0 && p->base_x >= 0 && p->base_x < view_w) ? (view_w - 12) : 0;
		p->bottom_limit = (view_h > 0 && p->base_y >= 0 && p->base_y < view_h) ? (view_h - 8) : 0;
		p->has_right_neighbor = false;
		if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100))) {
			for (int oi = 0; oi < nr_paras; oi++) {
				if (oi == pi)
					continue;
				struct csm_para *o = &paras[oi];
				// Sibling paragraph to the right on overlapping Y span
				if (o->base_x >= p->orig_right
						&& o->base_y < p->orig_bottom && p->base_y < o->orig_bottom) {
					int lim = max(p->orig_right, o->base_x - 4);
					if (p->right_limit <= 0 || lim < p->right_limit)
						p->right_limit = lim;
					p->has_right_neighbor = true;
				}
				// Separate sibling paragraph below on overlapping X span
				if (o->base_y >= p->orig_bottom
						&& o->base_x < p->orig_right && p->base_x < o->orig_right) {
					int lim = max(p->orig_bottom, o->base_y - 4);
					if (p->bottom_limit <= 0 || lim < p->bottom_limit)
						p->bottom_limit = lim;
				}
			}
		}
	}

	Point *placed = xcalloc(n, sizeof(*placed));

	for (int pi = 0; pi < nr_paras; pi++) {
		struct csm_para *p = &paras[pi];
		int max_eff_h = 1;
		for (int ri = 0; ri < p->nr_runs; ri++) {
			if (runs[p->first_run + ri].eff_h > max_eff_h)
				max_eff_h = runs[p->first_run + ri].eff_h;
		}
		bool allow_wrap = !p->has_right_neighbor
			&& (p->bottom_limit <= 0 || p->bottom_limit - p->base_y >= max_eff_h * 2);

		int max_right = 0, bottom = 0;
		charsprite_layout_para(items, runs, p, pct, false, allow_wrap, placed, &max_right, &bottom);

		bool over_h = ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && p->bottom_limit > p->base_y && bottom > p->bottom_limit);
		bool over_w = ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && !allow_wrap && p->right_limit > p->base_x && max_right > p->right_limit);

		if (over_h && !over_w) {
			charsprite_layout_para(items, runs, p, pct, true, allow_wrap, placed, &max_right, &bottom);
			over_h = (bottom > p->bottom_limit);
		}

		if (over_h || over_w) {
			// Binary-search largest fitting scale in [min(100, pct), pct] using font metrics
			// only (no GL texture create/delete per probe), then render once at `best`.
			int lo_bound = pct < 100 ? pct : 100;
			int lo = lo_bound, hi = pct - 1, best = lo_bound;
			while (lo <= hi) {
				int mid = (lo + hi) / 2;
				for (int ri = 0; ri < p->nr_runs; ri++) {
					struct csm_run *run = &runs[p->first_run + ri];
					int rh = 1;
					for (int k = 0; k < run->count; k++) {
						struct csm_item *it = &items[run->start + k];
						charsprite_measure_pct(it->cs, mid, &it->eff_w, &it->eff_h);
						if (it->eff_h > rh)
							rh = it->eff_h;
					}
					run->eff_h = rh;
				}
				charsprite_layout_para(items, runs, p, mid, true, allow_wrap, placed, &max_right, &bottom);
				bool ok_h = (p->bottom_limit <= p->base_y || bottom <= p->bottom_limit);
				bool ok_w = (allow_wrap || p->right_limit <= p->base_x || max_right <= p->right_limit);
				if (ok_h && ok_w) {
					best = mid;
					lo = mid + 1;
				} else {
					hi = mid - 1;
				}
			}
			for (int ri = 0; ri < p->nr_runs; ri++) {
				struct csm_run *run = &runs[p->first_run + ri];
				int rh = 1;
				for (int k = 0; k < run->count; k++) {
					struct csm_item *it = &items[run->start + k];
					charsprite_measure_pct(it->cs, best, &it->eff_w, &it->eff_h);
					it->target_pct = best;
					if (it->eff_h > rh)
						rh = it->eff_h;
				}
				run->eff_h = rh;
			}
			charsprite_layout_para(items, runs, p, best, best > 100, allow_wrap, placed, &max_right, &bottom);
		}
	}

	for (unsigned i = 0; i < n; i++) {
		struct charsprite *cs = items[i].cs;
		if (cs->rendered_pct != items[i].target_pct || cs->rendered_letter_spacing_pct != ls_pct)
			charsprite_render_pct(cs, items[i].target_pct);
		sprite_set_pos(&cs->sp, placed[i].x, placed[i].y);
	}

	free(placed);
	free(paras);
	free(runs);
	free(items);
}

static void charsprite_reflow_all(void)
{
	int zs[64];
	int nr_zs = 0;
	for (unsigned i = 0; i < chars.size; i++) {
		struct charsprite *cs = chars.sprites[i];
		if (!cs || !cs->ch)
			continue;
		int z = sprite_get_z(&cs->sp);
		bool seen = false;
		for (int k = 0; k < nr_zs; k++) {
			if (zs[k] == z) {
				seen = true;
				break;
			}
		}
		if (!seen && nr_zs < 64)
			zs[nr_zs++] = z;
	}
	for (int k = 0; k < nr_zs; k++) {
		charsprite_reflow_z(zs[k]);
	}
}

void CharSpriteManager_RefreshFontScale(void)
{
	int pct = gfx_get_modifier_font_scale();
	int ls_pct = gfx_get_letter_spacing_pct();
	if (charsprite_reflow_enabled()) {
		for (unsigned i = 0; i < chars.size; i++) {
			struct charsprite *cs = chars.sprites[i];
			if (!cs || !cs->ch || sprite_get_show(&cs->sp))
				continue;
			if (cs->rendered_pct != pct || cs->rendered_letter_spacing_pct != ls_pct)
				charsprite_render_pct(cs, pct);
		}
		charsprite_reflow_all();
	} else {
		for (unsigned i = 0; i < chars.size; i++) {
			struct charsprite *cs = chars.sprites[i];
			if (!cs || !cs->ch)
				continue;
			if (cs->rendered_pct != pct || cs->rendered_letter_spacing_pct != ls_pct)
				charsprite_render_pct(cs, pct);
			else if (cs->base_pos_set)
				sprite_set_pos(&cs->sp, cs->base_pos.x, cs->base_pos.y);
		}
	}
}

void CharSpriteManager_Rebuild(void)
{
	if (!loaded)
		return;

	charsprite_ensure_refresh_cb();
	charsprite_manager_free(&chars);
	chars = load_chars;

	// reset visibility
	for (unsigned i = 0; i < chars.size; i++) {
		if (!chars.sprites[i])
			continue;
		charsprite_render(chars.sprites[i]);
		sprite_set_show(&chars.sprites[i]->sp, chars.sprites[i]->show);
	}
	if (charsprite_reflow_enabled())
		charsprite_reflow_all();

	memset(&load_chars, 0, sizeof(load_chars));
	loaded = false;
}

bool CharSpriteManager_Save(struct page **iarray)
{
	// 'C'
	// 'S'
	// 'M'
	// 0x0
	// 0x0
	// 0x1  <- nr handles (NOT necessary the length of the following list)
	// 0x1  <- ???
	// 0x67 <- 'C' (char text)
	// 0    <- '\0'
	// 0    <- m_nType
	// 64   <- m_nSize
	// ...
	// 0   <- x
	// 0   <- y
	// 0   <- z
	// 255 <- alpha rate
	// 1   <- show
	// 2000 <- handle + 2000

	if (!iarray)
		return false;

	struct iarray_writer w;
	iarray_init_writer(&w, "CSM");
	iarray_write(&w, 0); // version?
	iarray_write(&w, chars.size);

	for (unsigned i = 0; i < chars.size; i++) {
		if (!chars.sprites[i]) {
			iarray_write(&w, 0);
			continue;
		}

		struct charsprite *s = chars.sprites[i];
		iarray_write(&w, 1);
		iarray_write_string(&w, s->ch);
		iarray_write(&w, s->ts.face);
		iarray_write(&w, s->ts.size);
		iarray_write(&w, s->ts.color.r);
		iarray_write(&w, s->ts.color.g);
		iarray_write(&w, s->ts.color.b);
		iarray_write(&w, s->ts.color.a);
		//iarray_write_float(&w, s->ts.weight);
		iarray_write_float(&w, 1.0);
		iarray_write_float(&w, s->ts.edge_left);
		iarray_write(&w, s->ts.edge_color.r);
		iarray_write(&w, s->ts.edge_color.g);
		iarray_write(&w, s->ts.edge_color.b);
		iarray_write(&w, s->ts.edge_color.a);
		iarray_write(&w, s->base_pos_set ? s->base_pos.x : sprite_get_pos_x(&s->sp));
		iarray_write(&w, s->base_pos_set ? s->base_pos.y : sprite_get_pos_y(&s->sp));
		iarray_write(&w, sprite_get_z(&s->sp));
		iarray_write(&w, sprite_get_blend_rate(&s->sp));
		iarray_write(&w, sprite_get_show(&s->sp));
		iarray_write(&w, 2000 + i);
	}

	if (*iarray) {
		delete_page_vars(*iarray);
		free_page(*iarray);
	}
	*iarray = iarray_to_page(&w);
	iarray_free_writer(&w);
	return true;
}

static struct charsprite *charsprite_read_entry(struct iarray_reader *r, int *sprite_no_out)
{
	struct charsprite *cs = xcalloc(1, sizeof(struct charsprite));
	sprite_init(&cs->sp);
	cs->ch = iarray_read_string(r);
	cs->ts.face = iarray_read(r);
	cs->ts.size = iarray_read(r);
	cs->ts.color.r = iarray_read(r);
	cs->ts.color.g = iarray_read(r);
	cs->ts.color.b = iarray_read(r);
	cs->ts.color.a = iarray_read(r);
	cs->ts.weight = FW_NORMAL;
	iarray_read_float(r);
	text_style_set_edge_width(&cs->ts, iarray_read_float(r));
	cs->ts.edge_color.r = iarray_read(r);
	cs->ts.edge_color.g = iarray_read(r);
	cs->ts.edge_color.b = iarray_read(r);
	cs->ts.edge_color.a = iarray_read(r);
	cs->ts.bold_width = 0.0f;
	cs->ts.scale_x = 1.0f;
	cs->ts.space_scale_x = 1.0f;
	cs->ts.font_spacing = 0.0f;
	cs->ts.font_size = NULL;

	int x = iarray_read(r);
	int y = iarray_read(r);
	cs->base_pos = POINT(x, y);
	cs->base_pos_set = true;
	sprite_set_show(&cs->sp, false);
	sprite_set_pos(&cs->sp, x, y);
	sprite_set_z(&cs->sp, iarray_read(r));
	sprite_set_blend_rate(&cs->sp, iarray_read(r));
	cs->show = iarray_read(r);
	*sprite_no_out = iarray_read(r);
	if (r->error) {
		if (cs->ch)
			free_string(cs->ch);
		sprite_free(&cs->sp);
		free(cs);
		return NULL;
	}
	return cs;
}

static bool charsprite_load_native_pc(struct page *data, struct charsprite_manager *csm_out)
{
	struct iarray_reader r;
	if (!iarray_init_reader(&r, data, "CSM"))
		return false;
	if (iarray_read(&r) || r.error)
		return false;
	int nr_handles = iarray_read(&r);
	if (r.error || nr_handles < 0 || nr_handles > 100000)
		return false;

	struct charsprite_manager csm = {0};
	csm.size = (unsigned)nr_handles;
	csm.sprites = nr_handles ? xcalloc((size_t)nr_handles, sizeof(struct charsprite*)) : NULL;

	for (int i = 0; i < nr_handles; i++) {
		int present = iarray_read(&r);
		if (r.error || (present != 0 && present != 1)) {
			charsprite_manager_free(&csm);
			return false;
		}
		if (!present)
			continue;
		int sprite_no = -1;
		struct charsprite *cs = charsprite_read_entry(&r, &sprite_no);
		if (!cs) {
			charsprite_manager_free(&csm);
			return false;
		}
		csm.sprites[i] = cs;
	}
	if (!iarray_end(&r) || r.error) {
		charsprite_manager_free(&csm);
		return false;
	}
	*csm_out = csm;
	return true;
}

bool CharSpriteManager_Load(struct page **data)
{
	struct charsprite_manager csm = {0};

	if (!data || !(*data))
		return false;

	if (!charsprite_load_native_pc(*data, &csm)) {
		/* Fallback for legacy xsystem4 CSM saves that skipped NULL slots */
		struct iarray_reader r;
		if (!iarray_init_reader(&r, *data, "CSM"))
			return false;
		if (iarray_read(&r) || r.error)
			return false;

		int nr_handles = iarray_read(&r);
		if (r.error || nr_handles < 0 || nr_handles > 100000)
			goto error;

		csm.size = (unsigned)nr_handles;
		csm.sprites = nr_handles ? xcalloc((size_t)nr_handles, sizeof(struct charsprite*)) : NULL;

		while (!iarray_end(&r)) {
			int present = iarray_read(&r);
			if (r.error)
				goto error;
			if (!present)
				continue;
			int sprite_no = -1;
			struct charsprite *cs = charsprite_read_entry(&r, &sprite_no);
			if (!cs)
				goto error;
			int handle = sprite_no - 2000;
			if (handle < 0 || (unsigned)handle >= csm.size || csm.sprites[handle]) {
				if (cs->ch)
					free_string(cs->ch);
				sprite_free(&cs->sp);
				free(cs);
				goto error;
			}
			csm.sprites[handle] = cs;
		}
	}

	// initialize free list
	csm.free = csm.size ? xcalloc(csm.size, sizeof(int)) : NULL;
	for (unsigned i = 0; i < csm.size; i++) {
		if (!csm.sprites[i])
			csm.free[csm.nr_free++] = i;
	}

	if (loaded) {
		charsprite_manager_free(&load_chars);
	}
	load_chars = csm;
	loaded = true;
	return true;
error:
	WARNING("CharSpriteManager_Load failed");
	charsprite_manager_free(&csm);
	return false;
}

void CharSprite_Release(int handle)
{
	struct charsprite *sp = charsprite_get(handle);
	int old_z = sprite_get_z(&sp->sp);
	bool had_ch = sp->ch != NULL;
	sprite_free(&sp->sp);
	if (sp->ch) {
		free_string(sp->ch);
		sp->ch = NULL;
	}
	sp->base_pos_set = false;
	sp->orig_w = 0;
	sp->orig_h = 0;
	sp->eff_w = 0;
	sp->eff_h = 0;
	sp->rendered_pct = 0;
	sp->rendered_letter_spacing_pct = 0;
	if (had_ch && charsprite_reflow_enabled())
		charsprite_reflow_z(old_z);
}

static void CASColor_to_SDL_Color(SDL_Color *color, int page_no)
{
	struct page *page = heap_get_page(page_no);
	assert(page);
	assert(page->nr_vars == 4);
	color->r = page->values[0].i;
	color->g = page->values[1].i;
	color->b = page->values[2].i;
	color->a = page->values[3].i;
}

static void CASCharSpriteProperty_to_text_style(struct text_style *ts, struct page *page)
{
	assert(page);
	assert(page->nr_vars == 6);

	ts->face = page->values[0].i;
	ts->size = page->values[1].i;
	ts->font_size = NULL;
	CASColor_to_SDL_Color(&ts->color, page->values[2].i);
	//ts->weight = page->values[3].f;
	ts->weight = FW_NORMAL;
	text_style_set_edge_width(ts, page->values[4].f);
	CASColor_to_SDL_Color(&ts->edge_color, page->values[5].i);
}

void CharSprite_SetChar(int handle, struct string **s, struct page **property)
{
	struct charsprite *sp = charsprite_get(handle);
	CASCharSpriteProperty_to_text_style(&sp->ts, *property);

	if (charsprite_allocated(sp)) {
		sprite_free(&sp->sp);
	}
	if (sp->ch) {
		free_string(sp->ch);
		sp->ch = NULL;
	}
	if (!(*s)->size) {
		return;
	}

	sp->ch = string_ref(*s);
	charsprite_render(sp);
	if (charsprite_reflow_enabled() && sp->base_pos_set)
		charsprite_reflow_z(sprite_get_z(&sp->sp));
}

void CharSprite_SetPos(int handle, int x, int y)
{
	struct charsprite *sp = charsprite_get(handle);
	sp->base_pos = POINT(x, y);
	sp->base_pos_set = true;
	sprite_set_pos(&sp->sp, x, y);
	if (sp->ch && charsprite_reflow_enabled())
		charsprite_reflow_z(sprite_get_z(&sp->sp));
}

void CharSprite_SetZ(int handle, int z)
{
	struct charsprite *sp = charsprite_get(handle);
	int old_z = sprite_get_z(&sp->sp);
	sprite_set_z(&sp->sp, z);
	if (sp->ch && charsprite_reflow_enabled()) {
		if (old_z != z)
			charsprite_reflow_z(old_z);
		charsprite_reflow_z(z);
	}
}

void CharSprite_SetAlphaRate(int handle, int rate)
{
	struct charsprite *sp = charsprite_get(handle);
	sprite_set_blend_rate(&sp->sp, rate);
}

void CharSprite_SetShow(int handle, bool show)
{
	struct charsprite *sp = charsprite_get(handle);
	sprite_set_show(&sp->sp, show);
	if (sp->ch && charsprite_reflow_enabled())
		charsprite_reflow_z(sprite_get_z(&sp->sp));
}

void CharSprite_GetChar(int handle, struct string **ch)
{
	struct charsprite *sp = charsprite_get(handle);
	if (*ch)
		free_string(*ch);
	if (sp->ch)
		*ch = string_ref(sp->ch);
	else
		*ch = string_ref(&EMPTY_STRING);
}

int CharSprite_GetAlphaRate(int handle)
{
	struct charsprite *sp = charsprite_get(handle);
	return sprite_get_blend_rate(&sp->sp);
}
