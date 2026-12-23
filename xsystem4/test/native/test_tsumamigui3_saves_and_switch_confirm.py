#!/usr/bin/env python3
"""Host C regression tests for:
1. Tsumamigui 3 (妻中蜜3) UTF-8 PC save compatibility (gsave, rsave, PassRegister, VSFile)
   and non-fatal wrong-key/group handling.
2. Tsumamigui 3 PACT activity save/load freeze (XPE fallback when activities are active,
   savedata_pc_rsm activity preservation, and AIN v6-v11 CASPartsActivity legacy recovery).
3. Nintendo Switch / runtime_menu confirmation & info overlay dialogs (UTF-8 + CJK
   fallback font rendering, controller navigation, touchscreen tap hit-testing, and
   xsystem4/xsystem35 MsgBoxOkCancel wiring).

Run: python3 xsystem4/test/native/test_tsumamigui3_saves_and_switch_confirm.py
"""

from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
REPO = ROOT.parent
LIBSYS4_INC = ROOT / "subprojects/libsys4/include"
LIBSYS4_SRC = ROOT / "subprojects/libsys4/src"
SWITCH_HUB = REPO / "cmake/switch/hub"


def extract_function(rel_path: str, sig_prefix: str) -> str:
    text = (ROOT / rel_path).read_text(encoding="utf-8")
    idx = text.find(sig_prefix)
    assert idx != -1, f"Could not find {sig_prefix!r} in {rel_path}"
    brace = text.find("{", idx)
    assert brace != -1
    depth = 0
    i = brace
    in_str = None
    in_line_comment = False
    in_block_comment = False
    while i < len(text):
        c = text[i]
        nxt = text[i + 1] if i + 1 < len(text) else ""
        if in_line_comment:
            if c == "\n":
                in_line_comment = False
        elif in_block_comment:
            if c == "*" and nxt == "/":
                in_block_comment = False
                i += 1
        elif in_str:
            if c == "\\":
                i += 1
            elif c == in_str:
                in_str = None
        else:
            if c == "/" and nxt == "/":
                in_line_comment = True
                i += 1
            elif c == "/" and nxt == "*":
                in_block_comment = True
                i += 1
            elif c in ('"', "'"):
                in_str = c
            elif c == "{":
                depth += 1
            elif c == "}":
                depth -= 1
                if depth == 0:
                    return text[idx : i + 1]
        i += 1
    raise AssertionError(f"Unbalanced braces for {sig_prefix!r} in {rel_path}")


def compile_and_run(c_source: str, extra_sources=None, extra_flags=None, extra_libs=None) -> str:
    cc = os.environ.get("CC") or shutil.which("cc") or shutil.which("gcc")
    assert cc, "C compiler required"
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "test.c"
        exe = Path(tmp) / "test_bin"
        src.write_text(c_source, encoding="utf-8")
        cmd = [
            cc, "-std=gnu11", "-O2", "-Wall", "-Wextra",
            "-Wno-unused-parameter", "-Wno-unused-function",
            "-D_DEFAULT_SOURCE",
            *(extra_flags or []),
            str(src),
            *[str(p) for p in (extra_sources or [])],
            *(extra_libs or []),
            "-lz", "-lm", "-o", str(exe),
        ]
        res_c = subprocess.run(cmd, capture_output=True, text=True)
        if res_c.returncode != 0:
            raise AssertionError(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}")
        res = subprocess.run([str(exe)], capture_output=True, text=True)
        if res.returncode != 0:
            raise AssertionError(f"Run failed ({res.returncode}):\nstdout:\n{res.stdout}\nstderr:\n{res.stderr}")
        return res.stdout


class TestTsumamigui3Utf8Saves(unittest.TestCase):
    def test_utf8_detection_name_matching_and_nonfatal_gsave_key(self):
        savedata_src = (ROOT / "src/savedata.c").read_text(encoding="utf-8")
        # Verify key/group mismatch in savedata.c no longer calls VM_ERROR
        fn_gsave = extract_function("src/savedata.c", "int load_globals_from_gsave(")
        fn_json = extract_function("src/savedata.c", "static int load_globals_from_json(")
        self.assertNotIn("VM_ERROR(", fn_gsave)
        self.assertNotIn("VM_ERROR(", fn_json)
        self.assertIn("WARNING(", fn_gsave)
        self.assertIn("WARNING(", fn_json)

        sys43_src = (ROOT / "src/hll/Sys43VM.c").read_text(encoding="utf-8")
        self.assertNotIn('VM_ERROR("Attempted to write comment', sys43_src)
        self.assertNotIn('VM_ERROR("Attempted to read comment', sys43_src)

        # Extract real UTF-8 / CJK matching & decoding block directly from savedata.c
        i0 = savedata_src.find("struct cjk_kanji_pair {")
        i1 = savedata_src.find("struct string *save_decode_vm_string(", i0)
        assert i0 != -1 and i1 != -1
        cjk_block = savedata_src[i0:i1]
        fn_decode_vm = extract_function("src/savedata.c", "struct string *save_decode_vm_string(")
        fn_decode = extract_function("src/savedata.c", "struct string *save_decode_utf8_vm_string(")

        c_code = f"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

{cjk_block}
{fn_decode_vm}
{fn_decode}

int main(void)
{{
    /* 1. Strict UTF-8 CJK detection */
    const char *u8_key = "\\xe4\\xbb\\xae\\xe3\\x82\\xad\\xe3\\x83\\xbc\\xe5\\x90\\x8d"; /* 仮キー名 */
    const char *u8_val = "\\xe7\\xae\\xa1\\xe7\\x90\\x86\\xef\\xbc\\x8f\\xef\\xbc\\x90\\xef\\xbc\\x91\\xe6\\x97\\xa5\\xe7\\x9b\\xae"; /* 管理／０１日目 */
    assert(save_is_strict_utf8(u8_key, strlen(u8_key)));
    assert(save_text_looks_like_utf8_cjk(u8_key, strlen(u8_key)));
    assert(save_text_looks_like_utf8_cjk(u8_val, strlen(u8_val)));
    assert(!save_text_looks_like_utf8_cjk("TUMA3_EXTRA", 11));

    /* CP932 bytes for 仮キー名 (0x89 0xbc 0x83 0x4c 0x81 0x5b 0x96 0xbc) must NOT pass strict UTF-8 */
    const char sjis_key[] = {{ (char)0x89, (char)0xbc, (char)0x83, (char)0x4c, (char)0x81, (char)0x5b, (char)0x96, (char)0xbc, 0 }};
    assert(!save_is_strict_utf8(sjis_key, strlen(sjis_key)));
    assert(!save_text_looks_like_utf8_cjk(sjis_key, strlen(sjis_key)));

    /* 2-byte UTF-8 Latin-1 (e.g. GBK '漏' = 0xC2 0xA9 = UTF-8 '©') must NOT pass save_text_looks_like_utf8_cjk */
    const char gbk_lou[] = {{ (char)0xC2, (char)0xA9, 0 }};
    assert(save_is_strict_utf8(gbk_lou, 2));
    assert(!save_text_looks_like_utf8_cjk(gbk_lou, 2));

    /* UTF-8 '设置' (E8 AE BE E7 BD AE) forms GB2312-range byte pairs, MUST still pass save_text_looks_like_utf8_cjk */
    const char u8_settei[] = "\\xe8\\xae\\xbe\\xe7\\xbd\\xae";
    assert(save_is_strict_utf8(u8_settei, 6));
    assert(save_text_looks_like_utf8_cjk(u8_settei, 6));

    /* Overlong / surrogate UTF-8 must be rejected */
    const char overlong[] = {{ (char)0xC0, (char)0xAF, 0 }};
    const char surrogate[] = {{ (char)0xED, (char)0xA0, (char)0x80, 0 }};
    assert(!save_is_strict_utf8(overlong, 2));
    assert(!save_is_strict_utf8(surrogate, 3));

    /* 2. Cross-encoding key/group matching: UTF-8 <-> GBK <-> SJIS <-> Shinjitai/Simplified */
    char *gbk_key = utf2cjk(u8_key, strlen(u8_key), true);
    char *gbk_simp_key = utf2cjk("\\xe5\\x81\\x87\\xe3\\x82\\xad\\xe3\\x83\\xbc\\xe5\\x90\\x8d", 12, true); /* 假キー名 */
    assert(save_names_equal(u8_key, gbk_key));
    assert(save_names_equal(gbk_key, u8_key));
    assert(save_names_equal(u8_key, sjis_key));
    assert(save_names_equal(sjis_key, u8_key));
    assert(save_names_equal(u8_key, gbk_simp_key));
    assert(save_names_equal(gbk_simp_key, u8_key));
    assert(!save_names_equal(u8_key, "OTHER_KEY"));

    /* 3. UTF-8 -> active VM encoding transcoding (GBK mode & SJIS mode) */
    sys4_text_is_gbk = true;
    struct string *s_gbk = save_decode_utf8_vm_string(u8_val, strlen(u8_val));
    char *round_u8 = cjk2utf(s_gbk->text, s_gbk->size, true);
    assert(strcmp(round_u8, u8_val) == 0);
    free(round_u8);
    free_string(s_gbk);

    sys4_text_is_gbk = false;
    struct string *s_sjis = save_decode_utf8_vm_string(u8_val, strlen(u8_val));
    round_u8 = sjis2utf(s_sjis->text, s_sjis->size);
    assert(strcmp(round_u8, u8_val) == 0);
    free(round_u8);
    free_string(s_sjis);

    free(gbk_key);
    free(gbk_simp_key);
    printf("UTF8_SAVE_OK\\n");
    return 0;
}}
"""
        out = compile_and_run(
            c_code,
            extra_sources=[
                LIBSYS4_SRC / "file.c",
                LIBSYS4_SRC / "string.c",
                LIBSYS4_SRC / "system.c",
                LIBSYS4_SRC / "utfsjis.c",
            ],
            extra_flags=[f"-I{LIBSYS4_INC}", f"-I{ROOT / 'include'}"],
        )
        self.assertIn("UTF8_SAVE_OK", out)

    def test_passregister_and_vsfile_utf8_transcoding(self):
        pr_src = (ROOT / "src/hll/PassRegister.c").read_text(encoding="utf-8")
        self.assertIn("save_text_looks_like_utf8_cjk", pr_src)
        self.assertIn("save_transcode_utf8_to_cstr", pr_src)

        vsf_src = (ROOT / "src/hll/VSFile.c").read_text(encoding="utf-8")
        self.assertIn("vsf_detect_file_utf8", vsf_src)
        self.assertIn("vs_file_is_utf8", vsf_src)
        self.assertIn("save_decode_utf8_vm_string", vsf_src)

        savedata_src = (ROOT / "src/savedata.c").read_text(encoding="utf-8")
        comment_fn = extract_function("src/savedata.c", "int read_group_save_comment(")
        self.assertIn("gsave_detect_encoding(gs, NULL, keyname, NULL,", comment_fn)
        self.assertNotIn("gsave_detect_encoding(gs, NULL, keyname, gs->group,", comment_fn)

        rsm_src = (ROOT / "src/resume.c").read_text(encoding="utf-8")
        self.assertIn("src_is_utf8", rsm_src)
        self.assertIn("save_decode_utf8_vm_string", rsm_src)


class TestTsumamigui3ActivitySaveLoad(unittest.TestCase):
    def test_activity_xpe_fallback_rsm_retention_and_legacy_cas_recovery(self):
        # Compile real parts/activity.c + parts/save.c (with save_native.inc) + savedata_pc_rsm.inc
        save_native_src = (ROOT / "src/parts/save_native.inc").read_text(encoding="utf-8")
        self.assertIn("parts_has_activities()", save_native_src)
        self.assertIn("parts_activity_recover_legacy_named", save_native_src)

        save_src = (ROOT / "src/parts/save.c").read_text(encoding="utf-8")
        self.assertIn("#define CURRENT_SAVE_VERSION 39", save_src)
        self.assertIn("parts_motion_save_snapshot_fn(&is_motion, &motion_t, &motion_end_t,", save_src)
        self.assertIn("parts_motion_restore_state(is_motion, motion_t, motion_end_t);", save_src)
        self.assertIn("parts_motion_add_global_fn", save_src)

        rsm_inc_src = (ROOT / "src/savedata_pc_rsm.inc").read_text(encoding="utf-8")
        self.assertIn("if (r.err || na != 0) goto fail_parts;", rsm_inc_src)
        self.assertIn("if (r.err || version < 12 || version > 39)", rsm_inc_src)
        self.assertIn("if (r.err || version < 32 || version > 39 || total_size != a->nr_slots)", rsm_inc_src)
        self.assertIn("if (version >= 38)", rsm_inc_src)

        c_code = r"""
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "xsystem4.h"
#include "asset_manager.h"
#include "parts.h"
#include "parts_activity.h"
#include "parts_message_window.h"
#include "parts_widgets.h"
#include "parts_internal.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "system4/ex.h"
#include "system4/string.h"
#include "system4/utfsjis.h"

