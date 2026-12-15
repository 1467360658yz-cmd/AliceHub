#!/usr/bin/env python3
"""Native C regression tests for xsystem4 OpenGL ES shader binary caching."""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = ROOT.parent
CC = os.environ.get("CC", "cc")


def find_gles_env():
    """Return (sdl2_inc, cglm_inc, gles_inc) if real Mesa GLES3 + SDL2 headers exist."""
    sdl2_candidates = [Path("/usr/include/SDL2"), Path("/usr/local/include/SDL2")]
    cglm_candidates = [Path("/usr/include"), Path("/usr/local/include")]
    gles_candidates = [Path("/usr/include"), Path("/usr/local/include")]

    sdl2_inc = next((p for p in sdl2_candidates if (p / "SDL.h").is_file()), None)
    cglm_inc = next((p for p in cglm_candidates if (p / "cglm/cglm.h").is_file()), None)
    gles_inc = next((p for p in gles_candidates if (p / "GLES3/gl3.h").is_file()), None)
    if not (sdl2_inc and cglm_inc and gles_inc):
        return None
    if shutil.which("ldconfig"):
        ld = subprocess.run(["ldconfig", "-p"], capture_output=True, text=True)
        if "libGLESv2.so.2" not in ld.stdout or "libSDL2-2.0.so.0" not in ld.stdout:
            return None
    return sdl2_inc, cglm_inc, gles_inc


class ShaderBinaryCacheRegressionTests(unittest.TestCase):
    def test_shader_cache_unit_mock_gles3(self):
        """Exhaustive mock-GLES3 unit test of real src/shader_cache.c."""
        sdl2_inc = next((p for p in (Path("/usr/include/SDL2"), Path("/usr/local/include/SDL2"))
                         if (p / "SDL.h").is_file()), None)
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
#define GL_INVALID_ENUM 0x0500
#define GL_INVALID_VALUE 0x0501
#define GL_INVALID_OPERATION 0x0502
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
#include <SDL.h>

#define USE_GLES 1
#include "gfx/gl.h"
#include "system4.h"

void sys_error(const char *fmt, ...) { (void)fmt; abort(); }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void sys_message(const char *fmt, ...) { (void)fmt; }

/* Configurable mock GLES 3.0 driver */
static GLenum g_gl_err = GL_NO_ERROR;
static const char *g_vendor = "Qualcomm";
static const char *g_renderer = "Adreno (TM) 740";
static const char *g_version = "OpenGL ES 3.2 V@0615.0";
static const char *g_glsl = "OpenGL ES GLSL ES 3.20";
static GLint g_formats[4] = { 0x9250, 0x9251, 0, 0 };
static GLint g_num_formats = 2;

static GLuint g_next_prog = 1;
static bool g_prog_alive[256];
static bool g_prog_linked[256];
static bool g_prog_retrievable[256];
static GLenum g_prog_format[256];
static uint8_t g_prog_blob[256][2048];
static GLsizei g_prog_blob_len[256];

static int g_param_calls = 0;
static int g_get_bin_calls = 0;
static int g_load_bin_calls = 0;
static int g_delete_prog_calls = 0;
static bool g_reject_binary_unlink = false;
static bool g_reject_binary_gl_err = false;
static GLenum g_last_loaded_format = 0;
static uint8_t g_last_loaded_blob[2048];
static GLsizei g_last_loaded_len = 0;

GLenum glGetError(void) {
    GLenum e = g_gl_err;
    g_gl_err = GL_NO_ERROR;
    return e;
}

const GLubyte *glGetString(GLenum name) {
    switch (name) {
    case GL_VENDOR: return (const GLubyte *)g_vendor;
    case GL_RENDERER: return (const GLubyte *)g_renderer;
    case GL_VERSION: return (const GLubyte *)g_version;
    case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *)g_glsl;
    default: return NULL;
    }
}

void glGetIntegerv(GLenum pname, GLint *params) {
    if (pname == GL_NUM_PROGRAM_BINARY_FORMATS) {
        *params = g_num_formats;
    } else if (pname == GL_PROGRAM_BINARY_FORMATS) {
        for (GLint i = 0; i < g_num_formats; i++)
            params[i] = g_formats[i];
    } else {
        *params = 0;
    }
}

GLuint glCreateProgram(void) {
    GLuint id = g_next_prog++;
    assert(id < 256);
    g_prog_alive[id] = true;
    g_prog_linked[id] = false;
    g_prog_retrievable[id] = false;
    g_prog_format[id] = 0;
    g_prog_blob_len[id] = 0;
    return id;
}

