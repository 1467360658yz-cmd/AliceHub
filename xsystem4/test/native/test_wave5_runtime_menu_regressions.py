"""Wave 5A regression tests: Switch & Steam Deck Runtime Menu localization (zh/ja/en),
CJK FreeType font rendering, and 10-slot Quick Save picker with PNG thumbnail preview."""
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile
import unittest
import zlib


REPO = Path(__file__).resolve().parents[3]
HUB = REPO / "cmake/switch/hub"
ENGINE = REPO / "xsystem4"
XSYS35 = REPO / "xsystem35"
FONTS_DIR = ENGINE / "fonts"


def _make_png(width: int, height: int, color_type: int, rows: list[bytes],
              palette: bytes | None = None, trns: bytes | None = None,
              compress_level: int = 6) -> bytes:
    """Build a valid PNG file (color_type 0=Gray, 2=RGB, 3=Palette, 4=GrayA, 6=RGBA)."""
    def chunk(ctype: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(ctype + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + ctype + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, 8, color_type, 0, 0, 0)
    raw = b"".join(rows)
    comp = zlib.compress(raw, compress_level)
    out = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", ihdr)]
    if palette is not None:
        out.append(chunk(b"PLTE", palette))
    if trns is not None:
        out.append(chunk(b"tRNS", trns))
    # Split IDAT across 2 chunks to exercise multi-IDAT reassembly too.
    mid = max(1, len(comp) // 2)
    out.append(chunk(b"IDAT", comp[:mid]))
    if mid < len(comp):
        out.append(chunk(b"IDAT", comp[mid:]))
    out.append(chunk(b"IEND", b""))
    return b"".join(out)


def _make_solid_rgb_png(w: int, h: int, r: int, g: int, b: int, filt: int = 0,
                        compress_level: int = 6) -> bytes:
    """Create a solid RGB PNG using filter 0 (None), 1 (Sub), 2 (Up), 3 (Avg), or 4 (Paeth)."""
    raw_row = bytes([r, g, b]) * w
    rows = []
    prev = bytes(len(raw_row))
    for y in range(h):
        if filt == 0:
            rows.append(b"\x00" + raw_row)
        elif filt == 1:
            enc = bytearray(len(raw_row))
            for i in range(len(raw_row)):
                left = raw_row[i - 3] if i >= 3 else 0
                enc[i] = (raw_row[i] - left) & 0xFF
            rows.append(b"\x01" + bytes(enc))
        elif filt == 2:
            enc = bytes((raw_row[i] - prev[i]) & 0xFF for i in range(len(raw_row)))
            rows.append(b"\x02" + enc)
        elif filt == 3:
            enc = bytearray(len(raw_row))
            for i in range(len(raw_row)):
                a = raw_row[i - 3] if i >= 3 else 0
                b_v = prev[i]
                enc[i] = (raw_row[i] - ((a + b_v) >> 1)) & 0xFF
            rows.append(b"\x03" + bytes(enc))
        else:
            enc = bytearray(len(raw_row))
            for i in range(len(raw_row)):
                a = raw_row[i - 3] if i >= 3 else 0
                b_v = prev[i]
                c = prev[i - 3] if i >= 3 else 0
                p = a + b_v - c
                pa, pb, pc = abs(p - a), abs(p - b_v), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b_v if pb <= pc else c)
                enc[i] = (raw_row[i] - pr) & 0xFF
            rows.append(b"\x04" + bytes(enc))
        prev = raw_row
    return _make_png(w, h, 2, rows, compress_level=compress_level)


def _make_solid_rgba_png(w: int, h: int, r: int, g: int, b: int, a: int) -> bytes:
    row = b"\x00" + bytes([r, g, b, a]) * w
    return _make_png(w, h, 6, [row] * h)


def _make_palette_png(w: int, h: int, r: int, g: int, b: int) -> bytes:
    palette = bytes([0, 0, 0, r, g, b])
    row = b"\x00" + bytes([1]) * w
    return _make_png(w, h, 3, [row] * h, palette=palette)


def _write_switch_mock_headers(mock: Path) -> None:
    mock.mkdir(exist_ok=True)
    (mock / "SDL.h").write_text(
        r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#define SDLCALL
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_strlcpy(out, in, size) snprintf(out, size, "%s", in)
#define SDL_PIXELFORMAT_RGBA32 1
typedef uint8_t Uint8;
typedef uint32_t Uint32;
typedef int16_t Sint16;
typedef int64_t SDL_TouchID;
typedef int64_t SDL_FingerID;
typedef int32_t SDL_JoystickID;
typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_GameController SDL_GameController;
typedef int SDL_GameControllerButton;
typedef int SDL_GameControllerAxis;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { uint8_t r, g, b, a; } SDL_Color;
typedef struct { SDL_TouchID touchId; SDL_FingerID fingerId; float x, y; } SDL_TouchFingerEvent;
typedef struct { uint32_t format; } SDL_PixelFormat;
typedef struct { int w, h, pitch; void *pixels; SDL_PixelFormat *format; } SDL_Surface;
typedef struct { Uint32 type; Uint8 event; } SDL_WindowEvent;
typedef union { Uint32 type; SDL_WindowEvent window; } SDL_Event;
typedef int (*SDL_EventFilter)(void *userdata, SDL_Event *event);
enum {
    SDL_QUIT = 1, SDL_APP_WILLENTERBACKGROUND, SDL_APP_DIDENTERBACKGROUND,
    SDL_RENDER_DEVICE_RESET, SDL_WINDOWEVENT = 50,
    SDL_KEYDOWN = 100, SDL_MOUSEWHEEL = 110,
    SDL_JOYAXISMOTION = 200, SDL_JOYBUTTONUP = 210,
    SDL_CONTROLLERAXISMOTION = 300, SDL_CONTROLLERBUTTONUP = 310,
    SDL_FINGERDOWN = 400, SDL_FINGERMOTION = 410
};
enum {
    SDL_WINDOWEVENT_EXPOSED = 1, SDL_WINDOWEVENT_RESIZED,
    SDL_WINDOWEVENT_SIZE_CHANGED, SDL_WINDOWEVENT_RESTORED
};
enum {
    SDL_SCANCODE_UP = 1, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_F1,
    SDL_SCANCODE_S, SDL_SCANCODE_DELETE, SDL_NUM_SCANCODES = 16
};
const Uint8 *SDL_GetKeyboardState(int *numkeys);
Uint32 SDL_GetMouseState(int *x, int *y);
int SDL_GetNumTouchDevices(void);
SDL_TouchID SDL_GetTouchDevice(int index);
int SDL_GetNumTouchFingers(SDL_TouchID touchID);
bool SDL_HasEvent(Uint32 type);
void SDL_PumpEvents(void);
void SDL_FilterEvents(SDL_EventFilter filter, void *userdata);
void SDL_Delay(Uint32 ms);
SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 flags, int w, int h, int d, Uint32 fmt);
void SDL_FreeSurface(SDL_Surface *s);
Uint32 SDL_MapRGBA(const SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a);
int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rect, Uint32 color);
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s);
int SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 a, Uint8 b, Uint8 c, Uint8 d);
int SDL_RenderClear(SDL_Renderer *r);
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h);
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h);
int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d);
void SDL_RenderPresent(SDL_Renderer *r);
void SDL_DestroyTexture(SDL_Texture *t);
""",
        encoding="utf-8",
    )
    (mock / "switch.h").write_text(
        r"""#pragma once
