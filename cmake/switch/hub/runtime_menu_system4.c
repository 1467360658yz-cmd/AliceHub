#include "runtime_menu.h"
#include "runtime_menu_engines.h"
#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cJSON.h"
#include "mixer.h"
#include "modifier_api.h"
#include "quicksave.h"
#include "savedata.h"

enum { CTRL_SKIP, GAME_SPEED, FONT_SCALE, SCROLLBAR_SCALE, UPSCALER, RESTART_GAME, CLOSE_GAME, LOCK_BASE = 100, ACTION_BASE = 200 };
enum { STREAMER_BIT = 11 };
enum {
    QS_SAVE_BASE = 300,
    QS_LOAD_BASE = 320,
    QS_DELETE_BASE = 340,
    MIXER_MASTER = 400,
    MIXER_MUTE_MASTER = 401,
    MIXER_BGM = 402,
    MIXER_MUTE_BGM = 403,
    MIXER_SE = 404,
    MIXER_MUTE_SE = 405,
    MIXER_VOICE = 406,
    MIXER_MUTE_VOICE = 407,
    MIXER_RESET = 408,
    SR_ITEM_FILTER = 450,
    SR_ITEM_SELECT = 451,
    SR_ITEM_EDIT = 452,
    TYPO_FONT_SCALE = 500,
    TYPO_LETTER_SPACING = 501,
    TYPO_LINE_SPACING = 502,
    TYPO_OVERFLOW_GUARD = 503,
    TYPO_RESET = 504,
    LIVE_RES_SELECT = 520,
    LIVE_RES_VALUE = 521,
    LIVE_CHAR_SELECT = 530,
    LIVE_CHAR_FIELD = 531,
    LIVE_CHAR_VALUE = 532,
    LIVE_CHAR_BOOST = 533,
    LIVE_CHEAT_SELECT = 540,
    LIVE_CHEAT_RUN = 541,
    LIVE_R02_ENC_RATE = 550,
    LIVE_R02_ENC_CLEAR = 551,
    LIVE_R02_ENC_TRIGGER = 552,
    AI_TRANS_ENABLE = 560,
    AI_TRANS_MODE = 561,
};

typedef struct {
    const char *label;
    const char *json;
    const char *status;
    bool confirm;
} LiveAction;

typedef struct {
    const char *game;
    LiveAction actions[4];
} LiveGameActions;

typedef struct {
    const char *game;
    const char *labels[12];
    int inverted;
    unsigned high_risk;
} LiveLocks;

// In bit order from the engine's modifier lock masks.
static const LiveLocks supported_locks[] = {
    {"rance10",
     {"Lock party HP", "Infinite AP", "Lock combo", "Lock battle round to 1", "One-hit defeats",
      "Zero enemy attack", "Boost leader critical rate", "Infinite skill uses", "Infinite Zippo",
      "Max resources", "Guaranteed treasure", "Streamer mode"},
     1 << STREAMER_BIT, (1u << 8) | (1u << 9) | (1u << 10)},
    {"dohnadohna",
     {"Lock party HP", "Lock party MP", "Lock party VP", "One-hit defeats", "Infinite money",
      "Infinite TP", "Best worker condition", "Freeze work timer"},
     0, (1u << 4) | (1u << 5) | (1u << 6)},
    {"evenicle",
     {"No encounters", "Lock party HP", "Infinite SP", "Infinite BP", "One-hit defeats",
      "Infinite money"},
     0, (1u << 5)},
    {"eveniclerance",
     {"No encounters", "Lock party HP", "Infinite SP", "Infinite BP", "One-hit defeats",
      "Infinite money"},
     0, (1u << 5)},
    {"eveniclegaiden",
     {"No encounters", "Lock party HP", "Infinite SP", "Infinite BP", "One-hit defeats",
      "Infinite money"},
     0, (1u << 5)},
    {"evenicle2",
     {"No encounters", "Lock party HP", "Infinite SP", "Infinite BP", "One-hit defeats",
      "Infinite money"},
     0, (1u << 5)},
    {"evenicle2rance",
     {"No encounters", "Lock party HP", "Infinite SP", "Infinite BP", "One-hit defeats",
      "Infinite money"},
     0, (1u << 5)},
    {"sengokurance",
     {"Infinite gold", "Infinite AP", "Max satisfaction", "Lock ally HP", "One-hit defeats",
      "Unlimited actions"},
     0, (1u << 0) | (1u << 2)},
    {"rance01",
     {"Lock HP", "One-hit defeats", "Infinite gold", "Guaranteed drops", "Block debuffs"},
     0, (1u << 2)},
    {"rance02",
     {"Lock ally HP and SP", "One-hit defeats", "Infinite gold", "Infinite items", "No encounters"},
     0, (1u << 2) | (1u << 3)},
    {"rance03",
     {"Lock HP", "No cooldowns", "Infinite items", "Guaranteed drops", "One-hit defeats"},
     0, (1u << 2)},
    {"rance06",
     {"Infinite gold", "Lock party HP & AP", "One-hit defeats", "Infinite items", "Max luck"},
     0, (1u << 0) | (1u << 3) | (1u << 4)},
    {"rance08",
     {"Lock ally HP", "One-hit defeats", "Infinite skills", "Max Magnum", "Infinite gold",
      "No encounters"},
     0, (1u << 4)},
    {"rance09",
     {"Ally invulnerability", "One-hit defeats", "Infinite actions", "Guaranteed drops",
      "Infinite resources"},
     0, (1u << 4)},
    {"daibanchou",
     {"Infinite gold", "Lock ally HP & vitality", "Max loyalty", "Freeze turn count"},
     0, (1u << 0) | (1u << 2) | (1u << 3)},
    {"daiteikoku",
     {"Infinite resources", "Infinite technology", "Lock admiral HP", "Unlimited moves",
      "Max star peace"},
     0, (1u << 0) | (1u << 1) | (1u << 4)},
    {"galzoo",
     {"Infinite gold", "One-hit defeats", "100% drop rate", "No encounters", "Infinite items"},
     0, (1u << 0) | (1u << 4)},
    {"toushin3",
     {"Infinite gold", "Lock HP", "One-hit defeats", "No encounters", "Infinite items"},
     0, (1u << 0) | (1u << 4)},
    {"bladebriders",
     {"Infinite money", "Lock ally HP", "One-hit defeats", "Infinite AP", "Growth bonus"},
     0, (1u << 0) | (1u << 4)},
    {"yorugakuru",
     {"Infinite money", "Lock party HP", "Block debuffs", "Casual boosts"},
     0, (1u << 0) | (1u << 3)},
    {"waidonyo",
     {"Lock party HP", "Infinite gold", "One-hit defeats"},
     0, (1u << 1)},
    {"sanbiki",
     {"Infinite gold", "Lock party HP", "Max luck", "Infinite items"},
     0, (1u << 0) | (1u << 2) | (1u << 3)},
    {"dorapeko",
     {"Lock party HP", "Max affection", "Unlimited actions"},
     0, (1u << 1)},
    {"haruurare",
     {"Infinite money", "Lock girl HP", "Max credit"},
     0, (1u << 0) | (1u << 2)},
    {"oyakorankan",
     {"Lock Love Guard", "Max win stars", "Zero fertilization", "Zero enemy power"},
     0, (1u << 1)},
    {"tsumashibori",
     {"Infinite money", "Lock HP & stamina", "Max affection, zero jealousy",
      "Weaken rivals", "Infinite items"},
     0, (1u << 0) | (1u << 2) | (1u << 4)},
    {"okusamajun",
     {"Infinite money", "Lock HP & MP"},
     0, (1u << 0)},
    {"okusamantr",
     {"Infinite money", "Lock HP & MP"},
     0, (1u << 0)},
    {"escalayerreboot",
     {"Lock energy & libido", "Max peace & love", "Always boost", "Max customize stats"},
     0, (1u << 1) | (1u << 3)},
    {"ixseal",
     {"Lock HP & energy", "Zero pollution", "Max affection", "Infinite magic plates"},
     0, (1u << 2) | (1u << 3)},
    {"pascha3",
     {"Infinite money", "Infinite AP", "Lock unit HP & SP", "Max affection", "Infinite items"},
     0, (1u << 0) | (1u << 3) | (1u << 4)},
    {"haharanman",
     {"Infinite AP", "Lock mental & refresh", "No spend & EXP boost", "Disable restrictions"},
     0, (1u << 2)},
    {"tsumamigui3",
     {"Infinite money", "Lock energy", "Zero rival semen", "Infinite items"},
     0, (1u << 0) | (1u << 3)},
    {"maman",
     {"Infinite condoms", "Lock wild & humor", "Max fondness"},
     0, (1u << 0) | (1u << 2)},
    {"haruka",
     {"Lock ally HP & energy", "One-hit defeats", "Max action dice (8)",
      "Lock Peace at 100", "Zero Dark Point", "Max affection"},
     0, (1u << 3) | (1u << 4) | (1u << 5)},
    {"pastelchime2",
     {"Lock party HP/MP/CP", "One-hit defeats", "Freeze dungeon timer"},
     0, 0},
    {"paschacpp",
     {"Lock party HP/MP/CP", "One-hit defeats"},
     0, 0},
    {"dalkgaiden",
     {"Lock HP, MOV & Special", "One-hit defeats"},
     0, 0},
    {"dungeonsdolls",
     {"Lock HP & cure palsy", "One-hit defeats", "No encounters"},
     0, 0},
    {"shamanssanctuary",
     {"Lock HP, MP & Ki", "One-hit defeats"},
     0, 0},
    {"harukaninja",
     {"Lock party HP & SP", "One-hit defeats"},
     0, 0},
};

static const LiveGameActions supported_actions[] = {
    {"dohnadohna",
     {{"Allies Full HP/MP/VP", "{\"ddBattleHealAllies\":true}",
       "Queued: resume game to heal allies.", false},
      {"Boost Allies in Battle", "{\"ddBattleBoostAllies\":true}",
       "Queued: resume game to boost allies.", false},
      {"1-HP Enemies in Battle", "{\"ddBattle1HpEnemies\":true}",
       "Queued: resume game to set enemies to 1 HP.", false},
      {"Add Money +1,000,000", "{\"ddCheatAddMoney\":1000000}",
       "Queued: resume game to add money.", false}}},
    {"sengokurance",
     {{"Unlock NG+ & Clear Bonuses", "{\"srUnlockNgPlus\":true}",
       "Queued: resume game to save NG+ & clear bonuses.", true},
      {"Unlock All CG & BGM", "{\"srUnlockGallery\":true}",
       "Queued: resume game to save all CG & BGM.", true},
      {"All Consumables x99", "{\"srGiveAllConsumables\":true}",
       "Queued: resume game to grant all consumables x99.", true},
      {"All Equippable Items", "{\"srGiveAllEquips\":true}",
       "Queued: resume game to grant all equippable items.", true}}},
    {"rance02",
     {{"Unlock All CG & Clear Flags", "{\"r02UnlockGallery\":true}",
       "Queued: resume game to save unlocked gallery.", true},
      {NULL, NULL, NULL, false},
      {NULL, NULL, NULL, false},
      {NULL, NULL, NULL, false}}},
};

static const LiveGameActions *find_actions(const char *game)
{
    if (!game)
        return NULL;
    for (size_t i = 0; i < SDL_arraysize(supported_actions); ++i) {
        if (!strcmp(game, supported_actions[i].game))
            return &supported_actions[i];
    }
    return NULL;
}

#ifndef SWITCH_MENU_H_I18N
typedef int SwitchMenuLang;
enum { SWITCH_MENU_LANG_EN = 0, SWITCH_MENU_LANG_JA = 1, SWITCH_MENU_LANG_ZH = 2 };
static inline SwitchMenuLang switch_menu_current_lang(void) { return SWITCH_MENU_LANG_EN; }
static inline const char *switch_menu_tr_lang(SwitchMenuLang lang, const char *zh,
                                              const char *ja, const char *en)
{
    (void)lang; (void)zh; (void)ja;
    return en;
}
#endif

typedef struct {
    const char *en;
    const char *zh;
    const char *ja;
} Sys4ModTr;

