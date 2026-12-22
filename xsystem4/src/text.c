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

#include <limits.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/file.h"
#include "system4/fnl.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

#include "gfx/gfx.h"
#include "gfx/font.h"
#ifdef __ANDROID__
#include <SDL.h>
#include <jni.h>
#include <pthread.h>
#include "input.h"
#endif
#if defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
#include <SDL.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include "input.h"
#endif
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
#include "sact.h"
#endif
#include "vm.h"
#include "xsystem4.h"
#if defined(_WIN32) || defined(ALICEHUB_DESKTOP_POSIX)
#include <SDL.h>
#include "input.h"
#include "../../cmake/windows/game_translation.h"
#endif

/*
 * NOTE: There are two different text rendering APIs: SACT2 and DrawGraph.
 *
 *       SACT2 is a stateless API which uses the text_metrics structure.
 *       It is implemented via the single function gfx_render_text and
 *       supports bold and outlined font styles.
 *
 *       DrawGraph is a stateful API that uses the font_metrics structure.
 *       The various gfx_setfont_* and gfx_draw_text* functions implement
 *       this API. It supports bold, underline and strikethrough font
 *       styles and two different rendering modes (pixel map and alpha map)
 */

#define DEFAULT_FONT_GOTHIC "fonts/VL-Gothic-Regular.ttf"
#ifdef ALICEHUB_OHOS
#define DEFAULT_FONT_MINCHO "fonts/mincho.ttf"
#else
#define DEFAULT_FONT_MINCHO "fonts/HanaMinA.ttf"
#endif

#define MAX_FNL_FONTS 32
struct font *font_ttf[2] = {0};
struct font *font_fnl[MAX_FNL_FONTS] = {0};

// Controls whether edge widths are taken into account during text layout.
bool gfx_text_advance_edges = false;

// Modifier letter spacing: scales the font's default character advance (100 = default).
// It only stretches the gap between glyphs; the glyphs themselves keep their size.
static int s_modifier_letter_spacing_pct = 100;

static int s_modifier_line_spacing_pct = 100;
// User-controlled text overflow guard: when disabled none of the automatic wrap/fit
// protections that are normally enabled for enlarged/scaled text are applied.
static int s_overflow_guard_enabled = 1;

static inline float letter_spacing_scale(void)
{
	return (float)__atomic_load_n(&s_modifier_letter_spacing_pct, __ATOMIC_RELAXED) / 100.0f;
}

// Set when a font picked by the user (--font-gothic/--font-mincho) loaded or
// failed to load. Queried by the Android UI (cross-thread) so it can tell the
// player whether the chosen font is actually in use, and checked before
// substituting .fnl bitmap fonts.
static bool user_font_loaded[2] = { false, false };
static bool user_font_failed = false;

#ifdef __SWITCH__
extern struct font *ft_font_load_switch_shared(bool prefer_sc);
#endif

static struct font *load_bundled_font(const char *rel_path)
{
	const char *data_dir = getenv("XSYS4_DATA_DIR");
	char path[PATH_MAX];
	if (data_dir && *data_dir) {
		int n = snprintf(path, sizeof(path), "%s/%s", data_dir, rel_path);
		if (n > 0 && (size_t)n < sizeof(path)) {
			struct font *font = ft_font_load(path);
			if (font)
				return font;
		}
		n = snprintf(path, sizeof(path), "%s/xsystem4/%s", data_dir, rel_path);
		if (n > 0 && (size_t)n < sizeof(path)) {
			struct font *font = ft_font_load(path);
			if (font)
				return font;
		}
	}
	int n = snprintf(path, sizeof(path), XSYS4_DATA_DIR "/%s", rel_path);
	if (n > 0 && (size_t)n < sizeof(path)) {
		struct font *font = ft_font_load(path);
		if (font)
			return font;
	}
#ifdef __SWITCH__
	n = snprintf(path, sizeof(path), "sdmc:/switch/alicehub/assets/%s", rel_path);
	if (n > 0 && (size_t)n < sizeof(path)) {
		struct font *font = ft_font_load(path);
		if (font)
			return font;
	}
#elif defined(__vita__)
	n = snprintf(path, sizeof(path), "app0:/assets/%s", rel_path);
	if (n > 0 && (size_t)n < sizeof(path)) {
		struct font *font = ft_font_load(path);
		if (font)
			return font;
	}
	n = snprintf(path, sizeof(path), "app0:assets/%s", rel_path);
	if (n > 0 && (size_t)n < sizeof(path)) {
		struct font *font = ft_font_load(path);
		if (font)
			return font;
	}
#elif defined(__EMSCRIPTEN__)
	n = snprintf(path, sizeof(path), "/%s", rel_path);
	if (n > 0 && (size_t)n < sizeof(path)) {
		struct font *font = ft_font_load(path);
		if (font)
			return font;
	}
	if (strcmp(rel_path, DEFAULT_FONT_GOTHIC) == 0) {
		struct font *font = ft_font_load("/fonts/MTLc3m.ttf");
		if (font)
			return font;
	}
#endif
	return ft_font_load(rel_path);
}

static struct font *load_font(enum font_face type)
{
	static const char *local_font_paths[] = {
		[FONT_GOTHIC] = DEFAULT_FONT_GOTHIC,
		[FONT_MINCHO] = DEFAULT_FONT_MINCHO
	};
	static const char *gbk_gothic_paths[] = {
#ifdef __ANDROID__
		"/system/fonts/NotoSansCJK-Regular.ttc",
		"/system/fonts/NotoSansSC-Regular.otf",
		"/system/fonts/NotoSansSC-VF.ttf",
		"/system/fonts/NotoSansHans-Regular.otf",
		"/system/fonts/SourceHanSansCN-Regular.otf",
		"/system/fonts/MiSans-Regular.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/DroidSansFallback.ttf",
#elif defined(ALICEHUB_OHOS)
		"/system/fonts/HarmonyOS_Sans_SC.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/HarmonyOS_Sans_TC.ttf",
		"/system/fonts/HarmonyOS_Sans.ttf",
		"/system/fonts/NotoSansCJK-Regular.ttc",
#elif defined(__vita__)
		"app0:/assets/fonts/HanaMinA.ttf",
		"app0:/assets/fonts/VL-Gothic-Regular.ttf",
#elif defined(__EMSCRIPTEN__)
		"/fonts/NotoSansCJK-Regular.ttc",
		"/fonts/HanaMinA.ttf",
#else
		"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc",
		"/usr/share/fonts/opentype/noto/NotoSansCJKsc-Regular.otf",
		"/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
#endif
	};
	static const char *gbk_mincho_paths[] = {
#ifdef __ANDROID__
		"/system/fonts/NotoSerifCJK-Regular.ttc",
#elif defined(ALICEHUB_OHOS)
		"/system/fonts/HarmonyOS_Sans_SC.ttf",
		"/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
		"/system/fonts/HarmonyOS_Sans_TC.ttf",
		"/system/fonts/HarmonyOS_Sans.ttf",
		"/system/fonts/NotoSansCJK-Regular.ttc",
#elif defined(__vita__)
		"app0:/assets/fonts/HanaMinA.ttf",
		"app0:/assets/fonts/VL-Gothic-Regular.ttf",
#elif defined(__EMSCRIPTEN__)
		"/fonts/NotoSansCJK-Regular.ttc",
		"/fonts/HanaMinA.ttf",
#else
		"/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc",
		"/usr/share/fonts/truetype/noto/NotoSerifCJK-Regular.ttc",
#endif
	};

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_LINUX) || defined(__EMSCRIPTEN__) || defined(ALICEHUB_OHOS)
	static const char *const default_font_env[2][2] = {
		{ [FONT_GOTHIC] = "XSYSTEM4_FONT_GOTHIC", [FONT_MINCHO] = "XSYSTEM4_FONT_MINCHO" },
		{ [FONT_GOTHIC] = "XSYSTEM4_FONT_GOTHIC_SC", [FONT_MINCHO] = "XSYSTEM4_FONT_MINCHO_SC" },
	};
#endif

	struct font *font;
	bool use_sc_fonts = sys4_text_is_gbk || sys4_has_mai_word_table();
#if defined(__ANDROID__) || defined(ALICEHUB_OHOS)
	const char *ai_inject_env = getenv("XSYSTEM4_AI_INJECT_FONTS");
	if (ai_inject_env && strcmp(ai_inject_env, "1") == 0)
		use_sc_fonts = true;
#endif
	user_font_loaded[type] = false;
	// user specified font
	if (config.font_paths[type] && (font = ft_font_load(config.font_paths[type]))) {
		user_font_loaded[type] = true;
#if defined(__ANDROID__) || defined(ALICEHUB_OHOS)
		// The picked font may not cover every glyph the game uses (kana, CJK
		// punctuation, symbols); fall back to a system CJK or bundled face for
		// missing codepoints instead of rendering blanks.
		struct font *fallback = NULL;
#ifdef ALICEHUB_OHOS
		const char *env_fallback = getenv("XSYSTEM4_FONT_FALLBACK");
		if (env_fallback && *env_fallback && strcmp(env_fallback, config.font_paths[type]) != 0)
			fallback = ft_font_load(env_fallback);
#endif
		if (!fallback && type == FONT_MINCHO) {
			for (size_t i = 0; i < sizeof(gbk_mincho_paths) / sizeof(gbk_mincho_paths[0]); i++) {
				if (!strcmp(gbk_mincho_paths[i], config.font_paths[type]))
					continue;
				if ((fallback = ft_font_load(gbk_mincho_paths[i])))
					break;
			}
		}
		if (!fallback) {
			for (size_t i = 0; i < sizeof(gbk_gothic_paths) / sizeof(gbk_gothic_paths[0]); i++) {
				if (!strcmp(gbk_gothic_paths[i], config.font_paths[type]))
					continue;
				if ((fallback = ft_font_load(gbk_gothic_paths[i])))
					break;
			}
		}
		if (!fallback)
			fallback = load_bundled_font(local_font_paths[type]);
		if (fallback)
			ft_font_set_fallback(font, fallback);
#elif defined(ALICEHUB_WINDOWS) || defined(__EMSCRIPTEN__) || defined(__vita__)
		const char *env_fallback = getenv("XSYSTEM4_FONT_FALLBACK");
		if (env_fallback && *env_fallback && strcmp(env_fallback, config.font_paths[type]) != 0)
			ft_font_set_fallback(font, ft_font_load(env_fallback));
#ifdef __EMSCRIPTEN__
		else {
			struct font *fb = NULL;
			if (strcmp("/fonts/NotoSansCJK-Regular.ttc", config.font_paths[type]) != 0)
				fb = ft_font_load("/fonts/NotoSansCJK-Regular.ttc");
			if (!fb && strcmp("/fonts/HanaMinA.ttf", config.font_paths[type]) != 0)
				fb = ft_font_load("/fonts/HanaMinA.ttf");
			if (fb)
				ft_font_set_fallback(font, fb);
		}
#endif
#endif
		return font;
	}
	if (config.font_paths[type]) {
		// The user picked this font but FreeType could not open it; the engine keeps
		// going with its built-in font instead of showing no text at all.
		__atomic_store_n(&user_font_failed, true, __ATOMIC_RELEASE);
	}
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_LINUX) || defined(__EMSCRIPTEN__) || defined(ALICEHUB_OHOS)
	// platform default set by the launcher
	const char *env_font = getenv(default_font_env[use_sc_fonts][type]);
	if (env_font && *env_font && (font = ft_font_load(env_font))) {
		struct font *fallback = NULL;
		bool skip_default_fallback = false;
#if defined(ALICEHUB_LINUX) || defined(__EMSCRIPTEN__) || defined(ALICEHUB_OHOS)
		const char *env_fallback = getenv("XSYSTEM4_FONT_FALLBACK");
		if (env_fallback && *env_fallback) {
			if (strcmp(env_fallback, env_font) != 0)
				fallback = ft_font_load(env_fallback);
			else
				skip_default_fallback = true;
		}
#endif
		if (!fallback && !skip_default_fallback)
			fallback = load_bundled_font(local_font_paths[FONT_MINCHO]);
		ft_font_set_fallback(font, fallback);
		return font;
	}
