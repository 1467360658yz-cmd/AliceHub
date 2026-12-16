#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "gfx/gl.h"

static int r3d_draw_arrays_calls;
static int r3d_draw_elements_calls;
static int r3d_draw_elements_indices;
static int r3d_buffer_data_orphans;
static int r3d_bone_upload_calls;

static void r3d_reset_counters(void)
{
    r3d_draw_arrays_calls = 0;
    r3d_draw_elements_calls = 0;
    r3d_draw_elements_indices = 0;
    r3d_buffer_data_orphans = 0;
    r3d_bone_upload_calls = 0;
}

static void r3d_counted_glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    r3d_draw_arrays_calls++;
    glDrawArrays(mode, first, count);
}

static void r3d_counted_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    r3d_draw_elements_calls++;
    r3d_draw_elements_indices += count;
    glDrawElements(mode, count, type, indices);
}

static void r3d_counted_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    if (target == GL_ARRAY_BUFFER && data == NULL && usage == GL_STREAM_DRAW)
        r3d_buffer_data_orphans++;
    glBufferData(target, size, data, usage);
}

#define glDrawArrays r3d_counted_glDrawArrays
#define glDrawElements r3d_counted_glDrawElements
#define glBufferData r3d_counted_glBufferData
#include "../../../src/3d/renderer.c"
#undef glDrawArrays
#undef glDrawElements
#undef glBufferData

enum RE_plugin_version re_plugin_version;

static uint8_t test_bb_pixels[16] = {
    255, 0, 0, 255,   255, 0, 0, 255,
    255, 0, 0, 255,   255, 0, 0, 255,
};
static struct cg test_bb_cg = {
    .metrics = { .w = 2, .h = 2, .has_alpha = true },
    .pixels = test_bb_pixels,
};

struct cg *asset_cg_load(int no)
{
    return no == 77 ? &test_bb_cg : NULL;
}

GLuint test_load_3d_shader(const char *vertex, const char *fragment, int engine)
{
    re_plugin_version = engine;
    return load_shader(vertex, fragment, (enum RE_plugin_version)engine);
}

int test_bone_texture_unit(void)
{
    return BONE_TEXTURE_UNIT;
}

static void test_init_identity_bones(mat3x4 *bones, int count)
{
    static const mat3x4 identity = {
        { 1.0f, 0.0f, 0.0f, 0.0f },
        { 0.0f, 1.0f, 0.0f, 0.0f },
        { 0.0f, 0.0f, 1.0f, 0.0f },
    };
    for (int i = 0; i < count; i++)
        memcpy(bones[i], identity, sizeof(mat3x4));
}

static GLuint test_create_bone_texture_from_array(const mat3x4 *bones, int nr_bones)
{
    // Mirrors init_instance_bone_texture() in reign.c.
    mat3x4 init_data[MAX_BONES];
    test_init_identity_bones(init_data, MAX_BONES);
    if (bones && nr_bones > 0) {
        int n = nr_bones > MAX_BONES ? MAX_BONES : nr_bones;
        memcpy(init_data, bones, (size_t)n * sizeof(mat3x4));
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, MAX_BONES * 3, 1, 0, GL_RGBA, GL_FLOAT, init_data);
    glBindTexture(GL_TEXTURE_2D, 0);
    return glGetError() == GL_NO_ERROR ? tex : 0;
}

GLuint test_create_bone_texture(void)
{
    GLuint tex = test_create_bone_texture_from_array(NULL, 0);
    if (!tex)
        return 0;
    float bone[12] = { 1, 0, 0, 0.5f,  0, 1, 0, 0,  0, 0, 1, 0 };
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, (MAX_BONES - 1) * 3, 0, 3, 1, GL_RGBA, GL_FLOAT, bone);
    glBindTexture(GL_TEXTURE_2D, 0);
    return glGetError() == GL_NO_ERROR ? tex : 0;
}

static void make_quad_mesh(struct mesh *m, float x0, float x1, float z0, float z1, float y,
                           bool indexed, bool reverse_winding, uint32_t flags, bool hidden)
{
    memset(m, 0, sizeof(*m));
    m->flags = flags;
    m->hidden = hidden;
    glGenVertexArrays(1, &m->vao);
    glBindVertexArray(m->vao);
    glGenBuffers(1, &m->attr_buffer);
    glBindBuffer(GL_ARRAY_BUFFER, m->attr_buffer);

    if (indexed) {
        const GLfloat verts[4 * 3] = {
            x0, y, z0,
            x1, y, z0,
            x1, y, z1,
            x0, y, z1,
        };
        const GLushort idx_ccw[6] = { 0, 1, 2, 0, 2, 3 };
        const GLushort idx_cw[6]  = { 0, 2, 1, 0, 3, 2 };
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STATIC_DRAW);
        glEnableVertexAttribArray(VATTR_POS);
        glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(GLfloat), (const void *)0);
        glGenBuffers(1, &m->index_buffer);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->index_buffer);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx_ccw), reverse_winding ? idx_cw : idx_ccw, GL_STATIC_DRAW);
        m->nr_vertices = 4;
        m->nr_indices = 6;
    } else {
        const GLfloat verts_ccw[6 * 3] = {
            x0, y, z0,  x1, y, z0,  x1, y, z1,
            x0, y, z0,  x1, y, z1,  x0, y, z1,
        };
        const GLfloat verts_cw[6 * 3] = {
            x0, y, z0,  x1, y, z1,  x1, y, z0,
            x0, y, z0,  x0, y, z1,  x1, y, z1,
        };
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts_ccw), reverse_winding ? verts_cw : verts_ccw, GL_STATIC_DRAW);
        glEnableVertexAttribArray(VATTR_POS);
        glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(GLfloat), (const void *)0);
        m->nr_vertices = 6;
        m->nr_indices = 0;
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void free_quad_mesh(struct mesh *m)
{
    glDeleteVertexArrays(1, &m->vao);
    glDeleteBuffers(1, &m->attr_buffer);
    if (m->index_buffer)
        glDeleteBuffers(1, &m->index_buffer);
}

void test_height_detector_gles3(void)
{
    struct RE_renderer *r = RE_renderer_new(RE_SEAL_PLUGIN);
    RE_renderer_set_viewport_size(r, 64, 64);

    struct mesh meshes[4];
    // Mesh 0: indexed ground plane at y = 3.5 across [-10, 10] x [-10, 10]
    make_quad_mesh(&meshes[0], -10.0f, 10.0f, -10.0f, 10.0f, 3.5f, true, false, 0, false);
    // Mesh 1: non-indexed elevated platform at y = 7.0 across [0, 8] x [0, 8] with reversed winding
    make_quad_mesh(&meshes[1], 0.0f, 8.0f, 0.0f, 8.0f, 7.0f, false, true, 0, false);
    // Mesh 2: MESH_NO_HEIGHT_DETECTION roof at y = 9.0 across [-8, -2] x [-8, -2] (must be skipped)
    make_quad_mesh(&meshes[2], -8.0f, -2.0f, -8.0f, -2.0f, 9.0f, false, false, MESH_NO_HEIGHT_DETECTION, false);
    // Mesh 3: hidden roof at y = 9.5 across [-8, -2] x [2, 8] (must be skipped)
    make_quad_mesh(&meshes[3], -8.0f, -2.0f, 2.0f, 8.0f, 9.5f, true, false, 0, true);

    struct model model = {
        .nr_meshes = 4,
        .meshes = meshes,
        .aabb = { { -10.0f, 0.0f, -10.0f }, { 10.0f, 10.0f, 10.0f } },
    };

    // Set up distinct GL_DRAW_FRAMEBUFFER and GL_READ_FRAMEBUFFER plus hostile GL state.
    GLint saved_draw_fbo = 0, saved_read_fbo = 0, saved_vp[4], saved_scissor_box[4];
    GLboolean saved_blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &saved_draw_fbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &saved_read_fbo);
    glGetIntegerv(GL_VIEWPORT, saved_vp);
    glGetIntegerv(GL_SCISSOR_BOX, saved_scissor_box);

    GLuint draw_fbo = 0, read_fbo = 0;
    glGenFramebuffers(1, &draw_fbo);
    glGenFramebuffers(1, &read_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, draw_fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, read_fbo);
    glViewport(3, 5, 17, 19);
    glEnable(GL_SCISSOR_TEST);
    glScissor(0, 0, 1, 1);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT_AND_BACK);
    glEnable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_GREATER);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glActiveTexture(GL_TEXTURE2);
    assert(glGetError() == GL_NO_ERROR);

    struct height_detector *hd = RE_renderer_create_height_detector(r, &model);
    assert(hd != NULL);
    assert(glGetError() == GL_NO_ERROR);

    // Verify both FBO bindings and all hostile GL states were preserved.
    GLint got_draw_fbo = 0, got_read_fbo = 0, got_vp[4], got_active = 0, got_dfunc = 0;
    GLboolean got_dmask = GL_TRUE, got_cmask[4] = { GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE };
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &got_draw_fbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &got_read_fbo);
    glGetIntegerv(GL_VIEWPORT, got_vp);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &got_active);
    glGetIntegerv(GL_DEPTH_FUNC, &got_dfunc);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &got_dmask);
    glGetBooleanv(GL_COLOR_WRITEMASK, got_cmask);
    assert(got_draw_fbo == (GLint)draw_fbo);
    assert(got_read_fbo == (GLint)read_fbo);
    assert(got_vp[0] == 3 && got_vp[1] == 5 && got_vp[2] == 17 && got_vp[3] == 19);
    assert(got_active == GL_TEXTURE2);
    assert(glIsEnabled(GL_SCISSOR_TEST));
    assert(glIsEnabled(GL_CULL_FACE));
    assert(glIsEnabled(GL_BLEND));
    assert(!glIsEnabled(GL_DEPTH_TEST));
    assert(got_dmask == GL_FALSE);
    assert(got_dfunc == GL_GREATER);
    assert(!got_cmask[0] && !got_cmask[1] && !got_cmask[2] && !got_cmask[3]);

    // Restore normal GL state before cleaning up test FBOs.
    glDisable(GL_SCISSOR_TEST);
    glScissor(saved_scissor_box[0], saved_scissor_box[1], saved_scissor_box[2], saved_scissor_box[3]);
    glCullFace(GL_BACK);
    glDisable(GL_CULL_FACE);
    if (saved_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)saved_draw_fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)saved_read_fbo);
    glViewport(saved_vp[0], saved_vp[1], saved_vp[2], saved_vp[3]);
    glDeleteFramebuffers(1, &draw_fbo);
    glDeleteFramebuffers(1, &read_fbo);

    // Verify accurate height readbacks and mesh filtering.
    float y = 0.0f;
    assert(RE_renderer_detect_height(hd, -5.0f, -5.0f, &y));
    assert(fabsf(y - 3.5f) < 0.05f);  // MESH_NO_HEIGHT_DETECTION at y=9.0 was skipped
    assert(RE_renderer_detect_height(hd, -5.0f, 5.0f, &y));
    assert(fabsf(y - 3.5f) < 0.05f);  // hidden mesh at y=9.5 was skipped
    assert(RE_renderer_detect_height(hd, 4.0f, 4.0f, &y));
    assert(fabsf(y - 7.0f) < 0.05f);  // elevated platform at y=7.0 won depth test
    assert(!RE_renderer_detect_height(hd, 25.0f, 25.0f, &y));

    RE_renderer_free_height_detector(hd);
    for (int i = 0; i < 4; i++)
        free_quad_mesh(&meshes[i]);
    RE_renderer_free(r);
    assert(glGetError() == GL_NO_ERROR);
}

