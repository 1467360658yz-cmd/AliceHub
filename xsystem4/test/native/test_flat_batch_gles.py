"""Compare FLAT instancing with scalar draws and count synchronous readbacks on GLES3."""

from pathlib import Path
import subprocess
import tempfile
import unittest

if __package__:
    from .test_flat_and_blur_perf_regressions import CC, ROOT, find_gles_env, run_gles_binary
else:
    from test_flat_and_blur_perf_regressions import CC, ROOT, find_gles_env, run_gles_binary


HARNESS = r"""
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "parts/render.c"
#include "plugin.h"

struct config config = { .view_width = 64, .view_height = 64 };
struct parts_context *parts_current;
static struct parts clip;

char *sjis_filename2utf(const char *s, size_t len) { return strdup("flat-batch-test"); }
void modifier_on_frame(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct parts *parts_try_get(int n) { return n == 1 ? &clip : NULL; }
void parts_world_matrix(struct parts *p, mat4 m) { glm_mat4_identity(m); }
bool parts_build_construction_process(struct parts *p, struct parts_construction_process *cp)
{
    abort();
}

static int calls, quads, reads;
void __real_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices);
void __wrap_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    calls++;
    quads++;
    __real_glDrawElements(mode, count, type, indices);
}
void __real_glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei n);
void __wrap_glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei n)
{
    calls++;
    quads += n;
    __real_glDrawElementsInstanced(mode, count, type, indices, n);
}
void __real_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data);
void __wrap_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data)
{
    reads++;
    __real_glReadPixels(x, y, w, h, format, type, data);
}

static void check_flat(bool mixed)
{
    enum { N = 73 };
    Texture textures[2] = {0}, dst = {0};
    uint8_t atlas[8 * 8 * 4];
    for (int i = 0; i < 64; i++) {
        atlas[4*i] = i * 4;
        atlas[4*i + 1] = 64;
        atlas[4*i + 2] = 255 - i * 4;
        atlas[4*i + 3] = 200;
    }
    gfx_init_texture_with_pixels(&textures[0], 8, 8, atlas);
    gfx_init_texture_rgb(&textures[1], 8, 8, (SDL_Color){23, 210, 5, 255});
    gfx_init_texture_blank(&dst, 64, 64);
    struct parts_common *mask = &clip.states[0].common;
    mask->w = 48;
    mask->h = 48;
    gfx_init_texture_rgba(&mask->texture, 48, 48, (SDL_Color){0, 0, 0, 147});
    struct flat_library libs[2] = { {.type=FLAT_LIB_CG}, {.type=FLAT_LIB_CG} };
    struct flat_key_data_graphic keys[N] = {0};
    struct flat_timeline timelines[N] = {0};
    int indices[N] = {0};
    for (int i = 0; i < N; i++) {
        keys[i] = (struct flat_key_data_graphic){
            .pos_x = 12 + (i * 3) % 24, .pos_y = 8 + (i * 5) % 27,
            .scale_x = 2, .scale_y = 2,
            .alpha = 64 + i, .mul_r = 255 - i, .mul_g = 255, .mul_b = 180,
            .add_b = i, .area_x = i % 3, .area_y = i % 4, .area_width = 5, .area_height = 4,
            .draw_filter = mixed ? (i / 8) % 4 : 0,
            .reverse_lr = i % 2,
        };
        if (mixed && i % 5 == 0)
            indices[i] = 1;
        timelines[i].type = FLAT_TIMELINE_GRAPHIC;
        timelines[i].frame_count = timelines[i].graphic.count = 1;
        timelines[i].graphic.keys = &keys[i];
    }
    struct flat flat = { .nr_timelines=N, .timelines=timelines, .nr_libraries=2, .libraries=libs };
    struct parts_flat_asset asset = { .root_timeline_lib_idx=indices };
    struct flat_layer_state layer = {0};
    struct parts_flat f = {
        .asset=&asset, .flat=&flat, .textures=textures, .root_state=&layer, .nr_libraries=2
    };
    struct parts p = {0};
    p.global.alpha = 255;
    p.global.multiply_color = (SDL_Color){255,255,255,255};
    p.alpha_clipper_parts_no = mixed ? 1 : 0;
    uint8_t *ref = NULL;
    assert(parts_shader.supports_instances);
    for (int batch = 0; batch < 2; batch++) {
        parts_shader.supports_instances = batch;
        GLuint fb = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, &dst, 0, 0, 64, 64);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        calls = quads = 0;
        parts_render_pass_begin();
        parts_render_flat(&p, &f);
        assert(quads == N);
        if (!batch)
            assert(calls == N);
        else if (!mixed)
            assert(calls == (N + FLAT_BATCH_CAPACITY - 1) / FLAT_BATCH_CAPACITY);
        else
            assert(calls > 4 && calls < N);
        printf("mixed=%d batched=%d quads=%d calls=%d\n", mixed, batch, quads, calls);
        parts_render_pass_end();
        gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fb);
        uint8_t *pixels = gfx_get_pixels(&dst);
        assert(glGetError() == GL_NO_ERROR);
        if (!batch) {
            assert(pixels[(64 * 19 + 21) * 4 + 3] != 0);
            ref = pixels;
        } else {
            assert(!memcmp(ref, pixels, 64 * 64 * 4));
            free(pixels);
            free(ref);
        }
    }
    gfx_delete_texture(&mask->texture);
    gfx_delete_texture(&textures[0]);
    gfx_delete_texture(&textures[1]);
    gfx_delete_texture(&dst);
}

static void check_alpha(void)
{
    struct sact_sprite sprite = {0};
    uint8_t alpha[64] = {0, 1, 127, 255};
    gfx_init_texture_amap(&sprite.texture, 8, 8, alpha, (SDL_Color){0});
    reads = 0;
    for (int i = 0; i < 64; i++)
        assert(sprite_get_amap_value(&sprite, i % 8, i / 8) == alpha[i]);
    printf("alpha samples=64 reads=%d\n", reads);
    assert(reads == 3);
    assert(sprite_get_amap_value(&sprite, -1, 0) == 0 && reads == 3);
    struct draw_plugin plugin = {0};
    sprite.plugin = &plugin;
    assert(sprite_get_amap_value(&sprite, 0, 0) == 0 && reads == 4);
    sprite.plugin = NULL;
    gfx_invalidate_texture_alpha(&sprite.texture);
    assert(sprite_get_amap_value(&sprite, 0, 0) == 0 && reads == 5);
    gfx_delete_texture(&sprite.texture);
}

int main(void)
{
    gfx_init();
    parts_render_init();
    check_flat(false);
    check_flat(true);
    check_alpha();
    SDL_GLContext old = SDL_GL_GetCurrentContext();
    SDL_GLContext replacement = SDL_GL_CreateContext(sdl.window);
    assert(replacement && replacement != old);
    gfx_restore_window();
    SDL_GL_DeleteContext(old);
    check_flat(true);
    assert(glGetError() == GL_NO_ERROR);
    return 0;
}
"""


