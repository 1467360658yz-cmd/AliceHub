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

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>

#include "system4.h"
#include "system4/fnl.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "gfx/gfx.h"
#include "gfx/font.h"
#include "xsystem4.h"

struct fnl_bitmap_size {
	struct fnl_font_face *face;
	unsigned nr_glyphs;
};

struct fnl_font_size {
	struct font_size super;
	struct fnl_bitmap_size *bitmap_size;
	// Integer downscale factor (1..12), or 0 for fractional area-box downscaling
	// from a clean high-resolution face when corrupted smaller faces are skipped.
	unsigned denominator;
};

struct fnl_frac_node {
	struct fnl_font_size entry;
	struct fnl_frac_node *next;
};

struct font_fnl {
	struct font super;
	struct fnl_font *font;
	unsigned nr_bitmap_sizes;
	struct fnl_bitmap_size *bitmap_sizes;
	struct fnl_bitmap_size *largest_clean;
	unsigned nr_sizes;
	struct fnl_font_size *sizes;
	struct fnl_frac_node *frac_sizes;
	unsigned nr_frac_sizes;
};

#define FNL_MAX_DYNAMIC_FRAC_SIZES 128

static struct font_size *fnl_font_get_or_create_frac_size(struct font_fnl *font, float target)
{
	if (!font || !font->largest_clean || !font->largest_clean->face || !font->largest_clean->face->height)
		return NULL;
	float max_h = fminf(256.0f, (float)font->largest_clean->face->height * 2.0f);
	if (target < 8.0f || target > max_h)
		return NULL;
	for (struct fnl_frac_node *n = font->frac_sizes; n; n = n->next) {
		if (fabsf(n->entry.super.size - target) < 0.01f)
			return &n->entry.super;
	}
	if (font->nr_frac_sizes >= FNL_MAX_DYNAMIC_FRAC_SIZES)
		return NULL;
	struct fnl_frac_node *node = xcalloc(1, sizeof(*node));
	node->entry.bitmap_size = font->largest_clean;
	node->entry.super.size = target;
	node->entry.super.font = &font->super;
	node->entry.denominator = 0;
	node->next = font->frac_sizes;
	font->frac_sizes = node;
	font->nr_frac_sizes++;
	return &node->entry.super;
}

static bool fnl_size_is_better(float diff, unsigned denom, float best_diff, unsigned best_denom)
{
	if (diff < best_diff - 1e-4f)
		return true;
	// On an exact size tie (e.g. 96/2 == 192/4 == 48), prefer the higher
	// integer downscale factor for cleaner anti-aliasing from the 1-bit source.
	if (fabsf(diff - best_diff) <= 1e-4f && denom > best_denom)
		return true;
	return false;
}

static struct font_size *fnl_font_get_size(struct font *_font, float size)
{
	struct font_fnl *font = (struct font_fnl*)_font;
	if (!font->nr_sizes)
		return NULL;

	struct fnl_font_size *closest = &font->sizes[0];
	float min_diff = fabsf(closest->super.size - size);
	for (unsigned i = 1; i < font->nr_sizes; i++) {
		float diff = fabsf(font->sizes[i].super.size - size);
		if (fnl_size_is_better(diff, font->sizes[i].denominator, min_diff, closest->denominator)) {
			min_diff = diff;
			closest = &font->sizes[i];
		}
	}
	// When user font scaling is active, discrete integer divisors (H/1..H/12) leave
	// wide gaps (e.g. 24px -> 32px) so 90%/110%/115% snap right back to 24px.
	// Serve exact area-box scaled sizes from the highest-resolution clean face.
	if (min_diff > 0.5f && size >= 8.0f && gfx_get_modifier_font_scale() != 100) {
		struct font_size *frac = fnl_font_get_or_create_frac_size(font, roundf(size));
		if (frac)
			return frac;
	}
	return &closest->super;
}