struct skinned_test_vertex {
    GLfloat pos[3];
    GLfloat normal[3];
    GLfloat uv[2];
    GLint bone_idx[4];
    GLfloat bone_wt[4];
};

static void draw_skinned_quad(GLuint prog, GLuint bone_tex, const mat4 local_mat,
                              const struct skinned_test_vertex *verts, int nr_verts)
{
    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)nr_verts * sizeof(*verts)), verts, GL_STATIC_DRAW);

    glEnableVertexAttribArray(VATTR_POS);
    glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, sizeof(*verts), (const void *)offsetof(struct skinned_test_vertex, pos));
    glEnableVertexAttribArray(VATTR_NORMAL);
    glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, sizeof(*verts), (const void *)offsetof(struct skinned_test_vertex, normal));
    glEnableVertexAttribArray(VATTR_UV);
    glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, sizeof(*verts), (const void *)offsetof(struct skinned_test_vertex, uv));
    glEnableVertexAttribArray(VATTR_BONE_INDEX);
    glVertexAttribIPointer(VATTR_BONE_INDEX, 4, GL_INT, sizeof(*verts), (const void *)offsetof(struct skinned_test_vertex, bone_idx));
    glEnableVertexAttribArray(VATTR_BONE_WEIGHT);
    glVertexAttribPointer(VATTR_BONE_WEIGHT, 4, GL_FLOAT, GL_FALSE, sizeof(*verts), (const void *)offsetof(struct skinned_test_vertex, bone_wt));

    mat3 normal_mat;
    glm_mat4_pick3((vec4 *)local_mat, normal_mat);
    glUniformMatrix4fv(glGetUniformLocation(prog, "local_transform"), 1, GL_FALSE, local_mat[0]);
    glUniformMatrix3fv(glGetUniformLocation(prog, "normal_transform"), 1, GL_FALSE, normal_mat[0]);
    glUniform1i(glGetUniformLocation(prog, "has_bones"), GL_TRUE);
    bind_bone_texture(bone_tex);

    glDrawArrays(GL_TRIANGLES, 0, nr_verts);

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDeleteVertexArrays(1, &vao);
    glDeleteBuffers(1, &vbo);
}

static GLuint create_white_1x1_texture(void)
{
    static const uint8_t white[4] = { 255, 255, 255, 255 };
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

static void setup_reign_normal_test_program(GLuint prog, GLuint white_tex)
{
    mat4 ident = GLM_MAT4_IDENTITY_INIT;
    glUseProgram(prog);
    reset_default_vertex_attribs();
    glUniformMatrix4fv(glGetUniformLocation(prog, "view_transform"), 1, GL_FALSE, ident[0]);
    glUniformMatrix4fv(glGetUniformLocation(prog, "proj_transform"), 1, GL_FALSE, ident[0]);
    glUniformMatrix4fv(glGetUniformLocation(prog, "shadow_transform"), 1, GL_FALSE, ident[0]);
    glUniform3f(glGetUniformLocation(prog, "camera_pos"), 0.0f, 0.0f, 2.0f);
    glUniform4f(glGetUniformLocation(prog, "uv_tiling"), 1.0f, 1.0f, 1.0f, 1.0f);
    glUniform1i(glGetUniformLocation(prog, "use_normal_map"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "use_blend_texture"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "use_vertex_color"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "use_specular_map"), GL_FALSE);
    glUniform1f(glGetUniformLocation(prog, "alpha_mod"), 1.0f);
    glUniform3f(glGetUniformLocation(prog, "global_ambient"), 0.0f, 0.0f, 0.0f);
    glUniform3f(glGetUniformLocation(prog, "instance_ambient"), 0.0f, 0.0f, 0.0f);
    glUniform3f(glGetUniformLocation(prog, "diffuse_mod"), 1.0f, 1.0f, 1.0f);
    glUniform1i(glGetUniformLocation(prog, "diffuse_type"), DIFFUSE_NORMAL);
    glUniform1f(glGetUniformLocation(prog, "shadow_darkness"), 0.0f);
    glUniform1i(glGetUniformLocation(prog, "alpha_mode"), ALPHA_BLEND);
    glUniform1i(glGetUniformLocation(prog, "fog_type"), 0);
    glUniform1f(glGetUniformLocation(prog, "rim_exponent"), 0.0f);
    glUniform3f(glGetUniformLocation(prog, "rim_color"), 0.0f, 0.0f, 0.0f);
    glUniform3f(glGetUniformLocation(prog, "specular_color"), 0.0f, 0.0f, 0.0f);
    glUniform1f(glGetUniformLocation(prog, "specular_shininess"), 0.0f);

    // Light 0: -dir = +Y => diffuse (GREEN) for +Y normal, globe_diffuse (RED) for -Y normal.
    glUniform3f(glGetUniformLocation(prog, "dir_lights[0].dir"), 0.0f, -1.0f, 0.0f);
    glUniform3f(glGetUniformLocation(prog, "dir_lights[0].diffuse"), 0.0f, 1.0f, 0.0f);
    glUniform3f(glGetUniformLocation(prog, "dir_lights[0].globe_diffuse"), 1.0f, 0.0f, 0.0f);
    for (int i = 1; i < NR_DIR_LIGHTS; i++) {
        char buf[64];
        snprintf(buf, sizeof(buf), "dir_lights[%d].dir", i);
        glUniform3f(glGetUniformLocation(prog, buf), 0.0f, 0.0f, 0.0f);
        snprintf(buf, sizeof(buf), "dir_lights[%d].diffuse", i);
        glUniform3f(glGetUniformLocation(prog, buf), 0.0f, 0.0f, 0.0f);
        snprintf(buf, sizeof(buf), "dir_lights[%d].globe_diffuse", i);
        glUniform3f(glGetUniformLocation(prog, buf), 0.0f, 0.0f, 0.0f);
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, white_tex);
    glUniform1i(glGetUniformLocation(prog, "tex"), 0);
}

static void fill_quad_verts(struct skinned_test_vertex out[6], float x0, float x1, float y0, float y1,
                            const float nrm[3], const int bidx[4], const float bwt[4])
{
    const float coords[6][2] = {
        { x0, y0 }, { x1, y0 }, { x1, y1 },
        { x0, y0 }, { x1, y1 }, { x0, y1 },
    };
    for (int i = 0; i < 6; i++) {
        out[i].pos[0] = coords[i][0];
        out[i].pos[1] = coords[i][1];
        out[i].pos[2] = 0.0f;
        memcpy(out[i].normal, nrm, 3 * sizeof(float));
        out[i].uv[0] = out[i].uv[1] = 0.5f;
        memcpy(out[i].bone_idx, bidx, 4 * sizeof(int));
        memcpy(out[i].bone_wt, bwt, 4 * sizeof(float));
    }
}

void test_skinned_shader_normals_and_unweighted(void)
{
    GLint orig_draw_fbo = 0, orig_read_fbo = 0, orig_vp[4];
    GLboolean orig_depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean orig_cull = glIsEnabled(GL_CULL_FACE);
    GLboolean orig_blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &orig_draw_fbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &orig_read_fbo);
    glGetIntegerv(GL_VIEWPORT, orig_vp);

    GLuint fbo = 0, rt = 0;
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &rt);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, rt);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glViewport(0, 0, 32, 32);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // Bone 0 = R_z(+90 deg) stored row-major:
    //   col-major maps (+1,0,0) -> (0,+1,0) and (0,+1,0) -> (-1,0,0).
    //   row 0 = (0, -1, 0, 0), row 1 = (1, 0, 0, 0), row 2 = (0, 0, 1, 0).
    mat3x4 bones[1] = {{
        { 0.0f, -1.0f, 0.0f, 0.0f },
        { 1.0f,  0.0f, 0.0f, 0.0f },
        { 0.0f,  0.0f, 1.0f, 0.0f },
    }};
    GLuint bone_tex = test_create_bone_texture_from_array(bones, 1);
    assert(bone_tex != 0);
    GLuint white_tex = create_white_1x1_texture();
    GLuint prog = load_shader("shaders/reign.v.glsl", "shaders/reign.f.glsl", RE_REIGN_PLUGIN);
    setup_reign_normal_test_program(prog, white_tex);

    // Quad A (left, x in [-0.75, -0.25], y in [-0.25, 0.25]): weighted to bone 0 (R_z +90 deg),
    // input normal = +X => rotated normal MUST be +Y => GREEN (0, 255, 0), NOT RED (255, 0, 0).
    struct skinned_test_vertex q_rot[6];
    const float nrm_x[3] = { 1.0f, 0.0f, 0.0f };
    const int idx0[4] = { 0, -1, -1, -1 };
    const float wt1[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    fill_quad_verts(q_rot, -0.25f, 0.25f, -0.25f, 0.25f, nrm_x, idx0, wt1);
    mat4 left_mat = GLM_MAT4_IDENTITY_INIT;
    glm_translate(left_mat, (vec3){ -0.5f, 0.0f, 0.0f });
    draw_skinned_quad(prog, bone_tex, left_mat, q_rot, 6);

    // Quad B (right, x in [0.25, 0.75], y in [-0.25, 0.25]): unweighted (weight = 0),
    // must NOT collapse to (0, 0, 0) and must render GREEN (0, 255, 0).
    struct skinned_test_vertex q_unw[6];
    const float nrm_y[3] = { 0.0f, 1.0f, 0.0f };
    const float wt0[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    fill_quad_verts(q_unw, 0.25f, 0.75f, -0.25f, 0.25f, nrm_y, idx0, wt0);
    mat4 ident = GLM_MAT4_IDENTITY_INIT;
    draw_skinned_quad(prog, bone_tex, ident, q_unw, 6);

    // Quad C (top center, x in [-0.25, 0.25], y in [0.35, 0.85]): out-of-bounds bone index,
    // must be safely ignored and render GREEN (0, 255, 0) with 0 GL errors.
    struct skinned_test_vertex q_oob[6];
    const int idx_oob[4] = { 999, -1, -1, -1 };
    fill_quad_verts(q_oob, -0.25f, 0.25f, 0.35f, 0.85f, nrm_y, idx_oob, wt1);
    draw_skinned_quad(prog, bone_tex, ident, q_oob, 6);

    unsigned char px[32 * 32 * 4];
    glReadPixels(0, 0, 32, 32, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert(glGetError() == GL_NO_ERROR);

    // Sample center of Quad A: ndc (-0.5, 0.0) -> pixel (8, 16)
    unsigned char *pa = &px[(16 * 32 + 8) * 4];
    assert(pa[0] <= 2 && pa[1] >= 253 && pa[2] <= 2);

    // Sample center of Quad B: ndc (+0.5, 0.0) -> pixel (24, 16)
    unsigned char *pb = &px[(16 * 32 + 24) * 4];
    assert(pb[0] <= 2 && pb[1] >= 253 && pb[2] <= 2);

    // Sample center of Quad C: ndc (0.0, +0.6) -> pixel (16, 25)
    unsigned char *pc = &px[(25 * 32 + 16) * 4];
    assert(pc[0] <= 2 && pc[1] >= 253 && pc[2] <= 2);

    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteProgram(prog);
    glDeleteTextures(1, &bone_tex);
    glDeleteTextures(1, &white_tex);
    if (orig_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (orig_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (orig_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)orig_draw_fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)orig_read_fbo);
    glViewport(orig_vp[0], orig_vp[1], orig_vp[2], orig_vp[3]);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &rt);
    assert(glGetError() == GL_NO_ERROR);
}

struct bone_reset_fixture {
    mat3x4 bone_transforms[1];
    GLuint bone_tex;
    bool bones_dirty;
    int reset_count;
};

static void bone_reset_fixture_cb(void *user)
{
    // Mirrors reset_instance_gl() in reign.c: recreate GL texture and re-upload CPU bones.
    struct bone_reset_fixture *f = user;
    f->bone_tex = test_create_bone_texture_from_array(f->bone_transforms, 1);
    f->bones_dirty = true;
    f->reset_count++;
}

static void render_and_assert_skinned_identity(GLuint bone_tex)
{
    GLint orig_draw_fbo = 0, orig_read_fbo = 0, orig_vp[4];
    GLboolean orig_depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean orig_cull = glIsEnabled(GL_CULL_FACE);
    GLboolean orig_blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &orig_draw_fbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &orig_read_fbo);
    glGetIntegerv(GL_VIEWPORT, orig_vp);

    GLuint fbo = 0, rt = 0;
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &rt);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, rt);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
    glViewport(0, 0, 16, 16);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    GLuint white_tex = create_white_1x1_texture();
    GLuint prog = load_shader("shaders/reign.v.glsl", "shaders/reign.f.glsl", RE_REIGN_PLUGIN);
    setup_reign_normal_test_program(prog, white_tex);

    struct skinned_test_vertex q[6];
    const float nrm_y[3] = { 0.0f, 1.0f, 0.0f };
    const int idx0[4] = { 0, -1, -1, -1 };
    const float wt1[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
    fill_quad_verts(q, -0.5f, 0.5f, -0.5f, 0.5f, nrm_y, idx0, wt1);
    mat4 ident = GLM_MAT4_IDENTITY_INIT;
    draw_skinned_quad(prog, bone_tex, ident, q, 6);

    unsigned char px[16 * 16 * 4];
    glReadPixels(0, 0, 16, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert(glGetError() == GL_NO_ERROR);

    unsigned char *center = &px[(8 * 16 + 8) * 4];
    assert(center[0] <= 2 && center[1] >= 253 && center[2] <= 2);

    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteProgram(prog);
    glDeleteTextures(1, &white_tex);
    if (orig_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (orig_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (orig_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)orig_draw_fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)orig_read_fbo);
    glViewport(orig_vp[0], orig_vp[1], orig_vp[2], orig_vp[3]);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &rt);
    assert(glGetError() == GL_NO_ERROR);
}

