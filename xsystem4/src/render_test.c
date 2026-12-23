// SPDX-License-Identifier: GPL-2.0-or-later
#include "render_test.h"

#include <math.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include "gfx/gfx.h"
#include "xsystem4.h"

#ifndef RENDER_TEST_WARMUP_MS
#define RENDER_TEST_WARMUP_MS 2000
#endif
#ifndef RENDER_TEST_DURATION_MS
#define RENDER_TEST_DURATION_MS 10000
#endif

// Fixed artwork and particle seeds across resolutions. The main framebuffer
// and all quad coverage scale with the selected logical resolution.
enum { W = 1600, H = 900, MARGIN = 96, LAND = W + 2 * MARGIN, LAKE = 616, TILE = 96 };
enum { SKY, MOUNTAINS, SHRINE, FIRE, PETAL, MIST, TEXTURE_COUNT };

static float noise(uint32_t n)
{
	n = (n ^ (n >> 16)) * 0x7feb352du;
	n = (n ^ (n >> 15)) * 0x846ca68bu;
	return (n >> 8) / 16777216.f;
}

static Color mix(Color a, Color b, float t)
{
	t = fminf(1, fmaxf(0, t));
	return COLOR(a.r + t * (b.r - a.r), a.g + t * (b.g - a.g), a.b + t * (b.b - a.b), 255);
}

static void paint_sky(Color *pixels)
{
	const Color indigo = COLOR(12, 18, 55, 255), violet = COLOR(82, 76, 151, 255);
	const Color peach = COLOR(255, 165, 151, 255), ivory = COLOR(255, 247, 210, 255);
	for (int y = 0; y < H; y++) {
		Color c = y < 355 ? mix(indigo, violet, y / 355.f)
			: mix(violet, peach, (y - 355) / 245.f);
		float ripple = noise(y) - .5f;
		if (y >= LAKE)
			c = mix(violet, indigo, (y - LAKE) / 295.f + ripple * .11f);
		for (int x = 0; x < W; x++) {
			float dx = x - 1120, dy = y - 217;
			float r2 = dx * dx + dy * dy;
			Color p = c;
			if (y >= LAKE) {
				float streak = fabsf(dx + ripple * 125) / (25 + (y - LAKE) * .46f);
				p = mix(c, peach, (.25f + ripple) * (1 - fminf(streak, 1)));
			} else if (r2 < 72 * 72) {
				p = mix(ivory, peach, (dy + 72) / 410.f);
			} else {
				p = mix(c, ivory, 3200.f / (r2 + 1200.f));
			}
			pixels[y * W + x] = p;
		}
	}
	for (int i = 1; i <= 480; i++) {
		int x = 4 + noise(i) * (W - 8), y = 4 + noise(i + 500) * 465;
		Color *star = pixels + y * W + x;
		*star = mix(*star, ivory, .2f + .8f * noise(i + 1000));
		if (i % 16 == 0) {
			for (int d = 1; d <= 3; d++) {
				Color ray = mix(star[4], ivory, .55f / d);
				star[d] = star[-d] = star[d * W] = star[-d * W] = ray;
			}
		}
	}
}

// A broken snow line and alternating lit facets trace the slopes down to the lake.
static void paint_mountains(Color *pixels)
{
	const Color mist = COLOR(159, 124, 166, 255), shadow = COLOR(52, 55, 115, 255);
	for (int x = 0; x < LAND; x++) {
		float dx = x - MARGIN - 585;
		float slope = fmaxf(0, fabsf(dx) - 32);
		float peak = 266 + slope * .98f / (1 + slope * .001f) + 3 * sinf(x * .055f) + noise(x) * 3;
		float snow = 351 + 13 * sinf(x * .062f) + 8 * sinf(x * .157f) + noise(x) * 12;
		float ridge = 509 + 32 * sinf(x * .012f) + 14 * sinf(x * .032f) + noise(x) * 5;
		float shore = 576 + 24 * sinf(x * .009f) + 6 * sinf(x * .07f) - noise(x + 4) * 9;
		for (int y = 262; y < LAKE; y++) {
			Color p;
			if (y >= shore)
				p = COLOR(39, 43, 91, 255);
			else if (y >= ridge)
				p = mix(COLOR(84, 74, 133, 255), mist, (y - ridge) / 146.f);
			else if (y >= peak) {
				float facet = dx / (y - 151);
				float sun = .4f + .35f * facet + .27f * sinf(17 * facet) + .13f * sinf(53 * facet);
				if (y < snow)
					p = mix(COLOR(161, 164, 223, 255), COLOR(255, 207, 199, 255), sun);
				else
					p = mix(mix(shadow, COLOR(127, 107, 166, 255), sun), mist, (y - 355) / 183.f);
			} else {
				continue;
			}
			pixels[y * LAND + x] = p;
		}
		if (noise(x + 870) > .91f)
			pixels[(608 + (int)(noise(x) * 6)) * LAND + x] = COLOR(255, 205, 128, 255);
	}
	// Mirror the shoreline in thin, horizontally displaced bands of water.
	for (int y = LAKE; y < H; y++) {
		int offset = (noise(y + 321) - .5f) * 88;
		int source = LAKE - 1 - (y - LAKE) * 6 / 5;
		for (int x = 44; x < LAND - 44; x++) {
			Color p = pixels[source * LAND + x + offset];
			if (p.a) {
				p.a = (H - y) * (.28f + .17f * noise(y));
				pixels[y * LAND + x] = p;
			}
		}
	}
}

