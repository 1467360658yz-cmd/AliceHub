#!/usr/bin/env python3
"""Native C behavioral & regression tests for Batch 3 P1 Engine & Handheld Optimizations.

Covers:
1. xsystem4/src/shader_cache.c: O(1) tracked budget pruning (no O(N^2) opendir) + slicing-by-4 CRC32 matching zlib bit-for-bit.
2. xsystem4/src/video.c & input.c: telemetry env/GL_RENDERER caching, hoisted SDL_MapRGBA in gfx_init_texture_amap,
   and macOS Retina HiDPI (SDL_WINDOW_ALLOW_HIGHDPI + pixel-accurate mouse coord round-tripping).
3. xsystem4/src/audio_mixer.c: debounced slider persistence, no synchronous disk write inside slider ticks,
   no-op flush skip when settled back to persisted state, and unconditional flush on fini/background.
4. xsystem4/src/quicksave.c: single fopen() + fstat() per slot in quicksave_list_json().
5. xsystem4/src/font_freetype.c: reduced initial glyph hash table buckets (256 default, 128 Vita) with dynamic growth.
6. PS Vita Hub memory & UX: native 960x544 rendering in picker_renderer.h + app.c, file-backed FT_New_Face font loading,
   heap-buffered import_iso.c, chunk-streamed import_fdi.c, Vita PlayStation symbols in runtime_menu.c,
   and FATAL_ERROR on missing cacert.pem in cmake/vita/CMakeLists.txt.
7. Switch & Steam Deck Hub UX: conditional idle svcSleepThread (60 FPS transitions), Switch left analog stick + touch input,
   non-blocking Switch shared asset sync + transition cover deferral, and SteamOS/Steam Deck OSK integration.
"""

from __future__ import annotations

import json
import os
import shlex
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]  # xsystem4/
REPO = ROOT.parent
HUB = REPO / "cmake/switch/hub"
SW = REPO / "cmake/switch"
SYS4 = ROOT / "subprojects/libsys4"
CC = os.environ.get("CC", "cc")


def pkg_flags(pkgs: list[str], mode: str = "--cflags") -> list[str]:
    return shlex.split(subprocess.check_output(["pkg-config", mode, *pkgs], text=True))


