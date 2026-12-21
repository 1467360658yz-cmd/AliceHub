#!/usr/bin/env python3
"""Native regression tests for Sengoku Rance custom item picker (自选物品).

Compiles the real item inspection, JSON serialization, and action execution
functions from xsystem4/src/modifier.c against a lightweight VM/AIN fixture
covering both Shift-JIS (vanilla/AliceCN.ain) and GBK-repacked/reordered mod
layouts, plus cross-platform UI contract verification.

Run: python3 -m unittest xsystem4/test/native/test_sengokurance_item_picker_regressions.py
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = ROOT.parent


def extract_function(rel_path: str, signature_prefix: str) -> str:
    source = (REPO_ROOT / rel_path).read_text(encoding="utf-8")
    idx = source.index(signature_prefix)
    start = source.rfind("\n", 0, idx) + 1
    brace = source.index("{", idx)
    depth = 1
    end = brace + 1
    while depth > 0:
        if source[end] == "{":
            depth += 1
        elif source[end] == "}":
            depth -= 1
        end += 1
    return source[start:end]


def extract_macros(rel_path: str, prefix: str) -> str:
    lines = []
    for line in (REPO_ROOT / rel_path).read_text(encoding="utf-8").splitlines():
        if line.startswith(prefix):
            lines.append(line)
    return "\n".join(lines)


def compile_and_run_c(code: str, extra_sources=(), extra_includes=()) -> str:
    with tempfile.TemporaryDirectory() as tmp:
        c_path = Path(tmp) / "test.c"
        exe_path = Path(tmp) / "test"
        c_path.write_text(code, encoding="utf-8")
        cmd = [
            os.environ.get("CC", "cc"),
            "-std=c11",
            "-D_DEFAULT_SOURCE",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            str(ROOT / "include"),
            "-I",
            str(ROOT / "src"),
        ]
        for inc in extra_includes:
            cmd.extend(["-I", str(inc)])
        cmd.append(str(c_path))
        for src in extra_sources:
            cmd.append(str(src))
        cmd.extend(["-o", str(exe_path)])
        subprocess.run(cmd, check=True)
        res = subprocess.run([str(exe_path)], check=True, capture_output=True, text=True)
        return res.stdout.strip()


class SengokuRanceItemPickerTests(unittest.TestCase):
    def test_real_c_sr_items_sjis_and_gbk_reordered_vm_roundtrip(self):
        sr_macros = "\n".join([
            extract_macros("xsystem4/src/modifier.c", "#define SR_G_"),
            extract_macros("xsystem4/src/modifier.c", "#define SR_M_ITEM_"),
            extract_macros("xsystem4/src/modifier.c", "#define SR_FN_"),
            extract_macros("xsystem4/src/modifier.c", "#define SR_MAX_ITEMS"),
        ])

        fn_names = [
            "static int sr_find_member_idx(",
            "static bool sr_member_matches_type(",
            "static int sr_find_member_idx_typed(",
            "static void vm_inspect_sr_ain(",
            "static struct page *sr_faction_char_array(",
            "static struct page *sr_get_chara_page(",
            "static struct page *sr_items_array(",
            "static void sr_clean_item_text(",
            "static struct page *sr_get_item_page(",
            "static char *sr_item_name_utf8(",
            "static bool sr_item_is_stackable(",
            "static void sr_item_unequip_from_faction(",
            "static bool sr_apply_single_item_edit(",
            "static void sr_apply_char_edit(",
            "static void vm_execute_sr_action(",
            "static void vm_sr_populate_live_state_json(",
        ]
        extracted = "\n\n".join(extract_function("xsystem4/src/modifier.c", sig) for sig in fn_names)

        harness = (
            r'''
#include <assert.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static pthread_mutex_t g_mod_mutex = PTHREAD_MUTEX_INITIALIZER;

enum ain_data_type {
    AIN_VOID = 0,
    AIN_INT = 10,
    AIN_STRING = 12,
    AIN_STRUCT = 13,
    AIN_LONG_INT = 55,
};
struct ain_type { enum ain_data_type data; int struc; int rank; };
struct ain_variable { char *name; struct ain_type type; };
struct ain_struct { char *name; int nr_members; struct ain_variable *members; };
struct ain_function { char *name; int nr_args; struct ain_type return_type; };
struct ain {
    int nr_globals;
    struct ain_variable *globals;
    int nr_structures;
    struct ain_struct *structures;
    int nr_functions;
    struct ain_function *functions;
};

enum page_type { GLOBAL_PAGE = 0, ARRAY_PAGE = 1, STRUCT_PAGE = 2 };
union vm_value { int32_t i; float f; };
struct page {
    enum page_type type;
    int index;
    struct { int rank; } array;
    int nr_vars;
    union vm_value *values;
};
struct heap_slot { struct page *page; };
struct string { int size; char text[256]; };

static struct ain *ain = NULL;
static bool game_sengokurance = true;
static struct heap_slot heap[64];
static struct string g_strings[64];
static int g_sr_lock_mask = 0;
static bool g_has_sr_lock_mask_init = false;
static int g_live_lock_mask = 0;

static bool vm_globals_ready(void) { return ain != NULL && heap[0].page != NULL; }
static union vm_value global_get(int idx) { return heap[0].page->values[idx]; }
static struct page *vm_safe_get_page(int slot) {
    return (slot >= 0 && slot < 64) ? heap[slot].page : NULL;
}
static struct page *vm_get_global_page_idx(int idx) {
    if (!vm_globals_ready() || idx < 0 || idx >= heap[0].page->nr_vars)
        return NULL;
    return vm_safe_get_page(heap[0].page->values[idx].i);
}
static bool string_index_valid(int idx) { return idx >= 1 && idx < 64 && g_strings[idx].size > 0; }
static struct string *heap_get_string(int idx) { return &g_strings[idx]; }
static int vm_find_global_idx(const char *n1, const char *n2) {
    if (!ain) return -1;
    for (int i = 0; i < ain->nr_globals; i++) {
        const char *gn = ain->globals[i].name;
        if (!gn) continue;
        if (n1 && !strcmp(gn, n1)) return i;
        if (n2 && !strcmp(gn, n2)) return i;
    }
    return -1;
}
static int ain_get_struct(struct ain *a, const char *name) {
    if (!a || !name) return -1;
    for (int i = 0; i < a->nr_structures; i++) {
        if (a->structures[i].name && !strcmp(a->structures[i].name, name))
            return i;
    }
    return -1;
}
static int ain_get_function(struct ain *a, const char *name) {
    (void)a; (void)name;
    return -1;
}
static int vm_find_hud_setter(const char *name) { (void)name; return -1; }
static int32_t vm_dd_clamp(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
static char *mod_sjis2utf_safe(const char *src, size_t len) {
    char *out = malloc(len + 1);
    memcpy(out, src, len);
    out[len] = '\0';
    return out;
}
static void vm_apply_ui_scale_from_json(cJSON *act, bool *persist_cfg, int *save_mask) {
    (void)act; (void)persist_cfg; (void)save_mask;
}
static void persist_modifier_config_from_native(int mask) { (void)mask; }
static bool sr_unlock_ng_plus(void) { return false; }
static bool sr_unlock_gallery(void) { return false; }
static bool sr_save_global_data(void) { return false; }
static int sr_detect_player_faction(void) { return 1; }
static bool sr_is_in_battle(void) { return false; }
static void sr_iterate_battle_roster(bool a, bool h, bool d, int *c, int *t) {
    (void)a; (void)h; (void)d; if (c) *c = 0; if (t) *t = 0;
}

'''
            + sr_macros
            + r'''

static struct ain *s_sr_inspected_ain = NULL;
static bool s_sr_compatible = false;
static int s_sr_glob_seiryoku = -1;
static int s_sr_glob_gs = -1;
static int s_sr_glob_items = -1;
static int s_sr_glob_turn = -1;
static int s_sr_glob_sat = -1;
static int s_sr_glob_gold = -1;
static int s_sr_glob_troop_lim = -1;
static int s_sr_glob_ap = -1;
static int s_sr_glob_ap_max = -1;
static int s_sr_glob_battle = -1;
static int s_sr_glob_system_bar = -1, s_sr_glob_battle_place = -1;
static int s_sr_glob_gm = -1, s_sr_glob_gsave = -1;
static int s_sr_glob_cg_mode = -1, s_sr_glob_music_mode = -1;
static int s_sr_glob_prolog = -1, s_sr_glob_end_flag = -1;
static int s_sr_glob_global_data = -1;
static int s_sr_fn_set_number = -1, s_sr_fn_set_battle_hp = -1, s_sr_fn_get_busho_no = -1;
static int s_sr_fn_save_global = -1, s_sr_fn_global_data_save = -1, s_sr_fn_clear_flag = -1;
static int s_sr_st_chara = -1;
static int s_sr_st_seiryoku = -1;
static int s_sr_st_item = -1;
static int s_sr_m_item_count = -1;
static int s_sr_m_item_name = -1;
static int s_sr_m_item_desc = -1;
static int s_sr_m_item_type = -1;
static int s_sr_m_item_found = -1;
static int s_sr_m_chara_item = -1;
static bool s_sr_extra_gm_scanned = false;
static uint64_t s_sr_extra_gm_lo = 0, s_sr_extra_gm_hi = 0;

'''
            + extracted
            + r'''

static void set_str(int idx, const char *s) {
    size_t n = strlen(s);
    assert(n < sizeof(g_strings[idx].text));
    g_strings[idx].size = (int)n;
    memcpy(g_strings[idx].text, s, n + 1);
}

static void run_sjis_suite(void) {
    memset(heap, 0, sizeof(heap));
    memset(g_strings, 0, sizeof(g_strings));
    s_sr_inspected_ain = NULL;

    static struct ain_variable chara_members[70];
    memset(chara_members, 0, sizeof(chara_members));
    for (int i = 0; i < 70; i++) chara_members[i].type.data = AIN_INT;
    chara_members[0].type.data = AIN_STRING;
    chara_members[21].name = "\x95\xba\x90\x94";
    chara_members[23].name = "\x95\xba\x90\x94\x8d\x87\x90\xed";
    chara_members[53].name = SR_G_ITEMS_SJIS;
    chara_members[53].type.data = AIN_LONG_INT;

    static struct ain_variable item_members[5] = {
        { SR_M_ITEM_COUNT_SJIS, { AIN_LONG_INT, -1, 0 } },
        { SR_M_ITEM_NAME_SJIS,  { AIN_STRING,   -1, 0 } },
        { SR_M_ITEM_DESC_SJIS,  { AIN_STRING,   -1, 0 } },
        { SR_M_ITEM_TYPE_SJIS,  { AIN_LONG_INT, -1, 0 } },
        { SR_M_ITEM_FOUND_SJIS, { AIN_LONG_INT, -1, 0 } },
    };

    static struct ain_struct structs[2] = {
        { "s\x83L\x83\x83\x83\x89", 70, chara_members },
        { "s" SR_G_ITEMS_SJIS, 5, item_members },
    };

    static struct ain_variable globals[8] = {
        { "gs",               { AIN_STRUCT, 0, 2 } },
        { SR_G_GOLD,          { AIN_LONG_INT, -1, 0 } },
        { SR_G_AP,            { AIN_LONG_INT, -1, 0 } },
        { SR_G_AP_MAX,        { AIN_LONG_INT, -1, 0 } },
        { SR_G_TURN,          { AIN_LONG_INT, -1, 0 } },
        { SR_G_ITEMS_SJIS,    { AIN_STRUCT, 1, 1 } },
        { SR_G_SATISFACTION,  { AIN_LONG_INT, -1, 0 } },
        { SR_G_TROOP_LIMIT,   { AIN_LONG_INT, -1, 0 } },
    };

    static struct ain a = {
        .nr_globals = 8, .globals = globals,
        .nr_structures = 2, .structures = structs,
        .nr_functions = 0, .functions = NULL,
    };
    ain = &a;

    /* Strings */
    set_str(1, "Rance");
    set_str(2, "EnemyGeneral");
    set_str(10, "EroDiary");
    set_str(11, "  Story\xe3\x80\x80\xe3\x80\x80\xe3\x80\x80item  ");
    set_str(12, "DemonBone");
    set_str(13, "Stackable\xe3\x80\x80" "event");
    set_str(14, "MotivationLetter");
    set_str(15, "Raises\xe3\x80\x80\xe3\x80\x80morale");
    set_str(16, "Katana");
    set_str(17, "ATK +1");
    set_str(18, "ChaosSword");
    set_str(19, "Fixed weapon");
    set_str(20, "   \xe3\x80\x80   ");

    /* Global page (slot 0) */
    static union vm_value gvals[8];
    memset(gvals, 0, sizeof(gvals));
    gvals[0].i = 1;  /* gs */
    gvals[1].i = 1000;
    gvals[2].i = 2;
    gvals[3].i = 3;
    gvals[4].i = 5;  /* turn 5 */
    gvals[5].i = 10; /* items array */
    static struct page p_glob = { GLOBAL_PAGE, 0, {0}, 8, gvals };
    heap[0].page = &p_glob;

    /* gs[3]: faction 1 = player (slot 2), faction 2 = enemy (slot 3) */
    static union vm_value gs_rows[3] = { {0}, {2}, {3} };
    static struct page p_gs = { ARRAY_PAGE, 0, {2}, 3, gs_rows };
    heap[1].page = &p_gs;

    static union vm_value pf_chars[2] = { {0}, {4} };
    static struct page p_pf_row = { ARRAY_PAGE, 0, {1}, 2, pf_chars };
    heap[2].page = &p_pf_row;

    static union vm_value ef_chars[2] = { {0}, {5} };
    static struct page p_ef_row = { ARRAY_PAGE, 0, {1}, 2, ef_chars };
    heap[3].page = &p_ef_row;

    static union vm_value ch_player[70];
    memset(ch_player, 0, sizeof(ch_player));
    ch_player[0].i = 1;  /* Rance */
    ch_player[1].i = 1;  /* active */
    ch_player[21].i = 500;
    ch_player[22].i = 500;
    ch_player[53].i = 7; /* equipped Katana (itemId=7) */
    static struct page p_ch_player = { STRUCT_PAGE, 0, {0}, 70, ch_player };
    heap[4].page = &p_ch_player;

    static union vm_value ch_enemy[70];
    memset(ch_enemy, 0, sizeof(ch_enemy));
    ch_enemy[0].i = 2;
    ch_enemy[1].i = 1;
    ch_enemy[53].i = 7; /* enemy ALSO holds item 7; must NOT be stripped when player removes item 7! */
    static struct page p_ch_enemy = { STRUCT_PAGE, 0, {0}, 70, ch_enemy };
    heap[5].page = &p_ch_enemy;

    /* Items array (slot 10), indices 0..9:
       id=1: EroDiary (type=9, unique)
       id=5: DemonBone (type=9, stackable!)
       id=6: MotivationLetter (type=1, stackable, count=2)
       id=7: Katana (type=2, unique, count=1, equipped by Rance)
       id=8: ChaosSword (type=3, fixed equip, count=0)
       id=9: whitespace-only name (must be skipped!) */
    static union vm_value item_slots[10] = { {0}, {11}, {0}, {0}, {0}, {12}, {13}, {14}, {15}, {16} };
    static struct page p_items = { ARRAY_PAGE, 1, {1}, 10, item_slots };
    heap[10].page = &p_items;

    static union vm_value iv1[5] = { {0}, {10}, {11}, {9}, {0} };
    static union vm_value iv5[5] = { {0}, {12}, {13}, {9}, {0} };
    static union vm_value iv6[5] = { {2}, {14}, {15}, {1}, {1} };
    static union vm_value iv7[5] = { {1}, {16}, {17}, {2}, {1} };
    static union vm_value iv8[5] = { {0}, {18}, {19}, {3}, {0} };
    static union vm_value iv9[5] = { {0}, {20}, {17}, {1}, {0} };
    static struct page pi1 = { STRUCT_PAGE, 1, {0}, 5, iv1 };
    static struct page pi5 = { STRUCT_PAGE, 1, {0}, 5, iv5 };
    static struct page pi6 = { STRUCT_PAGE, 1, {0}, 5, iv6 };
    static struct page pi7 = { STRUCT_PAGE, 1, {0}, 5, iv7 };
    static struct page pi8 = { STRUCT_PAGE, 1, {0}, 5, iv8 };
    static struct page pi9 = { STRUCT_PAGE, 1, {0}, 5, iv9 };
    heap[11].page = &pi1;
    heap[12].page = &pi5;
    heap[13].page = &pi6;
    heap[14].page = &pi7;
    heap[15].page = &pi8;
    heap[16].page = &pi9;

    /* 1. Verify live state JSON serialization */
    cJSON *root = cJSON_CreateObject();
    vm_sr_populate_live_state_json(root);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(root, "inGame")));
    cJSON *j_items = cJSON_GetObjectItem(root, "srItems");
    assert(cJSON_IsArray(j_items) && cJSON_GetArraySize(j_items) == 5); /* id=9 whitespace skipped! */

    cJSON *j1 = cJSON_GetArrayItem(j_items, 0);
    assert(cJSON_GetObjectItem(j1, "itemId")->valueint == 1);
    assert(!strcmp(cJSON_GetObjectItem(j1, "desc")->valuestring, "Story item"));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(j1, "stackable")));

    cJSON *j5 = cJSON_GetArrayItem(j_items, 1);
    assert(cJSON_GetObjectItem(j5, "itemId")->valueint == 5);
    assert(!strcmp(cJSON_GetObjectItem(j5, "desc")->valuestring, "Stackable event"));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(j5, "stackable")));

    cJSON *j6 = cJSON_GetArrayItem(j_items, 2);
    assert(cJSON_GetObjectItem(j6, "itemId")->valueint == 6);
    assert(cJSON_GetObjectItem(j6, "count")->valueint == 2);
    assert(!strcmp(cJSON_GetObjectItem(j6, "desc")->valuestring, "Raises morale"));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(j6, "stackable")));

    cJSON *j7 = cJSON_GetArrayItem(j_items, 3);
    assert(cJSON_GetObjectItem(j7, "itemId")->valueint == 7);
    assert(cJSON_IsFalse(cJSON_GetObjectItem(j7, "stackable")));
    assert(!strcmp(cJSON_GetObjectItem(j7, "owner")->valuestring, "Rance"));
    cJSON_Delete(root);

    /* 2. srItemEdit count clamping + found flag + add delta */
    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":5,\"count\":150}}");
    assert(iv5[0].i == 99 && iv5[4].i == 1);
    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":1,\"count\":50}}");
    assert(iv1[0].i == 1 && iv1[4].i == 1);
    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":6,\"add\":10}}");
    assert(iv6[0].i == 12);
    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":6,\"add\":-50}}");
    assert(iv6[0].i == 0 && iv6[4].i == 1); /* found stays 1! */

    /* 3. Removing equipped item unequips player faction ONLY, preserving enemy faction */
    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":7,\"count\":0}}");
    assert(iv7[0].i == 0 && iv7[4].i == 1);
    assert(ch_player[53].i == 0);
    assert(ch_enemy[53].i == 7);

    /* 4. Whitespace-only slot cannot be edited */
    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":9,\"count\":5}}");
    assert(iv9[0].i == 0);

    /* 5. srItemEdits batch array */
    vm_execute_sr_action("{\"srItemEdits\":[{\"itemId\":6,\"count\":7},{\"itemId\":8,\"count\":3}]}");
    assert(iv6[0].i == 7);
    assert(iv8[0].i == 1 && iv8[4].i == 1);

    /* 6. srGiveAllConsumables (type==1 only) & srGiveAllEquips (type==2 only) */
    iv1[0].i = 0; iv5[0].i = 0; iv6[0].i = 1; iv7[0].i = 0; iv8[0].i = 0;
    vm_execute_sr_action("{\"srGiveAllConsumables\":true}");
    assert(iv6[0].i == 99 && iv6[4].i == 1);
    assert(iv1[0].i == 0 && iv5[0].i == 0 && iv7[0].i == 0 && iv8[0].i == 0 && iv9[0].i == 0);

    vm_execute_sr_action("{\"srGiveAllEquips\":true}");
    assert(iv7[0].i == 1 && iv7[4].i == 1);
    assert(iv1[0].i == 0 && iv5[0].i == 0 && iv8[0].i == 0); /* fixed equip & event untouched! */

    /* 7. Consolidated batch grant + per-item override applies batch FIRST, then srItemEdits override */
    iv6[0].i = 0; iv7[0].i = 0;
    vm_execute_sr_action("{\"srGiveAllConsumables\":true,\"srGiveAllEquips\":true,\"srItemEdits\":[{\"itemId\":6,\"count\":5}]}");
    assert(iv6[0].i == 5 && iv7[0].i == 1);
}

static void run_gbk_reordered_suite(void) {
    memset(heap, 0, sizeof(heap));
    memset(g_strings, 0, sizeof(g_strings));
    s_sr_inspected_ain = NULL;

    static struct ain_variable chara_members[72];
    memset(chara_members, 0, sizeof(chara_members));
    for (int i = 0; i < 72; i++) chara_members[i].type.data = AIN_INT;
    chara_members[0].type.data = AIN_STRING;
    chara_members[21].name = "\xb1\xf8\xca\xfd";
    chara_members[23].name = "\xb1\xf8\xca\xfd\xba\xcf\x91\xe9";
    /* Put GBK item member at shifted index 60 instead of 53! */
    chara_members[60].name = SR_G_ITEMS_GBK;
    chara_members[60].type.data = AIN_INT;

    /* Reordered GBK sアイテム struct */
    static struct ain_variable item_members[5] = {
        { SR_M_ITEM_FOUND_GBK, { AIN_INT,    -1, 0 } },
        { SR_M_ITEM_TYPE_GBK,  { AIN_INT,    -1, 0 } },
        { SR_M_ITEM_DESC_GBK,  { AIN_STRING, -1, 0 } },
        { SR_M_ITEM_NAME_GBK,  { AIN_STRING, -1, 0 } },
        { SR_M_ITEM_COUNT_GBK, { AIN_INT,    -1, 0 } },
    };

    static struct ain_struct structs[2] = {
        { "s\xa5\xad\xa5\xe3\xa5\xe9", 72, chara_members },
        { "s" SR_G_ITEMS_GBK, 5, item_members },
    };

    static struct ain_variable globals[6] = {
        { "gs",          { AIN_STRUCT, 0, 2 } },
        { SR_G_GOLD_GBK, { AIN_INT, -1, 0 } },
        { SR_G_AP_GBK,   { AIN_INT, -1, 0 } },
        { SR_G_AP_MAX_GBK, { AIN_INT, -1, 0 } },
        { SR_G_TURN_GBK, { AIN_INT, -1, 0 } },
        { SR_G_ITEMS_GBK, { AIN_STRUCT, 1, 1 } },
    };

    static struct ain a = {
        .nr_globals = 6, .globals = globals,
        .nr_structures = 2, .structures = structs,
        .nr_functions = 0, .functions = NULL,
    };
    ain = &a;

    set_str(1, "Kenshin");
    set_str(2, "Spear");
    set_str(3, "ATK +2");

    static union vm_value gvals[6] = { {1}, {500}, {2}, {3}, {1}, {10} };
    static struct page p_glob = { GLOBAL_PAGE, 0, {0}, 6, gvals };
    heap[0].page = &p_glob;

    static union vm_value gs_rows[2] = { {0}, {2} };
    static struct page p_gs = { ARRAY_PAGE, 0, {2}, 2, gs_rows };
    heap[1].page = &p_gs;

    static union vm_value pf_chars[2] = { {0}, {4} };
    static struct page p_pf_row = { ARRAY_PAGE, 0, {1}, 2, pf_chars };
    heap[2].page = &p_pf_row;

    static union vm_value ch[72];
    memset(ch, 0, sizeof(ch));
    ch[0].i = 1;
    ch[1].i = 1;
    ch[60].i = 2; /* equipped Spear at shifted index 60 */
    static struct page p_ch = { STRUCT_PAGE, 0, {0}, 72, ch };
    heap[4].page = &p_ch;

    static union vm_value item_slots[3] = { {0}, {0}, {11} };
    static struct page p_items = { ARRAY_PAGE, 1, {1}, 3, item_slots };
    heap[10].page = &p_items;

    /* [0]=found, [1]=type(2), [2]=desc(3), [3]=name(2), [4]=count(1) */
    static union vm_value iv[5] = { {1}, {2}, {3}, {2}, {1} };
    static struct page pi = { STRUCT_PAGE, 1, {0}, 5, iv };
    heap[11].page = &pi;

    cJSON *root = cJSON_CreateObject();
    vm_sr_populate_live_state_json(root);
    assert(s_sr_m_item_count == 4 && s_sr_m_item_name == 3 && s_sr_m_item_desc == 2);
    assert(s_sr_m_item_type == 1 && s_sr_m_item_found == 0 && s_sr_m_chara_item == 60);
    cJSON *j_items = cJSON_GetObjectItem(root, "srItems");
    assert(cJSON_GetArraySize(j_items) == 1);
    cJSON *it0 = cJSON_GetArrayItem(j_items, 0);
    assert(!strcmp(cJSON_GetObjectItem(it0, "name")->valuestring, "Spear"));
    assert(!strcmp(cJSON_GetObjectItem(it0, "owner")->valuestring, "Kenshin"));
    cJSON_Delete(root);

    vm_execute_sr_action("{\"srItemEdit\":{\"itemId\":2,\"count\":0}}");
    assert(iv[4].i == 0 && ch[60].i == 0);
}

int main(void) {
    run_sjis_suite();
    run_gbk_reordered_suite();
    printf("OK\n");
    return 0;
}
'''
        )

        out = compile_and_run_c(
            harness,
            extra_sources=[ROOT / "src/cJSON.c"],
        )
        self.assertEqual(out, "OK")

    def test_real_c_vm_thread_live_state_snapshot_is_synchronous(self):
        fn = extract_function("xsystem4/src/modifier.c", "char *modifier_api_get_live_state_json(")
        harness = (
            r'''
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t g_mod_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_mod_cond = PTHREAD_COND_INITIALIZER;
static bool g_vm_ready_cached = true;
static pthread_t g_vm_thread;
static bool g_vm_thread_valid = false;
static bool s_in_modifier_frame = false;
static int g_live_lock_mask = 0;
static uint32_t g_live_state_req_seq = 0;
static uint32_t g_live_state_built_seq = 0;
static char *g_cached_live_state_json = NULL;
static int g_build_calls = 0;
static int g_bump_calls = 0;

static bool vm_is_ready(void) { return true; }
static void modifier_bump_state_ver(void) { g_bump_calls++; }
static char *vm_build_live_state_json(int lock_mask) {
    (void)lock_mask;
    g_build_calls++;
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"inGame\":true,\"seq\":%d}", g_build_calls);
    return strdup(buf);
}

'''
            + fn
            + r'''

static void *other_thread_fn(void *arg) {
    (void)arg;
    /* Non-VM thread must NOT call vm_build_live_state_json() directly; it bumps state ver & waits. */
    char *res = modifier_api_get_live_state_json();
    assert(res != NULL);
    assert(strstr(res, "\"seq\":2") != NULL);
    free(res);
    return NULL;
}

int main(void) {
    g_vm_thread = pthread_self();
    g_vm_thread_valid = true;
    g_cached_live_state_json = strdup("{\"inGame\":false}");

    /* 1. Same thread (Switch / Steam Deck / Vita pause menu): builds synchronously without stalling. */
    char *s1 = modifier_api_get_live_state_json();
    assert(g_build_calls == 1 && g_bump_calls == 0);
    assert(!strcmp(s1, "{\"inGame\":true,\"seq\":1}"));
    free(s1);

    /* 2. Subsequent menu open on VM thread gets fresh snapshot immediately. */
    char *s2 = modifier_api_get_live_state_json();
    assert(g_build_calls == 2 && g_bump_calls == 0);
    assert(!strcmp(s2, "{\"inGame\":true,\"seq\":2}"));
    free(s2);

    /* 3. Re-entrant call while s_in_modifier_frame==true returns cached without blocking. */
    s_in_modifier_frame = true;
    char *s3 = modifier_api_get_live_state_json();
    assert(g_build_calls == 2 && g_bump_calls == 0);
    assert(!strcmp(s3, "{\"inGame\":true,\"seq\":2}"));
    free(s3);
    s_in_modifier_frame = false;

    /* 4. Background UI/IPC thread uses async request path and never invokes vm_build_live_state_json directly. */
    pthread_t th;
    assert(pthread_create(&th, NULL, other_thread_fn, NULL) == 0);
    assert(pthread_join(th, NULL) == 0);
    assert(g_build_calls == 2 && g_bump_calls == 1);

    free(g_cached_live_state_json);
    printf("OK\n");
    return 0;
}
'''
        )
        out = compile_and_run_c(harness)
        self.assertEqual(out, "OK")

    def test_crossplatform_ui_wiring_contracts(self):
        checks = {
            "project/app/src/main/java/io/github/kichikuou/xsystem4/FloatingModifierOverlay.kt": [
                "showSrItemsDialog",
                "srItems",
                "srItemEdit",
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
            "ios/App/ModifierGamePanels.swift": [
                "struct SengokuItem",
                "func sengokuItems",
                "srItemEditAction",
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
            "ios/App/ModifierView.swift": [
                "SengokuItemPickerView",
                'NavigationLink("自选物品")',
            ],
            "macos/Shared/ModifierView.swift": [
                "SengokuItemPickerView",
                'NavigationLink("自选物品")',
            ],
            "ohos/entry/src/main/ets/overlay/ModifierPanel.ets": [
                "srItems",
                "srItemEdit",
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
            "windows/AliceHub.WinUI/RuntimeControlWindow.xaml": [
                'x:Name="SrItemsCard"',
                'x:Name="SrItemSelectorCombo"',
            ],
            "windows/AliceHub.WinUI/RuntimeControlWindow.xaml.cs": [
                "RefreshSrItemsFromState",
                "srItemEdit",
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
            "linux-desktop/src/runtimecontrol.cpp": [
                "RuntimeSession::applySrItemEdit",
                "RuntimeSession::applySrItemBatch",
                "srItemEdit",
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
            "linux-desktop/qml/pages/RuntimePage.qml": [
                "applySrItemEdit",
                "applySrItemBatch",
                "liveState.srItems",
            ],
            "web/js/app.js": [
                "renderSrItemsPicker",
                "srItemEdit",
                "live.srItems",
            ],
            "web/js/modifiers.js": [
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
            "cmake/switch/hub/runtime_menu_system4.c": [
                "SR_ITEM_FILTER",
                "SR_ITEM_SELECT",
                "SR_ITEM_EDIT",
                "srItemEdit",
                "srGiveAllConsumables",
                "srGiveAllEquips",
            ],
        }
        for rel, needles in checks.items():
            src = (REPO_ROOT / rel).read_text(encoding="utf-8")
            for needle in needles:
                self.assertIn(needle, src, f"{rel} missing {needle!r}")


if __name__ == "__main__":
    unittest.main()
