#define SWITCH_MENU_LANG_STATE_IMPL 1
#include "runtime_menu.h"
#include "runtime_capture.h"
#include "controller_runtime.h"
#include "ui_anim.h"

#if defined(_MSC_VER) && !defined(__clang__)
#include <windows.h>
#else
#include <stdatomic.h>
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef ALICEHUB_LINUX
#include "platform.h"
#include <errno.h>
#include <sys/stat.h>
#else
#include <switch.h>
#define CAPTURE_DIR "sdmc:/switch/alicehub/" ALICEHUB_ENGINE "/screenshots"
#endif
#include <ft2build.h>
#include FT_FREETYPE_H
#include "ui_font.h"

enum { PANEL_W = 640, PANEL_H = 360, VISIBLE_ROWS = 6 };
enum {
    MENU_RESUME = -1,
    MENU_CAPTURE = -2,
    MENU_MODIFIERS = -3,
    MENU_QUICKSAVE = -4,
    MENU_AUDIO_MIXER = -5,
    MENU_TYPOGRAPHY = -6,
    MENU_LIVE_EDIT = -7,
    MENU_AI_TRANSLATE = -8,
    MENU_ORDER = -9,
    MENU_ORDER_ITEM_BASE = -100,
    MENU_ORDER_RESET = -120,
};
enum {
    UP = 1,
    DOWN = 2,
    LEFT = 4,
    RIGHT = 8,
    ACCEPT = 16,
    BACK = 32,
    OPEN = 64,
    QS_SAVE = 128,
    QS_DELETE = 256,
};

typedef struct {
    SwitchMenuPage kind;
    size_t focus;
    size_t top;
    bool confirm_armed;
    int confirm_action;
    bool qs_picker;
    bool qs_movie;
    bool qs_confirm_delete;
    bool qs_confirm_ok;
    int qs_confirm_slot;
    size_t qs_count;
    SwitchMenuQuickSaveSlot qs_slots[SWITCH_MENU_QUICKSAVE_SLOTS];
    char status[SWITCH_MENU_STATUS];
    /* Smooth UI animation state */
    float anim_focus_y;
    bool anim_focus_init;
    float enter_progress;
} MenuPage;

typedef struct {
    unsigned keys;
    bool neutral;
} MenuInput;

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000);
}

#ifdef ALICEHUB_LINUX
static bool poll_linux_controllers(unsigned *keys_out, bool capture_input)
{
    static SDL_GameController *owned[8];
    static bool gc_init_tried;
    if (!gc_init_tried) {
        gc_init_tried = true;
        if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER))
            SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
    }
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER))
        return false;

    for (size_t i = 0; i < SDL_arraysize(owned); ++i) {
        if (owned[i] && !SDL_GameControllerGetAttached(owned[i])) {
            SDL_GameControllerClose(owned[i]);
            owned[i] = NULL;
        }
    }
    SDL_GameControllerUpdate();

    int n = SDL_NumJoysticks();
    const int deadzone = 16384;
    bool any_held = false;
    for (int i = 0; i < n; ++i) {
        if (!SDL_IsGameController(i))
            continue;
        SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        SDL_GameController *c = SDL_GameControllerFromInstanceID(id);
        if (!c) {
            for (size_t s = 0; s < SDL_arraysize(owned); ++s) {
                if (!owned[s]) {
                    owned[s] = SDL_GameControllerOpen(i);
                    c = owned[s];
                    break;
                }
            }
        }
        if (!c || !SDL_GameControllerGetAttached(c))
            continue;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_LEFTSHOULDER) &&
            SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER))
            *keys_out |= OPEN;
        if (!capture_input)
            continue;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_UP) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY) < -deadzone)
            *keys_out |= UP;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_DOWN) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY) > deadzone)
            *keys_out |= DOWN;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_LEFT) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX) < -deadzone)
            *keys_out |= LEFT;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) ||
            SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX) > deadzone)
            *keys_out |= RIGHT;
#ifdef ALICEHUB_VITA
        const bool circle_ok = hub_vita_confirm_is_circle();
        const SDL_GameControllerButton ok_btn =
            circle_ok ? SDL_CONTROLLER_BUTTON_B : SDL_CONTROLLER_BUTTON_A;
        const SDL_GameControllerButton back_btn =
            circle_ok ? SDL_CONTROLLER_BUTTON_A : SDL_CONTROLLER_BUTTON_B;
        if (SDL_GameControllerGetButton(c, ok_btn))
            *keys_out |= ACCEPT;
        if (SDL_GameControllerGetButton(c, back_btn))
            *keys_out |= BACK;
#else
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_A))
            *keys_out |= ACCEPT;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_B))
            *keys_out |= BACK;
#endif
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_X))
            *keys_out |= QS_SAVE;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_Y))
            *keys_out |= QS_DELETE;

        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && !any_held; ++b) {
            if (SDL_GameControllerGetButton(c, (SDL_GameControllerButton)b))
                any_held = true;
        }
        if (!any_held) {
            int lx = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTX);
            int ly = SDL_GameControllerGetAxis(c, SDL_CONTROLLER_AXIS_LEFTY);
            if (lx < -deadzone || lx > deadzone || ly < -deadzone || ly > deadzone)
                any_held = true;
        }
    }
    return any_held;
}

static MenuInput read_input(bool capture_input)
{
    int num_keys = 0;
    const Uint8 *key = SDL_GetKeyboardState(&num_keys);
    unsigned keys = 0;
    bool gc_held = poll_linux_controllers(&keys, capture_input);
    if (key) {
        if (key[SDL_SCANCODE_F1]) keys |= OPEN;
        if (capture_input) {
            if (key[SDL_SCANCODE_UP]) keys |= UP;
            if (key[SDL_SCANCODE_DOWN]) keys |= DOWN;
            if (key[SDL_SCANCODE_LEFT]) keys |= LEFT;
            if (key[SDL_SCANCODE_RIGHT]) keys |= RIGHT;
            if (key[SDL_SCANCODE_RETURN] || key[SDL_SCANCODE_KP_ENTER] || key[SDL_SCANCODE_SPACE])
                keys |= ACCEPT;
            if (key[SDL_SCANCODE_ESCAPE] || key[SDL_SCANCODE_BACKSPACE]) keys |= BACK;
            if (key[SDL_SCANCODE_S] || key[SDL_SCANCODE_X]) keys |= QS_SAVE;
            if (key[SDL_SCANCODE_DELETE] || key[SDL_SCANCODE_Y]) keys |= QS_DELETE;
        }
    }
    bool neutral = capture_input && !gc_held && !keys && !SDL_GetMouseState(NULL, NULL);
    if (neutral && key) {
        for (int i = 0; i < num_keys && neutral; ++i)
            neutral = !key[i];
        for (int i = 0, m = SDL_GetNumTouchDevices(); i < m && neutral; ++i) {
            SDL_TouchID tid = SDL_GetTouchDevice(i);
#ifdef ALICEHUB_VITA
            if (tid == 2)
                continue;
#endif
            neutral = SDL_GetNumTouchFingers(tid) <= 0;
        }
    }
    return (MenuInput){keys, neutral};
}
#else
static bool has_chord(u64 buttons, u64 chord)
{
    return (buttons & chord) == chord;
}

static MenuInput read_input(bool capture_input)
{
    static PadState pad;
    static bool initialized;
    if (!initialized) {
        padInitializeDefault(&pad);
        initialized = true;
    }
    padUpdate(&pad);
    u64 buttons = padGetButtons(&pad);
    u64 up = HidNpadButton_Up | HidNpadButton_StickLUp;
    u64 down = HidNpadButton_Down | HidNpadButton_StickLDown;
    u64 left = HidNpadButton_Left | HidNpadButton_StickLLeft;
    u64 right = HidNpadButton_Right | HidNpadButton_StickLRight;
    u64 accept = HidNpadButton_A, back = HidNpadButton_B;
    u64 qs_save = HidNpadButton_X;
#ifdef __SWITCH__
    u64 qs_del = HidNpadButton_Y;
#else
    u64 qs_del = 1ULL << 3; /* HidNpadButton_Y = BIT(3) in libnx */
#endif
    u32 style = padGetStyleSet(&pad);
    u64 chord = HidNpadButton_L | HidNpadButton_R;
    // Match SDL's positional mapping for one sideways Joy-Con.
    if (style == HidNpadStyleTag_NpadJoyLeft) {
        up = HidNpadButton_StickLRight;
        down = HidNpadButton_StickLLeft;
        left = HidNpadButton_StickLUp;
        right = HidNpadButton_StickLDown;
        accept = HidNpadButton_Left;
        back = HidNpadButton_Down;
        qs_save = HidNpadButton_Up;
        qs_del = HidNpadButton_Right;
        chord = HidNpadButton_LeftSL | HidNpadButton_LeftSR;
    } else if (style == HidNpadStyleTag_NpadJoyRight) {
        up = HidNpadButton_StickRLeft;
        down = HidNpadButton_StickRRight;
        left = HidNpadButton_StickRDown;
        right = HidNpadButton_StickRUp;
        accept = HidNpadButton_A;
        back = HidNpadButton_X;
        qs_save = HidNpadButton_B;
#ifdef __SWITCH__
        qs_del = HidNpadButton_Y;
#else
        qs_del = 1ULL << 3;
#endif
        chord = HidNpadButton_RightSL | HidNpadButton_RightSR;
    }
    int num_keys = 0;
    const Uint8 *key = SDL_GetKeyboardState(&num_keys);
    unsigned keys = 0;
    if (has_chord(buttons, chord) || (key && SDL_SCANCODE_F1 < num_keys && key[SDL_SCANCODE_F1]))
        keys |= OPEN;
    if (capture_input) {
        if ((buttons & up) || (key && SDL_SCANCODE_UP < num_keys && key[SDL_SCANCODE_UP])) keys |= UP;
        if ((buttons & down) || (key && SDL_SCANCODE_DOWN < num_keys && key[SDL_SCANCODE_DOWN])) keys |= DOWN;
        if ((buttons & left) || (key && SDL_SCANCODE_LEFT < num_keys && key[SDL_SCANCODE_LEFT])) keys |= LEFT;
        if ((buttons & right) || (key && SDL_SCANCODE_RIGHT < num_keys && key[SDL_SCANCODE_RIGHT])) keys |= RIGHT;
        if ((buttons & accept) || (key && SDL_SCANCODE_RETURN < num_keys && key[SDL_SCANCODE_RETURN])) keys |= ACCEPT;
        if ((buttons & back) || (key && SDL_SCANCODE_ESCAPE < num_keys && key[SDL_SCANCODE_ESCAPE])) keys |= BACK;
        if (buttons & qs_save) keys |= QS_SAVE;
        if (buttons & qs_del) keys |= QS_DELETE;
#ifdef __SWITCH__
        if (key && SDL_SCANCODE_S < num_keys && key[SDL_SCANCODE_S]) keys |= QS_SAVE;
        if (key && SDL_SCANCODE_DELETE < num_keys && key[SDL_SCANCODE_DELETE]) keys |= QS_DELETE;
#endif
    }
    bool neutral = capture_input && !buttons && !keys && !SDL_GetMouseState(NULL, NULL);
    if (neutral) {
        if (key) {
            for (int i = 0; i < num_keys && neutral; ++i)
                neutral = !key[i];
        }
        for (int i = 0, n = SDL_GetNumTouchDevices(); i < n && neutral; ++i)
            neutral = SDL_GetNumTouchFingers(SDL_GetTouchDevice(i)) <= 0;
    }
    return (MenuInput){keys, neutral};
}
#endif

static int SDLCALL keep_engine_event(void *userdata, SDL_Event *event)
{
    bool *window_dirty = (bool *)userdata;
    Uint32 type = event->type;
    if (window_dirty && type == SDL_WINDOWEVENT) {
        Uint8 we = event->window.event;
        if (we == SDL_WINDOWEVENT_EXPOSED || we == SDL_WINDOWEVENT_RESIZED ||
            we == SDL_WINDOWEVENT_SIZE_CHANGED || we == SDL_WINDOWEVENT_RESTORED) {
            *window_dirty = true;
        }
    }
    return !((type >= SDL_KEYDOWN && type <= SDL_MOUSEWHEEL) ||
             (type >= SDL_JOYAXISMOTION && type <= SDL_JOYBUTTONUP) ||
             (type >= SDL_CONTROLLERAXISMOTION && type <= SDL_CONTROLLERBUTTONUP) ||
             (type >= SDL_FINGERDOWN && type <= SDL_FINGERMOTION));
}

bool switch_menu_lifecycle_pending(void)
{
    return SDL_HasEvent(SDL_QUIT) || SDL_HasEvent(SDL_APP_WILLENTERBACKGROUND) ||
           SDL_HasEvent(SDL_APP_DIDENTERBACKGROUND) || SDL_HasEvent(SDL_RENDER_DEVICE_RESET);
}

bool switch_menu_capture(const SwitchMenu *menu, void *context, char *filename, size_t size)
{
#ifdef ALICEHUB_LINUX
    char engine_dir[HUB_PATH_SIZE], capture_dir[HUB_PATH_SIZE];
    if ((size_t)snprintf(engine_dir, sizeof(engine_dir), "%s/%s", hub_root(), ALICEHUB_ENGINE) >= sizeof(engine_dir) ||
        (size_t)snprintf(capture_dir, sizeof(capture_dir), "%s/screenshots", engine_dir) >= sizeof(capture_dir))
        return false;
    if (mkdir(engine_dir, 0777) != 0 && errno != EEXIST)
        return false;
    return switch_capture_write(capture_dir, menu->capture_extension, time(NULL),
                                menu->capture, context, filename, size);
#else
    return switch_capture_write(CAPTURE_DIR, menu->capture_extension, time(NULL),
                                menu->capture, context, filename, size);
#endif
}

static Uint32 rm_engine_accent(void)
{
    if (!strcmp(ALICEHUB_ENGINE, "xsystem4"))
        return 0xFF5D9Eu;
    if (!strcmp(ALICEHUB_ENGINE, "xsystem35"))
        return 0x4CC3FFu;
    if (!strcmp(ALICEHUB_ENGINE, "system3"))
        return 0xFFB84Du;
    return 0x90A8FFu;
}

