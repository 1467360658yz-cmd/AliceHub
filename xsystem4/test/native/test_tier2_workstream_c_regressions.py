"""Regression tests for Tier 2 Workstream C:
1. xsystem35 transition effect draw-call batching (sdl_compat.h + effect.c):
   - Massive draw-call reduction across all 8 batched effect families
   - Strict [0.0, 1.0] UV bounds, finite coordinates, <= 4096 verts/batch (GLES2 16-bit index safety)
   - Sub-rect is_screen_texture == true UV containment (zero bleed)
   - polygon_rotate at progress == 0.5f NaN-free / 0-draw-call safety
   - Software-renderer pixel-by-pixel equivalence vs unbatched reference across gradient textures
2. xsystem4 SACT2 / Chipmunk / Stoat / CGManager LRU CG cache (sprite.c + callers):
   - Hit/miss decode count, mutation isolation across DrawGraph mutation & sprite_free
   - LRU promotion + byte & count eviction
   - Oversized CG bypass preserving warm entries
   - sp->cg_no parity & alias collision safety (zero double-free under ASan+UBSan)
   - <save>, SAVE_CG_ID_TAG, <=0, and file-path bypass
   - asset_cg_archive_gen() invalidation
   - CG_GetMetrics / GetInfo / GetSize hit + miss fallthrough
   - Switch hard-ceiling precedence (applet 8 MiB / 32 entries beats sact_init(32))
   - Caller integration (SACT2, ChipmunkSpriteEngine, CGManager, scene_set_wp, asset_manager, system4, resume)
"""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
REPO = ROOT.parent
LIBSYS4 = ROOT / "subprojects" / "libsys4"
XSYS35_SRC = REPO / "xsystem35" / "src"


def pkg_flags(*pkgs: str, mode: str = "--cflags") -> list[str]:
    if not pkgs:
        return []
    out = subprocess.check_output(["pkg-config", mode, *pkgs], text=True)
    return out.split()


def compile_and_run_c(
    code: str,
    *,
    include_dirs: list[Path] | None = None,
    extra_sources: list[Path] | None = None,
    extra_cflags: list[str] | None = None,
    extra_ldflags: list[str] | None = None,
    env: dict[str, str] | None = None,
    extra_files: dict[str, str] | None = None,
) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        if extra_files:
            for rel, content in extra_files.items():
                p = tmp_path / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(content, encoding="utf-8")
        src = tmp_path / "harness.c"
        src.write_text(code, encoding="utf-8")
        exe = tmp_path / "harness"

        cmd = [
            "gcc",
            "-std=gnu11",
            "-O1",
            "-g",
            "-Wall",
            "-Wno-unused-function",
            "-Wno-pointer-sign",
            "-fsanitize=address,undefined",
            f"-I{tmp_path}",
        ]
        for inc in include_dirs or []:
            cmd.append(f"-I{inc}")
        cmd.extend(extra_cflags or [])
        cmd.append(str(src))
        for s in extra_sources or []:
            cmd.append(str(s))
        cmd.extend(extra_ldflags or [])
        cmd.extend(["-lm", "-o", str(exe)])

        res_c = subprocess.run(cmd, capture_output=True, text=True)
        if res_c.returncode != 0:
            raise AssertionError(
                f"Compile failed ({res_c.returncode}):\nCMD: {' '.join(cmd)}\nSTDERR:\n{res_c.stderr}"
            )

        run_env = dict(env) if env else None
        res_r = subprocess.run([str(exe)], capture_output=True, text=True, env=run_env)
        if res_r.returncode != 0:
            raise AssertionError(
                f"Runtime failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}"
            )
        return res_r.stdout


def extract_function(rel_path: str, func_name: str) -> str:
    text = (ROOT / rel_path).read_text(encoding="utf-8").replace("\r\n", "\n")
    m = re.search(rf"^[ \t]*(?:static[ \t]+)?[\w \t\*]+\b{re.escape(func_name)}\s*\(", text, re.M)
    if not m:
        raise AssertionError(f"Function {func_name} not found in {rel_path}")
    start = m.start()
    brace_open = text.index("{", m.end())
    depth = 0
    for i in range(brace_open, len(text)):
        c = text[i]
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return text[start : i + 1]
    raise AssertionError(f"Unclosed brace for {func_name} in {rel_path}")


class Tier2WorkstreamCRegressionTests(unittest.TestCase):
    def test_xsystem35_effect_draw_calls_uv_bounds_subrect_and_pixel_equivalence(self) -> None:
        """Verify xsystem35 batched effects: draw-call counts, [0,1] UVs, sub-rect containment, NaN-free 0.5f, and pixel parity."""
        config_h = """
#define PACKAGE "xsystem35"
#define VERSION "test"
#define XSYSTEM35_SDL_VERSION 2
"""
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include <SDL.h>

static int g_copy_calls = 0;
static int g_geom_calls = 0;
static int g_max_verts_per_call = 0;
static int g_uv_violations = 0;
static int g_nan_violations = 0;
static bool g_check_subrect_uv = false;
static SDL_Texture *g_subrect_tx = NULL;
static float g_sub_u0 = 0.0f, g_sub_u1 = 1.0f, g_sub_v0 = 0.0f, g_sub_v1 = 1.0f;
static int g_subrect_uv_violations = 0;

static void reset_counters(void) {
    g_copy_calls = 0;
    g_geom_calls = 0;
    g_max_verts_per_call = 0;
    g_uv_violations = 0;
    g_nan_violations = 0;
    g_subrect_uv_violations = 0;
}

static int hooked_SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *tx, const SDL_Rect *sr, const SDL_Rect *dr) {
    g_copy_calls++;
    return SDL_RenderCopy(r, tx, sr, dr);
}

static int hooked_SDL_RenderGeometry(SDL_Renderer *r, SDL_Texture *tx,
        const SDL_Vertex *verts, int num_verts, const int *indices, int num_indices) {
    g_geom_calls++;
    if (num_verts > g_max_verts_per_call)
        g_max_verts_per_call = num_verts;
    assert(num_verts <= 4096);
    if (tx) {
        for (int i = 0; i < num_verts; i++) {
            float px = verts[i].position.x;
            float py = verts[i].position.y;
            float u = verts[i].tex_coord.x;
            float v = verts[i].tex_coord.y;
            if (!isfinite(px) || !isfinite(py) || !isfinite(u) || !isfinite(v))
                g_nan_violations++;
            if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
                g_uv_violations++;
            if (g_check_subrect_uv && tx == g_subrect_tx) {
                if (u < g_sub_u0 - 1e-5f || u > g_sub_u1 + 1e-5f ||
                    v < g_sub_v0 - 1e-5f || v > g_sub_v1 + 1e-5f) {
                    g_subrect_uv_violations++;
                }
            }
        }
    }
    return SDL_RenderGeometry(r, tx, verts, num_verts, indices, num_indices);
}

// Redirect calls inside sdl_compat.h + effect.c to our instrumentation hooks.
#define SDL_RenderCopy hooked_SDL_RenderCopy
#define SDL_RenderGeometry hooked_SDL_RenderGeometry
#include "sdl_compat.h"
#include "effect.c"
#undef SDL_RenderCopy
#undef SDL_RenderGeometry

SDL_Renderer *gfx_renderer;
SDL_Texture *gfx_texture;
surface_t *gfx_dibinfo;
SDL_Surface *main_surface;
int view_w, view_h;

static void (*g_redraw)(void *);
static void *g_redraw_arg;

void gfx_setRedrawHandler(void (*handler)(void *), void *arg) {
    g_redraw = handler;
    g_redraw_arg = arg;
}

void gfx_updateScreen(void) {
    if (g_redraw)
        g_redraw(g_redraw_arg);
}

void gfx_requestRedraw(void) {
    gfx_updateScreen();
}

SDL_Surface *gfx_createSurfaceView(SDL_Surface *sf, int x, int y, int w, int h) {
    return sdl_CreateSurfaceFrom(w, h, sdl_SurfaceFormat(sf), PIXEL_AT(sf, x, y), sf->pitch);
}

SDL_Surface *gfx_dib_to_surface_with_alpha(int x, int y, int w, int h) {
    SDL_Surface *sf = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    assert(sf);
    for (int py = 0; py < h; py++) {
        Uint32 *src_row = (Uint32 *)PIXEL_AT(gfx_dibinfo->sdl_surface, x, y + py);
        Uint32 *dst_row = (Uint32 *)PIXEL_AT(sf, 0, py);
        for (int px = 0; px < w; px++) {
            Uint8 r, g, b;
            sdl_GetSurfaceRGB(src_row[px], gfx_dibinfo->sdl_surface, &r, &g, &b);
            Uint8 a = (Uint8)(((px + py) & 1) ? 200 : 120);
            dst_row[px] = SDL_MapSurfaceRGBA(sf, r, g, b, a);
        }
    }
    SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_BLEND);
    return sf;
}

SDL_Surface *gfx_dib_to_surface_colorkey(int x, int y, int w, int h, int col) {
    SDL_Surface *sf = sdl_CreateSurface(w, h, SDL_PIXELFORMAT_ARGB8888);
    assert(sf);
    Uint32 key = (Uint32)col & 0x00ffffffu;
    for (int py = 0; py < h; py++) {
        Uint32 *src_row = (Uint32 *)PIXEL_AT(gfx_dibinfo->sdl_surface, x, y + py);
        Uint32 *dst_row = (Uint32 *)PIXEL_AT(sf, 0, py);
        for (int px = 0; px < w; px++) {
            Uint8 r, g, b;
            sdl_GetSurfaceRGB(src_row[px], gfx_dibinfo->sdl_surface, &r, &g, &b);
            Uint32 rgb = ((Uint32)r << 16) | ((Uint32)g << 8) | b;
            if (rgb == key)
                dst_row[px] = SDL_MapSurfaceRGBA(sf, 0, 0, 0, 0);
            else
                dst_row[px] = SDL_MapSurfaceRGBA(sf, r, g, b, 255);
        }
    }
    SDL_SetSurfaceBlendMode(sf, SDL_BLENDMODE_BLEND);
    return sf;
}

