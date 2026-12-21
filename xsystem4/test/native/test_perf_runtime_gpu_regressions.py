#!/usr/bin/env python3
"""Host C regression tests for xsystem4 Runtime, GPU & VRAM Optimizations (N1-N6).

Covers:
  - N1: gamedir_path / gamedir_path_icase directory cache (hit, nested icase,
        negative cache, explicit & mutation invalidation) + HLL double-probe cleanup
  - N2: 1bpp CPU alpha hit-mask, opaque texture fast-path, GPU-write invalidation
        fallback to glReadPixels, texture delete cleanup, sprite_is_point_in integration
  - N3: Mobile FLAT idle VRAM budget cap (Android/iOS 160 MiB, Switch 32 MiB,
        desktop SIZE_MAX), LRU budget eviction, parts_flat_evict_idle_all() preserving
        active FLATs, and SDL_APP_LOWMEMORY / mobile background hook wiring
  - N4: Zero per-frame glIs* in gfx_needs_gl_reset() steady state, one-shot probe
        on gfx_request_gl_reset_check(), and zero glIsEnabled in gfx_swap()
  - N5: text.c 25% oldest-entry LRU glyph cache eviction preserving hot glyphs &
        hash-table integrity + video.c gfx_run_job() pre-baked VAO fast-path
  - N6: dungeon_context persistent FBO lifecycle, depth invalidation, resize, GL
        reset cleanup + dungeon/renderer.c GL state hoisting & conservative frustum culling
"""

from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
LIBSYS4_INC = ROOT / "subprojects/libsys4/include"
LIBSYS4_SRC = ROOT / "subprojects/libsys4/src"

LIBSYS4_CORE = [
    LIBSYS4_SRC / "buffer.c",
    LIBSYS4_SRC / "file.c",
    LIBSYS4_SRC / "hashtable.c",
    LIBSYS4_SRC / "string.c",
    LIBSYS4_SRC / "system.c",
    LIBSYS4_SRC / "utfsjis.c",
]


def pkg_flags(*pkgs: str, mode: str = "--cflags") -> list[str]:
    return subprocess.check_output(["pkg-config", mode, *pkgs], text=True).split()