static uint32_t rm_isqrt32(uint32_t v)
{
    uint32_t res = 0;
    uint32_t bit = 1u << 30;
    while (bit > v)
        bit >>= 2;
    while (bit != 0) {
        if (v >= res + bit) {
            v -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static unsigned rm_corner_alpha(int dx, int dy, int r)
{
    if (r <= 0)
        return 255u;
    int qx = 2 * dx + 1;
    int qy = 2 * dy + 1;
    uint32_t d2 = (uint32_t)(qx * qx + qy * qy);
    int inner = 2 * r - 1;
    int outer = 2 * r + 1;
    if (inner > 0 && d2 <= (uint32_t)(inner * inner))
        return 255u;
    if (d2 >= (uint32_t)(outer * outer))
        return 0u;
    uint32_t d_fp = rm_isqrt32(d2 << 8);
    uint32_t outer_fp = (uint32_t)outer << 4;
    if (d_fp >= outer_fp)
        return 0u;
    unsigned a = (unsigned)(((outer_fp - d_fp) * 255u) >> 5);
    return a > 255u ? 255u : a;
}

static inline void rm_blend_px(Uint8 *px, unsigned r, unsigned g, unsigned b, unsigned alpha)
{
    if (alpha == 0u)
        return;
    if (alpha >= 255u) {
        px[0] = (Uint8)r;
        px[1] = (Uint8)g;
        px[2] = (Uint8)b;
        px[3] = 255u;
        return;
    }
    unsigned inv = 255u - alpha;
    px[0] = (Uint8)((px[0] * inv + r * alpha + 127u) / 255u);
    px[1] = (Uint8)((px[1] * inv + g * alpha + 127u) / 255u);
    px[2] = (Uint8)((px[2] * inv + b * alpha + 127u) / 255u);
    px[3] = 255u;
}

static void rm_fill_rounded(SDL_Surface *panel, int x, int y, int w, int h, int r,
                            Uint32 rgb, unsigned alpha)
{
    if (!panel || !panel->pixels || w <= 0 || h <= 0 || alpha == 0u)
        return;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    unsigned cr = (rgb >> 16) & 0xffu;
    unsigned cg = (rgb >> 8) & 0xffu;
    unsigned cb = rgb & 0xffu;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > panel->h ? panel->h : y + h;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > panel->w ? panel->w : x + w;
    for (int py = y0; py < y1; ++py) {
        int j = py - y;
        int dy = j < r ? r - 1 - j : (j >= h - r ? j - (h - r) : -1);
        Uint8 *row = (Uint8 *)panel->pixels + py * panel->pitch;
        for (int px = x0; px < x1; ++px) {
            int i = px - x;
            int dx = i < r ? r - 1 - i : (i >= w - r ? i - (w - r) : -1);
            unsigned cov = (dx >= 0 && dy >= 0) ? rm_corner_alpha(dx, dy, r) : 255u;
            if (!cov)
                continue;
            unsigned a = (cov * alpha + 127u) / 255u;
            rm_blend_px(row + px * 4, cr, cg, cb, a);
        }
    }
}

static void rm_gradient_rounded(SDL_Surface *panel, int x, int y, int w, int h, int r,
                                Uint32 top_rgb, Uint32 bot_rgb, unsigned alpha)
{
    if (!panel || !panel->pixels || w <= 0 || h <= 0 || alpha == 0u)
        return;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > panel->h ? panel->h : y + h;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > panel->w ? panel->w : x + w;
    int denom = h > 1 ? h - 1 : 1;
    for (int py = y0; py < y1; ++py) {
        int j = py - y;
        unsigned rgb = ui_lerp_rgb24(top_rgb, bot_rgb, (unsigned)(j * 255 / denom));
        unsigned cr = (rgb >> 16) & 0xffu;
        unsigned cg = (rgb >> 8) & 0xffu;
        unsigned cb = rgb & 0xffu;
        int dy = j < r ? r - 1 - j : (j >= h - r ? j - (h - r) : -1);
        Uint8 *row = (Uint8 *)panel->pixels + py * panel->pitch;
        for (int px = x0; px < x1; ++px) {
            int i = px - x;
            int dx = i < r ? r - 1 - i : (i >= w - r ? i - (w - r) : -1);
            unsigned cov = (dx >= 0 && dy >= 0) ? rm_corner_alpha(dx, dy, r) : 255u;
            if (!cov)
                continue;
            unsigned a = (cov * alpha + 127u) / 255u;
            rm_blend_px(row + px * 4, cr, cg, cb, a);
        }
    }
}

static void rm_stroke_rounded(SDL_Surface *panel, int x, int y, int w, int h, int r,
                              int thickness, Uint32 rgb, unsigned alpha)
{
    if (!panel || !panel->pixels || w <= 0 || h <= 0 || thickness <= 0 || alpha == 0u)
        return;
    if (r < 0) r = 0;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int ir = r > thickness ? r - thickness : 0;
    int iw = w - 2 * thickness;
    int ih = h - 2 * thickness;
    unsigned cr = (rgb >> 16) & 0xffu;
    unsigned cg = (rgb >> 8) & 0xffu;
    unsigned cb = rgb & 0xffu;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > panel->h ? panel->h : y + h;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > panel->w ? panel->w : x + w;
    for (int py = y0; py < y1; ++py) {
        int j = py - y;
        int dy = j < r ? r - 1 - j : (j >= h - r ? j - (h - r) : -1);
        int ij = j - thickness;
        int idy = (ij >= 0 && ij < ih)
            ? (ij < ir ? ir - 1 - ij : (ij >= ih - ir ? ij - (ih - ir) : -1))
            : -2;
        Uint8 *row = (Uint8 *)panel->pixels + py * panel->pitch;
        for (int px = x0; px < x1; ++px) {
            int i = px - x;
            int dx = i < r ? r - 1 - i : (i >= w - r ? i - (w - r) : -1);
            unsigned out_cov = (dx >= 0 && dy >= 0) ? rm_corner_alpha(dx, dy, r) : 255u;
            if (!out_cov)
                continue;
            unsigned in_cov = 0u;
            int ii = i - thickness;
            if (idy != -2 && ii >= 0 && ii < iw) {
                int idx = ii < ir ? ir - 1 - ii : (ii >= iw - ir ? ii - (iw - ir) : -1);
                in_cov = (idx >= 0 && idy >= 0) ? rm_corner_alpha(idx, idy, ir) : 255u;
            }
            if (out_cov <= in_cov)
                continue;
            unsigned a = ((out_cov - in_cov) * alpha + 127u) / 255u;
            rm_blend_px(row + px * 4, cr, cg, cb, a);
        }
    }
}

static void rm_shadow(SDL_Surface *panel, int x, int y, int w, int h, int r,
                      int spread, int dy, unsigned alpha)
{
    if (!panel || !panel->pixels || spread <= 0 || alpha == 0u)
        return;
    int layers = spread >= 6 ? 3 : 2;
    for (int l = layers; l >= 1; --l) {
        int pad = (spread * l) / layers;
        unsigned la = alpha / (unsigned)(layers + l);
        rm_fill_rounded(panel, x - pad / 2, y + dy + pad / 3, w + pad, h + pad / 2,
                        r + pad / 2, 0x05070Du, la);
    }
}

static void rm_gradient_h_tri(SDL_Surface *panel, int x, int y, int w, int h,
                              Uint32 c0, Uint32 c1, Uint32 c2)
{
    if (!panel || !panel->pixels || w <= 0 || h <= 0)
        return;
    int half = w > 1 ? w / 2 : 1;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > panel->w ? panel->w : x + w;
    int y0 = y < 0 ? 0 : y;
    int y1 = y + h > panel->h ? panel->h : y + h;
    for (int px = x0; px < x1; ++px) {
        int i = px - x;
        unsigned rgb = i < half
            ? ui_lerp_rgb24(c0, c1, (unsigned)(i * 255 / half))
            : ui_lerp_rgb24(c1, c2, (unsigned)((i - half) * 255 / (w - half > 0 ? w - half : 1)));
        Uint8 cr = (Uint8)((rgb >> 16) & 0xffu);
        Uint8 cg = (Uint8)((rgb >> 8) & 0xffu);
        Uint8 cb = (Uint8)(rgb & 0xffu);
        for (int py = y0; py < y1; ++py) {
            Uint8 *dst = (Uint8 *)panel->pixels + py * panel->pitch + px * 4;
            dst[0] = cr;
            dst[1] = cg;
            dst[2] = cb;
            dst[3] = 255u;
        }
    }
}

static void rm_ambient_bg_fill(SDL_Surface *panel, Uint32 accent)
{
    if (!panel || !panel->pixels)
        return;
    int w = panel->w, h = panel->h;
    int c1x = w / 5, c1y = h / 6;
    int c2x = (w * 5) / 6, c2y = (h * 4) / 5;
    int r1_sq = (w / 2) * (w / 2);
    int r2_sq = (w / 2) * (w / 2);
    unsigned a1_r = (accent >> 16) & 0xffu, a1_g = (accent >> 8) & 0xffu, a1_b = accent & 0xffu;
    unsigned a2_r = 0x4Cu, a2_g = 0x7Eu, a2_b = 0xFFu;
    for (int y = 0; y < h; ++y) {
        unsigned base = ui_lerp_rgb24(0x13192Au, 0x0B0E17u, (unsigned)(y * 255 / (h > 1 ? h - 1 : 1)));
        unsigned br = (base >> 16) & 0xffu, bg = (base >> 8) & 0xffu, bb = base & 0xffu;
        int dy1 = y - c1y, dy2 = y - c2y;
        int dy1_sq = dy1 * dy1, dy2_sq = dy2 * dy2;
        Uint8 *row = (Uint8 *)panel->pixels + y * panel->pitch;
        for (int x = 0; x < w; ++x) {
            unsigned r = br, g = bg, b = bb;
            int dx1 = x - c1x;
            int d1 = dx1 * dx1 + dy1_sq;
            if (d1 < r1_sq) {
                unsigned f = (unsigned)((r1_sq - d1) * 34 / r1_sq);
                f = (f * f) / 34u;
                r += (a1_r * f) >> 8;
                g += (a1_g * f) >> 8;
                b += (a1_b * f) >> 8;
            }
            int dx2 = x - c2x;
            int d2 = dx2 * dx2 + dy2_sq;
            if (d2 < r2_sq) {
                unsigned f = (unsigned)((r2_sq - d2) * 26 / r2_sq);
                f = (f * f) / 26u;
                r += (a2_r * f) >> 8;
                g += (a2_g * f) >> 8;
                b += (a2_b * f) >> 8;
            }
            row[x * 4 + 0] = (Uint8)(r > 255u ? 255u : r);
            row[x * 4 + 1] = (Uint8)(g > 255u ? 255u : g);
            row[x * 4 + 2] = (Uint8)(b > 255u ? 255u : b);
            row[x * 4 + 3] = 255u;
        }
    }
}

enum { MENU_GLYPH_CACHE_SIZE = 1024, MENU_MAX_FALLBACK_FACES = 8 };

typedef struct {
    int slot;
    char path[512];
    uint8_t *rgba;
    int w;
    int h;
    bool loaded;
    bool attempted;
} MenuThumbCache;

static MenuThumbCache qs_thumb_cache;

static void invalidate_thumb_cache(void)
{
    free(qs_thumb_cache.rgba);
    memset(&qs_thumb_cache, 0, sizeof(qs_thumb_cache));
}

/* =========================================================================
 * Self-contained pure-C PNG decoder (RFC 1950 zlib + RFC 1951 DEFLATE +
 * PNG filters 0..4, 8-bit Gray/RGB/Indexed/GrayA/RGBA, non-interlaced).
 * Zero external libpng/zlib link dependencies across all engines & tests.
 * ========================================================================= */

enum {
    PNG_THUMB_MAX_FILE = 4 * 1024 * 1024,
    PNG_THUMB_MAX_DIM = 2048,
    PNG_THUMB_MAX_PIXELS = 2048 * 2048,
};

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;
    uint32_t buf;
    unsigned bits;
} PngBits;

typedef struct {
    uint16_t count[16];
    uint16_t symbol[288];
} PngHuff;

static uint32_t png_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static bool png_bits_read(PngBits *b, unsigned n, uint32_t *out)
{
    if (n == 0) {
        *out = 0;
        return true;
    }
    while (b->bits < n) {
        if (b->pos >= b->len)
            return false;
        b->buf |= (uint32_t)b->data[b->pos++] << b->bits;
        b->bits += 8;
    }
    *out = b->buf & ((1u << n) - 1u);
    b->buf >>= n;
    b->bits -= n;
    return true;
}

static void png_bits_align_byte(PngBits *b)
{
    unsigned drop = b->bits & 7u;
    b->buf >>= drop;
    b->bits -= drop;
    size_t whole = b->bits / 8u;
    if (whole <= b->pos)
        b->pos -= whole;
    b->buf = 0;
    b->bits = 0;
}

static bool png_huff_build(PngHuff *h, const uint8_t *lengths, unsigned num_syms)
{
    memset(h, 0, sizeof(*h));
    for (unsigned i = 0; i < num_syms; ++i) {
        if (lengths[i] > 15u)
            return false;
        h->count[lengths[i]]++;
    }
    if (h->count[0] == num_syms)
        return true;
    int left = 1;
    for (unsigned len = 1; len <= 15; ++len) {
        left <<= 1;
        left -= (int)h->count[len];
        if (left < 0)
            return false;
    }
    uint16_t offs[16];
    offs[1] = 0;
    for (unsigned len = 1; len < 15; ++len)
        offs[len + 1] = (uint16_t)(offs[len] + h->count[len]);
    for (unsigned sym = 0; sym < num_syms; ++sym) {
        if (lengths[sym] != 0)
            h->symbol[offs[lengths[sym]]++] = (uint16_t)sym;
    }
    return true;
}

static bool png_huff_decode(PngBits *b, const PngHuff *h, unsigned *sym_out)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (unsigned len = 1; len <= 15; ++len) {
        uint32_t bit = 0;
        if (!png_bits_read(b, 1, &bit))
            return false;
        code |= (int)bit;
        int count = (int)h->count[len];
        if (code - count < first) {
            *sym_out = h->symbol[index + (code - first)];
            return true;
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return false;
}

static bool png_inflate_codes(PngBits *b, const PngHuff *lit_huff, const PngHuff *dist_huff,
                              uint8_t *out, size_t out_cap, size_t *out_pos)
{
    static const uint16_t len_base[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const uint8_t len_extra[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const uint16_t dist_base[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static const uint8_t dist_extra[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    for (;;) {
        unsigned sym = 0;
        if (!png_huff_decode(b, lit_huff, &sym))
            return false;
        if (sym < 256u) {
            if (*out_pos >= out_cap)
                return false;
            out[(*out_pos)++] = (uint8_t)sym;
        } else if (sym == 256u) {
            return true;
        } else {
            if (sym > 285u)
                return false;
            unsigned li = sym - 257u;
            uint32_t extra = 0;
            if (!png_bits_read(b, len_extra[li], &extra))
                return false;
            size_t match_len = (size_t)len_base[li] + (size_t)extra;
            unsigned dsym = 0;
            if (!png_huff_decode(b, dist_huff, &dsym) || dsym >= 30u)
                return false;
            uint32_t dextra = 0;
            if (!png_bits_read(b, dist_extra[dsym], &dextra))
                return false;
            size_t dist = (size_t)dist_base[dsym] + (size_t)dextra;
            if (dist == 0 || dist > *out_pos || match_len > out_cap - *out_pos)
                return false;
            for (size_t i = 0; i < match_len; ++i) {
                out[*out_pos] = out[*out_pos - dist];
                (*out_pos)++;
            }
        }
    }
}

static bool png_zlib_inflate(const uint8_t *src, size_t src_len, uint8_t *out, size_t out_expected)
{
    if (!src || src_len < 6)
        return false;
    uint8_t cmf = src[0];
    uint8_t flg = src[1];
    if ((cmf & 0x0fu) != 8u || (cmf >> 4) > 7u ||
        ((((unsigned)cmf << 8) | (unsigned)flg) % 31u) != 0u ||
        (flg & 0x20u) != 0u)
        return false;

    PngBits b = { .data = src + 2, .len = src_len - 2, .pos = 0, .buf = 0, .bits = 0 };
    size_t out_pos = 0;
    uint32_t bfinal = 0;
    do {
        uint32_t btype = 0;
        if (!png_bits_read(&b, 1, &bfinal) || !png_bits_read(&b, 2, &btype))
            return false;
        if (btype == 0u) {
            png_bits_align_byte(&b);
            if (b.len - b.pos < 4u)
                return false;
            uint16_t len = (uint16_t)b.data[b.pos] | ((uint16_t)b.data[b.pos + 1] << 8);
            uint16_t nlen = (uint16_t)b.data[b.pos + 2] | ((uint16_t)b.data[b.pos + 3] << 8);
            b.pos += 4;
            if (((uint32_t)len ^ (uint32_t)nlen) != 0xffffu)
                return false;
            if (len > b.len - b.pos || len > out_expected - out_pos)
                return false;
            memcpy(out + out_pos, b.data + b.pos, len);
            b.pos += len;
            out_pos += len;
        } else if (btype == 1u) {
            uint8_t lit_lens[288];
            uint8_t dist_lens[32];
            for (unsigned i = 0; i <= 143; ++i) lit_lens[i] = 8;
            for (unsigned i = 144; i <= 255; ++i) lit_lens[i] = 9;
            for (unsigned i = 256; i <= 279; ++i) lit_lens[i] = 7;
            for (unsigned i = 280; i <= 287; ++i) lit_lens[i] = 8;
            memset(dist_lens, 5, sizeof(dist_lens));
            PngHuff lit_h, dist_h;
            if (!png_huff_build(&lit_h, lit_lens, 288) || !png_huff_build(&dist_h, dist_lens, 32))
                return false;
            if (!png_inflate_codes(&b, &lit_h, &dist_h, out, out_expected, &out_pos))
                return false;
        } else if (btype == 2u) {
            static const uint8_t cl_order[19] = {
                16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
            };
            uint32_t hlit_r = 0, hdist_r = 0, hclen_r = 0;
            if (!png_bits_read(&b, 5, &hlit_r) || !png_bits_read(&b, 5, &hdist_r) ||
                !png_bits_read(&b, 4, &hclen_r))
                return false;
            unsigned hlit = hlit_r + 257u;
            unsigned hdist = hdist_r + 1u;
            unsigned hclen = hclen_r + 4u;
            if (hlit > 286u || hdist > 30u || hclen > 19u)
                return false;
            uint8_t cl_lens[19];
            memset(cl_lens, 0, sizeof(cl_lens));
            for (unsigned i = 0; i < hclen; ++i) {
                uint32_t v = 0;
                if (!png_bits_read(&b, 3, &v))
                    return false;
                cl_lens[cl_order[i]] = (uint8_t)v;
            }
            PngHuff cl_h;
            if (!png_huff_build(&cl_h, cl_lens, 19))
                return false;
            uint8_t lens[286 + 30];
            unsigned total = hlit + hdist;
            unsigned idx = 0;
            while (idx < total) {
                unsigned sym = 0;
                if (!png_huff_decode(&b, &cl_h, &sym))
                    return false;
                if (sym < 16u) {
                    lens[idx++] = (uint8_t)sym;
                } else {
                    uint8_t val = 0;
                    unsigned rep = 0;
                    uint32_t extra = 0;
                    if (sym == 16u) {
                        if (idx == 0 || !png_bits_read(&b, 2, &extra))
                            return false;
                        val = lens[idx - 1];
                        rep = 3u + extra;
                    } else if (sym == 17u) {
                        if (!png_bits_read(&b, 3, &extra))
                            return false;
                        rep = 3u + extra;
                    } else if (sym == 18u) {
                        if (!png_bits_read(&b, 7, &extra))
                            return false;
                        rep = 11u + extra;
                    } else {
                        return false;
                    }
                    if (rep > total - idx)
                        return false;
                    while (rep--)
                        lens[idx++] = val;
                }
            }
            PngHuff lit_h, dist_h;
            if (!png_huff_build(&lit_h, lens, hlit) ||
                !png_huff_build(&dist_h, lens + hlit, hdist))
                return false;
            if (!png_inflate_codes(&b, &lit_h, &dist_h, out, out_expected, &out_pos))
                return false;
        } else {
            return false;
        }
    } while (!bfinal);
    return out_pos == out_expected;
}

static uint8_t png_paeth(uint8_t a, uint8_t b, uint8_t c)
{
    int p = (int)a + (int)b - (int)c;
    int pa = p - (int)a; if (pa < 0) pa = -pa;
    int pb = p - (int)b; if (pb < 0) pb = -pb;
    int pc = p - (int)c; if (pc < 0) pc = -pc;
    if (pa <= pb && pa <= pc)
        return a;
    if (pb <= pc)
        return b;
    return c;
}

static bool png_decode_file_rgba(const char *path, uint8_t **rgba_out, int *w_out, int *h_out)
{
    *rgba_out = NULL;
    *w_out = 0;
    *h_out = 0;
    if (!path || !*path)
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return false;
    }
    long fsz = ftell(fp);
    if (fsz < 33 || fsz > PNG_THUMB_MAX_FILE || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return false;
    }
    size_t file_len = (size_t)fsz;
    uint8_t *file_buf = malloc(file_len);
    if (!file_buf) {
        fclose(fp);
        return false;
    }
    bool read_ok = fread(file_buf, 1, file_len, fp) == file_len;
    fclose(fp);
    if (!read_ok) {
        free(file_buf);
        return false;
    }

    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (memcmp(file_buf, sig, 8) != 0) {
        free(file_buf);
        return false;
    }

    uint32_t width = 0, height = 0;
    uint8_t bit_depth = 0, color_type = 0;
    bool have_ihdr = false, have_iend = false;
    uint8_t palette[256 * 3];
    unsigned palette_entries = 0;
    uint8_t trns[256];
    memset(trns, 255, sizeof(trns));
    uint8_t *idat = NULL;
    size_t idat_len = 0, idat_cap = 0;

    size_t pos = 8;
    while (pos + 12 <= file_len) {
        uint32_t clen = png_be32(file_buf + pos);
        const uint8_t *ctype = file_buf + pos + 4;
        pos += 8;
        if (clen > file_len - pos - 4u)
            goto fail;
        const uint8_t *cdata = file_buf + pos;
        pos += clen + 4u; /* payload + CRC */

        if (memcmp(ctype, "IHDR", 4) == 0) {
            if (have_ihdr || clen != 13u)
                goto fail;
            width = png_be32(cdata);
            height = png_be32(cdata + 4);
            bit_depth = cdata[8];
            color_type = cdata[9];
            uint8_t comp = cdata[10], filt = cdata[11], interlace = cdata[12];
            if (width == 0 || height == 0 || width > PNG_THUMB_MAX_DIM || height > PNG_THUMB_MAX_DIM ||
                width > PNG_THUMB_MAX_PIXELS / height || bit_depth != 8u ||
                (color_type != 0u && color_type != 2u && color_type != 3u &&
                 color_type != 4u && color_type != 6u) ||
                comp != 0u || filt != 0u || interlace != 0u)
                goto fail;
            have_ihdr = true;
        } else if (memcmp(ctype, "PLTE", 4) == 0) {
            if (!have_ihdr || clen == 0 || (clen % 3u) != 0 || clen > sizeof(palette))
                goto fail;
            memcpy(palette, cdata, clen);
            palette_entries = clen / 3u;
        } else if (memcmp(ctype, "tRNS", 4) == 0) {
            if (color_type == 3u && clen <= sizeof(trns))
                memcpy(trns, cdata, clen);
        } else if (memcmp(ctype, "IDAT", 4) == 0) {
            if (!have_ihdr)
                goto fail;
            if (clen > PNG_THUMB_MAX_FILE - idat_len)
                goto fail;
            if (clen > 0) {
                if (idat_len + clen > idat_cap) {
                    size_t next_cap = idat_cap ? idat_cap * 2u : 4096u;
                    while (next_cap < idat_len + clen)
                        next_cap *= 2u;
                    if (next_cap > PNG_THUMB_MAX_FILE)
                        next_cap = PNG_THUMB_MAX_FILE;
                    uint8_t *grown = realloc(idat, next_cap);
                    if (!grown)
                        goto fail;
                    idat = grown;
                    idat_cap = next_cap;
                }
                memcpy(idat + idat_len, cdata, clen);
                idat_len += clen;
            }
        } else if (memcmp(ctype, "IEND", 4) == 0) {
            have_iend = true;
            break;
        }
    }

    if (!have_ihdr || !have_iend || idat_len == 0 || (color_type == 3u && palette_entries == 0))
        goto fail;

    unsigned bpp = color_type == 6u ? 4u : color_type == 2u ? 3u : color_type == 4u ? 2u : 1u;
    size_t row_bytes = (size_t)width * bpp;
    size_t stride = row_bytes + 1u;
    size_t raw_size = (size_t)height * stride;
    uint8_t *raw = malloc(raw_size);
    if (!raw)
        goto fail;
    if (!png_zlib_inflate(idat, idat_len, raw, raw_size)) {
        free(raw);
        goto fail;
    }

    for (uint32_t y = 0; y < height; ++y) {
        uint8_t *scan = raw + (size_t)y * stride;
        uint8_t filt = scan[0];
        uint8_t *cur = scan + 1;
        const uint8_t *prev = y > 0 ? (raw + (size_t)(y - 1u) * stride + 1) : NULL;
        if (filt == 0u) {
            /* None */
        } else if (filt == 1u) {
            for (size_t x = bpp; x < row_bytes; ++x)
                cur[x] = (uint8_t)(cur[x] + cur[x - bpp]);
        } else if (filt == 2u) {
            if (prev) {
                for (size_t x = 0; x < row_bytes; ++x)
                    cur[x] = (uint8_t)(cur[x] + prev[x]);
            }
        } else if (filt == 3u) {
            for (size_t x = 0; x < row_bytes; ++x) {
                unsigned a = x >= bpp ? cur[x - bpp] : 0u;
                unsigned b = prev ? prev[x] : 0u;
                cur[x] = (uint8_t)(cur[x] + ((a + b) >> 1));
            }
        } else if (filt == 4u) {
            for (size_t x = 0; x < row_bytes; ++x) {
                uint8_t a = x >= bpp ? cur[x - bpp] : 0u;
                uint8_t b = prev ? prev[x] : 0u;
                uint8_t c = (prev && x >= bpp) ? prev[x - bpp] : 0u;
                cur[x] = (uint8_t)(cur[x] + png_paeth(a, b, c));
            }
        } else {
            free(raw);
            goto fail;
        }
    }

    uint8_t *rgba = malloc((size_t)width * (size_t)height * 4u);
    if (!rgba) {
        free(raw);
        goto fail;
    }
    const unsigned bg_r = 0x0du, bg_g = 0x14u, bg_b = 0x22u;
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t *src_row = raw + (size_t)y * stride + 1;
        uint8_t *dst_row = rgba + (size_t)y * (size_t)width * 4u;
        for (uint32_t x = 0; x < width; ++x) {
            unsigned r = 0, g = 0, bl = 0, a = 255;
            if (color_type == 2u) {
                r = src_row[x * 3u + 0u];
                g = src_row[x * 3u + 1u];
                bl = src_row[x * 3u + 2u];
            } else if (color_type == 6u) {
                r = src_row[x * 4u + 0u];
                g = src_row[x * 4u + 1u];
                bl = src_row[x * 4u + 2u];
                a = src_row[x * 4u + 3u];
            } else if (color_type == 0u) {
                r = g = bl = src_row[x];
            } else if (color_type == 4u) {
                r = g = bl = src_row[x * 2u + 0u];
                a = src_row[x * 2u + 1u];
            } else if (color_type == 3u) {
                unsigned pi = src_row[x];
                if (pi < palette_entries) {
                    r = palette[pi * 3u + 0u];
                    g = palette[pi * 3u + 1u];
                    bl = palette[pi * 3u + 2u];
                    a = trns[pi];
                }
            }
            if (a < 255u) {
                r = (r * a + bg_r * (255u - a)) / 255u;
                g = (g * a + bg_g * (255u - a)) / 255u;
                bl = (bl * a + bg_b * (255u - a)) / 255u;
            }
            dst_row[x * 4u + 0u] = (uint8_t)r;
            dst_row[x * 4u + 1u] = (uint8_t)g;
            dst_row[x * 4u + 2u] = (uint8_t)bl;
            dst_row[x * 4u + 3u] = 255u;
        }
    }

    free(raw);
    free(idat);
    free(file_buf);
    *rgba_out = rgba;
    *w_out = (int)width;
    *h_out = (int)height;
    return true;

fail:
    free(idat);
    free(file_buf);
    return false;
}

static void ensure_quicksave_thumb(const SwitchMenuQuickSaveSlot *slot)
{
    if (!slot || !slot->exists || !slot->thumb_path[0]) {
        if (qs_thumb_cache.rgba)
            invalidate_thumb_cache();
        else {
            qs_thumb_cache.slot = slot ? slot->slot : 0;
            qs_thumb_cache.path[0] = '\0';
            qs_thumb_cache.loaded = false;
            qs_thumb_cache.attempted = true;
        }
        return;
    }
    if (qs_thumb_cache.attempted && qs_thumb_cache.slot == slot->slot &&
        strcmp(qs_thumb_cache.path, slot->thumb_path) == 0)
        return;

    invalidate_thumb_cache();
    qs_thumb_cache.slot = slot->slot;
    snprintf(qs_thumb_cache.path, sizeof(qs_thumb_cache.path), "%s", slot->thumb_path);
    qs_thumb_cache.attempted = true;
    qs_thumb_cache.loaded = png_decode_file_rgba(slot->thumb_path,
                                                 &qs_thumb_cache.rgba,
                                                 &qs_thumb_cache.w,
                                                 &qs_thumb_cache.h);
}

static void blit_rgba_letterbox(SDL_Surface *panel, const uint8_t *rgba, int sw, int sh,
                                int bx, int by, int bw, int bh)
{
    if (!panel || !panel->pixels || !rgba || sw <= 0 || sh <= 0 || bw <= 0 || bh <= 0)
        return;
    int dw = bw;
    int dh = (int)((long long)bw * sh / sw);
    if (dh > bh) {
        dh = bh;
        dw = (int)((long long)bh * sw / sh);
    }
    if (dw <= 0 || dh <= 0)
        return;
    int dx0 = bx + (bw - dw) / 2;
    int dy0 = by + (bh - dh) / 2;
    for (int y = 0; y < dh; ++y) {
        int py = dy0 + y;
        if (py < 0 || py >= panel->h)
            continue;
        int sy = (int)((long long)y * sh / dh);
        if (sy >= sh) sy = sh - 1;
        Uint8 *dst = (Uint8 *)panel->pixels + py * panel->pitch;
        const uint8_t *src_row = rgba + (size_t)sy * (size_t)sw * 4u;
        for (int x = 0; x < dw; ++x) {
            int px = dx0 + x;
            if (px < 0 || px >= panel->w)
                continue;
            int sx = (int)((long long)x * sw / dw);
            if (sx >= sw) sx = sw - 1;
            const uint8_t *sp = src_row + (size_t)sx * 4u;
            dst[px * 4 + 0] = sp[0];
            dst[px * 4 + 1] = sp[1];
            dst[px * 4 + 2] = sp[2];
            dst[px * 4 + 3] = 255;
        }
    }
}

static void dim_surface(SDL_Surface *panel)
{
    if (!panel || !panel->pixels)
        return;
    for (int y = 0; y < panel->h; ++y) {
        Uint8 *row = (Uint8 *)panel->pixels + y * panel->pitch;
        for (int x = 0; x < panel->w; ++x) {
            row[x * 4 + 0] = (Uint8)(row[x * 4 + 0] / 3);
            row[x * 4 + 1] = (Uint8)(row[x * 4 + 1] / 3);
            row[x * 4 + 2] = (Uint8)(row[x * 4 + 2] / 3);
        }
    }
}

typedef struct {
    uint32_t ch;
    int size;
    int advance_x;
    int bitmap_left;
    int bitmap_top;
    unsigned width;
    unsigned rows;
    unsigned char *bitmap;
    size_t cap;
    bool valid;
} MenuCachedGlyph;

typedef struct {
    FT_Library library;
    FT_Face face;
    FT_Face fallbacks[MENU_MAX_FALLBACK_FACES];
    int fallback_pixel_sizes[MENU_MAX_FALLBACK_FACES];
    size_t nr_fallbacks;
    int ascii_face_idx;
    char font_key[256];
    int pixel_size;
    SDL_Surface *panel;
    SDL_Surface *bg_cache;
    Uint32 bg_accent;
    MenuCachedGlyph *glyphs;
#ifndef ALICEHUB_LINUX
    bool shared_open;
#endif
    bool atexit_registered;
} MenuRenderCache;

static MenuRenderCache menu_cache = { .ascii_face_idx = -1 };

#ifdef SDL_MAJOR_VERSION
static bool menu_session_active;
static SDL_Renderer *cached_sdl_renderer;
static SDL_Texture *cached_sdl_texture;
static int cached_sdl_w;
static int cached_sdl_h;
static Uint32 cached_sdl_format;

static void reset_sdl_texture(void)
{
    if (cached_sdl_texture) {
        SDL_DestroyTexture(cached_sdl_texture);
        cached_sdl_texture = NULL;
    }
    cached_sdl_renderer = NULL;
    cached_sdl_w = 0;
    cached_sdl_h = 0;
    cached_sdl_format = 0;
}
#endif

static void clear_menu_glyph_cache(void)
{
    if (!menu_cache.glyphs)
        return;
    for (size_t i = 0; i < MENU_GLYPH_CACHE_SIZE; ++i)
        menu_cache.glyphs[i].valid = false;
}

static void clear_fallback_faces(void)
{
    for (size_t i = 0; i < menu_cache.nr_fallbacks; ++i) {
        if (menu_cache.fallbacks[i]) {
            FT_Done_Face(menu_cache.fallbacks[i]);
            menu_cache.fallbacks[i] = NULL;
        }
        menu_cache.fallback_pixel_sizes[i] = 0;
    }
    menu_cache.nr_fallbacks = 0;
    menu_cache.ascii_face_idx = -1;
}

static int add_fallback_face(FT_Face fb)
{
    if (!fb)
        return -1;
    if (fb == menu_cache.face)
        return -1;
    for (size_t i = 0; i < menu_cache.nr_fallbacks; ++i) {
        if (menu_cache.fallbacks[i] == fb)
            return (int)i;
    }
    if (menu_cache.nr_fallbacks >= MENU_MAX_FALLBACK_FACES) {
        FT_Done_Face(fb);
        return -1;
    }
    int idx = (int)menu_cache.nr_fallbacks;
    menu_cache.fallbacks[menu_cache.nr_fallbacks] = fb;
    menu_cache.fallback_pixel_sizes[menu_cache.nr_fallbacks] = 0;
    menu_cache.nr_fallbacks++;
    return idx;
}

static void cleanup_menu_cache(void)
{
    invalidate_thumb_cache();
#ifdef SDL_MAJOR_VERSION
    cached_sdl_texture = NULL;
    cached_sdl_renderer = NULL;
    cached_sdl_w = 0;
    cached_sdl_h = 0;
    cached_sdl_format = 0;
#endif
    if (menu_cache.glyphs) {
        for (size_t i = 0; i < MENU_GLYPH_CACHE_SIZE; ++i)
            free(menu_cache.glyphs[i].bitmap);
        free(menu_cache.glyphs);
        menu_cache.glyphs = NULL;
    }
    if (menu_cache.panel) {
        SDL_FreeSurface(menu_cache.panel);
        menu_cache.panel = NULL;
    }
    if (menu_cache.bg_cache) {
        SDL_FreeSurface(menu_cache.bg_cache);
        menu_cache.bg_cache = NULL;
    }
    menu_cache.bg_accent = 0;
    clear_fallback_faces();
    if (menu_cache.face) {
        FT_Done_Face(menu_cache.face);
        menu_cache.face = NULL;
    }
    if (menu_cache.library) {
        FT_Done_FreeType(menu_cache.library);
        menu_cache.library = NULL;
    }
    menu_cache.font_key[0] = '\0';
    menu_cache.pixel_size = 0;
#ifndef ALICEHUB_LINUX
    if (menu_cache.shared_open) {
        plExit();
        menu_cache.shared_open = false;
    }
#endif
}

static void rm_ambient_bg(SDL_Surface *panel, Uint32 accent)
{
    if (!panel || !panel->pixels)
        return;
    Uint32 fmt = panel->format ? panel->format->format : SDL_PIXELFORMAT_RGBA32;
    if (!menu_cache.bg_cache || menu_cache.bg_cache->w != panel->w ||
        menu_cache.bg_cache->h != panel->h || menu_cache.bg_accent != accent) {
        if (!menu_cache.atexit_registered) {
            atexit(cleanup_menu_cache);
            menu_cache.atexit_registered = true;
        }
        if (menu_cache.bg_cache) {
            SDL_FreeSurface(menu_cache.bg_cache);
            menu_cache.bg_cache = NULL;
        }
        menu_cache.bg_cache = SDL_CreateRGBSurfaceWithFormat(0, panel->w, panel->h, 32, fmt);
        if (menu_cache.bg_cache && menu_cache.bg_cache->pixels) {
            rm_ambient_bg_fill(menu_cache.bg_cache, accent);
            menu_cache.bg_accent = accent;
        }
    }
    if (menu_cache.bg_cache && menu_cache.bg_cache->pixels) {
        if (panel->pitch == menu_cache.bg_cache->pitch && panel->pitch > 0) {
            memcpy(panel->pixels, menu_cache.bg_cache->pixels,
                   (size_t)panel->h * (size_t)panel->pitch);
        } else {
            size_t row_bytes = (size_t)panel->w * 4u;
            for (int y = 0; y < panel->h; ++y) {
                memcpy((Uint8 *)panel->pixels + (ptrdiff_t)y * panel->pitch,
                       (const Uint8 *)menu_cache.bg_cache->pixels +
                           (ptrdiff_t)y * menu_cache.bg_cache->pitch,
                       row_bytes);
            }
        }
        return;
    }
    rm_ambient_bg_fill(panel, accent);
}

static bool ensure_menu_font(const char *requested_font)
{
    const char *key = requested_font ? requested_font : "";
    bool prefer_jp = (switch_menu_current_lang() == SWITCH_MENU_LANG_JA);
    char cache_key[256];
    snprintf(cache_key, sizeof(cache_key), "%.250s#%d", key, prefer_jp ? 1 : 0);
    if (menu_cache.library && menu_cache.face && !strcmp(menu_cache.font_key, cache_key))
        return true;

    if (!menu_cache.atexit_registered) {
        atexit(cleanup_menu_cache);
        menu_cache.atexit_registered = true;
    }
    clear_fallback_faces();
    if (menu_cache.face) {
        FT_Done_Face(menu_cache.face);
        menu_cache.face = NULL;
    }
    clear_menu_glyph_cache();
    menu_cache.pixel_size = 0;
    menu_cache.font_key[0] = '\0';

    if (!menu_cache.library && FT_Init_FreeType(&menu_cache.library))
        return false;

    FT_Face face = NULL;
#ifdef ALICEHUB_LINUX
    char font_path[HUB_PATH_SIZE];
    char primary_path[HUB_PATH_SIZE] = "";

    /* Tier 1: Unified system/user CJK sans-serif (SC or JP proportional Regular sub-face). */
    bool has_unified_sys = ui_font_open_system_cjk(menu_cache.library, prefer_jp, &face);

    /* Tier 2: When no unified system CJK sans exists, prefer unified bundled CJK (HanaMinA)
     * BEFORE Japanese-only Gothic (VL-Gothic / MTLc3m) so UI strings never mix bold Gothic
     * with thin MingTi. */
    if (!face) {
        static const char *const env_cjk[] = {
            "XSYSTEM4_FONT_FALLBACK",
            "XSYSTEM35_FONT_FALLBACK",
        };
        for (size_t i = 0; !face && i < SDL_arraysize(env_cjk); ++i) {
            const char *ev = getenv(env_cjk[i]);
            if (ev && *ev) {
                size_t elen = strlen(ev);
                if ((elen < 3 || strcmp(ev + elen - 3, ".gz") != 0) &&
                    ui_font_open_face(menu_cache.library, ev, prefer_jp, &face))
                    snprintf(primary_path, sizeof(primary_path), "%s", ev);
            }
        }
    }
    if (!face && hub_asset_path(font_path, "fonts/HanaMinA.ttf") &&
        ui_font_open_face(menu_cache.library, font_path, prefer_jp, &face)) {
        snprintf(primary_path, sizeof(primary_path), "%s", font_path);
    }
    if (!face && requested_font) {
        if (hub_asset_path(font_path, requested_font) &&
            ui_font_open_face(menu_cache.library, font_path, prefer_jp, &face))
            snprintf(primary_path, sizeof(primary_path), "%s", font_path);
        else if (ui_font_open_face(menu_cache.library, requested_font, prefer_jp, &face))
            snprintf(primary_path, sizeof(primary_path), "%s", requested_font);
    }
    if (!face && hub_asset_path(font_path, "fonts/VL-Gothic-Regular.ttf") &&
        ui_font_open_face(menu_cache.library, font_path, prefer_jp, &face)) {
        snprintf(primary_path, sizeof(primary_path), "%s", font_path);
    }
    if (!face && hub_asset_path(font_path, "fonts/MTLc3m.ttf") &&
        ui_font_open_face(menu_cache.library, font_path, prefer_jp, &face)) {
        snprintf(primary_path, sizeof(primary_path), "%s", font_path);
    }
#ifndef ALICEHUB_VITA
    if (!face) {
        static const char *const latin_fallbacks[] = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        };
        for (size_t i = 0; !face && i < SDL_arraysize(latin_fallbacks); ++i) {
            if (ui_font_open_face(menu_cache.library, latin_fallbacks[i], prefer_jp, &face))
                snprintf(primary_path, sizeof(primary_path), "%s", latin_fallbacks[i]);
        }
    }
#endif
    if (!face)
        return false;
    menu_cache.face = face;
    snprintf(menu_cache.font_key, sizeof(menu_cache.font_key), "%s", cache_key);

    /* Secondary fallbacks for rare extended CJK / Western symbols not in primary. */
    {
        static const char *const env_cjk[] = {
            "XSYSTEM4_FONT_FALLBACK",
            "XSYSTEM35_FONT_FALLBACK",
        };
        for (size_t i = 0; i < SDL_arraysize(env_cjk) && menu_cache.nr_fallbacks < MENU_MAX_FALLBACK_FACES; ++i) {
            const char *ev = getenv(env_cjk[i]);
            if (ev && *ev && strcmp(ev, primary_path) != 0) {
                size_t elen = strlen(ev);
                if (elen < 3 || strcmp(ev + elen - 3, ".gz") != 0) {
                    FT_Face fb = NULL;
                    if (ui_font_open_face(menu_cache.library, ev, prefer_jp, &fb))
                        (void)add_fallback_face(fb);
                }
            }
        }
        char fb_path[HUB_PATH_SIZE];
        static const char *const rel_fallbacks[] = {
            "fonts/HanaMinA.ttf",
            "fonts/VL-Gothic-Regular.ttf",
            "fonts/MTLc3m.ttf",
        };
        size_t rel_limit = has_unified_sys ? 1 : SDL_arraysize(rel_fallbacks);
        for (size_t i = 0; i < rel_limit && menu_cache.nr_fallbacks < MENU_MAX_FALLBACK_FACES; ++i) {
            if (hub_asset_path(fb_path, rel_fallbacks[i]) && strcmp(fb_path, primary_path) != 0) {
                FT_Face fb = NULL;
                if (ui_font_open_face(menu_cache.library, fb_path, prefer_jp, &fb))
                    (void)add_fallback_face(fb);
            }
        }
#ifndef ALICEHUB_VITA
        static const char *const latin_fb[] = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        };
        for (size_t i = 0; i < SDL_arraysize(latin_fb) && menu_cache.nr_fallbacks < MENU_MAX_FALLBACK_FACES; ++i) {
            if (strcmp(latin_fb[i], primary_path) != 0) {
                FT_Face fb = NULL;
                if (ui_font_open_face(menu_cache.library, latin_fb[i], prefer_jp, &fb))
                    (void)add_fallback_face(fb);
            }
        }
#endif
    }
#else
    /* Tier 1: Prefer Nintendo Switch's unified OS shared sans-serif font family FIRST! */
    if (!menu_cache.shared_open && R_SUCCEEDED(plInitialize(PlServiceType_User)))
        menu_cache.shared_open = true;
    if (menu_cache.shared_open) {
        int shared_order[PlSharedFontType_Total];
        ui_font_switch_shared_order(prefer_jp, false, shared_order);
        for (int i = 0; i < PlSharedFontType_Total; ++i) {
            PlFontData font;
            FT_Face sh = NULL;
            if (R_SUCCEEDED(plGetSharedFontByType(&font, shared_order[i])) &&
                FT_New_Memory_Face(menu_cache.library, font.address, font.size, 0, &sh) == 0 && sh) {
                if (!menu_cache.face) {
                    menu_cache.face = sh;
                    face = sh;
                } else {
                    int fb_idx = add_fallback_face(sh);
#if defined(__SWITCH__) || defined(SDL_MAJOR_VERSION)
                    if (!prefer_jp && shared_order[i] == PlSharedFontType_Standard && fb_idx >= 0)
                        menu_cache.ascii_face_idx = fb_idx;
#else
                    (void)fb_idx;
#endif
                }
            }
        }
    }

    /* Tier 2: When Switch shared fonts are unavailable, prefer unified CJK (HanaMinA) BEFORE
     * Japanese-only Gothic (VL-Gothic / MTLc3m) to avoid mixed bold/thin weights. */
    bool loaded_hana_primary = false;
    if (!face) {
        static const char *const unified_bundled[] = {
            "sdmc:/switch/alicehub/assets/fonts/HanaMinA.ttf",
            "romfs:/fonts/HanaMinA.ttf",
        };
        for (size_t i = 0; !face && i < SDL_arraysize(unified_bundled); ++i) {
            if (FT_New_Face(menu_cache.library, unified_bundled[i], 0, &face) == 0 && face)
                loaded_hana_primary = true;
        }
    }
    if (!face && requested_font)
        FT_New_Face(menu_cache.library, requested_font, 0, &face);
    if (!face && requested_font && !strncmp(requested_font, "romfs:/fonts/", 13)) {
        char sd_font[256];
        int n = snprintf(sd_font, sizeof(sd_font),
                         "sdmc:/switch/alicehub/assets/fonts/%s", requested_font + 13);
        if (n > 0 && (size_t)n < sizeof(sd_font))
            FT_New_Face(menu_cache.library, sd_font, 0, &face);
    }
    if (!face) {
        static const char *const last_resort[] = {
            "sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf",
            "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
            "romfs:/fonts/mincho.ttf",
        };
        for (size_t i = 0; !face && i < SDL_arraysize(last_resort); ++i)
            FT_New_Face(menu_cache.library, last_resort[i], 0, &face);
    }
    if (!face)
        return false;
    menu_cache.face = face;
    snprintf(menu_cache.font_key, sizeof(menu_cache.font_key), "%s", cache_key);

    if (!loaded_hana_primary && menu_cache.nr_fallbacks < MENU_MAX_FALLBACK_FACES) {
        FT_Face fb = NULL;
        if (FT_New_Face(menu_cache.library, "sdmc:/switch/alicehub/assets/fonts/HanaMinA.ttf", 0, &fb) == 0 && fb)
            (void)add_fallback_face(fb);
    }
#endif

    if (!menu_cache.glyphs)
        menu_cache.glyphs = calloc(MENU_GLYPH_CACHE_SIZE, sizeof(*menu_cache.glyphs));
    return true;
}

static uint32_t next_utf8(const char **strp)
{
    const unsigned char *s = (const unsigned char *)*strp;
    unsigned char c0 = s[0];
    if (c0 < 0x80) {
        *strp += 1;
        return c0;
    }
    if ((c0 & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(c0 & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        if (cp >= 0x80) {
            *strp += 2;
            return cp;
        }
    } else if ((c0 & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(c0 & 0x0F) << 12) |
                      ((uint32_t)(s[1] & 0x3F) << 6) |
                      (uint32_t)(s[2] & 0x3F);
        if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) {
            *strp += 3;
            return cp;
        }
    } else if ((c0 & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 &&
               (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(c0 & 0x07) << 18) |
                      ((uint32_t)(s[1] & 0x3F) << 12) |
                      ((uint32_t)(s[2] & 0x3F) << 6) |
                      (uint32_t)(s[3] & 0x3F);
        if (cp >= 0x10000 && cp <= 0x10FFFF) {
            *strp += 4;
            return cp;
        }
    }
    *strp += 1;
    return 0xFFFDu;
}

static FT_Face select_glyph_face(FT_Face primary, uint32_t ch, int **px_slot_out)
{
    *px_slot_out = &menu_cache.pixel_size;
#ifdef FREETYPE_MAJOR
    if (ch < 0x80u && menu_cache.ascii_face_idx >= 0 &&
        (size_t)menu_cache.ascii_face_idx < menu_cache.nr_fallbacks) {
        FT_Face af = menu_cache.fallbacks[menu_cache.ascii_face_idx];
        if (af && FT_Get_Char_Index(af, ch) != 0) {
            *px_slot_out = &menu_cache.fallback_pixel_sizes[menu_cache.ascii_face_idx];
            return af;
        }
    }
    if (FT_Get_Char_Index(primary, ch) == 0) {
        for (size_t i = 0; i < menu_cache.nr_fallbacks; ++i) {
            if (menu_cache.fallbacks[i] && FT_Get_Char_Index(menu_cache.fallbacks[i], ch) != 0) {
                *px_slot_out = &menu_cache.fallback_pixel_sizes[i];
                return menu_cache.fallbacks[i];
            }
        }
    }
#else
    (void)ch;
#endif
    return primary;
}

#ifdef FT_LOAD_NO_BITMAP
#define MENU_FT_LOAD_FLAGS (FT_LOAD_RENDER | FT_LOAD_NO_BITMAP)
#else
#define MENU_FT_LOAD_FLAGS FT_LOAD_RENDER
#endif

static const MenuCachedGlyph *menu_glyph_cached(FT_Face face, uint32_t ch, int size)
{
    if (!menu_cache.glyphs)
        return NULL;
    size_t idx = (((size_t)ch * 2654435761u) ^ ((size_t)size * 40503u)) & (MENU_GLYPH_CACHE_SIZE - 1);
    MenuCachedGlyph *e = &menu_cache.glyphs[idx];
    if (e->valid && e->ch == ch && e->size == size)
        return e;
    int *px_slot = NULL;
    FT_Face use_face = select_glyph_face(face, ch, &px_slot);
    if (*px_slot != size) {
        FT_Set_Pixel_Sizes(use_face, 0, (unsigned)size);
        *px_slot = size;
    }
    if (FT_Load_Char(use_face, ch, MENU_FT_LOAD_FLAGS))
        return NULL;
    FT_GlyphSlot glyph = use_face->glyph;
    FT_Bitmap *bmp = &glyph->bitmap;
    unsigned w = 0, h = 0;
    bool is_mono = false;
    if (bmp->buffer && bmp->pitch > 0 && bmp->width > 0 && bmp->rows > 0) {
#ifdef FT_LOAD_NO_BITMAP
        if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY && bmp->pitch >= (int)bmp->width) {
            w = bmp->width;
            h = bmp->rows;
        } else if (bmp->pixel_mode == FT_PIXEL_MODE_MONO &&
                   bmp->pitch >= (int)((bmp->width + 7u) / 8u)) {
            w = bmp->width;
            h = bmp->rows;
            is_mono = true;
        }
#else
        if (bmp->pitch >= (int)bmp->width) {
            w = bmp->width;
            h = bmp->rows;
        }
#endif
    }
    size_t need = (size_t)w * (size_t)h;
    if (need > e->cap) {
        unsigned char *buf = realloc(e->bitmap, need);
        if (!buf) {
            e->valid = false;
            return NULL;
        }
        e->bitmap = buf;
        e->cap = need;
    }
    if (is_mono) {
        for (unsigned r = 0; r < h; ++r) {
            const unsigned char *src_row = bmp->buffer + (ptrdiff_t)r * bmp->pitch;
            unsigned char *dst_row = e->bitmap + (size_t)r * w;
            for (unsigned c = 0; c < w; ++c)
                dst_row[c] = (src_row[c >> 3] & (0x80u >> (c & 7u))) ? 255u : 0u;
        }
    } else {
        for (unsigned r = 0; r < h; ++r)
            memcpy(e->bitmap + (size_t)r * w, bmp->buffer + (ptrdiff_t)r * bmp->pitch, w);
    }
    e->ch = ch;
    e->size = size;
    e->advance_x = glyph->advance.x >> 6;
    e->bitmap_left = glyph->bitmap_left;
    e->bitmap_top = glyph->bitmap_top;
    e->width = w;
    e->rows = h;
    e->valid = true;
    return e;
}

static int glyph_advance(FT_Face face, uint32_t ch, int size)
{
    const MenuCachedGlyph *cached = menu_glyph_cached(face, ch, size);
    if (cached)
        return cached->advance_x > 0 ? cached->advance_x : (ch >= 0x80 ? size : size / 2);
    return ch >= 0x80 ? size : (size / 2 > 0 ? size / 2 : 1);
}

static void draw_glyph(SDL_Surface *panel, const MenuCachedGlyph *cached, int x, int y,
                       int limit, Uint32 rgb)
{
    for (unsigned j = 0; j < cached->rows; ++j) {
        int py = y - cached->bitmap_top + (int)j;
        if (py < 0 || py >= panel->h)
            continue;
        Uint8 *pixels = (Uint8 *)panel->pixels + py * panel->pitch;
        const unsigned char *row = cached->bitmap + (size_t)j * cached->width;
        for (unsigned i = 0; i < cached->width; ++i) {
            int px = x + cached->bitmap_left + (int)i;
            if (px < 0 || px >= limit)
                continue;
            unsigned a = row[i];
            if (!a)
                continue;
            for (unsigned k = 0; k < 3; ++k) {
                Uint8 *p = &pixels[px * 4 + k];
                unsigned color = (rgb >> (16 - 8 * k)) & 255;
                *p = (*p * (255 - a) + color * a) / 255;
            }
        }
    }
}

static void text(SDL_Surface *panel, FT_Face face, int x, int y, int limit, int size,
                 Uint32 rgb, const char *str)
{
    if (!str || !*str)
        return;
    while (*str && x < limit) {
        uint32_t ch = next_utf8(&str);
        const MenuCachedGlyph *cached = menu_glyph_cached(face, ch, size);
        if (cached) {
            draw_glyph(panel, cached, x, y, limit, rgb);
            x += cached->advance_x;
            continue;
        }
        if (menu_cache.glyphs)
            continue;
        int *px_slot = NULL;
        FT_Face use_face = select_glyph_face(face, ch, &px_slot);
        if (*px_slot != size) {
            FT_Set_Pixel_Sizes(use_face, 0, (unsigned)size);
            *px_slot = size;
        }
        if (FT_Load_Char(use_face, ch, MENU_FT_LOAD_FLAGS))
            continue;
        FT_GlyphSlot glyph = use_face->glyph;
        FT_Bitmap *bmp = &glyph->bitmap;
        bool is_gray = false, is_mono = false;
        if (bmp->buffer && bmp->pitch > 0 && bmp->width > 0 && bmp->rows > 0) {
#ifdef FT_LOAD_NO_BITMAP
            if (bmp->pixel_mode == FT_PIXEL_MODE_GRAY && bmp->pitch >= (int)bmp->width)
                is_gray = true;
            else if (bmp->pixel_mode == FT_PIXEL_MODE_MONO &&
                     bmp->pitch >= (int)((bmp->width + 7u) / 8u))
                is_mono = true;
#else
            if (bmp->pitch >= (int)bmp->width)
                is_gray = true;
#endif
        }
        if (is_gray || is_mono) {
            for (unsigned j = 0; j < bmp->rows; ++j) {
                int py = y - glyph->bitmap_top + (int)j;
                if (py < 0 || py >= panel->h)
                    continue;
                Uint8 *pixels = (Uint8 *)panel->pixels + py * panel->pitch;
                const unsigned char *src_row = bmp->buffer + (ptrdiff_t)j * bmp->pitch;
                for (unsigned i = 0; i < bmp->width; ++i) {
                    int px = x + glyph->bitmap_left + (int)i;
                    if (px < 0 || px >= limit)
                        continue;
                    unsigned a = is_mono
                        ? ((src_row[i >> 3] & (0x80u >> (i & 7u))) ? 255u : 0u)
                        : (unsigned)src_row[i];
                    if (!a)
                        continue;
                    for (unsigned k = 0; k < 3; ++k) {
                        Uint8 *p = &pixels[px * 4 + k];
                        unsigned color = (rgb >> (16 - 8 * k)) & 255;
                        *p = (*p * (255 - a) + color * a) / 255;
                    }
                }
            }
        }
        x += glyph->advance.x >> 6;
    }
}

static int measure_text_width(FT_Face face, int size, const char *str)
{
    if (!str || !*str)
        return 0;
    int width = 0;
    while (*str) {
        uint32_t ch = next_utf8(&str);
        if (ch == '\r' || ch == '\n')
            break;
        width += glyph_advance(face, ch, size);
    }
    return width;
}

static void text_centered(SDL_Surface *panel, FT_Face face, int rx, int ry, int rw, int rh,
                          int size, Uint32 rgb, const char *str)
{
    int w = measure_text_width(face, size, str);
    int tx = rx + (rw - w) / 2;
    if (tx < rx + 8)
        tx = rx + 8;
    int ty = ry + (rh + size) / 2 - 2;
    text(panel, face, tx, ty, rx + rw - 8, size, rgb, str);
}

static void text_wrapped(SDL_Surface *panel, FT_Face face, int x, int y, int max_w,
                         int line_h, int max_lines, int size, Uint32 rgb, const char *str)
{
    if (!str || !*str || max_lines <= 0 || max_w <= 0)
        return;
    int line = 0;
    int cx = x;
    int cy = y;
    int limit = x + max_w;
    while (*str && line < max_lines) {
        if (*str == '\r') {
            str++;
            if (*str == '\n')
                str++;
            cx = x;
            cy += line_h;
            line++;
            continue;
        }
        if (*str == '\n') {
            str++;
            cx = x;
            cy += line_h;
            line++;
            continue;
        }
        uint32_t ch = next_utf8(&str);
        const MenuCachedGlyph *cached = menu_glyph_cached(face, ch, size);
        int adv = cached
            ? (cached->advance_x > 0 ? cached->advance_x : (ch >= 0x80 ? size : size / 2))
            : (ch >= 0x80 ? size : (size / 2 > 0 ? size / 2 : 1));
        if (cx > x && cx + adv > limit) {
            cx = x;
            cy += line_h;
            line++;
            if (line >= max_lines)
                break;
            if (ch == ' ')
                continue;
        }
        if (cached)
            draw_glyph(panel, cached, cx, cy, limit, rgb);
        cx += adv;
    }
}

#if defined(_MSC_VER) && !defined(__clang__)
static volatile LONG g_menu_session_lang = -1;
static volatile LONG g_menu_cached_sys_lang = -1;

static int menu_atomic_load(volatile LONG *p)
{
    return (int)InterlockedCompareExchange(p, 0, 0);
}

static void menu_atomic_store(volatile LONG *p, int v)
{
    InterlockedExchange(p, (LONG)v);
}
#else
static atomic_int g_menu_session_lang = -1;
static atomic_int g_menu_cached_sys_lang = -1;

static int menu_atomic_load(atomic_int *p)
{
    return atomic_load_explicit(p, memory_order_acquire);
}

static void menu_atomic_store(atomic_int *p, int v)
{
    atomic_store_explicit(p, v, memory_order_release);
}
#endif

int switch_menu_get_session_lang_override(void)
{
    return menu_atomic_load(&g_menu_session_lang);
}

int switch_menu_get_cached_sys_lang(void)
{
    return menu_atomic_load(&g_menu_cached_sys_lang);
}

static void sync_switch_system_language(void)
{
#ifdef __SWITCH__
    static bool probed;
    if (probed)
        return;
    probed = true;
    int lang = 0;
    if (R_SUCCEEDED(setInitialize())) {
        u64 code = 0;
        SetLanguage system;
        if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &system))) {
            if (system == SetLanguage_JA)
                lang = 1;
            else if (system == SetLanguage_ZHCN || system == SetLanguage_ZHTW ||
                     system == SetLanguage_ZHHANS || system == SetLanguage_ZHHANT)
                lang = 2;
        }
        setExit();
    }
    menu_atomic_store(&g_menu_cached_sys_lang, lang);
#elif defined(ALICEHUB_VITA)
    static bool probed;
    if (probed)
        return;
    probed = true;
    int lang = hub_system_language();
    menu_atomic_store(&g_menu_cached_sys_lang, lang);
#endif
}

static SwitchMenuLang begin_menu_lang_session(void)
{
    menu_atomic_store(&g_menu_session_lang, -1);
    SwitchMenuLang lang = switch_menu_current_lang();
    menu_atomic_store(&g_menu_session_lang, (int)lang);
    return lang;
}

static void end_menu_lang_session(void)
{
    menu_atomic_store(&g_menu_session_lang, -1);
}

static void clear_confirm(MenuPage *page)
{
    page->confirm_armed = false;
    page->confirm_action = 0;
}

static bool row_is_armed(const MenuPage *page, const SwitchMenuRow *rows, size_t count, size_t index)
{
    return page->confirm_armed && index < count && index == page->focus &&
           rows[index].action == page->confirm_action && rows[index].confirm;
}

enum { MENU_SECTION_COUNT = 8 };

typedef enum {
    MENU_SEC_QUICKSAVE = 0,
    MENU_SEC_RESTART = 1,
    MENU_SEC_MIXER = 2,
    MENU_SEC_DISPLAY = 3,
    MENU_SEC_MODIFIERS = 4,
    MENU_SEC_LIVE_EDIT = 5,
    MENU_SEC_AI_TRANSLATE = 6,
    MENU_SEC_CLOSE = 7,
} MenuSectionId;

static const char *const menu_section_keys[MENU_SECTION_COUNT] = {
    "quicksave", "restart", "mixer", "display",
    "modifiers", "live_edit", "ai_translate", "close",
};

static const char *menu_section_label(MenuSectionId id, SwitchMenuLang lang)
{
    switch (id) {
    case MENU_SEC_QUICKSAVE:
        return switch_menu_tr_lang(lang, "即时存档", "クイックセーブ", "Quick save");
    case MENU_SEC_RESTART:
        return switch_menu_tr_lang(lang, "重启游戏", "ゲームを再起動", "Restart game");
    case MENU_SEC_MIXER:
        return switch_menu_tr_lang(lang, "独立混音器", "オーディオミキサー", "Audio mixer");
    case MENU_SEC_DISPLAY:
        return switch_menu_tr_lang(lang, "显示与排版", "表示・組版", "Display & typography");
    case MENU_SEC_MODIFIERS:
        return switch_menu_tr_lang(lang, "实时修改器", "ライブチート", "Live modifiers");
    case MENU_SEC_LIVE_EDIT:
        return switch_menu_tr_lang(lang, "数值与角色编辑", "数値・キャラ編集", "Live value & char editor");
    case MENU_SEC_AI_TRANSLATE:
        return switch_menu_tr_lang(lang, "AI 实时翻译", "AI リアルタイム翻訳", "AI live translation");
    case MENU_SEC_CLOSE:
    default:
        return switch_menu_tr_lang(lang, "关闭游戏", "ゲームを終了", "Close game");
    }
}

static bool menu_order_path(char *out, size_t cap)
{
    char root_buf[512];
    const char *root = switch_menu_resolve_hub_root(root_buf, sizeof(root_buf));
    if (!root || !*root)
        return false;
    int n = snprintf(out, cap, "%s/runtime_menu_order.cfg", root);
    return n > 0 && (size_t)n < cap;
}

static bool menu_order_load(int order[MENU_SECTION_COUNT])
{
    for (int i = 0; i < MENU_SECTION_COUNT; ++i)
        order[i] = i;
    char path[600];
    if (!menu_order_path(path, sizeof(path)))
        return false;
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    char buf[512];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[len] = '\0';

    bool seen[MENU_SECTION_COUNT] = {false};
    int parsed[MENU_SECTION_COUNT];
    int count = 0;
    const char *p = buf;
    while (*p && count < MENU_SECTION_COUNT) {
        while (*p && (isspace((unsigned char)*p) || *p == ',' || *p == ';'))
            ++p;
        if (!*p)
            break;
        const char *start = p;
        while (*p && *p != ',' && *p != ';' && !isspace((unsigned char)*p))
            ++p;
        size_t tlen = (size_t)(p - start);
        for (int k = 0; k < MENU_SECTION_COUNT; ++k) {
            if (!seen[k] && strlen(menu_section_keys[k]) == tlen &&
                strncmp(start, menu_section_keys[k], tlen) == 0) {
                seen[k] = true;
                parsed[count++] = k;
                break;
            }
        }
    }
    if (count == 0)
        return false;
    for (int k = 0; k < MENU_SECTION_COUNT; ++k) {
        if (!seen[k])
            parsed[count++] = k;
    }
    memcpy(order, parsed, sizeof(parsed));
    return true;
}

static bool menu_order_save(const int order[MENU_SECTION_COUNT])
{
    char path[600], tmp[620];
    if (!menu_order_path(path, sizeof(path)))
        return false;
    int tn = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    if (tn < 0 || (size_t)tn >= sizeof(tmp))
        return false;
    FILE *fp = fopen(tmp, "wb");
    if (!fp)
        return false;
    bool ok = true;
    for (int i = 0; i < MENU_SECTION_COUNT; ++i) {
        int id = order[i];
        if (id < 0 || id >= MENU_SECTION_COUNT)
            continue;
        if (fprintf(fp, "%s%s", i ? "," : "", menu_section_keys[id]) < 0) {
            ok = false;
            break;
        }
    }
    if (ok && fputc('\n', fp) == EOF)
        ok = false;
    if (fclose(fp) != 0)
        ok = false;
    if (!ok) {
        remove(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        remove(path);
        if (rename(tmp, path) != 0) {
            remove(tmp);
            return false;
        }
    }
    return true;
}

static bool menu_order_reset(void)
{
    char path[600];
    if (!menu_order_path(path, sizeof(path)))
        return false;
    remove(path);
    return true;
}

static bool menu_env_nonempty(const char *name)
{
    const char *v = getenv(name);
    return v && *v;
}

static size_t build_rows(const SwitchMenu *menu, void *context, SwitchMenuPage kind,
                         SwitchMenuRow *rows, SwitchMenuLang lang)
{
    memset(rows, 0, SWITCH_MENU_ROWS * sizeof(*rows));
    if (kind == SWITCH_MENU_PAGE_MODIFIERS)
        return menu->options(context, true, rows);
    if (kind == SWITCH_MENU_PAGE_MENU_ORDER) {
        int order[MENU_SECTION_COUNT];
        (void)menu_order_load(order);
        size_t n = 0;
        for (int i = 0; i < MENU_SECTION_COUNT && n < SWITCH_MENU_ROWS - 1; ++i) {
            rows[n] = (SwitchMenuRow){
                .label = menu_section_label((MenuSectionId)order[i], lang),
                .action = MENU_ORDER_ITEM_BASE - i,
                .adjustable = true,
            };
            snprintf(rows[n].value, sizeof(rows[n].value), "#%d", i + 1);
            ++n;
        }
        rows[n] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "恢复默认菜单顺序", "メニュー順を初期化", "Reset default order"),
            .action = MENU_ORDER_RESET,
        };
        snprintf(rows[n].value, sizeof(rows[n].value), "%s", switch_menu_tr_lang(lang, "重置", "初期化", "Reset"));
        ++n;
        return n;
    }
    if (kind == SWITCH_MENU_PAGE_QUICKSAVE || kind == SWITCH_MENU_PAGE_AUDIO_MIXER ||
        kind == SWITCH_MENU_PAGE_TYPOGRAPHY || kind == SWITCH_MENU_PAGE_LIVE_EDIT ||
        kind == SWITCH_MENU_PAGE_AI_TRANSLATE)
        return menu->page_options ? menu->page_options(context, kind, rows) : 0;

    SwitchMenuRow probe[SWITCH_MENU_ROWS] = {0};
    bool has_quicksave = false;
    if (menu->quicksave_slots && menu->quicksave_action) {
        if (menu->quicksave_supported) {
            has_quicksave = menu->quicksave_supported(context);
        } else {
            SwitchMenuQuickSaveSlot qs_probe[SWITCH_MENU_QUICKSAVE_SLOTS];
            memset(qs_probe, 0, sizeof(qs_probe));
            has_quicksave = menu->quicksave_slots(context, qs_probe, NULL) > 0;
        }
    } else if (menu->page_options) {
        has_quicksave = menu->page_options(context, SWITCH_MENU_PAGE_QUICKSAVE, probe) > 0;
    }
    memset(probe, 0, sizeof(probe));
    bool has_audio_mixer = menu->page_options &&
        menu->page_options(context, SWITCH_MENU_PAGE_AUDIO_MIXER, probe) > 0;
    memset(probe, 0, sizeof(probe));
    bool has_modifiers = menu->options(context, true, probe) > 0;

    bool show_extended_pages = menu->page_options != NULL &&
        (has_modifiers || menu_env_nonempty("ALICEHUB_GAME_DIR") ||
         menu_env_nonempty("ALICEHUB_ROOT") || menu_env_nonempty("ALICEHUB_DATA_DIR"));
    bool has_typography = false;
    bool has_live_edit = false;
    bool has_ai_translate = false;
    if (show_extended_pages) {
        memset(probe, 0, sizeof(probe));
        has_typography = menu->page_options(context, SWITCH_MENU_PAGE_TYPOGRAPHY, probe) > 0;
        memset(probe, 0, sizeof(probe));
        has_live_edit = menu->page_options(context, SWITCH_MENU_PAGE_LIVE_EDIT, probe) > 0;
        memset(probe, 0, sizeof(probe));
        has_ai_translate = menu->page_options(context, SWITCH_MENU_PAGE_AI_TRANSLATE, probe) > 0;
    }
    bool has_order = show_extended_pages;
    size_t reserve = (size_t)has_quicksave + (size_t)has_audio_mixer + (size_t)has_modifiers +
                     (size_t)has_typography + (size_t)has_live_edit +
                     (size_t)has_ai_translate + (size_t)has_order;

    size_t n = 0;
    rows[n++] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "继续游戏", "ゲームに戻る", "Resume game"),
        .action = MENU_RESUME,
    };
