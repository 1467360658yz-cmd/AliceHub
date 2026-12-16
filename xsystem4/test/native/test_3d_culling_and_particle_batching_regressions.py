#!/usr/bin/env python3
"""Native C regression tests for Tier 3 Workstream 2:
3D ReignEngine Frustum Culling + 3D Particle Batching.

Verifies against the real C implementations in src/3d/{model.c,reign.c,renderer.c,particle.c}
compiled with AddressSanitizer + UndefinedBehaviorSanitizer and WITHOUT CGLM_ALL_UNALIGNED:
1. Per-mesh AABB, per-bone bind-space bound_radius (-1 for unused bones), unweighted_aabb
   (for weight_sum == 0 and partial invalid bone weights), max_outline_thickness (ignoring
   MESH_NO_EDGE), sphere mesh AABB [-1,1]^3, and model_reset_gl() bound invariance.
2. Lazy GPU bone upload in reign.c: RE_build_model() advances motion without glTexSubImage2D,
   hidden/culled RE_instance_trans_local_pos_to_world_pos_by_bone() syncs CPU-only bones
   and anim_aabb conservatively enclosing every GLSL-skinned vertex (weighted, multi-bone,
   unweighted, partial-invalid), RE_instance_upload_bones() uploads once on demand and
   recreates texture on context loss, stale bounding_sphere fix on idle moved models, and
   unload_instance() reset of new fields.
3. Gribb-Hartmann frustum extraction, p-vertex padded AABB testing, negative-scale and
   degenerate/NaN/inverted fail-open handling, and Monte Carlo proof of conservative
   shadow-map camera-plane filtering (build_shadow_cam_planes).
4. particle_billboard_camera_init() + particle_object_calc_local_transform_cached()
   numerical equivalence with RE_calc_view_matrix() across up-vector modes and camera
   configurations with zero per-particle RE_calc_view_matrix calls.
5. Multi-platform alignment safety (_Alignof(struct RE_renderer) <= _Alignof(void *),
   sizeof(struct particle_batch_vertex) == 48) and static invariant checks.
"""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]

LIBSYS4_CORE = [
    ROOT / "subprojects/libsys4/src/buffer.c",
    ROOT / "subprojects/libsys4/src/hashtable.c",
    ROOT / "subprojects/libsys4/src/string.c",
    ROOT / "subprojects/libsys4/src/system.c",
    ROOT / "subprojects/libsys4/src/utfsjis.c",
]


def _sdl_cflags() -> list[str]:
    try:
        out = subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True).strip()
        if out:
            return out.split()
    except Exception:
        pass
    return ["-I/usr/include/SDL2"]


def _extract_def(rel_path: str, name: str) -> str:
    source = (ROOT / rel_path).read_text(encoding="utf-8", errors="ignore")
    pos = 0
    while True:
        idx = source.index(name + "(", pos)
        start = source.rfind("\n", 0, idx) + 1
        semi = source.find(";", idx)
        brace = source.find("{", idx)
        if brace != -1 and (semi == -1 or brace < semi):
            break
        pos = idx + len(name)
    depth = 1
    end = brace + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


def _compile_and_run(
    c_src: str,
    extra_sources: list[Path],
    extra_flags: list[str] | None = None,
) -> str:
    cc = shutil.which("cc") or shutil.which("gcc")
    assert cc, "C compiler required"
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        src_path = tmp / "harness.c"
        bin_path = tmp / "harness"
        src_path.write_text(c_src, encoding="utf-8")
        cmd = [
            cc,
            "-std=gnu11",
            "-O1",
            "-g",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-unused-function",
            "-Wno-sign-compare",
            "-Wno-type-limits",
            "-ffunction-sections",
            "-fdata-sections",
            "-fsanitize=address,undefined",
            "-fno-omit-frame-pointer",
            "-D_DEFAULT_SOURCE",
            "-DUSE_GLES",
            f"-I{ROOT / 'include'}",
            f"-I{ROOT / 'src'}",
            f"-I{ROOT / 'src' / '3d'}",
            f"-I{ROOT / 'subprojects' / 'libsys4' / 'include'}",
            *_sdl_cflags(),
            str(src_path),
            *[str(p) for p in extra_sources],
            "-Wl,--gc-sections",
            "-lm",
            *(extra_flags or []),
            "-o",
            str(bin_path),
        ]
        res_c = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if res_c.returncode != 0:
            raise AssertionError(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}")
        res_r = subprocess.run([str(bin_path)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if res_r.returncode != 0:
            raise AssertionError(
                f"Run failed ({res_r.returncode}):\nstdout:\n{res_r.stdout}\nstderr:\n{res_r.stderr}"
            )
        return res_r.stdout


class Reign3DCullingAndParticleBatchingTests(unittest.TestCase):
    def test_model_bounds_and_reset_gl_invariance(self):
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

// Minimal mock GL layer for model_load / model_reset_gl / model_create_sphere.
static GLuint g_next_id = 1;
static int g_buf_uploads = 0;

void glGenVertexArrays(GLsizei n, GLuint *a) { for (GLsizei i = 0; i < n; i++) a[i] = g_next_id++; }
void glBindVertexArray(GLuint a) { (void)a; }
void glDeleteVertexArrays(GLsizei n, const GLuint *a) { (void)n; (void)a; }
void glGenBuffers(GLsizei n, GLuint *b) { for (GLsizei i = 0; i < n; i++) b[i] = g_next_id++; }
void glBindBuffer(GLenum t, GLuint b) { (void)t; (void)b; }
void glBufferData(GLenum t, GLsizeiptr s, const void *d, GLenum u) { (void)t; (void)s; (void)d; (void)u; g_buf_uploads++; }
void glDeleteBuffers(GLsizei n, const GLuint *b) { (void)n; (void)b; }
void glEnableVertexAttribArray(GLuint idx) { (void)idx; }
void glDisableVertexAttribArray(GLuint idx) { (void)idx; }
void glVertexAttrib1f(GLuint i, GLfloat x) { (void)i; (void)x; }
void glVertexAttrib2f(GLuint i, GLfloat x, GLfloat y) { (void)i; (void)x; (void)y; }
void glVertexAttrib3f(GLuint i, GLfloat x, GLfloat y, GLfloat z) { (void)i; (void)x; (void)y; (void)z; }
void glVertexAttrib4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) { (void)i; (void)x; (void)y; (void)z; (void)w; }
void glVertexAttribI4i(GLuint i, GLint x, GLint y, GLint z, GLint w) { (void)i; (void)x; (void)y; (void)z; (void)w; }
void glVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *p) {
    (void)i; (void)s; (void)t; (void)n; (void)st; (void)p;
}
void glVertexAttribIPointer(GLuint i, GLint s, GLenum t, GLsizei st, const void *p) {
    (void)i; (void)s; (void)t; (void)st; (void)p;
}
void glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = g_next_id++; }
void glBindTexture(GLenum t, GLuint id) { (void)t; (void)id; }
void glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum tp, const void *p) {
    (void)t; (void)l; (void)ifmt; (void)w; (void)h; (void)b; (void)fmt; (void)tp; (void)p;
}
void glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t; (void)p; (void)v; }
void glTexParameterf(GLenum t, GLenum p, GLfloat v) { (void)t; (void)p; (void)v; }
void glGenerateMipmap(GLenum t) { (void)t; }
void glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; }
void glActiveTexture(GLenum t) { (void)t; }
void glGetIntegerv(GLenum p, GLint *v) { (void)p; if (v) *v = 0; }
void glGetFloatv(GLenum p, GLfloat *v) { (void)p; if (v) *v = 1.0f; }

