/*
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

#include "config.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "sdl_compat.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "event.h"
#include "portab.h"
#include "system.h"
#include "debugger.h"
#include "nact.h"
#include "gfx.h"
#include "scheduler.h"
#include "menu.h"
#include "modal.h"
#include "input.h"
#include "msgskip.h"
#include "hacks.h"
#include "volume.h"
#include "mixer.h"
#include "alicehub_bridge.h"
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
#include "hub/controller_runtime.h"
#endif
#ifdef ALICEHUB_VITA
#include <math.h>
#include "hub/platform.h"
#endif
#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__)
#include "hub/runtime_menu.h"
#include "hub/runtime_menu_engines.h"
#include "gfx_private.h"
#endif
#ifdef ALICEHUB_OHOS
#include <dlfcn.h>
#endif
#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__) || defined(ALICEHUB_OHOS) || defined(__EMSCRIPTEN__)
#include "escalayer_modifier.h"
#endif

static void get_event(void);
static void publish_mouse_position(int x, int y);
static void keyEventProsess(SDL_KeyboardEvent *e, bool pressed);
static void reset_touch_input_state(bool emit_release);

static uint32_t custom_event_type = (uint32_t)-1;

enum CustomEventCode {
	SIMULATE_RIGHT_BUTTON,
	DEBUGGER_COMMAND,
	WIN_MENU_COMMAND,
	VIRTUAL_MENU_COMMAND,
};

static SDL_Point mouse_pos;
static int mouseb;
static int mouse_wheel_up, mouse_wheel_down;
static bool RawKeyInfo[NUM_KEYCODES];

/* SDL Joystick */
static int joyinfo=0;

static int keytable[SDL_SCANCODE_COUNT] = {
	[SDL_SCANCODE_A] = KEY_A,
	[SDL_SCANCODE_B] = KEY_B,
	[SDL_SCANCODE_C] = KEY_C,
	[SDL_SCANCODE_D] = KEY_D,
	[SDL_SCANCODE_E] = KEY_E,
	[SDL_SCANCODE_F] = KEY_F,
	[SDL_SCANCODE_G] = KEY_G,
	[SDL_SCANCODE_H] = KEY_H,
	[SDL_SCANCODE_I] = KEY_I,
	[SDL_SCANCODE_J] = KEY_J,
	[SDL_SCANCODE_K] = KEY_K,
	[SDL_SCANCODE_L] = KEY_L,
	[SDL_SCANCODE_M] = KEY_M,
	[SDL_SCANCODE_N] = KEY_N,
	[SDL_SCANCODE_O] = KEY_O,
	[SDL_SCANCODE_P] = KEY_P,
	[SDL_SCANCODE_Q] = KEY_Q,
	[SDL_SCANCODE_R] = KEY_R,
	[SDL_SCANCODE_S] = KEY_S,
	[SDL_SCANCODE_T] = KEY_T,
	[SDL_SCANCODE_U] = KEY_U,
	[SDL_SCANCODE_V] = KEY_V,
	[SDL_SCANCODE_W] = KEY_W,
	[SDL_SCANCODE_X] = KEY_X,
	[SDL_SCANCODE_Y] = KEY_Y,
	[SDL_SCANCODE_Z] = KEY_Z,
	[SDL_SCANCODE_1] = KEY_1,
	[SDL_SCANCODE_2] = KEY_2,
	[SDL_SCANCODE_3] = KEY_3,
	[SDL_SCANCODE_4] = KEY_4,
	[SDL_SCANCODE_5] = KEY_5,
	[SDL_SCANCODE_6] = KEY_6,
	[SDL_SCANCODE_7] = KEY_7,
	[SDL_SCANCODE_8] = KEY_8,
	[SDL_SCANCODE_9] = KEY_9,
	[SDL_SCANCODE_0] = KEY_0,
	[SDL_SCANCODE_RETURN] = KEY_RETURN,
	[SDL_SCANCODE_ESCAPE] = KEY_ESCAPE,
	[SDL_SCANCODE_BACKSPACE] = KEY_BACKSPACE,
	[SDL_SCANCODE_TAB] = KEY_TAB,
	[SDL_SCANCODE_SPACE] = KEY_SPACE,
	// SDL_SCANCODE_MINUS
	// SDL_SCANCODE_EQUALS
	// SDL_SCANCODE_LEFTBRACKET
	// SDL_SCANCODE_RIGHTBRACKET
	// SDL_SCANCODE_BACKSLASH
	// SDL_SCANCODE_NONUSHASH
	// SDL_SCANCODE_SEMICOLON
	// SDL_SCANCODE_APOSTROPHE
	// SDL_SCANCODE_GRAVE
	// SDL_SCANCODE_COMMA
	// SDL_SCANCODE_PERIOD
	// SDL_SCANCODE_SLASH
	[SDL_SCANCODE_CAPSLOCK] = KEY_CAPSLOCK,
	[SDL_SCANCODE_F1] = KEY_F1,
	[SDL_SCANCODE_F2] = KEY_F2,
	[SDL_SCANCODE_F3] = KEY_F3,
	[SDL_SCANCODE_F4] = KEY_F4,
	[SDL_SCANCODE_F5] = KEY_F5,
	[SDL_SCANCODE_F6] = KEY_F6,
	[SDL_SCANCODE_F7] = KEY_F7,
	[SDL_SCANCODE_F8] = KEY_F8,
	[SDL_SCANCODE_F9] = KEY_F9,
	[SDL_SCANCODE_F10] = KEY_F10,
	[SDL_SCANCODE_F11] = KEY_F11,
	[SDL_SCANCODE_F12] = KEY_F12,
	[SDL_SCANCODE_PRINTSCREEN] = KEY_PRINTSCREEN,
	[SDL_SCANCODE_SCROLLLOCK] = KEY_SCROLLLOCK,
	[SDL_SCANCODE_PAUSE] = KEY_PAUSE,
	[SDL_SCANCODE_INSERT] = KEY_INSERT,
	[SDL_SCANCODE_HOME] = KEY_HOME,
	[SDL_SCANCODE_PAGEUP] = KEY_PAGEUP,
	[SDL_SCANCODE_DELETE] = KEY_DELETE,
	[SDL_SCANCODE_END] = KEY_END,
	[SDL_SCANCODE_PAGEDOWN] = KEY_PAGEDOWN,
	[SDL_SCANCODE_RIGHT] = KEY_RIGHT,
	[SDL_SCANCODE_LEFT] = KEY_LEFT,
	[SDL_SCANCODE_DOWN] = KEY_DOWN,
	[SDL_SCANCODE_UP] = KEY_UP,
	[SDL_SCANCODE_KP_DIVIDE] = KEY_PAD_DIVIDE,
	[SDL_SCANCODE_KP_MULTIPLY] = KEY_PAD_MULTIPLY,
	[SDL_SCANCODE_KP_MINUS] = KEY_PAD_MINUS,
	[SDL_SCANCODE_KP_PLUS] = KEY_PAD_PLUS,
	[SDL_SCANCODE_KP_ENTER] = KEY_RETURN,
	[SDL_SCANCODE_KP_1] = KEY_PAD_1,
	[SDL_SCANCODE_KP_2] = KEY_PAD_2,
	[SDL_SCANCODE_KP_3] = KEY_PAD_3,
	[SDL_SCANCODE_KP_4] = KEY_PAD_4,
	[SDL_SCANCODE_KP_5] = KEY_PAD_5,
	[SDL_SCANCODE_KP_6] = KEY_PAD_6,
	[SDL_SCANCODE_KP_7] = KEY_PAD_7,
	[SDL_SCANCODE_KP_8] = KEY_PAD_8,
	[SDL_SCANCODE_KP_9] = KEY_PAD_9,
	[SDL_SCANCODE_KP_0] = KEY_PAD_0,
	[SDL_SCANCODE_KP_PERIOD] = KEY_PAD_PERIOD,
	[SDL_SCANCODE_KP_EQUALS] = KEY_PAD_EQUALS,
	[SDL_SCANCODE_F13] = KEY_F13,
	[SDL_SCANCODE_F14] = KEY_F14,
	[SDL_SCANCODE_F15] = KEY_F15,
	[SDL_SCANCODE_F16] = KEY_F16,
	[SDL_SCANCODE_F17] = KEY_F17,
	[SDL_SCANCODE_F18] = KEY_F18,
	[SDL_SCANCODE_F19] = KEY_F19,
	[SDL_SCANCODE_F20] = KEY_F20,
	[SDL_SCANCODE_F21] = KEY_F21,
	[SDL_SCANCODE_F22] = KEY_F22,
	[SDL_SCANCODE_F23] = KEY_F23,
	[SDL_SCANCODE_F24] = KEY_F24,
	[SDL_SCANCODE_EXECUTE] = KEY_EXECUTE,
	[SDL_SCANCODE_HELP] = KEY_HELP,
	[SDL_SCANCODE_SELECT] = KEY_SELECT,
	[SDL_SCANCODE_CLEAR] = KEY_CLEAR,
	[SDL_SCANCODE_SEPARATOR] = KEY_SEPARATOR,
	[SDL_SCANCODE_LCTRL] = KEY_CTRL,
	[SDL_SCANCODE_LSHIFT] = KEY_SHIFT,
	[SDL_SCANCODE_LALT] = KEY_ALT,
	[SDL_SCANCODE_RCTRL] = KEY_CTRL,
	[SDL_SCANCODE_RSHIFT] = KEY_SHIFT,
	[SDL_SCANCODE_RALT] = KEY_ALT,
};

