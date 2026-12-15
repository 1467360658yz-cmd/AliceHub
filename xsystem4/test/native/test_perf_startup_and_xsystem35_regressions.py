#!/usr/bin/env python3
"""Native C regression & performance tests for Batch C (N7-N11):
xsystem4 startup/misc optimizations + xsystem35 I/O & rendering optimizations.

Covers:
- N7 (system4.c): single ain_open/decompress preload reuse and in-place UTF-8->GBK
  conversion parity (functions, globals + aliased global_initvals, structures,
  messages/strings with cow flags, libraries, filenames, scenario labels, enums,
  and rebuilt hashtables) for both SJIS and UTF-8 AIN files under ASan.
- N7 (draw.c): shared render.v.glsl compiled ONCE, lazy compilation of specialized
  2D draw shaders on first use, exact pixel rendering, and clean recompilation
  across an unshared replacement GLES 3.0 context reset under real Mesa GLES.
- N8 (dri.c): O(1) startup seeks (<= 6 seeks for a 500-entry ALD), in-memory otbl
  bounds checking, truncated boundary detection, and lazy per-entry header
  validation in dri_getdata() under ASan.
- N9 (ecopy.c): ecopy_step_22_direct and ecopy_step_23_direct bit-exact pixel
  equivalence vs reference 2x2 SDL_BlitSurface across odd/even dimensions,
  1/2/3/4 bpp formats, disjoint/overlapping rects, and out-of-bounds clipping.
- N9 (gfx_draw.c): dirty-rect coalescing across 40 gfx_updateArea() strips into a
  single SDL_UpdateTexture() covering the exact union rect in gfx_updateScreen(),
  8bpp palette expansion, redraw-handler pre-flush, texture-change full upload,
  and ASan-clean gfx_resetDrawState().
- N10 (DrawRipple.c): persistent pixel buffer reuse across frames (0 reallocs for
  stable dimensions, growth on larger sprite, reuse on shrink) + ASan-clean free.
- N10 (3d/renderer.c): s3de_sort_keys scratch buffer reuse across frames and clean
  release when the last renderer is freed, plus no per-mesh sampler uniform churn.
- N10 (modifier.c & modifier_extra.inc): O(1) global/struct member lookup cache
  hits (positive & negative), automatic & explicit invalidation on AIN reload or
  same-address reuse, and ex_r06_locks / ex_t3g_locks single-lookup parity.
- N10 (filecheck.c): directory listing cache (50 lookups -> 1 opendir), cache
  invalidation on fc_open('w'), fc_remove_case_variants, fc_backup_oldfile,
  external unlink detection via access(), and ASan-clean fc_fini().
- N10 (font.c & gfx_image.c): Android/Win32 rw_font_cache single-buffer sharing,
  ttc_sc_cache + idempotent ASan-clean font_fini(), and gfx_drawImage16 direct
  RGB565->XRGB8888 bit-exact equivalence with clipping.
- N11 (savedata.c): AIN < 6.0 gsave_write uses compression level 1 and produces an
  encrypted RFC 1950 zlib stream whose round-trip gsave_read() and decompressed
  payload match compression level 9 byte-for-byte.
"""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = ROOT.parent
X35_ROOT = REPO_ROOT / "xsystem35"
CC = os.environ.get("CC", "cc")


def pkg_flags(*libs: str, mode: str = "--cflags") -> list[str]:
    out = subprocess.check_output(["pkg-config", mode, *libs], text=True)
    return out.split()


def extract_function_block(path: Path, anchor: str) -> str:
    src = path.read_text(encoding="utf-8")
    idx = src.index(anchor)
    start = src.rfind("\n", 0, idx) + 1
    brace = src.index("{", start)
    depth = 1
    end = brace + 1
    while depth:
        ch = src[end]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        end += 1
    return src[start:end]


def extract_between(path: Path, start_marker: str, end_marker: str) -> str:
    src = path.read_text(encoding="utf-8")
    s = src.index(start_marker)
    e = src.index(end_marker, s)
    return src[s:e]


def run_c_binary(
    code: str,
    extra_srcs: list[Path],
    cflags: list[str],
    ldflags: list[str],
    *,
    asan: bool = True,
    env: dict[str, str] | None = None,
    cwd: Path | None = None,
) -> subprocess.CompletedProcess:
    with tempfile.TemporaryDirectory(prefix="perf_batch_c_") as tmp:
        td = Path(tmp)
        harness = td / "harness.c"
        exe = td / "test_bin"
        harness.write_text(code, encoding="utf-8")
        cmd = [CC, "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-function"]
        if asan:
            cmd += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        cmd += cflags
        cmd += [str(harness), *(str(p) for p in extra_srcs)]
        cmd += ["-o", str(exe)]
        cmd += ldflags
        res_c = subprocess.run(cmd, capture_output=True, text=True)
        if res_c.returncode != 0:
            raise AssertionError(
                f"Compile failed ({res_c.returncode}):\nCMD: {' '.join(cmd)}\nSTDERR:\n{res_c.stderr}"
            )
        run_env = os.environ.copy()
        if asan:
            run_env.setdefault("ASAN_OPTIONS", "detect_leaks=1:halt_on_error=1")
        if env:
            run_env.update(env)
        res_r = subprocess.run(
            [str(exe)],
            cwd=str(cwd or td),
            env=run_env,
            capture_output=True,
            text=True,
        )
        if res_r.returncode != 0:
            raise AssertionError(
                f"Binary failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}"
            )
        return res_r


def build_rich_ain(utf8_mode: bool) -> bytes:
    """Build a realistic AI2-compressed v5 .ain containing non-ASCII names/strings/messages/globals/structs/hlls/filenames."""
    AIN_VOID = 0
    AIN_INT = 10
    AIN_STRING = 12

    def enc(s: str) -> bytes:
        return s.encode("utf-8" if utf8_mode else "cp932")

    raw = bytearray()
    raw += b"VERS" + struct.pack("<I", 5)
    raw += b"KEYC" + struct.pack("<I", 0)
    raw += b"CODE" + struct.pack("<I", 0)

    # FUNC: 2 functions (one ASCII, one non-ASCII with non-ASCII local var)
    funcs = [
        (b"NULL", []),
        (enc("测试函数" if utf8_mode else "テスト関数"), [enc("局部变量" if utf8_mode else "変数一")]),
    ]
    raw += b"FUNC" + struct.pack("<I", len(funcs))
    for fname, fvars in funcs:
        raw += struct.pack("<I", 0)
        raw += fname + b"\x00"
        raw += struct.pack("<i", 0)  # is_label (1 < v < 7)
        raw += struct.pack("<ii", AIN_VOID, -1)
        raw += struct.pack("<ii", 0, len(fvars))
        raw += struct.pack("<i", 0)  # crc (comes BEFORE vars in AIN > 1!)
        for vname in fvars:
            raw += vname + b"\x00"
            raw += struct.pack("<iii", AIN_INT, -1, 0)

    # GLOB: 2 globals (one int, one string with non-ASCII initval)
    raw += b"GLOB" + struct.pack("<I", 2)
    raw += enc("全局整数" if utf8_mode else "全体数値") + b"\x00"
    raw += struct.pack("<iiii", AIN_INT, -1, 0, 0)
    raw += enc("全局文本" if utf8_mode else "全体文字") + b"\x00"
    raw += struct.pack("<iiii", AIN_STRING, -1, 0, 0)

    # GSET: string initval for global 1 (aliased by distribute_initvals!)
    raw += b"GSET" + struct.pack("<I", 1)
    raw += struct.pack("<ii", 1, AIN_STRING)
    raw += enc("初始中文字符串" if utf8_mode else "初期文字列") + b"\x00"

    # STRT: 1 struct with non-ASCII name and member
    raw += b"STRT" + struct.pack("<I", 1)
    raw += enc("角色数据" if utf8_mode else "キャラ情報") + b"\x00"
    raw += struct.pack("<ii", -1, -1)  # ctor, dtor
    raw += struct.pack("<I", 1)  # nr_members
    raw += enc("体力值" if utf8_mode else "体力") + b"\x00"
    raw += struct.pack("<iii", AIN_INT, -1, 0)

    # MSG0: 12 messages (including ASCII + non-ASCII + mixed legacy SJIS byte in UTF-8 AIN)
    msgs = [b""]
    for i in range(10):
        msgs.append(enc(f"对话消息{i}：欢迎来到测试世界" if utf8_mode else f"メッセージ{i}：テスト世界へようこそ"))
    if utf8_mode:
        # Also include a legacy SJIS sequence mixed into a UTF-8 AIN (must survive without corruption)
        msgs.append("テスト".encode("cp932"))
    raw += b"MSG0" + struct.pack("<I", len(msgs))
    for m in msgs:
        raw += m + b"\x00"

    raw += b"MAIN" + struct.pack("<i", 0)
    raw += b"MSGF" + struct.pack("<i", -1)

    # HLL0: 1 library with non-ASCII arg name
    raw += b"HLL0" + struct.pack("<I", 1)
    raw += b"TestLib\x00" + struct.pack("<I", 1)
    raw += b"DoWork\x00" + struct.pack("<ii", AIN_VOID, 1)
    raw += enc("参数名" if utf8_mode else "引数名") + b"\x00" + struct.pack("<i", AIN_INT)

    raw += b"SWI0" + struct.pack("<I", 0)
    raw += b"GVER" + struct.pack("<I", 100)

    # SLBL: 1 scenario label
    raw += b"SLBL" + struct.pack("<I", 1)
    raw += enc("剧情标签" if utf8_mode else "ラベル一") + b"\x00" + struct.pack("<I", 0)

    # STR0: strings
    strs = [b"", b"ASCII_ONLY", enc("字符串常量测试" if utf8_mode else "定数文字列テスト")]
    raw += b"STR0" + struct.pack("<I", len(strs))
    for s in strs:
        raw += s + b"\x00"

    # FNAM: 1 filename
    raw += b"FNAM" + struct.pack("<I", 1)
    raw += enc("脚本文件.jaf" if utf8_mode else "スクリプト.jaf") + b"\x00"

    comp = zlib.compress(bytes(raw), 1)
    return b"AI2\x00\x00\x00\x00\x00" + struct.pack("<II", len(raw), len(comp)) + comp


def build_ald(entries: list[tuple[int, str, bytes]]) -> bytes:
    """Build a valid single-volume ALD archive for xsystem35 dri.c."""
    entries = sorted(entries, key=lambda x: x[0])
    max_no = entries[-1][0]
    nr_slots = max_no + 1
    ofssize = (((len(entries) + 2) * 3) + 255) & ~255
    linksize = ((nr_slots * 3) + 255) & ~255
    otbl = bytearray(ofssize)
    ltbl = bytearray(linksize)

    def put_u24(buf, off, val):
        buf[off] = val & 0xFF
        buf[off + 1] = (val >> 8) & 0xFF
        buf[off + 2] = (val >> 16) & 0xFF

    put_u24(otbl, 0, ofssize >> 8)
    cur = ofssize + linksize
    body = bytearray()
    for i, (no, name, data) in enumerate(entries):
        put_u24(otbl, (i + 1) * 3, cur >> 8)
        ltbl[no * 3] = 1
        ltbl[no * 3 + 1] = (i + 1) & 0xFF
        ltbl[no * 3 + 2] = ((i + 1) >> 8) & 0xFF
        eh = bytearray(32)
        struct.pack_into("<II", eh, 0, 32, len(data))
        nb = name.encode("ascii")[:15]
        eh[16 : 16 + len(nb)] = nb
        body += eh + data
        total = 32 + len(data)
        pad = ((total + 255) & ~255) - total
        body += b"\x00" * pad
        cur += total + pad

    put_u24(otbl, (len(entries) + 1) * 3, cur >> 8)
    body += b"\x00" * 256
    return bytes(otbl) + bytes(ltbl) + bytes(body)


def find_gles_env():
    sdl2_inc = os.environ.get("SDL2_INCLUDE", "/usr/include/SDL2")
    cglm_inc = os.environ.get("CGLM_INCLUDE", "/usr/include")
    gles_inc = os.environ.get("GLES_INCLUDE", "/usr/include")
    if not (Path(sdl2_inc) / "SDL.h").exists():
        return None
    if not (Path(cglm_inc) / "cglm/cglm.h").exists():
        return None
    if not (Path(gles_inc) / "GLES3/gl3.h").exists():
        return None
    return sdl2_inc, cglm_inc, gles_inc


