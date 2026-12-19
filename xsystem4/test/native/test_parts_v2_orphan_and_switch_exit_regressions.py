#!/usr/bin/env python3
"""Host regression tests for:
1. parts_v2 controller orphan reparenting & PE_RemoveController cleanup
   (Rance 10 ribuluo MOD collapse-mode relic list stuck on screen).
2. Nintendo Switch NRO exit teardown hygiene (stopping SDL audio and
   async parts CG threads before GL teardown / hbloader unmap).

Run: python3 xsystem4/test/native/test_parts_v2_orphan_and_switch_exit_regressions.py
"""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[3]
XS4_ROOT = REPO_ROOT / "xsystem4"


def extract_function(rel_path: str, name: str) -> str:
    source = (REPO_ROOT / rel_path).read_text(encoding="utf-8")
    match = re.search(
        r"^(?:static\s+)?[\w *]+\b" + re.escape(name) + r"\([^;]*?\)\s*\{",
        source,
        re.MULTILINE,
    )
    if not match:
        raise AssertionError(f"Function {name!r} not found in {rel_path}")
    start = match.start()
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        ch = source[end]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
        end += 1
    return source[start:end]


HARNESS_PREFIX = r"""
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cglm/cglm.h>

#include "system4.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "vm/page.h"
#include "parts.h"
#include "parts/parts_internal.h"

static struct parts_context live_context = {
    .list = TAILQ_HEAD_INITIALIZER(live_context.list),
    .dirty = TAILQ_HEAD_INITIALIZER(live_context.dirty),
    .next_free_no = 1000010000,
};
struct parts_context *parts_current = &live_context;
#define dirty_list (parts_current->dirty)
#define parts_table (parts_current->table)

bool parts_v2 = true;
bool parts_multi_controller = true;
uint64_t parts_render_gen = 0;

struct string EMPTY_STRING = { .size = 0, .ref = 1 };

static struct ht_slot fake_slots[512];
static int fake_slot_keys[512];
static int fake_slot_count = 0;

void *ht_get_int(struct hash_table *ht, int key, void *dflt)
{
    (void)ht;
    for (int i = 0; i < fake_slot_count; i++) {
        if (fake_slot_keys[i] == key)
            return fake_slots[i].value ? fake_slots[i].value : dflt;
    }
    return dflt;
}

struct ht_slot *ht_put_int(struct hash_table *ht, int key, void *dflt)
{
    (void)ht;
    for (int i = 0; i < fake_slot_count; i++) {
        if (fake_slot_keys[i] == key)
            return &fake_slots[i];
    }
    assert(fake_slot_count < (int)(sizeof(fake_slots) / sizeof(fake_slots[0])));
    int idx = fake_slot_count++;
    fake_slot_keys[idx] = key;
    fake_slots[idx].value = dflt;
    return &fake_slots[idx];
}

void ht_remove_int(struct hash_table *ht, int key)
{
    (void)ht;
    for (int i = 0; i < fake_slot_count; i++) {
        if (fake_slot_keys[i] == key) {
            fake_slot_count--;
            if (i < fake_slot_count) {
                fake_slot_keys[i] = fake_slot_keys[fake_slot_count];
                fake_slots[i] = fake_slots[fake_slot_count];
            }
            return;
        }
    }
}

void *_xcalloc(size_t n, size_t s, const char *f) { (void)f; return calloc(n, s); }
void *_xmalloc(size_t n, const char *f) { (void)f; return malloc(n); }
struct string *string_ref(struct string *s) { return s; }
void free_string(struct string *s) { (void)s; }
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
void sys_warning(const char *fmt, ...) { (void)fmt; }

void parts_engine_dirty(void) {}
void parts_activity_on_part_released(int no) { (void)no; }
void parts_sprite_render(struct sprite *sp) { (void)sp; }
cJSON *parts_sprite_to_json(struct sprite *sp, bool verbose) { (void)sp; (void)verbose; return NULL; }
void scene_register_sprite(struct sprite *sp) { (void)sp; }
void scene_unregister_sprite(struct sprite *sp) { (void)sp; }
bool scene_sprite_check_z_order(struct sprite *sp, int z, int z2) { (void)sp; (void)z; (void)z2; return true; }
void parts_input_reset_part(struct parts *p) { (void)p; }
void parts_state_reset(struct parts_state *s, enum parts_type t) { (void)s; (void)t; }
void parts_state_free(struct parts_state *s) { (void)s; }
void parts_widget_free(struct parts *p) { (void)p; }
void parts_panel_free(struct parts *p) { (void)p; }
void parts_scrollbar_free(struct parts *p) { (void)p; }
void parts_message_window_free(struct parts *p) { (void)p; }
void parts_clear_motion(struct parts *p) { (void)p; }
void parts_list_resort(struct parts *parts) { (void)parts; }

static struct parts_layout_box dummy_layout_box;
struct parts_layout_box *parts_get_layout_box(struct parts *parts)
{
    (void)parts;
    return &dummy_layout_box;
}

struct page *alloc_page(enum page_type type, int type_index, int nr_vars)
{
    struct page *p = calloc(1, sizeof(*p) + (size_t)nr_vars * sizeof(union vm_value));
    p->type = type;
    p->index = type_index;
    p->nr_vars = nr_vars;
    return p;
}
void delete_page_vars(struct page *p) { (void)p; }
void free_page(struct page *p) { free(p); }

struct page *array_pushback(struct page *page, union vm_value v, enum ain_data_type data_type, int struct_type)
{
    (void)struct_type;
    int old_n = page ? page->nr_vars : 0;
    struct page *next = alloc_page(ARRAY_PAGE, data_type, old_n + 1);
    next->a_type = page ? page->a_type : data_type;
    next->array.element_type.data = AIN_INT;
    if (page && old_n > 0)
        memcpy(next->values, page->values, (size_t)old_n * sizeof(union vm_value));
    next->values[old_n] = v;
    free(page);
    return next;
}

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

static void parts_list_insert(struct parts *parts)
{
    TAILQ_INSERT_TAIL(&parts_list, parts, parts_list_entry);
}

static void parts_list_remove(struct parts *parts)
{
    TAILQ_REMOVE(&parts_list, parts, parts_list_entry);
}

void parts_component_dirty(struct parts *parts)
{
    parts_render_gen++;
    if (parts->dirty)
        return;
    parts->dirty = true;
    TAILQ_INSERT_TAIL(&dirty_list, parts, dirty_list_entry);
}

static void dirty_list_remove(struct parts *parts)
{
    if (parts->dirty) {
        TAILQ_REMOVE(&dirty_list, parts, dirty_list_entry);
        parts->dirty = false;
    }
}

static void parts_init(struct parts *parts)
{
    parts->local = PARTS_PARAMS_INITIALIZER;
    parts->global = PARTS_PARAMS_INITIALIZER;
    parts->delegate_index = -1;
    parts->comment = &EMPTY_STRING;
    parts->user_component_name = &EMPTY_STRING;
    parts->text_box_text = &EMPTY_STRING;
    parts->pending_parent = -1;
    TAILQ_INIT(&parts->children);
    TAILQ_INIT(&parts->motion);
    glm_mat4_identity(parts->committed_matrix);
}

static struct parts *parts_alloc(void)
{
    struct parts *parts = calloc(1, sizeof(*parts));
    parts_init(parts);
    parts->world_matrix_self = parts;
    return parts;
}

static void parts_change_controller(struct parts *parts, int index);
int PE_GetControllerIndex(int id);
bool PE_IsExist(int parts_no);
int PE_GetFreeNumber(void);
void parts_release(int parts_no);
"""

