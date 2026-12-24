#!/usr/bin/env python3
"""Native verification tests for Tier 1 GPU rendering, PartsEngine, Upscaler shader,
and FFmpeg GPU YUV420P optimizations.

Run: python3 -B xsystem4/test/native/test_tier1_gpu_parts_perf.py
"""

import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
LIBSYS4_INC = ROOT / "subprojects/libsys4/include"
LIBSYS4_SRC = ROOT / "subprojects/libsys4/src"
CC = os.environ.get("CC", "cc")


def pkg_flags(*pkgs):
    try:
        out = subprocess.check_output(["pkg-config", "--cflags", "--libs", *pkgs], text=True)
        return out.split()
    except (FileNotFoundError, subprocess.CalledProcessError):
        return None


def f32(x: float) -> float:
    return struct.unpack("<f", struct.pack("<f", x))[0]


def ref_lanczos2_weights(f: float):
    def sinc(x: float) -> float:
        angle = math.pi * x
        return 1.0 if abs(angle) < 1e-12 else math.sin(angle) / angle

    def lanczos(x: float) -> float:
        return sinc(x) * sinc(x * 0.5)

    w = [lanczos(f + 1.0), lanczos(f), lanczos(f - 1.0), lanczos(f - 2.0)]
    s = sum(w)
    return [v / s for v in w]


def fast_lanczos2_weights_f64(f: float):
    if f < 1e-6:
        return [0.0, 1.0, 0.0, 0.0]
    if f > 1.0 - 1e-6:
        return [0.0, 0.0, 1.0, 0.0]
    half_pi = 1.5707963267948966
    a = half_pi * f
    s = math.sin(a)
    c = math.cos(a)
    xs = [f + 1.0, f, f - 1.0, f - 2.0]
    nums = [-c, s, c, -s]
    w = [n / (x * x) for n, x in zip(nums, xs)]
    tot = sum(w)
    return [v / tot for v in w]


def fast_lanczos2_weights_f32(f_in: float):
    f = f32(f_in)
    if f < f32(1e-6):
        return [0.0, 1.0, 0.0, 0.0]
    if f > f32(1.0 - 1e-6):
        return [0.0, 0.0, 1.0, 0.0]
    half_pi = f32(1.5707963267948966)
    a = f32(half_pi * f)
    s = f32(math.sin(a))
    c = f32(math.cos(a))
    xs = [f32(f + 1.0), f, f32(f - 1.0), f32(f - 2.0)]
    nums = [f32(-c), s, c, f32(-s)]
    w = [f32(n / f32(x * x)) for n, x in zip(nums, xs)]
    tot = f32(f32(w[0] + w[1]) + f32(w[2] + w[3]))
    return [f32(v / tot) for v in w]


def extract_c_function(path: Path, signature_prefix: str) -> str:
    src = path.read_text(encoding="utf-8")
    idx = src.find(signature_prefix)
    if idx < 0:
        raise AssertionError(f"Could not find {signature_prefix!r} in {path}")
    brace_open = src.index("{", idx)
    depth = 0
    pos = brace_open
    while pos < len(src):
        ch = src[pos]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return src[idx : pos + 1]
        pos += 1
    raise AssertionError(f"Unclosed brace for {signature_prefix!r} in {path}")


