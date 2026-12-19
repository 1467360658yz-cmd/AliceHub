/*
 * pms.c  extract 8/16 bit PMS cg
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
 *  pms256.c
 *          0.00    97/11/06 初版
 *          0.01    97/11/13 ヘッダ情報の返しかたの変更
 *          0.01-01 97/11/27 記憶子の変更
 *          0.02    98/02/26 デバッグ完了
 *  pms64k.c
 *          0.00    97/11/06 初版
 *          0.01    97/11/13 ヘッダ情報の返しかたの変更
 *          0.02    98/02/26 デバッグ完了
 *          0.03    98/07/27 うそぷ〜。透明色の展開まずってた。
 * @version 1.1     00/09/17 rewrite for changeing interface
*/
/* $Id: pms.c,v 1.2 2000/11/25 18:31:49 chikama Exp $ */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "portab.h"
#include "LittleEndian.h"
#include "cg.h"
#include "pms.h"

#define PMS_MIN_HEADER_SIZE 44u
#define PMS_MAX_DIM 32768
#define PMS_MAX_PIXELS (64u * 1024u * 1024u)

/*
 * static methods
*/
static void extract_header(const uint8_t *b, pms_header *pms);
static void extract_8bit(const pms_header *pms, uint8_t *pic, const uint8_t *b, size_t b_len);
static void extract_16bit(const pms_header *pms, uint16_t *pic, const uint8_t *b, size_t b_len);

static bool pms_dims_valid(int w, int h, size_t elem_size, size_t *alloc_pixels_out) {
	if (w <= 0 || h <= 0 || w > PMS_MAX_DIM || h > PMS_MAX_DIM)
		return false;
	size_t aw = (size_t)w + 10u;
	size_t ah = (size_t)h + 10u;
	if (aw > SIZE_MAX / ah)
		return false;
	size_t pixels = aw * ah;
	if (pixels > PMS_MAX_PIXELS || (elem_size > 0 && pixels > SIZE_MAX / elem_size))
		return false;
	if (alloc_pixels_out)
		*alloc_pixels_out = pixels;
	return true;
}

/*
 * Get information from cg header
 *   b: raw data (pointer to header)
 *   pms: acquired pms information object
*/
static void extract_header(const uint8_t *b, pms_header *pms) {
	pms->pmsVer = LittleEndian_getW(b, 2);
	pms->pmsHdrSize = LittleEndian_getW(b, 4);
	pms->pmsBpp = b[6];
	pms->pmsBppS = b[7];
	pms->pmsSf = b[8];
	pms->pmsBf = LittleEndian_getW(b, 10);
	pms->pmsX0 = LittleEndian_getDW(b, 16);
	pms->pmsY0 = LittleEndian_getDW(b, 20);
	pms->pmsXW = LittleEndian_getDW(b, 24);
	pms->pmsYW = LittleEndian_getDW(b, 28);
	pms->pmsDp = LittleEndian_getDW(b, 32);
	pms->pmsPp = LittleEndian_getDW(b, 36);
	pms->pmsCp = LittleEndian_getDW(b, 40);
}

/*
 * Get palette from raw data
 *   b  : raw data (pointer to palette)
*/
static SDL_Color *getpal(const uint8_t *b) {
	SDL_Color *pal = malloc(sizeof(SDL_Color) * 256);
	if (!pal)
		return NULL;
	for (int i = 0; i < 256; i++) {
		pal[i].r = *b++;
		pal[i].g = *b++;
		pal[i].b = *b++;
		pal[i].a = 255;
	}
	return pal;
}