static int joy_device_index = -1;
static SDL_Joystick *js;
#ifdef ALICEHUB_LINUX
static SDL_GameController *gc;
#endif
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
static uint32_t switch_joy_buttons;
#endif

// id is a device index in SDL2, and an instance ID in SDL3.
static bool joy_open(int id) {
	if (js)
		return false;

#if XSYSTEM35_SDL_VERSION == 2
#ifdef ALICEHUB_LINUX
	if (SDL_IsGameController(id))
		gc = SDL_GameControllerOpen(id);
	js = gc ? SDL_GameControllerGetJoystick(gc) : SDL_JoystickOpen(id);
#else
	js = SDL_JoystickOpen(id);
#endif
#else
	js = SDL_OpenJoystick(id);
#endif
	if (!js) {
#ifdef ALICEHUB_LINUX
		if (gc) {
			SDL_GameControllerClose(gc);
			gc = NULL;
		}
#endif
		return false;
	}

	const char *name = SDL_GetJoystickName(js);
	int axes = SDL_GetNumJoystickAxes(js);
	int buttons = SDL_GetNumJoystickButtons(js);
	SDL_SetJoystickEventsEnabled(true);
	NOTICE("SDL joystick '%s' %d axes %d buttons", name, axes, buttons);
	return true;
}

static bool joy_init(void) {
#ifdef ALICEHUB_OHOS
	/* HarmonyOS NEXT SDL3 is built with -DSDL_JOYSTICK=OFF; avoid leaving a stale SDL error. */
	return false;
#endif
#ifdef ALICEHUB_VITA
	// Reopening a gamepad must not increase SDL's subsystem reference count.
	if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER))
		SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
#elif defined(ALICEHUB_LINUX)
	SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
#else
	SDL_Init(SDL_INIT_JOYSTICK);
#endif

#if XSYSTEM35_SDL_VERSION == 2
	if (joy_device_index >= 0)
		return joy_open(joy_device_index);

	for (int i = 0; i < SDL_NumJoysticks(); i++) {
		if (joy_open(i))
			return true;
	}
	return false;
#else
	int count = 0;
	SDL_JoystickID *ids = SDL_GetJoysticks(&count);
	bool opened = false;
	if (joy_device_index >= 0) {
		if (joy_device_index < count)
			opened = joy_open(ids[joy_device_index]);
	} else {
		for (int i = 0; i < count && !opened; i++)
			opened = joy_open(ids[i]);
	}
	SDL_free(ids);
	return opened;
#endif
}

void event_init(void) {
	if (custom_event_type == (uint32_t)-1)
		custom_event_type = SDL_RegisterEvents(1);
	joy_init();
}

static void joy_close(void) {
#ifdef ALICEHUB_LINUX
	if (gc) {
		SDL_GameControllerClose(gc);
		gc = NULL;
		js = NULL;
	} else
#endif
	if (js) {
		SDL_CloseJoystick(js);
		js = NULL;
	}
}

#ifdef ALICEHUB_VITA
static bool vita_cursor_visible = false;
static bool vita_cursor_initialized = false;
static float vita_cursor_x = 0.0f;
static float vita_cursor_y = 0.0f;
static uint32_t vita_cursor_last_step_tick = 0;
static uint32_t vita_cursor_last_move_tick = 0;
static uint32_t vita_cursor_last_present_tick = 0;
static bool vita_prev_cursor_visible = false;
static int vita_prev_cursor_x = -1;
static int vita_prev_cursor_y = -1;
static bool vita_prev_cursor_clicking = false;
static bool vita_prev_lmb = false;
static bool vita_prev_rmb = false;
static bool vita_prev_esc = false;
static bool vita_prev_tab = false;
static bool vita_prev_ret = false;
static bool vita_prev_ctrl = false;
static bool vita_prev_up = false;
static bool vita_prev_down = false;
static bool vita_prev_left = false;
static bool vita_prev_right = false;
static uint32_t vita_last_wheel_tick = 0;

static uint32_t vita_effective_gc_mask(SDL_GameController *ctrl) {
	if (!ctrl)
		return 0;
	uint32_t raw = switch_controls_gamecontroller(ctrl);
	if (switch_controls_remapping())
		return switch_controls_buttons(raw);
	if (hub_vita_confirm_is_circle()) {
		bool a = (raw & (1u << CP_A)) != 0;
		bool b = (raw & (1u << CP_B)) != 0;
		raw &= ~((1u << CP_A) | (1u << CP_B));
		if (b) raw |= (1u << CP_A);
		if (a) raw |= (1u << CP_B);
	}
	return raw;
}

static void vita_release_injected_inputs(void) {
	vita_prev_lmb = false;
	vita_prev_rmb = false;
	vita_prev_esc = false;
	vita_prev_tab = false;
	vita_prev_ret = false;
	vita_prev_ctrl = false;
	vita_prev_up = false;
	vita_prev_down = false;
	vita_prev_left = false;
	vita_prev_right = false;
	vita_cursor_last_step_tick = 0;
}

bool event_get_vita_cursor(int *x, int *y, bool *clicking) {
	if (!vita_cursor_visible)
		return false;
	if (x) *x = (int)vita_cursor_x;
	if (y) *y = (int)vita_cursor_y;
	if (clicking) *clicking = vita_prev_lmb || vita_prev_rmb;
	return true;
}

static void vita_poll_sticks(uint32_t now) {
	int vw = 640, vh = 480;
	gfx_getViewSize(&vw, &vh);
	if (vw <= 0) vw = 640;
	if (vh <= 0) vh = 480;
	if (!vita_cursor_initialized) {
		vita_cursor_x = (float)vw * 0.5f;
		vita_cursor_y = (float)vh * 0.5f;
		vita_cursor_initialized = true;
	}

	float dz = switch_controls_deadzone();
	if (dz < 0.05f) dz = 0.05f;
	if (dz > 0.90f) dz = 0.90f;
	float sens = switch_controls_sensitivity();
	if (sens < 0.25f) sens = 0.25f;
	if (sens > 3.0f) sens = 3.0f;

	float lx = (float)SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX) / 32767.0f;
	float ly = (float)SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY) / 32767.0f;
	float mag = sqrtf(lx * lx + ly * ly);
	if (mag > dz) {
		float dt = vita_cursor_last_step_tick ? ((float)(now - vita_cursor_last_step_tick) / 1000.0f) : 0.016f;
		if (dt > 0.05f) dt = 0.05f;
		float scale = (mag - dz) / (1.0f - dz);
		if (scale > 1.0f) scale = 1.0f;
		float speed = 420.0f * sens * ((float)vw / 640.0f);
		vita_cursor_x += (lx / mag) * scale * speed * dt;
		vita_cursor_y += (ly / mag) * scale * speed * dt;
		if (vita_cursor_x < 0.0f) vita_cursor_x = 0.0f;
		if (vita_cursor_x > (float)(vw - 1)) vita_cursor_x = (float)(vw - 1);
		if (vita_cursor_y < 0.0f) vita_cursor_y = 0.0f;
		if (vita_cursor_y > (float)(vh - 1)) vita_cursor_y = (float)(vh - 1);
		// Keep fractional stick movement across polls. Feeding the rounded
		// position back through event_set_mouse_internal_location loses it.
		int x = (int)vita_cursor_x, y = (int)vita_cursor_y;
		if (x != mouse_pos.x || y != mouse_pos.y)
			publish_mouse_position(x, y);
		vita_cursor_visible = true;
		vita_cursor_last_move_tick = now;
	}
	vita_cursor_last_step_tick = now;

	float ry = (float)SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_RIGHTY) / 32767.0f;
	if (fabsf(ry) > dz && (now - vita_last_wheel_tick) >= 110u) {
		event_inject_mouse_wheel(ry < 0.0f ? 1 : -1);
		vita_last_wheel_tick = now;
	}
}

