/*
 * gfx_video.c  SDL video init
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
/* $Id: gfx_video.c,v 1.11 2003/01/04 17:01:02 chikama Exp $ */

#include "config.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"
#ifndef __EMSCRIPTEN__
#include "../../cmake/android/frame_pacer.h"
#endif
#include "../../cmake/sdl_png_save.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <emscripten/html5.h>
#endif
#ifdef __ANDROID__
#include <dlfcn.h>
#include "../../cmake/android/frame_stats.h"
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#endif

#include "portab.h"
#include "system.h"
#include "gfx.h"
#include "gfx_video.h"
#include "gfx_private.h"
#include "xsystem35.h"
#include "xsystem35_main.h"
#include "image.h"
#ifdef __ANDROID__
#include "alicehub_bridge.h"
#include "event.h"
#include "music_cdrom.h"
#ifdef ENABLE_DEBUGGER
#include "debugger.h"
#endif
#endif
#ifdef ALICEHUB_IOS
#include "EnginePlatform.h"
#include "mixer.h"
#include "msgskip.h"
#elif defined(ALICEHUB_OHOS)
#include "mixer.h"
#include "msgskip.h"
#endif
#ifdef ALICEHUB_VITA
#include "event.h"
#endif

static SDL_Window *gfx_window;
SDL_Renderer *gfx_renderer;
SDL_Texture *gfx_texture;
SDL_Surface *main_surface; // offscreen surface
SDL_Palette *gfx_palette;
surface_t *gfx_dibinfo;
int view_w;
int view_h;
static bool gfx_fullscreen;
static bool gfx_integer_scaling;

#ifndef __EMSCRIPTEN__
#include <stdatomic.h>
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#if XSYSTEM35_SDL_VERSION == 2
typedef SDL_threadID s35_thread_id_t;
static inline s35_thread_id_t s35_current_thread_id(void) { return SDL_ThreadID(); }
static inline void s35_spin_lock(SDL_SpinLock *l) { SDL_AtomicLock(l); }
static inline void s35_spin_unlock(SDL_SpinLock *l) { SDL_AtomicUnlock(l); }
#else
typedef SDL_ThreadID s35_thread_id_t;
static inline s35_thread_id_t s35_current_thread_id(void) { return SDL_GetCurrentThreadID(); }
static inline void s35_spin_lock(SDL_SpinLock *l) { SDL_LockSpinlock(l); }
static inline void s35_spin_unlock(SDL_SpinLock *l) { SDL_UnlockSpinlock(l); }
#endif

static SDL_SpinLock s35_sc_init_spin = 0;
static atomic_int s35_sc_sync_state = 0;
static SDL_Mutex *s35_sc_mutex = NULL;
static SDL_Condition *s35_sc_cond = NULL;
static s35_thread_id_t s35_gfx_owner_thread = 0;
static bool s35_gfx_active = false;
static bool s35_sc_pending = false;
static bool s35_sc_busy = false;
static uint64_t s35_sc_next_req_id = 0;
static uint64_t s35_sc_active_req_id = 0;
static bool s35_sc_abandoned = false;
static bool s35_sc_done = false;
static bool s35_sc_ok = false;
static char s35_sc_path[PATH_MAX];

static void s35_sc_ensure_sync(void) {
	if (atomic_load_explicit(&s35_sc_sync_state, memory_order_acquire) != 0)
		return;
	s35_spin_lock(&s35_sc_init_spin);
	if (atomic_load_explicit(&s35_sc_sync_state, memory_order_relaxed) == 0) {
		if (!s35_sc_mutex)
			s35_sc_mutex = SDL_CreateMutex();
		if (!s35_sc_cond)
			s35_sc_cond = SDL_CreateCondition();
		if (s35_sc_mutex && s35_sc_cond)
			atomic_store_explicit(&s35_sc_sync_state, 1, memory_order_release);
	}
	s35_spin_unlock(&s35_sc_init_spin);
}
#endif

static void window_init(const char *render_driver);
static void makeDIB(int width, int height, int depth);

#ifdef __ANDROID__
#define EGL_DRAW_SURFACE_ENUM 0x3059

typedef void *(*pfn_eglGetCurrentDisplay_t)(void);
typedef void *(*pfn_eglGetCurrentSurface_t)(int readdraw);
typedef void *(*pfn_eglGetProcAddress_t)(const char *procname);
typedef unsigned int (*pfn_eglPresentationTimeANDROID_t)(void *dpy, void *surf, int64_t time_ns);

typedef struct APerformanceHintManager APerformanceHintManager;
typedef struct APerformanceHintSession APerformanceHintSession;
typedef APerformanceHintManager *(*pfn_adpf_get_manager_t)(void);
typedef APerformanceHintSession *(*pfn_adpf_create_session_t)(
	APerformanceHintManager *mgr, const int32_t *tids, size_t size, int64_t target_ns);
typedef int64_t (*pfn_adpf_get_pref_rate_t)(APerformanceHintManager *mgr);
typedef int (*pfn_adpf_report_work_t)(APerformanceHintSession *sess, int64_t actual_ns);
typedef void (*pfn_adpf_close_session_t)(APerformanceHintSession *sess);

static void *s_lib_egl = NULL;
static void *s_lib_android = NULL;
static pfn_eglGetCurrentDisplay_t s_pfn_egl_cur_dpy = NULL;
static pfn_eglGetCurrentSurface_t s_pfn_egl_cur_surf = NULL;
static pfn_eglPresentationTimeANDROID_t s_pfn_egl_pres_time = NULL;

