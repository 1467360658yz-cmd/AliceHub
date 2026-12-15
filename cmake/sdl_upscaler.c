// SDL 2D renderers have no portable programmable shading stage. Filter the engines'
// existing CPU pixels at 2x, then let SDL fit that texture to the viewport.
#include "sdl_upscaler.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#if SDL_MAJOR_VERSION >= 3
static inline void upscaler_destroy_surface(SDL_Surface *s)
{
	if (s)
		SDL_DestroySurface(s);
}
static inline SDL_Surface *upscaler_create_xrgb_surface(int w, int h)
{
	return SDL_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
}
static inline Uint32 upscaler_surface_format(const SDL_Surface *s)
{
	return s->format;
}
static inline bool upscaler_query_texture_size(SDL_Texture *tex, int *w, int *h)
{
	float fw = 0.0f, fh = 0.0f;
	if (!SDL_GetTextureSize(tex, &fw, &fh))
		return false;
	*w = (int)fw;
	*h = (int)fh;
	return true;
}
static inline bool upscaler_get_scale_mode(SDL_Texture *tex, SDL_ScaleMode *mode)
{
	return SDL_GetTextureScaleMode(tex, mode);
}
static inline bool upscaler_set_scale_mode(SDL_Texture *tex, SDL_ScaleMode mode)
{
	return SDL_SetTextureScaleMode(tex, mode);
}
static inline void upscaler_union_rect(const SDL_Rect *a, const SDL_Rect *b, SDL_Rect *out)
{
	SDL_GetRectUnion(a, b, out);
}
static inline bool upscaler_blit_surface(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr)
{
	return SDL_BlitSurface(src, sr, dst, dr);
}
static inline bool upscaler_lock_texture(SDL_Texture *tex, const SDL_Rect *rect, void **pixels, int *pitch)
{
	return SDL_LockTexture(tex, rect, pixels, pitch);
}
static inline void upscaler_effective_scale(SDL_Renderer *renderer, int w, int h, float *sx, float *sy)
{
	*sx = 1.0f;
	*sy = 1.0f;
	if (w <= 0 || h <= 0)
		return;
	SDL_FRect lrect;
	if (SDL_GetRenderLogicalPresentationRect(renderer, &lrect) && lrect.w > 0.0f && lrect.h > 0.0f) {
		*sx = lrect.w / (float)w;
		*sy = lrect.h / (float)h;
		return;
	}
	int out_w = 0, out_h = 0;
	if (SDL_GetCurrentRenderOutputSize(renderer, &out_w, &out_h) && out_w > 0 && out_h > 0) {
		*sx = (float)out_w / (float)w;
		*sy = (float)out_h / (float)h;
	}
}
#define UPSCALER_SCALE_NEAREST SDL_SCALEMODE_NEAREST
#define UPSCALER_SCALE_LINEAR  SDL_SCALEMODE_LINEAR
#else
static inline void upscaler_destroy_surface(SDL_Surface *s)
{
	SDL_FreeSurface(s);
}
static inline SDL_Surface *upscaler_create_xrgb_surface(int w, int h)
{
	return SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_XRGB8888);
}
static inline Uint32 upscaler_surface_format(const SDL_Surface *s)
{
	return s->format->format;
}
static inline bool upscaler_query_texture_size(SDL_Texture *tex, int *w, int *h)
{
	return SDL_QueryTexture(tex, NULL, NULL, w, h) == 0;
}
static inline bool upscaler_get_scale_mode(SDL_Texture *tex, SDL_ScaleMode *mode)
{
	return SDL_GetTextureScaleMode(tex, mode) == 0;
}
static inline bool upscaler_set_scale_mode(SDL_Texture *tex, SDL_ScaleMode mode)
{
	return SDL_SetTextureScaleMode(tex, mode) == 0;
}
static inline void upscaler_union_rect(const SDL_Rect *a, const SDL_Rect *b, SDL_Rect *out)
{
	SDL_UnionRect(a, b, out);
}
static inline bool upscaler_blit_surface(SDL_Surface *src, const SDL_Rect *sr, SDL_Surface *dst, SDL_Rect *dr)
{
	return SDL_BlitSurface(src, sr, dst, dr) == 0;
}
static inline bool upscaler_lock_texture(SDL_Texture *tex, const SDL_Rect *rect, void **pixels, int *pitch)
{
	return SDL_LockTexture(tex, rect, pixels, pitch) == 0;
}
static inline void upscaler_effective_scale(SDL_Renderer *renderer, int w, int h, float *sx, float *sy)
{
	(void)w;
	(void)h;
	SDL_RenderGetScale(renderer, sx, sy);
}
#define UPSCALER_SCALE_NEAREST SDL_ScaleModeNearest
#define UPSCALER_SCALE_LINEAR  SDL_ScaleModeLinear
#endif

