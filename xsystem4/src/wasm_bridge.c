/* Copyright (C) 2026 AliceHub Contributors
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

#ifdef __EMSCRIPTEN__

#include <emscripten.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "gfx/gfx.h"
#include "http_downloader.h"
#include "input.h"
#include "mixer.h"
#include "modifier_api.h"
#include "quicksave.h"
#include "vm.h"
#include "xsystem4.h"

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_speed(int pct)
{
	vm_set_game_speed_percent(pct);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_speed(void)
{
	return vm_get_game_speed_percent();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_ctrl_skip(int enabled)
{
	input_set_touch_ctrl_skip(enabled != 0);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_ctrl_skip(void)
{
	return input_get_touch_ctrl_skip() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_save_screenshot(const char *path)
{
	if (!path || !*path)
		return 0;
	return gfx_save_clean_screenshot(path) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_key(int vk, int pressed)
{
	key_set_injected((enum sact_keycode)vk, pressed != 0);
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_backgrounded(int bg)
{
	mixer_set_app_backgrounded(bg != 0);
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_restart(void)
{
	modifier_api_restart_game();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_audio_mixer(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask)
{
	modifier_api_set_audio_mixer(master_pct, bgm_pct, se_pct, voice_pct, mute_mask);
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_get_audio_mixer_json(void)
{
	return modifier_api_get_audio_mixer_json();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_ui_scale(int font_pct, int scrollbar_pct)
{
	modifier_api_set_ui_scale(font_pct, scrollbar_pct);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_font_scale(void)
{
	return modifier_api_get_font_scale();
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_scrollbar_scale(void)
{
	return modifier_api_get_scrollbar_scale();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_letter_spacing(int pct)
{
	modifier_api_set_letter_spacing(pct);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_letter_spacing(void)
{
	return modifier_api_get_letter_spacing();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_line_spacing(int pct)
{
	modifier_api_set_line_spacing(pct);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_line_spacing(void)
{
	return modifier_api_get_line_spacing();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_overflow_guard(int enabled)
{
	modifier_api_set_overflow_guard(enabled != 0);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_overflow_guard(void)
{
	return modifier_api_get_overflow_guard() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_wasm_set_text_capture(int enabled)
{
	alicehub_xsystem4_set_text_capture_enabled(enabled != 0);
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_wasm_poll_captured_text(int64_t after_seq)
{
	return alicehub_xsystem4_poll_captured_text(after_seq);
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_wasm_set_ai_enabled(int enabled, int prefetch)
{
	alicehub_xsystem4_set_ai_enabled(enabled != 0, prefetch != 0);
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_wasm_submit_ai_translation(const char *source_utf8, const char *translated_utf8)
{
	alicehub_xsystem4_submit_ai_translation(source_utf8, translated_utf8);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_export_pc_save_file(const char *src_path, const char *dst_path)
{
	return modifier_api_export_pc_save_file(src_path, dst_path) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_read_local_save_summary(const char *path)
{
	return modifier_api_read_local_save_summary(path);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_write_local_save_mod(const char *path, const char *mod_json)
{
	return modifier_api_write_local_save_mod(path, mod_json) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_read_global_save_summary(const char *global_path, const char *collection_path)
{
	return modifier_api_read_global_save_summary(global_path, collection_path);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_write_global_save_mod(const char *global_path, const char *collection_path, const char *mod_json)
{
	return modifier_api_write_global_save_mod(global_path, collection_path, mod_json) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_set_upscaler_json(const char *json)
{
	return modifier_api_set_upscaler_json(json) ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_quicksave_list_json(void)
{
	return quicksave_list_json();
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_quicksave_enqueue(int is_load, int slot)
{
	char err[128] = {0};
	bool ok = quicksave_enqueue_async(is_load != 0, slot, err, sizeof(err));
	cJSON *root = cJSON_CreateObject();
	cJSON_AddBoolToObject(root, "ok", ok);
	cJSON_AddBoolToObject(root, "isLoad", is_load != 0);
	cJSON_AddNumberToObject(root, "slot", slot);
	if (!ok && err[0])
		cJSON_AddStringToObject(root, "error", err);
	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	return out ? out : strdup("{\"ok\":false,\"error\":\"oom\"}");
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_quicksave_poll_json(void)
{
	bool ok = false;
	bool is_load = false;
	int slot = 0;
	char err[128] = {0};
	bool ready = quicksave_take_async_result(&ok, &is_load, &slot, err, sizeof(err));
	cJSON *root = cJSON_CreateObject();
	cJSON_AddBoolToObject(root, "ready", ready);
	if (ready) {
		cJSON_AddBoolToObject(root, "ok", ok);
		cJSON_AddBoolToObject(root, "isLoad", is_load);
		cJSON_AddNumberToObject(root, "slot", slot);
		if (!ok && err[0])
			cJSON_AddStringToObject(root, "error", err);
	}
	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	return out ? out : strdup("{\"ready\":false}");
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_quicksave_delete_json(int slot)
{
	return quicksave_delete_json(slot);
}

EMSCRIPTEN_KEEPALIVE
const char *alicehub_xsystem4_modifier_current_game(void)
{
	return modifier_api_current_game();
}

EMSCRIPTEN_KEEPALIVE
char *alicehub_xsystem4_modifier_get_state_json(void)
{
	return modifier_api_get_live_state_json();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_modifier_apply_action(const char *action_json)
{
	modifier_api_apply_live_action(action_json);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_modifier_get_lock_mask(const char *game_id)
{
	return modifier_api_get_game_lock_mask(game_id);
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_modifier_set_lock_mask(const char *game_id, int mask)
{
	modifier_api_set_game_lock_mask(game_id, mask);
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_is_movie_playing(void)
{
	return modifier_api_is_movie_playing() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_skip_movie(void)
{
	return modifier_api_request_movie_skip() ? 1 : 0;
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_logical_width(void)
{
	return gfx_get_logical_width();
}

EMSCRIPTEN_KEEPALIVE
int alicehub_xsystem4_get_logical_height(void)
{
	return gfx_get_logical_height();
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_set_display_size(int w, int h)
{
	gfx_request_display_size(w, h);
}

EMSCRIPTEN_KEEPALIVE
void alicehub_xsystem4_http_complete_wasm(uint32_t req_id, int ok, const uint8_t *data, int len)
{
	size_t slen = len > 0 ? (size_t)len : 0;
	alicehub_xsystem4_http_complete(req_id, ok != 0, data, slen);
}

#endif /* __EMSCRIPTEN__ */