static APerformanceHintSession *s_adpf_session = NULL;
static pfn_adpf_get_manager_t s_pfn_adpf_get_mgr = NULL;
static pfn_adpf_create_session_t s_pfn_adpf_create = NULL;
static pfn_adpf_get_pref_rate_t s_pfn_adpf_get_rate = NULL;
static pfn_adpf_report_work_t s_pfn_adpf_report = NULL;
static pfn_adpf_close_session_t s_pfn_adpf_close = NULL;
static int64_t s_adpf_min_interval_ns = 16000000LL;
static int64_t s_last_adpf_report_ns = 0;

static struct android_frame_pacer s_pacer;
static int s_refresh_hz;
static int64_t s_refresh_check_ns;
static struct android_frame_pacer s_idle_pacer;
static bool s_vsync = true;
static int64_t s_work_start_ns = 0;
static int64_t s_frame_sleep_ns = 0;
static int64_t s_work_cputime_start_ns = 0;
static bool s_android_in_background = false;
static bool s_adpf_needs_focus_refresh = false;
static unsigned long s_current_timerslack_ns = 0;
static uint32_t s_consecutive_idle_waits = 0;

static pthread_mutex_t s_idle_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_idle_cond;
static bool s_idle_cond_ready = false;
static bool s_idle_cond_monotonic = false;
static bool s_idle_wake_pending = false;
static bool s_idle_event_watch_registered = false;

static void android_set_timerslack_ns(unsigned long ns) {
	if (ns == 0 || s_current_timerslack_ns == ns)
		return;
	if (prctl(PR_SET_TIMERSLACK, ns, 0, 0, 0) == 0)
		s_current_timerslack_ns = ns;
}

static void android_idle_sync_init_locked(void) {
	if (s_idle_cond_ready)
		return;
	pthread_condattr_t attr;
	if (pthread_condattr_init(&attr) == 0) {
#if defined(__ANDROID__) || defined(__linux__)
		if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0) {
			if (pthread_cond_init(&s_idle_cond, &attr) == 0) {
				s_idle_cond_monotonic = true;
				s_idle_cond_ready = true;
			}
		}
#endif
		pthread_condattr_destroy(&attr);
	}
	if (!s_idle_cond_ready) {
		if (pthread_cond_init(&s_idle_cond, NULL) == 0) {
			s_idle_cond_monotonic = false;
			s_idle_cond_ready = true;
		}
	}
}

void gfx_android_wake_idle(void) {
	pthread_mutex_lock(&s_idle_mutex);
	s_idle_wake_pending = true;
	if (s_idle_cond_ready)
		pthread_cond_broadcast(&s_idle_cond);
	pthread_mutex_unlock(&s_idle_mutex);
}

#if XSYSTEM35_SDL_VERSION == 2
static int SDLCALL android_idle_event_watch(void *userdata, SDL_Event *event) {
	(void)userdata;
	(void)event;
	gfx_android_wake_idle();
	return 1;
}
#define s35_del_event_watch SDL_DelEventWatch
#else
static bool SDLCALL android_idle_event_watch(void *userdata, SDL_Event *event) {
	(void)userdata;
	(void)event;
	gfx_android_wake_idle();
	return true;
}
#define s35_del_event_watch SDL_RemoveEventWatch
#endif

static void android_idle_wait_cond_ms(uint32_t max_ms) {
	if (max_ms == 0)
		return;
	pthread_mutex_lock(&s_idle_mutex);
	android_idle_sync_init_locked();
	if (s_idle_wake_pending) {
		s_idle_wake_pending = false;
		pthread_mutex_unlock(&s_idle_mutex);
		return;
	}
	if (!s_idle_cond_ready) {
		pthread_mutex_unlock(&s_idle_mutex);
		SDL_Delay(max_ms);
		return;
	}
	struct timespec ts;
	clockid_t clk = s_idle_cond_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME;
	if (clock_gettime(clk, &ts) == 0) {
		uint64_t nsec = (uint64_t)ts.tv_nsec + (uint64_t)(max_ms % 1000u) * 1000000ULL;
		ts.tv_sec += (time_t)(max_ms / 1000u) + (time_t)(nsec / 1000000000ULL);
		ts.tv_nsec = (long)(nsec % 1000000000ULL);
		while (!s_idle_wake_pending) {
			int rc = pthread_cond_timedwait(&s_idle_cond, &s_idle_mutex, &ts);
			if (rc == ETIMEDOUT || (rc != 0 && rc != EINTR))
				break;
		}
	}
	s_idle_wake_pending = false;
	pthread_mutex_unlock(&s_idle_mutex);
}

static inline int64_t android_thread_cputime_ns(void) {
	struct timespec ts;
	if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) != 0)
		return 0;
	return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

static void android_apply_render_thread_sched(void) {
	/* THREAD_PRIORITY_URGENT_DISPLAY (-8) + 50us timer slack for accurate pacing */
	setpriority(PRIO_PROCESS, 0, -8);
	s_current_timerslack_ns = 0;
	android_set_timerslack_ns(50000UL);
}

static void android_apply_vsync(void) {
#if XSYSTEM35_SDL_VERSION == 2 && SDL_VERSION_ATLEAST(2, 0, 18)
	if (gfx_renderer)
		SDL_RenderSetVSync(gfx_renderer, s_vsync ? 1 : 0);
#endif
}

