#include "runtime_menu.h"
#include "runtime_menu_engines.h"

#include <stdio.h>
#include <string.h>
#include "escalayer_modifier.h"
#include "gfx.h"

static bool ctrl_skip;

enum {
    CTRL_SKIP = 0,
    RESTART_GAME = 1,
    ACT_BASE = 10,
    LOCK_BASE = 30,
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
};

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
        rows[1] = (SwitchMenuRow){.label = "Restart game", .action = RESTART_GAME, .confirm = true, .close_after = true};
        SDL_strlcpy(rows[1].value, "Reset", sizeof(rows[1].value));
        return 2;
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

static void activate(void *context, int action, int direction, char *status)
{
    (void)context;
    (void)direction;
    if (action == CTRL_SKIP) {
        ctrl_skip = !ctrl_skip;
        return;
    }
    if (action == RESTART_GAME) {
        ctrl_skip = false;
        xsystem35_modifier_apply_action("sys35_restart_game");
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
    "bmp", present, capture, options, activate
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
