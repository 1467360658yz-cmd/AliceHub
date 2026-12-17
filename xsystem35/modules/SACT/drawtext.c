/*
 * drawtext.c  DLL用に surface 上に文字を描く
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
/* $Id: drawtext.c,v 1.2 2003/07/21 23:06:47 chikama Exp $ */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>

#include "portab.h"
#include "system.h"
#include "nact.h"
#include "ags.h"
#include "font.h"

static FontSpec dt_spec = {
	.type = FONT_GOTHIC,
	.weight = FONT_WEIGHT_BOLD,
	.size = 12
};

/**
 * 次に描く文字のフォントの種類と大きさを設定
 * 
 * @param type: フォント種類 (FONT_MINCHO, FONT_GOTHIC)
 * @param size: フォントサイズ
 */
void dt_setfont(FontType type, int size) {
#ifdef __EMSCRIPTEN__
	if (type == FONT_MINCHO) {
		if (!load_mincho_font())
			type = FONT_GOTHIC;
	}
#endif

	dt_spec.type = type;
	dt_spec.size = size;
}

/**
 * surface にカラー文字を描画。alphamap に256階調のアンチエイリアスされた
 * 文字を描き、pixelmap には、色情報を矩形で描く
 * 
 * @param sf: 描画する surface
 * @param x: 描画位置Ｘ座標
 * @param y: 描画位置Ｙ座標
 * @param buf: 描画文字列(SJIS)
 * @param r: 文字色赤
 * @param g: 文字色緑
 * @param b: 文字色青
 * @return: 実際に描画した幅
 */ 
int dt_drawtext_col(SDL_Surface *sf, int x, int y, char *buf, int r, int g, int b) {
	int ls_pct = font_get_user_letter_spacing();
	char *utf8 = toUTF8(buf);
	SDL_Color color = {r, g, b, 255};
	SDL_Surface *glyph = font_render_text(dt_spec, utf8, color, true);
	if (glyph == NULL) {
		free(utf8);
		return 0;
	}

	SDL_Rect rect = {x, y, glyph->w, glyph->h};
	SDL_SetSurfaceBlendMode(glyph,
		ls_pct < FONT_USER_LETTER_SPACING_DEFAULT ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
	sdl_BlitSurfaceClipped(glyph, NULL, sf, &rect);
	SDL_DestroySurface(glyph);

	int adv = rect.w;
	if (ls_pct < FONT_USER_LETTER_SPACING_DEFAULT)
		font_measure_text(dt_spec, utf8, -1, true, &adv, NULL);
	free(utf8);
	return adv;
}
