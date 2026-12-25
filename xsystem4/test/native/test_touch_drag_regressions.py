#!/usr/bin/env python3
"""Dependency-free native regression tests for Android synthetic touch-drag input.

Compiles the actual C implementations from xsystem4/src/input.c against minimal
SDL/input fixtures to verify:
1. Non-PartsEngine polling loops (e.g., Rance 9 pre-battle party drag using
   IbisInputEngine/SACT2 Key_IsDown + Mouse_GetPos while PE_Update runs without
   BeginInput) mark synthetic touch presses as observed so mouse_get_pos()
   tracks finger motion instead of freezing at touchdown coordinates.
2. Quick touch drags whose lift occurs before the next frame or before the 50ms
   synthetic press delay expires still expose the final release coordinates
   while VK_LBUTTON/VK_RBUTTON remains pressed prior to release.
3. PartsEngine.BeginInput (allow_press=true) quick taps and drags remain
   unchanged (hover -> press -> release).
4. Pure non-Parts loops without PE_UpdateInputState and RBUTTON/multi-touch reset
   paths preserve correct synthetic cursor tracking.
5. Disabling Parts input releases observed touches promptly without enabling new
   presses or consuming an unobserved press.
6. Event-order touch finger tracking clears multi_touch_active on SDL_FINGERUP
   even under same-frame races so drags immediately after 2-finger taps/scrolls
   work cleanly.
7. Sengoku Rance tagMapControl@checkSelect + tagSansenList@dragBusho loops
   handle normal drags, rapid consecutive drags (<100ms apart), and sub-50ms
   quick flicks with prompt release and preserved drop coordinates.
8. Edge-clamped drags calling mouse_set_pos() keep synthetic touch mode intact
   without SDL_WarpMouseInWindow while real mouse warps continue normally.
9. Non-Parts quick single taps (<50ms) and unobserved button holds preserve
   fallback timeouts when key_is_down() is not polled yet.
10. Focus loss cancels queued taps, real mouse captures, drags and swipes in Parts.

Run: python3 xsystem4/test/native/test_touch_drag_regressions.py
"""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def extract_function(rel_path: str, name: str) -> str:
    source = (ROOT / rel_path).read_text(encoding="utf-8")
    pattern = re.compile(
        rf"^(?:static\s+)?[A-Za-z_][A-Za-z0-9_\s\*]*\b{re.escape(name)}\([^;{{}}]*\)\s*\r?\n?\{{",
        re.MULTILINE,
    )
    match = pattern.search(source)
    if not match:
        raise ValueError(f"Function definition not found: {name} in {rel_path}")
    start = match.start()
    brace = source.index("{", start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def compile_and_run(c_source: str) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "test.c"
        exe = Path(tmp) / "test_bin"
        src.write_text(c_source, encoding="utf-8")
        subprocess.run(
            ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", str(src), "-lm", "-o", str(exe)],
            check=True,
        )
        subprocess.run([str(exe)], check=True)


def build_input_harness(body: str, *, extra_helpers: str = "") -> str:
    fns = "\n\n".join([
        extract_function("src/input.c", "sync_gamepad_cursor_norm_from_window"),
        extract_function("src/input.c", "sync_gamepad_cursor_from_window"),
        extract_function("src/input.c", "sync_ctrl_key_state"),
        extract_function("src/input.c", "input_cancel_long_touch"),
        extract_function("src/input.c", "release_long_touch_ctrl"),
        extract_function("src/input.c", "input_parts_poll_begin"),
        extract_function("src/input.c", "input_notify_parts_poll"),
        extract_function("src/input.c", "clear_active_touch_fingers"),
        extract_function("src/input.c", "track_touch_finger_down"),
        extract_function("src/input.c", "track_touch_finger_up"),
        extract_function("src/input.c", "reconcile_stale_touch_fingers"),
        extract_function("src/input.c", "is_touch_pointer_idle"),
        extract_function("src/input.c", "maybe_apply_pending_touch_hover_clear"),
        extract_function("src/input.c", "request_idle_touch_hover_mode"),
        extract_function("src/input.c", "input_clear_idle_touch_hover"),
        extract_function("src/input.c", "input_suppress_idle_touch_parts_hover"),
        extract_function("src/input.c", "input_is_touch_hover_suppressed"),
        extract_function("src/input.c", "key_is_down"),
        extract_function("src/input.c", "key_clear_flag"),
        extract_function("src/input.c", "mouse_get_pos"),
        extract_function("src/input.c", "mouse_set_pos"),
        extract_function("src/input.c", "synthetic_mouse_event"),
        extract_function("src/input.c", "pop_deferred_synthetic_mouse_event"),
        extract_function("src/input.c", "fire_deferred_events"),
        extract_function("src/input.c", "long_touch_right_button_down"),
        extract_function("src/input.c", "cancel_long_touch_click"),
        extract_function("src/input.c", "update_long_touch_ctrl"),
        extract_function("src/input.c", "enqueue_synthetic_mouse_button"),
        extract_function("src/input.c", "handle_touch_mouse_button"),
        extract_function("src/input.c", "handle_touch_finger_event"),
    ])
    return f"""
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))

enum sact_keycode {{
    VK_LBUTTON = 0x01,
    VK_RBUTTON = 0x02,
    VK_MBUTTON = 0x04,
    VK_CONTROL = 0x11,
    VK_NR_KEYCODES = 256,
}};

enum {{
    SDL_RELEASED = 0,
    SDL_PRESSED = 1,
    SDL_BUTTON_LEFT = 1,
    SDL_BUTTON_MIDDLE = 2,
    SDL_BUTTON_RIGHT = 3,
    SDL_MOUSEBUTTONDOWN = 0x401,
    SDL_MOUSEBUTTONUP = 0x402,
    SDL_FINGERDOWN = 0x700,
    SDL_FINGERUP = 0x701,
    SDL_TOUCH_MOUSEID = 0xFFFFFFFFu,
}};

typedef int64_t SDL_TouchID;
typedef int64_t SDL_FingerID;
typedef struct {{ int x, y; }} SDL_Point;
typedef struct {{ int x, y, w, h; }} SDL_Rect;
typedef struct {{ float x, y, w, h; }} SDL_FRect;
typedef struct {{
    uint32_t type;
    uint32_t timestamp;
    uint32_t which;
    uint8_t button;
    uint8_t state;
    uint8_t clicks;
    int x;
    int y;
}} SDL_MouseButtonEvent;
typedef struct {{
    uint32_t type;
    uint32_t timestamp;
    SDL_TouchID touchId;
    SDL_FingerID fingerId;
    float x;
    float y;
    float dx;
    float dy;
    float pressure;
}} SDL_TouchFingerEvent;

struct sdl_private {{
    void *window;
    int w, h;
    SDL_Rect viewport;
}};

static struct sdl_private sdl = {{
    .window = (void *)0x1,
    .w = 1280,
    .h = 720,
    .viewport = {{ 0, 0, 1280, 720 }},
}};

#define MAYBE_UNUSED __attribute__((unused))

static uint32_t fake_ticks = 1000;
static int fake_sdl_mouse_x = 0;
static int fake_sdl_mouse_y = 0;
static int fake_num_touch_fingers = 0;
MAYBE_UNUSED static int warp_calls = 0;

MAYBE_UNUSED static uint32_t SDL_GetTicks(void) {{ return fake_ticks; }}
MAYBE_UNUSED static void SDL_PumpEvents(void) {{}}
MAYBE_UNUSED static uint32_t SDL_GetMouseState(int *x, int *y) {{
    if (x) *x = fake_sdl_mouse_x;
    if (y) *y = fake_sdl_mouse_y;
    return 0;
}}
static void SDL_WarpMouseInWindow(void *window, int x, int y) {{
    (void)window;
    warp_calls++;
    fake_sdl_mouse_x = x;
    fake_sdl_mouse_y = y;
}}
static bool SDL_PointInRect(const SDL_Point *p, const SDL_Rect *r) {{
    return p->x >= r->x && p->x < r->x + r->w && p->y >= r->y && p->y < r->y + r->h;
}}
static int SDL_GetNumTouchFingers(SDL_TouchID touchId) {{
    (void)touchId;
    return fake_num_touch_fingers;
}}

static bool key_state[VK_NR_KEYCODES];
static bool kbd_key_state[VK_NR_KEYCODES];
static bool vpad_vk_down[VK_NR_KEYCODES];
static bool pad_vk_down[VK_NR_KEYCODES];
static bool injected_vk_down[VK_NR_KEYCODES];
static bool sdl_mouse_down[VK_NR_KEYCODES];
static bool prev_gamepad_mouse[VK_NR_KEYCODES];
static bool suppressed_movie_keys[VK_NR_KEYCODES];
static bool kbd_ctrl_down = false;
static atomic_bool touch_ctrl_skip = false;
static atomic_bool long_press_ctrl_enabled = false;
static bool long_touch_armed;
static uint32_t long_touch_start_tick;
static SDL_FRect long_touch_finger_rect;
static bool long_touch_ctrl_down;
static uint64_t next_touch_press_id;
static uint64_t touch_press_id;
static uint64_t long_touch_click_cancel;
#define LONG_TOUCH_DURATION 1000
static bool gamepad_cursor_active = false;
static bool gamepad_cursor_visible = false;
static float gamepad_cursor_norm_x = 0.5f;
static float gamepad_cursor_norm_y = 0.5f;
static bool vpad_cursor_btn_down = false;
static bool single_touch_down = false;
static SDL_FingerID single_touch_finger_id = 0;
static float single_touch_start_x = 0.0f;
static float single_touch_start_y = 0.0f;
static uint32_t single_touch_down_tick = 0;
static bool movie_touch_hold_eligible = false;
static bool suppress_touch_until_release = false;
static uint32_t movie_hold_token = 0;
static bool movie_early_release_hint = false;
static float scroll_gesture_y = -1.0f;

static bool movie_has_active_playback(void) {{ return false; }}
static bool is_movie_skip_suppressed_key(enum sact_keycode code) {{ (void)code; return false; }}

#define MAX_DEFERRED_SYNTHETIC_MOUSE_EVENTS 32
static SDL_MouseButtonEvent deferred_synthetic_mouse_events[MAX_DEFERRED_SYNTHETIC_MOUSE_EVENTS];
static int nr_deferred_synthetic_mouse_events = 0;
static bool synthetic_mouse_hover_observed = false;
static uint32_t synthetic_mouse_hover_tick = 0;
static bool synthetic_mouse_down_observed = false;
static uint32_t synthetic_mouse_down_observed_tick = 0;
static bool synthetic_mouse_up_observed = true;
static bool synthetic_mouse_release_pos_observed = false;
static int synthetic_mouse_release_pos_obs_count = 0;
static bool synthetic_mouse_release_queued_before_down_obs = false;
static uint32_t synthetic_mouse_release_pos_tick = 0;
static int synthetic_mouse_press_x = 0;
static int synthetic_mouse_press_y = 0;
static bool has_synthetic_mouse_pos = false;
enum touch_hover_clear_mode {{
    TOUCH_HOVER_ACTIVE = 0,
    TOUCH_HOVER_PARTS_SUPPRESSED = 1,
    TOUCH_HOVER_CLEARED = 2,
}};
static enum touch_hover_clear_mode touch_hover_cleared = TOUCH_HOVER_ACTIVE;
static enum touch_hover_clear_mode pending_touch_hover_clear = TOUCH_HOVER_ACTIVE;
static enum touch_hover_clear_mode touch_hover_cleared_before_gesture = TOUCH_HOVER_ACTIVE;
static bool touch_scroll_wheel_unobserved = false;
static int synthetic_mouse_x = 0;
static int synthetic_mouse_y = 0;
static bool synthetic_mouse_warped = false;
static int synthetic_mouse_warp_raw_x = 0;
static int synthetic_mouse_warp_raw_y = 0;
static bool has_last_touch_down_pos = false;
static SDL_Point last_touch_down_pos = {{0, 0}};
static uint32_t last_parts_poll_timestamp = 0;
static bool in_parts_poll = false;
static bool mouse_down_unobserved[VK_NR_KEYCODES];
static uint32_t mouse_down_timestamp[VK_NR_KEYCODES];
static bool deferred_mouse_release[VK_NR_KEYCODES];
#define DEFERRED_MOUSE_RELEASE_MAX_DELAY 100
#define SYNTHETIC_MOUSE_EVENT_DELAY 50
#define SYNTHETIC_MOUSE_HOVER_MIN_DELAY 16
#define SYNTHETIC_MOUSE_RELEASE_DROP_MIN_DELAY 16
#define SYNTHETIC_MOUSE_RELEASE_DOWN_MIN_DELAY 50
#define SYNTHETIC_MOUSE_RELEASE_OBSERVED_NO_POS_DELAY 80
#define SYNTHETIC_MOUSE_RELEASE_FALLBACK_DELAY 250

#define MAX_ACTIVE_TOUCH_FINGERS 16
struct active_touch_finger {{
    SDL_TouchID touch_id;
    SDL_FingerID finger_id;
}};
static struct active_touch_finger active_touch_fingers[MAX_ACTIVE_TOUCH_FINGERS];
static int nr_active_touch_fingers = 0;
static bool multi_touch_active = false;
static bool two_finger_tap_candidate = false;
static bool two_finger_scrolled = false;
static uint32_t two_finger_tap_start_tick = 0;
#define TWO_FINGER_TAP_MAX_MS 300

static void fire_deferred_events(bool from_parts_poll, bool allow_press);
static void reconcile_stale_touch_fingers(void);
static void update_long_touch_ctrl(void);
static void maybe_apply_pending_touch_hover_clear(void);

static void handle_events(void) {{
    static const enum sact_keycode mouse_btns[] = {{ VK_LBUTTON, VK_RBUTTON, VK_MBUTTON }};
    uint32_t poll_now = SDL_GetTicks();
    for (size_t i = 0; i < sizeof(mouse_btns) / sizeof(mouse_btns[0]); i++) {{
        enum sact_keycode code = mouse_btns[i];
        if (deferred_mouse_release[code] &&
            (!mouse_down_unobserved[code] || (poll_now - mouse_down_timestamp[code]) >= DEFERRED_MOUSE_RELEASE_MAX_DELAY)) {{
            key_state[code] = false;
            deferred_mouse_release[code] = false;
            mouse_down_unobserved[code] = false;
        }}
    }}
    fire_deferred_events(false, false);
    reconcile_stale_touch_fingers();
    update_long_touch_ctrl();
}}

{fns}
{extra_helpers}

MAYBE_UNUSED static void sim_touch_down_btn(int x, int y, uint8_t button) {{
    fake_sdl_mouse_x = x;
    fake_sdl_mouse_y = y;
    SDL_MouseButtonEvent ev = {{
        .type = SDL_MOUSEBUTTONDOWN,
        .which = SDL_TOUCH_MOUSEID,
        .button = button,
        .state = SDL_PRESSED,
        .clicks = 1,
        .x = x,
        .y = y,
    }};
    handle_touch_mouse_button(&ev);
}}

MAYBE_UNUSED static void sim_touch_down(int x, int y) {{
    sim_touch_down_btn(x, y, SDL_BUTTON_LEFT);
}}

MAYBE_UNUSED static void sim_touch_move(int x, int y) {{
    fake_sdl_mouse_x = x;
    fake_sdl_mouse_y = y;
}}

MAYBE_UNUSED static void sim_touch_up_btn(int x, int y, uint8_t button) {{
    fake_sdl_mouse_x = x;
    fake_sdl_mouse_y = y;
    SDL_MouseButtonEvent ev = {{
        .type = SDL_MOUSEBUTTONUP,
        .which = SDL_TOUCH_MOUSEID,
        .button = button,
        .state = SDL_RELEASED,
        .clicks = 1,
        .x = x,
        .y = y,
    }};
    handle_touch_mouse_button(&ev);
}}

MAYBE_UNUSED static void sim_touch_up(int x, int y) {{
    sim_touch_up_btn(x, y, SDL_BUTTON_LEFT);
}}

MAYBE_UNUSED static void sim_finger_event(SDL_TouchID touch_id, SDL_FingerID finger_id,
                                          float x, float y, bool down) {{
    SDL_TouchFingerEvent tf = {{
        .type = down ? SDL_FINGERDOWN : SDL_FINGERUP,
        .timestamp = fake_ticks,
        .touchId = touch_id,
        .fingerId = finger_id,
        .x = x,
        .y = y,
        .dx = 0.0f,
        .dy = 0.0f,
        .pressure = down ? 1.0f : 0.0f,
    }};
    handle_touch_finger_event(&tf, down);
}}

MAYBE_UNUSED static void sim_pe_update(bool allow_press, int *out_x, int *out_y, bool *out_clicking) {{
    input_parts_poll_begin(allow_press);
    int x = 0, y = 0;
    mouse_get_pos(&x, &y);
    bool clicking = key_is_down(VK_LBUTTON) || key_is_down(VK_RBUTTON);
    input_notify_parts_poll(allow_press, clicking);
    if (out_x) *out_x = x;
    if (out_y) *out_y = y;
    if (out_clicking) *out_clicking = clicking;
}}

static void reset_test_state(void) {{
    key_clear_flag(false);
    nr_deferred_synthetic_mouse_events = 0;
    synthetic_mouse_hover_observed = false;
    synthetic_mouse_hover_tick = 0;
    synthetic_mouse_down_observed = false;
    synthetic_mouse_down_observed_tick = 0;
    synthetic_mouse_up_observed = true;
    synthetic_mouse_release_pos_observed = false;
    synthetic_mouse_release_pos_obs_count = 0;
    synthetic_mouse_release_queued_before_down_obs = false;
    synthetic_mouse_release_pos_tick = 0;
    synthetic_mouse_press_x = 0;
    synthetic_mouse_press_y = 0;
    has_synthetic_mouse_pos = false;
    touch_hover_cleared = TOUCH_HOVER_ACTIVE;
    pending_touch_hover_clear = TOUCH_HOVER_ACTIVE;
    touch_hover_cleared_before_gesture = TOUCH_HOVER_ACTIVE;
    touch_scroll_wheel_unobserved = false;
    synthetic_mouse_x = 0;
    synthetic_mouse_y = 0;
    synthetic_mouse_warped = false;
    synthetic_mouse_warp_raw_x = 0;
    synthetic_mouse_warp_raw_y = 0;
    has_last_touch_down_pos = false;
    last_parts_poll_timestamp = 0;
    in_parts_poll = false;
    gamepad_cursor_active = false;
    gamepad_cursor_visible = false;
    gamepad_cursor_norm_x = 0.5f;
    gamepad_cursor_norm_y = 0.5f;
    vpad_cursor_btn_down = false;
    clear_active_touch_fingers();
    fake_num_touch_fingers = 0;
    multi_touch_active = false;
    two_finger_tap_candidate = false;
    two_finger_scrolled = false;
    two_finger_tap_start_tick = 0;
    single_touch_down = false;
    single_touch_finger_id = 0;
    single_touch_start_x = 0.0f;
    single_touch_start_y = 0.0f;
    single_touch_down_tick = 0;
    movie_touch_hold_eligible = false;
    suppress_touch_until_release = false;
    movie_hold_token = 0;
    movie_early_release_hint = false;
    scroll_gesture_y = -1.0f;
    warp_calls = 0;
    fake_ticks += 2000;
}}

int main(void) {{
{body}
    return 0;
}}
"""


class TouchDragRegressionTests(unittest.TestCase):
    def test_focus_loss_and_background_cancel_deferred_and_held_touches(self) -> None:
        lifecycle = r"""
#include <string.h>
#define __ANDROID__
enum { SDL_WINDOWEVENT_EXPOSED, SDL_WINDOWEVENT_ENTER, SDL_WINDOWEVENT_LEAVE,
       SDL_WINDOWEVENT_RESTORED, SDL_WINDOWEVENT_FOCUS_GAINED,
       SDL_WINDOWEVENT_FOCUS_LOST, SDL_WINDOWEVENT_SIZE_CHANGED, SDL_APP_WILLENTERBACKGROUND };
typedef struct { struct { int event; } window; } SDL_Event;
static bool mouse_focus, keyboard_focus, pointer_focus_lost;
static bool black_edge_touch_active, black_edge_tap_pending;
static void gfx_trace_resume(const char *phase) { (void)phase; }
static void gfx_android_on_background(void) {}
static void gfx_android_on_foreground(void) {}
static void gfx_restore_window(void) {}
static void gfx_reset_frame_pacer(void) {}
static void gfx_swap(void) {}
static void gfx_update_screen_scale(void) {}
static bool gfx_android_consume_lifecycle_event(int type) { (void)type; return false; }
static void mixer_set_app_backgrounded(bool bg) { (void)bg; }
static void mixer_set_window_focus(bool focus) { (void)focus; }
static void mixer_retry_audio_device(void) {}
static void movie_on_background(bool bg) { (void)bg; }
static void savedata_flush_on_background(void) {}
static void reset_gamepad_transient_state(bool focus_lost) { assert(focus_lost); }
static void reset_movie_hold_state(void) { single_touch_down = false; }
""" + "\n".join(extract_function("src/input.c", name) for name in [
            "input_take_long_touch_click_cancel", "input_take_pointer_focus_loss", "rebuild_effective_keys",
            "reset_pointer_input", "reset_input_on_focus_loss",
            "on_app_will_enter_background", "handle_window_event",
        ]) + r"""
static void interrupt(bool background) {
    bool did_swap = false, returned_fg = false;
    SDL_Event e = { .window.event = SDL_WINDOWEVENT_FOCUS_LOST };
    multi_touch_active = true;
    two_finger_tap_candidate = true;
    two_finger_scrolled = true;
    synthetic_mouse_warped = true;
    black_edge_touch_active = true;
    black_edge_tap_pending = true;
    track_touch_finger_down(1, 1);
    if (background)
        on_app_will_enter_background(&returned_fg);
    else
        handle_window_event(&e, &did_swap, &returned_fg);
    assert(input_take_pointer_focus_loss() && !input_take_pointer_focus_loss());
    assert(nr_active_touch_fingers == 0 && !multi_touch_active);
    assert(!two_finger_tap_candidate && !two_finger_scrolled && !synthetic_mouse_warped);
    assert(!black_edge_touch_active && !black_edge_tap_pending);
    fake_ticks += 1000;
    e.window.event = SDL_WINDOWEVENT_FOCUS_GAINED;
    handle_window_event(&e, &did_swap, &returned_fg);
    handle_events();
    rebuild_effective_keys(fake_ticks);
}
"""
        compile_and_run(build_input_harness(r"""
    for (int bg = 0; bg <= 1; bg++) {
        reset_test_state();
        // Focus changes before the delayed DOWN becomes visible. The OS need not send UP.
        sim_touch_down(80, 90);
        assert(nr_deferred_synthetic_mouse_events == 1 && !key_is_down(VK_LBUTTON));
        interrupt(bg);
        assert(!key_is_down(VK_LBUTTON));
        assert(!nr_deferred_synthetic_mouse_events && !has_last_touch_down_pos);

        // A new tap still reaches Parts. Interrupted drags must not turn into click releases.
        bool clicking;
        sim_touch_down(400, 120);
        sim_pe_update(true, NULL, NULL, &clicking);
        assert(!clicking);
        sim_pe_update(true, NULL, NULL, &clicking);
        assert(clicking);
        uint64_t captured = touch_press_id;
        interrupt(bg);
        assert(!key_is_down(VK_LBUTTON));
        assert(captured && input_take_long_touch_click_cancel() == captured);
        assert(!input_take_long_touch_click_cancel());

        sim_touch_down_btn(200, 100, SDL_BUTTON_RIGHT);
        fake_ticks += 100;
        handle_events();
        assert(key_is_down(VK_RBUTTON));
        interrupt(bg);
        assert(!key_is_down(VK_RBUTTON));
    }
""", extra_helpers=lifecycle))

    def test_parts_focus_loss_cancels_captures_without_click_or_swipe_replay(self) -> None:
        # Run the Parts input loop against two hit regions. Record messages before
        # game scripts see them, including button events sent to the whole screen.
        helpers = r"""
#include <string.h>
#include <stdarg.h>
static bool pointer_focus_lost;
static void reset_gamepad_transient_state(bool focus_lost) { assert(focus_lost); }
static void reset_movie_hold_state(void) { single_touch_down = false; }

typedef SDL_Point Point;
typedef struct { float x, y; } SDL_FPoint;
struct parts {
    int no, controller_no, linked_from, delegate_index, component_type, swipe_type, hover_time;
    bool enable_input, is_hovered, clickable, draggable, pass_cursor, wheelable;
    struct { SDL_FPoint pos; } local;
    struct { bool enabled, checked; } *widget;
    struct { int pressed; } *scrollbar;
};
static struct parts targets[] = {
    { .no=1, .enable_input=true, .clickable=true, .swipe_type=1, .linked_from=-1 },
    { .no=2, .enable_input=true, .clickable=true, .linked_from=-1 },
};
#define PARTS_LIST_FOREACH_REVERSE(p) for (int i=1; i>=0 && ((p)=&targets[i]); --i)
static struct parts *parts_try_get(int no) { return no == 1 || no == 2 ? &targets[no-1] : NULL; }
static struct parts *find_swipe_target(Point pos) { return pos.x < 300 ? &targets[0] : NULL; }
static bool parts_hittest(struct parts *p, int state, Point pos) {
    (void)state;
    return p->no == (pos.x < 300 ? 1 : 2);
}
static struct { int version; } game = {14}, *ain = &game;
static struct { int active, overlay_id, nr_controllers, ids[1]; } ctrl_stack;
static bool parts_v2 = true, game_dohnadohna = false, game_rance10 = false;
static bool parts_began_click, parts_input_enabled = true;
struct string { int size; };
enum { VK_BACK=8, PARTS_STATE_DEFAULT, PARTS_STATE_HOVERED, PARTS_STATE_CLICKED };
enum { PARTS_MSG_MOUSE_ENTER, PARTS_MSG_MOUSE_ON, PARTS_MSG_MOUSE_LEAVE,
       PARTS_MSG_MOUSE_MOVE, PARTS_MSG_MOUSE_CLICK, PARTS_MSG_MOUSE_WHEEL,
       PARTS_MSG_KEY_DOWN, PARTS_MSG_KEY_PRESS, PARTS_MSG_KEY_TRIGGER, PARTS_MSG_KEY_UP,
       PARTS_MSG_SWIPE_BEGIN, PARTS_MSG_SWIPING, PARTS_MSG_SWIPE_END,
       PARTS_MSG_DRAG_BEGIN, PARTS_MSG_DRAGGING, PARTS_MSG_DRAG_END,
       PARTS_MSG_DROPPED, PARTS_MSG_DROP_LEAVE, PARTS_MSG_DROP_ENTER, PARTS_MSG_DROP_ON, MSG_COUNT };
static int events[3][MSG_COUNT], key_ups[VK_NR_KEYCODES];
static void parts_msg_push(struct parts *p, int msg, const char *fmt, ...) {
    events[p ? p->no : 0][msg]++;
    if (msg == PARTS_MSG_DRAG_END) {
        assert(p == &targets[1] && !strcmp(fmt, "ii"));
        va_list ap;
        va_start(ap, fmt);
        assert(va_arg(ap, int) == VK_LBUTTON);
        assert(va_arg(ap, int) == 1); // AIN 14 drag ended without dropping.
        va_end(ap);
        assert(events[1][PARTS_MSG_DROP_LEAVE] == 1);
    }
    if (!p && msg == PARTS_MSG_KEY_UP) {
        va_list ap;
        va_start(ap, fmt);
        key_ups[va_arg(ap, int)]++;
        va_end(ap);
    }
}
#define parts_is_visible(p) true
#define parts_list_ensure_sorted(list) ((void)0)
#define parts_needs_mouse_hittest(p) true
#define text_box_can_edit(p) false
#define text_box_set_focus(p) ((void)0)
#define text_box_update_focus() ((void)0)
#define parts_update_focus(id) ((void)0)
#define parts_clear_focus(id) ((void)0)
#define parts_set_state(p,state) ((void)0)
#define parts_engine_dirty() ((void)0)
#define parts_dirty(p) ((void)0)
#define parts_play_sound(p,state) ((void)0)
#define parts_widget_check(p,on) ((void)0)
#define parts_scrollbar_input(...) ((void)0)
#define parts_input_reset_part(p) ((void)0)
#define parts_set_posf(p,point) ((p)->local.pos = (point))
#define PE_SetFocus(id) ((void)0)
#define kiwi_play_system_sound(sound) ((void)0)
#define mouse_get_wheel(f,b) (*(f) = *(b) = 0)
#define PARTS_CONTROLLER_SYSTEM_OVERLAY 10000
static struct { uint32_t ui_transition_gen; } parts_ctx_stub = { 0 }, *parts_current = &parts_ctx_stub;
"""
        helpers += "\n".join(extract_function("src/input.c", name) for name in [
            "input_get_touch_press_id", "input_take_long_touch_click_cancel",
            "input_take_pointer_focus_loss", "reset_pointer_input", "reset_input_on_focus_loss",
        ])
        parts_src = (ROOT / "src/parts/input.c").read_text(encoding="utf-8")
        # Reuse the actual pointer state declarations, key repeat and reset functions.
        helpers += "\n" + parts_src[parts_src.index("static Point parts_prev_pos"):
                                  parts_src.index("static struct parts *text_box_focus")]
        helpers += "\n".join(extract_function("src/parts/input.c", name) for name in [
            "drag_state_reset", "swipe_state_reset", "PE_Parts_StopSwipe",
            "parts_update_mouse", "update_drop_target", "notify_drag_end",
            "update_touch_click_capture", "parts_current_ui_transition_gen",
            "parts_current_controller_id", "parts_check_touch_hover_transition",
            "PE_UpdateInputState",
        ])
        compile_and_run(build_input_harness(r"""
    reset_test_state();
    parts_began_click = true;
    // Physical mouse presses have no touch ID. No stale release may synthesize a click.
    key_state[VK_LBUTTON] = key_state[VK_MBUTTON] = key_state[VK_RBUTTON] = true;
    fake_sdl_mouse_x = 100;
    PE_UpdateInputState(16);
    assert(prev_clicking && prev_mclicking && prev_rclicking && !click_touch_press_id);
    assert(click_down_parts == 1);
    reset_input_on_focus_loss();
    PE_UpdateInputState(16);
    assert(!prev_clicking && !prev_mclicking && !prev_rclicking);
    assert(!whole_lclick_down && !whole_mclick_down && !whole_rclick_down);
    assert(key_ups[VK_LBUTTON] == 1 && key_ups[VK_MBUTTON] == 1 && key_ups[VK_RBUTTON] == 1);
    assert(events[1][PARTS_MSG_KEY_UP] == 1 && !events[1][PARTS_MSG_MOUSE_CLICK]);
    assert(!events[0][PARTS_MSG_MOUSE_CLICK] && !click_down_parts && !drag_parts);

    // Start an actual touch swipe. Losing focus must end it even if the next
    // poll already sees a new DOWN, without another SWIPING or inertia step.
    sim_touch_down(110, 80);
    PE_UpdateInputState(16);
    PE_UpdateInputState(16);
    sim_touch_move(165, 80);
    PE_UpdateInputState(16);
    assert(is_swiping && swipe_parts == &targets[0] && click_touch_press_id);
    int moves = events[1][PARTS_MSG_SWIPING];
    reset_input_on_focus_loss();
    has_synthetic_mouse_pos = false;
    fake_sdl_mouse_x = 550;
    key_state[VK_LBUTTON] = true;
    PE_UpdateInputState(16);
    assert(events[1][PARTS_MSG_SWIPE_END] == 1 && events[1][PARTS_MSG_SWIPING] == moves);
    assert(!is_swiping && !swipe_inertia && !swipe_parts && !swipe_candidate);
    assert(!is_dragging && drag_parts == &targets[1] && click_down_parts == 2);
    assert(!events[0][PARTS_MSG_MOUSE_CLICK]);

    // The new target still receives a normal click and only one swipe end was sent.
    key_state[VK_LBUTTON] = false;
    PE_UpdateInputState(16);
    assert(events[2][PARTS_MSG_MOUSE_CLICK] == 1 && events[0][PARTS_MSG_MOUSE_CLICK] == 1);
    assert(!events[1][PARTS_MSG_MOUSE_CLICK] && events[1][PARTS_MSG_SWIPE_END] == 1);

    // Interrupt a drag on the non-swipe target. No drop, click, or stale movement.
    sim_touch_down(550, 80);
    PE_UpdateInputState(16);
    PE_UpdateInputState(16);
    sim_touch_move(610, 80);
    PE_UpdateInputState(16);
    assert(is_dragging && drag_parts == &targets[1] && click_touch_press_id);
    sim_touch_move(180, 80);
    PE_UpdateInputState(16);
    assert(drop_target == &targets[0] && events[1][PARTS_MSG_DROP_ENTER] == 1);
    int drag_moves = events[2][PARTS_MSG_DRAGGING];
    reset_input_on_focus_loss();
    PE_UpdateInputState(16);
    assert(!is_dragging && !drag_parts && !click_down_parts);
    assert(events[2][PARTS_MSG_MOUSE_CLICK] == 1 && events[0][PARTS_MSG_MOUSE_CLICK] == 1);
    sim_touch_down(120, 80);
    PE_UpdateInputState(16);
    PE_UpdateInputState(16);
    assert(drag_parts == &targets[0] && click_down_parts == 1);
    assert(events[2][PARTS_MSG_DRAGGING] == drag_moves);
    assert(events[2][PARTS_MSG_DRAG_END] == 1);
    assert(events[1][PARTS_MSG_DROP_LEAVE] == 1 && !events[1][PARTS_MSG_DROPPED]);
""", extra_helpers=helpers))

    def test_rance9_party_drag_tracks_pointer_with_pe_update_without_begin_input(self) -> None:
        c_code = build_input_harness("""
    reset_test_state();

    // Idle frames with PE_Update(allow_press=false), matching Rance 9 T_Party.
    for (int i = 0; i < 3; i++) {
        fake_ticks += 16;
        sim_pe_update(false, NULL, NULL, NULL);
        (void)key_is_down(VK_LBUTTON);
    }

    sim_touch_down(300, 500);
    bool pressed = false;
    for (int f = 0; f < 6; f++) {
        fake_ticks += 16;
        sim_pe_update(false, NULL, NULL, NULL);
        if (key_is_down(VK_LBUTTON)) {
            pressed = true;
            break;
        }
    }
    assert(pressed);

    // T_DragMouse@start reads mouse_get_pos without calling mouse_set_pos.
    int sx = 0, sy = 0;
    mouse_get_pos(&sx, &sy);
    assert(sx == 300 && sy == 500);

    // Drag across multiple frames while finger stays down.
    const int pts[3][2] = { {450, 420}, {600, 350}, {700, 300} };
    for (int i = 0; i < 3; i++) {
        fake_ticks += 16;
        sim_touch_move(pts[i][0], pts[i][1]);
        sim_pe_update(false, NULL, NULL, NULL);
        int mx = 0, my = 0;
        mouse_get_pos(&mx, &my);
        assert(key_is_down(VK_LBUTTON));
        assert(mx == pts[i][0] && my == pts[i][1]);
    }

    sim_touch_up(700, 300);
    bool released = false;
    for (int f = 0; f < 25; f++) {
        fake_ticks += 16;
        sim_pe_update(false, NULL, NULL, NULL);
        if (!key_is_down(VK_LBUTTON)) {
            released = true;
            break;
        }
    }
    assert(released);
""")
        compile_and_run(c_code)

    def test_rance9_quick_drag_and_sub50ms_swipe_expose_drop_coords_while_pressed(self) -> None:
        c_code = build_input_harness("""
    // Case A: Final move + lift arrive together between frames during an active drag.
    reset_test_state();
    sim_touch_down(300, 500);
    for (int f = 0; f < 6; f++) {
        fake_ticks += 16;
        sim_pe_update(false, NULL, NULL, NULL);
        if (key_is_down(VK_LBUTTON))
            break;
    }
    assert(key_is_down(VK_LBUTTON));

    fake_ticks += 16;
    sim_touch_move(520, 380);
    sim_pe_update(false, NULL, NULL, NULL);
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx == 520 && my == 380);
    (void)key_is_down(VK_LBUTTON);

    fake_ticks += 16;
    sim_touch_move(700, 300);
    sim_touch_up(700, 300);
    sim_pe_update(false, NULL, NULL, NULL);
    // While still pressed on the drag frame before fallback release pops, coordinates reach (700, 300).
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 700 && my == 300);
    fake_ticks += 260;
    sim_pe_update(false, NULL, NULL, NULL);
    assert(!key_is_down(VK_LBUTTON));

    // Case B: Ultra-fast <50ms swipe + lift before deferred PRESSED fires.
    reset_test_state();
    sim_touch_down(300, 500);
    fake_ticks += 20;
    sim_touch_move(700, 300);
    sim_touch_up(700, 300);
    sim_pe_update(false, NULL, NULL, NULL);
    assert(!key_is_down(VK_LBUTTON));

    fake_ticks += 40;
    sim_pe_update(false, NULL, NULL, NULL);
    assert(key_is_down(VK_LBUTTON));
    mouse_get_pos(&mx, &my);
    assert(mx == 700 && my == 300);
    fake_ticks += 260;
    sim_pe_update(false, NULL, NULL, NULL);
    assert(!key_is_down(VK_LBUTTON));
""")
        compile_and_run(c_code)

    def test_non_parts_loop_without_pe_update_tracks_drag_and_fast_lift(self) -> None:
        c_code = build_input_harness("""
    reset_test_state();
    sim_touch_down(200, 400);
    fake_ticks += 60;
    handle_events();
    assert(key_is_down(VK_LBUTTON));

    fake_ticks += 16;
    sim_touch_move(500, 250);
    handle_events();
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 500 && my == 250);

    // Final move + lift in fallback delay window (<250ms): pos still updates while held.
    fake_ticks += 16;
    sim_touch_move(640, 220);
    sim_touch_up(640, 220);
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 640 && my == 220);

    fake_ticks += 260;
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
""")
        compile_and_run(c_code)

    def test_parts_engine_begin_input_quick_tap_and_drag_preserved(self) -> None:
        c_code = build_input_harness("""
    // Quick <50ms tap with BeginInput=true must deliver hover -> press -> release across 3 frames.
    reset_test_state();
    sim_touch_down(400, 300);
    fake_ticks += 16;
    sim_touch_up(404, 302); // snaps back to (400, 300)

    int x1 = 0, y1 = 0;
    bool c1 = false;
    sim_pe_update(true, &x1, &y1, &c1);
    assert(!c1 && x1 == 400 && y1 == 300);

    int x2 = 0, y2 = 0;
    bool c2 = false;
    fake_ticks += 16;
    sim_pe_update(true, &x2, &y2, &c2);
    assert(c2 && x2 == 400 && y2 == 300);

    bool c3 = true;
    fake_ticks += 16;
    sim_pe_update(true, NULL, NULL, &c3);
    assert(!c3);

    // Touch drag with BeginInput=true also tracks finger motion while held.
    reset_test_state();
    sim_touch_down(150, 180);
    fake_ticks += 16;
    sim_pe_update(true, &x1, &y1, &c1);
    assert(!c1 && x1 == 150 && y1 == 180);
    fake_ticks += 16;
    sim_pe_update(true, &x2, &y2, &c2);
    assert(c2);
    fake_ticks += 16;
    sim_touch_move(510, 420);
    sim_pe_update(true, &x2, &y2, &c2);
    assert(c2 && x2 == 510 && y2 == 420);
    sim_touch_up(510, 420);
    fake_ticks += 16;
    sim_pe_update(true, &x2, &y2, &c2);
    assert(!c2);
""")
        compile_and_run(c_code)

    def test_parts_input_disabled_releases_observed_touches_promptly(self) -> None:
        c_code = build_input_harness("""
    const uint8_t buttons[] = { SDL_BUTTON_LEFT, SDL_BUTTON_RIGHT };
    const enum sact_keycode keys[] = { VK_LBUTTON, VK_RBUTTON };
    for (int b = 0; b < 2; b++) {
        for (int moved = 0; moved < 2; moved++) {
            reset_test_state();
            sim_touch_down_btn(300, 500, buttons[b]);
            fake_ticks += 16;
            sim_pe_update(true, NULL, NULL, NULL); // hover
            fake_ticks += 16;
            sim_pe_update(true, NULL, NULL, NULL); // observed press
            assert(key_is_down(keys[b]));
            assert(synthetic_mouse_down_observed);

            // EndInput disables new presses, not release of this observed press.
            int drop_x = moved ? 700 : 300;
            int drop_y = moved ? 300 : 500;
            sim_touch_up_btn(drop_x, drop_y, buttons[b]);
            uint32_t lifted_at = fake_ticks;
            fake_ticks += 16;
            int x = 0, y = 0;
            sim_pe_update(false, &x, &y, NULL);
            assert(x == drop_x && y == drop_y);
            if (moved) {
                // Preserve one pressed frame at the final drag coordinates.
                assert(key_is_down(keys[b]));
                fake_ticks += 16;
                sim_pe_update(false, &x, &y, NULL);
            }
            assert(!key_is_down(keys[b]));
            assert(nr_deferred_synthetic_mouse_events == 0);
            assert(fake_ticks - lifted_at <= 32);
            assert(fake_ticks - last_parts_poll_timestamp < 500);

            // A queued new touch must still not become pressed while disabled.
            sim_touch_down_btn(120, 180, buttons[b]);
            for (int f = 0; f < 4; f++) {
                fake_ticks += 16;
                sim_pe_update(false, NULL, NULL, NULL);
                assert(!key_is_down(keys[b]));
                assert(nr_deferred_synthetic_mouse_events == 1);
            }
            // Re-enabling still follows hover -> press, with no stale release.
            sim_pe_update(true, NULL, NULL, NULL);
            assert(!key_is_down(keys[b]));
            fake_ticks += 16;
            sim_pe_update(true, NULL, NULL, NULL);
            assert(key_is_down(keys[b]));
        }
    }
""")
        compile_and_run(c_code)

    def test_parts_input_disabled_does_not_release_an_unobserved_press(self) -> None:
        c_code = build_input_harness("""
    reset_test_state();
    sim_touch_down(300, 500);
    fake_ticks += 16;
    sim_pe_update(true, NULL, NULL, NULL); // hover
    fake_ticks += 16;
    input_parts_poll_begin(true); // press delivered, not yet observed by caller
    assert(key_state[VK_LBUTTON]);
    assert(!synthetic_mouse_down_observed);
    input_notify_parts_poll(false, true);
    sim_touch_up(300, 500);
    for (int f = 0; f < 3; f++) {
        fake_ticks += 16;
        sim_pe_update(false, NULL, NULL, NULL);
        assert(key_state[VK_LBUTTON]);
        assert(!synthetic_mouse_down_observed);
        assert(nr_deferred_synthetic_mouse_events == 1);
    }
    // An enabled poll observes the press before the next poll releases it.
    sim_pe_update(true, NULL, NULL, NULL);
    assert(synthetic_mouse_down_observed);
    fake_ticks += 16;
    sim_pe_update(false, NULL, NULL, NULL);
    assert(!key_state[VK_LBUTTON]);
    assert(nr_deferred_synthetic_mouse_events == 0);
""")
        compile_and_run(c_code)

    def test_rbutton_drag_and_multitouch_cancel_reset(self) -> None:
        c_code = build_input_harness("""
    reset_test_state();
    sim_touch_down_btn(320, 240, SDL_BUTTON_RIGHT);
    fake_ticks += 60;
    sim_pe_update(false, NULL, NULL, NULL);
    assert(key_is_down(VK_RBUTTON));

    fake_ticks += 16;
    sim_touch_move(480, 360);
    sim_pe_update(false, NULL, NULL, NULL);
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_RBUTTON));
    assert(mx == 480 && my == 360);

    // Simulate multi-touch gesture cancelling active synthetic touch state.
    key_state[VK_LBUTTON] = false;
    key_state[VK_RBUTTON] = false;
    nr_deferred_synthetic_mouse_events = 0;
    synthetic_mouse_hover_observed = false;
    synthetic_mouse_down_observed = false;
    synthetic_mouse_up_observed = true;
    has_last_touch_down_pos = false;

    // Subsequent single-finger drag starts cleanly with fresh observation.
    sim_touch_down(100, 120);
    fake_ticks += 60;
    sim_pe_update(false, NULL, NULL, NULL);
    assert(key_is_down(VK_LBUTTON));
    fake_ticks += 16;
    sim_touch_move(260, 290);
    sim_pe_update(false, NULL, NULL, NULL);
    mouse_get_pos(&mx, &my);
    assert(mx == 260 && my == 290);
""")
        compile_and_run(c_code)

    def test_touch_drag_immediately_after_two_finger_tap_and_scroll(self) -> None:
        c_code = build_input_harness("""
    // Case 1: 2-finger tap (right-click) followed immediately by a single-finger drag,
    // including the same-frame race where SDL_GetNumTouchFingers() already sees the
    // next finger while SDL_FINGERUP is processed and SDL_MOUSEBUTTONDOWN arrives
    // before SDL_FINGERDOWN (SDL2's Android event order).
    reset_test_state();
    fake_num_touch_fingers = 1;
    sim_touch_down(400, 300);
    sim_finger_event(1, 101, 400.0f / 1280.0f, 300.0f / 720.0f, true);
    assert(nr_active_touch_fingers == 1 && !multi_touch_active);

    fake_ticks += 10;
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 102, 500.0f / 1280.0f, 320.0f / 720.0f, true);
    assert(nr_active_touch_fingers == 2);
    assert(multi_touch_active);
    assert(two_finger_tap_candidate && !two_finger_scrolled);
    assert(nr_deferred_synthetic_mouse_events == 0);
    assert(!key_is_down(VK_LBUTTON));

    fake_ticks += 40;
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 101, 400.0f / 1280.0f, 300.0f / 720.0f, false);
    assert(nr_active_touch_fingers == 1 && multi_touch_active);

    // Same-frame race: finger 103 is already touching down in SDL's live touch table,
    // so SDL_GetNumTouchFingers(1) returns 1 when finger 102's FINGERUP is processed.
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 102, 500.0f / 1280.0f, 320.0f / 720.0f, false);
    assert(nr_active_touch_fingers == 0);
    assert(!multi_touch_active);
    assert(nr_deferred_synthetic_mouse_events == 2);
    assert(deferred_synthetic_mouse_events[0].button == SDL_BUTTON_RIGHT);
    assert(deferred_synthetic_mouse_events[0].state == SDL_PRESSED);
    assert(deferred_synthetic_mouse_events[1].button == SDL_BUTTON_RIGHT);
    assert(deferred_synthetic_mouse_events[1].state == SDL_RELEASED);

    // Next single-finger drag starts in the very same frame, with SDL_MOUSEBUTTONDOWN
    // arriving before SDL_FINGERDOWN.
    sim_touch_down(220, 480);
    assert(nr_deferred_synthetic_mouse_events == 3);
    sim_finger_event(1, 103, 220.0f / 1280.0f, 480.0f / 720.0f, true);
    assert(nr_active_touch_fingers == 1 && !multi_touch_active);

    bool saw_rbutton_down = false;
    bool saw_rbutton_up = false;
    bool saw_lbutton_down = false;
    int start_x = -1, start_y = -1;
    for (int f = 0; f < 25; f++) {
        fake_ticks += 16;
        handle_events();
        int mx = 0, my = 0;
        mouse_get_pos(&mx, &my);
        if (key_is_down(VK_RBUTTON)) {
            saw_rbutton_down = true;
        } else if (saw_rbutton_down && !saw_rbutton_up) {
            saw_rbutton_up = true;
        }
        if (key_is_down(VK_LBUTTON)) {
            saw_lbutton_down = true;
            start_x = mx;
            start_y = my;
            break;
        }
    }
    assert(saw_rbutton_down && saw_rbutton_up && saw_lbutton_down);
    assert(start_x == 220 && start_y == 480);

    // Drag tracks pointer cleanly and releases promptly.
    const int tap_drag_pts[2][2] = { {420, 390}, {690, 250} };
    for (int i = 0; i < 2; i++) {
        fake_ticks += 16;
        sim_touch_move(tap_drag_pts[i][0], tap_drag_pts[i][1]);
        handle_events();
        int mx = 0, my = 0;
        mouse_get_pos(&mx, &my);
        assert(key_is_down(VK_LBUTTON));
        assert(mx == tap_drag_pts[i][0] && my == tap_drag_pts[i][1]);
    }
    fake_ticks += 32;
    fake_num_touch_fingers = 0;
    sim_touch_up(690, 250);
    sim_finger_event(1, 103, 690.0f / 1280.0f, 250.0f / 720.0f, false);
    assert(nr_active_touch_fingers == 0);
    uint32_t tap_lift_tick = fake_ticks;
    bool released = false;
    for (int f = 0; f < 5; f++) {
        fake_ticks += 16;
        handle_events();
        int mx = 0, my = 0;
        mouse_get_pos(&mx, &my);
        if (!key_is_down(VK_LBUTTON)) {
            released = true;
            break;
        }
    }
    assert(released);
    assert(fake_ticks - tap_lift_tick <= 48);

    // Case 2: 2-finger scroll followed immediately by a single-finger drag under the
    // same-frame SDL_GetNumTouchFingers race (and MOUSEBUTTONDOWN before FINGERDOWN).
    reset_test_state();
    fake_num_touch_fingers = 1;
    sim_touch_down(360, 360);
    sim_finger_event(1, 201, 360.0f / 1280.0f, 360.0f / 720.0f, true);
    fake_ticks += 10;
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 202, 460.0f / 1280.0f, 360.0f / 720.0f, true);
    assert(multi_touch_active);

    // SDL_MULTIGESTURE marks two-finger scroll and cancels right-click tap candidate.
    two_finger_scrolled = true;
    two_finger_tap_candidate = false;

    fake_ticks += 40;
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 201, 360.0f / 1280.0f, 300.0f / 720.0f, false);
    assert(nr_active_touch_fingers == 1 && multi_touch_active);

    // Same-frame race: next single finger 203 is already in SDL's live touch table.
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 202, 460.0f / 1280.0f, 300.0f / 720.0f, false);
    assert(nr_active_touch_fingers == 0);
    assert(!multi_touch_active);
    assert(nr_deferred_synthetic_mouse_events == 0);

    // MOUSEBUTTONDOWN arrives before FINGERDOWN for finger 203.
    sim_touch_down(300, 500);
    assert(nr_deferred_synthetic_mouse_events == 1);
    sim_finger_event(1, 203, 300.0f / 1280.0f, 500.0f / 720.0f, true);
    assert(nr_active_touch_fingers == 1 && !multi_touch_active);

    // Frame 1 observes hover, Frame 2 fires press (no spurious RBUTTON).
    fake_ticks += 16;
    handle_events();
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx == 300 && my == 500);
    assert(!key_is_down(VK_RBUTTON));
    assert(!key_is_down(VK_LBUTTON));

    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(!key_is_down(VK_RBUTTON));
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 300 && my == 500);

    fake_ticks += 16;
    sim_touch_move(640, 240);
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 640 && my == 240);

    fake_ticks += 40;
    fake_num_touch_fingers = 0;
    sim_touch_up(640, 240);
    sim_finger_event(1, 203, 640.0f / 1280.0f, 240.0f / 720.0f, false);
    assert(nr_active_touch_fingers == 0);
    uint32_t scroll_lift_tick = fake_ticks;
    released = false;
    for (int f = 0; f < 5; f++) {
        fake_ticks += 16;
        handle_events();
        mouse_get_pos(&mx, &my);
        if (!key_is_down(VK_LBUTTON)) {
            released = true;
            break;
        }
    }
    assert(released);
    assert(fake_ticks - scroll_lift_tick <= 48);

    // Case 3: Dropped FINGERUP recovery when SDL_GetNumTouchFingers(touch_id) == 0.
    reset_test_state();
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 301, 0.2f, 0.2f, true);
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 302, 0.4f, 0.2f, true);
    assert(nr_active_touch_fingers == 2 && multi_touch_active);
    // Suppose FINGERUP for 301 was dropped by the OS; 302 lifts with 0 live fingers.
    fake_num_touch_fingers = 0;
    two_finger_scrolled = true;
    two_finger_tap_candidate = false;
    sim_finger_event(1, 302, 0.4f, 0.2f, false);
    assert(nr_active_touch_fingers == 0);
    assert(!multi_touch_active);
    // Subsequent drag starts cleanly.
    fake_num_touch_fingers = 1;
    sim_touch_down(180, 220);
    sim_finger_event(1, 303, 180.0f / 1280.0f, 220.0f / 720.0f, true);
    assert(nr_deferred_synthetic_mouse_events == 1 && !multi_touch_active);
""")
        compile_and_run(c_code)

    def test_sengoku_rance_check_select_and_drag_busho_loops(self) -> None:
        c_code = build_input_harness("""
    // Simulates Sengoku Rance's exact non-Parts polling structure:
    // - tagMapControl@checkSelect: each frame calls handle_events(), mouse_get_pos(),
    //   then checks key_is_down(VK_LBUTTON) to enter tagSansenList@dragBusho.
    // - tagSansenList@dragBusho: reads initial mouse_get_pos() (1st read), then loops
    //   while (key_is_down(VK_LBUTTON)) calling UpdateView (handle_events, +16ms)
    //   and 2nd mouse_get_pos() to update the dragged busho & drop target.

    // Case 1: Normal formation drag.
    reset_test_state();
    for (int i = 0; i < 2; i++) {
        fake_ticks += 16;
        handle_events();
        int ix = 0, iy = 0;
        mouse_get_pos(&ix, &iy);
        assert(!key_is_down(VK_LBUTTON));
    }

    sim_touch_down(260, 520);
    uint32_t down1_tick = fake_ticks;
    int sel_x = -1, sel_y = -1;
    bool entered = false;
    for (int f = 0; f < 4; f++) {
        fake_ticks += 16;
        handle_events();
        mouse_get_pos(&sel_x, &sel_y);
        if (key_is_down(VK_LBUTTON)) {
            entered = true;
            break;
        }
    }
    assert(entered);
    assert(sel_x == 260 && sel_y == 520);
    assert(fake_ticks - down1_tick <= 32);

    int grab_x = -1, grab_y = -1;
    mouse_get_pos(&grab_x, &grab_y); // 1st mouse_get_pos on entering dragBusho
    assert(grab_x == 260 && grab_y == 520);

    const int drag1_pts[4][2] = { {340, 470}, {460, 390}, {600, 310}, {720, 260} };
    for (int i = 0; i < 4; i++) {
        assert(key_is_down(VK_LBUTTON));
        sim_touch_move(drag1_pts[i][0], drag1_pts[i][1]);
        fake_ticks += 16;
        handle_events();
        assert(key_is_down(VK_LBUTTON));
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy);
        assert(cx == drag1_pts[i][0] && cy == drag1_pts[i][1]);
    }

    // Final move + lift arrive between frames, right before dragBusho's UpdateView.
    sim_touch_move(760, 240);
    sim_touch_up(760, 240);
    uint32_t lift1_tick = fake_ticks;
    int last_x = -1, last_y = -1;
    bool saw_drop_while_pressed = false;
    int post_lift_iters = 0;
    while (key_is_down(VK_LBUTTON)) {
        fake_ticks += 16;
        handle_events();
        bool still_down = key_is_down(VK_LBUTTON);
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy);
        if (still_down && cx == 760 && cy == 240)
            saw_drop_while_pressed = true;
        last_x = cx;
        last_y = cy;
        post_lift_iters++;
        assert(post_lift_iters < 10);
    }
    assert(saw_drop_while_pressed);
    assert(last_x == 760 && last_y == 240);
    assert(fake_ticks - lift1_tick <= 48);

    // Case 2: Rapid consecutive drags (<100ms apart), including an overlapping third
    // drag starting only 24ms after Drag 2's lift while Drag 2's release is draining.
    fake_ticks += 16; // 48ms total since lift1_tick (<100ms!)
    assert(fake_ticks - lift1_tick < 100);
    sim_touch_down(180, 580);
    entered = false;
    for (int f = 0; f < 4; f++) {
        fake_ticks += 16;
        handle_events();
        mouse_get_pos(&sel_x, &sel_y);
        if (key_is_down(VK_LBUTTON)) {
            entered = true;
            break;
        }
    }
    assert(entered && sel_x == 180 && sel_y == 580);
    mouse_get_pos(&grab_x, &grab_y);
    assert(grab_x == 180 && grab_y == 580);

    const int drag2_pts[4][2] = { {240, 520}, {320, 450}, {420, 360}, {480, 310} };
    for (int i = 0; i < 4; i++) {
        assert(key_is_down(VK_LBUTTON));
        sim_touch_move(drag2_pts[i][0], drag2_pts[i][1]);
        fake_ticks += 16;
        handle_events();
        assert(key_is_down(VK_LBUTTON));
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy);
        assert(cx == drag2_pts[i][0] && cy == drag2_pts[i][1]);
    }

    sim_touch_move(520, 280);
    sim_touch_up(520, 280);
    uint32_t lift2_tick = fake_ticks;
    // Frame 1 after Drag 2 lift: dragBusho observes drop coords (520, 280) while pressed.
    assert(key_is_down(VK_LBUTTON));
    fake_ticks += 16;
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    int d2x = 0, d2y = 0;
    mouse_get_pos(&d2x, &d2y);
    assert(d2x == 520 && d2y == 280);

    // Drag 3 starts only 24ms after Drag 2's lift while Drag 2's release is still queued.
    fake_ticks += 8;
    assert(fake_ticks - lift2_tick == 24);
    sim_touch_down(620, 540);
    assert(nr_deferred_synthetic_mouse_events == 2);

    // Next 8ms completes the 16ms frame: Drag 2's release pops and dragBusho exits.
    fake_ticks += 8;
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
    assert(fake_ticks - lift2_tick == 32);

    // checkSelect picks up Drag 3 cleanly at (620, 540) without Drag 2 contamination.
    entered = false;
    for (int f = 0; f < 4; f++) {
        fake_ticks += 16;
        handle_events();
        mouse_get_pos(&sel_x, &sel_y);
        if (key_is_down(VK_LBUTTON)) {
            entered = true;
            break;
        }
    }
    assert(entered && sel_x == 620 && sel_y == 540);
    mouse_get_pos(&grab_x, &grab_y);
    assert(grab_x == 620 && grab_y == 540);

    for (int i = 0; i < 4; i++) {
        assert(key_is_down(VK_LBUTTON));
        int tx = 620 - (i + 1) * 80;
        int ty = 540 - (i + 1) * 70;
        sim_touch_move(tx, ty);
        fake_ticks += 16;
        handle_events();
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy);
        assert(key_is_down(VK_LBUTTON));
        assert(cx == tx && cy == ty);
    }
    sim_touch_move(290, 220);
    sim_touch_up(290, 220);
    uint32_t lift3_tick = fake_ticks;
    saw_drop_while_pressed = false;
    post_lift_iters = 0;
    while (key_is_down(VK_LBUTTON)) {
        fake_ticks += 16;
        handle_events();
        bool still_down = key_is_down(VK_LBUTTON);
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy);
        if (still_down && cx == 290 && cy == 220)
            saw_drop_while_pressed = true;
        post_lift_iters++;
        assert(post_lift_iters < 10);
    }
    assert(saw_drop_while_pressed);
    assert(fake_ticks - lift3_tick <= 48);

    // Case 3A: Sub-50ms quick flick (20ms touch duration, lift after hover frame
    // before deferred PRESS fires). Verify dragBusho's 1st mouse_get_pos at entry
    // AND 2nd mouse_get_pos inside while(key_is_down) both see drop coords (740, 260)
    // while VK_LBUTTON remains pressed before release.
    reset_test_state();
    sim_touch_down(300, 500);
    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&sel_x, &sel_y);
    assert(sel_x == 300 && sel_y == 500);
    assert(!key_is_down(VK_LBUTTON));

    fake_ticks += 4; // 20ms total touch duration (<50ms)
    sim_touch_move(740, 260);
    sim_touch_up(740, 260);

    fake_ticks += 12; // next 16ms frame
    handle_events();
    mouse_get_pos(&sel_x, &sel_y);
    assert(sel_x == 300 && sel_y == 500); // checkSelect hits busho at start coords
    assert(key_is_down(VK_LBUTTON));      // enters dragBusho
    uint32_t flick_press_tick = fake_ticks;

    // 1st mouse_get_pos on entering dragBusho observes drop coords, but because RELEASE was
    // queued before down was observed on a drag, it waits for the 2nd observation inside the loop.
    mouse_get_pos(&grab_x, &grab_y);
    assert(grab_x == 740 && grab_y == 260);
    assert(!synthetic_mouse_release_pos_observed);
    assert(synthetic_mouse_release_pos_obs_count == 1);

    int flick_iters = 0;
    bool second_pos_saw_drop_while_pressed = false;
    bool second_iter_saw_drop_while_pressed = false;
    while (key_is_down(VK_LBUTTON)) {
        fake_ticks += 16;
        handle_events();
        bool still_down = key_is_down(VK_LBUTTON);
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy); // 2nd mouse_get_pos inside while(key_is_down)
        if (flick_iters == 0) {
            second_pos_saw_drop_while_pressed = still_down && cx == 740 && cy == 260;
        } else if (flick_iters == 1) {
            second_iter_saw_drop_while_pressed = still_down && cx == 740 && cy == 260;
        }
        flick_iters++;
        assert(flick_iters < 12);
    }
    assert(second_pos_saw_drop_while_pressed);
    assert(second_iter_saw_drop_while_pressed);
    assert(fake_ticks - flick_press_tick >= SYNTHETIC_MOUSE_RELEASE_DOWN_MIN_DELAY);
    assert(fake_ticks - flick_press_tick <= 80);

    // Case 3B: Ultra-fast 12ms flick completing entirely before even Frame 1 polls.
    reset_test_state();
    sim_touch_down(310, 490);
    fake_ticks += 12;
    sim_touch_move(680, 290);
    sim_touch_up(680, 290);

    fake_ticks += 4;
    handle_events();
    mouse_get_pos(&sel_x, &sel_y);
    assert(sel_x == 310 && sel_y == 490);
    assert(!key_is_down(VK_LBUTTON));

    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&sel_x, &sel_y);
    assert(sel_x == 310 && sel_y == 490);
    assert(key_is_down(VK_LBUTTON));
    uint32_t flick2_press_tick = fake_ticks;

    mouse_get_pos(&grab_x, &grab_y); // 1st mouse_get_pos on entering dragBusho
    assert(grab_x == 680 && grab_y == 290);

    flick_iters = 0;
    second_pos_saw_drop_while_pressed = false;
    second_iter_saw_drop_while_pressed = false;
    while (key_is_down(VK_LBUTTON)) {
        fake_ticks += 16;
        handle_events();
        bool still_down = key_is_down(VK_LBUTTON);
        int cx = 0, cy = 0;
        mouse_get_pos(&cx, &cy); // 2nd mouse_get_pos inside while(key_is_down)
        if (flick_iters == 0) {
            second_pos_saw_drop_while_pressed = still_down && cx == 680 && cy == 290;
        } else if (flick_iters == 1) {
            second_iter_saw_drop_while_pressed = still_down && cx == 680 && cy == 290;
        }
        flick_iters++;
        assert(flick_iters < 12);
    }
    assert(second_pos_saw_drop_while_pressed);
    assert(second_iter_saw_drop_while_pressed);
    assert(fake_ticks - flick2_press_tick >= SYNTHETIC_MOUSE_RELEASE_DOWN_MIN_DELAY);
    assert(fake_ticks - flick2_press_tick <= 80);

    // Case 3C: Pre-loop CG-load stall (120ms) between dragBusho's entry mouse_get_pos and
    // its pre-loop UPDATE() must NOT prematurely release VK_LBUTTON before while(key_is_down)
    // checks the 6 formation slots.
    reset_test_state();
    sim_touch_down(480, 130);
    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&sel_x, &sel_y);
    assert(sel_x == 480 && sel_y == 130);
    assert(!key_is_down(VK_LBUTTON));

    fake_ticks += 14;
    sim_touch_move(260, 435);
    sim_touch_up(260, 435);

    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&sel_x, &sel_y);
    assert(sel_x == 480 && sel_y == 130);
    assert(key_is_down(VK_LBUTTON)); // caller enters dragBusho

    // Step 3a: dragBusho entry mouse_get_pos + Step 3b: key_is_down
    mouse_get_pos(&grab_x, &grab_y);
    assert(grab_x == 260 && grab_y == 435);
    assert(key_is_down(VK_LBUTTON));
    assert(!synthetic_mouse_release_pos_observed);

    // Step 3c/3d: portrait CG load + pre-loop UPDATE() stalls 120ms (> 80ms no-pos timeout).
    fake_ticks += 120;
    handle_events();
    // Step 3e: while(key_is_down) MUST still enter and observe drop coords!
    assert(key_is_down(VK_LBUTTON));
    int drop_cx = 0, drop_cy = 0;
    mouse_get_pos(&drop_cx, &drop_cy);
    assert(drop_cx == 260 && drop_cy == 435);
    assert(synthetic_mouse_release_pos_observed);

    // Next frame UPDATE() releases promptly after the drop slot was matched.
    fake_ticks += 16;
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
    assert(nr_deferred_synthetic_mouse_events == 0);
""")
        compile_and_run(c_code)

    def test_edge_clamped_drag_mouse_set_pos_preserves_synthetic_touch_state(self) -> None:
        c_code = build_input_harness("""
    // Case 1: Active touch drag hits edge clamp calling mouse_set_pos().
    reset_test_state();
    sim_touch_down(400, 360);
    fake_ticks += 16;
    handle_events();
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx == 400 && my == 360);
    fake_ticks += 16;
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    assert(has_synthetic_mouse_pos);
    assert(warp_calls == 0);

    // Finger crosses clamp edge to (30, 15); game clamps cursor to (100, 80).
    fake_ticks += 16;
    sim_touch_move(30, 15);
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(mx == 30 && my == 15);

    mouse_set_pos(100, 80);
    assert(has_synthetic_mouse_pos);
    assert(warp_calls == 0);
    assert(synthetic_mouse_warped);

    // While finger remains stationary at raw (30, 15), mouse_get_pos returns clamped (100, 80).
    for (int f = 0; f < 3; f++) {
        fake_ticks += 16;
        handle_events();
        mouse_get_pos(&mx, &my);
        assert(key_is_down(VK_LBUTTON));
        assert(mx == 100 && my == 80);
        assert(has_synthetic_mouse_pos);
        assert(warp_calls == 0);
    }

    // As soon as the finger moves, tracking resumes immediately.
    fake_ticks += 16;
    sim_touch_move(145, 115);
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 145 && my == 115);
    assert(!synthetic_mouse_warped);
    assert(has_synthetic_mouse_pos);
    assert(warp_calls == 0);

    // Clamp again near opposite edge, then move to drop target and lift.
    fake_ticks += 16;
    sim_touch_move(1260, 710);
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(mx == 1260 && my == 710);
    mouse_set_pos(1180, 640);
    assert(has_synthetic_mouse_pos && warp_calls == 0 && synthetic_mouse_warped);

    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(mx == 1180 && my == 640);

    sim_touch_move(820, 410);
    sim_touch_up(820, 410);
    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 820 && my == 410);
    assert(has_synthetic_mouse_pos && warp_calls == 0);

    fake_ticks += 16;
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
    mouse_get_pos(&mx, &my);
    assert(mx == 820 && my == 410);
    assert(has_synthetic_mouse_pos && warp_calls == 0);

    // Case 2: Lifting directly while clamped still exposes final release coords cleanly.
    reset_test_state();
    sim_touch_down(400, 360);
    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&mx, &my);
    fake_ticks += 16;
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    fake_ticks += 60;
    sim_touch_move(1260, 710);
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(mx == 1260 && my == 710);
    mouse_set_pos(1180, 640);
    assert(synthetic_mouse_warped && warp_calls == 0);

    sim_touch_up(1260, 710);
    fake_ticks += 16;
    handle_events();
    mouse_get_pos(&mx, &my);
    assert(key_is_down(VK_LBUTTON));
    assert(mx == 1260 && my == 710);
    assert(has_synthetic_mouse_pos && warp_calls == 0);
    fake_ticks += 16;
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
    assert(warp_calls == 0);

    // Case 3: Real mouse (has_synthetic_mouse_pos == false) still calls SDL_WarpMouseInWindow.
    reset_test_state();
    assert(!has_synthetic_mouse_pos);
    assert(warp_calls == 0);
    mouse_set_pos(640, 360);
    assert(warp_calls == 1);
    assert(fake_sdl_mouse_x == 640 && fake_sdl_mouse_y == 360);
    mouse_get_pos(&mx, &my);
    assert(mx == 640 && my == 360);
    assert(fabsf(gamepad_cursor_norm_x - (640.0f / 1279.0f)) < 1e-5f);
    assert(fabsf(gamepad_cursor_norm_y - (360.0f / 719.0f)) < 1e-5f);

    // Case 4: Active virtual gamepad cursor keeps active/visible state while syncing
    // gamepad_cursor_norm_x/y on Mouse_SetPos edge clamps (including letterboxed viewport).
    reset_test_state();
    gamepad_cursor_active = true;
    gamepad_cursor_visible = true;
    gamepad_cursor_norm_x = 0.01f;
    gamepad_cursor_norm_y = 0.02f;
    has_synthetic_mouse_pos = true;
    synthetic_mouse_x = 12;
    synthetic_mouse_y = 14;
    mouse_set_pos(100, 80);
    assert(warp_calls == 0);
    assert(has_synthetic_mouse_pos);
    assert(gamepad_cursor_active && gamepad_cursor_visible);
    assert(fabsf(gamepad_cursor_norm_x - (100.0f / 1279.0f)) < 1e-5f);
    assert(fabsf(gamepad_cursor_norm_y - (80.0f / 719.0f)) < 1e-5f);
    mouse_get_pos(&mx, &my);
    assert(mx == 100 && my == 80);

    // Next gamepad stick step integrates from the clamped normalized coordinates, not 0.01/0.02.
    gamepad_cursor_norm_x += 16.0f / 1280.0f;
    gamepad_cursor_norm_y += 12.0f / 720.0f;
    synthetic_mouse_x = sdl.viewport.x + (int)(gamepad_cursor_norm_x * max(1, sdl.viewport.w - 1));
    synthetic_mouse_y = sdl.viewport.y + (int)(gamepad_cursor_norm_y * max(1, sdl.viewport.h - 1));
    mouse_get_pos(&mx, &my);
    assert(mx >= 115 && mx <= 116);
    assert(my >= 91 && my <= 92);

    // Letterboxed viewport & out-of-bounds clamp stay within [0.0f, 1.0f].
    SDL_Rect saved_vp = sdl.viewport;
    sdl.viewport = (SDL_Rect){ .x = 160, .y = 40, .w = 960, .h = 640 };
    mouse_set_pos(640, 360);
    assert(fabsf(gamepad_cursor_norm_x - (480.0f / 959.0f)) < 1e-5f);
    assert(fabsf(gamepad_cursor_norm_y - (320.0f / 639.0f)) < 1e-5f);
    mouse_set_pos(-50, 2000);
    assert(gamepad_cursor_norm_x == 0.0f && gamepad_cursor_norm_y == 1.0f);
    sdl.viewport = saved_vp;
""")
        compile_and_run(c_code)

    def test_non_parts_quick_tap_and_unobserved_hold_respect_fallback_timeouts(self) -> None:
        c_code = build_input_harness("""
    // Case 1: Quick single tap (<50ms) with neither mouse_get_pos() nor key_is_down()
    // polled respects the 50ms press delay and full 250ms release fallback timeout.
    reset_test_state();
    sim_touch_down(400, 300);
    fake_ticks += 20;
    sim_touch_up(404, 302); // snaps back to (400, 300)

    fake_ticks += 20; // 40ms since touchdown (<50ms)
    handle_events();
    assert(!key_state[VK_LBUTTON]);
    assert(nr_deferred_synthetic_mouse_events == 2);

    fake_ticks += 10; // 50ms since touchdown -> press fires
    handle_events();
    assert(key_state[VK_LBUTTON]);
    assert(!synthetic_mouse_down_observed);
    assert(nr_deferred_synthetic_mouse_events == 1);

    // Without key_is_down() polling, button stays pressed past 80ms and up to <250ms.
    fake_ticks += 80;
    handle_events();
    assert(key_state[VK_LBUTTON]);
    assert(nr_deferred_synthetic_mouse_events == 1);

    fake_ticks += 160; // 240ms since press (<250ms)
    handle_events();
    assert(key_state[VK_LBUTTON]);
    assert(nr_deferred_synthetic_mouse_events == 1);

    fake_ticks += 10; // 250ms fallback expires -> release fires
    handle_events();
    assert(!key_state[VK_LBUTTON]);
    assert(nr_deferred_synthetic_mouse_events == 0);

    // Case 2: Quick single tap (<50ms) with hover observed, but key_is_down() is not
    // polled until 112ms later (even though mouse_get_pos() is called each frame).
    // Must stay held under fallback so the late key_is_down() still catches the tap.
    reset_test_state();
    sim_touch_down(420, 310);
    fake_ticks += 16;
    handle_events();
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx == 420 && my == 310);
    assert(synthetic_mouse_hover_observed);

    fake_ticks += 4;
    sim_touch_up(422, 311); // 20ms quick tap, snaps to (420, 310)

    fake_ticks += 12; // 16ms after hover -> press fires
    handle_events();
    assert(key_state[VK_LBUTTON]);
    assert(!synthetic_mouse_down_observed);

    for (int f = 0; f < 7; f++) {
        fake_ticks += 16; // up to +112ms after press
        handle_events();
        mouse_get_pos(&mx, &my);
        assert(mx == 420 && my == 310);
        assert(key_state[VK_LBUTTON]);
        assert(!synthetic_mouse_down_observed);
        assert(!synthetic_mouse_release_pos_observed);
    }

    // Late key_is_down() still observes the tap, then holds >=50ms before release.
    assert(key_is_down(VK_LBUTTON));
    assert(synthetic_mouse_down_observed);
    fake_ticks += 32;
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    fake_ticks += 20; // >=50ms since down observed, >=80ms since release queued
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
    assert(nr_deferred_synthetic_mouse_events == 0);

    // Case 3: Observed button hold (key_is_down polled, down settled >=50ms) where
    // mouse_get_pos() is NOT polled after lift respects the 80ms no-pos delay.
    reset_test_state();
    sim_touch_down(500, 350);
    fake_ticks += 50;
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    assert(synthetic_mouse_down_observed);

    fake_ticks += 60; // down already settled (>=50ms)
    sim_touch_up(500, 350);

    fake_ticks += 64; // <80ms without mouse_get_pos()
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    assert(!synthetic_mouse_release_pos_observed);

    fake_ticks += 16; // 80ms reached -> releases promptly (well below 250ms)
    handle_events();
    assert(!key_is_down(VK_LBUTTON));
    assert(nr_deferred_synthetic_mouse_events == 0);
""")
        compile_and_run(c_code)

    def test_phantom_finger_leak_recovery_when_no_live_touch_fingers(self) -> None:
        c_code = build_input_harness("""
    // Case 1: Leaked phantom finger leaves multi_touch_active stuck true after all fingers lift.
    // handle_touch_mouse_button() must reconcile when SDL_GetNumTouchFingers() == 0 so taps work.
    reset_test_state();
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 501, 0.2f, 0.2f, true);
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 502, 0.5f, 0.2f, true);
    assert(nr_active_touch_fingers == 2 && multi_touch_active);

    // Both FINGERUP events were lost; hardware now reports 0 live fingers.
    fake_num_touch_fingers = 0;
    sim_touch_down(640, 360);
    assert(nr_active_touch_fingers == 0);
    assert(!multi_touch_active);
    assert(nr_deferred_synthetic_mouse_events == 1);

    fake_ticks += 60;
    handle_events();
    assert(key_is_down(VK_LBUTTON));
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx == 640 && my == 360);

    // Case 2: Single leaked finger cleared at end of handle_events() when SDL reports 0 fingers,
    // preventing the next single finger from erroneously triggering multi_touch_active.
    reset_test_state();
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 601, 0.3f, 0.3f, true);
    assert(nr_active_touch_fingers == 1);
    fake_num_touch_fingers = 0;
    handle_events();
    assert(nr_active_touch_fingers == 0 && !multi_touch_active);

    fake_num_touch_fingers = 1;
    sim_touch_down(420, 280);
    sim_finger_event(1, 602, 420.0f / 1280.0f, 280.0f / 720.0f, true);
    assert(nr_active_touch_fingers == 1 && !multi_touch_active);
    assert(nr_deferred_synthetic_mouse_events == 1);

    // Case 3: Two-finger right-click tap where finger A lifts last and SDL queues
    // synthetic SDL_MOUSEBUTTONUP(SDL_TOUCH_MOUSEID) BEFORE finger A's SDL_FINGERUP
    // (with SDL_GetNumTouchFingers() already at 0). Must NOT cancel the right-click!
    reset_test_state();
    fake_num_touch_fingers = 1;
    sim_touch_down(300, 300);
    sim_finger_event(1, 701, 300.0f / 1280.0f, 300.0f / 720.0f, true);
    fake_ticks += 20;
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 702, 500.0f / 1280.0f, 300.0f / 720.0f, true);
    assert(multi_touch_active && two_finger_tap_candidate);

    // Finger B lifts first.
    fake_ticks += 30;
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 702, 500.0f / 1280.0f, 300.0f / 720.0f, false);
    assert(multi_touch_active && two_finger_tap_candidate);

    // Finger A lifts last: SDL removes finger A from its live touch table first, then
    // sends synthetic SDL_MOUSEBUTTONUP before SDL_FINGERUP(701).
    fake_ticks += 10;
    fake_num_touch_fingers = 0;
    sim_touch_up(300, 300);
    assert(multi_touch_active && two_finger_tap_candidate);
    sim_finger_event(1, 701, 300.0f / 1280.0f, 300.0f / 720.0f, false);
    assert(nr_deferred_synthetic_mouse_events == 2); // queued VK_RBUTTON press + release!
    assert(deferred_synthetic_mouse_events[0].button == SDL_BUTTON_RIGHT);
    assert(deferred_synthetic_mouse_events[0].state == SDL_PRESSED);
    assert(deferred_synthetic_mouse_events[1].button == SDL_BUTTON_RIGHT);
    assert(deferred_synthetic_mouse_events[1].state == SDL_RELEASED);
""")
        compile_and_run(c_code)

    def test_switch_analog_cursor_rendering_and_phantom_finger_guard(self) -> None:
        input_fns = "\n\n".join([
            extract_function("src/input.c", "sync_gamepad_cursor_norm_from_window"),
            extract_function("src/input.c", "sync_gamepad_cursor_from_window"),
            extract_function("src/input.c", "input_get_switch_cursor"),
            extract_function("src/input.c", "sync_ctrl_key_state"),
            extract_function("src/input.c", "input_cancel_long_touch"),
            extract_function("src/input.c", "release_long_touch_ctrl"),
            extract_function("src/input.c", "clear_active_touch_fingers"),
            extract_function("src/input.c", "track_touch_finger_down"),
            extract_function("src/input.c", "reconcile_stale_touch_fingers"),
            extract_function("src/input.c", "is_touch_pointer_idle"),
            extract_function("src/input.c", "maybe_apply_pending_touch_hover_clear"),
            extract_function("src/input.c", "key_is_down"),
            extract_function("src/input.c", "mouse_get_pos"),
            extract_function("src/input.c", "synthetic_mouse_event"),
            extract_function("src/input.c", "pop_deferred_synthetic_mouse_event"),
            extract_function("src/input.c", "enqueue_synthetic_mouse_button"),
            extract_function("src/input.c", "handle_touch_mouse_button"),
            extract_function("src/input.c", "joyaxis_update"),
            extract_function("src/input.c", "phys_remapping_active_locked"),
            extract_function("src/input.c", "raw_left_stick_drives_joyaxis_locked"),
            extract_function("src/input.c", "raw_buttons_drive_joypad_locked"),
            extract_function("src/input.c", "update_raw_joybutton"),
            extract_function("src/input.c", "ensure_gamepad_config_defaults_locked"),
            extract_function("src/input.c", "remap_abxy_slot"),
            extract_function("src/input.c", "is_movie_skip_action"),
            extract_function("src/input.c", "emit_emu_cmd_to_ui"),
            extract_function("src/input.c", "apply_action_output"),
            extract_function("src/input.c", "apply_directional_stick"),
            extract_function("src/input.c", "send_cursor_ui_state"),
            extract_function("src/input.c", "rebuild_effective_keys"),
            extract_function("src/input.c", "process_gamepad_frame"),
        ])
        video_fns = "\n\n".join([
            extract_function("src/video.c", "draw_switch_rect"),
            extract_function("src/video.c", "draw_switch_cursor_span"),
            extract_function("src/video.c", "draw_switch_cursor"),
        ])
        c_code = f"""
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))

enum sact_keycode {{
    VK_LBUTTON = 0x01,
    VK_RBUTTON = 0x02,
    VK_MBUTTON = 0x04,
    VK_RETURN  = 0x0d,
    VK_SHIFT   = 0x10,
    VK_CONTROL = 0x11,
    VK_ESCAPE  = 0x1b,
    VK_SPACE   = 0x20,
    VK_LEFT    = 0x25,
    VK_UP      = 0x26,
    VK_RIGHT   = 0x27,
    VK_DOWN    = 0x28,
    VK_A       = 0x41,
    VK_D       = 0x44,
    VK_S       = 0x53,
    VK_W       = 0x57,
    VK_NR_KEYCODES = 256,
}};

enum input_action_type {{
    INPUT_ACTION_NONE = 0,
    INPUT_ACTION_VK = 1,
    INPUT_ACTION_MOUSE_BTN = 2,
    INPUT_ACTION_MOUSE_WHEEL = 3,
    INPUT_ACTION_CTRL_TOGGLE = 4,
    INPUT_ACTION_JOYPAD_BTN = 5,
    INPUT_ACTION_COMBO = 6,
    INPUT_ACTION_EMU_CMD = 7,
}};

enum input_stick_mode {{
    STICK_MODE_NONE = 0,
    STICK_MODE_MOUSE = 1,
    STICK_MODE_ARROWS = 2,
    STICK_MODE_WASD = 3,
    STICK_MODE_WHEEL = 4,
    STICK_MODE_JOYPAD = 5,
}};

enum input_emu_cmd {{
    INPUT_EMU_TOGGLE_VPAD = 1,
    INPUT_EMU_OPEN_MENU = 2,
    INPUT_EMU_TOGGLE_CURSOR = 3,
    INPUT_EMU_SCREENSHOT = 4,
}};

enum input_pad_slot {{
    PAD_SLOT_A = 0, PAD_SLOT_B, PAD_SLOT_X, PAD_SLOT_Y,
    PAD_SLOT_BACK, PAD_SLOT_GUIDE, PAD_SLOT_START,
    PAD_SLOT_L3, PAD_SLOT_R3, PAD_SLOT_LB, PAD_SLOT_RB,
    PAD_SLOT_DPAD_UP, PAD_SLOT_DPAD_DOWN, PAD_SLOT_DPAD_LEFT, PAD_SLOT_DPAD_RIGHT,
    PAD_SLOT_LT, PAD_SLOT_RT, NR_PAD_SLOTS
}};

enum {{
    CP_UP = 0, CP_DOWN, CP_LEFT, CP_RIGHT, CP_A, CP_B, CP_X, CP_Y,
    CP_L, CP_R, CP_ZL, CP_ZR, CP_MINUS, CP_PLUS, CP_LSTICK, CP_RSTICK,
    CP_BUTTONS
}};

enum {{
    SDL_RELEASED = 0, SDL_PRESSED = 1,
    SDL_BUTTON_LEFT = 1, SDL_BUTTON_MIDDLE = 2, SDL_BUTTON_RIGHT = 3,
    SDL_MOUSEBUTTONDOWN = 0x401, SDL_MOUSEBUTTONUP = 0x402,
    SDL_TOUCH_MOUSEID = 0xFFFFFFFFu,
}};

typedef int64_t SDL_TouchID;
typedef int64_t SDL_FingerID;
typedef int32_t SDL_JoystickID;
typedef struct SDL_GameController SDL_GameController;
typedef struct SDL_Joystick SDL_Joystick;
typedef struct {{ int x, y; }} SDL_Point;
typedef struct {{ int x, y, w, h; }} SDL_Rect;
typedef struct {{ float x, y, w, h; }} SDL_FRect;
typedef struct {{ uint8_t r, g, b, a; }} SDL_Color;
typedef struct {{ SDL_FingerID id; float x, y, pressure; }} SDL_Finger;
typedef struct {{
    uint32_t type, timestamp, which;
    uint8_t button, state, clicks;
    int x, y;
}} SDL_MouseButtonEvent;

typedef int GLint;
typedef float GLfloat;
typedef unsigned char GLboolean;
typedef unsigned int GLenum;
typedef unsigned int GLbitfield;
enum {{ GL_SCISSOR_TEST = 1, GL_SCISSOR_BOX = 2, GL_COLOR_CLEAR_VALUE = 3, GL_COLOR_BUFFER_BIT = 4 }};

struct sdl_private {{
    void *window;
    int w, h;
    SDL_Rect viewport;
}};

static struct sdl_private sdl = {{
    .window = (void *)0x1,
    .w = 1280,
    .h = 720,
    .viewport = {{ 0, 0, 1280, 720 }},
}};

static uint32_t fake_ticks = 1000;
static int fake_sdl_mouse_x = 0;
static int fake_sdl_mouse_y = 0;
static SDL_Finger fake_live_fingers[4];
static int fake_num_live_fingers = 0;
static bool fake_movie_active = false;
static bool fake_switch_remapping = false;
static uint32_t fake_switch_mapped_buttons = 0;
static int gl_clear_calls = 0;
static bool gl_scissor_enabled = false;
static GLint gl_scissor_box[4] = {{ 1, 2, 3, 4 }};
static GLfloat gl_clear_color[4] = {{ 0.1f, 0.2f, 0.3f, 0.4f }};

static uint32_t SDL_GetTicks(void) {{ return fake_ticks; }}
static void SDL_PumpEvents(void) {{}}
static uint32_t SDL_GetMouseState(int *x, int *y) {{
    if (x) *x = fake_sdl_mouse_x;
    if (y) *y = fake_sdl_mouse_y;
    return 0;
}}
static void SDL_GL_GetDrawableSize(void *w, int *pw, int *ph) {{
    (void)w; *pw = 1280; *ph = 720;
}}
static bool SDL_PointInRect(const SDL_Point *p, const SDL_Rect *r) {{
    return p->x >= r->x && p->x < r->x + r->w && p->y >= r->y && p->y < r->y + r->h;
}}
static int SDL_GetNumTouchFingers(SDL_TouchID tid) {{ (void)tid; return fake_num_live_fingers; }}
static SDL_Finger *SDL_GetTouchFinger(SDL_TouchID tid, int idx) {{
    (void)tid;
    return (idx >= 0 && idx < fake_num_live_fingers) ? &fake_live_fingers[idx] : NULL;
}}
static GLboolean glIsEnabled(GLenum cap) {{ return cap == GL_SCISSOR_TEST ? (GLboolean)gl_scissor_enabled : 0; }}
static void glEnable(GLenum cap) {{ if (cap == GL_SCISSOR_TEST) gl_scissor_enabled = true; }}
static void glDisable(GLenum cap) {{ if (cap == GL_SCISSOR_TEST) gl_scissor_enabled = false; }}
static void glGetIntegerv(GLenum p, GLint *out) {{
    if (p == GL_SCISSOR_BOX) memcpy(out, gl_scissor_box, sizeof(gl_scissor_box));
}}
static void glGetFloatv(GLenum p, GLfloat *out) {{
    if (p == GL_COLOR_CLEAR_VALUE) memcpy(out, gl_clear_color, sizeof(gl_clear_color));
}}
static void glScissor(GLint x, GLint y, GLint w, GLint h) {{
    assert(w >= 0 && h >= 0);
    gl_scissor_box[0] = x; gl_scissor_box[1] = y; gl_scissor_box[2] = w; gl_scissor_box[3] = h;
}}
static void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {{
    gl_clear_color[0] = r; gl_clear_color[1] = g; gl_clear_color[2] = b; gl_clear_color[3] = a;
}}
static void glClear(GLbitfield mask) {{
    assert(mask == GL_COLOR_BUFFER_BIT);
    assert(gl_scissor_enabled);
    assert(gl_scissor_box[0] >= 0 && gl_scissor_box[1] >= 0);
    assert(gl_scissor_box[2] > 0 && gl_scissor_box[3] > 0);
    assert(gl_scissor_box[0] + gl_scissor_box[2] <= 1280);
    assert(gl_scissor_box[1] + gl_scissor_box[3] <= 720);
    gl_clear_calls++;
}}

static bool movie_has_active_playback(void) {{ return fake_movie_active; }}
static bool is_movie_skip_suppressed_key(enum sact_keycode code) {{ (void)code; return false; }}
static void screenshot_save(void) {{}}
static bool switch_controls_remapping(void) {{ return fake_switch_remapping; }}
static uint32_t switch_controls_gamecontroller(SDL_GameController *c) {{ (void)c; return 0; }}
static uint32_t switch_controls_buttons(uint32_t phys) {{ (void)phys; return fake_switch_mapped_buttons; }}
static bool switch_controls_has_tuning(void) {{ return false; }}
static float switch_controls_deadzone(void) {{ return 0.2f; }}
static float switch_controls_sensitivity(void) {{ return 1.0f; }}

#define MAX_CONTROLLERS 4
#define MAX_VPAD_SLOTS 32
#define GAMEPAD_WHEEL_REPEAT_MS 135
#define GAMEPAD_CURSOR_AUTOHIDE_MS 3500
#define JOYAXIS_DEADZONE 13500
#define NR_JOYBUTTON_STATES 32
#define MAX_DEFERRED_SYNTHETIC_MOUSE_EVENTS 32
#define MAX_ACTIVE_TOUCH_FINGERS 16
#define SYNTHETIC_MOUSE_EVENT_DELAY 50
#define SYNTHETIC_MOUSE_HOVER_MIN_DELAY 16
#define SYNTHETIC_MOUSE_RELEASE_DROP_MIN_DELAY 16
#define SYNTHETIC_MOUSE_RELEASE_DOWN_MIN_DELAY 50
#define SYNTHETIC_MOUSE_RELEASE_OBSERVED_NO_POS_DELAY 80
#define SYNTHETIC_MOUSE_RELEASE_FALLBACK_DELAY 250

struct input_action_spec {{ uint8_t type; int16_t code; int16_t code2; bool toggle_mode; }};
struct vpad_ui_slot_state {{ bool phys_down; bool pending_press_edge; struct input_action_spec pending_action; struct input_action_spec active_action; }};
struct vpad_rt_slot_state {{ bool prev_effective_phys; bool latched; bool movie_suppressed; uint32_t last_wheel_tick; }};
struct pad_device_slot {{
    bool active, is_game_controller, has_rumble;
    SDL_GameController *ctrl;
    SDL_Joystick *joy;
    SDL_JoystickID instance_id;
    char name[128];
    uint16_t vendor_id, product_id;
    bool btn_down[NR_PAD_SLOTS];
    uint32_t pending_presses;
    bool face_swapped_at_press[2];
    bool hat_dir[4];
    float axes[6];
    bool trigger_latched[2];
}};
struct android_fallback_pad {{
    bool active; int device_id; bool btn_down[NR_PAD_SLOTS]; uint32_t pending_presses; float axes[6];
    bool trigger_latched[2]; float hat_x, hat_y;
}};
struct gamepad_config {{
    bool initialized, phys_enabled, swap_ab_xy;
    int phys_left_stick_mode, phys_right_stick_mode, phys_dpad_mode;
    int vpad_left_stick_mode, vpad_right_stick_mode;
    float deadzone, cursor_speed;
    bool rumble_enabled;
    struct input_action_spec phys_bindings[NR_PAD_SLOTS];
}};
enum joyaxis_axis {{ JOYAXIS_X, JOYAXIS_Y }};
enum joyaxis_direction {{ JOYAXIS_DIR_LEFT_UP = -1, JOYAXIS_DIR_NONE = 0, JOYAXIS_DIR_RIGHT_DOWN = 1 }};
enum joyaxis_state {{ JOYAXIS_STATE_A, JOYAXIS_STATE_B }};
struct joyaxis {{ enum joyaxis_state state; unsigned long cooldown_expire_time; enum joyaxis_direction real_direction, logical_direction; }};
struct active_touch_finger {{ SDL_TouchID touch_id; SDL_FingerID finger_id; }};

static pthread_mutex_t gp_mutex = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool gp_active_or_dirty = true;
static inline void gp_mark_dirty(void) {{
    atomic_store_explicit(&gp_active_or_dirty, true, memory_order_release);
}}
static bool key_state[VK_NR_KEYCODES];
static bool kbd_key_state[VK_NR_KEYCODES];
static bool vpad_vk_down[VK_NR_KEYCODES];
static bool pad_vk_down[VK_NR_KEYCODES];
static bool injected_vk_down[VK_NR_KEYCODES];
static bool sdl_mouse_down[VK_NR_KEYCODES];
static bool prev_gamepad_mouse[VK_NR_KEYCODES];
static bool suppressed_movie_keys[VK_NR_KEYCODES];
static bool kbd_ctrl_down = false;
static atomic_bool touch_ctrl_skip = false;
static bool long_touch_armed = false;
static bool long_touch_ctrl_down = false;
static uint64_t next_touch_press_id = 0, touch_press_id = 0;
static struct vpad_ui_slot_state vpad_ui_slots[MAX_VPAD_SLOTS];
static struct vpad_rt_slot_state vpad_rt_slots[MAX_VPAD_SLOTS];
static uint32_t vpad_latch_reset_gen = 0, phys_latch_reset_gen = 0;
static uint32_t seen_vpad_latch_reset_gen = 0, seen_phys_latch_reset_gen = 0;
static bool pending_cursor_reset = false, pending_cursor_reset_visible = false;
static float vpad_stick_x[2] = {{0}}, vpad_stick_y[2] = {{0}};
static int vpad_dpad_cfg_mode = STICK_MODE_ARROWS;
static bool vpad_dpad_dir[4] = {{0}};
static bool gamepad_cursor_active = false, gamepad_cursor_visible = false;
static float gamepad_cursor_norm_x = 0.5f, gamepad_cursor_norm_y = 0.5f;
static uint32_t last_cursor_step_tick = 0, last_cursor_move_tick = 0;
static bool vpad_cursor_btn_down = false;
static struct pad_device_slot pad_slots[MAX_CONTROLLERS];
static struct android_fallback_pad android_pad;
static struct gamepad_config gp_cfg;
static bool phys_slot_latched[NR_PAD_SLOTS], phys_slot_prev_raw[NR_PAD_SLOTS], phys_slot_movie_suppressed[NR_PAD_SLOTS];
static bool prev_mapped_joybtn[NR_PAD_SLOTS];
static bool prev_mapped_joyaxis_active = false, prev_raw_joyaxis_suppressed = false, prev_raw_joybtns_suppressed = false;
static bool phys_pad_had_any_down = false;
static uint32_t phys_slot_wheel_tick[NR_PAD_SLOTS];
static uint32_t stick_wheel_tick = 0;
static int stick_wheel_prev_dir = 0;
static uint32_t live_status_buttons_mask = 0;
static float live_status_axes[6] = {{0}};
static bool movie_pad_holding = false;
static uint32_t movie_pad_hold_start_tick = 0, movie_hold_token = 0;
static bool movie_early_release_hint = false;
static struct joyaxis joyaxis_state[2] = {{0}};
static bool joybutton_state[NR_JOYBUTTON_STATES];
static int wheel_dir = 0;
static SDL_MouseButtonEvent deferred_synthetic_mouse_events[MAX_DEFERRED_SYNTHETIC_MOUSE_EVENTS];
static int nr_deferred_synthetic_mouse_events = 0;
static bool synthetic_mouse_hover_observed = false, synthetic_mouse_down_observed = false;
static uint32_t synthetic_mouse_hover_tick = 0, synthetic_mouse_down_observed_tick = 0;
static bool synthetic_mouse_up_observed = true, synthetic_mouse_release_pos_observed = false;
static int synthetic_mouse_release_pos_obs_count = 0;
static bool synthetic_mouse_release_queued_before_down_obs = false;
static uint32_t synthetic_mouse_release_pos_tick = 0;
static int synthetic_mouse_press_x = 0, synthetic_mouse_press_y = 0;
static bool has_synthetic_mouse_pos = false;
enum touch_hover_clear_mode {{
    TOUCH_HOVER_ACTIVE = 0,
    TOUCH_HOVER_PARTS_SUPPRESSED = 1,
    TOUCH_HOVER_CLEARED = 2,
}};
static enum touch_hover_clear_mode touch_hover_cleared = TOUCH_HOVER_ACTIVE;
static enum touch_hover_clear_mode pending_touch_hover_clear = TOUCH_HOVER_ACTIVE;
static enum touch_hover_clear_mode touch_hover_cleared_before_gesture = TOUCH_HOVER_ACTIVE;
static bool touch_scroll_wheel_unobserved = false;
static int synthetic_mouse_x = 0, synthetic_mouse_y = 0;
static bool synthetic_mouse_warped = false;
static int synthetic_mouse_warp_raw_x = 0, synthetic_mouse_warp_raw_y = 0;
static bool has_last_touch_down_pos = false;
static SDL_Point last_touch_down_pos = {{0, 0}};
static uint32_t last_parts_poll_timestamp = 0;
static bool in_parts_poll = false;
static bool mouse_down_unobserved[VK_NR_KEYCODES];
static uint32_t mouse_down_timestamp[VK_NR_KEYCODES];
static bool deferred_mouse_release[VK_NR_KEYCODES];
static struct active_touch_finger active_touch_fingers[MAX_ACTIVE_TOUCH_FINGERS];
static int nr_active_touch_fingers = 0;
static bool single_touch_down = false, movie_touch_hold_eligible = false, suppress_touch_until_release = false;
static bool multi_touch_active = false, two_finger_tap_candidate = false, two_finger_scrolled = false;
static float scroll_gesture_y = -1.0f;

static void fire_deferred_events(bool from_parts_poll, bool allow_press)
{{
    (void)from_parts_poll;
    (void)allow_press;
}}
static void maybe_apply_pending_touch_hover_clear(void);

{input_fns}

{video_fns}

int main(void)
{{
    // 1. Fresh boot with Switch controller active: pressing A clicks at center (not 0,0).
    pad_slots[0].active = true;
    pad_slots[0].btn_down[PAD_SLOT_A] = true;
    process_gamepad_frame();
    assert(!raw_left_stick_drives_joyaxis_locked());
    assert(has_synthetic_mouse_pos);
    assert(key_is_down(VK_LBUTTON));
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx >= 639 && mx <= 640 && my >= 359 && my <= 360);
    pad_slots[0].btn_down[PAD_SLOT_A] = false;
    process_gamepad_frame();

    // 2. Left analog stick moves pointer & makes Switch GL cursor visible; right stick scrolls; D-pad maps to arrows.
    pad_slots[0].axes[0] = 0.8f;
    pad_slots[0].axes[1] = -0.6f;
    pad_slots[0].axes[3] = -0.9f;
    pad_slots[0].btn_down[PAD_SLOT_DPAD_UP] = true;
    for (int f = 0; f < 5; f++) {{
        fake_ticks += 16;
        process_gamepad_frame();
    }}
    float nx = 0.0f, ny = 0.0f;
    bool clicking = true;
    assert(input_get_switch_cursor(&nx, &ny, &clicking));
    assert(nx > 0.52f && ny < 0.48f && !clicking);
    assert(wheel_dir == 1);
    assert(key_is_down(VK_UP));
    mouse_get_pos(&mx, &my);
    assert(mx > 660 && my < 345);

    // 3. Pressing A clicks at moved coordinates; draw_switch_cursor renders cleanly and restores GL state.
    pad_slots[0].axes[0] = 0.0f;
    pad_slots[0].axes[1] = 0.0f;
    pad_slots[0].btn_down[PAD_SLOT_DPAD_UP] = false;
    pad_slots[0].btn_down[PAD_SLOT_A] = true;
    fake_ticks += 16;
    process_gamepad_frame();
    assert(key_is_down(VK_LBUTTON));
    assert(input_get_switch_cursor(&nx, &ny, &clicking) && clicking);
    int cx = 0, cy = 0;
    mouse_get_pos(&cx, &cy);
    assert(cx == mx && cy == my);
    gl_clear_calls = 0;
    draw_switch_cursor();
    assert(gl_clear_calls > 10);
    assert(!gl_scissor_enabled);
    assert(gl_scissor_box[0] == 1 && gl_scissor_box[1] == 2 && gl_scissor_box[2] == 3 && gl_scissor_box[3] == 4);

    // Corner clipping test: norm=(1.0, 1.0) must never pass negative or out-of-bounds scissor dims.
    gamepad_cursor_norm_x = 1.0f;
    gamepad_cursor_norm_y = 1.0f;
    gl_clear_calls = 0;
    draw_switch_cursor();
    assert(gl_clear_calls >= 1);

    // 4. Touch tap hides Switch cursor and updates pointer cleanly.
    pad_slots[0].btn_down[PAD_SLOT_A] = false;
    fake_ticks += 16;
    process_gamepad_frame();
    assert(!key_is_down(VK_LBUTTON));
    SDL_MouseButtonEvent tap = {{
        .type = SDL_MOUSEBUTTONDOWN, .which = SDL_TOUCH_MOUSEID,
        .button = SDL_BUTTON_LEFT, .state = SDL_PRESSED, .clicks = 1,
        .x = 300, .y = 420
    }};
    handle_touch_mouse_button(&tap);
    assert(!input_get_switch_cursor(&nx, &ny, &clicking));
    assert(!gamepad_cursor_visible);
    mouse_get_pos(&mx, &my);
    assert(mx == 300 && my == 420);

    // 5. Virtual button A release during deferred_mouse_release must NOT jump to SDL_GetMouseState().
    fake_sdl_mouse_x = 1150;
    fake_sdl_mouse_y = 520;
    nr_deferred_synthetic_mouse_events = 0;
    synthetic_mouse_down_observed = true;
    fake_switch_remapping = true;
    fake_switch_mapped_buttons = 1u << CP_A;
    fake_ticks += 16;
    process_gamepad_frame();
    assert(key_state[VK_LBUTTON]);
    fake_switch_mapped_buttons = 0;
    fake_ticks += 16;
    process_gamepad_frame(); // enters deferred_mouse_release while unobserved
    assert(deferred_mouse_release[VK_LBUTTON]);
    mouse_get_pos(&mx, &my);
    assert(mx == 300 && my == 420);

    // 6. Switch per-finger reconciliation clears leaked game finger 6 even while virtual button finger 5 stays held!
    clear_active_touch_fingers();
    track_touch_finger_down(0, 6);
    multi_touch_active = true;
    fake_num_live_fingers = 1;
    fake_live_fingers[0] = (SDL_Finger){{ .id = 5, .x = 0.9f, .y = 0.7f, .pressure = 1.0f }};
    reconcile_stale_touch_fingers();
    assert(nr_active_touch_fingers == 0);
    assert(!multi_touch_active);

    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test_switch_cursor.c"
            exe = Path(tmp) / "test_switch_cursor"
            src.write_text(c_code, encoding="utf-8")
            subprocess.run(
                ["cc", "-std=c11", "-D__SWITCH__", "-Wall", "-Wextra", "-Werror", "-O2",
                 str(src), "-o", str(exe), "-lm", "-lpthread"],
                check=True,
            )
            subprocess.run([str(exe)], check=True)


    def test_rapid_consecutive_two_finger_right_clicks_preserved(self):
        c_code = build_input_harness("""
            reset_test_state();
            // Tap #1: 2-finger tap enqueues RBUTTON press + release
            fake_num_touch_fingers = 1;
            sim_touch_down(300, 360);
            sim_finger_event(1, 10, 0.3f, 0.5f, true);
            fake_num_touch_fingers = 2;
            sim_finger_event(1, 11, 0.7f, 0.5f, true);
            assert(nr_deferred_synthetic_mouse_events == 0);
            fake_ticks += 25;
            fake_num_touch_fingers = 1;
            sim_finger_event(1, 10, 0.3f, 0.5f, false);
            fake_num_touch_fingers = 0;
            sim_finger_event(1, 11, 0.7f, 0.5f, false);
            assert(nr_deferred_synthetic_mouse_events == 2);
            assert(deferred_synthetic_mouse_events[0].button == SDL_BUTTON_RIGHT);
            assert(deferred_synthetic_mouse_events[0].state == SDL_PRESSED);
            assert(deferred_synthetic_mouse_events[1].button == SDL_BUTTON_RIGHT);
            assert(deferred_synthetic_mouse_events[1].state == SDL_RELEASED);

            // Tap #2 starts 20ms later BEFORE Tap #1 finished popping:
            // finger 1 enqueues LBUTTON press, then finger 2 cancels LBUTTON
            // while PRESERVING Tap #1's queued RBUTTON press + release!
            fake_ticks += 20;
            fake_num_touch_fingers = 1;
            sim_touch_down(320, 360);
            sim_finger_event(1, 12, 0.3f, 0.5f, true);
            assert(nr_deferred_synthetic_mouse_events == 3);
            fake_num_touch_fingers = 2;
            sim_finger_event(1, 13, 0.7f, 0.5f, true);
            assert(nr_deferred_synthetic_mouse_events == 2);
            assert(deferred_synthetic_mouse_events[0].button == SDL_BUTTON_RIGHT);
            assert(deferred_synthetic_mouse_events[1].button == SDL_BUTTON_RIGHT);

            // Tap #2 finishes: now BOTH right-clicks (4 events) are queued cleanly!
            fake_ticks += 25;
            fake_num_touch_fingers = 1;
            sim_finger_event(1, 12, 0.3f, 0.5f, false);
            fake_num_touch_fingers = 0;
            sim_finger_event(1, 13, 0.7f, 0.5f, false);
            assert(nr_deferred_synthetic_mouse_events == 4);
            for (int i = 0; i < 4; i++) {
                assert(deferred_synthetic_mouse_events[i].button == SDL_BUTTON_RIGHT);
            }
        """)
        compile_and_run(c_code)

    def test_android_black_edge_requires_clean_tap_not_swipe_or_hold(self):
        c_code = build_input_harness("""
        reset_test_state();
        black_edge_touch_active = false;
        black_edge_tap_pending = false;
        toggle_ctrl_msg_count = 0;
        sdl.viewport = (SDL_Rect){ .x = 240, .y = 0, .w = 1920, .h = 1080 };

        // 1. Pressing in the left black bar does NOT toggle Ctrl on press.
        SDL_MouseButtonEvent down_edge = {
            .type = SDL_MOUSEBUTTONDOWN, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_PRESSED, .clicks = 1,
            .x = 40, .y = 120,
        };
        handle_touch_mouse_button(&down_edge);
        assert(black_edge_touch_active && black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        // 2. Swiping down beyond tap slop on release does NOT toggle Ctrl.
        fake_ticks += 60;
        SDL_MouseButtonEvent swipe_up = {
            .type = SDL_MOUSEBUTTONUP, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_RELEASED, .clicks = 1,
            .x = 40, .y = 320,
        };
        handle_touch_mouse_button(&swipe_up);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        // 3. Long hold (> 400ms) in the black bar does NOT toggle Ctrl on release.
        handle_touch_mouse_button(&down_edge);
        fake_ticks += 450;
        SDL_MouseButtonEvent hold_up = {
            .type = SDL_MOUSEBUTTONUP, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_RELEASED, .clicks = 1,
            .x = 42, .y = 122,
        };
        handle_touch_mouse_button(&hold_up);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        // 4. Multi-touch while black-edge touch is pending cancels it.
        handle_touch_mouse_button(&down_edge);
        multi_touch_active = true;
        fake_ticks += 40;
        handle_touch_mouse_button(&hold_up);
        multi_touch_active = false;
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        // 5. Clean quick tap inside the black bar toggles Ctrl once on release.
        handle_touch_mouse_button(&down_edge);
        fake_ticks += 50;
        SDL_MouseButtonEvent tap_up = {
            .type = SDL_MOUSEBUTTONUP, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_RELEASED, .clicks = 1,
            .x = 44, .y = 123,
        };
        handle_touch_mouse_button(&tap_up);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 1);
        assert(nr_deferred_synthetic_mouse_events == 0);
        """)
        android_defs = """
#define __ANDROID__ 1
#define COMMAND_TOGGLE_CTRL_OVERLAY 0x8002
#define BLACK_EDGE_TAP_MAX_MS 400
static bool black_edge_touch_active = false;
static bool black_edge_tap_pending = false;
static SDL_Point black_edge_tap_down_pos = {0, 0};
static uint32_t black_edge_tap_down_tick = 0;
static int toggle_ctrl_msg_count = 0;
static int SDL_AndroidSendMessage(int command, int param) {
    (void)param;
    if (command == COMMAND_TOGGLE_CTRL_OVERLAY) {
        toggle_ctrl_msg_count++;
    }
    return 0;
}
static void handle_touch_mouse_button"""
        c_code = c_code.replace("static void handle_touch_mouse_button", android_defs, 1)
        compile_and_run(c_code)

    def test_android_black_edge_swipe_into_viewport_does_not_leak_release(self):
        motion_fn = extract_function("src/input.c", "handle_black_edge_touch_motion")
        c_code = build_input_harness("""
        reset_test_state();
        black_edge_touch_active = false;
        black_edge_tap_pending = false;
        toggle_ctrl_msg_count = 0;
        sdl.viewport = (SDL_Rect){ .x = 240, .y = 0, .w = 1920, .h = 1080 };

        // 1. Press in black bar -> swipe past tap_slop into viewport (SDL_MOUSEMOTION)
        //    -> release inside viewport: must NOT toggle Ctrl and must NOT enqueue release.
        SDL_MouseButtonEvent down_edge = {
            .type = SDL_MOUSEBUTTONDOWN, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_PRESSED, .clicks = 1,
            .x = 40, .y = 120,
        };
        handle_touch_mouse_button(&down_edge);
        assert(black_edge_touch_active && black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        fake_ticks += 30;
        SDL_MouseMotionEvent swipe_into_vp = {
            .which = SDL_TOUCH_MOUSEID,
            .x = 400, .y = 300,
        };
        assert(handle_black_edge_touch_motion(&swipe_into_vp));
        assert(black_edge_touch_active);
        assert(!black_edge_tap_pending);

        fake_ticks += 30;
        SDL_MouseButtonEvent release_in_vp = {
            .type = SDL_MOUSEBUTTONUP, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_RELEASED, .clicks = 1,
            .x = 400, .y = 300,
        };
        handle_touch_mouse_button(&release_in_vp);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        // 2. Even if LBUTTON is already held (e.g., virtual pad / prior active press),
        //    swiping from black bar into viewport and releasing must NEVER leak an orphan SDL_RELEASED.
        key_state[VK_LBUTTON] = true;
        gamepad_cursor_norm_x = 0.5f;
        gamepad_cursor_norm_y = 0.5f;
        handle_touch_mouse_button(&down_edge);
        assert(black_edge_touch_active && black_edge_tap_pending);
        fake_ticks += 25;
        assert(handle_black_edge_touch_motion(&swipe_into_vp));
        assert(black_edge_touch_active && !black_edge_tap_pending);
        fake_ticks += 25;
        handle_touch_mouse_button(&release_in_vp);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);
        assert(gamepad_cursor_norm_x == 0.5f && gamepad_cursor_norm_y == 0.5f);
        key_state[VK_LBUTTON] = false;

        // 3. Swiping past tap_slop and moving back onto the start point does NOT toggle Ctrl
        //    and does NOT enqueue a synthetic mouse release.
        handle_touch_mouse_button(&down_edge);
        fake_ticks += 20;
        assert(handle_black_edge_touch_motion(&swipe_into_vp));
        assert(black_edge_touch_active && !black_edge_tap_pending);
        SDL_MouseMotionEvent return_to_edge = {
            .which = SDL_TOUCH_MOUSEID,
            .x = 40, .y = 120,
        };
        assert(handle_black_edge_touch_motion(&return_to_edge));
        assert(black_edge_touch_active && !black_edge_tap_pending);
        fake_ticks += 20;
        SDL_MouseButtonEvent release_at_start = {
            .type = SDL_MOUSEBUTTONUP, .which = SDL_TOUCH_MOUSEID,
            .button = SDL_BUTTON_LEFT, .state = SDL_RELEASED, .clicks = 1,
            .x = 40, .y = 120,
        };
        handle_touch_mouse_button(&release_at_start);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 0);
        assert(nr_deferred_synthetic_mouse_events == 0);

        // 4. Physical mouse motion (which != SDL_TOUCH_MOUSEID) is not swallowed or able to cancel
        //    an active black-edge touch; clean release still toggles Ctrl once.
        handle_touch_mouse_button(&down_edge);
        SDL_MouseMotionEvent real_mouse_motion = {
            .which = 0,
            .x = 600, .y = 400,
        };
        assert(!handle_black_edge_touch_motion(&real_mouse_motion));
        assert(black_edge_touch_active && black_edge_tap_pending);
        fake_ticks += 40;
        handle_touch_mouse_button(&release_at_start);
        assert(!black_edge_touch_active && !black_edge_tap_pending);
        assert(toggle_ctrl_msg_count == 1);
        assert(nr_deferred_synthetic_mouse_events == 0);
        """)
        android_defs = f"""