struct ain *ain = NULL;
struct vm_pointer *heap = NULL;
size_t heap_size = 0;
bool parts_v2 = true;
bool game_evenicle = false;
bool game_evenicle_rance = false;
bool game_evenicle_gaiden = false;
static struct parts_context ctx_storage;
struct parts_context *parts_current = &ctx_storage;
struct config config = { .view_width = 1280, .view_height = 720 };

_Noreturn void _vm_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    abort();
}

const char *parts_utf8_to_cjk_literal_enc(const char *literal, bool gbk) {
    if (!literal || !literal[0]) return "";
    static char bufs[32][256];
    static int next = 0;
    char *enc = utf2cjk(literal, strlen(literal), gbk);
    char *slot = bufs[next++ % 32];
    snprintf(slot, 256, "%s", enc);
    free(enc);
    return slot;
}
const char *parts_utf8_to_cjk_literal(const char *literal) {
    return parts_utf8_to_cjk_literal_enc(literal, sys4_text_is_gbk);
}

static struct parts *part_map[64];
static int nr_part_map = 0;
static int released_parts_count = 0;

struct parts *parts_try_get(int no) {
    for (int i = 0; i < nr_part_map; i++) {
        if (part_map[i] && part_map[i]->no == no)
            return part_map[i];
    }
    return NULL;
}
struct parts *parts_get(int no) {
    struct parts *p = parts_try_get(no);
    if (p) return p;
    p = xcalloc(1, sizeof(*p));
    p->no = no;
    p->delegate_index = no * 10;
    TAILQ_INIT(&p->children);
    TAILQ_INSERT_TAIL(&parts_list, p, parts_list_entry);
    part_map[nr_part_map++] = p;
    return p;
}
void parts_release(int no) {
    for (int i = 0; i < nr_part_map; i++) {
        if (part_map[i] && part_map[i]->no == no) {
            TAILQ_REMOVE(&parts_list, part_map[i], parts_list_entry);
            free(part_map[i]);
            part_map[i] = NULL;
            released_parts_count++;
        }
    }
}
void parts_release_keep_activity(int no) { parts_release(no); }

struct page *array_pushback(struct page *page, union vm_value val, enum ain_data_type type, int struct_type) {
    (void)type; (void)struct_type;
    if (!page) {
        page = xcalloc(1, sizeof(*page) + 32 * sizeof(union vm_value));
        page->type = ARRAY_PAGE;
    }
    page->values[page->nr_vars++] = val;
    return page;
}
bool asset_exists_by_name(enum asset_type t, const char *n, int *id) { (void)t;(void)n;(void)id; return false; }
struct archive_data *asset_get_by_name(enum asset_type t, const char *n, int *id_out) { (void)t;(void)n;(void)id_out; return NULL; }
const char *display_sjis0(const char *s) { return s ? s : ""; }
char *gamedir_path_icase(const char *p) { (void)p; return NULL; }
void iarray_write(struct iarray_writer *w, int v) { (void)w;(void)v; }
void iarray_write_string(struct iarray_writer *w, struct string *s) { (void)w;(void)s; }
int iarray_read(struct iarray_reader *r) { (void)r; return 0; }
struct string *iarray_read_string(struct iarray_reader *r) { (void)r; return string_ref(&EMPTY_STRING); }
int mainex_v12_register(struct ex *e) { ex_free(e); return 2; }
int mainex_v12_register_at(int i, struct ex *e) { ex_free(e); return i; }
void mainex_v12_unregister_activity(int i) { (void)i; }
int PE_GetFreeNumber(void) { static int n = 100; return ++n; }
void parts_state_reset(struct parts_state *s, enum parts_type t) { (void)s;(void)t; }
void parts_set_dims(struct parts *p, struct parts_common *c, int w, int h) { (void)p;(void)c;(void)w;(void)h; }
void parts_set_scale_x(struct parts *p, float s) { (void)p;(void)s; }
void parts_set_scale_y(struct parts *p, float s) { (void)p;(void)s; }
struct parts_cg *parts_get_cg(struct parts *p, int s) { (void)p;(void)s; return NULL; }
struct parts_construction_process *parts_get_construction_process(struct parts *p, int s) { (void)p;(void)s; return NULL; }
struct parts_text *parts_get_text(struct parts *p, int s) { (void)p;(void)s; return NULL; }
void parts_message_window_create(struct parts *p) { (void)p; }
void parts_message_window_free(struct parts *p) { (void)p; }
void parts_panel_create(struct parts *p) { (void)p; }
void parts_panel_free(struct parts *p) { (void)p; }
void parts_checkbox_create(struct parts *p) { (void)p; }
void parts_scrollbar_create(struct parts *p, bool h) { (void)p;(void)h; }
void parts_scrollbar_free(struct parts *p) { (void)p; }
int parts_scrollbar_range(struct parts_scrollbar *s) { (void)s; return 1; }
void parts_scrollbar_rebuild(struct parts *p) { (void)p; }
void parts_sliderbar_create(struct parts *p, bool h) { (void)p;(void)h; }
void parts_widget_create_deferred(struct parts *p, int t) { (void)p;(void)t; }
void parts_widget_create(struct parts *p) { (void)p; }
void parts_widget_end_batch(struct parts *p) { (void)p; }
void parts_widget_free(struct parts *p) { (void)p; }
bool parts_cp_add_v14(int parts_no, const struct parts_cp_v14 *src, int state) { (void)parts_no;(void)src;(void)state; return true; }
void parts_cp_set_last_fill_full_size(int parts_no, int state, bool full_size) { (void)parts_no;(void)state;(void)full_size; }
void PE_Parts_SetSoundName(int a, struct string *b, int c) { (void)a;(void)b;(void)c; }

bool string_index_valid(int index) {
    return index > 0 && (size_t)index < heap_size && heap[index].ref > 0 && heap[index].type == VM_STRING;
}
bool page_index_valid(int index) {
    return index > 0 && (size_t)index < heap_size && heap[index].ref > 0 && heap[index].type == VM_PAGE;
}

int ain_get_struct(struct ain *a, char *name) {
    if (!a || !name) return -1;
    for (int i = 0; i < a->nr_structures; i++) {
        if (!strcmp(a->structures[i].name, name))
            return i;
    }
    return -1;
}

#include "parts/activity.c"

