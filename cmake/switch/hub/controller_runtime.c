#include "controller_runtime.h"
#ifdef __SWITCH__
#include "../controller.h"
#endif

#include <string.h>
#ifdef ALICEHUB_WINDOWS
#include <stdlib.h>
#include <windows.h>
#include <shellapi.h>
#endif

static ControllerProfile profile;
static bool remapping, overlay_mouse;
static uint32_t new_touch_buttons;
static struct {
    bool active;
    SDL_TouchID device;
    SDL_FingerID finger;
    int slot;
#ifdef ALICEHUB_WINDOWS
    uint32_t directions;
#endif
} fingers[16];

#ifdef ALICEHUB_WINDOWS
enum { TOUCH_STICK = CP_BUTTONS + 1, TOUCH_KEYBOARD };
static bool windows_profile;
static unsigned deadzone, sensitivity;

static bool profile_value(const char **cursor, unsigned min, unsigned max, unsigned *value)
{
    const char *p = *cursor;
    unsigned n = 0, digits = 0;
    while (*p >= '0' && *p <= '9') {
        n = n * 10 + (unsigned)(*p++ - '0');
        if (++digits > 3 || n > max)
            return false;
    }
    if (!digits || n < min || (*p && *p != ' '))
        return false;
    *cursor = *p ? p + 1 : p;
    *value = n;
    return true;
}

static bool load_windows_profile(const char *p)
{
    unsigned enabled, version, zone, speed;
    if (!p || !profile_value(&p, 1, 1, &version) || !profile_value(&p, 0, 1, &enabled) ||
        !profile_value(&p, 0, 90, &zone) || !profile_value(&p, 25, 300, &speed))
        return false;
    ControllerProfile candidate = {.touch_enabled = enabled};
    for (size_t i = 0; i < CP_BUTTONS; ++i) {
        unsigned binding;
        if (!profile_value(&p, 0, CP_BUTTONS, &binding))
            return false;
        candidate.binding[i] = binding;
    }
    bool occupied[CP_ROWS][CP_COLUMNS] = {{false}};
    for (size_t i = 0; i < CP_TOUCH_BUTTONS; ++i) {
        unsigned button, column, row;
        if (!profile_value(&p, 0, TOUCH_KEYBOARD, &button) ||
            !profile_value(&p, 0, CP_COLUMNS - 1, &column) ||
            !profile_value(&p, 0, CP_ROWS - 1, &row) || occupied[row][column])
            return false;
        occupied[row][column] = true;
        candidate.touch[i] = (ControllerTouchButton){button, column, row};
    }
    unsigned abxy_layout = 0;
    if (*p && (!profile_value(&p, 0, 1, &abxy_layout) || *p))
        return false;
    candidate.abxy_xbox_layout = abxy_layout != 0;
    profile = candidate;
    deadzone = zone;
    sensitivity = speed;
    return true;
}

bool windows_controls_profile(void) { return windows_profile; }
float windows_controls_deadzone(void) { return deadzone / 100.0f; }
float windows_controls_sensitivity(void) { return sensitivity / 100.0f; }

uint32_t windows_controls_stick(int x, int y)
{
    if (!windows_profile)
        return 0;
    int threshold = 32767 * (int)deadzone / 100 + 32767 * (100 - (int)deadzone) / (4 * (int)sensitivity);
    if (threshold > 32766)
        threshold = 32766;
    return (x < -threshold ? 1u << CP_LEFT : x > threshold ? 1u << CP_RIGHT : 0) |
           (y < -threshold ? 1u << CP_UP : y > threshold ? 1u << CP_DOWN : 0);
}

static void show_windows_keyboard(void)
{
    WCHAR path[MAX_PATH];
    static const WCHAR suffix[] = L"\\osk.exe";
    UINT length = GetSystemDirectoryW(path, SDL_arraysize(path));
    if (!length || length + SDL_arraysize(suffix) > SDL_arraysize(path))
        return;
    memcpy(path + length, suffix, sizeof(suffix));
    ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNOACTIVATE);
}
#endif

void switch_controls_load(const char *engine, const char *game_folder)
{
#ifdef ALICEHUB_WINDOWS
    windows_profile = load_windows_profile(getenv("ALICEHUB_WINDOWS_INPUT"));
    if (windows_profile) {
        remapping = true;
        switch_controls_release_touch();
        return;
    }
#endif
    HubGame game;
    const char *name = strrchr(game_folder, '/');
    const HubGame *selected = NULL;
    for (int i = 0; i < HUB_ENGINE_COUNT; ++i)
        if (!strcmp(hub_engines[i].id, engine) && hub_game_init(&game, i, name ? name + 1 : game_folder))
            selected = &game;
    controller_profile_load(HUB_ROOT, selected, &profile);
    remapping = profile.touch_enabled;
    for (unsigned i = 0; i < CP_BUTTONS; ++i)
        remapping |= profile.binding[i] != i;
    switch_controls_release_touch();
}

