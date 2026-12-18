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

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#endif
#include <SDL.h>

#include "cJSON.h"
#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/utfsjis.h"
#include "vm.h"
#include "xsystem4.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#ifdef _WIN32
static bool sc_mkdir_one(const char *path)
{
	if (is_directory(path))
		return true;
	wchar_t *wpath = utf8_to_wchar(path);
	int rc = _wmkdir(wpath);
	int err = errno;
	free(wpath);
	if (rc == 0) {
		file_note_fs_mutation();
		return true;
	}
	return err == EEXIST && is_directory(path);
}
#endif

static bool sc_ensure_dir(const char *dir)
{
	if (!dir || !dir[0] || strcmp(dir, ".") == 0)
		return true;
	if (is_directory(dir))
		return true;
#ifdef _WIN32
	size_t len = strlen(dir);
	if (len >= PATH_MAX)
		return false;
	char buf[PATH_MAX];
	memcpy(buf, dir, len + 1);
	while (len > 1 && (buf[len - 1] == '/' || buf[len - 1] == '\\')) {
		if (len == 3 && buf[1] == ':')
			break;
		buf[--len] = '\0';
	}
	for (size_t i = 1; i < len; i++) {
		if (buf[i] != '/' && buf[i] != '\\')
			continue;
		if (buf[i - 1] == ':')
			continue;
		if (i == 1 && buf[0] == '\\' && buf[1] == '\\')
			continue;
		char saved = buf[i];
		buf[i] = '\0';
		if (!sc_mkdir_one(buf))
			return false;
		buf[i] = saved;
	}
	return sc_mkdir_one(buf);
#else
	return mkdir_p(dir) == 0 || is_directory(dir);
#endif
}

#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__)
#include "hub/runtime_menu_engines.h"

void screenshot_save(void)
{
	switch_menu4_screenshot();
}

#elif defined(__ANDROID__) || defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)

void screenshot_save(void)
{
}

#else

static void desktop_strip_trailing_slashes(char *path)
{
	size_t len = strlen(path);
	while (len > 1 && (path[len - 1] == '/' || path[len - 1] == '\\')) {
#ifdef _WIN32
		if (len == 3 && path[1] == ':')
			break;
#endif
		path[--len] = '\0';
	}
}

static char *desktop_screenshot_env_dir(void)
{
#ifdef _WIN32
	const wchar_t *wenv = _wgetenv(L"ALICEHUB_SCREENSHOT_DIR");
	if (wenv && wenv[0]) {
		char *utf8 = wchar_to_utf8(wenv);
		if (utf8 && utf8[0])
			return utf8;
		free(utf8);
	}
#endif
	const char *env = getenv("ALICEHUB_SCREENSHOT_DIR");
	if (env && env[0])
		return xstrdup(env);
	return NULL;
}

static char *desktop_screenshot_dir(void)
{
	char *env = desktop_screenshot_env_dir();
	if (env) {
		desktop_strip_trailing_slashes(env);
		if (env[0])
			return env;
		free(env);
	}
	const char *base = (config.save_dir && config.save_dir[0])
		? config.save_dir
		: ((config.home_dir && config.home_dir[0]) ? config.home_dir : NULL);
	if (base) {
		char *copy = xstrdup(base);
		desktop_strip_trailing_slashes(copy);
		size_t blen = strlen(copy);
		const char *sep = (blen == 1 && (copy[0] == '/' || copy[0] == '\\')) ? "" : "/";
		size_t need = blen + strlen(sep) + sizeof("screenshots");
		char *out = xmalloc(need);
		snprintf(out, need, "%s%sscreenshots", copy, sep);
		free(copy);
		return out;
	}
	char *pref = SDL_GetPrefPath("AliceHub", "screenshots");
	if (pref) {
		char *out = xstrdup(pref);
		SDL_free(pref);
		desktop_strip_trailing_slashes(out);
		if (out[0])
			return out;
		free(out);
	}
	return NULL;
}

static char *desktop_game_name_utf8(void)
{
	if (!config.game_name || !config.game_name[0])
		return xstrdup("AliceHub");
	size_t len = strlen(config.game_name);
	bool has_bom = (len >= 3 &&
			(uint8_t)config.game_name[0] == 0xef &&
			(uint8_t)config.game_name[1] == 0xbb &&
			(uint8_t)config.game_name[2] == 0xbf);
	if (!has_bom && sys4_bytes_look_utf8((const uint8_t *)config.game_name, len))
		return xstrdup(config.game_name);
	return sjis_filename2utf(config.game_name, len);
}