static const Sys4ModTr sys4_mod_tr_table[] = {
    {"100% drop rate", "100% 掉落率", "ドロップ率100%"},
    {"Ally invulnerability", "我方无敌", "味方無敵"},
    {"Always boost", "常驻强化", "常時ブースト"},
    {"Best worker condition", "员工最佳状态", "人材コンディション最高"},
    {"Block debuffs", "免疫异常状态", "状態異常無効"},
    {"Boost leader critical rate", "提升队长暴击率", "リーダー会心率上昇"},
    {"Casual boosts", "休闲强化", "カジュアル強化"},
    {"Disable restrictions", "解除限制", "制限解除"},
    {"Freeze dungeon timer", "冻结迷宫计时器", "ダンジョンタイマー停止"},
    {"Freeze turn count", "冻结回合数", "ターン数固定"},
    {"Freeze work timer", "冻结工作计时", "業務タイマー停止"},
    {"Growth bonus", "成长加成", "成長ボーナス"},
    {"Guaranteed drops", "必定掉落", "ドロップ確定"},
    {"Guaranteed treasure", "必定出宝箱", "宝箱確定"},
    {"Infinite AP", "无限 AP", "AP 無限"},
    {"Infinite BP", "无限 BP", "BP 無限"},
    {"Infinite SP", "无限 SP", "SP 無限"},
    {"Infinite TP", "无限 TP", "TP 無限"},
    {"Infinite Zippo", "无限打火机", "ジッポ無限"},
    {"Infinite actions", "无限行动次数", "行動回数無限"},
    {"Infinite condoms", "无限避孕套", "アイテム無限"},
    {"Infinite gold", "无限金币", "ゴールド無限"},
    {"Infinite items", "无限道具", "アイテム無限"},
    {"Infinite magic plates", "无限魔导板", "魔法プレート無限"},
    {"Infinite money", "无限金钱", "所持金無限"},
    {"Infinite resources", "无限资源", "資源無限"},
    {"Infinite skill uses", "无限技能使用次数", "スキル回数無限"},
    {"Infinite skills", "无限技能", "スキル無限"},
    {"Infinite technology", "无限科技点", "技術力無限"},
    {"Lock HP", "锁定 HP", "HP 固定"},
    {"Lock HP & MP", "锁定 HP 与 MP", "HP・MP 固定"},
    {"Lock HP & cure palsy", "锁定 HP 并解除麻痹", "HP 固定・麻痺回復"},
    {"Lock HP & energy", "锁定 HP 与精力", "HP・気力固定"},
    {"Lock HP & stamina", "锁定 HP 与体力", "HP・スタミナ固定"},
    {"Lock HP, MOV & Special", "锁定 HP/移动/特技", "HP・移動・特技固定"},
    {"Lock HP, MP & Ki", "锁定 HP/MP/气力", "HP・MP・気固定"},
    {"Lock Love Guard", "锁定爱心护盾", "ラブガード固定"},
    {"Lock Peace at 100", "和平度锁定 100", "平和度100固定"},
    {"Lock admiral HP", "锁定提督 HP", "提督 HP 固定"},
    {"Lock ally HP", "锁定我方 HP", "味方 HP 固定"},
    {"Lock ally HP & energy", "锁定我方 HP 与气力", "味方 HP・気力固定"},
    {"Lock ally HP & vitality", "锁定我方 HP 与体力", "味方 HP・体力固定"},
    {"Lock ally HP and SP", "锁定我方 HP 与 SP", "味方 HP・SP 固定"},
    {"Lock battle round to 1", "锁定战斗回合为 1", "戦闘ラウンド1固定"},
    {"Lock combo", "锁定连击数", "コンボ固定"},
    {"Lock energy", "锁定精力", "精力固定"},
    {"Lock energy & libido", "锁定精力与性欲", "気力・リビドー固定"},
    {"Lock girl HP", "锁定女主 HP", "ヒロイン HP 固定"},
    {"Lock mental & refresh", "锁定精神与恢复", "精神・リフレッシュ固定"},
    {"Lock party HP", "锁定队伍 HP", "パーティ HP 固定"},
    {"Lock party HP & AP", "锁定队伍 HP 与 AP", "パーティ HP・AP 固定"},
    {"Lock party HP & SP", "锁定队伍 HP 与 SP", "パーティ HP・SP 固定"},
    {"Lock party HP/MP/CP", "锁定队伍 HP/MP/CP", "パーティ HP/MP/CP 固定"},
    {"Lock party MP", "锁定队伍 MP", "パーティ MP 固定"},
    {"Lock party VP", "锁定队伍 VP", "パーティ VP 固定"},
    {"Lock unit HP & SP", "锁定单位 HP 与 SP", "ユニット HP・SP 固定"},
    {"Lock wild & humor", "锁定野性与幽默", "ワイルド・ユーモア固定"},
    {"Max Magnum", "马格南最大", "マグナム最大"},
    {"Max action dice (8)", "行动骰子最大 (8)", "行動ダイス最大 (8)"},
    {"Max affection", "好感度最大", "好感度最大"},
    {"Max affection, zero jealousy", "好感最大且零嫉妒", "好感度最大・嫉妬ゼロ"},
    {"Max credit", "信用度最大", "信用度最大"},
    {"Max customize stats", "自定义属性最大", "カスタム能力最大"},
    {"Max fondness", "好感度最大", "好感度最大"},
    {"Max loyalty", "忠诚度最大", "忠誠度最大"},
    {"Max luck", "幸运值最大", "運最大"},
    {"Max peace & love", "和平与爱意最大", "平和・愛情最大"},
    {"Max resources", "资源最大", "資源最大"},
    {"Max satisfaction", "满意度最大", "満足度最大"},
    {"Max star peace", "星域和平最大", "星域平和度最大"},
    {"Max win stars", "胜星最大", "勝利スター最大"},
    {"No cooldowns", "技能无冷却", "クールダウンなし"},
    {"No encounters", "不遇敌", "エンカウント無効"},
    {"No spend & EXP boost", "不消耗且经验加倍", "消費なし・経験値上昇"},
    {"One-hit defeats", "一击必杀", "一撃撃破"},
    {"Streamer mode", "主播模式", "配信モード"},
    {"Unlimited actions", "无限行动", "行動回数無限"},
    {"Unlimited moves", "无限移动", "移動回数無限"},
    {"Weaken rivals", "削弱对手", "ライバル弱体化"},
    {"Zero Dark Point", "黑暗点数归零", "ダークポイント0"},
    {"Zero enemy attack", "敌方攻击归零", "敵攻撃力0"},
    {"Zero enemy power", "敌方战力归零", "敵戦力0"},
    {"Zero fertilization", "受孕度归零", "受精値0"},
    {"Zero pollution", "污染度归零", "汚染度0"},
    {"Zero rival semen", "清除对手精液", "ライバル値0"},
    /* One-shot live actions & status messages */
    {"Allies Full HP/MP/VP", "我方全满 HP/MP/VP", "味方 HP/MP/VP 全回復"},
    {"Boost Allies in Battle", "战斗中强化我方", "戦闘中味方強化"},
    {"1-HP Enemies in Battle", "战斗中敌方 1 HP", "戦闘中敵 HP を 1 に"},
    {"Add Money +1,000,000", "金钱 +1,000,000", "所持金 +1,000,000"},
    {"Unlock NG+ & Clear Bonuses", "解锁多周目与通关奖励", "周回・クリア特典を解放"},
    {"Unlock All CG & BGM", "解锁全 CG 与 BGM", "全 CG・BGM を解放"},
    {"All Consumables x99", "全部消耗品 ×99", "全消費アイテム ×99"},
    {"All Equippable Items", "全部普通装备", "全通常装備を入手"},
    {"Unlock All CG & Clear Flags", "解锁全 CG 与通关标记", "全 CG・クリアフラグ解放"},
    {"Queued: resume game to heal allies.",
     "已加入队列：返回游戏后恢复我方。",
     "予約済み：ゲーム再開時に味方を回復します。"},
    {"Queued: resume game to boost allies.",
     "已加入队列：返回游戏后强化我方。",
     "予約済み：ゲーム再開時に味方を強化します。"},
    {"Queued: resume game to set enemies to 1 HP.",
     "已加入队列：返回游戏后将敌方设为 1 HP。",
     "予約済み：ゲーム再開時に敵 HP を 1 にします。"},
    {"Queued: resume game to add money.",
     "已加入队列：返回游戏后增加金钱。",
     "予約済み：ゲーム再開時に所持金を追加します。"},
    {"Queued: resume game to save NG+ & clear bonuses.",
     "已加入队列：返回游戏后保存多周目与通关奖励。",
     "予約済み：ゲーム再開時に周回・クリア特典を保存します。"},
    {"Queued: resume game to save all CG & BGM.",
     "已加入队列：返回游戏后保存全 CG 与 BGM。",
     "予約済み：ゲーム再開時に全 CG・BGM を保存します。"},
    {"Queued: resume game to grant all consumables x99.",
     "已加入队列：返回游戏后补满全部消耗品 ×99。",
     "予約済み：ゲーム再開時に全消費アイテムを99個にします。"},
    {"Queued: resume game to grant all equippable items.",
     "已加入队列：返回游戏后获得全部普通装备。",
     "予約済み：ゲーム再開時に全通常装備を入手します。"},
    {"Queued: resume game to save unlocked gallery.",
     "已加入队列：返回游戏后保存已解锁画廊。",
     "予約済み：ゲーム再開時にギャラリー解放を保存します。"},
};

static const char *sys4_tr_mod(SwitchMenuLang lang, const char *en)
{
    if (!en || lang == SWITCH_MENU_LANG_EN)
        return en;
    for (size_t i = 0; i < SDL_arraysize(sys4_mod_tr_table); ++i) {
        if (!strcmp(sys4_mod_tr_table[i].en, en))
            return switch_menu_tr_lang(lang, sys4_mod_tr_table[i].zh, sys4_mod_tr_table[i].ja, en);
    }
    return en;
}

static const int font_steps[] = {75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 125, 130, 135, 140, 145, 150, 155, 160};
static const int scrollbar_steps[] = {75, 100, 125, 150, 200, 250, 300};
static const int speed_steps[] = {50, 75, 100, 125, 150, 200, 300, 400, 500};
static char display_path[1024];

#define SR_MENU_MAX_ITEMS 512
#define SR_MENU_CAT_COUNT 6

typedef struct {
    int item_id;
    int type;
    int count;
    int max_count;
    bool stackable;
    bool is_mod_item;
    bool dirty;
    char mod_id[128];
    char name[80];
    char owner[48];
} SrMenuItem;

static SrMenuItem s_sr_items[SR_MENU_MAX_ITEMS];
static size_t s_sr_item_count = 0;
static bool s_sr_items_loaded = false;
static bool s_sr_pending_give_consumables = false;
static bool s_sr_pending_give_equips = false;
static int s_sr_item_cat = 0; /* 0=All, 1=Consumable, 2=Equip, 3=Fixed, 4=Event(9), 5=Owned */
static int s_sr_selected_id = -1;
static char s_sr_item_select_label[160];

/* ---- Typography (4-item font adjustments) ---- */
static bool s_typo_loaded = false;
static HubFontAdjustmentConfig s_typo_cfg;

static void typo_ensure_loaded(void)
{
    if (s_typo_loaded)
        return;
    const char *game_dir = getenv("ALICEHUB_GAME_DIR");
    if (game_dir && *game_dir)
        s_typo_cfg = hub_game_font_adj_get(game_dir, "default");
    else
        s_typo_cfg = hub_font_adj_defaults();
    int cur_fs = modifier_api_get_font_scale();
    if (cur_fs >= HUB_FONT_SCALE_MIN && cur_fs <= HUB_FONT_SCALE_MAX)
        s_typo_cfg.font_scale_pct = cur_fs;
    hub_font_adj_normalize(&s_typo_cfg);
    s_typo_loaded = true;
}

static bool save_display(int font, int scrollbar);

static void typo_apply_and_persist(void)
{
    hub_font_adj_normalize(&s_typo_cfg);
    modifier_api_set_ui_scale(s_typo_cfg.font_scale_pct, modifier_api_get_scrollbar_scale());
    (void)save_display(s_typo_cfg.font_scale_pct, modifier_api_get_scrollbar_scale());
    const char *game_dir = getenv("ALICEHUB_GAME_DIR");
    if (game_dir && *game_dir)
        (void)hub_game_font_adj_set(game_dir, "default", &s_typo_cfg);
    char json[192];
    snprintf(json, sizeof(json),
             "{\"fontAdjustments\":{\"fontScalePct\":%d,\"letterSpacingPct\":%d,"
             "\"lineSpacingPct\":%d,\"overflowGuard\":%s}}",
             s_typo_cfg.font_scale_pct, s_typo_cfg.letter_spacing_pct,
             s_typo_cfg.line_spacing_pct, s_typo_cfg.overflow_guard ? "true" : "false");
    modifier_api_apply_live_action(json);
}

/* ---- AI Live Translation config (<hub_root>/ai_translate.json) ---- */
static bool s_ai_loaded = false;
static bool s_ai_enabled = false;
static bool s_ai_inject_mode = false; /* false = subtitles, true = inject */

static bool ai_config_path(char *out, size_t cap)
{
    char root_buf[512];
    const char *root = switch_menu_resolve_hub_root(root_buf, sizeof(root_buf));
    if (!root || !*root)
        return false;
    int n = snprintf(out, cap, "%s/ai_translate.json", root);
    return n > 0 && (size_t)n < cap;
}

static void ai_ensure_loaded(void)
{
    if (s_ai_loaded)
        return;
    s_ai_loaded = true;
    s_ai_enabled = false;
    s_ai_inject_mode = false;
#ifdef cJSON__h
    char path[600];
    if (!ai_config_path(path, sizeof(path)))
        return;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return;
    char buf[4096];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[len] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root)
        return;
    const cJSON *en = cJSON_GetObjectItemCaseSensitive(root, "enabled");
    const cJSON *md = cJSON_GetObjectItemCaseSensitive(root, "mode");
    if (cJSON_IsBool(en))
        s_ai_enabled = cJSON_IsTrue(en);
    if (cJSON_IsString(md) && md->valuestring && strcmp(md->valuestring, "inject") == 0)
        s_ai_inject_mode = true;
    cJSON_Delete(root);