enum {
	SDL_UPSCALE_OFF = 0,
	SDL_UPSCALE_ANIME4K = 1,
	SDL_UPSCALE_FSR = 2,
	SDL_UPSCALE_CAS = 3,
	SDL_UPSCALE_LANCZOS = 4,
	SDL_UPSCALE_CATMULL_ROM = 5,
	SDL_UPSCALE_XBRZ = 6,
	SDL_UPSCALE_SHARP_BILINEAR = 7,
	SDL_UPSCALE_NEAREST_TONE = 8,
};

typedef struct {
	int16_t rgb[3];
} SeparablePixel;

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

static Uint32 pack_rgb(int r, int g, int b)
{
	return 0xff000000u |
		((Uint32)SDL_clamp(r, 0, 255) << 16) |
		((Uint32)SDL_clamp(g, 0, 255) << 8) |
		(Uint32)SDL_clamp(b, 0, 255);
}

static Uint32 apply_tone_pixel(const SdlUpscaler *state, int r, int g, int b)
{
	r = SDL_clamp(r, 0, 255);
	g = SDL_clamp(g, 0, 255);
	b = SDL_clamp(b, 0, 255);
	if (state->vibrance != 0) {
		int y = (306 * r + 601 * g + 117 * b + 512) >> 10;
		int mx = SDL_max(r, SDL_max(g, b));
		int mn = SDL_min(r, SDL_min(g, b));
		int sat = mx - mn;
		float vib = (float)state->vibrance / 100.0f;
		float factor = 1.0f + vib * (1.0f - ((float)sat / 255.0f) * (vib > 0.0f ? 0.65f : 0.25f));
		r = SDL_clamp((int)((float)y + ((float)(r - y)) * factor + 0.5f), 0, 255);
		g = SDL_clamp((int)((float)y + ((float)(g - y)) * factor + 0.5f), 0, 255);
		b = SDL_clamp((int)((float)y + ((float)(b - y)) * factor + 0.5f), 0, 255);
	}
	if (state->gamma_pct != 100) {
		r = state->gamma_lut[r];
		g = state->gamma_lut[g];
		b = state->gamma_lut[b];
	}
	return pack_rgb(r, g, b);
}

static int blend_soft(int value, int bilinear, int softness)
{
	if (softness <= 0)
		return value;
	int w = (softness * 65) / 100;
	if (w > 85)
		w = 85;
	return value + ((bilinear - value) * w) / 100;
}

// Normalized Lanczos-2 weights at a quarter pixel, scaled by 1024.
static int lanczos(int a, int b, int c, int d)
{
	return -86 * a + 889 * b + 239 * c - 18 * d;
}

// Normalized Catmull-Rom bicubic weights at a quarter pixel, scaled by 1024.
static int catmull_rom(int a, int b, int c, int d)
{
	return -72 * a + 888 * b + 232 * c - 24 * d;
}

// Each 2x subpixel lies one quarter of a texel towards its two neighbors.
static int interpolate(int center, int x, int y, int diagonal)
{
	return 9 * center + 3 * (x + y) + diagonal;
}

