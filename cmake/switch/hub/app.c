#include "hub.h"
#include "install_transaction.h"
#include "instances.h"
#include "online_download.h"
#include "platform.h"
#include "support_files.h"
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

#ifdef ALICEHUB_LINUX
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
    uint64_t toast_until_ms;
    uint64_t last_redraw_gen;
#ifdef ALICEHUB_LINUX
    HitRect hits[MAX_HITS];
    size_t hit_count;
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

#ifdef ALICEHUB_LINUX
static void add_hit(HubApp *app, int x, int y, int w, int h, HitKind kind, size_t index, HubInput input)
{
    if (app->hit_count < MAX_HITS)
        app->hits[app->hit_count++] = (HitRect){x, y, w, h, kind, index, input};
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

static u64 poll_controllers_mask(const HubApp *app)
{
    u64 mask = 0;
    const int deadzone = 16384;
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
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_A))
            mask |= PAD_CONFIRM;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_B) ||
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
    if (app->loaded_artwork) {
        app->artwork_pending = true;
        return NULL;
    }
    app->loaded_artwork = true;
    ArtworkSlot *cached = &slots[victim];
    free(cached->image);
    snprintf(cached->key, sizeof(cached->key), "%s", key);
    cached->used = true;
    cached->last_used = ++app->artwork_clock;
    cached->image = cover ? picker_art_cover(key, ART_WIDTH, ART_HEIGHT) : picker_art_catalog(key, 48, 48);
    return cached->image;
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
            Frame *frame = &app->stack[app->depth++];
            *frame = (Frame){.screen = app->screens[i], .focus = (size_t)-1};
            if (game) {
                frame->game = *game;
                frame->has_game = true;
            }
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
    --app->depth;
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
    hub_library_sort(&app->library, settings->sort);
    app->dirty = true;
    return true;
}
const char *hub_returned_instance(const HubApp *app) { return app->returned.game.instance_id; }

void hub_dialog(HubApp *app, const char *title, const char *detail)
{
    snprintf(app->dialog_title, sizeof(app->dialog_title), "%s", title);
    snprintf(app->dialog_detail, sizeof(app->dialog_detail), "%s", detail);
    app->dirty = true;
    hub_wait_for_release(app);
}

void hub_toast(HubApp *app, const char *message)
{
    snprintf(app->toast, sizeof(app->toast), "%s", message);
    app->toast_until_ms = hub_monotonic_ms() + 2500u;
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
    char error[160] = {0};
    if (!hub_launch_game(app, game, error)) {
        launch_error(app, game, hub_tr("无法启动游戏", "ゲームを起動できません", "Cannot start game"),
                     *error ? error : hub_tr("引擎启动失败。", "エンジンの起動に失敗しました。", "Engine launch failed."));
    }
#ifdef ALICEHUB_LINUX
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
    picker_label(&app->picker, 64, 149, 1216, 18, PRIMARY, subtitle);
    picker_label(&app->picker, 64, 205, 1216, 45, INK, title);
}

void hub_library_heading(HubApp *app, const char *subtitle, bool online_focused)
{
    Picker *p = &app->picker;
    picker_panel(p, 64, 122, 1152, 58, 14, online_focused ? PRIMARY : OUTLINE);
    picker_panel(p, 66, 124, 1148, 54, 12, online_focused ? CHIP : SURFACE);
    picker_label(p, 88, 160, 850, 28, INK, hub_tr("在线下载", "オンラインダウンロード", "Online Download"));
    picker_label(p, 948, 159, 1192, 20, PRIMARY, hub_tr("浏览目录  >", "カタログを見る  >", "Browse the catalog  >"));
    picker_label(p, 64, 226, 370, 36, INK, hub_tr("我的游戏", "ゲーム一覧", "Your games"));
    picker_label(p, 375, 223, 1030, 18, PRIMARY, subtitle);
#ifdef ALICEHUB_LINUX
    add_hit(app, 64, 122, 1152, 58, HIT_ONLINE_BANNER, 0, HUB_CONFIRM);
#endif
}

void hub_link_card(HubApp *app, const char *detail, const char *url)
{
    Picker *p = &app->picker;
    picker_panel(p, 64, 242, 1152, 148, 18, SURFACE);
    picker_label(p, 96, 298, 1184, 25, INK, detail);
    picker_label(p, 96, 353, 1184, 22, PRIMARY, url);
}

