#!/usr/bin/env python3
"""Host regression tests for Dohna Dohna parts_v2 activity part-number reuse bugs:
1. MapPlayerParamView@SetParam crash after Hitokari map node events (delayed
   PE_ReleaseActivity murdering recycled GaugeLevel/GaugeHp parts).
2. MEMBER (SceneParty) scattered portraits & missing Image/Frame panels on
   re-entry (delayed PE_ReleaseActivity murdering recycled StandView parts, and
   parts_release reparenting surviving Player children to controller root).
3. Monotonic PE_GetFreeNumber() preventing delayed CParts@1 AutoRelease
   destructors from releasing newly allocated parts, advancing past loaded save
   dynamic part IDs, and preserving live activity bindings when releasing a
   cloned BackScene context.

Run: python3 xsystem4/test/native/test_dohna_activity_part_reuse_regressions.py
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
#include "system4/ain.h"
#include "system4/hashtable.h"
#include "system4/string.h"
#include "vm/page.h"
#include "parts.h"
#include "parts_activity.h"
#include "parts/parts_internal.h"

static struct parts_context live_context = {
    .list = TAILQ_HEAD_INITIALIZER(live_context.list),
    .dirty = TAILQ_HEAD_INITIALIZER(live_context.dirty),
    .next_free_no = 1000010000,
};
static struct parts_context bg_context = {
    .list = TAILQ_HEAD_INITIALIZER(bg_context.list),
    .dirty = TAILQ_HEAD_INITIALIZER(bg_context.dirty),
    .next_free_no = 1000010000,
    .background = true,
};
struct parts_context *parts_current = &live_context;
#define dirty_list (parts_current->dirty)
#define parts_table (parts_current->table)

bool parts_v2 = true;
bool parts_multi_controller = true;
bool sys4_text_is_gbk = false;
uint64_t parts_render_gen = 0;

static struct ain fake_ain = { .version = 14 };
struct ain *ain = &fake_ain;

struct string EMPTY_STRING = { .size = 0, .ref = 1 };

struct fake_ht {
    struct ht_slot slots[1024];
    int keys[1024];
    int count;
};
static struct fake_ht live_ht, bg_ht;

static struct fake_ht *ht_for(struct hash_table *ht)
{
    return (struct fake_ht *)ht;
}

void *ht_get_int(struct hash_table *ht, int key, void *dflt)
{
    struct fake_ht *f = ht_for(ht);
    for (int i = 0; i < f->count; i++) {
        if (f->keys[i] == key)
            return f->slots[i].value ? f->slots[i].value : dflt;
    }
    return dflt;
}

struct ht_slot *ht_put_int(struct hash_table *ht, int key, void *dflt)
{
    struct fake_ht *f = ht_for(ht);
    for (int i = 0; i < f->count; i++) {
        if (f->keys[i] == key)
            return &f->slots[i];
    }
    assert(f->count < 1024);
    int idx = f->count++;
    f->keys[idx] = key;
    f->slots[idx].value = dflt;
    return &f->slots[idx];
}

void *_xcalloc(size_t nmemb, size_t size, const char *func)
{
    (void)func;
    void *p = calloc(nmemb, size);
    assert(p != NULL);
    return p;
}

void *_xmalloc(size_t size, const char *func)
{
    (void)func;
    void *p = malloc(size);
    assert(p != NULL);
    return p;
}

void *_xrealloc(void *ptr, size_t size, const char *func)
{
    (void)func;
    void *p = realloc(ptr, size);
    assert(p != NULL);
    return p;
}

void _vm_error(const char *fmt, ...)
{
    fprintf(stderr, "VM_ERROR: %s\n", fmt);
    abort();
}

void parts_engine_dirty(void) {}
void parts_component_dirty(struct parts *parts) { (void)parts; }
void parts_input_reset_part(struct parts *parts) { (void)parts; }
void parts_widget_free(struct parts *parts) { (void)parts; }
void parts_panel_free(struct parts *parts) { (void)parts; }
void parts_scrollbar_free(struct parts *parts) { (void)parts; }
void parts_message_window_free(struct parts *parts) { (void)parts; }
void parts_clear_motion(struct parts *parts) { (void)parts; }
void parts_state_free(struct parts_state *state) { (void)state; }
void parts_state_reset(struct parts_state *state, enum parts_type type)
{
    memset(state, 0, sizeof(*state));
    state->type = type;
}
void mainex_v12_unregister_activity(int ex_id) { (void)ex_id; }

char *cjk_gbk_zenkaku_to_sjis_buf(const char *s, size_t len, char *buf, size_t cap, bool *changed)
{
    (void)len; (void)buf; (void)cap;
    if (changed) *changed = false;
    return (char *)s;
}

int PE_GetSpecialComponentType(int no) { (void)no; return -1; }

struct string *make_string(const char *str, size_t len)
{
    struct string *s = calloc(1, sizeof(*s) + len + 1);
    s->size = len;
    s->ref = 1;
    memcpy(s->text, str, len);
    return s;
}

struct string *string_dup(const struct string *in)
{
    return make_string(in->text, (size_t)in->size);
}

struct string *string_ref(struct string *s)
{
    if (s) s->ref++;
    return s;
}

void free_string(struct string *s)
{
    if (!s || s == &EMPTY_STRING) return;
    if (--s->ref <= 0) free(s);
}

static struct string *s_lit(const char *cstr)
{
    return make_string(cstr, (unsigned int)strlen(cstr));
}

static struct parts *parts_alloc(void)
{
    struct parts *p = xcalloc(1, sizeof(*p));
    TAILQ_INIT(&p->children);
    TAILQ_INIT(&p->motion);
    p->pending_parent = -1;
    return p;
}

static void parts_list_insert(struct parts *parts)
{
    TAILQ_INSERT_TAIL(&parts_list, parts, parts_list_entry);
}

static void parts_list_remove(struct parts *parts)
{
    TAILQ_REMOVE(&parts_list, parts, parts_list_entry);
}

void parts_list_resort(struct parts *parts) { (void)parts; }
static void dirty_list_remove(struct parts *parts) { (void)parts; }

struct parts *parts_try_get(int parts_no)
{
    return ht_get_int(parts_table, parts_no, NULL);
}

struct parts_layout_box *parts_get_layout_box(struct parts *parts)
{
    parts->states[0].type = PARTS_LAYOUT_BOX;
    return &parts->states[0].layout_box;
}

struct page *alloc_page(enum page_type type, int type_index, int nr_vars)
{
    struct page *p = xcalloc(1, sizeof(*p) + (size_t)nr_vars * sizeof(union vm_value));
    p->type = type;
    p->a_type = type_index;
    p->nr_vars = nr_vars;
    return p;
}

void delete_page_vars(struct page *page) { (void)page; }
void free_page(struct page *page) { free(page); }

struct page *array_pushback(struct page *dst, union vm_value data, enum ain_data_type data_type, int struct_type)
{
    (void)data_type;
    (void)struct_type;
    if (!dst) {
        dst = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 1);
        dst->values[0] = data;
        return dst;
    }
    int n = dst->nr_vars;
    dst = xrealloc(dst, sizeof(*dst) + (size_t)(n + 1) * sizeof(union vm_value));
    dst->values[n] = data;
    dst->nr_vars = n + 1;
    return dst;
}

int PE_GetControllerIndex(int id)
{
    for (int i = 0; i < ctrl_stack.nr_controllers; i++) {
        if (ctrl_stack.ids[i] == id)
            return i;
    }
    return -1;
}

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

static struct activity *activities;

static void parts_change_controller(struct parts *parts, int index);
int PE_GetFreeNumber(void);
bool PE_IsExist(int parts_no);
void parts_release(int parts_no);
"""