static void android_reset_pacer_timestamps(void) {
	s_pacer.last_end_ns = 0;
	s_refresh_check_ns = 0;
	frame_stats_reset();
	s_idle_pacer.last_end_ns = 0;
	s_work_start_ns = 0;
	s_frame_sleep_ns = 0;
	s_work_cputime_start_ns = 0;
	s_consecutive_idle_waits = 0;
}

static void android_adpf_close_session(void) {
	if (s_adpf_session && s_pfn_adpf_close) {
		s_pfn_adpf_close(s_adpf_session);
		s_adpf_session = NULL;
	}
	s_last_adpf_report_ns = 0;
}

static void android_adpf_open_session(void) {
	if (!s_pfn_adpf_get_mgr || !s_pfn_adpf_create || !s_pfn_adpf_report)
		return;
	android_adpf_close_session();
	APerformanceHintManager *mgr = s_pfn_adpf_get_mgr();
	if (!mgr)
		return;
	if (s_pfn_adpf_get_rate) {
		int64_t rate = s_pfn_adpf_get_rate(mgr);
		if (rate > s_adpf_min_interval_ns && rate <= 250000000LL)
			s_adpf_min_interval_ns = rate;
	}
	int32_t tid = (int32_t)gettid();
	s_adpf_session = s_pfn_adpf_create(mgr, &tid, 1, s_pacer.period_ns * 3 / 4);
}

static void android_perf_pacing_init(void) {
	frame_pacer_init(&s_pacer, SDL_getenv("ALICEHUB_TARGET_FPS"));
	// Polling a static screen should not speed up game logic on a high-refresh panel.
	frame_pacer_init(&s_idle_pacer, "60");
	android_apply_vsync();
	android_reset_pacer_timestamps();
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
	SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO, "1");
	android_apply_render_thread_sched();

	pthread_mutex_lock(&s_idle_mutex);
	android_idle_sync_init_locked();
	s_idle_wake_pending = false;
	pthread_mutex_unlock(&s_idle_mutex);
	if (!s_idle_event_watch_registered) {
		SDL_AddEventWatch(android_idle_event_watch, NULL);
		s_idle_event_watch_registered = true;
	}

	if (!s_lib_egl)
		s_lib_egl = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL);
	if (s_lib_egl) {
		s_pfn_egl_cur_dpy = (pfn_eglGetCurrentDisplay_t)dlsym(s_lib_egl, "eglGetCurrentDisplay");
		s_pfn_egl_cur_surf = (pfn_eglGetCurrentSurface_t)dlsym(s_lib_egl, "eglGetCurrentSurface");
		pfn_eglGetProcAddress_t get_proc =
			(pfn_eglGetProcAddress_t)dlsym(s_lib_egl, "eglGetProcAddress");
		if (get_proc)
			s_pfn_egl_pres_time = (pfn_eglPresentationTimeANDROID_t)get_proc("eglPresentationTimeANDROID");
		if (!s_pfn_egl_pres_time)
			s_pfn_egl_pres_time = (pfn_eglPresentationTimeANDROID_t)dlsym(s_lib_egl, "eglPresentationTimeANDROID");
	}

	if (!s_lib_android)
		s_lib_android = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
	if (s_lib_android) {
		s_pfn_adpf_get_mgr = (pfn_adpf_get_manager_t)dlsym(s_lib_android, "APerformanceHint_getManager");
		s_pfn_adpf_create = (pfn_adpf_create_session_t)dlsym(s_lib_android, "APerformanceHint_createSession");
		s_pfn_adpf_get_rate = (pfn_adpf_get_pref_rate_t)dlsym(s_lib_android, "APerformanceHint_getPreferredUpdateRateNanos");
		s_pfn_adpf_report = (pfn_adpf_report_work_t)dlsym(s_lib_android, "APerformanceHint_reportActualWorkDuration");
		s_pfn_adpf_close = (pfn_adpf_close_session_t)dlsym(s_lib_android, "APerformanceHint_closeSession");
		android_adpf_open_session();
	}
}

static void android_perf_pacing_fini(void) {
	if (s_idle_event_watch_registered) {
		s35_del_event_watch(android_idle_event_watch, NULL);
		s_idle_event_watch_registered = false;
	}
	gfx_android_wake_idle();
	android_adpf_close_session();
	android_reset_pacer_timestamps();
}
#else
void gfx_android_wake_idle(void) {
}

void gfx_android_wait_translating(uint32_t max_ms) {
	SDL_Delay(max_ms);
}

#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
static struct android_frame_pacer s_desktop_pacer;
static bool s_desktop_pacer_active = false;
static bool s_desktop_vsync = true;

static void desktop_perf_pacing_init(void) {
	const char *target_fps = SDL_getenv("ALICEHUB_TARGET_FPS");
	s_desktop_pacer_active = (target_fps && target_fps[0] != '\0');
	if (s_desktop_pacer_active)
		frame_pacer_init(&s_desktop_pacer, target_fps);
}
#endif

void gfx_desktop_on_pre_swap(void) {
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
	if (s_desktop_pacer_active)
		frame_pacer_before_swap(&s_desktop_pacer, s_desktop_vsync);
#endif
}

void gfx_desktop_post_present_wait(void) {
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
	if (s_desktop_pacer_active)
		frame_pacer_after_swap(&s_desktop_pacer, s_desktop_vsync, android_monotonic_ns());
#endif
}
#endif