static struct font_size *fnl_font_get_size_round_down(struct font *_font, float size)
{
	struct font_fnl *font = (struct font_fnl*)_font;
	if (!font->nr_sizes)
		return NULL;

	float min_diff = INFINITY;
	struct fnl_font_size *closest = NULL;
	for (unsigned i = 0; i < font->nr_sizes; i++) {
		if (font->sizes[i].super.size > size + 1e-4f)
			continue;
		float diff = fabsf(font->sizes[i].super.size - size);
		if (!closest || fnl_size_is_better(diff, font->sizes[i].denominator, min_diff, closest->denominator)) {
			min_diff = diff;
			closest = &font->sizes[i];
		}
	}
	if ((!closest || min_diff > 0.5f) && size >= 8.0f && gfx_get_modifier_font_scale() != 100) {
		float target = floorf(size);
		if (target >= 8.0f) {
			struct font_size *frac = fnl_font_get_or_create_frac_size(font, target);
			if (frac)
				return frac;
		}
	}
	return closest ? &closest->super : fnl_font_get_size(_font, size);
}

static float fnl_font_get_actual_size(struct font *font, float size)
{
	struct font_size *fs = fnl_font_get_size(font, size);
	return fs ? fs->size : size;
}

static float fnl_font_get_actual_size_round_down(struct font *font, float size)
{
	struct font_size *fs = fnl_font_get_size_round_down(font, size);
	return fs ? fs->size : size;
}

// Fan-translated .fnl packs (e.g. Tsuma3SO_JunaiFont.fnl / Tsuma3SO_NetorareFont.fnl)
// sometimes patch smaller bitmap faces with oversized CJK replacement glyphs (up to
// 1.8x the normal full-width kanji width) while leaving the highest-resolution face
// properly proportioned. Detect faces with many oversized JIS kanji so fnl_font_load()
// can serve all sizes from the clean high-resolution face(s) instead.
static bool fnl_face_has_corrupted_kanji_widths(const struct fnl_font_face *face)
{
	if (!face || !face->height || !face->nr_glyphs)
		return false;

	static const uint16_t ref_codes[] = {
		0x906c, // U+4EBA (JIS L1 kanji)
		0x9349, // U+7684 (JIS L1 kanji)
		0x88ea, // U+4E00 (JIS L1 kanji)
		0x8a6d, // U+78BA (JIS L1 kanji)
		0x889f, // U+4E9C (first JIS L1 kanji)
	};
	unsigned refs[5];
	unsigned n_ref = 0;
	for (unsigned i = 0; i < sizeof(ref_codes) / sizeof(ref_codes[0]); i++) {
		unsigned idx = fnl_char_to_index(ref_codes[i]);
		if (idx < face->nr_glyphs && face->glyphs[idx].data_pos && face->glyphs[idx].width > 0)
			refs[n_ref++] = face->glyphs[idx].width;
	}
	if (!n_ref)
		return false;
	// Insertion sort to pick median reference full-width kanji advance.
	for (unsigned i = 1; i < n_ref; i++) {
		unsigned v = refs[i];
		unsigned j = i;
		while (j > 0 && refs[j - 1] > v) {
			refs[j] = refs[j - 1];
			j--;
		}
		refs[j] = v;
	}
	unsigned ref_w = refs[n_ref / 2];
	unsigned tol = max(4u, ref_w / 16u);
	unsigned max_ok_w = ref_w + tol;
	unsigned kanji_start = fnl_char_to_index(0x889f); // start of JIS Level-1 kanji
	unsigned oversized = 0;
	for (unsigned g = kanji_start; g < face->nr_glyphs; g++) {
		if (face->glyphs[g].data_pos && face->glyphs[g].width > max_ok_w) {
			if (++oversized > 20)
				return true;
		}
	}
	return false;
}

#define GLYPH_BORDER_SIZE 4

