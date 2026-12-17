/*
 * font.h  header for access to fontdevice 
 *
 * Copyright (C) 1997-1998 Masaki Chikama (Wren) <chikama@kasumi.ipl.mech.nagoya-u.ac.jp>
 *               1998-                           <masaki-c@is.aist-nara.ac.jp>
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
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
*/
/* $Id: font.h,v 1.9 2002/12/21 12:28:35 chikama Exp $ */

#ifndef __FONT_H__
#define __FONT_H__

#include "sdl_compat.h"
#include "cache.h"
#include "utfsjis.h"
#include "config.h"
#include "portab.h"

typedef enum {
	FONT_GOTHIC,
	FONT_MINCHO,
} FontType;
#define FONTTYPEMAX 2

typedef enum {
	FONT_WEIGHT_NORMAL,
	FONT_WEIGHT_BOLD,
} FontWeight;

typedef struct {
	FontType type;
	FontWeight weight;
	int size;
} FontSpec;

extern void font_init(void);
extern void font_fini(void);
extern void font_set_name_and_index(FontType type, const char *name, int index);
// Records the font passed via -ttfont_gothic/-ttfont_mincho so the Android UI can
// report whether it was actually loaded (0=none, 1=loading, 2=loaded, 3=fallback).
extern void font_note_user_font(FontType type, const char *path);
extern int font_user_font_status(void);
extern void font_set_encoding(CharacterEncoding encoding);
extern void font_clear_cache(void);
extern void font_set_antialias(bool enable);
extern bool font_get_antialias(void);

#define FONT_USER_SCALE_MIN     75
#define FONT_USER_SCALE_MAX     160
#define FONT_USER_SCALE_DEFAULT 100

extern void font_set_user_scale(int pct);
extern int font_get_user_scale(void);
extern int font_scale_size(int base_size);
// Letter-spacing multiplier on the glyph advance (100 = default).
#define FONT_USER_LETTER_SPACING_MIN 50
#define FONT_USER_LETTER_SPACING_MAX 200
#define FONT_USER_LETTER_SPACING_DEFAULT 100
extern void font_set_user_letter_spacing(int pct);
extern int font_get_user_letter_spacing(void);
extern struct SDL_Surface *font_render_text(FontSpec spec, const char *str_utf8, SDL_Color color, bool antialias);
extern void font_measure_text(FontSpec spec, const char *str_utf8, int len, bool antialias,
			      int *w, int *h);
// Rows by which a rendered surface extends above the character cell. Subtract
// it from a Y coordinate that denotes the cell top before blitting.
extern int font_cell_overhang(FontSpec spec);
// Vertical extent (from the cell top position) needed by a line of this font, so the
// next line is advanced past the deepest glyph instead of only the requested size.
extern int font_line_height(FontSpec spec);
// Extra line spacing multiplier on top of the font's line height (100 = default).
#define FONT_USER_LINE_SPACING_MIN     50
#define FONT_USER_LINE_SPACING_MAX     200
#define FONT_USER_LINE_SPACING_DEFAULT 100
extern void font_set_user_line_spacing(int pct);
extern int font_get_user_line_spacing(void);
extern void font_set_overflow_guard_enabled(bool enabled);
extern bool font_overflow_guard_enabled(void);
extern CacheStats font_get_cache_stats(void);

#ifdef __EMSCRIPTEN__
extern bool load_mincho_font(void);
#endif

#endif  /* __FONT_H__ */