#ifdef ALICEHUB_LINUX
    rows[n++] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "保存截图", "スクリーンショットを保存", "Save screenshot"),
        .action = MENU_CAPTURE,
    };
#else
    rows[n++] = (SwitchMenuRow){
        .label = switch_menu_tr_lang(lang, "保存截图到 SD 卡", "SD カードにスクショを保存", "Save screenshot to SD"),
        .action = MENU_CAPTURE,
    };
#endif
    SwitchMenuRow extra[SWITCH_MENU_ROWS] = {0};
    size_t count = menu->options(context, false, extra);
    const size_t available = SWITCH_MENU_ROWS - n - reserve;
    if (count > available)
        count = available;

    int order[MENU_SECTION_COUNT];
    bool has_custom_order = show_extended_pages && menu_order_load(order);

    if (!has_custom_order) {
        // Keep the adapter's exact original order (including PR #427 quick-save placement).
        size_t split = count, restart = count;
        if (has_quicksave) {
            for (size_t i = 0; i < count; ++i) {
                if (extra[i].role == SWITCH_MENU_ROW_SPEED)
                    split = i + 1;
                if (extra[i].role == SWITCH_MENU_ROW_RESTART)
                    restart = i;
            }
        }
        for (size_t i = 0; i < split; ++i)
            if (i != restart)
                rows[n++] = extra[i];
        if (has_quicksave && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "即时存档", "クイックセーブ", "Quick save"),
                .action = MENU_QUICKSAVE,
            };
        if (restart < count)
            rows[n++] = extra[restart];
        if (has_audio_mixer && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "独立混音器", "オーディオミキサー", "Audio mixer"),
                .action = MENU_AUDIO_MIXER,
            };
        for (size_t i = split; i < count; ++i)
            if (i != restart)
                rows[n++] = extra[i];
        if (has_typography && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "排版微调", "組版微調整", "Typography"),
                .action = MENU_TYPOGRAPHY,
            };
        if (has_modifiers && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "实时修改器", "ライブチート", "Live modifiers"),
                .action = MENU_MODIFIERS,
            };
        if (has_live_edit && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "数值与角色编辑", "数値・キャラ編集", "Live value & char editor"),
                .action = MENU_LIVE_EDIT,
            };
        if (has_ai_translate && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "AI 实时翻译", "AI リアルタイム翻訳", "AI live translation"),
                .action = MENU_AI_TRANSLATE,
            };
        if (has_order && n < SWITCH_MENU_ROWS)
            rows[n++] = (SwitchMenuRow){
                .label = switch_menu_tr_lang(lang, "自定义菜单顺序", "メニュー順設定", "Customize menu order"),
                .action = MENU_ORDER,
            };
        return n;
    }

    /* User-customized section order from runtime_menu_order.cfg */
    size_t split = 0, restart = count, close_idx = count;
    for (size_t i = 0; i < count; ++i) {
        if (extra[i].role == SWITCH_MENU_ROW_SPEED)
            split = i + 1;
        if (extra[i].role == SWITCH_MENU_ROW_RESTART)
            restart = i;
        else if (extra[i].confirm && extra[i].close_after && i != restart)
            close_idx = i;
    }
    if (restart == count && count >= 2 && extra[count - 2].confirm && extra[count - 2].close_after)
        restart = count - 2;
    if (close_idx == count && count >= 1 && extra[count - 1].confirm && extra[count - 1].close_after &&
        count - 1 != restart)
        close_idx = count - 1;

    for (size_t i = 0; i < split; ++i) {
        if (i != restart && i != close_idx && n < SWITCH_MENU_ROWS)
            rows[n++] = extra[i];
    }
    for (int s = 0; s < MENU_SECTION_COUNT; ++s) {
        switch ((MenuSectionId)order[s]) {
        case MENU_SEC_QUICKSAVE:
            if (has_quicksave && n < SWITCH_MENU_ROWS)
                rows[n++] = (SwitchMenuRow){
                    .label = switch_menu_tr_lang(lang, "即时存档", "クイックセーブ", "Quick save"),
                    .action = MENU_QUICKSAVE,
                };
            break;
        case MENU_SEC_RESTART:
            if (restart < count && n < SWITCH_MENU_ROWS)
                rows[n++] = extra[restart];
            break;
        case MENU_SEC_MIXER:
            if (has_audio_mixer && n < SWITCH_MENU_ROWS)
                rows[n++] = (SwitchMenuRow){
                    .label = switch_menu_tr_lang(lang, "独立混音器", "オーディオミキサー", "Audio mixer"),
                    .action = MENU_AUDIO_MIXER,
                };
            break;
        case MENU_SEC_DISPLAY:
            for (size_t i = split; i < count && n < SWITCH_MENU_ROWS; ++i) {
                if (i != restart && i != close_idx)
                    rows[n++] = extra[i];
            }
            if (has_typography && n < SWITCH_MENU_ROWS)
                rows[n++] = (SwitchMenuRow){
                    .label = switch_menu_tr_lang(lang, "排版微调", "組版微調整", "Typography"),
                    .action = MENU_TYPOGRAPHY,
                };
            break;
        case MENU_SEC_MODIFIERS:
            if (has_modifiers && n < SWITCH_MENU_ROWS)
                rows[n++] = (SwitchMenuRow){
                    .label = switch_menu_tr_lang(lang, "实时修改器", "ライブチート", "Live modifiers"),
                    .action = MENU_MODIFIERS,
                };
            break;
        case MENU_SEC_LIVE_EDIT:
            if (has_live_edit && n < SWITCH_MENU_ROWS)
                rows[n++] = (SwitchMenuRow){
                    .label = switch_menu_tr_lang(lang, "数值与角色编辑", "数値・キャラ編集", "Live value & char editor"),
                    .action = MENU_LIVE_EDIT,
                };
            break;
        case MENU_SEC_AI_TRANSLATE:
            if (has_ai_translate && n < SWITCH_MENU_ROWS)
                rows[n++] = (SwitchMenuRow){
                    .label = switch_menu_tr_lang(lang, "AI 实时翻译", "AI リアルタイム翻訳", "AI live translation"),
                    .action = MENU_AI_TRANSLATE,
                };
            break;
        case MENU_SEC_CLOSE:
            if (close_idx < count && n < SWITCH_MENU_ROWS)
                rows[n++] = extra[close_idx];
            break;
        }
    }
    if (has_order && n < SWITCH_MENU_ROWS)
        rows[n++] = (SwitchMenuRow){
            .label = switch_menu_tr_lang(lang, "自定义菜单顺序", "メニュー順設定", "Customize menu order"),
            .action = MENU_ORDER,
        };
    return n;
}