/*
 * Do extract 8bit pms image
 *   pms: pms header information
 *   pic: pixel to be stored
 *   b  : raw data (pointer to pixel)
 *   b_len: remaining bytes from b to end of input buffer
*/
static void extract_8bit(const pms_header *pms, uint8_t *pic, const uint8_t *b, size_t b_len) {
	size_t scanline = (size_t)pms->pmsXW;
	size_t height = (size_t)pms->pmsYW;
	size_t pos = 0;

	for (size_t y = 0; y < height; y++) {
		for (size_t x = 0; x < scanline; ) {
			if (pos >= b_len)
				return;
			size_t loc = y * scanline + x;
			size_t rem_x = scanline - x;
			uint8_t c0 = b[pos++];
			if (c0 <= 0xf7) {
				pic[loc] = c0;
				x++;
			} else if (c0 == 0xff) {
				if (pos >= b_len)
					return;
				size_t l = (size_t)b[pos++] + 3u;
				if (l > rem_x)
					l = rem_x;
				if (loc >= scanline) {
					memcpy(pic + loc, pic + loc - scanline, l);
				} else {
					memset(pic + loc, 0, l);
				}
				x += l;
			} else if (c0 == 0xfe) {
				if (pos >= b_len)
					return;
				size_t l = (size_t)b[pos++] + 3u;
				if (l > rem_x)
					l = rem_x;
				if (loc >= scanline * 2u) {
					memcpy(pic + loc, pic + loc - scanline * 2u, l);
				} else {
					memset(pic + loc, 0, l);
				}
				x += l;
			} else if (c0 == 0xfd) {
				if (b_len - pos < 2u)
					return;
				size_t l = (size_t)b[pos++] + 4u;
				uint8_t val = b[pos++];
				if (l > rem_x)
					l = rem_x;
				memset(pic + loc, val, l);
				x += l;
			} else if (c0 == 0xfc) {
				if (b_len - pos < 3u)
					return;
				size_t l = ((size_t)b[pos++] + 3u) * 2u;
				uint8_t v0 = b[pos++];
				uint8_t v1 = b[pos++];
				if (l > rem_x)
					l = rem_x;
				for (size_t i = 0; i < l; i++) {
					pic[loc + i] = (i & 1u) ? v1 : v0;
				}
				x += l;
			} else {
				if (pos >= b_len)
					return;
				pic[loc] = b[pos++];
				x++;
			}
		}
	}
}