HARNESS_MAIN = r"""
static void reset_state(void)
{
    PE_ReleaseActivities();
    parts_current = &live_context;
    while (!TAILQ_EMPTY(&parts_list)) {
        struct parts *p = TAILQ_FIRST(&parts_list);
        TAILQ_REMOVE(&parts_list, p, parts_list_entry);
        free(p);
    }
    TAILQ_INIT(&parts_list);
    TAILQ_INIT(&dirty_list);
    memset(&live_ht, 0, sizeof(live_ht));
    memset(&bg_ht, 0, sizeof(bg_ht));
    live_context.table = (struct hash_table *)&live_ht;
    bg_context.table = (struct hash_table *)&bg_ht;
    TAILQ_INIT(&bg_context.list);
    TAILQ_INIT(&bg_context.dirty);
    memset(&ctrl_stack, 0, sizeof(ctrl_stack));
    live_context.next_free_no = 1000010000;
    bg_context.next_free_no = 1000010000;
    parts_v2 = true;
    parts_multi_controller = true;
    ctrl_stack_init();
}

/* Bug 1 & Bug 2 core scenario:
 * 1. SceneParty #1 opens on controller 2, creates StandView activity A with
 *    Base -> Image -> {Player, Frame}.
 * 2. SceneParty #1 closes via PE_RemoveController BEFORE StandView's delayed
 *    CActivityWrap@1 destructor calls PE_ReleaseActivity(A).
 * 3. SceneParty #2 (or SceneMap / MapPlayerParamView) opens and creates
 *    activity B (StandView #2 or PlayerParamDetailView with GaugeLevel/GaugeHp).
 * 4. Delayed PE_ReleaseActivity(A) finally runs on the next frame.
 * Must:
 *  - Detach A's released parts on PE_RemoveController while keeping A in
 *    `activities` so PE_ReleaseActivity(A) still returns true.
 *  - Allocate strictly fresh part numbers for B (no collision with A).
 *  - Keep every part of B alive, properly parented, and with intact component type.
 */
static void test_remove_controller_then_delayed_release_activity_preserves_new_scene(void)
{
    reset_state();
    // Controller 1: SceneMap with MapPlayerParamView
    int ctrl_map = PE_AddController(-1);
    (void)ctrl_map;
    struct string *act_map = s_lit("PlayerParamDetailView");
    struct string *s_gl = s_lit("GaugeLevel");
    struct string *s_gh = s_lit("GaugeHp");
    assert(PE_CreateActivity(act_map));
    int map_gl = PE_GetFreeNumber();
    int map_gh = PE_GetFreeNumber();
    assert(map_gh == map_gl + 1);
    assert(PE_AddActivityParts(act_map, s_gl, map_gl));
    assert(PE_AddActivityParts(act_map, s_gh, map_gh));
    parts_get(map_gl)->states[0].type = PARTS_HGAUGE;
    parts_get(map_gh)->states[0].type = PARTS_HGAUGE;

    // Controller 2: SceneParty #1 with StandView #1
    int ctrl_party1 = PE_AddController(-1);
    (void)ctrl_party1;
    struct string *act_sv1 = s_lit("StandView:0");
    struct string *s_base = s_lit("Base");
    struct string *s_img = s_lit("Image");
    struct string *s_plr = s_lit("Player");
    struct string *s_frm = s_lit("Frame");
    assert(PE_CreateActivity(act_sv1));
    int sv1_base = PE_GetFreeNumber();
    int sv1_img = PE_GetFreeNumber();
    int sv1_plr = PE_GetFreeNumber();
    int sv1_frm = PE_GetFreeNumber();
    assert(PE_AddActivityParts(act_sv1, s_base, sv1_base));
    assert(PE_AddActivityParts(act_sv1, s_img, sv1_img));
    assert(PE_AddActivityParts(act_sv1, s_plr, sv1_plr));
    assert(PE_AddActivityParts(act_sv1, s_frm, sv1_frm));
    PE_SetParentPartsNumber(sv1_img, sv1_base);
    PE_SetParentPartsNumber(sv1_plr, sv1_img);
    PE_SetParentPartsNumber(sv1_frm, sv1_img);

    // Close SceneParty #1 via PE_RemoveController while act_sv1 handle is still alive
    struct page *erased = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 0);
    PE_RemoveController(&erased, -1);
    free(erased);

    // act_sv1 metadata must remain so CActivityWrap@1 -> PE_ReleaseActivity succeeds,
    // but all released part bindings must already be detached.
    assert(PE_IsExistActivity(act_sv1));
    assert(PE_NumofActivityParts(act_sv1) == 0);
    assert(!PE_IsExistActivityPartsByName(act_sv1, s_img));
    assert(!PE_IsExistActivityPartsByNumber(act_sv1, sv1_img));
    assert(PE_GetActivityPartsNumber(act_sv1, s_img) == 0);

    // Controller 2 (new): SceneParty #2 opens BEFORE act_sv1's delayed ReleaseActivity runs
    int ctrl_party2 = PE_AddController(-1);
    (void)ctrl_party2;
    struct string *act_sv2 = s_lit("StandView:1");
    assert(PE_CreateActivity(act_sv2));
    int sv2_base = PE_GetFreeNumber();
    int sv2_img = PE_GetFreeNumber();
    int sv2_plr = PE_GetFreeNumber();
    int sv2_frm = PE_GetFreeNumber();
    // Fresh monotonic IDs: zero overlap with sv1_*
    assert(sv2_base > sv1_frm);
    assert(PE_AddActivityParts(act_sv2, s_base, sv2_base));
    assert(PE_AddActivityParts(act_sv2, s_img, sv2_img));
    assert(PE_AddActivityParts(act_sv2, s_plr, sv2_plr));
    assert(PE_AddActivityParts(act_sv2, s_frm, sv2_frm));
    PE_SetParentPartsNumber(sv2_img, sv2_base);
    PE_SetParentPartsNumber(sv2_plr, sv2_img);
    PE_SetParentPartsNumber(sv2_frm, sv2_img);

    // Delayed CActivityWrap@1 destructor for StandView #1 now runs!
    struct page *erased2 = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 0);
    assert(PE_ReleaseActivity(act_sv1, &erased2));
    assert(erased2->nr_vars == 0);
    free(erased2);
    assert(!PE_IsExistActivity(act_sv1));

    // StandView #2 must be completely intact (Image & Frame alive, Player still child of Image)
    assert(parts_try_get(sv2_base) != NULL);
    assert(parts_try_get(sv2_img) != NULL);
    assert(parts_try_get(sv2_plr) != NULL);
    assert(parts_try_get(sv2_frm) != NULL);
    assert(parts_try_get(sv2_img)->parent == parts_try_get(sv2_base));
    assert(parts_try_get(sv2_plr)->parent == parts_try_get(sv2_img));
    assert(parts_try_get(sv2_frm)->parent == parts_try_get(sv2_img));

    // SceneMap's MapPlayerParamView gauges must also remain intact and report PARTS_HGAUGE (14)
    assert(PE_IsExistActivityPartsByName(act_map, s_gl));
    assert(PE_IsExistActivityPartsByName(act_map, s_gh));
    assert(PE_GetComponentType(map_gl, 1) == 14);
    assert(PE_GetComponentType(map_gh, 1) == 14);

    free_string(act_map); free_string(s_gl); free_string(s_gh);
    free_string(act_sv1); free_string(act_sv2);
    free_string(s_base); free_string(s_img); free_string(s_plr); free_string(s_frm);
}

/* Delayed CParts@1 AutoRelease calling PE_ReleaseParts(old_no) after controller
 * removal must not destroy a newly created part on the next scene. */
static void test_monotonic_get_free_number_protects_delayed_cparts_release(void)
{
    reset_state();
    int c1 = PE_AddController(-1);
    (void)c1;
    int old_no = PE_GetFreeNumber();
    int old_no2 = PE_GetFreeNumber();
    // Consecutive calls without parts_get must return distinct numbers
    assert(old_no2 == old_no + 1);
    (void)parts_get(old_no);
    (void)parts_get(old_no2);

    struct page *erased = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, 0);
    PE_RemoveController(&erased, -1);
    free(erased);
    assert(parts_try_get(old_no) == NULL);

    int c2 = PE_AddController(-1);
    (void)c2;
    int new_no = PE_GetFreeNumber();
    assert(new_no > old_no2);
    struct parts *new_part = parts_get(new_no);

    // Delayed CParts@1 AutoRelease fires for old_no and old_no2
    PE_ReleaseParts(old_no);
    PE_ReleaseParts(old_no2);
    assert(parts_try_get(new_no) == new_part);
}

/* Loading a save with dynamic part numbers advances next_free_no past the highest
 * loaded dynamic part so post-load allocations never collide with holes. */
static void test_save_load_parts_get_advances_next_free_no(void)
{
    reset_state();
    // Simulate save load restoring a dynamic part at 1000010500 (with holes below it)
    (void)parts_get(1000010500);
    int next_no = PE_GetFreeNumber();
    assert(next_no == 1000010501);
    // Out-of-range sentinel / huge part numbers must not push next_free_no near INT_MAX
    (void)parts_get(2000000000);
    int after_huge = PE_GetFreeNumber();
    assert(after_huge == 1000010502);
}

/* Releasing a cloned BackScene context (background=true) must NOT detach part
 * numbers from live activities even though BackScene clones the same part numbers. */
static void test_background_context_release_does_not_detach_live_activity(void)
{
    reset_state();
    struct string *act = s_lit("LiveAct");
    struct string *pname = s_lit("GaugeHp");
    assert(PE_CreateActivity(act));
    int no = PE_GetFreeNumber();
    assert(PE_AddActivityParts(act, pname, no));
    assert(PE_IsExistActivityPartsByName(act, pname));

    // Switch to background BackScene context, insert a clone with the same `no`, then release it
    parts_current = &bg_context;
    (void)parts_get(no);
    parts_release(no);
    parts_current = &live_context;

    // Live activity binding and live part must remain completely untouched
    assert(PE_IsExistActivityPartsByName(act, pname));
    assert(PE_GetActivityPartsNumber(act, pname) == no);
    assert(parts_try_get(no) != NULL);

    free_string(act);
    free_string(pname);
}

int main(void)
{
    test_remove_controller_then_delayed_release_activity_preserves_new_scene();
    test_monotonic_get_free_number_protects_delayed_cparts_release();
    test_save_load_parts_get_advances_next_free_no();
    test_background_context_release_does_not_detach_live_activity();
    puts("test_dohna_activity_part_reuse_regressions: OK");
    return 0;
}
"""


