"""Wave 5B regression tests: direct Quick Save/Load shortcuts (F5/F7),
bindable gamepad actions (INPUT_EMU_QUICKSAVE=6 / INPUT_EMU_QUICKLOAD=7),
xsystem35 parity, and iOS/macOS/Android shortcut & screenshot UX wiring.
"""
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
XSYS4 = REPO / "xsystem4"
XSYS35 = REPO / "xsystem35"


def sdl2_flags() -> list[str]:
    if not shutil.which("pkg-config"):
        raise unittest.SkipTest("pkg-config is required")
    if subprocess.run(["pkg-config", "--exists", "sdl2"]).returncode != 0:
        raise unittest.SkipTest("SDL2 development files are required")
    return subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "sdl2"], text=True
    ).split()


DESKTOP_HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "gfx/private.h"
#include "input.h"
#include "quicksave.h"

struct sdl_private sdl;
bool dbg_dap = false;
bool dbg_start_in_debugger = false;

void PE_FlushCGCache(void) {}
void parts_flat_evict_idle_all(void) {}
void sprite_cg_cache_clear(void) {}
void gfx_request_gl_reset_check(void) {}
void gfx_service_upscaler_reload(void) {}
void gfx_reset_frame_pacer(void) {}
void gfx_restore_window(void) {}
void gfx_swap(void) {}
void gfx_toggle_fullscreen(void) {}
void gfx_trace_resume(const char *phase) { (void)phase; }
void gfx_update_screen_scale(void) {}
bool gfx_android_consume_lifecycle_event(Uint32 event_type) { (void)event_type; return false; }
void gfx_android_on_background(void) {}
void gfx_android_on_foreground(void) {}
bool gfx_recover_gl_if_needed(void) { return false; }
void gfx_release_context_backup_if_ready(void) {}
void sys_message(const char *fmt, ...) { (void)fmt; }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void mixer_flush_state(bool force) { (void)force; }
void mixer_handle_device_removed(uint32_t dev) { (void)dev; }
void mixer_retry_audio_device(void) {}
void mixer_set_app_backgrounded(bool backgrounded) { (void)backgrounded; }
void mixer_set_window_focus(bool focus) { (void)focus; }
bool movie_has_active_playback(void) { return false; }
uint32_t movie_get_playback_seq(void) { return 0; }
bool movie_skip_active(void) { return false; }
void movie_on_background(bool paused) { (void)paused; }
void savedata_flush_on_background(void) {}
void screenshot_save(void) {}
void screenshot_service_pending(void) {}
void dbg_dap_handle_messages(void) {}
_Noreturn void vm_exit(int code) { exit(code); }
void vm_stack_trace(void) {}

static int qs_enqueue_calls = 0;
static bool qs_last_is_load = false;
static int qs_last_slot = -1;
static bool qs_enqueue_should_succeed = true;
static const char *qs_enqueue_fail_err = "";

static bool qs_async_ready = false;
static bool qs_async_ok = true;
static bool qs_async_is_load = false;
static int qs_async_slot = 1;
static const char *qs_async_err = "";
static int qs_take_calls = 0;

bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size)
{
	qs_enqueue_calls++;
	qs_last_is_load = is_load;
	qs_last_slot = slot;
	if (!qs_enqueue_should_succeed) {
		if (err_buf && err_size > 0)
			snprintf(err_buf, err_size, "%s", qs_enqueue_fail_err);
		return false;
	}
	return true;
}

bool quicksave_take_async_result(bool *ok_out, bool *is_load_out, int *slot_out, char *err_buf, size_t err_size)
{
	qs_take_calls++;
	if (!qs_async_ready)
		return false;
	qs_async_ready = false;
	if (ok_out) *ok_out = qs_async_ok;
	if (is_load_out) *is_load_out = qs_async_is_load;
	if (slot_out) *slot_out = qs_async_slot;
	if (err_buf && err_size > 0)
		snprintf(err_buf, err_size, "%s", qs_async_err);
	return true;
}

