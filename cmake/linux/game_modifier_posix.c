// POSIX runtime-control mailbox for the AliceHub KDE desktop client.
// Mirrors cmake/windows/game_modifier_win32.c: the launcher writes
// modifier-request.json into $ALICEHUB_RUNTIME_IPC_DIR; the engine polls it
// every 20 ms and answers in modifier-response.json (written atomically).
// All VM mutations go through the engine's thread-safe queued modifier APIs.
#if !defined(_WIN32)

#include <SDL.h>
#include <errno.h>
#include <stdatomic.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#if defined(ALICEHUB_MODIFIER_SYSTEM4)
#include "../../xsystem4/include/cJSON.h"
#include "../../xsystem4/include/modifier_api.h"
#elif defined(ALICEHUB_MODIFIER_SYSTEM35)
#include "../../xsystem35/src/cJSON.h"
#include "../../xsystem35/src/escalayer_modifier.h"
#include "../../xsystem35/src/xsystem35_main.h"
#elif defined(ALICEHUB_MODIFIER_SYSTEM3)
#include "../../xsystem35/src/cJSON.h"
extern const char *alicehub_s3_current_game(void);
extern char *alicehub_s3_live_state_json(void);
extern void alicehub_s3_set_game_locks(const char *game_id, int mask);
extern int alicehub_s3_get_game_locks(const char *game_id);
extern void alicehub_s3_apply_action(const char *action_spec);
extern void alicehub_s3_request_restart(void);
extern bool alicehub_s3_save_screenshot(const char *path);
#else
#error "game_modifier_posix.c requires ALICEHUB_MODIFIER_SYSTEM4, ALICEHUB_MODIFIER_SYSTEM35, or ALICEHUB_MODIFIER_SYSTEM3"
#endif

#define IPC_MAX_REQUEST_BYTES (1024 * 1024)
#define IPC_POLL_INTERVAL_MS 20

static char g_ipc_dir[4096];
static atomic_bool g_worker_started;

static double unix_time_now_seconds(void)
{
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (double)tv.tv_sec + (double)tv.tv_usec / 1000000.0;
}

static bool build_ipc_path(char *out, size_t out_cap, const char *filename)
{
	int written = snprintf(out, out_cap, "%s/%s", g_ipc_dir, filename);
	return written > 0 && (size_t)written < out_cap;
}

static char *read_file_utf8_shared(const char *path, size_t max_bytes)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return NULL;
	struct stat st;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || (uint64_t)st.st_size > max_bytes) {
		close(fd);
		return NULL;
	}
	size_t len = (size_t)st.st_size;
	char *buf = (char *)malloc(len + 1);
	if (!buf) {
		close(fd);
		return NULL;
	}
	size_t total = 0;
	while (total < len) {
		ssize_t chunk = read(fd, buf + total, len - total);
		if (chunk < 0 && errno == EINTR)
			continue;
		if (chunk < 0) {
			free(buf);
			close(fd);
			return NULL;
		}
		if (chunk == 0)
			break;
		total += (size_t)chunk;
	}
	close(fd);
	buf[total] = '\0';
	return buf;
}

static bool write_file_atomic(const char *target_path, const char *data, size_t len)
{
	char tmp_path[4200];
	int written = snprintf(tmp_path, sizeof(tmp_path), "%s.%ld.tmp", target_path, (long)getpid());
	if (written <= 0 || (size_t)written >= sizeof(tmp_path))
		return false;
	int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return false;
	size_t total = 0;
	while (total < len) {
		ssize_t chunk = write(fd, data + total, len - total);
		if (chunk < 0 && errno == EINTR)
			continue;
		if (chunk <= 0) {
			close(fd);
			unlink(tmp_path);
			return false;
		}
		total += (size_t)chunk;
	}
	close(fd);
	if (rename(tmp_path, target_path) == 0)
		return true;
	unlink(tmp_path);
	return false;
}

static cJSON *make_error(const char *msg)
{
	cJSON *obj = cJSON_CreateObject();
	cJSON_AddStringToObject(obj, "error", msg);
	return obj;
}

