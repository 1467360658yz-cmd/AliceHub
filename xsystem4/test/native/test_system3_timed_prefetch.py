"""Check System 3's prefetch scanner against synthetic typewriter dialogue."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


SYS3 = Path(__file__).resolve().parents[3] / "cmake/system3"

STUBS = r"""
#include "translated_text.h"
#include <cassert>
using Uint32 = uint32_t;
Uint32 SDL_GetTicks() { return 10; }
int g_sys3_last_prefetch_page = -1, g_sys3_last_prefetch_start = -1;
Uint32 g_sys3_last_prefetch_ticks;
bool alicehub_sys3_is_prefetch_enabled() { return true; }
std::string payload;
void alicehub_sys3_prefetch_batch(const char *s, size_t n, bool blocking) {
    assert(!blocking);
    payload.assign(s, n);
}
bool ags_android_decode_sys3_text(std::string_view raw, bool, std::string &out) {
    // Keep bytes intact so a dropped or double-consumed byte is observable.
    out.assign(raw);
    return !out.empty();
}
struct NACT {
    struct { bool draw_hankaku = false; } screen, *ags = &screen;
    struct { int sys_ver = 3; } game_id;
    struct { int mblen(uint8_t c) { return c == 0x82 ? 2 : 1; } } enc, *encoding = &enc;
    struct {
        std::string data;
        int addr = 0;
        const uint8_t *raw_data() { return reinterpret_cast<const uint8_t*>(data.data()); }
        size_t raw_size() { return data.size(); }
        int cmd_addr() { return addr; }
        int page() { return 1; }
    } sco;
    bool is_message(uint8_t c) { return c == ' ' || (c & 0x80); }
    bool is_msgskip_active() { return false; }
    void prefetch_upcoming_paragraphs();
};
"""

CHECKS = r"""
void check(std::string script, std::string expected, int start = 0, int version = 3) {
    NACT n;
    n.sco.data = script;
    n.sco.addr = start;
    n.game_id.sys_ver = version;
    g_sys3_last_prefetch_page = -1;
    payload.clear();
    n.prefetch_upcoming_paragraphs();
    assert(payload == expected);
    assert(n.sco.addr == start && n.sco.data == script);
}
int main() {
    const std::string wait = "Y\x43\x7f\x54\x7f", dyn = "Y\x43\x7f\x82\x7f";
    const std::string a = "\x82\xa0", b = "\xb1\xa4", c = "\x82\xa2", d = "\xd0";
    const std::string timed = "  " + a + wait + b + wait + c + wait + d;
    const std::string key = "  " + a + b + c + d, sep(1, '\x1e');
    check(timed + "R" + timed + "A", key + sep + key);
    check(timed + wait + "G\xa6\x7f'next'A", key + sep + "next");
    check(timed + "@'unreachable'A", key);
    check(a + dyn + c + wait + d + "A", a + sep + c + sep + d);
    // A pending paragraph takes the first message. Only the suffix after Y
    // starts a timed group, also when scanning from that wait itself.
    const std::string rest = a + wait + b + wait + c + "A";
    check("'lead'R" + d + wait + rest, "lead\n" + d + sep + a + b + c);
    check(d + wait + rest, a + b + c, 1);
    check("$\xb0\xb0" + timed + "'label'$]", key + "label");
    check(timed, "  " + a, 0, 2);
    // A scan cut off inside the group must never enqueue a partial key.
    check("M" + std::string(12268, 'x') + ":" + timed, "");
}
"""


class TimedPrefetchTest(unittest.TestCase):
    def test_prefetch_keys_and_command_boundaries(self):
        source = (SYS3 / "CMakeLists.txt").read_text(encoding="utf-8")
        start = source.index("void NACT::prefetch_upcoming_paragraphs()")
        scanner = source[start:source.index("\n}", start) + 2]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "prefetch"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-I", str(SYS3),
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-no-pie",
                 "-x", "c++", "-", "-o", exe],
                input=STUBS + scanner + CHECKS, text=True, check=True,
            )
            subprocess.run([exe], timeout=10, check=True)


if __name__ == "__main__":
    unittest.main()