class DohnaActivityPartReuseRegressionTests(unittest.TestCase):
    def test_activity_detach_and_monotonic_free_numbers(self):
        parts_funcs = [
            "parts_v2_controller_root_id",
            "parts_v2_controller_root",
            "parts_get",
            "parts_release",
            "PE_ReleaseParts",
            "PE_SetParentPartsNumber",
            "PE_GetComponentType",
            "PE_GetFreeNumber",
            "PE_IsExist",
            "ctrl_stack_init",
            "parts_change_controller",
            "ctrl_stack_reindex",
            "PE_AddController",
            "parts_release_controller_children",
            "parts_clear_int_output",
            "PE_RemoveController",
        ]
        activity_funcs = [
            "free_activity_intents_and_funcs",
            "activity_name_eq",
            "find_activity",
            "find_part",
            "PE_IsExistActivity",
            "PE_CreateActivity",
            "PE_AddActivityParts",
            "PE_RemoveActivityParts",
            "PE_RemoveAllActivityParts",
            "PE_ReleaseActivity",
            "PE_ReleaseActivities",
            "parts_activity_on_part_released",
            "PE_NumofActivityParts",
            "PE_IsExistActivityPartsByName",
            "PE_IsExistActivityPartsByNumber",
            "PE_GetActivityPartsNumber",
        ]
        code = HARNESS_PREFIX
        code += "\n".join(extract_function("xsystem4/src/parts/activity.c", f) for f in activity_funcs)
        code += "\n"
        code += "\n".join(extract_function("xsystem4/src/parts/parts.c", f) for f in parts_funcs)
        code += "\n" + HARNESS_MAIN

        sdl_cflags = subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True).split()
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test.c"
            exe = Path(tmp) / "test"
            src.write_text(code, encoding="utf-8")
            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE", "-DUSE_GLES",
                    "-Wall", "-Wextra", "-Werror", "-Wno-misleading-indentation",
                    *sdl_cflags,
                    f"-I{XS4_ROOT / 'include'}",
                    f"-I{XS4_ROOT / 'src'}",
                    f"-I{XS4_ROOT / 'subprojects/libsys4/include'}",
                    str(src), "-lm", "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn("OK", res.stdout)

    def test_heap_unref_prunes_delegate_target_closure_cycle(self):
        """Reproduces Dohna Dohna PartyPlayerViewCollection -> PartyPlayerView cycle:
        PartyPlayerViewCollection (target T) creates a PartyPlayerView (child V) in
        a local frame L (L holds a strong ref to V), and binds lambdas targeting T
        with closure env L onto V's delegates. When T is freed, heap_unref() must
        prune T's dead entries from V's delegates and release env L so V (and its
        PlayerSummaryView / StandView user components) is destroyed before
        PE_RemoveController tears down the layer.
        """
        heap_harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/string.h"
