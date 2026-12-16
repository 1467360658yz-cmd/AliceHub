#include <stdarg.h>

#include "effect.h"
#include "gfx.h"
#include "gfx_private.h"
#include "unittest.h"

SDL_Renderer *gfx_renderer;
SDL_Texture *gfx_texture;
surface_t *gfx_dibinfo;
SDL_Surface *main_surface;
int view_w, view_h;

static void (*redraw)(void *);
static void *redraw_arg;

void gfx_setRedrawHandler(void (*handler)(void *), void *arg) {
	redraw = handler;
	redraw_arg = arg;
}

void gfx_updateScreen(void) {
	if (redraw)
		redraw(redraw_arg);
}

void gfx_requestRedraw(void) {
	gfx_updateScreen();
}

SDL_Surface *gfx_createSurfaceView(SDL_Surface *sf, int x, int y, int w, int h) {
	return sdl_CreateSurfaceFrom(w, h, sdl_SurfaceFormat(sf), PIXEL_AT(sf, x, y), sf->pitch);
}

SDL_Surface *gfx_dib_to_surface_with_alpha(int x, int y, int w, int h) {
	SDL_Surface *sf = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
	ASSERT_TRUE(sf);
	SDL_Rect sr = { x, y, w, h };
	ASSERT_TRUE(SDL_BlitSurface(gfx_dibinfo->sdl_surface, &sr, sf, NULL) == 0);
	SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_BLEND);
	return sf;
}

SDL_Surface *gfx_dib_to_surface_colorkey(int x, int y, int w, int h, int col) {
	SDL_Surface *sf = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
	ASSERT_TRUE(sf);
	SDL_Rect sr = { x, y, w, h };
	ASSERT_TRUE(SDL_BlitSurface(gfx_dibinfo->sdl_surface, &sr, sf, NULL) == 0);
	Uint32 key = SDL_MapSurfaceRGB(sf, (col >> 16) & 0xff, (col >> 8) & 0xff, col & 0xff);
	for (int py = 0; py < h; py++) {
		Uint32 *row = (Uint32 *)PIXEL_AT(sf, 0, py);
		for (int px = 0; px < w; px++) {
			if ((row[px] & 0x00ffffffu) == (key & 0x00ffffffu))
				row[px] = 0;
			else
				row[px] |= 0xff000000u;
		}
	}
	SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_BLEND);
	return sf;
}

void sys_error(char *format, ...) {
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
	exit(1);
}

void sys_message(int level, char *format, ...) {
	va_list args;
	va_start(args, format);
	vfprintf(stderr, format, args);
	va_end(args);
}

static void mosaic_test(int w, int h, enum effect_type type) {
	view_w = w;
	view_h = h;
	main_surface = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(main_surface);
	gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);
	ASSERT_TRUE(gfx_renderer);
	ASSERT_TRUE(sdl_RenderTargetSupported(gfx_renderer));

	SDL_Surface *old = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
	SDL_Surface *new = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(old && new);
	ASSERT_TRUE(SDL_FillSurfaceRect(old, NULL, SDL_MapSurfaceRGB(old, 255, 0, 0)));
	ASSERT_TRUE(SDL_FillSurfaceRect(new, NULL, SDL_MapSurfaceRGB(new, 0, 0, 255)));
	surface_t old_as = { .sdl_surface = old };
	surface_t new_as = { .sdl_surface = new };
	SDL_Rect rect = { .w = w, .h = h };
	struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, type);
	ASSERT_TRUE(eff);

	const float progress[] = { 0.f, 0.01f, 0.39f, 0.5f, 0.61f, 0.99f, 1.f };
	for (int i = 0; i < sizeof(progress) / sizeof(*progress); i++) {
		SDL_ClearError();
		effect_step(eff, progress[i]);
		SDL_RenderPresent(gfx_renderer);
		ASSERT_STRCMP(SDL_GetError(), "");
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				Uint8 r, g, b;
				sdl_GetSurfaceRGB(*(Uint32 *)PIXEL_AT(main_surface, x, y), main_surface, &r, &g, &b);
				ASSERT_EQUAL(g, 0);
				if (type == EFFECT_MOSAIC || progress[i] == 1.f) {
					ASSERT_EQUAL(r, 0);
					ASSERT_EQUAL(b, 255);
				} else {
					ASSERT_TRUE(abs(r - (int)((1.f - progress[i]) * 255)) <= 2);
					ASSERT_TRUE(abs(b - (int)(progress[i] * 255)) <= 2);
				}
			}
		}
	}
	effect_finish(eff);
	SDL_DestroySurface(old);
	SDL_DestroySurface(new);
	SDL_DestroyRenderer(gfx_renderer);
	SDL_DestroySurface(main_surface);
}