def compile_and_run(
    c_src: str,
    *,
    extra_sources: list[Path] | None = None,
    extra_flags: list[str] | None = None,
    extra_includes: list[Path] | None = None,
    pkgs: tuple[str, ...] = ("sdl2", "cglm"),
    args: list[str] | None = None,
    use_gles: bool = True,
) -> str:
    cc = shutil.which("cc") or shutil.which("gcc")
    assert cc, "C compiler required"
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        src_path = tmp / "harness.c"
        bin_path = tmp / "harness"
        src_path.write_text(c_src, encoding="utf-8")
        cmd = [
            cc,
            "-std=gnu11",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-unused-function",
            "-Wno-sign-compare",
            "-Wno-type-limits",
            "-D_DEFAULT_SOURCE",
            *(["-DUSE_GLES"] if use_gles else []),
            *[f"-I{inc}" for inc in (extra_includes or [])],
            f"-I{ROOT / 'include'}",
            f"-I{ROOT / 'src'}",
            f"-I{ROOT / 'src/hll'}",
            f"-I{ROOT / 'src/parts'}",
            f"-I{LIBSYS4_INC}",
            *(pkg_flags(*pkgs, mode="--cflags") if pkgs else []),
            str(src_path),
            *[str(p) for p in (extra_sources or [])],
            *(extra_flags or []),
            "-o",
            str(bin_path),
        ]
        res_c = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if res_c.returncode != 0:
            raise AssertionError(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}")
        res_r = subprocess.run(
            [str(bin_path), *(args or [])],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        if res_r.returncode != 0:
            raise AssertionError(
                f"Run failed ({res_r.returncode}):\nstdout:\n{res_r.stdout}\nstderr:\n{res_r.stderr}"
            )
        return res_r.stdout


MOCK_VIDEO_GL_H = r"""
#ifndef MOCK_VIDEO_GL_H
#define MOCK_VIDEO_GL_H
#define GFX_UNIFORM_VALID(loc) ((loc) >= 0)
#include <stddef.h>
#include <stdint.h>

typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef signed char GLbyte;
typedef short GLshort;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLubyte;
typedef unsigned short GLushort;
typedef unsigned int GLuint;
typedef float GLfloat;
typedef char GLchar;

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_NONE 0
#define GL_NO_ERROR 0
#define GL_INVALID_OPERATION 0x0502

#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_LINES 0x0001
#define GL_LINE_LOOP 0x0002
#define GL_LINE_STRIP 0x0003
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_FAN 0x0006
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_RED 0x1903
#define GL_R8 0x8229
#define GL_ALPHA 0x1906
#define GL_ONE 1
#define GL_ZERO 0
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_COLOR 0x0306
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_DEPTH_TEST 0x0B71
#define GL_CULL_FACE 0x0B44

#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_TEXTURE_SWIZZLE_A 0x8E45
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_CLAMP_TO_EDGE 0x812F

#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8

#define GL_VERTEX_SHADER 0x8B31
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84

#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_FRAMEBUFFER_UNSUPPORTED 0x8CDD

#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_VIEWPORT 0x0BA2
#define GL_COLOR_CLEAR_VALUE 0x0C22
#define GL_COLOR_WRITEMASK 0x0C23
#define GL_SCISSOR_BOX 0x0C10
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02

#define GL_APIENTRY
#define GL_DEBUG_TYPE_ERROR_KHR 0x824C
#define GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR_KHR 0x824E
#define GL_DEBUG_OUTPUT_KHR 0x92E0
#define GL_DEBUG_OUTPUT_SYNCHRONOUS_KHR 0x8242
typedef void (GL_APIENTRY *GLDEBUGPROCKHR)(GLenum, GLenum, GLuint, GLenum, GLsizei, const GLchar *, const void *);
typedef void (GL_APIENTRY *PFNGLDEBUGMESSAGECALLBACKKHRPROC)(GLDEBUGPROCKHR, const void *);

#ifdef __cplusplus
extern "C" {
#endif

GLenum glGetError(void);
const GLubyte *glGetString(GLenum name);
void glGetIntegerv(GLenum pname, GLint *params);
void glGetFloatv(GLenum pname, GLfloat *params);
void glGetBooleanv(GLenum pname, GLboolean *params);
GLboolean glIsEnabled(GLenum cap);
void glEnable(GLenum cap);
void glDisable(GLenum cap);
void glBlendFunc(GLenum sfactor, GLenum dfactor);
void glBlendFuncSeparate(GLenum srgb, GLenum drgb, GLenum sa, GLenum da);
void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a);
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a);
void glClear(GLbitfield mask);
void glFlush(void);
void glViewport(GLint x, GLint y, GLsizei w, GLsizei h);
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h);
void glPixelStorei(GLenum pname, GLint param);
void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data);

void glGenTextures(GLsizei n, GLuint *textures);
void glDeleteTextures(GLsizei n, const GLuint *textures);
GLboolean glIsTexture(GLuint tex);
void glBindTexture(GLenum target, GLuint tex);
void glActiveTexture(GLenum tex);
void glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *data);
void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data);
void glCopyTexImage2D(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei w, GLsizei h, GLint border);
void glTexParameteri(GLenum target, GLenum pname, GLint param);
void glGetTexParameteriv(GLenum target, GLenum pname, GLint *params);
void glGenerateMipmap(GLenum target);

void glGenFramebuffers(GLsizei n, GLuint *fbs);
void glDeleteFramebuffers(GLsizei n, const GLuint *fbs);
GLboolean glIsFramebuffer(GLuint fb);
void glBindFramebuffer(GLenum target, GLuint fb);
void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level);
GLenum glCheckFramebufferStatus(GLenum target);

void glGenVertexArrays(GLsizei n, GLuint *arrays);
void glDeleteVertexArrays(GLsizei n, const GLuint *arrays);
GLboolean glIsVertexArray(GLuint array);
void glBindVertexArray(GLuint array);
void glGenBuffers(GLsizei n, GLuint *buffers);
void glBindBuffer(GLenum target, GLuint buffer);
void glBufferData(GLenum target, ptrdiff_t size, const void *data, GLenum usage);
void glBufferSubData(GLenum target, ptrdiff_t offset, ptrdiff_t size, const void *data);
void glEnableVertexAttribArray(GLuint index);
void glDisableVertexAttribArray(GLuint index);
void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized, GLsizei stride, const void *pointer);
void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices);

GLuint glCreateShader(GLenum type);
void glDeleteShader(GLuint shader);
void glShaderSource(GLuint shader, GLsizei count, const GLchar *const *string, const GLint *length);
void glCompileShader(GLuint shader);
void glGetShaderiv(GLuint shader, GLenum pname, GLint *params);
void glGetShaderInfoLog(GLuint shader, GLsizei maxLength, GLsizei *length, GLchar *infoLog);
GLuint glCreateProgram(void);
void glDeleteProgram(GLuint program);
GLboolean glIsProgram(GLuint program);
void glAttachShader(GLuint program, GLuint shader);
void glDetachShader(GLuint program, GLuint shader);
void glBindAttribLocation(GLuint program, GLuint index, const GLchar *name);
void glLinkProgram(GLuint program);
void glProgramParameteri(GLuint program, GLenum pname, GLint value);
void glGetProgramBinary(GLuint program, GLsizei bufSize, GLsizei *length, GLenum *binaryFormat, void *binary);
void glProgramBinary(GLuint program, GLenum binaryFormat, const void *binary, GLsizei length);
void glGetProgramiv(GLuint program, GLenum pname, GLint *params);
void glGetProgramInfoLog(GLuint program, GLsizei maxLength, GLsizei *length, GLchar *infoLog);
void glUseProgram(GLuint program);
GLint glGetUniformLocation(GLuint program, const GLchar *name);
GLint glGetAttribLocation(GLuint program, const GLchar *name);
void glUniformMatrix4fv(GLint loc, GLsizei count, GLboolean transpose, const GLfloat *value);
void glUniform1i(GLint loc, GLint v0);
void glUniform1f(GLint loc, GLfloat v0);
void glUniform3f(GLint loc, GLfloat v0, GLfloat v1, GLfloat v2);
void glUniform4fv(GLint loc, GLsizei count, const GLfloat *value);

#ifdef __cplusplus
}
#endif
#endif
"""

MOCK_VIDEO_GL_IMPL = r"""
struct mock_tex {
    bool alive;
    int w, h;
    uint8_t *pixels;
};

static struct mock_tex g_tex[512];
static GLuint g_next_tex = 1;
static bool g_fbo_alive[64];
static GLuint g_fbo_att[64];
static GLuint g_next_fbo = 1;
static bool g_vao_alive[64];
static GLuint g_next_vao = 1;
static bool g_prog_alive[64];
static GLuint g_next_prog = 1;
static GLuint g_bound_tex = 0;
static GLuint g_draw_fbo = 0;
static GLuint g_read_fbo = 0;
static GLuint g_bound_vao = 0;
static GLuint g_bound_prog = 0;

static GLboolean g_blend = GL_TRUE;
static GLboolean g_scissor = GL_FALSE;
static GLboolean g_depth = GL_FALSE;
static GLboolean g_cull = GL_FALSE;
static GLboolean g_color_mask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
static GLfloat g_clear_color[4] = { 0.f, 0.f, 0.f, 0.f };
static GLint g_viewport[4] = { 0, 0, 800, 600 };

static int g_read_pixels_calls = 0;
static int g_is_texture_calls = 0;
static int g_is_vao_calls = 0;
static int g_is_program_calls = 0;
static int g_is_fbo_calls = 0;
static int g_is_enabled_calls = 0;
static int g_vao_bind_calls = 0;
static int g_vao_unbind_calls = 0;
static int g_prog_unbind_calls = 0;
static int g_attrib_ptr_calls = 0;
static int g_enable_attrib_calls = 0;
static int g_draw_elements_calls = 0;
static int g_create_program_calls = 0;
static int g_delete_program_calls = 0;
static int g_gen_textures_calls = 0;
static int g_delete_textures_calls = 0;
static int g_tex_image_2d_calls = 0;
static int g_tex_sub_image_2d_calls = 0;
static GLuint g_vao_at_draw = 0;
static uint8_t g_read_pixel_override_rgba[4] = { 0, 0, 0, 0 };
static bool g_use_read_pixel_override = false;
static GLboolean g_force_dead_tex = GL_FALSE;
static GLboolean g_force_dead_prog = GL_FALSE;

static void mock_gl_reset_counters(void) {
    g_read_pixels_calls = 0;
    g_is_texture_calls = 0;
    g_is_vao_calls = 0;
    g_is_program_calls = 0;
    g_is_fbo_calls = 0;
    g_is_enabled_calls = 0;
    g_vao_bind_calls = 0;
    g_vao_unbind_calls = 0;
    g_prog_unbind_calls = 0;
    g_attrib_ptr_calls = 0;
    g_enable_attrib_calls = 0;
    g_draw_elements_calls = 0;
    g_create_program_calls = 0;
    g_delete_program_calls = 0;
    g_gen_textures_calls = 0;
    g_delete_textures_calls = 0;
    g_tex_image_2d_calls = 0;
    g_tex_sub_image_2d_calls = 0;
    g_vao_at_draw = 0;
}

static void mock_gl_reset_all(void) {
    for (int i = 0; i < 512; i++) {
        free(g_tex[i].pixels);
        memset(&g_tex[i], 0, sizeof(g_tex[i]));
    }
    memset(g_fbo_alive, 0, sizeof(g_fbo_alive));
    memset(g_fbo_att, 0, sizeof(g_fbo_att));
    memset(g_vao_alive, 0, sizeof(g_vao_alive));
    memset(g_prog_alive, 0, sizeof(g_prog_alive));
    g_next_tex = 1;
    g_next_fbo = 1;
    g_next_vao = 1;
    g_next_prog = 1;
    g_bound_tex = 0;
    g_draw_fbo = 0;
    g_read_fbo = 0;
    g_bound_vao = 0;
    g_bound_prog = 0;
    g_blend = GL_TRUE;
    g_scissor = GL_FALSE;
    g_depth = GL_FALSE;
    g_cull = GL_FALSE;
    for (int i = 0; i < 4; i++) g_color_mask[i] = GL_TRUE;
    for (int i = 0; i < 4; i++) g_clear_color[i] = 0.f;
    g_use_read_pixel_override = false;
    g_force_dead_tex = GL_FALSE;
    g_force_dead_prog = GL_FALSE;
    mock_gl_reset_counters();
}

GLenum glGetError(void) { return GL_NO_ERROR; }
const GLubyte *glGetString(GLenum name) { (void)name; return (const GLubyte *)"MockGLES"; }
void glGetIntegerv(GLenum pname, GLint *params) {
    switch (pname) {
    case GL_DRAW_FRAMEBUFFER_BINDING: *params = (GLint)g_draw_fbo; break;
    case GL_READ_FRAMEBUFFER_BINDING: *params = (GLint)g_read_fbo; break;
    case GL_ACTIVE_TEXTURE: *params = GL_TEXTURE0; break;
    case GL_TEXTURE_BINDING_2D: *params = (GLint)g_bound_tex; break;
    case GL_PACK_ALIGNMENT: *params = 4; break;
    case GL_VIEWPORT: memcpy(params, g_viewport, sizeof(g_viewport)); break;
    case GL_MAX_TEXTURE_SIZE: *params = 4096; break;
    default: *params = 0; break;
    }
}
void glGetFloatv(GLenum pname, GLfloat *params) {
    if (pname == GL_COLOR_CLEAR_VALUE) memcpy(params, g_clear_color, sizeof(g_clear_color));
}
void glGetBooleanv(GLenum pname, GLboolean *params) {
    if (pname == GL_COLOR_WRITEMASK) memcpy(params, g_color_mask, sizeof(g_color_mask));
}
GLboolean glIsEnabled(GLenum cap) {
    g_is_enabled_calls++;
    if (cap == GL_BLEND) return g_blend;
    if (cap == GL_SCISSOR_TEST) return g_scissor;
    if (cap == GL_DEPTH_TEST) return g_depth;
    if (cap == GL_CULL_FACE) return g_cull;
    return GL_FALSE;
}
void glEnable(GLenum cap) {
    if (cap == GL_BLEND) g_blend = GL_TRUE;
    if (cap == GL_SCISSOR_TEST) g_scissor = GL_TRUE;
    if (cap == GL_DEPTH_TEST) g_depth = GL_TRUE;
    if (cap == GL_CULL_FACE) g_cull = GL_TRUE;
}
void glDisable(GLenum cap) {
    if (cap == GL_BLEND) g_blend = GL_FALSE;
    if (cap == GL_SCISSOR_TEST) g_scissor = GL_FALSE;
    if (cap == GL_DEPTH_TEST) g_depth = GL_FALSE;
    if (cap == GL_CULL_FACE) g_cull = GL_FALSE;
}
void glBlendFunc(GLenum s, GLenum d) { (void)s; (void)d; }
void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { (void)a; (void)b; (void)c; (void)d; }
void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    g_color_mask[0] = r; g_color_mask[1] = g; g_color_mask[2] = b; g_color_mask[3] = a;
}
void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    g_clear_color[0] = r; g_clear_color[1] = g; g_clear_color[2] = b; g_clear_color[3] = a;
}
void glClear(GLbitfield mask) { (void)mask; }
void glFlush(void) {}
void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    g_viewport[0] = x; g_viewport[1] = y; g_viewport[2] = w; g_viewport[3] = h;
}
void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x;(void)y;(void)w;(void)h; }
void glPixelStorei(GLenum pname, GLint param) { (void)pname; (void)param; }
void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data) {
    (void)format; (void)type;
    g_read_pixels_calls++;
    uint8_t *out = (uint8_t *)data;
    if (g_use_read_pixel_override) {
        for (int i = 0; i < w * h; i++)
            memcpy(out + i * 4, g_read_pixel_override_rgba, 4);
        return;
    }
    GLuint t = (g_read_fbo < 64) ? g_fbo_att[g_read_fbo] : 0;
    for (int py = 0; py < h; py++) {
        for (int px = 0; px < w; px++) {
            uint8_t *dst = out + ((size_t)py * (size_t)w + (size_t)px) * 4;
            if (t > 0 && t < 512 && g_tex[t].alive && g_tex[t].pixels &&
                x + px >= 0 && y + py >= 0 && x + px < g_tex[t].w && y + py < g_tex[t].h) {
                memcpy(dst, g_tex[t].pixels + ((size_t)(y + py) * (size_t)g_tex[t].w + (size_t)(x + px)) * 4, 4);
            } else {
                memset(dst, 0, 4);
            }
        }
    }
}
void glGenTextures(GLsizei n, GLuint *textures) {
    g_gen_textures_calls += n;
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = g_next_tex++;
        assert(id < 512);
        free(g_tex[id].pixels);
        memset(&g_tex[id], 0, sizeof(g_tex[id]));
        g_tex[id].alive = true;
        textures[i] = id;
    }
}
void glDeleteTextures(GLsizei n, const GLuint *textures) {
    for (GLsizei i = 0; i < n; i++) {
        if (textures[i] > 0 && textures[i] < 512) {
            g_delete_textures_calls++;
            g_tex[textures[i]].alive = false;
            free(g_tex[textures[i]].pixels);
            g_tex[textures[i]].pixels = NULL;
        }
    }
}
GLboolean glIsTexture(GLuint tex) {
    g_is_texture_calls++;
    if (g_force_dead_tex) return GL_FALSE;
    return (tex > 0 && tex < 512 && g_tex[tex].alive) ? GL_TRUE : GL_FALSE;
}
void glBindTexture(GLenum target, GLuint tex) { (void)target; g_bound_tex = tex; }
void glActiveTexture(GLenum tex) { (void)tex; }
void glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *data) {
    (void)target; (void)level; (void)internalformat; (void)border; (void)format; (void)type;
    g_tex_image_2d_calls++;
    if (g_bound_tex > 0 && g_bound_tex < 512) {
        free(g_tex[g_bound_tex].pixels);
        g_tex[g_bound_tex].w = w;
        g_tex[g_bound_tex].h = h;
        if (w > 0 && h > 0 && data && format == GL_RGBA) {
            g_tex[g_bound_tex].pixels = malloc((size_t)w * (size_t)h * 4);
            memcpy(g_tex[g_bound_tex].pixels, data, (size_t)w * (size_t)h * 4);
        } else {
            g_tex[g_bound_tex].pixels = NULL;
        }
    }
}
void glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
    (void)target; (void)level; (void)xoffset; (void)yoffset; (void)w; (void)h; (void)format; (void)type; (void)data;
    g_tex_sub_image_2d_calls++;
}
void glCopyTexImage2D(GLenum target, GLint level, GLenum internalformat, GLint x, GLint y, GLsizei w, GLsizei h, GLint border) {
    (void)target; (void)level; (void)internalformat; (void)x; (void)y; (void)w; (void)h; (void)border;
}
void glTexParameteri(GLenum target, GLenum pname, GLint param) { (void)target; (void)pname; (void)param; }
void glGetTexParameteriv(GLenum target, GLenum pname, GLint *params) { (void)target; (void)pname; *params = GL_LINEAR; }
void glGenerateMipmap(GLenum target) { (void)target; }

void glGenFramebuffers(GLsizei n, GLuint *fbs) {
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = g_next_fbo++;
        assert(id < 64);
        g_fbo_alive[id] = true;
        g_fbo_att[id] = 0;
        fbs[i] = id;
    }
}
void glDeleteFramebuffers(GLsizei n, const GLuint *fbs) {
    for (GLsizei i = 0; i < n; i++)
        if (fbs[i] > 0 && fbs[i] < 64) g_fbo_alive[fbs[i]] = false;
}
GLboolean glIsFramebuffer(GLuint fb) {
    g_is_fbo_calls++;
    return (fb > 0 && fb < 64 && g_fbo_alive[fb]) ? GL_TRUE : GL_FALSE;
}
void glBindFramebuffer(GLenum target, GLuint fb) {
    if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) g_draw_fbo = fb;
    if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER) g_read_fbo = fb;
}
void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level) {
    (void)attachment; (void)textarget; (void)level;
    GLuint fb = (target == GL_READ_FRAMEBUFFER) ? g_read_fbo : g_draw_fbo;
    if (fb > 0 && fb < 64) g_fbo_att[fb] = texture;
}
GLenum glCheckFramebufferStatus(GLenum target) { (void)target; return GL_FRAMEBUFFER_COMPLETE; }

void glGenVertexArrays(GLsizei n, GLuint *a) {
    for (GLsizei i = 0; i < n; i++) {
        GLuint id = g_next_vao++;
        assert(id < 64);
        g_vao_alive[id] = true;
        a[i] = id;
    }
}
void glDeleteVertexArrays(GLsizei n, const GLuint *a) {
    for (GLsizei i = 0; i < n; i++)
        if (a[i] > 0 && a[i] < 64) g_vao_alive[a[i]] = false;
}
GLboolean glIsVertexArray(GLuint a) {
    g_is_vao_calls++;
    return (a > 0 && a < 64 && g_vao_alive[a]) ? GL_TRUE : GL_FALSE;
}
void glBindVertexArray(GLuint a) {
    g_bound_vao = a;
    if (a == 0) g_vao_unbind_calls++;
    else g_vao_bind_calls++;
}
void glGenBuffers(GLsizei n, GLuint *b) { for (GLsizei i = 0; i < n; i++) b[i] = (GLuint)(100 + i); }
void glBindBuffer(GLenum t, GLuint b) { (void)t; (void)b; }
void glBufferData(GLenum t, ptrdiff_t s, const void *d, GLenum u) { (void)t; (void)s; (void)d; (void)u; }
void glBufferSubData(GLenum t, ptrdiff_t o, ptrdiff_t s, const void *d) { (void)t; (void)o; (void)s; (void)d; }
void glEnableVertexAttribArray(GLuint i) { (void)i; g_enable_attrib_calls++; }
void glDisableVertexAttribArray(GLuint i) { (void)i; }
void glVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *p) {
    (void)i; (void)s; (void)t; (void)n; (void)st; (void)p;
    g_attrib_ptr_calls++;
}
void glDrawElements(GLenum m, GLsizei c, GLenum t, const void *idx) {
    (void)m; (void)c; (void)t; (void)idx;
    g_draw_elements_calls++;
    g_vao_at_draw = g_bound_vao;
}

GLuint glCreateShader(GLenum t) { (void)t; return 1; }
void glDeleteShader(GLuint s) { (void)s; }
void glShaderSource(GLuint s, GLsizei c, const GLchar *const *str, const GLint *l) { (void)s; (void)c; (void)str; (void)l; }
void glCompileShader(GLuint s) { (void)s; }
void glGetShaderiv(GLuint s, GLenum p, GLint *out) { (void)s; *out = (p == GL_COMPILE_STATUS) ? GL_TRUE : 0; }
void glGetShaderInfoLog(GLuint s, GLsizei m, GLsizei *l, GLchar *b) { (void)s; (void)m; if (l) *l = 0; if (b && m > 0) b[0] = 0; }
GLuint glCreateProgram(void) {
    g_create_program_calls++;
    GLuint id = g_next_prog++;
    assert(id < 64);
    g_prog_alive[id] = true;
    return id;
}
void glDeleteProgram(GLuint p) {
    if (p > 0 && p < 64) {
        g_delete_program_calls++;
        g_prog_alive[p] = false;
    }
}
GLboolean glIsProgram(GLuint p) {
    g_is_program_calls++;
    if (g_force_dead_prog) return GL_FALSE;
    return (p > 0 && p < 64 && g_prog_alive[p]) ? GL_TRUE : GL_FALSE;
}
void glAttachShader(GLuint p, GLuint s) { (void)p; (void)s; }
void glDetachShader(GLuint p, GLuint s) { (void)p; (void)s; }
void glBindAttribLocation(GLuint p, GLuint i, const GLchar *n) { (void)p; (void)i; (void)n; }
void glLinkProgram(GLuint p) { (void)p; }
void glProgramParameteri(GLuint p, GLenum pname, GLint v) { (void)p; (void)pname; (void)v; }
void glGetProgramBinary(GLuint p, GLsizei b, GLsizei *l, GLenum *f, void *d) { (void)p; (void)b; (void)f; (void)d; if (l) *l = 0; }
void glProgramBinary(GLuint p, GLenum f, const void *d, GLsizei l) { (void)p; (void)f; (void)d; (void)l; }
void glGetProgramiv(GLuint p, GLenum pn, GLint *out) { (void)p; *out = (pn == GL_LINK_STATUS) ? GL_TRUE : 0; }
void glGetProgramInfoLog(GLuint p, GLsizei m, GLsizei *l, GLchar *b) { (void)p; (void)m; if (l) *l = 0; if (b && m > 0) b[0] = 0; }
void glUseProgram(GLuint p) {
    g_bound_prog = p;
    if (p == 0) g_prog_unbind_calls++;
}
GLint glGetUniformLocation(GLuint p, const GLchar *n) { (void)p; (void)n; return 1; }
GLint glGetAttribLocation(GLuint p, const GLchar *n) {
    (void)p;
    if (n && strcmp(n, "vertex_pos") == 0) return 0;
    if (n && strcmp(n, "vertex_uv") == 0) return 1;
    return 0;
}
void glUniformMatrix4fv(GLint loc, GLsizei count, GLboolean t, const GLfloat *v) { (void)loc; (void)count; (void)t; (void)v; }
void glUniform1i(GLint loc, GLint v) { (void)loc; (void)v; }
void glUniform1f(GLint loc, GLfloat v) { (void)loc; (void)v; }
void glUniform3f(GLint loc, GLfloat a, GLfloat b, GLfloat c) { (void)loc; (void)a; (void)b; (void)c; }
void glUniform4fv(GLint loc, GLsizei c, const GLfloat *v) { (void)loc; (void)c; (void)v; }
"""


class PerfRuntimeGpuRegressionTests(unittest.TestCase):
    def test_n1_gamedir_cache_hit_icase_negative_invalidation_and_hll_dedup(self):
        harness = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "system4.h"
#include "system4/file.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "xsystem4.h"

struct config config = {0};

extern DIR *__real_opendir(const char *name);
static const char *g_watch_root = NULL;
static int g_opendir_count = 0;

DIR *__wrap_opendir(const char *name) {
    if (g_watch_root && name && strncmp(name, g_watch_root, strlen(g_watch_root)) == 0)
        g_opendir_count++;
    return __real_opendir(name);
}

#include "util.c"

static void touch_file(const char *path) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    fputs("data", fp);
    fclose(fp);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    char *gd = argv[1];
    g_watch_root = gd;
    config.game_dir = gd;

    char *audio_dir = path_join(gd, "audio");
    char *bgm_dir = path_join(audio_dir, "bgm");
    char *theme = path_join(bgm_dir, "theme.ogg");
    assert(mkdir(audio_dir, 0755) == 0);
    assert(mkdir(bgm_dir, 0755) == 0);
    touch_file(theme);

    // 1. Cold nested case-insensitive lookup scans directories once and resolves exact disk path.
    g_opendir_count = 0;
    char *p1 = gamedir_path("Audio/BGM/Theme.OGG");
    assert(p1 && strcmp(p1, theme) == 0);
    assert(g_opendir_count >= 1 && g_opendir_count <= 3);
    free(p1);

    // 2. Warm cache hits: varied casing via both gamedir_path and gamedir_path_icase do 0 opendir calls.
    g_opendir_count = 0;
    char *p2 = gamedir_path("AUDIO/bgm/theme.ogg");
    assert(p2 && strcmp(p2, theme) == 0);
    free(p2);
    char *p3 = gamedir_path_icase("audio/BGM/THEME.OGG");
    assert(p3 && strcmp(p3, theme) == 0);
    free(p3);
    assert(g_opendir_count == 0);

    // 3. Trailing slash on config.game_dir normalizes to same cache slot -> 0 opendir calls.
    char gd_slash[1024];
    snprintf(gd_slash, sizeof(gd_slash), "%s/", gd);
    config.game_dir = gd_slash;
    g_opendir_count = 0;
    char *p4 = gamedir_path_icase("Audio/BGM/Theme.ogg");
    assert(p4 && strcmp(p4, theme) == 0);
    free(p4);
    assert(g_opendir_count == 0);
    config.game_dir = gd;

    // 4. Negative caching: repeated missing probes in cached subdirs & root do 0 opendir calls.
    g_opendir_count = 0;
    for (int i = 0; i < 8; i++) {
        char *m1 = gamedir_path_icase("Audio/BGM/missing_track.ogg");
        assert(m1 == NULL);
        char *m2 = gamedir_path("Audio/BGM/missing_track2.ogg");
        assert(m2 != NULL && !file_exists(m2));
        free(m2);
        char *m3 = gamedir_path_icase("NoSuchSubdir/foo.wav");
        assert(m3 == NULL);
    }
    assert(g_opendir_count == 0);

    // 5. External file creation + explicit gamedir_cache_invalidate() refreshes cache cleanly.
    char *extra = path_join(bgm_dir, "Boss.OGG");
    touch_file(extra);
    gamedir_cache_invalidate();
    g_opendir_count = 0;
    char *p5 = gamedir_path_icase("audio/bgm/boss.ogg");
    assert(p5 && strcmp(p5, extra) == 0);
    assert(g_opendir_count >= 1);
    free(p5);
    g_opendir_count = 0;
    char *p6 = gamedir_path_icase("AUDIO/BGM/BOSS.OGG");
    assert(p6 && strcmp(p6, extra) == 0);
    assert(g_opendir_count == 0);
    free(p6);

    // 6. Write via file_open_utf8() automatically bumps file_mutation_gen() and invalidates cache.
    char *written = path_join(bgm_dir, "Dynamic.ogg");
    assert(gamedir_path_icase("audio/bgm/dynamic.ogg") == NULL);
    FILE *wf = file_open_utf8(written, "wb");
    assert(wf != NULL);
    fputs("ok", wf);
    fclose(wf);
    char *p7 = gamedir_path_icase("AUDIO/BGM/dynamic.OGG");
    assert(p7 && strcmp(p7, written) == 0);
    free(p7);

    // 7. Deletion via remove_utf8() also invalidates positive cache entry immediately.
    assert(remove_utf8(written) == 0);
    assert(gamedir_path_icase("audio/bgm/dynamic.ogg") == NULL);

    // 8. Dangling symlink must NOT return a positive hit (allows 3D archive fallback, e.g. Game3D.afa -> Data/3D.afa).
    char *data_dir = path_join(gd, "Data");
    assert(mkdir(data_dir, 0755) == 0);
    char *fallback_afa = path_join(data_dir, "3D.afa");
    touch_file(fallback_afa);
    char *dangling_afa = path_join(gd, "Game3D.afa");
    assert(symlink("missing_mod.afa", dangling_afa) == 0);
    gamedir_cache_invalidate();
    // Both cold and cached probes must reject the dangling symlink and allow fallback lookup.
    assert(gamedir_path_icase("Game3D.afa") == NULL);
    assert(gamedir_path_icase("game3d.afa") == NULL);
    char *fb = gamedir_path_icase("Data/3D.afa");
    assert(fb && strcmp(fb, fallback_afa) == 0);
    free(fb);
    // Valid symlink to an existing target still resolves cleanly.
    char *valid_link = path_join(gd, "Valid3D.afa");
    assert(symlink(fallback_afa, valid_link) == 0);
    gamedir_cache_invalidate();
    char *vl = gamedir_path_icase("valid3d.afa");
    assert(vl && strcmp(vl, valid_link) == 0);
    free(vl);

    unlink(valid_link);
    unlink(dangling_afa);
    free(valid_link);
    free(dangling_afa);
    free(fallback_afa);
    free(data_dir);
    free(written);
    free(extra);
    free(theme);
    free(bgm_dir);
    free(audio_dir);
    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            gd = Path(td) / "game"
            gd.mkdir()
            out = compile_and_run(
                harness,
                extra_sources=[*LIBSYS4_CORE],
                extra_flags=["-Wl,--wrap=opendir", "-lz", "-lm"],
                pkgs=(),
                args=[str(gd)],
                use_gles=False,
            )
            self.assertEqual(out.strip().splitlines()[-1], "OK")

        # Verify redundant gamedir_path_icase + gamedir_path double-probes are gone in deduplicated HLLs.
        hll_files = [
            "src/hll/KiwiSoundEngine.c",
            "src/hll/SoundFilePlayer.c",
            "src/hll/MainEXFile.c",
            "src/hll/MainEXFile_v12.c",
            "src/hll/SACT2.c",
            "src/hll/StoatSpriteEngine.c",
            "src/hll/File.c",
            "src/hll/File2.c",
            "src/hll/BanMisc.c",
        ]
        dup_pat = re.compile(r"gamedir_path_icase\([^;]+\);\s*if\s*\(\s*!\w+\s*\)\s*\w+\s*=\s*gamedir_path\(")
        for rel in hll_files:
            src = (ROOT / rel).read_text(encoding="utf-8", errors="replace")
            self.assertIsNone(dup_pat.search(src), f"Redundant double probe still present in {rel}")

    def test_n2_alpha_mask_opaque_fastpath_invalidation_and_sprite_hit_test(self):
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USE_GLES 1
#define XSYS4_DATA_DIR """ + f'"{ROOT}"' + r"""

#include "gfx/gl.h"
#include <SDL.h>
""" + MOCK_VIDEO_GL_IMPL + r"""

// Stubs required by video.c + sprite.c
#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "asset_manager.h"
#include "audio.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "scene.h"
#include "sprite.h"
#include "xsystem4.h"

struct config config = { .view_width = 800, .view_height = 600 };
struct ain *ain = NULL;
bool scene_is_dirty = false;
const char *display_utf0(const char *s) { return s; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void scene_set_sprite_z(struct sprite *sp, int z) { (void)sp; (void)z; }
void scene_set_sprite_z2(struct sprite *sp, int z, int z2) { (void)sp; (void)z; (void)z2; }
void scene_render(void) {}
void modifier_on_frame(void) {}
void gfx_font_init(void) {}
int gfx_render_text(Texture *dst, float x, int y, char *msg, struct text_style *ts, bool blend) {
    (void)dst; (void)x; (void)y; (void)msg; (void)ts; (void)blend; return 0;
}
float gfx_size_char(struct text_style *ts, const char *ch) { (void)ts; (void)ch; return 0.f; }
float gfx_size_text(struct text_style *ts, const char *text) { (void)ts; (void)text; return 0.f; }
int gfx_get_modifier_font_scale(void) { return 100; }
int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_get_line_spacing_pct(void) { return 100; }
float gfx_scale_line_pitch(float pitch) { return pitch; }
int gfx_overflow_guard_enabled(void) { return 1; }
void gfx_draw_text_to_pm(Texture *dst, int x, int y, char *text) { (void)dst; (void)x; (void)y; (void)text; }
void gfx_draw_text_to_am(Texture *dst, int x, int y, char *text) { (void)dst; (void)x; (void)y; (void)text; }
void gfx_copy(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_copy_stretch(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) {
    (void)dst; (void)dx; (void)dy; (void)dw; (void)dh; (void)src; (void)sx; (void)sy; (void)sw; (void)sh;
}
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)a;
}
void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_blend(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int a) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h; (void)a;
}
void gfx_blend_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
struct cg *asset_cg_load_by_name(const char *name, int *cg_no) { (void)name; (void)cg_no; return NULL; }
uint64_t asset_cg_archive_gen(void) { return 1; }
void cg_free(struct cg *cg) { (void)cg; }
void audio_update(void) {}
void handle_events(void) {}
int vm_time(void) { return 0; }
void vm_sleep(int ms) { (void)ms; }
void vm_update_fps(void) {}
void dbg_log(const char *log, const char *fmt, ...) { (void)log; (void)fmt; }
bool gfx_set_icon(void) { return true; }
char *gamedir_path(const char *p) { return strdup(p); }
char *savedir_path(const char *p) { return strdup(p); }
int cg_write(struct cg *cg, enum cg_type type, FILE *f) { (void)cg; (void)type; (void)f; return 0; }
char *xsystem4_data_path(const char *p) { return strdup(p); }
void gfx_draw_init(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct cJSON;
struct cJSON *sprite_to_json(struct sact_sprite *sp, bool verbose) { (void)sp; (void)verbose; return NULL; }
void RE_plugin_detach_sprite(struct draw_plugin *plugin) { (void)plugin; }
void gfx_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;
}
void gfx_copy_stretch_with_alpha_map(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) {
    (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh;
}
struct cg *cg_load_file(const char *filename) { (void)filename; return NULL; }

#include "shader_cache.c"
#include "video.c"
#include "sprite.c"

static void init_mock_video(void) {
    mock_gl_reset_all();
    sdl.w = 800;
    sdl.h = 600;
    sdl.viewport = (SDL_Rect){ 0, 0, 800, 600 };
    sdl.format = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA32);
    assert(sdl.format != NULL);
    gl_initialize();
    mock_gl_reset_counters();
}

