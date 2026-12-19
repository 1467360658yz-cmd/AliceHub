// SDL 2D renderers have no portable programmable shading stage. Filter the engines'
// existing CPU pixels at 2x, then let SDL fit that texture to the viewport.
#include "sdl_upscaler.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if !defined(ALICEHUB_UPSCALER_NO_SIMD) && (SDL_BYTEORDER == SDL_LIL_ENDIAN)
#  if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(ALICEHUB_UPSCALER_FORCE_SSE2)
#    define UPSCALER_SIMD_NEON 1
#    include <arm_neon.h>
#  elif defined(__SSE2__) || defined(_M_X64) || defined(ALICEHUB_UPSCALER_FORCE_SSE2)
#    define UPSCALER_SIMD_SSE2 1
#    include <emmintrin.h>
#  endif
#endif

// ---------------------------------------------------------------------------
// SDL2 / SDL3 Compatibility Layer (video, palette, threading, atomics)
// ---------------------------------------------------------------------------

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
static inline SDL_Palette *upscaler_surface_palette(SDL_Surface *s)
{
	return SDL_GetSurfacePalette(s);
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
typedef SDL_Mutex upscaler_mutex;
typedef SDL_Condition upscaler_cond;
typedef SDL_AtomicInt upscaler_atomic_int;
static inline upscaler_mutex *upscaler_create_mutex(void)
{
	return SDL_CreateMutex();
}
static inline void upscaler_destroy_mutex(upscaler_mutex *m)
{
	SDL_DestroyMutex(m);
}
static inline void upscaler_lock_mutex(upscaler_mutex *m)
{
	SDL_LockMutex(m);
}
static inline void upscaler_unlock_mutex(upscaler_mutex *m)
{
	SDL_UnlockMutex(m);
}
static inline upscaler_cond *upscaler_create_cond(void)
{
	return SDL_CreateCondition();
}
static inline void upscaler_destroy_cond(upscaler_cond *c)
{
	SDL_DestroyCondition(c);
}
static inline void upscaler_wait_cond(upscaler_cond *c, upscaler_mutex *m)
{
	SDL_WaitCondition(c, m);
}
static inline void upscaler_signal_cond(upscaler_cond *c)
{
	SDL_SignalCondition(c);
}
static inline void upscaler_broadcast_cond(upscaler_cond *c)
{
	SDL_BroadcastCondition(c);
}
static inline int upscaler_atomic_get(upscaler_atomic_int *a)
{
	return SDL_GetAtomicInt(a);
}
static inline void upscaler_atomic_set(upscaler_atomic_int *a, int v)
{
	SDL_SetAtomicInt(a, v);
}
static inline int upscaler_atomic_add(upscaler_atomic_int *a, int v)
{
	return SDL_AddAtomicInt(a, v);
}
static inline void upscaler_lock_spinlock(SDL_SpinLock *lock)
{
	SDL_LockSpinlock(lock);
}
static inline void upscaler_unlock_spinlock(SDL_SpinLock *lock)
{
	SDL_UnlockSpinlock(lock);
}
static inline int upscaler_cpu_count(void)
{
	return SDL_GetNumLogicalCPUCores();
}
static inline SDL_Thread *upscaler_create_thread(SDL_ThreadFunction fn, const char *name, void *data)
{
	return SDL_CreateThread(fn, name, data);
}
static inline void upscaler_wait_thread(SDL_Thread *t)
{
	SDL_WaitThread(t, NULL);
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
static inline SDL_Palette *upscaler_surface_palette(SDL_Surface *s)
{
	return s->format ? s->format->palette : NULL;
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
typedef SDL_mutex upscaler_mutex;
typedef SDL_cond upscaler_cond;
typedef SDL_atomic_t upscaler_atomic_int;
static inline upscaler_mutex *upscaler_create_mutex(void)
{
	return SDL_CreateMutex();
}
static inline void upscaler_destroy_mutex(upscaler_mutex *m)
{
	SDL_DestroyMutex(m);
}
static inline void upscaler_lock_mutex(upscaler_mutex *m)
{
	SDL_LockMutex(m);
}
static inline void upscaler_unlock_mutex(upscaler_mutex *m)
{
	SDL_UnlockMutex(m);
}
static inline upscaler_cond *upscaler_create_cond(void)
{
	return SDL_CreateCond();
}
static inline void upscaler_destroy_cond(upscaler_cond *c)
{
	SDL_DestroyCond(c);
}
static inline void upscaler_wait_cond(upscaler_cond *c, upscaler_mutex *m)
{
	SDL_CondWait(c, m);
}
static inline void upscaler_signal_cond(upscaler_cond *c)
{
	SDL_CondSignal(c);
}
static inline void upscaler_broadcast_cond(upscaler_cond *c)
{
	SDL_CondBroadcast(c);
}
static inline int upscaler_atomic_get(upscaler_atomic_int *a)
{
	return SDL_AtomicGet(a);
}
static inline void upscaler_atomic_set(upscaler_atomic_int *a, int v)
{
	SDL_AtomicSet(a, v);
}
static inline int upscaler_atomic_add(upscaler_atomic_int *a, int v)
{
	return SDL_AtomicAdd(a, v);
}
static inline void upscaler_lock_spinlock(SDL_SpinLock *lock)
{
	SDL_AtomicLock(lock);
}
static inline void upscaler_unlock_spinlock(SDL_SpinLock *lock)
{
	SDL_AtomicUnlock(lock);
}
static inline int upscaler_cpu_count(void)
{
	return SDL_GetCPUCount();
}
static inline SDL_Thread *upscaler_create_thread(SDL_ThreadFunction fn, const char *name, void *data)
{
#ifdef __SWITCH__
	return SDL_CreateThreadWithStackSize(fn, name, 128 * 1024, data);
#elif defined(ALICEHUB_OHOS)
	return SDL_CreateThreadWithStackSize(fn, name, 512 * 1024, data);
#else
	return SDL_CreateThread(fn, name, data);
#endif
}
static inline void upscaler_wait_thread(SDL_Thread *t)
{
	SDL_WaitThread(t, NULL);
}
#define UPSCALER_SCALE_NEAREST SDL_ScaleModeNearest
#define UPSCALER_SCALE_LINEAR  SDL_ScaleModeLinear
#endif

// ---------------------------------------------------------------------------
// Constants, Types, LUTs, and Exact Integer Helpers
// ---------------------------------------------------------------------------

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

#define UPSCALER_MAX_WORKERS 7
#define UPSCALER_PARALLEL_MIN_PIXELS 16384
#define UPSCALER_PARALLEL_MIN_HEIGHT 32
#define UPSCALER_CHUNK_SINGLE_PASS 32
#define UPSCALER_CHUNK_SEPARABLE 64

typedef struct {
	int16_t rgb[4];
} SeparablePixel;

typedef struct {
	uint8_t *buf;
	size_t cap;
	bool oom;
} UpscalerScratch;

typedef void (*UpscalerStripeFn)(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra);

typedef struct {
	const SdlUpscaler *state;
	const SDL_Surface *screen;
	SDL_Rect area;
	Uint8 *pixels;
	int pitch;
	int extra;
	int chunk_rows;
	UpscalerStripeFn fn;
} UpscalerJob;

struct UpscalerPool;

typedef struct {
	struct UpscalerPool *pool;
	int slot;
} UpscalerWorkerArg;

typedef struct UpscalerPool {
	upscaler_mutex *mutex;
	upscaler_cond *cond_work;
	upscaler_cond *cond_done;
	SDL_Thread *threads[UPSCALER_MAX_WORKERS];
	UpscalerWorkerArg args[UPSCALER_MAX_WORKERS];
	UpscalerScratch scratch[UPSCALER_MAX_WORKERS + 1];
	int num_workers;
	int desired_workers;
	unsigned int generation;
	int active_workers;
	bool shutdown;
	UpscalerJob job;
	upscaler_atomic_int next_row;
} UpscalerPool;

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

static inline uint8_t *upscaler_scratch_reserve(UpscalerScratch *sc, size_t bytes)
{
	if (bytes > sc->cap) {
		if (bytes > SIZE_MAX - 16) {
			sc->oom = true;
			return NULL;
		}
		uint8_t *nb = (uint8_t *)SDL_malloc(bytes + 16);
		if (!nb) {
			sc->oom = true;
			return NULL;
		}
		SDL_free(sc->buf);
		sc->buf = nb;
		sc->cap = bytes;
	}
	uintptr_t addr = (uintptr_t)sc->buf;
	return (uint8_t *)((addr + 15u) & ~(uintptr_t)15u);
}

static inline void store_u32_pair(Uint32 *dst, Uint32 a, Uint32 b)
{
#if SDL_BYTEORDER == SDL_LIL_ENDIAN
	uint64_t pair = (uint64_t)a | ((uint64_t)b << 32);
	memcpy(dst, &pair, sizeof(pair));
#else
	dst[0] = a;
	dst[1] = b;
#endif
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

static int upscaler_desired_workers(void)
{
	int req = parse_env_int("ALICEHUB_UPSCALER_THREADS", 0, 0, UPSCALER_MAX_WORKERS + 1);
	int total;
	if (req > 0) {
		total = req;
	} else {
#ifdef __EMSCRIPTEN__
		total = 1;
#elif defined(__SWITCH__)
		total = 3;
#elif defined(__ANDROID__) || defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
		total = SDL_clamp(upscaler_cpu_count(), 1, 4);
#else
		total = SDL_clamp(upscaler_cpu_count(), 1, 6);
#endif
	}
	if (total < 1)
		total = 1;
	if (total > UPSCALER_MAX_WORKERS + 1)
		total = UPSCALER_MAX_WORKERS + 1;
	return total - 1;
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

static inline const Uint32 *screen_row(const SDL_Surface *screen, int y)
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

static inline int luma(Uint32 color)
{
	return (306 * channel(color, 16) + 601 * channel(color, 8) + 117 * channel(color, 0) + 512) >> 10;
}

// Integer implementation of the Anime4K DoG shader in xsystem4/shaders/anime4k.f.glsl.
static inline int gaussian(int a, int b, int c, int d, int e)
{
	return (63 * (a + e) + 251 * (b + d) + 396 * c + 512) >> 10;
}

// ---------------------------------------------------------------------------
// Persistent Work-Stealing Worker Pool (owned by SdlUpscaler)
// ---------------------------------------------------------------------------

static void upscaler_run_chunks(UpscalerPool *pool, const UpscalerJob *job, UpscalerScratch *scratch)
{
	int y_end_total = job->area.y + job->area.h;
	int chunk = job->chunk_rows;
	for (;;) {
		int y0 = upscaler_atomic_add(&pool->next_row, chunk);
		if (y0 >= y_end_total)
			break;
		int y1 = y0 + chunk;
		if (y1 > y_end_total)
			y1 = y_end_total;
		job->fn(job->state, job->screen, job->area, y0, y1,
			job->pixels, job->pitch, scratch, job->extra);
	}
}

static int SDLCALL upscaler_worker_main(void *userdata)
{
	UpscalerWorkerArg *arg = (UpscalerWorkerArg *)userdata;
	UpscalerPool *pool = arg->pool;
	int slot = arg->slot;
	unsigned int my_gen = 0;

	upscaler_lock_mutex(pool->mutex);
	for (;;) {
		while (!pool->shutdown && pool->generation == my_gen)
			upscaler_wait_cond(pool->cond_work, pool->mutex);
		if (pool->shutdown)
			break;
		my_gen = pool->generation;
		UpscalerJob job = pool->job;
		upscaler_unlock_mutex(pool->mutex);

		upscaler_run_chunks(pool, &job, &pool->scratch[slot]);

		upscaler_lock_mutex(pool->mutex);
		pool->active_workers--;
		if (pool->active_workers == 0)
			upscaler_signal_cond(pool->cond_done);
	}
	upscaler_unlock_mutex(pool->mutex);
	return 0;
}

static UpscalerPool *upscaler_pool_create(int desired_workers)
{
	if (desired_workers <= 0)
		return NULL;
	if (desired_workers > UPSCALER_MAX_WORKERS)
		desired_workers = UPSCALER_MAX_WORKERS;
	UpscalerPool *pool = (UpscalerPool *)SDL_calloc(1, sizeof(UpscalerPool));
	if (!pool)
		return NULL;
	pool->mutex = upscaler_create_mutex();
	pool->cond_work = upscaler_create_cond();
	pool->cond_done = upscaler_create_cond();
	if (!pool->mutex || !pool->cond_work || !pool->cond_done) {
		if (pool->cond_done)
			upscaler_destroy_cond(pool->cond_done);
		if (pool->cond_work)
			upscaler_destroy_cond(pool->cond_work);
		if (pool->mutex)
			upscaler_destroy_mutex(pool->mutex);
		SDL_free(pool);
		return NULL;
	}
	pool->desired_workers = desired_workers;
	int created = 0;
	for (int i = 0; i < desired_workers; i++) {
		pool->args[i].pool = pool;
		pool->args[i].slot = i + 1;
		SDL_Thread *t = upscaler_create_thread(upscaler_worker_main, "UpscalerWorker", &pool->args[i]);
		if (!t)
			break;
		pool->threads[created++] = t;
	}
	pool->num_workers = created;
	if (created == 0) {
		upscaler_destroy_cond(pool->cond_done);
		upscaler_destroy_cond(pool->cond_work);
		upscaler_destroy_mutex(pool->mutex);
		SDL_free(pool);
		return NULL;
	}
	return pool;
}

static void upscaler_pool_destroy(UpscalerPool *pool)
{
	if (!pool)
		return;
	upscaler_lock_mutex(pool->mutex);
	pool->shutdown = true;
	upscaler_broadcast_cond(pool->cond_work);
	upscaler_unlock_mutex(pool->mutex);
	for (int i = 0; i < pool->num_workers; i++) {
		if (pool->threads[i])
			upscaler_wait_thread(pool->threads[i]);
	}
	for (int i = 0; i <= pool->num_workers; i++)
		SDL_free(pool->scratch[i].buf);
	upscaler_destroy_cond(pool->cond_done);
	upscaler_destroy_cond(pool->cond_work);
	upscaler_destroy_mutex(pool->mutex);
	SDL_free(pool);
}

static bool upscaler_dispatch(SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, Uint8 *pixels, int pitch,
		UpscalerStripeFn fn, int chunk_rows, int extra)
{
	if (area.w <= 0 || area.h <= 0)
		return true;

	bool want_parallel = ((int64_t)area.w * (int64_t)area.h >= UPSCALER_PARALLEL_MIN_PIXELS) &&
		(area.h >= UPSCALER_PARALLEL_MIN_HEIGHT);
	UpscalerPool *pool = (UpscalerPool *)state->pool;
	if (want_parallel && !pool && !state->pool_failed) {
		int desired = upscaler_desired_workers();
		if (desired > 0) {
			pool = upscaler_pool_create(desired);
			state->pool = pool;
			if (!pool)
				state->pool_failed = true;
		}
	}

	if (want_parallel && pool && pool->num_workers > 0) {
		UpscalerJob job;
		job.state = state;
		job.screen = screen;
		job.area = area;
		job.pixels = pixels;
		job.pitch = pitch;
		job.extra = extra;
		job.chunk_rows = chunk_rows;
		job.fn = fn;

		upscaler_lock_mutex(pool->mutex);
		for (int i = 0; i <= pool->num_workers; i++)
			pool->scratch[i].oom = false;
		pool->job = job;
		upscaler_atomic_set(&pool->next_row, area.y);
		pool->active_workers = pool->num_workers;
		pool->generation++;
		upscaler_broadcast_cond(pool->cond_work);
		upscaler_unlock_mutex(pool->mutex);

		upscaler_run_chunks(pool, &job, &pool->scratch[0]);

		upscaler_lock_mutex(pool->mutex);
		while (pool->active_workers > 0)
			upscaler_wait_cond(pool->cond_done, pool->mutex);
		bool ok = true;
		for (int i = 0; i <= pool->num_workers; i++) {
			if (pool->scratch[i].oom) {
				ok = false;
				break;
			}
		}
		upscaler_unlock_mutex(pool->mutex);
		return ok;
	}

	// Single-threaded execution using state->scratch (zero full-frame allocs).
	UpscalerScratch st_sc;
	st_sc.buf = (uint8_t *)state->scratch;
	st_sc.cap = state->scratch_cap;
	st_sc.oom = false;
	fn(state, screen, area, area.y, area.y + area.h, pixels, pitch, &st_sc, extra);
	state->scratch = st_sc.buf;
	state->scratch_cap = st_sc.cap;
	return !st_sc.oom;
}

// ---------------------------------------------------------------------------
// Baseline SIMD Helpers (ARM64 NEON / x86_64 SSE2) — 100% Bit-Exact!
// ---------------------------------------------------------------------------

#if defined(UPSCALER_SIMD_NEON)

// Exact truncating x / 100 for int16x8_t with |x| <= 32767.
// ((abs_x * 2 * 20972) >> 16) >> 6 == (abs_x * 41944) >> 22 == abs_x / 100.
static inline int16x8_t div100_trunc_s16_neon(int16x8_t x)
{
	int16x8_t sign = vshrq_n_s16(x, 15);
	int16x8_t abs_x = vabsq_s16(x);
	int16x8_t q = vshrq_n_s16(vqdmulhq_s16(abs_x, vdupq_n_s16(20972)), 6);
	return vsubq_s16(veorq_s16(q, sign), sign);
}

// Exact truncating x / 100 for int32x4_t with |x| <= 41,000,000.
// (2 * abs_x * 21474837) >> 32 == (abs_x * 42949674) >> 32 == abs_x / 100.
static inline int32x4_t div100_trunc_s32_neon(int32x4_t x)
{
	int32x4_t sign = vshrq_n_s32(x, 31);
	int32x4_t abs_x = vabsq_s32(x);
	int32x4_t q = vqdmulhq_s32(abs_x, vdupq_n_s32(21474837));
	return vsubq_s32(veorq_s32(q, sign), sign);
}

// Exact 5-tap Gaussian (63*(a+e) + 251*(b+d) + 396*c + 512) >> 10 on 8 uint8 lanes.
// Exact identity: 64*S + T, S = (a+e) + 4*(b+d) + 6*c + 8, T = 12*c - (a+e) - 5*(b+d).
static inline uint8x8_t gauss5_u8x8_neon(uint8x8_t a, uint8x8_t b, uint8x8_t c, uint8x8_t d, uint8x8_t e)
{
	int16x8_t ae = vreinterpretq_s16_u16(vaddl_u8(a, e));
	int16x8_t bd = vreinterpretq_s16_u16(vaddl_u8(b, d));
	int16x8_t c16 = vreinterpretq_s16_u16(vmovl_u8(c));
	int16x8_t bd4 = vshlq_n_s16(bd, 2);
	int16x8_t c6 = vaddq_s16(vshlq_n_s16(c16, 1), vshlq_n_s16(c16, 2));
	int16x8_t s = vaddq_s16(vaddq_s16(ae, bd4), vaddq_s16(c6, vdupq_n_s16(8)));
	int16x8_t q = vshrq_n_s16(s, 4);
	int16x8_t r64 = vshlq_n_s16(vandq_s16(s, vdupq_n_s16(15)), 6);
	int16x8_t t = vsubq_s16(vsubq_s16(vshlq_n_s16(c6, 1), ae), vaddq_s16(bd, bd4));
	int16x8_t res = vaddq_s16(q, vshrq_n_s16(vaddq_s16(r64, t), 10));
	return vmovn_u16(vreinterpretq_u16_s16(res));
}

static inline uint8x16_t gauss5_u8x16_neon(uint8x16_t a, uint8x16_t b, uint8x16_t c, uint8x16_t d, uint8x16_t e)
{
	uint8x8_t lo = gauss5_u8x8_neon(vget_low_u8(a), vget_low_u8(b), vget_low_u8(c), vget_low_u8(d), vget_low_u8(e));
	uint8x8_t hi = gauss5_u8x8_neon(vget_high_u8(a), vget_high_u8(b), vget_high_u8(c), vget_high_u8(d), vget_high_u8(e));
	return vcombine_u8(lo, hi);
}

static inline int16x8_t interp8_u8_to_s16_neon(uint8x8_t a, uint8x8_t b, uint8x8_t c, uint8x8_t d)
{
	uint16x8_t a16 = vmovl_u8(a);
	uint16x8_t bc = vaddl_u8(b, c);
	uint16x8_t d16 = vmovl_u8(d);
	uint16x8_t s = vaddq_u16(vaddq_u16(a16, vshlq_n_u16(a16, 3)),
		vaddq_u16(vaddq_u16(bc, vshlq_n_u16(bc, 1)), d16));
	return vreinterpretq_s16_u16(s);
}

static inline int16x4_t unpack_rgb_s16x4_neon(Uint32 px)
{
	uint32x2_t v = vdup_n_u32(px & 0x00ffffffu);
	return vreinterpret_s16_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(v))));
}

#elif defined(UPSCALER_SIMD_SSE2)

// Exact truncating x / 100 for 8 signed int16 lanes with |x| <= 32767.
static inline __m128i div100_trunc_s16_sse2(__m128i x)
{
	__m128i sign = _mm_srai_epi16(x, 15);
	__m128i abs_x = _mm_sub_epi16(_mm_xor_si128(x, sign), sign);
	__m128i q = _mm_srli_epi16(_mm_mulhi_epu16(abs_x, _mm_set1_epi16((short)41944)), 6);
	return _mm_sub_epi16(_mm_xor_si128(q, sign), sign);
}

// Exact 5-tap Gaussian on 8 int16 lanes in [0..255].
static inline __m128i gauss5_s16x8_sse2(__m128i a, __m128i b, __m128i c, __m128i d, __m128i e)
{
	__m128i ae = _mm_add_epi16(a, e);
	__m128i bd = _mm_add_epi16(b, d);
	__m128i bd4 = _mm_slli_epi16(bd, 2);
	__m128i c6 = _mm_add_epi16(_mm_slli_epi16(c, 1), _mm_slli_epi16(c, 2));
	__m128i s = _mm_add_epi16(_mm_add_epi16(ae, bd4), _mm_add_epi16(c6, _mm_set1_epi16(8)));
	__m128i q = _mm_srai_epi16(s, 4);
	__m128i r64 = _mm_slli_epi16(_mm_and_si128(s, _mm_set1_epi16(15)), 6);
	__m128i t = _mm_sub_epi16(_mm_sub_epi16(_mm_slli_epi16(c6, 1), ae), _mm_add_epi16(bd, bd4));
	return _mm_add_epi16(q, _mm_srai_epi16(_mm_add_epi16(r64, t), 10));
}

static inline __m128i gauss5_u8x16_sse2(__m128i a, __m128i b, __m128i c, __m128i d, __m128i e)
{
	__m128i zero = _mm_setzero_si128();
	__m128i lo = gauss5_s16x8_sse2(
		_mm_unpacklo_epi8(a, zero), _mm_unpacklo_epi8(b, zero),
		_mm_unpacklo_epi8(c, zero), _mm_unpacklo_epi8(d, zero),
		_mm_unpacklo_epi8(e, zero));
	__m128i hi = gauss5_s16x8_sse2(
		_mm_unpackhi_epi8(a, zero), _mm_unpackhi_epi8(b, zero),
		_mm_unpackhi_epi8(c, zero), _mm_unpackhi_epi8(d, zero),
		_mm_unpackhi_epi8(e, zero));
	return _mm_packus_epi16(lo, hi);
}

static inline __m128i interp_s16x8_sse2(__m128i a, __m128i b, __m128i c, __m128i d)
{
	__m128i bc = _mm_add_epi16(b, c);
	__m128i a9 = _mm_add_epi16(a, _mm_slli_epi16(a, 3));
	__m128i bc3 = _mm_add_epi16(bc, _mm_slli_epi16(bc, 1));
	return _mm_add_epi16(_mm_add_epi16(a9, bc3), d);
}

static inline __m128i unpack_rgb_s16_sse2(Uint32 px)
{
	return _mm_unpacklo_epi8(_mm_cvtsi32_si128((int)(px & 0x00ffffffu)), _mm_setzero_si128());
}

#endif

// ---------------------------------------------------------------------------
// Separable Cubic 2x (Lanczos-2 & Catmull-Rom) — L2-Resident 5-Row Ring Buffer
// ---------------------------------------------------------------------------

static void cubic_horiz_row(const Uint32 *row, int area_x, int area_w, int width,
		SeparablePixel *out, int w0, int w1, int w2, int w3)
{
	int x_end = area_x + area_w;
	Uint32 a = row[SDL_max(0, area_x - 2)];
	Uint32 b = row[SDL_max(0, area_x - 1)];
	Uint32 c = row[area_x];
	Uint32 d = row[SDL_min(width - 1, area_x + 1)];

#if defined(UPSCALER_SIMD_NEON)
	int16x4_t a16 = unpack_rgb_s16x4_neon(a);
	int16x4_t b16 = unpack_rgb_s16x4_neon(b);
	int16x4_t c16 = unpack_rgb_s16x4_neon(c);
	int16x4_t d16 = unpack_rgb_s16x4_neon(d);
	SeparablePixel *dst = out;
	for (int x = area_x; x < x_end; x++) {
		Uint32 e = row[x + 2 < width ? x + 2 : width - 1];
		if ((((a ^ c) | (b ^ c) | (d ^ c) | (e ^ c)) & 0x00ffffffu) == 0) {
			int16x4_t flat = vshl_n_s16(c16, 6);
			vst1q_s16(&dst[0].rgb[0], vcombine_s16(flat, flat));
		} else {
			int16x4_t e16 = unpack_rgb_s16x4_neon(e);
			int32x4_t cw1 = vmull_n_s16(c16, (int16_t)w1);
			int32x4_t left = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(cw1, d16, (int16_t)w0),
				b16, (int16_t)w2), a16, (int16_t)w3);
			int32x4_t right = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(cw1, b16, (int16_t)w0),
				d16, (int16_t)w2), e16, (int16_t)w3);
			int16x4_t l16 = vrshrn_n_s32(left, 4);
			int16x4_t r16 = vrshrn_n_s32(right, 4);
			vst1q_s16(&dst[0].rgb[0], vcombine_s16(l16, r16));
			a16 = b16;
			b16 = c16;
			c16 = d16;
			d16 = e16;
		}
		a = b;
		b = c;
		c = d;
		d = e;
		dst += 2;
	}
