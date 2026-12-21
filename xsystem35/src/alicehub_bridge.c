/*
 * AliceHub Android JNI bridge for xsystem35 (System 3.9):
 * - Virtual gamepad, physical Android controller, cursor overlay, and Ctrl skip
 * - Escalayer live state reading, locks, and actions
 * - Full GameModifierBridge JNI surface expected by the :game process
 */

#include "config.h"

#if defined(__ANDROID__) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(ALICEHUB_OHOS)

#ifdef __ANDROID__
#include <jni.h>
#elif defined(ALICEHUB_IOS)
#include "EnginePlatform.h"
#endif
#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdl_compat.h"
#include "cJSON.h"
#include "event.h"
#include "font.h"
#include "gfx.h"
#include "gfx_video.h"
#include "input.h"
#include "msgskip.h"
#include "nact.h"
#include "s39ain.h"
#include "system.h"
#include "texthook.h"
#include "variable.h"
#include "volume.h"
#include "alicehub_bridge.h"
#include "escalayer_modifier.h"
#include "xsystem35_main.h"

#if (defined(__ELF__) || defined(__APPLE__)) && (defined(__GNUC__) || defined(__clang__)) && !defined(__EMSCRIPTEN__)
__attribute__((weak)) void gfx_android_wake_idle(void) {}
__attribute__((weak)) void gfx_android_wait_translating(uint32_t max_ms) { SDL_Delay(max_ms); }
#endif

// Keep in sync with XSystem4Activity.kt and GamepadBridge.kt
#define COMMAND_TOGGLE_CTRL_OVERLAY 0x8002
#define COMMAND_CURSOR_STATE        0x8004
#define COMMAND_GAMEPAD_UI_EVENT    0x8005

#define GAMEPAD_UI_EMU_CMD          1

#define ACTION_NONE        0
#define ACTION_VK          1
#define ACTION_MOUSE_BTN   2
#define ACTION_MOUSE_WHEEL 3
#define ACTION_CTRL_TOGGLE 4
#define ACTION_JOYPAD_BTN  5
#define ACTION_COMBO       6
#define ACTION_EMU_CMD     7

#define STICK_NONE         0
#define STICK_MOUSE        1
#define STICK_ARROWS       2
#define STICK_WASD         3
#define STICK_WHEEL        4
#define STICK_JOYPAD       5

#define EMU_TOGGLE_VPAD    1
#define EMU_OPEN_MENU      2
#define EMU_TOGGLE_CURSOR  3
#define EMU_SCREENSHOT     4
#define EMU_OPEN_EDITOR    5
#define EMU_QUICKSAVE      6
#define EMU_QUICKLOAD      7
#define EMU_TOGGLE_ABXY_SWAP 8

#define PAD_A              0
#define PAD_B              1
#define PAD_X              2
#define PAD_Y              3
#define PAD_BACK           4
#define PAD_GUIDE          5
#define PAD_START          6
#define PAD_L3             7
#define PAD_R3             8
#define PAD_LB             9
#define PAD_RB             10
#define PAD_DPAD_UP        11
#define PAD_DPAD_DOWN      12
#define PAD_DPAD_LEFT      13
#define PAD_DPAD_RIGHT     14
#define PAD_LT             15
#define PAD_RT             16
#define NR_PAD_SLOTS       17

#define MAX_VPAD_SLOTS     32
#define WHEEL_REPEAT_MS    120

typedef struct {
	uint8_t type;
	int16_t code;
	int16_t code2;
	bool toggle_mode;
} action_spec_t;

typedef struct {
	bool phys_down;
	bool pending_press_edge;
	action_spec_t pending_action;
	bool prev_phys_down;
	bool latched;
	action_spec_t action;
} vpad_slot_t;

static pthread_mutex_t bridge_lock = PTHREAD_MUTEX_INITIALIZER;
static struct gamepad_config {
	bool initialized;
	bool phys_enabled;
	bool swap_ab_xy;
	int phys_left_stick_mode;
	int phys_right_stick_mode;
	int phys_dpad_mode;
	int vpad_left_stick_mode;
	int vpad_right_stick_mode;
	float deadzone;
	float cursor_speed_px;
	action_spec_t phys_bindings[NR_PAD_SLOTS];
} gp_cfg;

static float vpad_stick_x[2];
static float vpad_stick_y[2];
static int vpad_dpad_mode = STICK_NONE;
static bool vpad_dpad_dir[4]; // L, R, U, D
static vpad_slot_t vpad_slots[MAX_VPAD_SLOTS];

static struct {
	bool active;
	int device_id;
	bool btn_down[NR_PAD_SLOTS];
	uint32_t pending_presses;
	bool prev_down[NR_PAD_SLOTS];
	bool latched[NR_PAD_SLOTS];
	float axes[6]; // lx, ly, rx, ry, lt, rt
	float hat_x, hat_y;
} android_pad;

// Cursor and applied state (SDL_main thread only after pump)
static float cursor_x = -1.0f;
static float cursor_y = -1.0f;
static bool cursor_visible = false;
static bool pending_cursor_reset = false;
static bool pending_cursor_vis = false;
static uint32_t last_pump_tick = 0;
static uint32_t last_wheel_tick = 0;
static int prev_stick_wheel_dir = 0;

static bool ctrl_skip_latched = false;
static bool ctrl_skip_applied = false;
static bool bridge_ctrl_down = false;
static bool pending_ctrl_set = false;
static bool pending_ctrl_val = false;

static bool bridge_vk_down[256];
static int bridge_mouse_mask = 0;
static int bridge_joy_mask = 0;

#ifdef ALICEHUB_IOS
static unsigned pending_commands;
static bool s_ios_cursor_valid = false;
static int s_ios_cursor_last_ix = -1;
static int s_ios_cursor_last_iy = -1;
static uint8_t s_ios_cursor_last_flags = 0;
#elif defined(__ANDROID__)
static int s_android_last_cursor_param = -1;
#endif

static void init_cfg_defaults_locked(void) {
	if (gp_cfg.initialized)
		return;
	gp_cfg.initialized = true;
	gp_cfg.phys_enabled = true;
	gp_cfg.swap_ab_xy = false;
	gp_cfg.phys_left_stick_mode = STICK_MOUSE;
	gp_cfg.phys_right_stick_mode = STICK_WHEEL;
	gp_cfg.phys_dpad_mode = STICK_ARROWS;
	gp_cfg.vpad_left_stick_mode = STICK_MOUSE;
	gp_cfg.vpad_right_stick_mode = STICK_NONE;
	gp_cfg.deadzone = 0.18f;
	gp_cfg.cursor_speed_px = 520.0f;

	memset(gp_cfg.phys_bindings, 0, sizeof(gp_cfg.phys_bindings));
	gp_cfg.phys_bindings[PAD_A] = (action_spec_t){ACTION_MOUSE_BTN, KEY_MOUSE_LEFT, 0, false};
	gp_cfg.phys_bindings[PAD_B] = (action_spec_t){ACTION_MOUSE_BTN, KEY_MOUSE_RIGHT, 0, false};
	gp_cfg.phys_bindings[PAD_X] = (action_spec_t){ACTION_VK, KEY_SPACE, 0, false};
	gp_cfg.phys_bindings[PAD_Y] = (action_spec_t){ACTION_VK, KEY_RETURN, 0, false};
	gp_cfg.phys_bindings[PAD_LB] = (action_spec_t){ACTION_MOUSE_WHEEL, 1, 0, false};
	gp_cfg.phys_bindings[PAD_RB] = (action_spec_t){ACTION_MOUSE_WHEEL, -1, 0, false};
	gp_cfg.phys_bindings[PAD_LT] = (action_spec_t){ACTION_VK, KEY_ESCAPE, 0, false};
	gp_cfg.phys_bindings[PAD_RT] = (action_spec_t){ACTION_CTRL_TOGGLE, 0, 0, true};
	gp_cfg.phys_bindings[PAD_BACK] = (action_spec_t){ACTION_EMU_CMD, EMU_TOGGLE_CURSOR, 0, false};
	gp_cfg.phys_bindings[PAD_START] = (action_spec_t){ACTION_EMU_CMD, EMU_OPEN_MENU, 0, false};
	gp_cfg.phys_bindings[PAD_GUIDE] = (action_spec_t){ACTION_EMU_CMD, EMU_TOGGLE_VPAD, 0, false};
	gp_cfg.phys_bindings[PAD_L3] = (action_spec_t){ACTION_VK, KEY_SHIFT, 0, false};
	gp_cfg.phys_bindings[PAD_R3] = (action_spec_t){ACTION_MOUSE_BTN, KEY_MOUSE_LEFT, 0, false};
}

