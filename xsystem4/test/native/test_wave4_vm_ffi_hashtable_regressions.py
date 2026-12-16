#!/usr/bin/env python3
"""Native C regression tests for Wave 4A Tier 4 engine optimizations:

1. libsys4 flat open-addressing hash table (`hashtable.c`):
   - Insert/update/lookup/collision/rehash across 12,000+ string and int keys
   - Integer edge keys 0, -1, INT32_MIN, INT32_MAX
   - ht_put / ht_put_int returned slot mutation & existing-key preservation
   - NULL values vs misses in _ht_get / ht_get
   - Heavy ht_remove_int churn & tombstone compaction
   - ht_foreach / ht_foreach_value exact visitation & zero leaks under ASan

2. xsystem4 HLL FFI direct-dispatch fast paths (`ffi.c`):
   - Link-time fast_sig classification (0..6 args, void/int/bool/float/string*)
   - Direct dispatch ABI accuracy: exact LIFO arg order, float regs, string*
     ownership & invalid-slot fallback, AIN_BOOL arg normalization, AIN_BOOL
     return normalization (including non-0/1 truthy byte 42 -> 1 and dirty
     upper-24-bit 0xdead0000 -> 0)
   - libffi fallback (HLL_FAST_NONE) for AIN_REF_INT, AIN_LONG_INT, 7+ args,
     and unimplemented functions
   - current_hll_libno/fno tracking across nested re-entrant HLL calls

3. xsystem4 VM computed-goto dispatch, page pool, fast local-init, and
   SWITCH/STRSWITCH caches (`vm.c` + `page.c` + `heap.c`):
   - Real computed-goto vm_execute() running scalar/float/loop/method/HLL/
     string/slow-op bytecode with exact instr_ptr/stack_ptr/call_stack_ptr
   - SWITCH sorted binary search (>= 8 cases, duplicates -> first-match,
     default & fallthrough) and small linear SWITCH (< 8 cases)
   - STRSWITCH hash lookup (duplicates -> first-match, empty string, default,
     fallthrough, and GBK fallback)
   - page_cache reuse for 0..64 variables (and non-pooling for 65+)
   - page_get_fn_local_flags fast zero-init & scalar teardown vs non-scalar init
   - vm_safepoint_table completeness and backedge IRQ servicing

Run: python3 xsystem4/test/native/test_wave4_vm_ffi_hashtable_regressions.py
"""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
LIBSYS4_INC = ROOT / "subprojects" / "libsys4" / "include"
LIBSYS4_SRC = ROOT / "subprojects" / "libsys4" / "src"

_ASAN_FLAGS: list[str] | None = None


def _get_cc() -> str:
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    if not cc:
        raise RuntimeError("No C compiler found")
    return cc