HARNESS_MAIN = r"""
static void reset_state(void)
{
    while (!TAILQ_EMPTY(&parts_list)) {
        struct parts *p = TAILQ_FIRST(&parts_list);
        TAILQ_REMOVE(&parts_list, p, parts_list_entry);
        free(p);
    }
    TAILQ_INIT(&parts_list);
    TAILQ_INIT(&dirty_list);
    fake_slot_count = 0;
    memset(&ctrl_stack, 0, sizeof(ctrl_stack));
    parts_current->next_free_no = 1000010000;
    parts_v2 = true;
    parts_multi_controller = true;
    ctrl_stack_init();
}

static bool page_contains(const struct page *p, int value)
{
    if (!p)
        return false;
    for (int i = 0; i < p->nr_vars; i++) {
        if (p->values[i].i == value)
            return true;
    }
    return false;
}

static int count_parts_in_controller(int ctrl_no)
{
    int n = 0;
    struct parts *p;
    TAILQ_FOREACH(p, &parts_list, parts_list_entry) {
        if (p->controller_no == ctrl_no)
            n++;
    }
    return n;
}

static void test_reparent_on_parent_release_and_remove_controller(void)
{
    reset_state();
    int ctrl0 = ctrl_stack.ids[0];
    int ctrl1 = PE_AddController(-1);
    struct parts *map_bg = parts_get(100);
    map_bg->delegate_index = 100;

    // Push SceneParty controller (index 2).
    int ctrl2 = PE_AddController(-1);
    struct parts *root2 = parts_try_get(ctrl2);
    assert(root2 != NULL);
    assert(ctrl_stack.active == 2);

    // Build Base -> SwipeTarget -> ScrollParent -> Card1..Card3.
    struct parts *base = parts_get(700);
    base->delegate_index = 700;
    struct parts *swipe = parts_get(703);
    swipe->delegate_index = 703;
    PE_SetParentPartsNumber(703, 700);
    struct parts *scroll = parts_get(704);
    scroll->delegate_index = 704;
    PE_SetParentPartsNumber(704, 703);
    struct parts *c1 = parts_get(705);
    c1->delegate_index = 705;
    PE_SetParentPartsNumber(705, 704);
    struct parts *c2 = parts_get(706);
    c2->delegate_index = 706;
    PE_SetParentPartsNumber(706, 704);
    struct parts *c3 = parts_get(707);
    c3->delegate_index = 707;
    PE_SetParentPartsNumber(707, 704);

    // Simulate OrganizationCardView.m_act releasing Base while leaked
    // PartyCardGroup still owns SwipeTarget / ScrollParent / Cards.
    parts_release(700);
    assert(parts_try_get(700) == NULL);
    assert(swipe->parent == root2);
    assert(scroll->parent == swipe);
    assert(c1->parent == scroll && c2->parent == scroll && c3->parent == scroll);

    // Pop SceneParty controller via PE_RemoveController(-1).
    struct page *erased = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 0);
    erased->a_type = AIN_ARRAY_INT;
    PE_RemoveController(&erased, -1);

    // Entire subtree and controller root must be gone.
    assert(parts_try_get(ctrl2) == NULL);
    assert(parts_try_get(703) == NULL);
    assert(parts_try_get(704) == NULL);
    assert(parts_try_get(705) == NULL);
    assert(parts_try_get(706) == NULL);
    assert(parts_try_get(707) == NULL);
    assert(count_parts_in_controller(2) == 0);

    // Erased delegate list contains all surviving children, not the root.
    assert(erased->nr_vars == 5);
    assert(page_contains(erased, 703));
    assert(page_contains(erased, 704));
    assert(page_contains(erased, 705));
    assert(page_contains(erased, 706));
    assert(page_contains(erased, 707));

    // Underlying controllers 0 and 1 remain completely intact.
    assert(parts_try_get(ctrl0) != NULL);
    assert(parts_try_get(ctrl1) != NULL);
    assert(parts_try_get(100) == map_bg);
    assert(map_bg->controller_no == 1);
    free(erased);
}

static void test_reparented_subtree_reindexed_on_insert(void)
{
    reset_state();
    int ctrl0 = ctrl_stack.ids[0];
    int ctrl1 = PE_AddController(-1);
    struct parts *root1 = parts_try_get(ctrl1);
    assert(root1->controller_no == 1);

    (void)parts_get(200);
    struct parts *child = parts_get(201);
    struct parts *grand = parts_get(202);
    PE_SetParentPartsNumber(201, 200);
    PE_SetParentPartsNumber(202, 201);

    // Release base; child must reattach to root1 so ctrl_stack_reindex reaches it.
    parts_release(200);
    assert(child->parent == root1);

    // Insert a controller right after ctrl0 -> old ctrl1 shifts from index 1 to 2.
    (void)PE_AddController(ctrl0);
    assert(root1->controller_no == 2);
    assert(child->controller_no == 2);
    assert(grand->controller_no == 2);
}

static void test_remove_controller_sweeps_detached_orphans_and_skips_input_root(void)
{
    reset_state();
    (void)PE_AddController(-1); // index 1
    int ctrl2 = PE_AddController(-1); // index 2
    struct parts *root2 = parts_try_get(ctrl2);
    assert(root2 != NULL);

    // Attach an input_root for controller 2.
    struct parts *input_root = parts_get(899);
    input_root->delegate_index = 899;
    TAILQ_REMOVE(&root2->children, input_root, child_list_entry);
    input_root->parent = NULL;
    ctrl_stack.input_roots[2] = 899;

    // Simulate pre-existing detached orphan tree (e.g. from older save).
    struct parts *orphan = parts_get(901);
    orphan->delegate_index = 901;
    struct parts *orphan_child = parts_get(902);
    orphan_child->delegate_index = 902;
    PE_SetParentPartsNumber(902, 901);
    TAILQ_REMOVE(&root2->children, orphan, child_list_entry);
    orphan->parent = NULL;

    struct page *erased = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 0);
    erased->a_type = AIN_ARRAY_INT;
    PE_RemoveController(&erased, -1);

    assert(parts_try_get(ctrl2) == NULL);
    assert(parts_try_get(899) == NULL);
    assert(parts_try_get(901) == NULL);
    assert(parts_try_get(902) == NULL);
    assert(count_parts_in_controller(2) == 0);
    assert(erased->nr_vars == 2);
    assert(page_contains(erased, 901));
    assert(page_contains(erased, 902));
    assert(!page_contains(erased, 899));
    free(erased);
}

static void test_out_of_bounds_controller_no_safe(void)
{
    reset_state();
    struct parts *p = parts_get(300);
    p->controller_no = 99; // stale/out-of-bounds controller index
    PE_SetParentPartsNumber(300, 0);
    assert(p->parent == NULL);
}

static void test_root_release_does_not_self_parent(void)
{
    reset_state();
    int ctrl1 = PE_AddController(-1);
    struct parts *c = parts_get(400);
    assert(c->parent == parts_try_get(ctrl1));
    parts_release(ctrl1);
    assert(parts_try_get(ctrl1) == NULL);
    assert(c->parent == NULL);
}

int main(void)
{
    test_reparent_on_parent_release_and_remove_controller();
    test_reparented_subtree_reindexed_on_insert();
    test_remove_controller_sweeps_detached_orphans_and_skips_input_root();
    test_out_of_bounds_controller_no_safe();
    test_root_release_does_not_self_parent();
    puts("PASS");
    return 0;
}
"""


