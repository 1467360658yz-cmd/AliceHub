"""Host regression tests for live modifiers across System 4 and 3.5."""
import re
import unittest

from test_evenicle2_regressions import ROOT, compile_and_run
from test_vm_reign_regressions import extract_function


class ExtraModifierChecks(unittest.TestCase):
    def test_okusama_ntr_marker_is_case_insensitive(self):
        compile_and_run(r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <strings.h>
""" + extract_function("src/hacks.c", "has_ntr_marker") + r"""
int main(void)
{
    assert(has_ntr_marker("OKUSAMA_NTR.ain"));
    assert(has_ntr_marker("game_nTr"));
    assert(!has_ntr_marker("OKUSAMA_NT.ain"));
    assert(!has_ntr_marker(NULL));
}
""", [])

    def test_ally_edits_and_galzoo_base_stats(self):
        source = "src/modifier_extra.inc"
        defines = "\n".join(re.findall(
            r"^#define (?:R06_|GZ_).*", (ROOT / source).read_text(), re.M
        ))
        defines += "\n" + re.search(r"^#define EV_F_LV\s+.*",
                                     (ROOT / "src/modifier.c").read_text(), re.M).group()
        functions = "\n".join(extract_function(source, fn) for fn in (
            "ex_json_int", "ex_json_cheat_is", "ex_r06_action", "ex_gz_action"
        ))
        compile_and_run(r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "cJSON.h"
""" + defines + r"""
struct page { int hp, maxhp, lv, ap, maxap, base, love; };
static struct page array, chars[52];
static struct page *vm_get_global_page(const char *key, const char *alternate)
{
    return strcmp(key, "gc") && strcmp(key, "gs") ? NULL : &array;
}
static int vm_dd_array_len(struct page *page) { return page ? 52 : 0; }
static int vm_dd_array_elem_slot(struct page *page, int index) { return index; }
static struct page *vm_safe_get_page(int slot) { return &chars[slot]; }
static int *field(struct page *page, const char *name)
{
    if (!strcmp(name, R06_F_HP) || !strcmp(name, GZ_F_HP_CN)) return &page->hp;
    if (!strcmp(name, R06_F_HP_MAX)) return &page->maxhp;
    if (!strcmp(name, R06_F_LV)) return &page->lv;
    if (!strcmp(name, R06_F_AP)) return &page->ap;
    if (!strcmp(name, R06_F_AP_MAX)) return &page->maxap;
    if (!strcmp(name, GZ_F_HP_BASE_CN)) return &page->base;
    if (!strcmp(name, GZ_F_LOVE_CN)) return &page->love;
    return NULL;
}
static int vm_get_field_int(struct page *page, const char *name, const char *alternate, int def)
{ int *p = field(page, name); return p ? *p : def; }
static void vm_set_field_int(struct page *page, const char *name, const char *alternate, int val)
{ int *p = field(page, name); if (p) *p = val; }
static int ex_get_global_int(const char *name, const char *alternate, int def) { return def; }
static void ex_set_global_int(const char *name, const char *alternate, int val) {}
static int vm_dd_clamp(int n, int lo, int hi) { return n < lo ? lo : n > hi ? hi : n; }
static void ex_r06_locks(int mask) {}
static void ex_gz_locks(int mask) {}
""" + functions + r"""
static void send(void (*fn)(cJSON *), const char *json)
{
    cJSON *action = cJSON_Parse(json);
    assert(action);
    fn(action);
    cJSON_Delete(action);
}
int main(void)
{
    chars[50] = chars[51] = (struct page){ .hp = 4, .maxhp = 10, .lv = 2, .ap = 1, .maxap = 5 };
    send(ex_r06_action, "{\"cheat\":\"fullHeal\",\"exCharEdit\":{\"target\":-1,\"lv\":99}}");
    assert(chars[50].hp == 10 && chars[50].ap == 5 && chars[50].lv == 99);
    assert(chars[51].hp == 4 && chars[51].ap == 1 && chars[51].lv == 2);
    send(ex_r06_action, "{\"exCharEdit\":{\"target\":51,\"lv\":99}}");
    assert(chars[51].lv == 2);
    chars[1] = (struct page){ .hp = 40, .base = 90 };
    send(ex_gz_action, "{\"exCharEdit\":{\"target\":1,\"hp\":40,\"love\":15}}");
    assert(chars[1].hp == 40 && chars[1].base == 90 && chars[1].love == 15);
    send(ex_gz_action, "{\"exCharEdit\":{\"target\":1,\"hp\":60}}");
    assert(chars[1].hp == 60 && chars[1].base == 90);
    send(ex_gz_action, "{\"exCharEdit\":{\"target\":1,\"hp\":9999,\"boostBase\":1}}");
    assert(chars[1].hp == 9999 && chars[1].base == 9999);
}
""", [ROOT / "src/cJSON.c"], ["-lm"])

    def test_haharanman_assist_transitions(self):
        source = "src/modifier_extra.inc"
        state = re.search(r"static struct \{[^{}]*\} hhr_assists;", (ROOT / source).read_text()).group()
        functions = "\n".join(extract_function(source, fn) for fn in (
            "ex_hhr_reset_assists", "ex_hhr_config_assists"
        ))
        compile_and_run(r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
struct page { int nr_vars, values[6]; };
union vm_value { int i; };
static struct page global = { .nr_vars = 1 }, cfg = { .values = {0, 1, 0, 0, 1, 0} };
static struct { struct page *page; } heap[] = {{&global}};
static uint32_t seq = 1;
static int vm_find_global_idx(const char *name, const char *alternate) { return 0; }
static union vm_value global_get(int idx) { return (union vm_value){ .i = 1 }; }
static struct page *vm_safe_get_page(int slot) { return &cfg; }
static uint32_t heap_get_seq(int slot) { return seq; }
static int field(const char *name)
{
    const char *fields[] = {"<SkipSpend>", "<SkipUseCount>", "<BoostExp>",
        "<DisableTroll>", "<DisableAbleActionTimezone>", "<DisableCounterCondition>"};
    for (int i = 0; i < 6; i++) if (!strcmp(fields[i], name)) return i;
    assert(false);
}
static int vm_get_field_int(struct page *p, const char *name, const char *alt, int def)
{ return p->values[field(name)]; }
static void vm_set_field_int(struct page *p, const char *name, const char *alt, int val)
{ p->values[field(name)] = val; }
""" + state + functions + r"""
int main(void)
{
    const int initial[] = {0, 1, 0, 0, 1, 0}, all[] = {1, 1, 1, 1, 1, 1};
    ex_hhr_config_assists(12, false);
    ex_hhr_config_assists(12, false);
    assert(!memcmp(cfg.values, all, sizeof(all)));
    ex_hhr_config_assists(8, false);
    assert(!memcmp(cfg.values, initial, 3 * sizeof(int)) && cfg.values[3] == 1);
    ex_hhr_config_assists(0, false);
    assert(!memcmp(cfg.values, initial, sizeof(initial)));
    ex_hhr_config_assists(4, false);
    ex_hhr_config_assists(12, true);
    ex_hhr_config_assists(0, false);
    assert(!memcmp(cfg.values, all, sizeof(all)));
    ex_hhr_config_assists(12, false);
    seq++;
    memcpy(cfg.values, initial, sizeof(initial));
    ex_hhr_config_assists(12, false);
    ex_hhr_config_assists(0, false);
    assert(!memcmp(cfg.values, initial, sizeof(initial)));
    ex_hhr_reset_assists();
    assert(!hhr_assists.active_mask);
}
""", [])

    def test_haruka_mirrored_anti_cheat_and_battle_sync(self):
        source = "src/modifier_extra.inc"
        functions = "\n".join(extract_function(source, fn) for fn in (
            "ex_json_int", "ex_json_cheat_is",
            "ex_hk_base_status_arr", "ex_hk_chara_arr", "ex_hk_in_battle",
            "ex_hk_get_base_status", "ex_hk_set_base_status",
            "ex_hk_set_chara_field", "ex_hk_chara_name",
            "ex_hk_populate", "ex_hk_locks", "ex_hk_action",
        ))
        compile_and_run(r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "cJSON.h"

enum page_kind {
    PK_BS_WRAP = 1, PK_BS_ARR, PK_BS_ELEM,
    PK_CH_WRAP, PK_CH_ARR, PK_CH_ELEM,
    PK_BC, PK_BE, PK_BC_HIT, PK_BE_HIT
};

struct page {
    int kind;
    int len;
    int base_slot;
    int b_data_error;
    int id, hp, hp_base, energy, energy_base, love, atk, def, react, border;
    int defeat_cnt, rape_cnt, kitiku_cnt, paralysis, use_special_cnt;
    int sai, limit_time, turn, peace, dark, libido;
};

static struct page g_bs_wrap = { .kind = PK_BS_WRAP, .b_data_error = 1 };
static struct page g_bs_arr  = { .kind = PK_BS_ARR,  .len = 0, .base_slot = 100 };
static struct page g_bs_elems[5];

static struct page g_ch_wrap = { .kind = PK_CH_WRAP, .b_data_error = 1 };
static struct page g_ch_arr  = { .kind = PK_CH_ARR,  .len = 0, .base_slot = 200 };
static struct page g_ch_elems[15];

static struct page g_bc      = { .kind = PK_BC };
static struct page g_be      = { .kind = PK_BE };
static struct page g_bc_hit  = { .kind = PK_BC_HIT, .len = 0 };
static struct page g_be_hit  = { .kind = PK_BE_HIT, .len = 0 };

static struct page *vm_get_global_page(const char *name, const char *alt)
{
    (void)alt;
    if (!strcmp(name, "g_cBaseStatus")) return &g_bs_wrap;
    if (!strcmp(name, "g_cCharacter")) return &g_ch_wrap;
    if (!strcmp(name, "g_cBattleCharaData")) return &g_bc;
    if (!strcmp(name, "g_cBattleEnemyData")) return &g_be;
    return NULL;
}

static struct page *vm_get_field_page(struct page *p, const char *name, const char *alt)
{
    (void)alt;
    if (!p) return NULL;
    if (p->kind == PK_BS_WRAP && !strcmp(name, "m_acBaseStatus")) return &g_bs_arr;
    if (p->kind == PK_CH_WRAP && !strcmp(name, "m_acCharaBase")) return &g_ch_arr;
    if (p->kind == PK_BC && !strcmp(name, "m_abHitTable")) return &g_bc_hit;
    if (p->kind == PK_BE && !strcmp(name, "m_abHitTable")) return &g_be_hit;
    return NULL;
}

static int vm_dd_array_len(struct page *p) { return p ? p->len : 0; }
static int vm_dd_array_elem_slot(struct page *p, int idx)
{
    if (!p || idx < 0 || idx >= p->len) return -1;
    return p->base_slot + idx;
}
static struct page *vm_safe_get_page(int slot)
{
    if (slot >= 100 && slot < 105) return &g_bs_elems[slot - 100];
    if (slot >= 200 && slot < 215) return &g_ch_elems[slot - 200];
    return NULL;
}

static int *field_ptr(struct page *p, const char *name)
{
    if (!p) return NULL;
    if (!strcmp(name, "m_bDataError")) return &p->b_data_error;
    if (!strcmp(name, "m_nID")) return &p->id;
    if (!strcmp(name, "m_nHitPoint")) return &p->hp;
    if (!strcmp(name, "m_nHitPointBase")) return &p->hp_base;
    if (!strcmp(name, "m_nEnergy")) return &p->energy;
    if (!strcmp(name, "m_nEnergyBase")) return &p->energy_base;
    if (!strcmp(name, "m_nLovePoint")) return &p->love;
    if (!strcmp(name, "m_nAttack")) return &p->atk;
    if (!strcmp(name, "m_nDeffense")) return &p->def;
    if (!strcmp(name, "m_nReact")) return &p->react;
    if (!strcmp(name, "m_nBorderPoint")) return &p->border;
    if (!strcmp(name, "m_nDefeatCount")) return &p->defeat_cnt;
    if (!strcmp(name, "m_nRapeCount")) return &p->rape_cnt;
    if (!strcmp(name, "m_nKitikuCount")) return &p->kitiku_cnt;
    if (!strcmp(name, "m_nParalysis")) return &p->paralysis;
    if (!strcmp(name, "m_nUseSpecialCnt")) return &p->use_special_cnt;
    if (!strcmp(name, "m_nNowSai")) return &p->sai;
    if (!strcmp(name, "m_nLimitTime")) return &p->limit_time;
    if (!strcmp(name, "m_nTurn")) return &p->turn;
    if (!strcmp(name, "m_nPeacePoint")) return &p->peace;
    if (!strcmp(name, "m_nDarkPoint")) return &p->dark;
    if (!strcmp(name, "m_nLibido")) return &p->libido;
    return NULL;
}

static int32_t vm_get_field_int(struct page *p, const char *name, const char *alt, int32_t def)
{
    (void)alt;
    int *fp = field_ptr(p, name);
    return fp ? *fp : def;
}
static void vm_set_field_int(struct page *p, const char *name, const char *alt, int32_t val)
{
    (void)alt;
    int *fp = field_ptr(p, name);
    assert(fp != NULL);
    *fp = val;
}
static int32_t vm_dd_clamp(int32_t n, int32_t lo, int32_t hi)
{
    return n < lo ? lo : (n > hi ? hi : n);
}

""" + functions + r"""

static void send(const char *json)
{
    cJSON *act = cJSON_Parse(json);
    assert(act != NULL);
    ex_hk_action(act);
    cJSON_Delete(act);
}

int main(void)
{
    /* 1. Title screen (empty arrays) -> inGame=false, inBattle=false, no crash. */
    cJSON *st0 = cJSON_CreateObject();
    ex_hk_populate(st0);
    assert(!cJSON_IsTrue(cJSON_GetObjectItem(st0, "inGame")));
    assert(!cJSON_IsTrue(cJSON_GetObjectItem(st0, "inBattle")));
    assert(cJSON_GetArraySize(cJSON_GetObjectItem(st0, "exCharacters")) == 0);
    cJSON_Delete(st0);

    /* 2. Populate 5x mirrored base status + 3 heroines x 5 mirror copies. */
    g_bs_arr.len = 5;
    for (int i = 0; i < 5; i++) {
        g_bs_elems[i] = (struct page){
            .kind = PK_BS_ELEM, .sai = 3, .limit_time = 90, .turn = 5,
            .peace = 50, .dark = 12, .libido = 20, .defeat_cnt = 4
        };
    }
    g_ch_arr.len = 15;
    for (int c = 0; c < 3; c++) {
        for (int m = 0; m < 5; m++) {
            g_ch_elems[c * 5 + m] = (struct page){
                .kind = PK_CH_ELEM, .id = c + 1,
                .hp = 8, .hp_base = 30, .energy = 5, .love = 25,
                .atk = 15 + c, .def = 12 + c, .react = 18 + c, .border = 2,
                .defeat_cnt = 3, .rape_cnt = 2, .kitiku_cnt = 1
            };
        }
    }
    /* Stale post-battle enemy data while m_abHitTable is freed (len == 0). */
    g_be.hp = 50;
    g_be.hp_base = 50;
    g_bc.id = 1;
    g_bc.hp = 10;
    g_bc.hp_base = 30;
    g_bc.paralysis = 2;

    cJSON *st1 = cJSON_CreateObject();
    ex_hk_populate(st1);
    assert(cJSON_IsTrue(cJSON_GetObjectItem(st1, "inGame")));
    assert(!cJSON_IsTrue(cJSON_GetObjectItem(st1, "inBattle")));
    cJSON *chars = cJSON_GetObjectItem(st1, "exCharacters");
    assert(cJSON_GetArraySize(chars) == 3);
    cJSON *c0 = cJSON_GetArrayItem(chars, 0);
    assert(cJSON_GetObjectItem(c0, "index")->valueint == 1);
    assert(cJSON_GetObjectItem(c0, "lv")->valueint == 12); /* min(15, 12, 18) */
    cJSON_Delete(st1);

    /* Outside battle, lock bit 1 must NOT mutate stale g_cBattleEnemyData. */
    ex_hk_locks(1 << 1);
    assert(g_be.hp == 50);

    /* 3. Locks 0,2,3,4,5 update ALL 5 mirror copies identically and clear m_bDataError. */
    g_bs_wrap.b_data_error = 1;
    g_ch_wrap.b_data_error = 1;
    ex_hk_locks((1 << 0) | (1 << 2) | (1 << 3) | (1 << 4) | (1 << 5));
    assert(g_bs_wrap.b_data_error == 0);
    assert(g_ch_wrap.b_data_error == 0);
    for (int i = 0; i < 5; i++) {
        assert(g_bs_elems[i].sai == 8);
        assert(g_bs_elems[i].peace == 100);
        assert(g_bs_elems[i].dark == 0);
    }
    for (int i = 0; i < 15; i++) {
        assert(g_ch_elems[i].hp == 30);
        assert(g_ch_elems[i].love == 99);
        assert(g_ch_elems[i].energy == 99);
    }

    /* 4. Enter battle (m_abHitTable len == 5): bit 0 heals & cures, bit 1 -> 1 HP, 0 stays 0. */
    g_bc_hit.len = 5;
    g_be_hit.len = 5;
    g_bc.id = 1; g_bc.hp = 10; g_bc.hp_base = 30; g_bc.energy = 4; g_bc.energy_base = 40;
    g_bc.paralysis = 3; g_bc.use_special_cnt = 4;
    g_be.hp = 80;
    ex_hk_locks((1 << 0) | (1 << 1) | (1 << 5));
    assert(g_bc.hp == 30 && g_bc.energy_base == 99 && g_bc.energy == 99);
    assert(g_bc.paralysis == 0 && g_bc.use_special_cnt == 0);
    assert(g_be.hp == 1);
    g_be.hp = 0; /* Dead enemy must never be revived to 1 HP. */
    ex_hk_locks(1 << 1);
    assert(g_be.hp == 0);

    /* 5. exCharEdit single target (ID 1) updates all 5 copies + live battle chara, ignores ID 2/3. */
    send("{\"exCharEdit\":{\"target\":1,\"hpMax\":99,\"hp\":99,\"love\":80,\"energy\":95,\"atk\":88,\"def\":77,\"spd\":66,\"border\":10}}");
    for (int m = 0; m < 5; m++) {
        assert(g_ch_elems[m].hp_base == 99 && g_ch_elems[m].hp == 99);
        assert(g_ch_elems[m].love == 80 && g_ch_elems[m].energy == 80); /* energy clamped to love */
        assert(g_ch_elems[m].atk == 88 && g_ch_elems[m].def == 77 && g_ch_elems[m].react == 66);
        assert(g_ch_elems[m].border == 10);
    }
    assert(g_bc.hp_base == 99 && g_bc.hp == 99 && g_bc.energy_base == 80 && g_bc.energy == 80);
    assert(g_bc.atk == 88 && g_bc.def == 77 && g_bc.react == 66);
    assert(g_ch_elems[5].atk == 16); /* ID 2 untouched */

    /* 6. clearDefeats zeroes defeat/rape/kitiku across all 5 mirror copies and base status. */
    send("{\"cheat\":\"clearDefeats\",\"libido\":55,\"days\":120}");
    for (int i = 0; i < 5; i++) {
        assert(g_bs_elems[i].defeat_cnt == 0);
        assert(g_bs_elems[i].libido == 55);
        assert(g_bs_elems[i].limit_time == 120);
    }
    for (int i = 0; i < 15; i++) {
        assert(g_ch_elems[i].defeat_cnt == 0 && g_ch_elems[i].rape_cnt == 0 && g_ch_elems[i].kitiku_cnt == 0);
    }
    return 0;
}
""", [ROOT / "src/cJSON.c"], ["-lm"])

    def test_evenicle2_item_modifier(self):
        source = "src/modifier_extra.inc"
        functions = "\n".join(extract_function(source, fn) for fn in (
            "ex_ev2_item_array",
            "ex_ev2_item_name_utf8",
            "ex_ev2_populate_items",
            "ex_ev2_apply_item_edits",
        ))
        compile_and_run(r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

#define STRUCT_PAGE 1
struct page {
    int type, nr_vars;
    int id, item_type, rank, count;
    const char *name, *disp, *ranked, *comment;
};
static struct page g_mgr, g_list, g_arr;
static struct page g_items[4];

static struct page *vm_get_global_page(const char *key, const char *alt)
{
    (void)alt;
    return strcmp(key, "g_clItemManager") == 0 ? &g_mgr : NULL;
}
static struct page *vm_get_field_page(struct page *p, const char *key, const char *alt)
{
    (void)alt;
    if (p == &g_mgr && strcmp(key, "m_clItemInfoList") == 0) return &g_list;
    if (p == &g_list && strcmp(key, "m_ItemData") == 0) return &g_arr;
    return NULL;
}
static int vm_dd_array_len(struct page *p) { return p == &g_arr ? 4 : 0; }
static int vm_dd_array_elem_slot(struct page *p, int i) { (void)p; return i; }
static struct page *vm_safe_get_page(int slot) { return (slot >= 0 && slot < 4) ? &g_items[slot] : NULL; }
static int vm_get_field_int(struct page *p, const char *key, const char *alt, int def)
{
    (void)alt;
    if (!strcmp(key, "m_Id")) return p->id;
    if (!strcmp(key, "m_Type")) return p->item_type;
    if (!strcmp(key, "m_Rank")) return p->rank;
    if (!strcmp(key, "m_HaveCount")) return p->count;
    return def;
}
static void vm_set_field_int(struct page *p, const char *key, const char *alt, int val)
{
    (void)alt;
    if (!strcmp(key, "m_HaveCount")) p->count = val;
}
static char *vm_dd_get_field_utf8(struct page *p, const char *key, const char *alt)
{
    (void)alt;
    const char *s = NULL;
    if (!strcmp(key, "m_Name")) s = p->name;
    else if (!strcmp(key, "m_DispName")) s = p->disp;
    else if (!strcmp(key, "m_NameWithRank")) s = p->ranked;
    else if (!strcmp(key, "m_Comment")) s = p->comment;
    return s ? strdup(s) : NULL;
}
static int vm_dd_clamp(int n, int lo, int hi) { return n < lo ? lo : n > hi ? hi : n; }
""" + functions + r"""
int main(void)
{
    /* [0] dummy sentinel, [1] consumable, [2] ranked weapon, [3] dropped empty slot */
    g_items[0] = (struct page){ STRUCT_PAGE, 17, -2147483647, 0, 0, 0, "DUMMY", "DUMMY", "", "" };
    g_items[1] = (struct page){ STRUCT_PAGE, 17, 10, 0, 0, 3, "Potion", "HP Potion", "", "Heals HP" };
    g_items[2] = (struct page){ STRUCT_PAGE, 17, 20, 1, 2, 1, "Sword", "Iron Sword", "Iron Sword +2", "ATK+12" };
    g_items[3] = (struct page){ STRUCT_PAGE, 17, -2147483648, 0, 0, 0, "", "", "", "" };

    cJSON *root = cJSON_CreateObject();
    ex_ev2_populate_items(root);
    assert(strcmp(cJSON_GetObjectItem(root, "modItemKind")->valuestring, "item") == 0);
    cJSON *arr = cJSON_GetObjectItem(root, "modItems");
    assert(cJSON_GetArraySize(arr) == 2);
    cJSON *it1 = cJSON_GetArrayItem(arr, 0);
    assert(cJSON_GetObjectItem(it1, "itemId")->valueint == 1);
    assert(strcmp(cJSON_GetObjectItem(it1, "name")->valuestring, "HP Potion") == 0);
    assert(strcmp(cJSON_GetObjectItem(it1, "category")->valuestring, "consumable") == 0);
    assert(cJSON_GetObjectItem(it1, "count")->valueint == 3);
    assert(cJSON_GetObjectItem(it1, "maxCount")->valueint == 99);
    cJSON *it2 = cJSON_GetArrayItem(arr, 1);
    assert(cJSON_GetObjectItem(it2, "itemId")->valueint == 2);
    assert(strcmp(cJSON_GetObjectItem(it2, "name")->valuestring, "Iron Sword +2") == 0);
    assert(strcmp(cJSON_GetObjectItem(it2, "category")->valuestring, "equip") == 0);
    cJSON_Delete(root);

    /* Single modItemEdit sets count (clamped to [0, 99]). */
    cJSON *a1 = cJSON_Parse("{\"modItemEdit\":{\"id\":\"1\",\"count\":50}}");
    ex_ev2_apply_item_edits(a1);
    assert(g_items[1].count == 50);
    cJSON_Delete(a1);

    /* Batch modItemEdits supports relative add with overflow clamping and ignores dummy/empty slots. */
    cJSON *a2 = cJSON_Parse("{\"modItemEdits\":[{\"itemId\":1,\"add\":2147483647},{\"id\":\"2\",\"count\":0},{\"itemId\":0,\"count\":99},{\"itemId\":3,\"count\":5}]}");
    ex_ev2_apply_item_edits(a2);
    assert(g_items[1].count == 99);
    assert(g_items[2].count == 0);
    assert(g_items[0].count == 0);
    assert(g_items[3].count == 0);
    cJSON_Delete(a2);
    return 0;
}
""", [ROOT / "src/cJSON.c"], ["-lm"])