// Stub archive / CG / collider / parser helpers returning synthetic POL fixture.
static struct archive_data *fake_get_by_name(struct archive *a, const char *name) {
    if (!name) return NULL;
    const char *base = strrchr(name, '\\');
    base = base ? base + 1 : name;
    if (strcasecmp(base, "hero.pol") == 0 || strcasecmp(base, "tex0.png") == 0) {
        struct archive_data *d = xcalloc(1, sizeof(*d));
        d->archive = a;
        d->data = xcalloc(1, 4);
        d->size = 4;
        return d;
    }
    return NULL;
}
static void fake_free_data(struct archive_data *d) { if (d) { free(d->data); free(d); } }
static struct archive_ops fake_archive_ops = {
    .get_by_name = fake_get_by_name,
    .free_data = fake_free_data,
};
struct cg *cg_load_data(struct archive_data *d) {
    (void)d;
    struct cg *c = xcalloc(1, sizeof(*c));
    c->metrics.w = 1;
    c->metrics.h = 1;
    c->pixels = xcalloc(1, 4);
    return c;
}
void cg_free(struct cg *c) { if (c) { free(c->pixels); free(c); } }
struct collider *collider_create(struct pol_mesh *mesh) { (void)mesh; return NULL; }
struct collider *collider_create_raycast(struct pol_mesh **meshes, int nr_meshes) { (void)meshes; (void)nr_meshes; return NULL; }
void collider_free(struct collider *c) { (void)c; }
struct archive_data *RE_archive_find_txtex(struct archive *ar, const char *model_dir) { (void)ar; (void)model_dir; return NULL; }
GLuint RE_create_texture_from_cg(struct cg *cg, GLint wrap, bool *has_alpha_out) {
    (void)cg; (void)wrap;
    if (has_alpha_out) *has_alpha_out = false;
    return g_next_id++;
}
void mot_free(struct mot *m) { (void)m; }
void opr_load(uint8_t *d, size_t s, struct pol *p) { (void)d; (void)s; (void)p; }
void txtex_opr_load(uint8_t *d, size_t s, struct pol *p) { (void)d; (void)s; (void)p; }
struct amt *amt_parse(uint8_t *d, size_t s) { (void)d; (void)s; return NULL; }
void amt_free(struct amt *a) { (void)a; }
struct amt_material *amt_find_material(struct amt *a, const char *n) { (void)a; (void)n; return NULL; }

static struct pol_mesh *make_mesh(const char *name, uint32_t flags, float edge_size,
        const vec3 verts[3], const uint32_t *w_counts,
        const struct pol_bone_weight (*weights)[2]) {
    struct pol_mesh *m = xcalloc(1, sizeof(*m));
    m->name = xstrdup(name);
    m->flags = flags;
    m->material = 0;
    m->edge_size = edge_size;
    m->nr_vertices = 3;
    m->vertices = xcalloc(3, sizeof(struct pol_vertex));
    for (int i = 0; i < 3; i++) {
        glm_vec3_copy((float *)verts[i], m->vertices[i].pos);
        m->vertices[i].nr_weights = w_counts[i];
        if (w_counts[i] > 0) {
            m->vertices[i].weights = xcalloc(w_counts[i], sizeof(struct pol_bone_weight));
            memcpy(m->vertices[i].weights, weights[i], w_counts[i] * sizeof(struct pol_bone_weight));
        }
    }
    m->nr_uvs = 3;
    m->uvs = xcalloc(3, sizeof(vec2));
    m->nr_triangles = 1;
    m->triangles = xcalloc(1, sizeof(struct pol_triangle));
    for (int i = 0; i < 3; i++) {
        m->triangles[0].vert_index[i] = i;
        m->triangles[0].uv_index[i] = i;
        m->triangles[0].normals[i][2] = 1.0f;
    }
    return m;
}

struct pol *pol_parse(uint8_t *data, size_t size) {
    (void)data; (void)size;
    struct pol *p = xcalloc(1, sizeof(*p));
    p->version = 1;
    p->nr_materials = 1;
    p->materials = xcalloc(1, sizeof(struct pol_material_group));
    p->materials[0].m.name = xstrdup("mat0");
    p->materials[0].m.textures[COLOR_MAP] = xstrdup("tex0.png");
    p->materials[0].m.uv_tiling[0] = 1.0f;
    p->materials[0].m.uv_tiling[1] = 1.0f;

    // 3 bones (POL stores inverse-bind translation directly: inverse_bind = R * T(pos)):
    //   Bone 0 (id=10, parent=-1): bind pos=(0, 1, 0) -> pol pos=(0, -1, 0), rot=identity
    //   Bone 1 (id=20, parent=10): bind pos=(2, 1, 0) -> pol pos=(-2, -1, 0), rot=90deg around Z
    //   Bone 2 (id=30, parent=10): unused by any vertex -> bound_radius must stay -1.0f!
    p->nr_bones = 3;
    p->bones = xcalloc(3, sizeof(struct pol_bone));
    p->bones[0].name = xstrdup("root");
    p->bones[0].id = 10;
    p->bones[0].parent = -1;
    glm_vec3_copy((vec3){ 0.0f, -1.0f, 0.0f }, p->bones[0].pos);
    glm_quat_identity(p->bones[0].rotq);

    p->bones[1].name = xstrdup("arm");
    p->bones[1].id = 20;
    p->bones[1].parent = 10;
    glm_vec3_copy((vec3){ -2.0f, -1.0f, 0.0f }, p->bones[1].pos);
    glm_quatv(p->bones[1].rotq, glm_rad(90.0f), (vec3){ 0.0f, 0.0f, 1.0f });

    p->bones[2].name = xstrdup("unused");
    p->bones[2].id = 30;
    p->bones[2].parent = 10;
    glm_vec3_copy((vec3){ 0.0f, -5.0f, 0.0f }, p->bones[2].pos);
    glm_quat_identity(p->bones[2].rotq);

    p->nr_meshes = 3;
    p->meshes = xcalloc(3, sizeof(struct pol_mesh *));

    // Mesh 0: weighted vertices, edge_size=0.08f
    //   v0=(0,3,0) w={bone 10: 1.0} -> dist to bone0 (0,1,0) = 2.0
    //   v1=(5,1,0) w={bone 20: 0.6, bone 10: 0.4} -> dist to bone1 (2,1,0) = 3.0, dist to bone0 (0,1,0) = 5.0
    //   v2=(2,1,4) w={bone 20: 1.0} -> dist to bone1 (2,1,0) = 4.0
    vec3 m0v[3] = { { 0.0f, 3.0f, 0.0f }, { 5.0f, 1.0f, 0.0f }, { 2.0f, 1.0f, 4.0f } };
    uint32_t m0wc[3] = { 1, 2, 1 };
    struct pol_bone_weight m0w[3][2] = {
        { { 10, 1.0f }, { 0, 0.0f } },
        { { 20, 0.6f }, { 10, 0.4f } },
        { { 20, 1.0f }, { 0, 0.0f } },
    };
    p->meshes[0] = make_mesh("weighted", 0, 0.08f, m0v, m0wc, m0w);

