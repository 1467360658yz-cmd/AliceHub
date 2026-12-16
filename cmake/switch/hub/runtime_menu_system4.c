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

enum { CTRL_SKIP, GAME_SPEED, FONT_SCALE, SCROLLBAR_SCALE, UPSCALER, RESTART_GAME, LOCK_BASE = 100, ACTION_BASE = 200 };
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
    modifier_api_reload_upscaler();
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
        rows[4] = (SwitchMenuRow){.label = "Image upscaling", .action = UPSCALER, .adjustable = true};
        SDL_strlcpy(rows[4].value, upscaler_label(current_upscaler_mode()), sizeof(rows[4].value));
        rows[5] = (SwitchMenuRow){.label = "Restart game", .action = RESTART_GAME, .confirm = true, .close_after = true};
        SDL_strlcpy(rows[5].value, "Reset", sizeof(rows[5].value));
        return 6;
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

static int step_mixer_pct(int current, int direction, int max_pct)
{
    int next = current + (direction < 0 ? -10 : 10);
    if (next < 0)
        next = 0;
    if (next > max_pct)
        next = max_pct;
    return next;
}

static void format_slot_time(double ts_ms, char out[24])
{
    if (ts_ms <= 0.0) {
        SDL_strlcpy(out, "Saved", 24);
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
    if (!ok || strftime(out, 24, "%m-%d %H:%M", &tm_buf) == 0)
        SDL_strlcpy(out, "Saved", 24);
}

typedef struct {
    bool exists;
    bool compatible;
    double timestamp_ms;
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
        }
    }
    cJSON_Delete(root);
    return ok;
}