void glDeleteProgram(GLuint p) {
    g_delete_prog_calls++;
    if (p > 0 && p < 256)
        g_prog_alive[p] = false;
}

void glProgramParameteri(GLuint p, GLenum pname, GLint value) {
    g_param_calls++;
    if (pname == GL_PROGRAM_BINARY_RETRIEVABLE_HINT && p > 0 && p < 256)
        g_prog_retrievable[p] = (value == GL_TRUE);
}

void glGetProgramiv(GLuint p, GLenum pname, GLint *params) {
    if (pname == GL_LINK_STATUS) {
        *params = (p > 0 && p < 256 && g_prog_linked[p]) ? GL_TRUE : GL_FALSE;
    } else if (pname == GL_PROGRAM_BINARY_LENGTH) {
        *params = (p > 0 && p < 256) ? g_prog_blob_len[p] : 0;
    } else {
        *params = 0;
    }
}

void glGetProgramBinary(GLuint p, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary) {
    g_get_bin_calls++;
    assert(p > 0 && p < 256 && g_prog_alive[p]);
    GLsizei n = g_prog_blob_len[p];
    if (n > bufSize) n = bufSize;
    if (length) *length = n;
    if (binaryFormat) *binaryFormat = g_prog_format[p];
    if (binary && n > 0) memcpy(binary, g_prog_blob[p], (size_t)n);
}

void glProgramBinary(GLuint p, GLenum binaryFormat, const void *binary, GLsizei length) {
    g_load_bin_calls++;
    assert(p > 0 && p < 256 && g_prog_alive[p]);
    g_last_loaded_format = binaryFormat;
    g_last_loaded_len = length;
    if (length > 0 && length <= (GLsizei)sizeof(g_last_loaded_blob))
        memcpy(g_last_loaded_blob, binary, (size_t)length);
    if (g_reject_binary_gl_err) {
        g_gl_err = GL_INVALID_OPERATION;
        g_prog_linked[p] = false;
        return;
    }
    if (g_reject_binary_unlink) {
        g_prog_linked[p] = false;
        return;
    }
    g_prog_linked[p] = true;
}

#include "shader_cache.c"

static int count_bin_files(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    int count = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (sc_ends_with(ent->d_name, ".bin"))
            count++;
    }
    closedir(d);
    return count;
}

static GLuint make_mock_linked_program(GLenum fmt, uint8_t fill_byte, GLsizei payload_len) {
    GLuint p = glCreateProgram();
    gfx_shader_cache_prepare_program(p);
    assert(g_prog_retrievable[p]);
    g_prog_linked[p] = true;
    g_prog_format[p] = fmt;
    g_prog_blob_len[p] = payload_len;
    for (GLsizei i = 0; i < payload_len; i++)
        g_prog_blob[p][i] = (uint8_t)(fill_byte ^ (i & 0xff));
    return p;
}