#endif
}

static void ai_apply_and_persist(void)
{
#ifdef cJSON__h
    char path[600], tmp[620];
    if (ai_config_path(path, sizeof(path))) {
        cJSON *root = NULL;
        FILE *fp = fopen(path, "rb");
        if (fp) {
            char buf[4096];
            size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
            fclose(fp);
            buf[len] = '\0';
            root = cJSON_Parse(buf);
        }
        if (!root || !cJSON_IsObject(root)) {
            cJSON_Delete(root);
            root = cJSON_CreateObject();
        }
        if (root) {
            cJSON_DeleteItemFromObjectCaseSensitive(root, "enabled");
            cJSON_DeleteItemFromObjectCaseSensitive(root, "mode");
            cJSON_AddBoolToObject(root, "enabled", s_ai_enabled);
            cJSON_AddStringToObject(root, "mode", s_ai_inject_mode ? "inject" : "subtitles");
            char *printed = cJSON_Print(root);
            if (printed) {
                int tn = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
                if (tn > 0 && (size_t)tn < sizeof(tmp)) {
                    FILE *out = fopen(tmp, "wb");
                    if (out) {
                        size_t plen = strlen(printed);
                        bool ok = fwrite(printed, 1, plen, out) == plen && fclose(out) == 0;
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
                }
                free(printed);
            }
            cJSON_Delete(root);
        }
    }
#endif
    char json[128];
    bool inject_enabled = s_ai_enabled && s_ai_inject_mode;
    snprintf(json, sizeof(json),
             "{\"aiTranslate\":{\"enabled\":%s,\"prefetch\":false,\"textCapture\":%s}}",
             inject_enabled ? "true" : "false", s_ai_enabled ? "true" : "false");
    modifier_api_apply_live_action(json);
}

/* ---- Interactive Live Value / Character / Cheat / Encounter Editor ---- */
#ifdef cJSON__h
enum {
    LIVE_MAX_RES = 16,
    LIVE_MAX_CHARS = 64,
    LIVE_MAX_FIELDS = 12,
};

typedef struct {
    char action_key[32];
    char state_key[32];
    const char *zh;
    const char *ja;
    const char *en;
    int value;
    int step;
    int min_val;
    int max_val;
} LiveResEntry;

typedef struct {
    char key[24];
    int value;
    int step;
    int max_val;
} LiveCharField;

typedef struct {
    char name[64];
    char edit_key[24];
    char index_key[16];
    char scope_key[16];
    int index_val;
    int scope_val;
    bool has_scope;
    size_t field_count;
    LiveCharField fields[LIVE_MAX_FIELDS];
} LiveCharEntry;

static bool s_live_loaded = false;
static bool s_live_in_game = false;
static LiveResEntry s_live_res[LIVE_MAX_RES];
static size_t s_live_res_count = 0;
static size_t s_live_res_idx = 0;
static LiveCharEntry s_live_chars[LIVE_MAX_CHARS];
static size_t s_live_char_count = 0;
static size_t s_live_char_idx = 0;
static size_t s_live_field_idx = 0;
static size_t s_live_cheat_idx = 0;
static int s_r02_enc_rate = 100;
static char s_live_res_label[128];
static char s_live_char_label[128];
static char s_live_field_label[128];
static char s_live_cheat_label[128];

typedef struct {
    const char *code;
    const char *zh;
    const char *ja;
    const char *en;
} R10CheatPreset;

static const R10CheatPreset r10_cheat_presets[] = {
    {"whosyourdaddy", "无敌/秒杀 (whosyourdaddy)", "無敵/一撃 (whosyourdaddy)", "God / One-Hit (whosyourdaddy)"},
    {"血量全满", "部队血量全满", "部隊HP全回復", "Full Party HP"},
    {"重开", "重开本回合", "ターン再開", "Restart Turn"},
    {"打败哈尼王", "打败哈尼王", "ハニーキング撃破", "Defeat Hanny King"},
    {"111", "作弊码 111", "チート 111", "Cheat Code 111"},
    {"panzer", "坦克/战力强化 (panzer)", "戦力強化 (panzer)", "Power Boost (panzer)"},
    {"餐券10", "食券 +10", "食券 +10", "Food Tickets +10"},
    {"部队点数up10", "部队点数 +10", "部隊ポイント +10", "Party Points +10"},
    {"exp道具", "获得经验道具", "EXPアイテム入手", "Grant EXP Items"},
    {"难度up4", "难度 +4", "難易度 +4", "Difficulty +4"},
    {"4000flag200", "4000flag200", "4000flag200", "4000flag200"},
    {"1505flag1", "1505flag1", "1505flag1", "1505flag1"},
    {"1522flag1", "1522flag1", "1522flag1", "1522flag1"},
    {"2222flag0", "2222flag0", "2222flag0", "2222flag0"},
    {"2233flag0", "2233flag0", "2233flag0", "2233flag0"},
    {"梗概关闭", "关闭梗概提示", "あらすじ非表示", "Hide Summary"},
};

typedef struct {
    const char *game;
    const char *action_key;
    const char *state_key;
    const char *zh;
    const char *ja;
    const char *en;
    int step;
    int min_val;
    int max_val;
} LiveResSpec;

static const LiveResSpec live_res_specs[] = {
    {"rance10", "foodTicket", "foodTicket", "食券", "食券", "Food Tickets", 10, 0, 9999},
    {"rance10", "honor", "honor", "勋章", "勲章", "Honor", 100, 0, 999999},
    {"rance10", "friendPoint", "friendPoint", "好友点数", "フレンドP", "Friend Points", 100, 0, 999999},
    {"rance10", "totalExp", "totalExp", "总经验", "累計EXP", "Total EXP", 10000, 0, 99999999},
    {"rance10", "partyRank", "partyRank", "部队等级", "部隊ランク", "Party Rank", 1, 1, 999},
    {"rance10", "hannyZippo", "hannyZippo", "哈尼打火机", "ハニージッポ", "Hanny Zippo", 10, 0, 999},
    {"rance10", "rareLuck", "rareLuck", "稀有掉落运", "レア運", "Rare Luck", 10, 0, 999},
    {"rance10", "allStatusPer", "allStatusPer", "全属性倍率%", "全能力倍率%", "All Status %", 25, 100, 9999},
    {"dohnadohna", "ddMoney", "money", "资金", "資金", "Money", 100000, 0, 99999999},
    {"dohnadohna", "ddTp", "tp", "调教点 TP", "TP", "TP", 5, 0, 999},
    {"dohnadohna", "ddTpMax", "tpMax", "调教点上限", "最大TP", "Max TP", 5, 1, 999},
    {"evenicle", "evMoney", "money", "所持金", "所持金", "Money", 100000, 0, 99999999},
    {"eveniclerance", "evMoney", "money", "所持金", "所持金", "Money", 100000, 0, 99999999},
    {"eveniclegaiden", "evMoney", "money", "所持金", "所持金", "Money", 100000, 0, 99999999},
    {"evenicle2", "evMoney", "money", "所持金", "所持金", "Money", 100000, 0, 99999999},
    {"evenicle2rance", "evMoney", "money", "所持金", "所持金", "Money", 100000, 0, 99999999},
    {"sengokurance", "srGold", "gold", "军资金", "軍資金", "Gold", 10000, 0, 99999999},
    {"sengokurance", "srAp", "ap", "行动力", "行動力", "AP", 1, 0, 99},
    {"sengokurance", "srApMax", "apMax", "行动力上限", "最大行動力", "Max AP", 1, 1, 99},
    {"sengokurance", "srSatisfaction", "satisfaction", "满足度", "満足度", "Satisfaction", 50, 0, 9999},
    {"sengokurance", "srTroopLimit", "troopLimit", "兵力上限", "兵数上限", "Troop Limit", 500, 100, 99999},
    {"rance01", "r01Gold", "gold", "所持金", "所持金", "Gold", 10000, 0, 99999999},
    {"rance02", "r02Gold", "gold", "所持金", "所持金", "Gold", 10000, 0, 99999999},
    {"rance02", "r02Karma", "karma", "业障值", "カルマ", "Karma", 10, -9999, 9999},
    {"rance03", "r03Gold", "gold", "所持金", "所持金", "Gold", 10000, 0, 99999999},
    {"rance08", "r08Gold", "gold", "所持金", "所持金", "Gold", 10000, 0, 99999999},
    {"rance08", "r08Fame", "fame", "名声", "名声", "Fame", 100, 0, 999999},
    {"rance08", "r08FameMax", "fameMax", "名声上限", "最大名声", "Max Fame", 100, 0, 999999},
    {"rance09", "r09Gold", "gold", "所持金", "所持金", "Gold", 10000, 0, 99999999},
    {"rance09", "r09SeimaPoint", "seimaPoint", "圣魔点数", "聖魔P", "Seima Points", 100, 0, 99999},
    {"rance09", "r09SeimaStone", "seimaStone", "圣魔石", "聖魔石", "Seima Stones", 10, 0, 999},
};

static bool live_is_meta_field(const char *k)
{
    static const char *const meta[] = {
        "index", "target", "charIdx", "factionIdx", "scope", "id", "name",
        "joined", "rarity", "actionDone", "battleTroops", "expMax",
    };
    for (size_t i = 0; i < SDL_arraysize(meta); ++i)
        if (!strcmp(k, meta[i]))
            return true;
    return false;
}

static void live_append_char_group(const cJSON *root, const char *list_key,
                                   const char *edit_key, const char *index_key,
                                   const char *scope_key)
{
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, list_key);
    if (!cJSON_IsArray(arr))
        return;
    int seq = 0;
    const cJSON *el = NULL;
    cJSON_ArrayForEach(el, arr) {
        if (s_live_char_count >= LIVE_MAX_CHARS)
            break;
        if (!cJSON_IsObject(el)) {
            ++seq;
            continue;
        }
        LiveCharEntry *dst = &s_live_chars[s_live_char_count];
        memset(dst, 0, sizeof(*dst));
        const cJSON *jname = cJSON_GetObjectItemCaseSensitive(el, "name");
        if (cJSON_IsString(jname) && jname->valuestring && jname->valuestring[0])
            SDL_strlcpy(dst->name, jname->valuestring, sizeof(dst->name));
        else
            snprintf(dst->name, sizeof(dst->name), "#%d", seq + 1);
        SDL_strlcpy(dst->edit_key, edit_key, sizeof(dst->edit_key));
        SDL_strlcpy(dst->index_key, index_key, sizeof(dst->index_key));
        const cJSON *jidx = cJSON_GetObjectItemCaseSensitive(el, index_key);
        if (!cJSON_IsNumber(jidx))
            jidx = cJSON_GetObjectItemCaseSensitive(el, "index");
        dst->index_val = cJSON_IsNumber(jidx) ? jidx->valueint : seq;
        if (scope_key && *scope_key) {
            SDL_strlcpy(dst->scope_key, scope_key, sizeof(dst->scope_key));
            const cJSON *jsc = cJSON_GetObjectItemCaseSensitive(el, scope_key);
            dst->scope_val = cJSON_IsNumber(jsc) ? jsc->valueint : 0;
            dst->has_scope = true;
        }
        const cJSON *child = el->child;
        while (child && dst->field_count < LIVE_MAX_FIELDS) {
            if (child->string && cJSON_IsNumber(child) && !live_is_meta_field(child->string)) {
                LiveCharField *f = &dst->fields[dst->field_count++];
                SDL_strlcpy(f->key, child->string, sizeof(f->key));
                f->value = child->valueint;
                bool is_big = !strcmp(f->key, "exp") || !strcmp(f->key, "hp") || !strcmp(f->key, "hpMax") ||
                              !strcmp(f->key, "troops") || !strcmp(f->key, "troopsMax");
                f->step = is_big ? 100 : 10;
                f->max_val = is_big ? 999999 : 9999;
            }
            child = child->next;
        }
        if (dst->field_count > 0)
            ++s_live_char_count;
        ++seq;
    }
}

static void live_reset_cache(void)
{
    s_live_loaded = false;
    s_live_in_game = false;
    s_live_res_count = 0;
    s_live_char_count = 0;
}