static void paint_shrine(Color *pixels)
{
	const Color ink = COLOR(12, 17, 48, 255), red = COLOR(158, 52, 65, 255);
	for (int x = 0; x < LAND; x++) {
		int dx = abs(x - MARGIN - 1260);
		int ground = 927 - abs(x - LAND / 2) / 4 + 13 * sinf(.018f * x) - 8 * noise(x);
		int roof = 426 - dx * dx / 1050;
		int pine = (x < 395 || x > LAND - 265) ? 40 + 186 * noise(x / 39) : 0;
		for (int y = 380; y < H; y++) {
			int post = abs(dx - 105 - (y - 440) / 32);
			int branch = y - ground + pine;
			Color p;
			if (y >= ground || (branch > 0 && abs(x % 39 - 19) * 12 < branch + 3 * (branch % 19)))
				p = ink;
			else if (dx < 194 && y >= roof && y < roof + 14)
				p = ink;
			else if ((dx < 180 && y >= roof + 14 && y < roof + 31)
					|| (dx < 151 && y >= 492 && y < 509)
					|| (dx < 13 && y >= 451 && y < 495))
				p = red;
			else if (post < 13 && y > 441)
				p = post < 9 && y < 737 ? COLOR(100, 36, 62, 255) : ink;
			else
				continue;
			pixels[y * LAND + x] = p;
		}
	}
}

static void paint_light(Color *pixels, bool petal)
{
	for (int y = 0; y < TILE; y++) {
		for (int x = 0; x < TILE; x++) {
			float u = (x + .5f) * (2.f / TILE) - 1;
			float v = (y + .5f) * (2.f / TILE) - 1;
			float r2 = u * u + v * v;
			float glow = fmaxf(0, (1 - r2) / (1 + 10 * r2));
			float edge = petal ? 12 * u * u + 4 * v * v + fmaxf(0, v - 4 * fabsf(u)) : 95 * r2;
			float core = fminf(1, fmaxf(0, (1 - edge) * 3));
			Color c = petal ? COLOR(255, 123, 183, 255) : COLOR(255, 165, 53, 255);
			c = mix(c, COLOR(255, 245, 218, 255), core);
			c.a = 255 * core + (1 - core) * 111 * glow;
			pixels[y * TILE + x] = c;
		}
	}
}

static bool make_textures(Texture *textures)
{
	Color *pixels = calloc(LAND * H, sizeof(*pixels));
	if (!pixels)
		return false;
	// Check only texture upload failures, not stale GL initialization errors.
	for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {}
	paint_sky(pixels);
	gfx_init_texture_with_pixels(&textures[SKY], W, H, pixels);
	memset(pixels, 0, LAND * H * sizeof(*pixels));
	paint_mountains(pixels);
	gfx_init_texture_with_pixels(&textures[MOUNTAINS], LAND, H, pixels);
	memset(pixels, 0, LAND * H * sizeof(*pixels));
	paint_shrine(pixels);
	gfx_init_texture_with_pixels(&textures[SHRINE], LAND, H, pixels);
	for (int i = FIRE; i <= PETAL; i++) {
		paint_light(pixels, i == PETAL);
		gfx_init_texture_with_pixels(&textures[i], TILE, TILE, pixels);
	}
	free(pixels);
	return glGetError() == GL_NO_ERROR;
}