class BatchCPerfAndXSystem35RegressionTests(unittest.TestCase):
    # ------------------------------------------------------------------
    # N7a: xsystem4/src/system4.c single-load AIN preload & UTF-8 parity
    # ------------------------------------------------------------------
    def test_n7_system4_single_ain_preload_and_inplace_utf8_parity(self):
        sys4_c = ROOT / "src/system4.c"
        ain_content_fn = extract_function_block(sys4_c, "static bool ain_content_is_utf8(")
        preload_block = extract_between(
            sys4_c,
            "static struct ain *preloaded_ain = NULL;",
            "static char *resolve_configured_ain_path(",
        )
        should_enable_fn = extract_function_block(sys4_c, "static bool should_enable_utf8_for_ain(")

        with tempfile.TemporaryDirectory(prefix="n7_ain_") as td:
            td_path = Path(td)
            sjis_path = td_path / "game_sjis.ain"
            utf8_path = td_path / "game_utf8.ain"
            sjis_path.write_bytes(build_rich_ain(utf8_mode=False))
            utf8_path.write_bytes(build_rich_ain(utf8_mode=True))

            harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system4.h"
#include "system4/ain.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "xsystem4.h"

struct config config = {{ .text_encoding = TEXT_ENCODING_AUTO }};

static int g_ain_open_calls = 0;
struct ain *__real_ain_open(const char *path, int *error);
struct ain *__wrap_ain_open(const char *path, int *error) {{
    g_ain_open_calls++;
    return __real_ain_open(path, error);
}}

{ain_content_fn}
{preload_block}
{should_enable_fn}

static void assert_ains_equal(struct ain *a, struct ain *b) {{
    assert(a->nr_functions == b->nr_functions);
    for (int i = 0; i < a->nr_functions; i++) {{
        assert(strcmp(a->functions[i].name, b->functions[i].name) == 0);
        assert(a->functions[i].nr_vars == b->functions[i].nr_vars);
        for (int j = 0; j < a->functions[i].nr_vars; j++)
            assert(strcmp(a->functions[i].vars[j].name, b->functions[i].vars[j].name) == 0);
        // Rebuilt function hashtable lookup must match!
        assert(ain_get_function(a, a->functions[i].name) == ain_get_function(b, b->functions[i].name));
    }}
    assert(a->nr_globals == b->nr_globals);
    for (int i = 0; i < a->nr_globals; i++) {{
        assert(strcmp(a->globals[i].name, b->globals[i].name) == 0);
        assert(a->globals[i].has_initval == b->globals[i].has_initval);
        if (a->globals[i].has_initval && a->globals[i].type.data == AIN_STRING) {{
            assert(strcmp(a->globals[i].initval.s, b->globals[i].initval.s) == 0);
        }}
    }}
    assert(a->nr_initvals == b->nr_initvals);
    for (int i = 0; i < a->nr_initvals; i++) {{
        if (a->global_initvals[i].data_type == AIN_STRING) {{
            int gidx = a->global_initvals[i].global_index;
            assert(a->global_initvals[i].string_value == a->globals[gidx].initval.s);
            assert(strcmp(a->global_initvals[i].string_value, b->global_initvals[i].string_value) == 0);
        }}
    }}
    assert(a->nr_structures == b->nr_structures);
    for (int i = 0; i < a->nr_structures; i++) {{
        assert(strcmp(a->structures[i].name, b->structures[i].name) == 0);
        assert(ain_get_struct(a, a->structures[i].name) == ain_get_struct(b, b->structures[i].name));
        assert(a->structures[i].nr_members == b->structures[i].nr_members);
        for (int j = 0; j < a->structures[i].nr_members; j++)
            assert(strcmp(a->structures[i].members[j].name, b->structures[i].members[j].name) == 0);
    }}
    assert(a->nr_messages == b->nr_messages);
    for (int i = 0; i < a->nr_messages; i++) {{
        assert(a->messages[i]->size == b->messages[i]->size);
        assert(a->messages[i]->cow == b->messages[i]->cow);
        assert(memcmp(a->messages[i]->text, b->messages[i]->text, (size_t)a->messages[i]->size + 1) == 0);
    }}
    assert(a->nr_libraries == b->nr_libraries);
    for (int i = 0; i < a->nr_libraries; i++) {{
        assert(strcmp(a->libraries[i].name, b->libraries[i].name) == 0);
        for (int j = 0; j < a->libraries[i].nr_functions; j++) {{
            for (int k = 0; k < a->libraries[i].functions[j].nr_arguments; k++)
                assert(strcmp(a->libraries[i].functions[j].arguments[k].name,
                              b->libraries[i].functions[j].arguments[k].name) == 0);
        }}
    }}
    assert(a->nr_scenario_labels == b->nr_scenario_labels);
    for (int i = 0; i < a->nr_scenario_labels; i++)
        assert(strcmp(a->scenario_labels[i].name, b->scenario_labels[i].name) == 0);
    assert(a->nr_strings == b->nr_strings);
    for (int i = 0; i < a->nr_strings; i++) {{
        assert(a->strings[i]->size == b->strings[i]->size);
        assert(a->strings[i]->cow == b->strings[i]->cow);
        assert(memcmp(a->strings[i]->text, b->strings[i]->text, (size_t)a->strings[i]->size + 1) == 0);
    }}
    assert(a->nr_filenames == b->nr_filenames);
    for (int i = 0; i < a->nr_filenames; i++)
        assert(strcmp(a->filenames[i], b->filenames[i]) == 0);
}}

static struct ain *run_startup_load(const char *path, bool *out_utf8) {{
    int err = AIN_SUCCESS;
    bool use_utf8 = should_enable_utf8_for_ain(path);
    sys4_set_source_utf8(use_utf8);
    sys4_set_text_gbk(use_utf8);
    *out_utf8 = use_utf8;

    struct ain *a = NULL;
    if (preloaded_ain && preloaded_ain_path && !strcmp(preloaded_ain_path, path)) {{
        a = preloaded_ain;
        preloaded_ain = NULL;
        clear_preloaded_ain();
        if (sys4_source_is_utf8)
            ain_convert_source_utf8_in_place(a);
    }} else {{
        clear_preloaded_ain();
        a = ain_open(path, &err);
    }}
    assert(a != NULL);
    return a;
}}