static void live_ensure_loaded(void)
{
    if (s_live_loaded)
        return;
    s_live_loaded = true;
    s_live_in_game = false;
    s_live_res_count = 0;
    s_live_char_count = 0;
    const char *game = modifier_api_current_game();
    if (!game || !*game)
        return;
    char *json = modifier_api_get_live_state_json();
    if (!json)
        return;
    cJSON *root = cJSON_Parse(json);
    free(json);
    if (!root)
        return;
    s_live_in_game = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "inGame"));
    if (!s_live_in_game) {
        cJSON_Delete(root);
        return;
    }
    const cJSON *enc = cJSON_GetObjectItemCaseSensitive(root, "encountRate");
    if (cJSON_IsNumber(enc))
        s_r02_enc_rate = enc->valueint;

    /* 1. Populate C-verified resources for current game */
    for (size_t i = 0; i < SDL_arraysize(live_res_specs) && s_live_res_count < LIVE_MAX_RES; ++i) {
        if (strcmp(game, live_res_specs[i].game) != 0)
            continue;
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, live_res_specs[i].state_key);
        if (!cJSON_IsNumber(v))
            continue;
        LiveResEntry *dst = &s_live_res[s_live_res_count++];
        SDL_strlcpy(dst->action_key, live_res_specs[i].action_key, sizeof(dst->action_key));
        SDL_strlcpy(dst->state_key, live_res_specs[i].state_key, sizeof(dst->state_key));
        dst->zh = live_res_specs[i].zh;
        dst->ja = live_res_specs[i].ja;
        dst->en = live_res_specs[i].en;
        dst->value = v->valueint;
        dst->step = live_res_specs[i].step;
        dst->min_val = live_res_specs[i].min_val;
        dst->max_val = live_res_specs[i].max_val;
    }
    if (s_live_res_count == 0) {
        static const struct { const char *k; const char *zh; const char *ja; const char *en; int step; } generic_res[] = {
            {"gold", "金钱", "ゴールド", "Gold", 10000},
            {"money", "资金", "所持金", "Money", 10000},
            {"resource", "资源", "資源", "Resource", 10000},
            {"technology", "科技", "技術", "Technology", 1000},
            {"ap", "行动力", "行動力", "AP", 5},
            {"turn", "回合", "ターン", "Turn", 1},
            {"luck", "幸运", "運", "Luck", 10},
        };
        for (size_t i = 0; i < SDL_arraysize(generic_res) && s_live_res_count < LIVE_MAX_RES; ++i) {
            const cJSON *v = cJSON_GetObjectItemCaseSensitive(root, generic_res[i].k);
            if (!cJSON_IsNumber(v))
                continue;
            LiveResEntry *dst = &s_live_res[s_live_res_count++];
            SDL_strlcpy(dst->action_key, generic_res[i].k, sizeof(dst->action_key));
            SDL_strlcpy(dst->state_key, generic_res[i].k, sizeof(dst->state_key));
            dst->zh = generic_res[i].zh;
            dst->ja = generic_res[i].ja;
            dst->en = generic_res[i].en;
            dst->value = v->valueint;
            dst->step = generic_res[i].step;
            dst->min_val = 0;
            dst->max_val = 99999999;
        }
    }

    /* 2. Populate C-verified character / general / worker arrays */
    live_append_char_group(root, "ddPlayers", "ddPlayerEdit", "target", NULL);
    live_append_char_group(root, "ddWorkers", "ddWorkerEdit", "index", "scope");
    live_append_char_group(root, "evCharacters", "evCharEdit", "target", NULL);
    live_append_char_group(root, "srCharacters", "srCharEdit", "charIdx", "factionIdx");
    live_append_char_group(root, "r02Characters", "r02CharEdit", "target", NULL);
    live_append_char_group(root, "r03Characters", "r03CharEdit", "target", NULL);
    live_append_char_group(root, "r08Characters", "r08CharEdit", "target", NULL);
    live_append_char_group(root, "r09Characters", "r09CharEdit", "target", NULL);
    live_append_char_group(root, "exCharacters", "exCharEdit", "target", NULL);

    if (s_live_res_idx >= s_live_res_count) s_live_res_idx = 0;
    if (s_live_char_idx >= s_live_char_count) s_live_char_idx = 0;
    if (s_live_char_count > 0 && s_live_field_idx >= s_live_chars[s_live_char_idx].field_count)
        s_live_field_idx = 0;
    cJSON_Delete(root);
}
#endif

static bool sr_menu_item_matches_cat(const SrMenuItem *it, int cat)
{
    if (!it)
        return false;
    if (it->is_mod_item)
        return cat == 5 ? (it->count > 0) : true;
    switch (cat) {
    case 1: return it->type == 1;
    case 2: return it->type == 2;
    case 3: return it->type == 3;
    case 4: return it->type == 9;
    case 5: return it->count > 0;
    default: return true;
    }
}

static const char *sr_menu_cat_label(SwitchMenuLang lang, int cat)
{
    switch (cat) {
    case 1: return switch_menu_tr_lang(lang, "消耗品", "消費", "Consumables");
    case 2: return switch_menu_tr_lang(lang, "可装备", "装備", "Equippable");
    case 3: return switch_menu_tr_lang(lang, "固定装备", "固定装備", "Fixed");
    case 4: return switch_menu_tr_lang(lang, "事件物品", "イベント", "Event");
    case 5: return switch_menu_tr_lang(lang, "已持有", "所持中", "Owned");
    default: return switch_menu_tr_lang(lang, "全部", "すべて", "All");
    }
}

static void sr_menu_reset_cache(void)
{
    s_sr_items_loaded = false;
    s_sr_item_count = 0;
    s_sr_pending_give_consumables = false;
    s_sr_pending_give_equips = false;
}

static bool sr_menu_ensure_items_loaded(void)
{
    if (s_sr_items_loaded)
        return s_sr_item_count > 0;
    s_sr_item_count = 0;
    char *json = modifier_api_get_live_state_json();
    if (!json)
        return false;
    cJSON *root = cJSON_Parse(json);
    free(json);
    if (!root)
        return false;
    if (!cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "inGame"))) {
        cJSON_Delete(root);
        return false;
    }
    const cJSON *sr_arr = cJSON_GetObjectItemCaseSensitive(root, "srItems");
    const cJSON *mod_arr = cJSON_GetObjectItemCaseSensitive(root, "modItems");
    bool reading_mod = !cJSON_IsArray(sr_arr) && cJSON_IsArray(mod_arr);
    const cJSON *arr = reading_mod ? mod_arr : sr_arr;
    if (cJSON_IsArray(arr)) {
        int seq_id = 1;
        const cJSON *el = NULL;
        cJSON_ArrayForEach(el, arr) {
            if (s_sr_item_count >= SR_MENU_MAX_ITEMS)
                break;
            if (!cJSON_IsObject(el))
                continue;
            const cJSON *jid = cJSON_GetObjectItemCaseSensitive(el, "itemId");
            const cJSON *jmod_id = cJSON_GetObjectItemCaseSensitive(el, "id");
            const cJSON *jname = cJSON_GetObjectItemCaseSensitive(el, "name");
            if (!cJSON_IsString(jname) || !jname->valuestring || !jname->valuestring[0])
                continue;
            if (reading_mod && (!cJSON_IsString(jmod_id) || !jmod_id->valuestring || !jmod_id->valuestring[0]))
                continue;
            if (!reading_mod && (!cJSON_IsNumber(jid) || jid->valueint < 1))
                continue;
            const cJSON *jtype = cJSON_GetObjectItemCaseSensitive(el, "type");
            const cJSON *jcnt = cJSON_GetObjectItemCaseSensitive(el, "count");
            const cJSON *jmax = cJSON_GetObjectItemCaseSensitive(el, "maxCount");
            const cJSON *jstack = cJSON_GetObjectItemCaseSensitive(el, "stackable");
            const cJSON *jowner = cJSON_GetObjectItemCaseSensitive(el, "owner");
            SrMenuItem *dst = &s_sr_items[s_sr_item_count++];
            memset(dst, 0, sizeof(*dst));
            dst->is_mod_item = reading_mod;
            dst->item_id = reading_mod ? seq_id++ : jid->valueint;
            if (reading_mod)
                SDL_strlcpy(dst->mod_id, jmod_id->valuestring, sizeof(dst->mod_id));
            dst->type = cJSON_IsNumber(jtype) ? jtype->valueint : 0;
            dst->count = cJSON_IsNumber(jcnt) ? jcnt->valueint : 0;
            dst->stackable = cJSON_IsBool(jstack)
                ? cJSON_IsTrue(jstack)
                : (reading_mod || dst->type == 1 || (dst->item_id == 5 && dst->type == 9));
            dst->max_count = (cJSON_IsNumber(jmax) && jmax->valueint > 0) ? jmax->valueint : (dst->stackable ? 99 : 1);
            SDL_strlcpy(dst->name, jname->valuestring, sizeof(dst->name));
            if (cJSON_IsString(jowner) && jowner->valuestring)
                SDL_strlcpy(dst->owner, jowner->valuestring, sizeof(dst->owner));
        }
    }
    cJSON_Delete(root);
    s_sr_items_loaded = s_sr_item_count > 0;
    return s_sr_item_count > 0;
}

static size_t sr_menu_find_selected(size_t *filtered_pos_out, size_t *filtered_total_out)
{
    size_t total = 0;
    size_t first_idx = s_sr_item_count;
    size_t match_idx = s_sr_item_count;
    size_t match_pos = 0;
    for (size_t i = 0; i < s_sr_item_count; ++i) {
        if (!sr_menu_item_matches_cat(&s_sr_items[i], s_sr_item_cat))
            continue;
        if (first_idx == s_sr_item_count)
            first_idx = i;
        if (s_sr_items[i].item_id == s_sr_selected_id) {
            match_idx = i;
            match_pos = total;
        }
        ++total;
    }
    if (filtered_total_out)
        *filtered_total_out = total;
    if (match_idx < s_sr_item_count) {
        if (filtered_pos_out)
            *filtered_pos_out = match_pos;
        return match_idx;
    }
    if (first_idx < s_sr_item_count) {
        s_sr_selected_id = s_sr_items[first_idx].item_id;
        if (filtered_pos_out)
            *filtered_pos_out = 0;
        return first_idx;
    }
    s_sr_selected_id = -1;
    if (filtered_pos_out)
        *filtered_pos_out = 0;
    return s_sr_item_count;
}

static void sr_menu_step_selection(int direction)
{
    uint16_t indices[SR_MENU_MAX_ITEMS];
    size_t n = 0;
    size_t cur_pos = 0;
    for (size_t i = 0; i < s_sr_item_count; ++i) {
        if (!sr_menu_item_matches_cat(&s_sr_items[i], s_sr_item_cat))
            continue;
        if (s_sr_items[i].item_id == s_sr_selected_id)
            cur_pos = n;
        indices[n++] = i;
    }
    if (n == 0) {
        s_sr_selected_id = -1;
        return;
    }
    int delta = (direction < 0) ? -1 : 1;
    size_t next_pos = (size_t)(((int)cur_pos + delta + (int)n) % (int)n);
    s_sr_selected_id = s_sr_items[indices[next_pos]].item_id;
}

static void sr_menu_dispatch_dirty_edits(const SrMenuItem *last_edited)
{
    size_t dirty_cnt = 0;
    for (size_t i = 0; i < s_sr_item_count; ++i) {
        if (s_sr_items[i].dirty)
            ++dirty_cnt;
    }
    bool has_batch = s_sr_pending_give_consumables || s_sr_pending_give_equips;
    if (!has_batch && dirty_cnt <= 1 && last_edited) {
        cJSON *single = cJSON_CreateObject();
        cJSON *inner = cJSON_CreateObject();
        if (single && inner) {
            if (last_edited->is_mod_item) {
                cJSON_AddStringToObject(inner, "id", last_edited->mod_id);
                cJSON_AddNumberToObject(inner, "count", last_edited->count);
                cJSON_AddItemToObject(single, "modItemEdit", inner);
            } else {
                cJSON_AddNumberToObject(inner, "itemId", last_edited->item_id);
                cJSON_AddNumberToObject(inner, "count", last_edited->count);
                cJSON_AddItemToObject(single, "srItemEdit", inner);
            }
            char *printed = cJSON_PrintUnformatted(single);
            if (printed) {
                modifier_api_apply_live_action(printed);
                free(printed);
            }
        } else {
            cJSON_Delete(inner);
        }
        cJSON_Delete(single);
        return;
    }
    cJSON *root = cJSON_CreateObject();
    if (!root)
        return;
    if (s_sr_pending_give_consumables)
        cJSON_AddBoolToObject(root, "srGiveAllConsumables", true);
    if (s_sr_pending_give_equips)
        cJSON_AddBoolToObject(root, "srGiveAllEquips", true);
    if (dirty_cnt > 0) {
        cJSON *arr = cJSON_CreateArray();
        if (arr) {
            for (size_t i = 0; i < s_sr_item_count; ++i) {
                if (!s_sr_items[i].dirty)
                    continue;
                cJSON *e = cJSON_CreateObject();
                if (!e)
                    continue;
                if (s_sr_items[i].is_mod_item)
                    cJSON_AddStringToObject(e, "id", s_sr_items[i].mod_id);
                else
                    cJSON_AddNumberToObject(e, "itemId", s_sr_items[i].item_id);
                cJSON_AddNumberToObject(e, "count", s_sr_items[i].count);
                cJSON_AddItemToArray(arr, e);
            }
            cJSON_AddItemToObject(root, (s_sr_item_count > 0 && s_sr_items[0].is_mod_item) ? "modItemEdits" : "srItemEdits", arr);
        }
    }
    char *printed = cJSON_PrintUnformatted(root);
    if (printed) {
        modifier_api_apply_live_action(printed);
        free(printed);
    }
    cJSON_Delete(root);
}

