/*
 * qnt.c  extract QNT cg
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
 * @version 1.0     01/07/30 initial version
 * @version 1.1     01/08/10 fix alpha map extraction
 * @version 1.2     01/11/26 zlibの展開バッファが画像サイズよりも大きなものを
 *                           要求するときの workaround
 * @version 1.2     01/11/28 format version 1 に対応
 *                           *(top + 4) is  0 -> version 0
 *                           *(top + 4) is  1 -> version 1
 * @version 1.3     03/02/22 縦横奇数サイズ時にpixel/alphaともおかしかったのをfix
 *                           zlib展開バッファを縦横それぞれ1byteづつ多くとる
 *                           ようにした
*/
/* $Id: qnt.c,v 1.4 2003/04/22 16:34:28 chikama Exp $ */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <zlib.h>

#include "portab.h"
#include "LittleEndian.h"
#include "cg.h"
#include "qnt.h"
#include "system.h"

#define QNT_MIN_HEADER_SIZE 48u
#define QNT_MAX_DIM 32768
#define QNT_MAX_PIXELS (64u * 1024u * 1024u)

// QNT compressed data is arranged in 2x2 pixel blocks, so odd dimensions
// are decompressed through the next even width or height.
static bool qnt_zlibbuf_size(const qnt_header *qnt, size_t bytes_per_pixel, size_t *out) {
	if (qnt->width <= 0 || qnt->height <= 0 || qnt->width > QNT_MAX_DIM || qnt->height > QNT_MAX_DIM)
		return false;
	size_t width = ((size_t)qnt->width + 1u) & ~(size_t)1u;
	size_t height = ((size_t)qnt->height + 1u) & ~(size_t)1u;
	if (width > SIZE_MAX / height)
		return false;
	size_t pixels = width * height;
	if (pixels > QNT_MAX_PIXELS || pixels > SIZE_MAX / bytes_per_pixel)
		return false;
	size_t total = pixels * bytes_per_pixel;
	if (total > (size_t)ULONG_MAX)
		return false;
	*out = total;
	return true;
}

/*
  Get information from header

    b: raw data 
    qnt: acquired qnt information object
*/
static void extract_header(const uint8_t *b, qnt_header *qnt) {
	int rsv0 = LittleEndian_getDW(b, 4);
	if (rsv0 == 0) {
		qnt->hdr_size = 48;
		qnt->x0  = LittleEndian_getDW(b, 8);
		qnt->y0  = LittleEndian_getDW(b, 12);
		qnt->width  = LittleEndian_getDW(b, 16);
		qnt->height = LittleEndian_getDW(b, 20);
		qnt->bpp    = LittleEndian_getDW(b, 24);
		qnt->rsv    = LittleEndian_getDW(b, 28);
		qnt->pixel_size = LittleEndian_getDW(b, 32);
		qnt->alpha_size = LittleEndian_getDW(b, 36);
	} else {
		qnt->hdr_size = LittleEndian_getDW(b, 8);
		qnt->x0     = LittleEndian_getDW(b, 12);
		qnt->y0     = LittleEndian_getDW(b, 16);
		qnt->width  = LittleEndian_getDW(b, 20);
		qnt->height = LittleEndian_getDW(b, 24);
		qnt->bpp    = LittleEndian_getDW(b, 28);
		qnt->rsv    = LittleEndian_getDW(b, 32);
		qnt->pixel_size = LittleEndian_getDW(b, 36);
		qnt->alpha_size = LittleEndian_getDW(b, 40);
	}
}