static const char *page_title(SwitchMenuPage kind, SwitchMenuLang lang)
{
    switch (kind) {
    case SWITCH_MENU_PAGE_MODIFIERS:
        return switch_menu_tr_lang(lang, "实时修改器", "ライブチート", "Live modifiers");
    case SWITCH_MENU_PAGE_QUICKSAVE:
        return switch_menu_tr_lang(lang, "即时存档", "クイックセーブ", "Quick save");
    case SWITCH_MENU_PAGE_AUDIO_MIXER:
        return switch_menu_tr_lang(lang, "独立混音器", "オーディオミキサー", "Audio mixer");
    case SWITCH_MENU_PAGE_TYPOGRAPHY:
        return switch_menu_tr_lang(lang, "排版微调", "組版微調整", "Typography");
    case SWITCH_MENU_PAGE_LIVE_EDIT:
        return switch_menu_tr_lang(lang, "数值与角色编辑", "数値・キャラ編集", "Live value & char editor");
    case SWITCH_MENU_PAGE_AI_TRANSLATE:
        return switch_menu_tr_lang(lang, "AI 实时翻译", "AI リアルタイム翻訳", "AI live translation");
    case SWITCH_MENU_PAGE_MENU_ORDER:
        return switch_menu_tr_lang(lang, "自定义菜单顺序", "メニュー順設定", "Customize menu order");
    case SWITCH_MENU_PAGE_MAIN:
    default:
        return switch_menu_tr_lang(lang, "游戏菜单", "ゲームメニュー", "Game menu");
    }
}