int main(void) {
    init_mock_video();

    // 1. Opaque CG (!has_alpha): fast-path returns hit=1 with 0 glReadPixels and 0 alpha_mask allocation.
    uint8_t opaque_px[8 * 8 * 4];
    memset(opaque_px, 0xff, sizeof(opaque_px));
    struct cg opaque_cg = {
        .metrics = { .w = 8, .h = 8, .has_alpha = false, .has_pixel = true },
        .pixels = opaque_px,
    };
    struct sact_sprite sp_opaque = {0};
    sp_opaque.rect = (Rectangle){ 10, 20, 8, 8 };
    gfx_init_texture_with_cg(&sp_opaque.texture, &opaque_cg);
    struct tracked_tex_entry *e_op = find_live_texture(sp_opaque.texture.handle);
    assert(e_op && e_op->alpha_state == TEX_ALPHA_NONZERO && e_op->alpha_mask == NULL);
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            assert(gfx_texture_test_alpha(&sp_opaque.texture, x, y) == 1);
            assert(sprite_is_point_in(&sp_opaque, 10 + x, 20 + y) == true);
        }
    }
    assert(gfx_texture_test_alpha(&sp_opaque.texture, -1, 0) == 0);
    assert(gfx_texture_test_alpha(&sp_opaque.texture, 8, 0) == 0);
    assert(sprite_is_point_in(&sp_opaque, 9, 20) == false);
    assert(g_read_pixels_calls == 0);

    // 2. gfx_init_texture_rgb stays TEX_ALPHA_NONZERO even after gfx_set_framebuffer (rgb_only).
    Texture rgb_tex = {0};
    gfx_init_texture_rgb(&rgb_tex, 16, 16, (SDL_Color){ 10, 20, 30, 0 });
    assert(gfx_texture_test_alpha(&rgb_tex, 5, 5) == 1);
    GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, &rgb_tex, 0, 0, 16, 16);
    gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    assert(gfx_texture_test_alpha(&rgb_tex, 5, 5) == 1);
    assert(g_read_pixels_calls == 0);

    // 3. gfx_init_texture_rgba uniform alpha (a=255 -> nonzero, a=0 -> transparent, 0 mask alloc, 0 readback).
    Texture rgba_solid = {0}, rgba_clear = {0};
    gfx_init_texture_rgba(&rgba_solid, 12, 12, (SDL_Color){ 1, 2, 3, 255 });
    gfx_init_texture_rgba(&rgba_clear, 12, 12, (SDL_Color){ 1, 2, 3, 0 });
    assert(find_live_texture(rgba_solid.handle)->alpha_mask == NULL);
    assert(find_live_texture(rgba_clear.handle)->alpha_mask == NULL);
    assert(gfx_texture_test_alpha(&rgba_solid, 3, 4) == 1);
    assert(gfx_texture_test_alpha(&rgba_clear, 3, 4) == 0);
    assert(g_read_pixels_calls == 0);

    // 4. Mixed alpha 17x5 CG (tests non-byte-aligned rows & bit boundaries 0,7,8,9,15,16,last pixel).
    const int W = 17, H = 5;
    uint8_t mixed_px[17 * 5 * 4];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            size_t idx = (size_t)y * W + (size_t)x;
            bool solid = ((x == 0 && y == 0) || x == 7 || x == 8 || x == 9 ||
                          x == 15 || x == 16 || (x == W - 1 && y == H - 1) || ((x + y * 3) % 5 == 0));
            mixed_px[idx * 4 + 0] = 200;
            mixed_px[idx * 4 + 1] = 100;
            mixed_px[idx * 4 + 2] = 50;
            mixed_px[idx * 4 + 3] = solid ? (uint8_t)((idx % 254) + 1) : 0;
        }
    }
    struct cg mixed_cg = {
        .metrics = { .w = W, .h = H, .has_alpha = true, .has_pixel = true },
        .pixels = mixed_px,
    };
    struct sact_sprite sp_mix = {0};
    sp_mix.rect = (Rectangle){ 50, 60, W, H };
    gfx_init_texture_with_cg(&sp_mix.texture, &mixed_cg);
    struct tracked_tex_entry *e_mix = find_live_texture(sp_mix.texture.handle);
    assert(e_mix && e_mix->alpha_state == TEX_ALPHA_MASK && e_mix->alpha_mask != NULL);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool expected = mixed_px[((size_t)y * W + (size_t)x) * 4 + 3] != 0;
            assert(gfx_texture_test_alpha(&sp_mix.texture, x, y) == (expected ? 1 : 0));
            assert(sprite_is_point_in(&sp_mix, 50 + x, 60 + y) == expected);
        }
    }
    assert(g_read_pixels_calls == 0);

    // 5. gfx_init_texture_amap also builds accurate 1bpp mask with 0 readbacks.
    uint8_t amap[10 * 3] = {0};
    amap[0] = 1;
    amap[7] = 128;
    amap[8] = 255;
    amap[29] = 42;
    Texture amap_tex = {0};
    gfx_init_texture_amap(&amap_tex, 10, 3, amap, (SDL_Color){ 255, 255, 255, 255 });
    assert(gfx_texture_test_alpha(&amap_tex, 0, 0) == 1);
    assert(gfx_texture_test_alpha(&amap_tex, 1, 0) == 0);
    assert(gfx_texture_test_alpha(&amap_tex, 7, 0) == 1);
    assert(gfx_texture_test_alpha(&amap_tex, 8, 0) == 1);
    assert(gfx_texture_test_alpha(&amap_tex, 9, 2) == 1);
    assert(g_read_pixels_calls == 0);

    // 6. GPU-side write invalidation: gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER) invalidates alpha_mask
    //    so sprite_is_point_in falls back to glReadPixels and sees GPU-modified alpha (never stale!).
    fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, &sp_mix.texture, 0, 0, W, H);
    gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
    e_mix = find_live_texture(sp_mix.texture.handle);
    assert(e_mix && e_mix->alpha_state == TEX_ALPHA_UNKNOWN && e_mix->alpha_mask == NULL);
    assert(gfx_texture_test_alpha(&sp_mix.texture, 0, 0) == -1);
    g_use_read_pixel_override = true;
    g_read_pixel_override_rgba[3] = 0; // GPU cleared pixel (0,0) alpha to 0!
    sprite_dirty(&sp_mix);
    assert(sprite_is_point_in(&sp_mix, 50, 60) == false);
    assert(g_read_pixels_calls == 1);
    g_read_pixel_override_rgba[3] = 180;
    sprite_dirty(&sp_mix);
    assert(sprite_is_point_in(&sp_mix, 50, 60) == true);
    assert(g_read_pixels_calls == 2);
    g_use_read_pixel_override = false;

    // 7. gfx_update_texture_with_pixels also invalidates alpha_mask cleanly.
    Texture up_tex = {0};
    gfx_init_texture_with_pixels(&up_tex, W, H, mixed_px);
    assert(gfx_texture_test_alpha(&up_tex, 0, 0) == 1);
    gfx_update_texture_with_pixels(&up_tex, mixed_px);
    assert(gfx_texture_test_alpha(&up_tex, 0, 0) == -1);

    // 8. 3D / plugin-bound sprite created transparent (cached alpha 0) rendered via external FBO
    //    (without gfx_set_framebuffer / gfx_begin_draw_target) must NEVER return stale transparent hits!
    struct sact_sprite sp_3d = {0};
    sp_3d.rect = (Rectangle){ 0, 0, 16, 16 };
    sp_3d.sp.has_alpha = true;
    gfx_init_texture_rgba(&sp_3d.texture, 16, 16, (SDL_Color){ 0, 0, 0, 0 });
    struct tracked_tex_entry *e_3d = find_live_texture(sp_3d.texture.handle);
    assert(e_3d && e_3d->alpha_state == TEX_ALPHA_TRANSPARENT);
    assert(sprite_is_point_in(&sp_3d, 4, 4) == false);
    int reads_before_3d = g_read_pixels_calls;

    // Bind a mock ReignEngine-like plugin whose update renders via its own dedicated FBO (alpha -> 255)
    // and only calls sprite_dirty(sp), bypassing gfx_set_framebuffer/gfx_begin_draw_target.
    struct draw_plugin mock_3d_plugin = { .name = "Mock3D" };
    sprite_bind_plugin(&sp_3d, &mock_3d_plugin);
    assert(e_3d->alpha_state == TEX_ALPHA_UNKNOWN);
    assert(gfx_texture_test_alpha(&sp_3d.texture, 4, 4) == -1);
    g_use_read_pixel_override = true;
    g_read_pixel_override_rgba[3] = 255;
    sprite_dirty(&sp_3d);
    assert(sprite_is_point_in(&sp_3d, 4, 4) == true);
    assert(g_read_pixels_calls == reads_before_3d + 1);

    // Even if texture is reinitialized transparent while plugin is bound, sprite_is_point_in bypasses CPU alpha
    // cache and sprite_call_plugins / unbind keeps CPU alpha invalidated so post-unbind hits stay accurate!
    gfx_delete_texture(&sp_3d.texture);
    gfx_init_texture_rgba(&sp_3d.texture, 16, 16, (SDL_Color){ 0, 0, 0, 0 });
    assert(find_live_texture(sp_3d.texture.handle)->alpha_state == TEX_ALPHA_TRANSPARENT);
    sprite_dirty(&sp_3d);
    assert(sprite_is_point_in(&sp_3d, 5, 5) == true);
    assert(g_read_pixels_calls == reads_before_3d + 2);
    sprite_bind_plugin(&sp_3d, NULL);
    assert(find_live_texture(sp_3d.texture.handle)->alpha_state == TEX_ALPHA_UNKNOWN);
    assert(sprite_is_point_in(&sp_3d, 6, 6) == true);
    assert(g_read_pixels_calls == reads_before_3d + 3);
    g_use_read_pixel_override = false;
    gfx_delete_texture(&sp_3d.texture);

    // 9. gfx_delete_texture frees alpha_mask & untracks handle cleanly.
    GLuint deleted_handle = amap_tex.handle;
    assert(find_live_texture(deleted_handle) != NULL);
    gfx_delete_texture(&amap_tex);
    assert(amap_tex.handle == 0);
    assert(find_live_texture(deleted_handle) == NULL);
    assert(gfx_texture_test_alpha(&amap_tex, 0, 0) == 0);

    gfx_delete_texture(&sp_opaque.texture);
    gfx_delete_texture(&rgb_tex);
    gfx_delete_texture(&rgba_solid);
    gfx_delete_texture(&rgba_clear);
    gfx_delete_texture(&sp_mix.texture);
    gfx_delete_texture(&up_tex);
    SDL_FreeFormat(sdl.format);
    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            mock_inc = Path(td) / "mock_inc"
            (mock_inc / "gfx").mkdir(parents=True)
            (mock_inc / "gfx" / "gl.h").write_text(MOCK_VIDEO_GL_H, encoding="utf-8")
            (mock_inc / "GLES2").mkdir(parents=True)
            (mock_inc / "GLES2" / "gl2ext.h").write_text("/* mock */\n", encoding="utf-8")
            out = compile_and_run(
                harness,
                extra_sources=[*LIBSYS4_CORE],
                extra_flags=[*pkg_flags("sdl2", mode="--libs"), "-lz", "-lm"],
                extra_includes=[mock_inc],
                pkgs=("sdl2", "cglm"),
            )
            self.assertEqual(out.strip().splitlines()[-1], "OK")

    def test_n3_mobile_flat_budget_and_evict_idle_all(self):
        # 1. Verify exact compile-time mobile/Switch/desktop FLAT budgets and runtime eviction behavior.
        def make_flat_harness(expected_budget_expr: str, expected_max: int) -> str:
            return r"""
#define SDL_MAIN_HANDLED
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/archive.h"
#include "system4/cg.h"
#include "system4/flat.h"
#include "system4/mt19937int.h"
#include "system4/string.h"
#include "asset_manager.h"
#include "audio.h"
#include "gfx/gfx.h"
#include "parts_internal.h"
#include "vm.h"
#include "xsystem4.h"

static int g_deleted_textures = 0;
static GLuint g_last_deleted_handles[16];

struct config config = {0};
struct ain *ain = NULL;
bool game_ixseal = false;
bool parts_frame_did_heavy_load = false;
const char *display_utf0(const char *s) { return s; }
const char *display_sjis0(const char *s) { return s; }
void gfx_delete_texture(Texture *t) {
    if (t && t->handle) {
        if (g_deleted_textures < 16)
            g_last_deleted_handles[g_deleted_textures] = t->handle;
        g_deleted_textures++;
        t->handle = 0;
    }
}
bool gfx_remap_texture(Texture *t) { (void)t; return true; }
void gfx_register_reset_callback(gfx_reset_callback cb, void *user) { (void)cb; (void)user; }
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)t; (void)cg; }
struct cg *cg_load_buffer(uint8_t *data, size_t size) { (void)data; (void)size; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
bool asset_exists_by_name(enum asset_type type, const char *name, int *no) {
    (void)type; (void)name; (void)no; return false;
}
struct archive_data *asset_get_by_name(enum asset_type type, const char *name, int *no) {
    (void)type; (void)name; (void)no; return NULL;
}
struct cg *asset_cg_load_by_name(const char *name, int *cg_no) { (void)name; (void)cg_no; return NULL; }
struct flat *flat_open(uint8_t *data, size_t size, int *error) {
    (void)data; (void)size; (void)error; return NULL;
}
void flat_free(struct flat *fl) { (void)fl; }
void parts_dirty(struct parts *parts) { (void)parts; }
struct parts *parts_get(int parts_no) { (void)parts_no; return NULL; }
struct parts *parts_try_get(int parts_no) { (void)parts_no; return NULL; }
struct parts_flat *parts_get_flat(struct parts *parts, int state) { (void)parts; (void)state; return NULL; }
void parts_set_dims(struct parts *parts, struct parts_common *common, int w, int h) {
    (void)parts; (void)common; (void)w; (void)h;
}
void parts_set_surface_area(struct parts *parts, struct parts_common *common, int x, int y, int w, int h) {
    (void)parts; (void)common; (void)x; (void)y; (void)w; (void)h;
}
void mt19937_init(struct mt19937 *mt, uint32_t s) { (void)mt; (void)s; }
uint32_t mt19937_genrand(struct mt19937 *mt) { (void)mt; return 0; }
void *file_read(const char *p, size_t *len) { (void)p; (void)len; return NULL; }

#include "parts/flat.c"

static struct parts_flat_asset *make_mock_asset(const char *name, GLuint tex_handle, size_t vram_bytes, int ref) {
    struct parts_flat_asset *a = xcalloc(1, sizeof(*a));
    a->name = xstrdup(name);
    a->ref = ref;
    a->vram_bytes = vram_bytes;
    a->nr_talt_atlases = 1;
    a->talt_atlases = xcalloc(1, sizeof(Texture));
    a->talt_atlases[0].handle = tex_handle;
    a->talt_atlases[0].w = 1024;
    a->talt_atlases[0].h = 1024;
    flat_asset_push_front(a);
    if (ref == 0) {
        flat_asset_idle_count++;
        flat_asset_idle_vram_bytes += vram_bytes;
    }
    return a;
}

int main(void) {
    assert(PARTS_FLAT_IDLE_VRAM_DEFAULT == (size_t)(""" + expected_budget_expr + r"""));
    assert(PARTS_FLAT_IDLE_CACHE_MAX == """ + str(expected_max) + r""");

    // Push in LRU order: B (oldest idle, 96 MiB), A (active ref=1, 64 MiB), C (newest idle, 96 MiB).
    make_mock_asset("idle_old_B", 201, 96u * 1024u * 1024u, 0);
    struct parts_flat_asset *active_a = make_mock_asset("active_A", 101, 64u * 1024u * 1024u, 1);
    make_mock_asset("idle_new_C", 301, 96u * 1024u * 1024u, 0);
    assert(flat_asset_idle_count == 2);
    assert(flat_asset_idle_vram_bytes == 192u * 1024u * 1024u);

    // Budget cap at 160 MiB evicts oldest idle B (96 MiB) while preserving active A and newer idle C.
    flat_asset_evict_idle(32, 160u * 1024u * 1024u);
    assert(flat_asset_idle_count == 1);
    assert(flat_asset_idle_vram_bytes == 96u * 1024u * 1024u);
    assert(g_deleted_textures == 1 && g_last_deleted_handles[0] == 201);
    assert(active_a->talt_atlases[0].handle == 101);

    // parts_flat_evict_idle_all() evicts all remaining idle FLATs (C) and leaves active FLAT A untouched!
    parts_flat_evict_idle_all();
    assert(flat_asset_idle_count == 0);
    assert(flat_asset_idle_vram_bytes == 0);
    assert(g_deleted_textures == 2 && g_last_deleted_handles[1] == 301);
    assert(flat_asset_head == active_a && flat_asset_tail == active_a);
    assert(active_a->ref == 1 && active_a->talt_atlases[0].handle == 101);

    // Cleanup active A
    flat_asset_unlink(active_a);
    flat_asset_destroy(active_a);
    puts("OK");
    return 0;
}
"""

        # Test all 4 platform budget configurations!
        with tempfile.TemporaryDirectory() as td:
            ios_inc = Path(td) / "ios_inc"
            (ios_inc / "OpenGLES" / "ES3").mkdir(parents=True)
            (ios_inc / "OpenGLES" / "ES3" / "gl.h").write_text("#include <GLES3/gl3.h>\n", encoding="utf-8")
            (ios_inc / "TargetConditionals.h").write_text("#define TARGET_OS_IPHONE 1\n", encoding="utf-8")
            (ios_inc / "AvailabilityMacros.h").write_text("\n", encoding="utf-8")
            android_inc = Path(td) / "android_inc"
            (android_inc / "android").mkdir(parents=True)
            (android_inc / "android" / "log.h").write_text(
                "#include <stdarg.h>\n"
                "#define ANDROID_LOG_INFO 4\n"
                "#define ANDROID_LOG_WARN 5\n"
                "#define ANDROID_LOG_ERROR 6\n"
                "#define ANDROID_LOG_FATAL 7\n"
                "static inline int __android_log_print(int p, const char *t, const char *f, ...) { (void)p;(void)t;(void)f; return 0; }\n"
                "static inline int __android_log_vprint(int p, const char *t, const char *f, va_list a) { (void)p;(void)t;(void)f;(void)a; return 0; }\n",
                encoding="utf-8",
            )

            flat_libsys4 = [p for p in LIBSYS4_CORE if p.name != "file.c"]
            cases = [
                ("desktop", [], [], "SIZE_MAX", 64),
                ("android", ["-D__ANDROID__"], [android_inc], "160u * 1024u * 1024u", 32),
                ("ios_macro", ["-DALICEHUB_IOS"], [ios_inc], "160u * 1024u * 1024u", 32),
                ("apple_iphone", ["-D__APPLE__"], [ios_inc], "160u * 1024u * 1024u", 32),
                ("switch", ["-D__SWITCH__"], [], "32u * 1024u * 1024u", 16),
            ]
            for label, flags, incs, budget_expr, max_idle in cases:
                with self.subTest(platform=label):
                    out = compile_and_run(
                        make_flat_harness(budget_expr, max_idle),
                        extra_sources=flat_libsys4,
                        extra_flags=[*flags, "-lz", "-lm"],
                        extra_includes=incs,
                        pkgs=("sdl2", "cglm"),
                    )
                    self.assertEqual(out.strip().splitlines()[-1], "OK")

        # Verify input.c wires parts_flat_evict_idle_all() into SDL_APP_LOWMEMORY and mobile SDL_APP_WILLENTERBACKGROUND.
        input_src = (ROOT / "src/input.c").read_text(encoding="utf-8", errors="replace")
        self.assertGreaterEqual(input_src.count("case SDL_APP_LOWMEMORY:"), 2)
        self.assertGreaterEqual(input_src.count("parts_flat_evict_idle_all();"), 4)
        self.assertIn("#include <TargetConditionals.h>", input_src)

    def test_n4_no_per_frame_gl_is_queries_and_n5_prebaked_vao_fastpath(self):
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USE_GLES 1
#define XSYS4_DATA_DIR """ + f'"{ROOT}"' + r"""