static void verify_crypto_primitives(void) {
    // NIST SHA-256("") = e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
    struct sha256_ctx ctx;
    uint8_t dig[32];
    sha256_init(&ctx);
    sha256_final(&ctx, dig);
    assert(dig[0] == 0xe3 && dig[1] == 0xb0 && dig[2] == 0xc4 && dig[3] == 0x42);
    assert(dig[30] == 0xb8 && dig[31] == 0x55);

    // NIST SHA-256("abc") = ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
    sha256_init(&ctx);
    sha256_update(&ctx, "abc", 3);
    sha256_final(&ctx, dig);
    assert(dig[0] == 0xba && dig[1] == 0x78 && dig[2] == 0x16 && dig[3] == 0xbf);
    assert(dig[30] == 0x15 && dig[31] == 0xad);

    // IEEE 802.3 CRC32("123456789") = 0xCBF43926
    uint32_t crc = sc_crc32((const uint8_t *)"123456789", 9);
    assert(crc == 0xcbf43926u);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *base_tmp = argv[1];
    char dir_main[512], dir_dis[512], dir_zero[512], dir_budget[512];
    snprintf(dir_main, sizeof(dir_main), "%s/main_cache", base_tmp);
    snprintf(dir_dis, sizeof(dir_dis), "%s/disabled_cache", base_tmp);
    snprintf(dir_zero, sizeof(dir_zero), "%s/zero_fmt_cache", base_tmp);
    snprintf(dir_budget, sizeof(dir_budget), "%s/budget_cache", base_tmp);

    verify_crypto_primitives();

    // 1. Explicit disable via ALICEHUB_SHADER_CACHE=0
    setenv("ALICEHUB_SHADER_CACHE", "0", 1);
    setenv("ALICEHUB_SHADER_CACHE_DIR", dir_dis, 1);
    gfx_shader_cache_init();
    assert(!gfx_shader_cache_is_enabled());
    assert(!sc_is_dir(dir_dis));
    gfx_shader_cache_fini();

    // 2. Unsupported driver (GL_NUM_PROGRAM_BINARY_FORMATS == 0, e.g. iOS)
    unsetenv("ALICEHUB_SHADER_CACHE");
    setenv("ALICEHUB_SHADER_CACHE_DIR", dir_zero, 1);
    g_num_formats = 0;
    gfx_shader_cache_init();
    assert(!gfx_shader_cache_is_enabled());
    assert(!sc_is_dir(dir_zero));
    gfx_shader_cache_fini();
    g_num_formats = 2;

    // 3. Enabled: key sensitivity, cold miss, atomic store, warm hit
    setenv("ALICEHUB_SHADER_CACHE", "1", 1);
    setenv("ALICEHUB_SHADER_CACHE_DIR", dir_main, 1);
    gfx_shader_cache_init();
    assert(gfx_shader_cache_is_enabled());

    struct gfx_shader_cache_stats st = {0};
    gfx_shader_cache_get_stats(&st);
    assert(st.enabled && st.driver_fingerprint != 0);

    const char *vs1[3] = { "#version 300 es\n", "", "void main(){}" };
    const char *vs1_null[3] = { "#version 300 es\n", NULL, "void main(){}" };
    const char *fs1[3] = { "#version 300 es\n", "#define A 1\n", "out vec4 c; void main(){c=vec4(1);}" };
    const char *fs2[3] = { "#version 300 es\n", "#define A 2\n", "out vec4 c; void main(){c=vec4(1);}" };
    const char *fs_split_a[2] = { "ab", "c" };
    const char *fs_split_b[2] = { "a", "bc" };
    const struct gfx_shader_attrib att1[2] = { { 0, "vertex_pos" }, { 1, "vertex_uv" } };
    const struct gfx_shader_attrib att2[2] = { { 0, "vertex_pos" }, { 2, "vertex_uv" } };

    char k1[33], k1_null[33], k_def[33], k_att[33], k_none[33], k_sa[33], k_sb[33];
    assert(gfx_shader_cache_compute_key(vs1, 3, fs1, 3, att1, 2, k1));
    assert(gfx_shader_cache_compute_key(vs1_null, 3, fs1, 3, att1, 2, k1_null));
    assert(strcmp(k1, k1_null) == 0);
    assert(gfx_shader_cache_compute_key(vs1, 3, fs2, 3, att1, 2, k_def));
    assert(strcmp(k1, k_def) != 0);
    assert(gfx_shader_cache_compute_key(vs1, 3, fs1, 3, att2, 2, k_att));
    assert(strcmp(k1, k_att) != 0);
    assert(gfx_shader_cache_compute_key(vs1, 3, fs1, 3, NULL, 0, k_none));
    assert(strcmp(k1, k_none) != 0);
    assert(gfx_shader_cache_compute_key(vs1, 3, fs_split_a, 2, NULL, 0, k_sa));
    assert(gfx_shader_cache_compute_key(vs1, 3, fs_split_b, 2, NULL, 0, k_sb));
    assert(strcmp(k_sa, k_sb) != 0);

    // Path traversal / invalid keys rejected
    assert(gfx_shader_cache_load_program("../etc/passwd") == 0);
    assert(gfx_shader_cache_load_program("ABCDEF0123456789ABCDEF0123456789") == 0);
    assert(!gfx_shader_cache_store_program("../bad", 1));

    // Cold miss -> prepare -> store -> warm hit
    assert(gfx_shader_cache_load_program(k1) == 0);
    GLuint p1 = make_mock_linked_program(0x9250, 0x5A, 128);
    assert(gfx_shader_cache_store_program(k1, p1));
    assert(count_bin_files(dir_main) == 1);

    int prev_load_calls = g_load_bin_calls;
    GLuint loaded = gfx_shader_cache_load_program(k1);
    assert(loaded != 0);
    assert(g_load_bin_calls == prev_load_calls + 1);
    assert(g_last_loaded_format == 0x9250);
    assert(g_last_loaded_len == 128);
    assert(memcmp(g_last_loaded_blob, g_prog_blob[p1], 128) == 0);

    gfx_shader_cache_get_stats(&st);
    assert(st.hits == 1 && st.misses == 1 && st.stores == 1 && st.load_failures == 0);

    // 4. Corrupt payload (CRC32 mismatch) -> auto-deleted and returns 0
    char bin_path[600];
    snprintf(bin_path, sizeof(bin_path), "%s/%s.bin", dir_main, k1);
    {
        FILE *f = fopen(bin_path, "r+b");
        assert(f != NULL);
        assert(fseek(f, SC_HEADER_SIZE + 10, SEEK_SET) == 0);
        int ch = fgetc(f);
        assert(ch != EOF);
        assert(fseek(f, SC_HEADER_SIZE + 10, SEEK_SET) == 0);
        fputc(ch ^ 0xff, f);
        fclose(f);
    }
    assert(gfx_shader_cache_load_program(k1) == 0);
    assert(access(bin_path, F_OK) != 0); // self-healed!
    assert(gfx_shader_cache_store_program(k1, p1)); // re-cache succeeds

    // 5. Truncated header -> auto-deleted
    {
        FILE *f = fopen(bin_path, "wb");
        assert(f != NULL);
        fwrite("AHSC", 1, 4, f);
        fclose(f);
    }
    assert(gfx_shader_cache_load_program(k1) == 0);
    assert(access(bin_path, F_OK) != 0);
    assert(gfx_shader_cache_store_program(k1, p1));

    // 6. Trailing bytes -> auto-deleted
    {
        FILE *f = fopen(bin_path, "ab");
        assert(f != NULL);
        fputc(0x42, f);
        fclose(f);
    }
    assert(gfx_shader_cache_load_program(k1) == 0);
    assert(access(bin_path, F_OK) != 0);
    assert(gfx_shader_cache_store_program(k1, p1));

    // 7. Driver rejects binary with GL_LINK_STATUS=FALSE -> deletes program & file
    g_reject_binary_unlink = true;
    int del_before = g_delete_prog_calls;
    assert(gfx_shader_cache_load_program(k1) == 0);
    assert(g_delete_prog_calls == del_before + 1);
    assert(access(bin_path, F_OK) != 0);
    g_reject_binary_unlink = false;

    // 8. Driver rejects binary with GL_INVALID_OPERATION -> deletes program & file
    assert(gfx_shader_cache_store_program(k1, p1));
    g_reject_binary_gl_err = true;
    del_before = g_delete_prog_calls;
    assert(gfx_shader_cache_load_program(k1) == 0);
    assert(g_delete_prog_calls == del_before + 1);
    assert(access(bin_path, F_OK) != 0);
    g_reject_binary_gl_err = false;

    // 9. Driver upgrade -> driver.sig mismatch purges stale entries automatically
    assert(gfx_shader_cache_store_program(k1, p1));
    assert(count_bin_files(dir_main) == 1);
    uint64_t old_fp = st.driver_fingerprint;
    g_renderer = "Adreno (TM) 750";
    gfx_shader_cache_init();
    assert(gfx_shader_cache_is_enabled());
    gfx_shader_cache_get_stats(&st);
    assert(st.driver_fingerprint != old_fp);
    assert(st.purged_files >= 1);
    assert(count_bin_files(dir_main) == 0);
    gfx_shader_cache_fini();

    // 10. Cache budget pruning (file count cap & byte cap)
    setenv("ALICEHUB_SHADER_CACHE_DIR", dir_budget, 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_FILES", "3", 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_BYTES", "1048576", 1);
    gfx_shader_cache_init();
    char keys[5][33];
    for (int i = 0; i < 5; i++) {
        char tag[32];
        snprintf(tag, sizeof(tag), "// shader %d\n", i);
        const char *fs_i[2] = { tag, "out vec4 c; void main(){c=vec4(1);}" };
        assert(gfx_shader_cache_compute_key(vs1, 3, fs_i, 2, NULL, 0, keys[i]));
        GLuint pi = make_mock_linked_program(0x9251, (uint8_t)(0x10 + i), 512);
        assert(gfx_shader_cache_store_program(keys[i], pi));
    }
    assert(count_bin_files(dir_budget) <= 3);
    // Newest entry must still be cached and loadable
    assert(gfx_shader_cache_load_program(keys[4]) != 0);
    gfx_shader_cache_fini();

    // Byte cap test
    setenv("ALICEHUB_SHADER_CACHE_MAX_FILES", "256", 1);
    setenv("ALICEHUB_SHADER_CACHE_MAX_BYTES", "1600", 1);
    gfx_shader_cache_init();
    for (int i = 0; i < 4; i++) {
        char tag[32];
        snprintf(tag, sizeof(tag), "// bytecap %d\n", i);
        const char *fs_i[2] = { tag, "out vec4 c; void main(){c=vec4(1);}" };
        char k[33];
        assert(gfx_shader_cache_compute_key(vs1, 3, fs_i, 2, NULL, 0, k));
        GLuint pi = make_mock_linked_program(0x9251, (uint8_t)(0x30 + i), 700);
        assert(gfx_shader_cache_store_program(k, pi));
    }
    assert(count_bin_files(dir_budget) <= 2); // each file is 728 bytes; 3*728=2184 > 1600
    gfx_shader_cache_fini();

    puts("PASS: shader_cache unit mock GLES3");
    return 0;
}
"""

        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            mock_inc = tdir / "mock_inc"
            (mock_inc / "GLES3").mkdir(parents=True)
            (mock_inc / "GLES3" / "gl3.h").write_text(mock_gl_h, encoding="utf-8")
            src = tdir / "test_sc.c"
            exe = tdir / "test_sc"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-function",
                f"-I{mock_inc}",
                f"-I{sdl2_inc}",
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                str(src),
                "-l:libSDL2-2.0.so.0",
                "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            res = subprocess.run([str(exe), str(tdir)], capture_output=True, text=True, check=True)
            self.assertIn("PASS: shader_cache unit mock GLES3", res.stdout)

    def test_xsystem4_real_gles3_pipeline_video_and_draw_shader_cache(self):
        """End-to-end real Mesa GLES 3.0 test across video.c + draw.c + shader_cache.c."""
        gles = find_gles_env()
        if not gles:
            self.skipTest("Mesa GLES3 / SDL2 / cglm headers not available")
        sdl2_inc, cglm_inc, gles_inc = gles

        harness = r"""