static size_t sr_menu_append_item_rows(SwitchMenuLang lang, SwitchMenuRow *rows, size_t count)
{
    if (count + 3 > SWITCH_MENU_ROWS || !sr_menu_ensure_items_loaded())
        return count;

    rows[count] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "自选物品 · 分类", "アイテム選択 · 分類", "Item Picker: Category"),
        .action = SR_ITEM_FILTER,
        .adjustable = true,
    };
    SDL_strlcpy(rows[count].value, sr_menu_cat_label(lang, s_sr_item_cat), sizeof(rows[count].value));
    ++count;

    size_t pos = 0, total = 0;
    size_t sel = sr_menu_find_selected(&pos, &total);
    if (sel < s_sr_item_count && total > 0) {
        const SrMenuItem *it = &s_sr_items[sel];
        if (it->count > 0 && it->owner[0]) {
            snprintf(s_sr_item_select_label, sizeof(s_sr_item_select_label), "#%d %s (%s)",
                     it->item_id, it->name, it->owner);
        } else {
            snprintf(s_sr_item_select_label, sizeof(s_sr_item_select_label), "#%d %s",
                     it->item_id, it->name);
        }
        rows[count] = (SwitchMenuRow){
            .label = s_sr_item_select_label,
            .action = SR_ITEM_SELECT,
            .adjustable = true,
        };
        snprintf(rows[count].value, sizeof(rows[count].value), "%zu/%zu", pos + 1, total);
        ++count;

        rows[count] = (SwitchMenuRow){
            .label = it->stackable
                ? switch_menu_tr_lang(lang, "物品数量 (左右±1 / 确认99)", "アイテム個数 (左右±1 / 決定99)", "Item Count (-/+ or OK=99)")
                : switch_menu_tr_lang(lang, "持有状态 (切换获得/移除)", "所持状態 (入手/削除切替)", "Item Status (Give/Remove)"),
            .action = SR_ITEM_EDIT,
            .adjustable = true,
        };
        if (it->count <= 0)
            SDL_strlcpy(rows[count].value, switch_menu_tr_lang(lang, "未持有", "未所持", "None"), sizeof(rows[count].value));
        else if (it->stackable)
            snprintf(rows[count].value, sizeof(rows[count].value), "x%d", it->count);
        else
            SDL_strlcpy(rows[count].value, switch_menu_tr_lang(lang, "已持有", "所持中", "Owned"), sizeof(rows[count].value));
        ++count;
    } else {
        rows[count] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "当前分类无物品", "該当アイテムなし", "No items in category"),
            .action = SR_ITEM_FILTER,
            .adjustable = true,
        };
        SDL_strlcpy(rows[count].value, "0/0", sizeof(rows[count].value));
        ++count;
    }
    return count;
}

static const LiveLocks *current_locks(void)
{
    const char *game = modifier_api_current_game();
    for (size_t i = 0; i < SDL_arraysize(supported_locks); ++i) {
        if (!strcmp(game, supported_locks[i].game))
            return &supported_locks[i];
    }
    return NULL;
}

static bool save_display(int font, int scrollbar)
{
    if (!display_path[0])
        return false;
    char *tmp = NULL;
    FILE *fp = atomic_save_open(display_path, "wb", &tmp);
    if (!fp)
        return false;
    if (fprintf(fp, "{\"version\":1,\"font\":%d,\"scrollbar\":%d}\n", font, scrollbar) < 0) {
        atomic_save_abort(fp, tmp);
        return false;
    }
    return atomic_save_commit(fp, display_path, tmp, false);
}

void switch_menu4_load_display(const char *save_dir)
{
    display_path[0] = 0;
    if (!save_dir || !*save_dir)
        return;
    int length = snprintf(display_path, sizeof(display_path), "%s/.alicehub-display.json", save_dir);
    if (length < 0 || (size_t)length >= sizeof(display_path)) {
        display_path[0] = 0;
        return;
    }
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
    const char *launcher_scale = getenv("XSYS4_LAUNCHER_UI_SCALE");
    if (launcher_scale && strcmp(launcher_scale, "1") == 0)
        return;
#endif
    int env_font_pct = 0;
    const char *env_font = getenv("XSYS4_FONT_SCALE");
    if (env_font && env_font[0]) {
        char *end = NULL;
        long v = strtol(env_font, &end, 10);
        if (end != env_font && v > 0 && v <= 1000) {
            if (v < 75) v = 75;
            if (v > 160) v = 160;
            env_font_pct = (int)v;
        }
    }
    FILE *fp = fopen(display_path, "rb");
    if (!fp) {
        if (env_font_pct > 0)
            modifier_api_set_ui_scale(env_font_pct, 100);
        return;
    }
    char buf[128];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    bool complete = feof(fp) && !ferror(fp);
    fclose(fp);
    if (!complete) {
        if (env_font_pct > 0)
            modifier_api_set_ui_scale(env_font_pct, 100);
        return;
    }
    buf[len] = 0;
    cJSON *config = cJSON_ParseWithOpts(buf, NULL, true);
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(config, "version");
    const cJSON *font = cJSON_GetObjectItemCaseSensitive(config, "font");
    const cJSON *scrollbar = cJSON_GetObjectItemCaseSensitive(config, "scrollbar");
    if (cJSON_IsNumber(version) && version->valuedouble == 1 &&
        cJSON_IsNumber(font) && font->valuedouble >= 75 && font->valuedouble <= 160 &&
        cJSON_IsNumber(scrollbar) && scrollbar->valuedouble >= 75 && scrollbar->valuedouble <= 300) {
        int eff_font = env_font_pct > 0 ? env_font_pct : font->valueint;
        modifier_api_set_ui_scale(eff_font, scrollbar->valueint);
    } else if (env_font_pct > 0) {
        modifier_api_set_ui_scale(env_font_pct, 100);
    }
    cJSON_Delete(config);
}

static int next_scale(int current, int direction, const int *steps, size_t count)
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

bool modifier_api_set_upscaler_json(const char *json);
#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
__attribute__((weak)) bool modifier_api_set_upscaler_json(const char *json)
{
    (void)json;
    modifier_api_reload_upscaler();
    return true;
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

static const char *upscaler_label(HubUpscaler mode)
{
    return upscaler_label_lang(mode, switch_menu_current_lang());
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
    char json[64];
    snprintf(json, sizeof(json), "{\"mode\":\"%s\"}", val);
    modifier_api_set_upscaler_json(json);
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
        SDL_strlcpy(rows[0].value, modifier_api_get_ctrl_skip() ? on_str : off_str, sizeof(rows[0].value));
        rows[1] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "游戏倍速", "ゲーム速度", "Game speed"),
            .action = GAME_SPEED, .adjustable = true, .role = SWITCH_MENU_ROW_SPEED
        };
        snprintf(rows[1].value, sizeof(rows[1].value), "%d%%", modifier_api_get_game_speed());
        rows[2] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "文字缩放 (Parts UI)", "文字サイズ (Parts UI)", "Text scale (Parts UI)"),
            .action = FONT_SCALE, .adjustable = true
        };
        snprintf(rows[2].value, sizeof(rows[2].value), "%d%%", modifier_api_get_font_scale());
        rows[3] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "滚动条缩放 (Parts UI)", "スクロールバー拡大 (Parts UI)", "Scrollbar scale (Parts UI)"),
            .action = SCROLLBAR_SCALE, .adjustable = true
        };
        snprintf(rows[3].value, sizeof(rows[3].value), "%d%%", modifier_api_get_scrollbar_scale());
        rows[4] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "画面超分", "画面アップスケール", "Image upscaling"),
            .action = UPSCALER, .adjustable = true
        };
        SDL_strlcpy(rows[4].value, upscaler_label(current_upscaler_mode()), sizeof(rows[4].value));
        rows[5] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "重启游戏", "ゲームを再起動", "Restart game"),
            .action = RESTART_GAME, .confirm = true, .close_after = true, .role = SWITCH_MENU_ROW_RESTART
        };
        SDL_strlcpy(rows[5].value, switch_menu_tr_lang(lang, "重启", "再起動", "Reset"), sizeof(rows[5].value));
        rows[6] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "关闭游戏", "ゲームを終了", "Close game"),
            .action = CLOSE_GAME, .confirm = true, .close_after = true
        };
        SDL_strlcpy(rows[6].value, switch_menu_tr_lang(lang, "关闭", "終了", "Close"), sizeof(rows[6].value));
        return 7;
    }
    const LiveLocks *locks = current_locks();
    if (!locks)
        return 0;
    int mask = modifier_api_get_game_lock_mask(locks->game) ^ locks->inverted;
    size_t count = 0;
    for (size_t i = 0; i < SDL_arraysize(locks->labels) && locks->labels[i]; ++i) {
        if (!strcmp(locks->game, "rance10") && i == STREAMER_BIT && !modifier_api_has_streamer_mode())
            continue;
        bool enabled = (mask & (1 << i)) != 0;
        bool high_risk = (locks->high_risk & (1u << i)) != 0;
        rows[count] = (SwitchMenuRow){
            .label = sys4_tr_mod(lang, locks->labels[i]),
            .action = LOCK_BASE + (int)i,
            .adjustable = true,
            .confirm = high_risk && !enabled,
        };
        SDL_strlcpy(rows[count].value, enabled ? on_str : off_str, sizeof(rows[count].value));
        ++count;
    }
    const LiveGameActions *acts = find_actions(locks->game);
    const char *run_str = switch_menu_tr_lang(lang, "执行", "実行", "Run");
    for (size_t i = 0; acts && i < SDL_arraysize(acts->actions) && acts->actions[i].label; ++i) {
        if (count >= SWITCH_MENU_ROWS)
            break;
        rows[count] = (SwitchMenuRow){
            .label = sys4_tr_mod(lang, acts->actions[i].label),
            .action = ACTION_BASE + (int)i,
            .adjustable = false,
            .confirm = acts->actions[i].confirm,
        };
        SDL_strlcpy(rows[count].value, run_str, sizeof(rows[count].value));
        ++count;
    }
#ifdef cJSON__h
    if (!strcmp(locks->game, "sengokurance") ||
        !strcmp(locks->game, "dohnadohna") ||
        !strcmp(locks->game, "evenicle") ||
        !strcmp(locks->game, "eveniclerance") ||
        !strcmp(locks->game, "eveniclegaiden") ||
        !strcmp(locks->game, "evenicle2") ||
        !strcmp(locks->game, "evenicle2rance") ||
        !strcmp(locks->game, "rance01") ||
        !strcmp(locks->game, "rance03") ||
        !strcmp(locks->game, "rance10"))
        count = sr_menu_append_item_rows(lang, rows, count);
#endif
    return count;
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

static void format_slot_time(double ts_ms, char out[32], SwitchMenuLang lang)
{
    const char *saved_str = switch_menu_tr_lang(lang, "已保存", "保存済み", "Saved");
    if (ts_ms <= 0.0) {
        SDL_strlcpy(out, saved_str, 32);
        return;
    }
    time_t secs = (time_t)(ts_ms / 1000.0);
    struct tm tm_buf;
    bool ok = false;
#ifdef _WIN32
    ok = (localtime_s(&tm_buf, &secs) == 0);
#else
    ok = (localtime_r(&secs, &tm_buf) != NULL);
#endif
    if (!ok || strftime(out, 32, "%m-%d %H:%M", &tm_buf) == 0)
        SDL_strlcpy(out, saved_str, 32);
}

typedef struct {
    bool exists;
    bool compatible;
    double timestamp_ms;
    char thumb_path[512];
} QuickSaveSlotInfo;

static bool load_quicksave_slots(QuickSaveSlotInfo slots[QUICKSAVE_MAX_SLOTS])
{
    memset(slots, 0, sizeof(QuickSaveSlotInfo) * QUICKSAVE_MAX_SLOTS);
    char *json = quicksave_list_json();
    if (!json)
        return false;
    cJSON *root = cJSON_Parse(json);
    free(json);
    if (!root)
        return false;
    const cJSON *supported = cJSON_GetObjectItemCaseSensitive(root, "supported");
    bool ok = cJSON_IsTrue(supported);
    const cJSON *arr = cJSON_GetObjectItemCaseSensitive(root, "slots");
    if (ok && cJSON_IsArray(arr)) {
        const cJSON *item = NULL;
        cJSON_ArrayForEach(item, arr) {
            const cJSON *slot_j = cJSON_GetObjectItemCaseSensitive(item, "slot");
            if (!cJSON_IsNumber(slot_j))
                continue;
            int slot = slot_j->valueint;
            if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS)
                continue;
            QuickSaveSlotInfo *info = &slots[slot - 1];
            info->exists = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "exists"));
            info->compatible = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, "compatible"));
            const cJSON *ts = cJSON_GetObjectItemCaseSensitive(item, "timestampMs");
            info->timestamp_ms = cJSON_IsNumber(ts) ? ts->valuedouble : 0.0;
            const cJSON *thumb = cJSON_GetObjectItemCaseSensitive(item, "thumbnailPath");
            if (cJSON_IsString(thumb) && thumb->valuestring && thumb->valuestring[0])
                SDL_strlcpy(info->thumb_path, thumb->valuestring, sizeof(info->thumb_path));
        }
    }
    cJSON_Delete(root);
    return ok;
}

