#!/usr/bin/env python3
"""Host regression tests for LoadBackScene / PE_Load / parts_release_all hardening.

Verifies:
1. parts_release_all() frees per-context numeral fonts and textures even when
   parts_current->background is true (prevents GPU/heap leaks on BackScene scroll).
2. parts_release_internal() does not call parts_input_reset_part() for background
   contexts (prevents part-number collisions from clearing live input state).
3. PE_Load() / load_numeral_fonts() reject non-array pages, bad versions, oversized
   font/controller/part counts, and truncated BackScene streams cleanly instead of
   aborting via VM_ERROR / OOM.
4. PE_Load() breaks cyclic parts_v2 parent links instead of aborting via VM_ERROR.

Run: python3 xsystem4/test/native/test_load_backscene_regressions.py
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


HARNESS = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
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
#include "iarray.h"

#define CURRENT_SAVE_VERSION 39

static struct parts_context bg_ctx = {
    .list = TAILQ_HEAD_INITIALIZER(bg_ctx.list),
    .dirty = TAILQ_HEAD_INITIALIZER(bg_ctx.dirty),
    .background = true,
    .next_free_no = 1000010000,
};
struct parts_context *parts_current = &bg_ctx;
#define dirty_list (parts_current->dirty)
#define parts_table (parts_current->table)

bool parts_v2 = true;
bool parts_multi_controller = true;
uint64_t parts_render_gen = 0;

struct string EMPTY_STRING = { .size = 0, .ref = 1 };

static int g_deleted_textures = 0;
static int g_freed_strings = 0;
static int g_input_resets = 0;
static int g_vm_errors = 0;
static int g_warnings = 0;
static int g_font_inits = 0;
static int g_loaded_parts_calls = 0;
static int g_inject_cycle = 0;

static struct parts g_fake_parts[4];
static int g_nr_fake_parts = 0;
static struct parts *g_heap_part = NULL;

void *_xcalloc(size_t n, size_t s, const char *f) { (void)f; return calloc(n, s); }
void *_xmalloc(size_t n, const char *f) { (void)f; return malloc(n); }
void free_string(struct string *s) { if (s && s != &EMPTY_STRING) { g_freed_strings++; free(s); } }
void gfx_delete_texture(Texture *t) { if (t->handle) { g_deleted_textures++; t->handle = 0; } }
void _vm_error(const char *fmt, ...) { (void)fmt; g_vm_errors++; abort(); }
void sys_warning(const char *fmt, ...) { (void)fmt; g_warnings++; }
void parts_input_reset_part(struct parts *p) { (void)p; g_input_resets++; }
void parts_widget_free(struct parts *p) { (void)p; }
void parts_panel_free(struct parts *p) { (void)p; }
void parts_scrollbar_free(struct parts *p) { (void)p; }
void parts_message_window_free(struct parts *p) { (void)p; }
void parts_clear_motion(struct parts *p) { (void)p; }
static void parts_state_free(struct parts_state *s) { (void)s; }
void parts_state_reset(struct parts_state *s, enum parts_type t) { memset(s, 0, sizeof(*s)); s->type = t; }
void parts_list_remove(struct parts *p) { TAILQ_REMOVE(&parts_list, p, parts_list_entry); }
static void dirty_list_remove(struct parts *p) { if (p->dirty) TAILQ_REMOVE(&dirty_list, p, dirty_list_entry); }
static struct parts *parts_v2_controller_root(int c) { (void)c; return NULL; }
void parts_component_dirty(struct parts *p) { (void)p; }
void parts_activity_on_part_released(int n) { (void)n; }
void ht_remove_int(struct hash_table *ht, int k) { (void)ht; (void)k; }
void *ht_get_int(struct hash_table *ht, int k, void *d)
{
    (void)ht;
    for (int i = 0; i < g_nr_fake_parts; i++) {
        if (g_fake_parts[i].no == k)
            return &g_fake_parts[i];
    }
    if (g_heap_part && g_heap_part->no == k)
        return g_heap_part;
    return d;
}
struct parts *parts_try_get(int no) { return ht_get_int(NULL, no, NULL); }
void parts_engine_dirty(void) {}
void parts_engine_clean(void) {}
void parts_world_matrix(struct parts *p, mat4 out) { (void)p; glm_mat4_identity(out); }
void parts_numeral_font_init(struct parts_numeral_font *f) { (void)f; g_font_inits++; }
static bool load_native_parts_scene(struct page *b) { (void)b; return false; }
void PE_ReleaseMessage(void) {}
void PE_SetClickMissSoundName(struct string *s) { (void)s; }
void parts_activities_load(struct iarray_reader *r, int v) { (void)r; (void)v; }
void parts_input_load_state(struct iarray_reader *r, int v) { (void)r; (void)v; }
void parts_motion_restore_state(bool m, int t, int e) { (void)m; (void)t; (void)e; }
static struct parts_motion *load_parts_motion(struct iarray_reader *r, int v) { (void)r; (void)v; return calloc(1, sizeof(struct parts_motion)); }
void PE_AddMotionSound_name(struct string *n, int t) { (void)n; (void)t; }
void PE_AddMotionSound(int n, int t) { (void)n; (void)t; }
void parts_activities_reconcile_legacy(void) {}
void parts_input_load_legacy_state(void) {}
parts_motion_add_global_t parts_motion_add_global_fn = NULL;

bool iarray_init_reader(struct iarray_reader *r, struct page *a, const char *hdr)
{
    if (!a || a->type != ARRAY_PAGE) { r->error = 1; return false; }
    r->data = a->values;
    r->size = a->nr_vars;
    r->pos = 0;
    r->error = 0;
    if (hdr) {
        for (const char *p = hdr; *p; p++) {
            if (r->pos >= r->size || r->data[r->pos++].i != *p) { r->error = 1; return false; }
        }
        if (r->pos >= r->size || r->data[r->pos++].i != 0) { r->error = 1; return false; }
    }
    return true;
}
int iarray_read(struct iarray_reader *r)
{
    if (r->pos >= r->size) { r->error = 1; return 0; }
    return r->data[r->pos++].i;
}
struct string *iarray_read_string(struct iarray_reader *r)
{
    char buf[128];
    size_t len = 0;
    int c;
    while ((c = iarray_read(r))) {
        if (len + 1 < sizeof(buf)) buf[len++] = (char)(c & 0xff);
    }
    struct string *s = calloc(1, sizeof(*s) + len + 1);
    s->size = len;
    memcpy(s->text, buf, len);
    return s;
}
struct string *iarray_read_string_or_null(struct iarray_reader *r)
{
    struct string *s = iarray_read_string(r);
    if (!s->text[0]) { free(s); return NULL; }
    return s;
}

static void load_parts(struct iarray_reader *r, int version, int target_no,
        const void *fonts)
{
    (void)version; (void)target_no; (void)fonts;
    int no = iarray_read(r);
    int pending = iarray_read(r);
    if (r->error) return;
    g_loaded_parts_calls++;
    if (g_inject_cycle && g_nr_fake_parts < 4) {
        struct parts *p = calloc(1, sizeof(*p));
        TAILQ_INIT(&p->children);
        p->no = no;
        p->pending_parent = pending;
        g_fake_parts[g_nr_fake_parts] = *p;
        free(p);
        struct parts *fp = &g_fake_parts[g_nr_fake_parts++];
        TAILQ_INIT(&fp->children);
        TAILQ_INSERT_TAIL(&parts_list, fp, parts_list_entry);
    }
}

__EXTRACTED_PARTS_RELEASE_INTERNAL__
__EXTRACTED_PARTS_RELEASE__
__EXTRACTED_PARTS_RELEASE_ALL__
__EXTRACTED_LOAD_NUMERAL_FONTS__
__EXTRACTED_PE_LOAD__

static struct page *make_iarray(const int *vals, int n)
{
    size_t count = (size_t)(n > 0 ? n : 1);
    struct page *p = calloc(1, sizeof(*p) + count * sizeof(union vm_value));
    p->type = ARRAY_PAGE;
    p->nr_vars = n;
    for (int i = 0; i < n; i++) p->values[i].i = vals[i];
    return p;
}

int main(void)
{
    /* Test 1: parts_release_all frees fonts and textures in background context. */
    bg_ctx.background = true;
    bg_ctx.font_count = 2;
    bg_ctx.fonts = calloc(2, sizeof(struct parts_numeral_font));
    bg_ctx.fonts[0].cg[0].handle = 11;
    bg_ctx.fonts[0].cg[5].handle = 22;
    bg_ctx.fonts[0].cg_name = calloc(1, sizeof(struct string) + 4);
    bg_ctx.fonts[1].cg[11].handle = 33;
    parts_release_all();
    assert(bg_ctx.fonts == NULL);
    assert(bg_ctx.font_count == 0);
    assert(g_deleted_textures == 3);
    assert(g_freed_strings == 1);

    /* Test 2: parts_release_internal skips parts_input_reset_part in background context. */
    struct parts *p = calloc(1, sizeof(*p));
    TAILQ_INIT(&p->children);
    p->no = 42;
    g_heap_part = p;
    TAILQ_INSERT_TAIL(&parts_list, p, parts_list_entry);
    bg_ctx.background = true;
    g_input_resets = 0;
    parts_release(42);
    g_heap_part = NULL;
    assert(g_input_resets == 0);
    assert(TAILQ_EMPTY(&parts_list));

    /* Test 2b: live context still resets input state on release. */
    p = calloc(1, sizeof(*p));
    TAILQ_INIT(&p->children);
    p->no = 43;
    g_heap_part = p;
    TAILQ_INSERT_TAIL(&parts_list, p, parts_list_entry);
    bg_ctx.background = false;
    g_input_resets = 0;
    parts_release(43);
    g_heap_part = NULL;
    assert(g_input_resets == 1);
    bg_ctx.background = true;

    /* Test 3: PE_Load rejects non-ARRAY_PAGE cleanly. */
    struct page bad_page = { .type = STRUCT_PAGE };
    struct page *bad_ptr = &bad_page;
    assert(!PE_Load(&bad_ptr));
    assert(g_vm_errors == 0);

    /* Test 4: PE_Load rejects negative version cleanly. */
    int bad_ver[] = { 'X', 'P', 'E', 0, -1 };
    struct page *pv = make_iarray(bad_ver, 5);
    assert(!PE_Load(&pv));
    free(pv);

    /* Test 5: PE_Load rejects oversized numeral font count without OOM/abort. */
    int bad_fonts[] = { 'X', 'P', 'E', 0, 38, 1000000 };
    struct page *pf = make_iarray(bad_fonts, 6);
    assert(!PE_Load(&pf));
    assert(bg_ctx.fonts == NULL);
    assert(bg_ctx.font_count == 0);
    assert(g_vm_errors == 0);
    free(pf);

    /* Test 6: PE_Load rejects invalid controller count cleanly (no VM_ERROR). */
    int bad_ctrl[] = { 'X', 'P', 'E', 0, 38, 0, 0, 9999 };
    struct page *pc = make_iarray(bad_ctrl, 8);
    assert(!PE_Load(&pc));
    assert(g_vm_errors == 0);
    free(pc);

    /* Test 7: PE_Load rejects truncated controller stack cleanly. */
    int trunc_ctrl[] = { 'X', 'P', 'E', 0, 38, 0, 0, 4, 0, 1 };
    struct page *ptc = make_iarray(trunc_ctrl, 10);
    assert(!PE_Load(&ptc));
    assert(g_vm_errors == 0);
    free(ptc);

    /* Test 8: PE_Load rejects oversized nr_parts cleanly. */
    int bad_parts[] = { 'X', 'P', 'E', 0, 38, 0, 0, 0, 0, 0, 500000 };
    struct page *pp = make_iarray(bad_parts, 11);
    assert(!PE_Load(&pp));
    assert(g_vm_errors == 0);
    free(pp);

    /* Test 9: PE_Load rejects truncated BackScene parts stream cleanly. */
    int trunc_parts[] = { 'X', 'P', 'E', 0, 38, 0, 0, 0, 0, 0, 1, 100 };
    struct page *ptp = make_iarray(trunc_parts, 12);
    assert(!PE_Load(&ptp));
    assert(g_vm_errors == 0);
    free(ptp);

    /* Test 10: PE_Load breaks cyclic parts_v2 parent links instead of VM_ERROR. */
    g_inject_cycle = 1;
    g_nr_fake_parts = 0;
    g_warnings = 0;
    TAILQ_INIT(&parts_list);
    int cyclic[] = {
        'X', 'P', 'E', 0, 38,
        0,          /* nr numeral fonts */
        0, 0, 0,    /* ctrl_stack: active, nr_controllers, overlay_id */
        0,          /* click_miss_sound */
        2,          /* nr_parts */
        10, 20,     /* part 10 pending_parent=20 */
        20, 10,     /* part 20 pending_parent=10 */
        0           /* has_foreground_state = false (backscene) */
    };
    struct page *pcyc = make_iarray(cyclic, (int)(sizeof(cyclic) / sizeof(cyclic[0])));
    assert(PE_Load(&pcyc));
    assert(g_vm_errors == 0);
    assert(g_warnings >= 1);
    assert(g_nr_fake_parts == 2);
    /* One link must have been broken to NULL to prevent a cycle. */
    assert(!(g_fake_parts[0].parent && g_fake_parts[1].parent));
    free(pcyc);

    printf("PASS\n");
    return 0;
}
"""


