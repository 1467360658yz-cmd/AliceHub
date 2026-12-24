#include "hub.h"
#include "install_transaction.h"
#include "instances.h"
#include "online_download.h"
#include "platform.h"
#include "support_files.h"
#include "ui_anim.h"
#include "update_screen.h"
#include "webdav_sync.h"
#include "../picker_art.h"
#include "../picker_renderer.h"

#include <curl/curl.h>
#include <errno.h>
#ifdef ALICEHUB_WINDOWS
#include <locale.h>
#endif
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    const HubScreen *screen;
    size_t focus;
    HubGame game;
    bool has_game;
} Frame;

enum {
    COVER_CACHE_SLOTS = 48,
    CATALOG_ICON_CACHE_SLOTS = 96,
};

typedef struct {
    char key[HUB_PATH_SIZE];
    u16 *image;
    uint64_t last_used;
    bool used;
} ArtworkSlot;

typedef enum {
    HIT_NONE,
    HIT_ONLINE_BANNER,
    HIT_GRID_CARD,
    HIT_LIST_ROW,
    HIT_HINT,
    HIT_DIALOG_DISMISS
} HitKind;

typedef struct {
    int x, y, w, h;
    HitKind kind;
    size_t index;
    HubInput input;
} HitRect;

enum { MAX_HITS = 32, MAX_CONTROLLERS = 8 };

#ifdef ALICEHUB_LINUX
enum {
    PAD_UP        = 1u << 0,
    PAD_DOWN      = 1u << 1,
    PAD_LEFT      = 1u << 2,
    PAD_RIGHT     = 1u << 3,
    PAD_CONFIRM   = 1u << 4,
    PAD_BACK      = 1u << 5,
    PAD_ACTION    = 1u << 6,
    PAD_SECONDARY = 1u << 7,
    PAD_PREV      = 1u << 8,
    PAD_NEXT      = 1u << 9,
};
#endif

struct HubApp {
    Picker picker;
    u16 *logo;
    ArtworkSlot cover_artwork[COVER_CACHE_SLOTS];
    ArtworkSlot catalog_artwork[CATALOG_ICON_CACHE_SLOTS];
    uint64_t artwork_clock;
    bool loaded_artwork;
    bool artwork_pending;
    bool dirty;
    HubLibrary library;
    HubSettings settings;
    HubHandoff returned;
    const HubScreen *screens[64];
    const HubActionEntry *actions[HUB_ACTION_GROUPS][32];
    Frame stack[12];
    size_t screen_count, action_count[HUB_ACTION_GROUPS], depth;
    u64 blocked;
    bool latch_release, running;
    char dialog_title[128], dialog_detail[512], toast[256];
    uint64_t toast_start_ms;
    uint64_t toast_until_ms;
    uint64_t dialog_start_ms;
    uint64_t last_redraw_gen;
    /* Visual polish & transition animation state */
    PickerAmbientBg ambient_bg;
    u16 *bg_cache;
    u16 *prev_frame;
    u16 *curr_frame;
    unsigned cover_accents[COVER_CACHE_SLOTS];
    uint64_t cover_accent_sig[COVER_CACHE_SLOTS];
    bool has_curr_frame;
    bool prev_frame_ready;
    bool bg_cache_valid;
    unsigned bg_cache_accent;
    unsigned current_accent;
    unsigned target_accent;
    bool screen_anim_active;
    uint64_t screen_anim_start_ms;
    uint64_t screen_anim_duration_ms;
    int screen_anim_dir;
    uint64_t last_anim_ms;
    uint64_t frame_dt_ms;
    float card_lift[CARD_COUNT];
    float card_target_lift[CARD_COUNT];
    bool grid_page_init;
    const HubScreen *grid_last_screen;
    size_t grid_last_first;
    bool list_focus_init;
    const HubScreen *list_last_screen;
    size_t list_last_first;
    float list_focus_y;
    float list_target_y;
    float online_glow;
    float online_target_glow;
    HitRect hits[MAX_HITS];
    size_t hit_count;
#ifdef ALICEHUB_LINUX
    SDL_GameController *controllers[MAX_CONTROLLERS];
    u64 prev_pad;
    u64 repeat_dir;
    uint64_t repeat_next_ms;
    uint32_t wakeup_event;
#endif
};

static uint64_t hub_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

static bool https_ready;

bool hub_https_ready(void) { return https_ready; }

static void add_hit(HubApp *app, int x, int y, int w, int h, HitKind kind, size_t index, HubInput input)
{
    if (app->hit_count < MAX_HITS)
        app->hits[app->hit_count++] = (HitRect){
            picker_sx(x), picker_sy(y), picker_sdim_x(w), picker_sdim_y(h), kind, index, input
        };
}

static const HitRect *find_hit(const HubApp *app, int x, int y)
{
    for (size_t i = app->hit_count; i-- > 0; ) {
        const HitRect *h = &app->hits[i];
        if (x >= h->x && x < h->x + h->w && y >= h->y && y < h->y + h->h)
            return h;
    }
    return NULL;
}

#ifndef ALICEHUB_LINUX
static pthread_t switch_asset_sync_thread;
static bool switch_asset_sync_started = false;

static void *switch_asset_sync_worker(void *unused)
{
    (void)unused;
    (void)hub_sync_shared_switch_assets();
    return NULL;
}

static void switch_asset_sync_start(void)
{
    if (switch_asset_sync_started)
        return;
    if (pthread_create(&switch_asset_sync_thread, NULL, switch_asset_sync_worker, NULL) == 0) {
        switch_asset_sync_started = true;
    } else {
        (void)hub_sync_shared_switch_assets();
    }
}

static void switch_asset_sync_join(void)
{
    if (!switch_asset_sync_started)
        return;
    pthread_join(switch_asset_sync_thread, NULL);
    switch_asset_sync_started = false;
}

static u64 switch_stick_directions(const PadState *pad, u64 raw_buttons)
{
    const s32 deadzone = 16384;
    HidAnalogStickState stick = padGetStickPos(pad, 0);
    u64 dir = 0;
    if (stick.x != 0 || stick.y != 0) {
        if (stick.y > deadzone) dir |= HidNpadButton_Up;
        else if (stick.y < -deadzone) dir |= HidNpadButton_Down;
        if (stick.x < -deadzone) dir |= HidNpadButton_Left;
        else if (stick.x > deadzone) dir |= HidNpadButton_Right;
        return dir;
    }
    if (raw_buttons & HidNpadButton_StickLUp) dir |= HidNpadButton_Up;
    if (raw_buttons & HidNpadButton_StickLDown) dir |= HidNpadButton_Down;
    if (raw_buttons & HidNpadButton_StickLLeft) dir |= HidNpadButton_Left;
    if (raw_buttons & HidNpadButton_StickLRight) dir |= HidNpadButton_Right;
    return dir;
}
#endif

#ifdef ALICEHUB_LINUX

static void open_controller_device(HubApp *app, int device_index)
{
    if (!SDL_IsGameController(device_index))
        return;
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(device_index);
    for (size_t i = 0; i < MAX_CONTROLLERS; ++i) {
        if (app->controllers[i]) {
            SDL_Joystick *joy = SDL_GameControllerGetJoystick(app->controllers[i]);
            if (joy && SDL_JoystickInstanceID(joy) == id)
                return;
        }
    }
    for (size_t i = 0; i < MAX_CONTROLLERS; ++i) {
        if (!app->controllers[i]) {
            app->controllers[i] = SDL_GameControllerOpen(device_index);
            return;
        }
    }
}

static void close_controller_id(HubApp *app, SDL_JoystickID id)
{
    for (size_t i = 0; i < MAX_CONTROLLERS; ++i) {
        if (!app->controllers[i])
            continue;
        SDL_Joystick *joy = SDL_GameControllerGetJoystick(app->controllers[i]);
        if (joy && SDL_JoystickInstanceID(joy) == id) {
            SDL_GameControllerClose(app->controllers[i]);
            app->controllers[i] = NULL;
        }
    }
}

static void open_all_controllers(HubApp *app)
{
    int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i)
        open_controller_device(app, i);
}

static void close_all_controllers(HubApp *app)
{
    for (size_t i = 0; i < MAX_CONTROLLERS; ++i) {
        if (app->controllers[i]) {
            SDL_GameControllerClose(app->controllers[i]);
            app->controllers[i] = NULL;
        }
    }
}

#ifdef ALICEHUB_VITA
SDL_Renderer *hub_app_get_renderer(HubApp *app)
{
    return app ? app->picker.renderer : NULL;
}

void hub_app_present_current_frame(HubApp *app)
{
    if (!app || !app->picker.renderer)
        return;
    if (app->picker.texture) {
        SDL_SetRenderDrawColor(app->picker.renderer, 0x0e, 0x10, 0x14, 0xff);
        SDL_RenderClear(app->picker.renderer);
        SDL_RenderCopy(app->picker.renderer, app->picker.texture, NULL, NULL);
    }
    SDL_RenderPresent(app->picker.renderer);
}
#endif

static u64 poll_controllers_mask(const HubApp *app)
{
    u64 mask = 0;
    const int deadzone = 16384;
#ifdef ALICEHUB_VITA
    const bool circle_confirm = hub_vita_confirm_is_circle();
    const SDL_GameControllerButton confirm_btn =
        circle_confirm ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
    const SDL_GameControllerButton back_btn =
        circle_confirm ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B;
#else
    const SDL_GameControllerButton confirm_btn = SDL_CONTROLLER_BUTTON_A;
    const SDL_GameControllerButton back_btn = SDL_CONTROLLER_BUTTON_B;
#endif
    for (size_t i = 0; i < MAX_CONTROLLERS; ++i) {
        SDL_GameController *c = app->controllers[i];
        if (!c || !SDL_GameControllerGetAttached(c))
            continue;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY) < -deadzone)
            mask |= PAD_UP;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY) > deadzone)
            mask |= PAD_DOWN;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX) < -deadzone)
            mask |= PAD_LEFT;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX) > deadzone)
            mask |= PAD_RIGHT;
        if (SDL_GameControllerGetButton(c, confirm_btn))
            mask |= PAD_CONFIRM;
        if (SDL_GameControllerGetButton(c, back_btn) ||
            SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_START))
            mask |= PAD_BACK;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_X))
            mask |= PAD_ACTION;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_Y))
            mask |= PAD_SECONDARY;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER))
            mask |= PAD_PREV;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))
            mask |= PAD_NEXT;
    }
    return mask;
}

static void toggle_fullscreen(HubApp *app)
{
    if (!app->picker.window)
        return;
    app->picker.fullscreen = !app->picker.fullscreen;
    SDL_SetWindowFullscreen(app->picker.window,
                            app->picker.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
    app->dirty = true;
}

void hub_app_suspend_for_child(HubApp *app)
{
    close_all_controllers(app);
    if (app->picker.window) {
        SDL_HideWindow(app->picker.window);
        SDL_PumpEvents();
    }
}

void hub_app_resume_from_child(HubApp *app)
{
    if (app->picker.window) {
        SDL_ShowWindow(app->picker.window);
        SDL_RaiseWindow(app->picker.window);
    }
    SDL_PumpEvents();
    SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
    open_all_controllers(app);
    app->prev_pad = poll_controllers_mask(app);
    app->repeat_dir = 0;
    app->repeat_next_ms = 0;
    app->dirty = true;
    hub_wait_for_release(app);
}
#endif

static void clear_artwork_slots(ArtworkSlot *slots, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        free(slots[i].image);
        slots[i] = (ArtworkSlot){0};
    }
}

static void clear_artwork(HubApp *app)
{
    clear_artwork_slots(app->cover_artwork, COVER_CACHE_SLOTS);
    clear_artwork_slots(app->catalog_artwork, CATALOG_ICON_CACHE_SLOTS);
    app->artwork_clock = 0;
    app->artwork_pending = false;
}