static size_t quicksave_picker_slots(void *context,
                                     SwitchMenuQuickSaveSlot slots[SWITCH_MENU_QUICKSAVE_SLOTS],
                                     bool *movie_playing_out)
{
    (void)context;
    if (movie_playing_out)
        *movie_playing_out = modifier_api_is_movie_playing();
    QuickSaveSlotInfo raw[QUICKSAVE_MAX_SLOTS];
    if (!load_quicksave_slots(raw))
        return 0;
    size_t limit = QUICKSAVE_MAX_SLOTS < SWITCH_MENU_QUICKSAVE_SLOTS
        ? QUICKSAVE_MAX_SLOTS : SWITCH_MENU_QUICKSAVE_SLOTS;
    for (size_t i = 0; i < limit; ++i) {
        slots[i] = (SwitchMenuQuickSaveSlot){
            .slot = (int)(i + 1),
            .exists = raw[i].exists,
            .compatible = raw[i].compatible,
            .timestamp_ms = raw[i].timestamp_ms,
        };
        SDL_strlcpy(slots[i].thumb_path, raw[i].thumb_path, sizeof(slots[i].thumb_path));
    }
    return limit;
}

static bool perform_quicksave_op(SwitchMenuQuickSaveOp op, int slot, char *status,
                                 bool *close_after_out)
{
    if (close_after_out)
        *close_after_out = false;
    SwitchMenuLang lang = switch_menu_current_lang();
    if (slot < 1 || slot > QUICKSAVE_MAX_SLOTS)
        return false;

    if (op == SWITCH_MENU_QS_DELETE) {
        char *res = quicksave_delete_json(slot);
        bool ok = false;
        if (res) {
            cJSON *root = cJSON_Parse(res);
            ok = root && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "ok"));
            cJSON_Delete(root);
            free(res);
        }
        if (ok) {
            if (lang == SWITCH_MENU_LANG_ZH)
                snprintf(status, SWITCH_MENU_STATUS, "已删除即时存档槽位 %d。", slot);
            else if (lang == SWITCH_MENU_LANG_JA)
                snprintf(status, SWITCH_MENU_STATUS, "クイックセーブスロット %d を削除しました。", slot);
            else
                snprintf(status, SWITCH_MENU_STATUS, "Deleted quick save slot %d.", slot);
        } else {
            if (lang == SWITCH_MENU_LANG_ZH)
                snprintf(status, SWITCH_MENU_STATUS, "无法删除槽位 %d。", slot);
            else if (lang == SWITCH_MENU_LANG_JA)
                snprintf(status, SWITCH_MENU_STATUS, "スロット %d を削除できませんでした。", slot);
            else
                snprintf(status, SWITCH_MENU_STATUS, "Couldn't delete slot %d.", slot);
        }
        return ok;
    }

    if (modifier_api_is_movie_playing()) {
        snprintf(status, SWITCH_MENU_STATUS, "%s",
                 switch_menu_tr_lang(lang,
                                     "视频播放期间无法即时存档。",
                                     "動画再生中は利用できません。",
                                     "Unavailable during movie playback."));
        return false;
    }

    if (op == SWITCH_MENU_QS_LOAD) {
        QuickSaveSlotInfo slots[QUICKSAVE_MAX_SLOTS];
        if (!load_quicksave_slots(slots) || !slots[slot - 1].exists) {
            if (lang == SWITCH_MENU_LANG_ZH)
                snprintf(status, SWITCH_MENU_STATUS, "槽位 %d 为空。", slot);
            else if (lang == SWITCH_MENU_LANG_JA)
                snprintf(status, SWITCH_MENU_STATUS, "スロット %d は空です。", slot);
            else
                snprintf(status, SWITCH_MENU_STATUS, "Slot %d is empty.", slot);
            return false;
        }
        if (!slots[slot - 1].compatible) {
            if (lang == SWITCH_MENU_LANG_ZH)
                snprintf(status, SWITCH_MENU_STATUS, "槽位 %d 与当前游戏版本不匹配。", slot);
            else if (lang == SWITCH_MENU_LANG_JA)
                snprintf(status, SWITCH_MENU_STATUS, "スロット %d は現在のゲームと一致しません。", slot);
            else
                snprintf(status, SWITCH_MENU_STATUS, "Slot %d does not match this game build.", slot);
            return false;
        }
        char err[64] = {0};
        if (quicksave_enqueue_async(true, slot, err, sizeof(err))) {
            if (lang == SWITCH_MENU_LANG_ZH)
                snprintf(status, SWITCH_MENU_STATUS, "正在读取即时存档槽位 %d…", slot);
            else if (lang == SWITCH_MENU_LANG_JA)
                snprintf(status, SWITCH_MENU_STATUS, "スロット %d を読み込み中…", slot);
            else
                snprintf(status, SWITCH_MENU_STATUS, "Loading quick save slot %d...", slot);
            if (close_after_out)
                *close_after_out = true;
            return true;
        }
        const char *reason = err[0] ? err : switch_menu_tr_lang(lang, "正忙", "処理中", "busy");
        if (lang == SWITCH_MENU_LANG_ZH)
            snprintf(status, SWITCH_MENU_STATUS, "即时读档失败：%s", reason);
        else if (lang == SWITCH_MENU_LANG_JA)
            snprintf(status, SWITCH_MENU_STATUS, "クイックロード失敗：%s", reason);
        else
            snprintf(status, SWITCH_MENU_STATUS, "Quick load failed: %s", reason);
        return false;
    }

    if (op == SWITCH_MENU_QS_SAVE) {
        char err[64] = {0};
        if (quicksave_enqueue_async(false, slot, err, sizeof(err))) {
            if (lang == SWITCH_MENU_LANG_ZH)
                snprintf(status, SWITCH_MENU_STATUS, "正在保存即时存档槽位 %d…", slot);
            else if (lang == SWITCH_MENU_LANG_JA)
                snprintf(status, SWITCH_MENU_STATUS, "スロット %d に保存中…", slot);
            else
                snprintf(status, SWITCH_MENU_STATUS, "Saving quick save slot %d...", slot);
            if (close_after_out)
                *close_after_out = true;
            return true;
        }
        const char *reason = err[0] ? err : switch_menu_tr_lang(lang, "正忙", "処理中", "busy");
        if (lang == SWITCH_MENU_LANG_ZH)
            snprintf(status, SWITCH_MENU_STATUS, "即时存档失败：%s", reason);
        else if (lang == SWITCH_MENU_LANG_JA)
            snprintf(status, SWITCH_MENU_STATUS, "クイックセーブ失敗：%s", reason);
        else
            snprintf(status, SWITCH_MENU_STATUS, "Quick save failed: %s", reason);
        return false;
    }

    return false;
}

static bool quicksave_picker_action(void *context, SwitchMenuQuickSaveOp op, int slot,
                                    char status[SWITCH_MENU_STATUS], bool *close_after_out)
{
    (void)context;
    return perform_quicksave_op(op, slot, status, close_after_out);
}

static bool quicksave_picker_supported(void *context)
{
    (void)context;
    return true;
}

static size_t page_options(void *context, SwitchMenuPage page, SwitchMenuRow *rows)
{
    (void)context;
    SwitchMenuLang lang = switch_menu_current_lang();
    if (page == SWITCH_MENU_PAGE_QUICKSAVE) {
        static const char *const save_labels[3][QUICKSAVE_MAX_SLOTS] = {
            {"Save slot 1", "Save slot 2", "Save slot 3", "Save slot 4", "Save slot 5",
             "Save slot 6", "Save slot 7", "Save slot 8", "Save slot 9", "Save slot 10"},
            {"スロット 1 保存", "スロット 2 保存", "スロット 3 保存", "スロット 4 保存", "スロット 5 保存",
             "スロット 6 保存", "スロット 7 保存", "スロット 8 保存", "スロット 9 保存", "スロット 10 保存"},
            {"保存槽位 1", "保存槽位 2", "保存槽位 3", "保存槽位 4", "保存槽位 5",
             "保存槽位 6", "保存槽位 7", "保存槽位 8", "保存槽位 9", "保存槽位 10"},
        };
        static const char *const load_labels[3][QUICKSAVE_MAX_SLOTS] = {
            {"Load slot 1", "Load slot 2", "Load slot 3", "Load slot 4", "Load slot 5",
             "Load slot 6", "Load slot 7", "Load slot 8", "Load slot 9", "Load slot 10"},
            {"スロット 1 読込", "スロット 2 読込", "スロット 3 読込", "スロット 4 読込", "スロット 5 読込",
             "スロット 6 読込", "スロット 7 読込", "スロット 8 読込", "スロット 9 読込", "スロット 10 読込"},
            {"读取槽位 1", "读取槽位 2", "读取槽位 3", "读取槽位 4", "读取槽位 5",
             "读取槽位 6", "读取槽位 7", "读取槽位 8", "读取槽位 9", "读取槽位 10"},
        };
        static const char *const del_labels[3][QUICKSAVE_MAX_SLOTS] = {
            {"Delete slot 1", "Delete slot 2", "Delete slot 3", "Delete slot 4", "Delete slot 5",
             "Delete slot 6", "Delete slot 7", "Delete slot 8", "Delete slot 9", "Delete slot 10"},
            {"スロット 1 削除", "スロット 2 削除", "スロット 3 削除", "スロット 4 削除", "スロット 5 削除",
             "スロット 6 削除", "スロット 7 削除", "スロット 8 削除", "スロット 9 削除", "スロット 10 削除"},
            {"删除槽位 1", "删除槽位 2", "删除槽位 3", "删除槽位 4", "删除槽位 5",
             "删除槽位 6", "删除槽位 7", "删除槽位 8", "删除槽位 9", "删除槽位 10"},
        };
        int li = (lang == SWITCH_MENU_LANG_ZH) ? 2 : (lang == SWITCH_MENU_LANG_JA ? 1 : 0);
        const char *empty_str = switch_menu_tr_lang(lang, "空槽位", "空き", "Empty");
        const char *movie_str = switch_menu_tr_lang(lang, "视频中", "動画中", "Movie");
        const char *mismatch_str = switch_menu_tr_lang(lang, "版本不匹配", "不一致", "Mismatch");
        const char *clear_str = switch_menu_tr_lang(lang, "清除", "削除", "Clear");

        QuickSaveSlotInfo slots[QUICKSAVE_MAX_SLOTS];
        if (!load_quicksave_slots(slots))
            return 0;
        bool movie = modifier_api_is_movie_playing();
        size_t n = 0;
        for (int i = 0; i < QUICKSAVE_MAX_SLOTS && n + 3 <= SWITCH_MENU_ROWS; ++i) {
            int slot = i + 1;
            const QuickSaveSlotInfo *info = &slots[i];
            char ts[32];
            if (info->exists)
                format_slot_time(info->timestamp_ms, ts, lang);
            else
                SDL_strlcpy(ts, empty_str, sizeof(ts));

            rows[n] = (SwitchMenuRow){
                .label = save_labels[li][i],
                .action = QS_SAVE_BASE + slot,
                .confirm = !movie && info->exists,
                .close_after = !movie,
            };
            SDL_strlcpy(rows[n].value, movie ? movie_str : ts, sizeof(rows[n].value));
            ++n;

            bool loadable = !movie && info->exists && info->compatible;
            rows[n] = (SwitchMenuRow){
                .label = load_labels[li][i],
                .action = QS_LOAD_BASE + slot,
                .confirm = loadable,
                .close_after = loadable,
            };
            if (movie)
                SDL_strlcpy(rows[n].value, movie_str, sizeof(rows[n].value));
            else if (!info->exists)
                SDL_strlcpy(rows[n].value, empty_str, sizeof(rows[n].value));
            else if (!info->compatible)
                SDL_strlcpy(rows[n].value, mismatch_str, sizeof(rows[n].value));
            else
                SDL_strlcpy(rows[n].value, ts, sizeof(rows[n].value));
            ++n;

            rows[n] = (SwitchMenuRow){
                .label = del_labels[li][i],
                .action = QS_DELETE_BASE + slot,
                .confirm = info->exists,
                .close_after = false,
            };
            SDL_strlcpy(rows[n].value, info->exists ? clear_str : empty_str, sizeof(rows[n].value));
            ++n;
        }
        return n;
    }

    if (page == SWITCH_MENU_PAGE_AUDIO_MIXER) {
        const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
        const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");
        struct mixer_user_state st;
        memset(&st, 0, sizeof(st));
        mixer_get_user_volumes(&st);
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
        SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_MASTER) ? on_str : off_str, sizeof(rows[n].value));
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
        SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_BGM) ? on_str : off_str, sizeof(rows[n].value));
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
        SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_SE) ? on_str : off_str, sizeof(rows[n].value));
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
            SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_VOICE) ? on_str : off_str, sizeof(rows[n].value));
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

    if (page == SWITCH_MENU_PAGE_TYPOGRAPHY) {
        typo_ensure_loaded();
        const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
        const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");
        size_t n = 0;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "字体大小", "フォントサイズ", "Font size"),
            .action = TYPO_FONT_SCALE, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_typo_cfg.font_scale_pct);
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "字间距", "字間", "Letter spacing"),
            .action = TYPO_LETTER_SPACING, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_typo_cfg.letter_spacing_pct);
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "行间距", "行間", "Line spacing"),
            .action = TYPO_LINE_SPACING, .adjustable = true
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_typo_cfg.line_spacing_pct);
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "防文本溢出保护", "はみ出し防止", "Overflow guard"),
            .action = TYPO_OVERFLOW_GUARD, .adjustable = true
        };
        SDL_strlcpy(rows[n].value, s_typo_cfg.overflow_guard ? on_str : off_str, sizeof(rows[n].value));
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "重置排版微调", "組版設定を初期化", "Reset typography"),
            .action = TYPO_RESET
        };
        SDL_strlcpy(rows[n].value, "100%", sizeof(rows[n].value));
        ++n;
        return n;
    }

    if (page == SWITCH_MENU_PAGE_LIVE_EDIT) {
#ifdef cJSON__h
        live_ensure_loaded();
        const char *game = modifier_api_current_game();
        bool is_r10 = game && !strcmp(game, "rance10");
        bool is_r02 = game && !strcmp(game, "rance02");
        if (!s_live_in_game && !is_r10 && !is_r02)
            return 0;
        size_t n = 0;
        if (s_live_res_count > 0 && n + 2 <= SWITCH_MENU_ROWS) {
            const LiveResEntry *r = &s_live_res[s_live_res_idx];
            snprintf(s_live_res_label, sizeof(s_live_res_label), "%s: %s",
                     switch_menu_tr_lang(lang, "资源项", "資源項目", "Resource"),
                     switch_menu_tr_lang(lang, r->zh, r->ja, r->en));
            rows[n] = (SwitchMenuRow){
                .label = s_live_res_label,
                .action = LIVE_RES_SELECT, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%zu/%zu", s_live_res_idx + 1, s_live_res_count);
            ++n;

            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "当前数值 (左右调整 / 确认+10x)",
                                             "現在値 (左右調整 / 決定+10x)",
                                             "Value (-/+ or OK +10x)"),
                .action = LIVE_RES_VALUE, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%d", r->value);
            ++n;
        }
        if (s_live_char_count > 0 && n + 4 <= SWITCH_MENU_ROWS) {
            const LiveCharEntry *c = &s_live_chars[s_live_char_idx];
            if (s_live_field_idx >= c->field_count)
                s_live_field_idx = 0;
            const LiveCharField *f = &c->fields[s_live_field_idx];
            snprintf(s_live_char_label, sizeof(s_live_char_label), "%s: %s",
                     switch_menu_tr_lang(lang, "角色/武将", "キャラ", "Character"), c->name);
            rows[n] = (SwitchMenuRow){
                .label = s_live_char_label,
                .action = LIVE_CHAR_SELECT, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%zu/%zu", s_live_char_idx + 1, s_live_char_count);
            ++n;

            snprintf(s_live_field_label, sizeof(s_live_field_label), "%s: %s",
                     switch_menu_tr_lang(lang, "属性项", "能力項目", "Stat field"), f->key);
            rows[n] = (SwitchMenuRow){
                .label = s_live_field_label,
                .action = LIVE_CHAR_FIELD, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%zu/%zu", s_live_field_idx + 1, c->field_count);
            ++n;

            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "属性值 (左右调整 / 确认+10x)",
                                             "能力値 (左右調整 / 決定+10x)",
                                             "Stat value (-/+ or OK +10x)"),
                .action = LIVE_CHAR_VALUE, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%d", f->value);
            ++n;

            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "强化当前角色 (应用属性)",
                                             "選択キャラを強化",
                                             "Boost selected character"),
                .action = LIVE_CHAR_BOOST
            };
            SDL_strlcpy(rows[n].value, switch_menu_tr_lang(lang, "执行", "実行", "Apply"), sizeof(rows[n].value));
            ++n;
        }
        if (is_r10 && n + 2 <= SWITCH_MENU_ROWS) {
            const R10CheatPreset *cp = &r10_cheat_presets[s_live_cheat_idx % SDL_arraysize(r10_cheat_presets)];
            snprintf(s_live_cheat_label, sizeof(s_live_cheat_label), "%s: %s",
                     switch_menu_tr_lang(lang, "MOD 作弊码", "MOD チート", "MOD Cheat"),
                     switch_menu_tr_lang(lang, cp->zh, cp->ja, cp->en));
            rows[n] = (SwitchMenuRow){
                .label = s_live_cheat_label,
                .action = LIVE_CHEAT_SELECT, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%zu/%zu",
                     (s_live_cheat_idx % SDL_arraysize(r10_cheat_presets)) + 1,
                     SDL_arraysize(r10_cheat_presets));
            ++n;

            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "发送所选 MOD 作弊码",
                                             "選択中のチートを実行",
                                             "Run selected MOD cheat"),
                .action = LIVE_CHEAT_RUN, .confirm = true
            };
            SDL_strlcpy(rows[n].value, switch_menu_tr_lang(lang, "执行", "実行", "Run"), sizeof(rows[n].value));
            ++n;
        }
        if (is_r02 && n + 3 <= SWITCH_MENU_ROWS) {
            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "遇敌率", "エンカウント率", "Encounter rate"),
                .action = LIVE_R02_ENC_RATE, .adjustable = true
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", s_r02_enc_rate);
            ++n;
            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "清除遇敌步数", "エンカウントリセット", "Clear encounter steps"),
                .action = LIVE_R02_ENC_CLEAR
            };
            SDL_strlcpy(rows[n].value, switch_menu_tr_lang(lang, "执行", "実行", "Run"), sizeof(rows[n].value));
            ++n;
            rows[n] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "立即触发遇敌", "今すぐエンカウント", "Trigger encounter now"),
                .action = LIVE_R02_ENC_TRIGGER
            };
            SDL_strlcpy(rows[n].value, switch_menu_tr_lang(lang, "执行", "実行", "Run"), sizeof(rows[n].value));
            ++n;
        }
        return n;