#define __ANDROID__ 1
#define COMMAND_TOGGLE_CTRL_OVERLAY 0x8002
#define BLACK_EDGE_TAP_MAX_MS 400
typedef struct {{
    uint32_t type;
    uint32_t timestamp;
    uint32_t windowID;
    uint32_t which;
    uint32_t state;
    int x;
    int y;
    int xrel;
    int yrel;
}} SDL_MouseMotionEvent;
static bool black_edge_touch_active = false;
static bool black_edge_tap_pending = false;
static SDL_Point black_edge_tap_down_pos = {{0, 0}};
static uint32_t black_edge_tap_down_tick = 0;
static int toggle_ctrl_msg_count = 0;
static int SDL_AndroidSendMessage(int command, int param) {{
    (void)param;
    if (command == COMMAND_TOGGLE_CTRL_OVERLAY) {{
        toggle_ctrl_msg_count++;
    }}
    return 0;
}}
{motion_fn}
static void handle_touch_mouse_button"""
        c_code = c_code.replace("static void handle_touch_mouse_button", android_defs, 1)
        compile_and_run(c_code)

    def test_touch_hover_clears_on_screen_switch_and_preserves_same_screen_hover(self) -> None:
        """Regression test for stale touchscreen hover persisting across UI screen switches.

        Exercises the real input.c + parts/input.c code paths together for:
        - Dohna Dohna JUDIAN -> MEMBER -> STATUS -> MEMBER -> JUDIAN flow
          (bottom-right "返回" / "下一步" and left "成员" -> "菊千代" must not stay hovered)
        - Mid-frame CallPartsUpdateEvent active-controller swap + restore preserving
          same-screen non-clickable tooltip hover
        - Same-controller button hide/disable/release + part-number reuse clearing hover
        - In-place controller replacement at the same stack index (RemoveController + AddController)
        - SDL out-of-order MOUSEBUTTONUP before FINGERUP & press-triggered screen switch
        - Two-finger right-click tap / cancel from cleared state without resurrecting hover
        - Physical mouse & gamepad cursor remaining unaffected across screen transitions
        - Explicit mouse_set_pos() & PE_SetEnableInput() toggles
        - Pillarboxed / non-1:1 viewports returning exact (-1, -1) instead of truncating to (0, 0)
        """
        helpers = r"""
