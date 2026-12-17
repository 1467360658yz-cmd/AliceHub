#!/usr/bin/env python3
"""Wave 4C native C + Mesa GLES 3.0 regression tests for PartsEngine, Scene & Font:
  1. Deferred O(N log N) Z-sort stability & tie-breaking in scene.c & parts.c
  2. Dirty-subtree transform/layout propagation, intrusive scrollbar list,
     and O(1) part->activity back-pointer detach + Dohna Dohna part reuse safety
  3. Ring-buffered quad_batch VBO rotation, affine parts_render_texture_deform
     batching, pixel-exact parity across all 4 draw filters & clippers, and GL reset
  4. Non-Parts GL_R8 shelf-packed font glyph atlas packing, boundary/padding
     isolation (zero dilate bleed), page overflow/eviction, GL context-loss rebuild,
     and batched _gfx_render_text() across all 6 text render modes + scissor clipping

Run: PYTHONPATH=xsystem4/test/native python3 -B -m unittest test_wave4_parts_font_regressions
"""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

if __package__:
    from .test_flat_and_blur_perf_regressions import CC, ROOT, find_gles_env
else:
    from test_flat_and_blur_perf_regressions import CC, ROOT, find_gles_env

LIB = ROOT / "subprojects" / "libsys4"


def extract_c_function(path: Path, signature_prefix: str) -> str:
    text = path.read_text(encoding="utf-8")
    idx = text.find(signature_prefix)
    if idx < 0:
        raise RuntimeError(f"Could not find {signature_prefix!r} in {path}")
    brace = text.find("{", idx)
    depth = 0
    for i in range(brace, len(text)):
        ch = text[i]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return text[idx : i + 1]
    raise RuntimeError(f"Unclosed brace for {signature_prefix!r} in {path}")


def pkg_flags(pkg: str):
    res = subprocess.run(["pkg-config", "--cflags", "--libs", pkg], capture_output=True, text=True)
    if res.returncode != 0:
        return None
    return res.stdout.strip().split()


# =============================================================================
# Test 1: Deferred O(N log N) Z-Sort in scene.c and parts/parts.c
# =============================================================================

