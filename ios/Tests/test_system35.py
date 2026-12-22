"""Exercise iOS System 3 hooks without UIKit or game data."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_viewport import function

ROOT = Path(__file__).resolve().parents[2]


class System35Checks(unittest.TestCase):
    def compile_and_run(self, code):
        with tempfile.TemporaryDirectory() as temporary:
            source, binary = Path(temporary) / 'check.c', Path(temporary) / 'check'
            source.write_text(code)
            subprocess.run(['cc', '-DALICEHUB_IOS', '-Wall', '-Wextra', '-Werror',
                            str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], cwd=temporary, check=True)

    def test_modifier_detection_with_generic_scenario_archive(self):
        modifier = 'xsystem35/src/escalayer_modifier.c'
        source = (ROOT / modifier).read_text()
        game_enum = source[source.index('enum s35_mod_game {'):source.index('static pthread_mutex_t')]
        self.compile_and_run(r'''
#include <assert.h>
#include <ctype.h>
#include <stdbool.h>
#include <string.h>
''' + game_enum
    + function(modifier, 'static bool str_contains_icase(')
    + function(modifier, 'static enum s35_mod_game detect_sco_game(') + r'''
int main(void) {
    assert(detect_sco_game("ADISK.ALD", "kichikuou") == S35_GAME_KICHIKUOU);
    assert(detect_sco_game("ADISK.ALD", "kaerunyo") == S35_GAME_KAERUNYO);
    assert(detect_sco_game("ADISK.ALD", "escalayer") == S35_GAME_NONE);
    assert(detect_sco_game(NULL, "kichikuou") == S35_GAME_NONE);
    assert(detect_sco_game("KichikuRanceSA.ALD", NULL) == S35_GAME_KICHIKUOU);
    assert(detect_sco_game("ぱにょSA.ALD", "") == S35_GAME_KAERUNYO);
}
''')

    def test_virtual_stick_uses_configured_deadzone(self):
        bridge = 'xsystem35/src/alicehub_bridge.c'
        self.compile_and_run(r'''
#include <assert.h>
#include <math.h>
static struct { float deadzone; } gp_cfg;
''' + function(bridge, 'static float apply_deadzone(')
    + function(bridge, 'static void apply_virtual_stick_deadzone(') + r'''
int main(void) {
    float x = 0.2f, y = -0.2f;
    gp_cfg.deadzone = 0.45f;
    apply_virtual_stick_deadzone(&x, &y);
    assert(x == 0 && y == 0);

    x = 0.2f;
    y = -0.2f;
    gp_cfg.deadzone = 0.05f;
    apply_virtual_stick_deadzone(&x, &y);
    assert(x > 0 && x < 0.2f && y == -x);

    x = 1;
    y = -1;
    apply_virtual_stick_deadzone(&x, &y);
    assert(x == 1 && y == -1);
}
''')

    def test_restart_reallocates_scenario_stack_once(self):
        self.compile_and_run(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
static char stack[1024], *stack_buf, *stack_top;
static const char *sl_sco;
static bool sl_is_s380, allocated;
static size_t stack_size = sizeof(stack);
static void sl_jmpFar(int page) { assert(page == 0); sl_sco = "S380"; }
static void *alloc_stack(size_t size) { assert(!allocated && size == sizeof(stack)); allocated = true; return stack; }
static void free_stack(void *ptr) { assert(allocated && ptr == stack); allocated = false; }
#define malloc alloc_stack
#define free free_stack
#define NOMEMERR() abort()
''' + function('xsystem35/src/scenario.c', 'bool sl_init(') +
             function('xsystem35/src/scenario.c', 'bool sl_reinit(') + r'''
int main(void) {
    assert(sl_init() && allocated);
    assert(sl_reinit() && allocated && stack_top == stack && sl_is_s380);
}
''')

    def test_encoding_lock_clears_between_sessions(self):
        self.compile_and_run(r'''
#include <assert.h>
#include <stdbool.h>
typedef enum { SHIFT_JIS, UTF8, GBK } CharacterEncoding;
static CharacterEncoding default_encoding, current_encoding;
static bool encoding_locked;
static void sys_setCharacterEncoding(CharacterEncoding encoding) { current_encoding = encoding; }
''' + function('xsystem35/src/nact.c', 'void sys_setDefaultCharacterEncoding(') +
             function('xsystem35/src/nact.c', 'bool sys_isCharacterEncodingLocked(') +
             function('xsystem35/src/nact.c', 'void sys_resetCharacterEncoding(') + r'''
int main(void) {
    sys_setDefaultCharacterEncoding(GBK, true);
    sys_setDefaultCharacterEncoding(UTF8, false);
    assert(sys_isCharacterEncodingLocked());
    sys_resetCharacterEncoding();
    assert(!sys_isCharacterEncodingLocked());
    assert(default_encoding == SHIFT_JIS && current_encoding == SHIFT_JIS);
}
''')

    def test_background_audio_and_render_flush(self):
        self.compile_and_run(r'''
#include <assert.h>
typedef int SDL_bool;
static int gfx_renderer, step;
static void SDL_RenderFlush(int renderer) { (void)renderer; assert(step++ == 0); }
static void msgskip_syncFile(void) { assert(step++ == 1); }
static void mixer_pause_all(int paused) { assert(step++ == (paused ? 2 : 0)); }
static void mixer_retry_audio_device(void) { assert(step++ == 1); }
''' + function('xsystem35/src/gfx_video.c', 'static void ios_background_changed(') + r'''
int main(void) {
    ios_background_changed(1); assert(step == 3);
    step = 0; ios_background_changed(0); assert(step == 2);
}
''')

    def test_crash_log_missing_invalid_and_valid_path(self):
        self.compile_and_run(r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
static struct { int current_page, current_addr; } state = {42, 123}, *nact = &state;
''' + function('xsystem35/src/system.c', 'void sys_write_crash_log(') + r'''
int main(void) {
    unsetenv("XSYSTEM4_CRASH_LOG_PATH"); sys_write_crash_log(NULL);
    setenv("XSYSTEM4_CRASH_LOG_PATH", "", 1); sys_write_crash_log(NULL);
    setenv("XSYSTEM4_CRASH_LOG_PATH", "missing/crash.log", 1); sys_write_crash_log(NULL);
    setenv("XSYSTEM4_CRASH_LOG_PATH", "crash.log", 1); sys_write_crash_log("test error");
    FILE *file = fopen("crash.log", "r"); assert(file);
    char text[512] = {0}; assert(fread(text, 1, sizeof(text)-1, file)); fclose(file);
    assert(strstr(text, "Timestamp   : epoch:") && strstr(text, "test error") && strstr(text, "Page: 42 Address: 0x7b"));
}
''')

    def test_font_defaults_precede_profile_overrides(self):
        source = (ROOT / 'xsystem35/src/xsystem35.c').read_text()
        start = source.index('\tconst char *gothic = getenv(')
        end = source.index('#endif', start)
        self.assertLess(end, source.index('\tload_profile();', start))
        self.compile_and_run(r'''
#include <assert.h>
#include <stdlib.h>
#include <string.h>
enum { FONT_GOTHIC, FONT_MINCHO };
static const char *fontname_tt[] = {"default-gothic", "default-mincho"};
static void defaults(void) {
''' + source[start:end] + r'''
}
int main(void) {
    unsetenv("XSYSTEM35_FONT_GOTHIC"); setenv("XSYSTEM35_FONT_MINCHO", "", 1);
    defaults(); assert(!strcmp(fontname_tt[FONT_GOTHIC], "default-gothic"));
    assert(!strcmp(fontname_tt[FONT_MINCHO], "default-mincho"));
    setenv("XSYSTEM35_FONT_GOTHIC", "/bundle/MTLc3m.ttf", 1);
    setenv("XSYSTEM35_FONT_MINCHO", "/bundle/mincho.ttf", 1);
    defaults(); assert(!strcmp(fontname_tt[FONT_GOTHIC], "/bundle/MTLc3m.ttf"));
    assert(!strcmp(fontname_tt[FONT_MINCHO], "/bundle/mincho.ttf"));
}
''')

    def test_kichikuou_unlimited_actions_and_version_probing(self):
        modifier = 'xsystem35/src/escalayer_modifier.c'
        self.compile_and_run(r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef uint16_t vmvar_t;
typedef enum { DRIFILE_SCO = 0 } DRIFILETYPE;
typedef struct { int size; char *data; } dridata;
struct VarRef { int var; int page; int index; };
struct VarPage { int size; vmvar_t *value; };

static vmvar_t sysVar[4096];
static struct VarPage varPage[256];
static vmvar_t page1_mem[2048];
static bool v102_bound = false;
static bool mock_has_history = true;
static uint8_t mock_p13_buf[128];
static int mock_p13_len = 0;
static uint8_t mock_p12_buf[64];
static int mock_p12_len = 0;

static struct {
    bool kr_probed;
    int kr_gold, kr_month, kr_week, kr_cmd_base, kr_sub_base;
} esc_cache;

static bool esc_valid_var(int idx) { return idx >= 0 && idx < 4096; }
static bool ald_exists(DRIFILETYPE type, int no) {
    assert(type == DRIFILE_SCO && no == 201);
    return mock_has_history;
}
static dridata *ald_getdata(DRIFILETYPE type, int no) {
    assert(type == DRIFILE_SCO);
    dridata *d = calloc(1, sizeof(*d));
    if (no == 13 && mock_p13_len > 0) {
        d->data = (char *)mock_p13_buf;
        d->size = mock_p13_len;
        return d;
    }
    if (no == 12 && mock_p12_len > 0) {
        d->data = (char *)mock_p12_buf;
        d->size = mock_p12_len;
        return d;
    }
    free(d);
    return NULL;
}
static void ald_freedata(dridata *d) { free(d); }
static vmvar_t *v_ref_indexed(int var, int index, struct VarRef *ref) {
    if (var == 102 && v102_bound) {
        ref->var = var;
        ref->page = 1;
        ref->index = 19 * 52 + index;
        return varPage[1].value + ref->index;
    }
    ref->var = var;
    ref->page = 0;
    ref->index = var + index;
    return sysVar + ref->index;
}
static int v_boundSliceSize(const struct VarRef *ref) {
    return (ref->page == 1 && ref->index == 19 * 52) ? 52 : 0;
}

''' + function(modifier, 'static bool kr_probe_command_sco(')
    + function(modifier, 'static bool kr_probe_main_sco(')
    + function(modifier, 'static void kr_ensure_vars_sdl_thread_locked(')
    + function(modifier, 'static void kr_reset_actions_locked(') + r'''

static void emit_cmd_init(uint8_t *dst, int cmd_base, int sub_base) {
    for (int k = 0; k < 7; k++) {
        int v = cmd_base + k;
        dst[k * 5 + 0] = 0x21;
        dst[k * 5 + 1] = (uint8_t)(0xc0 | ((v >> 8) & 0x3f));
        dst[k * 5 + 2] = (uint8_t)(v & 0xff);
        dst[k * 5 + 3] = 0x41;
        dst[k * 5 + 4] = 0x7f;
    }
    for (int k = 0; k < 2; k++) {
        int v = sub_base + k;
        int off = (7 + k) * 5;
        dst[off + 0] = 0x21;
        dst[off + 1] = (uint8_t)(0xc0 | ((v >> 8) & 0x3f));
        dst[off + 2] = (uint8_t)(v & 0xff);
        dst[off + 3] = 0x41;
        dst[off + 4] = 0x7f;
    }
}

static void emit_main_gold(uint8_t *dst, int gold_var) {
    dst[0] = 0x21; dst[1] = 0xc0; dst[2] = 0xa5;
    dst[3] = (uint8_t)(0xc0 | ((gold_var >> 8) & 0x3f));
    dst[4] = (uint8_t)(gold_var & 0xff);
    dst[5] = 0x7f; dst[6] = 0x25; dst[7] = 0x4d; dst[8] = 0x7f;
}

int main(void) {
    varPage[1].size = 2048;
    varPage[1].value = page1_mem;

    /* 1. CN / Reissue bytecode probe -> gold=522, month=546, week=547, cmd=550, sub=687 */
    memset(&esc_cache, 0, sizeof(esc_cache));
    mock_has_history = false; /* prove bytecode wins over fallback heuristic */
    memset(mock_p13_buf, 0x90, 8);
    emit_cmd_init(mock_p13_buf + 8, 550, 687);
    mock_p13_len = 8 + 45;
    memset(mock_p12_buf, 0x00, 4);
    emit_main_gold(mock_p12_buf + 4, 522);
    mock_p12_len = 4 + 9;
    kr_ensure_vars_sdl_thread_locked();
    assert(esc_cache.kr_gold == 522 && esc_cache.kr_month == 546 && esc_cache.kr_week == 547);
    assert(esc_cache.kr_cmd_base == 550 && esc_cache.kr_sub_base == 687);

    /* 2. Safe no-op when V102 is not yet bound (title screen before SET.SCO). */
    v102_bound = false;
    sysVar[554] = 0;
    kr_reset_actions_locked();
    assert(sysVar[554] == 0);

    /* 3. Safe no-op when V102 is bound but no active ally exists yet (all 0). */
    v102_bound = true;
    memset(page1_mem, 0, sizeof(page1_mem));
    kr_reset_actions_locked();
    assert(sysVar[554] == 0);

    /* 4. Active campaign: flip V102[1..50] 2->1 only, preserve 0/1/slot0/slot51 and V90/V91,
     *    and reset the 8 TEST.SCO command flags while leaving +3 (帝都建筑) untouched. */
    int v102 = 19 * 52;
    int v90 = 12 * 52;
    int v91 = 13 * 52;
    page1_mem[v102 + 0] = 2;  /* unused slot 0: must NOT touch */
    page1_mem[v102 + 1] = 2;  /* Rance acted -> 1 */
    page1_mem[v102 + 2] = 1;  /* ready -> stays 1 */
    page1_mem[v102 + 3] = 0;  /* dead/absent -> stays 0 */
    page1_mem[v102 + 50] = 2; /* mercenary slot 50 acted -> 1 */
    page1_mem[v102 + 51] = 2; /* temp battle slot 51: must NOT touch */
    page1_mem[v90 + 1] = 15;  /* Commander HP: must NOT be modified */
    page1_mem[v91 + 1] = 100;
    for (int v = 550; v <= 556; v++) sysVar[v] = 0;
    sysVar[687] = 0;
    sysVar[688] = 0;

    kr_reset_actions_locked();
    assert(page1_mem[v102 + 0] == 2);
    assert(page1_mem[v102 + 1] == 1);
    assert(page1_mem[v102 + 2] == 1);
    assert(page1_mem[v102 + 3] == 0);
    assert(page1_mem[v102 + 50] == 1);
    assert(page1_mem[v102 + 51] == 2);
    assert(page1_mem[v90 + 1] == 15 && page1_mem[v91 + 1] == 100);
    assert(sysVar[550] == 1 && sysVar[551] == 1 && sysVar[552] == 1);
    assert(sysVar[553] == 0); /* 帝都建筑 omitted intentionally */
    assert(sysVar[554] == 1 && sysVar[555] == 1 && sysVar[556] == 1);
    assert(sysVar[687] == 1 && sysVar[688] == 1);

    /* 5. 1996 JP original bytecode probe -> gold=519, month=538, week=539, cmd=542, sub=679 */
    memset(&esc_cache, 0, sizeof(esc_cache));
    mock_has_history = true; /* prove bytecode wins */
    emit_cmd_init(mock_p13_buf, 542, 679);
    mock_p13_len = 45;
    emit_main_gold(mock_p12_buf, 519);
    mock_p12_len = 9;
    for (int v = 542; v <= 548; v++) sysVar[v] = 0;
    sysVar[679] = 0;
    sysVar[680] = 0;
    page1_mem[v102 + 1] = 2;

    kr_reset_actions_locked();
    assert(esc_cache.kr_gold == 519 && esc_cache.kr_month == 538 && esc_cache.kr_week == 539);
    assert(page1_mem[v102 + 1] == 1);
    assert(sysVar[542] == 1 && sysVar[543] == 1 && sysVar[544] == 1);
    assert(sysVar[545] == 0);
    assert(sysVar[546] == 1 && sysVar[547] == 1 && sysVar[548] == 1);
    assert(sysVar[679] == 1 && sysVar[680] == 1);
    return 0;
}
''')


if __name__ == '__main__':
    unittest.main()