#include <stdint.h>
#include <stddef.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef int Result;
#define R_SUCCEEDED(r) ((r) == 0)
typedef struct { int unused; } PadState;
typedef struct { const unsigned char *address; size_t size; } PlFontData;
typedef enum {
    SetLanguage_JA = 0, SetLanguage_ENUS = 1, SetLanguage_ZHCN = 6,
    SetLanguage_ZHTW = 11, SetLanguage_ZHHANS = 15, SetLanguage_ZHHANT = 16
} SetLanguage;
enum {
    HidNpadButton_A = 1ULL << 0,
    HidNpadButton_B = 1ULL << 1,
    HidNpadButton_X = 1ULL << 2,
    HidNpadButton_Y = 1ULL << 3,
    HidNpadButton_L = 1ULL << 6,
    HidNpadButton_R = 1ULL << 7,
    HidNpadButton_Left = 1ULL << 12,
    HidNpadButton_Up = 1ULL << 13,
    HidNpadButton_Right = 1ULL << 14,
    HidNpadButton_Down = 1ULL << 15,
    HidNpadButton_StickLLeft = 1ULL << 16,
    HidNpadButton_StickLUp = 1ULL << 17,
    HidNpadButton_StickLRight = 1ULL << 18,
    HidNpadButton_StickLDown = 1ULL << 19,
    HidNpadButton_StickRLeft = 1ULL << 20,
    HidNpadButton_StickRUp = 1ULL << 21,
    HidNpadButton_StickRRight = 1ULL << 22,
    HidNpadButton_StickRDown = 1ULL << 23,
    HidNpadButton_LeftSL = 1ULL << 24,
    HidNpadButton_LeftSR = 1ULL << 25,
    HidNpadButton_RightSL = 1ULL << 26,
    HidNpadButton_RightSR = 1ULL << 27,
    HidNpadStyleTag_NpadJoyLeft = 1,
    HidNpadStyleTag_NpadJoyRight = 2,
    PlServiceType_User = 0,
    PlSharedFontType_Standard = 0,
    PlSharedFontType_ChineseSimplified = 1,
    PlSharedFontType_ExtChineseSimplified = 2,
    PlSharedFontType_ChineseTraditional = 3,
    PlSharedFontType_KO = 4,
    PlSharedFontType_Total = 6
};
void padInitializeDefault(PadState *pad);
void padUpdate(PadState *pad);
u64 padGetButtons(const PadState *pad);
u32 padGetStyleSet(const PadState *pad);
Result plInitialize(int service);
Result plGetSharedFontByType(PlFontData *font, int type);
void plExit(void);
Result setInitialize(void);
Result setGetSystemLanguage(u64 *out);
Result setMakeLanguage(u64 code, SetLanguage *out);
void setExit(void);
""",
        encoding="utf-8",
    )
    (mock / "ft2build.h").write_text('#pragma once\n#define FT_FREETYPE_H "ft_mock.h"\n', encoding="utf-8")
    (mock / "ft_mock.h").write_text(
        r"""#pragma once