class Tier1GpuPartsPerfTest(unittest.TestCase):
    def test_lanczos2_trig_identity_precision(self):
        """Lanczos-2 1-sin/1-cos identity matches sinc(x)*sinc(x/2) to < 1e-6 across [0, 1)."""
        edge_samples = [
            0.0, 1e-10, 1e-8, 1e-7, 5e-7, 9.9e-7, 1e-6, 1.01e-6,
            1e-5, 1e-4, 1e-3, 0.01, 0.1, 0.25, 0.3333333, 0.5,
            0.6666667, 0.75, 0.9, 0.99, 0.999, 0.9999,
            1.0 - 1e-5, 1.0 - 1.01e-6, 1.0 - 1e-6, 1.0 - 9.9e-7,
            1.0 - 1e-7, 1.0 - 1e-9,
        ]
        grid = [i / 4096.0 for i in range(4096)]
        max_err_f64 = 0.0
        max_err_f32 = 0.0
        for f in edge_samples + grid:
            ref = ref_lanczos2_weights(f)
            w64 = fast_lanczos2_weights_f64(f)
            w32 = fast_lanczos2_weights_f32(f)
            self.assertAlmostEqual(sum(w64), 1.0, places=12)
            self.assertAlmostEqual(sum(w32), 1.0, places=5)
            for a, b, c in zip(ref, w64, w32):
                max_err_f64 = max(max_err_f64, abs(a - b))
                max_err_f32 = max(max_err_f32, abs(a - c))
        self.assertLess(max_err_f64, 1e-6, f"float64 max error too large: {max_err_f64}")
        self.assertLess(max_err_f32, 1e-6, f"float32 max error too large: {max_err_f32}")

    def test_upscale_glsl_structure_and_compile(self):
        """Verify upscale.f.glsl Lanczos, FSR, and xBRZ optimizations and GLSL ES 3.00 compilation."""
        glsl = (ROOT / "shaders/upscale.f.glsl").read_text(encoding="utf-8")

        # 1. Lanczos: 1 sin + 1 cos in weights(), no sinc() helper (strip comments)
        m_lanczos = re.search(r"#ifdef LANCZOS(.*?)#elif defined\(CATMULL_ROM\)", glsl, re.S)
        self.assertIsNotNone(m_lanczos)
        lanczos_hdr = re.sub(r"//.*", "", m_lanczos.group(1))
        self.assertNotIn("float sinc(", lanczos_hdr)
        self.assertEqual(len(re.findall(r"\bsin\s*\(", lanczos_hdr)), 1)
        self.assertEqual(len(re.findall(r"\bcos\s*\(", lanczos_hdr)), 1)
        self.assertIn("1e-6", lanczos_hdr)

        # 2. FSR: texture(tex, tex_coord) gated by u_softness > 0.001, default alpha 1.0
        m_fsr = re.search(r"#elif defined\(FSR\)\n\s*// AMD FSR(.*?)#elif defined\(CAS\)", glsl, re.S)
        self.assertIsNotNone(m_fsr)
        fsr_body = m_fsr.group(1)
        self.assertNotIn("vec4 base = texture(tex, tex_coord);\n    if (u_softness", fsr_body)
        self.assertRegex(fsr_body, r"float out_alpha\s*=\s*1\.0;\s*if \(u_softness > 0\.001\)\s*\{\s*vec4 base = texture\(tex, tex_coord\);")

        # 3. xBRZ: single center texelFetch (mc4), only active diagonal corner fetched (6 total fetches)
        m_xbrz = re.search(r"#elif defined\(XBRZ\)\n\s*// Edge-directed(.*?)#elif defined\(SHARP_BILINEAR\)", glsl, re.S)
        self.assertIsNotNone(m_xbrz)
        xbrz_body = m_xbrz.group(1)
        self.assertNotIn("alpha_src", xbrz_body)
        self.assertEqual(len(re.findall(r"\btexelFetch\s*\(", xbrz_body)), 1)
        self.assertEqual(len(re.findall(r"\bfetch_clamped\s*\(", xbrz_body)), 5)
        self.assertIn("mc4.a", xbrz_body)

        # 4. Real Mesa GLES 3.0 compilation of all shader variants when EGL/GLESv2 is present
        gles_flags = pkg_flags("egl", "glesv2")
        if gles_flags is not None:
            harness = r"""
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

static char *read_all(const char *path) {
    FILE *f = fopen(path, "rb");
    assert(f);
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    assert(buf);
    assert(fread(buf, 1, (size_t)n, f) == (size_t)n);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY) { puts("SKIP_NO_DISPLAY"); return 0; }
    if (!eglInitialize(dpy, NULL, NULL)) { puts("SKIP_NO_EGL"); return 0; }
    static const EGLint cfg_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg;
    EGLint ncfg = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &ncfg) || ncfg < 1) {
        puts("SKIP_NO_CFG"); return 0;
    }
    static const EGLint pbuf_attrs[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pbuf_attrs);
    static const EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    if (!ctx || !eglMakeCurrent(dpy, surf, surf, ctx)) {
        puts("SKIP_NO_CTX"); return 0;
    }

    char *body = read_all(argv[1]);
    const char *preamble =
        "#version 300 es\n"
        "precision highp float;\n"
        "precision highp int;\n"
        "precision highp sampler2D;\n";
    const char *variants[] = {
        "",
        "#define LANCZOS\n",
        "#define CATMULL_ROM\n",
        "#define FSR\n",
        "#define CAS\n",
        "#define XBRZ\n",
        "#define SHARP_BILINEAR\n",
    };
    for (size_t i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
        GLuint sh = glCreateShader(GL_FRAGMENT_SHADER);
        const GLchar *src[3] = { preamble, variants[i], body };
        glShaderSource(sh, 3, src, NULL);
        glCompileShader(sh);
        GLint ok = GL_FALSE;
        glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024] = {0};
            glGetShaderInfoLog(sh, sizeof(log) - 1, NULL, log);
            fprintf(stderr, "Variant %zu failed: %s\n", i, log);
            return 1;
        }
        glDeleteShader(sh);
    }
    free(body);
    eglDestroyContext(dpy, ctx);
    eglDestroySurface(dpy, surf);
    eglTerminate(dpy);
    puts("GLSL_ES3_ALL_OK");
    return 0;
}
"""
            with tempfile.TemporaryDirectory() as td:
                src_c = Path(td) / "check_upscale.c"
                exe = Path(td) / "check_upscale"
                src_c.write_text(harness, encoding="utf-8")
                subprocess.run([CC, "-O2", "-Wall", "-Wextra", str(src_c), *gles_flags, "-o", str(exe)], check=True)
                env = os.environ.copy()
                env.setdefault("LIBGL_ALWAYS_SOFTWARE", "1")
                env.setdefault("EGL_PLATFORM", "surfaceless")
                out = subprocess.check_output([str(exe), str(ROOT / "shaders/upscale.f.glsl")], text=True, env=env).strip()
                self.assertIn(out, ("GLSL_ES3_ALL_OK", "SKIP_NO_DISPLAY", "SKIP_NO_EGL", "SKIP_NO_CFG", "SKIP_NO_CTX"))

    def test_draw_c_bind_attrib_location_and_cache_key(self):
        """draw.c binds vertex_pos=0, vertex_uv=1 before glLinkProgram and includes them in cache keys."""
        draw_src = (ROOT / "src/draw.c").read_text(encoding="utf-8")
        self.assertIn("draw_shader_attribs", draw_src)
        for fn_sig in ("static void link_shader_with_shared_vs(", "static void load_box_blur_shader("):
            fn = extract_c_function(ROOT / "src/draw.c", fn_sig)
            self.assertIn("draw_shader_attribs, 2, cache_key", fn)
            idx_pos = fn.find('glBindAttribLocation(program, 0, "vertex_pos")')
            idx_uv = fn.find('glBindAttribLocation(program, 1, "vertex_uv")')
            idx_link = fn.find("glLinkProgram(program)")
            self.assertGreater(idx_pos, 0, f"Missing vertex_pos bind in {fn_sig}")
            self.assertGreater(idx_uv, 0, f"Missing vertex_uv bind in {fn_sig}")
            self.assertLess(idx_pos, idx_link)
            self.assertLess(idx_uv, idx_link)

    def test_video_c_anime4k_invalidate_framebuffer_guard(self):
        """video.c invalidates GL_COLOR_ATTACHMENT0 on Anime4K FBOs with cross-platform GL/GLES/macOS guard."""
        video_src = (ROOT / "src/video.c").read_text(encoding="utf-8")
        inv_fn = extract_c_function(ROOT / "src/video.c", "static void invalidate_draw_color_attachment0(")
        self.assertIn("GL_COLOR_ATTACHMENT0", inv_fn)
        self.assertIn("defined(USE_GLES)", inv_fn)
        self.assertIn("GL_ES_VERSION_3_0", inv_fn)
        self.assertIn("defined(GL_VERSION_4_3) || defined(GL_ARB_invalidate_subdata)", inv_fn)
        self.assertIn("glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 1, &attachment)", inv_fn)

        render_fn = extract_c_function(ROOT / "src/video.c", "static void render_game_view(")
        idx_bind = render_fn.find("glBindFramebuffer(GL_DRAW_FRAMEBUFFER, upscaler.framebuffers[i]);")
        idx_inv = render_fn.find("invalidate_draw_color_attachment0();")
        idx_draw = render_fn.find("gfx_render(&pass);")
        self.assertGreater(idx_bind, 0)
        self.assertGreater(idx_inv, idx_bind)
        self.assertGreater(idx_draw, idx_inv)

        # Verify macOS GL 3.3 Core compilation (no USE_GLES, no GL_VERSION_4_3, no GL_ARB_invalidate_subdata)
        mac_stub = f"""
typedef unsigned int GLenum;
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DRAW_FRAMEBUFFER 0x8CA9
{inv_fn}
int main(void) {{ invalidate_draw_color_attachment0(); return 0; }}
"""
        with tempfile.TemporaryDirectory() as td:
            cpath = Path(td) / "macos_gl33_check.c"
            cpath.write_text(mac_stub, encoding="utf-8")
            subprocess.run([CC, "-Wall", "-Wextra", "-Werror", "-fsyntax-only", str(cpath)], check=True)

    def test_parts_dirty_gated_update_component_and_render_gen(self):
        """PE_UpdateComponent does not bump parts_render_gen on idle or visual-only FLAT frames."""
        parts_path = ROOT / "src/parts/parts.c"
        parts_src = parts_path.read_text(encoding="utf-8")
        render_src = (ROOT / "src/parts/render.c").read_text(encoding="utf-8")
        self.assertIn("v2_synced_render_gen", parts_src)
        self.assertIn("font_scale_layout_view_w", render_src)

        # Extract the real production functions from parts.c and exercise them in C.
        extracted = "\n\n".join(
            extract_c_function(parts_path, sig)
            for sig in (
                "void parts_component_dirty(",
                "static Point calculate_offset(",
                "static void parts_common_recalculate_hitbox(",
                "void parts_recalculate_hitbox(",
                "SDL_FPoint parts_local_position(",
                "static void parts_apply_local_matrix(",
                "static void parts_apply_local_transform(",
                "static void parts_update_global_pos_mat(",
                "static void parts_update_global_pos(",
                "void parts_set_posf(",
                "bool parts_is_visible(",
                "void parts_set_dims(",
                "static void parts_update_loop(",
                "static void parts_update_animation(",
                "static void parts_reset_v2_sync_cache(",
                "static bool parts_has_dirty_parent(",
                "static void parts_combine_params(",
                "static void parts_update_component_mat(",
                "static void parts_update_component(",
                "void PE_UpdateComponent(",
                "void parts_world_matrix(",
            )
        )

        sdl_flags = pkg_flags("sdl2")
        self.assertIsNotNone(sdl_flags)
        harness = f"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/string.h"