static void batched_effect_test(int w, int h, enum effect_type type) {
	view_w = w;
	view_h = h;
	main_surface = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(main_surface);
	gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);
	ASSERT_TRUE(gfx_renderer);

	SDL_Surface *old = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
	SDL_Surface *new = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(old && new);
	ASSERT_TRUE(SDL_FillSurfaceRect(old, NULL, SDL_MapSurfaceRGB(old, 255, 0, 0)));
	ASSERT_TRUE(SDL_FillSurfaceRect(new, NULL, SDL_MapSurfaceRGB(new, 0, 0, 255)));
	surface_t old_as = { .sdl_surface = old };
	surface_t new_as = { .sdl_surface = new };
	SDL_Rect rect = { .w = w, .h = h };
	struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, type);
	ASSERT_TRUE(eff);

	const float progress[] = { 0.f, 0.01f, 0.25f, 0.5f, 0.75f, 0.99f, 1.f };
	for (size_t i = 0; i < sizeof(progress) / sizeof(*progress); i++) {
		SDL_ClearError();
		SDL_SetRenderDrawColor(gfx_renderer, 0, 0, 0, 255);
		SDL_RenderClear(gfx_renderer);
		effect_step(eff, progress[i]);
		SDL_RenderPresent(gfx_renderer);
		ASSERT_STRCMP(SDL_GetError(), "");

		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				Uint8 r, g, b;
				sdl_GetSurfaceRGB(*(Uint32 *)PIXEL_AT(main_surface, x, y), main_surface, &r, &g, &b);
				if (type == EFFECT_POLYGON_ROTATE_Y || type == EFFECT_POLYGON_ROTATE_Y_CW
						|| type == EFFECT_POLYGON_ROTATE_X || type == EFFECT_POLYGON_ROTATE_X_CW) {
					ASSERT_EQUAL(g, 0);
					if (progress[i] == 0.5f) {
						ASSERT_EQUAL(r, 0);
						ASSERT_EQUAL(b, 0);
					} else if (progress[i] < 0.5f) {
						ASSERT_EQUAL(b, 0);
					} else {
						ASSERT_EQUAL(r, 0);
					}
				} else if (type == EFFECT_DITHERING_FADEOUT || type == EFFECT_DITHERING_FADEIN
						|| type == EFFECT_DITHERING_WHITEOUT || type == EFFECT_DITHERING_WHITEIN) {
					bool is_black = (r == 0 && g == 0 && b == 0);
					bool is_white = (r == 255 && g == 255 && b == 255);
					bool is_src = (type == EFFECT_DITHERING_FADEOUT || type == EFFECT_DITHERING_WHITEOUT)
						? (r == 255 && g == 0 && b == 0)
						: (r == 0 && g == 0 && b == 255);
					if (type == EFFECT_DITHERING_FADEOUT || type == EFFECT_DITHERING_FADEIN)
						ASSERT_TRUE(is_src || is_black);
					else
						ASSERT_TRUE(is_src || is_white);
				} else if (type == EFFECT_ZIGZAG_CROSSFADE) {
					ASSERT_EQUAL(g, 0);
					if (progress[i] == 0.f) {
						ASSERT_EQUAL(r, 255);
						ASSERT_EQUAL(b, 0);
					} else if (progress[i] == 1.f) {
						ASSERT_EQUAL(r, 0);
						ASSERT_EQUAL(b, 255);
					}
				} else {
					ASSERT_EQUAL(g, 0);
					ASSERT_TRUE((int)r + (int)b >= 253 && (int)r + (int)b <= 255);
				}
			}
		}
	}

	effect_finish(eff);
	SDL_DestroySurface(old);
	SDL_DestroySurface(new);
	SDL_DestroyRenderer(gfx_renderer);
	SDL_DestroySurface(main_surface);
}