#elif defined(UPSCALER_SIMD_SSE2)
	__m128i w01 = _mm_set_epi16(0, 0, (short)w1, (short)w0, (short)w1, (short)w0, (short)w1, (short)w0);
	__m128i w23 = _mm_set_epi16(0, 0, (short)w3, (short)w2, (short)w3, (short)w2, (short)w3, (short)w2);
	__m128i c8 = _mm_set1_epi32(8);
	__m128i a16 = unpack_rgb_s16_sse2(a);
	__m128i b16 = unpack_rgb_s16_sse2(b);
	__m128i c16 = unpack_rgb_s16_sse2(c);
	__m128i d16 = unpack_rgb_s16_sse2(d);
	SeparablePixel *dst = out;
	for (int x = area_x; x < x_end; x++) {
		Uint32 e = row[x + 2 < width ? x + 2 : width - 1];
		if ((((a ^ c) | (b ^ c) | (d ^ c) | (e ^ c)) & 0x00ffffffu) == 0) {
			__m128i flat = _mm_slli_epi16(c16, 6);
			_mm_storeu_si128((__m128i *)dst, _mm_unpacklo_epi64(flat, flat));
		} else {
			__m128i e16 = unpack_rgb_s16_sse2(e);
			__m128i dc = _mm_unpacklo_epi16(d16, c16);
			__m128i ba = _mm_unpacklo_epi16(b16, a16);
			__m128i left = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
				_mm_madd_epi16(dc, w01), _mm_madd_epi16(ba, w23)), c8), 4);
			__m128i bc = _mm_unpacklo_epi16(b16, c16);
			__m128i de = _mm_unpacklo_epi16(d16, e16);
			__m128i right = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
				_mm_madd_epi16(bc, w01), _mm_madd_epi16(de, w23)), c8), 4);
			_mm_storeu_si128((__m128i *)dst, _mm_packs_epi32(left, right));
			a16 = b16;
			b16 = c16;
			c16 = d16;
			d16 = e16;
		}
		a = b;
		b = c;
		c = d;
		d = e;
		dst += 2;
	}
#else
	SeparablePixel *dst = out;
	for (int x = area_x; x < x_end; x++) {
		Uint32 e = row[x + 2 < width ? x + 2 : width - 1];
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
		dst += 2;
	}
#endif
}

static void separable_cubic_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int use_catmull)
{
	int w0 = use_catmull ? -72 : -86;
	int w1 = use_catmull ? 888 : 889;
	int w2 = use_catmull ? 232 : 239;
	int w3 = use_catmull ? -24 : -18;
	int sharp_scale = use_catmull ? 40 : 45;

	int width = state->width;
	int height = state->height;
	int row_px = (area.w * 2 + 3) & ~3;
	size_t ring_bytes = (size_t)row_px * 5 * sizeof(SeparablePixel);
	SeparablePixel *ring_base = (SeparablePixel *)upscaler_scratch_reserve(scratch, ring_bytes);
	if (!ring_base)
		return;
	SeparablePixel *ring[5];
	for (int r = 0; r < 5; r++)
		ring[r] = ring_base + (size_t)r * row_px;

	int strength = state->strength;
	int sharp_mul = strength * sharp_scale;
	int soft_w = soft_weight(state->softness);
	bool anti_ring = state->anti_ring;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	bool need_post = anti_ring || strength > 0 || soft_w > 0;
	bool fast_ar_only = anti_ring && sharp_mul == 0 && soft_w == 0 && no_tone;

	int hy_first = SDL_max(0, y_start - 2);
	int h_max = hy_first - 1;
	int x_end = area.x + area.w;

#if defined(UPSCALER_SIMD_SSE2)
	__m128i sw01 = _mm_set_epi16(0, 0, (short)w1, (short)w0, (short)w1, (short)w0, (short)w1, (short)w0);
	__m128i sw23 = _mm_set_epi16(0, 0, (short)w3, (short)w2, (short)w3, (short)w2, (short)w3, (short)w2);
	__m128i c32768 = _mm_set1_epi32(32768);
	__m128i zero = _mm_setzero_si128();
	__m128i alpha_mask = _mm_set1_epi32((int)0xff000000u);
#endif

	for (int y = y_start; y < y_end; y++) {
		int hy_need = SDL_min(height - 1, y + 2);
		while (h_max < hy_need) {
			h_max++;
			cubic_horiz_row(screen_row(screen, h_max), area.x, area.w, width,
				ring[h_max % 5], w0, w1, w2, w3);
		}

		const SeparablePixel *a = ring[SDL_max(0, y - 2) % 5];
		const SeparablePixel *b = ring[SDL_max(0, y - 1) % 5];
		const SeparablePixel *c = ring[y % 5];
		const SeparablePixel *d = ring[SDL_min(height - 1, y + 1) % 5];
		const SeparablePixel *e = ring[SDL_min(height - 1, y + 2) % 5];
		const Uint32 *s_cur = screen_row(screen, y);
		const Uint32 *s_prev = screen_row(screen, SDL_max(0, y - 1));
		const Uint32 *s_next = screen_row(screen, SDL_min(height - 1, y + 1));
		Uint8 *row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)row;
		Uint32 *bottom = (Uint32 *)(row + pitch);

		if (!need_post && no_tone) {
#if defined(UPSCALER_SIMD_NEON)
			uint32x2_t alpha2 = vdup_n_u32(0xff000000u);
			for (int sx = area.x; sx < x_end; sx++) {
				int x0 = (sx - area.x) * 2;
				int16x8_t a8 = vld1q_s16(&a[x0].rgb[0]);
				int16x8_t b8 = vld1q_s16(&b[x0].rgb[0]);
				int16x8_t c8 = vld1q_s16(&c[x0].rgb[0]);
				int16x8_t d8 = vld1q_s16(&d[x0].rgb[0]);
				int16x8_t e8 = vld1q_s16(&e[x0].rgb[0]);
				int32x4_t cl_w1 = vmull_n_s16(vget_low_s16(c8), (int16_t)w1);
				int32x4_t ch_w1 = vmull_n_s16(vget_high_s16(c8), (int16_t)w1);
				int32x4_t up_lo = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(cl_w1, vget_low_s16(d8), (int16_t)w0),
					vget_low_s16(b8), (int16_t)w2), vget_low_s16(a8), (int16_t)w3);
				int32x4_t up_hi = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(ch_w1, vget_high_s16(d8), (int16_t)w0),
					vget_high_s16(b8), (int16_t)w2), vget_high_s16(a8), (int16_t)w3);
				int32x4_t dn_lo = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(cl_w1, vget_low_s16(b8), (int16_t)w0),
					vget_low_s16(d8), (int16_t)w2), vget_low_s16(e8), (int16_t)w3);
				int32x4_t dn_hi = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(ch_w1, vget_high_s16(b8), (int16_t)w0),
					vget_high_s16(d8), (int16_t)w2), vget_high_s16(e8), (int16_t)w3);
				int16x8_t up16 = vcombine_s16(vrshrn_n_s32(up_lo, 16), vrshrn_n_s32(up_hi, 16));
				int16x8_t dn16 = vcombine_s16(vrshrn_n_s32(dn_lo, 16), vrshrn_n_s32(dn_hi, 16));
				uint32x2_t u_px = vorr_u32(vreinterpret_u32_u8(vqmovun_s16(up16)), alpha2);
				uint32x2_t d_px = vorr_u32(vreinterpret_u32_u8(vqmovun_s16(dn16)), alpha2);
				vst1_u32(top, u_px);
				vst1_u32(bottom, d_px);
				top += 2;
				bottom += 2;
			}
#elif defined(UPSCALER_SIMD_SSE2)
			for (int sx = area.x; sx < x_end; sx++) {
				int x0 = (sx - area.x) * 2;
				__m128i a_l = _mm_loadl_epi64((const __m128i *)&a[x0]);
				__m128i b_l = _mm_loadl_epi64((const __m128i *)&b[x0]);
				__m128i c_l = _mm_loadl_epi64((const __m128i *)&c[x0]);
				__m128i d_l = _mm_loadl_epi64((const __m128i *)&d[x0]);
				__m128i e_l = _mm_loadl_epi64((const __m128i *)&e[x0]);
				__m128i a_r = _mm_loadl_epi64((const __m128i *)&a[x0 + 1]);
				__m128i b_r = _mm_loadl_epi64((const __m128i *)&b[x0 + 1]);
				__m128i c_r = _mm_loadl_epi64((const __m128i *)&c[x0 + 1]);
				__m128i d_r = _mm_loadl_epi64((const __m128i *)&d[x0 + 1]);
				__m128i e_r = _mm_loadl_epi64((const __m128i *)&e[x0 + 1]);

				__m128i up_l = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(d_l, c_l), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(b_l, a_l), sw23)), c32768), 16);
				__m128i up_r = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(d_r, c_r), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(b_r, a_r), sw23)), c32768), 16);
				__m128i dn_l = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(b_l, c_l), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(d_l, e_l), sw23)), c32768), 16);
				__m128i dn_r = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(b_r, c_r), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(d_r, e_r), sw23)), c32768), 16);

				__m128i up8 = _mm_or_si128(_mm_packus_epi16(_mm_packs_epi32(up_l, up_r), zero), alpha_mask);
				__m128i dn8 = _mm_or_si128(_mm_packus_epi16(_mm_packs_epi32(dn_l, dn_r), zero), alpha_mask);
				_mm_storel_epi64((__m128i *)top, up8);
				_mm_storel_epi64((__m128i *)bottom, dn8);
				top += 2;
				bottom += 2;
			}
