/*
 * bmp.c  extract 8/24 bit BMP cg
 *
 * Copyright (C) 1999 TAJIRI,Yasuhiro <tajiri@wizard.elec.waseda.ac.jp>
 * rewrited      2000 CHIKAMA Masaki   <masaki-c@is.aist-nara.ac.jp>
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
 *          0.00    99/01/04 初版
 *          0.01    99/01/20 パレットを読み込む際のrgbの並びを直した
 * @version 1.1     00/09/17 rewrite for changing interface
 *
*/
/* $Id: bmp.c,v 1.3 2000/11/25 13:08:59 chikama Exp $ */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "portab.h"
#include "LittleEndian.h"
#include "cg.h"
#include "bmp.h"

#define BMP_MIN_HEADER_SIZE 54u
#define BMP_MAX_DIM 32768
#define BMP_MAX_PIXELS (64u * 1024u * 1024u)

/*
 * static methods
*/
static void extract_header(const uint8_t *b, bmp_header *bmp);
static void extract_8bit(const bmp_header *bmp, uint8_t *pic, const uint8_t *b, size_t row_stride);
static void extract_24bit(const bmp_header *bmp, uint16_t *pic, const uint8_t *b, size_t row_stride);

static bool bmp_dims_and_stride(int w, int h, unsigned bpp, size_t elem_size,
		size_t *row_stride_out, size_t *pixel_bytes_out, size_t *alloc_pixels_out) {
	if (w <= 0 || h <= 0 || w > BMP_MAX_DIM || h > BMP_MAX_DIM)
		return false;
	size_t aw = (size_t)w + 10u;
	size_t ah = (size_t)h + 10u;
	if (aw > SIZE_MAX / ah)
		return false;
	size_t alloc_pixels = aw * ah;
	if (alloc_pixels > BMP_MAX_PIXELS || (elem_size > 0 && alloc_pixels > SIZE_MAX / elem_size))
		return false;
	size_t row_stride = (((size_t)w * (size_t)bpp) + 31u) / 32u * 4u;
	if (row_stride == 0 || row_stride > SIZE_MAX / (size_t)h)
		return false;
	if (row_stride_out)
		*row_stride_out = row_stride;
	if (pixel_bytes_out)
		*pixel_bytes_out = row_stride * (size_t)h;
	if (alloc_pixels_out)
		*alloc_pixels_out = alloc_pixels;
	return true;
}

/*
 * Get information from cg header
 *   b: raw data (pointer to header)
 *   bmp: acquired bmp information object
*/
static void extract_header(const uint8_t *b, bmp_header *bmp) {
	uint32_t info_size = (uint32_t)LittleEndian_getDW(b, 14);

	bmp->bmpSize    = LittleEndian_getDW(b, 2);
	/*data[4]-data[7]reserv*/
	bmp->bmpDp      = LittleEndian_getDW(b, 10);
	bmp->bmpXW      = LittleEndian_getDW(b, 18);
	bmp->bmpYW      = LittleEndian_getDW(b, 22);
	bmp->bmpBpp     = LittleEndian_getW(b, 28);
	bmp->bmpCp      = LittleEndian_getDW(b, 30);
	bmp->bmpImgSize = LittleEndian_getDW(b, 34);
	bmp->bmpPp      = (bmp->bmpBpp == 24) ? 0 :
		(info_size <= (uint32_t)(INT_MAX - 14) ? (int)(14u + info_size) : -1);
	bmp->bmpTp      = info_size == 12u ? BMP_OS2 : BMP_WIN;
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
		pal[i].b = *b++;
		pal[i].g = *b++;
		pal[i].r = *b++;
		b++; // RGBQUAD reserved byte
		pal[i].a = 255;
	}
	return pal;
}

/*
 * Do extract 8bit bmp image
 *   bmp: bmp header information
 *   pic: pixel to be stored
 *   b  : raw data (pointer to pixel)
 *   row_stride: 4-byte aligned bytes per scanline
*/
static void extract_8bit(const bmp_header *bmp, uint8_t *pic, const uint8_t *b, size_t row_stride) {
	size_t w = (size_t)bmp->bmpXW;
	size_t h = (size_t)bmp->bmpYW;
	size_t pos = row_stride * h; /* 最上行の位置 */

	for (size_t i = 0; i < h; i++) {
		pos -= row_stride;
		memcpy(pic, b + pos, w);
		pic += w;
	}
}

/*
 * Do extract 24bit bmp image
 *   bmp: bmp header information
 *   pic: pixel to be stored (16 bit converted)
 *   b  : raw data (pointer to pixel)
 *   row_stride: 4-byte aligned bytes per scanline
*/
static void extract_24bit(const bmp_header *bmp, uint16_t *pic, const uint8_t *b, size_t row_stride) {
	size_t w = (size_t)bmp->bmpXW;
	size_t h = (size_t)bmp->bmpYW;
	size_t pos = row_stride * h; /* 最上行の位置 */

	for (size_t i = 0; i < h; i++) {
		pos -= row_stride;
		const uint8_t *p = b + pos;

		for (size_t j = 0; j < w; j++) {
			uint16_t blue = *p++;
			uint16_t green = *p++;
			uint16_t red = *p++;
			red >>= 3;
			green >>= 2;
			blue >>= 3;
			*pic = (uint16_t)((red << 11) | (green << 5) | blue);
			/* 本当はPIX24なんだろうけど、その後表示する関数ないし、
			   とりあえず。
			   *pic = PIX16(r,g,b);
			   */
			pic++;
		}
	}
}