static void parse_binding_json(cJSON *obj, action_spec_t *out) {
	if (!obj || !cJSON_IsObject(obj))
		return;
	cJSON *t = cJSON_GetObjectItemCaseSensitive(obj, "type");
	cJSON *c = cJSON_GetObjectItemCaseSensitive(obj, "code");
	cJSON *c2 = cJSON_GetObjectItemCaseSensitive(obj, "code2");
	cJSON *tg = cJSON_GetObjectItemCaseSensitive(obj, "toggle");
	out->type = (uint8_t)(cJSON_IsNumber(t) ? t->valueint : 0);
	out->code = (int16_t)(cJSON_IsNumber(c) ? c->valueint : 0);
	out->code2 = (int16_t)(cJSON_IsNumber(c2) ? c2->valueint : 0);
	out->toggle_mode = cJSON_IsBool(tg) ? cJSON_IsTrue(tg) : false;
}

#ifdef __ANDROID__
static int android_keycode_to_pad_slot(int keycode) {
	switch (keycode) {
	case 96:  return PAD_A;
	case 97:  return PAD_B;
	case 99:  return PAD_X;
	case 100: return PAD_Y;
	case 102: return PAD_LB;
	case 103: return PAD_RB;
	case 104: return PAD_LT;
	case 105: return PAD_RT;
	case 106: return PAD_L3;
	case 107: return PAD_R3;
	case 108: return PAD_START;
	case 109: return PAD_BACK;
	case 110: return PAD_GUIDE;
	case 19:  return PAD_DPAD_UP;
	case 20:  return PAD_DPAD_DOWN;
	case 21:  return PAD_DPAD_LEFT;
	case 22:  return PAD_DPAD_RIGHT;
	case 23:  return PAD_A;
	case 188: return PAD_A;
	case 189: return PAD_B;
	case 190: return PAD_X;
	case 191: return PAD_Y;
	case 192: return PAD_LB;
	case 193: return PAD_RB;
	case 194: return PAD_LT;
	case 195: return PAD_RT;
	case 196: return PAD_BACK;
	case 197: return PAD_START;
	case 198: return PAD_L3;
	case 199: return PAD_R3;
	default:  return -1;
	}
}

#endif

static int vk_to_sdl_mouse_button(int vk) {
	switch (vk) {
	case KEY_MOUSE_LEFT:   return SDL_BUTTON_LEFT;
	case KEY_MOUSE_RIGHT:  return SDL_BUTTON_RIGHT;
	case KEY_MOUSE_MIDDLE: return SDL_BUTTON_MIDDLE;
	case 3:                return SDL_BUTTON_RIGHT;
	default:               return 0;
	}
}

static void send_cursor_ui_state(bool force, bool vis_state, float cx_val, float cy_val, bool ctrl_applied) {
#if !defined(__ANDROID__) && !defined(ALICEHUB_IOS)
	(void)force;
	(void)vis_state;
	(void)cx_val;
	(void)cy_val;
	(void)ctrl_applied;
	return;
#else
#ifdef __ANDROID__
	(void)ctrl_applied;
	if (!force && !vis_state && s_android_last_cursor_param >= 0 && ((s_android_last_cursor_param >> 28) == 0))
		return;
#else
	uint8_t cur_flags = (uint8_t)((vis_state ? 1 : 0) | (ctrl_applied ? 2 : 0));
	if (!force && !vis_state && s_ios_cursor_valid && cur_flags == s_ios_cursor_last_flags)
		return;
#endif
	SDL_Window *win = gfx_getWindow();
	int ww = 0, wh = 0;
	if (win)
		SDL_GetWindowSize(win, &ww, &wh);
	if (ww <= 1 || wh <= 1)
		return;

	int vw = 640, vh = 480;
	gfx_getViewSize(&vw, &vh);
	if (vw <= 0) vw = 640;
	if (vh <= 0) vh = 480;

	int cx = (cx_val >= 0.0f) ? (int)(cx_val + 0.5f) : (vw / 2);
	int cy = (cy_val >= 0.0f) ? (int)(cy_val + 0.5f) : (vh / 2);
	SDL_Rect wrect = gfx_viewToWindowRect((SDL_Rect){cx, cy, 1, 1});

	float nx = (float)wrect.x / (float)(ww - 1);
	float ny = (float)wrect.y / (float)(wh - 1);
	if (nx < 0.0f) nx = 0.0f;
	if (nx > 1.0f) nx = 1.0f;
	if (ny < 0.0f) ny = 0.0f;
	if (ny > 1.0f) ny = 1.0f;

	int ix = (int)(nx * 16383.0f + 0.5f);
	int iy = (int)(ny * 16383.0f + 0.5f);
#ifdef __ANDROID__
	int vis = vis_state ? 1 : 0;
	int param = (ix & 0x3FFF) | ((iy & 0x3FFF) << 14) | (vis << 28);
	if (force || param != s_android_last_cursor_param) {
		s_android_last_cursor_param = param;
		SDL_AndroidSendMessage(COMMAND_CURSOR_STATE, param);
	}
#elif defined(ALICEHUB_IOS)
	if (force || !s_ios_cursor_valid || cur_flags != s_ios_cursor_last_flags ||
	    (vis_state && (ix != s_ios_cursor_last_ix || iy != s_ios_cursor_last_iy))) {
		s_ios_cursor_valid = true;
		s_ios_cursor_last_flags = cur_flags;
		s_ios_cursor_last_ix = ix;
		s_ios_cursor_last_iy = iy;
		alicehub_ios_gamepad_frame(nx, ny, vis_state, false, false, ctrl_applied);
	}
#endif
#endif
}

static void apply_vk_or_mouse(int vk, bool *desired_vk, int *desired_mouse_mask) {
	int sdl_btn = 0;
	if (vk == KEY_MOUSE_LEFT)
		sdl_btn = SDL_BUTTON_LEFT;
	else if (vk == KEY_MOUSE_RIGHT)
		sdl_btn = SDL_BUTTON_RIGHT;
	else if (vk == KEY_MOUSE_MIDDLE)
		sdl_btn = SDL_BUTTON_MIDDLE;

	if (sdl_btn != 0) {
		*desired_mouse_mask |= (1 << sdl_btn);
	} else if (vk > 0 && vk < 256) {
		desired_vk[vk] = true;
	}
}

static void record_emu_cmd_locked(int cmd, int vw, int vh,
	bool *moved_cursor, bool *force_cursor_ui, unsigned *pending_emu_cmds) {
	if (cmd == EMU_TOGGLE_CURSOR) {
		if (cursor_x < 0.0f || cursor_y < 0.0f) {
			cursor_x = vw * 0.5f;
			cursor_y = vh * 0.5f;
		}
		cursor_visible = !cursor_visible;
		if (cursor_visible)
			*moved_cursor = true;
		*force_cursor_ui = true;
	} else if (cmd > 0 && cmd <= EMU_TOGGLE_ABXY_SWAP) {
		*pending_emu_cmds |= (1u << cmd);
#ifdef ALICEHUB_IOS
		pending_commands |= (1u << cmd);
#endif
	}
}

static void accumulate_action(const action_spec_t *act, bool active, bool press_edge,
	int vw, int vh, bool *desired_vk, int *desired_mouse_mask, int *desired_joy_mask,
	int *wheel_dir, bool *want_ctrl, bool *moved_cursor, bool *force_cursor_ui,
	unsigned *pending_emu_cmds) {
	switch (act->type) {
	case ACTION_VK:
		if (active) {
			if (act->code == KEY_CTRL)
				*want_ctrl = true;
			else
				apply_vk_or_mouse(act->code, desired_vk, desired_mouse_mask);
		}
		break;
	case ACTION_MOUSE_BTN:
		if (active) {
			int btn = vk_to_sdl_mouse_button(act->code);
			if (btn > 0)
				*desired_mouse_mask |= (1 << btn);
		}
		break;
	case ACTION_MOUSE_WHEEL:
		if (active) {
			uint32_t now = SDL_GetTicks();
			if (press_edge || (now - last_wheel_tick) >= WHEEL_REPEAT_MS) {
				*wheel_dir = (act->code >= 0) ? 1 : -1;
				last_wheel_tick = now;
			}
		}
		break;
	case ACTION_CTRL_TOGGLE:
		if (press_edge)
			ctrl_skip_latched = !ctrl_skip_latched;
		if (!act->toggle_mode && active)
			*want_ctrl = true;
		break;
	case ACTION_JOYPAD_BTN:
		if (active) {
			int bit = act->code;
			if (bit >= 0 && bit <= 7)
				*desired_joy_mask |= (1 << bit);
			else
				*desired_joy_mask |= (bit & 0xFF);
		}
		break;
	case ACTION_COMBO:
		if (active) {
			apply_vk_or_mouse(act->code, desired_vk, desired_mouse_mask);
			apply_vk_or_mouse(act->code2, desired_vk, desired_mouse_mask);
		}
		break;
	case ACTION_EMU_CMD:
		if (press_edge)
			record_emu_cmd_locked(act->code, vw, vh, moved_cursor, force_cursor_ui, pending_emu_cmds);
		break;
	}
}