static void separable_cubic_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch, bool use_catmull)
{
	int stride = state->width * 2;
	SeparablePixel *horizontal = state->scratch;
	int first = SDL_max(0, area.y - 2);
	int end = SDL_min(state->height, area.y + area.h + 2);
	for (int y = first; y < end; y++) {
		const Uint32 *row = screen_row(screen, y);
		SeparablePixel *out = horizontal + (size_t)y * stride;
		for (int x = area.x; x < area.x + area.w; x++) {
			Uint32 a = row[SDL_max(0, x - 2)], b = row[SDL_max(0, x - 1)];
			Uint32 c = row[x], d = row[SDL_min(state->width - 1, x + 1)];
			Uint32 e = row[SDL_min(state->width - 1, x + 2)];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int ca = channel(a, shift), cb = channel(b, shift), cc = channel(c, shift);
				int cd = channel(d, shift), ce = channel(e, shift);
				int left = use_catmull ? catmull_rom(cd, cc, cb, ca) : lanczos(cd, cc, cb, ca);
				int right = use_catmull ? catmull_rom(cb, cc, cd, ce) : lanczos(cb, cc, cd, ce);
				out[x * 2].rgb[i] = (int16_t)((left + 8) >> 4);
				out[x * 2 + 1].rgb[i] = (int16_t)((right + 8) >> 4);
			}
		}
	}

	int strength = state->strength;
	int softness = state->softness;
	int sharp_scale = use_catmull ? 40 : 45;
	bool anti_ring = state->anti_ring;
	for (int y = area.y; y < area.y + area.h; y++) {
		const SeparablePixel *a = horizontal + (size_t)SDL_max(0, y - 2) * stride;
		const SeparablePixel *b = horizontal + (size_t)SDL_max(0, y - 1) * stride;
		const SeparablePixel *c = horizontal + (size_t)y * stride;
		const SeparablePixel *d = horizontal + (size_t)SDL_min(state->height - 1, y + 1) * stride;
		const SeparablePixel *e = horizontal + (size_t)SDL_min(state->height - 1, y + 2) * stride;
		const Uint32 *s_cur = screen_row(screen, y);
		const Uint32 *s_prev = screen_row(screen, SDL_max(0, y - 1));
		const Uint32 *s_next = screen_row(screen, SDL_min(state->height - 1, y + 1));
		Uint8 *row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)row, *bottom = (Uint32 *)(row + pitch);
		for (int x = area.x * 2; x < (area.x + area.w) * 2; x++) {
			int sx = x >> 1;
			int nx = SDL_clamp(sx + ((x & 1) ? 1 : -1), 0, state->width - 1);
			int up_ch[3], down_ch[3];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int up = ((use_catmull
					? catmull_rom(d[x].rgb[i], c[x].rgb[i], b[x].rgb[i], a[x].rgb[i])
					: lanczos(d[x].rgb[i], c[x].rgb[i], b[x].rgb[i], a[x].rgb[i])) + 32768) >> 16;
				int down = ((use_catmull
					? catmull_rom(b[x].rgb[i], c[x].rgb[i], d[x].rgb[i], e[x].rgb[i])
					: lanczos(b[x].rgb[i], c[x].rgb[i], d[x].rgb[i], e[x].rgb[i])) + 32768) >> 16;

				if (anti_ring || strength > 0 || softness > 0) {
					int c0 = channel(s_cur[sx], shift);
					int cx = channel(s_cur[nx], shift);
					int pu = channel(s_prev[sx], shift);
					int pux = channel(s_prev[nx], shift);
					int pd = channel(s_next[sx], shift);
					int pdx = channel(s_next[nx], shift);
					if (strength > 0) {
						int avg_u = (c0 + cx + pu + pux + 2) >> 2;
						int avg_d = (c0 + cx + pd + pdx + 2) >> 2;
						up += (strength * sharp_scale * (up - avg_u)) / 10000;
						down += (strength * sharp_scale * (down - avg_d)) / 10000;
					}
					if (anti_ring) {
						int lo_u = SDL_min(SDL_min(c0, cx), SDL_min(pu, pux));
						int hi_u = SDL_max(SDL_max(c0, cx), SDL_max(pu, pux));
						int lo_d = SDL_min(SDL_min(c0, cx), SDL_min(pd, pdx));
						int hi_d = SDL_max(SDL_max(c0, cx), SDL_max(pd, pdx));
						up = SDL_clamp(up, lo_u, hi_u);
						down = SDL_clamp(down, lo_d, hi_d);
					}
					if (softness > 0) {
						int bi_u = (interpolate(c0, cx, pu, pux) + 8) >> 4;
						int bi_d = (interpolate(c0, cx, pd, pdx) + 8) >> 4;
						up = blend_soft(up, bi_u, softness);
						down = blend_soft(down, bi_d, softness);
					}
				}
				up_ch[i] = up;
				down_ch[i] = down;
			}
			*top++ = apply_tone_pixel(state, up_ch[2], up_ch[1], up_ch[0]);
			*bottom++ = apply_tone_pixel(state, down_ch[2], down_ch[1], down_ch[0]);
		}
	}
}

