/*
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
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "sdl_compat.h"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_BITMAP_H
#include FT_OUTLINE_H
#include FT_TRUETYPE_TABLES_H

#ifdef _WIN32
#include "win/resources.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "portab.h"
#include "system.h"
#include "cache.h"
#include "font.h"
#include "utfsjis.h"

// 26.6 fixed point helpers.
#define FT_FLOOR(x) ((x) >> 6)
#define FT_CEIL(x)  (((x) + 63) >> 6)

#define GLYPH_CACHE_LIMIT (4 * 1024 * 1024)

typedef struct {
	FT_Face face;
	int ascent;  // distance from the top of a rendered surface to the baseline
	int height;  // height of a rendered surface
} Font;

static FT_Library ft_library;

typedef struct Glyph {
	FT_Pos advance;
	int bitmap_left;
	int bitmap_top;
	FT_Bitmap bitmap;
} Glyph;

typedef struct {
	FontSpec spec;
	int code;
	bool antialias;
} GlyphKey;

static Cache *glyph_cache;

static struct {
	bool antialiase_on;
	CharacterEncoding encoding;
	const char *name[FONTTYPEMAX];
	int index[FONTTYPEMAX];
	FT_Face face[FONTTYPEMAX];  // opened on first use, shared between all sizes
	bool face_is_fallback[FONTTYPEMAX];
	bool face_is_user[FONTTYPEMAX];
	int8_t face_has_chs[FONTTYPEMAX];  // 0 = unchecked, 1 = has 0x8fd9, -1 = missing
	FT_Face fallback_face[FONTTYPEMAX][2];  // [0] default/SJIS, [1] GBK/UTF8 (SC)
	bool fallback_checked[FONTTYPEMAX][2];
	struct {
		FT_Face face;
		int size;
	} last_size[4];
	int last_size_next;
} this = {
	.encoding = SHIFT_JIS,
};

#define GZ_FONT_CACHE_MAX (FONTTYPEMAX * 2)
static struct {
	char *path;
	uint8_t *data;
	size_t size;
} gz_font_cache[GZ_FONT_CACHE_MAX];

#if defined(_WIN32) || defined(__ANDROID__) || defined(ALICEHUB_OHOS)
#define RW_FONT_CACHE_MAX 8
static struct {
	char *key;
	FT_Byte *data;
	size_t size;
} rw_font_cache[RW_FONT_CACHE_MAX];
#endif

#define TTC_SC_CACHE_MAX 8
static struct {
	char *path;
	FT_Long sc_index;
} ttc_sc_cache[TTC_SC_CACHE_MAX];

static void free_memory_face_buf(void *obj) {
	FT_Face face = (FT_Face)obj;
	if (face && face->generic.data) {
		free(face->generic.data);
		face->generic.data = NULL;
	}
}

static FT_Long ttc_sc_cache_get(const char *path) {
	if (!path)
		return -1;
	for (int i = 0; i < TTC_SC_CACHE_MAX; i++) {
		if (ttc_sc_cache[i].path && !strcmp(ttc_sc_cache[i].path, path))
			return ttc_sc_cache[i].sc_index;
	}
	return -1;
}

static void ttc_sc_cache_put(const char *path, FT_Long sc_index) {
	if (!path || sc_index < 0)
		return;
	for (int i = 0; i < TTC_SC_CACHE_MAX; i++) {
		if (ttc_sc_cache[i].path && !strcmp(ttc_sc_cache[i].path, path)) {
			ttc_sc_cache[i].sc_index = sc_index;
			return;
		}
	}
	for (int i = 0; i < TTC_SC_CACHE_MAX; i++) {
		if (!ttc_sc_cache[i].path) {
			ttc_sc_cache[i].path = strdup(path);
			if (ttc_sc_cache[i].path)
				ttc_sc_cache[i].sc_index = sc_index;
			return;
		}
	}
}

// Font picked in the Android font settings (-ttfont_gothic/-ttfont_mincho). The UI
// polls font_user_font_status() after launch to tell the player whether it loaded.
static char *user_font_name[FONTTYPEMAX];
static bool user_font_requested;
static bool user_font_loaded;
static bool user_font_failed;

void font_note_user_font(FontType type, const char *path) {
	if (type >= FONTTYPEMAX || !path || !path[0])
		return;
	free(user_font_name[type]);
	user_font_name[type] = strdup(path);
	if (user_font_name[type])
		__atomic_store_n(&user_font_requested, true, __ATOMIC_RELEASE);
}

int font_user_font_status(void) {
	if (!__atomic_load_n(&user_font_requested, __ATOMIC_ACQUIRE))
		return 0;
	if (__atomic_load_n(&user_font_failed, __ATOMIC_ACQUIRE))
		return 3;
	if (__atomic_load_n(&user_font_loaded, __ATOMIC_ACQUIRE))
		return 2;
	return 1;
}

static bool has_gz_suffix(const char *path) {
	size_t len = path ? strlen(path) : 0;
	return len > 3 && strcmp(path + len - 3, ".gz") == 0;
}

static FT_Face open_gzipped_face(const char *path, int index) {
	if (!path || !*path || !ft_library)
		return NULL;

	for (int i = 0; i < GZ_FONT_CACHE_MAX; i++) {
		if (gz_font_cache[i].path && !strcmp(gz_font_cache[i].path, path) && gz_font_cache[i].data) {
			FT_Face face = NULL;
			if (FT_New_Memory_Face(ft_library, gz_font_cache[i].data, (FT_Long)gz_font_cache[i].size, index, &face) == 0) {
				FT_Select_Charmap(face, FT_ENCODING_UNICODE);
				return face;
			}
			return NULL;
		}
	}

	int slot = -1;
	for (int i = 0; i < GZ_FONT_CACHE_MAX; i++) {
		if (!gz_font_cache[i].data) {
			slot = i;
			break;
		}
	}
	if (slot < 0)
		return NULL;

	FILE *fp = fopen(path, "rb");
	if (!fp)
		return NULL;

	z_stream zs;
	memset(&zs, 0, sizeof(zs));
	if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
		fclose(fp);
		return NULL;
	}

	const size_t max_out = 64 * 1024 * 1024;
	size_t cap = 256 * 1024;
	size_t out_len = 0;
	uint8_t *out = malloc(cap);
	if (!out) {
		inflateEnd(&zs);
		fclose(fp);
		return NULL;
	}

	uint8_t inbuf[32768];
	int zret = Z_OK;
	while (zret == Z_OK) {
		if (zs.avail_in == 0) {
			size_t n = fread(inbuf, 1, sizeof(inbuf), fp);
			if (n == 0) {
				if (ferror(fp))
					zret = Z_ERRNO;
				break;
			}
			zs.next_in = inbuf;
			zs.avail_in = (uInt)n;
		}
		do {
			if (out_len == cap) {
				if (cap >= max_out) {
					zret = Z_MEM_ERROR;
					break;
				}
				size_t new_cap = cap * 2;
				if (new_cap > max_out)
					new_cap = max_out;
				uint8_t *grown = realloc(out, new_cap);
				if (!grown) {
					zret = Z_MEM_ERROR;
					break;
				}
				out = grown;
				cap = new_cap;
			}
			zs.next_out = out + out_len;
			zs.avail_out = (uInt)(cap - out_len);
			zret = inflate(&zs, Z_NO_FLUSH);
			if (zret != Z_OK && zret != Z_STREAM_END)
				break;
			out_len = cap - zs.avail_out;
		} while (zret == Z_OK && zs.avail_out == 0);
	}
	inflateEnd(&zs);
	fclose(fp);

	if (zret != Z_STREAM_END || out_len == 0) {
		free(out);
		return NULL;
	}

	FT_Face face = NULL;
	if (FT_New_Memory_Face(ft_library, out, (FT_Long)out_len, index, &face) != 0) {
		free(out);
		return NULL;
	}
	FT_Select_Charmap(face, FT_ENCODING_UNICODE);
	char *path_copy = strdup(path);
	if (path_copy) {
		gz_font_cache[slot].path = path_copy;
		gz_font_cache[slot].data = out;
		gz_font_cache[slot].size = out_len;
	} else {
		face->generic.data = out;
		face->generic.finalizer = free_memory_face_buf;
	}
	return face;
}

#if defined(_WIN32) || defined(__ANDROID__) || defined(ALICEHUB_OHOS)
static FT_Face face_from_rw_cache(const char *cache_key, int index) {
	if (!cache_key)
		return NULL;
	for (int i = 0; i < RW_FONT_CACHE_MAX; i++) {
		if (rw_font_cache[i].key && !strcmp(rw_font_cache[i].key, cache_key) && rw_font_cache[i].data) {
			FT_Face face = NULL;
			if (FT_New_Memory_Face(ft_library, rw_font_cache[i].data, (FT_Long)rw_font_cache[i].size, index, &face) == 0)
				return face;
			return NULL;
		}
	}
	return NULL;
}

// Create a face from the whole content of `rw`, caching the buffer by `cache_key`
// so repeated opens share a single allocation and `font_fini()` frees it cleanly.
static FT_Face face_from_rwops(const char *cache_key, SDL_IOStream *rw, int index) {
	Sint64 size = SDL_GetIOSize(rw);
	if (size <= 0) {
		SDL_CloseIO(rw);
		return NULL;
	}
	FT_Byte *buf = malloc((size_t)size);
	if (!buf) {
		SDL_CloseIO(rw);
		return NULL;
	}
	size_t total = 0;
	while (total < (size_t)size) {
		size_t n = SDL_ReadIO(rw, buf + total, (size_t)size - total);
		if (n == 0)
			break;
		total += n;
	}
	SDL_CloseIO(rw);
	if (total != (size_t)size) {
		free(buf);
		return NULL;
	}

	FT_Face face = NULL;
	if (FT_New_Memory_Face(ft_library, buf, (FT_Long)size, index, &face)) {
		free(buf);
		return NULL;
	}
	if (cache_key) {
		for (int i = 0; i < RW_FONT_CACHE_MAX; i++) {
			if (!rw_font_cache[i].data) {
				char *key_copy = strdup(cache_key);
				if (key_copy) {
					rw_font_cache[i].key = key_copy;
					rw_font_cache[i].data = buf;
					rw_font_cache[i].size = (size_t)size;
					return face;
				}
				break;
			}
		}
	}
	// Fallback when cache is full: free buffer automatically when the face is closed.
	face->generic.data = buf;
	face->generic.finalizer = free_memory_face_buf;
	return face;
}
#endif

static FT_Face open_face(const char *name, int index) {
	FT_Face face = NULL;

#ifdef _WIN32
	const char *system_font = NULL;
	if (!strcmp(name, DEFAULT_GOTHIC_TTF))
		system_font = "C:/Windows/Fonts/msgothic.ttc";
	else if (!strcmp(name, DEFAULT_MINCHO_TTF))
		system_font = "C:/Windows/Fonts/msmincho.ttc";
	if (system_font && FT_New_Face(ft_library, system_font, index, &face))
		face = NULL;

	if (!face)
		face = face_from_rw_cache(name, index);
	if (!face) {
		SDL_IOStream *res = open_resource(name, "fonts");
		if (res)
			face = face_from_rwops(name, res, index);
	}
#endif
	if (!face && FT_New_Face(ft_library, name, index, &face))
		face = NULL;  // FT_New_Face() does not clear `face` on failure.
#if defined(__ANDROID__) || defined(ALICEHUB_OHOS)
	// The default fonts are stored as apk/hap rawfile assets, which can only be opened
	// through SDL_IOFromFile. (It is not used as the first choice because it
	// does not resolve a relative path against the current directory, which a
	// custom font specified in .xsys35rc may use.)
	if (!face)
		face = face_from_rw_cache(name, index);
	if (!face) {
		SDL_IOStream *rw = SDL_IOFromFile(name, "rb");
		if (rw)
			face = face_from_rwops(name, rw, index);
	}
#endif
	if (face) {
		// Prefer a Unicode charmap; if there is none, keep FreeType's choice.
		FT_Select_Charmap(face, FT_ENCODING_UNICODE);
	}
	return face;
}

static bool is_sc_face_name(const char *family) {
	if (!family)
		return false;
	return strstr(family, " SC") != NULL || strstr(family, "CN") != NULL;
}

static unsigned long ttc_probe_stream_read(FT_Stream stream, unsigned long offset,
		unsigned char *buffer, unsigned long count) {
	FILE *fp = (FILE *)stream->descriptor.pointer;
	if (!fp || fseek(fp, (long)offset, SEEK_SET) != 0)
		return count == 0 ? 1 : 0;
	if (count == 0)
		return 0;
	return (unsigned long)fread(buffer, 1, count, fp);
}

static void ttc_probe_stream_close(FT_Stream stream) {
	(void)stream;
}

static void select_sc_ttc_face(const char *path, FT_Face *face_io) {
	FT_Face cur = *face_io;
	if ((this.encoding != GBK && this.encoding != UTF8 && !chs_tbl_is_loaded()) || !cur || cur->num_faces <= 1)
		return;
	if (is_sc_face_name(cur->family_name) && strstr(cur->family_name, "Mono") != NULL) {
		ttc_sc_cache_put(path, cur->face_index);
		return;
	}

	FT_Long cached = ttc_sc_cache_get(path);
	if (cached >= 0) {
		if (cached != cur->face_index) {
			FT_Face selected = NULL;
			if (FT_New_Face(ft_library, path, cached, &selected) == 0 && selected) {
				FT_Select_Charmap(selected, FT_ENCODING_UNICODE);
				FT_Done_Face(cur);
				*face_io = selected;
			}
		}
		return;
	}

	// Probe all sub-faces using a single open FILE* stream instead of reopening the TTC per face.
	FILE *fp = fopen(path, "rb");
	if (!fp)
		return;
	if (fseek(fp, 0L, SEEK_END) != 0) {
		fclose(fp);
		return;
	}
	long fsize = ftell(fp);
	if (fsize <= 0) {
		fclose(fp);
		return;
	}

	FT_Long num_faces = cur->num_faces;
	FT_Long best_idx = -1;
	for (FT_Long i = 1; i < num_faces; i++) {
		FT_StreamRec stream;
		memset(&stream, 0, sizeof(stream));
		stream.size = (unsigned long)fsize;
		stream.descriptor.pointer = fp;
		stream.read = ttc_probe_stream_read;
		stream.close = ttc_probe_stream_close;

		FT_Open_Args args;
		memset(&args, 0, sizeof(args));
		args.flags = FT_OPEN_STREAM;
		args.stream = &stream;

		FT_Face cand = NULL;
		if (FT_Open_Face(ft_library, &args, i, &cand) || !cand)
			continue;
		bool ok_sc = (FT_Select_Charmap(cand, FT_ENCODING_UNICODE) == 0 && is_sc_face_name(cand->family_name));
		bool is_mono = ok_sc && strstr(cand->family_name, "Mono") != NULL;
		FT_Done_Face(cand);
		if (is_mono) {
			best_idx = i;
			break;
		}
		if (ok_sc && best_idx < 0)
			best_idx = i;
	}
	fclose(fp);

	FT_Long chosen = best_idx >= 0 ? best_idx : cur->face_index;
	ttc_sc_cache_put(path, chosen);
	if (chosen != cur->face_index) {
		FT_Face selected = NULL;
		if (FT_New_Face(ft_library, path, chosen, &selected) == 0 && selected) {
			FT_Select_Charmap(selected, FT_ENCODING_UNICODE);
			FT_Done_Face(cur);
			*face_io = selected;
		}
	}
}

static FT_Face get_fallback_face(FontType type) {
	if (type >= FONTTYPEMAX)
		return NULL;
	int slot = (this.encoding == GBK || this.encoding == UTF8 || chs_tbl_is_loaded()) ? 1 : 0;
	if (this.fallback_checked[type][slot])
		return this.fallback_face[type][slot];
	this.fallback_checked[type][slot] = true;

	const char *env_fallback = getenv("XSYSTEM35_FONT_FALLBACK");
	if (env_fallback && env_fallback[0]) {
		int open_idx = 0;
		bool check_ttc = (slot == 1 && env_fallback[0] == '/' && !has_gz_suffix(env_fallback));
		if (check_ttc) {
			FT_Long cached = ttc_sc_cache_get(env_fallback);
			if (cached >= 0)
				open_idx = (int)cached;
		}
		FT_Face face = has_gz_suffix(env_fallback)
			? open_gzipped_face(env_fallback, 0)
			: open_face(env_fallback, open_idx);
		if (face) {
			if (check_ttc && ttc_sc_cache_get(env_fallback) < 0)
				select_sc_ttc_face(env_fallback, &face);
			this.fallback_face[type][slot] = face;
			return face;
		}
	}

#ifdef __SWITCH__
	{
		FT_Face face = open_gzipped_face("romfs:/fonts/HanaMinA.ttf.gz", 0);
		if (face) {
			if (FT_Get_Char_Index(face, 0x8fd9) != 0) {
				this.fallback_face[type][slot] = face;
				return face;
			}
			FT_Done_Face(face);
		}
	}
#endif

	static const char *const gothic_candidates[] = {
#ifdef __ANDROID__
		"/system/fonts/NotoSansCJK-Regular.ttc",
		"/system/fonts/NotoSansSC-Regular.otf",
		"/system/fonts/NotoSansSC-VF.ttf",
		"/system/fonts/DroidSansFallback.ttf",
		"fonts/HanaMinA.ttf",
		"/system/fonts/NotoSerifCJK-Regular.ttc",
#elif defined(ALICEHUB_OHOS)
		"/system/fonts/HarmonyOS_Sans_SC.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/HarmonyOS_Sans_TC.ttf",
		"/system/fonts/HarmonyOS_Sans.ttf",
		"/system/fonts/NotoSansCJK-Regular.ttc",
		"fonts/HanaMinA.ttf",
#elif defined(__SWITCH__)
		"romfs:/fonts/HanaMinA.ttf",
#elif defined(__EMSCRIPTEN__)
		"/fonts/NotoSansCJK-Regular.ttc",
		"/fonts/HanaMinA.ttf",
#else
		"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/truetype/noto/NotoSansSC-Regular.otf",
		"/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
#endif
		"fonts/HanaMinA.ttf",
		"fonts/mincho.ttf",
		NULL
	};
	static const char *const mincho_candidates[] = {
#ifdef __ANDROID__
		"/system/fonts/NotoSerifCJK-Regular.ttc",
		"fonts/HanaMinA.ttf",
		"/system/fonts/NotoSansCJK-Regular.ttc",
		"/system/fonts/NotoSansSC-Regular.otf",
		"/system/fonts/NotoSansSC-VF.ttf",
		"/system/fonts/DroidSansFallback.ttf",
#elif defined(ALICEHUB_OHOS)
		"/system/fonts/HarmonyOS_Sans_SC.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/HarmonyOS_Sans_TC.ttf",
		"/system/fonts/HarmonyOS_Sans.ttf",
		"/system/fonts/NotoSansCJK-Regular.ttc",
		"fonts/HanaMinA.ttf",
#elif defined(__SWITCH__)
		"romfs:/fonts/HanaMinA.ttf",
#elif defined(__EMSCRIPTEN__)
		"/fonts/NotoSansCJK-Regular.ttc",
		"/fonts/HanaMinA.ttf",
#else
		"/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc",
		"/usr/share/fonts/noto-cjk/NotoSerifCJK-Regular.ttc",
		"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
#endif
		"fonts/HanaMinA.ttf",
		"fonts/MTLc3m.ttf",
		NULL
	};
	const char *const *candidates = (type == FONT_MINCHO) ? mincho_candidates : gothic_candidates;
	FT_Face non_sc_fallback = NULL;
	for (int i = 0; candidates[i]; i++) {
		int open_idx = 0;
		bool check_ttc = (slot == 1 && candidates[i][0] == '/');
		if (check_ttc) {
			FT_Long cached = ttc_sc_cache_get(candidates[i]);
			if (cached >= 0)
				open_idx = (int)cached;
		}
		FT_Face face = open_face(candidates[i], open_idx);
		if (!face)
			continue;
		if (check_ttc && ttc_sc_cache_get(candidates[i]) < 0)
			select_sc_ttc_face(candidates[i], &face);
		// Prefer a candidate containing Simplified Chinese glyphs (e.g. U+8FD9 "这"),
		// while keeping the first valid face as a fallback for Latin/European/other scripts.
		if (FT_Get_Char_Index(face, 0x8fd9) != 0) {
			if (non_sc_fallback)
				FT_Done_Face(non_sc_fallback);
			this.fallback_face[type][slot] = face;
			return face;
		}
		if (!non_sc_fallback)
			non_sc_fallback = face;
		else
			FT_Done_Face(face);
	}
	if (non_sc_fallback) {
		this.fallback_face[type][slot] = non_sc_fallback;
		return non_sc_fallback;
	}
	return NULL;
}

static bool set_face_size(FT_Face face, FontSpec spec, const char *label) {
	for (int i = 0; i < 4; i++) {
		if (this.last_size[i].face == face) {
			if (this.last_size[i].size == spec.size)
				return true;
			// With a resolution of 0 (i.e. the default 72dpi), 1pt equals 1px.
			if (FT_Set_Char_Size(face, 0, spec.size * 64, 0, 0) &&
			    FT_Set_Pixel_Sizes(face, 0, spec.size)) {
				WARNING("Cannot set the size of font %s to %d", label, spec.size);
				return false;
			}
			this.last_size[i].size = spec.size;
			return true;
		}
	}
	// With a resolution of 0 (i.e. the default 72dpi), 1pt equals 1px.
	if (FT_Set_Char_Size(face, 0, spec.size * 64, 0, 0) &&
	    FT_Set_Pixel_Sizes(face, 0, spec.size)) {
		WARNING("Cannot set the size of font %s to %d", label, spec.size);
		return false;
	}
	int slot = this.last_size_next & 3;
	this.last_size_next = (this.last_size_next + 1) & 3;
	this.last_size[slot].face = face;
	this.last_size[slot].size = spec.size;
	return true;
}

// Since a face is shared between all sizes of a FontType, the size has to be
// applied on every call.
static bool font_select(FontSpec spec, Font *font) {
	if (spec.type >= FONTTYPEMAX) {
		WARNING("Invalid font type %d", spec.type);
		return false;
	}
	if (!this.face[spec.type]) {
		this.face[spec.type] = open_face(this.name[spec.type], this.index[spec.type]);
		this.face_is_fallback[spec.type] = false;
		this.face_is_user[spec.type] = false;
		this.face_has_chs[spec.type] = 0;
		if (user_font_name[spec.type] && this.name[spec.type] &&
		    !strcmp(this.name[spec.type], user_font_name[spec.type])) {
			if (this.face[spec.type]) {
				this.face_is_user[spec.type] = true;
				__atomic_store_n(&user_font_loaded, true, __ATOMIC_RELEASE);
			} else {
				__atomic_store_n(&user_font_failed, true, __ATOMIC_RELEASE);
			}
		}
		if (!this.face[spec.type]) {
			const char *fallback_name = spec.type == FONT_MINCHO ? DEFAULT_MINCHO_TTF : DEFAULT_GOTHIC_TTF;
			FT_Face fallback = get_fallback_face(spec.type);
			if (!fallback)
				fallback = open_face(fallback_name, 0);
			if (fallback) {
				WARNING("Cannot open font %s; using fallback font", this.name[spec.type]);
				this.face[spec.type] = fallback;
				this.face_is_fallback[spec.type] = true;
			} else {
				SYSERROR("Cannot open font %s", this.name[spec.type]);
			}
		}
	}
	FT_Face face = this.face[spec.type];
	// GBK always denotes Simplified Chinese, so replace an incomplete default
	// primary face with the SC fallback font. Keep an explicitly selected user
	// override as primary so its covered glyphs render directly and only missing
	// codepoints fall back per-glyph in get_glyph().
	if (!this.face_is_user[spec.type] && (this.encoding == GBK || chs_tbl_is_loaded())) {
		if (this.face_has_chs[spec.type] == 0)
			this.face_has_chs[spec.type] = FT_Get_Char_Index(face, 0x8fd9) != 0 ? 1 : -1;
		if (this.face_has_chs[spec.type] < 0) {
			FT_Face cjk = get_fallback_face(spec.type);
			if (cjk)
				face = cjk;
		}
	}

	if (!set_face_size(face, spec, this.name[spec.type]))
		return false;
	font->face = face;
	int ascent = FT_CEIL(face->size->metrics.ascender);
	int descent = -FT_FLOOR(face->size->metrics.descender);
	if (this.face_is_user[spec.type]) {
		// Reserve vertical headroom for the fallback face too so taller CJK
		// fallback glyphs are not clipped when a low-ascent user font is active.
		FT_Face fb = get_fallback_face(spec.type);
		if (fb && fb != face && set_face_size(fb, spec, "fallback")) {
			int fb_ascent = FT_CEIL(fb->size->metrics.ascender);
			int fb_descent = -FT_FLOOR(fb->size->metrics.descender);
			if (fb_ascent > ascent)
				ascent = fb_ascent;
			if (fb_descent > descent)
				descent = fb_descent;
		}
	}
	font->ascent = ascent;
	font->height = ascent + descent;
	return true;
}

// Distance from the top of the character cell to the baseline, the same value
// GDI reports as TEXTMETRIC::tmAscent. The original engine positions text by
// the cell top, so this determines where a glyph lands on the screen.
//
// The games were laid out for MS Gothic / MS Mincho / SimSun, whose cell is
// the ideographic em box. CJK fonts such as Noto Sans/Serif CJK add line
// spacing to usWinAscent (1.16em) and keep the em box in the typo metrics
// (0.88em / -0.12em); use the em box for them, or text sits ~0.28em too low.
// Latin fonts (e.g. DejaVu) keep usWinAscent, as GDI does.
static bool has_cjk_em_box(const TT_OS2 *os2, int upem) {
	enum { CJK_CODE_PAGES = 0x1f << 17 };  // JIS, GBK, Wansung, Big5, Johab
	return os2->version >= 1 && (os2->ulCodePageRange1 & CJK_CODE_PAGES) &&
		os2->sTypoLineGap == 0 && os2->sTypoAscender > 0 &&
		os2->sTypoAscender < os2->usWinAscent &&
		os2->sTypoAscender - os2->sTypoDescender == upem;
}

static int cell_ascent(const Font *font) {
	TT_OS2 *os2 = FT_Get_Sfnt_Table(font->face, FT_SFNT_OS2);
	if (!os2 || os2->version == 0xffff || !os2->usWinAscent)
		return font->ascent;
	int upem = font->face->units_per_EM;
	int ascent = has_cjk_em_box(os2, upem) ? os2->sTypoAscender : os2->usWinAscent;
	return (ascent * font->face->size->metrics.y_ppem + upem / 2) / upem;
}

static int user_font_scale_pct = FONT_USER_SCALE_DEFAULT;
static int user_letter_spacing_pct = FONT_USER_LETTER_SPACING_DEFAULT;
static int user_line_spacing_pct = FONT_USER_LINE_SPACING_DEFAULT;
static int user_overflow_guard_enabled = 1;

int font_cell_overhang(FontSpec spec) {
	Font font;
	if (!font_select(spec, &font))
		return 0;
	return font.ascent - cell_ascent(&font);
}

int font_line_height(FontSpec spec) {
	// At default 100% scale (or shrunk scale), preserve System 3.5's nominal spec.size
	// line pitch across all platforms so bundled CJK fonts (whose usWinAscent+usWinDescent
	// exceed spec.size and are compensated by font_cell_overhang) never inflate line advance.
	if (font_get_user_scale() <= FONT_USER_SCALE_DEFAULT)
		return spec.size;
	Font font;
	if (!font_select(spec, &font))
		return spec.size;
	int overhang = font.ascent - cell_ascent(&font);
	if (overhang < 0)
		overhang = 0;
	int effective_h = font.height - overhang;
	return effective_h > spec.size ? effective_h : spec.size;
}

void font_set_user_line_spacing(int pct) {
	if (pct < FONT_USER_LINE_SPACING_MIN)
		pct = FONT_USER_LINE_SPACING_MIN;
	if (pct > FONT_USER_LINE_SPACING_MAX)
		pct = FONT_USER_LINE_SPACING_MAX;
	__atomic_store_n(&user_line_spacing_pct, pct, __ATOMIC_RELEASE);
}

int font_get_user_line_spacing(void) {
	return __atomic_load_n(&user_line_spacing_pct, __ATOMIC_ACQUIRE);
}

void font_set_overflow_guard_enabled(bool enabled) {
	__atomic_store_n(&user_overflow_guard_enabled, enabled ? 1 : 0, __ATOMIC_RELEASE);
}

bool font_overflow_guard_enabled(void) {
	return __atomic_load_n(&user_overflow_guard_enabled, __ATOMIC_ACQUIRE) != 0;
}

static bool load_glyph(FontSpec spec, FT_Face face, int code) {
	if (FT_Load_Char(face, code, FT_LOAD_DEFAULT))
		return false;
	if (spec.weight == FONT_WEIGHT_BOLD) {
		// Approximate GDI's synthetic bold without changing the advance.
		// Expand outlines before rasterization so antialiased edges are
		// generated only once.
		FT_GlyphSlot slot = face->glyph;
		if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
			// At small sizes, use half-pixel emboldening to better match
			// GDI's synthetic bold for the thin bitmap glyphs of MS Gothic
			// and MS Mincho.
			int xstrength = spec.size <= 22 ? 32 : 64;
			if (FT_Outline_EmboldenXY(&slot->outline, xstrength, 0))
				return false;
		} else if (slot->format == FT_GLYPH_FORMAT_BITMAP) {
			if (FT_GlyphSlot_Own_Bitmap(slot) ||
			    FT_Bitmap_Embolden(ft_library, &slot->bitmap, 64, 0))
				return false;
		}
	}
	return true;
}

static uint32_t glyph_hash(const void *p) {
	const GlyphKey *key = p;
	uint32_t hash = (uint32_t)key->code;
	hash = hash * 31 + key->spec.type;
	hash = hash * 31 + key->spec.weight;
	hash = hash * 31 + key->spec.size;
	return hash * 31 + key->antialias;
}

static bool glyph_key_equal(const void *a, const void *b) {
	const GlyphKey *ka = a;
	const GlyphKey *kb = b;
	return ka->spec.type == kb->spec.type &&
	       ka->spec.weight == kb->spec.weight &&
	       ka->spec.size == kb->spec.size &&
	       ka->code == kb->code && ka->antialias == kb->antialias;
}

static Glyph temporary_glyph;
static uint64_t glyph_destroy_count = 0;

static void glyph_destroy(void *data) {
	Glyph *glyph = data;
	glyph_destroy_count++;
	FT_Bitmap_Done(ft_library, &glyph->bitmap);
	free(glyph);
}

// Load and render a glyph on a cache miss. If allocation fails, return a
// temporary view of the face's glyph slot so text rendering can continue.
static const Glyph *get_glyph(FontSpec spec, FT_Face face, int code, bool antialias) {
	GlyphKey key = {spec, code, antialias};
	const Glyph *cached = cache_get(glyph_cache, &key);
	if (cached)
		return cached;

	FT_Face render_face = face;
	if (code > 0 && FT_Get_Char_Index(face, code) == 0) {
		FT_Face alt = (face == this.face[spec.type])
			? get_fallback_face(spec.type)
			: this.face[spec.type];
		if (alt && FT_Get_Char_Index(alt, code) != 0 && set_face_size(alt, spec, "fallback"))
			render_face = alt;
	}

	if (!load_glyph(spec, render_face, code))
		return NULL;
	FT_GlyphSlot slot = render_face->glyph;
	temporary_glyph.advance = slot->advance.x;
	FT_Bitmap_Init(&temporary_glyph.bitmap);
	if (FT_Render_Glyph(slot, antialias ? FT_RENDER_MODE_NORMAL : FT_RENDER_MODE_MONO))
		return &temporary_glyph;
	temporary_glyph.bitmap_left = slot->bitmap_left;
	temporary_glyph.bitmap_top = slot->bitmap_top;
	temporary_glyph.bitmap = slot->bitmap;

	size_t bitmap_size = slot->bitmap.rows * (size_t)abs(slot->bitmap.pitch);
	size_t cache_size = sizeof(Glyph) + bitmap_size;
	if (cache_size > GLYPH_CACHE_LIMIT)
		return &temporary_glyph;

	Glyph *glyph = calloc(1, sizeof(Glyph));
	if (!glyph)
		return &temporary_glyph;
	FT_Bitmap_Init(&glyph->bitmap);
	if (FT_Bitmap_Copy(ft_library, &slot->bitmap, &glyph->bitmap)) {
		FT_Bitmap_Done(ft_library, &glyph->bitmap);
		free(glyph);
		return &temporary_glyph;
	}
	glyph->advance = slot->advance.x;
	glyph->bitmap_left = slot->bitmap_left;
	glyph->bitmap_top = slot->bitmap_top;
	if (cache_insert(glyph_cache, &key, glyph, cache_size) != CACHE_INSERT_OK) {
		glyph_destroy(glyph);
		return &temporary_glyph;
	}
	return glyph;
}

// Extra advance (26.6 fixed point) added after a glyph for the letter spacing setting.
static inline FT_Pos letter_spacing_extra_pct(FT_Pos advance, int pct) {
	if (pct == FONT_USER_LETTER_SPACING_DEFAULT)
		return 0;
	return (FT_Pos)((long long)advance * (pct - 100) / 100);
}

// Total advance of `str_utf8`, in pixels. A negative `len` means the whole
// string, otherwise only its first `len` bytes are measured.
static int text_width(FontSpec spec, FT_Face face, const char *str_utf8, int len,
		      bool antialias) {
	const char *end = len < 0 ? NULL : str_utf8 + len;
	int ls_pct = font_get_user_letter_spacing();
	FT_Pos pen = 0;  // 26.6

	while (*str_utf8 && (!end || str_utf8 < end)) {
		const Glyph *glyph = get_glyph(spec, face,
		                               utf8_next_codepoint(&str_utf8), antialias);
		if (glyph)
			pen += glyph->advance + letter_spacing_extra_pct(glyph->advance, ls_pct);
	}
	return FT_CEIL(pen);
}

// Composite a rendered glyph into `dst`, which is either an ARGB8888 surface
// (the glyph is drawn in `color`, its coverage scaled by `color.a` becoming the
// alpha value, preserving higher alpha when glyphs overlap) or an INDEX8
// surface (covered pixels are set to the index 1).
static void blit_glyph(const FT_Bitmap *bmp, SDL_Surface *dst, int x, int y, SDL_Color color) {
	if (!bmp->width || !bmp->rows || !bmp->buffer)
		return;
	if (bmp->pixel_mode != FT_PIXEL_MODE_GRAY && bmp->pixel_mode != FT_PIXEL_MODE_MONO)
		return;

	int start_row = y < 0 ? -y : 0;
	int end_row = (int)bmp->rows;
	if (y + end_row > dst->h)
		end_row = dst->h - y;
	int start_col = x < 0 ? -x : 0;
	int end_col = (int)bmp->width;
	if (x + end_col > dst->w)
		end_col = dst->w - x;
	if (start_row >= end_row || start_col >= end_col)
		return;

	int bpp = sdl_SurfaceBytesPerPixel(dst);
	if (bpp == 4) {
		uint32_t rgb = ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b;
		if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY) {
			int count = end_col - start_col;
			if (color.a == 255) {
				for (int row = start_row; row < end_row; row++) {
					const uint8_t *sp = bmp->buffer + row * bmp->pitch + start_col;
					uint32_t *dp = (uint32_t *)((uint8_t *)dst->pixels + (y + row) * dst->pitch) + (x + start_col);
					for (int i = 0; i < count; i++) {
						uint32_t a = sp[i];
						if (a > (dp[i] >> 24))
							dp[i] = (a << 24) | rgb;
					}
				}
			} else {
				for (int row = start_row; row < end_row; row++) {
					const uint8_t *sp = bmp->buffer + row * bmp->pitch + start_col;
					uint32_t *dp = (uint32_t *)((uint8_t *)dst->pixels + (y + row) * dst->pitch) + (x + start_col);
					for (int i = 0; i < count; i++) {
						uint8_t coverage = sp[i];
						if (!coverage)
							continue;
						uint32_t prod = (uint32_t)coverage * color.a + 128u;
						uint32_t a = (prod + (prod >> 8)) >> 8;
						if (a > (dp[i] >> 24))
							dp[i] = (a << 24) | rgb;
					}
				}
			}
		} else {
			uint32_t a = color.a;
			uint32_t pixel = (a << 24) | rgb;
			for (int row = start_row; row < end_row; row++) {
				const uint8_t *src = bmp->buffer + row * bmp->pitch;
				uint32_t *dst_row = (uint32_t *)((uint8_t *)dst->pixels + (y + row) * dst->pitch);
				for (int col = start_col; col < end_col; col++) {
					if (src[col >> 3] & (0x80 >> (col & 7))) {
						uint32_t *dp = dst_row + (x + col);
						if (a > (*dp >> 24))
							*dp = pixel;
					}
				}
			}
		}
	} else {
		if (bmp->pixel_mode == FT_PIXEL_MODE_MONO) {
			for (int row = start_row; row < end_row; row++) {
				const uint8_t *src = bmp->buffer + row * bmp->pitch;
				uint8_t *dst_row = (uint8_t *)dst->pixels + (y + row) * dst->pitch;
				for (int col = start_col; col < end_col; col++) {
					if (src[col >> 3] & (0x80 >> (col & 7)))
						dst_row[x + col] = 1;
				}
			}
		} else {
			for (int row = start_row; row < end_row; row++) {
				const uint8_t *src = bmp->buffer + row * bmp->pitch;
				uint8_t *dst_row = (uint8_t *)dst->pixels + (y + row) * dst->pitch;
				for (int col = start_col; col < end_col; col++) {
					if (src[col])
						dst_row[x + col] = 1;
				}
			}
		}
	}
}

SDL_Surface *font_render_text(FontSpec spec, const char *str_utf8, SDL_Color color, bool antialias) {
	Font font;
	if (!font_select(spec, &font))
		return NULL;

	int ls_pct = font_get_user_letter_spacing();
	const Glyph *stack_glyphs[128];
	const Glyph **glyphs = stack_glyphs;
	size_t nr_glyphs = 0;
	size_t cap_glyphs = sizeof(stack_glyphs) / sizeof(stack_glyphs[0]);
	uint64_t start_evictions = glyph_destroy_count;
	bool can_reuse_glyphs = true;

	FT_Pos pen = 0;       // 26.6
	FT_Pos max_right = 0; // 26.6
	const char *p = str_utf8;
	while (*p) {
		const Glyph *glyph = get_glyph(spec, font.face,
		                               utf8_next_codepoint(&p), antialias);
		if (!glyph)
			continue;
		FT_Pos unscaled_right = pen + glyph->advance;
		if (unscaled_right > max_right)
			max_right = unscaled_right;
		pen += glyph->advance + letter_spacing_extra_pct(glyph->advance, ls_pct);
		if (pen > max_right)
			max_right = pen;
		if (glyph == &temporary_glyph) {
			can_reuse_glyphs = false;
		} else if (can_reuse_glyphs) {
			if (nr_glyphs >= cap_glyphs) {
				size_t new_cap = cap_glyphs * 2;
				const Glyph **next;
				if (glyphs == stack_glyphs) {
					next = malloc(new_cap * sizeof(*next));
					if (next)
						memcpy(next, stack_glyphs, nr_glyphs * sizeof(*next));
				} else {
					next = realloc(glyphs, new_cap * sizeof(*next));
				}
				if (next) {
					glyphs = next;
					cap_glyphs = new_cap;
				} else {
					can_reuse_glyphs = false;
				}
			}
			if (can_reuse_glyphs)
				glyphs[nr_glyphs++] = glyph;
		}
	}
	if (glyph_destroy_count != start_evictions)
		can_reuse_glyphs = false;

	int width = max(FT_CEIL(max_right), 1);

	SDL_Surface *sf;
	if (antialias) {
		sf = sdl_CreateSurface(width, font.height, SDL_PIXELFORMAT_ARGB8888);
		if (sf)
			SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_BLEND);
	} else {
		sf = sdl_CreateSurface(width, font.height, SDL_PIXELFORMAT_INDEX8);
		if (sf) {
			SDL_Color pal[2] = {{0, 0, 0, 0}, {color.r, color.g, color.b, 255}};
			SDL_SetPaletteColors(SDL_GetSurfacePalette(sf), pal, 0, 2);
			SDL_SetSurfaceColorKey(sf, true, 0);
		}
	}
	if (!sf) {
		WARNING("Text rendering failed: %s", SDL_GetError());
		if (glyphs != stack_glyphs)
			free(glyphs);
		return NULL;
	}

	pen = 0;  // 26.6
	if (can_reuse_glyphs) {
		for (size_t i = 0; i < nr_glyphs; i++) {
			const Glyph *glyph = glyphs[i];
			blit_glyph(&glyph->bitmap, sf, FT_FLOOR(pen) + glyph->bitmap_left,
			           font.ascent - glyph->bitmap_top, color);
			pen += glyph->advance + letter_spacing_extra_pct(glyph->advance, ls_pct);
		}
	} else {
		p = str_utf8;
		while (*p) {
			const Glyph *glyph = get_glyph(spec, font.face,
			                               utf8_next_codepoint(&p), antialias);
			if (!glyph)
				continue;
			blit_glyph(&glyph->bitmap, sf, FT_FLOOR(pen) + glyph->bitmap_left,
			           font.ascent - glyph->bitmap_top, color);
			pen += glyph->advance + letter_spacing_extra_pct(glyph->advance, ls_pct);
		}
	}
	if (glyphs != stack_glyphs)
		free(glyphs);
	return sf;
}

void font_measure_text(FontSpec spec, const char *str_utf8, int len, bool antialias,
		       int *w, int *h) {
	if (w) *w = 0;
	if (h) *h = 0;
	Font font;
	if (!font_select(spec, &font))
		return;
	if (h)
		*h = font.height;
	if (w)
		*w = text_width(spec, font.face, str_utf8, len, antialias);
}

void font_init(void) {
	cache_clear(glyph_cache);
	this.antialiase_on = false;

	if (FT_Init_FreeType(&ft_library))
		SYSERROR("Failed to initialize FreeType");
	if (!glyph_cache) {
		CacheOps ops = {
			.key_size = sizeof(GlyphKey),
			.hash = glyph_hash,
			.equal = glyph_key_equal,
			.destroy = glyph_destroy,
		};
		glyph_cache = cache_new(GLYPH_CACHE_LIMIT, &ops);
	}
}

static void clear_primary_face(FontType type) {
	FT_Face face = this.face[type];
	if (face &&
	    face != this.fallback_face[type][0] &&
	    face != this.fallback_face[type][1]) {
		FT_Done_Face(face);
	}
	for (int i = 0; i < 4; i++) {
		if (this.last_size[i].face == face) {
			this.last_size[i].face = NULL;
			this.last_size[i].size = 0;
		}
	}
	this.face[type] = NULL;
	this.face_is_fallback[type] = false;
	this.face_is_user[type] = false;
	this.face_has_chs[type] = 0;
}

void font_fini(void) {
	if (glyph_cache) {
		cache_destroy(glyph_cache);
		glyph_cache = NULL;
	}
	if (ft_library) {
		FT_Done_FreeType(ft_library);
		ft_library = NULL;
	}
	for (int i = 0; i < GZ_FONT_CACHE_MAX; i++) {
		free(gz_font_cache[i].path);
		free(gz_font_cache[i].data);
		gz_font_cache[i].path = NULL;
		gz_font_cache[i].data = NULL;
		gz_font_cache[i].size = 0;
	}
#if defined(_WIN32) || defined(__ANDROID__) || defined(ALICEHUB_OHOS)
	for (int i = 0; i < RW_FONT_CACHE_MAX; i++) {
		free(rw_font_cache[i].key);
		free(rw_font_cache[i].data);
		rw_font_cache[i].key = NULL;
		rw_font_cache[i].data = NULL;
		rw_font_cache[i].size = 0;
	}
#endif
	for (int i = 0; i < TTC_SC_CACHE_MAX; i++) {
		free(ttc_sc_cache[i].path);
		ttc_sc_cache[i].path = NULL;
		ttc_sc_cache[i].sc_index = 0;
	}
	for (int i = 0; i < FONTTYPEMAX; i++) {
		free(user_font_name[i]);
		user_font_name[i] = NULL;
	}
	__atomic_store_n(&user_font_requested, false, __ATOMIC_RELEASE);
	__atomic_store_n(&user_font_loaded, false, __ATOMIC_RELEASE);
	__atomic_store_n(&user_font_failed, false, __ATOMIC_RELEASE);
	__atomic_store_n(&user_font_scale_pct, FONT_USER_SCALE_DEFAULT, __ATOMIC_RELEASE);
	__atomic_store_n(&user_letter_spacing_pct, FONT_USER_LETTER_SPACING_DEFAULT, __ATOMIC_RELEASE);
	__atomic_store_n(&user_line_spacing_pct, FONT_USER_LINE_SPACING_DEFAULT, __ATOMIC_RELEASE);
	__atomic_store_n(&user_overflow_guard_enabled, 1, __ATOMIC_RELEASE);
	memset(&this, 0, sizeof(this));
	this.encoding = SHIFT_JIS;
}

void font_set_encoding(CharacterEncoding encoding) {
	if (this.encoding != encoding) {
		this.encoding = encoding;
		for (int i = 0; i < FONTTYPEMAX; i++) {
			if (this.face_is_fallback[i])
				clear_primary_face(i);
		}
		font_clear_cache();
	}
}

void font_clear_cache(void) {
	if (glyph_cache)
		cache_clear(glyph_cache);
}

void font_set_name_and_index(FontType type, const char *name, int index) {
	if (type >= FONTTYPEMAX) {
		WARNING("Invalid font type %d", type);
		return;
	}
	// Cached glyphs include the font type but not the font file name.
	cache_clear(glyph_cache);
	this.name[type] = name;
	this.index[type] = index;
	clear_primary_face(type);
}

void font_set_antialias(bool enable) {
	this.antialiase_on = enable;
}

bool font_get_antialias(void) {
	return this.antialiase_on;
}

void font_set_user_scale(int pct) {
	if (pct < FONT_USER_SCALE_MIN)
		pct = FONT_USER_SCALE_MIN;
	if (pct > FONT_USER_SCALE_MAX)
		pct = FONT_USER_SCALE_MAX;
	__atomic_store_n(&user_font_scale_pct, pct, __ATOMIC_RELEASE);
}

int font_get_user_scale(void) {
	return __atomic_load_n(&user_font_scale_pct, __ATOMIC_ACQUIRE);
}

int font_scale_size(int base_size) {
	if (base_size <= 0)
		return base_size;
	int pct = font_get_user_scale();
	if (pct == FONT_USER_SCALE_DEFAULT)
		return base_size;
	int scaled = (base_size * pct + 50) / 100;
	return scaled < 6 ? 6 : scaled;
}

void font_set_user_letter_spacing(int pct) {
	if (pct < FONT_USER_LETTER_SPACING_MIN)
		pct = FONT_USER_LETTER_SPACING_MIN;
	if (pct > FONT_USER_LETTER_SPACING_MAX)
		pct = FONT_USER_LETTER_SPACING_MAX;
	__atomic_store_n(&user_letter_spacing_pct, pct, __ATOMIC_RELEASE);
}

int font_get_user_letter_spacing(void) {
	return __atomic_load_n(&user_letter_spacing_pct, __ATOMIC_ACQUIRE);
}

CacheStats font_get_cache_stats(void) {
	return cache_get_stats(glyph_cache);
}

#ifdef __EMSCRIPTEN__
EM_ASYNC_JS(bool, load_mincho_font, (void), {
	return await xsystem35.load_mincho_font();
});
#endif