void hub_hints(HubApp *app, const char *confirm, const char *back, const char *action)
{
    hub_hints_extra(app, confirm, back, action, NULL, true);
}

void hub_hints_extra(HubApp *app, const char *confirm, const char *back, const char *action,
                     const char *secondary, bool paging)
{
    Picker *p = &app->picker;
    picker_panel(p, 0, 628, PICKER_WIDTH, 1, 0, OUTLINE);
    picker_panel(p, 0, 629, PICKER_WIDTH, 91, 0, SURFACE);
    if (paging) {
        picker_hint(p, 64, "L", hub_tr("上一页", "前のページ", "Previous page"), false);
        picker_hint(p, 296, "R", hub_tr("下一页", "次のページ", "Next page"), false);
    }
    if (secondary)
        picker_hint(p, 506, "Y", secondary, false);
    if (action)
        picker_hint(p, 692, "X", action, false);
    if (confirm)
        picker_hint(p, 900, "A", confirm, true);
    if (back)
        picker_hint(p, 1094, "B", back, false);
#ifdef ALICEHUB_LINUX
    if (paging) {
        add_hit(app, 64, 646, 220, 48, HIT_HINT, 0, HUB_PREV_PAGE);
        add_hit(app, 296, 646, 200, 48, HIT_HINT, 0, HUB_NEXT_PAGE);
    }
    if (secondary)
        add_hit(app, 506, 646, 180, 48, HIT_HINT, 0, HUB_SECONDARY);
    if (action)
        add_hit(app, 692, 646, 200, 48, HIT_HINT, 0, HUB_ACTION);
    if (confirm)
        add_hit(app, 900, 646, 188, 48, HIT_HINT, 0, HUB_CONFIRM);
    if (back)
        add_hit(app, 1094, 646, 160, 48, HIT_HINT, 0, HUB_BACK);
#endif
}

void hub_empty(HubApp *app, const char *title, const char *detail)
{
    Picker *p = &app->picker;
    picker_panel(p, 64, 242, 1152, 334, 22, SURFACE);
    picker_label(p, 322, 377, 1070, 35, INK, title);
    picker_label(p, 322, 426, 1070, 22, MUTED, detail);
}

void hub_grid_art(HubApp *app, size_t count, size_t focus, HubItems items, HubArtworkKey artwork, const void *data)
{
    Picker *p = &app->picker;
    if (!count) {
        char empty_detail[160];
        snprintf(empty_detail, sizeof(empty_detail),
                 hub_tr("请将游戏放入对应引擎的 games 目录（%s）。",
                        "ゲームを対応エンジンの games フォルダー（%s）に配置してください。",
                        "Add a game to its engine's games folder (%s)."),
                 hub_storage_label());
        hub_empty(app, hub_tr("暂无可显示的游戏", "表示できるゲームがありません", "No games to show"), empty_detail);
        return;
    }
    size_t first = focus < count ? focus / CARD_COUNT * CARD_COUNT : 0;
    for (size_t i = first; i < count && i < first + CARD_COUNT; ++i) {
        int x = 64 + (int)(i - first) * 292;
        bool active = i == focus;
        HubItem item = items(data, i);
        picker_panel(p, x, 242, CARD_WIDTH, 334, 22, active ? PRIMARY : OUTLINE);
        picker_panel(p, x + 3, 245, CARD_WIDTH - 6, 328, 19, active ? CHIP : SURFACE);
        const u16 *image = visible_artwork(app, i, artwork, data, true);
        if (image)
            picker_image(p, x + 12, 254, ART_WIDTH, ART_HEIGHT, 16, image);
        else
            picker_placeholder(p, x + 12, 254, item.title);
        picker_label(p, x + 17, 494, x + CARD_WIDTH - 17, 24, INK, item.title);
        if (item.subtitle)
            picker_label(p, x + 17, 550, x + CARD_WIDTH - 17, 18, MUTED, item.subtitle);
#ifdef ALICEHUB_LINUX
        add_hit(app, x, 242, CARD_WIDTH, 334, HIT_GRID_CARD, i, HUB_CONFIRM);
#endif
    }
    char position[52];
    if (focus < count)
        snprintf(position, sizeof(position), "%zu / %zu", focus + 1, count);
    else
        snprintf(position, sizeof(position), hub_tr("共 %zu 款游戏", "%zu 本のゲーム", "%zu games"), count);
    picker_label(p, 1070, 223, 1216, 21, MUTED, position);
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
    for (size_t i = first; i < count && i < first + page; ++i) {
        int y = 239 + (int)(i - first) * 70;
        HubItem item = items(data, i);
        picker_panel(p, 64, y, 1152, 60, 14, i == focus ? CHIP : SURFACE);
        const u16 *image = visible_artwork(app, i, artwork, data, false);
        if (image)
            picker_image(p, 74, y + 6, 48, 48, 7, image);
        picker_label(p, artwork ? 138 : 88, y + 38, 850, 26, INK, item.title);
        if (item.subtitle)
            picker_label(p, 870, y + 38, 1190, 21, MUTED, item.subtitle);
#ifdef ALICEHUB_LINUX
        add_hit(app, 64, y, 1152, 60, HIT_LIST_ROW, i, HUB_CONFIRM);
#endif
    }
}

