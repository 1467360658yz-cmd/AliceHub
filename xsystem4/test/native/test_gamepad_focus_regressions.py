"""Gamepad mouse mappings should deliver each click and respect focus changes."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_touch_drag_regressions import ROOT, build_input_harness, compile_and_run, extract_function


class GamepadFocusRegressionTests(unittest.TestCase):
    def run_gamepad(self, body, *event_handlers):
        source = (ROOT / "src/input.c").read_text(encoding="utf-8")
        header = (ROOT / "include/input.h").read_text(encoding="utf-8")
        helpers = r"""
#include <pthread.h>
#include <string.h>
typedef void SDL_GameController;
typedef void SDL_Joystick;
typedef int SDL_JoystickID;
typedef struct { SDL_JoystickID which; uint8_t button, state; } SDL_ControllerButtonEvent;
typedef SDL_ControllerButtonEvent SDL_JoyButtonEvent;
static int wheel_dir;
static bool pointer_focus_lost;
static void reset_movie_hold_state(void) {}
static void send_cursor_ui_state(bool force) { (void)force; }
static void emit_emu_cmd_to_ui(int cmd) { (void)cmd; }
"""
        helpers += header[header.index("enum input_action_type"):header.index("extern bool mouse_focus")]
        helpers += source[source.index("#define MAX_VPAD_SLOTS"):source.index("static bool gamepad_cursor_active")]
        helpers += source[source.index("static uint32_t last_cursor_step_tick"):source.index("static bool vpad_cursor_btn_down")]
        helpers += source[source.index("#define MAX_CONTROLLERS"):source.index("static void ensure_gamepad_config_defaults_locked")]
        helpers += source[source.index("#define JOYAXIS_DEADZONE"):source.index("static int sact_joy_code_to_pad_slot")]
        helpers += "static void joyaxis_update(int axis, int value) { (void)axis; (void)value; }\n"
        helpers += "\n".join(extract_function("src/input.c", name) for name in [
            "get_active_pad_slot_locked", "raw_joy_btn_slot_locked", "raw_android_pad_btn_locked",
            "ensure_gamepad_config_defaults_locked", "remap_abxy_slot", "is_movie_skip_action",
            "apply_action_output", "apply_directional_stick", "rebuild_effective_keys",
            "reset_physical_latches_locked", "reset_gamepad_transient_state",
            "process_gamepad_frame", "reset_pointer_input",
            "reset_input_on_focus_loss", "input_take_pointer_focus_loss",
            "android_keycode_to_pad_slot", "input_set_android_pad_key", *event_handlers,
        ])
        harness = build_input_harness(body, extra_helpers=helpers)
        # This harness also needs keyboard bindings omitted from the touch-only fixture.
        first = harness.index("enum sact_keycode")
        last = harness.index("};", first) + 2
        keys = header[header.index("enum sact_keycode"):header.index("enum input_action_type")]
        compile_and_run(harness[:first] + keys + harness[last:])

    def test_android_confirm_when_sdl_also_opens_the_controller(self):
        self.run_gamepad(r"""
    reset_test_state();
    ensure_gamepad_config_defaults_locked();
    gp_cfg.phys_enabled = true;
    // Android dispatchKeyEvent consumes mapped keys before SDL sees them.
    pad_slots[0].active = true;
    pad_slots[0].is_game_controller = true;
    mouse_set_pos(480, 270);
    input_set_android_pad_key(7, 96, true); // KEYCODE_BUTTON_A
    process_gamepad_frame();
    assert(key_is_down(VK_LBUTTON) && !key_is_down(VK_RBUTTON));
    int x, y;
    mouse_get_pos(&x, &y);
    assert(x == 480 && y == 270);
    reset_input_on_focus_loss();
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));
    input_set_android_pad_key(7, 96, false);
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));

    gp_cfg.swap_ab_xy = true;
    input_set_android_pad_key(7, 97, true); // KEYCODE_BUTTON_B
    process_gamepad_frame();
    assert(key_is_down(VK_LBUTTON) && !key_is_down(VK_RBUTTON));
    input_set_android_pad_key(7, -1, false); // disconnect
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));
""")

    def test_android_tap_between_polls_is_delivered_once(self):
        self.run_gamepad(r"""
    reset_test_state();
    ensure_gamepad_config_defaults_locked();
    gp_cfg.phys_enabled = true;
    input_set_android_pad_key(7, 23, true); // KEYCODE_DPAD_CENTER
    input_set_android_pad_key(7, 23, false);
    process_gamepad_frame();
    assert(key_is_down(VK_LBUTTON));
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));

    input_set_android_pad_key(7, 96, true);
    input_set_android_pad_key(7, 96, false);
    reset_input_on_focus_loss();
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));
""")

    def test_sdl_tap_between_polls_reaches_parts_once(self):
        self.run_gamepad(r"""
    reset_test_state();
    ensure_gamepad_config_defaults_locked();
    gp_cfg.phys_enabled = true;
    pad_slots[0].active = true;
    pad_slots[0].instance_id = 7;
    for (int generic = 0; generic < 2; ++generic) {
        pad_slots[0].is_game_controller = !generic;
        SDL_ControllerButtonEvent e = { .which = 7, .button = 0 };
        for (int pressed = 1; pressed >= 0; --pressed) {
            e.state = pressed ? SDL_PRESSED : SDL_RELEASED;
            if (generic) generic_joy_button_event(&e);
            else controller_button_event(&e);
        }
        process_gamepad_frame();
        bool clicking;
        sim_pe_update(true, NULL, NULL, &clicking);
        assert(clicking && key_is_down(VK_LBUTTON));
        process_gamepad_frame();
        sim_pe_update(true, NULL, NULL, &clicking);
        assert(!clicking);
    }
    SDL_JoyButtonEvent tap = { .which = 7, .button = 0, .state = SDL_PRESSED };
    generic_joy_button_event(&tap);
    tap.state = SDL_RELEASED;
    generic_joy_button_event(&tap);
    reset_input_on_focus_loss();
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));
""", "find_pad_by_instance_locked", "controller_button_event", "generic_joy_button_event")

    def test_held_mouse_bindings_wait_for_release_across_focus_changes(self):
        self.run_gamepad(r"""
    reset_test_state();
    ensure_gamepad_config_defaults_locked();
    gp_cfg.phys_enabled = true;
    for (int fallback = 0; fallback <= 1; ++fallback) {
        pad_slots[0].active = !fallback;
        android_pad.active = fallback;
        bool *buttons = fallback ? android_pad.btn_down : pad_slots[0].btn_down;
        for (int swap = 0; swap <= 1; ++swap) {
            gp_cfg.swap_ab_xy = swap;
            // Direct virtual-key bindings can also emit mouse buttons.
            gp_cfg.phys_bindings[PAD_SLOT_R3].type = swap ? INPUT_ACTION_VK : INPUT_ACTION_MOUSE_BTN;
            int left = swap ? PAD_SLOT_B : PAD_SLOT_A;
            int right = swap ? PAD_SLOT_A : PAD_SLOT_B;
            buttons[left] = buttons[right] = buttons[PAD_SLOT_R3] = true;
            process_gamepad_frame();
            assert(key_is_down(VK_LBUTTON) && key_is_down(VK_RBUTTON) && key_is_down(VK_MBUTTON));

            // Android can deliver both WINDOWEVENT_FOCUS_LOST and WILLENTERBACKGROUND.
            reset_input_on_focus_loss();
            reset_input_on_focus_loss();
            process_gamepad_frame();
            assert(input_take_pointer_focus_loss());
            bool clicking;
            sim_pe_update(true, NULL, NULL, &clicking);
            assert(!clicking && !key_is_down(VK_LBUTTON));
            assert(!key_is_down(VK_RBUTTON) && !key_is_down(VK_MBUTTON));
            buttons[right] = buttons[PAD_SLOT_R3] = false;
            process_gamepad_frame();
            assert(!key_is_down(VK_LBUTTON));

            // A real touch must still be accepted while the controller is held.
            sim_touch_down(90, 80);
            sim_pe_update(true, NULL, NULL, &clicking);
            sim_pe_update(true, NULL, NULL, &clicking);
            assert(clicking);
            process_gamepad_frame();
            sim_touch_up(90, 80);
            sim_pe_update(true, NULL, NULL, &clicking);
            assert(!clicking);

            buttons[left] = false;
            process_gamepad_frame();
            assert(!key_is_down(VK_LBUTTON));
            buttons[left] = true;
            process_gamepad_frame();
            sim_pe_update(true, NULL, NULL, &clicking);
            assert(clicking && key_is_down(VK_LBUTTON));
            buttons[left] = false;
            process_gamepad_frame();
            assert(!key_is_down(VK_LBUTTON));
        }
    }

    // A trigger may still be held below its activation threshold due to hysteresis.
    gp_cfg.phys_bindings[PAD_SLOT_LT] = gp_cfg.phys_bindings[PAD_SLOT_A];
    android_pad.axes[4] = 0.5f;
    process_gamepad_frame();
    assert(key_is_down(VK_LBUTTON));
    android_pad.axes[4] = 0.3f;
    reset_input_on_focus_loss();
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));
    android_pad.axes[4] = 0.1f;
    process_gamepad_frame();
    android_pad.axes[4] = 0.5f;
    process_gamepad_frame();
    assert(key_is_down(VK_LBUTTON));
""")


if __name__ == "__main__":
    unittest.main()
