#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdl_compat.h"
#include "cJSON.h"
#include "ald_manager.h"
#include "nact.h"
#include "utfsjis.h"
#include "variable.h"
#include "escalayer_modifier.h"

#define ESC_LOCK_HP_FULL     (1 << 0)
#define ESC_LOCK_LIBIDO_MAX  (1 << 1)
#define ESC_LOCK_ONEHIT      (1 << 2)
#define ESC_LOCK_LOVE_MAX    (1 << 3)

enum s35_mod_game {
	S35_GAME_NONE = 0,
	S35_GAME_ESCALAYER,
	S35_GAME_DAIAKUJI,
	S35_GAME_RANCE5D,
	S35_GAME_TSUMAMIGUI,
	S35_GAME_KICHIKUOU,
	S35_GAME_KAERUNYO,
};

static pthread_mutex_t live_state_lock = PTHREAD_MUTEX_INITIALIZER;
static char *live_state_json;
static bool published;
static uint32_t last_publish_tick;

char *xsystem35_modifier_live_state(void) {
	pthread_mutex_lock(&live_state_lock);
#ifdef ALICEHUB_IOS
	char *out = live_state_json ? strdup(live_state_json) : NULL;
#else
	char *out = strdup(live_state_json ? live_state_json : "{}");
#endif
	pthread_mutex_unlock(&live_state_lock);
	return out;
}

static void publish_live_state_json(char *out) {
	pthread_mutex_lock(&live_state_lock);
	char *old = live_state_json;
	live_state_json = out;
	pthread_mutex_unlock(&live_state_lock);
	free(old);
}

static pthread_mutex_t action_lock = PTHREAD_MUTEX_INITIALIZER;
static int esc_live_locks = 0;
static int last_applied_locks = -1;
#define MAX_PENDING_ACTIONS 16
static char pending_actions[MAX_PENDING_ACTIONS][64];
static int pending_action_count = 0;
static bool pending_restart = false;

static pthread_mutex_t esc_cache_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
	char **ain_ptr;
	int varnum;
	const char *sco_fname;
	bool checked;
	enum s35_mod_game game;
	/* Escalayer */
	int hp, hp_max, hp_max_cap;
	int atk, def, rsp;
	int atk_cap, def_cap, rsp_cap;
	int base_atk, base_def, base_rsp;
	int libido, libido_max;
	int d2, d2_max, love, love_cap, training, training_cap, peace;
	int enemy_hp, enemy_hp_max, enemy_sel;
	int clear_count, ed_flags, cg_seen;
	int easy_menu, easy_menu2, hard_menu, hissatsu_flags;
	int recall_vars[16];
	int recall_count;
	/* Daiakuji */
	int da_gold, da_debt, da_debt_monthly, da_subsidy;
	int da_hp, da_hp_max, da_loyalty, da_unit_ctrl, da_unit_cnt, da_unit_max;
	int da_security, da_popular, da_item_equip, da_sit;
	/* Rance 5D */
	int r5d_cur_hp, r5d_hp0, r5d_atk0, r5d_def0, r5d_mag0, r5d_res0, r5d_eva0;
	int r5d_actions, r5d_goldbar, r5d_exporb, r5d_durability;
	int r5d_love_vars[4];
	/* Tsumamigui */
	int tm1_stamina, tm1_kanae, tm1_chiho, tm1_aibu, tm1_paizuri, tm1_fera, tm1_honban, tm1_lv, tm1_exp;
	/* Kichikuou Rance */
	bool kr_probed;
	int kr_gold, kr_month, kr_week, kr_cmd_base, kr_sub_base;
} esc_cache;