    // Mesh 1: unweighted + partial invalid bone weight, edge_size=0.50f WITH MESH_NO_EDGE (ignored!)
    //   v0=(10,20,30) 0 weights -> expands unweighted_aabb with (10,20,30)
    //   v1=(12,22,32) 0 weights -> expands unweighted_aabb with (12,22,32)
    //   v2=(0,2,0) 0.5 on bone 10 (dist=1.0), 0.5 on invalid bone 999 -> expands unweighted_aabb with (0,0,0)!
    vec3 m1v[3] = { { 10.0f, 20.0f, 30.0f }, { 12.0f, 22.0f, 32.0f }, { 0.0f, 2.0f, 0.0f } };
    uint32_t m1wc[3] = { 0, 0, 2 };
    struct pol_bone_weight m1w[3][2] = {
        { { 0, 0.0f }, { 0, 0.0f } },
        { { 0, 0.0f }, { 0, 0.0f } },
        { { 10, 0.5f }, { 999, 0.5f } },
    };
    p->meshes[1] = make_mesh("unweighted_mix", MESH_NO_EDGE, 0.50f, m1v, m1wc, m1w);

    // Mesh 2: edge_size=0.15f (no MESH_NO_EDGE -> becomes max_outline_thickness = 0.15f)
    vec3 m2v[3] = { { -3.0f, -4.0f, -5.0f }, { 1.0f, 2.0f, 3.0f }, { 0.0f, 1.0f, 0.0f } };
    uint32_t m2wc[3] = { 1, 1, 1 };
    struct pol_bone_weight m2w[3][2] = {
        { { 10, 1.0f }, { 0, 0.0f } },
        { { 10, 1.0f }, { 0, 0.0f } },
        { { 10, 1.0f }, { 0, 0.0f } },
    };
    // Note: v0=(-3,-4,-5) to bone0 (0,1,0) is sqrt(9+25+25) = sqrt(59) = 7.6811457!
    p->meshes[2] = make_mesh("edge_mesh", 0, 0.15f, m2v, m2wc, m2w);

    return p;
}

struct pol_bone *pol_find_bone(struct pol *pol, uint32_t id) {
    for (uint32_t i = 0; i < pol->nr_bones; i++) {
        if (pol->bones[i].id == id)
            return &pol->bones[i];
    }
    return NULL;
}

void pol_compute_aabb(struct pol *pol, vec3 dest[2]) {
    glm_aabb_invalidate(dest);
    for (uint32_t i = 0; i < pol->nr_meshes; i++) {
        struct pol_mesh *m = pol->meshes[i];
        for (uint32_t j = 0; j < m->nr_vertices; j++) {
            glm_vec3_minv(dest[0], m->vertices[j].pos, dest[0]);
            glm_vec3_maxv(dest[1], m->vertices[j].pos, dest[1]);
        }
    }
}

void pol_free(struct pol *pol) {
    if (!pol) return;
    for (uint32_t i = 0; i < pol->nr_materials; i++) {
        free(pol->materials[i].m.name);
        for (int t = 0; t < MAX_TEXTURE_TYPE; t++)
            free(pol->materials[i].m.textures[t]);
    }
    free(pol->materials);
    for (uint32_t i = 0; i < pol->nr_meshes; i++) {
        struct pol_mesh *m = pol->meshes[i];
        free(m->name);
        for (uint32_t v = 0; v < m->nr_vertices; v++)
            free(m->vertices[v].weights);
        free(m->vertices);
        free(m->uvs);
        free(m->triangles);
        free(m);
    }
    free(pol->meshes);
    for (uint32_t i = 0; i < pol->nr_bones; i++)
        free(pol->bones[i].name);
    free(pol->bones);
    free(pol);
}

static bool feq(float a, float b) { return fabsf(a - b) < 1e-4f; }