void switch_controls_release_touch(void)
{
    memset(fingers, 0, sizeof(fingers));
    new_touch_buttons = 0;
    overlay_mouse = false;
}

bool switch_controls_remapping(void)
{
    return remapping;
}

bool switch_controls_touch_enabled(void)
{
    return profile.touch_enabled;
}

bool switch_controls_has_tuning(void)
{
#ifdef ALICEHUB_WINDOWS
    if (windows_profile)
        return true;
#endif
    return profile.deadzone_pct != CP_DEADZONE_DEFAULT ||
           (profile.sensitivity_pct >= CP_SENSITIVITY_MIN && profile.sensitivity_pct != CP_SENSITIVITY_DEFAULT);
}

float switch_controls_deadzone(void)
{
#ifdef ALICEHUB_WINDOWS
    if (windows_profile)
        return deadzone / 100.0f;
#endif
    return (float)profile.deadzone_pct / 100.0f;
}

float switch_controls_sensitivity(void)
{
#ifdef ALICEHUB_WINDOWS
    if (windows_profile)
        return sensitivity / 100.0f;
#endif
    unsigned sens = profile.sensitivity_pct >= CP_SENSITIVITY_MIN ? profile.sensitivity_pct : CP_SENSITIVITY_DEFAULT;
    return (float)sens / 100.0f;
}

uint32_t switch_controls_stick(int x, int y)
{
#ifdef ALICEHUB_WINDOWS
    if (windows_profile)
        return windows_controls_stick(x, y);
#endif
    int dz = (int)profile.deadzone_pct;
    int sens = (int)(profile.sensitivity_pct >= CP_SENSITIVITY_MIN ? profile.sensitivity_pct : CP_SENSITIVITY_DEFAULT);
    int threshold = 32767 * dz / 100 + 32767 * (100 - dz) / (4 * sens);
    if (threshold > 32766)
        threshold = 32766;
    return (x < -threshold ? 1u << CP_LEFT : x > threshold ? 1u << CP_RIGHT : 0) |
           (y < -threshold ? 1u << CP_UP : y > threshold ? 1u << CP_DOWN : 0);
}

static uint32_t held_touch_buttons(void)
{
    uint32_t held = 0;
    for (size_t i = 0; i < SDL_arraysize(fingers); ++i) {
        if (!fingers[i].active || fingers[i].slot < 0)
            continue;
        unsigned button = controller_profile_layout_button(&profile, profile.touch[fingers[i].slot].button);
        if (button < CP_BUTTONS)
            held |= 1u << button;
#ifdef ALICEHUB_WINDOWS
        if (button == TOUCH_STICK)
            held |= fingers[i].directions;
#endif
    }
    return held;
}

uint32_t switch_controls_buttons(uint32_t physical)
{
    uint32_t result = controller_profile_map(&profile, physical) | held_touch_buttons() | new_touch_buttons;
    new_touch_buttons = 0;
    return result;
}

uint32_t switch_controls_gamecontroller(SDL_GameController *controller)
{
    if (!controller)
        return 0;
    static const struct {
        SDL_GameControllerButton sdl;
        ControllerButton button;
    } map[] = {
        {SDL_CONTROLLER_BUTTON_DPAD_UP, CP_UP},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, CP_DOWN},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, CP_LEFT},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, CP_RIGHT},
        {SDL_CONTROLLER_BUTTON_A, CP_A},
        {SDL_CONTROLLER_BUTTON_B, CP_B},
        {SDL_CONTROLLER_BUTTON_X, CP_X},
        {SDL_CONTROLLER_BUTTON_Y, CP_Y},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, CP_L},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, CP_R},
        {SDL_CONTROLLER_BUTTON_BACK, CP_MINUS},
        {SDL_CONTROLLER_BUTTON_START, CP_PLUS},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK, CP_LSTICK},
        {SDL_CONTROLLER_BUTTON_RIGHTSTICK, CP_RSTICK},
    };
#ifdef __SWITCH__
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(controller);
    SDL_JoystickID instance = joystick ? SDL_JoystickInstanceID(joystick) : -1;