/*
 * Do extract 16bit pms image
 *   pms: pms header information
 *   pic: pixel to be stored
 *   b  : raw data (pointer to pixel)
 *   b_len: remaining bytes from b to end of input buffer
*/
static void extract_16bit(const pms_header *pms, uint16_t *pic, const uint8_t *b, size_t b_len) {
	size_t scanline = (size_t)pms->pmsXW;
	size_t height = (size_t)pms->pmsYW;
	size_t total_pixels = scanline * height;
	size_t pos = 0;

	for (size_t y = 0; y < height; y++) {
		for (size_t x = 0; x < scanline; ) {
			if (pos >= b_len)
				return;
			size_t loc = y * scanline + x;
			size_t rem_x = scanline - x;
			uint8_t c0 = b[pos++];
			if (c0 <= 0xf7) {
				if (pos >= b_len)
					return;
				uint8_t c1 = b[pos++];
				pic[loc] = (uint16_t)(c0 | ((uint16_t)c1 << 8));
				x++;
			} else if (c0 == 0xff) {
				if (pos >= b_len)
					return;
				size_t l = (size_t)b[pos++] + 2u;
				if (l > rem_x)
					l = rem_x;
				if (loc >= scanline) {
					for (size_t i = 0; i < l; i++)
						pic[loc + i] = pic[loc + i - scanline];
				} else {
					memset(pic + loc, 0, l * sizeof(uint16_t));
				}
				x += l;
			} else if (c0 == 0xfe) {
				if (pos >= b_len)
					return;
				size_t l = (size_t)b[pos++] + 2u;
				if (l > rem_x)
					l = rem_x;
				if (loc >= scanline * 2u) {
					for (size_t i = 0; i < l; i++)
						pic[loc + i] = pic[loc + i - scanline * 2u];
				} else {
					memset(pic + loc, 0, l * sizeof(uint16_t));
				}
				x += l;
			} else if (c0 == 0xfd) {
				if (b_len - pos < 3u)
					return;
				size_t l = (size_t)b[pos++] + 3u;
				uint8_t lo = b[pos++];
				uint8_t hi = b[pos++];
				uint16_t pc0 = (uint16_t)(lo | ((uint16_t)hi << 8));
				if (l > rem_x)
					l = rem_x;
				for (size_t i = 0; i < l; i++)
					pic[loc + i] = pc0;
				x += l;
			} else if (c0 == 0xfc) {
				if (b_len - pos < 5u)
					return;
				size_t l = ((size_t)b[pos++] + 2u) * 2u;
				uint8_t lo0 = b[pos++];
				uint8_t hi0 = b[pos++];
				uint16_t pc0 = (uint16_t)(lo0 | ((uint16_t)hi0 << 8));
				uint8_t lo1 = b[pos++];
				uint8_t hi1 = b[pos++];
				uint16_t pc1 = (uint16_t)(lo1 | ((uint16_t)hi1 << 8));
				if (l > rem_x)
					l = rem_x;
				for (size_t i = 0; i < l; i++)
					pic[loc + i] = (i & 1u) ? pc1 : pc0;
				x += l;
			} else if (c0 == 0xfb) {
				pic[loc] = (loc >= scanline + 1u) ? pic[loc - scanline - 1u] : 0;
				x++;
			} else if (c0 == 0xfa) {
				pic[loc] = (loc >= scanline && (loc - scanline + 1u) < total_pixels)
					? pic[loc - scanline + 1u] : 0;
				x++;
			} else if (c0 == 0xf9) {
				if (b_len - pos < 2u)
					return;
				size_t raw_l = (size_t)b[pos++] + 1u;
				if (b_len - pos < 1u + raw_l)
					return;
				uint8_t hi = b[pos++];
				uint16_t pc0 = (uint16_t)(((hi & 0xe0u) << 8) + ((hi & 0x18u) << 6) + ((hi & 0x07u) << 2));
				size_t l = raw_l > rem_x ? rem_x : raw_l;
				for (size_t i = 0; i < l; i++) {
					uint8_t lo = b[pos + i];
					uint16_t pc1 = (uint16_t)(((lo & 0xc0u) << 5) + ((lo & 0x3cu) << 3) + (lo & 0x03u));
					pic[loc + i] = (i == 0) ? (uint16_t)(pc0 + pc1) : (uint16_t)(pc0 | pc1);
				}
				pos += raw_l;
				x += l;
			} else {
				if (b_len - pos < 2u)
					return;
				uint8_t lo = b[pos++];
				uint8_t hi = b[pos++];
				pic[loc] = (uint16_t)(lo | ((uint16_t)hi << 8));
				x++;
			}
		}
	}
}

/*
 * Check data is 8bit pms format cg or not
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: true if data is pms
*/
bool pms256_checkfmt_sized(uint8_t *data, size_t size) {
	int x, y, w, h;

	if (!data || size < PMS_MIN_HEADER_SIZE) return false;
	if (data[0] != 0x50 || data[1] != 0x4d) return false;
	if (data[6] != 8) return false;

	x = LittleEndian_getDW(data, 16);
	y = LittleEndian_getDW(data, 20);
	w = LittleEndian_getDW(data, 24);
	h = LittleEndian_getDW(data, 28);

	if (x < 0 || y < 0 || !pms_dims_valid(w, h, sizeof(uint8_t), NULL)) return false;

	return true;
}

bool pms256_checkfmt(uint8_t *data) {
	return pms256_checkfmt_sized(data, SIZE_MAX);
}