#include "gfx/gl.h"
#include <SDL.h>
""" + MOCK_VIDEO_GL_IMPL + r"""

#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/string.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "scene.h"
#include "xsystem4.h"

struct config config = { .view_width = 800, .view_height = 600 };
const char *display_utf0(const char *s) { return s; }
void scene_render(void) {}
void modifier_on_frame(void) {}
void gfx_font_init(void) {}
void audio_update(void) {}
void handle_events(void) {}
int vm_time(void) { return 0; }
void vm_sleep(int ms) { (void)ms; }
void vm_update_fps(void) {}
void dbg_log(const char *log, const char *fmt, ...) { (void)log; (void)fmt; }
bool gfx_set_icon(void) { return true; }
char *gamedir_path(const char *p) { return strdup(p); }
char *savedir_path(const char *p) { return strdup(p); }
int cg_write(struct cg *cg, enum cg_type type, FILE *f) { (void)cg; (void)type; (void)f; return 0; }
char *xsystem4_data_path(const char *p) { return strdup(p); }
void gfx_draw_init(void) {}
void icon_init(void) {}
void icon_fini(void) {}

static int g_mock_ctx_token = 1;
static int g_mock_win_token = 1;
static int g_swap_window_calls = 0;
static SDL_GLContext mock_SDL_GL_GetCurrentContext(void) { return (SDL_GLContext)&g_mock_ctx_token; }
static void mock_SDL_GL_SwapWindow(SDL_Window *w) { (void)w; g_swap_window_calls++; }
static void mock_SDL_GL_GetDrawableSize(SDL_Window *w, int *dw, int *dh) { (void)w; if (dw) *dw = 800; if (dh) *dh = 600; }
#define SDL_GL_GetCurrentContext mock_SDL_GL_GetCurrentContext
#define SDL_GL_SwapWindow mock_SDL_GL_SwapWindow
#define SDL_GL_GetDrawableSize mock_SDL_GL_GetDrawableSize