static void vita_poll_gamepad(void) {
	static uint32_t last_probe = 0;
	uint32_t now = (uint32_t)SDL_GetTicks();
	if (gc && !SDL_GameControllerGetAttached(gc))
		joy_close();
	// SDL_JOYDEVICEADDED handles normal hotplug. Only rescan as a fallback.
	if (!js && now - last_probe >= 1000u) {
		last_probe = now;
		joy_init();
	}
	if (gc) {
		SDL_GameControllerUpdate();
		vita_poll_sticks(now);
	} else {
		vita_cursor_last_step_tick = 0;
	}

	// A missing controller yields an empty mask, releasing held buttons/keys
	// without resetting a simultaneous touchscreen gesture.
	uint32_t mask = vita_effective_gc_mask(gc);
	bool lmb = (mask & (1u << CP_A)) != 0;
	bool rmb = (mask & (1u << CP_B)) != 0;
	bool esc = (mask & (1u << CP_X)) != 0;
	bool tab = (mask & (1u << CP_Y)) != 0;
	bool ret = (mask & (1u << CP_PLUS)) != 0;
	bool ctrl = (mask & (1u << CP_MINUS)) != 0;
	bool up = (mask & (1u << CP_UP)) != 0;
	bool down = (mask & (1u << CP_DOWN)) != 0;
	bool left = (mask & (1u << CP_LEFT)) != 0;
	bool right = (mask & (1u << CP_RIGHT)) != 0;

	if (lmb || rmb) {
		vita_cursor_visible = true;
		vita_cursor_last_move_tick = now;
	}
	if (lmb != vita_prev_lmb) {
		event_inject_mouse_button(SDL_BUTTON_LEFT, lmb, (int)vita_cursor_x, (int)vita_cursor_y);
		vita_prev_lmb = lmb;
	}
	if (rmb != vita_prev_rmb) {
		event_inject_mouse_button(SDL_BUTTON_RIGHT, rmb, (int)vita_cursor_x, (int)vita_cursor_y);
		vita_prev_rmb = rmb;
	}
	if (esc != vita_prev_esc) { event_inject_rawkey(KEY_ESCAPE, esc); vita_prev_esc = esc; }
	if (tab != vita_prev_tab) { event_inject_rawkey(KEY_TAB, tab); vita_prev_tab = tab; }
	if (ret != vita_prev_ret) { event_inject_rawkey(KEY_RETURN, ret); vita_prev_ret = ret; }
	if (ctrl != vita_prev_ctrl) { event_inject_rawkey(KEY_CTRL, ctrl); vita_prev_ctrl = ctrl; }
	if (up != vita_prev_up) { event_inject_rawkey(KEY_UP, up); vita_prev_up = up; }
	if (down != vita_prev_down) { event_inject_rawkey(KEY_DOWN, down); vita_prev_down = down; }
	if (left != vita_prev_left) { event_inject_rawkey(KEY_LEFT, left); vita_prev_left = left; }
	if (right != vita_prev_right) { event_inject_rawkey(KEY_RIGHT, right); vita_prev_right = right; }

	if (vita_cursor_visible && vita_cursor_last_move_tick != 0 &&
	    (now - vita_cursor_last_move_tick) > 5000u && !lmb && !rmb) {
		vita_cursor_visible = false;
	}

	int cx = (int)vita_cursor_x;
	int cy = (int)vita_cursor_y;
	bool clicking = lmb || rmb;
	bool changed = (vita_cursor_visible != vita_prev_cursor_visible) ||
		(vita_cursor_visible && (cx != vita_prev_cursor_x || cy != vita_prev_cursor_y ||
		                         clicking != vita_prev_cursor_clicking));
	// Only acknowledge a change when presented, so the last movement or
	// button release within a frame is still shown after the stick stops.
	if (changed && (!vita_cursor_last_present_tick || (now - vita_cursor_last_present_tick) >= 16u)) {
		vita_prev_cursor_visible = vita_cursor_visible;
		vita_prev_cursor_x = cx;
		vita_prev_cursor_y = cy;
		vita_prev_cursor_clicking = clicking;
		gfx_requestRedraw();
		vita_cursor_last_present_tick = now;
		gfx_updateScreen();
	}
}
#endif

void event_remove(void) {
	joy_close();
	reset_touch_input_state(false);
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	custom_event_type = (uint32_t)-1;
	memset(RawKeyInfo, 0, sizeof(RawKeyInfo));
	mouseb = 0;
	joyinfo = 0;
#endif
}

void event_set_joy_device_index(int index) {
	joy_device_index = index;
}

static int mouse_to_rawkey(int button) {
	switch(button) {
	case SDL_BUTTON_LEFT:
		return KEY_MOUSE_LEFT;
	case SDL_BUTTON_MIDDLE:
		return KEY_MOUSE_MIDDLE;
	case SDL_BUTTON_RIGHT:
		return KEY_MOUSE_RIGHT;
	}
	return 0;
}

static int mouse_to_agsevent(int button) {
	switch(button) {
	case SDL_BUTTON_LEFT:
		return AGSEVENT_BUTTON_LEFT;
	case SDL_BUTTON_MIDDLE:
		return AGSEVENT_BUTTON_MID;
	case SDL_BUTTON_RIGHT:
		return AGSEVENT_BUTTON_RIGHT;
	}
	return 0;
}

EMSCRIPTEN_KEEPALIVE
void send_agsevent(enum agsevent_type type, int code) {
	if (!nact->ags.eventcb)
		return;
	agsevent_t agse = {
		.type = type,
		.code = code,
		.mousex = mouse_pos.x,
		.mousey = mouse_pos.y
	};
	nact->ags.eventcb(&agse);  // Async in emscripten

#ifdef __EMSCRIPTEN__
	// Keep callers instrumented for Asyncify without stalling every mouse/key event
	// with a 4 ms setTimeout(0) clamp.
	static volatile int asyncify_guard = 0;
	if (asyncify_guard)
		emscripten_sleep(0);
#endif
}

static void set_raw_key(int code, bool pressed) {
	RawKeyInfo[code] = pressed;
	send_agsevent(pressed ? AGSEVENT_KEY_PRESS : AGSEVENT_KEY_RELEASE, code);
}

static void publish_mouse_position(int x, int y) {
	mouse_pos.x = x;
	mouse_pos.y = y;
	send_agsevent(AGSEVENT_MOUSE_MOTION, 0);
}

void event_set_mouse_internal_location(int x, int y) {
#ifdef ALICEHUB_VITA
	vita_cursor_x = (float)x;
	vita_cursor_y = (float)y;
	vita_cursor_initialized = true;
#endif
	publish_mouse_position(x, y);
}

SDL_Point event_get_touch_position(const SDL_TouchFingerEvent *e) {
	int view_w, view_h;
	gfx_getViewSize(&view_w, &view_h);
	return (SDL_Point){e->x * view_w, e->y * view_h};
}

// Touch gesture & button state machine.
//
// Tracks active touch fingers in event order (so rapid taps whose fingers
// already lifted before SDL_PollEvent runs are still classified accurately),
// briefly disambiguates 1-finger vs 2-finger (and 2-finger vs 3-finger) landings
// so staggered two-handed right-clicks do not emit stray left-clicks, and queues
// touch press/release edges so consecutive right-clicks always expose a clean
// pressed -> released -> pressed cycle to event_get_mouse() / RawKeyInfo / SACT.
#define MAX_TOUCH_FINGERS 16
#define TOUCH_BTN_QUEUE_CAPACITY 16
#define TOUCH_HOVER_MIN_MS 20u
#define TOUCH_LEFT_DISAMBIG_MS 65u
#define TOUCH_RIGHT_DISAMBIG_MS 35u
#define TOUCH_MIN_PHASE_MS 16u
#define TOUCH_PHASE_FALLBACK_MS 45u
#define TOUCH_LEFT_DRAG_SLOP_SQ (0.025f * 0.025f)

struct active_touch_finger {
	SDL_TouchID touch_id;
	SDL_FingerID finger_id;
};

struct queued_touch_btn {
	int button;
	bool pressed;
	bool has_pos;
	SDL_Point pos;
	bool has_ready_tick;
	uint32_t ready_tick;
};

static struct active_touch_finger active_touch_fingers[MAX_TOUCH_FINGERS];
static int nr_active_touch_fingers = 0;

static struct queued_touch_btn touch_btn_queue[TOUCH_BTN_QUEUE_CAPACITY];
static int nr_touch_btn_queue = 0;

static int touch_applied_button = 0;
static bool touch_phase_active = false;
static bool touch_phase_observed = true;
static uint32_t touch_phase_tick = 0;

static bool touch_gesture_multi = false;
static bool touch_gesture_edge_right = false;
static bool touch_gesture_right_down = false;
static bool touch_gesture_left_down = false;

static bool touch_pending_left = false;
static SDL_TouchID touch_pending_left_tid = 0;
static SDL_FingerID touch_pending_left_fid = 0;
static float touch_pending_left_nx = 0.0f;
static float touch_pending_left_ny = 0.0f;
static SDL_Point touch_pending_left_pos = {0, 0};
static SDL_Point touch_pending_left_prev_pos = {0, 0};
static bool touch_pending_left_pos_published = false;
static uint32_t touch_pending_left_tick = 0;
static bool touch_pending_left_hover_observed = false;
static bool touch_left_dragged = false;
static bool touch_drag_has_pending_pos = false;
static SDL_Point touch_drag_pending_pos = {0, 0};

static bool touch_pending_right = false;
static uint32_t touch_pending_right_tick = 0;

static bool is_edge_touch(const SDL_TouchFingerEvent *e) {
	// SDL_RendererEventWatch (SDL2) and gfx_convertEventCoordinates (SDL3)
	// clamp touches outside the viewport to 0.0-1.0.
	return e->x == 0.0f || e->x == 1.0f || e->y == 0.0f || e->y == 1.0f;
}

