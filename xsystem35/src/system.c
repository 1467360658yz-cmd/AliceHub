/*
 * Copyright (C) 2025 kichikuou <KichikuouChrome@gmail.com>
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

#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifndef __EMSCRIPTEN__
#include <pthread.h>
#endif
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
#include <fcntl.h>
#include <unistd.h>
#endif
#ifdef ALICEHUB_OHOS
#include <hilog/log.h>
#define OHOS_SYS35_LOG_DOMAIN 0x4148
#define OHOS_SYS35_LOG_TAG "AliceHubSys35"
static pthread_mutex_t ohos_sys35_error_mutex = PTHREAD_MUTEX_INITIALIZER;
static char ohos_sys35_last_error[512];

void xsystem35_clear_last_error(void) {
	pthread_mutex_lock(&ohos_sys35_error_mutex);
	ohos_sys35_last_error[0] = '\0';
	pthread_mutex_unlock(&ohos_sys35_error_mutex);
}

bool xsystem35_has_last_error(void) {
	pthread_mutex_lock(&ohos_sys35_error_mutex);
	bool has = ohos_sys35_last_error[0] != '\0';
	pthread_mutex_unlock(&ohos_sys35_error_mutex);
	return has;
}

__attribute__((visibility("default")))
const char *xsystem35_get_last_error(void) {
	static _Thread_local char tls_copy[512];
	pthread_mutex_lock(&ohos_sys35_error_mutex);
	snprintf(tls_copy, sizeof(tls_copy), "%s", ohos_sys35_last_error);
	pthread_mutex_unlock(&ohos_sys35_error_mutex);
	return tls_copy;
}
#endif
#include "system.h"
#include "sdl_compat.h"
#include "debugger.h"
#include "gfx.h"
#include "scheduler.h"

#ifdef __ANDROID__
#include <android/log.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include "nact.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif
#if defined(__SWITCH__) || defined(ALICEHUB_LINUX)
#include "launcher.h"
#endif

#ifdef DEBUG
#define DEBUGLEVEL 2
#else
#define DEBUGLEVEL 0
#endif /* DEBUG */

static int debuglv = DEBUGLEVEL;

#ifdef __ANDROID__
#define ALICEHUB_SYS35_FULL_LOG_MAX_BYTES (6 * 1024 * 1024)
static pthread_mutex_t sys35_full_log_mutex = PTHREAD_MUTEX_INITIALIZER;

void sys35_full_log_write(const char *tag, const char *level, const char *msg) {
	const char *path = getenv("ALICEHUB_FULL_LOG_PATH");
	if (!path || !*path || !msg)
		return;
	size_t msg_len = strlen(msg);
	while (msg_len > 0 && (msg[msg_len - 1] == '\n' || msg[msg_len - 1] == '\r'))
		msg_len--;
	if (msg_len == 0)
		return;

	struct timeval tv;
	gettimeofday(&tv, NULL);
	struct tm tm_buf;
	localtime_r(&tv.tv_sec, &tm_buf);

	char line[2048];
	int n = snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s/%s] %.*s\n",
		tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
		tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, (int)(tv.tv_usec / 1000),
		level ? level : "INFO", tag ? tag : "xsystem35",
		(int)(msg_len > 1900 ? 1900 : msg_len), msg);
	if (n <= 0)
		return;
	size_t write_len = (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1;
	if (line[write_len - 1] != '\n')
		line[write_len - 1] = '\n';

	bool is_fatal = (level && level[0] == 'F');
	if (is_fatal) {
		if (pthread_mutex_trylock(&sys35_full_log_mutex) != 0)
			return;
	} else {
		pthread_mutex_lock(&sys35_full_log_mutex);
	}

	/* Re-open with O_APPEND per write so clears or rotations from the UI process
	 * never strand native logs in an unlinked inode or rotated .1 backup. */
	int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
	if (fd >= 0) {
		struct stat st;
		if (fstat(fd, &st) == 0 && st.st_size >= ALICEHUB_SYS35_FULL_LOG_MAX_BYTES) {
			close(fd);
			char backup[PATH_MAX + 4];
			snprintf(backup, sizeof(backup), "%s.1", path);
			rename(path, backup);
			fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
		}
		if (fd >= 0) {
			ssize_t unused_r = write(fd, line, write_len);
			(void)unused_r;
			close(fd);
		}
	}

	pthread_mutex_unlock(&sys35_full_log_mutex);
}
#endif

void sys_set_debug_level(int level) {
	debuglv = level;
}