#include "shader_cache.c"
#include "video.c"

int main(void) {
    mock_gl_reset_all();
    sdl.w = 800;
    sdl.h = 600;
    sdl.viewport = (SDL_Rect){ 0, 0, 800, 600 };
    sdl.window = (SDL_Window *)&g_mock_win_token;
    sdl.gl.context = (SDL_GLContext)&g_mock_ctx_token;
    sdl.format = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA32);
    gl_initialize();
    main_surface_init(800, 600);
    gfx_initialized = true;

    // Verify N5 pre-baked VAOs were created during gl_initialize().
    assert(job_rect_vao != 0 && job_line_vao != 0 && job_quad_vao != 0);
    assert(sdl.gl.vao != job_quad_vao);

    // === N4: Steady-state gfx_needs_gl_reset() performs 0 glIs* queries ===
    mock_gl_reset_counters();
    for (int i = 0; i < 20; i++) {
        assert(gfx_needs_gl_reset() == false);
    }
    assert(g_is_texture_calls == 0);
    assert(g_is_vao_calls == 0);
    assert(g_is_program_calls == 0);
    assert(g_is_fbo_calls == 0);

    // One-shot probe armed via gfx_request_gl_reset_check(): checks resources when live, detects dead ones!
    gfx_request_gl_reset_check();
    assert(gfx_needs_gl_reset() == false);
    assert(g_is_texture_calls == 1 && g_is_vao_calls == 1 && g_is_program_calls == 1 && g_is_fbo_calls == 1);

    // When a resource is actually lost after resume, armed check detects it!
    g_force_dead_tex = GL_TRUE;
    gfx_request_gl_reset_check();
    assert(gfx_needs_gl_reset() == true);
    g_force_dead_tex = GL_FALSE;

    // Steady-state after clearing flag returns to 0 glIs* queries again.
    gfx_probe_gl_reset = false;
    mock_gl_reset_counters();
    assert(gfx_needs_gl_reset() == false);
    assert(g_is_texture_calls == 0 && g_is_vao_calls == 0 && g_is_program_calls == 0 && g_is_fbo_calls == 0);

    // === N4: gfx_swap() performs 0 glIsEnabled queries and leaves canonical 2D state ===
    g_scissor = GL_TRUE;
    g_depth = GL_TRUE;
    g_cull = GL_TRUE;
    g_blend = GL_TRUE;
    mock_gl_reset_counters();
    g_swap_window_calls = 0;
    gfx_swap();
    assert(g_swap_window_calls == 1);
    assert(g_is_enabled_calls == 0);
    assert(g_is_texture_calls == 0 && g_is_vao_calls == 0 && g_is_program_calls == 0 && g_is_fbo_calls == 0);
    assert(g_scissor == GL_FALSE && g_depth == GL_FALSE && g_cull == GL_FALSE && g_blend == GL_TRUE);
    assert(g_draw_elements_calls == 1);

    // === N5: gfx_run_job() uses pre-baked VAOs with 0 per-quad attrib setup or unbinds ===
    Texture src = {0};
    gfx_init_texture_rgba(&src, 32, 32, (SDL_Color){ 255, 255, 255, 255 });
    mat4 wv = GLM_MAT4_IDENTITY_INIT;
    struct gfx_render_job job = {
        .shader = &default_shader,
        .shape = GFX_RECTANGLE,
        .texture = src.handle,
        .world_transform = wv[0],
        .view_transform = wv[0],
    };
    mock_gl_reset_counters();
    for (int i = 0; i < 10; i++) {
        gfx_render(&job);
    }
    assert(g_draw_elements_calls == 10);
    assert(g_attrib_ptr_calls == 0);
    assert(g_enable_attrib_calls == 0);
    assert(g_vao_unbind_calls == 0);
    assert(g_prog_unbind_calls == 0);
    assert(g_bound_vao == job_rect_vao);

    // Quad and line shapes bind their respective pre-baked VAOs with 0 attrib setup or unbinds.
    job.shape = GFX_QUADRILATERAL;
    gfx_render(&job);
    assert(g_bound_vao == job_quad_vao && g_attrib_ptr_calls == 0 && g_vao_unbind_calls == 0);
    job.shape = GFX_LINE;
    gfx_render(&job);
    assert(g_bound_vao == job_line_vao && g_attrib_ptr_calls == 0 && g_vao_unbind_calls == 0);

    // Custom shader with non-canonical attribute location falls back cleanly to sdl.gl.vao + glVertexAttribPointer.
    struct shader custom_shader = default_shader;
    custom_shader.vertex_pos = 3;
    job.shader = &custom_shader;
    job.shape = GFX_RECTANGLE;
    mock_gl_reset_counters();
    gfx_render(&job);
    assert(g_draw_elements_calls == 1);
    assert(g_vao_at_draw == sdl.gl.vao && g_bound_vao == 0);
    assert(g_attrib_ptr_calls == 2);
    assert(g_enable_attrib_calls == 2);

    gfx_delete_texture(&src);
    SDL_FreeFormat(sdl.format);
    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            mock_inc = Path(td) / "mock_inc"
            (mock_inc / "gfx").mkdir(parents=True)
            (mock_inc / "gfx" / "gl.h").write_text(MOCK_VIDEO_GL_H, encoding="utf-8")
            (mock_inc / "GLES2").mkdir(parents=True)
            (mock_inc / "GLES2" / "gl2ext.h").write_text("/* mock */\n", encoding="utf-8")
            out = compile_and_run(
                harness,
                extra_sources=[*LIBSYS4_CORE],
                extra_flags=[*pkg_flags("sdl2", mode="--libs"), "-lz", "-lm"],
                extra_includes=[mock_inc],
                pkgs=("sdl2", "cglm"),
            )
            self.assertEqual(out.strip().splitlines()[-1], "OK")

    def test_n5_text_glyph_lru_eviction_preserves_hot_glyphs(self):
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_CACHED_GLYPHS_PER_SIZE 16
#define XSYS4_DATA_DIR "/nonexistent"

#include "system4.h"
#include "system4/file.h"
#include "system4/fnl.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "vm.h"
#include "xsystem4.h"

struct config config = {0};
bool game_rance03 = false;
bool game_rance03_mg = false;
bool game_rance6 = false;
bool game_rance6_mg = false;
bool game_rance02_mg = false;