#else
			for (int x = 0; x < area.w * 2; x++) {
				int u0 = (cubic_tap(d[x].rgb[0], c[x].rgb[0], b[x].rgb[0], a[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16;
				int u1 = (cubic_tap(d[x].rgb[1], c[x].rgb[1], b[x].rgb[1], a[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16;
				int u2 = (cubic_tap(d[x].rgb[2], c[x].rgb[2], b[x].rgb[2], a[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16;
				int d0 = (cubic_tap(b[x].rgb[0], c[x].rgb[0], d[x].rgb[0], e[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16;
				int d1 = (cubic_tap(b[x].rgb[1], c[x].rgb[1], d[x].rgb[1], e[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16;
				int d2 = (cubic_tap(b[x].rgb[2], c[x].rgb[2], d[x].rgb[2], e[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16;
				*top++ = pack_rgb(u2, u1, u0);
				*bottom++ = pack_rgb(d2, d1, d0);
			}
#endif
		} else if (!need_post) {
			for (int x = 0; x < area.w * 2; x++) {
				int u0 = (cubic_tap(d[x].rgb[0], c[x].rgb[0], b[x].rgb[0], a[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16;
				int u1 = (cubic_tap(d[x].rgb[1], c[x].rgb[1], b[x].rgb[1], a[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16;
				int u2 = (cubic_tap(d[x].rgb[2], c[x].rgb[2], b[x].rgb[2], a[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16;
				int d0 = (cubic_tap(b[x].rgb[0], c[x].rgb[0], d[x].rgb[0], e[x].rgb[0], w0, w1, w2, w3) + 32768) >> 16;
				int d1 = (cubic_tap(b[x].rgb[1], c[x].rgb[1], d[x].rgb[1], e[x].rgb[1], w0, w1, w2, w3) + 32768) >> 16;
				int d2 = (cubic_tap(b[x].rgb[2], c[x].rgb[2], d[x].rgb[2], e[x].rgb[2], w0, w1, w2, w3) + 32768) >> 16;
				*top++ = apply_tone_pixel(state, u2, u1, u0);
				*bottom++ = apply_tone_pixel(state, d2, d1, d0);
			}
		} else if (fast_ar_only) {
#if defined(UPSCALER_SIMD_NEON)
			uint32x2_t alpha2 = vdup_n_u32(0xff000000u);
			for (int sx = area.x; sx < x_end; sx++) {
				int lx = sx > 0 ? sx - 1 : 0;
				int rx = sx + 1 < width ? sx + 1 : width - 1;
				Uint32 sc0 = s_cur[sx], scl = s_cur[lx], scr = s_cur[rx];
				Uint32 spu = s_prev[sx], spul = s_prev[lx], spur = s_prev[rx];
				Uint32 spd = s_next[sx], spdl = s_next[lx], spdr = s_next[rx];
				if ((((sc0 ^ scl) | (sc0 ^ scr) | (sc0 ^ spu) | (sc0 ^ spul) | (sc0 ^ spur) |
				      (sc0 ^ spd) | (sc0 ^ spdl) | (sc0 ^ spdr)) & 0x00ffffffu) == 0) {
					Uint32 flat = 0xff000000u | (sc0 & 0x00ffffffu);
					store_u32_pair(top, flat, flat);
					store_u32_pair(bottom, flat, flat);
					top += 2;
					bottom += 2;
					continue;
				}
				int x0 = (sx - area.x) * 2;
				int16x8_t a8 = vld1q_s16(&a[x0].rgb[0]);
				int16x8_t b8 = vld1q_s16(&b[x0].rgb[0]);
				int16x8_t c8 = vld1q_s16(&c[x0].rgb[0]);
				int16x8_t d8 = vld1q_s16(&d[x0].rgb[0]);
				int16x8_t e8 = vld1q_s16(&e[x0].rgb[0]);
				int32x4_t cl_w1 = vmull_n_s16(vget_low_s16(c8), (int16_t)w1);
				int32x4_t ch_w1 = vmull_n_s16(vget_high_s16(c8), (int16_t)w1);
				int32x4_t up_lo = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(cl_w1, vget_low_s16(d8), (int16_t)w0),
					vget_low_s16(b8), (int16_t)w2), vget_low_s16(a8), (int16_t)w3);
				int32x4_t up_hi = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(ch_w1, vget_high_s16(d8), (int16_t)w0),
					vget_high_s16(b8), (int16_t)w2), vget_high_s16(a8), (int16_t)w3);
				int32x4_t dn_lo = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(cl_w1, vget_low_s16(b8), (int16_t)w0),
					vget_low_s16(d8), (int16_t)w2), vget_low_s16(e8), (int16_t)w3);
				int32x4_t dn_hi = vmlal_n_s16(vmlal_n_s16(vmlal_n_s16(ch_w1, vget_high_s16(b8), (int16_t)w0),
					vget_high_s16(d8), (int16_t)w2), vget_high_s16(e8), (int16_t)w3);
				int16x8_t up16 = vcombine_s16(vrshrn_n_s32(up_lo, 16), vrshrn_n_s32(up_hi, 16));
				int16x8_t dn16 = vcombine_s16(vrshrn_n_s32(dn_lo, 16), vrshrn_n_s32(dn_hi, 16));

				uint8x8_t vc0 = vreinterpret_u8_u32(vdup_n_u32(sc0));
				uint8x8_t vcx = vreinterpret_u8_u32(vset_lane_u32(scr, vdup_n_u32(scl), 1));
				uint8x8_t vpu = vreinterpret_u8_u32(vdup_n_u32(spu));
				uint8x8_t vpux = vreinterpret_u8_u32(vset_lane_u32(spur, vdup_n_u32(spul), 1));
				uint8x8_t vpd = vreinterpret_u8_u32(vdup_n_u32(spd));
				uint8x8_t vpdx = vreinterpret_u8_u32(vset_lane_u32(spdr, vdup_n_u32(spdl), 1));

				uint8x8_t lo_c = vmin_u8(vc0, vcx);
				uint8x8_t hi_c = vmax_u8(vc0, vcx);
				int16x8_t lo_u = vreinterpretq_s16_u16(vmovl_u8(vmin_u8(lo_c, vmin_u8(vpu, vpux))));
				int16x8_t hi_u = vreinterpretq_s16_u16(vmovl_u8(vmax_u8(hi_c, vmax_u8(vpu, vpux))));
				int16x8_t lo_d = vreinterpretq_s16_u16(vmovl_u8(vmin_u8(lo_c, vmin_u8(vpd, vpdx))));
				int16x8_t hi_d = vreinterpretq_s16_u16(vmovl_u8(vmax_u8(hi_c, vmax_u8(vpd, vpdx))));

				up16 = vminq_s16(vmaxq_s16(up16, lo_u), hi_u);
				dn16 = vminq_s16(vmaxq_s16(dn16, lo_d), hi_d);
				uint32x2_t u_px = vorr_u32(vreinterpret_u32_u8(vqmovun_s16(up16)), alpha2);
				uint32x2_t d_px = vorr_u32(vreinterpret_u32_u8(vqmovun_s16(dn16)), alpha2);
				vst1_u32(top, u_px);
				vst1_u32(bottom, d_px);
				top += 2;
				bottom += 2;
			}
#elif defined(UPSCALER_SIMD_SSE2)
			for (int sx = area.x; sx < x_end; sx++) {
				int lx = sx > 0 ? sx - 1 : 0;
				int rx = sx + 1 < width ? sx + 1 : width - 1;
				Uint32 sc0 = s_cur[sx], scl = s_cur[lx], scr = s_cur[rx];
				Uint32 spu = s_prev[sx], spul = s_prev[lx], spur = s_prev[rx];
				Uint32 spd = s_next[sx], spdl = s_next[lx], spdr = s_next[rx];
				if ((((sc0 ^ scl) | (sc0 ^ scr) | (sc0 ^ spu) | (sc0 ^ spul) | (sc0 ^ spur) |
				      (sc0 ^ spd) | (sc0 ^ spdl) | (sc0 ^ spdr)) & 0x00ffffffu) == 0) {
					Uint32 flat = 0xff000000u | (sc0 & 0x00ffffffu);
					store_u32_pair(top, flat, flat);
					store_u32_pair(bottom, flat, flat);
					top += 2;
					bottom += 2;
					continue;
				}
				int x0 = (sx - area.x) * 2;
				__m128i a_l = _mm_loadl_epi64((const __m128i *)&a[x0]);
				__m128i b_l = _mm_loadl_epi64((const __m128i *)&b[x0]);
				__m128i c_l = _mm_loadl_epi64((const __m128i *)&c[x0]);
				__m128i d_l = _mm_loadl_epi64((const __m128i *)&d[x0]);
				__m128i e_l = _mm_loadl_epi64((const __m128i *)&e[x0]);
				__m128i a_r = _mm_loadl_epi64((const __m128i *)&a[x0 + 1]);
				__m128i b_r = _mm_loadl_epi64((const __m128i *)&b[x0 + 1]);
				__m128i c_r = _mm_loadl_epi64((const __m128i *)&c[x0 + 1]);
				__m128i d_r = _mm_loadl_epi64((const __m128i *)&d[x0 + 1]);
				__m128i e_r = _mm_loadl_epi64((const __m128i *)&e[x0 + 1]);

				__m128i up_l = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(d_l, c_l), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(b_l, a_l), sw23)), c32768), 16);
				__m128i up_r = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(d_r, c_r), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(b_r, a_r), sw23)), c32768), 16);
				__m128i dn_l = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(b_l, c_l), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(d_l, e_l), sw23)), c32768), 16);
				__m128i dn_r = _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(
					_mm_madd_epi16(_mm_unpacklo_epi16(b_r, c_r), sw01),
					_mm_madd_epi16(_mm_unpacklo_epi16(d_r, e_r), sw23)), c32768), 16);

				__m128i up16 = _mm_packs_epi32(up_l, up_r);
				__m128i dn16 = _mm_packs_epi32(dn_l, dn_r);

				__m128i vc0 = _mm_set_epi32(0, 0, (int)sc0, (int)sc0);
				__m128i vcx = _mm_set_epi32(0, 0, (int)scr, (int)scl);
				__m128i vpu = _mm_set_epi32(0, 0, (int)spu, (int)spu);
				__m128i vpux = _mm_set_epi32(0, 0, (int)spur, (int)spul);
				__m128i vpd = _mm_set_epi32(0, 0, (int)spd, (int)spd);
				__m128i vpdx = _mm_set_epi32(0, 0, (int)spdr, (int)spdl);

				__m128i lo_c = _mm_min_epu8(vc0, vcx);
				__m128i hi_c = _mm_max_epu8(vc0, vcx);
				__m128i lo_u = _mm_unpacklo_epi8(_mm_min_epu8(lo_c, _mm_min_epu8(vpu, vpux)), zero);
				__m128i hi_u = _mm_unpacklo_epi8(_mm_max_epu8(hi_c, _mm_max_epu8(vpu, vpux)), zero);
				__m128i lo_d = _mm_unpacklo_epi8(_mm_min_epu8(lo_c, _mm_min_epu8(vpd, vpdx)), zero);
				__m128i hi_d = _mm_unpacklo_epi8(_mm_max_epu8(hi_c, _mm_max_epu8(vpd, vpdx)), zero);

				up16 = _mm_min_epi16(_mm_max_epi16(up16, lo_u), hi_u);
				dn16 = _mm_min_epi16(_mm_max_epi16(dn16, lo_d), hi_d);
				__m128i up8 = _mm_or_si128(_mm_packus_epi16(up16, zero), alpha_mask);
				__m128i dn8 = _mm_or_si128(_mm_packus_epi16(dn16, zero), alpha_mask);
				_mm_storel_epi64((__m128i *)top, up8);
				_mm_storel_epi64((__m128i *)bottom, dn8);
				top += 2;
				bottom += 2;
			}
#else
			for (int sx = area.x; sx < x_end; sx++) {
				int lx = sx > 0 ? sx - 1 : 0;
				int rx = sx + 1 < width ? sx + 1 : width - 1;
				Uint32 sc0 = s_cur[sx], scl = s_cur[lx], scr = s_cur[rx];
				Uint32 spu = s_prev[sx], spul = s_prev[lx], spur = s_prev[rx];
				Uint32 spd = s_next[sx], spdl = s_next[lx], spdr = s_next[rx];
				if ((((sc0 ^ scl) | (sc0 ^ scr) | (sc0 ^ spu) | (sc0 ^ spul) | (sc0 ^ spur) |
				      (sc0 ^ spd) | (sc0 ^ spdl) | (sc0 ^ spdr)) & 0x00ffffffu) == 0) {
					Uint32 flat = 0xff000000u | (sc0 & 0x00ffffffu);
					store_u32_pair(top, flat, flat);
					store_u32_pair(bottom, flat, flat);
					top += 2;
					bottom += 2;
					continue;
				}
				Uint32 sc_nb[2] = {scl, scr};
				Uint32 spu_nb[2] = {spul, spur};
				Uint32 spd_nb[2] = {spdl, spdr};
				int x0 = (sx - area.x) * 2;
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
#endif
		} else {
			for (int x = 0; x < area.w * 2; x++) {
				int sx = area.x + (x >> 1);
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

// ---------------------------------------------------------------------------
// Shared SIMD RGB->Luma Row Helper (100% Bit-Exact)
// ---------------------------------------------------------------------------

static void upscaler_luma_row(const Uint32 *row, int sx0, int sw, Uint8 *out)
{
	int i = 0;
#if defined(UPSCALER_SIMD_NEON)
	for (; i + 16 <= sw; i += 16) {
		uint8x16x4_t px = vld4q_u8((const uint8_t *)(row + sx0 + i));
		uint16x8_t b_lo = vmovl_u8(vget_low_u8(px.val[0]));
		uint16x8_t g_lo = vmovl_u8(vget_low_u8(px.val[1]));
		uint16x8_t r_lo = vmovl_u8(vget_low_u8(px.val[2]));
		uint16x8_t b_hi = vmovl_u8(vget_high_u8(px.val[0]));
		uint16x8_t g_hi = vmovl_u8(vget_high_u8(px.val[1]));
		uint16x8_t r_hi = vmovl_u8(vget_high_u8(px.val[2]));

		uint32x4_t y0 = vmlal_n_u16(vmlal_n_u16(vmull_n_u16(vget_low_u16(r_lo), 306),
			vget_low_u16(g_lo), 601), vget_low_u16(b_lo), 117);
		uint32x4_t y1 = vmlal_n_u16(vmlal_n_u16(vmull_n_u16(vget_high_u16(r_lo), 306),
			vget_high_u16(g_lo), 601), vget_high_u16(b_lo), 117);
		uint32x4_t y2 = vmlal_n_u16(vmlal_n_u16(vmull_n_u16(vget_low_u16(r_hi), 306),
			vget_low_u16(g_hi), 601), vget_low_u16(b_hi), 117);
		uint32x4_t y3 = vmlal_n_u16(vmlal_n_u16(vmull_n_u16(vget_high_u16(r_hi), 306),
			vget_high_u16(g_hi), 601), vget_high_u16(b_hi), 117);

		uint16x8_t l0 = vcombine_u16(vrshrn_n_u32(y0, 10), vrshrn_n_u32(y1, 10));
		uint16x8_t l1 = vcombine_u16(vrshrn_n_u32(y2, 10), vrshrn_n_u32(y3, 10));
		vst1q_u8(out + i, vcombine_u8(vmovn_u16(l0), vmovn_u16(l1)));
	}
#elif defined(UPSCALER_SIMD_SSE2)
	__m128i zero = _mm_setzero_si128();
	__m128i coef = _mm_set_epi16(0, 306, 601, 117, 0, 306, 601, 117);
	__m128i c512 = _mm_set1_epi32(512);
	for (; i + 8 <= sw; i += 8) {
		__m128i p0 = _mm_loadu_si128((const __m128i *)(row + sx0 + i));
		__m128i p1 = _mm_loadu_si128((const __m128i *)(row + sx0 + i + 4));

		__m128i m0 = _mm_madd_epi16(_mm_unpacklo_epi8(p0, zero), coef);
		__m128i m1 = _mm_madd_epi16(_mm_unpackhi_epi8(p0, zero), coef);
		__m128i e01 = _mm_shuffle_epi32(m0, _MM_SHUFFLE(3, 1, 2, 0));
		__m128i e23 = _mm_shuffle_epi32(m1, _MM_SHUFFLE(3, 1, 2, 0));
		__m128i l03 = _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(
			_mm_unpacklo_epi64(e01, e23), _mm_unpackhi_epi64(e01, e23)), c512), 10);

		__m128i m2 = _mm_madd_epi16(_mm_unpacklo_epi8(p1, zero), coef);
		__m128i m3 = _mm_madd_epi16(_mm_unpackhi_epi8(p1, zero), coef);
		__m128i e45 = _mm_shuffle_epi32(m2, _MM_SHUFFLE(3, 1, 2, 0));
		__m128i e67 = _mm_shuffle_epi32(m3, _MM_SHUFFLE(3, 1, 2, 0));
		__m128i l47 = _mm_srli_epi32(_mm_add_epi32(_mm_add_epi32(
			_mm_unpacklo_epi64(e45, e67), _mm_unpackhi_epi64(e45, e67)), c512), 10);

		__m128i l16 = _mm_packs_epi32(l03, l47);
		_mm_storel_epi64((__m128i *)(out + i), _mm_packus_epi16(l16, zero));
	}
#endif
	for (; i < sw; i++)
		out[i] = (Uint8)luma(row[sx0 + i]);
}

// ---------------------------------------------------------------------------
// FSR 2x — Q14 LUTs + Flat-Block XOR Skip + Paired 4-Channel SIMD + Luma Ring
// ---------------------------------------------------------------------------

#if defined(UPSCALER_SIMD_NEON)
static inline void fsr_pair_neon(const SdlUpscaler *state, bool no_tone,
		Uint32 c0, Uint32 cl, Uint32 cr, Uint32 cy, Uint32 dl, Uint32 dr,
		int l0, int lcl, int lcr, int lcy, int ldl, int ldr,
		int strength, int thr, int soft_w, bool anti_ring,
		const int boost_gate_q14[25], Uint32 *dst)
{
	int dir_l = abs(lcl - lcy) - abs(l0 - ldl);
	int dir_r = abs(lcr - lcy) - abs(l0 - ldr);

	uint32_t m0 = c0 & 0x00ffffffu;
	uint32_t mcl = cl & 0x00ffffffu;
	uint32_t mcr = cr & 0x00ffffffu;
	uint32_t mcy = cy & 0x00ffffffu;
	uint32_t mdl = dl & 0x00ffffffu;
	uint32_t mdr = dr & 0x00ffffffu;

	uint8x8_t vc0 = vreinterpret_u8_u32(vdup_n_u32(m0));
	uint8x8_t vcx = vreinterpret_u8_u32(vset_lane_u32(mcr, vdup_n_u32(mcl), 1));
	uint8x8_t vcy = vreinterpret_u8_u32(vdup_n_u32(mcy));
	uint8x8_t vcd = vreinterpret_u8_u32(vset_lane_u32(mdr, vdup_n_u32(mdl), 1));

	uint8x8_t mn8 = vmin_u8(vmin_u8(vc0, vcx), vmin_u8(vcy, vcd));
	uint8x8_t mx8 = vmax_u8(vmax_u8(vc0, vcx), vmax_u8(vcy, vcd));
	uint8x8_t span8 = vsub_u8(mx8, mn8);

	uint16x8_t val16;
	if (dir_l >= -10 && dir_l <= 10 && dir_r >= -10 && dir_r <= 10) {
		val16 = vrshrq_n_u16(vreinterpretq_u16_s16(interp8_u8_to_s16_neon(vc0, vcx, vcy, vcd)), 4);
	} else {
		uint16_t w0_l = 9, wx_l = 3, wy_l = 3, wd_l = 1;
		uint16_t w0_r = 9, wx_r = 3, wy_r = 3, wd_r = 1;
		if (dir_l > 10) { w0_l = 10; wd_l = 3; wx_l = 2; wy_l = 1; }
		else if (dir_l < -10) { w0_l = 7; wx_l = 4; wy_l = 4; wd_l = 1; }
		if (dir_r > 10) { w0_r = 10; wd_r = 3; wx_r = 2; wy_r = 1; }
		else if (dir_r < -10) { w0_r = 7; wx_r = 4; wy_r = 4; wd_r = 1; }
		uint16x8_t v0 = vmovl_u8(vc0);
		uint16x8_t vx = vmovl_u8(vcx);
		uint16x8_t vy = vmovl_u8(vcy);
		uint16x8_t vd = vmovl_u8(vcd);
		uint16x8_t vw0 = vcombine_u16(vdup_n_u16(w0_l), vdup_n_u16(w0_r));
		uint16x8_t vwx = vcombine_u16(vdup_n_u16(wx_l), vdup_n_u16(wx_r));
		uint16x8_t vwy = vcombine_u16(vdup_n_u16(wy_l), vdup_n_u16(wy_r));
		uint16x8_t vwd = vcombine_u16(vdup_n_u16(wd_l), vdup_n_u16(wd_r));
		uint16x8_t sum = vmlaq_u16(vmlaq_u16(vmlaq_u16(vmulq_u16(v0, vw0), vx, vwx), vy, vwy), vd, vwd);
		val16 = vrshrq_n_u16(sum, 4);
	}
	uint8x8_t val8 = vmovn_u16(val16);

	if ((strength <= 0 || (int)vmaxv_u8(span8) <= thr) && soft_w == 0) {
		if (no_tone) {
			vst1_u32(dst, vorr_u32(vreinterpret_u32_u8(val8), vdup_n_u32(0xff000000u)));
		} else {
			Uint32 p0 = vget_lane_u32(vreinterpret_u32_u8(val8), 0);
			Uint32 p1 = vget_lane_u32(vreinterpret_u32_u8(val8), 1);
			dst[0] = apply_tone_pixel(state, channel(p0, 16), channel(p0, 8), channel(p0, 0));
			dst[1] = apply_tone_pixel(state, channel(p1, 16), channel(p1, 8), channel(p1, 0));
		}
		return;
	}

	uint8x8_t nums8 = vmin_u8(mn8, vsub_u8(vdup_n_u8(255), mx8));
	if (soft_w == 0 && vmaxv_u8(nums8) == 0) {
		if (no_tone) {
			vst1_u32(dst, vorr_u32(vreinterpret_u32_u8(val8), vdup_n_u32(0xff000000u)));
		} else {
			Uint32 p0 = vget_lane_u32(vreinterpret_u32_u8(val8), 0);
			Uint32 p1 = vget_lane_u32(vreinterpret_u32_u8(val8), 1);
			dst[0] = apply_tone_pixel(state, channel(p0, 16), channel(p0, 8), channel(p0, 0));
			dst[1] = apply_tone_pixel(state, channel(p1, 16), channel(p1, 8), channel(p1, 0));
		}
		return;
	}

	uint8x8_t avg8 = vmovn_u16(vrshrq_n_u16(vaddq_u16(vaddl_u8(vc0, vcx), vaddl_u8(vcy, vcd)), 2));
	uint8x8_t bi8 = soft_w > 0
		? vmovn_u16(vrshrq_n_u16(vreinterpretq_u16_s16(interp8_u8_to_s16_neon(vc0, vcx, vcy, vcd)), 4))
		: val8;

	Uint32 val_p[2] = {vget_lane_u32(vreinterpret_u32_u8(val8), 0), vget_lane_u32(vreinterpret_u32_u8(val8), 1)};
	Uint32 avg_p[2] = {vget_lane_u32(vreinterpret_u32_u8(avg8), 0), vget_lane_u32(vreinterpret_u32_u8(avg8), 1)};
	Uint32 mn_p[2] = {vget_lane_u32(vreinterpret_u32_u8(mn8), 0), vget_lane_u32(vreinterpret_u32_u8(mn8), 1)};
	Uint32 mx_p[2] = {vget_lane_u32(vreinterpret_u32_u8(mx8), 0), vget_lane_u32(vreinterpret_u32_u8(mx8), 1)};
	Uint32 sp_p[2] = {vget_lane_u32(vreinterpret_u32_u8(span8), 0), vget_lane_u32(vreinterpret_u32_u8(span8), 1)};
	Uint32 ns_p[2] = {vget_lane_u32(vreinterpret_u32_u8(nums8), 0), vget_lane_u32(vreinterpret_u32_u8(nums8), 1)};
	Uint32 bi_p[2] = {vget_lane_u32(vreinterpret_u32_u8(bi8), 0), vget_lane_u32(vreinterpret_u32_u8(bi8), 1)};

	for (int s = 0; s < 2; s++) {
		if (soft_w == 0 && (ns_p[s] == 0 ||
		    ((int)channel(sp_p[s], 0) <= thr && (int)channel(sp_p[s], 8) <= thr && (int)channel(sp_p[s], 16) <= thr))) {
			dst[s] = no_tone ? (0xff000000u | val_p[s])
				: apply_tone_pixel(state, channel(val_p[s], 16), channel(val_p[s], 8), channel(val_p[s], 0));
			continue;
		}
		int rgb[3];
		for (int i = 0; i < 3; i++) {
			int sh = i * 8;
			int val = channel(val_p[s], sh);
			int span = channel(sp_p[s], sh);
			int num_s = channel(ns_p[s], sh);
			if (strength > 0 && span > thr && num_s > 0) {
				int mn = channel(mn_p[s], sh);
				int mx = channel(mx_p[s], sh);
				int d = (thr == 0 || span - thr >= 24) ? 24 : (span - thr);
				int amp_q14 = cas_sqrt_lut[mx][num_s];
				int scale_q14 = (int)(((uint32_t)amp_q14 * (uint32_t)boost_gate_q14[d] + 8192u) >> 14);
				int delta = (val - (int)channel(avg_p[s], sh)) * scale_q14;
				int inc = delta >= 0
					? (int)(((uint32_t)delta + 8192u) >> 14)
					: -(int)(((uint32_t)(-delta) + 8191u) >> 14);
				val += inc;
				if (anti_ring)
					val = SDL_clamp(val, mn, mx);
			}
			if (soft_w > 0)
				val = blend_soft_w(val, channel(bi_p[s], sh), soft_w);
			rgb[i] = val;
		}
		dst[s] = finish_pixel(state, no_tone, rgb[2], rgb[1], rgb[0]);
	}
}
#else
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
		w0 = 10; wd = 3; wx = 2; wy = 1;
	} else if (dir_diff < -10) {
		w0 = 7; wx = 4; wy = 4; wd = 1;
	}

#if defined(UPSCALER_SIMD_SSE2)
	__m128i zero = _mm_setzero_si128();
	__m128i p0 = _mm_cvtsi32_si128((int)(c0 & 0x00ffffffu));
	__m128i px = _mm_cvtsi32_si128((int)(cx & 0x00ffffffu));
	__m128i py = _mm_cvtsi32_si128((int)(cy & 0x00ffffffu));
	__m128i pd = _mm_cvtsi32_si128((int)(cd & 0x00ffffffu));

	__m128i mn8 = _mm_min_epu8(_mm_min_epu8(p0, px), _mm_min_epu8(py, pd));
	__m128i mx8 = _mm_max_epu8(_mm_max_epu8(p0, px), _mm_max_epu8(py, pd));
	__m128i span8 = _mm_subs_epu8(mx8, mn8);
	__m128i v0 = _mm_unpacklo_epi8(p0, zero);
	__m128i vx = _mm_unpacklo_epi8(px, zero);
	__m128i vy = _mm_unpacklo_epi8(py, zero);
	__m128i vd = _mm_unpacklo_epi8(pd, zero);

	__m128i sum = _mm_add_epi16(
		_mm_add_epi16(_mm_mullo_epi16(v0, _mm_set1_epi16((short)w0)),
		              _mm_mullo_epi16(vx, _mm_set1_epi16((short)wx))),
		_mm_add_epi16(_mm_mullo_epi16(vy, _mm_set1_epi16((short)wy)),
		              _mm_mullo_epi16(vd, _mm_set1_epi16((short)wd))));
	__m128i val_v = _mm_srli_epi16(_mm_add_epi16(sum, _mm_set1_epi16(8)), 4);

	__m128i above = _mm_subs_epu8(span8, _mm_set1_epi8((char)thr));
	if (strength <= 0 || _mm_cvtsi128_si32(above) == 0) {
		Uint32 packed = (Uint32)_mm_cvtsi128_si32(_mm_packus_epi16(val_v, zero));
		if (soft_w == 0)
			return no_tone ? (0xff000000u | packed)
				: apply_tone_pixel(state, channel(packed, 16), channel(packed, 8), channel(packed, 0));
		int r0 = blend_soft_w(channel(packed, 0), (interpolate(channel(c0, 0), channel(cx, 0), channel(cy, 0), channel(cd, 0)) + 8) >> 4, soft_w);
		int r1 = blend_soft_w(channel(packed, 8), (interpolate(channel(c0, 8), channel(cx, 8), channel(cy, 8), channel(cd, 8)) + 8) >> 4, soft_w);
		int r2 = blend_soft_w(channel(packed, 16), (interpolate(channel(c0, 16), channel(cx, 16), channel(cy, 16), channel(cd, 16)) + 8) >> 4, soft_w);
		return finish_pixel(state, no_tone, r2, r1, r0);
	}

	__m128i avg_v = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(_mm_add_epi16(v0, vx),
		_mm_add_epi16(vy, vd)), _mm_set1_epi16(2)), 2);
	Uint32 val_p = (Uint32)_mm_cvtsi128_si32(_mm_packus_epi16(val_v, zero));
	Uint32 avg_p = (Uint32)_mm_cvtsi128_si32(_mm_packus_epi16(avg_v, zero));
	Uint32 mn_p = (Uint32)_mm_cvtsi128_si32(mn8);
	Uint32 mx_p = (Uint32)_mm_cvtsi128_si32(mx8);

	int rgb[3];
	for (int i = 0; i < 3; i++) {
		int shift = i * 8;
		int val = channel(val_p, shift);
		int mn = channel(mn_p, shift);
		int mx = channel(mx_p, shift);
		int span = mx - mn;
		if (span > thr) {
			int num_s = SDL_min(mn, 255 - mx);
			if (num_s > 0) {
				int d = (thr == 0 || span - thr >= 24) ? 24 : (span - thr);
				int amp_q14 = cas_sqrt_lut[mx][num_s];
				int scale_q14 = (int)(((uint32_t)amp_q14 * (uint32_t)boost_gate_q14[d] + 8192u) >> 14);
				int delta = (val - (int)channel(avg_p, shift)) * scale_q14;
				int inc = delta >= 0
					? (int)(((uint32_t)delta + 8192u) >> 14)
					: -(int)(((uint32_t)(-delta) + 8191u) >> 14);
				val += inc;
				if (anti_ring)
					val = SDL_clamp(val, mn, mx);
			}
		}
		if (soft_w > 0) {
			int bi = (interpolate(channel(c0, shift), channel(cx, shift),
				channel(cy, shift), channel(cd, shift)) + 8) >> 4;
			val = blend_soft_w(val, bi, soft_w);
		}
		rgb[i] = val;
	}
	return finish_pixel(state, no_tone, rgb[2], rgb[1], rgb[0]);
#else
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
#endif
}
#endif

static void fsr_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra)
{
	(void)extra;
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

	SDL_Rect samples = expand_rect(area, 1, w, h);
	int sx0 = samples.x;
	int sw = samples.w;
	size_t l_stride = (size_t)((sw + 15) & ~15);
	uint8_t *l_base = upscaler_scratch_reserve(scratch, l_stride * 3);
	if (!l_base)
		return;
	Uint8 *l_ring[3] = {l_base, l_base + l_stride, l_base + l_stride * 2};
	int l_max = SDL_max(0, y_start - 1) - 1;

	int x_start = area.x;
	int x_end = area.x + area.w;
	int lx0 = x_start > 0 ? x_start - 1 : 0;
	for (int y = y_start; y < y_end; y++) {
		int py = y > 0 ? y - 1 : 0;
		int qy = y + 1 < h ? y + 1 : h - 1;
		while (l_max < qy) {
			l_max++;
			upscaler_luma_row(screen_row(screen, l_max), sx0, sw, l_ring[l_max % 3]);
		}
		const Uint32 *r_p = screen_row(screen, py);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_q = screen_row(screen, qy);
		const Uint8 *lp = l_ring[py % 3];
		const Uint8 *lc = l_ring[y % 3];
		const Uint8 *lq = l_ring[qy % 3];
		Uint8 *dst_row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)dst_row;
		Uint32 *bot = (Uint32 *)(dst_row + pitch);

		Uint32 c_pl = r_p[lx0], c_pc = r_p[x_start];
		Uint32 c_cl = r_c[lx0], c_cc = r_c[x_start];
		Uint32 c_ql = r_q[lx0], c_qc = r_q[x_start];

		for (int x = x_start; x < x_end; x++) {
			int rx = x + 1 < w ? x + 1 : w - 1;
			Uint32 c_pr = r_p[rx];
			Uint32 c_cr = r_c[rx];
			Uint32 c_qr = r_q[rx];
			Uint32 diff_mask = ((c_pl ^ c_cc) | (c_pc ^ c_cc) | (c_pr ^ c_cc) |
				(c_cl ^ c_cc) | (c_cr ^ c_cc) |
				(c_ql ^ c_cc) | (c_qc ^ c_cc) | (c_qr ^ c_cc)) & 0x00ffffffu;
			if (diff_mask == 0) {
				Uint32 toned = finish_pixel(state, no_tone, channel(c_cc, 16), channel(c_cc, 8), channel(c_cc, 0));
				store_u32_pair(top, toned, toned);
				store_u32_pair(bot, toned, toned);
			} else {
				int ix = x - sx0;
				int il = (x > 0 ? x - 1 : 0) - sx0;
				int ir = rx - sx0;
				int l_pl = lp[il], l_pc = lp[ix], l_pr = lp[ir];
				int l_cl = lc[il], l_cc = lc[ix], l_cr = lc[ir];
				int l_ql = lq[il], l_qc = lq[ix], l_qr = lq[ir];
#if defined(UPSCALER_SIMD_NEON)
				fsr_pair_neon(state, no_tone, c_cc, c_cl, c_cr, c_pc, c_pl, c_pr,
					l_cc, l_cl, l_cr, l_pc, l_pl, l_pr,
					strength, thr, soft_w, anti_ring, boost_gate_q14, top);
				fsr_pair_neon(state, no_tone, c_cc, c_cl, c_cr, c_qc, c_ql, c_qr,
					l_cc, l_cl, l_cr, l_qc, l_ql, l_qr,
					strength, thr, soft_w, anti_ring, boost_gate_q14, bot);
#else
				top[0] = fsr_subpixel(state, no_tone, c_cc, c_cl, c_pc, c_pl, l_cc, l_cl, l_pc, l_pl,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
				top[1] = fsr_subpixel(state, no_tone, c_cc, c_cr, c_pc, c_pr, l_cc, l_cr, l_pc, l_pr,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
				bot[0] = fsr_subpixel(state, no_tone, c_cc, c_cl, c_qc, c_ql, l_cc, l_cl, l_qc, l_ql,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
				bot[1] = fsr_subpixel(state, no_tone, c_cc, c_cr, c_qc, c_qr, l_cc, l_cr, l_qc, l_qr,
					strength, thr, soft_w, anti_ring, boost_gate_q14);
#endif
			}
			top += 2;
			bot += 2;
			c_pl = c_pc; c_pc = c_pr;
			c_cl = c_cc; c_cc = c_cr;
			c_ql = c_qc; c_qc = c_qr;
		}
	}
}

// ---------------------------------------------------------------------------
// CAS 2x — Q14 LUTs + Flat-Block XOR Skip + 4-Channel SIMD
// ---------------------------------------------------------------------------

static inline Uint32 cas_subpixel_from_base(const SdlUpscaler *state, bool no_tone,
		const int base[3], const int nb_min[3], const int nb_max[3], const int nb_sum[3],
		int strength, int thr, int soft_w, const int peak_gate_q14[25])
{
	int rgb[3];
	for (int i = 0; i < 3; i++) {
		int b = base[i];
		int mn = SDL_min(b, nb_min[i]);
		int mx = SDL_max(b, nb_max[i]);
		int span = mx - mn;
		if (strength <= 0 || span <= thr) {
			rgb[i] = b;
			continue;
		}
		int num_s = SDL_min(mn, 255 - mx);
		if (num_s <= 0) {
			rgb[i] = b;
			continue;
		}
		int d = (thr == 0 || span - thr >= 24) ? 24 : (span - thr);
		int amp_q14 = cas_sqrt_lut[mx][num_s];
		int w_idx = (int)(((uint32_t)amp_q14 * (uint32_t)peak_gate_q14[d] + (1u << 16)) >> 17);
		int k_q14 = cas_k_lut[w_idx];
		int num = (b << 14) + (4 * b - nb_sum[i]) * k_q14 + 8192;
		int out_c = num <= 0 ? 0 : (num >= (255 << 14) ? 255 : (int)((uint32_t)num >> 14));
		rgb[i] = blend_soft_w(out_c, b, soft_w);
	}
	return finish_pixel(state, no_tone, rgb[2], rgb[1], rgb[0]);
}

static void cas_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra)
{
	(void)scratch;
	(void)extra;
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
	int lx0 = x_start > 0 ? x_start - 1 : 0;

	for (int y = y_start; y < y_end; y++) {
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
				store_u32_pair(top, toned, toned);
				store_u32_pair(bot, toned, toned);
			} else {
#if defined(UPSCALER_SIMD_NEON)
				uint8x8_t vn = vreinterpret_u8_u32(vdup_n_u32(c_pc & 0x00ffffffu));
				uint8x8_t vs = vreinterpret_u8_u32(vdup_n_u32(c_qc & 0x00ffffffu));
				uint8x8_t vw = vreinterpret_u8_u32(vdup_n_u32(c_cl & 0x00ffffffu));
				uint8x8_t ve = vreinterpret_u8_u32(vdup_n_u32(c_cr & 0x00ffffffu));
				uint8x8_t nb_mn8 = vmin_u8(vmin_u8(vn, vs), vmin_u8(vw, ve));
				uint8x8_t nb_mx8 = vmax_u8(vmax_u8(vn, vs), vmax_u8(vw, ve));

				// Compute top-left + top-right and bot-left + bot-right bilinear bases in 2 SIMD ops.
				uint8x8_t vc0_2 = vreinterpret_u8_u32(vdup_n_u32(c_cc & 0x00ffffffu));
				uint8x8_t vcx_2 = vreinterpret_u8_u32(vset_lane_u32(c_cr & 0x00ffffffu, vdup_n_u32(c_cl & 0x00ffffffu), 1));
				uint8x8_t vdt_2 = vreinterpret_u8_u32(vset_lane_u32(c_pr & 0x00ffffffu, vdup_n_u32(c_pl & 0x00ffffffu), 1));
				uint8x8_t vdb_2 = vreinterpret_u8_u32(vset_lane_u32(c_qr & 0x00ffffffu, vdup_n_u32(c_ql & 0x00ffffffu), 1));

				uint8x8_t bt8 = vmovn_u16(vrshrq_n_u16(vreinterpretq_u16_s16(
					interp8_u8_to_s16_neon(vc0_2, vcx_2, vn, vdt_2)), 4));
				uint8x8_t bb8 = vmovn_u16(vrshrq_n_u16(vreinterpretq_u16_s16(
					interp8_u8_to_s16_neon(vc0_2, vcx_2, vs, vdb_2)), 4));

				uint8x8_t t_mn = vmin_u8(bt8, nb_mn8);
				uint8x8_t t_mx = vmax_u8(bt8, nb_mx8);
				uint8x8_t b_mn = vmin_u8(bb8, nb_mn8);
				uint8x8_t b_mx = vmax_u8(bb8, nb_mx8);
				int t_max_span = (int)vmaxv_u8(vsub_u8(t_mx, t_mn));
				int b_max_span = (int)vmaxv_u8(vsub_u8(b_mx, b_mn));
				uint32x2_t alpha2 = vdup_n_u32(0xff000000u);

				if (strength <= 0 || (t_max_span <= thr && b_max_span <= thr)) {
					if (no_tone) {
						vst1_u32(top, vorr_u32(vreinterpret_u32_u8(bt8), alpha2));
						vst1_u32(bot, vorr_u32(vreinterpret_u32_u8(bb8), alpha2));
					} else {
						Uint32 tl = vget_lane_u32(vreinterpret_u32_u8(bt8), 0);
						Uint32 tr = vget_lane_u32(vreinterpret_u32_u8(bt8), 1);
						Uint32 bl = vget_lane_u32(vreinterpret_u32_u8(bb8), 0);
						Uint32 br = vget_lane_u32(vreinterpret_u32_u8(bb8), 1);
						top[0] = apply_tone_pixel(state, channel(tl, 16), channel(tl, 8), channel(tl, 0));
						top[1] = apply_tone_pixel(state, channel(tr, 16), channel(tr, 8), channel(tr, 0));
						bot[0] = apply_tone_pixel(state, channel(bl, 16), channel(bl, 8), channel(bl, 0));
						bot[1] = apply_tone_pixel(state, channel(br, 16), channel(br, 8), channel(br, 0));
					}
				} else {
					uint16x4_t nb_sum_v = vadd_u16(vget_low_u16(vaddl_u8(vn, vs)),
						vget_low_u16(vaddl_u8(vw, ve)));
					int nb_min[3] = {(int)vget_lane_u8(nb_mn8, 0), (int)vget_lane_u8(nb_mn8, 1), (int)vget_lane_u8(nb_mn8, 2)};
					int nb_max[3] = {(int)vget_lane_u8(nb_mx8, 0), (int)vget_lane_u8(nb_mx8, 1), (int)vget_lane_u8(nb_mx8, 2)};
					int nb_sum[3] = {(int)vget_lane_u16(nb_sum_v, 0), (int)vget_lane_u16(nb_sum_v, 1), (int)vget_lane_u16(nb_sum_v, 2)};

					if (t_max_span <= thr && no_tone) {
						vst1_u32(top, vorr_u32(vreinterpret_u32_u8(bt8), alpha2));
					} else {
						int b_tl[3] = {(int)vget_lane_u8(bt8, 0), (int)vget_lane_u8(bt8, 1), (int)vget_lane_u8(bt8, 2)};
						int b_tr[3] = {(int)vget_lane_u8(bt8, 4), (int)vget_lane_u8(bt8, 5), (int)vget_lane_u8(bt8, 6)};
						top[0] = cas_subpixel_from_base(state, no_tone, b_tl, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
						top[1] = cas_subpixel_from_base(state, no_tone, b_tr, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
					}
					if (b_max_span <= thr && no_tone) {
						vst1_u32(bot, vorr_u32(vreinterpret_u32_u8(bb8), alpha2));
					} else {
						int b_bl[3] = {(int)vget_lane_u8(bb8, 0), (int)vget_lane_u8(bb8, 1), (int)vget_lane_u8(bb8, 2)};
						int b_br[3] = {(int)vget_lane_u8(bb8, 4), (int)vget_lane_u8(bb8, 5), (int)vget_lane_u8(bb8, 6)};
						bot[0] = cas_subpixel_from_base(state, no_tone, b_bl, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
						bot[1] = cas_subpixel_from_base(state, no_tone, b_br, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
					}
				}
#elif defined(UPSCALER_SIMD_SSE2)
				__m128i zero = _mm_setzero_si128();
				__m128i vn = _mm_set_epi32(0, 0, (int)(c_pc & 0x00ffffffu), (int)(c_pc & 0x00ffffffu));
				__m128i vs = _mm_set_epi32(0, 0, (int)(c_qc & 0x00ffffffu), (int)(c_qc & 0x00ffffffu));
				__m128i vw = _mm_set_epi32(0, 0, (int)(c_cl & 0x00ffffffu), (int)(c_cl & 0x00ffffffu));
				__m128i ve = _mm_set_epi32(0, 0, (int)(c_cr & 0x00ffffffu), (int)(c_cr & 0x00ffffffu));
				__m128i nb_mn8 = _mm_min_epu8(_mm_min_epu8(vn, vs), _mm_min_epu8(vw, ve));
				__m128i nb_mx8 = _mm_max_epu8(_mm_max_epu8(vn, vs), _mm_max_epu8(vw, ve));
				__m128i vn16 = _mm_unpacklo_epi8(vn, zero);
				__m128i vs16 = _mm_unpacklo_epi8(vs, zero);

				__m128i vc0_16 = _mm_unpacklo_epi8(_mm_set_epi32(0, 0, (int)(c_cc & 0x00ffffffu), (int)(c_cc & 0x00ffffffu)), zero);
				__m128i vcx_16 = _mm_unpacklo_epi8(_mm_set_epi32(0, 0, (int)(c_cr & 0x00ffffffu), (int)(c_cl & 0x00ffffffu)), zero);
				__m128i vdt_16 = _mm_unpacklo_epi8(_mm_set_epi32(0, 0, (int)(c_pr & 0x00ffffffu), (int)(c_pl & 0x00ffffffu)), zero);
				__m128i vdb_16 = _mm_unpacklo_epi8(_mm_set_epi32(0, 0, (int)(c_qr & 0x00ffffffu), (int)(c_ql & 0x00ffffffu)), zero);
				__m128i c8 = _mm_set1_epi16(8);

				__m128i bt = _mm_srli_epi16(_mm_add_epi16(interp_s16x8_sse2(vc0_16, vcx_16, vn16, vdt_16), c8), 4);
				__m128i bb = _mm_srli_epi16(_mm_add_epi16(interp_s16x8_sse2(vc0_16, vcx_16, vs16, vdb_16), c8), 4);
				__m128i bt8 = _mm_packus_epi16(bt, zero);
				__m128i bb8 = _mm_packus_epi16(bb, zero);

				__m128i v_thr = _mm_set1_epi8((char)thr);
				__m128i t_above = _mm_subs_epu8(_mm_subs_epu8(_mm_max_epu8(bt8, nb_mx8), _mm_min_epu8(bt8, nb_mn8)), v_thr);
				__m128i b_above = _mm_subs_epu8(_mm_subs_epu8(_mm_max_epu8(bb8, nb_mx8), _mm_min_epu8(bb8, nb_mn8)), v_thr);
				bool t_skip = (strength <= 0) || (_mm_movemask_epi8(_mm_cmpeq_epi8(t_above, zero)) == 0xffff);
				bool b_skip = (strength <= 0) || (_mm_movemask_epi8(_mm_cmpeq_epi8(b_above, zero)) == 0xffff);
				__m128i alpha_m = _mm_set1_epi32((int)0xff000000u);

				if (t_skip && b_skip && no_tone) {
					_mm_storel_epi64((__m128i *)top, _mm_or_si128(bt8, alpha_m));
					_mm_storel_epi64((__m128i *)bot, _mm_or_si128(bb8, alpha_m));
				} else {
					__m128i nb_sum_v = _mm_add_epi16(_mm_add_epi16(vn16, vs16),
						_mm_add_epi16(_mm_unpacklo_epi8(vw, zero), _mm_unpacklo_epi8(ve, zero)));
					Uint32 mn_p = (Uint32)_mm_cvtsi128_si32(nb_mn8);
					Uint32 mx_p = (Uint32)_mm_cvtsi128_si32(nb_mx8);
					int16_t sum_a[8];
					_mm_storeu_si128((__m128i *)sum_a, nb_sum_v);
					int nb_min[3] = {channel(mn_p, 0), channel(mn_p, 8), channel(mn_p, 16)};
					int nb_max[3] = {channel(mx_p, 0), channel(mx_p, 8), channel(mx_p, 16)};
					int nb_sum[3] = {sum_a[0], sum_a[1], sum_a[2]};

					if (t_skip && no_tone) {
						_mm_storel_epi64((__m128i *)top, _mm_or_si128(bt8, alpha_m));
					} else {
						Uint32 tl = (Uint32)_mm_cvtsi128_si32(bt8);
						Uint32 tr = (Uint32)_mm_cvtsi128_si32(_mm_shuffle_epi32(bt8, _MM_SHUFFLE(1, 1, 1, 1)));
						int b_tl[3] = {channel(tl, 0), channel(tl, 8), channel(tl, 16)};
						int b_tr[3] = {channel(tr, 0), channel(tr, 8), channel(tr, 16)};
						top[0] = cas_subpixel_from_base(state, no_tone, b_tl, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
						top[1] = cas_subpixel_from_base(state, no_tone, b_tr, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
					}
					if (b_skip && no_tone) {
						_mm_storel_epi64((__m128i *)bot, _mm_or_si128(bb8, alpha_m));
					} else {
						Uint32 bl = (Uint32)_mm_cvtsi128_si32(bb8);
						Uint32 br = (Uint32)_mm_cvtsi128_si32(_mm_shuffle_epi32(bb8, _MM_SHUFFLE(1, 1, 1, 1)));
						int b_bl[3] = {channel(bl, 0), channel(bl, 8), channel(bl, 16)};
						int b_br[3] = {channel(br, 0), channel(br, 8), channel(br, 16)};
						bot[0] = cas_subpixel_from_base(state, no_tone, b_bl, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
						bot[1] = cas_subpixel_from_base(state, no_tone, b_br, nb_min, nb_max, nb_sum,
							strength, thr, soft_w, peak_gate_q14);
					}
				}
#else
				int c0[3], nb_min[3], nb_max[3], nb_sum[3];
				int b_tl[3], b_tr[3], b_bl[3], b_br[3];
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
					b_tl[i] = (interpolate(c0[i], we, n, channel(c_pl, shift)) + 8) >> 4;
					b_tr[i] = (interpolate(c0[i], ea, n, channel(c_pr, shift)) + 8) >> 4;
					b_bl[i] = (interpolate(c0[i], we, s, channel(c_ql, shift)) + 8) >> 4;
					b_br[i] = (interpolate(c0[i], ea, s, channel(c_qr, shift)) + 8) >> 4;
				}
				top[0] = cas_subpixel_from_base(state, no_tone, b_tl, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
				top[1] = cas_subpixel_from_base(state, no_tone, b_tr, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
				bot[0] = cas_subpixel_from_base(state, no_tone, b_bl, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
				bot[1] = cas_subpixel_from_base(state, no_tone, b_br, nb_min, nb_max, nb_sum,
					strength, thr, soft_w, peak_gate_q14);
#endif
			}
			top += 2;
			bot += 2;
			c_pl = c_pc; c_pc = c_pr;
			c_cl = c_cc; c_cc = c_cr;
			c_ql = c_qc; c_qc = c_qr;
		}
	}
}

// ---------------------------------------------------------------------------
// xBRZ 2x — Shared d_cv, Flat-Neighbor Bypass, Exact Reciprocal Divides
// ---------------------------------------------------------------------------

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

static void xbrz_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra)
{
	(void)scratch;
	(void)extra;
	int w = state->width, h = state->height;
	int tol = 50 + ((100 - state->edge_threshold) * 260) / 100;
	int tol_div = SDL_max(tol, 16);
	uint32_t inv_tol = ((1u << 24) + (uint32_t)tol_div - 1u) / (uint32_t)tol_div;
	int str = SDL_clamp(state->strength, 0, 150);
	int soft35 = state->softness > 0 ? state->softness * 35 : 0;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	int x_start = area.x;
	int x_end = area.x + area.w;
	int dy_start = (y_start - area.y) * 2;
	int dy_end = (y_end - area.y) * 2;

	for (int dy = dy_start; dy < dy_end; dy++) {
		int y = area.y + (dy >> 1);
		int vy = (dy & 1) ? (y + 1 < h ? y + 1 : h - 1) : (y > 0 ? y - 1 : 0);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_v = screen_row(screen, vy);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		for (int x = x_start; x < x_end; x++) {
			Uint32 mc = r_c[x];
			Uint32 v_nb = r_v[x];
			int d_cv = (((mc ^ v_nb) & 0x00ffffffu) != 0) ? yuv_color_dist(mc, v_nb) : 0;
			if (d_cv == 0 && soft35 == 0) {
				Uint32 flat = no_tone ? (0xff000000u | (mc & 0x00ffffffu))
					: apply_tone_pixel(state, channel(mc, 16), channel(mc, 8), channel(mc, 0));
				store_u32_pair(out, flat, flat);
				out += 2;
				continue;
			}
			int lx = x > 0 ? x - 1 : 0;
			int rx = x + 1 < w ? x + 1 : w - 1;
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

// ---------------------------------------------------------------------------
// Sharp Bilinear 2x — Branchless 16-Bit SIMD (Exact /100) + Scalar Fallback
// ---------------------------------------------------------------------------

#if defined(UPSCALER_SIMD_NEON)
static inline uint8x8_t sharp_bi_2px_neon(uint8x8_t c0, uint8x8_t cx, uint8x8_t cy, uint8x8_t cd, int16_t blend_bi)
{
	int16x8_t s = interp8_u8_to_s16_neon(c0, cx, cy, cd);
	int16x8_t bi = vreinterpretq_s16_u16(vrshrq_n_u16(vreinterpretq_u16_s16(s), 4));
	int16x8_t c0_16 = vreinterpretq_s16_u16(vmovl_u8(c0));
	int16x8_t prod = vmulq_n_s16(vsubq_s16(bi, c0_16), blend_bi);
	int16x8_t res = vaddq_s16(c0_16, div100_trunc_s16_neon(prod));
	return vqmovun_s16(res);
}
#elif defined(UPSCALER_SIMD_SSE2)
static inline __m128i sharp_bi_2px_sse2(__m128i c0_16, __m128i cx_16, __m128i cy_16, __m128i cd_16, __m128i v_blend)
{
	__m128i s = interp_s16x8_sse2(c0_16, cx_16, cy_16, cd_16);
	__m128i bi = _mm_srli_epi16(_mm_add_epi16(s, _mm_set1_epi16(8)), 4);
	__m128i prod = _mm_mullo_epi16(_mm_sub_epi16(bi, c0_16), v_blend);
	return _mm_add_epi16(c0_16, div100_trunc_s16_sse2(prod));
}
#endif

static inline void sharp_bilinear_scalar_px(const SdlUpscaler *state, bool no_tone,
		int blend_bi, int w, int x, const Uint32 *r_c, const Uint32 *r_ny, Uint32 *out)
{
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
			out[s] = no_tone ? (0xff000000u | (c0 & 0x00ffffffu))
				: apply_tone_pixel(state, channel(c0, 16), channel(c0, 8), channel(c0, 0));
			continue;
		}
		int c_0 = channel(c0, 0), bi_0 = (interpolate(c_0, channel(cx, 0), channel(cy, 0), channel(cd, 0)) + 8) >> 4;
		int c_1 = channel(c0, 8), bi_1 = (interpolate(c_1, channel(cx, 8), channel(cy, 8), channel(cd, 8)) + 8) >> 4;
		int c_2 = channel(c0, 16), bi_2 = (interpolate(c_2, channel(cx, 16), channel(cy, 16), channel(cd, 16)) + 8) >> 4;
		int o0 = c_0 + div100_trunc((bi_0 - c_0) * blend_bi);
		int o1 = c_1 + div100_trunc((bi_1 - c_1) * blend_bi);
		int o2 = c_2 + div100_trunc((bi_2 - c_2) * blend_bi);
		out[s] = finish_pixel(state, no_tone, o2, o1, o0);
	}
}

static void sharp_bilinear_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra)
{
	(void)scratch;
	(void)extra;
	int w = state->width, h = state->height;
	int blend_bi = 12 + (state->softness * 88) / 100;
	bool no_tone = state->vibrance == 0 && state->gamma_pct == 100;
	int x_start = area.x;
	int x_end = area.x + area.w;
	int dy_start = (y_start - area.y) * 2;
	int dy_end = (y_end - area.y) * 2;

	for (int dy = dy_start; dy < dy_end; dy++) {
		int y = area.y + (dy >> 1);
		int ny = (dy & 1) ? (y + 1 < h ? y + 1 : h - 1) : (y > 0 ? y - 1 : 0);
		const Uint32 *r_c = screen_row(screen, y);
		const Uint32 *r_ny = screen_row(screen, ny);
		Uint32 *out = (Uint32 *)(pixels + (size_t)dy * pitch);
		int x = x_start;

#if defined(UPSCALER_SIMD_NEON)
		if (no_tone) {
			if (x == 0 && x < x_end) {
				sharp_bilinear_scalar_px(state, true, blend_bi, w, x, r_c, r_ny, out);
				out += 2;
				x++;
			}
			int x_vec_end = x_end == w ? w - 1 : x_end;
			uint32x4_t alpha4 = vdupq_n_u32(0xff000000u);
			for (; x + 4 <= x_vec_end; x += 4) {
				uint8x16_t c0 = vld1q_u8((const uint8_t *)(r_c + x));
				uint8x16_t cl = vld1q_u8((const uint8_t *)(r_c + x - 1));
				uint8x16_t cr = vld1q_u8((const uint8_t *)(r_c + x + 1));
				uint8x16_t cy = vld1q_u8((const uint8_t *)(r_ny + x));
				uint8x16_t cdl = vld1q_u8((const uint8_t *)(r_ny + x - 1));
				uint8x16_t cdr = vld1q_u8((const uint8_t *)(r_ny + x + 1));

				uint8x8_t l_lo = sharp_bi_2px_neon(vget_low_u8(c0), vget_low_u8(cl),
					vget_low_u8(cy), vget_low_u8(cdl), (int16_t)blend_bi);
				uint8x8_t l_hi = sharp_bi_2px_neon(vget_high_u8(c0), vget_high_u8(cl),
					vget_high_u8(cy), vget_high_u8(cdl), (int16_t)blend_bi);
				uint8x8_t r_lo = sharp_bi_2px_neon(vget_low_u8(c0), vget_low_u8(cr),
					vget_low_u8(cy), vget_low_u8(cdr), (int16_t)blend_bi);
				uint8x8_t r_hi = sharp_bi_2px_neon(vget_high_u8(c0), vget_high_u8(cr),
					vget_high_u8(cy), vget_high_u8(cdr), (int16_t)blend_bi);

				uint32x4x2_t res;
				res.val[0] = vorrq_u32(vreinterpretq_u32_u8(vcombine_u8(l_lo, l_hi)), alpha4);
				res.val[1] = vorrq_u32(vreinterpretq_u32_u8(vcombine_u8(r_lo, r_hi)), alpha4);
				vst2q_u32(out, res);
				out += 8;
			}
		}
#elif defined(UPSCALER_SIMD_SSE2)
		if (no_tone) {
			if (x == 0 && x < x_end) {
				sharp_bilinear_scalar_px(state, true, blend_bi, w, x, r_c, r_ny, out);
				out += 2;
				x++;
			}
			int x_vec_end = x_end == w ? w - 1 : x_end;
			__m128i zero = _mm_setzero_si128();
			__m128i v_blend = _mm_set1_epi16((short)blend_bi);
			__m128i alpha4 = _mm_set1_epi32((int)0xff000000u);
			for (; x + 4 <= x_vec_end; x += 4) {
				__m128i c0 = _mm_loadu_si128((const __m128i *)(r_c + x));
				__m128i cl = _mm_loadu_si128((const __m128i *)(r_c + x - 1));
				__m128i cr = _mm_loadu_si128((const __m128i *)(r_c + x + 1));
				__m128i cy = _mm_loadu_si128((const __m128i *)(r_ny + x));
				__m128i cdl = _mm_loadu_si128((const __m128i *)(r_ny + x - 1));
				__m128i cdr = _mm_loadu_si128((const __m128i *)(r_ny + x + 1));

				__m128i c0_lo = _mm_unpacklo_epi8(c0, zero), c0_hi = _mm_unpackhi_epi8(c0, zero);
				__m128i cy_lo = _mm_unpacklo_epi8(cy, zero), cy_hi = _mm_unpackhi_epi8(cy, zero);

				__m128i l_lo = sharp_bi_2px_sse2(c0_lo, _mm_unpacklo_epi8(cl, zero),
					cy_lo, _mm_unpacklo_epi8(cdl, zero), v_blend);
				__m128i l_hi = sharp_bi_2px_sse2(c0_hi, _mm_unpackhi_epi8(cl, zero),
					cy_hi, _mm_unpackhi_epi8(cdl, zero), v_blend);
				__m128i r_lo = sharp_bi_2px_sse2(c0_lo, _mm_unpacklo_epi8(cr, zero),
					cy_lo, _mm_unpacklo_epi8(cdr, zero), v_blend);
				__m128i r_hi = sharp_bi_2px_sse2(c0_hi, _mm_unpackhi_epi8(cr, zero),
					cy_hi, _mm_unpackhi_epi8(cdr, zero), v_blend);

				__m128i left4 = _mm_or_si128(_mm_packus_epi16(l_lo, l_hi), alpha4);
				__m128i right4 = _mm_or_si128(_mm_packus_epi16(r_lo, r_hi), alpha4);
				_mm_storeu_si128((__m128i *)out, _mm_unpacklo_epi32(left4, right4));
				_mm_storeu_si128((__m128i *)(out + 4), _mm_unpackhi_epi32(left4, right4));
				out += 8;
			}
		}
#endif
		for (; x < x_end; x++) {
			sharp_bilinear_scalar_px(state, no_tone, blend_bi, w, x, r_c, r_ny, out);
			out += 2;
		}
	}
}

// ---------------------------------------------------------------------------
// Nearest + Tone 2x — Fast Gamma-Only LUT + 64-Bit Pair Stores
// ---------------------------------------------------------------------------

static void nearest_tone_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra)
{
	(void)scratch;
	(void)extra;
	bool gamma_only = state->vibrance == 0 && state->gamma_pct != 100;
	int x_end = area.x + area.w;
	for (int y = y_start; y < y_end; y++) {
		const Uint32 *src_row = screen_row(screen, y);
		Uint8 *dst_row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)dst_row;
		Uint32 *bottom = (Uint32 *)(dst_row + pitch);
		if (gamma_only) {
			const Uint8 *lut = state->gamma_lut;
			for (int x = area.x; x < x_end; x++) {
				Uint32 p = src_row[x];
				Uint32 toned = 0xff000000u |
					((Uint32)lut[channel(p, 16)] << 16) |
					((Uint32)lut[channel(p, 8)] << 8) |
					(Uint32)lut[channel(p, 0)];
				store_u32_pair(top, toned, toned);
				store_u32_pair(bottom, toned, toned);
				top += 2;
				bottom += 2;
			}
		} else {
			for (int x = area.x; x < x_end; x++) {
				Uint32 p = src_row[x];
				Uint32 toned = apply_tone_pixel(state, channel(p, 16), channel(p, 8), channel(p, 0));
				store_u32_pair(top, toned, toned);
				store_u32_pair(bottom, toned, toned);
				top += 2;
				bottom += 2;
			}
		}
	}
}

// ---------------------------------------------------------------------------
// Anime4K 2x — L1-Resident SoA Rolling Ring Buffers + NEON / SSE2 SIMD
// ---------------------------------------------------------------------------

static void anime4k_horiz_row(const SDL_Surface *screen, int hy, int sx0, int sw, int width,
		Uint8 *h_luma, Uint8 *h_blur, Uint8 *h_low, Uint8 *h_high)
{
	const Uint32 *row = screen_row(screen, hy);
	h_luma[-2] = (Uint8)luma(row[sx0 >= 2 ? sx0 - 2 : 0]);
	h_luma[-1] = (Uint8)luma(row[sx0 >= 1 ? sx0 - 1 : 0]);
	upscaler_luma_row(row, sx0, sw, h_luma);
	h_luma[sw] = (Uint8)luma(row[sx0 + sw < width ? sx0 + sw : width - 1]);
	h_luma[sw + 1] = (Uint8)luma(row[sx0 + sw + 1 < width ? sx0 + sw + 1 : width - 1]);

	int i = 0;
#if defined(UPSCALER_SIMD_NEON)
	for (; i + 16 <= sw; i += 16) {
		uint8x16_t va = vld1q_u8(h_luma + i - 2);
		uint8x16_t vb = vld1q_u8(h_luma + i - 1);
		uint8x16_t vc = vld1q_u8(h_luma + i);
		uint8x16_t vd = vld1q_u8(h_luma + i + 1);
		uint8x16_t ve = vld1q_u8(h_luma + i + 2);
		vst1q_u8(h_blur + i, gauss5_u8x16_neon(va, vb, vc, vd, ve));
		vst1q_u8(h_low + i, vminq_u8(vb, vminq_u8(vc, vd)));
		vst1q_u8(h_high + i, vmaxq_u8(vb, vmaxq_u8(vc, vd)));
	}
#elif defined(UPSCALER_SIMD_SSE2)
	for (; i + 16 <= sw; i += 16) {
		__m128i va = _mm_loadu_si128((const __m128i *)(h_luma + i - 2));
		__m128i vb = _mm_loadu_si128((const __m128i *)(h_luma + i - 1));
		__m128i vc = _mm_loadu_si128((const __m128i *)(h_luma + i));
		__m128i vd = _mm_loadu_si128((const __m128i *)(h_luma + i + 1));
		__m128i ve = _mm_loadu_si128((const __m128i *)(h_luma + i + 2));
		_mm_storeu_si128((__m128i *)(h_blur + i), gauss5_u8x16_sse2(va, vb, vc, vd, ve));
		_mm_storeu_si128((__m128i *)(h_low + i), _mm_min_epu8(vb, _mm_min_epu8(vc, vd)));
		_mm_storeu_si128((__m128i *)(h_high + i), _mm_max_epu8(vb, _mm_max_epu8(vc, vd)));
	}
#endif
	for (; i < sw; i++) {
		int a = h_luma[i - 2], b = h_luma[i - 1], c = h_luma[i], d = h_luma[i + 1], e = h_luma[i + 2];
		h_blur[i] = (Uint8)gaussian(a, b, c, d, e);
		h_low[i] = (Uint8)SDL_min(b, SDL_min(c, d));
		h_high[i] = (Uint8)SDL_max(b, SDL_max(c, d));
	}
}

static void anime4k_vert_row(int sw,
		const Uint8 *b0, const Uint8 *b1, const Uint8 *b2, const Uint8 *b3, const Uint8 *b4,
		const Uint8 *l1, const Uint8 *l2, const Uint8 *l3,
		const Uint8 *hi1, const Uint8 *hi2, const Uint8 *hi3,
		Uint8 *s_blur, Uint8 *s_low, Uint8 *s_high)
{
	int i = 0;
#if defined(UPSCALER_SIMD_NEON)
	for (; i + 16 <= sw; i += 16) {
		vst1q_u8(s_blur + i, gauss5_u8x16_neon(
			vld1q_u8(b0 + i), vld1q_u8(b1 + i), vld1q_u8(b2 + i), vld1q_u8(b3 + i), vld1q_u8(b4 + i)));
		vst1q_u8(s_low + i, vminq_u8(vld1q_u8(l1 + i), vminq_u8(vld1q_u8(l2 + i), vld1q_u8(l3 + i))));
		vst1q_u8(s_high + i, vmaxq_u8(vld1q_u8(hi1 + i), vmaxq_u8(vld1q_u8(hi2 + i), vld1q_u8(hi3 + i))));
	}
#elif defined(UPSCALER_SIMD_SSE2)
	for (; i + 16 <= sw; i += 16) {
		_mm_storeu_si128((__m128i *)(s_blur + i), gauss5_u8x16_sse2(
			_mm_loadu_si128((const __m128i *)(b0 + i)),
			_mm_loadu_si128((const __m128i *)(b1 + i)),
			_mm_loadu_si128((const __m128i *)(b2 + i)),
			_mm_loadu_si128((const __m128i *)(b3 + i)),
			_mm_loadu_si128((const __m128i *)(b4 + i))));
		_mm_storeu_si128((__m128i *)(s_low + i), _mm_min_epu8(
			_mm_loadu_si128((const __m128i *)(l1 + i)),
			_mm_min_epu8(_mm_loadu_si128((const __m128i *)(l2 + i)),
			             _mm_loadu_si128((const __m128i *)(l3 + i)))));
		_mm_storeu_si128((__m128i *)(s_high + i), _mm_max_epu8(
			_mm_loadu_si128((const __m128i *)(hi1 + i)),
			_mm_max_epu8(_mm_loadu_si128((const __m128i *)(hi2 + i)),
			             _mm_loadu_si128((const __m128i *)(hi3 + i)))));
	}
#endif
	for (; i < sw; i++) {
		s_blur[i] = (Uint8)gaussian(b0[i], b1[i], b2[i], b3[i], b4[i]);
		s_low[i] = (Uint8)SDL_min(l1[i], SDL_min(l2[i], l3[i]));
		s_high[i] = (Uint8)SDL_max(hi1[i], SDL_max(hi2[i], hi3[i]));
	}
}

typedef struct {
	int strength;
	int deblur_45;
	int thr_16;
	int lo_g;
	int hi_g;
	uint32_t inv_range_g;
	int lo_e;
	int hi_e;
	uint32_t inv_range_e;
	int soft_w;
	bool anti_ring;
	bool no_tone;
} Anime4KParams;

static inline int anime4k_detail_scalar(int value, int blur, int low, int high,
		const Anime4KParams *p)
{
	int span = high - low;
	if ((p->thr_16 > 0 && span <= p->lo_g) && (p->deblur_45 == 0 || span <= p->lo_e))
		return 0;
	int gate = 1024;
	if (p->thr_16 > 0) {
		if (span <= p->lo_g)
			gate = 0;
		else if (span < p->hi_g)
			gate = (int)(((uint32_t)(span - p->lo_g) * p->inv_range_g) >> 19);
	}
	int enhanced = value;
	if (gate > 0)
		enhanced += (div100_trunc(p->strength * (value - blur)) * gate) >> 10;
	if (p->deblur_45 > 0 && span > p->lo_e) {
		int edge_w = span >= p->hi_e ? 1024 : (int)(((uint32_t)(span - p->lo_e) * p->inv_range_e) >> 19);
		int mid = (low + high) >> 1;
		int target = enhanced < mid ? low : high;
		int blend_w = div10000_trunc(p->deblur_45 * edge_w);
		enhanced += ((target - enhanced) * blend_w) >> 10;
	}
	int final_v = p->anti_ring
		? SDL_clamp(enhanced, low, high)
		: SDL_clamp(enhanced, 0, 255 * 16);
	return final_v - value;
}

static inline Uint32 anime4k_subpixel_scalar(const SdlUpscaler *state, const Anime4KParams *p,
		Uint32 c0, Uint32 cx, Uint32 cy, Uint32 cd,
		int al, int bl, int cl, int dl,
		int ab, int bb, int cb, int db,
		int alo, int blo, int clo, int dlo,
		int ahi, int bhi, int chi, int dhi)
{
	int low = interpolate(alo, blo, clo, dlo);
	int high = interpolate(ahi, bhi, chi, dhi);
	int span = high - low;
	int detail = 0;
	if (!((p->thr_16 > 0 && span <= p->lo_g) && (p->deblur_45 == 0 || span <= p->lo_e))) {
		int value = interpolate(al, bl, cl, dl);
		int blur = interpolate(ab, bb, cb, db);
		detail = anime4k_detail_scalar(value, blur, low, high, p);
	}
	if (detail == 0 && ((((c0 ^ cx) | (c0 ^ cy) | (c0 ^ cd)) & 0x00ffffffu) == 0))
		return p->no_tone ? (0xff000000u | (c0 & 0x00ffffffu))
			: apply_tone_pixel(state, channel(c0, 16), channel(c0, 8), channel(c0, 0));

	int b16_0 = interpolate(channel(c0, 0), channel(cx, 0), channel(cy, 0), channel(cd, 0));
	int b16_1 = interpolate(channel(c0, 8), channel(cx, 8), channel(cy, 8), channel(cd, 8));
	int b16_2 = interpolate(channel(c0, 16), channel(cx, 16), channel(cy, 16), channel(cd, 16));
	int e0 = SDL_clamp((b16_0 + detail + 8) >> 4, 0, 255);
	int e1 = SDL_clamp((b16_1 + detail + 8) >> 4, 0, 255);
	int e2 = SDL_clamp((b16_2 + detail + 8) >> 4, 0, 255);
	if (p->soft_w > 0) {
		e0 = blend_soft_w(e0, (b16_0 + 8) >> 4, p->soft_w);
		e1 = blend_soft_w(e1, (b16_1 + 8) >> 4, p->soft_w);
		e2 = blend_soft_w(e2, (b16_2 + 8) >> 4, p->soft_w);
	}
	return p->no_tone ? (0xff000000u | ((Uint32)e2 << 16) | ((Uint32)e1 << 8) | (Uint32)e0)
		: apply_tone_pixel(state, e2, e1, e0);
}

#if defined(UPSCALER_SIMD_NEON)
static inline int16x4_t anime4k_detail4_neon(int16x4_t val16, int16x4_t blur16,
		int16x4_t low16, int16x4_t high16, int16x4_t span16, const Anime4KParams *p)
{
	int32x4_t val = vmovl_s16(val16);
	int32x4_t blur = vmovl_s16(blur16);
	int32x4_t low = vmovl_s16(low16);
	int32x4_t high = vmovl_s16(high16);
	int32x4_t span = vmovl_s16(span16);

	int32x4_t gate;
	if (p->thr_16 == 0) {
		gate = vdupq_n_s32(1024);
	} else {
		int32x4_t v_log = vdupq_n_s32(p->lo_g);
		int32x4_t v_hig = vdupq_n_s32(p->hi_g);
		int32x4_t d_pos = vmaxq_s32(vsubq_s32(span, v_log), vdupq_n_s32(0));
		int32x4_t g_lin = vreinterpretq_s32_u32(vshrq_n_u32(
			vmulq_n_u32(vreinterpretq_u32_s32(d_pos), p->inv_range_g), 19));
		gate = vbslq_s32(vcgeq_s32(span, v_hig), vdupq_n_s32(1024),
			vbslq_s32(vcleq_s32(span, v_log), vdupq_n_s32(0), g_lin));
	}

	int32x4_t prod = vmulq_n_s32(vsubq_s32(val, blur), p->strength);
	int32x4_t q = div100_trunc_s32_neon(prod);
	int32x4_t enhanced = vaddq_s32(val, vshrq_n_s32(vmulq_s32(q, gate), 10));

	if (p->deblur_45 > 0) {
		int32x4_t v_loe = vdupq_n_s32(p->lo_e);
		int32x4_t v_hie = vdupq_n_s32(p->hi_e);
		int32x4_t d_e = vmaxq_s32(vsubq_s32(span, v_loe), vdupq_n_s32(0));
		int32x4_t ew_lin = vreinterpretq_s32_u32(vshrq_n_u32(
			vmulq_n_u32(vreinterpretq_u32_s32(d_e), p->inv_range_e), 19));
		int32x4_t edge_w = vbslq_s32(vcgeq_s32(span, v_hie), vdupq_n_s32(1024), ew_lin);
		int32x4_t mid = vshrq_n_s32(vaddq_s32(low, high), 1);
		int32x4_t target = vbslq_s32(vcltq_s32(enhanced, mid), low, high);
		uint32x4_t bw_num = vreinterpretq_u32_s32(vmulq_n_s32(edge_w, p->deblur_45));
		uint32x2_t c_div = vdup_n_u32(6871948u);
		uint32x2_t bw_lo = vmovn_u64(vshrq_n_u64(vmull_u32(vget_low_u32(bw_num), c_div), 36));
		uint32x2_t bw_hi = vmovn_u64(vshrq_n_u64(vmull_u32(vget_high_u32(bw_num), c_div), 36));
		int32x4_t blend_w = vreinterpretq_s32_u32(vcombine_u32(bw_lo, bw_hi));
		int32x4_t delta_e = vshrq_n_s32(vmulq_s32(vsubq_s32(target, enhanced), blend_w), 10);
		enhanced = vbslq_s32(vcgtq_s32(span, v_loe), vaddq_s32(enhanced, delta_e), enhanced);
	}

	int32x4_t final_v = p->anti_ring
		? vminq_s32(vmaxq_s32(enhanced, low), high)
		: vminq_s32(vmaxq_s32(enhanced, vdupq_n_s32(0)), vdupq_n_s32(255 * 16));
	return vmovn_s32(vsubq_s32(final_v, val));
}

static inline uint8x8x3_t anime4k_sub8_neon(const Anime4KParams *p,
		const uint8x8x4_t *c0, const uint8x8x4_t *cx, const uint8x8x4_t *cy, const uint8x8x4_t *cd,
		uint8x8_t al, uint8x8_t bl, uint8x8_t cl, uint8x8_t dl,
		uint8x8_t ab, uint8x8_t bb, uint8x8_t cb, uint8x8_t db,
		uint8x8_t alo, uint8x8_t blo, uint8x8_t clo, uint8x8_t dlo,
		uint8x8_t ahi, uint8x8_t bhi, uint8x8_t chi, uint8x8_t dhi)
{
	int16x8_t low = interp8_u8_to_s16_neon(alo, blo, clo, dlo);
	int16x8_t high = interp8_u8_to_s16_neon(ahi, bhi, chi, dhi);
	int16x8_t span = vsubq_s16(high, low);
	uint16_t max_span = vmaxvq_u16(vreinterpretq_u16_s16(span));

	int16x8_t detail;
	if ((p->thr_16 > 0 && (int)max_span <= p->lo_g) && (p->deblur_45 == 0 || (int)max_span <= p->lo_e)) {
		detail = vdupq_n_s16(0);
	} else {
		int16x8_t val = interp8_u8_to_s16_neon(al, bl, cl, dl);
		int16x8_t blur = interp8_u8_to_s16_neon(ab, bb, cb, db);
		int16x4_t d_lo = anime4k_detail4_neon(vget_low_s16(val), vget_low_s16(blur),
			vget_low_s16(low), vget_low_s16(high), vget_low_s16(span), p);
		int16x4_t d_hi = anime4k_detail4_neon(vget_high_s16(val), vget_high_s16(blur),
			vget_high_s16(low), vget_high_s16(high), vget_high_s16(span), p);
		detail = vcombine_s16(d_lo, d_hi);
	}

	int16x8_t c8 = vdupq_n_s16(8);
	int16x8_t det8 = vaddq_s16(detail, c8);
	uint8x8x3_t out;
	for (int ch = 0; ch < 3; ch++) {
		int16x8_t b16 = interp8_u8_to_s16_neon(c0->val[ch], cx->val[ch], cy->val[ch], cd->val[ch]);
		uint8x8_t enh = vqmovun_s16(vshrq_n_s16(vaddq_s16(b16, det8), 4));
		if (p->soft_w > 0) {
			int16x8_t base8 = vreinterpretq_s16_u16(vrshrq_n_u16(vreinterpretq_u16_s16(b16), 4));
			int16x8_t enh16 = vreinterpretq_s16_u16(vmovl_u8(enh));
			int16x8_t prod = vmulq_n_s16(vsubq_s16(base8, enh16), (int16_t)p->soft_w);
			enh = vqmovun_s16(vaddq_s16(enh16, div100_trunc_s16_neon(prod)));
		}
		out.val[ch] = enh;
	}
	return out;
}
#elif defined(UPSCALER_SIMD_SSE2)
static inline __m128i anime4k_sub4_sse2(const Anime4KParams *p,
		__m128i c0, __m128i cx, __m128i cy, __m128i cd,
		const Uint8 *al, const Uint8 *bl, const Uint8 *cl, const Uint8 *dl,
		const Uint8 *ab, const Uint8 *bb, const Uint8 *cb, const Uint8 *db,
		const Uint8 *alo, const Uint8 *blo, const Uint8 *clo, const Uint8 *dlo,
		const Uint8 *ahi, const Uint8 *bhi, const Uint8 *chi, const Uint8 *dhi)
{
	int16_t det[4];
	for (int k = 0; k < 4; k++) {
		int low = interpolate(alo[k], blo[k], clo[k], dlo[k]);
		int high = interpolate(ahi[k], bhi[k], chi[k], dhi[k]);
		int span = high - low;
		if ((p->thr_16 > 0 && span <= p->lo_g) && (p->deblur_45 == 0 || span <= p->lo_e)) {
			det[k] = 0;
		} else {
			int val = interpolate(al[k], bl[k], cl[k], dl[k]);
			int blur = interpolate(ab[k], bb[k], cb[k], db[k]);
			det[k] = (int16_t)anime4k_detail_scalar(val, blur, low, high, p);
		}
	}

	__m128i zero = _mm_setzero_si128();
	__m128i c8 = _mm_set1_epi16(8);
	__m128i b16_lo = interp_s16x8_sse2(_mm_unpacklo_epi8(c0, zero), _mm_unpacklo_epi8(cx, zero),
		_mm_unpacklo_epi8(cy, zero), _mm_unpacklo_epi8(cd, zero));
	__m128i b16_hi = interp_s16x8_sse2(_mm_unpackhi_epi8(c0, zero), _mm_unpackhi_epi8(cx, zero),
		_mm_unpackhi_epi8(cy, zero), _mm_unpackhi_epi8(cd, zero));
	__m128i d01 = _mm_set_epi16(0, det[1], det[1], det[1], 0, det[0], det[0], det[0]);
	__m128i d23 = _mm_set_epi16(0, det[3], det[3], det[3], 0, det[2], det[2], det[2]);
	__m128i e_lo = _mm_srai_epi16(_mm_add_epi16(_mm_add_epi16(b16_lo, d01), c8), 4);
	__m128i e_hi = _mm_srai_epi16(_mm_add_epi16(_mm_add_epi16(b16_hi, d23), c8), 4);
	if (p->soft_w > 0) {
		__m128i c255 = _mm_set1_epi16(255);
		__m128i v_sw = _mm_set1_epi16((short)p->soft_w);
		e_lo = _mm_min_epi16(_mm_max_epi16(e_lo, zero), c255);
		e_hi = _mm_min_epi16(_mm_max_epi16(e_hi, zero), c255);
		__m128i base_lo = _mm_srli_epi16(_mm_add_epi16(b16_lo, c8), 4);
		__m128i base_hi = _mm_srli_epi16(_mm_add_epi16(b16_hi, c8), 4);
		e_lo = _mm_add_epi16(e_lo, div100_trunc_s16_sse2(_mm_mullo_epi16(_mm_sub_epi16(base_lo, e_lo), v_sw)));
		e_hi = _mm_add_epi16(e_hi, div100_trunc_s16_sse2(_mm_mullo_epi16(_mm_sub_epi16(base_hi, e_hi), v_sw)));
	}
	return _mm_or_si128(_mm_packus_epi16(e_lo, e_hi), _mm_set1_epi32((int)0xff000000u));
}
#endif

static void anime4k_pass3_row(const SdlUpscaler *state, const Anime4KParams *p,
		int area_x, int area_w, int sx0, int width,
		const Uint32 *row, const Uint32 *other,
		const Uint8 *luma_c, const Uint8 *blur_c, const Uint8 *low_c, const Uint8 *high_c,
		const Uint8 *luma_n, const Uint8 *blur_n, const Uint8 *low_n, const Uint8 *high_n,
		Uint32 *out)
{
	int x = area_x;
	int x_end = area_x + area_w;

#if defined(UPSCALER_SIMD_NEON)
	if (x == 0 && x < x_end) {
		int idx = x - sx0;
		int ridx = (x + 1 < width ? x + 1 : width - 1) - sx0;
		Uint32 c0 = row[x], cy = other[x];
		*out++ = anime4k_subpixel_scalar(state, p, c0, row[x], cy, other[x],
			luma_c[idx], luma_c[idx], luma_n[idx], luma_n[idx],
			blur_c[idx], blur_c[idx], blur_n[idx], blur_n[idx],
			low_c[idx], low_c[idx], low_n[idx], low_n[idx],
			high_c[idx], high_c[idx], high_n[idx], high_n[idx]);
		*out++ = anime4k_subpixel_scalar(state, p, c0, row[sx0 + ridx], cy, other[sx0 + ridx],
			luma_c[idx], luma_c[ridx], luma_n[idx], luma_n[ridx],
			blur_c[idx], blur_c[ridx], blur_n[idx], blur_n[ridx],
			low_c[idx], low_c[ridx], low_n[idx], low_n[ridx],
			high_c[idx], high_c[ridx], high_n[idx], high_n[ridx]);
		x++;
	}
	int x_vec_end = x_end == width ? width - 1 : x_end;
	uint8x16_t alpha16 = vdupq_n_u8(0xff);
	for (; x + 8 <= x_vec_end; x += 8) {
		int idx = x - sx0;
		uint8x8x4_t c0 = vld4_u8((const uint8_t *)(row + x));
		uint8x8x4_t cl = vld4_u8((const uint8_t *)(row + x - 1));
		uint8x8x4_t cr = vld4_u8((const uint8_t *)(row + x + 1));
		uint8x8x4_t cy = vld4_u8((const uint8_t *)(other + x));
		uint8x8x4_t cdl = vld4_u8((const uint8_t *)(other + x - 1));
		uint8x8x4_t cdr = vld4_u8((const uint8_t *)(other + x + 1));

		uint8x8_t lc0 = vld1_u8(luma_c + idx), lcl = vld1_u8(luma_c + idx - 1), lcr = vld1_u8(luma_c + idx + 1);
		uint8x8_t ln0 = vld1_u8(luma_n + idx), lnl = vld1_u8(luma_n + idx - 1), lnr = vld1_u8(luma_n + idx + 1);
		uint8x8_t bc0 = vld1_u8(blur_c + idx), bcl = vld1_u8(blur_c + idx - 1), bcr = vld1_u8(blur_c + idx + 1);
		uint8x8_t bn0 = vld1_u8(blur_n + idx), bnl = vld1_u8(blur_n + idx - 1), bnr = vld1_u8(blur_n + idx + 1);
		uint8x8_t loc0 = vld1_u8(low_c + idx), locl = vld1_u8(low_c + idx - 1), locr = vld1_u8(low_c + idx + 1);
		uint8x8_t lon0 = vld1_u8(low_n + idx), lonl = vld1_u8(low_n + idx - 1), lonr = vld1_u8(low_n + idx + 1);
		uint8x8_t hic0 = vld1_u8(high_c + idx), hicl = vld1_u8(high_c + idx - 1), hicr = vld1_u8(high_c + idx + 1);
		uint8x8_t hin0 = vld1_u8(high_n + idx), hinl = vld1_u8(high_n + idx - 1), hinr = vld1_u8(high_n + idx + 1);

		uint8x8x3_t left = anime4k_sub8_neon(p, &c0, &cl, &cy, &cdl,
			lc0, lcl, ln0, lnl, bc0, bcl, bn0, bnl, loc0, locl, lon0, lonl, hic0, hicl, hin0, hinl);
		uint8x8x3_t right = anime4k_sub8_neon(p, &c0, &cr, &cy, &cdr,
			lc0, lcr, ln0, lnr, bc0, bcr, bn0, bnr, loc0, locr, lon0, lonr, hic0, hicr, hin0, hinr);

		if (p->no_tone) {
			uint8x8x2_t zb = vzip_u8(left.val[0], right.val[0]);
			uint8x8x2_t zg = vzip_u8(left.val[1], right.val[1]);
			uint8x8x2_t zr = vzip_u8(left.val[2], right.val[2]);
			uint8x16x4_t packed;
			packed.val[0] = vcombine_u8(zb.val[0], zb.val[1]);
			packed.val[1] = vcombine_u8(zg.val[0], zg.val[1]);
			packed.val[2] = vcombine_u8(zr.val[0], zr.val[1]);
			packed.val[3] = alpha16;
			vst4q_u8((uint8_t *)out, packed);
			out += 16;
		} else {
			Uint8 bl[8], gl[8], rl[8], br[8], gr[8], rr[8];
			vst1_u8(bl, left.val[0]); vst1_u8(gl, left.val[1]); vst1_u8(rl, left.val[2]);
			vst1_u8(br, right.val[0]); vst1_u8(gr, right.val[1]); vst1_u8(rr, right.val[2]);
			for (int k = 0; k < 8; k++) {
				*out++ = apply_tone_pixel(state, rl[k], gl[k], bl[k]);
				*out++ = apply_tone_pixel(state, rr[k], gr[k], br[k]);
			}
		}
	}
#elif defined(UPSCALER_SIMD_SSE2)
	if (x == 0 && x < x_end) {
		int idx = x - sx0;
		int ridx = (x + 1 < width ? x + 1 : width - 1) - sx0;
		Uint32 c0 = row[x], cy = other[x];
		*out++ = anime4k_subpixel_scalar(state, p, c0, row[x], cy, other[x],
			luma_c[idx], luma_c[idx], luma_n[idx], luma_n[idx],
			blur_c[idx], blur_c[idx], blur_n[idx], blur_n[idx],
			low_c[idx], low_c[idx], low_n[idx], low_n[idx],
			high_c[idx], high_c[idx], high_n[idx], high_n[idx]);
		*out++ = anime4k_subpixel_scalar(state, p, c0, row[sx0 + ridx], cy, other[sx0 + ridx],
			luma_c[idx], luma_c[ridx], luma_n[idx], luma_n[ridx],
			blur_c[idx], blur_c[ridx], blur_n[idx], blur_n[ridx],
			low_c[idx], low_c[ridx], low_n[idx], low_n[ridx],
			high_c[idx], high_c[ridx], high_n[idx], high_n[ridx]);
		x++;
	}
	int x_vec_end = x_end == width ? width - 1 : x_end;
	for (; x + 4 <= x_vec_end; x += 4) {
		int idx = x - sx0;
		__m128i c0 = _mm_loadu_si128((const __m128i *)(row + x));
		__m128i cl = _mm_loadu_si128((const __m128i *)(row + x - 1));
		__m128i cr = _mm_loadu_si128((const __m128i *)(row + x + 1));
		__m128i cy = _mm_loadu_si128((const __m128i *)(other + x));
		__m128i cdl = _mm_loadu_si128((const __m128i *)(other + x - 1));
		__m128i cdr = _mm_loadu_si128((const __m128i *)(other + x + 1));

		__m128i left4 = anime4k_sub4_sse2(p, c0, cl, cy, cdl,
			luma_c + idx, luma_c + idx - 1, luma_n + idx, luma_n + idx - 1,
			blur_c + idx, blur_c + idx - 1, blur_n + idx, blur_n + idx - 1,
			low_c + idx, low_c + idx - 1, low_n + idx, low_n + idx - 1,
			high_c + idx, high_c + idx - 1, high_n + idx, high_n + idx - 1);
		__m128i right4 = anime4k_sub4_sse2(p, c0, cr, cy, cdr,
			luma_c + idx, luma_c + idx + 1, luma_n + idx, luma_n + idx + 1,
			blur_c + idx, blur_c + idx + 1, blur_n + idx, blur_n + idx + 1,
			low_c + idx, low_c + idx + 1, low_n + idx, low_n + idx + 1,
			high_c + idx, high_c + idx + 1, high_n + idx, high_n + idx + 1);

		if (p->no_tone) {
			_mm_storeu_si128((__m128i *)out, _mm_unpacklo_epi32(left4, right4));
			_mm_storeu_si128((__m128i *)(out + 4), _mm_unpackhi_epi32(left4, right4));
			out += 8;
		} else {
			Uint32 tl[4], tr[4];
			_mm_storeu_si128((__m128i *)tl, left4);
			_mm_storeu_si128((__m128i *)tr, right4);
			for (int k = 0; k < 4; k++) {
				*out++ = apply_tone_pixel(state, channel(tl[k], 16), channel(tl[k], 8), channel(tl[k], 0));
				*out++ = apply_tone_pixel(state, channel(tr[k], 16), channel(tr[k], 8), channel(tr[k], 0));
			}
		}
	}
#endif

	for (; x < x_end; x++) {
		int lx = x > 0 ? x - 1 : 0;
		int rx = x + 1 < width ? x + 1 : width - 1;
		int idx = x - sx0;
		int lidx = lx - sx0;
		int ridx = rx - sx0;
		Uint32 c0 = row[x], cy = other[x];
		*out++ = anime4k_subpixel_scalar(state, p, c0, row[lx], cy, other[lx],
			luma_c[idx], luma_c[lidx], luma_n[idx], luma_n[lidx],
			blur_c[idx], blur_c[lidx], blur_n[idx], blur_n[lidx],
			low_c[idx], low_c[lidx], low_n[idx], low_n[lidx],
			high_c[idx], high_c[lidx], high_n[idx], high_n[lidx]);
		*out++ = anime4k_subpixel_scalar(state, p, c0, row[rx], cy, other[rx],
			luma_c[idx], luma_c[ridx], luma_n[idx], luma_n[ridx],
			blur_c[idx], blur_c[ridx], blur_n[idx], blur_n[ridx],
			low_c[idx], low_c[ridx], low_n[idx], low_n[ridx],
			high_c[idx], high_c[ridx], high_n[idx], high_n[ridx]);
	}
}

static void anime4k_stripe(const SdlUpscaler *state, const SDL_Surface *screen,
		SDL_Rect area, int y_start, int y_end,
		Uint8 *pixels, int pitch, UpscalerScratch *scratch, int extra)
{
	(void)extra;
	int w = state->width, h = state->height;
	SDL_Rect samples = expand_rect(area, 1, w, h);
	int sx0 = samples.x;
	int sw = samples.w;
	// 16-byte prefix on h_luma rows for safe [-2..-1] access & 16-byte alignment at index 0.
	size_t stride = (size_t)((sw + 31) & ~15);
	size_t total_bytes = 5 * (16 + stride) + (3 * 5 + 3 * 3) * stride;
	uint8_t *base = upscaler_scratch_reserve(scratch, total_bytes);
	if (!base)
		return;

	Uint8 *h_luma[5], *h_blur[5], *h_low[5], *h_high[5];
	Uint8 *s_blur[3], *s_low[3], *s_high[3];
	uint8_t *ptr = base;
	for (int r = 0; r < 5; r++) {
		h_luma[r] = ptr + 16;
		ptr += 16 + stride;
	}
	for (int r = 0; r < 5; r++) { h_blur[r] = ptr; ptr += stride; }
	for (int r = 0; r < 5; r++) { h_low[r]  = ptr; ptr += stride; }
	for (int r = 0; r < 5; r++) { h_high[r] = ptr; ptr += stride; }
	for (int r = 0; r < 3; r++) { s_blur[r] = ptr; ptr += stride; }
	for (int r = 0; r < 3; r++) { s_low[r]  = ptr; ptr += stride; }
	for (int r = 0; r < 3; r++) { s_high[r] = ptr; ptr += stride; }

	Anime4KParams p;
	p.strength = state->strength;
	p.deblur_45 = state->deblur * 45;
	p.thr_16 = (state->edge_threshold * 816) / 100;
	p.soft_w = soft_weight(state->softness);
	p.anti_ring = state->anti_ring;
	p.no_tone = state->vibrance == 0 && state->gamma_pct == 100;

	p.lo_g = (p.thr_16 * 35) / 100;
	p.hi_g = p.thr_16 + 163;
	int range_g = p.hi_g - p.lo_g;
	p.inv_range_g = ((1u << 29) + (uint32_t)range_g - 1u) / (uint32_t)range_g;

	p.lo_e = SDL_max(122, p.thr_16);
	p.hi_e = SDL_max(653, p.thr_16 + 490);
	int range_e = p.hi_e - p.lo_e;
	p.inv_range_e = ((1u << 29) + (uint32_t)range_e - 1u) / (uint32_t)range_e;

	int sy_first = SDL_max(0, y_start - 1);
	int hy_first = SDL_max(0, sy_first - 2);
	int h_max = hy_first - 1;
	int s_max = sy_first - 1;

	for (int y = y_start; y < y_end; y++) {
		int sy_prev = y > 0 ? y - 1 : 0;
		int sy_cur = y;
		int sy_next = y + 1 < h ? y + 1 : h - 1;

		while (s_max < sy_next) {
			s_max++;
			int hy_need = SDL_min(h - 1, s_max + 2);
			while (h_max < hy_need) {
				h_max++;
				int hs = h_max % 5;
				anime4k_horiz_row(screen, h_max, sx0, sw, w,
					h_luma[hs], h_blur[hs], h_low[hs], h_high[hs]);
			}
			int r0 = SDL_max(0, s_max - 2) % 5;
			int r1 = SDL_max(0, s_max - 1) % 5;
			int r2 = s_max % 5;
			int r3 = SDL_min(h - 1, s_max + 1) % 5;
			int r4 = SDL_min(h - 1, s_max + 2) % 5;
			int ds = s_max % 3;
			anime4k_vert_row(sw,
				h_blur[r0], h_blur[r1], h_blur[r2], h_blur[r3], h_blur[r4],
				h_low[r1], h_low[r2], h_low[r3],
				h_high[r1], h_high[r2], h_high[r3],
				s_blur[ds], s_low[ds], s_high[ds]);
		}

		const Uint32 *r_cur = screen_row(screen, sy_cur);
		const Uint32 *r_prev = screen_row(screen, sy_prev);
		const Uint32 *r_next = screen_row(screen, sy_next);
		Uint8 *dst_row = pixels + (size_t)(y - area.y) * 2 * pitch;
		Uint32 *top = (Uint32 *)dst_row;
		Uint32 *bot = (Uint32 *)(dst_row + pitch);

		int hc = sy_cur % 5, hp = sy_prev % 5, hn = sy_next % 5;
		int sc = sy_cur % 3, sp = sy_prev % 3, sn = sy_next % 3;
		anime4k_pass3_row(state, &p, area.x, area.w, sx0, w, r_cur, r_prev,
			h_luma[hc], s_blur[sc], s_low[sc], s_high[sc],
			h_luma[hp], s_blur[sp], s_low[sp], s_high[sp], top);
		anime4k_pass3_row(state, &p, area.x, area.w, sx0, w, r_cur, r_next,
			h_luma[hc], s_blur[sc], s_low[sc], s_high[sc],
			h_luma[hn], s_blur[sn], s_low[sn], s_high[sn], bot);
	}
}

// ---------------------------------------------------------------------------
// Fast INDEX8 Converter & 128-Bit Per-Row Content Hash
// ---------------------------------------------------------------------------

static bool upscaler_convert_index8(SDL_Surface *src, const SDL_Rect *rect, SDL_Surface *dst)
{
	SDL_Palette *pal = upscaler_surface_palette(src);
	if (!pal || !pal->colors || pal->ncolors <= 0)
		return false;
	Uint32 lut[256];
	int n = pal->ncolors < 256 ? pal->ncolors : 256;
	for (int i = 0; i < n; i++) {
		SDL_Color c = pal->colors[i];
		lut[i] = 0xff000000u | ((Uint32)c.r << 16) | ((Uint32)c.g << 8) | (Uint32)c.b;
	}
	for (int i = n; i < 256; i++)
		lut[i] = 0xff000000u;

	int x0 = rect->x, y0 = rect->y, w = rect->w, h = rect->h;
	for (int y = y0; y < y0 + h; y++) {
		const Uint8 *sp = (const Uint8 *)src->pixels + (size_t)y * src->pitch + x0;
		Uint32 *dp = (Uint32 *)((Uint8 *)dst->pixels + (size_t)y * dst->pitch) + x0;
		int x = 0;
		for (; x + 4 <= w; x += 4) {
			dp[x] = lut[sp[x]];
			dp[x + 1] = lut[sp[x + 1]];
			dp[x + 2] = lut[sp[x + 2]];
			dp[x + 3] = lut[sp[x + 3]];
		}
		for (; x < w; x++)
			dp[x] = lut[sp[x]];
	}
	return true;
}

static void upscaler_hash_row128(const Uint32 *row, int width, uint64_t *out_h0, uint64_t *out_h1)
{
	uint64_t h0 = 0x243f6a8885a308d3ULL ^ (uint64_t)(uint32_t)width;
	uint64_t h1 = 0x13198a2e03707344ULL ^ ((uint64_t)(uint32_t)width << 32);
	uint64_t h2 = 0xa4093822299f31d0ULL ^ ((uint64_t)(uint32_t)width * 0x9e3779b185ebca87ULL);
	uint64_t h3 = 0x082efa98ec4e6c89ULL ^ ((uint64_t)(uint32_t)width * 0xc2b2ae3d27d4eb4fULL);
	const uint8_t *p = (const uint8_t *)row;
	int n = width;
	while (n >= 8) {
		uint64_t v0, v1, v2, v3;
		memcpy(&v0, p, sizeof(v0));
		memcpy(&v1, p + 8, sizeof(v1));
		memcpy(&v2, p + 16, sizeof(v2));
		memcpy(&v3, p + 24, sizeof(v3));
		p += 32;
		n -= 8;
		h0 = (h0 ^ v0 ^ (h0 >> 31)) * 0x9e3779b185ebca87ULL;
		h1 = (h1 ^ v1 ^ (h1 >> 31)) * 0xc2b2ae3d27d4eb4fULL;
		h2 = (h2 ^ v2 ^ (h2 >> 31)) * 0x94d049bb133111ebULL;
		h3 = (h3 ^ v3 ^ (h3 >> 31)) * 0xbf58476d1ce4e5b9ULL;
	}
	while (n >= 2) {
		uint64_t v;
		memcpy(&v, p, sizeof(v));
		p += 8;
		n -= 2;
		h0 = (h0 ^ v ^ (h0 >> 31)) * 0x9e3779b185ebca87ULL;
		h1 = (h1 ^ ((v >> 32) | (v << 32)) ^ (h1 >> 31)) * 0xc2b2ae3d27d4eb4fULL;
	}
	if (n > 0) {
		uint32_t v;
		memcpy(&v, p, sizeof(v));
		h0 = (h0 ^ (uint64_t)v ^ (h0 >> 31)) * 0x9e3779b185ebca87ULL;
		h1 = (h1 ^ ((uint64_t)v * 0x94d049bb133111ebULL) ^ (h1 >> 31)) * 0xc2b2ae3d27d4eb4fULL;
	}
	h0 ^= h2 ^ (h2 >> 33);
	h1 ^= h3 ^ (h3 >> 33);

	h0 ^= h0 >> 33;
	h0 *= 0xff51afd7ed558ccdULL;
	h0 ^= h0 >> 33;
	h0 *= 0xc4ceb9fe1a85ec53ULL;
	h0 ^= h0 >> 33;

	h1 ^= h1 >> 33;
	h1 *= 0xff51afd7ed558ccdULL;
	h1 ^= h1 >> 33;
	h1 *= 0xc4ceb9fe1a85ec53ULL;
	h1 ^= h1 >> 33;

	*out_h0 = h0 ^ (h1 >> 1);
	*out_h1 = h1 ^ (h0 << 1);
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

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
	UpscalerPool *existing_pool = (UpscalerPool *)state->pool;
	void *existing_scratch = state->scratch;
	size_t existing_scratch_cap = state->scratch_cap;

	if (state->output)
		SDL_DestroyTexture(state->output);
	upscaler_destroy_surface(state->converted);
	SDL_free(state->row_hashes);
	SDL_free(state->row_hash_valid);
	SDL_zero(*state);

	if (!native) {
		upscaler_pool_destroy(existing_pool);
		SDL_free(existing_scratch);
		return;
	}

	if (had_saved) {
		state->has_saved_scale_mode = true;
		state->saved_scale_mode = saved_mode;
		upscaler_set_scale_mode(native, saved_mode);
	} else if (upscaler_get_scale_mode(native, &saved_mode)) {
		state->has_saved_scale_mode = true;
		state->saved_scale_mode = saved_mode;
	}

	const char *mode = SDL_getenv("ALICEHUB_UPSCALER");
	if (!mode || !*mode || !SDL_strcmp(mode, "default")) {
		upscaler_pool_destroy(existing_pool);
		SDL_free(existing_scratch);
		return;
	}

	state->vibrance = parse_env_int("ALICEHUB_UPSCALER_VIBRANCE", 0, -50, 50);
	state->gamma_pct = parse_env_int("ALICEHUB_UPSCALER_GAMMA", 100, 70, 130);

	if (!SDL_strcmp(mode, "nearest")) {
		if (state->vibrance == 0 && state->gamma_pct == 100) {
			upscaler_set_scale_mode(native, UPSCALER_SCALE_NEAREST);
			upscaler_pool_destroy(existing_pool);
			SDL_free(existing_scratch);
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
		upscaler_pool_destroy(existing_pool);
		SDL_free(existing_scratch);
		return;
	}
	init_gamma_lut(state);
	if (!upscaler_query_texture_size(native, &state->width, &state->height)) {
		state->mode = SDL_UPSCALE_OFF;
		upscaler_pool_destroy(existing_pool);
		SDL_free(existing_scratch);
		return;
	}

	// Preserve existing worker pool across mode/parameter reloads when worker count still matches.
	if (existing_pool) {
		int desired = upscaler_desired_workers();
		if (desired > 0 && existing_pool->desired_workers == desired) {
			state->pool = existing_pool;
		} else {
			upscaler_pool_destroy(existing_pool);
		}
	}
	state->scratch = existing_scratch;
	state->scratch_cap = existing_scratch_cap;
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

	Uint32 fmt = upscaler_surface_format(source);
	if (fmt != SDL_PIXELFORMAT_XRGB8888 && fmt != SDL_PIXELFORMAT_ARGB8888) {
		state->converted = upscaler_create_xrgb_surface(w, h);
		if (!state->converted)
			return false;
	}

	// Allocate committed + pending 128-bit row hashes (4 * uint64_t per row) and validity mask.
	if ((size_t)h <= SIZE_MAX / (4 * sizeof(uint64_t))) {
		state->row_hashes = (uint64_t *)SDL_calloc((size_t)h * 4, sizeof(uint64_t));
		state->row_hash_valid = (uint8_t *)SDL_calloc((size_t)h, sizeof(uint8_t));
		if (!state->row_hashes || !state->row_hash_valid) {
			SDL_free(state->row_hashes);
			SDL_free(state->row_hash_valid);
			state->row_hashes = NULL;
			state->row_hash_valid = NULL;
		}
	}
	state->output_valid = false;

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
		int dx0 = SDL_max(0, state->dirty.x);
		int dy0 = SDL_max(0, state->dirty.y);
		int dx1 = SDL_min(state->width, state->dirty.x + state->dirty.w);
		int dy1 = SDL_min(state->height, state->dirty.y + state->dirty.h);
		SDL_Rect dirty = {dx0, dy0, dx1 - dx0, dy1 - dy0};

		if (dirty.w > 0 && dirty.h > 0) {
			Uint32 fmt = upscaler_surface_format(source);
			bool needs_convert = (fmt != SDL_PIXELFORMAT_XRGB8888 && fmt != SDL_PIXELFORMAT_ARGB8888);
			const SDL_Surface *src_surf = source;
			if (needs_convert) {
				if (!state->converted) {
					state->converted = upscaler_create_xrgb_surface(state->width, state->height);
					if (!state->converted)
						return native;
					// First conversion for a newly attached indexed/exotic surface needs full screen.
					dirty = (SDL_Rect){0, 0, state->width, state->height};
					if (state->row_hash_valid)
						SDL_memset(state->row_hash_valid, 0, (size_t)state->height);
					state->output_valid = false;
				}
				if (fmt == SDL_PIXELFORMAT_INDEX8) {
					if (!upscaler_convert_index8(source, &dirty, state->converted)) {
						SDL_Rect dest = dirty;
						if (!upscaler_blit_surface(source, &dirty, state->converted, &dest))
							return native;
					}
				} else {
					SDL_Rect dest = dirty;
					if (!upscaler_blit_surface(source, &dirty, state->converted, &dest))
						return native;
				}
				src_surf = state->converted;
			}

			bool full_width = (dirty.x == 0 && dirty.w == state->width);
			bool hashes_precomputed = false;
			int commit_y0 = 0, commit_y1 = 0;
			bool skip_frame = false;

			if (full_width && state->output_valid &&
			    state->row_hashes && state->row_hash_valid && dirty.h >= 32) {
				uint64_t *pending = state->row_hashes + (size_t)state->height * 2;
				int first_changed = -1;
				int last_changed = -1;
				for (int y = dirty.y; y < dirty.y + dirty.h; y++) {
					uint64_t h0, h1;
					upscaler_hash_row128(screen_row(src_surf, y), state->width, &h0, &h1);
					pending[(size_t)y * 2] = h0;
					pending[(size_t)y * 2 + 1] = h1;
					if (!state->row_hash_valid[y] ||
					    state->row_hashes[(size_t)y * 2] != h0 ||
					    state->row_hashes[(size_t)y * 2 + 1] != h1) {
						if (first_changed < 0)
							first_changed = y;
						last_changed = y;
					}
				}
				if (first_changed < 0) {
					skip_frame = true;
				} else {
					dirty.y = first_changed;
					dirty.h = last_changed - first_changed + 1;
					commit_y0 = first_changed;
					commit_y1 = last_changed + 1;
					hashes_precomputed = true;
				}
			}

			if (!skip_frame) {
				int radius = state->mode == SDL_UPSCALE_ANIME4K ? 3 : 2;
				SDL_Rect area = expand_rect(dirty, radius, state->width, state->height);
				SDL_Rect output = {area.x * 2, area.y * 2, area.w * 2, area.h * 2};
				void *pixels = NULL;
				int pitch = 0;
				if (!upscaler_lock_texture(state->output, &output, &pixels, &pitch))
					return native;

				bool dispatch_ok = true;
				switch (state->mode) {
				case SDL_UPSCALE_ANIME4K:
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						anime4k_stripe, UPSCALER_CHUNK_SEPARABLE, 0);
					break;
				case SDL_UPSCALE_FSR:
					cas_lut_init();
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						fsr_stripe, UPSCALER_CHUNK_SINGLE_PASS, 0);
					break;
				case SDL_UPSCALE_CAS:
					cas_lut_init();
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						cas_stripe, UPSCALER_CHUNK_SINGLE_PASS, 0);
					break;
				case SDL_UPSCALE_LANCZOS:
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						separable_cubic_stripe, UPSCALER_CHUNK_SEPARABLE, 0);
					break;
				case SDL_UPSCALE_CATMULL_ROM:
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						separable_cubic_stripe, UPSCALER_CHUNK_SEPARABLE, 1);
					break;
				case SDL_UPSCALE_XBRZ:
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						xbrz_stripe, UPSCALER_CHUNK_SINGLE_PASS, 0);
					break;
				case SDL_UPSCALE_SHARP_BILINEAR:
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						sharp_bilinear_stripe, UPSCALER_CHUNK_SINGLE_PASS, 0);
					break;
				case SDL_UPSCALE_NEAREST_TONE:
					dispatch_ok = upscaler_dispatch(state, src_surf, area, (Uint8 *)pixels, pitch,
						nearest_tone_stripe, UPSCALER_CHUNK_SINGLE_PASS, 0);
					break;
				default:
					break;
				}

				SDL_UnlockTexture(state->output);

				if (!dispatch_ok) {
					if (state->row_hash_valid)
						memset(state->row_hash_valid + area.y, 0, (size_t)area.h);
					state->output_valid = false;
					return native;
				}

				// Commit or invalidate row hashes ONLY after SDL_UnlockTexture succeeds.
				if (state->row_hashes && state->row_hash_valid) {
					if (full_width) {
						if (hashes_precomputed) {
							uint64_t *pending = state->row_hashes + (size_t)state->height * 2;
							memcpy(state->row_hashes + (size_t)commit_y0 * 2,
								pending + (size_t)commit_y0 * 2,
								(size_t)(commit_y1 - commit_y0) * 2 * sizeof(uint64_t));
							memset(state->row_hash_valid + commit_y0, 1,
								(size_t)(commit_y1 - commit_y0));
						} else if (state->height >= 32) {
							for (int y = dirty.y; y < dirty.y + dirty.h; y++) {
								upscaler_hash_row128(screen_row(src_surf, y), state->width,
									&state->row_hashes[(size_t)y * 2],
									&state->row_hashes[(size_t)y * 2 + 1]);
								state->row_hash_valid[y] = 1;
							}
						}
						if (!state->output_valid && dirty.y == 0 && dirty.h == state->height)
							state->output_valid = true;
					} else {
						memset(state->row_hash_valid + dirty.y, 0, (size_t)dirty.h);
					}
				} else if (!state->output_valid && full_width && dirty.y == 0 && dirty.h == state->height) {
					state->output_valid = true;
				}
			}
		}
		SDL_zero(state->dirty);
	}
	if (src)
		*src = (SDL_Rect){src->x * 2, src->y * 2, src->w * 2, src->h * 2};
	return state->output;
}
