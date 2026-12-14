// SDL2 has no portable programmable shading stage. Filter the engines'
// existing CPU pixels at 2x, then let SDL fit that texture to the viewport.
#include "sdl_upscaler.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

enum {
	SDL_UPSCALE_OFF = 0,
	SDL_UPSCALE_ANIME4K = 1,
	SDL_UPSCALE_CAS = 2,
	SDL_UPSCALE_LANCZOS = 3,
};

typedef struct {
	int16_t rgb[3];
} LanczosPixel;

typedef struct {
	Uint8 luma, blur, low, high;
} LumaPixel;

static int parse_env_int(const char *name, int fallback, int min_v, int max_v)
{
	const char *raw = SDL_getenv(name);
	if (!raw || !*raw)
		return fallback;
	char *end = NULL;
	long v = strtol(raw, &end, 10);
	if (end == raw || *end != '\0')
		return fallback;
	if (v < min_v)
		return min_v;
	if (v > max_v)
		return max_v;
	return (int)v;
}

static SDL_Rect expand_rect(SDL_Rect area, int radius, int width, int height)
{
	int right = SDL_min(width, area.x + area.w + radius);
	int bottom = SDL_min(height, area.y + area.h + radius);
	area.x = SDL_max(0, area.x - radius);
	area.y = SDL_max(0, area.y - radius);
	area.w = right - area.x;
	area.h = bottom - area.y;
	return area;
}

static const Uint32 *screen_row(const SDL_Surface *screen, int y)
{
	return (const Uint32 *)((const Uint8 *)screen->pixels + (size_t)y * screen->pitch);
}

static Uint8 channel(Uint32 color, int shift)
{
	return (Uint8)(color >> shift);
}

// Normalized Lanczos-2 weights at a quarter pixel, scaled by 1024.
// The other subpixel has the same weights in reverse order.
static int lanczos(int a, int b, int c, int d)
{
	return -86 * a + 889 * b + 239 * c - 18 * d;
}

// Each 2x subpixel lies one quarter of a texel towards its two neighbors.
static int interpolate(int center, int x, int y, int diagonal)
{
	return 9 * center + 3 * (x + y) + diagonal;
}

static void lanczos_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int stride = state->width * 2;
	LanczosPixel *horizontal = state->scratch;
	int first = SDL_max(0, area.y - 2);
	int end = SDL_min(state->height, area.y + area.h + 2);
	for (int y = first; y < end; y++) {
		const Uint32 *row = screen_row(screen, y);
		LanczosPixel *out = horizontal + (size_t)y * stride;
		for (int x = area.x; x < area.x + area.w; x++) {
			Uint32 a = row[SDL_max(0, x - 2)], b = row[SDL_max(0, x - 1)];
			Uint32 c = row[x], d = row[SDL_min(state->width - 1, x + 1)];
			Uint32 e = row[SDL_min(state->width - 1, x + 2)];
			// Keep six fractional bits and preserve overshoot for the vertical pass.
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int left = lanczos(channel(d, shift), channel(c, shift), channel(b, shift), channel(a, shift));
				int right = lanczos(channel(b, shift), channel(c, shift), channel(d, shift), channel(e, shift));
				out[x * 2].rgb[i] = (left + 8) >> 4;
				out[x * 2 + 1].rgb[i] = (right + 8) >> 4;
			}
		}
	}

	int strength = state->strength;
	SDL_bool anti_ring = state->anti_ring;
	for (int y = area.y; y < area.y + area.h; y++) {
		const LanczosPixel *a = horizontal + (size_t)SDL_max(0, y - 2) * stride;
		const LanczosPixel *b = horizontal + (size_t)SDL_max(0, y - 1) * stride;
		const LanczosPixel *c = horizontal + (size_t)y * stride;
		const LanczosPixel *d = horizontal + (size_t)SDL_min(state->height - 1, y + 1) * stride;
		const LanczosPixel *e = horizontal + (size_t)SDL_min(state->height - 1, y + 2) * stride;
		const Uint32 *s_cur = screen_row(screen, y);
		const Uint32 *s_prev = screen_row(screen, SDL_max(0, y - 1));
		const Uint32 *s_next = screen_row(screen, SDL_min(state->height - 1, y + 1));
		Uint8 *row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)row, *bottom = (Uint32 *)(row + pitch);
		for (int x = area.x * 2; x < (area.x + area.w) * 2; x++) {
			int sx = x >> 1;
			int nx = SDL_clamp(sx + ((x & 1) ? 1 : -1), 0, state->width - 1);
			Uint32 upper = 0xff000000, lower = 0xff000000;
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int up = (lanczos(d[x].rgb[i], c[x].rgb[i], b[x].rgb[i], a[x].rgb[i]) + 32768) >> 16;
				int down = (lanczos(b[x].rgb[i], c[x].rgb[i], d[x].rgb[i], e[x].rgb[i]) + 32768) >> 16;

				if (anti_ring || strength > 0) {
					int c0 = channel(s_cur[sx], shift);
					int cx = channel(s_cur[nx], shift);
					int pu = channel(s_prev[sx], shift);
					int pux = channel(s_prev[nx], shift);
					int pd = channel(s_next[sx], shift);
					int pdx = channel(s_next[nx], shift);
					if (strength > 0) {
						int avg_u = (c0 + cx + pu + pux + 2) >> 2;
						int avg_d = (c0 + cx + pd + pdx + 2) >> 2;
						up += (strength * 45 * (up - avg_u)) / 10000;
						down += (strength * 45 * (down - avg_d)) / 10000;
					}
					if (anti_ring) {
						int lo_u = SDL_min(SDL_min(c0, cx), SDL_min(pu, pux));
						int hi_u = SDL_max(SDL_max(c0, cx), SDL_max(pu, pux));
						int lo_d = SDL_min(SDL_min(c0, cx), SDL_min(pd, pdx));
						int hi_d = SDL_max(SDL_max(c0, cx), SDL_max(pd, pdx));
						up = SDL_clamp(up, lo_u, hi_u);
						down = SDL_clamp(down, lo_d, hi_d);
					}
				}
				upper |= (Uint32)SDL_clamp(up, 0, 255) << shift;
				lower |= (Uint32)SDL_clamp(down, 0, 255) << shift;
			}
			*top++ = upper;
			*bottom++ = lower;
		}
	}
}