int main(void) {
    struct archive fake_aar = { .ops = &fake_archive_ops };
    struct model *m = model_load(&fake_aar, "test/hero", RE_TAPIR_PLUGIN);
    assert(m != NULL);
    assert(m->nr_meshes == 3);
    assert(m->nr_bones == 3);

    // Exact per-mesh AABBs
    assert(feq(m->meshes[0].aabb[0][0], 0.0f) && feq(m->meshes[0].aabb[0][1], 1.0f) && feq(m->meshes[0].aabb[0][2], 0.0f));
    assert(feq(m->meshes[0].aabb[1][0], 5.0f) && feq(m->meshes[0].aabb[1][1], 3.0f) && feq(m->meshes[0].aabb[1][2], 4.0f));

    assert(feq(m->meshes[1].aabb[0][0], 0.0f) && feq(m->meshes[1].aabb[0][1], 2.0f) && feq(m->meshes[1].aabb[0][2], 0.0f));
    assert(feq(m->meshes[1].aabb[1][0], 12.0f) && feq(m->meshes[1].aabb[1][1], 22.0f) && feq(m->meshes[1].aabb[1][2], 32.0f));

    assert(feq(m->meshes[2].aabb[0][0], -3.0f) && feq(m->meshes[2].aabb[0][1], -4.0f) && feq(m->meshes[2].aabb[0][2], -5.0f));
    assert(feq(m->meshes[2].aabb[1][0], 1.0f) && feq(m->meshes[2].aabb[1][1], 2.0f) && feq(m->meshes[2].aabb[1][2], 3.0f));

    // Per-bone bind-space bound_radius:
    // bone 0 (0,1,0): max dist is mesh2 v0=(-3,-4,-5) -> sqrt(9 + 25 + 25) = sqrt(59)
    // bone 1 (2,1,0): max dist is mesh0 v2=(2,1,4) -> 4.0 (rotation preserves Euclidean norm!)
    // bone 2 (unused): must remain -1.0f!
    assert(feq(m->bones[0].bound_radius, sqrtf(59.0f)));
    assert(feq(m->bones[1].bound_radius, 4.0f));
    assert(m->bones[2].bound_radius == -1.0f);

    // Unweighted AABB: union of (10,20,30), (12,22,32), and (0,0,0) from partial invalid bone weight!
    assert(m->has_unweighted_vertices);
    assert(feq(m->unweighted_aabb[0][0], 0.0f) && feq(m->unweighted_aabb[0][1], 0.0f) && feq(m->unweighted_aabb[0][2], 0.0f));
    assert(feq(m->unweighted_aabb[1][0], 12.0f) && feq(m->unweighted_aabb[1][1], 22.0f) && feq(m->unweighted_aabb[1][2], 32.0f));

    // max_outline_thickness ignores MESH_NO_EDGE (0.50f) -> takes max(0.08f, 0.15f) = 0.15f!
    assert(feq(m->max_outline_thickness, 0.15f));

    // Snapshot all bounds before model_reset_gl() and verify bit-for-bit invariance!
    vec3 saved_mesh_aabb[3][2];
    for (int i = 0; i < 3; i++)
        memcpy(saved_mesh_aabb[i], m->meshes[i].aabb, sizeof(saved_mesh_aabb[i]));
    float saved_radii[3] = { m->bones[0].bound_radius, m->bones[1].bound_radius, m->bones[2].bound_radius };
    vec3 saved_unweighted[2];
    memcpy(saved_unweighted, m->unweighted_aabb, sizeof(saved_unweighted));
    bool saved_has_unw = m->has_unweighted_vertices;
    float saved_outline = m->max_outline_thickness;

    int uploads_before = g_buf_uploads;
    model_reset_gl(m, &fake_aar, RE_TAPIR_PLUGIN);
    assert(g_buf_uploads > uploads_before); // rebuilt vertex buffers

    for (int i = 0; i < 3; i++)
        assert(memcmp(saved_mesh_aabb[i], m->meshes[i].aabb, sizeof(saved_mesh_aabb[i])) == 0);
    for (int i = 0; i < 3; i++)
        assert(memcmp(&saved_radii[i], &m->bones[i].bound_radius, sizeof(float)) == 0);
    assert(memcmp(saved_unweighted, m->unweighted_aabb, sizeof(saved_unweighted)) == 0);
    assert(m->has_unweighted_vertices == saved_has_unw);
    assert(memcmp(&saved_outline, &m->max_outline_thickness, sizeof(float)) == 0);

    model_free(m);

    // Sphere mesh AABB must be [-1, 1]^3.
    struct model *sp = model_create_sphere(0xff, 0x80, 0x40, 0x20);
    assert(sp && sp->nr_meshes == 1);
    for (int a = 0; a < 3; a++) {
        assert(sp->meshes[0].aabb[0][a] == -1.0f);
        assert(sp->meshes[0].aabb[1][a] == 1.0f);
        assert(sp->aabb[0][a] == -1.0f);
        assert(sp->aabb[1][a] == 1.0f);
    }
    model_free(sp);

    puts("PASS_MODEL_BOUNDS");
    return 0;
}
"""
        out = _compile_and_run(harness, [ROOT / "src/3d/model.c", *LIBSYS4_CORE])
        self.assertIn("PASS_MODEL_BOUNDS", out)

    def test_lazy_bone_upload_anim_aabb_and_stale_bounding_sphere_fix(self):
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
#include "3d_internal.h"
#include "reign.h"
#include "gfx/gfx.h"
#include "sact.h"

// Mock GL texture calls with upload counters.
static GLuint g_next_tex = 100;
static int g_tex_image_calls = 0;
static int g_tex_subimage_calls = 0;
static int g_tex_delete_calls = 0;
static mat3x4 g_last_uploaded[MAX_BONES];
static int g_last_uploaded_bones = 0;

void glGenTextures(GLsizei n, GLuint *t) { for (GLsizei i = 0; i < n; i++) t[i] = g_next_tex++; }
void glActiveTexture(GLenum u) { (void)u; }
void glBindTexture(GLenum t, GLuint id) { (void)t; (void)id; }
void glTexParameteri(GLenum t, GLenum p, GLint v) { (void)t; (void)p; (void)v; }
void glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum tp, const void *p) {
    (void)t; (void)l; (void)ifmt; (void)w; (void)h; (void)b; (void)fmt; (void)tp; (void)p;
    g_tex_image_calls++;
}
void glTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum tp, const void *p) {
    (void)t; (void)l; (void)x; (void)y; (void)h; (void)fmt; (void)tp;
    g_tex_subimage_calls++;
    int nb = w / 3;
    if (nb > MAX_BONES) nb = MAX_BONES;
    if (p && nb > 0) {
        memcpy(g_last_uploaded, p, (size_t)nb * sizeof(mat3x4));
        g_last_uploaded_bones = nb;
    }
}
void glDeleteTextures(GLsizei n, const GLuint *t) { (void)n; (void)t; g_tex_delete_calls++; }

// Minimal stubs for symbols reachable from tested reign.c functions (unused functions GC'd).
void gfx_delete_texture(struct texture *t) { (void)t; }
struct model *model_load(struct archive *a, const char *p, enum RE_plugin_version v) { (void)a; (void)p; (void)v; return NULL; }
void model_free(struct model *m) { (void)m; }
struct model *model_create_sphere(int r, int g, int b, int a) {
    (void)r; (void)g; (void)b; (void)a;
    static struct model dummy_sphere;
    return &dummy_sphere;
}
struct pae *pae_load(struct archive *a, const char *p, enum RE_plugin_version v) { (void)a; (void)p; (void)v; return NULL; }
void pae_free(struct pae *p) { (void)p; }
void pae_calc_frame_range(struct pae *p, struct motion *m) { (void)p; (void)m; }
struct particle_effect *particle_effect_create(struct pae *p) { (void)p; return NULL; }
void particle_effect_free(struct particle_effect *e) { (void)e; }
void particle_effect_update(struct RE_instance *inst) { (void)inst; }
struct s3de *s3de_load(struct archive *a, const char *p) { (void)a; (void)p; return NULL; }
struct s3de_effect *s3de_effect_create(struct s3de *s, struct archive *a) { (void)s; (void)a; return NULL; }
void s3de_effect_free(struct s3de_effect *e) { (void)e; }
void s3de_effect_update(struct RE_instance *inst) { (void)inst; }
void s3de_calc_frame_range(struct s3de *s, struct motion *m) { (void)s; (void)m; }
void s3de_free(struct s3de *s) { (void)s; }
void mot_free(struct mot *m) { (void)m; }
void motion_free(struct motion *m) { free(m); }
void mpr_free(struct mpr *m) { (void)m; }
const char *RE_path_basename(const char *p) { return p; }
struct billboard_texture *RE_renderer_load_billboard_texture_by_path(struct RE_renderer *r, struct archive *a, const char *p) { (void)r; (void)a; (void)p; return NULL; }
bool lit_parse(uint8_t *d, size_t s, float *o) { (void)d; (void)s; (void)o; return false; }
int uncompress(unsigned char *dst, unsigned long *dst_len, const unsigned char *src, unsigned long src_len) {
    (void)dst; (void)dst_len; (void)src; (void)src_len; return -1;
}
void RE_renderer_free_height_detector(struct height_detector *hd) { (void)hd; }
void RE_renderer_free(struct RE_renderer *r) { (void)r; }
void RE_render(struct sact_sprite *sp) { (void)sp; }
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
struct RE_instance *RE_plugin_get_instance(struct RE_plugin *p, int i) {
    return (p && i >= 0 && i < p->nr_instances) ? p->instances[i] : NULL;
}

// Exact GLSL skinning formula from shaders/reign.v.glsl.
static void glsl_skin_vertex(const mat3x4 *bones, int nr_bones, const vec3 pos,
        const int idx[4], const float w[4], vec3 out) {
    mat3x4 accum;
    memset(accum, 0, sizeof(accum));
    float wsum = 0.0f;
    for (int i = 0; i < 4; i++) {
        if (idx[i] >= 0 && idx[i] < nr_bones && w[i] > 0.0f) {
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++)
                    accum[r][c] += bones[idx[i]][r][c] * w[i];
            wsum += w[i];
        }
    }
    if (wsum > 0.0f) {
        for (int r = 0; r < 3; r++)
            out[r] = accum[r][0] * pos[0] + accum[r][1] * pos[1] + accum[r][2] * pos[2] + accum[r][3];
    } else {
        glm_vec3_copy((float *)pos, out);
    }
}

static bool point_in_aabb(const vec3 p, vec3 aabb[2]) {
    const float eps = 1e-4f;
    return p[0] >= aabb[0][0] - eps && p[0] <= aabb[1][0] + eps
        && p[1] >= aabb[0][1] - eps && p[1] <= aabb[1][1] + eps
        && p[2] >= aabb[0][2] - eps && p[2] <= aabb[1][2] + eps;
}

static bool feq(float a, float b) { return fabsf(a - b) < 1e-4f; }

int main(void) {
    // Build a 3-bone model with known bind pose and bound_radius values.
    struct bone bones[3];
    memset(bones, 0, sizeof(bones));
    // Bone 0 (root): bind pos (0, 1, 0)
    bones[0].name = "root";
    bones[0].index = 0;
    bones[0].parent = -1;
    glm_translate_make(bones[0].inverse_bind_matrix, (vec3){ 0.0f, -1.0f, 0.0f });
    bones[0].bound_radius = 2.5f;

    // Bone 1 (child of 0): bind world pos (2, 1, 0), rot 90deg Z
    bones[1].name = "arm";
    bones[1].index = 1;
    bones[1].parent = 0;
    mat4 b1_bind;
    glm_translate_make(b1_bind, (vec3){ 2.0f, 1.0f, 0.0f });
    glm_rotate_z(b1_bind, glm_rad(90.0f), b1_bind);
    glm_mat4_inv(b1_bind, bones[1].inverse_bind_matrix);
    bones[1].bound_radius = 4.0f;

    // Bone 2 (child of 0, unused): bound_radius = -1.0f
    bones[2].name = "unused";
    bones[2].index = 2;
    bones[2].parent = 0;
    glm_mat4_identity(bones[2].inverse_bind_matrix);
    bones[2].bound_radius = -1.0f;

    struct model model;
    memset(&model, 0, sizeof(model));
    model.nr_bones = 3;
    model.bones = bones;
    glm_vec3_copy((vec3){ -1.0f, -2.0f, -3.0f }, model.unweighted_aabb[0]);
    glm_vec3_copy((vec3){  1.0f,  2.0f,  3.0f }, model.unweighted_aabb[1]);
    model.has_unweighted_vertices = true;

    // Build a 2-frame motion moving root to (5, 2, -1) with 45deg Y rot and arm to (3, 4, 0) with 60deg X rot.
    struct mot *mot = xcalloc(1, sizeof(struct mot) + 3 * sizeof(struct mot_bone *));
    mot->nr_frames = 2;
    mot->nr_bones = 3;
    for (int b = 0; b < 3; b++) {
        mot->motions[b] = xcalloc(1, sizeof(struct mot_bone) + 2 * sizeof(struct mot_frame));
        mot->motions[b]->id = b;
        glm_quat_identity(mot->motions[b]->frames[0].rotq);
        glm_quat_identity(mot->motions[b]->frames[1].rotq);
    }
    // Frame 0: bind-ish
    glm_vec3_copy((vec3){ 0.0f, 1.0f, 0.0f }, mot->motions[0]->frames[0].pos);
    glm_vec3_copy((vec3){ 2.0f, 0.0f, 0.0f }, mot->motions[1]->frames[0].pos);
    glm_vec3_copy((vec3){ 0.0f, 5.0f, 0.0f }, mot->motions[2]->frames[0].pos);
    // Frame 1: animated pose
    glm_vec3_copy((vec3){ 5.0f, 2.0f, -1.0f }, mot->motions[0]->frames[1].pos);
    glm_quatv(mot->motions[0]->frames[1].rotq, glm_rad(45.0f), (vec3){ 0.0f, 1.0f, 0.0f });
    glm_vec3_copy((vec3){ 3.0f, 4.0f, 0.0f }, mot->motions[1]->frames[1].pos);
    glm_quatv(mot->motions[1]->frames[1].rotq, glm_rad(60.0f), (vec3){ 1.0f, 0.0f, 0.0f });
    glm_vec3_copy((vec3){ 0.0f, 50.0f, 0.0f }, mot->motions[2]->frames[1].pos); // unused bone far away!

    struct RE_plugin plugin;
    memset(&plugin, 0, sizeof(plugin));
    plugin.version = RE_TAPIR_PLUGIN;

    struct RE_instance *inst = xcalloc_aligned(1, struct RE_instance);
    inst->plugin = &plugin;
    inst->type = RE_ITYPE_SKINNED;
    inst->draw = false; // HIDDEN / culled!
    inst->fps = 1.0f;
    inst->model = &model;
    glm_vec3_copy((vec3){ 1.0f, 2.0f, 3.0f }, inst->pos);
    glm_vec3_one(inst->scale);
    inst->local_transform_needs_update = true;
    inst->shadow_volume_bone_radius = 0.5f;
    inst->bone_transforms = xcalloc_aligned(3, mat3x4);
    inst->bone_transforms_texture = 777; // pretend texture already allocated

    struct motion *m = xcalloc(1, sizeof(*m));
    m->instance = inst;
    m->mot = mot;
    m->state = RE_MOTION_STATE_NOLOOP;
    m->frame_begin = 0.0f;
    m->frame_end = 1.0f;
    m->current_frame = 0.0f;
    inst->motion = m;

    struct RE_instance *inst_list[1] = { inst };
    plugin.instances = inst_list;
    plugin.nr_instances = 1;

    // 1. RE_build_model advances motion and sets bones_dirty WITHOUT any GL upload!
    assert(RE_build_model(&plugin, 1000));
    assert(feq(m->current_frame, 1.0f));
    assert(inst->bones_dirty == true);
    assert(g_tex_subimage_calls == 0);
    assert(g_tex_image_calls == 0);

    // 2. Hidden/culled script bone query triggers CPU-only sync (still 0 GL uploads!).
    vec3 world_pos;
    bool ok = RE_instance_trans_local_pos_to_world_pos_by_bone(inst, 0, (vec3){ 0.0f, 1.0f, 0.0f }, world_pos);
    assert(ok);
    assert(g_tex_subimage_calls == 0);
    assert(inst->bones_dirty == false);
    assert(inst->bone_texture_dirty == true);
    assert(inst->anim_aabb_valid == true);
    assert(inst->bone_origin_aabb_valid == true);

    // Verify exact animated world position: bone 0 maps bind origin (0,1,0) -> (5,2,-1) in model space,
    // plus inst->pos (1,2,3) -> (6, 4, 2)!
    assert(feq(world_pos[0], 6.0f) && feq(world_pos[1], 4.0f) && feq(world_pos[2], 2.0f));

    // Verify unused bone 2 (at y=50+2=52) did NOT bloat anim_aabb[1][1] (should stay well below 20)!
    assert(inst->anim_aabb[1][1] < 20.0f);

    // Verify conservative anim_aabb encloses GLSL-skinned vertices of ALL kinds:
    // (a) single-bone on bone 0 within radius 2.5 of (0,1,0)
    // (b) single-bone on bone 1 within radius 4.0 of (2,1,0)
    // (c) multi-bone convex blend (0.4 on bone 0 + 0.6 on bone 1)
    // (d) unweighted vertex inside unweighted_aabb [-1,1]x[-2,2]x[-3,3]
    // (e) partial invalid bone weight (0.5 on bone 1 + 0.5 on invalid bone -1; origin is in unweighted_aabb)
    struct { vec3 pos; int idx[4]; float w[4]; } samples[] = {
        { {  0.0f,  3.5f,  0.0f }, { 0, -1, -1, -1 }, { 1.0f, 0, 0, 0 } },
        { {  2.0f,  1.0f,  4.0f }, { 1, -1, -1, -1 }, { 1.0f, 0, 0, 0 } },
        { {  1.0f,  2.0f,  1.0f }, { 0,  1, -1, -1 }, { 0.4f, 0.6f, 0, 0 } },
        { { -1.0f,  2.0f, -3.0f }, { -1, -1, -1, -1 }, { 0, 0, 0, 0 } },
        { {  2.0f,  5.0f,  0.0f }, { 1, -1, -1, -1 }, { 0.5f, 0.5f, 0, 0 } },
    };
    for (size_t s = 0; s < sizeof(samples) / sizeof(samples[0]); s++) {
        vec3 skinned;
        glsl_skin_vertex(inst->bone_transforms, 3, samples[s].pos, samples[s].idx, samples[s].w, skinned);
        assert(point_in_aabb(skinned, inst->anim_aabb));
    }

    // 3. Lazy GPU upload: uploads ONCE, clears bone_texture_dirty, skips second call.
    RE_instance_upload_bones(inst);
    assert(g_tex_subimage_calls == 1);
    assert(g_last_uploaded_bones == 3);
    assert(inst->bone_texture_dirty == false);
    assert(memcmp(g_last_uploaded, inst->bone_transforms, 3 * sizeof(mat3x4)) == 0);

    RE_instance_upload_bones(inst);
    assert(g_tex_subimage_calls == 1); // no redundant upload!

    // Context loss simulation: bone_transforms_texture == 0 triggers recreation + upload.
    inst->bone_transforms_texture = 0;
    RE_instance_upload_bones(inst);
    assert(g_tex_image_calls == 1);
    assert(g_tex_subimage_calls == 2);
    assert(inst->bone_transforms_texture != 0);
    assert(inst->bone_texture_dirty == false);

    // 4. Stale bounding_sphere fix on idle moved/scaled model (bones_dirty == false).
    assert(RE_instance_set_debug_draw_shadow_volume(inst, true));
    assert(inst->shadow_volume_instance != NULL);
    glm_vec3_copy((vec3){ 10.0f, 20.0f, 30.0f }, inst->pos);
    glm_vec3_copy((vec3){ 2.0f, 3.0f, 2.0f }, inst->scale);
    inst->local_transform_needs_update = true;
    RE_instance_update_local_transform(inst);

    vec3 expected_center;
    glm_aabb_center(inst->bone_origin_aabb, expected_center);
    glm_mat4_mulv3(inst->local_transform, expected_center, 1.0f, expected_center);
    float expected_radius = glm_aabb_radius(inst->bone_origin_aabb) * 3.0f + inst->shadow_volume_bone_radius;
    assert(feq(inst->bounding_sphere[0], expected_center[0]));
    assert(feq(inst->bounding_sphere[1], expected_center[1]));
    assert(feq(inst->bounding_sphere[2], expected_center[2]));
    assert(feq(inst->bounding_sphere[3], expected_radius));
    // Debug shadow_volume_instance must also track the updated sphere!
    assert(feq(inst->shadow_volume_instance->pos[0], expected_center[0]));
    assert(feq(inst->shadow_volume_instance->scale[0], expected_radius));

    // 5. unload_instance (via RE_instance_load(inst, "")) resets all new fields cleanly.
    inst->culled_main = true;
    inst->culled_outline = true;
    inst->cull_world_aabb_valid = true;
    inst->bone_texture_dirty = true;
    assert(RE_instance_load(inst, ""));
    assert(!inst->bones_dirty);
    assert(!inst->bone_texture_dirty);
    assert(!inst->anim_aabb_valid);
    assert(!inst->bone_origin_aabb_valid);
    assert(!inst->cull_world_aabb_valid);
    assert(!inst->culled_main);
    assert(!inst->culled_outline);
    assert(inst->bounding_sphere[3] == 0.0f);
    assert(inst->bone_transforms == NULL);
    assert(inst->shadow_volume_instance == NULL);

    // Clean up test allocations for ASan leak check (m was freed by unload_instance -> motion_free).
    for (int b = 0; b < 3; b++) free(mot->motions[b]);
    free(mot);
    xfree_aligned(inst);

    puts("PASS_LAZY_BONES_AND_BOUNDS");
    return 0;
}
"""
        out = _compile_and_run(harness, [ROOT / "src/3d/reign.c", *LIBSYS4_CORE])
        self.assertIn("PASS_LAZY_BONES_AND_BOUNDS", out)

    def test_frustum_extraction_and_shadow_cam_planes_math(self):
        extract_fn = _extract_def("src/3d/renderer.c", "extract_frustum_planes")
        valid_fn = _extract_def("src/3d/renderer.c", "aabb_is_valid_finite")
        in_n_fn = _extract_def("src/3d/renderer.c", "aabb_in_frustum_n")
        in_fn = _extract_def("src/3d/renderer.c", "aabb_in_frustum")
        shadow_fn = _extract_def("src/3d/renderer.c", "build_shadow_cam_planes")

        harness = f"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <cglm/cglm.h>