static const u16 *visible_artwork(HubApp *app, size_t index, HubArtworkKey lookup,
                                  const void *data, bool cover)
{
    char key[HUB_PATH_SIZE];
    if (!lookup || !lookup(data, index, key))
        return NULL;
    ArtworkSlot *slots = cover ? app->cover_artwork : app->catalog_artwork;
    size_t capacity = cover ? COVER_CACHE_SLOTS : CATALOG_ICON_CACHE_SLOTS;
    size_t victim = 0;
    uint64_t oldest = UINT64_MAX;
    for (size_t i = 0; i < capacity; ++i) {
        ArtworkSlot *s = &slots[i];
        if (s->used && !strcmp(s->key, key)) {
            s->last_used = ++app->artwork_clock;
            return s->image;
        }
        if (!s->used) {
            victim = i;
            oldest = 0;
        } else if (oldest != 0 && s->last_used < oldest) {
            oldest = s->last_used;
            victim = i;
        }
    }
    /* A page turn can start inside hub_grid_art/hub_list_art, after the
     * frame's load budget was set. Keep that first animation frame I/O free. */
    if (app->loaded_artwork || app->screen_anim_active) {
        app->artwork_pending = true;
        return NULL;
    }
    app->loaded_artwork = true;
    ArtworkSlot *cached = &slots[victim];
    free(cached->image);
    snprintf(cached->key, sizeof(cached->key), "%s", key);
    cached->used = true;
    cached->last_used = ++app->artwork_clock;
#ifdef ALICEHUB_VITA
    cached->image = cover ? picker_art_cover(key, picker_sdim_x(ART_WIDTH), picker_sdim_y(ART_HEIGHT))
                          : picker_art_catalog(key, picker_sdim_x(48), picker_sdim_y(48));
#else
    cached->image = cover ? picker_art_cover(key, ART_WIDTH, ART_HEIGHT) : picker_art_catalog(key, 48, 48);
#endif
    return cached->image;
}

static uint64_t cover_slot_sig(const char *key, const u16 *image)
{
    uint64_t h = 14695981039346656037ULL;
    for (const unsigned char *p = (const unsigned char *)key; *p; ++p) {
        h ^= *p;
        h *= 1099511628211ULL;
    }
    h ^= (uint64_t)(uintptr_t)image * 0x9e3779b97f4a7c15ULL;
    const size_t aw = (size_t)picker_sdim_x(ART_WIDTH);
    const size_t ah = (size_t)picker_sdim_y(ART_HEIGHT);
    h ^= ((uint64_t)image[0] << 16) ^ ((uint64_t)image[aw * ah / 2] << 32);
    return h ? h : 1ULL;
}

static unsigned cached_cover_accent(HubApp *app, const u16 *image)
{
    if (!app || !image)
        return 0;
    const int aw = picker_sdim_x(ART_WIDTH);
    const int ah = picker_sdim_y(ART_HEIGHT);
    for (size_t i = 0; i < COVER_CACHE_SLOTS; ++i) {
        if (app->cover_artwork[i].used && app->cover_artwork[i].image == image) {
            uint64_t sig = cover_slot_sig(app->cover_artwork[i].key, image);
            if (app->cover_accent_sig[i] != sig || app->cover_accents[i] == 0) {
                app->cover_accent_sig[i] = sig;
                app->cover_accents[i] = ui_extract_cover_accent(image, aw, ah, PRIMARY);
            }
            return app->cover_accents[i];
        }
    }
    return ui_extract_cover_accent(image, aw, ah, PRIMARY);
}