#endif
    uint32_t result = 0;
    for (size_t i = 0; i < SDL_arraysize(map); ++i) {
        SDL_GameControllerButton physical = map[i].sdl;
#ifdef __SWITCH__
        physical = alicehub_switch_face_button(controller, instance, physical);
#endif
        if (SDL_GameControllerGetButton(controller, physical))
            result |= 1u << map[i].button;
    }
    if (SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 11468)
        result |= 1u << CP_ZL;
    if (SDL_GameControllerGetAxis(controller, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 11468)
        result |= 1u << CP_ZR;
    return result;
}

uint32_t switch_controls_joystick_button(unsigned index)
{
    static const ControllerButton raw[] = {
        CP_A, CP_B, CP_X, CP_Y, CP_LSTICK, CP_RSTICK, CP_L, CP_R,
        CP_ZL, CP_ZR, CP_PLUS, CP_MINUS, CP_LEFT, CP_UP, CP_RIGHT, CP_DOWN
    };
    return index < SDL_arraysize(raw) ? 1u << raw[index] : 0;
}

static int touch_hit(float x, float y)
{
#ifdef ALICEHUB_WINDOWS
    if (windows_profile && x > 0 && x < 1 && y > 0 && y < 1) {
        for (size_t i = 0; i < CP_TOUCH_BUTTONS; ++i)
            if (profile.touch[i].button >= TOUCH_STICK &&
                profile.touch[i].column == (unsigned)(x * CP_COLUMNS) &&
                profile.touch[i].row == (unsigned)(y * CP_ROWS))
                return (int)i;
    }
#endif
    // SDL's renderer clamps touches in the letterbox to the exact edge.
    return x > 0 && y > 0 ? controller_profile_hit(&profile, x, y) : -1;
}

bool switch_controls_touch(const SDL_Event *event)
{
    if (!profile.touch_enabled)
        return false;
    switch (event->type) {
#ifdef ALICEHUB_WINDOWS
    case SDL_WINDOWEVENT:
        if (event->window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
            event->window.event == SDL_WINDOWEVENT_MINIMIZED)
            switch_controls_release_touch();
        return false;
#endif
    case SDL_APP_WILLENTERBACKGROUND:
    case SDL_APP_DIDENTERBACKGROUND:
        switch_controls_release_touch();
        return false;
    case SDL_MULTIGESTURE:
        for (size_t i = 0; i < SDL_arraysize(fingers); ++i)
            if (fingers[i].active && fingers[i].device == event->mgesture.touchId && fingers[i].slot >= 0)
                return true;
        return false;
    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
    case SDL_FINGERUP:
        break;
    default:
        return false;
    }
    const SDL_TouchFingerEvent *touch = &event->tfinger;
    if (touch->touchId == SDL_MOUSE_TOUCHID)
        return false;
    size_t free_slot = SDL_arraysize(fingers);
    for (size_t i = 0; i < SDL_arraysize(fingers); ++i) {
        if (!fingers[i].active) {
            free_slot = i;
        } else if (fingers[i].device == touch->touchId && fingers[i].finger == touch->fingerId) {
#ifdef ALICEHUB_WINDOWS
            if (fingers[i].slot >= 0 && event->type == SDL_FINGERMOTION &&
                profile.touch[fingers[i].slot].button == TOUCH_STICK) {
                const ControllerTouchButton *stick = &profile.touch[fingers[i].slot];
                float dx = touch->x * CP_COLUMNS - (stick->column + 0.5f);
                float dy = touch->y * CP_ROWS - (stick->row + 0.5f);
                const float threshold = 0.22f;
                fingers[i].directions =
                    (dx < -threshold ? 1u << CP_LEFT : dx > threshold ? 1u << CP_RIGHT : 0) |
                    (dy < -threshold ? 1u << CP_UP : dy > threshold ? 1u << CP_DOWN : 0);
            }
#endif
            if (event->type == SDL_FINGERUP)
                fingers[i].active = false;
            return fingers[i].slot >= 0;
        }
    }
    if (event->type != SDL_FINGERDOWN || free_slot == SDL_arraysize(fingers))
        return false;
    int slot = touch_hit(touch->x, touch->y);
    fingers[free_slot].active = true;
    fingers[free_slot].device = touch->touchId;
    fingers[free_slot].finger = touch->fingerId;
    fingers[free_slot].slot = slot;
#ifdef ALICEHUB_WINDOWS
    fingers[free_slot].directions = 0;
    if (slot >= 0 && profile.touch[slot].button == TOUCH_KEYBOARD)
        show_windows_keyboard();
#endif
    if (slot >= 0 && profile.touch[slot].button < CP_BUTTONS)
        new_touch_buttons |= 1u << controller_profile_layout_button(&profile, profile.touch[slot].button);
    return slot >= 0;
}

