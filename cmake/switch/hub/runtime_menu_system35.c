#include "runtime_menu.h"
#include "runtime_menu_engines.h"
#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "escalayer_modifier.h"
#include "gfx.h"
#include "xsystem35_main.h"
#include "volume.h"

static bool ctrl_skip;
static const int speed_steps[] = {50, 75, 100, 125, 150, 200, 300, 400, 500};
static const int font_steps[] = {75, 85, 100, 115, 130, 145, 160};

enum {
    CTRL_SKIP = 0,
    GAME_SPEED = 1,
    FONT_SCALE = 2,
    UPSCALER = 3,
    RESTART_GAME = 4,
    CLOSE_GAME = 5,
    ACT_BASE = 10,
    LOCK_BASE = 30,
    MIXER_MASTER = 60,
    MIXER_MUTE_MASTER = 61,
    MIXER_BGM = 62,
    MIXER_MUTE_BGM = 63,
    MIXER_SE = 64,
    MIXER_MUTE_SE = 65,
    MIXER_VOICE = 66,
    MIXER_MUTE_VOICE = 67,
    MIXER_RESET = 68,
    TYPO_FONT_SCALE = 80,
    TYPO_LETTER_SPACING = 81,
    TYPO_LINE_SPACING = 82,
    TYPO_OVERFLOW_GUARD = 83,
    TYPO_RESET = 84,
    AI_TRANS_ENABLE = 90,
    AI_TRANS_MODE = 91,
    SYS35_MAX_ACTIONS = 8,
    SYS35_MAX_LOCKS = 4
};

typedef struct {
    const char *game;
    const char *action_labels[SYS35_MAX_ACTIONS];
    const char *action_specs[SYS35_MAX_ACTIONS];
    unsigned action_confirm_mask;
    const char *lock_labels[SYS35_MAX_LOCKS];
    unsigned lock_confirm_mask;
} Sys35GameSpec;