void gfx_reset_frame_pacer(void) {
#ifdef __ANDROID__
	android_reset_pacer_timestamps();
	android_apply_vsync();
	android_apply_render_thread_sched();
	if (!s_android_in_background && !s_adpf_session)
		android_adpf_open_session();
#elif !defined(__EMSCRIPTEN__)
	s_desktop_pacer.last_end_ns = 0;
#endif
}

void gfx_android_on_background(void) {
#ifdef __ANDROID__
	s_android_in_background = true;
	s_adpf_needs_focus_refresh = true;
	android_set_timerslack_ns(10000000UL);
	android_adpf_close_session();
	android_reset_pacer_timestamps();
	gfx_android_wake_idle();
#endif
}

void gfx_android_on_foreground(void) {
#ifdef __ANDROID__
	bool should_reopen = s_android_in_background || !s_adpf_session || s_adpf_needs_focus_refresh;
	s_android_in_background = false;
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
	android_apply_vsync();
	android_apply_render_thread_sched();
	if (should_reopen) {
		android_adpf_open_session();
		s_adpf_needs_focus_refresh = false;
	}
	android_reset_pacer_timestamps();
#endif
}

void gfx_android_delay(Uint32 ms) {
#ifdef __ANDROID__
	int64_t t0 = android_monotonic_ns();
	SDL_Delay(ms);
	int64_t t1 = android_monotonic_ns();
	if (t0 > 0 && t1 > t0)
		s_frame_sleep_ns += (t1 - t0);
#else
	SDL_Delay(ms);
#endif
}

#ifdef __ANDROID__
static void android_report_work(void) {
	int64_t work_end_ns = android_monotonic_ns();
	if (!s_android_in_background && s_adpf_session && s_pfn_adpf_report &&
	    s_work_start_ns > 0 && work_end_ns > s_work_start_ns) {
		int64_t wall_elapsed_ns = work_end_ns - s_work_start_ns;
		int64_t actual_ns = (wall_elapsed_ns > s_frame_sleep_ns)
			? (wall_elapsed_ns - s_frame_sleep_ns) : 0;
		int64_t cputime_now_ns = android_thread_cputime_ns();
		if (s_work_cputime_start_ns > 0 && cputime_now_ns >= s_work_cputime_start_ns) {
			int64_t cpu_active_ns = cputime_now_ns - s_work_cputime_start_ns;
			int64_t cap_ns = cpu_active_ns + 4500000LL;
			if (actual_ns > cap_ns)
				actual_ns = cap_ns;
		}
		if (actual_ns < 500000LL)
			actual_ns = 500000LL;
		else if (actual_ns > s_pacer.period_ns * 2)
			actual_ns = s_pacer.period_ns * 2;
		if (actual_ns >= s_pacer.period_ns * 5 / 8 ||
		    (work_end_ns - s_last_adpf_report_ns) >= s_adpf_min_interval_ns) {
			s_pfn_adpf_report(s_adpf_session, actual_ns);
			s_last_adpf_report_ns = work_end_ns;
		}
	}
	s_frame_sleep_ns = 0;
}

void gfx_android_on_pre_swap(void) {
	android_report_work();
	frame_pacer_before_swap(&s_pacer, s_vsync);
	if (!s_vsync || !s_pacer.last_end_ns ||
	    !s_pfn_egl_pres_time || !s_pfn_egl_cur_dpy || !s_pfn_egl_cur_surf)
		return;
	int64_t now_ns = android_monotonic_ns();
	if (!s_refresh_check_ns || now_ns - s_refresh_check_ns >= 2000000000LL) {
		SDL_DisplayMode dm;
		s_refresh_hz = gfx_window && sdl_GetCurrentDisplayMode(&dm) ? dm.refresh_rate : 0;
		s_refresh_check_ns = now_ns;
	}
	int64_t present_ns = frame_pacer_presentation(&s_pacer, s_refresh_hz, now_ns);
	if (present_ns) {
		void *dpy = s_pfn_egl_cur_dpy();
		void *surf = dpy ? s_pfn_egl_cur_surf(EGL_DRAW_SURFACE_ENUM) : NULL;
		if (dpy && surf)
			s_pfn_egl_pres_time(dpy, surf, present_ns);
	}
}

void gfx_android_post_present_wait(void) {
	s_consecutive_idle_waits = 0;
	if (!s_android_in_background)
		android_set_timerslack_ns(50000UL);
	int64_t after_swap_ns = android_monotonic_ns();
	frame_stats_record(after_swap_ns);
	s_work_start_ns = frame_pacer_after_swap(&s_pacer, s_vsync, after_swap_ns);
	s_idle_pacer.last_end_ns = s_vsync ? s_pacer.last_end_ns : after_swap_ns;
	s_work_cputime_start_ns = android_thread_cputime_ns();
	s_frame_sleep_ns = 0;
}

void gfx_android_wait_translating(uint32_t max_ms) {
	int64_t t0 = android_monotonic_ns();
	android_idle_wait_cond_ms(max_ms);
	int64_t t1 = android_monotonic_ns();
	if (t0 > 0 && t1 > t0)
		s_frame_sleep_ns += (t1 - t0);
}

