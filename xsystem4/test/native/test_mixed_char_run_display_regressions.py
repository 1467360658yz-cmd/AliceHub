#!/usr/bin/env python3
"""Native C regression tests for char-by-char mixed GBK/Shift-JIS display
resolution across PartsEngine (PARTS_TEXT, multi-op & single-char
PARTS_CONSTRUCTION_PROCESS, and PARTS_MESSAGE_WINDOW).

Covers the Rance 08 / Rance 01 / Rance 03 / Evenicle CMessageTextView pattern
where the backlog renders a full line at once (so CP932 Japanese decodes
cleanly) while the main dialogue box renders one character per part.

Run: python3 xsystem4/test/native/test_mixed_char_run_display_regressions.py
"""

from __future__ import annotations

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LIBSYS4_SRC = ROOT / "subprojects/libsys4/src"
LIBSYS4_INC = ROOT / "subprojects/libsys4/include"

LIBSYS4_SOURCES = [
    LIBSYS4_SRC / "utfsjis.c",
    LIBSYS4_SRC / "string.c",
    LIBSYS4_SRC / "system.c",
    LIBSYS4_SRC / "hashtable.c",
]

STUB_SDL_H = r"""
#ifndef TEST_STUB_SDL_H
#define TEST_STUB_SDL_H
#include <stdint.h>
#include <stdbool.h>
typedef uint32_t Uint32;
typedef uint16_t Uint16;
typedef uint8_t Uint8;
typedef int32_t Sint32;
typedef struct SDL_Color { uint8_t r, g, b, a; } SDL_Color;
typedef struct SDL_FPoint { float x, y; } SDL_FPoint;
typedef struct SDL_Point { int x, y; } SDL_Point;
typedef struct SDL_Rect { int x, y, w, h; } SDL_Rect;
typedef void SDL_Window;
typedef void *SDL_GLContext;
typedef struct SDL_PixelFormat { uint32_t format; } SDL_PixelFormat;
typedef struct SDL_Surface { int w, h; void *pixels; } SDL_Surface;
#endif
"""

STUB_GLEW_H = r"""
#ifndef TEST_STUB_GLEW_H
#define TEST_STUB_GLEW_H
#include <stdint.h>
#include <stddef.h>
typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef int GLint;
typedef int GLsizei;
typedef unsigned int GLuint;
typedef float GLfloat;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;
#define GL_TRUE 1
#define GL_FALSE 0
#define GL_FLOAT 0x1406
#define GL_UNSIGNED_SHORT 0x1403
#define GL_UNSIGNED_INT 0x1405
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_FAN 0x0006
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE1 0x84C1
#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_BLEND 0x0BE2
#define GL_FUNC_ADD 0x8006
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_COLOR 0x0306
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_COLOR 0x0300
#define GL_RGBA 0x1908
#define GL_RGB 0x1907
#define GL_LINEAR 0x2601
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_NEAREST 0x2600
#define GL_SCISSOR_TEST 0x0C11
#define GL_NO_ERROR 0
static inline void glEnable(GLenum c) { (void)c; }
static inline void glDisable(GLenum c) { (void)c; }
static inline void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { (void)a; (void)b; (void)c; (void)d; }
static inline void glBlendEquationSeparate(GLenum a, GLenum b) { (void)a; (void)b; }
static inline void glActiveTexture(GLenum t) { (void)t; }
static inline void glBindTexture(GLenum t, GLuint id) { (void)t; (void)id; }
static inline void glBindVertexArray(GLuint v) { (void)v; }
static inline void glBindBuffer(GLenum t, GLuint b) { (void)t; (void)b; }
static inline void glBufferData(GLenum t, GLsizeiptr s, const void *d, GLenum u) { (void)t; (void)s; (void)d; (void)u; }
static inline void glBufferSubData(GLenum t, GLintptr o, GLsizeiptr s, const void *d) { (void)t; (void)o; (void)s; (void)d; }
static inline void glGenBuffers(GLsizei n, GLuint *b) { for (int i = 0; i < n; i++) b[i] = (GLuint)(i + 1); }
static inline void glGenVertexArrays(GLsizei n, GLuint *v) { for (int i = 0; i < n; i++) v[i] = (GLuint)(i + 1); }
static inline void glEnableVertexAttribArray(GLuint i) { (void)i; }
static inline void glDisableVertexAttribArray(GLuint i) { (void)i; }
static inline void glVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *p) { (void)i; (void)s; (void)t; (void)n; (void)st; (void)p; }
static inline void glUseProgram(GLuint p) { (void)p; }
static inline GLint glGetUniformLocation(GLuint p, const char *n) { (void)p; (void)n; return 0; }
static inline void glUniform1i(GLint l, GLint v) { (void)l; (void)v; }
static inline void glUniform1f(GLint l, GLfloat v) { (void)l; (void)v; }
static inline void glUniform1fv(GLint l, GLsizei c, const GLfloat *v) { (void)l; (void)c; (void)v; }
static inline void glUniform2fv(GLint l, GLsizei c, const GLfloat *v) { (void)l; (void)c; (void)v; }
static inline void glUniform3fv(GLint l, GLsizei c, const GLfloat *v) { (void)l; (void)c; (void)v; }
static inline void glUniform4fv(GLint l, GLsizei c, const GLfloat *v) { (void)l; (void)c; (void)v; }
static inline void glUniformMatrix4fv(GLint l, GLsizei c, GLboolean t, const GLfloat *v) { (void)l; (void)c; (void)t; (void)v; }
static inline void glDrawElements(GLenum m, GLsizei c, GLenum t, const void *i) { (void)m; (void)c; (void)t; (void)i; }
static inline void glDrawElementsInstanced(GLenum m, GLsizei c, GLenum t, const void *i, GLsizei n) { (void)m; (void)c; (void)t; (void)i; (void)n; }
static inline void glDrawArrays(GLenum m, GLint f, GLsizei c) { (void)m; (void)f; (void)c; }
static inline void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x; (void)y; (void)w; (void)h; }
static inline void glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t; (void)p; (void)v; }
static inline void glGetIntegerv(GLenum p, GLint *d) { (void)p; if (d) *d = 0; }
#endif
"""

STUB_CGLM_TYPES_H = r"""
#ifndef TEST_STUB_CGLM_TYPES_H
#define TEST_STUB_CGLM_TYPES_H
typedef float vec2[2];
typedef float vec3[3];
typedef float vec4[4];
typedef vec3 mat3[3];
typedef vec4 mat4[4];
typedef vec4 mat3x4[3];
#define GLM_MAT4_IDENTITY_INIT {{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}}
#define GLM_VEC3_ZERO_INIT {0,0,0}
#endif
"""

