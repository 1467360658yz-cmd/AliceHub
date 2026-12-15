#include "runtime_menu.h"
#include "runtime_capture.h"
#include "controller_runtime.h"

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

enum { PANEL_W = 640, PANEL_H = 360, VISIBLE_ROWS = 6 };
enum {
    MENU_RESUME = -1,
    MENU_CAPTURE = -2,
    MENU_MODIFIERS = -3,
    MENU_QUICKSAVE = -4,
    MENU_AUDIO_MIXER = -5,
};
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, ACCEPT = 16, BACK = 32, OPEN = 64 };

typedef struct {
    SwitchMenuPage kind;
    size_t focus;
    size_t top;
    bool confirm_armed;
    int confirm_action;
    char status[SWITCH_MENU_STATUS];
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
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_A))
            *keys_out |= ACCEPT;
        if (SDL_GameControllerGetButton(c, SDL_CONTROLLER_BUTTON_B))
            *keys_out |= BACK;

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
        }
    }
    bool neutral = capture_input && !gc_held && !keys && !SDL_GetMouseState(NULL, NULL);
    if (neutral && key) {
        for (int i = 0; i < num_keys && neutral; ++i)
            neutral = !key[i];
        for (int i = 0, m = SDL_GetNumTouchDevices(); i < m && neutral; ++i)
            neutral = SDL_GetNumTouchFingers(SDL_GetTouchDevice(i)) <= 0;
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
        chord = HidNpadButton_LeftSL | HidNpadButton_LeftSR;
    } else if (style == HidNpadStyleTag_NpadJoyRight) {
        up = HidNpadButton_StickRLeft;
        down = HidNpadButton_StickRRight;
        left = HidNpadButton_StickRDown;
        right = HidNpadButton_StickRUp;
        accept = HidNpadButton_A;
        back = HidNpadButton_X;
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

static void fill(SDL_Surface *panel, int x, int y, int w, int h, Uint32 rgb)
{
    SDL_Rect rect = {x, y, w, h};
    SDL_FillRect(panel, &rect, SDL_MapRGBA(panel->format, rgb >> 16, rgb >> 8, rgb, 255));
}

static void fill_border(SDL_Surface *panel, int x, int y, int w, int h, int b, Uint32 rgb)
{
    fill(panel, x, y, w, b, rgb);
    fill(panel, x, y + h - b, w, b, rgb);
    fill(panel, x, y, b, h, rgb);
    fill(panel, x + w - b, y, b, h, rgb);
}

enum { MENU_GLYPH_CACHE_SIZE = 512, MENU_MAX_FALLBACK_FACES = 6 };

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
    char font_key[256];
    int pixel_size;
    SDL_Surface *panel;
    MenuCachedGlyph *glyphs;
#ifndef ALICEHUB_LINUX
    bool shared_open;
#endif
    bool atexit_registered;
} MenuRenderCache;

static MenuRenderCache menu_cache;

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
}

static void add_fallback_face(FT_Face fb)
{
    if (!fb)
        return;
    if (fb == menu_cache.face)
        return;
    for (size_t i = 0; i < menu_cache.nr_fallbacks; ++i) {
        if (menu_cache.fallbacks[i] == fb)
            return;
    }
    if (menu_cache.nr_fallbacks >= MENU_MAX_FALLBACK_FACES) {
        FT_Done_Face(fb);
        return;
    }
    menu_cache.fallbacks[menu_cache.nr_fallbacks] = fb;
    menu_cache.fallback_pixel_sizes[menu_cache.nr_fallbacks] = 0;
    menu_cache.nr_fallbacks++;
}

