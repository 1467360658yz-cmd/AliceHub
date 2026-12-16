/*
 * qnt.c  extract QNT cg
 *
 * Copyright (C) 1997-1998 Masaki Chikama (Wren) <chikama@kasumi.ipl.mech.nagoya-u.ac.jp>
 *               1998-                           <masaki-c@is.aist-nara.ac.jp>
 *               2019-2020 Nunuhara Cabbage      <nunuhara@haniwa.technology>
 *               2020      <KichikuouChrome@gmail.com>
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
 */

#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include "little_endian.h"
#include "system4.h"
#include "system4/cg.h"
#include "system4/qnt.h"
#include "system4/zlib.h"

/*
 * Get information from header
 *
 *   b: raw data
 *
 *   return: acquired qnt information object
 */
void qnt_extract_header(const uint8_t *b, struct qnt_header *qnt)
{
	int rsv0;

	rsv0 = LittleEndian_getDW(b, 4);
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
	if (qnt->bpp != 24)
		WARNING("Unsupported bits-per-pixel: %d", qnt->bpp);
}

/*
 * Do extract qnt pixel image
 *
 *   qnt: qnt header information
 *   pic: pixel to be stored
 *   b  : raw data (pointer to pixel)
 */
static bool qnt_header_valid(const struct qnt_header *qnt)
{
	if (qnt->width <= 0 || qnt->height <= 0 || qnt->width > 32768 || qnt->height > 32768) {
		WARNING("Invalid QNT dimensions: %dx%d", qnt->width, qnt->height);
		return false;
	}
	if (qnt->hdr_size < 44 || qnt->pixel_size < 0 || qnt->alpha_size < 0) {
		WARNING("Invalid QNT header sizes");
		return false;
	}
	return true;
}

