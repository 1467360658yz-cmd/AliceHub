"""Exercise Android lookahead against a counted SCO decoder and AIN converter."""
from pathlib import Path
import subprocess
import tempfile
import unittest


MESSAGE = Path(__file__).resolve().parents[3] / "xsystem35" / "src" / "message.c"


class TranslationPrefetchTests(unittest.TestCase):
    def test_disabled_and_duplicate_windows_do_no_decoding(self):
        src = MESSAGE.read_text(encoding="utf-8")

        def section(start, stop):
            begin = src.index(start)
            return src[begin:src.index(stop, begin)]

        code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t Uint32;
enum { S35_MAX_PREFETCH = 32, S35_PARA_MAX_LINES = 6, S35_PARA_MAX_UTF8_BYTES = 1500 };
static struct {
    struct { const char **msg; int msgnum; } ain;
    int encoding;
} state, *nact = &state;
static uint8_t page[] = { 'X', 'X', 'X' }, *sl_sco = page;
static int cursor, scans, conversions, batches;
static bool enabled;
static Uint32 ticks = 100;
static bool texthook_android_is_prefetch_enabled(void) { return enabled; }
static bool msgskip_isSkipping(void) { return false; }
static Uint32 SDL_GetTicks(void) { return ticks; }
static int sl_getPage(void) { return 1; }
static int sl_getIndex(void) { return cursor; }
static int sl_getPageSize(void) { return sizeof(page); }
static int sys_getHankakuMode(void) { return 0; }
static bool s35_is_prefetch_boundary_byte(uint8_t b) { return true; }
static char *s35_normalize_to_utf8(const char *raw, int enc, int mode) {
    conversions++;
    return strdup(raw);
}
static bool s35_scan_sco_segment(int pos, int limit, int size, int min_mb, int mode,
                                 char **utf, int *next, int *first_mb) {
    scans++;
    *utf = strdup("dialogue");
    *next = limit;
    if (first_mb) *first_mb = 2;
    return true;
}
static void texthook_android_prefetch_batch(const char *payload, size_t len, bool blocking) {
    assert(len && !blocking);
    batches++;
}
"""
        code += section("static int s35_last_prefetch_page", "static char *s35_normalize_to_utf8")
        code += section("void msg_prefetchAinMessages", "static bool s35_is_prefetch_boundary_byte")
        code += section("static void s35_prefetch_upcoming_messages_ex", "static void s35_prefetch_upcoming_messages(void)")
        code += r"""
int main(void) {
    const char *messages[] = { "dialogue" };
    state.ain.msg = messages;
    state.ain.msgnum = 1;
    msg_prefetchAinMessages(0);
    s35_prefetch_upcoming_messages_ex(true);
    assert(!conversions && !scans && !batches);

    enabled = true;
    msg_prefetchAinMessages(0);
    assert(conversions == 1 && batches == 1);
    state.ain.msg = NULL;
    state.ain.msgnum = 0;
    s35_prefetch_upcoming_messages_ex(false);
    s35_prefetch_upcoming_messages_ex(true);
    assert(scans == 1 && batches == 2);
    cursor++;
    s35_prefetch_upcoming_messages_ex(false);
    assert(scans == 1);
    s35_prefetch_upcoming_messages_ex(true);
    assert(scans == 2);
    ticks += 3000;
    s35_prefetch_upcoming_messages_ex(false);
    assert(scans == 3 && batches == 4);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "prefetch"
            subprocess.run(["cc", "-std=gnu11", "-Wall", "-Werror", "-x", "c", "-", "-o", exe],
                           input=code, text=True, check=True)
            subprocess.run([exe], check=True)
