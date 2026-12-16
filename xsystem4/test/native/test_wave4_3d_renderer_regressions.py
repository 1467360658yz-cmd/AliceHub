#!/usr/bin/env python3
"""Wave 4B regression tests for 3D ReignEngine shader & renderer optimizations.

Verifies:
1. Real Mesa GLES 3.0 AND Desktop OpenGL 3.3 Core / GL 1.40 compilation and
   linking of reign.v.glsl + reign.f.glsl across ALL 3 engine versions
   (REIGN, TAPIR, SEAL) and BOTH shader variants (standard discard AND
   #define NO_DISCARD 1) with ZERO compile/link errors or warnings, plus
   distinct binary shader cache keys for both variants.
2. Real Mesa GLES 3.0 rendering correctness & pixel equivalence for:
   - Opaque NO_DISCARD routing vs cutout DISCARD routing (ALPHA_TEST,
     ALPHA_MAP_TEST, ALPHA_BLEND, ALPHA_MAP_BLEND, vertex alpha, blend_tex).
   - Early-out alpha discard & shadow-bounds early-out (including preserving
     shadows when raw shadow_coords.z > 1.0 for elevated casters above a floor).
   - SealEngine precomputed frame-constant tonemap_inv_white numerical
     equivalence (including degenerate f==0 / white==0 cases) and dirty-only
     upload tracking across frames & GL context reset.
   - Per-program uniform location isolation (never cross-used across variants),
     GL state cache deduplication across consecutive meshes, bone texture
     upload invalidation, pass-boundary cache reset after external 2D mutations,
     and exact 2D/Parts GL state restoration after RE_render().
3. model.c opaque color-map / animated-frame / blend-texture / vertex-alpha
   detection and model_reset_gl() invariance (under ASan + UBSan).
4. Static shader #ifndef NO_DISCARD guard audit and -Wall -Wextra compilation
   of src/3d/{renderer.c,model.c,reign.c} for both GLES3 and Desktop GL.
"""

import os
from pathlib import Path
import shutil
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


def _find_desktop_gl_env():
    sdl2_inc = os.environ.get("SDL2_INCLUDE", "/usr/include/SDL2")
    if not (Path(sdl2_inc) / "SDL.h").exists():
        return None
    if not Path("/usr/include/GL/glcorearb.h").exists():
        return None
    return sdl2_inc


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


class Wave43DRendererRegressionTests(unittest.TestCase):
    def test_shader_no_discard_guards_and_syntax_compile(self):
        """Every discard; in reign.f.glsl must be inside #ifndef NO_DISCARD,
        and 3d C sources must compile cleanly with -Wall -Wextra for GLES & GL."""
        f_src = (ROOT / "shaders/reign.f.glsl").read_text(encoding="utf-8")
        # Track preprocessor #if / #ifndef NO_DISCARD / #else / #endif nesting.
        stack: list[str] = []
        discard_count = 0
        for lineno, raw in enumerate(f_src.splitlines(), 1):
            line = raw.strip()
            if line.startswith("#"):
                if line.startswith("#ifndef NO_DISCARD"):
                    stack.append("ifndef_no_discard")
                elif line.startswith("#if"):
                    stack.append("other")
                elif line.startswith("#else"):
                    if stack and stack[-1] == "ifndef_no_discard":
                        stack[-1] = "else_no_discard"
                elif line.startswith("#endif"):
                    if stack:
                        stack.pop()
                continue
            if "discard" in line and not line.startswith("//"):
                discard_count += 1
                self.assertIn(
                    "ifndef_no_discard",
                    stack,
                    f"reign.f.glsl:{lineno} has unguarded discard outside #ifndef NO_DISCARD: {line}",
                )
        self.assertEqual(discard_count, 2, "Expected exactly 2 guarded discard statements in reign.f.glsl")

        # Verify early-out ordering: alpha discard happens BEFORE lighting/shadow/tonemap.
        pos_alpha_test = f_src.index("alpha_mode == ALPHA_TEST")
        pos_alpha_map_test = f_src.index("alpha_mode == ALPHA_MAP_TEST")
        pos_normal_map = f_src.index("texture(normal_texture, tex_coord)")
        pos_compute_diffuse = f_src.index("compute_diffuse(norm)")
        pos_shadow_loop = f_src.index("for (int x = -1; x <= 1; ++x)")
        self.assertLess(pos_alpha_map_test, pos_normal_map)
        self.assertLess(pos_alpha_test, pos_normal_map)
        self.assertLess(pos_alpha_test, pos_compute_diffuse)
        self.assertLess(pos_alpha_test, pos_shadow_loop)

        # Verify shadow bounds early-out checks xy in [0,1] and z > 0.0 (never clipping raw z > 1.0).
        self.assertIn("shadow_coords.z > 0.0", f_src)
        self.assertIn("shadow_coords.x >= 0.0 && shadow_coords.x <= 1.0", f_src)
        self.assertIn("shadow_coords.y >= 0.0 && shadow_coords.y <= 1.0", f_src)
        self.assertIn("uniform float tonemap_inv_white;", f_src)

        # Verify -Wall -Wextra clean compilation for both GLES3 and Desktop GL.
        for mode_flags in (["-DUSE_GLES"], []):
            for rel in ("src/3d/renderer.c", "src/3d/model.c", "src/3d/reign.c"):
                cmd = [
                    CC,
                    "-std=gnu11",
                    "-fsyntax-only",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-Wno-unused-parameter",
                    "-Wno-sign-compare",
                    "-D_DEFAULT_SOURCE",
                    *mode_flags,
                    f"-I{ROOT / 'include'}",
                    f"-I{ROOT / 'src'}",
                    f"-I{ROOT / 'src/3d'}",
                    f"-I{ROOT / 'subprojects/libsys4/include'}",
                    *_pkg_cflags("sdl2", "cglm"),
                    str(ROOT / rel),
                ]
                res = subprocess.run(cmd, capture_output=True, text=True)
                self.assertEqual(
                    res.returncode,
                    0,
                    f"Syntax check failed for {rel} ({mode_flags}):\n{res.stderr}",
                )

    def test_desktop_gl33_and_gl140_shader_compile_and_link_all_variants(self):
        """Compile & link reign.v.glsl + reign.f.glsl (standard AND NO_DISCARD)
        under real Mesa Desktop OpenGL 3.3 Core AND GLSL 140 for all 3 engines
        with ZERO errors or warnings."""
        sdl2_inc = _find_desktop_gl_env()
        if not sdl2_inc:
            self.skipTest("SDL2 or GLEW headers unavailable for Desktop GL test")

        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#define GL_GLEXT_PROTOTYPES 0
#include <GL/glcorearb.h>

static PFNGLGETSTRINGPROC p_glGetString;
static PFNGLGETERRORPROC p_glGetError;
static PFNGLCREATESHADERPROC p_glCreateShader;
static PFNGLSHADERSOURCEPROC p_glShaderSource;
static PFNGLCOMPILESHADERPROC p_glCompileShader;
static PFNGLGETSHADERIVPROC p_glGetShaderiv;
static PFNGLGETSHADERINFOLOGPROC p_glGetShaderInfoLog;
static PFNGLDELETESHADERPROC p_glDeleteShader;
static PFNGLCREATEPROGRAMPROC p_glCreateProgram;
static PFNGLATTACHSHADERPROC p_glAttachShader;
static PFNGLDETACHSHADERPROC p_glDetachShader;
static PFNGLLINKPROGRAMPROC p_glLinkProgram;
static PFNGLGETPROGRAMIVPROC p_glGetProgramiv;
static PFNGLGETPROGRAMINFOLOGPROC p_glGetProgramInfoLog;
static PFNGLDELETEPROGRAMPROC p_glDeleteProgram;
static PFNGLGETUNIFORMLOCATIONPROC p_glGetUniformLocation;

#define LOAD_GL(name) do { \
    void *sym = SDL_GL_GetProcAddress(#name); \
    assert(sym != NULL); \
    memcpy(&p_##name, &sym, sizeof(sym)); \
} while (0)

static void load_gl_funcs(void) {
    LOAD_GL(glGetString);
    LOAD_GL(glGetError);
    LOAD_GL(glCreateShader);
    LOAD_GL(glShaderSource);
    LOAD_GL(glCompileShader);
    LOAD_GL(glGetShaderiv);
    LOAD_GL(glGetShaderInfoLog);
    LOAD_GL(glDeleteShader);
    LOAD_GL(glCreateProgram);
    LOAD_GL(glAttachShader);
    LOAD_GL(glDetachShader);
    LOAD_GL(glLinkProgram);
    LOAD_GL(glGetProgramiv);
    LOAD_GL(glGetProgramInfoLog);
    LOAD_GL(glDeleteProgram);
    LOAD_GL(glGetUniformLocation);
}

static char *read_entire_file(const char *path) {
    FILE *f = fopen(path, "rb");
    assert(f != NULL);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    assert(sz > 0);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)sz + 1);
    assert(buf != NULL);
    assert(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    buf[sz] = '\0';
    fclose(f);
    return buf;
}

static GLuint compile_stage(GLenum type, const char *preamble, const char *defines, const char *body, const char *label) {
    const GLchar *parts[3] = { preamble, defines, body };
    GLuint sh = p_glCreateShader(type);
    assert(sh != 0);
    p_glShaderSource(sh, 3, parts, NULL);
    p_glCompileShader(sh);
    GLint ok = GL_FALSE;
    p_glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    GLint log_len = 0;
    p_glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &log_len);
    char log[4096] = { 0 };
    if (log_len > 1) {
        p_glGetShaderInfoLog(sh, (GLsizei)(sizeof(log) - 1), NULL, log);
    }
    if (!ok || (log_len > 1 && log[0] != '\0')) {
        fprintf(stderr, "Shader %s compile ok=%d log='%s'\n", label, ok, log);
        assert(ok == GL_TRUE);
        assert(log[0] == '\0');
    }
    return sh;
}