static bool desktop_ascii_ieq(const char *a, const char *b)
{
	while (*a && *b) {
		if (toupper((unsigned char)*a) != toupper((unsigned char)*b))
			return false;
		a++;
		b++;
	}
	return *a == '\0' && *b == '\0';
}

static bool desktop_is_windows_reserved_name(const char *s)
{
	if (desktop_ascii_ieq(s, "CON") || desktop_ascii_ieq(s, "PRN") ||
	    desktop_ascii_ieq(s, "AUX") || desktop_ascii_ieq(s, "NUL"))
		return true;
	if ((toupper((unsigned char)s[0]) == 'C' &&
	     toupper((unsigned char)s[1]) == 'O' &&
	     toupper((unsigned char)s[2]) == 'M') ||
	    (toupper((unsigned char)s[0]) == 'L' &&
	     toupper((unsigned char)s[1]) == 'P' &&
	     toupper((unsigned char)s[2]) == 'T')) {
		if (s[3] >= '1' && s[3] <= '9' && s[4] == '\0')
			return true;
	}
	return false;
}

static void desktop_sanitize_title(const char *utf8, char *out, size_t out_cap)
{
	if (!out || out_cap == 0)
		return;
	if (!utf8 || !utf8[0]) {
		snprintf(out, out_cap, "AliceHub");
		return;
	}
	size_t dst = 0;
	for (size_t i = 0; utf8[i] && dst + 1 < out_cap; ) {
		unsigned char c = (unsigned char)utf8[i];
		if (c < 0x80) {
			if (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' ||
			    c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
				out[dst++] = '_';
			} else {
				out[dst++] = (char)c;
			}
			i++;
		} else {
			size_t seq = (c >= 0xc2 && c <= 0xdf) ? 2 :
				     (c >= 0xe0 && c <= 0xef) ? 3 :
				     (c >= 0xf0 && c <= 0xf4) ? 4 : 1;
			size_t k = 1;
			while (k < seq && utf8[i + k])
				k++;
			if (k != seq || dst + seq >= out_cap)
				break;
			memcpy(out + dst, utf8 + i, seq);
			dst += seq;
			i += seq;
		}
	}
	out[dst] = '\0';

	size_t start = 0;
	while (out[start] == ' ' || out[start] == '.')
		start++;
	size_t end = dst;
	while (end > start && (out[end - 1] == ' ' || out[end - 1] == '.'))
		end--;
	size_t trimmed = end - start;
	if (start > 0 && trimmed > 0)
		memmove(out, out + start, trimmed);
	out[trimmed] = '\0';

	if (trimmed == 0 || desktop_is_windows_reserved_name(out))
		snprintf(out, out_cap, "AliceHub");
}

static bool desktop_build_screenshot_path(const char *dir, char *out, size_t out_cap)
{
	time_t now = time(NULL);
	struct tm tm_val;
	struct tm *tm = localtime(&now);
	if (!tm)
		tm = gmtime(&now);
	if (tm) {
		tm_val = *tm;
	} else {
		memset(&tm_val, 0, sizeof(tm_val));
	}
	char datetime[32];
	if (strftime(datetime, sizeof(datetime), "%Y%m%d_%H%M%S", &tm_val) == 0)
		snprintf(datetime, sizeof(datetime), "00000000_000000");

	char *raw_title = desktop_game_name_utf8();
	char safe_title[65];
	desktop_sanitize_title(raw_title, safe_title, sizeof(safe_title));
	free(raw_title);

	size_t dlen = strlen(dir);
	const char *sep = (dlen > 0 && (dir[dlen - 1] == '/' || dir[dlen - 1] == '\\')) ? "" : "/";
	int n = snprintf(out, out_cap, "%s%s%s_%s.png", dir, sep, safe_title, datetime);
	if (n <= 0 || (size_t)n >= out_cap)
		return false;
	if (!file_exists(out))
		return true;
	for (int seq = 1; seq <= 999; seq++) {
		n = snprintf(out, out_cap, "%s%s%s_%s_%d.png", dir, sep, safe_title, datetime, seq);
		if (n <= 0 || (size_t)n >= out_cap)
			return false;
		if (!file_exists(out))
			return true;
	}
	return false;
}