/*
 * Check data is 8bit bmp format cg or not
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: true if data is bmp
*/
bool bmp256_checkfmt_sized(uint8_t *data, size_t size) {
	int w, h, bpp;
	if (!data || size < BMP_MIN_HEADER_SIZE) return false;
	if (data[0] != 'B' || data[1] != 'M') return false;

	w = LittleEndian_getDW(data, 18);
	h = LittleEndian_getDW(data, 22);
	bpp = LittleEndian_getW(data, 28);

	if (bpp != 8) return false;
	if (!bmp_dims_and_stride(w, h, 8u, sizeof(uint8_t), NULL, NULL, NULL)) return false;

	return true;
}

bool bmp256_checkfmt(uint8_t *data) {
	return bmp256_checkfmt_sized(data, SIZE_MAX);
}

/*
 * Extract 8bit bmp, header, palette and pixel
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: extracted image data and information
*/
cgdata *bmp256_extract_sized(uint8_t *data, size_t size) {
	if (!bmp256_checkfmt_sized(data, size))
		return NULL;
	bmp_header bmp;
	extract_header(data, &bmp);

	size_t row_stride = 0, pixel_bytes = 0, alloc_pixels = 0;
	if (!bmp_dims_and_stride(bmp.bmpXW, bmp.bmpYW, 8u, sizeof(uint8_t),
			&row_stride, &pixel_bytes, &alloc_pixels))
		return NULL;
	if (bmp.bmpPp < 0 || bmp.bmpDp < 0)
		return NULL;
	size_t pp = (size_t)bmp.bmpPp;
	size_t dp = (size_t)bmp.bmpDp;
	if (size != SIZE_MAX) {
		if (pp > size || size - pp < 1024u)
			return NULL;
		if (dp > size || size - dp < pixel_bytes)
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
	extract_8bit(&bmp, cg->pic, data + dp, row_stride);

	cg->type = ALCG_BMP8;
	cg->x = 0;
	cg->y = 0;
	cg->width  = bmp.bmpXW;
	cg->height = bmp.bmpYW;
	cg->depth = 8;
	cg->alpha  = NULL;

	return cg;
}

cgdata *bmp256_extract(uint8_t *data) {
	return bmp256_extract_sized(data, SIZE_MAX);
}

/*
 * Check data is 24bit bmp format cg or not
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: true if data is bmp
*/
bool bmp16m_checkfmt_sized(uint8_t *data, size_t size) {
	int w, h, bpp;

	if (!data || size < BMP_MIN_HEADER_SIZE) return false;
	if (data[0] != 'B' || data[1] != 'M') return false;

	w = LittleEndian_getDW(data, 18);
	h = LittleEndian_getDW(data, 22);
	bpp = LittleEndian_getW(data, 28);

	if (bpp != 24) return false;
	if (!bmp_dims_and_stride(w, h, 24u, sizeof(uint16_t), NULL, NULL, NULL)) return false;

	return true;
}

bool bmp16m_checkfmt(uint8_t *data) {
	return bmp16m_checkfmt_sized(data, SIZE_MAX);
}

/*
 * Extract 24bit bmp, header, palette and pixel
 *   data: raw data (pointer to data top)
 *   size: byte length of data buffer
 *   return: extracted image data and information
*/
cgdata *bmp16m_extract_sized(uint8_t *data, size_t size) {
	if (!bmp16m_checkfmt_sized(data, size))
		return NULL;
	bmp_header bmp;
	extract_header(data, &bmp);

	size_t row_stride = 0, pixel_bytes = 0, alloc_pixels = 0;
	if (!bmp_dims_and_stride(bmp.bmpXW, bmp.bmpYW, 24u, sizeof(uint16_t),
			&row_stride, &pixel_bytes, &alloc_pixels))
		return NULL;
	if (bmp.bmpDp < 0)
		return NULL;
	size_t dp = (size_t)bmp.bmpDp;
	if (size != SIZE_MAX) {
		if (dp > size || size - dp < pixel_bytes)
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
	extract_24bit(&bmp, (uint16_t *)cg->pic, data + dp, row_stride);

	cg->type = ALCG_BMP24;
	cg->x = 0;
	cg->y = 0;
	cg->width  = bmp.bmpXW;
	cg->height = bmp.bmpYW;
	cg->depth = 16;
	cg->alpha = NULL;
	cg->pal   = NULL;

	return cg;
}

cgdata *bmp16m_extract(uint8_t *data) {
	return bmp16m_extract_sized(data, SIZE_MAX);
}
