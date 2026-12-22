#include "system3_modifier.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <SDL.h>

#include "ags.h"
#include "nact.h"

#ifdef __ANDROID__
#include <jni.h>
#endif
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

extern "C" {
// iOS links every engine object with -all_load. Weak stubs hide the exported implementations.
#if (defined(__ELF__) || defined(__APPLE__)) && (defined(__GNUC__) || defined(__clang__)) && !defined(ALICEHUB_IOS) && !defined(__EMSCRIPTEN__)
__attribute__((weak)) void alicehub_sys3_wake_idle(void) {}
__attribute__((weak)) void alicehub_s3_set_ai_enabled(bool enabled, bool prefetch) { (void)enabled; (void)prefetch; }
__attribute__((weak)) void alicehub_s3_set_text_capture_enabled(bool enabled) { (void)enabled; }
#else
void alicehub_sys3_wake_idle(void);
#if defined(ALICEHUB_WINDOWS) || defined(__EMSCRIPTEN__) || defined(ALICEHUB_IOS)
void alicehub_s3_set_ai_enabled(bool enabled, bool prefetch);
void alicehub_s3_set_text_capture_enabled(bool enabled);
#endif
#endif
}

namespace {

enum Sys3ModGame {
	SYS3_MOD_NONE = 0,
	SYS3_MOD_RANCE41 = 1,
	SYS3_MOD_RANCE42 = 2,
	SYS3_MOD_GAKUEN_KING = 3,
	SYS3_MOD_COUNT = 4,
};

constexpr size_t kMaxPendingActions = 32;

struct AllyVars {
	int active;
	int life;
	int max_life;
	int hp;
	int max_hp;
	int hit;
	int eva;
	int atk;
	int spirit;
};

// Rance 4.1 (GameId::RANCE41): 4 allies (Rance, Kotori, Feliss, Athena2).
constexpr AllyVars kR41Allies[4] = {
	{316, 317, 318, 320, 321, 322, 323, 324, 125},
	{329, 330, 331, 332, 333, 334, 335, 336, 127},
	{341, 343, 344, 345, 346, 347, 348, 349, 442},
	{354, 355, 356, 358, 359, 360, 361, 362, 124},
};
constexpr int kR41EnemyBases[4] = {172, 208, 244, 280};
constexpr int kR41BattlePage = 6; // 0-based scenario page (p6)

// Rance 4.2 (GameId::RANCE42): 4 allies at stride 13 from 244 (Rance, Kotori, Kisara, Athena2).
constexpr AllyVars kR42Allies[4] = {
	{244, 245, 246, 248, 249, 250, 251, 252, 328},
	{257, 258, 259, 261, 262, 263, 264, 265, 330},
	{270, 271, 272, 274, 275, 276, 277, 278, 329},
	{283, 284, 285, 287, 288, 289, 290, 291, 327},
};
constexpr int kR42EnemyBases[4] = {100, 136, 172, 208};
constexpr int kR42BattlePage = 7; // 0-based scenario page (p7)

std::mutex g_mod_mutex;
std::condition_variable g_screenshot_cv;
std::condition_variable g_live_state_cv;
Sys3ModGame g_active_game = SYS3_MOD_NONE;
NACT *g_active_nact = nullptr;
std::thread::id g_owner_thread{};
bool g_session_active = false;
int g_game_locks[SYS3_MOD_COUNT] = {};
bool g_pre_init_locks_set[SYS3_MOD_COUNT] = {};
bool g_preserve_locks_on_restart = false;
int g_last_applied_locks = -1;
std::vector<std::string> g_pending_actions;
bool g_pending_restart = false;
bool g_pending_quit = false;
bool g_screenshot_pending = false;
bool g_screenshot_busy = false;
uint64_t g_screenshot_next_req_id = 0;
uint64_t g_screenshot_active_req_id = 0;
bool g_screenshot_abandoned = false;
bool g_screenshot_done = false;
bool g_screenshot_ok = false;
std::string g_screenshot_path;
std::string g_live_state_json = "{}";
bool g_live_state_published = false;
uint32_t g_live_state_req_seq = 0;
uint32_t g_live_state_built_seq = 0;
uint32_t g_live_state_session_gen = 0;
std::atomic<bool> g_has_active_work{false};

void update_active_work_flag_locked()
{
	if (!g_session_active) {
		g_has_active_work.store(false, std::memory_order_release);
		return;
	}
	const int cur_locks = (g_active_game != SYS3_MOD_NONE) ? g_game_locks[g_active_game] : 0;
	const bool locks_dirty = (g_active_game != SYS3_MOD_NONE) && (cur_locks != g_last_applied_locks);
	const bool work = g_pending_restart || g_pending_quit || g_screenshot_pending || !g_pending_actions.empty() ||
	                  cur_locks != 0 || locks_dirty || !g_live_state_published ||
	                  (g_live_state_req_seq != g_live_state_built_seq);
	g_has_active_work.store(work, std::memory_order_release);
}

inline uint16_t clamp_u16(int v)
{
	if (v < 0)
		return 0;
	if (v > 65535)
		return 65535;
	return static_cast<uint16_t>(v);
}

inline uint16_t safe_get_var(const NACT *nact, int idx)
{
	if (!nact || idx < 0 || idx >= MAX_VAR)
		return 0;
	return nact->get_var(idx);
}

inline void safe_set_var(NACT *nact, int idx, uint16_t val)
{
	if (!nact || idx < 0 || idx >= MAX_VAR)
		return;
	nact->set_var(idx, val);
}

bool parse_int_arg(const char *s, int *out)
{
	if (!s || !s[0] || !out)
		return false;
	char *end = nullptr;
	long val = std::strtol(s, &end, 10);
	if (end == s)
		return false;
	if (val > 65535L)
		val = 65535L;
	if (val < -65535L)
		val = -65535L;
	*out = static_cast<int>(val);
	return true;
}

Sys3ModGame detect_game(const NACT *nact)
{
	if (!nact)
		return SYS3_MOD_NONE;
	if (nact->game_id.is(GameId::RANCE41))
		return SYS3_MOD_RANCE41;
	if (nact->game_id.is(GameId::RANCE42))
		return SYS3_MOD_RANCE42;
	if (nact->game_id.is(GameId::GAKUEN_KING))
		return SYS3_MOD_GAKUEN_KING;
	return SYS3_MOD_NONE;
}

Sys3ModGame parse_game_id(const char *game_id)
{
	if (!game_id || !game_id[0])
		return SYS3_MOD_NONE;
	if (std::strcmp(game_id, "rance41") == 0 || std::strcmp(game_id, "rance41_eng") == 0)
		return SYS3_MOD_RANCE41;
	if (std::strcmp(game_id, "rance42") == 0 || std::strcmp(game_id, "rance42_eng") == 0)
		return SYS3_MOD_RANCE42;
	if (std::strcmp(game_id, "gakuenking") == 0 || std::strcmp(game_id, "gakuen_king") == 0)
		return SYS3_MOD_GAKUEN_KING;
	return SYS3_MOD_NONE;
}

const char *game_id_str(Sys3ModGame game)
{
	switch (game) {
	case SYS3_MOD_RANCE41:     return "rance41";
	case SYS3_MOD_RANCE42:     return "rance42";
	case SYS3_MOD_GAKUEN_KING: return "gakuenking";
	default:                   return "";
	}
}

Sys3ModGame resolve_target_game_locked(const char *game_id)
{
	if (!game_id || !game_id[0])
		return g_active_game;
	return parse_game_id(game_id);
}

// --- Rance 4.1 & 4.2 shared party/enemy helpers ---

void r4x_heal_party(NACT *nact, const AllyVars (&allies)[4])
{
	for (const AllyVars &a : allies) {
		uint16_t active = safe_get_var(nact, a.active);
		uint16_t max_hp = safe_get_var(nact, a.max_hp);
		if (active != 0 && max_hp > 0) {
			if (safe_get_var(nact, a.hp) < max_hp)
				safe_set_var(nact, a.hp, max_hp);
			uint16_t max_life = safe_get_var(nact, a.max_life);
			if (max_life > 0 && safe_get_var(nact, a.life) < max_life)
				safe_set_var(nact, a.life, max_life);
			if (safe_get_var(nact, a.spirit) < 99)
				safe_set_var(nact, a.spirit, 99);
		}
	}
}

void r4x_stats_boost(NACT *nact, const AllyVars (&allies)[4])
{
	for (const AllyVars &a : allies) {
		if (safe_get_var(nact, a.active) != 0 && safe_get_var(nact, a.max_hp) > 0) {
			uint16_t max_life = safe_get_var(nact, a.max_life);
			if (max_life < 99) {
				max_life = 99;
				safe_set_var(nact, a.max_life, max_life);
			}
			if (safe_get_var(nact, a.life) < max_life)
				safe_set_var(nact, a.life, max_life);

			uint16_t max_hp = safe_get_var(nact, a.max_hp);
			if (max_hp < 999) {
				max_hp = 999;
				safe_set_var(nact, a.max_hp, max_hp);
			}
			if (safe_get_var(nact, a.hp) < max_hp)
				safe_set_var(nact, a.hp, max_hp);

			if (safe_get_var(nact, a.hit) < 99)
				safe_set_var(nact, a.hit, 99);
			if (safe_get_var(nact, a.eva) < 99)
				safe_set_var(nact, a.eva, 99);
			if (safe_get_var(nact, a.atk) < 200)
				safe_set_var(nact, a.atk, 200);
			if (safe_get_var(nact, a.spirit) < 99)
				safe_set_var(nact, a.spirit, 99);
		}
	}
}

void r4x_enemy_onehit(NACT *nact, int battle_page, const int (&enemy_bases)[4])
{
	if (nact->get_scenario_page() != battle_page)
		return;
	for (int base : enemy_bases) {
		if (safe_get_var(nact, base) > 0) {
			if (safe_get_var(nact, base + 1) > 1)
				safe_set_var(nact, base + 1, 1);
			if (safe_get_var(nact, base + 3) > 1)
				safe_set_var(nact, base + 3, 1);
		}
	}
}

// --- Gakuen KING helpers ---

bool gk_in_game(const NACT *nact)
{
	return safe_get_var(nact, 60) > 0 ||
	       safe_get_var(nact, 61) > 0 ||
	       safe_get_var(nact, 71) > 0;
}

void gk_troops_fill(NACT *nact)
{
	uint16_t full_troops = safe_get_var(nact, 60);
	if (full_troops > 0 && safe_get_var(nact, 59) < full_troops)
		safe_set_var(nact, 59, full_troops);
	uint16_t max_special = safe_get_var(nact, 66);
	if (max_special > 0 && safe_get_var(nact, 65) < max_special)
		safe_set_var(nact, 65, max_special);
}

void gk_enemy_onehit(NACT *nact)
{
	uint16_t enemy_full = safe_get_var(nact, 73);
	uint16_t enemy_cur = safe_get_var(nact, 72);
	if (enemy_full > 0 && enemy_cur > 1 && enemy_cur <= enemy_full)
		safe_set_var(nact, 72, 1);
}

void gk_stats_boost(NACT *nact)
{
	uint16_t troop_limit = safe_get_var(nact, 61);
	if (troop_limit < 9999) {
		troop_limit = 9999;
		safe_set_var(nact, 61, troop_limit);
	}
	uint16_t full_troops = safe_get_var(nact, 60);
	if (full_troops < troop_limit) {
		full_troops = troop_limit;
		safe_set_var(nact, 60, full_troops);
	}
	if (safe_get_var(nact, 59) < full_troops)
		safe_set_var(nact, 59, full_troops);

	if (safe_get_var(nact, 63) < 99)
		safe_set_var(nact, 63, 99);
	if (safe_get_var(nact, 64) < 99)
		safe_set_var(nact, 64, 99);
	for (int idx = 67; idx <= 70; ++idx) {
		if (safe_get_var(nact, idx) < 99)
			safe_set_var(nact, idx, 99);
	}
	if (safe_get_var(nact, 58) < 999)
		safe_set_var(nact, 58, 999);
	uint16_t max_sp = safe_get_var(nact, 66);
	if (max_sp < 100) {
		max_sp = 100;
		safe_set_var(nact, 66, max_sp);
	}
	if (safe_get_var(nact, 65) < max_sp)
		safe_set_var(nact, 65, max_sp);
}

// --- Action & lock application on SDL game thread ---

void apply_single_action(NACT *nact, Sys3ModGame game, const std::string &spec)
{
	if (!nact || spec.empty())
		return;
	const char *s = spec.c_str();

	if (game == SYS3_MOD_RANCE41) {
		if (std::strcmp(s, "r41_heal") == 0) {
			r4x_heal_party(nact, kR41Allies);
		} else if (std::strcmp(s, "r41_enemy_onehit") == 0) {
			r4x_enemy_onehit(nact, kR41BattlePage, kR41EnemyBases);
		} else if (std::strcmp(s, "r41_items_max") == 0) {
			safe_set_var(nact, 100, 99);
			safe_set_var(nact, 101, 99);
			safe_set_var(nact, 114, 99);
		} else if (std::strcmp(s, "r41_exp_max") == 0) {
			if (safe_get_var(nact, 316) != 0 && safe_get_var(nact, 319) < 100)
				safe_set_var(nact, 319, 100);
		} else if (std::strcmp(s, "r41_stats_boost") == 0) {
			r4x_stats_boost(nact, kR41Allies);
		}
		return;
	}

	if (game == SYS3_MOD_RANCE42) {
		if (std::strcmp(s, "r42_heal") == 0) {
			r4x_heal_party(nact, kR42Allies);
		} else if (std::strcmp(s, "r42_enemy_onehit") == 0) {
			r4x_enemy_onehit(nact, kR42BattlePage, kR42EnemyBases);
		} else if (std::strcmp(s, "r42_items_max") == 0) {
			safe_set_var(nact, 410, 99);
			safe_set_var(nact, 411, 99);
			safe_set_var(nact, 426, 99);
			safe_set_var(nact, 88, 99);
		} else if (std::strcmp(s, "r42_exp_max") == 0) {
			if (safe_get_var(nact, 244) != 0 && safe_get_var(nact, 247) < 100)
				safe_set_var(nact, 247, 100);
			if (safe_get_var(nact, 257) != 0 && safe_get_var(nact, 260) < 100)
				safe_set_var(nact, 260, 100);
			if (safe_get_var(nact, 270) != 0 && safe_get_var(nact, 273) < 100)
				safe_set_var(nact, 273, 100);
		} else if (std::strcmp(s, "r42_stats_boost") == 0) {
			r4x_stats_boost(nact, kR42Allies);
		}
		return;
	}

	if (game == SYS3_MOD_GAKUEN_KING) {
		if (std::strncmp(s, "gk_money_add=", 13) == 0) {
			int delta = 0;
			if (parse_int_arg(s + 13, &delta))
				safe_set_var(nact, 71, clamp_u16(static_cast<int>(safe_get_var(nact, 71)) + delta));
		} else if (std::strcmp(s, "gk_money_max") == 0) {
			safe_set_var(nact, 71, 60000);
		} else if (std::strcmp(s, "gk_troops_fill") == 0) {
			gk_troops_fill(nact);
		} else if (std::strncmp(s, "gk_reserve_add=", 15) == 0) {
			int delta = 0;
			if (parse_int_arg(s + 15, &delta))
				safe_set_var(nact, 62, clamp_u16(static_cast<int>(safe_get_var(nact, 62)) + delta));
		} else if (std::strcmp(s, "gk_enemy_onehit") == 0) {
			gk_enemy_onehit(nact);
		} else if (std::strcmp(s, "gk_items_max") == 0) {
			safe_set_var(nact, 509, 99);
			safe_set_var(nact, 512, 99);
			safe_set_var(nact, 460, 99);
			safe_set_var(nact, 513, 99);
			safe_set_var(nact, 511, 99);
			safe_set_var(nact, 514, 99);
			safe_set_var(nact, 510, 99);
		} else if (std::strcmp(s, "gk_stats_boost") == 0) {
			gk_stats_boost(nact);
		}
		return;
	}
}

void apply_live_locks(NACT *nact, Sys3ModGame game, int locks)
{
	if (!nact || locks == 0)
		return;

	if (game == SYS3_MOD_RANCE41) {
		if (locks & (1 << 0))
			r4x_heal_party(nact, kR41Allies);
		if (locks & (1 << 1))
			r4x_enemy_onehit(nact, kR41BattlePage, kR41EnemyBases);
	} else if (game == SYS3_MOD_RANCE42) {
		if (locks & (1 << 0))
			r4x_heal_party(nact, kR42Allies);
		if (locks & (1 << 1))
			r4x_enemy_onehit(nact, kR42BattlePage, kR42EnemyBases);
	} else if (game == SYS3_MOD_GAKUEN_KING) {
		if (locks & (1 << 0))
			gk_troops_fill(nact);
		if (locks & (1 << 1))
			gk_enemy_onehit(nact);
		if ((locks & (1 << 2)) && gk_in_game(nact) && safe_get_var(nact, 71) < 50000)
			safe_set_var(nact, 71, 50000);
	}
}

std::string build_live_state_json(const NACT *nact, Sys3ModGame game, int locks)
{
	if (!nact)
		return "{}";

	char buf[512];
	if (game == SYS3_MOD_RANCE41) {
		const bool in_game = safe_get_var(nact, 321) > 0;
		std::snprintf(
			buf, sizeof(buf),
			"{\"game\":\"rance41\",\"ready\":true,\"inGame\":%s,\"locks\":%d,"
			"\"hp\":%u,\"hpMax\":%u,\"life\":%u,\"lifeMax\":%u,\"spirit\":%u}",
			in_game ? "true" : "false",
			locks,
			static_cast<unsigned>(safe_get_var(nact, 320)),
			static_cast<unsigned>(safe_get_var(nact, 321)),
			static_cast<unsigned>(safe_get_var(nact, 317)),
			static_cast<unsigned>(safe_get_var(nact, 318)),
			static_cast<unsigned>(safe_get_var(nact, 125)));
		return std::string(buf);
	}

	if (game == SYS3_MOD_RANCE42) {
		const bool in_game = safe_get_var(nact, 249) > 0;
		std::snprintf(
			buf, sizeof(buf),
			"{\"game\":\"rance42\",\"ready\":true,\"inGame\":%s,\"locks\":%d,"
			"\"hp\":%u,\"hpMax\":%u,\"life\":%u,\"lifeMax\":%u,\"medals\":%u}",
			in_game ? "true" : "false",
			locks,
			static_cast<unsigned>(safe_get_var(nact, 248)),
			static_cast<unsigned>(safe_get_var(nact, 249)),
			static_cast<unsigned>(safe_get_var(nact, 245)),
			static_cast<unsigned>(safe_get_var(nact, 246)),
			static_cast<unsigned>(safe_get_var(nact, 88)));
		return std::string(buf);
	}

	if (game == SYS3_MOD_GAKUEN_KING) {
		const bool in_game = gk_in_game(nact);
		uint16_t enemy_cur = safe_get_var(nact, 72);
		uint16_t enemy_full = safe_get_var(nact, 73);
		uint16_t enemy_troops = (enemy_full > 0 && enemy_cur <= enemy_full) ? enemy_cur : 0;
		std::snprintf(
			buf, sizeof(buf),
			"{\"game\":\"gakuenking\",\"ready\":true,\"inGame\":%s,\"locks\":%d,"
			"\"money\":%u,\"troops\":%u,\"troopsMax\":%u,\"reserve\":%u,"
			"\"loyalty\":%u,\"enemyTroops\":%u}",
			in_game ? "true" : "false",
			locks,
			static_cast<unsigned>(safe_get_var(nact, 71)),
			static_cast<unsigned>(safe_get_var(nact, 59)),
			static_cast<unsigned>(safe_get_var(nact, 60)),
			static_cast<unsigned>(safe_get_var(nact, 62)),
			static_cast<unsigned>(safe_get_var(nact, 58)),
			static_cast<unsigned>(enemy_troops));
		return std::string(buf);
	}

	return "{\"game\":\"system3\",\"ready\":true,\"inGame\":false,\"locks\":0}";
}

} // namespace

