"""System 3 timed text and script layout, with an artificial Shift-JIS scenario."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]


class TranslatedTextTest(unittest.TestCase):
    def test_layout_and_timed_dialogue(self):
        source = (ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        decode = source.index("int decode_utf8_next(std::string_view& sv)")
        wrap = source.index("code = decode_utf8_next(string);")
        code = r"""
#include "translated_text.h"
#include <cassert>
using namespace sys3_text;
@DECODE@

// Execute the AGS UTF-8 branch on the final line of a two-glyph text window.
int page_breaks(std::string_view string)
{
    const int effective_font_size = 16, wrap_right_x = 32;
    const bool draw_menu = false;
    struct { int origin_x = 0; } ctx;
    int dest_x = 0, pages = 0;
    auto advance_utf8_line = [&](bool more) { pages += more; dest_x = 0; return true; };
    while (!string.empty()) {
        int code;
        @WRAP@
        dest_x += code < 0x80 ? 8 : 16;
    }
    return pages;
}

int main()
{
    assert(page_breaks(restore_spacing("文 　", "译文")) == 0);
    assert(page_breaks(restore_spacing("文　", "译文")) == 0);
    assert(page_breaks(restore_spacing("文 　\n行", "译文\n字")) == 1);
    assert(page_breaks("译文长") == 1);
    assert(page_breaks("　译文") == 1);

    assert(restore_spacing(u8"　　原文　", "译文") == u8"　　译文　");
    assert(restore_spacing(u8"　字\n  文", u8"　新\n行") == u8"　新\n  行");
    assert(restore_spacing("text", "two\nlines") == "two\nlines");
    assert(restore_spacing("  word", "translated") == "  translated");

    // A punctuation mark can share a timed message, even mid-line.
    const uint8_t page[] = { ' ', ' ', 0x82, 0xa0, 'Y', 0x43, 0x7f, 0x54, 0x7f, 0xb1, 0xa4,
                            'Y', 0x43, 0x7f, 0x54, 0x7f, 0x82, 0xa2, 0xa1, 'A' };
    const std::string start(reinterpret_cast<const char*>(page), 4);
    auto length = [](uint8_t c) { return c == 0x82 ? 2 : 1; };
    TimedLine line;
    auto raw = line.collect(1, page, sizeof(page), 4, start, length);
    assert(raw == std::string("  \x82\xa0\xb1\xa4\x82\xa2\xa1", 9));
    line.distribute(u8"测试句子。");
    std::string first, second, third;
    assert(line.take(1, 4, first) && !first.empty());
    assert(line.take(1, 11, second) && !second.empty());
    assert(line.take(1, 19, third) && !third.empty());
    assert(first + second + third == u8"测试句子。");
    assert(!line.take(1, 19, third));

    // Three ASCII letters leave half an em. A wide separator must wrap with
    // the next word, even when the nominal reveal boundary falls after it.
    line.collect(1, page, sizeof(page), 4, start, length);
    line.distribute(u8"AAA　B");
    assert(line.take(1, 4, first) && line.take(1, 11, second) && line.take(1, 19, third));
    assert(first + second == "AAA" && third == u8"　B");
    assert(page_breaks(first + second + third) == 1);

    // Keep layout on the first/last draw, never trim internal word boundaries.
    line.collect(1, page, sizeof(page), 4, start, length);
    line.distribute(" A B C ", u8"　　あいう　");
    assert(line.take(1, 4, first) && first == u8"　　A");
    assert(line.take(1, 11, second) && second == " B");
    assert(line.take(1, 19, third) && third == u8" C　");
    assert(restore_spacing("", second) == " B");

    // Never collect through a variable expression, long delay, command or truncated glyph.
    uint8_t changed[sizeof(page)];
    for (int i : {4, 5, 6, 7, 8, 9}) {
        std::copy(std::begin(page), std::end(page), changed);
        changed[i] = i == 7 ? 0x7e : 'A';
        assert(line.collect(1, changed, sizeof(page), 4, start, length).empty());
    }
    assert(line.collect(1, page, 17, 4, start, length).empty());
    assert(line.collect(1, page, sizeof(page), 4, "long phrase", length).empty());
    line.collect(1, page, sizeof(page), 4, start, length);
    line.distribute("ab");
    assert(!line.take(2, 4, first)); // different scenario page
    assert(!line.take(1, 4, first));
    line.collect(1, page, sizeof(page), 4, start, length);
    line.distribute("");
    assert(line.take(1, 4, first) && first.empty()); // one raw fallback for entire sequence
    assert(!line.take(1, 12, second)); // wrong instruction boundary
}
"""
        code = code.replace("@DECODE@", source[decode:source.index("\n}", decode) + 2])
        code = code.replace("@WRAP@", source[wrap:source.index("\n\t\t} else {", wrap)])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            source = path / "test.cpp"
            source.write_text(code, encoding="utf-8")
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "cmake/system3"), str(source), "-o", str(path / "test")], check=True)
            subprocess.run([str(path / "test")], check=True)


if __name__ == "__main__":
    unittest.main()