def build_z_sort_harness() -> str:
    parts_c = ROOT / "src" / "parts" / "parts.c"
    parts_fns = "\n\n".join(
        extract_c_function(parts_c, sig)
        for sig in (
            "static int parts_get_sprite_z(",
            "static int parts_get_sprite_z2(",
            "static void parts_list_insert(",
            "static void parts_list_remove(",
            "void parts_list_resort(",
        )
    )
    return (
        r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/buffer.h"
#include "system4/cg.h"
#include "cJSON.h"
#include "gfx/gfx.h"
#include "json.h"
#include "queue.h"
#include "scene.h"
#include "sprite.h"
#include "parts/parts_internal.h"
#include "xsystem4.h"

struct config config = { .view_width = 1280, .view_height = 720 };
bool parts_v2 = true;
bool parts_hierarchical_matrix = true;
bool parts_multi_controller = false;
uint64_t parts_render_gen = 1;

static struct parts_context g_ctx = {
	.list = TAILQ_HEAD_INITIALIZER(g_ctx.list),
	.dirty = TAILQ_HEAD_INITIALIZER(g_ctx.dirty),
	.scrollbars = TAILQ_HEAD_INITIALIZER(g_ctx.scrollbars),
};
struct parts_context *parts_current = &g_ctx;

// Minimal stubs required by scene.c
void gfx_clear(void) {}
void gfx_render_texture(struct texture *t, Rectangle *r) { (void)t; (void)r; }
void gfx_delete_texture(struct texture *t) { if (t) t->handle = 0; }
bool gfx_remap_texture(struct texture *t) { (void)t; return false; }
void gfx_register_reset_callback(gfx_reset_callback cb, void *user) { (void)cb; (void)user; }
void gfx_init_texture_with_cg(struct texture *t, struct cg *cg) { (void)t; (void)cg; }
void gfx_init_texture_rgb(struct texture *t, int w, int h, SDL_Color c) { (void)t; (void)w; (void)h; (void)c; }
void gfx_init_texture_with_pixels(struct texture *t, int w, int h, void *p) { (void)t; (void)w; (void)h; (void)p; }
void gfx_copy(struct texture *d, int dx, int dy, struct texture *s, int sx, int sy, int w, int h) {
	(void)d; (void)dx; (void)dy; (void)s; (void)sx; (void)sy; (void)w; (void)h;
}
void gfx_set_clear_color(int r, int g, int b, int a) { (void)r; (void)g; (void)b; (void)a; }
void *gfx_get_pixels(Texture *t) { (void)t; return NULL; }
const struct cg *sprite_cg_cache_load_by_id(int id, bool *owned) { (void)id; if (owned) *owned = false; return NULL; }
void cg_free(struct cg *cg) { (void)cg; }
cJSON *scene_sprite_to_json(struct sprite *sp, bool verbose) {
	(void)verbose;
	cJSON *obj = cJSON_CreateObject();
	cJSON_AddNumberToObject(obj, "id", sp->id);
	cJSON_AddNumberToObject(obj, "z", sp->z);
	cJSON_AddNumberToObject(obj, "z2", sp->z2);
	return obj;
}
void parts_sprite_render(struct sprite *sp) { (void)sp; }
void parts_background_render(struct sprite *sp) { (void)sp; }
bool parts_sprite_is_fullscreen_opaque(struct sprite *sp) { (void)sp; return false; }
void parts_render_pass_begin(void) {}
void parts_render_pass_end(void) {}
void parts_engine_dirty(void) { parts_render_gen++; }

#include "scene.c"
"""
        + parts_fns
        + r"""

// Reference eager-insertion-sort oracle for exact tie-breaking verification
struct ref_node {
	int key_id;
	int z;
	int z2;
};

static void ref_insert(struct ref_node *arr, int *n, int id, int z, int z2)
{
	int pos = *n;
	while (pos > 0) {
		if (arr[pos - 1].z < z || (arr[pos - 1].z == z && arr[pos - 1].z2 <= z2))
			break;
		arr[pos] = arr[pos - 1];
		pos--;
	}
	arr[pos] = (struct ref_node){ id, z, z2 };
	(*n)++;
}

static void ref_remove(struct ref_node *arr, int *n, int id)
{
	for (int i = 0; i < *n; i++) {
		if (arr[i].key_id == id) {
			memmove(&arr[i], &arr[i + 1], (size_t)(*n - 1 - i) * sizeof(arr[0]));
			(*n)--;
			return;
		}
	}
}

static int g_rendered_ids[4096];
static int g_nr_rendered = 0;

static void rec_render(struct sprite *sp)
{
	assert(g_nr_rendered < 4096);
	g_rendered_ids[g_nr_rendered++] = sp->id;
}

static void assert_scene_matches_ref(const struct ref_node *ref, int n)
{
	g_nr_rendered = 0;
	scene_render();
	assert(g_nr_rendered == n);
	for (int i = 0; i < n; i++) {
		assert(g_rendered_ids[i] == ref[i].key_id);
	}
	// Also verify reverse TAILQ traversal consistency (tqe_prev / tqh_last rebuilt properly)
	int rev_idx = n - 1;
	struct sprite *sp;
	TAILQ_FOREACH_REVERSE(sp, &sprite_list, listhead, entry) {
		assert(rev_idx >= 0);
		assert(sp->id == ref[rev_idx].key_id);
		rev_idx--;
	}
	assert(rev_idx == -1);
}

static void test_scene_deferred_z_sort(void)
{
	struct sprite sps[16] = {0};
	struct ref_node ref[16];
	int ref_n = 0;

	// 1. Equal-Z tie-breaking on insert and z-update
	int init_z[6]  = { 10, 5, 5, 20, 5, 1 };
	int init_z2[6] = {  0, 2, 2,  0, 2, 0 };
	for (int i = 0; i < 6; i++) {
		sps[i].id = 100 + i;
		sps[i].z = init_z[i];
		sps[i].z2 = init_z2[i];
		sps[i].render = rec_render;
		scene_register_sprite(&sps[i]);
		ref_insert(ref, &ref_n, sps[i].id, init_z[i], init_z2[i]);
	}
	assert(sprite_list_dirty == true);
	assert_scene_matches_ref(ref, ref_n);
	assert(sprite_list_dirty == false);

	// 2. Re-setting equal Z moves sprite after existing equal-Z peers (exact old semantics)
	scene_set_sprite_z(&sps[1], 5);
	ref_remove(ref, &ref_n, sps[1].id);
	ref_insert(ref, &ref_n, sps[1].id, 5, 2);
	assert_scene_matches_ref(ref, ref_n);

	// 3. Multiple interleaved Z & Z2 changes + unregisters before next sort
	scene_set_sprite_z2(&sps[0], 5, 2);
	ref_remove(ref, &ref_n, sps[0].id);
	ref_insert(ref, &ref_n, sps[0].id, 5, 2);

	scene_set_sprite_z2(&sps[3], 5, 1);
	ref_remove(ref, &ref_n, sps[3].id);
	ref_insert(ref, &ref_n, sps[3].id, 5, 1);

	scene_unregister_sprite(&sps[2]);
	ref_remove(ref, &ref_n, sps[2].id);

	// Verify scene_to_json sorts lazily before scene_render is called!
	cJSON *arr = scene_to_json(false);
	assert(cJSON_GetArraySize(arr) == ref_n);
	for (int i = 0; i < ref_n; i++) {
		cJSON *item = cJSON_GetArrayItem(arr, i);
		assert(cJSON_GetObjectItem(item, "id")->valueint == ref[i].key_id);
	}
	cJSON_Delete(arr);
	assert(sprite_list_dirty == false);
	assert_scene_matches_ref(ref, ref_n);

	for (int i = 0; i < 6; i++)
		scene_unregister_sprite(&sps[i]);

	// 4. Stress test: 2500 sprites with reverse-Z inserts + pseudo-random Z mutations
	enum { N = 2500 };
	struct sprite *big = calloc(N, sizeof(*big));
	struct ref_node *big_ref = calloc(N, sizeof(*big_ref));
	int big_n = 0;
	uint32_t rng = 0x12345678u;
	for (int i = 0; i < N; i++) {
		int z = (N - i) % 37;
		int z2 = (i * 7) % 13;
		big[i].id = 1000 + i;
		big[i].z = z;
		big[i].z2 = z2;
		big[i].render = rec_render;
		scene_register_sprite(&big[i]);
		ref_insert(big_ref, &big_n, big[i].id, z, z2);
	}
	assert_scene_matches_ref(big_ref, big_n);

	for (int k = 0; k < 500; k++) {
		rng = rng * 1664525u + 1013904223u;
		int idx = (int)(rng % N);
		rng = rng * 1664525u + 1013904223u;
		int nz = (int)(rng % 25);
		rng = rng * 1664525u + 1013904223u;
		int nz2 = (int)(rng % 7);
		scene_set_sprite_z2(&big[idx], nz, nz2);
		ref_remove(big_ref, &big_n, big[idx].id);
		ref_insert(big_ref, &big_n, big[idx].id, nz, nz2);
	}
	assert_scene_matches_ref(big_ref, big_n);

	for (int i = 0; i < N; i++)
		scene_unregister_sprite(&big[i]);
	free(big);
	free(big_ref);
	printf("PASS: scene_deferred_z_sort\n");
}

static void assert_parts_sorted_matches_ref(const struct ref_node *ref, int n)
{
	parts_list_ensure_sorted(parts_current);
	assert(parts_current->z_dirty == false);
	int idx = 0;
	struct parts *p;
	PARTS_LIST_FOREACH(p) {
		assert(idx < n);
		assert(p->no == ref[idx].key_id);
		assert(p->sp.z == ref[idx].z && p->sp.z2 == ref[idx].z2);
		idx++;
	}
	assert(idx == n);
	idx = n - 1;
	PARTS_LIST_FOREACH_REVERSE(p) {
		assert(idx >= 0);
		assert(p->no == ref[idx].key_id);
		idx--;
	}
	assert(idx == -1);
}

static void test_parts_deferred_z_sort(void)
{
	parts_multi_controller = true;
	parts_current->background = false;
	enum { N = 1500 };
	struct parts *ps = calloc(N, sizeof(*ps));
	struct ref_node *ref = calloc(N, sizeof(*ref));
	int ref_n = 0;

	// Reverse controller/Z inserts with many ties
	for (int i = 0; i < N; i++) {
		ps[i].no = 1 + i;
		ps[i].controller_no = (N - i) % 5;
		ps[i].global.z = (i * 11) % 19;
		ps[i].sp.id = 1 + i;
		ps[i].sp.render = rec_render;
		parts_list_insert(&ps[i]);
		ref_insert(ref, &ref_n, ps[i].no, ps[i].controller_no, ps[i].global.z);
	}
	assert(parts_current->z_dirty == true);
	assert_parts_sorted_matches_ref(ref, ref_n);
	assert_scene_matches_ref(ref, ref_n);

	// No-op resort must NOT disturb equal-Z tie-breaking order
	int mid = N / 2;
	parts_list_resort(&ps[mid]);
	assert_parts_sorted_matches_ref(ref, ref_n);

	// 400 random Z & controller updates, then verify parts_list AND sprite_list match oracle
	uint32_t rng = 0xdeadbeefu;
	for (int k = 0; k < 400; k++) {
		rng = rng * 1664525u + 1013904223u;
		int idx = (int)(rng % N);
		rng = rng * 1664525u + 1013904223u;
		int nc = (int)(rng % 5);
		rng = rng * 1664525u + 1013904223u;
		int nz = (int)(rng % 19);
		if (ps[idx].controller_no == nc && ps[idx].global.z == nz)
			continue;
		ps[idx].controller_no = nc;
		ps[idx].global.z = nz;
		parts_list_resort(&ps[idx]);
		ref_remove(ref, &ref_n, ps[idx].no);
		ref_insert(ref, &ref_n, ps[idx].no, nc, nz);
	}
	assert_parts_sorted_matches_ref(ref, ref_n);
	assert_scene_matches_ref(ref, ref_n);

	for (int i = 0; i < N; i++)
		parts_list_remove(&ps[i]);
	free(ps);
	free(ref);
	printf("PASS: parts_deferred_z_sort\n");
}

int main(void)
{
	test_scene_deferred_z_sort();
	test_parts_deferred_z_sort();
	printf("Z_SORT_OK\n");
	return 0;
}
"""
    )


# =============================================================================
# Test 2: Dirty-Subtree Updates, Intrusive Scrollbar List, Part->Activity Back-Pointer
# =============================================================================

def build_parts_graph_harness() -> str:
    parts_c = ROOT / "src" / "parts" / "parts.c"
    activity_c = ROOT / "src" / "parts" / "activity.c"

    parts_extract = "\n\n".join(
        extract_c_function(parts_c, sig)
        for sig in (
            "static void parts_init(",
            "static struct parts *parts_alloc(",
            "void parts_component_dirty(",
            "static void dirty_list_remove(",
            "static int parts_get_sprite_z(",
            "static int parts_get_sprite_z2(",
            "static void parts_list_insert(",
            "static void parts_list_remove(",
            "void parts_list_resort(",
            "struct parts *parts_try_get(",
            "static int parts_v2_controller_root_id(",
            "static struct parts *parts_v2_controller_root(",
            "struct parts *parts_get(",
            "static Point calculate_offset(",
            "static void parts_common_recalculate_hitbox(",
            "void parts_recalculate_hitbox(",
            "SDL_FPoint parts_local_position(",
            "static void parts_apply_local_matrix(",
            "static void parts_apply_local_transform(",
            "static void parts_update_global_pos_mat(",
            "static void parts_update_global_pos(",
            "void parts_set_posf(",
            "void parts_set_global_pos(",
            "static void parts_update_global_show(",
            "void parts_set_show(",
            "void parts_set_dims(",
            "static void parts_release_internal(",
            "void parts_release(",
            "void parts_release_keep_activity(",
            "static bool parts_has_dirty_parent(",
            "static void parts_combine_params(",
            "static void parts_update_component_mat(",
            "static void parts_update_component(",
            "void PE_UpdateComponent(",
            "void parts_world_matrix(",
            "void PE_SetParentPartsNumber(",
            "struct parts_layout_box *parts_get_layout_box(",
        )
    )
    activity_extract = "\n\n".join(
        extract_c_function(activity_c, sig)
        for sig in (
            "static void free_activity_intents_and_funcs(",
            "static bool activity_name_eq(",
            "static struct activity *find_activity(",
            "static struct activity_part *find_part(",
            "bool PE_CreateActivity(",
            "bool PE_AddActivityParts(",
            "bool PE_RemoveActivityParts(",
            "bool PE_ReleaseActivity(",
            "void PE_ReleaseActivities(",
            "void parts_activity_on_part_released(",
            "bool PE_IsExistActivityPartsByNumber(",
        )
    )
    return (
        r"""
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "vm/page.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts_activity.h"
#include "parts_scrollbar.h"
#include "parts/parts_internal.h"

struct config config = { .view_width = 1280, .view_height = 720 };
static struct ain fake_ain = { .version = 14 };
struct ain *ain = &fake_ain;
bool parts_v2 = true;
bool parts_hierarchical_matrix = true;
bool parts_multi_controller = false;
bool parts_message_window_show = true;
uint64_t parts_render_gen = 1;

static struct parts_context live_context = {
	.list = TAILQ_HEAD_INITIALIZER(live_context.list),
	.dirty = TAILQ_HEAD_INITIALIZER(live_context.dirty),
	.scrollbars = TAILQ_HEAD_INITIALIZER(live_context.scrollbars),
	.next_free_no = 1000010000,
};
struct parts_context *parts_current = &live_context;
#define dirty_list (parts_current->dirty)
#define parts_table (parts_current->table)
#define root_pos (parts_current->origin)
#define PARTS_CG_UPLOAD_BUDGET_MS 6

static uint64_t v2_synced_render_gen = 0;
static struct parts_context *v2_synced_ctx = NULL;
static int v2_synced_view_w = 0;
static int v2_synced_view_h = 0;

static int g_scroll_msg_count = 0;
static int g_last_scroll_part = 0;
static int g_last_scroll_pos = -1;

// Stubs required by parts / scrollbar / layoutbox / activity
void scene_register_sprite(struct sprite *sp) { if (sp) sp->in_scene = true; }
void scene_unregister_sprite(struct sprite *sp) { if (sp) sp->in_scene = false; }
void scene_set_sprite_z2(struct sprite *sp, int z, int z2) { if (sp) { sp->z = z; sp->z2 = z2; } }
bool scene_sprite_check_z_order(struct sprite *sp, int z, int z2) { (void)sp; (void)z; (void)z2; return true; }
void parts_sprite_render(struct sprite *sp) { (void)sp; }
cJSON *parts_sprite_to_json(struct sprite *sp, bool v) { (void)sp; (void)v; return NULL; }
void parts_engine_dirty(void) { parts_render_gen++; }
void parts_dirty(struct parts *p) { parts_render_gen++; if (p) parts_mark_transform_dirty(p); }
void parts_cg_async_drain_ready(int ms) { (void)ms; }
void parts_input_reset_part(struct parts *p) { (void)p; }
void parts_state_reset(struct parts_state *s, enum parts_type t) { memset(s, 0, sizeof(*s)); s->type = t; }
void parts_state_free(struct parts_state *s) { memset(s, 0, sizeof(*s)); }
void parts_widget_free(struct parts *p) { (void)p; }
void parts_panel_free(struct parts *p) { (void)p; }
void parts_message_window_free(struct parts *p) { (void)p; }
void parts_clear_motion(struct parts *p) { (void)p; }
bool parts_flat_is_origin_centered(const struct parts_flat *f) { (void)f; return false; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
static void parts_change_controller(struct parts *p, int idx) { p->controller_no = idx; }
void mainex_v12_unregister_activity(int id) { (void)id; }
struct page *array_pushback(struct page *a, union vm_value v, enum ain_data_type t, int st) {
	(void)v; (void)t; (void)st; return a;
}
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
const char *parts_utf8_to_cjk_literal_enc(const char *s, bool gbk) { (void)gbk; return s; }
const char *parts_utf8_to_cjk_literal(const char *s) { return s; }
bool parts_flat_load(struct parts *p, struct parts_flat *f, struct string *n) { (void)p; (void)f; (void)n; return false; }
bool parts_cg_set(struct parts *p, struct parts_cg *c, struct string *n) { (void)p; (void)c; (void)n; return false; }
bool parts_state_update(struct parts_state *s, int e) { (void)s; (void)e; return false; }
void gfx_init_texture_rgba(Texture *t, int w, int h, SDL_Color c) { (void)c; t->w = w; t->h = h; t->handle = 1; }
int PE_GetPartsWidth(int no, int state) {
	struct parts *p = parts_try_get(no);
	return p ? p->states[state - 1].common.w : 0;
}
int PE_GetPartsHeight(int no, int state) {
	struct parts *p = parts_try_get(no);
	return p ? p->states[state - 1].common.h : 0;
}
void parts_msg_push(struct parts *p, int type, const char *fmt, ...) {
	(void)fmt;
	if (type == PARTS_MSG_SCROLL && p && p->scrollbar) {
		g_scroll_msg_count++;
		g_last_scroll_part = p->no;
		g_last_scroll_pos = p->scrollbar->pos;
	}
}

// Forward declarations for mutually recursive functions
void parts_do_layout(struct parts *parts);
void parts_update_layout_tree(struct parts *parts);
void parts_scrollbar_free(struct parts *parts);
void parts_scrollbar_update_links(void);
void parts_activity_on_part_released(int no);
void parts_world_matrix(struct parts *parts, mat4 out);
void parts_release(int parts_no);
void parts_release_keep_activity(int parts_no);

struct activity_part {
	struct string *name;
	int no;
	bool closed, locked;
	struct activity_part *next;
};
struct activity_intent {
	struct string *src;
	int nr_dests;
	struct string **dests;
	int type;
	struct activity_intent *next;
};
struct activity_func {
	struct string *part_name;
	int state;
	struct string *id;
	struct string *func;
	struct activity_func *next;
};
struct activity {
	struct string *name, *background, *ex_text;
	struct activity_part *parts;
	struct activity_intent *intents;
	struct activity_func *funcs;
	int ex_id, nr_keys, *keys;
	struct activity *next;
};
static struct activity *activities = NULL;

#define PARTS_PARAMS_INITIALIZER (struct parts_params) { \
	.z = 1, \
	.pos = { 0, 0 }, \
	.show = true, \
	.alpha = 255, \
	.scale = { 1.0f, 1.0f }, \
	.rotation = { 0.0f, 0.0f, 0.0f }, \
	.add_color = { 0, 0, 0, 0 }, \
	.multiply_color = { 255, 255, 255, 255 } \
}

"""
        + parts_extract
        + "\n"
        + activity_extract
        + r"""

#include "parts/layoutbox.c"
#include "parts/scrollbar.c"

static void test_dirty_subtree_and_layout(void)
{
	// Root container with two independent layoutbox subtrees: static_box (200) and dyn_box (300)
	struct parts *root = parts_get(100);
	parts_get_layout_box(root)->layout_type = PARTS_LAYOUT_FREE;

	struct parts *static_box = parts_get(200);
	PE_SetParentPartsNumber(200, 100);
	PE_SetLayoutBoxLayoutType(200, PARTS_LAYOUT_HORIZONTAL);
	parts_set_posf(static_box, (SDL_FPoint){ 10.f, 20.f });

	struct parts *s_children[40];
	for (int i = 0; i < 40; i++) {
		s_children[i] = parts_get(201 + i);
		PE_SetParentPartsNumber(201 + i, 200);
		parts_set_dims(s_children[i], &s_children[i]->states[0].common, 20, 30);
	}

	struct parts *dyn_box = parts_get(300);
	PE_SetParentPartsNumber(300, 100);
	PE_SetLayoutBoxLayoutType(300, PARTS_LAYOUT_HORIZONTAL);
	parts_set_posf(dyn_box, (SDL_FPoint){ 50.f, 100.f });

	struct parts *d1 = parts_get(301);
	struct parts *d2 = parts_get(302);
	PE_SetParentPartsNumber(301, 300);
	PE_SetParentPartsNumber(302, 300);
	parts_set_dims(d1, &d1->states[0].common, 40, 20);
	parts_set_dims(d2, &d2->states[0].common, 30, 20);

	PE_UpdateComponent(16);
	assert(!root->subtree_dirty && !static_box->subtree_dirty && !dyn_box->subtree_dirty);
	assert(fabsf(d2->committed_matrix[3][0] - 90.f) < 1e-4f); // 50 + 40
	assert(fabsf(s_children[39]->committed_matrix[3][0] - (10.f + 39 * 20.f)) < 1e-4f);
	uint64_t static_gen_before = s_children[39]->world_matrix_gen;

	// Mutate ONLY d1's width -> dyn_box and root become dirty, static_box stays clean!
	parts_set_dims(d1, &d1->states[0].common, 80, 20);
	assert(d1->transform_dirty && dyn_box->subtree_dirty && root->subtree_dirty);
	assert(!static_box->transform_dirty && !static_box->subtree_dirty);

	PE_UpdateComponent(16);
	// d2 shifted from 90 to 130 (50 + 80)!
	assert(fabsf(d2->committed_matrix[3][0] - 130.f) < 1e-4f);
	// static_box subtree was SKIPPED during PE_UpdateComponent (gen unchanged)!
	assert(s_children[39]->world_matrix_gen == static_gen_before);
	// Yet parts_world_matrix() still returns exact cached matrix for skipped static nodes!
	mat4 wm;
	parts_world_matrix(s_children[39], wm);
	assert(fabsf(wm[3][0] - (10.f + 39 * 20.f)) < 1e-4f);
	assert(s_children[39]->world_matrix_gen == parts_render_gen);

	// Margin change on d1 MUST invalidate parent layoutbox!
	PE_SetComponentMargin(301, 0, 0, 5, 10);
	assert(d1->transform_dirty && dyn_box->subtree_dirty);
	PE_UpdateComponent(16);
	assert(fabsf(d2->committed_matrix[3][0] - 145.f) < 1e-4f); // 50 + (5 + 80 + 10)

	// Releasing d1 MUST invalidate dyn_box so d2 snaps back to x=50!
	parts_release(301);
	assert(dyn_box->transform_dirty && dyn_box->subtree_dirty);
	PE_UpdateComponent(16);
	assert(fabsf(d2->committed_matrix[3][0] - 50.f) < 1e-4f);

	// Global root_pos change sets full_tree_dirty -> updates static_box too!
	parts_set_global_pos((Point){ 100, 200 });
	PE_UpdateComponent(16);
	assert(fabsf(s_children[0]->committed_matrix[3][0] - 110.f) < 1e-4f);
	assert(fabsf(s_children[0]->committed_matrix[3][1] - 220.f) < 1e-4f);
	parts_set_global_pos((Point){ 0, 0 });
	PE_UpdateComponent(16);

	// Attaching a newly-created (already subtree_dirty) child under an already-clean parent
	// MUST propagate subtree_dirty up through the clean ancestor chain!
	assert(!root->subtree_dirty && !dyn_box->subtree_dirty);
	struct parts *late_child = parts_get(399);
	assert(late_child->subtree_dirty);
	late_child->parent = dyn_box;
	TAILQ_INSERT_TAIL(&dyn_box->children, late_child, child_list_entry);
	parts_mark_subtree_dirty(late_child);
	assert(dyn_box->subtree_dirty && root->subtree_dirty);
	parts_set_dims(late_child, &late_child->states[0].common, 25, 20);
	PE_UpdateComponent(16);
	assert(!root->subtree_dirty && !dyn_box->subtree_dirty && !late_child->subtree_dirty);
	assert(fabsf(late_child->committed_matrix[3][0] - 80.f) < 1e-4f); // 50 + d2(30)
	parts_release(399);
	PE_UpdateComponent(16);
	printf("PASS: dirty_subtree_and_layout\n");
}

static void test_intrusive_scrollbar_list(void)
{
	// Add 1000 non-scrollbar parts + 3 scrollbars
	for (int i = 1000; i < 2000; i++)
		parts_get(i);

	PE_SetVScrollbarSize(5001, 20, 200);
	PE_SetVScrollbarTotalSize(5001, 500);
	PE_SetVScrollbarViewSize(5001, 100);
	PE_SetHScrollbarSize(5002, 200, 20);
	PE_SetVSliderBarSize(5003, 20, 100);

	// Count items in intrusive scrollbar list: MUST be exactly 3 (not 1000+)!
	int sb_cnt = 0;
	struct parts *p;
	TAILQ_FOREACH(p, &parts_current->scrollbars, scrollbar_list_entry) {
		assert(p->scrollbar != NULL && p->in_scrollbar_list);
		sb_cnt++;
	}
	assert(sb_cnt == 3);

	// Scroll-linked child must update when scrollbar moves (via full_tree_dirty)!
	struct parts *linked = parts_get(5010);
	parts_set_posf(linked, (SDL_FPoint){ 0.f, 100.f });
	PE_SetComponentScrollPosYLinkNumber(5010, 5001);
	PE_UpdateComponent(16);
	assert(fabsf(linked->committed_matrix[3][1] - 100.f) < 1e-4f);

	g_scroll_msg_count = 0;
	PE_SetVScrollbarScrollPos(5001, 75);
	assert(parts_current->full_tree_dirty == true);
	PE_UpdateComponent(16);
	assert(fabsf(linked->committed_matrix[3][1] - 25.f) < 1e-4f); // 100 - 75
	parts_scrollbar_notify_changes();
	assert(g_scroll_msg_count >= 1);
	assert(g_last_scroll_part == 5001 && g_last_scroll_pos == 75);

	// Link total size to a target part and verify parts_scrollbar_update_links updates via intrusive list
	struct parts *content = parts_get(5020);
	parts_set_dims(content, &content->states[0].common, 100, 800);
	PE_SetVScrollTotalSizeLinkNumber(5001, 5020);
	parts_scrollbar_update_links();
	assert(PE_GetVScrollbarTotalSize(5001) == 800);

	// Release 2 scrollbars -> intrusive list shrinks cleanly to 1 and linked component snaps back to y=100!
	parts_release(5001);
	assert(parts_current->full_tree_dirty == true);
	PE_UpdateComponent(16);
	assert(fabsf(linked->committed_matrix[3][1] - 100.f) < 1e-4f);
	parts_release(5002);
	sb_cnt = 0;
	TAILQ_FOREACH(p, &parts_current->scrollbars, scrollbar_list_entry) {
		assert(p->no == 5003);
		sb_cnt++;
	}
	assert(sb_cnt == 1);
	parts_release(5003);
	assert(TAILQ_EMPTY(&parts_current->scrollbars));
	printf("PASS: intrusive_scrollbar_list\n");
}

static void test_activity_backpointer_and_reuse(void)
{
	// 1. Create 25 activities x 40 parts = 1000 bound parts
	char aname[32], pname[32];
	for (int a = 0; a < 25; a++) {
		snprintf(aname, sizeof(aname), "act_%d", a);
		struct string *sa = cstr_to_string(aname);
		assert(PE_CreateActivity(sa));
		for (int j = 0; j < 40; j++) {
			int no = 10000 + a * 100 + j;
			snprintf(pname, sizeof(pname), "p_%d", j);
			struct string *sp = cstr_to_string(pname);
			assert(PE_AddActivityParts(sa, sp, no));
			struct parts *part = parts_try_get(no);
			assert(part && part->activity_bind_count == 1 && part->activity_owner != NULL);
			assert(part->activity_owner != PARTS_ACTIVITY_MULTI);
			free_string(sp);
		}
		free_string(sa);
	}
	assert(parts_current->activity_unlinked_binds == 0);

	// 2. O(1) membership check (hit, wrong activity, unbound)
	struct string *sa0 = cstr_to_string("act_0");
	struct string *sa1 = cstr_to_string("act_1");
	assert(PE_IsExistActivityPartsByNumber(sa0, 10000) == true);
	assert(PE_IsExistActivityPartsByNumber(sa1, 10000) == false);
	parts_get(19999); // unbound
	assert(PE_IsExistActivityPartsByNumber(sa0, 19999) == false);

	// 3. Direct parts_release on single-activity part detaches via O(1) owner back-pointer
	parts_release(10005);
	assert(PE_IsExistActivityPartsByNumber(sa0, 10005) == false);
	assert(parts_current->activity_unlinked_binds == 0);

	// 4. Multi-activity shared part (PARTS_ACTIVITY_MULTI)
	struct string *shared_name = cstr_to_string("shared_slot");
	assert(PE_AddActivityParts(sa1, shared_name, 10000));
	struct parts *shared_p = parts_try_get(10000);
	assert(shared_p->activity_bind_count == 2 && shared_p->activity_owner == PARTS_ACTIVITY_MULTI);
	assert(PE_IsExistActivityPartsByNumber(sa0, 10000) == true);
	assert(PE_IsExistActivityPartsByNumber(sa1, 10000) == true);
	assert(PE_RemoveActivityParts(sa1, shared_name) == true);
	assert(shared_p->activity_bind_count == 1);
	assert(PE_IsExistActivityPartsByNumber(sa1, 10000) == false);
	assert(PE_IsExistActivityPartsByNumber(sa0, 10000) == true);
	free_string(shared_name);

	// 5. Dohna Dohna part-reuse: parts_release_keep_activity + parts_get + later parts_release
	parts_release_keep_activity(10001);
	assert(parts_try_get(10001) == NULL);
	assert(parts_current->activity_unlinked_binds == 1);
	assert(PE_IsExistActivityPartsByNumber(sa0, 10001) == true);
	struct parts *reloaded = parts_get(10001);
	assert(reloaded->activity_bind_count == 0);
	assert(PE_IsExistActivityPartsByNumber(sa0, 10001) == true);
	// Now release reloaded part -> must detach from act_0 and clear activity_unlinked_binds!
	parts_release(10001);
	assert(PE_IsExistActivityPartsByNumber(sa0, 10001) == false);
	assert(parts_current->activity_unlinked_binds == 0);

	// 6. Release all activities -> clean zero state
	PE_ReleaseActivities();
	assert(activities == NULL);
	assert(parts_current->activity_unlinked_binds == 0);
	free_string(sa0);
	free_string(sa1);
	printf("PASS: activity_backpointer_and_reuse\n");
}

int main(void)
{
	parts_table = ht_create(4096);
	test_dirty_subtree_and_layout();
	test_intrusive_scrollbar_list();
	test_activity_backpointer_and_reuse();
	printf("PARTS_GRAPH_OK\n");
	return 0;
}
"""
    )


# =============================================================================
# Test 3: Ring-Buffered quad_batch & Affine parts_render_texture_deform (Mesa GLES 3.0)
# =============================================================================

QUAD_RING_GLES_HARNESS = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/private.h"
#include "gfx/font.h"
#include "gfx/shader_cache.h"
#include "sact.h"
#include "scene.h"
#include "sprite.h"
#include "reign.h"
#include "xsystem4.h"
#include "parts.h"
#include "parts/parts_internal.h"

struct config config = {
	.game_name = "wave4-quad-ring-gles",
	.view_width = 384,
	.view_height = 256,
	.text_x_scale = 1.0f,
};
struct ain *ain = NULL;
bool game_evenicle_rance_cn = false;
bool game_okusama = false;
bool parts_v2 = true;
bool parts_hierarchical_matrix = true;
bool parts_multi_controller = false;
bool parts_message_window_show = true;
bool gfx_text_advance_edges = true;
bool scene_is_dirty = false;

static struct parts_context g_ctx = {
	.list = TAILQ_HEAD_INITIALIZER(g_ctx.list),
	.dirty = TAILQ_HEAD_INITIALIZER(g_ctx.dirty),
	.scrollbars = TAILQ_HEAD_INITIALIZER(g_ctx.scrollbars),
};
struct parts_context *parts_current = &g_ctx;

void modifier_on_frame(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct sact_sprite *sact_try_get_sprite(int sp) { (void)sp; return NULL; }
struct texture *sprite_get_texture(struct sact_sprite *sp) { (void)sp; return NULL; }
struct RE_plugin *RE_get_plugin(int p) { (void)p; return NULL; }
void parts_text_box_set_display(struct parts *p, const char *c) { (void)p; (void)c; }
void parts_widget_get_size(struct parts *p, int *w, int *h) { (void)p; *w = 0; *h = 0; }
int parts_scrollbar_range(struct parts_scrollbar *s) { (void)s; return 0; }
int parts_scrollbar_skin_state(struct parts_scrollbar *s, int piece) { (void)s; (void)piece; return 0; }
void parts_scrollbar_rects(struct parts *p, Rectangle rects[4]) { (void)p; memset(rects, 0, sizeof(Rectangle) * 4); }
void parts_flat_clear_emitter_births(struct flat_layer_state *s) { (void)s; }
struct flat_emitter_birth *parts_flat_get_emitter_birth(struct flat_layer_state *s,
		const struct flat_timeline *tl, int idx, int frame, unsigned inst, bool c) {
	(void)s; (void)tl; (void)idx; (void)frame; (void)inst; (void)c; return NULL;
}
unsigned parts_flat_key_count(const struct flat_timeline *tl, int frame) { (void)tl; (void)frame; return 0; }
const struct flat_key_data_graphic *parts_flat_key(const struct flat_timeline *tl, int frame, unsigned inst) {
	(void)tl; (void)frame; (void)inst; return NULL;
}
int parts_flat_find_library(struct flat *fl, const char *n) { (void)fl; (void)n; return -1; }
int parts_flat_stop_motion_get_cg_lib(struct parts_flat *f, int sm, int loc) { (void)f; (void)sm; (void)loc; return -1; }
void parts_flat_foreach_emitter_particle(struct parts_flat *f, int idx, const struct flat_timeline *tl,
		unsigned inst, int bf, int age, int fc, flat_emitter_particle_fn fn, void *ud) {
	(void)f; (void)idx; (void)tl; (void)inst; (void)bf; (void)age; (void)fc; (void)fn; (void)ud;
}
void parts_flat_build_layer_matrix(const struct flat_key_data_graphic *k, vec2 pos,
		bool ur, bool us, bool uo, bool rl, bool rt, mat4 out) {
	(void)k; (void)pos; (void)ur; (void)us; (void)uo; (void)rl; (void)rt; glm_mat4_identity(out);
}
void parts_flat_build_emitter_base_matrix(const struct flat_emitter *em,
		const struct flat_key_stack *stack, mat4 out) {
	(void)em; (void)stack; glm_mat4_identity(out);
}
void parts_flat_emitter_resolve_layer(const struct flat_emitter *em,
		const struct flat_key_data_graphic *k, float pa, float la,
		struct flat_emitter_layer_effective *out) {
	(void)em; (void)k; (void)pa; (void)la; memset(out, 0, sizeof(*out));
}
void parts_component_dirty(struct parts *p) { (void)p; }
void parts_set_surface_area(struct parts *p, struct parts_common *c, int x, int y, int w, int h) {
	(void)p; c->surface_area = (Rectangle){ x, y, w, h };
}
void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) {
	(void)p; c->w = w; c->h = h;
}
void parts_recalculate_hitbox(struct parts *p) { (void)p; }
bool parts_build_construction_process(struct parts *p, struct parts_construction_process *c) { (void)p; (void)c; return false; }
void parts_cg_ensure_loaded(struct parts *p, struct parts_cg *cg) { (void)p; (void)cg; }
void parts_widget_render(struct parts *p, int s) { (void)p; (void)s; }
void parts_panel_render(struct parts *p, int s) { (void)p; (void)s; }
bool parts_flash_is_loaded(struct parts_flash *f) { (void)f; return false; }
void parts_flash_render(struct parts *p, struct parts_flash *f) { (void)p; (void)f; }
void parts_movie_render(struct parts *p, struct parts_movie *m) { (void)p; (void)m; }
bool parts_is_visible(struct parts *p) { return p && p->global.show && p->global.alpha > 0; }
struct parts_state *parts_display_state(struct parts *p) { return &p->states[p->state]; }
void parts_world_matrix(struct parts *p, mat4 out) {
	glm_mat4_identity(out);
	glm_translate(out, (vec3){ p->local.pos.x, p->local.pos.y, 0.0f });
	if (p->local.rotation.z != 0.0f)
		glm_rotate_z(out, glm_rad(p->local.rotation.z), out);
	glm_scale(out, (vec3){ p->local.scale.x, p->local.scale.y, 1.0f });
}
static struct parts *g_clipper_part = NULL;
struct parts *parts_try_get(int no) {
	if (g_clipper_part && g_clipper_part->no == no)
		return g_clipper_part;
	return NULL;
}
void parts_text_ensure_glyph_ready(struct parts_text_char *ch, struct text_style *ts, bool edge) {
	(void)ch; (void)ts; (void)edge;
}
void parts_text_touch_glyph(struct parts_text_char *ch) { (void)ch; }
bool parts_text_has_atlas_backing(const struct parts_text_char *ch) { (void)ch; return false; }
int parts_get_modifier_font_scale(void) { return 100; }
int gfx_get_letter_spacing_pct(void) { return 100; }
int gfx_get_line_spacing_pct(void) { return 100; }
float gfx_scale_line_pitch(float pitch) { return pitch; }
int gfx_overflow_guard_enabled(void) { return 1; }
bool parts_flat_emitter_get_align_offset(struct parts_flat *f, int idx, vec2 out) {
	(void)f; (void)idx; out[0] = out[1] = 0.0f; return false;
}

// Wrap GL buffer/draw calls to prove ring-buffered glBufferSubData & zero per-flush glBufferData
static int g_draw_calls = 0;
static int g_buffer_data_calls = 0;
static int g_buffer_sub_data_calls = 0;
static GLuint g_last_array_buf = 0;
static GLuint g_subdata_vbos[64];
static int g_nr_subdata_vbos = 0;

void __real_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices);
void __wrap_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) {
	g_draw_calls++;
	__real_glDrawElements(mode, count, type, indices);
}
void __real_glBindBuffer(GLenum target, GLuint buffer);
void __wrap_glBindBuffer(GLenum target, GLuint buffer) {
	if (target == GL_ARRAY_BUFFER)
		g_last_array_buf = buffer;
	__real_glBindBuffer(target, buffer);
}
void __real_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage);
void __wrap_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage) {
	if (target == GL_ARRAY_BUFFER)
		g_buffer_data_calls++;
	__real_glBufferData(target, size, data, usage);
}
void __real_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data);
void __wrap_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data) {
	if (target == GL_ARRAY_BUFFER) {
		g_buffer_sub_data_calls++;
		if (g_nr_subdata_vbos < 64)
			g_subdata_vbos[g_nr_subdata_vbos++] = g_last_array_buf;
	}
	__real_glBufferSubData(target, offset, size, data);
}

#include "parts/render.c"

static Texture make_pattern_tex(int w, int h, int seed)
{
	uint8_t *px = calloc((size_t)w * (size_t)h, 4);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			uint8_t *p = px + ((size_t)y * (size_t)w + (size_t)x) * 4;
			p[0] = (uint8_t)((seed * 37 + x * 5) & 255);
			p[1] = (uint8_t)((seed * 71 + y * 7) & 255);
			p[2] = (uint8_t)((220 - x * 3 + seed * 19) & 255);
			p[3] = (uint8_t)(64 + ((x + y + seed) * 13) % 192);
		}
	}
	Texture t = {0};
	gfx_init_texture_with_pixels(&t, w, h, px);
	free(px);
	return t;
}

static uint8_t *render_sprites(Texture *dst, Texture *src, int count, int draw_filter,
		int deform, int clipper_no, bool use_quad_batch, int *calls_out, int *bufdata_out, int *subdata_out)
{
	GLuint saved_prog = quad_shader.program;
	if (!use_quad_batch)
		quad_shader.program = 0;

	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, dst, 0, 0, dst->w, dst->h);
	glClearColor(0.25f, 0.35f, 0.45f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT);

	g_draw_calls = 0;
	g_buffer_data_calls = 0;
	g_buffer_sub_data_calls = 0;

	parts_render_pass_begin();
	for (int i = 0; i < count; i++) {
		mat4 mw = GLM_MAT4_IDENTITY_INIT;
		float px = 12.0f + (float)((i % 8) * 42);
		float py = 12.0f + (float)((i / 8) * 52);
		glm_translate(mw, (vec3){ px, py, 0.0f });
		if (i % 3 == 1)
			glm_rotate_z(mw, glm_rad(15.0f * (float)(i % 5)), mw);
		glm_scale(mw, (vec3){ (float)src->w, (float)src->h, 1.0f });
		Rectangle crop = (i % 2 == 0)
			? (Rectangle){ 0, 0, src->w, src->h }
			: (Rectangle){ 4, 4, src->w - 8, src->h - 8 };
		vec3 add_c = { 0.05f * (float)(i % 3), -0.02f * (float)(i % 2), 0.04f };
		vec3 mul_c = { 0.9f, 0.85f, 0.95f };
		float alpha = 0.65f + 0.05f * (float)(i % 7);
		parts_render_texture_deform(src, mw, &crop, deform, alpha, add_c, mul_c, draw_filter, clipper_no);
	}
	parts_render_pass_end();
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);

	quad_shader.program = saved_prog;
	if (calls_out) *calls_out = g_draw_calls;
	if (bufdata_out) *bufdata_out = g_buffer_data_calls;
	if (subdata_out) *subdata_out = g_buffer_sub_data_calls;
	uint8_t *px = gfx_get_pixels(dst);
	assert(glGetError() == GL_NO_ERROR);
	return px;
}

int main(void)
{
	gfx_init();
	gfx_draw_init();
	parts_render_init();

	// 1. Verify ring of PARTS_QUAD_VBO_RING_SIZE distinct VAOs and VBOs
	assert(quad_shader.program != 0);
	assert(quad_shader.ebo != 0);
	for (int i = 0; i < PARTS_QUAD_VBO_RING_SIZE; i++) {
		assert(quad_shader.vaos[i] != 0 && quad_shader.vbos[i] != 0);
		for (int j = 0; j < i; j++) {
			assert(quad_shader.vaos[i] != quad_shader.vaos[j]);
			assert(quad_shader.vbos[i] != quad_shader.vbos[j]);
		}
	}

	Texture dst = {0};
	gfx_init_texture_rgba(&dst, config.view_width, config.view_height, (SDL_Color){0, 0, 0, 255});
	Texture tex_a = make_pattern_tex(32, 32, 1);
	Texture tex_b = make_pattern_tex(32, 32, 2);

	// 2. 32 affine sprites with same texture -> 1 draw call, 0 glBufferData, 1 glBufferSubData,
	//    bit-for-bit identical to unbatched parts_shader across all 4 draw filters!
	const int filters[4] = {
		PARTS_DRAW_FILTER_NORMAL,
		PARTS_DRAW_FILTER_ADDITIVE,
		PARTS_DRAW_FILTER_MULTIPLY,
		PARTS_DRAW_FILTER_SCREEN,
	};
	for (int fi = 0; fi < 4; fi++) {
		int c_b = 0, bd_b = 0, sd_b = 0;
		int c_u = 0, bd_u = 0, sd_u = 0;
		uint8_t *px_b = render_sprites(&dst, &tex_a, 32, filters[fi], 0, 0, true, &c_b, &bd_b, &sd_b);
		uint8_t *px_u = render_sprites(&dst, &tex_a, 32, filters[fi], 0, 0, false, &c_u, &bd_u, &sd_u);
		assert(c_b == 1 && c_u == 32);
		assert(bd_b == 0 && sd_b == 1);
		assert(memcmp(px_b, px_u, (size_t)dst.w * (size_t)dst.h * 4) == 0);
		free(px_b);
		free(px_u);
	}
	printf("PASS: affine_parts_batching_all_4_filters\n");

	// 3. Alpha clipper parity
	struct parts clipper = {0};
	clipper.no = 777;
	clipper.local.pos = (SDL_FPoint){ 30.0f, 30.0f };
	clipper.local.scale.x = 1.0f;
	clipper.local.scale.y = 1.0f;
	clipper.local.show = true;
	clipper.local.alpha = 255;
	clipper.global = clipper.local;
	clipper.states[0].type = PARTS_CG;
	clipper.states[0].common.w = 220;
	clipper.states[0].common.h = 160;
	clipper.states[0].common.texture = make_pattern_tex(220, 160, 5);
	g_clipper_part = &clipper;
	parts_render_gen++;
	{
		int c_b = 0, c_u = 0;
		uint8_t *px_b = render_sprites(&dst, &tex_a, 16, PARTS_DRAW_FILTER_NORMAL, 0, 777, true, &c_b, NULL, NULL);
		uint8_t *px_u = render_sprites(&dst, &tex_a, 16, PARTS_DRAW_FILTER_NORMAL, 0, 777, false, &c_u, NULL, NULL);
		assert(c_b == 1 && c_u > 1);
		assert(memcmp(px_b, px_u, (size_t)dst.w * (size_t)dst.h * 4) == 0);
		free(px_b);
		free(px_u);
	}
	g_clipper_part = NULL;
	gfx_delete_texture(&clipper.states[0].common.texture);
	printf("PASS: affine_parts_alpha_clipper_parity\n");

	// 4. Verify VBO ring rotates cleanly across 12 consecutive flushes with ZERO glBufferData calls!
	g_nr_subdata_vbos = 0;
	g_buffer_data_calls = 0;
	g_buffer_sub_data_calls = 0;
	GLuint fbo = gfx_set_framebuffer(GL_DRAW_FRAMEBUFFER, &dst, 0, 0, dst.w, dst.h);
	parts_render_pass_begin();
	for (int i = 0; i < 12; i++) {
		Texture *t = (i & 1) ? &tex_b : &tex_a;
		mat4 mw = MAT4(32, 0, 0, (float)(i * 20),  0, 32, 0, 10,  0, 0, 1, 0,  0, 0, 0, 1);
		Rectangle r = { 0, 0, 32, 32 };
		vec3 add_c = { 0, 0, 0 }, mul_c = { 1, 1, 1 };
		parts_render_texture_deform(t, mw, &r, 0, 1.0f, add_c, mul_c, PARTS_DRAW_FILTER_NORMAL, 0);
	}
	parts_render_pass_end();
	gfx_reset_framebuffer(GL_DRAW_FRAMEBUFFER, fbo);
	assert(g_buffer_data_calls == 0);
	assert(g_buffer_sub_data_calls == 12);
	assert(g_nr_subdata_vbos == 12);
	// Every consecutive slot rotates through the ring and wraps cleanly after PARTS_QUAD_VBO_RING_SIZE
	for (int i = 0; i < PARTS_QUAD_VBO_RING_SIZE; i++) {
		assert(g_subdata_vbos[i] == g_subdata_vbos[i + PARTS_QUAD_VBO_RING_SIZE]);
		for (int j = 0; j < i; j++)
			assert(g_subdata_vbos[i] != g_subdata_vbos[j]);
	}
	printf("PASS: quad_batch_vbo_ring_rotation\n");

	// 5. GL context-loss reset cleanly recreates ring VBOs/VAOs and preserves pixel-exact output
	parts_render_on_gl_reset(NULL);
	assert(quad_shader.vbo_ring_idx == 0);
	for (int i = 0; i < PARTS_QUAD_VBO_RING_SIZE; i++)
		assert(quad_shader.vaos[i] != 0 && quad_shader.vbos[i] != 0);
	{
		int c_b = 0, c_u = 0;
		uint8_t *px_b = render_sprites(&dst, &tex_a, 12, PARTS_DRAW_FILTER_NORMAL, 0, 0, true, &c_b, NULL, NULL);
		uint8_t *px_u = render_sprites(&dst, &tex_a, 12, PARTS_DRAW_FILTER_NORMAL, 0, 0, false, &c_u, NULL, NULL);
		assert(c_b == 1 && c_u == 12);
		assert(memcmp(px_b, px_u, (size_t)dst.w * (size_t)dst.h * 4) == 0);
		free(px_b);
		free(px_u);
	}
	printf("PASS: quad_batch_gl_reset_recovery\n");

	gfx_delete_texture(&tex_a);
	gfx_delete_texture(&tex_b);
	gfx_delete_texture(&dst);
	printf("QUAD_RING_GLES_OK\n");
	return 0;
}
"""


# =============================================================================
# Test 4: GL_R8 Shelf-Packed Font Glyph Atlas & Batched Text Run (Mesa GLES 3.0)
# =============================================================================

FONT_ATLAS_GLES_HARNESS = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/fnl.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "gfx/gfx.h"
#include "gfx/font.h"
#include "gfx/private.h"
#include "gfx/shader_cache.h"
#include "xsystem4.h"

struct config config = {
	.game_name = "wave4-font-atlas-gles",
	.view_width = 512,
	.view_height = 256,
	.text_x_scale = 1.0f,
	.font_paths = {
		[FONT_GOTHIC] = XSYS4_DATA_DIR "/fonts/VL-Gothic-Regular.ttf",
		[FONT_MINCHO] = XSYS4_DATA_DIR "/fonts/HanaMinA.ttf",
	},
};
static struct ain fake_ain = { .version = 14 };
struct ain *ain = &fake_ain;
bool game_rance02_mg = false;
bool game_rance6_mg = false;
bool game_rance7_mg = false;
bool game_rance8_mg = false;
bool game_rance01_mg = false;
bool game_rance03_mg = false;
bool game_evenicle_rance_cn = false;
bool game_okusama = false;
bool game_evenicle2 = false;
bool game_evenicle2_rance = false;
bool game_evenicle = false;
bool game_evenicle_rance = false;
bool game_evenicle_gaiden = false;
bool game_ixseal = false;
bool game_oyakorankan = false;
bool game_tsumamigui3 = false;
bool game_tsumamigui3_jun = false;
bool game_tsumamigui3_ntr = false;
bool game_haharanman = false;
bool game_rance01 = false;
bool game_rance03 = false;
bool game_rance8 = false;
bool game_rance9 = false;
bool game_night_remaster = false;
bool scene_is_dirty = false;
struct text_style text_sprite_ts = {0};

void modifier_on_frame(void) {}
void icon_init(void) {}
void icon_fini(void) {}
struct fnl *fnl_open(const char *path) { (void)path; return NULL; }
struct font *fnl_font_load(struct fnl *lib, unsigned index) { (void)lib; (void)index; return NULL; }
void fnl_font_free(struct font *font) { (void)font; }
void fnl_free(struct fnl *lib) { (void)lib; }
unsigned fnl_char_to_index(uint16_t code) { (void)code; return 0; }
bool text_inject_is_enabled(void) { return false; }

// GL instrumentation
static int g_draw_elements_calls = 0;
static int g_r8_tex_image_calls = 0;
static int g_r8_tex_sub_image_calls = 0;
static int g_last_unpack_align_on_subimage = -1;
static int g_array_buf_data_calls = 0;
static int g_array_buf_subdata_calls = 0;

void __real_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices);
void __wrap_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) {
	g_draw_elements_calls++;
	__real_glDrawElements(mode, count, type, indices);
}
void __real_glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width,
		GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels);