void sys_error(char *format, ...) {
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    exit(1);
}

void sys_message(int level, char *format, ...) {
    (void)level;
    (void)format;
}

static void fill_gradient(SDL_Surface *sf, int seed) {
    for (int y = 0; y < sf->h; y++) {
        Uint32 *row = (Uint32 *)PIXEL_AT(sf, 0, y);
        for (int x = 0; x < sf->w; x++) {
            Uint8 r = (Uint8)((x * 7 + y * 3 + seed * 41) & 255);
            Uint8 g = (Uint8)((x * 5 + y * 11 + seed * 73) & 255);
            Uint8 b = (Uint8)((x * 13 + y * 2 + seed * 19) & 255);
            row[x] = SDL_MapSurfaceRGB(sf, r, g, b);
        }
    }
}

static void check_draw_call_counts_640x480(void) {
    const int W = 640, H = 480;
    view_w = W;
    view_h = H;
    main_surface = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
    gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);
    assert(main_surface && gfx_renderer);

    SDL_Surface *old_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *new_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
    fill_gradient(old_sf, 1);
    fill_gradient(new_sf, 2);
    surface_t old_as = { .sdl_surface = old_sf };
    surface_t new_as = { .sdl_surface = new_sf };
    SDL_Rect rect = { 0, 0, W, H };

    // 1. EFFECT_ZIGZAG_CROSSFADE: 2,242 -> 6 draw calls/frame (4 batched wave warps + 2 composites)
    {
        struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, EFFECT_ZIGZAG_CROSSFADE);
        reset_counters();
        effect_step(eff, 0.25f);
        assert(g_geom_calls == 4);
        assert(g_copy_calls == 2);
        assert(g_uv_violations == 0 && g_nan_violations == 0);
        effect_finish(eff);
    }

    // 2. EFFECT_POLYGON_ROTATE_{Y,Y_CW,X,X_CW}: 1 call at 0.25f, 0 calls & 0 NaNs at 0.5f!
    {
        enum effect_type rots[4] = {
            EFFECT_POLYGON_ROTATE_Y, EFFECT_POLYGON_ROTATE_Y_CW,
            EFFECT_POLYGON_ROTATE_X, EFFECT_POLYGON_ROTATE_X_CW
        };
        for (int i = 0; i < 4; i++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, rots[i]);
            reset_counters();
            effect_step(eff, 0.25f);
            assert(g_geom_calls == 1 && g_copy_calls == 0);
            assert(g_uv_violations == 0 && g_nan_violations == 0);

            reset_counters();
            effect_step(eff, 0.5f);
            assert(g_geom_calls == 0 && g_copy_calls == 0);
            assert(g_uv_violations == 0 && g_nan_violations == 0);
            effect_finish(eff);
        }
    }

    // 3. EFFECT_SKIP_LINE_{UP_DOWN,LR_RL}: 2 calls/frame (1 tx_old + 1 batched tx_new)
    {
        enum effect_type skips[2] = { EFFECT_SKIP_LINE_UP_DOWN, EFFECT_SKIP_LINE_LR_RL };
        for (int i = 0; i < 2; i++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, skips[i]);
            reset_counters();
            effect_step(eff, 0.5f);
            assert(g_copy_calls == 1 && g_geom_calls == 1);
            assert(g_uv_violations == 0 && g_nan_violations == 0);
            effect_finish(eff);
        }
    }

    // 4. EFFECT_CIRCLE_WIPE_{OUT,IN}: 2 calls/frame
    {
        enum effect_type cw[2] = { EFFECT_CIRCLE_WIPE_OUT, EFFECT_CIRCLE_WIPE_IN };
        for (int i = 0; i < 2; i++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, cw[i]);
            reset_counters();
            effect_step(eff, 0.5f);
            assert(g_copy_calls == 1 && g_geom_calls == 1);
            assert(g_uv_violations == 0 && g_nan_violations == 0);
            effect_finish(eff);
        }
    }

    // 5. EFFECT_RASTER_BLEND: 1 call/frame (down from 480)
    {
        gfx_dibinfo = &new_as;
        struct effect *eff = sprite_effect_init(&rect, 0, 0, 0, 0, -1, EFFECT_RASTER_BLEND);
        reset_counters();
        effect_step(eff, 0.5f);
        assert(g_copy_calls == 0 && g_geom_calls == 1);
        assert(g_uv_violations == 0 && g_nan_violations == 0);
        effect_finish(eff);
        gfx_dibinfo = NULL;
    }

    // 6. EFFECT_CROSSFADE_{DOWN,UP,LR,RL,UP_DOWN,LR_RL}: 3 calls (or <=5 for split halves), down from 256!
    {
        enum effect_type cfs[6] = {
            EFFECT_CROSSFADE_DOWN, EFFECT_CROSSFADE_UP, EFFECT_CROSSFADE_LR,
            EFFECT_CROSSFADE_RL, EFFECT_CROSSFADE_UP_DOWN, EFFECT_CROSSFADE_LR_RL
        };
        for (int i = 0; i < 6; i++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, cfs[i]);
            reset_counters();
            effect_step(eff, 0.5f);
            if (i < 4) {
                assert(g_geom_calls == 1);
                assert(g_copy_calls + g_geom_calls <= 3);
            } else {
                assert(g_geom_calls == 2);
                assert(g_copy_calls + g_geom_calls <= 5);
            }
            assert(g_uv_violations == 0 && g_nan_violations == 0);
            effect_finish(eff);
        }
    }

    // 7. EFFECT_BLIND_{DOWN,UP,LR,RL,UP_DOWN,DOWN_LR}: 2 calls/frame (shared quad_batch!)
    {
        enum effect_type blinds[6] = {
            EFFECT_BLIND_DOWN, EFFECT_BLIND_UP, EFFECT_BLIND_LR,
            EFFECT_BLIND_RL, EFFECT_BLIND_UP_DOWN, EFFECT_BLIND_DOWN_LR
        };
        for (int i = 0; i < 6; i++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, blinds[i]);
            reset_counters();
            effect_step(eff, 0.5f);
            assert(g_copy_calls == 1 && g_geom_calls == 1);
            assert(g_uv_violations == 0 && g_nan_violations == 0);
            effect_finish(eff);
        }
    }

    // 8. EFFECT_DITHERING_{FADE,WHITE}{OUT,IN}: 2 calls/frame (down from 17!)
    {
        enum effect_type dith[4] = {
            EFFECT_DITHERING_FADEOUT, EFFECT_DITHERING_FADEIN,
            EFFECT_DITHERING_WHITEOUT, EFFECT_DITHERING_WHITEIN
        };
        for (int i = 0; i < 4; i++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, dith[i]);
            reset_counters();
            effect_step(eff, 0.5f);
            assert(g_copy_calls == 1 && g_geom_calls == 1);
            assert(g_uv_violations == 0 && g_nan_violations == 0);
            effect_finish(eff);
        }
    }

    SDL_DestroySurface(old_sf);
    SDL_DestroySurface(new_sf);
    SDL_DestroyRenderer(gfx_renderer);
    SDL_DestroySurface(main_surface);
}

// Reference unbatched draw helpers (direct SDL_RenderCopy + original linear circle scan,
// with proportional src/dst clipping against texture bounds so out-of-bounds strips don't stretch).
static void ref_render_effect(SDL_Renderer *r, SDL_Texture *tx, const SDL_Rect *sr, const SDL_Rect *dr) {
    if (!sr || !dr) {
        SDL_RenderCopy(r, tx, sr, dr);
        return;
    }
    int tw = 0, th = 0;
    SDL_QueryTexture(tx, NULL, NULL, &tw, &th);
    SDL_Rect bounds = { 0, 0, tw, th };
    SDL_Rect csr;
    if (!SDL_IntersectRect(sr, &bounds, &csr) || csr.w <= 0 || csr.h <= 0 || sr->w <= 0 || sr->h <= 0)
        return;
    SDL_Rect cdr = *dr;
    if (csr.x != sr->x || csr.w != sr->w) {
        float sx = (float)dr->w / (float)sr->w;
        cdr.x = dr->x + (int)((csr.x - sr->x) * sx);
        cdr.w = (int)(csr.w * sx);
    }
    if (csr.y != sr->y || csr.h != sr->h) {
        float sy = (float)dr->h / (float)sr->h;
        cdr.y = dr->y + (int)((csr.y - sr->y) * sy);
        cdr.h = (int)(csr.h * sy);
    }
    if (cdr.w > 0 && cdr.h > 0)
        SDL_RenderCopy(r, tx, &csr, &cdr);
}

static void ref_crossfade_sub(SDL_Renderer *r, SDL_Rect *rect, SDL_Texture *tx, int tx_x, int tx_y,
        float progress, int band_width, bool lr, bool flip) {
    int maxstep = (lr ? rect->w : rect->h) + band_width;
    int band_top = maxstep * progress - band_width;
    if (band_top > 0) {
        SDL_Rect sr = {0, 0, rect->w, rect->h};
        *(lr ? &sr.w : &sr.h) = band_top;
        if (flip) { if (lr) flip_rect_h(&sr, rect->w); else flip_rect_v(&sr, rect->h); }
        SDL_Rect dr = sr;
        move_rect(&sr, tx_x, tx_y);
        move_rect(&dr, rect->x, rect->y);
        ref_render_effect(r, tx, &sr, &dr);
    }
    SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < band_width; i++) {
        SDL_Rect sr;
        if (lr) {
            int x = band_top + i;
            if (x < 0 || x >= rect->w) continue;
            sr = (SDL_Rect){x, 0, 1, rect->h};
            if (flip) flip_rect_h(&sr, rect->w);
        } else {
            int y = band_top + i;
            if (y < 0 || y >= rect->h) continue;
            sr = (SDL_Rect){0, y, rect->w, 1};
            if (flip) flip_rect_v(&sr, rect->h);
        }
        SDL_Rect dr = sr;
        move_rect(&sr, tx_x, tx_y);
        move_rect(&dr, rect->x, rect->y);
        SDL_SetTextureAlphaMod(tx, 255 - (i + 1) * (256 / band_width));
        ref_render_effect(r, tx, &sr, &dr);
    }
    SDL_SetTextureAlphaMod(tx, 255);
    SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_NONE);
}