#include <string.h>
#include <stdarg.h>
static bool pointer_focus_lost;
static void reset_gamepad_transient_state(bool focus_lost) { (void)focus_lost; }
static void reset_movie_hold_state(void) { single_touch_down = false; }

typedef SDL_Point Point;
typedef struct { float x, y; } SDL_FPoint;
struct parts_widget { bool enabled, checked; };
struct parts {
    int no, controller_no, linked_from, delegate_index, component_type, swipe_type, hover_time;
    int x, y, w, h, state;
    bool enable_input, visible, is_hovered, clickable, draggable, pass_cursor, wheelable;
    struct { SDL_FPoint pos; } local;
    struct parts_widget *widget;
    struct { int pressed; } *scrollbar;
};
static struct parts *scene_parts[16];
static int nr_scene_parts = 0;
#define PARTS_LIST_FOREACH(p) for (int _fi=0; _fi<nr_scene_parts && ((p)=scene_parts[_fi]); ++_fi)
#define PARTS_LIST_FOREACH_REVERSE(p) for (int _ri=nr_scene_parts-1; _ri>=0 && ((p)=scene_parts[_ri]); --_ri)
static struct parts *parts_try_get(int no) {
    for (int i = 0; i < nr_scene_parts; i++)
        if (scene_parts[i] && scene_parts[i]->no == no)
            return scene_parts[i];
    return NULL;
}
static struct parts *find_swipe_target(Point pos) { (void)pos; return NULL; }
static bool parts_hittest(struct parts *p, int state, Point pos) {
    (void)state;
    return pos.x >= p->x && pos.x < p->x + p->w && pos.y >= p->y && pos.y < p->y + p->h;
}
static struct { int version; } game = {14}, *ain = &game;
#define PARTS_CONTROLLER_SYSTEM_OVERLAY 10000
static struct { int active, overlay_id, nr_controllers, ids[8]; } ctrl_stack = {
    .active = 0, .overlay_id = 9999, .nr_controllers = 3, .ids = { 1001, 1002, 1003 }
};
static struct { uint32_t ui_transition_gen; } parts_ctx_stub = { 0 }, *parts_current = &parts_ctx_stub;
static bool parts_v2 = true, game_dohnadohna = true, game_rance10 = false;
static bool parts_began_click = true, parts_input_enabled = true;
static int input_depth = 1;
struct string { int size; };
enum { VK_BACK=8, PARTS_STATE_DEFAULT=0, PARTS_STATE_HOVERED=1, PARTS_STATE_CLICKED=2 };
enum { PARTS_MSG_MOUSE_ENTER, PARTS_MSG_MOUSE_ON, PARTS_MSG_MOUSE_LEAVE,
       PARTS_MSG_MOUSE_MOVE, PARTS_MSG_MOUSE_CLICK, PARTS_MSG_MOUSE_WHEEL,
       PARTS_MSG_KEY_DOWN, PARTS_MSG_KEY_PRESS, PARTS_MSG_KEY_TRIGGER, PARTS_MSG_KEY_UP,
       PARTS_MSG_SWIPE_BEGIN, PARTS_MSG_SWIPING, PARTS_MSG_SWIPE_END,
       PARTS_MSG_DRAG_BEGIN, PARTS_MSG_DRAGGING, PARTS_MSG_DRAG_END,
       PARTS_MSG_DROPPED, PARTS_MSG_DROP_LEAVE, PARTS_MSG_DROP_ENTER, PARTS_MSG_DROP_ON, MSG_COUNT };