class LoadBackSceneRegressionTests(unittest.TestCase):
    def test_load_backscene_and_background_release(self):
        code = (
            HARNESS
            .replace("__EXTRACTED_PARTS_RELEASE_INTERNAL__", extract_function("xsystem4/src/parts/parts.c", "parts_release_internal"))
            .replace("__EXTRACTED_PARTS_RELEASE__", extract_function("xsystem4/src/parts/parts.c", "parts_release"))
            .replace("__EXTRACTED_PARTS_RELEASE_ALL__", extract_function("xsystem4/src/parts/parts.c", "parts_release_all"))
            .replace("__EXTRACTED_LOAD_NUMERAL_FONTS__", extract_function("xsystem4/src/parts/save.c", "load_numeral_fonts"))
            .replace("__EXTRACTED_PE_LOAD__", extract_function("xsystem4/src/parts/save.c", "PE_Load"))
        )
        # Replace xmalloc/xcalloc macros only where headers aren't used; compile directly with XS4 includes.
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test_backscene.c"
            exe = Path(tmp) / "test_backscene"
            src.write_text(code, encoding="utf-8")
            cmd = [
                "cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra",
                "-Wno-unused-function", "-Wno-unused-parameter",
                f"-I{XS4_ROOT / 'include'}",
                f"-I{XS4_ROOT / 'subprojects/libsys4/include'}",
                f"-I{XS4_ROOT / 'src/hll'}",
                f"-I{XS4_ROOT / 'src'}",
                *(["-I/usr/include/SDL2"] if Path("/usr/include/SDL2").exists() else []),
                str(src), "-o", str(exe), "-lm",
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True)
            if proc.returncode != 0:
                self.fail(f"compile failed:\n{proc.stdout}\n{proc.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, f"test failed:\n{run.stdout}\n{run.stderr}")
            self.assertIn("PASS", run.stdout)


if __name__ == "__main__":
    unittest.main()