void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    hub_list_art(app, count, focus, items, NULL, data);
}

static void draw_frame_contents(HubApp *app)
{
    app->loaded_artwork = false;
#ifdef ALICEHUB_LINUX
    app->hit_count = 0;
#endif
    Picker *p = &app->picker;
    picker_begin(p, false);
    for (int y = 0; y < PICKER_HEIGHT; ++y)
        picker_panel(p, 0, y, PICKER_WIDTH, 1, 0, picker_mix(0x171C2E, 0x0E1014, y * 255 / PICKER_HEIGHT));
    picker_panel(p, 0, 0, PICKER_WIDTH, 106, 0, SURFACE);
    if (app->logo)
        picker_image(p, 64, 24, 58, 58, 16, app->logo);
    picker_label(p, 141, 69, 800, 40, INK, "AliceHub");
    picker_panel(p, 1028, 32, 188, 42, 21, CHIP);
    picker_label(p, 1055, 60, 1196, 21, PRIMARY, hub_platform_badge());
    Frame *top = &app->stack[app->depth - 1];
    top->screen->draw(app, &top->focus, top->has_game ? &top->game : NULL);
    if (app->toast_until_ms && app->toast[0]) {
        picker_panel(p, 362, 558, 556, 56, 16, CHIP);
        picker_label(p, 385, 595, 896, 22, INK, app->toast);
    }
    if (*app->dialog_title) {
        for (int y = 107; y < 628; ++y)
            for (int x = 0; x < PICKER_WIDTH; ++x) {
                u16 *pixel = p->pixels + y * p->stride + x;
                *pixel = (*pixel & 0xf7de) >> 1;
            }
        picker_panel(p, 222, 242, 836, 240, 22, OUTLINE);
        picker_panel(p, 224, 244, 832, 236, 20, VARIANT);
        picker_label(p, 260, 308, 1020, 32, WARN, app->dialog_title);
        picker_label(p, 260, 365, 1020, 22, INK, app->dialog_detail);
        picker_panel(p, 260, 401, 164, 45, 16, PRIMARY);
        picker_label(p, 278, 431, 415, 20, ON_PRIMARY, hub_tr("A   关闭", "A   閉じる", "A   Dismiss"));
#ifdef ALICEHUB_LINUX
        add_hit(app, 222, 242, 836, 240, HIT_DIALOG_DISMISS, 0, HUB_CONFIRM);
#endif
    }
}