#include <stddef.h>
#define FT_LOAD_RENDER 0
typedef struct { unsigned rows, width; int pitch; unsigned char *buffer; } FT_Bitmap;
typedef struct { int x, y; } FT_Vector;
typedef struct { FT_Bitmap bitmap; int bitmap_left, bitmap_top; FT_Vector advance; } FT_GlyphSlotRec, *FT_GlyphSlot;
typedef struct { FT_GlyphSlot glyph; } FT_FaceRec, *FT_Face;
typedef void *FT_Library;
int FT_Init_FreeType(FT_Library *lib);
int FT_Done_FreeType(FT_Library lib);
int FT_New_Face(FT_Library lib, const char *path, long idx, FT_Face *face);
int FT_New_Memory_Face(FT_Library lib, const unsigned char *data, long size, long idx, FT_Face *face);
int FT_Done_Face(FT_Face face);
int FT_Set_Pixel_Sizes(FT_Face face, unsigned w, unsigned h);
int FT_Load_Char(FT_Face face, unsigned long code, int flags);
""",
        encoding="utf-8",
    )


class Wave5RuntimeMenuRegressionsTest(unittest.TestCase):
    def test_language_resolution_from_hub_settings_json_env_and_auto(self):
        """Verify runtime_menu resolves zh/ja/en from Hub settings, settings.bak,
        settings.json, ALICEHUB_LANG, and POSIX locale auto-detection."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            _write_switch_mock_headers(mock)
            exe = root / "test_lang"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX",
                    "-I", str(mock), "-I", str(HUB),
                    str(HUB / "model.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "runtime_menu.h"
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

const char *hub_root(void) { return "."; }

static void clear_locale_env(void)
{
    unsetenv("ALICEHUB_LANG");
    unsetenv("ALICEHUB_DATA_DIR");
    unsetenv("ALICEHUB_ROOT");
    unsetenv("ALICEHUB_RUNTIME_MENU_SYS_LANG");
    unsetenv("LANGUAGE");
    unsetenv("LC_ALL");
    unsetenv("LC_MESSAGES");
    unsetenv("LANG");
    unsetenv("LC_CTYPE");
}

int main(void)
{
    clear_locale_env();
    assert(!mkdir("hub_dir", 0700));
    setenv("ALICEHUB_ROOT", "hub_dir", 1);

    /* 1. Switch / Steam Deck Hub settings file saved via real hub_settings_save */
    HubSettings s = {.sort = HUB_SORT_NAME, .language = HUB_LANG_ZH};
    assert(hub_settings_save("hub_dir", &s));
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_ZH);
    assert(!strcmp(switch_menu_tr("中文", "日本語", "English"), "中文"));

    s.language = HUB_LANG_JA;
    assert(hub_settings_save("hub_dir", &s));
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_JA);
    assert(!strcmp(switch_menu_tr("中文", "日本語", "English"), "日本語"));

    s.language = HUB_LANG_EN;
    assert(hub_settings_save("hub_dir", &s));
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_EN);
    assert(!strcmp(switch_menu_tr("中文", "日本語", "English"), "English"));

    /* 2. settings.bak fallback when settings is missing */
    assert(!rename("hub_dir/settings", "hub_dir/settings.bak"));
    s.language = HUB_LANG_ZH;
    assert(hub_settings_save("hub_dir", &s));
    assert(!rename("hub_dir/settings", "hub_dir/settings.bak"));
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_ZH);
    assert(!unlink("hub_dir/settings.bak"));

    /* 3. KDE / Windows settings.json (ignoring nested Language key inside sub-object) */
    FILE *fp = fopen("hub_dir/settings.json", "wb");
    assert(fp);
    fputs("{\"Nested\":{\"Language\":\"en\"},\"Theme\":\"dark\",\"Language\":\"ja\"}\n", fp);
    fclose(fp);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_JA);

    fp = fopen("hub_dir/settings.json", "wb");
    assert(fp);
    fputs("{\"Language\":\"zh-CN\"}\n", fp);
    fclose(fp);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_ZH);

    /* 4. settings.json "auto" falls back to POSIX locale */
    fp = fopen("hub_dir/settings.json", "wb");
    assert(fp);
    fputs("{\"Language\":\"auto\"}\n", fp);
    fclose(fp);
    setenv("LANG", "ja_JP.UTF-8", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_JA);
    setenv("LANG", "zh_CN.UTF-8", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_ZH);
    setenv("LC_ALL", "C", 1);
    setenv("LANGUAGE", "zh:ja", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_EN);
    unsetenv("LC_ALL");
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_ZH);

    /* 5. ALICEHUB_LANG overrides file config */
    setenv("ALICEHUB_LANG", "ja", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_JA);
    setenv("ALICEHUB_LANG", "zh-Hans", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_ZH);
    setenv("ALICEHUB_LANG", "en_US", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_EN);
    setenv("ALICEHUB_LANG", "auto", 1);
    unsetenv("LANGUAGE");
    setenv("LANG", "ja_JP.UTF-8", 1);
    assert(switch_menu_current_lang() == SWITCH_MENU_LANG_JA);
    printf("LANG_OK\n");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], cwd=root, capture_output=True, text=True, check=True)
            self.assertIn("LANG_OK", res.stdout)

    def test_all_three_engines_full_localization_coverage_zh_ja_en(self):
        """Every main option, mixer row, upscaler label, and modifier label/status across
        all 41 System 4 games, 14 System 3.5 games, and 3 System 3 games must resolve to
        non-empty valid UTF-8 translations in zh, ja, and en."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
            (mock / "SDL.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_strlcpy(out, in, size) snprintf(out, size, "%s", in)
typedef struct SDL_Surface SDL_Surface;
typedef struct SDL_Renderer SDL_Renderer;
typedef uint32_t Uint32;
typedef union { Uint32 type; } SDL_Event;
enum { SDL_QUIT = 1 };
int SDL_PushEvent(SDL_Event *event);
""",
                encoding="utf-8",
            )
            (mock / "escalayer_modifier.h").write_text(
                r"""#pragma once
const char *xsystem35_modifier_current_game(void);
int xsystem35_modifier_get_locks(void);
void xsystem35_modifier_set_locks(int mask);
void xsystem35_modifier_apply_action(const char *spec);
""",
                encoding="utf-8",
            )
            (mock / "gfx.h").write_text("#pragma once\n#include <stdbool.h>\nbool save_screenshot(const char *p);\n", encoding="utf-8")
            (mock / "xsystem35_main.h").write_text(
                "#pragma once\n"
                "void xsystem35_set_game_speed(int speed_pct);\n"
                "int xsystem35_get_game_speed(void);\n"
                "void xsystem35_set_font_scale(int font_pct);\n"
                "int xsystem35_get_font_scale(void);\n"
                "void xsystem35_reload_upscaler(void);\n",
                encoding="utf-8",
            )
            (mock / "volume.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#define VOLUME_USER_MUTE_MASTER (1u << 0)
#define VOLUME_USER_MUTE_BGM    (1u << 1)
#define VOLUME_USER_MUTE_SE     (1u << 2)
#define VOLUME_USER_MUTE_VOICE  (1u << 3)
struct volume_user_state {
    int master_pct, bgm_pct, se_pct, voice_pct;
    unsigned mute_mask;
    bool has_voice, initialized;
};
void volume_set_user_overrides(int m, int b, int s, int v, unsigned mask);
void volume_get_user_overrides(struct volume_user_state *out);
void volume_apply_user_overrides(void);
""",
                encoding="utf-8",
            )
            (mock / "savedata.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stdio.h>
FILE *atomic_save_open(const char *path, const char *mode, char **tmp_out);
bool atomic_save_commit(FILE *fp, const char *path, char *tmp, bool backup);
void atomic_save_abort(FILE *fp, char *tmp);
""",
                encoding="utf-8",
            )

            # Part A: System 4 + System 3.5 C test
            exe_c = root / "test_i18n_s4_s35"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(mock), "-I", str(HUB), "-I", str(ENGINE / "include"),
                    str(HUB / "runtime_menu_system4.c"),
                    str(HUB / "runtime_menu_system35.c"),
                    str(HUB / "model.c"),
                    str(ENGINE / "src/cJSON.c"),
                    "-x", "c", "-", "-o", str(exe_c),
                ],
                input=r"""
#include "runtime_menu.h"
#include "runtime_menu_engines.h"
#include "model.h"
#include "mixer.h"
#include "modifier_api.h"
#include "quicksave.h"
#include "escalayer_modifier.h"
#include "savedata.h"
#include "volume.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const SwitchMenu *captured_menu;
static const char *s4_game = "";
static const char *s35_game = "";
static bool s4_movie = false;
static struct mixer_user_state s4_mixer = {100, 100, 100, 100, 0, true, true};
static struct volume_user_state s35_mixer = {100, 100, 100, 100, 0, true, true};

bool switch_menu_poll(const SwitchMenu *menu, void *context) { (void)context; captured_menu = menu; return true; }
int SDL_PushEvent(SDL_Event *event) { (void)event; return 1; }
bool switch_menu_confirm_dialog(const SwitchMenu *m, void *c, const char *t, const char *ms, const char *o, const char *ca, bool *out) { (void)m;(void)c;(void)t;(void)ms;(void)o;(void)ca;(void)out; return true; }
bool switch_menu_info_dialog(const SwitchMenu *m, void *c, const char *t, const char *ms, const char *o) { (void)m;(void)c;(void)t;(void)ms;(void)o; return true; }
bool switch_menu_capture(const SwitchMenu *m, void *c, char *f, size_t s) { (void)m;(void)c;(void)f;(void)s; return true; }
bool switch_menu_present_sdl(SDL_Renderer *r, SDL_Surface *p) { (void)r;(void)p; return true; }
bool gfx_switch_menu_present(void *c, SDL_Surface *p) { (void)c;(void)p; return true; }
bool gfx_switch_menu_capture(void *c, const char *p) { (void)c;(void)p; return true; }
bool save_screenshot(const char *p) { (void)p; return true; }
FILE *atomic_save_open(const char *p, const char *m, char **t) { (void)p;(void)m;(void)t; return NULL; }
bool atomic_save_commit(FILE *fp, const char *p, char *t, bool b) { (void)fp;(void)p;(void)t;(void)b; return false; }
void atomic_save_abort(FILE *fp, char *t) { (void)fp;(void)t; }

const char *modifier_api_current_game(void) { return s4_game; }
bool modifier_api_has_streamer_mode(void) { return true; }
bool modifier_api_get_ctrl_skip(void) { return false; }
void modifier_api_set_ctrl_skip(bool v) { (void)v; }
bool modifier_api_is_movie_playing(void) { return s4_movie; }
void modifier_api_restart_game(void) {}
void modifier_api_quit_game(void) {}
int modifier_api_get_font_scale(void) { return 100; }
int modifier_api_get_scrollbar_scale(void) { return 100; }
void modifier_api_set_ui_scale(int f, int s) { (void)f;(void)s; }
int modifier_api_get_game_speed(void) { return 100; }
void modifier_api_set_game_speed(int pct) { (void)pct; }
void modifier_api_reload_upscaler(void) {}
void mixer_get_user_volumes(struct mixer_user_state *out) { *out = s4_mixer; }
void mixer_set_user_volumes(int m, int b, int s, int v, unsigned mask) { (void)m;(void)b;(void)s;(void)v;(void)mask; }
char *quicksave_list_json(void) {
    const char *js = "{\"supported\":true,\"maxSlots\":10,\"slots\":["
        "{\"slot\":1,\"exists\":true,\"compatible\":true,\"timestampMs\":1700000000000,\"thumbnailPath\":\"/tmp/s1.png\"},"
        "{\"slot\":2,\"exists\":true,\"compatible\":false,\"timestampMs\":1700000000000},"
        "{\"slot\":3,\"exists\":false,\"compatible\":false,\"timestampMs\":0}]}";
    char *copy = malloc(strlen(js) + 1);
    strcpy(copy, js);
    return copy;
}
bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size) { (void)is_load;(void)slot;(void)err_buf;(void)err_size; return true; }
char *quicksave_delete_json(int slot) { (void)slot; char *c = malloc(12); strcpy(c, "{\"ok\":true}"); return c; }
char *modifier_api_get_live_state_json(void) { return NULL; }
int modifier_api_get_game_lock_mask(const char *g) { (void)g; return 0; }
void modifier_api_set_game_lock_mask(const char *g, int m) { (void)g;(void)m; }
void modifier_api_apply_live_action(const char *json) { (void)json; }

const char *xsystem35_modifier_current_game(void) { return s35_game; }
int xsystem35_modifier_get_locks(void) { return 0; }
void xsystem35_modifier_set_locks(int m) { (void)m; }
void xsystem35_modifier_apply_action(const char *s) { (void)s; }
int xsystem35_get_game_speed(void) { return 100; }
void xsystem35_set_game_speed(int pct) { (void)pct; }
int xsystem35_get_font_scale(void) { return 100; }
void xsystem35_set_font_scale(int pct) { (void)pct; }
void xsystem35_reload_upscaler(void) {}
void volume_get_user_overrides(struct volume_user_state *out) { *out = s35_mixer; }
void volume_set_user_overrides(int m, int b, int s, int v, unsigned mask) { (void)m;(void)b;(void)s;(void)v;(void)mask; }
void volume_apply_user_overrides(void) {}

static bool has_non_ascii(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if (*p >= 0x80)
            return true;
    return false;
}

static void assert_localized(const char *zh, const char *ja, const char *en, const char *ctx)
{
    assert(zh && *zh && ja && *ja && en && *en);
    if (!strcmp(en, "DIP +5000") || !strcmp(en, "100%"))
        return;
    if (!has_non_ascii(zh)) {
        fprintf(stderr, "Missing ZH translation for '%s' (%s) -> '%s'\n", en, ctx, zh);
        abort();
    }
    if (!has_non_ascii(ja)) {
        fprintf(stderr, "Missing JA translation for '%s' (%s) -> '%s'\n", en, ctx, ja);
        abort();
    }
}

int main(void)
{
    assert(switch_menu4_poll());
    const SwitchMenu *s4 = captured_menu;
    assert(s4 && s4->quicksave_slots && s4->quicksave_action);

    assert(switch_menu35_poll((SDL_Renderer *)1));
    const SwitchMenu *s35 = captured_menu;
    assert(s35);

    /* 1. Verify System 4 main options & audio mixer across zh / ja / en */
    SwitchMenuRow r_en[SWITCH_MENU_ROWS], r_zh[SWITCH_MENU_ROWS], r_ja[SWITCH_MENU_ROWS];
    setenv("ALICEHUB_LANG", "en", 1); size_t n_en = s4->options(NULL, false, r_en);
    setenv("ALICEHUB_LANG", "zh", 1); size_t n_zh = s4->options(NULL, false, r_zh);
    setenv("ALICEHUB_LANG", "ja", 1); size_t n_ja = s4->options(NULL, false, r_ja);
    assert(n_en == 7 && n_zh == 7 && n_ja == 7);
    for (size_t i = 0; i < n_en; ++i)
        assert_localized(r_zh[i].label, r_ja[i].label, r_en[i].label, "s4-main");
    assert_localized(r_zh[0].value, r_ja[0].value, r_en[0].value, "s4-off");
    assert_localized(r_zh[4].value, r_ja[4].value, r_en[4].value, "s4-upscaler-default");
    assert_localized(r_zh[5].value, r_ja[5].value, r_en[5].value, "s4-reset");

    setenv("ALICEHUB_LANG", "en", 1); n_en = s4->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, r_en);
    setenv("ALICEHUB_LANG", "zh", 1); n_zh = s4->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, r_zh);
    setenv("ALICEHUB_LANG", "ja", 1); n_ja = s4->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, r_ja);
    assert(n_en == 9 && n_zh == 9 && n_ja == 9);
    for (size_t i = 0; i < n_en; ++i)
        assert_localized(r_zh[i].label, r_ja[i].label, r_en[i].label, "s4-mixer");

    /* 2. Verify ALL 41 System 4 games' modifiers & one-shot action statuses */
    static const char *const s4_games[] = {
        "rance10", "dohnadohna", "evenicle", "eveniclerance", "eveniclegaiden",
        "evenicle2", "evenicle2rance", "sengokurance", "rance01", "rance02",
        "rance03", "rance06", "rance08", "rance09", "daibanchou", "daiteikoku",
        "galzoo", "toushin3", "bladebriders", "yorugakuru", "waidonyo", "sanbiki",
        "dorapeko", "haruurare", "oyakorankan", "tsumashibori", "okusamajun",
        "okusamantr", "escalayerreboot", "ixseal", "pascha3", "haharanman",
        "tsumamigui3", "maman", "haruka", "pastelchime2", "paschacpp",
        "dalkgaiden", "dungeonsdolls", "shamanssanctuary", "harukaninja",
    };
    for (size_t g = 0; g < SDL_arraysize(s4_games); ++g) {
        s4_game = s4_games[g];
        setenv("ALICEHUB_LANG", "en", 1); n_en = s4->options(NULL, true, r_en);
        setenv("ALICEHUB_LANG", "zh", 1); n_zh = s4->options(NULL, true, r_zh);
        setenv("ALICEHUB_LANG", "ja", 1); n_ja = s4->options(NULL, true, r_ja);
        assert(n_en > 0 && n_zh == n_en && n_ja == n_en);
        for (size_t i = 0; i < n_en; ++i) {
            assert_localized(r_zh[i].label, r_ja[i].label, r_en[i].label, s4_games[g]);
            assert_localized(r_zh[i].value, r_ja[i].value, r_en[i].value, s4_games[g]);
            if (!r_en[i].adjustable) {
                char st_en[SWITCH_MENU_STATUS] = {0}, st_zh[SWITCH_MENU_STATUS] = {0}, st_ja[SWITCH_MENU_STATUS] = {0};
                setenv("ALICEHUB_LANG", "en", 1); s4->activate(NULL, r_en[i].action, 0, st_en);
                setenv("ALICEHUB_LANG", "zh", 1); s4->activate(NULL, r_zh[i].action, 0, st_zh);
                setenv("ALICEHUB_LANG", "ja", 1); s4->activate(NULL, r_ja[i].action, 0, st_ja);
                assert_localized(st_zh, st_ja, st_en, "s4-action-status");
            }
        }
    }

    /* 3. Verify System 4 Quick Save picker API & localized statuses */
    SwitchMenuQuickSaveSlot slots[SWITCH_MENU_QUICKSAVE_SLOTS];
    bool movie = true;
    assert(s4->quicksave_slots(NULL, slots, &movie) == 10 && !movie);
    assert(slots[0].slot == 1 && slots[0].exists && slots[0].compatible && !strcmp(slots[0].thumb_path, "/tmp/s1.png"));
    assert(slots[1].slot == 2 && slots[1].exists && !slots[1].compatible);
    assert(slots[2].slot == 3 && !slots[2].exists);
    {
        bool close_after = false;
        char st_en[SWITCH_MENU_STATUS] = {0}, st_zh[SWITCH_MENU_STATUS] = {0}, st_ja[SWITCH_MENU_STATUS] = {0};
        setenv("ALICEHUB_LANG", "en", 1); assert(!s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 3, st_en, &close_after) && !close_after);
        setenv("ALICEHUB_LANG", "zh", 1); assert(!s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 3, st_zh, &close_after) && !close_after);
        setenv("ALICEHUB_LANG", "ja", 1); assert(!s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 3, st_ja, &close_after) && !close_after);
        assert_localized(st_zh, st_ja, st_en, "qs-empty");

        setenv("ALICEHUB_LANG", "en", 1); assert(!s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 2, st_en, &close_after) && !close_after);
        setenv("ALICEHUB_LANG", "zh", 1); assert(!s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 2, st_zh, &close_after) && !close_after);
        setenv("ALICEHUB_LANG", "ja", 1); assert(!s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 2, st_ja, &close_after) && !close_after);
        assert_localized(st_zh, st_ja, st_en, "qs-mismatch");

        setenv("ALICEHUB_LANG", "en", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 1, st_en, &close_after) && close_after);
        setenv("ALICEHUB_LANG", "zh", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 1, st_zh, &close_after) && close_after);
        setenv("ALICEHUB_LANG", "ja", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_LOAD, 1, st_ja, &close_after) && close_after);
        assert_localized(st_zh, st_ja, st_en, "qs-load");

        setenv("ALICEHUB_LANG", "en", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_SAVE, 1, st_en, &close_after) && close_after);
        setenv("ALICEHUB_LANG", "zh", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_SAVE, 1, st_zh, &close_after) && close_after);
        setenv("ALICEHUB_LANG", "ja", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_SAVE, 1, st_ja, &close_after) && close_after);
        assert_localized(st_zh, st_ja, st_en, "qs-save");

        setenv("ALICEHUB_LANG", "en", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_DELETE, 1, st_en, &close_after) && !close_after);
        setenv("ALICEHUB_LANG", "zh", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_DELETE, 1, st_zh, &close_after) && !close_after);
        setenv("ALICEHUB_LANG", "ja", 1); assert(s4->quicksave_action(NULL, SWITCH_MENU_QS_DELETE, 1, st_ja, &close_after) && !close_after);
        assert_localized(st_zh, st_ja, st_en, "qs-delete");
    }

    /* 4. Verify System 3.5 main options, audio mixer & ALL 14 games */
    setenv("ALICEHUB_LANG", "en", 1); n_en = s35->options(NULL, false, r_en);
    setenv("ALICEHUB_LANG", "zh", 1); n_zh = s35->options(NULL, false, r_zh);
    setenv("ALICEHUB_LANG", "ja", 1); n_ja = s35->options(NULL, false, r_ja);
    assert(n_en == 6 && n_zh == 6 && n_ja == 6);
    for (size_t i = 0; i < n_en; ++i)
        assert_localized(r_zh[i].label, r_ja[i].label, r_en[i].label, "s35-main");

    setenv("ALICEHUB_LANG", "en", 1); n_en = s35->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, r_en);
    setenv("ALICEHUB_LANG", "zh", 1); n_zh = s35->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, r_zh);
    setenv("ALICEHUB_LANG", "ja", 1); n_ja = s35->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, r_ja);
    assert(n_en == 9 && n_zh == 9 && n_ja == 9);
    for (size_t i = 0; i < n_en; ++i)
        assert_localized(r_zh[i].label, r_ja[i].label, r_en[i].label, "s35-mixer");

    static const char *const s35_games[] = {
        "escalayer", "daiakuji", "rance5d", "tsumamigui", "kichikuou", "kaerunyo",
        "rance04", "tsumamigui2", "toushin1", "toushin2", "onlyyourecross",
        "pastelchime", "dalk", "oudouyuusha",
    };
    for (size_t g = 0; g < SDL_arraysize(s35_games); ++g) {
        s35_game = s35_games[g];
        setenv("ALICEHUB_LANG", "en", 1); n_en = s35->options(NULL, true, r_en);
        setenv("ALICEHUB_LANG", "zh", 1); n_zh = s35->options(NULL, true, r_zh);
        setenv("ALICEHUB_LANG", "ja", 1); n_ja = s35->options(NULL, true, r_ja);
        assert(n_en > 0 && n_zh == n_en && n_ja == n_en);
        for (size_t i = 0; i < n_en; ++i)
            assert_localized(r_zh[i].label, r_ja[i].label, r_en[i].label, s35_games[g]);
    }

    printf("S4_S35_I18N_OK\n");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res_c = subprocess.run([str(exe_c)], cwd=root, capture_output=True, text=True, check=True)
            self.assertIn("S4_S35_I18N_OK", res_c.stdout)

            # Part B: System 3 C++17 test
            (mock / "ags.h").write_text("#pragma once\nclass AGS { public: bool save_screenshot(const char *); void update_screen(); };\n", encoding="utf-8")
            (mock / "msgskip.h").write_text("#pragma once\nclass MsgSkip { public: bool is_activated() const; void activate(bool); };\n", encoding="utf-8")
            exe_cpp = root / "test_i18n_s3"
            subprocess.run(
                [
                    "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                    "-I", str(mock), "-I", str(HUB),
                    str(HUB / "runtime_menu_system3.cpp"),
                    "-x", "c++", "-", "-o", str(exe_cpp),
                ],
                input=r"""