static cJSON *build_snapshot(void)
{
	cJSON *obj = cJSON_CreateObject();
#if defined(ALICEHUB_MODIFIER_SYSTEM4)
	char *raw = modifier_api_get_live_state_json();
	const char *game = modifier_api_current_game();
	cJSON_AddStringToObject(obj, "engine", "system4");
	cJSON_AddStringToObject(obj, "game", game ? game : "");
	cJSON_AddStringToObject(obj, "state", raw ? raw : "{}");
	cJSON_AddNumberToObject(obj, "speed", modifier_api_get_game_speed());
	cJSON_AddBoolToObject(obj, "skip", modifier_api_get_ctrl_skip());
	cJSON_AddBoolToObject(obj, "movieActive", modifier_api_is_movie_playing());
	cJSON_AddNumberToObject(obj, "movieSeq", (double)modifier_api_movie_playback_seq());
	cJSON_AddNumberToObject(obj, "locks", (game && game[0]) ? modifier_api_get_game_lock_mask(game) : 0);
	free(raw);
#elif defined(ALICEHUB_MODIFIER_SYSTEM35)
	char *raw = xsystem35_modifier_live_state();
	const char *game = xsystem35_modifier_current_game();
	cJSON_AddStringToObject(obj, "engine", "system35");
	cJSON_AddStringToObject(obj, "game", game ? game : "");
	cJSON_AddStringToObject(obj, "state", raw ? raw : "{}");
	cJSON_AddNumberToObject(obj, "speed", xsystem35_get_game_speed());
	cJSON_AddBoolToObject(obj, "skip", xsystem35_get_ctrl_skip());
	cJSON_AddBoolToObject(obj, "movieActive", false);
	cJSON_AddNumberToObject(obj, "movieSeq", 0);
	cJSON_AddNumberToObject(obj, "locks", xsystem35_modifier_get_locks());
	free(raw);
#else
	char *raw = alicehub_s3_live_state_json();
	const char *game = alicehub_s3_current_game();
	cJSON_AddStringToObject(obj, "engine", "system3");
	cJSON_AddStringToObject(obj, "game", game ? game : "");
	cJSON_AddStringToObject(obj, "state", raw ? raw : "{}");
	cJSON_AddNumberToObject(obj, "speed", 100);
	cJSON_AddBoolToObject(obj, "skip", false);
	cJSON_AddBoolToObject(obj, "movieActive", false);
	cJSON_AddNumberToObject(obj, "movieSeq", 0);
	cJSON_AddNumberToObject(obj, "locks", (game && game[0]) ? alicehub_s3_get_game_locks(game) : 0);
	free(raw);
#endif
	return obj;
}

static bool validate_optional_number(const cJSON *q, const char *key)
{
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(q, key);
	return !item || cJSON_IsNumber(item);
}

static int get_optional_int(const cJSON *q, const char *key, int fallback)
{
	const cJSON *item = cJSON_GetObjectItemCaseSensitive(q, key);
	return (item && cJSON_IsNumber(item)) ? item->valueint : fallback;
}

static cJSON *make_json_payload(char *raw, const char *fallback)
{
	cJSON *res = cJSON_CreateObject();
	cJSON_AddStringToObject(res, "json", (raw && raw[0]) ? raw : fallback);
	free(raw);
	return res;
}

#if !defined(ALICEHUB_MODIFIER_SYSTEM4)
static cJSON *make_screenshot_payload(bool ok, const char *path)
{
	cJSON *payload = cJSON_CreateObject();
	cJSON_AddBoolToObject(payload, "ok", ok);
	if (ok && path && path[0])
		cJSON_AddStringToObject(payload, "path", path);
	else if (!ok)
		cJSON_AddStringToObject(payload, "error", "capture_failed");
	char *raw = cJSON_PrintUnformatted(payload);
	cJSON_Delete(payload);
	return make_json_payload(raw, "{\"ok\":false,\"error\":\"capture_failed\"}");
}
#endif