static void draw_frame(HubApp *app)
{
    draw_frame_contents(app);
    picker_present(&app->picker);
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
    SDL_Rect input_rect = {246, 314, 788, 56};
    SDL_SetTextInputRect(&input_rect);
    SDL_StartTextInput();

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
                draw_frame_contents(app);
                for (int y = 0; y < PICKER_HEIGHT; ++y)
                    for (int x = 0; x < PICKER_WIDTH; ++x) {
                        u16 *pixel = p->pixels + y * p->stride + x;
                        *pixel = (*pixel & 0xf7de) >> 1;
                    }
                if (backdrop)
                    memcpy(backdrop, p->pixels, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(*backdrop));
                backdrop_dirty = false;
            } else {
                picker_begin(p, false);
                memcpy(p->pixels, backdrop, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(*backdrop));
            }
            picker_panel(p, 210, 198, 860, 294, 22, OUTLINE);
            picker_panel(p, 212, 200, 856, 290, 20, VARIANT);
            picker_label(p, 246, 250, 1034, 30, INK,
                         header && *header ? header : hub_tr("输入文本", "テキストを入力", "Enter text"));
            if (guide && *guide)
                picker_label(p, 246, 286, 1034, 19, MUTED, guide);
            picker_panel(p, 244, 312, 792, 60, 14, PRIMARY);
            picker_panel(p, 246, 314, 788, 56, 12, SURFACE);

            char display[1024];
            const char *cursor = last_cursor_on ? "|" : "";
            if (composition[0])
                snprintf(display, sizeof(display), "%s[%s]%s", buf, composition, cursor);
            else
                snprintf(display, sizeof(display), "%s%s", buf, cursor);
            picker_label(p, 264, 351, 1018, 24, INK, display);

            picker_panel(p, 246, 412, 184, 46, 16, PRIMARY);
            picker_label(p, 266, 442, 418, 20, ON_PRIMARY, hub_tr("Enter  确认", "Enter  決定", "Enter  Confirm"));
            picker_panel(p, 450, 412, 168, 46, 16, CHIP);
            picker_label(p, 474, 442, 608, 20, INK, hub_tr("Esc  取消", "Esc  キャンセル", "Esc  Cancel"));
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
                    if (mx >= 246 && mx < 430 && my >= 412 && my < 458) {
                        accepted = true;
                        active = false;
                    /* Cancel button: {450, 412, 168, 46} */
                    } else if (mx >= 450 && mx < 618 && my >= 412 && my < 458) {
                        active = false;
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

#ifdef ALICEHUB_LINUX
static int compute_wait_timeout_ms(const HubApp *app, uint64_t now_ms)
{
    if (app->dirty || app->artwork_pending)
        return 0;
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
        uint64_t rem = app->toast_until_ms - now_ms;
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
    app.logo = hub_asset_path(logo_path, "alicehub.png") ? picker_art_load(logo_path, 58, 58) : NULL;
    bool settings_ok = hub_settings_load(hub_root(), &app.settings);
    hub_language_apply(app.settings.language, hub_system_language());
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
        (void)hub_sync_shared_switch_assets();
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
                if (*app.dialog_title) {
                    dispatch(&app, HUB_CONFIRM);
                    break;
                }
                const HitRect *hit = find_hit(&app, ev.button.x, ev.button.y);
                if (!hit || app.depth == 0)
                    break;
                Frame *top = &app.stack[app.depth - 1];
                if (hit->kind == HIT_ONLINE_BANNER) {
                    top->focus = 0;
                    dispatch(&app, HUB_CONFIRM);
                } else if (hit->kind == HIT_GRID_CARD) {
                    size_t offset = !strcmp(top->screen->id, "library") ? 1 : 0;
                    top->focus = offset + hit->index;
                    dispatch(&app, HUB_CONFIRM);
                } else if (hit->kind == HIT_LIST_ROW) {
                    top->focus = hit->index;
                    dispatch(&app, HUB_CONFIRM);
                } else if (hit->kind == HIT_HINT) {
                    dispatch(&app, hit->input);
                } else if (hit->kind == HIT_DIALOG_DISMISS) {
                    dispatch(&app, HUB_CONFIRM);
                }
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
    while (app.running && appletMainLoop()) {
        padUpdate(&pad);
        u64 held = padGetButtons(&pad);
        if (app.latch_release) {
            app.blocked = held;
            app.latch_release = false;
        }
        app.blocked &= held;
        padRepeaterUpdate(&repeat, held & directions & ~app.blocked);
        u64 keys = (padGetButtonsDown(&pad) | padRepeaterGetButtons(&repeat)) & ~app.blocked;
        for (size_t i = 0; i < sizeof(inputs) / sizeof(*inputs); ++i)
            if (keys & inputs[i].button) {
                dispatch(&app, inputs[i].event);
                break;
            }
        if (app.running) {
            sync_async_dirty_state(&app);
            if (app.dirty || app.artwork_pending) {
                app.dirty = false;
                app.artwork_pending = false;
                draw_frame(&app);
            }
        }
        svcSleepThread(16000000);
    }
    hub_lifecycle_notify_exit();
#endif
    status = 0;
finish:
#ifdef ALICEHUB_LINUX
    hub_progress_set_wakeup((uint32_t)-1);
#endif
    hub_stop_update_check();
    hub_details_invalidate();
    clear_artwork(&app);
    free(app.logo);
    hub_library_free(&app.library);
    picker_close(&app.picker);
#ifndef ALICEHUB_LINUX
    romfsExit();
#endif
    return status;
}