#else
        return 0;
#endif
    }

    if (page == SWITCH_MENU_PAGE_AI_TRANSLATE) {
        ai_ensure_loaded();
        const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
        const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");
        size_t n = 0;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "启用 AI 实时翻译", "AI リアルタイム翻訳", "Enable AI translation"),
            .action = AI_TRANS_ENABLE, .adjustable = true
        };
        SDL_strlcpy(rows[n].value, s_ai_enabled ? on_str : off_str, sizeof(rows[n].value));
        ++n;
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "译文显示模式", "表示モード", "Display mode"),
            .action = AI_TRANS_MODE, .adjustable = true
        };
        SDL_strlcpy(rows[n].value,
                    s_ai_inject_mode
                        ? switch_menu_tr_lang(lang, "画面注入", "画面置換", "Inject")
                        : switch_menu_tr_lang(lang, "浮窗字幕", "字幕表示", "Subtitles"),
                    sizeof(rows[n].value));
        ++n;
        return n;
    }

    return 0;
}

static void activate(void *context, int action, int direction, char *status)
{
    (void)context;
    SwitchMenuLang lang = switch_menu_current_lang();
    if (action == CTRL_SKIP) {
        modifier_api_set_ctrl_skip(!modifier_api_get_ctrl_skip());
    } else if (action == GAME_SPEED) {
        int cur = modifier_api_get_game_speed();
        int next = next_scale(cur, direction, speed_steps, SDL_arraysize(speed_steps));
        if (next != cur)
            modifier_api_set_game_speed(next);
    } else if (action == UPSCALER) {
        int delta = direction < 0 ? -1 : 1;
        HubUpscaler cur = current_upscaler_mode();
        HubUpscaler next = (HubUpscaler)(((int)cur + delta + (int)HUB_UPSCALER_COUNT) % (int)HUB_UPSCALER_COUNT);
        apply_upscaler_mode(next);
    } else if (action == RESTART_GAME) {
        modifier_api_restart_game();
    } else if (action == CLOSE_GAME) {
        modifier_api_set_ctrl_skip(false);
        modifier_api_quit_game();
    } else if (action == FONT_SCALE || action == SCROLLBAR_SCALE) {
        int font = modifier_api_get_font_scale(), scrollbar = modifier_api_get_scrollbar_scale();
        if (action == FONT_SCALE)
            font = next_scale(font, direction, font_steps, SDL_arraysize(font_steps));
        else
            scrollbar = next_scale(scrollbar, direction, scrollbar_steps, SDL_arraysize(scrollbar_steps));
        if (font == modifier_api_get_font_scale() && scrollbar == modifier_api_get_scrollbar_scale())
            return;
        modifier_api_set_ui_scale(font, scrollbar);
        if (action == FONT_SCALE) {
            typo_ensure_loaded();
            s_typo_cfg.font_scale_pct = font;
            hub_font_adj_normalize(&s_typo_cfg);
            const char *game_dir = getenv("ALICEHUB_GAME_DIR");
            if (game_dir && *game_dir)
                (void)hub_game_font_adj_set(game_dir, "default", &s_typo_cfg);
        }
        if (!save_display(font, scrollbar))
#ifdef ALICEHUB_LINUX
            snprintf(status, SWITCH_MENU_STATUS, "%s",
                     switch_menu_tr_lang(lang,
                                         "本次会话已生效，但无法保存设置。",
                                         "今回のみ適用しました（設定の保存に失敗）。",
                                         "Applied for this session; couldn't save settings."));
#else
            snprintf(status, SWITCH_MENU_STATUS, "%s",
                     switch_menu_tr_lang(lang,
                                         "本次会话已生效，但无法保存到 SD 卡。",
                                         "今回のみ適用しました（SD への保存に失敗）。",
                                         "Applied for this session; couldn't save to SD."));
#endif
    } else if (action == SR_ITEM_FILTER) {
        int delta = direction < 0 ? -1 : 1;
        s_sr_item_cat = (s_sr_item_cat + delta + SR_MENU_CAT_COUNT) % SR_MENU_CAT_COUNT;
        sr_menu_find_selected(NULL, NULL);
    } else if (action == SR_ITEM_SELECT) {
        if (sr_menu_ensure_items_loaded())
            sr_menu_step_selection(direction);
    } else if (action == SR_ITEM_EDIT) {
        if (sr_menu_ensure_items_loaded()) {
            size_t sel = sr_menu_find_selected(NULL, NULL);
            if (sel < s_sr_item_count) {
                SrMenuItem *it = &s_sr_items[sel];
                int next = it->count;
                if (it->stackable) {
                    int hi = it->max_count > 0 ? it->max_count : 99;
                    if (direction == 0)
                        next = (it->count >= hi) ? 0 : hi;
                    else
                        next = it->count + (direction < 0 ? -1 : 1);
                    if (next < 0) next = 0;
                    if (next > hi) next = hi;
                } else {
                    if (direction < 0) next = 0;
                    else if (direction > 0) next = 1;
                    else next = (it->count > 0) ? 0 : 1;
                }
                if (next != it->count) {
                    it->count = next;
                    it->dirty = true;
                    if (next == 0)
                        it->owner[0] = '\0';
                    sr_menu_dispatch_dirty_edits(it);
                    if (next == 0) {
                        if (lang == SWITCH_MENU_LANG_ZH)
                            snprintf(status, SWITCH_MENU_STATUS, "已队列移除：%s", it->name);
                        else if (lang == SWITCH_MENU_LANG_JA)
                            snprintf(status, SWITCH_MENU_STATUS, "削除予約：%s", it->name);
                        else
                            snprintf(status, SWITCH_MENU_STATUS, "Queued remove: %s", it->name);
                    } else if (it->stackable) {
                        snprintf(status, SWITCH_MENU_STATUS, "%s -> x%d", it->name, next);
                    } else {
                        if (lang == SWITCH_MENU_LANG_ZH)
                            snprintf(status, SWITCH_MENU_STATUS, "已队列获得：%s", it->name);
                        else if (lang == SWITCH_MENU_LANG_JA)
                            snprintf(status, SWITCH_MENU_STATUS, "入手予約：%s", it->name);
                        else
                            snprintf(status, SWITCH_MENU_STATUS, "Queued give: %s", it->name);
                    }
                }
            }
        }
    } else if (action >= TYPO_FONT_SCALE && action <= TYPO_RESET) {
        typo_ensure_loaded();
        if (action == TYPO_FONT_SCALE) {
            s_typo_cfg.font_scale_pct = next_scale(s_typo_cfg.font_scale_pct, direction,
                                                   font_steps, SDL_arraysize(font_steps));
        } else if (action == TYPO_LETTER_SPACING) {
            int next = s_typo_cfg.letter_spacing_pct + (direction < 0 ? -5 : 5);
            if (next < HUB_FONT_SPACING_MIN) next = HUB_FONT_SPACING_MIN;
            if (next > HUB_FONT_SPACING_MAX) next = HUB_FONT_SPACING_MAX;
            s_typo_cfg.letter_spacing_pct = next;
        } else if (action == TYPO_LINE_SPACING) {
            int next = s_typo_cfg.line_spacing_pct + (direction < 0 ? -5 : 5);
            if (next < HUB_FONT_SPACING_MIN) next = HUB_FONT_SPACING_MIN;
            if (next > HUB_FONT_SPACING_MAX) next = HUB_FONT_SPACING_MAX;
            s_typo_cfg.line_spacing_pct = next;
        } else if (action == TYPO_OVERFLOW_GUARD) {
            s_typo_cfg.overflow_guard = !s_typo_cfg.overflow_guard;
        } else if (action == TYPO_RESET) {
            s_typo_cfg = hub_font_adj_defaults();
            snprintf(status, SWITCH_MENU_STATUS, "%s",
                     switch_menu_tr_lang(lang, "排版微调已恢复默认。",
                                         "組版設定を初期状態に戻しました。",
                                         "Typography reset to default."));
        }
        typo_apply_and_persist();
    } else if (action == AI_TRANS_ENABLE || action == AI_TRANS_MODE) {
        ai_ensure_loaded();
        if (action == AI_TRANS_ENABLE)
            s_ai_enabled = !s_ai_enabled;
        else
            s_ai_inject_mode = !s_ai_inject_mode;
        ai_apply_and_persist();
        snprintf(status, SWITCH_MENU_STATUS, "%s",
                 switch_menu_tr_lang(lang, "AI 翻译设置已保存。",
                                     "AI 翻訳設定を保存しました。",
                                     "AI translation setting saved."));
#ifdef cJSON__h
    } else if (action == LIVE_RES_SELECT) {
        live_ensure_loaded();
        if (s_live_res_count > 0) {
            int delta = direction < 0 ? -1 : 1;
            s_live_res_idx = (size_t)(((int)s_live_res_idx + delta + (int)s_live_res_count) % (int)s_live_res_count);
        }
    } else if (action == LIVE_RES_VALUE) {
        live_ensure_loaded();
        if (s_live_res_idx < s_live_res_count) {
            LiveResEntry *r = &s_live_res[s_live_res_idx];
            long long delta = direction == 0 ? (long long)r->step * 10 : (direction < 0 ? -(long long)r->step : (long long)r->step);
            long long next = (long long)r->value + delta;
            if (next < r->min_val) next = r->min_val;
            if (next > r->max_val) next = r->max_val;
            r->value = (int)next;
            cJSON *obj = cJSON_CreateObject();
            if (obj) {
                cJSON_AddNumberToObject(obj, r->action_key, r->value);
                char *printed = cJSON_PrintUnformatted(obj);
                if (printed) {
                    modifier_api_apply_live_action(printed);
                    free(printed);
                }
                cJSON_Delete(obj);
            }
            snprintf(status, SWITCH_MENU_STATUS, "%s -> %d",
                     switch_menu_tr_lang(lang, r->zh, r->ja, r->en), r->value);
        }
    } else if (action == LIVE_CHAR_SELECT) {
        live_ensure_loaded();
        if (s_live_char_count > 0) {
            int delta = direction < 0 ? -1 : 1;
            s_live_char_idx = (size_t)(((int)s_live_char_idx + delta + (int)s_live_char_count) % (int)s_live_char_count);
            s_live_field_idx = 0;
        }
    } else if (action == LIVE_CHAR_FIELD) {
        live_ensure_loaded();
        if (s_live_char_idx < s_live_char_count && s_live_chars[s_live_char_idx].field_count > 0) {
            size_t fc = s_live_chars[s_live_char_idx].field_count;
            int delta = direction < 0 ? -1 : 1;
            s_live_field_idx = (size_t)(((int)s_live_field_idx + delta + (int)fc) % (int)fc);
        }
    } else if (action == LIVE_CHAR_VALUE || action == LIVE_CHAR_BOOST) {
        live_ensure_loaded();
        if (s_live_char_idx < s_live_char_count) {
            LiveCharEntry *c = &s_live_chars[s_live_char_idx];
            if (s_live_field_idx < c->field_count) {
                LiveCharField *f = &c->fields[s_live_field_idx];
                if (action == LIVE_CHAR_VALUE) {
                    long long delta = direction == 0 ? (long long)f->step * 10 : (direction < 0 ? -(long long)f->step : (long long)f->step);
                    long long next = (long long)f->value + delta;
                    if (next < 0) next = 0;
                    if (next > f->max_val) next = f->max_val;
                    f->value = (int)next;
                } else {
                    long long boosted = (long long)f->value + (long long)f->step * 10;
                    if (boosted > f->max_val) boosted = f->max_val;
                    f->value = (int)boosted;
                }
                cJSON *root = cJSON_CreateObject();
                cJSON *inner = cJSON_CreateObject();
                if (root && inner) {
                    cJSON_AddNumberToObject(inner, c->index_key, c->index_val);
                    if (c->has_scope)
                        cJSON_AddNumberToObject(inner, c->scope_key, c->scope_val);
                    cJSON_AddNumberToObject(inner, f->key, f->value);
                    cJSON_AddItemToObject(root, c->edit_key, inner);
                    char *printed = cJSON_PrintUnformatted(root);
                    if (printed) {
                        modifier_api_apply_live_action(printed);
                        free(printed);
                    }
                } else {
                    cJSON_Delete(inner);
                }
                cJSON_Delete(root);
                snprintf(status, SWITCH_MENU_STATUS, "%s.%s -> %d", c->name, f->key, f->value);
            }
        }
    } else if (action == LIVE_CHEAT_SELECT) {
        int delta = direction < 0 ? -1 : 1;
        size_t total = SDL_arraysize(r10_cheat_presets);
        s_live_cheat_idx = (size_t)(((int)s_live_cheat_idx + delta + (int)total) % (int)total);
    } else if (action == LIVE_CHEAT_RUN) {
        const R10CheatPreset *cp = &r10_cheat_presets[s_live_cheat_idx % SDL_arraysize(r10_cheat_presets)];
        cJSON *obj = cJSON_CreateObject();
        if (obj) {
            cJSON_AddStringToObject(obj, "cheatCode", cp->code);
            char *printed = cJSON_PrintUnformatted(obj);
            if (printed) {
                modifier_api_apply_live_action(printed);
                free(printed);
            }
            cJSON_Delete(obj);
        }
        snprintf(status, SWITCH_MENU_STATUS, "%s",
                 switch_menu_tr_lang(lang, "已队列执行作弊码，返回游戏生效。",
                                     "チートコードを予約しました。",
                                     "Cheat code queued for game resume."));
    } else if (action == LIVE_R02_ENC_RATE) {
        int next = s_r02_enc_rate + (direction < 0 ? -25 : 25);
        if (next < 0) next = 0;
        if (next > 400) next = 400;
        s_r02_enc_rate = next;
        char json[64];
        snprintf(json, sizeof(json), "{\"r02EncountRate\":%d}", s_r02_enc_rate);
        modifier_api_apply_live_action(json);
        snprintf(status, SWITCH_MENU_STATUS, "%s -> %d%%",
                 switch_menu_tr_lang(lang, "遇敌率", "エンカウント率", "Encounter rate"), s_r02_enc_rate);
    } else if (action == LIVE_R02_ENC_CLEAR) {
        modifier_api_apply_live_action("{\"r02EncountClear\":true}");
        snprintf(status, SWITCH_MENU_STATUS, "%s",
                 switch_menu_tr_lang(lang, "已队列清除遇敌步数。",
                                     "エンカウント歩数をリセットしました。",
                                     "Queued encounter step reset."));
    } else if (action == LIVE_R02_ENC_TRIGGER) {
        modifier_api_apply_live_action("{\"r02EncountTrigger\":true}");
        snprintf(status, SWITCH_MENU_STATUS, "%s",
                 switch_menu_tr_lang(lang, "已队列触发下次遇敌。",
                                     "次のエンカウントを予約しました。",
                                     "Queued immediate encounter trigger."));
#endif
    } else if (action >= MIXER_MASTER && action <= MIXER_RESET) {
        struct mixer_user_state st;
        memset(&st, 0, sizeof(st));
        mixer_get_user_volumes(&st);
        if (action == MIXER_MASTER)
            st.master_pct = step_mixer_pct(st.master_pct, direction, 150);
        else if (action == MIXER_MUTE_MASTER)
            st.mute_mask ^= MIXER_USER_MUTE_MASTER;
        else if (action == MIXER_BGM)
            st.bgm_pct = step_mixer_pct(st.bgm_pct, direction, 200);
        else if (action == MIXER_MUTE_BGM)
            st.mute_mask ^= MIXER_USER_MUTE_BGM;
        else if (action == MIXER_SE)
            st.se_pct = step_mixer_pct(st.se_pct, direction, 200);
        else if (action == MIXER_MUTE_SE)
            st.mute_mask ^= MIXER_USER_MUTE_SE;
        else if (action == MIXER_VOICE)
            st.voice_pct = step_mixer_pct(st.voice_pct, direction, 200);
        else if (action == MIXER_MUTE_VOICE)
            st.mute_mask ^= MIXER_USER_MUTE_VOICE;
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
        mixer_set_user_volumes(st.master_pct, st.bgm_pct, st.se_pct, st.voice_pct, st.mute_mask);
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
    } else if (action > QS_DELETE_BASE && action <= QS_DELETE_BASE + QUICKSAVE_MAX_SLOTS) {
        (void)perform_quicksave_op(SWITCH_MENU_QS_DELETE, action - QS_DELETE_BASE, status, NULL);
    } else if (action > QS_LOAD_BASE && action <= QS_LOAD_BASE + QUICKSAVE_MAX_SLOTS) {
        (void)perform_quicksave_op(SWITCH_MENU_QS_LOAD, action - QS_LOAD_BASE, status, NULL);
    } else if (action > QS_SAVE_BASE && action <= QS_SAVE_BASE + QUICKSAVE_MAX_SLOTS) {
        (void)perform_quicksave_op(SWITCH_MENU_QS_SAVE, action - QS_SAVE_BASE, status, NULL);
    } else if (action >= ACTION_BASE) {
        const LiveLocks *locks = current_locks();
        const LiveGameActions *acts = locks ? find_actions(locks->game) : NULL;
        size_t idx = (size_t)(action - ACTION_BASE);
        if (acts && idx < SDL_arraysize(acts->actions) && acts->actions[idx].json) {
            bool is_sr_batch = false;
            if (locks && !strcmp(locks->game, "sengokurance") && s_sr_items_loaded) {
                if (strstr(acts->actions[idx].json, "srGiveAllConsumables")) {
                    is_sr_batch = true;
                    s_sr_pending_give_consumables = true;
                    for (size_t i = 0; i < s_sr_item_count; ++i) {
                        if (s_sr_items[i].type == 1) {
                            if (s_sr_items[i].count < 99) s_sr_items[i].count = 99;
                            s_sr_items[i].dirty = false;
                        }
                    }
                } else if (strstr(acts->actions[idx].json, "srGiveAllEquips")) {
                    is_sr_batch = true;
                    s_sr_pending_give_equips = true;
                    for (size_t i = 0; i < s_sr_item_count; ++i) {
                        if (s_sr_items[i].type == 2) {
                            if (s_sr_items[i].count < 1) s_sr_items[i].count = 1;
                            s_sr_items[i].dirty = false;
                        }
                    }
                }
            }
            if (is_sr_batch)
                sr_menu_dispatch_dirty_edits(NULL);
            else
                modifier_api_apply_live_action(acts->actions[idx].json);
            if (acts->actions[idx].status)
                snprintf(status, SWITCH_MENU_STATUS, "%s",
                         sys4_tr_mod(lang, acts->actions[idx].status));
        }
    } else if (action >= LOCK_BASE) {
        const LiveLocks *locks = current_locks();
        if (locks) {
            int mask = modifier_api_get_game_lock_mask(locks->game) ^ (1 << (action - LOCK_BASE));
            modifier_api_set_game_lock_mask(locks->game, mask);
        }
    }
}