{extract_fn}
{valid_fn}
{in_n_fn}
{in_fn}
{shadow_fn}

static uint32_t g_rng = 0x12345678u;
static float randf(float lo, float hi) {{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    float u = (float)(g_rng & 0x00ffffffu) / (float)0x01000000u;
    return lo + (hi - lo) * u;
}}

// Exact ray-convex-frustum intersection test for ray P + t*D (t >= 0).
static bool ray_hits_frustum(const vec3 P, const vec3 D, const float planes[6][4]) {{
    float tmin = 0.0f;
    float tmax = 1e30f;
    for (int i = 0; i < 6; i++) {{
        float num = planes[i][0] * P[0] + planes[i][1] * P[1] + planes[i][2] * P[2] + planes[i][3];
        float den = planes[i][0] * D[0] + planes[i][1] * D[1] + planes[i][2] * D[2];
        // Need num + t * den >= 0
        if (fabsf(den) < 1e-8f) {{
            if (num < -1e-5f)
                return false;
        }} else if (den > 0.0f) {{
            float t = -num / den;
            if (t > tmin) tmin = t;
        }} else {{
            float t = -num / den;
            if (t < tmax) tmax = t;
        }}
        if (tmin > tmax + 1e-5f)
            return false;
    }}
    return tmax >= 0.0f && tmin <= tmax + 1e-5f;
}}

