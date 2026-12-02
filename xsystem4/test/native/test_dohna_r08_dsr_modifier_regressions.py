#!/usr/bin/env python3
"""Host native regression tests for Dohna Dohna (#194), Dai Sengoku Rance
system menu hack, and cross-engine modifier config/sticky-lock fixes."""

from pathlib import Path
import os
import subprocess
import tempfile
import unittest

from test_modifier_injected_key_regressions import extract_function

REPO_ROOT = Path(__file__).resolve().parents[3]
XSYS4_SRC = REPO_ROOT / "xsystem4" / "src"
CJSON_C = REPO_ROOT / "xsystem4" / "subprojects" / "libsys4" / "src" / "cJSON.c"
if not CJSON_C.exists():
    CJSON_C = REPO_ROOT / "xsystem35" / "src" / "cJSON.c"
CJSON_INC = CJSON_C.parent


def _compile_and_run(source: str, extra_sources=(), extra_cflags=(), extra_ldflags=()):
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = Path(tmp)
        c_file = tmp_path / "harness.c"
        exe = tmp_path / "harness"
        c_file.write_text(source, encoding="utf-8")
        cmd = [
            os.environ.get("CC", "cc"),
            "-Wall",
            "-Wextra",
            "-Wno-unused-function",
            "-Wno-unused-parameter",
            *extra_cflags,
            str(c_file),
            *(str(s) for s in extra_sources),
            *extra_ldflags,
            "-o",
            str(exe),
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([str(exe)], cwd=tmp_path, check=True)


class DohnaR08DsrModifierRegressions(unittest.TestCase):
    def test_parts_message_type_v12_shader_and_read_color_cleanup(self):
        fn_v12 = extract_function("src/parts/message.c", "message_type_v12")
        harness = (
            r"""
#include <assert.h>
#include <stdlib.h>

enum {
	PARTS_MSG_MOUSE_ENTER = 0,
	PARTS_MSG_MOUSE_MOVE = 1,
	PARTS_MSG_MOUSE_LEAVE = 2,
	PARTS_MSG_MOUSE_WHEEL = 3,
	PARTS_MSG_MOUSE_CLICK = 4,
	PARTS_MSG_MOUSE_ON = 5,
	PARTS_MSG_DRAG_BEGIN = 6,
	PARTS_MSG_DRAGGING = 7,
	PARTS_MSG_DRAG_END = 8,
	PARTS_MSG_DROP_ENTER = 9,
	PARTS_MSG_DROP_ON = 10,
	PARTS_MSG_DROPPED = 11,
	PARTS_MSG_DROP_LEAVE = 12,
	PARTS_MSG_KEY_TRIGGER = 13,
	PARTS_MSG_KEY_DOWN = 14,
	PARTS_MSG_KEY_UP = 15,
	PARTS_MSG_KEY_PRESS = 16,
	PARTS_MSG_FOCUS_IN = 17,
	PARTS_MSG_FOCUS_OUT = 18,
	PARTS_MSG_CHECK_CHANGED = 19,
	PARTS_MSG_SCROLL = 20,
	PARTS_MSG_RADIO_BUTTON_BOX = 21,
	PARTS_MSG_TEXT_CHANGED = 22,
	PARTS_MSG_TEXT_FIXED = 23,
	PARTS_MSG_SWIPE_BEGIN = 24,
	PARTS_MSG_SWIPING = 25,
	PARTS_MSG_SWIPE_END = 26,
};
#define VM_ERROR(...) abort()
"""
            + fn_v12
            + r"""
int main(void) {
	assert(message_type_v12(PARTS_MSG_KEY_TRIGGER) == 15);
	assert(message_type_v12(PARTS_MSG_KEY_DOWN) == 16);
	assert(message_type_v12(PARTS_MSG_KEY_PRESS) == 17);
	assert(message_type_v12(PARTS_MSG_KEY_UP) == 18);
	assert(message_type_v12(PARTS_MSG_FOCUS_IN) == 19);
	assert(message_type_v12(PARTS_MSG_FOCUS_OUT) == 20);
	return 0;
}
"""
        )
        _compile_and_run(harness)

        shader_bytes = (REPO_ROOT / "xsystem4" / "shaders" / "parts.f.glsl").read_bytes()
        self.assertIn(b"\r\n", shader_bytes, "parts.f.glsl should preserve CRLF line endings")
        self.assertIn(
            b"clamp(tex_color.rgb * multiply_color + add_color, 0.0, 1.0)",
            shader_bytes,
        )

        save_c = (XSYS4_SRC / "parts" / "save.c").read_text(encoding="utf-8")
        self.assertIn("parts->message_box->use_read_color = false;", save_c)

        sb_c = (XSYS4_SRC / "parts" / "scrollbar.c").read_text(encoding="utf-8")
        self.assertIn("if (s->pressed == 3 && s->hovered == 2)", sb_c)

        input_c = (XSYS4_SRC / "parts" / "input.c").read_text(encoding="utf-8")
        self.assertIn("if (clickable && (!parts_v2 || parts->delegate_index >= 0))", input_c)

    def test_dohna_battle_context_title_screen_and_forbidden_items_real_c(self):
        fn_bc = extract_function("src/modifier.c", "vm_dd_get_battle_context_slot")
        fn_forbid = extract_function("src/modifier.c", "vm_dd_is_forbidden_item_utf8")
        fn_title = extract_function("src/modifier.c", "vm_dd_is_on_title_screen")

        harness = (
            r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

struct page { int dummy; };
struct ain_function { const char *name; };
struct ain { int nr_functions; struct ain_function *functions; };
struct frame { int fno; };

static struct ain g_ain;
static struct ain *ain = &g_ain;
static struct frame call_stack[8];
static int call_stack_ptr = 0;

static int s_dd_glob_battle_stage = 10;
static struct page stage_page = { 1 };
static struct page *mock_stage_opt = NULL;
static int mock_stage_context_slot = -1;
static int mock_lg_stale_battle_slot = 42;

static bool page_index_valid(int slot) { return slot > 0; }
static struct page *vm_dd_get_option_global_page(int idx) {
	return idx == s_dd_glob_battle_stage ? mock_stage_opt : NULL;
}
static int vm_dd_get_field_slot(struct page *p, const char *name, int *out) {
	(void)out;
	if (p == &stage_page && !strcmp(name, "m_context"))
		return mock_stage_context_slot;
	return -1;
}
static int vm_dd_get_option_field_slot(struct page *p, const char *name, int *out, bool *has) {
	(void)p; (void)out; (void)has;
	if (!strcmp(name, "m_battleContext"))
		return mock_lg_stale_battle_slot;
	return -1;
}
"""
            + fn_bc
            + "\n"
            + fn_forbid
            + "\n"
            + fn_title
            + r"""
int main(void) {
	struct page lg = { 0 };
	static struct ain_function fns[] = {
		{ "TitleSceneSet::Run" },
		{ "BattleSceneSet::Run" },
		{ "MapSceneSet::Run" },
		{ "DungeonSceneSet::Run" },
		{ "WorkSceneSet::Run" },
		{ "SceneTitle@Main" },
	};
	g_ain.nr_functions = (int)(sizeof(fns) / sizeof(fns[0]));
	g_ain.functions = fns;

	/* 1. Post-battle: BattleStage::m_stage == None must return -1 even if LocalGame.m_battleContext is stale */
	s_dd_glob_battle_stage = 10;
	mock_stage_opt = NULL;
	mock_lg_stale_battle_slot = 42;
	assert(vm_dd_get_battle_context_slot(&lg) == -1);

	/* 2. Active battle: BattleStage::m_stage has live m_context slot */
	mock_stage_opt = &stage_page;
	mock_stage_context_slot = 77;
	assert(vm_dd_get_battle_context_slot(&lg) == 77);

	/* 3. Legacy fallback when s_dd_glob_battle_stage < 0: requires battle frame on stack */
	s_dd_glob_battle_stage = -1;
	call_stack_ptr = 1;
	call_stack[0].fno = 2; /* MapSceneSet::Run */
	assert(vm_dd_get_battle_context_slot(&lg) == -1);
	call_stack[0].fno = 1; /* BattleSceneSet::Run */
	assert(vm_dd_get_battle_context_slot(&lg) == 42);

	/* 4. Title-screen detection with :: namespace syntax */
	call_stack_ptr = 1;
	call_stack[0].fno = 0; /* TitleSceneSet::Run */
	assert(vm_dd_is_on_title_screen());
	call_stack_ptr = 2;
	call_stack[0].fno = 0; /* TitleSceneSet::Run */
	call_stack[1].fno = 2; /* MapSceneSet::Run on top */
	assert(!vm_dd_is_on_title_screen());
	call_stack[1].fno = 3; /* DungeonSceneSet::Run */
	assert(!vm_dd_is_on_title_screen());
	call_stack[1].fno = 4; /* WorkSceneSet::Run */
	assert(!vm_dd_is_on_title_screen());

	/* 5. Forbidden key-item filters cover CN, JP, and EN */
	assert(vm_dd_is_forbidden_item_utf8("成员_porno"));
	assert(vm_dd_is_forbidden_item_utf8("メンバー_porno"));
	assert(vm_dd_is_forbidden_item_utf8("Member_Porno"));
	assert(vm_dd_is_forbidden_item_utf8("证_通行"));
	assert(vm_dd_is_forbidden_item_utf8("証_通行"));
	assert(vm_dd_is_forbidden_item_utf8("License_A"));
	assert(vm_dd_is_forbidden_item_utf8("钥匙_金库"));
	assert(vm_dd_is_forbidden_item_utf8("鍵_金庫"));
	assert(vm_dd_is_forbidden_item_utf8("Key_Vault"));
	assert(!vm_dd_is_forbidden_item_utf8("回复药"));
	assert(!vm_dd_is_forbidden_item_utf8("Potion"));
	return 0;
}
"""
        )
        _compile_and_run(harness)

    def test_daisengoku_system_menu_hack_real_c(self):
        fn_dsr = extract_function("src/hacks.c", "apply_daisengoku_system_menu_hack")

        harness = (
            r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum opcode {
	PUSH = 0,
	POP = 1,
	SUB = 2,
	GT = 3,
	ASSIGN = 4,
	JUMP = 5,
	IFZ = 6,
	CALLFUNC = 7,
	CALLMETHOD = 8,
	PUSHLOCALPAGE = 9,
	SH_STRUCTREF = 10,
	NR_OPCODES = 11,
};

struct ain_function { const char *name; uint32_t address; };
struct ain { int nr_functions; struct ain_function *functions; uint8_t *code; uint32_t code_size; };
static struct { int view_width; int view_height; } config;
static bool game_sengokurance = true;
static uint32_t mock_func_end = 0;

static uint16_t LittleEndian_getW(const uint8_t *b, uint32_t a) {
	return (uint16_t)(b[a] | ((uint16_t)b[a + 1] << 8));
}
static uint32_t LittleEndian_getDW(const uint8_t *b, uint32_t a) {
	return (uint32_t)b[a] | ((uint32_t)b[a + 1] << 8)
	     | ((uint32_t)b[a + 2] << 16) | ((uint32_t)b[a + 3] << 24);
}
static void LittleEndian_putW(uint8_t *b, uint32_t a, uint16_t v) {
	b[a] = (uint8_t)(v & 0xff);
	b[a + 1] = (uint8_t)((v >> 8) & 0xff);
}
static void LittleEndian_putDW(uint8_t *b, uint32_t a, uint32_t v) {
	b[a] = (uint8_t)(v & 0xff);
	b[a + 1] = (uint8_t)((v >> 8) & 0xff);
	b[a + 2] = (uint8_t)((v >> 16) & 0xff);
	b[a + 3] = (uint8_t)((v >> 24) & 0xff);
}
static int instruction_width(enum opcode op) {
	switch (op) {
	case PUSH: case JUMP: case IFZ: case CALLFUNC: case CALLMETHOD: case SH_STRUCTREF:
		return 6;
	case POP: case SUB: case GT: case ASSIGN: case PUSHLOCALPAGE:
		return 2;
	default:
		return -1;
	}
}
static int ain_get_function(struct ain *ain, const char *name) {
	for (int i = 0; i < ain->nr_functions; i++) {
		if (ain->functions[i].name && !strcmp(ain->functions[i].name, name))
			return i;
	}
	return -1;
}
static uint32_t find_func_end_addr(struct ain *ain, int fno) {
	(void)ain; (void)fno;
	return mock_func_end;
}
"""
            + fn_dsr
            + r"""
static uint32_t emit_dsr_create(uint8_t *code, uint32_t get_w, uint32_t get_h, uint32_t *out_patch_off) {
	uint32_t p = 0;
	/* Leading PUSH 688 from bottom-left button coordinate */
	LittleEndian_putW(code, p, PUSH); LittleEndian_putDW(code, p + 2, 688); p += 6;
	/* 90-byte mode > 10 branch in tagSystemMenu@create */
	LittleEndian_putW(code, p, SH_STRUCTREF); LittleEndian_putDW(code, p + 2, 0); p += 6;
	*out_patch_off = p + 2;
	LittleEndian_putW(code, p, PUSH); LittleEndian_putDW(code, p + 2, 10); p += 6;
	LittleEndian_putW(code, p, GT); p += 2;
	LittleEndian_putW(code, p, IFZ); LittleEndian_putDW(code, p + 2, 999); p += 6;
	LittleEndian_putW(code, p, PUSHLOCALPAGE); p += 2;
	LittleEndian_putW(code, p, PUSH); LittleEndian_putDW(code, p + 2, 6); p += 6;
	LittleEndian_putW(code, p, CALLFUNC); LittleEndian_putDW(code, p + 2, 50); p += 6;
	LittleEndian_putW(code, p, SH_STRUCTREF); LittleEndian_putDW(code, p + 2, 2); p += 6;
	LittleEndian_putW(code, p, CALLMETHOD); LittleEndian_putDW(code, p + 2, get_w); p += 6;
	LittleEndian_putW(code, p, SUB); p += 2;
	LittleEndian_putW(code, p, ASSIGN); p += 2;
	LittleEndian_putW(code, p, POP); p += 2;
	LittleEndian_putW(code, p, PUSHLOCALPAGE); p += 2;
	LittleEndian_putW(code, p, PUSH); LittleEndian_putDW(code, p + 2, 7); p += 6;
	LittleEndian_putW(code, p, CALLFUNC); LittleEndian_putDW(code, p + 2, 51); p += 6;
	LittleEndian_putW(code, p, SH_STRUCTREF); LittleEndian_putDW(code, p + 2, 2); p += 6;
	LittleEndian_putW(code, p, CALLMETHOD); LittleEndian_putDW(code, p + 2, get_h); p += 6;
	LittleEndian_putW(code, p, SUB); p += 2;
	LittleEndian_putW(code, p, ASSIGN); p += 2;
	LittleEndian_putW(code, p, POP); p += 2;
	LittleEndian_putW(code, p, JUMP); LittleEndian_putDW(code, p + 2, 1234); p += 6;
	return p;
}

int main(void) {
	uint8_t code[256] = {0};
	uint32_t patch_off = 0;
	mock_func_end = emit_dsr_create(code, 2, 3, &patch_off);

	struct ain_function fns[4] = {
		{ "tagSystemButtonManager@tairiku", 0 },
		{ "tagSystemMenu@create", 0 },
		{ "tagSprite@getWidth", 0 },
		{ "tagSprite@getHeight", 0 },
	};
	struct ain ain = { 4, fns, code, sizeof(code) };

	/* 1. Vanilla 800x600 Sengoku Rance must NOT be patched */
	config.view_width = 800; config.view_height = 600;
	apply_daisengoku_system_menu_hack(&ain);
	assert(LittleEndian_getDW(code, patch_off) == 10);

	/* 2. Missing tagSystemButtonManager@tairiku must NOT be patched */
	config.view_width = 1280; config.view_height = 720;
	fns[0].name = "other";
	apply_daisengoku_system_menu_hack(&ain);
	assert(LittleEndian_getDW(code, patch_off) == 10);

	/* 3. Genuine Dai Sengoku Rance (1280x720 + tairiku + PUSH 688 + exact 90B pattern) -> PUSH 11 */
	fns[0].name = "tagSystemButtonManager@tairiku";
	apply_daisengoku_system_menu_hack(&ain);
	assert(LittleEndian_getDW(code, patch_off) == 11);
	return 0;
}
"""
        )
        _compile_and_run(harness)

    def test_modifier_config_preserves_r10_and_extra_locks_real_c(self):
        extra_inc = (XSYS4_SRC / "modifier_extra.inc").read_text(encoding="utf-8")

        fn_persist = extract_function("src/modifier.c", "persist_modifier_config_from_native")
        fn_ex_load = extract_function("src/modifier_extra.inc", "ex_load_locks_from_json_locked")
        fn_ex_diff = extract_function("src/modifier_extra.inc", "ex_locks_differ_from_json")
        fn_ex_save = extract_function("src/modifier_extra.inc", "ex_save_locks_to_json")

        harness = (
            r"""
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "cJSON.h"

#define LOCK_DISABLE_STREAMER_MODE (1 << 10)
#define EX_MAX_GAMES 2

struct ex_lock_slot {
	const char *id;
	int mask;
	bool init;
};

static struct ex_lock_slot g_ex_locks[EX_MAX_GAMES] = {
	{ "rance06", 0, false },
	{ "escalayerreboot", 0, false },
};
static int g_ex_lock_count = EX_MAX_GAMES;

static pthread_mutex_t g_mod_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_cfg_io_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_cfg_tmp_seq = 0;
static char *g_modifier_config_path = NULL;
static char *g_ui_scale_game_key = NULL;
static bool g_has_ui_scale_init = false;
static int g_font_scale_pct = 100, g_scrollbar_scale_pct = 100;
static int g_dohna_lock_mask = 0, g_evenicle_lock_mask = 0, g_sr_lock_mask = 0;
static int g_r03_lock_mask = 0, g_r08_lock_mask = 0, g_r09_lock_mask = 0;
static int g_r01_lock_mask = 0, g_r02_lock_mask = 0;
static bool g_has_lock_mask_init = false;
static bool g_has_dohna_lock_mask_init = false, g_has_evenicle_lock_mask_init = false;
static bool g_has_sr_lock_mask_init = false, g_has_r03_lock_mask_init = false;
static bool g_has_r08_lock_mask_init = false, g_has_r09_lock_mask_init = false;
static bool g_has_r01_lock_mask_init = false, g_has_r02_lock_mask_init = false;

static int clamp_font_scale_pct(int v) { return v; }
static int clamp_scrollbar_scale_pct(int v) { return v; }
static int cjson_get_per_game_scale(cJSON *root, const char *k, const char *g, int d, int (*fn)(int)) {
	(void)root; (void)k; (void)g; return fn(d);
}
static void cjson_set_per_game_scale(cJSON *root, const char *k, const char *g, int v, int def) {
	(void)root; (void)k; (void)g; (void)v; (void)def;
}
static bool file_exists(const char *path) {
	struct stat st;
	return stat(path, &st) == 0;
}
static char *file_read(const char *path, size_t *sz) {
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	rewind(f);
	char *buf = malloc((size_t)n + 1);
	size_t r = fread(buf, 1, (size_t)n, f);
	buf[r] = '\0';
	fclose(f);
	if (sz) *sz = r;
	return buf;
}
static bool write_config_atomic_unique(const char *path, const char *text, size_t len, uint32_t seq) {
	(void)seq;
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	fwrite(text, 1, len, f);
	fclose(f);
	return true;
}
static void ex_snapshot_locks_locked(int *masks, bool *init) {
	for (int i = 0; i < g_ex_lock_count; i++) {
		masks[i] = g_ex_locks[i].mask;
		init[i] = g_ex_locks[i].init;
	}
}
"""
            + fn_ex_load
            + "\n"
            + fn_ex_diff
            + "\n"
            + fn_ex_save
            + "\n"
            + fn_persist
            + r"""
int main(void) {
	const char *cfg = "modifier_config.json";
	FILE *f = fopen(cfg, "wb");
	assert(f);
	fputs("{\"lock_mask\":1029,\"disable_streamer_mode\":true,\"extra_locks\":{\"escalayer_reboot\":3}}", f);
	fclose(f);

	/* 1. Persisting Dohna lock when R10 is uninitialized must NOT wipe R10 lock_mask or streamer flag! */
	g_modifier_config_path = (char *)cfg;
	g_has_lock_mask_init = false;
	g_dohna_lock_mask = 7;
	g_has_dohna_lock_mask_init = true;
	persist_modifier_config_from_native(0);

	char *raw = file_read(cfg, NULL);
	assert(raw);
	cJSON *root = cJSON_Parse(raw);
	free(raw);
	assert(root);
	assert(cJSON_GetObjectItem(root, "lock_mask")->valueint == 1029);
	assert(cJSON_IsTrue(cJSON_GetObjectItem(root, "disable_streamer_mode")));
	assert(cJSON_GetObjectItem(root, "dohna_lock_mask")->valueint == 7);

	/* 2. ex_load_locks_from_json_locked initializes ALL extra slots and migrates escalayer_reboot */
	ex_load_locks_from_json_locked(root);
	assert(g_ex_locks[0].init && g_ex_locks[0].mask == 0);
	assert(g_ex_locks[1].init && g_ex_locks[1].mask == 3);

	/* 3. ex_locks_differ_from_json detects lingering legacy escalayer_reboot key */
	int snap_m[EX_MAX_GAMES] = { 0, 3 };
	bool snap_i[EX_MAX_GAMES] = { true, true };
	assert(ex_locks_differ_from_json(root, snap_m, snap_i));
	cJSON_Delete(root);

	/* 4. Persisting now writes canonical escalayerreboot and removes escalayer_reboot */
	persist_modifier_config_from_native(0);
	raw = file_read(cfg, NULL);
	root = cJSON_Parse(raw);
	free(raw);
	cJSON *extra = cJSON_GetObjectItem(root, "extra_locks");
	assert(extra);
	assert(cJSON_GetObjectItem(extra, "escalayer_reboot") == NULL);
	assert(cJSON_GetObjectItem(extra, "escalayerreboot")->valueint == 3);
	assert(cJSON_GetObjectItem(root, "lock_mask")->valueint == 1029);
	assert(!ex_locks_differ_from_json(root, snap_m, snap_i));
	cJSON_Delete(root);
	return 0;
}
"""
        )
        _compile_and_run(
            harness,
            extra_sources=[CJSON_C],
            extra_cflags=[f"-I{CJSON_INC}", "-pthread"],
            extra_ldflags=["-pthread"],
        )

        # Verify sticky-lock toggle-OFF restore wiring and Ixseal maxItems energy fill
        for token in (
            "ex_sticky_locks.gz_active",
            "ex_sticky_locks.t3_noenc_active",
            "ex_sticky_locks.bb_growth_active",
            "ex_sticky_locks.yk_casual_active",
            "\"m_nEnergyLimit\"",
        ):
            self.assertIn(token, extra_inc)


if __name__ == "__main__":
    unittest.main()