static int text_key_calls = 0;
static int last_text_key = 0;
static void test_text_commit(const char *s) { (void)s; }
static void test_text_edit(const char *s, int a, int b) { (void)s; (void)a; (void)b; }
static void test_text_key(int k) { text_key_calls++; last_text_key = k; }
static const struct input_text_handlers test_handlers = {
	.commit = test_text_commit,
	.edit = test_text_edit,
	.key = test_text_key,
};

static void push_key(SDL_Scancode sc, Uint16 mod, Uint8 repeat, bool down)
{
	SDL_Event e;
	memset(&e, 0, sizeof(e));
	e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
	e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
	e.key.repeat = repeat;
	e.key.keysym.scancode = sc;
	e.key.keysym.mod = mod;
	assert(SDL_PushEvent(&e) == 1);
}

int main(void)
{
	assert(INPUT_EMU_QUICKSAVE == 6);
	assert(INPUT_EMU_QUICKLOAD == 7);
	assert(QUICKSAVE_DEFAULT_SLOT == 1);

	assert(SDL_Init(SDL_INIT_VIDEO) == 0);
	sdl.window = SDL_CreateWindow("Rance X - XSystem4", 0, 0, 640, 480, 0);
	assert(sdl.window != NULL);
	sdl.w = 640;
	sdl.h = 480;
	sdl.viewport = (SDL_Rect){ 0, 0, 640, 480 };
	// Simulate SDL2's default desktop startup where SDL_IsTextInputActive() is true before any
	// text control has been opened/closed: F5/F7 must still fire whenever text_handlers == NULL.
	SDL_StartTextInput();
	assert(SDL_IsTextInputActive());

	// 1. Pre-existing async result from runtime_menu is NOT stolen when direct_quicksave_pending is false.
	qs_async_ready = true;
	qs_async_ok = true;
	qs_async_is_load = false;
	qs_async_slot = 3;
	handle_events();
	assert(qs_take_calls == 0);
	assert(qs_async_ready == true);
	qs_async_ready = false;

	// 2. Plain F5 triggers direct quick save on slot 1 and does not leak VK_F5 to game.
	push_key(SDL_SCANCODE_F5, 0, 0, true);
	handle_events();
	assert(qs_enqueue_calls == 1);
	assert(qs_last_is_load == false);
	assert(qs_last_slot == 1);
	assert(!key_is_down(VK_F5));

	// Async completion flashes non-blocking window title.
	qs_async_ready = true;
	qs_async_ok = true;
	qs_async_is_load = false;
	qs_async_slot = 1;
	qs_async_err = "";
	handle_events();
	assert(qs_take_calls == 1);
	assert(strstr(SDL_GetWindowTitle(sdl.window), "Quick Saved (Slot 1)") != NULL);

	// 3. Key repeat on F5 does NOT re-trigger.
	push_key(SDL_SCANCODE_F5, 0, 1, true);
	handle_events();
	assert(qs_enqueue_calls == 1);
	push_key(SDL_SCANCODE_F5, 0, 0, false);
	handle_events();

	// 4. Plain F7 (even with NumLock/CapsLock active) triggers quick load on slot 1.
	push_key(SDL_SCANCODE_F7, KMOD_NUM | KMOD_CAPS, 0, true);
	handle_events();
	assert(qs_enqueue_calls == 2);
	assert(qs_last_is_load == true);
	assert(qs_last_slot == 1);
	assert(!key_is_down(VK_F7));

	// Slot-empty error flashes empty status without blocking.
	qs_async_ready = true;
	qs_async_ok = false;
	qs_async_is_load = true;
	qs_async_slot = 1;
	qs_async_err = "slot_empty";
	handle_events();
	assert(strstr(SDL_GetWindowTitle(sdl.window), "Slot 1 Empty") != NULL);
	push_key(SDL_SCANCODE_F7, 0, 0, false);
	handle_events();

	// 5. Modifier keys (Ctrl/Alt/Shift/GUI) prevent shortcut hijacking and pass key to game.
	Uint16 blocked_mods[] = { KMOD_LCTRL, KMOD_RCTRL, KMOD_LALT, KMOD_RALT, KMOD_LSHIFT, KMOD_LGUI };
	for (size_t i = 0; i < sizeof(blocked_mods) / sizeof(blocked_mods[0]); i++) {
		push_key(SDL_SCANCODE_F5, blocked_mods[i], 0, true);
		handle_events();
		assert(qs_enqueue_calls == 2);
		assert(key_is_down(VK_F5));
		push_key(SDL_SCANCODE_F5, blocked_mods[i], 0, false);
		handle_events();
		assert(!key_is_down(VK_F5));
	}

	// 6. Active text input suppresses F5/F7 shortcuts and forwards key to text handler.
	input_set_legacy_text_handlers(&test_handlers);
	push_key(SDL_SCANCODE_F5, 0, 0, true);
	handle_events();
	assert(qs_enqueue_calls == 2);
	assert(text_key_calls == 1 && last_text_key == VK_F5);
	push_key(SDL_SCANCODE_F5, 0, 0, false);
	handle_events();
	input_set_legacy_text_handlers(NULL);
	assert(!SDL_IsTextInputActive());

	// 7. Virtual gamepad actions INPUT_EMU_QUICKSAVE (6) and INPUT_EMU_QUICKLOAD (7) fire on rising edge only.
	input_set_virtual_button(0, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKSAVE, 0, false, true);
	handle_events();
	assert(qs_enqueue_calls == 3 && qs_last_is_load == false && qs_last_slot == 1);
	// Still held: must not re-fire.
	handle_events();
	assert(qs_enqueue_calls == 3);
	input_set_virtual_button(0, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKSAVE, 0, false, false);
	handle_events();

	input_set_virtual_button(1, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKLOAD, 0, false, true);
	handle_events();
	assert(qs_enqueue_calls == 4 && qs_last_is_load == true && qs_last_slot == 1);
	input_set_virtual_button(1, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKLOAD, 0, false, false);
	handle_events();

	// 8. Physical controller JSON binding for INPUT_EMU_QUICKSAVE (6) / INPUT_EMU_QUICKLOAD (7).
	input_set_gamepad_config_json(
		"{\"physical\":{\"enabled\":true,\"bindings\":{"
		"\"9\":{\"type\":7,\"code\":6,\"code2\":0,\"toggle\":false},"
		"\"10\":{\"type\":7,\"code\":7,\"code2\":0,\"toggle\":false}"
		"}}}");
	input_set_android_pad_key(1, 102, true); // LB -> PAD_SLOT_LB (9) -> EMU_QUICKSAVE
	handle_events();
	assert(qs_enqueue_calls == 5 && qs_last_is_load == false && qs_last_slot == 1);
	input_set_android_pad_key(1, 102, false);
	handle_events();

	input_set_android_pad_key(1, 103, true); // RB -> PAD_SLOT_RB (10) -> EMU_QUICKLOAD
	handle_events();
	assert(qs_enqueue_calls == 6 && qs_last_is_load == true && qs_last_slot == 1);
	input_set_android_pad_key(1, 103, false);
	handle_events();

	// 9. Immediate enqueue failure (e.g. movie_playing) reports feedback cleanly without pending state.
	qs_enqueue_should_succeed = false;
	qs_enqueue_fail_err = "movie_playing";
	push_key(SDL_SCANCODE_F5, 0, 0, true);
	handle_events();
	assert(qs_enqueue_calls == 7);
	assert(strstr(SDL_GetWindowTitle(sdl.window), "Unavailable (Movie)") != NULL);
	qs_enqueue_should_succeed = true;

	// 10. Window title flash restores original title if unchanged after expiry,
	//     and does NOT clobber if externally modified.
	SDL_SetWindowTitle(sdl.window, "Custom Title");
	SDL_Delay(2050);
	handle_events();
	assert(strcmp(SDL_GetWindowTitle(sdl.window), "Custom Title") == 0);

	input_end_session();
	SDL_DestroyWindow(sdl.window);
	SDL_Quit();
	return 0;
}
"""


IOS_HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "gfx/private.h"
#include "input.h"

struct sdl_private sdl;
bool dbg_dap = false;
bool dbg_start_in_debugger = false;

static int ios_cmds[16];
static int ios_cmd_count = 0;

void alicehub_ios_gamepad_command(int command)
{
	if (ios_cmd_count < 16)
		ios_cmds[ios_cmd_count++] = command;
}
void alicehub_ios_gamepad_frame(float x, float y, bool cursor, bool movie, bool controller, bool ctrl)
{ (void)x; (void)y; (void)cursor; (void)movie; (void)controller; (void)ctrl; }

void PE_FlushCGCache(void) {}
void parts_flat_evict_idle_all(void) {}
void sprite_cg_cache_clear(void) {}
void gfx_request_gl_reset_check(void) {}
void gfx_service_upscaler_reload(void) {}
void gfx_reset_frame_pacer(void) {}
void gfx_restore_window(void) {}
void gfx_swap(void) {}
void gfx_toggle_fullscreen(void) {}
void gfx_trace_resume(const char *phase) { (void)phase; }
void gfx_update_screen_scale(void) {}
bool gfx_android_consume_lifecycle_event(Uint32 event_type) { (void)event_type; return false; }
void gfx_android_on_background(void) {}
void gfx_android_on_foreground(void) {}
bool gfx_recover_gl_if_needed(void) { return false; }
void gfx_release_context_backup_if_ready(void) {}
void sys_message(const char *fmt, ...) { (void)fmt; }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void mixer_flush_state(bool force) { (void)force; }
void mixer_handle_device_removed(uint32_t dev) { (void)dev; }
void mixer_retry_audio_device(void) {}
void mixer_set_app_backgrounded(bool backgrounded) { (void)backgrounded; }
void mixer_set_window_focus(bool focus) { (void)focus; }
bool movie_has_active_playback(void) { return false; }
uint32_t movie_get_playback_seq(void) { return 0; }
bool movie_skip_active(void) { return false; }
void movie_on_background(bool paused) { (void)paused; }
void savedata_flush_on_background(void) {}
void screenshot_save(void) {}
void screenshot_service_pending(void) {}
void dbg_dap_handle_messages(void) {}
_Noreturn void vm_exit(int code) { exit(code); }
void vm_stack_trace(void) {}

int main(void)
{
	assert(SDL_Init(SDL_INIT_VIDEO) == 0);
	sdl.window = SDL_CreateWindow("iOS Test", 0, 0, 640, 480, 0);
	sdl.w = 640;
	sdl.h = 480;
	sdl.viewport = (SDL_Rect){ 0, 0, 640, 480 };
	// Simulate SDL2's default desktop startup where SDL_IsTextInputActive() is true before any
	// text control has been opened/closed: F5/F7 must still fire whenever text_handlers == NULL.
	SDL_StartTextInput();
	assert(SDL_IsTextInputActive());

	// Gamepad buttons on iOS emit directly to UI bridge (no direct quicksave_enqueue_async link dependency).
	input_set_virtual_button(0, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKSAVE, 0, false, true);
	handle_events();
	input_set_virtual_button(0, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKSAVE, 0, false, false);
	handle_events();

	input_set_virtual_button(1, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKLOAD, 0, false, true);
	handle_events();
	input_set_virtual_button(1, INPUT_ACTION_EMU_CMD, INPUT_EMU_QUICKLOAD, 0, false, false);
	handle_events();

	// External keyboard F5/F7 on iOS also routes through emit_emu_cmd_to_ui -> UI bridge.
	SDL_Event e = {0};
	e.type = SDL_KEYDOWN;
	e.key.state = SDL_PRESSED;
	e.key.keysym.scancode = SDL_SCANCODE_F5;
	SDL_PushEvent(&e);
	e.key.keysym.scancode = SDL_SCANCODE_F7;
	SDL_PushEvent(&e);
	handle_events();

	assert(ios_cmd_count == 4);
	assert(ios_cmds[0] == INPUT_EMU_QUICKSAVE);
	assert(ios_cmds[1] == INPUT_EMU_QUICKLOAD);
	assert(ios_cmds[2] == INPUT_EMU_QUICKSAVE);
	assert(ios_cmds[3] == INPUT_EMU_QUICKLOAD);

	input_end_session();
	SDL_DestroyWindow(sdl.window);
	SDL_Quit();
	return 0;
}
"""