#include "runtime_menu.h"
#include "ags.h"
#include "msgskip.h"
#include "../../system3/system3_modifier.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

SDL_Renderer *g_renderer = reinterpret_cast<SDL_Renderer *>(1);
void ags_request_present() {}
bool AGS::save_screenshot(const char *) { return true; }
void AGS::update_screen() {}
bool MsgSkip::is_activated() const { return false; }
void MsgSkip::activate(bool) {}

static const SwitchMenu *g_menu = nullptr;
bool switch_menu_poll(const SwitchMenu *menu, void *) { g_menu = menu; return true; }
bool switch_menu_lifecycle_pending(void) { return false; }
bool switch_menu_present_sdl(SDL_Renderer *, SDL_Surface *) { return true; }

static const char *g_game = "";
const char *system3_modifier_current_game() { return g_game; }
std::string system3_modifier_get_live_state_json() { return "{}"; }
void system3_modifier_set_game_locks(const char *, int) {}
int system3_modifier_get_game_locks(const char *) { return 0; }
void system3_modifier_apply_action(const char *) {}
void system3_modifier_request_restart() {}
bool switch_menu_system3_poll(AGS *ags, MsgSkip *skip);

static bool has_non_ascii(const char *s)
{
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p; ++p)
        if (*p >= 0x80) return true;
    return false;
}