static int part_clicks[64];
static int part_wheels[64];
static int whole_clicks[VK_NR_KEYCODES];
static int wheel_dir = 0;
#define SCROLL_GESTURE_SENSITIVITY 0.02f
#define SCROLL_GESTURE_START_THRESHOLD 0.045f
typedef struct {
    uint32_t type, timestamp;
    SDL_TouchID touchId;
    float dTheta, dDist, x, y;
    uint16_t numFingers, padding;
} SDL_MultiGestureEvent;
static void SDL_GL_GetDrawableSize(void *w, int *pw, int *ph) {
    (void)w;
    *pw = sdl.viewport.x + sdl.viewport.w;
    *ph = sdl.viewport.y + sdl.viewport.h;
}
static void parts_msg_push(struct parts *p, int msg, const char *fmt, ...) {
    if (msg == PARTS_MSG_MOUSE_WHEEL && p && p->no >= 0 && p->no < 64) {
        part_wheels[p->no]++;
    }
    if (msg == PARTS_MSG_MOUSE_CLICK) {
        if (p) {
            if (p->no >= 0 && p->no < 64)
                part_clicks[p->no]++;
        } else if (fmt && !strcmp(fmt, "iii")) {
            va_list ap;
            va_start(ap, fmt);
            (void)va_arg(ap, int);
            (void)va_arg(ap, int);
            int vk = va_arg(ap, int);
            va_end(ap);
            if (vk >= 0 && vk < VK_NR_KEYCODES)
                whole_clicks[vk]++;
        }
    }
}
static bool parts_is_visible(struct parts *p) { return p && p->visible; }
#define parts_list_ensure_sorted(list) ((void)0)
#define parts_needs_mouse_hittest(p) true
#define text_box_can_edit(p) false
#define text_box_set_focus(p) ((void)0)
#define text_box_update_focus() ((void)0)
#define parts_update_focus(id) ((void)0)
#define parts_clear_focus(id) ((void)0)
#define parts_set_focus(p, f) ((void)0)
#define parts_set_state(p, st) ((p)->state = (st))
#define parts_engine_dirty() ((void)0)
#define parts_dirty(p) ((void)0)
#define parts_play_sound(p, state) ((void)0)
#define parts_widget_check(p, on) ((void)0)
#define parts_scrollbar_input(...) ((void)0)
#define parts_set_posf(p, point) ((p)->local.pos = (point))
#define PE_SetFocus(id) ((void)0)
#define kiwi_play_system_sound(sound) ((void)0)
"""
        helpers += "\n".join(extract_function("src/input.c", name) for name in [
            "mouse_get_wheel", "mouse_clear_wheel", "handle_touch_multigesture",
            "input_get_touch_press_id", "input_take_long_touch_click_cancel",
            "input_take_pointer_focus_loss", "reset_pointer_input", "reset_input_on_focus_loss",
        ])
        parts_src = (ROOT / "src/parts/input.c").read_text(encoding="utf-8")
        helpers += "\n" + parts_src[parts_src.index("static Point parts_prev_pos"):
                                    parts_src.index("static struct parts *text_box_focus")]
        helpers += "\nstatic struct parts *text_box_focus = NULL;\n"
        helpers += "\n".join(extract_function("src/parts/input.c", name) for name in [
            "drag_state_reset", "swipe_state_reset", "PE_Parts_StopSwipe",
            "parts_input_reset_part", "reset_transient_pointer_state",
            "parts_update_mouse", "update_drop_target", "PE_SetEnableInput",
            "notify_drag_end", "update_touch_click_capture",
            "parts_current_ui_transition_gen", "parts_current_controller_id",
            "parts_check_touch_hover_transition", "PE_UpdateInputState",
            "PE_BeginInput", "PE_EndInput",
        ])
        helpers += r"""
