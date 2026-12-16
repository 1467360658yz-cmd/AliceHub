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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <time.h>
#include <SDL.h>

#include "cJSON.h"
#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "vm.h"
#include "xsystem4.h"

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

// XXX: can't include gfx/gfx.h because windows.h redefines Rectangle
typedef struct texture Texture;
Texture *gfx_main_surface(void);
int gfx_save_texture(Texture *t, const char *path, enum cg_type);

#ifdef _WIN32
#include <windows.h>

static char *default_filename(void)
{
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	char datetime[128];
	strftime(datetime, sizeof(datetime), "%Y%m%d_%H%M%S", tm);

	char *name = xmalloc(PATH_MAX);
	snprintf(name, PATH_MAX, "%s_%s.png", config.game_name, datetime);
	return name;
}

static char *default_path(void)
{
	// FIXME: Earlier games use "[gamedir]/Snapshot/", but later games save under
	//        "Documents/AliceSoft/[gamename]/Screenshot/"
	char *path = gamedir_path("Snapshot");
	if (mkdir_p(path)) {
		WARNING("mkdir_p: %s", strerror(errno));
		free(path);
		return NULL;
	}

	for (int i = 0; path[i]; i++) {
		if (path[i] == '/')
			path[i] = '\\';
	}

	return path;
}

void screenshot_save(void)
{
	char *name = default_filename();
	char *path = default_path();

	OPENFILENAME ofn;
	ZeroMemory(&ofn, sizeof(ofn));
	ofn.lStructSize = sizeof(ofn);
	ofn.lpstrFilter = "PNG Files (*.png)\0*.png\0";
	ofn.lpstrFile = name;
	ofn.lpstrInitialDir = path;
	ofn.nMaxFile = MAX_PATH;
	ofn.Flags = OFN_EXPLORER | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_OVERWRITEPROMPT;
	ofn.lpstrDefExt = "png";

	if (GetSaveFileName(&ofn))
	{
		for (int i = 0; name[i]; i++) {
			if (name[i] == '\\')
				name[i] = '/';
		}
		gfx_save_texture(gfx_main_surface(), name, ALCG_PNG);
		char msg[PATH_MAX + 64];
		snprintf(msg, sizeof(msg), "Screenshot saved to %s", name);
		SDL_ShowSimpleMessageBox(0, "xsystem4", msg, NULL);
	}

	free(name);
	free(path);
}

#else
#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__)
#include "hub/runtime_menu_engines.h"

void screenshot_save(void)
{
	switch_menu4_screenshot();
}

#elif defined(__ANDROID__)

void screenshot_save(void)
{

}

#else

static char *default_filename(void)
{
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	char datetime[128];
	strftime(datetime, sizeof(datetime), "%Y%m%d_%H%M%S", tm);

	// FIXME: Earlier games use "[gamedir]/Snapshot/", but later games save under
	//        "Documents/AliceSoft/[gamename]/Screenshot/"
	char name[PATH_MAX];
	snprintf(name, sizeof(name), "Snapshot/%s_%s.png", config.game_name, datetime);
	return gamedir_path(name);
}

static bool have_zenity(void)
{
	FILE *fp = popen("zenity --version", "r");
	if (!fp)
		return false;

	char line[256];
	while (fgets(line, sizeof(line), fp))
		printf("%s", line);
	if (pclose(fp) != 0)
		return false;
	return true;
}

static char *shell_quote_single(const char *s)
{
	size_t n = 2;
	for (const char *p = s; *p; p++)
		n += (*p == '\'') ? 4 : 1;
	char *out = xmalloc(n + 1);
	char *dst = out;
	*dst++ = '\'';
	for (const char *p = s; *p; p++) {
		if (*p == '\'') {
			memcpy(dst, "'\\''", 4);
			dst += 4;
		} else {
			*dst++ = *p;
		}
	}
	*dst++ = '\'';
	*dst = '\0';
	return out;
}