void gfx_android_wait_idle(void) {
	int64_t now_ns = android_monotonic_ns();
	if (s_consecutive_idle_waits < 1000u)
		s_consecutive_idle_waits++;
	bool can_deep_idle =
		s_consecutive_idle_waits >= 4 &&
		(!nact || !nact->is_va_animation) &&
		!muscd_is_fading() &&
		!event_has_pending_touch_timers() &&
		!alicehub_has_active_continuous_input() &&
		!msg_hasPendingAsyncInjectSwap()
#ifndef __EMSCRIPTEN__
		&& !__atomic_load_n(&s35_sc_pending, __ATOMIC_ACQUIRE)
#endif
#ifdef ENABLE_DEBUGGER
		&& !dbg_trapped()
#endif
		;
	if (!can_deep_idle) {
		if (!s_android_in_background)
			android_set_timerslack_ns(50000UL);
		int64_t end_ns = frame_pacer_wait(&s_idle_pacer, now_ns);
		if (end_ns > now_ns)
			s_frame_sleep_ns += end_ns - now_ns;
		return;
	}
	if (!s_android_in_background)
		android_set_timerslack_ns(4000000UL);
	android_idle_wait_cond_ms(50);
	int64_t end_ns = android_monotonic_ns();
	if (end_ns > now_ns)
		s_frame_sleep_ns += end_ns - now_ns;
	s_idle_pacer.last_end_ns = 0;
}
#endif

int gfx_Initialize(const char *render_driver) {
	window_init(render_driver);
	
	/* offscreen Pixmap */
	makeDIB(SYS35_DEFAULT_WIDTH, SYS35_DEFAULT_HEIGHT, SYS35_DEFAULT_DEPTH);

	gfx_setViewSize(SYS35_DEFAULT_WIDTH, SYS35_DEFAULT_HEIGHT);

#ifdef __EMSCRIPTEN__
	// Prevent SDL from calling emscripten_exit_fullscreen on visibilitychange
	emscripten_set_visibilitychange_callback(NULL, 0, NULL);
#endif
#ifdef __ANDROID__
	android_perf_pacing_init();
#elif !defined(__EMSCRIPTEN__)
	desktop_perf_pacing_init();
#endif
#ifndef __EMSCRIPTEN__
	s35_sc_ensure_sync();
	if (atomic_load_explicit(&s35_sc_sync_state, memory_order_acquire) != 0) {
		SDL_LockMutex(s35_sc_mutex);
		s35_gfx_owner_thread = s35_current_thread_id();
		s35_gfx_active = true;
		SDL_UnlockMutex(s35_sc_mutex);
	}
#endif

	return 0;
}

void gfx_Remove(void) {
	gfx_cancelPendingScreenshot();
	gfx_resetDrawState();
#ifdef ALICEHUB_IOS
	alicehub_ios_set_background_hook(NULL);
	alicehub_ios_set_audio_retry_hook(NULL);
	alicehub_ios_set_quit_hook(NULL);
#endif
#ifdef __ANDROID__
	android_perf_pacing_fini();
#endif
	if (gfx_dibinfo) {
		free(gfx_dibinfo->alpha);
		free(gfx_dibinfo);
		gfx_dibinfo = NULL;
	}
	if (gfx_palette)
		SDL_DestroyPalette(gfx_palette);
	if (main_surface)
		SDL_DestroySurface(main_surface);
#ifdef ALICEHUB_VITA
	gfx_vita_invalidateCursor();
#endif
	if (gfx_renderer) {
		SDL_DestroyRenderer(gfx_renderer);
		gfx_renderer = NULL;
	}
	if (gfx_window) {
		SDL_DestroyWindow(gfx_window);
		gfx_window = NULL;
	}
	SDL_Quit();
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	gfx_texture = NULL;
	gfx_palette = NULL;
	main_surface = NULL;
	gfx_renderer = NULL;
	gfx_window = NULL;
	view_w = 0;
	view_h = 0;
	gfx_integer_scaling = gfx_fullscreen = false;
#endif
}

/* name is UTF-8 */
#ifdef __EMSCRIPTEN__
EM_JS(void, gfx_setWindowTitle, (char *name), {
	xsystem35.shell.setWindowTitle(UTF8ToString(name));
});
#else
void gfx_setWindowTitle(char *name) {
	SDL_SetWindowTitle(gfx_window, name);
}
#endif

#ifdef ALICEHUB_IOS
static void ios_background_changed(SDL_bool backgrounded) {
	if (backgrounded) {
		SDL_RenderFlush(gfx_renderer);
		msgskip_syncFile();
	}
	mixer_pause_all(backgrounded);
	if (!backgrounded)
		mixer_retry_audio_device();
}

static void ios_quit_game(void) {
	xsystem35_clear_virtual_inputs();
	xsystem35_modifier_apply_action("sys35_quit_game");
}
#elif defined(ALICEHUB_OHOS)
void gfx_ohos_on_background(void) {
	if (gfx_renderer)
		SDL_RenderFlush(gfx_renderer);
}

__attribute__((visibility("default")))
void xsystem35_notify_background(bool backgrounded) {
	SDL_Event ev;
	memset(&ev, 0, sizeof(ev));
	ev.type = backgrounded ? SDL_EVENT_WILL_ENTER_BACKGROUND : SDL_EVENT_DID_ENTER_FOREGROUND;
	SDL_PushEvent(&ev);
}
#endif

