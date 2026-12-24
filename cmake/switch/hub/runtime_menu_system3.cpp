#include "runtime_menu.h"
#include "ags.h"
#include "msgskip.h"
#include "../../system3/system3_modifier.h"

#include <cstdio>
#include <cstring>

extern SDL_Renderer *g_renderer;
extern void ags_request_present();

namespace {
struct Game {
    AGS *ags;
    MsgSkip *skip;
};

enum {
    SKIP_READ_TEXT = 0,
    RESTART_GAME = 1,
    CLOSE_GAME = 2,
    ACT_BASE = 10,
    LOCK_BASE = 30,
    AI_TRANS_ENABLE = 90,
    AI_TRANS_MODE = 91,
    SYS3_MAX_ACTIONS = 8,
    SYS3_MAX_LOCKS = 4
};

struct Sys3GameSpec {
    const char *game;
    const char *action_labels[SYS3_MAX_ACTIONS];
    const char *action_specs[SYS3_MAX_ACTIONS];
    unsigned action_confirm_mask;
    const char *lock_labels[SYS3_MAX_LOCKS];
    unsigned lock_confirm_mask;
};

constexpr Sys3GameSpec sys3_specs[] = {
    {"rance41",
     {"Full heal party", "Set enemy HP to 1", "Max items", "Max EXP",
      "Boost party stats", nullptr, nullptr, nullptr},
     {"r41_heal", "r41_enemy_onehit", "r41_items_max", "r41_exp_max",
      "r41_stats_boost", nullptr, nullptr, nullptr},
     (1u << 2) | (1u << 3) | (1u << 4),
     {"Lock HP, Life & Spirit", "One-hit defeats", nullptr, nullptr},
     0u},
    {"rance42",
     {"Full heal party", "Set enemy HP to 1", "Max items", "Max EXP",
      "Boost party stats", nullptr, nullptr, nullptr},
     {"r42_heal", "r42_enemy_onehit", "r42_items_max", "r42_exp_max",
      "r42_stats_boost", nullptr, nullptr, nullptr},
     (1u << 2) | (1u << 3) | (1u << 4),
     {"Lock HP, Life & Spirit", "One-hit defeats", nullptr, nullptr},
     0u},
    {"gakuenking",
     {"Money +10000", "Max money", "Fill troops & special", "Reserve +5000",
      "Set enemy troops to 1", "Max items", "Boost stats", nullptr},
     {"gk_money_add=10000", "gk_money_max", "gk_troops_fill", "gk_reserve_add=5000",
      "gk_enemy_onehit", "gk_items_max", "gk_stats_boost", nullptr},
     (1u << 1) | (1u << 5) | (1u << 6),
     {"Lock troops & special", "One-hit defeats", "Infinite money", nullptr},
     (1u << 2)},
};

struct Sys3ModTr {
    const char *en;
    const char *zh;
    const char *ja;
};

constexpr Sys3ModTr sys3_mod_tr_table[] = {
    {"Boost party stats", "强化队伍属性", "パーティ能力強化"},
    {"Boost stats", "强化属性", "能力強化"},
    {"Fill troops & special", "补满兵力与特技", "兵力・特技全回復"},
    {"Full heal party", "全队全满恢复", "パーティ全回復"},
    {"Infinite money", "无限金钱", "所持金無限"},
    {"Lock HP, Life & Spirit", "锁定 HP/生命/气力", "HP・ライフ・気力固定"},
    {"Lock troops & special", "锁定兵力与特技", "兵力・特技固定"},
    {"Max EXP", "经验值最大", "経験値最大"},
    {"Max items", "道具最大", "アイテム最大"},
    {"Max money", "金钱最大", "所持金最大"},
    {"Money +10000", "金钱 +10000", "所持金 +10000"},
    {"One-hit defeats", "一击必杀", "一撃撃破"},
    {"Reserve +5000", "预备兵 +5000", "予備兵 +5000"},
    {"Set enemy HP to 1", "敌方 HP 设为 1", "敵 HP を 1 に"},
    {"Set enemy troops to 1", "敌方兵力设为 1", "敵兵力を 1 に"},
};

const char *sys3_tr_mod(SwitchMenuLang lang, const char *en)
{
    if (!en || lang == SWITCH_MENU_LANG_EN)
        return en;
    for (const auto &entry : sys3_mod_tr_table) {
        if (std::strcmp(entry.en, en) == 0)
            return switch_menu_tr_lang(lang, entry.zh, entry.ja, en);
    }
    return en;
}

const Sys3GameSpec *current_spec()
{
    const char *game = system3_modifier_current_game();
    if (!game || !*game)
        return nullptr;
    for (const auto &spec : sys3_specs) {
        if (std::strcmp(game, spec.game) == 0)
            return &spec;
    }
    return nullptr;
}

bool present(void *, SDL_Surface *panel)
{
    return switch_menu_present_sdl(g_renderer, panel);
}

bool capture(void *context, const char *path)
{
    return static_cast<Game *>(context)->ags->save_screenshot(path);
}

size_t options(void *context, bool modifiers, SwitchMenuRow *rows)
{
    SwitchMenuLang lang = switch_menu_current_lang();
    const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
    const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");
    if (!modifiers) {
        rows[0] = SwitchMenuRow{};
        rows[0].label = switch_menu_tr_lang(lang, "跳过已读文本", "既読スキップ", "Skip read text");
        rows[0].action = SKIP_READ_TEXT;
        rows[0].adjustable = true;
        SDL_strlcpy(rows[0].value,
                    static_cast<Game *>(context)->skip->is_activated() ? on_str : off_str,
                    sizeof(rows[0].value));

        rows[1] = SwitchMenuRow{};
        rows[1].label = switch_menu_tr_lang(lang, "重启游戏", "ゲームを再起動", "Restart game");
        rows[1].action = RESTART_GAME;
        rows[1].confirm = true;
        rows[1].close_after = true;
        SDL_strlcpy(rows[1].value,
                    switch_menu_tr_lang(lang, "重启", "再起動", "Reset"),
                    sizeof(rows[1].value));

        rows[2] = SwitchMenuRow{};
        rows[2].label = switch_menu_tr_lang(lang, "关闭游戏", "ゲームを終了", "Close game");
        rows[2].action = CLOSE_GAME;
        rows[2].confirm = true;
        rows[2].close_after = true;
        SDL_strlcpy(rows[2].value,
                    switch_menu_tr_lang(lang, "关闭", "終了", "Close"),
                    sizeof(rows[2].value));
        return 3;
    }
    const Sys3GameSpec *spec = current_spec();
    if (!spec)
        return 0;

    size_t n = 0;
    const char *run_str = switch_menu_tr_lang(lang, "执行", "実行", "Run");
    for (size_t i = 0; i < SYS3_MAX_ACTIONS && spec->action_labels[i] && n < SWITCH_MENU_ROWS; ++i) {
        rows[n] = SwitchMenuRow{};
        rows[n].label = sys3_tr_mod(lang, spec->action_labels[i]);
        rows[n].action = ACT_BASE + static_cast<int>(i);
        rows[n].confirm = (spec->action_confirm_mask & (1u << i)) != 0;
        SDL_strlcpy(rows[n].value, run_str, sizeof(rows[n].value));
        ++n;
    }
    int locks = system3_modifier_get_game_locks(spec->game);
    for (size_t i = 0; i < SYS3_MAX_LOCKS && spec->lock_labels[i] && n < SWITCH_MENU_ROWS; ++i) {
        bool enabled = (locks & (1 << i)) != 0;
        bool high_risk = (spec->lock_confirm_mask & (1u << i)) != 0;
        rows[n] = SwitchMenuRow{};
        rows[n].label = sys3_tr_mod(lang, spec->lock_labels[i]);
        rows[n].action = LOCK_BASE + static_cast<int>(i);
        rows[n].adjustable = true;
        rows[n].confirm = high_risk && !enabled;
        SDL_strlcpy(rows[n].value, enabled ? on_str : off_str, sizeof(rows[n].value));
        ++n;
    }
    return n;
}

bool g_ai3_loaded = false;
bool g_ai3_enabled = false;
bool g_ai3_inject_mode = false;

bool ai3_config_path(char *out, size_t cap)
{
    char root_buf[512];
    const char *root = switch_menu_resolve_hub_root(root_buf, sizeof(root_buf));
    if (!root || !*root)
        return false;
    int n = std::snprintf(out, cap, "%s/ai_translate.json", root);
    return n > 0 && static_cast<size_t>(n) < cap;
}

void ai3_ensure_loaded()
{
    if (g_ai3_loaded)
        return;
    g_ai3_loaded = true;
    g_ai3_enabled = false;
    g_ai3_inject_mode = false;
    char path[600];
    if (!ai3_config_path(path, sizeof(path)))
        return;
    FILE *fp = std::fopen(path, "rb");
    if (!fp)
        return;
    char buf[4096];
    size_t len = std::fread(buf, 1, sizeof(buf) - 1, fp);
    std::fclose(fp);
    buf[len] = '\0';
    if (const char *en = std::strstr(buf, "\"enabled\"")) {
        if (const char *c = std::strchr(en, ':')) {
            ++c;
            while (*c && std::isspace(static_cast<unsigned char>(*c))) ++c;
            g_ai3_enabled = std::strncmp(c, "true", 4) == 0;
        }
    }
    if (const char *md = std::strstr(buf, "\"mode\"")) {
        if (const char *c = std::strchr(md, ':')) {
            if (const char *q = std::strchr(c, '"'))
                g_ai3_inject_mode = std::strncmp(q + 1, "inject\"", 7) == 0;
        }
    }
}

void ai3_apply_and_persist()
{
    char path[600];
    if (ai3_config_path(path, sizeof(path))) {
        char buf[4096];
        size_t len = 0;
        if (FILE *fp = std::fopen(path, "rb")) {
            len = std::fread(buf, 1, sizeof(buf) - 1, fp);
            std::fclose(fp);
        }
        buf[len] = '\0';
        char out[4608];
        const char *mode_str = g_ai3_inject_mode ? "inject" : "subtitles";
        if (len == 0 || !std::strchr(buf, '{')) {
            std::snprintf(out, sizeof(out), "{\"enabled\":%s,\"mode\":\"%s\"}\n",
                          g_ai3_enabled ? "true" : "false", mode_str);
        } else {
            size_t opos = 0;
            bool wrote_en = false, wrote_md = false;
            const char *p = buf;
            while (*p && opos + 64 < sizeof(out)) {
                if (!wrote_en && std::strncmp(p, "\"enabled\"", 9) == 0) {
                    if (const char *c = std::strchr(p + 9, ':')) {
                        ++c;
                        while (*c && std::isspace(static_cast<unsigned char>(*c))) ++c;
                        if (std::strncmp(c, "true", 4) == 0) c += 4;
                        else if (std::strncmp(c, "false", 5) == 0) c += 5;
                        opos += static_cast<size_t>(std::snprintf(
                            out + opos, sizeof(out) - opos, "\"enabled\": %s",
                            g_ai3_enabled ? "true" : "false"));
                        wrote_en = true;
                        p = c;
                        continue;
                    }
                }
                if (!wrote_md && std::strncmp(p, "\"mode\"", 6) == 0) {
                    if (const char *c = std::strchr(p + 6, ':')) {
                        const char *q1 = std::strchr(c, '"');
                        const char *q2 = q1 ? std::strchr(q1 + 1, '"') : nullptr;
                        if (q1 && q2) {
                            opos += static_cast<size_t>(std::snprintf(
                                out + opos, sizeof(out) - opos, "\"mode\": \"%s\"", mode_str));
                            wrote_md = true;
                            p = q2 + 1;
                            continue;
                        }
                    }
                }
                if (*p == '}' && (!wrote_en || !wrote_md) && std::strchr(p + 1, '}') == nullptr) {
                    if (!wrote_en) {
                        opos += static_cast<size_t>(std::snprintf(
                            out + opos, sizeof(out) - opos, ",\"enabled\":%s",
                            g_ai3_enabled ? "true" : "false"));
                        wrote_en = true;
                    }
                    if (!wrote_md) {
                        opos += static_cast<size_t>(std::snprintf(
                            out + opos, sizeof(out) - opos, ",\"mode\":\"%s\"", mode_str));
                        wrote_md = true;
                    }
                }
                out[opos++] = *p++;
            }
            out[opos] = '\0';
        }
        char tmp[620];
        int tn = std::snprintf(tmp, sizeof(tmp), "%s.tmp", path);
        if (tn > 0 && static_cast<size_t>(tn) < sizeof(tmp)) {
            if (FILE *wf = std::fopen(tmp, "wb")) {
                size_t olen = std::strlen(out);
                bool ok = std::fwrite(out, 1, olen, wf) == olen && std::fclose(wf) == 0;
                if (ok) {
                    if (std::rename(tmp, path) != 0) {
                        std::remove(path);
                        if (std::rename(tmp, path) != 0)
                            std::remove(tmp);
                    }
                } else {
                    std::remove(tmp);
                }
            }
        }
    }
    const bool inject_enabled = g_ai3_enabled && g_ai3_inject_mode;
    system3_modifier_apply_action(inject_enabled ? "sys3_ai_enabled=1" : "sys3_ai_enabled=0");
    system3_modifier_apply_action(g_ai3_enabled ? "sys3_text_capture=1" : "sys3_text_capture=0");
}

size_t page_options(void *, SwitchMenuPage page, SwitchMenuRow *rows)
{
    if (page != SWITCH_MENU_PAGE_AI_TRANSLATE)
        return 0;
    ai3_ensure_loaded();
    SwitchMenuLang lang = switch_menu_current_lang();
    const char *on_str = switch_menu_tr_lang(lang, "开", "オン", "On");
    const char *off_str = switch_menu_tr_lang(lang, "关", "オフ", "Off");
    size_t n = 0;
    rows[n] = SwitchMenuRow{};
    rows[n].label = switch_menu_tr_lang(lang, "启用 AI 实时翻译", "AI リアルタイム翻訳", "Enable AI translation");
    rows[n].action = AI_TRANS_ENABLE;
    rows[n].adjustable = true;
    SDL_strlcpy(rows[n].value, g_ai3_enabled ? on_str : off_str, sizeof(rows[n].value));
    ++n;

    rows[n] = SwitchMenuRow{};
    rows[n].label = switch_menu_tr_lang(lang, "译文显示模式", "表示モード", "Display mode");
    rows[n].action = AI_TRANS_MODE;
    rows[n].adjustable = true;
    SDL_strlcpy(rows[n].value,
                g_ai3_inject_mode
                    ? switch_menu_tr_lang(lang, "画面注入", "画面置換", "Inject")
                    : switch_menu_tr_lang(lang, "浮窗字幕", "字幕表示", "Subtitles"),
                sizeof(rows[n].value));
    ++n;
    return n;
}

void activate(void *context, int action, int direction, char *status)
{
    (void)direction;
    SwitchMenuLang lang = switch_menu_current_lang();
    if (action == SKIP_READ_TEXT) {
        MsgSkip *skip = static_cast<Game *>(context)->skip;
        skip->activate(!skip->is_activated());
        return;
    }
    if (action == RESTART_GAME) {
        static_cast<Game *>(context)->skip->activate(false);
        system3_modifier_request_restart();
        return;
    }
    if (action == CLOSE_GAME) {
        static_cast<Game *>(context)->skip->activate(false);
        system3_modifier_apply_action("sys3_quit_game");
        return;
    }
    if (action == AI_TRANS_ENABLE || action == AI_TRANS_MODE) {
        ai3_ensure_loaded();
        if (action == AI_TRANS_ENABLE)
            g_ai3_enabled = !g_ai3_enabled;
        else
            g_ai3_inject_mode = !g_ai3_inject_mode;
        ai3_apply_and_persist();
        std::snprintf(status, SWITCH_MENU_STATUS, "%s",
                      switch_menu_tr_lang(lang, "AI 翻译设置已保存。",
                                          "AI 翻訳設定を保存しました。",
                                          "AI translation setting saved."));
        return;
    }
    const Sys3GameSpec *spec = current_spec();
    if (!spec)
        return;
    if (action >= ACT_BASE && action < ACT_BASE + SYS3_MAX_ACTIONS) {
        int idx = action - ACT_BASE;
        if (spec->action_specs[idx]) {
            system3_modifier_apply_action(spec->action_specs[idx]);
            std::snprintf(status, SWITCH_MENU_STATUS, "%s",
                          switch_menu_tr_lang(lang,
                                              "已加入队列，返回游戏后生效。",
                                              "予約済み：ゲーム再開時に適用されます。",
                                              "Queued for when the game resumes."));
        }
    } else if (action >= LOCK_BASE && action < LOCK_BASE + SYS3_MAX_LOCKS) {
        int bit = action - LOCK_BASE;
        int next = system3_modifier_get_game_locks(spec->game) ^ (1 << bit);
        system3_modifier_set_game_locks(spec->game, next);
    }
}

#ifdef ALICEHUB_LINUX
constexpr SwitchMenu menu{"fonts/MTLc3m.ttf", "png", present, capture, options, activate, page_options, nullptr, nullptr, nullptr};
#else
constexpr SwitchMenu menu{"romfs:/fonts/MTLc3m.ttf", "png", present, capture, options, activate, page_options, nullptr, nullptr, nullptr};
#endif
}

bool switch_menu_system3_poll(AGS *ags, MsgSkip *skip)
{
    if (!ags || !skip || !g_renderer)
        return false;
    g_ai3_loaded = false;
    Game game{ags, skip};
    if (!switch_menu_poll(&menu, &game))
        return false;
    if (!switch_menu_lifecycle_pending()) {
        ags_request_present();
        ags->update_screen();
    }
    return true;
}