static const Sys35GameSpec sys35_specs[] = {
    {"escalayer",
     {"Heal now", "Refill libido", "Refill D2 energy", "Set enemy HP to 1",
      "Boost stats", "Max affection & training", "Unlock gallery", NULL},
     {"esc_heal", "esc_libido_max", "esc_d2_max", "esc_enemy_onehit",
      "esc_stats_boost", "esc_love_max", "esc_unlock_gallery", NULL},
     (1u << 4) | (1u << 5) | (1u << 6),
     {"Lock HP", "Lock libido", "One-hit defeats", "Lock affection"},
     (1u << 3)},
    {"daiakuji",
     {"Gold +10000", "Max gold", "Clear debt", "Boost ally HP",
      "Max loyalty & popularity", "Best security", "Unlock special items", NULL},
     {"da_gold_add=10000", "da_gold_max", "da_debt_zero", "da_hp_boost",
      "da_love_max", "da_security_max", "da_items_unlock", NULL},
     (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 6),
     {"Infinite gold", "Zero debt", "Lock ally HP", "Max loyalty & popularity"},
     (1u << 0) | (1u << 1) | (1u << 3)},
    {"rance5d",
     {"Heal party", "Boost party stats", "Max gold bars & EXP orbs", "Max affection",
      "Max durability", NULL, NULL, NULL},
     {"r5d_heal", "r5d_stats_boost", "r5d_gold_exp", "r5d_love_max",
      "r5d_durability", NULL, NULL, NULL},
     (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4),
     {"Lock party HP", "Infinite dungeon actions", "Infinite durability", "Max gold & EXP orbs"},
     (1u << 2) | (1u << 3)},
    {"tsumamigui",
     {"EXP +500", "Max stamina", "Max technique levels", "Max heroine levels",
      NULL, NULL, NULL, NULL},
     {"tm1_exp_add=500", "tm1_stamina_max", "tm1_tech_max", "tm1_heroine_max",
      NULL, NULL, NULL, NULL},
     (1u << 1) | (1u << 2) | (1u << 3),
     {"Lock stamina", "Lock technique levels", NULL, NULL},
     (1u << 0) | (1u << 1)},
    {"kichikuou",
     {"Gold +10M", "Max gold", "Reset actions", NULL,
      NULL, NULL, NULL, NULL},
     {"kr_gold_add=1000", "kr_gold_max", "kr_reset_actions", NULL,
      NULL, NULL, NULL, NULL},
     (1u << 1),
     {"Infinite gold", "Unlimited actions", NULL, NULL},
     (1u << 0)},
    {"kaerunyo",
     {"Gold +10000", "Max gold", "Max ropes & feathers", NULL,
      NULL, NULL, NULL, NULL},
     {"kn_gold_add=10000", "kn_gold_max", "kn_items_max", NULL,
      NULL, NULL, NULL, NULL},
     (1u << 1) | (1u << 2),
     {"Infinite gold", "Infinite capture ropes", NULL, NULL},
     (1u << 0) | (1u << 1)},
    {"rance04",
     {"Gold +10000", "Max gold", "Full heal HP & SP", "Set enemy HP to 1",
      "Reset party actions", "EXP +5000", "Boost party stats", NULL},
     {"r04_gold_add=10000", "r04_gold_max", "r04_heal", "r04_enemy_onehit",
      "r04_reset_actions", "r04_exp_add=5000", "r04_stats_boost", NULL},
     (1u << 1) | (1u << 5) | (1u << 6),
     {"Lock party HP & SP", "One-hit defeats", "Infinite gold", NULL},
     (1u << 2)},
    {"tsumamigui2",
     {"Refill stamina", "Gold +1000", "Max gold", "Max all stats",
      "Max heroine affection", "Clear penalty & discontent", "Unlock all recalls", NULL},
     {"tm2_stamina_max", "tm2_gold_add=1000", "tm2_gold_max", "tm2_stats_max",
      "tm2_love_max", "tm2_clear_penalty", "tm2_unlock_recall", NULL},
     (1u << 2) | (1u << 3) | (1u << 4) | (1u << 6),
     {"Infinite stamina", "Infinite gold", "Zero penalty & discontent", NULL},
     (1u << 1)},
    {"toushin1",
     {"Gold +10000", "Max gold", "Full heal HP & VT", "Set enemy HP to 1",
      "EXP +5000", "Max consumable items", "Boost stats", NULL},
     {"t1_gold_add=10000", "t1_gold_max", "t1_heal", "t1_enemy_onehit",
      "t1_exp_add=5000", "t1_items_max", "t1_stats_boost", NULL},
     (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6),
     {"Lock HP & VT", "One-hit defeats", "Infinite gold", NULL},
     (1u << 2)},
    {"toushin2",
     {"Gold +10000", "Max gold", "Full heal HP & SP", "Set enemy HP to 1",
      "EXP +5000", "Boost stats", NULL, NULL},
     {"t2_gold_add=10000", "t2_gold_max", "t2_heal", "t2_enemy_onehit",
      "t2_exp_add=5000", "t2_stats_boost", NULL, NULL},
     (1u << 1) | (1u << 4) | (1u << 5),
     {"Lock HP & SP", "One-hit defeats", "Infinite gold", NULL},
     (1u << 2)},
    {"onlyyourecross",
     {"Heal party", "Set enemy HP to 1", "Max timer", "Max Otoko",
      "Boost party stats", "Unlock all skills", "Unlock gallery", NULL},
     {"oyr_heal", "oyr_enemy_onehit", "oyr_timer_max", "oyr_otoko_max",
      "oyr_stats_boost", "oyr_skills_unlock", "oyr_unlock_gallery", NULL},
     (1u << 4) | (1u << 5) | (1u << 6),
     {"Lock party HP", "One-hit defeats", "Freeze timer", "Max Otoko"},
     (1u << 3)},
    {"pastelchime",
     {"Gold +10000", "Max gold", "Credits +100", "Full heal HP/MP/CP",
      "Set enemy HP to 1", "EXP +5000", "Max heroine affection", "Boost party stats"},
     {"pc1_gold_add=10000", "pc1_gold_max", "pc1_credits_add=100", "pc1_heal",
      "pc1_enemy_onehit", "pc1_exp_add=5000", "pc1_love_max", "pc1_stats_boost"},
     (1u << 1) | (1u << 5) | (1u << 6) | (1u << 7),
     {"Lock party HP/MP/CP", "One-hit defeats", "Infinite gold", NULL},
     (1u << 2)},
    {"dalk",
     {"Gold +10000", "Max gold", "DIP +5000", "Heal party",
      "Set enemy HP to 1", "Max potions", "EXP +5000", "Boost party stats"},
     {"dk_gold_add=10000", "dk_gold_max", "dk_dip_add=5000", "dk_heal",
      "dk_enemy_onehit", "dk_potions_max", "dk_exp_add=5000", "dk_stats_boost"},
     (1u << 1) | (1u << 5) | (1u << 6) | (1u << 7),
     {"Lock party HP", "One-hit defeats", "Infinite gold", NULL},
     (1u << 2)},
    {"oudouyuusha",
     {"Gold +10000", "Max gold", "Full heal HP & MP", "Set enemy HP to 1",
      "EXP +5000", "Unlock all skills", "Max items", "Boost stats"},
     {"oy_gold_add=10000", "oy_gold_max", "oy_heal", "oy_enemy_onehit",
      "oy_exp_add=5000", "oy_skills_unlock", "oy_items_max", "oy_stats_boost"},
     (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7),
     {"Lock HP & MP", "One-hit defeats", "Infinite gold", NULL},
     (1u << 2)},
};

typedef struct {
    const char *en;
    const char *zh;
    const char *ja;
} Sys35ModTr;