static bool extract_pixel_rgba(struct qnt_header *qnt, uint8_t *rgba, const uint8_t *b, bool fill_opaque_alpha)
{
	size_t w = (size_t)qnt->width;
	size_t h = (size_t)qnt->height;
	size_t pw = (w + 1) & ~(size_t)1;
	size_t ph = (h + 1) & ~(size_t)1;
	size_t plane_size = pw * ph;
	size_t ucbuf = plane_size * 3;
	uint8_t *raw = xmalloc(ucbuf);

	if (!zlib_decompress_exact(raw, ucbuf, b, (size_t)qnt->pixel_size)) {
		WARNING("uncompress failed\n");
		free(raw);
		return false;
	}

	const uint8_t *raw_b = raw;
	const uint8_t *raw_g = raw + plane_size;
	const uint8_t *raw_r = raw + plane_size * 2;
	size_t row_stride = w * 4;
	size_t j = 0;
	size_t y = 0;
	for (y = 0; y + 1 < h; y += 2) {
		uint8_t *row0 = rgba + y * row_stride;
		uint8_t *row1 = row0 + row_stride;
		size_t x = 0;
		for (x = 0; x + 1 < w; x += 2) {
			size_t off0 = x * 4;
			size_t off1 = off0 + 4;
			row0[off0    ] = raw_r[j];
			row0[off0 + 1] = raw_g[j];
			row0[off0 + 2] = raw_b[j];
			row1[off0    ] = raw_r[j + 1];
			row1[off0 + 1] = raw_g[j + 1];
			row1[off0 + 2] = raw_b[j + 1];
			row0[off1    ] = raw_r[j + 2];
			row0[off1 + 1] = raw_g[j + 2];
			row0[off1 + 2] = raw_b[j + 2];
			row1[off1    ] = raw_r[j + 3];
			row1[off1 + 1] = raw_g[j + 3];
			row1[off1 + 2] = raw_b[j + 3];
			if (fill_opaque_alpha) {
				row0[off0 + 3] = 0xFF;
				row1[off0 + 3] = 0xFF;
				row0[off1 + 3] = 0xFF;
				row1[off1 + 3] = 0xFF;
			}
			j += 4;
		}
		if (x != w) {
			size_t off0 = x * 4;
			row0[off0    ] = raw_r[j];
			row0[off0 + 1] = raw_g[j];
			row0[off0 + 2] = raw_b[j];
			row1[off0    ] = raw_r[j + 1];
			row1[off0 + 1] = raw_g[j + 1];
			row1[off0 + 2] = raw_b[j + 1];
			if (fill_opaque_alpha) {
				row0[off0 + 3] = 0xFF;
				row1[off0 + 3] = 0xFF;
			}
			j += 4;
		}
	}
	if (y != h) {
		uint8_t *row0 = rgba + y * row_stride;
		size_t x = 0;
		for (x = 0; x + 1 < w; x += 2) {
			size_t off0 = x * 4;
			size_t off1 = off0 + 4;
			row0[off0    ] = raw_r[j];
			row0[off0 + 1] = raw_g[j];
			row0[off0 + 2] = raw_b[j];
			row0[off1    ] = raw_r[j + 2];
			row0[off1 + 1] = raw_g[j + 2];
			row0[off1 + 2] = raw_b[j + 2];
			if (fill_opaque_alpha) {
				row0[off0 + 3] = 0xFF;
				row0[off1 + 3] = 0xFF;
			}
			j += 4;
		}
		if (x != w) {
			size_t off0 = x * 4;
			row0[off0    ] = raw_r[j];
			row0[off0 + 1] = raw_g[j];
			row0[off0 + 2] = raw_b[j];
			if (fill_opaque_alpha)
				row0[off0 + 3] = 0xFF;
			j += 4;
		}
	}

	if (w > 1) {
		for (size_t x = 1; x < w; x++) {
			size_t off = x * 4;
			size_t left = off - 4;
			rgba[off    ] = (uint8_t)(rgba[left    ] - rgba[off    ]);
			rgba[off + 1] = (uint8_t)(rgba[left + 1] - rgba[off + 1]);
			rgba[off + 2] = (uint8_t)(rgba[left + 2] - rgba[off + 2]);
		}
	}

	if (h > 1) {
		for (y = 1; y < h; y++) {
			uint8_t *prev = rgba + (y - 1) * row_stride;
			uint8_t *curr = prev + row_stride;
			curr[0] = (uint8_t)(prev[0] - curr[0]);
			curr[1] = (uint8_t)(prev[1] - curr[1]);
			curr[2] = (uint8_t)(prev[2] - curr[2]);

			for (size_t x = 1; x < w; x++) {
				size_t off = x * 4;
				size_t left = off - 4;
				curr[off    ] = (uint8_t)((((int)prev[off    ] + (int)curr[left    ]) >> 1) - (int)curr[off    ]);
				curr[off + 1] = (uint8_t)((((int)prev[off + 1] + (int)curr[left + 1]) >> 1) - (int)curr[off + 1]);
				curr[off + 2] = (uint8_t)((((int)prev[off + 2] + (int)curr[left + 2]) >> 1) - (int)curr[off + 2]);
			}
		}
	}

	free(raw);
	return true;
}

/*
 * Do extract qnt alpha image directly into RGBA buffer alpha channel
 *
 *   qnt : qnt header information
 *   rgba: RGBA pixel buffer to store alpha channel at offset +3
 *   b   : raw data (pointer to alpha pixel)
 */
static bool extract_alpha_rgba(struct qnt_header *qnt, uint8_t *rgba, const uint8_t *b)
{
	size_t w = (size_t)qnt->width;
	size_t h = (size_t)qnt->height;
	size_t ucbuf = ((w + 1) & ~(size_t)1) * ((h + 1) & ~(size_t)1);
	uint8_t *raw = xmalloc(ucbuf);
	size_t actual_size;

	// ALDExplorer pads alpha data to even width, but not even height.
	size_t required_size = ((w + 1) & ~(size_t)1) * h;
	if (!zlib_decompress(raw, ucbuf, b, (size_t)qnt->alpha_size, &actual_size)
			|| actual_size < required_size) {
		WARNING("uncompress failed\n");
		free(raw);
		return false;
	}

	size_t row_stride = w * 4;
	rgba[3] = raw[0];
	size_t i = 1;
	for (size_t x = 1; x < w; x++) {
		rgba[x * 4 + 3] = (uint8_t)(rgba[(x - 1) * 4 + 3] - raw[i]);
		i++;
	}
	if (w % 2)
		i++;

	if (h > 1) {
		for (size_t y = 1; y < h; y++) {
			uint8_t *prev = rgba + (y - 1) * row_stride;
			uint8_t *curr = prev + row_stride;
			curr[3] = (uint8_t)(prev[3] - raw[i]);
			i++;
			for (size_t x = 1; x < w; x++) {
				int pax = curr[(x - 1) * 4 + 3];
				int pay = prev[x * 4 + 3];
				curr[x * 4 + 3] = (uint8_t)(((pax + pay) >> 1) - raw[i]);
				i++;
			}
			if (w % 2)
				i++;
		}
	}

	free(raw);
	return true;
}