void system3_modifier_reset(NACT *nact)
{
	const Sys3ModGame next_game = detect_game(nact);
	int initial_locks = 0;

	{
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		g_pending_actions.clear();
		g_pending_restart = false;
		g_pending_quit = false;
		g_last_applied_locks = -1;
		g_live_state_published = false;
		g_live_state_req_seq = 0;
		g_live_state_built_seq = 0;
		g_live_state_session_gen++;

		if (!nact) {
			const Sys3ModGame prev_game = g_active_game;
			g_active_game = SYS3_MOD_NONE;
			g_active_nact = nullptr;
			g_owner_thread = std::thread::id{};
			g_session_active = false;
			if (g_screenshot_pending || (g_screenshot_busy && !g_screenshot_done)) {
				g_screenshot_pending = false;
				if (g_screenshot_abandoned) {
					g_screenshot_abandoned = false;
					g_screenshot_busy = false;
				} else {
					g_screenshot_ok = false;
					g_screenshot_done = true;
				}
				g_screenshot_cv.notify_all();
			}
			if (!g_preserve_locks_on_restart) {
				for (int i = 0; i < SYS3_MOD_COUNT; ++i) {
					g_game_locks[i] = 0;
					g_pre_init_locks_set[i] = false;
				}
			} else {
				const int saved_mask = (prev_game != SYS3_MOD_NONE) ? g_game_locks[prev_game] : 0;
				for (int i = 0; i < SYS3_MOD_COUNT; ++i) {
					g_game_locks[i] = 0;
					g_pre_init_locks_set[i] = false;
				}
				if (prev_game != SYS3_MOD_NONE) {
					g_game_locks[prev_game] = saved_mask;
					g_pre_init_locks_set[prev_game] = true;
				}
				g_preserve_locks_on_restart = false;
			}
			g_live_state_json = "{}";
			update_active_work_flag_locked();
			g_live_state_cv.notify_all();
			return;
		}

		const char *env_locks = SDL_getenv("ALICEHUB_SYS3_MODIFIER_LOCKS");
		if (!env_locks || !env_locks[0])
			env_locks = SDL_getenv("XSYSTEM35_MODIFIER_LOCKS");
		const bool has_env_locks = (env_locks != nullptr && env_locks[0] != '\0');
		const bool preserve_pre_init =
			!g_session_active &&
			next_game != SYS3_MOD_NONE && g_pre_init_locks_set[next_game];
		const int preserved_mask = preserve_pre_init ? g_game_locks[next_game] : 0;

		for (int i = 0; i < SYS3_MOD_COUNT; ++i) {
			g_game_locks[i] = 0;
			g_pre_init_locks_set[i] = false;
		}
		g_active_game = next_game;
		g_active_nact = nact;
		g_owner_thread = std::this_thread::get_id();
		g_session_active = true;

		if (next_game != SYS3_MOD_NONE) {
			if (preserve_pre_init)
				initial_locks = preserved_mask;
			else if (has_env_locks)
				initial_locks = std::atoi(env_locks);
			g_game_locks[next_game] = initial_locks;
		}
		update_active_work_flag_locked();
	}

	std::string json = build_live_state_json(nact, next_game, initial_locks);
	{
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		g_live_state_json = std::move(json);
		g_live_state_published = true;
		if (initial_locks == 0)
			g_last_applied_locks = 0;
		update_active_work_flag_locked();
		g_live_state_cv.notify_all();
	}
}