static int luma(Uint32 color)
{
	return (306 * channel(color, 16) + 601 * channel(color, 8) + 117 * channel(color, 0) + 512) >> 10;
}

// 2x Edge-Directed Spatial Upsampling + RCAS sharpening (FSR 1.0 inspired).
static void fsr_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int w = state->width, h = state->height;
	float boost_base = SDL_clamp((float)state->strength / 100.0f * 0.55f, 0.0f, 1.2f);
	int thr = (state->edge_threshold * 64) / 100;
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + dy / 2;
		int ny = SDL_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_ny = screen_row(screen, ny);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int dx = 0; dx < area.w * 2; dx++) {
			int x = area.x + dx / 2;
			int nx = SDL_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
			Uint32 c0 = r_c[x], cx = r_c[nx], cy = r_ny[x], cd = r_ny[nx];
			int l0 = luma(c0), lx = luma(cx), ly = luma(cy), ld = luma(cd);
			// Compare opposite diagonal gradients to align interpolation along edges.
			int d_main = abs(l0 - ld);
			int d_anti = abs(lx - ly);
			int dir_diff = d_anti - d_main;
			int w0 = 9, wx = 3, wy = 3, wd = 1;
			if (dir_diff > 10) {
				// Edge runs along c0-cd diagonal; favor c0 and cd over cross corners.
				w0 = 10; wd = 3; wx = 2; wy = 1;
			} else if (dir_diff < -10) {
				// Edge runs along cx-cy diagonal; favor cx and cy for smooth diagonal.
				w0 = 7; wx = 4; wy = 4; wd = 1;
			}
			int rgb[3];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int v0 = channel(c0, shift), vx = channel(cx, shift);
				int vy = channel(cy, shift), vd = channel(cd, shift);
				int bi = (interpolate(v0, vx, vy, vd) + 8) >> 4;
				int val = (w0 * v0 + wx * vx + wy * vy + wd * vd + 8) >> 4;
				int mn = SDL_min(SDL_min(v0, vx), SDL_min(vy, vd));
				int mx = SDL_max(SDL_max(v0, vx), SDL_max(vy, vd));
				int span = mx - mn;
				if (state->strength > 0 && span > thr) {
					int avg = (v0 + vx + vy + vd + 2) >> 2;
					float gate = thr > 0 ? SDL_clamp((float)(span - thr) / 24.0f, 0.0f, 1.0f) : 1.0f;
					int denom = mx > 0 ? mx : 1;
					float ratio = (float)SDL_min(mn, 255 - mx) / (float)denom;
					float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
					val = (int)((float)val + (float)(val - avg) * amp * boost_base * gate + 0.5f);
					if (state->anti_ring)
						val = SDL_clamp(val, mn, mx);
				}
				val = blend_soft(val, bi, state->softness);
				rgb[i] = val;
			}
			out[dx] = apply_tone_pixel(state, rgb[2], rgb[1], rgb[0]);
		}
	}
}