static void start_screen_transition(HubApp *app, int dir, uint64_t duration_ms)
{
    if (!app->prev_frame || !app->curr_frame || !app->has_curr_frame)
        return;
    memcpy(app->prev_frame, app->curr_frame, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
    app->screen_anim_active = true;
    app->screen_anim_start_ms = hub_monotonic_ms();
    app->screen_anim_duration_ms = duration_ms > 0 ? duration_ms : 200u;
    app->screen_anim_dir = dir;
}

static void start_page_transition(HubApp *app, int dir, uint64_t duration_ms)
{
    if (!app->prev_frame || !app->prev_frame_ready)
        return;
    app->screen_anim_active = true;
    app->screen_anim_start_ms = hub_monotonic_ms();
    app->screen_anim_duration_ms = duration_ms > 0 ? duration_ms : 180u;
    app->screen_anim_dir = dir;
}

static unsigned lookup_game_accent(HubApp *app, const HubGame *game)
{
    if (!app || !game)
        return ACCENT_ROSE;
    char key[HUB_PATH_SIZE];
    if (!hub_game_path(hub_root(), game, key))
        return ACCENT_ROSE;
    for (size_t i = 0; i < COVER_CACHE_SLOTS; ++i) {
        const ArtworkSlot *s = &app->cover_artwork[i];
        if (s->used && s->image && !strcmp(s->key, key)) {
            unsigned acc = cached_cover_accent(app, s->image);
            if (acc)
                return acc;
        }
    }
    switch (game->engine) {
    case HUB_XSYSTEM4: return ACCENT_ROSE;
    case HUB_XSYSTEM35: return ACCENT_CYAN;
    case HUB_SYSTEM3: return ACCENT_AMBER;
    default: return PRIMARY;
    }
}

static void engine_pill_colors(const char *label, unsigned *bg, unsigned *border, unsigned *fg)
{
    if (label && strstr(label, "System 4")) {
        *bg = 0x34192B;
        *border = ACCENT_ROSE;
        *fg = 0xFF9AC2;
    } else if (label && strstr(label, "System 3.5")) {
        *bg = 0x152B3B;
        *border = ACCENT_CYAN;
        *fg = 0x8AD8FF;
    } else if (label && (strstr(label, "System 3") || strstr(label, "System 1"))) {
        *bg = 0x332714;
        *border = ACCENT_AMBER;
        *fg = 0xFFD479;
    } else {
        *bg = CHIP;
        *border = PRIMARY;
        *fg = 0xBFCBFF;
    }
}

static const char *screen_breadcrumb_label(const Frame *frame)
{
    if (!frame || !frame->screen || !frame->screen->id)
        return "";
    const char *id = frame->screen->id;
    if (!strcmp(id, "library"))
        return hub_tr("游戏库", "ライブラリ", "Library");
    if (!strcmp(id, "details"))
        return (frame->has_game && frame->game.name[0]) ? frame->game.name : hub_tr("详情", "詳細", "Details");
    if (!strcmp(id, "online.catalog") || !strncmp(id, "online.", 7))
        return hub_tr("在线下载", "オンライン", "Online");
    if (!strcmp(id, "settings"))
        return hub_tr("设置", "設定", "Settings");
    if (!strcmp(id, "mods") || !strncmp(id, "mods.", 5))
        return hub_tr("MOD 管理", "MOD", "Mods");
    if (!strcmp(id, "save.manager") || !strncmp(id, "saves.", 6))
        return hub_tr("存档管理", "セーブ管理", "Saves");
    if (!strncmp(id, "allcg.", 6))
        return hub_tr("全 CG 存档", "全CGセーブ", "All-CG");
    if (!strcmp(id, "save.editor") || !strncmp(id, "save.editor.", 12))
        return hub_tr("修改器", "セーブ編集", "Modifier");
    if (!strcmp(id, "official.store"))
        return hub_tr("支持正版", "正規版", "Official");
    if (!strncmp(id, "webdav.", 7))
        return "WebDAV";
    if (!strncmp(id, "controller.", 11))
        return hub_tr("手柄", "操作", "Controls");
    if (!strncmp(id, "import.", 7))
        return hub_tr("导入", "インポート", "Import");
    if (!strncmp(id, "update.", 7))
        return hub_tr("更新", "更新", "Updates");
    if (!strncmp(id, "support.", 8))
        return hub_tr("支持", "サポート", "Support");
    if (!strcmp(id, "details.upscaler"))
        return hub_tr("画面超分", "超解像", "Upscaling");
    if (!strcmp(id, "details.encoding"))
        return hub_tr("编码", "文字コード", "Encoding");
    if (!strcmp(id, "details.boot"))
        return hub_tr("启动入口", "起動", "Boot");
    if (!strcmp(id, "details.font_scale"))
        return hub_tr("字体", "文字サイズ", "Font");
    if (!strncmp(id, "instances", 9))
        return hub_tr("多实例", "インスタンス", "Instances");
    return id;
}

bool hub_register_screen(HubApp *app, const HubScreen *screen)
{
    if (!screen || !screen->id || !*screen->id || !screen->draw)
        return false;
    if (app->screen_count == sizeof(app->screens) / sizeof(*app->screens)) {
        fprintf(stderr, "Hub screen registry full: %s\n", screen->id);
        return false;
    }
    for (size_t i = 0; i < app->screen_count; ++i)
        if (!strcmp(app->screens[i]->id, screen->id))
            return false;
    app->screens[app->screen_count++] = screen;
    return true;
}

bool hub_register_action(HubApp *app, HubActionGroup group, const HubActionEntry *entry)
{
    if ((unsigned)group >= HUB_ACTION_GROUPS || !entry || (!entry->label && !entry->label_fn) ||
        !entry->screen_id ||
        app->action_count[group] == sizeof(app->actions[group]) / sizeof(*app->actions[group]))
        return false;
    for (size_t i = 0; i < app->action_count[group]; ++i)
        if (!strcmp(app->actions[group][i]->screen_id, entry->screen_id))
            return false;
    app->actions[group][app->action_count[group]++] = entry;
    return true;
}

const HubActionEntry *hub_action_entry(const HubApp *app, HubActionGroup group,
                                      const HubGame *game, size_t index)
{
    if ((unsigned)group >= HUB_ACTION_GROUPS)
        return NULL;
    for (size_t i = 0; i < app->action_count[group]; ++i) {
        const HubActionEntry *entry = app->actions[group][i];
        if ((!entry->available || entry->available(game)) && !index--)
            return entry;
    }
    return NULL;
}

bool hub_push(HubApp *app, const char *id, const HubGame *game)
{
    if (app->depth == sizeof(app->stack) / sizeof(*app->stack))
        return false;
    for (size_t i = 0; i < app->screen_count; ++i) {
        if (!strcmp(app->screens[i]->id, id)) {
            if (app->depth > 0)
                start_screen_transition(app, +1, 210u);
            Frame *frame = &app->stack[app->depth++];
            *frame = (Frame){.screen = app->screens[i], .focus = (size_t)-1};
            if (game) {
                frame->game = *game;
                frame->has_game = true;
                app->target_accent = lookup_game_accent(app, game);
            } else if (app->depth == 1) {
                app->target_accent = ACCENT_ROSE;
            }
            app->list_focus_init = false;
            app->grid_page_init = false;
            app->online_glow = 0.0f;
            app->online_target_glow = 0.0f;
            memset(app->card_lift, 0, sizeof(app->card_lift));
            memset(app->card_target_lift, 0, sizeof(app->card_target_lift));
            hub_wait_for_release(app);
            app->dirty = true;
            return true;
        }
    }
    return false;
}

bool hub_pop(HubApp *app)
{
    if (app->depth <= 1)
        return false;
    start_screen_transition(app, -1, 210u);
    --app->depth;
    Frame *top = &app->stack[app->depth - 1];
    app->target_accent = top->has_game ? lookup_game_accent(app, &top->game) : ACCENT_ROSE;
    app->list_focus_init = false;
    app->grid_page_init = false;
    app->online_glow = 0.0f;
    app->online_target_glow = 0.0f;
    memset(app->card_lift, 0, sizeof(app->card_lift));
    memset(app->card_target_lift, 0, sizeof(app->card_target_lift));
    hub_wait_for_release(app);
    app->dirty = true;
    return true;
}

void hub_wait_for_release(HubApp *app) { app->latch_release = true; }
void hub_request_quit(HubApp *app) { app->running = false; }
const HubLibrary *hub_library(const HubApp *app) { return &app->library; }
bool hub_refresh_library(HubApp *app)
{
    if (!hub_library_scan(&app->library, hub_root()))
        return false;
    size_t count = 0;
    for (size_t i = 0; i < app->library.count; ++i)
        if (!hub_install_pending(hub_root(), &app->library.games[i]))
            app->library.games[count++] = app->library.games[i];
    app->library.count = count;
    hub_library_sort(&app->library, app->settings.sort);
    clear_artwork_slots(app->cover_artwork, COVER_CACHE_SLOTS);
    app->artwork_pending = false;
    hub_details_invalidate();
    app->dirty = true;
    return true;
}

HubSettings *hub_settings(HubApp *app) { return &app->settings; }
bool hub_apply_settings(HubApp *app, const HubSettings *settings)
{
    if (!hub_settings_save(hub_root(), settings))
        return false;
    app->settings = *settings;
    hub_language_apply(settings->language, hub_system_language());
    picker_set_prefer_jp(&app->picker, hub_effective_language() == HUB_LANG_JA);
    hub_library_sort(&app->library, settings->sort);
    app->dirty = true;
    return true;
}
const char *hub_returned_instance(const HubApp *app) { return app->returned.game.instance_id; }

void hub_dialog(HubApp *app, const char *title, const char *detail)
{
    snprintf(app->dialog_title, sizeof(app->dialog_title), "%s", title);
    snprintf(app->dialog_detail, sizeof(app->dialog_detail), "%s", detail);
    app->dialog_start_ms = hub_monotonic_ms();
    app->dirty = true;
    hub_wait_for_release(app);
}

void hub_toast(HubApp *app, const char *message)
{
    uint64_t now = hub_monotonic_ms();
    snprintf(app->toast, sizeof(app->toast), "%s", message);
    app->toast_start_ms = now;
    app->toast_until_ms = now + 2600u;
    app->dirty = true;
}

static void launch_error(HubApp *app, const HubGame *game, const char *title, const char *detail)
{
    hub_support_record_error(hub_root(), game, detail);
    hub_dialog(app, title, detail);
}

void hub_launch(HubApp *app, const HubGame *game)
{
    if (hub_online_worker_busy() || hub_webdav_worker_busy()) {
        hub_dialog(app, hub_tr("无法启动游戏", "ゲームを起動できません", "Cannot start game"),
                   hub_tr("后台在线任务正在运行，请等待完成或取消后再启动游戏。",
                          "オンライン処理が進行中です。完了またはキャンセルしてから起動してください。",
                          "An online task is still running. Wait for it to finish or cancel it before launching."));
        return;
    }
    hub_webdav_sync_before_launch(hub_root(), game);
#ifndef ALICEHUB_LINUX
    switch_asset_sync_join();
#endif
    char error[160] = {0};
    if (!hub_launch_game(app, game, error)) {
        launch_error(app, game, hub_tr("无法启动游戏", "ゲームを起動できません", "Cannot start game"),
                     *error ? error : hub_tr("引擎启动失败。", "エンジンの起動に失敗しました。", "Engine launch failed."));
    }
#if defined(ALICEHUB_LINUX) && !defined(ALICEHUB_VITA)
    else {
        hub_webdav_start_exit_upload(hub_root(), game);
    }
#endif
}

bool hub_move_focus(size_t *focus, size_t count, size_t columns, size_t page, HubInput event)
{
    if (!count || !columns || !page)
        return false;
    if (*focus >= count)
        *focus = 0;
    size_t step;
    switch (event) {
    case HUB_LEFT: case HUB_RIGHT: step = 1; break;
    case HUB_UP: case HUB_DOWN: step = columns; break;
    case HUB_PREV_PAGE: case HUB_NEXT_PAGE: step = page; break;
    default: return false;
    }
    if (event == HUB_LEFT || event == HUB_UP || event == HUB_PREV_PAGE)
        *focus = step > *focus ? 0 : *focus - step;
    else
        *focus += step < count - *focus ? step : count - *focus - 1;
    return true;
}

void hub_heading(HubApp *app, const char *title, const char *subtitle)
{
    Picker *p = &app->picker;
    unsigned accent = app->current_accent ? app->current_accent : PRIMARY;
    if (subtitle && *subtitle) {
        picker_panel(p, 64, 134, 4, 16, 2, accent);
        picker_label(p, 78, 148, 1216, 17, ui_lerp_rgb24(accent, INK, 90u), subtitle);
    }
    picker_label(p, 64, 204, 1216, 42, INK, title);
}

void hub_library_heading(HubApp *app, const char *subtitle, bool online_focused)
{
    Picker *p = &app->picker;
    if (online_focused)
        app->target_accent = ACCENT_ROSE;
    app->online_target_glow = online_focused ? 1.0f : 0.0f;
    if (app->frame_dt_ms > 0)
        ui_step_exp_f(&app->online_glow, app->online_target_glow, app->frame_dt_ms, 38.0f, 0.015f);
    unsigned accent = app->current_accent ? app->current_accent : ACCENT_ROSE;
    float glow = app->online_glow;
    int lift = ui_lerp_i(0, 3, glow);
    int by = 118 - lift;
    if (glow > 0.05f)
        picker_shadow(p, 64, by, 1152, 60, 16, 8, 5, (unsigned)(120.0f * glow));
    else
        picker_shadow(p, 64, by, 1152, 60, 16, 4, 3, 60u);
    unsigned top_bg = ui_lerp_rgb24(0x191F30, ui_lerp_rgb24(0x212B4A, accent, 42u), (unsigned)(glow * 255.0f));
    unsigned bot_bg = ui_lerp_rgb24(0x141826, ui_lerp_rgb24(0x18203A, accent, 22u), (unsigned)(glow * 255.0f));
    picker_gradient_panel(p, 64, by, 1152, 60, 16, top_bg, bot_bg, 255u);
    /* Left luminous accent rail */
    picker_panel(p, 68, by + 11, 4, 38, 2, online_focused ? accent : ui_lerp_rgb24(accent, OUTLINE, 150u));
    /* Crisp AA outer border */
    unsigned border_col = online_focused ? ui_lerp_rgb24(PRIMARY, accent, 110u) : OUTLINE;
    picker_stroke_aa(p, 64, by, 1152, 60, 16, online_focused ? 2 : 1, border_col, online_focused ? 245u : 185u);
    /* Subtle top glass highlight */
    picker_panel_alpha(p, 84, by + 1, 1112, 1, 0, 0xFFFFFF, online_focused ? 44u : 22u);

    picker_label(p, 90, by + 39, 760, 26, INK, hub_tr("在线下载", "オンラインダウンロード", "Online Download"));

    const char *cta = hub_tr("浏览目录  ›", "カタログを見る  ›", "Browse catalog  ›");
    int cta_w = picker_text_width(p, 18, cta) + 32;
    int cta_x = 1216 - cta_w - 16;
    if (online_focused) {
        picker_gradient_panel(p, cta_x, by + 12, cta_w, 36, 18,
                              ui_lerp_rgb24(PRIMARY, 0xFFFFFF, 35u), PRIMARY, 255u);
        picker_label_centered(p, cta_x, by + 12, cta_w, 36, 18, ON_PRIMARY, cta);
    } else {
        picker_panel(p, cta_x, by + 12, cta_w, 36, 18, 0x202840);
        picker_stroke_aa(p, cta_x, by + 12, cta_w, 36, 18, 1, OUTLINE, 180u);
        picker_label_centered(p, cta_x, by + 12, cta_w, 36, 18, PRIMARY, cta);
    }

    picker_label(p, 64, 224, 370, 34, INK, hub_tr("我的游戏", "ゲーム一覧", "Your games"));
    if (subtitle && *subtitle) {
        int title_w = picker_text_width(p, 34, hub_tr("我的游戏", "ゲーム一覧", "Your games"));
        int sub_x = 64 + title_w + 22;
        if (sub_x < 240) sub_x = 240;
        if (sub_x > 400) sub_x = 400;
        picker_label(p, sub_x, 221, 1020, 17, MUTED, subtitle);
    }
    add_hit(app, 64, 115, 1152, 64, HIT_ONLINE_BANNER, 0, HUB_CONFIRM);
}

void hub_link_card(HubApp *app, const char *detail, const char *url)
{
    Picker *p = &app->picker;
    picker_shadow(p, 64, 240, 1152, 152, 20, 6, 4, 85u);
    picker_gradient_panel(p, 64, 240, 1152, 152, 20, SURFACE_HI, SURFACE, 255u);
    picker_stroke_aa(p, 64, 240, 1152, 152, 20, 1, OUTLINE, 200u);
    picker_panel_alpha(p, 84, 241, 1112, 1, 0, 0xFFFFFF, 26u);
    picker_label(p, 96, 298, 1184, 24, INK, detail);
    picker_label(p, 96, 353, 1184, 21, PRIMARY, url);
}

void hub_hints(HubApp *app, const char *confirm, const char *back, const char *action)
{
    hub_hints_extra(app, confirm, back, action, NULL, true);
}

void hub_hints_extra(HubApp *app, const char *confirm, const char *back, const char *action,
                     const char *secondary, bool paging)
{
    Picker *p = &app->picker;
    picker_panel_alpha(p, 0, 631, PICKER_DESIGN_WIDTH, 1, 0, 0xFFFFFF, 28u);
    picker_gradient_panel(p, 0, 632, PICKER_DESIGN_WIDTH, 88, 0, 0x131724, 0x0D1018, 255u);
    if (paging) {
        picker_hint(p, 64, "L", hub_tr("上一页", "前のページ", "Previous"), false);
        picker_hint(p, 268, "R", hub_tr("下一页", "次のページ", "Next"), false);
    }
#ifdef ALICEHUB_VITA
    const bool circle_confirm = hub_vita_confirm_is_circle();
    const char *key_secondary = "△";
    const char *key_action = "□";
    const char *key_confirm = circle_confirm ? "○" : "×";
    const char *key_back = circle_confirm ? "×" : "○";
#else
    const char *key_secondary = "Y";
    const char *key_action = "X";
    const char *key_confirm = "A";
    const char *key_back = "B";
#endif
    if (secondary)
        picker_hint(p, 488, key_secondary, secondary, false);
    if (action)
        picker_hint(p, 680, key_action, action, false);
    if (confirm)
        picker_hint(p, 892, key_confirm, confirm, true);
    if (back)
        picker_hint(p, 1094, key_back, back, false);
    if (paging) {
        add_hit(app, 64, 646, 196, 48, HIT_HINT, 0, HUB_PREV_PAGE);
        add_hit(app, 268, 646, 196, 48, HIT_HINT, 0, HUB_NEXT_PAGE);
    }
    if (secondary)
        add_hit(app, 488, 646, 184, 48, HIT_HINT, 0, HUB_SECONDARY);
    if (action)
        add_hit(app, 680, 646, 200, 48, HIT_HINT, 0, HUB_ACTION);
    if (confirm)
        add_hit(app, 892, 646, 194, 48, HIT_HINT, 0, HUB_CONFIRM);
    if (back)
        add_hit(app, 1094, 646, 152, 48, HIT_HINT, 0, HUB_BACK);
}

static size_t hub_utf8_char_len(const char *s)
{
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80u) return 1;
    if ((c & 0xe0u) == 0xc0u && s[1]) return 2;
    if ((c & 0xf0u) == 0xe0u && s[1] && s[2]) return 3;
    if ((c & 0xf8u) == 0xf0u && s[1] && s[2] && s[3]) return 4;
    return 1;
}

static size_t hub_wrap_lines(Picker *p, int size, int max_width, const char *text,
                             char lines[][256], size_t max_lines)
{
    if (!text || !*text || max_lines == 0)
        return 0;
    size_t count = 0;
    const char *cur = text;
    while (*cur && count < max_lines) {
        while (*cur == ' ')
            ++cur;
        if (!*cur)
            break;
        if (count + 1 == max_lines) {
            snprintf(lines[count], 256, "%s", cur);
            ++count;
            break;
        }
        size_t fit = 0;
        size_t last_space = 0;
        size_t pos = 0;
        char probe[256];
        while (cur[pos]) {
            if (cur[pos] == '\n') {
                fit = pos;
                break;
            }
            size_t clen = hub_utf8_char_len(cur + pos);
            if (pos + clen >= sizeof(probe))
                break;
            memcpy(probe, cur, pos + clen);
            probe[pos + clen] = '\0';
            if (picker_text_width(p, size, probe) > max_width)
                break;
            pos += clen;
            fit = pos;
            if (clen == 1 && (cur[pos - 1] == ' ' || cur[pos - 1] == '/' || cur[pos - 1] == ':' || cur[pos - 1] == ','))
                last_space = pos;
        }
        if (cur[pos] && cur[pos] != '\n' && last_space > 0)
            fit = last_space;
        if (fit == 0)
            fit = hub_utf8_char_len(cur);
        size_t copy_len = fit;
        while (copy_len > 0 && cur[copy_len - 1] == ' ')
            --copy_len;
        if (copy_len >= 256)
            copy_len = 255;
        memcpy(lines[count], cur, copy_len);
        lines[count][copy_len] = '\0';
        ++count;
        cur += fit;
        if (*cur == '\n')
            ++cur;
    }
    return count;
}