int switch_controls_game_fingers(const SDL_TouchFingerEvent *event)
{
    if (!profile.touch_enabled || event->touchId == SDL_MOUSE_TOUCHID)
        return SDL_GetNumTouchFingers(event->touchId);
    int count = 0;
    for (size_t i = 0; i < SDL_arraysize(fingers); ++i)
        if (fingers[i].active && fingers[i].device == event->touchId && fingers[i].slot < 0)
            ++count;
    return count;
}

static bool touch_mouse_hit(SDL_Window *window, int x, int y)
{
    int w = 0, h = 0;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0 || x < 0 || y < 0 || x >= w || y >= h)
        return false;
    return touch_hit(((float)x + 0.5f) / (float)w, ((float)y + 0.5f) / (float)h) >= 0;
}

bool switch_controls_gl_touch_event(const SDL_Event *event, SDL_Window *window, bool *redraw)
{
    if (!profile.touch_enabled || !window)
        return false;
    uint32_t held = held_touch_buttons();
    bool handled = switch_controls_touch(event);
    *redraw |= held != held_touch_buttons();
    if (handled)
        return true;
    // SDL sends the first finger's synthetic mouse motion and down before the finger event.
    if (event->type == SDL_MOUSEMOTION && event->motion.which == SDL_TOUCH_MOUSEID)
        return overlay_mouse || touch_mouse_hit(window, event->motion.x, event->motion.y);
    if (event->type == SDL_MOUSEBUTTONDOWN && event->button.which == SDL_TOUCH_MOUSEID) {
        overlay_mouse = touch_mouse_hit(window, event->button.x, event->button.y);
        return overlay_mouse;
    }
    if (event->type == SDL_MOUSEBUTTONUP && event->button.which == SDL_TOUCH_MOUSEID) {
        bool was_overlay = overlay_mouse;
        overlay_mouse = false;
        return was_overlay;
    }
    return false;
}

void switch_controls_draw(int width, int height, ControllerDrawRect draw, void *context)
{
    static const uint8_t glyph[CP_BUTTONS][5] = {
        {4, 14, 21, 4, 4}, {4, 4, 21, 14, 4}, {4, 8, 31, 8, 4}, {4, 2, 31, 2, 4},
        {14, 17, 31, 17, 17}, {30, 17, 30, 17, 30}, {17, 10, 4, 10, 17}, {17, 10, 4, 4, 4},
        {16, 16, 16, 16, 31}, {30, 17, 30, 18, 17}, {31, 2, 4, 8, 31}, {31, 2, 4, 8, 31},
        {0, 0, 31, 0, 0}, {0, 4, 31, 4, 0}, {16, 16, 16, 16, 31}, {30, 17, 30, 18, 17}
    };
    if (!profile.touch_enabled || width < CP_COLUMNS * 8 || height < CP_ROWS * 8)
        return;
    uint32_t held = held_touch_buttons();
    int w = width / CP_COLUMNS, h = height / CP_ROWS;
    int cell = w < h ? w : h;
    int inset = cell / 12;
    for (size_t i = 0; i < CP_TOUCH_BUTTONS; ++i) {
        ControllerTouchButton button = profile.touch[i];
        bool stick = false, keyboard = false;
#ifdef ALICEHUB_WINDOWS
        stick = button.button == TOUCH_STICK;
        keyboard = button.button == TOUCH_KEYBOARD;
#endif
        if (!stick && !keyboard && button.button >= CP_BUTTONS)
            continue;
        unsigned label = controller_profile_layout_button(&profile, button.button);
        bool active = stick ? (held & 15u) != 0 : (held & (1u << label)) != 0;
        SDL_Rect rect = {width * button.column / CP_COLUMNS + inset,
                         height * button.row / CP_ROWS + inset, w - 2 * inset, h - 2 * inset};
        draw(context, &rect, active ? (SDL_Color){127, 206, 255, 240} : (SDL_Color){164, 185, 228, 205});
        rect.x += 2;
        rect.y += 2;
        rect.w -= 4;
        rect.h -= 4;
        draw(context, &rect, active ? (SDL_Color){32, 80, 120, 235} : (SDL_Color){21, 28, 49, 178});
        int scale = cell / 10;
        if (scale < 1)
            scale = 1;
        int x = rect.x + (rect.w - 5 * scale) / 2;
        int y = rect.y + (rect.h - 5 * scale) / 2;
        static const uint8_t keyboard_glyph[5] = {31, 21, 31, 17, 31};
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 5; ++col)
                if (stick ? (row == 2 || col == 2) :
                    ((keyboard ? keyboard_glyph[row] : glyph[label][row]) & (16 >> col))) {
                    SDL_Rect pixel = {x + col * scale, y + row * scale, scale, scale};
                    draw(context, &pixel, (SDL_Color){244, 248, 255, 255});
                }
    }
}