static void draw(Texture *t, float x, float y, float w, float h, float angle)
{
	float scale = config.view_height / (float)H;
	float c = cosf(angle), s = sinf(angle);
	struct gfx_vertex vertices[4];
	for (int i = 0; i < 4; i++) {
		float u = i % 2, v = i / 2;
		float dx = (u - .5f) * w, dy = (v - .5f) * h;
		vertices[i] = (struct gfx_vertex){
			(x + c * dx - s * dy) * scale, (y + s * dx + c * dy) * scale,
			0, 1, u * t->w, v * t->h
		};
	}
	gfx_render_quadrilateral(t, vertices);
}

static void draw_scene(Texture *t, int count, float time)
{
	float pan = sinf(time * .24f);
	gfx_clear();
	draw(&t[SKY], W / 2, H / 2, W, H, 0);
	draw(&t[MOUNTAINS], W / 2 + 25 * pan, H / 2, LAND, H, 0);
	for (int i = 0; i < count; i++) {
		if (i == count / 2)
			draw(&t[SHRINE], W / 2 + 92 * pan, H / 2, LAND, H, 0);
		bool petal = i % 3 == 0;
		float depth = (i + 1.f) / count;
		float phase = 19 * i + time * (1 + noise(i + 8));
		float fall = time * (24 + 84 * depth);
		float x = 53 * sinf(phase * .54f) + fmodf(1931 * noise(i + 1) + .6f * fall, W + 144) - 72;
		float y = fmodf(1044 * noise(i + 755) + fall, H + 144) - 72;
		float size = 19 + 65 * depth * depth;
		if (petal) {
			draw(&t[PETAL], x, y, size * (.64f + .38f * sinf(phase)), size, phase * .8f);
		} else {
			size *= 1 + .34f * sinf(phase);
			draw(&t[FIRE], x, H - y, size, size, 0);
		}
	}
}

// The regular event handler routes quit through the VM and game save hooks.
// A background transition invalidates the measurement, so stop immediately.
static bool interrupted(void)
{
	SDL_Event event;
	while (SDL_PollEvent(&event)) {
		switch (event.type) {
		case SDL_APP_WILLENTERBACKGROUND:
		case SDL_APP_DIDENTERBACKGROUND:
		case SDL_APP_TERMINATING:
		case SDL_RENDER_DEVICE_RESET:
		case SDL_RENDER_TARGETS_RESET:
		case SDL_QUIT:
			return true;
		case SDL_KEYDOWN:
			if (event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_AC_BACK)
				return true;
			break;
		case SDL_WINDOWEVENT:
			if (event.window.event == SDL_WINDOWEVENT_CLOSE || event.window.event == SDL_WINDOWEVENT_MINIMIZED)
				return true;
			if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)
				gfx_update_screen_scale();
			break;
		}
	}
	return !SDL_GL_GetCurrentContext();
}

// The same translucent layer is present in every scene. Overdraw adds more
// passes, while the streaming phase changes only the upload, not draw count.
struct workload {
	Texture textures[TEXTURE_COUNT];
	Color *mist;
	int side, layers, count;
};

static bool prepare_mist(struct workload *w)
{
	int pixels = w->side * w->side;
	w->mist = malloc(2 * pixels * sizeof(Color));
	if (!w->mist)
		return false;
	for (int i = 0; i < pixels; i++) {
		float x = (i % w->side) / (float)w->side;
		float y = (i / w->side) / (float)w->side;
		int a = 7 + 4 * sinf(x * 14.f + 2 * sinf(y * 9.f)) + 3 * noise(i);
		w->mist[i] = COLOR(178, 160, 232, a);
		w->mist[pixels + i] = COLOR(183, 156, 229, a);
	}
	gfx_init_texture_with_pixels(&w->textures[MIST], w->side, w->side, w->mist);
	return w->textures[MIST].handle && glGetError() == GL_NO_ERROR;
}

static void render_workload(struct workload *w, int stage, float seconds, unsigned frame)
{
	Texture *mist = &w->textures[MIST];
	if (stage == UPLOAD)
		gfx_update_texture_with_pixels(mist, w->mist + (frame % 2) * w->side * w->side);
	draw_scene(w->textures, stage == DRAW_CALLS ? w->count * 8 : w->count, seconds);
	draw(mist, W / 2, H / 2, W, H, 0);
	if (stage == OVERDRAW) {
		for (int i = 0; i < w->layers; i++)
			draw(mist, W / 2 + 24 * sinf(seconds + i), H / 2, W + 48, H, 0);
	}
}