/* Unused PE_* stubs referenced only by PE_ReadActivityFile / load_binary_pact */
void PE_UpdateComponent(int t) { (void)t; }
void PE_SetComponentPos(int no, float x, float y) {}
void PE_SetZ(int no, int z) {}
void PE_SetShow(int no, bool show) {}
void PE_SetAlpha(int no, int a) {}
void PE_SetPartsOriginPosMode(int no, int m) {}
void PE_SetPartsRotateX(int no, float a) {}
void PE_SetPartsRotateY(int no, float a) {}
void PE_SetPartsRotateZ(int no, float a) {}
void PE_SetAddColor(int no, int r, int g, int b) {}
void PE_SetComponentSubColorMode(int no, bool m) {}
void PE_SetMultiplyColor(int no, int r, int g, int b) {}
void PE_SetPartsDrawFilter(int no, int f) {}
void PE_SetClickable(int no, bool c) {}
void PE_SetPassCursor(int no, bool p) {}
void PE_SetPartsPixelDecide(int no, bool d) {}
void PE_SetDrag(int no, bool d) {}
void PE_SetWheelable(int no, bool w) {}
void PE_SetEnableSpeedUp(int no, bool s) {}
void PE_SetComment(int no, struct string *s) {}
void PE_SetPartsMessageWindowShowLink(int no, bool l) {}
void PE_SetComponentMargin(int no, int t, int b, int l, int r) {}
void PE_SetParentPartsNumber(int no, int p) {}
void PE_SetLayoutBoxLayoutType(int no, int t) {}
void PE_SetLayoutBoxAlign(int no, int a) {}
void PE_SetLayoutBoxReturnF(int no, bool f, float s) {}
void PE_SetLayoutBoxReturnSizeForRate(int no, bool f) {}
void PE_set_layoutbox_padding(int no, int t, int b, int l, int r) {}
void PE_SetButtonSize(int no, int w, int h) {}
void PE_SetButtonEnable(int no, bool e) {}
void PE_SetButtonColor(int no, int r, int g, int b) {}
void PE_SetButtonFontProperty(int no, int t, int sz, int r, int g, int b, float bold, int er, int eg, int eb, float edge) {}
void PE_SetButtonTextOriginPosMode(int no, int m) {}
void PE_SetButtonCharSpace(int no, int s) {}
void PE_SetButtonLineSpace(int no, int s) {}
void PE_SetButtonText(int no, struct string *s) {}
void PE_SetButtonCGName(int no, struct string *s) {}
void PE_SetButtonFlatName(int no, struct string *s) {}
void PE_SetCheckBoxSize(int no, int w, int h) {}
void PE_SetCheckBoxEnable(int no, bool e) {}
void PE_SetCheckBoxColor(int no, int r, int g, int b) {}
void PE_SetCheckBoxFontProperty(int no, int t, int sz, int r, int g, int b, float bold, int er, int eg, int eb, float edge) {}
void PE_SetCheckBoxTextOriginPosMode(int no, int m) {}
void PE_SetCheckBoxCharSpace(int no, int s) {}
void PE_SetCheckBoxLineSpace(int no, int s) {}
void PE_SetCheckBoxButtonMode(int no, bool m) {}
void PE_SetCheckBoxText(int no, struct string *s) {}
void PE_SetCheckBoxCGName(int no, struct string *s) {}
void PE_SetCheckBoxFlatName(int no, struct string *s) {}
void PE_SetCheckBoxOverrideCGName(int no, struct string *s) {}
void PE_SetCheckBoxOverrideCheckedCGName(int no, struct string *s) {}
void PE_SetCheckBoxOverrideFlatName(int no, struct string *s) {}
void PE_SetCheckBoxOverrideCheckedFlatName(int no, struct string *s) {}
void PE_SetPanelSize(int no, int w, int h) {}
void PE_SetPanelColor(int no, int r, int g, int b, int a) {}
void PE_SetPanelAlphaGradationTop(int no, int v) {}
void PE_SetPanelAlphaGradationBottom(int no, int v) {}
void PE_SetPanelAlphaGradationLeft(int no, int v) {}
void PE_SetPanelAlphaGradationRight(int no, int v) {}
void PE_SetMessageWindowActive(int no, bool a) {}
void PE_SetMessageWindowInactiveMultipleColor(int no, int r, int g, int b) {}
void PE_SetMessageWindowTextArea(int no, int x, int y, int w, int h) {}
void PE_SetMessageWindowTextOriginPosMode(int no, int m) {}
void PE_SetMessageWindowTextFont(int no, int t, int sz, int r, int g, int b, float bold, int er, int eg, int eb, float edge) {}
void PE_SetMessageWindowTextSpeed(int no, int s) {}
void PE_SetMessageWindowTextSpace(int no, int c, int l) {}
void PE_SetMessageWindowRubyFont(int no, int t, int sz, int r, int g, int b, float bold, int er, int eg, int eb, float edge) {}
void PE_SetMessageWindowRubyCharSpace(int no, int s) {}
void PE_SetMessageWindowRubyLineSpace(int no, int s) {}
void PE_SetMessageWindowCGName(int no, struct string *s) {}
void PE_SetMessageWindowFlatName(int no, struct string *s) {}
void PE_SetMessageWindowText(int no, struct string *s, int n, struct string *v, int a, int b) {}
void PE_SetKeyWaitPos(int no, int x, int y, int z) {}
void PE_SetKeyWaitCGName(int no, struct string *s, int a, int b, int c) {}
void PE_SetKeyWaitFlatName(int no, struct string *s) {}
void PE_SetTextBoxReadOnly(int no, bool r) {}
void PE_SetTextBoxMaxTextLength(int no, int m) {}
void PE_SetTextBoxText(int no, struct string *s) {}
void PE_SetPartsAlphaClipperPartsNumber(int a, int b) {}
void PE_SetOnCursorShowLinkPartsNumber(int a, int b) {}
void PE_SetComponentCheckBoxShowLinkNumber(int a, int b) {}
void PE_AddRadioButtonBoxChild(int a, int b) {}
bool PE_AddCreateToPartsConstructionProcess(int no, int w, int h, int st) { return true; }
bool PE_AddCreatePixelOnlyToPartsConstructionProcess(int no, int w, int h, int st) { return true; }
bool PE_AddCreateCGToProcess(int no, struct string *cg, int st) { return true; }
bool PE_AddFillToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, int st) { return true; }
bool PE_AddFillAlphaColorToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, int a, int st) { return true; }
bool PE_AddFillAMapToPartsConstructionProcess(int no, int x, int y, int w, int h, int a, int st) { return true; }
bool PE_AddFillWithAlphaToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, int a, int st) { return true; }
bool PE_AddDrawTextToPartsConstructionProcess(int no, int x, int y, struct string *t, int ft, int fs, int r, int g, int b, float bo, int er, int eg, int eb, float ed, int cs, int ls, int st) { return true; }
bool PE_AddCopyTextToPartsConstructionProcess(int no, int x, int y, struct string *t, int ft, int fs, int r, int g, int b, float bo, int er, int eg, int eb, float ed, int cs, int ls, int st) { return true; }
bool PE_AddFillGradationHorizonToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, int r2, int g2, int b2, int st) { return true; }
bool PE_AddDrawRectToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, int st) { return true; }
bool PE_AddDrawCutCGToPartsConstructionProcess(int no, struct string *cg, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh, int it, int st) { return true; }
bool PE_AddCopyCutCGToPartsConstructionProcess(int no, struct string *cg, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh, int it, int st) { return true; }
bool PE_AddGrayFilterToPartsConstructionProcess(int no, int x, int y, int w, int h, bool f, int st) { return true; }
bool PE_AddAddFilterToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, bool f, int st) { return true; }
bool PE_AddMulFilterToPartsConstructionProcess(int no, int x, int y, int w, int h, int r, int g, int b, bool f, int st) { return true; }
bool PE_AddDrawLineToPartsConstructionProcess(int no, int x1, int y1, int x2, int y2, int r, int g, int b, int a, int st) { return true; }
bool PE_AddCutCGAlphaBlendToPartsConstructionProcess(int no, struct string *cg, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh, int it, bool sc, int st) { return true; }
bool PE_AddCutCGOnlyAlphaToPartsConstructionProcess(int no, struct string *cg, int dx, int dy, int dw, int dh, int sx, int sy, int sw, int sh, int it, bool sc, int st) { return true; }
bool PE_AddAlphaBlendTextToPartsConstructionProcess(int no, int x, int y, struct string *t, int ft, int fs, int r, int g, int b, float bo, int er, int eg, int eb, float ed, int cs, int ls, int st) { return true; }
bool PE_AddOnlyAlphaTextToPartsConstructionProcess(int no, int x, int y, struct string *t, int ft, int fs, int r, int g, int b, float bo, int er, int eg, int eb, float ed, int cs, int ls, int st) { return true; }
bool PE_AddMulAMapGradationHorizonToPartsConstructionProcess(int no, int x, int y, int w, int h, int a1, int a2, int st) { return true; }
bool PE_AddMulAMapGradationVerticalToPartsConstructionProcess(int no, int x, int y, int w, int h, int a1, int a2, int st) { return true; }
bool PE_AddHBlurFilterToPartsConstructionProcess(int no, int x, int y, int w, int h, int bl, bool f, int st) { return true; }
bool PE_AddVBlurFilterToPartsConstructionProcess(int no, int x, int y, int w, int h, int bl, bool f, int st) { return true; }
bool PE_AddCGBlendToPartsConstructionProcess(int no, struct string *cg, int x, int y, int st) { return true; }
bool PE_BuildPartsConstructionProcess(int no, int st) { return true; }
bool PE_SetPartsCG(int no, struct string *cg, int d, int st) { return true; }
bool PE_SetPartsCG_by_index(int no, int cg, int d, int st) { return true; }
bool PE_SetLoopCG(int no, struct string *cg, int s, int n, int t, int st) { return true; }
bool PE_SetText(int no, struct string *t, int st) { return true; }
bool PE_SetPartsTextSurfaceArea(int no, int x, int y, int w, int h, int st) { return true; }
bool PE_SetFont(int no, int ft, int fs, int r, int g, int b, float bo, int er, int eg, int eb, float ed, int st) { return true; }
bool PE_SetPartsFontType(int no, int ft, int st) { return true; }
bool PE_SetPartsFontSize(int no, int fs, int st) { return true; }
bool PE_SetPartsFontColor(int no, int r, int g, int b, int st) { return true; }
bool PE_SetPartsFontBoldWeight(int no, float b, int st) { return true; }
bool PE_SetPartsFontEdgeColor(int no, int r, int g, int b, int st) { return true; }
bool PE_SetPartsFontEdgeWeight(int no, float e, int st) { return true; }
bool PE_SetTextCharSpace(int no, int s, int st) { return true; }
bool PE_SetTextLineSpace(int no, int s, int st) { return true; }
bool PE_SetHGaugeCG(int no, struct string *cg, int st) { return true; }
bool PE_SetHGaugeRate(int no, float num, float den, int st) { return true; }
bool PE_SetVGaugeCG(int no, struct string *cg, int st) { return true; }
bool PE_SetVGaugeRate(int no, float num, float den, int st) { return true; }
bool PE_SetNumeralCG(int no, struct string *cg, int st) { return true; }
bool PE_SetNumeralLinkedCGNumberWidthWidthList(int no, struct string *cg, int w0, int w1, int w2, int w3, int w4, int w5, int w6, int w7, int w8, int w9, int wm, int wc, int st) { return true; }
void PE_SetNumeralFont(int no, int ft, int fs, int r, int g, int b, float bo, int er, int eg, int eb, float ed, int st) {}
bool PE_SetNumeralNumber(int no, int n, int st) { return true; }
bool PE_SetNumeralShowComma(int no, bool c, int st) { return true; }
bool PE_SetNumeralSpace(int no, int s, int st) { return true; }
bool PE_SetNumeralLength(int no, int l, int st) { return true; }
bool PE_SetPartsRectangleDetectionSize(int no, int w, int h, int st) { return true; }
bool PE_SetPartsFlat(int no, struct string *f, int st) { return true; }
bool PE_SetPartsFlash(int no, struct string *f, int st) { return true; }
bool PE_SetPartsMovie(int no, struct string *m, int st) { return true; }
bool PE_AddPartsMessageWindowShowLink(int no, bool l) { return true; }
void PE_ClearRadioButtonBoxChild(int a) {}
void PE_SetPartsMagX(int a, float b) {}
void PE_SetPartsMagY(int a, float b) {}
void PE_SetInputState(int a, int b) {}
bool PE_SetLoopCGSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
void PE_SetRectangleDetectionPoint(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) {}
bool PE_SetVGaugeSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
void PE_SetNumeralShowType(int a, int b, int c) {}
void PE_SetNumeralFullPitch(int a, bool b, int c) {}
void PE_SetNumeralShowPadding(int a, bool b, int c) {}
bool PE_SetNumeralSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
bool PE_SetPartsCGSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
void PE_ChangeFlatCG(int a, struct string *b, struct string *c, int d) {}
void PE_SetFlatFPSRate(int a, float b, int c) {}
bool PE_SetPartsFlatSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
bool PE_SetPartsCGDetectionSize(int a, struct string *b, int c) { return true; }
bool PE_SetPartsConstructionSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
bool PE_SetHGaugeSurfaceArea(int a, int b, int c, int d, int e, int f) { return true; }
void PE_ChangeFlatSound(int a, struct string *b, struct string *c, int d) {}
void PE_SetHGaugeReverse(int a, bool b, int c) {}
void PE_SetVGaugeReverse(int a, bool b, int c) {}
bool PE_GoFramePartsFlat(int a, int b, int c) { return true; }