static bool fnl_font_get_glyph(struct font_size *_size, struct glyph *glyph, uint32_t code, enum font_weight weight)
{
	struct fnl_font_size *size = (struct fnl_font_size*)_size;
	if (!size || !size->bitmap_size || !size->bitmap_size->face)
		return false;
	struct fnl_font_face *face = size->bitmap_size->face;
	if (!face->height || (size->denominator == 0 && size->super.size <= 0.0f))
		return false;
	unsigned index = fnl_char_to_index(code);
	if (index >= size->bitmap_size->nr_glyphs)
		return false;
	struct fnl_glyph *fnl_g = &face->glyphs[index];
	if (!fnl_g->data_pos)
		return false;

	uint8_t *data = fnl_glyph_data(face->font->fnl, fnl_g);
	if (!data)
		return false;

	const unsigned stride_bytes = fnl_glyph_stride(fnl_g);
	const unsigned src_w = stride_bytes * 8;
	const unsigned src_h = face->height;
	const unsigned adv_px = fnl_g->width;
	const unsigned off_x = GLYPH_BORDER_SIZE;
	const unsigned off_y = GLYPH_BORDER_SIZE;

	unsigned block_width;
	unsigned block_height;
	uint8_t *pixels;
	unsigned width;
	unsigned height;

	if (size->denominator > 0) {
		const unsigned denom = size->denominator;
		const unsigned denom_sq = denom * denom;
		block_width = src_w / denom;
		block_height = src_h / denom;
		width = block_width + GLYPH_BORDER_SIZE * 2;
		height = block_height + GLYPH_BORDER_SIZE * 2;
		pixels = xcalloc(1, (size_t)width * height);

		// Sample each pixel in denom x denom blocks directly from the 1-bit bitmap
		// (rows are stored bottom-to-top in .fnl files).
		for (unsigned dst_row = 0; dst_row < block_height; dst_row++) {
			unsigned src_y0 = dst_row * denom;
			uint8_t *dst_ptr = &pixels[(dst_row + off_y) * width + off_x];
			for (unsigned dst_col = 0; dst_col < block_width; dst_col++) {
				unsigned sum = 0;
				unsigned src_x0 = dst_col * denom;
				for (unsigned r = 0; r < denom; r++) {
					unsigned raw_row = (src_h - 1) - (src_y0 + r);
					const uint8_t *row_bits = data + (size_t)raw_row * stride_bytes;
					for (unsigned c = 0; c < denom; c++) {
						unsigned sx = src_x0 + c;
						if (sx < adv_px && sx < src_w
								&& (row_bits[sx >> 3] & (1u << (7u - (sx & 7u)))))
							sum += 255;
					}
				}
				dst_ptr[dst_col] = (uint8_t)(sum / denom_sq);
			}
		}
		glyph->advance = (float)adv_px / (float)denom;
	} else {
		// Exact area-box downscaling from a clean high-resolution face.
		const float scale = size->super.size / (float)src_h;
		const float inv_scale = (float)src_h / size->super.size;
		const float cell_area = inv_scale * inv_scale;
		const unsigned eff_w = min(adv_px, src_w);
		block_width = eff_w ? max(1u, (unsigned)ceilf((float)eff_w * scale)) : 0;
		block_height = max(1u, (unsigned)lroundf(size->super.size));
		width = block_width + GLYPH_BORDER_SIZE * 2;
		height = block_height + GLYPH_BORDER_SIZE * 2;
		pixels = xcalloc(1, (size_t)width * height);

		for (unsigned dst_row = 0; dst_row < block_height; dst_row++) {
			float sy0 = (float)dst_row * inv_scale;
			float sy1 = (float)(dst_row + 1) * inv_scale;
			unsigned iy0 = (unsigned)floorf(sy0);
			unsigned iy1 = (unsigned)ceilf(sy1);
			if (iy1 > src_h)
				iy1 = src_h;
			uint8_t *dst_ptr = &pixels[(dst_row + off_y) * width + off_x];
			for (unsigned dst_col = 0; dst_col < block_width; dst_col++) {
				float sx0 = (float)dst_col * inv_scale;
				float sx1 = (float)(dst_col + 1) * inv_scale;
				unsigned ix0 = (unsigned)floorf(sx0);
				unsigned ix1 = (unsigned)ceilf(sx1);
				if (ix1 > src_w)
					ix1 = src_w;
				float sum = 0.0f;
				for (unsigned sy = iy0; sy < iy1; sy++) {
					float wy = fminf(sy1, (float)(sy + 1)) - fmaxf(sy0, (float)sy);
					if (wy <= 0.0f)
						continue;
					unsigned raw_row = (src_h - 1) - sy;
					const uint8_t *row_bits = data + (size_t)raw_row * stride_bytes;
					for (unsigned sx = ix0; sx < ix1; sx++) {
						if (sx >= adv_px)
							break;
						if (!(row_bits[sx >> 3] & (1u << (7u - (sx & 7u)))))
							continue;
						float wx = fminf(sx1, (float)(sx + 1)) - fmaxf(sx0, (float)sx);
						if (wx > 0.0f)
							sum += 255.0f * (wx * wy);
					}
				}
				int v = (int)lroundf(sum / cell_area);
				if (v < 0)
					v = 0;
				else if (v > 255)
					v = 255;
				dst_ptr[dst_col] = (uint8_t)v;
			}
		}
		glyph->advance = (float)adv_px * scale;
	}

	free(data);

	gfx_init_texture_rmap(&glyph->t[weight], width, height, pixels);
	glyph->rect[weight].x = off_x;
	glyph->rect[weight].y = off_y;
	glyph->rect[weight].w = block_width;
	glyph->rect[weight].h = block_height;

	free(pixels);
	return true;
}