static void assert_loc(const char *zh, const char *ja, const char *en)
{
    assert(zh && *zh && ja && *ja && en && *en);
    assert(has_non_ascii(zh) && has_non_ascii(ja));
}

int main()
{
    AGS ags;
    MsgSkip skip;
    assert(switch_menu_system3_poll(&ags, &skip) && g_menu);
    struct { AGS *a; MsgSkip *s; } ctx{&ags, &skip};

    SwitchMenuRow r_en[SWITCH_MENU_ROWS], r_zh[SWITCH_MENU_ROWS], r_ja[SWITCH_MENU_ROWS];
    setenv("ALICEHUB_LANG", "en", 1); size_t ne = g_menu->options(&ctx, false, r_en);
    setenv("ALICEHUB_LANG", "zh", 1); size_t nz = g_menu->options(&ctx, false, r_zh);
    setenv("ALICEHUB_LANG", "ja", 1); size_t nj = g_menu->options(&ctx, false, r_ja);
    assert(ne == 3 && nz == 3 && nj == 3);
    for (size_t i = 0; i < ne; ++i) {
        assert_loc(r_zh[i].label, r_ja[i].label, r_en[i].label);
        assert_loc(r_zh[i].value, r_ja[i].value, r_en[i].value);
    }

    const char *games[] = {"rance41", "rance42", "gakuenking"};
    for (const char *g : games) {
        g_game = g;
        setenv("ALICEHUB_LANG", "en", 1); ne = g_menu->options(&ctx, true, r_en);
        setenv("ALICEHUB_LANG", "zh", 1); nz = g_menu->options(&ctx, true, r_zh);
        setenv("ALICEHUB_LANG", "ja", 1); nj = g_menu->options(&ctx, true, r_ja);
        assert(ne > 0 && nz == ne && nj == ne);
        for (size_t i = 0; i < ne; ++i)
            assert_loc(r_zh[i].label, r_ja[i].label, r_en[i].label);

        char se[SWITCH_MENU_STATUS] = {}, sz[SWITCH_MENU_STATUS] = {}, sj[SWITCH_MENU_STATUS] = {};
        setenv("ALICEHUB_LANG", "en", 1); g_menu->activate(&ctx, r_en[0].action, 1, se);
        setenv("ALICEHUB_LANG", "zh", 1); g_menu->activate(&ctx, r_zh[0].action, 1, sz);
        setenv("ALICEHUB_LANG", "ja", 1); g_menu->activate(&ctx, r_ja[0].action, 1, sj);
        assert_loc(sz, sj, se);
    }
    std::printf("S3_I18N_OK\n");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res_cpp = subprocess.run([str(exe_cpp)], cwd=root, capture_output=True, text=True, check=True)
            self.assertIn("S3_I18N_OK", res_cpp.stdout)

    def test_cjk_freetype_rendering_and_linux_keyboard_quicksave_picker(self):
        """Compile real runtime_menu.c with real system FreeType2 + bundled VL-Gothic +
        HanaMinA fonts under ALICEHUB_LINUX and verify:
          1. Simplified Chinese & Japanese labels render real non-empty glyphs via CJK fallback.
          2. Keyboard bindings (F1, Down, Enter, S, Delete, Left, Right, Esc) drive the
             10-slot Quick Save picker cleanly on Steam Deck / Linux.
          3. ASan/LSan confirms zero memory leaks on exit."""
        ft_flags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "--libs", "freetype2"], text=True))
        sdl_cflags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # Stage bundled fonts into fake share/alicehub/fonts
            fonts_out = root / "assets/fonts"
            fonts_out.mkdir(parents=True)
            (fonts_out / "VL-Gothic-Regular.ttf").symlink_to(FONTS_DIR / "VL-Gothic-Regular.ttf")
            (fonts_out / "HanaMinA.ttf").symlink_to(FONTS_DIR / "HanaMinA.ttf")

            # Create a real RGB PNG thumbnail (Paeth filter)
            p1 = root / "slot1.png"
            p1.write_bytes(_make_solid_rgb_png(64, 36, 0xE0, 0x30, 0x20, filt=4))

            exe = root / "test_cjk_ft"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address",
                    "-DALICEHUB_LINUX", '-DALICEHUB_ENGINE="xsystem4"',
                    "-I", str(HUB), *sdl_cflags,
                    str(HUB / "runtime_menu.c"),
                    "-x", "c", "-", "-o", str(exe), *ft_flags,
                ],
                input=rf"""
#include "runtime_menu.h"
#include "runtime_capture.h"
#include "controller_runtime.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_root = "{root.as_posix()}";
const char *hub_root(void) {{ return g_root; }}
bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel) {{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/assets/%s", g_root, rel);
    return n > 0 && n < HUB_PATH_SIZE;
}}

/* Minimal SDL stub overrides so we run headless without a display server while using real FreeType2. */
static Uint8 g_keys[SDL_NUM_SCANCODES];
static int g_step;
static const int g_seq[] = {{
    SDL_SCANCODE_F1, 0,
    /* Main menu: 0=Resume, 1=Screenshot, 2=Quick save */
    SDL_SCANCODE_DOWN, 0, SDL_SCANCODE_DOWN, 0, SDL_SCANCODE_RETURN, 0,
    /* Now on Quick save picker (Slot 1 focused): press Delete -> confirm overlay, Esc -> cancel */
    SDL_SCANCODE_DELETE, 0, SDL_SCANCODE_ESCAPE, 0,
    /* Press S to save -> sync mock stays open, then F1 to close */
    SDL_SCANCODE_S, 0, SDL_SCANCODE_F1, 0,
}};

static SDL_PixelFormat g_fmt = {{ .format = SDL_PIXELFORMAT_RGBA32 }};
Uint32 SDL_WasInit(Uint32 flags) {{ (void)flags; return 0; }}
int SDL_InitSubSystem(Uint32 flags) {{ (void)flags; return -1; }}
void SDL_GameControllerUpdate(void) {{}}
int SDL_NumJoysticks(void) {{ return 0; }}
SDL_bool SDL_IsGameController(int i) {{ (void)i; return SDL_FALSE; }}
SDL_JoystickID SDL_JoystickGetDeviceInstanceID(int i) {{ (void)i; return -1; }}
SDL_GameController *SDL_GameControllerFromInstanceID(SDL_JoystickID id) {{ (void)id; return NULL; }}
SDL_GameController *SDL_GameControllerOpen(int i) {{ (void)i; return NULL; }}
void SDL_GameControllerClose(SDL_GameController *c) {{ (void)c; }}
SDL_bool SDL_GameControllerGetAttached(SDL_GameController *c) {{ (void)c; return SDL_FALSE; }}
Uint8 SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b) {{ (void)c;(void)b; return 0; }}
Sint16 SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a) {{ (void)c;(void)a; return 0; }}
const Uint8 *SDL_GetKeyboardState(int *numkeys) {{
    memset(g_keys, 0, sizeof(g_keys));
    if (g_step < (int)(sizeof(g_seq)/sizeof(g_seq[0]))) {{
        int sc = g_seq[g_step++];
        if (sc > 0) g_keys[sc] = 1;
    }}
    if (numkeys) *numkeys = SDL_NUM_SCANCODES;
    return g_keys;
}}
Uint32 SDL_GetMouseState(int *x, int *y) {{ (void)x;(void)y; return 0; }}
int SDL_GetNumTouchDevices(void) {{ return 0; }}
SDL_TouchID SDL_GetTouchDevice(int i) {{ (void)i; return 0; }}
int SDL_GetNumTouchFingers(SDL_TouchID t) {{ (void)t; return 0; }}
SDL_bool SDL_HasEvent(Uint32 t) {{ (void)t; return SDL_FALSE; }}
void SDL_PumpEvents(void) {{}}
void SDL_FilterEvents(SDL_EventFilter f, void *u) {{ (void)f;(void)u; }}
void SDL_Delay(Uint32 ms) {{ (void)ms; }}
SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 fl, int w, int h, int d, Uint32 fm) {{
    (void)fl;(void)d;(void)fm;
    SDL_Surface *s = calloc(1, sizeof(*s));
    s->w = w; s->h = h; s->pitch = w * 4; s->format = &g_fmt;
    s->pixels = calloc((size_t)w * (size_t)h, 4);
    return s;
}}
void SDL_FreeSurface(SDL_Surface *s) {{ if (s) {{ free(s->pixels); free(s); }} }}
Uint32 SDL_MapRGBA(const SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {{
    (void)fmt;
    return ((Uint32)a << 24) | ((Uint32)b << 16) | ((Uint32)g << 8) | r;
}}
int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rc, Uint32 col) {{
    if (!dst || !dst->pixels) return -1;
    SDL_Rect r = rc ? *rc : (SDL_Rect){{0, 0, dst->w, dst->h}};
    Uint8 cr = (Uint8)(col & 0xff), cg = (Uint8)((col >> 8) & 0xff),
          cb = (Uint8)((col >> 16) & 0xff), ca = (Uint8)((col >> 24) & 0xff);
    for (int y = r.y; y < r.y + r.h && y < dst->h; ++y) {{
        if (y < 0) continue;
        Uint8 *row = (Uint8 *)dst->pixels + y * dst->pitch;
        for (int x = r.x; x < r.x + r.w && x < dst->w; ++x) {{
            if (x < 0) continue;
            row[x * 4 + 0] = cr;
            row[x * 4 + 1] = cg;
            row[x * 4 + 2] = cb;
            row[x * 4 + 3] = ca;
        }}
    }}
    return 0;
}}
SDL_Texture *SDL_CreateTexture(SDL_Renderer *r, Uint32 f, int a, int w, int h) {{ (void)r;(void)f;(void)a;(void)w;(void)h; return NULL; }}
int SDL_UpdateTexture(SDL_Texture *t, const SDL_Rect *rc, const void *p, int pi) {{ (void)t;(void)rc;(void)p;(void)pi; return 0; }}
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s) {{ (void)r;(void)s; return NULL; }}
int SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 a, Uint8 b, Uint8 c, Uint8 d) {{ (void)r;(void)a;(void)b;(void)c;(void)d; return 0; }}
int SDL_RenderClear(SDL_Renderer *r) {{ (void)r; return 0; }}
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h) {{ (void)r; if (w) *w = 640; if (h) *h = 360; }}
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h) {{ (void)r; if (w) *w = 640; if (h) *h = 360; return 0; }}
int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d) {{ (void)r;(void)t;(void)s;(void)d; return 0; }}
void SDL_RenderPresent(SDL_Renderer *r) {{ (void)r; }}
void SDL_DestroyTexture(SDL_Texture *t) {{ (void)t; }}
SDL_Window *SDL_GetKeyboardFocus(void) {{ return NULL; }}
SDL_Window *SDL_GetMouseFocus(void) {{ return NULL; }}
SDL_Window *SDL_GetWindowFromID(Uint32 id) {{ (void)id; return NULL; }}
SDL_Renderer *SDL_GetRenderer(SDL_Window *w) {{ (void)w; return NULL; }}
void SDL_GetWindowSize(SDL_Window *w, int *ww, int *wh) {{ (void)w; if (ww) *ww = 640; if (wh) *wh = 360; }}
bool switch_capture_write(const char *d, const char *e, time_t t, bool (*fn)(void *, const char *), void *c, char *f, size_t sz) {{ (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true; }}
void switch_controls_release_touch(void) {{}}

static int g_header_lit_pixels = 0;
static int g_red_thumb_pixels = 0;
static int g_save_calls = 0;

static bool h_present(void *ctx, SDL_Surface *panel) {{
    (void)ctx;
    /* Check that Simplified Chinese header text ("游戏菜单" / "即时存档") drew bright pixels in header y=26..52 */
    int lit = 0;
    for (int y = 26; y < 52; ++y) {{
        const Uint8 *row = (const Uint8 *)panel->pixels + y * panel->pitch;
        for (int x = 24; x < 220; ++x) {{
            if (row[x * 4 + 0] > 0x90 && row[x * 4 + 1] > 0x90 && row[x * 4 + 2] > 0x90)
                ++lit;
        }}
    }}
    if (lit > g_header_lit_pixels) g_header_lit_pixels = lit;

    /* Check red PNG thumbnail rendered inside right-side preview box x=340..600, y=80..220 */
    int red = 0;
    for (int y = 80; y < 220; ++y) {{
        const Uint8 *row = (const Uint8 *)panel->pixels + y * panel->pitch;
        for (int x = 340; x < 600; ++x) {{
            if (row[x * 4 + 0] >= 0xd0 && row[x * 4 + 1] <= 0x40 && row[x * 4 + 2] <= 0x30)
                ++red;
        }}
    }}
    if (red > g_red_thumb_pixels) g_red_thumb_pixels = red;
    return true;
}}
static bool h_capture(void *c, const char *p) {{ (void)c;(void)p; return true; }}
static size_t h_options(void *c, bool m, SwitchMenuRow rows[SWITCH_MENU_ROWS]) {{ (void)c;(void)m;(void)rows; return 0; }}
static void h_activate(void *c, int a, int d, char st[SWITCH_MENU_STATUS]) {{ (void)c;(void)a;(void)d;(void)st; }}
static size_t h_qs_slots(void *c, SwitchMenuQuickSaveSlot slots[SWITCH_MENU_QUICKSAVE_SLOTS], bool *movie) {{
    (void)c;
    if (movie) *movie = false;
    for (int i = 0; i < SWITCH_MENU_QUICKSAVE_SLOTS; ++i) {{
        slots[i] = (SwitchMenuQuickSaveSlot){{ .slot = i + 1 }};
    }}
    slots[0].exists = true;
    slots[0].compatible = true;
    slots[0].timestamp_ms = 1700000000000.0;
    snprintf(slots[0].thumb_path, sizeof(slots[0].thumb_path), "{p1.as_posix()}");
    return SWITCH_MENU_QUICKSAVE_SLOTS;
}}
static bool h_qs_action(void *c, SwitchMenuQuickSaveOp op, int slot, char st[SWITCH_MENU_STATUS], bool *close_after) {{
    (void)c;(void)st;
    if (close_after) *close_after = false;
    if (op == SWITCH_MENU_QS_SAVE && slot == 1) {{
        g_save_calls++;
        return true;
    }}
    return false;
}}

int main(void) {{
    setenv("ALICEHUB_LANG", "zh", 1);
    SwitchMenu menu = {{
        .font = "fonts/VL-Gothic-Regular.ttf",
        .capture_extension = "png",
        .present = h_present,
        .capture = h_capture,
        .options = h_options,
        .activate = h_activate,
        .quicksave_slots = h_qs_slots,
        .quicksave_action = h_qs_action,
    }};
    assert(switch_menu_poll(&menu, NULL));
    assert(g_header_lit_pixels > 150); /* Proves CJK FreeType glyphs actually rendered pixels! */
    assert(g_red_thumb_pixels > 5000); /* Proves PNG thumbnail decoded & blitted cleanly! */
    assert(g_save_calls == 1);
    printf("CJK_FT_OK lit=%d red=%d\n", g_header_lit_pixels, g_red_thumb_pixels);
    return 0;
}}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], cwd=root, capture_output=True, text=True, check=True)
            self.assertIn("CJK_FT_OK", res.stdout)

    def test_quicksave_10_slot_picker_state_machine_and_thumbnail_cache(self):
        """End-to-end test of the 10-slot Quick Save picker state machine:
          - Switch OS language auto-detection (__SWITCH__ setGetSystemLanguage -> zh)
          - Selecting across slots 1..10
          - PNG decoding for RGB (Sub/Up/Avg/Paeth/None/Stored), RGBA, Palette, corrupt & missing files
          - Save (X) invalidates cached PNG immediately and displays updated preview
          - Load (A) blocked on empty & incompatible slots, succeeds & closes on occupied compatible slot
          - Delete (Y) requires explicit two-step confirmation ("删除槽位 1？" / "Delete Slot 1?"):
            B cancels, Left+A cancels, Up disarms, A confirms -> deletes and clears preview pixels
          - Zero leaks under ASan/LSan."""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            _write_switch_mock_headers(mock)

            png_red = root / "slot1_red.png"
            png_blue = root / "slot1_blue.png"
            png_rgba = root / "slot2_rgba.png"
            png_pal = root / "slot5_pal.png"
            png_stored = root / "slot3_stored.png"
            png_corrupt = root / "slot4_corrupt.png"

            # Exercise multiple PNG filter types & compression levels (stored=0, dynamic=6)
            png_red.write_bytes(_make_solid_rgb_png(32, 18, 0xE8, 0x20, 0x20, filt=1, compress_level=6))
            png_blue.write_bytes(_make_solid_rgb_png(32, 18, 0x20, 0x50, 0xF0, filt=3, compress_level=6))
            png_rgba.write_bytes(_make_solid_rgba_png(32, 18, 0x20, 0xD0, 0x30, 0xFF))
            png_stored.write_bytes(_make_solid_rgb_png(32, 18, 0xF0, 0xD0, 0x20, filt=2, compress_level=0))
            png_pal.write_bytes(_make_palette_png(32, 18, 0xC0, 0x40, 0xE0))
            png_corrupt.write_bytes(b"\x89PNG\r\n\x1a\n" + b"\x00\x00\x00\x0dIHDRcorrupt_payload_data")

            exe = root / "test_qs_picker"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address",
                    "-D__SWITCH__", '-DALICEHUB_ENGINE="xsystem4"',
                    "-I", str(mock), "-I", str(HUB),
                    str(HUB / "runtime_menu.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=rf"""