int main(void) {{
    const char *sjis_path = "{sjis_path}";
    const char *utf8_path = "{utf8_path}";
    int err = AIN_SUCCESS;

    // 1. SJIS AIN: single ain_open(), not UTF-8, matches fresh ain_open()
    g_ain_open_calls = 0;
    bool is_utf8 = true;
    struct ain *a_sjis = run_startup_load(sjis_path, &is_utf8);
    assert(!is_utf8);
    assert(g_ain_open_calls == 1);
    struct ain *ref_sjis = __real_ain_open(sjis_path, &err);
    assert(ref_sjis != NULL);
    assert_ains_equal(a_sjis, ref_sjis);
    ain_free(a_sjis);
    ain_free(ref_sjis);

    // 2. UTF-8 AIN: single ain_open(), detected UTF-8, in-place conversion matches fresh UTF-8 ain_open() bit-for-bit!
    g_ain_open_calls = 0;
    is_utf8 = false;
    struct ain *a_utf8 = run_startup_load(utf8_path, &is_utf8);
    assert(is_utf8);
    assert(g_ain_open_calls == 1);
    sys4_set_source_utf8(true);
    sys4_set_text_gbk(true);
    struct ain *ref_utf8 = __real_ain_open(utf8_path, &err);
    assert(ref_utf8 != NULL);
    assert_ains_equal(a_utf8, ref_utf8);
    // Verify Chinese text actually converted from UTF-8 to GBK (not left as raw UTF-8)
    assert(a_utf8->messages[1]->size < (int)strlen("对话消息0：欢迎来到测试世界"));
    // Verify mixed legacy SJIS message survived intact
    assert(a_utf8->messages[11]->size == 6);
    ain_free(a_utf8);
    ain_free(ref_utf8);

    puts("PASS: N7 system4 single-load AIN preload & UTF-8 in-place conversion parity");
    return 0;
}}
"""
            libsys4_srcs = [
                ROOT / "subprojects/libsys4/src/ain.c",
                ROOT / "subprojects/libsys4/src/instructions.c",
                ROOT / "subprojects/libsys4/src/hashtable.c",
                ROOT / "subprojects/libsys4/src/string.c",
                ROOT / "subprojects/libsys4/src/utfsjis.c",
                ROOT / "subprojects/libsys4/src/system.c",
                ROOT / "subprojects/libsys4/src/file.c",
                ROOT / "subprojects/libsys4/src/mt19937int.c",
                ROOT / "subprojects/libsys4/src/zlib.c",
            ]
            res = run_c_binary(
                harness,
                libsys4_srcs,
                cflags=[
                    f"-I{ROOT / 'include'}",
                    f"-I{ROOT / 'subprojects/libsys4/include'}",
                    *pkg_flags("zlib"),
                ],
                ldflags=["-Wl,--wrap=ain_open", *pkg_flags("zlib", mode="--libs"), "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N7 system4 single-load AIN", res.stdout)

    # ------------------------------------------------------------------
    # N7b: xsystem4/src/draw.c shared VS + lazy compile + GL reset (GLES3)
    # ------------------------------------------------------------------
    def test_n7_draw_shared_vs_lazy_compile_and_gl_reset_gles3(self):
        gles = find_gles_env()
        if not gles:
            self.skipTest("Mesa GLES3 / SDL2 / cglm headers not available")
        sdl2_inc, cglm_inc, gles_inc = gles

        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <GLES3/gl3.h>

#include "system4.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "xsystem4.h"

struct config config = {
    .view_width = 128,
    .view_height = 128,
    .game_name = "draw-lazy-test",
};

void sys_error(const char *fmt, ...) { (void)fmt; abort(); }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void sys_message(const char *fmt, ...) { (void)fmt; }
void *_xmalloc(size_t size, const char *func) { (void)func; void *p = malloc(size ? size : 1); assert(p); return p; }
void *_xcalloc(size_t n, size_t size, const char *func) { (void)func; void *p = calloc(n ? n : 1, size ? size : 1); assert(p); return p; }
void *_xrealloc(void *ptr, size_t size, const char *func) { (void)func; void *p = realloc(ptr, size ? size : 1); assert(p); return p; }
char *_xstrdup(const char *s, const char *func) { (void)func; char *p = strdup(s); assert(p); return p; }
char *sjis2utf(const char *s, size_t len) { (void)len; return strdup(s ? s : ""); }
char *sjis_filename2utf(const char *s, size_t len) { (void)len; return strdup(s ? s : ""); }
char *gamedir_path(const char *path) { return strdup(path ? path : ""); }
void handle_events(void) {}
void modifier_on_frame(void) {}
void gfx_font_init(void) {}
void gfx_font_fini(void) {}
void icon_init(void) {}
void icon_fini(void) {}

static int g_vs_compiles = 0;
static int g_fs_compiles = 0;
static char g_last_fs[128] = "";

GLuint __real_gfx_load_shader_file(const char *path, GLenum type, const char *defines);
GLuint __wrap_gfx_load_shader_file(const char *path, GLenum type, const char *defines) {
    if (type == GL_VERTEX_SHADER && path && strstr(path, "render.v.glsl"))
        g_vs_compiles++;
    else if (type == GL_FRAGMENT_SHADER && path) {
        g_fs_compiles++;
        snprintf(g_last_fs, sizeof(g_last_fs), "%s", path);
    }
    return __real_gfx_load_shader_file(path, type, defines);
}

static void verify_lazy_flow(void) {
    // Immediately after init/reset: render.v.glsl compiled ONCE, only copy.f.glsl compiled eagerly!
    assert(g_vs_compiles == 1);
    assert(g_fs_compiles == 1);
    assert(strstr(g_last_fs, "copy.f.glsl") != NULL);

    Texture src = {0}, dst = {0};
    uint8_t src_px[8 * 8 * 4];
    for (int i = 0; i < 8 * 8; i++) {
        src_px[i * 4 + 0] = 200;
        src_px[i * 4 + 1] = 100;
        src_px[i * 4 + 2] = 50;
        src_px[i * 4 + 3] = 180;
    }
    gfx_init_texture_with_pixels(&src, 8, 8, src_px);
    gfx_init_texture_rgba(&dst, 8, 8, (SDL_Color){ 10, 20, 30, 255 });

    // 1. Eager copy_shader: 0 new compiles
    gfx_copy(&dst, 0, 0, &src, 0, 0, 8, 8);
    assert(g_vs_compiles == 1 && g_fs_compiles == 1);

    // 2. First gfx_fill: lazily compiles fill.f.glsl reusing shared render.v.glsl
    gfx_fill(&dst, 0, 0, 8, 8, 12, 34, 56);
    assert(g_vs_compiles == 1 && g_fs_compiles == 2);
    assert(strstr(g_last_fs, "fill.f.glsl") != NULL);
    SDL_Color px = gfx_get_pixel(&dst, 4, 4);
    assert(px.r == 12 && px.g == 34 && px.b == 56);

    // Repeat gfx_fill: 0 new compiles
    gfx_fill(&dst, 0, 0, 8, 8, 65, 43, 21);
    assert(g_vs_compiles == 1 && g_fs_compiles == 2);
    px = gfx_get_pixel(&dst, 4, 4);
    assert(px.r == 65 && px.g == 43 && px.b == 21);

    // 3. First gfx_copy_grayscale: lazily compiles copy_grayscale.f.glsl reusing shared VS
    gfx_copy_grayscale(&dst, 0, 0, &src, 0, 0, 8, 8);
    assert(g_vs_compiles == 1 && g_fs_compiles == 3);
    assert(strstr(g_last_fs, "copy_grayscale.f.glsl") != NULL);
    px = gfx_get_pixel(&dst, 4, 4);
    assert(px.r == px.g && px.g == px.b && px.r > 80 && px.r < 170);

    // 4. First gfx_copy_stretch_blend_straight_alpha: lazily compiles copy_straight_alpha.f.glsl
    gfx_copy_stretch_blend_straight_alpha(&dst, 0, 0, 8, 8, &src, 0, 0, 8, 8);
    assert(g_vs_compiles == 1 && g_fs_compiles == 4);
    assert(strstr(g_last_fs, "copy_straight_alpha.f.glsl") != NULL);

    // 5. First gfx_copy_width_blur: compiles inline box_blur FS reusing shared VS (render.v.glsl still == 1!)
    gfx_copy_width_blur(&dst, 0, 0, &src, 0, 0, 8, 8, 2);
    assert(g_vs_compiles == 1);
    px = gfx_get_pixel(&dst, 4, 4);
    assert(abs((int)px.r - 200) <= 1 && abs((int)px.g - 100) <= 1 && abs((int)px.b - 50) <= 1);

    // 6. First gfx_fill_amap_gradation_ud: lazily compiles fill_amap_gradation_ud.f.glsl
    gfx_fill_amap_gradation_ud(&dst, 0, 0, 8, 8, 20, 220);
    assert(g_vs_compiles == 1 && g_fs_compiles == 5);
    assert(strstr(g_last_fs, "fill_amap_gradation_ud.f.glsl") != NULL);
    SDL_Color top = gfx_get_pixel(&dst, 4, 0);
    SDL_Color bot = gfx_get_pixel(&dst, 4, 7);
    assert(bot.a > top.a + 100);

    gfx_delete_texture(&dst);
    gfx_delete_texture(&src);
    assert(glGetError() == GL_NO_ERROR);
}

int main(void) {
    gfx_init();
    verify_lazy_flow();

    // Simulate replacement unshared GLES context reset (Android/iOS background recovery)
    g_vs_compiles = 0;
    g_fs_compiles = 0;
    g_last_fs[0] = '\0';
    gfx_release_context_backup();
    SDL_GLContext old_ctx = sdl.gl.context;
    assert(SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0) == 0);
    SDL_GLContext rep_ctx = SDL_GL_CreateContext(sdl.window);
    assert(rep_ctx && rep_ctx != old_ctx);
    gfx_restore_window();

    // After GL reset, lazy shaders must all reset and recompile cleanly on demand!
    verify_lazy_flow();

    SDL_GL_DeleteContext(old_ctx);
    puts("PASS: N7 draw.c shared VS + lazy shader compilation + GLES3 context reset");
    return 0;
}
"""
        env = os.environ.copy()
        env["SDL_VIDEODRIVER"] = "offscreen"
        env.pop("LIBGL_ALWAYS_SOFTWARE", None)
        res = run_c_binary(
            harness,
            [ROOT / "src/video.c", ROOT / "src/draw.c", ROOT / "src/shader_cache.c"],
            cflags=[
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                f"-I{sdl2_inc}", f"-I{cglm_inc}", f"-I{gles_inc}",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'subprojects/libsys4/include'}",
            ],
            ldflags=[
                "-Wl,--gc-sections",
                "-Wl,--wrap=gfx_load_shader_file",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lm",
            ],
            asan=False,
            env=env,
        )
        self.assertIn("PASS: N7 draw.c shared VS", res.stdout)

    # ------------------------------------------------------------------
    # N8: xsystem35/src/dri.c O(1) startup seeks & lazy validation
    # ------------------------------------------------------------------
    def test_n8_dri_startup_seek_count_bounds_and_lazy_validation(self):
        with tempfile.TemporaryDirectory(prefix="n8_dri_") as td:
            td_path = Path(td)
            # 1. Valid 500-entry ALD
            entries = [(i, f"E{i:04d}.DAT", bytes([(i * 17 + k) & 0xFF for k in range(32 + (i % 64))])) for i in range(500)]
            valid_bytes = build_ald(entries)
            valid_path = td_path / "valid.ald"
            valid_path.write_bytes(valid_bytes)

            # 2. Corrupt otbl: entry 250 offset beyond filesize
            oob_otbl = bytearray(valid_bytes)
            oob_otbl[251 * 3 : 251 * 3 + 3] = (0xFFFFFF).to_bytes(3, "little")
            oob_path = td_path / "oob_otbl.ald"
            oob_path.write_bytes(bytes(oob_otbl))

            # 3. Truncated last entry payload (boundary spot-check must reject)
            trunc_path = td_path / "trunc_last.ald"
            trunc_path.write_bytes(valid_bytes[:-410])

            # 4. Corrupted middle entry header (entry 250 claims ptr=4 < 8):
            #    dri_init succeeds in O(1), dri_getdata(250) lazily rejects (returns NULL),
            #    while valid neighbors 249 and 251 still read cleanly!
            mid_corrupt = bytearray(valid_bytes)
            mid_off = (mid_corrupt[251 * 3] | (mid_corrupt[251 * 3 + 1] << 8) | (mid_corrupt[251 * 3 + 2] << 16)) << 8
            struct.pack_into("<II", mid_corrupt, mid_off, 4, 16)  # invalid header ptr < 8
            mid_path = td_path / "mid_corrupt.ald"
            mid_path.write_bytes(bytes(mid_corrupt))

            config_h = td_path / "config.h"
            config_h.write_text('#define VERSION "1.7.3"\n#define ENABLE_SDL 1\n', encoding="utf-8")

            harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dri.h"

void sys_message(int lv, char *format, ...) {{ (void)lv; (void)format; }}
void sys_error(char *format, ...) {{ (void)format; abort(); }}
void sys_show_message_box(int type, const char *title, const char *msg) {{ (void)type; (void)title; (void)msg; }}

static int g_fseek_count = 0;
int __real_fseek(FILE *stream, long offset, int whence);
int __wrap_fseek(FILE *stream, long offset, int whence) {{
    g_fseek_count++;
    return __real_fseek(stream, offset, whence);
}}

static void free_dridata(dridata *dd) {{
    if (!dd) return;
    free(dd->data_raw);
    free(dd);
}}

static void close_drifiles(drifiles *d) {{
    if (!d) return;
    for (int i = 0; i < DRIFILEMAX; i++) {{
        if (d->fp[i]) fclose(d->fp[i]);
        free(d->fnames[i]);
    }}
    free(d->link);
    free(d->offset);
    free(d);
}}