static cJSON *handle_request(const cJSON *q)
{
	const cJSON *j_op = cJSON_GetObjectItemCaseSensitive(q, "op");
	if (!cJSON_IsString(j_op) || !j_op->valuestring || !j_op->valuestring[0])
		return make_error("Missing op");
	const char *op = j_op->valuestring;

	if (!validate_optional_number(q, "mask") ||
	    !validate_optional_number(q, "game") ||
	    !validate_optional_number(q, "font") ||
	    !validate_optional_number(q, "scrollbar") ||
	    !validate_optional_number(q, "speed") ||
	    !validate_optional_number(q, "master") ||
	    !validate_optional_number(q, "bgm") ||
	    !validate_optional_number(q, "se") ||
	    !validate_optional_number(q, "voice") ||
	    !validate_optional_number(q, "muteMask") ||
	    !validate_optional_number(q, "slot")) {
		return make_error("Invalid number");
	}
	const cJSON *j_enabled = cJSON_GetObjectItemCaseSensitive(q, "enabled");
	if (j_enabled && !cJSON_IsBool(j_enabled) && !cJSON_IsNumber(j_enabled))
		return make_error("Invalid boolean");

	const cJSON *j_game_id = cJSON_GetObjectItemCaseSensitive(q, "gameID");
	if (j_game_id && !cJSON_IsString(j_game_id))
		return make_error("Invalid game ID");

	int mask = get_optional_int(q, "mask", 0);

	if (strcmp(op, "state") == 0)
		return build_snapshot();

#if defined(ALICEHUB_MODIFIER_SYSTEM4)
	if (strcmp(op, "getControls") == 0) {
		cJSON *res = cJSON_CreateObject();
		const char *game = modifier_api_current_game();
		cJSON_AddStringToObject(res, "engine", "system4");
		cJSON_AddStringToObject(res, "game", game ? game : "");
		cJSON_AddNumberToObject(res, "speed", modifier_api_get_game_speed());
		cJSON_AddBoolToObject(res, "skip", modifier_api_get_ctrl_skip());
		cJSON_AddBoolToObject(res, "movieActive", modifier_api_is_movie_playing());
		cJSON_AddNumberToObject(res, "movieSeq", (double)modifier_api_movie_playback_seq());
		return res;
	}
	if (strcmp(op, "getLocks") == 0 || strcmp(op, "setLocks") == 0) {
		const cJSON *j_game = cJSON_GetObjectItemCaseSensitive(q, "game");
		if (!j_game || !cJSON_IsNumber(j_game))
			return make_error("Missing game");
		int game = j_game->valueint;
		if (game < MODIFIER_LOCK_RANCE10 || game > MODIFIER_LOCK_RANCE09)
			return make_error("Invalid game");
		cJSON *res = cJSON_CreateObject();
		if (strcmp(op, "getLocks") == 0) {
			cJSON_AddNumberToObject(res, "value", modifier_api_get_lock_mask((enum modifier_lock_game)game));
		} else {
			modifier_api_set_lock_mask((enum modifier_lock_game)game, mask);
			cJSON_AddNumberToObject(res, "value", modifier_api_get_lock_mask((enum modifier_lock_game)game));
		}
		return res;
	}
	if (strcmp(op, "getGameLocks") == 0 || strcmp(op, "setGameLocks") == 0) {
		if (!j_game_id || !j_game_id->valuestring || !j_game_id->valuestring[0])
			return make_error("Missing game ID");
		cJSON *res = cJSON_CreateObject();
		if (strcmp(op, "getGameLocks") == 0) {
			cJSON_AddNumberToObject(res, "value", modifier_api_get_game_lock_mask(j_game_id->valuestring));
		} else {
			modifier_api_set_game_lock_mask(j_game_id->valuestring, mask);
			cJSON_AddNumberToObject(res, "value", modifier_api_get_game_lock_mask(j_game_id->valuestring));
		}
		return res;
	}
	if (strcmp(op, "action") == 0) {
		const cJSON *j_action = cJSON_GetObjectItemCaseSensitive(q, "action");
		if (!j_action || !cJSON_IsObject(j_action))
			return make_error("Invalid action");
		char *raw = cJSON_PrintUnformatted(j_action);
		if (!raw)
			return make_error("Out of memory");
		modifier_api_apply_live_action(raw);
		free(raw);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "speed") == 0) {
		const cJSON *j_speed = cJSON_GetObjectItemCaseSensitive(q, "speed");
		if (!j_speed || !cJSON_IsNumber(j_speed))
			return make_error("Missing speed");
		modifier_api_set_game_speed(j_speed->valueint);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "value", modifier_api_get_game_speed());
		return res;
	}
	if (strcmp(op, "skip") == 0) {
		bool enabled = j_enabled && (cJSON_IsTrue(j_enabled) || (cJSON_IsNumber(j_enabled) && j_enabled->valueint != 0));
		modifier_api_set_ctrl_skip(enabled);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", modifier_api_get_ctrl_skip());
		return res;
	}
	if (strcmp(op, "skipMovie") == 0) {
		bool requested = modifier_api_request_movie_skip();
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", requested);
		cJSON_AddBoolToObject(res, "movieActive", modifier_api_is_movie_playing());
		return res;
	}
	if (strcmp(op, "scale") == 0 || strcmp(op, "fontAdjustments") == 0) {
		const cJSON *j_font = cJSON_GetObjectItemCaseSensitive(q, "font");
		const cJSON *j_sb = cJSON_GetObjectItemCaseSensitive(q, "scrollbar");
		const cJSON *j_ls = cJSON_GetObjectItemCaseSensitive(q, "letterSpacing");
		const cJSON *j_lh = cJSON_GetObjectItemCaseSensitive(q, "lineSpacing");
		const cJSON *j_og = cJSON_GetObjectItemCaseSensitive(q, "overflowGuard");
		int font = j_font ? j_font->valueint : modifier_api_get_font_scale();
		int sb = j_sb ? j_sb->valueint : modifier_api_get_scrollbar_scale();
		if (j_font || j_sb)
			modifier_api_set_ui_scale(font, sb);
		if (j_ls && cJSON_IsNumber(j_ls))
			modifier_api_set_letter_spacing(j_ls->valueint);
		if (j_lh && cJSON_IsNumber(j_lh))
			modifier_api_set_line_spacing(j_lh->valueint);
		if (j_og && (cJSON_IsBool(j_og) || cJSON_IsNumber(j_og))) {
			bool og = cJSON_IsTrue(j_og) || (cJSON_IsNumber(j_og) && j_og->valueint != 0);
			modifier_api_set_overflow_guard(og);
		}
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		cJSON_AddNumberToObject(res, "font", modifier_api_get_font_scale());
		cJSON_AddNumberToObject(res, "scrollbar", modifier_api_get_scrollbar_scale());
		cJSON_AddNumberToObject(res, "letterSpacing", modifier_api_get_letter_spacing());
		cJSON_AddNumberToObject(res, "lineSpacing", modifier_api_get_line_spacing());
		cJSON_AddBoolToObject(res, "overflowGuard", modifier_api_get_overflow_guard());
		return res;
	}
	if (strcmp(op, "getFontAdjustments") == 0) {
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "font", modifier_api_get_font_scale());
		cJSON_AddNumberToObject(res, "scrollbar", modifier_api_get_scrollbar_scale());
		cJSON_AddNumberToObject(res, "letterSpacing", modifier_api_get_letter_spacing());
		cJSON_AddNumberToObject(res, "lineSpacing", modifier_api_get_line_spacing());
		cJSON_AddBoolToObject(res, "overflowGuard", modifier_api_get_overflow_guard());
		return res;
	}
	if (strcmp(op, "reloadUpscaler") == 0 || strcmp(op, "setUpscaler") == 0) {
		const cJSON *j_cfg = cJSON_GetObjectItemCaseSensitive(q, "config");
		const cJSON *j_mode = cJSON_GetObjectItemCaseSensitive(q, "mode");
		bool ok = true;
		if (j_cfg && cJSON_IsObject(j_cfg)) {
			char *raw = cJSON_PrintUnformatted(j_cfg);
			ok = raw && modifier_api_set_upscaler_json(raw);
			free(raw);
		} else if (j_mode && cJSON_IsString(j_mode)) {
			char *raw = cJSON_PrintUnformatted(q);
			ok = raw && modifier_api_set_upscaler_json(raw);
			free(raw);
		} else {
			modifier_api_reload_upscaler();
		}
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", ok);
		return res;
	}
	if (strcmp(op, "getAudioMixer") == 0)
		return make_json_payload(modifier_api_get_audio_mixer_json(), "{\"supported\":false}");
	if (strcmp(op, "setAudioMixer") == 0) {
		modifier_api_set_audio_mixer(
			get_optional_int(q, "master", 100),
			get_optional_int(q, "bgm", 100),
			get_optional_int(q, "se", 100),
			get_optional_int(q, "voice", 100),
			(unsigned)get_optional_int(q, "muteMask", 0));
		cJSON *res = make_json_payload(modifier_api_get_audio_mixer_json(), "{\"supported\":true}");
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "quicksaveList") == 0)
		return make_json_payload(modifier_api_quicksave_list_json(), "{\"supported\":false,\"maxSlots\":0,\"slots\":[]}");
	if (strcmp(op, "quicksaveSave") == 0)
		return make_json_payload(modifier_api_quicksave_save(get_optional_int(q, "slot", 0)), "{\"ok\":false,\"error\":\"failed\"}");
	if (strcmp(op, "quicksaveLoad") == 0)
		return make_json_payload(modifier_api_quicksave_load(get_optional_int(q, "slot", 0)), "{\"ok\":false,\"error\":\"failed\"}");
	if (strcmp(op, "quicksaveDelete") == 0)
		return make_json_payload(modifier_api_quicksave_delete(get_optional_int(q, "slot", 0)), "{\"ok\":false,\"error\":\"failed\"}");
	if (strcmp(op, "screenshot") == 0) {
		const cJSON *j_path = cJSON_GetObjectItemCaseSensitive(q, "path");
		if (!j_path || !cJSON_IsString(j_path) || !j_path->valuestring || !j_path->valuestring[0])
			return make_error("Missing path");
		return make_json_payload(modifier_api_save_screenshot(j_path->valuestring), "{\"ok\":false,\"error\":\"failed\"}");
	}
	if (strcmp(op, "restart") == 0) {
		modifier_api_restart_game();
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "quit") == 0) {
		modifier_api_quit_game();
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	return make_error("Unsupported operation");
#elif defined(ALICEHUB_MODIFIER_SYSTEM35)
	if (strcmp(op, "getControls") == 0) {
		cJSON *res = cJSON_CreateObject();
		const char *game = xsystem35_modifier_current_game();
		cJSON_AddStringToObject(res, "engine", "system35");
		cJSON_AddStringToObject(res, "game", game ? game : "");
		cJSON_AddNumberToObject(res, "speed", xsystem35_get_game_speed());
		cJSON_AddBoolToObject(res, "skip", xsystem35_get_ctrl_skip());
		cJSON_AddBoolToObject(res, "movieActive", false);
		cJSON_AddNumberToObject(res, "movieSeq", 0);
		return res;
	}
	if (strcmp(op, "speed") == 0) {
		const cJSON *j_speed = cJSON_GetObjectItemCaseSensitive(q, "speed");
		if (!j_speed || !cJSON_IsNumber(j_speed))
			return make_error("Missing speed");
		xsystem35_set_game_speed(j_speed->valueint);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "value", xsystem35_get_game_speed());
		return res;
	}
	if (strcmp(op, "skip") == 0) {
		bool enabled = j_enabled && (cJSON_IsTrue(j_enabled) || (cJSON_IsNumber(j_enabled) && j_enabled->valueint != 0));
		xsystem35_set_ctrl_skip(enabled);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", xsystem35_get_ctrl_skip());
		return res;
	}
	if (strcmp(op, "scale") == 0 || strcmp(op, "fontAdjustments") == 0) {
		const cJSON *j_font = cJSON_GetObjectItemCaseSensitive(q, "font");
		const cJSON *j_ls = cJSON_GetObjectItemCaseSensitive(q, "letterSpacing");
		const cJSON *j_lh = cJSON_GetObjectItemCaseSensitive(q, "lineSpacing");
		const cJSON *j_og = cJSON_GetObjectItemCaseSensitive(q, "overflowGuard");
		if (j_font && cJSON_IsNumber(j_font))
			xsystem35_set_font_scale(j_font->valueint);
		if (j_ls && cJSON_IsNumber(j_ls))
			xsystem35_set_letter_spacing(j_ls->valueint);
		if (j_lh && cJSON_IsNumber(j_lh))
			xsystem35_set_line_spacing(j_lh->valueint);
		if (j_og && (cJSON_IsBool(j_og) || cJSON_IsNumber(j_og))) {
			bool og = cJSON_IsTrue(j_og) || (cJSON_IsNumber(j_og) && j_og->valueint != 0);
			xsystem35_set_overflow_guard(og);
		}
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		cJSON_AddNumberToObject(res, "font", xsystem35_get_font_scale());
		cJSON_AddNumberToObject(res, "letterSpacing", xsystem35_get_letter_spacing());
		cJSON_AddNumberToObject(res, "lineSpacing", xsystem35_get_line_spacing());
		cJSON_AddBoolToObject(res, "overflowGuard", xsystem35_get_overflow_guard());
		return res;
	}
	if (strcmp(op, "getFontAdjustments") == 0) {
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "font", xsystem35_get_font_scale());
		cJSON_AddNumberToObject(res, "letterSpacing", xsystem35_get_letter_spacing());
		cJSON_AddNumberToObject(res, "lineSpacing", xsystem35_get_line_spacing());
		cJSON_AddBoolToObject(res, "overflowGuard", xsystem35_get_overflow_guard());
		return res;
	}
	if (strcmp(op, "reloadUpscaler") == 0 || strcmp(op, "setUpscaler") == 0) {
		const cJSON *j_cfg = cJSON_GetObjectItemCaseSensitive(q, "config");
		const cJSON *src = (j_cfg && cJSON_IsObject(j_cfg)) ? j_cfg
			: (cJSON_IsString(cJSON_GetObjectItemCaseSensitive(q, "mode")) ? q : NULL);
		if (src) {
			struct xsystem35_upscaler_config cfg;
			memset(&cfg, 0, sizeof(cfg));
			const cJSON *m = cJSON_GetObjectItemCaseSensitive(src, "mode");
			snprintf(cfg.mode, sizeof(cfg.mode), "%s", (m && cJSON_IsString(m) && m->valuestring && m->valuestring[0]) ? m->valuestring : "default");
			const cJSON *v;
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "strength")) && cJSON_IsNumber(v)) { cfg.has_strength = true; cfg.strength = v->valueint; }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "deblur")) && cJSON_IsNumber(v)) { cfg.has_deblur = true; cfg.deblur = v->valueint; }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "edgeThreshold")) && cJSON_IsNumber(v)) { cfg.has_edge_threshold = true; cfg.edge_threshold = v->valueint; }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "softness")) && cJSON_IsNumber(v)) { cfg.has_softness = true; cfg.softness = v->valueint; }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "antiRing")) && (cJSON_IsBool(v) || cJSON_IsNumber(v))) { cfg.has_anti_ring = true; cfg.anti_ring = cJSON_IsBool(v) ? (cJSON_IsTrue(v) ? 1 : 0) : (v->valueint != 0 ? 1 : 0); }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "vibrance")) && cJSON_IsNumber(v)) { cfg.has_vibrance = true; cfg.vibrance = v->valueint; }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "gamma")) && cJSON_IsNumber(v)) { cfg.has_gamma = true; cfg.gamma_pct = v->valueint; }
			if ((v = cJSON_GetObjectItemCaseSensitive(src, "minScale")) && cJSON_IsNumber(v)) { cfg.has_min_scale = true; cfg.min_scale_pct = v->valueint; }
			xsystem35_set_upscaler_config(&cfg);
		} else {
			xsystem35_reload_upscaler();
		}
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "getLocks") == 0 || strcmp(op, "getGameLocks") == 0) {
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "value", xsystem35_modifier_get_locks());
		return res;
	}
	if (strcmp(op, "setLocks") == 0 || strcmp(op, "setGameLocks") == 0) {
		xsystem35_modifier_set_locks(mask);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "value", xsystem35_modifier_get_locks());
		return res;
	}
	if (strcmp(op, "action35") == 0) {
		const cJSON *j_action = cJSON_GetObjectItemCaseSensitive(q, "action");
		if (!j_action || !cJSON_IsString(j_action) || !j_action->valuestring)
			return make_error("Invalid action");
		xsystem35_modifier_apply_action(j_action->valuestring);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "getAudioMixer") == 0)
		return make_json_payload(xsystem35_get_audio_mixer_json(), "{\"supported\":false}");
	if (strcmp(op, "setAudioMixer") == 0) {
		xsystem35_set_audio_mixer(
			get_optional_int(q, "master", 100),
			get_optional_int(q, "bgm", 100),
			get_optional_int(q, "se", 100),
			get_optional_int(q, "voice", 100),
			(unsigned)get_optional_int(q, "muteMask", 0));
		cJSON *res = make_json_payload(xsystem35_get_audio_mixer_json(), "{\"supported\":true}");
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "quicksaveList") == 0)
		return make_json_payload(NULL, "{\"supported\":false,\"maxSlots\":0,\"slots\":[]}");
	if (strcmp(op, "quicksaveSave") == 0 || strcmp(op, "quicksaveLoad") == 0 || strcmp(op, "quicksaveDelete") == 0)
		return make_json_payload(NULL, "{\"ok\":false,\"error\":\"unsupported\"}");
	if (strcmp(op, "screenshot") == 0) {
		const cJSON *j_path = cJSON_GetObjectItemCaseSensitive(q, "path");
		if (!j_path || !cJSON_IsString(j_path) || !j_path->valuestring || !j_path->valuestring[0])
			return make_error("Missing path");
		return make_screenshot_payload(xsystem35_save_screenshot(j_path->valuestring), j_path->valuestring);
	}
	if (strcmp(op, "restart") == 0) {
		xsystem35_modifier_apply_action("sys35_restart_game");
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "quit") == 0) {
		xsystem35_modifier_apply_action("sys35_quit_game");
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	return make_error("Unsupported operation");
#else
	if (strcmp(op, "getControls") == 0) {
		cJSON *res = cJSON_CreateObject();
		const char *game = alicehub_s3_current_game();
		cJSON_AddStringToObject(res, "engine", "system3");
		cJSON_AddStringToObject(res, "game", game ? game : "");
		cJSON_AddNumberToObject(res, "speed", 100);
		cJSON_AddBoolToObject(res, "skip", false);
		cJSON_AddBoolToObject(res, "movieActive", false);
		cJSON_AddNumberToObject(res, "movieSeq", 0);
		return res;
	}
	if (strcmp(op, "getLocks") == 0 || strcmp(op, "getGameLocks") == 0) {
		const cJSON *j_gid = j_game_id ? j_game_id : cJSON_GetObjectItemCaseSensitive(q, "gameId");
		const char *gid = (j_gid && cJSON_IsString(j_gid) && j_gid->valuestring && j_gid->valuestring[0])
			? j_gid->valuestring
			: alicehub_s3_current_game();
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "value", (gid && gid[0]) ? alicehub_s3_get_game_locks(gid) : 0);
		return res;
	}
	if (strcmp(op, "setLocks") == 0 || strcmp(op, "setGameLocks") == 0) {
		const cJSON *j_gid = j_game_id ? j_game_id : cJSON_GetObjectItemCaseSensitive(q, "gameId");
		const char *gid = (j_gid && cJSON_IsString(j_gid) && j_gid->valuestring && j_gid->valuestring[0])
			? j_gid->valuestring
			: alicehub_s3_current_game();
		if (gid && gid[0])
			alicehub_s3_set_game_locks(gid, mask);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddNumberToObject(res, "value", (gid && gid[0]) ? alicehub_s3_get_game_locks(gid) : 0);
		return res;
	}
	if (strcmp(op, "action35") == 0) {
		const cJSON *j_action = cJSON_GetObjectItemCaseSensitive(q, "action");
		if (!j_action || !cJSON_IsString(j_action) || !j_action->valuestring)
			return make_error("Invalid action");
		alicehub_s3_apply_action(j_action->valuestring);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "getAudioMixer") == 0)
		return make_json_payload(NULL, "{\"supported\":false}");
	if (strcmp(op, "setAudioMixer") == 0) {
		cJSON *res = make_json_payload(NULL, "{\"supported\":false}");
		cJSON_AddBoolToObject(res, "value", false);
		return res;
	}
	if (strcmp(op, "quicksaveList") == 0)
		return make_json_payload(NULL, "{\"supported\":false,\"maxSlots\":0,\"slots\":[]}");
	if (strcmp(op, "quicksaveSave") == 0 || strcmp(op, "quicksaveLoad") == 0 || strcmp(op, "quicksaveDelete") == 0)
		return make_json_payload(NULL, "{\"ok\":false,\"error\":\"unsupported\"}");
	if (strcmp(op, "screenshot") == 0) {
		const cJSON *j_path = cJSON_GetObjectItemCaseSensitive(q, "path");
		if (!j_path || !cJSON_IsString(j_path) || !j_path->valuestring || !j_path->valuestring[0])
			return make_error("Missing path");
		return make_screenshot_payload(alicehub_s3_save_screenshot(j_path->valuestring), j_path->valuestring);
	}
	if (strcmp(op, "restart") == 0) {
		alicehub_s3_request_restart();
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (strcmp(op, "quit") == 0) {
		alicehub_s3_apply_action("sys3_quit_game");
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	return make_error("Unsupported operation");
#endif
}


/* ---- Privacy ("boss key") support for the KDE client ------------------------------------
 * The worker thread only records the request; the engine main thread applies it from
 * switch_menu_poll() (called every frame by all three Linux engines), because SDL window
 * and audio calls must stay on the thread that owns them. While hidden the main thread
 * idles here, so the game is paused as well. */
static atomic_int g_visibility_request; /* 0 = visible, 1 = hidden */
static atomic_bool g_visibility_applied;

static void desktop_set_visibility(bool hidden)
{
	static Uint32 hidden_windows[16];
	static SDL_AudioDeviceID paused_devices[16];
	static int hidden_count, paused_count;
	if (hidden) {
		hidden_count = paused_count = 0;
		for (Uint32 id = 1; id <= 32 && hidden_count < 16; id++) {
			SDL_Window *w = SDL_GetWindowFromID(id);
			if (w && (SDL_GetWindowFlags(w) & SDL_WINDOW_SHOWN)) {
				SDL_HideWindow(w);
				hidden_windows[hidden_count++] = id;
			}
		}
		for (SDL_AudioDeviceID dev = 1; dev <= 16 && paused_count < 16; dev++) {
			if (SDL_GetAudioDeviceStatus(dev) == SDL_AUDIO_PLAYING) {
				SDL_PauseAudioDevice(dev, 1);
				paused_devices[paused_count++] = dev;
			}
		}
	} else {
		for (int i = 0; i < hidden_count; i++) {
			SDL_Window *w = SDL_GetWindowFromID(hidden_windows[i]);
			if (w) {
				SDL_ShowWindow(w);
				SDL_RaiseWindow(w);
			}
		}
		for (int i = 0; i < paused_count; i++)
			SDL_PauseAudioDevice(paused_devices[i], 0);
		hidden_count = paused_count = 0;
	}
}

void alicehub_desktop_visibility_poll(void)
{
	if (!g_worker_started || !atomic_load(&g_visibility_request))
		return;
	desktop_set_visibility(true);
	atomic_store(&g_visibility_applied, true);
	const struct timespec delay = { 0, 50 * 1000000L };
	bool quitting = false;
	while (atomic_load(&g_visibility_request)) {
		nanosleep(&delay, NULL);
		SDL_PumpEvents();
		/* Drop input that arrives while hidden so it is not replayed on restore. */
		SDL_FlushEvents(SDL_KEYDOWN, SDL_CONTROLLERSENSORUPDATE);
		if (SDL_HasEvent(SDL_QUIT)) {
			quitting = true;
			break;
		}
	}
	if (quitting) {
		atomic_store(&g_visibility_request, 0);
		atomic_store(&g_visibility_applied, false);
		return;
	}
	desktop_set_visibility(false);
	atomic_store(&g_visibility_applied, false);
}

static cJSON *handle_desktop_request(const cJSON *q)
{
	const cJSON *j_op = cJSON_GetObjectItemCaseSensitive(q, "op");
	const char *op = cJSON_IsString(j_op) && j_op->valuestring ? j_op->valuestring : "";
	if (!strcmp(op, "hide") || !strcmp(op, "show")) {
		atomic_store(&g_visibility_request, !strcmp(op, "hide") ? 1 : 0);
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "value", true);
		return res;
	}
	if (!strcmp(op, "visibility")) {
		cJSON *res = cJSON_CreateObject();
		cJSON_AddBoolToObject(res, "requested", atomic_load(&g_visibility_request) != 0);
		cJSON_AddBoolToObject(res, "hidden", atomic_load(&g_visibility_applied));
		return res;
	}
	return handle_request(q);
}