static void window_init(const char *render_driver) {
	if (render_driver)
		SDL_SetHint(SDL_HINT_RENDER_DRIVER, render_driver);
#ifdef __vita__
	else
		SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm");
#endif
	SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#if XSYSTEM35_SDL_VERSION == 2
	SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");
#endif
#ifdef ALICEHUB_OHOS
	SDL_SetMainReady();
	SDL_SetHint("SDL_OPENGL_FORCE_SRGB_FRAMEBUFFER", "skip");
#endif

	if (SDL_Init(SDL_INIT_VIDEO) < 0) {
		SYSERROR("SDL_Init(SDL_INIT_VIDEO) failed: %s", SDL_GetError());
	}
	
#ifdef __EMSCRIPTEN__
	// Stop SDL from calling emscripten_sleep() in functions that are called
	// indirectly, which does not work with ASYNCIFY_IGNORE_INDIRECT=1. For
	// details, see https://github.com/emscripten-core/emscripten/issues/10746.
	SDL_SetHint(SDL_HINT_EMSCRIPTEN_ASYNCIFY, "0");

	const char *title = NULL;  // Don't let SDL change document.title.
#else
	const char title[] = "XSystem35 Version " VERSION;
#endif

#ifdef __EMSCRIPTEN__
	// Web Player manages canvas layout via ResizeObserver; omitting SDL_WINDOW_RESIZABLE
	// prevents SDL's Emscripten resize handler from shrinking the drawing buffer to CSS pixels
	// on high-DPI mobile viewports.
	Uint32 flags = 0;
#else
	Uint32 flags = SDL_WINDOW_RESIZABLE;
#endif
#ifdef ALICEHUB_IOS
	SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	flags |= SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI;
#elif defined(ALICEHUB_OHOS)
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	flags |= SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI;
#endif
#if defined(__SWITCH__) || defined(__vita__)
	flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif
#ifdef __ANDROID__
	SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
	SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE_PAUSEAUDIO, "1");
	s_vsync = frame_pacer_vsync(SDL_getenv("ALICEHUB_FORCE_VSYNC"), true);
	SDL_SetHint(SDL_HINT_RENDER_VSYNC, s_vsync ? "1" : "0");
	SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
	// SDL3 hides the system bars only for a fullscreen window.
	flags |= SDL_WINDOW_FULLSCREEN;
#elif !defined(__EMSCRIPTEN__)
	{
		const char *vsync_env = SDL_getenv("ALICEHUB_FORCE_VSYNC");
		s_desktop_vsync = frame_pacer_vsync(vsync_env, false);
		if (vsync_env && vsync_env[0])
			SDL_SetHint(SDL_HINT_RENDER_VSYNC, s_desktop_vsync ? "1" : "0");
	}
#endif

	gfx_window = sdl_CreateWindow(
		title, SYS35_DEFAULT_WIDTH, SYS35_DEFAULT_HEIGHT, flags);
	if (!gfx_window) {
		SYSERROR("SDL_CreateWindow failed: %s", SDL_GetError());
	}
#if XSYSTEM35_SDL_VERSION == 2
#ifdef __ANDROID__
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
#endif
#endif
	gfx_renderer = sdl_CreateRenderer(gfx_window);
	if (!gfx_renderer) {
		SYSERROR("SDL_CreateRenderer failed: %s", SDL_GetError());
	}
#ifdef ALICEHUB_IOS
	alicehub_ios_set_background_hook(ios_background_changed);
	alicehub_ios_set_audio_retry_hook(mixer_retry_audio_device);
	alicehub_ios_set_quit_hook(ios_quit_game);
	alicehub_ios_prepare_window(gfx_window);
#endif
#if XSYSTEM35_SDL_VERSION == 3
#ifdef __ANDROID__
	SDL_SetDefaultTextureScaleMode(gfx_renderer, SDL_SCALEMODE_LINEAR);
#else
	SDL_SetDefaultTextureScaleMode(gfx_renderer, SDL_SCALEMODE_NEAREST);
#endif
#endif
	SDL_SetRenderDrawColor(gfx_renderer, 0, 0, 0, SDL_ALPHA_OPAQUE);
	gfx_palette = SDL_CreatePalette(256);
}

static void makeDIB(int width, int height, int depth) {
	
	if (main_surface) {
		SDL_DestroySurface(main_surface);
	}

	uint32_t format = 0;
	switch (depth) {
	case 8:
		format = SDL_PIXELFORMAT_INDEX8;
		break;
	case 16:
		format = SDL_PIXELFORMAT_RGB565;
		break;
	case 24:
		format = SDL_PIXELFORMAT_XRGB8888;
		// Graphic routines in modules/ assume 4 bytes/pixel mode for 24-bit surfaces.
		break;
	default:
		SYSERROR("invalid pixel depth %d", depth);
	}

	main_surface = sdl_CreateSurface(width, height, format);
	
	if (sdl_SurfaceBitsPerPixel(main_surface) == 8) {
		SDL_SetSurfacePalette(main_surface, gfx_palette);
	}

	if (gfx_dibinfo) {
		free(gfx_dibinfo);
	}
	
	gfx_dibinfo = calloc(1, sizeof(surface_t));
	gfx_dibinfo->width  = width;
	gfx_dibinfo->height = height;
	gfx_dibinfo->alpha  = NULL;
	gfx_dibinfo->sdl_surface = main_surface;
	
	image_setdepth(sdl_SurfaceBitsPerPixel(main_surface));
}

/* offscreen の設定 */
void gfx_setWorldSize(int width, int height, int depth) {
	makeDIB(width, height, depth);
	SDL_FillSurfaceRect(main_surface, NULL, 0);
}