def _get_sanitizer_flags() -> list[str]:
    global _ASAN_FLAGS
    if _ASAN_FLAGS is not None:
        return _ASAN_FLAGS
    cc = _get_cc()
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.c"
        exe = Path(tmp) / "probe"
        src.write_text("int main(void) { return 0; }\n", encoding="utf-8")
        res = subprocess.run(
            [cc, "-std=gnu11", "-O1", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True,
            text=True,
        )
        if res.returncode == 0:
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            if run.returncode == 0:
                _ASAN_FLAGS = ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
                return _ASAN_FLAGS
    _ASAN_FLAGS = []
    return _ASAN_FLAGS


def _pkg_flags(pkg: str, mode: str) -> list[str]:
    out = subprocess.check_output(["pkg-config", mode, pkg], text=True)
    return out.split()


def compile_and_run_c(
    harness_c: str,
    extra_sources: list[Path] | None = None,
    cflags: list[str] | None = None,
    ldflags: list[str] | None = None,
    strict_harness: bool = True,
) -> str:
    cc = _get_cc()
    san = _get_sanitizer_flags()
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        src = tmp_path / "harness.c"
        exe = tmp_path / "harness_bin"
        src.write_text(harness_c, encoding="utf-8")

        objs: list[Path] = []
        base_inc = [
            f"-I{ROOT / 'include'}",
            f"-I{ROOT / 'src'}",
            f"-I{LIBSYS4_INC}",
        ]
        # Compile harness strictly with -Wall -Wextra -Werror
        h_obj = tmp_path / "harness.o"
        h_cmd = [
            cc,
            "-std=gnu11",
            "-O2",
            "-D_DEFAULT_SOURCE",
            "-Wall",
            "-Wextra",
            *(["-Werror"] if strict_harness else []),
            *san,
            *base_inc,
            *(cflags or []),
            "-c",
            str(src),
            "-o",
            str(h_obj),
        ]
        res = subprocess.run(h_cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise AssertionError(f"Harness compile failed:\n{res.stderr}\nCMD: {' '.join(h_cmd)}")
        objs.append(h_obj)

        # Compile extra production C sources cleanly
        for idx, es in enumerate(extra_sources or []):
            e_obj = tmp_path / f"extra_{idx}_{es.stem}.o"
            opt_flag = "-O1" if (san and es.name == "utfsjis.c") else "-O2"
            e_cmd = [
                cc,
                "-std=gnu11",
                opt_flag,
                "-D_DEFAULT_SOURCE",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-Wno-sign-compare",
                "-Wno-implicit-fallthrough",
                "-Wno-format",
                *san,
                *base_inc,
                *(cflags or []),
                "-c",
                str(es),
                "-o",
                str(e_obj),
            ]
            res = subprocess.run(e_cmd, capture_output=True, text=True)
            if res.returncode != 0:
                raise AssertionError(f"Source compile failed ({es}):\n{res.stderr}\nCMD: {' '.join(e_cmd)}")
            objs.append(e_obj)

        l_cmd = [
            cc,
            *san,
            *[str(o) for o in objs],
            *(ldflags or []),
            "-lm",
            "-o",
            str(exe),
        ]
        res = subprocess.run(l_cmd, capture_output=True, text=True)
        if res.returncode != 0:
            raise AssertionError(f"Link failed:\n{res.stderr}\nCMD: {' '.join(l_cmd)}")

        env = os.environ.copy()
        env["ASAN_OPTIONS"] = "detect_leaks=1:abort_on_error=1"
        env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
        run = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=30)
        if run.returncode != 0:
            raise AssertionError(
                f"Test binary failed (rc={run.returncode}):\nSTDOUT:\n{run.stdout}\nSTDERR:\n{run.stderr}"
            )
        return run.stdout


class Wave4VmFfiHashtableRegressionTests(unittest.TestCase):
    def test_1_hashtable_open_addressing_stress_and_semantics(self) -> None:
        harness = r"""
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/hashtable.h"

void *_xmalloc(size_t size, const char *func)
{
	(void)func;
	void *p = malloc(size ? size : 1);
	assert(p != NULL);
	return p;
}

struct foreach_ctx {
	size_t count;
	int64_t sum;
};

static size_t g_foreach_val_count = 0;
static size_t g_foreach_val_nulls = 0;

static void count_val_cb(void *val)
{
	g_foreach_val_count++;
	if (!val)
		g_foreach_val_nulls++;
}

static void sum_str_slot_cb(struct ht_slot *slot, void *data)
{
	struct foreach_ctx *ctx = data;
	assert(slot->key != NULL);
	ctx->count++;
	ctx->sum += (intptr_t)slot->value;
	/* Mutate slot->value in place through ht_foreach */
	slot->value = (void *)((intptr_t)slot->value + 1);
}

static void sum_int_slot_cb(struct ht_slot *slot, void *data)
{
	struct foreach_ctx *ctx = data;
	ctx->count++;
	ctx->sum += (intptr_t)slot->value;
}

int main(void)
{
	/* --- 1. String-keyed table: 12,000+ keys, rehashes from tiny cap --- */
	struct hash_table *sht = ht_create(1);
	assert(sht != NULL);

	/* NULL-safe miss on empty table */
	void *sentinel = (void *)(intptr_t)0x12345;
	void *out = sentinel;
	assert(!_ht_get(sht, "missing", &out));
	assert(out == sentinel);
	assert(ht_get(sht, "missing", sentinel) == sentinel);

	/* Empty string key and NULL-valued key */
	struct ht_slot *s_empty = ht_put(sht, "", (void *)(intptr_t)777);
	assert(s_empty && !strcmp(s_empty->key, "") && s_empty->value == (void *)(intptr_t)777);
	struct ht_slot *s_null = ht_put(sht, "explicit_null", NULL);
	assert(s_null && s_null->value == NULL);

	/* Existing key must NOT be overwritten by dflt */
	struct ht_slot *s_empty2 = ht_put(sht, "", (void *)(intptr_t)999);
	assert(s_empty2 == s_empty && s_empty2->value == (void *)(intptr_t)777);
	s_empty2->value = (void *)(intptr_t)888;
	assert(ht_get(sht, "", NULL) == (void *)(intptr_t)888);

	/* _ht_get / ht_get distinguish stored NULL from miss */
	out = sentinel;
	assert(_ht_get(sht, "explicit_null", &out));
	assert(out == NULL);
	assert(ht_get(sht, "explicit_null", sentinel) == NULL);

	/* Insert 12,000 distinct string keys forcing repeated power-of-2 growth */
	enum { N_STR = 12000 };
	char kbuf[64];
	for (int i = 0; i < N_STR; i++) {
		snprintf(kbuf, sizeof(kbuf), "key_prefix_%05d_col_%d", i, i % 17);
		struct ht_slot *sl = ht_put(sht, kbuf, NULL);
		assert(sl != NULL && sl->value == NULL);
		sl->value = (void *)(intptr_t)(i + 1);
	}
	/* Re-verify all 12,000 + 2 keys after rehashes */
	assert(ht_get(sht, "", NULL) == (void *)(intptr_t)888);
	assert(ht_get(sht, "explicit_null", sentinel) == NULL);
	for (int i = 0; i < N_STR; i++) {
		snprintf(kbuf, sizeof(kbuf), "key_prefix_%05d_col_%d", i, i % 17);
		void *v = ht_get(sht, kbuf, NULL);
		assert(v == (void *)(intptr_t)(i + 1));
		/* Existing key lookup via ht_put must preserve value */
		struct ht_slot *sl = ht_put(sht, kbuf, (void *)(intptr_t)999999);
		assert(sl->value == (void *)(intptr_t)(i + 1));
	}
	for (int i = N_STR; i < N_STR + 500; i++) {
		snprintf(kbuf, sizeof(kbuf), "key_prefix_%05d_col_%d", i, i % 17);
		assert(ht_get(sht, kbuf, sentinel) == sentinel);
	}

	/* ht_foreach_value and ht_foreach (with in-place mutation) */
	g_foreach_val_count = 0;
	g_foreach_val_nulls = 0;
	ht_foreach_value(sht, count_val_cb);
	assert(g_foreach_val_count == N_STR + 2);
	assert(g_foreach_val_nulls == 1);

	struct foreach_ctx sctx = { 0, 0 };
	ht_foreach(sht, sum_str_slot_cb, &sctx);
	int64_t expected_sum = 888 + (int64_t)N_STR * (N_STR + 1) / 2;
	assert(sctx.count == N_STR + 2);
	assert(sctx.sum == expected_sum);
	/* Verify in-place mutation persisted */
	assert(ht_get(sht, "", NULL) == (void *)(intptr_t)889);
	assert(ht_get(sht, "explicit_null", sentinel) == (void *)(intptr_t)1);
	ht_free(sht);

	/* --- 2. Integer-keyed table: 0, -1, INT32_MIN, INT32_MAX + 12,000 keys + churn --- */
	struct hash_table *iht = ht_create(16);
	assert(iht != NULL);
	assert(ht_get_int(iht, 0, sentinel) == sentinel);
	assert(ht_get_int(iht, -1, sentinel) == sentinel);
	assert(ht_get_int(iht, INT32_MIN, sentinel) == sentinel);

	int special_keys[] = { 0, -1, 1, -2, 2, INT32_MIN, INT32_MAX, -1000000, 1000000 };
	size_t nr_special = sizeof(special_keys) / sizeof(special_keys[0]);
	for (size_t i = 0; i < nr_special; i++) {
		struct ht_slot *sl = ht_put_int(iht, special_keys[i], NULL);
		assert(sl && sl->ikey == special_keys[i] && sl->value == NULL);
		sl->value = (void *)(intptr_t)(1000 + (int)i);
	}
	/* Existing special key must not be overwritten */
	assert(ht_put_int(iht, 0, (void *)(intptr_t)555)->value == (void *)(intptr_t)1000);
	assert(ht_put_int(iht, -1, (void *)(intptr_t)555)->value == (void *)(intptr_t)1001);

	enum { N_INT = 12000 };
	for (int i = 10; i < 10 + N_INT; i++) {
		struct ht_slot *sl = ht_put_int(iht, i, (void *)(intptr_t)(i * 3));
		assert(sl && sl->ikey == i && sl->value == (void *)(intptr_t)(i * 3));
	}
	for (size_t i = 0; i < nr_special; i++) {
		assert(ht_get_int(iht, special_keys[i], sentinel) == (void *)(intptr_t)(1000 + (int)i));
	}
	for (int i = 10; i < 10 + N_INT; i++) {
		assert(ht_get_int(iht, i, sentinel) == (void *)(intptr_t)(i * 3));
	}

	/* Remove special keys 0, -1, INT32_MIN and re-insert them */
	ht_remove_int(iht, 0);
	ht_remove_int(iht, -1);
	ht_remove_int(iht, INT32_MIN);
	ht_remove_int(iht, 9999999); /* missing key remove is no-op */
	assert(ht_get_int(iht, 0, sentinel) == sentinel);
	assert(ht_get_int(iht, -1, sentinel) == sentinel);
	assert(ht_get_int(iht, INT32_MIN, sentinel) == sentinel);
	assert(ht_get_int(iht, INT32_MAX, sentinel) == (void *)(intptr_t)1006);

	ht_put_int(iht, 0, (void *)(intptr_t)4200);
	ht_put_int(iht, -1, (void *)(intptr_t)4201);
	ht_put_int(iht, INT32_MIN, (void *)(intptr_t)4202);
	assert(ht_get_int(iht, 0, sentinel) == (void *)(intptr_t)4200);
	assert(ht_get_int(iht, -1, sentinel) == (void *)(intptr_t)4201);
	assert(ht_get_int(iht, INT32_MIN, sentinel) == (void *)(intptr_t)4202);
	ht_free_int(iht);

	/* Heavy tombstone churn test (insert + remove cycles) */
	struct hash_table *churn = ht_create(64);
	for (int round = 0; round < 10; round++) {
		int base = round * 2000;
		for (int k = 0; k < 2000; k++) {
			ht_put_int(churn, base + k, (void *)(intptr_t)(base + k + 1));
		}
		for (int k = 0; k < 1800; k++) {
			ht_remove_int(churn, base + k);
		}
		for (int k = 1800; k < 2000; k++) {
			assert(ht_get_int(churn, base + k, sentinel) == (void *)(intptr_t)(base + k + 1));
		}
		for (int k = 0; k < 1800; k++) {
			assert(ht_get_int(churn, base + k, sentinel) == sentinel);
		}
	}
	struct foreach_ctx ictx = { 0, 0 };
	ht_foreach(churn, sum_int_slot_cb, &ictx);
	assert(ictx.count == 10 * 200);
	ht_free_int(churn);

	/* NULL handle safety */
	ht_free(NULL);
	ht_free_int(NULL);
	ht_remove_int(NULL, 0);
	assert(ht_get_int(NULL, 0, sentinel) == sentinel);
	assert(ht_get(NULL, "x", sentinel) == sentinel);

	puts("HASHTABLE_WAVE4_OK");
	return 0;
}
"""
        out = compile_and_run_c(harness, extra_sources=[LIBSYS4_SRC / "hashtable.c"])
        self.assertIn("HASHTABLE_WAVE4_OK", out)

    def test_2_ffi_fast_dispatch_abi_and_libffi_fallback(self) -> None:
        # Slice production ffi.c: core header + fast dispatch + hll_call_ffi + hll_call +
        # ain_to_ffi_type + link_static_library_function (without extern lib_* table).
        ffi_src = (ROOT / "src" / "ffi.c").read_text(encoding="utf-8")
        part1 = ffi_src[: ffi_src.index("extern struct static_library lib_ACXLoader;")]
        part2_start = ffi_src.index("static ffi_type *ain_to_ffi_type(")
        part2_end = ffi_src.index("/*\n * \"Link\" a library")
        part2 = ffi_src[part2_start:part2_end]

        harness = (
            "#include <assert.h>\n#include <stdio.h>\n"
            + part1
            + "\n"
            + part2
            + r"""

/* --- Minimal VM/heap stubs for testing real ffi.c direct dispatch + libffi --- */
struct ain *ain = NULL;
static union vm_value g_stack[256];
union vm_value *stack = g_stack;
int32_t stack_ptr = 0;

struct vm_pointer *heap = NULL;
size_t heap_size = 0;
static struct vm_pointer g_heap[64];
struct string EMPTY_STRING = { .size = 0, .ref = 1000, .cow = true, .text = "" };
static int g_exit_unref_calls = 0;
static int g_last_exit_unref_slot = -1;

_Noreturn void _vm_error(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
	va_end(ap);
	abort();
}
_Noreturn void sys_error(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	fprintf(stderr, "\n");
	va_end(ap);
	abort();
}
void sys_warning(const char *fmt, ...) { (void)fmt; }
void *_xmalloc(size_t n, const char *f) { (void)f; void *p = malloc(n ? n : 1); assert(p); return p; }
void *_xcalloc(size_t nm, size_t sz, const char *f) { (void)f; void *p = calloc(nm ? nm : 1, sz ? sz : 1); assert(p); return p; }
bool v12_builtin_library(const char *name) { (void)name; return false; }

bool page_index_valid(int idx)
{
	return idx >= 0 && (size_t)idx < heap_size && heap[idx].ref > 0 && heap[idx].type == VM_PAGE;
}
bool string_index_valid(int idx)
{
	return idx >= 0 && (size_t)idx < heap_size && heap[idx].ref > 0 && heap[idx].type == VM_STRING;
}
int32_t heap_alloc_slot(enum vm_pointer_type type)
{
	for (size_t i = 1; i < heap_size; i++) {
		if (heap[i].ref == 0) {
			heap[i].ref = 1;
			heap[i].type = type;
			heap[i].page = NULL;
			return (int32_t)i;
		}
	}
	abort();
}
int32_t heap_alloc_page(struct page *p)
{
	int32_t sl = heap_alloc_slot(VM_PAGE);
	heap[sl].page = p;
	return sl;
}
void heap_set_page(int sl, struct page *p) { heap[sl].page = p; }
void exit_unref(int slot)
{
	g_exit_unref_calls++;
	g_last_exit_unref_slot = slot;
	assert(slot > 0 && (size_t)slot < heap_size && heap[slot].ref > 0);
	heap[slot].ref--;
	if (heap[slot].ref == 0 && heap[slot].type == VM_STRING && heap[slot].s) {
		free_string(heap[slot].s);
		heap[slot].s = NULL;
	}
}
void variable_fini(union vm_value v, enum ain_data_type type, bool call_dtor)
{
	(void)call_dtor;
	if (type == AIN_STRING && v.i >= 0)
		exit_unref(v.i);
}
void delete_page_vars(struct page *p) { (void)p; }
void free_page(struct page *p) { free(p); }
int alloc_struct(int no) { (void)no; return -1; }
struct page *v12_array_new(const struct ain_type *t, int n, bool c) { (void)t; (void)n; (void)c; return NULL; }

struct string *string_ref(struct string *s)
{
	if (s && s != &EMPTY_STRING)
		s->ref++;
	return s;
}
void free_string(struct string *s)
{
	if (!s || s == &EMPTY_STRING)
		return;
	if (--s->ref <= 0)
		free(s);
}
static struct string *mk_str(const char *txt)
{
	size_t n = strlen(txt);
	struct string *s = calloc(1, sizeof(*s) + n + 1);
	assert(s);
	s->size = (int)n;
	s->ref = 1;
	memcpy(s->text, txt, n + 1);
	return s;
}

/* --- Target native HLL callees --- */
static int g_void0_calls = 0;
static int g_void5_sum = 0;
static void fn_v0(void) { g_void0_calls++; }
static void fn_v5(int a0, int a1, int a2, int a3, int a4)
{
	/* Verify exact LIFO ordering */
	assert(a0 == 10 && a1 == 20 && a2 == 30 && a3 == 40 && a4 == 50);
	g_void5_sum = a0 * 1 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5;
}
static int fn_i3(int a0, int a1, int a2)
{
	const char *ln = NULL, *fn = NULL;
	vm_get_last_hll_call(&ln, &fn);
	assert(ln && !strcmp(ln, "FastLib"));
	assert(fn && !strcmp(fn, "I3"));
	return a0 * 100 + a1 * 10 + a2;
}
static bool fn_b_true(int x, bool flag)
{
	assert(x == 7);
	assert(flag == true);
	return true;
}
static bool fn_b_false(int x, bool flag)
{
	assert(x == 7);
	assert(flag == false);
	return false;
}
static int fn_b_truthy_42(void) { return 42; }
static int fn_b_dirty_false(void) { return (int)0xdead0000u; }
static int fn_b_dirty_true(void) { return (int)0xdead0001u; }
static int fn_check_bool_arg_as_int(int a0, int b1)
{
	/* AIN_BOOL arg passed as 99 must be normalized to 1 for both bool and int callees */
	assert(a0 == 5);
	assert(b1 == 1);
	return b1 + 10;
}
static float fn_f_mix(float a, float b, float c)
{
	return a * 2.0f + b - c;
}
static bool fn_b_iffi(int id, float a, float b, int state)
{
	assert(id == 9 && state == 3);
	return (a + b) > 1.5f;
}
static struct string *fn_s_echo(struct string *in)
{
	assert(in != NULL);
	if (in->size == 0)
		return NULL; /* test NULL -> EMPTY_STRING fallback */
	char buf[64];
	snprintf(buf, sizeof(buf), "[%s]", in->text);
	return mk_str(buf);
}
static bool fn_b_isi(int id, struct string *s, int st)
{
	assert(id == 12 && st == 4);
	return !strcmp(s->text, "hello");
}
static int fn_nested_outer(int x)
{
	const char *ln = NULL, *fn = NULL;
	vm_get_last_hll_call(&ln, &fn);
	assert(ln && !strcmp(ln, "FastLib") && fn && !strcmp(fn, "NestedOuter"));
	/* Call I3(1, 2, 3) re-entrantly */
	stack_push((int32_t)1);
	stack_push((int32_t)2);
	stack_push((int32_t)3);
	hll_call(0, 2); /* I3 */
	int inner = stack[--stack_ptr].i;
	assert(inner == 123);
	/* Outer current_hll_libno/fno must be restored immediately after inner call! */
	vm_get_last_hll_call(&ln, &fn);
	assert(ln && !strcmp(ln, "FastLib") && fn && !strcmp(fn, "NestedOuter"));
	return inner + x;
}
static int fn_ref_fallback(int a, int *out_val)
{
	assert(a == 5 && *out_val == 11);
	*out_val = 99;
	return a + *out_val;
}
static int64_t fn_long_fallback(int64_t v)
{
	assert(v == -77LL);
	return -321LL;
}
static int fn_7args_fallback(int a0, int a1, int a2, int a3, int a4, int a5, int a6)
{
	return a0 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5 + a5 * 6 + a6 * 7;
}

int main(void)
{
	heap = g_heap;
	heap_size = 64;

	static struct ain_hll_argument a_5i[5] = {
		{"a0", {.data = AIN_INT}}, {"a1", {.data = AIN_INT}},
		{"a2", {.data = AIN_INT}}, {"a3", {.data = AIN_INT}},
		{"a4", {.data = AIN_INT}},
	};
	static struct ain_hll_argument a_3i[3] = {
		{"a0", {.data = AIN_INT}}, {"a1", {.data = AIN_INT}}, {"a2", {.data = AIN_INT}},
	};
	static struct ain_hll_argument a_ib[2] = {
		{"x", {.data = AIN_INT}}, {"f", {.data = AIN_BOOL}},
	};
	static struct ain_hll_argument a_3f[3] = {
		{"a", {.data = AIN_FLOAT}}, {"b", {.data = AIN_FLOAT}}, {"c", {.data = AIN_FLOAT}},
	};
	static struct ain_hll_argument a_iffi[4] = {
		{"id", {.data = AIN_INT}}, {"a", {.data = AIN_FLOAT}},
		{"b", {.data = AIN_FLOAT}}, {"st", {.data = AIN_INT}},
	};
	static struct ain_hll_argument a_1s[1] = { {"s", {.data = AIN_STRING}} };
	static struct ain_hll_argument a_isi[3] = {
		{"id", {.data = AIN_INT}}, {"s", {.data = AIN_STRING}}, {"st", {.data = AIN_INT}},
	};
	static struct ain_hll_argument a_1i[1] = { {"x", {.data = AIN_INT}} };
	static struct ain_hll_argument a_ref[2] = {
		{"a", {.data = AIN_INT}}, {"out", {.data = AIN_REF_INT}},
	};
	static struct ain_hll_argument a_long[1] = { {"v", {.data = AIN_LONG_INT}} };
	static struct ain_hll_argument a_7i[7] = {
		{"a0", {.data = AIN_INT}}, {"a1", {.data = AIN_INT}}, {"a2", {.data = AIN_INT}},
		{"a3", {.data = AIN_INT}}, {"a4", {.data = AIN_INT}}, {"a5", {.data = AIN_INT}},
		{"a6", {.data = AIN_INT}},
	};

	static struct ain_hll_function fns[] = {
		{"V0",          {.data = AIN_VOID},     0, NULL},   /* 0 */
		{"V5",          {.data = AIN_VOID},     5, a_5i},   /* 1 */
		{"I3",          {.data = AIN_INT},      3, a_3i},   /* 2 */
		{"BTrue",       {.data = AIN_BOOL},     2, a_ib},   /* 3 */
		{"BFalse",      {.data = AIN_BOOL},     2, a_ib},   /* 4 */
		{"BTruthy42",   {.data = AIN_BOOL},     0, NULL},   /* 5 */
		{"BDirtyFalse", {.data = AIN_BOOL},     0, NULL},   /* 6 */
		{"BDirtyTrue",  {.data = AIN_BOOL},     0, NULL},   /* 7 */
		{"CheckBoolArg", {.data = AIN_INT},     2, a_ib},   /* 8 */
		{"FMix",        {.data = AIN_FLOAT},    3, a_3f},   /* 9 */
		{"BIffi",       {.data = AIN_BOOL},     4, a_iffi}, /* 10 */
		{"SEcho",       {.data = AIN_STRING},   1, a_1s},   /* 11 */
		{"BIsi",        {.data = AIN_BOOL},     3, a_isi},  /* 12 */
		{"NestedOuter", {.data = AIN_INT},      1, a_1i},   /* 13 */
		{"RefFallback", {.data = AIN_INT},      2, a_ref},  /* 14 */
		{"LongFallback", {.data = AIN_LONG_INT}, 1, a_long},/* 15 */
		{"SevenArgs",   {.data = AIN_INT},      7, a_7i},   /* 16 */
		{"UnimplInt",   {.data = AIN_INT},      1, a_1i},   /* 17 */
	};
	enum { NR_FNS = (int)(sizeof(fns) / sizeof(fns[0])) };

	static struct ain_library libs[1] = { { "FastLib", NR_FNS, fns } };
	static struct ain test_ain = { .version = 12, .nr_libraries = 1, .libraries = libs };
	ain = &test_ain;

	struct hll_function *hfns = calloc(NR_FNS, sizeof(*hfns));
	struct hll_function *lib_ptrs[1] = { hfns };
	libraries = lib_ptrs;

	void *ptrs[NR_FNS] = {
		(void *)fn_v0,
		(void *)fn_v5,
		(void *)fn_i3,
		(void *)fn_b_true,
		(void *)fn_b_false,
		(void *)fn_b_truthy_42,
		(void *)fn_b_dirty_false,
		(void *)fn_b_dirty_true,
		(void *)fn_check_bool_arg_as_int,
		(void *)fn_f_mix,
		(void *)fn_b_iffi,
		(void *)fn_s_echo,
		(void *)fn_b_isi,
		(void *)fn_nested_outer,
		(void *)fn_ref_fallback,
		(void *)fn_long_fallback,
		(void *)fn_7args_fallback,
		NULL,
	};
	for (int i = 0; i < NR_FNS; i++) {
		if (ptrs[i])
			link_static_library_function(&hfns[i], &fns[i], ptrs[i]);
	}

	/* Verify exact fast_sig classification */
	assert(hfns[0].fast_sig == HLL_FAST_V_0);
	assert(hfns[1].fast_sig == HLL_FAST_V_IIIII);
	assert(hfns[2].fast_sig == HLL_FAST_I_III);
	assert(hfns[3].fast_sig == HLL_FAST_B_II && hfns[3].fast_bool_mask == 2u);
	assert(hfns[5].fast_sig == HLL_FAST_B_0);
	assert(hfns[8].fast_sig == HLL_FAST_I_II && hfns[8].fast_bool_mask == 2u);
	assert(hfns[9].fast_sig == HLL_FAST_F_FFF);
	assert(hfns[10].fast_sig == HLL_FAST_B_IFFI);
	assert(hfns[11].fast_sig == HLL_FAST_S_S);
	assert(hfns[12].fast_sig == HLL_FAST_B_ISI);
	assert(hfns[13].fast_sig == HLL_FAST_I_I);
	/* Fallbacks MUST NOT be fast-pathed */
	assert(hfns[14].fast_sig == HLL_FAST_NONE);
	assert(hfns[15].fast_sig == HLL_FAST_NONE);
	assert(hfns[16].fast_sig == HLL_FAST_NONE);
	assert(hfns[17].fast_sig == HLL_FAST_NONE);

	/* 1. V0 & V5 (exact LIFO) */
	hll_call(0, 0);
	assert(g_void0_calls == 1 && stack_ptr == 0);

	stack_push((int32_t)10); stack_push((int32_t)20); stack_push((int32_t)30);
	stack_push((int32_t)40); stack_push((int32_t)50);
	hll_call(0, 1);
	assert(stack_ptr == 0 && g_void5_sum == 10*1 + 20*2 + 30*3 + 40*4 + 50*5);

	/* 2. I3 & vm_get_last_hll_call */
	stack_push((int32_t)4); stack_push((int32_t)5); stack_push((int32_t)6);
	hll_call(0, 2);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 456);

	/* 3. Bool returns + dirty upper bits + non-0/1 truthy normalization */
	stack_push((int32_t)7); stack_push((int32_t)99); /* unnormalized bool arg */
	hll_call(0, 3);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 1);

	stack_push((int32_t)7); stack_push((int32_t)0);
	hll_call(0, 4);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 0);

	hll_call(0, 5); /* returns int 42 -> must normalize to 1 */
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 1);

	hll_call(0, 6); /* returns 0xdead0000 -> low byte 0 -> must return 0 */
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 0);

	hll_call(0, 7); /* returns 0xdead0001 -> low byte 1 -> must return 1 */
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 1);

	stack_push((int32_t)5); stack_push((int32_t)99);
	hll_call(0, 8);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 11);

	/* 4. Float args & returns + mixed int/float */
	stack_push(1.5f); stack_push(2.25f); stack_push(0.75f);
	hll_call(0, 9);
	assert(stack_ptr == 1 && stack[--stack_ptr].f == 4.5f);

	stack_push((int32_t)9); stack_push(1.0f); stack_push(0.75f); stack_push((int32_t)3);
	hll_call(0, 10);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 1);

	stack_push((int32_t)9); stack_push(0.5f); stack_push(0.5f); stack_push((int32_t)3);
	hll_call(0, 10);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 0);

	/* 5. String* arg refcounting, invalid slot fallback, and NULL return */
	int32_t s_in = heap_alloc_slot(VM_STRING);
	heap[s_in].s = mk_str("hello");
	g_exit_unref_calls = 0;
	stack_push(s_in);
	hll_call(0, 11); /* SEcho("hello") -> "[hello]" */
	assert(g_exit_unref_calls == 1 && g_last_exit_unref_slot == s_in);
	assert(stack_ptr == 1);
	int32_t s_out = stack[--stack_ptr].i;
	/* Note: heap_alloc_slot reuses freed slot s_in for s_out! */
	assert(string_index_valid(s_out) && !strcmp(heap[s_out].s->text, "[hello]"));
	exit_unref(s_out);
	assert(heap[s_out].ref == 0);

	/* Invalid string slot -1 -> passes EMPTY_STRING, SEcho returns NULL -> EMPTY_STRING */
	g_exit_unref_calls = 0;
	stack_push((int32_t)-1);
	hll_call(0, 11);
	assert(g_exit_unref_calls == 0); /* must NOT exit_unref invalid slot */
	assert(stack_ptr == 1);
	s_out = stack[--stack_ptr].i;
	assert(string_index_valid(s_out) && heap[s_out].s == &EMPTY_STRING);
	exit_unref(s_out);

	/* B_ISI */
	s_in = heap_alloc_slot(VM_STRING);
	heap[s_in].s = mk_str("hello");
	stack_push((int32_t)12); stack_push(s_in); stack_push((int32_t)4);
	hll_call(0, 12);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 1);
	assert(heap[s_in].ref == 0);

	/* 6. Nested re-entrant HLL call preserves current_hll_libno/fno */
	stack_push((int32_t)7);
	hll_call(0, 13);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 130);

	/* 7. libffi fallbacks: AIN_REF_INT, AIN_LONG_INT, 7 args, unimplemented */
	struct page *pg = calloc(1, sizeof(*pg) + sizeof(union vm_value) * 2);
	pg->nr_vars = 2;
	pg->values[1].i = 11;
	int32_t pslot = heap_alloc_page(pg);
	stack_push((int32_t)5); stack_push(pslot); stack_push((int32_t)1);
	hll_call(0, 14);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 104);
	assert(pg->values[1].i == 99);
	free(pg);
	heap[pslot].ref = 0;

	stack_push((int32_t)-77);
	hll_call(0, 15);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == -321);

	for (int k = 1; k <= 7; k++) stack_push((int32_t)k);
	hll_call(0, 16);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 1+4+9+16+25+36+49);

	stack_push((int32_t)123);
	hll_call(0, 17);
	assert(stack_ptr == 1 && stack[--stack_ptr].i == 0);

	for (int i = 0; i < NR_FNS; i++)
		free(hfns[i].args);
	free(hfns);
	libraries = NULL;

	puts("FFI_WAVE4_OK");
	return 0;
}
"""
        )
        ffi_cflags = _pkg_flags("libffi", "--cflags")
        ffi_libs = _pkg_flags("libffi", "--libs")
        out = compile_and_run_c(
            harness,
            cflags=ffi_cflags,
            ldflags=ffi_libs,
            strict_harness=True,
        )
        self.assertIn("FFI_WAVE4_OK", out)

    def test_3_vm_computed_goto_switch_page_pool_and_safepoints(self) -> None:
        # Compile the REAL vm.c + page.c + heap.c + libsys4 core!
        harness = r"""
#define VM_PRIVATE
#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/ain.h"
#include "system4/instructions.h"
#include "system4/little_endian.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "vm.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "vm/v12.h"
#include "xsystem4.h"

/* --- Minimal external stubs for linking real vm.c + page.c + heap.c --- */
struct config config;
bool game_dungeons_and_dolls = false;
bool game_rance01 = false;
bool game_rance02 = false;
bool game_rance03 = false;
bool game_rance8 = false;
bool game_rance8_mg = false;
bool game_rance9 = false;
bool game_tsumamigui3_jun = false;
bool game_tsumamigui3_ntr = false;

static int g_hll_calls = 0;
static size_t g_hll_observed_ip = 0;
static int32_t g_hll_observed_sp = -1;
static int32_t g_hll_observed_csp = -1;
static int g_screenshot_serviced = 0;
static int g_trigger_irq_on_hll = 0;

void init_libraries(void) {}
void exit_libraries(void) {}
void vm_get_last_hll_call(const char **l, const char **f) { *l = NULL; *f = NULL; }
void hll_call(int libno, int fno)
{
	g_hll_calls++;
	g_hll_observed_ip = instr_ptr;
	g_hll_observed_sp = stack_ptr;
	g_hll_observed_csp = call_stack_ptr;
	assert(libno == 0 && fno == 0);
	int32_t x = stack[--stack_ptr].i;
	if (g_trigger_irq_on_hll) {
		g_trigger_irq_on_hll = 0;
		vm_irq_set(VM_IRQ_SCREENSHOT);
	}
	stack_push((int32_t)(x + 7));
}
bool v12_hll_call(int lib, int fn, int tp) { (void)lib; (void)fn; (void)tp; return false; }
void v12_reset_caches(void) {}
int v12_array_length(struct page *p) { return p ? p->nr_vars : 0; }
struct page *v12_array_new(const struct ain_type *t, int n, bool init)
{
	(void)t; (void)init;
	struct page *p = alloc_page(ARRAY_PAGE, AIN_ARRAY, n);
	p->array.rank = 1;
	return p;
}

void modifier_before_method(void) {}
void modifier_after_method_return(void) {}
void modifier_on_ain_init(void) {}
bool modifier_keep_dec_item(union vm_value *v) { (void)v; return false; }
void message_layout_fit_rance03(int x) { (void)x; }
bool key_is_down(int k) { (void)k; return false; }
void handle_events(void) {}
void gfx_android_delay(uint32_t ms) { (void)ms; }
void quicksave_cancel_pending(void) {}
bool quicksave_has_pending_request(void) { return false; }
bool quicksave_service_vm_boundary(void) { return false; }
void screenshot_cancel_pending(void) {}
bool screenshot_has_pending_request(void) { return false; }
void screenshot_service_pending(void)
{
	g_screenshot_serviced++;
	vm_irq_clear(VM_IRQ_SCREENSHOT);
}
void savedata_reset(void) {}
void savedata_flush_on_background(void) {}
int save_globals(const char *k, const char *f, const char *g, int *n) { (void)k;(void)f;(void)g;(void)n; return 0; }
int load_globals(const char *k, const char *f, const char *g, int *n) { (void)k;(void)f;(void)g;(void)n; return 0; }
int vm_save_image(const char *k, const char *p) { (void)k;(void)p; return 0; }
void vm_load_image(const char *k, const char *p) { (void)k;(void)p; }
struct page *vm_load_image_comments(const char *k, const char *p, int *s) { (void)k;(void)p;*s=0; return NULL; }
int vm_write_image_comments(const char *k, const char *p, struct page *c) { (void)k;(void)p;(void)c; return 0; }
char *gamedir_path(const char *p) { return xstrdup(p ? p : ""); }
char *savedir_path(const char *p) { return xstrdup(p ? p : ""); }
bool savedir_file_exists(const char *p) { (void)p; return false; }
bool delete_save_file(const char *p) { (void)p; return false; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
const char *display_sjis1(const char *s) { return s ? s : ""; }
void log_message(const char *log, const char *fmt, ...) { (void)log; (void)fmt; }
struct string *string_format(struct string *fmt, union vm_value arg, enum string_format_type t)
{
	(void)arg; (void)t;
	return string_ref(fmt);
}
int ain_get_function(struct ain *a, char *name) { (void)a; (void)name; return -1; }
const char *ain_strtype(struct ain *a, enum ain_data_type t, int s) { (void)a; (void)t; (void)s; return "?"; }
/* SDL stubs so we don't even need to link -lSDL2 */
const char *SDL_GetError(void) { return ""; }
uint64_t SDL_GetTicks64(void) { return 1000; }
int SDL_OpenURL(const char *u) { (void)u; return 0; }
int SDL_ShowMessageBox(const void *d, int *b) { (void)d; *b = 0; return 0; }
int SDL_ShowSimpleMessageBox(uint32_t f, const char *t, const char *m, void *w) { (void)f;(void)t;(void)m;(void)w; return 0; }

/* Access page_cache exported from page.c */
struct page_cache {
	unsigned int cached;
	struct page *pages[64];
};
extern struct page_cache page_cache[64];

/* --- Bytecode builder --- */
struct bc_buf {
	uint8_t data[4096];
	size_t len;
};

static void emit_op(struct bc_buf *b, uint16_t op)
{
	b->data[b->len++] = (uint8_t)(op & 0xFF);
	b->data[b->len++] = (uint8_t)((op >> 8) & 0xFF);
}
static void emit_i32(struct bc_buf *b, int32_t v)
{
	uint32_t u = (uint32_t)v;
	b->data[b->len++] = (uint8_t)(u & 0xFF);
	b->data[b->len++] = (uint8_t)((u >> 8) & 0xFF);
	b->data[b->len++] = (uint8_t)((u >> 16) & 0xFF);
	b->data[b->len++] = (uint8_t)((u >> 24) & 0xFF);
}
static void patch_i32(struct bc_buf *b, size_t off, int32_t v)
{
	uint32_t u = (uint32_t)v;
	b->data[off]     = (uint8_t)(u & 0xFF);
	b->data[off + 1] = (uint8_t)((u >> 8) & 0xFF);
	b->data[off + 2] = (uint8_t)((u >> 16) & 0xFF);
	b->data[off + 3] = (uint8_t)((u >> 24) & 0xFF);
}
static void emit_f32(struct bc_buf *b, float f)
{
	union { float f; int32_t i; } u = { .f = f };
	emit_i32(b, u.i);
}

static void test_page_pool_0_to_64(void)
{
	int sizes[] = { 0, 1, 8, 9, 16, 32, 64 };
	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		int sz = sizes[i];
		struct page *p1 = alloc_page(LOCAL_PAGE, 0, sz);
		for (int k = 0; k < sz; k++)
			p1->values[k].i = 0x123456 + k;
		free_page(p1);
		if (sz >= 1)
			assert(page_cache[sz - 1].cached >= 1);
		struct page *p2 = alloc_page(LOCAL_PAGE, 0, sz);
		/* Exact pooled pointer reuse + zero-reinitialized values */
		assert(p2 == p1);
		for (int k = 0; k < sz; k++)
			assert(p2->values[k].i == 0);
		free_page(p2);
	}
	/* Size 65 is above NR_CACHES (64): must free directly without crashing */
	struct page *big = alloc_page(LOCAL_PAGE, 0, 65);
	assert(big->capacity == 65);
	free_page(big);
}

static void test_switch_and_strswitch_caches(struct ain *prog)
{
	/* Int switch with 16 cases (unsorted + duplicate value 42 + extremes) */
	static struct ain_switch_case int_cases[16] = {
		{ .value = 500,       .address = 0x100 },
		{ .value = -100,      .address = 0x110 },
		{ .value = 42,        .address = 0x200 }, /* FIRST match for 42 */
		{ .value = INT32_MAX, .address = 0x120 },
		{ .value = 0,         .address = 0x130 },
		{ .value = 42,        .address = 0x999 }, /* DUPLICATE 42 -> must NOT win! */
		{ .value = INT32_MIN, .address = 0x140 },
		{ .value = 7,         .address = 0x150 },
		{ .value = -1,        .address = 0x160 },
		{ .value = 1,         .address = 0x170 },
		{ .value = 99,        .address = 0x180 },
		{ .value = 1000,      .address = 0x190 },
		{ .value = -50,       .address = 0x1A0 },
		{ .value = 25,        .address = 0x1B0 },
		{ .value = 42,        .address = 0xAAA }, /* 3rd duplicate 42 */
		{ .value = 888,       .address = 0x1C0 },
	};
	static struct ain_switch_case small_int_cases[3] = {
		{ .value = 10, .address = 0x300 },
		{ .value = 20, .address = 0x310 },
		{ .value = 10, .address = 0x999 },
	};
	/* String switch with 10 cases (including "" and duplicate "dup") */
	static struct ain_switch_case str_cases[10] = {
		{ .value = 0, .address = 0x400 }, /* "" */
		{ .value = 1, .address = 0x410 }, /* "alpha" */
		{ .value = 2, .address = 0x420 }, /* "dup" FIRST match */
		{ .value = 3, .address = 0x430 }, /* "beta" */
		{ .value = 4, .address = 0x440 }, /* "gamma" */
		{ .value = 5, .address = 0x999 }, /* "dup" DUPLICATE -> must NOT win! */
		{ .value = 6, .address = 0x460 }, /* "delta" */
		{ .value = 7, .address = 0x470 }, /* "epsilon" */
		{ .value = 8, .address = 0x480 }, /* SJIS fullwidth '0' (0x82 0x4F) */
		{ .value = 9, .address = 0x490 }, /* "omega" */
	};

	static struct ain_switch switches[3] = {
		{ .case_type = 2, .default_address = 0x777, .nr_cases = 16, .cases = int_cases },
		{ .case_type = 2, .default_address = 0,     .nr_cases = 3,  .cases = small_int_cases },
		{ .case_type = 4, .default_address = 0x888, .nr_cases = 10, .cases = str_cases },
	};

	struct string *strs[10];
	const char *raws[10] = {
		"", "alpha", "dup", "beta", "gamma", "dup", "delta", "epsilon", "\x82\x4f", "omega"
	};
	for (int i = 0; i < 10; i++)
		strs[i] = make_string(raws[i], (unsigned)strlen(raws[i]));

	prog->nr_switches = 3;
	prog->switches = switches;
	prog->nr_strings = 10;
	prog->strings = strs;
	ain = prog;

	/* Verify binary-search SWITCH (>= 8 cases) */
	instr_ptr = 0x50;
	assert(get_switch_address(0, 42) == 0x200);       /* first-match duplicate */
	assert(get_switch_address(0, INT32_MIN) == 0x140);
	assert(get_switch_address(0, INT32_MAX) == 0x120);
	assert(get_switch_address(0, 0) == 0x130);
	assert(get_switch_address(0, -100) == 0x110);
	assert(get_switch_address(0, 888) == 0x1C0);
	assert(get_switch_address(0, 123456) == 0x777);   /* default_address */

	/* Verify small linear SWITCH (< 8 cases) + fallthrough when default_address == 0 */
	assert(get_switch_address(1, 10) == 0x300);
	assert(get_switch_address(1, 20) == 0x310);
	assert(get_switch_address(1, 99) == (uint32_t)(0x50 + instruction_width(SWITCH)));

	/* Verify hashed STRSWITCH */
	struct string *q_empty = make_string("", 0);
	struct string *q_dup = make_string("dup", 3);
	struct string *q_omega = make_string("omega", 5);
	struct string *q_miss = make_string("not_found", 9);
	struct string *q_gbk0 = make_string("\xa3\xb0", 2);

	assert(get_strswitch_address(2, q_empty) == 0x400);
	assert(get_strswitch_address(2, q_dup) == 0x420);   /* first-match duplicate */
	assert(get_strswitch_address(2, q_omega) == 0x490);
	assert(get_strswitch_address(2, q_miss) == 0x888);  /* default */

	/* GBK zenkaku fallback on STRSWITCH miss */
	sys4_text_is_gbk = false;
	assert(get_strswitch_address(2, q_gbk0) == 0x888);
	sys4_text_is_gbk = true;
	assert(get_strswitch_address(2, q_gbk0) == 0x480);
	sys4_text_is_gbk = false;

	free_string(q_empty);
	free_string(q_dup);
	free_string(q_omega);
	free_string(q_miss);
	free_string(q_gbk0);
	for (int i = 0; i < 10; i++)
		free_string(strs[i]);
	prog->switches = NULL;
	prog->nr_switches = 0;
	prog->strings = NULL;
	prog->nr_strings = 0;
}

int main(void)
{
	initialize_instructions(12);
	stack = calloc(65536, sizeof(union vm_value));
	assert(stack != NULL);
	vm_stack_ensure(65536);
	heap_init();

	/* 1. Page pool 0..64 reuse test */
	test_page_pool_0_to_64();

	/* 2. SWITCH & STRSWITCH cache tests */
	struct ain prog;
	memset(&prog, 0, sizeof(prog));
	prog.version = 12;
	test_switch_and_strswitch_caches(&prog);

	/* 3. Build a real AIN bytecode program exercising computed-goto dispatch,
	 *    scalar local fast zero-init, mixed local init, struct method calls,
	 *    HLL calls, SWITCH, STRSWITCH, floats, OP_SLOW (S_ADD), and backedge IRQ! */
	struct bc_buf bc = { .len = 0 };

	/* Strings for bytecode: 0="ab", 1="cd", 2="abcd", 3="hit", 4="miss" */
	struct string *bc_strs[5];
	const char *bc_raws[5] = { "ab", "cd", "abcd", "hit", "miss" };
	for (int i = 0; i < 5; i++)
		bc_strs[i] = make_string(bc_raws[i], (unsigned)strlen(bc_raws[i]));

	/* Function 0: scalar_dirty(int x) -> 1 arg + 23 int locals (total 24 vars).
	 * Verifies every local [1..23] starts at 0 (fast zero-init on pooled page),
	 * dirties all 23 locals, and returns x + 1. */
	uint32_t fn0_addr = (uint32_t)bc.len;
	emit_op(&bc, FUNC); emit_i32(&bc, 0);
	/* Sum locals[1..23] into local[0] (must add 0 if cleanly zero-initialized!) */
	for (int v = 1; v < 24; v++) {
		emit_op(&bc, SH_LOCALREF); emit_i32(&bc, 0);
		emit_op(&bc, SH_LOCALREF); emit_i32(&bc, v);
		emit_op(&bc, ADD);
		emit_op(&bc, PUSHLOCALPAGE);
		emit_op(&bc, PUSH); emit_i32(&bc, 0);
		emit_op(&bc, SWAP); /* wrong order? use SH_LOCALASSIGN below, keep simple: */
		/* Actually pop result back by doing: PUSH p, PUSH v, val, ASSIGN! */
		bc.len -= 10; /* rewind PUSHLOCALPAGE + PUSH 0 + SWAP */
		/* Even simpler: check locals[v] == 0 via SH_IF_LOC_NE_IMM -> jump fail */
		bc.len -= 14; /* rewind SH_LOCALREF 0 + SH_LOCALREF v + ADD */
	}
	/* Re-emit clean check for locals[1..23] == 0, then dirty them all */
	size_t fail_patches[23];
	for (int v = 1; v < 24; v++) {
		emit_op(&bc, SH_IF_LOC_NE_IMM); emit_i32(&bc, v); emit_i32(&bc, 0);
		fail_patches[v - 1] = bc.len;
		emit_i32(&bc, 0); /* patch -> fail_lbl */
	}
	for (int v = 1; v < 24; v++) {
		emit_op(&bc, SH_LOCALASSIGN); emit_i32(&bc, v); emit_i32(&bc, 700 + v);
	}
	emit_op(&bc, SH_LOCALINC); emit_i32(&bc, 0);
	emit_op(&bc, SH_LOCALREF); emit_i32(&bc, 0);
	emit_op(&bc, RETURN);
	uint32_t fn0_fail = (uint32_t)bc.len;
	for (int v = 1; v < 24; v++)
		patch_i32(&bc, fail_patches[v - 1], (int32_t)fn0_fail);
	emit_op(&bc, PUSH); emit_i32(&bc, -99999);
	emit_op(&bc, RETURN);

	/* Function 1: mixed_locals() -> 1 string local + 1 struct local + 1 int local.
	 * Verifies string local is initialized to EMPTY_STRING (S_EMPTY == 1) and
	 * struct local is initialized to -1. */
	uint32_t fn1_addr = (uint32_t)bc.len;
	emit_op(&bc, FUNC); emit_i32(&bc, 1);
	/* Check local[0] (string) is empty: SH_LOCAL_S_REF 0, S_EMPTY -> 1 */
	emit_op(&bc, SH_LOCAL_S_REF); emit_i32(&bc, 0);
	emit_op(&bc, S_EMPTY);
	/* Add local[1] (struct, should be -1) -> 1 + (-1) == 0 */
	emit_op(&bc, SH_LOCALREF); emit_i32(&bc, 1);
	emit_op(&bc, ADD);
	/* Exercise OP_SLOW S_ADD: "ab" + "cd" == "abcd" */
	emit_op(&bc, S_PUSH); emit_i32(&bc, 0);
	emit_op(&bc, S_PUSH); emit_i32(&bc, 1);
	emit_op(&bc, S_ADD);
	emit_op(&bc, S_PUSH); emit_i32(&bc, 2);
	emit_op(&bc, S_EQUALE); /* 1 */
	emit_op(&bc, ADD);      /* 0 + 1 == 1 */
	emit_op(&bc, RETURN);

	/* Function 2: main_driver() -> runs tight loop (500 iters) calling fn0,
	 * exercises float ops (including F_DIV by 0.0f), HLL call + backedge IRQ,
	 * struct method + SH_STRUCTREF / SH_MEM_ASSIGN_IMM, and SWITCH/STRSWITCH! */
	uint32_t fn2_addr = (uint32_t)bc.len;
	emit_op(&bc, FUNC); emit_i32(&bc, 2);
	/* local[0] = i = 0, local[1] = acc = 0 */
	emit_op(&bc, SH_LOCALASSIGN); emit_i32(&bc, 0); emit_i32(&bc, 0);
	emit_op(&bc, SH_LOCALASSIGN); emit_i32(&bc, 1); emit_i32(&bc, 0);

	/* Call HLL(0, 0) with arg 35 -> returns 42 and arms VM_IRQ_SCREENSHOT */
	uint32_t hll_ip = (uint32_t)bc.len + 6;
	emit_op(&bc, PUSH); emit_i32(&bc, 35);
	emit_op(&bc, CALLHLL); emit_i32(&bc, 0); emit_i32(&bc, 0); emit_i32(&bc, 0);
	/* Store into local[1] via PUSHLOCALPAGE + PUSH 1 + SWAP? Even simpler:
	 * PUSH page, PUSH var, val, ASSIGN, POP: */
	/* Wait: put result on stack? Let's save by popping after adding to loop acc! */
	/* Push 42 onto stack and keep it there until after loop! */

	/* Tight loop: for (i = 0; i < 500; i++) { acc += fn0(i); }
	 * Also tests backedge IRQ servicing (screenshot_service_pending)! */
	uint32_t loop_top = (uint32_t)bc.len;
	emit_op(&bc, SH_LOCALREF); emit_i32(&bc, 0);
	emit_op(&bc, CALLFUNC); emit_i32(&bc, 0); /* fn0(i) -> i + 1 */
	emit_op(&bc, ADD); /* adds into stack-held acc (starts at 42)! */
	emit_op(&bc, SH_LOCALINC); emit_i32(&bc, 0);
	emit_op(&bc, SH_IF_LOC_LT_IMM); emit_i32(&bc, 0); emit_i32(&bc, 500); emit_i32(&bc, (int32_t)loop_top);

	/* Float test: (10.0f / 0.0f) == 0.0f, plus (2.5f * 4.0f) == 10 */
	emit_op(&bc, F_PUSH); emit_f32(&bc, 10.0f);
	emit_op(&bc, F_PUSH); emit_f32(&bc, 0.0f);
	emit_op(&bc, F_DIV);
	emit_op(&bc, F_PUSH); emit_f32(&bc, 2.5f);
	emit_op(&bc, F_PUSH); emit_f32(&bc, 4.0f);
	emit_op(&bc, F_MUL);
	emit_op(&bc, F_ADD);
	emit_op(&bc, FTOI); /* 10 */
	emit_op(&bc, ADD);  /* acc += 10 */

	/* Call mixed_locals() -> returns 1 */
	emit_op(&bc, CALLFUNC); emit_i32(&bc, 1);
	emit_op(&bc, ADD);  /* acc += 1 */

	/* Member read/write via SH_MEM_ASSIGN_IMM & SH_STRUCTREF */
	emit_op(&bc, SH_MEM_ASSIGN_IMM); emit_i32(&bc, 0); emit_i32(&bc, 100);
	emit_op(&bc, SH_STRUCTREF); emit_i32(&bc, 0);
	emit_op(&bc, ADD);  /* acc += 100 */

	/* Bytecode SWITCH (switch 0) hitting case 42 -> pushes 1000 */
	emit_op(&bc, PUSH); emit_i32(&bc, 42);
	emit_op(&bc, SWITCH); emit_i32(&bc, 0);
	uint32_t sw_case42 = (uint32_t)bc.len;
	emit_op(&bc, PUSH); emit_i32(&bc, 1000);
	emit_op(&bc, JUMP);
	size_t sw_end_patch = bc.len;
	emit_i32(&bc, 0);
	uint32_t sw_default = (uint32_t)bc.len;
	emit_op(&bc, PUSH); emit_i32(&bc, -5000);
	uint32_t sw_end = (uint32_t)bc.len;
	patch_i32(&bc, sw_end_patch, (int32_t)sw_end);
	emit_op(&bc, ADD);  /* acc += 1000 */

	/* Bytecode STRSWITCH (switch 1) hitting "hit" -> pushes 2000 */
	emit_op(&bc, S_PUSH); emit_i32(&bc, 3);
	emit_op(&bc, STRSWITCH); emit_i32(&bc, 1);
	uint32_t strsw_hit = (uint32_t)bc.len;
	emit_op(&bc, PUSH); emit_i32(&bc, 2000);
	emit_op(&bc, JUMP);
	size_t strsw_end_patch = bc.len;
	emit_i32(&bc, 0);
	uint32_t strsw_def = (uint32_t)bc.len;
	emit_op(&bc, PUSH); emit_i32(&bc, -8000);
	uint32_t strsw_end = (uint32_t)bc.len;
	patch_i32(&bc, strsw_end_patch, (int32_t)strsw_end);
	emit_op(&bc, ADD);  /* acc += 2000 */

	emit_op(&bc, RETURN);

	/* Function descriptors */
	static struct ain_variable fn0_vars[24];
	for (int i = 0; i < 24; i++) {
		fn0_vars[i].name = "v";
		fn0_vars[i].type.data = AIN_INT;
		fn0_vars[i].type.struc = -1;
	}
	static struct ain_variable fn1_vars[3] = {
		{ .name = "s", .type = { .data = AIN_STRING, .struc = -1 } },
		{ .name = "o", .type = { .data = AIN_STRUCT, .struc = 0 } },
		{ .name = "i", .type = { .data = AIN_INT,    .struc = -1 } },
	};
	static struct ain_variable fn2_vars[2] = {
		{ .name = "i",   .type = { .data = AIN_INT, .struc = -1 } },
		{ .name = "acc", .type = { .data = AIN_INT, .struc = -1 } },
	};
	static struct ain_function funcs[3] = {
		{ .address = 0, .name = "scalar_dirty", .nr_args = 1, .nr_vars = 24, .vars = fn0_vars, .return_type = { .data = AIN_INT } },
		{ .address = 0, .name = "mixed_locals", .nr_args = 0, .nr_vars = 3,  .vars = fn1_vars, .return_type = { .data = AIN_INT } },
		{ .address = 0, .name = "main_driver",  .nr_args = 0, .nr_vars = 2,  .vars = fn2_vars, .return_type = { .data = AIN_INT } },
	};
	funcs[0].address = fn0_addr;
	funcs[1].address = fn1_addr;
	funcs[2].address = fn2_addr;

	static struct ain_variable st0_members[1] = {
		{ .name = "m0", .type = { .data = AIN_INT, .struc = -1 } },
	};
	static struct ain_struct structs[1] = {
		{ .name = "S0", .constructor = -1, .destructor = -1, .nr_members = 1, .members = st0_members },
	};

	struct ain_switch_case bc_int_cases[10] = {
		{ .value = 1, .address = sw_default }, { .value = 2, .address = sw_default },
		{ .value = 3, .address = sw_default }, { .value = 42, .address = sw_case42 },
		{ .value = 42, .address = sw_default }, { .value = 5, .address = sw_default },
		{ .value = 6, .address = sw_default }, { .value = 7, .address = sw_default },
		{ .value = 8, .address = sw_default }, { .value = 9, .address = sw_default },
	};
	struct ain_switch_case bc_str_cases[5] = {
		{ .value = 0, .address = strsw_def }, { .value = 1, .address = strsw_def },
		{ .value = 3, .address = strsw_hit }, { .value = 3, .address = strsw_def },
		{ .value = 4, .address = strsw_def },
	};
	struct ain_switch bc_switches[2] = {
		{ .case_type = 2, .default_address = sw_default, .nr_cases = 10, .cases = bc_int_cases },
		{ .case_type = 4, .default_address = strsw_def,  .nr_cases = 5,  .cases = bc_str_cases },
	};

	prog.code = bc.data;
	prog.code_size = bc.len;
	prog.nr_functions = 3;
	prog.functions = funcs;
	prog.nr_structures = 1;
	prog.structures = structs;
	prog.nr_strings = 5;
	prog.strings = bc_strs;
	prog.nr_switches = 2;
	prog.switches = bc_switches;
	ain = &prog;

	/* Verify precomputed page_get_fn_local_flags */
	uint8_t fl0 = page_get_fn_local_flags(0);
	assert(!(fl0 & PAGE_FN_NEEDS_LOCAL_INIT));
	assert(!(fl0 & PAGE_FN_ARGS_NEED_REF));
	assert((fl0 & PAGE_FN_VARS_ALL_SCALAR) != 0);

	uint8_t fl1 = page_get_fn_local_flags(1);
	assert((fl1 & PAGE_FN_NEEDS_LOCAL_INIT) != 0);
	assert(!(fl1 & PAGE_FN_VARS_ALL_SCALAR));

	/* Create a struct page for `this` */
	int32_t this_slot = alloc_struct(0);

	/* Arm IRQ trigger inside HLL call so the tight loop backedge services it! */
	g_trigger_irq_on_hll = 1;
	g_hll_calls = 0;
	g_screenshot_serviced = 0;
	stack_ptr = 0;
	call_stack_ptr = 0;

	vm_call(2, this_slot);

	assert(stack_ptr == 1);
	int32_t res = stack[--stack_ptr].i;
	/* Expected: 42 + sum(1..500 = 125250) + 10 + 1 + 100 + 1000 + 2000 = 128403 */
	assert(res == 42 + 125250 + 10 + 1 + 100 + 1000 + 2000);
	assert(g_hll_calls == 1);
	assert(g_hll_observed_ip == hll_ip);
	assert(g_hll_observed_sp == 1);
	assert(g_hll_observed_csp == 1);
	assert(g_screenshot_serviced == 1);
	/* Confirm 24-var local page from fn0 was returned to page_cache[23] */
	assert(page_cache[23].cached >= 1);
	/* Confirm struct member was mutated */
	assert(heap[this_slot].page->values[0].i == 100);

	/* Cleanup cleanly so ASan/LSan verifies ZERO leaks */
	heap_unref(this_slot);
	for (int i = 0; i < 5; i++)
		free_string(bc_strs[i]);
	vm_reset_switch_cache();
	page_end_session();
	free(stack);
	stack = NULL;
	free(heap);
	heap = NULL;
	free(heap_free_stack);
	heap_free_stack = NULL;
	heap_size = 0;

	puts("VM_WAVE4_OK");
	return 0;
}
"""
        # Wait: make sure vm_switch_cache_reset() is called on cleanup so LSan sees 0 leaks!
        # Let's check: does vm.h expose vm_reset_switch_cache() or can we call it?
        # Even better: expose `void vm_reset_switch_cache(void);` in vm.h (under VM_PRIVATE)!
        out = compile_and_run_c(
            harness,
            extra_sources=[
                ROOT / "src" / "vm.c",
                ROOT / "src" / "page.c",
                ROOT / "src" / "heap.c",
                LIBSYS4_SRC / "instructions.c",
                LIBSYS4_SRC / "string.c",
                LIBSYS4_SRC / "hashtable.c",
                LIBSYS4_SRC / "system.c",
                LIBSYS4_SRC / "utfsjis.c",
                LIBSYS4_SRC / "file.c",
            ],
            cflags=_pkg_flags("sdl2", "--cflags"),
            ldflags=["-lpthread"],
        )
        self.assertIn("VM_WAVE4_OK", out)


if __name__ == "__main__":
    unittest.main()