static const Sys35ModTr sys35_mod_tr_table[] = {
    {"Best security", "治安度最大", "治安最大"},
    {"Boost ally HP", "提升我方 HP", "味方 HP 強化"},
    {"Boost party stats", "强化队伍属性", "パーティ能力強化"},
    {"Boost stats", "强化属性", "能力強化"},
    {"Clear debt", "清除债务", "借金ゼロ"},
    {"Clear penalty & discontent", "清除惩罚与不满", "ペナルティ・不満解消"},
    {"Credits +100", "学分 +100", "単位 +100"},
    {"DIP +5000", "DIP +5000", "DIP +5000"},
    {"EXP +500", "经验值 +500", "経験値 +500"},
    {"EXP +5000", "经验值 +5000", "経験値 +5000"},
    {"Freeze timer", "冻结计时器", "タイマー停止"},
    {"Full heal HP & MP", "全满恢复 HP 与 MP", "HP・MP 全回復"},
    {"Full heal HP & SP", "全满恢复 HP 与 SP", "HP・SP 全回復"},
    {"Full heal HP & VT", "全满恢复 HP 与 VT", "HP・VT 全回復"},
    {"Full heal HP/MP/CP", "全满恢复 HP/MP/CP", "HP/MP/CP 全回復"},
    {"Gold +1000", "金币 +1000", "ゴールド +1000"},
    {"Gold +10000", "金币 +10000", "ゴールド +10000"},
    {"Gold +10M", "金币 +1000 万", "資金 +1000万"},
    {"Heal now", "立即恢复", "今すぐ回復"},
    {"Heal party", "恢复全队", "パーティ回復"},
    {"Infinite capture ropes", "无限捕绳", "捕獲ロープ無限"},
    {"Infinite dungeon actions", "无限迷宫行动", "ダンジョン行動無限"},
    {"Infinite durability", "无限耐久度", "耐久度無限"},
    {"Infinite gold", "无限金币", "ゴールド無限"},
    {"Infinite stamina", "无限体力", "スタミナ無限"},
    {"Lock HP", "锁定 HP", "HP 固定"},
    {"Lock HP & MP", "锁定 HP 与 MP", "HP・MP 固定"},
    {"Lock HP & SP", "锁定 HP 与 SP", "HP・SP 固定"},
    {"Lock HP & VT", "锁定 HP 与 VT", "HP・VT 固定"},
    {"Lock affection", "锁定好感度", "好感度固定"},
    {"Lock ally HP", "锁定我方 HP", "味方 HP 固定"},
    {"Lock libido", "锁定性欲值", "リビドー固定"},
    {"Lock party HP", "锁定队伍 HP", "パーティ HP 固定"},
    {"Lock party HP & SP", "锁定队伍 HP 与 SP", "パーティ HP・SP 固定"},
    {"Lock party HP/MP/CP", "锁定队伍 HP/MP/CP", "パーティ HP/MP/CP 固定"},
    {"Lock stamina", "锁定体力", "スタミナ固定"},
    {"Lock technique levels", "锁定技巧等级", "テクニックレベル固定"},
    {"Max Otoko", "男子气概最大", "オトコ度最大"},
    {"Max affection", "好感度最大", "好感度最大"},
    {"Max affection & training", "好感与调教最大", "好感度・調教最大"},
    {"Max all stats", "全属性最大", "全能力最大"},
    {"Max consumable items", "消耗品最大", "消費アイテム最大"},
    {"Max durability", "耐久度最大", "耐久度最大"},
    {"Max gold", "金币最大", "ゴールド最大"},
    {"Max gold & EXP orbs", "金币与经验珠最大", "金塊・経験玉最大"},
    {"Max gold bars & EXP orbs", "金条与经验珠最大", "金塊・経験玉最大"},
    {"Max heroine affection", "女主好感最大", "ヒロイン好感度最大"},
    {"Max heroine levels", "女主等级最大", "ヒロインレベル最大"},
    {"Max items", "道具最大", "アイテム最大"},
    {"Max loyalty & popularity", "忠诚与人气最大", "忠誠度・人気最大"},
    {"Max potions", "药水最大", "回復薬最大"},
    {"Max ropes & feathers", "捕绳与羽毛最大", "ロープ・羽最大"},
    {"Max stamina", "体力最大", "スタミナ最大"},
    {"Max technique levels", "技巧等级最大", "テクニックレベル最大"},
    {"Max timer", "计时器最大", "タイマー最大"},
    {"One-hit defeats", "一击必杀", "一撃撃破"},
    {"Refill D2 energy", "补满 D2 能量", "D2 エネルギー全回復"},
    {"Refill libido", "补满性欲值", "リビドー全回復"},
    {"Refill stamina", "补满体力", "スタミナ全回復"},
    {"Reset actions", "重置行动次数", "行動回数リセット"},
    {"Reset party actions", "重置队伍行动", "パーティ行動リセット"},
    {"Set enemy HP to 1", "敌方 HP 设为 1", "敵 HP を 1 に"},
    {"Unlimited actions", "无限行动", "行動回数無限"},
    {"Unlock all recalls", "解锁全回想", "全回想を解放"},
    {"Unlock all skills", "解锁全技能", "全スキル解放"},
    {"Unlock gallery", "解锁画廊", "ギャラリー解放"},
    {"Unlock special items", "解锁特殊道具", "特殊アイテム解放"},
    {"Zero debt", "零债务", "借金ゼロ"},
    {"Zero penalty & discontent", "零惩罚与不满", "ペナルティ・不満ゼロ"},
};

static const char *sys35_tr_mod(SwitchMenuLang lang, const char *en)
{
    if (!en || lang == SWITCH_MENU_LANG_EN)
        return en;
    for (size_t i = 0; i < SDL_arraysize(sys35_mod_tr_table); ++i) {
        if (!strcmp(sys35_mod_tr_table[i].en, en))
            return switch_menu_tr_lang(lang, sys35_mod_tr_table[i].zh, sys35_mod_tr_table[i].ja, en);
    }
    return en;
}