int main(void) {{
    // 1. 500-entry ALD must initialize in O(1) disk seeks (<= 6, vs 500+ previously)
    const char *f1[1] = {{ "{valid_path}" }};
    g_fseek_count = 0;
    drifiles *d = dri_init(f1, 1, false);
    assert(d != NULL);
    assert(g_fseek_count <= 6);
    assert(d->maxno == 499);

    int checks[] = {{ 0, 1, 249, 250, 499 }};
    for (size_t ci = 0; ci < sizeof(checks) / sizeof(checks[0]); ci++) {{
        int idx = checks[ci];
        dridata *dd = dri_getdata(d, idx);
        assert(dd != NULL);
        int expected_len = 32 + (idx % 64);
        assert(dd->size == expected_len);
        for (int k = 0; k < expected_len; k++)
            assert((uint8_t)dd->data[k] == (uint8_t)((idx * 17 + k) & 0xFF));
        free_dridata(dd);
    }}
    close_drifiles(d);

    // 2. Out-of-bounds otbl entry rejected cleanly
    assert(dri_init_optional("{oob_path}", false) == NULL);

    // 3. Truncated last entry rejected at startup by boundary spot-check
    assert(dri_init_optional("{trunc_path}", false) == NULL);

    // 4. Corrupted middle entry: O(1) init succeeds, dri_getdata lazily rejects bad entry,
    //    neighbors remain valid!
    g_fseek_count = 0;
    drifiles *dm = dri_init_optional("{mid_path}", false);
    assert(dm != NULL);
    assert(g_fseek_count <= 6);
    assert(dri_getdata(dm, 250) == NULL);
    dridata *n1 = dri_getdata(dm, 249);
    dridata *n2 = dri_getdata(dm, 251);
    assert(n1 != NULL && n2 != NULL);
    assert((uint8_t)n1->data[0] == (uint8_t)((249 * 17) & 0xFF));
    assert((uint8_t)n2->data[0] == (uint8_t)((251 * 17) & 0xFF));
    free_dridata(n1);
    free_dridata(n2);
    close_drifiles(dm);

    printf("PASS: N8 dri.c O(1) startup (%d seeks for 500 entries) + bounds + lazy header check\\n", g_fseek_count);
    return 0;
}}
"""
            res = run_c_binary(
                harness,
                [X35_ROOT / "src/dri.c"],
                cflags=[
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=["-Wl,--wrap=fseek", "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N8 dri.c O(1) startup", res.stdout)

    def test_n8_ald_overlay_malformed_interior_falls_back_to_base(self):
        with tempfile.TemporaryDirectory(prefix="n8_ald_ov_") as td:
            td_path = Path(td)
            (td_path / "config.h").write_text('#define VERSION "1.7.3"\n#define ENABLE_SDL 1\n', encoding="utf-8")

            base_bytes = build_ald([
                (0, "BASE0.CG", b"BASE_PAYLOAD_ZERO"),
                (1, "BASE1.CG", b"BASE_PAYLOAD_MIDDLE_SAFE"),
                (2, "BASE2.CG", b"BASE_PAYLOAD_TWO"),
            ])
            ov_raw = bytearray(build_ald([
                (0, "OV0.CG", b"OVERLAY_ZERO"),
                (1, "OV1.CG", b"OVERLAY_BROKEN_MID"),
                (2, "OV2.CG", b"OVERLAY_TWO"),
            ]))
            # Corrupt interior entry 1 header (ptr=4 < 8) while boundary entries 0 and 2 remain valid!
            mid_off = (ov_raw[2 * 3] | (ov_raw[2 * 3 + 1] << 8) | (ov_raw[2 * 3 + 2] << 16)) << 8
            struct.pack_into("<II", ov_raw, mid_off, 4, 16)

            base_path = td_path / "base.ald"
            ov_path = td_path / "overlay.ald"
            base_path.write_bytes(base_bytes)
            ov_path.write_bytes(bytes(ov_raw))

            harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ald_manager.h"

extern void ald_fini(void);
void sys_message(int lv, char *format, ...) {{ (void)lv; (void)format; }}
void sys_error(char *format, ...) {{ (void)format; abort(); }}
void sys_show_message_box(int type, const char *title, const char *msg) {{ (void)type; (void)title; (void)msg; }}

static void check_mode(bool base_mmap, bool ov_mmap) {{
    const char *base_files[1] = {{ "{base_path}" }};
    ald_init(DRIFILE_CG, base_files, 1, base_mmap);
    ald_init_overlay(DRIFILE_CG, "{ov_path}", ov_mmap);

    // Entry 0: valid overlay overrides base
    dridata *d0 = ald_getdata(DRIFILE_CG, 0);
    assert(d0 != NULL && d0->size == (int)strlen("OVERLAY_ZERO"));
    assert(memcmp(d0->data, "OVERLAY_ZERO", (size_t)d0->size) == 0);
    ald_freedata(d0);

    // Entry 2: valid overlay overrides base
    dridata *d2 = ald_getdata(DRIFILE_CG, 2);
    assert(d2 != NULL && d2->size == (int)strlen("OVERLAY_TWO"));
    assert(memcmp(d2->data, "OVERLAY_TWO", (size_t)d2->size) == 0);
    ald_freedata(d2);

    // Entry 1: malformed interior overlay header MUST fall back to base entry 1!
    for (int iter = 0; iter < 3; iter++) {{
        dridata *d1 = ald_getdata(DRIFILE_CG, 1);
        assert(d1 != NULL && d1->size == (int)strlen("BASE_PAYLOAD_MIDDLE_SAFE"));
        assert(memcmp(d1->data, "BASE_PAYLOAD_MIDDLE_SAFE", (size_t)d1->size) == 0);
        ald_freedata(d1);
    }}

    ald_fini();
}}

int main(void) {{
    check_mode(false, false);
    check_mode(true, true);
    check_mode(false, true);
    check_mode(true, false);
    puts("PASS: N8 ald_getdata overlay malformed interior falls back to base (all 4 mmap/cache combos)");
    return 0;
}}
"""
            res = run_c_binary(
                harness,
                [
                    X35_ROOT / "src/dri.c",
                    X35_ROOT / "src/ald_manager.c",
                    X35_ROOT / "src/cache.c",
                    X35_ROOT / "src/mmap.c",
                ],
                cflags=[
                    "-DALICEHUB_IOS",
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=["-lm"],
                asan=True,
            )
            self.assertIn("PASS: N8 ald_getdata overlay malformed interior", res.stdout)

    # ------------------------------------------------------------------
    # N9a: xsystem35/src/ecopy.c direct pixel copy exact equivalence
    # ------------------------------------------------------------------
    def test_n9_ecopy22_23_direct_pixel_equivalence_and_clipping(self):
        with tempfile.TemporaryDirectory(prefix="n9_ecopy_") as td:
            td_path = Path(td)
            (td_path / "config.h").write_text('#define VERSION "1.7.3"\n#define ENABLE_SDL 1\n', encoding="utf-8")
            ecopy_helpers = extract_between(
                X35_ROOT / "src/ecopy.c",
                "static bool ecopy_lock_surface(",
                "static int eCopyArea22(",
            )
            harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"

{ecopy_helpers}

static void ref_step_22(SDL_Surface *sf, int sx, int sy, int w, int h, int dx, int dy, int step) {{
    int x0 = (step == 0) ? 0 : 2;
    int x1 = (step == 0) ? 2 : 0;
    int yoff = (step == 0) ? 0 : 2;
    for (int y = 0; y < h - 3; y += 4) {{
        for (int x = 0; x < w - 3; x += 4) {{
            SDL_Rect r1 = {{ sx + x + x0, sy + y + yoff, 2, 2 }};
            SDL_Rect d1 = {{ dx + x + x0, dy + y + yoff, 2, 2 }};
            SDL_BlitSurface(sf, &r1, sf, &d1);
            SDL_Rect r2 = {{ sx + x + x1, sy + y + yoff, 2, 2 }};
            SDL_Rect d2 = {{ dx + x + x1, dy + y + yoff, 2, 2 }};
            SDL_BlitSurface(sf, &r2, sf, &d2);
        }}
    }}
}}

static void ref_step_23(SDL_Surface *sf, int sx, int sy, int w, int h, int dx, int dy, int hx, int hy) {{
    for (int y = 0; y < h - 3; y += 4) {{
        for (int x = 0; x < w - 3; x += 4) {{
            SDL_Rect r = {{ sx + x + hx, sy + y + hy, 2, 2 }};
            SDL_Rect d = {{ dx + x + hx, dy + y + hy, 2, 2 }};
            SDL_BlitSurface(sf, &r, sf, &d);
        }}
    }}
}}

static void fill_pattern(SDL_Surface *sf) {{
    uint8_t *p = (uint8_t *)sf->pixels;
    for (int y = 0; y < sf->h; y++) {{
        for (int x = 0; x < sf->pitch; x++)
            p[y * sf->pitch + x] = (uint8_t)((x * 37 + y * 53 + 11) & 0xFF);
    }}
}}

static void assert_surfaces_identical(SDL_Surface *a, SDL_Surface *b) {{
    assert(a->w == b->w && a->h == b->h && a->pitch == b->pitch);
    size_t row_bytes = (size_t)a->w * (size_t)sdl_SurfaceBytesPerPixel(a);
    for (int y = 0; y < a->h; y++) {{
        const uint8_t *ra = (const uint8_t *)a->pixels + (size_t)y * (size_t)a->pitch;
        const uint8_t *rb = (const uint8_t *)b->pixels + (size_t)y * (size_t)b->pitch;
        assert(memcmp(ra, rb, row_bytes) == 0);
    }}
}}

int main(void) {{
    const Uint32 fmts[] = {{
        SDL_PIXELFORMAT_INDEX8,
        SDL_PIXELFORMAT_RGB565,
        SDL_PIXELFORMAT_RGB24,
        SDL_PIXELFORMAT_XRGB8888,
    }};
    struct {{ int sx, sy, w, h, dx, dy; }} cases[] = {{
        // Disjoint odd/even dimensions
        {{ 0, 0, 3, 3, 20, 20 }},
        {{ 0, 0, 4, 4, 20, 20 }},
        {{ 3, 5, 7, 9, 40, 30 }},
        {{ 2, 4, 16, 12, 50, 40 }},
        {{ 1, 1, 65, 49, 70, 50 }},
        // Overlapping in all directions
        {{ 10, 10, 25, 21, 12, 10 }},
        {{ 12, 10, 25, 21, 10, 10 }},
        {{ 10, 10, 25, 21, 10, 12 }},
        {{ 10, 12, 25, 21, 10, 10 }},
        {{ 10, 10, 25, 21, 11, 13 }},
        {{ 10, 10, 16, 16, 10, 10 }}, // identical src==dst no-op
        // Out-of-bounds clipping on all 4 edges
        {{ -2, -1, 20, 18, 5, 5 }},
        {{ 5, 5, 20, 18, -1, -2 }},
        {{ 130, 90, 24, 24, 10, 10 }},
        {{ 10, 10, 24, 24, 131, 93 }},
    }};

    for (size_t fi = 0; fi < sizeof(fmts) / sizeof(fmts[0]); fi++) {{
        SDL_Surface *sf_ref = sdl_CreateSurface(144, 104, fmts[fi]);
        SDL_Surface *sf_opt = sdl_CreateSurface(144, 104, fmts[fi]);
        assert(sf_ref && sf_opt);
        if (fmts[fi] == SDL_PIXELFORMAT_INDEX8) {{
            SDL_Color pal[256];
            for (int i = 0; i < 256; i++)
                pal[i] = (SDL_Color){{ (Uint8)i, (Uint8)(255 - i), (Uint8)(i * 3), 255 }};
            SDL_SetPaletteColors(sf_ref->format->palette, pal, 0, 256);
            SDL_SetPaletteColors(sf_opt->format->palette, pal, 0, 256);
        }}
        for (size_t ci = 0; ci < sizeof(cases) / sizeof(cases[0]); ci++) {{
            // eCopyArea22 (both steps)
            for (int step = 0; step < 2; step++) {{
                fill_pattern(sf_ref);
                fill_pattern(sf_opt);
                ref_step_22(sf_ref, cases[ci].sx, cases[ci].sy, cases[ci].w, cases[ci].h, cases[ci].dx, cases[ci].dy, step);
                ecopy_step_22_direct(sf_opt, cases[ci].sx, cases[ci].sy, cases[ci].w, cases[ci].h, cases[ci].dx, cases[ci].dy, step);
                assert_surfaces_identical(sf_ref, sf_opt);
            }}
            // eCopyArea23 (all 4 quadrant steps)
            const int hx[4] = {{ 0, 2, 0, 2 }};
            const int hy[4] = {{ 0, 2, 2, 0 }};
            for (int i = 0; i < 4; i++) {{
                fill_pattern(sf_ref);
                fill_pattern(sf_opt);
                ref_step_23(sf_ref, cases[ci].sx, cases[ci].sy, cases[ci].w, cases[ci].h, cases[ci].dx, cases[ci].dy, hx[i], hy[i]);
                ecopy_step_23_direct(sf_opt, cases[ci].sx, cases[ci].sy, cases[ci].w, cases[ci].h, cases[ci].dx, cases[ci].dy, hx[i], hy[i]);
                assert_surfaces_identical(sf_ref, sf_opt);
            }}
        }}
        SDL_DestroySurface(sf_ref);
        SDL_DestroySurface(sf_opt);
    }}
    puts("PASS: N9 ecopy22/23 direct pixel equivalence (4 bpp modes x 15 cases x all steps)");
    return 0;
}}
"""
            res = run_c_binary(
                harness,
                [],
                cflags=[
                    "-ffunction-sections", "-fdata-sections",
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=["-Wl,--gc-sections", *pkg_flags("sdl2", mode="--libs"), "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N9 ecopy22/23 direct pixel equivalence", res.stdout)

    # ------------------------------------------------------------------
    # N9b: xsystem35/src/gfx_draw.c dirty-rect coalescing & staging flush
    # ------------------------------------------------------------------
    def test_n9_gfx_draw_dirty_rect_coalescing_and_flush(self):
        with tempfile.TemporaryDirectory(prefix="n9_gfx_") as td:
            td_path = Path(td)
            (td_path / "config.h").write_text('#define VERSION "1.7.3"\n#define ENABLE_SDL 1\n', encoding="utf-8")
            gfx_draw_src = (X35_ROOT / "src/gfx_draw.c").resolve()
            harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"

// Mock SDL texture/renderer calls inside gfx_draw.c so we can observe exact uploads!
static int g_update_tex_calls = 0;
static bool g_last_had_rect = false;
static SDL_Rect g_last_rect = {{0}};
static uint32_t g_gpu_fb[200 * 160];
static int g_present_calls = 0;

static int mock_UpdateTexture(SDL_Texture *tex, const SDL_Rect *rect, const void *pixels, int pitch) {{
    (void)tex;
    g_update_tex_calls++;
    g_last_had_rect = (rect != NULL);
    SDL_Rect r = rect ? *rect : (SDL_Rect){{ 0, 0, 200, 160 }};
    g_last_rect = r;
    for (int y = 0; y < r.h; y++) {{
        const uint32_t *src = (const uint32_t *)((const uint8_t *)pixels + (size_t)y * (size_t)pitch);
        memcpy(&g_gpu_fb[(r.y + y) * 200 + r.x], src, (size_t)r.w * 4u);
    }}
    return 0;
}}
static int mock_RenderClear(SDL_Renderer *r) {{ (void)r; return 0; }}
static int mock_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d) {{
    (void)r; (void)t; (void)s; (void)d; return 0;
}}
static void mock_RenderPresent(SDL_Renderer *r) {{ (void)r; g_present_calls++; }}

#define SDL_UpdateTexture mock_UpdateTexture
#define SDL_RenderClear mock_RenderClear
#define SDL_RenderCopy mock_RenderCopy
#define SDL_RenderPresent mock_RenderPresent
#define sdl_RenderTexture(r, t, s, d) mock_RenderCopy((r), (t), (s), (d))

#include "{gfx_draw_src}"

#undef sdl_RenderTexture
#undef SDL_UpdateTexture
#undef SDL_RenderClear
#undef SDL_RenderCopy
#undef SDL_RenderPresent

SDL_Window *gfx_window = NULL;
SDL_Renderer *gfx_renderer = (SDL_Renderer *)0x1001;
SDL_Texture *gfx_texture = (SDL_Texture *)0x2001;
SDL_Surface *main_surface = NULL;
SDL_Palette *gfx_palette = NULL;
int view_w = 200;
int view_h = 160;
bool gfx_fullscreen = false;
bool gfx_need_palette_reload = false;
bool gfx_dirty_flag_unused = false;

static NACTINFO g_nact;
NACTINFO *nact = &g_nact;
void modal_render_overlay(void) {{}}
bool ags_clipCopyRect(const SDL_Rect *sw, const SDL_Rect *dw, int *sx, int *sy, int *dx, int *dy, int *w, int *h) {{
    SDL_Rect sr = {{ *sx, *sy, *w, *h }};
    if (!SDL_GetRectIntersection(&sr, sw, &sr)) return false;
    int dx_ = *dx + (sr.x - *sx), dy_ = *dy + (sr.y - *sy);
    SDL_Rect dr = {{ dx_, dy_, sr.w, sr.h }};
    if (!SDL_GetRectIntersection(&dr, dw, &dr)) return false;
    sr.x += dr.x - dx_; sr.y += dr.y - dy_;
    *sx = sr.x; *sy = sr.y; *dx = dr.x; *dy = dr.y; *w = dr.w; *h = dr.h;
    return true;
}}
void sys_message(int lv, char *format, ...) {{ (void)lv; (void)format; }}
void sys_error(char *format, ...) {{ (void)format; abort(); }}
bool font_draw_glyph(SDL_Surface *dst, int x, int y, uint16_t code, SDL_Color col) {{
    (void)dst; (void)x; (void)y; (void)code; (void)col; return false;
}}
SDL_Surface *font_get_glyph(const char *str, int *width) {{ (void)str; (void)width; return NULL; }}
void gfx_drawImageAlphaMap(cgdata *cg, surface_t *sf, int dx, int dy) {{ (void)cg; (void)sf; (void)dx; (void)dy; }}
void image_fadeOut(SDL_Surface *dst, int x, int y, int w, int h, int lv) {{ (void)dst; (void)x; (void)y; (void)w; (void)h; (void)lv; }}
void image_fadeIn(SDL_Surface *dst, int x, int y, int w, int h, int lv) {{ (void)dst; (void)x; (void)y; (void)w; (void)h; (void)lv; }}
void image_mosaic(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, int s) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)s; }}
void image_wrapColor(SDL_Surface *dst, int x, int y, int w, int h, int c, int r) {{ (void)dst; (void)x; (void)y; (void)w; (void)h; (void)c; (void)r; }}
void image_copyAreaSP16_shadow(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, int lv) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)lv; }}
void image_copyAreaSP16_alphaBlend(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, int lv) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)lv; }}
void image_copyAreaSP16_alphaLevel(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, int lv) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)lv; }}
void image_copyAreaSP16_whiteLevel(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, int lv) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)lv; }}
void image_copy_from_alpha(surface_t *dst, int sx, int sy, int w, int h, int dx, int dy, ALPHA_DIB_COPY_TYPE f) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)f; }}
void image_copy_to_alpha(surface_t *dst, int sx, int sy, int w, int h, int dx, int dy, ALPHA_DIB_COPY_TYPE f) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)f; }}
void image_draw_antialiased_pattern(SDL_Surface *dst, SDL_Surface *pat, int dx, int dy, int dw, int dh, Uint32 col) {{ (void)dst; (void)pat; (void)dx; (void)dy; (void)dw; (void)dh; (void)col; }}
void image_getGlyphImage(SDL_Surface *dst, SDL_Surface *glyph, int dx, int dy, int col) {{ (void)dst; (void)glyph; (void)dx; (void)dy; (void)col; }}
void image_getGlyphImageN(SDL_Surface *dst, SDL_Surface *glyph, int dx, int dy, int col) {{ (void)dst; (void)glyph; (void)dx; (void)dy; (void)col; }}
void image_copyAreaSP16_sprite(SDL_Surface *dst, int sx, int sy, int w, int h, int dx, int dy, int col) {{ (void)dst; (void)sx; (void)sy; (void)w; (void)h; (void)dx; (void)dy; (void)col; }}
void image_expandPixelInf(SDL_Surface *dst, int x, int y, int w, int h, uint8_t *buf) {{ (void)dst; (void)x; (void)y; (void)w; (void)h; (void)buf; }}

static void dummy_redraw_cb(void *arg) {{ (void)arg; }}

int main(void) {{
    // 1. 32bpp XRGB8888: 40 strip updates coalesce into ONE SDL_UpdateTexture of exact union rect
    main_surface = sdl_CreateSurface(200, 160, SDL_PIXELFORMAT_XRGB8888);
    assert(main_surface != NULL);
    for (int y = 0; y < 160; y++) {{
        uint32_t *row = (uint32_t *)((uint8_t *)main_surface->pixels + y * main_surface->pitch);
        for (int x = 0; x < 200; x++)
            row[x] = ((uint32_t)(x & 0xFF) << 16) | ((uint32_t)(y & 0xFF) << 8) | 0x5Au;
    }}
    memset(g_gpu_fb, 0, sizeof(g_gpu_fb));

    // Warmup frame: first flush on a brand-new gfx_texture performs a full initial upload
    SDL_Rect init_sr = {{ 0, 0, 1, 1 }};
    SDL_Point init_dp = {{ 0, 0 }};
    gfx_updateArea(&init_sr, &init_dp);
    gfx_updateScreen();
    assert(g_update_tex_calls == 1 && !g_last_had_rect);
    g_update_tex_calls = 0;
    memset(g_gpu_fb, 0, sizeof(g_gpu_fb));

    for (int i = 0; i < 40; i++) {{
        SDL_Rect sr = {{ 20, 10 + i * 3, 160, 1 }};
        SDL_Point dp = {{ 20, 10 + i * 3 }};
        gfx_updateArea(&sr, &dp);
    }}
    assert(g_update_tex_calls == 0); // Must coalesce, NOT upload per strip!

    gfx_updateScreen();
    assert(g_update_tex_calls == 1);
    assert(g_last_had_rect);
    assert(g_last_rect.x == 20 && g_last_rect.y == 10 && g_last_rect.w == 160 && g_last_rect.h == 118);
    // Verify uploaded pixels match main_surface on updated strips
    for (int i = 0; i < 40; i++) {{
        int y = 10 + i * 3;
        for (int x = 20; x < 180; x++) {{
            uint32_t expected = ((uint32_t)(x & 0xFF) << 16) | ((uint32_t)(y & 0xFF) << 8) | 0x5Au;
            assert((g_gpu_fb[y * 200 + x] & 0xFFFFFFu) == expected);
        }}
    }}

    // Second gfx_updateScreen with no dirty flag: 0 uploads
    gfx_updateScreen();
    assert(g_update_tex_calls == 1);

    // 2. gfx_setRedrawHandler(fn, arg) must flush pending staging pixels BEFORE handler runs!
    SDL_Rect sr2 = {{ 0, 0, 16, 16 }};
    SDL_Point dp2 = {{ 0, 0 }};
    gfx_updateArea(&sr2, &dp2);
    assert(g_update_tex_calls == 1);
    gfx_setRedrawHandler(dummy_redraw_cb, NULL);
    assert(g_update_tex_calls == 2);
    assert(g_last_rect.x == 0 && g_last_rect.y == 0 && g_last_rect.w == 16 && g_last_rect.h == 16);
    gfx_setRedrawHandler(NULL, NULL);

    // 3. Texture replacement (e.g. render reset) forces full upload on next flush!
    gfx_texture = (SDL_Texture *)0x2002;
    gfx_requestRedraw();
    gfx_updateScreen();
    assert(g_update_tex_calls == 3);
    assert(!g_last_had_rect);

    // 4. 8bpp INDEX8 palette expansion through staging surface
    SDL_DestroySurface(main_surface);
    main_surface = sdl_CreateSurface(200, 160, SDL_PIXELFORMAT_INDEX8);
    SDL_Color pal[256];
    for (int i = 0; i < 256; i++)
        pal[i] = (SDL_Color){{ (Uint8)(i), (Uint8)(255 - i), 0x33, 255 }};
    SDL_SetPaletteColors(main_surface->format->palette, pal, 0, 256);
    ((uint8_t *)main_surface->pixels)[5 * main_surface->pitch + 7] = 42;
    SDL_Rect sr8 = {{ 7, 5, 1, 1 }};
    SDL_Point dp8 = {{ 7, 5 }};
    gfx_updateArea(&sr8, &dp8);
    gfx_updateScreen();
    assert(g_update_tex_calls == 4);
    assert((g_gpu_fb[5 * 200 + 7] & 0xFFFFFFu) == ((42u << 16) | ((255u - 42u) << 8) | 0x33u));

    // 5. Cleanup (idempotent, 0 ASan leaks)
    gfx_resetDrawState();
    gfx_resetDrawState();
    SDL_DestroySurface(main_surface);
    puts("PASS: N9 gfx_draw.c dirty-rect coalescing, 8bpp palette, redraw flush & cleanup");
    return 0;
}}
"""
            res = run_c_binary(
                harness,
                [],
                cflags=[
                    "-ffunction-sections", "-fdata-sections",
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=["-Wl,--gc-sections", *pkg_flags("sdl2", mode="--libs"), "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N9 gfx_draw.c dirty-rect coalescing", res.stdout)

    # ------------------------------------------------------------------
    # N10a: xsystem4/src/hll/DrawRipple.c persistent buffer reuse
    # ------------------------------------------------------------------
    def test_n10_draw_ripple_persistent_buffer_reuse(self):
        ripple_c = (ROOT / "src/hll/DrawRipple.c").resolve()
        harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "cJSON.h"
#include "hll.h"
#include "plugin.h"
#include "sact.h"
#include "sprite.h"
#include "vm.h"
#include "xsystem4.h"

void sys_error(const char *fmt, ...) {{ (void)fmt; abort(); }}
void sys_warning(const char *fmt, ...) {{ (void)fmt; }}
void *_xmalloc(size_t size, const char *func) {{ (void)func; void *p = malloc(size ? size : 1); assert(p); return p; }}
void *_xcalloc(size_t n, size_t size, const char *func) {{ (void)func; void *p = calloc(n ? n : 1, size ? size : 1); assert(p); return p; }}
void *_xrealloc(void *ptr, size_t size, const char *func) {{ (void)func; void *p = realloc(ptr, size ? size : 1); assert(p); return p; }}

static struct sact_sprite g_sp;
static struct sact_sprite g_clip;
static uint32_t *g_last_uploaded_ptr = NULL;
static int g_upload_calls = 0;
static int g_nonzero_pixels = 0;
bool scene_is_dirty = false;

int vm_time(void) {{ return 1000; }}
void scene_register_sprite(struct sprite *sp) {{ (void)sp; }}
void scene_unregister_sprite(struct sprite *sp) {{ (void)sp; }}
void gfx_blend_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {{
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}}
struct sact_sprite *sact_try_get_sprite(int sp_no) {{
    if (sp_no == 1) return &g_sp;
    if (sp_no == 2) return &g_clip;
    return NULL;
}}
struct sact_sprite *sact_get_sprite(int sp_no) {{ return sact_try_get_sprite(sp_no); }}
void sprite_bind_plugin(struct sact_sprite *sp, struct draw_plugin *plugin) {{ sp->plugin = plugin; }}
Texture *sprite_get_texture(struct sact_sprite *sp) {{ return &sp->texture; }}
void gfx_update_texture_with_pixels(Texture *t, void *pixels) {{
    g_upload_calls++;
    g_last_uploaded_ptr = (uint32_t *)pixels;
    g_nonzero_pixels = 0;
    size_t n = (size_t)t->w * (size_t)t->h;
    for (size_t i = 0; i < n; i++) {{
        if (g_last_uploaded_ptr[i] == 0xffffffffu)
            g_nonzero_pixels++;
    }}
}}
void gfx_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {{
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}}
void gfx_copy_use_amap_under(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int threshold) {{
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h; (void)threshold;
}}
uint32_t vm_get_ticks(void) {{ return 1000; }}
void gfx_init_texture_blank(Texture *t, int w, int h) {{ t->w = w; t->h = h; }}
void gfx_delete_texture(Texture *t) {{ (void)t; }}

// Include real DrawRipple.c (omit HLL_LIBRARY macro expansion via macro override)
#undef HLL_LIBRARY
#define HLL_LIBRARY(name, ...)
#include "{ripple_c}"

int main(void) {{
    memset(&g_sp, 0, sizeof(g_sp));
    assert(DrawRipple_Init(1));
    struct draw_ripple_plugin *pl = get_draw_ripple_plugin(1);
    assert(pl != NULL);
    DrawRipple_SetNumof(1, -1);
    DrawRipple_Start(1);
    assert(!pl->ripples);
    DrawRipple_SetNumof(1, 1);
    DrawRipple_SetSize(1, 40.0f, 30.0f);
    DrawRipple_SetTime(1, 1000);
    DrawRipple_SetTime(1, 0);
    assert(pl->time == 1000);
    DrawRipple_Start(1);
    DrawRipple_update(&g_sp);
    assert(!pl->ripples && !g_upload_calls);
    // The texture may become available before the display rectangle.
    g_sp.texture.w = 128;
    g_sp.texture.h = 96;
    DrawRipple_update(&g_sp);
    assert(pl->ripples && pl->ripples[0].x < 128 && pl->ripples[0].y < 96);
    DrawRipple_SetTime(1, -1);
    assert(pl->time == 1000);

    // Frame 1: allocates persistent pixel buffer
    pl->ripples[0].x = 64.0f;
    pl->ripples[0].y = 48.0f;
    pl->ripples[0].start_time = 500;
    pl->timestamp = 0;
    DrawRipple_update(&g_sp);
    uint32_t *first_buf = pl->pixels;
    size_t first_cap = pl->pixels_cap;
    assert(first_buf != NULL && first_cap == 128u * 96u);
    assert(g_last_uploaded_ptr == first_buf);
    assert(g_nonzero_pixels > 20);

    // Frames 2..20 at identical dimensions: EXACT same buffer pointer reused, 0 reallocations!
    for (int f = 0; f < 19; f++) {{
        pl->timestamp = (uint32_t)f;
        DrawRipple_update(&g_sp);
        assert(pl->pixels == first_buf);
        assert(pl->pixels_cap == first_cap);
    }}

    // When ripple has 0 radius (elapsed == 0), buffer must be cleared cleanly to 0 (no stale pixels!)
    pl->ripples[0].start_time = 1000;
    pl->timestamp = 0;
    DrawRipple_update(&g_sp);
    assert(pl->pixels == first_buf);
    assert(g_nonzero_pixels == 0);

    // Grow sprite to 256x192 -> buffer grows cleanly
    g_sp.texture.w = 256;
    g_sp.texture.h = 192;
    pl->timestamp = 0;
    DrawRipple_update(&g_sp);
    assert(pl->pixels != NULL && pl->pixels_cap == 256u * 192u);
    uint32_t *grown_buf = pl->pixels;

    // Shrink sprite to 64x64 -> reuses grown buffer without realloc
    g_sp.texture.w = 64;
    g_sp.texture.h = 64;
    pl->timestamp = 0;
    DrawRipple_update(&g_sp);
    assert(pl->pixels == grown_buf && pl->pixels_cap == 256u * 192u);

    // Large radii used to overflow the midpoint algorithm's 32-bit products.
    draw_ellipse(pl->pixels, 64, 64, 32, 32, 512, 384);
    DrawRipple_free(&pl->p);

    g_sp.plugin = NULL;
    assert(DrawRipple_Init(1));
    DrawRipple_Start(1);
    pl = get_draw_ripple_plugin(1);
    assert(pl && pl->ripples);
    DrawRipple_free(&pl->p);
    puts("PASS: N10 DrawRipple persistent pixel buffer reuse & ASan-clean teardown");
    return 0;
}}
"""
        res = run_c_binary(
            harness,
            [ROOT / "src/cJSON.c"],
            cflags=[
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'src/hll'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                *pkg_flags("sdl2", "cglm", "glew", "gl"),
            ],
            ldflags=["-lm"],
            asan=True,
        )
        self.assertIn("PASS: N10 DrawRipple persistent pixel buffer reuse", res.stdout)

    # ------------------------------------------------------------------
    # N10b: xsystem4/src/3d/renderer.c sort buffer reuse & cached samplers
    # ------------------------------------------------------------------
    def test_n10_renderer3d_sort_buffer_reuse_and_cached_samplers(self):
        src = (ROOT / "src/3d/renderer.c").read_text(encoding="utf-8")
        # Verify persistent sort scratch buffer exists and is freed when active_re_renderers hits 0
        self.assertIn("static struct s3de_obj_sort_key *s3de_sort_keys = NULL;", src)
        self.assertIn("static int s3de_sort_keys_cap = 0;", src)
        self.assertIn("free(s3de_sort_keys);", src)
        # Verify view_mat is passed into render_s3de_effect (no duplicate RE_calc_view_matrix)
        self.assertIn("static void render_s3de_effect(struct RE_instance *inst, struct RE_renderer *r, mat4 view_mat, enum draw_phase phase)", src)
        # Verify sampler units are bound once at shader creation and NOT redundantly set in render_model/render_billboard/particles
        render_model_fn = extract_function_block(ROOT / "src/3d/renderer.c", "static void render_model(")
        render_billboard_fn = extract_function_block(ROOT / "src/3d/renderer.c", "static void render_billboard(")
        render_bb_particles_fn = extract_function_block(ROOT / "src/3d/renderer.c", "static void render_billboard_particles(")
        render_poly_particles_fn = extract_function_block(ROOT / "src/3d/renderer.c", "static void render_polygon_particles(")
        for fn_body in (render_model_fn, render_billboard_fn, render_bb_particles_fn, render_poly_particles_fn):
            self.assertNotIn("glGetUniformLocation", fn_body)
            self.assertNotIn("glUniform1i(r->texture,", fn_body)
            self.assertNotIn("glUniform1i(r->specular_texture,", fn_body)
            self.assertNotIn("glUniform1i(r->normal_texture,", fn_body)
            self.assertNotIn("glUniform1i(r->alpha_texture,", fn_body)
            self.assertNotIn("glUniform1i(r->light_texture,", fn_body)
            self.assertNotIn("glUniform1i(r->shadow_texture,", fn_body)
            self.assertNotIn("glUniform1i(r->blend_tex,", fn_body)

    # ------------------------------------------------------------------
    # N10c: xsystem4/src/modifier.c & modifier_extra.inc lookup cache
    # ------------------------------------------------------------------
    def test_n10_modifier_lookup_cache_and_invalidation(self):
        mod_c = ROOT / "src/modifier.c"
        cache_block_1 = extract_between(
            mod_c,
            "#define VM_IDX_CACHE_SIZE 256",
            "static struct page *vm_get_global_page(",
        )
        cache_block_2 = extract_between(
            mod_c,
            "static int vm_find_struct_member_idx_cached(",
            "static int32_t vm_get_field_int(",
        )
        r06_locks_fn = extract_function_block(ROOT / "src/modifier_extra.inc", "static void ex_r06_locks(")
        t3g_locks_fn = extract_function_block(ROOT / "src/modifier_extra.inc", "static void ex_t3g_locks(")
        self.assertIn("union vm_value *cnt_v = vm_get_struct_member(it, R06_F_ITEM_CNT, NULL);", r06_locks_fn)
        self.assertIn("struct page *ci = vm_get_field_page(it, \"m_nNumof\", NULL);", t3g_locks_fn)

        harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum page_type {{ GLOBAL_PAGE = 0, STRUCT_PAGE = 1, ARRAY_PAGE = 2 }};
union vm_value {{ int32_t i; float f; }};
struct page {{
    enum page_type type;
    int index;
    int nr_vars;
    union vm_value values[64];
}};
struct ain_variable {{ const char *name; const char *name2; }};
struct ain_struct {{
    const char *name;
    int nr_members;
    struct ain_variable *members;
}};
struct ain {{
    int nr_globals;
    struct ain_variable *globals;
    int nr_structures;
    struct ain_struct *structures;
}};

static struct ain *ain = NULL;
static bool vm_globals_ready(void) {{ return ain != NULL; }}
static int g_strcmp_calls = 0;
static int counted_strcmp(const char *a, const char *b) {{
    g_strcmp_calls++;
    return strcmp(a, b);
}}
#define strcmp counted_strcmp

{cache_block_1}
{cache_block_2}

#undef strcmp

int main(void) {{
    static char gnames_a[200][16];
    static struct ain_variable gvars_a[200];
    for (int i = 0; i < 200; i++) {{
        snprintf(gnames_a[i], sizeof(gnames_a[i]), "g_var_%03d", i);
        gvars_a[i].name = gnames_a[i];
        gvars_a[i].name2 = NULL;
    }}
    gvars_a[180].name = "g_gold";

    static char mnames_a[50][16];
    static struct ain_variable smems_a[50];
    for (int i = 0; i < 50; i++) {{
        snprintf(mnames_a[i], sizeof(mnames_a[i]), "m_fld_%02d", i);
        smems_a[i].name = mnames_a[i];
        smems_a[i].name2 = NULL;
    }}
    smems_a[42].name = "m_hp";
    struct ain_struct structs_a[1] = {{ {{ "Unit", 50, smems_a }} }};
    struct ain ain_a = {{ 200, gvars_a, 1, structs_a }};

    ain = &ain_a;
    struct page unit_p = {{ .type = STRUCT_PAGE, .index = 0, .nr_vars = 50 }};
    unit_p.values[42].i = 123;

    // 1. Cold lookup scans linear list (~180+ strcmp); warm lookup is O(1) (1 key strcmp)!
    g_strcmp_calls = 0;
    assert(vm_find_global_idx("g_gold", NULL) == 180);
    assert(g_strcmp_calls > 100);
    assert(vm_find_global_idx("g_missing", NULL) == -1);
    assert(vm_find_struct_member_idx_cached(0, "m_hp", NULL) == 42);
    assert(vm_find_struct_member_idx_cached(0, "m_nope", NULL) == -1);
    union vm_value *v = vm_get_struct_member(&unit_p, "m_hp", NULL);
    assert(v == &unit_p.values[42] && v->i == 123);

    g_strcmp_calls = 0;
    for (int i = 0; i < 50; i++) {{
        assert(vm_find_global_idx("g_gold", NULL) == 180);
        assert(vm_find_global_idx("g_missing", NULL) == -1);
        assert(vm_find_struct_member_idx_cached(0, "m_hp", NULL) == 42);
        assert(vm_find_struct_member_idx_cached(0, "m_nope", NULL) == -1);
        assert(vm_get_struct_member(&unit_p, "m_hp", NULL) == &unit_p.values[42]);
    }}
    // 50 * 5 lookups -> strictly O(1) key checks (250 strcmp total vs > 20,000 uncached!)
    assert(g_strcmp_calls == 250);

    // 2. Switching to a DIFFERENT ain pointer invalidates cache automatically!
    struct ain_variable gvars_b[3] = {{ {{ "g_gold", NULL }}, {{ "g_other", NULL }}, {{ "g_party", NULL }} }};
    struct ain_variable smems_b[3] = {{ {{ "m_hp", NULL }}, {{ "m_id", NULL }}, {{ "m_hpMax", NULL }} }};
    struct ain_struct structs_b[1] = {{ {{ "Unit", 3, smems_b }} }};
    struct ain ain_b = {{ 3, gvars_b, 1, structs_b }};
    ain = &ain_b;
    assert(vm_find_global_idx("g_gold", NULL) == 0);
    assert(vm_find_struct_member_idx_cached(0, "m_hp", NULL) == 0);

    // 3. Reusing the EXACT SAME ain address after explicit invalidation (game reload at same malloc slot)
    gvars_b[0].name = "g_renamed";
    gvars_b[2].name = "g_gold";
    smems_b[0].name = "m_other";
    smems_b[2].name = "m_hp";
    vm_idx_cache_invalidate();
    assert(vm_find_global_idx("g_gold", NULL) == 2);
    assert(vm_find_struct_member_idx_cached(0, "m_hp", NULL) == 2);

    // 4. Changing nr_globals / globals pointer auto-invalidates without explicit call
    struct ain_variable gvars_c[2] = {{ {{ "g_gold", NULL }}, {{ "g_end", NULL }} }};
    ain_b.globals = gvars_c;
    ain_b.nr_globals = 2;
    assert(vm_find_global_idx("g_gold", NULL) == 0);

    puts("PASS: N10 modifier.c lookup cache hits & AIN-change invalidation");
    return 0;
}}
"""
        res = run_c_binary(harness, [], cflags=[], ldflags=[], asan=True)
        self.assertIn("PASS: N10 modifier.c lookup cache hits", res.stdout)

    # ------------------------------------------------------------------
    # N10d: xsystem35/src/filecheck.c directory cache & write invalidation
    # ------------------------------------------------------------------
    def test_n10_filecheck_dir_cache_and_write_invalidation(self):
        with tempfile.TemporaryDirectory(prefix="n10_fc_") as td:
            td_path = Path(td)
            (td_path / "config.h").write_text('#define VERSION "1.7.3"\n#define ENABLE_SDL 1\n', encoding="utf-8")
            save_dir = td_path / "saves"
            save_dir.mkdir()
            (save_dir / "RanceSave01.ASD").write_bytes(b"DATA1")
            (save_dir / "Config.DAT").write_bytes(b"CFG")

            harness = f"""
#include <assert.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "filecheck.h"

void sys_message(int lv, char *format, ...) {{ (void)lv; (void)format; }}
void sys_error(char *format, ...) {{ (void)format; abort(); }}

static int g_opendir_calls = 0;
DIR *__real_opendir(const char *name);
DIR *__wrap_opendir(const char *name) {{
    g_opendir_calls++;
    return __real_opendir(name);
}}

int main(void) {{
    fc_init("{save_dir}");

    // 1. 75 repeated case-insensitive lookups (hits AND misses) -> ONLY 1 opendir!
    char lookup_path[512];
    snprintf(lookup_path, sizeof(lookup_path), "%s/rancesave01.asd", "{save_dir}");
    g_opendir_calls = 0;
    for (int i = 0; i < 25; i++) {{
        char *p = fc_resolve_existing_path(lookup_path);
        assert(p != NULL && strstr(p, "RanceSave01.ASD") != NULL);
        free(p);
        assert(fc_exists("CONFIG.DAT"));
        assert(!fc_exists("nonexistent_file.asd"));
    }}
    assert(g_opendir_calls == 1);

    // 2. Writing a new file via fc_open(..., 'w') invalidates cache -> immediately discoverable!
    FILE *fp = fc_open("NewSave02.ASD", 'w');
    assert(fp != NULL);
    fputs("HELLO", fp);
    fclose(fp);
    assert(fc_exists("newsave02.asd"));
    char lookup_path2[512];
    snprintf(lookup_path2, sizeof(lookup_path2), "%s/NEWSAVE02.ASD", "{save_dir}");
    char *p2 = fc_resolve_existing_path(lookup_path2);
    assert(p2 != NULL && strstr(p2, "NewSave02.ASD") != NULL);
    free(p2);

    // 3. External unlink() detected immediately (no stale positive hit!)
    char raw_path[512];
    snprintf(raw_path, sizeof(raw_path), "%s/Config.DAT", "{save_dir}");
    assert(unlink(raw_path) == 0);
    assert(!fc_exists("config.dat"));

    // 4. fc_remove_case_variants invalidates cache cleanly
    char new_path[512];
    snprintf(new_path, sizeof(new_path), "%s/newsave02.asd", "{save_dir}");
    assert(fc_remove_case_variants(new_path, false, NULL) == 1);
    assert(!fc_exists("newsave02.asd"));

    // 5. fc_backup_oldfile invalidates cache cleanly
    char orig_path[512];
    snprintf(orig_path, sizeof(orig_path), "%s/RanceSave01.ASD", "{save_dir}");
    fc_backup_oldfile(orig_path);
    assert(!fc_exists("rancesave01.asd"));
    assert(fc_exists("rancesave01.asd."));

    // 6. Multiple case variants: exact match takes precedence, and non-exact lookup matches
    //    the exact first readdir() entry deterministically (matching pre-cache linear scan).
    char vdir[512];
    snprintf(vdir, sizeof(vdir), "%s/variants", "{save_dir}");
    assert(mkdir_p(vdir) == 0);
    char vp1[560], vp2[560], vp_query[560];
    snprintf(vp1, sizeof(vp1), "%s/Rance4SA.asd", vdir);
    snprintf(vp2, sizeof(vp2), "%s/Rance4sA.asd", vdir);
    FILE *vf1 = fopen(vp1, "wb"); assert(vf1); fputs("V1", vf1); fclose(vf1);
    FILE *vf2 = fopen(vp2, "wb"); assert(vf2); fputs("V2", vf2); fclose(vf2);

    // Record the first readdir() match in raw directory order
    char expected_first[64] = "";
    DIR *vd = __real_opendir(vdir);
    assert(vd != NULL);
    struct dirent *de;
    while ((de = readdir(vd)) != NULL) {{
        if (strcasecmp(de->d_name, "rance4sa.asd") == 0) {{
            snprintf(expected_first, sizeof(expected_first), "%s", de->d_name);
            break;
        }}
    }}
    closedir(vd);
    assert(expected_first[0] != '\\0');

    // Non-exact query returns the exact first readdir() match
    snprintf(vp_query, sizeof(vp_query), "%s/rance4sa.asd", vdir);
    char *resolved = fc_resolve_existing_path(vp_query);
    assert(resolved != NULL);
    const char *rbase = strrchr(resolved, '/');
    assert(rbase != NULL && strcmp(rbase + 1, expected_first) == 0);
    free(resolved);

    // Exact queries for each variant always return their own exact path
    char *res_v1 = fc_resolve_existing_path(vp1);
    char *res_v2 = fc_resolve_existing_path(vp2);
    assert(res_v1 != NULL && strcmp(res_v1, vp1) == 0);
    assert(res_v2 != NULL && strcmp(res_v2, vp2) == 0);
    free(res_v1);
    free(res_v2);

    fc_fini();
    fc_fini(); // idempotent, 0 ASan leaks
    puts("PASS: N10 filecheck.c dir cache (1 opendir for 75 lookups) & write/delete/case-variant order");
    return 0;
}}
"""
            res = run_c_binary(
                harness,
                [X35_ROOT / "src/filecheck.c"],
                cflags=[
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=["-Wl,--wrap=opendir"],
                asan=True,
            )
            self.assertIn("PASS: N10 filecheck.c dir cache", res.stdout)

            # Part 2: Direct unit test of fc_cmp_name_icase + fc_dir_cache_bsearch with explicit
            # dir_order tie-breaking across multiple case variants (independent of FS readdir order).
            fc_c = (X35_ROOT / "src/filecheck.c").resolve()
            harness_bsearch = f"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "{fc_c}"

int main(void) {{
    fc_dir_entry items[5] = {{
        {{ .name = "alpha.asd",     .dir_order = 0 }},
        {{ .name = "Rance4SA.asd",  .dir_order = 1 }},
        {{ .name = "Rance4sA.asd",  .dir_order = 2 }},
        {{ .name = "RANCE4SA.ASD",  .dir_order = 3 }},
        {{ .name = "zeta.asd",      .dir_order = 4 }},
    }};
    qsort(items, 5, sizeof(items[0]), fc_cmp_name_icase);
    fc_dir_cache_entry e = {{ .entries = items, .nr_entries = 5 }};

    // Exact matches take precedence regardless of dir_order
    assert(strcmp(fc_dir_cache_bsearch(&e, "Rance4SA.asd"), "Rance4SA.asd") == 0);
    assert(strcmp(fc_dir_cache_bsearch(&e, "Rance4sA.asd"), "Rance4sA.asd") == 0);
    assert(strcmp(fc_dir_cache_bsearch(&e, "RANCE4SA.ASD"), "RANCE4SA.ASD") == 0);
    // Non-exact match MUST return the lowest dir_order ("Rance4SA.asd", dir_order=1)!
    assert(strcmp(fc_dir_cache_bsearch(&e, "rance4sa.asd"), "Rance4SA.asd") == 0);
    assert(strcmp(fc_dir_cache_bsearch(&e, "rAnCe4Sa.AsD"), "Rance4SA.asd") == 0);
    assert(fc_dir_cache_bsearch(&e, "missing.asd") == NULL);

    // Reverse dir_order -> lowest dir_order switches deterministically to "RANCE4SA.ASD"
    items[1].dir_order = 30;
    items[2].dir_order = 20;
    items[3].dir_order = 10;
    qsort(items, 5, sizeof(items[0]), fc_cmp_name_icase);
    assert(strcmp(fc_dir_cache_bsearch(&e, "rance4sa.asd"), "RANCE4SA.ASD") == 0);
    assert(strcmp(fc_dir_cache_bsearch(&e, "Rance4sA.asd"), "Rance4sA.asd") == 0);
    puts("PASS: N10 filecheck.c exact precedence + deterministic dir_order tie-break");
    return 0;
}}
"""
            res_bs = run_c_binary(
                harness_bsearch,
                [],
                cflags=[
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=[],
                asan=True,
            )
            self.assertIn("PASS: N10 filecheck.c exact precedence", res_bs.stdout)

    # ------------------------------------------------------------------
    # N10e: xsystem35/src/gfx_image.c (gfx_drawImage16) & font.c caches
    # ------------------------------------------------------------------
    def test_n10_gfx_drawimage16_fastpath_and_font_cache_cleanup(self):
        with tempfile.TemporaryDirectory(prefix="n10_img_font_") as td:
            td_path = Path(td)
            (td_path / "config.h").write_text(
                '#define VERSION "1.7.3"\n'
                '#define DEFAULT_GOTHIC_TTF "MTLc3m.ttf"\n'
                '#define DEFAULT_MINCHO_TTF "mincho.ttf"\n'
                '#define ENABLE_SDL 1\n',
                encoding="utf-8",
            )
            # Part 1: gfx_drawImage16 direct RGB565->XRGB8888 fast path bit-exact equivalence + clipping
            harness_img = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdl_compat.h"
#include "cg.h"
#include "gfx.h"
#include "gfx_private.h"

SDL_Surface *main_surface = NULL;
SDL_Surface *gfx_createSurfaceView(SDL_Surface *sf, int x, int y, int w, int h) {{
    (void)sf; (void)x; (void)y; (void)w; (void)h; return NULL;
}}

static void ref_drawImage16(cgdata *cg, surface_t *sf, int dx, int dy) {{
    int w = cg->width, h = cg->height;
    uint16_t *src = (uint16_t *)cg->pic;
    SDL_Surface *s = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
    for (int y = 0; y < h; y++) {{
        uint32_t *dst = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch);
        for (int x = 0; x < w; x++)
            *dst++ = rgb565_to_rgb888(*src++);
    }}
    SDL_Rect r_dst = {{ dx, dy, w, h }};
    SDL_BlitSurface(s, NULL, sf->sdl_surface, &r_dst);
    SDL_DestroySurface(s);
}}

int main(void) {{
    uint16_t pic[37 * 29];
    for (int i = 0; i < 37 * 29; i++)
        pic[i] = (uint16_t)((i * 257 + 13) & 0xFFFF);
    cgdata cg = {{ .width = 37, .height = 29, .pic = (uint8_t *)pic, .alpha = NULL }};

    surface_t sf_ref = {{0}}, sf_opt = {{0}};
    sf_ref.sdl_surface = sdl_CreateSurface(64, 48, SDL_PIXELFORMAT_XRGB8888);
    sf_opt.sdl_surface = sdl_CreateSurface(64, 48, SDL_PIXELFORMAT_XRGB8888);

    struct {{ int dx, dy; bool use_clip; SDL_Rect clip; }} cases[] = {{
        {{ 0, 0, false, {{0}} }},
        {{ 13, 9, false, {{0}} }},
        {{ -7, -5, false, {{0}} }},
        {{ 45, 30, false, {{0}} }},
        {{ 100, 100, false, {{0}} }},
        {{ 5, 5, true, {{ 10, 8, 22, 19 }} }},
    }};

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {{
        memset(sf_ref.sdl_surface->pixels, 0x3C, (size_t)sf_ref.sdl_surface->h * (size_t)sf_ref.sdl_surface->pitch);
        memset(sf_opt.sdl_surface->pixels, 0x3C, (size_t)sf_opt.sdl_surface->h * (size_t)sf_opt.sdl_surface->pitch);
        SDL_SetClipRect(sf_ref.sdl_surface, cases[i].use_clip ? &cases[i].clip : NULL);
        SDL_SetClipRect(sf_opt.sdl_surface, cases[i].use_clip ? &cases[i].clip : NULL);
        ref_drawImage16(&cg, &sf_ref, cases[i].dx, cases[i].dy);
        gfx_drawImage16(&cg, &sf_opt, cases[i].dx, cases[i].dy, 255, false);
        assert(memcmp(sf_ref.sdl_surface->pixels, sf_opt.sdl_surface->pixels,
                      (size_t)sf_ref.sdl_surface->h * (size_t)sf_ref.sdl_surface->pitch) == 0);
    }}

    SDL_DestroySurface(sf_ref.sdl_surface);
    SDL_DestroySurface(sf_opt.sdl_surface);
    puts("PASS: N10 gfx_drawImage16 direct RGB565->XRGB8888 fast path equivalence & clipping");
    return 0;
}}
"""
            res_img = run_c_binary(
                harness_img,
                [X35_ROOT / "src/gfx_image.c"],
                cflags=[
                    "-ffunction-sections", "-fdata-sections",
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2"),
                ],
                ldflags=["-Wl,--gc-sections", *pkg_flags("sdl2", mode="--libs"), "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N10 gfx_drawImage16", res_img.stdout)

            # Part 2: font.c rw_font_cache sharing + ttc_sc_cache + idempotent ASan-clean font_fini
            # Also verify select_sc_ttc_face initializes best_idx = -1 (does not let non-mono face 0
            # wrongly shadow later Unicode SC faces when no SC Mono face exists).
            select_sc_fn = extract_function_block(X35_ROOT / "src/font.c", "static void select_sc_ttc_face(")
            self.assertIn("FT_Long best_idx = -1;", select_sc_fn)
            self.assertNotIn("best_idx = is_sc_face_name", select_sc_fn)

            font_c = (X35_ROOT / "src/font.c").resolve()
            harness_font = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "{font_c}"

void sys_message(int lv, char *format, ...) {{ (void)lv; (void)format; }}
void sys_error(char *format, ...) {{ (void)format; abort(); }}
bool chs_tbl_is_loaded(void) {{ return false; }}
uint16_t sjis2unicode(uint16_t c) {{ return c; }}
uint16_t gbk2unicode(uint16_t c) {{ return c; }}
uint16_t chs_tbl_lookup(uint16_t c) {{ return c; }}
void gfx_drawTextToSurface(SDL_Surface *sf, int x, int y, const char *str, int col) {{
    (void)sf; (void)x; (void)y; (void)str; (void)col;
}}

int main(void) {{
    // 1. ttc_sc_cache get/put/update + cleanup
    assert(ttc_sc_cache_get("/fake/NotoSansCJK.ttc") == -1);
    ttc_sc_cache_put("/fake/NotoSansCJK.ttc", 2);
    assert(ttc_sc_cache_get("/fake/NotoSansCJK.ttc") == 2);
    ttc_sc_cache_put("/fake/NotoSansCJK.ttc", 3);
    assert(ttc_sc_cache_get("/fake/NotoSansCJK.ttc") == 3);

    // 2. Android rw_font_cache: verifies single allocation & clean teardown on font_fini()
    assert(FT_Init_FreeType(&ft_library) == 0);
    // Find a real system TTF to feed into face_from_rwops / face_from_rw_cache
    const char *candidates[] = {{
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        "/usr/share/fonts/truetype/freefont/FreeSans.ttf",
        NULL
    }};
    const char *real_ttf = NULL;
    for (int i = 0; candidates[i]; i++) {{
        FILE *fp = fopen(candidates[i], "rb");
        if (fp) {{ fclose(fp); real_ttf = candidates[i]; break; }}
    }}
    if (real_ttf) {{
        SDL_IOStream *rw = SDL_IOFromFile(real_ttf, "rb");
        assert(rw != NULL);
        FT_Face f1 = face_from_rwops("bundled.ttf", rw, 0);
        assert(f1 != NULL);
        FT_Byte *cached_ptr = rw_font_cache[0].data;
        assert(cached_ptr != NULL && strcmp(rw_font_cache[0].key, "bundled.ttf") == 0);
        // Second open via face_from_rw_cache shares exact same buffer (no second allocation!)
        FT_Face f2 = face_from_rw_cache("bundled.ttf", 0);
        assert(f2 != NULL);
        assert(rw_font_cache[0].data == cached_ptr);
        assert(rw_font_cache[1].data == NULL);
        FT_Done_Face(f2);
        FT_Done_Face(f1);
    }}

    // 3. font_fini() must clean up all caches idempotently with 0 ASan leaks!
    font_fini();
    font_fini();
    assert(ttc_sc_cache_get("/fake/NotoSansCJK.ttc") == -1);
    assert(rw_font_cache[0].data == NULL && rw_font_cache[0].key == NULL);
    puts("PASS: N10 font.c rw_font_cache sharing, ttc_sc_cache & idempotent ASan-clean font_fini");
    return 0;
}}
"""
            res_font = run_c_binary(
                harness_font,
                [X35_ROOT / "src/cache.c"],
                cflags=[
                    "-ffunction-sections", "-fdata-sections",
                    "-D__ANDROID__",
                    "-DSDL_MAIN_HANDLED",
                    "-DXSYSTEM35_SDL_VERSION=2",
                    f"-I{td_path}",
                    f"-I{X35_ROOT / 'src'}",
                    *pkg_flags("sdl2", "freetype2", "zlib"),
                ],
                ldflags=["-Wl,--gc-sections", *pkg_flags("sdl2", "freetype2", "zlib", mode="--libs"), "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N10 font.c rw_font_cache sharing", res_font.stdout)

    # ------------------------------------------------------------------
    # N11: xsystem4/src/savedata.c AIN < 6.0 compression_level=1 parity
    # ------------------------------------------------------------------
    def test_n11_savedata_ain_lt6_compression_level_roundtrip(self):
        savedata_src = (ROOT / "src/savedata.c").read_text(encoding="utf-8")
        # Verify all AIN < 6.0 save paths use compression level 1 (no longer level 9)
        self.assertNotIn("compression_level = AIN_VERSION_GTE", savedata_src)
        self.assertNotIn("comp_level = (gs->version >= 7) ? 1 : 9", savedata_src)
        self.assertIn("int compression_level = 1;", savedata_src)
        self.assertIn("int comp_level = 1;", savedata_src)

        with tempfile.TemporaryDirectory(prefix="n11_save_") as td:
            td_path = Path(td)
            p_lvl1 = td_path / "save_lvl1.asd"
            p_lvl9 = td_path / "save_lvl9.asd"

            harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/file.h"
#include "system4/mt19937int.h"
#include "system4/savefile.h"
#include "system4/string.h"

static uint8_t *decrypt_and_inflate(const char *path, size_t *out_len) {{
    size_t flen = 0;
    uint8_t *raw = file_read(path, &flen);
    assert(raw != NULL && flen > 16);
    mt19937_xorcode(raw, flen, 12753);
    assert(memcmp(raw, "RSM\\x00", 4) == 0);
    // gsave encrypted format: 4-byte magic ("RSM\\0"), 4-byte version/header, 4-byte uncompressed size, then zlib stream
    uint32_t raw_size = (uint32_t)raw[8] | ((uint32_t)raw[9] << 8) | ((uint32_t)raw[10] << 16) | ((uint32_t)raw[11] << 24);
    uLongf dst_len = raw_size;
    uint8_t *out = malloc(raw_size);
    assert(out != NULL);
    int zrc = uncompress(out, &dst_len, raw + 12, (uLong)(flen - 12));
    assert(zrc == Z_OK && dst_len == raw_size);
    free(raw);
    *out_len = raw_size;
    return out;
}}

static struct gsave *make_ain_v5_gsave(void) {{
    struct gsave *gs = gsave_create(5, "KEY", 0, NULL);
    gs->version = 5;
    gs->nr_globals = 256;
    gs->globals = xcalloc((size_t)gs->nr_globals, sizeof(struct gsave_global));
    for (int i = 0; i < gs->nr_globals; i++) {{
        char name[32];
        snprintf(name, sizeof(name), "g_var_%03d", i);
        gs->globals[i].name = xstrdup(name);
        if (i % 4 == 0) {{
            gs->globals[i].type = AIN_STRING;
            gs->globals[i].value = i / 4;
        }} else {{
            gs->globals[i].type = AIN_INT;
            gs->globals[i].value = i * 31337 - 500;
        }}
    }}
    gs->nr_strings = 64;
    gs->strings = xcalloc((size_t)gs->nr_strings, sizeof(struct string *));
    for (int i = 0; i < gs->nr_strings; i++) {{
        char buf[128];
        snprintf(buf, sizeof(buf), "SaveString_%02d_repeated_pattern_abcdefghij_%d", i, i * 17);
        gs->strings[i] = cstr_to_string(buf);
    }}
    return gs;
}}

int main(void) {{
    struct gsave *gs = make_ain_v5_gsave();

    FILE *f1 = fopen("{p_lvl1}", "wb");
    assert(f1 != NULL);
    assert(gsave_write(gs, f1, true, 1) == SAVEFILE_SUCCESS);
    fclose(f1);

    FILE *f9 = fopen("{p_lvl9}", "wb");
    assert(f9 != NULL);
    assert(gsave_write(gs, f9, true, 9) == SAVEFILE_SUCCESS);
    fclose(f9);

    // 1. Decompressed wire payloads of level-1 and level-9 encrypted saves MUST be byte-for-byte identical!
    enum savefile_error err = SAVEFILE_SUCCESS;
    struct savefile *sf1 = savefile_read("{p_lvl1}", &err);
    assert(sf1 != NULL && err == SAVEFILE_SUCCESS && sf1->encrypted);
    struct savefile *sf9 = savefile_read("{p_lvl9}", &err);
    assert(sf9 != NULL && err == SAVEFILE_SUCCESS && sf9->encrypted);
    assert(sf1->len == sf9->len && sf1->len > 0);
    assert(memcmp(sf1->buf, sf9->buf, sf1->len) == 0);
    savefile_free(sf1);
    savefile_free(sf9);

    // 2. Round-trip gsave_read() on level-1 encrypted save reproduces all globals & strings identically!
    struct gsave *rd = gsave_read("{p_lvl1}", &err);
    assert(rd != NULL && err == SAVEFILE_SUCCESS);
    assert(rd->nr_globals == gs->nr_globals);
    for (int i = 0; i < gs->nr_globals; i++) {{
        assert(rd->globals[i].type == gs->globals[i].type);
        assert(rd->globals[i].value == gs->globals[i].value);
        assert(strcmp(rd->globals[i].name, gs->globals[i].name) == 0);
    }}
    assert(rd->nr_strings == gs->nr_strings);
    for (int i = 0; i < gs->nr_strings; i++) {{
        assert(rd->strings[i]->size == gs->strings[i]->size);
        assert(memcmp(rd->strings[i]->text, gs->strings[i]->text, (size_t)gs->strings[i]->size + 1) == 0);
    }}

    gsave_free(rd);
    gsave_free(gs);
    puts("PASS: N11 savedata AIN<6.0 compression_level=1 wire & round-trip parity with level=9");
    return 0;
}}
"""
            libsys4_srcs = [
                ROOT / "subprojects/libsys4/src/savefile.c",
                ROOT / "subprojects/libsys4/src/ain.c",
                ROOT / "subprojects/libsys4/src/instructions.c",
                ROOT / "subprojects/libsys4/src/hashtable.c",
                ROOT / "subprojects/libsys4/src/string.c",
                ROOT / "subprojects/libsys4/src/utfsjis.c",
                ROOT / "subprojects/libsys4/src/system.c",
                ROOT / "subprojects/libsys4/src/file.c",
                ROOT / "subprojects/libsys4/src/mt19937int.c",
                ROOT / "subprojects/libsys4/src/buffer.c",
                ROOT / "subprojects/libsys4/src/zlib.c",
            ]
            res = run_c_binary(
                harness,
                libsys4_srcs,
                cflags=[
                    f"-I{ROOT / 'include'}",
                    f"-I{ROOT / 'subprojects/libsys4/include'}",
                    *pkg_flags("zlib"),
                ],
                ldflags=[*pkg_flags("zlib", mode="--libs"), "-lm"],
                asan=True,
            )
            self.assertIn("PASS: N11 savedata AIN<6.0 compression_level=1", res.stdout)


if __name__ == "__main__":
    unittest.main()