void test_skinned_identity_bone_texture_reset(void (*trigger_context_reset)(void))
{
    struct bone_reset_fixture f = {0};
    test_init_identity_bones(f.bone_transforms, 1);
    f.bone_tex = test_create_bone_texture_from_array(f.bone_transforms, 1);
    assert(f.bone_tex && glIsTexture(f.bone_tex));

    // Verify valid non-zero skinned output before context loss.
    render_and_assert_skinned_identity(f.bone_tex);

    gfx_register_reset_callback(bone_reset_fixture_cb, &f);
    trigger_context_reset();
    gfx_unregister_reset_callback(bone_reset_fixture_cb, &f);

    assert(f.reset_count == 1);
    assert(f.bones_dirty);
    assert(f.bone_tex && glIsTexture(f.bone_tex));

    // Verify valid non-zero skinned output after context reset & bone texture re-upload.
    render_and_assert_skinned_identity(f.bone_tex);

    glDeleteTextures(1, &f.bone_tex);
    assert(glGetError() == GL_NO_ERROR);
}

void *test_re_renderer_create_with_billboard(int cg_no)
{
    struct RE_renderer *r = RE_renderer_new(RE_SEAL_PLUGIN);
    RE_renderer_set_viewport_size(r, 32, 32);
    assert(RE_renderer_load_billboard_texture_by_no(r, cg_no));
    return r;
}

GLuint test_re_renderer_get_billboard_tex(void *ptr, int cg_no)
{
    struct RE_renderer *r = ptr;
    struct billboard_texture *bt = ht_get_int(r->billboard_textures_by_no, cg_no, NULL);
    return bt ? bt->texture : 0;
}

void test_re_renderer_assert_valid(void *ptr, int cg_no)
{
    struct RE_renderer *r = ptr;
    assert(r->program && glIsProgram(r->program));
    assert(r->use_vertex_color >= 0);
    assert(r->depth_buffer && glIsRenderbuffer(r->depth_buffer));
    assert(r->shadow.program && glIsProgram(r->shadow.program));
    assert(r->shadow.fbo && glIsFramebuffer(r->shadow.fbo));
    assert(r->shadow.texture && glIsTexture(r->shadow.texture));
    assert(r->outline.program && glIsProgram(r->outline.program));
    assert(r->billboard_particle_vao && glIsVertexArray(r->billboard_particle_vao));
    assert(r->billboard_particle_attr_buffer && glIsBuffer(r->billboard_particle_attr_buffer));
    assert(r->billboard_particle_ebo && glIsBuffer(r->billboard_particle_ebo));
    assert(r->billboard_instance_vao && glIsVertexArray(r->billboard_instance_vao));
    GLint normal_enabled = 0, color_enabled = 0;
    glBindVertexArray(r->billboard_particle_vao);
    glGetVertexAttribiv(VATTR_NORMAL, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &normal_enabled);
    glGetVertexAttribiv(VATTR_COLOR, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &color_enabled);
    assert(normal_enabled == GL_TRUE);
    assert(color_enabled == GL_TRUE);
    normal_enabled = 0;
    glBindVertexArray(r->billboard_instance_vao);
    glGetVertexAttribiv(VATTR_NORMAL, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &normal_enabled);
    assert(normal_enabled == GL_TRUE);
    glBindVertexArray(0);
    struct billboard_texture *bt = ht_get_int(r->billboard_textures_by_no, cg_no, NULL);
    assert(bt && bt->texture && glIsTexture(bt->texture));
}