void __wrap_glTexImage2D(GLenum target, GLint level, GLint internalformat, GLsizei width,
		GLsizei height, GLint border, GLenum format, GLenum type, const void *pixels) {
	if (internalformat == GL_R8)
		g_r8_tex_image_calls++;
	__real_glTexImage2D(target, level, internalformat, width, height, border, format, type, pixels);
}
void __real_glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
		GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels);
void __wrap_glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
		GLsizei width, GLsizei height, GLenum format, GLenum type, const void *pixels) {
	if (format == GL_RED && type == GL_UNSIGNED_BYTE) {
		g_r8_tex_sub_image_calls++;
		GLint align = 0;
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
		g_last_unpack_align_on_subimage = (int)align;
	}
	__real_glTexSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels);
}
void __real_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage);
void __wrap_glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage) {
	if (target == GL_ARRAY_BUFFER)
		g_array_buf_data_calls++;
	__real_glBufferData(target, size, data, usage);
}
void __real_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data);
void __wrap_glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data) {
	if (target == GL_ARRAY_BUFFER)
		g_array_buf_subdata_calls++;
	__real_glBufferSubData(target, offset, size, data);
}

// Reference standalone (unbatched, non-atlas) text renderer using draw.c's original per-glyph shaders
static void render_reference_unbatched(Texture *dst, float x, int y, const char *sjis,
		struct text_style *ts, enum text_render_mode mode)
{
	struct font_size *fs = gfx_font_get_size(ts->face, ts->size);
	assert(fs != NULL);
	enum font_weight weight = gfx_int_to_font_weight(ts->weight);
	float edge_width = text_style_edge_width(ts);
	float edge_adv = gfx_text_advance_edges ? text_style_edge_pad(ts) : 0.f;
	int edge_y = gfx_text_advance_edges ? (int)lroundf(text_style_side_pad(ts->edge_up, ts->bold_width)) : 0;

