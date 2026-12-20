#!/usr/bin/env python3
"""Regression tests for Evenicle 1 3D particle effects & transparent depth writes.

Covers:
1. Pre-load motion state/frame configuration on RE_ITYPE_PARTICLE_EFFECT
   (Evenicle 1's CCharaPolyData@InitEffectData calls SetType(PARTICLE_EFFECT) ->
   SetMotionFrame -> SetMotionState(LOOP) -> SetMotionFrameRange -> LoadInstance).
   Verifies motion survives unload/load, RE_build_model before Load does not
   clobber pre-load state, and reloading a new effect updates frame/loop ranges
   for both SealEngine (.3de) and ReignEngine (.pae).
2. s3de_calc_frame_range() object-timeline [min_frame, max_frame] computation
   (matching SealEngine's CParticleEffect frame-range calculation) including
   fallback when loop_start_frame / loop_end_frame are unset (-1, e.g. P_bakuhatu).
3. Real Mesa GLES 3.0 rendering verification that DRAW_TRANSPARENT suppresses
   depth-buffer writes for transparent model meshes and billboards (fixing
   Evenicle 1 Fog Labyrinth d_bbg_eden02 fog planes depth-occluding semi-transparent
   ghost enemies like hitotsurei02), while preserving depth writes for DRAW_OPAQUE
   and restoring GL_DEPTH_WRITEMASK == GL_TRUE after RE_render().
"""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
CC = os.environ.get("CC", "cc")

LIBSYS4_CORE = [
    ROOT / "subprojects/libsys4/src/buffer.c",
    ROOT / "subprojects/libsys4/src/hashtable.c",
    ROOT / "subprojects/libsys4/src/string.c",
    ROOT / "subprojects/libsys4/src/system.c",
    ROOT / "subprojects/libsys4/src/utfsjis.c",
]


def _pkg_cflags(*pkgs: str) -> list[str]:
    try:
        out = subprocess.check_output(["pkg-config", "--cflags", *pkgs], text=True).strip()
        if out:
            return out.split()
    except Exception:
        pass
    return ["-I/usr/include/SDL2"]


def _find_gles_env():
    sdl2_inc = os.environ.get("SDL2_INCLUDE", "/usr/include/SDL2")
    cglm_inc = os.environ.get("CGLM_INCLUDE", "/usr/include")
    gles_inc = os.environ.get("GLES_INCLUDE", "/usr/include")
    if not (Path(sdl2_inc) / "SDL.h").exists():
        return None
    if not (Path(cglm_inc) / "cglm/cglm.h").exists():
        return None
    if not (Path(gles_inc) / "GLES3/gl3.h").exists():
        return None
    return sdl2_inc, cglm_inc, gles_inc


def _run_offscreen_gl(binary: Path, cwd: Path, args: list[str] | None = None):
    env = os.environ.copy()
    env["SDL_VIDEODRIVER"] = "offscreen"
    # Mesa 25 EGL offscreen rejects LIBGL_ALWAYS_SOFTWARE=1 when selecting swrast.
    env.pop("LIBGL_ALWAYS_SOFTWARE", None)
    return subprocess.run(
        [str(binary), *(args or [])],
        cwd=str(cwd),
        env=env,
        capture_output=True,
        text=True,
    )


class Evenicle13DParticlesAndTransparencyRegressionTests(unittest.TestCase):
    def test_particle_effect_preload_motion_and_s3de_frame_range(self):
        """Compile real reign.c + s3de.c under ASan+UBSan and verify:
        - Pre-load SetMotionState/SetMotionFrame/SetMotionFrameRange before LoadInstance
          for RE_ITYPE_PARTICLE_EFFECT (both SealEngine .3de and ReignEngine .pae).
        - RE_build_model before LoadInstance does not clobber pre-load state/frame.
        - Reloading updates frame/loop ranges while preserving motion state.
        - s3de_calc_frame_range() computes object [min_frame, max_frame] and falls back
          when loop_start_frame / loop_end_frame are -1.
        """
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/archive.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "xsystem4.h"
#include "gfx/gfx.h"
#include "sact.h"
#include "sprite.h"
#include "3d_internal.h"
#include "reign.h"

struct config config = {0};

// Minimal GL stubs (no real GL context needed for reign.c/s3de.c unit tests).
void glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = 1; }
void glActiveTexture(GLenum u) { (void)u; }
void glBindTexture(GLenum t, GLuint id) { (void)t; (void)id; }
void glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t; (void)p; (void)v; }
void glTexImage2D(GLenum t, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum tp, const void *p) {
    (void)t;(void)l;(void)i;(void)w;(void)h;(void)b;(void)f;(void)tp;(void)p;
}
void glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum f, GLenum tp, const void *p) {
    (void)t;(void)l;(void)x;(void)y;(void)w;(void)h;(void)f;(void)tp;(void)p;
}
void glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }

// Minimal engine stubs for symbols reachable from reign.c / s3de.c.
void gfx_delete_texture(struct texture *t) { (void)t; }
bool gfx_remap_texture(struct texture *t) { (void)t; return false; }
void gfx_invalidate_texture_alpha(struct texture *t) { (void)t; }
void gfx_register_reset_callback(void (*cb)(void *), void *user) { (void)cb; (void)user; }
void gfx_unregister_reset_callback(void (*cb)(void *), void *user) { (void)cb; (void)user; }
void gfx_init_texture_with_cg(struct texture *t, struct cg *cg) { (void)t; (void)cg; }
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
void sprite_bind_plugin(struct sact_sprite *sp, struct draw_plugin *dp) { (void)sp; (void)dp; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
bool scene_is_dirty = false;
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
void sprite_init_color(struct sact_sprite *sp, int w, int h, int r, int g, int b, int a) {
    (void)sp;(void)w;(void)h;(void)r;(void)g;(void)b;(void)a;
}
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
struct cg *cg_load_data(struct archive_data *d) { (void)d; return NULL; }
void cg_free(struct cg *c) { (void)c; }
struct ex *ex_read(const uint8_t *d, size_t s) { (void)d; (void)s; return NULL; }
void ex_free(struct ex *e) { (void)e; }
struct ex_value *ex_list_get(struct ex_list *l, size_t i) { (void)l; (void)i; return NULL; }
GLuint RE_load_aar_texture(struct archive *a, const char *d, const char *n, const char **e, int ne, bool *ha) {
    (void)a;(void)d;(void)n;(void)e;(void)ne;(void)ha; return 0;
}
struct aar_archive *aar_open(const char *file, int flags, int *error) { (void)file; (void)flags; (void)error; return NULL; }
struct afa_archive *afa_open(const char *file, int flags, int *error) { (void)file; (void)flags; (void)error; return NULL; }
int uncompress(unsigned char *dst, unsigned long *dl, const unsigned char *src, unsigned long sl) {
    (void)dst;(void)dl;(void)src;(void)sl; return -1;
}
int wav_get_unused_channel(void) { return -1; }
bool wav_prepare_from_archive_data(int ch, int flags, struct archive_data *d) { (void)ch;(void)flags;(void)d; return false; }
bool wav_play(int ch) { (void)ch; return false; }
bool wav_stop(int ch) { (void)ch; return false; }
bool wav_seek(int ch, int ms) { (void)ch; (void)ms; return false; }
bool wav_unprepare(int ch) { (void)ch; return false; }
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
char *gamedir_path(const char *p) { return xstrdup(p); }
struct cJSON *RE_to_json(struct sact_sprite *sp, bool verbose) { (void)sp; (void)verbose; return NULL; }

struct model *model_load(struct archive *a, const char *p, enum RE_plugin_version v) { (void)a;(void)p;(void)v; return NULL; }
void model_reset_gl(struct model *m, struct archive *a, enum RE_plugin_version v) { (void)m;(void)a;(void)v; }
void model_free(struct model *m) { (void)m; }
struct model *model_create_sphere(int r, int g, int b, int a) { (void)r;(void)g;(void)b;(void)a; return NULL; }
struct motion *motion_load(const char *n, struct RE_instance *i, struct archive *a) { (void)n;(void)i;(void)a; return NULL; }
void motion_free(struct motion *m) { free(m); }
struct RE_renderer *RE_renderer_new(enum RE_plugin_version v) { (void)v; return NULL; }
void RE_renderer_free(struct RE_renderer *r) { (void)r; }
void RE_renderer_reload_billboard_textures_by_path(struct RE_renderer *r, struct archive *a) { (void)r;(void)a; }
void RE_renderer_set_viewport_size(struct RE_renderer *r, int w, int h) { (void)r;(void)w;(void)h; }
bool RE_renderer_load_billboard_texture_by_no(struct RE_renderer *r, int no) { (void)r;(void)no; return false; }
struct billboard_texture *RE_renderer_load_billboard_texture_by_path(struct RE_renderer *r, struct archive *a, const char *p) {
    (void)r;(void)a;(void)p; return NULL;
}
struct height_detector *RE_renderer_create_height_detector(struct RE_renderer *r, struct model *m) { (void)r;(void)m; return NULL; }
void RE_renderer_free_height_detector(struct height_detector *h) { (void)h; }
bool RE_renderer_detect_height(struct height_detector *h, float x, float z, float *y) { (void)h;(void)x;(void)z;(void)y; return false; }
void RE_calc_view_matrix(struct RE_camera *c, vec3 up, mat4 out) { (void)c;(void)up; glm_mat4_identity(out); }
void RE_render(struct sact_sprite *sp) { (void)sp; }
GLuint RE_create_texture_from_cg(struct cg *cg, GLint wrap, bool *ha) { (void)cg;(void)wrap;(void)ha; return 0; }
bool lit_parse(uint8_t *d, size_t s, float *o) { (void)d;(void)s;(void)o; return false; }
void lit_reset(float *o) { memset(o, 0, RE_NR_LIGHT_PARAMS * sizeof(float)); }
struct ex_value *RE_ex_block(struct ex *e, const char *k) { (void)e;(void)k; return NULL; }
struct ex_value *RE_ex_field(const struct ex_tree *t, const char *k) { (void)t;(void)k; return NULL; }
bool RE_ex_int(const struct ex_tree *t, const char *k, int *o) { (void)t;(void)k;(void)o; return false; }
bool RE_ex_float(const struct ex_tree *t, const char *k, float *o) { (void)t;(void)k;(void)o; return false; }
bool RE_ex_vec2(const struct ex_tree *t, const char *k, vec2 o) { (void)t;(void)k;(void)o; return false; }
bool RE_ex_vec3(const struct ex_tree *t, const char *k, vec3 o) { (void)t;(void)k;(void)o; return false; }
const char *RE_ex_sjis_str(const struct ex_tree *t, const char *k) { (void)t;(void)k; return NULL; }
const char *RE_path_basename(const char *path) {
    const char *sl = strrchr(path, '\\');
    return sl ? sl + 1 : path;
}
struct archive_data *RE_get_aar_entry(struct archive *aar, const char *dir, const char *name, const char *ext) {
    (void)aar; (void)dir; (void)name; (void)ext; return NULL;
}
struct collider *collider_create_from_plugin(struct RE_plugin *p) { (void)p; return NULL; }
void collider_free(struct collider *c) { (void)c; }
bool collider_height(struct collider *c, vec2 p, float *h) { (void)c;(void)p;(void)h; return false; }
bool check_collision(struct collider *c, vec2 p0, vec2 p1, float r, vec2 out) { (void)c;(void)p0;(void)p1;(void)r;(void)out; return false; }
bool collider_raycast(struct collider *c, vec3 o, vec3 d, vec3 h) { (void)c;(void)o;(void)d;(void)h; return false; }
bool collider_find_path(struct collider *c, vec3 s, vec3 g, mat4 vp) { (void)c;(void)s;(void)g;(void)vp; return false; }
bool collider_optimize_path(struct collider *c) { (void)c; return false; }
int32_t iarray_read(struct iarray_reader *r) { (void)r; return 0; }
float iarray_read_float(struct iarray_reader *r) { (void)r; return 0.f; }
struct string *iarray_read_string_or_null(struct iarray_reader *r) { (void)r; return NULL; }
void iarray_write(struct iarray_writer *w, int32_t v) { (void)w;(void)v; }
void iarray_write_float(struct iarray_writer *w, float v) { (void)w;(void)v; }
void iarray_write_string_or_null(struct iarray_writer *w, struct string *s) { (void)w;(void)s; }

// Synthetic .pae stubs for ReignEngine particle effect test.
struct pae *pae_load(struct archive *a, const char *p, enum RE_plugin_version v) {
    (void)a; (void)v;
    struct pae *pae = xcalloc(1, sizeof(*pae));
    pae->nr_objects = 1;
    pae->objects = xcalloc(1, sizeof(struct pae_object));
    if (!strcmp(p, "Data\\Effect\\pae_a")) {
        pae->objects[0].begin_frame = 5;
        pae->objects[0].end_frame = 45;
    } else {
        pae->objects[0].begin_frame = 10;
        pae->objects[0].end_frame = 80;
    }
    return pae;
}
void pae_free(struct pae *p) { if (p) { free(p->objects); free(p); } }
void pae_reset_gl(struct pae *p, struct archive *a, enum RE_plugin_version v) { (void)p; (void)a; (void)v; }
struct particle_effect *particle_effect_create(struct pae *p) {
    struct particle_effect *e = xcalloc(1, sizeof(*e));
    e->pae = p;
    return e;
}
void particle_effect_free(struct particle_effect *e) { free(e); }
void particle_effect_update(struct RE_instance *inst) { (void)inst; }
void pae_calc_frame_range(struct pae *pae, struct motion *motion) {
    motion->frame_begin = motion->loop_frame_begin = (float)pae->objects[0].begin_frame;
    motion->frame_end = motion->loop_frame_end = (float)pae->objects[0].end_frame;
}

static bool feq(float a, float b) { return fabsf(a - b) < 1e-4f; }

static struct s3de *make_synthetic_s3de(const char *path, int loop_s, int loop_e,
                                        int first_f, int last_f, int count, int child_f) {
    struct s3de *s = xcalloc(1, sizeof(*s));
    s->path = xstrdup(path);
    s->loop_start_frame = loop_s;
    s->loop_end_frame = loop_e;
    s->nr_objects = 1;
    s->objects = xcalloc(1, sizeof(struct s3de_object));
    s->objects[0].name = xstrdup("obj0");
    s->objects[0].type = S3DE_OBJ_BILLBOARD;
    s->objects[0].particle_count = count;
    s->objects[0].child_frame = child_f;
    s->objects[0].nr_position_entries = 2;
    s->objects[0].position_list = xcalloc(2, sizeof(struct s3de_position_entry));
    s->objects[0].position_list[0].frame = first_f;
    s->objects[0].position_list[1].frame = last_f;
    return s;
}

static void test_s3de_calc_frame_range_cases(void) {
    struct motion m;

    // 1. Empty s3de (0 objects) -> [0, 0]
    struct s3de empty = { .loop_start_frame = -1, .loop_end_frame = -1, .nr_objects = 0 };
    memset(&m, 0, sizeof(m));
    s3de_calc_frame_range(&empty, &m);
    assert(feq(m.frame_begin, 0) && feq(m.frame_end, 0));
    assert(feq(m.loop_frame_begin, 0) && feq(m.loop_frame_end, 0));

    // 2. Looping effect like P_kaihuku: pos [0, 90], count=10, child_frame=60, loop=[30, 90]
    struct s3de *looping = make_synthetic_s3de("P_kaihuku", 30, 90, 0, 90, 10, 60);
    s3de_calc_frame_range(looping, &m);
    assert(feq(m.frame_begin, 0) && feq(m.frame_end, 150));
    assert(feq(m.loop_frame_begin, 30) && feq(m.loop_frame_end, 90));
    s3de_free(looping);

    // 3. One-shot effect without loop tags (like P_bakuhatu: loop=[-1,-1], pos [0, 10], count=5, child=16)
    struct s3de *oneshot = make_synthetic_s3de("P_bakuhatu", -1, -1, 0, 10, 5, 16);
    s3de_calc_frame_range(oneshot, &m);
    assert(feq(m.frame_begin, 0) && feq(m.frame_end, 26));
    assert(feq(m.loop_frame_begin, 0) && feq(m.loop_frame_end, 26));
    s3de_free(oneshot);

    // 4. particle_count == 1: end = max(first + child_frame, last)
    struct s3de *single_a = make_synthetic_s3de("s1a", -1, -1, 10, 40, 1, 50);
    s3de_calc_frame_range(single_a, &m);
    assert(feq(m.frame_begin, 10) && feq(m.frame_end, 60));
    s3de_free(single_a);

    struct s3de *single_b = make_synthetic_s3de("s1b", -1, -1, 10, 80, 1, 20);
    s3de_calc_frame_range(single_b, &m);
    assert(feq(m.frame_begin, 10) && feq(m.frame_end, 80));
    s3de_free(single_b);

    // 5. particle_count == 0 (e.g. camera object): end = max(first, last)
    struct s3de *cam = make_synthetic_s3de("cam", -1, -1, 5, 75, 0, 999);
    s3de_calc_frame_range(cam, &m);
    assert(feq(m.frame_begin, 5) && feq(m.frame_end, 75));
    s3de_free(cam);

    puts("PASS_S3DE_CALC_FRAME_RANGE");
}

static void dummy_archive_free(struct archive *a) { free(a); }
static struct archive_ops dummy_archive_ops = { .free = dummy_archive_free };
static struct archive *make_dummy_archive(void) {
    struct archive *a = xcalloc(1, sizeof(*a));
    a->ops = &dummy_archive_ops;
    return a;
}

static void test_seal_preload_motion_and_reload(void) {
    struct RE_plugin *plugin = xcalloc_aligned(1, struct RE_plugin);
    plugin->version = RE_SEAL_PLUGIN;
    plugin->aar = make_dummy_archive();
    plugin->mag_speed = 1;
    plugin->nr_instances = 4;
    plugin->instances = xcalloc(4, sizeof(struct RE_instance *));
    plugin->model_cache = ht_create(8);
    plugin->effect_cache = ht_create(8);

    // Pre-populate effect_cache with two synthetic .3de effects (looping & one-shot).
    struct s3de *s_kaihuku = make_synthetic_s3de("Data\\ParticleEffect\\P_kaihuku", 30, 90, 0, 90, 10, 60);
    struct s3de *s_bakuhatu = make_synthetic_s3de("Data\\ParticleEffect\\P_bakuhatu", -1, -1, 0, 10, 5, 16);
    ht_put(plugin->effect_cache, "Data\\ParticleEffect\\P_kaihuku", s_kaihuku);
    ht_put(plugin->effect_cache, "Data\\ParticleEffect\\P_bakuhatu", s_bakuhatu);

    int id = RE_create_instance(plugin);
    struct RE_instance *inst = plugin->instances[id];

    // Exact Evenicle 1 CCharaPolyData@InitEffectData call order:
    assert(RE_instance_set_type(inst, RE_ITYPE_PARTICLE_EFFECT));
    assert(inst->motion != NULL);
    assert(RE_motion_set_frame(inst->motion, 0.0f));
    assert(RE_motion_set_state(inst->motion, RE_MOTION_STATE_LOOP));
    assert(RE_motion_set_frame(inst->motion, 30.0f));
    assert(RE_motion_set_frame_range(inst->motion, 30.0f, 89.0f));

    // A tick before LoadInstance must NOT clobber pre-load frame/state!
    RE_build_model(plugin, 33);
    assert(inst->motion->state == RE_MOTION_STATE_LOOP);
    assert(feq(inst->motion->current_frame, 30.0f));

    // Now LoadInstance: must preserve state=LOOP and frame=30, and set ranges from .3de!
    assert(RE_instance_load(inst, "Data\\ParticleEffect\\P_kaihuku"));
    assert(inst->s3de_effect != NULL);
    assert(inst->motion != NULL);
    assert(inst->motion->state == RE_MOTION_STATE_LOOP);
    assert(feq(inst->motion->current_frame, 30.0f));
    assert(feq(inst->motion->frame_begin, 0.0f));
    assert(feq(inst->motion->frame_end, 150.0f));
    assert(feq(inst->motion->loop_frame_begin, 30.0f));
    assert(feq(inst->motion->loop_frame_end, 90.0f));

    // Ticking advances current_frame and wraps seamlessly inside [30, 90].
    RE_build_model(plugin, 500); // +15 frames at 30fps -> 45
    assert(feq(inst->motion->current_frame, 45.0f));
    RE_build_model(plugin, 2000); // +60 frames -> 105 -> wraps to 45
    assert(feq(inst->motion->current_frame, 45.0f));

    // Reloading a different .3de (loop=[-1,-1]) updates frame/loop ranges while preserving state!
    assert(RE_motion_set_frame(inst->motion, 0.0f));
    assert(RE_motion_set_state(inst->motion, RE_MOTION_STATE_NOLOOP));
    assert(RE_instance_load(inst, "Data\\ParticleEffect\\P_bakuhatu"));
    assert(inst->motion->state == RE_MOTION_STATE_NOLOOP);
    assert(feq(inst->motion->current_frame, 0.0f));
    assert(feq(inst->motion->frame_begin, 0.0f));
    assert(feq(inst->motion->frame_end, 26.0f));
    assert(feq(inst->motion->loop_frame_begin, 0.0f));
    assert(feq(inst->motion->loop_frame_end, 26.0f));
    RE_build_model(plugin, 500); // +15 frames -> 15, still playing!
    assert(inst->motion->state == RE_MOTION_STATE_NOLOOP);
    assert(feq(inst->motion->current_frame, 15.0f));
    RE_build_model(plugin, 500); // +15 -> clamped to 26 and stops!
    assert(inst->motion->state == RE_MOTION_STATE_STOP);
    assert(feq(inst->motion->current_frame, 26.0f));

    // Unloading via empty name preserves motion and stays safe across ticks.
    assert(RE_motion_set_state(inst->motion, RE_MOTION_STATE_LOOP));
    assert(RE_motion_set_frame(inst->motion, 12.0f));
    assert(RE_instance_load(inst, ""));
    assert(inst->s3de_effect == NULL);
    assert(inst->motion != NULL);
    RE_build_model(plugin, 33);
    assert(inst->motion->state == RE_MOTION_STATE_LOOP);
    assert(feq(inst->motion->current_frame, 12.0f));

    RE_plugin_free(plugin);
    puts("PASS_SEAL_PRELOAD_MOTION");
}

static void test_reign_pae_preload_motion_and_reload(void) {
    struct RE_plugin *plugin = xcalloc_aligned(1, struct RE_plugin);
    plugin->version = RE_REIGN_PLUGIN;
    plugin->aar = make_dummy_archive();
    plugin->mag_speed = 1;
    plugin->nr_instances = 4;
    plugin->instances = xcalloc(4, sizeof(struct RE_instance *));
    plugin->model_cache = ht_create(8);
    plugin->effect_cache = ht_create(8);

    int id = RE_create_instance(plugin);
    struct RE_instance *inst = plugin->instances[id];
    assert(RE_instance_set_type(inst, RE_ITYPE_PARTICLE_EFFECT));
    assert(inst->motion != NULL);
    assert(RE_motion_set_state(inst->motion, RE_MOTION_STATE_LOOP));
    assert(RE_motion_set_frame(inst->motion, 15.0f));

    assert(RE_instance_load(inst, "Data\\Effect\\pae_a"));
    assert(inst->motion->state == RE_MOTION_STATE_LOOP);
    assert(feq(inst->motion->current_frame, 15.0f));
    assert(feq(inst->motion->frame_begin, 5.0f));
    assert(feq(inst->motion->frame_end, 45.0f));

    assert(RE_instance_load(inst, "Data\\Effect\\pae_b"));
    assert(inst->motion->state == RE_MOTION_STATE_LOOP);
    assert(feq(inst->motion->frame_begin, 10.0f));
    assert(feq(inst->motion->frame_end, 80.0f));

    RE_plugin_free(plugin);
    puts("PASS_REIGN_PAE_PRELOAD_MOTION");
}

int main(void) {
    test_s3de_calc_frame_range_cases();
    test_seal_preload_motion_and_reload();
    test_reign_pae_preload_motion_and_reload();
    puts("PASS_ALL_PARTICLE_MOTION_UNIT");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            src = tdir / "particle_motion_test.c"
            exe = tdir / "particle_motion_test"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O1", "-g",
                "-Wall", "-Wextra",
                "-Wno-unused-parameter", "-Wno-unused-function", "-Wno-sign-compare",
                "-ffunction-sections", "-fdata-sections",
                "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                "-D_DEFAULT_SOURCE", "-DUSE_GLES",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{ROOT / 'src/3d'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                *_pkg_cflags("sdl2", "cglm"),
                str(src),
                str(ROOT / "src/3d/reign.c"),
                str(ROOT / "src/3d/s3de.c"),
                *[str(p) for p in LIBSYS4_CORE],
                "-Wl,--gc-sections", "-lm",
                "-o", str(exe),
            ]
            c_res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(c_res.returncode, 0, f"Compile failed:\n{c_res.stderr}")
            r_res = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(
                r_res.returncode,
                0,
                f"Unit test failed ({r_res.returncode}):\nSTDOUT:\n{r_res.stdout}\nSTDERR:\n{r_res.stderr}",
            )
            for marker in (
                "PASS_S3DE_CALC_FRAME_RANGE",
                "PASS_SEAL_PRELOAD_MOTION",
                "PASS_REIGN_PAE_PRELOAD_MOTION",
                "PASS_ALL_PARTICLE_MOTION_UNIT",
            ):
                self.assertIn(marker, r_res.stdout)

    def test_gles3_transparent_model_and_billboard_disable_depth_write(self):
        """End-to-end real Mesa GLES 3.0 rendering verification:
        1. A semi-transparent fog plane (mesh->is_transparent=true, NO MESH_NO_ZWRITE)
           belonging to a stage instance drawn BEFORE a semi-transparent ghost enemy
           behind it (exact Evenicle 1 d_bbg_eden02 + hitotsurei02 z-order) MUST NOT
           write to the depth buffer and MUST NOT occlude the ghost behind it.
        2. A transparent billboard drawn BEFORE a semi-transparent mesh behind it
           MUST NOT write to the depth buffer and MUST NOT occlude the mesh behind it.
        3. Opaque meshes in DRAW_OPAQUE MUST still write depth (occluding objects
           behind them), explicit MESH_NO_ZWRITE still disables depth writes in
           DRAW_OPAQUE, and GL_DEPTH_WRITEMASK is restored to GL_TRUE after RE_render().
        """
        env_paths = _find_gles_env()
        if not env_paths:
            self.skipTest("SDL2, cglm or GLES3 headers unavailable")
        sdl2_inc, cglm_inc, gles_inc = env_paths

        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <GLES3/gl3.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/hashtable.h"
#include "system4/file.h"
#include "gfx/gfx.h"
#include "gfx/gl.h"
#include "sact.h"
#include "sprite.h"
#include "xsystem4.h"
#include "3d_internal.h"
#include "reign.h"

struct config config = {0};
static SDL_Window *g_win = NULL;
static SDL_GLContext g_ctx = NULL;

int gfx_init(void) {
    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    g_win = SDL_CreateWindow("ev1-transp-test", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    assert(g_win != NULL);
    g_ctx = SDL_GL_CreateContext(g_win);
    assert(g_ctx != NULL);
    while (glGetError() != GL_NO_ERROR) {}
    return 0;
}

void gfx_register_reset_callback(void (*cb)(void *), void *user) { (void)cb; (void)user; }
void gfx_unregister_reset_callback(void (*cb)(void *), void *user) { (void)cb; (void)user; }
const char *gfx_glsl_preamble(void) { return "#version 300 es\nprecision highp float;\nprecision highp int;\n"; }
char *gfx_read_shader_source(const char *path) { return (char *)file_read(path, NULL); }
GLuint gfx_compile_shader_source(const char *label, GLenum type, const char *defines, const char *body, bool optional) {
    (void)label; (void)optional;
    const GLchar *parts[3] = { gfx_glsl_preamble(), defines ? defines : "", body };
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 3, parts, NULL);
    glCompileShader(sh);
    GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok); assert(ok == GL_TRUE);
    return sh;
}
GLuint gfx_load_shader_file(const char *path, GLenum type, const char *defines) {
    char *body = gfx_read_shader_source(path);
    assert(body != NULL);
    GLuint sh = gfx_compile_shader_source(path, type, defines, body, false);
    free(body);
    return sh;
}
#include "gfx/shader_cache.h"
bool gfx_shader_cache_is_enabled(void) { return false; }
bool gfx_shader_cache_compute_key(const char *const *vp, size_t nvp, const char *const *fp, size_t nfp,
    const struct gfx_shader_attrib *a, size_t na, char *out) {
    (void)vp;(void)nvp;(void)fp;(void)nfp;(void)a;(void)na;(void)out; return false;
}
GLuint gfx_shader_cache_load_program(const char *k) { (void)k; return 0; }
void gfx_shader_cache_prepare_program(GLuint p) { (void)p; }
bool gfx_shader_cache_store_program(const char *k, GLuint p) { (void)k; (void)p; return false; }
void gfx_begin_draw_target(Texture *t) { (void)t; }
void gfx_end_draw_target(void) {}
void gfx_load_shader(struct shader *s, const char *vp, const char *fp) {
    GLuint vs = gfx_load_shader_file(vp, GL_VERTEX_SHADER, NULL);
    GLuint fs = gfx_load_shader_file(fp, GL_FRAGMENT_SHADER, NULL);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok); assert(ok == GL_TRUE);
    glDeleteShader(vs); glDeleteShader(fs);
    s->program = prog;
}
void gfx_init_texture_rgba(struct texture *t, int w, int h, SDL_Color c) {
    t->w = w; t->h = h;
    uint8_t *buf = malloc((size_t)w * (size_t)h * 4);
    for (int i = 0; i < w * h; i++) {
        buf[i*4+0] = c.r; buf[i*4+1] = c.g; buf[i*4+2] = c.b; buf[i*4+3] = c.a;
    }
    glGenTextures(1, &t->handle);
    glBindTexture(GL_TEXTURE_2D, t->handle);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    glBindTexture(GL_TEXTURE_2D, 0);
    free(buf);
}
void gfx_delete_texture(struct texture *t) {
    if (t && t->handle) { glDeleteTextures(1, &t->handle); t->handle = 0; }
}
void *gfx_get_pixels(struct texture *t) {
    GLuint fbo = 0;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->handle, 0);
    uint8_t *px = malloc((size_t)t->w * (size_t)t->h * 4);
    glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    return px;
}
GLuint gfx_set_framebuffer(GLenum target, struct texture *t, int x, int y, int w, int h) {
    static GLuint fbo = 0;
    if (!fbo) glGenFramebuffers(1, &fbo);
    glBindFramebuffer(target, fbo);
    glFramebufferTexture2D(target, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->handle, 0);
    glViewport(x, y, w, h);
    return 0;
}
void gfx_reset_framebuffer(GLenum target, GLuint fbo) { glBindFramebuffer(target, fbo); }
void gfx_copy_with_alpha_map(struct texture *d, int dx, int dy, struct texture *s, int sx, int sy, int w, int h) {
    (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;
}
void gfx_copy(struct texture *d, int dx, int dy, struct texture *s, int sx, int sy, int w, int h) {
    (void)d;(void)dx;(void)dy;(void)s;(void)sx;(void)sy;(void)w;(void)h;
}
void gfx_copy_stretch(struct texture *d, int dx, int dy, int dw, int dh, struct texture *s, int sx, int sy, int sw, int sh) {
    (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh;
}
bool scene_is_dirty = false;
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
int vm_time(void) { return 0; }
void gfx_copy_stretch_blend_amap_alpha(struct texture *d, int dx, int dy, int dw, int dh,
    struct texture *s, int sx, int sy, int sw, int sh, int a) {
    (void)d;(void)dx;(void)dy;(void)dw;(void)dh;(void)s;(void)sx;(void)sy;(void)sw;(void)sh;(void)a;
}
void particle_object_calc_local_transform(struct RE_instance *i, struct particle_object *po,
    struct particle_instance *pi, float f, mat4 d) {
    (void)i;(void)po;(void)pi;(void)f; glm_mat4_identity(d);
}
void gfx_fill(struct texture *d, int x, int y, int w, int h, int r, int g, int b) {
    (void)d;(void)x;(void)y;(void)w;(void)h;(void)r;(void)g;(void)b;
}
struct texture *sprite_get_texture(struct sact_sprite *sp) { return &sp->texture; }
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
struct cg *cg_load_data(struct archive_data *d) { (void)d; return NULL; }
void cg_free(struct cg *c) { (void)c; }
void RE_instance_update_local_transform(struct RE_instance *inst) {
    glm_translate_make(inst->local_transform, inst->pos);
    glm_scale(inst->local_transform, inst->scale);
    glm_mat4_pick3(inst->local_transform, inst->normal_transform);
    inst->local_transform_needs_update = false;
}
bool RE_instance_is_mesh_hidden(const struct RE_instance *inst, int idx) { (void)inst; (void)idx; return false; }
void RE_instance_sync_bones(struct RE_instance *inst) { (void)inst; }
void RE_instance_upload_bones(struct RE_instance *inst) { (void)inst; }
void particle_billboard_camera_init(struct RE_camera *c, struct particle_billboard_camera *o) { (void)c; memset(o, 0, sizeof(*o)); }
void particle_object_calc_local_transform_cached(struct RE_instance *i, struct particle_object *po,
    struct particle_instance *pi, float f, const struct particle_billboard_camera *cc, mat4 d) {
    (void)i;(void)po;(void)pi;(void)f;(void)cc; glm_mat4_identity(d);
}
float pae_object_calc_alpha(struct pae_object *po, struct particle_instance *pi, float f) { (void)po;(void)pi;(void)f; return 1.f; }
bool s3de_particle_alpha(struct s3de_object_state *st, struct s3de_particle *p, float f, float *a) { (void)st;(void)p;(void)f;*a=1.f; return false; }
bool s3de_billboard_world_transform(struct RE_instance *i, struct s3de_object *o, struct s3de_object_state *st,
    struct s3de_particle *p, float f, mat3 cr, mat4 out) { (void)i;(void)o;(void)st;(void)p;(void)f;(void)cr; glm_mat4_identity(out); return false; }
bool s3de_mesh_world_transform(struct RE_instance *i, struct s3de_object *o, struct s3de_object_state *st,
    struct s3de_particle *p, float f, mat3 cr, vec3 cp, mat4 out) { (void)i;(void)o;(void)st;(void)p;(void)f;(void)cr;(void)cp; glm_mat4_identity(out); return false; }
void mpr_evaluate_object(const struct mpr *m, float f, struct RE_instance *inst, struct mpr_modulation *out) {
    (void)m; (void)f;
    out->alpha = inst->alpha;
    glm_vec3_copy((float *)inst->diffuse, out->diffuse);
    glm_vec3_copy((float *)inst->ambient, out->ambient);
}
void mpr_evaluate_mesh(const struct mpr_track_set *mt, float f, const struct mpr_modulation *base, struct mpr_modulation *out) {
    (void)mt; (void)f; *out = *base;
}
void mpr_build_mat_tex_index(const struct model *m, const struct RE_instance *i, const struct mpr *mpr, float f, int *out) {
    (void)i; (void)mpr; (void)f;
    for (int k = 0; k < m->nr_materials; k++) out[k] = 0;
}

#include "3d/renderer.c"

static GLuint make_solid_tex(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint8_t px[16];
    for (int i = 0; i < 4; i++) { px[i*4+0]=r; px[i*4+1]=g; px[i*4+2]=b; px[i*4+3]=a; }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

static void make_quad(struct mesh *m, float x0, float x1, float y0, float y1, float z,
                      uint32_t flags, bool is_transparent) {
    memset(m, 0, sizeof(*m));
    m->flags = flags;
    m->is_transparent = is_transparent;
    m->vertex_alpha_opaque = true;
    m->nr_vertices = 6;
    m->aabb[0][0] = x0; m->aabb[0][1] = y0; m->aabb[0][2] = z - 0.01f;
    m->aabb[1][0] = x1; m->aabb[1][1] = y1; m->aabb[1][2] = z + 0.01f;

    float verts[6][8] = {
        { x0, y0, z, 0, 0, 1, 0, 0 },
        { x1, y0, z, 0, 0, 1, 1, 0 },
        { x1, y1, z, 0, 0, 1, 1, 1 },
        { x0, y0, z, 0, 0, 1, 0, 0 },
        { x1, y1, z, 0, 0, 1, 1, 1 },
        { x0, y1, z, 0, 0, 1, 0, 1 },
    };
    glGenVertexArrays(1, &m->vao);
    glBindVertexArray(m->vao);
    glGenBuffers(1, &m->attr_buffer);
    glBindBuffer(GL_ARRAY_BUFFER, m->attr_buffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(VATTR_POS);
    glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)0);
    glEnableVertexAttribArray(VATTR_NORMAL);
    glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)(3 * sizeof(float)));
    glEnableVertexAttribArray(VATTR_UV);
    glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void *)(6 * sizeof(float)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void init_scene(struct RE_plugin *plugin, struct sact_sprite *sp) {
    memset(plugin, 0, sizeof(*plugin));
    memset(sp, 0, sizeof(*sp));
    plugin->version = RE_SEAL_PLUGIN;
    plugin->draw_options[RE_DRAW_OPTION_LIGHTING] = 0; // nolighting for deterministic color math
    plugin->camera.pos[2] = 10.0f;
    glm_perspective(glm_rad(60.0f), 1.0f, 0.5f, 100.0f, plugin->proj_transform);
    plugin->renderer = RE_renderer_new(RE_SEAL_PLUGIN);
    RE_renderer_set_viewport_size(plugin->renderer, 64, 64);
    gfx_init_texture_rgba(&sp->texture, 64, 64, (SDL_Color){ 0, 0, 0, 255 });
    sp->plugin = &plugin->plugin;
    plugin->plugin.update = RE_render;
}

static void init_inst(struct RE_instance *inst, struct RE_plugin *plugin, enum RE_instance_type type) {
    memset(inst, 0, sizeof(*inst));
    inst->plugin = plugin;
    inst->type = type;
    inst->draw = true;
    inst->alpha = 1.0f;
    glm_vec3_one(inst->scale);
    glm_vec3_one(inst->diffuse);
    inst->local_transform_needs_update = true;
}

static void assert_depth_mask_restored(void) {
    GLboolean dm = GL_FALSE;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &dm);
    assert(dm == GL_TRUE);
}

