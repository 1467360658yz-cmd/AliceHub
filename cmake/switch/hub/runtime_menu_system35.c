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

static int next_step(int current, int direction, const int *steps, size_t count)
{
    if (direction > 0) {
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

static void set_env_var(const char *name, const char *value)
{
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}

static HubUpscaler current_upscaler_mode(void)
{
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

static const char *upscaler_label(HubUpscaler mode)
{
    switch (mode) {
    case HUB_UPSCALER_ANIME4K: return "Anime4K";
    case HUB_UPSCALER_FSR: return "FSR";
    case HUB_UPSCALER_CAS: return "CAS";
    case HUB_UPSCALER_LANCZOS: return "Lanczos";
    case HUB_UPSCALER_CATMULL_ROM: return "Catmull-Rom";
    case HUB_UPSCALER_XBRZ: return "xBR";
    case HUB_UPSCALER_SHARP_BILINEAR: return "Sharp Bilinear";
    case HUB_UPSCALER_NEAREST: return "Nearest";
    default: return "Default";
    }
}

static void apply_upscaler_mode(HubUpscaler mode)
{
    static const char *const tuning_vars[] = {
        "ALICEHUB_UPSCALER_STRENGTH",
        "ALICEHUB_UPSCALER_DEBLUR",
        "ALICEHUB_UPSCALER_EDGE_THRESHOLD",
        "ALICEHUB_UPSCALER_SOFTNESS",
        "ALICEHUB_UPSCALER_ANTI_RING",
        "ALICEHUB_UPSCALER_VIBRANCE",
        "ALICEHUB_UPSCALER_GAMMA",
        "ALICEHUB_UPSCALER_MIN_SCALE",
    };
    const char *val = hub_upscaler_value(mode);
    set_env_var("ALICEHUB_UPSCALER", val ? val : "default");
    for (size_t i = 0; i < SDL_arraysize(tuning_vars); ++i)
        set_env_var(tuning_vars[i], NULL);
    const char *game_dir = getenv("ALICEHUB_GAME_DIR");
    if (game_dir && *game_dir)
        hub_game_upscaler_set(game_dir, mode);
    xsystem35_reload_upscaler();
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
    if (!modifiers) {
        rows[0] = (SwitchMenuRow){.label = "Ctrl skip", .action = CTRL_SKIP, .adjustable = true};
        SDL_strlcpy(rows[0].value, ctrl_skip ? "On" : "Off", sizeof(rows[0].value));
        rows[1] = (SwitchMenuRow){.label = "Game speed", .action = GAME_SPEED, .adjustable = true};
        snprintf(rows[1].value, sizeof(rows[1].value), "%d%%", xsystem35_get_game_speed());
        rows[2] = (SwitchMenuRow){.label = "Font size", .action = FONT_SCALE, .adjustable = true};
        snprintf(rows[2].value, sizeof(rows[2].value), "%d%%", xsystem35_get_font_scale());
        rows[3] = (SwitchMenuRow){.label = "Image upscaling", .action = UPSCALER, .adjustable = true};
        SDL_strlcpy(rows[3].value, upscaler_label(current_upscaler_mode()), sizeof(rows[3].value));
        rows[4] = (SwitchMenuRow){.label = "Restart game", .action = RESTART_GAME, .confirm = true, .close_after = true};
        SDL_strlcpy(rows[4].value, "Reset", sizeof(rows[4].value));
        return 5;
    }
    const Sys35GameSpec *spec = current_spec();
    if (!spec)
        return 0;

    size_t n = 0;
    for (size_t i = 0; i < SYS35_MAX_ACTIONS && spec->action_labels[i] && n < SWITCH_MENU_ROWS; ++i) {
        rows[n++] = (SwitchMenuRow){
            .label = spec->action_labels[i],
            .action = ACT_BASE + (int)i,
            .confirm = (spec->action_confirm_mask & (1u << i)) != 0,
        };
    }
    int locks = xsystem35_modifier_get_locks();
    for (size_t i = 0; i < SYS35_MAX_LOCKS && spec->lock_labels[i] && n < SWITCH_MENU_ROWS; ++i) {
        bool enabled = (locks & (1 << i)) != 0;
        bool high_risk = (spec->lock_confirm_mask & (1u << i)) != 0;
        rows[n] = (SwitchMenuRow){
            .label = spec->lock_labels[i],
            .action = LOCK_BASE + (int)i,
            .adjustable = true,
            .confirm = high_risk && !enabled,
        };
        SDL_strlcpy(rows[n].value, enabled ? "On" : "Off", sizeof(rows[n].value));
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

static size_t page_options(void *context, SwitchMenuPage page, SwitchMenuRow *rows)
{
    (void)context;
    if (page != SWITCH_MENU_PAGE_AUDIO_MIXER)
        return 0;

    struct volume_user_state st;
    memset(&st, 0, sizeof(st));
    volume_get_user_overrides(&st);
    size_t n = 0;

    rows[n] = (SwitchMenuRow){.label = "Master volume", .action = MIXER_MASTER, .adjustable = true};
    snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.master_pct);
    ++n;

    rows[n] = (SwitchMenuRow){.label = "Mute master", .action = MIXER_MUTE_MASTER, .adjustable = true};
    SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_MASTER) ? "On" : "Off", sizeof(rows[n].value));
    ++n;

    rows[n] = (SwitchMenuRow){.label = "BGM volume", .action = MIXER_BGM, .adjustable = true};
    snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.bgm_pct);
    ++n;

    rows[n] = (SwitchMenuRow){.label = "Mute BGM", .action = MIXER_MUTE_BGM, .adjustable = true};
    SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_BGM) ? "On" : "Off", sizeof(rows[n].value));
    ++n;

    rows[n] = (SwitchMenuRow){.label = "SE volume", .action = MIXER_SE, .adjustable = true};
    snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.se_pct);
    ++n;

    rows[n] = (SwitchMenuRow){.label = "Mute SE", .action = MIXER_MUTE_SE, .adjustable = true};
    SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_SE) ? "On" : "Off", sizeof(rows[n].value));
    ++n;

    if (st.has_voice) {
        rows[n] = (SwitchMenuRow){.label = "Voice volume", .action = MIXER_VOICE, .adjustable = true};
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.voice_pct);
        ++n;

        rows[n] = (SwitchMenuRow){.label = "Mute voice", .action = MIXER_MUTE_VOICE, .adjustable = true};
        SDL_strlcpy(rows[n].value, (st.mute_mask & VOLUME_USER_MUTE_VOICE) ? "On" : "Off", sizeof(rows[n].value));
        ++n;
    }

    rows[n] = (SwitchMenuRow){.label = "Reset audio mixer", .action = MIXER_RESET};
    SDL_strlcpy(rows[n].value, "100%", sizeof(rows[n].value));
    ++n;
    return n;
}

static void activate(void *context, int action, int direction, char *status)
{
    (void)context;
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
            snprintf(status, SWITCH_MENU_STATUS, "Audio mixer reset to 100%%.");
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
            snprintf(status, SWITCH_MENU_STATUS, "Queued for when the game resumes.");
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
    "png", present, capture, options, activate, page_options
};

bool switch_menu35_poll(SDL_Renderer *renderer)
{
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