const char *display_utf0(const char *s) { return s; }
const char *display_sjis0(const char *s) { return s; }
char *gamedir_path(const char *p) { return strdup(p); }
char *xsystem4_data_path(const char *p) { return strdup(p); }
struct fnl *fnl_open(const char *p) { (void)p; return NULL; }
unsigned fnl_char_to_index(uint16_t code) { (void)code; return 0; }
void ft_font_init(void) {}
struct font *ft_font_load(const char *p) { (void)p; return NULL; }
struct font *fnl_font_load(struct fnl *f, unsigned idx) { (void)f; (void)idx; return NULL; }
Texture *gfx_main_surface(void) { return NULL; }
void gfx_begin_draw_target(Texture *dst) { (void)dst; }
void gfx_end_draw_target(void) {}
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)t; (void)w; (void)h; (void)c; }
void gfx_draw_glyph_mode(Texture *dst, float dx, int dy, Texture *glyph, SDL_Color color, float sx, float bw, enum glyph_blend_mode mode) {
    (void)dst;(void)dx;(void)dy;(void)glyph;(void)color;(void)sx;(void)bw;(void)mode;
}
void gfx_draw_glyph(Texture *dst, float dx, int dy, Texture *glyph, SDL_Color color, float sx, float bw, bool blend) {
    (void)dst;(void)dx;(void)dy;(void)glyph;(void)color;(void)sx;(void)bw;(void)blend;
}
void gfx_draw_glyph_to_pmap(Texture *dst, float dx, int dy, Texture *glyph, Rectangle gp, SDL_Color color, float sx) {
    (void)dst;(void)dx;(void)dy;(void)glyph;(void)gp;(void)color;(void)sx;
}
void gfx_draw_glyph_to_amap(Texture *dst, float dx, int dy, Texture *glyph, Rectangle gp, float sx) {
    (void)dst;(void)dx;(void)dy;(void)glyph;(void)gp;(void)sx;
}
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)a;
}
void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_init_texture_blank(Texture *t, int w, int h) { (void)t; (void)w; (void)h; }
void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) {
    (void)dst; (void)dx; (void)dy; (void)src; (void)sx; (void)sy; (void)w; (void)h;
}
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }

static int g_deleted_handles[64];
static int g_nr_deleted = 0;
void gfx_delete_texture(Texture *t) {
    if (t && t->handle) {
        assert(g_nr_deleted < 64);
        g_deleted_handles[g_nr_deleted++] = (int)t->handle;
        t->handle = 0;
    }
}

#include "text.c"

static int g_render_calls = 0;
static bool mock_get_glyph(struct font_size *size, struct glyph *glyph, uint32_t code, enum font_weight weight) {
    (void)size;
    g_render_calls++;
    glyph->t[weight].handle = 1000u + code; // encodes glyph code directly for verification
    glyph->t[weight].w = 16;
    glyph->t[weight].h = 16;
    glyph->advance = 16.0f;
    return true;
}

static bool was_deleted(uint32_t code) {
    int want = (int)(1000u + code);
    for (int i = 0; i < g_nr_deleted; i++) {
        if (g_deleted_handles[i] == want)
            return true;
    }
    return false;
}

int main(void) {
    struct font mock_font = { .get_glyph = mock_get_glyph };
    struct font_size fs = { .font = &mock_font, .size = 24.0f };

    // 1. Fill cache to exact capacity (16 glyphs: codes 1..16).
    for (uint32_t code = 1; code <= 16; code++) {
        struct glyph *g = font_get_glyph(&fs, code, FONT_WEIGHT_NORMAL);
        assert(g && g->t[FONT_WEIGHT_NORMAL].handle == 1000u + code);
    }
    assert(g_render_calls == 16);
    assert(g_nr_deleted == 0);
    assert(*get_glyph_cache_count(&fs) == 16);

    // 2. Touch hot glyphs 1..4 so their last_used stamps exceed glyphs 5..16.
    for (uint32_t code = 1; code <= 4; code++) {
        struct glyph *g = font_get_glyph(&fs, code, FONT_WEIGHT_NORMAL);
        assert(g && g->t[FONT_WEIGHT_NORMAL].handle == 1000u + code);
    }
    assert(g_render_calls == 16); // all cache hits!

    // 3. Insert glyph 17 -> triggers 25% oldest-entry eviction (16 / 4 == 4 glyphs evicted).
    struct glyph *g17 = font_get_glyph(&fs, 17, FONT_WEIGHT_NORMAL);
    assert(g17 && g17->t[FONT_WEIGHT_NORMAL].handle == 1017u);
    assert(g_render_calls == 17);
    assert(g_nr_deleted == 4);
    assert(*get_glyph_cache_count(&fs) == 13); // 16 - 4 + 1

    // 4. Verify the 4 evicted glyphs are strictly the 4 oldest (codes 5, 6, 7, 8), NOT hot 1..4!
    for (uint32_t code = 5; code <= 8; code++)
        assert(was_deleted(code));
    for (uint32_t code = 1; code <= 4; code++)
        assert(!was_deleted(code));
    for (uint32_t code = 9; code <= 17; code++)
        assert(!was_deleted(code));

    // 5. Verify rebuilt hash table lookup: hot 1..4 and surviving 9..17 ALL hit with 0 re-renders!
    for (uint32_t code = 1; code <= 4; code++) {
        struct glyph *g = font_get_glyph(&fs, code, FONT_WEIGHT_NORMAL);
        assert(g && g->t[FONT_WEIGHT_NORMAL].handle == 1000u + code);
    }
    for (uint32_t code = 9; code <= 17; code++) {
        struct glyph *g = font_get_glyph(&fs, code, FONT_WEIGHT_NORMAL);
        assert(g && g->t[FONT_WEIGHT_NORMAL].handle == 1000u + code);
    }
    assert(g_render_calls == 17);

    // 6. Evicted glyph 5 re-renders cleanly and re-enters the cache.
    struct glyph *g5 = font_get_glyph(&fs, 5, FONT_WEIGHT_NORMAL);
    assert(g5 && g5->t[FONT_WEIGHT_NORMAL].handle == 1005u);
    assert(g_render_calls == 18);
    assert(*get_glyph_cache_count(&fs) == 14);

    // Cleanup
    ht_foreach_value(fs.glyph_table, free_cached_glyph);
    ht_free_int(fs.glyph_table);
    free(glyph_cache_trackers);
    puts("OK");
    return 0;
}
"""
        out = compile_and_run(
            harness,
            extra_sources=[*LIBSYS4_CORE],
            extra_flags=["-lz", "-lm"],
            pkgs=("sdl2", "cglm"),
        )
        self.assertEqual(out.strip(), "OK")

    def test_n6_dungeon_persistent_fbo_lifecycle_resize_reset_and_frustum_culling(self):
        # Part A: Persistent FBO create/reuse/invalidate/resize/GL-reset/free in dungeon.c
        fbo_harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx/gl.h"
#include "system4.h"
#include "system4/alk.h"
#include "system4/archive.h"
#include "system4/cg.h"
#include "system4/dlf.h"
#include "system4/file.h"
#include "dungeon/dgn.h"
#include "dungeon/dtx.h"
#include "dungeon/dungeon.h"
#include "dungeon/generator.h"
#include "dungeon/map.h"
#include "dungeon/polyobj.h"
#include "dungeon/renderer.h"
#include "dungeon/tes.h"
#include "gfx/gfx.h"
#include "cJSON.h"
#include "json.h"
#include "sact.h"
#include "sprite.h"
#include "vm.h"
#include "vm/page.h"
#include "xsystem4.h"

static GLuint g_next_id = 10;
static int g_fbo_gen = 0, g_fbo_del = 0, g_fbo_bind = 0, g_fbo_attach_tex = 0;
static int g_fbo_check = 0, g_fbo_invalidate = 0, g_rb_storage = 0;
static GLsizei g_last_rb_w = 0, g_last_rb_h = 0;
static GLenum g_last_inv_att = 0;
static int g_render_calls = 0, g_post_calls = 0;

GL_APICALL void GL_APIENTRY glGenFramebuffers(GLsizei n, GLuint *fbs) {
    for (GLsizei i = 0; i < n; i++) fbs[i] = g_next_id++;
    g_fbo_gen += n;
}
GL_APICALL void GL_APIENTRY glDeleteFramebuffers(GLsizei n, const GLuint *fbs) {
    for (GLsizei i = 0; i < n; i++) if (fbs[i]) g_fbo_del++;
}
GL_APICALL void GL_APIENTRY glBindFramebuffer(GLenum t, GLuint fb) { (void)t; (void)fb; g_fbo_bind++; }
GL_APICALL void GL_APIENTRY glFramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint tex, GLint l) {
    (void)t; (void)a; (void)tt; (void)tex; (void)l; g_fbo_attach_tex++;
}
GL_APICALL void GL_APIENTRY glFramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, GLuint rb) {
    (void)t; (void)a; (void)rt; (void)rb;
}
GL_APICALL GLenum GL_APIENTRY glCheckFramebufferStatus(GLenum t) { (void)t; g_fbo_check++; return GL_FRAMEBUFFER_COMPLETE; }
GL_APICALL void GL_APIENTRY glInvalidateFramebuffer(GLenum t, GLsizei n, const GLenum *atts) {
    (void)t; g_fbo_invalidate++;
    if (n > 0 && atts) g_last_inv_att = atts[0];
}
GL_APICALL void GL_APIENTRY glGenRenderbuffers(GLsizei n, GLuint *rbs) { for (GLsizei i = 0; i < n; i++) rbs[i] = g_next_id++; }
GL_APICALL void GL_APIENTRY glDeleteRenderbuffers(GLsizei n, const GLuint *rbs) { (void)n; (void)rbs; }
GL_APICALL void GL_APIENTRY glBindRenderbuffer(GLenum t, GLuint rb) { (void)t; (void)rb; }
GL_APICALL void GL_APIENTRY glRenderbufferStorage(GLenum t, GLenum f, GLsizei w, GLsizei h) {
    (void)t; (void)f; g_rb_storage++; g_last_rb_w = w; g_last_rb_h = h;
}
GL_APICALL void GL_APIENTRY glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x; (void)y; (void)w; (void)h; }
GL_APICALL void GL_APIENTRY glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { (void)r; (void)g; (void)b; (void)a; }
GL_APICALL void GL_APIENTRY glEnable(GLenum c) { (void)c; }
GL_APICALL void GL_APIENTRY glDisable(GLenum c) { (void)c; }
GL_APICALL void GL_APIENTRY glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r; (void)g; (void)b; (void)a; }
GL_APICALL void GL_APIENTRY glClear(GLbitfield m) { (void)m; }
GL_APICALL void GL_APIENTRY glActiveTexture(GLenum t) { (void)t; }
GL_APICALL void GL_APIENTRY glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = g_next_id++; }
GL_APICALL void GL_APIENTRY glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }
GL_APICALL void GL_APIENTRY glBindTexture(GLenum tt, GLuint t) { (void)tt; (void)t; }
GL_APICALL void GL_APIENTRY glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum tp, const void *p) {
    (void)t;(void)l;(void)ifmt;(void)w;(void)h;(void)b;(void)fmt;(void)tp;(void)p;
}
GL_APICALL void GL_APIENTRY glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t;(void)p;(void)v; }
GL_APICALL void GL_APIENTRY glGenerateMipmap(GLenum t) { (void)t; }

const char *display_utf0(const char *s) { return s; }
char *gamedir_path(const char *p) { return strdup(p); }
char *gamedir_path_icase(const char *p) { return strdup(p); }
bool scene_is_dirty = false;
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { return &sp->texture; }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)c; t->handle = g_next_id++; t->w = w; t->h = h; }
void gfx_init_texture_blank(Texture *t, int w, int h) { t->handle = g_next_id++; t->w = w; t->h = h; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_delete_texture(Texture *t) { if (t) t->handle = 0; }
void gfx_register_reset_callback(gfx_reset_callback cb, void *u) { (void)cb; (void)u; }
void gfx_unregister_reset_callback(gfx_reset_callback cb, void *u) { (void)cb; (void)u; }
GLuint gfx_set_framebuffer(GLenum t, Texture *tx, int x, int y, int w, int h) { (void)t;(void)tx;(void)x;(void)y;(void)w;(void)h; return 1; }
void gfx_reset_framebuffer(GLenum t, GLuint fb) { (void)t; (void)fb; }
struct alk_archive *alk_open(const char *p, int f, int *e) { (void)p;(void)f;(void)e; return NULL; }
struct cg *cg_load_data(struct archive_data *d) { (void)d; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
struct dlf_archive *dlf_open(const char *p, int f, int *e) { (void)p;(void)f;(void)e; return NULL; }
struct dgn *dgn_parse(uint8_t *d, size_t s, bool b) { (void)d;(void)s;(void)b; return NULL; }
void dgn_free(struct dgn *d) { (void)d; }
struct dgn_cell *dgn_cell_at(struct dgn *d, uint32_t x, uint32_t y, uint32_t z) { (void)d;(void)x;(void)y;(void)z; return NULL; }
int dgn_calc_conquer(struct dgn *d) { (void)d; return 0; }
struct dgn_cell **dgn_get_visible_cells(struct dgn *d, int x, int y, int z, int *n) { (void)d;(void)x;(void)y;(void)z; *n = 0; return NULL; }
struct dgn *dgn_generate_drawdungeon2(int n) { (void)n; return NULL; }
struct dtx *dtx_parse(uint8_t *d, size_t s) { (void)d;(void)s; return NULL; }
struct dtx *dtx_load_from_dtl(const char *p, uint32_t s) { (void)p;(void)s; return NULL; }
void dtx_free(struct dtx *d) { (void)d; }
struct tes *tes_parse(uint8_t *d, size_t s) { (void)d;(void)s; return NULL; }
void tes_free(struct tes *t) { (void)t; }
struct polyobj *polyobj_load(const char *p) { (void)p; return NULL; }
void polyobj_free(struct polyobj *p) { (void)p; }
struct dungeon_map *dungeon_map_create(enum draw_dungeon_version v) { (void)v; return NULL; }
void dungeon_map_free(struct dungeon_map *m) { (void)m; }
void dungeon_map_init(struct dungeon_context *c) { (void)c; }
void dungeon_map_on_gl_reset(struct dungeon_context *c) { (void)c; }
void dungeon_map_reveal(struct dungeon_context *c, int x, int y, int z, bool f) { (void)c;(void)x;(void)y;(void)z;(void)f; }
void dungeon_map_hide(struct dungeon_context *c, int x, int y, int z) { (void)c;(void)x;(void)y;(void)z; }
struct dungeon_renderer *dungeon_renderer_create(enum draw_dungeon_version v, int n, struct dtx *dtx, GLuint *e, int ne, struct polyobj *po) {
    (void)v;(void)n;(void)dtx;(void)e;(void)ne;(void)po; return NULL;
}
void dungeon_renderer_free(struct dungeon_renderer *r) { (void)r; }
void dungeon_renderer_reset_gl(struct dungeon_renderer *r, struct dtx *d, GLuint *e, int ne, struct polyobj *po) {
    (void)r;(void)d;(void)e;(void)ne;(void)po;
}
bool dungeon_renderer_has_event_textures(const struct dungeon_renderer *r) { (void)r; return false; }
void dungeon_renderer_render(struct dungeon_renderer *r, struct dgn_cell **c, int nc, struct drawfield_character *ch, mat4 v, mat4 p) {
    (void)r;(void)c;(void)nc;(void)ch;(void)v;(void)p; g_render_calls++;
}
void dungeon_renderer_run_post_processing(struct dungeon_renderer *r, Texture *s, Texture *d) {
    (void)r;(void)s;(void)d; g_post_calls++;
}
struct page *realloc_array(struct page *s, int r, union vm_value *d, enum ain_data_type t, int st, bool i) {
    (void)s;(void)r;(void)d;(void)t;(void)st;(void)i; return NULL;
}
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
cJSON *sact_sprite_to_json(struct sact_sprite *sp, bool v) { (void)sp;(void)v; return NULL; }
cJSON *cJSON_CreateObject(void) { return NULL; }
cJSON *cJSON_CreateArray(void) { return NULL; }
cJSON *cJSON_CreateNumber(double n) { (void)n; return NULL; }
void cJSON_AddItemToObject(cJSON *o, const char *s, cJSON *i) { (void)o;(void)s;(void)i; }
void cJSON_AddItemToObjectCS(cJSON *o, const char *s, cJSON *i) { (void)o;(void)s;(void)i; }
void cJSON_AddItemToArray(cJSON *a, cJSON *i) { (void)a;(void)i; }
cJSON *cJSON_AddNumberToObject(cJSON *o, const char *n, double v) { (void)o;(void)n;(void)v; return NULL; }
cJSON *cJSON_AddBoolToObject(cJSON *o, const char *n, cJSON_bool v) { (void)o;(void)n;(void)v; return NULL; }
cJSON *cJSON_AddStringToObject(cJSON *o, const char *n, const char *v) { (void)o;(void)n;(void)v; return NULL; }
cJSON *num3_to_json(double a, double b, double c) { (void)a;(void)b;(void)c; return NULL; }
cJSON *num3_to_json_object(const char *ka, double a, const char *kb, double b, const char *kc, double c) {
    (void)ka;(void)a;(void)kb;(void)b;(void)kc;(void)c; return NULL;
}

#include "dungeon/dungeon.c"

int main(void) {
    struct dungeon_context *ctx = dungeon_context_create(DRAW_DUNGEON_14, 64, 48);
    assert(ctx && ctx->fbo == 0 && !ctx->fbo_complete);
    assert(g_rb_storage == 1 && g_last_rb_w == 64 && g_last_rb_h == 48);

    struct dgn dgn = { .size_x = 1, .size_y = 1, .size_z = 1 };
    int dummy_renderer = 1;
    ctx->loaded = true;
    ctx->draw_enabled = true;
    ctx->dgn = &dgn;
    ctx->renderer = (struct dungeon_renderer *)&dummy_renderer;
    struct sact_sprite sp = {0};
    sp.plugin = &ctx->plugin;

    // Frame 1: lazily creates persistent FBO, checks status once, invalidates depth.
    dungeon_render(&sp);
    assert(ctx->fbo != 0 && ctx->fbo_complete);
    assert(g_fbo_gen == 1 && g_fbo_check == 1 && g_fbo_attach_tex == 1);
    assert(g_fbo_invalidate == 1 && g_last_inv_att == GL_DEPTH_ATTACHMENT);
    assert(g_render_calls == 1);

    // Frames 2 & 3: steady-state fast path reuses FBO with 0 extra gen/check/attach calls!
    dungeon_render(&sp);
    dungeon_render(&sp);
    assert(g_fbo_gen == 1 && g_fbo_check == 1 && g_fbo_attach_tex == 1);
    assert(g_fbo_invalidate == 3);
    assert(g_render_calls == 3);

    // Resize: updates depth renderbuffer storage to new dimensions & re-validates FBO once.
    ctx->texture.w = 128;
    ctx->texture.h = 96;
    dungeon_render(&sp);
    assert(g_rb_storage == 2 && g_last_rb_w == 128 && g_last_rb_h == 96);
    assert(g_fbo_gen == 1 && g_fbo_check == 2 && g_fbo_attach_tex == 2);
    dungeon_render(&sp);
    assert(g_fbo_check == 2 && g_fbo_attach_tex == 2); // back to fast path!

    // GL context reset: clears FBO without glDeleteFramebuffers, lazily creates fresh FBO on next render.
    dungeon_context_on_gl_reset(ctx);
    assert(ctx->fbo == 0 && !ctx->fbo_complete && g_fbo_del == 0);
    dungeon_render(&sp);
    assert(ctx->fbo != 0 && ctx->fbo_complete);
    assert(g_fbo_gen == 2 && g_fbo_check == 3);

    // Teardown: deletes persistent FBO cleanly.
    ctx->dgn = NULL;
    ctx->renderer = NULL;
    dungeon_context_free(&ctx->plugin);
    assert(g_fbo_del == 1);
    puts("OK");
    return 0;
}
"""
        out_fbo = compile_and_run(
            fbo_harness,
            extra_sources=[*LIBSYS4_CORE],
            extra_flags=["-lz", "-lm"],
            pkgs=("sdl2", "cglm"),
        )
        self.assertEqual(out_fbo.strip(), "OK")

        # Part B: dungeon/renderer.c hoisted shader/VAO/uniform state + conservative frustum culling
        cull_harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx/gl.h"