static int track_touch_finger_down(SDL_TouchID touch_id, SDL_FingerID finger_id) {
	for (int i = 0; i < nr_active_touch_fingers; i++) {
		if (active_touch_fingers[i].touch_id == touch_id &&
		    active_touch_fingers[i].finger_id == finger_id) {
			return nr_active_touch_fingers;
		}
	}
	if (nr_active_touch_fingers < MAX_TOUCH_FINGERS) {
		active_touch_fingers[nr_active_touch_fingers].touch_id = touch_id;
		active_touch_fingers[nr_active_touch_fingers].finger_id = finger_id;
		nr_active_touch_fingers++;
	}
	return nr_active_touch_fingers;
}

static int track_touch_finger_up(SDL_TouchID touch_id, SDL_FingerID finger_id) {
	for (int i = 0; i < nr_active_touch_fingers; i++) {
		if (active_touch_fingers[i].touch_id == touch_id &&
		    active_touch_fingers[i].finger_id == finger_id) {
			active_touch_fingers[i] = active_touch_fingers[--nr_active_touch_fingers];
			break;
		}
	}
	return nr_active_touch_fingers;
}

static void apply_touch_button_event(const struct queued_touch_btn *ev, uint32_t now) {
	if (ev->has_pos) {
		event_set_mouse_internal_location(ev->pos.x, ev->pos.y);
	}
	if (ev->pressed) {
		if (touch_applied_button && touch_applied_button != ev->button) {
			int prev = touch_applied_button;
			mouseb &= ~(1 << prev);
			RawKeyInfo[mouse_to_rawkey(prev)] = false;
			touch_applied_button = 0;
			send_agsevent(AGSEVENT_BUTTON_RELEASE, mouse_to_agsevent(prev));
		}
		mouseb |= (1 << ev->button);
		RawKeyInfo[mouse_to_rawkey(ev->button)] = true;
		touch_applied_button = ev->button;
		touch_phase_active = true;
		touch_phase_observed = false;
		touch_phase_tick = now;
		send_agsevent(AGSEVENT_BUTTON_PRESS, mouse_to_agsevent(ev->button));
	} else {
		mouseb &= ~(1 << ev->button);
		RawKeyInfo[mouse_to_rawkey(ev->button)] = false;
		if (touch_applied_button == ev->button)
			touch_applied_button = 0;
		touch_phase_active = true;
		touch_phase_observed = false;
		touch_phase_tick = now;
		send_agsevent(AGSEVENT_BUTTON_RELEASE, mouse_to_agsevent(ev->button));
	}
}

static bool touch_phase_can_advance(uint32_t now) {
	if (!touch_phase_active)
		return true;
	uint32_t elapsed = (uint32_t)(now - touch_phase_tick);
	return (touch_phase_observed && elapsed >= TOUCH_MIN_PHASE_MS) ||
		elapsed >= TOUCH_PHASE_FALLBACK_MS;
}

static void pop_touch_btn_queue(uint32_t now) {
	if (nr_touch_btn_queue == 0)
		return;
	struct queued_touch_btn ev = touch_btn_queue[0];
	nr_touch_btn_queue--;
	if (nr_touch_btn_queue > 0) {
		memmove(&touch_btn_queue[0], &touch_btn_queue[1],
			(size_t)nr_touch_btn_queue * sizeof(touch_btn_queue[0]));
	}
	apply_touch_button_event(&ev, now);
}

static void enqueue_touch_btn(int button, bool pressed, bool has_pos, SDL_Point pos, uint32_t min_delay_ms) {
	uint32_t now = (uint32_t)SDL_GetTicks();
	struct queued_touch_btn ev = {
		.button = button,
		.pressed = pressed,
		.has_pos = has_pos,
		.pos = pos,
		.has_ready_tick = min_delay_ms > 0,
		.ready_tick = now + min_delay_ms,
	};
	if (nr_touch_btn_queue == 0 && pressed && min_delay_ms == 0 &&
	    touch_applied_button == 0 && touch_phase_can_advance(now)) {
		apply_touch_button_event(&ev, now);
		return;
	}
	if (nr_touch_btn_queue == TOUCH_BTN_QUEUE_CAPACITY) {
		pop_touch_btn_queue(now);
	}
	touch_btn_queue[nr_touch_btn_queue++] = ev;
}

static bool has_queued_touch_left_press(void) {
	for (int i = 0; i < nr_touch_btn_queue; i++) {
		if (touch_btn_queue[i].button == SDL_BUTTON_LEFT && touch_btn_queue[i].pressed)
			return true;
	}
	return false;
}

static void publish_pending_left_hover_pos(void) {
	if (touch_pending_left && !touch_pending_left_pos_published) {
		touch_pending_left_pos_published = true;
		event_set_mouse_internal_location(touch_pending_left_pos.x, touch_pending_left_pos.y);
	}
}

static void cancel_touch_left_click(void) {
	int kept = 0;
	for (int i = 0; i < nr_touch_btn_queue; i++) {
		if (touch_btn_queue[i].button != SDL_BUTTON_LEFT) {
			touch_btn_queue[kept++] = touch_btn_queue[i];
		}
	}
	nr_touch_btn_queue = kept;
	if (touch_applied_button == SDL_BUTTON_LEFT) {
		// Clear left-button state without dispatching AGSEVENT_BUTTON_RELEASE,
		// so SACT switch controls that trigger on left release are canceled
		// instead of activated when the second finger lands for right-click.
		mouseb &= ~(1 << SDL_BUTTON_LEFT);
		RawKeyInfo[mouse_to_rawkey(SDL_BUTTON_LEFT)] = false;
		touch_applied_button = 0;
		if (nr_touch_btn_queue == 0) {
			touch_phase_active = false;
			touch_phase_observed = true;
		}
	}
	if (!touch_left_dragged && touch_pending_left_pos_published) {
		event_set_mouse_internal_location(touch_pending_left_prev_pos.x, touch_pending_left_prev_pos.y);
	}
	touch_pending_left = false;
	touch_pending_left_pos_published = false;
	touch_pending_left_hover_observed = false;
	touch_gesture_left_down = false;
	touch_left_dragged = false;
	touch_drag_has_pending_pos = false;
}

static void commit_pending_left_press(uint32_t now, bool immediate_tap_release) {
	publish_pending_left_hover_pos();
	touch_pending_left = false;
	uint32_t elapsed = (uint32_t)(now - touch_pending_left_tick);
	uint32_t hover_delay = 0;
	if (!touch_pending_left_hover_observed && elapsed < TOUCH_HOVER_MIN_MS) {
		hover_delay = TOUCH_HOVER_MIN_MS - elapsed;
	}
	enqueue_touch_btn(SDL_BUTTON_LEFT, true, true, touch_pending_left_pos, hover_delay);
	if (immediate_tap_release) {
		enqueue_touch_btn(SDL_BUTTON_LEFT, false, false, (SDL_Point){0, 0}, 0);
		touch_gesture_left_down = false;
	} else {
		touch_gesture_left_down = true;
	}
}

static void reset_touch_input_state(bool emit_release) {
	if (touch_applied_button) {
		int prev = touch_applied_button;
		mouseb &= ~(1 << prev);
		RawKeyInfo[mouse_to_rawkey(prev)] = false;
		touch_applied_button = 0;
		if (emit_release && nact)
			send_agsevent(AGSEVENT_BUTTON_RELEASE, mouse_to_agsevent(prev));
	}
	nr_active_touch_fingers = 0;
	nr_touch_btn_queue = 0;
	touch_phase_active = false;
	touch_phase_observed = true;
	touch_phase_tick = 0;
	touch_gesture_multi = false;
	touch_gesture_edge_right = false;
	touch_gesture_right_down = false;
	touch_gesture_left_down = false;
	touch_pending_left = false;
	touch_pending_left_pos_published = false;
	touch_pending_left_hover_observed = false;
	touch_left_dragged = false;
	touch_drag_has_pending_pos = false;
	touch_pending_right = false;
}

static void advance_touch_events(void) {
	uint32_t now = (uint32_t)SDL_GetTicks();

	if (touch_pending_left) {
		publish_pending_left_hover_pos();
		if ((uint32_t)(now - touch_pending_left_tick) >= TOUCH_LEFT_DISAMBIG_MS) {
			commit_pending_left_press(now, false);
		}
	}

	if (touch_pending_right && (uint32_t)(now - touch_pending_right_tick) >= TOUCH_RIGHT_DISAMBIG_MS) {
		touch_pending_right = false;
		touch_gesture_right_down = true;
		enqueue_touch_btn(SDL_BUTTON_RIGHT, true, false, (SDL_Point){0, 0}, 0);
	}

	if (touch_phase_active && touch_applied_button == 0 && nr_touch_btn_queue == 0 &&
	    touch_phase_can_advance(now)) {
		touch_phase_active = false;
	}

	if (nr_touch_btn_queue > 0 && touch_phase_can_advance(now)) {
		const struct queued_touch_btn *head = &touch_btn_queue[0];
		if (!head->has_ready_tick || (int32_t)(now - head->ready_tick) >= 0) {
			bool was_left_press = (head->button == SDL_BUTTON_LEFT && head->pressed);
			pop_touch_btn_queue(now);
			if (was_left_press && touch_drag_has_pending_pos && touch_gesture_left_down) {
				touch_drag_has_pending_pos = false;
				event_set_mouse_internal_location(touch_drag_pending_pos.x, touch_drag_pending_pos.y);
			}
		}
	}
}