#include "xsystem4.h"
#include "parts/parts_internal.h"

struct config config = {{ .view_width = 1280, .view_height = 720 }};
static struct ain fake_ain = {{ .version = 14 }};
struct ain *ain = &fake_ain;
uint64_t parts_render_gen = 1;
bool parts_v2 = true;
bool parts_hierarchical_matrix = true;
bool parts_message_window_show = true;

static struct parts_context live_ctx = {{
    .list = TAILQ_HEAD_INITIALIZER(live_ctx.list),
    .dirty = TAILQ_HEAD_INITIALIZER(live_ctx.dirty),
}};
struct parts_context *parts_current = &live_ctx;
#define parts_list (parts_current->list)
#define dirty_list (parts_current->dirty)
#define root_pos (parts_current->origin)
#define PARTS_CG_UPLOAD_BUDGET_MS 6

static uint64_t v2_synced_render_gen = 0;
static struct parts_context *v2_synced_ctx = NULL;
static int v2_synced_view_w = 0;
static int v2_synced_view_h = 0;

static int layout_tree_calls = 0;
static int scrollbar_link_calls = 0;
static int pe_dirty_calls = 0;
static bool fake_flat_dirty = false;
static bool fake_anim_dirty = false;

static void parts_cg_async_drain_ready(int ms) {{ (void)ms; }}
void parts_dirty(struct parts *p) {{ (void)p; pe_dirty_calls++; parts_render_gen++; }}
void parts_engine_dirty(void) {{ pe_dirty_calls++; parts_render_gen++; }}
void parts_list_resort(struct parts *p) {{ (void)p; }}
static int parts_get_sprite_z(struct parts *p) {{ return p->global.z; }}
static int parts_get_sprite_z2(struct parts *p) {{ (void)p; return 0; }}
void parts_do_layout(struct parts *p) {{ (void)p; }}
void parts_update_layout_tree(struct parts *p) {{ (void)p; layout_tree_calls++; }}
void parts_scrollbar_update_links(void) {{ scrollbar_link_calls++; }}
bool parts_scrollbar_update(struct parts *p, int pt) {{ (void)p; (void)pt; return false; }}
bool parts_message_window_update(struct parts *p, int pt) {{ (void)p; (void)pt; return false; }}
bool parts_sprite_is_fullscreen_opaque(struct sprite *sp) {{ (void)sp; return false; }}
bool parts_flat_is_origin_centered(const struct parts_flat *f) {{ (void)f; return false; }}
void parts_widget_get_size(struct parts *p, int *w, int *h) {{ (void)p; *w = 0; *h = 0; }}
struct parts *parts_try_get(int no) {{
    struct parts *p;
    PARTS_LIST_FOREACH(p) {{ if (p->no == no) return p; }}
    return NULL;
}}
struct parts_state *parts_display_state(struct parts *p) {{ return &p->states[p->state]; }}
bool parts_state_update(struct parts_state *st, int pt) {{
    (void)pt;
    if (st->type == PARTS_FLAT) return fake_flat_dirty;
    if (st->type == PARTS_ANIMATION) return fake_anim_dirty;
    return false;
}}

void parts_world_matrix(struct parts *parts, mat4 out);
void parts_component_dirty(struct parts *parts);

{extracted}