static void format_qs_slot_label(SwitchMenuLang lang, int slot, char *out, size_t cap)
{
    if (lang == SWITCH_MENU_LANG_ZH)
        snprintf(out, cap, "槽位 %d", slot);
    else if (lang == SWITCH_MENU_LANG_JA)
        snprintf(out, cap, "スロット %d", slot);
    else
        snprintf(out, cap, "Slot %d", slot);
}

static void format_qs_slot_summary(SwitchMenuLang lang, const SwitchMenuQuickSaveSlot *slot,
                                   char *out, size_t cap)
{
    if (!slot || !slot->exists) {
        snprintf(out, cap, "%s", switch_menu_tr_lang(lang, "空槽位", "空き", "Empty"));
        return;
    }
    if (!slot->compatible) {
        snprintf(out, cap, "%s", switch_menu_tr_lang(lang, "版本不匹配", "不一致", "Mismatch"));
        return;
    }
    if (slot->timestamp_ms <= 0.0) {
        snprintf(out, cap, "%s", switch_menu_tr_lang(lang, "已保存", "保存済み", "Saved"));
        return;
    }
    time_t secs = (time_t)(slot->timestamp_ms / 1000.0);
    struct tm tm_buf;
    bool ok = false;
#ifdef _WIN32
    ok = (localtime_s(&tm_buf, &secs) == 0);
#else
    ok = (localtime_r(&secs, &tm_buf) != NULL);
#endif
    if (!ok || strftime(out, cap, "%m-%d %H:%M", &tm_buf) == 0)
        snprintf(out, cap, "%s", switch_menu_tr_lang(lang, "已保存", "保存済み", "Saved"));
}

static void rm_engine_badge(SDL_Surface *panel, FT_Face face, int right_x, int y, Uint32 accent)
{
    int tw = measure_text_width(face, 12, ALICEHUB_ENGINE);
    int bw = tw + 22;
    if (bw < 72) bw = 72;
    int bx = right_x - bw;
    rm_gradient_rounded(panel, bx, y, bw, 22, 11,
                        ui_lerp_rgb24(0x1E263Du, accent, 48u),
                        ui_lerp_rgb24(0x151B2Du, accent, 24u), 255u);
    rm_stroke_rounded(panel, bx, y, bw, 22, 11, 1, accent, 185u);
    text_centered(panel, face, bx, y, bw, 22, 12, ui_lerp_rgb24(accent, 0xFFFFFFu, 150u), ALICEHUB_ENGINE);
}