static void check_variant(const char *preamble, const char *vs_body, const char *fs_body,
                          int engine, bool no_discard, const char *tag) {
    char vs_def[256];
    char fs_def[320];
    snprintf(vs_def, sizeof(vs_def),
             "#define REIGN_ENGINE 0\n"
             "#define TAPIR_ENGINE 1\n"
             "#define SEAL_ENGINE 2\n"
             "#define ENGINE %d\n", engine);
    snprintf(fs_def, sizeof(fs_def), "%s%s", vs_def, no_discard ? "#define NO_DISCARD 1\n" : "");

    char label[128];
    snprintf(label, sizeof(label), "%s engine=%d no_discard=%d", tag, engine, no_discard ? 1 : 0);

    GLuint vs = compile_stage(GL_VERTEX_SHADER, preamble, vs_def, vs_body, label);
    GLuint fs = compile_stage(GL_FRAGMENT_SHADER, preamble, fs_def, fs_body, label);
    GLuint prog = p_glCreateProgram();
    p_glAttachShader(prog, vs);
    p_glAttachShader(prog, fs);
    p_glLinkProgram(prog);
    p_glDetachShader(prog, vs);
    p_glDetachShader(prog, fs);
    p_glDeleteShader(vs);
    p_glDeleteShader(fs);

    GLint ok = GL_FALSE;
    p_glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    GLint log_len = 0;
    p_glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &log_len);
    char log[4096] = { 0 };
    if (log_len > 1) {
        p_glGetProgramInfoLog(prog, (GLsizei)(sizeof(log) - 1), NULL, log);
    }
    if (!ok || (log_len > 1 && log[0] != '\0')) {
        fprintf(stderr, "Program %s link ok=%d log='%s'\n", label, ok, log);
        assert(ok == GL_TRUE);
        assert(log[0] == '\0');
    }

    // Verify expected active uniforms exist for each engine.
    assert(p_glGetUniformLocation(prog, "tex") >= 0);
    assert(p_glGetUniformLocation(prog, "alpha_mode") >= 0);
    if (engine == 2) {
        assert(p_glGetUniformLocation(prog, "tonemap_param") >= 0);
        assert(p_glGetUniformLocation(prog, "tonemap_param2") >= 0);
        assert(p_glGetUniformLocation(prog, "tonemap_inv_white") >= 0);
    }
    p_glDeleteProgram(prog);
    assert(p_glGetError() == GL_NO_ERROR);
}