def extract_c_function(path: Path, signature_prefix: str) -> str:
    text = path.read_text(encoding="utf-8")
    idx = text.find(signature_prefix)
    if idx < 0:
        raise AssertionError(f"Could not find {signature_prefix!r} in {path}")
    brace = text.find("{", idx)
    if brace < 0:
        raise AssertionError(f"Missing opening brace for {signature_prefix!r} in {path}")
    depth = 0
    i = brace
    while i < len(text):
        ch = text[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return text[idx : i + 1]
        i += 1
    raise AssertionError(f"Unbalanced braces for {signature_prefix!r} in {path}")


class TestP1EngineHandheldPerf(unittest.TestCase):
    # ------------------------------------------------------------------
    # 1. shader_cache.c: O(1) budget tracking + slicing-by-4 CRC32 == zlib
    # ------------------------------------------------------------------
    def test_shader_cache_o1_budget_tracking_and_slicing_crc32(self) -> None:
        sdl2_inc = next(
            (p for p in (Path("/usr/include/SDL2"), Path("/usr/local/include/SDL2")) if (p / "SDL.h").is_file()),
            None,
        )
        self.assertIsNotNone(sdl2_inc, "SDL2 headers must be available")

        mock_gl_h = r"""
#ifndef MOCK_GLES3_GL3_H
#define MOCK_GLES3_GL3_H
#include <stddef.h>
#include <stdint.h>
typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef int GLint;
typedef unsigned int GLuint;
typedef int GLsizei;
typedef unsigned char GLubyte;
typedef char GLchar;
#define GL_FALSE 0
#define GL_TRUE 1
#define GL_NO_ERROR 0
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_LINK_STATUS 0x8B82
#define GL_PROGRAM_BINARY_RETRIEVABLE_HINT 0x8257
#define GL_PROGRAM_BINARY_LENGTH 0x8741
#define GL_NUM_PROGRAM_BINARY_FORMATS 0x87FE
#define GL_PROGRAM_BINARY_FORMATS 0x87FF
GLenum glGetError(void);
const GLubyte *glGetString(GLenum name);
void glGetIntegerv(GLenum pname, GLint *params);
GLuint glCreateProgram(void);
void glDeleteProgram(GLuint program);
void glGetProgramiv(GLuint program, GLenum pname, GLint *params);
void glProgramParameteri(GLuint program, GLenum pname, GLint value);
void glGetProgramBinary(GLuint program, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary);
void glProgramBinary(GLuint program, GLenum binaryFormat, const void *binary, GLsizei length);
#endif
"""

        harness = r"""
#include <assert.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include <SDL.h>

#define USE_GLES 1
#include "gfx/gl.h"
#include "system4.h"

void sys_error(const char *fmt, ...) { (void)fmt; abort(); }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void sys_message(const char *fmt, ...) { (void)fmt; }

static int g_opendir_calls = 0;
DIR *__real_opendir(const char *name);
DIR *__wrap_opendir(const char *name) {
    g_opendir_calls++;
    return __real_opendir(name);
}

static GLuint g_next_prog = 1;
static GLenum g_prog_fmt[256];
static uint8_t g_prog_data[256][1024];
static GLsizei g_prog_len[256];

GLenum glGetError(void) { return GL_NO_ERROR; }
const GLubyte *glGetString(GLenum name) {
    switch (name) {
    case GL_VENDOR: return (const GLubyte *)"MockVendor";
    case GL_RENDERER: return (const GLubyte *)"MockGPU";
    case GL_VERSION: return (const GLubyte *)"OpenGL ES 3.2";
    case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *)"OpenGL ES GLSL ES 3.20";
    default: return (const GLubyte *)"";
    }
}
void glGetIntegerv(GLenum pname, GLint *params) {
    if (pname == GL_NUM_PROGRAM_BINARY_FORMATS) { *params = 1; return; }
    if (pname == GL_PROGRAM_BINARY_FORMATS) { params[0] = 0x9250; return; }
}
GLuint glCreateProgram(void) { return g_next_prog++; }
void glDeleteProgram(GLuint p) { (void)p; }
void glGetProgramiv(GLuint p, GLenum pname, GLint *params) {
    if (pname == GL_LINK_STATUS) { *params = GL_TRUE; return; }
    if (pname == GL_PROGRAM_BINARY_LENGTH) { *params = g_prog_len[p & 255]; return; }
}
void glProgramParameteri(GLuint p, GLenum pname, GLint value) { (void)p; (void)pname; (void)value; }
void glGetProgramBinary(GLuint p, GLsizei bufSize, GLsizei *len, GLenum *fmt, void *bin) {
    GLsizei n = g_prog_len[p & 255];
    assert(n <= bufSize);
    *len = n;
    *fmt = g_prog_fmt[p & 255];
    memcpy(bin, g_prog_data[p & 255], (size_t)n);
}
void glProgramBinary(GLuint p, GLenum fmt, const void *bin, GLsizei len) {
    g_prog_fmt[p & 255] = fmt;
    g_prog_len[p & 255] = len;
    memcpy(g_prog_data[p & 255], bin, (size_t)len);
}

#include "shader_cache.c"

static GLuint make_prog(uint8_t seed, GLsizei len) {
    GLuint p = glCreateProgram();
    g_prog_fmt[p & 255] = 0x9250;
    g_prog_len[p & 255] = len;
    for (GLsizei i = 0; i < len; i++)
        g_prog_data[p & 255][i] = (uint8_t)((seed * 37u + (unsigned)i * 13u) & 0xffu);
    return p;
}

static int count_bins(const char *dir) {
    DIR *d = __real_opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        size_t l = strlen(e->d_name);
        if (l > 4 && strcmp(e->d_name + l - 4, ".bin") == 0) n++;
    }
    closedir(d);
    return n;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *base = argv[1];

    /* 1. Verify slicing-by-4 sc_crc32 matches zlib crc32() bit-for-bit across all sizes & alignments */
    uint8_t *buf = malloc(70000);
    assert(buf);
    for (size_t i = 0; i < 70000; i++)
        buf[i] = (uint8_t)((i * 131u + (i >> 3) * 17u) ^ 0x5au);
    const size_t lengths[] = { 0, 1, 2, 3, 4, 5, 7, 8, 15, 16, 31, 32, 63, 64, 127, 255, 1024, 65537 };
    for (size_t li = 0; li < sizeof(lengths) / sizeof(*lengths); li++) {
        size_t n = lengths[li];
        for (size_t off = 0; off < 4; off++) {
            uint32_t got = sc_crc32(buf + off, n);
            uint32_t exp = (uint32_t)crc32(crc32(0L, Z_NULL, 0), buf + off, (uInt)n);
            assert(got == exp);
        }
    }
    free(buf);

    /* 2. Fresh cache dir: storing 64 shaders must do ZERO opendir scans after init purge */
    char dir1[512];
    snprintf(dir1, sizeof(dir1), "%s/cache_o1", base);
    setenv("ALICEHUB_SHADER_CACHE_DIR", dir1, 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_FILES", "256", 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_BYTES", "33554432", 1);
    g_opendir_calls = 0;
    gfx_shader_cache_init();
    assert(gfx_shader_cache_is_enabled());
    assert(g_opendir_calls == 1); /* initial signature purge scan */

    const char *vs[1] = { "void main(){}" };
    char keys[84][33];
    g_opendir_calls = 0;
    for (int i = 0; i < 64; i++) {
        char fs_buf[64];
        snprintf(fs_buf, sizeof(fs_buf), "// s%d\nvoid main(){}", i);
        const char *fs[1] = { fs_buf };
        assert(gfx_shader_cache_compute_key(vs, 1, fs, 1, NULL, 0, keys[i]));
        GLuint p = make_prog((uint8_t)i, 400);
        assert(gfx_shader_cache_store_program(keys[i], p));
    }
    assert(g_opendir_calls == 0);
    assert(count_bins(dir1) == 64);
    gfx_shader_cache_fini();

    /* 3. Warm boot on existing cache dir: 64 loads = 0 opendir; 20 new stores = exactly 1 initial scan */
    g_opendir_calls = 0;
    gfx_shader_cache_init();
    assert(gfx_shader_cache_is_enabled());
    assert(g_opendir_calls == 0);
    for (int i = 0; i < 64; i++) {
        GLuint loaded = gfx_shader_cache_load_program(keys[i]);
        assert(loaded != 0);
    }
    assert(g_opendir_calls == 0);
    for (int i = 64; i < 84; i++) {
        char fs_buf[64];
        snprintf(fs_buf, sizeof(fs_buf), "// s%d\nvoid main(){}", i);
        const char *fs[1] = { fs_buf };
        assert(gfx_shader_cache_compute_key(vs, 1, fs, 1, NULL, 0, keys[i]));
        GLuint p = make_prog((uint8_t)i, 400);
        assert(gfx_shader_cache_store_program(keys[i], p));
    }
    assert(g_opendir_calls == 1);
    assert(count_bins(dir1) == 84);
    gfx_shader_cache_fini();

    /* 4. Budget pruning still triggers cleanly ONLY when exceeding file/byte cap */
    char dir2[512];
    snprintf(dir2, sizeof(dir2), "%s/cache_cap", base);
    setenv("ALICEHUB_SHADER_CACHE_DIR", dir2, 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_FILES", "4", 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_BYTES", "1048576", 1);
    gfx_shader_cache_init();
    g_opendir_calls = 0;
    for (int i = 0; i < 7; i++) {
        char fs_buf[64];
        snprintf(fs_buf, sizeof(fs_buf), "// cap%d\nvoid main(){}", i);
        const char *fs[1] = { fs_buf };
        char k[33];
        assert(gfx_shader_cache_compute_key(vs, 1, fs, 1, NULL, 0, k));
        GLuint p = make_prog((uint8_t)(100 + i), 300);
        assert(gfx_shader_cache_store_program(k, p));
    }
    /* First 4 stores fit budget (0 scans); stores 5, 6, 7 each trigger 1 prune scan = 3 total */
    assert(g_opendir_calls == 3);
    assert(count_bins(dir2) <= 4);
    gfx_shader_cache_fini();

    puts("PASS_SHADER_CACHE_P1");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            mock_inc = tdir / "mock_inc"
            (mock_inc / "GLES3").mkdir(parents=True)
            (mock_inc / "GLES3/gl3.h").write_text(mock_gl_h, encoding="utf-8")
            src = tdir / "test_sc_p1.c"
            exe = tdir / "test_sc_p1"
            src.write_text(harness, encoding="utf-8")
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function",
                    f"-I{mock_inc}", f"-I{sdl2_inc}",
                    f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{SYS4 / 'include'}",
                    str(src),
                    "-Wl,--wrap=opendir",
                    "-l:libSDL2-2.0.so.0", "-lz",
                    "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe), str(tdir)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_SHADER_CACHE_P1", res.stdout)

    # ------------------------------------------------------------------
    # 2. video.c + input.c: telemetry cache, hoisted SDL_MapRGBA, macOS HiDPI
    # ------------------------------------------------------------------
    def test_video_telemetry_cache_amap_hoist_and_macos_hidpi_coords(self) -> None:
        video_src = (ROOT / "src/video.c").read_text(encoding="utf-8")
        self.assertIn("s_perf_telemetry_enabled", video_src)
        self.assertIn("s_cached_gl_renderer", video_src)
        self.assertNotIn('perf_record_present("xsystem4", (const char *)glGetString(GL_RENDERER))', video_src)
        self.assertIn("#ifdef ALICEHUB_MACOS", video_src)
        self.assertIn("window_flags |= SDL_WINDOW_ALLOW_HIGHDPI;", video_src)

        amap_fn = extract_c_function(ROOT / "src/video.c", "void gfx_init_texture_amap(")
        # Ensure SDL_MapRGBA appears ONCE (hoisted out of the loop)
        self.assertEqual(amap_fn.count("SDL_MapRGBA("), 1)

        win_to_draw_fn = extract_c_function(ROOT / "src/input.c", "static void macos_window_to_drawable(")
        draw_to_win_fn = extract_c_function(ROOT / "src/input.c", "static void macos_drawable_to_window(")

        harness = (
            r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

typedef unsigned int GLenum;
typedef unsigned int GLuint;
#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401

struct texture { GLuint handle; int w, h; };
static struct {
    SDL_Window *window;
    SDL_PixelFormat *format;
    int w, h;
    SDL_Rect viewport;
} sdl;

static uint32_t g_captured_pixels[256];
static int g_map_rgba_calls = 0;

static void *xmalloc(size_t n) { void *p = malloc(n); assert(p); return p; }
static void init_texture(struct texture *t, int w, int h) { t->handle = 7; t->w = w; t->h = h; }
static void glTexImage2D(GLenum tgt, int lvl, int ifmt, int w, int h, int b, GLenum fmt, GLenum typ, const void *px) {
    (void)tgt; (void)lvl; (void)ifmt; (void)b; (void)fmt; (void)typ;
    assert(w * h == 256);
    memcpy(g_captured_pixels, px, sizeof(g_captured_pixels));
}
static void track_live_texture(GLuint h, int w, int h2, GLenum fmt, bool r, bool o) {
    (void)h; (void)w; (void)h2; (void)fmt; (void)r; (void)o;
}
static void *find_live_texture(GLuint h) { (void)h; return NULL; }
static void build_alpha_mask_from_bytes(void *e, const uint8_t *a, int s, void *u) {
    (void)e; (void)a; (void)s; (void)u;
}

Uint32 __real_SDL_MapRGBA(const SDL_PixelFormat *format, Uint8 r, Uint8 g, Uint8 b, Uint8 a);
Uint32 __wrap_SDL_MapRGBA(const SDL_PixelFormat *format, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    g_map_rgba_calls++;
    return __real_SDL_MapRGBA(format, r, g, b, a);
}

/* Mock SDL window/drawable sizes for macOS Retina HiDPI coordinate mapping */
static int g_win_w = 1280, g_win_h = 720;
static int g_draw_w = 2560, g_draw_h = 1440;
void __wrap_SDL_GetWindowSize(SDL_Window *w, int *ow, int *oh) { (void)w; *ow = g_win_w; *oh = g_win_h; }
void __wrap_SDL_GL_GetDrawableSize(SDL_Window *w, int *ow, int *oh) { (void)w; *ow = g_draw_w; *oh = g_draw_h; }
"""
            + amap_fn
            + "\n"
            + win_to_draw_fn
            + "\n"
            + draw_to_win_fn
            + r"""
int main(void) {
    /* 1. gfx_init_texture_amap hoisted SDL_MapRGBA equivalence + call count == 1 */
    sdl.format = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA32);
    assert(sdl.format);
    uint8_t amap[256];
    for (int i = 0; i < 256; i++) amap[i] = (uint8_t)i;
    SDL_Color col = { 0x3a, 0x7c, 0xe5, 0xff };
    struct texture tex = {0};
    g_map_rgba_calls = 0;
    gfx_init_texture_amap(&tex, 16, 16, amap, col);
    assert(g_map_rgba_calls == 1);
    for (int i = 0; i < 256; i++) {
        uint32_t expected = __real_SDL_MapRGBA(sdl.format, col.r, col.g, col.b, amap[i]);
        assert(g_captured_pixels[i] == expected);
    }
    SDL_FreeFormat(sdl.format);

    /* 2. macOS Retina HiDPI 2x fullscreen mapping (1280x720 window -> 2560x1440 drawable) */
    sdl.window = (SDL_Window *)(uintptr_t)0x1;
    sdl.w = 1280; sdl.h = 720;
    sdl.viewport = (SDL_Rect){ 0, 0, 2560, 1440 };
    int dx, dy, wx, wy;
    macos_window_to_drawable(0, 0, &dx, &dy);
    assert(dx == 0 && dy == 0);
    macos_window_to_drawable(640, 360, &dx, &dy);
    assert(dx == 1280 && dy == 720);
    assert((dx - sdl.viewport.x) * sdl.w / sdl.viewport.w == 640);
    assert((dy - sdl.viewport.y) * sdl.h / sdl.viewport.h == 360);
    macos_window_to_drawable(1279, 719, &dx, &dy);
    assert((dx - sdl.viewport.x) * sdl.w / sdl.viewport.w == 1279);
    assert((dy - sdl.viewport.y) * sdl.h / sdl.viewport.h == 719);
    macos_drawable_to_window(2559, 1439, &wx, &wy);
    assert(wx == 1279 && wy == 719);

    /* 3. macOS Retina 2x pillarboxed 4:3 game (800x600 in 1280x720 window -> viewport {320, 0, 1920, 1440}) */
    sdl.w = 800; sdl.h = 600;
    sdl.viewport = (SDL_Rect){ 320, 0, 1920, 1440 };
    macos_window_to_drawable(160, 0, &dx, &dy);
    assert((dx - sdl.viewport.x) * sdl.w / sdl.viewport.w == 0 && dy == 0);
    macos_window_to_drawable(640, 360, &dx, &dy);
    assert((dx - sdl.viewport.x) * sdl.w / sdl.viewport.w == 400);
    assert((dy - sdl.viewport.y) * sdl.h / sdl.viewport.h == 300);
    int target_dx = 400 * sdl.viewport.w / sdl.w + sdl.viewport.x;
    int target_dy = 300 * sdl.viewport.h / sdl.h + sdl.viewport.y;
    macos_drawable_to_window(target_dx, target_dy, &wx, &wy);
    assert(wx == 640 && wy == 360);

    /* 4. Fractional 1.5x Retina (1280x720 -> 1920x1080) exact round-trip */
    g_draw_w = 1920; g_draw_h = 1080;
    sdl.w = 1280; sdl.h = 720;
    sdl.viewport = (SDL_Rect){ 0, 0, 1920, 1080 };
    macos_window_to_drawable(1279, 719, &dx, &dy);
    assert((dx - sdl.viewport.x) * sdl.w / sdl.viewport.w == 1279);
    assert((dy - sdl.viewport.y) * sdl.h / sdl.viewport.h == 719);
    macos_drawable_to_window(1279 * 1920 / 1280, 719 * 1080 / 720, &wx, &wy);
    assert(wx == 1279 && wy == 719);

    /* 5. External 1x monitor (1280x720 -> 1280x720) identity */
    g_draw_w = 1280; g_draw_h = 720;
    macos_window_to_drawable(513, 277, &dx, &dy);
    assert(dx == 513 && dy == 277);
    macos_drawable_to_window(513, 277, &wx, &wy);
    assert(wx == 513 && wy == 277);

    puts("PASS_VIDEO_INPUT_P1");
    return 0;
}
"""
        )
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_vid_in"
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    *pkg_flags(["sdl2"], "--cflags"),
                    "-x", "c", "-", "-o", str(exe),
                    "-Wl,--wrap=SDL_MapRGBA",
                    "-Wl,--wrap=SDL_GetWindowSize",
                    "-Wl,--wrap=SDL_GL_GetDrawableSize",
                    *pkg_flags(["sdl2"], "--libs"),
                ],
                input=harness,
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_VIDEO_INPUT_P1", res.stdout)

    # ------------------------------------------------------------------
    # 3. audio_mixer.c: debounced slider persistence & no-op flush skip
    # ------------------------------------------------------------------
    def test_audio_mixer_debounce_noop_skip_and_fini_flush(self) -> None:
        libsys4_units = [
            SYS4 / "src" / u
            for u in ("buffer.c", "ex.c", "file.c", "hashtable.c", "string.c", "system.c", "utfsjis.c", "zlib.c")
        ]
        harness = r"""
#define _GNU_SOURCE
#define ALICEHUB_OHOS 1
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL.h>
#include <sndfile.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/archive.h"
#include "system4/ex.h"
#include "system4/file.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "asset_manager.h"
#include "audio.h"
#include "id_pool.h"
#include "mixer.h"
#include "xsystem4.h"

struct config config;
struct ain *ain;
bool game_rance10, game_dohnadohna, game_evenicle2, game_rance03, game_ixseal;
bool game_okusama, game_haharanman, game_night_remaster, game_tsumamigui3_jun, game_tsumamigui3_ntr;
bool game_escalayer_reboot, game_tsumamigui3, game_maman;

int SDL_InitSubSystem(Uint32 f) { (void)f; return 0; }
SDL_AudioDeviceID SDL_OpenAudioDevice(const char *d, int c, const SDL_AudioSpec *w, SDL_AudioSpec *h, int a) {
    (void)d; (void)c; (void)a; *h = *w; return 2;
}
void SDL_PauseAudioDevice(SDL_AudioDeviceID d, int p) { (void)d; (void)p; }
void SDL_CloseAudioDevice(SDL_AudioDeviceID d) { (void)d; }
void SDL_LockAudioDevice(SDL_AudioDeviceID d) { (void)d; }
void SDL_UnlockAudioDevice(SDL_AudioDeviceID d) { (void)d; }
const char *SDL_GetError(void) { return ""; }
Uint32 SDL_GetTicks(void) { return 0; }
SNDFILE *sf_open(const char *p, int m, SF_INFO *s) { (void)p; (void)m; (void)s; return NULL; }
SNDFILE *sf_open_virtual(SF_VIRTUAL_IO *v, int m, SF_INFO *s, void *u) { (void)v; (void)m; (void)s; (void)u; return NULL; }
int sf_close(SNDFILE *s) { (void)s; return 0; }
int sf_error(SNDFILE *s) { (void)s; return 0; }
const char *sf_strerror(SNDFILE *s) { (void)s; return ""; }
sf_count_t sf_seek(SNDFILE *s, sf_count_t f, int w) { (void)s; (void)f; (void)w; return 0; }
sf_count_t sf_readf_float(SNDFILE *s, float *p, sf_count_t f) { (void)s; (void)p; (void)f; return 0; }
bool asset_exists_by_name(enum asset_type t, const char *n, int *id) { (void)t; (void)n; (void)id; return false; }
struct archive_data *asset_get(enum asset_type t, int no) { (void)t; (void)no; return NULL; }
struct archive_data *asset_get_by_name(enum asset_type t, const char *n, int *id) { (void)t; (void)n; (void)id; return NULL; }
void asset_foreach_file(enum asset_type t, void (*cb)(struct archive_data*, void*), void *u) { (void)t; (void)cb; (void)u; }
void bgi_read(const char *p) { (void)p; }
struct bgi *bgi_get(int n) { (void)n; return NULL; }
void wai_load(const char *p) { (void)p; }
struct wai *wai_get(int n) { (void)n; return NULL; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
char *gamedir_path_icase(const char *p) { (void)p; return NULL; }
void audio_metadata_reset(void) {}

static int g_mixer_tmp_writes = 0;
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode) {
    if (path && mode && mode[0] == 'w' && strstr(path, ".alicehub-mixer.cfg.tmp"))
        g_mixer_tmp_writes++;
    return __real_fopen(path, mode);
}

#include "audio_mixer.c"

int main(int argc, char **argv) {
    assert(argc == 2);
    static char *ch_names[3] = { "Master", "BGM", "SE" };
    static int ch_vols[3] = { 100, 80, 80 };
    memset(&config, 0, sizeof(config));
    config.default_volume = 100;
    config.mixer_nr_channels = 3;
    config.mixer_channels = ch_names;
    config.mixer_volumes = ch_vols;
    config.save_dir = strdup(argv[1]);

    mixer_init();
    assert(g_mixer_tmp_writes == 0);

    /* 1. Initial change persists once */
    assert(mixer_set_volume(1, 50));
    assert(g_mixer_tmp_writes == 1);
    assert(!atomic_load(&mixer_state_dirty));

    /* 2. 30 rapid slider ticks produce ZERO synchronous disk writes inside mixer_set_volume() */
    for (int v = 51; v <= 80; v++) {
        assert(mixer_set_volume(1, v));
    }
    assert(g_mixer_tmp_writes == 1);
    assert(atomic_load(&mixer_state_dirty));
    assert(mixer_state_dirty_ms > 0);

    /* 3. Even after debounce window passes, mixer_set_volume() defers disk IO to periodic tick */
    mixer_state_last_flush_ms = (mixer_state_last_flush_ms > 500) ? (mixer_state_last_flush_ms - 500) : 0;
    assert(mixer_set_volume(1, 81));
    assert(g_mixer_tmp_writes == 1);
    assert(atomic_load(&mixer_state_dirty));

    /* Periodic tick commits the coalesced state in a single write */
    mixer_flush_state(false);
    assert(g_mixer_tmp_writes == 2);
    assert(!atomic_load(&mixer_state_dirty));

    /* 4. Reverting slider back to already-persisted value skips disk IO completely */
    assert(mixer_set_volume(1, 30));
    assert(mixer_set_volume(1, 81));
    assert(atomic_load(&mixer_state_dirty));
    mixer_flush_state(true);
    assert(g_mixer_tmp_writes == 2);
    assert(!atomic_load(&mixer_state_dirty));

    /* 5. Pending dirty volume change is unconditionally flushed by mixer_fini() */
    assert(mixer_set_volume(2, 45));
    assert(atomic_load(&mixer_state_dirty));
    assert(g_mixer_tmp_writes == 2);
    assert(mixer_fini());
    assert(g_mixer_tmp_writes == 3);
    assert(!atomic_load(&mixer_state_dirty));

    /* Re-init confirms value 45 was persisted by mixer_fini() */
    mixer_init();
    int v2 = -1;
    assert(mixer_get_volume(2, &v2) && v2 == 45);
    assert(mixer_fini());
    free(config.save_dir);
    puts("PASS_AUDIO_MIXER_P1");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            save_dir = tdir / "save"
            save_dir.mkdir()
            src = tdir / "test_mixer_p1.c"
            exe = tdir / "test_mixer_p1"
            src.write_text(harness, encoding="utf-8")
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O2", "-Wall", "-Wextra",
                    "-Werror=implicit-function-declaration",
                    "-Wno-unused-parameter", "-Wno-unused-function",
                    "-Wno-sign-compare", "-Wno-type-limits",
                    f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{SYS4 / 'include'}",
                    *pkg_flags(["sdl2", "sndfile"], "--cflags"),
                    str(src),
                    *[str(u) for u in libsys4_units],
                    "-Wl,--wrap=fopen",
                    "-lm", "-lz",
                    "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe), str(save_dir)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_AUDIO_MIXER_P1", res.stdout)

    # ------------------------------------------------------------------
    # 4. quicksave.c: single fopen() + fstat() per slot
    # ------------------------------------------------------------------
    def test_quicksave_list_single_open_per_slot(self) -> None:
        qs_src = (ROOT / "src/quicksave.c").read_text(encoding="utf-8")
        self.assertNotIn("qs_get_file_size(", qs_src)
        self.assertIn("qs_inspect_slot_file(", qs_src)
        self.assertIn("fstat(", qs_src)

        inspect_fn = extract_c_function(ROOT / "src/quicksave.c", "static bool qs_inspect_slot_file(")
        list_fn = extract_c_function(ROOT / "src/quicksave.c", "char *quicksave_list_json(")
        dir_path_fn = extract_c_function(ROOT / "src/quicksave.c", "static char *qs_dir_path(")
        slot_path_fn = extract_c_function(ROOT / "src/quicksave.c", "static char *qs_slot_path(")
        get_u64_fn = extract_c_function(ROOT / "src/quicksave.c", "static uint64_t qs_get_u64(")

        harness = (
            r"""