void test_reign_disabled_vertex_color_and_billboard_gles3(void)
{
    GLint orig_draw_fbo = 0, orig_read_fbo = 0, orig_vp[4];
    GLboolean orig_depth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean orig_cull = glIsEnabled(GL_CULL_FACE);
    GLboolean orig_blend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &orig_draw_fbo);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &orig_read_fbo);
    glGetIntegerv(GL_VIEWPORT, orig_vp);

    GLuint rt = 0, fbo = 0;
    glGenTextures(1, &rt);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, rt);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt, 0);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);

    glViewport(0, 0, 32, 16);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    GLuint white_tex = create_white_1x1_texture();
    GLuint prog = load_shader("shaders/reign.v.glsl", "shaders/reign.f.glsl", RE_SEAL_PLUGIN);
    mat4 ident = GLM_MAT4_IDENTITY_INIT;
    mat3 ident3 = GLM_MAT3_IDENTITY_INIT;
    glUseProgram(prog);
    glUniformMatrix4fv(glGetUniformLocation(prog, "local_transform"), 1, GL_FALSE, ident[0]);
    glUniformMatrix4fv(glGetUniformLocation(prog, "view_transform"), 1, GL_FALSE, ident[0]);
    glUniformMatrix4fv(glGetUniformLocation(prog, "proj_transform"), 1, GL_FALSE, ident[0]);
    glUniformMatrix3fv(glGetUniformLocation(prog, "normal_transform"), 1, GL_FALSE, ident3[0]);
    glUniformMatrix4fv(glGetUniformLocation(prog, "shadow_transform"), 1, GL_FALSE, ident[0]);
    glUniform3f(glGetUniformLocation(prog, "camera_pos"), 0.0f, 0.0f, 2.0f);
    glUniform4f(glGetUniformLocation(prog, "uv_tiling"), 1.0f, 1.0f, 1.0f, 1.0f);
    glUniform2f(glGetUniformLocation(prog, "uv_scroll"), 0.0f, 0.0f);
    glUniform1i(glGetUniformLocation(prog, "has_bones"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "use_normal_map"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "use_blend_texture"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "use_specular_map"), GL_FALSE);
    glUniform1i(glGetUniformLocation(prog, "nolighting"), GL_TRUE);
    glUniform1f(glGetUniformLocation(prog, "grayscale_rate"), 0.0f);
    glUniform1f(glGetUniformLocation(prog, "alpha_mod"), 1.0f);
    glUniform3f(glGetUniformLocation(prog, "instance_ambient"), 0.0f, 0.0f, 0.0f);
    glUniform3f(glGetUniformLocation(prog, "diffuse_mod"), 1.0f, 1.0f, 1.0f);
    glUniform1i(glGetUniformLocation(prog, "diffuse_type"), DIFFUSE_EMISSIVE);
    glUniform1f(glGetUniformLocation(prog, "shadow_darkness"), 0.0f);
    glUniform1i(glGetUniformLocation(prog, "alpha_mode"), ALPHA_TEST);
    glUniform1i(glGetUniformLocation(prog, "fog_type"), 0);
    glUniform3f(glGetUniformLocation(prog, "specular_color"), 0.0f, 0.0f, 0.0f);
    glUniform1f(glGetUniformLocation(prog, "specular_shininess"), 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, white_tex);
    glUniform1i(glGetUniformLocation(prog, "tex"), 0);

    // Left quad: VAO WITH VATTR_COLOR enabled (green).
    struct colored_vert { float pos[3]; float nrm[3]; float uv[2]; float col[4]; };
    const struct colored_vert left_verts[6] = {
        { { -1.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 1.0f, 0.0f, 1.0f } },
        { {  0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 1.0f, 0.0f, 1.0f } },
        { {  0.0f,  1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 1.0f, 0.0f, 1.0f } },
        { { -1.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 1.0f, 0.0f, 1.0f } },
        { {  0.0f,  1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 1.0f, 0.0f, 1.0f } },
        { { -1.0f,  1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f }, { 0.0f, 1.0f, 0.0f, 1.0f } },
    };
    GLuint vao_col = 0, vbo_col = 0;
    glGenVertexArrays(1, &vao_col);
    glBindVertexArray(vao_col);
    glGenBuffers(1, &vbo_col);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_col);
    glBufferData(GL_ARRAY_BUFFER, sizeof(left_verts), left_verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(VATTR_POS);
    glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, sizeof(struct colored_vert), (void *)offsetof(struct colored_vert, pos));
    glEnableVertexAttribArray(VATTR_NORMAL);
    glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, sizeof(struct colored_vert), (void *)offsetof(struct colored_vert, nrm));
    glEnableVertexAttribArray(VATTR_UV);
    glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, sizeof(struct colored_vert), (void *)offsetof(struct colored_vert, uv));
    glEnableVertexAttribArray(VATTR_COLOR);
    glVertexAttribPointer(VATTR_COLOR, 4, GL_FLOAT, GL_FALSE, sizeof(struct colored_vert), (void *)offsetof(struct colored_vert, col));

    glUniform1i(glGetUniformLocation(prog, "use_vertex_color"), GL_TRUE);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    // Right quad: VAO WITHOUT VATTR_COLOR (like Evenicle m_01_07 terrain & Chara models).
    // Deliberately poison generic VATTR_COLOR=(0,0,0,0) to emulate Adreno/Mali/PowerVR GLES3 bugs.
    struct plain_vert { float pos[3]; float nrm[3]; float uv[2]; };
    const struct plain_vert right_verts[6] = {
        { { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f } },
        { { 1.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f } },
        { { 1.0f,  1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f } },
        { { 0.0f, -1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f } },
        { { 1.0f,  1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f } },
        { { 0.0f,  1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 0.5f, 0.5f } },
    };
    GLuint vao_plain = 0, vbo_plain = 0;
    glGenVertexArrays(1, &vao_plain);
    glBindVertexArray(vao_plain);
    glGenBuffers(1, &vbo_plain);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_plain);
    glBufferData(GL_ARRAY_BUFFER, sizeof(right_verts), right_verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(VATTR_POS);
    glVertexAttribPointer(VATTR_POS, 3, GL_FLOAT, GL_FALSE, sizeof(struct plain_vert), (void *)offsetof(struct plain_vert, pos));
    glEnableVertexAttribArray(VATTR_NORMAL);
    glVertexAttribPointer(VATTR_NORMAL, 3, GL_FLOAT, GL_FALSE, sizeof(struct plain_vert), (void *)offsetof(struct plain_vert, nrm));
    glEnableVertexAttribArray(VATTR_UV);
    glVertexAttribPointer(VATTR_UV, 2, GL_FLOAT, GL_FALSE, sizeof(struct plain_vert), (void *)offsetof(struct plain_vert, uv));
    glDisableVertexAttribArray(VATTR_COLOR);

    glVertexAttrib4f(VATTR_COLOR, 0.0f, 0.0f, 0.0f, 0.0f);
    glVertexAttrib1f(VATTR_BLEND_WEIGHT, 1.0f);
    glUniform1i(glGetUniformLocation(prog, "use_vertex_color"), GL_FALSE);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    unsigned char px[32 * 16 * 4];
    glReadPixels(0, 0, 32, 16, GL_RGBA, GL_UNSIGNED_BYTE, px);
    assert(glGetError() == GL_NO_ERROR);

    unsigned char *left = &px[(8 * 32 + 8) * 4];
    unsigned char *right = &px[(8 * 32 + 24) * 4];
    assert(left[0] <= 2 && left[1] >= 253 && left[2] <= 2 && left[3] >= 253);
    assert(right[0] >= 253 && right[1] >= 253 && right[2] >= 253 && right[3] >= 253);

    reset_default_vertex_attribs();
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDeleteVertexArrays(1, &vao_col);
    glDeleteBuffers(1, &vbo_col);
    glDeleteVertexArrays(1, &vao_plain);
    glDeleteBuffers(1, &vbo_plain);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteProgram(prog);
    glDeleteTextures(1, &white_tex);
    if (orig_depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (orig_cull) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
    if (orig_blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)orig_draw_fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)orig_read_fbo);
    glViewport(orig_vp[0], orig_vp[1], orig_vp[2], orig_vp[3]);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &rt);
    assert(glGetError() == GL_NO_ERROR);
}

void test_re_renderer_destroy(void *ptr)
{
    RE_renderer_free((struct RE_renderer *)ptr);
}

// ---------------------------------------------------------------------------
// Minimal runtime stubs to exercise full RE_render() in GLES3 integration tests
// ---------------------------------------------------------------------------
bool scene_is_dirty = false;
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }

struct texture *sprite_get_texture(struct sact_sprite *sp)
{
    return sp ? &sp->texture : NULL;
}

bool RE_instance_is_mesh_hidden(const struct RE_instance *inst, int mesh_index)
{
    (void)inst;
    (void)mesh_index;
    return false;
}

void RE_instance_update_local_transform(struct RE_instance *inst)
{
    vec3 euler = { glm_rad(inst->pitch), glm_rad(inst->yaw), glm_rad(inst->roll) };
    mat4 rot;
    glm_euler(euler, rot);
    glm_translate_make(inst->local_transform, inst->pos);
    glm_mat4_mul(inst->local_transform, rot, inst->local_transform);
    glm_scale(inst->local_transform, inst->scale);
    mat3 normal;
    glm_mat4_pick3(inst->local_transform, normal);
    glm_mat3_inv(normal, normal);
    glm_mat3_transpose_to(normal, inst->normal_transform);
    inst->local_transform_needs_update = false;
}

void RE_instance_sync_bones(struct RE_instance *inst)
{
    if (!inst || inst->type != RE_ITYPE_SKINNED || !inst->motion || !inst->bones_dirty)
        return;
    inst->bones_dirty = false;
    inst->bone_texture_dirty = true;
}

void RE_instance_upload_bones(struct RE_instance *inst)
{
    if (!inst || !inst->model || !inst->bone_transforms || inst->model->nr_bones <= 0)
        return;
    if (!inst->bone_transforms_texture) {
        inst->bone_transforms_texture = test_create_bone_texture_from_array(
            inst->bone_transforms, inst->model->nr_bones);
        inst->bone_texture_dirty = false;
        r3d_bone_upload_calls++;
        return;
    }
    if (!inst->bone_texture_dirty)
        return;
    r3d_bone_upload_calls++;
    int n = inst->model->nr_bones > MAX_BONES ? MAX_BONES : inst->model->nr_bones;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, inst->bone_transforms_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, n * 3, 1, GL_RGBA, GL_FLOAT, inst->bone_transforms);
    glBindTexture(GL_TEXTURE_2D, 0);
    inst->bone_texture_dirty = false;
}

void mpr_evaluate_object(const struct mpr *mpr, float frame,
                         struct RE_instance *inst, struct mpr_modulation *out)
{
    (void)mpr; (void)frame;
    out->alpha = inst->alpha;
    glm_vec3_copy(inst->ambient, out->ambient);
    glm_vec3_copy(inst->diffuse, out->diffuse);
}

void mpr_evaluate_mesh(const struct mpr_track_set *mt, float frame,
                       const struct mpr_modulation *obj, struct mpr_modulation *out)
{
    (void)mt; (void)frame;
    *out = *obj;
}

void mpr_build_mat_tex_index(const struct model *model, const struct RE_instance *inst,
                             const struct mpr *mpr, float frame, int *mat_tex_index)
{
    (void)mpr; (void)frame;
    for (int i = 0; i < model->nr_materials; i++)
        mat_tex_index[i] = inst->texture_animation_index;
}

float pae_object_calc_alpha(struct pae_object *po, struct particle_instance *pi, float frame)
{
    (void)po;
    if (frame < pi->begin_frame || pi->end_frame <= frame)
        return 0.0f;
    // Test hook: encode custom alpha in pi->roll_angle if >= 0, else 1.0f.
    return pi->roll_angle >= 0.0f ? pi->roll_angle : 1.0f;
}

void particle_billboard_camera_init(struct RE_camera *camera, struct particle_billboard_camera *out)
{
    mat4 vm;
    RE_calc_view_matrix(camera, GLM_YUP, vm);
    glm_vec3_copy((vec3){ -vm[0][2], -vm[1][2], -vm[2][2] }, out->front);
    glm_mat4_pick3t(vm, out->yup_rot);
}

void particle_object_calc_local_transform_cached(struct RE_instance *inst, struct particle_object *po,
        struct particle_instance *pi, float frame, const struct particle_billboard_camera *cam_cache, mat4 dest)
{
    (void)inst; (void)frame;
    vec3 pos;
    glm_vec3_add(po->pos.begin, pi->random_offset.begin, pos);
    glm_translate_make(dest, pos);
    if (po->pae_obj->type == PARTICLE_TYPE_BILLBOARD && cam_cache)
        glm_mat4_ins3((vec3 *)cam_cache->yup_rot, dest);
    float s = pi->pitch_angle >= 0.0f ? pi->pitch_angle : po->pae_obj->size[0];
    glm_scale_uni(dest, s);
}