int main(void) {{
    // 1. Perspective VP: cam at (0,0,10) looking at (0,0,0), fov=60, aspect=16/9, near=1, far=100.
    mat4 view, proj, vp;
    glm_lookat((vec3){{ 0.0f, 0.0f, 10.0f }}, (vec3){{ 0.0f, 0.0f, 0.0f }}, GLM_YUP, view);
    glm_perspective(glm_rad(60.0f), 16.0f / 9.0f, 1.0f, 100.0f, proj);
    glm_mat4_mul(proj, view, vp);

    float planes[6][4];
    assert(extract_frustum_planes(vp, planes));
    for (int i = 0; i < 6; i++) {{
        float len = sqrtf(planes[i][0]*planes[i][0] + planes[i][1]*planes[i][1] + planes[i][2]*planes[i][2]);
        assert(fabsf(len - 1.0f) < 1e-5f);
    }}

    // Inside, outside, straddling, and padded AABB tests.
    vec3 inside[2] = {{ {{ -1, -1, -1 }}, {{ 1, 1, 1 }} }};
    vec3 behind_cam[2] = {{ {{ -1, -1, 12 }}, {{ 1, 1, 14 }} }};
    vec3 beyond_far[2] = {{ {{ -1, -1, -95 }}, {{ 1, 1, -92 }} }};
    vec3 just_beyond_near[2] = {{ {{ -0.5f, -0.5f, 9.1f }}, {{ 0.5f, 0.5f, 9.5f }} }}; // near is z=9.0
    assert(aabb_in_frustum(inside, planes, 0.0f));
    assert(!aabb_in_frustum(behind_cam, planes, 0.0f));
    assert(!aabb_in_frustum(beyond_far, planes, 0.0f));
    assert(!aabb_in_frustum(just_beyond_near, planes, 0.0f));
    assert(!aabb_in_frustum(just_beyond_near, planes, 0.05f));
    assert(aabb_in_frustum(just_beyond_near, planes, 0.15f)); // distance to near plane is 0.10!

    // Negative scale transform stays valid & finite.
    mat4 neg_xform;
    glm_translate_make(neg_xform, (vec3){{ 0.0f, 0.0f, 0.0f }});
    glm_scale(neg_xform, (vec3){{ -2.0f, -3.0f, -1.0f }});
    vec3 neg_world[2];
    glm_aabb_transform(inside, neg_xform, neg_world);
    assert(aabb_is_valid_finite(neg_world));
    assert(aabb_in_frustum(neg_world, planes, 0.0f));

    // 2. Orthographic VP: exact box [-5, 5] x [-4, 4] x [-20, -2] in world space (view = identity).
    mat4 ortho;
    glm_ortho(-5.0f, 5.0f, -4.0f, 4.0f, 2.0f, 20.0f, ortho);
    float oplanes[6][4];
    assert(extract_frustum_planes(ortho, oplanes));
    vec3 o_in[2] = {{ {{ 4.5f, 3.5f, -19.5f }}, {{ 4.9f, 3.9f, -2.5f }} }};
    vec3 o_out[2] = {{ {{ 5.1f, 0.0f, -10.0f }}, {{ 6.0f, 1.0f, -9.0f }} }};
    assert(aabb_in_frustum(o_in, oplanes, 0.0f));
    assert(!aabb_in_frustum(o_out, oplanes, 0.0f));
    assert(aabb_in_frustum(o_out, oplanes, 0.2f));

    // 3. Fail-open tests: NaN VP, zero VP, inverted AABB, NaN AABB.
    mat4 nan_vp;
    glm_mat4_copy(vp, nan_vp);
    nan_vp[2][1] = NAN;
    assert(!extract_frustum_planes(nan_vp, planes));

    mat4 zero_vp;
    memset(zero_vp, 0, sizeof(zero_vp));
    float zplanes[6][4];
    assert(extract_frustum_planes(zero_vp, zplanes)); // degenerate planes zeroed = pass-through!
    assert(aabb_in_frustum(beyond_far, zplanes, 0.0f));

    assert(extract_frustum_planes(vp, planes)); // restore valid perspective planes
    vec3 inv_aabb[2] = {{ {{ 5, 5, 5 }}, {{ 1, 1, 1 }} }};
    vec3 nan_aabb[2] = {{ {{ NAN, 0, 0 }}, {{ 1, 1, 1 }} }};
    assert(aabb_in_frustum(inv_aabb, planes, 0.0f));
    assert(aabb_in_frustum(nan_aabb, planes, 0.0f));

    // 4. Conservative shadow-map camera-plane filtering proof!
    float sh_planes[6][4];
    assert(build_shadow_cam_planes(planes, (vec3){{ 0.0f, 0.0f, 0.0f }}, sh_planes) == 0);

    vec3 light_dirs[8] = {{
        {{  0.0f, -1.0f,  0.0f }},
        {{  0.0f,  1.0f,  0.0f }},
        {{  0.6f, -0.7f,  0.4f }},
        {{ -0.5f, -0.8f, -0.3f }},
        {{  0.0f,  0.0f, -1.0f }},
        {{  0.0f,  0.0f,  1.0f }},
        {{  1.0f,  0.0f,  0.0f }},
        {{ -0.8f,  0.2f, -0.5f }},
    }};

    int total_culled = 0;
    for (int d = 0; d < 8; d++) {{
        vec3 L;
        glm_vec3_normalize_to(light_dirs[d], L);
        int nr_sh = build_shadow_cam_planes(planes, L, sh_planes);
        assert(nr_sh >= 1 && nr_sh <= 5);
        int dir_culled = 0;
        for (int s = 0; s < 2500; s++) {{
            vec3 P = {{ randf(-120.0f, 120.0f), randf(-120.0f, 120.0f), randf(-150.0f, 80.0f) }};
            vec3 pt_aabb[2] = {{ {{ P[0], P[1], P[2] }}, {{ P[0], P[1], P[2] }} }};
            if (!aabb_in_frustum_n(pt_aabb, sh_planes, nr_sh, 0.0f)) {{
                // Mathematical theorem: a culled point can NEVER cast a shadow ray into the camera frustum!
                assert(!ray_hits_frustum(P, L, planes));
                dir_culled++;
            }}
        }}
        assert(dir_culled > 100);
        total_culled += dir_culled;
    }}
    assert(total_culled > 5000);

    printf("PASS_FRUSTUM_MATH culled=%d/20000\\n", total_culled);
    return 0;
}}
"""
        out = _compile_and_run(harness, [])
        self.assertIn("PASS_FRUSTUM_MATH", out)

    def test_particle_billboard_camera_cache_equivalence(self):
        calc_view_fn = _extract_def("src/3d/renderer.c", "RE_calc_view_matrix")
        harness = f"""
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
#include "3d_internal.h"
#include "reign.h"