static void reconcile_stale_touch_fingers(void) {
	if (nr_active_touch_fingers == 0)
		return;
	int dst = 0;
	for (int i = 0; i < nr_active_touch_fingers; i++) {
		SDL_TouchID tid = active_touch_fingers[i].touch_id;
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
		SDL_TouchFingerEvent probe;
		memset(&probe, 0, sizeof(probe));
		probe.touchId = tid;
		int live = switch_controls_game_fingers(&probe);
#else
		int live = sdl_CountTouchFingersById(tid);
#endif
		if (live > 0)
			active_touch_fingers[dst++] = active_touch_fingers[i];
	}
	if (dst == nr_active_touch_fingers)
		return;

	nr_active_touch_fingers = dst;
	uint32_t now = (uint32_t)SDL_GetTicks();
	if (touch_pending_right && nr_active_touch_fingers < 2) {
		touch_pending_right = false;
		enqueue_touch_btn(SDL_BUTTON_RIGHT, true, false, (SDL_Point){0, 0}, 0);
		enqueue_touch_btn(SDL_BUTTON_RIGHT, false, false, (SDL_Point){0, 0}, 0);
		touch_gesture_right_down = false;
		touch_gesture_edge_right = false;
	} else if (touch_gesture_right_down &&
	           ((touch_gesture_multi && nr_active_touch_fingers < 2) || nr_active_touch_fingers == 0)) {
		enqueue_touch_btn(SDL_BUTTON_RIGHT, false, false, (SDL_Point){0, 0}, 0);
		touch_gesture_right_down = false;
		touch_gesture_edge_right = false;
	}
	if (nr_active_touch_fingers == 0) {
		if (touch_pending_left) {
			commit_pending_left_press(now, true);
		} else if (touch_gesture_left_down) {
			enqueue_touch_btn(SDL_BUTTON_LEFT, false, false, (SDL_Point){0, 0}, 0);
			touch_gesture_left_down = false;
		}
		touch_gesture_multi = false;
		touch_gesture_edge_right = false;
	}
}

// Improves map navigation of Rance4 v2. See also the function comment of
// rance4_Y3_IM_hack() in cmdy.c.
static void rance4v2_hack(void) {
	// Do not wait for vsync while a mouse button or an arrow key is pressed.
	if (mouseb ||
		(RawKeyInfo[KEY_UP]    || RawKeyInfo[KEY_PAD_8]) ||
		(RawKeyInfo[KEY_DOWN]  || RawKeyInfo[KEY_PAD_2]) ||
		(RawKeyInfo[KEY_LEFT]  || RawKeyInfo[KEY_PAD_4]) ||
		(RawKeyInfo[KEY_RIGHT] || RawKeyInfo[KEY_PAD_6]))
		cancel_yield();
}

#ifdef ALICEHUB_OHOS
typedef bool (*ohos_sdl3_bool_fn)(void);
static ohos_sdl3_bool_fn s_ohos_sdl3_is_in_background = NULL;
static ohos_sdl3_bool_fn s_ohos_sdl3_has_valid_surface = NULL;
static bool s_ohos_sdl3_fns_resolved = false;

static void ohos_resolve_sdl3_lifecycle_fns(void) {
	if (s_ohos_sdl3_fns_resolved)
		return;
	void *h = dlopen("libSDL3.so", RTLD_NOW | RTLD_NOLOAD);
	if (!h)
		return;
	s_ohos_sdl3_is_in_background = (ohos_sdl3_bool_fn)dlsym(h, "SDL_OpenHarmonyIsInBackground");
	s_ohos_sdl3_has_valid_surface = (ohos_sdl3_bool_fn)dlsym(h, "SDL_OpenHarmonyHasValidSurface");
	dlclose(h);
	if (s_ohos_sdl3_is_in_background || s_ohos_sdl3_has_valid_surface)
		s_ohos_sdl3_fns_resolved = true;
}

static bool ohos_should_park_engine(void) {
	ohos_resolve_sdl3_lifecycle_fns();
	bool in_bg = s_ohos_sdl3_is_in_background ? s_ohos_sdl3_is_in_background() : false;
	bool valid_surf = s_ohos_sdl3_has_valid_surface ? s_ohos_sdl3_has_valid_surface() : true;
	return in_bg || !valid_surf;
}

static void ohos_park_while_backgrounded(void) {
	SDL_PumpEvents();
	while (ohos_should_park_engine()) {
		escalayer_modifier_tick();
		if (sys_is_quit_requested() || nact->is_quit ||
		    SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT) > 0 ||
		    SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_TERMINATING, SDL_EVENT_TERMINATING) > 0) {
			break;
		}
		SDL_Delay(20);
		SDL_PumpEvents();
	}
	SDL_PumpEvents();
}
#endif