// Integer 2x bilinear + 5-tap Contrast Adaptive Sharpening (CAS).
static void cas_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int w = state->width, h = state->height;
	float peak = -0.20f * SDL_clamp(state->strength / 200.0f, 0.0f, 1.0f);
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + dy / 2;
		int ny = SDL_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
		int py = SDL_max(0, y - 1);
		int qy = SDL_min(h - 1, y + 1);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_ny = screen_row(screen, ny);
		const Uint32 *r_n = screen_row(screen, py);
		const Uint32 *r_s = screen_row(screen, qy);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int dx = 0; dx < area.w * 2; dx++) {
			int x = area.x + dx / 2;
			int nx = SDL_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
			int lx = SDL_max(0, x - 1);
			int rx = SDL_min(w - 1, x + 1);
			Uint32 color = 0xff000000;
			for (int shift = 0; shift < 24; shift += 8) {
				int base = (interpolate(channel(r_c[x], shift), channel(r_c[nx], shift),
					channel(r_ny[x], shift), channel(r_ny[nx], shift)) + 8) >> 4;
				int n = channel(r_n[x], shift);
				int s = channel(r_s[x], shift);
				int we = channel(r_c[lx], shift);
				int ea = channel(r_c[rx], shift);
				int mn = SDL_min(base, SDL_min(SDL_min(n, s), SDL_min(we, ea)));
				int mx = SDL_max(base, SDL_max(SDL_max(n, s), SDL_max(we, ea)));
				int denom = mx > 0 ? mx : 1;
				float ratio = (float)SDL_min(mn, 255 - mx) / (float)denom;
				float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
				float weight = amp * peak;
				float sharpened = ((float)base + (float)(n + s + we + ea) * weight) / (1.0f + 4.0f * weight);
				int out_c = SDL_clamp((int)(sharpened + 0.5f), 0, 255);
				color |= (Uint32)out_c << shift;
			}
			out[dx] = color;
		}
	}
}

// Integer implementation of the Anime4K DoG shader in xsystem4/shaders/anime4k.f.glsl.
static int luma(Uint32 color)
{
	return (306 * channel(color, 16) + 601 * channel(color, 8) + 117 * channel(color, 0) + 512) >> 10;
}

static int gaussian(int a, int b, int c, int d, int e)
{
	return (63 * (a + e) + 251 * (b + d) + 396 * c + 512) >> 10;
}

