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

static void check_sparse(void)
{
    // Non-power-of-two dimensions, faint edges, mirrored coordinates and
    // pixels crossing both internal cell borders exercise linear sampling.
    enum { W = 513, H = 385 };
    uint8_t *image = calloc((size_t)W * H, 4);
    assert(image);
    for (int y = 180; y <= 204; y++) {
        for (int x = 239; x < 277; x++) {
            uint8_t *p = image + (y * W + x) * 4;
            p[0] = 235;
            p[1] = x;
            p[2] = y;
            p[3] = (x * 17 + y) % 255 + 1;
        }
    }
    image[3] = 1;
    image[W * H * 4 - 1] = 255;
    struct flat_regions *regions = flat_regions_build(image, W, H);
    assert(regions && regions->count > 1);
    int covered = 0;
    for (int i = 0; i < regions->count; i++) {
        Rectangle r = regions->rects[i];
        assert(r.x >= 0 && r.y >= 0 && r.x+r.w <= W && r.y+r.h <= H);
        covered += r.w*r.h;
    }
    assert(covered < W * H / 10);
    for (int y=0; y<H; y++) for (int x=0; x<W; x++) {
        int hits = 0;
        for (int i=0; i<regions->count; i++) {
            Rectangle r = regions->rects[i];
            hits += (x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h);
        }
        assert(hits<=1);
        if ((x>=238 && x<=277 && y>=179 && y<=205) ||
            (x<=1 && y<=1) || (x>=W-2 && y>=H-2))
            assert(hits==1);
    }
    Texture tex = {0}, dst = {0}, rgba = {0}, replacement = {0};
    gfx_init_texture_with_pixels(&tex, W, H, image);
    gfx_init_texture_rgb(&dst, 64, 64, (SDL_Color){0,0,0,255});
    gfx_init_texture_blank(&rgba, 64, 64);
    gfx_init_texture_with_pixels(&replacement, W, H, image);
    struct flat_library lib = {.type=FLAT_LIB_CG};
    struct flat_key_data_graphic key = {
        .pos_x=-231.5f, .pos_y=-160.25f, .scale_x=1, .scale_y=1,
        .alpha=188, .mul_r=225, .mul_g=255, .mul_b=210, .add_b=32,
    };
    struct flat_timeline tl = {.type=FLAT_TIMELINE_GRAPHIC,.frame_count=1};
    tl.graphic.count=1;
    tl.graphic.keys=&key;
    int index = 0;
    struct flat fl = {.nr_timelines=1,.timelines=&tl,.nr_libraries=1,.libraries=&lib};
    struct parts_flat_asset asset = {.nr_libraries=1,.root_timeline_lib_idx=&index,
        .base_textures=&tex, .regions=&regions};
    struct flat_layer_state layer = {0};
    bool owned = false;
    Texture current = tex;
    struct string proxy = {0};
    struct string *override = NULL;
    struct parts_flat f = {.asset=&asset,.flat=&fl,.textures=&current,.root_state=&layer,
        .nr_libraries=1,.owns_texture=&owned,.proxy_cg_names=&override};
    struct parts p = {0};
    p.global.alpha = 255;
    p.global.multiply_color=(SDL_Color){255,255,255,255};
    assert(parts_shader.supports_instances);
    for (int flip=0; flip<2; flip++) {
        key.reverse_lr = flip;
        key.pos_x = flip ? 281.5f : -231.5f;
        uint8_t *ref=NULL;
        enum { SCALAR, SPARSE, OWNED, PROXY, REPLACED, OPAQUE, OFFSCREEN };
        for (int mode=SCALAR; mode<=OFFSCREEN; mode++) {
            parts_shader.supports_instances = mode != SCALAR;
            owned = mode == OWNED;
            override = mode == PROXY ? &proxy : NULL;
            current = mode == REPLACED ? replacement : tex;
            current.opaque = mode == OPAQUE;
            Texture *target = mode == OFFSCREEN ? &rgba : &dst;
            GLuint fb = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER,target,0,0,64,64);
            glClearColor(.1f,.2f,.3f,1);
            glClear(GL_COLOR_BUFFER_BIT);
            calls=quads=0;
            parts_render_pass_begin();
            if (mode == OFFSCREEN)
                parts_render_flat(&p, &f);
            else
                parts_render_flat_target(&p, &f, true);
            parts_render_pass_end();
            assert(calls==1 && quads==(mode==SPARSE?4:1));
            gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER,fb);
            uint8_t *px=gfx_get_pixels(target);
            assert(glGetError()==GL_NO_ERROR);
            if (!mode) {
                assert(px[4*(32*64+26)]!=px[0]);
                ref=px;
            } else if (mode == OFFSCREEN) {
                // Alpha-zero fragments replace destination alpha on RGBA.
                // This corner lies outside all sparse rectangles.
                assert(px[3] == 0 && px[4*(32*64+26)+3] != 0);
                for (int i = 0; i < 64*64; i++)
                    assert(!memcmp(px+4*i, ref+4*i, 3));
                free(px);
            } else {
                assert(!memcmp(ref,px,64*64*4));
                free(px);
            }
        }
        free(ref);
    }
    gfx_delete_texture(&replacement);
    gfx_delete_texture(&rgba);
    gfx_delete_texture(&dst);
    gfx_delete_texture(&tex);
    free(regions);
    memset(image,255,W*H*4);
    assert(!flat_regions_build(image,W,H));
    free(image);
}

int main(void)
{
    gfx_init();
    parts_render_init();
    check_flat(false);
    check_flat(true);
    check_sparse();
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
                str(src), str(ROOT / "src/video.c"), str(ROOT / "src/draw.c"), str(ROOT / "src/shader_cache.c"),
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