static void cleanup_menu_cache(void)
{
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

static bool ensure_menu_font(const char *requested_font)
{
    const char *key = requested_font ? requested_font : "";
    if (menu_cache.library && menu_cache.face && !strcmp(menu_cache.font_key, key))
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
    if (requested_font && hub_asset_path(font_path, requested_font))
        FT_New_Face(menu_cache.library, font_path, 0, &face);
    if (!face && hub_asset_path(font_path, "fonts/VL-Gothic-Regular.ttf"))
        FT_New_Face(menu_cache.library, font_path, 0, &face);
    if (!face && hub_asset_path(font_path, "fonts/MTLc3m.ttf"))
        FT_New_Face(menu_cache.library, font_path, 0, &face);
    if (!face) {
        static const char *const fallbacks[] = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc",
        };
        for (size_t i = 0; !face && i < SDL_arraysize(fallbacks); ++i)
            FT_New_Face(menu_cache.library, fallbacks[i], 0, &face);
    }
#else
    if (requested_font)
        FT_New_Face(menu_cache.library, requested_font, 0, &face);
    if (!face && requested_font && !strncmp(requested_font, "romfs:/fonts/", 13)) {
        char sd_font[256];
        int n = snprintf(sd_font, sizeof(sd_font),
                         "sdmc:/switch/alicehub/assets/fonts/%s", requested_font + 13);
        if (n > 0 && (size_t)n < sizeof(sd_font))
            FT_New_Face(menu_cache.library, sd_font, 0, &face);
    }
    if (!face) {
        static const char *const fallbacks[] = {
            "sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf",
            "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
            "sdmc:/switch/alicehub/assets/fonts/HanaMinA.ttf",
            "romfs:/fonts/mincho.ttf",
        };
        for (size_t i = 0; !face && i < SDL_arraysize(fallbacks); ++i)
            FT_New_Face(menu_cache.library, fallbacks[i], 0, &face);
    }
    if (!face) {
        if (!menu_cache.shared_open && R_SUCCEEDED(plInitialize(PlServiceType_User)))
            menu_cache.shared_open = true;
        if (menu_cache.shared_open) {
            for (int i = 0; !face && i < PlSharedFontType_Total; ++i) {
                PlFontData font;
                if (R_SUCCEEDED(plGetSharedFontByType(&font, i)))
                    FT_New_Memory_Face(menu_cache.library, font.address, font.size, 0, &face);
            }
        }
    }
#endif
    if (!face)
        return false;
    menu_cache.face = face;
    snprintf(menu_cache.font_key, sizeof(menu_cache.font_key), "%s", key);

    /* Load CJK fallback faces so UTF-8 Chinese/Japanese dialogs render without missing glyphs. */
#ifdef ALICEHUB_LINUX
    {
        char fb_path[HUB_PATH_SIZE];
        static const char *const rel_cjk[] = {
            "fonts/MTLc3m.ttf",
            "fonts/HanaMinA.ttf",
        };
        for (size_t i = 0; i < SDL_arraysize(rel_cjk); ++i) {
            if (hub_asset_path(fb_path, rel_cjk[i])) {
                FT_Face fb = NULL;
                if (FT_New_Face(menu_cache.library, fb_path, 0, &fb) == 0 && fb)
                    add_fallback_face(fb);
            }
        }
        static const char *const sys_cjk[] = {
            "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
            "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
            "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        };
        for (size_t i = 0; i < SDL_arraysize(sys_cjk) && menu_cache.nr_fallbacks < MENU_MAX_FALLBACK_FACES; ++i) {
            FT_Face fb = NULL;
            if (FT_New_Face(menu_cache.library, sys_cjk[i], 0, &fb) == 0 && fb)
                add_fallback_face(fb);
        }
    }
#else
    if (!menu_cache.shared_open && R_SUCCEEDED(plInitialize(PlServiceType_User)))
        menu_cache.shared_open = true;
    if (menu_cache.shared_open) {
#ifdef SDL_MAJOR_VERSION
        static const int shared_order[] = {
            PlSharedFontType_ChineseSimplified,
            PlSharedFontType_ExtChineseSimplified,
            PlSharedFontType_Standard,
            PlSharedFontType_ChineseTraditional,
            PlSharedFontType_KO,
        };
        for (size_t i = 0; i < SDL_arraysize(shared_order); ++i) {
            PlFontData font;
            FT_Face fb = NULL;
            if (R_SUCCEEDED(plGetSharedFontByType(&font, shared_order[i])) &&
                FT_New_Memory_Face(menu_cache.library, font.address, font.size, 0, &fb) == 0 && fb)
                add_fallback_face(fb);
        }
#else
        for (int i = 0; i < PlSharedFontType_Total; ++i) {
            PlFontData font;
            FT_Face fb = NULL;
            if (R_SUCCEEDED(plGetSharedFontByType(&font, i)) &&
                FT_New_Memory_Face(menu_cache.library, font.address, font.size, 0, &fb) == 0 && fb)
                add_fallback_face(fb);
        }
#endif
    }
    if (menu_cache.nr_fallbacks == 0) {
        static const char *const sd_cjk[] = {
            "sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf",
            "sdmc:/switch/alicehub/assets/fonts/HanaMinA.ttf",
        };
        for (size_t i = 0; i < SDL_arraysize(sd_cjk); ++i) {
            FT_Face fb = NULL;
            if (FT_New_Face(menu_cache.library, sd_cjk[i], 0, &fb) == 0 && fb)
                add_fallback_face(fb);
        }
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
    if (FT_Load_Char(use_face, ch, FT_LOAD_RENDER))
        return NULL;
    FT_GlyphSlot glyph = use_face->glyph;
    FT_Bitmap *bmp = &glyph->bitmap;
    unsigned w = bmp->buffer && bmp->pitch >= 0 ? bmp->width : 0;
    unsigned h = bmp->buffer && bmp->pitch >= 0 ? bmp->rows : 0;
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
    for (unsigned r = 0; r < h; ++r)
        memcpy(e->bitmap + (size_t)r * w, bmp->buffer + (ptrdiff_t)r * bmp->pitch, w);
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
        if (FT_Load_Char(use_face, ch, FT_LOAD_RENDER))
            continue;
        FT_GlyphSlot glyph = use_face->glyph;
        FT_Bitmap *bmp = &glyph->bitmap;
        for (unsigned j = 0; j < bmp->rows; ++j) {
            int py = y - glyph->bitmap_top + (int)j;
            if (py < 0 || py >= panel->h)
                continue;
            Uint8 *pixels = (Uint8 *)panel->pixels + py * panel->pitch;
            for (unsigned i = 0; i < bmp->width; ++i) {
                int px = x + glyph->bitmap_left + (int)i;
                if (px < 0 || px >= limit)
                    continue;
                unsigned a = bmp->buffer[(ptrdiff_t)j * bmp->pitch + i];
                if (!a)
                    continue;
                for (unsigned k = 0; k < 3; ++k) {
                    Uint8 *p = &pixels[px * 4 + k];
                    unsigned color = (rgb >> (16 - 8 * k)) & 255;
                    *p = (*p * (255 - a) + color * a) / 255;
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

static size_t build_rows(const SwitchMenu *menu, void *context, SwitchMenuPage kind, SwitchMenuRow *rows)
{
    memset(rows, 0, SWITCH_MENU_ROWS * sizeof(*rows));
    if (kind == SWITCH_MENU_PAGE_MODIFIERS)
        return menu->options(context, true, rows);
    if (kind == SWITCH_MENU_PAGE_QUICKSAVE || kind == SWITCH_MENU_PAGE_AUDIO_MIXER)
        return menu->page_options ? menu->page_options(context, kind, rows) : 0;

    SwitchMenuRow probe[SWITCH_MENU_ROWS] = {0};
    bool has_quicksave = menu->page_options &&
        menu->page_options(context, SWITCH_MENU_PAGE_QUICKSAVE, probe) > 0;
    memset(probe, 0, sizeof(probe));
    bool has_audio_mixer = menu->page_options &&
        menu->page_options(context, SWITCH_MENU_PAGE_AUDIO_MIXER, probe) > 0;
    memset(probe, 0, sizeof(probe));
    bool has_modifiers = menu->options(context, true, probe) > 0;
    size_t reserve = (size_t)has_quicksave + (size_t)has_audio_mixer + (size_t)has_modifiers;

    size_t n = 0;
    rows[n++] = (SwitchMenuRow){.label = "Resume game", .action = MENU_RESUME};
#ifdef ALICEHUB_LINUX
    rows[n++] = (SwitchMenuRow){.label = "Save screenshot", .action = MENU_CAPTURE};
#else
    rows[n++] = (SwitchMenuRow){.label = "Save screenshot to SD", .action = MENU_CAPTURE};
#endif
    SwitchMenuRow extra[SWITCH_MENU_ROWS] = {0};
    size_t count = menu->options(context, false, extra);
    size_t limit = reserve < SWITCH_MENU_ROWS ? SWITCH_MENU_ROWS - reserve : 0;
    for (size_t i = 0; i < count && n < limit; ++i)
        rows[n++] = extra[i];
    if (has_quicksave && n < SWITCH_MENU_ROWS)
        rows[n++] = (SwitchMenuRow){.label = "Quick save", .action = MENU_QUICKSAVE};
    if (has_audio_mixer && n < SWITCH_MENU_ROWS)
        rows[n++] = (SwitchMenuRow){.label = "Audio mixer", .action = MENU_AUDIO_MIXER};
    if (has_modifiers && n < SWITCH_MENU_ROWS)
        rows[n++] = (SwitchMenuRow){.label = "Live modifiers", .action = MENU_MODIFIERS};
    return n;
}

static const char *page_title(SwitchMenuPage kind)
{
    switch (kind) {
    case SWITCH_MENU_PAGE_MODIFIERS:
        return "Live modifiers";
    case SWITCH_MENU_PAGE_QUICKSAVE:
        return "Quick save";
    case SWITCH_MENU_PAGE_AUDIO_MIXER:
        return "Audio mixer";
    case SWITCH_MENU_PAGE_MAIN:
    default:
        return "Game menu";
    }
}

static void draw(SDL_Surface *panel, FT_Face face, const MenuPage *page,
                 const SwitchMenuRow *rows, size_t count)
{
    fill(panel, 0, 0, PANEL_W, PANEL_H, 0x111827);
    fill(panel, 0, 0, PANEL_W, 72, 0x18233a);
    text(panel, face, 28, 25, 612, 14, 0x93ace0, "ALICEHUB  /  " ALICEHUB_ENGINE);
    text(panel, face, 28, 56, 612, 27, 0xf5f7ff, page_title(page->kind));
    for (size_t i = page->top; i < count && i < page->top + VISIBLE_ROWS; ++i) {
        int y = 82 + (int)(i - page->top) * 36;
        bool armed = row_is_armed(page, rows, count, i);
        Uint32 bg = armed ? 0x5c3818 : (i == page->focus ? 0x2a4777 : 0x1a2538);
        const char *val = armed ? "[A] Confirm" : rows[i].value;
        Uint32 val_color = armed ? 0xffd27d : 0xafcdfd;
        fill(panel, 22, y, 590, 32, bg);
        text(panel, face, 34, y + 22, 464, 19, 0xf5f7ff, rows[i].label);
        text(panel, face, 470, y + 22, 600, 17, val_color, val);
    }
    if (count > VISIBLE_ROWS) {
        int thumb = VISIBLE_ROWS * 212 / (int)count;
        fill(panel, 619, 82, 3, 212, 0x273650);
        fill(panel, 619, 82 + (212 - thumb) * (int)page->top / (int)(count - VISIBLE_ROWS),
             3, thumb, 0x8daef0);
    }
    text(panel, face, 28, 321, 612, 13, page->confirm_armed ? 0xffd27d : 0xb7d5ff, page->status);
#ifdef ALICEHUB_LINUX
    text(panel, face, 28, 346, 612, 14, 0xb7c3d9,
         page->confirm_armed ?
         "Enter/A: Confirm   Esc/B: Cancel   Arrows/D-pad: Cancel & Move" :
         "Arrows/D-pad: Move   Enter/A: Select   Esc/B: Back   F1/L+R: Close");
#else
    text(panel, face, 28, 346, 612, 15, 0xb7c3d9,
         page->confirm_armed ?
         "A: Confirm    B: Cancel    Up/Down: Cancel & Move" :
         "Up/Down: Move    Left/Right: Adjust    A: Select    B: Back");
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

#ifdef ALICEHUB_DESKTOP_POSIX
void alicehub_desktop_visibility_poll(void); /* cmake/linux/game_modifier_posix.c */
#endif

bool switch_menu_poll(const SwitchMenu *menu, void *context)
{
#ifdef ALICEHUB_DESKTOP_POSIX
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

    if (!ensure_menu_font(menu->font))
        return false;
    FT_Face face = menu_cache.face;
    if (!menu_cache.panel)
        menu_cache.panel = SDL_CreateRGBSurfaceWithFormat(0, PANEL_W, PANEL_H, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *panel = menu_cache.panel;
    bool shown = false;
    if (!panel)
        goto done;
#ifdef SDL_MAJOR_VERSION
    menu_session_active = true;
#endif

    MenuPage page = {0};
    SwitchMenuRow rows[SWITCH_MENU_ROWS] = {0};
    size_t count = 0, parent_focus = 0, parent_top = 0;
    bool input_ready = false, dirty = true, closing = false;
    unsigned previous = input.keys;
    while (!switch_menu_lifecycle_pending()) {
        if (dirty && !closing) {
            count = build_rows(menu, context, page.kind, rows);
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
            draw(panel, face, &page, rows, count);
            if (!menu->present(context, panel))
                break;
            shown = true;
            dirty = false;
        }
        SDL_Delay(16);
        SDL_PumpEvents();
        bool window_dirty = false;
        SDL_FilterEvents(keep_engine_event, &window_dirty);
        if (window_dirty && !closing)
            dirty = true;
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
            closing = true;
        } else if (edge & BACK) {
            if (page.confirm_armed) {
                clear_confirm(&page);
                snprintf(page.status, sizeof(page.status), "Cancelled.");
                dirty = true;
            } else if (page.kind == SWITCH_MENU_PAGE_MAIN) {
                closing = true;
            } else {
                page = (MenuPage){.kind = SWITCH_MENU_PAGE_MAIN, .focus = parent_focus, .top = parent_top};
                dirty = true;
            }
        } else if (edge & UP) {
            if (page.confirm_armed) {
                clear_confirm(&page);
                page.status[0] = 0;
                dirty = true;
            }
            if (page.focus > 0) {
                if (--page.focus < page.top)
                    --page.top;
                dirty = true;
            }
        } else if (edge & DOWN) {
            if (page.confirm_armed) {
                clear_confirm(&page);
                page.status[0] = 0;
                dirty = true;
            }
            if (page.focus + 1 < count) {
                if (++page.focus >= page.top + VISIBLE_ROWS)
                    ++page.top;
                dirty = true;
            }
        } else if (count && ((edge & ACCEPT) || ((edge & (LEFT | RIGHT)) && rows[page.focus].adjustable))) {
            const SwitchMenuRow *row = &rows[page.focus];
            if (row->confirm) {
                if (!row_is_armed(&page, rows, count, page.focus)) {
                    page.confirm_armed = true;
                    page.confirm_action = row->action;
#ifdef ALICEHUB_LINUX
                    snprintf(page.status, sizeof(page.status),
                             "Confirm: %s? Press Enter/A again to apply, Esc/B to cancel",
                             row->label ? row->label : "action");
#else
                    snprintf(page.status, sizeof(page.status),
                             "Confirm: %s? Press A again to apply, B to cancel",
                             row->label ? row->label : "action");
#endif
                    dirty = true;
                } else if (edge & ACCEPT) {
                    int action = row->action;
                    bool close_after = row->close_after;
                    clear_confirm(&page);
                    page.status[0] = 0;
                    menu->activate(context, action, (edge & LEFT) ? -1 : 1, page.status);
                    if (close_after)
                        closing = true;
                    dirty = true;
                }
            } else {
                int action = row->action;
                bool close_after = row->close_after;
                clear_confirm(&page);
                page.status[0] = 0;
                if (action == MENU_RESUME) {
                    closing = true;
                } else if (action == MENU_MODIFIERS || action == MENU_QUICKSAVE || action == MENU_AUDIO_MIXER) {
                    parent_focus = page.focus;
                    parent_top = page.top;
                    SwitchMenuPage next_kind = action == MENU_QUICKSAVE
                        ? SWITCH_MENU_PAGE_QUICKSAVE
                        : (action == MENU_AUDIO_MIXER ? SWITCH_MENU_PAGE_AUDIO_MIXER : SWITCH_MENU_PAGE_MODIFIERS);
                    page = (MenuPage){.kind = next_kind};
                } else if (action == MENU_CAPTURE) {
                    if (!switch_menu_capture(menu, context, page.status, sizeof(page.status)))
#ifdef ALICEHUB_LINUX
                        snprintf(page.status, sizeof(page.status), "Couldn't save screenshot.");
#else
                        snprintf(page.status, sizeof(page.status), "Couldn't save screenshot to SD.");
#endif
                } else {
                    menu->activate(context, action, (edge & LEFT) ? -1 : 1, page.status);
                    if (close_after)
                        closing = true;
                }
                dirty = true;
            }
        }
    }
    open_held = (input.keys & OPEN) != 0;
done:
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
                        const SDL_Rect *cancel_rc, const SDL_Rect *ok_rc)
{
    fill(panel, 0, 0, PANEL_W, PANEL_H, 0x111827);
    fill(panel, 0, 0, PANEL_W, 64, 0x18233a);
    text(panel, face, 28, 22, 612, 13, 0x93ace0, "ALICEHUB  /  " ALICEHUB_ENGINE);
    text(panel, face, 28, 50, 612, 23, 0xf5f7ff,
         (title && *title) ? title : (ok_only ? "Notice" : "Confirm"));

    fill(panel, 28, 78, 584, 174, 0x162033);
    fill_border(panel, 28, 78, 584, 174, 1, 0x2b3c5a);
    text_wrapped(panel, face, 44, 112, 552, 28, 5, 20, 0xf5f7ff, message ? message : "");

    if (!ok_only) {
        bool cancel_sel = !select_ok;
        fill(panel, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h,
             cancel_sel ? 0x2a4777 : 0x1f2d45);
        fill_border(panel, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h,
                    cancel_sel ? 2 : 1, cancel_sel ? 0x8db6ff : 0x3a4e70);
        text_centered(panel, face, cancel_rc->x, cancel_rc->y, cancel_rc->w, cancel_rc->h,
                      19, 0xf5f7ff, (cancel_label && *cancel_label) ? cancel_label : "Cancel");
    }

    fill(panel, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h, select_ok ? 0x2a4777 : 0x1f2d45);
    fill_border(panel, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h,
                select_ok ? 2 : 1, select_ok ? 0x8db6ff : 0x3a4e70);
    text_centered(panel, face, ok_rc->x, ok_rc->y, ok_rc->w, ok_rc->h,
                  19, 0xf5f7ff, (ok_label && *ok_label) ? ok_label : "OK");

#ifdef ALICEHUB_LINUX
    text(panel, face, 28, 344, 612, 14, 0xb7c3d9,
         ok_only ?
         "Enter/A: OK   Esc/B: Close   Click: Button" :
         "Left/Right: Select   Enter/A: Confirm   Esc/B: Cancel   Click: Button");
#else
    text(panel, face, 28, 344, 612, 14, 0xb7c3d9,
         ok_only ?
         "A / B: OK    Touch: Tap button" :
         "Left/Right: Select    A: Confirm    B: Cancel    Touch: Tap button");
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
    if (!ensure_menu_font(menu->font))
        return false;
    FT_Face face = menu_cache.face;
    if (!menu_cache.panel)
        menu_cache.panel = SDL_CreateRGBSurfaceWithFormat(0, PANEL_W, PANEL_H, 32, SDL_PIXELFORMAT_RGBA32);
    SDL_Surface *panel = menu_cache.panel;
    if (!panel)
        return false;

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
                        ok_only, select_ok, &ev_state.cancel_rc, &ev_state.ok_rc);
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