static void ref_blind_vdraw(SDL_Renderer *r, float progress, SDL_Rect *rect, SDL_Texture *tx, int offset_y, bool flip) {
    const int N = 16;
    int nr_bands = rect->h / N + N - 1;
    int step = nr_bands * progress;
    int top = (step - (N - 1)) * N;
    if (top > 0) {
        if (top > rect->h) top = rect->h;
        SDL_Rect sr = {0, 0, rect->w, top};
        if (flip) flip_rect_v(&sr, rect->h);
        SDL_Rect dr = sr;
        move_rect(&dr, rect->x, rect->y);
        sr.y += offset_y;
        ref_render_effect(r, tx, &sr, &dr);
    }
    for (int i = 1; i < N; i++) {
        int y = (step - i) * N;
        if (y < 0 || y >= rect->h) continue;
        SDL_Rect sr = {0, y, rect->w, i};
        if (flip) flip_rect_v(&sr, rect->h);
        SDL_Rect dr = sr;
        move_rect(&dr, rect->x, rect->y);
        sr.y += offset_y;
        ref_render_effect(r, tx, &sr, &dr);
    }
}

static void ref_draw_effect(SDL_Renderer *r, SDL_Texture *tx_old, SDL_Texture *tx_new,
        SDL_Rect dst_rect, enum effect_type type, float progress) {
    switch (type) {
    case EFFECT_SKIP_LINE_UP_DOWN:
    case EFFECT_SKIP_LINE_LR_RL:
        ref_render_effect(r, tx_old, NULL, &dst_rect);
        if (type == EFFECT_SKIP_LINE_UP_DOWN) {
            int h = dst_rect.h * progress;
            SDL_Rect sr = {0, 0, dst_rect.w, 1}, dr = dst_rect;
            dr.h = 1;
            int bottom = (dst_rect.h - 1) | 1;
            for (int y = 0; y < h; y += 2) {
                sr.y = y; dr.y = dst_rect.y + y;
                ref_render_effect(r, tx_new, &sr, &dr);
                if (y == 0 && (dst_rect.h & 1)) continue;
                sr.y = bottom - y; dr.y = dst_rect.y + bottom - y;
                ref_render_effect(r, tx_new, &sr, &dr);
            }
        } else {
            int w = dst_rect.w * progress;
            SDL_Rect sr = {0, 0, 1, dst_rect.h}, dr = dst_rect;
            dr.w = 1;
            int right = (dst_rect.w - 1) | 1;
            for (int x = 0; x < w; x += 2) {
                sr.x = x; dr.x = dst_rect.x + x;
                ref_render_effect(r, tx_new, &sr, &dr);
                if (x == 0 && (dst_rect.w & 1)) continue;
                sr.x = right - x; dr.x = dst_rect.x + right - x;
                ref_render_effect(r, tx_new, &sr, &dr);
            }
        }
        break;
    case EFFECT_CIRCLE_WIPE_OUT:
    case EFFECT_CIRCLE_WIPE_IN: {
        SDL_Texture *bg = tx_old, *fg = tx_new;
        if (type == EFFECT_CIRCLE_WIPE_IN) { bg = tx_new; fg = tx_old; progress = 1.f - progress; }
        ref_render_effect(r, bg, NULL, &dst_rect);
        int hw = dst_rect.w / 2, hh = dst_rect.h / 2;
        int rad = sqrtf(hw * hw + hh * hh) * progress;
        for (int y = -rad; y < rad; y++) {
            if (y < -hh || y >= hh) continue;
            for (int x = max(-rad, -hw); x < 0; x++) {
                if (y * y + x * x <= rad * rad) {
                    SDL_Rect sr = {hw + x, hh + y, -2 * x, 1};
                    SDL_Rect dr = {dst_rect.x + hw + x, dst_rect.y + hh + y, -2 * x, 1};
                    ref_render_effect(r, fg, &sr, &dr);
                    break;
                }
            }
        }
        break;
    }
    case EFFECT_CROSSFADE_DOWN:
    case EFFECT_CROSSFADE_UP:
    case EFFECT_CROSSFADE_LR:
    case EFFECT_CROSSFADE_RL:
    case EFFECT_CROSSFADE_UP_DOWN:
    case EFFECT_CROSSFADE_LR_RL:
        ref_render_effect(r, tx_old, NULL, &dst_rect);
        if (type == EFFECT_CROSSFADE_DOWN) ref_crossfade_sub(r, &dst_rect, tx_new, 0, 0, progress, 254, false, false);
        else if (type == EFFECT_CROSSFADE_UP) ref_crossfade_sub(r, &dst_rect, tx_new, 0, 0, progress, 254, false, true);
        else if (type == EFFECT_CROSSFADE_LR) ref_crossfade_sub(r, &dst_rect, tx_new, 0, 0, progress, 254, true, false);
        else if (type == EFFECT_CROSSFADE_RL) ref_crossfade_sub(r, &dst_rect, tx_new, 0, 0, progress, 254, true, true);
        else if (type == EFFECT_CROSSFADE_UP_DOWN) {
            SDL_Rect dr = dst_rect; int th = dr.h / 2; dr.h = th;
            ref_crossfade_sub(r, &dr, tx_new, 0, 0, progress, 127, false, true);
            dr.y += th; dr.h = dst_rect.h - th;
            ref_crossfade_sub(r, &dr, tx_new, 0, th, progress, 127, false, false);
        } else {
            SDL_Rect dr = dst_rect; int lw = dr.w / 2; dr.w = lw;
            ref_crossfade_sub(r, &dr, tx_new, 0, 0, progress, 127, true, true);
            dr.x += lw; dr.w = dst_rect.w - lw;
            ref_crossfade_sub(r, &dr, tx_new, lw, 0, progress, 127, true, false);
        }
        break;
    case EFFECT_BLIND_DOWN:
    case EFFECT_BLIND_UP:
    case EFFECT_BLIND_LR:
    case EFFECT_BLIND_RL:
    case EFFECT_BLIND_UP_DOWN:
    case EFFECT_BLIND_DOWN_LR: {
        const int N = 16;
        ref_render_effect(r, tx_old, NULL, &dst_rect);
        if (type == EFFECT_BLIND_DOWN || type == EFFECT_BLIND_UP || type == EFFECT_BLIND_DOWN_LR)
            ref_blind_vdraw(r, progress, &dst_rect, tx_new, 0, type == EFFECT_BLIND_UP);
        if (type == EFFECT_BLIND_UP_DOWN) {
            SDL_Rect top_r = dst_rect; top_r.h = top_r.h / (N * 2) * N;
            ref_blind_vdraw(r, progress, &top_r, tx_new, 0, false);
            SDL_Rect bot_r = dst_rect; bot_r.y += top_r.h; bot_r.h -= top_r.h;
            ref_blind_vdraw(r, progress, &bot_r, tx_new, top_r.h, true);
        }
        if (type == EFFECT_BLIND_LR || type == EFFECT_BLIND_RL || type == EFFECT_BLIND_DOWN_LR) {
            int nr_bands = dst_rect.w / N + N - 1;
            int step = nr_bands * progress;
            int lhs = (step - (N - 1)) * N;
            if (lhs > 0) {
                if (lhs > dst_rect.w) lhs = dst_rect.w;
                SDL_Rect sr = {0, 0, lhs, dst_rect.h};
                if (type == EFFECT_BLIND_RL) flip_rect_h(&sr, dst_rect.w);
                SDL_Rect dr = sr; move_rect(&dr, dst_rect.x, dst_rect.y);
                ref_render_effect(r, tx_new, &sr, &dr);
            }
            for (int i = 1; i < N; i++) {
                int x = (step - i) * N;
                if (x < 0 || x >= dst_rect.w) continue;
                SDL_Rect sr = {x, 0, i, dst_rect.h};
                if (type == EFFECT_BLIND_RL) flip_rect_h(&sr, dst_rect.w);
                SDL_Rect dr = sr; move_rect(&dr, dst_rect.x, dst_rect.y);
                ref_render_effect(r, tx_new, &sr, &dr);
            }
        }
        break;
    }
    case EFFECT_ZIGZAG_CROSSFADE: {
        SDL_Texture *t1 = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, dst_rect.w, dst_rect.h);
        SDL_Texture *t2 = SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, dst_rect.w, dst_rect.h);
        float amp = (progress < 0.5f ? progress : 1.f - progress) * 80;
        float len = (progress < 0.5f ? progress : 1.f - progress) * 20;
        float phase = progress * 10;
        SDL_Texture *srcs[2] = { tx_old, tx_new };
        for (int pass = 0; pass < 2; pass++) {
            SDL_SetRenderTarget(r, t1);
            SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
            SDL_RenderClear(r);
            for (int y = 0; y < dst_rect.h; y++) {
                SDL_Rect sr = {0, y, dst_rect.w, 1};
                SDL_Rect dr = {sinf(phase + y * (2 * M_PIf / 360 * len)) * amp, y, dst_rect.w, 1};
                ref_render_effect(r, srcs[pass], &sr, &dr);
            }
            SDL_SetRenderTarget(r, t2);
            SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
            SDL_RenderClear(r);
            for (int x = 0; x < dst_rect.w; x++) {
                SDL_Rect sr = {x, 0, 1, dst_rect.h};
                SDL_Rect dr = {x, sinf(phase + x * (2 * M_PIf / 360 * len)) * amp, 1, dst_rect.h};
                ref_render_effect(r, t1, &sr, &dr);
            }
            SDL_SetRenderTarget(r, NULL);
            if (pass == 1) {
                SDL_SetTextureBlendMode(t2, SDL_BLENDMODE_BLEND);
                SDL_SetTextureAlphaMod(t2, progress * 255);
            }
            ref_render_effect(r, t2, NULL, &dst_rect);
            if (pass == 1) {
                SDL_SetTextureBlendMode(t2, SDL_BLENDMODE_NONE);
            }
        }
        SDL_DestroyTexture(t1);
        SDL_DestroyTexture(t2);
        break;
    }
    case EFFECT_DITHERING_FADEOUT:
    case EFFECT_DITHERING_FADEIN:
    case EFFECT_DITHERING_WHITEOUT:
    case EFFECT_DITHERING_WHITEIN: {
        static const int dx[16] = {0,2,2,0,1,3,3,1,1,3,3,1,0,2,2,0};
        static const int dy[16] = {0,2,0,2,1,3,1,3,0,2,0,2,1,3,1,3};
        SDL_Texture *base = (type == EFFECT_DITHERING_FADEOUT || type == EFFECT_DITHERING_WHITEOUT) ? tx_old : tx_new;
        int val = (type == EFFECT_DITHERING_FADEOUT || type == EFFECT_DITHERING_FADEIN) ? 0 : 255;
        Uint32 col = 0xff000000u | (Uint32)(val << 16) | (Uint32)(val << 8) | (Uint32)val;
        Uint32 *px = calloc((size_t)dst_rect.w * dst_rect.h, sizeof(Uint32));
        for (int y = 0; y < dst_rect.h; y += 4)
            for (int x = 0; x < dst_rect.w; x += 4)
                px[y * dst_rect.w + x] = col;
        SDL_Texture *pat = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, dst_rect.w, dst_rect.h);
        SDL_UpdateTexture(pat, NULL, px, dst_rect.w * 4);
        free(px);
        SDL_SetTextureBlendMode(pat, SDL_BLENDMODE_BLEND);
        ref_render_effect(r, base, NULL, &dst_rect);
        if (type == EFFECT_DITHERING_FADEIN || type == EFFECT_DITHERING_WHITEIN)
            progress = 1.f - progress;
        int level = roundf(progress * 16);
        for (int i = 0; i < level && i < 16; i++) {
            SDL_Rect dr = { dst_rect.x + dx[i], dst_rect.y + dy[i], dst_rect.w, dst_rect.h };
            ref_render_effect(r, pat, NULL, &dr);
        }
        SDL_DestroyTexture(pat);
        break;
    }
    default:
        assert(0);
    }
}