STUB_CGLM_H = r"""
#ifndef TEST_STUB_CGLM_H
#define TEST_STUB_CGLM_H
#include <string.h>
#include <math.h>
#include "cglm/types.h"
static inline void glm_mat4_identity(mat4 m) {
    memset(m, 0, sizeof(mat4));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1.0f;
}
static inline void glm_mat4_copy(mat4 src, mat4 dst) { memcpy(dst, src, sizeof(mat4)); }
static inline void glm_mat4_mul(mat4 m1, mat4 m2, mat4 dst) {
    mat4 r;
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++)
            r[c][row] = m1[0][row]*m2[c][0] + m1[1][row]*m2[c][1] + m1[2][row]*m2[c][2] + m1[3][row]*m2[c][3];
    memcpy(dst, r, sizeof(mat4));
}
#define glm_mul glm_mat4_mul
static inline void glm_translate(mat4 m, vec3 v) {
    for (int i = 0; i < 4; i++)
        m[3][i] += m[0][i]*v[0] + m[1][i]*v[1] + m[2][i]*v[2];
}
static inline void glm_scale(mat4 m, vec3 v) {
    for (int i = 0; i < 4; i++) {
        m[0][i] *= v[0];
        m[1][i] *= v[1];
        m[2][i] *= v[2];
    }
}
static inline void glm_rotate_x(mat4 m, float a, mat4 dst) {
    (void)a;
    if (m != dst) memcpy(dst, m, sizeof(mat4));
}
static inline void glm_rotate_y(mat4 m, float a, mat4 dst) {
    (void)a;
    if (m != dst) memcpy(dst, m, sizeof(mat4));
}
static inline void glm_rotate_z(mat4 m, float a, mat4 dst) {
    (void)a;
    if (m != dst) memcpy(dst, m, sizeof(mat4));
}
static inline float glm_rad(float deg) { return deg * 0.0174532925f; }
static inline void glm_vec2_copy(vec2 a, vec2 d) { d[0]=a[0]; d[1]=a[1]; }
static inline void glm_vec3_copy(vec3 a, vec3 d) { d[0]=a[0]; d[1]=a[1]; d[2]=a[2]; }
static inline void glm_vec4_copy(vec4 a, vec4 d) { d[0]=a[0]; d[1]=a[1]; d[2]=a[2]; d[3]=a[3]; }
static inline void glm_vec3_add(vec3 a, vec3 b, vec3 d) { d[0]=a[0]+b[0]; d[1]=a[1]+b[1]; d[2]=a[2]+b[2]; }
static inline void glm_vec3_mul(vec3 a, vec3 b, vec3 d) { d[0]=a[0]*b[0]; d[1]=a[1]*b[1]; d[2]=a[2]*b[2]; }
static inline void glm_mat4_inv(mat4 m, mat4 dst) {
    (void)m;
    glm_mat4_identity(dst);
}
static inline void glm_mat4_mulv(mat4 m, vec4 v, vec4 dst) {
    vec4 r;
    for (int row = 0; row < 4; row++)
        r[row] = m[0][row]*v[0] + m[1][row]*v[1] + m[2][row]*v[2] + m[3][row]*v[3];
    memcpy(dst, r, sizeof(vec4));
}
#endif
"""


def find_cc() -> str:
    for candidate in ("gcc", "cc", "clang"):
        found = shutil.which(candidate)
        if found:
            return found
    raise RuntimeError("No C compiler found in PATH")