void gfx_getViewSize(int *width, int *height) {
	if (width)
		*width = view_w;
	if (height)
		*height = view_h;
}

SDL_Window *gfx_getWindow(void) {
	return gfx_window;
}

static SDL_Point view_to_window_point(int x, int y) {
	SDL_Point point;
	sdl_RenderCoordinatesToWindow(gfx_renderer, x, y, &point.x, &point.y);
	return point;
}

void gfx_warpMouse(int x, int y) {
#ifdef ALICEHUB_VITA
	event_set_mouse_internal_location(x, y);
#endif
	SDL_Point point = view_to_window_point(x, y);
	SDL_WarpMouseInWindow(gfx_window, point.x, point.y);
}

SDL_Rect gfx_viewToWindowRect(SDL_Rect rect) {
	SDL_Point tl = view_to_window_point(rect.x, rect.y);
	SDL_Point br = view_to_window_point(rect.x + rect.w, rect.y + rect.h);
	return (SDL_Rect){tl.x, tl.y, br.x - tl.x, br.y - tl.y};
}

void gfx_convertEventCoordinates(SDL_Event *e) {
#if XSYSTEM35_SDL_VERSION == 2
	// The renderer of SDL2 converts the coordinates in events.
	(void)e;
#else
	SDL_ConvertEventToRenderCoordinates(gfx_renderer, e);
	switch (e->type) {
	case SDL_EVENT_FINGER_DOWN:
	case SDL_EVENT_FINGER_UP:
	case SDL_EVENT_FINGER_MOTION:
		e->tfinger.x = SDL_clamp(e->tfinger.x / view_w, 0.0f, 1.0f);
		e->tfinger.y = SDL_clamp(e->tfinger.y / view_h, 0.0f, 1.0f);
		break;
	}
#endif
}

/*  DIBの取得 */
surface_t *gfx_getDIB(void) {
	return gfx_dibinfo;
}

SDL_Surface *gfx_createSurfaceView(SDL_Surface *sf, int x, int y, int w, int h) {
	uint8_t *pixels = sf->pixels;
	pixels += y * sf->pitch + x * sdl_SurfaceBytesPerPixel(sf);
	SDL_Surface *view = sdl_CreateSurfaceFrom(w, h, sdl_SurfaceFormat(sf), pixels, sf->pitch);
	if (SDL_GetSurfacePalette(sf))
		SDL_SetSurfacePalette(view, SDL_GetSurfacePalette(sf));
	return view;
}

void gfx_setFullscreen(bool on) {
#if !defined(__EMSCRIPTEN__) && !defined(__ANDROID__) && !defined(ALICEHUB_IOS) && !defined(__SWITCH__) && !defined(ALICEHUB_OHOS) && !defined(__vita__)
	if (on == gfx_fullscreen)
		return;
	sdl_SetWindowFullscreen(gfx_window, on);
	gfx_fullscreen = on;
#endif
}

bool gfx_isFullscreen(void) {
	return gfx_fullscreen;
}

void gfx_raiseWindow(void) {
	SDL_RaiseWindow(gfx_window);
}