static int next_step(int current, int direction, const int *steps, size_t count)
{
    if (direction >= 0) {
        for (size_t i = 0; i < count; ++i)
            if (steps[i] > current)
                return steps[i];
        return steps[count - 1];
    }
    for (size_t i = count; i > 0; --i)
        if (steps[i - 1] < current)
            return steps[i - 1];
    return steps[0];
}

static bool s_upscaler_override_set;
static HubUpscaler s_upscaler_override = HUB_UPSCALER_DEFAULT;

#if defined(XSYSTEM35_HAS_UPSCALER_CONFIG) && (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
__attribute__((weak)) void xsystem35_set_upscaler_config(const struct xsystem35_upscaler_config *cfg)
{
    (void)cfg;
    xsystem35_reload_upscaler();
}
#endif

static HubUpscaler current_upscaler_mode(void)
{
    if (s_upscaler_override_set)
        return s_upscaler_override;
    const char *env = getenv("ALICEHUB_UPSCALER");
    if (!env || !*env)
        return HUB_UPSCALER_DEFAULT;
    for (HubUpscaler m = HUB_UPSCALER_DEFAULT; m < HUB_UPSCALER_COUNT; ++m) {
        const char *val = hub_upscaler_value(m);
        if (val && !strcmp(env, val))
            return m;
    }
    return HUB_UPSCALER_DEFAULT;
}

static const char *upscaler_label_lang(HubUpscaler mode, SwitchMenuLang lang)
{
    switch (mode) {
    case HUB_UPSCALER_ANIME4K: return "Anime4K";
    case HUB_UPSCALER_FSR: return "FSR";
    case HUB_UPSCALER_CAS: return "CAS";
    case HUB_UPSCALER_LANCZOS: return "Lanczos";
    case HUB_UPSCALER_CATMULL_ROM: return "Catmull-Rom";
    case HUB_UPSCALER_XBRZ: return "xBR";
    case HUB_UPSCALER_SHARP_BILINEAR:
        return switch_menu_tr_lang(lang, "锐利双线性", "シャープバイリニア", "Sharp Bilinear");
    case HUB_UPSCALER_NEAREST:
        return switch_menu_tr_lang(lang, "最近邻", "最近傍", "Nearest");
    default:
        return switch_menu_tr_lang(lang, "默认", "既定", "Default");
    }
}

static void apply_upscaler_mode(HubUpscaler mode)
{
    const char *val = hub_upscaler_value(mode);
    if (!val || !*val)
        val = "default";
    s_upscaler_override = mode;
    s_upscaler_override_set = true;
    const char *game_dir = getenv("ALICEHUB_GAME_DIR");
    if (game_dir && *game_dir)
        hub_game_upscaler_set(game_dir, mode);
#ifdef XSYSTEM35_HAS_UPSCALER_CONFIG
    struct xsystem35_upscaler_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    snprintf(cfg.mode, sizeof(cfg.mode), "%s", val);
    xsystem35_set_upscaler_config(&cfg);
#else
    xsystem35_reload_upscaler();
#endif
}

static const Sys35GameSpec *current_spec(void)
{
    const char *game = xsystem35_modifier_current_game();
    if (!game || !*game)
        return NULL;
    for (size_t i = 0; i < SDL_arraysize(sys35_specs); ++i) {
        if (!strcmp(game, sys35_specs[i].game))
            return &sys35_specs[i];
    }
    return NULL;
}

static bool present(void *renderer, SDL_Surface *panel)
{
    return switch_menu_present_sdl(renderer, panel);
}

static bool capture(void *context, const char *path)
{
    (void)context;
    return save_screenshot(path);
}

static size_t options(void *context, bool modifiers, SwitchMenuRow *rows)
{
    (void)context;
    SwitchMenuLang lang = switch_menu_current_lang();
    const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
    const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");
    if (!modifiers) {
        rows[0] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "Ctrl 快进", "Ctrl スキップ", "Ctrl skip"),
            .action = CTRL_SKIP, .adjustable = true
        };
        SDL_strlcpy(rows[0].value, ctrl_skip ? on_str : off_str, sizeof(rows[0].value));
        rows[1] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "游戏倍速", "ゲーム速度", "Game speed"),
            .action = GAME_SPEED, .adjustable = true
        };
        snprintf(rows[1].value, sizeof(rows[1].value), "%d%%", xsystem35_get_game_speed());
        rows[2] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "字体大小", "フォントサイズ", "Font size"),
            .action = FONT_SCALE, .adjustable = true
        };
        snprintf(rows[2].value, sizeof(rows[2].value), "%d%%", xsystem35_get_font_scale());
        rows[3] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "画面超分", "画面アップスケール", "Image upscaling"),
            .action = UPSCALER, .adjustable = true
        };
        SDL_strlcpy(rows[3].value, upscaler_label_lang(current_upscaler_mode(), lang), sizeof(rows[3].value));
        rows[4] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "重启游戏", "ゲームを再起動", "Restart game"),
            .action = RESTART_GAME, .confirm = true, .close_after = true
        };
        SDL_strlcpy(rows[4].value, switch_menu_tr_lang(lang, "重启", "再起動", "Reset"), sizeof(rows[4].value));
        rows[5] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "关闭游戏", "ゲームを終了", "Close game"),
            .action = CLOSE_GAME, .confirm = true, .close_after = true
        };
        SDL_strlcpy(rows[5].value, switch_menu_tr_lang(lang, "关闭", "終了", "Close"), sizeof(rows[5].value));
        return 6;
    }
    const Sys35GameSpec *spec = current_spec();
    if (!spec)
        return 0;

    size_t n = 0;
    for (size_t i = 0; i < SYS35_MAX_ACTIONS && spec->action_labels[i] && n < SWITCH_MENU_ROWS; ++i) {
        rows[n++] = (SwitchMenuRow){
            .label = sys35_tr_mod(lang, spec->action_labels[i]),
            .action = ACT_BASE + (int)i,
            .confirm = (spec->action_confirm_mask & (1u << i)) != 0,
        };
    }
    int locks = xsystem35_modifier_get_locks();
    for (size_t i = 0; i < SYS35_MAX_LOCKS && spec->lock_labels[i] && n < SWITCH_MENU_ROWS; ++i) {
        bool enabled = (locks & (1 << i)) != 0;
        bool high_risk = (spec->lock_confirm_mask & (1u << i)) != 0;
        rows[n] = (SwitchMenuRow){
            .label = sys35_tr_mod(lang, spec->lock_labels[i]),
            .action = LOCK_BASE + (int)i,
            .adjustable = true,
            .confirm = high_risk && !enabled,
        };
        SDL_strlcpy(rows[n].value, enabled ? on_str : off_str, sizeof(rows[n].value));
        ++n;
    }
    return n;
}