static float fnl_font_size_char(struct font_size *_size, uint32_t code)
{
	struct fnl_font_size *size = (struct fnl_font_size*)_size;
	if (!size || !size->bitmap_size || !size->bitmap_size->face)
		return 0.0f;
	struct fnl_font_face *face = size->bitmap_size->face;
	if (!face->height || (size->denominator == 0 && size->super.size <= 0.0f))
		return 0.0f;
	unsigned index = fnl_char_to_index(code);
	if (index >= size->bitmap_size->nr_glyphs)
		return 0.0f;
	if (!face->glyphs[index].data_pos)
		return 0.0f;
	float r = size->denominator > 0
		? (float)face->glyphs[index].width / (float)size->denominator
		: (float)face->glyphs[index].width * (size->super.size / (float)face->height);
	if (code == '\t')
		r *= 2.88f;
	return r;
}

static float fnl_font_size_char_kerning(struct font_size *size, uint32_t code,
		uint32_t code_next)
{
	(void)code_next;
	return fnl_font_size_char(size, code);
}

static bool fnl_has_size(const struct font_fnl *font, float target)
{
	for (unsigned i = 0; i < font->nr_sizes; i++) {
		if (fabsf(font->sizes[i].super.size - target) < 0.01f)
			return true;
	}
	return false;
}

struct font *fnl_font_load(struct fnl *lib, unsigned index)
{
	if (index >= lib->nr_fonts)
		return NULL;

	struct fnl_font *lib_font = &lib->fonts[index];
	struct font_fnl *font = xcalloc(1, sizeof(struct font_fnl));
	font->font = lib_font;

	bool *corrupted = NULL;
	unsigned clean_count = lib_font->nr_faces;
	if (lib_font->nr_faces > 1) {
		corrupted = xcalloc(lib_font->nr_faces, sizeof(bool));
		clean_count = 0;
		for (unsigned i = 0; i < lib_font->nr_faces; i++) {
			corrupted[i] = fnl_face_has_corrupted_kanji_widths(&lib_font->faces[i]);
			if (!corrupted[i])
				clean_count++;
		}
		// Only filter corrupted faces when at least one clean face remains.
		if (clean_count == 0 || clean_count == lib_font->nr_faces) {
			free(corrupted);
			corrupted = NULL;
			clean_count = lib_font->nr_faces;
		} else {
			WARNING("FNL font %u has %u/%u face(s) with oversized kanji widths; using clean face(s)",
				index, lib_font->nr_faces - clean_count, lib_font->nr_faces);
		}
	}