static void process_directional_mode(int mode, float x, float y, float dt_sec, float speed_px,
	int vw, int vh, bool *desired_vk, int *desired_joy_mask, int *wheel_dir, bool *moved_cursor) {
	if (mode == STICK_NONE || (x == 0.0f && y == 0.0f))
		return;
	if (mode == STICK_MOUSE) {
		if (cursor_x < 0.0f || cursor_y < 0.0f) {
			cursor_x = vw * 0.5f;
			cursor_y = vh * 0.5f;
		}
		cursor_x += x * speed_px * dt_sec;
		cursor_y += y * speed_px * dt_sec;
		if (cursor_x < 0.0f) cursor_x = 0.0f;
		if (cursor_x > (float)(vw - 1)) cursor_x = (float)(vw - 1);
		if (cursor_y < 0.0f) cursor_y = 0.0f;
		if (cursor_y > (float)(vh - 1)) cursor_y = (float)(vh - 1);
		cursor_visible = true;
		*moved_cursor = true;
	} else if (mode == STICK_ARROWS) {
		if (x < -0.35f) desired_vk[KEY_LEFT] = true;
		if (x >  0.35f) desired_vk[KEY_RIGHT] = true;
		if (y < -0.35f) desired_vk[KEY_UP] = true;
		if (y >  0.35f) desired_vk[KEY_DOWN] = true;
	} else if (mode == STICK_WASD) {
		if (x < -0.35f) desired_vk[KEY_A] = true;
		if (x >  0.35f) desired_vk[KEY_D] = true;
		if (y < -0.35f) desired_vk[KEY_W] = true;
		if (y >  0.35f) desired_vk[KEY_S] = true;
	} else if (mode == STICK_WHEEL) {
		int dir = (y < -0.45f) ? 1 : ((y > 0.45f) ? -1 : 0);
		if (dir != 0) {
			uint32_t now = SDL_GetTicks();
			if (dir != prev_stick_wheel_dir || (now - last_wheel_tick) >= WHEEL_REPEAT_MS) {
				*wheel_dir = dir;
				last_wheel_tick = now;
				prev_stick_wheel_dir = dir;
			}
		} else {
			prev_stick_wheel_dir = 0;
		}
	} else if (mode == STICK_JOYPAD) {
		if (x < -0.35f) *desired_joy_mask |= SYS35KEY_LEFT;
		if (x >  0.35f) *desired_joy_mask |= SYS35KEY_RIGHT;
		if (y < -0.35f) *desired_joy_mask |= SYS35KEY_UP;
		if (y >  0.35f) *desired_joy_mask |= SYS35KEY_DOWN;
	}
}

static float apply_deadzone(float v, float dz) {
	float a = fabsf(v);
	if (a <= dz)
		return 0.0f;
	float s = (a - dz) / (1.0f - dz);
	return v < 0.0f ? -s : s;
}

#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
static void apply_virtual_stick_deadzone(float *x, float *y) {
	*x = apply_deadzone(*x, gp_cfg.deadzone);
	*y = apply_deadzone(*y, gp_cfg.deadzone);
}
#endif

void alicehub_on_touch_input(void) {
	bool was_visible = false;
	float cx = -1.0f;
	float cy = -1.0f;
	bool applied = false;
	pthread_mutex_lock(&bridge_lock);
	if (cursor_visible) {
		cursor_visible = false;
		was_visible = true;
		cx = cursor_x;
		cy = cursor_y;
		applied = ctrl_skip_applied;
	}
	pthread_mutex_unlock(&bridge_lock);
	if (was_visible)
		send_cursor_ui_state(true, false, cx, cy, applied);
}

bool alicehub_has_active_continuous_input(void) {
	bool active = false;
	pthread_mutex_lock(&bridge_lock);
	if (ctrl_skip_latched || ctrl_skip_applied || pending_ctrl_set || pending_cursor_reset) {
		active = true;
	}
	if (!active) {
		for (int stick = 0; stick < 2; stick++) {
			if (vpad_stick_x[stick] != 0.0f || vpad_stick_y[stick] != 0.0f) {
				active = true;
				break;
			}
		}
	}
	if (!active && (vpad_dpad_dir[0] || vpad_dpad_dir[1] || vpad_dpad_dir[2] || vpad_dpad_dir[3])) {
		active = true;
	}
	if (!active) {
		for (int i = 0; i < MAX_VPAD_SLOTS; i++) {
			if (vpad_slots[i].phys_down || vpad_slots[i].pending_press_edge ||
			    vpad_slots[i].latched || vpad_slots[i].prev_phys_down) {
				active = true;
				break;
			}
		}
	}
	if (!active && android_pad.active && (!gp_cfg.initialized || gp_cfg.phys_enabled)) {
		active = android_pad.pending_presses != 0;
		float dz = gp_cfg.initialized ? gp_cfg.deadzone : 0.18f;
		for (int s = 0; s < NR_PAD_SLOTS; s++) {
			if (android_pad.btn_down[s] || android_pad.prev_down[s] || android_pad.latched[s]) {
				active = true;
				break;
			}
		}
		if (!active &&
		    (fabsf(android_pad.axes[0]) > dz || fabsf(android_pad.axes[1]) > dz ||
		     fabsf(android_pad.axes[2]) > dz || fabsf(android_pad.axes[3]) > dz ||
		     android_pad.axes[4] > 0.45f || android_pad.axes[5] > 0.45f ||
		     android_pad.hat_x != 0.0f || android_pad.hat_y != 0.0f)) {
			active = true;
		}
	}
	pthread_mutex_unlock(&bridge_lock);
	return active;
}