XSYS35_HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <SDL.h>

#include "alicehub_bridge.h"
#include "gfx.h"
#include "nact.h"

void xsystem35_set_virtual_button(int slot_id, int action_type, int code, int code2, bool toggle_mode, bool pressed);

NACTINFO nact_data;
NACTINFO *nact = &nact_data;

#ifdef ALICEHUB_IOS
static int ios_cmds[16];
static int ios_cmd_count = 0;
void alicehub_ios_gamepad_command(int command)
{
	if (ios_cmd_count < 16)
		ios_cmds[ios_cmd_count++] = command;
}
void alicehub_ios_gamepad_frame(float x, float y, bool cursor, bool movie, bool controller, bool ctrl)
{ (void)x; (void)y; (void)cursor; (void)movie; (void)controller; (void)ctrl; }
#endif

SDL_Window *gfx_getWindow(void) { return NULL; }
void gfx_getViewSize(int *w, int *h) { if (w) *w = 640; if (h) *h = 480; }
SDL_Rect gfx_viewToWindowRect(SDL_Rect r) { return r; }
void event_inject_mouse_motion(int x, int y) { (void)x; (void)y; }
void event_inject_mouse_button(int btn, bool down, int x, int y) { (void)btn; (void)down; (void)x; (void)y; }
void event_inject_mouse_wheel(int dir) { (void)dir; }
void event_inject_rawkey(int key, bool down) { (void)key; (void)down; }
void event_inject_joy_mask(int mask, bool down) { (void)mask; (void)down; }
void msgskip_activate(bool activate) { (void)activate; }
void escalayer_modifier_tick(void) {}
void escalayer_modifier_reset(void) {}
char *escalayer_modifier_get_state_json(void) { return NULL; }
int escalayer_modifier_get_locks(void) { return 0; }
void escalayer_modifier_set_locks(int mask) { (void)mask; }
void escalayer_modifier_apply_action(const char *action) { (void)action; }
void texthook_set_enabled(bool enabled) { (void)enabled; }
void texthook_set_translate_fn(void (*fn)(const char *)) { (void)fn; }
void xsystem35_request_restart(void) {}
void gfx_set_font_scale_pct(int pct) { (void)pct; }
int gfx_get_font_scale_pct(void) { return 100; }
void gfx_request_upscaler_reload(void) {}
void gfx_set_upscaler_config_json(const char *json) { (void)json; }
bool gfx_save_clean_screenshot(const char *path) { (void)path; return false; }
int nact_get_game_speed_pct(void) { return 100; }
void nact_set_game_speed_pct(int pct) { (void)pct; }
void mixer_get_state(int *m, int *b, int *s, int *v, uint32_t *mask, bool *has_voice)
{
	if (m) *m = 100; if (b) *b = 100; if (s) *s = 100; if (v) *v = 100;
	if (mask) *mask = 0; if (has_voice) *has_voice = false;
}
void mixer_set_state(int m, int b, int s, int v, uint32_t mask)
{ (void)m; (void)b; (void)s; (void)v; (void)mask; }