void gfx_setViewSize(int w, int h) {
	if (w == view_w && h == view_h) return;

	view_w = w;
	view_h = h;

#if !defined(__ANDROID__) && !defined(ALICEHUB_IOS) && !defined(__SWITCH__) && !defined(ALICEHUB_OHOS) && !defined(__vita__)
	sdl_SetWindowContentSize(gfx_window, w, h);
#endif
	sdl_SetRenderLogicalPresentation(gfx_renderer, w, h, gfx_integer_scaling);
	if (gfx_texture)
		SDL_DestroyTexture(gfx_texture);
	gfx_texture = SDL_CreateTexture(
		gfx_renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
	gfx_invalidateStaging();

#ifdef __EMSCRIPTEN__
	EM_ASM( xsystem35.shell.windowSizeChanged(); );
#endif
}

void gfx_handleRenderReset(void) {
	if (!gfx_renderer || view_w <= 0 || view_h <= 0)
		return;
	sdl_SetRenderLogicalPresentation(gfx_renderer, view_w, view_h, gfx_integer_scaling);
	if (gfx_texture) {
		SDL_DestroyTexture(gfx_texture);
		gfx_texture = NULL;
	}
#ifdef ALICEHUB_VITA
	gfx_vita_invalidateCursor();
#endif
	gfx_texture = SDL_CreateTexture(
		gfx_renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, view_w, view_h);
	gfx_invalidateStaging();
	if (gfx_texture && main_surface && nact->ags.view_area.w > 0 && nact->ags.view_area.h > 0) {
		gfx_updateAll(&nact->ags.view_area);
	} else {
		gfx_requestRedraw();
	}
}

void gfx_setIntegerScaling(bool enable) {
	gfx_integer_scaling = enable;
	sdl_SetRenderLogicalPresentation(gfx_renderer, view_w, view_h, enable);
}

bool EMSCRIPTEN_KEEPALIVE save_screenshot(const char* path) {
	if (!path || !path[0] || !main_surface || !nact)
		return false;
	SDL_Rect *r = &nact->ags.view_area;
	if (r->w <= 0 || r->h <= 0 ||
	    r->x < 0 || r->y < 0 ||
	    r->x + r->w > main_surface->w || r->y + r->h > main_surface->h)
		return false;
	SDL_Surface *view = gfx_createSurfaceView(main_surface, r->x, r->y, r->w, r->h);
	if (!view)
		return false;
	bool ok = alicehub_path_has_bmp_suffix(path)
		? sdl_SaveBMP(view, path)
		: alicehub_save_sdl_surface_png(view, path);
	SDL_DestroySurface(view);
	return ok;
}

void gfx_servicePendingScreenshot(void) {
#ifndef __EMSCRIPTEN__
	if (!__atomic_load_n(&s35_sc_pending, __ATOMIC_ACQUIRE))
		return;
	if (atomic_load_explicit(&s35_sc_sync_state, memory_order_acquire) == 0) {
		__atomic_store_n(&s35_sc_pending, false, __ATOMIC_RELEASE);
		return;
	}
	char path[PATH_MAX];
	SDL_LockMutex(s35_sc_mutex);
	if (!__atomic_exchange_n(&s35_sc_pending, false, __ATOMIC_ACQ_REL)) {
		SDL_UnlockMutex(s35_sc_mutex);
		return;
	}
	uint64_t req_id = s35_sc_active_req_id;
	snprintf(path, sizeof(path), "%s", s35_sc_path);
	SDL_UnlockMutex(s35_sc_mutex);

	bool ok = save_screenshot(path);

	SDL_LockMutex(s35_sc_mutex);
	if (s35_sc_active_req_id == req_id) {
		if (s35_sc_abandoned) {
			/* Caller already timed out; discard stale completion and release slot. */
			s35_sc_abandoned = false;
			s35_sc_busy = false;
		} else {
			s35_sc_ok = ok;
			s35_sc_done = true;
		}
		SDL_SignalCondition(s35_sc_cond);
	}
	SDL_UnlockMutex(s35_sc_mutex);
#endif
}

void gfx_cancelPendingScreenshot(void) {
#ifndef __EMSCRIPTEN__
	if (atomic_load_explicit(&s35_sc_sync_state, memory_order_acquire) == 0) {
		__atomic_store_n(&s35_sc_pending, false, __ATOMIC_RELEASE);
		return;
	}
	SDL_LockMutex(s35_sc_mutex);
	s35_gfx_active = false;
	s35_gfx_owner_thread = 0;
	__atomic_store_n(&s35_sc_pending, false, __ATOMIC_RELEASE);
	if (s35_sc_busy && !s35_sc_done) {
		if (s35_sc_abandoned) {
			s35_sc_abandoned = false;
			s35_sc_busy = false;
		} else {
			s35_sc_ok = false;
			s35_sc_done = true;
		}
		SDL_SignalCondition(s35_sc_cond);
	}
	SDL_UnlockMutex(s35_sc_mutex);
#endif
}

bool xsystem35_save_screenshot(const char *path) {
	if (!path || !path[0])
		return false;
#ifdef __EMSCRIPTEN__
	return save_screenshot(path);
#else
	if (strlen(path) >= sizeof(s35_sc_path))
		return false;
	s35_sc_ensure_sync();
	if (atomic_load_explicit(&s35_sc_sync_state, memory_order_acquire) == 0)
		return false;

	SDL_LockMutex(s35_sc_mutex);
	if (!s35_gfx_active) {
		SDL_UnlockMutex(s35_sc_mutex);
		return false;
	}
	if (s35_gfx_owner_thread != 0 && s35_current_thread_id() == s35_gfx_owner_thread) {
		SDL_UnlockMutex(s35_sc_mutex);
		return save_screenshot(path);
	}
	if (s35_sc_busy) {
		SDL_UnlockMutex(s35_sc_mutex);
		return false;
	}
	uint64_t my_req_id = ++s35_sc_next_req_id;
	s35_sc_busy = true;
	s35_sc_active_req_id = my_req_id;
	s35_sc_abandoned = false;
	s35_sc_done = false;
	s35_sc_ok = false;
	snprintf(s35_sc_path, sizeof(s35_sc_path), "%s", path);
	__atomic_store_n(&s35_sc_pending, true, __ATOMIC_RELEASE);
	gfx_android_wake_idle();

	Uint32 start = SDL_GetTicks();
	while (!s35_sc_done) {
		Uint32 elapsed = SDL_GetTicks() - start;
		if (elapsed >= 5000u) {
			if (__atomic_exchange_n(&s35_sc_pending, false, __ATOMIC_ACQ_REL)) {
				s35_sc_busy = false;
				SDL_UnlockMutex(s35_sc_mutex);
				return false;
			}
			Uint32 ext_start = SDL_GetTicks();
			while (!s35_sc_done) {
				Uint32 ext_elapsed = SDL_GetTicks() - ext_start;
				if (ext_elapsed >= 5000u)
					break;
				SDL_WaitConditionTimeout(s35_sc_cond, s35_sc_mutex, (Sint32)(5000u - ext_elapsed));
			}
			break;
		}
		SDL_WaitConditionTimeout(s35_sc_cond, s35_sc_mutex, (Sint32)(5000u - elapsed));
	}

	if (!s35_sc_done || s35_sc_active_req_id != my_req_id) {
		/* Render thread is still saving this screenshot; keep s35_sc_busy=true until it completes. */
		if (s35_sc_active_req_id == my_req_id)
			s35_sc_abandoned = true;
		SDL_UnlockMutex(s35_sc_mutex);
		return false;
	}

	bool ok = s35_sc_ok;
	s35_sc_busy = false;
	SDL_UnlockMutex(s35_sc_mutex);
	return ok;
#endif
}