static void check_pixel_equivalence(void) {
    const int sizes[][2] = { {160, 120}, {37, 29}, {1, 1}, {1, 9}, {9, 1} };
    const enum effect_type types[] = {
        EFFECT_ZIGZAG_CROSSFADE,
        EFFECT_SKIP_LINE_UP_DOWN,
        EFFECT_SKIP_LINE_LR_RL,
        EFFECT_CIRCLE_WIPE_OUT,
        EFFECT_CIRCLE_WIPE_IN,
        EFFECT_CROSSFADE_DOWN,
        EFFECT_CROSSFADE_UP,
        EFFECT_CROSSFADE_LR,
        EFFECT_CROSSFADE_RL,
        EFFECT_CROSSFADE_UP_DOWN,
        EFFECT_CROSSFADE_LR_RL,
        EFFECT_BLIND_DOWN,
        EFFECT_BLIND_UP,
        EFFECT_BLIND_LR,
        EFFECT_BLIND_RL,
        EFFECT_BLIND_UP_DOWN,
        EFFECT_BLIND_DOWN_LR,
        EFFECT_DITHERING_FADEOUT,
        EFFECT_DITHERING_FADEIN,
        EFFECT_DITHERING_WHITEOUT,
        EFFECT_DITHERING_WHITEIN,
    };
    const float ps[] = { 0.f, 0.25f, 0.5f, 0.75f, 1.f };

    for (size_t s = 0; s < sizeof(sizes) / sizeof(*sizes); s++) {
        int W = sizes[s][0], H = sizes[s][1];
        view_w = W;
        view_h = H;
        main_surface = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
        gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);
        SDL_Surface *ref_surface = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
        SDL_Renderer *ref_renderer = SDL_CreateSoftwareRenderer(ref_surface);

        SDL_Surface *old_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
        SDL_Surface *new_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
        fill_gradient(old_sf, 3);
        fill_gradient(new_sf, 7);
        SDL_Texture *ref_old = SDL_CreateTextureFromSurface(ref_renderer, old_sf);
        SDL_Texture *ref_new = SDL_CreateTextureFromSurface(ref_renderer, new_sf);
        surface_t old_as = { .sdl_surface = old_sf };
        surface_t new_as = { .sdl_surface = new_sf };
        SDL_Rect rect = { 0, 0, W, H };

        for (size_t t = 0; t < sizeof(types) / sizeof(*types); t++) {
            struct effect *eff = effect_init(&rect, &old_as, 0, 0, &new_as, 0, 0, types[t]);
            for (size_t p = 0; p < sizeof(ps) / sizeof(*ps); p++) {
                SDL_SetRenderDrawColor(gfx_renderer, 0, 0, 0, 255);
                SDL_RenderClear(gfx_renderer);
                effect_step(eff, ps[p]);
                SDL_RenderPresent(gfx_renderer);

                SDL_SetRenderDrawColor(ref_renderer, 0, 0, 0, 255);
                SDL_RenderClear(ref_renderer);
                ref_draw_effect(ref_renderer, ref_old, ref_new, rect, types[t], ps[p]);
                SDL_RenderPresent(ref_renderer);

                for (int y = 0; y < H; y++) {
                    for (int x = 0; x < W; x++) {
                        Uint32 got = *(Uint32 *)PIXEL_AT(main_surface, x, y) & 0xffffffu;
                        Uint32 exp = *(Uint32 *)PIXEL_AT(ref_surface, x, y) & 0xffffffu;
                        if (got != exp) {
                            fprintf(stderr, "Pixel mismatch type=%d size=%dx%d p=%f at (%d,%d): got=%06x exp=%06x\n",
                                (int)types[t], W, H, ps[p], x, y, got, exp);
                            abort();
                        }
                    }
                }
            }
            effect_finish(eff);
        }

        // Also test EFFECT_RASTER_BLEND pixel equivalence with alpha surface!
        {
            gfx_dibinfo = &new_as;
            struct effect *eff = sprite_effect_init(&rect, 0, 0, 0, 0, -1, EFFECT_RASTER_BLEND);
            SDL_Surface *sp_sf = gfx_dib_to_surface_with_alpha(0, 0, W, H);
            SDL_Texture *ref_sp = SDL_CreateTextureFromSurface(ref_renderer, sp_sf);
            SDL_DestroySurface(sp_sf);

            for (size_t p = 0; p < sizeof(ps) / sizeof(*ps); p++) {
                SDL_SetRenderDrawColor(gfx_renderer, 40, 80, 120, 255);
                SDL_RenderClear(gfx_renderer);
                effect_step(eff, ps[p]);
                SDL_RenderPresent(gfx_renderer);

                SDL_SetRenderDrawColor(ref_renderer, 40, 80, 120, 255);
                SDL_RenderClear(ref_renderer);
                SDL_Rect s_rect = {0, 0, W, 1}, d_rect = {0, 0, W, 1};
                for (int y = 0; y < H; y++) {
                    float tt = 1.f - 4.f * ps[p] + 3.f * y / H;
                    d_rect.x = (tt < 0 ? 0 : sinf(2 * M_PIf * tt) * 50);
                    SDL_RenderCopy(ref_renderer, ref_sp, &s_rect, &d_rect);
                    s_rect.y++; d_rect.y++;
                }
                SDL_RenderPresent(ref_renderer);

                for (int y = 0; y < H; y++)
                    for (int x = 0; x < W; x++)
                        assert((*(Uint32 *)PIXEL_AT(main_surface, x, y) & 0xffffffu)
                            == (*(Uint32 *)PIXEL_AT(ref_surface, x, y) & 0xffffffu));
            }
            SDL_DestroyTexture(ref_sp);
            effect_finish(eff);
            gfx_dibinfo = NULL;
        }

        SDL_DestroyTexture(ref_old);
        SDL_DestroyTexture(ref_new);
        SDL_DestroySurface(old_sf);
        SDL_DestroySurface(new_sf);
        SDL_DestroyRenderer(ref_renderer);
        SDL_DestroySurface(ref_surface);
        SDL_DestroyRenderer(gfx_renderer);
        SDL_DestroySurface(main_surface);
    }
}