static void draw_quicksave_picker(SDL_Surface *panel, FT_Face face, const MenuPage *page,
                                  SwitchMenuLang lang)
{
    Uint32 accent = rm_engine_accent();
    rm_ambient_bg(panel, accent);

    /* Frosted dark-glass header + animated tri-tone hairline */
    rm_gradient_rounded(panel, 0, 0, PANEL_W, 54, 0, 0x171D30u, 0x111624u, 240u);
    float ep = ui_ease_out_cubic(page->enter_progress);
    int bar_w = ui_lerp_i(160, PANEL_W, ep);
    rm_gradient_h_tri(panel, 0, 54, bar_w, 2, accent, 0x8FA6FFu, 0x4CC3FFu);

    rm_fill_rounded(panel, 24, 10, 3, 10, 1, accent, 255u);
    text(panel, face, 32, 19, 430, 11, 0x99A5C4u, "ALICEHUB");
    text(panel, face, 24, 44, 430, 22, 0xf5f7ffu, page_title(SWITCH_MENU_PAGE_QUICKSAVE, lang));
    if (page->qs_movie) {
        rm_gradient_rounded(panel, 448, 16, 172, 24, 12, 0x523418u, 0x3D2510u, 255u);
        rm_stroke_rounded(panel, 448, 16, 172, 24, 12, 1, 0xE6A24Cu, 220u);
        text_centered(panel, face, 448, 16, 172, 24, 12, 0xffd27du,
                      switch_menu_tr_lang(lang, "视频播放中", "動画再生中", "Movie playback"));
    } else {
        rm_engine_badge(panel, face, 620, 16, accent);
    }

    /* Left pane: 10 slots visible simultaneously (y = 64..292). */
    size_t n = page->qs_count;
    if (n > SWITCH_MENU_QUICKSAVE_SLOTS)
        n = SWITCH_MENU_QUICKSAVE_SLOTS;

    /* Pass 1: Resting glass slot pills */
    for (size_t i = 0; i < n; ++i) {
        int y = 64 + (int)i * 23;
        rm_gradient_rounded(panel, 20, y, 292, 21, 6, 0x192032u, 0x141928u, 255u);
        rm_stroke_rounded(panel, 20, y, 292, 21, 6, 1, 0x2A3550u, 150u);
    }

    /* Pass 2: Smooth gliding focus highlight */
    if (n > 0 && page->focus < n) {
        int fy = page->anim_focus_init ? (int)(page->anim_focus_y + 0.5f) : (64 + (int)page->focus * 23);
        bool del_armed = page->qs_confirm_delete;
        Uint32 f_top = del_armed ? 0x62262Eu : ui_lerp_rgb24(0x253258u, accent, 42u);
        Uint32 f_bot = del_armed ? 0x471B22u : ui_lerp_rgb24(0x1C2544u, accent, 20u);
        Uint32 f_bd  = del_armed ? 0xFF8A80u : ui_lerp_rgb24(accent, 0x90A8FFu, 125u);
        rm_gradient_rounded(panel, 20, fy, 292, 21, 6, f_top, f_bot, 255u);
        rm_fill_rounded(panel, 23, fy + 4, 3, 13, 1, del_armed ? 0xFF8A80u : accent, 255u);
        rm_stroke_rounded(panel, 20, fy, 292, 21, 6, 1, f_bd, 240u);
    }

    /* Pass 3: Slot status indicator dots + labels */
    for (size_t i = 0; i < n; ++i) {
        const SwitchMenuQuickSaveSlot *s = &page->qs_slots[i];
        int slot_num = s->slot > 0 ? s->slot : (int)(i + 1);
        int y = 64 + (int)i * 23;
        bool focused = (i == page->focus);
        Uint32 dot_col = !s->exists ? 0x45506Eu : (!s->compatible ? 0xFFB84Du : 0x4ADE80u);
        rm_fill_rounded(panel, 30, y + 8, 5, 5, 2, dot_col, s->exists ? 255u : 180u);

        char name_buf[32];
        char sum_buf[32];
        format_qs_slot_label(lang, slot_num, name_buf, sizeof(name_buf));
        format_qs_slot_summary(lang, s, sum_buf, sizeof(sum_buf));
        Uint32 name_col = focused ? 0xffffffu : 0xe4ecfau;
        Uint32 sum_col = !s->exists ? 0x7d8ea8u : (!s->compatible ? 0xffb36bu : 0xafcdfdu);
        text(panel, face, 40, y + 15, 162, 13, name_col, name_buf);
        text(panel, face, 166, y + 15, 306, 12, sum_col, sum_buf);
    }

    /* Right side panel: Elevated glass card + PNG thumbnail preview + rounded action pills. */
    rm_shadow(panel, 324, 64, 296, 228, 12, 6, 3, 95u);
    rm_gradient_rounded(panel, 324, 64, 296, 228, 12, 0x1B2236u, 0x131826u, 255u);
    rm_stroke_rounded(panel, 324, 64, 296, 228, 12, 1, 0x313E5Eu, 200u);
    rm_fill_rounded(panel, 336, 65, 272, 1, 0, 0xFFFFFFu, 32u);

    const SwitchMenuQuickSaveSlot *sel = (n > 0 && page->focus < n) ? &page->qs_slots[page->focus] : NULL;
    /* Keep exact 0x0d1422 preview well interior so empty-slot contrast and pixel invariants match. */
    rm_fill_rounded(panel, 334, 74, 276, 156, 8, 0x0d1422u, 255u);
    if (sel && sel->exists && qs_thumb_cache.loaded && qs_thumb_cache.rgba &&
        qs_thumb_cache.slot == sel->slot) {
        blit_rgba_letterbox(panel, qs_thumb_cache.rgba, qs_thumb_cache.w, qs_thumb_cache.h,
                            336, 76, 272, 152);
    } else {
        const char *placeholder = (!sel || !sel->exists)
            ? switch_menu_tr_lang(lang, "空槽位", "空きスロット", "Empty slot")
            : switch_menu_tr_lang(lang, "无预览图", "プレビューなし", "No preview");
        text_centered(panel, face, 334, 74, 276, 156, 15, 0x7d8ea8u, placeholder);
    }
    rm_stroke_rounded(panel, 334, 74, 276, 156, 8, 1, 0x2E3D5Cu, 200u);

    if (sel) {
        int slot_num = sel->slot > 0 ? sel->slot : (int)(page->focus + 1);
        char name_buf[32], sum_buf[32], meta_buf[80];
        format_qs_slot_label(lang, slot_num, name_buf, sizeof(name_buf));
        format_qs_slot_summary(lang, sel, sum_buf, sizeof(sum_buf));
        snprintf(meta_buf, sizeof(meta_buf), "%s  ·  %s", name_buf, sum_buf);
        text(panel, face, 336, 249, 610, 13, 0xf5f7ffu, meta_buf);

        bool can_load = !page->qs_movie && sel->exists && sel->compatible;
        bool can_save = !page->qs_movie;
        bool can_del = sel->exists;

        rm_gradient_rounded(panel, 334, 260, 88, 22, 11,
                            can_load ? 0x2B4D84u : 0x1A2030u,
                            can_load ? 0x1E3864u : 0x151A28u, 255u);
        rm_stroke_rounded(panel, 334, 260, 88, 22, 11, 1, can_load ? 0x6CA0F2u : 0x2A354Cu, 210u);
#ifdef ALICEHUB_VITA
        {
            char load_btn[32];
            snprintf(load_btn, sizeof(load_btn), "%s %s",
                     hub_vita_confirm_is_circle() ? "○" : "×",
                     switch_menu_tr_lang(lang, "读档", "読込", "Load"));
            text_centered(panel, face, 334, 260, 88, 22, 12, can_load ? 0xf5f7ffu : 0x62728cu, load_btn);
        }
#else
        text_centered(panel, face, 334, 260, 88, 22, 12, can_load ? 0xf5f7ffu : 0x62728cu,
                      switch_menu_tr_lang(lang, "A 读档", "A 読込", "A Load"));
#endif

        rm_gradient_rounded(panel, 428, 260, 88, 22, 11,
                            can_save ? 0x225A42u : 0x1A2030u,
                            can_save ? 0x184230u : 0x151A28u, 255u);
        rm_stroke_rounded(panel, 428, 260, 88, 22, 11, 1, can_save ? 0x52C08Eu : 0x2A354Cu, 210u);
#ifdef ALICEHUB_VITA
        text_centered(panel, face, 428, 260, 88, 22, 12, can_save ? 0xf5f7ffu : 0x62728cu,
                      switch_menu_tr_lang(lang, "□ 存档", "□ 保存", "□ Save"));
#elif defined(ALICEHUB_LINUX)
        text_centered(panel, face, 428, 260, 88, 22, 12, can_save ? 0xf5f7ffu : 0x62728cu,
                      switch_menu_tr_lang(lang, "X/S 存档", "X/S 保存", "X/S Save"));
#else
        text_centered(panel, face, 428, 260, 88, 22, 12, can_save ? 0xf5f7ffu : 0x62728cu,
                      switch_menu_tr_lang(lang, "X 存档", "X 保存", "X Save"));
#endif

        rm_gradient_rounded(panel, 522, 260, 88, 22, 11,
                            can_del ? 0x65272Eu : 0x1A2030u,
                            can_del ? 0x4A1B22u : 0x151A28u, 255u);
        rm_stroke_rounded(panel, 522, 260, 88, 22, 11, 1, can_del ? 0xE5737Au : 0x2A354Cu, 210u);
#ifdef ALICEHUB_VITA
        text_centered(panel, face, 522, 260, 88, 22, 12, can_del ? 0xffd7d7u : 0x62728cu,
                      switch_menu_tr_lang(lang, "△ 删除", "△ 削除", "△ Delete"));
#elif defined(ALICEHUB_LINUX)
        text_centered(panel, face, 522, 260, 88, 22, 12, can_del ? 0xffd7d7u : 0x62728cu,
                      switch_menu_tr_lang(lang, "Y/Del 删", "Y/Del 削", "Y/Del"));
#else
        text_centered(panel, face, 522, 260, 88, 22, 12, can_del ? 0xffd7d7u : 0x62728cu,
                      switch_menu_tr_lang(lang, "Y 删除", "Y 削除", "Y Delete"));
#endif
    }

    text(panel, face, 24, 315, 616, 13, page->qs_confirm_delete ? 0xffd27du : 0xb7d5ffu, page->status);

    /* Frosted bottom control bar */
    rm_fill_rounded(panel, 0, 326, PANEL_W, 1, 0, 0xFFFFFFu, 28u);
    rm_gradient_rounded(panel, 0, 327, PANEL_W, PANEL_H - 327, 0, 0x131724u, 0x0D1018u, 255u);
#ifdef ALICEHUB_VITA
    {
        const char *ok_s = hub_vita_confirm_is_circle() ? "○" : "×";
        const char *bk_s = hub_vita_confirm_is_circle() ? "×" : "○";
        char foot[160];
        if (page->qs_confirm_delete) {
            snprintf(foot, sizeof(foot),
                     switch_menu_tr_lang(lang,
                                         "左/右: 选择    %s: 确认    %s: 取消",
                                         "左右: 選択    %s: 決定    %s: キャンセル",
                                         "Left/Right: Select    %s: Confirm    %s: Cancel"),
                     ok_s, bk_s);
        } else {
            snprintf(foot, sizeof(foot),
                     switch_menu_tr_lang(lang,
                                         "%s: 读档    □: 存档    △: 删除    %s: 返回",
                                         "%s: 読込    □: 保存    △: 削除    %s: 戻る",
                                         "%s: Load    □: Save    △: Delete    %s: Back"),
                     ok_s, bk_s);
        }
        text(panel, face, 24, 347, 616, 14, 0xb7c3d9u, foot);
    }
#elif defined(ALICEHUB_LINUX)
    text(panel, face, 24, 347, 616, 13, 0xb7c3d9u,
         page->qs_confirm_delete
             ? switch_menu_tr_lang(lang,
                                   "左/右: 选择   Enter/A: 确认   Esc/B: 取消",
                                   "左右: 選択   Enter/A: 決定   Esc/B: キャンセル",
                                   "Left/Right: Select   Enter/A: Confirm   Esc/B: Cancel")
             : switch_menu_tr_lang(lang,
                                   "Enter/A: 读档   S/X: 存档   Del/Y: 删除   Esc/B: 返回",
                                   "Enter/A: 読込   S/X: 保存   Del/Y: 削除   Esc/B: 戻る",
                                   "Enter/A: Load   S/X: Save   Del/Y: Delete   Esc/B: Back"));
#else
    text(panel, face, 24, 347, 616, 14, 0xb7c3d9u,
         page->qs_confirm_delete
             ? switch_menu_tr_lang(lang,
                                   "左/右: 选择    A: 确认    B: 取消",
                                   "左右: 選択    A: 決定    B: キャンセル",
                                   "Left/Right: Select    A: Confirm    B: Cancel")
             : switch_menu_tr_lang(lang,
                                   "A: 读档    X: 存档    Y: 删除    B: 返回",
                                   "A: 読込    X: 保存    Y: 削除    B: 戻る",
                                   "A: Load    X: Save    Y: Delete    B: Back"));
#endif

    /* Explicit two-step Delete Slot N? rounded confirmation modal overlay. */
    if (page->qs_confirm_delete) {
        dim_surface(panel);
        rm_shadow(panel, 120, 96, 400, 168, 14, 10, 6, 175u);
        rm_gradient_rounded(panel, 120, 96, 400, 168, 14, 0x1E2538u, 0x151A28u, 255u);
        rm_gradient_h_tri(panel, 136, 97, 368, 2, 0xFF6B7Cu, 0xE05666u, 0xFFB84Du);
        rm_stroke_rounded(panel, 120, 96, 400, 168, 14, 1, 0xE06C75u, 210u);
        char title_buf[64];
        if (lang == SWITCH_MENU_LANG_ZH)
            snprintf(title_buf, sizeof(title_buf), "删除槽位 %d？", page->qs_confirm_slot);
        else if (lang == SWITCH_MENU_LANG_JA)
            snprintf(title_buf, sizeof(title_buf), "スロット %d を削除しますか？", page->qs_confirm_slot);
        else
            snprintf(title_buf, sizeof(title_buf), "Delete Slot %d?", page->qs_confirm_slot);
        text_centered(panel, face, 132, 108, 376, 32, 20, 0xffd27du, title_buf);
        text_centered(panel, face, 132, 144, 376, 26, 14, 0xd8e2f5u,
                      switch_menu_tr_lang(lang,
                                          "此操作无法撤销。",
                                          "この操作は取り消せません。",
                                          "This action cannot be undone."));

        bool cancel_sel = !page->qs_confirm_ok;
        rm_gradient_rounded(panel, 148, 198, 156, 42, 10,
                            cancel_sel ? 0x355896u : 0x202940u,
                            cancel_sel ? 0x243E6Fu : 0x181F32u, 255u);
        rm_stroke_rounded(panel, 148, 198, 156, 42, 10, cancel_sel ? 2 : 1,
                          cancel_sel ? 0x90B6FFu : 0x3A4E70u, 235u);
        text_centered(panel, face, 148, 198, 156, 42, 16, 0xf5f7ffu,
                      switch_menu_tr_lang(lang, "取消", "キャンセル", "Cancel"));

        rm_gradient_rounded(panel, 336, 198, 156, 42, 10,
                            page->qs_confirm_ok ? 0xA8323Eu : 0x2E1F26u,
                            page->qs_confirm_ok ? 0x7A2029u : 0x22171Du, 255u);
        rm_stroke_rounded(panel, 336, 198, 156, 42, 10, page->qs_confirm_ok ? 2 : 1,
                          page->qs_confirm_ok ? 0xFF948Eu : 0x5C3A40u, 240u);
        text_centered(panel, face, 336, 198, 156, 42, 16, 0xffffffu,
                      switch_menu_tr_lang(lang, "确认删除", "削除", "Confirm"));
    }
}

static void draw(SDL_Surface *panel, FT_Face face, const MenuPage *page,
                 const SwitchMenuRow *rows, size_t count, SwitchMenuLang lang)
{
    Uint32 accent = rm_engine_accent();
    rm_ambient_bg(panel, accent);

    /* Frosted dark-glass top header + animated AliceHub tri-tone accent hairline */
    rm_gradient_rounded(panel, 0, 0, PANEL_W, 69, 0, 0x171D30u, 0x111624u, 240u);
    float ep = ui_ease_out_cubic(page->enter_progress);
    int bar_w = ui_lerp_i(160, PANEL_W, ep);
    rm_gradient_h_tri(panel, 0, 69, bar_w, 2, accent, 0x8FA6FFu, 0x4CC3FFu);

    rm_fill_rounded(panel, 28, 14, 3, 11, 1, accent, 255u);
    text(panel, face, 37, 24, 460, 12, 0x99A5C4u, "ALICEHUB");
    text(panel, face, 28, 55, 500, 26, 0xf5f7ffu, page_title(page->kind, lang));
    rm_engine_badge(panel, face, 614, 24, accent);

    int slide_y = ui_lerp_i(8, 0, ep);

    /* Pass 1: Resting glass row cards */
    for (size_t i = page->top; i < count && i < page->top + VISIBLE_ROWS; ++i) {
        int y = 82 + (int)(i - page->top) * 36 + slide_y;
        rm_gradient_rounded(panel, 22, y, 590, 32, 9, 0x1A2134u, 0x141928u, 255u);
        rm_stroke_rounded(panel, 22, y, 590, 32, 9, 1, 0x2B3652u, 155u);
    }

    /* Pass 2: Smooth gliding elevated focus card */
    if (count > 0 && page->focus >= page->top && page->focus < page->top + VISIBLE_ROWS && page->focus < count) {
        int fy = (page->anim_focus_init
            ? (int)(page->anim_focus_y + 0.5f)
            : (82 + (int)(page->focus - page->top) * 36)) + slide_y;
        bool armed = row_is_armed(page, rows, count, page->focus);
        Uint32 f_top = armed ? 0x6A3D1Cu : ui_lerp_rgb24(0x253258u, accent, 42u);
        Uint32 f_bot = armed ? 0x4E2B14u : ui_lerp_rgb24(0x1C2544u, accent, 20u);
        Uint32 f_bar = armed ? 0xFFD27Du : ui_lerp_rgb24(accent, 0xFFFFFFu, 40u);
        Uint32 f_bd  = armed ? 0xFFB84Du : ui_lerp_rgb24(accent, 0x90A8FFu, 125u);
        rm_shadow(panel, 22, fy, 590, 32, 9, 5, 2, 100u);
        rm_gradient_rounded(panel, 22, fy, 590, 32, 9, f_top, f_bot, 255u);
        rm_fill_rounded(panel, 32, fy + 1, 570, 1, 0, 0xFFFFFFu, 42u);
        rm_fill_rounded(panel, 26, fy + 6, 3, 20, 1, f_bar, 255u);
        rm_stroke_rounded(panel, 22, fy, 590, 32, 9, 1, f_bd, 240u);
    }

    /* Pass 3: Labels, value pills, and submenu indicators */
    for (size_t i = page->top; i < count && i < page->top + VISIBLE_ROWS; ++i) {
        int y = 82 + (int)(i - page->top) * 36 + slide_y;
        bool focused = (i == page->focus);
        bool armed = row_is_armed(page, rows, count, i);
#ifdef ALICEHUB_VITA
        char armed_val[32];
        if (armed) {
            snprintf(armed_val, sizeof(armed_val), "[%s] %s",
                     hub_vita_confirm_is_circle() ? "○" : "×",
                     switch_menu_tr_lang(lang, "确认", "確認", "Confirm"));
        }
        const char *val = armed ? armed_val : rows[i].value;
#else
        const char *val = armed
            ? switch_menu_tr_lang(lang, "[A] 确认", "[A] 確認", "[A] Confirm")
            : rows[i].value;
#endif
        text(panel, face, 38, y + 22, 444, 18, focused ? 0xffffffu : 0xe4e9f7u, rows[i].label);
        if (val && *val) {
            int vw = measure_text_width(face, 14, val);
            int pill_w = vw + 20;
            if (pill_w > 162) pill_w = 162;
            if (pill_w < 46) pill_w = 46;
            int pill_x = 602 - pill_w;
            Uint32 p_bg = armed ? 0x4A2910u : (focused ? 0x18213Bu : 0x1D253Bu);
            Uint32 p_bd = armed ? 0xFFB84Du : (focused ? accent : 0x324060u);
            Uint32 p_fg = armed ? 0xFFD27Du : (focused ? 0xFFFFFFu : 0xAFCDFDu);
            rm_fill_rounded(panel, pill_x, y + 5, pill_w, 22, 11, p_bg, 235u);
            rm_stroke_rounded(panel, pill_x, y + 5, pill_w, 22, 11, 1, p_bd, focused || armed ? 220u : 150u);
            text_centered(panel, face, pill_x, y + 5, pill_w, 22, 14, p_fg, val);
        } else if (rows[i].action == MENU_QUICKSAVE || rows[i].action == MENU_AUDIO_MIXER ||
                   rows[i].action == MENU_MODIFIERS || rows[i].action == MENU_TYPOGRAPHY ||
                   rows[i].action == MENU_LIVE_EDIT || rows[i].action == MENU_AI_TRANSLATE ||
                   rows[i].action == MENU_ORDER) {
            text(panel, face, 592, y + 22, 608, 18, focused ? ui_lerp_rgb24(accent, 0xFFFFFFu, 110u) : 0x7A87A6u, "›");
        }
    }

    if (count > VISIBLE_ROWS) {
        int thumb = VISIBLE_ROWS * 212 / (int)count;
        if (thumb < 24) thumb = 24;
        rm_fill_rounded(panel, 619, 82, 4, 212, 2, 0x1F273Cu, 255u);
        rm_fill_rounded(panel, 619, 82 + (212 - thumb) * (int)page->top / (int)(count - VISIBLE_ROWS),
                        4, thumb, 2, ui_lerp_rgb24(accent, 0x90A8FFu, 120u), 255u);
    }

    text(panel, face, 28, 319, 612, 13, page->confirm_armed ? 0xffd27du : 0xb7d5ffu, page->status);

    /* Frosted bottom control bar */
    rm_fill_rounded(panel, 0, 326, PANEL_W, 1, 0, 0xFFFFFFu, 28u);
    rm_gradient_rounded(panel, 0, 327, PANEL_W, PANEL_H - 327, 0, 0x131724u, 0x0D1018u, 255u);
#ifdef ALICEHUB_VITA
    {
        const char *ok_s = hub_vita_confirm_is_circle() ? "○" : "×";
        const char *bk_s = hub_vita_confirm_is_circle() ? "×" : "○";
        char foot[160];
        if (page->confirm_armed) {
            snprintf(foot, sizeof(foot),
                     switch_menu_tr_lang(lang,
                                         "%s: 确认    %s: 取消    十字键: 取消并移动",
                                         "%s: 決定    %s: キャンセル    方向キー: 取消して移動",
                                         "%s: Confirm    %s: Cancel    D-pad: Cancel & Move"),
                     ok_s, bk_s);
        } else {
            snprintf(foot, sizeof(foot),
                     switch_menu_tr_lang(lang,
                                         "十字键: 移动    %s: 选择    %s: 返回    L+R: 关闭",
                                         "方向キー: 移動    %s: 決定    %s: 戻る    L+R: 閉じる",
                                         "D-pad: Move    %s: Select    %s: Back    L+R: Close"),
                     ok_s, bk_s);
        }
        text(panel, face, 28, 347, 612, 14, 0xb7c3d9u, foot);
    }
#elif defined(ALICEHUB_LINUX)
    text(panel, face, 28, 347, 612, 13, 0xb7c3d9u,
         page->confirm_armed
             ? switch_menu_tr_lang(lang,
                                   "Enter/A: 确认   Esc/B: 取消   方向键: 取消并移动",
                                   "Enter/A: 決定   Esc/B: キャンセル   方向キー: 取消して移動",
                                   "Enter/A: Confirm   Esc/B: Cancel   Arrows/D-pad: Cancel & Move")
             : switch_menu_tr_lang(lang,
                                   "方向键: 移动   Enter/A: 选择   Esc/B: 返回   F1/L+R: 关闭",
                                   "方向キー: 移動   Enter/A: 決定   Esc/B: 戻る   F1/L+R: 閉じる",
                                   "Arrows/D-pad: Move   Enter/A: Select   Esc/B: Back   F1/L+R: Close"));
#else
    text(panel, face, 28, 347, 612, 14, 0xb7c3d9u,
         page->confirm_armed
             ? switch_menu_tr_lang(lang,
                                   "A: 确认    B: 取消    上/下: 取消并移动",
                                   "A: 決定    B: キャンセル    上下: 取消して移動",
                                   "A: Confirm    B: Cancel    Up/Down: Cancel & Move")
             : switch_menu_tr_lang(lang,
                                   "上/下: 移动    左/右: 调整    A: 选择    B: 返回",
                                   "上下: 移動    左右: 調整    A: 決定    B: 戻る",
                                   "Up/Down: Move    Left/Right: Adjust    A: Select    B: Back"));
#endif
}