int main(int argc, char **argv) {
    assert(argc == 3);
    char *vs_body = read_entire_file(argv[1]);
    char *fs_body = read_entire_file(argv[2]);

    assert(SDL_Init(SDL_INIT_VIDEO) == 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_Window *win = SDL_CreateWindow("gl33-shader-test", 0, 0, 32, 32, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    assert(win != NULL);
    SDL_GLContext ctx = SDL_GL_CreateContext(win);
    assert(ctx != NULL);
    load_gl_funcs();
    while (p_glGetError() != GL_NO_ERROR) {}

    printf("GL_VERSION=%s\n", (const char *)p_glGetString(GL_VERSION));
    const char *preambles[2] = { "#version 330 core\n", "#version 140\n" };
    const char *tags[2] = { "GLSL330", "GLSL140" };
    int count = 0;
    for (int p = 0; p < 2; p++) {
        for (int eng = 0; eng <= 2; eng++) {
            for (int nd = 0; nd <= 1; nd++) {
                check_variant(preambles[p], vs_body, fs_body, eng, nd != 0, tags[p]);
                count++;
            }
        }
    }
    printf("PASS_DESKTOP_GL_SHADERS count=%d\n", count);

    SDL_GL_DeleteContext(ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    free(vs_body);
    free(fs_body);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            src = tdir / "gl33_test.c"
            exe = tdir / "gl33_test"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O1", "-Wall", "-Wextra",
                f"-I{sdl2_inc}",
                str(src),
                "-l:libSDL2-2.0.so.0", "-lm",
                "-o", str(exe),
            ]
            c_res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(c_res.returncode, 0, f"Desktop GL compile failed:\n{c_res.stderr}")
            r_res = _run_offscreen_gl(
                exe,
                tdir,
                [str(ROOT / "shaders/reign.v.glsl"), str(ROOT / "shaders/reign.f.glsl")],
            )
            if r_res.returncode != 0:
                self.fail(f"Desktop GL test failed:\nSTDOUT:\n{r_res.stdout}\nSTDERR:\n{r_res.stderr}")
            self.assertIn("PASS_DESKTOP_GL_SHADERS count=12", r_res.stdout)

    def test_gles3_shader_variants_rendering_state_cache_shadow_and_tonemap(self):
        """End-to-end real Mesa GLES 3.0 verification of:
        - All 6 GLES3 shader variants (3 engines x discard/NO_DISCARD) with 0 warnings
        - Distinct binary shader cache keys for discard vs NO_DISCARD
        - NO_DISCARD vs DISCARD routing & pixel equivalence (opaque, cutout, alpha map,
          vertex alpha, blend texture, transparent, billboard)
        - Shadow-bounds early-out (inside, elevated caster raw z > 1, outside XY, z <= 0)
        - SealEngine tonemap_inv_white pixel equivalence & dirty-only upload across frames
        - Per-program uniform isolation, GL state cache deduplication, bone-upload invalidation,
          pass-boundary reset after external 2D corruption, 2D GL state preservation, and context reset.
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
#include "system4/cg.h"
#include "system4/hashtable.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/shader_cache.h"
#include "3d_internal.h"
#include "reign.h"
#include "sact.h"
#include "xsystem4.h"

struct config config = {
    .view_width = 64,
    .view_height = 64,
    .game_name = "wave4b-gles3-test",
};

void sys_error(const char *fmt, ...) { (void)fmt; abort(); }
void sys_warning(const char *fmt, ...) { (void)fmt; }
void sys_message(const char *fmt, ...) { (void)fmt; }
void *_xmalloc(size_t n, const char *f) { (void)f; void *p = malloc(n ? n : 1); assert(p); return p; }
void *_xcalloc(size_t n, size_t z, const char *f) { (void)f; void *p = calloc(n ? n : 1, z ? z : 1); assert(p); return p; }
void *_xrealloc(void *old, size_t n, const char *f) { (void)f; void *p = realloc(old, n ? n : 1); assert(p); return p; }
char *_xstrdup(const char *s, const char *f) { (void)f; char *p = strdup(s); assert(p); return p; }
char *sjis2utf(const char *s, size_t len) { (void)len; return strdup(s ? s : ""); }
char *sjis_filename2utf(const char *s, size_t len) { (void)len; return strdup(s ? s : ""); }
char *gamedir_path(const char *path) { return strdup(path ? path : ""); }
void handle_events(void) {}
void modifier_on_frame(void) {}
void gfx_font_init(void) {}
void gfx_font_fini(void) {}
void gfx_draw_init(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct cg *asset_cg_load(int no) { (void)no; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
int vm_time(void) { return 0; }
bool scene_is_dirty = false;
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { return sp ? &sp->texture : NULL; }

// Minimal 3D companion stubs required by renderer.c
void RE_instance_update_local_transform(struct RE_instance *inst) {
    glm_translate_make(inst->local_transform, inst->pos);
    glm_scale(inst->local_transform, inst->scale);
    glm_mat4_pick3(inst->local_transform, inst->normal_transform);
    inst->local_transform_needs_update = false;
}
bool RE_instance_is_mesh_hidden(const struct RE_instance *inst, int idx) { (void)inst; (void)idx; return false; }
void RE_instance_sync_bones(struct RE_instance *inst) { inst->bones_dirty = false; inst->bone_texture_dirty = true; }
static int g_bone_upload_calls = 0;
void RE_instance_upload_bones(struct RE_instance *inst) {
    if (!inst || !inst->model || !inst->bone_transforms || inst->model->nr_bones <= 0)
        return;
    if (!inst->bone_texture_dirty)
        return;
    g_bone_upload_calls++;
    // Mimic real reign.c: mutates GL_ACTIVE_TEXTURE to GL_TEXTURE0 and binds 0 on unit 0!
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, inst->bone_transforms_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, inst->model->nr_bones * 3, 1, GL_RGBA, GL_FLOAT, inst->bone_transforms);
    glBindTexture(GL_TEXTURE_2D, 0);
    inst->bone_texture_dirty = false;
}
void mpr_evaluate_object(const struct mpr *mpr, float frame, struct RE_instance *inst, struct mpr_modulation *out) {
    (void)mpr; (void)frame;
    out->alpha = inst->alpha;
    glm_vec3_copy((float *)inst->ambient, out->ambient);
    glm_vec3_copy((float *)inst->diffuse, out->diffuse);
}
void mpr_build_mat_tex_index(const struct model *model, const struct RE_instance *inst, const struct mpr *mpr, float frame, int *out) {
    (void)mpr; (void)frame;
    for (int i = 0; i < model->nr_materials; i++) out[i] = inst->texture_animation_index;
}
void mpr_evaluate_mesh(const struct mpr_track_set *mt, float frame, const struct mpr_modulation *obj_mod, struct mpr_modulation *out) {
    (void)mt; (void)frame;
    *out = *obj_mod;
}
void particle_billboard_camera_init(struct RE_camera *c, struct particle_billboard_camera *o) { (void)c; memset(o, 0, sizeof(*o)); }
void particle_object_calc_local_transform_cached(struct RE_instance *i, struct particle_object *p, struct particle_instance *pi, float f, const struct particle_billboard_camera *c, mat4 d) {
    (void)i; (void)p; (void)pi; (void)f; (void)c; glm_mat4_identity(d);
}
void particle_object_calc_local_transform(struct RE_instance *i, struct particle_object *p, struct particle_instance *pi, float f, mat4 d) {
    (void)i; (void)p; (void)pi; (void)f; glm_mat4_identity(d);
}
float pae_object_calc_alpha(struct pae_object *po, struct particle_instance *pi, float frame) { (void)po; (void)pi; (void)frame; return 1.0f; }
bool s3de_particle_alpha(struct s3de_object_state *s, struct s3de_particle *p, float f, float *o) { (void)s; (void)p; (void)f; *o = 1.0f; return false; }
bool s3de_billboard_world_transform(struct RE_instance *i, struct s3de_object *o, struct s3de_object_state *s, struct s3de_particle *p, float f, mat3 r, mat4 out) {
    (void)i; (void)o; (void)s; (void)p; (void)f; (void)r; glm_mat4_identity(out); return false;
}
bool s3de_mesh_world_transform(struct RE_instance *i, struct s3de_object *o, struct s3de_object_state *s, struct s3de_particle *p, float f, mat3 r, vec3 c, mat4 out) {
    (void)i; (void)o; (void)s; (void)p; (void)f; (void)r; (void)c; glm_mat4_identity(out); return false;
}
void gfx_copy_stretch_blend_amap_alpha(struct texture *dst, int dx, int dy, int dw, int dh, struct texture *src, int sx, int sy, int sw, int sh, int a) {
    (void)dst; (void)dx; (void)dy; (void)dw; (void)dh; (void)src; (void)sx; (void)sy; (void)sw; (void)sh; (void)a;
}
bool RE_build_model(struct RE_plugin *plugin, int elapsed_ms) { (void)plugin; (void)elapsed_ms; return true; }

// GL call instrumentation via --wrap
static int g_use_program_nonzero = 0;
static int g_vao_bind_nonzero = 0;
static int g_tex_bind_nonzero = 0;
static int g_blend_func_sep_calls = 0;
static int g_depth_mask_calls = 0;
static int g_uniform1f_calls = 0;
static int g_uniform4fv_calls = 0;
static GLuint g_last_draw_program = 0;
static GLboolean g_last_draw_blend = GL_FALSE;
static GLuint g_draw_programs[64];
static GLboolean g_draw_blends[64];
static int g_draw_count = 0;
static int g_tonemap_inv_white_uploads = 0;
static GLint g_watched_inv_white_locs[2] = { -1, -1 };
static GLuint g_cur_program = 0;

void __real_glUseProgram(GLuint p);
void __wrap_glUseProgram(GLuint p) {
    g_cur_program = p;
    if (p != 0) g_use_program_nonzero++;
    __real_glUseProgram(p);
}
void __real_glBindVertexArray(GLuint a);
void __wrap_glBindVertexArray(GLuint a) {
    if (a != 0) g_vao_bind_nonzero++;
    __real_glBindVertexArray(a);
}
void __real_glBindTexture(GLenum t, GLuint id);
void __wrap_glBindTexture(GLenum t, GLuint id) {
    if (t == GL_TEXTURE_2D && id != 0) g_tex_bind_nonzero++;
    __real_glBindTexture(t, id);
}
void __real_glBlendFuncSeparate(GLenum sr, GLenum dr, GLenum sa, GLenum da);
void __wrap_glBlendFuncSeparate(GLenum sr, GLenum dr, GLenum sa, GLenum da) {
    g_blend_func_sep_calls++;
    __real_glBlendFuncSeparate(sr, dr, sa, da);
}
void __real_glDepthMask(GLboolean flag);
void __wrap_glDepthMask(GLboolean flag) {
    g_depth_mask_calls++;
    __real_glDepthMask(flag);
}
void __real_glUniform1f(GLint loc, GLfloat v);
void __wrap_glUniform1f(GLint loc, GLfloat v) {
    g_uniform1f_calls++;
    if (loc >= 0 && (loc == g_watched_inv_white_locs[0] || loc == g_watched_inv_white_locs[1]))
        g_tonemap_inv_white_uploads++;
    __real_glUniform1f(loc, v);
}
void __real_glUniform4fv(GLint loc, GLsizei c, const GLfloat *v);
void __wrap_glUniform4fv(GLint loc, GLsizei c, const GLfloat *v) {
    g_uniform4fv_calls++;
    __real_glUniform4fv(loc, c, v);
}
void __real_glDrawArrays(GLenum m, GLint f, GLsizei c);
void __wrap_glDrawArrays(GLenum m, GLint f, GLsizei c) {
    g_last_draw_program = g_cur_program;
    g_last_draw_blend = glIsEnabled(GL_BLEND);
    if (g_draw_count < 64) {
        g_draw_programs[g_draw_count] = g_cur_program;
        g_draw_blends[g_draw_count] = g_last_draw_blend;
    }
    g_draw_count++;
    __real_glDrawArrays(m, f, c);
}

#include "3d/renderer.c"

static void reset_counters(void) {
    g_use_program_nonzero = 0;
    g_vao_bind_nonzero = 0;
    g_tex_bind_nonzero = 0;
    g_blend_func_sep_calls = 0;
    g_depth_mask_calls = 0;
    g_uniform1f_calls = 0;
    g_uniform4fv_calls = 0;
    g_draw_count = 0;
    g_tonemap_inv_white_uploads = 0;
    g_bone_upload_calls = 0;
}

static GLuint make_solid_tex(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    uint8_t px[4] = { r, g, b, a };
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

static GLuint make_split_alpha_tex(uint8_t r, uint8_t g, uint8_t b, uint8_t a_left, uint8_t a_right) {
    // 2x1 texture: left texel alpha=a_left, right texel alpha=a_right
    uint8_t px[8] = { r, g, b, a_left, r, g, b, a_right };
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

static void make_xy_quad(struct mesh *m, float x0, float x1, float y0, float y1, float z,
                         uint32_t flags, bool is_transparent, bool has_vtx_color, float vtx_alpha,
                         bool has_bones) {
    memset(m, 0, sizeof(*m));
    m->flags = flags;
    m->is_transparent = is_transparent;
    m->has_vertex_colors = has_vtx_color;
    m->vertex_alpha_opaque = has_vtx_color ? (vtx_alpha >= 1.0f) : true;
    m->has_bones = has_bones;
    m->material = 0;
    m->aabb[0][0] = x0; m->aabb[0][1] = y0; m->aabb[0][2] = z - 0.1f;
    m->aabb[1][0] = x1; m->aabb[1][1] = y1; m->aabb[1][2] = z + 0.1f;

    struct vtx { float pos[3]; float nrm[3]; float uv[2]; float col[4]; int bidx[4]; float bwt[4]; };
    const struct vtx verts[6] = {
        { { x0, y0, z }, { 0, 0, 1 }, { 0, 1 }, { 1, 1, 1, vtx_alpha }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x1, y0, z }, { 0, 0, 1 }, { 1, 1 }, { 1, 1, 1, vtx_alpha }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x1, y1, z }, { 0, 0, 1 }, { 1, 0 }, { 1, 1, 1, vtx_alpha }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x0, y0, z }, { 0, 0, 1 }, { 0, 1 }, { 1, 1, 1, vtx_alpha }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x1, y1, z }, { 0, 0, 1 }, { 1, 0 }, { 1, 1, 1, vtx_alpha }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x0, y1, z }, { 0, 0, 1 }, { 0, 0 }, { 1, 1, 1, vtx_alpha }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
    };
    glGenVertexArrays(1, &m->vao);
    glBindVertexArray(m->vao);
    glGenBuffers(1, &m->attr_buffer);
    glBindBuffer(GL_ARRAY_BUFFER, m->attr_buffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(VATTR_POS);
    glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, sizeof(struct vtx), (void *)offsetof(struct vtx, pos));
    glEnableVertexAttribArray(VATTR_NORMAL);
    glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, sizeof(struct vtx), (void *)offsetof(struct vtx, nrm));
    glEnableVertexAttribArray(VATTR_UV);
    glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, sizeof(struct vtx), (void *)offsetof(struct vtx, uv));
    if (has_vtx_color) {
        glEnableVertexAttribArray(VATTR_COLOR);
        glVertexAttribPointer(VATTR_COLOR, 4, GL_FLOAT, GL_FALSE, sizeof(struct vtx), (void *)offsetof(struct vtx, col));
    }
    if (has_bones) {
        glEnableVertexAttribArray(VATTR_BONE_INDEX);
        glVertexAttribIPointer(VATTR_BONE_INDEX, 4, GL_INT, sizeof(struct vtx), (void *)offsetof(struct vtx, bidx));
        glEnableVertexAttribArray(VATTR_BONE_WEIGHT);
        glVertexAttribPointer(VATTR_BONE_WEIGHT, 4, GL_FLOAT, GL_FALSE, sizeof(struct vtx), (void *)offsetof(struct vtx, bwt));
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m->nr_vertices = 6;
}

static void free_mesh_gl(struct mesh *m) {
    glDeleteVertexArrays(1, &m->vao);
    glDeleteBuffers(1, &m->attr_buffer);
}

static void init_plugin_and_sprite(struct RE_plugin *plugin, struct sact_sprite *sp,
                                   enum RE_plugin_version ver, int w, int h) {
    memset(plugin, 0, sizeof(*plugin));
    memset(sp, 0, sizeof(*sp));
    plugin->version = ver;
    plugin->renderer = RE_renderer_new(ver);
    RE_renderer_set_viewport_size(plugin->renderer, w, h);
    plugin->camera.pos[2] = 10.0f;
    glm_perspective(glm_rad(60.0f), (float)w / (float)h, 1.0f, 100.0f, plugin->proj_transform);
    plugin->draw_options[RE_DRAW_OPTION_LIGHTING] = 0;
    plugin->draw_options[RE_DRAW_OPTION_EDGE] = 0;
    sp->plugin = &plugin->plugin;
    gfx_init_texture_blank(&sp->texture, w, h);
}

static void init_inst(struct RE_instance *inst, struct RE_plugin *plugin, enum RE_instance_type type) {
    memset(inst, 0, sizeof(*inst));
    inst->plugin = plugin;
    inst->type = type;
    inst->draw = true;
    glm_vec3_one(inst->scale);
    inst->alpha = 1.0f;
    glm_vec3_one(inst->diffuse);
    glm_mat4_identity(inst->local_transform);
    glm_mat3_identity(inst->normal_transform);
    glm_aabb_invalidate(inst->anim_aabb);
    glm_aabb_invalidate(inst->bone_origin_aabb);
    glm_aabb_invalidate(inst->cull_world_aabb);
    inst->local_transform_needs_update = true;
}

static void assert_post_render_gl_state(void) {
    GLint cur_prog = -1, cur_vao = -1, active_tex = -1, bound_tex = -1, depth_func = -1, front_face = -1;
    GLboolean depth_mask = GL_FALSE;
    glGetIntegerv(GL_CURRENT_PROGRAM, &cur_prog);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &cur_vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &active_tex);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound_tex);
    glGetIntegerv(GL_DEPTH_FUNC, &depth_func);
    glGetIntegerv(GL_FRONT_FACE, &front_face);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
    assert(cur_prog == 0);
    assert(cur_vao == 0);
    assert(active_tex == GL_TEXTURE0);
    assert(bound_tex == 0);
    assert(depth_func == GL_LESS);
    assert(front_face == GL_CCW);
    assert(depth_mask == GL_TRUE);
    assert(glIsEnabled(GL_DEPTH_TEST) == GL_FALSE);
    assert(glIsEnabled(GL_CULL_FACE) == GL_FALSE);
    assert(glIsEnabled(GL_BLEND) == GL_TRUE);
    assert(glGetError() == GL_NO_ERROR);
}

static float cpu_hable(float v, float a, float b, float c, float d, float e, float f) {
    if (fabsf(f) <= 1e-6f) return v;
    float denom = v * (a * v + b) + d * f;
    if (fabsf(denom) < 1e-6f) denom = 1.0f;
    return ((v * (a * v + c * b) + d * e) / denom) - e / f;
}

static void check_all_gles3_shader_variants(void) {
    char *vs_body = gfx_read_shader_source("shaders/reign.v.glsl");
    char *fs_body = gfx_read_shader_source("shaders/reign.f.glsl");
    assert(vs_body && fs_body);
    const char *preamble = gfx_glsl_preamble();

    for (int ver = RE_REIGN_PLUGIN; ver <= RE_SEAL_PLUGIN; ver++) {
        char vs_def[256], fs_def_std[320], fs_def_nd[320];
        snprintf(vs_def, sizeof(vs_def),
                 "#define REIGN_ENGINE %d\n#define TAPIR_ENGINE %d\n#define SEAL_ENGINE %d\n#define ENGINE %d\n",
                 RE_REIGN_PLUGIN, RE_TAPIR_PLUGIN, RE_SEAL_PLUGIN, ver);
        snprintf(fs_def_std, sizeof(fs_def_std), "%s", vs_def);
        snprintf(fs_def_nd, sizeof(fs_def_nd), "%s#define NO_DISCARD 1\n", vs_def);

        // Verify distinct shader cache keys between standard and NO_DISCARD.
        const struct gfx_shader_attrib attribs[1] = { { VATTR_POS, "vertex_pos" } };
        const char *vs_p[3] = { preamble, vs_def, vs_body };
        const char *fs_std_p[3] = { preamble, fs_def_std, fs_body };
        const char *fs_nd_p[3] = { preamble, fs_def_nd, fs_body };
        char key_std[33] = { 0 }, key_nd[33] = { 0 };
        if (gfx_shader_cache_is_enabled()) {
            assert(gfx_shader_cache_compute_key(vs_p, 3, fs_std_p, 3, attribs, 1, key_std));
            assert(gfx_shader_cache_compute_key(vs_p, 3, fs_nd_p, 3, attribs, 1, key_nd));
            assert(strcmp(key_std, key_nd) != 0);
        }

        // Compile each stage directly and assert ZERO info-log warnings/errors.
        for (int nd = 0; nd < 2; nd++) {
            const char *fdef = nd ? fs_def_nd : fs_def_std;
            GLuint vs = gfx_compile_shader_source("reign.v.glsl", GL_VERTEX_SHADER, vs_def, vs_body, false);
            GLuint fs = gfx_compile_shader_source("reign.f.glsl", GL_FRAGMENT_SHADER, fdef, fs_body, false);
            GLint len = 0;
            char log[1024] = { 0 };
            glGetShaderiv(vs, GL_INFO_LOG_LENGTH, &len);
            if (len > 1) glGetShaderInfoLog(vs, sizeof(log) - 1, NULL, log);
            assert(log[0] == '\0');
            glGetShaderiv(fs, GL_INFO_LOG_LENGTH, &len);
            if (len > 1) glGetShaderInfoLog(fs, sizeof(log) - 1, NULL, log);
            assert(log[0] == '\0');

            GLuint prog = glCreateProgram();
            glAttachShader(prog, vs);
            glAttachShader(prog, fs);
            glLinkProgram(prog);
            glDetachShader(prog, vs);
            glDetachShader(prog, fs);
            glDeleteShader(vs);
            glDeleteShader(fs);
            GLint linked = GL_FALSE;
            glGetProgramiv(prog, GL_LINK_STATUS, &linked);
            assert(linked == GL_TRUE);
            glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &len);
            if (len > 1) glGetProgramInfoLog(prog, sizeof(log) - 1, NULL, log);
            assert(log[0] == '\0');
            glDeleteProgram(prog);
            assert(glGetError() == GL_NO_ERROR);
        }

        // Also test full RE_renderer_new (both variants compiled & cached separately).
        struct RE_renderer *r = RE_renderer_new((enum RE_plugin_version)ver);
        assert(r->programs[REIGN_PROG_DISCARD].program != 0);
        assert(r->programs[REIGN_PROG_NO_DISCARD].program != 0);
        assert(r->programs[REIGN_PROG_DISCARD].program != r->programs[REIGN_PROG_NO_DISCARD].program);
        assert(r->program == r->programs[REIGN_PROG_DISCARD].program);
        assert(r->programs[REIGN_PROG_DISCARD].texture >= 0);
        assert(r->programs[REIGN_PROG_NO_DISCARD].texture >= 0);
        if (ver == RE_SEAL_PLUGIN) {
            assert(r->programs[REIGN_PROG_DISCARD].tonemap_inv_white >= 0);
            assert(r->programs[REIGN_PROG_NO_DISCARD].tonemap_inv_white >= 0);
        }
        RE_renderer_free(r);
        assert(glGetError() == GL_NO_ERROR);
    }
    SDL_free(vs_body);
    SDL_free(fs_body);
    puts("PASS_GLES3_SHADER_VARIANTS");
}

static void check_no_discard_routing_and_alpha_cutout(void) {
    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_plugin_and_sprite(&plugin, &sp, RE_SEAL_PLUGIN, 64, 64);

    // 1) Pure opaque mesh (color_maps_opaque=true, no alpha_map) -> NO_DISCARD + GL_BLEND disabled!
    GLuint green_tex = make_solid_tex(20, 220, 40, 255);
    struct material mat_opaque = {
        .nr_color_maps = 1, .color_maps = &green_tex, .color_maps_opaque = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh m_opaque;
    make_xy_quad(&m_opaque, -4, 4, -4, 4, 0, MESH_NOLIGHTING | MESH_BOTH, false, false, 1.0f, false);
    struct model mod_opaque = {
        .nr_meshes = 1, .meshes = &m_opaque, .nr_materials = 1, .materials = &mat_opaque,
        .aabb = { { -4, -4, -0.1f }, { 4, 4, 0.1f } },
    };

    // 2) Cutout ALPHA_TEST mesh (left alpha=100 < 191 discarded; right alpha=255 kept) -> DISCARD!
    GLuint cutout_tex = make_split_alpha_tex(240, 30, 30, 100, 255);
    struct material mat_cutout = {
        .nr_color_maps = 1, .color_maps = &cutout_tex, .color_maps_opaque = false,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh m_cutout;
    make_xy_quad(&m_cutout, -3, 3, -3, 3, 1.0f, MESH_NOLIGHTING | MESH_BOTH, false, false, 1.0f, false);
    struct model mod_cutout = {
        .nr_meshes = 1, .meshes = &m_cutout, .nr_materials = 1, .materials = &mat_cutout,
        .aabb = { { -3, -3, 0.9f }, { 3, 3, 1.1f } },
    };

    // 3) Cutout ALPHA_MAP_TEST mesh (alpha_map left R=10 < 0.1 discarded; right R=255 kept) -> DISCARD!
    GLuint blue_tex = make_solid_tex(30, 40, 240, 255);
    GLuint amap_tex = make_split_alpha_tex(10, 0, 0, 255, 255);
    // Patch right pixel R=255 in amap_tex
    uint8_t amap_px[8] = { 10, 0, 0, 255, 255, 0, 0, 255 };
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, amap_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, amap_px);
    glBindTexture(GL_TEXTURE_2D, 0);
    struct material mat_amap = {
        .nr_color_maps = 1, .color_maps = &blue_tex, .color_maps_opaque = true,
        .alpha_map = amap_tex,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh m_amap;
    make_xy_quad(&m_amap, -2, 2, -2, 2, 2.0f, MESH_NOLIGHTING | MESH_BOTH, false, false, 1.0f, false);
    struct model mod_amap = {
        .nr_meshes = 1, .meshes = &m_amap, .nr_materials = 1, .materials = &mat_amap,
        .aabb = { { -2, -2, 1.9f }, { 2, 2, 2.1f } },
    };

    // 4) Opaque mesh with vertex alpha 0.5 < 0.75 (vertex_alpha_opaque=false) -> MUST route to DISCARD and discard!
    GLuint yellow_tex = make_solid_tex(250, 240, 10, 255);
    struct material mat_yellow = {
        .nr_color_maps = 1, .color_maps = &yellow_tex, .color_maps_opaque = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh m_valpha;
    make_xy_quad(&m_valpha, -4, 4, -4, 4, 3.0f, MESH_NOLIGHTING | MESH_BOTH, false, true, 0.5f, false);
    struct model mod_valpha = {
        .nr_meshes = 1, .meshes = &m_valpha, .nr_materials = 1, .materials = &mat_yellow,
        .aabb = { { -4, -4, 2.9f }, { 4, 4, 3.1f } },
    };

    struct RE_instance insts[4];
    init_inst(&insts[0], &plugin, RE_ITYPE_STATIC); insts[0].model = &mod_opaque;
    init_inst(&insts[1], &plugin, RE_ITYPE_STATIC); insts[1].model = &mod_cutout;
    init_inst(&insts[2], &plugin, RE_ITYPE_STATIC); insts[2].model = &mod_amap;
    init_inst(&insts[3], &plugin, RE_ITYPE_STATIC); insts[3].model = &mod_valpha;
    struct RE_instance *ptrs[4] = { &insts[0], &insts[1], &insts[2], &insts[3] };
    plugin.instances = ptrs;
    plugin.nr_instances = 4;

    GLuint prog_disc = plugin.renderer->programs[REIGN_PROG_DISCARD].program;
    GLuint prog_nodisc = plugin.renderer->programs[REIGN_PROG_NO_DISCARD].program;

    reset_counters();
    RE_render(&sp);
    assert_post_render_gl_state();
    // Opaque pass draws near-to-far: insts[3] (z=3), insts[2] (z=2), insts[1] (z=1), insts[0] (z=0).
    assert(g_draw_count == 4);
    assert(g_draw_programs[0] == prog_disc && g_draw_blends[0] == GL_TRUE);   // vertex alpha 0.5 -> DISCARD
    assert(g_draw_programs[1] == prog_disc && g_draw_blends[1] == GL_TRUE);   // alpha_map -> DISCARD
    assert(g_draw_programs[2] == prog_disc && g_draw_blends[2] == GL_TRUE);   // cutout tex -> DISCARD
    assert(g_draw_programs[3] == prog_nodisc && g_draw_blends[3] == GL_FALSE); // solid opaque -> NO_DISCARD + BLEND OFF!

    // Readback pixels:
    // Left half (x=22, y=32): insts[3] discarded (vtx alpha 0.5), insts[2] discarded (amap R=10),
    // insts[1] discarded (cutout A=100) -> MUST show green insts[0] (20, 220, 40)!
    // Right half inside blue (x=38, y=32): insts[3] discarded, insts[2] kept (amap R=255) -> BLUE (30, 40, 240)!
    // Right half outside blue, inside red (x=46, y=32): insts[1] kept (cutout A=255) -> RED (240, 30, 30)!
    uint8_t *px = gfx_get_pixels(&sp.texture);
    uint8_t *p_left = px + (32 * 64 + 22) * 4;
    uint8_t *p_blue = px + (32 * 64 + 38) * 4;
    uint8_t *p_red  = px + (32 * 64 + 46) * 4;
    assert(p_left[0] == 20 && p_left[1] == 220 && p_left[2] == 40 && p_left[3] == 255);
    assert(p_blue[0] == 30 && p_blue[1] == 40 && p_blue[2] == 240 && p_blue[3] == 255);
    assert(p_red[0] == 240 && p_red[1] == 30 && p_red[2] == 30 && p_red[3] == 255);
    free(px);

    // 5) Also check can_mesh_use_no_discard edge cases directly:
    struct material m_blend = mat_opaque;
    m_blend.blend_texture = green_tex;
    m_blend.blend_texture_opaque = false;
    struct mesh mesh_blend = m_opaque;
    mesh_blend.has_blend = true;
    assert(!can_mesh_use_no_discard(&mesh_blend, &m_blend, green_tex, false, true, 1.0f));
    m_blend.blend_texture_opaque = true;
    assert(can_mesh_use_no_discard(&mesh_blend, &m_blend, green_tex, false, true, 1.0f));
    // Transparent always uses NO_DISCARD (ALPHA_BLEND / ALPHA_MAP_BLEND never discard)
    assert(can_mesh_use_no_discard(&m_amap, &mat_amap, blue_tex, true, false, 0.5f));
    // NaN alpha_mod must conservatively reject NO_DISCARD on opaque meshes
    assert(!can_mesh_use_no_discard(&m_opaque, &mat_opaque, green_tex, false, false, NAN));
    // color_tex == 0 must conservatively reject NO_DISCARD on opaque meshes
    assert(!can_mesh_use_no_discard(&m_opaque, &mat_opaque, 0, false, false, 1.0f));

    free_mesh_gl(&m_opaque); free_mesh_gl(&m_cutout); free_mesh_gl(&m_amap); free_mesh_gl(&m_valpha);
    glDeleteTextures(1, &green_tex); glDeleteTextures(1, &cutout_tex);
    glDeleteTextures(1, &blue_tex); glDeleteTextures(1, &amap_tex); glDeleteTextures(1, &yellow_tex);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    puts("PASS_NO_DISCARD_AND_CUTOUT");
}

static void check_shadow_bounds_early_out(void) {
    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_plugin_and_sprite(&plugin, &sp, RE_SEAL_PLUGIN, 64, 64);

    // Light shines straight along -Z (towards background wall at z=-12).
    // Caster is small quad at (0, 0, 0) with radius ~1.41 (padded ortho radius ~1.7 -> shadow z in [-1.7, +1.7]).
    // Receiver wall is at z = -12 (RAW shadow_coords.z > 1.0, far behind caster far plane!)
    // AND extends x in [-10, +10] (center inside shadow XY [0,1], edges OUTSIDE shadow XY!).
    // A second receiver quad sits at z = +4 (IN FRONT OF caster near plane: shadow_coords.z < 0.0!).
    GLuint white_tex = make_solid_tex(200, 200, 200, 255);
    struct material mat_white = {
        .nr_color_maps = 1, .color_maps = &white_tex, .color_maps_opaque = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 }, .shadow_darkness = 1.0f,
    };
    struct mesh m_caster, m_wall, m_front;
    make_xy_quad(&m_caster, -0.6f, 0.6f, -0.6f, 0.6f, 0.0f, MESH_NOLIGHTING, false, false, 1.0f, false);
    make_xy_quad(&m_wall, -20.0f, 20.0f, -20.0f, 20.0f, -12.0f, MESH_NOLIGHTING, false, false, 1.0f, false);
    make_xy_quad(&m_front, -4.0f, -2.5f, -1.0f, 1.0f, 4.0f, MESH_NOLIGHTING, false, false, 1.0f, false);

    struct model mod_caster = { .nr_meshes = 1, .meshes = &m_caster, .nr_materials = 1, .materials = &mat_white, .aabb = { { -0.6f, -0.6f, -0.1f }, { 0.6f, 0.6f, 0.1f } } };
    struct model mod_wall   = { .nr_meshes = 1, .meshes = &m_wall,   .nr_materials = 1, .materials = &mat_white, .aabb = { { -20, -20, -12.1f }, { 20, 20, -11.9f } } };
    struct model mod_front  = { .nr_meshes = 1, .meshes = &m_front,  .nr_materials = 1, .materials = &mat_white, .aabb = { { -4, -1, 3.9f }, { -2.5f, 1, 4.1f } } };

    struct RE_instance caster, wall, front;
    init_inst(&caster, &plugin, RE_ITYPE_STATIC); caster.model = &mod_caster; caster.make_shadow = true; caster.draw_shadow = false;
    init_inst(&wall,   &plugin, RE_ITYPE_STATIC); wall.model = &mod_wall;     wall.make_shadow = false;  wall.draw_shadow = true;
    init_inst(&front,  &plugin, RE_ITYPE_STATIC); front.model = &mod_front;   front.make_shadow = false; front.draw_shadow = true;
    // Move caster off to x=0, y=2 so it casts shadow at (0, 2, -12) while we inspect wall around (0, 2) without caster occluding (0, 2) from a shifted camera!
    caster.pos[1] = 2.0f;
    plugin.camera.pos[0] = 0.0f;
    plugin.camera.pos[1] = -2.0f;
    plugin.camera.pos[2] = 10.0f;
    plugin.shadow_mode = 1;
    glm_vec3_copy((vec3){ 0.0f, 0.0f, -1.0f }, plugin.shadow_map_light_dir);
    plugin.shadow_bias = 0.005f;

    struct RE_instance *ptrs[3] = { &caster, &wall, &front };
    plugin.instances = ptrs;
    plugin.nr_instances = 3;

    RE_render(&sp);
    assert_post_render_gl_state();

    uint8_t *px = gfx_get_pixels(&sp.texture);
    // Find shadowed pixel on wall behind caster (raw shadow_coords.z > 1.0!) vs unshadowed edge pixel outside shadow XY!
    int shadowed_count = 0;
    uint8_t min_wall_r = 255;
    for (int y = 0; y < 64; y++) {
        for (int x = 0; x < 64; x++) {
            uint8_t r = px[(y * 64 + x) * 4 + 0];
            if (r > 0 && r < 180) {
                shadowed_count++;
                if (r < min_wall_r) min_wall_r = r;
            }
        }
    }
    // 9-tap PCF full shadow gives brightness = 1.0 - 9 * 0.05 = 0.55 -> 200 * 0.55 = 110!
    assert(shadowed_count > 0);
    assert(abs((int)min_wall_r - 110) <= 3);
    // Far bottom corner of wall (outside shadow XY [0,1]^2) must stay unshadowed (~200)!
    uint8_t corner_r = px[(60 * 64 + 60) * 4 + 0];
    assert(abs((int)corner_r - 200) <= 2);
    // Front quad pixel (z=+4, shadow_coords.z < 0.0) must stay unshadowed (~200)!
    uint8_t front_r = px[(32 * 64 + 10) * 4 + 0];
    assert(abs((int)front_r - 200) <= 2);
    free(px);

    // Direct proof that the shadow-bounds early-out actually skips sampling shadow_texture
    // outside XY [0,1]^2 and when z <= 0.0: bind a depth=0.0 shadow map (which would darken
    // EVERY sampled pixel to 110 via GL_CLAMP_TO_EDGE if the early-out didn't trigger!).
    GLuint zero_depth_tex = 0;
    glGenTextures(1, &zero_depth_tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, zero_depth_tex);
    uint16_t zero_depth_px[4] = { 0, 0, 0, 0 };
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT16, 2, 2, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, zero_depth_px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    GLuint fbo_p = 0, rt_p = 0;
    glGenTextures(1, &rt_p);
    glBindTexture(GL_TEXTURE_2D, rt_p);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &fbo_p);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_p);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt_p, 0);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glViewport(0, 0, 4, 1);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);

    struct reign_program *p = &plugin.renderer->programs[REIGN_PROG_NO_DISCARD];
    mat4 ident = GLM_MAT4_IDENTITY_INIT;
    mat3 ident3 = GLM_MAT3_IDENTITY_INIT;
    glUseProgram(p->program);
    glUniformMatrix4fv(p->local_transform, 1, GL_FALSE, ident[0]);
    glUniformMatrix4fv(p->view_transform, 1, GL_FALSE, ident[0]);
    glUniformMatrix4fv(p->proj_transform, 1, GL_FALSE, ident[0]);
    glUniformMatrix3fv(p->normal_transform, 1, GL_FALSE, ident3[0]);
    glUniform1i(p->has_bones, GL_FALSE);
    glUniform1i(p->use_normal_map, GL_FALSE);
    glUniform1i(p->use_blend_texture, GL_FALSE);
    glUniform1i(p->use_specular_map, GL_FALSE);
    glUniform1i(p->use_vertex_color, GL_FALSE);
    glUniform1i(p->nolighting, GL_TRUE);
    glUniform1f(p->grayscale_rate, 0.0f);
    glUniform1f(p->alpha_mod, 1.0f);
    glUniform3f(p->instance_ambient, 0.0f, 0.0f, 0.0f);
    glUniform3f(p->diffuse_mod, 1.0f, 1.0f, 1.0f);
    glUniform1i(p->diffuse_type, DIFFUSE_EMISSIVE);
    glUniform1f(p->shadow_darkness, 1.0f);
    glUniform1f(p->shadow_bias, 0.01f);
    glUniform1i(p->alpha_mode, ALPHA_BLEND);
    glUniform1i(p->fog_type, 0);
    glUniform4f(p->uv_tiling, 1, 1, 1, 1);
    glUniform2f(p->uv_scroll, 0, 0);
    glUniform3f(p->specular_color, 0, 0, 0);
    glUniform1f(p->specular_shininess, 0);
    glActiveTexture(GL_TEXTURE0 + COLOR_TEXTURE_UNIT);
    glBindTexture(GL_TEXTURE_2D, white_tex);
    glActiveTexture(GL_TEXTURE0 + SHADOW_TEXTURE_UNIT);
    glBindTexture(GL_TEXTURE_2D, zero_depth_tex);

    struct mesh full_q;
    make_xy_quad(&full_q, -1, 1, -1, 1, 0, MESH_NOLIGHTING, false, false, 1.0f, false);
    glBindVertexArray(full_q.vao);

    // Subcase A: shadow_transform translates X by +4.0 -> shadow_coords.x > 1.0 -> MUST skip PCF -> 200!
    mat4 sh_out_xy = GLM_MAT4_IDENTITY_INIT;
    sh_out_xy[3][0] = 4.0f;
    glUniformMatrix4fv(p->shadow_transform, 1, GL_FALSE, sh_out_xy[0]);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    uint8_t out_px[16];
    glReadPixels(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, out_px);
    assert(abs((int)out_px[0] - 200) <= 1);

    // Subcase B: shadow_transform translates Z by -2.0 -> shadow_coords.z < 0.0 -> MUST skip PCF -> 200!
    mat4 sh_neg_z = GLM_MAT4_IDENTITY_INIT;
    sh_neg_z[3][2] = -2.0f;
    glUniformMatrix4fv(p->shadow_transform, 1, GL_FALSE, sh_neg_z[0]);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glReadPixels(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, out_px);
    assert(abs((int)out_px[0] - 200) <= 1);

    // Subcase C: shadow_transform translates Z by +5.0 -> raw shadow_coords.z = 3.0 > 1.0 -> clamped to 1.0,
    // inside XY [0,1]^2 -> MUST run PCF against depth=0.0 -> darkened to 110!
    mat4 sh_far_z = GLM_MAT4_IDENTITY_INIT;
    sh_far_z[3][2] = 5.0f;
    glUniformMatrix4fv(p->shadow_transform, 1, GL_FALSE, sh_far_z[0]);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glReadPixels(0, 0, 4, 1, GL_RGBA, GL_UNSIGNED_BYTE, out_px);
    assert(abs((int)out_px[0] - 110) <= 2);

    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0 + SHADOW_TEXTURE_UNIT); glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo_p);
    glDeleteTextures(1, &rt_p);
    glDeleteTextures(1, &zero_depth_tex);
    free_mesh_gl(&full_q);
    glEnable(GL_BLEND);

    free_mesh_gl(&m_caster); free_mesh_gl(&m_wall); free_mesh_gl(&m_front);
    glDeleteTextures(1, &white_tex);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    puts("PASS_SHADOW_BOUNDS_EARLY_OUT");
}

static void check_tonemap_inv_white_and_dirty_upload(void) {
    // 1) CPU math checks for compute_tonemap_inv_white (normal + degenerate cases)
    float lp[RE_NR_LIGHT_PARAMS];
    memset(lp, 0, sizeof(lp));
    // All zeros -> f=0, wp=0 -> inv_white = 0.0f
    assert(compute_tonemap_inv_white(lp) == 0.0f);
    // f=0, wp=2.0 -> white=2.0 -> inv_white = 0.5f
    lp[SEAL_LP_TONEMAP_WHITE_POINT] = 2.0f;
    assert(fabsf(compute_tonemap_inv_white(lp) - 0.5f) < 1e-6f);
    // Standard Uncharted 2 filmic parameters
    lp[SEAL_LP_TONEMAP_EXPOSURE_BIAS] = 2.0f;
    lp[SEAL_LP_TONEMAP_WHITE_POINT]   = 11.2f;
    lp[SEAL_LP_TONEMAP_A] = 0.15f;
    lp[SEAL_LP_TONEMAP_B] = 0.50f;
    lp[SEAL_LP_TONEMAP_C] = 0.10f;
    lp[SEAL_LP_TONEMAP_D] = 0.20f;
    lp[SEAL_LP_TONEMAP_E] = 0.02f;
    lp[SEAL_LP_TONEMAP_F] = 0.30f;
    float expected_white = cpu_hable(11.2f, 0.15f, 0.50f, 0.10f, 0.20f, 0.02f, 0.30f);
    float inv_w = compute_tonemap_inv_white(lp);
    assert(fabsf(inv_w - (1.0f / expected_white)) < 1e-6f);

    // 2) Real GLES3 render pixel verification + dirty-only upload across frames & context reset
    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_plugin_and_sprite(&plugin, &sp, RE_SEAL_PLUGIN, 32, 32);
    plugin.draw_options[RE_DRAW_OPTION_LIGHTING] = 1; // enable lighting + tone_map!
    memcpy(plugin.light_params, lp, sizeof(lp));
    // Neutral hemisphere white (1, 1, 1)
    plugin.light_params[SEAL_LP_HEMI_VEC + 1] = -1.0f;
    for (int k = 0; k < 3; k++) {
        plugin.light_params[SEAL_LP_HEMI_SKY_COLOR + k] = 1.0f;
        plugin.light_params[SEAL_LP_HEMI_MID_COLOR + k] = 1.0f;
        plugin.light_params[SEAL_LP_HEMI_GROUND_COLOR + k] = 1.0f;
    }

    GLuint tex = make_solid_tex(128, 64, 200, 255);
    struct material mat = {
        .nr_color_maps = 1, .color_maps = &tex, .color_maps_opaque = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh m;
    make_xy_quad(&m, -4, 4, -4, 4, 0, MESH_BOTH, false, false, 1.0f, false);
    struct model mod = {
        .nr_meshes = 1, .meshes = &m, .nr_materials = 1, .materials = &mat,
        .aabb = { { -4, -4, -0.1f }, { 4, 4, 0.1f } },
    };
    struct RE_instance inst;
    init_inst(&inst, &plugin, RE_ITYPE_STATIC);
    inst.model = &mod;
    struct RE_instance *ptrs[1] = { &inst };
    plugin.instances = ptrs;
    plugin.nr_instances = 1;

    g_watched_inv_white_locs[0] = plugin.renderer->programs[REIGN_PROG_DISCARD].tonemap_inv_white;
    g_watched_inv_white_locs[1] = plugin.renderer->programs[REIGN_PROG_NO_DISCARD].tonemap_inv_white;

    // Frame 1: first upload -> tonemap_inv_white uploaded ONCE (only to active NO_DISCARD variant!)
    reset_counters();
    RE_render(&sp);
    assert_post_render_gl_state();
    assert(g_tonemap_inv_white_uploads == 1);

    uint8_t *px = gfx_get_pixels(&sp.texture);
    uint8_t *ctr = px + (16 * 32 + 16) * 4;
    const float in_rgb[3] = { 128.0f / 255.0f, 64.0f / 255.0f, 200.0f / 255.0f };
    for (int ch = 0; ch < 3; ch++) {
        float tm = cpu_hable(in_rgb[ch] * 2.0f, 0.15f, 0.50f, 0.10f, 0.20f, 0.02f, 0.30f) / expected_white;
        if (tm < 0.0f) tm = 0.0f;
        if (tm > 1.0f) tm = 1.0f;
        int exp_u8 = (int)lroundf(tm * 255.0f);
        assert(abs((int)ctr[ch] - exp_u8) <= 1);
    }
    free(px);

    // Frame 2 (unchanged light_params): 0 redundant tonemap_inv_white uploads!
    reset_counters();
    RE_render(&sp);
    assert(g_tonemap_inv_white_uploads == 0);

    // Frame 3 (changed WhitePoint): re-uploads ONCE!
    plugin.light_params[SEAL_LP_TONEMAP_WHITE_POINT] = 5.6f;
    reset_counters();
    RE_render(&sp);
    assert(g_tonemap_inv_white_uploads == 1);

    // Frame 4 (degenerate zero white point -> fallback passthrough returns raw color!)
    plugin.light_params[SEAL_LP_TONEMAP_WHITE_POINT] = 0.0f;
    plugin.light_params[SEAL_LP_TONEMAP_F] = 0.0f;
    reset_counters();
    RE_render(&sp);
    assert(g_tonemap_inv_white_uploads == 1);
    px = gfx_get_pixels(&sp.texture);
    ctr = px + (16 * 32 + 16) * 4;
    assert(abs((int)ctr[0] - 128) <= 1 && abs((int)ctr[1] - 64) <= 1 && abs((int)ctr[2] - 200) <= 1);
    free(px);

    g_watched_inv_white_locs[0] = g_watched_inv_white_locs[1] = -1;
    free_mesh_gl(&m);
    glDeleteTextures(1, &tex);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    puts("PASS_TONEMAP_INV_WHITE");
}

static void check_gl_state_cache_dedup_bone_invalidation_and_reset(void) {
    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_plugin_and_sprite(&plugin, &sp, RE_SEAL_PLUGIN, 64, 64);

    GLuint tex_a = make_solid_tex(100, 180, 220, 255);
    GLuint tex_b = make_solid_tex(220, 90, 50, 255);
    struct material mat_a = {
        .nr_color_maps = 1, .color_maps = &tex_a, .color_maps_opaque = true,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct material mat_b = {
        .nr_color_maps = 1, .color_maps = &tex_b, .color_maps_opaque = false, // forces DISCARD!
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 },
    };
    struct mesh shared_mesh;
    make_xy_quad(&shared_mesh, -2, 2, -2, 2, 0, MESH_NOLIGHTING, false, false, 1.0f, false);
    struct model mod_8 = {
        .nr_meshes = 1, .meshes = &shared_mesh, .nr_materials = 1, .materials = &mat_a,
        .aabb = { { -2, -2, -0.1f }, { 2, 2, 0.1f } },
    };

    // 1) 8 consecutive opaque instances sharing program, VAO, texture, blend, depth, cull, uniforms:
    struct RE_instance inst8[8];
    struct RE_instance *ptrs8[8];
    for (int i = 0; i < 8; i++) {
        init_inst(&inst8[i], &plugin, RE_ITYPE_STATIC);
        inst8[i].model = &mod_8;
        inst8[i].pos[2] = -(float)i * 0.1f;
        ptrs8[i] = &inst8[i];
    }
    plugin.instances = ptrs8;
    plugin.nr_instances = 8;

    reset_counters();
    RE_render(&sp);
    assert_post_render_gl_state();
    assert(g_draw_count == 8);
    // Only 1 program switch, 1 VAO bind, 1 texture bind across all 8 consecutive meshes!
    assert(g_use_program_nonzero == 1);
    assert(g_vao_bind_nonzero == 1);
    assert(g_tex_bind_nonzero == 1);
    // Depth mask was primed to TRUE -> 0 redundant glDepthMask calls in render_model!
    assert(g_depth_mask_calls == 1); // only the single priming glDepthMask(GL_TRUE) in RE_render!

    // 2) Corrupt GL state externally (simulating 2D/Parts rendering) before frame 2!
    glUseProgram(plugin.renderer->programs[REIGN_PROG_DISCARD].program);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_FALSE);
    glActiveTexture(GL_TEXTURE0 + 2);
    glBindTexture(GL_TEXTURE_2D, tex_b);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_b);

    reset_counters();
    RE_render(&sp);
    assert_post_render_gl_state();
    assert(g_draw_count == 8);
    assert(g_use_program_nonzero == 1);
    assert(g_vao_bind_nonzero == 1);
    assert(g_tex_bind_nonzero == 1);
    uint8_t *px = gfx_get_pixels(&sp.texture);
    uint8_t *ctr = px + (32 * 64 + 32) * 4;
    // Must render tex_a (100, 180, 220), NOT stale tex_b!
    assert(ctr[0] == 100 && ctr[1] == 180 && ctr[2] == 220);
    free(px);

    // 3) Skinned bone upload invalidation + interleaved NO_DISCARD / DISCARD / NO_DISCARD with distinct grayscale_rate!
    struct mesh skin_mesh;
    make_xy_quad(&skin_mesh, -2, 2, -2, 2, 0.5f, MESH_NOLIGHTING | MESH_BOTH, false, false, 1.0f, true);
    struct bone root_bone = { .name = "root", .index = 0, .parent = -1, .bound_radius = 3.0f };
    glm_mat4_identity(root_bone.inverse_bind_matrix);
    struct model mod_skin = {
        .nr_meshes = 1, .meshes = &skin_mesh, .nr_materials = 1, .materials = &mat_a,
        .nr_bones = 1, .bones = &root_bone,
        .aabb = { { -2, -2, 0.4f }, { 2, 2, 0.6f } },
    };
    struct model mod_disc = {
        .nr_meshes = 1, .meshes = &shared_mesh, .nr_materials = 1, .materials = &mat_b,
        .aabb = { { -2, -2, -0.1f }, { 2, 2, 0.1f } },
    };
    mat3x4 bone_id[1] = {{
        { 1, 0, 0, 0 },
        { 0, 1, 0, 0 },
        { 0, 0, 1, 0 },
    }};
    GLuint bone_tex = 0;
    glGenTextures(1, &bone_tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, bone_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 3, 1, 0, GL_RGBA, GL_FLOAT, bone_id);
    glBindTexture(GL_TEXTURE_2D, 0);

    struct motion mot = { .current_frame = 0.0f };
    struct RE_instance i_pre, i_disc, i_skin;
    init_inst(&i_pre,  &plugin, RE_ITYPE_STATIC);  i_pre.model = &mod_8;     i_pre.pos[0] = -3.0f; i_pre.pos[2] = 1.0f; i_pre.grayscale_rate = 0.0f;
    init_inst(&i_disc, &plugin, RE_ITYPE_STATIC);  i_disc.model = &mod_disc; i_disc.pos[0] = 3.0f; i_disc.pos[2] = 0.8f; i_disc.grayscale_rate = 1.0f;
    init_inst(&i_skin, &plugin, RE_ITYPE_SKINNED); i_skin.model = &mod_skin; i_skin.motion = &mot;
    i_skin.bone_transforms = bone_id; i_skin.bone_transforms_texture = bone_tex; i_skin.bone_texture_dirty = true;
    i_skin.grayscale_rate = 0.0f;

    struct RE_instance *mix[3] = { &i_pre, &i_disc, &i_skin };
    plugin.instances = mix;
    plugin.nr_instances = 3;

    reset_counters();
    RE_render(&sp);
    assert_post_render_gl_state();
    assert(g_bone_upload_calls == 1);
    assert(g_draw_count == 3);
    px = gfx_get_pixels(&sp.texture);
    // Center pixel is i_skin (rendered AFTER RE_instance_upload_bones bound & unbound GL_TEXTURE0!):
    // MUST still sample tex_a (100, 180, 220), NOT black texture 0!
    ctr = px + (32 * 64 + 32) * 4;
    assert(ctr[0] == 100 && ctr[1] == 180 && ctr[2] == 220);
    // Right pixel (x=54, y=32) is i_disc with grayscale_rate=1.0 on tex_b (220, 90, 50) -> gray (~124)!
    uint8_t *rp = px + (32 * 64 + 54) * 4;
    int exp_gray = (int)lroundf(220.0f * 0.299f + 90.0f * 0.587f + 50.0f * 0.114f);
    assert(abs((int)rp[0] - exp_gray) <= 2 && abs((int)rp[1] - exp_gray) <= 2 && abs((int)rp[2] - exp_gray) <= 2);
    free(px);

    // 4) GL context reset recreates BOTH shader variants & resets tonemap/GL caches!
    re_renderer_on_gl_reset(plugin.renderer);
    assert(plugin.renderer->programs[REIGN_PROG_DISCARD].program != 0);
    assert(plugin.renderer->programs[REIGN_PROG_NO_DISCARD].program != 0);
    assert(!plugin.renderer->programs[REIGN_PROG_DISCARD].tonemap_cached);
    assert(!plugin.renderer->programs[REIGN_PROG_NO_DISCARD].tonemap_cached);
    assert(plugin.renderer->gl_state.active_program == -1);
    RE_render(&sp);
    assert_post_render_gl_state();

    glDeleteTextures(1, &bone_tex);
    free_mesh_gl(&skin_mesh);
    free_mesh_gl(&shared_mesh);
    glDeleteTextures(1, &tex_a);
    glDeleteTextures(1, &tex_b);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    puts("PASS_GL_STATE_CACHE_AND_RESET");
}

int main(int argc, char **argv) {
    assert(argc == 2);
    setenv("ALICEHUB_SHADER_CACHE", "1", 1);
    setenv("ALICEHUB_SHADER_CACHE_DIR", argv[1], 1);
    gfx_init();
    check_all_gles3_shader_variants();
    check_no_discard_routing_and_alpha_cutout();
    check_shadow_bounds_early_out();
    check_tonemap_inv_white_and_dirty_upload();
    check_gl_state_cache_dedup_bone_invalidation_and_reset();
    puts("PASS_ALL_WAVE4B_GLES3");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            cache_dir = tdir / "shader_cache"
            src = tdir / "wave4b_gles3.c"
            exe = tdir / "wave4b_gles3"
            src.write_text(harness, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O0", "-g",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                f"-I{sdl2_inc}", f"-I{cglm_inc}", f"-I{gles_inc}",
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}", f"-I{ROOT / 'src/3d'}",
                f"-I{ROOT / 'subprojects/libsys4/include'}",
                str(src),
                str(ROOT / "src/video.c"),
                str(ROOT / "src/shader_cache.c"),
                str(ROOT / "subprojects/libsys4/src/hashtable.c"),
                "-Wl,--gc-sections",
                "-Wl,--wrap=glUseProgram",
                "-Wl,--wrap=glBindVertexArray",
                "-Wl,--wrap=glBindTexture",
                "-Wl,--wrap=glBlendFuncSeparate",
                "-Wl,--wrap=glDepthMask",
                "-Wl,--wrap=glUniform1f",
                "-Wl,--wrap=glUniform4fv",
                "-Wl,--wrap=glDrawArrays",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lm",
                "-o", str(exe),
            ]
            c_res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(c_res.returncode, 0, f"GLES3 harness compile failed:\n{c_res.stderr}")
            r_res = _run_offscreen_gl(exe, tdir, [str(cache_dir)])
            if r_res.returncode != 0:
                self.fail(f"GLES3 harness failed ({r_res.returncode}):\nSTDOUT:\n{r_res.stdout}\nSTDERR:\n{r_res.stderr}")
            for marker in (
                "PASS_GLES3_SHADER_VARIANTS",
                "PASS_NO_DISCARD_AND_CUTOUT",
                "PASS_SHADOW_BOUNDS_EARLY_OUT",
                "PASS_TONEMAP_INV_WHITE",
                "PASS_GL_STATE_CACHE_AND_RESET",
                "PASS_ALL_WAVE4B_GLES3",
            ):
                self.assertIn(marker, r_res.stdout)

    def test_model_opaque_texture_and_vertex_alpha_detection(self):
        """Verify model.c tracks color_maps_opaque (across animated frames),
        blend_texture_opaque, vertex_alpha_opaque, and preserves them across model_reset_gl()."""
        harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/archive.h"
#include "system4/cg.h"
#include "system4/hashtable.h"
#include "3d_internal.h"
#include "reign.h"

static GLuint g_next_id = 1;
void glGenVertexArrays(GLsizei n, GLuint *a) { for (GLsizei i = 0; i < n; i++) a[i] = g_next_id++; }
void glBindVertexArray(GLuint a) { (void)a; }
void glDeleteVertexArrays(GLsizei n, const GLuint *a) { (void)n; (void)a; }
void glGenBuffers(GLsizei n, GLuint *b) { for (GLsizei i = 0; i < n; i++) b[i] = g_next_id++; }
void glBindBuffer(GLenum t, GLuint b) { (void)t; (void)b; }
void glBufferData(GLenum t, GLsizeiptr s, const void *d, GLenum u) { (void)t; (void)s; (void)d; (void)u; }
void glDeleteBuffers(GLsizei n, const GLuint *b) { (void)n; (void)b; }
void glEnableVertexAttribArray(GLuint idx) { (void)idx; }
void glDisableVertexAttribArray(GLuint idx) { (void)idx; }
void glVertexAttrib1f(GLuint i, GLfloat x) { (void)i; (void)x; }
void glVertexAttrib2f(GLuint i, GLfloat x, GLfloat y) { (void)i; (void)x; (void)y; }
void glVertexAttrib3f(GLuint i, GLfloat x, GLfloat y, GLfloat z) { (void)i; (void)x; (void)y; (void)z; }
void glVertexAttrib4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { (void)i; (void)x; (void)y; (void)z; (void)w; }
void glVertexAttribI4i(GLuint i, GLint x, GLint y, GLint z, GLint w) { (void)i; (void)x; (void)y; (void)z; (void)w; }
void glVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *p) { (void)i; (void)s; (void)t; (void)n; (void)st; (void)p; }
void glVertexAttribIPointer(GLuint i, GLint s, GLenum t, GLsizei st, const void *p) { (void)i; (void)s; (void)t; (void)st; (void)p; }
void glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = g_next_id++; }
void glBindTexture(GLenum t, GLuint id) { (void)t; (void)id; }
void glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum tp, const void *p) {
    (void)t; (void)l; (void)ifmt; (void)w; (void)h; (void)b; (void)fmt; (void)tp; (void)p;
}
void glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t; (void)p; (void)v; }
void glGenerateMipmap(GLenum t) { (void)t; }
void glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }
void glActiveTexture(GLenum t) { (void)t; }

// Synthetic textures keyed by first byte of archive_data:
//  255 -> solid opaque 2x2 RGBA (all alpha=255)
//  128 -> translucent 2x2 RGBA (1 pixel alpha=128)
static struct archive_data *fake_get_by_name(struct archive *a, const char *name) {
    if (!name) return NULL;
    const char *base = strrchr(name, '\\');
    base = base ? base + 1 : name;
    uint8_t tag = 0;
    if (!strcasecmp(base, "m.pol")) tag = 1;
    else if (!strcasecmp(base, "solid.png") || !strcasecmp(base, "solid[1].png") || !strcasecmp(base, "blend_solid.png")) tag = 255;
    else if (!strcasecmp(base, "anim.png")) tag = 255;
    else if (!strcasecmp(base, "anim[1].png") || !strcasecmp(base, "blend_cut.png")) tag = 128;
    else return NULL;
    struct archive_data *d = xcalloc(1, sizeof(*d));
    d->archive = a;
    d->data = xcalloc(1, 4);
    d->data[0] = tag;
    d->size = 4;
    return d;
}
static void fake_free_data(struct archive_data *d) { if (d) { free(d->data); free(d); } }
static struct archive_ops fake_ops = { .get_by_name = fake_get_by_name, .free_data = fake_free_data };

struct cg *cg_load_data(struct archive_data *d) {
    struct cg *c = xcalloc(1, sizeof(*c));
    c->metrics.w = 2;
    c->metrics.h = 2;
    c->metrics.has_alpha = true; // even 32-bit RGBA PNGs with all-255 alpha must be detected as opaque!
    uint8_t *px = xcalloc(4, 4);
    for (int i = 0; i < 4; i++) {
        px[i * 4 + 0] = 200;
        px[i * 4 + 1] = 200;
        px[i * 4 + 2] = 200;
        px[i * 4 + 3] = 255;
    }
    if (d->data[0] != 255)
        px[3 * 4 + 3] = d->data[0];
    c->pixels = px;
    return c;
}
void cg_free(struct cg *c) { if (c) { free(c->pixels); free(c); } }
struct collider *collider_create(struct pol_mesh *m) { (void)m; return NULL; }
struct collider *collider_create_raycast(struct pol_mesh **m, int n) { (void)m; (void)n; return NULL; }
void collider_free(struct collider *c) { (void)c; }
struct archive_data *RE_archive_find_txtex(struct archive *a, const char *d) { (void)a; (void)d; return NULL; }
GLuint RE_create_texture_from_cg(struct cg *cg, GLint wrap, bool *has_alpha_out) {
    (void)wrap;
    if (has_alpha_out) *has_alpha_out = cg->metrics.has_alpha;
    return g_next_id++;
}
void mot_free(struct mot *m) { (void)m; }
void opr_load(uint8_t *d, size_t s, struct pol *p) { (void)d; (void)s; (void)p; }
void txtex_opr_load(uint8_t *d, size_t s, struct pol *p) { (void)d; (void)s; (void)p; }
struct amt *amt_parse(uint8_t *d, size_t s) { (void)d; (void)s; return NULL; }
void amt_free(struct amt *a) { (void)a; }
struct amt_material *amt_find_material(struct amt *a, const char *n) { (void)a; (void)n; return NULL; }
struct pol_bone *pol_find_bone(struct pol *p, uint32_t id) { (void)p; (void)id; return NULL; }
void pol_compute_aabb(struct pol *p, vec3 dst[2]) { (void)p; glm_vec3_zero(dst[0]); glm_vec3_one(dst[1]); }

static struct pol_mesh *make_tri_mesh(const char *name, uint32_t mat, bool with_rgb, bool with_alpha, float alpha_val) {
    struct pol_mesh *m = xcalloc(1, sizeof(*m));
    m->name = xstrdup(name);
    m->material = mat;
    m->nr_vertices = 3;
    m->vertices = xcalloc(3, sizeof(struct pol_vertex));
    m->nr_uvs = 3;
    m->uvs = xcalloc(3, sizeof(vec2));
    if (with_rgb) {
        m->nr_colors = 3;
        m->colors = xcalloc(3, sizeof(vec3));
    }
    if (with_alpha) {
        m->nr_alphas = 3;
        m->alphas = xcalloc(3, sizeof(float));
        m->alphas[0] = 1.0f; m->alphas[1] = 1.0f; m->alphas[2] = alpha_val;
    }
    m->nr_triangles = 1;
    m->triangles = xcalloc(1, sizeof(struct pol_triangle));
    for (int i = 0; i < 3; i++) {
        m->triangles[0].vert_index[i] = i;
        m->triangles[0].uv_index[i] = i;
        m->triangles[0].color_index[i] = i;
        m->triangles[0].alpha_index[i] = i;
        m->triangles[0].normals[i][2] = 1.0f;
    }
    return m;
}

struct pol *pol_parse(uint8_t *data, size_t size) {
    (void)data; (void)size;
    struct pol *p = xcalloc(1, sizeof(*p));
    p->nr_materials = 3;
    p->materials = xcalloc(3, sizeof(struct pol_material_group));
    // Mat 0: solid.png + solid[1].png -> both opaque -> color_maps_opaque == true
    p->materials[0].m.name = xstrdup("m_solid");
    p->materials[0].m.textures[COLOR_MAP] = xstrdup("solid.png");
    // Mat 1: anim.png (opaque) + anim[1].png (alpha 128) -> color_maps_opaque == false!
    p->materials[1].m.name = xstrdup("m_anim_cut");
    p->materials[1].m.textures[COLOR_MAP] = xstrdup("anim.png");
    // Mat 2: child group with 2 children (solid + blend_solid, solid + blend_cut)
    p->materials[2].nr_children = 2;
    p->materials[2].children = xcalloc(2, sizeof(struct pol_material_group));
    for (int k = 0; k < 2; k++) {
        p->materials[2].children[k].nr_children = 2;
        p->materials[2].children[k].children = xcalloc(2, sizeof(struct pol_material_group));
        p->materials[2].children[k].children[0].m.name = xstrdup("base");
        p->materials[2].children[k].children[0].m.textures[COLOR_MAP] = xstrdup("solid.png");
        p->materials[2].children[k].children[1].m.name = xstrdup("blend");
        p->materials[2].children[k].children[1].m.textures[COLOR_MAP] = xstrdup(k == 0 ? "blend_solid.png" : "blend_cut.png");
    }

    p->nr_meshes = 3;
    p->meshes = xcalloc(3, sizeof(struct pol_mesh *));
    p->meshes[0] = make_tri_mesh("rgb_only", 0, true, false, 1.0f);     // vertex_alpha_opaque == true
    p->meshes[1] = make_tri_mesh("vtx_alpha_low", 0, true, true, 0.4f); // vertex_alpha_opaque == false
    p->meshes[2] = make_tri_mesh("vtx_alpha_one", 1, false, true, 1.0f);// vertex_alpha_opaque == true
    return p;
}

void pol_free(struct pol *p) {
    for (uint32_t i = 0; i < p->nr_materials; i++) {
        free(p->materials[i].m.name);
        for (int t = 0; t < MAX_TEXTURE_TYPE; t++) free(p->materials[i].m.textures[t]);
        for (uint32_t c = 0; c < p->materials[i].nr_children; c++) {
            for (uint32_t g = 0; g < p->materials[i].children[c].nr_children; g++) {
                free(p->materials[i].children[c].children[g].m.name);
                for (int t = 0; t < MAX_TEXTURE_TYPE; t++)
                    free(p->materials[i].children[c].children[g].m.textures[t]);
            }
            free(p->materials[i].children[c].children);
        }
        free(p->materials[i].children);
    }
    free(p->materials);
    for (uint32_t i = 0; i < p->nr_meshes; i++) {
        free(p->meshes[i]->name);
        free(p->meshes[i]->vertices);
        free(p->meshes[i]->uvs);
        free(p->meshes[i]->colors);
        free(p->meshes[i]->alphas);
        free(p->meshes[i]->triangles);
        free(p->meshes[i]);
    }
    free(p->meshes);
    free(p);
}

int main(void) {
    struct archive fake_aar = { .ops = &fake_ops };
    struct model *m = model_load(&fake_aar, "test/m", RE_SEAL_PLUGIN);
    assert(m != NULL);
    assert(m->nr_materials == 4);
    assert(m->materials[0].nr_color_maps == 2 && m->materials[0].color_maps_opaque == true);
    assert(m->materials[1].nr_color_maps == 2 && m->materials[1].color_maps_opaque == false);
    assert(m->materials[2].color_maps_opaque == true && m->materials[2].blend_texture_opaque == true);
    assert(m->materials[3].color_maps_opaque == true && m->materials[3].blend_texture_opaque == false);

    assert(m->nr_meshes == 3);
    assert(m->meshes[0].has_vertex_colors == true && m->meshes[0].vertex_alpha_opaque == true);
    assert(m->meshes[1].has_vertex_colors == true && m->meshes[1].vertex_alpha_opaque == false);
    assert(m->meshes[2].has_vertex_colors == true && m->meshes[2].vertex_alpha_opaque == true);

    // Must remain identical after model_reset_gl()!
    model_reset_gl(m, &fake_aar, RE_SEAL_PLUGIN);
    assert(m->materials[0].color_maps_opaque == true);
    assert(m->materials[1].color_maps_opaque == false);
    assert(m->materials[2].blend_texture_opaque == true);
    assert(m->materials[3].blend_texture_opaque == false);
    assert(m->meshes[0].vertex_alpha_opaque == true);
    assert(m->meshes[1].vertex_alpha_opaque == false);
    assert(m->meshes[2].vertex_alpha_opaque == true);

    model_free(m);

    // Sphere opacity matches alpha parameter
    struct model *sp_op = model_create_sphere(255, 255, 255, 255);
    assert(sp_op->materials[0].color_maps_opaque == true);
    model_free(sp_op);
    struct model *sp_tr = model_create_sphere(255, 255, 255, 128);
    assert(sp_tr->materials[0].color_maps_opaque == false);
    model_free(sp_tr);

    puts("PASS_MODEL_OPAQUE_DETECTION");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            src = tdir / "model_opaque.c"
            exe = tdir / "model_opaque"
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
                str(ROOT / "src/3d/model.c"),
                *[str(p) for p in LIBSYS4_CORE],
                "-Wl,--gc-sections", "-lm",
                "-o", str(exe),
            ]
            c_res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(c_res.returncode, 0, f"model opaque test compile failed:\n{c_res.stderr}")
            r_res = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(
                r_res.returncode,
                0,
                f"model opaque test failed:\nSTDOUT:\n{r_res.stdout}\nSTDERR:\n{r_res.stderr}",
            )
            self.assertIn("PASS_MODEL_OPAQUE_DETECTION", r_res.stdout)


if __name__ == "__main__":
    unittest.main()
