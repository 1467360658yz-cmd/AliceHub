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
static enum { NORMAL, BACKGROUND, STALLED, INCOMPLETE, UNBOUND, RESET, BAD_CLOCK,
              GPU, GPU_PENDING, GPU_DISJOINT, FRAME_ERROR, LATE_STOP } mode;
static int attempts, textures, draws, shutdowns, uploads, phase;
static int queries, reads, busy;
static bool presented;
static struct render_report report;

Uint32 SDL_GetTicks(void) { return 1000 + 10 * attempts; }
void SDL_Delay(Uint32 ms) { (void)ms; }
SDL_GLContext SDL_GL_GetCurrentContext(void) { return &config; }
int SDL_PollEvent(SDL_Event *event) {
    if ((mode == BACKGROUND && attempts == 2) || (mode == LATE_STOP && attempts == 31)) {
        event->type = SDL_APP_WILLENTERBACKGROUND;
        return 1;
    }
    return 0;
}
static Texture target = { .handle = 16, .ctx_gen = 1 };
Texture *gfx_main_surface(void) { return &target; }
const GLubyte *glGetString(GLenum name) {
    assert(name == GL_RENDERER);
    return (const GLubyte *)"Test renderer";
}
void glGetIntegerv(GLenum param, GLint *value) {
    if (param == GPU_DISJOINT_EXT) {
        *value = mode == GPU_DISJOINT && attempts == 10;
        return;
    }
    assert(param == GL_DRAW_FRAMEBUFFER_BINDING);
    *value = mode == UNBOUND ? 0 : 1;
}
SDL_bool SDL_GL_ExtensionSupported(const char *name) {
    assert(!strcmp(name, "GL_EXT_disjoint_timer_query"));
    return mode == GPU || mode == GPU_PENDING || mode == GPU_DISJOINT ? SDL_TRUE : SDL_FALSE;
}
void glGenQueries(GLsizei n, GLuint *ids) {
    for (int i = 0; i < n; i++) ids[i] = ++queries;
}
void glDeleteQueries(GLsizei n, const GLuint *ids) {
    assert(ids[0] == 1 && queries == n && !busy);
    queries = 0;
}
void glBeginQuery(GLenum param, GLuint id) {
    assert(param == TIME_ELAPSED_EXT && !busy && id && (int)id <= queries);
    busy = 1;
}
void glEndQuery(GLenum param) {
    assert(param == TIME_ELAPSED_EXT && busy);
    busy = 0;
}
void glGetQueryObjectuiv(GLuint id, GLenum param, GLuint *result) {
    assert(id && param == GL_QUERY_RESULT_AVAILABLE);
    *result = mode != GPU_PENDING;
}
static void time_result(GLuint id, GLenum param, GLuint64 *result) {
    assert(mode != GPU_PENDING && id && param == GL_QUERY_RESULT);
    reads++;
    *result = 1325000;
}
void *SDL_GL_GetProcAddress(const char *name) {
    assert(!strcmp(name, "glGetQueryObjectui64vEXT"));
    return time_result;
}
GLenum glCheckFramebufferStatus(GLenum binding) {
    assert(binding == GL_DRAW_FRAMEBUFFER);
    return mode == INCOMPLETE ? GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT : GL_FRAMEBUFFER_COMPLETE;
}
GLenum glGetError(void) { return mode == FRAME_ERROR && attempts == 12 ? GL_OUT_OF_MEMORY : GL_NO_ERROR; }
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
void gfx_update_texture_with_pixels(Texture *t, void *pixels) {
    assert(t->handle && pixels && t->w == t->h && t->w == 256);
    uploads++;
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
    // The first frame of each phase is drawn before its progress notification.
    if (mode != STALLED) {
        int current = attempts / 7;
        assert(draws == (current == DRAW_CALLS ? 24 * 8 : 24) + 4 + (current == OVERDRAW ? 4 : 0));
    }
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
    if (mode == BAD_CLOCK && attempts == 6) return 100;
    return (int64_t)SDL_GetTicks() * 1000000 - (attempts == 4 ? 500000 : 0);
}
static void started(void *p, int index) {
    assert(p == &report && phase == index && attempts == 1 + index * 7);
    phase++;
}
static int run(int test) {
    mode = test;
    attempts = uploads = phase = reads = 0;
    int status = render_test_run(720, 24, &report, started, &report);
    assert(!textures && !queries && !busy);
    if (status) assert(!report.count);
    return status;
}
int main(void) {
    assert(render_test_run(900, 24, &report, NULL, NULL) != 0);
    assert(render_test_run(720, 25, &report, NULL, NULL) != 0);
    assert(render_test_run(720, 24, NULL, NULL, NULL) != 0);
    assert(run(NORMAL) == 0);
    assert(attempts == 35 && report.count == 19 && phase == 5 && uploads == 8 && shutdowns == 1);
    assert(!strcmp(report.renderer, "Test renderer"));
    // The fifth swap fails. The next measured interval must cover both attempts.
    const int expected[] = {9500, 20500, 10000};
    for (int i = 0; i < report.count; i++) {
        int32_t *row = report.samples + i * FIELDS;
        assert(row[PHASE] == (i + 1) / 4);
        assert(row[INTERVAL_US] == (i < 3 ? expected[i] : 10000));
        assert(row[DRAW_US] >= 0 && row[SWAP_US] >= 0 && row[THREAD_US] >= 0);
        assert(row[GPU_US] == -1 && row[RETRIES] == (i == 1));
    }
    assert(run(BACKGROUND) && attempts == 2);
    assert(run(STALLED) && attempts >= 200);
    assert(run(INCOMPLETE) && !attempts);
    assert(run(UNBOUND) && !attempts);
    assert(run(RESET) && attempts == 1);
    assert(run(BAD_CLOCK) && attempts == 6);
    assert(run(FRAME_ERROR));
    assert(run(LATE_STOP) && attempts == 31);
    assert(run(GPU) == 0 && reads == report.count && report.samples[GPU_US] == 1325);
    assert(report.samples[(report.count - 1) * FIELDS + GPU_US] == 1325);
    assert(run(GPU_PENDING) == 0 && !reads && report.samples[GPU_US] == -1);
    assert(run(GPU_DISJOINT) == 0 && reads && report.samples[GPU_US] == -1);
    assert(shutdowns == 12);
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