#include "vm/heap.h"
#include "vm/page.h"

static struct ain fake_ain = { .version = 14 };
struct ain *ain = &fake_ain;

static int delegate_remove_events = 0;
static int child_destroyed = 0;
static int env_destroyed = 0;
static int target_slot_global = -1;
static int child_slot_global = -1;
static int env_slot_global = -1;
static int dg1_slot_global = -1;
static int dg2_slot_global = -1;

void *_xcalloc(size_t nmemb, size_t size, const char *func)
{
    (void)func;
    void *p = calloc(nmemb, size);
    assert(p != NULL);
    return p;
}

void *_xmalloc(size_t size, const char *func)
{
    (void)func;
    void *p = malloc(size);
    assert(p != NULL);
    return p;
}

void *_xrealloc(void *ptr, size_t size, const char *func)
{
    (void)func;
    void *p = realloc(ptr, size);
    assert(p != NULL);
    return p;
}

void _vm_error(const char *fmt, ...)
{
    fprintf(stderr, "VM_ERROR: %s\n", fmt);
    abort();
}

void sys_warning(const char *fmt, ...) { (void)fmt; }
void sys_message(const char *fmt, ...) { (void)fmt; }
struct string EMPTY_STRING = { .size = 0, .ref = 1 };
const char *display_sjis0(const char *s) { return s ? s : ""; }
const char *ain_strtype(struct ain *a, enum ain_data_type t, int st) { (void)a; (void)t; (void)st; return ""; }
struct string *string_ref(struct string *s) { if (s) s->ref++; return s; }
void free_string(struct string *s) { if (s && --s->ref <= 0) free(s); }
void print_page(struct page *page) { (void)page; }
int delegate_stride(void) { return 4; }
void vm_delegate_on_remove(struct page *page, int index) { (void)page; (void)index; delegate_remove_events++; }

