"""Regression and unit tests for Switch & Steam Deck UI beautification and animations:
  - cmake/switch/hub/ui_anim.h (math, damping, cover accent extraction, slide-fade compositor)
  - cmake/switch/picker_renderer.h (AA rounded corners, Bayer dithering, bounds clipping under ASan)
  - cmake/switch/launcher.c (Switch standalone picker syntax/type check with mock libnx headers)
  - cmake/switch/hub/app.c (page-turn transition snapshot ordering & layout invariants)
"""
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


REPO = Path(__file__).resolve().parents[3]
SWITCH_DIR = REPO / "cmake/switch"
HUB_DIR = SWITCH_DIR / "hub"


class SwitchSteamDeckUiPolishTests(unittest.TestCase):
    def _compile_and_run(self, c_source: str, extra_flags: list[str] | None = None,
                         link_flags: list[str] | None = None) -> str:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "test_bin"
            cmd = [
                "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address",
                "-I", str(SWITCH_DIR),
                "-I", str(HUB_DIR),
                *(extra_flags or []),
                "-x", "c", "-", "-o", str(exe),
                *(link_flags or []),
            ]
            subprocess.run(cmd, input=c_source, text=True, check=True)
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            return res.stdout.strip()

    def test_ui_anim_curves_damping_accent_and_slide_fade(self):
        """ui_anim.h compiles without -lm and passes math, damping, accent, and compositor invariants."""
        code = r"""
#include "ui_anim.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static uint16_t rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

int main(void)
{
    /* 1. Clamping & easing endpoints + monotonicity */
    assert(ui_clamp01(-0.5f) == 0.0f);
    assert(ui_clamp01(0.4f) == 0.4f);
    assert(ui_clamp01(2.0f) == 1.0f);
    assert(ui_ease_out_cubic(0.0f) == 0.0f && ui_ease_out_cubic(1.0f) == 1.0f);
    assert(ui_ease_out_quint(0.0f) == 0.0f && ui_ease_out_quint(1.0f) == 1.0f);
    assert(ui_ease_in_out_cubic(0.0f) == 0.0f && ui_ease_in_out_cubic(1.0f) == 1.0f);
    assert(ui_ease_out_cubic(0.5f) > 0.8f);
    assert(ui_ease_out_quint(0.5f) > ui_ease_out_cubic(0.5f));
    assert(ui_absf(ui_ease_in_out_cubic(0.5f) - 0.5f) < 0.001f);

    /* 2. Exponential damping converges smoothly & snaps cleanly within eps (no <math.h>!) */
    float v = 0.0f;
    int steps = 0;
    while (ui_step_exp_f(&v, 1.0f, 16u, 36.0f, 0.01f) && steps < 100) {
        assert(v > 0.0f && v <= 1.0f);
        ++steps;
    }
    assert(steps >= 8 && steps <= 40);
    assert(v == 1.0f);
    assert(!ui_step_exp_f(&v, 1.0f, 16u, 36.0f, 0.01f));

    /* Negative direction damping */
    float y = 300.0f;
    steps = 0;
    while (ui_step_exp_f(&y, 120.0f, 16u, 32.0f, 0.4f) && steps < 100)
        ++steps;
    assert(steps >= 8 && steps <= 50 && y == 120.0f);

    /* 3. Color interpolation & RGB565 blend */
    assert(ui_lerp_rgb24(0x102030u, 0xF0E0D0u, 0u) == 0x102030u);
    assert(ui_lerp_rgb24(0x102030u, 0xF0E0D0u, 255u) == 0xF0E0D0u);
    unsigned mid = ui_lerp_rgb24(0x000000u, 0xFEFEFEu, 128u);
    assert(((mid >> 16) & 0xffu) >= 0x7Eu && ((mid >> 16) & 0xffu) <= 0x81u);

    uint16_t red = rgb565(255, 0, 0);
    uint16_t blue = rgb565(0, 0, 255);
    assert(ui_blend_rgb565_32(red, blue, 0u) == red);
    assert(ui_blend_rgb565_32(red, blue, 32u) == blue);
    uint16_t purple = ui_blend_rgb565_32(red, blue, 16u);
    assert((purple >> 11) > 10 && (purple & 0x1fu) > 10);
    assert(ui_scale_rgb565_32(red, 0u) == 0);
    assert(ui_scale_rgb565_32(red, 32u) == red);

    /* 4. Cover dominant accent extraction */
    uint16_t cyan_img[64 * 48];
    uint16_t gray_img[64 * 48];
    for (int i = 0; i < 64 * 48; ++i) {
        cyan_img[i] = rgb565(24, 188, 240);
        gray_img[i] = rgb565(90, 90, 90);
    }
    unsigned acc_cyan = ui_extract_cover_accent(cyan_img, 64, 48, 0xE14B86u);
    unsigned b_ch = acc_cyan & 0xffu;
    unsigned r_ch = (acc_cyan >> 16) & 0xffu;
    assert(b_ch > r_ch + 60u);
    assert(ui_extract_cover_accent(gray_img, 64, 48, 0xE14B86u) == 0xE14B86u);
    assert(ui_extract_cover_accent(NULL, 64, 48, 0x8EA4FFu) == 0x8EA4FFu);

    /* 5. Content-band slide + crossfade compositor (header/footer steady, content slides both ways) */
    const int W = 128, H = 96;
    uint16_t *prev = calloc((size_t)W * H, sizeof(uint16_t));
    uint16_t *curr = calloc((size_t)W * H, sizeof(uint16_t));
    uint16_t *dst  = calloc((size_t)W * H, sizeof(uint16_t));
    for (int y0 = 0; y0 < H; ++y0) {
        for (int x0 = 0; x0 < W; ++x0) {
            prev[y0 * W + x0] = (y0 < 16 || y0 >= 80) ? rgb565(30, 40, 60) : rgb565(220, 40, 60);
            curr[y0 * W + x0] = (y0 < 16 || y0 >= 80) ? rgb565(30, 40, 60) : rgb565(40, 180, 240);
        }
    }
    /* Put a bright vertical stripe at x=10 in curr header & content */
    curr[8 * W + 10] = rgb565(255, 255, 255);
    curr[40 * W + 10] = rgb565(255, 255, 255);

    /* progress=1.0 copies curr verbatim */
    ui_compose_slide_fade(dst, W, prev, curr, W, H, 16, 80, 1.0f, +1);
    assert(memcmp(dst, curr, (size_t)W * H * sizeof(uint16_t)) == 0);

    /* progress=0.0 matches prev verbatim */
    ui_compose_slide_fade(dst, W, prev, curr, W, H, 16, 80, 0.0f, +1);
    assert(memcmp(dst, prev, (size_t)W * H * sizeof(uint16_t)) == 0);

    /* mid-progress: header stripe stays at x=10 (no slide!), content stripe shifts right on dir=+1 */
    ui_compose_slide_fade(dst, W, prev, curr, W, H, 16, 80, 0.25f, +1);
    assert(dst[8 * W + 10] != dst[8 * W + 11]);
    assert(dst[40 * W + 10] == dst[40 * W + 9]);

    /* pop direction dir=-1 also runs cleanly without OOB */
    ui_compose_slide_fade(dst, W, prev, curr, W, H, 16, 80, 0.5f, -1);

    free(prev);
    free(curr);
    free(dst);
    puts("UI_ANIM_OK");
    return 0;
}
"""
        self.assertEqual(self._compile_and_run(code), "UI_ANIM_OK")

    def test_picker_renderer_aa_dither_and_bounds_safety_asan(self):
        """picker_renderer.h AA corners, dithering, shadows, ambient bg, and out-of-bounds clipping under ASan."""
        cflags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2", "freetype2", "libpng"], text=True))
        libs = shlex.split(subprocess.check_output(["pkg-config", "--libs", "sdl2", "freetype2", "libpng"], text=True))
        code = r"""
#define ALICEHUB_LINUX 1
#include <SDL.h>
#include "picker_renderer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel) { (void)out; (void)rel; return false; }

int main(void)
{
    /* 1. Integer sqrt exactness */
    assert(picker_isqrt32(0u) == 0u);
    assert(picker_isqrt32(1u) == 1u);
    assert(picker_isqrt32(15u) == 3u);
    assert(picker_isqrt32(16u) == 4u);
    assert(picker_isqrt32(1000000u) == 1000u);

    /* 2. Corner AA symmetry & intermediate alpha pixels */
    assert(picker_corner_alpha(0, 0, 100, 100, 20) == 0u);
    assert(picker_corner_alpha(99, 0, 100, 100, 20) == 0u);
    assert(picker_corner_alpha(0, 99, 100, 100, 20) == 0u);
    assert(picker_corner_alpha(99, 99, 100, 100, 20) == 0u);
    assert(picker_corner_alpha(50, 50, 100, 100, 20) == 255u);
    bool saw_aa = false;
    for (int r = 0; r < 20; ++r) {
        for (int c = 0; c < 20; ++c) {
            unsigned a = picker_corner_alpha(c, r, 100, 100, 20);
            assert(a == picker_corner_alpha(99 - c, r, 100, 100, 20));
            assert(a == picker_corner_alpha(c, 99 - r, 100, 100, 20));
            if (a > 0u && a < 255u)
                saw_aa = true;
        }
    }
    assert(saw_aa);

    /* 3. Dither helper never overflows at white */
    assert(picker_rgb_dither(0xFFFFFFu, 0, 1) == 0xFFFFu);
    assert(picker_rgb_dither(0x000000u, 0, 0) == 0x0000u);

    /* 4. Drawing primitives with clipping & extreme coords under ASan */
    u16 *fb = calloc((size_t)PICKER_WIDTH * PICKER_HEIGHT, sizeof(u16));
    assert(fb);
    Picker p = { .pixels = fb, .stride = PICKER_WIDTH };

    picker_ambient_bg(fb, PICKER_WIDTH, PICKER_HEIGHT, ACCENT_ROSE);
    assert(fb[0] != 0 || fb[PICKER_WIDTH * 100 + 200] != 0);

    picker_panel_alpha(&p, -20, -15, 60, 50, 16, PRIMARY, 200u);
    picker_panel(&p, PICKER_WIDTH - 25, PICKER_HEIGHT - 20, 80, 60, 40, ACCENT_CYAN);
    picker_gradient_panel(&p, -10, 100, 1300, 80, 24, SURFACE_HI, SURFACE, 240u);
    picker_gradient_h_bar(&p, -5, 95, PICKER_WIDTH + 20, 2, ACCENT_ROSE, PRIMARY, ACCENT_CYAN);
    picker_stroke_aa(&p, -8, -8, 120, 90, 22, 2, ACCENT_ROSE, 255u);
    picker_shadow(&p, 0, 0, 200, 200, 20, 12, 6, 150u);
    picker_dim_rect(&p, -10, -10, PICKER_WIDTH + 20, PICKER_HEIGHT + 20, 128u);

    /* Zero/negative sizes are no-ops */
    picker_panel(&p, 10, 10, 0, 10, 4, INK);
    picker_gradient_panel(&p, 10, 10, 10, -5, 4, INK, MUTED, 255u);
    picker_stroke_aa(&p, 10, 10, 10, 10, 4, 0, INK, 255u);

    /* Clipped rounded image blit */
    u16 img[32 * 32];
    for (int i = 0; i < 32 * 32; ++i) img[i] = picker_rgb(ACCENT_AMBER);
    picker_image(&p, -10, -10, 32, 32, 10, img);
    picker_image(&p, PICKER_WIDTH - 16, PICKER_HEIGHT - 16, 32, 32, 10, img);

    free(fb);
    puts("PICKER_RENDERER_OK");
    return 0;
}
"""
        out = self._compile_and_run(code, extra_flags=cflags, link_flags=libs)
        self.assertEqual(out, "PICKER_RENDERER_OK")

    def test_switch_launcher_compiles_cleanly_with_mock_libnx(self):
        """cmake/switch/launcher.c must type-check cleanly for Switch with -Wall -Wextra -Werror."""
        cflags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2", "freetype2", "libpng", "zlib"], text=True))
        with tempfile.TemporaryDirectory() as tmp:
            mock = Path(tmp) / "mock"
            mock.mkdir()
            (mock / "switch.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int Result;
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
#define RGB565_FROM_RGB8(r, g, b) ((u16)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
typedef struct { u64 x; } Reg64;
typedef struct { u32 error_desc; Reg64 pc, lr, sp, far; } ThreadExceptionDump;
typedef struct { int unused; } NWindow;
typedef struct { int unused; } Framebuffer;
typedef struct { int unused; } PadState;
typedef struct { int unused; } PadRepeater;
typedef struct { const unsigned char *address; size_t size; } PlFontData;
enum {
    PIXEL_FORMAT_RGB_565 = 4,
    PlServiceType_User = 0,
    PlSharedFontType_Standard = 0,
    PlSharedFontType_ChineseSimplified = 1,
    PlSharedFontType_ExtChineseSimplified = 2,
    PlSharedFontType_ChineseTraditional = 3,
    PlSharedFontType_KO = 4,
    PlSharedFontType_NintendoExt = 5,
    PlSharedFontType_Total = 6,
    HidNpadStyleSet_NpadStandard = 1,
    HidNpadButton_A = 1ULL << 0,
    HidNpadButton_B = 1ULL << 1,
    HidNpadButton_X = 1ULL << 2,
    HidNpadButton_Y = 1ULL << 3,
    HidNpadButton_Plus = 1ULL << 10,
    HidNpadButton_Left = 1ULL << 12,
    HidNpadButton_Up = 1ULL << 13,
    HidNpadButton_Right = 1ULL << 14,
    HidNpadButton_Down = 1ULL << 15,
};
Result romfsInit(void);
void romfsExit(void);
Result plInitialize(int s);
void plExit(void);
Result plGetSharedFontByType(PlFontData *f, int t);
NWindow *nwindowGetDefault(void);
Result nwindowSetDimensions(NWindow *w, u32 width, u32 height);
Result framebufferCreate(Framebuffer *fb, NWindow *w, u32 width, u32 height, int fmt, u32 num);
Result framebufferMakeLinear(Framebuffer *fb);
void framebufferClose(Framebuffer *fb);
void *framebufferBegin(Framebuffer *fb, u32 *stride);
void framebufferEnd(Framebuffer *fb);
void padConfigureInput(u32 max, u32 styles);
void padInitializeDefault(PadState *p);
void padUpdate(PadState *p);
u64 padGetButtonsDown(const PadState *p);
u64 padGetButtons(const PadState *p);
void padRepeaterInitialize(PadRepeater *r, u32 delay, u32 rate);
void padRepeaterUpdate(PadRepeater *r, u64 buttons);
u64 padRepeaterGetButtons(const PadRepeater *r);
bool appletMainLoop(void);
void svcSleepThread(int64_t ns);
Result nvInitialize(void);
void nvExit(void);
bool envHasNextLoad(void);
Result envSetNextLoad(const char *path, const char *argv);
ssize_t decode_utf8(u32 *out, const u8 *in);
""",
                encoding="utf-8",
            )
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                    "-D__SWITCH__", "-DALICEHUB_SWITCH_XSYSTEM4", '-DALICEHUB_ENGINE="xsystem4"',
                    "-DALICEHUB_PICKER_COMPRESSED_FONT_SIZE=1024",
                    "-I", str(mock), "-I", str(SWITCH_DIR), "-I", str(HUB_DIR),
                    *cflags,
                    str(SWITCH_DIR / "launcher.c"),
                ],
                check=True,
            )

    def test_app_transition_snapshot_ordering_and_structural_invariants(self):
        """app.c must back up prev_frame before draw_frame_contents for page turns and preserve hint layout."""
        app_c = (HUB_DIR / "app.c").read_text(encoding="utf-8")
        draw_frame = app_c.split("static void draw_frame(HubApp *app)", 1)[1].split("static void dispatch(", 1)[0]
        self.assertLess(draw_frame.index("app->prev_frame_ready = true;"),
                        draw_frame.index("draw_frame_contents(app);"))
        self.assertIn("start_page_transition(", app_c)
        self.assertIn("comp_ms >= app->screen_anim_start_ms", draw_frame)
        self.assertIn('if (back)\n        picker_hint(p, 1094, "B", back, false);', app_c)

        launcher_c = (SWITCH_DIR / "launcher.c").read_text(encoding="utf-8")
        self.assertIn('#include "hub/ui_anim.h"', launcher_c)
        self.assertIn("picker_ambient_bg(", launcher_c)
        self.assertIn("ui_step_exp_f(&card_lift[s]", launcher_c)

        runtime_menu_c = (HUB_DIR / "runtime_menu.c").read_text(encoding="utf-8")
        self.assertIn('#include "ui_anim.h"', runtime_menu_c)
        self.assertIn("rm_ambient_bg(", runtime_menu_c)
        self.assertIn("rm_fill_rounded(panel, 334, 74, 276, 156, 8, 0x0d1422u, 255u);", runtime_menu_c)


if __name__ == "__main__":
    unittest.main()