static void *modifier_ipc_worker(void *unused)
{
	(void)unused;
	char req_path[4200];
	char resp_path[4200];
	if (!build_ipc_path(req_path, sizeof(req_path), "modifier-request.json") ||
	    !build_ipc_path(resp_path, sizeof(resp_path), "modifier-response.json"))
		return NULL;

	char last_id[128] = {0};
	bool has_last_stat = false;
	ino_t last_ino = 0;
	off_t last_size = 0;
	struct timespec last_mtime = {0, 0};
	struct timespec last_ctime = {0, 0};
	const struct timespec delay = { 0, IPC_POLL_INTERVAL_MS * 1000000L };

	for (;;) {
		struct stat st;
		if (stat(req_path, &st) != 0 || !S_ISREG(st.st_mode) ||
		    st.st_size <= 0 || (uint64_t)st.st_size > IPC_MAX_REQUEST_BYTES) {
			nanosleep(&delay, NULL);
			continue;
		}
#if defined(__APPLE__) || defined(__FreeBSD__)
		const struct timespec cur_mtime = st.st_mtimespec;
		const struct timespec cur_ctime = st.st_ctimespec;
#else
		const struct timespec cur_mtime = st.st_mtim;
		const struct timespec cur_ctime = st.st_ctim;
#endif
		if (has_last_stat &&
		    st.st_ino == last_ino &&
		    st.st_size == last_size &&
		    cur_mtime.tv_sec == last_mtime.tv_sec &&
		    cur_mtime.tv_nsec == last_mtime.tv_nsec &&
		    cur_ctime.tv_sec == last_ctime.tv_sec &&
		    cur_ctime.tv_nsec == last_ctime.tv_nsec) {
			nanosleep(&delay, NULL);
			continue;
		}

		char *raw = read_file_utf8_shared(req_path, IPC_MAX_REQUEST_BYTES);
		if (raw) {
			cJSON *q = cJSON_Parse(raw);
			free(raw);
			if (q && cJSON_IsObject(q)) {
				const cJSON *j_id = cJSON_GetObjectItemCaseSensitive(q, "id");
				const cJSON *j_op = cJSON_GetObjectItemCaseSensitive(q, "op");
				const cJSON *j_exp = cJSON_GetObjectItemCaseSensitive(q, "expires");
				if (cJSON_IsString(j_id) && j_id->valuestring && j_id->valuestring[0] &&
				    cJSON_IsString(j_op) && j_op->valuestring &&
				    cJSON_IsNumber(j_exp)) {
					if (strncmp(j_id->valuestring, last_id, sizeof(last_id)) == 0) {
						last_ino = st.st_ino;
						last_size = st.st_size;
						last_mtime = cur_mtime;
						last_ctime = cur_ctime;
						has_last_stat = true;
					} else {
						char req_id[128];
						snprintf(req_id, sizeof(req_id), "%s", j_id->valuestring);
						cJSON *reply = (j_exp->valuedouble < unix_time_now_seconds())
							? make_error("Request expired")
							: handle_desktop_request(q);
						if (reply) {
							cJSON_AddStringToObject(reply, "id", req_id);
							char *out = cJSON_PrintUnformatted(reply);
							cJSON_Delete(reply);
							if (out) {
								bool wrote = write_file_atomic(resp_path, out, strlen(out));
								free(out);
								if (wrote) {
									snprintf(last_id, sizeof(last_id), "%s", req_id);
									last_ino = st.st_ino;
									last_size = st.st_size;
									last_mtime = cur_mtime;
									last_ctime = cur_ctime;
									has_last_stat = true;
								}
							}
						}
					}
				}
			}
			cJSON_Delete(q);
		}
		nanosleep(&delay, NULL);
	}
	return NULL;
}