static void anime4k_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int w = state->width, h = state->height;
	LumaPixel *horizontal = state->scratch;
	LumaPixel *stats = horizontal + (size_t)w * h;
	SDL_Rect samples = expand_rect(area, 1, w, h);
	int first = SDL_max(0, samples.y - 2);
	int end = SDL_min(h, samples.y + samples.h + 2);
	for (int y = first; y < end; y++) {
		const Uint32 *row = screen_row(screen, y);
		LumaPixel *out = horizontal + (size_t)y * w;
		int a = luma(row[SDL_max(0, samples.x - 2)]);
		int b = luma(row[SDL_max(0, samples.x - 1)]);
		int c = luma(row[samples.x]);
		int d = luma(row[SDL_min(w - 1, samples.x + 1)]);
		for (int x = samples.x; x < samples.x + samples.w; x++) {
			int e = luma(row[SDL_min(w - 1, x + 2)]);
			out[x] = (LumaPixel){c, gaussian(a, b, c, d, e),
				SDL_min(b, SDL_min(c, d)), SDL_max(b, SDL_max(c, d))};
			a = b;
			b = c;
			c = d;
			d = e;
		}
	}
	for (int y = samples.y; y < samples.y + samples.h; y++) {
		const LumaPixel *a = horizontal + (size_t)SDL_max(0, y - 2) * w;
		const LumaPixel *b = horizontal + (size_t)SDL_max(0, y - 1) * w;
		const LumaPixel *c = horizontal + (size_t)y * w;
		const LumaPixel *d = horizontal + (size_t)SDL_min(h - 1, y + 1) * w;
		const LumaPixel *e = horizontal + (size_t)SDL_min(h - 1, y + 2) * w;
		LumaPixel *out = stats + (size_t)y * w;
		for (int x = samples.x; x < samples.x + samples.w; x++) {
			out[x] = (LumaPixel){c[x].luma,
				gaussian(a[x].blur, b[x].blur, c[x].blur, d[x].blur, e[x].blur),
				SDL_min(b[x].low, SDL_min(c[x].low, d[x].low)),
				SDL_max(b[x].high, SDL_max(c[x].high, d[x].high))};
		}
	}

	int strength = state->strength;
	int deblur = state->deblur;
	SDL_bool anti_ring = state->anti_ring;

	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + dy / 2;
		int ny = SDL_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
		const Uint32 *row = screen_row(screen, y), *other = screen_row(screen, ny);
		const LumaPixel *top = stats + (size_t)y * w, *adjacent = stats + (size_t)ny * w;
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int dx = 0; dx < area.w * 2; dx++) {
			int x = area.x + dx / 2;
			int nx = SDL_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
			LumaPixel a = top[x], b = top[nx], c = adjacent[x], d = adjacent[nx];
			int value = interpolate(a.luma, b.luma, c.luma, d.luma);
			int blur = interpolate(a.blur, b.blur, c.blur, d.blur);
			int low = interpolate(a.low, b.low, c.low, d.low);
			int high = interpolate(a.high, b.high, c.high, d.high);
			int enhanced = value + (strength * (value - blur)) / 100;
			if (deblur > 0) {
				int span = high - low;
				// 0.03..0.16 on 0..4080 (16 * 255) is 122..653
				if (span > 122) {
					int edge_w = span >= 653 ? 1024 : ((span - 122) * 1024) / (653 - 122);
					int mid = (low + high) >> 1;
					int target = enhanced < mid ? low : high;
					int blend_w = (deblur * 45 * edge_w) / 10000;
					enhanced += ((target - enhanced) * blend_w) >> 10;
				}
			}
			int final_v = anti_ring
				? SDL_clamp(enhanced, low, high)
				: SDL_clamp(enhanced, 0, 255 * 16);
			int detail = final_v - value;
			Uint32 color = 0xff000000;
			for (int shift = 0; shift < 24; shift += 8) {
				int rgb = interpolate(channel(row[x], shift), channel(row[nx], shift),
					channel(other[x], shift), channel(other[nx], shift));
				color |= (Uint32)SDL_clamp((rgb + detail + 8) >> 4, 0, 255) << shift;
			}
			out[dx] = color;
		}
	}
}