#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "system4.h"
#include "system4/file.h"
#include "system4/little_endian.h"
#include "cJSON.h"

#define QUICKSAVE_MAX_SLOTS 10
#define QUICKSAVE_FORMAT_VERSION 1u
#define AHQS_MAGIC_0 'A'
#define AHQS_MAGIC_1 'H'
#define AHQS_MAGIC_2 'Q'
#define AHQS_MAGIC_3 'S'
#define AHQS_HEADER_SIZE 32

static struct { char *save_dir; } config;
static int g_slot_opens[16];
static uint64_t g_live_sig = 0x1122334455667788ULL;

static uint64_t quicksave_compute_ain_signature(void) { return g_live_sig; }

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode) {
    if (path && mode && mode[0] == 'r') {
        const char *p = strstr(path, "slot_");
        if (p && strstr(p, ".ahqs")) {
            int slot = atoi(p + 5);
            if (slot >= 1 && slot <= 10)
                g_slot_opens[slot]++;
        }
    }
    return __real_fopen(path, mode);
}
"""
            + get_u64_fn
            + "\n"
            + dir_path_fn
            + "\n"
            + slot_path_fn
            + "\n"
            + inspect_fn
            + "\n"
            + list_fn
            + r"""
static void write_slot(const char *dir, int slot, uint64_t sig, uint64_t ts, size_t extra, bool corrupt) {
    char p[512];
    snprintf(p, sizeof(p), "%s/.alicehub_quicksave/slot_%d.ahqs", dir, slot);
    FILE *fp = __real_fopen(p, "wb");
    assert(fp);
    if (corrupt) {
        fwrite("BAD!", 1, 4, fp);
    } else {
        uint8_t hdr[AHQS_HEADER_SIZE] = {0};
        hdr[0] = 'A'; hdr[1] = 'H'; hdr[2] = 'Q'; hdr[3] = 'S';
        hdr[4] = 1;
        for (int i = 0; i < 8; i++) hdr[8 + i] = (uint8_t)(sig >> (i * 8));
        for (int i = 0; i < 8; i++) hdr[16 + i] = (uint8_t)(ts >> (i * 8));
        fwrite(hdr, 1, sizeof(hdr), fp);
        for (size_t i = 0; i < extra; i++) fputc((int)(i & 0xff), fp);
    }
    fclose(fp);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    config.save_dir = argv[1];
    char qsdir[512];
    snprintf(qsdir, sizeof(qsdir), "%s/.alicehub_quicksave", argv[1]);
    mkdir(qsdir, 0755);
    write_slot(argv[1], 1, g_live_sig, 1700000001000ULL, 100, false);
    write_slot(argv[1], 2, 0xdeadbeefULL, 1700000002000ULL, 250, false);
    write_slot(argv[1], 3, g_live_sig, 0, 0, true);

    char *json = quicksave_list_json();
    assert(json);
    for (int s = 1; s <= 10; s++)
        assert(g_slot_opens[s] == 1); /* EXACTLY 1 open per slot, ZERO double fopen! */

    cJSON *root = cJSON_Parse(json);
    assert(root);
    cJSON *slots = cJSON_GetObjectItemCaseSensitive(root, "slots");
    assert(cJSON_IsArray(slots) && cJSON_GetArraySize(slots) == 10);

    cJSON *s1 = cJSON_GetArrayItem(slots, 0);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(s1, "exists")));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(s1, "compatible")));
    assert((int64_t)cJSON_GetObjectItem(s1, "sizeBytes")->valuedouble == 132);
    assert((uint64_t)cJSON_GetObjectItem(s1, "timestampMs")->valuedouble == 1700000001000ULL);

    cJSON *s2 = cJSON_GetArrayItem(slots, 1);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(s2, "exists")));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(s2, "compatible")));
    assert((int64_t)cJSON_GetObjectItem(s2, "sizeBytes")->valuedouble == 282);

    cJSON *s3 = cJSON_GetArrayItem(slots, 2);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(s3, "exists")));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(s3, "compatible")));
    assert((int64_t)cJSON_GetObjectItem(s3, "sizeBytes")->valuedouble == 4);

    cJSON *s4 = cJSON_GetArrayItem(slots, 3);
    assert(cJSON_IsFalse(cJSON_GetObjectItem(s4, "exists")));
    assert(cJSON_GetObjectItem(s4, "sizeBytes") == NULL);

    cJSON_Delete(root);
    free(json);
    puts("PASS_QUICKSAVE_SINGLE_OPEN_P1");
    return 0;
}
"""
        )
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            save_dir = tdir / "qs"
            save_dir.mkdir()
            src = tdir / "test_qs_p1.c"
            exe = tdir / "test_qs_p1"
            src.write_text(harness, encoding="utf-8")
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    f"-I{ROOT / 'include'}", f"-I{SYS4 / 'include'}",
                    str(src), str(ROOT / "src/cJSON.c"), str(SYS4 / "src/file.c"),
                    str(SYS4 / "src/string.c"), str(SYS4 / "src/system.c"), str(SYS4 / "src/utfsjis.c"),
                    "-Wl,--wrap=fopen",
                    "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe), str(save_dir)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_QUICKSAVE_SINGLE_OPEN_P1", res.stdout)

    # ------------------------------------------------------------------
    # 5. font_freetype.c: reduced initial glyph buckets (256 / 128 Vita)
    # ------------------------------------------------------------------
    def test_font_freetype_reduced_initial_glyph_buckets(self) -> None:
        ft_src = (ROOT / "src/font_freetype.c").read_text(encoding="utf-8")
        self.assertNotIn("ht_create(4096)", ft_src)
        self.assertIn("FT_GLYPH_TABLE_INIT_BUCKETS", ft_src)

        for label, extra_def, expected_cap in (
            ("default", [], 256),
            ("vita", ["-DALICEHUB_VITA"], 128),
        ):
            harness = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "system4/hashtable.h"

#if defined(ALICEHUB_VITA) || defined(__vita__)
#define EXPECTED_INIT 128
#else
#define EXPECTED_INIT 256
#endif

/* Peek internal cap (first field of struct hash_table in hashtable.c) */
struct ht_peek { size_t cap; size_t len; size_t used; };

#include "font_freetype.c"

void gfx_init_texture_rmap(struct texture *t, int w, int h, uint8_t *r) { (void)t; (void)w; (void)h; (void)r; }
void gfx_font_size_fini(struct font_size *fs) { (void)fs; }
struct config config;

int main(void) {
    assert(FT_GLYPH_TABLE_INIT_BUCKETS == EXPECTED_INIT);
    struct hash_table *ht = ht_create(FT_GLYPH_TABLE_INIT_BUCKETS);
    assert(ht);
    assert(((struct ht_peek *)ht)->cap == EXPECTED_INIT);

    /* Insert 1500 CJK/ASCII codepoints -> auto-rehash grows smoothly with 100% accuracy */
    for (int i = 0; i < 1500; i++) {
        int cp = (i < 128) ? i : (0x4E00 + i);
        struct ht_slot *s = ht_put_int(ht, cp, NULL);
        s->value = (void *)(uintptr_t)(cp + 1);
    }
    assert(((struct ht_peek *)ht)->cap >= 2048);
    for (int i = 0; i < 1500; i++) {
        int cp = (i < 128) ? i : (0x4E00 + i);
        assert(ht_get_int(ht, cp, NULL) == (void *)(uintptr_t)(cp + 1));
    }
    ht_free_int(ht);
    puts("PASS_FT_BUCKETS_P1");
    return 0;
}
"""
            with tempfile.TemporaryDirectory() as tmp:
                exe = Path(tmp) / f"test_ft_{label}"
                subprocess.run(
                    [
                        CC, "-std=gnu11", "-O2", "-Wall", "-Wextra",
                        "-Werror=implicit-function-declaration",
                        "-Wno-unused-parameter", "-Wno-unused-function", "-Wno-sign-compare",
                        "-DUSE_GLES", "-DALICEHUB_LINUX", *extra_def,
                        f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{SYS4 / 'include'}",
                        *pkg_flags(["sdl2", "freetype2"], "--cflags"),
                        "-x", "c", "-",
                        str(SYS4 / "src/hashtable.c"), str(SYS4 / "src/file.c"),
                        str(SYS4 / "src/string.c"), str(SYS4 / "src/system.c"), str(SYS4 / "src/utfsjis.c"),
                        "-o", str(exe),
                        *pkg_flags(["sdl2", "freetype2"], "--libs"), "-lm",
                    ],
                    input=harness,
                    text=True,
                    check=True,
                )
                res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
                self.assertIn("PASS_FT_BUCKETS_P1", res.stdout)
                self.assertEqual(expected_cap, 128 if label == "vita" else 256)

    # ------------------------------------------------------------------
    # 6. PS Vita Hub 960x544, font streaming, ISO heap buf, FDI streaming, labels, CMake CA FATAL_ERROR
    # ------------------------------------------------------------------
    def test_vita_hub_960x544_asan_and_font_stream_order(self) -> None:
        picker_h = (SW / "picker_renderer.h").read_text(encoding="utf-8")
        # Switch bundled loader must try file-backed FT_New_Face BEFORE compressed gzread/FT_New_Memory_Face
        bundled_fn = extract_c_function(SW / "picker_renderer.h", "static inline void picker_load_bundled_fonts(")
        self.assertLess(bundled_fn.index("FT_New_Face("), bundled_fn.index("FT_New_Memory_Face("))

        # Vita runtime menu action pills use PlayStation symbols
        rm_c = (HUB / "runtime_menu.c").read_text(encoding="utf-8")
        self.assertIn('"□ 存档"', rm_c)
        self.assertIn('"△ 删除"', rm_c)

        # Vita CMakeLists.txt enforces FATAL_ERROR when cacert.pem is missing
        vita_cmake = (REPO / "cmake/vita/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("FATAL_ERROR", vita_cmake)
        self.assertNotIn("HTTPS downloads on PS Vita may fail", vita_cmake)

        # Compile & execute picker_renderer.h at native Vita 960x544 under AddressSanitizer
        harness = r"""
#define ALICEHUB_LINUX 1
#define ALICEHUB_VITA 1
#include <SDL.h>
#include "picker_renderer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel) { (void)out; (void)rel; return false; }

int main(void) {
    assert(PICKER_DESIGN_WIDTH == 1280 && PICKER_DESIGN_HEIGHT == 720);
    assert(PICKER_WIDTH == 960 && PICKER_HEIGHT == 544);
    assert(picker_sx(1280) == 960 && picker_sy(720) == 544);
    assert(picker_sx(640) == 480 && picker_sy(360) == 272);

    u16 *fb = calloc((size_t)PICKER_WIDTH * PICKER_HEIGHT, sizeof(u16));
    assert(fb);
    Picker p = { .pixels = fb, .stride = PICKER_WIDTH };

    /* Ambient bg LUT must succeed at 960x544 (scaled glow radii stay disjoint) */
    PickerAmbientBg bg;
    assert(picker_ambient_bg_init(&bg, PICKER_WIDTH, PICKER_HEIGHT));
    picker_ambient_bg_render(&bg, fb, ACCENT_ROSE, true);
    picker_ambient_bg_free(&bg);

    /* Full 1280x720 design-space primitives render cleanly into 960x544 buffer with zero ASan OOB */
    picker_gradient_panel(&p, 0, 0, PICKER_DESIGN_WIDTH, 95, 0, 0x161B2B, 0x101420, 235u);
    picker_gradient_h_bar(&p, 0, 95, PICKER_DESIGN_WIDTH, 2, ACCENT_ROSE, PRIMARY, ACCENT_CYAN);
    picker_panel_alpha(&p, 0, 631, PICKER_DESIGN_WIDTH, 1, 0, 0xFFFFFF, 28u);
    picker_gradient_panel(&p, 0, 632, PICKER_DESIGN_WIDTH, 88, 0, 0x131724, 0x0D1018, 255u);
    /* Bottom-most pixel row (y=543) must be filled by the footer panel (no bottom gap!) */
    assert(fb[(size_t)(PICKER_HEIGHT - 1) * PICKER_WIDTH + 10] != 0);

    picker_shadow(&p, 64, 250, CARD_WIDTH, 326, 22, 12, 8, 160u);
    picker_stroke_aa(&p, 64, 250, CARD_WIDTH, 326, 22, 2, PRIMARY, 255u);
    picker_placeholder(&p, 76, 262, "Rance");

    int aw = picker_sdim_x(ART_WIDTH), ah = picker_sdim_y(ART_HEIGHT);
    assert(aw == 188 && ah == 147);
    u16 *cover = calloc((size_t)aw * (size_t)ah, sizeof(u16));
    assert(cover);
    for (int i = 0; i < aw * ah; i++) cover[i] = picker_rgb(ACCENT_CYAN);
    picker_image(&p, 76, 262, ART_WIDTH, ART_HEIGHT, 16, cover);
    free(cover);

    picker_dim_rect(&p, 0, 0, PICKER_DESIGN_WIDTH, PICKER_DESIGN_HEIGHT, 128u);
    picker_panel(&p, -20, -20, 1400, 800, 20, SURFACE);

    free(fb);
    puts("PASS_VITA_960X544_P1");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_vita_960"
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O1", "-fsanitize=address", "-Wall", "-Wextra", "-Werror",
                    f"-I{SW}", f"-I{HUB}",
                    *pkg_flags(["sdl2", "freetype2", "libpng", "zlib"], "--cflags"),
                    "-x", "c", "-", "-o", str(exe),
                    *pkg_flags(["sdl2", "freetype2", "libpng", "zlib"], "--libs"),
                ],
                input=harness,
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_VITA_960X544_P1", res.stdout)

    def test_import_iso_heap_buffer_and_import_fdi_streaming_memory_bound(self) -> None:
        iso_src = (HUB / "import_iso.c").read_text(encoding="utf-8")
        self.assertNotIn("unsigned char buffer[32 * SECTOR]", iso_src)
        self.assertIn("malloc(buf_cap)", iso_src)

        # Build a minimal valid FAT16 .fdi image with a 256 KiB file spanning 128 clusters (2 KiB/cluster)
        # and verify import_fdi() streams in <= 64 KiB chunks without allocating the whole 256 KiB file!
        bps = 512
        spc = 4  # 2048 bytes per cluster
        rsv = 1
        nfats = 1
        root_ent = 64
        root_secs = (root_ent * 32) // bps  # 4
        # FAT16 needs >= 4085 clusters
        total_clusters = 4100
        spf = ((total_clusters + 2) * 2 + bps - 1) // bps  # 17
        tot_secs = rsv + nfats * spf + root_secs + total_clusters * spc
        data_size = tot_secs * bps
        hdr_size = 4096

        file_size = 256 * 1024  # 256 KiB = 128 clusters
        file_payload = bytes((i * 73 + (i >> 8) * 19) & 0xFF for i in range(file_size))

        boot = bytearray(bps)
        boot[0:3] = b"\xeb\x3c\x90"
        struct.pack_into("<H", boot, 11, bps)
        boot[13] = spc
        struct.pack_into("<H", boot, 14, rsv)
        boot[16] = nfats
        struct.pack_into("<H", boot, 17, root_ent)
        struct.pack_into("<H", boot, 19, tot_secs if tot_secs < 65536 else 0)
        boot[21] = 0xF8
        struct.pack_into("<H", boot, 22, spf)
        struct.pack_into("<H", boot, 24, 32)
        struct.pack_into("<H", boot, 26, 2)
        struct.pack_into("<I", boot, 32, tot_secs if tot_secs >= 65536 else 0)

        fat = bytearray(spf * bps)
        struct.pack_into("<H", fat, 0, 0xFFF8)
        struct.pack_into("<H", fat, 2, 0xFFFF)
        n_clusters = file_size // (spc * bps)  # 128
        for c in range(2, 2 + n_clusters - 1):
            struct.pack_into("<H", fat, c * 2, c + 1)
        struct.pack_into("<H", fat, (2 + n_clusters - 1) * 2, 0xFFFF)

        root_dir = bytearray(root_secs * bps)
        root_dir[0:11] = b"BIGFILE BIN"
        root_dir[11] = 0x20
        struct.pack_into("<H", root_dir, 26, 2)  # start cluster 2
        struct.pack_into("<I", root_dir, 28, file_size)

        # Anex86 FDI header (4096 bytes)
        anex_hdr = bytearray(hdr_size)
        # geom = sec_size * sectors * heads * cyls <= data_size
        struct.pack_into("<IIIIIIII", anex_hdr, 0, 0, 0x90, hdr_size, data_size, bps, 32, 2, tot_secs // 64)

        harness = r"""
#include "local_import.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t g_max_alloc = 0;
void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n) {
    if (n > g_max_alloc) g_max_alloc = n;
    return __real_malloc(n);
}
void *__real_realloc(void *p, size_t n);
void *__wrap_realloc(void *p, size_t n) {
    if (n > g_max_alloc) g_max_alloc = n;
    return __real_realloc(p, n);
}