struct page *alloc_page(enum page_type type, int type_index, int nr_vars)
{
    struct page *p = xcalloc(1, sizeof(*p) + (size_t)nr_vars * sizeof(union vm_value));
    p->type = type;
    p->index = type_index;
    p->nr_vars = nr_vars;
    return p;
}

void free_page(struct page *page) { free(page); }
struct page *copy_page(struct page *src) { (void)src; return NULL; }
void delete_page_vars(struct page *page) { (void)page; }
void page_var_fini(struct page *page, int i, bool dtor) { (void)page; (void)i; (void)dtor; }

struct page *delegate_append_captured(struct page *dst, int obj, int fun, int env)
{
    (void)dst; (void)obj; (void)fun; (void)env;
    return dst;
}

#include "heap.c"

void delete_page(int slot)
{
    struct page *page = heap_get_page(slot);
    if (!page)
        return;
    heap_set_page(slot, NULL);
    if (slot == target_slot_global) {
        // Target T owns child V (member 0).
        int v = page->values[0].i;
        free_page(page);
        heap_unref(v);
        return;
    }
    if (slot == child_slot_global) {
        // Child V owns two delegate pages (members 0, 1).
        int d1 = page->values[0].i;
        int d2 = page->values[1].i;
        child_destroyed++;
        free_page(page);
        heap_unref(d1);
        heap_unref(d2);
        return;
    }
    if (slot == env_slot_global) {
        // Closure env L captures child V (var 0).
        int v = page->values[0].i;
        env_destroyed++;
        free_page(page);
        heap_unref(v);
        return;
    }
    if (page->type == DELEGATE_PAGE) {
        for (int i = 0; i < page->nr_vars; i += 4) {
            if (page->values[i + 3].i >= 0)
                heap_unref(page->values[i + 3].i);
        }
        free_page(page);
        return;
    }
    free_page(page);
}