#include "runtime_menu.h"
#include "runtime_capture.h"
#include "controller_runtime.h"
#include <switch.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const u64 script[] = {{
    /* Open menu */
    HidNpadButton_L | HidNpadButton_R, 0,
    /* Main menu: 0=Resume, 1=Screenshot, 2=Quick save -> enter picker */
    HidNpadButton_Down, 0, HidNpadButton_Down, 0, HidNpadButton_A, 0,
    /* Slot 1 (Red RGB): press X (Save) -> overwrites Slot 1 PNG with Blue (sync mock stays open!) */
    HidNpadButton_X, 0,
    /* Press Y (Delete) -> arms confirm, then B cancels */
    HidNpadButton_Y, 0, HidNpadButton_B, 0,
    /* Press Y -> Left (select Cancel) -> A cancels */
    HidNpadButton_Y, 0, HidNpadButton_Left, 0, HidNpadButton_A, 0,
    /* Press Y -> Up disarms without deleting */
    HidNpadButton_Y, 0, HidNpadButton_Up, 0,
    /* Press Y -> A confirms delete of Slot 1 -> cache invalidated, Slot 1 becomes Empty */
    HidNpadButton_Y, 0, HidNpadButton_A, 0,
    /* Move Down to Slot 2 (RGBA Green) */
    HidNpadButton_Down, 0,
    /* Move Down to Slot 3 (Empty): A (Load) blocked, Y (Delete) blocked, X (Save) creates Yellow stored PNG */
    HidNpadButton_Down, 0, HidNpadButton_A, 0, HidNpadButton_Y, 0, HidNpadButton_X, 0,
    /* Move Down to Slot 4 (Corrupt PNG -> graceful No preview) */
    HidNpadButton_Down, 0,
    /* Move Down to Slot 5 (Palette Purple PNG) */
    HidNpadButton_Down, 0,
    /* Move Down to Slot 6 (Incompatible build -> A Load blocked) */
    HidNpadButton_Down, 0, HidNpadButton_A, 0,
    /* Move Up back to Slot 2 (Occupied & compatible) -> A (Load) succeeds & closes menu! */
    HidNpadButton_Up, 0, HidNpadButton_Up, 0, HidNpadButton_Up, 0, HidNpadButton_Up, 0, HidNpadButton_A, 0,
}};