#include <assert.h>
#include <dirent.h>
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
#include "gfx/shader_cache.h"
#include "xsystem4.h"

struct config config = {
    .view_width = 128,
    .view_height = 128,
    .game_name = "shader-cache-gles3-test",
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

static int g_compile_calls = 0;
static int g_link_calls = 0;

void __real_glCompileShader(GLuint shader);
void __wrap_glCompileShader(GLuint shader) {
    g_compile_calls++;
    __real_glCompileShader(shader);
}

void __real_glLinkProgram(GLuint program);
void __wrap_glLinkProgram(GLuint program) {
    g_link_calls++;
    __real_glLinkProgram(program);
}

struct sample_results {
    SDL_Color fill_px;
    SDL_Color gray_px;
    SDL_Color blur_px;
    SDL_Color alpha_px;
};

static struct sample_results run_draw_suite(void) {
    struct sample_results r = {0};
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

    gfx_copy(&dst, 0, 0, &src, 0, 0, 8, 8);

    gfx_fill(&dst, 0, 0, 8, 8, 12, 34, 56);
    r.fill_px = gfx_get_pixel(&dst, 4, 4);
    assert(r.fill_px.r == 12 && r.fill_px.g == 34 && r.fill_px.b == 56);

    gfx_copy_grayscale(&dst, 0, 0, &src, 0, 0, 8, 8);
    r.gray_px = gfx_get_pixel(&dst, 4, 4);
    assert(r.gray_px.r == r.gray_px.g && r.gray_px.g == r.gray_px.b);