static void sim_touch_down(int x, int y);
static void sim_touch_up(int x, int y);
static void sim_finger_event(SDL_TouchID touch_id, SDL_FingerID finger_id,
                             float x, float y, bool down);
static void sim_full_touch_tap(int x, int y, SDL_FingerID fid) {
    fake_num_touch_fingers = 1;
    sim_finger_event(1, fid, (float)x / 1280.0f, (float)y / 720.0f, true);
    sim_touch_down(x, y);
    fake_ticks += 16;
    PE_UpdateInputState(16); // hover frame
    fake_ticks += 16;
    PE_UpdateInputState(16); // press frame
    fake_num_touch_fingers = 0;
    sim_finger_event(1, fid, (float)x / 1280.0f, (float)y / 720.0f, false);
    sim_touch_up(x, y);
    fake_ticks += 16;
    PE_UpdateInputState(16); // release + click frame
}
"""
        compile_and_run(build_input_harness(r"""
    reset_test_state();
    // Scenario A: Dohna Dohna JUDIAN -> MEMBER -> STATUS -> MEMBER -> JUDIAN
    struct parts judian_member = { .no=1, .controller_no=0, .x=300, .y=320, .w=120, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts judian_next = { .no=2, .controller_no=0, .x=1100, .y=650, .w=140, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts judian_tooltip = { .no=3, .controller_no=0, .x=150, .y=150, .w=100, .h=80,
        .enable_input=true, .visible=true, .clickable=false, .linked_from=-1 };
    struct parts member_kiku = { .no=4, .controller_no=1, .x=300, .y=320, .w=120, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts member_zappa = { .no=5, .controller_no=1, .x=500, .y=320, .w=120, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts member_back = { .no=6, .controller_no=1, .x=1100, .y=650, .w=140, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts status_back = { .no=7, .controller_no=2, .x=1100, .y=650, .w=140, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };

    struct parts *all[] = { &judian_member, &judian_next, &judian_tooltip,
                            &member_kiku, &member_zappa, &member_back, &status_back };
    nr_scene_parts = 7;
    for (int i = 0; i < 7; i++) scene_parts[i] = all[i];

    // 1. Tap "成员" on JUDIAN -> switch to MEMBER: 菊千代 at same coords must NOT be hovered.
    ctrl_stack.active = 0;
    PE_UpdateInputState(16);
    sim_full_touch_tap(350, 350, 10);
    assert(part_clicks[1] == 1);
    ctrl_stack.active = 1;
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16;
    PE_UpdateInputState(16);
    int mx = 0, my = 0;
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!member_kiku.is_hovered && member_kiku.state == PARTS_STATE_DEFAULT);
    assert(!member_back.is_hovered && member_back.state == PARTS_STATE_DEFAULT);

    // 2. Tap 扎帕 -> switch to STATUS -> tap "返回" at (1170, 685) -> pop back to MEMBER.
    sim_full_touch_tap(550, 350, 11);
    assert(part_clicks[5] == 1);
    ctrl_stack.active = 2;
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16;
    PE_UpdateInputState(16);
    assert(!status_back.is_hovered && status_back.state == PARTS_STATE_DEFAULT);

    sim_full_touch_tap(1170, 685, 12);
    assert(part_clicks[7] == 1);
    ctrl_stack.active = 1;
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16;
    PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!member_back.is_hovered && member_back.state == PARTS_STATE_DEFAULT);

    // 3. Tap "返回" on MEMBER at (1170, 685) -> pop back to JUDIAN: "下一步" stays unhovered.
    sim_full_touch_tap(1170, 685, 13);
    assert(part_clicks[6] == 1);
    ctrl_stack.active = 0;
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16;
    PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!judian_next.is_hovered && judian_next.state == PARTS_STATE_DEFAULT);

    // 4. Subsequent tap on "下一步" still delivers normal hover -> press -> click.
    sim_full_touch_tap(1170, 685, 14);
    assert(part_clicks[2] == 1);

    // Scenario B: Same-screen non-clickable tooltip hover survives idle frames AND
    // CallPartsUpdateEvent-style temporary active controller swap + restore.
    sim_full_touch_tap(200, 190, 15);
    assert(judian_tooltip.is_hovered && judian_tooltip.state == PARTS_STATE_HOVERED);
    ctrl_stack.active = 1; // temporary mid-frame dispatch
    ctrl_stack.active = 0; // restored before next PE_UpdateInputState
    fake_ticks += 16;
    PE_UpdateInputState(16);
    assert(judian_tooltip.is_hovered && judian_tooltip.state == PARTS_STATE_HOVERED);
    mouse_get_pos(&mx, &my);
    assert(mx == 200 && my == 190);

    // Scenario C: Same-controller button hide & part-number reuse suppress PartsEngine
    // hover on newly revealed parts while preserving mouse_get_pos() for hover-kept
    // inline popups (e.g. Rance 10 BattleCardButton@IsInsideButton).
    struct parts btn_old = { .no=20, .controller_no=0, .x=780, .y=480, .w=120, .h=60,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts btn_new = { .no=21, .controller_no=0, .x=780, .y=480, .w=120, .h=60,
        .enable_input=true, .visible=false, .clickable=true, .linked_from=-1 };
    scene_parts[7] = &btn_old;
    scene_parts[8] = &btn_new;
    nr_scene_parts = 9;
    sim_full_touch_tap(820, 500, 16);
    assert(part_clicks[20] == 1);
    btn_old.visible = false;
    btn_new.visible = true;
    fake_ticks += 16;
    PE_UpdateInputState(16);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    mouse_get_pos(&mx, &my);
    assert(mx == 820 && my == 500);
    assert(!btn_new.is_hovered && btn_new.state == PARTS_STATE_DEFAULT);

    // Part-number reuse: release #21 via parts_input_reset_part and keep #21 live as replacement.
    sim_full_touch_tap(820, 500, 17);
    assert(part_clicks[21] == 1);
    parts_input_reset_part(&btn_new);
    fake_ticks += 16;
    PE_UpdateInputState(16);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    mouse_get_pos(&mx, &my);
    assert(mx == 820 && my == 500);
    assert(!btn_new.is_hovered && btn_new.state == PARTS_STATE_DEFAULT);

    // A full screen transition upgrades PARTS_SUPPRESSED -> CLEARED, and a subsequent
    // same-controller part suppression never downgrades CLEARED back to PARTS_SUPPRESSED.
    input_clear_idle_touch_hover();
    assert(touch_hover_cleared == TOUCH_HOVER_CLEARED);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    input_suppress_idle_touch_parts_hover();
    assert(touch_hover_cleared == TOUCH_HOVER_CLEARED);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);

    // Scenario D: In-place controller replacement at SAME stack index (active=1, ids[1]: 1002 -> 1099).
    ctrl_stack.active = 1;
    PE_UpdateInputState(16);
    sim_full_touch_tap(1170, 685, 18);
    assert(member_back.is_hovered);
    ctrl_stack.ids[1] = 1099;
    fake_ticks += 16;
    PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!member_back.is_hovered && member_back.state == PARTS_STATE_DEFAULT);

    // Scenario E1: SDL out-of-order MOUSEBUTTONUP before FINGERUP.
    ctrl_stack.active = 2;
    PE_UpdateInputState(16);
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 20, 1170.0f / 1280.0f, 685.0f / 720.0f, true);
    sim_touch_down(1170, 685);
    fake_ticks += 16; PE_UpdateInputState(16);
    fake_ticks += 16; PE_UpdateInputState(16);
    // MOUSEBUTTONUP arrives while finger is still tracked as down.
    sim_touch_up(1170, 685);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(part_clicks[7] == 2);
    // Game switches back to MEMBER and calls EndInput/BeginInput before FINGERUP arrives.
    // Those calls must not clear hover by themselves (Rance 10 polls them every
    // loop); the ui_transition_gen change is detected on the next input poll.
    ctrl_stack.active = 1;
    parts_ctx_stub.ui_transition_gen++;
    PE_EndInput();
    PE_BeginInput();
    // FINGERUP arrives before next PE_UpdateInputState.
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 20, 1170.0f / 1280.0f, 685.0f / 720.0f, false);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(touch_hover_cleared && !pending_touch_hover_clear);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!member_back.is_hovered && member_back.state == PARTS_STATE_DEFAULT);

    // Scenario E2: Press-triggered screen switch while finger is STILL held down.
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 21, 1170.0f / 1280.0f, 685.0f / 720.0f, true);
    sim_touch_down(1170, 685);
    fake_ticks += 16; PE_UpdateInputState(16);
    fake_ticks += 16; PE_UpdateInputState(16); // pressed on member_back
    ctrl_stack.active = 0; // screen switches on press to JUDIAN
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(pending_touch_hover_clear);
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 21, 1170.0f / 1280.0f, 685.0f / 720.0f, false);
    sim_touch_up(1170, 685);
    fake_ticks += 16; PE_UpdateInputState(16); // release finishes -> pending clear fires
    assert(touch_hover_cleared && !pending_touch_hover_clear);
    fake_ticks += 16; PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!judian_next.is_hovered && judian_next.state == PARTS_STATE_DEFAULT);

    // Scenario F: Two-finger right-click tap on freshly switched screen does NOT resurrect hover.
    int rclicks_before = whole_clicks[VK_RBUTTON];
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 30, 1170.0f / 1280.0f, 685.0f / 720.0f, true);
    sim_touch_down(1170, 685);
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 31, 900.0f / 1280.0f, 400.0f / 720.0f, true);
    assert(touch_hover_cleared); // restored when finger 2 cancelled unobserved finger 1 press
    fake_ticks += 20;
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 31, 900.0f / 1280.0f, 400.0f / 720.0f, false);
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 30, 1170.0f / 1280.0f, 685.0f / 720.0f, false);
    for (int f = 0; f < 5; f++) {
        fake_ticks += 16;
        PE_UpdateInputState(16);
        assert(!judian_next.is_hovered && judian_next.state == PARTS_STATE_DEFAULT);
    }
    assert(whole_clicks[VK_RBUTTON] == rclicks_before + 1);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);

    // Scenario F2: Deliberate two-finger scrolling right after screen transition
    // restores pointer hit testing at the gesture centroid so wheelable parts
    // receive PARTS_MSG_MOUSE_WHEEL, then re-clears stale hover once lifted.
    struct parts wheel_list = { .no=30, .controller_no=0, .x=400, .y=200, .w=400, .h=320,
        .enable_input=true, .visible=true, .clickable=false, .wheelable=true, .linked_from=-1 };
    scene_parts[nr_scene_parts++] = &wheel_list;
    assert(touch_hover_cleared);
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 40, 600.0f / 1280.0f, 360.0f / 720.0f, true);
    sim_touch_down(600, 360);
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 41, 620.0f / 1280.0f, 360.0f / 720.0f, true);
    assert(touch_hover_cleared);
    SDL_MultiGestureEvent mg0 = { .numFingers=2, .x=610.0f / 1280.0f, .y=0.50f };
    SDL_MultiGestureEvent mg1 = { .numFingers=2, .x=610.0f / 1280.0f, .y=0.40f };
    handle_touch_multigesture(&mg0);
    handle_touch_multigesture(&mg1);
    assert(!touch_hover_cleared && pending_touch_hover_clear && touch_scroll_wheel_unobserved);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(part_wheels[30] == 1);
    mouse_clear_wheel();
    // Continuous scroll while fingers stay down keeps targeting the wheelable list.
    SDL_MultiGestureEvent mg2 = { .numFingers=2, .x=610.0f / 1280.0f, .y=0.36f };
    handle_touch_multigesture(&mg2);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(part_wheels[30] == 2);
    mouse_clear_wheel();
    // Same-frame flick + both fingers lifting still delivers wheel before clearing hover.
    SDL_MultiGestureEvent mg3 = { .numFingers=2, .x=610.0f / 1280.0f, .y=0.32f };
    handle_touch_multigesture(&mg3);
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 41, 620.0f / 1280.0f, 0.32f, false);
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 40, 600.0f / 1280.0f, 0.32f, false);
    // Hover must stay active until PE_UpdateInputState consumes the wheel gesture.
    assert(!touch_hover_cleared && pending_touch_hover_clear && touch_scroll_wheel_unobserved);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(part_wheels[30] == 3);
    mouse_clear_wheel();
    assert(touch_hover_cleared && !pending_touch_hover_clear && !touch_scroll_wheel_unobserved);
    fake_ticks += 16; PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);
    assert(!wheel_list.is_hovered && wheel_list.state == PARTS_STATE_DEFAULT);

    // Scenario G: Physical mouse & gamepad cursor are unaffected by screen transitions.
    has_synthetic_mouse_pos = false;
    touch_hover_cleared = TOUCH_HOVER_ACTIVE;
    pending_touch_hover_clear = TOUCH_HOVER_ACTIVE;
    fake_sdl_mouse_x = 1170;
    fake_sdl_mouse_y = 685;
    ctrl_stack.active = 1;
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16; PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == 1170 && my == 685);
    assert(member_back.is_hovered && member_back.state == PARTS_STATE_HOVERED);

    has_synthetic_mouse_pos = true;
    gamepad_cursor_active = true;
    synthetic_mouse_x = 1170;
    synthetic_mouse_y = 685;
    ctrl_stack.active = 0;
    parts_ctx_stub.ui_transition_gen++;
    fake_ticks += 16; PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == 1170 && my == 685);
    assert(judian_next.is_hovered && judian_next.state == PARTS_STATE_HOVERED);

    // Scenario H & I: Non-1:1 letterboxed viewport returns exact (-1, -1), mouse_set_pos restores,
    // and PE_SetEnableInput toggle clears idle touch hover.
    gamepad_cursor_active = false;
    sdl.viewport = (SDL_Rect){ 120, 0, 1520, 720 };
    synthetic_mouse_x = 120 + 1170;
    synthetic_mouse_y = 685;
    PE_SetEnableInput(false);
    PE_SetEnableInput(true);
    assert(touch_hover_cleared);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);

    mouse_set_pos(350, 350);
    assert(!touch_hover_cleared);
    mouse_get_pos(&mx, &my);
    assert(mx >= 349 && mx <= 351 && my >= 349 && my <= 351);

    // Focus loss also clears stale idle touch hover.
    reset_input_on_focus_loss();
    assert(touch_hover_cleared == TOUCH_HOVER_CLEARED);
    mouse_get_pos(&mx, &my);
    assert(mx == -1 && my == -1);

    // Scenario J: Rance 10 battle card skill menu (BattleCardButton + BattleCardButtonCollection).
    // Tapping a card hides its clickTargetParts on the same controller and fades in
    // LargeSkillButton parts over the card while OnUpdate() polls AFL_Mouse_GetPos()
    // every frame to keep the skill menu open while the pointer remains inside the card.
    sdl.viewport = (SDL_Rect){ 0, 0, 1280, 720 };
    ctrl_stack.active = 0;
    struct parts r10_card = { .no=40, .controller_no=0, .x=300, .y=200, .w=208, .h=312,
        .enable_input=true, .visible=true, .clickable=true, .linked_from=-1 };
    struct parts r10_skill0 = { .no=41, .controller_no=0, .x=310, .y=240, .w=188, .h=90,
        .enable_input=true, .visible=false, .clickable=true, .linked_from=-1 };
    struct parts r10_skill1 = { .no=42, .controller_no=0, .x=310, .y=350, .w=188, .h=90,
        .enable_input=true, .visible=false, .clickable=true, .linked_from=-1 };
    scene_parts[nr_scene_parts++] = &r10_card;
    scene_parts[nr_scene_parts++] = &r10_skill0;
    scene_parts[nr_scene_parts++] = &r10_skill1;
    fake_ticks += 16; PE_UpdateInputState(16);

    // 1. Tap Sill's card at (400, 290), overlapping where LargeSkillButton[0] will appear.
    sim_full_touch_tap(400, 290, 50);
    assert(part_clicks[40] == 1);
    r10_card.visible = false;
    r10_skill0.visible = true;
    r10_skill1.visible = true;

    // 2. Across idle frames, AFL_Mouse_GetPos() stays at (400, 290) so IsInsideButton()
    //    keeps the skill menu open, while PartsEngine hover on r10_skill0 stays suppressed.
    for (int f = 0; f < 10; f++) {
        fake_ticks += 16;
        PE_UpdateInputState(16);
        assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
        mouse_get_pos(&mx, &my);
        bool inside_card = (mx >= r10_card.x && mx <= r10_card.x + r10_card.w &&
                            my >= r10_card.y && my <= r10_card.y + r10_card.h);
        assert(mx == 400 && my == 290 && inside_card);
        assert(!r10_skill0.is_hovered && r10_skill0.state == PARTS_STATE_DEFAULT);
        assert(!r10_skill1.is_hovered && r10_skill1.state == PARTS_STATE_DEFAULT);
    }

    // 3. Two-finger right-click tap cancels the skill menu without flashing hover on skill0.
    int rclicks_j = whole_clicks[VK_RBUTTON];
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 51, 400.0f / 1280.0f, 290.0f / 720.0f, true);
    sim_touch_down(400, 290);
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 52, 700.0f / 1280.0f, 290.0f / 720.0f, true);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    fake_ticks += 20;
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 52, 700.0f / 1280.0f, 290.0f / 720.0f, false);
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 51, 400.0f / 1280.0f, 290.0f / 720.0f, false);
    for (int f = 0; f < 4; f++) {
        fake_ticks += 16;
        PE_UpdateInputState(16);
        assert(!r10_skill0.is_hovered && r10_skill0.state == PARTS_STATE_DEFAULT);
    }
    assert(whole_clicks[VK_RBUTTON] == rclicks_j + 1);
    r10_card.visible = true;
    r10_skill0.visible = false;
    r10_skill1.visible = false;

    // 4. Re-open under out-of-order MOUSEBUTTONUP before FINGERUP: still keeps (400, 290).
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 53, 400.0f / 1280.0f, 290.0f / 720.0f, true);
    sim_touch_down(400, 290);
    fake_ticks += 16; PE_UpdateInputState(16);
    fake_ticks += 16; PE_UpdateInputState(16);
    sim_touch_up(400, 290);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(part_clicks[40] == 2);
    r10_card.visible = false;
    r10_skill0.visible = true;
    r10_skill1.visible = true;
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(pending_touch_hover_clear == TOUCH_HOVER_PARTS_SUPPRESSED);
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 53, 400.0f / 1280.0f, 290.0f / 720.0f, false);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    fake_ticks += 16; PE_UpdateInputState(16);
    mouse_get_pos(&mx, &my);
    assert(mx == 400 && my == 290);
    assert(!r10_skill0.is_hovered && r10_skill0.state == PARTS_STATE_DEFAULT);

    // 5. Tapping LargeSkillButton[0] at the exact same (400, 290) clicks it on the first tap.
    sim_full_touch_tap(400, 290, 54);
    assert(part_clicks[41] == 1);
    r10_card.visible = true;
    r10_skill0.visible = false;
    r10_skill1.visible = false;
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    assert(!r10_card.is_hovered && r10_card.state == PARTS_STATE_DEFAULT);

    // 6. Tapping empty space outside the card moves mouse_get_pos() outside the card rect.
    sim_full_touch_tap(400, 290, 55);
    assert(part_clicks[40] == 3);
    r10_card.visible = false;
    r10_skill0.visible = true;
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    sim_full_touch_tap(100, 100, 56);
    mouse_get_pos(&mx, &my);
    assert(mx == 100 && my == 100);
    assert(!(mx >= r10_card.x && mx <= r10_card.x + r10_card.w &&
             my >= r10_card.y && my <= r10_card.y + r10_card.h));

    // 7. Two-finger scrolling from PARTS_SUPPRESSED delivers wheel events and restores
    //    PARTS_SUPPRESSED (not CLEARED) once lifted and consumed.
    r10_card.visible = true;
    r10_skill0.visible = false;
    sim_full_touch_tap(400, 290, 57);
    r10_card.visible = false;
    r10_skill0.visible = true;
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    int wheels_before_j = part_wheels[30];
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 58, 600.0f / 1280.0f, 360.0f / 720.0f, true);
    sim_touch_down(600, 360);
    fake_num_touch_fingers = 2;
    sim_finger_event(1, 59, 620.0f / 1280.0f, 360.0f / 720.0f, true);
    SDL_MultiGestureEvent mg_j0 = { .numFingers=2, .x=610.0f / 1280.0f, .y=0.50f };
    SDL_MultiGestureEvent mg_j1 = { .numFingers=2, .x=610.0f / 1280.0f, .y=0.40f };
    handle_touch_multigesture(&mg_j0);
    handle_touch_multigesture(&mg_j1);
    assert(touch_hover_cleared == TOUCH_HOVER_ACTIVE &&
           pending_touch_hover_clear == TOUCH_HOVER_PARTS_SUPPRESSED);
    fake_num_touch_fingers = 1;
    sim_finger_event(1, 59, 620.0f / 1280.0f, 0.40f, false);
    fake_num_touch_fingers = 0;
    sim_finger_event(1, 58, 600.0f / 1280.0f, 0.40f, false);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(part_wheels[30] == wheels_before_j + 1);
    mouse_clear_wheel();
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED &&
           pending_touch_hover_clear == TOUCH_HOVER_ACTIVE);
    fake_ticks += 16; PE_UpdateInputState(16);
    assert(!wheel_list.is_hovered && wheel_list.state == PARTS_STATE_DEFAULT);

    // 8. Rance 10 polls PE_BeginInput/PE_EndInput around its per-frame input
    //    loop. They must not upgrade a same-controller PARTS_SUPPRESSED hover
    //    to CLEARED, or the hover-kept battle skill menu closes on finger-up.
    int pos_before_loop_x = 0, pos_before_loop_y = 0;
    mouse_get_pos(&pos_before_loop_x, &pos_before_loop_y);
    assert(pos_before_loop_x != -1 && pos_before_loop_y != -1);
    PE_BeginInput();
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    PE_EndInput();
    assert(touch_hover_cleared == TOUCH_HOVER_PARTS_SUPPRESSED);
    mouse_get_pos(&mx, &my);
    assert(mx == pos_before_loop_x && my == pos_before_loop_y);
""", extra_helpers=helpers))


if __name__ == "__main__":
    unittest.main()
