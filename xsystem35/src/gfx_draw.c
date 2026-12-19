/*
 * gfx_draw.c  SDL draw to surface
 *
 * Copyright (C) 2000-     Fumihiko Murata       <fmurata@p1.tcnet.ne.jp>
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
/* $Id: gfx_draw.c,v 1.13 2003/01/25 01:34:50 chikama Exp $ */

#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE) && !defined(_GNU_SOURCE) && !defined(_DEFAULT_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "config.h"

#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "sdl_compat.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "portab.h"
#include "system.h"
#include "gfx.h"
#include "gfx_private.h"
#include "font.h"
#include "ags.h"
#include "hacks.h"
#include "image.h"
#include "nact.h"
#include "modal.h"
#include "debugger.h"
#include "xsystem35_main.h"
#ifdef ALICEHUB_VITA
#include "event.h"
#endif
#ifdef ALICEHUB_SDL_UPSCALER
#include "../../cmake/sdl_upscaler.h"
static SdlUpscaler upscaler;
static bool upscaler_reload_requested;
static bool native_texture_dirty;
static SDL_Rect native_dirty_rect;
static unsigned char upscaler_cfg_lock;
static bool upscaler_cfg_pending;
static bool upscaler_cfg_clear_override;
static struct xsystem35_upscaler_config upscaler_cfg_staged;
static bool upscaler_cfg_override_active;
static struct xsystem35_upscaler_config upscaler_cfg_active;

/* Matches enum order in cmake/sdl_upscaler.c without mutating process environ. */
enum {
	GFX_UPSCALE_OFF = 0,
	GFX_UPSCALE_ANIME4K = 1,
	GFX_UPSCALE_FSR = 2,
	GFX_UPSCALE_CAS = 3,
	GFX_UPSCALE_LANCZOS = 4,
	GFX_UPSCALE_CATMULL_ROM = 5,
	GFX_UPSCALE_XBRZ = 6,
	GFX_UPSCALE_SHARP_BILINEAR = 7,
	GFX_UPSCALE_NEAREST_TONE = 8,
};

static int gfx_clamp_int(int v, int lo, int hi) {
	return v < lo ? lo : (v > hi ? hi : v);
}

static bool gfx_query_texture_size(SDL_Texture *tex, int *w, int *h) {
#if XSYSTEM35_SDL_VERSION == 3
	float fw = 0.0f, fh = 0.0f;
	if (!SDL_GetTextureSize(tex, &fw, &fh))
		return false;
	*w = (int)fw;
	*h = (int)fh;
	return true;
#else
	return SDL_QueryTexture(tex, NULL, NULL, w, h) == 0;
#endif
}

static void gfx_init_upscaler_gamma_lut(SdlUpscaler *state) {
	int g = gfx_clamp_int(state->gamma_pct, 70, 130);
	float inv_gamma = 100.0f / (float)g;
	for (int i = 0; i < 256; i++) {
		if (g == 100) {
			state->gamma_lut[i] = (Uint8)i;
		} else {
			float v = powf((float)i / 255.0f, inv_gamma) * 255.0f;
			state->gamma_lut[i] = (Uint8)gfx_clamp_int((int)(v + 0.5f), 0, 255);
		}
	}
}