void alicehub_pump_events(void) {
	uint32_t now = SDL_GetTicks();
	float dt_sec = last_pump_tick ? (float)(now - last_pump_tick) / 1000.0f : 0.016f;
	if (dt_sec > 0.1f) dt_sec = 0.1f;
	last_pump_tick = now;

	bool desired_vk[256];
	memset(desired_vk, 0, sizeof(desired_vk));
	int desired_mouse_mask = 0;
	int desired_joy_mask = 0;
	int wheel_dir = 0;
	bool want_ctrl = false;
	bool moved_cursor = false;
	bool force_cursor_ui = false;
	unsigned pending_emu_cmds = 0;

	int vw = 640, vh = 480;
	gfx_getViewSize(&vw, &vh);
	if (vw <= 0) vw = 640;
	if (vh <= 0) vh = 480;


	pthread_mutex_lock(&bridge_lock);
	init_cfg_defaults_locked();

	if (pending_ctrl_set) {
		ctrl_skip_latched = pending_ctrl_val;
		pending_ctrl_set = false;
	}
	if (pending_cursor_reset) {
		pending_cursor_reset = false;
		cursor_visible = pending_cursor_vis;
		if (cursor_visible && (cursor_x < 0.0f || cursor_y < 0.0f)) {
			cursor_x = vw * 0.5f;
			cursor_y = vh * 0.5f;
		}
		if (cursor_visible)
			moved_cursor = true;
	}

	// Virtual buttons
	for (int i = 0; i < MAX_VPAD_SLOTS; i++) {
		vpad_slot_t *s = &vpad_slots[i];
		bool down = s->phys_down;
		action_spec_t act = s->action;
		if (s->pending_press_edge) {
			s->pending_press_edge = false;
			down = true;
			act = s->pending_action;
		}
		bool edge = down && !s->prev_phys_down;
		s->prev_phys_down = down;
		if (act.toggle_mode && act.type != ACTION_CTRL_TOGGLE) {
			if (edge)
				s->latched = !s->latched;
			accumulate_action(&act, s->latched, edge, vw, vh, desired_vk, &desired_mouse_mask,
				&desired_joy_mask, &wheel_dir, &want_ctrl, &moved_cursor, &force_cursor_ui,
				&pending_emu_cmds);
		} else {
			accumulate_action(&act, down, edge, vw, vh, desired_vk, &desired_mouse_mask,
				&desired_joy_mask, &wheel_dir, &want_ctrl, &moved_cursor, &force_cursor_ui,
				&pending_emu_cmds);
		}
	}

	// Virtual sticks & D-pad
	for (int stick = 0; stick < 2; stick++) {
		float x = vpad_stick_x[stick], y = vpad_stick_y[stick];
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
		apply_virtual_stick_deadzone(&x, &y);
#endif
		int mode = stick == 0 ? gp_cfg.vpad_left_stick_mode : gp_cfg.vpad_right_stick_mode;
		process_directional_mode(mode, x, y, dt_sec, gp_cfg.cursor_speed_px, vw, vh,
			desired_vk, &desired_joy_mask, &wheel_dir, &moved_cursor);
	}
	float vdx = (vpad_dpad_dir[1] ? 1.0f : 0.0f) - (vpad_dpad_dir[0] ? 1.0f : 0.0f);
	float vdy = (vpad_dpad_dir[3] ? 1.0f : 0.0f) - (vpad_dpad_dir[2] ? 1.0f : 0.0f);
	process_directional_mode(vpad_dpad_mode, vdx, vdy,
		dt_sec, gp_cfg.cursor_speed_px, vw, vh, desired_vk, &desired_joy_mask, &wheel_dir, &moved_cursor);

	// Physical Android controller
	if (gp_cfg.phys_enabled && android_pad.active) {
		for (int s = 0; s < NR_PAD_SLOTS; s++) {
			int mapped_slot = s;
			if (gp_cfg.swap_ab_xy) {
				if (s == PAD_A) mapped_slot = PAD_B;
				else if (s == PAD_B) mapped_slot = PAD_A;
				else if (s == PAD_X) mapped_slot = PAD_Y;
				else if (s == PAD_Y) mapped_slot = PAD_X;
			}
			bool down = android_pad.btn_down[s] || (android_pad.pending_presses & (1u << s));
			if (s == PAD_LT && android_pad.axes[4] > 0.45f) down = true;
			if (s == PAD_RT && android_pad.axes[5] > 0.45f) down = true;
			bool edge = down && !android_pad.prev_down[s];
			android_pad.prev_down[s] = down;

			const action_spec_t *act = &gp_cfg.phys_bindings[mapped_slot];
			if (act->toggle_mode && act->type != ACTION_CTRL_TOGGLE) {
				if (edge)
					android_pad.latched[s] = !android_pad.latched[s];
				accumulate_action(act, android_pad.latched[s], edge, vw, vh, desired_vk,
					&desired_mouse_mask, &desired_joy_mask, &wheel_dir, &want_ctrl,
					&moved_cursor, &force_cursor_ui, &pending_emu_cmds);
			} else {
				accumulate_action(act, down, edge, vw, vh, desired_vk,
					&desired_mouse_mask, &desired_joy_mask, &wheel_dir, &want_ctrl,
					&moved_cursor, &force_cursor_ui, &pending_emu_cmds);
			}
		}
		android_pad.pending_presses = 0;

		float lx = apply_deadzone(android_pad.axes[0], gp_cfg.deadzone);
		float ly = apply_deadzone(android_pad.axes[1], gp_cfg.deadzone);
		float rx = apply_deadzone(android_pad.axes[2], gp_cfg.deadzone);
		float ry = apply_deadzone(android_pad.axes[3], gp_cfg.deadzone);
		process_directional_mode(gp_cfg.phys_left_stick_mode, lx, ly,
			dt_sec, gp_cfg.cursor_speed_px, vw, vh, desired_vk, &desired_joy_mask, &wheel_dir, &moved_cursor);
		process_directional_mode(gp_cfg.phys_right_stick_mode, rx, ry,
			dt_sec, gp_cfg.cursor_speed_px, vw, vh, desired_vk, &desired_joy_mask, &wheel_dir, &moved_cursor);

		float dx = android_pad.hat_x;
		float dy = android_pad.hat_y;
		if (android_pad.btn_down[PAD_DPAD_LEFT]) dx = -1.0f;
		if (android_pad.btn_down[PAD_DPAD_RIGHT]) dx = 1.0f;
		if (android_pad.btn_down[PAD_DPAD_UP]) dy = -1.0f;
		if (android_pad.btn_down[PAD_DPAD_DOWN]) dy = 1.0f;
		process_directional_mode(gp_cfg.phys_dpad_mode, dx, dy,
			dt_sec, gp_cfg.cursor_speed_px, vw, vh, desired_vk, &desired_joy_mask, &wheel_dir, &moved_cursor);
	}

	bool final_ctrl = ctrl_skip_latched || want_ctrl;
	bool ctrl_skip_changed = (final_ctrl != ctrl_skip_applied);
	if (ctrl_skip_changed)
		ctrl_skip_applied = final_ctrl;
	bool snap_cursor_visible = cursor_visible;
	float snap_cursor_x = cursor_x;
	float snap_cursor_y = cursor_y;
#ifdef ALICEHUB_IOS
	unsigned ios_commands = pending_commands;
	pending_commands = 0;
#endif
	pthread_mutex_unlock(&bridge_lock);

	escalayer_modifier_tick();

	// Emit cursor motion before button events
	if (moved_cursor && snap_cursor_x >= 0.0f && snap_cursor_y >= 0.0f) {
		event_inject_mouse_motion((int)(snap_cursor_x + 0.5f), (int)(snap_cursor_y + 0.5f));
	}
#ifdef __ANDROID__
	send_cursor_ui_state(force_cursor_ui, snap_cursor_visible, snap_cursor_x, snap_cursor_y, final_ctrl);
	if (pending_emu_cmds) {
		for (int cmd = EMU_TOGGLE_VPAD; cmd <= EMU_TOGGLE_ABXY_SWAP; cmd++) {
			if (pending_emu_cmds & (1u << cmd))
				SDL_AndroidSendMessage(COMMAND_GAMEPAD_UI_EVENT, GAMEPAD_UI_EMU_CMD | ((cmd & 0xFF) << 8));
		}
	}
#else
	(void)force_cursor_ui;
	(void)pending_emu_cmds;
#endif

	// Emit mouse buttons cleanly on edges
	for (int btn = 1; btn <= 3; btn++) {
		int bit = 1 << btn;
		bool now_down = (desired_mouse_mask & bit) != 0;
		bool prev = (bridge_mouse_mask & bit) != 0;
		if (now_down != prev) {
			event_inject_mouse_button(btn, now_down, snap_cursor_visible ? (int)(snap_cursor_x + 0.5f) : -1,
				snap_cursor_visible ? (int)(snap_cursor_y + 0.5f) : -1);
			if (now_down) bridge_mouse_mask |= bit;
			else bridge_mouse_mask &= ~bit;
		}
	}

	// Emit wheel steps
	if (wheel_dir != 0)
		event_inject_mouse_wheel(wheel_dir);

	// Ctrl in a combo is a keyboard modifier, not a skip toggle.
	bool ctrl_down = final_ctrl || desired_vk[KEY_CTRL];
	if (ctrl_down != bridge_ctrl_down) {
		bridge_ctrl_down = ctrl_down;
		event_inject_rawkey(KEY_CTRL, ctrl_down);
	}
	if (ctrl_skip_changed) {
		msgskip_activate(final_ctrl);
	}

	// Emit virtual/pad keyboard keys
	for (int k = 1; k < 256; k++) {
		if (k == KEY_CTRL || k == KEY_MOUSE_LEFT || k == KEY_MOUSE_RIGHT || k == KEY_MOUSE_MIDDLE)
			continue;
		if (desired_vk[k] != bridge_vk_down[k]) {
			bridge_vk_down[k] = desired_vk[k];
			event_inject_rawkey(k, desired_vk[k]);
		}
	}

	// Emit joyinfo mask changes
	int diff_joy = desired_joy_mask ^ bridge_joy_mask;
	if (diff_joy) {
		for (int bit = 0; bit < 8; bit++) {
			int mask = 1 << bit;
			if (diff_joy & mask)
				event_inject_joy_mask(mask, (desired_joy_mask & mask) != 0);
		}
		bridge_joy_mask = desired_joy_mask;
	}
#ifdef ALICEHUB_IOS
	send_cursor_ui_state(force_cursor_ui, snap_cursor_visible, snap_cursor_x, snap_cursor_y, final_ctrl);
	for (int cmd = EMU_TOGGLE_VPAD; cmd <= EMU_TOGGLE_ABXY_SWAP; cmd++) {
		if (ios_commands & (1u << cmd))
			alicehub_ios_gamepad_command(cmd);
	}
#endif
}

// ---------------------------------------------------------------------------
// GamepadBridge JNI methods
// ---------------------------------------------------------------------------