void sys_message(int lv, char *format, ...) {
	if (debuglv < lv)
		return;

	va_list args;
	va_start(args, format);

#ifdef __ANDROID__
	const int prio_table[] = {
		ANDROID_LOG_FATAL,
		ANDROID_LOG_ERROR,
		ANDROID_LOG_WARN,
		ANDROID_LOG_INFO,
		ANDROID_LOG_INFO,
		ANDROID_LOG_VERBOSE,
	};
	const char *lvl_table[] = { "FATAL", "ERROR", "WARN", "INFO", "DEBUG", "VERBOSE" };
	int idx = min(lv, 5);
	if (idx < 0) idx = 0;
	const char *full_log = getenv("ALICEHUB_FULL_LOG_PATH");
	if (full_log && *full_log) {
		char fbuf[1536];
		va_list copy;
		va_copy(copy, args);
		vsnprintf(fbuf, sizeof(fbuf), format, copy);
		va_end(copy);
		sys35_full_log_write("xsystem35", lvl_table[idx], fbuf);
	}
	int prio = prio_table[idx];
	__android_log_vprint(prio, "xsystem35", format, args);
#elif defined(ALICEHUB_OHOS)
	static const LogLevel ohos_lvl_table[] = {
		LOG_FATAL,
		LOG_ERROR,
		LOG_WARN,
		LOG_INFO,
		LOG_DEBUG,
		LOG_DEBUG,
	};
	int idx = lv < 0 ? 0 : (lv > 5 ? 5 : lv);
	char ohos_buf[1024];
	vsnprintf(ohos_buf, sizeof(ohos_buf), format, args);
	OH_LOG_Print(LOG_APP, ohos_lvl_table[idx], OHOS_SYS35_LOG_DOMAIN, OHOS_SYS35_LOG_TAG, "%{public}s", ohos_buf);
#else
	if (!dbg_console_vprintf(lv, format, args))
		vfprintf(stderr, format, args);
#endif
	va_end(args);
}

void sys_write_crash_log(const char *reason) {
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	const char *path = getenv("XSYSTEM4_CRASH_LOG_PATH");
	if (!path || !*path) return;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) return;
	long long ts = (long long)time(NULL);
	dprintf(fd, "=== XSystem35 Crash Report ===\nTimestamp   : epoch:%lld\nReason: %s\nPage: %d Address: 0x%x\n",
		ts, reason ? reason : "(unknown)", nact ? nact->current_page : -1,
		nact ? nact->current_addr : 0);
	close(fd);
#elif defined(__ANDROID__)
	long long ts = (long long)time(NULL);
	char buf[1024];
	int len = snprintf(buf, sizeof(buf),
		"=== XSystem35 Crash Report ===\nTimestamp   : epoch:%lld\nReason: %s\nPage: %d Address: 0x%x\n",
		ts,
		reason ? reason : "(unknown)",
		nact ? nact->current_page : -1,
		nact ? nact->current_addr : 0);
	if (len <= 0) return;
	if (len >= (int)sizeof(buf)) len = (int)sizeof(buf) - 1;

	const char *candidates[3];
	int ncand = 0;
	char ext_crash[PATH_MAX];
#if XSYSTEM35_SDL_VERSION == 2
	const char *ext_dir = SDL_AndroidGetExternalStoragePath();
#else
	const char *ext_dir = SDL_GetAndroidExternalStoragePath();
#endif
	if (ext_dir && ext_dir[0]) {
		snprintf(ext_crash, sizeof(ext_crash), "%s/crash.log", ext_dir);
		candidates[ncand++] = ext_crash;
	}
	char save_crash[PATH_MAX];
	if (nact && nact->files.save_path && nact->files.save_path[0]) {
		snprintf(save_crash, sizeof(save_crash), "%s/crash.log", nact->files.save_path);
		candidates[ncand++] = save_crash;
	}
	candidates[ncand++] = "crash.log";

	for (int i = 0; i < ncand; i++) {
		int fd = open(candidates[i], O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (fd >= 0) {
			ssize_t unused_w = write(fd, buf, (size_t)len);
			(void)unused_w;
			close(fd);
		}
	}
	__android_log_write(ANDROID_LOG_FATAL, "XSystem35Crash", buf);
	sys35_full_log_write("XSystem35Crash", "FATAL", buf);
#else
	(void)reason;
#endif
}