/*
 * Check data is qnt format cg or not
 *
 *   data: raw data (pointer to data top)
 *
 *   return: true if data is qnt
 */
bool qnt_checkfmt(const uint8_t *data)
{
	if (!data || data[0] != 'Q' || data[1] != 'N' || data[2] != 'T') return false;
	return true;
}

static void qnt_init_metrics(struct qnt_header *qnt, struct cg_metrics *dst)
{
	dst->x = qnt->x0;
	dst->y = qnt->y0;
	dst->w = qnt->width;
	dst->h = qnt->height;
	dst->bpp = qnt->bpp;
	dst->has_pixel = qnt->pixel_size > 0;
	dst->has_alpha = qnt->alpha_size > 0;
	dst->pixel_pitch = qnt->width * (qnt->bpp / 8);
	dst->alpha_pitch = 1;
}

bool qnt_get_metrics_sized(const uint8_t *data, size_t size, struct cg_metrics *dst)
{
	if (!data || size < 44)
		return false;
	struct qnt_header qnt;
	qnt_extract_header(data, &qnt);
	if (!qnt_header_valid(&qnt))
		return false;
	if ((size_t)qnt.hdr_size > size)
		return false;
	qnt_init_metrics(&qnt, dst);
	return true;
}

bool qnt_get_metrics(const uint8_t *data, struct cg_metrics *dst)
{
	if (!data)
		return false;
	struct qnt_header qnt;
	qnt_extract_header(data, &qnt);
	if (!qnt_header_valid(&qnt))
		return false;
	qnt_init_metrics(&qnt, dst);
	return true;
}

/*
 * Extract qnt header and pixel
 *
 *   data: raw data (pointer to data top)
 *
 *   return: extracted image data and information
*/
void qnt_extract_sized(const uint8_t *data, size_t size, struct cg *cg)
{
	if (!data || size < 44)
		return;
	struct qnt_header qnt;
	qnt_extract_header(data, &qnt);
	if (!qnt_header_valid(&qnt))
		return;
	if ((size_t)qnt.hdr_size > size ||
	    (size_t)qnt.pixel_size > size - (size_t)qnt.hdr_size ||
	    (size_t)qnt.alpha_size > size - (size_t)qnt.hdr_size - (size_t)qnt.pixel_size) {
		WARNING("QNT data truncated");
		return;
	}
	qnt_init_metrics(&qnt, &cg->metrics);

	size_t nr_pixels = (size_t)qnt.width * (size_t)qnt.height;
	uint8_t *rgba = qnt.pixel_size ? xmalloc(nr_pixels * 4) : xcalloc(nr_pixels, 4);
	if (qnt.pixel_size) {
		if (!extract_pixel_rgba(&qnt, rgba, data + qnt.hdr_size, qnt.alpha_size == 0)) {
			free(rgba);
			return;
		}
	}

	if (qnt.alpha_size) {
		if (!extract_alpha_rgba(&qnt, rgba, data + (size_t)qnt.hdr_size + (size_t)qnt.pixel_size)) {
			free(rgba);
			return;
		}
	} else if (!qnt.pixel_size) {
		// FIXME: Some CGs don't display correctly unless we add an alpha channel here.
		//        Not sure why. It seems to affect some but not all alpha-less CGs.
		//        E.g. CG#90 (and similar) from the Rance 2 digest version.
		for (size_t p = 0; p < nr_pixels; p++)
			rgba[p * 4 + 3] = 0xFF;
	}

	cg->type = ALCG_QNT;
	cg->pixels = rgba;
}