	// Build temporary standalone GL_R8 textures for each glyph in this reference pass
	for (int pass = 0; pass < 2; pass++) {
		if (pass == 0 && edge_width <= 0.01f)
			continue;
		SDL_Color col = (pass == 0) ? ts->edge_color : ts->color;
		float bw = (pass == 0) ? edge_width : ts->bold_width;
		enum text_render_mode pm = (pass == 1 && edge_width > 0.01f && mode == RENDER_COPY)
			? RENDER_BLENDED : mode;
		float pos_x = x;
		int pos_y = y + edge_y + fs->y_offset;
		const char *p = sjis;
		while (*p) {
			float sx = (*p == ' ' ? ts->space_scale_x : ts->scale_x) * config.text_x_scale;
			float es = edge_adv * sx;
			pos_x += es;
			int ucp = 0;
			mai_sjis_char2unicode(p, &ucp);
			p += (SJIS_2BYTE(*p) && p[1] != '\0') ? 2 : 1;

			// Fetch atlas-backed glyph, then copy its tile into a standalone GL_R8 texture
			// to test against the original gfx_draw_glyph* standalone path!
			struct glyph g = {0};
			gfx_glyph_atlas_clear_last_alloc();
			assert(fs->font->get_glyph(fs, &g, (uint32_t)ucp, weight));
			int apage = -1;
			uint32_t agen = 0;
			Rectangle arect = { 0, 0, g.t[weight].w, g.t[weight].h };
			bool in_atlas = gfx_glyph_atlas_take_last_alloc(&apage, &agen, &arect);
			Texture standalone = {0};
			if (in_atlas) {
				// Copy sub-tile from atlas via temporary RGBA readback? Easier: use gfx_copy_stretch?
				// Even simpler: copy atlas GL_R8 tile via FBO? GL_R8 FBO readback works in GLES3!
				uint8_t *tile_r8 = calloc((size_t)arect.w * (size_t)arect.h, 1);
				GLuint rfbo = 0;
				glGenFramebuffers(1, &rfbo);
				glBindFramebuffer(GL_READ_FRAMEBUFFER, rfbo);
				glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
						GL_TEXTURE_2D, g.t[weight].handle, 0);
				assert(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
				uint8_t *rgba = calloc((size_t)arect.w * (size_t)arect.h, 4);
				glReadPixels(arect.x, arect.y, arect.w, arect.h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
				for (int i = 0; i < arect.w * arect.h; i++)
					tile_r8[i] = rgba[i * 4 + 0];
				free(rgba);
				glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
				glDeleteFramebuffers(1, &rfbo);
				GLint prev_a = 4;
				glGetIntegerv(GL_UNPACK_ALIGNMENT, &prev_a);
				glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
				gfx_init_texture_rmap(&standalone, arect.w, arect.h, tile_r8);
				glPixelStorei(GL_UNPACK_ALIGNMENT, prev_a);
				free(tile_r8);
			} else {
				standalone = g.t[weight];
			}

			if (pm == RENDER_COPY)
				gfx_draw_glyph(dst, pos_x - g.rect.x * sx, pos_y - g.rect.y, &standalone, col, sx, bw, false);
			else if (pm == RENDER_BLENDED)
				gfx_draw_glyph(dst, pos_x - g.rect.x * sx, pos_y - g.rect.y, &standalone, col, sx, bw, true);
			else if (pm == RENDER_PMAP)
				gfx_draw_glyph_to_pmap(dst, pos_x, pos_y, &standalone, g.rect, col, sx);
			else if (pm == RENDER_AMAP)
				gfx_draw_glyph_to_amap(dst, pos_x, pos_y, &standalone, g.rect, sx);
			else
				gfx_draw_glyph_mode(dst, pos_x - g.rect.x * sx, pos_y - g.rect.y, &standalone, col, sx, bw,
						pm == RENDER_BLEND_ALPHA ? GLYPH_BLEND_ALPHA : GLYPH_ALPHA_ONLY);

			gfx_delete_texture(&standalone);
			pos_x += g.advance * sx + ts->font_spacing + es;
		}
	}
}

static int max_pixel_diff(const uint8_t *a, const uint8_t *b, int w, int h)
{
	int m = 0;
	for (int i = 0; i < w * h * 4; i++) {
		int d = abs((int)a[i] - (int)b[i]);
		if (d > m) m = d;
	}
	return m;
}

int main(void)
{
	gfx_init();
	gfx_draw_init();
	gfx_font_init();

	Texture dst_b = {0}, dst_u = {0};
	gfx_init_texture_rgba(&dst_b, config.view_width, config.view_height, (SDL_Color){ 20, 40, 60, 200 });
	gfx_init_texture_rgba(&dst_u, config.view_width, config.view_height, (SDL_Color){ 20, 40, 60, 200 });

	// 1. Pack 30+ mixed ASCII + Japanese CJK glyphs into ONE 1024x1024 GL_R8 atlas page!
	char *msg_sjis = utf2sjis("Hello, World! 0123456789 \xe3\x81\x82\xe3\x81\x84\xe3\x81\x86\xe3\x81\x88\xe3\x81\x8a\xe6\xbc\xa2\xe5\xad\x97", 0);
	assert(msg_sjis && strlen(msg_sjis) > 25);

	struct text_style ts = {
		.face = FONT_GOTHIC,
		.size = 22.0f,
		.weight = FW_NORMAL,
		.color = { 245, 230, 190, 255 },
		.edge_color = { 30, 15, 45, 255 },
		.scale_x = 1.0f,
		.space_scale_x = 1.0f,
		.font_spacing = 1.0f,
	};

	g_r8_tex_image_calls = 0;
	g_r8_tex_sub_image_calls = 0;
	g_draw_elements_calls = 0;
	GLint align_before = 0;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &align_before);