static bool str_contains_icase(const char *hay, const char *needle) {
	if (!hay || !needle || !needle[0])
		return false;
	size_t nlen = strlen(needle);
	for (const char *p = hay; *p; p++) {
		size_t i = 0;
		while (i < nlen && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
			i++;
		if (i == nlen)
			return true;
	}
	return false;
}

static enum s35_mod_game parse_catalog_game_id(const char *catalog_id) {
	if (!catalog_id || !catalog_id[0])
		return S35_GAME_NONE;
	if (strcmp(catalog_id, "escalayer") == 0)
		return S35_GAME_ESCALAYER;
	if (strcmp(catalog_id, "daiakuji") == 0)
		return S35_GAME_DAIAKUJI;
	if (strcmp(catalog_id, "rance5d") == 0)
		return S35_GAME_RANCE5D;
	if (strcmp(catalog_id, "tsumamigui") == 0)
		return S35_GAME_TSUMAMIGUI;
	if (strcmp(catalog_id, "kichikuou") == 0)
		return S35_GAME_KICHIKUOU;
	if (strcmp(catalog_id, "kaerunyo") == 0)
		return S35_GAME_KAERUNYO;
	return S35_GAME_NONE;
}

static enum s35_mod_game detect_sco_game(const char *sco, const char *catalog_id) {
	if (!sco)
		return S35_GAME_NONE;
	if (catalog_id && catalog_id[0]) {
		if (strcmp(catalog_id, "kichikuou") == 0)
			return S35_GAME_KICHIKUOU;
		if (strcmp(catalog_id, "kaerunyo") == 0)
			return S35_GAME_KAERUNYO;
		if (str_contains_icase(catalog_id, "kaerualice"))
			return S35_GAME_NONE;
	}
	if (str_contains_icase(sco, "kichiku") || strstr(sco, "鬼畜王") || strstr(sco, "\x8b\x53\x92\x7b\x89\xa4"))
		return S35_GAME_KICHIKUOU;
	if ((str_contains_icase(sco, "kaeru") || str_contains_icase(sco, "panyo") ||
	     strstr(sco, "ぱにょ") || strstr(sco, "\xe3\x81\xaf\xe3\x82\x9a\xe3\x81\xab\xe3\x82\x87") ||
	     strstr(sco, "\x82\xcf\x82\xc9\x82\xe5") ||
	     strstr(sco, "\xa4\xd1\xa4\xcb\xa4\xe7") ||
	     strstr(sco, "かえる") || strstr(sco, "青蛙")) &&
	    !str_contains_icase(sco, "alice") &&
	    !strstr(sco, "アリス") && !strstr(sco, "国にょ") &&
	    !strstr(sco, "蛙国") && !strstr(sco, "蛙國"))
		return S35_GAME_KAERUNYO;
	if (str_contains_icase(sco, "doki_sa") || str_contains_icase(sco, "escalayer") || strstr(sco, "超昂"))
		return S35_GAME_ESCALAYER;
	if (str_contains_icase(sco, "daiaku") || strstr(sco, "大悪司") || strstr(sco, "大恶司"))
		return S35_GAME_DAIAKUJI;
	return S35_GAME_NONE;
}

struct s35_var_table_cache {
	int count;
	char **gbk_utf;
	char **sjis_utf;
};

static void var_table_cache_init(struct s35_var_table_cache *tc) {
	memset(tc, 0, sizeof(*tc));
	if (!nact || nact->ain.varnum <= 0 || !nact->ain.var)
		return;
	int n = nact->ain.varnum;
	tc->count = n;
	tc->gbk_utf = calloc((size_t)n, sizeof(char *));
	tc->sjis_utf = calloc((size_t)n, sizeof(char *));
	if (!tc->gbk_utf || !tc->sjis_utf) {
		free(tc->gbk_utf);
		free(tc->sjis_utf);
		memset(tc, 0, sizeof(*tc));
		return;
	}
	for (int i = 0; i < n; i++) {
		const char *raw = v_name(i);
		if (!raw || !raw[0])
			continue;
		bool non_ascii = false;
		for (const unsigned char *p = (const unsigned char *)raw; *p; p++) {
			if (*p >= 0x80) {
				non_ascii = true;
				break;
			}
		}
		if (!non_ascii)
			continue;
		tc->gbk_utf[i] = (char *)gbk2utf((const uint8_t *)raw);
		tc->sjis_utf[i] = (char *)sjis2utf((const uint8_t *)raw);
	}
}

static void var_table_cache_free(struct s35_var_table_cache *tc) {
	if (!tc)
		return;
	for (int i = 0; i < tc->count; i++) {
		free(tc->gbk_utf ? tc->gbk_utf[i] : NULL);
		free(tc->sjis_utf ? tc->sjis_utf[i] : NULL);
	}
	free(tc->gbk_utf);
	free(tc->sjis_utf);
	memset(tc, 0, sizeof(*tc));
}

static int find_var_multi_cached(const struct s35_var_table_cache *tc,
		const char *sjis_name, const char *utf8_name, const char *sc_utf8_name) {
	if (!nact || nact->ain.varnum <= 0 || !nact->ain.var)
		return -1;
	uint8_t *gbk_name = utf8_name ? utf2gbk((const uint8_t *)utf8_name) : NULL;
	uint8_t *sc_gbk_name = sc_utf8_name ? utf2gbk((const uint8_t *)sc_utf8_name) : NULL;
	int found = -1;
	for (int i = 0; i < nact->ain.varnum; i++) {
		const char *n = v_name(i);
		if (!n)
			continue;
		if ((sjis_name && strcmp(n, sjis_name) == 0) ||
			(utf8_name && strcmp(n, utf8_name) == 0) ||
			(sc_utf8_name && strcmp(n, sc_utf8_name) == 0) ||
			(gbk_name && strcmp(n, (const char *)gbk_name) == 0) ||
			(sc_gbk_name && strcmp(n, (const char *)sc_gbk_name) == 0)) {
			found = i;
			break;
		}
	}
	free(gbk_name);
	free(sc_gbk_name);
	if (found >= 0 || (!utf8_name && !sc_utf8_name))
		return found;
	/* Fallback for GBK or CHS.TBL-remapped Shift-JIS VARI tables */
	int n = tc && tc->count == nact->ain.varnum ? tc->count : nact->ain.varnum;
	for (int i = 0; i < n; i++) {
		if (tc && tc->gbk_utf && tc->sjis_utf) {
			const char *u = tc->gbk_utf[i];
			if (u && ((utf8_name && strcmp(u, utf8_name) == 0) ||
				(sc_utf8_name && strcmp(u, sc_utf8_name) == 0)))
				return i;
			const char *su = tc->sjis_utf[i];
			if (su && ((utf8_name && strcmp(su, utf8_name) == 0) ||
				(sc_utf8_name && strcmp(su, sc_utf8_name) == 0)))
				return i;
		} else {
			const char *raw = v_name(i);
			if (!raw)
				continue;
			uint8_t *u = gbk2utf((const uint8_t *)raw);
			if (u) {
				bool eq = (utf8_name && strcmp((const char *)u, utf8_name) == 0) ||
					(sc_utf8_name && strcmp((const char *)u, sc_utf8_name) == 0);
				free(u);
				if (eq)
					return i;
			}
			uint8_t *su = sjis2utf((const uint8_t *)raw);
			if (su) {
				bool eq = (utf8_name && strcmp((const char *)su, utf8_name) == 0) ||
					(sc_utf8_name && strcmp((const char *)su, sc_utf8_name) == 0);
				free(su);
				if (eq)
					return i;
			}
		}
	}
	return -1;
}

static int find_var_names_cached(const struct s35_var_table_cache *tc,
		const char *sjis_name, const char *utf8_name) {
	return find_var_multi_cached(tc, sjis_name, utf8_name, NULL);
}

static void reset_cache_indices_locked(void) {
	memset(&esc_cache, 0, sizeof(esc_cache));
	esc_cache.hp = esc_cache.hp_max = esc_cache.hp_max_cap = -1;
	esc_cache.atk = esc_cache.def = esc_cache.rsp = -1;
	esc_cache.atk_cap = esc_cache.def_cap = esc_cache.rsp_cap = -1;
	esc_cache.base_atk = esc_cache.base_def = esc_cache.base_rsp = -1;
	esc_cache.libido = esc_cache.libido_max = esc_cache.d2 = esc_cache.d2_max = -1;
	esc_cache.love = esc_cache.love_cap = esc_cache.training = esc_cache.training_cap = -1;
	esc_cache.peace = esc_cache.enemy_hp = esc_cache.enemy_hp_max = esc_cache.enemy_sel = -1;
	esc_cache.clear_count = esc_cache.ed_flags = esc_cache.cg_seen = -1;
	esc_cache.easy_menu = esc_cache.easy_menu2 = esc_cache.hard_menu = esc_cache.hissatsu_flags = -1;
	esc_cache.da_gold = esc_cache.da_debt = esc_cache.da_debt_monthly = esc_cache.da_subsidy = -1;
	esc_cache.da_hp = esc_cache.da_hp_max = esc_cache.da_loyalty = esc_cache.da_unit_ctrl = -1;
	esc_cache.da_unit_cnt = esc_cache.da_unit_max = -1;
	esc_cache.da_security = esc_cache.da_popular = esc_cache.da_item_equip = esc_cache.da_sit = -1;
	esc_cache.r5d_cur_hp = esc_cache.r5d_hp0 = esc_cache.r5d_atk0 = esc_cache.r5d_def0 = -1;
	esc_cache.r5d_mag0 = esc_cache.r5d_res0 = esc_cache.r5d_eva0 = -1;
	esc_cache.r5d_actions = esc_cache.r5d_goldbar = esc_cache.r5d_exporb = esc_cache.r5d_durability = -1;
	for (int i = 0; i < 4; i++) esc_cache.r5d_love_vars[i] = -1;
	esc_cache.tm1_stamina = esc_cache.tm1_kanae = esc_cache.tm1_chiho = -1;
	esc_cache.tm1_aibu = esc_cache.tm1_paizuri = esc_cache.tm1_fera = esc_cache.tm1_honban = -1;
	esc_cache.tm1_lv = esc_cache.tm1_exp = -1;
	esc_cache.kr_probed = false;
	esc_cache.kr_gold = esc_cache.kr_month = esc_cache.kr_week = -1;
	esc_cache.kr_cmd_base = esc_cache.kr_sub_base = -1;
}

static void esc_apply_fixed_indices_locked(void) {
	/* Verified against Escalayer System39.ain (803 VARI entries). */
	if (esc_cache.love < 0) esc_cache.love = 52;
	if (esc_cache.training < 0) esc_cache.training = 53;
	if (esc_cache.d2 < 0) esc_cache.d2 = 54;
	if (esc_cache.libido < 0) esc_cache.libido = 55;
	if (esc_cache.libido_max < 0) esc_cache.libido_max = 56;
	if (esc_cache.peace < 0) esc_cache.peace = 57;
	if (esc_cache.d2_max < 0) esc_cache.d2_max = 58;
	if (esc_cache.love_cap < 0) esc_cache.love_cap = 59;
	if (esc_cache.training_cap < 0) esc_cache.training_cap = 60;
	if (esc_cache.hp < 0) esc_cache.hp = 62;
	if (esc_cache.hp_max < 0) esc_cache.hp_max = 63;
	if (esc_cache.atk < 0) esc_cache.atk = 65;
	if (esc_cache.def < 0) esc_cache.def = 66;
	if (esc_cache.rsp < 0) esc_cache.rsp = 67;
	if (esc_cache.hp_max_cap < 0) esc_cache.hp_max_cap = 68;
	if (esc_cache.atk_cap < 0) esc_cache.atk_cap = 69;
	if (esc_cache.def_cap < 0) esc_cache.def_cap = 70;
	if (esc_cache.rsp_cap < 0) esc_cache.rsp_cap = 71;
	if (esc_cache.enemy_hp_max < 0) esc_cache.enemy_hp_max = 89;
	if (esc_cache.enemy_hp < 0) esc_cache.enemy_hp = 90;
	if (esc_cache.enemy_sel < 0) esc_cache.enemy_sel = 155;
	if (esc_cache.base_atk < 0) esc_cache.base_atk = 434;
	if (esc_cache.base_def < 0) esc_cache.base_def = 435;
	if (esc_cache.base_rsp < 0) esc_cache.base_rsp = 436;
	if (esc_cache.clear_count < 0) esc_cache.clear_count = 561;
	if (esc_cache.easy_menu < 0) esc_cache.easy_menu = 562;
	if (esc_cache.easy_menu2 < 0) esc_cache.easy_menu2 = 563;
	if (esc_cache.hard_menu < 0) esc_cache.hard_menu = 564;
	if (esc_cache.ed_flags < 0) esc_cache.ed_flags = 565;
	if (esc_cache.hissatsu_flags < 0) esc_cache.hissatsu_flags = 566;
	if (esc_cache.recall_count == 0) {
		for (int i = 0; i < 7; i++)
			esc_cache.recall_vars[esc_cache.recall_count++] = 567 + i;
	}
	if (esc_cache.cg_seen < 0) esc_cache.cg_seen = 574;
}

static void da_apply_fixed_indices_locked(void) {
	/* Verified identical across Daiakuji JP & CN System39.ain. */
	if (esc_cache.da_sit < 0) esc_cache.da_sit = 127;
	if (esc_cache.da_security < 0) esc_cache.da_security = 144;
	if (esc_cache.da_unit_cnt < 0) esc_cache.da_unit_cnt = 155;
	if (esc_cache.da_unit_max < 0) esc_cache.da_unit_max = 156;
	if (esc_cache.da_unit_ctrl < 0) esc_cache.da_unit_ctrl = 160;
	if (esc_cache.da_loyalty < 0) esc_cache.da_loyalty = 164;
	if (esc_cache.da_hp < 0) esc_cache.da_hp = 170;
	if (esc_cache.da_hp_max < 0) esc_cache.da_hp_max = 171;
	if (esc_cache.da_item_equip < 0) esc_cache.da_item_equip = 214;
	if (esc_cache.da_gold < 0) esc_cache.da_gold = 238;
	if (esc_cache.da_debt < 0) esc_cache.da_debt = 334;
	if (esc_cache.da_debt_monthly < 0) esc_cache.da_debt_monthly = 335;
	if (esc_cache.da_subsidy < 0) esc_cache.da_subsidy = 337;
	if (esc_cache.da_popular < 0) esc_cache.da_popular = 446;
}

static void refresh_escalayer_cache_locked(void) {
	if (!nact)
		return;
	const char *sco0 = (nact->files.cnt[DRIFILE_SCO] > 0) ? nact->files.game_fname[DRIFILE_SCO][0] : NULL;
	if (esc_cache.checked && esc_cache.ain_ptr == nact->ain.var &&
	    esc_cache.varnum == nact->ain.varnum && esc_cache.sco_fname == sco0)
		return;

	reset_cache_indices_locked();
	esc_cache.ain_ptr = nact->ain.var;
	esc_cache.varnum = nact->ain.varnum;
	esc_cache.sco_fname = sco0;

	if (nact->ain.varnum > 0 && nact->ain.var) {
		struct s35_var_table_cache tc;
		var_table_cache_init(&tc);

		/* 1. Escalayer (probe 3 signature vars before full table) */
		esc_cache.hp = find_var_names_cached(&tc, "\x81\x99\x82\x67\x82\x6f", "☆ＨＰ");
		esc_cache.libido = esc_cache.hp >= 0 ? find_var_names_cached(&tc, "\x81\x99\x83\x8a\x83\x72\x83\x68\x81\x5b", "☆リビドー") : -1;
		esc_cache.d2 = esc_cache.libido >= 0 ? find_var_names_cached(&tc, "\x81\x99\x82\x63\x82\x51", "☆Ｄ２") : -1;
		if (esc_cache.hp >= 0 && esc_cache.libido >= 0 && esc_cache.d2 >= 0) {
			esc_cache.hp_max = find_var_names_cached(&tc, "\x81\x99\x82\x67\x82\x6f\x82\x6c\x82\x60\x82\x77", "☆ＨＰＭＡＸ");
			esc_cache.hp_max_cap = find_var_names_cached(&tc, "\x81\x99\x82\x67\x82\x6f\x82\x6c\x82\x60\x82\x77\x8d\xc5\x91\xe5\x92\x6c", "☆ＨＰＭＡＸ最大値");
			esc_cache.atk = find_var_multi_cached(&tc, "\x81\x99\x8d\x55\x8c\x82\x97\xcd", "☆攻撃力", "☆攻击力");
			esc_cache.def = find_var_names_cached(&tc, "\x81\x99\x96\x68\x8c\xe4\x97\xcd", "☆防御力");
			esc_cache.rsp = find_var_multi_cached(&tc, "\x81\x99\x94\xbd\x89\x9e\x97\xcd", "☆反応力", "☆反应力");
			esc_cache.atk_cap = find_var_multi_cached(&tc, "\x81\x99\x8d\x55\x8c\x82\x97\xcd\x8d\xc5\x91\xe5\x92\x6c", "☆攻撃力最大値", "☆攻击力最大值");
			esc_cache.def_cap = find_var_multi_cached(&tc, "\x81\x99\x96\x68\x8c\xe4\x97\xcd\x8d\xc5\x91\xe5\x92\x6c", "☆防御力最大値", "☆防御力最大值");
			esc_cache.rsp_cap = find_var_multi_cached(&tc, "\x81\x99\x94\xbd\x89\x9e\x97\xcd\x8d\xc5\x91\xe5\x92\x6c", "☆反応力最大値", "☆反应力最大值");
			esc_cache.base_atk = find_var_multi_cached(&tc, "\x81\x88\x92\xca\x8f\xed\x8d\x55\x8c\x82\x97\xcd", "∴通常攻撃力", "∴通常攻击力");
			esc_cache.base_def = find_var_names_cached(&tc, "\x81\x88\x92\xca\x8f\xed\x96\x68\x8c\xe4\x97\xcd", "∴通常防御力");
			esc_cache.base_rsp = find_var_multi_cached(&tc, "\x81\x88\x92\xca\x8f\xed\x94\xbd\x89\x9e\x97\xcd", "∴通常反応力", "∴通常反应力");
			esc_cache.libido_max = find_var_names_cached(&tc, "\x81\x99\x83\x8a\x83\x72\x83\x68\x81\x5b\x82\x6c\x82\x60\x82\x77", "☆リビドーＭＡＸ");
			esc_cache.d2_max = find_var_multi_cached(&tc, "\x81\x99\x82\x63\x82\x51\x8d\xc5\x91\xe5\x92\x6c", "☆Ｄ２最大値", "☆Ｄ２最大值");
			esc_cache.love = find_var_multi_cached(&tc, "\x81\x99\x88\xa4\x8f\xee", "☆愛情", "☆爱情");
			esc_cache.love_cap = find_var_multi_cached(&tc, "\x81\x99\x88\xa4\x8f\xee\x8d\xc5\x91\xe5\x92\x6c", "☆愛情最大値", "☆爱情最大值");
			esc_cache.training = find_var_multi_cached(&tc, "\x81\x99\x92\xb2\x8b\xb3", "☆調教", "☆调教");
			esc_cache.training_cap = find_var_multi_cached(&tc, "\x81\x99\x92\xb2\x8b\xb3\x8d\xc5\x91\xe5\x92\x6c", "☆調教最大値", "☆调教最大值");
			esc_cache.peace = find_var_names_cached(&tc, "\x81\x99\x83\x73\x81\x5b\x83\x58", "☆ピース");
			esc_cache.enemy_hp = find_var_multi_cached(&tc, "\x81\x99\x93\x47\x81\x5e\x8c\xbb\x91\xcc\x97\xcd", "☆敵／現体力", "☆敌／现体力");
			esc_cache.enemy_hp_max = find_var_multi_cached(&tc, "\x81\x99\x93\x47\x81\x5e\x91\x8d\x91\xcc\x97\xcd", "☆敵／総体力", "☆敌／总体力");
			esc_cache.enemy_sel = find_var_multi_cached(&tc, "\x81\x88\x91\x49\x91\xf0\x82\xb3\x82\xea\x82\xbd\x93\x47\x94\xd4\x8d\x86", "∴選択された敵番号", "∴选择的敌番号");
			esc_cache.clear_count = find_var_names_cached(&tc, "\x81\xa6\x83\x4e\x83\x8a\x83\x41\x89\xf1\x90\x94", "※クリア回数");
			esc_cache.easy_menu = find_var_names_cached(&tc, "\x81\xa6\x83\x43\x81\x5b\x83\x57\x81\x5b\x83\x81\x83\x6a\x83\x85\x81\x5b", "※イージーメニュー");
			esc_cache.easy_menu2 = find_var_names_cached(&tc, "\x81\xa6\x83\x43\x81\x5b\x83\x57\x81\x5b\x83\x81\x83\x6a\x83\x85\x81\x5b\x82\x51", "※イージーメニュー２");
			esc_cache.hard_menu = find_var_names_cached(&tc, "\x81\xa6\x83\x6e\x81\x5b\x83\x68\x83\x81\x83\x6a\x83\x85\x81\x5b", "※ハードメニュー");
			esc_cache.ed_flags = find_var_names_cached(&tc, "\x81\xa6\x82\x64\x82\x63", "※ＥＤ");
			esc_cache.hissatsu_flags = find_var_multi_cached(&tc, "\x81\xa6\x95\x4b\x8e\x45\x8b\x5a", "※必殺技", "※必杀技");
			esc_cache.cg_seen = find_var_names_cached(&tc, "\x81\xa6\x82\x62\x82\x66\x8c\xa9\x82\xbd", "※ＣＧ見た");
			esc_cache.game = S35_GAME_ESCALAYER;
			size_t recall_utf8_len = strlen("※回想／");
			for (int i = 0; i < nact->ain.varnum && esc_cache.recall_count < 16; i++) {
				const char *n = v_name(i);
				if (!n) continue;
				bool is_recall = strncmp(n, "\x81\xa6\x89\xf1\x91\x7a\x81\x5e", 8) == 0 ||
					strncmp(n, "※回想／", recall_utf8_len) == 0;
				if (!is_recall && tc.gbk_utf && tc.gbk_utf[i])
					is_recall = strncmp(tc.gbk_utf[i], "※回想／", recall_utf8_len) == 0;
				if (!is_recall && tc.sjis_utf && tc.sjis_utf[i])
					is_recall = strncmp(tc.sjis_utf[i], "※回想／", recall_utf8_len) == 0;
				if (is_recall)
					esc_cache.recall_vars[esc_cache.recall_count++] = i;
			}
			if (nact->ain.varnum >= 575)
				esc_apply_fixed_indices_locked();
			var_table_cache_free(&tc);
			goto done;
		}

		/* 2. Daiakuji (probe 3 signature vars first) */
		esc_cache.da_gold = find_var_names_cached(&tc, "GOLD", "GOLD");
		esc_cache.da_debt = esc_cache.da_gold >= 0 ? find_var_names_cached(&tc, "\x81\x99\x8e\xd8\x8b\xe0", "☆借金") : -1;
		esc_cache.da_hp = esc_cache.da_debt >= 0 ? find_var_names_cached(&tc, "B\x91\xcc\x97\xcd", "B体力") : -1;
		if (esc_cache.da_gold >= 0 && esc_cache.da_debt >= 0 && esc_cache.da_hp >= 0) {
			esc_cache.da_debt_monthly = find_var_names_cached(&tc, "\x81\x99\x8c\x8e\x95\xa5\x82\xa2", "☆月払い");
			esc_cache.da_subsidy = find_var_multi_cached(&tc, "\x81\x99\x95\xe2\x8f\x95\x8b\xe0", "☆補助金", "☆补助金");
			esc_cache.da_hp_max = find_var_names_cached(&tc, "B\x8d\xc5\x91\xe5\x91\xcc\x97\xcd", "B最大体力");
			esc_cache.da_loyalty = find_var_multi_cached(&tc, "B\x92\x89\x90\xbd\x90\x53", "B忠誠心", "B忠诚心");
			esc_cache.da_unit_ctrl = find_var_multi_cached(&tc, "B\x90\xa7\x8c\xe4", "B制御", "B控制");
			esc_cache.da_unit_cnt = find_var_names_cached(&tc, "G\x95\x94\x89\xba\x90\x94", "G部下数");
			esc_cache.da_unit_max = find_var_names_cached(&tc, "G\x95\x94\x89\xba\x8d\xc5\x91\xe5\x90\x94", "G部下最大数");
			esc_cache.da_security = find_var_names_cached(&tc, "R\x8e\xa1\x88\xc0\x83\x8c\x83\x78\x83\x8b", "R治安レベル");
			esc_cache.da_popular = find_var_names_cached(&tc, "\x81\x99\x83\x4d\x83\x83\x83\x8b\x83\x6f\x81\x5b\x83\x4b\x81\x5b\x90\x6c\x8b\x43", "☆ギャルバーガー人気");
			esc_cache.da_item_equip = find_var_multi_cached(&tc, "I\x91\x95\x94\xf5", "I装備", "I装备");
			esc_cache.da_sit = find_var_names_cached(&tc, "SIT", "SIT");
			esc_cache.game = S35_GAME_DAIAKUJI;
			if (nact->ain.varnum >= 447)
				da_apply_fixed_indices_locked();
			var_table_cache_free(&tc);
			goto done;
		}

		/* 3. Rance 5D (probe 3 signature vars first) */
		esc_cache.r5d_cur_hp = find_var_multi_cached(&tc, "\x81\x99\x8c\xbb\x91\xcc\x97\xcd", "☆現体力", "☆现体力");
		esc_cache.r5d_actions = esc_cache.r5d_cur_hp >= 0 ? find_var_multi_cached(&tc, "\x81\x99\x96\xc0\x8b\x7b\x8d\x73\x93\xae\x89\xf1\x90\x94", "☆迷宮行動回数", "☆迷宫行动回数") : -1;
		esc_cache.r5d_goldbar = esc_cache.r5d_actions >= 0 ? find_var_multi_cached(&tc, "\x81\x99\x82\x6a\x8b\xe0\x89\xf2", "☆Ｋ金塊", "☆Ｋ金块") : -1;
		if (esc_cache.r5d_cur_hp >= 0 && esc_cache.r5d_actions >= 0 && esc_cache.r5d_goldbar >= 0) {
			esc_cache.r5d_hp0 = find_var_names_cached(&tc, "\x81\x99\x91\xcc\x97\xcd\x82\x4f", "☆体力０");
			esc_cache.r5d_atk0 = find_var_multi_cached(&tc, "\x81\x99\x8d\x55\x8c\x82\x97\xcd\x82\x4f", "☆攻撃力０", "☆攻击力０");
			esc_cache.r5d_def0 = find_var_names_cached(&tc, "\x81\x99\x96\x68\x8c\xe4\x97\xcd\x82\x4f", "☆防御力０");
			esc_cache.r5d_mag0 = find_var_names_cached(&tc, "\x81\x99\x96\x82\x96\x40\x97\xcd\x82\x4f", "☆魔法力０");
			esc_cache.r5d_res0 = find_var_names_cached(&tc, "\x81\x99\x96\x82\x92\xef\x97\xcd\x82\x4f", "☆魔抵力０");
			esc_cache.r5d_eva0 = find_var_names_cached(&tc, "\x81\x99\x89\xf1\x94\xf0\x97\xcd\x82\x4f", "☆回避力０");
			esc_cache.r5d_exporb = find_var_multi_cached(&tc, "\x81\x99\x82\x6a\x92\xb4\x8c\x6f\x8c\xb1\x8b\xca", "☆Ｋ超経験玉", "☆Ｋ超经验玉");
			esc_cache.r5d_durability = find_var_multi_cached(&tc, "\x81\x99\x8e\x9d\x82\xbf\x95\xa8\x81\x5e\x91\xcf\x8b\x76\x93\x78", "☆持ち物／耐久度", "☆持有物／耐久度");
			esc_cache.r5d_love_vars[0] = find_var_multi_cached(&tc, "\x81\x99\x8a\x43\x91\xdb\x8e\x71\x81\x5e\x88\xa4\x82\x6f", "☆海苔子／愛Ｐ", "☆海苔子／爱Ｐ");
			esc_cache.r5d_love_vars[1] = find_var_multi_cached(&tc, "\x81\x99\x82\xa0\x82\xc4\x82\xc8\x81\x5e\x88\xa4\x82\x6f", "☆あてな／愛Ｐ", "☆あてな／爱Ｐ");
			esc_cache.r5d_love_vars[2] = find_var_multi_cached(&tc, "\x81\x99\x83\x8a\x83\x59\x83\x69\x81\x5e\x88\xa4\x82\x6f", "☆リズナ／愛Ｐ", "☆リズナ／爱Ｐ");
			esc_cache.r5d_love_vars[3] = find_var_multi_cached(&tc, "\x81\x99\x83\x52\x83\x70\x83\x93\x83\x68\x83\x93\x81\x5e\x88\xa4\x82\x6f", "☆コパンドン／愛Ｐ", "☆コパンドン／爱Ｐ");
			esc_cache.game = S35_GAME_RANCE5D;
			var_table_cache_free(&tc);
			goto done;
		}

		/* 4. Tsumamigui 1 (probe 3 signature vars first) */
		esc_cache.tm1_stamina = find_var_names_cached(&tc, "\x91\xcf\x8b\x76\x97\xcd", "耐久力");
		esc_cache.tm1_kanae = esc_cache.tm1_stamina >= 0 ? find_var_names_cached(&tc, "\x8d\x81\x95\x63\x83\x8c\x83\x78\x83\x8b", "香苗レベル") : -1;
		esc_cache.tm1_chiho = esc_cache.tm1_kanae >= 0 ? find_var_multi_cached(&tc, "\x90\xe7\x95\xe4\x83\x8c\x83\x78\x83\x8b", "千穂レベル", "千穗レベル") : -1;
		if (esc_cache.tm1_stamina >= 0 && esc_cache.tm1_kanae >= 0 && esc_cache.tm1_chiho >= 0) {
			esc_cache.tm1_aibu = find_var_multi_cached(&tc, "\x88\xa4\x95\x8f\x83\x8c\x83\x78\x83\x8b", "愛撫レベル", "爱抚レベル");
			esc_cache.tm1_paizuri = find_var_names_cached(&tc, "\x83\x70\x83\x43\x83\x59\x83\x8a\x83\x8c\x83\x78\x83\x8b", "パイズリレベル");
			esc_cache.tm1_fera = find_var_names_cached(&tc, "\x83\x74\x83\x46\x83\x89\x83\x8c\x83\x78\x83\x8b", "フェラレベル");
			esc_cache.tm1_honban = find_var_names_cached(&tc, "\x96\x7b\x94\xd4\x83\x8c\x83\x78\x83\x8b", "本番レベル");
			esc_cache.tm1_lv = find_var_names_cached(&tc, "\x83\x8c\x83\x78\x83\x8b", "レベル");
			esc_cache.tm1_exp = find_var_names_cached(&tc, "EXP", "EXP");
			esc_cache.game = S35_GAME_TSUMAMIGUI;
			var_table_cache_free(&tc);
			goto done;
		}
		var_table_cache_free(&tc);
	}

	/* 5. SCO filename or verified fixed-layout catalog hint fallback
	 *    (only games with verified fixed variable layouts fall back without VARI;
	 *     titles like Rance 5D / Tsumamigui require confirmed VARI matches so sequels
	 *     such as Tsumamigui 2 never inherit first-game cheats). */
	const char *mod_game_env = SDL_getenv("XSYSTEM35_MODIFIER_GAME");
	esc_cache.game = detect_sco_game(sco0, mod_game_env);
	if (esc_cache.game == S35_GAME_NONE) {
		enum s35_mod_game hinted = parse_catalog_game_id(mod_game_env);
		if (hinted == S35_GAME_ESCALAYER || hinted == S35_GAME_DAIAKUJI)
			esc_cache.game = hinted;
	}
	if (esc_cache.game == S35_GAME_ESCALAYER)
		esc_apply_fixed_indices_locked();
	else if (esc_cache.game == S35_GAME_DAIAKUJI)
		da_apply_fixed_indices_locked();

done:
	esc_cache.checked = true;
}

static const char *game_id_str(enum s35_mod_game g) {
	switch (g) {
	case S35_GAME_ESCALAYER:  return "escalayer";
	case S35_GAME_DAIAKUJI:   return "daiakuji";
	case S35_GAME_RANCE5D:    return "rance5d";
	case S35_GAME_TSUMAMIGUI: return "tsumamigui";
	case S35_GAME_KICHIKUOU:  return "kichikuou";
	case S35_GAME_KAERUNYO:   return "kaerunyo";
	default:                  return "";
	}
}

static inline bool esc_valid_var(int idx) {
	return idx >= 0 && idx < 65537 && (nact->ain.varnum <= 0 || idx < nact->ain.varnum);
}

static vmvar_t clamp_u16(int v) {
	if (v < 0) return 0;
	if (v > 65535) return 65535;
	return (vmvar_t)v;
}

static void esc_unlock_var_all(int var) {
	if (!esc_valid_var(var))
		return;
	struct VarRef ref;
	if (v_ref_indexed(var, 0, &ref) && ref.page > 0 && ref.page < 256 && varPage[ref.page].value) {
		int len = v_boundSliceSize(&ref);
		for (int i = ref.index; i < ref.index + len; i++) {
			if (varPage[ref.page].value[i] == 0)
				varPage[ref.page].value[i] = 1;
		}
	} else {
		if (sysVar[var] == 0)
			sysVar[var] = 1;
	}
}

static int esc_count_unlocked(int var) {
	if (!esc_valid_var(var))
		return 0;
	struct VarRef ref;
	if (v_ref_indexed(var, 0, &ref) && ref.page > 0 && ref.page < 256 && varPage[ref.page].value) {
		int len = v_boundSliceSize(&ref);
		int cnt = 0;
		for (int i = ref.index; i < ref.index + len; i++) {
			if (varPage[ref.page].value[i] != 0)
				cnt++;
		}
		return cnt;
	}
	return sysVar[var];
}

static int s35_read_first(int var) {
	if (!esc_valid_var(var))
		return 0;
	struct VarRef ref;
	if (v_ref_indexed(var, 0, &ref) && ref.page > 0 && ref.page < 256 && varPage[ref.page].value)
		return varPage[ref.page].value[ref.index];
	return sysVar[var];
}

static void s35_set_var_min_all(int var, vmvar_t min_val, bool nonzero_only) {
	if (!esc_valid_var(var))
		return;
	struct VarRef ref;
	if (v_ref_indexed(var, 0, &ref) && ref.page > 0 && ref.page < 256 && varPage[ref.page].value) {
		int len = v_boundSliceSize(&ref);
		if (len > 512) len = 512;
		for (int i = ref.index; i < ref.index + len; i++) {
			vmvar_t cur = varPage[ref.page].value[i];
			if ((!nonzero_only || cur > 0) && cur < min_val)
				varPage[ref.page].value[i] = min_val;
		}
	} else {
		if ((!nonzero_only || sysVar[var] > 0) && sysVar[var] < min_val)
			sysVar[var] = min_val;
	}
}

static void s35_copy_array_or_scalar(int dst_var, int src_var) {
	if (!esc_valid_var(dst_var) || !esc_valid_var(src_var))
		return;
	struct VarRef rd, rs;
	if (v_ref_indexed(dst_var, 0, &rd) && rd.page > 0 && rd.page < 256 && varPage[rd.page].value &&
	    v_ref_indexed(src_var, 0, &rs) && rs.page > 0 && rs.page < 256 && varPage[rs.page].value) {
		int len = v_boundSliceSize(&rd);
		int slen = v_boundSliceSize(&rs);
		if (slen < len) len = slen;
		if (len > 512) len = 512;
		for (int i = 0; i < len; i++) {
			vmvar_t mv = varPage[rs.page].value[rs.index + i];
			if (mv > 0 && varPage[rd.page].value[rd.index + i] < mv)
				varPage[rd.page].value[rd.index + i] = mv;
		}
	} else {
		vmvar_t mv = sysVar[src_var];
		if (mv > 0 && sysVar[dst_var] < mv)
			sysVar[dst_var] = mv;
	}
}

/*
 * Daiakuji unit arrays (B体力/B最大体力/B忠誠心/B制御) share dedicated varPages
 * across all organizations, with 組織設定 dynamically rebinding DS offset to
 * 部下位置. Org 1 (the player's faction) always occupies 1-based indices
 * [1 .. G部下数[1]] at offset 0 of each backing page.
 */
static struct VarPage *da_bound_page(int var) {
	if (!esc_valid_var(var))
		return NULL;
	int page = v_boundPage(var);
	if (page <= 0 || page >= 256 || !varPage[page].value)
		return NULL;
	return &varPage[page];
}

static void esc_add_stat_locked(int var, int base_var, int cap_var, int delta) {
	if (!esc_valid_var(var))
		return;
	vmvar_t next = clamp_u16((int)sysVar[var] + delta);
	sysVar[var] = next;
	if (esc_valid_var(cap_var) && sysVar[cap_var] < next)
		sysVar[cap_var] = next;
	/* In Escalayer battles, _42戦闘.SCO restores ☆攻撃/防御/反応力 from ∴通常*
	 * on buff expiry and battle end. Sync ∴通常* when active so mid-battle boosts persist. */
	if (esc_valid_var(base_var) && sysVar[base_var] > 0)
		sysVar[base_var] = next;
}

static void esc_set_enemy_hp_one_locked(void) {
	if (!esc_valid_var(esc_cache.enemy_hp))
		return;
	struct VarPage *pg = da_bound_page(esc_cache.enemy_hp);
	if (pg && pg->size > 1) {
		int sel = esc_valid_var(esc_cache.enemy_sel) ? (int)sysVar[esc_cache.enemy_sel] : 0;
		if (sel > 0 && sel < pg->size && pg->value[sel] > 1)
			pg->value[sel] = 1;
		int limit = pg->size < 64 ? pg->size : 64;
		for (int i = 1; i < limit; i++) {
			if (pg->value[i] > 1)
				pg->value[i] = 1;
		}
		return;
	}
	if (sysVar[esc_cache.enemy_hp] > 1)
		sysVar[esc_cache.enemy_hp] = 1;
}

static int esc_read_enemy_stat_locked(int var) {
	if (!esc_valid_var(var))
		return 0;
	struct VarPage *pg = da_bound_page(var);
	if (pg && pg->size > 1) {
		int sel = esc_valid_var(esc_cache.enemy_sel) ? (int)sysVar[esc_cache.enemy_sel] : 0;
		if (sel > 0 && sel < pg->size)
			return pg->value[sel];
		int limit = pg->size < 64 ? pg->size : 64;
		for (int i = 1; i < limit; i++) {
			if (pg->value[i] > 0)
				return pg->value[i];
		}
		return 0;
	}
	return sysVar[var];
}

static int da_ally_count(void) {
	struct VarPage *cnt_pg = da_bound_page(esc_cache.da_unit_cnt);
	int cnt = (cnt_pg && cnt_pg->size > 1) ? cnt_pg->value[1] : 0;
	struct VarPage *max_pg = da_bound_page(esc_cache.da_unit_max);
	int cap = (max_pg && max_pg->size > 1 && max_pg->value[1] > 0) ? max_pg->value[1] : 60;
	if (cnt > cap)
		cnt = cap;
	return cnt;
}

static bool da_ally_active(const struct VarPage *ctrl_pg, const struct VarPage *hp_max_pg, int i) {
	if (ctrl_pg && i < ctrl_pg->size && ctrl_pg->value[i] == 0)
		return false;
	if (hp_max_pg && i < hp_max_pg->size && hp_max_pg->value[i] == 0)
		return false;
	return true;
}

static void da_clear_debt(void) {
	if (esc_valid_var(esc_cache.da_debt))
		sysVar[esc_cache.da_debt] = 0;
	if (esc_valid_var(esc_cache.da_debt_monthly))
		sysVar[esc_cache.da_debt_monthly] = 0;
}

static void da_boost_ally_hp(bool raise_max) {
	struct VarPage *hp_pg = da_bound_page(esc_cache.da_hp);
	struct VarPage *hp_max_pg = da_bound_page(esc_cache.da_hp_max);
	struct VarPage *ctrl_pg = da_bound_page(esc_cache.da_unit_ctrl);
	if (!hp_pg)
		return;
	int cnt = da_ally_count();
	for (int i = 1; i <= cnt && i < hp_pg->size; i++) {
		if (!da_ally_active(ctrl_pg, hp_max_pg, i))
			continue;
		if (hp_max_pg && i < hp_max_pg->size) {
			if (raise_max && hp_max_pg->value[i] < 999)
				hp_max_pg->value[i] = 999;
			vmvar_t target = hp_max_pg->value[i];
			if (target > 0 && hp_pg->value[i] < target)
				hp_pg->value[i] = target;
		} else if (hp_pg->value[i] > 0 && hp_pg->value[i] < 999) {
			hp_pg->value[i] = 999;
		}
	}
}

static void da_max_loyalty_and_popular(void) {
	struct VarPage *loy_pg = da_bound_page(esc_cache.da_loyalty);
	struct VarPage *ctrl_pg = da_bound_page(esc_cache.da_unit_ctrl);
	struct VarPage *hp_max_pg = da_bound_page(esc_cache.da_hp_max);
	if (loy_pg) {
		int cnt = da_ally_count();
		for (int i = 1; i <= cnt && i < loy_pg->size; i++) {
			if (!da_ally_active(ctrl_pg, hp_max_pg, i))
				continue;
			if (loy_pg->value[i] < 99)
				loy_pg->value[i] = 99;
		}
	}
	if (esc_valid_var(esc_cache.da_popular) && sysVar[esc_cache.da_popular] < 100)
		sysVar[esc_cache.da_popular] = 100;
}

static void da_restore_security(void) {
	/* R治安レベル: 0 = 良好 (best), 1 = 普通, 2 = 恶化 (half rev), 3 = 无法 (0 rev) */
	struct VarPage *sec_pg = da_bound_page(esc_cache.da_security);
	if (!sec_pg)
		return;
	int end = sec_pg->size;
	if (end > 38)
		end = 38;
	for (int i = 1; i < end; i++)
		sec_pg->value[i] = 0;
}

static void da_unlock_all_items(void) {
	/* I装備[1..48]: 99 = unowned, 0 = owned in inventory, 1..98 = equipped on ally #n */
	struct VarPage *eq_pg = da_bound_page(esc_cache.da_item_equip);
	if (eq_pg) {
		for (int i = 1; i <= 48 && i < eq_pg->size; i++) {
			if (eq_pg->value[i] == 99)
				eq_pg->value[i] = 0;
		}
	}
	/* SIT[1..48]: Special Item obtained/gallery flags */
	struct VarPage *sit_pg = da_bound_page(esc_cache.da_sit);
	if (sit_pg) {
		for (int i = 1; i <= 48 && i < sit_pg->size; i++) {
			if (sit_pg->value[i] == 0)
				sit_pg->value[i] = 1;
		}
	}
}

/*
 * Kichikuou Rance scalar variable indices differ between the 1996 JP original
 * (201 pages, no HISTORY.SCO: gold=519, month=538, week=539, cmd=542..548, sub=679..680)
 * and the CN / Reissue build (202 pages: gold=522, month=546, week=547, cmd=550..556, sub=687..688).
 */
static bool kr_probe_command_sco(const uint8_t *data, size_t size, int *cmd_base_out, int *sub_base_out) {
	if (!data || size < 45)
		return false;
	for (size_t i = 0; i + 45 <= size; i++) {
		int vars[9];
		bool ok = true;
		for (int k = 0; k < 9; k++) {
			const uint8_t *p = data + i + (size_t)k * 5;
			if (p[0] != 0x21 || (p[1] & 0xc0) != 0xc0 || p[3] != 0x41 || p[4] != 0x7f) {
				ok = false;
				break;
			}
			vars[k] = ((int)(p[1] & 0x3f) << 8) | (int)p[2];
		}
		if (!ok)
			continue;
		if (vars[0] < 100 || vars[0] >= 4096 || vars[7] <= vars[0] + 50 || vars[7] >= 4096)
			continue;
		for (int k = 1; k < 7; k++) {
			if (vars[k] != vars[0] + k) {
				ok = false;
				break;
			}
		}
		if (!ok || vars[8] != vars[7] + 1)
			continue;
		if (cmd_base_out) *cmd_base_out = vars[0];
		if (sub_base_out) *sub_base_out = vars[7];
		return true;
	}
	return false;
}

static bool kr_probe_main_sco(const uint8_t *data, size_t size, int *gold_out) {
	if (!data || size < 9)
		return false;
	for (size_t i = 0; i + 9 <= size; i++) {
		const uint8_t *p = data + i;
		if (p[0] == 0x21 && p[1] == 0xc0 && p[2] == 0xa5 &&
		    (p[3] & 0xc0) == 0xc0 && p[5] == 0x7f &&
		    p[6] == 0x25 && p[7] == 0x4d && p[8] == 0x7f) {
			int v = ((int)(p[3] & 0x3f) << 8) | (int)p[4];
			if (v >= 100 && v < 4096) {
				if (gold_out) *gold_out = v;
				return true;
			}
		}
	}
	return false;
}

/* Must only run on the SDL thread (ald_getdata touches non-thread-safe dri_cache). */
static void kr_ensure_vars_sdl_thread_locked(void) {
	if (esc_cache.kr_probed)
		return;
	bool has_history = ald_exists(DRIFILE_SCO, 201);
	esc_cache.kr_gold     = has_history ? 522 : 519;
	esc_cache.kr_month    = has_history ? 546 : 538;
	esc_cache.kr_week     = has_history ? 547 : 539;
	esc_cache.kr_cmd_base = has_history ? 550 : 542;
	esc_cache.kr_sub_base = has_history ? 687 : 679;

	dridata *p13 = ald_getdata(DRIFILE_SCO, 13);
	if (p13) {
		int cmd_base = -1, sub_base = -1;
		if (p13->data && p13->size > 0 &&
		    kr_probe_command_sco((const uint8_t *)p13->data, (size_t)p13->size, &cmd_base, &sub_base)) {
			esc_cache.kr_cmd_base = cmd_base;
			esc_cache.kr_sub_base = sub_base;
			esc_cache.kr_month = cmd_base - 4;
			esc_cache.kr_week = cmd_base - 3;
		}
		ald_freedata(p13);
	}

	dridata *p12 = ald_getdata(DRIFILE_SCO, 12);
	if (p12) {
		int gold = -1;
		if (p12->data && p12->size > 0 &&
		    kr_probe_main_sco((const uint8_t *)p12->data, (size_t)p12->size, &gold)) {
			esc_cache.kr_gold = gold;
		}
		ald_freedata(p12);
	}

	esc_cache.kr_probed = true;
}

/*
 * Kichikuou Rance unlimited actions:
 * 1) V102 (bound on varPage[1], slots 1..50) tracks commander acted state:
 *    0 = absent/dead, 1 = ready, 2 = acted this turn. Only flip 2 -> 1.
 * 2) Per-turn strategy command flags (matching TEST.SCO "コマンドｦﾓｳ一度"):
 *    harem (+0), subordinates (+1), controlled city (+2), enemy city invade (+4),
 *    merchant (+5), dungeon (+6), sub recruit (+0), sub talk (+1).
 *    Omit +3 (capital construction) which shares a multi-turn build timer.
 */
static void kr_reset_actions_locked(void) {
	kr_ensure_vars_sdl_thread_locked();
	struct VarRef ref;
	if (!v_ref_indexed(102, 0, &ref) || ref.page <= 0 || ref.page >= 256 || !varPage[ref.page].value)
		return;
	int len = v_boundSliceSize(&ref);
	if (len <= 1)
		return;
	int end = len < 51 ? len : 51; /* slots 1..50 inclusive; skip unused 0 and temp battle slot 51 */
	bool has_active_ally = false;
	for (int i = 1; i < end; i++) {
		vmvar_t v = varPage[ref.page].value[ref.index + i];
		if (v == 2) {
			varPage[ref.page].value[ref.index + i] = 1;
			has_active_ally = true;
		} else if (v == 1) {
			has_active_ally = true;
		}
	}
	if (!has_active_ally)
		return;
	if (esc_valid_var(esc_cache.kr_cmd_base) && esc_valid_var(esc_cache.kr_cmd_base + 6)) {
		static const int cmd_offsets[] = { 0, 1, 2, 4, 5, 6 };
		for (size_t i = 0; i < sizeof(cmd_offsets) / sizeof(cmd_offsets[0]); i++) {
			int v = esc_cache.kr_cmd_base + cmd_offsets[i];
			if (sysVar[v] == 0)
				sysVar[v] = 1;
		}
	}
	if (esc_valid_var(esc_cache.kr_sub_base) && esc_valid_var(esc_cache.kr_sub_base + 1)) {
		if (sysVar[esc_cache.kr_sub_base] == 0)
			sysVar[esc_cache.kr_sub_base] = 1;
		if (sysVar[esc_cache.kr_sub_base + 1] == 0)
			sysVar[esc_cache.kr_sub_base + 1] = 1;
	}
}

static void apply_single_action_locked(const char *spec) {
	refresh_escalayer_cache_locked();
	if (esc_cache.game == S35_GAME_NONE || !spec || !spec[0])
		return;

	if (esc_cache.game == S35_GAME_ESCALAYER) {
		if (strcmp(spec, "esc_heal") == 0) {
			if (esc_valid_var(esc_cache.hp) && esc_valid_var(esc_cache.hp_max)) {
				uint16_t maxv = sysVar[esc_cache.hp_max];
				if (maxv > 0) sysVar[esc_cache.hp] = maxv;
			}
		} else if (strcmp(spec, "esc_libido_max") == 0) {
			if (esc_valid_var(esc_cache.libido) && esc_valid_var(esc_cache.libido_max)) {
				uint16_t maxv = sysVar[esc_cache.libido_max];
				if (maxv > 0) sysVar[esc_cache.libido] = maxv;
			}
		} else if (strcmp(spec, "esc_enemy_onehit") == 0) {
			esc_set_enemy_hp_one_locked();
		} else if (strcmp(spec, "esc_love_max") == 0) {
			if (esc_valid_var(esc_cache.love)) {
				vmvar_t lv = clamp_u16(sysVar[esc_cache.love] < 100 ? 100 : sysVar[esc_cache.love] + 50);
				sysVar[esc_cache.love] = lv;
				if (esc_valid_var(esc_cache.love_cap) && sysVar[esc_cache.love_cap] < lv)
					sysVar[esc_cache.love_cap] = lv;
			}
			if (esc_valid_var(esc_cache.training)) {
				vmvar_t tr = clamp_u16(sysVar[esc_cache.training] + 50);
				sysVar[esc_cache.training] = tr;
				if (esc_valid_var(esc_cache.training_cap) && sysVar[esc_cache.training_cap] < tr)
					sysVar[esc_cache.training_cap] = tr;
			}
		} else if (strcmp(spec, "esc_peace_100") == 0) {
			if (esc_valid_var(esc_cache.peace)) sysVar[esc_cache.peace] = 100;
		} else if (strcmp(spec, "esc_stats_boost") == 0) {
			/* Keep HP max & D2 pool balanced so battle-start HP fill never empties D2. */
			if (esc_valid_var(esc_cache.hp_max)) {
				if (sysVar[esc_cache.hp_max] < 999)
					sysVar[esc_cache.hp_max] = 999;
				if (esc_valid_var(esc_cache.hp_max_cap) && sysVar[esc_cache.hp_max_cap] < sysVar[esc_cache.hp_max])
					sysVar[esc_cache.hp_max_cap] = sysVar[esc_cache.hp_max];
				if (esc_valid_var(esc_cache.hp))
					sysVar[esc_cache.hp] = sysVar[esc_cache.hp_max];
			}
			if (esc_valid_var(esc_cache.d2)) {
				vmvar_t d2_target = (esc_valid_var(esc_cache.d2_max) && sysVar[esc_cache.d2_max] > 9999)
					? sysVar[esc_cache.d2_max] : 9999;
				if (esc_valid_var(esc_cache.d2_max) && sysVar[esc_cache.d2_max] < d2_target)
					sysVar[esc_cache.d2_max] = d2_target;
				if (sysVar[esc_cache.d2] < d2_target)
					sysVar[esc_cache.d2] = d2_target;
			}
			esc_add_stat_locked(esc_cache.atk, esc_cache.base_atk, esc_cache.atk_cap, 300);
			esc_add_stat_locked(esc_cache.def, esc_cache.base_def, esc_cache.def_cap, 300);
			esc_add_stat_locked(esc_cache.rsp, esc_cache.base_rsp, esc_cache.rsp_cap, 100);
		} else if (strcmp(spec, "esc_unlock_gallery") == 0) {
			esc_unlock_var_all(esc_cache.clear_count);
			esc_unlock_var_all(esc_cache.easy_menu);
			esc_unlock_var_all(esc_cache.easy_menu2);
			esc_unlock_var_all(esc_cache.hard_menu);
			esc_unlock_var_all(esc_cache.ed_flags);
			esc_unlock_var_all(esc_cache.hissatsu_flags);
			esc_unlock_var_all(esc_cache.cg_seen);
			for (int i = 0; i < esc_cache.recall_count; i++)
				esc_unlock_var_all(esc_cache.recall_vars[i]);
		} else if (strncmp(spec, "esc_atk_add=", 12) == 0) {
			esc_add_stat_locked(esc_cache.atk, esc_cache.base_atk, esc_cache.atk_cap, atoi(spec + 12));
		} else if (strncmp(spec, "esc_def_add=", 12) == 0) {
			esc_add_stat_locked(esc_cache.def, esc_cache.base_def, esc_cache.def_cap, atoi(spec + 12));
		} else if (strncmp(spec, "esc_rsp_add=", 12) == 0) {
			esc_add_stat_locked(esc_cache.rsp, esc_cache.base_rsp, esc_cache.rsp_cap, atoi(spec + 12));
		} else if (strcmp(spec, "esc_d2_max") == 0 && esc_valid_var(esc_cache.d2)) {
			vmvar_t target = (esc_valid_var(esc_cache.d2_max) && sysVar[esc_cache.d2_max] > 300)
				? sysVar[esc_cache.d2_max] : 300;
			if (esc_valid_var(esc_cache.d2_max) && sysVar[esc_cache.d2_max] < target)
				sysVar[esc_cache.d2_max] = target;
			sysVar[esc_cache.d2] = target;
		} else if (strncmp(spec, "esc_d2_set=", 11) == 0 && esc_valid_var(esc_cache.d2)) {
			vmvar_t val = clamp_u16(atoi(spec + 11));
			sysVar[esc_cache.d2] = val;
			if (esc_valid_var(esc_cache.d2_max) && sysVar[esc_cache.d2_max] < val)
				sysVar[esc_cache.d2_max] = val;
		}
		return;
	}

	if (esc_cache.game == S35_GAME_DAIAKUJI) {
		if (strncmp(spec, "da_gold_add=", 12) == 0 && esc_valid_var(esc_cache.da_gold)) {
			sysVar[esc_cache.da_gold] = clamp_u16(sysVar[esc_cache.da_gold] + atoi(spec + 12));
		} else if (strcmp(spec, "da_gold_max") == 0 && esc_valid_var(esc_cache.da_gold)) {
			sysVar[esc_cache.da_gold] = 60000;
		} else if (strcmp(spec, "da_debt_zero") == 0) {
			da_clear_debt();
		} else if (strcmp(spec, "da_hp_boost") == 0) {
			da_boost_ally_hp(true);
		} else if (strcmp(spec, "da_love_max") == 0) {
			da_max_loyalty_and_popular();
		} else if (strcmp(spec, "da_security_max") == 0) {
			da_restore_security();
		} else if (strcmp(spec, "da_items_unlock") == 0) {
			da_unlock_all_items();
		}
		return;
	}

	if (esc_cache.game == S35_GAME_RANCE5D) {
		if (strcmp(spec, "r5d_heal") == 0) {
			s35_copy_array_or_scalar(esc_cache.r5d_cur_hp, esc_cache.r5d_hp0);
		} else if (strcmp(spec, "r5d_stats_boost") == 0) {
			s35_set_var_min_all(esc_cache.r5d_hp0, 9999, true);
			s35_copy_array_or_scalar(esc_cache.r5d_cur_hp, esc_cache.r5d_hp0);
			s35_set_var_min_all(esc_cache.r5d_atk0, 999, true);
			s35_set_var_min_all(esc_cache.r5d_def0, 999, true);
			s35_set_var_min_all(esc_cache.r5d_mag0, 999, true);
			s35_set_var_min_all(esc_cache.r5d_res0, 999, true);
			s35_set_var_min_all(esc_cache.r5d_eva0, 99, true);
		} else if (strcmp(spec, "r5d_gold_exp") == 0) {
			if (esc_valid_var(esc_cache.r5d_goldbar)) sysVar[esc_cache.r5d_goldbar] = 99;
			if (esc_valid_var(esc_cache.r5d_exporb)) sysVar[esc_cache.r5d_exporb] = 99;
		} else if (strcmp(spec, "r5d_love_max") == 0) {
			for (int i = 0; i < 4; i++)
				if (esc_valid_var(esc_cache.r5d_love_vars[i]))
					sysVar[esc_cache.r5d_love_vars[i]] = 100;
		} else if (strcmp(spec, "r5d_durability") == 0) {
			s35_set_var_min_all(esc_cache.r5d_durability, 99, true);
		}
		return;
	}

	if (esc_cache.game == S35_GAME_TSUMAMIGUI) {
		if (strcmp(spec, "tm1_stamina_max") == 0 && esc_valid_var(esc_cache.tm1_stamina)) {
			sysVar[esc_cache.tm1_stamina] = 999;
		} else if (strcmp(spec, "tm1_tech_max") == 0) {
			if (esc_valid_var(esc_cache.tm1_aibu)) sysVar[esc_cache.tm1_aibu] = 10;
			if (esc_valid_var(esc_cache.tm1_paizuri)) sysVar[esc_cache.tm1_paizuri] = 10;
			if (esc_valid_var(esc_cache.tm1_fera)) sysVar[esc_cache.tm1_fera] = 10;
			if (esc_valid_var(esc_cache.tm1_honban)) sysVar[esc_cache.tm1_honban] = 10;
			if (esc_valid_var(esc_cache.tm1_lv)) sysVar[esc_cache.tm1_lv] = 10;
		} else if (strcmp(spec, "tm1_heroine_max") == 0) {
			if (esc_valid_var(esc_cache.tm1_kanae)) sysVar[esc_cache.tm1_kanae] = 10;
			if (esc_valid_var(esc_cache.tm1_chiho)) sysVar[esc_cache.tm1_chiho] = 10;
		} else if (strncmp(spec, "tm1_exp_add=", 12) == 0 && esc_valid_var(esc_cache.tm1_exp)) {
			sysVar[esc_cache.tm1_exp] = clamp_u16(sysVar[esc_cache.tm1_exp] + atoi(spec + 12));
		}
		return;
	}

	if (esc_cache.game == S35_GAME_KICHIKUOU) {
		kr_ensure_vars_sdl_thread_locked();
		if (strncmp(spec, "kr_gold_add=", 12) == 0 && esc_valid_var(esc_cache.kr_gold)) {
			sysVar[esc_cache.kr_gold] = clamp_u16(sysVar[esc_cache.kr_gold] + atoi(spec + 12));
		} else if (strcmp(spec, "kr_gold_max") == 0 && esc_valid_var(esc_cache.kr_gold)) {
			sysVar[esc_cache.kr_gold] = 60000;
		} else if (strcmp(spec, "kr_reset_actions") == 0) {
			kr_reset_actions_locked();
		}
		return;
	}

	if (esc_cache.game == S35_GAME_KAERUNYO) {
		if (strncmp(spec, "kn_gold_add=", 12) == 0) {
			sysVar[171] = clamp_u16(sysVar[171] + atoi(spec + 12));
		} else if (strcmp(spec, "kn_gold_max") == 0) {
			sysVar[171] = 60000;
		} else if (strcmp(spec, "kn_items_max") == 0) {
			struct VarRef r0, r17;
			if (v_ref_indexed(399, 0, &r0) && r0.page > 0 && varPage[r0.page].value)
				varPage[r0.page].value[r0.index] = 99;
			if (v_ref_indexed(399, 17, &r17) && r17.page > 0 && varPage[r17.page].value)
				varPage[r17.page].value[r17.index] = 99;
		}
		return;
	}
}

static void apply_single_action_sdl_thread(const char *spec) {
	if (!spec || !spec[0])
		return;
	pthread_mutex_lock(&esc_cache_lock);
	apply_single_action_locked(spec);
	pthread_mutex_unlock(&esc_cache_lock);
}

static void apply_escalayer_locks_locked(int locks) {
	if (!locks)
		return;
	refresh_escalayer_cache_locked();
	if (esc_cache.game == S35_GAME_NONE)
		return;

	if (esc_cache.game == S35_GAME_ESCALAYER) {
		if ((locks & ESC_LOCK_HP_FULL) && esc_valid_var(esc_cache.hp) && esc_valid_var(esc_cache.hp_max)) {
			uint16_t m = sysVar[esc_cache.hp_max];
			if (m > 0 && sysVar[esc_cache.hp] < m)
				sysVar[esc_cache.hp] = m;
		}
		if ((locks & ESC_LOCK_LIBIDO_MAX) && esc_valid_var(esc_cache.libido) && esc_valid_var(esc_cache.libido_max)) {
			uint16_t m = sysVar[esc_cache.libido_max];
			if (m > 0 && sysVar[esc_cache.libido] < m)
				sysVar[esc_cache.libido] = m;
		}
		if (locks & ESC_LOCK_ONEHIT) {
			esc_set_enemy_hp_one_locked();
		}
		if ((locks & ESC_LOCK_LOVE_MAX) && esc_valid_var(esc_cache.love)) {
			if (sysVar[esc_cache.love] < 100)
				sysVar[esc_cache.love] = 100;
			if (esc_valid_var(esc_cache.love_cap) && sysVar[esc_cache.love_cap] < 100)
				sysVar[esc_cache.love_cap] = 100;
		}
	} else if (esc_cache.game == S35_GAME_DAIAKUJI) {
		if ((locks & (1 << 0)) && esc_valid_var(esc_cache.da_gold) && sysVar[esc_cache.da_gold] < 50000)
			sysVar[esc_cache.da_gold] = 50000;
		if (locks & (1 << 1))
			da_clear_debt();
		if (locks & (1 << 2))
			da_boost_ally_hp(false);
		if (locks & (1 << 3))
			da_max_loyalty_and_popular();
	} else if (esc_cache.game == S35_GAME_RANCE5D) {
		if (locks & (1 << 0))
			s35_copy_array_or_scalar(esc_cache.r5d_cur_hp, esc_cache.r5d_hp0);
		if ((locks & (1 << 1)) && esc_valid_var(esc_cache.r5d_actions) && sysVar[esc_cache.r5d_actions] < 99)
			sysVar[esc_cache.r5d_actions] = 99;
		if (locks & (1 << 2))
			s35_set_var_min_all(esc_cache.r5d_durability, 99, true);
		if (locks & (1 << 3)) {
			if (esc_valid_var(esc_cache.r5d_goldbar) && sysVar[esc_cache.r5d_goldbar] < 99)
				sysVar[esc_cache.r5d_goldbar] = 99;
			if (esc_valid_var(esc_cache.r5d_exporb) && sysVar[esc_cache.r5d_exporb] < 99)
				sysVar[esc_cache.r5d_exporb] = 99;
		}
	} else if (esc_cache.game == S35_GAME_TSUMAMIGUI) {
		if ((locks & (1 << 0)) && esc_valid_var(esc_cache.tm1_stamina) && sysVar[esc_cache.tm1_stamina] < 999)
			sysVar[esc_cache.tm1_stamina] = 999;
		if (locks & (1 << 1)) {
			if (esc_valid_var(esc_cache.tm1_aibu) && sysVar[esc_cache.tm1_aibu] < 10) sysVar[esc_cache.tm1_aibu] = 10;
			if (esc_valid_var(esc_cache.tm1_paizuri) && sysVar[esc_cache.tm1_paizuri] < 10) sysVar[esc_cache.tm1_paizuri] = 10;
			if (esc_valid_var(esc_cache.tm1_fera) && sysVar[esc_cache.tm1_fera] < 10) sysVar[esc_cache.tm1_fera] = 10;
			if (esc_valid_var(esc_cache.tm1_honban) && sysVar[esc_cache.tm1_honban] < 10) sysVar[esc_cache.tm1_honban] = 10;
		}
	} else if (esc_cache.game == S35_GAME_KICHIKUOU) {
		kr_ensure_vars_sdl_thread_locked();
		if ((locks & (1 << 0)) && esc_valid_var(esc_cache.kr_gold) && sysVar[esc_cache.kr_gold] < 5000)
			sysVar[esc_cache.kr_gold] = 5000;
		if (locks & (1 << 1))
			kr_reset_actions_locked();
	} else if (esc_cache.game == S35_GAME_KAERUNYO) {
		if ((locks & (1 << 0)) && sysVar[171] < 50000)
			sysVar[171] = 50000;
		if (locks & (1 << 1)) {
			struct VarRef r0;
			if (v_ref_indexed(399, 0, &r0) && r0.page > 0 && varPage[r0.page].value &&
			    varPage[r0.page].value[r0.index] < 99)
				varPage[r0.page].value[r0.index] = 99;
		}
	}
}

static void apply_escalayer_locks_sdl_thread(int locks) {
	if (!locks)
		return;
	pthread_mutex_lock(&esc_cache_lock);
	apply_escalayer_locks_locked(locks);
	pthread_mutex_unlock(&esc_cache_lock);
}

static bool s_none_state_published = false;

static void update_live_state_sdl_thread(int locks, bool force) {
	uint32_t now = SDL_GetTicks();
	pthread_mutex_lock(&live_state_lock);
	if (!force && published && (uint32_t)(now - last_publish_tick) < 250) {
		pthread_mutex_unlock(&live_state_lock);
		return;
	}
	published = true;
	last_publish_tick = now;
	pthread_mutex_unlock(&live_state_lock);

	pthread_mutex_lock(&esc_cache_lock);
	refresh_escalayer_cache_locked();
	if (esc_cache.game == S35_GAME_NONE) {
		bool need_pub = !s_none_state_published || force;
		s_none_state_published = true;
		pthread_mutex_unlock(&esc_cache_lock);
		if (need_pub)
			publish_live_state_json(strdup("{\"game\":\"system3\",\"ready\":true}"));
		return;
	}
	s_none_state_published = false;

	cJSON *root = cJSON_CreateObject();
	cJSON_AddStringToObject(root, "game", game_id_str(esc_cache.game));
	cJSON_AddBoolToObject(root, "ready", true);
	cJSON_AddBoolToObject(root, "inGame", true);
	cJSON_AddNumberToObject(root, "locks", locks);

	if (esc_cache.game == S35_GAME_ESCALAYER) {
		if (esc_valid_var(esc_cache.hp)) cJSON_AddNumberToObject(root, "hp", sysVar[esc_cache.hp]);
		if (esc_valid_var(esc_cache.hp_max)) cJSON_AddNumberToObject(root, "hpMax", sysVar[esc_cache.hp_max]);
		if (esc_valid_var(esc_cache.atk)) cJSON_AddNumberToObject(root, "atk", sysVar[esc_cache.atk]);
		if (esc_valid_var(esc_cache.def)) cJSON_AddNumberToObject(root, "def", sysVar[esc_cache.def]);
		if (esc_valid_var(esc_cache.rsp)) cJSON_AddNumberToObject(root, "rsp", sysVar[esc_cache.rsp]);
		if (esc_valid_var(esc_cache.libido)) cJSON_AddNumberToObject(root, "libido", sysVar[esc_cache.libido]);
		if (esc_valid_var(esc_cache.libido_max)) cJSON_AddNumberToObject(root, "libidoMax", sysVar[esc_cache.libido_max]);
		if (esc_valid_var(esc_cache.d2)) cJSON_AddNumberToObject(root, "d2", sysVar[esc_cache.d2]);
		if (esc_valid_var(esc_cache.love)) cJSON_AddNumberToObject(root, "love", sysVar[esc_cache.love]);
		if (esc_valid_var(esc_cache.training)) cJSON_AddNumberToObject(root, "training", sysVar[esc_cache.training]);
		if (esc_valid_var(esc_cache.peace)) cJSON_AddNumberToObject(root, "peace", sysVar[esc_cache.peace]);
		if (esc_valid_var(esc_cache.enemy_hp)) cJSON_AddNumberToObject(root, "enemyHp", esc_read_enemy_stat_locked(esc_cache.enemy_hp));
		if (esc_valid_var(esc_cache.enemy_hp_max)) cJSON_AddNumberToObject(root, "enemyHpMax", esc_read_enemy_stat_locked(esc_cache.enemy_hp_max));
		if (esc_valid_var(esc_cache.clear_count)) cJSON_AddNumberToObject(root, "clearCount", sysVar[esc_cache.clear_count]);
		if (esc_valid_var(esc_cache.ed_flags)) cJSON_AddNumberToObject(root, "edFlags", esc_count_unlocked(esc_cache.ed_flags));
		if (esc_valid_var(esc_cache.cg_seen)) cJSON_AddNumberToObject(root, "cgSeen", esc_count_unlocked(esc_cache.cg_seen));
	} else if (esc_cache.game == S35_GAME_DAIAKUJI) {
		if (esc_valid_var(esc_cache.da_gold)) cJSON_AddNumberToObject(root, "gold", sysVar[esc_cache.da_gold]);
		if (esc_valid_var(esc_cache.da_debt)) cJSON_AddNumberToObject(root, "debt", sysVar[esc_cache.da_debt]);
		if (esc_valid_var(esc_cache.da_subsidy)) cJSON_AddNumberToObject(root, "subsidy", sysVar[esc_cache.da_subsidy]);
		if (esc_valid_var(esc_cache.da_popular)) cJSON_AddNumberToObject(root, "popular", sysVar[esc_cache.da_popular]);
		struct VarPage *hp_pg = da_bound_page(esc_cache.da_hp);
		if (hp_pg && hp_pg->size > 1 && da_ally_count() > 0)
			cJSON_AddNumberToObject(root, "hp", hp_pg->value[1]);
	} else if (esc_cache.game == S35_GAME_RANCE5D) {
		if (esc_valid_var(esc_cache.r5d_cur_hp)) cJSON_AddNumberToObject(root, "hp", s35_read_first(esc_cache.r5d_cur_hp));
		if (esc_valid_var(esc_cache.r5d_hp0)) cJSON_AddNumberToObject(root, "hpMax", s35_read_first(esc_cache.r5d_hp0));
		if (esc_valid_var(esc_cache.r5d_actions)) cJSON_AddNumberToObject(root, "ap", sysVar[esc_cache.r5d_actions]);
		if (esc_valid_var(esc_cache.r5d_goldbar)) cJSON_AddNumberToObject(root, "gold", sysVar[esc_cache.r5d_goldbar]);
		if (esc_valid_var(esc_cache.r5d_exporb)) cJSON_AddNumberToObject(root, "expOrb", sysVar[esc_cache.r5d_exporb]);
	} else if (esc_cache.game == S35_GAME_TSUMAMIGUI) {
		if (esc_valid_var(esc_cache.tm1_stamina)) cJSON_AddNumberToObject(root, "stamina", sysVar[esc_cache.tm1_stamina]);
		if (esc_valid_var(esc_cache.tm1_lv)) cJSON_AddNumberToObject(root, "lv", sysVar[esc_cache.tm1_lv]);
		if (esc_valid_var(esc_cache.tm1_exp)) cJSON_AddNumberToObject(root, "exp", sysVar[esc_cache.tm1_exp]);
		if (esc_valid_var(esc_cache.tm1_kanae)) cJSON_AddNumberToObject(root, "kanaeLv", sysVar[esc_cache.tm1_kanae]);
		if (esc_valid_var(esc_cache.tm1_chiho)) cJSON_AddNumberToObject(root, "chihoLv", sysVar[esc_cache.tm1_chiho]);
	} else if (esc_cache.game == S35_GAME_KICHIKUOU) {
		kr_ensure_vars_sdl_thread_locked();
		if (esc_valid_var(esc_cache.kr_gold)) cJSON_AddNumberToObject(root, "gold", sysVar[esc_cache.kr_gold]);
		if (esc_valid_var(esc_cache.kr_month)) cJSON_AddNumberToObject(root, "month", sysVar[esc_cache.kr_month]);
		if (esc_valid_var(esc_cache.kr_week)) cJSON_AddNumberToObject(root, "week", sysVar[esc_cache.kr_week]);
	} else if (esc_cache.game == S35_GAME_KAERUNYO) {
		cJSON_AddNumberToObject(root, "gold", sysVar[171]);
		struct VarRef r0;
		if (v_ref_indexed(399, 0, &r0) && r0.page > 0 && varPage[r0.page].value)
			cJSON_AddNumberToObject(root, "ropes", varPage[r0.page].value[r0.index]);
	}
	pthread_mutex_unlock(&esc_cache_lock);

	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	publish_live_state_json(out);
}

void xsystem35_modifier_set_locks(int mask)
{
	pthread_mutex_lock(&action_lock);
	esc_live_locks = mask;
	pthread_mutex_unlock(&action_lock);
}

int xsystem35_modifier_get_locks(void)
{
	pthread_mutex_lock(&action_lock);
	int mask = esc_live_locks;
	pthread_mutex_unlock(&action_lock);
	return mask;
}

void xsystem35_modifier_apply_action(const char *action)
{
	if (!action)
		return;
	pthread_mutex_lock(&action_lock);
	if (strcmp(action, "sys35_restart_game") == 0) {
		pending_restart = true;
		pending_action_count = 0;
		pthread_mutex_unlock(&action_lock);
		return;
	}
	if (pending_action_count < MAX_PENDING_ACTIONS) {
		snprintf(pending_actions[pending_action_count], sizeof(pending_actions[0]), "%s", action);
		pending_action_count++;
	}
	pthread_mutex_unlock(&action_lock);
}

bool escalayer_modifier_available(void)
{
	pthread_mutex_lock(&esc_cache_lock);
	refresh_escalayer_cache_locked();
	bool avail = esc_cache.game != S35_GAME_NONE;
	pthread_mutex_unlock(&esc_cache_lock);
	return avail;
}

const char *xsystem35_modifier_current_game(void)
{
	pthread_mutex_lock(&esc_cache_lock);
	refresh_escalayer_cache_locked();
	enum s35_mod_game g = esc_cache.game;
	pthread_mutex_unlock(&esc_cache_lock);
	return game_id_str(g);
}

void escalayer_modifier_tick(void)
{
	char actions[MAX_PENDING_ACTIONS][sizeof(pending_actions[0])];
	pthread_mutex_lock(&action_lock);
	if (pending_restart) {
		pending_restart = false;
		pending_action_count = 0;
		pthread_mutex_unlock(&action_lock);
		nact_quit(true);
		return;
	}
	int count = pending_action_count;
	memcpy(actions, pending_actions, count * sizeof(actions[0]));
	pending_action_count = 0;
	int locks = esc_live_locks;
	bool locks_changed = (locks != last_applied_locks);
	last_applied_locks = locks;
	pthread_mutex_unlock(&action_lock);

	for (int i = 0; i < count; i++)
		apply_single_action_sdl_thread(actions[i]);
	apply_escalayer_locks_sdl_thread(locks);
	update_live_state_sdl_thread(locks, count > 0 || locks_changed);
}

void escalayer_modifier_reset(bool active)
{
	pthread_mutex_lock(&esc_cache_lock);
	reset_cache_indices_locked();
	s_none_state_published = false;
	pthread_mutex_unlock(&esc_cache_lock);
	pthread_mutex_lock(&live_state_lock);
	published = false;
	last_publish_tick = 0;
	pthread_mutex_unlock(&live_state_lock);
	pthread_mutex_lock(&action_lock);
	pending_action_count = 0;
	pending_restart = false;
	int initial_locks = 0;
	if (active) {
		const char *env_locks = SDL_getenv("XSYSTEM35_MODIFIER_LOCKS");
		if (env_locks && env_locks[0])
			initial_locks = atoi(env_locks);
	}
	esc_live_locks = initial_locks;
	last_applied_locks = -1;
	pthread_mutex_unlock(&action_lock);
	publish_live_state_json(active ? strdup("{\"game\":\"system3\"}") : NULL);
}