static const SwitchMenu menu = {
#ifdef ALICEHUB_LINUX
    "fonts/VL-Gothic-Regular.ttf",
#else
    "romfs:/fonts/VL-Gothic-Regular.ttf",
#endif
    "png", gfx_switch_menu_present,
    gfx_switch_menu_capture, options, activate, page_options,
    quicksave_picker_slots, quicksave_picker_action, quicksave_picker_supported
};

bool switch_menu4_poll(void)
{
    sr_menu_reset_cache();
    s_typo_loaded = false;
    s_ai_loaded = false;
#ifdef cJSON__h
    live_reset_cache();
#endif
    return switch_menu_poll(&menu, NULL);
}

bool switch_menu4_confirm_dialog(const char *title, const char *message,
                                 const char *ok_label, const char *cancel_label,
                                 bool *confirmed_out)
{
    return switch_menu_confirm_dialog(&menu, NULL, title, message,
                                      ok_label, cancel_label, confirmed_out);
}

bool switch_menu4_info_dialog(const char *title, const char *message, const char *ok_label)
{
    return switch_menu_info_dialog(&menu, NULL, title, message, ok_label);
}

void switch_menu4_screenshot(void)
{
    char path[SWITCH_MENU_STATUS];
    switch_menu_capture(&menu, NULL, path, sizeof(path));
}