int main(void)
{
    TAILQ_INIT(&parts_list);

    /* 1. parts_has_activities() tracks active activity state */
    assert(!parts_has_activities());
    struct string *act_save = cstr_to_string("SaveAct");
    assert(PE_CreateActivity(act_save));
    assert(parts_has_activities());
    struct page *erased = NULL;
    assert(PE_ReleaseActivity(act_save, &erased));
    assert(!parts_has_activities());
    free(erased);

    /* 2. AIN v7 CASPartsActivity legacy recovery restores missing activity */
    struct ain mock_ain = {0};
    struct ain_struct structs[2] = {
        { .name = "activity::detail::CASPartsActivity" },
        { .name = "activity::detail::SActivityNamePair" },
    };
    mock_ain.version = 7;
    mock_ain.nr_structures = 2;
    mock_ain.structures = structs;
    ain = &mock_ain;

    heap_size = 6;
    heap = xcalloc(heap_size, sizeof(*heap));
    heap[1].ref = 1; heap[1].type = VM_STRING; heap[1].s = cstr_to_string("SaveAct");
    heap[2].ref = 1; heap[2].type = VM_STRING; heap[2].s = cstr_to_string("SaveAct");

    struct page *pair_pg = xcalloc(1, sizeof(*pair_pg) + 2 * sizeof(union vm_value));
    pair_pg->type = STRUCT_PAGE; pair_pg->index = 1; pair_pg->nr_vars = 2;
    pair_pg->values[0].i = 1; pair_pg->values[1].i = 2;
    heap[3].ref = 1; heap[3].type = VM_PAGE; heap[3].page = pair_pg;

    struct page *arr_pg = xcalloc(1, sizeof(*arr_pg) + 1 * sizeof(union vm_value));
    arr_pg->type = ARRAY_PAGE; arr_pg->a_type = AIN_ARRAY_STRUCT;
    arr_pg->array.struct_type = 1; arr_pg->nr_vars = 1;
    arr_pg->values[0].i = 3;
    heap[4].ref = 1; heap[4].type = VM_PAGE; heap[4].page = arr_pg;

    struct page *cas_pg = xcalloc(1, sizeof(*cas_pg) + 1 * sizeof(union vm_value));
    cas_pg->type = STRUCT_PAGE; cas_pg->index = 0; cas_pg->nr_vars = 1;
    cas_pg->values[0].i = 4;
    heap[5].ref = 1; heap[5].type = VM_PAGE; heap[5].page = cas_pg;

    assert(!PE_IsExistActivity(act_save));
    parts_activities_reconcile_legacy();
    assert(PE_IsExistActivity(act_save));
    assert(parts_has_activities());

    erased = NULL;
    assert(PE_ReleaseActivity(act_save, &erased));
    assert(!PE_IsExistActivity(act_save));
    free(erased);

    /* 3. Named recovery from CActivityDataList also creates activity handle */
    struct string *named = cstr_to_string("NamedFromPC");
    assert(!PE_IsExistActivity(named));
    parts_activity_recover_legacy_named(named);
    assert(PE_IsExistActivity(named));
    assert(PE_ReleaseActivity(named, NULL));

    /* 4. Binary PACT recovery binds matching nested component using local coordinates
     *    even under a parent with non-zero offset/Z, leaving controller & unrelated roots untouched. */
    struct parts *ctrl_root = parts_get(10);
    ctrl_root->origin_mode = 1;
    ctrl_root->local.z = 5; ctrl_root->local.pos.x = 40; ctrl_root->local.pos.y = 20;
    ctrl_root->global.z = 5; ctrl_root->global.pos.x = 40; ctrl_root->global.pos.y = 20;
    ctrl_stack.nr_controllers = 1; ctrl_stack.ids[0] = 10;

    struct parts *unrelated = parts_get(11);
    unrelated->origin_mode = 1;
    unrelated->local.z = 10; unrelated->local.pos.x = 0; unrelated->local.pos.y = 0;
    unrelated->global.z = 10; unrelated->global.pos.x = 0; unrelated->global.pos.y = 0;

    struct parts *nested_btn = parts_get(12);
    nested_btn->origin_mode = 1;
    nested_btn->local.z = 50; nested_btn->local.pos.x = 120; nested_btn->local.pos.y = 80;
    nested_btn->global.z = 55; nested_btn->global.pos.x = 160; nested_btn->global.pos.y = 100;
    nested_btn->parent = ctrl_root;
    TAILQ_INSERT_TAIL(&ctrl_root->children, nested_btn, child_list_entry);

    /* Minimal uncompressed binary PACT stream (version=1, flag=0, nr_parts=1, 1 State Part with 0 states) */
    uint8_t bin_buf[512];
    size_t bp = 0;
#define PUT_I32(v) do { int32_t _x = (v); memcpy(bin_buf + bp, &_x, 4); bp += 4; } while (0)
#define PUT_F32(v) do { float _f = (v); memcpy(bin_buf + bp, &_f, 4); bp += 4; } while (0)
#define PUT_B(v)   do { bin_buf[bp++] = (v) ? 1 : 0; } while (0)
#define PUT_STR(s) do { size_t _n = strlen(s) + 1; memcpy(bin_buf + bp, (s), _n); bp += _n; } while (0)
    PUT_I32(1); PUT_I32(0); PUT_I32(1); /* version=1, flag=0, nr_parts=1 */
    PUT_STR("BtnClose");                /* part name */
    PUT_I32(0);                         /* nr_children = 0 */
    for (int k = 0; k < 6; k++) PUT_B(0); /* 6 optional links absent */
    PUT_I32(1); PUT_B(1); PUT_B(1);     /* st0, editor_show=1, clickable=1 */
    PUT_F32(120.0f); PUT_F32(80.0f);    /* x=120, y=80 */
    PUT_I32(50); PUT_I32(1);            /* z=50, orig=1 */
    PUT_B(1); PUT_B(0);                 /* show, msgw */
    PUT_I32(255);                       /* alpha */
    PUT_I32(0); PUT_I32(0); PUT_I32(0); /* add rgb */
    PUT_I32(255); PUT_I32(255); PUT_I32(255); /* mul rgb */
    PUT_I32(0);                         /* draw_filter */
    PUT_F32(1.0f); PUT_F32(1.0f);       /* mag */
    PUT_F32(0.0f); PUT_F32(0.0f); PUT_F32(0.0f); /* rot */
    for (int i = 0; i < 11; i++) PUT_I32(0);
    PUT_B(0); PUT_I32(0); PUT_I32(0);
    PUT_I32(0);                         /* nv1 */
    PUT_I32(0); PUT_I32(0);
    for (int i = 0; i < 2 + 9; i++) { PUT_I32(0); PUT_I32(0); } /* 11 empty mlists */
    PUT_I32(0); PUT_I32(0);
    for (int i = 0; i < 5 + 1 + 4 + 1; i++) { PUT_I32(0); PUT_I32(0); } /* 11 empty mlists */
    PUT_I32(0); PUT_I32(0);             /* nv2, nv3 */
    for (int i = 0; i < 4; i++) PUT_B(0);
    for (int s = 0; s < 4; s++) PUT_I32(0); /* version < 3 sound ids */
    for (int i = 0; i < 4; i++) PUT_I32(0);
    PUT_I32(10); PUT_B(0); PUT_I32(0);  /* ck=10 (State Part), pix=0, nst=0 */
    PUT_I32(0); PUT_I32(0); PUT_I32(0); PUT_I32(0); /* n_close, n_intent, n_fmap, n_endkey */
#undef PUT_I32
#undef PUT_F32
#undef PUT_B
#undef PUT_STR

    struct string *bin_act = cstr_to_string("BinAct");
    assert(parse_binary_pact_stream_impl(bin_act, bin_buf, bp, true));
    assert(PE_IsExistActivity(bin_act));
    assert(PE_GetActivityPartsNumber(bin_act, cstr_to_string("BtnClose")) == 12);
    assert(PE_ReleaseActivity(bin_act, NULL));
    assert(parts_try_get(12) == NULL); /* matched nested button was released */
    assert(parts_try_get(10) != NULL); /* controller infra root preserved */
    assert(parts_try_get(11) != NULL); /* unrelated root preserved */
    free_string(bin_act);

    /* 5. Binary PACT with editor-hidden child before visible child aligns both without shifting */
    struct parts *panel_root = parts_get(20);
    panel_root->origin_mode = 1;
    panel_root->local.z = 30; panel_root->local.pos.x = 10; panel_root->local.pos.y = 15;
    panel_root->global = panel_root->local;
    struct parts *hidden_child = parts_get(21);
    hidden_child->origin_mode = 1;
    hidden_child->local.z = 31; hidden_child->local.pos.x = 5; hidden_child->local.pos.y = 5;
    hidden_child->local.show = false;
    hidden_child->parent = panel_root;
    TAILQ_INSERT_TAIL(&panel_root->children, hidden_child, child_list_entry);
    struct parts *vis_close = parts_get(22);
    vis_close->origin_mode = 1;
    vis_close->local.z = 32; vis_close->local.pos.x = 200; vis_close->local.pos.y = 10;
    vis_close->local.show = true;
    vis_close->parent = panel_root;
    TAILQ_INSERT_TAIL(&panel_root->children, vis_close, child_list_entry);

    uint8_t bin_buf2[1536];
    size_t bp2 = 0;
#define PUT_I32(v) do { int32_t _x = (v); memcpy(bin_buf2 + bp2, &_x, 4); bp2 += 4; } while (0)
#define PUT_F32(v) do { float _f = (v); memcpy(bin_buf2 + bp2, &_f, 4); bp2 += 4; } while (0)
#define PUT_B(v)   do { bin_buf2[bp2++] = (v) ? 1 : 0; } while (0)
#define PUT_STR(s) do { size_t _n = strlen(s) + 1; memcpy(bin_buf2 + bp2, (s), _n); bp2 += _n; } while (0)
#define PUT_EMPTY_PART_TAIL() do { \
    PUT_B(1); PUT_B(0); PUT_I32(255); \
    PUT_I32(0); PUT_I32(0); PUT_I32(0); \
    PUT_I32(255); PUT_I32(255); PUT_I32(255); \
    PUT_I32(0); PUT_F32(1.0f); PUT_F32(1.0f); \
    PUT_F32(0.0f); PUT_F32(0.0f); PUT_F32(0.0f); \
    for (int _i = 0; _i < 11; _i++) PUT_I32(0); \
    PUT_B(0); PUT_I32(0); PUT_I32(0); PUT_I32(0); PUT_I32(0); PUT_I32(0); \
    for (int _i = 0; _i < 11; _i++) { PUT_I32(0); PUT_I32(0); } \
    PUT_I32(0); PUT_I32(0); \
    for (int _i = 0; _i < 11; _i++) { PUT_I32(0); PUT_I32(0); } \
    PUT_I32(0); PUT_I32(0); \
    for (int _i = 0; _i < 4; _i++) PUT_B(0); \
    for (int _s = 0; _s < 4; _s++) PUT_I32(0); \
    for (int _i = 0; _i < 4; _i++) PUT_I32(0); \
    PUT_I32(10); PUT_B(0); PUT_I32(0); \
} while (0)
    PUT_I32(1); PUT_I32(0); PUT_I32(3); /* version=1, flag=0, nr_parts=3 */
    /* Part 0: PanelRoot with 2 children: HiddenPlaceholder, VisibleClose */
    PUT_STR("PanelRoot");
    PUT_I32(2); PUT_STR("HiddenPlaceholder"); PUT_STR("VisibleClose");
    for (int k = 0; k < 6; k++) PUT_B(0);
    PUT_I32(1); PUT_B(1); PUT_B(0);
    PUT_F32(10.0f); PUT_F32(15.0f); PUT_I32(30); PUT_I32(1);
    PUT_EMPTY_PART_TAIL();
    /* Part 1: HiddenPlaceholder (editor_show=0) */
    PUT_STR("HiddenPlaceholder");
    PUT_I32(0);
    for (int k = 0; k < 6; k++) PUT_B(0);
    PUT_I32(1); PUT_B(0); PUT_B(0);
    PUT_F32(5.0f); PUT_F32(5.0f); PUT_I32(31); PUT_I32(1);
    PUT_EMPTY_PART_TAIL();
    /* Part 2: VisibleClose (editor_show=1) */
    PUT_STR("VisibleClose");
    PUT_I32(0);
    for (int k = 0; k < 6; k++) PUT_B(0);
    PUT_I32(1); PUT_B(1); PUT_B(1);
    PUT_F32(200.0f); PUT_F32(10.0f); PUT_I32(32); PUT_I32(1);
    PUT_EMPTY_PART_TAIL();
    PUT_I32(0); PUT_I32(0); PUT_I32(0); PUT_I32(0);