static int64_t read_us(clockid_t clock)
{
	struct timespec t;
	if (clock_gettime(clock, &t))
		return -1;
	return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

// EXT_disjoint_timer_query is optional. Never block waiting for a result,
// reuse a pending query, or substitute CPU wall time for missing GPU samples.
enum { TIMER_SLOTS = 8, TIME_ELAPSED_EXT = 0x88bf, GPU_DISJOINT_EXT = 0x8fbb };
struct gpu_timer {
	void (*get64)(GLuint, GLenum, GLuint64 *);
	GLuint ids[TIMER_SLOTS];
	int32_t *dest[TIMER_SLOTS];
	int next;
};

static void timer_init(struct gpu_timer *timer)
{
	if (!SDL_GL_ExtensionSupported("GL_EXT_disjoint_timer_query"))
		return;
	timer->get64 = SDL_GL_GetProcAddress("glGetQueryObjectui64vEXT");
	if (!timer->get64)
		return;
	glGenQueries(TIMER_SLOTS, timer->ids);
	GLint disjoint;
	glGetIntegerv(GPU_DISJOINT_EXT, &disjoint);
	if (glGetError() != GL_NO_ERROR)
		timer->get64 = NULL;
}

static bool timer_collect(struct gpu_timer *timer, int i)
{
	GLint disjoint = 0;
	glGetIntegerv(GPU_DISJOINT_EXT, &disjoint);
	if (disjoint)
		memset(timer->dest, 0, sizeof(timer->dest));
	if (timer->dest[i]) {
		GLuint ready = 0;
		glGetQueryObjectuiv(timer->ids[i], GL_QUERY_RESULT_AVAILABLE, &ready);
		if (!ready)
			return false;
		GLuint64 ns = 0;
		timer->get64(timer->ids[i], GL_QUERY_RESULT, &ns);
		glGetIntegerv(GPU_DISJOINT_EXT, &disjoint);
		if (disjoint)
			memset(timer->dest, 0, sizeof(timer->dest));
		else if (ns >= 1000 && ns / 1000 <= INT32_MAX)
			*timer->dest[i] = ns / 1000;
		timer->dest[i] = NULL;
	}
	return true;
}

static int timer_begin(struct gpu_timer *timer)
{
	int i = timer->next;
	if (!timer->get64 || !timer_collect(timer, i))
		return -1;
	glBeginQuery(TIME_ELAPSED_EXT, timer->ids[i]);
	timer->next = (i + 1) % TIMER_SLOTS;
	return i;
}

static int measure_phase(struct workload *w, int stage, struct render_report *report,
			 struct gpu_timer *timer, void (*on_phase)(void *, int), void *userdata)
{
	const uint32_t generation = gfx_main_surface()->ctx_gen;
	int64_t first = -1, start = -1, previous = -1;
	Uint32 begin = SDL_GetTicks(), last_ok = begin;
	unsigned frame = 0;
	int retries = 0;
	if (stage == REPEAT) // Restore the exact initial layer after streaming.
		gfx_update_texture_with_pixels(&w->textures[MIST], w->mist);
	while (!interrupted()) {
		Uint32 tick = SDL_GetTicks();
		if (tick - begin > RENDER_TEST_WARMUP_MS + RENDER_TEST_DURATION_MS + 5000)
			break;
		int query = timer_begin(timer);
		int64_t cpu = read_us(CLOCK_THREAD_CPUTIME_ID);
		int64_t before = read_us(CLOCK_MONOTONIC);
		render_workload(w, stage, (tick - begin) / 1000.f, frame++);
		int64_t drawn = read_us(CLOCK_MONOTONIC);
		int64_t cpu_end = read_us(CLOCK_THREAD_CPUTIME_ID);
		if (query >= 0)
			glEndQuery(TIME_ELAPSED_EXT);
		for (int i = 0; i < TEXTURE_COUNT; i++) {
			if (!w->textures[i].handle)
				return 1;
		}
		if (glGetError() != GL_NO_ERROR)
			return 1;
		int64_t swap_start = read_us(CLOCK_MONOTONIC);
		gfx_swap();
		int64_t swap_end = read_us(CLOCK_MONOTONIC);
		if (gfx_main_surface()->ctx_gen != generation || !SDL_GL_GetCurrentContext() ||
		    before < 0 || drawn < before || swap_start < drawn || swap_end < swap_start)
			return 1;
		gfx_mark_frame_presented();
		if (!gfx_consume_frame_presented()) {
			if (SDL_GetTicks() - last_ok > 2000)
				break;
			retries++;
			SDL_Delay(8);
			continue;
		}
		last_ok = SDL_GetTicks();
#ifdef __ANDROID__
		// The actual swap-return clock excludes the following limiter sleep.
		int64_t now = gfx_android_last_swap_ns() / 1000;
#else
		int64_t now = swap_end;
#endif
		if (now <= previous || now <= 0)
			break;
		if (first < 0) {
			first = now;
			if (on_phase)
				on_phase(userdata, stage);
		}
		if (start < 0) {
			if (now - first >= RENDER_TEST_WARMUP_MS * 1000LL)
				start = now;
		} else {
			if (report->count >= RENDER_MAX_FRAMES || now - previous > INT32_MAX ||
			    drawn - before > INT32_MAX || swap_end - swap_start > INT32_MAX)
				return 1;
			int32_t *row = report->samples + report->count++ * FIELDS;
			row[PHASE] = stage;
			row[INTERVAL_US] = now - previous;
			row[DRAW_US] = drawn - before;
			row[THREAD_US] = cpu >= 0 && cpu_end >= cpu && cpu_end - cpu <= INT32_MAX
				? cpu_end - cpu : -1;
			row[SWAP_US] = swap_end - swap_start;
			row[GPU_US] = -1;
			row[RETRIES] = retries;
			if (query >= 0)
				timer->dest[query] = &row[GPU_US];
			if (now - start >= RENDER_TEST_DURATION_MS * 1000LL)
				return interrupted() || glGetError() != GL_NO_ERROR;
		}
		previous = now;
		retries = 0;
	}
	return 1;
}

int render_test_run(int height, int sprite_count, struct render_report *report,
		    void (*on_phase)(void *, int), void *userdata)
{
	if (!report || (height != 720 && height != 1080 && height != 1440)
			|| (sprite_count != 24 && sprite_count != 96 && sprite_count != 384))
		return 1;

	config.game_name = "AliceHub";
	config.game_dir = ".";
	config.view_width = height * 16 / 9;
	config.view_height = height;
	report->count = 0;
	if (gfx_init() != 0 || !SDL_GL_GetCurrentContext())
		return 1;

	struct workload w = {
		.count = sprite_count,
		.side = sprite_count == 24 ? 256 : sprite_count == 96 ? 512 : 1024,
		.layers = sprite_count == 24 ? 4 : sprite_count == 96 ? 12 : 24,
	};
	int result = 1;
	struct gpu_timer timer = {0};
	const uint32_t generation = gfx_main_surface()->ctx_gen;
	const char *renderer = (const char *)glGetString(GL_RENDERER);
	snprintf(report->renderer, sizeof(report->renderer), "%s", renderer ? renderer : "Unknown");
	// gfx_init leaves the offscreen scene target bound.
	GLint target = 0;
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
	if (target && glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
	    make_textures(w.textures) && prepare_mist(&w)) {
		timer_init(&timer);
		for (int phase = 0; phase < PHASE_COUNT; phase++) {
			result = measure_phase(&w, phase, report, &timer, on_phase, userdata);
			if (result)
				break;
		}
	}
	free(w.mist);
	if (SDL_GL_GetCurrentContext()) {
		if (timer.ids[0] && gfx_main_surface()->ctx_gen == generation) {
			// There is no next frame after the repeat phase. Poll once, outside
			// the measured window, without waiting for unfinished GPU work.
			if (!result && timer.get64) {
				for (int i = 0; i < TIMER_SLOTS; i++)
					timer_collect(&timer, (timer.next + i) % TIMER_SLOTS);
			}
			glDeleteQueries(TIMER_SLOTS, timer.ids);
		}
		for (int i = 0; i < TEXTURE_COUNT; i++)
			gfx_delete_texture(&w.textures[i]);
#ifdef __ANDROID__
		gfx_fini();
#endif
	}
	if (result)
		report->count = 0;
	return result;
}