/*
  Do extract qnt pixel image

    qnt: qnt header information
    pic: pixel to be stored
    b  : raw data (pointer to pixel)
*/
static bool extract_pixel(const qnt_header *qnt, uint8_t *pic, const uint8_t *b) {
	size_t expected_buf = 0;
	if (!qnt_zlibbuf_size(qnt, 3u, &expected_buf))
		return false;
	uLongf ucbuf = (uLongf)expected_buf;
	uint8_t *raw = calloc(expected_buf, 1);
	if (!raw)
		return false;

	if (Z_OK != uncompress(raw, &ucbuf, b, (uLong)qnt->pixel_size)) {
		WARNING("uncompress failed");
		free(raw);
		return false;
	}

	size_t w = (size_t)qnt->width;
	size_t h = (size_t)qnt->height;

	size_t j = 0;
	for (int i = 2; i >= 0; i--) {
		size_t y;
		for (y = 0; y + 1 < h; y += 2) {
			size_t x;
			for (x = 0; x + 1 < w; x += 2) {
				pic[( y     * w + x    ) * 3 + (size_t)i] = raw[j];
				pic[((y + 1)* w + x    ) * 3 + (size_t)i] = raw[j + 1];
				pic[( y     * w + x + 1) * 3 + (size_t)i] = raw[j + 2];
				pic[((y + 1)* w + x + 1) * 3 + (size_t)i] = raw[j + 3];
				j += 4;
			}
			if (x != w) {
				pic[( y     * w + x) * 3 + (size_t)i] = raw[j];
				pic[((y + 1)* w + x) * 3 + (size_t)i] = raw[j + 1];
				j += 4;
			}
		}
		if (y != h) {
			size_t x;
			for (x = 0; x + 1 < w; x += 2) {
				pic[(y * w + x    ) * 3 + (size_t)i] = raw[j];
				pic[(y * w + x + 1) * 3 + (size_t)i] = raw[j + 2];
				j += 4;
			}
			if (x != w) {
				pic[(y * w + x) * 3 + (size_t)i] = raw[j];
				j += 4;
			}
		}
	}

	if (w > 1) {
		for (size_t x = 1; x < w; x++) {
			pic[x * 3    ] = (uint8_t)(pic[(x - 1) * 3    ] - pic[x * 3    ]);
			pic[x * 3 + 1] = (uint8_t)(pic[(x - 1) * 3 + 1] - pic[x * 3 + 1]);
			pic[x * 3 + 2] = (uint8_t)(pic[(x - 1) * 3 + 2] - pic[x * 3 + 2]);
		}
	}

	if (h > 1) {
		for (size_t y = 1; y < h; y++) {
			pic[(y * w) * 3    ] = (uint8_t)(pic[((y - 1) * w) * 3    ] - pic[(y * w) * 3    ]);
			pic[(y * w) * 3 + 1] = (uint8_t)(pic[((y - 1) * w) * 3 + 1] - pic[(y * w) * 3 + 1]);
			pic[(y * w) * 3 + 2] = (uint8_t)(pic[((y - 1) * w) * 3 + 2] - pic[(y * w) * 3 + 2]);

			for (size_t x = 1; x < w; x++) {
				int px, py;
				py = pic[((y - 1) * w + x    ) * 3];
				px = pic[( y      * w + x - 1) * 3];
				pic[(y * w + x) * 3] = (uint8_t)(((py + px) >> 1) - pic[(y * w + x) * 3]);
				py = pic[((y - 1) * w + x    ) * 3 + 1];
				px = pic[( y      * w + x - 1) * 3 + 1];
				pic[(y * w + x) * 3 + 1] = (uint8_t)(((py + px) >> 1) - pic[(y * w + x) * 3 + 1]);
				py = pic[((y - 1) * w + x    ) * 3 + 2];
				px = pic[( y      * w + x - 1) * 3 + 2];
				pic[(y * w + x) * 3 + 2] = (uint8_t)(((py + px) >> 1) - pic[(y * w + x) * 3 + 2]);
			}
		}
	}

	free(raw);
	return true;
}