class FlatBatchTests(unittest.TestCase):
    def test_pixels_draw_order_reset_and_alpha_readback(self):
        includes = find_gles_env()
        if not includes:
            self.skipTest("SDL2, cglm or GLES3 headers unavailable")
        lib = ROOT / "subprojects/libsys4"
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            src = directory / "batch.c"
            src.write_text(HARNESS, encoding="utf-8")
            exe = directory / "batch"
            subprocess.run([
                CC, "-std=gnu11", "-O0", "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                *(f"-I{path}" for path in includes),
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{lib / 'include'}",
                str(src), str(ROOT / "src/video.c"), str(ROOT / "src/draw.c"),
                str(ROOT / "src/sprite.c"), str(ROOT / "src/parts/flat.c"),
                str(lib / "src/system.c"), str(lib / "src/mt19937int.c"),
                str(lib / "src/hashtable.c"), "-Wl,--gc-sections",
                "-Wl,--wrap=glDrawElements", "-Wl,--wrap=glDrawElementsInstanced",
                "-Wl,--wrap=glReadPixels", "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2",
                "-lm", "-o", str(exe),
            ], check=True)
            try:
                result = run_gles_binary(exe, directory)
            except subprocess.CalledProcessError as error:
                self.fail(f"{error.stdout}\\n{error.stderr}")
            self.assertIn("mixed=0 batched=1 quads=73 calls=4", result.stdout)
            self.assertIn("alpha samples=64 reads=3", result.stdout)


if __name__ == "__main__":
    unittest.main()