static void subrect_screen_texture_test(enum effect_type type) {
	const int W = 128, H = 96;
	SDL_Rect sub = { 24, 18, 37, 29 };
	view_w = W;
	view_h = H;
	main_surface = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(main_surface);
	gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);
	ASSERT_TRUE(gfx_renderer);

	SDL_Surface *screen_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
	SDL_Surface *other_sf = sdl_CreateSurface(sub.w, sub.h, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(screen_sf && other_sf);
	// Bright green outside sub-rect to detect any UV bleed from is_screen_texture == true!
	ASSERT_TRUE(SDL_FillSurfaceRect(screen_sf, NULL, SDL_MapSurfaceRGB(screen_sf, 0, 255, 0)));
	ASSERT_TRUE(SDL_FillSurfaceRect(screen_sf, &sub, SDL_MapSurfaceRGB(screen_sf, 255, 0, 0)));
	ASSERT_TRUE(SDL_FillSurfaceRect(other_sf, NULL, SDL_MapSurfaceRGB(other_sf, 0, 0, 255)));

	gfx_texture = SDL_CreateTextureFromSurface(gfx_renderer, screen_sf);
	ASSERT_TRUE(gfx_texture);
	surface_t other_as = { .sdl_surface = other_sf };

	for (int screen_as_new = 0; screen_as_new < 2; screen_as_new++) {
		struct effect *eff = screen_as_new
			? effect_init(&sub, &other_as, 0, 0, NULL, sub.x, sub.y, type)
			: effect_init(&sub, NULL, sub.x, sub.y, &other_as, 0, 0, type);
		ASSERT_TRUE(eff);

		const float progress[] = { 0.f, 0.25f, 0.5f, 0.75f, 1.f };
		for (size_t i = 0; i < sizeof(progress) / sizeof(*progress); i++) {
			SDL_ClearError();
			effect_step(eff, progress[i]);
			SDL_RenderPresent(gfx_renderer);
			ASSERT_STRCMP(SDL_GetError(), "");

			for (int y = 0; y < H; y++) {
				for (int x = 0; x < W; x++) {
					Uint8 r, g, b;
					sdl_GetSurfaceRGB(*(Uint32 *)PIXEL_AT(main_surface, x, y), main_surface, &r, &g, &b);
					bool inside = (x >= sub.x && x < sub.x + sub.w && y >= sub.y && y < sub.y + sub.h);
					if (inside) {
						// Must NEVER sample the green border outside sub-rect!
						ASSERT_EQUAL(g, 0);
					} else if (type != EFFECT_POLYGON_ROTATE_Y && type != EFFECT_POLYGON_ROTATE_Y_CW
							&& type != EFFECT_POLYGON_ROTATE_X && type != EFFECT_POLYGON_ROTATE_X_CW) {
						ASSERT_EQUAL(r, 0);
						ASSERT_EQUAL(g, 255);
						ASSERT_EQUAL(b, 0);
					}
				}
			}
		}
		effect_finish(eff);
	}

	SDL_DestroyTexture(gfx_texture);
	gfx_texture = NULL;
	SDL_DestroySurface(screen_sf);
	SDL_DestroySurface(other_sf);
	SDL_DestroyRenderer(gfx_renderer);
	SDL_DestroySurface(main_surface);
}

static void sprite_effect_test(void) {
	const int W = 64, H = 48;
	view_w = W;
	view_h = H;
	main_surface = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(main_surface);
	gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);
	ASSERT_TRUE(gfx_renderer);

	SDL_Surface *dib_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
	ASSERT_TRUE(dib_sf);
	ASSERT_TRUE(SDL_FillSurfaceRect(dib_sf, NULL, SDL_MapSurfaceRGB(dib_sf, 255, 0, 0)));
	SDL_Rect fg_rect = { 8, 6, 20, 16 };
	ASSERT_TRUE(SDL_FillSurfaceRect(dib_sf, &fg_rect, SDL_MapSurfaceRGB(dib_sf, 0, 0, 255)));
	surface_t dib = { .sdl_surface = dib_sf };
	gfx_dibinfo = &dib;

	SDL_Rect dst = { 0, 0, W, H };
	struct effect *eff_skip = sprite_effect_init(&dst, 0, 0, 0, 0, 0xff0000, EFFECT_SKIP_LINE_UP_DOWN);
	ASSERT_TRUE(eff_skip);
	effect_step(eff_skip, 0.5f);
	SDL_RenderPresent(gfx_renderer);
	ASSERT_STRCMP(SDL_GetError(), "");
	effect_finish(eff_skip);

	struct effect *eff_raster = sprite_effect_init(&dst, 0, 0, 0, 0, -1, EFFECT_RASTER_BLEND);
	ASSERT_TRUE(eff_raster);
	effect_step(eff_raster, 0.5f);
	SDL_RenderPresent(gfx_renderer);
	ASSERT_STRCMP(SDL_GetError(), "");
	effect_finish(eff_raster);

	gfx_dibinfo = NULL;
	SDL_DestroySurface(dib_sf);
	SDL_DestroyRenderer(gfx_renderer);
	SDL_DestroySurface(main_surface);
}