static void handle_render_event(SDL_Event *e, bool virtual_input) {
#if defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_OHOS)
	if (e->type == SDL_EVENT_QUIT) {
		nact_quit(false);
		return;
	}
#endif
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
	if (switch_controls_touch(e)) {
		if (e->type == SDL_EVENT_FINGER_DOWN || e->type == SDL_EVENT_FINGER_UP)
			gfx_requestRedraw();
		return;
	}
#endif
	if (modal_handle_event(e))
		return;

	switch (e->type) {
	case SDL_EVENT_QUIT:
		reset_touch_input_state(true);
		menu_quitmenu_open();
		reset_touch_input_state(false);
		break;

#if XSYSTEM35_SDL_VERSION == 2
	case SDL_WINDOWEVENT:
		switch (e->window.event) {
		case SDL_WINDOWEVENT_EXPOSED:
			gfx_requestRedraw();
			break;
		case SDL_WINDOWEVENT_RESIZED:
		case SDL_WINDOWEVENT_SIZE_CHANGED:
		case SDL_WINDOWEVENT_RESTORED:
#ifdef __ANDROID__
			gfx_android_on_foreground();
#endif
			gfx_requestRedraw();
			break;
		case SDL_WINDOWEVENT_FOCUS_LOST:
			reset_touch_input_state(true);
			volume_on_window_focus(false);
			break;
		case SDL_WINDOWEVENT_FOCUS_GAINED:
			volume_on_window_focus(true);
#ifdef __ANDROID__
			gfx_android_on_foreground();
#endif
			break;
		}
		break;
	case SDL_RENDER_DEVICE_RESET:
	case SDL_RENDER_TARGETS_RESET:
		gfx_handleRenderReset();
		break;
#ifndef __EMSCRIPTEN__
	case SDL_AUDIODEVICEREMOVED:
		if (!e->adevice.iscapture)
			mixer_handle_device_removed();
		break;
	case SDL_AUDIODEVICEADDED:
		if (!e->adevice.iscapture)
			mixer_retry_audio_device();
		break;
#endif
#ifdef _WIN32
	case SDL_SYSWMEVENT:
		win_menu_onSysWMEvent(e->syswm.msg);
		break;
#endif
#else
	case SDL_EVENT_WINDOW_EXPOSED:
		gfx_requestRedraw();
		break;
	case SDL_EVENT_WINDOW_RESIZED:
	case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
	case SDL_EVENT_WINDOW_RESTORED:
#ifdef __ANDROID__
		gfx_android_on_foreground();
#endif
		gfx_requestRedraw();
		break;
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		reset_touch_input_state(true);
		volume_on_window_focus(false);
		break;
	case SDL_EVENT_WINDOW_FOCUS_GAINED:
		volume_on_window_focus(true);
#ifdef __ANDROID__
		gfx_android_on_foreground();
#endif
		break;
	case SDL_EVENT_RENDER_DEVICE_RESET:
	case SDL_EVENT_RENDER_TARGETS_RESET:
		gfx_handleRenderReset();
		break;
#ifndef __EMSCRIPTEN__
	case SDL_EVENT_AUDIO_DEVICE_REMOVED:
		if (!e->adevice.recording)
			mixer_handle_device_removed();
		break;
	case SDL_EVENT_AUDIO_DEVICE_ADDED:
		if (!e->adevice.recording)
			mixer_retry_audio_device();
		break;
#endif
#endif
	case SDL_EVENT_WILL_ENTER_BACKGROUND:
#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__)
		switch_menu35_release_skip();
#endif
		event_reset_input_state();
#ifdef __ANDROID__
		gfx_android_on_background();
#elif defined(ALICEHUB_OHOS)
		gfx_ohos_on_background();
#endif
#if defined(__ANDROID__) || defined(__SWITCH__) || defined(ALICEHUB_OHOS) || defined(ALICEHUB_VITA)
		msgskip_syncFile();
#endif
#ifndef __EMSCRIPTEN__
		mixer_pause_all(true);
#endif
		break;
#ifdef __ANDROID__
	case SDL_APP_DIDENTERBACKGROUND:
		if (SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT,
		                   SDL_APP_DIDENTERBACKGROUND,
		                   SDL_APP_DIDENTERBACKGROUND) == 0) {
			SDL_PumpEvents();
			SDL_PumpEvents();
		}
		break;
#elif defined(ALICEHUB_OHOS)
#if XSYSTEM35_SDL_VERSION == 2
	case SDL_APP_DIDENTERBACKGROUND:
#else
	case SDL_EVENT_DID_ENTER_BACKGROUND:
#endif
		ohos_park_while_backgrounded();
		break;
#endif
	case SDL_EVENT_DID_ENTER_FOREGROUND:
#ifdef __ANDROID__
		gfx_android_on_foreground();
#elif defined(ALICEHUB_OHOS)
		SDL_PumpEvents();
#endif
#ifndef __EMSCRIPTEN__
		mixer_pause_all(false);
		mixer_retry_audio_device();
#endif
		gfx_requestRedraw();
		break;
	case SDL_EVENT_KEY_DOWN:
		keyEventProsess(&e->key, true);
		break;
	case SDL_EVENT_KEY_UP:
		keyEventProsess(&e->key, false);
		switch (sdl_KeyboardEventKey(&e->key)) {
		case SDLK_F1:
			msgskip_activate(!msgskip_isActivated());
			break;
		case SDLK_F4:
			gfx_setFullscreen(!gfx_isFullscreen());
			break;
		}
#ifdef __ANDROID__
		if (sdl_KeyboardEventScancode(&e->key) == SDL_SCANCODE_AC_BACK) {
			reset_touch_input_state(true);
			menu_quitmenu_open();
			reset_touch_input_state(false);
		}
#endif
		break;
	case SDL_EVENT_MOUSE_MOTION:
#ifdef SDL_TOUCH_MOUSEID
		if (!virtual_input && e->motion.which == SDL_TOUCH_MOUSEID)
			break;
#endif
		event_set_mouse_internal_location(e->motion.x, e->motion.y);
#ifdef _WIN32
		win_menu_onMouseMotion(e->motion.x, e->motion.y);
#endif
		break;

	case SDL_EVENT_MOUSE_WHEEL:
		{
			int y = sdl_MouseWheelEventY(&e->wheel) * (e->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
			if (y > 0)
				mouse_wheel_up += y;
			else if (y < 0)
				mouse_wheel_down -= y;
			send_agsevent(AGSEVENT_MOUSE_WHEEL, y);
			break;
		}

	case SDL_EVENT_MOUSE_BUTTON_DOWN:
#ifdef SDL_TOUCH_MOUSEID
		if (!virtual_input && e->button.which == SDL_TOUCH_MOUSEID)
			break;
#endif
		mouseb |= (1 << e->button.button);
		RawKeyInfo[mouse_to_rawkey(e->button.button)] = true;
		send_agsevent(AGSEVENT_BUTTON_PRESS, mouse_to_agsevent(e->button.button));
		break;

	case SDL_EVENT_MOUSE_BUTTON_UP:
#ifdef SDL_TOUCH_MOUSEID
		if (!virtual_input && e->button.which == SDL_TOUCH_MOUSEID)
			break;
#endif
		mouseb &= (0xffffffff ^ (1 << e->button.button));
		RawKeyInfo[mouse_to_rawkey(e->button.button)] = false;
		send_agsevent(AGSEVENT_BUTTON_RELEASE, mouse_to_agsevent(e->button.button));
		if (e->button.button == SDL_BUTTON_MIDDLE) {
			if (virtual_input) {
				SDL_Event menu = { .user = { .type = custom_event_type, .code = VIRTUAL_MENU_COMMAND } };
				SDL_PushEvent(&menu);
			} else {
				menu_open();
			}
		}
		break;

	case SDL_EVENT_FINGER_DOWN: {
		SDL_TouchID tid = sdl_TouchFingerTouchID(&e->tfinger);
#ifdef ALICEHUB_VITA
		if (tid == 2)
			break;
		// Let the gesture state machine commit the position. Edge taps and
		// two-finger clicks must not move the next gamepad click.
		if (vita_cursor_visible) {
			vita_cursor_visible = false;
			vita_prev_cursor_visible = false;
			gfx_requestRedraw();
		}
#endif
		SDL_FingerID fid = sdl_TouchFingerID(&e->tfinger);
		int fingers = track_touch_finger_down(tid, fid);
		uint32_t now = (uint32_t)SDL_GetTicks();
		alicehub_on_touch_input();
		if (fingers >= 3) {
			cancel_touch_left_click();
			reset_touch_input_state(false);
			menu_open();
			reset_touch_input_state(false);
		} else if (fingers == 2) {
			touch_gesture_multi = true;
			if (touch_pending_left || touch_gesture_left_down) {
				cancel_touch_left_click();
			}
			if (!touch_gesture_edge_right && !touch_gesture_right_down && !touch_pending_right) {
				touch_pending_right = true;
				touch_pending_right_tick = now;
			}
		} else {
			touch_gesture_multi = false;
			touch_pending_right = false;
			if (is_edge_touch(&e->tfinger)) {
				touch_gesture_edge_right = true;
				touch_pending_left = false;
				if (!touch_gesture_right_down) {
					touch_gesture_right_down = true;
					enqueue_touch_btn(SDL_BUTTON_RIGHT, true, false, (SDL_Point){0, 0}, 0);
				}
			} else {
				touch_gesture_edge_right = false;
				SDL_Point pos = event_get_touch_position(&e->tfinger);
				// Keep cursor provisional until the poll batch finishes so
				// simultaneous two-finger right-clicks do not jump mouse_pos.
				touch_pending_left = true;
				touch_pending_left_tid = tid;
				touch_pending_left_fid = fid;
				touch_pending_left_nx = e->tfinger.x;
				touch_pending_left_ny = e->tfinger.y;
				touch_pending_left_pos = pos;
				touch_pending_left_prev_pos = mouse_pos;
				touch_pending_left_pos_published = false;
				touch_pending_left_tick = now;
				touch_pending_left_hover_observed = false;
				touch_left_dragged = false;
				touch_drag_has_pending_pos = false;
			}
		}
		break;
	}

	case SDL_EVENT_FINGER_UP: {
		SDL_TouchID tid = sdl_TouchFingerTouchID(&e->tfinger);
#ifdef ALICEHUB_VITA
		if (tid == 2)
			break;
#endif
		SDL_FingerID fid = sdl_TouchFingerID(&e->tfinger);
		int rem = track_touch_finger_up(tid, fid);
		uint32_t now = (uint32_t)SDL_GetTicks();

		if (touch_pending_right && rem < 2) {
			touch_pending_right = false;
			enqueue_touch_btn(SDL_BUTTON_RIGHT, true, false, (SDL_Point){0, 0}, 0);
			enqueue_touch_btn(SDL_BUTTON_RIGHT, false, false, (SDL_Point){0, 0}, 0);
			touch_gesture_right_down = false;
			touch_gesture_edge_right = false;
		} else if (touch_gesture_right_down &&
		           ((touch_gesture_multi && rem < 2) || rem == 0)) {
			enqueue_touch_btn(SDL_BUTTON_RIGHT, false, false, (SDL_Point){0, 0}, 0);
			touch_gesture_right_down = false;
			touch_gesture_edge_right = false;
		}

		if (rem == 0) {
			if (touch_pending_left) {
				commit_pending_left_press(now, true);
			} else if (touch_gesture_left_down) {
				bool has_drop_pos = !is_edge_touch(&e->tfinger);
				SDL_Point drop_pos = has_drop_pos ? event_get_touch_position(&e->tfinger) : (SDL_Point){0, 0};
				if (has_queued_touch_left_press()) {
					// Preserve drag start for the queued press, and replay drop_pos
					// on release so quick single-batch drags drop at the end point.
					touch_drag_has_pending_pos = false;
					enqueue_touch_btn(SDL_BUTTON_LEFT, false, has_drop_pos, drop_pos, 0);
				} else {
					if (has_drop_pos) {
						event_set_mouse_internal_location(drop_pos.x, drop_pos.y);
					}
					enqueue_touch_btn(SDL_BUTTON_LEFT, false, has_drop_pos, drop_pos, 0);
				}
				touch_gesture_left_down = false;
				touch_left_dragged = false;
			}
			touch_gesture_multi = false;
			touch_gesture_edge_right = false;
		}
		break;
	}

	case SDL_EVENT_FINGER_MOTION: {
#ifdef ALICEHUB_VITA
		if (sdl_TouchFingerTouchID(&e->tfinger) == 2)
			break;
#endif
		alicehub_on_touch_input();
		if (touch_gesture_multi || touch_gesture_edge_right ||
		    touch_gesture_right_down || touch_pending_right) {
			break;
		}
		if (touch_pending_left) {
			SDL_TouchID tid = sdl_TouchFingerTouchID(&e->tfinger);
			SDL_FingerID fid = sdl_TouchFingerID(&e->tfinger);
			if (tid == touch_pending_left_tid && fid == touch_pending_left_fid) {
				float dx = e->tfinger.x - touch_pending_left_nx;
				float dy = e->tfinger.y - touch_pending_left_ny;
				if (dx * dx + dy * dy >= TOUCH_LEFT_DRAG_SLOP_SQ) {
					uint32_t now = (uint32_t)SDL_GetTicks();
					touch_left_dragged = true;
					commit_pending_left_press(now, false);
					if (!is_edge_touch(&e->tfinger)) {
						SDL_Point cur_pos = event_get_touch_position(&e->tfinger);
						if (has_queued_touch_left_press()) {
							touch_drag_has_pending_pos = true;
							touch_drag_pending_pos = cur_pos;
						} else {
							event_set_mouse_internal_location(cur_pos.x, cur_pos.y);
						}
					}
				}
			}
			break;
		}
		if (touch_gesture_left_down && !is_edge_touch(&e->tfinger)) {
			SDL_Point cur_pos = event_get_touch_position(&e->tfinger);
			if (has_queued_touch_left_press()) {
				touch_drag_has_pending_pos = true;
				touch_drag_pending_pos = cur_pos;
			} else {
				event_set_mouse_internal_location(cur_pos.x, cur_pos.y);
			}
		}
		break;
	}

	case SDL_EVENT_JOYSTICK_ADDED:
		joy_open(e->jdevice.which);
		break;

#if (defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)) && XSYSTEM35_SDL_VERSION == 2
	case SDL_JOYDEVICEREMOVED:
		if (js && SDL_JoystickInstanceID(js) == e->jdevice.which) {
			joy_close();
			joyinfo = 0;
			switch_joy_buttons = 0;
			joy_init();
		}
		break;
#endif

	case SDL_EVENT_JOYSTICK_AXIS_MOTION:
#ifdef ALICEHUB_VITA
		/* Left Stick drives the virtual mouse cursor via vita_poll_gamepad(). */
		break;
#endif
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
		if (e->jaxis.axis > 1)
			break;
		joyinfo &= e->jaxis.axis == 0 ? ~0xc : ~3;
#endif
		if (abs(e->jaxis.value) < 0x4000) {
			joyinfo &= e->jaxis.axis == 0 ? ~0xc : ~3;
		} else {
			int i = (e->jaxis.axis == 0 ? 2 : 0) +
				(e->jaxis.value > 0 ? 1 : 0);
			joyinfo |= 1 << i;
		}
		break;

	case SDL_EVENT_JOYSTICK_BALL_MOTION:
		break;

	case SDL_EVENT_JOYSTICK_HAT_MOTION:
#ifdef ALICEHUB_LINUX
		if (gc && js && SDL_JoystickInstanceID(js) == e->jhat.which)
			break;
#endif
		joyinfo &= ~(SYS35KEY_UP | SYS35KEY_DOWN | SYS35KEY_LEFT | SYS35KEY_RIGHT);
		switch (e->jhat.value) {
		case SDL_HAT_UP:        joyinfo |= SYS35KEY_UP;    break;
		case SDL_HAT_DOWN:      joyinfo |= SYS35KEY_DOWN;  break;
		case SDL_HAT_LEFT:      joyinfo |= SYS35KEY_LEFT;  break;
		case SDL_HAT_RIGHT:     joyinfo |= SYS35KEY_RIGHT; break;
		case SDL_HAT_LEFTUP:    joyinfo |= SYS35KEY_LEFT  | SYS35KEY_UP;   break;
		case SDL_HAT_RIGHTUP:   joyinfo |= SYS35KEY_RIGHT | SYS35KEY_UP;   break;
		case SDL_HAT_LEFTDOWN:  joyinfo |= SYS35KEY_LEFT  | SYS35KEY_DOWN; break;
		case SDL_HAT_RIGHTDOWN: joyinfo |= SYS35KEY_RIGHT | SYS35KEY_DOWN; break;
		}
		break;

	case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
	case SDL_EVENT_JOYSTICK_BUTTON_UP:
		{
#ifdef ALICEHUB_LINUX
			if (gc && js && SDL_JoystickInstanceID(js) == e->jbutton.which)
				break;
#endif
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
			if (switch_controls_remapping()) {
				if (js && SDL_JoystickInstanceID(js) == e->jbutton.which) {
					uint32_t button = switch_controls_joystick_button(e->jbutton.button);
					if (e->type == SDL_EVENT_JOYSTICK_BUTTON_DOWN)
						switch_joy_buttons |= button;
					else
						switch_joy_buttons &= ~button;
				}
				break;
			}
#endif
			int mask = 0;
			switch (e->jbutton.button) {
			case 0: case 1: case 2: case 3:
				mask = 1 << (e->jbutton.button + 4);
				break;
#if defined(__SWITCH__)
			case 12: mask = SYS35KEY_LEFT;  break;
			case 13: mask = SYS35KEY_UP;    break;
			case 14: mask = SYS35KEY_RIGHT; break;
			case 15: mask = SYS35KEY_DOWN;  break;
#elif defined(__EMSCRIPTEN__)
			// Gamepads known to browsers get a "standard" mapping where D-pad
			// keys are mapped to buttons 12-15.
			case 12: mask = SYS35KEY_UP;    break;
			case 13: mask = SYS35KEY_DOWN;  break;
			case 14: mask = SYS35KEY_LEFT;  break;
			case 15: mask = SYS35KEY_RIGHT; break;
#endif
			}
			if (mask) {
				if (e->type == SDL_EVENT_JOYSTICK_BUTTON_DOWN)
					joyinfo |= mask;
				else
					joyinfo &= ~mask;
			}
		}
		break;
	default:
		if (e->type == custom_event_type) {
			switch (e->user.code) {
			case SIMULATE_RIGHT_BUTTON:
				if ((intptr_t)e->user.data1) {
					mouseb |= 1 << SDL_BUTTON_RIGHT;
					RawKeyInfo[KEY_MOUSE_RIGHT] = true;
					send_agsevent(AGSEVENT_BUTTON_PRESS, AGSEVENT_BUTTON_RIGHT);
				} else {
					mouseb &= ~(1 << SDL_BUTTON_RIGHT);
					RawKeyInfo[KEY_MOUSE_RIGHT] = false;
					send_agsevent(AGSEVENT_BUTTON_RELEASE, AGSEVENT_BUTTON_RIGHT);
				}
				break;
			case DEBUGGER_COMMAND:
				dbg_post_command(e->user.data1);
				break;
			case VIRTUAL_MENU_COMMAND:
				reset_touch_input_state(true);
				menu_open();
				reset_touch_input_state(false);
				break;
#ifdef _WIN32
			case WIN_MENU_COMMAND:
				win_menu_onCommand((uintptr_t)e->user.data1);
				break;
#endif
			}
		}
		break;
	}
}