class TestPartsV2OrphanAndSwitchExitRegressions(unittest.TestCase):
    def test_parts_v2_orphan_reparent_and_remove_controller_behavior(self):
        funcs = [
            "parts_try_get",
            "parts_v2_controller_root_id",
            "parts_v2_controller_root",
            "parts_get",
            "parts_release_internal",
            "parts_release",
            "PE_SetParentPartsNumber",
            "PE_GetFreeNumber",
            "PE_IsExist",
            "ctrl_stack_init",
            "parts_change_controller",
            "ctrl_stack_reindex",
            "PE_AddController",
            "parts_release_controller_children",
            "parts_clear_int_output",
            "PE_RemoveController",
            "PE_GetControllerIndex",
        ]
        extracted = "\n\n".join(
            extract_function("xsystem4/src/parts/parts.c", fn) for fn in funcs
        )
        source = HARNESS_PREFIX + "\n" + extracted + "\n" + HARNESS_MAIN
        sdl_cflags = subprocess.check_output(
            ["pkg-config", "--cflags", "sdl2"], text=True
        ).split()
        with tempfile.TemporaryDirectory() as tmpdir:
            src_path = Path(tmpdir) / "test_parts_v2_orphan.c"
            bin_path = Path(tmpdir) / "test_parts_v2_orphan"
            src_path.write_text(source, encoding="utf-8")
            cmd = [
                "cc",
                "-std=gnu11",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-I",
                str(XS4_ROOT / "include"),
                "-I",
                str(XS4_ROOT / "src"),
                "-I",
                str(XS4_ROOT / "subprojects" / "libsys4" / "include"),
                *sdl_cflags,
                str(src_path),
                "-o",
                str(bin_path),
            ]
            subprocess.run(cmd, check=True)
            out = subprocess.check_output([str(bin_path)], text=True)
            self.assertEqual(out.strip(), "PASS")

    def test_switch_exit_stops_audio_and_async_cg_threads_before_unmap(self):
        parts_c = (XS4_ROOT / "src/parts/parts.c").read_text(encoding="utf-8")
        mixer_h = (XS4_ROOT / "include/mixer.h").read_text(encoding="utf-8")
        mixer_c = (XS4_ROOT / "src/audio_mixer.c").read_text(encoding="utf-8")
        video_c = (XS4_ROOT / "src/video.c").read_text(encoding="utf-8")
        launcher_c = (REPO_ROOT / "cmake/switch/launcher.c").read_text(encoding="utf-8")

        # 1. parts_cg_async_shutdown is exported and atexit-registered on Switch.
        self.assertIn("void parts_cg_async_shutdown(void)\n{", parts_c)
        self.assertIn("atexit(parts_cg_async_shutdown);", parts_c)

        # 2. mixer_switch_fini is declared, idempotently closes audio_device, and atexit-registered.
        self.assertIn("void mixer_switch_fini(void);", mixer_h)
        self.assertIn("atexit(mixer_switch_fini);", mixer_c)
        self.assertIn("void mixer_switch_fini(void)", mixer_c)
        self.assertIn("SDL_CloseAudioDevice(dev);", mixer_c)

        # 3. video.c includes mixer.h on Switch, stops audio + CG threads before GL fence teardown,
        #    and deletes the GL context before destroying the SDL window.
        switch_inc = re.search(
            r"(?:#ifdef __SWITCH__|#if\s+defined\(__SWITCH__\)[^\n]*)\s+#include \"input\.h\"\s+#include \"mixer\.h\"",
            video_c,
        )
        self.assertIsNotNone(switch_inc, "video.c must include mixer.h when __SWITCH__ is defined")

        gfx_fini = extract_function("xsystem4/src/video.c", "gfx_fini")
        m_switch_fini = re.search(r"#ifdef __SWITCH__(.*?)#endif", gfx_fini, re.S)
        self.assertIsNotNone(m_switch_fini, "gfx_fini must contain a #ifdef __SWITCH__ teardown block")
        switch_fini = m_switch_fini.group(1)
        pos_mixer = switch_fini.index("mixer_switch_fini();")
        pos_cg = switch_fini.index("parts_cg_async_shutdown();")
        m_fences = re.search(r"switch_release_frame_fences\((?:true|has_ctx)\);", switch_fini)
        self.assertIsNotNone(m_fences, "gfx_fini must release Switch frame fences")
        pos_fences = m_fences.start()
        pos_del_ctx = gfx_fini.index("SDL_GL_DeleteContext(sdl.gl.context);")
        pos_del_win = gfx_fini.index("SDL_DestroyWindow(sdl.window);")
        self.assertLess(pos_mixer, pos_fences)
        self.assertLess(pos_cg, pos_fences)
        self.assertLess(pos_del_ctx, pos_del_win)

        # 4. launcher.c return_to_hub calls SDL_Quit() before envSetNextLoad().
        return_to_hub = extract_function("cmake/switch/launcher.c", "return_to_hub")
        pos_sdl_quit = return_to_hub.index("SDL_Quit();")
        pos_next_load = return_to_hub.index("envSetNextLoad(HUB_NRO")
        self.assertLess(pos_sdl_quit, pos_next_load)

        # 5. No fatal x* allocations while holding cg_async.mutex (prevents OOM -> exit() ->
        #    atexit(parts_cg_async_shutdown) deadlocking against the worker on Switch).
        enqueue_fn = extract_function("xsystem4/src/parts/parts.c", "PE_SetPartsCGThread")
        lock_pos = enqueue_fn.index("SDL_LockMutex(cg_async.mutex);")
        unlock_pos = enqueue_fn.index("SDL_UnlockMutex(cg_async.mutex);", lock_pos)
        critical = enqueue_fn[lock_pos:unlock_pos]
        for fatal_alloc in ("xmalloc(", "xcalloc(", "xrealloc(", "xstrdup("):
            self.assertNotIn(fatal_alloc, critical)


if __name__ == "__main__":
    unittest.main()