__attribute__((constructor)) static void start_posix_modifier_ipc(void)
{
#if defined(ALICEHUB_MODIFIER_SYSTEM4)
	const char *env_speed = getenv("ALICEHUB_GAME_SPEED");
	if (env_speed && env_speed[0]) {
		int speed = atoi(env_speed);
		if (speed >= 50 && speed <= 500)
			modifier_api_set_game_speed(speed);
	}
	const char *env_skip = getenv("ALICEHUB_CTRL_SKIP");
	if (env_skip && (strcmp(env_skip, "1") == 0 || strcmp(env_skip, "true") == 0))
		modifier_api_set_ctrl_skip(true);
#elif defined(ALICEHUB_MODIFIER_SYSTEM35)
	const char *env_speed = getenv("ALICEHUB_GAME_SPEED");
	if (env_speed && env_speed[0]) {
		int speed = atoi(env_speed);
		if (speed >= 50 && speed <= 500)
			xsystem35_set_game_speed(speed);
	}
	const char *env_s35_locks = getenv("ALICEHUB_S35_LOCK_MASK");
	if (env_s35_locks && env_s35_locks[0])
		xsystem35_modifier_set_locks(atoi(env_s35_locks));
#endif

	const char *dir = getenv("ALICEHUB_RUNTIME_IPC_DIR");
	if (!dir || dir[0] != '/' || strlen(dir) >= sizeof(g_ipc_dir))
		return;
	snprintf(g_ipc_dir, sizeof(g_ipc_dir), "%s", dir);
	pthread_t thread;
	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	g_worker_started = pthread_create(&thread, &attr, modifier_ipc_worker, NULL) == 0;
	pthread_attr_destroy(&attr);
}

#endif /* !_WIN32 */