def compile_and_run_with_stubs(source: str, extra_sources: list[Path] | None = None) -> str:
    cc = find_cc()
    with tempfile.TemporaryDirectory(prefix="xsystem4_mixed_run_") as td:
        tmp = Path(td)
        stubs = tmp / "stubs"
        (stubs / "GL").mkdir(parents=True)
        (stubs / "cglm").mkdir(parents=True)
        (stubs / "SDL.h").write_text(STUB_SDL_H, encoding="utf-8")
        (stubs / "GL/glew.h").write_text(STUB_GLEW_H, encoding="utf-8")
        (stubs / "cglm/types.h").write_text(STUB_CGLM_TYPES_H, encoding="utf-8")
        (stubs / "cglm/cglm.h").write_text(STUB_CGLM_H, encoding="utf-8")

        src_file = tmp / "harness.c"
        src_file.write_text(source, encoding="utf-8")
        exe = tmp / ("harness.exe" if os.name == "nt" else "harness")

        cmd = [
            cc,
            "-std=gnu11",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Wno-unused-function",
            "-Wno-unused-parameter",
            "-Wno-sign-compare",
            f"-I{stubs}",
            f"-I{ROOT / 'include'}",
            f"-I{ROOT / 'src'}",
            f"-I{ROOT / 'src/parts'}",
            f"-I{LIBSYS4_INC}",
            str(src_file),
            *[str(p) for p in (extra_sources or [])],
            "-lm",
            "-o",
            str(exe),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise AssertionError(
                f"Compile failed ({res.returncode}):\nCMD: {' '.join(cmd)}\nSTDERR:\n{res.stderr}"
            )
        run = subprocess.run([str(exe)], capture_output=True, text=True)
        if run.returncode != 0:
            raise AssertionError(
                f"Harness failed ({run.returncode}):\nSTDOUT:\n{run.stdout}\nSTDERR:\n{run.stderr}"
            )
        return run.stdout


FULL_HARNESS = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cglm/cglm.h>
#include "system4.h"
#include "system4/ain.h"
#include "system4/cg.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/font.h"
#include "asset_manager.h"
#include "scene.h"
#include "vm.h"
#include "vm/page.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts_internal.h"

struct config config = {
    .view_width = 1024,
    .view_height = 768,
    .text_x_scale = 1.0f,
};
struct ain *ain = NULL;
struct sdl_private sdl = {0};
bool game_evenicle_rance_cn = false;
bool game_rance03_mg = false;
bool game_okusama = false;
bool parts_v2 = false;
bool parts_hierarchical_matrix = true;
bool parts_multi_controller = false;
bool parts_frame_did_heavy_load = false;
bool gfx_text_advance_edges = false;
bool scene_is_dirty = false;
bool parts_message_window_show = true;

static struct parts_context g_ctx = {
    .list = TAILQ_HEAD_INITIALIZER(g_ctx.list),
    .dirty = TAILQ_HEAD_INITIALIZER(g_ctx.dirty),
    .scrollbars = TAILQ_HEAD_INITIALIZER(g_ctx.scrollbars),
};
struct parts_context *parts_current = &g_ctx;

// Track drawn strings for cproc verification
static char g_cproc_drawn_buf[4096];
static size_t g_cproc_drawn_len = 0;
static void reset_cproc_drawn(void) { g_cproc_drawn_buf[0] = '\0'; g_cproc_drawn_len = 0; }

static GLuint g_next_tex = 1;

void gfx_register_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
void gfx_unregister_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
bool gfx_remap_texture(Texture *t) { return t && t->handle != 0; }
void gfx_delete_texture(Texture *t) { if (t) memset(t, 0, sizeof(*t)); }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) {
    (void)c;
    t->handle = g_next_tex++;
    t->w = w;
    t->h = h;
    t->opaque = false;
}
void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color c) {
    (void)c;
    t->handle = g_next_tex++;
    t->w = w;
    t->h = h;
    t->opaque = true;
}
void gfx_init_texture_blank(Texture *t, int w, int h) {
    gfx_init_texture_rgba(t, w, h, (SDL_Color){0, 0, 0, 0});
}
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) { (void)t; (void)cg; }
void gfx_load_shader(struct shader *s, const char *v, const char *f) { (void)s; (void)v; (void)f; }
GLuint gfx_load_inline_shader(const char *l, const char *v, const char *f, const char *const *a, int n) {
    (void)l; (void)v; (void)f; (void)a; (void)n; return 0;
}
void gfx_set_draw_clip(const Rectangle *clip) { (void)clip; }
void gfx_prepare_job(struct gfx_render_job *j) { (void)j; }
void gfx_run_job(struct gfx_render_job *j) { (void)j; }
void gfx_draw_quad(struct gfx_render_job *j) { (void)j; }
void gfx_render_texture(Texture *t, Rectangle *r) { (void)t; (void)r; }
void gfx_set_projection(mat4 m) { (void)m; }
void gfx_begin_draw_target(Texture *t) { (void)t; }
void gfx_end_draw_target(void) {}
Texture *gfx_main_surface(void) { return NULL; }
void gfx_fill(Texture *dst, int x, int y, int w, int h, int r, int g, int b) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b;
}
void gfx_fill_with_alpha(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_fill_alpha_color(Texture *dst, int x, int y, int w, int h, int r, int g, int b, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)r; (void)g; (void)b; (void)a;
}
void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *pixels) {
    (void)pixels;
    gfx_init_texture_rgba(t, w, h, (SDL_Color){0,0,0,0});
}
void gfx_blend_da_daxsa(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch_blend_straight_alpha(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_fill_amap(Texture *dst, int x, int y, int w, int h, int a) {
    (void)dst; (void)x; (void)y; (void)w; (void)h; (void)a;
}
void gfx_fill_amap_over_border(Texture *dst, int x, int y, int w, int h, int a, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)a;(void)b; }
void gfx_fill_amap_under_border(Texture *dst, int x, int y, int w, int h, int a, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)a;(void)b; }
void gfx_fill_amap_gradation_ud(Texture *dst, int x, int y, int w, int h, int up, int down) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)up;(void)down; }
void gfx_fill_add(Texture *dst, int x, int y, int w, int h, int r, int g, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_fill_multiply(Texture *dst, int x, int y, int w, int h, int r, int g, int b) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b; }
void gfx_draw_line(Texture *dst, int x0, int y0, int x1, int y1, int r, int g, int b) { (void)dst;(void)x0;(void)y0;(void)x1;(void)y1;(void)r;(void)g;(void)b; }
void gfx_draw_line_to_amap(Texture *dst, int x0, int y0, int x1, int y1, int a) { (void)dst;(void)x0;(void)y0;(void)x1;(void)y1;(void)a; }
void gfx_draw_shape_mask(Texture *dst, int x, int y, int w, int h, const uint8_t *cov, SDL_Color col, int mode) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)cov;(void)col;(void)mode; }
void gfx_copy(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_with_alpha_map(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_with_alpha_map(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_blend_amap(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_blend_alpha(Texture *dst, int dx, int dy, int dw, int dh, Texture *src, int sx, int sy, int sw, int sh) { (void)dst;(void)dx;(void)dy;(void)dw;(void)dh;(void)src;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_blend_amap(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_blend_alpha(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_grayscale(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_color_reverse(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_width_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)blur; }
void gfx_copy_height_blur(Texture *dst, int dx, int dy, Texture *src, int sx, int sy, int w, int h, int blur) { (void)dst;(void)dx;(void)dy;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)blur; }
void gfx_blur_rgb_to_fresh(Texture *dst, Texture *src, int blur, bool vert) { (void)dst;(void)src;(void)blur;(void)vert; }
void gfx_copy_rot_zoom_amap(Texture *dst, Texture *src, int sx, int sy, int w, int h, float angle, float mag) { (void)dst;(void)src;(void)sx;(void)sy;(void)w;(void)h;(void)angle;(void)mag; }
void gfx_fill_gradation_ud(Texture *dst, int x, int y, int w, int h, int r1, int g1, int b1, int r2, int g2, int b2) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)r1;(void)g1;(void)b1;(void)r2;(void)g2;(void)b2; }
void gfx_mul_amap_gradation_ud(Texture *dst, int x, int y, int w, int h, int a1, int a2) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)a1;(void)a2; }
void gfx_mul_amap_gradation_lr(Texture *dst, int x, int y, int w, int h, int a1, int a2) { (void)dst;(void)x;(void)y;(void)w;(void)h;(void)a1;(void)a2; }

bool asset_exists_by_name(enum asset_type type, const char *name, int *no) { (void)type;(void)name;(void)no; return false; }
struct cg *asset_cg_load_by_name(const char *name, int *no) { (void)name;(void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
void *file_read(const char *path, size_t *len) { (void)path; if (len) *len = 0; return NULL; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
const char *display_utf0(const char *s) { return s ? s : ""; }

int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_get_line_spacing_pct(void) { return 100; }
float gfx_scale_line_pitch(float pitch) { return pitch; }
int gfx_overflow_guard_enabled(void) { return 1; }

float gfx_size_char(struct text_style *ts, const char *ch) {
    return (ch && (unsigned char)ch[0] < 0x80) ? (ts->size * 0.5f) : ts->size;
}
float gfx_size_text(struct text_style *ts, const char *text) {
    float total = 0.0f;
    while (text && *text) {
        char buf[3] = { text[0], 0, 0 };
        int len = 1;
        if (SJIS_2BYTE(text[0]) && text[1]) { buf[1] = text[1]; len = 2; }
        total += gfx_size_char(ts, buf);
        text += len;
    }
    return total;
}
float gfx_render_text_edge_only(Texture *t, float x, int y, char *ch, struct text_style *ts) {
    (void)t; (void)x; (void)y;
    return gfx_size_char(ts, ch) + ts->font_spacing;
}
float gfx_render_text_core_only(Texture *t, float x, int y, char *ch, struct text_style *ts) {
    (void)t; (void)x; (void)y;
    return gfx_size_char(ts, ch) + ts->font_spacing;
}
float gfx_render_text_mode(Texture *dst, float x, int y, char *msg, struct text_style *ts, enum text_render_mode mode) {
    (void)dst; (void)x; (void)y; (void)mode;
    if (msg) {
        size_t len = strlen(msg);
        if (g_cproc_drawn_len + len < sizeof(g_cproc_drawn_buf) - 1) {
            memcpy(g_cproc_drawn_buf + g_cproc_drawn_len, msg, len);
            g_cproc_drawn_len += len;
            g_cproc_drawn_buf[g_cproc_drawn_len] = '\0';
        }
    }
    return gfx_size_text(ts, msg);
}

void gfx_fill_rects_batch(Texture *dst, enum gfx_fill_rect_mode mode,
        const struct gfx_fill_rect *rects, int count) { (void)dst;(void)mode;(void)rects;(void)count; }
void parts_common_free_alpha_mask(struct parts_common *c) {
    if (c) { free(c->alpha_mask); c->alpha_mask = NULL; c->alpha_w = c->alpha_h = 0; }
}
void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) {
    c->w = w; c->h = h;
    int m = p ? p->origin_mode : 1;
    switch (m) {
    case 2: c->origin_offset = (Point){ -w / 2, 0 }; break;
    case 3: c->origin_offset = (Point){ -w, 0 }; break;
    case 4: c->origin_offset = (Point){ 0, -h / 2 }; break;
    case 5: c->origin_offset = (Point){ -w / 2, -h / 2 }; break;
    case 6: c->origin_offset = (Point){ -w, -h / 2 }; break;
    case 7: c->origin_offset = (Point){ 0, -h }; break;
    case 8: c->origin_offset = (Point){ -w / 2, -h }; break;
    case 9: c->origin_offset = (Point){ -w, -h }; break;
    default: c->origin_offset = (Point){ 0, 0 }; break;
    }
}
void parts_component_dirty(struct parts *p) { (void)p; }
struct parts *parts_try_get(int no) {
    struct parts *p;
    PARTS_LIST_FOREACH(p) {
        if (p->no == no) return p;
    }
    return NULL;
}
struct parts *parts_get(int no) { return parts_try_get(no); }
struct parts_text *parts_get_text(struct parts *p, int s) { return &p->states[s].text; }
struct parts_construction_process *parts_get_construction_process(struct parts *p, int s) { return &p->states[s].cproc; }
struct parts_state *parts_display_state(struct parts *p) { return &p->states[p->state]; }
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h) { (void)p;(void)c;(void)x;(void)y;(void)w;(void)h; }
bool parts_is_visible(struct parts *p) { return p && p->global.show && p->global.alpha > 0; }
void parts_world_matrix(struct parts *p, mat4 out) {
    glm_mat4_identity(out);
    if (p->parent) {
        parts_world_matrix(p->parent, out);
    }
    glm_translate(out, (vec3){ p->local.pos.x, p->local.pos.y, 0.0f });
    glm_scale(out, (vec3){ p->local.scale.x, p->local.scale.y, 1.0f });
}
void parts_text_box_set_display(struct parts *p, const char *s) { (void)p; (void)s; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
void parts_state_reset(struct parts_state *s, enum parts_type t) { memset(s, 0, sizeof(*s)); s->type = t; }
int parts_get_modifier_scrollbar_scale(void) { return 100; }
int parts_scrollbar_range(struct parts_scrollbar *s) { (void)s; return 0; }
int parts_scrollbar_skin_state(struct parts_scrollbar *s, int piece) { (void)s; (void)piece; return 0; }
void parts_scrollbar_rects(struct parts *parts, Rectangle rects[4]) { (void)parts; memset(rects, 0, sizeof(Rectangle)*4); }
void parts_flat_build_layer_matrix(const struct flat_key_data_graphic *k, vec2 p, bool r, bool s, bool o, bool rl, bool rt, mat4 out) { (void)k;(void)p;(void)r;(void)s;(void)o;(void)rl;(void)rt; glm_mat4_identity(out); }
void parts_flat_build_emitter_base_matrix(const struct flat_emitter *e, const struct flat_key_stack *s, mat4 out) { (void)e;(void)s; glm_mat4_identity(out); }
void parts_flat_emitter_resolve_layer(const struct flat_emitter *e, const struct flat_key_data_graphic *k, float pa, float la, struct flat_emitter_layer_effective *out) { (void)e;(void)k;(void)pa;(void)la; memset(out, 0, sizeof(*out)); }
unsigned parts_flat_key_count(const struct flat_timeline *tl, int f) { (void)tl;(void)f; return 0; }
const struct flat_key_data_graphic *parts_flat_key(const struct flat_timeline *tl, int f, unsigned i) { (void)tl;(void)f;(void)i; return NULL; }
void parts_flat_foreach_emitter_particle(struct parts_flat *f, int idx, const struct flat_timeline *tl, unsigned inst, int bf, int age, int fc, flat_emitter_particle_fn fn, void *ud) { (void)f;(void)idx;(void)tl;(void)inst;(void)bf;(void)age;(void)fc;(void)fn;(void)ud; }
int parts_flat_stop_motion_get_cg_lib(struct parts_flat *f, int idx, int loc) { (void)f;(void)idx;(void)loc; return -1; }
bool parts_flat_emitter_get_align_offset(struct parts_flat *f, int idx, vec2 out) { (void)f;(void)idx; out[0]=out[1]=0; return false; }
int parts_flat_find_library(struct flat *fl, const char *name) { (void)fl;(void)name; return -1; }
void parts_flat_clear_emitter_births(struct flat_layer_state *s) { (void)s; }
void parts_panel_free(struct parts *p) { (void)p; }
void parts_scrollbar_free(struct parts *p) { (void)p; }
void parts_widget_free(struct parts *p) { (void)p; }
struct RE_plugin *RE_get_plugin(int p) { (void)p; return NULL; }
int PE_GetPartsFlatCurrentFrameNumber(int no, int state) { (void)no;(void)state; return 0; }
bool PE_BackPartsFlatBeginFrame(int no, int state) { (void)no;(void)state; return false; }
bool PE_StepPartsFlatFinalFrame(int no, int state) { (void)no;(void)state; return false; }
bool msgskip_get_flag(int msgnum) { (void)msgnum; return false; }
bool msgskip_get_adv_flag(const char *adv_name, int version, int step) { (void)adv_name;(void)version;(void)step; return false; }
int ain_get_function(struct ain *a, char *name) { (void)a;(void)name; return -1; }
struct page *alloc_page(enum page_type type, int type_index, int nr_vars) { (void)type;(void)type_index;(void)nr_vars; return NULL; }
int heap_alloc_page(struct page *p) { (void)p; return 0; }
struct page *heap_get_page(int index) { (void)index; return NULL; }
void heap_unref(int slot) { (void)slot; }
void vm_call(int fno, int struct_page) { (void)fno;(void)struct_page; }
static union vm_value g_stack_buf[16];
union vm_value *stack = g_stack_buf;
int32_t stack_ptr = 0;
union vm_value stack_pop(void) { return (union vm_value){0}; }
struct sact_sprite *sact_try_get_sprite(int no) { (void)no; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
void RE_render_plugin_to_sprite(int p, int s) { (void)p; (void)s; }
void parts_cg_set_by_index_stub(void) {}
bool parts_cg_set(struct parts *p, struct parts_cg *cg, struct string *name) { (void)p;(void)cg;(void)name; return false; }
bool parts_flat_load(struct parts *p, struct parts_flat *f, struct string *name) { (void)p;(void)f;(void)name; return false; }
bool parts_animation_set_cg(struct parts *p, struct parts_animation *a, struct string *name, int s, int n, int t) { (void)p;(void)a;(void)name;(void)s;(void)n;(void)t; return false; }
bool parts_state_update(struct parts_state *s, int t) { (void)s;(void)t; return false; }
void parts_message_window_free_stub(void) {}

#include "parts/text.c"
#include "parts/construction.c"
#include "parts/render.c"
#include "parts/message_window.c"

static void register_ops(void) {
    static const struct parts_mixed_display_ops ops = {
        .uses_mixed = parts_uses_mixed_display_text,
        .prepare_display = parts_prepare_display_text,
        .set_text_display = parts_text_set_display_override,
        .set_cproc_display = parts_cproc_set_single_char_display,
    };
    parts_register_mixed_display_ops(&ops);
}

static struct parts *alloc_base_part(int no, float x, float y, int z, enum parts_type type) {
    struct parts *p = calloc(1, sizeof(*p));
    p->no = no;
    p->sp.z = z;
    p->origin_mode = 1;
    p->local.pos = (SDL_FPoint){ x, y };
    p->local.scale.x = 1.0f;
    p->local.scale.y = 1.0f;
    p->local.show = true;
    p->local.alpha = 255;
    p->global = p->local;
    p->global.multiply_color = (SDL_Color){ 255, 255, 255, 255 };
    p->states[0].type = type;
    if (type == PARTS_TEXT) {
        p->states[0].text.ts.size = 24.0f;
        p->states[0].text.ts.scale_x = 1.0f;
        p->states[0].text.ts.space_scale_x = 1.0f;
        p->states[0].text.ts.color = (SDL_Color){ 255, 255, 255, 255 };
    } else if (type == PARTS_CONSTRUCTION_PROCESS) {
        TAILQ_INIT(&p->states[0].cproc.ops);
    }
    TAILQ_INSERT_TAIL(&parts_list, p, parts_list_entry);
    return p;
}

static void clear_all_parts(void) {
    while (!TAILQ_EMPTY(&parts_list)) {
        struct parts *p = TAILQ_FIRST(&parts_list);
        TAILQ_REMOVE(&parts_list, p, parts_list_entry);
        if (p->states[0].type == PARTS_TEXT)
            parts_text_free(&p->states[0].text);
        else if (p->states[0].type == PARTS_CONSTRUCTION_PROCESS)
            parts_clear_construction_process(&p->states[0].cproc);
        free(p);
    }
    parts_engine_dirty();
}

static void collect_displayed_utf8(struct parts **arr, int n, char *out, size_t cap) {
    char gbk_buf[2048];
    size_t pos = 0;
    for (int i = 0; i < n; i++) {
        struct parts_state *st = &arr[i]->states[0];
        if (st->type == PARTS_TEXT) {
            assert(st->text.nr_lines == 1 && st->text.lines[0].nr_chars >= 1);
            for (int c = 0; c < st->text.lines[0].nr_chars; c++) {
                const char *d = st->text.lines[0].chars[c].display_ch;
                size_t l = strlen(d);
                memcpy(gbk_buf + pos, d, l);
                pos += l;
            }
        } else if (st->type == PARTS_CONSTRUCTION_PROCESS) {
            const char *d = st->cproc.single_char_display;
            size_t l = strlen(d);
            memcpy(gbk_buf + pos, d, l);
            pos += l;
        }
    }
    gbk_buf[pos] = '\0';
    char *utf8 = cjk2utf_strict(gbk_buf, true, NULL);
    assert(utf8 != NULL);
    assert(strlen(utf8) < cap);
    strcpy(out, utf8);
    free(utf8);
}

static void collect_raw_bytes(struct parts **arr, int n, char *out, size_t cap) {
    size_t pos = 0;
    for (int i = 0; i < n; i++) {
        struct string *s = parts_text_get(&arr[i]->states[0].text);
        assert(pos + (size_t)s->size < cap);
        memcpy(out + pos, s->text, (size_t)s->size);
        pos += (size_t)s->size;
        free_string(s);
    }
    out[pos] = '\0';
}

static int add_char_by_char_text_line(int base_no, float start_x, float y, int z,
        const char *encoded, bool skip_fullwidth_space, struct parts **out_parts) {
    int count = 0;
    float x = start_x;
    const char *p = encoded;
    while (*p) {
        char ch[3] = { p[0], 0, 0 };
        int len = 1;
        if (SJIS_2BYTE(p[0]) && p[1]) { ch[1] = p[1]; len = 2; }
        p += len;
        if (skip_fullwidth_space && len == 2 && (unsigned char)ch[0] == 0x81 && (unsigned char)ch[1] == 0x40) {
            x += 24.0f; // script omits space part and advances cursor by 1em
            continue;
        }
        struct parts *part = alloc_base_part(base_no + count, x, y, z, PARTS_TEXT);
        struct string *s = make_string(ch, len);
        assert(PE_SetText(part->no, s, 1));
        free_string(s);
        out_parts[count++] = part;
        x += (len == 2) ? 24.0f : 12.0f;
    }
    return count;
}

static void test_rance08_dialogue_char_by_char_parts_text(void) {
    clear_all_parts();
    // 1. GBK nameplate "兰斯" sitting above dialogue box (must stay GBK)
    char *name_gbk = utf2cjk("兰斯", 0, true);
    struct parts *nameplate = alloc_base_part(1, 200.0f, 540.0f, 10, PARTS_TEXT);
    struct string *ns = cstr_to_string(name_gbk);
    assert(PE_SetText(nameplate->no, ns, 1));
    free_string(ns);

    // 2. Two-line CP932 dialogue (exact screenshot structure: quotes, prolonged mark,
    //    ellipsis, kanji + '！' (0x81 0x49 = GBK '両'), fullwidth space, hiragana, closing quote)
    const char *line1_utf8 = "「ワールズにやワールズに……";
    const char *line2_utf8 = "大変だ！　まじで！」";
    char *line1_sjis = utf2cjk(line1_utf8, 0, false);
    char *line2_sjis = utf2cjk(line2_utf8, 0, false);

    struct parts *l1[64], *l2[64];
    int n1 = add_char_by_char_text_line(100, 220.0f, 600.0f, 10, line1_sjis, false, l1);
    // Hanging indent on line 2 (indented by 1 char width = 24px, y gap = 8px)
    int n2 = add_char_by_char_text_line(200, 244.0f, 632.0f, 10, line2_sjis, false, l2);

    // Before render: single-char parts only converted unambiguous punct (「, ー, …, 　, 」),
    // leaving '！' (0x81 0x49) and kana/kanji unconverted — exact bug symptom!
    parts_render_text(l1[0], &l1[0]->states[0].text, NULL);

    char got1[512], got2[512], raw1[512], raw2[512];
    collect_displayed_utf8(l1, n1, got1, sizeof(got1));
    collect_displayed_utf8(l2, n2, got2, sizeof(got2));
    assert(strcmp(got1, line1_utf8) == 0);
    assert(strcmp(got2, line2_utf8) == 0);

    // Canonical raw bytes stored in each part MUST remain untouched CP932!
    collect_raw_bytes(l1, n1, raw1, sizeof(raw1));
    collect_raw_bytes(l2, n2, raw2, sizeof(raw2));
    assert(strcmp(raw1, line1_sjis) == 0);
    assert(strcmp(raw2, line2_sjis) == 0);

    // Nameplate must remain clean GBK "兰斯"
    char got_name[64];
    collect_displayed_utf8(&nameplate, 1, got_name, sizeof(got_name));
    assert(strcmp(got_name, "兰斯") == 0);

    // Now test the variant where fullwidth space '　' has NO part (just a 1-em pixel gap)
    // and line 2's first half has ONLY kanji + '！' (no kana before the space gap)!
    clear_all_parts();
    const char *line2_kanji_gap_utf8 = "非常事態！　まじで！」";
    char *line2_kanji_gap_sjis = utf2cjk(line2_kanji_gap_utf8, 0, false);
    n1 = add_char_by_char_text_line(100, 220.0f, 600.0f, 10, line1_sjis, false, l1);
    n2 = add_char_by_char_text_line(200, 244.0f, 632.0f, 10, line2_kanji_gap_sjis, true, l2);
    parts_render_text(l1[0], &l1[0]->states[0].text, NULL);
    collect_displayed_utf8(l1, n1, got1, sizeof(got1));
    collect_displayed_utf8(l2, n2, got2, sizeof(got2));
    assert(strcmp(got1, line1_utf8) == 0);
    assert(strcmp(got2, "非常事態！まじで！」") == 0);

    // Per-character wrapper parent hierarchy (each glyph part at local (0,0) under its own wrapper parent)
    clear_all_parts();
    const char *wrap_utf8 = "「ワールズにや！」";
    char *wrap_sjis = utf2cjk(wrap_utf8, 0, false);
    struct parts *w_chars[32] = {0};
    int nw = 0;
    float wx = 180.0f;
    for (const char *p = wrap_sjis; *p; p += 2) {
        struct parts *wrapper = alloc_base_part(900 + nw, wx, 610.0f, 10, PARTS_UNINITIALIZED);
        struct parts *glyph = alloc_base_part(950 + nw, 0.0f, 0.0f, 10, PARTS_TEXT);
        glyph->parent = wrapper;
        struct string *s = make_string(p, 2);
        assert(PE_SetText(glyph->no, s, 1));
        free_string(s);
        w_chars[nw++] = glyph;
        wx += 24.0f;
    }
    parts_render_text(w_chars[0], &w_chars[0]->states[0].text, NULL);
    collect_displayed_utf8(w_chars, nw, got1, sizeof(got1));
    assert(strcmp(got1, wrap_utf8) == 0);
    free(wrap_sjis);

    free(line2_kanji_gap_sjis);
    free(line1_sjis);
    free(line2_sjis);
    free(name_gbk);
}

static void test_typewriter_retroactive_flip_and_gbk_protection_and_rollback(void) {
    clear_all_parts();
    // Narration starting with 2 kanji ("戦闘が始まる！"): char 0 and char 1 appear before kana 'が'.
    const char *narr_utf8 = "戦闘が始まる！";
    char *narr_sjis = utf2cjk(narr_utf8, 0, false);
    struct parts *chars[32];
    int n = 0;
    float x = 100.0f;
    for (const char *p = narr_sjis; *p; p += 2) {
        char ch[3] = { p[0], p[1], 0 };
        struct parts *part = alloc_base_part(300 + n, x, 600.0f, 10, PARTS_TEXT);
        struct string *s = make_string(ch, 2);
        assert(PE_SetText(part->no, s, 1));
        free_string(s);
        chars[n++] = part;
        x += 24.0f;
        // Render every typewriter tick!
        parts_render_text(chars[0], &chars[0]->states[0].text, NULL);
    }
    char got[256];
    collect_displayed_utf8(chars, n, got, sizeof(got));
    assert(strcmp(got, narr_utf8) == 0);

    // Reuse the '！' (0x81 0x49) part standalone by hiding all other parts -> MUST roll back to GBK '両'!
    for (int i = 0; i < n - 1; i++) {
        chars[i]->local.show = false;
        chars[i]->global.show = false;
        parts_dirty(chars[i]);
    }
    parts_render_text(chars[n - 1], &chars[n - 1]->states[0].text, NULL);
    collect_displayed_utf8(&chars[n - 1], 1, got, sizeof(got));
    assert(strcmp(got, "両") == 0);

    // Pure Chinese GBK char-by-char dialogue with GBK/3+GBK/4 chars MUST stay exact GBK!
    clear_all_parts();
    const char *cn_utf8 = "「我的剣与鎧、両手準備！係數正常。」";
    char *cn_gbk = utf2cjk(cn_utf8, 0, true);
    int nc = add_char_by_char_text_line(400, 120.0f, 600.0f, 10, cn_gbk, false, chars);
    parts_render_text(chars[0], &chars[0]->states[0].text, NULL);
    collect_displayed_utf8(chars, nc, got, sizeof(got));
    assert(strcmp(got, cn_utf8) == 0);

    // Mixed GBK + CP932 char-by-char line
    clear_all_parts();
    char *m1 = utf2cjk("[　ランス　]", 0, false);
    char *m2 = utf2cjk("这是旧存档里的道具说明", 0, true);
    char mixed_raw[256];
    snprintf(mixed_raw, sizeof(mixed_raw), "%s%s", m1, m2);
    struct parts *m_parts[64];
    int nm = add_char_by_char_text_line(500, 80.0f, 600.0f, 10, mixed_raw, false, m_parts);
    parts_render_text(m_parts[0], &m_parts[0]->states[0].text, NULL);
    collect_displayed_utf8(m_parts, nm, got, sizeof(got));
    assert(strcmp(got, "[　ランス　]这是旧存档里的道具说明") == 0);

    free(m1);
    free(m2);
    free(cn_gbk);
    free(narr_sjis);
}

static void test_multi_op_cproc_and_single_char_cproc(void) {
    // A) Multi-op PARTS_CONSTRUCTION_PROCESS (1 char per DrawText op on one canvas)
    clear_all_parts();
    alloc_base_part(600, 0.0f, 0.0f, 10, PARTS_CONSTRUCTION_PROCESS);
    assert(PE_AddCreateToPartsConstructionProcess(600, 800, 120, 1));
    const char *jp_line = "「大変だ！まじで！」";
    char *jp_sjis = utf2cjk(jp_line, 0, false);
    int x = 10;
    for (const char *p = jp_sjis; *p; p += 2) {
        struct string *ch = make_string(p, 2);
        assert(PE_AddDrawTextToPartsConstructionProcess(600, x, 10, ch,
                0, 24, 255, 255, 255, 0.0f, 0, 0, 0, 0.0f, 0, 0, 1));
        free_string(ch);
        x += 24;
    }
    reset_cproc_drawn();
    assert(PE_BuildPartsConstructionProcess(600, 1));
    char *drawn_utf8 = cjk2utf_strict(g_cproc_drawn_buf, true, NULL);
    assert(drawn_utf8 && strcmp(drawn_utf8, jp_line) == 0);
    free(drawn_utf8);

    // Multi-op cproc with Chinese GBK/3+GBK/4 chars MUST stay exact GBK!
    clear_all_parts();
    alloc_base_part(601, 0.0f, 0.0f, 10, PARTS_CONSTRUCTION_PROCESS);
    assert(PE_AddCreateToPartsConstructionProcess(601, 800, 120, 1));
    const char *cn_line = "「剣と鎧、両手準備！」";
    char *cn_gbk = utf2cjk(cn_line, 0, true);
    x = 10;
    for (const char *p = cn_gbk; *p; p += 2) {
        struct string *ch = make_string(p, 2);
        assert(PE_AddDrawTextToPartsConstructionProcess(601, x, 10, ch,
                0, 24, 255, 255, 255, 0.0f, 0, 0, 0, 0.0f, 0, 0, 1));
        free_string(ch);
        x += 24;
    }
    reset_cproc_drawn();
    assert(PE_BuildPartsConstructionProcess(601, 1));
    drawn_utf8 = cjk2utf_strict(g_cproc_drawn_buf, true, NULL);
    assert(drawn_utf8 && strcmp(drawn_utf8, cn_line) == 0);
    free(drawn_utf8);

    // B) Separate 1-char-per-part PARTS_CONSTRUCTION_PROCESS (including AFTER PE_ClearPartsConstructionProcess!)
    clear_all_parts();
    struct parts *cp_parts[32] = {0};
    int n = 0;
    float fx = 100.0f;
    for (const char *p = jp_sjis; *p; p += 2) {
        struct parts *part = alloc_base_part(700 + n, fx, 600.0f, 10, PARTS_CONSTRUCTION_PROCESS);
        struct string *ch = make_string(p, 2);
        assert(PE_AddCreateToPartsConstructionProcess(part->no, 24, 24, 1));
        assert(PE_AddCopyTextToPartsConstructionProcess(part->no, 0, 0, ch,
                0, 24, 255, 255, 255, 0.0f, 0, 0, 0, 0.0f, 0, 0, 1));
        assert(PE_BuildPartsConstructionProcess(part->no, 1));
        // Even if the game clears the construction ops right after Build:
        assert(PE_ClearPartsConstructionProcess(part->no, 1));
        free_string(ch);
        cp_parts[n++] = part;
        fx += 24.0f;
    }
    parts_render_state(cp_parts[0], &cp_parts[0]->states[0], false);
    char got[256];
    collect_displayed_utf8(cp_parts, n, got, sizeof(got));
    assert(strcmp(got, jp_line) == 0);

    // Hide all but the '！' (0x81 0x49) cproc part -> rolls back to GBK '両'
    int excl_idx = 4; // 「(0) 大(1) 変(2) だ(3) ！(4)
    for (int i = 0; i < n; i++) {
        if (i == excl_idx) continue;
        cp_parts[i]->local.show = false;
        cp_parts[i]->global.show = false;
        parts_dirty(cp_parts[i]);
    }
    parts_render_state(cp_parts[excl_idx], &cp_parts[excl_idx]->states[0], false);
    collect_displayed_utf8(&cp_parts[excl_idx], 1, got, sizeof(got));
    assert(strcmp(got, "両") == 0);

    free(cn_gbk);
    free(jp_sjis);
}

static void test_message_window_mixed_display(void) {
    clear_all_parts();
    struct parts *mw_part = alloc_base_part(800, 0.0f, 0.0f, 10, PARTS_UNINITIALIZED);
    parts_message_window_create(mw_part);
    const char *src_utf8 = "「ワールズにや！」";
    char *src_sjis = utf2cjk(src_utf8, 0, false);
    char tagged[256];
    snprintf(tagged, sizeof(tagged), "${font size=24}%s${/font}", src_sjis);
    free_string(mw_part->message_box->text);
    mw_part->message_box->text = cstr_to_string(tagged);
    parts_message_window_rebuild_text(mw_part);

    struct parts_text *t = &mw_part->message_box->label.text;
    assert(t->nr_lines == 1 && t->lines[0].nr_chars == 9);
    char gbk_disp[128] = {0};
    size_t pos = 0;
    for (int i = 0; i < t->lines[0].nr_chars; i++) {
        size_t l = strlen(t->lines[0].chars[i].display_ch);
        memcpy(gbk_disp + pos, t->lines[0].chars[i].display_ch, l);
        pos += l;
    }
    char *utf8 = cjk2utf_strict(gbk_disp, true, NULL);
    assert(utf8 && strcmp(utf8, src_utf8) == 0);
    struct string *raw = parts_text_get(t);
    assert(strcmp(raw->text, src_sjis) == 0);
    free_string(raw);
    free(utf8);
    free(src_sjis);
    parts_message_window_free(mw_part);
}

int main(void) {
    sys4_set_text_gbk(true);
    sys4_set_source_utf8(false);
    parts_set_allow_mixed_display_text(true);
    parts_set_mixed_display_text(true);
    register_ops();

    // Verify PR #186 single-char GBK/3+GBK/4 invariant is still 100% intact!
    const char *gbk_single[] = { "剣", "鎧", "両", "係", "僕", "働", "備", "偽", "戦闘", "時間" };
    for (size_t i = 0; i < sizeof(gbk_single) / sizeof(*gbk_single); i++) {
        char *gbk = utf2cjk(gbk_single[i], 0, true);
        assert(parts_prepare_display_text(gbk) == NULL);
        free(gbk);
    }

    test_rance08_dialogue_char_by_char_parts_text();
    test_typewriter_retroactive_flip_and_gbk_protection_and_rollback();
    test_multi_op_cproc_and_single_char_cproc();
    test_message_window_mixed_display();

    clear_all_parts();
    parts_render_end_session();
    puts("MIXED_CHAR_RUN_DISPLAY_OK");
    return 0;
}
"""

RENDER_ONLY_LINK_HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cglm/cglm.h>
#include "system4.h"
#include "system4/string.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "scene.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts_internal.h"

struct config config = { .view_width = 1024, .view_height = 768 };
struct sdl_private sdl = {0};
bool sys4_text_is_gbk = false;
bool game_okusama = false;
bool scene_is_dirty = false;
bool parts_message_window_show = true;
struct parts_context *parts_current = NULL;

void gfx_register_reset_callback(void (*cb)(void*), void *u) { (void)cb; (void)u; }
bool gfx_remap_texture(Texture *t) { (void)t; return false; }
void gfx_load_shader(struct shader *s, const char *v, const char *f) { (void)s;(void)v;(void)f; }
GLuint gfx_load_inline_shader(const char *l, const char *v, const char *f, const char *const *a, int n) { (void)l;(void)v;(void)f;(void)a;(void)n; return 0; }
void gfx_prepare_job(struct gfx_render_job *j) { (void)j; }
void gfx_run_job(struct gfx_render_job *j) { (void)j; }
void gfx_draw_quad(struct gfx_render_job *j) { (void)j; }
void gfx_render_texture(Texture *t, Rectangle *r) { (void)t;(void)r; }
void gfx_set_projection(mat4 m) { (void)m; }
Texture *gfx_main_surface(void) { return NULL; }
int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_get_line_spacing_pct(void) { return 100; }
float gfx_scale_line_pitch(float p) { return p; }
int gfx_overflow_guard_enabled(void) { return 1; }
int parts_get_modifier_font_scale(void) { return 100; }
int parts_get_modifier_scrollbar_scale(void) { return 100; }
struct parts *parts_try_get(int no) { (void)no; return NULL; }
struct parts *parts_get(int no) { (void)no; return NULL; }
void parts_world_matrix(struct parts *p, mat4 out) { (void)p; glm_mat4_identity(out); }
bool parts_is_visible(struct parts *p) { (void)p; return true; }
struct parts_state *parts_display_state(struct parts *p) { return p ? &p->states[0] : NULL; }
bool parts_build_construction_process(struct parts *p, struct parts_construction_process *c) { (void)p;(void)c; return true; }
void parts_text_box_set_display(struct parts *p, const char *s) { (void)p;(void)s; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p;*w=0;*h=0; }
int parts_scrollbar_range(struct parts_scrollbar *s) { (void)s; return 0; }
int parts_scrollbar_skin_state(struct parts_scrollbar *s, int piece) { (void)s;(void)piece; return 0; }
void parts_scrollbar_rects(struct parts *p, Rectangle r[4]) { (void)p; memset(r,0,sizeof(Rectangle)*4); }
void parts_flat_build_layer_matrix(const struct flat_key_data_graphic *k, vec2 p, bool r, bool s, bool o, bool rl, bool rt, mat4 out) { (void)k;(void)p;(void)r;(void)s;(void)o;(void)rl;(void)rt; glm_mat4_identity(out); }
void parts_flat_build_emitter_base_matrix(const struct flat_emitter *e, const struct flat_key_stack *s, mat4 out) { (void)e;(void)s; glm_mat4_identity(out); }
void parts_flat_emitter_resolve_layer(const struct flat_emitter *e, const struct flat_key_data_graphic *k, float pa, float la, struct flat_emitter_layer_effective *out) { (void)e;(void)k;(void)pa;(void)la; memset(out,0,sizeof(*out)); }
unsigned parts_flat_key_count(const struct flat_timeline *tl, int f) { (void)tl;(void)f; return 0; }
const struct flat_key_data_graphic *parts_flat_key(const struct flat_timeline *tl, int f, unsigned i) { (void)tl;(void)f;(void)i; return NULL; }
void parts_flat_foreach_emitter_particle(struct parts_flat *f, int idx, const struct flat_timeline *tl, unsigned inst, int bf, int age, int fc, flat_emitter_particle_fn fn, void *ud) { (void)f;(void)idx;(void)tl;(void)inst;(void)bf;(void)age;(void)fc;(void)fn;(void)ud; }
int parts_flat_stop_motion_get_cg_lib(struct parts_flat *f, int idx, int loc) { (void)f;(void)idx;(void)loc; return -1; }
bool parts_flat_emitter_get_align_offset(struct parts_flat *f, int idx, vec2 out) { (void)f;(void)idx; out[0]=out[1]=0; return false; }
int parts_flat_find_library(struct flat *fl, const char *name) { (void)fl;(void)name; return -1; }
void parts_flat_clear_emitter_births(struct flat_layer_state *s) { (void)s; }
struct RE_plugin *RE_get_plugin(int p) { (void)p; return NULL; }
void *ht_get_int(struct hash_table *ht, int key, void *dflt) { (void)ht;(void)key; return dflt; }
struct sact_sprite *sact_try_get_sprite(int no) { (void)no; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
void RE_render_plugin_to_sprite(int p, int s) { (void)p;(void)s; }

#include "parts/render.c"

int main(void) {
    parts_render_init();
    parts_render_end_session();
    puts("RENDER_ONLY_LINK_OK");
    return 0;
}
"""


class TestMixedCharRunDisplayRegressions(unittest.TestCase):
    def test_mixed_char_run_display_end_to_end(self) -> None:
        out = compile_and_run_with_stubs(FULL_HARNESS, LIBSYS4_SOURCES)
        self.assertEqual(out.strip(), "MIXED_CHAR_RUN_DISPLAY_OK")

    def test_render_only_harness_links_without_text_or_cproc(self) -> None:
        out = compile_and_run_with_stubs(RENDER_ONLY_LINK_HARNESS, [LIBSYS4_SRC / "system.c"])
        self.assertEqual(out.strip(), "RENDER_ONLY_LINK_OK")

    def test_parts_c_registers_mixed_display_ops_and_checks_syntax(self) -> None:
        parts_c = (ROOT / "src/parts/parts.c").read_text(encoding="utf-8")
        self.assertIn("parts_register_mixed_display_ops(&mixed_display_ops);", parts_c)
        self.assertIn(".set_text_display = parts_text_set_display_override,", parts_c)
        self.assertIn(".set_cproc_display = parts_cproc_set_single_char_display,", parts_c)
        self.assertIn("old_single_char_cproc", parts_c)


if __name__ == "__main__":
    unittest.main()