static void check_subrect_screen_texture_uv_and_bleed(void) {
    const int W = 128, H = 96;
    SDL_Rect sub = { 25, 19, 37, 29 };
    view_w = W;
    view_h = H;
    main_surface = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
    gfx_renderer = SDL_CreateSoftwareRenderer(main_surface);

    SDL_Surface *screen_sf = sdl_CreateSurface(W, H, SDL_PIXELFORMAT_XRGB8888);
    SDL_Surface *other_sf = sdl_CreateSurface(sub.w, sub.h, SDL_PIXELFORMAT_XRGB8888);
    SDL_FillSurfaceRect(screen_sf, NULL, SDL_MapSurfaceRGB(screen_sf, 0, 255, 0));
    SDL_FillSurfaceRect(screen_sf, &sub, SDL_MapSurfaceRGB(screen_sf, 200, 0, 40));
    SDL_FillSurfaceRect(other_sf, NULL, SDL_MapSurfaceRGB(other_sf, 40, 0, 200));

    gfx_texture = SDL_CreateTextureFromSurface(gfx_renderer, screen_sf);
    surface_t other_as = { .sdl_surface = other_sf };

    g_check_subrect_uv = true;
    g_subrect_tx = gfx_texture;
    g_sub_u0 = (float)sub.x / (float)W;
    g_sub_u1 = (float)(sub.x + sub.w) / (float)W;
    g_sub_v0 = (float)sub.y / (float)H;
    g_sub_v1 = (float)(sub.y + sub.h) / (float)H;

    const enum effect_type types[] = {
        EFFECT_ZIGZAG_CROSSFADE,
        EFFECT_POLYGON_ROTATE_Y,
        EFFECT_POLYGON_ROTATE_X,
        EFFECT_SKIP_LINE_UP_DOWN,
        EFFECT_SKIP_LINE_LR_RL,
        EFFECT_CIRCLE_WIPE_OUT,
        EFFECT_CIRCLE_WIPE_IN,
        EFFECT_CROSSFADE_DOWN,
        EFFECT_CROSSFADE_UP_DOWN,
        EFFECT_BLIND_DOWN,
        EFFECT_BLIND_UP_DOWN,
        EFFECT_BLIND_DOWN_LR,
    };

    for (size_t t = 0; t < sizeof(types) / sizeof(*types); t++) {
        for (int as_new = 0; as_new < 2; as_new++) {
            struct effect *eff = as_new
                ? effect_init(&sub, &other_as, 0, 0, NULL, sub.x, sub.y, types[t])
                : effect_init(&sub, NULL, sub.x, sub.y, &other_as, 0, 0, types[t]);
            reset_counters();
            const float ps[] = { 0.f, 0.25f, 0.5f, 0.75f, 1.f };
            for (size_t p = 0; p < 5; p++) {
                effect_step(eff, ps[p]);
                SDL_RenderPresent(gfx_renderer);
                for (int y = sub.y; y < sub.y + sub.h; y++) {
                    for (int x = sub.x; x < sub.x + sub.w; x++) {
                        Uint8 r, g, b;
                        sdl_GetSurfaceRGB(*(Uint32 *)PIXEL_AT(main_surface, x, y), main_surface, &r, &g, &b);
                        assert(g == 0);
                    }
                }
            }
            assert(g_uv_violations == 0);
            assert(g_nan_violations == 0);
            assert(g_subrect_uv_violations == 0);
            effect_finish(eff);
        }
    }

    g_check_subrect_uv = false;
    g_subrect_tx = NULL;
    SDL_DestroyTexture(gfx_texture);
    gfx_texture = NULL;
    SDL_DestroySurface(screen_sf);
    SDL_DestroySurface(other_sf);
    SDL_DestroyRenderer(gfx_renderer);
    SDL_DestroySurface(main_surface);
}

