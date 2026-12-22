#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sdl_compat.h"
#include "cJSON.h"
#include "ald_manager.h"
#include "gfx_video.h"
#include "nact.h"
#include "utfsjis.h"
#include "variable.h"
#include "escalayer_modifier.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define S35_MOD_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define S35_MOD_EXPORT
// iOS links every engine object with -all_load. Weak stubs hide the exported implementations.
#if (defined(__ELF__) || defined(__APPLE__)) && (defined(__GNUC__) || defined(__clang__)) && !defined(ALICEHUB_IOS)
__attribute__((weak)) void gfx_android_wake_idle(void) {}
__attribute__((weak)) void xsystem35_set_letter_spacing(int pct) { (void)pct; }
__attribute__((weak)) void xsystem35_set_line_spacing(int pct) { (void)pct; }
__attribute__((weak)) void xsystem35_set_overflow_guard(bool enabled) { (void)enabled; }
__attribute__((weak)) void xsystem35_set_ai_enabled(bool enabled, bool prefetch) { (void)enabled; (void)prefetch; }
__attribute__((weak)) void xsystem35_set_text_capture_enabled(bool enabled) { (void)enabled; }
#elif defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_IOS)
extern void xsystem35_set_letter_spacing(int pct);
extern void xsystem35_set_line_spacing(int pct);
extern void xsystem35_set_overflow_guard(bool enabled);
extern void xsystem35_set_ai_enabled(bool enabled, bool prefetch);
extern void xsystem35_set_text_capture_enabled(bool enabled);
#endif
#endif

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
	S35_GAME_RANCE04,
	S35_GAME_TSUMAMIGUI2,
	S35_GAME_TOUSHIN1,
	S35_GAME_TOUSHIN2,
	S35_GAME_ONLYYOURECROSS,
	S35_GAME_PASTELCHIME,
	S35_GAME_DALK,
	S35_GAME_OUDOUYUUSHA,
};

static pthread_mutex_t live_state_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t live_state_cond = PTHREAD_COND_INITIALIZER;
static char *live_state_json;
static bool published;
static uint32_t live_state_req_seq = 0;
static uint32_t live_state_built_seq = 0;
static uint32_t live_state_session_gen = 0;
static bool session_active = false;
static atomic_int session_state = 0; /* 0 = initial, 1 = active, -1 = inactive/torn down */
static pthread_t owner_thread;
static bool owner_thread_valid = false;
static atomic_bool owner_recorded = false;
static atomic_bool has_active_work = true;

static void publish_live_state_json_seq(char *out, uint32_t built_seq, bool update_json) {
	char *old = NULL;
	pthread_mutex_lock(&live_state_lock);
	if (update_json) {
		old = live_state_json;
		live_state_json = out;
	}
	published = true;
	if ((int32_t)(built_seq - live_state_built_seq) > 0 || built_seq == live_state_req_seq)
		live_state_built_seq = built_seq;
	if (live_state_req_seq != live_state_built_seq)
		atomic_store_explicit(&has_active_work, true, memory_order_release);
	pthread_cond_broadcast(&live_state_cond);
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
static bool pending_quit = false;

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
	/* Tsumamigui 2 */
	int tm2_stamina_max, tm2_stamina, tm2_gold;
	int tm2_endurance, tm2_tech, tm2_kindness, tm2_penalty, tm2_day;
	int tm2_chr_arr, tm2_recall_arr, tm2_clear;
	/* Only You -Re Cross- */
	int oyr_timer, oyr_in_battle, oyr_enemy_id, oyr_otoko;
	int oyr_skill_enable, oyr_skill_flags, oyr_cg;
	int oyr_hp_max, oyr_hp;
	int oyr_atk_base, oyr_atk, oyr_def_base, oyr_def, oyr_spd_base, oyr_spd;
	int oyr_enemy_hp;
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
	if (strcmp(catalog_id, "tsumamigui2") == 0)
		return S35_GAME_TSUMAMIGUI2;
	if (strcmp(catalog_id, "kichikuou") == 0)
		return S35_GAME_KICHIKUOU;
	if (strcmp(catalog_id, "kaerunyo") == 0)
		return S35_GAME_KAERUNYO;
	if (strcmp(catalog_id, "rance04") == 0)
		return S35_GAME_RANCE04;
	if (strcmp(catalog_id, "toushin1") == 0)
		return S35_GAME_TOUSHIN1;
	if (strcmp(catalog_id, "toushin2") == 0)
		return S35_GAME_TOUSHIN2;
	if (strcmp(catalog_id, "onlyyourecross") == 0)
		return S35_GAME_ONLYYOURECROSS;
	if (strcmp(catalog_id, "pastelchime") == 0)
		return S35_GAME_PASTELCHIME;
	if (strcmp(catalog_id, "dalk") == 0)
		return S35_GAME_DALK;
	if (strcmp(catalog_id, "oudouyuusha") == 0)
		return S35_GAME_OUDOUYUUSHA;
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
		if (str_contains_icase(catalog_id, "kaerualice") ||
		    str_contains_icase(catalog_id, "toushin2sp") ||
		    str_contains_icase(catalog_id, "toushin2_sp") ||
		    str_contains_icase(catalog_id, "soshitesorekara") ||
		    str_contains_icase(catalog_id, "toushin3") ||
		    str_contains_icase(catalog_id, "rance41") ||
		    str_contains_icase(catalog_id, "rance42") ||
		    str_contains_icase(catalog_id, "pastelchime2") ||
		    str_contains_icase(catalog_id, "pascha3") ||
		    str_contains_icase(catalog_id, "paschacpp") ||
		    str_contains_icase(catalog_id, "dalkgaiden"))
			return S35_GAME_NONE;
		if (strcmp(catalog_id, "rance04") == 0)
			return S35_GAME_RANCE04;
		if (strcmp(catalog_id, "tsumamigui2") == 0)
			return S35_GAME_TSUMAMIGUI2;
		if (strcmp(catalog_id, "toushin1") == 0)
			return S35_GAME_TOUSHIN1;
		if (strcmp(catalog_id, "toushin2") == 0)
			return S35_GAME_TOUSHIN2;
		if (strcmp(catalog_id, "onlyyourecross") == 0)
			return S35_GAME_ONLYYOURECROSS;
		if (strcmp(catalog_id, "pastelchime") == 0)
			return S35_GAME_PASTELCHIME;
		if (strcmp(catalog_id, "dalk") == 0)
			return S35_GAME_DALK;
		if (strcmp(catalog_id, "oudouyuusha") == 0)
			return S35_GAME_OUDOUYUUSHA;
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
	if ((str_contains_icase(sco, "rance4sa") || str_contains_icase(sco, "rance04") ||
	     str_contains_icase(sco, "ranceiv")) &&
	    !str_contains_icase(sco, "rance41") && !str_contains_icase(sco, "rance42") &&
	    !str_contains_icase(sco, "rance5d"))
		return S35_GAME_RANCE04;
	if (str_contains_icase(sco, "tsumamigui2") ||
	    strstr(sco, "妻みぐい２") || strstr(sco, "妻みぐい2") ||
	    strstr(sco, "\x8d\xc8\x82\xdd\x82\xae\x82\xa2\x82\x51") ||
	    strstr(sco, "\x8d\xc8\x82\xdd\x82\xae\x82\xa2\x32"))
		return S35_GAME_TSUMAMIGUI2;
	if ((str_contains_icase(sco, "tt2sa") || str_contains_icase(sco, "toushin2") ||
	     strstr(sco, "闘神都市2") || strstr(sco, "闘神都市２") || str_contains_icase(sco, "闘神都市ii") ||
	     strstr(sco, "斗神都市2") || strstr(sco, "斗神都市２") || str_contains_icase(sco, "斗神都市ii") ||
	     strstr(sco, "\x93\xac\x90\x5f\x93\x73\x8e\x73\x32") ||
	     strstr(sco, "\x93\xac\x90\x5f\x93\x73\x8e\x73\x82\x51")) &&
	    !str_contains_icase(sco, "toushin2sp") &&
	    !str_contains_icase(sco, "toushin2_sp") &&
	    !str_contains_icase(sco, "soshite") &&
	    !str_contains_icase(sco, "2sp") &&
	    !strstr(sco, "そして") && !strstr(sco, "然后") && !strstr(sco, "然後"))
		return S35_GAME_TOUSHIN2;
	if ((str_contains_icase(sco, "toushinsa") || str_contains_icase(sco, "toushin1") ||
	     strstr(sco, "闘神都市") || strstr(sco, "斗神都市") ||
	     strstr(sco, "\x93\xac\x90\x5f\x93\x73\x8e\x73")) &&
	    !str_contains_icase(sco, "toushin2") && !str_contains_icase(sco, "toushin2sp") &&
	    !str_contains_icase(sco, "toushin3") && !str_contains_icase(sco, "tt2sa") &&
	    !str_contains_icase(sco, "soshite") &&
	    !strstr(sco, "2") && !strstr(sco, "２") && !strstr(sco, "\x82\x51") &&
	    !str_contains_icase(sco, "II") &&
	    !strstr(sco, "闘神都市3") && !strstr(sco, "闘神都市３") &&
	    !strstr(sco, "斗神都市3") &&
	    !strstr(sco, "\x93\xac\x90\x5f\x93\x73\x8e\x73\x33") &&
	    !strstr(sco, "\x93\xac\x90\x5f\x93\x73\x8e\x73\x82\x52"))
		return S35_GAME_TOUSHIN1;
	if (str_contains_icase(sco, "オンリーsa") || str_contains_icase(sco, "onlyyourecross") ||
	    str_contains_icase(sco, "recross") || strstr(sco, "\x83\x49\x83\x93\x83\x8a\x81\x5b"))
		return S35_GAME_ONLYYOURECROSS;
	if ((str_contains_icase(sco, "ぱすてるsa") ||
	     strstr(sco, "\x82\xcf\x82\xb7\x82\xc4\x82\xe9") ||
	     str_contains_icase(sco, "pastelchime") ||
	     str_contains_icase(sco, "pascha")) &&
	    !str_contains_icase(sco, "pastelchime2") &&
	    !str_contains_icase(sco, "pascha3") &&
	    !str_contains_icase(sco, "paschacpp"))
		return S35_GAME_PASTELCHIME;
	if ((str_contains_icase(sco, "dalk_sa") || str_contains_icase(sco, "dalk")) &&
	    !str_contains_icase(sco, "dalkgaiden") && !str_contains_icase(sco, "gaiden") &&
	    !strstr(sco, "外伝") && !strstr(sco, "外传"))
		return S35_GAME_DALK;
	if (str_contains_icase(sco, "王道sa") ||
	    strstr(sco, "\x89\xa4\x93\xb9") ||
	    str_contains_icase(sco, "oudouyuusha") ||
	    str_contains_icase(sco, "oudou"))
		return S35_GAME_OUDOUYUUSHA;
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

static bool str_has_non_ascii(const char *s) {
	if (!s)
		return false;
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
		if (*p >= 0x80)
			return true;
	}
	return false;
}