void hub_empty(HubApp *app, const char *title, const char *detail)
{
    app->list_focus_init = false;
    memset(app->card_lift, 0, sizeof(app->card_lift));
    memset(app->card_target_lift, 0, sizeof(app->card_target_lift));
    Picker *p = &app->picker;
    picker_shadow(p, 64, 246, 1152, 330, 22, 8, 5, 90u);
    picker_gradient_panel(p, 64, 246, 1152, 330, 22, SURFACE_HI, SURFACE, 255u);
    picker_stroke_aa(p, 64, 246, 1152, 330, 22, 1, OUTLINE, 200u);
    picker_panel_alpha(p, 86, 247, 1108, 1, 0, 0xFFFFFF, 26u);
    /* Decorative subtle icon badge centered above text */
    picker_gradient_panel(p, 598, 286, 84, 84, 22, 0x262F4D, 0x1B2238, 255u);
    picker_stroke_aa(p, 598, 286, 84, 84, 22, 1, PRIMARY, 140u);
    picker_panel(p, 618, 314, 20, 10, 4, PRIMARY);
    picker_panel(p, 618, 321, 44, 26, 6, PRIMARY);
    picker_label_centered(p, 120, 386, 1040, 44, 32, INK, title);
    char lines[3][256];
    size_t nlines = hub_wrap_lines(p, 21, 1040, detail, lines, 3);
    if (nlines <= 1) {
        picker_label_centered(p, 120, 434, 1040, 34, 21, MUTED, detail);
    } else {
        for (size_t i = 0; i < nlines; ++i)
            picker_label_centered(p, 120, 434 + (int)i * 32, 1040, 30, 21, MUTED, lines[i]);
    }
}

void hub_grid_art(HubApp *app, size_t count, size_t focus, HubItems items, HubArtworkKey artwork, const void *data)
{
    Picker *p = &app->picker;
    if (!count) {
        app->target_accent = ACCENT_ROSE;
        memset(app->card_lift, 0, sizeof(app->card_lift));
        memset(app->card_target_lift, 0, sizeof(app->card_target_lift));
        char empty_detail[160];
        snprintf(empty_detail, sizeof(empty_detail),
                 hub_tr("请将游戏放入对应引擎的 games 目录（%s）。",
                        "ゲームを対応エンジンの games フォルダー（%s）に配置してください。",
                        "Add a game to its engine's games folder (%s)."),
                 hub_storage_label());
        hub_empty(app, hub_tr("暂无可显示的游戏", "表示できるゲームがありません", "No games to show"), empty_detail);
        return;
    }
    const HubScreen *cur_screen = app->depth > 0 ? app->stack[app->depth - 1].screen : NULL;
    size_t first = focus < count ? focus / CARD_COUNT * CARD_COUNT : 0;
    bool fresh_grid = !app->grid_page_init || app->grid_last_screen != cur_screen;
    if (!fresh_grid && app->grid_last_first != first) {
        start_page_transition(app, first > app->grid_last_first ? +1 : -1, 185u);
        memset(app->card_lift, 0, sizeof(app->card_lift));
    }
    app->grid_page_init = true;
    app->grid_last_screen = cur_screen;
    app->grid_last_first = first;

    size_t active_slot = (focus >= first && focus < first + CARD_COUNT && focus < count)
        ? (focus - first)
        : SIZE_MAX;
    for (size_t s = 0; s < CARD_COUNT; ++s) {
        app->card_target_lift[s] = (s == active_slot) ? 1.0f : 0.0f;
        if (fresh_grid)
            app->card_lift[s] = app->card_target_lift[s];
        else if (app->frame_dt_ms > 0)
            ui_step_exp_f(&app->card_lift[s], app->card_target_lift[s], app->frame_dt_ms, 40.0f, 0.015f);
    }

    for (size_t i = first; i < count && i < first + CARD_COUNT; ++i) {
        size_t slot = i - first;
        int x = 64 + (int)slot * 292;
        bool active = i == focus;
        float lift_t = app->card_lift[slot];
        int lift_px = ui_lerp_i(0, 10, lift_t);
        int y = 250 - lift_px;
        int card_h = 326;
        HubItem item = items(data, i);
        const u16 *image = visible_artwork(app, i, artwork, data, true);
        unsigned cover_accent = cached_cover_accent(app, image);
        if (active) {
            unsigned desired = cover_accent ? cover_accent : ACCENT_ROSE;
            if (!cover_accent && item.subtitle) {
                unsigned bg_dummy, border_col, fg_dummy;
                engine_pill_colors(item.subtitle, &bg_dummy, &border_col, &fg_dummy);
                desired = border_col;
            }
            app->target_accent = desired;
        }
        unsigned card_accent = cover_accent ? cover_accent : PRIMARY;

        /* Layered elevation drop shadow */
        if (lift_t > 0.05f) {
            picker_shadow(p, x, y, CARD_WIDTH, card_h, 22, 12, 8 + lift_px / 2, (unsigned)(145.0f * lift_t + 55.0f));
            /* Soft outer accent halo glow */
            picker_stroke_aa(p, x - 3, y - 3, CARD_WIDTH + 6, card_h + 6, 25, 3,
                             card_accent, (unsigned)(72.0f * lift_t));
        } else {
            picker_shadow(p, x, y, CARD_WIDTH, card_h, 22, 5, 4, 65u);
        }

        /* Glass gradient card surface */
        unsigned top_c = ui_lerp_rgb24(0x1B2030, ui_lerp_rgb24(0x232C4A, card_accent, 34u), (unsigned)(lift_t * 255.0f));
        unsigned bot_c = ui_lerp_rgb24(0x141824, ui_lerp_rgb24(0x181F36, card_accent, 18u), (unsigned)(lift_t * 255.0f));
        picker_gradient_panel(p, x, y, CARD_WIDTH, card_h, 22, top_c, bot_c, 255u);

        /* Subtle top specular glass highlight */
        picker_panel_alpha(p, x + 22, y + 1, CARD_WIDTH - 44, 1, 0, 0xFFFFFF, active ? 64u : 26u);

        /* Cover artwork with crisp AA rounded frame */
        if (image)
            picker_image(p, x + 12, y + 12, ART_WIDTH, ART_HEIGHT, 16, image);
        else
            picker_placeholder(p, x + 12, y + 12, item.title);
        picker_stroke_aa(p, x + 12, y + 12, ART_WIDTH, ART_HEIGHT, 16, 1,
                         active ? 0xFFFFFF : OUTLINE, active ? 48u : 110u);

        /* Title & color-coded engine pill badge */
        picker_label(p, x + 18, y + 244, x + CARD_WIDTH - 16, 23, active ? 0xFFFFFF : INK, item.title);
        if (item.subtitle && *item.subtitle) {
            unsigned p_bg, p_bd, p_fg;
            engine_pill_colors(item.subtitle, &p_bg, &p_bd, &p_fg);
            picker_pill(p, x + 16, y + 274, 28, 15, p_bg, p_bd, p_fg, item.subtitle);
        }

        /* Crisp AA accent border around card */
        picker_stroke_aa(p, x, y, CARD_WIDTH, card_h, 22, active ? 2 : 1,
                         active ? ui_lerp_rgb24(card_accent, 0xFFFFFF, 40u) : OUTLINE,
                         active ? 255u : 170u);

        add_hit(app, x, 240, CARD_WIDTH, 340, HIT_GRID_CARD, i, HUB_CONFIRM);
    }

    /* Count badge pill in top-right of section header */
    char position[52];
    if (focus < count)
        snprintf(position, sizeof(position), "%zu / %zu", focus + 1, count);
    else
        snprintf(position, sizeof(position), hub_tr("共 %zu 款游戏", "%zu 本のゲーム", "%zu games"), count);
    int pos_w = picker_text_width(p, 17, position) + 24;
    picker_pill(p, 1216 - pos_w, 200, 30, 17, 0x1A2033, OUTLINE, MUTED, position);

    /* Sleek page indicator dots centered below the card shelf */
    size_t page_count = (count + CARD_COUNT - 1) / CARD_COUNT;
    if (page_count > 1) {
        size_t cur_page = first / CARD_COUNT;
        size_t max_dots = page_count > 12 ? 12 : page_count;
        int dot_gap = 10;
        int total_w = 0;
        for (size_t d = 0; d < max_dots; ++d)
            total_w += (d == (cur_page % max_dots) ? 26 : 8) + (d + 1 < max_dots ? dot_gap : 0);
        int dx = (PICKER_DESIGN_WIDTH - total_w) / 2;
        int dy = 598;
        unsigned accent = app->current_accent ? app->current_accent : PRIMARY;
        for (size_t d = 0; d < max_dots; ++d) {
            bool is_cur = (d == (cur_page % max_dots));
            int dw = is_cur ? 26 : 8;
            picker_panel(p, dx, dy, dw, 8, 4, is_cur ? accent : OUTLINE);
            dx += dw + dot_gap;
        }
    }
}

void hub_grid(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    hub_grid_art(app, count, focus, items, NULL, data);
}

void hub_list_art(HubApp *app, size_t count, size_t focus, HubItems items, HubArtworkKey artwork, const void *data)
{
    Picker *p = &app->picker;
    const size_t page = 5;
    size_t first = focus < count ? focus / page * page : 0;
    const HubScreen *cur_screen = app->depth > 0 ? app->stack[app->depth - 1].screen : NULL;
    if (app->list_focus_init && app->list_last_screen == cur_screen && app->list_last_first != first) {
        start_page_transition(app, first > app->list_last_first ? +1 : -1, 170u);
        app->list_focus_init = false;
    }
    size_t focused_slot = (focus >= first && focus < first + page && focus < count) ? (focus - first) : 0;
    float target_y = (float)(236 + (int)focused_slot * 70);
    app->list_target_y = target_y;
    if (!app->list_focus_init || app->list_last_screen != cur_screen) {
        app->list_focus_y = target_y;
        app->list_focus_init = true;
    } else if (app->frame_dt_ms > 0) {
        ui_step_exp_f(&app->list_focus_y, target_y, app->frame_dt_ms, 34.0f, 0.4f);
    }
    app->list_last_screen = cur_screen;
    app->list_last_first = first;

    unsigned accent = app->current_accent ? app->current_accent : PRIMARY;
    int row_w = count > page ? 1134 : 1152;

    /* Pass 1: Draw all resting list row cards */
    for (size_t i = first; i < count && i < first + page; ++i) {
        int y = 236 + (int)(i - first) * 70;
        picker_gradient_panel(p, 64, y, row_w, 60, 15, 0x191F30, 0x141826, 255u);
        picker_stroke_aa(p, 64, y, row_w, 60, 15, 1, OUTLINE, 145u);
    }

    /* Pass 2: Draw smooth gliding elevated focus card at animated `list_focus_y` */
    if (count > 0 && focus >= first && focus < first + page && focus < count) {
        int fy = (int)(app->list_focus_y + 0.5f);
        picker_shadow(p, 64, fy, row_w, 60, 15, 8, 4, 115u);
        picker_gradient_panel(p, 64, fy, row_w, 60, 15,
                              ui_lerp_rgb24(0x232E52, accent, 38u),
                              ui_lerp_rgb24(0x1B2340, accent, 20u), 255u);
        picker_panel_alpha(p, 84, fy + 1, row_w - 40, 1, 0, 0xFFFFFF, 46u);
        /* Left luminous vertical focus bar */
        picker_panel(p, 69, fy + 11, 4, 38, 2, ui_lerp_rgb24(accent, 0xFFFFFF, 45u));
        picker_stroke_aa(p, 64, fy, row_w, 60, 15, 2, ui_lerp_rgb24(accent, PRIMARY, 120u), 235u);
    }

    /* Pass 3: Draw row artwork, titles, value badges, and subtle trailing chevron */
    for (size_t i = first; i < count && i < first + page; ++i) {
        int y = 236 + (int)(i - first) * 70;
        bool active = (i == focus);
        HubItem item = items(data, i);
        const u16 *image = visible_artwork(app, i, artwork, data, false);
        if (image) {
            picker_image(p, 80, y + 6, 48, 48, 10, image);
            picker_stroke_aa(p, 80, y + 6, 48, 48, 10, 1, active ? 0xFFFFFF : OUTLINE, active ? 60u : 120u);
        }
        int title_x = artwork ? 144 : 90;
        int title_right = (item.subtitle && *item.subtitle) ? 840 : (64 + row_w - 42);
        picker_label(p, title_x, y + 38, title_right, 25, active ? 0xFFFFFF : INK, item.title);
        if (item.subtitle && *item.subtitle) {
            int sub_right = 64 + row_w - 38;
            int sub_w = picker_text_width(p, 19, item.subtitle);
            bool fits = sub_w <= sub_right - 854;
            int sub_x = fits ? (sub_right - sub_w) : 854;
            int draw_right = fits ? (sub_right + 14) : sub_right;
            picker_label(p, sub_x, y + 37, draw_right, 19,
                         active ? ui_lerp_rgb24(accent, INK, 130u) : MUTED, item.subtitle);
        }
        if (active)
            picker_label(p, 64 + row_w - 28, y + 39, 64 + row_w - 8, 22, ui_lerp_rgb24(accent, INK, 120u), "›");
        add_hit(app, 64, y, row_w, 60, HIT_LIST_ROW, i, HUB_CONFIRM);
    }

    /* Vertical sleek scrollbar track + thumb when list exceeds 1 page */
    if (count > page) {
        int track_x = 1208;
        int track_y = 236;
        int track_h = 340;
        picker_panel(p, track_x, track_y, 6, track_h, 3, 0x1D2335);
        size_t total_pages = (count + page - 1) / page;
        size_t cur_page = first / page;
        int thumb_h = (int)(track_h / total_pages);
        if (thumb_h < 34) thumb_h = 34;
        int thumb_y = total_pages > 1
            ? track_y + (int)(((size_t)(track_h - thumb_h) * cur_page) / (total_pages - 1))
            : track_y;
        picker_panel(p, track_x, thumb_y, 6, thumb_h, 3, ui_lerp_rgb24(accent, PRIMARY, 120u));
    }
}