int main(void)
{
	assert(SDL_Init(SDL_INIT_TIMER) == 0);
	alicehub_bridge_reset();

	// ACTION_EMU_CMD (7) with EMU_QUICKSAVE (6), EMU_QUICKLOAD (7), and EMU_TOGGLE_ABXY_SWAP (8).
	xsystem35_set_virtual_button(0, 7, 6, 0, false, true);
	xsystem35_set_virtual_button(1, 7, 7, 0, false, true);
	xsystem35_set_virtual_button(2, 7, 8, 0, false, true);
	alicehub_pump_events();
	xsystem35_set_virtual_button(0, 7, 6, 0, false, false);
	xsystem35_set_virtual_button(1, 7, 7, 0, false, false);
	xsystem35_set_virtual_button(2, 7, 8, 0, false, false);
	alicehub_pump_events();

#ifdef ALICEHUB_IOS
	assert(ios_cmd_count == 3);
	assert(ios_cmds[0] == 6);
	assert(ios_cmds[1] == 7);
	assert(ios_cmds[2] == 8);
#endif
	SDL_Quit();
	return 0;
}
"""


def parse_strings_file(path: Path) -> dict[str, str]:
    text = path.read_text(encoding="utf-8")
    if text.lstrip().startswith("<?xml"):
        return plistlib.loads(path.read_bytes())
    entries: dict[str, str] = {}
    for m in re.finditer(r'"((?:[^"\\]|\\.)*)"\s*=\s*"((?:[^"\\]|\\.)*)"\s*;', text):
        k = m.group(1).replace('\\"', '"').replace("\\\\", "\\")
        v = m.group(2).replace('\\"', '"').replace("\\\\", "\\")
        entries[k] = v
    return entries


class Wave5ShortcutsRegressionTests(unittest.TestCase):
    def test_desktop_xsystem4_f5_f7_and_gamepad_quicksave_routing(self) -> None:
        flags = sdl2_flags()
        with tempfile.TemporaryDirectory() as tmp:
            harness = Path(tmp) / "desktop_harness.c"
            binary = Path(tmp) / "desktop_harness"
            harness.write_text(DESKTOP_HARNESS, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-Wall",
                    "-I" + str(XSYS4 / "include"),
                    "-I" + str(XSYS4 / "subprojects/libsys4/include"),
                    str(harness),
                    str(XSYS4 / "src/input.c"),
                    str(XSYS4 / "src/cJSON.c"),
                    "-o",
                    str(binary),
                    *flags,
                    "-lm",
                    "-lpthread",
                ],
                check=True,
            )
            subprocess.run(
                [str(binary)],
                check=True,
                timeout=30,
                env={"SDL_VIDEODRIVER": "dummy", "PATH": "/usr/bin:/bin"},
            )

    def test_ios_xsystem4_routes_quicksave_and_quickload_to_ui_bridge(self) -> None:
        flags = sdl2_flags()
        with tempfile.TemporaryDirectory() as tmp:
            harness = Path(tmp) / "ios_harness.c"
            binary = Path(tmp) / "ios_harness"
            harness.write_text(IOS_HARNESS, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-DALICEHUB_IOS",
                    "-Wall",
                    "-I" + str(XSYS4 / "include"),
                    "-I" + str(XSYS4 / "subprojects/libsys4/include"),
                    "-I" + str(REPO / "ios"),
                    str(harness),
                    str(XSYS4 / "src/input.c"),
                    str(XSYS4 / "src/cJSON.c"),
                    "-o",
                    str(binary),
                    *flags,
                    "-lm",
                    "-lpthread",
                ],
                check=True,
            )
            subprocess.run(
                [str(binary)],
                check=True,
                timeout=30,
                env={"SDL_VIDEODRIVER": "dummy", "PATH": "/usr/bin:/bin"},
            )

    def test_android_emit_emu_cmd_forwards_quicksave_and_quickload(self) -> None:
        src = (XSYS4 / "src/input.c").read_text(encoding="utf-8")
        # Extract emit_emu_cmd_to_ui and verify under -D__ANDROID__ it sends
        # COMMAND_GAMEPAD_UI_EVENT with GAMEPAD_UI_EMU_CMD | (cmd << 8).
        start = src.index("static void emit_emu_cmd_to_ui(int cmd)")
        end = src.index("\nstatic void apply_action_output", start)
        fn = src[start:end]
        code = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include "input.h"
#define COMMAND_GAMEPAD_UI_EVENT 0x8005
#define GAMEPAD_UI_EMU_CMD 1
#define max(a, b) ((a) > (b) ? (a) : (b))
static bool gamepad_cursor_visible, has_synthetic_mouse_pos, gamepad_cursor_active;
static uint32_t last_cursor_move_tick;
static int synthetic_mouse_x, synthetic_mouse_y;
static float gamepad_cursor_norm_x, gamepad_cursor_norm_y;
static struct {{ struct {{ int x, y, w, h; }} viewport; }} sdl;
static uint32_t SDL_GetTicks(void) {{ return 100; }}
static int sent_cmd[8], sent_param[8], sent_n = 0;
static int SDL_AndroidSendMessage(uint32_t cmd, int param) {{
    sent_cmd[sent_n] = (int)cmd;
    sent_param[sent_n] = param;
    sent_n++;
    return 0;
}}
{fn}
int main(void) {{
    emit_emu_cmd_to_ui(INPUT_EMU_QUICKSAVE);
    emit_emu_cmd_to_ui(INPUT_EMU_QUICKLOAD);
    assert(sent_n == 2);
    assert(sent_cmd[0] == COMMAND_GAMEPAD_UI_EVENT);
    assert(sent_param[0] == (GAMEPAD_UI_EMU_CMD | (6 << 8)));
    assert(sent_cmd[1] == COMMAND_GAMEPAD_UI_EVENT);
    assert(sent_param[1] == (GAMEPAD_UI_EMU_CMD | (7 << 8)));
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmp:
            cfile = Path(tmp) / "android_emit.c"
            exe = Path(tmp) / "android_emit"
            cfile.write_text(code, encoding="utf-8")
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-D__ANDROID__",
                    "-I" + str(XSYS4 / "include"),
                    str(cfile),
                    "-o",
                    str(exe),
                ],
                check=True,
            )
            subprocess.run([str(exe)], check=True)

    def test_xsystem35_bridge_quicksave_cmd_bounds_and_safe_noop(self) -> None:
        bridge = (XSYS35 / "src/alicehub_bridge.c").read_text(encoding="utf-8")
        self.assertIn("#define EMU_QUICKSAVE      6", bridge)
        self.assertIn("#define EMU_QUICKLOAD      7", bridge)
        self.assertIn("#define EMU_TOGGLE_ABXY_SWAP 8", bridge)
        self.assertIn("cmd <= EMU_TOGGLE_ABXY_SWAP", bridge)
        self.assertIn("for (int cmd = EMU_TOGGLE_VPAD; cmd <= EMU_TOGGLE_ABXY_SWAP; cmd++)", bridge)

        # Verify actual compilation & dispatch for both ALICEHUB_IOS and ALICEHUB_MACOS (no-op).
        flags = sdl2_flags()
        for define in ("-DALICEHUB_IOS", "-DALICEHUB_MACOS"):
            with tempfile.TemporaryDirectory() as tmp:
                cfg = Path(tmp) / "config.h"
                cfg.write_text("#define XSYSTEM35_SDL_VERSION 2\n", encoding="utf-8")
                harness = Path(tmp) / "s35_harness.c"
                binary = Path(tmp) / "s35_harness"
                harness.write_text(XSYS35_HARNESS, encoding="utf-8")
                subprocess.run(
                    [
                        "cc",
                        "-std=gnu11",
                        define,
                        "-I" + str(tmp),
                        "-I" + str(XSYS35 / "src"),
                        "-I" + str(REPO / "ios"),
                        str(harness),
                        str(XSYS35 / "src/alicehub_bridge.c"),
                        str(XSYS35 / "src/cJSON.c"),
                        "-o",
                        str(binary),
                        *flags,
                        "-lm",
                        "-lpthread",
                    ],
                    check=True,
                )
                subprocess.run([str(binary)], check=True, timeout=30)

    def test_cross_platform_enum_and_ux_parity(self) -> None:
        # 1. C header
        input_h = (XSYS4 / "include/input.h").read_text(encoding="utf-8")
        self.assertRegex(input_h, r"INPUT_EMU_QUICKSAVE\s*=\s*6\s*,")
        self.assertRegex(input_h, r"INPUT_EMU_QUICKLOAD\s*=\s*7\s*,")

        # 2. Android GamepadBridge.kt & XSystem4Activity.kt
        gp_kt = (
            REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4/GamepadBridge.kt"
        ).read_text(encoding="utf-8")
        self.assertIn("const val EMU_QUICKSAVE = 6", gp_kt)
        self.assertIn("const val EMU_QUICKLOAD = 7", gp_kt)
        self.assertIn("GamepadActionSpec(ACTION_EMU_CMD, EMU_QUICKSAVE)", gp_kt)
        self.assertIn("GamepadActionSpec(ACTION_EMU_CMD, EMU_QUICKLOAD)", gp_kt)

        act_kt = (
            REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4/XSystem4Activity.kt"
        ).read_text(encoding="utf-8")
        self.assertIn("GamepadBridge.EMU_QUICKSAVE -> triggerQuickSaveShortcut(isLoad = false)", act_kt)
        self.assertIn("GamepadBridge.EMU_QUICKLOAD -> triggerQuickSaveShortcut(isLoad = true)", act_kt)
        self.assertIn("Pictures/AliceHub", act_kt)
        self.assertIn("openScreenshotInGallery", act_kt)

        # 3. iOS & macOS Swift
        gp_swift = (REPO / "ios/App/GamepadProfile.swift").read_text(encoding="utf-8")
        self.assertIn("static let quickSave = Self(type: 7, code: 6)", gp_swift)
        self.assertIn("static let quickLoad = Self(type: 7, code: 7)", gp_swift)
        self.assertIn('("Quick Save", .quickSave)', gp_swift)
        self.assertIn('("Quick Load", .quickLoad)', gp_swift)

        rt_swift = (REPO / "ios/App/RuntimeGamepad.swift").read_text(encoding="utf-8")
        self.assertIn("INPUT_EMU_QUICKSAVE.rawValue", rt_swift)
        self.assertIn("INPUT_EMU_QUICKLOAD.rawValue", rt_swift)

        ios_app = (REPO / "ios/App/AliceHubApp.swift").read_text(encoding="utf-8")
        self.assertIn("aliceHubTriggerQuickSave", ios_app)
        self.assertIn("ModifierBridge.quickSave(slot: resolvedSlot)", ios_app)
        self.assertIn("ModifierBridge.quickLoad(slot: resolvedSlot)", ios_app)

        ios_mod = (REPO / "ios/App/ModifierView.swift").read_text(encoding="utf-8")
        mac_mod = (REPO / "macos/Shared/ModifierView.swift").read_text(encoding="utf-8")
        self.assertIn("struct ScreenshotShareSheet: UIViewControllerRepresentable", ios_mod)
        self.assertIn("struct ScreenshotShareSheet: UIViewControllerRepresentable", mac_mod)

        mac_panel = (REPO / "macos/App/MacModifierPanel.swift").read_text(encoding="utf-8")
        self.assertIn("NSWorkspace.shared.activateFileViewerSelecting", mac_panel)
        self.assertIn("NSF5FunctionKey", mac_panel)
        self.assertIn("NSF7FunctionKey", mac_panel)

    def test_macos_and_ios_localization_tables_cover_all_new_keys(self) -> None:
        # Check macOS MacOS.strings coverage across all macLocalized/macText calls
        mac_keys: set[str] = set()
        for folder in ("App", "Shared"):
            for swift in (REPO / "macos" / folder).glob("*.swift"):
                mac_keys.update(
                    re.findall(r'mac(?:Localized|Text)\("([^"\n]*)"', swift.read_text(encoding="utf-8"))
                )
        for lang in ("en", "ja", "zh-Hans", "zh-Hant"):
            table = parse_strings_file(REPO / "macos/Resources" / f"{lang}.lproj/MacOS.strings")
            missing = mac_keys - set(table.keys())
            self.assertFalse(missing, f"Missing MacOS.strings keys for {lang}: {missing}")

        # Check Gamepad.strings for Quick Save / Quick Load / Swap ABXY Layout
        for rel in (
            "ios/App/zh-Hans.lproj/Gamepad.strings",
            "ios/App/ja.lproj/Gamepad.strings",
            "macos/Resources/zh-Hant.lproj/Gamepad.strings",
        ):
            table = parse_strings_file(REPO / rel)
            self.assertIn("Quick Save", table, rel)
            self.assertIn("Quick Load", table, rel)
            self.assertIn("Swap ABXY Layout", table, rel)

        # Check Localizable.strings for new iOS quick save & share keys
        required_loc = {
            "已即时存档 (槽位 %lld)",
            "已读取即时存档 (槽位 %lld)",
            "槽位 %lld 为空",
            "即时存档失败",
            "即时读档失败",
            "分享截图",
        }
        for rel in (
            "ios/App/en.lproj/Localizable.strings",
            "ios/App/zh-Hans.lproj/Localizable.strings",
            "ios/App/ja.lproj/Localizable.strings",
            "macos/Resources/zh-Hant.lproj/Localizable.strings",
        ):
            table = parse_strings_file(REPO / rel)
            missing = required_loc - set(table.keys())
            self.assertFalse(missing, f"Missing Localizable.strings keys in {rel}: {missing}")


if __name__ == "__main__":
    unittest.main()