#endif
	if (use_sc_fonts) {
		const char *const *paths = type == FONT_GOTHIC ? gbk_gothic_paths : gbk_mincho_paths;
		size_t nr_paths = type == FONT_GOTHIC
			? sizeof(gbk_gothic_paths) / sizeof(gbk_gothic_paths[0])
			: sizeof(gbk_mincho_paths) / sizeof(gbk_mincho_paths[0]);
		for (size_t i = 0; i < nr_paths; i++) {
			if ((font = ft_font_load(paths[i]))) {
#if defined(ALICEHUB_LINUX) || defined(__EMSCRIPTEN__) || defined(ALICEHUB_OHOS)
				const char *env_fallback = getenv("XSYSTEM4_FONT_FALLBACK");
				if (env_fallback && *env_fallback && strcmp(env_fallback, paths[i]) != 0)
					ft_font_set_fallback(font, ft_font_load(env_fallback));
#endif
				return font;
			}
		}
		if ((font = load_bundled_font(local_font_paths[FONT_MINCHO])))
			return font;
#ifdef __SWITCH__
		if ((font = ft_font_load_switch_shared(true)))
			return font;
#endif
	}
	// installed / relocatable / local default font
	if ((font = load_bundled_font(local_font_paths[type]))) {
#if defined(__ANDROID__) || defined(ALICEHUB_OHOS)
		struct font *fallback = NULL;
#ifdef ALICEHUB_OHOS
		const char *env_fallback = getenv("XSYSTEM4_FONT_FALLBACK");
		if (env_fallback && *env_fallback)
			fallback = ft_font_load(env_fallback);
#endif
		if (!fallback && type == FONT_MINCHO) {
			for (size_t i = 0; i < sizeof(gbk_mincho_paths) / sizeof(gbk_mincho_paths[0]); i++) {
				if ((fallback = ft_font_load(gbk_mincho_paths[i])))
					break;
			}
		}
		if (!fallback) {
			for (size_t i = 0; i < sizeof(gbk_gothic_paths) / sizeof(gbk_gothic_paths[0]); i++) {
				if ((fallback = ft_font_load(gbk_gothic_paths[i])))
					break;
			}
		}
		if (fallback)
			ft_font_set_fallback(font, fallback);
#endif
#if defined(ALICEHUB_LINUX) || defined(__EMSCRIPTEN__)
		const char *env_fallback = getenv("XSYSTEM4_FONT_FALLBACK");
		if (env_fallback && *env_fallback)
			ft_font_set_fallback(font, ft_font_load(env_fallback));
#endif
		return font;
	}
#ifdef __SWITCH__
	if ((font = ft_font_load_switch_shared(use_sc_fonts)))
		return font;
#endif
#ifdef ALICEHUB_OHOS
	{
		const char *const *sys_paths = type == FONT_GOTHIC ? gbk_gothic_paths : gbk_mincho_paths;
		size_t nr_sys = type == FONT_GOTHIC
			? sizeof(gbk_gothic_paths) / sizeof(gbk_gothic_paths[0])
			: sizeof(gbk_mincho_paths) / sizeof(gbk_mincho_paths[0]);
		for (size_t i = 0; i < nr_sys; i++) {
			if ((font = ft_font_load(sys_paths[i])))
				return font;
		}
		static const char *const ohos_bundled_fallbacks[] = {
			"fonts/mincho.ttf",
			"fonts/VL-Gothic-Regular.ttf",
			"fonts/MTLc3m.ttf",
		};
		for (size_t i = 0; i < sizeof(ohos_bundled_fallbacks) / sizeof(ohos_bundled_fallbacks[0]); i++) {
			if ((font = load_bundled_font(ohos_bundled_fallbacks[i])))
				return font;
		}
	}
#endif
	ERROR("Failed to load %s font", type == FONT_GOTHIC ? "gothic" : "mincho");
}

static bool font_initialized = false;
#if ALICEHUB_HAS_TEXT_TRANSLATE
static bool s_ai_inject_fonts_env = false;
#endif
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
static struct fnl *session_fnl;
#endif

// Chinese releases (UTF-8, GBK, or CHS.TBL) substitute a TTF for .fnl bitmap
// fonts, whose glyphs fill only part of the cell (e.g. 0.56–0.81 of cell height).
// Scale each .fnl face index to match its original glyph width/height ratio and
// vertically center it within the cell so text matches the original layout.
static float fnl_substitute_scales[MAX_FNL_FONTS];
static unsigned fnl_substitute_count = 0;

static uint32_t read_le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool fnl_uses_ttf_substitute(void)
{
	// Only bypass a usable .fnl bitmap library when a user-picked Gothic TTF
	// actually loaded (get_font() routes .fnl face >= 256 to font_ttf[FONT_GOTHIC]).
#if ALICEHUB_HAS_TEXT_TRANSLATE
	if (text_inject_is_enabled() || s_ai_inject_fonts_env)
		return true;
#endif
	return sys4_text_is_gbk || sys4_has_mai_word_table() || !config.fnl_path
		|| user_font_loaded[FONT_GOTHIC];
}

static void set_fnl_substitute_scales(const float *scales, unsigned count)
{
	if (count > MAX_FNL_FONTS)
		count = MAX_FNL_FONTS;
	for (unsigned i = 0; i < count; i++)
		fnl_substitute_scales[i] = scales[i];
	fnl_substitute_count = count;
}