    gfx_copy_stretch_blend_straight_alpha(&dst, 0, 0, 8, 8, &src, 0, 0, 8, 8);
    r.alpha_px = gfx_get_pixel(&dst, 4, 4);

    gfx_copy_width_blur(&dst, 0, 0, &src, 0, 0, 8, 8, 2);
    r.blur_px = gfx_get_pixel(&dst, 4, 4);
    assert(abs((int)r.blur_px.r - 200) <= 1 && abs((int)r.blur_px.g - 100) <= 1 && abs((int)r.blur_px.b - 50) <= 1);

    // Also exercise video.c gfx_load_shader() directly on a parts/sprite shader
    struct shader sp_sh = {0};
    gfx_load_shader(&sp_sh, "shaders/render.v.glsl", "shaders/sprite.f.glsl");
    assert(sp_sh.program != 0);
    glDeleteProgram(sp_sh.program);

    gfx_delete_texture(&dst);
    gfx_delete_texture(&src);
    assert(glGetError() == GL_NO_ERROR);
    return r;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    const char *cache_dir = argv[1];
    setenv("ALICEHUB_SHADER_CACHE", "1", 1);
    setenv("ALICEHUB_SHADER_CACHE_DIR", cache_dir, 1);

    // Session 1: Cold cache
    gfx_init();
    struct sample_results r1 = run_draw_suite();
    struct gfx_shader_cache_stats st1 = {0};
    gfx_shader_cache_get_stats(&st1);