void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    hub_list_art(app, count, focus, items, NULL, data);
}

static bool has_active_bg_task(void)
{
    HubProgress snap[4];
    size_t n = hub_progress_snapshot(snap, 4);
    for (size_t i = 0; i < n; ++i)
        if (snap[i].state == HUB_PROGRESS_ACTIVE)
            return true;
    return false;
}

static bool advance_animations(HubApp *app, uint64_t now_ms)
{
    uint64_t dt_ms = app->last_anim_ms && now_ms >= app->last_anim_ms ? (now_ms - app->last_anim_ms) : 16u;
    app->last_anim_ms = now_ms;
    app->frame_dt_ms = dt_ms > 0 ? dt_ms : 1u;
    bool active = false;

    /* Dynamic ambient accent color cross-fade */
    if (app->target_accent == 0)
        app->target_accent = ACCENT_ROSE;
    if (app->current_accent == 0)
        app->current_accent = app->target_accent;
    if (app->current_accent != app->target_accent) {
        unsigned step = dt_ms >= 220u ? 255u : (unsigned)((dt_ms * 255u) / 140u);
        if (step < 14u) step = 14u;
        if (step > 255u) step = 255u;
        unsigned next = ui_lerp_rgb24(app->current_accent, app->target_accent, step);
        if (next == app->current_accent)
            next = app->target_accent;
        app->current_accent = next;
        if (app->current_accent != app->target_accent)
            active = true;
    }

    /* Screen push/pop/page transition */
    if (app->screen_anim_active) {
        if (now_ms >= app->screen_anim_start_ms + app->screen_anim_duration_ms)
            app->screen_anim_active = false;
        else
            active = true;
    }

    /* Toast slide-in / slide-out window */
    if (app->toast_until_ms && app->toast[0]) {
        if (now_ms < app->toast_start_ms + 220u ||
            (app->toast_until_ms > 240u && now_ms >= app->toast_until_ms - 240u))
            active = true;
    }

    /* Dialog entrance animation */
    if (*app->dialog_title && now_ms < app->dialog_start_ms + 200u)
        active = true;

    return active;
}

static bool hub_has_active_animation(const HubApp *app, uint64_t now_ms)
{
    if (app->screen_anim_active)
        return true;
    if (app->current_accent && app->target_accent && app->current_accent != app->target_accent)
        return true;
    if (app->toast_until_ms && app->toast[0]) {
        if (now_ms < app->toast_start_ms + 220u ||
            (app->toast_until_ms > 240u && now_ms >= app->toast_until_ms - 240u))
            return true;
    }
    if (*app->dialog_title && now_ms < app->dialog_start_ms + 200u)
        return true;
    if (ui_absf(app->online_glow - app->online_target_glow) > 0.015f)
        return true;
    for (size_t s = 0; s < CARD_COUNT; ++s) {
        if (ui_absf(app->card_lift[s] - app->card_target_lift[s]) > 0.015f)
            return true;
    }
    if (app->list_focus_init && ui_absf(app->list_focus_y - app->list_target_y) > 0.4f)
        return true;
    return false;
}