// Count calls to RE_calc_view_matrix to prove cached path calls it 0 times per particle!
static int g_calc_view_calls = 0;

static void real_calc_view_matrix(struct RE_camera *camera, vec3 up, mat4 out)
{calc_view_fn[calc_view_fn.index('{'):]}

void RE_calc_view_matrix(struct RE_camera *camera, vec3 up, mat4 out) {{
    g_calc_view_calls++;
    real_calc_view_matrix(camera, up, out);
}}

// Unused stubs required if particle.c references them.
struct model *model_load(struct archive *a, const char *p, enum RE_plugin_version v) {{ (void)a; (void)p; (void)v; return NULL; }}
void model_free(struct model *m) {{ (void)m; }}
void model_reset_gl(struct model *m, struct archive *a, enum RE_plugin_version v) {{ (void)m; (void)a; (void)v; }}
struct archive_data *RE_get_aar_entry(struct archive *a, const char *d, const char *n, const char *e) {{ (void)a; (void)d; (void)n; (void)e; return NULL; }}
struct cg *cg_load_data(struct archive_data *d) {{ (void)d; return NULL; }}
void cg_free(struct cg *c) {{ (void)c; }}
void glGenTextures(GLsizei n, GLuint *t) {{ (void)n; (void)t; }}
void glBindTexture(GLenum t, GLuint id) {{ (void)t; (void)id; }}
void glTexImage2D(GLenum t, GLint l, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum tp, const void *p) {{
    (void)t; (void)l; (void)ifmt; (void)w; (void)h; (void)b; (void)fmt; (void)tp; (void)p;
}}
void glTexParameteri(GLenum t, GLenum p, GLint v) {{ (void)t; (void)p; (void)v; }}
void glGenerateMipmap(GLenum t) {{ (void)t; }}
void glDeleteTextures(GLsizei n, const GLuint *t) {{ (void)n; (void)t; }}
void glActiveTexture(GLenum t) {{ (void)t; }}
struct RE_instance *RE_plugin_get_instance(struct RE_plugin *p, int i) {{ (void)p; (void)i; return NULL; }}
bool RE_instance_trans_local_pos_to_world_pos_by_bone(struct RE_instance *i, int b, vec3 l, vec3 o) {{ (void)i; (void)b; (void)l; (void)o; return false; }}
int RE_instance_get_bone_index(struct RE_instance *i, const char *n) {{ (void)i; (void)n; return -1; }}
void RE_instance_update_local_transform(struct RE_instance *i) {{ (void)i; }}
void RE_camera_set_quake(struct RE_camera *c, float x, float y, float z, float p, float ya) {{ (void)c; (void)x; (void)y; (void)z; (void)p; (void)ya; }}
int audio_play_sound(int n) {{ (void)n; return 0; }}
float genrand_real1(void) {{ return 0.5f; }}