void qnt_extract(const uint8_t *data, struct cg *cg)
{
	qnt_extract_sized(data, SIZE_MAX, cg);
}

/*
 * QNT encoder adapted from xsys35c
 * (github.com/kichikuou/xsys35c)
 */

static void fputdw(uint32_t n, FILE *fp) {
	fputc(n, fp);
	fputc(n >> 8, fp);
	fputc(n >> 16, fp);
	fputc(n >> 24, fp);
}

static void qnt_write_header(struct qnt_header *qnt, FILE *fp) {
	fputc('Q', fp);
	fputc('N', fp);
	fputc('T', fp);
	fputc('\0', fp);
	fputdw(1, fp);
	fputdw(qnt->hdr_size, fp);
	fputdw(qnt->x0, fp);
	fputdw(qnt->y0, fp);
	fputdw(qnt->width, fp);
	fputdw(qnt->height, fp);
	fputdw(qnt->bpp, fp);
	fputdw(qnt->rsv, fp);
	fputdw(qnt->pixel_size, fp);
	fputdw(qnt->alpha_size, fp);
	for (int i = 44; i < qnt->hdr_size; i++)
		fputc(0, fp);
}

static uint8_t *encode_pixels(struct qnt_header *qnt, uint8_t **rows) {
	size_t width = (size_t)((qnt->width + 1) & ~1);
	size_t height = (size_t)((qnt->height + 1) & ~1);

	const size_t bufsize = width * height * 3;
	uint8_t *buf = xmalloc(bufsize);
	uint8_t *p = buf;
	for (int c = 2; c >= 0; c--) {
		for (size_t y = 0; y < height; y += 2) {
			for (size_t x = 0; x < width; x += 2) {
				*p++ = rows[y  ][ x   *4 + c];
				*p++ = rows[y+1][ x   *4 + c];
				*p++ = rows[y  ][(x+1)*4 + c];
				*p++ = rows[y+1][(x+1)*4 + c];
			}
		}
	}
	assert(p == buf + bufsize);

	size_t destsize = zlib_compress_bound(bufsize);
	uint8_t *compressed = xmalloc(destsize);
	destsize = zlib_compress(compressed, destsize, buf, bufsize,
			ZLIB_BEST_COMPRESSION);
	if (!destsize) {
		WARNING("qnt: zlib_compress() failed");
		free(buf);
		free(compressed);
		return NULL;
	}
	qnt->pixel_size = (int)destsize;

	free(buf);
	return compressed;
}

static uint8_t *encode_alpha(struct qnt_header *qnt, uint8_t **rows) {
	size_t width = (size_t)((qnt->width + 1) & ~1);
	size_t height = (size_t)((qnt->height + 1) & ~1);

	const size_t bufsize = width * height;
	uint8_t *buf = xmalloc(bufsize);
	for (size_t y = 0; y < height; y++) {
		for (size_t x = 0; x < width; x++)
			buf[y * width + x] = rows[y][x * 4 + 3];
	}

	size_t destsize = zlib_compress_bound(bufsize);
	uint8_t *compressed = xmalloc(destsize);
	destsize = zlib_compress(compressed, destsize, buf, bufsize,
			ZLIB_BEST_COMPRESSION);
	if (!destsize) {
		WARNING("qnt: zlib_compress() failed");
		free(buf);
		free(compressed);
		return NULL;
	}
	qnt->alpha_size = (int)destsize;

	free(buf);
	return compressed;
}

static void filter(uint8_t **rows, int width, int height) {
	for (int y = height - 1; y > 0; y--) {
		for (int x = width - 1; x > 0; x--) {
			for (int c = 0; c < 4; c++) {
				int up = rows[y-1][x*4+c];
				int left = rows[y][(x-1)*4+c];
				rows[y][x*4+c] = ((up + left) >> 1) - rows[y][x*4+c];
			}
		}

		for (int c = 0; c < 4; c++)
			rows[y][c] = rows[y-1][c] - rows[y][c];
	}
	for (int x = width - 1; x > 0; x--) {
		for (int c = 0; c < 4; c++)
			rows[0][x*4+c] = rows[0][(x-1)*4+c] - rows[0][x*4+c];
	}
}