int main(void) {
    gfx_init();

    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_scene(&plugin, &sp);

    // 1. Evenicle 1 Fog Labyrinth (d_bbg_eden02 + hitotsurei02) scenario:
    // Stage instance has AABB centered at z=-3 (farther from cam at z=10), so sort_instances
    // draws stage BEFORE ghost in DRAW_TRANSPARENT, EVEN THOUGH the stage's fog plane is at z=+4
    // (in front of ghost at z=0). Neither mesh has MESH_NO_ZWRITE set (0/254 .opr files in
    // Evenicle 1 set ZWrite=false).
    GLuint fog_tex   = make_solid_tex(100, 100, 100, 128); // ~50% grey fog
    GLuint ghost_tex = make_solid_tex(240,  40, 220, 200); // semi-transparent magenta ghost
    struct material fog_mat = {
        .nr_color_maps = 1, .color_maps = &fog_tex, .is_transparent = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct material ghost_mat = {
        .nr_color_maps = 1, .color_maps = &ghost_tex, .is_transparent = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh fog_mesh, ghost_mesh;
    make_quad(&fog_mesh,   -8, 8, -8, 8, 4.0f, MESH_NOLIGHTING | MESH_ALPHA, true);
    make_quad(&ghost_mesh, -2, 2, -2, 2, 0.0f, MESH_NOLIGHTING | MESH_ALPHA, true);
    struct model stage_mod = {
        .nr_meshes = 1, .meshes = &fog_mesh, .nr_materials = 1, .materials = &fog_mat,
        .has_transparent_mesh = true,
        .aabb = { { -10, -10, -10 }, { 10, 10, 4 } }, // center z = -3.0 (farther than ghost z = 0!)
    };
    struct model ghost_mod = {
        .nr_meshes = 1, .meshes = &ghost_mesh, .nr_materials = 1, .materials = &ghost_mat,
        .has_transparent_mesh = true,
        .aabb = { { -2, -2, -0.1f }, { 2, 2, 0.1f } }, // center z = 0.0
    };

    struct RE_instance stage_inst, ghost_inst;
    init_inst(&stage_inst, &plugin, RE_ITYPE_STATIC); stage_inst.model = &stage_mod;
    init_inst(&ghost_inst, &plugin, RE_ITYPE_STATIC); ghost_inst.model = &ghost_mod;
    struct RE_instance *list1[2] = { &stage_inst, &ghost_inst };
    plugin.instances = list1;
    plugin.nr_instances = 2;

    RE_render(&sp);
    assert_depth_mask_restored();
    uint8_t *px = gfx_get_pixels(&sp.texture);
    uint8_t *ctr = px + (32 * 64 + 32) * 4;
    // Before fix: fog wrote z=4.0 to depth buffer -> ghost at z=0.0 was 100% depth-occluded ->
    // ctr was grey ~(50, 50, 50). With fix: ghost blends over fog -> strong magenta (R, B >> G)!
    printf("SCENE1_FOG_GHOST ctr=(%u,%u,%u)\n", ctr[0], ctr[1], ctr[2]);
    assert(ctr[0] > 140 && ctr[2] > 130 && (int)ctr[0] - (int)ctr[1] > 80);
    free(px);
    puts("PASS_TRANSPARENT_MODEL_NO_ZWRITE");

    // 2. Transparent billboard drawn BEFORE a transparent mesh behind it must NOT occlude it!
    GLuint bb_tex = make_solid_tex(0, 0, 0, 0); // fully transparent billboard quad at z=+4
    struct billboard_texture bt = { .texture = bb_tex, .has_alpha = true };
    struct billboard_texture *bt_frames[1] = { &bt };
    struct motion bb_mot = { .current_frame = 0.0f };
    struct RE_instance bb_inst;
    init_inst(&bb_inst, &plugin, RE_ITYPE_BILLBOARD);
    bb_inst.motion = &bb_mot;
    bb_inst.billboard_frames = bt_frames;
    bb_inst.nr_billboard_frames = 1;
    // Put billboard origin at z=-2 (so sort_instances draws it before ghost at z=0) while its
    // quad vertices protrude to z=+6 (world z=+4, in front of ghost at z=0)!
    bb_inst.pos[2] = -2.0f;
    glm_vec3_copy((vec3){ -5,  5, 6 }, bb_inst.vertex_pos[0]);
    glm_vec3_copy((vec3){ -5, -5, 6 }, bb_inst.vertex_pos[1]);
    glm_vec3_copy((vec3){  5,  5, 6 }, bb_inst.vertex_pos[2]);
    glm_vec3_copy((vec3){  5, -5, 6 }, bb_inst.vertex_pos[3]);

    struct RE_instance *list2[2] = { &bb_inst, &ghost_inst };
    plugin.instances = list2;
    plugin.nr_instances = 2;

    RE_render(&sp);
    assert_depth_mask_restored();
    px = gfx_get_pixels(&sp.texture);
    ctr = px + (32 * 64 + 32) * 4;
    // Before fix: render_billboard wrote depth even for alpha=0 quad -> ghost was 100% occluded!
    printf("SCENE2_BILLBOARD_GHOST ctr=(%u,%u,%u)\n", ctr[0], ctr[1], ctr[2]);
    assert(ctr[0] > 140 && ctr[2] > 130 && (int)ctr[0] - (int)ctr[1] > 80);
    free(px);
    puts("PASS_TRANSPARENT_BILLBOARD_NO_ZWRITE");

    // 3. Opaque mesh in DRAW_OPAQUE MUST still write depth and occlude transparent mesh behind it!
    GLuint green_tex = make_solid_tex(20, 200, 40, 255);
    struct material opaque_mat = {
        .nr_color_maps = 1, .color_maps = &green_tex, .color_maps_opaque = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh wall_mesh;
    make_quad(&wall_mesh, -4, 4, -4, 4, 4.0f, MESH_NOLIGHTING, false);
    struct model wall_mod = {
        .nr_meshes = 1, .meshes = &wall_mesh, .nr_materials = 1, .materials = &opaque_mat,
        .aabb = { { -4, -4, 3.9f }, { 4, 4, 4.1f } },
    };
    struct RE_instance wall_inst;
    init_inst(&wall_inst, &plugin, RE_ITYPE_STATIC); wall_inst.model = &wall_mod;

    struct RE_instance *list3[2] = { &wall_inst, &ghost_inst };
    plugin.instances = list3;
    plugin.nr_instances = 2;

    RE_render(&sp);
    assert_depth_mask_restored();
    px = gfx_get_pixels(&sp.texture);
    ctr = px + (32 * 64 + 32) * 4;
    // Opaque green wall at z=4 MUST occlude magenta ghost at z=0!
    printf("SCENE3_OPAQUE_WALL_OCCLUDES ctr=(%u,%u,%u)\n", ctr[0], ctr[1], ctr[2]);
    assert(ctr[1] > 180 && ctr[0] < 40 && ctr[2] < 60);
    free(px);

    // 4. Explicit MESH_NO_ZWRITE on an opaque front mesh still suppresses depth writes in DRAW_OPAQUE!
    wall_mesh.flags |= MESH_NO_ZWRITE;
    RE_render(&sp);
    assert_depth_mask_restored();
    px = gfx_get_pixels(&sp.texture);
    ctr = px + (32 * 64 + 32) * 4;
    // With MESH_NO_ZWRITE on the green wall, the magenta ghost behind it now passes depth test & blends over it!
    printf("SCENE4_OPAQUE_NO_ZWRITE ctr=(%u,%u,%u)\n", ctr[0], ctr[1], ctr[2]);
    assert(ctr[0] > 140 && ctr[2] > 130);
    free(px);
    puts("PASS_OPAQUE_DEPTH_WRITE_PRESERVED");

    glDeleteVertexArrays(1, &fog_mesh.vao);   glDeleteBuffers(1, &fog_mesh.attr_buffer);
    glDeleteVertexArrays(1, &ghost_mesh.vao); glDeleteBuffers(1, &ghost_mesh.attr_buffer);
    glDeleteVertexArrays(1, &wall_mesh.vao);  glDeleteBuffers(1, &wall_mesh.attr_buffer);
    glDeleteTextures(1, &fog_tex);
    glDeleteTextures(1, &ghost_tex);
    glDeleteTextures(1, &bb_tex);
    glDeleteTextures(1, &green_tex);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    SDL_GL_DeleteContext(g_ctx);
    SDL_DestroyWindow(g_win);
    SDL_Quit();
    puts("PASS_ALL_TRANSPARENCY_GLES3");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            src = tdir / "ev1_transp_gles3.c"
            exe = tdir / "ev1_transp_gles3"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O1", "-g",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                f"-I{sdl2_inc}", f"-I{cglm_inc}", f"-I{gles_inc}",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{ROOT / 'src/3d'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                str(src),
                *[str(p) for p in LIBSYS4_CORE],
                str(ROOT / "subprojects/libsys4/src/file.c"),
                "-Wl,--gc-sections",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lm",
                "-o", str(exe),
            ]
            c_res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(c_res.returncode, 0, f"GLES3 harness compile failed:\n{c_res.stderr}")
            r_res = _run_offscreen_gl(exe, ROOT)
            if r_res.returncode != 0:
                self.fail(f"GLES3 harness failed ({r_res.returncode}):\nSTDOUT:\n{r_res.stdout}\nSTDERR:\n{r_res.stderr}")
            for marker in (
                "PASS_TRANSPARENT_MODEL_NO_ZWRITE",
                "PASS_TRANSPARENT_BILLBOARD_NO_ZWRITE",
                "PASS_OPAQUE_DEPTH_WRITE_PRESERVED",
                "PASS_ALL_TRANSPARENCY_GLES3",
            ):
                self.assertIn(marker, r_res.stdout)


if __name__ == "__main__":
    unittest.main()