static void apply_fallback_fnl_substitute_scale(void)
{
	// Fallback ratios measured from each title's original *Font.fnl (full-width glyph
	// width / cell height) for packages that omit the .fnl (Evenicle 2 Rance, Evenicle
	// Gaiden) or repacks with stripped *Font.fnl files. Games whose face >= 256 uses
	// native 1.0x TTF sizing (Rance 10, Okusama, Dohna Dohna) stay unscaled.
	if (game_night_remaster) {
		static const float s[] = { 163.f / 288.f, 149.f / 192.f, 154.f / 192.f, 159.f / 192.f, 156.f / 192.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_evenicle2 || game_evenicle2_rance) {
		static const float s[] = { 159.f / 200.f, 118.f / 176.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_evenicle || game_evenicle_rance || game_evenicle_gaiden) {
		static const float s[] = { 190.f / 272.f, 87.f / 112.f, 77.f / 96.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_ixseal) {
		static const float s[] = { 293.f / 440.f, 154.f / 240.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_oyakorankan) {
		static const float s[] = { 43.f / 56.f, 84.f / 120.f, 61.f / 80.f, 107.f / 160.f, 89.f / 136.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_tsumamigui3 || game_tsumamigui3_jun || game_tsumamigui3_ntr) {
		static const float s[] = { 129.f / 192.f, 112.f / 160.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_haharanman) {
		static const float s[] = { 123.f / 160.f, 152.f / 200.f, 131.f / 160.f, 104.f / 160.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_rance01) {
		static const float s[] = { 309.f / 384.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_rance03) {
		static const float s[] = { 268.f / 384.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_rance8) {
		static const float s[] = { 134.f / 192.f, 149.f / 192.f, 90.f / 128.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	} else if (game_rance9) {
		static const float s[] = { 120.f / 160.f, 101.f / 144.f, 128.f / 168.f, 148.f / 224.f, 145.f / 224.f, 109.f / 200.f };
		set_fnl_substitute_scales(s, sizeof(s) / sizeof(s[0]));
	}
}

static float get_fnl_substitute_scale(unsigned face)
{
	if (face <= 255 || !fnl_uses_ttf_substitute() || !fnl_substitute_count)
		return 1.0f;
	unsigned idx = face - 256;
	return idx < fnl_substitute_count ? fnl_substitute_scales[idx] : fnl_substitute_scales[0];
}

int gfx_get_fnl_substitute_y_pad(unsigned face, float size)
{
	float scale = get_fnl_substitute_scale(face);
	if (scale >= 0.999f || size <= 0.0f)
		return 0;
	float scaled = roundf(max(1.0f, size * scale));
	int pad = (int)lroundf((size - scaled) * 0.5f);
	return pad > 0 ? pad : 0;
}

// Reads only the metrics it needs, with bounds checks: fnl_open() exits on a
// damaged index, and the .fnl is otherwise unused when TTF stands in for it.
static void init_fnl_substitute_scale(void)
{
	fnl_substitute_count = 0;
	for (unsigned i = 0; i < MAX_FNL_FONTS; i++)
		fnl_substitute_scales[i] = 1.0f;
	// The Rance 03 CN release draws its TTF at the full requested size; its
	// Japanese *Font.fnl ratio (0.70) shrinks the text and offsets its layout.
	if (!fnl_uses_ttf_substitute() || (game_rance03 && sys4_text_is_gbk))
		return;
	if (!config.fnl_path) {
		apply_fallback_fnl_substitute_scale();
		return;
	}
	FILE *f = file_open_utf8(config.fnl_path, "rb");
	if (!f) {
		apply_fallback_fnl_substitute_scale();
		return;
	}
	uint8_t header[16];
	uint8_t *index = NULL;
	if (fread(header, sizeof(header), 1, f) != 1 || memcmp(header, "FNA\0", 4))
		goto out;
	uint32_t index_size = read_le32(header + 12);
	if (index_size < 4 || index_size > (64u << 20))
		goto out;
	index = xmalloc(index_size);
	if (fread(index, index_size, 1, f) != 1)
		goto out;
	// nr_fonts, then per font: nr_faces, then per face: height, uk, nr_glyphs, glyphs[10 bytes]
	uint32_t nr_fonts = read_le32(index);
	size_t pos = 4;
	unsigned g_primary = fnl_char_to_index(0x8a6d); // 確 (full-width)
	unsigned g_fallback = fnl_char_to_index(0x889f); // 亜 (full-width)
	for (uint32_t fi = 0; fi < nr_fonts && fi < MAX_FNL_FONTS; fi++) {
		if (index_size - pos < 4)
			break;
		uint32_t nr_faces = read_le32(index + pos);
		pos += 4;
		uint32_t best_height = 0;
		unsigned best_width = 0;
		bool ok = true;
		for (uint32_t i = 0; i < nr_faces; i++) {
			if (index_size - pos < 12) {
				ok = false;
				break;
			}
			uint32_t height = read_le32(index + pos);
			uint32_t nr_glyphs = read_le32(index + pos + 8);
			size_t glyphs = pos + 12;
			if (nr_glyphs > (index_size - glyphs) / 10) {
				ok = false;
				break;
			}
			pos = glyphs + (size_t)nr_glyphs * 10;
			if (height > best_height) {
				unsigned width = 0;
				if (g_primary < nr_glyphs) {
					size_t off = glyphs + (size_t)g_primary * 10;
					if (read_le32(index + off + 2))
						width = index[off] | ((unsigned)index[off + 1] << 8);
				}
				if (!width && g_fallback < nr_glyphs) {
					size_t off = glyphs + (size_t)g_fallback * 10;
					if (read_le32(index + off + 2))
						width = index[off] | ((unsigned)index[off + 1] << 8);
				}
				if (width) {
					best_height = height;
					best_width = width;
				}
			}
		}
		if (!ok)
			break;
		if (best_height && best_width && best_width < best_height)
			fnl_substitute_scales[fi] = (float)best_width / (float)best_height;
		fnl_substitute_count = fi + 1;
	}
out:
	free(index);
	fclose(f);
	if (!fnl_substitute_count)
		apply_fallback_fnl_substitute_scale();
}

void gfx_font_init(void)
{
	if (__atomic_load_n(&font_initialized, __ATOMIC_ACQUIRE))
		return;
	__atomic_store_n(&user_font_failed, false, __ATOMIC_RELEASE);
#if ALICEHUB_HAS_TEXT_TRANSLATE
	const char *ai_inject_env = getenv("XSYSTEM4_AI_INJECT_FONTS");
	s_ai_inject_fonts_env = (ai_inject_env && strcmp(ai_inject_env, "1") == 0);
#endif
	const char *env_ls = getenv("XSYS4_LETTER_SPACING");
	if (env_ls && env_ls[0])
		gfx_set_letter_spacing_pct(atoi(env_ls));
	const char *env_lh = getenv("XSYS4_LINE_SPACING");
	if (env_lh && env_lh[0])
		gfx_set_line_spacing_pct(atoi(env_lh));
	const char *env_og = getenv("XSYS4_OVERFLOW_GUARD");
	if (env_og && env_og[0])
		gfx_set_overflow_guard_enabled(atoi(env_og) != 0);
	ft_font_init();
	font_ttf[FONT_GOTHIC] = load_font(FONT_GOTHIC);
	font_ttf[FONT_MINCHO] = load_font(FONT_MINCHO);
	init_fnl_substitute_scale();

	if (config.fnl_path && !fnl_uses_ttf_substitute()) {
		struct fnl *fnl = fnl_open(config.fnl_path);
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
		session_fnl = fnl;
#endif
		if (!fnl)
			ERROR("Failed to load .fnl font library '%s'", config.fnl_path);
		if (!fnl->nr_fonts)
			ERROR("No fonts in .fnl font library '%s'", config.fnl_path);
		for (unsigned i = 0; i < fnl->nr_fonts && i < MAX_FNL_FONTS; i++) {
			font_fnl[i] = fnl_font_load(fnl, i);
		}
	}
	if ((config.fnl_path || fnl_substitute_count || (ain && ain->version >= 12)) && !game_rance7_mg)
		gfx_text_advance_edges = true;
	__atomic_store_n(&font_initialized, true, __ATOMIC_RELEASE);
}

static struct font *get_font(unsigned face)
{
	if (face > 255) {
		if (fnl_uses_ttf_substitute())
			return font_ttf[0];
		face -= 256;
		if (face >= MAX_FNL_FONTS || !font_fnl[face]) {
			WARNING("Invalid fnl face: %u", face);
			return font_ttf[0];
		}
		return font_fnl[face];
	}
	if (face > 1)
		return font_ttf[0];
	return font_ttf[face];
}

struct font_size *gfx_font_get_size(unsigned face, float size)
{
	struct font *font = get_font(face);
	float scale = get_fnl_substitute_scale(face);
	if (scale < 0.999f && size > 0.0f)
		size = max(1.0f, size * scale);
	return font->get_size(font, size);
}

static struct font_size *text_style_font_size(struct text_style *ts)
{
#if ALICEHUB_HAS_TEXT_TRANSLATE
	if (ts->font_size && text_inject_is_enabled() &&
			ts->font_size->font && ts->font_size->font->charmap == CHARMAP_SJIS) {
		if (fnl_substitute_count == 0)
			init_fnl_substitute_scale();
		ts->font_size = NULL;
	}
#endif
	if (ts->font_size)
		return ts->font_size;
	return ts->font_size = gfx_font_get_size(ts->face, ts->size);
}

#ifndef MAX_CACHED_GLYPHS_PER_SIZE
#ifdef __SWITCH__
#define MAX_CACHED_GLYPHS_PER_SIZE 1024
#else
#define MAX_CACHED_GLYPHS_PER_SIZE 4096
#endif
#endif

static uint64_t glyph_lru_clock = 0;

struct glyph_cache_tracker {
	struct font_size *fs;
	unsigned count;
};

static struct glyph_cache_tracker *glyph_cache_trackers = NULL;
static size_t nr_glyph_cache_trackers = 0;
static size_t cap_glyph_cache_trackers = 0;

static unsigned *get_glyph_cache_count(struct font_size *fs)
{
	for (size_t i = 0; i < nr_glyph_cache_trackers; i++) {
		if (glyph_cache_trackers[i].fs == fs)
			return &glyph_cache_trackers[i].count;
	}
	if (nr_glyph_cache_trackers == cap_glyph_cache_trackers) {
		cap_glyph_cache_trackers = cap_glyph_cache_trackers ? cap_glyph_cache_trackers * 2 : 16;
		glyph_cache_trackers = xrealloc(glyph_cache_trackers,
			cap_glyph_cache_trackers * sizeof(*glyph_cache_trackers));
	}
	struct glyph_cache_tracker *t = &glyph_cache_trackers[nr_glyph_cache_trackers++];
	t->fs = fs;
	t->count = 0;
	return &t->count;
}

static void free_cached_glyph(void *val)
{
	struct glyph *g = val;
	if (!g)
		return;
	for (size_t i = 0; i < sizeof(g->t) / sizeof(g->t[0]); i++) {
		if (g->atlas_page_plus1[i] == 0)
			gfx_delete_texture(&g->t[i]);
	}
	free(g);
}

struct glyph_evict_entry {
	int key;
	struct glyph *g;
	uint64_t last_used;
};

struct glyph_evict_list {
	struct glyph_evict_entry *items;
	size_t count;
	size_t cap;
};

static void collect_glyph_slot(struct ht_slot *slot, void *data)
{
	if (!slot || !slot->value)
		return;
	struct glyph_evict_list *list = data;
	if (list->count == list->cap) {
		size_t ncap = list->cap ? list->cap * 2 : 256;
		list->items = xrealloc(list->items, ncap * sizeof(*list->items));
		list->cap = ncap;
	}
	struct glyph *g = slot->value;
	list->items[list->count++] = (struct glyph_evict_entry){
		.key = slot->ikey,
		.g = g,
		.last_used = g->last_used,
	};
}

static int compare_glyph_evict_entry(const void *a, const void *b)
{
	const struct glyph_evict_entry *ga = a;
	const struct glyph_evict_entry *gb = b;
	if (ga->last_used < gb->last_used)
		return -1;
	if (ga->last_used > gb->last_used)
		return 1;
	if (ga->key < gb->key)
		return -1;
	if (ga->key > gb->key)
		return 1;
	return 0;
}

static void evict_oldest_glyphs(struct font_size *size, unsigned *cached_count)
{
	struct glyph_evict_list list = {0};
	ht_foreach(size->glyph_table, collect_glyph_slot, &list);
	if (list.count == 0) {
		*cached_count = 0;
		free(list.items);
		return;
	}
	qsort(list.items, list.count, sizeof(*list.items), compare_glyph_evict_entry);
	size_t nr_evict = list.count / 4;
	if (nr_evict == 0)
		nr_evict = 1;
	for (size_t i = 0; i < nr_evict; i++)
		free_cached_glyph(list.items[i].g);

	struct hash_table *new_table = ht_create(MAX_CACHED_GLYPHS_PER_SIZE);
	for (size_t i = nr_evict; i < list.count; i++) {
		struct ht_slot *s = ht_put_int(new_table, list.items[i].key, NULL);
		s->value = list.items[i].g;
	}
	ht_free_int(size->glyph_table);
	size->glyph_table = new_table;
	*cached_count = (unsigned)(list.count - nr_evict);
	free(list.items);
}

static struct glyph *font_get_glyph(struct font_size *size, uint32_t code, enum font_weight weight)
{
	if (!size)
		return NULL;
	if (!size->glyph_table)
		size->glyph_table = ht_create(MAX_CACHED_GLYPHS_PER_SIZE);
	unsigned *cached_count = get_glyph_cache_count(size);
	// return cached glyph if available
	struct ht_slot *slot = ht_put_int(size->glyph_table, code, NULL);
	if (slot->value) {
		struct glyph *cached = slot->value;
		if (cached->atlas_page_plus1[weight] > 0) {
			if (GFX_HAS_OPTIONAL_FN(gfx_glyph_atlas_is_valid)
					&& gfx_glyph_atlas_is_valid(cached->atlas_page_plus1[weight] - 1,
						cached->atlas_gen[weight], &cached->t[weight])) {
				cached->last_used = ++glyph_lru_clock;
				return cached;
			}
			cached->t[weight] = (Texture){0};
			cached->rect[weight] = (Rectangle){0};
			cached->atlas_page_plus1[weight] = 0;
			cached->atlas_gen[weight] = 0;
			cached->atlas_rect[weight] = (Rectangle){0};
		} else {
			gfx_remap_texture(&cached->t[weight]);
			if (cached->t[weight].handle) {
				cached->last_used = ++glyph_lru_clock;
				return cached;
			}
		}
	}
	if (!slot->value && *cached_count >= MAX_CACHED_GLYPHS_PER_SIZE) {
		evict_oldest_glyphs(size, cached_count);
		slot = ht_put_int(size->glyph_table, code, NULL);
	}
	// alloc if necessary
	if (!slot->value) {
		slot->value = xcalloc(1, sizeof(struct glyph));
		(*cached_count)++;
	}
	// render glyph
	if (GFX_HAS_OPTIONAL_FN(gfx_glyph_atlas_clear_last_alloc))
		gfx_glyph_atlas_clear_last_alloc();
	if (!size->font->get_glyph(size, slot->value, code, weight))
		return NULL;
	struct glyph *g = slot->value;
	int apage = -1;
	uint32_t agen = 0;
	Rectangle arect = { 0, 0, g->t[weight].w, g->t[weight].h };
	if (GFX_HAS_OPTIONAL_FN(gfx_glyph_atlas_take_last_alloc)
			&& gfx_glyph_atlas_take_last_alloc(&apage, &agen, &arect)) {
		g->atlas_page_plus1[weight] = apage + 1;
		g->atlas_gen[weight] = agen;
		g->atlas_rect[weight] = arect;
	} else {
		g->atlas_page_plus1[weight] = 0;
		g->atlas_gen[weight] = 0;
		g->atlas_rect[weight] = (Rectangle){ 0, 0, g->t[weight].w, g->t[weight].h };
	}
	g->last_used = ++glyph_lru_clock;
	return g;
}

static float font_size_char(struct font_size *size, uint32_t code)
{
	return size ? size->font->size_char(size, code) : 0.0f;
}

static uint32_t char_to_code(const char *ch, enum charmap charmap)
{
	if (SJIS_2BYTE(*ch) && ch[1] == '\0')
		return (uint8_t)*ch;
	if (charmap == CHARMAP_SJIS)
		return sjis_code(ch);
	int c;
	mai_sjis_char2unicode(ch, &c);
	if (c == '^' && game_rance02_mg)
		return 0xE9; // é
	// half-width katakana 'no' (ﾉ)
	if (c == 0xFF89 && game_rance6_mg)
		return 0xE9; // é
	return c;
}

float gfx_size_char_unstyled(struct text_style *ts, const char *ch)
{
	struct font_size *size = text_style_font_size(ts);
	if (!size)
		return 0.0f;
	return font_size_char(size, char_to_code(ch, size->font->charmap));
}

float gfx_size_char(struct text_style *ts, const char *ch)
{
	float w = gfx_size_char_unstyled(ts, ch);
	if (gfx_text_advance_edges)
		w += text_style_side_pad(ts->edge_left, ts->bold_width)
			+ text_style_side_pad(ts->edge_right, ts->bold_width);
	return w * ts->scale_x * letter_spacing_scale();
}

static inline bool text_edge_outer_only(void)
{
	// MangaGamer's English Rance 03 sizes outlined UI text canvases without adding
	// extra outline padding (beyond bold_width) to every character advance, while
	// Parts@initAsText still sets bold_width > 0 and char_space = -2 expecting
	// 2 * ceil(bold_width) per character to cancel out char_space. Keep bold_width
	// padding per character and apply only the extra outline extent once around
	// the string boundary so outlines stay intact without clipping (#377) or
	// squishing text (#387).
	return game_rance03_mg && gfx_text_advance_edges;
}

float gfx_size_text(struct text_style *ts, const char *text)
{
	struct font_size *size = text_style_font_size(ts);
	if (!size)
		return 0.0f;
	bool outer_only = text_edge_outer_only();
	float edge_advance = gfx_text_advance_edges
		? text_style_per_char_side_pad(ts->edge_left, ts->bold_width, outer_only)
			+ text_style_per_char_side_pad(ts->edge_right, ts->bold_width, outer_only)
		: 0.0f;
	float x = 0.0f;
	bool has_chars = *text != '\0';
	while (*text) {
		x += font_size_char(size, char_to_code(text, size->font->charmap)) * letter_spacing_scale();
		x += edge_advance;
		text += (SJIS_2BYTE(*text) && text[1] != '\0') ? 2 : 1;
	}
	if (outer_only && has_chars) {
		x += text_style_outer_extra_side_pad(ts->edge_left, ts->bold_width, true)
			+ text_style_outer_extra_side_pad(ts->edge_right, ts->bold_width, true);
	}
	return x * ts->scale_x;
}

float gfx_get_actual_font_size(unsigned face, float size)
{
	struct font *font = get_font(face);
	float scale = get_fnl_substitute_scale(face);
	if (scale < 0.999f && size > 0.0f)
		size = max(1.0f, size * scale);
	return font->get_actual_size(font, size);
}

float gfx_get_actual_font_size_round_down(unsigned face, float size)
{
	struct font *font = get_font(face);
	float scale = get_fnl_substitute_scale(face);
	if (scale < 0.999f && size > 0.0f)
		size = max(1.0f, size * scale);
	return font->get_actual_size_round_down(font, size);
}

float _gfx_render_text(Texture *dst, char *msg, struct text_render_metrics *tm)
{
	if (!tm || !tm->font_size || !msg)
		return 0.0f;
	float pos_x = tm->x;
	int pos_y = tm->y + tm->font_size->y_offset;
	bool pin = dst && dst->handle && dst != gfx_main_surface();
	if (pin)
		gfx_begin_draw_target(dst);
	bool has_batch_api = GFX_HAS_OPTIONAL_FN(gfx_glyph_batch_begin);
	bool batch_active = has_batch_api
		&& gfx_glyph_batch_begin(dst, tm->color, tm->edge_width, (int)tm->mode);

	while (*msg) {
		// get glyph for character
		float scale_x = *msg == ' ' ? tm->space_scale_x : tm->scale_x;
		float draw_scale_x = scale_x * config.text_x_scale;
		float edge_spacing = tm->edge_spacing * draw_scale_x;
		pos_x += edge_spacing;
		uint32_t code = char_to_code(msg, tm->font_size->font->charmap);
		msg += (SJIS_2BYTE(*msg) && msg[1] != '\0') ? 2 : 1;
		struct glyph *glyph = font_get_glyph(tm->font_size, code, tm->weight);
		if (!glyph)
			continue;

		// render glyph
		Texture *t = &glyph->t[tm->weight];
		Rectangle rect = glyph->rect[tm->weight];
		if (has_batch_api) {
			if (batch_active) {
				Rectangle tile = glyph->atlas_page_plus1[tm->weight] > 0
					? glyph->atlas_rect[tm->weight]
					: (Rectangle){ 0, 0, t->w, t->h };
				if (tm->mode == RENDER_PMAP || tm->mode == RENDER_AMAP) {
					Rectangle src = {
						tile.x + rect.x,
						tile.y + rect.y,
						rect.w,
						rect.h
					};
					gfx_glyph_batch_push(t, src, tile,
							(int)pos_x, pos_y,
							(int)(rect.w * draw_scale_x),
							rect.h);
				} else {
					float x = pos_x - rect.x * draw_scale_x;
					gfx_glyph_batch_push(t, tile, tile,
							(int)roundf(x), pos_y - rect.y,
							(int)(tile.w * draw_scale_x),
							tile.h);
				}
			}
		} else if (tm->mode == RENDER_COPY) {
			float x = pos_x - rect.x * draw_scale_x;
			int y = pos_y - rect.y;
			gfx_draw_glyph(dst, x, y, t, tm->color, draw_scale_x, tm->edge_width, false);
		} else if (tm->mode == RENDER_BLENDED) {
			float x = pos_x - rect.x * draw_scale_x;
			int y = pos_y - rect.y;
			gfx_draw_glyph(dst, x, y, t, tm->color, draw_scale_x, tm->edge_width, true);
		} else if (tm->mode == RENDER_PMAP) {
			gfx_draw_glyph_to_pmap(dst, pos_x, pos_y, t, rect, tm->color, draw_scale_x);
		} else if (tm->mode == RENDER_AMAP) {
			gfx_draw_glyph_to_amap(dst, pos_x, pos_y, t, rect, draw_scale_x);
		} else if (tm->mode == RENDER_BLEND_ALPHA || tm->mode == RENDER_ALPHA_ONLY) {
			gfx_draw_glyph_mode(dst, pos_x - rect.x * draw_scale_x, pos_y - rect.y,
					t, tm->color, draw_scale_x, tm->edge_width,
					tm->mode == RENDER_BLEND_ALPHA ? GLYPH_BLEND_ALPHA : GLYPH_ALPHA_ONLY);
		}

		// advance
		pos_x += glyph->advance * draw_scale_x * letter_spacing_scale() + tm->font_spacing;
		pos_x += edge_spacing;
	}
	if (batch_active)
		gfx_glyph_batch_end();
	if (pin)
		gfx_end_draw_target();
	return pos_x - tm->x;
}

enum font_weight gfx_int_to_font_weight(int weight)
{
	// 0 -> 550 = LIGHT
	if (weight <= 550)
		return FONT_WEIGHT_NORMAL;
	// 551 -> 999 = BOLD
	if (weight <= 999)
		return FONT_WEIGHT_BOLD;
	// 1000 = LIGHT
	if (weight == 1000)
		return FONT_WEIGHT_NORMAL;
	// x001 -> x550 = MEDIUM
	// x551 -> x999 = HEAVY-BOLD
	// NOTE: we don't distinguish between MEDIUM and BOLD (they are nearly identical)
	return (weight % 1000) < 551 ? FONT_WEIGHT_BOLD : FONT_WEIGHT_HEAVY;
}

float gfx_render_text_mode(Texture *dst, float x, int y, char *msg, struct text_style *ts, enum text_render_mode mode)
{
	enum font_weight weight = gfx_int_to_font_weight(ts->weight);
	struct font_size *font_size = text_style_font_size(ts);
	float edge_width = text_style_edge_width(ts);
	int fnl_y_pad = gfx_get_fnl_substitute_y_pad(ts->face, ts->size);

	bool outer_only = text_edge_outer_only();
	float edge_advance = gfx_text_advance_edges
		? text_style_per_char_side_pad(edge_width, ts->bold_width, outer_only)
		: 0.f;
	float edge_start_x = outer_only
		? text_style_outer_extra_side_pad(ts->edge_left, ts->bold_width, true)
			* ts->scale_x * config.text_x_scale
		: 0.f;
	int edge_y = (gfx_text_advance_edges
		? lroundf(text_style_side_pad(ts->edge_up, ts->bold_width))
		: 0) + fnl_y_pad;

	bool pin = dst && dst->handle && dst != gfx_main_surface();
	if (pin)
		gfx_begin_draw_target(dst);
	if (edge_width > 0.01f) {
		struct text_render_metrics metrics = {
			.x = x + edge_start_x,
			.y = y + edge_y,
			.color = ts->edge_color,
			.weight = weight,
			.edge_width = edge_width,
			.scale_x = ts->scale_x,
			.space_scale_x = ts->space_scale_x,
			.font_spacing = ts->font_spacing,
			.edge_spacing = edge_advance,
			.mode = mode,
			.font_size = font_size,
		};
		_gfx_render_text(dst, msg, &metrics);
		if (mode == RENDER_COPY)
			mode = RENDER_BLENDED;  // core text is blended on top of the edge
	}
	struct text_render_metrics metrics = {
		.x = x + edge_start_x,
		.y = y + edge_y,
		.color = ts->color,
		.weight = weight,
		.edge_width = ts->bold_width,
		.scale_x = ts->scale_x,
		.space_scale_x = ts->space_scale_x,
		.font_spacing = ts->font_spacing,
		.edge_spacing = edge_advance,
		.mode = mode,
		.font_size = font_size,
	};
	float adv = _gfx_render_text(dst, msg, &metrics);
	if (pin)
		gfx_end_draw_target();
	return adv;
}

float gfx_render_text_edge_only(Texture *dst, float x, int y, char *msg, struct text_style *ts)
{
	float edge_width = text_style_edge_width(ts);
	if (edge_width <= 0.01f)
		return 0.0f;
	enum font_weight weight = gfx_int_to_font_weight(ts->weight);
	struct font_size *font_size = text_style_font_size(ts);
	int fnl_y_pad = gfx_get_fnl_substitute_y_pad(ts->face, ts->size);
	bool outer_only = text_edge_outer_only();
	float edge_advance = gfx_text_advance_edges
		? text_style_per_char_side_pad(edge_width, ts->bold_width, outer_only)
		: 0.f;
	int edge_y = (gfx_text_advance_edges
		? lroundf(text_style_side_pad(ts->edge_up, ts->bold_width))
		: 0) + fnl_y_pad;
	struct text_render_metrics metrics = {
		.x = x,
		.y = y + edge_y,
		.color = ts->edge_color,
		.weight = weight,
		.edge_width = edge_width,
		.scale_x = ts->scale_x,
		.space_scale_x = ts->space_scale_x,
		.font_spacing = ts->font_spacing,
		.edge_spacing = edge_advance,
		.mode = RENDER_COPY,
		.font_size = font_size,
	};
	return _gfx_render_text(dst, msg, &metrics);
}

float gfx_render_text_core_only(Texture *dst, float x, int y, char *msg, struct text_style *ts)
{
	enum font_weight weight = gfx_int_to_font_weight(ts->weight);
	struct font_size *font_size = text_style_font_size(ts);
	int fnl_y_pad = gfx_get_fnl_substitute_y_pad(ts->face, ts->size);
	bool outer_only = text_edge_outer_only();
	float edge_advance = gfx_text_advance_edges
		? text_style_per_char_side_pad(text_style_edge_width(ts), ts->bold_width, outer_only)
		: 0.f;
	int edge_y = (gfx_text_advance_edges
		? lroundf(text_style_side_pad(ts->edge_up, ts->bold_width))
		: 0) + fnl_y_pad;
	struct text_render_metrics metrics = {
		.x = x,
		.y = y + edge_y,
		.color = ts->color,
		.weight = weight,
		.edge_width = ts->bold_width,
		.scale_x = ts->scale_x,
		.space_scale_x = ts->space_scale_x,
		.font_spacing = ts->font_spacing,
		.edge_spacing = edge_advance,
		.mode = RENDER_COPY,
		.font_size = font_size,
	};
	return _gfx_render_text(dst, msg, &metrics);
}

float gfx_render_textf(Texture *dst, float x, int y, char *msg, struct text_style *ts, bool blend)
{
	return gfx_render_text_mode(dst, x, y, msg, ts, blend ? RENDER_BLENDED : RENDER_COPY);
}

int gfx_render_text(Texture *dst, float x, int y, char *msg, struct text_style *ts, bool blend)
{
	return lroundf(gfx_render_textf(dst, x, y, msg, ts, blend));
}

void gfx_render_dash_text(Texture *dst, struct text_style *ts)
{
	Texture glyph;
	gfx_init_texture_rgba(&glyph, dst->w, dst->h, COLOR(0, 0, 0, 0));

	// draw a horizontal line
	int x = lroundf(ts->size * 0.12f);
	int w = dst->w - x * 2;
	int h = max(1, lroundf(ts->size * 0.06f));
	int y = (ts->size - h) / 2;
	gfx_fill(&glyph, x, y, w, h, 255, 255, 255);

	float edge_width = text_style_edge_width(ts);
	if (edge_width > 0.01f) {
		gfx_draw_glyph(dst, 0, 0, &glyph, ts->edge_color, 1.f, edge_width, false);
	}
	gfx_draw_glyph(dst, 0, 0, &glyph, ts->color, 1.f, ts->bold_width, false);

	gfx_delete_texture(&glyph);
}

struct font_metrics {
	int size;
	enum font_face face;
	int weight;
	bool underline;
	bool strikeout;
	int space;
	SDL_Color color;
	char name[128];
};

// current font state
static struct font_metrics font_metrics = {
	.size = 16,
	.face = FONT_GOTHIC,
	.weight = FW_BOLD,
	.underline = false,
	.strikeout = false,
	.space = 0,
	.color = {
		.r = 255,
		.g = 255,
		.b = 255,
		.a = 255
	}
};

static _Atomic int s_modifier_font_scale_pct = 100;

#define MAX_FONT_SCALE_REFRESH_CBS 8
static void (*s_font_scale_refresh_cbs[MAX_FONT_SCALE_REFRESH_CBS])(void);
static int s_nr_font_scale_refresh_cbs = 0;

#define DRAW_TEXT_TRACK_SLOTS 8
struct draw_text_track_entry {
	const Texture *dst;
	GLuint handle;
	uint32_t ctx_gen;
	enum text_render_mode mode;
	int raw_x;
	int raw_y;
	int eff_y;
	int eff_x_end;
	int eff_bottom;
	float base_size;
	float eff_size;
	float eff_scale_x;
	uint32_t text_hash;
	bool valid;
};

static struct draw_text_track_entry draw_text_track[DRAW_TEXT_TRACK_SLOTS];
static int draw_text_track_next = 0;
static uint32_t s_draw_text_track_gen = 0;
static uint32_t s_draw_text_track_seen_gen = 0;

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
static void ohos_ai_reset_session(void);
void gfx_font_size_fini(struct font_size *size)
{
	if (!size->glyph_table)
		return;
	ht_foreach_value(size->glyph_table, free_cached_glyph);
	ht_free_int(size->glyph_table);
	size->glyph_table = NULL;
}

void gfx_font_fini(void)
{
	ohos_ai_reset_session();
	s_ai_inject_fonts_env = false;
	text_sprite_ts.font_size = NULL;
	for (unsigned i = 0; i < MAX_FNL_FONTS; i++) {
		fnl_font_free(font_fnl[i]);
		font_fnl[i] = NULL;
	}
	if (session_fnl)
		fnl_free(session_fnl);
	session_fnl = NULL;
	for (unsigned i = 0; i < sizeof(font_ttf) / sizeof(*font_ttf); i++) {
		ft_font_free(font_ttf[i]);
		font_ttf[i] = NULL;
	}
	if (GFX_HAS_OPTIONAL_FN(gfx_glyph_atlas_fini))
		gfx_glyph_atlas_fini();
	ft_font_fini();
	free(glyph_cache_trackers);
	glyph_cache_trackers = NULL;
	nr_glyph_cache_trackers = cap_glyph_cache_trackers = 0;
	glyph_lru_clock = 0;
	memset(fnl_substitute_scales, 0, sizeof(fnl_substitute_scales));
	fnl_substitute_count = 0;
	gfx_text_advance_edges = false;
	font_metrics = (struct font_metrics){ .size = 16, .face = FONT_GOTHIC, .weight = FW_BOLD,
		.color = { 255, 255, 255, 255 } };
	atomic_store_explicit(&s_modifier_font_scale_pct, 100, memory_order_release);
	__atomic_store_n(&s_modifier_letter_spacing_pct, 100, __ATOMIC_RELEASE);
	__atomic_store_n(&s_overflow_guard_enabled, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&s_modifier_line_spacing_pct, 100, __ATOMIC_RELEASE);
	memset(draw_text_track, 0, sizeof(draw_text_track));
	draw_text_track_next = 0;
	__atomic_store_n(&s_draw_text_track_gen, 0, __ATOMIC_RELEASE);
	s_draw_text_track_seen_gen = 0;
	user_font_loaded[FONT_GOTHIC] = false;
	user_font_loaded[FONT_MINCHO] = false;
	__atomic_store_n(&user_font_failed, false, __ATOMIC_RELEASE);
	__atomic_store_n(&font_initialized, false, __ATOMIC_RELEASE);
}
#endif

void gfx_set_modifier_font_scale(int pct)
{
	if (pct < 70)
		pct = 70;
	if (pct > 180)
		pct = 180;
	if (atomic_exchange_explicit(&s_modifier_font_scale_pct, pct, memory_order_acq_rel) != pct) {
		__atomic_add_fetch(&s_draw_text_track_gen, 1, __ATOMIC_RELEASE);
	}
}

int gfx_get_modifier_font_scale(void)
{
	return atomic_load_explicit(&s_modifier_font_scale_pct, memory_order_acquire);
}

void gfx_set_letter_spacing_pct(int pct)
{
	if (pct < 50)
		pct = 50;
	if (pct > 200)
		pct = 200;
	if (__atomic_load_n(&s_modifier_letter_spacing_pct, __ATOMIC_RELAXED) == pct)
		return;
	__atomic_store_n(&s_modifier_letter_spacing_pct, pct, __ATOMIC_RELEASE);
	__atomic_add_fetch(&s_draw_text_track_gen, 1, __ATOMIC_RELEASE);
}

int gfx_get_letter_spacing_pct(void)
{
	return __atomic_load_n(&s_modifier_letter_spacing_pct, __ATOMIC_RELAXED);
}

void gfx_set_line_spacing_pct(int pct)
{
	if (pct < 50)
		pct = 50;
	if (pct > 200)
		pct = 200;
	if (__atomic_load_n(&s_modifier_line_spacing_pct, __ATOMIC_RELAXED) == pct)
		return;
	__atomic_store_n(&s_modifier_line_spacing_pct, pct, __ATOMIC_RELEASE);
	__atomic_add_fetch(&s_draw_text_track_gen, 1, __ATOMIC_RELEASE);
}

int gfx_get_line_spacing_pct(void)
{
	return __atomic_load_n(&s_modifier_line_spacing_pct, __ATOMIC_RELAXED);
}

// Scales the vertical pitch between two text lines (line height + line space).
float gfx_scale_line_pitch(float pitch)
{
	int pct = gfx_get_line_spacing_pct();
	if (pct == 100 || pitch <= 0.0f)
		return pitch;
	return pitch * (float)pct / 100.0f;
}

void gfx_set_overflow_guard_enabled(int enabled)
{
	int val = enabled ? 1 : 0;
	if (__atomic_load_n(&s_overflow_guard_enabled, __ATOMIC_RELAXED) == val)
		return;
	__atomic_store_n(&s_overflow_guard_enabled, val, __ATOMIC_RELEASE);
	__atomic_add_fetch(&s_draw_text_track_gen, 1, __ATOMIC_RELEASE);
}

int gfx_overflow_guard_enabled(void)
{
	return __atomic_load_n(&s_overflow_guard_enabled, __ATOMIC_RELAXED);
}

void gfx_register_font_scale_refresh_callback(void (*cb)(void))
{
	if (!cb)
		return;
	for (int i = 0; i < s_nr_font_scale_refresh_cbs; i++) {
		if (s_font_scale_refresh_cbs[i] == cb)
			return;
	}
	if (s_nr_font_scale_refresh_cbs < MAX_FONT_SCALE_REFRESH_CBS) {
		s_font_scale_refresh_cbs[s_nr_font_scale_refresh_cbs++] = cb;
	}
}

void gfx_refresh_live_font_scale(void)
{
	for (int i = 0; i < s_nr_font_scale_refresh_cbs; i++) {
		s_font_scale_refresh_cbs[i]();
	}
}

static uint32_t draw_text_hash(const char *s)
{
	uint32_t h = 2166136261u;
	if (!s)
		return h;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
		h ^= *p;
		h *= 16777619u;
	}
	return h;
}

static void gfx_draw_text(Texture *dst, int x, int y, char *text, enum text_render_mode mode)
{
	uint32_t track_gen = __atomic_load_n(&s_draw_text_track_gen, __ATOMIC_ACQUIRE);
	if (track_gen != s_draw_text_track_seen_gen) {
		memset(draw_text_track, 0, sizeof(draw_text_track));
		draw_text_track_next = 0;
		s_draw_text_track_seen_gen = track_gen;
	}
	int pct = atomic_load_explicit(&s_modifier_font_scale_pct, memory_order_acquire);
	float base_size = (float)font_metrics.size;
	float eff_size = gfx_scale_modifier_font_size_pct(base_size, pct);
	float eff_scale_x = 1.0f;
	int eff_y = y;
	bool paired_match = false;
	uint32_t hash = draw_text_hash(text);

	if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && dst && base_size > 0.0f) {
		// 1. Reuse layout for paired PMAP/AMAP or small drop-shadow offset draws of the same string.
		for (int i = 0; i < DRAW_TEXT_TRACK_SLOTS; i++) {
			struct draw_text_track_entry *e = &draw_text_track[i];
			if (!e->valid || e->dst != dst || e->handle != dst->handle || e->ctx_gen != dst->ctx_gen)
				continue;
			int dx = x - e->raw_x;
			int dy = y - e->raw_y;
			if (abs(dx) <= 3 && abs(dy) <= 3 && e->text_hash == hash
					&& (e->mode != mode || dx != 0 || dy != 0)) {
				eff_y = e->eff_y + dy;
				eff_size = e->eff_size;
				eff_scale_x = e->eff_scale_x;
				paired_match = true;
				break;
			}
		}

		// 2. Multi-line overlap guard: when a script loops with hardcoded y += step on the same texture,
		//    shift subsequent rows down below the previous scaled row's bottom edge.
		if (!paired_match) {
			struct draw_text_track_entry *best_prev = NULL;
			for (int i = 0; i < DRAW_TEXT_TRACK_SLOTS; i++) {
				struct draw_text_track_entry *e = &draw_text_track[i];
				if (!e->valid || e->dst != dst || e->handle != dst->handle || e->ctx_gen != dst->ctx_gen)
					continue;
				int min_step = max(4, (int)(e->base_size * 0.5f));
				if (y >= e->raw_y + min_step && (abs(x - e->raw_x) <= 64 || (x >= e->raw_x && x < e->eff_x_end))) {
					if (!best_prev || e->raw_y > best_prev->raw_y)
						best_prev = e;
				}
			}
			if (best_prev) {
				int orig_gap = max(0, (y - best_prev->raw_y) - (int)ceilf(best_prev->base_size));
				int min_y = best_prev->eff_bottom + orig_gap;
				if (eff_y < min_y) {
					if (dst->h <= 0 || min_y + (int)ceilf(eff_size) <= dst->h) {
						eff_y = min_y;
					} else if (best_prev->eff_bottom < dst->h) {
						eff_y = max(y, best_prev->eff_bottom);
						int rem_h = dst->h - eff_y;
						if (rem_h > 0 && eff_size > (float)rem_h)
							eff_size = max(8.0f, (float)rem_h);
					}
				}
			}

			// 3. Canvas boundary fit (vertical & horizontal) so fixed-size buttons/labels don't clip.
			if (dst->h > 0 && eff_y >= 0) {
				int avail_h = dst->h - eff_y;
				if (avail_h > 0 && eff_size > (float)avail_h) {
					eff_size = max(8.0f, min(eff_size, (float)avail_h));
				}
			}
			if (dst->w > 0 && x >= 0 && text && text[0]) {
				int avail_w = dst->w - x;
				if (avail_w > 0) {
					struct text_style measure_ts = {
						.face = font_metrics.face,
						.size = eff_size,
						.weight = font_metrics.weight,
						.scale_x = 1.0f,
						.space_scale_x = 1.0f,
						.font_spacing = (float)font_metrics.space,
						.font_size = NULL,
					};
					float w = gfx_size_text(&measure_ts, text);
					if (w > (float)avail_w) {
						float min_size = fminf(base_size, eff_size);
						float target_size = floorf(eff_size * ((float)avail_w / w));
						if (target_size < min_size)
							target_size = min_size;
						if (target_size < 8.0f)
							target_size = 8.0f;
						eff_size = target_size;
						measure_ts.size = eff_size;
						measure_ts.font_size = NULL;
						w = gfx_size_text(&measure_ts, text);
						while (w > (float)avail_w && eff_size > min_size && eff_size > 8.0f) {
							eff_size -= 1.0f;
							measure_ts.size = eff_size;
							measure_ts.font_size = NULL;
							w = gfx_size_text(&measure_ts, text);
						}
						if (w > (float)avail_w && eff_size > min_size) {
							float sx = (float)avail_w / w;
							if (sx >= 0.78f)
								eff_scale_x = sx;
						}
					}
				}
			}
		}
	}

	struct font_size *font_size = gfx_font_get_size(font_metrics.face, eff_size);
	struct text_render_metrics metrics = {
		.x = x,
		.y = eff_y + gfx_get_fnl_substitute_y_pad(font_metrics.face, eff_size),
		.color = font_metrics.color,
		.weight = gfx_int_to_font_weight(font_metrics.weight),
		.edge_width = 0.0f,
		.scale_x = eff_scale_x,
		.space_scale_x = 1.0f,
		.font_spacing = font_metrics.space,
		.mode = mode,
		.font_size = font_size,
	};
	// TODO: underline and strikethrough
	float adv = _gfx_render_text(dst, text, &metrics);

	if ((gfx_overflow_guard_enabled() && (pct > 100 || gfx_get_letter_spacing_pct() > 100)) && dst && base_size > 0.0f && !paired_match) {
		// Invalidate stale entries on the same texture if cursor jumped back to top.
		for (int i = 0; i < DRAW_TEXT_TRACK_SLOTS; i++) {
			struct draw_text_track_entry *e = &draw_text_track[i];
			if (e->valid && e->dst == dst && e->handle == dst->handle && e->ctx_gen == dst->ctx_gen
					&& y < e->raw_y - 3 && abs(x - e->raw_x) <= 64) {
				e->valid = false;
			}
		}
		struct draw_text_track_entry *slot = &draw_text_track[draw_text_track_next];
		draw_text_track_next = (draw_text_track_next + 1) % DRAW_TEXT_TRACK_SLOTS;
		*slot = (struct draw_text_track_entry) {
			.dst = dst,
			.handle = dst->handle,
			.ctx_gen = dst->ctx_gen,
			.mode = mode,
			.raw_x = x,
			.raw_y = y,
			.eff_y = eff_y,
			.eff_x_end = x + (int)ceilf(adv),
			.eff_bottom = eff_y + (int)ceilf(eff_size),
			.base_size = base_size,
			.eff_size = eff_size,
			.eff_scale_x = eff_scale_x,
			.text_hash = hash,
			.valid = true,
		};
	}
}

void gfx_draw_text_to_amap(Texture *dst, int x, int y, char *text)
{
	gfx_draw_text(dst, x, y, text, RENDER_AMAP);
}

void gfx_draw_text_to_pmap(Texture *dst, int x, int y, char *text)
{
	gfx_draw_text(dst, x, y, text, RENDER_PMAP);
}

bool gfx_set_font_size(unsigned int size)
{
	font_metrics.size = size;
	return true;
}

int gfx_get_font_size(void)
{
	return font_metrics.size;
}

bool gfx_set_font_face(enum font_face face)
{
	font_metrics.face = face;
	font_metrics.name[0] = '\0';
	return true;
}

enum font_face gfx_get_font_face(void)
{
	return font_metrics.face;
}

bool gfx_set_font_weight(int weight)
{
	font_metrics.weight = weight;
	return true;
}

int gfx_get_font_weight(void)
{
	return font_metrics.weight;
}

bool gfx_set_font_underline(bool on)
{
	font_metrics.underline = on;
	return true;
}

bool gfx_get_font_underline(void)
{
	return font_metrics.underline;
}

bool gfx_set_font_strikeout(bool on)
{
	font_metrics.strikeout = on;
	return true;
}

bool gfx_get_font_strikeout(void)
{
	return font_metrics.strikeout;
}

bool gfx_set_font_space(int space)
{
	font_metrics.space = space;
	return true;
}

int gfx_get_font_space(void)
{
	return font_metrics.space;
}

bool gfx_set_font_color(SDL_Color color)
{
	font_metrics.color = color;
	return true;
}

SDL_Color gfx_get_font_color(void)
{
	return font_metrics.color;
}

void gfx_set_font_name(const char *name)
{
	static const char mincho_name[] = { 0x82, 0x6c, 0x82, 0x72, 0x20, 0x96, 0xbe, 0x92, 0xa9, 0 };
	static const char gothic_name[] = { 0x82, 0x6c, 0x82, 0x72, 0x20, 0x83, 0x53, 0x83, 0x56, 0x83, 0x62, 0x83, 0x4e, 0 };
	static const char gbk_mincho_name[] = { 0xcb, 0xce, 0xcc, 0xe5, 0 };
	static const char gbk_gothic_name[] = { 0xba, 0xda, 0xcc, 0xe5, 0 };
	static const char gbk_ms_mincho_name[] = { 0xa3, 0xcd, 0xa3, 0xd3, 0x20, 0xc3, 0xf7, 0xb3, 0xaf, 0 };
	static const char gbk_ms_gothic_name[] = { 0xa3, 0xcd, 0xa3, 0xd3, 0x20, 0xa5, 0xb4, 0xa5, 0xb7, 0xa5, 0xc3, 0xa5, 0xaf, 0 };
	if (!name)
		return;
	if (!strcmp(name, mincho_name)
			|| !strcasecmp(name, "MS Mincho")
			|| !strcasecmp(name, "MS PMincho")
			|| (sys4_text_is_gbk && (!strcmp(name, gbk_mincho_name) || !strcmp(name, gbk_ms_mincho_name)))) {
		font_metrics.face = FONT_MINCHO;
		snprintf(font_metrics.name, sizeof(font_metrics.name), "%s", name);
	} else if (!strcmp(name, gothic_name)
			|| !strcasecmp(name, "MS Gothic")
			|| !strcasecmp(name, "MS PGothic")
			|| !strcasecmp(name, "MS UI Gothic")
			|| !strcasecmp(name, "Arial")
			|| !strcasecmp(name, "Meiryo")
			|| (sys4_text_is_gbk && (!strcmp(name, gbk_gothic_name) || !strcmp(name, gbk_ms_gothic_name)))) {
		font_metrics.face = FONT_GOTHIC;
		snprintf(font_metrics.name, sizeof(font_metrics.name), "%s", name);
	} else {
		WARNING("Unhandled font name: \"%s\"", display_sjis0(name));
	}
}

const char *gfx_get_font_name(void)
{
	static const char mincho_name[] = { 0x82, 0x6c, 0x82, 0x72, 0x20, 0x96, 0xbe, 0x92, 0xa9, 0 };
	static const char gothic_name[] = { 0x82, 0x6c, 0x82, 0x72, 0x20, 0x83, 0x53, 0x83, 0x56, 0x83, 0x62, 0x83, 0x4e, 0 };
	static const char gbk_ms_mincho_name[] = { 0xa3, 0xcd, 0xa3, 0xd3, 0x20, 0xc3, 0xf7, 0xb3, 0xaf, 0 };
	static const char gbk_ms_gothic_name[] = { 0xa3, 0xcd, 0xa3, 0xd3, 0x20, 0xa5, 0xb4, 0xa5, 0xb7, 0xa5, 0xc3, 0xa5, 0xaf, 0 };
	if (font_metrics.name[0])
		return font_metrics.name;
	if (font_metrics.face == FONT_MINCHO)
		return sys4_text_is_gbk ? gbk_ms_mincho_name : mincho_name;
	return sys4_text_is_gbk ? gbk_ms_gothic_name : gothic_name;
}

/*
 * Status of the font picked in the Android font settings. The UI polls this after the
 * game starts to tell the player whether their font is really in use.
 * 0 = no custom font requested, 1 = loading, 2 = custom font loaded,
 * 3 = custom font could not be loaded, built-in font is used instead.
 */
int gfx_user_font_status(void)
{
	if (!config.font_paths[FONT_GOTHIC] && !config.font_paths[FONT_MINCHO])
		return 0;
	if (!__atomic_load_n(&font_initialized, __ATOMIC_ACQUIRE))
		return 1;
	return __atomic_load_n(&user_font_failed, __ATOMIC_ACQUIRE) ? 3 : 2;
}

#if defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
#define ALICEHUB_XSYS4_CALLBACK_AI 1
#else
#define ALICEHUB_XSYS4_CALLBACK_AI 0
#endif

#if ALICEHUB_XSYS4_CALLBACK_AI
#define OHOS_AI_CACHE_CAP 256
#define ALICEHUB_CAP_RING_CAP 64
#define ALICEHUB_CAP_ENTRY_MAX 4096

typedef void (*ohos_ai_translate_cb_t)(const char *source_utf8);

struct ohos_ai_cache_entry {
	char *source;
	char *translated;
	uint64_t stamp;
};

struct alicehub_cap_entry {
	int64_t seq;
	char kind;
	char *text;
	size_t len;
};

static pthread_mutex_t ohos_ai_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ohos_ai_cond = PTHREAD_COND_INITIALIZER;
static ohos_ai_translate_cb_t ohos_ai_cb = NULL;
static int ohos_ai_enabled = 0;
static int ohos_ai_prefetch = 0;
static int alicehub_cap_enabled = 0;
static struct ohos_ai_cache_entry ohos_ai_cache[OHOS_AI_CACHE_CAP];
static uint64_t ohos_ai_clock = 0;
static struct string **ohos_prefetch_last_msgs = NULL;
static int ohos_prefetch_last_start = -1;
static Uint32 ohos_prefetch_last_ticks = 0;

static struct alicehub_cap_entry alicehub_cap_ring[ALICEHUB_CAP_RING_CAP];
static int alicehub_cap_head = 0;
static int alicehub_cap_count = 0;
static int64_t alicehub_cap_seq = 0;

static const char *ohos_ai_cache_find_locked(const char *src)
{
	for (int i = 0; i < OHOS_AI_CACHE_CAP; i++) {
		if (ohos_ai_cache[i].source && !strcmp(ohos_ai_cache[i].source, src)) {
			ohos_ai_cache[i].stamp = ++ohos_ai_clock;
			return ohos_ai_cache[i].translated;
		}
	}
	return NULL;
}

static void ohos_ai_cache_put_locked(const char *src, const char *dst)
{
	int victim = 0;
	uint64_t best_stamp = UINT64_MAX;
	for (int i = 0; i < OHOS_AI_CACHE_CAP; i++) {
		if (ohos_ai_cache[i].source && !strcmp(ohos_ai_cache[i].source, src)) {
			free(ohos_ai_cache[i].translated);
			ohos_ai_cache[i].translated = xstrdup(dst);
			ohos_ai_cache[i].stamp = ++ohos_ai_clock;
			return;
		}
		if (!ohos_ai_cache[i].source) {
			victim = i;
			best_stamp = 0;
			break;
		}
		if (ohos_ai_cache[i].stamp < best_stamp) {
			best_stamp = ohos_ai_cache[i].stamp;
			victim = i;
		}
	}
	free(ohos_ai_cache[victim].source);
	free(ohos_ai_cache[victim].translated);
	ohos_ai_cache[victim].source = xstrdup(src);
	ohos_ai_cache[victim].translated = xstrdup(dst);
	ohos_ai_cache[victim].stamp = ++ohos_ai_clock;
}

static void alicehub_cap_push_locked(char kind, const char *utf)
{
	if (!utf || !utf[0])
		return;
	size_t len = strlen(utf);
	if (len > ALICEHUB_CAP_ENTRY_MAX)
		len = ALICEHUB_CAP_ENTRY_MAX;
	char *copy = (char *)malloc(len + 1);
	if (!copy)
		return;
	for (size_t i = 0; i < len; i++) {
		unsigned char ch = (unsigned char)utf[i];
		copy[i] = (ch == 0x1e || ch == 0x00) ? ' ' : (char)ch;
	}
	copy[len] = '\0';
	int slot = (alicehub_cap_head + alicehub_cap_count) % ALICEHUB_CAP_RING_CAP;
	if (alicehub_cap_count == ALICEHUB_CAP_RING_CAP) {
		free(alicehub_cap_ring[alicehub_cap_head].text);
		alicehub_cap_ring[alicehub_cap_head].text = NULL;
		alicehub_cap_head = (alicehub_cap_head + 1) % ALICEHUB_CAP_RING_CAP;
	} else {
		alicehub_cap_count++;
	}
	alicehub_cap_seq++;
	alicehub_cap_ring[slot].seq = alicehub_cap_seq;
	alicehub_cap_ring[slot].kind = kind;
	alicehub_cap_ring[slot].text = copy;
	alicehub_cap_ring[slot].len = len;
}

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
static void ohos_ai_reset_session(void)
{
	pthread_mutex_lock(&ohos_ai_lock);
	for (int i = 0; i < OHOS_AI_CACHE_CAP; i++) {
		free(ohos_ai_cache[i].source);
		free(ohos_ai_cache[i].translated);
		ohos_ai_cache[i].source = NULL;
		ohos_ai_cache[i].translated = NULL;
		ohos_ai_cache[i].stamp = 0;
	}
	for (int i = 0; i < alicehub_cap_count; i++) {
		int idx = (alicehub_cap_head + i) % ALICEHUB_CAP_RING_CAP;
		free(alicehub_cap_ring[idx].text);
		alicehub_cap_ring[idx].text = NULL;
	}
	alicehub_cap_head = 0;
	alicehub_cap_count = 0;
	ohos_ai_clock = 0;
	ohos_prefetch_last_msgs = NULL;
	ohos_prefetch_last_start = -1;
	ohos_prefetch_last_ticks = 0;
	pthread_cond_broadcast(&ohos_ai_cond);
	pthread_mutex_unlock(&ohos_ai_lock);
	sys4_dyn_unicode_reset();
}
#endif

__attribute__((visibility("default")))
void alicehub_xsystem4_set_ai_callback(alicehub_ai_translate_cb_t cb)
{
	pthread_mutex_lock(&ohos_ai_lock);
	ohos_ai_cb = cb;
	pthread_cond_broadcast(&ohos_ai_cond);
	pthread_mutex_unlock(&ohos_ai_lock);
}

__attribute__((visibility("default")))
void alicehub_xsystem4_submit_ai_translation(const char *source_utf8, const char *translated_utf8)
{
	if (!source_utf8 || !source_utf8[0] || !translated_utf8)
		return;
	pthread_mutex_lock(&ohos_ai_lock);
	ohos_ai_cache_put_locked(source_utf8, translated_utf8);
	pthread_cond_broadcast(&ohos_ai_cond);
	pthread_mutex_unlock(&ohos_ai_lock);
}

__attribute__((visibility("default")))
void alicehub_xsystem4_set_ai_enabled(bool enabled, bool prefetch)
{
	pthread_mutex_lock(&ohos_ai_lock);
	ohos_prefetch_last_msgs = NULL;
	ohos_prefetch_last_start = -1;
	__atomic_store_n(&ohos_ai_prefetch, prefetch ? 1 : 0, __ATOMIC_RELEASE);
	__atomic_store_n(&ohos_ai_enabled, enabled ? 1 : 0, __ATOMIC_RELEASE);
	pthread_cond_broadcast(&ohos_ai_cond);
	pthread_mutex_unlock(&ohos_ai_lock);
}

__attribute__((visibility("default")))
void alicehub_xsystem4_set_text_capture_enabled(bool enabled)
{
	__atomic_store_n(&alicehub_cap_enabled, enabled ? 1 : 0, __ATOMIC_RELEASE);
}

__attribute__((visibility("default")))
char *alicehub_xsystem4_poll_captured_text(int64_t after_seq)
{
	pthread_mutex_lock(&ohos_ai_lock);
	if (alicehub_cap_count == 0 || alicehub_cap_seq <= after_seq) {
		pthread_mutex_unlock(&ohos_ai_lock);
		return NULL;
	}
	char header[32];
	int hlen = snprintf(header, sizeof(header), "%lld\n", (long long)alicehub_cap_seq);
	if (hlen < 0)
		hlen = 0;
	size_t total = (size_t)hlen;
	int matched = 0;
	for (int i = 0; i < alicehub_cap_count; i++) {
		int idx = (alicehub_cap_head + i) % ALICEHUB_CAP_RING_CAP;
		if (alicehub_cap_ring[idx].seq > after_seq && alicehub_cap_ring[idx].text) {
			if (matched > 0)
				total += 1;
			total += 2 + alicehub_cap_ring[idx].len;
			matched++;
		}
	}
	if (matched == 0) {
		pthread_mutex_unlock(&ohos_ai_lock);
		return NULL;
	}
	char *buf = (char *)malloc(total + 1);
	if (!buf) {
		pthread_mutex_unlock(&ohos_ai_lock);
		return NULL;
	}
	size_t pos = 0;
	memcpy(buf + pos, header, (size_t)hlen);
	pos += (size_t)hlen;
	int emitted = 0;
	for (int i = 0; i < alicehub_cap_count; i++) {
		int idx = (alicehub_cap_head + i) % ALICEHUB_CAP_RING_CAP;
		if (alicehub_cap_ring[idx].seq > after_seq && alicehub_cap_ring[idx].text) {
			if (emitted > 0)
				buf[pos++] = (char)0x1e;
			buf[pos++] = alicehub_cap_ring[idx].kind;
			buf[pos++] = '\t';
			memcpy(buf + pos, alicehub_cap_ring[idx].text, alicehub_cap_ring[idx].len);
			pos += alicehub_cap_ring[idx].len;
			emitted++;
		}
	}
	buf[pos] = '\0';
	pthread_mutex_unlock(&ohos_ai_lock);
	return buf;
}

__attribute__((visibility("default")))
void text_ohos_set_ai_callback(ohos_ai_translate_cb_t cb)
{
	alicehub_xsystem4_set_ai_callback(cb);
}

__attribute__((visibility("default")))
void text_ohos_submit_ai_translation(const char *source_utf8, const char *translated_utf8)
{
	alicehub_xsystem4_submit_ai_translation(source_utf8, translated_utf8);
}

__attribute__((visibility("default")))
void text_ohos_set_ai_enabled(bool enabled, bool prefetch)
{
	alicehub_xsystem4_set_ai_enabled(enabled, prefetch);
}

static bool cb_ai_capture_is_enabled(void)
{
	if (__atomic_load_n(&alicehub_cap_enabled, __ATOMIC_RELAXED))
		return true;
	pthread_mutex_lock(&ohos_ai_lock);
	bool active = (ohos_ai_cb != NULL) && !__atomic_load_n(&ohos_ai_enabled, __ATOMIC_RELAXED);
	pthread_mutex_unlock(&ohos_ai_lock);
	return active;
}

static void cb_ai_capture_push_vm_string(const char *raw, size_t len)
{
	if (!raw || len == 0)
		return;
	char *utf = mai_sjis2utf(raw, len);
	if (!utf)
		return;
	if (utf[0]) {
		pthread_mutex_lock(&ohos_ai_lock);
		ohos_ai_translate_cb_t cb = ohos_ai_cb;
		if (__atomic_load_n(&alicehub_cap_enabled, __ATOMIC_RELAXED))
			alicehub_cap_push_locked('L', utf);
		pthread_mutex_unlock(&ohos_ai_lock);
		if (cb)
			cb(utf);
	}
	free(utf);
}

static bool cb_ai_inject_is_enabled(void)
{
	return __atomic_load_n(&ohos_ai_enabled, __ATOMIC_RELAXED) != 0;
}

static struct string *cb_ai_inject_translate_vm_string(const char *raw, size_t len)
{
	if (!raw || len == 0 || !cb_ai_inject_is_enabled())
		return NULL;
	char *utf = mai_sjis2utf(raw, len);
	if (!utf)
		return NULL;
	if (!utf[0]) {
		free(utf);
		return NULL;
	}

	char *translated = NULL;
	ohos_ai_translate_cb_t cb = NULL;
	pthread_mutex_lock(&ohos_ai_lock);
	const char *hit = ohos_ai_cache_find_locked(utf);
	if (hit)
		translated = xstrdup(hit);
	cb = ohos_ai_cb;
	if (!translated && __atomic_load_n(&alicehub_cap_enabled, __ATOMIC_RELAXED))
		alicehub_cap_push_locked('L', utf);
	pthread_mutex_unlock(&ohos_ai_lock);

	bool cache_only = input_get_touch_ctrl_skip() || key_is_down(VK_CONTROL) || msgskip_is_active();
	if (!translated && cb) {
		cb(utf);
#ifndef __EMSCRIPTEN__
		if (!cache_only) {
			Uint32 start_ticks = SDL_GetTicks();
			bool waited_significantly = false;
			while (cb_ai_inject_is_enabled() &&
			       !input_is_force_quit_requested() &&
			       !vm_reset_requested() &&
			       !input_get_touch_ctrl_skip() &&
			       !key_is_down(VK_CONTROL) &&
			       !msgskip_is_active()) {
				Uint32 elapsed = (Uint32)(SDL_GetTicks() - start_ticks);
				if (elapsed >= 15000U)
					break;
				SDL_PumpEvents();
				if (SDL_HasEvent(SDL_QUIT) || input_is_force_quit_requested() || vm_reset_requested())
					break;

				Uint32 remain_ms = 15000U - elapsed;
				Uint32 slice_ms = remain_ms < 50U ? remain_ms : 50U;
				struct timespec ts;
				clock_gettime(CLOCK_REALTIME, &ts);
				ts.tv_nsec += (long)slice_ms * 1000000L;
				if (ts.tv_nsec >= 1000000000L) {
					ts.tv_sec += ts.tv_nsec / 1000000000L;
					ts.tv_nsec %= 1000000000L;
				}

				pthread_mutex_lock(&ohos_ai_lock);
				const char *ready = ohos_ai_cache_find_locked(utf);
				bool has_cb = (ohos_ai_cb != NULL);
				if (!ready && has_cb && cb_ai_inject_is_enabled() &&
				    !input_is_force_quit_requested() && !vm_reset_requested()) {
					(void)pthread_cond_timedwait(&ohos_ai_cond, &ohos_ai_lock, &ts);
					ready = ohos_ai_cache_find_locked(utf);
					has_cb = (ohos_ai_cb != NULL);
				}
				if (ready)
					translated = xstrdup(ready);
				pthread_mutex_unlock(&ohos_ai_lock);

				if ((Uint32)(SDL_GetTicks() - start_ticks) >= 20U)
					waited_significantly = true;
				if (translated || !has_cb)
					break;
			}
			if (waited_significantly)
				input_drain_stale_taps_after_wait();
		}
#else
		(void)cache_only;
#endif
	}

	free(utf);
	if (!translated || !translated[0]) {
		free(translated);
		return NULL;
	}
	char *encoded = sys4_utf8_to_vm_inject(translated, strlen(translated));
	free(translated);
	struct string *result = (encoded && encoded[0]) ? make_string(encoded, strlen(encoded)) : NULL;
	free(encoded);
	return result;
}

static void cb_ai_inject_prefetch_vm_strings(struct string **msgs, int start_idx, int nr_messages)
{
	if (!msgs || start_idx < 0 || start_idx >= nr_messages ||
	    !__atomic_load_n(&ohos_ai_prefetch, __ATOMIC_RELAXED) ||
	    !cb_ai_inject_is_enabled())
		return;
	if (input_get_touch_ctrl_skip() || key_is_down(VK_CONTROL) || msgskip_is_active())
		return;
	Uint32 now = SDL_GetTicks();
	pthread_mutex_lock(&ohos_ai_lock);
	ohos_ai_translate_cb_t cb = ohos_ai_cb;
	bool cap = __atomic_load_n(&alicehub_cap_enabled, __ATOMIC_RELAXED) != 0;
	bool dup = (msgs == ohos_prefetch_last_msgs &&
	            start_idx == ohos_prefetch_last_start &&
	            (Uint32)(now - ohos_prefetch_last_ticks) < 3000U);
	if ((cb || cap) && !dup) {
		ohos_prefetch_last_msgs = msgs;
		ohos_prefetch_last_start = start_idx;
		ohos_prefetch_last_ticks = now;
	}
	pthread_mutex_unlock(&ohos_ai_lock);
	if ((!cb && !cap) || dup)
		return;

	int sent = 0;
	for (int i = start_idx; i < nr_messages && i < start_idx + 16 && sent < 8; i++) {
		struct string *s = msgs[i];
		if (!s || s->size <= 0)
			continue;
		char *u = mai_sjis2utf(s->text, (size_t)s->size);
		if (!u)
			continue;
		size_t ulen = strlen(u);
		if (ulen > 0 && ulen <= 1500) {
			pthread_mutex_lock(&ohos_ai_lock);
			bool cached = (ohos_ai_cache_find_locked(u) != NULL);
			if (!cached && cap && !cb)
				alicehub_cap_push_locked('P', u);
			pthread_mutex_unlock(&ohos_ai_lock);
			if (!cached) {
				if (cb)
					cb(u);
				sent++;
			}
		}
		free(u);
	}
}

#if !defined(_WIN32) && !defined(ALICEHUB_DESKTOP_POSIX) && !defined(__ANDROID__)
bool text_capture_is_enabled(void)
{
	return cb_ai_capture_is_enabled();
}

void text_capture_push_vm_string(const char *raw, size_t len)
{
	cb_ai_capture_push_vm_string(raw, len);
}

bool text_inject_is_enabled(void)
{
	return cb_ai_inject_is_enabled();
}

struct string *text_inject_translate_vm_string(const char *raw, size_t len)
{
	return cb_ai_inject_translate_vm_string(raw, len);
}

void text_inject_prefetch_vm_strings(struct string **msgs, int start_idx, int nr_messages)
{
	cb_ai_inject_prefetch_vm_strings(msgs, start_idx, nr_messages);
}
#endif
#endif

#if defined(_WIN32) || defined(ALICEHUB_DESKTOP_POSIX)
bool text_capture_is_enabled(void)
{
	if (alicehub_translation_mode() == 'S')
		return true;
#if ALICEHUB_XSYS4_CALLBACK_AI
	return cb_ai_capture_is_enabled();
#else
	return false;
#endif
}

void text_capture_push_vm_string(const char *raw, size_t len)
{
	if (alicehub_translation_mode() == 'S') {
		char *utf8 = mai_sjis2utf(raw, len);
		alicehub_translation_request('S', utf8, NULL);
		free(utf8);
		return;
	}
#if ALICEHUB_XSYS4_CALLBACK_AI
	cb_ai_capture_push_vm_string(raw, len);
#endif
}

bool text_inject_is_enabled(void)
{
	if (alicehub_translation_mode() == 'I')
		return true;
#if ALICEHUB_XSYS4_CALLBACK_AI
	return cb_ai_inject_is_enabled();
#else
	return false;
#endif
}

static bool pump_translation_events(void)
{
	SDL_PumpEvents();
	return !SDL_HasEvent(SDL_QUIT);
}

struct string *text_inject_translate_vm_string(const char *raw, size_t len)
{
	if (alicehub_translation_mode() == 'I') {
		char *utf8 = mai_sjis2utf(raw, len);
		char *translated = alicehub_translation_request(
			key_is_down(VK_CONTROL) || msgskip_is_active() ? 'C' : 'I', utf8, pump_translation_events);
		free(utf8);
		if (!translated)
			return NULL;
		char *encoded = sys4_utf8_to_vm_inject(translated, strlen(translated));
		free(translated);
		struct string *result = encoded && *encoded ? make_string(encoded, strlen(encoded)) : NULL;
		free(encoded);
		return result;
	}
#if ALICEHUB_XSYS4_CALLBACK_AI
	return cb_ai_inject_translate_vm_string(raw, len);
#else
	return NULL;
#endif
}

static struct string **desktop_prefetch_last_msgs = NULL;
static int desktop_prefetch_last_start = -1;
static Uint32 desktop_prefetch_last_ticks = 0;

void text_inject_prefetch_vm_strings(struct string **msgs, int start_idx, int nr_messages)
{
	if (alicehub_translation_mode() != 'I') {
#if ALICEHUB_XSYS4_CALLBACK_AI
		cb_ai_inject_prefetch_vm_strings(msgs, start_idx, nr_messages);
#endif
		return;
	}
	if (!msgs || start_idx < 0 || start_idx >= nr_messages)
		return;
	if (key_is_down(VK_CONTROL) || msgskip_is_active())
		return;
	Uint32 now = SDL_GetTicks();
	if (msgs == desktop_prefetch_last_msgs &&
	    start_idx == desktop_prefetch_last_start &&
	    (Uint32)(now - desktop_prefetch_last_ticks) < 3000U)
		return;

	char payload[ALICEHUB_TRANSLATION_MAX + 1];
	size_t off = 0;
	int count = 0;
	for (int i = start_idx; i < nr_messages && i < start_idx + 48 && count < 24; i++) {
		struct string *s = msgs[i];
		if (!s || s->size <= 0)
			continue;
		char *u = mai_sjis2utf(s->text, (size_t)s->size);
		if (!u)
			continue;
		size_t ulen = strlen(u);
		if (ulen == 0 || ulen > 1500) {
			free(u);
			continue;
		}
		size_t need = ulen + (count > 0 ? 1 : 0);
		if (off + need > ALICEHUB_TRANSLATION_MAX) {
			free(u);
			break;
		}
		if (count > 0)
			payload[off++] = (char)0x1e;
		memcpy(payload + off, u, ulen);
		off += ulen;
		free(u);
		count++;
	}
	if (count == 0 || off == 0)
		return;
	payload[off] = '\0';
	desktop_prefetch_last_msgs = msgs;
	desktop_prefetch_last_start = start_idx;
	desktop_prefetch_last_ticks = now;
	alicehub_translation_request('P', payload, NULL);
}
#endif

#ifdef __ANDROID__
#define TEXT_CAPTURE_RING_CAP 64
#define TEXT_CAPTURE_ENTRY_MAX 4096

struct text_capture_entry {
	int64_t seq;
	char kind;
	char *text;
	size_t len;
};

static int text_capture_enabled = 0;
static int text_inject_enabled = 0;
static int text_prefetch_enabled = 0;
static JavaVM *text_inject_jvm = NULL;
static jclass text_inject_bridge_cls = NULL;
static jmethodID text_inject_mid = NULL;
static jmethodID text_inject_begin_mid = NULL;
static jmethodID text_inject_poll_mid = NULL;
static jmethodID text_inject_prefetch_mid = NULL;
static pthread_mutex_t text_inject_jni_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t text_capture_lock = PTHREAD_MUTEX_INITIALIZER;
static struct text_capture_entry text_capture_ring[TEXT_CAPTURE_RING_CAP];
static int text_capture_head = 0;
static int text_capture_count = 0;
static int64_t text_capture_seq = 0;

bool text_capture_is_enabled(void)
{
	return __atomic_load_n(&text_capture_enabled, __ATOMIC_RELAXED) != 0;
}

bool text_inject_is_enabled(void)
{
	return __atomic_load_n(&text_inject_enabled, __ATOMIC_RELAXED) != 0;
}

static struct string *text_inject_decode_jbytearray(JNIEnv *env, jbyteArray out_arr)
{
	if (!out_arr)
		return NULL;
	jsize out_len = (*env)->GetArrayLength(env, out_arr);
	if (out_len <= 0)
		return NULL;
	char *out_utf = (char *)malloc((size_t)out_len + 1);
	if (!out_utf)
		return NULL;
	(*env)->GetByteArrayRegion(env, out_arr, 0, out_len, (jbyte *)out_utf);
	out_utf[out_len] = '\0';
	struct string *result = NULL;
	char *encoded = sys4_utf8_to_vm_inject(out_utf, (size_t)out_len);
	if (encoded && encoded[0] != '\0') {
		result = make_string(encoded, strlen(encoded));
	}
	free(encoded);
	free(out_utf);
	return result;
}

struct string *text_inject_translate_vm_string(const char *raw, size_t len)
{
	if (!raw || len == 0 || !text_inject_is_enabled())
		return NULL;

	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID begin_mid = NULL;
	jmethodID poll_mid = NULL;
	jmethodID sync_mid = NULL;
	pthread_mutex_lock(&text_inject_jni_lock);
	jvm = text_inject_jvm;
	cls = text_inject_bridge_cls;
	begin_mid = text_inject_begin_mid;
	poll_mid = text_inject_poll_mid;
	sync_mid = text_inject_mid;
	pthread_mutex_unlock(&text_inject_jni_lock);
	if (!jvm || !cls || (!begin_mid && !sync_mid))
		return NULL;

	char *utf = mai_sjis2utf(raw, len);
	if (!utf)
		return NULL;
	size_t utf_len = strlen(utf);
	if (utf_len == 0) {
		free(utf);
		return NULL;
	}

	JNIEnv *env = NULL;
	bool attached = false;
	jint env_rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
	if (env_rc == JNI_EDETACHED) {
		if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK || !env) {
			free(utf);
			return NULL;
		}
		attached = true;
	} else if (env_rc != JNI_OK || !env) {
		free(utf);
		return NULL;
	}

	struct string *result = NULL;
	jbyteArray in_arr = (*env)->NewByteArray(env, (jsize)utf_len);
	if (in_arr) {
		(*env)->SetByteArrayRegion(env, in_arr, 0, (jsize)utf_len, (const jbyte *)utf);
		jboolean cache_only = (input_get_touch_ctrl_skip() || key_is_down(VK_CONTROL) || msgskip_is_active()) ? JNI_TRUE : JNI_FALSE;
		if (begin_mid && poll_mid) {
			jbyteArray out_arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, cls, begin_mid, in_arr, cache_only);
			bool pending = false;
			if ((*env)->ExceptionCheck(env)) {
				(*env)->ExceptionClear(env);
			} else if (out_arr) {
				if ((*env)->GetArrayLength(env, out_arr) > 0) {
					result = text_inject_decode_jbytearray(env, out_arr);
				} else {
					pending = true;
				}
			}
			if (out_arr)
				(*env)->DeleteLocalRef(env, out_arr);

			if (pending && !cache_only) {
				Uint32 start_ticks = SDL_GetTicks();
				bool waited_significantly = false;
				while (text_inject_is_enabled() &&
				       !input_get_touch_ctrl_skip() &&
				       !key_is_down(VK_CONTROL) &&
				       !msgskip_is_active() &&
				       (Uint32)(SDL_GetTicks() - start_ticks) < 65000U) {
					SDL_PumpEvents();
					SDL_Delay(6);
					if ((Uint32)(SDL_GetTicks() - start_ticks) >= 20U)
						waited_significantly = true;
					jbyteArray poll_arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, cls, poll_mid, in_arr);
					bool still_running = false;
					if ((*env)->ExceptionCheck(env)) {
						(*env)->ExceptionClear(env);
					} else if (poll_arr) {
						if ((*env)->GetArrayLength(env, poll_arr) > 0) {
							result = text_inject_decode_jbytearray(env, poll_arr);
						} else {
							still_running = true;
						}
					}
					if (poll_arr)
						(*env)->DeleteLocalRef(env, poll_arr);
					if (result || !still_running)
						break;
				}
				if (waited_significantly) {
					input_drain_stale_taps_after_wait();
				}
			}
		} else if (sync_mid) {
			jbyteArray out_arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, cls, sync_mid, in_arr, cache_only);
			if ((*env)->ExceptionCheck(env)) {
				(*env)->ExceptionClear(env);
			} else if (out_arr) {
				result = text_inject_decode_jbytearray(env, out_arr);
			}
			if (out_arr)
				(*env)->DeleteLocalRef(env, out_arr);
		}
		(*env)->DeleteLocalRef(env, in_arr);
	}

	if (attached)
		(*jvm)->DetachCurrentThread(jvm);
	free(utf);
	return result;
}

static struct string **text_inject_last_prefetch_msgs = NULL;
static int text_inject_last_prefetch_start = -1;
static Uint32 text_inject_last_prefetch_ticks = 0;
static uint32_t text_inject_prefetch_epoch = 0;
static uint32_t text_inject_seen_prefetch_epoch = 0;

void text_inject_prefetch_vm_strings(struct string **msgs, int start_idx, int nr_messages)
{
	if (!msgs || start_idx < 0 || start_idx >= nr_messages ||
	    !__atomic_load_n(&text_prefetch_enabled, __ATOMIC_RELAXED))
		return;
	if (input_get_touch_ctrl_skip() || key_is_down(VK_CONTROL) || msgskip_is_active())
		return;

	uint32_t cur_epoch = __atomic_load_n(&text_inject_prefetch_epoch, __ATOMIC_ACQUIRE);
	if (cur_epoch != text_inject_seen_prefetch_epoch) {
		text_inject_seen_prefetch_epoch = cur_epoch;
		text_inject_last_prefetch_msgs = NULL;
		text_inject_last_prefetch_start = -1;
		text_inject_last_prefetch_ticks = 0;
	}

	// Deduplicate only exact same start_idx within 3s; Kotlin manages sliding-window
	// watermarks and coalescing so no lookahead window is ever silently dropped.
	Uint32 now_ticks = SDL_GetTicks();
	if (msgs == text_inject_last_prefetch_msgs &&
	    start_idx == text_inject_last_prefetch_start &&
	    (Uint32)(now_ticks - text_inject_last_prefetch_ticks) < 3000U) {
		return;
	}

	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID mid = NULL;
	pthread_mutex_lock(&text_inject_jni_lock);
	jvm = text_inject_jvm;
	cls = text_inject_bridge_cls;
	mid = text_inject_prefetch_mid;
	pthread_mutex_unlock(&text_inject_jni_lock);
	if (!jvm || !cls || !mid)
		return;

	enum { MAX_PREFETCH = 32 };
	char *utfs[MAX_PREFETCH];
	size_t lens[MAX_PREFETCH];
	int count = 0;
	size_t total = 0;
	for (int i = start_idx; i < nr_messages && i < start_idx + 64 && count < MAX_PREFETCH; i++) {
		struct string *s = msgs[i];
		if (!s || s->size <= 0)
			continue;
		char *u = mai_sjis2utf(s->text, (size_t)s->size);
		if (!u)
			continue;
		size_t ulen = strlen(u);
		if (ulen == 0 || ulen > 1500) {
			free(u);
			continue;
		}
		utfs[count] = u;
		lens[count] = ulen;
		total += ulen + (count > 0 ? 1 : 0);
		count++;
	}
	if (count == 0 || total == 0) {
		for (int i = 0; i < count; i++)
			free(utfs[i]);
		return;
	}

	text_inject_last_prefetch_msgs = msgs;
	text_inject_last_prefetch_start = start_idx;
	text_inject_last_prefetch_ticks = now_ticks;

	char *payload = (char *)malloc(total);
	if (!payload) {
		for (int i = 0; i < count; i++)
			free(utfs[i]);
		return;
	}
	size_t off = 0;
	for (int i = 0; i < count; i++) {
		if (i > 0)
			payload[off++] = (char)0x1e;
		memcpy(payload + off, utfs[i], lens[i]);
		off += lens[i];
		free(utfs[i]);
	}

	JNIEnv *env = NULL;
	bool attached = false;
	jint env_rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
	if (env_rc == JNI_EDETACHED) {
		if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK || !env) {
			free(payload);
			return;
		}
		attached = true;
	} else if (env_rc != JNI_OK || !env) {
		free(payload);
		return;
	}

	jbyteArray in_arr = (*env)->NewByteArray(env, (jsize)off);
	if (in_arr) {
		(*env)->SetByteArrayRegion(env, in_arr, 0, (jsize)off, (const jbyte *)payload);
		(*env)->CallStaticVoidMethod(env, cls, mid, in_arr, JNI_FALSE);
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
		}
		(*env)->DeleteLocalRef(env, in_arr);
	}

	if (attached)
		(*jvm)->DetachCurrentThread(jvm);
	free(payload);
}

static void text_capture_store_utf8(char kind, const char *utf, size_t utf_len)
{
	if (!utf || utf_len == 0)
		return;
	while (utf_len > 0 && ((unsigned char)utf[0] <= 0x20)) {
		utf++;
		utf_len--;
	}
	while (utf_len > 0 && ((unsigned char)utf[utf_len - 1] <= 0x20)) {
		utf_len--;
	}
	if (utf_len == 0)
		return;
	if (utf_len > TEXT_CAPTURE_ENTRY_MAX) {
		utf_len = TEXT_CAPTURE_ENTRY_MAX;
		while (utf_len > 0 && (((unsigned char)utf[utf_len] & 0xC0) == 0x80))
			utf_len--;
	}
	if (utf_len == 0)
		return;

	char *copy = (char *)malloc(utf_len + 1);
	if (!copy)
		return;
	for (size_t i = 0; i < utf_len; i++) {
		unsigned char ch = (unsigned char)utf[i];
		copy[i] = (ch == 0x1e || ch == 0x00) ? ' ' : (char)ch;
	}
	copy[utf_len] = '\0';

	pthread_mutex_lock(&text_capture_lock);
	int slot = (text_capture_head + text_capture_count) % TEXT_CAPTURE_RING_CAP;
	if (text_capture_count == TEXT_CAPTURE_RING_CAP) {
		free(text_capture_ring[text_capture_head].text);
		text_capture_ring[text_capture_head].text = NULL;
		text_capture_head = (text_capture_head + 1) % TEXT_CAPTURE_RING_CAP;
	} else {
		text_capture_count++;
	}
	text_capture_seq++;
	text_capture_ring[slot].seq = text_capture_seq;
	text_capture_ring[slot].kind = kind;
	text_capture_ring[slot].text = copy;
	text_capture_ring[slot].len = utf_len;
	pthread_mutex_unlock(&text_capture_lock);
}

void text_capture_push_vm_string(const char *raw, size_t len)
{
	if (!raw || len == 0 || !text_capture_is_enabled())
		return;
	char *utf = mai_sjis2utf(raw, len);
	if (!utf)
		return;
	text_capture_store_utf8('L', utf, strlen(utf));
	free(utf);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetTextCaptureEnabled(
		JNIEnv *env, jclass clazz, jboolean enabled)
{
	(void)env;
	(void)clazz;
	__atomic_store_n(&text_capture_enabled, enabled ? 1 : 0, __ATOMIC_RELEASE);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetInjectEnabled(
		JNIEnv *env, jclass clazz, jboolean enabled, jboolean prefetch_enabled)
{
	pthread_mutex_lock(&text_inject_jni_lock);
	if (!text_inject_jvm) {
		(*env)->GetJavaVM(env, &text_inject_jvm);
	}
	if (!text_inject_bridge_cls && clazz) {
		text_inject_bridge_cls = (jclass)(*env)->NewGlobalRef(env, clazz);
	}
	if (!text_inject_mid && text_inject_bridge_cls) {
		text_inject_mid = (*env)->GetStaticMethodID(env, text_inject_bridge_cls, "translateForInject", "([BZ)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			text_inject_mid = NULL;
		}
	}
	if (!text_inject_begin_mid && text_inject_bridge_cls) {
		text_inject_begin_mid = (*env)->GetStaticMethodID(env, text_inject_bridge_cls, "beginTranslateForInject", "([BZ)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			text_inject_begin_mid = NULL;
		}
	}
	if (!text_inject_poll_mid && text_inject_bridge_cls) {
		text_inject_poll_mid = (*env)->GetStaticMethodID(env, text_inject_bridge_cls, "pollTranslateForInject", "([B)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			text_inject_poll_mid = NULL;
		}
	}
	if (!text_inject_prefetch_mid && text_inject_bridge_cls) {
		text_inject_prefetch_mid = (*env)->GetStaticMethodID(env, text_inject_bridge_cls, "prefetchBatchForInject", "([BZ)V");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			text_inject_prefetch_mid = NULL;
		}
	}
	pthread_mutex_unlock(&text_inject_jni_lock);
	__atomic_add_fetch(&text_inject_prefetch_epoch, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&text_prefetch_enabled, prefetch_enabled == JNI_TRUE, __ATOMIC_RELEASE);
	__atomic_store_n(&text_inject_enabled, enabled ? 1 : 0, __ATOMIC_RELEASE);
}

JNIEXPORT jbyteArray JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativePollCapturedText(
		JNIEnv *env, jclass clazz, jlong afterSeq)
{
	(void)clazz;
	pthread_mutex_lock(&text_capture_lock);
	if (text_capture_count == 0 || text_capture_seq <= (int64_t)afterSeq) {
		pthread_mutex_unlock(&text_capture_lock);
		return NULL;
	}

	char header[32];
	int hlen = snprintf(header, sizeof(header), "%lld\n", (long long)text_capture_seq);
	if (hlen < 0)
		hlen = 0;

	size_t total = (size_t)hlen;
	int matched = 0;
	for (int i = 0; i < text_capture_count; i++) {
		int idx = (text_capture_head + i) % TEXT_CAPTURE_RING_CAP;
		if (text_capture_ring[idx].seq > (int64_t)afterSeq && text_capture_ring[idx].text) {
			if (matched > 0)
				total += 1;
			total += 2 + text_capture_ring[idx].len;
			matched++;
		}
	}
	if (matched == 0) {
		pthread_mutex_unlock(&text_capture_lock);
		return NULL;
	}

	uint8_t *buf = (uint8_t *)malloc(total);
	if (!buf) {
		pthread_mutex_unlock(&text_capture_lock);
		return NULL;
	}
	size_t pos = 0;
	memcpy(buf + pos, header, (size_t)hlen);
	pos += (size_t)hlen;
	int emitted = 0;
	for (int i = 0; i < text_capture_count; i++) {
		int idx = (text_capture_head + i) % TEXT_CAPTURE_RING_CAP;
		if (text_capture_ring[idx].seq > (int64_t)afterSeq && text_capture_ring[idx].text) {
			if (emitted > 0)
				buf[pos++] = 0x1e;
			buf[pos++] = (uint8_t)text_capture_ring[idx].kind;
			buf[pos++] = '\t';
			memcpy(buf + pos, text_capture_ring[idx].text, text_capture_ring[idx].len);
			pos += text_capture_ring[idx].len;
			emitted++;
		}
	}
	pthread_mutex_unlock(&text_capture_lock);

	jbyteArray arr = (*env)->NewByteArray(env, (jsize)pos);
	if (arr) {
		(*env)->SetByteArrayRegion(env, arr, 0, (jsize)pos, (const jbyte *)buf);
	}
	free(buf);
	return arr;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_FontStatusBridge_nativeGetFontStatus(JNIEnv *env, jclass clazz)
{
	(void)env;
	(void)clazz;
	return (jint)gfx_user_font_status();
}
#endif

/* Callback-based AI translation now lives in ALICEHUB_XSYS4_CALLBACK_AI above. */