static size_t script_pos;
static u64 cur_buttons;
static Uint8 key_state[SDL_NUM_SCANCODES];
static FT_GlyphSlotRec mock_glyph;
static FT_FaceRec mock_face = {{ .glyph = &mock_glyph }};
static SDL_PixelFormat mock_fmt = {{ .format = SDL_PIXELFORMAT_RGBA32 }};

void padInitializeDefault(PadState *p) {{ (void)p; }}
void padUpdate(PadState *p) {{
    (void)p;
    cur_buttons = script_pos < SDL_arraysize(script) ? script[script_pos++] : 0;
}}
u64 padGetButtons(const PadState *p) {{ (void)p; return cur_buttons; }}
u32 padGetStyleSet(const PadState *p) {{ (void)p; return 0; }}
Result plInitialize(int s) {{ (void)s; return 1; }}
Result plGetSharedFontByType(PlFontData *f, int t) {{ (void)f;(void)t; return 1; }}
void plExit(void) {{}}
Result setInitialize(void) {{ return 0; }}
Result setGetSystemLanguage(u64 *out) {{ *out = 42; return 0; }}
Result setMakeLanguage(u64 code, SetLanguage *out) {{ (void)code; *out = SetLanguage_ZHCN; return 0; }}
void setExit(void) {{}}

const Uint8 *SDL_GetKeyboardState(int *n) {{ if (n) *n = SDL_NUM_SCANCODES; return key_state; }}
Uint32 SDL_GetMouseState(int *x, int *y) {{ (void)x;(void)y; return 0; }}
int SDL_GetNumTouchDevices(void) {{ return 0; }}
SDL_TouchID SDL_GetTouchDevice(int i) {{ (void)i; return 0; }}
int SDL_GetNumTouchFingers(SDL_TouchID t) {{ (void)t; return 0; }}
bool SDL_HasEvent(Uint32 t) {{ (void)t; return false; }}
void SDL_PumpEvents(void) {{}}
void SDL_FilterEvents(SDL_EventFilter f, void *u) {{ (void)f;(void)u; }}
void SDL_Delay(Uint32 ms) {{ (void)ms; }}
SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 fl, int w, int h, int d, Uint32 fm) {{
    (void)fl;(void)d;(void)fm;
    SDL_Surface *s = calloc(1, sizeof(*s));
    s->w = w; s->h = h; s->pitch = w * 4; s->format = &mock_fmt;
    s->pixels = calloc((size_t)w * (size_t)h, 4);
    return s;
}}
void SDL_FreeSurface(SDL_Surface *s) {{ if (s) {{ free(s->pixels); free(s); }} }}
Uint32 SDL_MapRGBA(const SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {{
    (void)fmt;
    return ((Uint32)a << 24) | ((Uint32)b << 16) | ((Uint32)g << 8) | r;
}}
int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rc, Uint32 col) {{
    if (!dst || !dst->pixels) return -1;
    SDL_Rect r = rc ? *rc : (SDL_Rect){{0, 0, dst->w, dst->h}};
    Uint8 cr = (Uint8)(col & 0xff), cg = (Uint8)((col >> 8) & 0xff),
          cb = (Uint8)((col >> 16) & 0xff), ca = (Uint8)((col >> 24) & 0xff);
    for (int y = r.y; y < r.y + r.h && y < dst->h; ++y) {{
        if (y < 0) continue;
        Uint8 *row = (Uint8 *)dst->pixels + y * dst->pitch;
        for (int x = r.x; x < r.x + r.w && x < dst->w; ++x) {{
            if (x < 0) continue;
            row[x * 4 + 0] = cr;
            row[x * 4 + 1] = cg;
            row[x * 4 + 2] = cb;
            row[x * 4 + 3] = ca;
        }}
    }}
    return 0;
}}
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s) {{ (void)r;(void)s; return NULL; }}
int SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 a, Uint8 b, Uint8 c, Uint8 d) {{ (void)r;(void)a;(void)b;(void)c;(void)d; return 0; }}
int SDL_RenderClear(SDL_Renderer *r) {{ (void)r; return 0; }}
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h) {{ (void)r; if (w) *w = 640; if (h) *h = 360; }}
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h) {{ (void)r; if (w) *w = 640; if (h) *h = 360; return 0; }}
int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d) {{ (void)r;(void)t;(void)s;(void)d; return 0; }}
void SDL_RenderPresent(SDL_Renderer *r) {{ (void)r; }}
void SDL_DestroyTexture(SDL_Texture *t) {{ (void)t; }}

/* Record rendered UTF-8 codepoints to verify Chinese localization strings rendered via __SWITCH__ auto-detect! */
static uint32_t frame_cps[4096];
static size_t frame_cp_len;
static bool saw_zh_menu_title;
static bool saw_zh_delete_prompt;
static bool saw_red_thumb, saw_blue_thumb, saw_green_thumb, saw_yellow_thumb, saw_purple_thumb;
static bool saw_cleared_after_delete;