	// initialize clean bitmap sizes
	font->nr_bitmap_sizes = clean_count;
	font->bitmap_sizes = xcalloc(font->nr_bitmap_sizes, sizeof(struct fnl_bitmap_size));
	struct fnl_bitmap_size *largest_clean = NULL;
	unsigned dst_i = 0;
	for (unsigned i = 0; i < lib_font->nr_faces; i++) {
		if (corrupted && corrupted[i])
			continue;
		struct fnl_bitmap_size *bitsize = &font->bitmap_sizes[dst_i++];
		bitsize->face = &lib_font->faces[i];
		bitsize->nr_glyphs = bitsize->face->nr_glyphs;
		if (!largest_clean || bitsize->face->height > largest_clean->face->height)
			largest_clean = bitsize;
	}
	font->largest_clean = largest_clean;

	// initialize render sizes (downscaled); pre-allocate worst-case capacity so
	// struct font_size* pointers stored in text_style remain stable.
	size_t max_sizes = (size_t)lib_font->nr_faces * 12;
	font->sizes = xcalloc(max_sizes, sizeof(struct fnl_font_size));
	font->nr_sizes = 0;
	for (unsigned i = 0; i < font->nr_bitmap_sizes; i++) {
		struct fnl_bitmap_size *bitsize = &font->bitmap_sizes[i];
		for (unsigned d = 1; d <= 12; d++) {
			struct fnl_font_size *s = &font->sizes[font->nr_sizes++];
			s->bitmap_size = bitsize;
			s->super.size = bitsize->face->height / (float)d;
			s->super.font = &font->super;
			s->denominator = d;
		}
	}

	// Preserve sizes previously supplied by skipped corrupted faces via exact
	// fractional area-box downscaling from the largest clean face.
	if (corrupted && largest_clean && largest_clean->face->height > 0) {
		for (unsigned i = 0; i < lib_font->nr_faces; i++) {
			if (!corrupted[i] || !lib_font->faces[i].height)
				continue;
			for (unsigned d = 1; d <= 12; d++) {
				float target = lib_font->faces[i].height / (float)d;
				if (target <= 0.0f || target > (float)largest_clean->face->height)
					continue;
				if (fnl_has_size(font, target) || font->nr_sizes >= max_sizes)
					continue;
				struct fnl_font_size *s = &font->sizes[font->nr_sizes++];
				s->bitmap_size = largest_clean;
				s->super.size = target;
				s->super.font = &font->super;
				s->denominator = 0;
			}
		}
	}
	free(corrupted);

	font->super.charmap = CHARMAP_SJIS;
	font->super.get_size = fnl_font_get_size;
	font->super.get_actual_size = fnl_font_get_actual_size;
	font->super.get_actual_size_round_down = fnl_font_get_actual_size_round_down;
	font->super.get_glyph = fnl_font_get_glyph;
	font->super.size_char = fnl_font_size_char;
	font->super.size_char_kerning = fnl_font_size_char_kerning;

	if (!game_rance7_mg)
		gfx_text_advance_edges = true;

	return &font->super;
}

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
void fnl_font_free(struct font *base)
{
	if (!base)
		return;
	struct font_fnl *font = (struct font_fnl*)base;
	for (unsigned i = 0; i < font->nr_sizes; i++)
		gfx_font_size_fini(&font->sizes[i].super);
	struct fnl_frac_node *n = font->frac_sizes;
	while (n) {
		struct fnl_frac_node *next = n->next;
		gfx_font_size_fini(&n->entry.super);
		free(n);
		n = next;
	}
	free(font->sizes);
	free(font->bitmap_sizes);
	free(font);
}
#endif
