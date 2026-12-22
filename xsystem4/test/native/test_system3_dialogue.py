"""Host regression for Android System 1–3 paragraph swaps and script lookahead."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]


def dialogue_code():
    # The same C++ blocks are available before the optional engine build.
    build = Path(os.environ.get("SYSTEM3_BUILD_DIR", ROOT.parent / "host-build/system3"))
    source = build / "nact.cpp"
    if not source.is_file():
        source = ROOT / "cmake/system3/CMakeLists.txt"
    code = source.read_text(encoding="utf-8")
    state = code[code.index("struct Sys3InjectParaBuf {"):]
    methods = code[code.index("void NACT::flush_inject_paragraph("):]
    return state[:state.index("} // namespace")] + methods[:methods.index("\n#endif")]


STUBS = r"""
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "translated_text.h"

using Uint32 = uint32_t;
Uint32 ticks, ready;
Uint32 SDL_GetTicks() { return ticks; }
void alicehub_sys3_idle_wait_ms(Uint32 ms) { ticks += ms; }
void SDL_PumpEvents() {}
void system3_drain_stale_taps_after_wait() {}
void ags_android_clear_pending_menu_draws() {}
bool alicehub_sys3_is_inject_enabled() { return true; }
bool alicehub_sys3_is_prefetch_enabled() { return true; }
char *alicehub_sys3_begin_inject(const char*, bool, bool *pending) {
    *pending = true;
    return nullptr;
}
char *alicehub_sys3_poll_inject(const char*, bool *running) {
    *running = ticks < ready;
    return *running ? nullptr : strdup("T");
}
std::string prefetched;
void alicehub_sys3_prefetch_batch(const char *s, size_t n, bool) { prefetched.assign(s, n); }
bool ags_android_decode_sys3_text(std::string_view s, bool, std::string &out) {
    out = s;
    return !s.empty();
}

struct AGS {
    struct TextContext {
        struct { int x, y; } pos;
        int font_size = 16;
        void newline() { pos.x = 24; pos.y += font_size + 2; }
    } text;
    bool draw_hankaku = false;
    int dest_screen = 0;
    uint8_t pixels[2][480][640] = {};
    uint8_t get_pixel(int s, int x, int y) { return pixels[s][y][x]; }
    void set_pixel(int s, int x, int y, uint8_t c) { pixels[s][y][x] = c; }
    bool get_text_window_rect(int, int *l, int *t, int *r, int *b) {
        *l = 24; *t = 332; *r = 599; *b = 391;
        return true;
    }
    void draw(std::string_view s) {
        // One marked pixel per glyph, spaced at the engine's default size.
        for (char c : s) {
            set_pixel(dest_screen, text.pos.x, text.pos.y, c);
            text.pos.x += text.font_size;
        }
    }
    bool return_text_line(int) { text.newline(); return false; }
    void draw_push(int) {}
    void update_screen() {}
} screen;
void ags_android_draw_raw_no_inject(AGS *a, std::string_view raw, bool) { a->draw(raw); }
void ags_android_draw_prebuilt_utf8(AGS *a, std::string_view src, std::string_view tr, bool) {
    assert(src == "RAW");
    a->draw(tr);
}
struct NACT {
    AGS *ags = &screen;
    bool terminate = false;
    int text_window = 1;
    struct { int sys_ver = 3; } game_id;
    struct Encoding { int mblen(unsigned char) { return 1; } } enc, *encoding = &enc;
    struct {
        // G VAR[38] followed by a message. 0xa6 is also a valid kana byte.
        const uint8_t *raw_data() { return (const uint8_t*)"G\xa6\x7f'next'A"; }
        size_t raw_size() { return 10; }
        int cmd_addr() { return 0; }
        int current_addr() { return 1; }
        int page() { return 1; }
    } sco;
    bool is_message(uint8_t c) { return c == ' ' || (c & 0x80); }
    bool is_msgskip_active() { return false; }
    void cmd_a() { abort(); }
    void flush_inject_paragraph(bool);
    void prefetch_upcoming_paragraphs();
};
"""

CHECKS = r"""
void check(int x, int y, int dest, Uint32 latency, bool expect_swap = true) {
    NACT nact;
    ticks = 0;
    ready = latency;
    screen.dest_screen = dest;
    screen.text.pos = {x, y};
    screen.set_pixel(dest, x + 16, y, '#');
    g_sys3_para_buf.active = true;
    g_sys3_para_buf.raw_lines = {"RAW"};
    nact.flush_inject_paragraph(true);
    assert(prefetched == "next");
    assert(ticks < 100 && screen.get_pixel(dest, x + 16, y) == 'A');
    screen.set_pixel(0, 10, 20, '!');
    ticks = ready;
    assert(sys3_poll_async_swap(&screen, 1, false) == expect_swap);
    assert(screen.get_pixel(dest, x, y) == (expect_swap ? 'T' : 'R'));
    assert(screen.get_pixel(dest, x + 16, y) == (expect_swap ? '#' : 'A'));
    assert(screen.get_pixel(dest, x + 32, y) == (expect_swap ? 0 : 'W'));
    assert(screen.get_pixel(0, 10, 20) == '!');
}
int main() {
    check(0, 164, 0, 140);     // T positioned the cursor outside the window
    check(584, 334, 0, 140);   // final glyphs cross the right edge
    check(24, 334, 1, 140);    // hidden drawing plane
    check(24, 334, 0, 36000);  // still within the configured 60s network limit
    // Loading a save can land at an identical page and offset in another run.
    const uint8_t text[] = {0xb1, 'Y', 0x43, 0x7f, 0x54, 0x7f, 0xb2,
                           'Y', 0x43, 0x7f, 0x54, 0x7f, 0xb3};
    assert(!g_sys3_timed_line.collect(1, text, sizeof(text), 1, "\xb1", [](uint8_t) {return 1;}).empty());
    g_sys3_timed_line.distribute("abc");
    std::string part;
    assert(g_sys3_timed_line.take(1, 1, part) && part == "a");
    sys3_reset_inject_state();
    assert(!g_sys3_timed_line.take(1, 7, part));
    check(24, 334, 0, 66000, false);  // expired replies must leave the original intact
}
"""


class System3DialogueTest(unittest.TestCase):
    def test_swap_and_prefetch(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "dialogue"
            subprocess.run(
                ["g++", "-std=c++17", "-I", str(ROOT / "cmake/system3"), "-O1", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all", "-no-pie", "-x", "c++", "-", "-o", exe],
                input=STUBS + dialogue_code() + CHECKS, text=True, check=True,
            )
            subprocess.run([exe], timeout=10, check=True)
