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
#include "input.h"
#include "mixer.h"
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
	input_set_touch_ctrl_skip(false);
	vm_request_reset();
}

#endif /* __EMSCRIPTEN__ */
