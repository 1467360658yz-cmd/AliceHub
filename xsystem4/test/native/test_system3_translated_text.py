"""System 3 timed text and script layout, with an artificial Shift-JIS scenario."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]


class TranslatedTextTest(unittest.TestCase):
    def test_layout_and_timed_dialogue(self):
        code = r"""
#include "translated_text.h"
#include <cassert>
using namespace sys3_text;
int main()
{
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

    // Keep layout on the first/last draw, never trim internal word boundaries.
    line.collect(1, page, sizeof(page), 4, start, length);
    line.distribute(" A B C ", u8"　　あいう　");
    assert(line.take(1, 4, first) && first == u8"　　A ");
    assert(line.take(1, 11, second) && second == "B ");
    assert(line.take(1, 19, third) && third == u8"C　");
    assert(restore_spacing("", second) == "B ");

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
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            source = path / "test.cpp"
            source.write_text(code, encoding="utf-8")
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "cmake/system3"), str(source), "-o", str(path / "test")], check=True)
            subprocess.run([str(path / "test")], check=True)


if __name__ == "__main__":
    unittest.main()