static int make_delegate_to(int target, int fun, int env)
{
    struct page *dg = alloc_page(DELEGATE_PAGE, 0, 4);
    dg->values[0].i = target;
    dg->values[1].i = fun;
    dg->values[2].i = (int)heap_get_seq(target);
    dg->values[3].i = env;
    heap_ref(env);
    dg->delegate.end = 1;
    return heap_alloc_page(dg);
}

int main(void)
{
    heap_init();

    // Create target T (PartyPlayerViewCollection), child V (PartyPlayerView),
    // and closure env L (CreateView local page capturing V).
    struct page *p_env = alloc_page(LOCAL_PAGE, 1, 1);
    p_env->local.parent_page = -1;
    env_slot_global = heap_alloc_page(p_env); // ref = 1 (CreateView frame)

    struct page *p_child = alloc_page(STRUCT_PAGE, 2, 2);
    child_slot_global = heap_alloc_page(p_child); // ref = 1

    struct page *p_target = alloc_page(STRUCT_PAGE, 3, 1);
    p_target->values[0].i = child_slot_global; // T owns V (V.ref = 1)
    target_slot_global = heap_alloc_page(p_target); // ref = 1

    // L captures V (V.ref = 2).
    p_env->values[0].i = child_slot_global;
    heap_ref(child_slot_global);

    // V's two event delegates bind lambdas targeting T with env L (L.ref = 3).
    dg1_slot_global = make_delegate_to(target_slot_global, 36809, env_slot_global);
    dg2_slot_global = make_delegate_to(target_slot_global, 36810, env_slot_global);
    p_child->values[0].i = dg1_slot_global;
    p_child->values[1].i = dg2_slot_global;

    // CreateView returns: drop stack frame ref to L (L.ref = 2, held by V's two delegates).
    heap_unref(env_slot_global);
    assert(heap[env_slot_global].ref == 2);
    assert(heap[child_slot_global].ref == 2);
    assert(child_destroyed == 0 && env_destroyed == 0);

    // Now SceneParty closes and releases T.
    // T's delete_page drops T->V (V.ref 2 -> 1), then T's slot finishes freeing
    // and prunes T's dead entries from dg1/dg2 -> L.ref 2 -> 0 -> L drops L->V
    // -> V.ref 1 -> 0 -> V is destroyed immediately!
    heap_unref(target_slot_global);

    assert(delegate_remove_events == 2);
    assert(env_destroyed == 1);
    assert(child_destroyed == 1);
    assert(heap[target_slot_global].ref == 0);
    assert(heap[env_slot_global].ref == 0);
    assert(heap[child_slot_global].ref == 0);
    assert(heap[dg1_slot_global].ref == 0);
    assert(heap[dg2_slot_global].ref == 0);

    printf("HEAP_PRUNE_OK\n");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "heap_test.c"
            exe = Path(tmp) / "heap_test"
            src.write_text(heap_harness, encoding="utf-8")
            subprocess.run(
                [
                    "cc", "-std=c11", "-D_DEFAULT_SOURCE",
                    "-Wall", "-Wextra", "-Werror",
                    f"-I{XS4_ROOT / 'include'}",
                    f"-I{XS4_ROOT / 'src'}",
                    f"-I{XS4_ROOT / 'subprojects/libsys4/include'}",
                    str(src), "-o", str(exe),
                ],
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn("HEAP_PRUNE_OK", res.stdout)


if __name__ == "__main__":
    unittest.main()