	// Plain text run: 1 atlas page created, all glyphs sub-uploaded with UNPACK_ALIGNMENT=1, 1 single draw call!
	gfx_render_text_mode(&dst_b, 12.0f, 20, msg_sjis, &ts, RENDER_BLENDED);
	GLint align_after = 0;
	glGetIntegerv(GL_UNPACK_ALIGNMENT, &align_after);
	assert(align_after == align_before); // pixel store cleanly restored!
	assert(g_r8_tex_image_calls == 1);   // ONLY 1 atlas page texture created (not 30+!)
	assert(g_r8_tex_sub_image_calls >= 25);
	assert(g_last_unpack_align_on_subimage == 1);
	assert(g_draw_elements_calls == 1);  // Entire 30+ char string drawn in ONE draw call!
	printf("PASS: gl_r8_atlas_and_single_draw_call (sub_uploads=%d, atlas_pages=%d, calls=%d)\n",
			g_r8_tex_sub_image_calls, g_r8_tex_image_calls, g_draw_elements_calls);

	// 2. Outlined text run (edge_width = 2.5f): 2 draw calls total (edge pass + fill pass),
	//    AND zero glBufferData reallocations on subsequent runs!
	text_style_set_edge_width(&ts, 2.5f);
	// Warm up both glyph batch shaders
	gfx_render_text_mode(&dst_b, 12.0f, 60, msg_sjis, &ts, RENDER_BLENDED);
	g_draw_elements_calls = 0;
	g_array_buf_data_calls = 0;
	g_array_buf_subdata_calls = 0;
	gfx_render_text_mode(&dst_b, 12.0f, 100, msg_sjis, &ts, RENDER_BLENDED);
	assert(g_draw_elements_calls == 2); // 1 edge batch + 1 core batch!
	assert(g_array_buf_data_calls == 0);
	assert(g_array_buf_subdata_calls == 2);
	printf("PASS: outlined_text_2_draw_calls_and_vbo_ring\n");