/*
  Do extract qnt alpha image

    qnt: qnt header information
    pic: pixel to be stored
    b  : raw data (pointer to alpha pixel)
*/
static bool extract_alpha(const qnt_header *qnt, uint8_t *pic, const uint8_t *b) {
	size_t expected_buf = 0;
	if (!qnt_zlibbuf_size(qnt, 1u, &expected_buf))
		return false;
	uLongf ucbuf = (uLongf)expected_buf;
	uint8_t *raw = calloc(expected_buf, 1);
	if (!raw)
		return false;

	if (Z_OK != uncompress(raw, &ucbuf, b, (uLong)qnt->alpha_size)) {
		WARNING("uncompress failed");
		free(raw);
		return false;
	}

	size_t w = (size_t)qnt->width;
	size_t h = (size_t)qnt->height;

	size_t i = 0;
	pic[0] = raw[i++];
	for (size_t x = 1; x < w; x++) {
		pic[x] = (uint8_t)(pic[x - 1] - raw[i]);
		i++;
	}
	if (w % 2) i++;

	if (h > 1) {
		for (size_t y = 1; y < h; y++) {
			pic[y * w] = (uint8_t)(pic[(y - 1) * w] - raw[i]);
			i++;
			for (size_t x = 1; x < w; x++) {
				int pax, pay;
				pax = pic[ y      * w + x - 1];
				pay = pic[(y - 1) * w + x    ];
				pic[y * w + x] = (uint8_t)(((pax + pay) >> 1) - raw[i]);
				i++;
			}
			if (w % 2) i++;
		}
	}

	free(raw);
	return true;
}

/*
  Check data is qnt format cg or not

    data: raw data (pointer to data top)
    size: byte length of data buffer

    return: true if data is qnt
*/
bool qnt_checkfmt_sized(uint8_t *data, size_t size) {
	if (!data || size < QNT_MIN_HEADER_SIZE) return false;
	if (data[0] != 'Q' || data[1] != 'N' || data[2] != 'T') return false;
	return true;
}

bool qnt_checkfmt(uint8_t *data) {
	return qnt_checkfmt_sized(data, SIZE_MAX);
}

/*
   Extract qnt header and pixel

     data: raw data (pointer to data top)
     size: byte length of data buffer

     return: extracted image data and information
*/
cgdata *qnt_extract_sized(uint8_t *data, size_t size) {
	if (!qnt_checkfmt_sized(data, size))
		return NULL;
	qnt_header qnt;
	extract_header(data, &qnt);

	size_t dummy_buf = 0;
	if (!qnt_zlibbuf_size(&qnt, 3u, &dummy_buf))
		return NULL;
	if (qnt.hdr_size < 44 || qnt.pixel_size <= 0 || qnt.alpha_size < 0)
		return NULL;
	size_t hdr_size = (size_t)qnt.hdr_size;
	size_t pixel_size = (size_t)qnt.pixel_size;
	size_t alpha_size = (size_t)qnt.alpha_size;
	if (size != SIZE_MAX) {
		if (hdr_size > size || pixel_size > size - hdr_size || alpha_size > size - hdr_size - pixel_size)
			return NULL;
	}

	size_t pixels = (size_t)qnt.width * (size_t)qnt.height;
	cgdata *cg = calloc(1, sizeof(cgdata));
	if (!cg)
		return NULL;

	cg->pic = calloc(pixels, 3u);
	if (!cg->pic || !extract_pixel(&qnt, cg->pic, data + hdr_size)) {
		cgdata_free(cg);
		return NULL;
	}

	if (alpha_size != 0) {
		cg->alpha = calloc(pixels, 1u);
		if (!cg->alpha || !extract_alpha(&qnt, (uint8_t *)cg->alpha, data + hdr_size + pixel_size)) {
			cgdata_free(cg);
			return NULL;
		}
	}

	cg->type   = ALCG_QNT;
	cg->x      = qnt.x0;
	cg->y      = qnt.y0;
	cg->width  = qnt.width;
	cg->height = qnt.height;
	cg->depth  = 24;
	cg->pal    = NULL;

	return cg;
}

cgdata *qnt_extract(uint8_t *data) {
	return qnt_extract_sized(data, SIZE_MAX);
}