int main(void) {
#if XSYSTEM35_SDL_VERSION == 2
	ASSERT_EQUAL(SDL_Init(SDL_INIT_VIDEO), 0);
#else
	ASSERT_TRUE(SDL_Init(SDL_INIT_VIDEO));
#endif
	const int sizes[][2] = { {640, 480}, {37, 29}, {1, 1}, {1, 9}, {9, 1} };
	for (size_t i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		mosaic_test(sizes[i][0], sizes[i][1], EFFECT_MOSAIC);
		mosaic_test(sizes[i][0], sizes[i][1], EFFECT_CROSSFADE_MOSAIC);
	}

	const enum effect_type batched_types[] = {
		EFFECT_ZIGZAG_CROSSFADE,
		EFFECT_POLYGON_ROTATE_Y,
		EFFECT_POLYGON_ROTATE_Y_CW,
		EFFECT_POLYGON_ROTATE_X,
		EFFECT_POLYGON_ROTATE_X_CW,
		EFFECT_SKIP_LINE_UP_DOWN,
		EFFECT_SKIP_LINE_LR_RL,
		EFFECT_CIRCLE_WIPE_OUT,
		EFFECT_CIRCLE_WIPE_IN,
		EFFECT_CROSSFADE_DOWN,
		EFFECT_CROSSFADE_UP,
		EFFECT_CROSSFADE_LR,
		EFFECT_CROSSFADE_RL,
		EFFECT_CROSSFADE_UP_DOWN,
		EFFECT_CROSSFADE_LR_RL,
		EFFECT_BLIND_DOWN,
		EFFECT_BLIND_UP,
		EFFECT_BLIND_LR,
		EFFECT_BLIND_RL,
		EFFECT_BLIND_UP_DOWN,
		EFFECT_BLIND_DOWN_LR,
		EFFECT_DITHERING_FADEOUT,
		EFFECT_DITHERING_FADEIN,
		EFFECT_DITHERING_WHITEOUT,
		EFFECT_DITHERING_WHITEIN,
	};
	const int batched_sizes[][2] = { {160, 120}, {37, 29}, {1, 1}, {1, 9}, {9, 1} };
	for (size_t s = 0; s < sizeof(batched_sizes) / sizeof(*batched_sizes); s++) {
		for (size_t t = 0; t < sizeof(batched_types) / sizeof(*batched_types); t++) {
			batched_effect_test(batched_sizes[s][0], batched_sizes[s][1], batched_types[t]);
		}
	}

	const enum effect_type subrect_types[] = {
		EFFECT_ZIGZAG_CROSSFADE,
		EFFECT_POLYGON_ROTATE_Y,
		EFFECT_POLYGON_ROTATE_X,
		EFFECT_SKIP_LINE_UP_DOWN,
		EFFECT_SKIP_LINE_LR_RL,
		EFFECT_CIRCLE_WIPE_OUT,
		EFFECT_CIRCLE_WIPE_IN,
		EFFECT_CROSSFADE_DOWN,
		EFFECT_CROSSFADE_UP_DOWN,
		EFFECT_CROSSFADE_LR_RL,
		EFFECT_BLIND_DOWN,
		EFFECT_BLIND_UP_DOWN,
		EFFECT_BLIND_DOWN_LR,
	};
	for (size_t t = 0; t < sizeof(subrect_types) / sizeof(*subrect_types); t++) {
		subrect_screen_texture_test(subrect_types[t]);
	}

	sprite_effect_test();

	SDL_Quit();
	return 0;
}