int FT_Init_FreeType(FT_Library *l) {{ *l = (void *)1; return 0; }}
int FT_Done_FreeType(FT_Library l) {{ (void)l; return 0; }}
int FT_New_Face(FT_Library l, const char *p, long i, FT_Face *f) {{ (void)l;(void)p;(void)i; *f = &mock_face; return 0; }}
int FT_New_Memory_Face(FT_Library l, const unsigned char *d, long s, long i, FT_Face *f) {{ (void)l;(void)d;(void)s;(void)i; *f = &mock_face; return 0; }}
int FT_Done_Face(FT_Face f) {{ (void)f; return 0; }}
int FT_Set_Pixel_Sizes(FT_Face f, unsigned w, unsigned h) {{ (void)f;(void)w;(void)h; return 0; }}
int FT_Load_Char(FT_Face f, unsigned long c, int fl) {{
    (void)f;(void)fl;
    if (frame_cp_len < SDL_arraysize(frame_cps))
        frame_cps[frame_cp_len++] = (uint32_t)c;
    return 1;
}}
bool switch_capture_write(const char *d, const char *e, time_t t, bool (*fn)(void *, const char *), void *c, char *f, size_t sz) {{ (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true; }}
void switch_controls_release_touch(void) {{}}

static bool frame_has_seq(const uint32_t *seq, size_t n) {{
    if (n == 0 || frame_cp_len < n) return false;
    for (size_t i = 0; i + n <= frame_cp_len; ++i) {{
        if (memcmp(frame_cps + i, seq, n * sizeof(uint32_t)) == 0)
            return true;
    }}
    return false;
}}

typedef struct {{
    SwitchMenuQuickSaveSlot slots[SWITCH_MENU_QUICKSAVE_SLOTS];
    int save_calls;
    int delete_calls;
    int load_ok_calls;
    int load_blocked_calls;
    bool slot1_deleted;
}} State;

static bool h_present(void *ctx, SDL_Surface *panel) {{
    State *st = ctx;
    /* "即时存档" = U+5373 U+65F6 U+5B58 U+6863 */
    static const uint32_t zh_qs[4] = {{0x5373, 0x65F6, 0x5B58, 0x6863}};
    /* "删除槽位 1？" = U+5220 U+9664 U+69FD U+4F4D ' ' '1' U+FF1F */
    static const uint32_t zh_del1[7] = {{0x5220, 0x9664, 0x69FD, 0x4F4D, ' ', '1', 0xFF1F}};
    if (frame_has_seq(zh_qs, 4)) saw_zh_menu_title = true;
    if (frame_has_seq(zh_del1, 7)) saw_zh_delete_prompt = true;
    frame_cp_len = 0;

    /* Sample center pixel of the right-side thumbnail preview box (472, 152). */
    const Uint8 *px = (const Uint8 *)panel->pixels + 152 * panel->pitch + 472 * 4;
    if (px[0] == 0xE8 && px[1] == 0x20 && px[2] == 0x20) saw_red_thumb = true;
    if (px[0] == 0x20 && px[1] == 0x50 && px[2] == 0xF0) saw_blue_thumb = true;
    if (px[0] == 0x20 && px[1] == 0xD0 && px[2] == 0x30) saw_green_thumb = true;
    if (px[0] == 0xF0 && px[1] == 0xD0 && px[2] == 0x20) saw_yellow_thumb = true;
    if (px[0] == 0xC0 && px[1] == 0x40 && px[2] == 0xE0) saw_purple_thumb = true;
    if (st->slot1_deleted && px[0] == 0x0D && px[1] == 0x14 && px[2] == 0x22)
        saw_cleared_after_delete = true;
    return true;
}}

static bool h_capture(void *c, const char *p) {{ (void)c;(void)p; return true; }}
static size_t h_options(void *c, bool m, SwitchMenuRow rows[SWITCH_MENU_ROWS]) {{ (void)c;(void)m;(void)rows; return 0; }}
static void h_activate(void *c, int a, int d, char st[SWITCH_MENU_STATUS]) {{ (void)c;(void)a;(void)d;(void)st; }}

static size_t h_qs_slots(void *ctx, SwitchMenuQuickSaveSlot out[SWITCH_MENU_QUICKSAVE_SLOTS], bool *movie) {{
    State *st = ctx;
    if (movie) *movie = false;
    memcpy(out, st->slots, sizeof(st->slots));
    return SWITCH_MENU_QUICKSAVE_SLOTS;
}}

static bool h_qs_action(void *ctx, SwitchMenuQuickSaveOp op, int slot, char status[SWITCH_MENU_STATUS], bool *close_after) {{
    State *st = ctx;
    if (close_after) *close_after = false;
    SwitchMenuQuickSaveSlot *s = &st->slots[slot - 1];
    if (op == SWITCH_MENU_QS_SAVE) {{
        st->save_calls++;
        s->exists = true;
        s->compatible = true;
        s->timestamp_ms = 1700000099000.0;
        if (slot == 1) {{
            /* Overwrite SAME path on disk with blue PNG to prove cache invalidation! */
            FILE *in = fopen("{png_blue.as_posix()}", "rb");
            FILE *out = fopen("{png_red.as_posix()}", "wb");
            assert(in && out);
            char buf[4096];
            size_t n;
            while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
                assert(fwrite(buf, 1, n, out) == n);
            fclose(in);
            fclose(out);
            snprintf(s->thumb_path, sizeof(s->thumb_path), "{png_red.as_posix()}");
        }} else if (slot == 3) {{
            snprintf(s->thumb_path, sizeof(s->thumb_path), "{png_stored.as_posix()}");
        }}
        snprintf(status, SWITCH_MENU_STATUS, "Saved slot %d", slot);
        return true;
    }}
    if (op == SWITCH_MENU_QS_DELETE) {{
        assert(slot == 1 && s->exists);
        st->delete_calls++;
        st->slot1_deleted = true;
        s->exists = false;
        s->compatible = false;
        s->timestamp_ms = 0;
        s->thumb_path[0] = 0;
        snprintf(status, SWITCH_MENU_STATUS, "Deleted slot %d", slot);
        return true;
    }}
    if (op == SWITCH_MENU_QS_LOAD) {{
        if (!s->exists || !s->compatible) {{
            st->load_blocked_calls++;
            snprintf(status, SWITCH_MENU_STATUS, "Cannot load slot %d", slot);
            return false;
        }}
        st->load_ok_calls++;
        if (close_after) *close_after = true;
        return true;
    }}
    return false;
}}

int main(void) {{
    unsetenv("ALICEHUB_LANG");
    unsetenv("ALICEHUB_DATA_DIR");
    unsetenv("ALICEHUB_ROOT");
    unsetenv("ALICEHUB_RUNTIME_MENU_SYS_LANG");

    State st;
    memset(&st, 0, sizeof(st));
    for (int i = 0; i < SWITCH_MENU_QUICKSAVE_SLOTS; ++i)
        st.slots[i].slot = i + 1;
    st.slots[0].exists = true; st.slots[0].compatible = true; st.slots[0].timestamp_ms = 1700000000000.0;
    snprintf(st.slots[0].thumb_path, sizeof(st.slots[0].thumb_path), "{png_red.as_posix()}");
    st.slots[1].exists = true; st.slots[1].compatible = true; st.slots[1].timestamp_ms = 1700000001000.0;
    snprintf(st.slots[1].thumb_path, sizeof(st.slots[1].thumb_path), "{png_rgba.as_posix()}");
    /* Slot 3 empty */
    st.slots[3].exists = true; st.slots[3].compatible = true; st.slots[3].timestamp_ms = 1700000003000.0;
    snprintf(st.slots[3].thumb_path, sizeof(st.slots[3].thumb_path), "{png_corrupt.as_posix()}");
    st.slots[4].exists = true; st.slots[4].compatible = true; st.slots[4].timestamp_ms = 1700000004000.0;
    snprintf(st.slots[4].thumb_path, sizeof(st.slots[4].thumb_path), "{png_pal.as_posix()}");
    st.slots[5].exists = true; st.slots[5].compatible = false; st.slots[5].timestamp_ms = 1700000005000.0;
    snprintf(st.slots[5].thumb_path, sizeof(st.slots[5].thumb_path), "/nonexistent/missing.png");

    SwitchMenu menu = {{
        .font = "mock.ttf",
        .capture_extension = "png",
        .present = h_present,
        .capture = h_capture,
        .options = h_options,
        .activate = h_activate,
        .quicksave_slots = h_qs_slots,
        .quicksave_action = h_qs_action,
    }};

    assert(switch_menu_poll(&menu, &st));
    assert(script_pos == SDL_arraysize(script));
    assert(saw_zh_menu_title);
    assert(saw_zh_delete_prompt);
    assert(saw_red_thumb);
    assert(saw_blue_thumb);
    assert(saw_cleared_after_delete);
    assert(saw_green_thumb);
    assert(saw_yellow_thumb);
    assert(saw_purple_thumb);
    assert(st.save_calls == 2);
    assert(st.delete_calls == 1);
    assert(st.load_blocked_calls == 2);
    assert(st.load_ok_calls == 1);
    assert(!st.slots[0].exists);
    assert(st.slots[2].exists);
    printf("QS_PICKER_OK\n");
    return 0;
}}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], cwd=root, capture_output=True, text=True, check=True)
            self.assertIn("QS_PICKER_OK", res.stdout)


if __name__ == "__main__":
    unittest.main()