void event_handle_event(SDL_Event *e) {
	gfx_convertEventCoordinates(e);
	handle_render_event(e, false);
}

/* Event処理 */
static void get_event(void) {
	enum scheduler_event scheduler_event = SCHEDULER_EVENT_INPUT_CHECK_MISS;

#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__)
	if (switch_menu35_poll(gfx_renderer)) {
		event_reset_input_state();
		mouse_wheel_up = mouse_wheel_down = 0;
		if (!switch_menu_lifecycle_pending()) {
			gfx_requestRedraw();
			gfx_updateScreen();
		}
	}
	escalayer_modifier_tick();
#elif defined(__EMSCRIPTEN__)
	escalayer_modifier_tick();
#endif
	advance_touch_events();
	alicehub_pump_events();
	gfx_servicePendingScreenshot();

	SDL_Event e;
	while (SDL_PollEvent(&e)) {
		scheduler_event = SCHEDULER_EVENT_INPUT_CHECK_HIT;
		event_handle_event(&e);
	}
#ifdef ALICEHUB_OHOS
	if (ohos_should_park_engine() &&
	    !sys_is_quit_requested() && !nact->is_quit &&
	    SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_QUIT, SDL_EVENT_QUIT) == 0 &&
	    SDL_PeepEvents(NULL, 0, SDL_PEEKEVENT, SDL_EVENT_TERMINATING, SDL_EVENT_TERMINATING) == 0) {
		ohos_park_while_backgrounded();
		if (!sys_is_quit_requested() && !nact->is_quit)
			gfx_requestRedraw();
	}
#endif
#ifdef ALICEHUB_VITA
	vita_poll_gamepad();
#endif
	reconcile_stale_touch_fingers();
	advance_touch_events();
	if (sys_is_quit_requested())
		nact_quit(false);
	scheduler_on_event(scheduler_event);
	if (game_id == GAME_RANCE4_V2)
		rance4v2_hack();
}

/* キー情報の取得 */
static void keyEventProsess(SDL_KeyboardEvent *e, bool pressed) {
	int code = keytable[sdl_KeyboardEventScancode(e)];
	set_raw_key(code, pressed);
}

static int event_get_key_nopump(void) {
	return ((RawKeyInfo[KEY_UP]     || RawKeyInfo[KEY_PAD_8])       |
	      ((RawKeyInfo[KEY_DOWN]  || RawKeyInfo[KEY_PAD_2]) << 1) |
	      ((RawKeyInfo[KEY_LEFT]  || RawKeyInfo[KEY_PAD_4]) << 2) |
	      ((RawKeyInfo[KEY_RIGHT] || RawKeyInfo[KEY_PAD_6]) << 3) |
	      (RawKeyInfo[KEY_RETURN] << 4) |
	      (RawKeyInfo[KEY_SPACE ] << 5) |
	      (RawKeyInfo[KEY_ESCAPE] << 6) |
	      (RawKeyInfo[KEY_TAB]    << 7));
}