// Integer 2x bilinear + 5-tap Contrast Adaptive Sharpening (CAS) with edge threshold.
static void cas_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int w = state->width, h = state->height;
	float peak_max = -0.20f * SDL_clamp(state->strength / 200.0f, 0.0f, 1.0f);
	int thr = (state->edge_threshold * 64) / 100;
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
			int rgb[3];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int base = (interpolate(channel(r_c[x], shift), channel(r_c[nx], shift),
					channel(r_ny[x], shift), channel(r_ny[nx], shift)) + 8) >> 4;
				int n = channel(r_n[x], shift);
				int s = channel(r_s[x], shift);
				int we = channel(r_c[lx], shift);
				int ea = channel(r_c[rx], shift);
				int mn = SDL_min(base, SDL_min(SDL_min(n, s), SDL_min(we, ea)));
				int mx = SDL_max(base, SDL_max(SDL_max(n, s), SDL_max(we, ea)));
				int span = mx - mn;
				float gate = thr > 0 ? SDL_clamp((float)(span - thr) / 24.0f, 0.0f, 1.0f) : 1.0f;
				int denom = mx > 0 ? mx : 1;
				float ratio = (float)SDL_min(mn, 255 - mx) / (float)denom;
				float amp = ratio > 0.0f ? sqrtf(ratio) : 0.0f;
				float weight = amp * peak_max * gate;
				float sharpened = ((float)base + (float)(n + s + we + ea) * weight) / (1.0f + 4.0f * weight);
				int out_c = SDL_clamp((int)(sharpened + 0.5f), 0, 255);
				rgb[i] = blend_soft(out_c, base, state->softness);
			}
			out[dx] = apply_tone_pixel(state, rgb[2], rgb[1], rgb[0]);
		}
	}
}

static int yuv_color_dist(Uint32 a, Uint32 b)
{
	int dr = abs((int)channel(a, 16) - (int)channel(b, 16));
	int dg = abs((int)channel(a, 8) - (int)channel(b, 8));
	int db = abs((int)channel(a, 0) - (int)channel(b, 0));
	int dy = (306 * dr + 601 * dg + 117 * db) >> 10;
	int du = abs(((int)channel(a, 0) - (int)channel(a, 8)) - ((int)channel(b, 0) - (int)channel(b, 8)));
	int dv = abs(((int)channel(a, 16) - (int)channel(a, 8)) - ((int)channel(b, 16) - (int)channel(b, 8)));
	return 4 * dy + (du >> 1) + (dv >> 1);
}

// 2x xBR-inspired edge-directed pixel vectorizer.
static void xbrz_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int w = state->width, h = state->height;
	int tol = 50 + ((100 - state->edge_threshold) * 260) / 100;
	int str = SDL_clamp(state->strength, 0, 150);
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + dy / 2;
		int vy = dy % 2 ? SDL_min(h - 1, y + 1) : SDL_max(0, y - 1);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_v = screen_row(screen, vy);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int dx = 0; dx < area.w * 2; dx++) {
			int x = area.x + dx / 2;
			int hx = dx % 2 ? SDL_min(w - 1, x + 1) : SDL_max(0, x - 1);
			Uint32 mc = r_c[x];
			Uint32 h_nb = r_c[hx];
			Uint32 v_nb = r_v[x];
			Uint32 diag = r_v[hx];

			int d_hv = yuv_color_dist(h_nb, v_nb);
			int d_ch = yuv_color_dist(mc, h_nb);
			int d_cv = yuv_color_dist(mc, v_nb);
			int min_c = SDL_min(d_ch, d_cv);
			int blend = 0;
			if (min_c > d_hv && d_hv < tol) {
				int ratio = ((min_c - d_hv) * 100) / SDL_max(tol, 16);
				if (ratio > 100)
					ratio = 100;
				blend = (ratio * str) / 150;
				if (blend > 90)
					blend = 90;
			}
			int rgb[3];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int c = channel(mc, shift);
				int edge = (channel(h_nb, shift) + channel(v_nb, shift) + 1) >> 1;
				int val = c + ((edge - c) * blend) / 100;
				if (state->softness > 0) {
					int bi = (interpolate(c, channel(h_nb, shift), channel(v_nb, shift), channel(diag, shift)) + 8) >> 4;
					val = val + ((bi - val) * state->softness * 35) / 10000;
				}
				rgb[i] = val;
			}
			out[dx] = apply_tone_pixel(state, rgb[2], rgb[1], rgb[0]);
		}
	}
}