	// 3. Pixel-exact parity across ALL 6 text_render_modes, bold, scale_x, huge edge_width=5.0 (zero neighbor bleed!), and scissor clip!
	const enum text_render_mode modes[6] = {
		RENDER_COPY, RENDER_BLENDED, RENDER_PMAP, RENDER_AMAP, RENDER_BLEND_ALPHA, RENDER_ALPHA_ONLY
	};
	for (int mi = 0; mi < 6; mi++) {
		struct text_style tsm = ts;
		tsm.font_size = NULL;
		tsm.size = (mi == 3) ? 19.0f : 23.0f; // odd widths to stress GL_UNPACK_ALIGNMENT=1!
		tsm.weight = (mi == 1) ? FW_BOLD : (mi == 4) ? FW_HEAVY : FW_NORMAL;
		tsm.scale_x = (mi == 2) ? 0.8f : 1.0f;
		tsm.bold_width = (mi == 5) ? 1.5f : 0.0f;
		text_style_set_edge_width(&tsm, (mi == 0) ? 5.0f : (mi == 1 ? 2.5f : 0.0f));

		gfx_fill_with_alpha(&dst_b, 0, 0, dst_b.w, dst_b.h, 30, 50, 70, 160);
		gfx_fill_with_alpha(&dst_u, 0, 0, dst_u.w, dst_u.h, 30, 50, 70, 160);

		gfx_render_text_mode(&dst_b, 16.0f, 40, msg_sjis, &tsm, modes[mi]);
		render_reference_unbatched(&dst_u, 16.0f, 40, msg_sjis, &tsm, modes[mi]);

		uint8_t *pb = gfx_get_pixels(&dst_b);
		uint8_t *pu = gfx_get_pixels(&dst_u);
		int diff = max_pixel_diff(pb, pu, dst_b.w, dst_b.h);
		if (diff > 1) {
			fprintf(stderr, "mode %d diff=%d\n", mi, diff);
		}
		assert(diff <= 1);
		free(pb);
		free(pu);
	}
	printf("PASS: all_6_render_modes_and_dilate_bleed_free_parity\n");

