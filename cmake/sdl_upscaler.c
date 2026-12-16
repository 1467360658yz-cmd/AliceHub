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
typedef SDL_AtomicInt upscaler_atomic_int;
static inline int upscaler_atomic_get(upscaler_atomic_int *a)
{
	return SDL_GetAtomicInt(a);
}
static inline void upscaler_atomic_set(upscaler_atomic_int *a, int v)
{
	SDL_SetAtomicInt(a, v);
}
static inline void upscaler_lock_spinlock(SDL_SpinLock *lock)
{
	SDL_LockSpinlock(lock);
}
static inline void upscaler_unlock_spinlock(SDL_SpinLock *lock)
{
	SDL_UnlockSpinlock(lock);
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
typedef SDL_atomic_t upscaler_atomic_int;
static inline int upscaler_atomic_get(upscaler_atomic_int *a)
{
	return SDL_AtomicGet(a);
}
static inline void upscaler_atomic_set(upscaler_atomic_int *a, int v)
{
	SDL_AtomicSet(a, v);
}
static inline void upscaler_lock_spinlock(SDL_SpinLock *lock)
{
	SDL_AtomicLock(lock);
}
static inline void upscaler_unlock_spinlock(SDL_SpinLock *lock)
{
	SDL_AtomicUnlock(lock);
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
	int16_t rgb[4];
} SeparablePixel;

typedef struct {
	Uint8 luma, blur, low, high;
} LumaPixel;

// Q14 fixed-point LUTs shared by CAS and FSR sharpening:
// cas_sqrt_lut[mx][num] = round(sqrt(num / max(mx, 1)) * 16384),
// where 0 <= mn <= mx <= 255 and num = min(mn, 255 - mx) <= 127 (64 KB).
// cas_k_lut[u] = round((w / (1 - 4*w)) * 16384) for w = 0.20 * (u / 2048) (4 KB).
static uint16_t cas_sqrt_lut[256][128];
static uint16_t cas_k_lut[2049];
static upscaler_atomic_int cas_lut_ready;
static SDL_SpinLock cas_lut_lock = 0;

static void cas_lut_init(void)
{
	if (upscaler_atomic_get(&cas_lut_ready))
		return;
	upscaler_lock_spinlock(&cas_lut_lock);
	if (!upscaler_atomic_get(&cas_lut_ready)) {
		for (int mx = 0; mx < 256; mx++) {
			int denom = mx > 0 ? mx : 1;
			for (int num = 0; num < 128; num++) {
				if (num == 0 || num > mx) {
					cas_sqrt_lut[mx][num] = 0;
				} else {
					double r = sqrt((double)num / (double)denom);
					int q = (int)(r * 16384.0 + 0.5);
					cas_sqrt_lut[mx][num] = (uint16_t)(q > 16384 ? 16384 : q);
				}
			}
		}
		for (int u = 0; u <= 2048; u++) {
			double w = 0.20 * ((double)u / 2048.0);
			double k = w / (1.0 - 4.0 * w);
			int q = (int)(k * 16384.0 + 0.5);
			cas_k_lut[u] = (uint16_t)(q > 16384 ? 16384 : q);
		}
		upscaler_atomic_set(&cas_lut_ready, 1);
	}
	upscaler_unlock_spinlock(&cas_lut_lock);
}

// Exact truncating x / 100 for |x| < 2^30.
static inline int div100_trunc(int x)
{
	if (x >= 0)
		return (int)(((uint64_t)(uint32_t)x * 42949673ULL) >> 32);
	return -(int)(((uint64_t)(uint32_t)(-x) * 42949673ULL) >> 32);
}

// Exact truncating x / 150 for 0 <= x <= 28728.
static inline int div150_nonneg(int x)
{
	return (int)(((uint32_t)x * 27963u) >> 22);
}

// Exact truncating x / 10000 for |x| <= 21053761.
static inline int div10000_trunc(int x)
{
	if (x >= 0)
		return (int)(((uint64_t)(uint32_t)x * 6871948ULL) >> 36);
	return -(int)(((uint64_t)(uint32_t)(-x) * 6871948ULL) >> 36);
}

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

static inline Uint8 channel(Uint32 color, int shift)
{
	return (Uint8)(color >> shift);
}

static inline Uint32 pack_rgb(int r, int g, int b)
{
	return 0xff000000u |
		((Uint32)SDL_clamp(r, 0, 255) << 16) |
		((Uint32)SDL_clamp(g, 0, 255) << 8) |
		(Uint32)SDL_clamp(b, 0, 255);
}

static inline Uint32 apply_tone_pixel(const SdlUpscaler *state, int r, int g, int b)
{
	if (state->vibrance == 0 && state->gamma_pct == 100)
		return pack_rgb(r, g, b);
	r = SDL_clamp(r, 0, 255);
	g = SDL_clamp(g, 0, 255);
	b = SDL_clamp(b, 0, 255);
	if (state->vibrance != 0) {
		int y = (306 * r + 601 * g + 117 * b + 512) >> 10;
		int mx = SDL_max(r, SDL_max(g, b));
		int mn = SDL_min(r, SDL_min(g, b));
		int sat = mx - mn;
		int vib = state->vibrance;
		int term = vib * (25500 - sat * (vib > 0 ? 65 : 25));
		int fdelta = term >= 0
			? (int)(((uint64_t)(uint32_t)term * 431181ULL + (1ULL << 25)) >> 26)
			: -(int)(((uint64_t)(uint32_t)(-term) * 431181ULL + (1ULL << 25)) >> 26);
		int factor_q14 = 16384 + fdelta;
		int nr = (y << 14) + (r - y) * factor_q14 + 8192;
		int ng = (y << 14) + (g - y) * factor_q14 + 8192;
		int nb = (y << 14) + (b - y) * factor_q14 + 8192;
		r = nr <= 0 ? 0 : (nr >= (255 << 14) ? 255 : (int)((uint32_t)nr >> 14));
		g = ng <= 0 ? 0 : (ng >= (255 << 14) ? 255 : (int)((uint32_t)ng >> 14));
		b = nb <= 0 ? 0 : (nb >= (255 << 14) ? 255 : (int)((uint32_t)nb >> 14));
	}
	if (state->gamma_pct != 100) {
		r = state->gamma_lut[r];
		g = state->gamma_lut[g];
		b = state->gamma_lut[b];
	}
	return 0xff000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | (Uint32)b;
}

static inline Uint32 finish_pixel(const SdlUpscaler *state, bool no_tone, int r, int g, int b)
{
	if (no_tone)
		return pack_rgb(r, g, b);
	return apply_tone_pixel(state, r, g, b);
}

static inline int soft_weight(int softness)
{
	if (softness <= 0)
		return 0;
	int w = (softness * 65) / 100;
	return w > 85 ? 85 : w;
}

static inline int blend_soft_w(int value, int bilinear, int w)
{
	if (w <= 0)
		return value;
	return value + div100_trunc((bilinear - value) * w);
}

static inline int cubic_tap(int a, int b, int c, int d, int w0, int w1, int w2, int w3)
{
	return w0 * a + w1 * b + w2 * c + w3 * d;
}

// Each 2x subpixel lies one quarter of a texel towards its two neighbors.
static inline int interpolate(int center, int x, int y, int diagonal)
{
	return 9 * center + 3 * (x + y) + diagonal;
}

static inline void separable_cubic_2x_kernel(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch,
		int w0, int w1, int w2, int w3, int sharp_scale)
{
	if (area.w <= 0 || area.h <= 0)
		return;
	int width = state->width;
	int height = state->height;
	int stride = width * 2;
	SeparablePixel *horizontal = state->scratch;
	int first = SDL_max(0, area.y - 2);
	int end = SDL_min(height, area.y + area.h + 2);
	int x_end = area.x + area.w;
	for (int y = first; y < end; y++) {
		const Uint32 *row = screen_row(screen, y);
		SeparablePixel *out = horizontal + (size_t)y * stride;
		Uint32 a = row[SDL_max(0, area.x - 2)];
		Uint32 b = row[SDL_max(0, area.x - 1)];
		Uint32 c = row[area.x];
		Uint32 d = row[SDL_min(width - 1, area.x + 1)];
		for (int x = area.x; x < x_end; x++) {
			Uint32 e = row[SDL_min(width - 1, x + 2)];
			SeparablePixel *dst = out + x * 2;
			if ((((a ^ c) | (b ^ c) | (d ^ c) | (e ^ c)) & 0x00ffffffu) == 0) {
				int16_t b0 = (int16_t)((int)channel(c, 0) << 6);
				int16_t b1 = (int16_t)((int)channel(c, 8) << 6);
				int16_t b2 = (int16_t)((int)channel(c, 16) << 6);
				dst[0] = (SeparablePixel){{b0, b1, b2, 0}};
				dst[1] = (SeparablePixel){{b0, b1, b2, 0}};
			} else {
				int a0 = channel(a, 0), b0 = channel(b, 0), c0 = channel(c, 0), d0 = channel(d, 0), e0 = channel(e, 0);
				int a1 = channel(a, 8), b1 = channel(b, 8), c1 = channel(c, 8), d1 = channel(d, 8), e1 = channel(e, 8);
				int a2 = channel(a, 16), b2 = channel(b, 16), c2 = channel(c, 16), d2 = channel(d, 16), e2 = channel(e, 16);
				dst[0].rgb[0] = (int16_t)((cubic_tap(d0, c0, b0, a0, w0, w1, w2, w3) + 8) >> 4);
				dst[1].rgb[0] = (int16_t)((cubic_tap(b0, c0, d0, e0, w0, w1, w2, w3) + 8) >> 4);
				dst[0].rgb[1] = (int16_t)((cubic_tap(d1, c1, b1, a1, w0, w1, w2, w3) + 8) >> 4);
				dst[1].rgb[1] = (int16_t)((cubic_tap(b1, c1, d1, e1, w0, w1, w2, w3) + 8) >> 4);
				dst[0].rgb[2] = (int16_t)((cubic_tap(d2, c2, b2, a2, w0, w1, w2, w3) + 8) >> 4);
				dst[1].rgb[2] = (int16_t)((cubic_tap(b2, c2, d2, e2, w0, w1, w2, w3) + 8) >> 4);
				dst[0].rgb[3] = 0;
				dst[1].rgb[3] = 0;
			}
			a = b;
			b = c;
			c = d;
			d = e;
		}
	}

	int strength = state->strength;
	int sharp_mul = strength * sharp_scale;
	int soft_w = soft_weight(state->softness);
	bool anti_ring = state->anti_ring;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	bool need_post = anti_ring || strength > 0 || soft_w > 0;
	bool fast_ar_only = anti_ring && sharp_mul == 0 && soft_w == 0 && no_tone;
	int y_end = area.y + area.h;
	for (int y = area.y; y < y_end; y++) {
		const SeparablePixel *a = horizontal + (size_t)SDL_max(0, y - 2) * stride;
		const SeparablePixel *b = horizontal + (size_t)SDL_max(0, y - 1) * stride;
		const SeparablePixel *c = horizontal + (size_t)y * stride;
		const SeparablePixel *d = horizontal + (size_t)SDL_min(height - 1, y + 1) * stride;
		const SeparablePixel *e = horizontal + (size_t)SDL_min(height - 1, y + 2) * stride;
		const Uint32 *s_cur = screen_row(screen, y);
		const Uint32 *s_prev = screen_row(screen, SDL_max(0, y - 1));
		const Uint32 *s_next = screen_row(screen, SDL_min(height - 1, y + 1));
		Uint8 *row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)row, *bottom = (Uint32 *)(row + pitch);
		if (!need_post) {
			for (int x = area.x * 2; x < x_end * 2; x++) {
				int u0 = (cubic_tap(d[x].rgb[0], c[x].rgb[0], b[x].rgb[0], a[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16;
				int u1 = (cubic_tap(d[x].rgb[1], c[x].rgb[1], b[x].rgb[1], a[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16;
				int u2 = (cubic_tap(d[x].rgb[2], c[x].rgb[2], b[x].rgb[2], a[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16;
				int d0 = (cubic_tap(b[x].rgb[0], c[x].rgb[0], d[x].rgb[0], e[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16;
				int d1 = (cubic_tap(b[x].rgb[1], c[x].rgb[1], d[x].rgb[1], e[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16;
				int d2 = (cubic_tap(b[x].rgb[2], c[x].rgb[2], d[x].rgb[2], e[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16;
				*top++ = finish_pixel(state, no_tone, u2, u1, u0);
				*bottom++ = finish_pixel(state, no_tone, d2, d1, d0);
			}
		} else if (fast_ar_only) {
			for (int sx = area.x; sx < x_end; sx++) {
				int lx = sx > 0 ? sx - 1 : 0;
				int rx = sx + 1 < width ? sx + 1 : width - 1;
				Uint32 sc0 = s_cur[sx], spu = s_prev[sx], spd = s_next[sx];
				Uint32 sc_nb[2] = {s_cur[lx], s_cur[rx]};
				Uint32 spu_nb[2] = {s_prev[lx], s_prev[rx]};
				Uint32 spd_nb[2] = {s_next[lx], s_next[rx]};
				int x0 = sx * 2;
				for (int s = 0; s < 2; s++) {
					int x = x0 + s;
					Uint32 scx = sc_nb[s], spux = spu_nb[s], spdx = spd_nb[s];
					int c0_0 = channel(sc0, 0), cx_0 = channel(scx, 0);
					int pu_0 = channel(spu, 0), pux_0 = channel(spux, 0);
					int pd_0 = channel(spd, 0), pdx_0 = channel(spdx, 0);
					int lo_c0 = SDL_min(c0_0, cx_0), hi_c0 = SDL_max(c0_0, cx_0);
					int u0 = SDL_clamp((cubic_tap(d[x].rgb[0], c[x].rgb[0], b[x].rgb[0], a[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16,
						SDL_min(lo_c0, SDL_min(pu_0, pux_0)), SDL_max(hi_c0, SDL_max(pu_0, pux_0)));
					int d0 = SDL_clamp((cubic_tap(b[x].rgb[0], c[x].rgb[0], d[x].rgb[0], e[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16,
						SDL_min(lo_c0, SDL_min(pd_0, pdx_0)), SDL_max(hi_c0, SDL_max(pd_0, pdx_0)));

					int c0_1 = channel(sc0, 8), cx_1 = channel(scx, 8);
					int pu_1 = channel(spu, 8), pux_1 = channel(spux, 8);
					int pd_1 = channel(spd, 8), pdx_1 = channel(spdx, 8);
					int lo_c1 = SDL_min(c0_1, cx_1), hi_c1 = SDL_max(c0_1, cx_1);
					int u1 = SDL_clamp((cubic_tap(d[x].rgb[1], c[x].rgb[1], b[x].rgb[1], a[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16,
						SDL_min(lo_c1, SDL_min(pu_1, pux_1)), SDL_max(hi_c1, SDL_max(pu_1, pux_1)));
					int d1 = SDL_clamp((cubic_tap(b[x].rgb[1], c[x].rgb[1], d[x].rgb[1], e[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16,
						SDL_min(lo_c1, SDL_min(pd_1, pdx_1)), SDL_max(hi_c1, SDL_max(pd_1, pdx_1)));

					int c0_2 = channel(sc0, 16), cx_2 = channel(scx, 16);
					int pu_2 = channel(spu, 16), pux_2 = channel(spux, 16);
					int pd_2 = channel(spd, 16), pdx_2 = channel(spdx, 16);
					int lo_c2 = SDL_min(c0_2, cx_2), hi_c2 = SDL_max(c0_2, cx_2);
					int u2 = SDL_clamp((cubic_tap(d[x].rgb[2], c[x].rgb[2], b[x].rgb[2], a[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16,
						SDL_min(lo_c2, SDL_min(pu_2, pux_2)), SDL_max(hi_c2, SDL_max(pu_2, pux_2)));
					int d2 = SDL_clamp((cubic_tap(b[x].rgb[2], c[x].rgb[2], d[x].rgb[2], e[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16,
						SDL_min(lo_c2, SDL_min(pd_2, pdx_2)), SDL_max(hi_c2, SDL_max(pd_2, pdx_2)));

					*top++ = 0xff000000u | ((Uint32)u2 << 16) | ((Uint32)u1 << 8) | (Uint32)u0;
					*bottom++ = 0xff000000u | ((Uint32)d2 << 16) | ((Uint32)d1 << 8) | (Uint32)d0;
				}
			}
		} else {
			for (int x = area.x * 2; x < x_end * 2; x++) {
				int sx = x >> 1;
				int nx = (x & 1) ? (sx + 1 < width ? sx + 1 : width - 1) : (sx > 0 ? sx - 1 : 0);
				Uint32 sc0 = s_cur[sx], scx = s_cur[nx];
				Uint32 spu = s_prev[sx], spux = s_prev[nx];
				Uint32 spd = s_next[sx], spdx = s_next[nx];
				int up_ch[3], down_ch[3];
				for (int i = 0; i < 3; i++) {
					int shift = i * 8;
					int up = (cubic_tap(d[x].rgb[i], c[x].rgb[i], b[x].rgb[i], a[x].rgb[i], w0, w1, w2, w3) + 32768) >> 16;
					int down = (cubic_tap(b[x].rgb[i], c[x].rgb[i], d[x].rgb[i], e[x].rgb[i], w0, w1, w2, w3) + 32768) >> 16;
					int c0 = channel(sc0, shift);
					int cx = channel(scx, shift);
					int pu = channel(spu, shift);
					int pux = channel(spux, shift);
					int pd = channel(spd, shift);
					int pdx = channel(spdx, shift);
					if (sharp_mul > 0) {
						int avg_u = (c0 + cx + pu + pux + 2) >> 2;
						int avg_d = (c0 + cx + pd + pdx + 2) >> 2;
						up += div10000_trunc(sharp_mul * (up - avg_u));
						down += div10000_trunc(sharp_mul * (down - avg_d));
					}
					if (anti_ring) {
						int lo_c = SDL_min(c0, cx);
						int hi_c = SDL_max(c0, cx);
						int lo_u = SDL_min(lo_c, SDL_min(pu, pux));
						int hi_u = SDL_max(hi_c, SDL_max(pu, pux));
						int lo_d = SDL_min(lo_c, SDL_min(pd, pdx));
						int hi_d = SDL_max(hi_c, SDL_max(pd, pdx));
						up = SDL_clamp(up, lo_u, hi_u);
						down = SDL_clamp(down, lo_d, hi_d);
					}
					if (soft_w > 0) {
						int bi_u = (interpolate(c0, cx, pu, pux) + 8) >> 4;
						int bi_d = (interpolate(c0, cx, pd, pdx) + 8) >> 4;
						up = blend_soft_w(up, bi_u, soft_w);
						down = blend_soft_w(down, bi_d, soft_w);
					}
					up_ch[i] = up;
					down_ch[i] = down;
				}
				*top++ = finish_pixel(state, no_tone, up_ch[2], up_ch[1], up_ch[0]);
				*bottom++ = finish_pixel(state, no_tone, down_ch[2], down_ch[1], down_ch[0]);
			}
		}
	}
}

// Normalized Lanczos-2 (-86, 889, 239, -18) and Catmull-Rom (-72, 888, 232, -24) weights scaled by 1024.
static void separable_cubic_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch, bool use_catmull)
{
	if (use_catmull)
		separable_cubic_2x_kernel(state, screen, area, pixels, pitch, -72, 888, 232, -24, 40);
	else
		separable_cubic_2x_kernel(state, screen, area, pixels, pitch, -86, 889, 239, -18, 45);
}

static inline int luma(Uint32 color)
{
	return (306 * channel(color, 16) + 601 * channel(color, 8) + 117 * channel(color, 0) + 512) >> 10;
}

static inline Uint32 fsr_subpixel(const SdlUpscaler *state, bool no_tone,
		Uint32 c0, Uint32 cx, Uint32 cy, Uint32 cd,
		int l0, int lx, int ly, int ld,
		int strength, int thr, int soft_w, bool anti_ring,
		const int boost_gate_q14[25])
{
	if ((((c0 ^ cx) | (c0 ^ cy) | (c0 ^ cd)) & 0x00ffffffu) == 0)
		return finish_pixel(state, no_tone, channel(c0, 16), channel(c0, 8), channel(c0, 0));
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
		int val = (w0 * v0 + wx * vx + wy * vy + wd * vd + 8) >> 4;
		int mn = SDL_min(SDL_min(v0, vx), SDL_min(vy, vd));
		int mx = SDL_max(SDL_max(v0, vx), SDL_max(vy, vd));
		int span = mx - mn;
		if (strength > 0 && span > thr) {
			int num_s = SDL_min(mn, 255 - mx);
			if (num_s > 0) {
				int avg = (v0 + vx + vy + vd + 2) >> 2;
				int d = (thr == 0 || span - thr >= 24) ? 24 : (span - thr);
				int amp_q14 = cas_sqrt_lut[mx][num_s];
				int scale_q14 = (int)(((uint32_t)amp_q14 * (uint32_t)boost_gate_q14[d] + 8192u) >> 14);
				int delta = (val - avg) * scale_q14;
				int inc = delta >= 0
					? (int)(((uint32_t)delta + 8192u) >> 14)
					: -(int)(((uint32_t)(-delta) + 8191u) >> 14);
				val += inc;
				if (anti_ring)
					val = SDL_clamp(val, mn, mx);
			}
		}
		if (soft_w > 0) {
			int bi = (interpolate(v0, vx, vy, vd) + 8) >> 4;
			val = blend_soft_w(val, bi, soft_w);
		}
		rgb[i] = val;
	}
	return finish_pixel(state, no_tone, rgb[2], rgb[1], rgb[0]);
}

// 2x Edge-Directed Spatial Upsampling + RCAS sharpening (FSR 1.0 inspired).
static void fsr_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	if (area.w <= 0 || area.h <= 0)
		return;
	cas_lut_init();
	int w = state->width, h = state->height;
	int strength = state->strength;
	int thr = (state->edge_threshold * 64) / 100;
	int soft_w = soft_weight(state->softness);
	bool anti_ring = state->anti_ring;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	int boost_gate_q14[25];
	double boost_base = (double)strength / 100.0 * 0.55;
	if (boost_base < 0.0)
		boost_base = 0.0;
	if (boost_base > 1.2)
		boost_base = 1.2;
	for (int d = 0; d <= 24; d++)
		boost_gate_q14[d] = (int)(boost_base * ((double)d / 24.0) * 16384.0 + 0.5);

	int x_start = area.x;
	int x_end = area.x + area.w;
	int y_end = area.y + area.h;
	int lx0 = x_start > 0 ? x_start - 1 : 0;
	for (int y = area.y; y < y_end; y++) {
		int py = y > 0 ? y - 1 : 0;
		int qy = y + 1 < h ? y + 1 : h - 1;
		const Uint32 *r_p = screen_row(screen, py);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_q = screen_row(screen, qy);
		Uint8 *dst_row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)dst_row;
		Uint32 *bot = (Uint32 *)(dst_row + pitch);

		Uint32 c_pl = r_p[lx0], c_pc = r_p[x_start];
		Uint32 c_cl = r_c[lx0], c_cc = r_c[x_start];
		Uint32 c_ql = r_q[lx0], c_qc = r_q[x_start];
		int l_pl = luma(c_pl), l_pc = luma(c_pc);
		int l_cl = luma(c_cl), l_cc = luma(c_cc);
		int l_ql = luma(c_ql), l_qc = luma(c_qc);

		for (int x = x_start; x < x_end; x++) {
			int rx = x + 1 < w ? x + 1 : w - 1;
			Uint32 c_pr = r_p[rx];
			Uint32 c_cr = r_c[rx];
			Uint32 c_qr = r_q[rx];
			Uint32 diff_mask = ((c_pl ^ c_cc) | (c_pc ^ c_cc) | (c_pr ^ c_cc) |
				(c_cl ^ c_cc) | (c_cr ^ c_cc) |
				(c_ql ^ c_cc) | (c_qc ^ c_cc) | (c_qr ^ c_cc)) & 0x00ffffffu;
			int l_pr, l_cr, l_qr;
			if (diff_mask == 0) {
				Uint32 toned = finish_pixel(state, no_tone, channel(c_cc, 16), channel(c_cc, 8), channel(c_cc, 0));
				top[0] = toned;
				top[1] = toned;
				bot[0] = toned;
				bot[1] = toned;
				l_pr = l_cc;
				l_cr = l_cc;
				l_qr = l_cc;
			} else {
				l_pr = luma(c_pr);
				l_cr = luma(c_cr);
				l_qr = luma(c_qr);
				top[0] = fsr_subpixel(state, no_tone, c_cc, c_cl, c_pc, c_pl, l_cc, l_cl, l_pc, l_pl,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
				top[1] = fsr_subpixel(state, no_tone, c_cc, c_cr, c_pc, c_pr, l_cc, l_cr, l_pc, l_pr,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
				bot[0] = fsr_subpixel(state, no_tone, c_cc, c_cl, c_qc, c_ql, l_cc, l_cl, l_qc, l_ql,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
				bot[1] = fsr_subpixel(state, no_tone, c_cc, c_cr, c_qc, c_qr, l_cc, l_cr, l_qc, l_qr,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
			}
			top += 2;
			bot += 2;
			c_pl = c_pc; c_pc = c_pr; l_pl = l_pc; l_pc = l_pr;
			c_cl = c_cc; c_cc = c_cr; l_cl = l_cc; l_cc = l_cr;
			c_ql = c_qc; c_qc = c_qr; l_ql = l_qc; l_qc = l_qr;
		}
	}
}

static inline Uint32 cas_subpixel(const SdlUpscaler *state, bool no_tone,
		const int c0[3], Uint32 cx, Uint32 cy, Uint32 cd,
		const int nb_min[3], const int nb_max[3], const int nb_sum[3],
		int strength, int thr, int soft_w, const int peak_gate_q14[25])
{
	int rgb[3];
	for (int i = 0; i < 3; i++) {
		int shift = i * 8;
		int base = (interpolate(c0[i], channel(cx, shift), channel(cy, shift), channel(cd, shift)) + 8) >> 4;
		int mn = SDL_min(base, nb_min[i]);
		int mx = SDL_max(base, nb_max[i]);
		int span = mx - mn;
		if (strength <= 0 || span <= thr) {
			rgb[i] = base;
			continue;
		}
		int num_s = SDL_min(mn, 255 - mx);
		if (num_s <= 0) {
			rgb[i] = base;
			continue;
		}
		int d = (thr == 0 || span - thr >= 24) ? 24 : (span - thr);
		int amp_q14 = cas_sqrt_lut[mx][num_s];
		int w_idx = (int)(((uint32_t)amp_q14 * (uint32_t)peak_gate_q14[d] + (1u << 16)) >> 17);
		int k_q14 = cas_k_lut[w_idx];
		int num = (base << 14) + (4 * base - nb_sum[i]) * k_q14 + 8192;
		int out_c = num <= 0 ? 0 : (num >= (255 << 14) ? 255 : (int)((uint32_t)num >> 14));
		rgb[i] = blend_soft_w(out_c, base, soft_w);
	}
	return finish_pixel(state, no_tone, rgb[2], rgb[1], rgb[0]);
}

// Integer 2x bilinear + 5-tap Contrast Adaptive Sharpening (CAS) with edge threshold.
static void cas_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	if (area.w <= 0 || area.h <= 0)
		return;
	cas_lut_init();
	int w = state->width, h = state->height;
	int strength = SDL_clamp(state->strength, 0, 200);
	int thr = (state->edge_threshold * 64) / 100;
	int soft_w = soft_weight(state->softness);
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	int peak_gate_q14[25];
	for (int d = 0; d <= 24; d++)
		peak_gate_q14[d] = (int)(((int64_t)strength * d * 16384 + 2400) / 4800);

	int x_start = area.x;
	int x_end = area.x + area.w;
	int y_end = area.y + area.h;
	int lx0 = x_start > 0 ? x_start - 1 : 0;
	for (int y = area.y; y < y_end; y++) {
		int py = y > 0 ? y - 1 : 0;
		int qy = y + 1 < h ? y + 1 : h - 1;
		const Uint32 *r_n = screen_row(screen, py);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_s = screen_row(screen, qy);
		Uint8 *dst_row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)dst_row;
		Uint32 *bot = (Uint32 *)(dst_row + pitch);

		Uint32 c_pl = r_n[lx0], c_pc = r_n[x_start];
		Uint32 c_cl = r_c[lx0], c_cc = r_c[x_start];
		Uint32 c_ql = r_s[lx0], c_qc = r_s[x_start];

		for (int x = x_start; x < x_end; x++) {
			int rx = x + 1 < w ? x + 1 : w - 1;
			Uint32 c_pr = r_n[rx];
			Uint32 c_cr = r_c[rx];
			Uint32 c_qr = r_s[rx];
			Uint32 diff_mask = ((c_pl ^ c_cc) | (c_pc ^ c_cc) | (c_pr ^ c_cc) |
				(c_cl ^ c_cc) | (c_cr ^ c_cc) |
				(c_ql ^ c_cc) | (c_qc ^ c_cc) | (c_qr ^ c_cc)) & 0x00ffffffu;
			if (diff_mask == 0) {
				Uint32 toned = finish_pixel(state, no_tone, channel(c_cc, 16), channel(c_cc, 8), channel(c_cc, 0));
				top[0] = toned;
				top[1] = toned;
				bot[0] = toned;
				bot[1] = toned;
			} else {
				int c0[3], nb_min[3], nb_max[3], nb_sum[3];
				for (int i = 0; i < 3; i++) {
					int shift = i * 8;
					int n = channel(c_pc, shift);
					int s = channel(c_qc, shift);
					int we = channel(c_cl, shift);
					int ea = channel(c_cr, shift);
					c0[i] = channel(c_cc, shift);
					nb_min[i] = SDL_min(SDL_min(n, s), SDL_min(we, ea));
					nb_max[i] = SDL_max(SDL_max(n, s), SDL_max(we, ea));
					nb_sum[i] = n + s + we + ea;
				}
				top[0] = cas_subpixel(state, no_tone, c0, c_cl, c_pc, c_pl, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
				top[1] = cas_subpixel(state, no_tone, c0, c_cr, c_pc, c_pr, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
				bot[0] = cas_subpixel(state, no_tone, c0, c_cl, c_qc, c_ql, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
				bot[1] = cas_subpixel(state, no_tone, c0, c_cr, c_qc, c_qr, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
			}
			top += 2;
			bot += 2;
			c_pl = c_pc; c_pc = c_pr;
			c_cl = c_cc; c_cc = c_cr;
			c_ql = c_qc; c_qc = c_qr;
		}
	}
}

static inline int yuv_color_dist(Uint32 a, Uint32 b)
{
	int ar = channel(a, 16), ag = channel(a, 8), ab = channel(a, 0);
	int br = channel(b, 16), bg = channel(b, 8), bb = channel(b, 0);
	int dr = abs(ar - br);
	int dg = abs(ag - bg);
	int db = abs(ab - bb);
	int dy = (306 * dr + 601 * dg + 117 * db) >> 10;
	int du = abs((ab - ag) - (bb - bg));
	int dv = abs((ar - ag) - (br - bg));
	return 4 * dy + (du >> 1) + (dv >> 1);
}

// 2x xBR-inspired edge-directed pixel vectorizer.
static void xbrz_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	if (area.w <= 0 || area.h <= 0)
		return;
	int w = state->width, h = state->height;
	int tol = 50 + ((100 - state->edge_threshold) * 260) / 100;
	int tol_div = SDL_max(tol, 16);
	uint32_t inv_tol = ((1u << 24) + (uint32_t)tol_div - 1u) / (uint32_t)tol_div;
	int str = SDL_clamp(state->strength, 0, 150);
	int soft35 = state->softness > 0 ? state->softness * 35 : 0;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	int x_start = area.x;
	int x_end = area.x + area.w;
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + (dy >> 1);
		int vy = (dy & 1) ? (y + 1 < h ? y + 1 : h - 1) : (y > 0 ? y - 1 : 0);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_v = screen_row(screen, vy);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int x = x_start; x < x_end; x++) {
			int lx = x > 0 ? x - 1 : 0;
			int rx = x + 1 < w ? x + 1 : w - 1;
			Uint32 mc = r_c[x];
			Uint32 v_nb = r_v[x];
			int d_cv = (((mc ^ v_nb) & 0x00ffffffu) != 0) ? yuv_color_dist(mc, v_nb) : 0;
			Uint32 h_nbs[2] = {r_c[lx], r_c[rx]};
			Uint32 diags[2] = {r_v[lx], r_v[rx]};
			for (int s = 0; s < 2; s++) {
				Uint32 h_nb = h_nbs[s];
				int blend = 0;
				if (d_cv > 0 && (((mc ^ h_nb) & 0x00ffffffu) != 0)) {
					int d_hv = yuv_color_dist(h_nb, v_nb);
					if (d_hv < tol && d_cv > d_hv) {
						int d_ch = yuv_color_dist(mc, h_nb);
						int min_c = SDL_min(d_ch, d_cv);
						if (min_c > d_hv) {
							int diff = min_c - d_hv;
							int ratio = diff >= tol_div ? 100
								: (int)(((uint32_t)(diff * 100) * inv_tol) >> 24);
							blend = div150_nonneg(ratio * str);
							if (blend > 90)
								blend = 90;
						}
					}
				}
				if (blend == 0 && soft35 == 0) {
					*out++ = no_tone ? (0xff000000u | (mc & 0x00ffffffu))
						: apply_tone_pixel(state, channel(mc, 16), channel(mc, 8), channel(mc, 0));
				} else {
					Uint32 diag = diags[s];
					int rgb[3];
					for (int i = 0; i < 3; i++) {
						int shift = i * 8;
						int c = channel(mc, shift);
						int val = c;
						if (blend > 0) {
							int edge = (channel(h_nb, shift) + channel(v_nb, shift) + 1) >> 1;
							val = c + div100_trunc((edge - c) * blend);
						}
						if (soft35 > 0) {
							int bi = (interpolate(c, channel(h_nb, shift), channel(v_nb, shift), channel(diag, shift)) + 8) >> 4;
							val += div10000_trunc((bi - val) * soft35);
						}
						rgb[i] = val;
					}
					*out++ = finish_pixel(state, no_tone, rgb[2], rgb[1], rgb[0]);
				}
			}
		}
	}
}

// 2x Sharp Bilinear: retains sharp pixel centers with tunable soft edge blending.
static void sharp_bilinear_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	if (area.w <= 0 || area.h <= 0)
		return;
	int w = state->width, h = state->height;
	// softness 0..100 maps center blend from 94% (crisp pixel) down to 56% (bilinear).
	int blend_bi = 12 + (state->softness * 88) / 100;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	int x_start = area.x;
	int x_end = area.x + area.w;
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + (dy >> 1);
		int ny = (dy & 1) ? (y + 1 < h ? y + 1 : h - 1) : (y > 0 ? y - 1 : 0);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_ny = screen_row(screen, ny);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int x = x_start; x < x_end; x++) {
			int lx = x > 0 ? x - 1 : 0;
			int rx = x + 1 < w ? x + 1 : w - 1;
			Uint32 c0 = r_c[x];
			Uint32 cy = r_ny[x];
			Uint32 cxs[2] = {r_c[lx], r_c[rx]};
			Uint32 cds[2] = {r_ny[lx], r_ny[rx]};
			for (int s = 0; s < 2; s++) {
				Uint32 cx = cxs[s];
				Uint32 cd = cds[s];
				if ((((c0 ^ cx) | (c0 ^ cy) | (c0 ^ cd)) & 0x00ffffffu) == 0) {
					*out++ = no_tone ? (0xff000000u | (c0 & 0x00ffffffu))
						: apply_tone_pixel(state, channel(c0, 16), channel(c0, 8), channel(c0, 0));
					continue;
				}
				int c_0 = channel(c0, 0), bi_0 = (interpolate(c_0, channel(cx, 0), channel(cy, 0), channel(cd, 0)) + 8) >> 4;
				int c_1 = channel(c0, 8), bi_1 = (interpolate(c_1, channel(cx, 8), channel(cy, 8), channel(cd, 8)) + 8) >> 4;
				int c_2 = channel(c0, 16), bi_2 = (interpolate(c_2, channel(cx, 16), channel(cy, 16), channel(cd, 16)) + 8) >> 4;
				int o0 = c_0 + div100_trunc((bi_0 - c_0) * blend_bi);
				int o1 = c_1 + div100_trunc((bi_1 - c_1) * blend_bi);
				int o2 = c_2 + div100_trunc((bi_2 - c_2) * blend_bi);
				*out++ = finish_pixel(state, no_tone, o2, o1, o0);
			}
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

static inline Uint32 anime4k_subpixel(const SdlUpscaler *state, bool no_tone,
		Uint32 c0, Uint32 cx, Uint32 cy, Uint32 cd,
		LumaPixel a, LumaPixel b, LumaPixel c, LumaPixel d,
		int strength, int deblur_45, int thr_16,
		int lo_g, int hi_g, uint32_t inv_range_g,
		int lo_e, int hi_e, uint32_t inv_range_e,
		int soft_w, bool anti_ring)
{
	int low = interpolate(a.low, b.low, c.low, d.low);
	int high = interpolate(a.high, b.high, c.high, d.high);
	int span = high - low;
	int detail = 0;
	if (!((thr_16 > 0 && span <= lo_g) && (deblur_45 == 0 || span <= lo_e))) {
		int value = interpolate(a.luma, b.luma, c.luma, d.luma);
		int gate = 1024;
		if (thr_16 > 0) {
			if (span <= lo_g)
				gate = 0;
			else if (span < hi_g)
				gate = (int)(((uint32_t)(span - lo_g) * inv_range_g) >> 19);
		}
		int enhanced = value;
		if (gate > 0) {
			int blur = interpolate(a.blur, b.blur, c.blur, d.blur);
			enhanced += (div100_trunc(strength * (value - blur)) * gate) >> 10;
		}
		if (deblur_45 > 0 && span > lo_e) {
			int edge_w = span >= hi_e ? 1024 : (int)(((uint32_t)(span - lo_e) * inv_range_e) >> 19);
			int mid = (low + high) >> 1;
			int target = enhanced < mid ? low : high;
			int blend_w = div10000_trunc(deblur_45 * edge_w);
			enhanced += ((target - enhanced) * blend_w) >> 10;
		}
		int final_v = anti_ring
			? SDL_clamp(enhanced, low, high)
			: SDL_clamp(enhanced, 0, 255 * 16);
		detail = final_v - value;
	}
	if (detail == 0 && ((((c0 ^ cx) | (c0 ^ cy) | (c0 ^ cd)) & 0x00ffffffu) == 0))
		return no_tone ? (0xff000000u | (c0 & 0x00ffffffu))
			: apply_tone_pixel(state, channel(c0, 16), channel(c0, 8), channel(c0, 0));

	int b16_0 = interpolate(channel(c0, 0), channel(cx, 0), channel(cy, 0), channel(cd, 0));
	int b16_1 = interpolate(channel(c0, 8), channel(cx, 8), channel(cy, 8), channel(cd, 8));
	int b16_2 = interpolate(channel(c0, 16), channel(cx, 16), channel(cy, 16), channel(cd, 16));
	int e0 = SDL_clamp((b16_0 + detail + 8) >> 4, 0, 255);
	int e1 = SDL_clamp((b16_1 + detail + 8) >> 4, 0, 255);
	int e2 = SDL_clamp((b16_2 + detail + 8) >> 4, 0, 255);
	if (soft_w > 0) {
		e0 = blend_soft_w(e0, (b16_0 + 8) >> 4, soft_w);
		e1 = blend_soft_w(e1, (b16_1 + 8) >> 4, soft_w);
		e2 = blend_soft_w(e2, (b16_2 + 8) >> 4, soft_w);
	}
	return no_tone ? (0xff000000u | ((Uint32)e2 << 16) | ((Uint32)e1 << 8) | (Uint32)e0)
		: apply_tone_pixel(state, e2, e1, e0);
}

static void anime4k_2x(const SdlUpscaler *state, SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch)
{
	if (area.w <= 0 || area.h <= 0)
		return;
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
	int deblur_45 = state->deblur * 45;
	int thr_16 = (state->edge_threshold * 816) / 100; // 0..0.20 * 4080
	int soft_w = soft_weight(state->softness);
	bool anti_ring = state->anti_ring;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;

	int lo_g = (thr_16 * 35) / 100;
	int hi_g = thr_16 + 163;
	int range_g = hi_g - lo_g;
	uint32_t inv_range_g = ((1u << 29) + (uint32_t)range_g - 1u) / (uint32_t)range_g;

	int lo_e = SDL_max(122, thr_16);
	int hi_e = SDL_max(653, thr_16 + 490);
	int range_e = hi_e - lo_e;
	uint32_t inv_range_e = ((1u << 29) + (uint32_t)range_e - 1u) / (uint32_t)range_e;

	int x_start = area.x;
	int x_end = area.x + area.w;
	for (int dy = 0; dy < area.h * 2; dy++) {
		int y = area.y + (dy >> 1);
		int ny = (dy & 1) ? (y + 1 < h ? y + 1 : h - 1) : (y > 0 ? y - 1 : 0);
		const Uint32 *row = screen_row(screen, y), *other = screen_row(screen, ny);
		const LumaPixel *top = stats + (size_t)y * w, *adjacent = stats + (size_t)ny * w;
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int x = x_start; x < x_end; x++) {
			int lx = x > 0 ? x - 1 : 0;
			int rx = x + 1 < w ? x + 1 : w - 1;
			Uint32 c0 = row[x], cy = other[x];
			LumaPixel a = top[x], c = adjacent[x];
			*out++ = anime4k_subpixel(state, no_tone, c0, row[lx], cy, other[lx],
				a, top[lx], c, adjacent[lx],
				strength, deblur_45, thr_16,
				lo_g, hi_g, inv_range_g, lo_e, hi_e, inv_range_e, soft_w, anti_ring);
			*out++ = anime4k_subpixel(state, no_tone, c0, row[rx], cy, other[rx],
				a, top[rx], c, adjacent[rx],
				strength, deblur_45, thr_16,
				lo_g, hi_g, inv_range_g, lo_e, hi_e, inv_range_e, soft_w, anti_ring);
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

bool sdl_upscaler_is_active(const SdlUpscaler *state)
{
	return state && state->mode != SDL_UPSCALE_OFF;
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