#include "system4.h"
#include "system4/cg.h"
#include "dungeon/dgn.h"
#include "dungeon/dtx.h"
#include "dungeon/dungeon.h"
#include "dungeon/polyobj.h"
#include "dungeon/renderer.h"
#include "dungeon/skybox.h"
#include "gfx/gfx.h"
#include "sact.h"
#include "sprite.h"
#include "vm.h"

static GLuint g_next_id = 10;
static int g_use_prog_nonzero = 0;
static int g_use_prog_zero = 0;
static int g_vao_bind_nonzero = 0;
static int g_vao_bind_zero = 0;
static int g_tex_bind_nonzero = 0;
static int g_draw_arrays = 0;
static int g_uniform_1i_sampler_calls = 0;

static void reset_counters(void) {
    g_use_prog_nonzero = 0;
    g_use_prog_zero = 0;
    g_vao_bind_nonzero = 0;
    g_vao_bind_zero = 0;
    g_tex_bind_nonzero = 0;
    g_draw_arrays = 0;
    g_uniform_1i_sampler_calls = 0;
}

GL_APICALL void GL_APIENTRY glActiveTexture(GLenum t) { (void)t; }
GL_APICALL void GL_APIENTRY glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = g_next_id++; }
GL_APICALL void GL_APIENTRY glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }
GL_APICALL void GL_APIENTRY glBindTexture(GLenum tt, GLuint t) { (void)tt; if (t != 0) g_tex_bind_nonzero++; }
GL_APICALL void GL_APIENTRY glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum tp, const void *p) {
    (void)t;(void)l;(void)ifmt;(void)w;(void)h;(void)b;(void)fmt;(void)tp;(void)p;
}
GL_APICALL void GL_APIENTRY glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t;(void)p;(void)v; }
GL_APICALL void GL_APIENTRY glGenerateMipmap(GLenum t) { (void)t; }
GL_APICALL void GL_APIENTRY glGenVertexArrays(GLsizei n, GLuint *a) { for (GLsizei i = 0; i < n; i++) a[i] = g_next_id++; }
GL_APICALL void GL_APIENTRY glDeleteVertexArrays(GLsizei n, const GLuint *a) { (void)n; (void)a; }
GL_APICALL void GL_APIENTRY glBindVertexArray(GLuint a) { if (a != 0) g_vao_bind_nonzero++; else g_vao_bind_zero++; }
GL_APICALL void GL_APIENTRY glGenBuffers(GLsizei n, GLuint *b) { for (GLsizei i = 0; i < n; i++) b[i] = g_next_id++; }
GL_APICALL void GL_APIENTRY glDeleteBuffers(GLsizei n, const GLuint *b) { (void)n; (void)b; }
GL_APICALL void GL_APIENTRY glBindBuffer(GLenum t, GLuint b) { (void)t; (void)b; }
GL_APICALL void GL_APIENTRY glBufferData(GLenum t, GLsizeiptr s, const void *d, GLenum u) { (void)t;(void)s;(void)d;(void)u; }
GL_APICALL void GL_APIENTRY glEnableVertexAttribArray(GLuint i) { (void)i; }
GL_APICALL void GL_APIENTRY glVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *p) {
    (void)i;(void)s;(void)t;(void)n;(void)st;(void)p;
}
GL_APICALL void GL_APIENTRY glUseProgram(GLuint p) { if (p != 0) g_use_prog_nonzero++; else g_use_prog_zero++; }
GL_APICALL void GL_APIENTRY glDeleteProgram(GLuint p) { (void)p; }
GL_APICALL GLint GL_APIENTRY glGetUniformLocation(GLuint p, const GLchar *n) {
    (void)p;
    if (n && strcmp(n, "light_texture") == 0) return 101;
    if (n && strcmp(n, "use_lightmap") == 0) return 102;
    return 10;
}
GL_APICALL void GL_APIENTRY glUniform1i(GLint loc, GLint v) {
    (void)v;
    if (loc == 100 || loc == 101)
        g_uniform_1i_sampler_calls++;
}
GL_APICALL void GL_APIENTRY glUniform1f(GLint loc, GLfloat v) { (void)loc; (void)v; }
GL_APICALL void GL_APIENTRY glUniform2f(GLint loc, GLfloat a, GLfloat b) { (void)loc; (void)a; (void)b; }
GL_APICALL void GL_APIENTRY glUniform4f(GLint loc, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { (void)loc;(void)a;(void)b;(void)c;(void)d; }
GL_APICALL void GL_APIENTRY glUniformMatrix4fv(GLint loc, GLsizei c, GLboolean t, const GLfloat *v) { (void)loc;(void)c;(void)t;(void)v; }
GL_APICALL void GL_APIENTRY glDrawArrays(GLenum m, GLint f, GLsizei c) { (void)m; (void)f; (void)c; g_draw_arrays++; }
GL_APICALL void GL_APIENTRY glDrawElements(GLenum m, GLsizei c, GLenum t, const void *i) { (void)m;(void)c;(void)t;(void)i; }
GL_APICALL void GL_APIENTRY glEnable(GLenum c) { (void)c; }
GL_APICALL void GL_APIENTRY glDisable(GLenum c) { (void)c; }
GL_APICALL GLboolean GL_APIENTRY glIsEnabled(GLenum c) { (void)c; return GL_TRUE; }
GL_APICALL void GL_APIENTRY glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { (void)a;(void)b;(void)c;(void)d; }
GL_APICALL void GL_APIENTRY glPolygonOffset(GLfloat a, GLfloat b) { (void)a;(void)b; }
GL_APICALL void GL_APIENTRY glCullFace(GLenum m) { (void)m; }
GL_APICALL void GL_APIENTRY glDepthFunc(GLenum f) { (void)f; }

const char *display_utf0(const char *s) { return s; }
void gfx_load_shader(struct shader *dst, const char *v, const char *f) {
    (void)v; (void)f;
    memset(dst, 0, sizeof(*dst));
    dst->program = g_next_id++;
    dst->world_transform = 1;
    dst->view_transform = 2;
    dst->texture = 100; // sampler uniform location tracked by glUniform1i
    dst->vertex_pos = 0;
    dst->vertex_uv = 1;
}
GLuint gfx_set_framebuffer(GLenum t, Texture *tx, int x, int y, int w, int h) { (void)t;(void)tx;(void)x;(void)y;(void)w;(void)h; return 1; }
void gfx_reset_framebuffer(GLenum t, GLuint fb) { (void)t; (void)fb; }
void gfx_render(struct gfx_render_job *j) { (void)j; }
void gfx_copy_reverse_UD(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {
    (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;
}
struct cg *dtx_create_cg(struct dtx *dtx, enum dtx_texture_type type, int index) {
    (void)dtx;
    if (type == DTX_WALL && index == 0) {
        struct cg *cg = calloc(1, sizeof(*cg));
        cg->metrics.w = 4;
        cg->metrics.h = 4;
        cg->metrics.has_alpha = false;
        cg->pixels = calloc(4 * 4, 4);
        memset(cg->pixels, 0xff, 4 * 4 * 4);
        return cg;
    }
    return NULL;
}
void cg_free(struct cg *cg) { if (cg) { free(cg->pixels); free(cg); } }
struct cg *polyobj_get_texture(struct polyobj *po, int i) { (void)po; (void)i; return NULL; }
struct polyobj_object *polyobj_get_object(struct polyobj *po, int i) { (void)po; (void)i; return NULL; }
void polyobj_object_free(struct polyobj_object *o) { (void)o; }
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { return sp ? &sp->texture : NULL; }
int vm_time(void) { return 100; }

static struct dgn_cell make_wall_cell(int x, int y, int z) {
    struct dgn_cell c;
    memset(&c, 0, sizeof(c));
    c.x = x; c.y = y; c.z = z;
    c.floor = -1; c.ceiling = -1;
    c.north_wall = 0; c.south_wall = 0; c.east_wall = -1; c.west_wall = -1;
    c.north_door = -1; c.south_door = -1; c.east_door = -1; c.west_door = -1;
    c.stairs_texture = -1; c.roof_texture = -1; c.roof_underside_texture = -1;
    c.lightmap_floor = -1; c.lightmap_ceiling = -1;
    c.lightmap_north = -1; c.lightmap_south = -1; c.lightmap_east = -1; c.lightmap_west = -1;
    c.polyobj_index = -1;
    c.pathfinding_cost = -1;
    return c;
}

int main(void) {
    struct dtx dummy_dtx = { .nr_columns = 1 };
    struct dungeon_renderer *r = dungeon_renderer_create(DRAW_DUNGEON_14, 0, &dummy_dtx, NULL, 0, NULL);
    assert(r != NULL);
    // Hoisted sampler uniforms set once during shader load!
    assert(g_uniform_1i_sampler_calls == 2);

    mat4 view = GLM_MAT4_IDENTITY_INIT;
    mat4 proj;
    glm_perspective(glm_rad(60.0f), 4.0f / 3.0f, 0.1f, 100.0f, proj);

    // 1. State hoisting across 4 visible wall cells (8 wall faces total):
    //    dungeon shader bound once for opaque pass + once for skybox + once for transparent pass (=3, not 8+ per face!),
    //    0 sampler glUniform1i calls during render, 1 wall VAO bind (+ 1 skybox VAO bind), 1 wall texture bind (+ 1 skybox cubemap)!
    struct dgn_cell visible[4];
    struct dgn_cell *vis_ptrs[4];
    for (int i = 0; i < 4; i++) {
        visible[i] = make_wall_cell(0, 0, 2 + i); // world z = -4, -6, -8, -10 (in front of camera)
        vis_ptrs[i] = &visible[i];
    }
    reset_counters();
    dungeon_renderer_render(r, vis_ptrs, 4, NULL, view, proj);
    assert(g_draw_arrays == 8); // 4 cells * 2 walls each
    assert(g_use_prog_nonzero == 3 && g_use_prog_zero == 1); // dungeon opaque + skybox + dungeon transparent, 1 final unbind
    assert(g_uniform_1i_sampler_calls == 1); // 1 from skybox_render, 0 from the 8 dungeon wall faces!
    assert(g_vao_bind_nonzero == 2 && g_vao_bind_zero == 2); // 1 wall VAO + 1 skybox VAO (never unbound between the 8 faces!)
    assert(g_tex_bind_nonzero == 2); // 1 wall texture + 1 skybox cubemap (never rebound across the 8 faces!)

    // 2. Cell far behind camera (cell z = -5 -> world z = +10) is culled!
    struct dgn_cell behind = make_wall_cell(0, 0, -5);
    struct dgn_cell *p_behind[1] = { &behind };
    reset_counters();
    dungeon_renderer_render(r, p_behind, 1, NULL, view, proj);
    assert(g_draw_arrays == 0);

    // 3. Cell far off to the right (cell x = 20, z = 3 -> world x = +40, z = -6) is culled!
    struct dgn_cell off_right = make_wall_cell(20, 0, 3);
    struct dgn_cell *p_off_right[1] = { &off_right };
    reset_counters();
    dungeon_renderer_render(r, p_off_right, 1, NULL, view, proj);
    assert(g_draw_arrays == 0);

    // 4. Boundary cell just outside frustum edge (world z = -6, right frustum x ~= 4.62;
    //    cell x = 3 -> world x = 6.0, perpendicular distance < 2.6 radius) is CONSERVATIVELY KEPT!
    struct dgn_cell edge = make_wall_cell(3, 0, 3);
    struct dgn_cell *p_edge[1] = { &edge };
    reset_counters();
    dungeon_renderer_render(r, p_edge, 1, NULL, view, proj);
    assert(g_draw_arrays == 2);

    // 5. Polyobj cell behind camera (polyobj_index >= 0) is NEVER culled!
    struct dgn_cell poly_behind = make_wall_cell(0, 0, -5);
    poly_behind.polyobj_index = 0;
    struct dgn_cell *p_poly[1] = { &poly_behind };
    reset_counters();
    dungeon_renderer_render(r, p_poly, 1, NULL, view, proj);
    assert(g_draw_arrays == 2);

    dungeon_renderer_free(r);
    puts("OK");
    return 0;
}
"""
        out_cull = compile_and_run(
            cull_harness,
            extra_sources=[
                ROOT / "src/dungeon/renderer.c",
                ROOT / "src/dungeon/skybox.c",
                *LIBSYS4_CORE,
            ],
            extra_flags=["-lz", "-lm"],
            pkgs=("sdl2", "cglm"),
        )
        self.assertEqual(out_cull.strip(), "OK")

    def test_n7_upscaler_inplace_params_and_switch_menu_cached_texture(self):
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define USE_GLES 1
#define ALICEHUB_RUNTIME_MENU 1
#define XSYS4_DATA_DIR """ + f'"{ROOT}"' + r"""

#include "gfx/gl.h"
#include <SDL.h>
""" + MOCK_VIDEO_GL_IMPL + r"""

#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
#include "system4/string.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "scene.h"
#include "xsystem4.h"

struct config config = { .view_width = 800, .view_height = 600 };
const char *display_utf0(const char *s) { return s; }
void scene_render(void) {}
void modifier_on_frame(void) {}
void gfx_font_init(void) {}
void audio_update(void) {}
void handle_events(void) {}
int vm_time(void) { return 0; }
void vm_sleep(int ms) { (void)ms; }
void vm_update_fps(void) {}
void dbg_log(const char *log, const char *fmt, ...) { (void)log; (void)fmt; }
bool gfx_set_icon(void) { return true; }
char *gamedir_path(const char *p) { return strdup(p); }
char *savedir_path(const char *p) { return strdup(p); }
int cg_write(struct cg *cg, enum cg_type type, FILE *f) { (void)cg; (void)type; (void)f; return 0; }
char *xsystem4_data_path(const char *p) {
    size_t n = strlen(XSYS4_DATA_DIR) + 1 + strlen(p) + 1;
    char *out = malloc(n);
    snprintf(out, n, "%s/%s", XSYS4_DATA_DIR, p);
    return out;
}
void gfx_draw_init(void) {}
void icon_init(void) {}
void icon_fini(void) {}

static int g_mock_ctx_token = 1;
static int g_mock_win_token = 1;
static SDL_GLContext mock_SDL_GL_GetCurrentContext(void) { return (SDL_GLContext)&g_mock_ctx_token; }
static void mock_SDL_GL_SwapWindow(SDL_Window *w) { (void)w; }
static void mock_SDL_GL_GetDrawableSize(SDL_Window *w, int *dw, int *dh) { (void)w; if (dw) *dw = 800; if (dh) *dh = 600; }
#define SDL_GL_GetCurrentContext mock_SDL_GL_GetCurrentContext
#define SDL_GL_SwapWindow mock_SDL_GL_SwapWindow
#define SDL_GL_GetDrawableSize mock_SDL_GL_GetDrawableSize

#include "shader_cache.c"
#include "video.c"

int main(void) {
    mock_gl_reset_all();
    sdl.w = 800;
    sdl.h = 600;
    sdl.viewport = (SDL_Rect){ 0, 0, 800, 600 };
    sdl.window = (SDL_Window *)&g_mock_win_token;
    sdl.gl.context = (SDL_GLContext)&g_mock_ctx_token;
    sdl.format = SDL_AllocFormat(SDL_PIXELFORMAT_RGBA32);
    gl_initialize();
    main_surface_init(800, 600);
    gfx_initialized = true;

    // 1. Initial upscaler activation compiles FSR shader once.
    mock_gl_reset_counters();
    gfx_set_upscaler_override("fsr", 85, 0, 15, 0, 1, 0, 100, 100);
    assert(reload_upscaler_if_pending() == true);
    assert(upscaler.mode == UPSCALER_FSR);
    assert(upscaler.output.program != 0);
    GLuint fsr_prog = upscaler.output.program;
    assert(g_create_program_calls == 1);
    assert(g_delete_program_calls == 0);
    assert(fabsf(upscaler.strength - 0.85f) < 0.001f);

    // 2. Updating strength/vibrance/gamma/min_scale with SAME mode ("fsr") updates params
    //    in-place with ZERO shader recompilations or deletions!
    mock_gl_reset_counters();
    gfx_set_upscaler_override("fsr", 145, 0, 22, 10, 0, 25, 115, 130);
    assert(reload_upscaler_if_pending() == true);
    assert(upscaler.mode == UPSCALER_FSR);
    assert(upscaler.output.program == fsr_prog);
    assert(g_create_program_calls == 0);
    assert(g_delete_program_calls == 0);
    assert(fabsf(upscaler.strength - 1.45f) < 0.001f);
    assert(fabsf(upscaler.edge_threshold - 0.22f) < 0.001f);
    assert(fabsf(upscaler.softness - 0.10f) < 0.001f);
    assert(fabsf(upscaler.anti_ring - 0.0f) < 0.001f);
    assert(fabsf(upscaler.vibrance - 0.25f) < 0.001f);
    assert(fabsf(upscaler.gamma_val - 1.15f) < 0.001f);
    assert(upscaler.min_scale_pct == 130);

    // 3. Switching mode ("fsr" -> "cas") DOES release old program and compile new program.
    mock_gl_reset_counters();
    gfx_set_upscaler_override("cas", 75, 0, 10, 0, 1, 0, 100, 100);
    assert(reload_upscaler_if_pending() == true);
    assert(upscaler.mode == UPSCALER_CAS);
    assert(upscaler.output.program != 0 && upscaler.output.program != fsr_prog);
    assert(g_delete_program_calls == 1);
    assert(g_create_program_calls == 1);

    // 4. Switching mode to "default" releases upscaler; repeating "default" is a no-op!
    mock_gl_reset_counters();
    gfx_set_upscaler_override("default", -1000, -1000, -1000, -1000, -1000, -1000, -1000, -1000);
    assert(reload_upscaler_if_pending() == true);
    assert(upscaler.mode == UPSCALER_NONE && upscaler.output.program == 0);
    assert(g_delete_program_calls == 1 && g_create_program_calls == 0);
    mock_gl_reset_counters();
    gfx_set_upscaler_override("default", -1000, -1000, -1000, -1000, -1000, -1000, -1000, -1000);
    assert(reload_upscaler_if_pending() == true);
    assert(g_delete_program_calls == 0 && g_create_program_calls == 0);

    // 5. gfx_switch_menu_present() reuses cached switch_menu_tex via glTexSubImage2D!
    SDL_Surface *panel_a = SDL_CreateRGBSurfaceWithFormat(0, 64, 32, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *panel_b = SDL_CreateRGBSurfaceWithFormat(0, 128, 64, 32, SDL_PIXELFORMAT_RGBA32);
    assert(panel_a && panel_b);
    mock_gl_reset_counters();
    for (int i = 0; i < 5; i++)
        assert(gfx_switch_menu_present(NULL, panel_a) == true);
    assert(g_gen_textures_calls == 1);
    assert(g_delete_textures_calls == 0);
    assert(g_tex_image_2d_calls == 1);
    assert(g_tex_sub_image_2d_calls == 4);
    GLuint first_menu_tex = switch_menu_tex.handle;
    assert(first_menu_tex != 0 && switch_menu_tex.w == 64 && switch_menu_tex.h == 32);

    // Dimension change deletes old cached texture once and reallocates at new size.
    mock_gl_reset_counters();
    assert(gfx_switch_menu_present(NULL, panel_b) == true);
    assert(gfx_switch_menu_present(NULL, panel_b) == true);
    assert(g_delete_textures_calls == 1);
    assert(g_gen_textures_calls == 1);
    assert(g_tex_image_2d_calls == 1);
    assert(g_tex_sub_image_2d_calls == 1);
    assert(switch_menu_tex.handle != 0 && switch_menu_tex.handle != first_menu_tex);
    assert(switch_menu_tex.w == 128 && switch_menu_tex.h == 64);

    // Cleanup
    SDL_FreeSurface(panel_a);
    SDL_FreeSurface(panel_b);
    gfx_delete_texture(&switch_menu_tex);
    gfx_delete_texture(&main_surface);
    SDL_FreeFormat(sdl.format);
    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            mock_inc = Path(td) / "mock_inc"
            (mock_inc / "gfx").mkdir(parents=True)
            (mock_inc / "gfx" / "gl.h").write_text(MOCK_VIDEO_GL_H, encoding="utf-8")
            (mock_inc / "GLES2").mkdir(parents=True)
            (mock_inc / "GLES2" / "gl2ext.h").write_text("/* mock */\n", encoding="utf-8")
            out = compile_and_run(
                harness,
                extra_sources=[*LIBSYS4_CORE],
                extra_flags=[*pkg_flags("sdl2", mode="--libs"), "-lz", "-lm"],
                extra_includes=[mock_inc, ROOT.parent / "cmake/switch"],
                pkgs=("sdl2", "cglm"),
            )
            self.assertEqual(out.strip().splitlines()[-1], "OK")


if __name__ == "__main__":
    unittest.main()