void system3_modifier_tick(NACT *nact)
{
	if (!nact)
		return;

	if (!g_has_active_work.load(std::memory_order_acquire))
		return;

	std::vector<std::string> actions;
	Sys3ModGame game = SYS3_MOD_NONE;
	int locks = 0;
	bool locks_changed = false;
	bool already_published = false;
	uint32_t req_seq = 0;
	uint32_t built_seq = 0;

	bool restart_now = false;
	bool quit_now = false;
	bool capture_now = false;
	uint64_t capture_req_id = 0;
	std::string capture_path;
	{
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		if (g_owner_thread == std::thread::id{})
			g_owner_thread = std::this_thread::get_id();
		if (g_screenshot_pending) {
			g_screenshot_pending = false;
			capture_now = true;
			capture_req_id = g_screenshot_active_req_id;
			capture_path = g_screenshot_path;
			update_active_work_flag_locked();
		}
		if (g_pending_quit) {
			g_pending_quit = false;
			g_pending_restart = false;
			g_pending_actions.clear();
			quit_now = true;
			update_active_work_flag_locked();
		} else if (g_pending_restart) {
			g_pending_restart = false;
			g_preserve_locks_on_restart = true;
			g_pending_actions.clear();
			restart_now = true;
			update_active_work_flag_locked();
		} else {
			game = g_active_game;
			if (!g_pending_actions.empty())
				actions.swap(g_pending_actions);
			locks = (game != SYS3_MOD_NONE) ? g_game_locks[game] : 0;
			locks_changed = (locks != g_last_applied_locks);
			g_last_applied_locks = locks;
			already_published = g_live_state_published;
			req_seq = g_live_state_req_seq;
			built_seq = g_live_state_built_seq;
			update_active_work_flag_locked();
		}
	}
	if (capture_now) {
		bool ok = (nact->ags != nullptr) && nact->ags->save_screenshot(capture_path.c_str());
		{
			std::lock_guard<std::mutex> lock(g_mod_mutex);
			if (g_screenshot_active_req_id == capture_req_id) {
				if (g_screenshot_abandoned) {
					g_screenshot_abandoned = false;
					g_screenshot_busy = false;
				} else {
					g_screenshot_ok = ok;
					g_screenshot_done = true;
				}
			}
		}
		g_screenshot_cv.notify_all();
	}
	if (quit_now) {
		nact->quit(0);
		return;
	}
	if (restart_now) {
		nact->quit(NACT_RESTART);
		return;
	}

	if (game == SYS3_MOD_NONE) {
		if (!already_published || req_seq != built_seq) {
			std::string json = build_live_state_json(nact, SYS3_MOD_NONE, 0);
			std::lock_guard<std::mutex> lock(g_mod_mutex);
			g_live_state_json = std::move(json);
			g_live_state_published = true;
			if (static_cast<int32_t>(req_seq - g_live_state_built_seq) > 0 || req_seq == g_live_state_req_seq)
				g_live_state_built_seq = req_seq;
			update_active_work_flag_locked();
			g_live_state_cv.notify_all();
		}
		return;
	}

	for (const std::string &spec : actions)
		apply_single_action(nact, game, spec);

	apply_live_locks(nact, game, locks);

	if (!actions.empty() || locks_changed || req_seq != built_seq || !already_published) {
		std::string json = build_live_state_json(nact, game, locks);
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		g_live_state_json = std::move(json);
		g_live_state_published = true;
		if (static_cast<int32_t>(req_seq - g_live_state_built_seq) > 0 || req_seq == g_live_state_req_seq)
			g_live_state_built_seq = req_seq;
		update_active_work_flag_locked();
		g_live_state_cv.notify_all();
	}
}