bool switch_menu_present_sdl(SDL_Renderer *renderer, SDL_Surface *panel)
{
    if (!renderer || !panel)
        return false;
    SDL_Texture *texture = NULL;
    bool destroy_after = true;
#ifdef SDL_MAJOR_VERSION
    if (menu_session_active) {
        Uint32 format = panel->format ? panel->format->format : SDL_PIXELFORMAT_RGBA32;
        if (!cached_sdl_texture || cached_sdl_renderer != renderer ||
            cached_sdl_w != panel->w || cached_sdl_h != panel->h || cached_sdl_format != format) {
            reset_sdl_texture();
            cached_sdl_texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STREAMING,
                                                   panel->w, panel->h);
            if (!cached_sdl_texture)
                return false;
            cached_sdl_renderer = renderer;
            cached_sdl_w = panel->w;
            cached_sdl_h = panel->h;
            cached_sdl_format = format;
        }
        if (SDL_UpdateTexture(cached_sdl_texture, NULL, panel->pixels, panel->pitch) != 0) {
            reset_sdl_texture();
            cached_sdl_texture = SDL_CreateTexture(renderer, format, SDL_TEXTUREACCESS_STREAMING,
                                                   panel->w, panel->h);
            if (!cached_sdl_texture ||
                SDL_UpdateTexture(cached_sdl_texture, NULL, panel->pixels, panel->pitch) != 0) {
                reset_sdl_texture();
                return false;
            }
            cached_sdl_renderer = renderer;
            cached_sdl_w = panel->w;
            cached_sdl_h = panel->h;
            cached_sdl_format = format;
        }
        texture = cached_sdl_texture;
        destroy_after = false;
    }
#endif
    if (!texture) {
        texture = SDL_CreateTextureFromSurface(renderer, panel);
        if (!texture)
            return false;
    }
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    int out_w = 0, out_h = 0;
    SDL_RenderGetLogicalSize(renderer, &out_w, &out_h);
    if (out_w <= 0 || out_h <= 0)
        SDL_GetRendererOutputSize(renderer, &out_w, &out_h);
    SDL_Rect dst;
    const SDL_Rect *dst_ptr = NULL;
    if (out_w > 0 && out_h > 0 && panel->w > 0 && panel->h > 0) {
        if ((long long)panel->w * out_h > (long long)panel->h * out_w) {
            dst.w = out_w;
            dst.h = (int)((long long)panel->h * out_w / panel->w);
        } else {
            dst.h = out_h;
            dst.w = (int)((long long)panel->w * out_h / panel->h);
        }
        dst.x = (out_w - dst.w) / 2;
        dst.y = (out_h - dst.h) / 2;
        dst_ptr = &dst;
    }
    bool ok = SDL_RenderCopy(renderer, texture, NULL, dst_ptr) == 0;
    if (ok)
        SDL_RenderPresent(renderer);
    if (destroy_after)
        SDL_DestroyTexture(texture);
    return ok;
}

#if defined(ALICEHUB_DESKTOP_POSIX) && !defined(ALICEHUB_MACOS)
void alicehub_desktop_visibility_poll(void); /* cmake/linux/game_modifier_posix.c */
#endif