void screenshot_save(void)
{
	char *dir = desktop_screenshot_dir();
	if (!dir || !dir[0]) {
		WARNING("screenshot_save: no writable screenshot directory available");
		free(dir);
		return;
	}
	if (!sc_ensure_dir(dir)) {
		WARNING("screenshot_save: failed to create directory %s: %s", dir, strerror(errno));
		free(dir);
		return;
	}
	char path[PATH_MAX];
	if (!desktop_build_screenshot_path(dir, path, sizeof(path))) {
		WARNING("screenshot_save: failed to construct screenshot path in %s", dir);
		free(dir);
		return;
	}
	free(dir);

	if (gfx_save_clean_screenshot(path)) {
		NOTICE("Screenshot saved to %s", path);
	} else {
		WARNING("screenshot_save: failed to capture %s", path);
	}
}

#endif // ALICEHUB_RUNTIME_MENU || __SWITCH__ || __ANDROID__ || ALICEHUB_IOS

static SDL_SpinLock sc_init_spin = 0;
static atomic_int sc_sync_state = 0;
static SDL_mutex *sc_mutex = NULL;
static SDL_cond *sc_cond = NULL;
static atomic_bool sc_pending = false;
static bool sc_busy = false;
static uint64_t sc_next_req_id = 0;
static uint64_t sc_active_req_id = 0;
static bool sc_req_abandoned = false;
static bool sc_done = false;
static bool sc_ok = false;
static char sc_req_path[PATH_MAX] = {0};
static char sc_req_err[128] = {0};

static void sc_ensure_sync(void)
{
	if (atomic_load_explicit(&sc_sync_state, memory_order_acquire) != 0)
		return;
	SDL_AtomicLock(&sc_init_spin);
	if (atomic_load_explicit(&sc_sync_state, memory_order_relaxed) == 0) {
		if (!sc_mutex)
			sc_mutex = SDL_CreateMutex();
		if (!sc_cond)
			sc_cond = SDL_CreateCond();
		if (sc_mutex && sc_cond)
			atomic_store_explicit(&sc_sync_state, 1, memory_order_release);
	}
	SDL_AtomicUnlock(&sc_init_spin);
}

static char *sc_make_result_json(bool ok, const char *path, const char *err)
{
	cJSON *root = cJSON_CreateObject();
	cJSON_AddBoolToObject(root, "ok", ok);
	if (ok && path && path[0])
		cJSON_AddStringToObject(root, "path", path);
	if (!ok && err && err[0])
		cJSON_AddStringToObject(root, "error", err);
	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	return out ? out : xstrdup("{\"ok\":false,\"error\":\"oom\"}");
}

static bool sc_save_on_gl_thread(const char *path, char *err_buf, size_t err_size)
{
	char *dir = path_dirname(path);
	if (dir && dir[0] && strcmp(dir, ".") != 0 && !sc_ensure_dir(dir)) {
		if (err_buf && err_size > 0)
			snprintf(err_buf, err_size, "mkdir_failed");
		return false;
	}
	if (!gfx_save_clean_screenshot(path)) {
		if (err_buf && err_size > 0)
			snprintf(err_buf, err_size, "capture_failed");
		return false;
	}
	return true;
}

bool screenshot_has_pending_request(void)
{
	return atomic_load_explicit(&sc_pending, memory_order_acquire);
}

void screenshot_service_pending(void)
{
	if (!atomic_load_explicit(&sc_pending, memory_order_acquire))
		return;
	if (atomic_load_explicit(&sc_sync_state, memory_order_acquire) == 0) {
		atomic_store_explicit(&sc_pending, false, memory_order_release);
		vm_irq_clear(VM_IRQ_SCREENSHOT);
		return;
	}
	char path[PATH_MAX];
	SDL_LockMutex(sc_mutex);
	bool had = atomic_exchange_explicit(&sc_pending, false, memory_order_acq_rel);
	vm_irq_clear(VM_IRQ_SCREENSHOT);
	if (!had) {
		SDL_UnlockMutex(sc_mutex);
		return;
	}
	uint64_t req_id = sc_active_req_id;
	snprintf(path, sizeof(path), "%s", sc_req_path);
	SDL_UnlockMutex(sc_mutex);

	char err[128] = {0};
	bool ok = sc_save_on_gl_thread(path, err, sizeof(err));

	SDL_LockMutex(sc_mutex);
	if (sc_active_req_id == req_id) {
		if (sc_req_abandoned) {
			/* Caller already timed out; discard stale completion and release slot. */
			sc_req_abandoned = false;
			sc_busy = false;
		} else {
			sc_ok = ok;
			snprintf(sc_req_err, sizeof(sc_req_err), "%s", err);
			sc_done = true;
		}
		SDL_CondBroadcast(sc_cond);
	}
	SDL_UnlockMutex(sc_mutex);
}