static int step_mixer_pct(int current, int direction, int max_pct)
{
    int next = current + (direction < 0 ? -10 : 10);
    if (next < 0)
        next = 0;
    if (next > max_pct)
        next = max_pct;
    return next;
}

static bool s_typo35_loaded;
static HubFontAdjustmentConfig s_typo35_cfg;
static bool s_ai35_loaded;
static bool s_ai35_enabled;
static bool s_ai35_inject_mode;

static void typo35_ensure_loaded(void)
{
    if (s_typo35_loaded)
        return;
    const char *game_dir = getenv("ALICEHUB_GAME_DIR");
    if (game_dir && *game_dir)
        s_typo35_cfg = hub_game_font_adj_get(game_dir, "default");
    else
        s_typo35_cfg = hub_font_adj_defaults();
    int cur_fs = xsystem35_get_font_scale();
    if (cur_fs >= HUB_FONT_SCALE_MIN && cur_fs <= HUB_FONT_SCALE_MAX &&
        s_typo35_cfg.font_scale_pct == HUB_FONT_SCALE_DEFAULT)
        s_typo35_cfg.font_scale_pct = cur_fs;
    hub_font_adj_normalize(&s_typo35_cfg);
    s_typo35_loaded = true;
}

static void typo35_apply_and_persist(void)
{
    hub_font_adj_normalize(&s_typo35_cfg);
    xsystem35_set_font_scale(s_typo35_cfg.font_scale_pct);
    char act[64];
    snprintf(act, sizeof(act), "sys35_letter_spacing=%d", s_typo35_cfg.letter_spacing_pct);
    xsystem35_modifier_apply_action(act);
    snprintf(act, sizeof(act), "sys35_line_spacing=%d", s_typo35_cfg.line_spacing_pct);
    xsystem35_modifier_apply_action(act);
    snprintf(act, sizeof(act), "sys35_overflow_guard=%d", s_typo35_cfg.overflow_guard ? 1 : 0);
    xsystem35_modifier_apply_action(act);
    const char *game_dir = getenv("ALICEHUB_GAME_DIR");
    if (game_dir && *game_dir) {
        (void)hub_game_font_scale_set(game_dir, s_typo35_cfg.font_scale_pct);
        (void)hub_game_font_adj_set(game_dir, "default", &s_typo35_cfg);
    }
}

static bool ai35_config_path(char *out, size_t cap)
{
    char root_buf[512];
    const char *root = switch_menu_resolve_hub_root(root_buf, sizeof(root_buf));
    if (!root || !*root)
        return false;
    int n = snprintf(out, cap, "%s/ai_translate.json", root);
    return n > 0 && (size_t)n < cap;
}

static void ai35_ensure_loaded(void)
{
    if (s_ai35_loaded)
        return;
    s_ai35_loaded = true;
    s_ai35_enabled = false;
    s_ai35_inject_mode = false;
    char path[600];
    if (!ai35_config_path(path, sizeof(path)))
        return;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return;
    char buf[4096];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[len] = '\0';
    const char *en = strstr(buf, "\"enabled\"");
    if (en) {
        const char *colon = strchr(en, ':');
        if (colon) {
            ++colon;
            while (*colon && isspace((unsigned char)*colon)) ++colon;
            s_ai35_enabled = strncmp(colon, "true", 4) == 0;
        }
    }
    const char *md = strstr(buf, "\"mode\"");
    if (md) {
        const char *colon = strchr(md, ':');
        if (colon) {
            const char *q = strchr(colon, '"');
            if (q && strncmp(q + 1, "inject\"", 7) == 0)
                s_ai35_inject_mode = true;
        }
    }
}