static void gfx_apply_upscaler_override(SdlUpscaler *state, SDL_Texture *native,
		const struct xsystem35_upscaler_config *cfg) {
	if (!native) {
		sdl_upscaler_reset(state, NULL);
		return;
	}
	/* Reset output/staging and restore native texture's original scale mode. */
	sdl_upscaler_reset(state, native);

	const char *mode = (cfg && cfg->mode[0]) ? cfg->mode : "default";
	if (strcmp(mode, "default") == 0) {
		bool had_saved = state->has_saved_scale_mode;
		SDL_ScaleMode saved_mode = state->saved_scale_mode;
		sdl_upscaler_reset(state, NULL);
		state->has_saved_scale_mode = had_saved;
		state->saved_scale_mode = saved_mode;
		return;
	}

	int vibrance = cfg->has_vibrance ? gfx_clamp_int(cfg->vibrance, -50, 50) : 0;
	int gamma_pct = cfg->has_gamma ? gfx_clamp_int(cfg->gamma_pct, 70, 130) : 100;

	if (strcmp(mode, "nearest") == 0 && vibrance == 0 && gamma_pct == 100) {
		bool had_saved = state->has_saved_scale_mode;
		SDL_ScaleMode saved_mode = state->saved_scale_mode;
		sdl_upscaler_reset(state, NULL);
		state->has_saved_scale_mode = had_saved;
		state->saved_scale_mode = saved_mode;
		SDL_SetTextureScaleMode(native, SDL_SCALEMODE_NEAREST);
		return;
	}

	int mode_id = GFX_UPSCALE_OFF;
	int strength = 0;
	int deblur = 0;
	int edge_threshold = 0;
	int softness = 0;
	bool anti_ring = false;
	int min_scale_pct = 100;

	if (strcmp(mode, "nearest") == 0) {
		mode_id = GFX_UPSCALE_NEAREST_TONE;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else if (strcmp(mode, "anime4k") == 0) {
		mode_id = GFX_UPSCALE_ANIME4K;
		strength = cfg->has_strength ? gfx_clamp_int(cfg->strength, 0, 200) : 80;
		deblur = cfg->has_deblur ? gfx_clamp_int(cfg->deblur, 0, 100) : 0;
		edge_threshold = cfg->has_edge_threshold ? gfx_clamp_int(cfg->edge_threshold, 0, 100) : 15;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 0;
		anti_ring = cfg->has_anti_ring ? (cfg->anti_ring != 0) : true;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 120;
	} else if (strcmp(mode, "fsr") == 0) {
		mode_id = GFX_UPSCALE_FSR;
		strength = cfg->has_strength ? gfx_clamp_int(cfg->strength, 0, 200) : 85;
		edge_threshold = cfg->has_edge_threshold ? gfx_clamp_int(cfg->edge_threshold, 0, 100) : 15;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 0;
		anti_ring = cfg->has_anti_ring ? (cfg->anti_ring != 0) : true;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else if (strcmp(mode, "cas") == 0) {
		mode_id = GFX_UPSCALE_CAS;
		strength = cfg->has_strength ? gfx_clamp_int(cfg->strength, 0, 200) : 75;
		edge_threshold = cfg->has_edge_threshold ? gfx_clamp_int(cfg->edge_threshold, 0, 100) : 10;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 0;
		anti_ring = true;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else if (strcmp(mode, "lanczos") == 0) {
		mode_id = GFX_UPSCALE_LANCZOS;
		strength = cfg->has_strength ? gfx_clamp_int(cfg->strength, 0, 200) : 0;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 0;
		anti_ring = cfg->has_anti_ring ? (cfg->anti_ring != 0) : true;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else if (strcmp(mode, "catmull_rom") == 0) {
		mode_id = GFX_UPSCALE_CATMULL_ROM;
		strength = cfg->has_strength ? gfx_clamp_int(cfg->strength, 0, 200) : 0;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 0;
		anti_ring = cfg->has_anti_ring ? (cfg->anti_ring != 0) : true;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else if (strcmp(mode, "xbrz") == 0) {
		mode_id = GFX_UPSCALE_XBRZ;
		strength = cfg->has_strength ? gfx_clamp_int(cfg->strength, 0, 200) : 100;
		edge_threshold = cfg->has_edge_threshold ? gfx_clamp_int(cfg->edge_threshold, 0, 100) : 20;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 0;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else if (strcmp(mode, "sharp_bilinear") == 0) {
		mode_id = GFX_UPSCALE_SHARP_BILINEAR;
		softness = cfg->has_softness ? gfx_clamp_int(cfg->softness, 0, 100) : 25;
		min_scale_pct = cfg->has_min_scale ? gfx_clamp_int(cfg->min_scale_pct, 100, 200) : 100;
	} else {
		bool had_saved = state->has_saved_scale_mode;
		SDL_ScaleMode saved_mode = state->saved_scale_mode;
		sdl_upscaler_reset(state, NULL);
		state->has_saved_scale_mode = had_saved;
		state->saved_scale_mode = saved_mode;
		return;
	}

	int w = 0, h = 0;
	if (!gfx_query_texture_size(native, &w, &h) || w <= 0 || h <= 0) {
		bool had_saved = state->has_saved_scale_mode;
		SDL_ScaleMode saved_mode = state->saved_scale_mode;
		sdl_upscaler_reset(state, NULL);
		state->has_saved_scale_mode = had_saved;
		state->saved_scale_mode = saved_mode;
		return;
	}

	state->mode = mode_id;
	state->strength = strength;
	state->deblur = deblur;
	state->edge_threshold = edge_threshold;
	state->softness = softness;
	state->vibrance = vibrance;
	state->gamma_pct = gamma_pct;
	state->min_scale_pct = min_scale_pct;
	state->anti_ring = anti_ring;
	state->width = w;
	state->height = h;
	state->dirty = (SDL_Rect){0, 0, w, h};
	gfx_init_upscaler_gamma_lut(state);
}

static void gfx_resetUpscalerForNative(SDL_Texture *native) {
	if (upscaler_cfg_override_active)
		gfx_apply_upscaler_override(&upscaler, native, &upscaler_cfg_active);
	else
		sdl_upscaler_reset(&upscaler, native);
}
#endif
#if defined(ALICEHUB_LINUX) || (defined(_WIN32) && defined(ALICEHUB_CONTROLS))
#include "perf_telemetry.h"
#endif
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
#include "hub/controller_runtime.h"
#endif

static _Atomic bool gfx_dirty;
static gfx_RedrawFunc redraw_handler;
static void *redraw_handler_arg;
static SDL_Surface *staging_surface;
static SDL_Texture *staging_texture;
static bool staging_dirty;
static SDL_Rect staging_dirty_rect;

void gfx_invalidateStaging(void) {
	staging_texture = NULL;
	staging_dirty = true;
#ifdef ALICEHUB_SDL_UPSCALER
	native_texture_dirty = false;
	native_dirty_rect = (SDL_Rect){0, 0, 0, 0};
	gfx_resetUpscalerForNative(gfx_texture);
#endif
}

static SDL_Rect gfx_clipStagingRect(SDL_Rect r) {
	if (!staging_surface)
		return (SDL_Rect){0, 0, 0, 0};
	if (r.x < 0) {
		r.w += r.x;
		r.x = 0;
	}
	if (r.y < 0) {
		r.h += r.y;
		r.y = 0;
	}
	if (r.x + r.w > staging_surface->w)
		r.w = staging_surface->w - r.x;
	if (r.y + r.h > staging_surface->h)
		r.h = staging_surface->h - r.y;
	if (r.w <= 0 || r.h <= 0)
		return (SDL_Rect){0, 0, 0, 0};
	return r;
}

static void gfx_uploadStagingRect(SDL_Rect r) {
	r = gfx_clipStagingRect(r);
	if (r.w > 0 && r.h > 0) {
		const uint8_t *src = (const uint8_t *)staging_surface->pixels +
			(size_t)r.y * (size_t)staging_surface->pitch + (size_t)r.x * 4u;
		SDL_UpdateTexture(gfx_texture, &r, src, staging_surface->pitch);
	}
}

#ifdef ALICEHUB_SDL_UPSCALER
static void gfx_markNativeDirty(SDL_Rect r) {
	if (r.w <= 0 || r.h <= 0)
		return;
	if (!native_texture_dirty) {
		native_dirty_rect = r;
		native_texture_dirty = true;
	} else {
		int x0 = min(native_dirty_rect.x, r.x);
		int y0 = min(native_dirty_rect.y, r.y);
		int x1 = max(native_dirty_rect.x + native_dirty_rect.w, r.x + r.w);
		int y1 = max(native_dirty_rect.y + native_dirty_rect.h, r.y + r.h);
		native_dirty_rect = (SDL_Rect){x0, y0, x1 - x0, y1 - y0};
	}
}

static void gfx_flushNativeTexture(void) {
	if (!native_texture_dirty || !gfx_texture || !staging_surface)
		return;
	gfx_uploadStagingRect(native_dirty_rect);
	native_texture_dirty = false;
	native_dirty_rect = (SDL_Rect){0, 0, 0, 0};
}
#endif

static void gfx_flushStaging(void) {
	if (!gfx_texture || !staging_surface)
		return;
	if (staging_texture != gfx_texture) {
		if (staging_surface->w == view_w && staging_surface->h == view_h) {
			SDL_UpdateTexture(gfx_texture, NULL, staging_surface->pixels, staging_surface->pitch);
			staging_texture = gfx_texture;
			staging_dirty = false;
#ifdef ALICEHUB_SDL_UPSCALER
			native_texture_dirty = false;
			native_dirty_rect = (SDL_Rect){0, 0, 0, 0};
			SDL_Rect full = {0, 0, view_w, view_h};
			sdl_upscaler_dirty(&upscaler, &full);
#endif
		}
		return;
	}
#ifdef ALICEHUB_SDL_UPSCALER
	if (native_texture_dirty) {
		if (staging_dirty) {
			SDL_Rect r = gfx_clipStagingRect(staging_dirty_rect);
			if (r.w > 0 && r.h > 0) {
				gfx_markNativeDirty(r);
				sdl_upscaler_dirty(&upscaler, &r);
			}
			staging_dirty = false;
		}
		gfx_flushNativeTexture();
		return;
	}
#endif
	if (!staging_dirty)
		return;
	SDL_Rect r = gfx_clipStagingRect(staging_dirty_rect);
	if (r.w > 0 && r.h > 0) {
		gfx_uploadStagingRect(r);
#ifdef ALICEHUB_SDL_UPSCALER
		sdl_upscaler_dirty(&upscaler, &r);
#endif
	}
	staging_dirty = false;
}

static void gfx_pal_check(void) {
	if (nact->ags.pal_changed) {
		nact->ags.pal_changed = false;
		gfx_setPalette(nact->ags.pal, 0, 256);
	}
}

static Uint32 palette_color(uint8_t c) {
	if (sdl_SurfaceBitsPerPixel(main_surface) == 8)
		return c;
	return SDL_MapSurfaceRGB(main_surface, gfx_palette->colors[c].r, gfx_palette->colors[c].g, gfx_palette->colors[c].b);
}

SDL_Color gfx_getPaletteColor(uint8_t color) {
	return gfx_palette->colors[color];
}

#ifdef __ANDROID__
static volatile uint64_t s35_android_rendered_frames = 0;

uint64_t gfx_android_get_rendered_frame_count(void) {
	return __atomic_load_n(&s35_android_rendered_frames, __ATOMIC_RELAXED);
}
#else
uint64_t gfx_android_get_rendered_frame_count(void) {
	return 0;
}
#endif

#ifdef ALICEHUB_VITA
static SDL_Texture *vita_cursor_tex[2] = { NULL, NULL };
static SDL_Renderer *vita_cursor_renderer = NULL;

void gfx_vita_invalidateCursor(void) {
	for (int i = 0; i < 2; i++) {
		if (vita_cursor_tex[i]) {
			SDL_DestroyTexture(vita_cursor_tex[i]);
			vita_cursor_tex[i] = NULL;
		}
	}
	vita_cursor_renderer = NULL;
}

static void draw_vita_cursor(void) {
	int cx = 0, cy = 0;
	bool clicking = false;
	if (!gfx_renderer || !event_get_vita_cursor(&cx, &cy, &clicking))
		return;
	if (vita_cursor_renderer != gfx_renderer)
		gfx_vita_invalidateCursor();
	int slot = clicking ? 1 : 0;
	if (!vita_cursor_tex[slot]) {
		static const uint16_t outline[16] = {
			0x0001, 0x0003, 0x0007, 0x000f,
			0x001f, 0x003f, 0x007f, 0x00ff,
			0x01ff, 0x03ff, 0x07ff, 0x007f,
			0x00f7, 0x00f3, 0x01e0, 0x00c0,
		};
		static const uint16_t fill[16] = {
			0x0000, 0x0000, 0x0002, 0x0006,
			0x000e, 0x001e, 0x003e, 0x007e,
			0x00fe, 0x01fe, 0x003e, 0x0036,
			0x0062, 0x0060, 0x00c0, 0x0000,
		};
		uint8_t rgba[16 * 16 * 4];
		memset(rgba, 0, sizeof(rgba));
		SDL_Color border = { 20, 24, 34, 255 };
		SDL_Color inner = clicking ? (SDL_Color){ 127, 206, 255, 255 } : (SDL_Color){ 248, 250, 255, 255 };
		for (int row = 0; row < 16; row++) {
			for (int col = 0; col < 16; col++) {
				uint8_t *px = &rgba[(row * 16 + col) * 4];
				if (fill[row] & (1u << col)) {
					px[0] = inner.r; px[1] = inner.g; px[2] = inner.b; px[3] = 255;
				} else if (outline[row] & (1u << col)) {
					px[0] = border.r; px[1] = border.g; px[2] = border.b; px[3] = 255;
				}
			}
		}
		SDL_Texture *t = SDL_CreateTexture(gfx_renderer, SDL_PIXELFORMAT_RGBA32,
		                                   SDL_TEXTUREACCESS_STATIC, 16, 16);
		if (!t)
			return;
		SDL_UpdateTexture(t, NULL, rgba, 16 * 4);
		SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
#if SDL_VERSION_ATLEAST(2, 0, 12)
		SDL_SetTextureScaleMode(t, SDL_ScaleModeNearest);
#endif
		vita_cursor_tex[slot] = t;
		vita_cursor_renderer = gfx_renderer;
	}
	int vw = 640, vh = 480;
	gfx_getViewSize(&vw, &vh);
	int sz = (vh >= 360) ? (vh / 18) : 20;
	if (sz < 16) sz = 16;
	SDL_Rect dst = { cx, cy, sz, sz };
	SDL_RenderCopy(gfx_renderer, vita_cursor_tex[slot], NULL, &dst);
}
#endif

void gfx_updateScreen(void) {
	gfx_servicePendingScreenshot();
#ifdef ALICEHUB_SDL_UPSCALER
	if (__atomic_exchange_n(&upscaler_reload_requested, false, __ATOMIC_ACQ_REL)) {
		bool has_cfg = false;
		bool clear_ov = false;
		struct xsystem35_upscaler_config cfg;
		while (__atomic_test_and_set(&upscaler_cfg_lock, __ATOMIC_ACQUIRE)) {}
		if (upscaler_cfg_pending) {
			cfg = upscaler_cfg_staged;
			upscaler_cfg_pending = false;
			upscaler_cfg_clear_override = false;
			has_cfg = true;
		} else if (upscaler_cfg_clear_override) {
			upscaler_cfg_clear_override = false;
			clear_ov = true;
		}
		__atomic_clear(&upscaler_cfg_lock, __ATOMIC_RELEASE);
		if (has_cfg) {
			upscaler_cfg_active = cfg;
			upscaler_cfg_override_active = true;
		} else if (clear_ov) {
			upscaler_cfg_override_active = false;
		}
		if (gfx_texture)
			gfx_resetUpscalerForNative(gfx_texture);
		atomic_store_explicit(&gfx_dirty, true, memory_order_release);
	}
#endif
	if (!atomic_load_explicit(&gfx_dirty, memory_order_acquire))
		return;
#ifdef ALICEHUB_SDL_UPSCALER
	bool upscaler_owns_present = !redraw_handler && gfx_texture &&
		staging_surface && staging_texture == gfx_texture &&
		sdl_upscaler_is_active(&upscaler);
	if (upscaler_owns_present) {
		if (staging_dirty) {
			SDL_Rect r = gfx_clipStagingRect(staging_dirty_rect);
			if (r.w > 0 && r.h > 0) {
				sdl_upscaler_dirty(&upscaler, &r);
				gfx_markNativeDirty(r);
			}
			staging_dirty = false;
		}
	} else {
		gfx_flushStaging();
	}
#else
	gfx_flushStaging();
#endif
	SDL_RenderClear(gfx_renderer);
	if (redraw_handler) {
		redraw_handler(redraw_handler_arg);
	} else {
		SDL_Texture *display = gfx_texture;
#ifdef ALICEHUB_SDL_UPSCALER
		if (gfx_texture && staging_texture == gfx_texture) {
			display = sdl_upscaler_texture(&upscaler, gfx_renderer, gfx_texture, staging_surface, NULL);
			if (display == gfx_texture && native_texture_dirty)
				gfx_flushNativeTexture();
		}
#endif
		sdl_RenderTexture(gfx_renderer, display, NULL, NULL);
	}
	modal_render_overlay();
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
	switch_controls_draw_sdl(gfx_renderer);
#endif
#ifdef ALICEHUB_VITA
	draw_vita_cursor();
#endif
#ifdef __ANDROID__
	gfx_android_on_pre_swap();
#else
	gfx_desktop_on_pre_swap();
#endif
	SDL_RenderPresent(gfx_renderer);
#if defined(ALICEHUB_LINUX) || (defined(_WIN32) && defined(ALICEHUB_CONTROLS))
	perf_record_sdl_present("xsystem35", gfx_renderer);
#endif
#ifdef __ANDROID__
	__atomic_fetch_add(&s35_android_rendered_frames, 1, __ATOMIC_RELAXED);
	gfx_android_post_present_wait();
#else
	gfx_desktop_post_present_wait();
#endif
	atomic_store_explicit(&gfx_dirty, false, memory_order_release);
}

void gfx_setRedrawHandler(gfx_RedrawFunc fn, void *arg) {
	assert(!fn || !redraw_handler);
	if (fn)
		gfx_flushStaging();
	redraw_handler = fn;
	redraw_handler_arg = arg;
}

void gfx_requestRedraw(void) {
	atomic_store_explicit(&gfx_dirty, true, memory_order_release);
}

void gfx_requestUpscalerReload(void) {
#ifdef ALICEHUB_SDL_UPSCALER
	while (__atomic_test_and_set(&upscaler_cfg_lock, __ATOMIC_ACQUIRE)) {}
	upscaler_cfg_pending = false;
	upscaler_cfg_clear_override = true;
	__atomic_clear(&upscaler_cfg_lock, __ATOMIC_RELEASE);
	__atomic_store_n(&upscaler_reload_requested, true, __ATOMIC_RELEASE);
#endif
	atomic_store_explicit(&gfx_dirty, true, memory_order_release);
}

void gfx_setUpscalerConfig(const struct xsystem35_upscaler_config *cfg) {
#ifdef ALICEHUB_SDL_UPSCALER
	if (cfg) {
		while (__atomic_test_and_set(&upscaler_cfg_lock, __ATOMIC_ACQUIRE)) {}
		upscaler_cfg_staged = *cfg;
		upscaler_cfg_pending = true;
		upscaler_cfg_clear_override = false;
		__atomic_clear(&upscaler_cfg_lock, __ATOMIC_RELEASE);
	}
	__atomic_store_n(&upscaler_reload_requested, true, __ATOMIC_RELEASE);
#else
	(void)cfg;
#endif
	atomic_store_explicit(&gfx_dirty, true, memory_order_release);
}

void gfx_resetDrawState(void) {
#ifdef ALICEHUB_SDL_UPSCALER
	__atomic_store_n(&upscaler_reload_requested, false, __ATOMIC_RELEASE);
	while (__atomic_test_and_set(&upscaler_cfg_lock, __ATOMIC_ACQUIRE)) {}
	upscaler_cfg_pending = false;
	upscaler_cfg_clear_override = false;
	__atomic_clear(&upscaler_cfg_lock, __ATOMIC_RELEASE);
	upscaler_cfg_override_active = false;
	memset(&upscaler_cfg_active, 0, sizeof(upscaler_cfg_active));
	sdl_upscaler_reset(&upscaler, NULL);
	native_texture_dirty = false;
	native_dirty_rect = (SDL_Rect){0, 0, 0, 0};
#endif
	redraw_handler = NULL;
	redraw_handler_arg = NULL;
	atomic_store_explicit(&gfx_dirty, false, memory_order_release);
	if (staging_surface) {
		SDL_DestroySurface(staging_surface);
		staging_surface = NULL;
	}
	staging_texture = NULL;
	staging_dirty = false;
	staging_dirty_rect = (SDL_Rect){0, 0, 0, 0};
}

/* off-screen の指定領域を Main Window へ転送 */
void gfx_updateArea(SDL_Rect *rect, SDL_Point *dst) {
	SDL_Rect sw = {0, 0, main_surface->w, main_surface->h};
	SDL_Rect dw = {0, 0, view_w, view_h};
	SDL_Rect sr = {rect->x, rect->y, rect->w, rect->h};
	SDL_Rect dr = {dst->x, dst->y, rect->w, rect->h};
	if (!ags_clipCopyRect(&sw, &dw, &sr.x, &sr.y, &dr.x, &dr.y, &sr.w, &sr.h))
		return;
	dr.w = sr.w;
	dr.h = sr.h;

	if (view_w > 0 && view_h > 0 &&
	    (!staging_surface || staging_surface->w != view_w || staging_surface->h != view_h)) {
		if (staging_surface)
			SDL_DestroySurface(staging_surface);
		staging_surface = sdl_CreateSurface(view_w, view_h, SDL_PIXELFORMAT_XRGB8888);
		staging_texture = NULL;
		staging_dirty = false;
#ifdef ALICEHUB_SDL_UPSCALER
		native_texture_dirty = false;
		native_dirty_rect = (SDL_Rect){0, 0, 0, 0};
#endif
		if (staging_surface) {
			SDL_FillSurfaceRect(staging_surface, NULL, 0);
			staging_dirty_rect = (SDL_Rect){0, 0, view_w, view_h};
			staging_dirty = true;
		}
	}

	if (staging_surface) {
		SDL_BlitSurface(main_surface, &sr, staging_surface, &dr);
		if (!staging_dirty) {
			staging_dirty_rect = dr;
			staging_dirty = true;
		} else {
			int x0 = min(staging_dirty_rect.x, dr.x);
			int y0 = min(staging_dirty_rect.y, dr.y);
			int x1 = max(staging_dirty_rect.x + staging_dirty_rect.w, dr.x + dr.w);
			int y1 = max(staging_dirty_rect.y + staging_dirty_rect.h, dr.y + dr.h);
			staging_dirty_rect = (SDL_Rect){x0, y0, x1 - x0, y1 - y0};
		}
	} else {
		SDL_Surface *sf;
		SDL_LockTextureToSurface(gfx_texture, &dr, &sf);
		SDL_BlitSurface(main_surface, &sr, sf, NULL);
		SDL_UnlockTexture(gfx_texture);
	}

	atomic_store_explicit(&gfx_dirty, true, memory_order_release);
}

/* 全画面更新 */
void gfx_updateAll(SDL_Rect *view_rect) {
	gfx_updateArea(view_rect, &(SDL_Point){0, 0});
}

static uint32_t gfx_palette_gen = 1;

/* Color の複数個指定 */
void gfx_setPalette(SDL_Color *pal, int first, int count) {
	SDL_SetPaletteColors(gfx_palette, pal + first, first, count);
	gfx_palette_gen++;
	if (!gfx_palette_gen)
		gfx_palette_gen = 1;
}

/* 矩形の描画 */
void gfx_drawRectangle(int x, int y, int w, int h, uint8_t c) {
	gfx_pal_check();
	Uint32 col = palette_color(c);

	SDL_Rect rect = {x, y, w, 1};
	SDL_FillSurfaceRect(main_surface, &rect, col);
	
	rect = (SDL_Rect){x, y, 1, h};
	SDL_FillSurfaceRect(main_surface, &rect, col);
	
	rect = (SDL_Rect){x, y + h - 1, w, 1};
	SDL_FillSurfaceRect(main_surface, &rect, col);
	
	rect = (SDL_Rect){x + w - 1, y, 1, h};
	SDL_FillSurfaceRect(main_surface, &rect, col);
}

/* 矩形塗りつぶし */
void gfx_fillRectangle(int x, int y, int w, int h, uint8_t c) {
	gfx_pal_check();
	
	SDL_Rect rect = {x, y, w, h};
	SDL_FillSurfaceRect(main_surface, &rect, palette_color(c));
}

void gfx_fillRectangleRGB(int x, int y, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
	if (sdl_SurfaceBitsPerPixel(main_surface) == 8)
		return;

	SDL_Rect rect = {x, y, w, h};
	SDL_FillSurfaceRect(main_surface, &rect, SDL_MapSurfaceRGB(main_surface, r, g, b));
}

void gfx_fillCircle(int left, int top, int diameter, uint8_t c) {
	diameter &= ~1;
	if (diameter <= 0)
		return;

	gfx_pal_check();
	Uint32 col = palette_color(c);

	// This draws a circle that is pixel-identical to System3.9's grDrawFillCircle.
	for (int y = 0; y < diameter; y++) {
		int dy = diameter - 2*y;
		int dx = diameter - 1;
		for (int x = 0; 2*x < diameter; x++) {
			if (dy*dy + dx*dx <= diameter*diameter) {
				SDL_Rect rect = {left + x, top + y, diameter - 2*x, 1};
				SDL_FillSurfaceRect(main_surface, &rect, col);
				break;
			}
			dx -= 2;
		}
	}
}

/* 領域コピー */
void gfx_copyArea(int sx, int sy, int w, int h, int dx, int dy) {
	if (sx == dx && sy == dy)
		return;

	SDL_Rect r_src = {sx, sy, w, h};
	SDL_Rect r_dst = {dx, dy, w, h};

	SDL_Rect intersect;
	if (SDL_GetRectIntersection(&r_src, &r_dst, &intersect)) {
		void* region = gfx_saveRegion(sx, sy, w, h);
		gfx_restoreRegion(region, dx, dy);
	} else {
		SDL_BlitSurface(main_surface, &r_src, main_surface, &r_dst);
	}
}

static void gfx_dib_sprite_copy(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, uint8_t sp) {
	gfx_pal_check();

	Uint32 col = palette_color(sp);
	SDL_Rect r_src = {sx, sy, w, h};
	SDL_Rect r_dst = {dx, dy, w, h};
	SDL_Rect intersect;
	if (dst == main_surface && SDL_GetRectIntersection(&r_src, &r_dst, &intersect)) {
		SDL_Surface *snap = gfx_saveRegion(sx, sy, w, h);
		if (!snap)
			return;
		SDL_SetSurfaceColorKey(snap, true, col);
		SDL_BlitSurface(snap, NULL, dst, &r_dst);
		gfx_delRegion(snap);
		return;
	}
	SDL_SetSurfaceColorKey(main_surface, true, col);
	SDL_BlitSurface(main_surface, &r_src, dst, &r_dst);
	SDL_SetSurfaceColorKey(main_surface, false, 0);
}

/*
 * dib に指定のパレット sp を抜いてコピー
 */
void gfx_copyAreaSP(int sx, int sy, int w, int h, int dx, int dy, uint8_t sp) {
	gfx_dib_sprite_copy(main_surface, sx, sy, w, h, dx, dy, sp);
}

SDL_Surface *gfx_dib_to_surface_colorkey(int x, int y, int w, int h, int sp) {
	SDL_Surface *s = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
	SDL_FillSurfaceRect(s, NULL, 0);
	gfx_dib_sprite_copy(s, x, y, w, h, 0, 0, sp);
	return s;
}

void gfx_drawImage8(cgdata *cg, int dx, int dy, int sprite_color) {
	int w = cg->width;
	int h = cg->height;
	SDL_Surface *s = sdl_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_INDEX8, cg->pic, w);
	
	gfx_pal_check();
	
	if (sdl_SurfaceBitsPerPixel(main_surface) > 8 && cg->pal) {
		SDL_SetPaletteColors(SDL_GetSurfacePalette(s), cg->pal, 0, 256);
	} else {
		SDL_SetSurfacePalette(s, gfx_palette);
	}
	
	if (sprite_color != -1)
		SDL_SetSurfaceColorKey(s, true, sprite_color);
	
	SDL_Rect r_dst = {dx, dy, w, h};
	
	SDL_BlitSurface(s, NULL, main_surface, &r_dst);
	SDL_DestroySurface(s);
}

/* 直線描画 */
void gfx_drawLine(int x1, int y1, int x2, int y2, uint8_t c) {
	gfx_pal_check();
	if (!main_surface || !main_surface->pixels)
		return;
	Uint32 col = palette_color(c);
	int bpp = sdl_SurfaceBytesPerPixel(main_surface);
	int w = main_surface->w;
	int h = main_surface->h;
	int pitch = main_surface->pitch;
	uint8_t *pixels = (uint8_t *)main_surface->pixels;

	int dx = abs(x2 - x1);
	int sx = x1 < x2 ? 1 : -1;
	int dy = -abs(y2 - y1);
	int sy = y1 < y2 ? 1 : -1;
	int err = dx + dy;

	for (;;) {
		if ((unsigned)x1 < (unsigned)w && (unsigned)y1 < (unsigned)h) {
			uint8_t *p = pixels + y1 * pitch + x1 * bpp;
			if (bpp == 1)
				*p = (uint8_t)col;
			else if (bpp == 2)
				*(uint16_t *)p = (uint16_t)col;
			else if (bpp == 4)
				*(uint32_t *)p = col;
		}
		if (x1 == x2 && y1 == y2)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x1 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y1 += sy;
		}
	}
}

#define TYPE uint8_t
#include "flood.h"
#undef TYPE
#define TYPE uint16_t
#include "flood.h"
#undef TYPE
#define TYPE uint32_t
#include "flood.h"
#undef TYPE

SDL_Rect gfx_floodFill(int x, int y, int c) {
	gfx_pal_check();
	Uint32 col = palette_color(c);

	switch (sdl_SurfaceBytesPerPixel(main_surface)) {
	case 1:
		return gfx_floodFill_uint8_t(x, y, col);
	case 2:
		return gfx_floodFill_uint16_t(x, y, col);
	case 4:
		return gfx_floodFill_uint32_t(x, y, col);
	default:
		WARNING("gfx_floodFill: unsupported DIB format");
		return (SDL_Rect){};
	}
}

static int nearest_color(int r, int g, int b) {
	int i, col, mind = INT_MAX;
	for (i = 0; i < 256; i++) {
		int dr = r - gfx_palette->colors[i].r;
		int dg = g - gfx_palette->colors[i].g;
		int db = b - gfx_palette->colors[i].b;
		int d = dr*dr*30 + dg*dg*59 + db*db*11;
		if (d < mind) {
			mind = d;
			col = i;
		}
	}
	return col;
}

// SDL can't blit ARGB to an indexed bitmap properly, so we do it ourselves.
void gfx_drawAntiAlias_8bpp(int dstx, int dsty, SDL_Surface *src, uint8_t col) {
	const SDL_Color *palette = gfx_palette->colors;
	static Uint8 cache[256 * 7];
	static uint32_t cache_pal_gen = 0;
	static int cache_col = -1;
	if (cache_pal_gen != gfx_palette_gen || cache_col != (int)col) {
		memset(cache, 0, 256);
		cache_pal_gen = gfx_palette_gen;
		cache_col = (int)col;
	}
	int src_bpp = sdl_SurfaceBytesPerPixel(src);
	bool fast_argb8888 = (sdl_SurfaceFormat(src) == SDL_PIXELFORMAT_ARGB8888 && src_bpp == 4);

	for (int y = 0; y < src->h && dsty + y < main_surface->h; y++) {
		if (dsty + y < 0)
			continue;
		int x0 = dstx < 0 ? -dstx : 0;
		uint8_t *sp = (uint8_t *)src->pixels + y * src->pitch + x0 * src_bpp;
		uint8_t *dp = (uint8_t *)main_surface->pixels
		              + (dsty + y) * main_surface->pitch + dstx + x0;
		int x_end = src->w;
		if (dstx + x_end > main_surface->w)
			x_end = main_surface->w - dstx;
		for (int x = x0; x < x_end; x++) {
			Uint8 alpha;
			if (fast_argb8888) {
				alpha = (Uint8)(*(const Uint32 *)sp >> 24);
			} else {
				Uint8 r, g, b;
				sdl_GetSurfaceRGBA(*(Uint32 *)sp, src, &r, &g, &b, &alpha);
			}
			alpha >>= 5;  // reduce bit depth
			if (!alpha) {
				// Transparent, do nothing.
			} else if (alpha == 7) {
				*dp = col;  // Fully opaque.
			} else if (cache[*dp] & (1 << alpha)) {
				*dp = cache[(alpha << 8) | *dp];
			} else {
				cache[*dp] |= (1 << alpha);
				int c = nearest_color(
					(palette[col].r * alpha + palette[*dp].r * (7 - alpha)) / 7,
					(palette[col].g * alpha + palette[*dp].g * (7 - alpha)) / 7,
					(palette[col].b * alpha + palette[*dp].b * (7 - alpha)) / 7);
				cache[(alpha << 8) | *dp] = c;
				*dp = c;
			}
			sp += src_bpp;
			dp++;
		}
	}
}

SDL_Rect gfx_drawStringMulti(int x, int y, const char *str_utf8, uint8_t col, FontSpec font,
		const SDL_Point *offsets, int count) {
	SDL_Rect r_dst = {};

	gfx_pal_check();
	if (!*str_utf8 || !offsets || count <= 0)
		return r_dst;

	bool antialias = font_get_antialias();
	// The post-effect in Rance 3 opening does not work properly if colors other
	// than the specified text color (32) are used.
	// https://github.com/kichikuou/xsystem35-sdl2/issues/54
	// In Rance 3, text color 32 is only used in the opening.
	if ((game_id == GAME_RANCE3 || game_id == GAME_RANCE3_ENG) && col == 32)
		antialias = false;

	SDL_Surface *fs = font_render_text(font, str_utf8, gfx_getPaletteColor(col), antialias);
	if (!fs)
		return r_dst;

	int overhang = font_cell_overhang(font);
	int base_y = y - overhang;
	bool is_8bpp_aa = (sdl_SurfaceBitsPerPixel(main_surface) == 8 && antialias);
	SDL_Rect r_src = {0, 0, fs->w, fs->h};
	for (int i = 0; i < count; i++) {
		int ox = x + offsets[i].x;
		int oy = base_y + offsets[i].y;
		if (is_8bpp_aa) {
			gfx_drawAntiAlias_8bpp(ox, oy, fs, col);
		} else {
			SDL_Rect dst = {ox, oy, fs->w, fs->h};
			sdl_BlitSurfaceClipped(fs, &r_src, main_surface, &dst);
		}
	}

	r_dst = (SDL_Rect){x + offsets[0].x, base_y + offsets[0].y, fs->w, fs->h};
	SDL_DestroySurface(fs);
	if (r_dst.y < 0) {
		r_dst.h += r_dst.y;
		r_dst.y = 0;
	}
	return r_dst;
}

SDL_Rect gfx_drawString(int x, int y, const char *str_utf8, uint8_t col, FontSpec font) {
	static const SDL_Point zero = {0, 0};
	return gfx_drawStringMulti(x, y, str_utf8, col, font, &zero, 1);
}

/*
 * 指定範囲にパレット col を rate の割合で重ねる CK1
 */
void gfx_wrapColor(int sx, int sy, int w, int h, uint8_t c, int rate) {
	gfx_pal_check();
	SDL_Surface *s = sdl_CreateSurface(w, h, sdl_SurfaceFormat(main_surface));
	assert(sdl_SurfaceBitsPerPixel(s) > 8);

	SDL_Rect r_src = {0, 0, w, h};
	SDL_FillSurfaceRect(s, &r_src, palette_color(c));
	
	SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
	SDL_SetSurfaceAlphaMod(s, rate);
	SDL_Rect r_dst = {sx, sy, w, h};
	SDL_BlitSurface(s, &r_src, main_surface, &r_dst);
	SDL_DestroySurface(s);
}