int event_get_key(void) {
	get_event();
	return event_get_key_nopump();
}

bool event_rawkey_down(unsigned code) {
#if defined(ALICEHUB_RUNTIME_MENU) || defined(__SWITCH__)
	if (code == KEY_CTRL && switch_menu35_ctrl_skip())
		return true;
#elif defined(__EMSCRIPTEN__)
	if (code == KEY_CTRL && msgskip_isSkipping())
		return true;
#endif
	bool down = code < NUM_KEYCODES && RawKeyInfo[code];
	if (touch_phase_active && touch_applied_button &&
	    code == (unsigned)mouse_to_rawkey(touch_applied_button) && down) {
		touch_phase_observed = true;
	}
	return down;
}

void event_reset_input_state(void) {
	reset_touch_input_state(false);
	memset(RawKeyInfo, 0, sizeof(RawKeyInfo));
	mouseb = 0;
	joyinfo = 0;
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
	switch_joy_buttons = 0;
#endif
#ifdef ALICEHUB_VITA
	vita_release_injected_inputs();
#endif
}

bool event_is_touch_button_active(void) {
	return touch_applied_button != 0 || touch_gesture_left_down ||
	       touch_gesture_right_down || nr_touch_btn_queue > 0;
}

bool event_has_pending_touch_timers(void) {
	return nr_active_touch_fingers > 0 ||
	       touch_pending_left ||
	       touch_pending_right ||
	       touch_phase_active ||
	       nr_touch_btn_queue > 0;
}

void event_drain_stale_input_after_wait(void) {
	SDL_PumpEvents();
	SDL_FlushEvent(SDL_EVENT_FINGER_DOWN);
	SDL_FlushEvent(SDL_EVENT_FINGER_UP);
	SDL_FlushEvent(SDL_EVENT_FINGER_MOTION);
	SDL_FlushEvent(SDL_EVENT_MOUSE_BUTTON_DOWN);
	SDL_FlushEvent(SDL_EVENT_MOUSE_BUTTON_UP);
	reset_touch_input_state(false);
	mouseb = 0;
	RawKeyInfo[KEY_MOUSE_LEFT] = false;
	RawKeyInfo[KEY_MOUSE_MIDDLE] = false;
	RawKeyInfo[KEY_MOUSE_RIGHT] = false;
}

static int event_get_mouse_nopump(SDL_Point *p) {
	if (p) {
		*p = mouse_pos;
	}

	if (touch_pending_left)
		touch_pending_left_hover_observed = true;
	if (touch_phase_active)
		touch_phase_observed = true;

	int m1 = mouseb & (1 << 1) ? SYS35KEY_RET : 0;
	int m2 = mouseb & (1 << 3) ? SYS35KEY_SPC : 0;
	return m1 | m2;
}

int event_get_mouse(SDL_Point *p) {
	get_event();
	return event_get_mouse_nopump(p);
}

void event_get_wheel(vmvar_t *forward, vmvar_t *back) {
	*forward = mouse_wheel_up;
	*back = mouse_wheel_down;

#ifdef __EMSCRIPTEN__
	EM_ASM( xsystem35.texthook.disableWheelEvent(100) );
#endif
}

void event_clear_wheel(void) {
	mouse_wheel_up = mouse_wheel_down = 0;
}

static int event_get_joy_nopump(void) {
#ifdef ALICEHUB_WINDOWS
	if (windows_controls_profile()) {
		uint32_t physical = 0;
		if (gc) {
			physical = switch_controls_gamecontroller(gc);
			physical |= windows_controls_stick(
				SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX),
				SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY));
		} else if (js && SDL_JoystickGetAttached(js)) {
			physical = switch_joy_buttons;
			if (SDL_JoystickNumAxes(js) >= 2)
				physical |= windows_controls_stick(SDL_JoystickGetAxis(js, 0), SDL_JoystickGetAxis(js, 1));
			if (SDL_JoystickNumHats(js) > 0) {
				Uint8 hat = SDL_JoystickGetHat(js, 0);
				if (hat & SDL_HAT_UP) physical |= 1u << CP_UP;
				if (hat & SDL_HAT_DOWN) physical |= 1u << CP_DOWN;
				if (hat & SDL_HAT_LEFT) physical |= 1u << CP_LEFT;
				if (hat & SDL_HAT_RIGHT) physical |= 1u << CP_RIGHT;
			}
		}
		return switch_controls_buttons(physical) & 0xff;
	}
#endif
#ifdef ALICEHUB_LINUX
	if (gc) {
#ifdef ALICEHUB_VITA
		uint32_t mapped = vita_effective_gc_mask(gc);
		return joyinfo | (mapped & 0xff);
#else
		uint32_t physical = switch_controls_gamecontroller(gc);
		if (switch_controls_has_tuning()) {
			physical |= switch_controls_stick(
				SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTX),
				SDL_GameControllerGetAxis(gc, SDL_CONTROLLER_AXIS_LEFTY));
		}
		uint32_t mapped = switch_controls_remapping()
			? switch_controls_buttons(physical)
			: physical;
		return joyinfo | (mapped & 0xff);
#endif
	}
#endif
#if defined(ALICEHUB_CONTROLS) || defined(__SWITCH__)
	if (switch_controls_remapping())
		return joyinfo | (switch_controls_buttons(switch_joy_buttons) & 0xff);
#endif
	return joyinfo;
}

int event_get_joy(void) {
	get_event();
	return event_get_joy_nopump();
}

int event_get_input_info(void) {
	get_event();
	return event_get_mouse_nopump(NULL) | event_get_key_nopump() | event_get_joy_nopump();
}

void event_inject_mouse_motion(int x, int y) {
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	SDL_Event e = { .motion = { .type = SDL_EVENT_MOUSE_MOTION, .x = x, .y = y } };
	handle_render_event(&e, true);
#else
	event_set_mouse_internal_location(x, y);
#endif
}

void event_inject_mouse_button(int sdl_button, bool pressed, int x, int y) {
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	SDL_Event e = { .button = {
		.type = pressed ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP,
		.button = sdl_button, .x = x >= 0 ? x : mouse_pos.x, .y = y >= 0 ? y : mouse_pos.y,
	} };
	handle_render_event(&e, true);
#else
	if (x >= 0 && y >= 0) {
		mouse_pos.x = x;
		mouse_pos.y = y;
	}
	int rawkey = mouse_to_rawkey(sdl_button);
	int agsbtn = mouse_to_agsevent(sdl_button);
	if (rawkey) {
		if (pressed)
			mouseb |= (1 << sdl_button);
		else
			mouseb &= ~(1 << sdl_button);
		RawKeyInfo[rawkey] = pressed;
		send_agsevent(pressed ? AGSEVENT_BUTTON_PRESS : AGSEVENT_BUTTON_RELEASE, agsbtn);
	}
#endif
}

void event_inject_mouse_wheel(int dir) {
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	SDL_Event e = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL, .y = dir,
#if XSYSTEM35_SDL_VERSION >= 3
		.integer_y = dir,
#endif
	} };
	handle_render_event(&e, true);
#else
	if (dir > 0)
		mouse_wheel_up++;
	else if (dir < 0)
		mouse_wheel_down++;
	if (dir != 0)
		send_agsevent(AGSEVENT_MOUSE_WHEEL, dir);
#endif
}

void event_inject_rawkey(int keycode, bool pressed) {
	if (keycode <= 0 || keycode >= 256)
		return;
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	for (int i = 1; i < SDL_SCANCODE_COUNT; i++) {
		if (keytable[i] != keycode)
			continue;
		SDL_Event e = { .key = { .type = pressed ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP,
#if XSYSTEM35_SDL_VERSION == 2
			.keysym = { .scancode = i, .sym = SDL_GetKeyFromScancode(i) },
#else
			.scancode = i, .key = SDL_GetKeyFromScancode(i, SDL_KMOD_NONE, true),
#endif
		} };
		handle_render_event(&e, true);
		return;
	}
#endif
	set_raw_key(keycode, pressed);
}

void event_inject_joy_mask(int mask, bool pressed) {
	if (pressed)
		joyinfo |= mask;
	else
		joyinfo &= ~mask;
}

void event_post_debugger_command(void *data) {
	SDL_Event event = {
		.user = {
			.type = custom_event_type,
			.code = DEBUGGER_COMMAND,
			.data1 = data
		}
	};
	SDL_PushEvent(&event);
}

#ifdef _WIN32
void event_post_win_menu_command(uintptr_t wparam) {
	SDL_Event event = {
		.user = {
			.type = custom_event_type,
			.code = WIN_MENU_COMMAND,
			.data1 = (void *)wparam
		}
	};
	SDL_PushEvent(&event);
}
#endif

#ifdef __EMSCRIPTEN__
EMSCRIPTEN_KEEPALIVE
void simulate_right_button(int pressed) {
	SDL_Event event = {
		.user = {
			.type = custom_event_type,
			.code = SIMULATE_RIGHT_BUTTON,
			.data1 = (void*)pressed
		}
	};
	SDL_PushEvent(&event);
}
#endif