static void ai35_persist_json_bool_and_mode(const char *path, bool enabled, bool inject_mode)
{
    char buf[4096];
    size_t len = 0;
    FILE *fp = fopen(path, "rb");
    if (fp) {
        len = fread(buf, 1, sizeof(buf) - 1, fp);
        fclose(fp);
    }
    buf[len] = '\0';

    char out[4608];
    const char *mode_str = inject_mode ? "inject" : "subtitles";
    if (len == 0 || !strchr(buf, '{')) {
        snprintf(out, sizeof(out), "{\"enabled\":%s,\"mode\":\"%s\"}\n",
                 enabled ? "true" : "false", mode_str);
    } else {
        /* Preserve all existing provider/API keys while updating enabled & mode cleanly. */
        size_t opos = 0;
        bool wrote_en = false, wrote_md = false;
        const char *p = buf;
        while (*p && opos + 64 < sizeof(out)) {
            if (!wrote_en && strncmp(p, "\"enabled\"", 9) == 0) {
                const char *c = strchr(p + 9, ':');
                if (c) {
                    ++c;
                    while (*c && isspace((unsigned char)*c)) ++c;
                    if (strncmp(c, "true", 4) == 0) c += 4;
                    else if (strncmp(c, "false", 5) == 0) c += 5;
                    opos += (size_t)snprintf(out + opos, sizeof(out) - opos,
                                             "\"enabled\": %s", enabled ? "true" : "false");
                    wrote_en = true;
                    p = c;
                    continue;
                }
            }
            if (!wrote_md && strncmp(p, "\"mode\"", 6) == 0) {
                const char *c = strchr(p + 6, ':');
                if (c) {
                    const char *q1 = strchr(c, '"');
                    const char *q2 = q1 ? strchr(q1 + 1, '"') : NULL;
                    if (q1 && q2) {
                        opos += (size_t)snprintf(out + opos, sizeof(out) - opos,
                                                 "\"mode\": \"%s\"", mode_str);
                        wrote_md = true;
                        p = q2 + 1;
                        continue;
                    }
                }
            }
            if (*p == '}' && (!wrote_en || !wrote_md) && strchr(p + 1, '}') == NULL) {
                if (!wrote_en) {
                    opos += (size_t)snprintf(out + opos, sizeof(out) - opos,
                                             ",\"enabled\":%s", enabled ? "true" : "false");
                    wrote_en = true;
                }
                if (!wrote_md) {
                    opos += (size_t)snprintf(out + opos, sizeof(out) - opos,
                                             ",\"mode\":\"%s\"", mode_str);
                    wrote_md = true;
                }
            }
            out[opos++] = *p++;
        }
        out[opos] = '\0';
    }
    char tmp[620];
    int tn = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp))
        return;
    FILE *wf = fopen(tmp, "wb");
    if (!wf)
        return;
    size_t olen = strlen(out);
    bool ok = fwrite(out, 1, olen, wf) == olen && fclose(wf) == 0;
    if (ok) {
        if (rename(tmp, path) != 0) {
            remove(path);
            if (rename(tmp, path) != 0)
                remove(tmp);
        }
    } else {
        remove(tmp);
    }
}

static void ai35_apply_and_persist(void)
{
    char path[600];
    if (ai35_config_path(path, sizeof(path)))
        ai35_persist_json_bool_and_mode(path, s_ai35_enabled, s_ai35_inject_mode);
    bool inject_enabled = s_ai35_enabled && s_ai35_inject_mode;
    xsystem35_modifier_apply_action(inject_enabled ? "sys35_ai_enabled=1" : "sys35_ai_enabled=0");
    xsystem35_modifier_apply_action(s_ai35_enabled ? "sys35_text_capture=1" : "sys35_text_capture=0");
}

