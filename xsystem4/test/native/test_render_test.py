"""Exercise the Android renderer benchmark against a deterministic swap clock."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]

HARNESS = r"""
#include <assert.h>
#include <SDL.h>
#define __ANDROID__
#define RENDER_TEST_WARMUP_MS 20
#define RENDER_TEST_DURATION_MS 40
#include "render_test.c"

struct config config;
static enum { NORMAL, BACKGROUND, STALLED, INCOMPLETE, UNBOUND, RESET } mode;
static int attempts, samples, textures, draws, shutdowns;
static bool presented;

Uint32 SDL_GetTicks(void) { return 1000 + 10 * attempts; }
void SDL_Delay(Uint32 ms) { (void)ms; }
SDL_GLContext SDL_GL_GetCurrentContext(void) { return &config; }
int SDL_PollEvent(SDL_Event *event) {
    if (mode != BACKGROUND || attempts != 2) return 0;
    event->type = SDL_APP_WILLENTERBACKGROUND;
    return 1;
}
static Texture target = { .handle = 16, .ctx_gen = 1 };
Texture *gfx_main_surface(void) { return &target; }
void glGetIntegerv(GLenum param, GLint *value) {
    assert(param == GL_DRAW_FRAMEBUFFER_BINDING);
    *value = mode == UNBOUND ? 0 : 1;
}
GLenum glCheckFramebufferStatus(GLenum binding) {
    assert(binding == GL_DRAW_FRAMEBUFFER);
    return mode == INCOMPLETE ? GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT : GL_FRAMEBUFFER_COMPLETE;
}
GLenum glGetError(void) { return GL_NO_ERROR; }
int gfx_init(void) {
    assert(config.view_width == 1280 && config.view_height == 720);
    return 0;
}
void gfx_fini(void) { shutdowns++; }
void gfx_update_screen_scale(void) {}
void gfx_clear(void) { draws = 0; }
void gfx_init_texture_with_pixels(Texture *t, int w, int h, void *pixels) {
    assert(w > 0 && h > 0 && pixels);
    *t = (Texture){ .handle = ++textures, .w = w, .h = h };
}
void gfx_delete_texture(Texture *t) {
    if (t->handle) textures--;
    t->handle = 0;
}
void gfx_render_quadrilateral(Texture *t, struct gfx_vertex v[4]) {
    assert(t->handle && v);
    draws++;
}
void gfx_swap(void) {
    assert(draws == 24 + 3);  // Sprites plus three scenery layers.
    attempts++;
    if (mode == RESET) target.ctx_gen++;
    assert(attempts < 1000);
}
void gfx_mark_frame_presented(void) { presented = mode != STALLED && attempts != 5; }
bool gfx_consume_frame_presented(void) {
    bool result = presented;
    presented = false;
    return result;
}
int64_t gfx_android_last_swap_ns(void) {
    // The fourth swap finished half a millisecond before the limiter woke.
    return (int64_t)SDL_GetTicks() * 1000000 - (attempts == 4 ? 500000 : 0);
}
static void sample(int64_t us) {
    // First three swaps warm up. The fifth fails, so the next interval spans two attempts.
    const int64_t expected[] = {9500, 20500, 10000};
    assert(mode == NORMAL && samples < 3 && us == expected[samples]);
    samples++;
}
int main(void) {
    assert(render_test_run(900, 24, sample) != 0);
    assert(render_test_run(720, 25, sample) != 0);
    assert(render_test_run(720, 24, sample) == 0);
    assert(attempts == 7 && samples == 3 && textures == 0 && shutdowns == 1);
    mode = BACKGROUND;
    attempts = 0;
    assert(render_test_run(720, 24, sample) != 0);
    assert(attempts == 2 && textures == 0 && shutdowns == 2);
    mode = STALLED;
    attempts = 0;
    assert(render_test_run(720, 24, sample) != 0);
    assert(attempts >= 200 && textures == 0 && shutdowns == 3);
    attempts = 0;
    mode = INCOMPLETE;
    assert(render_test_run(720, 24, sample) != 0 && attempts == 0);
    mode = UNBOUND;
    assert(render_test_run(720, 24, sample) != 0 && attempts == 0);
    mode = RESET;
    assert(render_test_run(720, 24, sample) != 0 && attempts == 1);
    assert(samples == 3 && textures == 0 && shutdowns == 6);
}
"""


class RenderTest(unittest.TestCase):
    def test_swap_intervals_and_interruptions(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "test.c"
            source.write_text(HARNESS, encoding="utf-8")
            binary = Path(tmp) / "test"
            subprocess.run([
                os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-DUSE_GLES", "-Wall", "-Wextra", "-Werror",
                "-I", os.environ.get("SDL2_INCLUDE", "/usr/include/SDL2"),
                "-I", os.environ.get("GLES_INCLUDE", "/usr/include"),
                "-I", str(ROOT / "include"), "-I", str(ROOT / "src"),
                str(source), "-lm", "-o", str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True, timeout=5)


if __name__ == "__main__":
    unittest.main()