void sys_error(char *format, ...) {
	char buf[512];
	va_list args;
	
	va_start(args, format);
	vsnprintf(buf, sizeof buf, format, args);
	va_end(args);
	sys_write_crash_log(buf);
#ifdef ALICEHUB_OHOS
	pthread_mutex_lock(&ohos_sys35_error_mutex);
	if (ohos_sys35_last_error[0] == '\0')
		snprintf(ohos_sys35_last_error, sizeof(ohos_sys35_last_error), "%s", buf);
	pthread_mutex_unlock(&ohos_sys35_error_mutex);
	OH_LOG_Print(LOG_APP, LOG_FATAL, OHOS_SYS35_LOG_DOMAIN, OHOS_SYS35_LOG_TAG, "%{public}s", buf);
#elif defined(__SWITCH__) || defined(ALICEHUB_LINUX)
	alicehub_switch_set_launch_error(buf);
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)
	const char *err_file = getenv("ALICEHUB_ERROR_FILE");
	if (!err_file || !*err_file)
		sys_show_message_box(MESSAGEBOX_ERROR, "xsystem35", buf);
#endif
#else
	sys_show_message_box(MESSAGEBOX_ERROR, "xsystem35", buf);
#endif

	sys_exit(1);
}

void sys_exit(int code) {
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	extern void xsystem35_ios_exit(int code);
	xsystem35_ios_exit(code);
#endif
	sys35_remove();
	exit(code);
}

#ifndef __EMSCRIPTEN__
static pthread_mutex_t sys_clock_mutex = PTHREAD_MUTEX_INITIALIZER;
#define SYS_CLOCK_LOCK() pthread_mutex_lock(&sys_clock_mutex)
#define SYS_CLOCK_UNLOCK() pthread_mutex_unlock(&sys_clock_mutex)
#else
#define SYS_CLOCK_LOCK() ((void)0)
#define SYS_CLOCK_UNLOCK() ((void)0)
#endif

static bool sys_clock_initialized = false;
static uint32_t sys_clock_last_real_ms = 0;
static uint64_t sys_clock_virtual_100 = 0;
static int sys_game_speed_pct = SYS_GAME_SPEED_DEFAULT_PCT;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
static Uint32 s_last_vsync_tick = 0;
#endif

static int clamp_sys_game_speed_pct(int pct) {
	if (pct < SYS_GAME_SPEED_MIN_PCT)
		return SYS_GAME_SPEED_MIN_PCT;
	if (pct > SYS_GAME_SPEED_MAX_PCT)
		return SYS_GAME_SPEED_MAX_PCT;
	return pct;
}

static void sys_clock_advance_locked(uint32_t real_now) {
	if (!sys_clock_initialized) {
		sys_clock_initialized = true;
		sys_clock_last_real_ms = real_now;
		sys_clock_virtual_100 = (uint64_t)real_now * 100ULL;
		return;
	}
	uint32_t delta = (uint32_t)(real_now - sys_clock_last_real_ms);
	if (delta > 0x80000000u) {
		/* SDL_GetTicks() stepped backwards (e.g. after SDL_Quit()/SDL_Init()
		 * in a resident shared library): re-anchor instead of wrapping 49.7 days. */
		sys_clock_last_real_ms = real_now;
		return;
	}
	if (delta > 0) {
		sys_clock_virtual_100 += (uint64_t)delta * (uint64_t)sys_game_speed_pct;
		sys_clock_last_real_ms = real_now;
	}
}

int sys_set_game_speed_percent(int pct) {
	int clamped = clamp_sys_game_speed_pct(pct);
	SYS_CLOCK_LOCK();
	if (sys_clock_initialized) {
		uint32_t real_now = SDL_GetTicks();
		sys_clock_advance_locked(real_now);
	}
	sys_game_speed_pct = clamped;
	SYS_CLOCK_UNLOCK();
	return clamped;
}

int sys_get_game_speed_percent(void) {
	SYS_CLOCK_LOCK();
	int speed = sys_game_speed_pct;
	SYS_CLOCK_UNLOCK();
	return speed;
}

int sys_scale_sleep_ms(int msec) {
	if (msec <= 0)
		return 0;
	int speed = sys_get_game_speed_percent();
	if (speed == SYS_GAME_SPEED_DEFAULT_PCT)
		return msec;
	int64_t scaled = ((int64_t)msec * 100LL + (int64_t)(speed / 2)) / (int64_t)speed;
	if (scaled < 1)
		scaled = 1;
	if (scaled > INT_MAX)
		scaled = INT_MAX;
	return (int)scaled;
}