void xsystem35_set_gamepad_config_json(const char *json) {
	if (!json)
		return;

	cJSON *root = cJSON_Parse(json);
	if (!root || !cJSON_IsObject(root)) {
		cJSON_Delete(root);
		return;
	}

	pthread_mutex_lock(&bridge_lock);
	init_cfg_defaults_locked();
	struct gamepad_config prev_cfg = gp_cfg;

	cJSON *phys = cJSON_GetObjectItemCaseSensitive(root, "physical");
	if (cJSON_IsObject(phys)) {
		cJSON *en = cJSON_GetObjectItemCaseSensitive(phys, "enabled");
		if (cJSON_IsBool(en)) gp_cfg.phys_enabled = cJSON_IsTrue(en);
		cJSON *swap = cJSON_GetObjectItemCaseSensitive(phys, "swapAbXy");
		if (cJSON_IsBool(swap)) gp_cfg.swap_ab_xy = cJSON_IsTrue(swap);
		cJSON *ls = cJSON_GetObjectItemCaseSensitive(phys, "leftStickMode");
		if (cJSON_IsNumber(ls)) gp_cfg.phys_left_stick_mode = ls->valueint;
		cJSON *rs = cJSON_GetObjectItemCaseSensitive(phys, "rightStickMode");
		if (cJSON_IsNumber(rs)) gp_cfg.phys_right_stick_mode = rs->valueint;
		cJSON *dp = cJSON_GetObjectItemCaseSensitive(phys, "dpadMode");
		if (cJSON_IsNumber(dp)) gp_cfg.phys_dpad_mode = dp->valueint;
		cJSON *dz = cJSON_GetObjectItemCaseSensitive(phys, "deadzonePct");
		if (cJSON_IsNumber(dz)) {
			int p = dz->valueint;
			if (p < 5) p = 5;
			if (p > 45) p = 45;
			gp_cfg.deadzone = (float)p / 100.0f;
		}
		cJSON *sp = cJSON_GetObjectItemCaseSensitive(phys, "cursorSpeedPct");
		if (cJSON_IsNumber(sp)) {
			int p = sp->valueint;
			if (p < 20) p = 20;
			if (p > 300) p = 300;
			gp_cfg.cursor_speed_px = 520.0f * ((float)p / 100.0f);
		}
		cJSON *bindings = cJSON_GetObjectItemCaseSensitive(phys, "bindings");
		if (cJSON_IsObject(bindings)) {
			for (int s = 0; s < NR_PAD_SLOTS; s++) {
				char key[8];
				snprintf(key, sizeof(key), "%d", s);
				cJSON *item = cJSON_GetObjectItemCaseSensitive(bindings, key);
				if (item)
					parse_binding_json(item, &gp_cfg.phys_bindings[s]);
			}
		}
	}

	cJSON *vpad = cJSON_GetObjectItemCaseSensitive(root, "virtual");
	if (cJSON_IsObject(vpad)) {
		cJSON *vls = cJSON_GetObjectItemCaseSensitive(vpad, "leftStickMode");
		if (cJSON_IsNumber(vls)) gp_cfg.vpad_left_stick_mode = vls->valueint;
		cJSON *vrs = cJSON_GetObjectItemCaseSensitive(vpad, "rightStickMode");
		if (cJSON_IsNumber(vrs)) gp_cfg.vpad_right_stick_mode = vrs->valueint;
	}

	bool phys_mapping_changed = prev_cfg.phys_enabled != gp_cfg.phys_enabled
		|| prev_cfg.swap_ab_xy != gp_cfg.swap_ab_xy
		|| prev_cfg.phys_dpad_mode != gp_cfg.phys_dpad_mode
		|| memcmp(prev_cfg.phys_bindings, gp_cfg.phys_bindings, sizeof(gp_cfg.phys_bindings)) != 0;
	bool vpad_mapping_changed = prev_cfg.vpad_left_stick_mode != gp_cfg.vpad_left_stick_mode
		|| prev_cfg.vpad_right_stick_mode != gp_cfg.vpad_right_stick_mode;

	if (phys_mapping_changed) {
		android_pad.pending_presses = 0;
		memset(android_pad.latched, 0, sizeof(android_pad.latched));
	}
	if (vpad_mapping_changed) {
		for (int i = 0; i < MAX_VPAD_SLOTS; i++)
			vpad_slots[i].latched = false;
	}

	pthread_mutex_unlock(&bridge_lock);
	cJSON_Delete(root);
	gfx_android_wake_idle();
}