int main(void) {{
    struct RE_plugin plugin;
    memset(&plugin, 0, sizeof(plugin));

    struct RE_instance inst;
    memset(&inst, 0, sizeof(inst));
    inst.plugin = &plugin;

    struct pae_object pae_obj;
    memset(&pae_obj, 0, sizeof(pae_obj));
    pae_obj.type = PARTICLE_TYPE_BILLBOARD;
    pae_obj.move_type = PARTICLE_MOVE_LINEAR;
    pae_obj.size[0] = 1.5f;
    pae_obj.size[1] = 3.0f;
    glm_vec3_copy((vec3){{ 10.0f, 20.0f, 30.0f }}, pae_obj.rotation.begin);
    glm_vec3_copy((vec3){{ 45.0f, -35.0f, 90.0f }}, pae_obj.rotation.end);
    glm_vec3_copy((vec3){{ 0.5f, 1.0f, -0.5f }}, pae_obj.curve_length);
    pae_obj.offset_x = 0.25f;
    pae_obj.offset_y = -0.4f;

    struct particle_object po;
    memset(&po, 0, sizeof(po));
    po.pae_obj = &pae_obj;
    glm_vec3_copy((vec3){{ 1.0f, 2.0f, 3.0f }}, po.pos.begin);
    glm_vec3_copy((vec3){{ 4.0f, 7.0f, -2.0f }}, po.pos.end);
    glm_vec3_sub(po.pos.end, po.pos.begin, po.move_vec);
    glm_vec3_normalize(po.move_vec);
    glm_vec3_copy((vec3){{ 0.0f, 1.0f, 0.0f }}, po.move_ortho);

    struct particle_instance pi;
    memset(&pi, 0, sizeof(pi));
    pi.begin_frame = 0.0f;
    pi.end_frame = 20.0f;
    glm_vec3_copy((vec3){{ -1.0f, 0.5f, 2.0f }}, pi.random_offset.begin);
    glm_vec3_copy((vec3){{ 3.0f, -1.5f, -1.0f }}, pi.random_offset.end);
    pi.roll_angle = 0.7f;
    pi.pitch_angle = -0.3f;

    struct RE_camera cameras[3];
    memset(cameras, 0, sizeof(cameras));
    // Cam 0: normal camera with pitch/yaw/roll/quake
    glm_vec3_copy((vec3){{ 5.0f, 8.0f, 12.0f }}, cameras[0].pos);
    cameras[0].pitch = -22.5f;
    cameras[0].yaw = 37.0f;
    cameras[0].roll = 14.0f;
    cameras[0].quake_pitch = 2.5f;
    cameras[0].quake_yaw = -1.75f;
    // Cam 1: override active
    cameras[1].override_active = true;
    glm_vec3_copy((vec3){{ -10.0f, 3.0f, 25.0f }}, cameras[1].override_pos);
    cameras[1].override_pitch = 18.0f;
    cameras[1].override_yaw = -115.0f;
    cameras[1].override_roll = 5.0f;
    // Cam 2: steep downward pitch
    glm_vec3_copy((vec3){{ 0.0f, 30.0f, 0.0f }}, cameras[2].pos);
    cameras[2].pitch = -78.0f;
    cameras[2].yaw = 180.0f;

    enum particle_up_vector_type up_modes[3] = {{
        PARTICLE_UP_VECTOR_Y_AXIS,
        PARTICLE_UP_VECTOR_OBJECT_MOVE,
        PARTICLE_UP_VECTOR_INSTANCE_MOVE,
    }};

    float max_err = 0.0f;
    int total_cached_evals = 0;
    for (int c = 0; c < 3; c++) {{
        plugin.camera = cameras[c];
        struct particle_billboard_camera cache;
        g_calc_view_calls = 0;
        particle_billboard_camera_init(&plugin.camera, &cache);
        assert(g_calc_view_calls == 0);

        for (int u = 0; u < 3; u++) {{
            pae_obj.up_vector_type = up_modes[u];
            for (int f = 1; f < 20; f += 2) {{
                mat4 m_cached, m_ref;
                g_calc_view_calls = 0;
                particle_object_calc_local_transform_cached(&inst, &po, &pi, (float)f, &cache, m_cached);
                assert(g_calc_view_calls == 0);
                total_cached_evals++;

                particle_object_calc_local_transform(&inst, &po, &pi, (float)f, m_ref);
                assert(g_calc_view_calls == 1);

                for (int col = 0; col < 4; col++) {{
                    for (int row = 0; row < 4; row++) {{
                        float err = fabsf(m_cached[col][row] - m_ref[col][row]);
                        if (err > max_err) max_err = err;
                        assert(err < 1e-5f);
                    }}
                }}
            }}
        }}
    }}

    printf("PASS_PARTICLE_CAM_CACHE evals=%d max_err=%g\\n", total_cached_evals, max_err);
    return 0;
}}
"""
        out = _compile_and_run(harness, [ROOT / "src/3d/particle.c", *LIBSYS4_CORE])
        self.assertIn("PASS_PARTICLE_CAM_CACHE", out)

    def test_alignment_and_static_invariants(self):
        # Compile WITHOUT CGLM_ALL_UNALIGNED to verify struct RE_renderer has no 16-byte over-alignment!
        harness = r"""
#include <assert.h>
#include <stdalign.h>
#include <stddef.h>
#include <stdio.h>
#include <cglm/cglm.h>
#include "3d_internal.h"

int main(void) {
    assert(sizeof(struct particle_batch_vertex) == 48);
    assert(offsetof(struct particle_batch_vertex, pos) == 0);
    assert(offsetof(struct particle_batch_vertex, normal) == 12);
    assert(offsetof(struct particle_batch_vertex, uv) == 24);
    assert(offsetof(struct particle_batch_vertex, color) == 32);
    assert(alignof(struct RE_renderer) <= alignof(void *));
    assert(PARTICLE_BATCH_VBO_QUADS == 4096);
    assert(PARTICLE_BATCH_MAX_QUADS == 1024);
    printf("PASS_ALIGNMENT alignof_RE_renderer=%zu sizeof_pbv=%zu\n",
           alignof(struct RE_renderer), sizeof(struct particle_batch_vertex));
    return 0;
}
"""
        out = _compile_and_run(harness, [])
        self.assertIn("PASS_ALIGNMENT", out)

        rend3d = (ROOT / "src/3d/renderer.c").read_text(encoding="utf-8")
        self.assertGreaterEqual(rend3d.count("glm_mat4_pick3"), 4)
        self.assertIn("static struct s3de_obj_sort_key *s3de_sort_keys = NULL;", rend3d)
        self.assertIn("static int s3de_sort_keys_cap = 0;", rend3d)
        self.assertIn("free(s3de_sort_keys);", rend3d)
        self.assertIn(
            "static void render_s3de_effect(struct RE_instance *inst, struct RE_renderer *r, mat4 view_mat, enum draw_phase phase)",
            rend3d,
        )


if __name__ == "__main__":
    unittest.main()