/*
 * Extract 8bit pms, header, palette and pixel
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: extracted image data and information
*/
cgdata *pms256_extract_sized(uint8_t *data, size_t size) {
	if (!pms256_checkfmt_sized(data, size))
		return NULL;
	pms_header pms;
	extract_header(data, &pms);

	size_t alloc_pixels = 0;
	if (!pms_dims_valid(pms.pmsXW, pms.pmsYW, sizeof(uint8_t), &alloc_pixels))
		return NULL;
	if (pms.pmsPp < 0 || pms.pmsDp < 0)
		return NULL;
	size_t pp = (size_t)pms.pmsPp;
	size_t dp = (size_t)pms.pmsDp;
	if (size != SIZE_MAX) {
		if (pp > size || size - pp < 256u * 3u || dp > size)
			return NULL;
	}

	cgdata *cg = calloc(1, sizeof(cgdata));
	if (!cg)
		return NULL;

	cg->pal = getpal(data + pp);
	/* +10: margin for broken cg */
	cg->pic = calloc(alloc_pixels, sizeof(uint8_t));
	if (!cg->pal || !cg->pic) {
		cgdata_free(cg);
		return NULL;
	}
	size_t dp_len = (size == SIZE_MAX) ? SIZE_MAX : (size - dp);
	extract_8bit(&pms, cg->pic, data + dp, dp_len);

	cg->type = ALCG_PMS8;
	cg->x = pms.pmsX0;
	cg->y = pms.pmsY0;
	cg->width  = pms.pmsXW;
	cg->height = pms.pmsYW;
	cg->depth = 8;
	cg->pms_bank = pms.pmsBf;
	cg->alpha = NULL;

	return cg;
}

cgdata *pms256_extract(uint8_t *data) {
	return pms256_extract_sized(data, SIZE_MAX);
}

/*
 * Check data is 16bit pms format cg or not
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: true if data is pms
*/
bool pms64k_checkfmt_sized(uint8_t *data, size_t size) {
	int x, y, w, h;

	if (!data || size < PMS_MIN_HEADER_SIZE) return false;
	if (data[0] != 0x50 || data[1] != 0x4d) return false;
	if (data[6] != 16) return false;

	x = LittleEndian_getDW(data, 16);
	y = LittleEndian_getDW(data, 20);
	w = LittleEndian_getDW(data, 24);
	h = LittleEndian_getDW(data, 28);

	if (x < 0 || y < 0 || !pms_dims_valid(w, h, sizeof(uint16_t), NULL)) return false;

	return true;
}

bool pms64k_checkfmt(uint8_t *data) {
	return pms64k_checkfmt_sized(data, SIZE_MAX);
}

/*
 * Extract 16bit pms, header, palette and pixel
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: extracted image data and information
*/
cgdata *pms64k_extract_sized(uint8_t *data, size_t size) {
	if (!pms64k_checkfmt_sized(data, size))
		return NULL;
	pms_header pms;
	extract_header(data, &pms);

	size_t alloc_pixels = 0;
	if (!pms_dims_valid(pms.pmsXW, pms.pmsYW, sizeof(uint16_t), &alloc_pixels))
		return NULL;
	if (pms.pmsDp < 0 || pms.pmsPp < 0)
		return NULL;
	size_t dp = (size_t)pms.pmsDp;
	size_t pp = (size_t)pms.pmsPp;
	if (size != SIZE_MAX) {
		if (dp > size || (pp != 0 && pp > size))
			return NULL;
	}

	cgdata *cg = calloc(1, sizeof(cgdata));
	if (!cg)
		return NULL;

	/* +10: margin for broken cg */
	cg->pic = (uint8_t *)calloc(alloc_pixels, sizeof(uint16_t));
	if (!cg->pic) {
		cgdata_free(cg);
		return NULL;
	}
	size_t dp_len = (size == SIZE_MAX) ? SIZE_MAX : (size - dp);
	extract_16bit(&pms, (uint16_t *)cg->pic, data + dp, dp_len);

	cg->alpha = NULL;
	if (pp != 0) {
		cg->alpha = calloc(alloc_pixels, sizeof(uint8_t));
		if (!cg->alpha) {
			cgdata_free(cg);
			return NULL;
		}
		size_t pp_len = (size == SIZE_MAX) ? SIZE_MAX : (size - pp);
		extract_8bit(&pms, cg->alpha, data + pp, pp_len);
	}

	cg->type = ALCG_PMS16;
	cg->x = pms.pmsX0;
	cg->y = pms.pmsY0;
	cg->width  = pms.pmsXW;
	cg->height = pms.pmsYW;
	cg->depth = 16;
	cg->pal = NULL;

	return cg;
}

cgdata *pms64k_extract(uint8_t *data) {
	return pms64k_extract_sized(data, SIZE_MAX);
}