int main(void) {{
    struct parts p = {{0}};
    p.no = 100;
    p.world_matrix_self = &p;
    p.local = (struct parts_params){{
        .show = true,
        .alpha = 255,
        .scale = {{ 1.f, 1.f }},
        .multiply_color = {{ 255, 255, 255, 255 }},
    }};
    p.global = p.local;
    p.origin_mode = 1;
    p.pending_parent = -1;
    p.linked_to = -1;
    p.linked_from = -1;
    p.states[0].type = PARTS_FLAT;
    TAILQ_INIT(&p.children);
    TAILQ_INSERT_TAIL(&parts_list, &p, parts_list_entry);

    parts_set_posf(&p, (SDL_FPoint){{ 10.f, 20.f }});

    // 1. Initial PE_UpdateComponent runs layout + updates matrices.
    layout_tree_calls = 0;
    PE_UpdateComponent(16);
    assert(layout_tree_calls == 1);
    uint64_t stable_gen = parts_render_gen;
    assert(p.world_matrix_gen == stable_gen);
    assert(fabsf(p.committed_matrix[3][0] - 10.f) < 1e-4f);

    // 2. 100 consecutive idle frames must NOT bump parts_render_gen or re-run layout tree!
    layout_tree_calls = 0;
    for (int i = 0; i < 100; i++) {{
        PE_UpdateComponent(16);
    }}
    assert(parts_render_gen == stable_gen);
    assert(layout_tree_calls == 0);

    // 3. Visual-only FLAT animation marks pe_dirty for redraw WITHOUT bumping parts_render_gen!
    fake_flat_dirty = true;
    pe_dirty_calls = 0;
    parts_update_animation(16, 16);
    assert(pe_dirty_calls == 1);
    assert(parts_render_gen == stable_gen);
    PE_UpdateComponent(16);
    assert(parts_render_gen == stable_gen);
    assert(layout_tree_calls == 0);
    fake_flat_dirty = false;

    // 4. PARTS_ANIMATION frame swap DOES bump parts_render_gen (safe for animated alpha clippers).
    p.states[0].type = PARTS_ANIMATION;
    fake_anim_dirty = true;
    parts_update_animation(16, 16);
    assert(parts_render_gen > stable_gen);
    fake_anim_dirty = false;
    p.states[0].type = PARTS_FLAT;
    PE_UpdateComponent(16);
    stable_gen = parts_render_gen;

    // 5. Real mutation (position change) IMMEDIATELY triggers update & bumps parts_render_gen!
    layout_tree_calls = 0;
    parts_set_posf(&p, (SDL_FPoint){{ 42.f, 84.f }});
    PE_UpdateComponent(16);
    assert(parts_render_gen > stable_gen);
    assert(layout_tree_calls == 1);
    assert(fabsf(p.committed_matrix[3][0] - 42.f) < 1e-4f);
    assert(fabsf(p.committed_matrix[3][1] - 84.f) < 1e-4f);
    stable_gen = parts_render_gen;

    // 6. Subsequent idle frames remain cached again!
    layout_tree_calls = 0;
    PE_UpdateComponent(16);
    assert(parts_render_gen == stable_gen);
    assert(layout_tree_calls == 0);

    // 7. Dimension change triggers immediate update!
    parts_set_dims(&p, &p.states[0].common, 200, 100);
    PE_UpdateComponent(16);
    assert(parts_render_gen > stable_gen);
    assert(layout_tree_calls == 1);
    stable_gen = parts_render_gen;

    // 8. Viewport resize triggers immediate update!
    layout_tree_calls = 0;
    config.view_width = 1920;
    PE_UpdateComponent(16);
    assert(parts_render_gen > stable_gen);
    assert(layout_tree_calls == 1);

    parts_reset_v2_sync_cache();
    puts("PARTS_DIRTY_GATED_OK");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as td:
            tdp = Path(td)
            (tdp / "gfx").mkdir()
            (tdp / "gfx/gl.h").write_text(
                "typedef unsigned int GLuint;\n"
                "typedef unsigned int GLenum;\n"
                "typedef int GLint;\n"
                "typedef float GLfloat;\n",
                encoding="utf-8",
            )
            harness_c = tdp / "parts_dirty_test.c"
            harness_c.write_text(harness, encoding="utf-8")
            exe = tdp / "parts_dirty_test"
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
                f"-I{tdp}", f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{LIBSYS4_INC}", "-I/usr/include/cglm",
                str(harness_c),
                str(LIBSYS4_SRC / "system.c"),
                *sdl_flags, "-lm", "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(exe)], text=True).strip()
            self.assertEqual(out, "PARTS_DIRTY_GATED_OK")

    def test_gfx_init_texture_with_cg_ex_reuses_prebuilt_mask(self):
        """gfx_init_texture_with_cg_ex copies prebuilt 1bpp mask without rescanning pixels."""
        gfx_h = (ROOT / "include/gfx/gfx.h").read_text(encoding="utf-8")
        video_c = (ROOT / "src/video.c").read_text(encoding="utf-8")
        parts_c = (ROOT / "src/parts/parts.c").read_text(encoding="utf-8")
        self.assertIn("void gfx_init_texture_with_cg_ex(", gfx_h)
        self.assertIn("void gfx_init_texture_with_cg_ex(", video_c)
        self.assertIn("gfx_init_texture_with_cg_ex(t, cg, NULL, 0, false);", video_c)
        self.assertIn("parts_init_texture_with_cg(", parts_c)

        # Runtime C test against real build_alpha_mask_bits + gfx_init_texture_with_cg_ex
        fn_build_bits = extract_c_function(ROOT / "src/parts/parts.c", "static void build_alpha_mask_bits(")
        fn_init_ex = extract_c_function(ROOT / "src/video.c", "void gfx_init_texture_with_cg_ex(")
        fn_init_cg = extract_c_function(ROOT / "src/video.c", "void gfx_init_texture_with_cg(")

        harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int GLuint;
typedef unsigned int GLenum;
#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401

struct {{ int view_width, view_height; }} config = {{ 1280, 720 }};
struct cg_metrics {{ int w, h; bool has_alpha; }};
struct cg {{ struct cg_metrics metrics; void *pixels; }};
struct texture {{ GLuint handle; int w, h; bool opaque; uint32_t ctx_gen; }};

enum tex_alpha_state {{
    TEX_ALPHA_UNKNOWN = 0,
    TEX_ALPHA_NONZERO = 1,
    TEX_ALPHA_TRANSPARENT = 2,
    TEX_ALPHA_MASK = 3,
}};
struct tracked_tex_entry {{
    GLuint handle;
    int w, h;
    uint8_t alpha_state;
    uint8_t *alpha_mask;
}};

static struct tracked_tex_entry cur_entry;
static int rescan_calls = 0;

static void *xmalloc(size_t sz) {{ void *p = malloc(sz); assert(p); return p; }}
static void init_texture(struct texture *t, int w, int h) {{
    static GLuint next = 1;
    t->handle = next++; t->w = w; t->h = h; t->opaque = false;
}}
static void glTexImage2D(GLenum target, int lvl, int ifmt, int w, int h, int b, GLenum f, GLenum ty, const void *p) {{
    (void)target; (void)lvl; (void)ifmt; (void)w; (void)h; (void)b; (void)f; (void)ty; (void)p;
}}
static void track_live_texture(GLuint h, int w, int ht, GLenum fmt, bool sb, bool ro) {{
    (void)fmt; (void)sb; (void)ro;
    free(cur_entry.alpha_mask);
    cur_entry = (struct tracked_tex_entry){{ .handle = h, .w = w, .h = ht, .alpha_state = TEX_ALPHA_UNKNOWN }};
}}
static struct tracked_tex_entry *find_live_texture(GLuint h) {{
    return cur_entry.handle == h ? &cur_entry : NULL;
}}
static void set_live_texture_uniform_alpha(GLuint h, bool nz) {{
    struct tracked_tex_entry *e = find_live_texture(h);
    assert(e);
    free(e->alpha_mask);
    e->alpha_mask = NULL;
    e->alpha_state = nz ? TEX_ALPHA_NONZERO : TEX_ALPHA_TRANSPARENT;
}}
static void build_alpha_mask_from_bytes(struct tracked_tex_entry *e, const uint8_t *a, size_t stride, bool *all_255_out) {{
    rescan_calls++;
    assert(e && a);
    size_t n = (size_t)e->w * (size_t)e->h;
    bool all255 = true;
    for (size_t i = 0; i < n; i++) {{
        if (a[i * stride] != 255) all255 = false;
    }}
    if (all_255_out) *all_255_out = all255;
    e->alpha_state = all255 ? TEX_ALPHA_NONZERO : TEX_ALPHA_MASK;
}}

{fn_build_bits}
{fn_init_ex}
{fn_init_cg}

int main(void) {{
    // Case 1: Mixed alpha CG -> build_alpha_mask_bits once, gfx_init_texture_with_cg_ex does ZERO rescan!
    int w = 17, h = 9;
    size_t n = (size_t)w * (size_t)h;
    uint8_t *px = calloc(n, 4);
    for (size_t i = 0; i < n; i++) {{
        px[i * 4 + 3] = ((i % 5) == 0) ? 0 : 200;
    }}
    uint8_t *mask = NULL;
    int aw = 0, ah = 0;
    bool all_opaque = false;
    build_alpha_mask_bits(px, w, h, true, &mask, &aw, &ah, &all_opaque);
    assert(mask != NULL && aw == w && ah == h && !all_opaque);

    struct cg cg = {{ .metrics = {{ .w = w, .h = h, .has_alpha = true }}, .pixels = px }};
    struct texture tex = {{0}};
    rescan_calls = 0;
    size_t mask_bytes = (n + 7u) >> 3;
    gfx_init_texture_with_cg_ex(&tex, &cg, mask, mask_bytes, all_opaque);
    assert(rescan_calls == 0);
    assert(!tex.opaque);
    assert(cur_entry.alpha_state == TEX_ALPHA_MASK && cur_entry.alpha_mask != NULL);
    for (size_t i = 0; i < n; i++) {{
        int bit = (cur_entry.alpha_mask[i >> 3] & (1u << (i & 7u))) ? 1 : 0;
        int expect = (px[i * 4 + 3] != 0) ? 1 : 0;
        assert(bit == expect);
    }}
    free(mask);
    free(px);

    // Case 2: Fullscreen all-255 CG -> prebuilt_all_opaque=true -> ZERO rescan, t->opaque=true!
    int fw = 1280, fh = 720;
    size_t fn = (size_t)fw * (size_t)fh;
    uint8_t *fpx = malloc(fn * 4);
    memset(fpx, 255, fn * 4);
    mask = NULL; aw = 0; ah = 0; all_opaque = false;
    build_alpha_mask_bits(fpx, fw, fh, true, &mask, &aw, &ah, &all_opaque);
    assert(mask == NULL && aw == -1 && ah == -1 && all_opaque == true);
    struct cg fcg = {{ .metrics = {{ .w = fw, .h = fh, .has_alpha = true }}, .pixels = fpx }};
    rescan_calls = 0;
    gfx_init_texture_with_cg_ex(&tex, &fcg, mask, 0, all_opaque);
    assert(rescan_calls == 0);
    assert(tex.opaque == true);
    assert(cur_entry.alpha_state == TEX_ALPHA_NONZERO);

    // Case 3: Legacy gfx_init_texture_with_cg delegates cleanly and scans pixels.
    rescan_calls = 0;
    gfx_init_texture_with_cg(&tex, &fcg);
    assert(rescan_calls == 1);
    assert(tex.opaque == true);

    free(fpx);
    free(cur_entry.alpha_mask);
    puts("ALPHA_MASK_REUSE_OK");
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as td:
            cpath = Path(td) / "alpha_mask_reuse.c"
            exe = Path(td) / "alpha_mask_reuse"
            cpath.write_text(harness, encoding="utf-8")
            subprocess.run([CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", str(cpath), "-o", str(exe)], check=True)
            out = subprocess.check_output([str(exe)], text=True).strip()
            self.assertEqual(out, "ALPHA_MASK_REUSE_OK")

    def test_movie_ffmpeg_gpu_yuv420p_path(self):
        """movie_ffmpeg.c renders limited-range YUV420P on GPU via movie.f.glsl without sws_scale,
        handles padded linesize with GL_UNPACK_ROW_LENGTH, restores GL_UNPACK_ALIGNMENT,
        falls back to sws_scale for full-range YUVJ420P/AVCOL_RANGE_JPEG and RGB24,
        and cleans up YUV textures + shader in ff_movie_free."""
        src = (ROOT / "src/movie_ffmpeg.c").read_text(encoding="utf-8")
        self.assertIn("AV_PIX_FMT_YUV420P", src)
        self.assertIn("AVCOL_RANGE_JPEG", src)
        self.assertIn("shaders/movie.f.glsl", src)
        self.assertIn("GL_R8", src)
        self.assertIn("GL_UNPACK_ROW_LENGTH", src)
        self.assertIn("GL_UNPACK_ALIGNMENT", src)
        self.assertIn("glDeleteTextures(3, mc->yuv_textures)", src)
        self.assertIn("glDeleteProgram(movie_shader.program)", src)

        main = r"""
int main(void) {
    // Build a synthetic FFmpeg context with a pending YUV420P frame and padded strides.
    struct ff_movie *mc = xcalloc(1, sizeof(*mc));
    mc->timer_mutex = SDL_CreateMutex();
    mc->format_mutex = SDL_CreateMutex();
    mc->stream_time = 0.0;
    mc->wall_time_ms = SDL_GetTicks();
    mc->video.ctx = avcodec_alloc_context3(NULL);
    mc->video.ctx->width = 64;
    mc->video.ctx->height = 32;
    mc->video.ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    AVStream fake_stream = { .time_base = { 1, 1000 } };
    mc->video.stream = &fake_stream;
    mc->video.frame = av_frame_alloc();
    mc->video.frame->format = AV_PIX_FMT_YUV420P;
    mc->video.frame->width = 64;
    mc->video.frame->height = 32;
    mc->video.frame->best_effort_timestamp = 0;

    // Padded strides: Y stride=80 (>64), U/V stride=48 (>32)
    uint8_t y_buf[80 * 32], u_buf[48 * 16], v_buf[48 * 16];
    memset(y_buf, 128, sizeof(y_buf));
    memset(u_buf, 128, sizeof(u_buf));
    memset(v_buf, 128, sizeof(v_buf));
    mc->video.frame->data[0] = y_buf; mc->video.frame->linesize[0] = 80;
    mc->video.frame->data[1] = u_buf; mc->video.frame->linesize[1] = 48;
    mc->video.frame->data[2] = v_buf; mc->video.frame->linesize[2] = 48;
    mc->has_pending_video_frame = true;
    nr_movies++;

    // 1. First YUV420P frame -> glTexImage2D (GL_R8) x3, ZERO sws_ctx, unpack state restored!
    cur_unpack_align = 4;
    cur_unpack_row_length = 0;
    assert(ff_movie_draw(mc, NULL));
    assert(shader_loads == 1);
    assert(tex_image_r8_calls == 3);
    assert(tex_subimage_r8_calls == 0);
    assert(nr_row_lengths == 3 && seen_row_lengths[0] == 80 && seen_row_lengths[1] == 48 && seen_row_lengths[2] == 48);
    assert(cur_unpack_row_length == 0);
    assert(cur_unpack_align == 4);
    assert(mc->sws_ctx == NULL);
    assert(gfx_render_calls == 1 && gfx_swap_calls == 1);

    // 2. Second limited-range YUV420P frame (same dims) -> glTexSubImage2D x3!
    mc->video.frame->format = AV_PIX_FMT_YUV420P;
    mc->video.frame->color_range = AVCOL_RANGE_MPEG;
    mc->has_pending_video_frame = true;
    assert(ff_movie_draw(mc, NULL));
    assert(tex_image_r8_calls == 3);
    assert(tex_subimage_r8_calls == 3);
    assert(mc->sws_ctx == NULL);
    assert(cur_unpack_row_length == 0 && cur_unpack_align == 4);

    // 3. Full-range YUVJ420P and AVCOL_RANGE_JPEG must stay on sws_scale fallback
    // so movie.f.glsl's limited-range Rec.601 matrix does not crush shadows / clip highlights.
    mc->video.frame->format = AV_PIX_FMT_YUVJ420P;
    mc->video.frame->color_range = AVCOL_RANGE_UNSPECIFIED;
    mc->has_pending_video_frame = true;
    assert(ff_movie_draw(mc, NULL));
    assert(mc->sws_ctx != NULL);
    assert(gfx_update_pixels_calls == 1);
    assert(tex_subimage_r8_calls == 3);

    mc->video.frame->format = AV_PIX_FMT_YUV420P;
    mc->video.frame->color_range = AVCOL_RANGE_JPEG;
    mc->has_pending_video_frame = true;
    assert(ff_movie_draw(mc, NULL));
    assert(gfx_update_pixels_calls == 2);
    assert(tex_subimage_r8_calls == 3);

    // 4. Fallback non-YUV420P frame (RGB24) -> uses sws_scale + gfx_update_texture_with_pixels!
    uint8_t rgb_buf[64 * 3 * 32];
    memset(rgb_buf, 64, sizeof(rgb_buf));
    mc->video.frame->format = AV_PIX_FMT_RGB24;
    mc->video.frame->color_range = AVCOL_RANGE_UNSPECIFIED;
    mc->video.frame->data[0] = rgb_buf; mc->video.frame->linesize[0] = 64 * 3;
    mc->video.frame->data[1] = NULL;    mc->video.frame->linesize[1] = 0;
    mc->video.frame->data[2] = NULL;    mc->video.frame->linesize[2] = 0;
    mc->has_pending_video_frame = true;
    assert(ff_movie_draw(mc, NULL));
    assert(mc->sws_ctx != NULL);
    assert(gfx_update_pixels_calls == 3);

    // Prevent av_frame_free from freeing stack buffers
    mc->video.frame->data[0] = mc->video.frame->data[1] = mc->video.frame->data[2] = NULL;

    // 5. The last movie releases the shader and all three YUV textures.
    ff_movie_free(mc);
    assert(deleted_tex_count == 3);
    assert(deleted_prog_count == 1);
    assert(movie_shader.program == 0);

    puts("MOVIE_FFMPEG_GPU_YUV_OK");
    return 0;
}
"""
        self._run_movie_harness(main, "MOVIE_FFMPEG_GPU_YUV_OK")

    def test_playmovie_asf_disguised_as_mpg(self):
        """Use a generated ASF clip or a local VC-1/WMA Pro fixture from FFmpeg FATE."""
        main = r"""
#include "hll/PlayMovie.c"
#include "kiwi.h"
void scene_register_sprite(struct sprite *sp) {}
void scene_unregister_sprite(struct sprite *sp) {}
bool kiwi_prepare_from_memory(int id, uint8_t *buf, size_t size, int group) { return false; }
bool kiwi_play_sound(int id) { return false; }
bool kiwi_stop_sound(int id) { return false; }
bool kiwi_seek_sound(int id, int ms) { return false; }
bool kiwi_unprepare_sound(int id) { return false; }

int main(void) {
    struct string *s = make_string("Rance6OP.mpg", strlen("Rance6OP.mpg"));
    uint32_t seq = movie_get_playback_seq();
    assert(PlayMovie_Init() && PlayMovie_Load(s));
    assert(!movie_has_active_playback());
    assert(movie_get_width(mc) > 0 && movie_get_height(mc) > 0);
    assert(PlayMovie_Play() && PlayMovie_IsPlay());
    assert(movie_get_playback_seq() == seq + 1 && movie_has_active_playback());
    assert(audio && audio->sample.frequency == 44100);
    movie_on_background(true);
    ticks += 5000;
    movie_on_background(false);
    assert(movie_get_position(mc) == 0);

    unsigned blocks = 0;
    double next_block = ticks;
    for (int i = 0; i < 10000 && PlayMovie_IsPlay(); i++, ticks++) {
        if (!audio || ticks < next_block)
            continue;
        if (audio->callback(&audio->sample, audio->userdata) == STS_STREAM_COMPLETE) {
            audio = NULL;
            continue;
        }
        assert(audio->sample.length && audio->sample.data);
        next_block += audio->sample.length * 500.0 / audio->sample.frequency;
        blocks++;
    }
    assert(blocks > 10 && gfx_swap_calls > 10);
    assert(movie_is_end(mc) && !movie_has_active_playback());
    PlayMovie_Release();

    assert(PlayMovie_Load(s) && PlayMovie_Play());
    assert(movie_skip_active() && !audio && !PlayMovie_IsPlay());
    PlayMovie_Release();

    // Unavailable audio device must not hang PlayMovie_IsPlay() or buffer audio packets indefinitely.
    has_audio_clock = false;
    assert(PlayMovie_Load(s) && PlayMovie_Play());
    assert(!audio);
    for (int i = 0; i < 3000 && PlayMovie_IsPlay(); i++, ticks++) {}
    assert(movie_is_end(mc) && !PlayMovie_IsPlay());
    PlayMovie_Release();
    has_audio_clock = true;
    uint32_t seq_after_silent = movie_get_playback_seq();
    // An ASF signature alone must not register an active movie or block the script.
    FILE *fp = fopen(s->text, "wb");
    assert(fp);
    const unsigned char guid[] = {0x30,0x26,0xb2,0x75,0x8e,0x66,0xcf,0x11,
                                  0xa6,0xd9,0x00,0xaa,0x00,0x62,0xce,0x6c};
    assert(fwrite(guid, 1, sizeof(guid), fp) == sizeof(guid));
    fclose(fp);
    assert(PlayMovie_Load(s) && PlayMovie_Play() && !PlayMovie_IsPlay());
    assert(movie_get_playback_seq() == seq_after_silent && !movie_has_active_playback());
    PlayMovie_Release();
    free_string(s);

    // A genuine MPEG program stream should still reach PL_MPEG after the header check.
    s = make_string("original.mpg", strlen("original.mpg"));
    assert(PlayMovie_Load(s) && movie_get_width(mc) == 64 && movie_get_height(mc) == 48);
    assert(PlayMovie_Play() && movie_has_active_playback());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int before = gfx_swap_calls;
    assert(PlayMovie_IsPlay() && gfx_swap_calls > before);
    PlayMovie_Release();
    free_string(s);
    movie_end_session();
    puts("PLAYMOVIE_ASF_OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as td:
            dest = Path(td) / "Rance6OP.mpg"
            if not shutil.which("ffmpeg"):
                self.skipTest("Generating movie test clips requires ffmpeg")
            generate = [
                "ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=s=64x48:r=25",
                "-f", "lavfi", "-i", "sine=sample_rate=44100", "-t", "1", "-ac", "2",
            ]
            if sample := os.environ.get("ALICEHUB_TEST_ASF"):
                shutil.copyfile(sample, dest)
            else:
                subprocess.run([*generate, "-c:v", "wmv2", "-c:a", "wmav2", "-f", "asf", str(dest)], check=True)
            subprocess.run([*generate, "-c:v", "mpeg1video", "-c:a", "mp2", "original.mpg"], cwd=td, check=True)
            self._run_movie_harness(main, "PLAYMOVIE_ASF_OK", cwd=td, sources=[
                ROOT / "src/movie_plmpeg.c", LIBSYS4_SRC / "file.c",
                LIBSYS4_SRC / "string.c", LIBSYS4_SRC / "utfsjis.c",
            ])

    def _run_movie_harness(self, main, expected, cwd=None, sources=()):
        ff_flags = pkg_flags("libavformat", "libavcodec", "libswscale", "libavutil")
        sdl_flags = pkg_flags("sdl2")
        if ff_flags is None or sdl_flags is None:
            self.skipTest("FFmpeg or SDL2 dev libraries not installed")

        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#include "gfx/gl.h"
#include "gfx/gfx.h"
#include "system4.h"
#include "movie.h"
#include "mixer.h"
#include "sprite.h"
#include "sts_mixer.h"
#include "xsystem4.h"

struct config config = { .view_width = 640, .view_height = 480 };

/* Mock GL state tracking */
static GLint cur_unpack_align = 4;
static GLint cur_unpack_row_length = 0;
static GLuint next_tex = 10;
static int tex_image_r8_calls = 0;
static int tex_subimage_r8_calls = 0;
static int seen_row_lengths[16];
static int nr_row_lengths = 0;
static int deleted_tex_count = 0;
static int deleted_prog_count = 0;
static int gfx_render_calls = 0;
static int gfx_swap_calls = 0;
static int gfx_clear_calls = 0;
static int gfx_update_pixels_calls = 0;
static int shader_loads = 0;

/* SDL_GL_GetCurrentContext mock */
SDL_GLContext SDL_GL_GetCurrentContext(void) { return (SDL_GLContext)0x1; }

void glGetIntegerv(GLenum pname, GLint *data) {
    if (pname == GL_UNPACK_ALIGNMENT) *data = cur_unpack_align;
    else if (pname == GL_UNPACK_ROW_LENGTH) *data = cur_unpack_row_length;
    else *data = 0;
}
void glPixelStorei(GLenum pname, GLint param) {
    if (pname == GL_UNPACK_ALIGNMENT) cur_unpack_align = param;
    else if (pname == GL_UNPACK_ROW_LENGTH) cur_unpack_row_length = param;
}
void glGenTextures(GLsizei n, GLuint *textures) {
    for (GLsizei i = 0; i < n; i++) textures[i] = next_tex++;
}
void glDeleteTextures(GLsizei n, const GLuint *textures) { (void)textures; deleted_tex_count += n; }
GLboolean glIsTexture(GLuint t) { return t != 0 ? GL_TRUE : GL_FALSE; }
void glActiveTexture(GLenum u) { (void)u; }
void glBindTexture(GLenum tgt, GLuint t) { (void)tgt; (void)t; }
void glTexParameteri(GLenum tgt, GLenum p, GLint v) { (void)tgt; (void)p; (void)v; }
void glTexImage2D(GLenum tgt, GLint lvl, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum ty, const void *d) {
    (void)tgt; (void)lvl; (void)w; (void)h; (void)b; (void)fmt; (void)ty; (void)d;
    assert(cur_unpack_align == 1);
    if (ifmt == GL_R8) {
        tex_image_r8_calls++;
        if (nr_row_lengths < 16) seen_row_lengths[nr_row_lengths++] = cur_unpack_row_length;
    }
}
void glTexSubImage2D(GLenum tgt, GLint lvl, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum ty, const void *d) {
    (void)tgt; (void)lvl; (void)x; (void)y; (void)w; (void)h; (void)fmt; (void)ty; (void)d;
    assert(cur_unpack_align == 1);
    if (fmt == GL_RED) {
        tex_subimage_r8_calls++;
        if (nr_row_lengths < 16) seen_row_lengths[nr_row_lengths++] = cur_unpack_row_length;
    }
}
void glUseProgram(GLuint p) { (void)p; }
GLint glGetUniformLocation(GLuint p, const GLchar *n) { (void)p; (void)n; return 1; }
void glUniform1i(GLint loc, GLint v) { (void)loc; (void)v; }
GLboolean glIsProgram(GLuint p) { return p != 0 ? GL_TRUE : GL_FALSE; }
void glDeleteProgram(GLuint p) { (void)p; deleted_prog_count++; }

void gfx_load_shader(struct shader *dst, const char *vs, const char *fs) {
    assert(strcmp(fs, "shaders/movie.f.glsl") == 0);
    (void)vs;
    dst->program = 99;
    shader_loads++;
}
void gfx_register_reset_callback(gfx_reset_callback cb, void *user) { (void)cb; (void)user; }
void gfx_unregister_reset_callback(gfx_reset_callback cb, void *user) { (void)cb; (void)user; }
void gfx_clear(void) { gfx_clear_calls++; }
void gfx_swap(void) { gfx_swap_calls++; }
void gfx_render(struct gfx_render_job *job) {
    assert(job && job->shader && job->shader->program == 99);
    if (job->shader->prepare) job->shader->prepare(job, job->data);
    gfx_render_calls++;
}
void gfx_render_texture(struct texture *t, Rectangle *r) { (void)t; (void)r; }
void gfx_init_texture_blank(struct texture *t, int w, int h) { t->handle = 77; t->w = w; t->h = h; }
void gfx_delete_texture(struct texture *t) { if (t) t->handle = 0; }
void gfx_update_texture_with_pixels(struct texture *t, void *p) { (void)t; (void)p; gfx_update_pixels_calls++; }
GLuint gfx_set_framebuffer(GLenum tgt, Texture *t, int x, int y, int w, int h) {
    (void)tgt; (void)t; (void)x; (void)y; (void)w; (void)h; return 5;
}
void gfx_reset_framebuffer(GLenum tgt, GLuint fbo) { (void)tgt; (void)fbo; }

bool scene_is_dirty = false;
static uint32_t ticks = 100;
uint32_t SDL_GetTicks(void) { return ticks; }
static sts_mixer_stream_t *audio;
static bool has_audio_clock = true;
bool mixer_has_audio_clock(void) { return has_audio_clock; }
bool mixer_try_recover_audio_device(void) { return has_audio_clock; }
void mixer_stream_stop_stream(sts_mixer_stream_t *s) { if (s == audio) audio = NULL; }
bool mixer_stream_set_volume_stream(sts_mixer_stream_t *s, int v) { (void)s; (void)v; return true; }
int mixer_stream_play(sts_mixer_stream_t *s, int v) { (void)v; if (!has_audio_clock) return -1; audio = s; return 0; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
char *gamedir_path_icase(const char *p) { return strdup(p); }

#include "movie_ffmpeg.c"

""" + main
        with tempfile.TemporaryDirectory() as td:
            tdp = Path(td)
            (tdp / "gfx").mkdir()
            (tdp / "gfx/gl.h").write_text(
                "typedef unsigned int GLuint;\n"
                "typedef unsigned int GLenum;\n"
                "typedef int GLint;\n"
                "typedef int GLsizei;\n"
                "typedef float GLfloat;\n"
                "typedef unsigned char GLboolean;\n"
                "typedef char GLchar;\n"
                "#define GL_FALSE 0\n"
                "#define GL_TRUE 1\n"
                "#define GL_TEXTURE_2D 0x0DE1\n"
                "#define GL_TEXTURE0 0x84C0\n"
                "#define GL_TEXTURE1 0x84C1\n"
                "#define GL_TEXTURE2 0x84C2\n"
                "#define GL_TEXTURE_MAG_FILTER 0x2800\n"
                "#define GL_TEXTURE_MIN_FILTER 0x2801\n"
                "#define GL_TEXTURE_WRAP_S 0x2802\n"
                "#define GL_TEXTURE_WRAP_T 0x2803\n"
                "#define GL_LINEAR 0x2601\n"
                "#define GL_CLAMP_TO_EDGE 0x812F\n"
                "#define GL_UNPACK_ALIGNMENT 0x0CF5\n"
                "#define GL_UNPACK_ROW_LENGTH 0x0CF2\n"
                "#define GL_R8 0x8229\n"
                "#define GL_RED 0x1903\n"
                "#define GL_UNSIGNED_BYTE 0x1401\n"
                "#define GL_DRAW_FRAMEBUFFER 0x8CA9\n"
                "void glGetIntegerv(GLenum, GLint *);\n"
                "void glPixelStorei(GLenum, GLint);\n"
                "void glGenTextures(GLsizei, GLuint *);\n"
                "void glDeleteTextures(GLsizei, const GLuint *);\n"
                "GLboolean glIsTexture(GLuint);\n"
                "void glActiveTexture(GLenum);\n"
                "void glBindTexture(GLenum, GLuint);\n"
                "void glTexParameteri(GLenum, GLenum, GLint);\n"
                "void glTexImage2D(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);\n"
                "void glTexSubImage2D(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);\n"
                "void glUseProgram(GLuint);\n"
                "GLint glGetUniformLocation(GLuint, const GLchar *);\n"
                "void glUniform1i(GLint, GLint);\n"
                "GLboolean glIsProgram(GLuint);\n"
                "void glDeleteProgram(GLuint);\n",
                encoding="utf-8",
            )
            harness_c = tdp / "movie_ffmpeg_test.c"
            harness_c.write_text(harness, encoding="utf-8")
            exe = tdp / "movie_ffmpeg_test"
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter",
                f"-I{tdp}", f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{LIBSYS4_INC}", "-I/usr/include/cglm",
                "-DHAVE_FFMPEG_ASF", str(harness_c), *sources,
                str(LIBSYS4_SRC / "system.c"),
                *ff_flags, *sdl_flags, "-lz", "-lm", "-o", str(exe),
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(exe)], text=True, cwd=cwd, timeout=20)
            self.assertEqual(out.strip().splitlines()[-1], expected)


if __name__ == "__main__":
    unittest.main()