static bool cb_ok(void *ctx, const char *label, uint64_t done, uint64_t total) {
    (void)ctx; (void)label; (void)done; (void)total;
    return true;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    ImportCallbacks cb = { .update = cb_ok };
    g_max_alloc = 0;
    assert(import_fdi(argv[1], argv[2], &cb));
    /* Peak single allocation must be way smaller than the 256 KiB extracted file! */
    assert(g_max_alloc <= 65536u);
    printf("PASS_FDI_STREAM_P1 max_alloc=%zu\n", g_max_alloc);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            fdi_path = tdir / "disk.fdi"
            out_dir = tdir / "out"
            out_dir.mkdir()
            with fdi_path.open("wb") as fp:
                fp.write(anex_hdr)
                fp.write(boot)
                fp.write(fat)
                fp.write(root_dir)
                fp.write(file_payload)
                # Pad remaining image size so vol_size matches data_size
                cur_vol = len(boot) + len(fat) + len(root_dir) + len(file_payload)
                fp.truncate(hdr_size + data_size)
                assert cur_vol <= data_size

            exe = tdir / "test_fdi_stream"
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    f"-I{HUB}",
                    str(HUB / "import_fdi.c"), str(HUB / "import_iso.c"), str(HUB / "import_zip.c"),
                    str(HUB / "local_import.c"), str(HUB / "install_transaction.c"),
                    str(HUB / "fs_util.c"), str(HUB / "model.c"),
                    "-x", "c", "-",
                    "-Wl,--wrap=malloc", "-Wl,--wrap=realloc", "-lz",
                    "-o", str(exe),
                ],
                input=harness,
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe), str(fdi_path), str(out_dir)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_FDI_STREAM_P1", res.stdout)
            extracted = (out_dir / "BIGFILE.BIN").read_bytes()
            self.assertEqual(extracted, file_payload)

    # ------------------------------------------------------------------
    # 7. Switch 60 FPS idle sleep, stick + touch, async sync & Steam Deck OSK
    # ------------------------------------------------------------------
    def test_switch_stick_deadzone_touch_async_sync_and_steamdeck_osk(self) -> None:
        app_c = (HUB / "app.c").read_text(encoding="utf-8")
        # Switch 60 FPS: svcSleepThread guarded behind !drew && !app.dirty && !app.artwork_pending && !hub_has_active_animation
        self.assertIn("!drew && !app.dirty && !app.artwork_pending", app_c)
        self.assertIn("hidInitializeTouchScreen();", app_c)
        self.assertIn("hidGetTouchScreenStates(&touch, 1)", app_c)
        self.assertIn("switch_asset_sync_start();", app_c)
        self.assertIn("switch_asset_sync_join();", app_c)
        self.assertIn("app->loaded_artwork = app->screen_anim_active;", app_c)

        # Steam Deck OSK hints & steam://open/keyboard fallback + SDL_StopTextInput on close
        self.assertIn("SDL_HINT_ENABLE_SCREEN_KEYBOARD", app_c)
        self.assertIn("SDL_HINT_IME_SHOW_UI", app_c)
        self.assertIn("steam://open/keyboard", app_c)
        self.assertIn("SDL_StopTextInput();", app_c)

        stick_fn = extract_c_function(HUB / "app.c", "static u64 switch_stick_directions(")
        steamos_fn = extract_c_function(HUB / "app.c", "static bool hub_is_steamos_gamepad_ui(")
        osk_fn = extract_c_function(HUB / "app.c", "static void hub_modal_request_osk(")

        harness = (
            r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

typedef uint64_t u64;
typedef int32_t s32;
enum {
    HidNpadButton_Left = 1ULL << 12,
    HidNpadButton_Up = 1ULL << 13,
    HidNpadButton_Right = 1ULL << 14,
    HidNpadButton_Down = 1ULL << 15,
    HidNpadButton_StickLLeft = 1ULL << 16,
    HidNpadButton_StickLUp = 1ULL << 17,
    HidNpadButton_StickLRight = 1ULL << 18,
    HidNpadButton_StickLDown = 1ULL << 19,
};
typedef struct { s32 x, y; } HidAnalogStickState;
typedef struct { HidAnalogStickState stick; } PadState;
static HidAnalogStickState padGetStickPos(const PadState *p, unsigned i) { (void)i; return p->stick; }

typedef struct { struct { SDL_Window *window; } picker; } HubApp;

static int g_start_text_calls = 0;
static int g_set_rect_calls = 0;
static int g_open_url_calls = 0;
static char g_last_url[128];
static SDL_bool g_osk_shown = SDL_FALSE;

void __wrap_SDL_StartTextInput(void) { g_start_text_calls++; }
void __wrap_SDL_SetTextInputRect(const SDL_Rect *r) { (void)r; g_set_rect_calls++; }
SDL_bool __wrap_SDL_IsScreenKeyboardShown(SDL_Window *w) { (void)w; return g_osk_shown; }
int __wrap_SDL_OpenURL(const char *url) {
    g_open_url_calls++;
    snprintf(g_last_url, sizeof(g_last_url), "%s", url ? url : "");
    return 0;
}
"""
            + stick_fn
            + "\n"
            + steamos_fn
            + "\n"
            + osk_fn
            + r"""
int main(void) {
    /* 1. Switch left analog stick deadzone & direction mapping */
    PadState pad = {0};
    pad.stick = (HidAnalogStickState){ 16384, -16384 }; /* at deadzone boundary -> zero */
    assert(switch_stick_directions(&pad, 0) == 0);
    pad.stick = (HidAnalogStickState){ 5000, 3000 }; /* Joy-Con drift -> zero even if digital bit set */
    assert(switch_stick_directions(&pad, HidNpadButton_StickLUp) == 0);
    pad.stick = (HidAnalogStickState){ 0, 20000 };
    assert(switch_stick_directions(&pad, 0) == HidNpadButton_Up);
    pad.stick = (HidAnalogStickState){ 0, -25000 };
    assert(switch_stick_directions(&pad, 0) == HidNpadButton_Down);
    pad.stick = (HidAnalogStickState){ -22000, 0 };
    assert(switch_stick_directions(&pad, 0) == HidNpadButton_Left);
    pad.stick = (HidAnalogStickState){ 28000, 19000 };
    assert(switch_stick_directions(&pad, 0) == (HidNpadButton_Right | HidNpadButton_Up));
    /* Digital StickL fallback when analog axes are zero */
    pad.stick = (HidAnalogStickState){ 0, 0 };
    assert(switch_stick_directions(&pad, HidNpadButton_StickLLeft) == HidNpadButton_Left);

    /* 2. Steam Deck / SteamOS OSK invocation */
    HubApp app = { .picker = { .window = (SDL_Window *)(uintptr_t)0x1 } };
    SDL_Rect r = { 246, 314, 788, 56 };
    unsetenv("SteamDeck");
    unsetenv("SteamGamepadUI");
    unsetenv("STEAM_GAMEPADUI");
    assert(!hub_is_steamos_gamepad_ui());
    hub_modal_request_osk(&app, &r);
    assert(g_start_text_calls == 1 && g_set_rect_calls == 1 && g_open_url_calls == 0);

    /* Under SteamDeck=1 with OSK not yet shown -> calls steam://open/keyboard fallback */
    setenv("SteamDeck", "1", 1);
    assert(hub_is_steamos_gamepad_ui());
    g_osk_shown = SDL_FALSE;
    hub_modal_request_osk(&app, &r);
    assert(g_start_text_calls == 2 && g_open_url_calls == 1);
    assert(strcmp(g_last_url, "steam://open/keyboard") == 0);

    /* When SDL reports OSK already shown -> no redundant steam://open/keyboard call */
    g_osk_shown = SDL_TRUE;
    hub_modal_request_osk(&app, &r);
    assert(g_start_text_calls == 3 && g_open_url_calls == 1);

    puts("PASS_SWITCH_STEAMDECK_UX_P1");
    return 0;
}
"""
        )
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_ux_p1"
            subprocess.run(
                [
                    CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    *pkg_flags(["sdl2"], "--cflags"),
                    "-x", "c", "-",
                    "-Wl,--wrap=SDL_StartTextInput",
                    "-Wl,--wrap=SDL_SetTextInputRect",
                    "-Wl,--wrap=SDL_IsScreenKeyboardShown",
                    "-Wl,--wrap=SDL_OpenURL",
                    *pkg_flags(["sdl2"], "--libs"),
                    "-o", str(exe),
                ],
                input=harness,
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("PASS_SWITCH_STEAMDECK_UX_P1", res.stdout)


if __name__ == "__main__":
    unittest.main()