static char *zenity_get_filename(const char *dflt)
{
	char *quoted = shell_quote_single(dflt ? dflt : "");
	size_t cmd_len = strlen(quoted) + 64;
	char *cmd = xmalloc(cmd_len);
	snprintf(cmd, cmd_len, "zenity --file-selection --filename=%s --save", quoted);
	free(quoted);

	FILE *fp = popen(cmd, "r");
	free(cmd);
	if (!fp)
		return NULL;

	// read filename
	char buf[PATH_MAX + 64];
	char *filename = fgets(buf, sizeof(buf), fp);
	if (filename && *filename) {
		filename = xstrdup(filename);

		// delete trailing newline
		size_t len = strlen(filename);
		if (filename[len-1] == '\n')
			filename[len-1] = '\0';
	} else {
		filename = NULL;
	}

	// empty pipe and close
	while (fgets(buf, sizeof(buf), fp))
		/* nothing */;
	pclose(fp);

	return filename;
}

void screenshot_save(void)
{
	// get filename
	char *name = default_filename();
	if (have_zenity()) {
		char *tmp = zenity_get_filename(name);
		free(name);
		name = tmp;
		if (!name)
			return;
	}

	// create directory
	char *dir = path_dirname(name);
	if (mkdir_p(dir)) {
		WARNING("mkdir_p: %s", strerror(errno));
		free(name);
		return;
	}

	// save screenshot
	gfx_save_texture(gfx_main_surface(), name, ALCG_PNG);

	// XXX: this uses zenity on wayland, so there is no confirmation
	//      that anything happened if zenity is not installed
	char msg[PATH_MAX + 64];
	snprintf(msg, sizeof(msg), "Screenshot saved to %s", name);
	SDL_ShowSimpleMessageBox(0, "xsystem4", msg, NULL);
	NOTICE("%s", msg);

	free(name);
}

#endif // __ANDROID__ || ALICEHUB_RUNTIME_MENU || __SWITCH__
#endif // _WIN32

static SDL_SpinLock sc_init_spin = 0;
static SDL_mutex *sc_mutex = NULL;
static SDL_cond *sc_cond = NULL;
static atomic_bool sc_pending = false;
static bool sc_busy = false;
static bool sc_done = false;
static bool sc_ok = false;
static char sc_req_path[PATH_MAX] = {0};
static char sc_req_err[128] = {0};

static void sc_ensure_sync(void)
{
	if (sc_mutex && sc_cond)
		return;
	SDL_AtomicLock(&sc_init_spin);
	if (!sc_mutex)
		sc_mutex = SDL_CreateMutex();
	if (!sc_cond)
		sc_cond = SDL_CreateCond();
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
	if (dir && dir[0] && strcmp(dir, ".") != 0 && mkdir_p(dir) != 0) {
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
	if (!sc_mutex || !sc_cond) {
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
	snprintf(path, sizeof(path), "%s", sc_req_path);
	SDL_UnlockMutex(sc_mutex);

	char err[128] = {0};
	bool ok = sc_save_on_gl_thread(path, err, sizeof(err));

	SDL_LockMutex(sc_mutex);
	sc_ok = ok;
	snprintf(sc_req_err, sizeof(sc_req_err), "%s", err);
	sc_done = true;
	SDL_CondBroadcast(sc_cond);
	SDL_UnlockMutex(sc_mutex);
}

void screenshot_cancel_pending(void)
{
	if (!sc_mutex || !sc_cond) {
		atomic_store_explicit(&sc_pending, false, memory_order_release);
		vm_irq_clear(VM_IRQ_SCREENSHOT);
		return;
	}
	SDL_LockMutex(sc_mutex);
	atomic_store_explicit(&sc_pending, false, memory_order_release);
	vm_irq_clear(VM_IRQ_SCREENSHOT);
	if (sc_busy && !sc_done) {
		sc_ok = false;
		snprintf(sc_req_err, sizeof(sc_req_err), "%s", "vm_stopped");
		sc_done = true;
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
	if (!sc_mutex || !sc_cond)
		return sc_make_result_json(false, NULL, "sync_init_failed");

	SDL_LockMutex(sc_mutex);
	if (sc_busy) {
		SDL_UnlockMutex(sc_mutex);
		return sc_make_result_json(false, NULL, "busy");
	}
	sc_busy = true;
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

	bool ok = sc_done && sc_ok;
	char err[128];
	snprintf(err, sizeof(err), "%s", sc_done ? sc_req_err : "timeout");
	sc_busy = false;
	SDL_UnlockMutex(sc_mutex);

	return sc_make_result_json(ok, path, ok ? NULL : err);
}