#undef PUT_EMPTY_PART_TAIL
#undef PUT_I32
#undef PUT_F32
#undef PUT_B
#undef PUT_STR

    struct string *bin_act2 = cstr_to_string("BinActHidden");
    assert(parse_binary_pact_stream_impl(bin_act2, bin_buf2, bp2, true));
    assert(PE_GetActivityPartsNumber(bin_act2, cstr_to_string("PanelRoot")) == 20);
    assert(PE_GetActivityPartsNumber(bin_act2, cstr_to_string("HiddenPlaceholder")) == 21);
    assert(PE_GetActivityPartsNumber(bin_act2, cstr_to_string("VisibleClose")) == 22);
    assert(PE_ReleaseActivity(bin_act2, NULL));
    assert(parts_try_get(20) == NULL);
    assert(parts_try_get(21) == NULL);
    assert(parts_try_get(22) == NULL);
    free_string(bin_act2);

    free_string(act_save);
    free_string(named);
    printf("ACTIVITY_RECOVERY_OK\n");
    return 0;
}
"""
        sdl_cflags = subprocess.run(
            ["pkg-config", "--cflags", "sdl2"], capture_output=True, text=True
        ).stdout.split()
        if not sdl_cflags and Path("/usr/include/SDL2").is_dir():
            sdl_cflags = ["-I/usr/include/SDL2"]
        out = compile_and_run(
            c_code,
            extra_sources=[
                LIBSYS4_SRC / "ex.c",
                LIBSYS4_SRC / "buffer.c",
                LIBSYS4_SRC / "file.c",
                LIBSYS4_SRC / "hashtable.c",
                LIBSYS4_SRC / "string.c",
                LIBSYS4_SRC / "system.c",
                LIBSYS4_SRC / "utfsjis.c",
                LIBSYS4_SRC / "zlib.c",
            ],
            extra_flags=[
                f"-I{LIBSYS4_INC}",
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'src/parts'}",
                *sdl_cflags,
            ],
        )
        self.assertIn("ACTIVITY_RECOVERY_OK", out)

    def test_parts_native_v8_to_v11_activities_utf8_and_rollback(self):
        """Verify native Windows PartsEngine v8-v11 scenes & single parts (Issue #385):
        - v8 CActivityDataList + CActivityData (act_ver 2 without close_parts and act_ver 3 with close_parts)
        - v9 CGUIMultiTextBoxView 4x int32 padding
        - v10 CGUIControllerStack begin_input_refcount int32 before click_miss
        - v11 CGUIModel uint8 swipe_type in both PE_Load and PE_LoadPartsNative
        - CConstructionSprite ops 23 (AlphaBlendText) and 24 (OnlyAlphaText)
        - UTF-8 CJK detection (including mixed 2-byte UTF-8 symbols like '×') & GBK/SJIS transcoding
        - GBK preservation (no false UTF-8 transcoding on GBK strings like 0xC2 0xA9 '漏')
        - PE_LoadBackScene does not disturb live foreground activities
        - Two-pass rollback on truncated/corrupt v11 stream preserves live parts and activities
        """
        import re
        import struct
        import zlib

        def pack_i32(v: int) -> bytes:
            return struct.pack("<i", v)

        def pack_f32(v: float) -> bytes:
            return struct.pack("<f", v)

        def pack_u8(v: int) -> bytes:
            return struct.pack("<B", v)

        def pack_cstr(b: bytes) -> bytes:
            return b + b"\x00"

        def pack_empty_ml() -> bytes:
            return pack_i32(0) + pack_i32(0)

        def pack_char_prop_bgr() -> bytes:
            return (
                pack_i32(0) + pack_i32(20) + pack_i32(255) + pack_i32(255) + pack_i32(255)
                + pack_f32(0.0) + pack_f32(0.0)
                + pack_i32(0) + pack_i32(0) + pack_i32(0)
            )

        def pack_single_part(ver: int, ctype: int, swipe_type: int = 0,
                             mtb_text: bytes = b"", cproc_text: bytes = b"") -> bytes:
            out = bytearray()
            out += pack_i32(0) + pack_u8(1) + pack_u8(0)  # delegate, want_save, lock_input
            out += pack_f32(10.0) + pack_f32(20.0) + pack_i32(5) + pack_i32(1)
            out += pack_u8(1) + pack_u8(0)  # show, msg_win
            out += pack_i32(255)
            out += pack_i32(0) * 3 + pack_i32(255) * 3 + pack_i32(0)  # add, mul, draw_filter
            out += pack_f32(1.0) * 2 + pack_f32(0.0) * 3  # mag, rot
            out += pack_i32(0) * 4  # margin
            out += pack_i32(0) + pack_i32(0) + pack_i32(0) * 3 + pack_i32(0) + pack_i32(1)  # links, tex_filter
            out += pack_u8(0)  # mipmap
            out += pack_i32(1) + pack_i32(0)  # speedup_rate, parent_no
            out += pack_i32(0)  # nr_children
            out += pack_i32(0) + pack_i32(0)  # motion_time, motion_end_time
            out += pack_empty_ml() * 11
            out += pack_i32(0) + pack_i32(0)  # vib_off
            out += pack_empty_ml() * 11
            out += pack_i32(0) + pack_i32(0)  # paused_stacks
            out += pack_u8(1) + pack_u8(0) + pack_u8(0)  # clickable, pass_cursor, draggable
            if ver >= 11:
                out += pack_u8(swipe_type)
            out += pack_u8(0)  # pixel_decide
            if ver >= 4:
                out += pack_u8(0)  # pos_for_rate
            for _ in range(4):
                out += pack_cstr(b"")  # sound_names (v3+)
            out += pack_i32(1) * 4  # reset_timer
            out += pack_i32(ctype)
            if ctype == 7:  # CGUIMultiTextBoxView
                out += pack_i32(200) + pack_i32(80)
                out += pack_char_prop_bgr()
                out += pack_u8(0)  # read_only
                out += pack_cstr(mtb_text)
                out += pack_i32(128)  # max_len
                out += pack_i32(0) * 12  # colors
                out += pack_i32(0) + pack_i32(0)  # scroll_pos_x, y
                out += pack_cstr(b"")  # cg_name
                out += pack_i32(0) + pack_i32(2)  # char_space, line_space
                if ver >= 9:
                    out += pack_i32(4) + pack_i32(5) + pack_i32(6) + pack_i32(7)  # padding t/b/l/r
            elif ctype == 10:  # CLLParts
                out += pack_u8(1) + pack_i32(4)  # fallback, 4 states
                # state 0: empty CG
                out += pack_i32(11) + pack_cstr(b"") + pack_i32(0) + pack_i32(0) * 4
                # state 1: CConstructionSprite (18) with ops 23 & 24 if cproc_text given, else empty CG
                if cproc_text:
                    out += pack_i32(18) + pack_i32(3)
                    out += pack_i32(0) + pack_i32(64) + pack_i32(32)  # Create
                    for op_id in (23, 24):
                        out += pack_i32(op_id) + pack_i32(1) + pack_i32(2) + pack_cstr(cproc_text)
                        out += (
                            pack_i32(0) + pack_i32(16) + pack_i32(255) + pack_i32(255) + pack_i32(255)
                            + pack_f32(0.0) + pack_i32(0) + pack_i32(0) + pack_i32(0) + pack_f32(0.0)
                            + pack_i32(0) + pack_i32(0)
                        )
                    out += pack_i32(0) * 4  # surface_area
                else:
                    out += pack_i32(11) + pack_cstr(b"") + pack_i32(0) + pack_i32(0) * 4
                # states 2, 3: empty CG
                for _ in range(2):
                    out += pack_i32(11) + pack_cstr(b"") + pack_i32(0) + pack_i32(0) * 4
            return bytes(out)

        def pack_controller(ir: int, cid: int) -> bytes:
            return pack_i32(ir) + pack_i32(cid) + pack_u8(1) + pack_u8(0) + pack_i32(0) + pack_i32(0)

        def pack_scene(ver: int, parts_list, activities, click_miss: bytes = b"",
                       begin_input_ref: int = 1) -> bytes:
            out = bytearray()
            out += pack_i32(ver)
            out += pack_u8(0) + pack_i32(0) + pack_i32(0)  # is_motion, time, end
            out += pack_empty_ml() * 3
            out += pack_i32(0) * 3  # 3 paused stacks (v7+)
            if ver >= 10:
                out += pack_i32(begin_input_ref)
            out += pack_cstr(click_miss)
            out += pack_i32(0)  # clipper_cnt
            out += pack_i32(len(parts_list))
            for pno, pbytes in parts_list:
                out += pack_i32(1) + pack_i32(pno) + pbytes
            out += pack_i32(9001)  # active_ctrl_id
            out += pack_controller(9000, 9001)  # overlay
            out += pack_i32(1) + pack_controller(9002, 9003)  # 1 controller
            out += pack_i32(0) + pack_i32(0)  # 2 message queues
            out += pack_i32(len(activities))
            for act in activities:
                out += pack_cstr(act["name"])
                if ver >= 8:
                    out += pack_cstr(act.get("file", b""))
                    act_ver = act.get("act_ver", 3)
                    out += pack_i32(act_ver)
                    id_map = act.get("parts", [])
                    out += pack_i32(len(id_map))
                    for k, v in id_map:
                        out += pack_cstr(k) + pack_i32(v)
                    if act_ver >= 3:
                        cparts = act.get("close_parts", [])
                        out += pack_i32(len(cparts))
                        for cp in cparts:
                            out += pack_cstr(cp)
                    intents = act.get("intents", [])
                    out += pack_i32(len(intents))
                    for src_k, dests, itype in intents:
                        out += pack_cstr(src_k) + pack_i32(len(dests))
                        for d in dests:
                            out += pack_cstr(d)
                        out += pack_i32(itype)
                    ekeys = act.get("end_keys", [])
                    out += pack_i32(len(ekeys))
                    for ek in ekeys:
                        out += pack_i32(ek)
            return bytes(out)

        def to_c_iarray(cname: str, raw: bytes) -> str:
            comp = zlib.compress(raw, level=1)
            padded = comp + b"\x00" * ((4 - len(comp) % 4) % 4)
            words = [len(raw)] + [struct.unpack_from("<i", padded, i)[0] for i in range(0, len(padded), 4)]
            elems = ", ".join(str(w) for w in words)
            return f"static const int32_t {cname}[] = {{ {elems} }};\nstatic const int {cname}_len = {len(words)};\n"

        # 1. v8 scene (act_ver=2, no close_parts, 0-dest intent, 1-empty-dest intent, plus empty dynamic activity)
        v8_scene = pack_scene(
            8,
            [(1001, pack_single_part(8, 7, mtb_text=b"v8_box")), (1002, pack_single_part(8, 10))],
            [
                {"name": b"ActV8", "file": b"ActV8File", "act_ver": 2,
                 "parts": [(b"Root", 1001), (b"Btn", 1002)],
                 "intents": [(b"Btn", [], 2), (b"Root", [b""], 3)], "end_keys": [27]},
                {"name": b"EmptyV8", "file": b"", "act_ver": 2,
                 "parts": [], "intents": [], "end_keys": []},
            ],
            click_miss=b"miss_v8",
        )
        # 2. v9 scene (MultiTextBox padding)
        v9_scene = pack_scene(
            9,
            [(1001, pack_single_part(9, 7, mtb_text=b"v9_box"))],
            [],
            click_miss=b"miss_v9",
        )
        # 3. v10 scene (ControllerStack begin_input_refcount=2 before click_miss)
        v10_scene = pack_scene(
            10,
            [(1001, pack_single_part(10, 10))],
            [],
            click_miss=b"miss_v10",
            begin_input_ref=2,
        )
        # 4. v11 UTF-8 scene (swipe_type=3, MultiTextBox padding + UTF-8 '×' symbol, cproc ops 23/24, act_ver=3, refcount=0)
        u8_save = "セーブ".encode("utf-8")
        u8_root = "ルートパーツ".encode("utf-8")
        u8_back = "戻る".encode("utf-8")
        u8_mtb = "多行文本×测试".encode("utf-8")
        u8_cproc = "合成文字".encode("utf-8")
        v11_utf8_scene = pack_scene(
            11,
            [
                (1001, pack_single_part(11, 7, swipe_type=3, mtb_text=u8_mtb)),
                (1002, pack_single_part(11, 10, swipe_type=2, cproc_text=u8_cproc)),
            ],
            [{
                "name": u8_save,
                "file": u8_save,
                "act_ver": 3,
                "parts": [(u8_root, 1001), (u8_back, 1002)],
                "close_parts": [u8_back],
                "intents": [(u8_back, [b"destA", b"destB"], 1)],
                "end_keys": [2, 27, 32],
            }],
            click_miss=b"miss_v11",
            begin_input_ref=0,
        )
        # 5. v11 GBK scene (0xC2 0xA9 '漏' + GBK 'セーブ' must NOT be falsely detected as UTF-8)
        gbk_lou_and_save = b"\xc2\xa9" + "セーブ".encode("gbk")
        v11_gbk_scene = pack_scene(
            11,
            [(2001, pack_single_part(11, 7, swipe_type=1, mtb_text=gbk_lou_and_save))],
            [{"name": "セーブ".encode("gbk"), "file": b"", "act_ver": 3,
              "parts": [("戻る".encode("gbk"), 2001)], "close_parts": [], "intents": [], "end_keys": [27]}],
            click_miss=b"",
            begin_input_ref=1,
        )
        # 6. v11 BackScene (must not clobber foreground activities or input depth)
        v11_backscene = pack_scene(
            11,
            [(3001, pack_single_part(11, 10, swipe_type=1))],
            [{"name": b"BgOnlyAct", "file": b"", "act_ver": 3,
              "parts": [(b"BgPart", 3001)], "close_parts": [], "intents": [], "end_keys": [27]}],
            begin_input_ref=3,
        )
        # 7. v11 single-part UTF-8 payload for PE_LoadPartsNative
        v11_single_utf8 = pack_i32(11) + pack_single_part(11, 7, swipe_type=4, mtb_text=u8_mtb)
        # 8. Corrupt/truncated v11 payload (must fail Pass 1 and keep live state intact)
        v11_truncated = v11_utf8_scene[:-7]

        # Build clean harness combining real parts.c + texture.c + activity.c + save.c + iarray.c
        r03_src = (ROOT / "test/native/test_rance03_pc_save_regressions.py").read_text(encoding="utf-8")
        r03_pos = r03_src.index("def test_parts_native_scene_backscene_single_part_and_rollback")
        m_hdr = re.search(
            r'(#include <assert\.h>\n#include <stdbool\.h>\n.*?void parts_scrollbar_rebuild\(struct parts \*p\) \{ \(void\)p; \}\nbool parts_scrollbar_update\(struct parts \*p, int ms\) \{ \(void\)p;\(void\)ms; return false; \})',
            r03_src[r03_pos:],
            re.DOTALL,
        )
        assert m_hdr
        stubs = m_hdr.group(1)
        for pat in [
            r"void PE_ReleaseActivities\(void\) \{\}\n",
            r"bool parts_has_activities\(void\) \{ return false; \}\n",
            r"void parts_activities_save\(struct iarray_writer \*w\) \{ \(void\)w; \}\n",
            r"void parts_activities_load\(struct iarray_reader \*r, int v\) \{ \(void\)r; \(void\)v; \}\n",
            r"void parts_activities_reconcile_legacy\(void\) \{\}\n",
            r"struct parts_native_activity;\n",
            r"void parts_activities_restore_native\(const struct parts_native_activity \*a, int n\) \{ \(void\)a;\(void\)n; \}\n",
            r"void parts_activity_recover_legacy_named\(struct string \*name\) \{ \(void\)name; \}\n",
            r"int PE_GetSpecialComponentType\(.*?\n",
            r"void PE_SetSpecialComponentType\(.*?\n",
            r"void parts_activity_end_session\(void\) \{\}\n",
            r"void parts_activity_on_part_released\(int no\) \{ \(void\)no; \}\n",
        ]:
            stubs = re.sub(pat, "", stubs)

        self_src = Path(__file__).read_text(encoding="utf-8")
        m_t3 = re.search(r'#include "parts/activity\.c"\n(.*?)\nint main\(void\)', self_src, re.DOTALL)
        assert m_t3
        parts_c_txt = (ROOT / "src/parts/parts.c").read_text(encoding="utf-8")
        pe_stubs = "\n".join(
            line for line in m_t3.group(1).splitlines()
            if not (
                (mfn := re.match(r"^[a-zA-Z_][\w\s\*]*\b(PE_[A-Za-z0-9_]+)\s*\(", line))
                and re.search(r"\b" + re.escape(mfn.group(1)) + r"\s*\(", parts_c_txt)
            )
        )

        extra = r"""
#include "system4/ex.h"
#include "system4/utfsjis.h"
bool game_evenicle = false;
bool game_evenicle_rance = false;
bool game_evenicle_gaiden = false;
int mainex_v12_register(struct ex *e) { ex_free(e); return 2; }
int mainex_v12_register_at(int i, struct ex *e) { ex_free(e); return i; }
void mainex_v12_unregister_activity(int i) { (void)i; }
int ain_get_struct(struct ain *a, char *name) { (void)a;(void)name; return -1; }
char *gamedir_path_icase(const char *p) { (void)p; return NULL; }
const char *parts_utf8_to_cjk_literal_enc(const char *literal, bool gbk) { (void)gbk; return literal ? literal : ""; }
const char *parts_utf8_to_cjk_literal(const char *literal) { return literal ? literal : ""; }
int parts_scrollbar_range(struct parts_scrollbar *s) { (void)s; return 1; }
void parts_widget_create_deferred(struct parts *p, int t) { (void)p;(void)t; }
void parts_widget_end_batch(struct parts *p) { (void)p; }
bool parts_cp_add_v14(int parts_no, const struct parts_cp_v14 *src, int state) { (void)parts_no;(void)src;(void)state; return true; }
void parts_cp_set_last_fill_full_size(int parts_no, int state, bool full_size) { (void)parts_no;(void)state;(void)full_size; }
void PE_Parts_SetSoundName(int a, struct string *b, int c) { (void)a;(void)b;(void)c; }
struct flat_layer_state;
struct flat_timeline;
struct flat_emitter_birth;
struct flat_emitter_birth *parts_flat_get_emitter_birth(
    struct flat_layer_state *state, const struct flat_timeline *tl,
    int idx, int frame, unsigned inst, bool create) {
    (void)state;(void)tl;(void)idx;(void)frame;(void)inst;(void)create;
    return NULL;
}
"""

        arrays_c = (
            to_c_iarray("arr_v8", v8_scene)
            + to_c_iarray("arr_v9", v9_scene)
            + to_c_iarray("arr_v10", v10_scene)
            + to_c_iarray("arr_v11_utf8", v11_utf8_scene)
            + to_c_iarray("arr_v11_gbk", v11_gbk_scene)
            + to_c_iarray("arr_v11_back", v11_backscene)
            + to_c_iarray("arr_v11_single", v11_single_utf8)
            + to_c_iarray("arr_v11_trunc", v11_truncated)
        )

        body_c = (
            stubs + "\n" + extra + "\n"
            + '#include "hll/iarray.c"\n'
            + '#include "parts/parts.c"\n'
            + '#include "parts/texture.c"\n'
            + '#include "parts/activity.c"\n'
            + '#include "parts/save.c"\n'
            + pe_stubs + "\n"
            + arrays_c
            + r"""
static struct page *mk_iarr(const int32_t *w, int n) {
    struct page *pg = alloc_page(ARRAY_PAGE, AIN_ARRAY_INT, n);
    pg->a_type = AIN_ARRAY_INT;
    pg->array.rank = 1;
    for (int i = 0; i < n; i++) pg->values[i].i = w[i];
    return pg;
}

static struct string *u8_vm(const char *u8) {
    char *c = utf2cjk(u8, strlen(u8), sys4_text_is_gbk);
    struct string *s = make_string(c, strlen(c));
    free(c);
    return s;
}

int main(void) {
    sys4_text_is_gbk = true;
    PE_Init();

    /* 1. v8 scene (act_ver=2, no close_parts, 0-dest intent & 1-empty-dest intent, legacy input loader) */
    captured_legacy_input_calls = 0;
    captured_native_input_calls = 0;
    captured_native_input_depth = -1;
    struct page *pg = mk_iarr(arr_v8, arr_v8_len);
    assert(PE_Load(&pg));
    free_page(pg);
    assert(captured_click_miss && strcmp(captured_click_miss->text, "miss_v8") == 0);
    assert(captured_legacy_input_calls == 1 && captured_native_input_calls == 0);
    struct string *s_v8 = cstr_to_string("ActV8");
    struct string *s_v8_root = cstr_to_string("Root");
    struct string *s_btn = cstr_to_string("Btn");
    assert(PE_IsExistActivity(s_v8));
    assert(PE_NumofActivityParts(s_v8) == 2);
    assert(PE_GetActivityPartsNumber(s_v8, s_btn) == 1002);
    assert(PE_IsExistActivityIntentData(s_v8, s_btn));
    assert(PE_GetActivityIntentDataType(s_v8, s_btn) == 2);
    assert(PE_NumofActivityIntentDataDestination(s_v8, s_btn) == 0);
    assert(PE_IsExistActivityIntentData(s_v8, s_v8_root));
    assert(PE_GetActivityIntentDataType(s_v8, s_v8_root) == 3);
    assert(PE_NumofActivityIntentDataDestination(s_v8, s_v8_root) == 1);
    struct string *d_empty = PE_GetActivityIntentDataDestination(0, s_v8, s_v8_root);
    assert(strcmp(d_empty->text, "") == 0);
    free_string(d_empty);
    assert(PE_NumofActivityEndKey(s_v8) == 1 && PE_IsExistActivityEndKey(s_v8, 27));
    struct string *s_empty_v8 = cstr_to_string("EmptyV8");
    assert(PE_IsExistActivity(s_empty_v8) && PE_NumofActivityParts(s_empty_v8) == 0);
    free_string(s_empty_v8);
    free_string(s_v8); free_string(s_v8_root); free_string(s_btn);

    /* 2. v9 scene (MultiTextBox padding, legacy input loader) */
    pg = mk_iarr(arr_v9, arr_v9_len);
    assert(PE_Load(&pg));
    free_page(pg);
    assert(captured_click_miss && strcmp(captured_click_miss->text, "miss_v9") == 0);
    assert(captured_legacy_input_calls == 2 && captured_native_input_calls == 0);
    assert(!parts_has_activities()); /* empty CActivityDataList clears prior activities */

    /* 3. v10 scene (ControllerStack begin_input_refcount=2 restored via native depth loader) */
    PE_SetEnableInput(false);
    pg = mk_iarr(arr_v10, arr_v10_len);
    assert(PE_Load(&pg));
    free_page(pg);
    assert(captured_click_miss && strcmp(captured_click_miss->text, "miss_v10") == 0);
    assert(PE_IsEnableInput());
    assert(captured_legacy_input_calls == 2 && captured_native_input_calls == 1 && captured_native_input_depth == 2);

    /* 4. v11 UTF-8 scene in GBK VM mode (swipe_type, cproc 23/24, act_ver=3, refcount=0, mixed 2-byte UTF-8 '×') */
    captured_op_count = 0;
    pg = mk_iarr(arr_v11_utf8, arr_v11_utf8_len);
    assert(PE_Load(&pg));
    assert(captured_click_miss && strcmp(captured_click_miss->text, "miss_v11") == 0);
    assert(captured_legacy_input_calls == 2 && captured_native_input_calls == 2 && captured_native_input_depth == 0);
    struct parts *p1 = parts_try_get(1001);
    struct parts *p2 = parts_try_get(1002);
    assert(p1 && p1->swipe_type == 3);
    assert(p2 && p2->swipe_type == 2);
    struct string *exp_mtb = u8_vm("\xe5\xa4\x9a\xe8\xa1\x8c\xe6\x96\x87\xe6\x9c\xac\xc3\x97\xe6\xb5\x8b\xe8\xaf\x95");
    assert(p1->text_box_text && strcmp(p1->text_box_text->text, exp_mtb->text) == 0);
    free_string(exp_mtb);
    /* Verify cproc ops 23 & 24 decoded into PARTS_CP_ALPHA_BLEND_TEXT / PARTS_CP_ONLY_ALPHA_TEXT */
    assert(p2->states[0].type == PARTS_CONSTRUCTION_PROCESS);
    struct string *exp_cp = u8_vm("\xe5\x90\x88\xe6\x88\x90\xe6\x96\x87\xe5\xad\x97");
    int seen_ab = 0, seen_oa = 0;
    for (int i = 0; i < captured_op_count; i++) {
        struct parts_cp_op *op = &captured_ops[i];
        if (op->type == PARTS_CP_ALPHA_BLEND_TEXT) {
            assert(op->text.text && strcmp(op->text.text->text, exp_cp->text) == 0);
            seen_ab++;
        } else if (op->type == PARTS_CP_ONLY_ALPHA_TEXT) {
            assert(op->text.text && strcmp(op->text.text->text, exp_cp->text) == 0);
            seen_oa++;
        }
    }
    assert(seen_ab == 1 && seen_oa == 1);
    free_string(exp_cp);
    /* Verify v11 act_ver=3 activity restoration */
    struct string *s_save = u8_vm("\xe3\x82\xbb\xe3\x83\xbc\xe3\x83\x96");
    struct string *s_root = u8_vm("\xe3\x83\xab\xe3\x83\xbc\xe3\x83\x88\xe3\x83\x91\xe3\x83\xbc\xe3\x83\x84");
    struct string *s_back = u8_vm("\xe6\x88\xbb\xe3\x82\x8b");
    assert(PE_IsExistActivity(s_save));
    assert(PE_GetActivityPartsNumber(s_save, s_root) == 1001);
    assert(PE_GetActivityPartsNumber(s_save, s_back) == 1002);
    assert(PE_IsExistActivityCloseParts(s_save, s_back));
    assert(PE_IsExistActivityIntentData(s_save, s_back));
    assert(PE_GetActivityIntentDataType(s_save, s_back) == 1);
    assert(PE_NumofActivityIntentDataDestination(s_save, s_back) == 2);
    struct string *d0 = PE_GetActivityIntentDataDestination(0, s_save, s_back);
    struct string *d1 = PE_GetActivityIntentDataDestination(1, s_save, s_back);
    assert(strcmp(d0->text, "destA") == 0 && strcmp(d1->text, "destB") == 0);
    free_string(d0); free_string(d1);
    assert(PE_NumofActivityEndKey(s_save) == 3);
    assert(PE_IsExistActivityEndKey(s_save, 2) && PE_IsExistActivityEndKey(s_save, 27) && PE_IsExistActivityEndKey(s_save, 32));

    /* 5. BackScene v11 load must NOT clobber foreground activities or input depth */
    struct page *pg_bg = mk_iarr(arr_v11_back, arr_v11_back_len);
    assert(PE_LoadBackScene(&pg_bg));
    free_page(pg_bg);
    struct string *s_bg_act = cstr_to_string("BgOnlyAct");
    assert(!PE_IsExistActivity(s_bg_act));
    assert(PE_IsExistActivity(s_save) && PE_NumofActivityParts(s_save) == 2);
    assert(captured_legacy_input_calls == 2 && captured_native_input_calls == 2 && captured_native_input_depth == 0);
    free_string(s_bg_act);

    /* 6. Corrupt/truncated v11 load must fail & preserve live parts, activities, and input depth */
    struct page *pg_bad = mk_iarr(arr_v11_trunc, arr_v11_trunc_len);
    assert(!PE_Load(&pg_bad));
    free_page(pg_bad);
    assert(parts_try_get(1001) != NULL && parts_try_get(1001)->swipe_type == 3);
    assert(PE_IsExistActivity(s_save) && PE_NumofActivityParts(s_save) == 2);
    assert(captured_legacy_input_calls == 2 && captured_native_input_calls == 2 && captured_native_input_depth == 0);
    free_string(s_save); free_string(s_root); free_string(s_back);

    /* 7. UTF-8 -> SJIS transcoding when sys4_text_is_gbk = false */
    sys4_text_is_gbk = false;
    assert(PE_Load(&pg));
    free_page(pg);
    s_save = u8_vm("\xe3\x82\xbb\xe3\x83\xbc\xe3\x83\x96");
    s_back = u8_vm("\xe6\x88\xbb\xe3\x82\x8b");
    assert(PE_IsExistActivity(s_save));
    assert(PE_GetActivityPartsNumber(s_save, s_back) == 1002);
    free_string(s_save); free_string(s_back);

    /* 8. GBK v11 scene with 0xC2 0xA9 ('漏') must NOT be falsely transcoded as UTF-8 */
    sys4_text_is_gbk = true;
    pg = mk_iarr(arr_v11_gbk, arr_v11_gbk_len);
    assert(PE_Load(&pg));
    free_page(pg);
    struct parts *p2001 = parts_try_get(2001);
    assert(p2001 && p2001->swipe_type == 1 && p2001->text_box_text);
    assert((uint8_t)p2001->text_box_text->text[0] == 0xc2 && (uint8_t)p2001->text_box_text->text[1] == 0xa9);
    s_save = u8_vm("\xe3\x82\xbb\xe3\x83\xbc\xe3\x83\x96");
    assert(PE_IsExistActivity(s_save));
    free_string(s_save);

    /* 9. Single-part PE_LoadPartsNative v11 UTF-8 + swipe_type */
    struct page *pg_sp = mk_iarr(arr_v11_single, arr_v11_single_len);
    assert(PE_LoadPartsNative(4001, &pg_sp));
    free_page(pg_sp);
    struct parts *p4001 = parts_try_get(4001);
    assert(p4001 && p4001->swipe_type == 4);
    exp_mtb = u8_vm("\xe5\xa4\x9a\xe8\xa1\x8c\xe6\x96\x87\xe6\x9c\xac\xc3\x97\xe6\xb5\x8b\xe8\xaf\x95");
    assert(p4001->text_box_text && strcmp(p4001->text_box_text->text, exp_mtb->text) == 0);
    free_string(exp_mtb);

    PE_ClearBackScene();
    PE_ReleaseActivities();
    parts_release_all();
    printf("NATIVE_PE_V8_V11_OK\n");
    return 0;
}
"""
        )

        sdl_cflags = subprocess.run(
            ["pkg-config", "--cflags", "sdl2"], capture_output=True, text=True
        ).stdout.split()
        if not sdl_cflags and Path("/usr/include/SDL2").is_dir():
            sdl_cflags = ["-I/usr/include/SDL2"]
        out = compile_and_run(
            body_c,
            extra_sources=[
                LIBSYS4_SRC / "ex.c",
                LIBSYS4_SRC / "buffer.c",
                LIBSYS4_SRC / "hashtable.c",
                LIBSYS4_SRC / "string.c",
                LIBSYS4_SRC / "system.c",
                LIBSYS4_SRC / "utfsjis.c",
                LIBSYS4_SRC / "zlib.c",
            ],
            extra_flags=[
                "-DUSE_GLES",
                f"-I{LIBSYS4_INC}",
                f"-I{ROOT / 'include'}",
                f"-I{ROOT / 'src'}",
                f"-I{ROOT / 'src/parts'}",
                "-I/usr/include/cglm",
                *sdl_cflags,
            ],
            extra_libs=["-lSDL2"],
        )
        self.assertIn("NATIVE_PE_V8_V11_OK", out)

        # Also directly exercise real input.c parts_input_load_native_depth + PE_BeginInput/PE_EndInput
        fn_native_depth = extract_function("src/parts/input.c", "void parts_input_load_native_depth(")
        fn_begin_input = extract_function("src/parts/input.c", "void PE_BeginInput(")
        fn_end_input = extract_function("src/parts/input.c", "void PE_EndInput(")
        input_harness = (
            """
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
static bool parts_v2 = true;
bool parts_began_click = false;
static bool parts_input_enabled = true;
static int input_depth = 0;
static bool prev_clicking = true, prev_rclicking = true, prev_mclicking = true;
static bool whole_lclick_down = true, whole_rclick_down = true, whole_mclick_down = true;
static int clicked_parts = 7, click_down_parts = 7;
static uint64_t click_touch_press_id = 9;
static int reset_transient_calls = 0;
struct parts { int dummy; };
static struct parts *text_box_focus = NULL;
static void parts_clear_focus(int c) { (void)c; }
static void parts_set_focus(struct parts *p, bool f) { (void)p; (void)f; }
static void reset_whole_key_state(void) {}
static void swipe_state_reset(void) {}
static void drag_state_reset(void) {}
static void reset_transient_pointer_state(void) {
    reset_transient_calls++;
    prev_clicking = prev_rclicking = prev_mclicking = false;
    whole_lclick_down = whole_rclick_down = whole_mclick_down = false;
    clicked_parts = click_down_parts = 0;
    click_touch_press_id = 0;
}
static void PE_SetEnableInput(bool e) { parts_input_enabled = e; }
static void input_clear_idle_touch_hover(void) {}
"""
            + fn_native_depth + "\n" + fn_begin_input + "\n" + fn_end_input + "\n"
            + """
int main(void) {
    /* 1. Nested refcount=2 from runtime depth 0 restores began_click and survives one PE_EndInput */
    parts_input_enabled = false;
    parts_input_load_native_depth(2);
    assert(parts_input_enabled);
    assert(reset_transient_calls == 1 && !prev_clicking && clicked_parts == 0);
    assert(input_depth == 2 && parts_began_click);
    PE_EndInput();
    assert(input_depth == 1 && parts_began_click);
    PE_EndInput();
    assert(input_depth == 0 && !parts_began_click);

    /* 2. Zero refcount clears active input depth; negative refcount clamps to 0 */
    PE_BeginInput();
    assert(input_depth == 1 && parts_began_click);
    parts_input_load_native_depth(0);
    assert(input_depth == 0 && !parts_began_click);
    PE_BeginInput();
    parts_input_load_native_depth(-5);
    assert(input_depth == 0 && !parts_began_click);

    /* 3. Non-v2 mode preserves began_click boolean without leaking positive input_depth */
    parts_v2 = false;
    parts_input_load_native_depth(3);
    assert(input_depth == 0 && parts_began_click);
    parts_input_load_native_depth(0);
    assert(input_depth == 0 && !parts_began_click);

    printf("NATIVE_INPUT_DEPTH_OK\\n");
    return 0;
}
"""
        )
        out_input = compile_and_run(input_harness)
        self.assertIn("NATIVE_INPUT_DEPTH_OK", out_input)


class TestSwitchConfirmDialog(unittest.TestCase):
    def test_switch_confirm_dialog_utf8_cjk_controller_and_touch(self):
        vm_src = (ROOT / "src/vm.c").read_text(encoding="utf-8")
        self.assertIn("switch_menu4_confirm_dialog(", vm_src)
        self.assertIn("switch_menu4_info_dialog(", vm_src)
        self.assertIn("input_reset_after_runtime_menu()", vm_src)
        vm_ok_cancel = vm_src.split("case SYS_MSGBOX_OK_CANCEL:", 1)[1].split("case SYS_RESUME_SAVE:", 1)[0]
        self.assertIn('WARNING("Error displaying Switch confirmation overlay");\n\t\t\tresult = 0;', vm_ok_cancel)

        menu35_src = (REPO / "xsystem35/src/menu.c").read_text(encoding="utf-8")
        self.assertIn("switch_menu35_confirm_dialog(", menu35_src)
        confirm35 = menu35_src.split("static bool confirm_lose_progress(", 1)[1].split("#else", 1)[0]
        self.assertIn("return false;", confirm35)
        self.assertNotIn("return true;", confirm35)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
            (mock / "SDL.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define SDLCALL
#define SDL_MAJOR_VERSION 2
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_strlcpy(out, in, size) snprintf(out, size, "%s", in)
#define SDL_PIXELFORMAT_RGBA32 1
#define SDL_TEXTUREACCESS_STREAMING 1
#define SDL_BUTTON_LEFT 1
#define SDL_TOUCH_MOUSEID ((Uint32)-1)
#define SDL_MOUSE_TOUCHID ((SDL_TouchID)-1)
typedef uint8_t Uint8;
typedef uint32_t Uint32;
typedef int16_t Sint16;
typedef int64_t SDL_TouchID;
typedef int64_t SDL_FingerID;
typedef int32_t SDL_JoystickID;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_GameController SDL_GameController;
typedef int SDL_GameControllerButton;
typedef int SDL_GameControllerAxis;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { uint8_t r, g, b, a; } SDL_Color;
typedef struct { Uint32 type; SDL_TouchID touchId; SDL_FingerID fingerId; float x, y; } SDL_TouchFingerEvent;
typedef struct { Uint32 type; Uint32 windowID; Uint32 which; Uint8 button; int x, y; } SDL_MouseButtonEvent;
typedef struct { uint32_t format; } SDL_PixelFormat;
typedef struct { int w, h, pitch; void *pixels; SDL_PixelFormat *format; } SDL_Surface;
typedef struct { Uint32 type; Uint8 event; } SDL_WindowEvent;
typedef union {
    Uint32 type;
    SDL_WindowEvent window;
    SDL_TouchFingerEvent tfinger;
    SDL_MouseButtonEvent button;
} SDL_Event;
typedef int (*SDL_EventFilter)(void *userdata, SDL_Event *event);
enum {
    SDL_QUIT = 1, SDL_APP_WILLENTERBACKGROUND, SDL_APP_DIDENTERBACKGROUND,
    SDL_RENDER_DEVICE_RESET, SDL_WINDOWEVENT = 50,
    SDL_KEYDOWN = 100, SDL_MOUSEBUTTONDOWN = 104, SDL_MOUSEBUTTONUP = 105, SDL_MOUSEWHEEL = 110,
    SDL_JOYAXISMOTION = 200, SDL_JOYBUTTONUP = 210,
    SDL_CONTROLLERAXISMOTION = 300, SDL_CONTROLLERBUTTONUP = 310,
    SDL_FINGERDOWN = 400, SDL_FINGERUP = 401, SDL_FINGERMOTION = 402
};
enum {
    SDL_WINDOWEVENT_EXPOSED = 1, SDL_WINDOWEVENT_RESIZED,
    SDL_WINDOWEVENT_SIZE_CHANGED, SDL_WINDOWEVENT_RESTORED
};
enum {
    SDL_SCANCODE_UP = 1, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_F1, SDL_NUM_SCANCODES = 16
};
const Uint8 *SDL_GetKeyboardState(int *numkeys);
Uint32 SDL_GetMouseState(int *x, int *y);
int SDL_GetNumTouchDevices(void);
SDL_TouchID SDL_GetTouchDevice(int index);
int SDL_GetNumTouchFingers(SDL_TouchID touchID);
bool SDL_HasEvent(Uint32 type);
void SDL_PumpEvents(void);
void SDL_FilterEvents(SDL_EventFilter filter, void *userdata);
void SDL_Delay(Uint32 ms);
SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 flags, int w, int h, int d, Uint32 fmt);
void SDL_FreeSurface(SDL_Surface *s);
Uint32 SDL_MapRGBA(const SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a);
int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rect, Uint32 color);
SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, Uint32 fmt, int acc, int w, int h);
int SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *rect, const void *pixels, int pitch);
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s);
int SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 a, Uint8 b, Uint8 c, Uint8 d);
int SDL_RenderClear(SDL_Renderer *r);
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h);
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h);
int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d);
void SDL_RenderPresent(SDL_Renderer *r);
void SDL_DestroyTexture(SDL_Texture *t);
SDL_Window *SDL_GetKeyboardFocus(void);
SDL_Window *SDL_GetMouseFocus(void);
SDL_Window *SDL_GetWindowFromID(Uint32 id);
SDL_Renderer *SDL_GetRenderer(SDL_Window *w);
void SDL_GetWindowSize(SDL_Window *w, int *ww, int *wh);
""",
                encoding="utf-8",
            )
            (mock / "switch.h").write_text(
                r"""#pragma once
#include <stdint.h>
#include <stddef.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { int unused; } PadState;
enum {
    HidNpadButton_A = 1ULL << 0,
    HidNpadButton_B = 1ULL << 1,
    HidNpadButton_X = 1ULL << 2,
    HidNpadButton_L = 1ULL << 6,
    HidNpadButton_R = 1ULL << 7,
    HidNpadButton_Left = 1ULL << 12,
    HidNpadButton_Up = 1ULL << 13,
    HidNpadButton_Right = 1ULL << 14,
    HidNpadButton_Down = 1ULL << 15,
    HidNpadButton_StickLLeft = 1ULL << 16,
    HidNpadButton_StickLUp = 1ULL << 17,
    HidNpadButton_StickLRight = 1ULL << 18,
    HidNpadButton_StickLDown = 1ULL << 19,
    HidNpadButton_StickRLeft = 1ULL << 20,
    HidNpadButton_StickRUp = 1ULL << 21,
    HidNpadButton_StickRRight = 1ULL << 22,
    HidNpadButton_StickRDown = 1ULL << 23,
    HidNpadButton_LeftSL = 1ULL << 24,
    HidNpadButton_LeftSR = 1ULL << 25,
    HidNpadButton_RightSL = 1ULL << 26,
    HidNpadButton_RightSR = 1ULL << 27,
    HidNpadStyleTag_NpadJoyLeft = 1,
    HidNpadStyleTag_NpadJoyRight = 2,
    PlServiceType_User = 0,
    PlSharedFontType_Standard = 0,
    PlSharedFontType_ChineseSimplified = 1,
    PlSharedFontType_ExtChineseSimplified = 2,
    PlSharedFontType_ChineseTraditional = 3,
    PlSharedFontType_KO = 4,
    PlSharedFontType_Total = 6
};
#define R_SUCCEEDED(r) ((r) == 0)
typedef int Result;
typedef struct { const unsigned char *address; size_t size; } PlFontData;
void padInitializeDefault(PadState *pad);
void padUpdate(PadState *pad);
u64 padGetButtons(const PadState *pad);
u32 padGetStyleSet(const PadState *pad);
Result plInitialize(int service);
Result plGetSharedFontByType(PlFontData *font, int type);
void plExit(void);
""",
                encoding="utf-8",
            )
            (mock / "ft2build.h").write_text('#pragma once\n#define FT_FREETYPE_H "ft_mock.h"\n', encoding="utf-8")
            (mock / "ft_mock.h").write_text(
                r"""#pragma once
#include <stddef.h>
#define FREETYPE_MAJOR 2
#define FT_LOAD_RENDER 0
typedef struct { unsigned rows, width; int pitch; unsigned char *buffer; } FT_Bitmap;
typedef struct { int x, y; } FT_Vector;
typedef struct { FT_Bitmap bitmap; int bitmap_left, bitmap_top; FT_Vector advance; } FT_GlyphSlotRec, *FT_GlyphSlot;
typedef struct { FT_GlyphSlot glyph; int id; } FT_FaceRec, *FT_Face;
typedef void *FT_Library;
int FT_Init_FreeType(FT_Library *lib);
int FT_Done_FreeType(FT_Library lib);
int FT_New_Face(FT_Library lib, const char *path, long idx, FT_Face *face);
int FT_New_Memory_Face(FT_Library lib, const unsigned char *data, long size, long idx, FT_Face *face);
int FT_Done_Face(FT_Face face);
int FT_Set_Pixel_Sizes(FT_Face face, unsigned w, unsigned h);
unsigned int FT_Get_Char_Index(FT_Face face, unsigned long code);
int FT_Load_Char(FT_Face face, unsigned long code, int flags);
""",
                encoding="utf-8",
            )
            exe = root / "test_dialog"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    '-DALICEHUB_ENGINE="xsystem4"',
                    "-I", str(mock), "-I", str(SWITCH_HUB),
                    str(SWITCH_HUB / "runtime_menu.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "runtime_menu.h"
#include "runtime_capture.h"
#include "controller_runtime.h"
#include <switch.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    u64 buttons;
    bool has_event;
    SDL_Event event;
} Step;