static int find_var_multi_cached(const struct s35_var_table_cache *tc,
		const char *sjis_name, const char *utf8_name, const char *sc_utf8_name) {
	if (!nact || nact->ain.varnum <= 0 || !nact->ain.var)
		return -1;
	bool need_decode = str_has_non_ascii(utf8_name) || str_has_non_ascii(sc_utf8_name);
	uint8_t *gbk_name = (utf8_name && need_decode) ? utf2gbk((const uint8_t *)utf8_name) : NULL;
	uint8_t *sc_gbk_name = (sc_utf8_name && need_decode) ? utf2gbk((const uint8_t *)sc_utf8_name) : NULL;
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
	if (found >= 0 || !need_decode)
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

static int find_var_names(const char *sjis_name, const char *utf8_name) {
	return find_var_multi_cached(NULL, sjis_name, utf8_name, NULL);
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
	esc_cache.tm2_stamina_max = esc_cache.tm2_stamina = esc_cache.tm2_gold = -1;
	esc_cache.tm2_endurance = esc_cache.tm2_tech = esc_cache.tm2_kindness = -1;
	esc_cache.tm2_penalty = esc_cache.tm2_day = -1;
	esc_cache.tm2_chr_arr = esc_cache.tm2_recall_arr = esc_cache.tm2_clear = -1;
	esc_cache.oyr_timer = esc_cache.oyr_in_battle = esc_cache.oyr_enemy_id = esc_cache.oyr_otoko = -1;
	esc_cache.oyr_skill_enable = esc_cache.oyr_skill_flags = esc_cache.oyr_cg = -1;
	esc_cache.oyr_hp_max = esc_cache.oyr_hp = -1;
	esc_cache.oyr_atk_base = esc_cache.oyr_atk = esc_cache.oyr_def_base = esc_cache.oyr_def = -1;
	esc_cache.oyr_spd_base = esc_cache.oyr_spd = esc_cache.oyr_enemy_hp = -1;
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

static void tm2_apply_fixed_indices_locked(void) {
	/* Verified against Tsumamigui 2 System39.ain (378 VARI entries). */
	if (esc_cache.tm2_recall_arr < 0) esc_cache.tm2_recall_arr = 98;
	if (esc_cache.tm2_day < 0) esc_cache.tm2_day = 165;
	if (esc_cache.tm2_stamina_max < 0) esc_cache.tm2_stamina_max = 171;
	if (esc_cache.tm2_stamina < 0) esc_cache.tm2_stamina = 173;
	if (esc_cache.tm2_gold < 0) esc_cache.tm2_gold = 174;
	if (esc_cache.tm2_endurance < 0) esc_cache.tm2_endurance = 176;
	if (esc_cache.tm2_tech < 0) esc_cache.tm2_tech = 177;
	if (esc_cache.tm2_kindness < 0) esc_cache.tm2_kindness = 178;
	if (esc_cache.tm2_penalty < 0) esc_cache.tm2_penalty = 181;
	if (esc_cache.tm2_chr_arr < 0) esc_cache.tm2_chr_arr = 187;
	if (esc_cache.tm2_clear < 0) esc_cache.tm2_clear = 211;
}

static void oyr_apply_fixed_indices_locked(void) {
	/* Verified against Only You -Re Cross- System39.ain. */
	if (esc_cache.oyr_cg < 0) esc_cache.oyr_cg = 182;
	if (esc_cache.oyr_timer < 0) esc_cache.oyr_timer = 233;
	if (esc_cache.oyr_in_battle < 0) esc_cache.oyr_in_battle = 255;
	if (esc_cache.oyr_enemy_id < 0) esc_cache.oyr_enemy_id = 499;
	if (esc_cache.oyr_otoko < 0) esc_cache.oyr_otoko = 505;
	if (esc_cache.oyr_skill_enable < 0) esc_cache.oyr_skill_enable = 650;
	if (esc_cache.oyr_skill_flags < 0) esc_cache.oyr_skill_flags = 651;
	if (esc_cache.oyr_hp_max < 0) esc_cache.oyr_hp_max = 695;
	if (esc_cache.oyr_atk_base < 0) esc_cache.oyr_atk_base = 696;
	if (esc_cache.oyr_def_base < 0) esc_cache.oyr_def_base = 697;
	if (esc_cache.oyr_spd_base < 0) esc_cache.oyr_spd_base = 698;
	if (esc_cache.oyr_hp < 0) esc_cache.oyr_hp = 705;
	if (esc_cache.oyr_atk < 0) esc_cache.oyr_atk = 706;
	if (esc_cache.oyr_def < 0) esc_cache.oyr_def = 707;
	if (esc_cache.oyr_spd < 0) esc_cache.oyr_spd = 708;
	if (esc_cache.oyr_enemy_hp < 0) esc_cache.oyr_enemy_hp = 729;
}

static void refresh_escalayer_cache_locked(void) {
	int st = atomic_load_explicit(&session_state, memory_order_acquire);
	if (st < 0 || !nact) {
		reset_cache_indices_locked();
		return;
	}
	bool has_sco = (nact->files.cnt[DRIFILE_SCO] > 0 && nact->files.game_fname[DRIFILE_SCO][0] != NULL);
	bool has_ain = (nact->ain.varnum > 0 && nact->ain.var != NULL);
	if (st == 0 && !has_sco && !has_ain) {
		reset_cache_indices_locked();
		return;
	}
	const char *sco0 = has_sco ? nact->files.game_fname[DRIFILE_SCO][0] : NULL;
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
		esc_cache.da_gold = find_var_names("GOLD", "GOLD");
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

		/* 4. Tsumamigui 2 (probe 3 unique vars BEFORE Tsumamigui 1) */
		esc_cache.tm2_stamina_max = find_var_multi_cached(&tc, "\x81\x99\x8c\xbb\x8d\xc5\x91\xe5\x91\xcc\x97\xcd", "☆現最大体力", "☆现最大体力");
		int tm2_yuuki = esc_cache.tm2_stamina_max >= 0 ? find_var_multi_cached(&tc, "\x81\x99\x8b\x8c\x97\x44\x8e\xf7\x95\x73\x96\x9e\x93\x78", "☆旧優樹不満度", "☆旧优树不满度") : -1;
		int tm2_binta = tm2_yuuki >= 0 ? find_var_names_cached(&tc, "\x81\x99\x96\x7b\x93\xfa\x82\xcc\x83\x72\x83\x93\x83\x5e", "☆本日のビンタ") : -1;
		if (esc_cache.tm2_stamina_max >= 0 && tm2_yuuki >= 0 && tm2_binta >= 0) {
			esc_cache.tm2_stamina = find_var_names_cached(&tc, "\x81\x99\x91\xcc\x97\xcd", "☆体力");
			esc_cache.tm2_gold = find_var_names_cached(&tc, "\x81\x99\x82\xa8\x8b\xe0", "☆お金");
			esc_cache.tm2_endurance = find_var_names_cached(&tc, "\x81\x99\x91\xcf\x8b\x76\x97\xcd", "☆耐久力");
			esc_cache.tm2_tech = find_var_names_cached(&tc, "\x81\x99\x83\x65\x83\x4e\x83\x6a\x83\x62\x83\x4e", "☆テクニック");
			esc_cache.tm2_kindness = find_var_names_cached(&tc, "\x81\x99\x82\xe2\x82\xb3\x82\xb5\x82\xb3", "☆やさしさ");
			esc_cache.tm2_penalty = find_var_names_cached(&tc, "\x81\x99\x83\x79\x83\x69\x83\x8b\x83\x65\x83\x42\x81\x5b", "☆ペナルティー");
			esc_cache.tm2_day = find_var_names_cached(&tc, "\x81\x99\x93\xfa", "☆日");
			esc_cache.tm2_chr_arr = find_var_names_cached(&tc, "\x81\x99", "☆");
			esc_cache.tm2_recall_arr = find_var_names_cached(&tc, "\x81\x99\x83\x43\x83\x78\x83\x93\x83\x67\x89\xf1\x91\x7a", "☆イベント回想");
			esc_cache.game = S35_GAME_TSUMAMIGUI2;
			if (nact->ain.varnum >= 212)
				tm2_apply_fixed_indices_locked();
			var_table_cache_free(&tc);
			goto done;
		}

		/* 5. Tsumamigui 1 (probe 3 signature vars first) */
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

		/* 6. Only You -Re Cross- (probe 3 signature vars) */
		esc_cache.oyr_timer = find_var_names_cached(&tc, "\x91\xe5\x89\xa4\x83\x4a\x83\x45\x83\x93\x83\x5e", "大王カウンタ");
		esc_cache.oyr_hp_max = esc_cache.oyr_timer >= 0 ? find_var_names_cached(&tc, "\x95\xdb\x82\x67\x82\x6f", "保ＨＰ") : -1;
		esc_cache.oyr_enemy_hp = esc_cache.oyr_hp_max >= 0 ? find_var_multi_cached(&tc, "\x93\x47\x82\x67\x82\x6f", "敵ＨＰ", "敌ＨＰ") : -1;
		if (esc_cache.oyr_timer >= 0 && esc_cache.oyr_hp_max >= 0 && esc_cache.oyr_enemy_hp >= 0) {
			esc_cache.oyr_in_battle = find_var_multi_cached(&tc, "\x90\xed\x93\xac\x92\x86", "戦闘中", "战斗中");
			esc_cache.oyr_enemy_id = find_var_multi_cached(&tc, "\x93\x47\x91\xa4", "敵側", "敌侧");
			esc_cache.oyr_otoko = find_var_multi_cached(&tc, "\x8a\xbf", "漢", "汉");
			esc_cache.oyr_skill_enable = find_var_multi_cached(&tc, "\x95\x4b\x8e\x45\x8e\x67\x97\x70\x89\xc2", "必殺使用可", "必杀使用可");
			esc_cache.oyr_skill_flags = find_var_multi_cached(&tc, "\x95\x4b\x93\x60\x8e\xf6", "必伝授", "必传授");
			esc_cache.oyr_cg = find_var_multi_cached(&tc, "\x82\x62\x82\x66\x8c\xa9\x82\xbd", "ＣＧ見た", "ＣＧ见た");
			esc_cache.oyr_hp = find_var_names_cached(&tc, "\x82\x67\x82\x6f", "ＨＰ");
			esc_cache.oyr_atk_base = find_var_multi_cached(&tc, "\x95\xdb\x8d\x55\x8c\x82\x97\xcd", "保攻撃力", "保攻击力");
			esc_cache.oyr_atk = find_var_multi_cached(&tc, "\x8d\x55\x8c\x82\x97\xcd", "攻撃力", "攻击力");
			esc_cache.oyr_def_base = find_var_names_cached(&tc, "\x95\xdb\x96\x68\x8c\xe4\x97\xcd", "保防御力");
			esc_cache.oyr_def = find_var_names_cached(&tc, "\x96\x68\x8c\xe4\x97\xcd", "防御力");
			esc_cache.oyr_spd_base = find_var_names_cached(&tc, "\x95\xdb\x91\x66\x91\x81\x82\xb3", "保素早さ");
			esc_cache.oyr_spd = find_var_names_cached(&tc, "\x91\x66\x91\x81\x82\xb3", "素早さ");
			if (esc_cache.oyr_hp_max + 3 < nact->ain.varnum) {
				if (esc_cache.oyr_atk_base < 0) esc_cache.oyr_atk_base = esc_cache.oyr_hp_max + 1;
				if (esc_cache.oyr_def_base < 0) esc_cache.oyr_def_base = esc_cache.oyr_hp_max + 2;
				if (esc_cache.oyr_spd_base < 0) esc_cache.oyr_spd_base = esc_cache.oyr_hp_max + 3;
			}
			if (esc_cache.oyr_hp >= 0 && esc_cache.oyr_hp + 3 < nact->ain.varnum) {
				if (esc_cache.oyr_atk < 0) esc_cache.oyr_atk = esc_cache.oyr_hp + 1;
				if (esc_cache.oyr_def < 0) esc_cache.oyr_def = esc_cache.oyr_hp + 2;
				if (esc_cache.oyr_spd < 0) esc_cache.oyr_spd = esc_cache.oyr_hp + 3;
			}
			esc_cache.game = S35_GAME_ONLYYOURECROSS;
			if (nact->ain.varnum >= 730)
				oyr_apply_fixed_indices_locked();
			var_table_cache_free(&tc);
			goto done;
		}

		/* 7. Rance 04 (VARI probe) */
		int r04_cur = find_var_names_cached(&tc, "VAR0118_currentCharacter", "VAR0118_currentCharacter");
		int r04_skl = r04_cur >= 0 ? find_var_names_cached(&tc, "VAR0363_selectedSkill", "VAR0363_selectedSkill") : -1;
		if (r04_cur >= 0 && r04_skl >= 0) {
			esc_cache.game = S35_GAME_RANCE04;
			var_table_cache_free(&tc);
			goto done;
		}

		var_table_cache_free(&tc);
	}

	/* 8. SCO filename or verified fixed-layout catalog hint fallback
	 *    (only games with verified fixed variable layouts fall back without VARI;
	 *     titles like Rance 5D / Tsumamigui 1 require confirmed VARI matches so sequels
	 *     never inherit first-game cheats). */
	const char *mod_game_env = SDL_getenv("XSYSTEM35_MODIFIER_GAME");
	esc_cache.game = detect_sco_game(sco0, mod_game_env);
	if (esc_cache.game == S35_GAME_NONE) {
		enum s35_mod_game hinted = parse_catalog_game_id(mod_game_env);
		if (hinted == S35_GAME_ESCALAYER || hinted == S35_GAME_DAIAKUJI ||
		    hinted == S35_GAME_RANCE04 || hinted == S35_GAME_TSUMAMIGUI2 ||
		    hinted == S35_GAME_TOUSHIN1 || hinted == S35_GAME_TOUSHIN2 ||
		    hinted == S35_GAME_ONLYYOURECROSS || hinted == S35_GAME_PASTELCHIME ||
		    hinted == S35_GAME_DALK || hinted == S35_GAME_OUDOUYUUSHA)
			esc_cache.game = hinted;
	}
	if (esc_cache.game == S35_GAME_ESCALAYER)
		esc_apply_fixed_indices_locked();
	else if (esc_cache.game == S35_GAME_DAIAKUJI)
		da_apply_fixed_indices_locked();
	else if (esc_cache.game == S35_GAME_TSUMAMIGUI2)
		tm2_apply_fixed_indices_locked();
	else if (esc_cache.game == S35_GAME_ONLYYOURECROSS)
		oyr_apply_fixed_indices_locked();

done:
	esc_cache.checked = true;
}

static const char *game_id_str(enum s35_mod_game g) {
	switch (g) {
	case S35_GAME_ESCALAYER:      return "escalayer";
	case S35_GAME_DAIAKUJI:       return "daiakuji";
	case S35_GAME_RANCE5D:        return "rance5d";
	case S35_GAME_TSUMAMIGUI:     return "tsumamigui";
	case S35_GAME_KICHIKUOU:      return "kichikuou";
	case S35_GAME_KAERUNYO:       return "kaerunyo";
	case S35_GAME_RANCE04:        return "rance04";
	case S35_GAME_TSUMAMIGUI2:    return "tsumamigui2";
	case S35_GAME_TOUSHIN1:       return "toushin1";
	case S35_GAME_TOUSHIN2:       return "toushin2";
	case S35_GAME_ONLYYOURECROSS: return "onlyyourecross";
	case S35_GAME_PASTELCHIME:    return "pastelchime";
	case S35_GAME_DALK:           return "dalk";
	case S35_GAME_OUDOUYUUSHA:    return "oudouyuusha";
	default:                      return "";
	}
}

static inline bool esc_valid_var(int idx) {
	return nact && idx >= 0 && idx < 65537 && (nact->ain.varnum <= 0 || idx < nact->ain.varnum);
}

static vmvar_t clamp_u16(int v) {
	if (v < 0) return 0;
	if (v > 65535) return 65535;
	return (vmvar_t)v;
}

static vmvar_t boost_stat_val(vmvar_t cur, vmvar_t floor_val, vmvar_t step, vmvar_t cap) {
	if (cur < floor_val)
		return floor_val;
	if (cur >= cap)
		return cur;
	int next = (int)cur + (int)step;
	if (next > (int)cap)
		next = (int)cap;
	return (vmvar_t)next;
}

static vmvar_t s35_arr_get(int var, int idx) {
	if (var < 0 || var >= SYSVAR_MAX || idx < 0)
		return 0;
	struct VarRef ref;
	if (!v_ref_indexed(var, idx, &ref))
		return 0;
	if (ref.page > 0 && ref.page < 256 && varPage[ref.page].value &&
	    ref.index >= 0 && ref.index < varPage[ref.page].size)
		return varPage[ref.page].value[ref.index];
	return 0;
}

static bool s35_arr_set(int var, int idx, vmvar_t val) {
	if (var < 0 || var >= SYSVAR_MAX || idx < 0)
		return false;
	struct VarRef ref;
	if (!v_ref_indexed(var, idx, &ref))
		return false;
	if (ref.page > 0 && ref.page < 256 && varPage[ref.page].value &&
	    ref.index >= 0 && ref.index < varPage[ref.page].size) {
		varPage[ref.page].value[ref.index] = val;
		return true;
	}
	return false;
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

static void r04_heal_party(void) {
	for (int i = 1; i <= 13; i++) {
		vmvar_t mhp = s35_arr_get(129, i);
		if (mhp > 0) {
			if (s35_arr_get(128, i) < mhp)
				s35_arr_set(128, i, mhp);
			vmvar_t msp = s35_arr_get(131, i);
			if (msp > 0 && s35_arr_get(130, i) < msp)
				s35_arr_set(130, i, msp);
		}
	}
}

static void r04_enemy_onehit(void) {
	for (int i = 1; i <= 10; i++) {
		if (s35_arr_get(178, i) == 1 && s35_arr_get(187, i) > 1)
			s35_arr_set(187, i, 1);
	}
}

static void t2_enemy_onehit(void) {
	vmvar_t emax = sysVar[599];
	if (emax == 0)
		return;
	if (sysVar[552] > 1 && sysVar[552] <= emax)
		sysVar[552] = 1;
	if (sysVar[552] > 0) {
		for (int k = 41; k <= 43; k++) {
			if (sysVar[k] > 1 && sysVar[k] <= emax)
				sysVar[k] = 1;
		}
	}
}

static void oyr_heal_party(void) {
	for (int i = 1; i <= 4; i++) {
		vmvar_t mhp = s35_arr_get(esc_cache.oyr_hp_max, i);
		if (mhp > 0 && s35_arr_get(esc_cache.oyr_hp, i) < mhp)
			s35_arr_set(esc_cache.oyr_hp, i, mhp);
	}
}

static void oyr_enemy_onehit(void) {
	if (esc_valid_var(esc_cache.oyr_in_battle) && sysVar[esc_cache.oyr_in_battle] == 1 &&
	    esc_valid_var(esc_cache.oyr_enemy_id)) {
		int eid = (int)sysVar[esc_cache.oyr_enemy_id];
		if (eid > 0 && s35_arr_get(esc_cache.oyr_enemy_hp, eid) > 1)
			s35_arr_set(esc_cache.oyr_enemy_hp, eid, 1);
	}
}

static void pc1_heal_party(void) {
	for (int i = 0; i <= 11; i++) {
		vmvar_t mhp = s35_arr_get(408, i);
		if (mhp > 0) {
			if (s35_arr_get(407, i) < mhp)
				s35_arr_set(407, i, mhp);
			vmvar_t mmp = s35_arr_get(410, i);
			if (mmp > 0 && s35_arr_get(409, i) < mmp)
				s35_arr_set(409, i, mmp);
			vmvar_t mcp = s35_arr_get(412, i);
			if (mcp > 0 && s35_arr_get(411, i) < mcp)
				s35_arr_set(411, i, mcp);
		}
	}
	if (sysVar[184] != 0) {
		for (int i = 10; i <= 12; i++) {
			vmvar_t bmhp = s35_arr_get(567, i);
			if (bmhp > 0 && s35_arr_get(568, i) < bmhp)
				s35_arr_set(568, i, bmhp);
		}
	}
}

static void pc1_enemy_onehit(void) {
	if (sysVar[184] != 0) {
		for (int i = 1; i <= 9; i++) {
			if (s35_arr_get(567, i) > 0 && s35_arr_get(568, i) > 1)
				s35_arr_set(568, i, 1);
		}
	}
}

static void dk_heal_party(void) {
	for (int i = 1; i <= 15; i++) {
		vmvar_t mhp = s35_arr_get(169, i);
		if (mhp > 0 && s35_arr_get(156, i) < mhp)
			s35_arr_set(156, i, mhp);
	}
	if (sysVar[497] < 99 && s35_arr_get(169, 1) > 0)
		sysVar[497] = 99;
}

static void dk_enemy_onehit(void) {
	for (int i = 1; i <= 99; i++) {
		if (s35_arr_get(195, i) > 1)
			s35_arr_set(195, i, 1);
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

	if (esc_cache.game == S35_GAME_RANCE04) {
		if (strncmp(spec, "r04_gold_add=", 13) == 0) {
			sysVar[462] = clamp_u16((int)sysVar[462] + atoi(spec + 13));
		} else if (strcmp(spec, "r04_gold_max") == 0) {
			sysVar[462] = 60000;
		} else if (strcmp(spec, "r04_heal") == 0) {
			r04_heal_party();
		} else if (strcmp(spec, "r04_enemy_onehit") == 0) {
			r04_enemy_onehit();
		} else if (strcmp(spec, "r04_reset_actions") == 0) {
			for (int i = 1; i <= 13; i++) {
				if (s35_arr_get(119, i) == 1 && s35_arr_get(120, i) == 1)
					s35_arr_set(120, i, 0);
			}
		} else if (strncmp(spec, "r04_exp_add=", 12) == 0) {
			int delta = atoi(spec + 12);
			for (int i = 1; i <= 13; i++) {
				if (s35_arr_get(129, i) > 0) {
					int next = (int)s35_arr_get(126, i) + delta;
					if (next > 60000) next = 60000;
					s35_arr_set(126, i, clamp_u16(next));
				}
			}
		} else if (strcmp(spec, "r04_stats_boost") == 0) {
			static const int r04_stat_vars[] = { 132, 133, 134, 135 };
			for (int i = 1; i <= 13; i++) {
				vmvar_t mhp = s35_arr_get(129, i);
				if (mhp == 0)
					continue;
				if (mhp < 999) {
					mhp = 999;
					s35_arr_set(129, i, mhp);
				}
				if (s35_arr_get(128, i) < mhp)
					s35_arr_set(128, i, mhp);
				vmvar_t msp = s35_arr_get(131, i);
				if (msp < 999) {
					msp = 999;
					s35_arr_set(131, i, msp);
				}
				if (s35_arr_get(130, i) < msp)
					s35_arr_set(130, i, msp);
				for (size_t k = 0; k < sizeof(r04_stat_vars) / sizeof(r04_stat_vars[0]); k++) {
					int v = r04_stat_vars[k];
					s35_arr_set(v, i, boost_stat_val(s35_arr_get(v, i), 500, 50, 999));
				}
				if (s35_arr_get(124, i) < 9999)
					s35_arr_set(124, i, 9999);
			}
		}
		return;
	}

	if (esc_cache.game == S35_GAME_TSUMAMIGUI2) {
		if (strcmp(spec, "tm2_stamina_max") == 0 || strcmp(spec, "tm2_heal") == 0) {
			if (esc_valid_var(esc_cache.tm2_stamina_max) && esc_valid_var(esc_cache.tm2_stamina)) {
				vmvar_t max_stamina = sysVar[esc_cache.tm2_stamina_max];
				if (max_stamina > 0 && sysVar[esc_cache.tm2_stamina] < max_stamina)
					sysVar[esc_cache.tm2_stamina] = max_stamina;
			}
		} else if (strncmp(spec, "tm2_gold_add=", 13) == 0 && esc_valid_var(esc_cache.tm2_gold)) {
			int next = (int)sysVar[esc_cache.tm2_gold] + atoi(spec + 13);
			if (next > 60000) next = 60000;
			sysVar[esc_cache.tm2_gold] = clamp_u16(next);
		} else if (strcmp(spec, "tm2_gold_max") == 0 && esc_valid_var(esc_cache.tm2_gold)) {
			sysVar[esc_cache.tm2_gold] = 50000;
		} else if (strcmp(spec, "tm2_stats_max") == 0) {
			if (esc_valid_var(esc_cache.tm2_endurance)) sysVar[esc_cache.tm2_endurance] = 100;
			if (esc_valid_var(esc_cache.tm2_tech)) sysVar[esc_cache.tm2_tech] = 100;
			if (esc_valid_var(esc_cache.tm2_kindness)) sysVar[esc_cache.tm2_kindness] = 100;
		} else if (strcmp(spec, "tm2_love_max") == 0) {
			/* Never touch ☆[22], ☆[23], or ☆[29] (triggers Shota/Yuuki ending). */
			for (int c = 1; c <= 4; c++) {
				s35_arr_set(esc_cache.tm2_chr_arr, c * 10 + 0, 100);
				s35_arr_set(esc_cache.tm2_chr_arr, c * 10 + 1, 4);
			}
			s35_arr_set(esc_cache.tm2_chr_arr, 14, 100);
			s35_arr_set(esc_cache.tm2_chr_arr, 15, 4);
			s35_arr_set(esc_cache.tm2_chr_arr, 87, 0);
		} else if (strcmp(spec, "tm2_clear_penalty") == 0) {
			if (esc_valid_var(esc_cache.tm2_penalty)) sysVar[esc_cache.tm2_penalty] = 0;
			s35_arr_set(esc_cache.tm2_chr_arr, 87, 0);
		} else if (strcmp(spec, "tm2_unlock_recall") == 0) {
			esc_unlock_var_all(esc_cache.tm2_recall_arr);
			if (esc_valid_var(esc_cache.tm2_clear))
				sysVar[esc_cache.tm2_clear] = 1;
		}
		return;
	}

	if (esc_cache.game == S35_GAME_TOUSHIN1) {
		if (strncmp(spec, "t1_gold_add=", 12) == 0 || strncmp(spec, "tt1_gold_add=", 13) == 0) {
			int off = spec[1] == 't' ? 13 : 12;
			sysVar[30] = clamp_u16((int)sysVar[30] + atoi(spec + off));
		} else if (strcmp(spec, "t1_gold_max") == 0 || strcmp(spec, "tt1_gold_max") == 0) {
			sysVar[30] = 60000;
		} else if (strcmp(spec, "t1_heal") == 0 || strcmp(spec, "tt1_heal") == 0) {
			if (sysVar[27] > 0 && sysVar[26] < sysVar[27]) sysVar[26] = sysVar[27];
			if (sysVar[29] > 0 && sysVar[28] < sysVar[29]) sysVar[28] = sysVar[29];
		} else if (strcmp(spec, "t1_enemy_onehit") == 0 || strcmp(spec, "tt1_enemy_onehit") == 0) {
			if (sysVar[200] > 0 && sysVar[202] > 1) sysVar[202] = 1;
		} else if (strncmp(spec, "t1_exp_add=", 11) == 0 || strncmp(spec, "tt1_exp_add=", 12) == 0) {
			int delta = atoi(spec + (spec[1] == 't' ? 12 : 11));
			sysVar[40] = clamp_u16((int)sysVar[40] + delta);
			sysVar[42] = clamp_u16((int)sysVar[42] + delta);
		} else if (strcmp(spec, "t1_items_max") == 0 || strcmp(spec, "tt1_items_max") == 0) {
			sysVar[92] = sysVar[93] = sysVar[94] = sysVar[95] = sysVar[144] = 99;
		} else if (strcmp(spec, "t1_stats_boost") == 0 || strcmp(spec, "tt1_stats_boost") == 0) {
			if (sysVar[27] < 999) sysVar[27] = 999;
			if (sysVar[26] < sysVar[27]) sysVar[26] = sysVar[27];
			if (sysVar[29] < 999) sysVar[29] = 999;
			if (sysVar[28] < sysVar[29]) sysVar[28] = sysVar[29];
			static const int t1_stat_vars[] = { 32, 33, 34, 37, 38 };
			for (size_t k = 0; k < sizeof(t1_stat_vars) / sizeof(t1_stat_vars[0]); k++) {
				int v = t1_stat_vars[k];
				sysVar[v] = boost_stat_val(sysVar[v], 250, 50, 999);
			}
		}
		return;
	}

	if (esc_cache.game == S35_GAME_TOUSHIN2) {
		if (strncmp(spec, "t2_gold_add=", 12) == 0 || strncmp(spec, "tt2_gold_add=", 13) == 0) {
			int off = spec[1] == 't' ? 13 : 12;
			sysVar[182] = clamp_u16((int)sysVar[182] + atoi(spec + off));
		} else if (strcmp(spec, "t2_gold_max") == 0 || strcmp(spec, "tt2_gold_max") == 0) {
			sysVar[182] = 60000;
		} else if (strcmp(spec, "t2_heal") == 0 || strcmp(spec, "tt2_heal") == 0) {
			if (sysVar[172] > 0 && sysVar[171] < sysVar[172]) sysVar[171] = sysVar[172];
			if (sysVar[174] > 0 && sysVar[173] < sysVar[174]) sysVar[173] = sysVar[174];
		} else if (strcmp(spec, "t2_enemy_onehit") == 0 || strcmp(spec, "tt2_enemy_onehit") == 0) {
			t2_enemy_onehit();
		} else if (strncmp(spec, "t2_exp_add=", 11) == 0 || strncmp(spec, "tt2_exp_add=", 12) == 0) {
			int off = spec[1] == 't' ? 12 : 11;
			sysVar[170] = clamp_u16((int)sysVar[170] + atoi(spec + off));
		} else if (strcmp(spec, "t2_stats_boost") == 0 || strcmp(spec, "tt2_stats_boost") == 0) {
			if (sysVar[172] < 999) sysVar[172] = 999;
			if (sysVar[171] < sysVar[172]) sysVar[171] = sysVar[172];
			if (sysVar[174] < 999) sysVar[174] = 999;
			if (sysVar[173] < sysVar[174]) sysVar[173] = sysVar[174];
			for (int v = 175; v <= 181; v++)
				sysVar[v] = boost_stat_val(sysVar[v], 250, 50, 999);
		}
		return;
	}

	if (esc_cache.game == S35_GAME_ONLYYOURECROSS) {
		if (strcmp(spec, "oyr_heal") == 0) {
			oyr_heal_party();
		} else if (strcmp(spec, "oyr_enemy_onehit") == 0) {
			oyr_enemy_onehit();
		} else if (strcmp(spec, "oyr_timer_max") == 0 || strcmp(spec, "oyr_timer_reset") == 0) {
			if (esc_valid_var(esc_cache.oyr_timer) &&
			    sysVar[esc_cache.oyr_timer] > 0 && sysVar[esc_cache.oyr_timer] <= 9999)
				sysVar[esc_cache.oyr_timer] = 9999;
		} else if (strcmp(spec, "oyr_otoko_max") == 0) {
			if (esc_valid_var(esc_cache.oyr_otoko))
				sysVar[esc_cache.oyr_otoko] = 20;
		} else if (strcmp(spec, "oyr_stats_boost") == 0) {
			const int base_vars[3] = { esc_cache.oyr_atk_base, esc_cache.oyr_def_base, esc_cache.oyr_spd_base };
			const int cur_vars[3]  = { esc_cache.oyr_atk,      esc_cache.oyr_def,      esc_cache.oyr_spd };
			for (int i = 1; i <= 4; i++) {
				vmvar_t mhp = s35_arr_get(esc_cache.oyr_hp_max, i);
				if (mhp == 0)
					continue;
				if (mhp < 999) {
					mhp = 999;
					s35_arr_set(esc_cache.oyr_hp_max, i, mhp);
				}
				if (s35_arr_get(esc_cache.oyr_hp, i) < mhp)
					s35_arr_set(esc_cache.oyr_hp, i, mhp);
				for (int s = 0; s < 3; s++) {
					vmvar_t bv = s35_arr_get(base_vars[s], i);
					vmvar_t cv = s35_arr_get(cur_vars[s], i);
					vmvar_t target = bv > cv ? bv : cv;
					if (target < 500) target = 500;
					if (bv < target) s35_arr_set(base_vars[s], i, target);
					if (cv < target) s35_arr_set(cur_vars[s], i, target);
				}
			}
		} else if (strcmp(spec, "oyr_skills_unlock") == 0) {
			if (esc_valid_var(esc_cache.oyr_skill_enable))
				sysVar[esc_cache.oyr_skill_enable] = 1;
			if (esc_cache.oyr_skill_flags >= 0) {
				for (int k = 1; k <= 10; k++) {
					if (esc_valid_var(esc_cache.oyr_skill_flags + k))
						sysVar[esc_cache.oyr_skill_flags + k] = 1;
				}
			}
		} else if (strcmp(spec, "oyr_unlock_gallery") == 0) {
			struct VarPage *pg = da_bound_page(esc_cache.oyr_cg);
			if (pg && pg->size > 1) {
				int end = pg->size - 1;
				if (end > 7999)
					end = 7999;
				for (int i = 1; i <= end; i++) {
					if (pg->value[i] == 0)
						pg->value[i] = 1;
				}
			}
		}
		return;
	}

	if (esc_cache.game == S35_GAME_PASTELCHIME) {
		if (strncmp(spec, "pc1_gold_add=", 13) == 0) {
			sysVar[400] = clamp_u16((int)sysVar[400] + atoi(spec + 13));
		} else if (strcmp(spec, "pc1_gold_max") == 0) {
			sysVar[400] = 60000;
		} else if (strncmp(spec, "pc1_credits_add=", 16) == 0) {
			sysVar[401] = clamp_u16((int)sysVar[401] + atoi(spec + 16));
		} else if (strcmp(spec, "pc1_heal") == 0) {
			pc1_heal_party();
		} else if (strcmp(spec, "pc1_enemy_onehit") == 0) {
			pc1_enemy_onehit();
		} else if (strncmp(spec, "pc1_exp_add=", 12) == 0) {
			int delta = atoi(spec + 12);
			for (int i = 0; i <= 11; i++) {
				if (s35_arr_get(408, i) > 0)
					s35_arr_set(416, i, clamp_u16((int)s35_arr_get(416, i) + delta));
			}
		} else if (strcmp(spec, "pc1_love_max") == 0) {
			for (int v = 143; v <= 147; v++) {
				if (sysVar[v] < 100)
					sysVar[v] = 100;
			}
		} else if (strcmp(spec, "pc1_stats_boost") == 0) {
			for (int i = 0; i <= 11; i++) {
				vmvar_t mhp = s35_arr_get(408, i);
				if (mhp == 0)
					continue;
				if (mhp < 999) {
					mhp = 999;
					s35_arr_set(408, i, mhp);
				}
				if (s35_arr_get(407, i) < mhp) s35_arr_set(407, i, mhp);
				vmvar_t mmp = s35_arr_get(410, i);
				if (mmp < 999) {
					mmp = 999;
					s35_arr_set(410, i, mmp);
				}
				if (s35_arr_get(409, i) < mmp) s35_arr_set(409, i, mmp);
				vmvar_t mcp = s35_arr_get(412, i);
				if (mcp < 999) {
					mcp = 999;
					s35_arr_set(412, i, mcp);
				}
				if (s35_arr_get(411, i) < mcp) s35_arr_set(411, i, mcp);
			}
			if (sysVar[184] != 0) {
				for (int i = 10; i <= 12; i++) {
					vmvar_t bmhp = s35_arr_get(567, i);
					if (bmhp > 0) {
						if (bmhp < 999) {
							bmhp = 999;
							s35_arr_set(567, i, bmhp);
						}
						if (s35_arr_get(568, i) < bmhp)
							s35_arr_set(568, i, bmhp);
					}
				}
			}
		}
		return;
	}

	if (esc_cache.game == S35_GAME_DALK) {
		if (strncmp(spec, "dk_gold_add=", 12) == 0 || strncmp(spec, "dk1_gold_add=", 13) == 0) {
			int off = spec[2] == '1' ? 13 : 12;
			sysVar[263] = clamp_u16((int)sysVar[263] + atoi(spec + off));
		} else if (strcmp(spec, "dk_gold_max") == 0 || strcmp(spec, "dk1_gold_max") == 0) {
			sysVar[263] = 60000;
		} else if (strncmp(spec, "dk_dip_add=", 11) == 0 || strncmp(spec, "dk1_dip_add=", 12) == 0) {
			int off = spec[2] == '1' ? 12 : 11;
			sysVar[280] = clamp_u16((int)sysVar[280] + atoi(spec + off));
		} else if (strcmp(spec, "dk_heal") == 0 || strcmp(spec, "dk1_heal") == 0) {
			dk_heal_party();
		} else if (strcmp(spec, "dk_enemy_onehit") == 0 || strcmp(spec, "dk1_enemy_onehit") == 0) {
			dk_enemy_onehit();
		} else if (strcmp(spec, "dk_potions_max") == 0 || strcmp(spec, "dk1_items_max") == 0) {
			for (int v = 485; v <= 494; v++)
				sysVar[v] = 99;
		} else if (strncmp(spec, "dk_exp_add=", 11) == 0 || strncmp(spec, "dk1_exp_add=", 12) == 0) {
			int delta = atoi(spec + (spec[2] == '1' ? 12 : 11));
			for (int i = 1; i <= 15; i++) {
				if (s35_arr_get(169, i) > 0)
					s35_arr_set(152, i, clamp_u16((int)s35_arr_get(152, i) + delta));
			}
		} else if (strcmp(spec, "dk_stats_boost") == 0 || strcmp(spec, "dk1_stats_boost") == 0) {
			static const int dk_stat_vars[] = { 165, 166, 167, 168, 171, 172 };
			for (int i = 1; i <= 15; i++) {
				vmvar_t mhp = s35_arr_get(169, i);
				if (mhp == 0)
					continue;
				if (mhp < 999) {
					mhp = 999;
					s35_arr_set(169, i, mhp);
				}
				if (s35_arr_get(156, i) < mhp)
					s35_arr_set(156, i, mhp);
				for (size_t k = 0; k < sizeof(dk_stat_vars) / sizeof(dk_stat_vars[0]); k++) {
					int v = dk_stat_vars[k];
					s35_arr_set(v, i, boost_stat_val(s35_arr_get(v, i), 200, 50, 999));
				}
			}
		}
		return;
	}

	if (esc_cache.game == S35_GAME_OUDOUYUUSHA) {
		if (strncmp(spec, "oy_gold_add=", 12) == 0 || strncmp(spec, "ody_gold_add=", 13) == 0) {
			int off = spec[1] == 'd' ? 13 : 12;
			sysVar[580] = clamp_u16((int)sysVar[580] + atoi(spec + off));
		} else if (strcmp(spec, "oy_gold_max") == 0 || strcmp(spec, "ody_gold_max") == 0) {
			sysVar[580] = 60000;
		} else if (strcmp(spec, "oy_heal") == 0 || strcmp(spec, "ody_heal") == 0) {
			if (sysVar[575] > 0 && sysVar[574] < sysVar[575]) sysVar[574] = sysVar[575];
			if (sysVar[577] > 0 && sysVar[576] < sysVar[577]) sysVar[576] = sysVar[577];
		} else if (strcmp(spec, "oy_enemy_onehit") == 0 || strcmp(spec, "ody_enemy_onehit") == 0) {
			if (sysVar[575] > 0 && sysVar[617] > 0 && sysVar[616] > 1 && sysVar[616] <= sysVar[617])
				sysVar[616] = 1;
		} else if (strncmp(spec, "oy_exp_add=", 11) == 0 || strncmp(spec, "ody_exp_add=", 12) == 0) {
			int off = spec[1] == 'd' ? 12 : 11;
			sysVar[578] = clamp_u16((int)sysVar[578] + atoi(spec + off));
		} else if (strcmp(spec, "oy_skills_unlock") == 0 || strcmp(spec, "ody_skills_unlock") == 0) {
			for (int v = 602; v <= 612; v++)
				sysVar[v] = 1;
		} else if (strcmp(spec, "oy_items_max") == 0 || strcmp(spec, "ody_items_max") == 0) {
			for (int v = 333; v <= 348; v++) {
				if (sysVar[v] < 99) sysVar[v] = 99;
			}
			for (int v = 369; v <= 372; v++) {
				if (sysVar[v] < 99) sysVar[v] = 99;
			}
		} else if (strcmp(spec, "oy_stats_boost") == 0 || strcmp(spec, "ody_stats_boost") == 0) {
			if (sysVar[575] < 9999) sysVar[575] = 9999;
			if (sysVar[574] < sysVar[575]) sysVar[574] = sysVar[575];
			if (sysVar[577] < 999) sysVar[577] = 999;
			if (sysVar[576] < sysVar[577]) sysVar[576] = sysVar[577];
			for (int v = 583; v <= 588; v++) {
				if (sysVar[v] < 999) sysVar[v] = 999;
			}
			if (sysVar[589] < 100) sysVar[589] = 100;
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
	} else if (esc_cache.game == S35_GAME_RANCE04) {
		if (locks & (1 << 0))
			r04_heal_party();
		if (locks & (1 << 1))
			r04_enemy_onehit();
		if ((locks & (1 << 2)) && sysVar[462] < 50000 && s35_arr_get(129, 1) > 0)
			sysVar[462] = 50000;
	} else if (esc_cache.game == S35_GAME_TSUMAMIGUI2) {
		if ((locks & (1 << 0)) && esc_valid_var(esc_cache.tm2_stamina_max) && esc_valid_var(esc_cache.tm2_stamina)) {
			vmvar_t m = sysVar[esc_cache.tm2_stamina_max];
			if (m > 0 && sysVar[esc_cache.tm2_stamina] < m)
				sysVar[esc_cache.tm2_stamina] = m;
		}
		if ((locks & (1 << 1)) && esc_valid_var(esc_cache.tm2_stamina_max) &&
		    sysVar[esc_cache.tm2_stamina_max] > 0 && esc_valid_var(esc_cache.tm2_gold) &&
		    sysVar[esc_cache.tm2_gold] < 50000)
			sysVar[esc_cache.tm2_gold] = 50000;
		if (locks & (1 << 2)) {
			if (esc_valid_var(esc_cache.tm2_penalty))
				sysVar[esc_cache.tm2_penalty] = 0;
			s35_arr_set(esc_cache.tm2_chr_arr, 87, 0);
		}
	} else if (esc_cache.game == S35_GAME_TOUSHIN1) {
		if (locks & (1 << 0)) {
			if (sysVar[27] > 0 && sysVar[26] < sysVar[27]) sysVar[26] = sysVar[27];
			if (sysVar[29] > 0 && sysVar[28] < sysVar[29]) sysVar[28] = sysVar[29];
		}
		if ((locks & (1 << 1)) && sysVar[200] > 0 && sysVar[202] > 1)
			sysVar[202] = 1;
		if ((locks & (1 << 2)) && sysVar[27] > 0 && sysVar[30] < 50000)
			sysVar[30] = 50000;
	} else if (esc_cache.game == S35_GAME_TOUSHIN2) {
		if (sysVar[172] > 0) {
			if (locks & (1 << 0)) {
				if (sysVar[171] < sysVar[172]) sysVar[171] = sysVar[172];
				if (sysVar[174] > 0 && sysVar[173] < sysVar[174]) sysVar[173] = sysVar[174];
			}
			if (locks & (1 << 1))
				t2_enemy_onehit();
			if ((locks & (1 << 2)) && sysVar[182] < 50000)
				sysVar[182] = 50000;
		}
	} else if (esc_cache.game == S35_GAME_ONLYYOURECROSS) {
		if (locks & (1 << 0))
			oyr_heal_party();
		if (locks & (1 << 1))
			oyr_enemy_onehit();
		if ((locks & (1 << 2)) && esc_valid_var(esc_cache.oyr_timer) &&
		    sysVar[esc_cache.oyr_timer] > 0 && sysVar[esc_cache.oyr_timer] <= 9999)
			sysVar[esc_cache.oyr_timer] = 9999;
		if ((locks & (1 << 3)) && esc_valid_var(esc_cache.oyr_otoko) &&
		    sysVar[esc_cache.oyr_otoko] < 20)
			sysVar[esc_cache.oyr_otoko] = 20;
	} else if (esc_cache.game == S35_GAME_PASTELCHIME) {
		if (locks & (1 << 0))
			pc1_heal_party();
		if (locks & (1 << 1))
			pc1_enemy_onehit();
		if ((locks & (1 << 2)) && (s35_arr_get(408, 0) > 0 || s35_arr_get(408, 1) > 0) &&
		    sysVar[400] < 50000)
			sysVar[400] = 50000;
	} else if (esc_cache.game == S35_GAME_DALK) {
		if (locks & (1 << 0))
			dk_heal_party();
		if (locks & (1 << 1))
			dk_enemy_onehit();
		if ((locks & (1 << 2)) && s35_arr_get(169, 1) > 0 && sysVar[263] < 50000)
			sysVar[263] = 50000;
	} else if (esc_cache.game == S35_GAME_OUDOUYUUSHA) {
		if ((locks & (1 << 0)) && sysVar[575] > 0) {
			if (sysVar[574] < sysVar[575]) sysVar[574] = sysVar[575];
			if (sysVar[577] > 0 && sysVar[576] < sysVar[577]) sysVar[576] = sysVar[577];
		}
		if ((locks & (1 << 1)) && sysVar[575] > 0 && sysVar[617] > 0 &&
		    sysVar[616] > 1 && sysVar[616] <= sysVar[617])
			sysVar[616] = 1;
		if ((locks & (1 << 2)) && sysVar[575] > 0 && sysVar[580] < 50000)
			sysVar[580] = 50000;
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

static void update_live_state_sdl_thread(int locks, uint32_t req_seq, bool force) {
	pthread_mutex_lock(&esc_cache_lock);
	refresh_escalayer_cache_locked();
	if (esc_cache.game == S35_GAME_NONE) {
		bool need_pub = !s_none_state_published || force;
		s_none_state_published = true;
		pthread_mutex_unlock(&esc_cache_lock);
		if (need_pub)
			publish_live_state_json_seq(strdup("{\"game\":\"system3\",\"ready\":true}"), req_seq, true);
		else
			publish_live_state_json_seq(NULL, req_seq, false);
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
	} else if (esc_cache.game == S35_GAME_RANCE04) {
		cJSON_AddNumberToObject(root, "gold", sysVar[462]);
		cJSON_AddNumberToObject(root, "hp", s35_arr_get(128, 1));
		cJSON_AddNumberToObject(root, "hpMax", s35_arr_get(129, 1));
		cJSON_AddNumberToObject(root, "sp", s35_arr_get(130, 1));
		cJSON_AddNumberToObject(root, "lv", s35_arr_get(123, 1));
	} else if (esc_cache.game == S35_GAME_TSUMAMIGUI2) {
		if (esc_valid_var(esc_cache.tm2_stamina)) cJSON_AddNumberToObject(root, "stamina", sysVar[esc_cache.tm2_stamina]);
		if (esc_valid_var(esc_cache.tm2_stamina_max)) cJSON_AddNumberToObject(root, "staminaMax", sysVar[esc_cache.tm2_stamina_max]);
		if (esc_valid_var(esc_cache.tm2_gold)) cJSON_AddNumberToObject(root, "gold", sysVar[esc_cache.tm2_gold]);
		if (esc_valid_var(esc_cache.tm2_endurance)) cJSON_AddNumberToObject(root, "endurance", sysVar[esc_cache.tm2_endurance]);
		if (esc_valid_var(esc_cache.tm2_tech)) cJSON_AddNumberToObject(root, "tech", sysVar[esc_cache.tm2_tech]);
		if (esc_valid_var(esc_cache.tm2_kindness)) cJSON_AddNumberToObject(root, "kindness", sysVar[esc_cache.tm2_kindness]);
		if (esc_valid_var(esc_cache.tm2_penalty)) cJSON_AddNumberToObject(root, "penalty", sysVar[esc_cache.tm2_penalty]);
		if (esc_valid_var(esc_cache.tm2_day)) cJSON_AddNumberToObject(root, "day", sysVar[esc_cache.tm2_day]);
	} else if (esc_cache.game == S35_GAME_TOUSHIN1) {
		cJSON_AddNumberToObject(root, "hp", sysVar[26]);
		cJSON_AddNumberToObject(root, "hpMax", sysVar[27]);
		cJSON_AddNumberToObject(root, "mp", sysVar[28]);
		cJSON_AddNumberToObject(root, "mpMax", sysVar[29]);
		cJSON_AddNumberToObject(root, "vt", sysVar[28]);
		cJSON_AddNumberToObject(root, "vtMax", sysVar[29]);
		cJSON_AddNumberToObject(root, "gold", sysVar[30]);
		cJSON_AddNumberToObject(root, "lv", sysVar[39]);
		cJSON_AddNumberToObject(root, "enemyHp", sysVar[200] > 0 ? sysVar[202] : 0);
	} else if (esc_cache.game == S35_GAME_TOUSHIN2) {
		cJSON_AddNumberToObject(root, "hp", sysVar[171]);
		cJSON_AddNumberToObject(root, "hpMax", sysVar[172]);
		cJSON_AddNumberToObject(root, "sp", sysVar[173]);
		cJSON_AddNumberToObject(root, "spMax", sysVar[174]);
		cJSON_AddNumberToObject(root, "gold", sysVar[182]);
		cJSON_AddNumberToObject(root, "lv", sysVar[169]);
		cJSON_AddNumberToObject(root, "enemyHp", (sysVar[599] > 0 && sysVar[552] <= sysVar[599]) ? sysVar[552] : 0);
	} else if (esc_cache.game == S35_GAME_ONLYYOURECROSS) {
		cJSON_AddNumberToObject(root, "hp", s35_arr_get(esc_cache.oyr_hp, 1));
		cJSON_AddNumberToObject(root, "hpMax", s35_arr_get(esc_cache.oyr_hp_max, 1));
		if (esc_valid_var(esc_cache.oyr_otoko)) cJSON_AddNumberToObject(root, "otoko", sysVar[esc_cache.oyr_otoko]);
		if (esc_valid_var(esc_cache.oyr_timer)) cJSON_AddNumberToObject(root, "timer", sysVar[esc_cache.oyr_timer]);
		int oyr_ehp = 0;
		if (esc_valid_var(esc_cache.oyr_in_battle) && sysVar[esc_cache.oyr_in_battle] == 1 &&
		    esc_valid_var(esc_cache.oyr_enemy_id)) {
			int eid = (int)sysVar[esc_cache.oyr_enemy_id];
			if (eid > 0)
				oyr_ehp = s35_arr_get(esc_cache.oyr_enemy_hp, eid);
		}
		cJSON_AddNumberToObject(root, "enemyHp", oyr_ehp);
	} else if (esc_cache.game == S35_GAME_PASTELCHIME) {
		int pc_slot = (s35_arr_get(408, 0) > 0) ? 0 : 1;
		cJSON_AddNumberToObject(root, "gold", sysVar[400]);
		cJSON_AddNumberToObject(root, "credits", sysVar[401]);
		cJSON_AddNumberToObject(root, "hp", s35_arr_get(407, pc_slot));
		cJSON_AddNumberToObject(root, "hpMax", s35_arr_get(408, pc_slot));
		cJSON_AddNumberToObject(root, "mp", s35_arr_get(409, pc_slot));
		cJSON_AddNumberToObject(root, "cp", s35_arr_get(411, pc_slot));
	} else if (esc_cache.game == S35_GAME_DALK) {
		cJSON_AddNumberToObject(root, "gold", sysVar[263]);
		cJSON_AddNumberToObject(root, "dip", sysVar[280]);
		cJSON_AddNumberToObject(root, "hp", s35_arr_get(156, 1));
		cJSON_AddNumberToObject(root, "hpMax", s35_arr_get(169, 1));
		cJSON_AddNumberToObject(root, "lv", s35_arr_get(151, 1));
	} else if (esc_cache.game == S35_GAME_OUDOUYUUSHA) {
		cJSON_AddNumberToObject(root, "hp", sysVar[574]);
		cJSON_AddNumberToObject(root, "hpMax", sysVar[575]);
		cJSON_AddNumberToObject(root, "mp", sysVar[576]);
		cJSON_AddNumberToObject(root, "mpMax", sysVar[577]);
		cJSON_AddNumberToObject(root, "gold", sysVar[580]);
		cJSON_AddNumberToObject(root, "lv", sysVar[573]);
		cJSON_AddNumberToObject(root, "enemyHp", (sysVar[617] > 0 && sysVar[616] <= sysVar[617]) ? sysVar[616] : 0);
	}
	pthread_mutex_unlock(&esc_cache_lock);

	char *out = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);
	publish_live_state_json_seq(out, req_seq, true);
}

S35_MOD_EXPORT
char *xsystem35_modifier_live_state(void)
{
	pthread_mutex_lock(&live_state_lock);
	if (!session_active) {
#ifdef ALICEHUB_IOS
		char *out = live_state_json ? strdup(live_state_json) : NULL;
#else
		char *out = strdup(live_state_json ? live_state_json : "{}");
#endif
		pthread_mutex_unlock(&live_state_lock);
		return out;
	}

	if (owner_thread_valid && pthread_equal(pthread_self(), owner_thread)) {
		uint32_t target = ++live_state_req_seq;
		pthread_mutex_unlock(&live_state_lock);

		pthread_mutex_lock(&action_lock);
		int locks = esc_live_locks;
		pthread_mutex_unlock(&action_lock);

		update_live_state_sdl_thread(locks, target, true);

		pthread_mutex_lock(&live_state_lock);
#ifdef ALICEHUB_IOS
		char *out = live_state_json ? strdup(live_state_json) : NULL;
#else
		char *out = strdup(live_state_json ? live_state_json : "{}");
#endif
		pthread_mutex_unlock(&live_state_lock);
		return out;
	}

	uint32_t gen = live_state_session_gen;
	uint32_t target = ++live_state_req_seq;
	atomic_store_explicit(&has_active_work, true, memory_order_seq_cst);
	pthread_mutex_unlock(&live_state_lock);

	gfx_android_wake_idle();

	pthread_mutex_lock(&live_state_lock);
	struct timespec ts;
	if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
		ts.tv_nsec += 25000000L;
		if (ts.tv_nsec >= 1000000000L) {
			ts.tv_sec += 1;
			ts.tv_nsec -= 1000000000L;
		}
		while (session_active && live_state_session_gen == gen &&
		       (int32_t)(live_state_built_seq - target) < 0) {
			int rc = pthread_cond_timedwait(&live_state_cond, &live_state_lock, &ts);
			if (rc == ETIMEDOUT || (rc != 0 && rc != EINTR))
				break;
		}
	}
#ifdef ALICEHUB_IOS
	char *out = live_state_json ? strdup(live_state_json) : NULL;
#else
	char *out = strdup(live_state_json ? live_state_json : "{}");
#endif
	pthread_mutex_unlock(&live_state_lock);
	return out;
}

S35_MOD_EXPORT
void xsystem35_modifier_set_locks(int mask)
{
	pthread_mutex_lock(&action_lock);
	esc_live_locks = mask;
	pthread_mutex_unlock(&action_lock);
	atomic_store_explicit(&has_active_work, true, memory_order_seq_cst);
	gfx_android_wake_idle();
}

S35_MOD_EXPORT
int xsystem35_modifier_get_locks(void)
{
	pthread_mutex_lock(&action_lock);
	int mask = esc_live_locks;
	pthread_mutex_unlock(&action_lock);
	return mask;
}

S35_MOD_EXPORT
void xsystem35_modifier_apply_action(const char *action)
{
	if (!action)
		return;
	pthread_mutex_lock(&action_lock);
	if (strcmp(action, "sys35_restart_game") == 0) {
		pending_restart = true;
		pending_quit = false;
		pending_action_count = 0;
		pthread_mutex_unlock(&action_lock);
		atomic_store_explicit(&has_active_work, true, memory_order_seq_cst);
		gfx_android_wake_idle();
		return;
	}
	if (strcmp(action, "sys35_quit_game") == 0) {
		pending_quit = true;
		pending_restart = false;
		pending_action_count = 0;
		pthread_mutex_unlock(&action_lock);
		atomic_store_explicit(&has_active_work, true, memory_order_seq_cst);
		gfx_android_wake_idle();
		return;
	}
#if !defined(_WIN32) || defined(ALICEHUB_WINDOWS)
	if (strncmp(action, "sys35_letter_spacing=", 21) == 0) {
		int pct = atoi(action + 21);
		pthread_mutex_unlock(&action_lock);
		xsystem35_set_letter_spacing(pct);
		return;
	}
	if (strncmp(action, "sys35_line_spacing=", 19) == 0) {
		int pct = atoi(action + 19);
		pthread_mutex_unlock(&action_lock);
		xsystem35_set_line_spacing(pct);
		return;
	}
	if (strncmp(action, "sys35_overflow_guard=", 21) == 0) {
		bool enabled = atoi(action + 21) != 0;
		pthread_mutex_unlock(&action_lock);
		xsystem35_set_overflow_guard(enabled);
		return;
	}
	if (strncmp(action, "sys35_ai_enabled=", 17) == 0) {
		bool enabled = atoi(action + 17) != 0;
		pthread_mutex_unlock(&action_lock);
		xsystem35_set_ai_enabled(enabled, false);
		return;
	}
	if (strncmp(action, "sys35_text_capture=", 19) == 0) {
		bool enabled = atoi(action + 19) != 0;
		pthread_mutex_unlock(&action_lock);
		xsystem35_set_text_capture_enabled(enabled);
		return;
	}
#endif
	if (pending_action_count < MAX_PENDING_ACTIONS) {
		snprintf(pending_actions[pending_action_count], sizeof(pending_actions[0]), "%s", action);
		pending_action_count++;
	}
	pthread_mutex_unlock(&action_lock);
	atomic_store_explicit(&has_active_work, true, memory_order_seq_cst);
	gfx_android_wake_idle();
}

bool escalayer_modifier_available(void)
{
	pthread_mutex_lock(&esc_cache_lock);
	refresh_escalayer_cache_locked();
	bool avail = esc_cache.game != S35_GAME_NONE;
	pthread_mutex_unlock(&esc_cache_lock);
	return avail;
}

S35_MOD_EXPORT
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
	if (!atomic_load_explicit(&owner_recorded, memory_order_acquire)) {
		pthread_mutex_lock(&live_state_lock);
		owner_thread = pthread_self();
		owner_thread_valid = true;
		session_active = true;
		atomic_store_explicit(&session_state, 1, memory_order_release);
		pthread_mutex_unlock(&live_state_lock);
		atomic_store_explicit(&owner_recorded, true, memory_order_release);
	}
	if (!atomic_load_explicit(&has_active_work, memory_order_acquire))
		return;

	atomic_store_explicit(&has_active_work, false, memory_order_seq_cst);

	char actions[MAX_PENDING_ACTIONS][sizeof(pending_actions[0])];
	pthread_mutex_lock(&action_lock);
	if (pending_quit) {
		pending_quit = false;
		pending_restart = false;
		pending_action_count = 0;
		pthread_mutex_unlock(&action_lock);
		nact_quit(false);
		return;
	}
	if (pending_restart) {
		pending_restart = false;
		pending_quit = false;
		pending_action_count = 0;
		pthread_mutex_unlock(&action_lock);
		nact_quit(true);
		return;
	}
	int count = pending_action_count;
	if (count > 0)
		memcpy(actions, pending_actions, count * sizeof(actions[0]));
	pending_action_count = 0;
	int locks = esc_live_locks;
	bool locks_changed = (locks != last_applied_locks);
	last_applied_locks = locks;
	pthread_mutex_unlock(&action_lock);

	for (int i = 0; i < count; i++)
		apply_single_action_sdl_thread(actions[i]);
	apply_escalayer_locks_sdl_thread(locks);

	pthread_mutex_lock(&live_state_lock);
	uint32_t req_seq = live_state_req_seq;
	uint32_t built_seq = live_state_built_seq;
	bool is_published = published;
	pthread_mutex_unlock(&live_state_lock);

	if (count > 0 || locks_changed || req_seq != built_seq || !is_published) {
		update_live_state_sdl_thread(locks, req_seq, count > 0 || locks_changed);
	}

	if (locks != 0) {
		atomic_store_explicit(&has_active_work, true, memory_order_release);
	}
}

void escalayer_modifier_reset(bool active)
{
	if (!active) {
		/* Mark session inactive BEFORE resetting cache so concurrent UI readers cannot
		 * re-enter refresh_escalayer_cache_locked() against a tearing-down nact. */
		atomic_store_explicit(&session_state, -1, memory_order_release);
	}

	pthread_mutex_lock(&esc_cache_lock);
	reset_cache_indices_locked();
	s_none_state_published = false;
	pthread_mutex_unlock(&esc_cache_lock);

	pthread_mutex_lock(&action_lock);
	pending_action_count = 0;
	pending_restart = false;
	pending_quit = false;
	int initial_locks = 0;
	if (active) {
		const char *env_locks = SDL_getenv("XSYSTEM35_MODIFIER_LOCKS");
		if (env_locks && env_locks[0])
			initial_locks = atoi(env_locks);
	}
	esc_live_locks = initial_locks;
	last_applied_locks = -1;
	pthread_mutex_unlock(&action_lock);

	char *old = NULL;
	char *init_json = active ? strdup("{\"game\":\"system3\"}") : NULL;
	pthread_mutex_lock(&live_state_lock);
	old = live_state_json;
	live_state_json = init_json;
	published = false;
	live_state_req_seq = 0;
	live_state_built_seq = 0;
	live_state_session_gen++;
	session_active = active;
	if (active) {
		owner_thread = pthread_self();
		owner_thread_valid = true;
		atomic_store_explicit(&session_state, 1, memory_order_release);
	} else {
		owner_thread_valid = false;
		atomic_store_explicit(&session_state, -1, memory_order_release);
	}
	pthread_cond_broadcast(&live_state_cond);
	pthread_mutex_unlock(&live_state_lock);
	free(old);

	atomic_store_explicit(&owner_recorded, false, memory_order_release);
	atomic_store_explicit(&has_active_work, active, memory_order_seq_cst);
}