void screenshot_cancel_pending(void)
{
	if (atomic_load_explicit(&sc_sync_state, memory_order_acquire) == 0) {
		atomic_store_explicit(&sc_pending, false, memory_order_release);
		vm_irq_clear(VM_IRQ_SCREENSHOT);
		return;
	}
	SDL_LockMutex(sc_mutex);
	atomic_store_explicit(&sc_pending, false, memory_order_release);
	vm_irq_clear(VM_IRQ_SCREENSHOT);
	if (sc_busy && !sc_done) {
		if (sc_req_abandoned) {
			sc_req_abandoned = false;
			sc_busy = false;
		} else {
			sc_ok = false;
			snprintf(sc_req_err, sizeof(sc_req_err), "%s", "vm_stopped");
			sc_done = true;
		}
		SDL_CondBroadcast(sc_cond);
	}
	SDL_UnlockMutex(sc_mutex);
}

char *screenshot_request_clean_json(const char *path)
{
	if (!path || !path[0] || strlen(path) >= sizeof(sc_req_path))
		return sc_make_result_json(false, NULL, "invalid_path");

	if (SDL_GL_GetCurrentContext() != NULL) {
		char err[128] = {0};
		bool ok = sc_save_on_gl_thread(path, err, sizeof(err));
		return sc_make_result_json(ok, path, ok ? NULL : err);
	}

	sc_ensure_sync();
	if (atomic_load_explicit(&sc_sync_state, memory_order_acquire) == 0)
		return sc_make_result_json(false, NULL, "sync_init_failed");

	SDL_LockMutex(sc_mutex);
	if (sc_busy) {
		SDL_UnlockMutex(sc_mutex);
		return sc_make_result_json(false, NULL, "busy");
	}
	uint64_t my_req_id = ++sc_next_req_id;
	sc_busy = true;
	sc_active_req_id = my_req_id;
	sc_req_abandoned = false;
	sc_done = false;
	sc_ok = false;
	snprintf(sc_req_path, sizeof(sc_req_path), "%s", path);
	sc_req_err[0] = '\0';
	atomic_store_explicit(&sc_pending, true, memory_order_release);
	vm_irq_set(VM_IRQ_SCREENSHOT);

	Uint64 deadline = SDL_GetTicks64() + 5000ULL;
	while (!sc_done) {
		Uint64 now = SDL_GetTicks64();
		if (now >= deadline) {
			if (atomic_exchange_explicit(&sc_pending, false, memory_order_acq_rel)) {
				vm_irq_clear(VM_IRQ_SCREENSHOT);
				sc_busy = false;
				SDL_UnlockMutex(sc_mutex);
				return sc_make_result_json(false, NULL, "timeout");
			}
			deadline = now + 5000ULL;
			while (!sc_done) {
				Uint64 n2 = SDL_GetTicks64();
				if (n2 >= deadline)
					break;
				SDL_CondWaitTimeout(sc_cond, sc_mutex, (Uint32)(deadline - n2));
			}
			break;
		}
		SDL_CondWaitTimeout(sc_cond, sc_mutex, (Uint32)(deadline - now));
	}

	if (!sc_done || sc_active_req_id != my_req_id) {
		/* GL thread is still running this capture; keep sc_busy=true until GL thread finishes. */
		if (sc_active_req_id == my_req_id)
			sc_req_abandoned = true;
		SDL_UnlockMutex(sc_mutex);
		return sc_make_result_json(false, NULL, "timeout");
	}

	bool ok = sc_ok;
	char err[128];
	snprintf(err, sizeof(err), "%s", sc_req_err);
	sc_busy = false;
	SDL_UnlockMutex(sc_mutex);

	return sc_make_result_json(ok, path, ok ? NULL : err);
}