	// 4. Scissor clip parity & fully-clipped 0-draw-call fast path
	{
		Rectangle clip = { 40, 30, 120, 40 };
		gfx_fill_with_alpha(&dst_b, 0, 0, dst_b.w, dst_b.h, 10, 20, 30, 255);
		gfx_fill_with_alpha(&dst_u, 0, 0, dst_u.w, dst_u.h, 10, 20, 30, 255);
		gfx_set_draw_clip(&clip);
		gfx_render_text_mode(&dst_b, 16.0f, 40, msg_sjis, &ts, RENDER_BLENDED);
		render_reference_unbatched(&dst_u, 16.0f, 40, msg_sjis, &ts, RENDER_BLENDED);
		gfx_set_draw_clip(NULL);
		uint8_t *pb = gfx_get_pixels(&dst_b);
		uint8_t *pu = gfx_get_pixels(&dst_u);
		assert(max_pixel_diff(pb, pu, dst_b.w, dst_b.h) <= 1);
		free(pb);
		free(pu);

		// Completely outside clip rect -> 0 draw calls!
		Rectangle far_clip = { 490, 240, 20, 16 };
		gfx_set_draw_clip(&far_clip);
		g_draw_elements_calls = 0;
		gfx_render_text_mode(&dst_b, 10.0f, 10, msg_sjis, &ts, RENDER_BLENDED);
		gfx_set_draw_clip(NULL);
		assert(g_draw_elements_calls == 0);
	}
	printf("PASS: scissor_clip_parity_and_offscreen_cull\n");

	// 5. Atlas shelf packing boundary/padding + overflow/eviction reset + oversized fallback
	{
		// Record baseline render of msg_sjis
		gfx_fill_with_alpha(&dst_u, 0, 0, dst_u.w, dst_u.h, 15, 25, 35, 255);
		gfx_render_text_mode(&dst_u, 12.0f, 20, msg_sjis, &ts, RENDER_BLENDED);
		uint8_t *baseline_px = gfx_get_pixels(&dst_u);

		// Verify oversized tile (> 512) cleanly returns false from atlas upload
		uint8_t *big_bmp = calloc(520 * 520, 1);
		Texture ov = {0};
		assert(gfx_glyph_atlas_upload(&ov, 520, 520, big_bmp) == false);
		free(big_bmp);

		// Fill all 8 pages with 320x320 tiles (3x3 = 9 tiles per page -> 72+ tiles triggers LRU eviction!)
		uint8_t *tile_bmp = calloc(320 * 320, 1);
		memset(tile_bmp, 200, 320 * 320);
		int first_page = -1;
		uint32_t first_gen = 0;
		Rectangle prev_rects[16];
		int nr_prev = 0;
		for (int k = 0; k < 80; k++) {
			Texture pt = {0};
			assert(gfx_glyph_atlas_upload(&pt, 320, 320, tile_bmp) == true);
			int pg = -1;
			uint32_t gn = 0;
			Rectangle rc = {0};
			assert(gfx_glyph_atlas_take_last_alloc(&pg, &gn, &rc) == true);
			assert(rc.x >= 1 && rc.y >= 1 && rc.x + rc.w + 1 <= 1024 && rc.y + rc.h + 1 <= 1024);
			if (k == 0) {
				first_page = pg;
				first_gen = gn;
			}
			// Check non-overlap + >=1px padding on same page/gen
			if (pg == first_page && gn == first_gen && nr_prev < 16) {
				for (int j = 0; j < nr_prev; j++) {
					bool sep_x = (rc.x + rc.w + 1 <= prev_rects[j].x) || (prev_rects[j].x + prev_rects[j].w + 1 <= rc.x);
					bool sep_y = (rc.y + rc.h + 1 <= prev_rects[j].y) || (prev_rects[j].y + prev_rects[j].h + 1 <= rc.y);
					assert(sep_x || sep_y);
				}
				prev_rects[nr_prev++] = rc;
			}
		}
		free(tile_bmp);
		// Original page generation MUST have been evicted!
		assert(gfx_glyph_atlas_is_valid(first_page, first_gen, NULL) == false);

		// Re-rendering msg_sjis transparently detects stale atlas_gen, re-rasterizes, and produces BIT-IDENTICAL pixels!
		gfx_fill_with_alpha(&dst_b, 0, 0, dst_b.w, dst_b.h, 15, 25, 35, 255);
		gfx_render_text_mode(&dst_b, 12.0f, 20, msg_sjis, &ts, RENDER_BLENDED);
		uint8_t *after_evict_px = gfx_get_pixels(&dst_b);
		assert(memcmp(baseline_px, after_evict_px, (size_t)dst_b.w * (size_t)dst_b.h * 4) == 0);
		free(after_evict_px);

		// 6. Simulate Android GL context loss -> draw_on_gl_reset invalidates atlas & VBO ring;
		//    subsequent render rebuilds everything cleanly and matches baseline bit-for-bit!
		gfx_draw_init(); // invokes draw_load_shaders -> draw_reset_shaders -> glyph_atlas_on_gl_reset()
		assert(gfx_glyph_atlas_is_valid(0, 1, NULL) == false);
		gfx_fill_with_alpha(&dst_b, 0, 0, dst_b.w, dst_b.h, 15, 25, 35, 255);
		gfx_render_text_mode(&dst_b, 12.0f, 20, msg_sjis, &ts, RENDER_BLENDED);
		uint8_t *after_reset_px = gfx_get_pixels(&dst_b);
		assert(memcmp(baseline_px, after_reset_px, (size_t)dst_b.w * (size_t)dst_b.h * 4) == 0);
		free(after_reset_px);
		free(baseline_px);
	}
	printf("PASS: atlas_overflow_eviction_and_gl_context_loss_rebuild\n");

