/* Copyright (C) 2024 kichikuou <KichikuouChrome@gmail.com>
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

#include <math.h>
#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "gfx/font.h"
#include "hll.h"
#include "id_pool.h"
#include "vmSurface.h"
#include "xsystem4.h"

enum {
	SURFACE_DROP_SHADOW,
	SURFACE_BOLD,
	SURFACE_TEXT,
	NR_SURFACES
};

struct style {
	struct text_style ts;
	int drop_shadow;
	SDL_Color drop_shadow_color;
	int bold;
	SDL_Color bold_color;
};

struct vm_drawmsg {
	int w;
	int h;
	int surfaces[NR_SURFACES];
	struct string *text;
	Point pos;
	Point initial_pos;
	struct style style;
	struct style initial_style;
};

static struct id_pool pool;

static void vmDrawMsg_New(possibly_unused void *imainsystem)
{
	if (pool.slots)
		return;  // already initialized
	gfx_font_init();
	id_pool_init(&pool, ID_POOL_HANDLE_BASE);
}

static int vmDrawMsg_EnumHandle(void)
{
	return id_pool_count(&pool);
}

static int vmDrawMsg_Open(int width, int height)
{
	int no = id_pool_get_unused(&pool);
	struct vm_drawmsg *dm = xcalloc(1, sizeof(struct vm_drawmsg));
	id_pool_set(&pool, no, dm);
	dm->w = width;
	dm->h = height;
	for (int i = 0; i < NR_SURFACES; i++) {
		struct vm_surface *sf = vm_surface_create(width, height);
		dm->surfaces[i] = sf->no;
		gfx_init_texture_rgba(&sf->texture, sf->w, sf->h, COLOR(0, 0, 0, 0));
	}
	dm->text = string_dup(&EMPTY_STRING);

	dm->initial_style.ts.face = FONT_GOTHIC;
	dm->initial_style.ts.size = 24.0f;
	dm->initial_style.ts.weight = FW_BOLD;
	dm->initial_style.ts.color = COLOR(255, 255, 255, 255);
	dm->initial_style.ts.scale_x = 1.0;
	dm->initial_style.ts.space_scale_x = 1.0f;
	dm->style = dm->initial_style;

	return no;
}

static void vmDrawMsg_Close(int handle)
{
	struct vm_drawmsg *dm = id_pool_release(&pool, handle);
	if (!dm)
		return;
	free_string(dm->text);
	for (int i = 0; i < NR_SURFACES; i++) {
		vm_surface_delete(dm->surfaces[i]);
	}
	free(dm);
}

static int vmDrawMsg_Release(void)
{
	for (int i = id_pool_get_first(&pool); i >= 0; i = id_pool_get_next(&pool, i))
		vmDrawMsg_Close(i);
	id_pool_delete(&pool);
	return 1;
}

static void vmDrawMsg_ModuleFini(void)
{
	vmDrawMsg_Release();
}

static int vmDrawMsg_GetNumofSurface(int handle)
{
	struct vm_drawmsg *dm = id_pool_get(&pool, handle);
	return dm ? NR_SURFACES : 0;
}

static int vmDrawMsg_GetSurface(int handle, int index)
{
	struct vm_drawmsg *dm = id_pool_get(&pool, handle);
	if (!dm || index < 0 || index >= NR_SURFACES)
		return 0;
	return dm->surfaces[index];
}

static int vmDrawMsg_AddMsg(int handle, struct string *s)
{
	struct vm_drawmsg *dm = id_pool_get(&pool, handle);
	if (!dm)
		return 0;
	string_append(&dm->text, s);
	return 1;
}

static int vmDrawMsg_Draw(int handle)
{
	struct vm_drawmsg *dm = id_pool_get(&pool, handle);
	if (!dm)
		return 0;

	char *s = dm->text->text;
	const int line_space = 2;
#ifdef SYSTEM4_FONT_H
	int font_pct = gfx_get_modifier_font_scale();
#endif
	while (*s) {
		int skiplen = 0, a1, a2, a3, a4, a5, a6;
		if (*s != '<') {
			char *lb = strchr(s, '<');
			if (lb) {
				skiplen = lb - s;
				*lb = '\0';
			} else {
				skiplen = strlen(s);
			}
#ifdef SYSTEM4_FONT_H
			struct text_style eff_ts = gfx_effective_text_style_pct(&dm->style.ts, font_pct);
			int eff_h = max(1, (int)ceilf(text_style_height(&eff_ts)));
			if ((gfx_overflow_guard_enabled() && (font_pct > 100 || gfx_get_letter_spacing_pct() > 100)) && dm->w > 0 && dm->h > 0) {
				if (dm->pos.y >= 0 && dm->h - dm->pos.y > 0 && eff_h > dm->h - dm->pos.y) {
					float pad = text_style_height(&eff_ts) - eff_ts.size;
					float target = max(8.0f, (float)(dm->h - dm->pos.y) - pad);
					if (target < eff_ts.size) {
						eff_ts.size = target;
						eff_ts.font_size = NULL;
						eff_h = max(1, (int)ceilf(text_style_height(&eff_ts)));
					}
				}
				int right_limit = dm->w - 4;
				bool can_wrap = right_limit > dm->initial_pos.x + eff_h
					&& dm->pos.y + eff_h * 2 + line_space <= dm->h;
				if (!can_wrap && dm->pos.x >= 0 && dm->w - dm->pos.x > 0) {
					int avail_w = dm->w - dm->pos.x;
					float w = gfx_size_text(&eff_ts, s);
					if (w > (float)avail_w) {
						float min_sz = fminf(dm->style.ts.size, eff_ts.size);
						float target = floorf(eff_ts.size * ((float)avail_w / w));
						if (target < min_sz)
							target = min_sz;
						if (target < 8.0f)
							target = 8.0f;
						eff_ts.size = target;
						eff_ts.font_size = NULL;
						w = gfx_size_text(&eff_ts, s);
						while (w > (float)avail_w && eff_ts.size > min_sz && eff_ts.size > 8.0f) {
							eff_ts.size -= 1.0f;
							eff_ts.font_size = NULL;
							w = gfx_size_text(&eff_ts, s);
						}
					}
				}
				if (can_wrap) {
					char *p = s;
					while (*p) {
						char *seg_start = p;
						int seg_x = dm->pos.x;
						while (*p) {
							char ch[3] = { 0, 0, 0 };
							char *next = sjis_skip_char(p);
							size_t clen = (size_t)(next - p);
							if (clen > 2)
								clen = 2;
							memcpy(ch, p, clen);
							int ch_w = lroundf(gfx_size_char(&eff_ts, ch) + eff_ts.font_spacing);
							int code = 0;
							if ((unsigned char)ch[0] < 0x80)
								code = (unsigned char)ch[0];
							else
								mai_sjis_char2unicode(ch, &code);
							if (seg_x > dm->initial_pos.x && seg_x + ch_w > right_limit
									&& !gfx_is_closing_punct(code)) {
								break;
							}
							seg_x += ch_w;
							p = next;
						}
						if (p == seg_start)
							p = sjis_skip_char(p);
						char saved = *p;
						*p = '\0';
						if (dm->style.drop_shadow) {
							struct text_style ts = eff_ts;
							ts.color = dm->style.drop_shadow_color;
							struct vm_surface *sf = vm_surface_get(dm->surfaces[SURFACE_DROP_SHADOW]);
							int x = dm->pos.x + dm->style.drop_shadow;
							int y = dm->pos.y + dm->style.drop_shadow;
							gfx_render_text(&sf->texture, x, y, seg_start, &ts, false);
						}
						if (dm->style.bold) {
							struct text_style ts = eff_ts;
							ts.bold_width = dm->style.bold;
							ts.color = dm->style.bold_color;
							struct vm_surface *sf = vm_surface_get(dm->surfaces[SURFACE_BOLD]);
							gfx_render_text(&sf->texture, dm->pos.x, dm->pos.y, seg_start, &ts, false);
						}
						struct vm_surface *sf = vm_surface_get(dm->surfaces[SURFACE_TEXT]);
						dm->pos.x += gfx_render_text(&sf->texture, dm->pos.x, dm->pos.y, seg_start, &eff_ts, false);
						*p = saved;
						if (*p) {
							dm->pos.x = dm->initial_pos.x;
							dm->pos.y += eff_h + line_space;
						}
					}
					if (lb)
						*lb = '<';
					s += skiplen;
					continue;
				}
			}
#else
			struct text_style eff_ts = dm->style.ts;
#endif
			if (dm->style.drop_shadow) {
				struct text_style ts = eff_ts;
				ts.color = dm->style.drop_shadow_color;
				struct vm_surface *sf = vm_surface_get(dm->surfaces[SURFACE_DROP_SHADOW]);
				int x = dm->pos.x + dm->style.drop_shadow;
				int y = dm->pos.y + dm->style.drop_shadow;
				gfx_render_text(&sf->texture, x, y, s, &ts, false);
			}
			if (dm->style.bold) {
				struct text_style ts = eff_ts;
				ts.bold_width = dm->style.bold;
				ts.color = dm->style.bold_color;
				struct vm_surface *sf = vm_surface_get(dm->surfaces[SURFACE_BOLD]);
				gfx_render_text(&sf->texture, dm->pos.x, dm->pos.y, s, &ts, false);
			}
			struct vm_surface *sf = vm_surface_get(dm->surfaces[SURFACE_TEXT]);
			dm->pos.x += gfx_render_text(&sf->texture, dm->pos.x, dm->pos.y, s, &eff_ts, false);
			if (lb)
				*lb = '<';
		} else if (sscanf(s, "<@C%d,%d,%d,%d,%d,%d>%n", &a1, &a2, &a3, &a4, &a5, &a6, &skiplen) == 6 && skiplen > 0) {
			// FIXME: This tag specifies a vertical gradient from (a1, a2, a3)
			//        to (a4, a5, a6), but we just use the average color.
			dm->initial_style.ts.color = dm->style.ts.color =
				COLOR((a1 + a4) / 2, (a2 + a5) / 2, (a3 + a6) / 2, 255);
		} else if (sscanf(s, "<C%d,%d,%d,%d,%d,%d>%n", &a1, &a2, &a3, &a4, &a5, &a6, &skiplen) == 6 && skiplen > 0) {
			// FIXME: This tag specifies a vertical gradient from (a1, a2, a3)
			//        to (a4, a5, a6), but we just use the average color.
			dm->style.ts.color = COLOR((a1 + a4) / 2, (a2 + a5) / 2, (a3 + a6) / 2, 255);
		} else if (sscanf(s, "<C%d,%d,%d>%n", &a1, &a2, &a3, &skiplen) == 3 && skiplen > 0) {
			dm->style.ts.color = COLOR(a1, a2, a3, 255);
		} else if (sscanf(s, "<@C%d,%d,%d>%n", &a1, &a2, &a3, &skiplen) == 3 && skiplen > 0) {
			dm->initial_style.ts.color = dm->style.ts.color = COLOR(a1, a2, a3, 255);
		} else if (!strncmp(s, "</C>", 4)) {
			skiplen = 4;
			dm->style.ts.color = dm->initial_style.ts.color;
		} else if (sscanf(s, "<B%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->style.ts.weight = a1 ? FW_HEAVY : FW_BOLD;
		} else if (sscanf(s, "<F%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->style.ts.font_size = NULL;
			dm->style.ts.face = a1 ? FONT_MINCHO : FONT_GOTHIC;
		} else if (sscanf(s, "<E%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->style.bold = a1;
		} else if (sscanf(s, "<@E%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->initial_style.bold = dm->style.bold = a1;
		} else if (sscanf(s, "<EC%d,%d,%d>%n", &a1, &a2, &a3, &skiplen) == 3 && skiplen > 0) {
			dm->style.bold_color = COLOR(a1, a2, a3, 255);
		} else if (sscanf(s, "<@EC%d,%d,%d>%n", &a1, &a2, &a3, &skiplen) == 3 && skiplen > 0) {
			dm->initial_style.bold_color = dm->style.bold_color = COLOR(a1, a2, a3, 255);
		} else if (sscanf(s, "<K%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->style.drop_shadow = a1;
		} else if (sscanf(s, "<@K%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->initial_style.drop_shadow = dm->style.drop_shadow = a1;
		} else if (sscanf(s, "<KC%d,%d,%d>%n", &a1, &a2, &a3, &skiplen) == 3 && skiplen > 0) {
			dm->style.drop_shadow_color = COLOR(a1, a2, a3, 255);
		} else if (sscanf(s, "<@KC%d,%d,%d>%n", &a1, &a2, &a3, &skiplen) == 3 && skiplen > 0) {
			dm->initial_style.drop_shadow_color = dm->style.drop_shadow_color = COLOR(a1, a2, a3, 255);
		} else if (sscanf(s, "<S%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->style.ts.font_size = NULL;
			dm->style.ts.size = a1;
		} else if (sscanf(s, "<@S%d>%n", &a1, &skiplen) == 1 && skiplen > 0) {
			dm->initial_style.ts.font_size = NULL;
			dm->style.ts.font_size = NULL;
			dm->initial_style.ts.size = dm->style.ts.size = a1;
		} else if (sscanf(s, "<P%d,%d>%n", &a1, &a2, &skiplen) == 2 && skiplen > 0) {
			dm->pos = POINT(a1, a2);
		} else if (sscanf(s, "<@P%d,%d>%n", &a1, &a2, &skiplen) == 2 && skiplen > 0) {
			dm->initial_pos = dm->pos = POINT(a1, a2);
		} else if (!strncmp(s, "<WCR>", 5)) {
			skiplen = 5;
			dm->pos = dm->initial_pos;
			for (int i = 0; i < NR_SURFACES; i++) {
				struct vm_surface *dst = vm_surface_get(dm->surfaces[i]);
				gfx_fill_amap(&dst->texture, 0, 0, dm->w, dm->h, 0);
			}
		} else if (!strncmp(s, "<CR>", 4)) {
			skiplen = 4;
			dm->pos = dm->initial_pos;
			dm->style = dm->initial_style;
		} else if (!strncmp(s, "<WA1>", 5)) {
			// no-op?
			skiplen = 5;
		} else if (!strncmp(s, "<R>", 3)) {
			skiplen = 3;
			dm->pos.x = dm->initial_pos.x;
#ifdef SYSTEM4_FONT_H
			dm->pos.y += (int)ceilf(gfx_scale_modifier_font_size_pct(dm->style.ts.size, font_pct)) + line_space;
#else
			dm->pos.y += dm->style.ts.size + line_space;
#endif
		} else {
			char *rb = strchr(s, '>');
			if (rb) {
				rb++;
				WARNING("Unknown command %.*s", (int)(rb - s), s);
				skiplen = rb - s;
			} else {
				WARNING("Unfinished command in message '%s'", dm->text->text);
				break;
			}
		}
		if (skiplen <= 0)
			break;
		s += skiplen;
	}
	string_clear_ref(&dm->text);
	return 0;
}

static int vmDrawMsg_RenewalRect(int handle, int *x, int *y, int *width, int *height)
{
	struct vm_drawmsg *dm = id_pool_get(&pool, handle);
	if (!dm)
		return 0;
	*x = 0;
	*y = 0;
	*width = dm->w;
	*height = dm->h;
	return 1;
}

HLL_LIBRARY(vmDrawMsg,
	    HLL_EXPORT(_ModuleFini, vmDrawMsg_ModuleFini),
	    HLL_EXPORT(New, vmDrawMsg_New),
	    HLL_EXPORT(Release, vmDrawMsg_Release),
	    HLL_EXPORT(EnumHandle, vmDrawMsg_EnumHandle),
	    HLL_EXPORT(Open, vmDrawMsg_Open),
	    HLL_EXPORT(Close, vmDrawMsg_Close),
	    HLL_EXPORT(GetNumofSurface, vmDrawMsg_GetNumofSurface),
	    HLL_EXPORT(GetSurface, vmDrawMsg_GetSurface),
	    HLL_EXPORT(AddMsg, vmDrawMsg_AddMsg),
	    HLL_EXPORT(Draw, vmDrawMsg_Draw),
	    HLL_EXPORT(RenewalRect, vmDrawMsg_RenewalRect)
	    );