void sys_clock_reset_origin(void) {
	SYS_CLOCK_LOCK();
	sys_clock_initialized = false;
	sys_clock_last_real_ms = 0;
	sys_clock_virtual_100 = 0;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
	s_last_vsync_tick = 0;
#endif
	SYS_CLOCK_UNLOCK();
}

void sys_clock_reset(void) {
	SYS_CLOCK_LOCK();
	sys_clock_initialized = false;
	sys_clock_last_real_ms = 0;
	sys_clock_virtual_100 = 0;
	sys_game_speed_pct = SYS_GAME_SPEED_DEFAULT_PCT;
#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
	s_last_vsync_tick = 0;
#endif
	SYS_CLOCK_UNLOCK();
}

uint32_t sys_get_ticks(void) {
	uint32_t real_now = SDL_GetTicks();
	SYS_CLOCK_LOCK();
	sys_clock_advance_locked(real_now);
	uint32_t out = (uint32_t)(sys_clock_virtual_100 / 100ULL);
	SYS_CLOCK_UNLOCK();
	return out;
}

void sys_sleep(int msec) {
	if (sys_is_quit_requested()) {
		nact_quit(false);
		return;
	}
	msec = sys_scale_sleep_ms(msec);
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__)
	Uint32 start = SDL_GetTicks();
#endif
	gfx_updateScreen();
	dbg_onsleep();
#ifdef __EMSCRIPTEN__
	Uint32 elapsed = SDL_GetTicks() - start;
	if (msec > 0 && elapsed < (Uint32)msec)
		emscripten_sleep((Uint32)msec - elapsed);
	else
		emscripten_sleep(0);
#elif defined(__ANDROID__)
	// Drawing may have already consumed the requested sleep budget.
	Uint32 elapsed = SDL_GetTicks() - start;
	gfx_android_delay(elapsed < (Uint32)msec ? (Uint32)msec - elapsed : 0);
#else
	while (msec > 0 && !sys_is_quit_requested()) {
		int chunk = msec > 50 ? 50 : msec;
		SDL_Delay(chunk);
		msec -= chunk;
	}
	if (sys_is_quit_requested())
		nact_quit(false);
#endif
	scheduler_on_event(SCHEDULER_EVENT_SLEEP);
}

#ifdef __EMSCRIPTEN__
EM_JS(void, wait_vsync, (void), {
	// We need a `return` here for JSPI support (ASYNCIFY=2).
	return Asyncify.handleSleep(function(wakeUp) {
		if (typeof document !== 'undefined' && document.hidden) {
			setTimeout(wakeUp, 50);
			return;
		}
		if (typeof window !== 'undefined' && typeof window.requestAnimationFrame === 'function') {
			var done = false;
			var timerId = 0;
			var finish = function() {
				if (done) return;
				done = true;
				if (timerId) clearTimeout(timerId);
				wakeUp();
			};
			timerId = setTimeout(finish, 100);
			window.requestAnimationFrame(finish);
		} else {
			setTimeout(wakeUp, 16);
		}
	});
});
#endif

void sys_wait_vsync(void) {
	if (sys_is_quit_requested()) {
		nact_quit(false);
		return;
	}
#ifdef __ANDROID__
	uint64_t before = gfx_android_get_rendered_frame_count();
	gfx_updateScreen();
	dbg_onsleep();
	if (gfx_android_get_rendered_frame_count() == before)
		gfx_android_wait_idle();
#else
	gfx_updateScreen();
	dbg_onsleep();
#ifdef __EMSCRIPTEN__
	wait_vsync();
#else
	Uint32 now = SDL_GetTicks();
	if (s_last_vsync_tick != 0) {
		Uint32 elapsed = now - s_last_vsync_tick;
		if (elapsed < 16)
			SDL_Delay(16 - elapsed);
	} else {
		SDL_Delay(16);
	}
	s_last_vsync_tick = SDL_GetTicks();
#endif
#endif
	scheduler_on_event(SCHEDULER_EVENT_SLEEP);
}

void sys_show_message_box(enum messagebox_type type, const char* title_utf8, const char* message_utf8) {
	uint32_t flags = 0;
	switch (type) {
	case MESSAGEBOX_ERROR: flags = SDL_MESSAGEBOX_ERROR; break;
	case MESSAGEBOX_WARNING: flags = SDL_MESSAGEBOX_WARNING; break;
	case MESSAGEBOX_INFO: flags = SDL_MESSAGEBOX_INFORMATION; break;
	}
	SDL_ShowSimpleMessageBox(flags, title_utf8, message_utf8, gfx_getWindow());
}