	// 7. Clean teardown via gfx_glyph_atlas_fini()
	gfx_glyph_atlas_fini();
	assert(glGetError() == GL_NO_ERROR);
	free(msg_sjis);
	gfx_delete_texture(&dst_b);
	gfx_delete_texture(&dst_u);
	printf("FONT_ATLAS_GLES_OK\n");
	return 0;
}
"""


class Wave4PartsFontRegressionTests(unittest.TestCase):
    def _compile_and_run_cpu(self, c_src: str, extra_sources=None, extra_flags=None) -> str:
        extra_sources = extra_sources or []
        extra_flags = extra_flags or []
        sdl_cflags = subprocess.run(["pkg-config", "--cflags", "sdl2"], capture_output=True, text=True)
        sdl_libs = subprocess.run(["pkg-config", "--libs", "sdl2"], capture_output=True, text=True)
        self.assertEqual(sdl_cflags.returncode, 0, "SDL2 pkg-config required")
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            src = td / "harness.c"
            exe = td / "harness"
            src.write_text(c_src, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-function", "-Wno-unused-parameter", "-Wno-sign-compare",
                "-ffunction-sections", "-fdata-sections",
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'src' / 'parts'}",
                f"-I{LIB / 'include'}",
                *sdl_cflags.stdout.strip().split(),
                str(src),
                *(str(s) for s in extra_sources),
                *extra_flags,
                "-Wl,--gc-sections",
                *sdl_libs.stdout.strip().split(),
                "-lm",
                "-o", str(exe),
            ]
            res_c = subprocess.run(cmd, capture_output=True, text=True)
            if res_c.returncode != 0:
                self.fail(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}\nCMD: {' '.join(cmd)}")
            res_r = subprocess.run([str(exe)], capture_output=True, text=True)
            if res_r.returncode != 0:
                self.fail(f"Run failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}")
            return res_r.stdout

    def test_1_deferred_z_sort_stability_and_scaling(self):
        out = self._compile_and_run_cpu(
            build_z_sort_harness(),
            extra_sources=[
                ROOT / "src" / "cJSON.c",
                LIB / "src" / "system.c",
                LIB / "src" / "string.c",
                LIB / "src" / "buffer.c",
            ],
        )
        self.assertIn("PASS: scene_deferred_z_sort", out)
        self.assertIn("PASS: parts_deferred_z_sort", out)
        self.assertIn("Z_SORT_OK", out)

    def test_2_dirty_subtree_scrollbar_list_and_activity_backpointer(self):
        out = self._compile_and_run_cpu(
            build_parts_graph_harness(),
            extra_sources=[
                LIB / "src" / "system.c",
                LIB / "src" / "string.c",
                LIB / "src" / "hashtable.c",
                LIB / "src" / "utfsjis.c",
            ],
        )
        self.assertIn("PASS: dirty_subtree_and_layout", out)
        self.assertIn("PASS: intrusive_scrollbar_list", out)
        self.assertIn("PASS: activity_backpointer_and_reuse", out)
        self.assertIn("PARTS_GRAPH_OK", out)

    def test_3_quad_batch_vbo_ring_and_affine_parts_batching_gles(self):
        includes = find_gles_env()
        if not includes:
            self.skipTest("SDL2, cglm or GLES3 headers unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            src = td / "quad_ring.c"
            exe = td / "quad_ring"
            src.write_text(QUAD_RING_GLES_HARNESS, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-function", "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-type-limits",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                *(f"-I{p}" for p in includes),
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'src' / 'parts'}", f"-I{LIB / 'include'}",
                str(src),
                str(ROOT / "src" / "video.c"),
                str(ROOT / "src" / "draw.c"),
                str(ROOT / "src" / "shader_cache.c"),
                str(LIB / "src" / "system.c"),
                str(LIB / "src" / "string.c"),
                str(LIB / "src" / "file.c"),
                str(LIB / "src" / "utfsjis.c"),
                str(LIB / "src" / "hashtable.c"),
                str(LIB / "src" / "mt19937int.c"),
                "-Wl,--gc-sections",
                "-Wl,--wrap=glDrawElements",
                "-Wl,--wrap=glBindBuffer",
                "-Wl,--wrap=glBufferData",
                "-Wl,--wrap=glBufferSubData",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lz", "-lm",
                "-o", str(exe),
            ]
            res_c = subprocess.run(cmd, capture_output=True, text=True)
            if res_c.returncode != 0:
                self.fail(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}")
            env = os.environ.copy()
            env["SDL_VIDEODRIVER"] = "offscreen"
            env.pop("LIBGL_ALWAYS_SOFTWARE", None)
            res_r = subprocess.run([str(exe)], cwd=str(td), env=env, capture_output=True, text=True)
            if res_r.returncode != 0:
                self.fail(f"Run failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}")
            self.assertIn("PASS: affine_parts_batching_all_4_filters", res_r.stdout)
            self.assertIn("PASS: affine_parts_alpha_clipper_parity", res_r.stdout)
            self.assertIn("PASS: quad_batch_vbo_ring_rotation", res_r.stdout)
            self.assertIn("PASS: quad_batch_gl_reset_recovery", res_r.stdout)
            self.assertIn("QUAD_RING_GLES_OK", res_r.stdout)

    def test_4_gl_r8_glyph_atlas_and_batched_text_run_gles(self):
        includes = find_gles_env()
        ft_flags = pkg_flags("freetype2")
        if not includes or not ft_flags:
            self.skipTest("SDL2, cglm, GLES3, or FreeType headers unavailable")
        with tempfile.TemporaryDirectory() as tmp:
            td = Path(tmp)
            src = td / "font_atlas.c"
            exe = td / "font_atlas"
            src.write_text(FONT_ATLAS_GLES_HARNESS, encoding="utf-8")
            cmd = [
                CC, "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-function", "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-type-limits",
                "-ffunction-sections", "-fdata-sections",
                "-DUSE_GLES", f'-DXSYS4_DATA_DIR="{ROOT}"',
                *(f"-I{p}" for p in includes),
                *ft_flags,
                f"-I{ROOT / 'include'}", f"-I{ROOT / 'src'}",
                f"-I{LIB / 'include'}",
                str(src),
                str(ROOT / "src" / "video.c"),
                str(ROOT / "src" / "draw.c"),
                str(ROOT / "src" / "text.c"),
                str(ROOT / "src" / "font_freetype.c"),
                str(ROOT / "src" / "shader_cache.c"),
                str(LIB / "src" / "system.c"),
                str(LIB / "src" / "string.c"),
                str(LIB / "src" / "file.c"),
                str(LIB / "src" / "utfsjis.c"),
                str(LIB / "src" / "hashtable.c"),
                str(LIB / "src" / "mt19937int.c"),
                "-Wl,--gc-sections",
                "-Wl,--wrap=glDrawElements",
                "-Wl,--wrap=glTexImage2D",
                "-Wl,--wrap=glTexSubImage2D",
                "-Wl,--wrap=glBufferData",
                "-Wl,--wrap=glBufferSubData",
                "-l:libSDL2-2.0.so.0", "-l:libGLESv2.so.2", "-lfreetype", "-lz", "-lm",
                "-o", str(exe),
            ]
            res_c = subprocess.run(cmd, capture_output=True, text=True)
            if res_c.returncode != 0:
                self.fail(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}")
            env = os.environ.copy()
            env["SDL_VIDEODRIVER"] = "offscreen"
            env.pop("LIBGL_ALWAYS_SOFTWARE", None)
            res_r = subprocess.run([str(exe)], cwd=str(td), env=env, capture_output=True, text=True)
            if res_r.returncode != 0:
                self.fail(f"Run failed ({res_r.returncode}):\nSTDOUT:\n{res_r.stdout}\nSTDERR:\n{res_r.stderr}")
            self.assertIn("PASS: gl_r8_atlas_and_single_draw_call", res_r.stdout)
            self.assertIn("PASS: outlined_text_2_draw_calls_and_vbo_ring", res_r.stdout)
            self.assertIn("PASS: all_6_render_modes_and_dilate_bleed_free_parity", res_r.stdout)
            self.assertIn("PASS: scissor_clip_parity_and_offscreen_cull", res_r.stdout)
            self.assertIn("PASS: atlas_overflow_eviction_and_gl_context_loss_rebuild", res_r.stdout)
            self.assertIn("FONT_ATLAS_GLES_OK", res_r.stdout)


if __name__ == "__main__":
    unittest.main()
