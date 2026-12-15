#include "runtime_menu.h"
#include "runtime_menu_engines.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "modifier_api.h"
#include "savedata.h"

enum { CTRL_SKIP, GAME_SPEED, FONT_SCALE, SCROLLBAR_SCALE, RESTART_GAME, LOCK_BASE = 100, ACTION_BASE = 200 };
enum { STREAMER_BIT = 11 };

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
      {NULL, NULL, NULL, false},
      {NULL, NULL, NULL, false}}},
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

static const int font_steps[] = {75, 90, 100, 110, 125, 150, 160};
static const int scrollbar_steps[] = {75, 100, 125, 150, 200, 250, 300};
static const int speed_steps[] = {50, 75, 100, 125, 150, 200, 300, 400, 500};
static char display_path[1024];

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
    FILE *fp = fopen(display_path, "rb");
    if (!fp)
        return;
    char buf[128];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    bool complete = feof(fp) && !ferror(fp);
    fclose(fp);
    if (!complete)
        return;
    buf[len] = 0;
    cJSON *config = cJSON_ParseWithOpts(buf, NULL, true);
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(config, "version");
    const cJSON *font = cJSON_GetObjectItemCaseSensitive(config, "font");
    const cJSON *scrollbar = cJSON_GetObjectItemCaseSensitive(config, "scrollbar");
    if (cJSON_IsNumber(version) && version->valuedouble == 1 &&
        cJSON_IsNumber(font) && font->valuedouble >= 75 && font->valuedouble <= 160 &&
        cJSON_IsNumber(scrollbar) && scrollbar->valuedouble >= 75 && scrollbar->valuedouble <= 300)
        modifier_api_set_ui_scale(font->valueint, scrollbar->valueint);
    cJSON_Delete(config);
}

static int next_scale(int current, int direction, const int *steps, size_t count)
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

static size_t options(void *context, bool modifiers, SwitchMenuRow *rows)
{
    (void)context;
    if (!modifiers) {
        rows[0] = (SwitchMenuRow){.label = "Ctrl skip", .action = CTRL_SKIP, .adjustable = true};
        SDL_strlcpy(rows[0].value, modifier_api_get_ctrl_skip() ? "On" : "Off", sizeof(rows[0].value));
        rows[1] = (SwitchMenuRow){.label = "Game speed", .action = GAME_SPEED, .adjustable = true};
        snprintf(rows[1].value, sizeof(rows[1].value), "%d%%", modifier_api_get_game_speed());
        rows[2] = (SwitchMenuRow){.label = "Text scale (Parts UI)", .action = FONT_SCALE, .adjustable = true};
        snprintf(rows[2].value, sizeof(rows[2].value), "%d%%", modifier_api_get_font_scale());
        rows[3] = (SwitchMenuRow){.label = "Scrollbar scale (Parts UI)", .action = SCROLLBAR_SCALE, .adjustable = true};
        snprintf(rows[3].value, sizeof(rows[3].value), "%d%%", modifier_api_get_scrollbar_scale());
        rows[4] = (SwitchMenuRow){.label = "Restart game", .action = RESTART_GAME, .confirm = true, .close_after = true};
        SDL_strlcpy(rows[4].value, "Reset", sizeof(rows[4].value));
        return 5;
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
            .label = locks->labels[i],
            .action = LOCK_BASE + (int)i,
            .adjustable = true,
            .confirm = high_risk && !enabled,
        };
        SDL_strlcpy(rows[count].value, enabled ? "On" : "Off", sizeof(rows[count].value));
        ++count;
    }
    const LiveGameActions *acts = find_actions(locks->game);
    for (size_t i = 0; acts && i < SDL_arraysize(acts->actions) && acts->actions[i].label; ++i) {
        if (count >= SWITCH_MENU_ROWS)
            break;
        rows[count] = (SwitchMenuRow){
            .label = acts->actions[i].label,
            .action = ACTION_BASE + (int)i,
            .adjustable = false,
            .confirm = acts->actions[i].confirm,
        };
        SDL_strlcpy(rows[count].value, "Run", sizeof(rows[count].value));
        ++count;
    }
    return count;
}

static void activate(void *context, int action, int direction, char *status)
{
    (void)context;
    if (action == CTRL_SKIP) {
        modifier_api_set_ctrl_skip(!modifier_api_get_ctrl_skip());
    } else if (action == GAME_SPEED) {
        int cur = modifier_api_get_game_speed();
        int next = next_scale(cur, direction, speed_steps, SDL_arraysize(speed_steps));
        if (next != cur)
            modifier_api_set_game_speed(next);
    } else if (action == RESTART_GAME) {
        modifier_api_restart_game();
    } else if (action == FONT_SCALE || action == SCROLLBAR_SCALE) {
        int font = modifier_api_get_font_scale(), scrollbar = modifier_api_get_scrollbar_scale();
        if (action == FONT_SCALE)
            font = next_scale(font, direction, font_steps, SDL_arraysize(font_steps));
        else
            scrollbar = next_scale(scrollbar, direction, scrollbar_steps, SDL_arraysize(scrollbar_steps));
        if (font == modifier_api_get_font_scale() && scrollbar == modifier_api_get_scrollbar_scale())
            return;
        modifier_api_set_ui_scale(font, scrollbar);
        if (!save_display(font, scrollbar))
#ifdef ALICEHUB_LINUX
            snprintf(status, SWITCH_MENU_STATUS, "Applied for this session; couldn't save settings.");
#else
            snprintf(status, SWITCH_MENU_STATUS, "Applied for this session; couldn't save to SD.");
#endif
    } else if (action >= ACTION_BASE) {
        const LiveLocks *locks = current_locks();
        const LiveGameActions *acts = locks ? find_actions(locks->game) : NULL;
        size_t idx = (size_t)(action - ACTION_BASE);
        if (acts && idx < SDL_arraysize(acts->actions) && acts->actions[idx].json) {
            modifier_api_apply_live_action(acts->actions[idx].json);
            if (acts->actions[idx].status)
                snprintf(status, SWITCH_MENU_STATUS, "%s", acts->actions[idx].status);
        }
    } else {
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
    gfx_switch_menu_capture, options, activate
};

bool switch_menu4_poll(void)
{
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