// 2x Sharp Bilinear: retains sharp pixel centers with tunable soft edge blending.
static void sharp_bilinear_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	int w = state->width, h = state->height;
	// softness 0..100 maps center blend from 94% (crisp pixel) down to 56% (bilinear).
	int blend_bi = 12 + (state->softness * 88) / 100;
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + dy / 2;
		int ny = SDL_clamp(y + (dy % 2 ? 1 : -1), 0, h - 1);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_ny = screen_row(screen, ny);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int dx = 0; dx < area.w * 2; dx++) {
			int x = area.x + dx / 2;
			int nx = SDL_clamp(x + (dx % 2 ? 1 : -1), 0, w - 1);
			int rgb[3];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int c = channel(r_c[x], shift);
				int bi = (interpolate(c, channel(r_c[nx], shift),
					channel(r_ny[x], shift), channel(r_ny[nx], shift)) + 8) >> 4;
				rgb[i] = c + ((bi - c) * blend_bi) / 100;
			}
			out[dx] = apply_tone_pixel(state, rgb[2], rgb[1], rgb[0]);
		}
	}
}

// 2x Nearest with tone post-processing (only used when nearest has non-default vibrance/gamma).
static void nearest_tone_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	for (int y = area.y; y < area.y + area.h; y++) {
		const Uint32 *src_row = screen_row(screen, y);
		Uint8 *dst_row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)dst_row;
		Uint32 *bottom = (Uint32 *)(dst_row + pitch);
		for (int x = area.x; x < area.x + area.w; x++) {
			Uint32 p = src_row[x];
			Uint32 toned = apply_tone_pixel(state, channel(p, 16), channel(p, 8), channel(p, 0));
			*top++ = toned;
			*top++ = toned;
			*bottom++ = toned;
			*bottom++ = toned;
		}
	}
}

// Integer implementation of the Anime4K DoG shader in xsystem4/shaders/anime4k.f.glsl.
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
			out[x] = (LumaPixel){(Uint8)c, (Uint8)gaussian(a, b, c, d, e),
				(Uint8)SDL_min(b, SDL_min(c, d)), (Uint8)SDL_max(b, SDL_max(c, d))};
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
				(Uint8)gaussian(a[x].blur, b[x].blur, c[x].blur, d[x].blur, e[x].blur),
				(Uint8)SDL_min(b[x].low, SDL_min(c[x].low, d[x].low)),
				(Uint8)SDL_max(b[x].high, SDL_max(c[x].high, d[x].high))};
		}
	}

	int strength = state->strength;
	int deblur = state->deblur;
	int thr_16 = (state->edge_threshold * 816) / 100; // 0..0.20 * 4080
	int softness = state->softness;
	bool anti_ring = state->anti_ring;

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
			int span = high - low;
			int gate = 1024;
			if (thr_16 > 0) {
				int lo_g = (thr_16 * 35) / 100;
				int hi_g = thr_16 + 163;
				if (span <= lo_g)
					gate = 0;
				else if (span < hi_g)
					gate = ((span - lo_g) * 1024) / (hi_g - lo_g);
			}
			int enhanced = value + ((((strength * (value - blur)) / 100) * gate) >> 10);
			if (deblur > 0) {
				int lo_e = SDL_max(122, thr_16);
				int hi_e = SDL_max(653, thr_16 + 490);
				if (span > lo_e) {
					int edge_w = span >= hi_e ? 1024 : ((span - lo_e) * 1024) / (hi_e - lo_e);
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
			int rgb_out[3];
			for (int i = 0; i < 3; i++) {
				int shift = i * 8;
				int base16 = interpolate(channel(row[x], shift), channel(row[nx], shift),
					channel(other[x], shift), channel(other[nx], shift));
				int base8 = (base16 + 8) >> 4;
				int enh8 = SDL_clamp((base16 + detail + 8) >> 4, 0, 255);
				rgb_out[i] = blend_soft(enh8, base8, softness);
			}
			out[dx] = apply_tone_pixel(state, rgb_out[2], rgb_out[1], rgb_out[0]);
		}
	}
}

static void init_gamma_lut(SdlUpscaler *state)
{
	float inv_gamma = 100.0f / (float)SDL_clamp(state->gamma_pct, 70, 130);
	for (int i = 0; i < 256; i++) {
		if (state->gamma_pct == 100) {
			state->gamma_lut[i] = (Uint8)i;
		} else {
			float v = powf((float)i / 255.0f, inv_gamma) * 255.0f;
			state->gamma_lut[i] = (Uint8)SDL_clamp((int)(v + 0.5f), 0, 255);
		}
	}
}