void sdl_upscaler_reset(SdlUpscaler *state, SDL_Texture *native)
{
	if (state->output)
		SDL_DestroyTexture(state->output);
	SDL_FreeSurface(state->converted);
	SDL_free(state->scratch);
	SDL_zero(*state);
	if (!native)
		return;

	const char *mode = SDL_getenv("ALICEHUB_UPSCALER");
	if (!mode || !*mode || !SDL_strcmp(mode, "default"))
		return;
	if (!SDL_strcmp(mode, "nearest")) {
		SDL_SetTextureScaleMode(native, SDL_ScaleModeNearest);
		return;
	}
	if (!SDL_strcmp(mode, "anime4k")) {
		state->mode = SDL_UPSCALE_ANIME4K;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 80, 0, 200);
		state->deblur = parse_env_int("ALICEHUB_UPSCALER_DEBLUR", 0, 0, 100);
		state->anti_ring = parse_env_int("ALICEHUB_UPSCALER_ANTI_RING", 1, 0, 1) ? SDL_TRUE : SDL_FALSE;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 120, 100, 200);
	} else if (!SDL_strcmp(mode, "cas")) {
		state->mode = SDL_UPSCALE_CAS;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 75, 0, 200);
		state->deblur = 0;
		state->anti_ring = SDL_TRUE;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "lanczos")) {
		state->mode = SDL_UPSCALE_LANCZOS;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 0, 0, 200);
		state->deblur = 0;
		state->anti_ring = parse_env_int("ALICEHUB_UPSCALER_ANTI_RING", 1, 0, 1) ? SDL_TRUE : SDL_FALSE;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else {
		return;
	}
	if (SDL_QueryTexture(native, NULL, NULL, &state->width, &state->height) < 0) {
		state->mode = SDL_UPSCALE_OFF;
		return;
	}
	state->dirty = (SDL_Rect){0, 0, state->width, state->height};
}

void sdl_upscaler_dirty(SdlUpscaler *state, const SDL_Rect *area)
{
	if (state->width)
		SDL_UnionRect(&state->dirty, area, &state->dirty);
}

static SDL_bool prepare_output(SdlUpscaler *state, SDL_Renderer *renderer, SDL_Surface *source)
{
	int w = state->width, h = state->height;
	if (w <= 0 || h <= 0 || w > INT_MAX / 8 || h > INT_MAX / 2)
		return SDL_FALSE;
	if (state->mode == SDL_UPSCALE_ANIME4K || state->mode == SDL_UPSCALE_LANCZOS) {
		size_t bytes = state->mode == SDL_UPSCALE_ANIME4K ? sizeof(LumaPixel) * 2 : sizeof(LanczosPixel) * 2;
		if ((size_t)w > SIZE_MAX / bytes / h)
			return SDL_FALSE;
		state->scratch = SDL_malloc((size_t)w * h * bytes);
		if (!state->scratch)
			return SDL_FALSE;
	}
	if (source->format->format != SDL_PIXELFORMAT_XRGB8888) {
		state->converted = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_XRGB8888);
		if (!state->converted)
			return SDL_FALSE;
	}
	state->output = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
		SDL_TEXTUREACCESS_STREAMING, w * 2, h * 2);
	return state->output && SDL_SetTextureScaleMode(state->output, SDL_ScaleModeLinear) == 0;
}

SDL_Texture *sdl_upscaler_texture(SdlUpscaler *state, SDL_Renderer *renderer,
		SDL_Texture *native, SDL_Surface *source, SDL_Rect *src)
{
	if (!state->width || state->mode == SDL_UPSCALE_OFF ||
	    !source || source->w < state->width || source->h < state->height)
		return native;
	float sx, sy;
	SDL_RenderGetScale(renderer, &sx, &sy);
	float threshold = (float)state->min_scale_pct / 100.0f;
	if (sx <= threshold || sy <= threshold)
		return native;

	if (!state->output && !prepare_output(state, renderer, source)) {
		sdl_upscaler_reset(state, NULL);
		return native;
	}
	if (!SDL_RectEmpty(&state->dirty)) {
		// Keep a converted copy only for the indexed System 1–3 framebuffer.
		if (state->converted) {
			SDL_Rect dest = state->dirty;
			if (SDL_BlitSurface(source, &state->dirty, state->converted, &dest) < 0)
				return native;
			source = state->converted;
		}
		// Neighboring output pixels also depend on the updated input.
		int radius = state->mode == SDL_UPSCALE_ANIME4K ? 3 : 2;
		SDL_Rect area = expand_rect(state->dirty, radius, state->width, state->height);
		SDL_Rect output = {area.x * 2, area.y * 2, area.w * 2, area.h * 2};
		void *pixels;
		int pitch;
		if (SDL_LockTexture(state->output, &output, &pixels, &pitch) < 0)
			return native;
		if (state->mode == SDL_UPSCALE_ANIME4K)
			anime4k_2x(state, source, area, pixels, pitch);
		else if (state->mode == SDL_UPSCALE_CAS)
			cas_2x(state, source, area, pixels, pitch);
		else
			lanczos_2x(state, source, area, pixels, pitch);
		SDL_UnlockTexture(state->output);
		SDL_zero(state->dirty);
	}
	if (src)
		*src = (SDL_Rect){src->x * 2, src->y * 2, src->w * 2, src->h * 2};
	return state->output;
}