static const Step *steps;
static size_t step_count, step_pos;
static u64 cur_buttons;
static bool cur_has_event;
static SDL_Event cur_event;
static Uint8 key_state[SDL_NUM_SCANCODES];
static SDL_PixelFormat mock_fmt;
static FT_GlyphSlotRec primary_slot = { .advance = { 10 << 6, 0 } };
static FT_GlyphSlotRec cjk_slot = { .advance = { 18 << 6, 0 } };
static FT_FaceRec primary_face = { .glyph = &primary_slot, .id = 1 };
static FT_FaceRec cjk_face = { .glyph = &cjk_slot, .id = 2 };
static int cjk_glyph_hits = 0;
static int release_touch_calls = 0;

void padInitializeDefault(PadState *pad) { (void)pad; }
void padUpdate(PadState *pad) {
    (void)pad;
    if (step_pos < step_count) {
        cur_buttons = steps[step_pos].buttons;
        cur_has_event = steps[step_pos].has_event;
        cur_event = steps[step_pos].event;
        step_pos++;
    } else {
        cur_buttons = 0;
        cur_has_event = false;
    }
}
u64 padGetButtons(const PadState *pad) { (void)pad; return cur_buttons; }
u32 padGetStyleSet(const PadState *pad) { (void)pad; return 0; }
const Uint8 *SDL_GetKeyboardState(int *n) { if (n) *n = SDL_NUM_SCANCODES; return key_state; }
Uint32 SDL_GetMouseState(int *x, int *y) { (void)x;(void)y; return 0; }
int SDL_GetNumTouchDevices(void) { return 0; }
SDL_TouchID SDL_GetTouchDevice(int i) { (void)i; return 0; }
int SDL_GetNumTouchFingers(SDL_TouchID t) { (void)t; return 0; }
bool SDL_HasEvent(Uint32 type) { (void)type; return false; }
void SDL_PumpEvents(void) {}
void SDL_FilterEvents(SDL_EventFilter f, void *u) {
    if (cur_has_event && f) {
        SDL_Event ev = cur_event;
        cur_has_event = false;
        f(u, &ev);
    }
}
void SDL_Delay(Uint32 ms) { (void)ms; }
SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 fl, int w, int h, int d, Uint32 fm) {
    (void)fl;(void)d;(void)fm;
    SDL_Surface *s = calloc(1, sizeof(*s));
    s->w = w; s->h = h; s->pitch = w * 4; s->format = &mock_fmt;
    s->pixels = calloc((size_t)w * (size_t)h, 4);
    return s;
}
void SDL_FreeSurface(SDL_Surface *s) { if (s) { free(s->pixels); free(s); } }
Uint32 SDL_MapRGBA(const SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    (void)fmt; return ((Uint32)a << 24) | ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}
int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rc, Uint32 col) { (void)dst;(void)rc;(void)col; return 0; }
SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, Uint32 fmt, int acc, int w, int h) { (void)r;(void)fmt;(void)acc;(void)w;(void)h; return NULL; }
int SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *rect, const void *pixels, int pitch) { (void)t;(void)rect;(void)pixels;(void)pitch; return 0; }
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s) { (void)r;(void)s; return NULL; }
int SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 a, Uint8 b, Uint8 c, Uint8 d) { (void)r;(void)a;(void)b;(void)c;(void)d; return 0; }
int SDL_RenderClear(SDL_Renderer *r) { (void)r; return 0; }
static int mock_win_present = 0;
static int mock_logical_w = 640, mock_logical_h = 360;
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h) { (void)r; if (w) *w = mock_logical_w; if (h) *h = mock_logical_h; }
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h) { (void)r; if (w) *w = 1280; if (h) *h = 720; return 0; }
int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d) { (void)r;(void)t;(void)s;(void)d; return 0; }
void SDL_RenderPresent(SDL_Renderer *r) { (void)r; }
void SDL_DestroyTexture(SDL_Texture *t) { (void)t; }
SDL_Window *SDL_GetKeyboardFocus(void) { return mock_win_present ? (SDL_Window *)1 : NULL; }
SDL_Window *SDL_GetMouseFocus(void) { return NULL; }
SDL_Window *SDL_GetWindowFromID(Uint32 id) { (void)id; return NULL; }
SDL_Renderer *SDL_GetRenderer(SDL_Window *w) { return w ? (SDL_Renderer *)1 : NULL; }
void SDL_GetWindowSize(SDL_Window *w, int *ww, int *wh) { (void)w; if (ww) *ww = 1280; if (wh) *wh = 720; }