static size_t page_options(void *context, SwitchMenuPage page, SwitchMenuRow *rows)
{
    (void)context;
    SwitchMenuLang lang = switch_menu_current_lang();
    const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
    const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");

    if (page == SWITCH_MENU_PAGE_TYPOGRAPHY) {
        typo35_ensure_loaded();
        size_t n = 0;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "字体大小", "フォントサイズ", "Font size"),
            .action = TYPO_FONT_SCALE, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_typo35_cfg.font_scale_pct);
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "字间距", "字間", "Letter spacing"),
            .action = TYPO_LETTER_SPACING, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_typo35_cfg.letter_spacing_pct);
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "行间距", "行間", "Line spacing"),
            .action = TYPO_LINE_SPACING, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_typo35_cfg.line_spacing_pct);
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "防文本溢出保护", "はみ出し防止", "Overflow guard"),
            .action = TYPO_OVERFLOW_GUARD, .adjustable = true
        };
        SDL_strlcpy(rows[n].value, s_typo35_cfg.overflow_guard ? on_str : off_str, sizeof(rows[n].value));
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "重置排版微调", "組版設定を初期化", "Reset typography"),
            .action = TYPO_RESET
        };
        SDL_strlcpy(rows[n].value, "100%", sizeof(rows[n].value));
        ++n;
        return n;
    }

    if (page == SWITCH_MENU_PAGE_AI_TRANSLATE) {
        ai35_ensure_loaded();
        size_t n = 0;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "启用 AI 实时翻译", "AI リアルタイム翻訳", "Enable AI translation"),
            .action = AI_TRANS_ENABLE, .adjustable = true
        };
        SDL_strlcpy(rows[n].value, s_ai35_enabled ? on_str : off_str, sizeof(rows[n].value));
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "译文显示模式", "表示モード", "Display mode"),
            .action = AI_TRANS_MODE, .adjustable = true
        };
        SDL_strlcpy(rows[n].value,
                    s_ai35_inject_mode
                        ? switch_menu_tr_lang(lang, "画面注入", "画面置換", "Inject")
                        : switch_menu_tr_lang(lang, "浮窗字幕", "字幕表示", "Subtitles"),
                    sizeof(rows[n].value));
        ++n;
        return n;
    }

    if (page != SWITCH_MENU_PAGE_AUDIO_MIXER)
        return 0;

    struct volume_user_state st;
    memset(&st, 0, sizeof(st));
    volume_get_user_overrides(&st);
    size_t n = 0;

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "主音量", "マスター音量", "Master volume"),
        .action = MIXER_MASTER, .adjustable = true
    };
    snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.master_pct);
    ++n;

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "静音主音量", "マスターミュート", "Mute master"),
        .action = MIXER_MUTE_MASTER, .adjustable = true
    };
    SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_MASTER) ? on_str : off_str, sizeof(rows[n].value));
    ++n;

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "BGM 音量", "BGM 音量", "BGM volume"),
        .action = MIXER_BGM, .adjustable = true
    };
    snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.bgm_pct);
    ++n;

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "静音 BGM", "BGM ミュート", "Mute BGM"),
        .action = MIXER_MUTE_BGM, .adjustable = true
    };
    SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_BGM) ? on_str : off_str, sizeof(rows[n].value));
    ++n;

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "音效音量", "SE 音量", "SE volume"),
        .action = MIXER_SE, .adjustable = true
    };
    snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.se_pct);
    ++n;

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "静音音效", "SE ミュート", "Mute SE"),
        .action = MIXER_MUTE_SE, .adjustable = true
    };
    SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_SE) ? on_str : off_str, sizeof(rows[n].value));
    ++n;

    if (st.has_voice) {
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "语音音量", "ボイス音量", "Voice volume"),
            .action = MIXER_VOICE, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.voice_pct);
        ++n;

        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "静音语音", "ボイスミュート", "Mute voice"),
            .action = MIXER_MUTE_VOICE, .adjustable = true
        };
        SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_VOICE) ? on_str : off_str, sizeof(rows[n].value));
        ++n;
    }

    rows[n] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "重置音频混音器", "ミキサーをリセット", "Reset audio mixer"),
        .action = MIXER_RESET
    };
    SDL_strlcpy(rows[n].value, "100%", sizeof(rows[n].value));
    ++n;
    return n;
}