void particle_object_calc_local_transform(struct RE_instance *inst, struct particle_object *po,
        struct particle_instance *pi, float frame, mat4 dest)
{
    particle_object_calc_local_transform_cached(inst, po, pi, frame, NULL, dest);
}

bool s3de_particle_alpha(struct s3de_object_state *st, struct s3de_particle *p,
                         float frame, float *alpha_out)
{
    if (frame < p->begin_frame || p->end_frame <= frame)
        return false;
    *alpha_out = st->emitter_alpha * (p->fade_in_frames >= 0.0f ? p->fade_in_frames : 1.0f);
    return true;
}

bool s3de_billboard_world_transform(struct RE_instance *inst, struct s3de_object *obj,
        struct s3de_object_state *st, struct s3de_particle *p, float frame, mat3 camera_rot, mat4 out)
{
    (void)inst; (void)obj; (void)st;
    if (frame < p->begin_frame || p->end_frame <= frame)
        return false;
    glm_translate_make(out, p->world_pos);
    glm_mat4_ins3(camera_rot, out);
    glm_scale(out, (vec3){ p->start_size_scale, p->start_size_scale, 1.0f });
    return true;
}

bool s3de_mesh_world_transform(struct RE_instance *inst, struct s3de_object *obj,
        struct s3de_object_state *st, struct s3de_particle *p, float frame,
        mat3 camera_rot, vec3 camera_pos, mat4 out)
{
    (void)inst; (void)obj; (void)st; (void)camera_rot; (void)camera_pos;
    if (frame < p->begin_frame || p->end_frame <= frame)
        return false;
    glm_translate_make(out, p->world_pos);
    glm_scale(out, (vec3){ p->start_size_scale, p->start_size_scale, p->start_size_scale });
    return true;
}

static GLuint create_solid_rgba_texture(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    const uint8_t px[4] = { r, g, b, a };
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

static void make_textured_xy_quad_mesh(struct mesh *m, float x0, float x1, float y0, float y1, float z,
                                       uint32_t flags, bool is_transparent, bool has_bones)
{
    memset(m, 0, sizeof(*m));
    m->flags = flags;
    m->is_transparent = is_transparent;
    m->has_bones = has_bones;
    m->material = 0;
    m->outline_thickness = 0.01f;
    m->aabb[0][0] = x0; m->aabb[0][1] = y0; m->aabb[0][2] = z;
    m->aabb[1][0] = x1; m->aabb[1][1] = y1; m->aabb[1][2] = z;

    // Winding matches RE_render()'s Y-flipped GL_CW front-face facing +Z camera!
    struct vtx { float pos[3]; float nrm[3]; float uv[2]; int bidx[4]; float bwt[4]; };
    const struct vtx verts[6] = {
        { { x0, y0, z }, { 0, 0, 1 }, { 0, 1 }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x1, y0, z }, { 0, 0, 1 }, { 1, 1 }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x1, y1, z }, { 0, 0, 1 }, { 1, 0 }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x0, y0, z }, { 0, 0, 1 }, { 0, 1 }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x1, y1, z }, { 0, 0, 1 }, { 1, 0 }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
        { { x0, y1, z }, { 0, 0, 1 }, { 0, 0 }, { 0, -1, -1, -1 }, { 1, 0, 0, 0 } },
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
    if (has_bones) {
        glEnableVertexAttribArray(VATTR_BONE_INDEX);
        glVertexAttribIPointer(VATTR_BONE_INDEX, 4, GL_INT, sizeof(struct vtx), (void *)offsetof(struct vtx, bidx));
        glEnableVertexAttribArray(VATTR_BONE_WEIGHT);
        glVertexAttribPointer(VATTR_BONE_WEIGHT, 4, GL_FLOAT, GL_FALSE, sizeof(struct vtx), (void *)offsetof(struct vtx, bwt));
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m->nr_vertices = 6;
    m->nr_indices = 0;
}