static void draw_frame_contents(HubApp *app)
{
    /* Defer uncached cover JPEG decoding while a slide-fade transition is running
     * so screen/page transitions stay locked at smooth 60 FPS. */
    app->loaded_artwork = app->screen_anim_active;
    app->hit_count = 0;
    Picker *p = &app->picker;
    uint64_t now_ms = hub_monotonic_ms();
    unsigned accent = app->current_accent ? app->current_accent : ACCENT_ROSE;

    /* Ambient obsidian backdrop (cached RGB565 surface at native PICKER_WIDTH x PICKER_HEIGHT) */
    if (app->bg_cache) {
        if (!app->bg_cache_valid || app->bg_cache_accent != accent) {
            if (app->ambient_bg.bg_base && app->ambient_bg.left_alpha) {
                picker_ambient_bg_render(&app->ambient_bg, app->bg_cache, accent, !app->bg_cache_valid);
            } else {
                picker_ambient_bg(app->bg_cache, PICKER_WIDTH, PICKER_HEIGHT, accent);
            }
            app->bg_cache_valid = true;
            app->bg_cache_accent = accent;
        }
        if (p->stride == PICKER_WIDTH) {
            memcpy(p->pixels, app->bg_cache, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
        } else {
            for (int y = 0; y < PICKER_HEIGHT; ++y)
                memcpy(p->pixels + (size_t)y * p->stride,
                       app->bg_cache + (size_t)y * PICKER_WIDTH,
                       (size_t)PICKER_WIDTH * sizeof(u16));
        }
    } else {
        for (int y = 0; y < PICKER_DESIGN_HEIGHT; ++y)
            picker_panel(p, 0, y, PICKER_DESIGN_WIDTH, 1, 0, picker_mix(BG_TOP, BG_BOTTOM, (unsigned)(y * 255 / PICKER_DESIGN_HEIGHT)));
    }

    /* Frosted dark-glass top header + AliceHub tri-tone accent hairline */
    picker_gradient_panel(p, 0, 0, PICKER_DESIGN_WIDTH, 95, 0, 0x161B2B, 0x101420, 235u);
    picker_gradient_h_bar(p, 0, 95, PICKER_DESIGN_WIDTH, 2, accent, PRIMARY, ACCENT_CYAN);

    if (app->logo) {
        picker_shadow(p, 64, 21, 54, 54, 15, 4, 2, 95u);
        picker_image(p, 64, 21, 54, 54, 15, app->logo);
        picker_stroke_aa(p, 64, 21, 54, 54, 15, 1, 0xFFFFFF, 55u);
    }
    picker_label(p, 134, 62, 420, 36, INK, "AliceHub");

    /* Navigation breadcrumb trail when nested inside sub-screens */
    if (app->depth > 1) {
        char crumb[192] = {0};
        size_t pos = 0;
        size_t start_d = app->depth > 3 ? app->depth - 3 : 0;
        for (size_t d = start_d; d < app->depth; ++d) {
            const char *seg = screen_breadcrumb_label(&app->stack[d]);
            if (!seg || !*seg)
                continue;
            int n = snprintf(crumb + pos, sizeof(crumb) - pos, "%s%s", pos ? "  ›  " : "", seg);
            if (n > 0 && pos + (size_t)n < sizeof(crumb))
                pos += (size_t)n;
        }
        if (crumb[0]) {
            int brand_w = picker_text_width(p, 36, "AliceHub");
            int cx = 134 + brand_w + 22;
            picker_panel(p, cx, 36, 2, 24, 1, OUTLINE);
            picker_label(p, cx + 16, 56, 970, 18, MUTED, crumb);
        }
    }

    /* Right-aligned platform badge pill (+ live emerald dot if background task active) */
    const char *badge = hub_platform_badge();
    bool busy = has_active_bg_task();
    int badge_tw = picker_text_width(p, 17, badge);
    int badge_w = badge_tw + (busy ? 44 : 30);
    int badge_x = 1216 - badge_w;
    picker_gradient_panel(p, badge_x, 29, badge_w, 38, 19, 0x242D4B, 0x1A223B, 255u);
    picker_stroke_aa(p, badge_x, 29, badge_w, 38, 19, 1, ui_lerp_rgb24(accent, PRIMARY, 140u), 165u);
    if (busy) {
        picker_panel(p, badge_x + 14, 43, 10, 10, 5, ACCENT_GREEN);
        picker_label(p, badge_x + 31, 54, badge_x + badge_w, 17, PRIMARY, badge);
    } else {
        picker_label_centered(p, badge_x, 29, badge_w, 38, 17, PRIMARY, badge);
    }

    /* Active screen body + hints */
    Frame *top = &app->stack[app->depth - 1];
    top->screen->draw(app, &top->focus, top->has_game ? &top->game : NULL);

    /* Animated floating frosted toast pill */
    if (app->toast_until_ms && app->toast[0]) {
        float vis = 1.0f;
        if (now_ms >= app->toast_start_ms && now_ms < app->toast_start_ms + 200u)
            vis = ui_ease_out_cubic((float)(now_ms - app->toast_start_ms) / 200.0f);
        else if (app->toast_until_ms > 220u && now_ms > app->toast_until_ms - 220u)
            vis = now_ms < app->toast_until_ms
                ? ui_ease_out_cubic((float)(app->toast_until_ms - now_ms) / 220.0f)
                : 0.0f;
        unsigned ta = (unsigned)(vis * 245.0f);
        if (ta > 10u) {
            int tw = picker_text_width(p, 19, app->toast);
            int box_w = tw + 68;
            if (box_w < 260) box_w = 260;
            if (box_w > 880) box_w = 880;
            int box_x = (PICKER_DESIGN_WIDTH - box_w) / 2;
            int box_y = 577 + ui_lerp_i(20, 0, vis);
            picker_shadow(p, box_x, box_y, box_w, 46, 23, 8, 4, (unsigned)(135.0f * vis));
            picker_gradient_panel(p, box_x, box_y, box_w, 46, 23, 0x20273D, 0x161B2B, ta);
            picker_stroke_aa(p, box_x, box_y, box_w, 46, 23, 1, accent, (unsigned)(210.0f * vis));
            picker_panel_alpha(p, box_x + 20, box_y + 18, 10, 10, 5, accent, ta);
            picker_label(p, box_x + 40, box_y + 30, box_x + box_w - 10, 19,
                         ui_lerp_rgb24(0x161B2B, INK, ta), app->toast);
        }
    }

    /* Animated modal dialog card */
    if (*app->dialog_title) {
        float dt = (app->dialog_start_ms && now_ms >= app->dialog_start_ms && now_ms < app->dialog_start_ms + 190u)
            ? ui_ease_out_cubic((float)(now_ms - app->dialog_start_ms) / 190.0f)
            : 1.0f;
        char dlines[4][256];
        size_t dnlines = hub_wrap_lines(p, 22, 768, app->dialog_detail, dlines, 4);
        int extra_h = dnlines > 1 ? (int)(dnlines - 1) * 28 : 0;
        int card_h = 256 + extra_h;
        picker_dim_rect(p, 0, 0, PICKER_DESIGN_WIDTH, PICKER_DESIGN_HEIGHT, (unsigned)(165.0f * dt));
        int dy = 232 - extra_h / 2 + ui_lerp_i(18, 0, dt);
        picker_shadow(p, 216, dy, 848, card_h, 24, 16, 10, (unsigned)(170.0f * dt));
        picker_gradient_panel(p, 216, dy, 848, card_h, 24, 0x1E2538, 0x151A28, (unsigned)(255.0f * dt));
        picker_gradient_h_bar(p, 240, dy + 1, 800, 2, accent, PRIMARY, ACCENT_CYAN);
        picker_stroke_aa(p, 216, dy, 848, card_h, 24, 1, OUTLINE, (unsigned)(225.0f * dt));
        picker_label(p, 256, dy + 68, 1024, 30, WARN, app->dialog_title);
        if (dnlines <= 1) {
            picker_label(p, 256, dy + 124, 1024, 22, INK, app->dialog_detail);
        } else {
            for (size_t i = 0; i < dnlines; ++i)
                picker_label(p, 256, dy + 118 + (int)i * 28, 1024, 22, INK, dlines[i]);
        }
        int btn_y = dy + 174 + extra_h;
        picker_gradient_panel(p, 256, btn_y, 178, 46, 23, 0xA8B8FF, 0x7D92F8, 255u);
        picker_stroke_aa(p, 256, btn_y, 178, 46, 23, 1, 0xD2DCFF, 160u);
#ifdef ALICEHUB_VITA
        {
            char dismiss_btn[48];
            snprintf(dismiss_btn, sizeof(dismiss_btn), "%s  %s",
                     hub_vita_confirm_is_circle() ? "○" : "×",
                     hub_tr("关闭", "閉じる", "Dismiss"));
            picker_label_centered(p, 256, btn_y, 178, 46, 20, ON_PRIMARY, dismiss_btn);
        }
#else
        picker_label_centered(p, 256, btn_y, 178, 46, 20, ON_PRIMARY,
                              hub_tr("A  关闭", "A  閉じる", "A  Dismiss"));
#endif
        add_hit(app, 216, dy, 848, card_h, HIT_DIALOG_DISMISS, 0, HUB_CONFIRM);
    }
}

static void draw_frame(HubApp *app)
{
    uint64_t now_ms = hub_monotonic_ms();
    bool still_anim = advance_animations(app, now_ms);
    Picker *p = &app->picker;
    if (app->curr_frame) {
        /* Swap previous/current frame buffers in O(1) before drawing so mid-draw page turns
         * slide cleanly without copying 1.84 MB on every steady-state frame. */
        app->prev_frame_ready = false;
        if (!app->screen_anim_active && app->prev_frame && app->has_curr_frame) {
            u16 *swap_tmp = app->prev_frame;
            app->prev_frame = app->curr_frame;
            app->curr_frame = swap_tmp;
            app->prev_frame_ready = true;
        }
        p->pixels = app->curr_frame;
        p->stride = PICKER_WIDTH;
        draw_frame_contents(app);
        app->prev_frame_ready = false;
        app->has_curr_frame = true;

        uint64_t comp_ms = hub_monotonic_ms();
        if (app->screen_anim_active && app->prev_frame) {
            float progress = 1.0f;
            if (app->screen_anim_duration_ms > 0) {
                progress = comp_ms >= app->screen_anim_start_ms
                    ? (float)(comp_ms - app->screen_anim_start_ms) / (float)app->screen_anim_duration_ms
                    : 0.0f;
            }
            if (progress >= 1.0f) {
                app->screen_anim_active = false;
            } else {
                picker_begin(p, false);
                ui_compose_slide_fade(p->pixels, (int)p->stride,
                                      app->prev_frame, app->curr_frame,
                                      PICKER_WIDTH, PICKER_HEIGHT,
                                      picker_sy(97), picker_sy(632),
                                      progress, app->screen_anim_dir);
                still_anim = true;
                picker_present(p);
                if (still_anim || hub_has_active_animation(app, hub_monotonic_ms()))
                    app->dirty = true;
                return;
            }
        }
#ifdef ALICEHUB_LINUX
        picker_present_buffer(p, app->curr_frame);
#else
        picker_begin(p, false);
        if (p->stride == PICKER_WIDTH) {
            memcpy(p->pixels, app->curr_frame, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
        } else {
            for (int y = 0; y < PICKER_HEIGHT; ++y)
                memcpy(p->pixels + (size_t)y * p->stride,
                       app->curr_frame + (size_t)y * PICKER_WIDTH,
                       (size_t)PICKER_WIDTH * sizeof(u16));
        }
        picker_present(p);
#endif
    } else {
        app->prev_frame_ready = false;
        picker_begin(p, false);
        draw_frame_contents(app);
        picker_present(p);
    }
    if (still_anim || hub_has_active_animation(app, hub_monotonic_ms()))
        app->dirty = true;
}

#ifdef ALICEHUB_LINUX
static bool modal_append_utf8(char *buf, size_t cap, const char *text, bool numeric)
{
    if (!text || !*text)
        return false;
    size_t len = strlen(buf);
    if (numeric) {
        const unsigned char *start = (const unsigned char *)text;
        while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
            ++start;
        const unsigned char *end = start + strlen((const char *)start);
        while (end > start &&
               (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
            --end;
        size_t chunk_len = (size_t)(end - start);
        if (!chunk_len || len + chunk_len >= cap)
            return false;
        for (const unsigned char *p = start; p < end; ++p) {
            if (!((*p >= '0' && *p <= '9') || *p == '.' || *p == '-'))
                return false;
        }
        memcpy(buf + len, start, chunk_len);
        buf[len + chunk_len] = '\0';
        return true;
    }
    bool changed = false;
    for (const unsigned char *p = (const unsigned char *)text; *p; ) {
        if (*p == '\r' || *p == '\n') {
            ++p;
            continue;
        }
        if (*p < 0x20 || *p == 0x7f) {
            ++p;
            continue;
        }
        u32 cp = 0;
        ssize_t n = decode_utf8(&cp, p);
        if (n <= 0) {
            ++p;
            continue;
        }
        if (len + (size_t)n < cap) {
            memcpy(buf + len, p, (size_t)n);
            len += (size_t)n;
            buf[len] = '\0';
            changed = true;
        }
        p += n;
    }
    return changed;
}

static void modal_backspace_utf8(char *buf)
{
    size_t len = strlen(buf);
    if (!len)
        return;
    --len;
    while (len > 0 && ((unsigned char)buf[len] & 0xc0u) == 0x80u)
        --len;
    buf[len] = '\0';
}

static bool hub_is_steamos_gamepad_ui(void)
{
#if defined(__linux__) && !defined(ALICEHUB_VITA)
    const char *deck = getenv("SteamDeck");
    const char *ui1 = getenv("SteamGamepadUI");
    const char *ui2 = getenv("STEAM_GAMEPADUI");
    return (deck && !strcmp(deck, "1")) ||
           (ui1 && !strcmp(ui1, "1")) ||
           (ui2 && !strcmp(ui2, "1"));
#else
    return false;
#endif
}

static void hub_modal_request_osk(const HubApp *app, const SDL_Rect *input_rect)
{
#ifdef SDL_HINT_ENABLE_SCREEN_KEYBOARD
    SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1");
#endif
#ifdef SDL_HINT_IME_SHOW_UI
    SDL_SetHint(SDL_HINT_IME_SHOW_UI, "1");
#endif
    if (input_rect)
        SDL_SetTextInputRect((SDL_Rect *)input_rect);
    SDL_StartTextInput();
#if defined(__linux__) && !defined(ALICEHUB_VITA)
    /* On SteamOS Gaming Mode / Gamescope, SDL_StartTextInput() triggers the native OSK
     * when supported; fall back to steam://open/keyboard when SDL reports it not shown. */
    if (hub_is_steamos_gamepad_ui() &&
        (!app || !app->picker.window || !SDL_IsScreenKeyboardShown(app->picker.window))) {
        (void)SDL_OpenURL("steam://open/keyboard");
    }
#else
    (void)app;
#endif
}

bool hub_app_text_prompt_modal(HubApp *app, const char *header, const char *guide,
                               const char *initial, bool numeric, char *out, size_t cap)
{
    if (!app || !out || cap < 2)
        return false;
    char *buf = calloc(cap, 1);
    if (!buf)
        return false;
    if (initial && *initial)
        snprintf(buf, cap, "%s", initial);

    char composition[128] = {0};
    SDL_Rect input_rect = {
        picker_sx(246), picker_sy(314), picker_sdim_x(788), picker_sdim_y(56)
    };
    hub_modal_request_osk(app, &input_rect);

    bool accepted = false;
    bool active = true;
    u64 prev_pad = poll_controllers_mask(app);
    u16 *backdrop = malloc((size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(*backdrop));
    bool backdrop_dirty = true;
    bool modal_dirty = true;
    uint64_t cursor_epoch_ms = hub_monotonic_ms();
    bool last_cursor_on = true;

    while (active && app->running && !hub_platform_quit_requested()) {
        uint64_t now_ms = hub_monotonic_ms();
        uint64_t blink_elapsed = now_ms >= cursor_epoch_ms ? (now_ms - cursor_epoch_ms) : 0;
        bool cursor_on = ((blink_elapsed / 500u) & 1u) == 0;
        if (cursor_on != last_cursor_on) {
            last_cursor_on = cursor_on;
            modal_dirty = true;
        }

        if (backdrop_dirty || modal_dirty) {
            Picker *p = &app->picker;
            if (backdrop_dirty || !backdrop) {
                picker_begin(p, false);
                app->frame_dt_ms = 0;
                draw_frame_contents(app);
                picker_dim_rect(p, 0, 0, PICKER_DESIGN_WIDTH, PICKER_DESIGN_HEIGHT, 165u);
                if (backdrop)
                    memcpy(backdrop, p->pixels, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(*backdrop));
                backdrop_dirty = false;
            } else {
                picker_begin(p, false);
                memcpy(p->pixels, backdrop, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(*backdrop));
            }
            unsigned accent = app->current_accent ? app->current_accent : ACCENT_ROSE;
            picker_shadow(p, 210, 198, 860, 294, 24, 16, 10, 175u);
            picker_gradient_panel(p, 210, 198, 860, 294, 24, 0x1E2538, 0x151A28, 255u);
            picker_gradient_h_bar(p, 234, 199, 812, 2, accent, PRIMARY, ACCENT_CYAN);
            picker_stroke_aa(p, 210, 198, 860, 294, 24, 1, OUTLINE, 225u);
            picker_label(p, 246, 250, 1034, 30, INK,
                         header && *header ? header : hub_tr("输入文本", "テキストを入力", "Enter text"));
            if (guide && *guide)
                picker_label(p, 246, 286, 1034, 19, MUTED, guide);
            picker_panel(p, 244, 312, 792, 60, 14, SURFACE);
            picker_stroke_aa(p, 244, 312, 792, 60, 14, 2, PRIMARY, 230u);

            char display[1024];
            const char *cursor = last_cursor_on ? "|" : "";
            if (composition[0])
                snprintf(display, sizeof(display), "%s[%s]%s", buf, composition, cursor);
            else
                snprintf(display, sizeof(display), "%s%s", buf, cursor);
            picker_label(p, 264, 351, 1018, 24, INK, display);

            picker_gradient_panel(p, 246, 412, 184, 46, 23, 0xA8B8FF, 0x7D92F8, 255u);
            picker_stroke_aa(p, 246, 412, 184, 46, 23, 1, 0xD2DCFF, 160u);
            picker_label_centered(p, 246, 412, 184, 46, 20, ON_PRIMARY, hub_tr("Enter  确认", "Enter  決定", "Enter  Confirm"));
            picker_gradient_panel(p, 450, 412, 168, 46, 23, 0x262F48, 0x1D2336, 255u);
            picker_stroke_aa(p, 450, 412, 168, 46, 23, 1, OUTLINE, 180u);
            picker_label_centered(p, 450, 412, 168, 46, 20, INK, hub_tr("Esc  取消", "Esc  キャンセル", "Esc  Cancel"));
            picker_label(p, 646, 442, 1034, 17, MUTED,
                         hub_tr("Ctrl+V 粘贴   Ctrl+U 清空", "Ctrl+V 貼り付け   Ctrl+U クリア", "Ctrl+V Paste   Ctrl+U Clear"));
            picker_present(p);
            modal_dirty = false;
        }

        uint64_t rem = 500u - (blink_elapsed % 500u);
        int wait_ms = rem < 50u ? (int)rem : 50;
        SDL_Event ev;
        bool have_event = SDL_WaitEventTimeout(&ev, wait_ms) != 0;
        while (have_event) {
            switch (ev.type) {
            case SDL_QUIT:
                app->running = false;
                active = false;
                break;
            case SDL_WINDOWEVENT:
                switch (ev.window.event) {
                case SDL_WINDOWEVENT_EXPOSED:
                case SDL_WINDOWEVENT_RESIZED:
                case SDL_WINDOWEVENT_SIZE_CHANGED:
                case SDL_WINDOWEVENT_RESTORED:
                case SDL_WINDOWEVENT_SHOWN:
                case SDL_WINDOWEVENT_FOCUS_GAINED:
                    backdrop_dirty = true;
                    modal_dirty = true;
                    break;
                default:
                    break;
                }
                break;
            case SDL_CONTROLLERDEVICEADDED:
                open_controller_device(app, ev.cdevice.which);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                close_controller_id(app, ev.cdevice.which);
                break;
            case SDL_TEXTINPUT:
                composition[0] = '\0';
                modal_append_utf8(buf, cap, ev.text.text, numeric);
                cursor_epoch_ms = hub_monotonic_ms();
                last_cursor_on = true;
                modal_dirty = true;
                break;
            case SDL_TEXTEDITING:
                snprintf(composition, sizeof(composition), "%s", ev.edit.text);
                cursor_epoch_ms = hub_monotonic_ms();
                last_cursor_on = true;
                modal_dirty = true;
                break;
            case SDL_KEYDOWN: {
                SDL_Keycode sym = ev.key.keysym.sym;
                SDL_Keymod mod = (SDL_Keymod)ev.key.keysym.mod;
                bool ctrl = (mod & KMOD_CTRL) != 0;
                if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                    if (!composition[0]) {
                        accepted = true;
                        active = false;
                    }
                } else if (sym == SDLK_ESCAPE) {
                    active = false;
                } else if (sym == SDLK_BACKSPACE) {
                    if (!composition[0]) {
                        if (ctrl)
                            buf[0] = '\0';
                        else
                            modal_backspace_utf8(buf);
                        cursor_epoch_ms = hub_monotonic_ms();
                        last_cursor_on = true;
                        modal_dirty = true;
                    }
                } else if (ctrl && sym == SDLK_v) {
                    char *clip = SDL_GetClipboardText();
                    if (clip) {
                        composition[0] = '\0';
                        modal_append_utf8(buf, cap, clip, numeric);
                        SDL_free(clip);
                        cursor_epoch_ms = hub_monotonic_ms();
                        last_cursor_on = true;
                        modal_dirty = true;
                    }
                } else if (ctrl && sym == SDLK_u) {
                    composition[0] = '\0';
                    buf[0] = '\0';
                    cursor_epoch_ms = hub_monotonic_ms();
                    last_cursor_on = true;
                    modal_dirty = true;
                } else if (ctrl && sym == SDLK_q) {
                    app->running = false;
                    active = false;
                }
                break;
            }
            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.button == SDL_BUTTON_RIGHT) {
                    active = false;
                } else if (ev.button.button == SDL_BUTTON_LEFT) {
                    int mx = ev.button.x, my = ev.button.y;
                    /* Confirm button: {246, 412, 184, 46} */
                    if (mx >= picker_sx(246) && mx < picker_sx(430) &&
                        my >= picker_sy(412) && my < picker_sy(458)) {
                        accepted = true;
                        active = false;
                    /* Cancel button: {450, 412, 168, 46} */
                    } else if (mx >= picker_sx(450) && mx < picker_sx(618) &&
                               my >= picker_sy(412) && my < picker_sy(458)) {
                        active = false;
                    /* Input box tap re-summons OSK on Steam Deck / touch devices */
                    } else if (mx >= picker_sx(244) && mx < picker_sx(1036) &&
                               my >= picker_sy(312) && my < picker_sy(372)) {
                        hub_modal_request_osk(app, &input_rect);
                    }
                }
                break;
            default:
                break;
            }
            have_event = active && SDL_PollEvent(&ev) != 0;
        }

        if (!active)
            break;

        u64 pad = poll_controllers_mask(app);
        u64 edge = pad & ~prev_pad;
        prev_pad = pad;
        if (edge & PAD_CONFIRM) {
            accepted = true;
            active = false;
        } else if (edge & PAD_BACK) {
            active = false;
        } else if (edge & PAD_ACTION) {
            hub_modal_request_osk(app, &input_rect);
        }
    }

    free(backdrop);
    SDL_StopTextInput();
    if (accepted)
        snprintf(out, cap, "%s", buf);
    free(buf);
    app->prev_pad = poll_controllers_mask(app);
    app->dirty = true;
    hub_wait_for_release(app);
    return accepted;
}
#endif

static void dispatch(HubApp *app, HubInput input)
{
    app->dirty = true;
    if (*app->dialog_title) {
        if (input == HUB_CONFIRM || input == HUB_BACK) {
            *app->dialog_title = 0;
            hub_wait_for_release(app);
        }
        return;
    }
    Frame *top = &app->stack[app->depth - 1];
    if (top->screen->input &&
        top->screen->input(app, &top->focus, top->has_game ? &top->game : NULL, input))
        return;
    if (input == HUB_BACK && !hub_pop(app))
        app->running = false;
}

static void activate_hit_at(HubApp *app, int x, int y)
{
    if (*app->dialog_title) {
        dispatch(app, HUB_CONFIRM);
        return;
    }
    const HitRect *hit = find_hit(app, x, y);
    if (!hit || app->depth == 0)
        return;
    Frame *top = &app->stack[app->depth - 1];
    if (hit->kind == HIT_ONLINE_BANNER) {
        top->focus = 0;
        dispatch(app, HUB_CONFIRM);
    } else if (hit->kind == HIT_GRID_CARD) {
        size_t offset = !strcmp(top->screen->id, "library") ? 1 : 0;
        top->focus = offset + hit->index;
        dispatch(app, HUB_CONFIRM);
    } else if (hit->kind == HIT_LIST_ROW) {
        top->focus = hit->index;
        dispatch(app, HUB_CONFIRM);
    } else if (hit->kind == HIT_HINT) {
        dispatch(app, hit->input);
    } else if (hit->kind == HIT_DIALOG_DISMISS) {
        dispatch(app, HUB_CONFIRM);
    }
}

#ifdef ALICEHUB_LINUX
static int compute_wait_timeout_ms(const HubApp *app, uint64_t now_ms)
{
    if (app->dirty || app->artwork_pending)
        return 0;
    if (hub_has_active_animation(app, now_ms))
        return 14;
    int timeout = 100;
    if (app->repeat_dir) {
        if (now_ms >= app->repeat_next_ms)
            return 0;
        uint64_t rem = app->repeat_next_ms - now_ms;
        if (rem < (uint64_t)timeout)
            timeout = (int)rem;
        if (timeout > 16)
            timeout = 16;
    }
    if (app->toast_until_ms) {
        if (now_ms >= app->toast_until_ms)
            return 0;
        uint64_t fade_start = app->toast_until_ms > 240u ? app->toast_until_ms - 240u : 0;
        uint64_t next_edge = now_ms < fade_start ? fade_start : app->toast_until_ms;
        uint64_t rem = next_edge > now_ms ? (next_edge - now_ms) : 0;
        if (rem < (uint64_t)timeout)
            timeout = (int)rem;
    }
    return timeout;
}
#endif

static void sync_async_dirty_state(HubApp *app)
{
    hub_poll_update_check(app);
    uint64_t now_ms = hub_monotonic_ms();
    if (app->toast_until_ms && now_ms >= app->toast_until_ms) {
        app->toast_until_ms = 0;
        app->toast[0] = '\0';
        app->dirty = true;
    }
    if (hub_has_active_animation(app, now_ms))
        app->dirty = true;
    uint64_t bg_gen = hub_redraw_generation();
    if (bg_gen != app->last_redraw_gen) {
        app->last_redraw_gen = bg_gen;
        app->dirty = true;
    }
}

int main(int argc, char **argv)
{
#ifdef ALICEHUB_WINDOWS
    setlocale(LC_ALL, ".UTF-8");
#endif
#ifdef ALICEHUB_LINUX
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) {
            printf("AliceHub %s\n", ALICEHUB_APP_VERSION);
            return 0;
        }
    }
#else
    (void)argc;
    (void)argv;
#endif
#ifndef ALICEHUB_LINUX
    if (R_FAILED(romfsInit()))
        return 1;
#else
    hub_platform_install_signals();
#endif
    static HubApp app;
    int status = 1;
    if (!picker_open(&app.picker))
        goto finish;
#ifdef ALICEHUB_LINUX
    app.wakeup_event = SDL_RegisterEvents(1);
    hub_progress_set_wakeup(app.wakeup_event);
#endif
    https_ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    if (https_ready)
        atexit(curl_global_cleanup);
    char logo_path[HUB_PATH_SIZE];
    app.logo = hub_asset_path(logo_path, "alicehub.png")
        ? picker_art_load(logo_path, picker_sdim_x(54), picker_sdim_y(54))
        : NULL;
    app.bg_cache = malloc((size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
    if (app.bg_cache)
        (void)picker_ambient_bg_init(&app.ambient_bg, PICKER_WIDTH, PICKER_HEIGHT);
    app.prev_frame = malloc((size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
    app.curr_frame = malloc((size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
    app.current_accent = ACCENT_ROSE;
    app.target_accent = ACCENT_ROSE;
    bool settings_ok = hub_settings_load(hub_root(), &app.settings);
    hub_language_apply(app.settings.language, hub_system_language());
    picker_set_prefer_jp(&app.picker, hub_effective_language() == HUB_LANG_JA);
    hub_register_features(&app);
    if (!hub_push(&app, "library", NULL))
        goto finish;
    if (!settings_ok)
        hub_toast(&app, hub_tr("设置文件不受支持或已损坏，已使用默认设置",
                               "設定ファイルが無効または破損しているため既定値を使用します",
                               "Unsupported or damaged settings; using defaults"));
    bool root_ok = !mkdir(hub_root(), 0777) || errno == EEXIST;
#ifndef ALICEHUB_LINUX
    if (root_ok)
        switch_asset_sync_start();
#endif
    bool recovered = false;
    if (root_ok) {
        bool installs_ok = hub_install_recover(hub_root());
        bool copies_ok = hub_instance_recover(HUB_ROOT);
        recovered = installs_ok && copies_ok;
    }
    if (!root_ok || !hub_refresh_library(&app)) {
        char msg[128];
        snprintf(msg, sizeof(msg),
                 hub_tr("无法扫描%s游戏库", "%sのゲームライブラリを読み込めません", "Could not scan the %s library"),
                 hub_storage_label());
        hub_toast(&app, msg);
    } else if (!recovered) {
        hub_toast(&app, hub_tr("部分中断的安装未能恢复。",
                               "中断されたインストールの一部を復元できませんでした。",
                               "Some interrupted installs could not be recovered."));
    }
    if (argc == 2 && !strcmp(argv[1], HUB_RETURN_ARG)) {
        if (!hub_handoff_take(hub_root(), true, &app.returned))
            hub_toast(&app, hub_tr("无法读取引擎返回结果", "エンジンの終了結果を読めません", "Could not read the engine result"));
        else if (*app.returned.error)
            launch_error(&app, &app.returned.game, app.returned.game.name, app.returned.error);
        else
            hub_webdav_start_exit_upload(hub_root(), &app.returned.game);
#ifdef ALICEHUB_VITA
    } else if (hub_handoff_take(hub_root(), true, &app.returned)) {
        if (*app.returned.error)
            launch_error(&app, &app.returned.game, app.returned.game.name, app.returned.error);
        else
            hub_webdav_start_exit_upload(hub_root(), &app.returned.game);
#endif
    } else {
        hub_start_update_check();
#ifndef ALICEHUB_LINUX
        AppletType applet_type = appletGetAppletType();
        if (applet_type != AppletType_Application && applet_type != AppletType_SystemApplication) {
            hub_dialog(&app,
                       hub_tr("Applet 模式（低内存）", "アプレットモード（低メモリ）", "Applet Mode (Low RAM)"),
                       hub_tr("启动任意游戏时按住 R 键即可进入完整内存模式（约 3 GB）。",
                              "いずれかのゲーム起動時に R を押し続けるとフルメモリモード（約 3 GB）になります。",
                              "Hold R when opening any game for Full RAM (~3 GB)."));
        }
#endif
    }

    app.running = true;
    app.dirty = true;
    app.last_redraw_gen = hub_redraw_generation();
#ifdef ALICEHUB_LINUX
    open_all_controllers(&app);
    const u64 directions = PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT;
    const struct { u64 button; HubInput event; } pad_inputs[] = {
        {PAD_BACK, HUB_BACK}, {PAD_CONFIRM, HUB_CONFIRM},
        {PAD_ACTION, HUB_ACTION}, {PAD_SECONDARY, HUB_SECONDARY},
        {PAD_PREV, HUB_PREV_PAGE}, {PAD_NEXT, HUB_NEXT_PAGE},
        {PAD_UP, HUB_UP}, {PAD_DOWN, HUB_DOWN},
        {PAD_LEFT, HUB_LEFT}, {PAD_RIGHT, HUB_RIGHT},
    };
    while (app.running && !hub_platform_quit_requested()) {
        int wait_ms = compute_wait_timeout_ms(&app, hub_monotonic_ms());
        SDL_Event ev;
        bool have_event = wait_ms > 0
            ? (SDL_WaitEventTimeout(&ev, wait_ms) != 0)
            : (SDL_PollEvent(&ev) != 0);
        hub_progress_clear_wakeup();
        while (app.running && have_event) {
            switch (ev.type) {
            case SDL_QUIT:
                app.running = false;
                break;
            case SDL_WINDOWEVENT:
                switch (ev.window.event) {
                case SDL_WINDOWEVENT_EXPOSED:
                case SDL_WINDOWEVENT_RESIZED:
                case SDL_WINDOWEVENT_SIZE_CHANGED:
                case SDL_WINDOWEVENT_RESTORED:
                case SDL_WINDOWEVENT_SHOWN:
                case SDL_WINDOWEVENT_FOCUS_GAINED:
                    app.dirty = true;
                    break;
                default:
                    break;
                }
                break;
            case SDL_CONTROLLERDEVICEADDED:
                open_controller_device(&app, ev.cdevice.which);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                close_controller_id(&app, ev.cdevice.which);
                break;
            case SDL_KEYDOWN: {
                SDL_Keycode sym = ev.key.keysym.sym;
                SDL_Keymod mod = (SDL_Keymod)ev.key.keysym.mod;
                bool ctrl = (mod & KMOD_CTRL) != 0;
                bool alt = (mod & KMOD_ALT) != 0;
                bool rep = ev.key.repeat != 0;
                if ((sym == SDLK_F11 && !rep) || (alt && (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) && !rep)) {
                    toggle_fullscreen(&app);
                } else if (ctrl && sym == SDLK_q && !rep) {
                    app.running = false;
                } else if (ctrl && sym == SDLK_f && !rep) {
                    dispatch(&app, HUB_ACTION);
                } else if (!ctrl && !alt) {
                    switch (sym) {
                    case SDLK_UP: case SDLK_w: dispatch(&app, HUB_UP); break;
                    case SDLK_DOWN: case SDLK_s: dispatch(&app, HUB_DOWN); break;
                    case SDLK_LEFT: case SDLK_a: dispatch(&app, HUB_LEFT); break;
                    case SDLK_RIGHT: case SDLK_d: dispatch(&app, HUB_RIGHT); break;
                    case SDLK_PAGEUP: case SDLK_q: dispatch(&app, HUB_PREV_PAGE); break;
                    case SDLK_PAGEDOWN: case SDLK_e: dispatch(&app, HUB_NEXT_PAGE); break;
                    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE:
                        if (!rep) dispatch(&app, HUB_CONFIRM);
                        break;
                    case SDLK_ESCAPE: case SDLK_BACKSPACE:
                        if (!rep) dispatch(&app, HUB_BACK);
                        break;
                    case SDLK_x:
                        if (!rep) dispatch(&app, HUB_ACTION);
                        break;
                    case SDLK_y: case SDLK_TAB:
                        if (!rep) dispatch(&app, HUB_SECONDARY);
                        break;
                    default:
                        break;
                    }
                }
                break;
            }
            case SDL_MOUSEMOTION: {
                if (*app.dialog_title || app.depth == 0)
                    break;
                const HitRect *hit = find_hit(&app, ev.motion.x, ev.motion.y);
                if (!hit)
                    break;
                Frame *top = &app.stack[app.depth - 1];
                size_t next_focus = top->focus;
                if (hit->kind == HIT_ONLINE_BANNER) {
                    next_focus = 0;
                } else if (hit->kind == HIT_GRID_CARD) {
                    size_t offset = !strcmp(top->screen->id, "library") ? 1 : 0;
                    next_focus = offset + hit->index;
                } else if (hit->kind == HIT_LIST_ROW) {
                    next_focus = hit->index;
                }
                if (next_focus != top->focus) {
                    top->focus = next_focus;
                    app.dirty = true;
                }
                break;
            }
            case SDL_MOUSEBUTTONDOWN: {
                if (ev.button.button == SDL_BUTTON_RIGHT) {
                    dispatch(&app, HUB_BACK);
                    break;
                }
                if (ev.button.button != SDL_BUTTON_LEFT)
                    break;
                activate_hit_at(&app, ev.button.x, ev.button.y);
                break;
            }
            case SDL_MOUSEWHEEL:
                if (ev.wheel.y > 0)
                    dispatch(&app, HUB_UP);
                else if (ev.wheel.y < 0)
                    dispatch(&app, HUB_DOWN);
                break;
            default:
                break;
            }
            have_event = app.running && SDL_PollEvent(&ev) != 0;
        }
        if (app.running) {
            u64 held = poll_controllers_mask(&app);
            if (app.latch_release) {
                app.blocked = held;
                app.latch_release = false;
            }
            app.blocked &= held;
            u64 down = (held & ~app.prev_pad) & ~app.blocked;
            app.prev_pad = held;
            u64 dir = held & directions & ~app.blocked;
            u64 repeated = 0;
            uint64_t now_ms = hub_monotonic_ms();
            if (dir && dir == app.repeat_dir) {
                if (now_ms >= app.repeat_next_ms) {
                    repeated = dir;
                    app.repeat_next_ms = now_ms + 96u;
                }
            } else {
                app.repeat_dir = dir;
                app.repeat_next_ms = dir ? (now_ms + 288u) : 0;
            }
            u64 keys = down | repeated;
            for (size_t i = 0; i < sizeof(pad_inputs) / sizeof(*pad_inputs); ++i) {
                if (keys & pad_inputs[i].button) {
                    dispatch(&app, pad_inputs[i].event);
                    break;
                }
            }
        }
        if (app.running) {
#ifdef ALICEHUB_VITA
            if (has_active_bg_task() || hub_vita_exit_locked())
                hub_vita_keep_awake();
#endif
            sync_async_dirty_state(&app);
            if (app.dirty || app.artwork_pending) {
                app.dirty = false;
                app.artwork_pending = false;
                draw_frame(&app);
            }
        }
    }
    hub_lifecycle_notify_exit();
    close_all_controllers(&app);
#else
    const u64 directions = HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right;
    const struct { u64 button; HubInput event; } inputs[] = {
        {HidNpadButton_B | HidNpadButton_Plus, HUB_BACK}, {HidNpadButton_A, HUB_CONFIRM},
        {HidNpadButton_X, HUB_ACTION}, {HidNpadButton_Y, HUB_SECONDARY},
        {HidNpadButton_L, HUB_PREV_PAGE}, {HidNpadButton_R, HUB_NEXT_PAGE},
        {HidNpadButton_Up, HUB_UP}, {HidNpadButton_Down, HUB_DOWN},
        {HidNpadButton_Left, HUB_LEFT}, {HidNpadButton_Right, HUB_RIGHT},
    };
    PadState pad;
    PadRepeater repeat;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    padRepeaterInitialize(&repeat, 18, 6);
    hidInitializeTouchScreen();
    u64 prev_held = 0;
    bool touch_down = false;
    bool touch_ignored = false;
    int touch_start_x = 0, touch_start_y = 0;
    int touch_last_x = 0, touch_last_y = 0;
    while (app.running && appletMainLoop()) {
        padUpdate(&pad);
        u64 raw_held = padGetButtons(&pad);
        u64 held = (raw_held & ~(HidNpadButton_StickLUp | HidNpadButton_StickLDown |
                                 HidNpadButton_StickLLeft | HidNpadButton_StickLRight)) |
                   switch_stick_directions(&pad, raw_held);
        u64 down = held & ~prev_held;
        prev_held = held;
        if (app.latch_release) {
            app.blocked = held;
            app.latch_release = false;
            if (touch_down)
                touch_ignored = true;
        }
        app.blocked &= held;
        padRepeaterUpdate(&repeat, held & directions & ~app.blocked);
        u64 keys = (down | padRepeaterGetButtons(&repeat)) & ~app.blocked;
        for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); ++i)
            if (keys & inputs[i].button) {
                dispatch(&app, inputs[i].event);
                break;
            }
        if (app.running) {
            HidTouchScreenState touch = {0};
            if (hidGetTouchScreenStates(&touch, 1) > 0 && touch.count > 0) {
                int tx = (int)touch.touches[0].x;
                int ty = (int)touch.touches[0].y;
                if (!touch_down) {
                    touch_down = true;
                    touch_ignored = app.latch_release;
                    touch_start_x = tx;
                    touch_start_y = ty;
                }
                touch_last_x = tx;
                touch_last_y = ty;
            } else if (touch_down) {
                touch_down = false;
                bool ignored = touch_ignored;
                touch_ignored = false;
                if (!ignored) {
                    int dx = touch_last_x - touch_start_x;
                    int dy = touch_last_y - touch_start_y;
                    if (dx * dx + dy * dy <= 28 * 28)
                        activate_hit_at(&app, touch_last_x, touch_last_y);
                }
            }
        }
        bool drew = false;
        if (app.running) {
            sync_async_dirty_state(&app);
            if (app.dirty || app.artwork_pending) {
                app.dirty = false;
                app.artwork_pending = false;
                draw_frame(&app);
                drew = true;
            }
        }
        /* framebufferEnd() already paces drawn frames to 60 Hz VSync; only sleep when idle
         * so Switch animations and transitions stay at smooth 60 FPS instead of dropping to ~30 FPS. */
        if (!drew && !app.dirty && !app.artwork_pending &&
            !hub_has_active_animation(&app, hub_monotonic_ms())) {
            svcSleepThread(16000000);
        }
    }
    hub_lifecycle_notify_exit();
#endif
    status = 0;
finish:
#ifdef ALICEHUB_LINUX
    hub_progress_set_wakeup((uint32_t)-1);
#else
    switch_asset_sync_join();
#endif
    hub_stop_update_check();
    hub_details_invalidate();
    picker_ambient_bg_free(&app.ambient_bg);
    free(app.bg_cache);
    free(app.prev_frame);
    free(app.curr_frame);
    clear_artwork(&app);
    free(app.logo);
    hub_library_free(&app.library);
    picker_close(&app.picker);
#ifndef ALICEHUB_LINUX
    romfsExit();
#endif
    return status;
}