static void activate(void *context, int action, int direction, char *status)
{
    (void)context;
    SwitchMenuLang lang = switch_menu_current_lang();
    if (action == CTRL_SKIP) {
        ctrl_skip = !ctrl_skip;
        return;
    }
    if (action == GAME_SPEED) {
        int cur = xsystem35_get_game_speed();
        int next = next_step(cur, direction, speed_steps, SDL_arraysize(speed_steps));
        if (next != cur)
            xsystem35_set_game_speed(next);
        return;
    }
    if (action == FONT_SCALE) {
        int cur = xsystem35_get_font_scale();
        int next = next_step(cur, direction, font_steps, SDL_arraysize(font_steps));
        if (next != cur) {
            xsystem35_set_font_scale(next);
            const char *game_dir = getenv("ALICEHUB_GAME_DIR");
            if (game_dir && *game_dir)
                hub_game_font_scale_set(game_dir, next);
        }
        return;
    }
    if (action == UPSCALER) {
        int delta = direction < 0 ? -1 : 1;
        HubUpscaler cur = current_upscaler_mode();
        HubUpscaler next = (HubUpscaler)(((int)cur + delta + (int)HUB_UPSCALER_COUNT) % (int)HUB_UPSCALER_COUNT);
        apply_upscaler_mode(next);
        return;
    }
    if (action == RESTART_GAME) {
        ctrl_skip = false;
        xsystem35_modifier_apply_action("sys35_restart_game");
        return;
    }
    if (action == CLOSE_GAME) {
        ctrl_skip = false;
        xsystem35_modifier_apply_action("sys35_quit_game");
        return;
    }
    if (action >= TYPO_FONT_SCALE && action <= TYPO_RESET) {
        typo35_ensure_loaded();
        if (action == TYPO_FONT_SCALE) {
            s_typo35_cfg.font_scale_pct = next_step(s_typo35_cfg.font_scale_pct, direction,
                                                    font_steps, SDL_arraysize(font_steps));
        } else if (action == TYPO_LETTER_SPACING) {
            int next = s_typo35_cfg.letter_spacing_pct + (direction < 0 ? -5 : 5);
            if (next < HUB_FONT_SPACING_MIN) next = HUB_FONT_SPACING_MIN;
            if (next > HUB_FONT_SPACING_MAX) next = HUB_FONT_SPACING_MAX;
            s_typo35_cfg.letter_spacing_pct = next;
        } else if (action == TYPO_LINE_SPACING) {
            int next = s_typo35_cfg.line_spacing_pct + (direction < 0 ? -5 : 5);
            if (next < HUB_FONT_SPACING_MIN) next = HUB_FONT_SPACING_MIN;
            if (next > HUB_FONT_SPACING_MAX) next = HUB_FONT_SPACING_MAX;
            s_typo35_cfg.line_spacing_pct = next;
        } else if (action == TYPO_OVERFLOW_GUARD) {
            s_typo35_cfg.overflow_guard = !s_typo35_cfg.overflow_guard;
        } else if (action == TYPO_RESET) {
            s_typo35_cfg = hub_font_adj_defaults();
            snprintf(status, SWITCH_MENU_STATUS, "%s",
                     switch_menu_tr_lang(lang, "排版微调已恢复默认。",
                                         "組版設定を初期状態に戻しました。",
                                         "Typography reset to default."));
        }
        typo35_apply_and_persist();
        return;
    }
    if (action == AI_TRANS_ENABLE || action == AI_TRANS_MODE) {
        ai35_ensure_loaded();
        if (action == AI_TRANS_ENABLE)
            s_ai35_enabled = !s_ai35_enabled;
        else
            s_ai35_inject_mode = !s_ai35_inject_mode;
        ai35_apply_and_persist();
        snprintf(status, SWITCH_MENU_STATUS, "%s",
                 switch_menu_tr_lang(lang, "AI 翻译设置已保存。",
                                     "AI 翻訳設定を保存しました。",
                                     "AI translation setting saved."));
        return;
    }
    if (action >= MIXER_MASTER && action <= MIXER_RESET) {
        struct volume_user_state st;
        memset(&st, 0, sizeof(st));
        volume_get_user_overrides(&st);
        if (action == MIXER_MASTER)
            st.master_pct = step_mixer_pct(st.master_pct, direction, 150);
        else if (action == MIXER_MUTE_MASTER)
            st.mute_mask ^= VOLUME_USER_MUTE_MASTER;
        else if (action == MIXER_BGM)
            st.bgm_pct = step_mixer_pct(st.bgm_pct, direction, 200);
        else if (action == MIXER_MUTE_BGM)
            st.mute_mask ^= VOLUME_USER_MUTE_BGM;
        else if (action == MIXER_SE)
            st.se_pct = step_mixer_pct(st.se_pct, direction, 200);
        else if (action == MIXER_MUTE_SE)
            st.mute_mask ^= VOLUME_USER_MUTE_SE;
        else if (action == MIXER_VOICE)
            st.voice_pct = step_mixer_pct(st.voice_pct, direction, 200);
        else if (action == MIXER_MUTE_VOICE)
            st.mute_mask ^= VOLUME_USER_MUTE_VOICE;
        else if (action == MIXER_RESET) {
            st.master_pct = 100;
            st.bgm_pct = 100;
            st.se_pct = 100;
            st.voice_pct = 100;
            st.mute_mask = 0;
            snprintf(status, SWITCH_MENU_STATUS, "%s",
                     switch_menu_tr_lang(lang,
                                         "独立混音器已重置为 100%。",
                                         "オーディオミキサーを 100% に戻しました。",
                                         "Audio mixer reset to 100%."));
        }
        volume_set_user_overrides(st.master_pct, st.bgm_pct, st.se_pct, st.voice_pct, st.mute_mask);
        volume_apply_user_overrides();
        const char *game_dir = getenv("ALICEHUB_GAME_DIR");
        if (game_dir && *game_dir) {
            HubAudioMixerConfig mix_cfg = {
                .master_pct = st.master_pct,
                .bgm_pct = st.bgm_pct,
                .se_pct = st.se_pct,
                .voice_pct = st.voice_pct,
                .mute_mask = st.mute_mask,
            };
            hub_game_audio_mixer_set(game_dir, &mix_cfg);
        }
        return;
    }
    const Sys35GameSpec *spec = current_spec();
    if (!spec)
        return;
    if (action >= ACT_BASE && action < ACT_BASE + SYS35_MAX_ACTIONS) {
        int idx = action - ACT_BASE;
        if (spec->action_specs[idx]) {
            xsystem35_modifier_apply_action(spec->action_specs[idx]);
            snprintf(status, SWITCH_MENU_STATUS, "%s",
                     switch_menu_tr_lang(lang,
                                         "已加入队列，返回游戏后生效。",
                                         "予約済み：ゲーム再開時に適用されます。",
                                         "Queued for when the game resumes."));
        }
    } else if (action >= LOCK_BASE && action < LOCK_BASE + SYS35_MAX_LOCKS) {
        int bit = action - LOCK_BASE;
        xsystem35_modifier_set_locks(xsystem35_modifier_get_locks() ^ (1 << bit));
    }
}

static const SwitchMenu menu = {
#ifdef ALICEHUB_LINUX
    "fonts/MTLc3m.ttf",
#else
    "romfs:/fonts/MTLc3m.ttf",
#endif
    "png", present, capture, options, activate, page_options, NULL, NULL, NULL
};

bool switch_menu35_poll(SDL_Renderer *renderer)
{
    s_typo35_loaded = false;
    s_ai35_loaded = false;
    return renderer && switch_menu_poll(&menu, renderer);
}

bool switch_menu35_confirm_dialog(SDL_Renderer *renderer, const char *title,
                                  const char *message, const char *ok_label,
                                  const char *cancel_label, bool *confirmed_out)
{
    return renderer && switch_menu_confirm_dialog(&menu, renderer, title, message,
                                                  ok_label, cancel_label, confirmed_out);
}

bool switch_menu35_ctrl_skip(void)
{
    return ctrl_skip;
}

void switch_menu35_release_skip(void)
{
    ctrl_skip = false;
}