static uint8_t **allocate_bitmap_buffer(int width, int height)
{
	uint8_t **rows = xmalloc(sizeof(uint8_t*) * (size_t)height);
	uint8_t *buffer = xcalloc(1, (size_t)height * (size_t)width * 4);
	for (int y = 0; y < height; y++) {
		rows[y] = buffer + (size_t)y * (size_t)width * 4;
	}
	return rows;
}

static void free_bitmap_buffer(uint8_t **rows)
{
	free(rows[0]);
	free(rows);
}

static int _qnt_write(struct cg *cg, struct qnt_header *hdr_out, uint8_t **pixel_out,
		uint8_t **alpha_out)
{
	struct qnt_header qnt = {
		.hdr_size = 52,
		.width = cg->metrics.w,
		.height = cg->metrics.h,
		.bpp = 24,
		.rsv = 1,
	};

	uint8_t **rows = allocate_bitmap_buffer((qnt.width + 1) & ~1, (qnt.height + 1) & ~1);
	uint8_t *buf = cg->pixels;
	for (int i = 0; i < qnt.height; i++) {
		memcpy(rows[i], buf + 4*qnt.width*i, 4*qnt.width);
	}

	filter(rows, cg->metrics.w, cg->metrics.h);
	uint8_t *pixel_data = encode_pixels(&qnt, rows);
	uint8_t *alpha_data = encode_alpha(&qnt, rows);
	free_bitmap_buffer(rows);
	if (!pixel_data || !alpha_data) {
		free(pixel_data);
		free(alpha_data);
		return 0;
	}

	*hdr_out = qnt;
	*pixel_out = pixel_data;
	*alpha_out = alpha_data;
	return 1;
}

int qnt_write_file(struct cg *cg, FILE *f)
{
	struct qnt_header qnt;
	uint8_t *pixel_data, *alpha_data;
	if (!_qnt_write(cg, &qnt, &pixel_data, &alpha_data))
		return 0;

	qnt_write_header(&qnt, f);
	fwrite(pixel_data, qnt.pixel_size, 1, f);
	fwrite(alpha_data, qnt.alpha_size, 1, f);
	free(pixel_data);
	free(alpha_data);
	return 1;
}

uint8_t *qnt_write_mem(struct cg *cg, size_t *size_out)
{
	struct qnt_header qnt;
	uint8_t *pixel_data, *alpha_data;
	if (!_qnt_write(cg, &qnt, &pixel_data, &alpha_data))
		return NULL;

	uint8_t *dst = xmalloc(qnt.hdr_size + qnt.alpha_size + qnt.pixel_size);
	dst[0] = 'Q';
	dst[1] = 'N';
	dst[2] = 'T';
	dst[3] = '\0';
	LittleEndian_putDW(dst, 4, 1);
	LittleEndian_putDW(dst, 8, qnt.hdr_size);
	LittleEndian_putDW(dst, 12, qnt.x0);
	LittleEndian_putDW(dst, 16, qnt.y0);
	LittleEndian_putDW(dst, 20, qnt.width);
	LittleEndian_putDW(dst, 24, qnt.height);
	LittleEndian_putDW(dst, 28, qnt.bpp);
	LittleEndian_putDW(dst, 32, qnt.rsv);
	LittleEndian_putDW(dst, 36, qnt.pixel_size);
	LittleEndian_putDW(dst, 40, qnt.alpha_size);
	for (int i = 44; i < qnt.hdr_size; i++)
		dst[i] = 0;

	memcpy(dst + qnt.hdr_size, pixel_data, qnt.pixel_size);
	memcpy(dst + qnt.hdr_size + qnt.pixel_size, alpha_data, qnt.alpha_size);
	*size_out = qnt.hdr_size + qnt.alpha_size + qnt.pixel_size;
	free(pixel_data);
	free(alpha_data);
	return dst;
}