typedef struct {
    SDL_Renderer *renderer;
    SDL_Rect border_idle[CP_TOUCH_BUTTONS];
    SDL_Rect border_active[CP_TOUCH_BUTTONS];
    SDL_Rect fill_idle[CP_TOUCH_BUTTONS];
    SDL_Rect fill_active[CP_TOUCH_BUTTONS];
    SDL_Rect glyphs[CP_TOUCH_BUTTONS * 25];
    int n_border_idle, n_border_active;
    int n_fill_idle, n_fill_active;
    int n_glyphs;
} SdlTouchBatch;

static bool color_eq(SDL_Color a, SDL_Color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static void flush_sdl_rects(SDL_Renderer *renderer, SDL_Color color, const SDL_Rect *rects, int count)
{
    if (count <= 0)
        return;
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
#ifdef SDL_MAJOR_VERSION
    SDL_RenderFillRects(renderer, rects, count);
#else
    for (int i = 0; i < count; ++i)
        SDL_RenderFillRect(renderer, &rects[i]);
#endif
}

static void collect_sdl_rect(void *context, const SDL_Rect *rect, SDL_Color color)
{
    SdlTouchBatch *b = (SdlTouchBatch *)context;
    if (color_eq(color, (SDL_Color){244, 248, 255, 255})) {
        if (b->n_glyphs > 0) {
            SDL_Rect *prev = &b->glyphs[b->n_glyphs - 1];
            if (prev->y == rect->y && prev->h == rect->h && prev->x + prev->w == rect->x) {
                prev->w += rect->w;
                return;
            }
        }
        if (b->n_glyphs < (int)(sizeof(b->glyphs) / sizeof(*b->glyphs))) {
            b->glyphs[b->n_glyphs++] = *rect;
            return;
        }
    } else if (color_eq(color, (SDL_Color){164, 185, 228, 205})) {
        if (b->n_border_idle < CP_TOUCH_BUTTONS) {
            b->border_idle[b->n_border_idle++] = *rect;
            return;
        }
    } else if (color_eq(color, (SDL_Color){127, 206, 255, 240})) {
        if (b->n_border_active < CP_TOUCH_BUTTONS) {
            b->border_active[b->n_border_active++] = *rect;
            return;
        }
    } else if (color_eq(color, (SDL_Color){21, 28, 49, 178})) {
        if (b->n_fill_idle < CP_TOUCH_BUTTONS) {
            b->fill_idle[b->n_fill_idle++] = *rect;
            return;
        }
    } else if (color_eq(color, (SDL_Color){32, 80, 120, 235})) {
        if (b->n_fill_active < CP_TOUCH_BUTTONS) {
            b->fill_active[b->n_fill_active++] = *rect;
            return;
        }
    }
    flush_sdl_rects(b->renderer, color, rect, 1);
}

void switch_controls_draw_sdl(SDL_Renderer *renderer)
{
    if (!profile.touch_enabled)
        return;
    int w, h;
    SDL_RenderGetLogicalSize(renderer, &w, &h);
    if (!w || !h)
        SDL_GetRendererOutputSize(renderer, &w, &h);
    SDL_Color previous;
    SDL_BlendMode blend;
    SDL_GetRenderDrawColor(renderer, &previous.r, &previous.g, &previous.b, &previous.a);
    SDL_GetRenderDrawBlendMode(renderer, &blend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    SdlTouchBatch batch = {.renderer = renderer};
    switch_controls_draw(w, h, collect_sdl_rect, &batch);
    flush_sdl_rects(renderer, (SDL_Color){164, 185, 228, 205}, batch.border_idle, batch.n_border_idle);
    flush_sdl_rects(renderer, (SDL_Color){127, 206, 255, 240}, batch.border_active, batch.n_border_active);
    flush_sdl_rects(renderer, (SDL_Color){21, 28, 49, 178}, batch.fill_idle, batch.n_fill_idle);
    flush_sdl_rects(renderer, (SDL_Color){32, 80, 120, 235}, batch.fill_active, batch.n_fill_active);
    flush_sdl_rects(renderer, (SDL_Color){244, 248, 255, 255}, batch.glyphs, batch.n_glyphs);
    SDL_SetRenderDrawBlendMode(renderer, blend);
    SDL_SetRenderDrawColor(renderer, previous.r, previous.g, previous.b, previous.a);
}