static void make_textured_xz_quad_mesh(struct mesh *m, float x0, float x1, float z0, float z1, float y,
                                       uint32_t flags)
{
    memset(m, 0, sizeof(*m));
    m->flags = flags;
    m->material = 0;
    m->aabb[0][0] = x0; m->aabb[0][1] = y; m->aabb[0][2] = z0;
    m->aabb[1][0] = x1; m->aabb[1][1] = y; m->aabb[1][2] = z1;

    struct vtx { float pos[3]; float nrm[3]; float uv[2]; };
    const struct vtx verts[6] = {
        { { x0, y, z0 }, { 0, 1, 0 }, { 0, 0 } },
        { { x0, y, z1 }, { 0, 1, 0 }, { 0, 1 } },
        { { x1, y, z1 }, { 0, 1, 0 }, { 1, 1 } },
        { { x0, y, z0 }, { 0, 1, 0 }, { 0, 0 } },
        { { x1, y, z1 }, { 0, 1, 0 }, { 1, 1 } },
        { { x1, y, z0 }, { 0, 1, 0 }, { 1, 0 } },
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
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m->nr_vertices = 6;
    m->nr_indices = 0;
}

static void init_test_plugin_and_sprite(struct RE_plugin *plugin, struct sact_sprite *sp,
                                        enum RE_plugin_version version, int w, int h)
{
    memset(plugin, 0, sizeof(*plugin));
    memset(sp, 0, sizeof(*sp));
    plugin->version = version;
    plugin->renderer = RE_renderer_new(version);
    RE_renderer_set_viewport_size(plugin->renderer, w, h);
    plugin->camera.pos[0] = 0.0f;
    plugin->camera.pos[1] = 0.0f;
    plugin->camera.pos[2] = 10.0f;
    glm_perspective(glm_rad(60.0f), (float)w / (float)h, 1.0f, 50.0f, plugin->proj_transform);
    plugin->draw_options[RE_DRAW_OPTION_LIGHTING] = 0; // nolighting for deterministic color readback
    plugin->draw_options[RE_DRAW_OPTION_EDGE] = 0;
    plugin->edge_color[0] = 1.0f;
    plugin->edge_color[1] = 1.0f;
    plugin->edge_color[2] = 0.0f;

    sp->plugin = &plugin->plugin;
    gfx_init_texture_blank(&sp->texture, w, h);
}

static void read_sprite_rgba(struct sact_sprite *sp, unsigned char *out)
{
    unsigned char *px = gfx_get_pixels(&sp->texture);
    memcpy(out, px, (size_t)sp->texture.w * (size_t)sp->texture.h * 4);
    free(px);
}

static void init_test_instance(struct RE_instance *inst, struct RE_plugin *plugin, enum RE_instance_type type)
{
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

void test_particle_batching_gles3(void (*trigger_context_reset)(void))
{
    // ---- Subtest A: 100 .3de billboard particles -> 1 draw call + HDR multiply_color > 1.0 ----
    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_test_plugin_and_sprite(&plugin, &sp, RE_SEAL_PLUGIN, 64, 64);

    // 50% gray texture so HDR multiply_color.r = 2.0 produces ~255 (vs ~128 if clamped to u8!)
    GLuint gray_tex = create_solid_rgba_texture(128, 128, 128, 255);
    struct billboard_texture bt_gray = { .texture = gray_tex, .has_alpha = true };
    struct hash_table *s3de_tex_ht = ht_create(8);
    ht_put(s3de_tex_ht, "spark", &bt_gray);

    struct s3de_particle particles_100[100];
    memset(particles_100, 0, sizeof(particles_100));
    for (int i = 0; i < 100; i++) {
        particles_100[i].begin_frame = 0.0f;
        particles_100[i].end_frame = 10.0f;
        particles_100[i].fade_in_frames = 1.0f;
        int gx = i % 10;
        int gy = i / 10;
        particles_100[i].world_pos[0] = -3.6f + gx * 0.8f;
        particles_100[i].world_pos[1] = -3.6f + gy * 0.8f;
        particles_100[i].world_pos[2] = 0.0f;
        particles_100[i].start_size_scale = 0.35f;
    }
    // Put particle 0 dead-center at (0, 0, 0) for exact pixel verification.
    particles_100[0].world_pos[0] = 0.0f;
    particles_100[0].world_pos[1] = 0.0f;
    particles_100[0].start_size_scale = 0.8f;

    struct s3de_object s3de_obj = {
        .type = S3DE_OBJ_BILLBOARD,
        .texture = "spark",
        .blend_type = S3DE_BLEND_NORMAL,
        .particle_count = 100,
    };
    struct s3de s3de_data = {
        .nr_objects = 1,
        .objects = &s3de_obj,
        .textures = s3de_tex_ht,
    };
    struct s3de_object_state s3de_st = {
        .emitter_alpha = 1.0f,
        .multiply_color = { 2.0f, 0.5f, 0.25f }, // HDR R=2.0!
        .additive_color = { 0.0f, 0.25f, 0.0f },
        .particles = particles_100,
    };
    struct s3de_effect s3de_eff = {
        .s3de = &s3de_data,
        .objects = &s3de_st,
        .wav_channel = -1,
    };
    struct motion mot = { .current_frame = 5.0f };
    struct RE_instance inst;
    init_test_instance(&inst, &plugin, RE_ITYPE_PARTICLE_EFFECT);
    inst.s3de_effect = &s3de_eff;
    inst.motion = &mot;

    struct RE_instance *insts_1[1] = { &inst };
    plugin.instances = insts_1;
    plugin.nr_instances = 1;

    r3d_reset_counters();
    RE_render(&sp);
    assert(glGetError() == GL_NO_ERROR);
    assert(r3d_draw_elements_calls == 1);
    assert(r3d_draw_arrays_calls == 0);
    assert(r3d_draw_elements_indices == 100 * 6);
    assert(r3d_buffer_data_orphans == 1);

    unsigned char px64[64 * 64 * 4];
    read_sprite_rgba(&sp, px64);
    unsigned char *ctr = &px64[(32 * 64 + 32) * 4];
    // R = 0.502 * 2.0 = 1.00 -> 255 (HDR preserved!); G = 0.502*0.5 + 0.25 = 0.501 -> ~128; B = 0.502*0.25 = 0.125 -> ~32
    assert(ctr[0] >= 250);
    assert(abs((int)ctr[1] - 128) <= 4);
    assert(abs((int)ctr[2] - 32) <= 4);

    // ---- Subtest C: 5000-quad ring wraparound ----
    struct s3de_particle *particles_5000 = calloc(5000, sizeof(*particles_5000));
    assert(particles_5000 != NULL);
    for (int i = 0; i < 4999; i++) {
        particles_5000[i].begin_frame = 0.0f;
        particles_5000[i].end_frame = 10.0f;
        particles_5000[i].fade_in_frames = 1.0f;
        particles_5000[i].world_pos[0] = -2.5f;
        particles_5000[i].world_pos[1] = 0.0f;
        particles_5000[i].world_pos[2] = 0.0f;
        particles_5000[i].start_size_scale = 0.5f;
    }
    // Quad #4999 (after ring wrap at 4096) sits exclusively on the right side (+2.5, 0, 0).
    particles_5000[4999].begin_frame = 0.0f;
    particles_5000[4999].end_frame = 10.0f;
    particles_5000[4999].fade_in_frames = 1.0f;
    particles_5000[4999].world_pos[0] = 2.5f;
    particles_5000[4999].world_pos[1] = 0.0f;
    particles_5000[4999].world_pos[2] = 0.0f;
    particles_5000[4999].start_size_scale = 1.0f;

    s3de_obj.particle_count = 5000;
    s3de_st.particles = particles_5000;
    r3d_reset_counters();
    RE_render(&sp);
    assert(glGetError() == GL_NO_ERROR);
    // 5000 quads = 4 * 1024 + 904 -> 5 draws, 2 orphans (frame start + wraparound after 4096)
    assert(r3d_draw_elements_calls == 5);
    assert(r3d_draw_elements_indices == 5000 * 6);
    assert(r3d_buffer_data_orphans == 2);

    read_sprite_rgba(&sp, px64);
    // Right side (x ~ 46, y = 32) was ONLY covered by quad #4999 after ring wraparound!
    unsigned char *right_px = &px64[(32 * 64 + 46) * 4];
    assert(right_px[0] >= 250 && abs((int)right_px[1] - 128) <= 4);
    free(particles_5000);

    // ---- Subtest D: GL context reset recovery for particle batching ----
    s3de_obj.particle_count = 100;
    s3de_st.particles = particles_100;
    trigger_context_reset();
    assert(plugin.renderer->billboard_particle_vao && glIsVertexArray(plugin.renderer->billboard_particle_vao));
    assert(plugin.renderer->billboard_particle_attr_buffer && glIsBuffer(plugin.renderer->billboard_particle_attr_buffer));
    assert(plugin.renderer->billboard_particle_ebo && glIsBuffer(plugin.renderer->billboard_particle_ebo));
    // Re-create synthetic test textures on the replacement context
    sp.texture.handle = 0;
    gfx_init_texture_blank(&sp.texture, 64, 64);
    bt_gray.texture = create_solid_rgba_texture(128, 128, 128, 255);
    r3d_reset_counters();
    RE_render(&sp);
    assert(glGetError() == GL_NO_ERROR);
    assert(r3d_draw_elements_calls == 1);
    assert(r3d_draw_elements_indices == 100 * 6);
    read_sprite_rgba(&sp, px64);
    assert(px64[(32 * 64 + 32) * 4 + 0] >= 250);

    glDeleteTextures(1, &bt_gray.texture);
    ht_free(s3de_tex_ht);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);

    // ---- Subtest B: Mixed .pae state switches, blend order, alpha<=0 / zero-area skip, polygon interleave ----
    init_test_plugin_and_sprite(&plugin, &sp, RE_REIGN_PLUGIN, 64, 64);
    GLuint tex_r = create_solid_rgba_texture(200, 0, 0, 255);
    GLuint tex_g = create_solid_rgba_texture(0, 100, 0, 255);
    GLuint tex_b = create_solid_rgba_texture(0, 0, 255, 255);
    GLuint tex_r50 = create_solid_rgba_texture(50, 0, 0, 255);
    struct billboard_texture bt_r = { .texture = tex_r, .has_alpha = true };
    struct billboard_texture bt_g = { .texture = tex_g, .has_alpha = true };
    struct billboard_texture bt_r50 = { .texture = tex_r50, .has_alpha = true };
    struct hash_table *pae_ht = ht_create(8);
    ht_put(pae_ht, "red", &bt_r);
    ht_put(pae_ht, "green", &bt_g);
    ht_put(pae_ht, "red50", &bt_r50);

    // Polygon model for Obj 2 (blue quad)
    struct mesh poly_mesh;
    make_textured_xy_quad_mesh(&poly_mesh, -2.0f, 2.0f, -2.0f, 2.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH, true, false);
    struct material poly_mat = {
        .nr_color_maps = 1,
        .color_maps = &tex_b,
        .uv_tiling = { 1.0f, 1.0f },
        .blend_uv_tiling = { 1.0f, 1.0f },
        .is_transparent = true,
    };
    struct model poly_model = {
        .nr_meshes = 1,
        .meshes = &poly_mesh,
        .nr_materials = 1,
        .materials = &poly_mat,
        .aabb = { { -2.0f, -2.0f, -0.1f }, { 2.0f, 2.0f, 0.1f } },
        .has_transparent_mesh = true,
    };

    char *t_red[1] = { "red" };
    char *t_green[1] = { "green" };
    char *t_red50[1] = { "red50" };
    struct pae_object pae_objs[4] = {
        // Obj 0: normal red (1 valid + 1 alpha=0 + 1 scale=0)
        { .type = PARTICLE_TYPE_BILLBOARD, .blend_type = PARTICLE_BLEND_NORMAL, .nr_textures = 1, .textures = t_red, .nr_particles = 3, .size = { 2.0f, 2.0f } },
        // Obj 1: additive green (1 valid)
        { .type = PARTICLE_TYPE_BILLBOARD, .blend_type = PARTICLE_BLEND_ADDITIVE, .nr_textures = 1, .textures = t_green, .nr_particles = 1, .size = { 2.0f, 2.0f } },
        // Obj 2: normal blue polygon particle (alpha=0.5) sandwiched between billboards!
        { .type = PARTICLE_TYPE_POLYGON_OBJECT, .blend_type = PARTICLE_BLEND_NORMAL, .nr_particles = 1, .size = { 1.0f, 1.0f }, .model = &poly_model },
        // Obj 3: additive red50 (1 valid) drawn AFTER polygon!
        { .type = PARTICLE_TYPE_BILLBOARD, .blend_type = PARTICLE_BLEND_ADDITIVE, .nr_textures = 1, .textures = t_red50, .nr_particles = 1, .size = { 2.0f, 2.0f } },
    };
    struct pae pae_data = { .textures = pae_ht, .nr_objects = 4, .objects = pae_objs };

    struct particle_instance pi0[3] = {
        { .begin_frame = 0, .end_frame = 10, .roll_angle = 1.0f, .pitch_angle = 2.0f }, // valid
        { .begin_frame = 0, .end_frame = 10, .roll_angle = 0.0f, .pitch_angle = 2.0f }, // alpha=0 -> skip
        { .begin_frame = 0, .end_frame = 10, .roll_angle = 1.0f, .pitch_angle = 0.0f }, // zero-area -> skip
    };
    struct particle_instance pi1[1] = {
        { .begin_frame = 0, .end_frame = 10, .roll_angle = 1.0f, .pitch_angle = 2.0f },
    };
    struct particle_instance pi2[1] = {
        { .begin_frame = 0, .end_frame = 10, .roll_angle = 0.5f, .pitch_angle = 1.0f },
    };
    struct particle_instance pi3[1] = {
        { .begin_frame = 0, .end_frame = 10, .roll_angle = 1.0f, .pitch_angle = 2.0f },
    };
    struct particle_object po[4] = {
        { .pae_obj = &pae_objs[0], .instances = pi0 },
        { .pae_obj = &pae_objs[1], .instances = pi1 },
        { .pae_obj = &pae_objs[2], .instances = pi2 },
        { .pae_obj = &pae_objs[3], .instances = pi3 },
    };
    struct particle_effect peff = { .pae = &pae_data, .objects = po };
    struct RE_instance pinst;
    init_test_instance(&pinst, &plugin, RE_ITYPE_PARTICLE_EFFECT);
    pinst.draw = false; // .pae ignores inst->draw!
    pinst.effect = &peff;
    pinst.motion = &mot;
    struct RE_instance *pinsts[1] = { &pinst };
    plugin.instances = pinsts;
    plugin.nr_instances = 1;

    r3d_reset_counters();
    RE_render(&sp);
    assert(glGetError() == GL_NO_ERROR);
    // 3 billboard batches (Obj 0, Obj 1, Obj 3) + 1 polygon draw (Obj 2)
    assert(r3d_draw_elements_calls == 3);
    assert(r3d_draw_elements_indices == 3 * 6);
    assert(r3d_draw_arrays_calls == 1);

    read_sprite_rgba(&sp, px64);
    ctr = &px64[(32 * 64 + 32) * 4];
    // Painter's order:
    //   1) (200, 0, 0) normal over black -> (200, 0, 0)
    //   2) +(0, 100, 0) additive -> (200, 100, 0)
    //   3) (0, 0, 255) alpha 0.5 normal -> (100, 50, 128)
    //   4) +(50, 0, 0) additive -> (150, 50, 128)
    assert(abs((int)ctr[0] - 150) <= 3);
    assert(abs((int)ctr[1] - 50) <= 3);
    assert(abs((int)ctr[2] - 128) <= 3);

    free_quad_mesh(&poly_mesh);
    glDeleteTextures(1, &tex_r);
    glDeleteTextures(1, &tex_g);
    glDeleteTextures(1, &tex_b);
    glDeleteTextures(1, &tex_r50);
    ht_free(pae_ht);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    assert(glGetError() == GL_NO_ERROR);
}

void test_3d_frustum_culling_gles3(void)
{
    struct RE_plugin plugin;
    struct sact_sprite sp;
    init_test_plugin_and_sprite(&plugin, &sp, RE_SEAL_PLUGIN, 64, 64);

    GLuint white_tex = create_solid_rgba_texture(255, 255, 255, 255);
    GLuint green_tex = create_solid_rgba_texture(0, 240, 0, 255);
    struct material mat_white = {
        .nr_color_maps = 1, .color_maps = &white_tex,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 }, .shadow_darkness = 1.0f,
    };
    struct material mat_green = {
        .nr_color_maps = 1, .color_maps = &green_tex,
        .uv_tiling = { 1, 1 }, .blend_uv_tiling = { 1, 1 }, .shadow_darkness = 1.0f,
    };

    // ---- 1. Static model culling (1 inside, 4 outside left/right/behind/beyond-far) ----
    struct mesh unit_mesh;
    make_textured_xy_quad_mesh(&unit_mesh, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH, false, false);
    struct model unit_model = {
        .nr_meshes = 1, .meshes = &unit_mesh, .nr_materials = 1, .materials = &mat_green,
        .aabb = { { -1.0f, -1.0f, -0.1f }, { 1.0f, 1.0f, 0.1f } },
    };
    struct RE_instance stat_insts[5];
    const vec3 stat_pos[5] = {
        { 0.0f, 0.0f, 0.0f },     // inside
        { -50.0f, 0.0f, 0.0f },   // outside left
        { 50.0f, 0.0f, 0.0f },    // outside right
        { 0.0f, 0.0f, 20.0f },    // behind camera (camera at z=10 looking -Z)
        { 0.0f, 0.0f, -80.0f },   // beyond far=50
    };
    struct RE_instance *stat_ptrs[5];
    for (int i = 0; i < 5; i++) {
        init_test_instance(&stat_insts[i], &plugin, RE_ITYPE_STATIC);
        stat_insts[i].model = &unit_model;
        glm_vec3_copy((float *)stat_pos[i], stat_insts[i].pos);
        stat_ptrs[i] = &stat_insts[i];
    }
    plugin.instances = stat_ptrs;
    plugin.nr_instances = 5;
    r3d_reset_counters();
    RE_render(&sp);
    assert(r3d_draw_arrays_calls == 1);
    assert(!stat_insts[0].culled_main);
    for (int i = 1; i < 5; i++)
        assert(stat_insts[i].culled_main);
    unsigned char px64[64 * 64 * 4];
    read_sprite_rgba(&sp, px64);
    assert(px64[(32 * 64 + 32) * 4 + 1] >= 235);

    // ---- 2. Negative-scale / mirrored static model culling ----
    struct mesh asym_mesh;
    make_textured_xy_quad_mesh(&asym_mesh, 0.0f, 2.0f, -1.0f, 1.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH, false, false);
    struct model asym_model = {
        .nr_meshes = 1, .meshes = &asym_mesh, .nr_materials = 1, .materials = &mat_green,
        .aabb = { { 0.0f, -1.0f, -0.1f }, { 2.0f, 1.0f, 0.1f } },
    };
    struct RE_instance neg_inst;
    init_test_instance(&neg_inst, &plugin, RE_ITYPE_STATIC);
    neg_inst.model = &asym_model;
    glm_vec3_copy((vec3){ 0.5f, 0.0f, 0.0f }, neg_inst.pos);
    glm_vec3_copy((vec3){ -2.0f, 1.0f, 1.0f }, neg_inst.scale); // world X in [-3.5, +0.5] -> visible!
    struct RE_instance *one_ptr[1] = { &neg_inst };
    plugin.instances = one_ptr;
    plugin.nr_instances = 1;
    r3d_reset_counters();
    RE_render(&sp);
    assert(!neg_inst.culled_main && r3d_draw_arrays_calls == 1);
    // Move mirrored model outside left plane
    glm_vec3_copy((vec3){ -20.0f, 0.0f, 0.0f }, neg_inst.pos);
    neg_inst.local_transform_needs_update = true;
    r3d_reset_counters();
    RE_render(&sp);
    assert(neg_inst.culled_main && r3d_draw_arrays_calls == 0);
    free_quad_mesh(&asym_mesh);

    // ---- 3. Multi-mesh per-mesh culling ----
    struct mesh multi_meshes[2];
    make_textured_xy_quad_mesh(&multi_meshes[0], -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH, false, false);
    make_textured_xy_quad_mesh(&multi_meshes[1], 100.0f, 102.0f, -1.0f, 1.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH, false, false);
    struct model multi_model = {
        .nr_meshes = 2, .meshes = multi_meshes, .nr_materials = 1, .materials = &mat_green,
        .aabb = { { -1.0f, -1.0f, -0.1f }, { 102.0f, 1.0f, 0.1f } },
    };
    struct RE_instance multi_inst;
    init_test_instance(&multi_inst, &plugin, RE_ITYPE_STATIC);
    multi_inst.model = &multi_model;
    one_ptr[0] = &multi_inst;
    r3d_reset_counters();
    RE_render(&sp);
    assert(!multi_inst.culled_main);
    assert(r3d_draw_arrays_calls == 1); // Only mesh 0 drawn; mesh 1 culled per-mesh!
    free_quad_mesh(&multi_meshes[0]);
    free_quad_mesh(&multi_meshes[1]);

    // ---- 4. Skinned culling + lazy bone upload + re-entry ----
    struct mesh skin_mesh;
    make_textured_xy_quad_mesh(&skin_mesh, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH, false, true);
    struct bone skin_bone = { .name = "root", .index = 0, .parent = -1, .bound_radius = 1.5f };
    glm_mat4_identity(skin_bone.inverse_bind_matrix);
    struct model skin_model = {
        .nr_meshes = 1, .meshes = &skin_mesh, .nr_materials = 1, .materials = &mat_green,
        .nr_bones = 1, .bones = &skin_bone,
        .aabb = { { -1.0f, -1.0f, -0.1f }, { 1.0f, 1.0f, 0.1f } }, // bind pose inside frustum!
    };
    mat3x4 skin_bones[1];
    test_init_identity_bones(skin_bones, 1);
    struct motion skin_mot = { .current_frame = 1.0f };
    struct RE_instance skin_inst;
    init_test_instance(&skin_inst, &plugin, RE_ITYPE_SKINNED);
    skin_inst.model = &skin_model;
    skin_inst.motion = &skin_mot;
    skin_inst.bone_transforms = skin_bones;
    skin_inst.bone_transforms_texture = test_create_bone_texture_from_array(skin_bones, 1);
    skin_inst.bones_dirty = true;
    // Animated bounds moved far outside frustum (even though bind-pose model->aabb is at origin!)
    glm_vec3_copy((vec3){ 80.0f, -1.0f, -0.1f }, skin_inst.anim_aabb[0]);
    glm_vec3_copy((vec3){ 82.0f,  1.0f,  0.1f }, skin_inst.anim_aabb[1]);
    skin_inst.anim_aabb_valid = true;

    one_ptr[0] = &skin_inst;
    r3d_reset_counters();
    RE_render(&sp);
    // Culled while outside: CPU sync ran (bones_dirty=false, bone_texture_dirty=true), 0 GPU uploads, 0 draws!
    assert(skin_inst.culled_main);
    assert(!skin_inst.bones_dirty);
    assert(skin_inst.bone_texture_dirty);
    assert(r3d_bone_upload_calls == 0);
    assert(r3d_draw_arrays_calls == 0);

    // Re-entry: motion stopped (bones_dirty == false), instance shifts back inside frustum -> deferred upload fires ONCE!
    glm_vec3_copy((vec3){ -81.0f, 0.0f, 0.0f }, skin_inst.pos);
    skin_inst.local_transform_needs_update = true;
    r3d_reset_counters();
    RE_render(&sp);
    assert(!skin_inst.culled_main);
    assert(!skin_inst.bone_texture_dirty);
    assert(r3d_bone_upload_calls == 1);
    assert(r3d_draw_arrays_calls == 1);

    // Steady visible frame: 0 redundant bone uploads!
    r3d_reset_counters();
    RE_render(&sp);
    assert(!skin_inst.culled_main);
    assert(r3d_bone_upload_calls == 0);
    assert(r3d_draw_arrays_calls == 1);
    glDeleteTextures(1, &skin_inst.bone_transforms_texture);
    free_quad_mesh(&skin_mesh);

    // ---- 5. Shadow-map culling: above-camera caster survives, below-camera caster culled ----
    struct mesh floor_mesh, caster_mesh;
    make_textured_xz_quad_mesh(&floor_mesh, -4.0f, 4.0f, -4.0f, 4.0f, -1.0f, MESH_NOLIGHTING | MESH_BOTH);
    make_textured_xz_quad_mesh(&caster_mesh, -1.0f, 1.0f, -1.0f, 1.0f, 0.0f, MESH_NOLIGHTING | MESH_BOTH);
    struct model floor_model = {
        .nr_meshes = 1, .meshes = &floor_mesh, .nr_materials = 1, .materials = &mat_white,
        .aabb = { { -4.0f, -1.1f, -4.0f }, { 4.0f, -0.9f, 4.0f } },
    };
    struct model caster_model = {
        .nr_meshes = 1, .meshes = &caster_mesh, .nr_materials = 1, .materials = &mat_green,
        .aabb = { { -1.0f, -0.1f, -1.0f }, { 1.0f, 0.1f, 1.0f } },
    };
    struct RE_instance sh_floor, sh_in, sh_above, sh_below;
    init_test_instance(&sh_floor, &plugin, RE_ITYPE_STATIC);
    sh_floor.model = &floor_model;
    sh_floor.draw_shadow = true;
    sh_floor.make_shadow = false;

    init_test_instance(&sh_in, &plugin, RE_ITYPE_STATIC);
    sh_in.model = &caster_model;
    sh_in.make_shadow = true;
    glm_vec3_copy((vec3){ -2.0f, 0.5f, 0.0f }, sh_in.pos);

    init_test_instance(&sh_above, &plugin, RE_ITYPE_STATIC);
    sh_above.model = &caster_model;
    sh_above.make_shadow = true;
    glm_vec3_copy((vec3){ 2.0f, 15.0f, 0.0f }, sh_above.pos); // ABOVE camera top plane!

    init_test_instance(&sh_below, &plugin, RE_ITYPE_STATIC);
    sh_below.model = &caster_model;
    sh_below.make_shadow = true;
    glm_vec3_copy((vec3){ 0.0f, -25.0f, 0.0f }, sh_below.pos); // BELOW camera bottom plane!

    struct RE_instance *sh_ptrs[4] = { &sh_floor, &sh_in, &sh_above, &sh_below };
    plugin.instances = sh_ptrs;
    plugin.nr_instances = 4;
    plugin.shadow_mode = 1;
    glm_vec3_copy((vec3){ 0.0f, -1.0f, 0.0f }, plugin.shadow_map_light_dir);
    plugin.shadow_bias = 0.005f;

    r3d_reset_counters();
    RE_render(&sp);
    assert(!sh_floor.culled_main && !sh_in.culled_main);
    assert(sh_above.culled_main && sh_below.culled_main);
    // Draws: shadow(sh_in, sh_above) = 2 + main(sh_floor, sh_in) = 2 => 4 total! (sh_below culled from BOTH!)
    assert(r3d_draw_arrays_calls == 4);
    plugin.shadow_mode = 0;
    free_quad_mesh(&floor_mesh);
    free_quad_mesh(&caster_mesh);

    // ---- 6. Outline culling padded by outline_thickness / Seal edge length ----
    // With camera at (0,0,10), fov=60, aspect=1, right plane normal is (-cos30, 0, -sin30), passing through (0,0,10).
    // For unit_model AABB [-1,1]x[-1,1]x[-0.1,0.1], p-vertex selects x = pos.x - 1 and z = -0.1 (since n.z < 0).
    // At z=-0.1, x_plane = 10.1 * tan(30 deg) = 5.831238; at pos.x = 6.90, signed distance = cos30*(6.831238 - 6.90) = -0.0596!
    struct RE_instance edge_inst;
    init_test_instance(&edge_inst, &plugin, RE_ITYPE_STATIC);
    edge_inst.model = &unit_model;
    edge_inst.draw_edge = true;
    glm_vec3_copy((vec3){ 6.90f, 0.0f, 0.0f }, edge_inst.pos);
    one_ptr[0] = &edge_inst;
    plugin.instances = one_ptr;
    plugin.nr_instances = 1;
    plugin.draw_options[RE_DRAW_OPTION_EDGE] = 1;
    plugin.edge_reduction_rate = 0.0f;

    plugin.edge_length = 0.01f; // < 0.0596 -> culled in both main & outline!
    r3d_reset_counters();
    RE_render(&sp);
    assert(edge_inst.culled_main && edge_inst.culled_outline);
    assert(r3d_draw_arrays_calls == 0);

    plugin.edge_length = 0.25f; // > 0.0596 -> culled in main, survives outline!
    r3d_reset_counters();
    RE_render(&sp);
    assert(edge_inst.culled_main && !edge_inst.culled_outline);
    assert(r3d_draw_arrays_calls == 1);
    plugin.draw_options[RE_DRAW_OPTION_EDGE] = 0;

    // ---- 7. Degenerate projection fail-open (NaN and zero matrix) ----
    mat4 saved_proj;
    glm_mat4_copy(plugin.proj_transform, saved_proj);
    struct RE_instance far_inst;
    init_test_instance(&far_inst, &plugin, RE_ITYPE_STATIC);
    far_inst.model = &unit_model;
    glm_vec3_copy((vec3){ 200.0f, 0.0f, 0.0f }, far_inst.pos);
    one_ptr[0] = &far_inst;

    plugin.proj_transform[0][0] = NAN;
    r3d_reset_counters();
    RE_render(&sp);
    assert(!plugin.renderer->cam_frustum_valid);
    assert(!far_inst.culled_main && r3d_draw_arrays_calls == 1);

    memset(plugin.proj_transform, 0, sizeof(plugin.proj_transform));
    r3d_reset_counters();
    RE_render(&sp);
    assert(!far_inst.culled_main && r3d_draw_arrays_calls == 1);
    glm_mat4_copy(saved_proj, plugin.proj_transform);

    // ---- 8. Per-particle culling (.pae offscreen inst->pos, .3de billboards/polygons) + Billboard instance culling ----
    struct billboard_texture bt_g = { .texture = green_tex, .has_alpha = true };
    struct hash_table *p_ht = ht_create(8);
    ht_put(p_ht, "g", &bt_g);
    char *t_g[1] = { "g" };

    // .pae: inst->pos=(500,0,0) far offscreen; 2 billboard particles (1 in, 1 out) + 2 polygon particles (1 in, 1 out)
    struct pae_object pae_cull_objs[2] = {
        { .type = PARTICLE_TYPE_BILLBOARD, .blend_type = PARTICLE_BLEND_NORMAL, .nr_textures = 1, .textures = t_g, .nr_particles = 2, .size = { 1.0f, 1.0f } },
        { .type = PARTICLE_TYPE_POLYGON_OBJECT, .blend_type = PARTICLE_BLEND_NORMAL, .nr_particles = 2, .size = { 1.0f, 1.0f }, .model = &unit_model },
    };
    struct pae pae_cull = { .textures = p_ht, .nr_objects = 2, .objects = pae_cull_objs };
    struct particle_instance p_bb[2] = {
        { .begin_frame = 0, .end_frame = 10, .random_offset = { .begin = { 0.0f, 0.0f, 0.0f } }, .roll_angle = 1.0f, .pitch_angle = 1.0f },
        { .begin_frame = 0, .end_frame = 10, .random_offset = { .begin = { 500.0f, 0.0f, 0.0f } }, .roll_angle = 1.0f, .pitch_angle = 1.0f },
    };
    struct particle_instance p_pl[2] = {
        { .begin_frame = 0, .end_frame = 10, .random_offset = { .begin = { 0.0f, 0.0f, 0.0f } }, .roll_angle = 1.0f, .pitch_angle = 1.0f },
        { .begin_frame = 0, .end_frame = 10, .random_offset = { .begin = { -500.0f, 0.0f, 0.0f } }, .roll_angle = 1.0f, .pitch_angle = 1.0f },
    };
    struct particle_object po_cull[2] = {
        { .pae_obj = &pae_cull_objs[0], .instances = p_bb },
        { .pae_obj = &pae_cull_objs[1], .instances = p_pl },
    };
    struct particle_effect pe_cull = { .pae = &pae_cull, .objects = po_cull };
    struct motion mot5 = { .current_frame = 5.0f };
    struct RE_instance pae_inst;
    init_test_instance(&pae_inst, &plugin, RE_ITYPE_PARTICLE_EFFECT);
    pae_inst.draw = false;
    glm_vec3_copy((vec3){ 500.0f, 0.0f, 0.0f }, pae_inst.pos); // MUST NOT cull .pae by inst->pos!
    pae_inst.effect = &pe_cull;
    pae_inst.motion = &mot5;
    one_ptr[0] = &pae_inst;
    r3d_reset_counters();
    RE_render(&sp);
    assert(r3d_draw_elements_calls == 1 && r3d_draw_elements_indices == 6); // 1 of 2 billboard particles
    assert(r3d_draw_arrays_calls == 1); // 1 of 2 polygon particles

    // .3de: 20 billboards (10 in, 10 out) + 2 polygons (1 in, 1 out)
    struct s3de_particle s3_bb[20];
    memset(s3_bb, 0, sizeof(s3_bb));
    for (int i = 0; i < 20; i++) {
        s3_bb[i].begin_frame = 0; s3_bb[i].end_frame = 10; s3_bb[i].fade_in_frames = 1.0f;
        s3_bb[i].start_size_scale = 0.5f;
        s3_bb[i].world_pos[0] = (i < 10) ? (-2.0f + i * 0.4f) : 200.0f;
    }
    struct s3de_particle s3_pl[2];
    memset(s3_pl, 0, sizeof(s3_pl));
    s3_pl[0].begin_frame = 0; s3_pl[0].end_frame = 10; s3_pl[0].fade_in_frames = 1.0f; s3_pl[0].start_size_scale = 1.0f;
    s3_pl[1].begin_frame = 0; s3_pl[1].end_frame = 10; s3_pl[1].fade_in_frames = 1.0f; s3_pl[1].start_size_scale = 1.0f;
    s3_pl[1].world_pos[0] = -200.0f;
    struct s3de_object s3_objs[2] = {
        { .type = S3DE_OBJ_BILLBOARD, .texture = "g", .blend_type = S3DE_BLEND_NORMAL, .particle_count = 20 },
        { .type = S3DE_OBJ_POLYGON, .particle_count = 2, .model = &unit_model },
    };
    struct s3de s3_cull = { .nr_objects = 2, .objects = s3_objs, .textures = p_ht };
    struct s3de_object_state s3_sts[2] = {
        { .emitter_alpha = 1.0f, .multiply_color = { 1, 1, 1 }, .particles = s3_bb },
        { .emitter_alpha = 1.0f, .multiply_color = { 1, 1, 1 }, .particles = s3_pl },
    };
    struct s3de_effect s3_eff = { .s3de = &s3_cull, .objects = s3_sts, .wav_channel = -1 };
    struct RE_instance s3_inst;
    init_test_instance(&s3_inst, &plugin, RE_ITYPE_PARTICLE_EFFECT);
    s3_inst.s3de_effect = &s3_eff;
    s3_inst.motion = &mot5;
    one_ptr[0] = &s3_inst;
    r3d_reset_counters();
    RE_render(&sp);
    assert(r3d_draw_elements_calls == 1 && r3d_draw_elements_indices == 10 * 6);
    assert(r3d_draw_arrays_calls == 1);

    // RE_ITYPE_BILLBOARD culling: 1 inside, 1 outside
    struct billboard_texture *bb_frames[1] = { &bt_g };
    struct motion bb_mot = { .current_frame = 0.0f };
    struct RE_instance bb_insts[2];
    for (int i = 0; i < 2; i++) {
        init_test_instance(&bb_insts[i], &plugin, RE_ITYPE_BILLBOARD);
        bb_insts[i].motion = &bb_mot;
        bb_insts[i].billboard_frames = bb_frames;
        bb_insts[i].nr_billboard_frames = 1;
        glm_vec3_copy((vec3){ -1,  1, 0 }, bb_insts[i].vertex_pos[0]);
        glm_vec3_copy((vec3){ -1, -1, 0 }, bb_insts[i].vertex_pos[1]);
        glm_vec3_copy((vec3){  1,  1, 0 }, bb_insts[i].vertex_pos[2]);
        glm_vec3_copy((vec3){  1, -1, 0 }, bb_insts[i].vertex_pos[3]);
    }
    glm_vec3_copy((vec3){ 0.0f, 0.0f, 0.0f }, bb_insts[0].pos);
    glm_vec3_copy((vec3){ 100.0f, 0.0f, 0.0f }, bb_insts[1].pos);
    struct RE_instance *bb_ptrs[2] = { &bb_insts[0], &bb_insts[1] };
    plugin.instances = bb_ptrs;
    plugin.nr_instances = 2;
    r3d_reset_counters();
    RE_render(&sp);
    assert(!bb_insts[0].culled_main && bb_insts[1].culled_main);
    assert(r3d_draw_arrays_calls == 1);

    ht_free(p_ht);
    free_quad_mesh(&unit_mesh);
    glDeleteTextures(1, &white_tex);
    glDeleteTextures(1, &green_tex);
    gfx_delete_texture(&sp.texture);
    RE_renderer_free(plugin.renderer);
    assert(glGetError() == GL_NO_ERROR);
}