static size_t page_options(void *context, SwitchMenuPage page, SwitchMenuRow *rows)
{
    (void)context;
    if (page == SWITCH_MENU_PAGE_QUICKSAVE) {
        static const char *const save_labels[QUICKSAVE_MAX_SLOTS] = {
            "Save slot 1", "Save slot 2", "Save slot 3", "Save slot 4", "Save slot 5",
            "Save slot 6", "Save slot 7", "Save slot 8", "Save slot 9", "Save slot 10"
        };
        static const char *const load_labels[QUICKSAVE_MAX_SLOTS] = {
            "Load slot 1", "Load slot 2", "Load slot 3", "Load slot 4", "Load slot 5",
            "Load slot 6", "Load slot 7", "Load slot 8", "Load slot 9", "Load slot 10"
        };
        static const char *const del_labels[QUICKSAVE_MAX_SLOTS] = {
            "Delete slot 1", "Delete slot 2", "Delete slot 3", "Delete slot 4", "Delete slot 5",
            "Delete slot 6", "Delete slot 7", "Delete slot 8", "Delete slot 9", "Delete slot 10"
        };
        QuickSaveSlotInfo slots[QUICKSAVE_MAX_SLOTS];
        if (!load_quicksave_slots(slots))
            return 0;
        bool movie = modifier_api_is_movie_playing();
        size_t n = 0;
        for (int i = 0; i < QUICKSAVE_MAX_SLOTS && n + 3 <= SWITCH_MENU_ROWS; ++i) {
            int slot = i + 1;
            const QuickSaveSlotInfo *info = &slots[i];
            char ts[24];
            if (info->exists)
                format_slot_time(info->timestamp_ms, ts);
            else
                SDL_strlcpy(ts, "Empty", sizeof(ts));

            rows[n] = (SwitchMenuRow){
                .label = save_labels[i],
                .action = QS_SAVE_BASE + slot,
                .confirm = !movie && info->exists,
                .close_after = !movie,
            };
            SDL_strlcpy(rows[n].value, movie ? "Movie" : ts, sizeof(rows[n].value));
            ++n;

            bool loadable = !movie && info->exists && info->compatible;
            rows[n] = (SwitchMenuRow){
                .label = load_labels[i],
                .action = QS_LOAD_BASE + slot,
                .confirm = loadable,
                .close_after = loadable,
            };
            if (movie)
                SDL_strlcpy(rows[n].value, "Movie", sizeof(rows[n].value));
            else if (!info->exists)
                SDL_strlcpy(rows[n].value, "Empty", sizeof(rows[n].value));
            else if (!info->compatible)
                SDL_strlcpy(rows[n].value, "Mismatch", sizeof(rows[n].value));
            else
                SDL_strlcpy(rows[n].value, ts, sizeof(rows[n].value));
            ++n;

            rows[n] = (SwitchMenuRow){
                .label = del_labels[i],
                .action = QS_DELETE_BASE + slot,
                .confirm = info->exists,
                .close_after = false,
            };
            SDL_strlcpy(rows[n].value, info->exists ? "Clear" : "Empty", sizeof(rows[n].value));
            ++n;
        }
        return n;
    }

    if (page == SWITCH_MENU_PAGE_AUDIO_MIXER) {
        struct mixer_user_state st;
        memset(&st, 0, sizeof(st));
        mixer_get_user_volumes(&st);
        size_t n = 0;

        rows[n] = (SwitchMenuRow){.label = "Master volume", .action = MIXER_MASTER, .adjustable = true};
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.master_pct);
        ++n;

        rows[n] = (SwitchMenuRow){.label = "Mute master", .action = MIXER_MUTE_MASTER, .adjustable = true};
        SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_MASTER) ? "On" : "Off", sizeof(rows[n].value));
        ++n;

        rows[n] = (SwitchMenuRow){.label = "BGM volume", .action = MIXER_BGM, .adjustable = true};
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.bgm_pct);
        ++n;

        rows[n] = (SwitchMenuRow){.label = "Mute BGM", .action = MIXER_MUTE_BGM, .adjustable = true};
        SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_BGM) ? "On" : "Off", sizeof(rows[n].value));
        ++n;

        rows[n] = (SwitchMenuRow){.label = "SE volume", .action = MIXER_SE, .adjustable = true};
        snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.se_pct);
        ++n;

        rows[n] = (SwitchMenuRow){.label = "Mute SE", .action = MIXER_MUTE_SE, .adjustable = true};
        SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_SE) ? "On" : "Off", sizeof(rows[n].value));
        ++n;

        if (st.has_voice) {
            rows[n] = (SwitchMenuRow){.label = "Voice volume", .action = MIXER_VOICE, .adjustable = true};
            snprintf(rows[n].value, sizeof(rows[n].value), "%d%%", st.voice_pct);
            ++n;

            rows[n] = (SwitchMenuRow){.label = "Mute voice", .action = MIXER_MUTE_VOICE, .adjustable = true};
            SDL_strlcpy(rows[n].value, (st.mute_mask & MIXER_USER_MUTE_VOICE) ? "On" : "Off", sizeof(rows[n].value));
            ++n;
        }

        rows[n] = (SwitchMenuRow){.label = "Reset audio mixer", .action = MIXER_RESET};
        SDL_strlcpy(rows[n].value, "100%", sizeof(rows[n].value));
        ++n;
        return n;
    }

    return 0;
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
    } else if (action == UPSCALER) {
        int delta = direction < 0 ? -1 : 1;
        HubUpscaler cur = current_upscaler_mode();
        HubUpscaler next = (HubUpscaler)(((int)cur + delta + (int)HUB_UPSCALER_COUNT) % (int)HUB_UPSCALER_COUNT);
        apply_upscaler_mode(next);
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
            snprintf(status, SWITCH_MENU_STATUS, "Audio mixer reset to 100%%.");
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
        int slot = action - QS_DELETE_BASE;
        char *res = quicksave_delete_json(slot);
        bool ok = false;
        if (res) {
            cJSON *root = cJSON_Parse(res);
            ok = root && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "ok"));
            cJSON_Delete(root);
            free(res);
        }
        snprintf(status, SWITCH_MENU_STATUS,
                 ok ? "Deleted quick save slot %d." : "Couldn't delete slot %d.", slot);
    } else if (action > QS_LOAD_BASE && action <= QS_LOAD_BASE + QUICKSAVE_MAX_SLOTS) {
        int slot = action - QS_LOAD_BASE;
        if (modifier_api_is_movie_playing()) {
            snprintf(status, SWITCH_MENU_STATUS, "Unavailable during movie playback.");
            return;
        }
        QuickSaveSlotInfo slots[QUICKSAVE_MAX_SLOTS];
        if (!load_quicksave_slots(slots) || !slots[slot - 1].exists) {
            snprintf(status, SWITCH_MENU_STATUS, "Slot %d is empty.", slot);
            return;
        }
        if (!slots[slot - 1].compatible) {
            snprintf(status, SWITCH_MENU_STATUS, "Slot %d does not match this game build.", slot);
            return;
        }
        char err[64] = {0};
        if (quicksave_enqueue_async(true, slot, err, sizeof(err)))
            snprintf(status, SWITCH_MENU_STATUS, "Loading quick save slot %d...", slot);
        else
            snprintf(status, SWITCH_MENU_STATUS, "Quick load failed: %s", err[0] ? err : "busy");
    } else if (action > QS_SAVE_BASE && action <= QS_SAVE_BASE + QUICKSAVE_MAX_SLOTS) {
        int slot = action - QS_SAVE_BASE;
        if (modifier_api_is_movie_playing()) {
            snprintf(status, SWITCH_MENU_STATUS, "Unavailable during movie playback.");
            return;
        }
        char err[64] = {0};
        if (quicksave_enqueue_async(false, slot, err, sizeof(err)))
            snprintf(status, SWITCH_MENU_STATUS, "Saving quick save slot %d...", slot);
        else
            snprintf(status, SWITCH_MENU_STATUS, "Quick save failed: %s", err[0] ? err : "busy");
    } else if (action >= ACTION_BASE) {
        const LiveLocks *locks = current_locks();
        const LiveGameActions *acts = locks ? find_actions(locks->game) : NULL;
        size_t idx = (size_t)(action - ACTION_BASE);
        if (acts && idx < SDL_arraysize(acts->actions) && acts->actions[idx].json) {
            modifier_api_apply_live_action(acts->actions[idx].json);
            if (acts->actions[idx].status)
                snprintf(status, SWITCH_MENU_STATUS, "%s", acts->actions[idx].status);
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
    gfx_switch_menu_capture, options, activate, page_options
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