void xsystem35_set_virtual_stick(int stickId, float x, float y) {
	if (stickId < 0 || stickId > 1)
		return;
	if (x < -1.0f) x = -1.0f;
	if (x > 1.0f) x = 1.0f;
	if (y < -1.0f) y = -1.0f;
	if (y > 1.0f) y = 1.0f;
	pthread_mutex_lock(&bridge_lock);
	vpad_stick_x[stickId] = x;
	vpad_stick_y[stickId] = y;
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

void xsystem35_set_virtual_dpad(int stickMode, bool left, bool right, bool up, bool down) {
	pthread_mutex_lock(&bridge_lock);
	vpad_dpad_mode = stickMode;
	vpad_dpad_dir[0] = left;
	vpad_dpad_dir[1] = right;
	vpad_dpad_dir[2] = up;
	vpad_dpad_dir[3] = down;
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

void xsystem35_set_virtual_button(int slotId, int actionType, int code, int code2,
	bool toggleMode, bool pressed) {
	if (slotId < 0 || slotId >= MAX_VPAD_SLOTS)
		return;
	pthread_mutex_lock(&bridge_lock);
	vpad_slot_t *s = &vpad_slots[slotId];
	action_spec_t act = {
		.type = (uint8_t)actionType,
		.code = (int16_t)code,
		.code2 = (int16_t)code2,
		.toggle_mode = toggleMode,
	};
	if (pressed && !s->phys_down) {
		s->pending_press_edge = true;
		s->pending_action = act;
	}
	s->action = act;
	if (!toggleMode)
		s->latched = false;
	s->phys_down = pressed;
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

void xsystem35_clear_virtual_inputs(void) {
	pthread_mutex_lock(&bridge_lock);
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
	ctrl_skip_latched = false;
#endif
	for (int i = 0; i < MAX_VPAD_SLOTS; i++) {
		vpad_slots[i].phys_down = false;
		vpad_slots[i].pending_press_edge = false;
		vpad_slots[i].latched = false;
#if defined(ALICEHUB_IOS) || defined(ALICEHUB_OHOS)
		vpad_slots[i].prev_phys_down = false;
#endif
	}
	vpad_stick_x[0] = vpad_stick_y[0] = 0.0f;
	vpad_stick_x[1] = vpad_stick_y[1] = 0.0f;
	memset(vpad_dpad_dir, 0, sizeof(vpad_dpad_dir));
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

void alicehub_bridge_set_ctrl_skip(bool enabled) {
	pthread_mutex_lock(&bridge_lock);
	pending_ctrl_set = true;
	pending_ctrl_val = enabled;
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

bool alicehub_bridge_get_ctrl_skip(void) {
	pthread_mutex_lock(&bridge_lock);
	bool val = pending_ctrl_set ? pending_ctrl_val : (ctrl_skip_latched || ctrl_skip_applied);
	pthread_mutex_unlock(&bridge_lock);
	return val;
}

void alicehub_bridge_reset(void) {
	xsystem35_clear_virtual_inputs();
	pthread_mutex_lock(&bridge_lock);
	memset(&android_pad, 0, sizeof(android_pad));
	gp_cfg.initialized = false;
	cursor_x = -1.0f;
	cursor_y = -1.0f;
	cursor_visible = false;
	pending_cursor_reset = false;
	pending_cursor_vis = false;
	last_pump_tick = 0;
	last_wheel_tick = 0;
	prev_stick_wheel_dir = 0;
	ctrl_skip_latched = false;
	ctrl_skip_applied = false;
	bridge_ctrl_down = false;
	pending_ctrl_set = false;
	pending_ctrl_val = false;
	memset(bridge_vk_down, 0, sizeof(bridge_vk_down));
	bridge_mouse_mask = 0;
	bridge_joy_mask = 0;
#ifdef __ANDROID__
	s_android_last_cursor_param = -1;
#elif defined(ALICEHUB_IOS)
	pending_commands = 0;
	s_ios_cursor_valid = false;
	s_ios_cursor_last_ix = -1;
	s_ios_cursor_last_iy = -1;
	s_ios_cursor_last_flags = 0;
#endif
	pthread_mutex_unlock(&bridge_lock);
}

#ifdef __ANDROID__
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeSetGamepadConfigJson(
	JNIEnv *env, jclass clazz, jstring jjson) {
	(void)clazz;
	if (!jjson)
		return;
	const char *json = (*env)->GetStringUTFChars(env, jjson, NULL);
	if (!json) {
		if ((*env)->ExceptionCheck(env))
			(*env)->ExceptionClear(env);
		return;
	}
	xsystem35_set_gamepad_config_json(json);
	(*env)->ReleaseStringUTFChars(env, jjson, json);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeSetVirtualStick(
	JNIEnv *env, jclass clazz, jint stickId, jfloat x, jfloat y) {
	(void)env; (void)clazz;
	xsystem35_set_virtual_stick(stickId, x, y);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeSetVirtualDPad(
	JNIEnv *env, jclass clazz, jint stickMode, jboolean left, jboolean right, jboolean up, jboolean down) {
	(void)env; (void)clazz;
	xsystem35_set_virtual_dpad(stickMode, left != JNI_FALSE, right != JNI_FALSE,
		up != JNI_FALSE, down != JNI_FALSE);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeSetVirtualButton(
	JNIEnv *env, jclass clazz, jint slotId, jint actionType, jint code, jint code2,
	jboolean toggleMode, jboolean pressed) {
	(void)env; (void)clazz;
	xsystem35_set_virtual_button(slotId, actionType, code, code2, toggleMode != JNI_FALSE, pressed != JNI_FALSE);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeClearVirtualInputs(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	xsystem35_clear_virtual_inputs();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeSetAndroidControllerKey(
	JNIEnv *env, jclass clazz, jint deviceId, jint keycode, jboolean pressed) {
	(void)env; (void)clazz;
	if (keycode < 0 && !pressed) {
		pthread_mutex_lock(&bridge_lock);
		if (android_pad.active && (deviceId < 0 || android_pad.device_id == deviceId))
			memset(&android_pad, 0, sizeof(android_pad));
		pthread_mutex_unlock(&bridge_lock);
		gfx_android_wake_idle();
		return;
	}
	int slot = android_keycode_to_pad_slot(keycode);
	if (slot < 0)
		return;
	pthread_mutex_lock(&bridge_lock);
	android_pad.active = true;
	android_pad.device_id = deviceId;
	// Keep a tap that starts and ends between two engine polls.
	if (pressed && !android_pad.btn_down[slot])
		android_pad.pending_presses |= 1u << slot;
	android_pad.btn_down[slot] = (pressed != JNI_FALSE);
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeSetAndroidControllerMotion(
	JNIEnv *env, jclass clazz, jint deviceId,
	jfloat lx, jfloat ly, jfloat rx, jfloat ry, jfloat lt, jfloat rt, jfloat hatX, jfloat hatY) {
	(void)env; (void)clazz;
	pthread_mutex_lock(&bridge_lock);
	android_pad.active = true;
	android_pad.device_id = deviceId;
	android_pad.axes[0] = lx;
	android_pad.axes[1] = ly;
	android_pad.axes[2] = rx;
	android_pad.axes[3] = ry;
	android_pad.axes[4] = lt;
	android_pad.axes[5] = rt;
	android_pad.hat_x = hatX;
	android_pad.hat_y = hatY;
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeGetControllerStatusJson(
	JNIEnv *env, jclass clazz) {
	(void)clazz;
	cJSON *root = cJSON_CreateObject();
	cJSON *arr = cJSON_CreateArray();
	pthread_mutex_lock(&bridge_lock);
	uint32_t bmask = 0;
	for (int s = 0; s < NR_PAD_SLOTS; s++) {
		if (android_pad.btn_down[s])
			bmask |= (1u << s);
	}
	float ax[6];
	memcpy(ax, android_pad.axes, sizeof(ax));
	bool has_pad = android_pad.active;
	pthread_mutex_unlock(&bridge_lock);

	cJSON_AddNumberToObject(root, "count", has_pad ? 1 : 0);
	cJSON_AddItemToArray(arr, cJSON_CreateString(has_pad ? "Android Controller" : "None"));
	cJSON_AddItemToObject(root, "controllers", has_pad ? arr : cJSON_CreateArray());
	if (!has_pad) cJSON_Delete(arr);
	cJSON_AddNumberToObject(root, "buttonsMask", (double)bmask);
	cJSON_AddNumberToObject(root, "lx", ax[0]);
	cJSON_AddNumberToObject(root, "ly", ax[1]);
	cJSON_AddNumberToObject(root, "rx", ax[2]);
	cJSON_AddNumberToObject(root, "ry", ax[3]);
	cJSON_AddNumberToObject(root, "lt", ax[4]);
	cJSON_AddNumberToObject(root, "rt", ax[5]);
	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	jstring ret = (*env)->NewStringUTF(env, out ? out : "{}");
	free(out);
	return ret;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GamepadBridge_nativeResetGamepadCursor(
	JNIEnv *env, jclass clazz, jboolean visible) {
	(void)env; (void)clazz;
	pthread_mutex_lock(&bridge_lock);
	pending_cursor_reset = true;
	pending_cursor_vis = (visible != JNI_FALSE);
	pthread_mutex_unlock(&bridge_lock);
	gfx_android_wake_idle();
}

// ---------------------------------------------------------------------------
// GameModifierBridge JNI methods
// ---------------------------------------------------------------------------

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReadLocalSaveSummary(
	JNIEnv *env, jclass clazz, jstring jpath) {
	(void)clazz; (void)jpath;
	return (*env)->NewStringUTF(env, "");
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeWriteLocalSaveMod(
	JNIEnv *env, jclass clazz, jstring jpath, jstring jmodSpec) {
	(void)env; (void)clazz; (void)jpath; (void)jmodSpec;
	return JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReadGlobalSaveSummary(
	JNIEnv *env, jclass clazz, jstring jglobalPath, jstring jcollectionPath) {
	(void)clazz; (void)jglobalPath; (void)jcollectionPath;
	return (*env)->NewStringUTF(env, "");
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeWriteGlobalSaveMod(
	JNIEnv *env, jclass clazz, jstring jglobalPath, jstring jcollectionPath, jstring jmodSpec) {
	(void)env; (void)clazz; (void)jglobalPath; (void)jcollectionPath; (void)jmodSpec;
	return JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetLiveStateJson(
	JNIEnv *env, jclass clazz) {
	(void)clazz;
	char *out = xsystem35_modifier_live_state();
	jstring ret = (*env)->NewStringUTF(env, out ? out : "{}");
	free(out);
	return ret;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz;
	xsystem35_modifier_set_locks(mask);
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetLiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return xsystem35_modifier_get_locks();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetDohnaLiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetDohnaLiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetEvenicleLiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetEvenicleLiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetSrLiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetSrLiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR01LiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR01LiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR02LiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR02LiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR03LiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR03LiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR08LiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR08LiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR09LiveLocks(
	JNIEnv *env, jclass clazz, jint mask) {
	(void)env; (void)clazz; (void)mask;
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR09LiveLocks(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 0;
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetUiScaleGameKey(
	JNIEnv *env, jclass clazz, jstring jgameKey) {
	(void)env; (void)clazz; (void)jgameKey;
}
JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetCurrentGame(
	JNIEnv *env, jclass clazz) {
	(void)clazz;
	const char *gid = xsystem35_modifier_current_game();
	return (*env)->NewStringUTF(env, gid ? gid : "");
}
JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetGameLiveLocks(
	JNIEnv *env, jclass clazz, jstring jgameId, jint mask) {
	(void)env; (void)clazz; (void)jgameId;
	xsystem35_modifier_set_locks((int)mask);
}
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetGameLiveLocks(
	JNIEnv *env, jclass clazz, jstring jgameId) {
	(void)env; (void)clazz; (void)jgameId;
	return (jint)xsystem35_modifier_get_locks();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeApplyLiveAction(
	JNIEnv *env, jclass clazz, jstring jactionSpec) {
	(void)clazz;
	if (!jactionSpec)
		return;
	const char *s = (*env)->GetStringUTFChars(env, jactionSpec, NULL);
	if (!s) {
		if ((*env)->ExceptionCheck(env))
			(*env)->ExceptionClear(env);
		return;
	}
	xsystem35_modifier_apply_action(s);
	(*env)->ReleaseStringUTFChars(env, jactionSpec, s);
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReadStreamerMode(
	JNIEnv *env, jclass clazz, jstring jconfigPath) {
	(void)env; (void)clazz; (void)jconfigPath;
	return -1;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeWriteStreamerMode(
	JNIEnv *env, jclass clazz, jstring jconfigPath, jboolean enabled) {
	(void)env; (void)clazz; (void)jconfigPath; (void)enabled;
	return JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetConfigPath(
	JNIEnv *env, jclass clazz, jstring jpath) {
	(void)env; (void)clazz; (void)jpath;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetCtrlSkip(
	JNIEnv *env, jclass clazz, jboolean enabled) {
	(void)env; (void)clazz;
	alicehub_bridge_set_ctrl_skip(enabled != JNI_FALSE);
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetCtrlSkip(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return alicehub_bridge_get_ctrl_skip() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeRestartGame(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	pthread_mutex_lock(&bridge_lock);
	pending_ctrl_set = true;
	pending_ctrl_val = false;
	ctrl_skip_latched = false;
	pthread_mutex_unlock(&bridge_lock);
	xsystem35_modifier_apply_action("sys35_restart_game");
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuitGame(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	pthread_mutex_lock(&bridge_lock);
	pending_ctrl_set = true;
	pending_ctrl_val = false;
	ctrl_skip_latched = false;
	pthread_mutex_unlock(&bridge_lock);
	xsystem35_modifier_apply_action("sys35_quit_game");
	gfx_android_wake_idle();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetUiScale(
	JNIEnv *env, jclass clazz, jint fontPct, jint scrollbarPct) {
	(void)env; (void)clazz; (void)scrollbarPct;
	xsystem35_set_font_scale((int)fontPct);
	gfx_android_wake_idle();
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetFontScale(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return (jint)xsystem35_get_font_scale();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLetterSpacing(
	JNIEnv *env, jclass clazz, jint pct) {
	(void)env; (void)clazz;
	font_set_user_letter_spacing((int)pct);
	gfx_android_wake_idle();
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetLetterSpacing(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return (jint)font_get_user_letter_spacing();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetOverflowGuard(
	JNIEnv *env, jclass clazz, jboolean enabled) {
	(void)env; (void)clazz;
	font_set_overflow_guard_enabled(enabled ? true : false);
	gfx_android_wake_idle();
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetOverflowGuard(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return font_overflow_guard_enabled() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLineSpacing(
	JNIEnv *env, jclass clazz, jint pct) {
	(void)env; (void)clazz;
	font_set_user_line_spacing((int)pct);
	gfx_android_wake_idle();
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetLineSpacing(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return (jint)font_get_user_line_spacing();
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetScrollbarScale(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return 100;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	xsystem35_reload_upscaler();
	gfx_android_wake_idle();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetGameSpeed(
	JNIEnv *env, jclass clazz, jint speedPct) {
	(void)env; (void)clazz;
	sys_set_game_speed_percent((int)speedPct);
	gfx_android_wake_idle();
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetGameSpeed(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return (jint)sys_get_game_speed_percent();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetAudioMixer(
	JNIEnv *env, jclass clazz, jint masterPct, jint bgmPct, jint sePct, jint voicePct, jint muteMask) {
	(void)env; (void)clazz;
	volume_set_user_overrides((int)masterPct, (int)bgmPct, (int)sePct, (int)voicePct, (unsigned)muteMask);
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetAudioMixerJson(
	JNIEnv *env, jclass clazz) {
	(void)clazz;
	struct volume_user_state st;
	volume_get_user_overrides(&st);
	char buf[256];
	snprintf(buf, sizeof(buf),
		"{\"supported\":true,\"initialized\":%s,\"hasVoice\":%s,\"master\":%d,\"bgm\":%d,\"se\":%d,\"voice\":%d,\"muteMask\":%u}",
		st.initialized ? "true" : "false",
		st.has_voice ? "true" : "false",
		st.master_pct, st.bgm_pct, st.se_pct, st.voice_pct, st.mute_mask);
	return (*env)->NewStringUTF(env, buf);
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickSave(
	JNIEnv *env, jclass clazz, jint slot) {
	(void)clazz; (void)slot;
	return (*env)->NewStringUTF(env, "{\"ok\":false,\"error\":\"unsupported\"}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickLoad(
	JNIEnv *env, jclass clazz, jint slot) {
	(void)clazz; (void)slot;
	return (*env)->NewStringUTF(env, "{\"ok\":false,\"error\":\"unsupported\"}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickSaveListJson(
	JNIEnv *env, jclass clazz) {
	(void)clazz;
	return (*env)->NewStringUTF(env, "{\"supported\":false,\"maxSlots\":0,\"slots\":[]}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickSaveDelete(
	JNIEnv *env, jclass clazz, jint slot) {
	(void)clazz; (void)slot;
	return (*env)->NewStringUTF(env, "{\"ok\":false,\"error\":\"unsupported\"}");
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeExportPcSaveFile(
	JNIEnv *env, jclass clazz, jstring jsrcPath, jstring jdstPath) {
	(void)clazz;
	if (!jsrcPath || !jdstPath)
		return JNI_FALSE;
	const char *src = (*env)->GetStringUTFChars(env, jsrcPath, NULL);
	if (!src) {
		if ((*env)->ExceptionCheck(env))
			(*env)->ExceptionClear(env);
		return JNI_FALSE;
	}
	const char *dst = (*env)->GetStringUTFChars(env, jdstPath, NULL);
	if (!dst) {
		if ((*env)->ExceptionCheck(env))
			(*env)->ExceptionClear(env);
		(*env)->ReleaseStringUTFChars(env, jsrcPath, src);
		return JNI_FALSE;
	}

	bool ok = false;
	FILE *in = fopen(src, "rb");
	FILE *out = in ? fopen(dst, "wb") : NULL;
	if (in && out) {
		uint8_t buf[16384];
		size_t n;
		ok = true;
		while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
			if (fwrite(buf, 1, n, out) != n) {
				ok = false;
				break;
			}
		}
		if (ferror(in))
			ok = false;
	}
	if (out && fclose(out) != 0)
		ok = false;
	if (in) fclose(in);

	(*env)->ReleaseStringUTFChars(env, jsrcPath, src);
	(*env)->ReleaseStringUTFChars(env, jdstPath, dst);
	return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeExportPcSaveFileWithAin(
	JNIEnv *env, jclass clazz, jstring jsrcPath, jstring jdstPath, jstring jainPath) {
	(void)jainPath;
	return Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeExportPcSaveFile(
		env, clazz, jsrcPath, jdstPath);
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSaveFileHasXSystem4OnlyState(
	JNIEnv *env, jclass clazz, jstring jsrcPath) {
	(void)env; (void)clazz; (void)jsrcPath;
	return JNI_FALSE;
}

// Font status for the Android font settings. Matches xsystem4/src/text.c.
// 0 = no custom font requested, 1 = loading, 2 = loaded, 3 = failed (fallback).
JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_FontStatusBridge_nativeGetFontStatus(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return (jint)font_user_font_status();
}

JNIEXPORT jlong JNICALL
Java_io_github_kichikuou_xsystem4_DeveloperDebugHud_nativeGetRenderedFrameCount(
	JNIEnv *env, jclass clazz) {
	(void)env; (void)clazz;
	return (jlong)gfx_android_get_rendered_frame_count();
}

static int s35_inject_enabled = 0;
static int s35_prefetch_enabled = 0;
static JavaVM *s35_inject_jvm = NULL;
static jclass s35_inject_bridge_cls = NULL;
static jmethodID s35_inject_mid = NULL;
static jmethodID s35_begin_mid = NULL;
static jmethodID s35_poll_mid = NULL;
static jmethodID s35_prefetch_mid = NULL;
static pthread_mutex_t s35_inject_jni_lock = PTHREAD_MUTEX_INITIALIZER;

bool texthook_android_is_inject_enabled(void) {
	return __atomic_load_n(&s35_inject_enabled, __ATOMIC_RELAXED) != 0;
}

bool texthook_android_is_prefetch_enabled(void) {
	return __atomic_load_n(&s35_prefetch_enabled, __ATOMIC_RELAXED) != 0;
}

static char *s35_copy_jbytearray(JNIEnv *env, jbyteArray arr) {
	if (!arr)
		return NULL;
	jsize len = (*env)->GetArrayLength(env, arr);
	if (len <= 0)
		return NULL;
	char *buf = (char *)malloc((size_t)len + 1);
	if (!buf)
		return NULL;
	(*env)->GetByteArrayRegion(env, arr, 0, len, (jbyte *)buf);
	buf[len] = '\0';
	return buf;
}

char *texthook_android_begin_inject(const char *utf8, bool cache_only, bool *out_pending) {
	if (out_pending)
		*out_pending = false;
	if (!utf8 || !*utf8 || !texthook_android_is_inject_enabled())
		return NULL;
	size_t utf_len = strlen(utf8);
	if (utf_len == 0)
		return NULL;

	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID begin_mid = NULL;
	jmethodID poll_mid = NULL;
	jmethodID sync_mid = NULL;
	pthread_mutex_lock(&s35_inject_jni_lock);
	jvm = s35_inject_jvm;
	cls = s35_inject_bridge_cls;
	begin_mid = s35_begin_mid;
	poll_mid = s35_poll_mid;
	sync_mid = s35_inject_mid;
	pthread_mutex_unlock(&s35_inject_jni_lock);
	if (!jvm || !cls || (!begin_mid && !sync_mid))
		return NULL;

	JNIEnv *env = NULL;
	bool attached = false;
	jint rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
	if (rc == JNI_EDETACHED) {
		if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK || !env)
			return NULL;
		attached = true;
	} else if (rc != JNI_OK || !env) {
		return NULL;
	}

	char *result = NULL;
	jbyteArray in_arr = (*env)->NewByteArray(env, (jsize)utf_len);
	if (in_arr) {
		(*env)->SetByteArrayRegion(env, in_arr, 0, (jsize)utf_len, (const jbyte *)utf8);
		if (begin_mid && poll_mid) {
			jbyteArray out_arr = (jbyteArray)(*env)->CallStaticObjectMethod(
				env, cls, begin_mid, in_arr, cache_only ? JNI_TRUE : JNI_FALSE);
			if ((*env)->ExceptionCheck(env)) {
				(*env)->ExceptionClear(env);
			} else if (out_arr) {
				if ((*env)->GetArrayLength(env, out_arr) > 0) {
					result = s35_copy_jbytearray(env, out_arr);
				} else if (out_pending && !cache_only) {
					*out_pending = true;
				}
			}
			if (out_arr)
				(*env)->DeleteLocalRef(env, out_arr);
		} else if (sync_mid) {
			jbyteArray out_arr = (jbyteArray)(*env)->CallStaticObjectMethod(
				env, cls, sync_mid, in_arr, cache_only ? JNI_TRUE : JNI_FALSE);
			if ((*env)->ExceptionCheck(env)) {
				(*env)->ExceptionClear(env);
			} else if (out_arr) {
				result = s35_copy_jbytearray(env, out_arr);
			}
			if (out_arr)
				(*env)->DeleteLocalRef(env, out_arr);
		}
		(*env)->DeleteLocalRef(env, in_arr);
	}

	if (attached)
		(*jvm)->DetachCurrentThread(jvm);
	return result;
}

char *texthook_android_poll_inject(const char *utf8, bool *out_still_running) {
	if (out_still_running)
		*out_still_running = false;
	if (!utf8 || !*utf8 || !texthook_android_is_inject_enabled())
		return NULL;
	size_t utf_len = strlen(utf8);
	if (utf_len == 0)
		return NULL;

	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID poll_mid = NULL;
	pthread_mutex_lock(&s35_inject_jni_lock);
	jvm = s35_inject_jvm;
	cls = s35_inject_bridge_cls;
	poll_mid = s35_poll_mid;
	pthread_mutex_unlock(&s35_inject_jni_lock);
	if (!jvm || !cls || !poll_mid)
		return NULL;

	JNIEnv *env = NULL;
	bool attached = false;
	jint rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
	if (rc == JNI_EDETACHED) {
		if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK || !env)
			return NULL;
		attached = true;
	} else if (rc != JNI_OK || !env) {
		return NULL;
	}

	char *result = NULL;
	jbyteArray in_arr = (*env)->NewByteArray(env, (jsize)utf_len);
	if (in_arr) {
		(*env)->SetByteArrayRegion(env, in_arr, 0, (jsize)utf_len, (const jbyte *)utf8);
		jbyteArray poll_arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, cls, poll_mid, in_arr);
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
		} else if (poll_arr) {
			if ((*env)->GetArrayLength(env, poll_arr) > 0) {
				result = s35_copy_jbytearray(env, poll_arr);
			} else if (out_still_running) {
				*out_still_running = true;
			}
		}
		if (poll_arr)
			(*env)->DeleteLocalRef(env, poll_arr);
		(*env)->DeleteLocalRef(env, in_arr);
	}

	if (attached)
		(*jvm)->DetachCurrentThread(jvm);
	return result;
}

char *texthook_android_translate_for_inject(const char *utf8, bool cache_only) {
	bool pending = false;
	char *result = texthook_android_begin_inject(utf8, cache_only, &pending);
	if (result || !pending || cache_only)
		return result;

	Uint32 start_ticks = SDL_GetTicks();
	bool waited_significantly = false;
	while (texthook_android_is_inject_enabled() &&
	       !sys_is_quit_requested() &&
	       (Uint32)(SDL_GetTicks() - start_ticks) < 65000U) {
		SDL_PumpEvents();
		if (nact && nact->callback)
			nact->callback();
		gfx_android_wait_translating(16);
		if ((Uint32)(SDL_GetTicks() - start_ticks) >= 20U)
			waited_significantly = true;
		bool still_running = false;
		result = texthook_android_poll_inject(utf8, &still_running);
		if (result || !still_running)
			break;
	}
	if (waited_significantly) {
		event_drain_stale_input_after_wait();
	}
	return result;
}

void texthook_android_prefetch_batch(const char *payload_utf8, size_t len, bool blocking) {
	if (!payload_utf8 || len == 0 || !texthook_android_is_inject_enabled())
		return;

	JavaVM *jvm = NULL;
	jclass cls = NULL;
	jmethodID mid = NULL;
	pthread_mutex_lock(&s35_inject_jni_lock);
	jvm = s35_inject_jvm;
	cls = s35_inject_bridge_cls;
	mid = s35_prefetch_mid;
	pthread_mutex_unlock(&s35_inject_jni_lock);
	if (!jvm || !cls || !mid)
		return;

	JNIEnv *env = NULL;
	bool attached = false;
	jint rc = (*jvm)->GetEnv(jvm, (void **)&env, JNI_VERSION_1_6);
	if (rc == JNI_EDETACHED) {
		if ((*jvm)->AttachCurrentThread(jvm, &env, NULL) != JNI_OK || !env)
			return;
		attached = true;
	} else if (rc != JNI_OK || !env) {
		return;
	}

	jbyteArray in_arr = (*env)->NewByteArray(env, (jsize)len);
	if (in_arr) {
		(*env)->SetByteArrayRegion(env, in_arr, 0, (jsize)len, (const jbyte *)payload_utf8);
		(*env)->CallStaticVoidMethod(env, cls, mid, in_arr, blocking ? JNI_TRUE : JNI_FALSE);
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
		}
		(*env)->DeleteLocalRef(env, in_arr);
	}

	if (attached)
		(*jvm)->DetachCurrentThread(jvm);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetTextCaptureEnabled(
	JNIEnv *env, jclass clazz, jboolean enabled) {
	(void)env; (void)clazz;
	texthook_android_set_capture_enabled(enabled == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetInjectEnabled(
	JNIEnv *env, jclass clazz, jboolean enabled, jboolean prefetch_enabled) {
	pthread_mutex_lock(&s35_inject_jni_lock);
	if (!s35_inject_jvm) {
		(*env)->GetJavaVM(env, &s35_inject_jvm);
	}
	if (!s35_inject_bridge_cls && clazz) {
		s35_inject_bridge_cls = (jclass)(*env)->NewGlobalRef(env, clazz);
	}
	if (!s35_inject_mid && s35_inject_bridge_cls) {
		s35_inject_mid = (*env)->GetStaticMethodID(env, s35_inject_bridge_cls, "translateForInject", "([BZ)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			s35_inject_mid = NULL;
		}
	}
	if (!s35_begin_mid && s35_inject_bridge_cls) {
		s35_begin_mid = (*env)->GetStaticMethodID(env, s35_inject_bridge_cls, "beginTranslateForInject", "([BZ)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			s35_begin_mid = NULL;
		}
	}
	if (!s35_poll_mid && s35_inject_bridge_cls) {
		s35_poll_mid = (*env)->GetStaticMethodID(env, s35_inject_bridge_cls, "pollTranslateForInject", "([B)[B");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			s35_poll_mid = NULL;
		}
	}
	if (!s35_prefetch_mid && s35_inject_bridge_cls) {
		s35_prefetch_mid = (*env)->GetStaticMethodID(env, s35_inject_bridge_cls, "prefetchBatchForInject", "([BZ)V");
		if ((*env)->ExceptionCheck(env)) {
			(*env)->ExceptionClear(env);
			s35_prefetch_mid = NULL;
		}
	}
	pthread_mutex_unlock(&s35_inject_jni_lock);
	__atomic_store_n(&s35_prefetch_enabled, prefetch_enabled == JNI_TRUE, __ATOMIC_RELEASE);
	__atomic_store_n(&s35_inject_enabled, enabled == JNI_TRUE ? 1 : 0, __ATOMIC_RELEASE);
	gfx_android_wake_idle();
}

JNIEXPORT jbyteArray JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativePollCapturedText(
	JNIEnv *env, jclass clazz, jlong afterSeq) {
	(void)clazz;
	size_t len = 0;
	uint8_t *buf = texthook_android_poll_captured((int64_t)afterSeq, &len);
	if (!buf || len == 0) {
		free(buf);
		return NULL;
	}
	jbyteArray arr = (*env)->NewByteArray(env, (jsize)len);
	if (arr) {
		(*env)->SetByteArrayRegion(env, arr, 0, (jsize)len, (const jbyte *)buf);
	}
	free(buf);
	return arr;
}

#endif // __ANDROID__
#endif