int main(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    check_draw_call_counts_640x480();
    check_pixel_equivalence();
    check_subrect_screen_texture_uv_and_bleed();
    SDL_Quit();
    puts("XSYSTEM35_EFFECT_BATCH_OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            include_dirs=[XSYS35_SRC],
            extra_cflags=pkg_flags("sdl2", mode="--cflags"),
            extra_ldflags=pkg_flags("sdl2", mode="--libs"),
            env={"SDL_VIDEODRIVER": "dummy"},
            extra_files={"config.h": config_h},
        )
        self.assertEqual(out.strip(), "XSYSTEM35_EFFECT_BATCH_OK")

    def test_xsystem4_sprite_cg_cache_lru_invariants_and_asan(self) -> None:
        """Exhaustively test xsystem4/src/sprite.c LRU CG cache invariants under ASan+UBSan+LSan."""
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/file.h"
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

static uint64_t g_archive_gen = 1;
static int g_load_id_calls = 0;
static int g_load_name_calls = 0;
static int g_load_file_calls = 0;
static int g_upload_calls = 0;
static uint8_t g_last_uploaded_r = 0;
static int g_cg_allocs = 0;
static int g_cg_frees = 0;

// Configurable CG descriptor per id for testing sizes / oversized CGs / aliases
static int g_cg_dim_for_id(int id) {
    if (id == 999) return 32; // 32x32x4 = 4096 bytes (oversized for 2048-byte test budget)
    if (id >= 5000 && id < 5010) return 1024; // 1024x1024x4 = 4 MiB each
    if (id == 5099) return 1536; // 1536x1536x4 = 9 MiB (exceeds 8 MiB Switch applet cap)
    return 16; // 16x16x4 = 1024 bytes
}

static struct cg *make_mock_cg(int id, int w, int h) {
    struct cg *cg = xcalloc(1, sizeof(*cg));
    cg->type = ALCG_QNT;
    cg->metrics.w = w;
    cg->metrics.h = h;
    cg->metrics.bpp = 32;
    cg->metrics.has_pixel = true;
    cg->metrics.has_alpha = (id & 1) != 0;
    cg->metrics.pixel_pitch = w * 4;
    cg->metrics.alpha_pitch = cg->metrics.has_alpha ? w : 0;
    size_t n = (size_t)w * (size_t)h * 4u;
    cg->pixels = xmalloc(n);
    uint8_t tag = (uint8_t)((id * 37 + 11) & 0xff);
    memset(cg->pixels, tag, n);
    g_cg_allocs++;
    return cg;
}

uint64_t asset_cg_archive_gen(void) { return g_archive_gen; }

struct cg *asset_cg_load(int no) {
    g_load_id_calls++;
    if (no <= 0 || no == 404)
        return NULL;
    int dim = g_cg_dim_for_id(no);
    return make_mock_cg(no, dim, dim);
}

struct cg *asset_cg_load_by_name(const char *name, int *id_out) {
    g_load_name_calls++;
    if (!name || strcmp(name, "missing") == 0)
        return NULL;
    if (strncmp(name, "<save>", 6) == 0) {
        if (id_out) *id_out = (int)(0x7f000000u | 1u);
        return make_mock_cg(77, 16, 16);
    }
    if (strcmp(name, "hero_a") == 0 || strcmp(name, "hero_b") == 0) {
        if (id_out) *id_out = 42;
        return make_mock_cg(42, 16, 16);
    }
    if (strcmp(name, "alias_55") == 0) {
        if (id_out) *id_out = 55;
        return make_mock_cg(55, 16, 16);
    }
    if (strcmp(name, "no_id_cg") == 0) {
        if (id_out) *id_out = 0;
        return make_mock_cg(88, 16, 16);
    }
    if (id_out) *id_out = 100;
    return make_mock_cg(100, 16, 16);
}

void *file_read(const char *path, size_t *len_out) { (void)path; if (len_out) *len_out = 0; return NULL; }
struct cg *cg_load_file(const char *path) {
    (void)path;
    g_load_file_calls++;
    return make_mock_cg(33, 16, 16);
}

void cg_free(struct cg *cg) {
    if (!cg) return;
    g_cg_frees++;
    free(cg->pixels);
    free(cg);
}

// Minimal gfx/scene/text stubs for sprite.c
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void scene_set_sprite_z(struct sprite *sp, int z) { (void)sp; (void)z; }
void scene_set_sprite_z2(struct sprite *sp, int z, int z2) { (void)sp; (void)z; (void)z2; }
void gfx_load_shader(struct shader *s, const char *v, const char *f) { (void)s;(void)v;(void)f; }
void gfx_register_reset_callback(gfx_reset_callback cb, void *u) { (void)cb;(void)u; }
void gfx_render(struct gfx_render_job *j) { (void)j; }
void _gfx_render_texture(struct shader *s, Texture *t, Rectangle *r, void *d) { (void)s;(void)t;(void)r;(void)d; }
bool gfx_remap_texture(Texture *t) { (void)t; return true; }
void gfx_delete_texture(Texture *t) {
    if (t && t->handle) {
        free((void *)(uintptr_t)t->handle);
        memset(t, 0, sizeof(*t));
    }
}
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) {
    (void)c;
    uint8_t *buf = xcalloc(1, 16);
    t->handle = (GLuint)(uintptr_t)buf;
    t->w = w; t->h = h;
}
void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color c) {
    gfx_init_texture_rgba(t, w, h, c);
}
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) {
    assert(cg && cg->pixels);
    g_upload_calls++;
    g_last_uploaded_r = ((const uint8_t *)cg->pixels)[0];
    // Store an independent 1-byte buffer so simulated DrawGraph mutation can be verified!
    uint8_t *buf = xmalloc(1);
    buf[0] = g_last_uploaded_r;
    t->handle = (GLuint)(uintptr_t)buf;
    t->w = cg->metrics.w;
    t->h = cg->metrics.h;
}
void gfx_invalidate_texture_alpha(Texture *t) { (void)t; }
void gfx_copy(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_amap(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) { (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }
void gfx_copy_stretch(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) { (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh; }
void gfx_copy_stretch_with_alpha_map(Texture *d, int dx, int dy, int dw, int dh, Texture *s, int sx, int sy, int sw, int sh) {
    (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh;
}
int gfx_texture_test_alpha(Texture *t, int x, int y) { (void)t;(void)x;(void)y; return 0; }
SDL_Color gfx_get_pixel(Texture *t, int x, int y) { (void)t;(void)x;(void)y; return COLOR(0,0,0,0); }
int gfx_save_texture(Texture *t, const char *p, enum cg_type ty) { (void)t;(void)p;(void)ty; return 0; }
int gfx_render_text(Texture *t, float x, int y, char *s, struct text_style *ts, bool b) { (void)t;(void)x;(void)y;(void)s;(void)ts;(void)b; return 0; }
float gfx_size_char(struct text_style *ts, const char *ch) { (void)ts;(void)ch; return 0.f; }
float gfx_size_text(struct text_style *ts, const char *s) { (void)ts;(void)s; return 0.f; }
int gfx_get_modifier_font_scale(void) { return 100; }
int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_get_line_spacing_pct(void) { return 100; }
float gfx_scale_line_pitch(float pitch) { return pitch; }
int gfx_overflow_guard_enabled(void) { return 1; }
struct cJSON;
struct cJSON *sprite_to_json(struct sact_sprite *sp, bool verbose) { (void)sp;(void)verbose; return NULL; }
void RE_plugin_detach_sprite(struct draw_plugin *plugin) { (void)plugin; }
GLint glGetUniformLocation(GLuint p, const GLchar *n) { (void)p;(void)n; return 0; }
void glUniform1f(GLint l, GLfloat v) { (void)l;(void)v; }
void glUniform3f(GLint l, GLfloat a, GLfloat b, GLfloat c) { (void)l;(void)a;(void)b;(void)c; }
void glUniform1i(GLint l, GLint v) { (void)l;(void)v; }
void glUniform4fv(GLint l, GLsizei c, const GLfloat *v) { (void)l;(void)c;(void)v; }
void glUseProgram(GLuint p) { (void)p; }
void glBlendFuncSeparate(GLenum a, GLenum b, GLenum c, GLenum d) { (void)a;(void)b;(void)c;(void)d; }

// Note: on 64-bit Linux, GLuint is 32-bit so store handles in a small table instead of casting pointers!
static uint8_t g_tex_pixels[256];
static GLuint g_next_tex = 1;
#define gfx_delete_texture mock_gfx_delete_texture
#define gfx_init_texture_rgba mock_gfx_init_texture_rgba
#define gfx_init_texture_rgb mock_gfx_init_texture_rgb
#define gfx_init_texture_with_cg mock_gfx_init_texture_with_cg

static void mock_gfx_delete_texture(Texture *t) {
    if (t) memset(t, 0, sizeof(*t));
}
static void mock_gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) {
    GLuint id = (g_next_tex++ % 250) + 1;
    g_tex_pixels[id] = c.r;
    t->handle = id; t->w = w; t->h = h;
}
static void mock_gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color c) {
    mock_gfx_init_texture_rgba(t, w, h, c);
}
static void mock_gfx_init_texture_with_cg(Texture *t, struct cg *cg) {
    assert(cg && cg->pixels);
    g_upload_calls++;
    g_last_uploaded_r = ((const uint8_t *)cg->pixels)[0];
    GLuint id = (g_next_tex++ % 250) + 1;
    g_tex_pixels[id] = g_last_uploaded_r;
    t->handle = id;
    t->w = cg->metrics.w;
    t->h = cg->metrics.h;
}

#include "sprite.c"

int main(void) {
    // 1. Hit/miss decode count + repeated SP_SetCG mutation isolation + sprite_free safety
    sprite_cg_cache_reset();
    struct sact_sprite sp1 = {0}, sp2 = {0};
    sprite_init(&sp1);
    sprite_init(&sp2);

    assert(sprite_set_cg_from_asset(&sp1, 10) == 1);
    assert(g_load_id_calls == 1);
    assert(g_upload_calls == 1);
    uint8_t orig_r = (uint8_t)((10 * 37 + 11) & 0xff);
    assert(g_tex_pixels[sp1.texture.handle] == orig_r);

    // Simulate DrawGraph.* mutating sp1->texture pixels in-place!
    g_tex_pixels[sp1.texture.handle] = 0xAA;
    // Repeated SP_SetCG(sp1, same_cg_no=10) MUST re-upload clean cached CG without re-decoding!
    assert(sprite_set_cg_from_asset(&sp1, 10) == 1);
    assert(g_load_id_calls == 1);
    assert(g_upload_calls == 2);
    assert(g_tex_pixels[sp1.texture.handle] == orig_r);

    // 2x upload hits the same cache entry!
    assert(sprite_set_cg_2x_from_asset(&sp2, 10) == 1);
    assert(g_load_id_calls == 1);
    assert(sp2.rect.w == 32 && sp2.rect.h == 32);

    // Freeing sp1 must NOT corrupt or free cached CG 10
    sprite_free(&sp1);
    assert(sprite_set_cg_from_asset(&sp1, 10) == 1);
    assert(g_load_id_calls == 1);
    assert(g_tex_pixels[sp1.texture.handle] == orig_r);

    // 2. LRU promotion + byte eviction + oversized CG bypass preserving warm entries
    sprite_cg_cache_reset();
    g_load_id_calls = 0;
    // Each 16x16 CG is 1024 bytes. Budget = 3072 bytes (3 CGs), max_count = 10.
    sprite_cg_cache_set_budget(3072, 10);
    assert(sprite_set_cg_from_asset(&sp1, 1) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 2) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 3) == 1);
    assert(g_load_id_calls == 3);

    // Promote CG 1 to MRU (order MRU->LRU is now 1, 3, 2)
    assert(sprite_set_cg_from_asset(&sp1, 1) == 1);
    assert(g_load_id_calls == 3);

    // Load oversized CG 999 (4096 bytes > 3072): MUST return owned WITHOUT evicting 1, 3, or 2!
    bool owned = false;
    const struct cg *big = sprite_cg_cache_load_by_id(999, &owned);
    assert(big != NULL && owned == true);
    cg_free((struct cg *)big);
    assert(g_load_id_calls == 4);
    assert(sprite_set_cg_from_asset(&sp1, 2) == 1); // still warm! (promotes 2 -> order 2, 1, 3)
    assert(sprite_set_cg_from_asset(&sp1, 1) == 1); // still warm! (order 1, 2, 3)
    assert(g_load_id_calls == 4);

    // Load CG 4 (1024 bytes): must evict LRU tail (CG 3), keeping 4, 1, 2
    assert(sprite_set_cg_from_asset(&sp1, 4) == 1);
    assert(g_load_id_calls == 5);
    assert(sprite_set_cg_from_asset(&sp1, 1) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 2) == 1);
    assert(g_load_id_calls == 5); // 1 and 2 hit!
    assert(sprite_set_cg_from_asset(&sp1, 3) == 1);
    assert(g_load_id_calls == 6); // 3 was evicted -> re-decoded!

    // 3. Count-cap eviction
    sprite_cg_cache_reset();
    g_load_id_calls = 0;
    sprite_cg_cache_set_budget(1024 * 1024, 2);
    assert(sprite_set_cg_from_asset(&sp1, 11) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 12) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 13) == 1); // evicts 11 by max_count=2
    assert(g_load_id_calls == 3);
    assert(sprite_set_cg_from_asset(&sp1, 12) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 13) == 1);
    assert(g_load_id_calls == 3);
    assert(sprite_set_cg_from_asset(&sp1, 11) == 1);
    assert(g_load_id_calls == 4);

    // 4. sp->cg_no parity, NULL miss handling, and alias collision safety (by_name <-> by_id)
    sprite_cg_cache_reset();
    g_load_id_calls = 0;
    g_load_name_calls = 0;
    sp1.cg_no = 777;
    assert(sprite_set_cg_by_name(&sp1, "missing") == 0);
    assert(sp1.cg_no == 777); // untouched on miss!
    assert(g_load_name_calls == 1);
    assert(sprite_set_cg_by_name(&sp1, "missing") == 0);
    assert(g_load_name_calls == 2); // NULL miss is NOT cached!

    // Load "hero_a" -> resolves to cg_no=42 and indexes both by_name and by_id!
    assert(sprite_set_cg_by_name(&sp1, "hero_a") == 1);
    assert(sp1.cg_no == 42);
    assert(g_load_name_calls == 3);
    // Second load of "hero_a" hits cache & preserves sp2.cg_no == 42!
    sp2.cg_no = 0;
    assert(sprite_set_cg_by_name(&sp2, "hero_a") == 1);
    assert(sp2.cg_no == 42);
    assert(g_load_name_calls == 3);
    // Load by id 42 hits the SAME entry!
    assert(sprite_set_cg_from_asset(&sp2, 42) == 1);
    assert(g_load_id_calls == 0);

    // Alias "hero_b" also resolves to id=42 -> must NOT duplicate by_id or double-free!
    assert(sprite_set_cg_by_name(&sp2, "hero_b") == 1);
    assert(sp2.cg_no == 42);
    assert(g_load_name_calls == 4);
    assert(sprite_set_cg_by_name(&sp1, "hero_b") == 1);
    assert(sp1.cg_no == 42);
    assert(g_load_name_calls == 4); // hit!

    // Reverse alias: load id=55 first, then load "alias_55" resolving to 55
    assert(sprite_set_cg_from_asset(&sp1, 55) == 1);
    assert(g_load_id_calls == 1);
    assert(sprite_set_cg_by_name(&sp2, "alias_55") == 1);
    assert(sp2.cg_no == 55);
    assert(g_load_name_calls == 5);
    assert(sprite_set_cg_by_name(&sp1, "alias_55") == 1);
    assert(g_load_name_calls == 5);

    // Name with resolved_id == 0 ("no_id_cg") caches by_name cleanly
    assert(sprite_set_cg_by_name(&sp1, "no_id_cg") == 1);
    assert(sp1.cg_no == 0);
    assert(sprite_set_cg_by_name(&sp2, "no_id_cg") == 1);
    assert(g_load_name_calls == 6);

    // Evict everything via tiny budget (exercises mixed by_id/by_name unlink paths under ASan)
    sprite_cg_cache_set_budget(0, 0);
    assert(sprite_cg_cache.count == 0 && sprite_cg_cache.bytes_used == 0);

    // 5. <save>, SAVE_CG_ID_TAG, cg_no <= 0, and loose file bypass
    sprite_cg_cache_reset();
    g_load_id_calls = 0;
    g_load_name_calls = 0;
    g_load_file_calls = 0;
    assert(sprite_set_cg_by_name(&sp1, "<save>thumb.qnt") == 1);
    assert(sprite_set_cg_by_name(&sp1, "<save>thumb.qnt") == 1);
    assert(g_load_name_calls == 2); // never cached!
    assert(sprite_cg_cache.count == 0);

    int save_id = (int)(0x7f000000u | 1u);
    assert(sprite_set_cg_from_asset(&sp1, save_id) == 1);
    assert(sprite_set_cg_from_asset(&sp1, save_id) == 1);
    assert(g_load_id_calls == 2); // SAVE_CG_ID_TAG never cached!
    assert(sprite_cg_cache.count == 0);

    assert(sprite_set_cg_from_asset(&sp1, 0) == 0);
    assert(sprite_set_cg_from_asset(&sp1, -5) == 0);
    assert(sprite_set_cg_from_file(&sp1, "/tmp/loose.png") == 1);
    assert(sprite_set_cg_from_file(&sp1, "/tmp/loose.png") == 1);
    assert(g_load_file_calls == 2);
    assert(sprite_cg_cache.count == 0);

    // 6. CG_GetMetrics hit/miss + archive_gen invalidation
    sprite_cg_cache_reset();
    g_load_id_calls = 0;
    g_load_name_calls = 0;
    struct cg_metrics m = {0};
    assert(!sprite_cg_cache_get_metrics_by_id(42, &m));
    assert(!sprite_cg_cache_get_metrics_by_name("hero_a", &m));
    assert(sprite_set_cg_by_name(&sp1, "hero_a") == 1);
    assert(sprite_cg_cache_get_metrics_by_name("hero_a", &m));
    assert(m.w == 16 && m.h == 16 && m.bpp == 32 && m.has_pixel && !m.has_alpha);
    memset(&m, 0, sizeof(m));
    assert(sprite_cg_cache_get_metrics_by_id(42, &m));
    assert(m.w == 16 && m.h == 16);
    assert(!sprite_cg_cache_get_metrics_by_name("<save>thumb.qnt", &m));
    assert(!sprite_cg_cache_get_metrics_by_id(save_id, &m));

    // Bump archive_gen -> cache MUST immediately invalidate!
    g_archive_gen++;
    assert(!sprite_cg_cache_get_metrics_by_id(42, &m));
    assert(!sprite_cg_cache_get_metrics_by_name("hero_a", &m));
    assert(sprite_cg_cache.count == 0);
    assert(sprite_set_cg_from_asset(&sp1, 42) == 1);
    assert(g_load_id_calls == 1);

    // 7. Switch hard-ceiling precedence: applet_mode (8 MiB, 32 entries) beats sact_init(32)!
    sprite_cg_cache_reset();
    sprite_cg_cache_configure_switch_budget(true);
    sprite_cg_cache_configure(32); // game requests 32 MiB!
    assert(sprite_cg_cache.max_bytes == 8u * 1024u * 1024u);
    assert(sprite_cg_cache.max_count == 32);

    // 9 MiB CG (id=5099) must be bypassed as oversized under 8 MiB Switch applet cap
    g_load_id_calls = 0;
    owned = false;
    const struct cg *cg9m = sprite_cg_cache_load_by_id(5099, &owned);
    assert(cg9m != NULL && owned == true);
    cg_free((struct cg *)cg9m);
    assert(sprite_cg_cache.count == 0);

    // Two 4 MiB CGs fit (8 MiB), third 4 MiB CG evicts first!
    assert(sprite_set_cg_from_asset(&sp1, 5000) == 1);
    assert(sprite_set_cg_from_asset(&sp1, 5001) == 1);
    assert(sprite_cg_cache.bytes_used == 8u * 1024u * 1024u);
    assert(sprite_set_cg_from_asset(&sp1, 5002) == 1);
    assert(sprite_cg_cache.bytes_used == 8u * 1024u * 1024u);
    assert(sprite_cg_cache.count == 2);
    assert(!sprite_cg_cache_get_metrics_by_id(5000, &m)); // evicted!
    assert(sprite_cg_cache_get_metrics_by_id(5001, &m));
    assert(sprite_cg_cache_get_metrics_by_id(5002, &m));

    // Switch applet count cap (32 entries) beats configure(32)
    sprite_cg_cache_clear();
    for (int id = 1; id <= 33; id++)
        assert(sprite_set_cg_from_asset(&sp1, id) == 1);
    assert(sprite_cg_cache.count == 32);
    assert(!sprite_cg_cache_get_metrics_by_id(1, &m));
    assert(sprite_cg_cache_get_metrics_by_id(2, &m));

    // Switch full mode (16 MiB, 64 entries) beats configure(48)
    sprite_cg_cache_reset();
    sprite_cg_cache_configure_switch_budget(false);
    sprite_cg_cache_configure(48);
    assert(sprite_cg_cache.max_bytes == 16u * 1024u * 1024u);
    assert(sprite_cg_cache.max_count == 64);

    // Desktop configure clamping rules
    sprite_cg_cache_reset();
    sprite_cg_cache_configure(0);
    assert(sprite_cg_cache.max_bytes == 48u * 1024u * 1024u);
    sprite_cg_cache_configure(1);
    assert(sprite_cg_cache.max_bytes == 4u * 1024u * 1024u);
    sprite_cg_cache_configure(20);
    assert(sprite_cg_cache.max_bytes == 20u * 1024u * 1024u);
    sprite_cg_cache_configure(512);
    assert(sprite_cg_cache.max_bytes == 64u * 1024u * 1024u);
    sprite_cg_cache_configure(1000); // >512 and <1 MiB -> hard_max
    assert(sprite_cg_cache.max_bytes == 64u * 1024u * 1024u);
    sprite_cg_cache_configure(10 * 1024 * 1024); // >=1 MiB bytes
    assert(sprite_cg_cache.max_bytes == 10u * 1024u * 1024u);
    sprite_cg_cache_configure(2 * 1024 * 1024); // >=1 MiB but <4 MiB -> clamped up to 4 MiB
    assert(sprite_cg_cache.max_bytes == 4u * 1024u * 1024u);

    // 8. Leak-free teardown
    sprite_free(&sp1);
    sprite_free(&sp2);
    sprite_cg_cache_reset();
    assert(sprite_cg_cache.count == 0 && sprite_cg_cache.bytes_used == 0);
    assert(g_cg_allocs == g_cg_frees);

    puts("XSYSTEM4_SPRITE_CG_CACHE_OK");
    return 0;
}
"""
        out = compile_and_run_c(
            harness,
            include_dirs=[ROOT / "include", ROOT / "src", LIBSYS4 / "include"],
            extra_sources=[
                LIBSYS4 / "src" / "system.c",
                LIBSYS4 / "src" / "string.c",
                LIBSYS4 / "src" / "utfsjis.c",
            ],
            extra_cflags=["-DUSE_GLES", *pkg_flags("sdl2", "cglm", mode="--cflags")],
            extra_ldflags=["-lz"],
        )
        self.assertEqual(out.strip(), "XSYSTEM4_SPRITE_CG_CACHE_OK")

    def test_xsystem4_caller_wiring_sact2_chipmunk_cgmanager_scene_asset_manager(self) -> None:
        """Verify SACT2, ChipmunkSpriteEngine, CGManager, scene_set_wp, asset_manager, system4, and resume wiring."""
        sact_init_fn = extract_function("src/hll/SACT2.c", "sact_init")
        sact_fini_fn = extract_function("src/hll/SACT2.c", "sact_ModuleFini")
        sact_reset_fn = extract_function("src/hll/SACT2.c", "sact_on_gl_reset")
        sact_cgm_fn = extract_function("src/hll/SACT2.c", "sact_CG_GetMetrics")
        cs_set_cgm_fn = extract_function("src/hll/ChipmunkSpriteEngine.c", "set_cg_metrics")
        cs_cgm_fn = extract_function("src/hll/ChipmunkSpriteEngine.c", "ChipmunkSpriteEngine_CG_GetMetrics")
        cs_cgm_id_fn = extract_function("src/hll/ChipmunkSpriteEngine.c", "ChipmunkSpriteEngine_CG_GetMetrics_by_string_id")

        harness = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/cg.h"
#include "system4/string.h"
#include "asset_manager.h"
#include "hll.h"
#include "gfx/gfx.h"
#include "vm/page.h"
#include "scene.h"
#include "sact.h"
#include "sprite.h"
#include "xsystem4.h"

struct config config = {{ .view_width = 800, .view_height = 600 }};
struct ain *ain = NULL;

static int g_cache_configure_calls = 0;
static int g_last_configure_arg = -999;
static int g_cache_clear_calls = 0;
static int g_cache_load_id_calls = 0;
static int g_cache_metrics_id_hits = 0;
static int g_cache_metrics_name_hits = 0;
static int g_asset_metrics_id_calls = 0;
static int g_asset_metrics_name_calls = 0;
static int g_cg_free_calls = 0;
static bool g_cache_has_id = false;
static bool g_cache_has_name = false;
static bool g_load_returns_owned = false;

static struct cg g_static_cg = {{
    .type = ALCG_QNT,
    .metrics = {{ .w = 123, .h = 45, .bpp = 32, .has_pixel = true, .has_alpha = true, .pixel_pitch = 492, .alpha_pitch = 123 }},
}};

void sprite_cg_cache_configure(int sz) {{ g_cache_configure_calls++; g_last_configure_arg = sz; }}
void sprite_cg_cache_clear(void) {{ g_cache_clear_calls++; }}
void sprite_cg_cache_reset(void) {{}}
const struct cg *sprite_cg_cache_load_by_id(int cg_no, bool *owned_out) {{
    g_cache_load_id_calls++;
    if (cg_no <= 0) {{ if (owned_out) *owned_out = false; return NULL; }}
    if (owned_out) *owned_out = g_load_returns_owned;
    return &g_static_cg;
}}
bool sprite_cg_cache_get_metrics_by_id(int cg_no, struct cg_metrics *out) {{
    if (g_cache_has_id && cg_no == 7) {{
        g_cache_metrics_id_hits++;
        *out = g_static_cg.metrics;
        return true;
    }}
    return false;
}}
bool sprite_cg_cache_get_metrics_by_name(const char *name, struct cg_metrics *out) {{
    if (g_cache_has_name && name && strcmp(name, "cached_cg") == 0) {{
        g_cache_metrics_name_hits++;
        *out = g_static_cg.metrics;
        return true;
    }}
    return false;
}}

bool asset_manager_load_archive(enum asset_type t, const char *n) {{ (void)t;(void)n; return true; }}
bool asset_exists_by_name(enum asset_type t, const char *n, int *id) {{ (void)t;(void)n;(void)id; return true; }}
bool asset_cg_get_metrics(int cg_no, struct cg_metrics *out) {{
    g_asset_metrics_id_calls++;
    if (cg_no != 8) return false;
    memset(out, 0, sizeof(*out));
    out->w = 88; out->h = 66; out->bpp = 24; out->has_pixel = true;
    return true;
}}
bool asset_cg_get_metrics_by_name(const char *name, struct cg_metrics *out) {{
    g_asset_metrics_name_calls++;
    if (!name || strcmp(name, "uncached_cg") != 0) return false;
    memset(out, 0, sizeof(*out));
    out->w = 77; out->h = 55; out->bpp = 32; out->has_pixel = true; out->has_alpha = false;
    return true;
}}
void cg_free(struct cg *cg) {{ (void)cg; g_cg_free_calls++; }}
void *file_read(const char *p, size_t *len) {{ (void)p; if (len) *len = 0; return NULL; }}

// Stubs for scene.c + extracted SACT2/Chipmunk functions
static Texture g_main_surf = {{ .w = 800, .h = 600, .handle = 1 }};
static enum sprite_engine_type engine_type = UNINITIALIZED_SPRITE_ENGINE;
static struct sact_sprite **sprites = NULL;
static int nr_sprites = 0;
static const struct ain *s_update_view_ain = NULL;
static bool s_update_view_present = false;
static uint32_t s_last_update_ms = 0;
static bool s_has_last_update = false;

int gfx_init(void) {{ return 0; }}
void gfx_font_init(void) {{}}
void audio_init(void) {{}}
void audio_reset(void) {{}}
void gfx_clear(void) {{}}
void gfx_set_clear_color(int r, int g, int b, int a) {{ (void)r;(void)g;(void)b;(void)a; }}
void gfx_delete_texture(Texture *t) {{ if (t) memset(t, 0, sizeof(*t)); }}
bool gfx_remap_texture(Texture *t) {{ (void)t; return false; }}
void gfx_register_reset_callback(gfx_reset_callback cb, void *u) {{ (void)cb;(void)u; }}
void gfx_init_texture_with_cg(Texture *t, struct cg *cg) {{ t->handle = 9; t->w = cg->metrics.w; t->h = cg->metrics.h; }}
void gfx_init_texture_rgb(Texture *t, int w, int h, SDL_Color c) {{ (void)c; t->handle = 9; t->w = w; t->h = h; }}
void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *p) {{ (void)p; t->handle = 9; t->w = w; t->h = h; }}
void gfx_copy(Texture *d, int dx, int dy, Texture *s, int sx, int sy, int w, int h) {{ (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h; }}
void gfx_render_texture(Texture *t, Rectangle *r) {{ (void)t;(void)r; }}
void *gfx_get_pixels(Texture *t) {{ (void)t; return NULL; }}
Texture *gfx_main_surface(void) {{ return &g_main_surf; }}
void parts_sprite_render(struct sprite *sp) {{ (void)sp; }}
void parts_background_render(struct sprite *sp) {{ (void)sp; }}
bool parts_sprite_is_fullscreen_opaque(struct sprite *sp) {{ (void)sp; return false; }}
void parts_render_pass_begin(void) {{}}
void parts_render_pass_end(void) {{}}
struct cJSON *scene_sprite_to_json(struct sprite *sp, bool v) {{ (void)sp;(void)v; return NULL; }}
void sprite_init(struct sact_sprite *s) {{ (void)s; }}
void sprite_init_sact(void) {{}}
void sprite_init_chipmunk(void) {{}}
int sact_SP_DeleteAll(void) {{ return 1; }}
void StoatSpriteEngine_SYSTEM_SetConfigOverFrameRateSleep(bool b) {{ (void)b; }}
void StoatSpriteEngine_SYSTEM_SetReadMessageSkipping(bool b) {{ (void)b; }}
static struct sact_sprite *sact_alloc_sprite(int sp) {{
    sprites[sp] = xcalloc(1, sizeof(struct sact_sprite));
    sprites[sp]->no = sp;
    return sprites[sp];
}}
#undef VM_ERROR
#define VM_ERROR(...) abort()

#include "scene.c"
#include "hll/CGManager.c"

{sact_reset_fn}
{sact_init_fn}
{sact_fini_fn}
{sact_cgm_fn}
{cs_set_cgm_fn}
{cs_cgm_fn}
{cs_cgm_id_fn}

int main(void) {{
    // 1. sact_init passes cg_cache_size to sprite_cg_cache_configure!
    assert(sact_init(24, SACT2_SPRITE_ENGINE) == 1);
    assert(g_cache_configure_calls == 1 && g_last_configure_arg == 24);

    // 2. CGManager_Init configures only when cg_cache_size > 0
    assert(CGManager_Init(NULL, 0));
    assert(g_cache_configure_calls == 1);
    assert(CGManager_Init(NULL, 12));
    assert(g_cache_configure_calls == 2 && g_last_configure_arg == 12);

    // 3. scene_set_wp uses sprite_cg_cache_load_by_id & respects owned flag
    g_load_returns_owned = false;
    assert(scene_set_wp(7) == 1);
    assert(g_cache_load_id_calls == 1 && g_cg_free_calls == 0);
    g_load_returns_owned = true;
    assert(scene_set_wp(7) == 1);
    assert(g_cache_load_id_calls == 2 && g_cg_free_calls == 1);

    // 4. sact_on_gl_reset uses sprite_cg_cache_load_by_id & respects owned flag
    struct sact_sprite *sp0 = sact_alloc_sprite(0);
    sp0->cg_no = 7;
    g_load_returns_owned = false;
    sact_on_gl_reset(NULL);
    assert(g_cache_load_id_calls == 3 && g_cg_free_calls == 1);
    g_load_returns_owned = true;
    sact_on_gl_reset(NULL);
    assert(g_cache_load_id_calls == 4 && g_cg_free_calls == 2);

    // 5. Metrics hit + miss fallthrough across SACT2, ChipmunkSpriteEngine, CGManager
    struct page *pg = xcalloc(1, sizeof(struct page) + sizeof(union vm_value) * 7);
    pg->type = STRUCT_PAGE;
    pg->nr_vars = 7;

    g_cache_has_id = true;
    assert(sact_CG_GetMetrics(7, &pg) == 1);
    assert(g_cache_metrics_id_hits == 1 && g_asset_metrics_id_calls == 0);
    assert(pg->values[0].i == 123 && pg->values[1].i == 45);
    assert(sact_CG_GetMetrics(8, &pg) == 1);
    assert(g_asset_metrics_id_calls == 1 && pg->values[0].i == 88 && pg->values[1].i == 66);

    struct string *s_cached = cstr_to_string("cached_cg");
    struct string *s_uncached = cstr_to_string("uncached_cg");
    struct string *s_id7 = cstr_to_string("7");
    struct string *s_id8 = cstr_to_string("8");

    g_cache_has_name = true;
    assert(ChipmunkSpriteEngine_CG_GetMetrics(s_cached, &pg) == 1);
    assert(g_cache_metrics_name_hits == 1 && g_asset_metrics_name_calls == 0);
    assert(pg->values[0].i == 123 && pg->values[1].i == 45);
    assert(ChipmunkSpriteEngine_CG_GetMetrics(s_uncached, &pg) == 1);
    assert(g_asset_metrics_name_calls == 1 && pg->values[0].i == 77 && pg->values[1].i == 55);

    assert(ChipmunkSpriteEngine_CG_GetMetrics_by_string_id(s_id7, &pg) == 1);
    assert(g_cache_metrics_id_hits == 2 && g_asset_metrics_id_calls == 1);
    assert(ChipmunkSpriteEngine_CG_GetMetrics_by_string_id(s_id8, &pg) == 1);
    assert(g_asset_metrics_id_calls == 2);

    int w = 0, h = 0, bpp = 0, ep = 0, ea = 0;
    assert(CGManager_GetInfo(s_cached, &w, &h, &bpp, &ep, &ea));
    assert(g_cache_metrics_name_hits == 2 && g_asset_metrics_name_calls == 1);
    assert(w == 123 && h == 45 && bpp == 32 && ep == 1 && ea == 1);
    w = h = 0;
    CGManager_GetSize(s_cached, &w, &h);
    assert(g_cache_metrics_name_hits == 3 && g_asset_metrics_name_calls == 1);
    assert(w == 123 && h == 45);
    w = h = 0;
    CGManager_GetSize(s_uncached, &w, &h);
    assert(g_asset_metrics_name_calls == 2 && w == 77 && h == 55);

    // 6. sact_ModuleFini clears cache!
    sact_ModuleFini();
    assert(g_cache_clear_calls == 1);

    free_string(s_cached);
    free_string(s_uncached);
    free_string(s_id7);
    free_string(s_id8);
    free(pg);
    free(sprites[-1]);
    free(sprites[0]);
    free(sprites - 1);

    puts("XSYSTEM4_CALLERS_OK");
    return 0;
}}
"""
        out = compile_and_run_c(
            harness,
            include_dirs=[ROOT / "include", ROOT / "src", ROOT / "src" / "hll", LIBSYS4 / "include"],
            extra_sources=[
                LIBSYS4 / "src" / "system.c",
                LIBSYS4 / "src" / "string.c",
                LIBSYS4 / "src" / "utfsjis.c",
                LIBSYS4 / "src" / "buffer.c",
                ROOT / "src" / "cJSON.c",
            ],
            extra_cflags=["-DUSE_GLES", *pkg_flags("sdl2", "cglm", mode="--cflags")],
            extra_ldflags=["-lz"],
        )
        self.assertEqual(out.strip(), "XSYSTEM4_CALLERS_OK")

        # Verify source-level platform/teardown hooks
        am_src = (ROOT / "src/asset_manager.c").read_text(encoding="utf-8")
        free_slot_fn = extract_function("src/asset_manager.c", "asset_manager_free_slot")
        self.assertIn("asset_cg_bump_archive_gen();", free_slot_fn)
        self.assertIn("base_cg_cache_clear_locked();", free_slot_fn)

        sys4_src = (ROOT / "src/system4.c").read_text(encoding="utf-8")
        self.assertIn(
            "parts_configure_switch_memory_budgets(switch_is_applet_mode());\n\tsprite_cg_cache_configure_switch_budget(switch_is_applet_mode());",
            sys4_src,
        )

        resume_src = (ROOT / "src/resume.c").read_text(encoding="utf-8")
        self.assertIn("parts_evict_idle_caches();\n\tsprite_cg_cache_clear();", resume_src)

        sact2_src = (ROOT / "src/hll/SACT2.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertIn("sprite_cg_cache_reset();", sact2_src)
        sprite_src = (ROOT / "src/sprite.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertIn("sprite_cg_cache_reset();", sprite_src)


if __name__ == "__main__":
    unittest.main()