static const unsigned char dummy_font_mem[4] = {1, 2, 3, 4};
int FT_Init_FreeType(FT_Library *lib) { *lib = (void *)1; return 0; }
int FT_Done_FreeType(FT_Library lib) { (void)lib; return 0; }
int FT_New_Face(FT_Library lib, const char *p, long i, FT_Face *f) { (void)lib;(void)p;(void)i; *f = &primary_face; return 0; }
int FT_New_Memory_Face(FT_Library lib, const unsigned char *d, long s, long i, FT_Face *f) { (void)lib;(void)d;(void)s;(void)i; *f = &cjk_face; return 0; }
int FT_Done_Face(FT_Face f) { (void)f; return 0; }
int FT_Set_Pixel_Sizes(FT_Face f, unsigned w, unsigned h) { (void)f;(void)w;(void)h; return 0; }
unsigned int FT_Get_Char_Index(FT_Face f, unsigned long code) {
    /* Primary face lacks CJK (> 0x2000); Switch shared CJK fallback supplies them. */
    if (f == &primary_face) return code < 0x2000 ? 1u : 0u;
    if (f == &cjk_face) return 1u;
    return 0u;
}
int FT_Load_Char(FT_Face f, unsigned long code, int flags) {
    (void)flags;
    if (f == &cjk_face && code >= 0x4E00)
        cjk_glyph_hits++;
    return 0;
}
Result plInitialize(int service) { (void)service; return 0; }
Result plGetSharedFontByType(PlFontData *font, int type) {
    if (type == PlSharedFontType_ChineseSimplified) {
        font->address = dummy_font_mem;
        font->size = sizeof(dummy_font_mem);
        return 0;
    }
    return 1;
}
void plExit(void) {}
bool switch_capture_write(const char *d, const char *e, time_t t,
                          bool (*fn)(void *, const char *), void *c, char *f, size_t sz) {
    (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true;
}
void switch_controls_release_touch(void) { release_touch_calls++; }

static bool h_present(void *ctx, SDL_Surface *panel) { (void)ctx;(void)panel; return true; }
static bool h_capture(void *ctx, const char *path) { (void)ctx;(void)path; return true; }
static size_t h_options(void *ctx, bool m, SwitchMenuRow rows[SWITCH_MENU_ROWS]) { (void)ctx;(void)m;(void)rows; return 0; }
static void h_activate(void *ctx, int a, int d, char s[SWITCH_MENU_STATUS]) { (void)ctx;(void)a;(void)d;(void)s; }

int main(void)
{
    SwitchMenu menu = {
        .font = "romfs:/fonts/VL-Gothic-Regular.ttf",
        .capture_extension = "png",
        .present = h_present,
        .capture = h_capture,
        .options = h_options,
        .activate = h_activate,
    };
    const char *dohna_msg = "\xe8\xa6\x81\xe5\x9b\x9e\xe5\x88\xb0\xe6\xa0\x87\xe9\xa2\x98\xe7\x95\x8c\xe9\x9d\xa2\xe5\x90\x97\xef\xbc\x9f\n\xe2\x80\xbb\xe6\x9c\xaa\xe4\xbf\x9d\xe5\xad\x98\xe7\x9a\x84\xe6\x95\xb0\xe6\x8d\xae\xe5\xb0\x86\xe4\xb8\xa2\xe5\xa4\xb1";
    bool confirmed = false;

    /* 1. Held A on open is ignored until neutral, then A confirms default OK */
    const Step s1[] = {
        { HidNpadButton_A, false, {0} }, /* initial read_input before loop */
        { HidNpadButton_A, false, {0} }, /* still held -> not neutral */
        { 0, false, {0} },               /* neutral latch */
        { HidNpadButton_A, false, {0} }, /* confirm OK */
        { 0, false, {0} },               /* neutral drain on close */
    };
    steps = s1; step_count = SDL_arraysize(s1); step_pos = 0;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == true);
    assert(cjk_glyph_hits > 0); /* Verified UTF-8 CJK glyphs routed through Switch shared fallback! */

    /* 2. Left -> Cancel, A confirms Cancel (confirmed == false) */
    const Step s2[] = {
        { 0, false, {0} },
        { 0, false, {0} },
        { HidNpadButton_Left, false, {0} },
        { 0, false, {0} },
        { HidNpadButton_A, false, {0} },
        { 0, false, {0} },
    };
    steps = s2; step_count = SDL_arraysize(s2); step_pos = 0;
    confirmed = true;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == false);

    /* 3. B immediately cancels */
    const Step s3[] = {
        { 0, false, {0} },
        { 0, false, {0} },
        { HidNpadButton_B, false, {0} },
        { 0, false, {0} },
    };
    steps = s3; step_count = SDL_arraysize(s3); step_pos = 0;
    confirmed = true;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == false);

    /* 4. Touchscreen tap on OK button (center of {340, 268, 224, 46} -> x=452/640=0.706, y=291/360=0.808) */
    SDL_Event td_ok = {0};
    td_ok.tfinger.type = SDL_FINGERDOWN; td_ok.tfinger.x = 0.706f; td_ok.tfinger.y = 0.808f;
    SDL_Event tu_ok = {0};
    tu_ok.tfinger.type = SDL_FINGERUP;   tu_ok.tfinger.x = 0.706f; tu_ok.tfinger.y = 0.808f;
    const Step s4[] = {
        { 0, false, {0} },    /* pre-loop */
        { 0, false, {0} },    /* neutral latch */
        { 0, true, td_ok },   /* touch down on OK */
        { 0, true, tu_ok },   /* touch up on OK -> confirm! */
        { 0, false, {0} },    /* neutral close */
    };
    steps = s4; step_count = SDL_arraysize(s4); step_pos = 0;
    confirmed = false;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == true);

    /* 5. Touchscreen tap on Cancel button (center of {76, 268, 224, 46} -> x=188/640=0.294, y=291/360=0.808) */
    SDL_Event td_can = {0};
    td_can.tfinger.type = SDL_FINGERDOWN; td_can.tfinger.x = 0.294f; td_can.tfinger.y = 0.808f;
    SDL_Event tu_can = {0};
    tu_can.tfinger.type = SDL_FINGERUP;   tu_can.tfinger.x = 0.294f; tu_can.tfinger.y = 0.808f;
    const Step s5[] = {
        { 0, false, {0} },
        { 0, false, {0} },
        { 0, true, td_can },
        { 0, true, tu_can },
        { 0, false, {0} },
    };
    steps = s5; step_count = SDL_arraysize(s5); step_pos = 0;
    confirmed = true;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == false);

    /* 5b. Press on Cancel, drag onto OK and lift (+ synthetic SDL_TOUCH_MOUSEID up) must NOT confirm OK! */
    SDL_Event syn_up = {0};
    syn_up.button.type = SDL_MOUSEBUTTONUP;
    syn_up.button.button = SDL_BUTTON_LEFT;
    syn_up.button.which = SDL_TOUCH_MOUSEID;
    syn_up.button.x = 900; syn_up.button.y = 580;
    const Step s5b[] = {
        { 0, false, {0} },
        { 0, false, {0} },
        { 0, true, td_can }, /* press Cancel */
        { 0, true, tu_ok },  /* lift on OK -> mismatch, must NOT confirm! */
        { 0, true, syn_up }, /* synthetic mouseup from touch -> must be ignored! */
        { HidNpadButton_B, false, {0} }, /* still open; B cancels */
        { 0, false, {0} },
    };
    steps = s5b; step_count = SDL_arraysize(s5b); step_pos = 0;
    confirmed = true;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == false);

    /* 5c. 4:3 SDL logical renderer (640x480 inside 1280x720 window): touch is already in logical space!
     * Panel (640x360) is letterboxed vertically at y=[60..420] inside 640x480.
     * OK button right area is x=550, panel_y=291 -> logical (550, 351) -> nx=550/640=0.8594, ny=351/480=0.7313. */
    mock_win_present = 1;
    mock_logical_w = 640;
    mock_logical_h = 480;
    SDL_Event td_ok43 = {0};
    td_ok43.tfinger.type = SDL_FINGERDOWN; td_ok43.tfinger.x = 550.0f / 640.0f; td_ok43.tfinger.y = 351.0f / 480.0f;
    SDL_Event tu_ok43 = {0};
    tu_ok43.tfinger.type = SDL_FINGERUP;   tu_ok43.tfinger.x = 550.0f / 640.0f; tu_ok43.tfinger.y = 351.0f / 480.0f;
    const Step s5c[] = {
        { 0, false, {0} },
        { 0, false, {0} },
        { 0, true, td_ok43 },
        { 0, true, tu_ok43 },
        { 0, false, {0} },
    };
    steps = s5c; step_count = SDL_arraysize(s5c); step_pos = 0;
    confirmed = false;
    assert(switch_menu_confirm_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK", "Cancel", &confirmed));
    assert(confirmed == true);
    mock_win_present = 0;

    /* 6. Info dialog closes on A */
    const Step s6[] = {
        { 0, false, {0} },
        { 0, false, {0} },
        { HidNpadButton_A, false, {0} },
        { 0, false, {0} },
    };
    steps = s6; step_count = SDL_arraysize(s6); step_pos = 0;
    assert(switch_menu_info_dialog(&menu, NULL, "xsystem4", dohna_msg, "OK"));
    assert(release_touch_calls == 8);
    printf("SWITCH_CONFIRM_OK\n");
    return 0;
}
""",
                text=True, check=True,
            )
            res = subprocess.run([str(exe)], capture_output=True, text=True, check=True)
            self.assertIn("SWITCH_CONFIRM_OK", res.stdout)


if __name__ == "__main__":
    unittest.main()
