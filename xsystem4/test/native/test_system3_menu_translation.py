"""Run the Android System 1–3 menu queue and replay with a fixed-width font."""

import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
SYSTEM3 = ROOT / "cmake/system3"


def menu_harness():
    build = Path(os.environ.get("SYSTEM3_BUILD_DIR", ROOT.parent / "host-build/system3"))
    source = build / "ags_text.cpp"
    if not source.is_file():
        source = SYSTEM3 / "CMakeLists.txt"
    code = source.read_text(encoding="utf-8")

    def block(start, end="\n#endif"):
        begin = code.index(start)
        return code[begin:code.index(end, begin)]

    return (
        STUBS
        + block("struct PendingMenuDraw {", "TTF_Font* get_android_cjk_fallback_font")
        + block("bool has_translatable_cp(")
        + DRAW_START
        + block("std::string injected_utf8_storage;")
        + DRAW_END
        + block("void ags_android_clear_pending_menu_draws()\n{", "\n#endif\n\nvoid ags_pc98_font_unload")
        + CHECKS
    )


STUBS = r"""
#include "translated_text.h"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <tuple>
using uint8 = uint8_t;
struct SDL_Point { int x, y; };
struct { bool encoding = true; bool is_msgskip_active() { return false; } } engine, *g_nact = &engine;
bool alicehub_sys3_is_inject_enabled() { return true; }
std::string batch;
void alicehub_sys3_prefetch_batch(const char *text, size_t length, bool blocking) {
    assert(blocking && batch.empty());
    batch.assign(text, length);
}
char *alicehub_sys3_translate_for_inject(const char *text, bool) {
    if (!strcmp(text, "セーブ")) return strdup("存档");
    if (!strcmp(text, "欄")) return strdup("栏");
    assert(!strcmp(text, "ロード"));
    return nullptr;  // simulate a cache miss during replay
}
"""

DRAW_START = r"""
bool ags_android_decode_sys3_text(std::string_view raw, bool, std::string &utf8) {
    utf8 = raw;  // fixture uses a UTF-8 script
    std::vector<uint32_t> cps;
    while (!raw.empty()) cps.push_back(decode_utf8_next(raw));
    return has_translatable_cp(cps);
}
using Draw = std::tuple<std::string, int, int, int>;
std::vector<Draw> draws;
struct AGS {
    struct {
        SDL_Point pos = {2, 2};
        int font_size = 16, current_line_height = 16;
        uint8 font_color = 15;
    } menu;
    bool draw_menu = true, draw_hankaku = false;
    void draw_text(std::string_view string, bool = false) {
"""

DRAW_END = r"""
        assert(draw_menu);
        assert(draw_utf8 == (string == "存档" || string == "栏"));
        draws.emplace_back(string, menu.pos.x, menu.pos.y, menu.font_color);
        while (!string.empty()) {
            decode_utf8_next(string);
            menu.pos.x += menu.font_size;
        }
    }
};
"""

CHECKS = r"""
int main() {
    AGS ags;
    ags.draw_text("セー");
    ags.draw_text("ブ");
    ags.draw_text("1");
    ags.menu.pos = {2, 22};
    ags.draw_text("ロード");
    ags.menu.font_color = 7;
    ags.draw_text("欄");
    ags.draw_text("2");
    ags.menu.pos.x = 160;
    ags.draw_text("3");
    assert(draws.empty());  // digits must wait for the translated label width

    ags.draw_menu = false;
    ags.menu.pos = {2, 42};
    ags.menu.font_color = 9;
    ags.menu.font_size = 24;
    ags_android_flush_pending_menu_draws(&ags);
    assert(batch == "セーブ\x1eロード\x1e欄");
    const std::vector<Draw> expected = {
        {"存档", 2, 2, 15}, {"1", 34, 2, 15},
        {"ロード", 2, 22, 15}, {"栏", 50, 22, 7}, {"2", 66, 22, 7}, {"3", 160, 22, 7},
    };
    assert(draws == expected);
    assert(!ags.draw_menu && ags.menu.pos.x == 2 && ags.menu.pos.y == 42);
    assert(ags.menu.font_color == 9 && ags.menu.font_size == 24);
    ags_android_flush_pending_menu_draws(&ags);
    assert(draws == expected);
}
"""


class System3MenuTranslationTest(unittest.TestCase):
    def test_label_fragments_and_numeric_suffixes(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "menu"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-D__ANDROID__", "-I", SYSTEM3,
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-no-pie",
                 "-x", "c++", "-", "-o", exe],
                input=menu_harness(), text=True, check=True,
            )
            subprocess.run([exe], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