void sdl_upscaler_reset(SdlUpscaler *state, SDL_Texture *native)
{
	bool had_saved = state->has_saved_scale_mode;
	SDL_ScaleMode saved_mode = state->saved_scale_mode;
	if (state->output)
		SDL_DestroyTexture(state->output);
	upscaler_destroy_surface(state->converted);
	SDL_free(state->scratch);
	SDL_zero(*state);
	if (!native)
		return;

	if (had_saved) {
		state->has_saved_scale_mode = true;
		state->saved_scale_mode = saved_mode;
		upscaler_set_scale_mode(native, saved_mode);
	} else if (upscaler_get_scale_mode(native, &saved_mode)) {
		state->has_saved_scale_mode = true;
		state->saved_scale_mode = saved_mode;
	}

	const char *mode = SDL_getenv("ALICEHUB_UPSCALER");
	if (!mode || !*mode || !SDL_strcmp(mode, "default"))
		return;

	state->vibrance = parse_env_int("ALICEHUB_UPSCALER_VIBRANCE", 0, -50, 50);
	state->gamma_pct = parse_env_int("ALICEHUB_UPSCALER_GAMMA", 100, 70, 130);

	if (!SDL_strcmp(mode, "nearest")) {
		if (state->vibrance == 0 && state->gamma_pct == 100) {
			upscaler_set_scale_mode(native, UPSCALER_SCALE_NEAREST);
			return;
		}
		state->mode = SDL_UPSCALE_NEAREST_TONE;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "anime4k")) {
		state->mode = SDL_UPSCALE_ANIME4K;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 80, 0, 200);
		state->deblur = parse_env_int("ALICEHUB_UPSCALER_DEBLUR", 0, 0, 100);
		state->edge_threshold = parse_env_int("ALICEHUB_UPSCALER_EDGE_THRESHOLD", 15, 0, 100);
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 0, 0, 100);
		state->anti_ring = parse_env_int("ALICEHUB_UPSCALER_ANTI_RING", 1, 0, 1) != 0;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 120, 100, 200);
	} else if (!SDL_strcmp(mode, "fsr")) {
		state->mode = SDL_UPSCALE_FSR;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 85, 0, 200);
		state->edge_threshold = parse_env_int("ALICEHUB_UPSCALER_EDGE_THRESHOLD", 15, 0, 100);
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 0, 0, 100);
		state->anti_ring = parse_env_int("ALICEHUB_UPSCALER_ANTI_RING", 1, 0, 1) != 0;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "cas")) {
		state->mode = SDL_UPSCALE_CAS;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 75, 0, 200);
		state->edge_threshold = parse_env_int("ALICEHUB_UPSCALER_EDGE_THRESHOLD", 10, 0, 100);
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 0, 0, 100);
		state->anti_ring = true;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "lanczos")) {
		state->mode = SDL_UPSCALE_LANCZOS;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 0, 0, 200);
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 0, 0, 100);
		state->anti_ring = parse_env_int("ALICEHUB_UPSCALER_ANTI_RING", 1, 0, 1) != 0;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "catmull_rom")) {
		state->mode = SDL_UPSCALE_CATMULL_ROM;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 0, 0, 200);
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 0, 0, 100);
		state->anti_ring = parse_env_int("ALICEHUB_UPSCALER_ANTI_RING", 1, 0, 1) != 0;
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "xbrz")) {
		state->mode = SDL_UPSCALE_XBRZ;
		state->strength = parse_env_int("ALICEHUB_UPSCALER_STRENGTH", 100, 0, 200);
		state->edge_threshold = parse_env_int("ALICEHUB_UPSCALER_EDGE_THRESHOLD", 20, 0, 100);
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 0, 0, 100);
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else if (!SDL_strcmp(mode, "sharp_bilinear")) {
		state->mode = SDL_UPSCALE_SHARP_BILINEAR;
		state->softness = parse_env_int("ALICEHUB_UPSCALER_SOFTNESS", 25, 0, 100);
		state->min_scale_pct = parse_env_int("ALICEHUB_UPSCALER_MIN_SCALE", 100, 100, 200);
	} else {
		return;
	}
	init_gamma_lut(state);
	if (!upscaler_query_texture_size(native, &state->width, &state->height)) {
		state->mode = SDL_UPSCALE_OFF;
		return;
	}
	state->dirty = (SDL_Rect){0, 0, state->width, state->height};
}