bool switch_menu_poll(const SwitchMenu *menu, void *context)
{
#if defined(ALICEHUB_DESKTOP_POSIX) && !defined(ALICEHUB_MACOS)
    alicehub_desktop_visibility_poll();
#endif
    static bool open_held;
    static uint64_t last_poll_ms;
    static bool has_polled;
    uint64_t now_ms = monotonic_ms();
    if (has_polled && now_ms >= last_poll_ms && now_ms - last_poll_ms < 16u)
        return false;
    last_poll_ms = now_ms;
    has_polled = true;
    MenuInput input = read_input(false);
    bool pressed = (input.keys & OPEN) && !open_held;
    open_held = (input.keys & OPEN) != 0;
    if (!pressed || switch_menu_lifecycle_pending())
        return false;

    sync_switch_system_language();
    SwitchMenuLang lang = begin_menu_lang_session();
    bool shown = false;
    if (!ensure_menu_font(menu->font))
        goto done;
    FT_Face face = menu_cache.face;
    if (!menu_cache.panel)
        menu_cache.panel = SDL_CreateRGBSurfaceWithFormat(0, PANEL_W, PANEL_H, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *panel = menu_cache.panel;
    if (!panel)
        goto done;
#ifdef SDL_MAJOR_VERSION
    menu_session_active = true;
#endif

    MenuPage page = {0};
    SwitchMenuRow rows[SWITCH_MENU_ROWS] = {0};
    size_t count = 0, parent_focus = 0, parent_top = 0;
    bool input_ready = false, data_dirty = true, redraw_dirty = true, closing = false;
    unsigned previous = input.keys;
    uint64_t anim_prev_ms = monotonic_ms();
    while (!switch_menu_lifecycle_pending()) {
        uint64_t tick_ms = monotonic_ms();
        uint64_t dt_ms = tick_ms > anim_prev_ms ? (tick_ms - anim_prev_ms) : 16u;
        anim_prev_ms = tick_ms;
        if (!closing) {
            if (page.enter_progress < 1.0f) {
                page.enter_progress += (float)(dt_ms > 64u ? 64u : dt_ms) / 140.0f;
                if (page.enter_progress >= 1.0f)
                    page.enter_progress = 1.0f;
                redraw_dirty = true;
            }
            float target_y = page.qs_picker
                ? (float)(64 + (int)page.focus * 23)
                : (float)(82 + (int)(page.focus >= page.top ? page.focus - page.top : 0) * 36);
            if (!page.anim_focus_init) {
                page.anim_focus_y = target_y;
                page.anim_focus_init = true;
            } else if (ui_step_exp_f(&page.anim_focus_y, target_y, dt_ms, 26.0f, 0.35f)) {
                redraw_dirty = true;
            }
        }
        if ((data_dirty || redraw_dirty) && !closing) {
            if (page.qs_picker && menu->quicksave_slots && menu->quicksave_action) {
                if (data_dirty) {
                    memset(page.qs_slots, 0, sizeof(page.qs_slots));
                    page.qs_movie = false;
                    page.qs_count = menu->quicksave_slots(context, page.qs_slots, &page.qs_movie);
                    if (page.qs_count > SWITCH_MENU_QUICKSAVE_SLOTS)
                        page.qs_count = SWITCH_MENU_QUICKSAVE_SLOTS;
                    if (page.focus >= page.qs_count)
                        page.focus = page.qs_count ? page.qs_count - 1 : 0;
                    if (page.qs_confirm_delete) {
                        const SwitchMenuQuickSaveSlot *cur = page.qs_count ? &page.qs_slots[page.focus] : NULL;
                        int cur_slot = cur ? (cur->slot > 0 ? cur->slot : (int)(page.focus + 1)) : 0;
                        if (!cur || !cur->exists || cur_slot != page.qs_confirm_slot) {
                            page.qs_confirm_delete = false;
                            page.qs_confirm_slot = 0;
                        }
                    }
                    data_dirty = false;
                }
                ensure_quicksave_thumb(page.qs_count ? &page.qs_slots[page.focus] : NULL);
                draw_quicksave_picker(panel, face, &page, lang);
            } else {
                page.qs_picker = false;
                if (data_dirty) {
                    count = build_rows(menu, context, page.kind, rows, lang);
                    if (page.focus >= count)
                        page.focus = count ? count - 1 : 0;
                    if (count <= VISIBLE_ROWS)
                        page.top = 0;
                    else if (page.top > count - VISIBLE_ROWS)
                        page.top = count - VISIBLE_ROWS;
                    if (page.focus < page.top)
                        page.top = page.focus;
                    if (page.confirm_armed && !row_is_armed(&page, rows, count, page.focus)) {
                        clear_confirm(&page);
                        page.status[0] = 0;
                    }
                    data_dirty = false;
                }
                draw(panel, face, &page, rows, count, lang);
            }
            if (!menu->present(context, panel))
                break;
            shown = true;
            redraw_dirty = false;
        }
        SDL_Delay(16);
        SDL_PumpEvents();
        bool window_dirty = false;
        SDL_FilterEvents(keep_engine_event, &window_dirty);
        if (window_dirty && !closing)
            redraw_dirty = true;
        input = read_input(true);
        if (switch_menu_lifecycle_pending())
            break;
        if (closing) {
            if (input.neutral)
                break;
            continue;
        }
        if (!input_ready) {
            input_ready = input.neutral;
            previous = input.keys;
            continue;
        }
        unsigned edge = input.keys & ~previous;
        previous = input.keys;
        if (!edge)
            continue;
        if (edge & OPEN) {
            clear_confirm(&page);
            page.qs_confirm_delete = false;
            closing = true;
        } else if (page.qs_picker && menu->quicksave_slots && menu->quicksave_action) {
            if (page.qs_confirm_delete) {
                if (edge & BACK) {
                    page.qs_confirm_delete = false;
                    snprintf(page.status, sizeof(page.status), "%s",
                             switch_menu_tr_lang(lang, "已取消。", "キャンセルしました。", "Cancelled."));
                    redraw_dirty = true;
                } else if (edge & LEFT) {
                    if (page.qs_confirm_ok) {
                        page.qs_confirm_ok = false;
                        redraw_dirty = true;
                    }
                } else if (edge & RIGHT) {
                    if (!page.qs_confirm_ok) {
                        page.qs_confirm_ok = true;
                        redraw_dirty = true;
                    }
                } else if (edge & (UP | DOWN)) {
                    page.qs_confirm_delete = false;
                    page.status[0] = 0;
                    redraw_dirty = true;
                } else if (edge & ACCEPT) {
                    int del_slot = page.qs_confirm_slot;
                    bool do_delete = page.qs_confirm_ok;
                    page.qs_confirm_delete = false;
                    page.status[0] = 0;
                    if (do_delete) {
                        bool close_after = false;
                        bool ok = menu->quicksave_action(context, SWITCH_MENU_QS_DELETE, del_slot,
                                                         page.status, &close_after);
                        invalidate_thumb_cache();
                        if (ok && close_after)
                            closing = true;
                        data_dirty = true;
                    } else {
                        snprintf(page.status, sizeof(page.status), "%s",
                                 switch_menu_tr_lang(lang, "已取消。", "キャンセルしました。", "Cancelled."));
                    }
                    redraw_dirty = true;
                }
            } else if (edge & BACK) {
                invalidate_thumb_cache();
                page = (MenuPage){.kind = SWITCH_MENU_PAGE_MAIN, .focus = parent_focus, .top = parent_top};
                data_dirty = true;
                redraw_dirty = true;
            } else if (edge & UP) {
                if (page.focus > 0) {
                    --page.focus;
                    page.status[0] = 0;
                    redraw_dirty = true;
                }
            } else if (edge & DOWN) {
                if (page.focus + 1 < page.qs_count) {
                    ++page.focus;
                    page.status[0] = 0;
                    redraw_dirty = true;
                }
            } else if (page.qs_count > 0 && (edge & ACCEPT)) {
                const SwitchMenuQuickSaveSlot *s = &page.qs_slots[page.focus];
                int slot = s->slot > 0 ? s->slot : (int)(page.focus + 1);
                bool close_after = false;
                page.status[0] = 0;
                if (menu->quicksave_action(context, SWITCH_MENU_QS_LOAD, slot,
                                           page.status, &close_after) && close_after)
                    closing = true;
                data_dirty = true;
                redraw_dirty = true;
            } else if (page.qs_count > 0 && (edge & QS_SAVE)) {
                const SwitchMenuQuickSaveSlot *s = &page.qs_slots[page.focus];
                int slot = s->slot > 0 ? s->slot : (int)(page.focus + 1);
                bool close_after = false;
                page.status[0] = 0;
                bool ok = menu->quicksave_action(context, SWITCH_MENU_QS_SAVE, slot,
                                                 page.status, &close_after);
                invalidate_thumb_cache();
                if (ok && close_after)
                    closing = true;
                data_dirty = true;
                redraw_dirty = true;
            } else if (page.qs_count > 0 && (edge & QS_DELETE)) {
                const SwitchMenuQuickSaveSlot *s = &page.qs_slots[page.focus];
                int slot = s->slot > 0 ? s->slot : (int)(page.focus + 1);
                if (!s->exists) {
                    if (lang == SWITCH_MENU_LANG_ZH)
                        snprintf(page.status, sizeof(page.status), "槽位 %d 为空。", slot);
                    else if (lang == SWITCH_MENU_LANG_JA)
                        snprintf(page.status, sizeof(page.status), "スロット %d は空です。", slot);
                    else
                        snprintf(page.status, sizeof(page.status), "Slot %d is empty.", slot);
                } else {
                    page.qs_confirm_delete = true;
                    page.qs_confirm_ok = true;
                    page.qs_confirm_slot = slot;
                    if (lang == SWITCH_MENU_LANG_ZH)
                        snprintf(page.status, sizeof(page.status), "删除槽位 %d？", slot);
                    else if (lang == SWITCH_MENU_LANG_JA)
                        snprintf(page.status, sizeof(page.status), "スロット %d を削除しますか？", slot);
                    else
                        snprintf(page.status, sizeof(page.status), "Delete Slot %d?", slot);
                }
                redraw_dirty = true;
            }
        } else if (edge & BACK) {
            if (page.confirm_armed) {
                clear_confirm(&page);
                snprintf(page.status, sizeof(page.status), "%s",
                         switch_menu_tr_lang(lang, "已取消。", "キャンセルしました。", "Cancelled."));
                redraw_dirty = true;
            } else if (page.kind == SWITCH_MENU_PAGE_MAIN) {
                closing = true;
            } else {
                page = (MenuPage){.kind = SWITCH_MENU_PAGE_MAIN, .focus = parent_focus, .top = parent_top};
                data_dirty = true;
                redraw_dirty = true;
            }
        } else if (edge & UP) {
            if (page.confirm_armed) {
                clear_confirm(&page);
                page.status[0] = 0;
                redraw_dirty = true;
            }
            if (page.focus > 0) {
                if (--page.focus < page.top)
                    --page.top;
                redraw_dirty = true;
            }
        } else if (edge & DOWN) {
            if (page.confirm_armed) {
                clear_confirm(&page);
                page.status[0] = 0;
                redraw_dirty = true;
            }
            if (page.focus + 1 < count) {
                if (++page.focus >= page.top + VISIBLE_ROWS)
                    ++page.top;
                redraw_dirty = true;
            }
        } else if (count && ((edge & ACCEPT) || ((edge & (LEFT | RIGHT)) && rows[page.focus].adjustable))) {
            const SwitchMenuRow *row = &rows[page.focus];
            if (row->confirm) {
                if (!row_is_armed(&page, rows, count, page.focus)) {
                    page.confirm_armed = true;
                    page.confirm_action = row->action;
                    const char *act_name = row->label
                        ? row->label
                        : switch_menu_tr_lang(lang, "操作", "操作", "action");
#ifdef ALICEHUB_VITA
                    {
                        const char *ok_s = hub_vita_confirm_is_circle() ? "○" : "×";
                        const char *bk_s = hub_vita_confirm_is_circle() ? "×" : "○";
                        if (lang == SWITCH_MENU_LANG_ZH)
                            snprintf(page.status, sizeof(page.status),
                                     "确认：%s？再按 %s 应用，按 %s 取消", act_name, ok_s, bk_s);
                        else if (lang == SWITCH_MENU_LANG_JA)
                            snprintf(page.status, sizeof(page.status),
                                     "確認：%s？もう一度 %s で適用、%s でキャンセル", act_name, ok_s, bk_s);
                        else
                            snprintf(page.status, sizeof(page.status),
                                     "Confirm: %s? Press %s again to apply, %s to cancel", act_name, ok_s, bk_s);
                    }
#elif defined(ALICEHUB_LINUX)
                    if (lang == SWITCH_MENU_LANG_ZH)
                        snprintf(page.status, sizeof(page.status),
                                 "确认：%s？再按 Enter/A 应用，按 Esc/B 取消", act_name);
                    else if (lang == SWITCH_MENU_LANG_JA)
                        snprintf(page.status, sizeof(page.status),
                                 "確認：%s？もう一度 Enter/A で適用、Esc/B でキャンセル", act_name);
                    else
                        snprintf(page.status, sizeof(page.status),
                                 "Confirm: %s? Press Enter/A again to apply, Esc/B to cancel", act_name);
#else
                    if (lang == SWITCH_MENU_LANG_ZH)
                        snprintf(page.status, sizeof(page.status),
                                 "确认：%s？再按 A 应用，按 B 取消", act_name);
                    else if (lang == SWITCH_MENU_LANG_JA)
                        snprintf(page.status, sizeof(page.status),
                                 "確認：%s？もう一度 A で適用、B でキャンセル", act_name);
                    else
                        snprintf(page.status, sizeof(page.status),
                                 "Confirm: %s? Press A again to apply, B to cancel", act_name);
#endif
                    redraw_dirty = true;
                } else if (edge & ACCEPT) {
                    int action = row->action;
                    bool close_after = row->close_after;
                    clear_confirm(&page);
                    page.status[0] = 0;
                    menu->activate(context, action, (edge & LEFT) ? -1 : ((edge & RIGHT) ? 1 : 0), page.status);
                    if (close_after)
                        closing = true;
                    data_dirty = true;
                    redraw_dirty = true;
                }
            } else {
                int action = row->action;
                bool close_after = row->close_after;
                clear_confirm(&page);
                page.status[0] = 0;
                if (action == MENU_RESUME) {
                    closing = true;
                } else if (action == MENU_MODIFIERS || action == MENU_QUICKSAVE || action == MENU_AUDIO_MIXER ||
                           action == MENU_TYPOGRAPHY || action == MENU_LIVE_EDIT ||
                           action == MENU_AI_TRANSLATE || action == MENU_ORDER) {
                    parent_focus = page.focus;
                    parent_top = page.top;
                    SwitchMenuPage next_kind = SWITCH_MENU_PAGE_MODIFIERS;
                    if (action == MENU_QUICKSAVE) next_kind = SWITCH_MENU_PAGE_QUICKSAVE;
                    else if (action == MENU_AUDIO_MIXER) next_kind = SWITCH_MENU_PAGE_AUDIO_MIXER;
                    else if (action == MENU_TYPOGRAPHY) next_kind = SWITCH_MENU_PAGE_TYPOGRAPHY;
                    else if (action == MENU_LIVE_EDIT) next_kind = SWITCH_MENU_PAGE_LIVE_EDIT;
                    else if (action == MENU_AI_TRANSLATE) next_kind = SWITCH_MENU_PAGE_AI_TRANSLATE;
                    else if (action == MENU_ORDER) next_kind = SWITCH_MENU_PAGE_MENU_ORDER;
                    bool use_qs_picker = (next_kind == SWITCH_MENU_PAGE_QUICKSAVE) &&
                                         menu->quicksave_slots && menu->quicksave_action;
                    if (use_qs_picker)
                        invalidate_thumb_cache();
                    page = (MenuPage){.kind = next_kind, .qs_picker = use_qs_picker};
                    data_dirty = true;
                } else if (action == MENU_ORDER_RESET) {
                    menu_order_reset();
                    snprintf(page.status, sizeof(page.status), "%s",
                             switch_menu_tr_lang(lang,
                                                 "已恢复默认菜单顺序。",
                                                 "メニュー順を初期状態に戻しました。",
                                                 "Menu order reset to default."));
                    data_dirty = true;
                } else if (action <= MENU_ORDER_ITEM_BASE && action > MENU_ORDER_ITEM_BASE - MENU_SECTION_COUNT) {
                    int pos = MENU_ORDER_ITEM_BASE - action;
                    int dir = (edge & LEFT) ? -1 : 1;
                    int target = pos + dir;
                    if (target >= 0 && target < MENU_SECTION_COUNT) {
                        int order[MENU_SECTION_COUNT];
                        (void)menu_order_load(order);
                        int tmp_sec = order[pos];
                        order[pos] = order[target];
                        order[target] = tmp_sec;
                        if (menu_order_save(order)) {
                            page.focus = (size_t)target;
                            if (page.focus < page.top)
                                page.top = page.focus;
                            else if (page.focus >= page.top + VISIBLE_ROWS)
                                page.top = page.focus - VISIBLE_ROWS + 1;
                            snprintf(page.status, sizeof(page.status), "%s",
                                     switch_menu_tr_lang(lang,
                                                         "菜单顺序已保存。",
                                                         "メニュー順を保存しました。",
                                                         "Menu order saved."));
                        }
                        data_dirty = true;
                    }
                } else if (action == MENU_CAPTURE) {
                    char cap_path[SWITCH_MENU_STATUS] = {0};
                    if (switch_menu_capture(menu, context, cap_path, sizeof(cap_path))) {
                        if (lang == SWITCH_MENU_LANG_ZH)
                            snprintf(page.status, sizeof(page.status), "已保存截图：%.130s", cap_path);
                        else if (lang == SWITCH_MENU_LANG_JA)
                            snprintf(page.status, sizeof(page.status), "保存しました：%.130s", cap_path);
                        else
                            snprintf(page.status, sizeof(page.status), "Saved: %.145s", cap_path);
                    } else {
#ifdef ALICEHUB_LINUX
                        snprintf(page.status, sizeof(page.status), "%s",
                                 switch_menu_tr_lang(lang,
                                                     "无法保存截图。",
                                                     "スクリーンショットを保存できませんでした。",
                                                     "Couldn't save screenshot."));
#else
                        snprintf(page.status, sizeof(page.status), "%s",
                                 switch_menu_tr_lang(lang,
                                                     "无法保存截图到 SD 卡。",
                                                     "SD カードにスクリーンショットを保存できませんでした。",
                                                     "Couldn't save screenshot to SD."));
#endif
                    }
                } else {
                    menu->activate(context, action, (edge & LEFT) ? -1 : ((edge & RIGHT) ? 1 : 0), page.status);
                    if (close_after)
                        closing = true;
                    data_dirty = true;
                }
                redraw_dirty = true;
            }
        }
    }
    open_held = (input.keys & OPEN) != 0;
done:
    end_menu_lang_session();
    invalidate_thumb_cache();
    end_menu_lang_session();
#ifdef SDL_MAJOR_VERSION
    reset_sdl_texture();
    menu_session_active = false;
#endif
    if (shown)
        switch_controls_release_touch();
    last_poll_ms = monotonic_ms();
    return shown;
}

enum { DIALOG_HIT_NONE = 0, DIALOG_HIT_CANCEL = 1, DIALOG_HIT_OK = 2 };

typedef struct {
    bool window_dirty;
    bool input_ready;
    bool ok_only;
    SDL_Rect cancel_rc;
    SDL_Rect ok_rc;
    int pressed_hit;
    int tapped_hit;
    int hover_hit;
} DialogEventState;

#ifdef SDL_MAJOR_VERSION
static bool rect_contains_pt(const SDL_Rect *r, int x, int y)
{
    return r->w > 0 && r->h > 0 && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static int dialog_hit_test(const DialogEventState *st, int px, int py)
{
    if (rect_contains_pt(&st->ok_rc, px, py))
        return DIALOG_HIT_OK;
    if (!st->ok_only && rect_contains_pt(&st->cancel_rc, px, py))
        return DIALOG_HIT_CANCEL;
    return DIALOG_HIT_NONE;
}

static bool map_point_in_letterbox(int px, int py, int area_w, int area_h,
                                   int content_w, int content_h, int *cx_out, int *cy_out)
{
    if (area_w <= 0 || area_h <= 0 || content_w <= 0 || content_h <= 0)
        return false;
    int dst_w = area_w;
    int dst_h = (int)((long long)area_w * content_h / content_w);
    if (dst_h > area_h) {
        dst_h = area_h;
        dst_w = (int)((long long)area_h * content_w / content_h);
    }
    if (dst_w <= 0 || dst_h <= 0)
        return false;
    int dst_x = (area_w - dst_w) / 2;
    int dst_y = (area_h - dst_h) / 2;
    if (px < dst_x || px >= dst_x + dst_w || py < dst_y || py >= dst_y + dst_h)
        return false;
    *cx_out = (int)((long long)(px - dst_x) * content_w / dst_w);
    *cy_out = (int)((long long)(py - dst_y) * content_h / dst_h);
    return true;
}

static bool map_mouse_event_to_panel(SDL_Window *win, int mx, int my, int *px_out, int *py_out)
{
    if (!win)
        return false;
    SDL_Renderer *ren = SDL_GetRenderer(win);
    if (ren) {
        int lw = 0, lh = 0;
        SDL_RenderGetLogicalSize(ren, &lw, &lh);
        if (lw > 0 && lh > 0)
            return map_point_in_letterbox(mx, my, lw, lh, PANEL_W, PANEL_H, px_out, py_out);
    }
    int ww = 0, wh = 0;
    SDL_GetWindowSize(win, &ww, &wh);
    return map_point_in_letterbox(mx, my, ww, wh, PANEL_W, PANEL_H, px_out, py_out);
}

static bool map_normalized_touch_to_panel(float nx, float ny, int *px_out, int *py_out)
{
    if (nx < 0.0f || nx > 1.0f || ny < 0.0f || ny > 1.0f)
        return false;
    SDL_Window *win = SDL_GetKeyboardFocus();
    if (!win)
        win = SDL_GetMouseFocus();
    if (win) {
        SDL_Renderer *ren = SDL_GetRenderer(win);
        if (ren) {
            int lw = 0, lh = 0;
            SDL_RenderGetLogicalSize(ren, &lw, &lh);
            if (lw > 0 && lh > 0) {
                int lx = (int)(nx * (float)lw);
                int ly = (int)(ny * (float)lh);
                return map_point_in_letterbox(lx, ly, lw, lh, PANEL_W, PANEL_H, px_out, py_out);
            }
        }
        int ww = 0, wh = 0;
        SDL_GetWindowSize(win, &ww, &wh);
        if (ww > 0 && wh > 0) {
            int wx = (int)(nx * (float)ww);
            int wy = (int)(ny * (float)wh);
            return map_point_in_letterbox(wx, wy, ww, wh, PANEL_W, PANEL_H, px_out, py_out);
        }
    }
    *px_out = (int)(nx * (float)PANEL_W);
    *py_out = (int)(ny * (float)PANEL_H);
    return true;
}
#endif

static int SDLCALL dialog_event_filter(void *userdata, SDL_Event *event)
{
    DialogEventState *st = (DialogEventState *)userdata;
#ifdef SDL_MAJOR_VERSION
    if (st && st->input_ready) {
        int px = -1, py = -1;
        if (event->type == SDL_FINGERDOWN) {
#ifdef SDL_MOUSE_TOUCHID
            if (event->tfinger.touchId == SDL_MOUSE_TOUCHID)
                return keep_engine_event(&st->window_dirty, event);
#endif
#ifdef ALICEHUB_VITA
            if (event->tfinger.touchId == 2)
                return 0;
#endif
            if (map_normalized_touch_to_panel(event->tfinger.x, event->tfinger.y, &px, &py)) {
                int hit = dialog_hit_test(st, px, py);
                st->pressed_hit = hit;
                if (hit != DIALOG_HIT_NONE)
                    st->hover_hit = hit;
            }
        } else if (event->type == SDL_FINGERUP) {
#ifdef SDL_MOUSE_TOUCHID
            if (event->tfinger.touchId == SDL_MOUSE_TOUCHID)
                return keep_engine_event(&st->window_dirty, event);
#endif
#ifdef ALICEHUB_VITA
            if (event->tfinger.touchId == 2)
                return 0;
#endif
            if (map_normalized_touch_to_panel(event->tfinger.x, event->tfinger.y, &px, &py)) {
                int hit = dialog_hit_test(st, px, py);
                if (hit != DIALOG_HIT_NONE && st->pressed_hit == hit)
                    st->tapped_hit = hit;
            }
            st->pressed_hit = DIALOG_HIT_NONE;
        } else if (event->type == SDL_MOUSEBUTTONDOWN && event->button.button == SDL_BUTTON_LEFT) {
#ifdef SDL_TOUCH_MOUSEID
            if (event->button.which == SDL_TOUCH_MOUSEID)
                return keep_engine_event(&st->window_dirty, event);
#endif
            SDL_Window *win = SDL_GetWindowFromID(event->button.windowID);
            if (map_mouse_event_to_panel(win, event->button.x, event->button.y, &px, &py)) {
                int hit = dialog_hit_test(st, px, py);
                st->pressed_hit = hit;
                if (hit != DIALOG_HIT_NONE)
                    st->hover_hit = hit;
            }
        } else if (event->type == SDL_MOUSEBUTTONUP && event->button.button == SDL_BUTTON_LEFT) {
#ifdef SDL_TOUCH_MOUSEID
            if (event->button.which == SDL_TOUCH_MOUSEID)
                return keep_engine_event(&st->window_dirty, event);
#endif
            SDL_Window *win = SDL_GetWindowFromID(event->button.windowID);
            if (map_mouse_event_to_panel(win, event->button.x, event->button.y, &px, &py)) {
                int hit = dialog_hit_test(st, px, py);
                if (hit != DIALOG_HIT_NONE && st->pressed_hit == hit)
                    st->tapped_hit = hit;
            }
            st->pressed_hit = DIALOG_HIT_NONE;
        }
    }
#endif
    return keep_engine_event(st ? &st->window_dirty : NULL, event);
}

static void draw_dialog(SDL_Surface *panel, FT_Face face,
                        const char *title, const char *message,
                        const char *ok_label, const char *cancel_label,
                        bool ok_only, bool select_ok,
                        const SDL_Rect *cancel_rc, const SDL_Rect *ok_rc,
                        SwitchMenuLang lang)
{
    Uint32 accent = rm_engine_accent();
    rm_ambient_bg(panel, accent);

    rm_gradient_rounded(panel, 0, 0, PANEL_W, 62, 0, 0x171D30u, 0x111624u, 240u);
    rm_gradient_h_tri(panel, 0, 62, PANEL_W, 2, accent, 0x8FA6FFu, 0x4CC3FFu);
    rm_fill_rounded(panel, 28, 12, 3, 10, 1, accent, 255u);
    text(panel, face, 36, 21, 460, 12, 0x99A5C4u, "ALICEHUB");
    text(panel, face, 28, 50, 500, 23, 0xf5f7ffu,
         (title && *title)
             ? title
             : (ok_only ? switch_menu_tr_lang(lang, "提示", "お知らせ", "Notice")
                        : switch_menu_tr_lang(lang, "确认", "確認", "Confirm")));
    rm_engine_badge(panel, face, 614, 20, accent);

    rm_shadow(panel, 28, 78, 584, 174, 14, 8, 4, 105u);
    rm_gradient_rounded(panel, 28, 78, 584, 174, 14, 0x1C2338u, 0x141928u, 255u);
    rm_fill_rounded(panel, 44, 79, 552, 1, 0, 0xFFFFFFu, 34u);
    rm_stroke_rounded(panel, 28, 78, 584, 174, 14, 1, 0x334062u, 205u);
    text_wrapped(panel, face, 46, 112, 548, 28, 5, 19, 0xf5f7ffu, message ? message : "");

    if (!ok_only) {
        bool cancel_sel = !select_ok;
        if (cancel_sel)
            rm_shadow(panel, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h, 12, 6, 3, 115u);
        rm_gradient_rounded(panel, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h, 12,
                            cancel_sel ? 0x3A5EA0u : 0x202840u,
                            cancel_sel ? 0x264174u : 0x171D30u, 255u);
        rm_stroke_rounded(panel, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h, 12,
                          cancel_sel ? 2 : 1, cancel_sel ? 0x9BBFFFu : 0x3A4A6Cu, 235u);
        text_centered(panel, face, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h,
                      18, 0xf5f7ffu,
                      (cancel_label && *cancel_label)
                          ? cancel_label
                          : switch_menu_tr_lang(lang, "取消", "キャンセル", "Cancel"));
    }

    if (select_ok)
        rm_shadow(panel, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h, 12, 6, 3, 120u);
    rm_gradient_rounded(panel, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h, 12,
                        select_ok ? 0x94A8FFu : 0x202840u,
                        select_ok ? 0x6F86F0u : 0x171D30u, 255u);
    rm_stroke_rounded(panel, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h, 12,
                      select_ok ? 2 : 1, select_ok ? 0xD4DFFFu : 0x3A4A6Cu, 235u);
    text_centered(panel, face, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h,
                  18, select_ok ? 0x0B0F1Cu : 0xf5f7ffu,
                  (ok_label && *ok_label)
                      ? ok_label
                      : switch_menu_tr_lang(lang, "确定", "OK", "OK"));

    rm_fill_rounded(panel, 0, 326, PANEL_W, 1, 0, 0xFFFFFFu, 28u);
    rm_gradient_rounded(panel, 0, 327, PANEL_W, PANEL_H - 327, 0, 0x131724u, 0x0D1018u, 255u);
#ifdef ALICEHUB_VITA
    {
        const char *ok_s = hub_vita_confirm_is_circle() ? "○" : "×";
        const char *bk_s = hub_vita_confirm_is_circle() ? "×" : "○";
        char foot[160];
        if (ok_only) {
            snprintf(foot, sizeof(foot),
                     switch_menu_tr_lang(lang,
                                         "%s: 确定    %s: 关闭    触屏: 点击按钮",
                                         "%s: OK    %s: 閉じる    タッチ: ボタンをタップ",
                                         "%s: OK    %s: Close    Touch: Tap button"),
                     ok_s, bk_s);
        } else {
            snprintf(foot, sizeof(foot),
                     switch_menu_tr_lang(lang,
                                         "左/右: 选择    %s: 确认    %s: 取消    触屏: 点击按钮",
                                         "左右: 選択    %s: 決定    %s: キャンセル    タッチ: ボタンをタップ",
                                         "Left/Right: Select    %s: Confirm    %s: Cancel    Touch: Tap button"),
                     ok_s, bk_s);
        }
        text(panel, face, 28, 347, 612, 14, 0xb7c3d9u, foot);
    }
#elif defined(ALICEHUB_LINUX)
    text(panel, face, 28, 347, 612, 13, 0xb7c3d9u,
         ok_only
             ? switch_menu_tr_lang(lang,
                                   "Enter/A: 确定   Esc/B: 关闭   点击: 按钮",
                                   "Enter/A: OK   Esc/B: 閉じる   クリック: ボタン",
                                   "Enter/A: OK   Esc/B: Close   Click: Button")
             : switch_menu_tr_lang(lang,
                                   "左/右: 选择   Enter/A: 确认   Esc/B: 取消   点击: 按钮",
                                   "左右: 選択   Enter/A: 決定   Esc/B: キャンセル   クリック: ボタン",
                                   "Left/Right: Select   Enter/A: Confirm   Esc/B: Cancel   Click: Button"));
#else
    text(panel, face, 28, 347, 612, 14, 0xb7c3d9u,
         ok_only
             ? switch_menu_tr_lang(lang,
                                   "A / B: 确定    触屏: 点击按钮",
                                   "A / B: OK    タッチ: ボタンをタップ",
                                   "A / B: OK    Touch: Tap button")
             : switch_menu_tr_lang(lang,
                                   "左/右: 选择    A: 确认    B: 取消    触屏: 点击按钮",
                                   "左右: 選択    A: 決定    B: キャンセル    タッチ: ボタンをタップ",
                                   "Left/Right: Select    A: Confirm    B: Cancel    Touch: Tap button"));
#endif
}

static bool run_modal_dialog(const SwitchMenu *menu, void *context,
                             const char *title, const char *message,
                             const char *ok_label, const char *cancel_label,
                             bool ok_only, bool *confirmed_out)
{
    if (confirmed_out)
        *confirmed_out = false;
    if (!menu || !menu->present || switch_menu_lifecycle_pending())
        return false;
    sync_switch_system_language();
    SwitchMenuLang lang = begin_menu_lang_session();
    if (!ensure_menu_font(menu->font)) {
        end_menu_lang_session();
        return false;
    }
    FT_Face face = menu_cache.face;
    if (!menu_cache.panel)
        menu_cache.panel = SDL_CreateRGBSurfaceWithFormat(0, PANEL_W, PANEL_H, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *panel = menu_cache.panel;
    if (!panel) {
        end_menu_lang_session();
        return false;
    }

    bool shown = false;
    bool confirmed = false;
#ifdef SDL_MAJOR_VERSION
    menu_session_active = true;
#endif

    DialogEventState ev_state = {0};
    ev_state.ok_only = ok_only;
    if (ok_only) {
        ev_state.ok_rc = (SDL_Rect){208, 268, 224, 46};
    } else {
        ev_state.cancel_rc = (SDL_Rect){76, 268, 224, 46};
        ev_state.ok_rc = (SDL_Rect){340, 268, 224, 46};
    }

    bool select_ok = true;
    bool input_ready = false;
    bool dirty = true;
    bool closing = false;
    unsigned previous = read_input(true).keys;

    while (!switch_menu_lifecycle_pending()) {
        if (dirty && !closing) {
            draw_dialog(panel, face, title, message, ok_label, cancel_label,
                        ok_only, select_ok, &ev_state.cancel_rc, &ev_state.ok_rc, lang);
            if (!menu->present(context, panel))
                break;
            shown = true;
            dirty = false;
        }
        SDL_Delay(16);
        SDL_PumpEvents();
        ev_state.window_dirty = false;
        ev_state.input_ready = input_ready && !closing;
        ev_state.tapped_hit = DIALOG_HIT_NONE;
        ev_state.hover_hit = DIALOG_HIT_NONE;
        SDL_FilterEvents(dialog_event_filter, &ev_state);
        if (ev_state.window_dirty && !closing)
            dirty = true;

        MenuInput input = read_input(true);
        if (switch_menu_lifecycle_pending())
            break;
        if (closing) {
            if (input.neutral)
                break;
            continue;
        }
        if (!input_ready) {
            input_ready = input.neutral;
            previous = input.keys;
            continue;
        }

        if (ev_state.hover_hit == DIALOG_HIT_OK && !select_ok) {
            select_ok = true;
            dirty = true;
        } else if (ev_state.hover_hit == DIALOG_HIT_CANCEL && select_ok && !ok_only) {
            select_ok = false;
            dirty = true;
        }
        if (ev_state.tapped_hit == DIALOG_HIT_OK) {
            confirmed = true;
            closing = true;
            continue;
        }
        if (ev_state.tapped_hit == DIALOG_HIT_CANCEL && !ok_only) {
            confirmed = false;
            closing = true;
            continue;
        }

        unsigned edge = input.keys & ~previous;
        previous = input.keys;
        if (!edge)
            continue;
        if (ok_only) {
            if (edge & (ACCEPT | BACK)) {
                confirmed = true;
                closing = true;
            }
            continue;
        }
        if (edge & BACK) {
            confirmed = false;
            closing = true;
        } else if (edge & LEFT) {
            if (select_ok) {
                select_ok = false;
                dirty = true;
            }
        } else if (edge & RIGHT) {
            if (!select_ok) {
                select_ok = true;
                dirty = true;
            }
        } else if (edge & (UP | DOWN)) {
            select_ok = !select_ok;
            dirty = true;
        } else if (edge & ACCEPT) {
            confirmed = select_ok;
            closing = true;
        }
    }

    end_menu_lang_session();
#ifdef SDL_MAJOR_VERSION
    reset_sdl_texture();
    menu_session_active = false;
#endif
    if (shown)
        switch_controls_release_touch();
    if (confirmed_out)
        *confirmed_out = confirmed;
    return shown;
}

bool switch_menu_confirm_dialog(const SwitchMenu *menu, void *context,
                                const char *title, const char *message,
                                const char *ok_label, const char *cancel_label,
                                bool *confirmed_out)
{
    return run_modal_dialog(menu, context, title, message, ok_label, cancel_label, false, confirmed_out);
}

bool switch_menu_info_dialog(const SwitchMenu *menu, void *context,
                             const char *title, const char *message,
                             const char *ok_label)
{
    return run_modal_dialog(menu, context, title, message, ok_label, NULL, true, NULL);
}
