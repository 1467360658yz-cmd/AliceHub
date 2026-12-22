#!/usr/bin/env python3
"""Host regression tests for activity intent/func persistence across PE_Save/PE_Load.

Verifies the Tsumamigui 3 recollection exit fix:
- Entering a recollection scene saves the live "回想" activity (slot -5).
- Exiting a recollection scene reloads slot -5 via ResumeLoad -> PE_Load ->
  parts_activities_load().
- Previously parts_activities_save/load dropped a->intents and a->funcs, so
  clicking the "戻る" (Back) button triggered IsExistIntentData("回想", "戻る") == false
  and silently did nothing.

Run: python3 xsystem4/test/native/test_activity_intents_save_regressions.py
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

#include "system4.h"
#include "system4/string.h"
#include "vm/page.h"
#include "parts.h"
#include "parts/parts_internal.h"
#include "iarray.h"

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

struct ex { int dummy; };
struct parts_context *parts_current = NULL;
static struct activity *activities = NULL;
struct string EMPTY_STRING = { .size = 0, .ref = 1 };

static struct parts g_fake_part = { .no = 101 };

struct parts *parts_try_get(int no) { return no == 101 ? &g_fake_part : NULL; }
static int mainex_v12_register_at(int id, struct ex *ex) { free(ex); return id; }
static void mainex_v12_unregister_activity(int id) { (void)id; }

void *_xcalloc(size_t n, size_t s, const char *f) { (void)f; return calloc(n, s); }
void *_xmalloc(size_t n, const char *f) { (void)f; return malloc(n); }
void *_xrealloc(void *p, size_t n, const char *f) { (void)f; return realloc(p, n); }
void free_string(struct string *s) { assert(s != NULL); if (s != &EMPTY_STRING) free(s); }
struct string *string_dup(const struct string *s)
{
    size_t len = s ? s->size : 0;
    struct string *r = calloc(1, sizeof(*r) + len + 1);
    r->size = len;
    if (len) memcpy(r->text, s->text, len);
    return r;
}

static bool activity_name_eq(const char *a, const char *b) { return a && b && strcmp(a, b) == 0; }
static struct activity *find_activity(struct string *name)
{
    for (struct activity *a = activities; a; a = a->next)
        if (activity_name_eq(a->name->text, name->text)) return a;
    return NULL;
}
static struct activity_intent *find_intent(struct activity *a, struct string *part_name)
{
    if (a) for (struct activity_intent *it = a->intents; it; it = it->next)
        if (activity_name_eq(it->src->text, part_name->text)) return it;
    return NULL;
}
static struct string *mkstr(const char *s)
{
    size_t len = strlen(s);
    struct string *r = calloc(1, sizeof(*r) + len + 1);
    r->size = len;
    memcpy(r->text, s, len);
    return r;
}

void iarray_write(struct iarray_writer *w, int v)
{
    if (w->size >= w->allocated) {
        w->allocated = w->allocated ? w->allocated * 2 : 64;
        w->data = realloc(w->data, (size_t)w->allocated * sizeof(int));
    }
    w->data[w->size++] = v;
}
void iarray_write_string(struct iarray_writer *w, struct string *s)
{
    if (!s) { iarray_write(w, 0); return; }
    for (int i = 0; i < s->size; i++) iarray_write(w, (unsigned char)s->text[i]);
    iarray_write(w, 0);
}
int iarray_read(struct iarray_reader *r)
{
    if (r->pos >= r->size) { r->error = 1; return 0; }
    return r->data[r->pos++].i;
}
struct string *iarray_read_string(struct iarray_reader *r)
{
    char buf[256];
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

static void free_activity_intents_and_funcs(struct activity *a)
{
    while (a->intents) {
        struct activity_intent *it = a->intents;
        a->intents = it->next;
        free_string(it->src);
        for (int i = 0; i < it->nr_dests; i++) free_string(it->dests[i]);
        free(it->dests);
        free(it);
    }
    while (a->funcs) {
        struct activity_func *fn = a->funcs;
        a->funcs = fn->next;
        free_string(fn->part_name);
        free_string(fn->id);
        free_string(fn->func);
        free(fn);
    }
}
static void free_activity_metadata(struct activity *a)
{
    while (a->parts) {
        struct activity_part *p = a->parts;
        a->parts = p->next;
        free_string(p->name);
        free(p);
    }
    free_activity_intents_and_funcs(a);
    free_string(a->name);
    free_string(a->background);
    free_string(a->ex_text);
    free(a->keys);
    free(a);
}
static void limit_evenicle_backlog_width(struct activity *a) { (void)a; }
static void clear_activities_metadata(void)
{
    while (activities) {
        struct activity *a = activities;
        activities = a->next;
        free_activity_metadata(a);
    }
}

__EXTRACTED_PARTS_ACTIVITIES_SAVE__
__EXTRACTED_PARTS_ACTIVITIES_LOAD__
__EXTRACTED_IS_EXIST_INTENT__
__EXTRACTED_GET_INTENT_TYPE__

static struct iarray_reader make_reader(const struct iarray_writer *w, union vm_value **out_vals)
{
    union vm_value *vals = calloc((size_t)(w->size > 0 ? w->size : 1), sizeof(*vals));
    for (unsigned i = 0; i < w->size; i++) vals[i].i = w->data[i];
    *out_vals = vals;
    struct iarray_reader r = { .data = vals, .size = w->size, .pos = 0, .error = 0 };
    return r;
}

int main(void)
{
    /* Build a "replay" activity mirroring Tsumamigui 3's 回想 screen. */
    struct activity *a = calloc(1, sizeof(*a));
    a->name = mkstr("replay");
    a->background = mkstr("");
    a->ex_text = mkstr("ext");
    a->ex_id = -1;
    a->nr_keys = 1;
    a->keys = calloc(1, sizeof(int));
    a->keys[0] = 27;

    struct activity_part *p = calloc(1, sizeof(*p));
    p->name = mkstr("back");
    p->no = 101;
    p->closed = true;
    p->locked = false;
    a->parts = p;

    struct activity_intent *it1 = calloc(1, sizeof(*it1));
    it1->src = mkstr("back");
    it1->type = 1; /* remove/exit activity */
    it1->nr_dests = 2;
    it1->dests = calloc(2, sizeof(*it1->dests));
    it1->dests[0] = mkstr("title");
    it1->dests[1] = mkstr("menu");
    struct activity_intent *it2 = calloc(1, sizeof(*it2));
    it2->src = mkstr("next");
    it2->type = 0;
    it2->nr_dests = 0;
    it1->next = it2;
    a->intents = it1;

    struct activity_func *fn = calloc(1, sizeof(*fn));
    fn->part_name = mkstr("back");
    fn->state = 1;
    fn->id = mkstr("click");
    fn->func = mkstr("OnBack");
    a->funcs = fn;

    activities = a;

    /* 1. Round-trip at v39 preserves intents (order, type, dests) and funcs. */
    struct iarray_writer w = {0};
    parts_activities_save(&w);
    union vm_value *vals = NULL;
    struct iarray_reader r = make_reader(&w, &vals);
    parts_activities_load(&r, 39);
    assert(!r.error);
    assert(r.pos == r.size);

    struct string *act_name = mkstr("replay");
    struct string *back_name = mkstr("back");
    struct string *next_name = mkstr("next");
    assert(PE_IsExistActivityIntentData(act_name, back_name));
    assert(PE_GetActivityIntentDataType(act_name, back_name) == 1);
    assert(PE_IsExistActivityIntentData(act_name, next_name));

    struct activity *loaded = find_activity(act_name);
    assert(loaded != NULL);
    assert(loaded->intents != NULL);
    assert(strcmp(loaded->intents->src->text, "back") == 0);
    assert(loaded->intents->nr_dests == 2);
    assert(strcmp(loaded->intents->dests[0]->text, "title") == 0);
    assert(strcmp(loaded->intents->dests[1]->text, "menu") == 0);
    assert(loaded->intents->next != NULL);
    assert(strcmp(loaded->intents->next->src->text, "next") == 0);
    assert(loaded->funcs != NULL);
    assert(strcmp(loaded->funcs->part_name->text, "back") == 0);
    assert(loaded->funcs->state == 1);
    assert(strcmp(loaded->funcs->id->text, "click") == 0);
    assert(strcmp(loaded->funcs->func->text, "OnBack") == 0);
    assert(g_fake_part.activity_bind_count == 1);
    free(vals);
    free(w.data);

    /* 2. Legacy v38 stream loads cleanly without reading intents/funcs. */
    int v38_raw[] = {
        1,              /* nr_activities */
        'r', 0,         /* name */
        0,              /* background */
        0,              /* ex_text */
        -1,             /* ex_id */
        0,              /* nr_keys */
        1,              /* nr_parts */
        'b', 0, 101, 0, 0 /* part */
    };
    union vm_value v38_vals[sizeof(v38_raw) / sizeof(v38_raw[0])];
    for (size_t i = 0; i < sizeof(v38_raw) / sizeof(v38_raw[0]); i++) v38_vals[i].i = v38_raw[i];
    struct iarray_reader r38 = { .data = v38_vals, .size = (unsigned)(sizeof(v38_raw) / sizeof(v38_raw[0])), .pos = 0, .error = 0 };
    parts_activities_load(&r38, 38);
    assert(!r38.error);
    assert(r38.pos == r38.size);
    assert(activities != NULL);
    assert(activities->intents == NULL);
    assert(activities->funcs == NULL);

    /* 3. Corrupt oversized nr_intents sets r.error cleanly (no OOM/abort). */
    int bad_intents[] = {
        1, 'r', 0, 0, 0, -1, 0, 0, 999999
    };
    union vm_value bad_vals[sizeof(bad_intents) / sizeof(bad_intents[0])];
    for (size_t i = 0; i < sizeof(bad_intents) / sizeof(bad_intents[0]); i++) bad_vals[i].i = bad_intents[i];
    struct iarray_reader rb = { .data = bad_vals, .size = (unsigned)(sizeof(bad_intents) / sizeof(bad_intents[0])), .pos = 0, .error = 0 };
    parts_activities_load(&rb, 39);
    assert(rb.error == 1);

    /* 4. Truncated v39 save mid-destination-string must free safely (no NULL free_string). */
    int trunc_dest[] = {
        1, 'r', 0, 0, 0, -1, 0, 0,
        1,          /* nr_intents */
        'b', 0, 1,  /* src="b", type=1 */
        2,          /* nr_dests=2 */
        'x', 'y'    /* truncated before NUL terminator of dest 0 */
    };
    union vm_value td_vals[sizeof(trunc_dest) / sizeof(trunc_dest[0])];
    for (size_t i = 0; i < sizeof(trunc_dest) / sizeof(trunc_dest[0]); i++) td_vals[i].i = trunc_dest[i];
    struct iarray_reader rtd = { .data = td_vals, .size = (unsigned)(sizeof(trunc_dest) / sizeof(trunc_dest[0])), .pos = 0, .error = 0 };
    parts_activities_load(&rtd, 39);
    assert(rtd.error == 1);

    clear_activities_metadata();
    free(act_name);
    free(back_name);
    free(next_name);
    printf("PASS\n");
    return 0;
}
"""


class ActivityIntentsSaveTests(unittest.TestCase):
    def test_activity_intents_and_funcs_roundtrip(self):
        code = (
            HARNESS
            .replace("__EXTRACTED_PARTS_ACTIVITIES_SAVE__", extract_function("xsystem4/src/parts/activity.c", "parts_activities_save"))
            .replace("__EXTRACTED_PARTS_ACTIVITIES_LOAD__", extract_function("xsystem4/src/parts/activity.c", "parts_activities_load"))
            .replace("__EXTRACTED_IS_EXIST_INTENT__", extract_function("xsystem4/src/parts/activity.c", "PE_IsExistActivityIntentData"))
            .replace("__EXTRACTED_GET_INTENT_TYPE__", extract_function("xsystem4/src/parts/activity.c", "PE_GetActivityIntentDataType"))
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test_act.c"
            exe = Path(tmp) / "test_act"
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