void sdl_upscaler_dirty(SdlUpscaler *state, const SDL_Rect *area)
{
	if (state->width)
		upscaler_union_rect(&state->dirty, area, &state->dirty);
}

static bool prepare_output(SdlUpscaler *state, SDL_Renderer *renderer, SDL_Surface *source)
{
	int w = state->width, h = state->height;
	if (w <= 0 || h <= 0 || w > INT_MAX / 8 || h > INT_MAX / 2)
		return false;
	if (state->mode == SDL_UPSCALE_ANIME4K ||
	    state->mode == SDL_UPSCALE_LANCZOS ||
	    state->mode == SDL_UPSCALE_CATMULL_ROM) {
		size_t bytes = state->mode == SDL_UPSCALE_ANIME4K
			? sizeof(LumaPixel) * 2
			: sizeof(SeparablePixel) * 2;
		if ((size_t)w > SIZE_MAX / bytes / h)
			return false;
		state->scratch = SDL_malloc((size_t)w * h * bytes);
		if (!state->scratch)
			return false;
	}
	if (upscaler_surface_format(source) != SDL_PIXELFORMAT_XRGB8888) {
		state->converted = upscaler_create_xrgb_surface(w, h);
		if (!state->converted)
			return false;
	}
	state->output = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
		SDL_TEXTUREACCESS_STREAMING, w * 2, h * 2);
	SDL_ScaleMode scale_mode = state->mode == SDL_UPSCALE_NEAREST_TONE
		? UPSCALER_SCALE_NEAREST
		: UPSCALER_SCALE_LINEAR;
	return state->output && upscaler_set_scale_mode(state->output, scale_mode);
}

SDL_Texture *sdl_upscaler_texture(SdlUpscaler *state, SDL_Renderer *renderer,
		SDL_Texture *native, SDL_Surface *source, SDL_Rect *src)
{
	if (!state->width || state->mode == SDL_UPSCALE_OFF ||
	    !source || source->w < state->width || source->h < state->height)
		return native;
	float sx, sy;
	upscaler_effective_scale(renderer, state->width, state->height, &sx, &sy);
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
			if (!upscaler_blit_surface(source, &state->dirty, state->converted, &dest))
				return native;
			source = state->converted;
		}
		int radius = state->mode == SDL_UPSCALE_ANIME4K ? 3 : 2;
		SDL_Rect area = expand_rect(state->dirty, radius, state->width, state->height);
		SDL_Rect output = {area.x * 2, area.y * 2, area.w * 2, area.h * 2};
		void *pixels;
		int pitch;
		if (!upscaler_lock_texture(state->output, &output, &pixels, &pitch))
			return native;
		switch (state->mode) {
		case SDL_UPSCALE_ANIME4K:
			anime4k_2x(state, source, area, pixels, pitch);
			break;
		case SDL_UPSCALE_FSR:
			fsr_2x(state, source, area, pixels, pitch);
			break;
		case SDL_UPSCALE_CAS:
			cas_2x(state, source, area, pixels, pitch);
			break;
		case SDL_UPSCALE_LANCZOS:
			separable_cubic_2x(state, source, area, pixels, pitch, false);
			break;
		case SDL_UPSCALE_CATMULL_ROM:
			separable_cubic_2x(state, source, area, pixels, pitch, true);
			break;
		case SDL_UPSCALE_XBRZ:
			xbrz_2x(state, source, area, pixels, pitch);
			break;
		case SDL_UPSCALE_SHARP_BILINEAR:
			sharp_bilinear_2x(state, source, area, pixels, pitch);
			break;
		case SDL_UPSCALE_NEAREST_TONE:
			nearest_tone_2x(state, source, area, pixels, pitch);
			break;
		default:
			break;
		}
		SDL_UnlockTexture(state->output);
		SDL_zero(state->dirty);
	}
	if (src)
		*src = (SDL_Rect){src->x * 2, src->y * 2, src->w * 2, src->h * 2};
	return state->output;
}