const char *system3_modifier_current_game()
{
	std::lock_guard<std::mutex> lock(g_mod_mutex);
	return game_id_str(g_active_game);
}

std::string system3_modifier_get_live_state_json()
{
	std::unique_lock<std::mutex> lock(g_mod_mutex);
	if (!g_session_active || !g_active_nact)
		return g_live_state_json.empty() ? std::string("{}") : g_live_state_json;

#ifdef __EMSCRIPTEN__
	if (true) {
#else
	if (g_owner_thread != std::thread::id{} && std::this_thread::get_id() == g_owner_thread) {
#endif
		NACT *nact = g_active_nact;
		const Sys3ModGame game = g_active_game;
		const int locks = (game != SYS3_MOD_NONE) ? g_game_locks[game] : 0;
		const uint32_t target = ++g_live_state_req_seq;
		lock.unlock();

		std::string json = build_live_state_json(nact, game, locks);

		lock.lock();
		if (g_session_active && g_active_nact == nact) {
			g_live_state_json = json;
			g_live_state_published = true;
			if (static_cast<int32_t>(target - g_live_state_built_seq) > 0 || target == g_live_state_req_seq)
				g_live_state_built_seq = target;
			update_active_work_flag_locked();
			g_live_state_cv.notify_all();
		}
		return json.empty() ? std::string("{}") : json;
	}

	const uint32_t gen = g_live_state_session_gen;
	const uint32_t target = ++g_live_state_req_seq;
	update_active_work_flag_locked();
	lock.unlock();

	alicehub_sys3_wake_idle();

	lock.lock();
	g_live_state_cv.wait_for(
		lock, std::chrono::milliseconds(25),
		[&] {
			return !g_session_active ||
			       g_live_state_session_gen != gen ||
			       static_cast<int32_t>(g_live_state_built_seq - target) >= 0;
		});
	return g_live_state_json.empty() ? std::string("{}") : g_live_state_json;
}

void system3_modifier_set_game_locks(const char *game_id, int mask)
{
	{
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		Sys3ModGame target = resolve_target_game_locked(game_id);
		if (target == SYS3_MOD_NONE)
			return;
		g_game_locks[target] = mask;
		if (!g_session_active)
			g_pre_init_locks_set[target] = true;
		update_active_work_flag_locked();
	}
	alicehub_sys3_wake_idle();
}

int system3_modifier_get_game_locks(const char *game_id)
{
	std::lock_guard<std::mutex> lock(g_mod_mutex);
	Sys3ModGame target = resolve_target_game_locked(game_id);
	if (target == SYS3_MOD_NONE)
		return 0;
	return g_game_locks[target];
}

void system3_modifier_apply_action(const char *action_spec)
{
	if (!action_spec || !action_spec[0])
		return;
	{
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		if (std::strcmp(action_spec, "sys3_restart_game") == 0) {
			g_pending_restart = true;
			g_pending_quit = false;
			g_pending_actions.clear();
			update_active_work_flag_locked();
		} else if (std::strcmp(action_spec, "sys3_quit_game") == 0) {
			g_pending_quit = true;
			g_pending_restart = false;
			g_pending_actions.clear();
			update_active_work_flag_locked();
		} else if (std::strncmp(action_spec, "sys3_ai_enabled=", 16) == 0) {
#if !defined(_WIN32) || defined(ALICEHUB_WINDOWS)
			alicehub_s3_set_ai_enabled(std::atoi(action_spec + 16) != 0, false);
#endif
			return;
		} else if (std::strncmp(action_spec, "sys3_text_capture=", 18) == 0) {
#if !defined(_WIN32) || defined(ALICEHUB_WINDOWS)
			alicehub_s3_set_text_capture_enabled(std::atoi(action_spec + 18) != 0);
#endif
			return;
		} else {
			if (g_pending_actions.size() < kMaxPendingActions)
				g_pending_actions.emplace_back(action_spec);
			update_active_work_flag_locked();
		}
	}
	alicehub_sys3_wake_idle();
}

void system3_modifier_request_restart()
{
	{
		std::lock_guard<std::mutex> lock(g_mod_mutex);
		g_pending_restart = true;
		g_pending_quit = false;
		g_pending_actions.clear();
		update_active_work_flag_locked();
	}
	alicehub_sys3_wake_idle();
}

bool system3_modifier_save_screenshot(const char *path)
{
	if (!path || !path[0])
		return false;
	std::unique_lock<std::mutex> lock(g_mod_mutex);
	if (!g_session_active || !g_active_nact)
		return false;
#ifdef __EMSCRIPTEN__
	if (true) {
#else
	if (g_owner_thread != std::thread::id{} && std::this_thread::get_id() == g_owner_thread) {
#endif
		NACT *nact = g_active_nact;
		lock.unlock();
		return (nact->ags != nullptr) && nact->ags->save_screenshot(path);
	}
	if (g_screenshot_busy)
		return false;
	const uint64_t my_req_id = ++g_screenshot_next_req_id;
	g_screenshot_busy = true;
	g_screenshot_active_req_id = my_req_id;
	g_screenshot_abandoned = false;
	g_screenshot_done = false;
	g_screenshot_ok = false;
	g_screenshot_path.assign(path);
	g_screenshot_pending = true;
	update_active_work_flag_locked();
	lock.unlock();

	alicehub_sys3_wake_idle();

	lock.lock();
	const auto is_done = [&] {
		return g_screenshot_done && g_screenshot_active_req_id == my_req_id;
	};
	const bool finished = g_screenshot_cv.wait_for(
		lock, std::chrono::seconds(5), is_done);
	if (!finished) {
		if (g_screenshot_pending) {
			g_screenshot_pending = false;
			g_screenshot_busy = false;
			update_active_work_flag_locked();
			return false;
		}
		g_screenshot_cv.wait_for(
			lock, std::chrono::seconds(5), is_done);
	}
	if (!is_done()) {
		// Game thread is still executing this capture; hand release ownership to it.
		if (g_screenshot_active_req_id == my_req_id)
			g_screenshot_abandoned = true;
		return false;
	}
	const bool ok = g_screenshot_ok;
	g_screenshot_busy = false;
	return ok;
}

#ifdef __ANDROID__

extern void ags_mark_textures_lost();

namespace {

bool jstring_to_std_string(JNIEnv *env, jstring jstr, std::string &out)
{
	if (!env || !jstr)
		return false;
	const char *chars = env->GetStringUTFChars(jstr, nullptr);
	if (!chars) {
		if (env->ExceptionCheck())
			env->ExceptionClear();
		return false;
	}
	out.assign(chars);
	env->ReleaseStringUTFChars(jstr, chars);
	return true;
}

} // namespace

extern "C" {

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetCurrentGame(
	JNIEnv *env, jclass clazz)
{
	(void)clazz;
	const char *gid = system3_modifier_current_game();
	return env->NewStringUTF(gid ? gid : "");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetLiveStateJson(
	JNIEnv *env, jclass clazz)
{
	(void)clazz;
	std::string json = system3_modifier_get_live_state_json();
	return env->NewStringUTF(json.c_str());
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetGameLiveLocks(
	JNIEnv *env, jclass clazz, jstring jgameId, jint mask)
{
	(void)clazz;
	std::string gid;
	const char *gid_cstr = jstring_to_std_string(env, jgameId, gid) ? gid.c_str() : "";
	system3_modifier_set_game_locks(gid_cstr, static_cast<int>(mask));
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetGameLiveLocks(
	JNIEnv *env, jclass clazz, jstring jgameId)
{
	(void)clazz;
	std::string gid;
	const char *gid_cstr = jstring_to_std_string(env, jgameId, gid) ? gid.c_str() : "";
	return static_cast<jint>(system3_modifier_get_game_locks(gid_cstr));
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeApplyLiveAction(
	JNIEnv *env, jclass clazz, jstring jactionSpec)
{
	(void)clazz;
	std::string spec;
	if (!jstring_to_std_string(env, jactionSpec, spec))
		return;
	system3_modifier_apply_action(spec.c_str());
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeRestartGame(
	JNIEnv *env, jclass clazz)
{
	(void)env;
	(void)clazz;
	system3_modifier_request_restart();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuitGame(
	JNIEnv *env, jclass clazz)
{
	(void)env;
	(void)clazz;
	system3_modifier_apply_action("sys3_quit_game");
}

// --- Stub JNI exports matching GameModifierBridge so UnsatisfiedLinkError never occurs ---

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetConfigPath(
	JNIEnv *env, jclass clazz, jstring jpath)
{
	(void)env;
	(void)clazz;
	(void)jpath;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env;
	(void)clazz;
	(void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetLiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env;
	(void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetGameSpeed(
	JNIEnv *env, jclass clazz, jint speedPct)
{
	(void)env;
	(void)clazz;
	(void)speedPct;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetGameSpeed(
	JNIEnv *env, jclass clazz)
{
	(void)env;
	(void)clazz;
	return 100;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetCtrlSkip(
	JNIEnv *env, jclass clazz, jboolean enabled)
{
	(void)env;
	(void)clazz;
	(void)enabled;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetCtrlSkip(
	JNIEnv *env, jclass clazz)
{
	(void)env;
	(void)clazz;
	return JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReadLocalSaveSummary(
	JNIEnv *env, jclass clazz, jstring jpath)
{
	(void)clazz;
	(void)jpath;
	return env->NewStringUTF("");
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeWriteLocalSaveMod(
	JNIEnv *env, jclass clazz, jstring jpath, jstring jmodSpec)
{
	(void)env;
	(void)clazz;
	(void)jpath;
	(void)jmodSpec;
	return JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReadGlobalSaveSummary(
	JNIEnv *env, jclass clazz, jstring jglobalPath, jstring jcollectionPath)
{
	(void)clazz;
	(void)jglobalPath;
	(void)jcollectionPath;
	return env->NewStringUTF("");
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeWriteGlobalSaveMod(
	JNIEnv *env, jclass clazz, jstring jglobalPath, jstring jcollectionPath, jstring jmodSpec)
{
	(void)env;
	(void)clazz;
	(void)jglobalPath;
	(void)jcollectionPath;
	(void)jmodSpec;
	return JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetDohnaLiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetDohnaLiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetEvenicleLiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetEvenicleLiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetSrLiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetSrLiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR01LiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR01LiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR02LiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR02LiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR03LiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR03LiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR08LiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR08LiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetR09LiveLocks(
	JNIEnv *env, jclass clazz, jint mask)
{
	(void)env; (void)clazz; (void)mask;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetR09LiveLocks(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 0;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReadStreamerMode(
	JNIEnv *env, jclass clazz, jstring jconfigPath)
{
	(void)env; (void)clazz; (void)jconfigPath;
	return -1;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeWriteStreamerMode(
	JNIEnv *env, jclass clazz, jstring jconfigPath, jboolean enabled)
{
	(void)env; (void)clazz; (void)jconfigPath; (void)enabled;
	return JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetUiScaleGameKey(
	JNIEnv *env, jclass clazz, jstring jgameKey)
{
	(void)env; (void)clazz; (void)jgameKey;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetUiScale(
	JNIEnv *env, jclass clazz, jint fontPct, jint scrollbarPct)
{
	(void)env; (void)clazz; (void)fontPct; (void)scrollbarPct;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	ags_mark_textures_lost();
	alicehub_sys3_wake_idle();
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetFontScale(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 100;
}

JNIEXPORT jint JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetScrollbarScale(
	JNIEnv *env, jclass clazz)
{
	(void)env; (void)clazz;
	return 100;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeExportPcSaveFile(
	JNIEnv *env, jclass clazz, jstring jsrcPath, jstring jdstPath)
{
	(void)env; (void)clazz; (void)jsrcPath; (void)jdstPath;
	return JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeExportPcSaveFileWithAin(
	JNIEnv *env, jclass clazz, jstring jsrcPath, jstring jdstPath, jstring jainPath)
{
	(void)env; (void)clazz; (void)jsrcPath; (void)jdstPath; (void)jainPath;
	return JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSaveFileHasXSystem4OnlyState(
	JNIEnv *env, jclass clazz, jstring jsrcPath)
{
	(void)env; (void)clazz; (void)jsrcPath;
	return JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetAudioMixer(
	JNIEnv *env, jclass clazz, jint masterPct, jint bgmPct, jint sePct, jint voicePct, jint muteMask)
{
	(void)env; (void)clazz; (void)masterPct; (void)bgmPct; (void)sePct; (void)voicePct; (void)muteMask;
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeGetAudioMixerJson(
	JNIEnv *env, jclass clazz)
{
	(void)clazz;
	return env->NewStringUTF("{\"supported\":false}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickSave(
	JNIEnv *env, jclass clazz, jint slot)
{
	(void)clazz; (void)slot;
	return env->NewStringUTF("{\"ok\":false,\"error\":\"unsupported\"}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickLoad(
	JNIEnv *env, jclass clazz, jint slot)
{
	(void)clazz; (void)slot;
	return env->NewStringUTF("{\"ok\":false,\"error\":\"unsupported\"}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickSaveListJson(
	JNIEnv *env, jclass clazz)
{
	(void)clazz;
	return env->NewStringUTF("{\"supported\":false,\"maxSlots\":0,\"slots\":[]}");
}

JNIEXPORT jstring JNICALL
Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeQuickSaveDelete(
	JNIEnv *env, jclass clazz, jint slot)
{
	(void)clazz; (void)slot;
	return env->NewStringUTF("{\"ok\":false,\"error\":\"unsupported\"}");
}

} // extern "C"

#endif // __ANDROID__

#ifdef __EMSCRIPTEN__
extern "C" {

EMSCRIPTEN_KEEPALIVE
void system3_request_restart(void)
{
	system3_modifier_request_restart();
}

EMSCRIPTEN_KEEPALIVE
const char *system3_mod_current_game(void)
{
	return system3_modifier_current_game();
}

EMSCRIPTEN_KEEPALIVE
char *system3_mod_get_live_state_json(void)
{
	std::string json = system3_modifier_get_live_state_json();
	char *out = static_cast<char *>(std::malloc(json.size() + 1));
	if (!out)
		return nullptr;
	std::memcpy(out, json.c_str(), json.size() + 1);
	return out;
}

EMSCRIPTEN_KEEPALIVE
void system3_mod_apply_action(const char *action_spec)
{
	system3_modifier_apply_action(action_spec);
}

EMSCRIPTEN_KEEPALIVE
int system3_mod_get_locks(const char *game_id)
{
	return system3_modifier_get_game_locks(game_id);
}

EMSCRIPTEN_KEEPALIVE
void system3_mod_set_locks(const char *game_id, int mask)
{
	system3_modifier_set_game_locks(game_id, mask);
}

} // extern "C"
#endif // __EMSCRIPTEN__