    GLint num_fmt = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &num_fmt);
    printf("MESA_FORMATS=%d ENABLED=%d STORES=%u HITS=%u MISSES=%u COMPILES=%d LINKS=%d\n",
        (int)num_fmt, (int)st1.enabled, st1.stores, st1.hits, st1.misses,
        g_compile_calls, g_link_calls);

    if (num_fmt > 0) {
        assert(st1.enabled);
        assert(st1.stores >= 6);
        assert(st1.load_failures == 0);
    } else {
        assert(!st1.enabled);
    }

    // Session 2: Simulate GL context loss & replacement (Android resume / cold restart)
    g_compile_calls = 0;
    g_link_calls = 0;
    gfx_release_context_backup();
    SDL_GLContext old_ctx = sdl.gl.context;
    assert(SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0) == 0);
    SDL_GLContext rep_ctx = SDL_GL_CreateContext(sdl.window);
    assert(rep_ctx && rep_ctx != old_ctx);
    gfx_restore_window();

    struct sample_results r2 = run_draw_suite();
    struct gfx_shader_cache_stats st2 = {0};
    gfx_shader_cache_get_stats(&st2);

    printf("SESSION2 HITS_DELTA=%u MISSES_DELTA=%u COMPILES=%d LINKS=%d\n",
        st2.hits - st1.hits, st2.misses - st1.misses, g_compile_calls, g_link_calls);

    // Pixel-exact parity between cold compile and warm binary cache
    assert(memcmp(&r1, &r2, sizeof(r1)) == 0);

    if (num_fmt > 0) {
        assert(st2.enabled);
        assert(g_compile_calls == 0);
        assert(g_link_calls == 0);
        assert(st2.hits - st1.hits >= 6);
        assert(st2.misses - st1.misses == 0);
    }

    SDL_GL_DeleteContext(old_ctx);
    puts("PASS: real GLES3 shader binary cache pipeline");
    return 0;
}
"""

        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            cache_dir = tdir / "gles_cache"
            src = tdir / "pipeline_gles3.c"
            exe = tdir / "pipeline_gles3"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O0", "-g",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                f"-I{sdl2_inc}", f"-I{cglm_inc}", f"-I{gles_inc}",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'subprojects/libsys4/include'}",
                str(src),
                str(ROOT / "src/video.c"),
                str(ROOT / "src/draw.c"),
                str(ROOT / "src/shader_cache.c"),
                "-Wl,--gc-sections",
                "-Wl,--wrap=glCompileShader",
                "-Wl,--wrap=glLinkProgram",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lm",
                "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            env = os.environ.copy()
            env["SDL_VIDEODRIVER"] = "offscreen"
            env.pop("LIBGL_ALWAYS_SOFTWARE", None)
            res = subprocess.run([str(exe), str(cache_dir)], capture_output=True, text=True, env=env)
            if res.returncode != 0:
                self.fail(f"Real GLES3 test failed:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")
            self.assertIn("PASS: real GLES3 shader binary cache pipeline", res.stdout)

    def test_xsystem4_real_gles3_3d_reign_shader_cache(self):
        """End-to-end real Mesa GLES 3.0 test of 3d/renderer.c load_shader() binary caching."""
        gles = find_gles_env()
        if not gles:
            self.skipTest("Mesa GLES3 / SDL2 / cglm headers not available")
        sdl2_inc, cglm_inc, gles_inc = gles

        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <GLES3/gl3.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/hashtable.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/shader_cache.h"
#include "xsystem4.h"

struct config config = {
    .view_width = 128,
    .view_height = 128,
    .game_name = "shader-cache-3d-test",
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
void gfx_draw_init(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct sprite;
struct RE_particle_effect;
struct RE_plugin;
struct RE_particle_renderer;
struct RE_instance;
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
Texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
void scene_set_sprite_dirty(struct sprite *sp) { (void)sp; }
int vm_time(void) { return 0; }
void RE_free_particle_effect(struct RE_particle_effect *pe) { (void)pe; }
struct RE_particle_effect *RE_load_particle_effect(struct RE_plugin *plugin, const char *path) { (void)plugin; (void)path; return NULL; }
void RE_particle_renderer_init(struct RE_particle_renderer *r) { (void)r; }
void RE_particle_renderer_fini(struct RE_particle_renderer *r) { (void)r; }
void RE_particle_renderer_render(struct RE_particle_renderer *r, struct RE_instance *inst, mat4 view, mat4 proj) { (void)r; (void)inst; (void)view; (void)proj; }

#include "3d/renderer.c"

enum RE_plugin_version re_plugin_version = RE_REIGN_PLUGIN;

static int g_compile_calls = 0;
static int g_link_calls = 0;

void __real_glCompileShader(GLuint shader);
void __wrap_glCompileShader(GLuint shader) {
    g_compile_calls++;
    __real_glCompileShader(shader);
}

void __real_glLinkProgram(GLuint program);
void __wrap_glLinkProgram(GLuint program) {
    g_link_calls++;
    __real_glLinkProgram(program);
}

static void verify_3d_program(const char *vs, const char *fs, enum RE_plugin_version ver, bool expect_bone_tex) {
    GLuint prog = load_shader(vs, fs, ver);
    assert(prog != 0);
    GLint linked = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    assert(linked == GL_TRUE);

    GLint pos_loc = glGetAttribLocation(prog, "vertex_pos");
    assert(pos_loc == VATTR_POS);
    GLint normal_loc = glGetAttribLocation(prog, "vertex_normal");
    if (normal_loc >= 0)
        assert(normal_loc == VATTR_NORMAL);
    GLint uv_loc = glGetAttribLocation(prog, "vertex_uv");
    if (uv_loc >= 0)
        assert(uv_loc == VATTR_UV);

    if (expect_bone_tex) {
        GLint bt = glGetUniformLocation(prog, "bone_texture");
        if (bt >= 0) {
            GLint val = -1;
            glGetUniformiv(prog, bt, &val);
            assert(val == BONE_TEXTURE_UNIT);
        }
    }
    glDeleteProgram(prog);
    assert(glGetError() == GL_NO_ERROR);
}

static void load_all_3d_variants(void) {
    verify_3d_program("shaders/reign_shadow.v.glsl", "shaders/reign_shadow.f.glsl", RE_REIGN_PLUGIN, true);
    verify_3d_program("shaders/reign.v.glsl", "shaders/reign.f.glsl", RE_REIGN_PLUGIN, true);
    verify_3d_program("shaders/reign_outline.v.glsl", "shaders/reign_outline.f.glsl", RE_REIGN_PLUGIN, true);
    verify_3d_program("shaders/reign.v.glsl", "shaders/reign.f.glsl", RE_SEAL_PLUGIN, true);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    setenv("ALICEHUB_SHADER_CACHE", "1", 1);
    setenv("ALICEHUB_SHADER_CACHE_DIR", argv[1], 1);

    // Session 1: Cold compile of all 3D shaders
    gfx_init();
    load_all_3d_variants();

    struct gfx_shader_cache_stats st1 = {0};
    gfx_shader_cache_get_stats(&st1);
    GLint num_fmt = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &num_fmt);
    if (num_fmt > 0) {
        assert(st1.enabled);
        assert(st1.stores >= 5); // default_shader + 4 distinct 3D variants
        assert(st1.load_failures == 0);
    }

    // Session 2: Fresh unshared GLES3 context -> all 3D variants must hit binary cache
    g_compile_calls = 0;
    g_link_calls = 0;
    gfx_release_context_backup();
    SDL_GLContext old_ctx = sdl.gl.context;
    assert(SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0) == 0);
    SDL_GLContext rep_ctx = SDL_GL_CreateContext(sdl.window);
    assert(rep_ctx && rep_ctx != old_ctx);
    gfx_restore_window();

    load_all_3d_variants();
    struct gfx_shader_cache_stats st2 = {0};
    gfx_shader_cache_get_stats(&st2);

    if (num_fmt > 0) {
        assert(g_compile_calls == 0);
        assert(g_link_calls == 0);
        assert(st2.hits - st1.hits >= 5);
        assert(st2.misses - st1.misses == 0);
    }

    SDL_GL_DeleteContext(old_ctx);
    puts("PASS: real GLES3 3d/renderer.c shader binary cache");
    return 0;
}
"""

        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            cache_dir = tdir / "gles_3d_cache"
            src = tdir / "reign_cache_gles3.c"
            exe = tdir / "reign_cache_gles3"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O0", "-g",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                f"-I{sdl2_inc}", f"-I{cglm_inc}", f"-I{gles_inc}",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{ROOT / 'src/3d'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                str(src),
                str(ROOT / "src/video.c"),
                str(ROOT / "src/shader_cache.c"),
                str(ROOT / "subprojects/libsys4/src/hashtable.c"),
                "-Wl,--gc-sections",
                "-Wl,--wrap=glCompileShader",
                "-Wl,--wrap=glLinkProgram",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lm",
                "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            env = os.environ.copy()
            env["SDL_VIDEODRIVER"] = "offscreen"
            env.pop("LIBGL_ALWAYS_SOFTWARE", None)
            res = subprocess.run([str(exe), str(cache_dir)], capture_output=True, text=True, env=env)
            if res.returncode != 0:
                self.fail(f"Real GLES3 3D test failed:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}")
            self.assertIn("PASS: real GLES3 3d/renderer.c shader binary cache", res.stdout)

    def test_build_files_and_all_shader_sites_wired(self):
        """Ensure build manifests, all 4 shader link sites, and Android config are wired."""
        meson = (ROOT / "src/meson.build").read_text(encoding="utf-8")
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("'shader_cache.c'", meson)
        self.assertIn("src/shader_cache.c", cmake)

        video = (ROOT / "src/video.c").read_text(encoding="utf-8")
        self.assertIn("gfx_shader_cache_init();", video)
        self.assertIn("gfx_shader_cache_fini();", video)
        self.assertIn("gfx_shader_cache_load_program(", video)
        self.assertIn("gfx_shader_cache_prepare_program(", video)
        self.assertIn("gfx_shader_cache_store_program(", video)

        draw = (ROOT / "src/draw.c").read_text(encoding="utf-8")
        self.assertGreaterEqual(draw.count("gfx_shader_cache_load_program("), 2)
        self.assertGreaterEqual(draw.count("gfx_shader_cache_store_program("), 2)

        rend3d = (ROOT / "src/3d/renderer.c").read_text(encoding="utf-8")
        self.assertIn("gfx_shader_cache_compute_key(", rend3d)
        self.assertIn("gfx_shader_cache_load_program(", rend3d)
        self.assertIn("gfx_shader_cache_prepare_program(", rend3d)
        self.assertIn("gfx_shader_cache_store_program(", rend3d)

        dev_cfg = (REPO_ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/DeveloperConfig.kt").read_text(encoding="utf-8")
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", dev_cfg)
        self.assertIn("ALICEHUB_SHADER_CACHE", dev_cfg)
        self.assertIn("glesShaderCacheEnabled", dev_cfg)

        # Cross-platform parity: Windows, Linux KDE Desktop, Steam Deck, Nintendo Switch
        win_dev = (REPO_ROOT / "windows/AliceHub.Core/DeveloperConfig.cs").read_text(encoding="utf-8")
        win_launch = (REPO_ROOT / "windows/AliceHub.Core/EngineLauncher.cs").read_text(encoding="utf-8")
        win_bench = (REPO_ROOT / "windows/AliceHub.Core/PerformanceBenchmark.cs").read_text(encoding="utf-8")
        self.assertIn("GlesShaderCacheEnabled", win_dev)
        self.assertIn("ClearShaderCache", win_dev)
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", win_launch)
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", win_bench)

        kde_plan = (REPO_ROOT / "linux-desktop/src/launchplan.cpp").read_text(encoding="utf-8")
        kde_set = (REPO_ROOT / "linux-desktop/src/appsettings.h").read_text(encoding="utf-8")
        kde_qml = (REPO_ROOT / "linux-desktop/qml/pages/DeveloperPage.qml").read_text(encoding="utf-8")
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", kde_plan)
        self.assertIn("shaderCacheEnabled", kde_set)
        self.assertIn("clearShaderCache", kde_qml)

        deck_plat = (REPO_ROOT / "cmake/switch/hub/platform_linux.c").read_text(encoding="utf-8")
        sw_launch = (REPO_ROOT / "cmake/switch/launcher.c").read_text(encoding="utf-8")
        sw_store = (REPO_ROOT / "cmake/switch/hub/support_storage.c").read_text(encoding="utf-8")
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", deck_plat)
        self.assertIn("ALICEHUB_SHADER_CACHE_DIR", sw_launch)
        self.assertIn("hub_support_clear_shader_cache", sw_store)


if __name__ == "__main__":
    unittest.main()
