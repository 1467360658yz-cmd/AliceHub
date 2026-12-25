"""Host tests for the Switch hub's SD model, launch requests, and save transfers."""
from pathlib import Path
import re
import shlex
import struct
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile
import zlib

from switch_import_checks import SwitchImportTest
from switch_mod_checks import SwitchModsTest


REPO = Path(__file__).resolve().parents[3]
HUB = REPO / "cmake/switch/hub"
ENGINE = REPO / "xsystem4"
SYS4 = ENGINE / "subprojects/libsys4"

class SwitchScreenRegistryTest(unittest.TestCase):
    def test_registry_has_space_for_all_declared_hub_screens(self):
        app = (HUB / "app.c").read_text()
        capacity = int(re.search(r"const HubScreen \*screens\[(\d+)\];", app)[1])
        count = 0
        for path in HUB.glob("*.c"):
            declarations = re.findall(r"static const HubScreen \w+(?:\[\])? = \{(.*?)\};",
                                      path.read_text(), re.S)
            count += sum(max(1, initializer.count("{")) for initializer in declarations)
        self.assertLessEqual(count, capacity, f"{count} hub screens need room in the registry")


class SwitchArtworkTest(unittest.TestCase):
    def test_shared_artwork_preserves_catalog_aliases_and_limits_packaged_size(self):
        from PIL import Image

        android = REPO / "project/app/src/main"
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp)
            subprocess.run(["python3", str(HUB.parent / "generate_artwork.py"),
                            str(android), tmp, str(output / "romfs")], check=True)
            aliases = set((output / "artwork_index.inc").read_text(encoding="utf-8").splitlines())
            for key in ("gakuenking", "rance1digest", "rance10"):
                self.assertIn(f'    {{"{key}", "{key}"}},', aliases)
                with Image.open(output / "romfs/artwork" / f"{key}.jpg") as image:
                    self.assertEqual((image.format, image.size), ("JPEG", (200, 156)))
            self.assertIn('    {"学园king", "gakuenking"},', aliases)
            self.assertIn('    {"ranceidigest", "rance1digest"},', aliases)
            with Image.open(output / "alicehub-icon.jpg") as image:
                self.assertEqual((image.format, image.size), ("JPEG", (256, 256)))
            self.assertLess(sum(path.stat().st_size for path in (output / "romfs/artwork").iterdir()),
                            2 * 1024 * 1024)

            (output / "romfs").rename(output / "romfs:")
            game = output / "Renamed"
            game.mkdir()
            marker = game / ".alicehub-online-v1"
            marker.write_text("gakuenking")
            packages = subprocess.run(["pkg-config", "--cflags", "--libs", "libpng", "libjpeg"],
                                      check=True, capture_output=True, text=True)
            executable = output / "check"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", tmp,
                            "-DALICEHUB_BUNDLED_ARTWORK", "-I", str(HUB.parent),
                            str(HUB.parent / "picker_art.c"), "-x", "c", "-",
                            "-o", str(executable), *shlex.split(packages.stdout)],
                           input=r"""
#include "picker_art.h"
#include <assert.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    assert(argc == 2);
    uint16_t *art = picker_art_cover(argv[1], 250, 194);
    assert(art);
    free(art);
    return 0;
}
""", text=True, check=True)
            for name in ("学园KING", "Rance I Digest"):
                (output / name).mkdir()
                subprocess.run([str(executable), name], cwd=output, check=True)
            subprocess.run([str(executable), "Renamed"], cwd=output, check=True)
            bundled = output / "romfs:/artwork/gakuenking.jpg"
            cached = marker.with_suffix(".icon.jpg")
            self.assertEqual(cached.read_bytes(), bundled.read_bytes())
            bundled.unlink()
            subprocess.run([str(executable), "Renamed"], cwd=output, check=True)

class SwitchRuntimeCaptureTest(unittest.TestCase):
    def test_captures_do_not_overwrite_and_failures_are_removed(self):
        with tempfile.TemporaryDirectory() as tmp:
            executable = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(HUB),
                 str(HUB / "runtime_capture.c"), "-x", "c", "-", "-o", str(executable)],
                input=r"""
#include "runtime_capture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool save(void *context, const char *path)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputc('X', fp) == 'X' && !fclose(fp));
    return !context;
}

int main(void)
{
    char path[128];
    assert(switch_capture_write("screenshots", "bmp", 0, save, NULL, path, sizeof(path)));
    assert(!strcmp(path, "screenshots/19700101-000000-000.bmp") && !access(path, F_OK));
    assert(!switch_capture_write("screenshots", "bmp", 0, save, path, path, sizeof(path)));
    assert(access("screenshots/19700101-000000-001.bmp", F_OK) != 0);
    assert(switch_capture_write("screenshots", "bmp", 0, save, NULL, path, sizeof(path)));
    assert(!strcmp(path, "screenshots/19700101-000000-001.bmp") && !access(path, F_OK));
    assert(!access("screenshots/19700101-000000-000.bmp", F_OK));
    assert(!switch_capture_write("screenshots", "bmp", 0, save, NULL, path, 1));
    assert(access("screenshots/19700101-000000-002.bmp", F_OK) != 0);
}
""", text=True, check=True,
            )
            subprocess.run([str(executable)], cwd=tmp, check=True)


class SwitchRuntimeCtrlTest(unittest.TestCase):
    def test_ctrl_skip_advances_messages_without_sending_key_events(self):
        source = (REPO / "xsystem35/src/event.c").read_text()
        sources = [
            (source, ("event_rawkey_down", "set_raw_key", "event_reset_input_state")),
            ((REPO / "xsystem35/modules/SACT/sprite_event.c").read_text(), ("sact_wait_skip_level",)),
            ((REPO / "xsystem35/modules/SACT/sprite_msg.c").read_text(), ("smsg_keywait",)),
        ]
        funcs = "\n".join(re.search(rf"^(?:static )?\w+ {name}\([^\n]*\) \{{\n.*?^\}}",
                                    source, re.M | re.S).group()
                          for source, names in sources for name in names)
        with tempfile.TemporaryDirectory() as tmp:
            executable = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-D__SWITCH__", "-Wall", "-Wextra", "-Werror",
                 "-Wno-unused-parameter", "-x", "c", "-", "-o", str(executable)],
                input=r"""
#include <assert.h>
#include <stdbool.h>
#include <string.h>
enum { NUM_KEYCODES = 256, KEY_CTRL = 17, KEY_A = 65 };
enum { AGSEVENT_KEY_PRESS, AGSEVENT_KEY_RELEASE };
enum { KEYWAIT_NONE, KEYWAIT_MESSAGE, KEYWAIT_BACKLOG, KEYWAIT_NONCANCELABLE };
static int mouseb, joyinfo, switch_joy_buttons, ctrl_events;
static struct { int waittype, waitkey; bool zhiding; } sact;
static struct { bool is_quit; } engine, *nact = &engine;
struct markinfo { int interval, sp, cg; };
static bool RawKeyInfo[NUM_KEYCODES], skip, last_down;
static bool touch_phase_active, touch_phase_observed;
static int touch_applied_button;
static int mouse_to_rawkey(int button) { (void)button; return 0; }
static void reset_touch_input_state(bool emit_release) { (void)emit_release; }
static int waits, input_polls;
static bool switch_menu35_ctrl_skip(void) { return skip; }
static bool msgskip_isSkipping(void) { return false; }
static int sys_getInputInfo(void) { return ++input_polls; }
static int sys_get_ticks(void) { return 0; }
static int setupmark(int a, int b, struct markinfo *m) { return 0; }
static void update_mark(int sp, int cg) {}
void event_reset_input_state(void);
static void sys_keywait(int time, int flags)
{
    switch (++waits) {
    case 1:
        assert(sact.waittype == KEYWAIT_MESSAGE);
        sact.waittype = KEYWAIT_BACKLOG;
        skip = true;
        event_reset_input_state();
        break;
    case 2:
        assert(sact.waittype == KEYWAIT_BACKLOG);
        assert(sact.waitkey == -1);
        sact.waittype = KEYWAIT_MESSAGE;
        break;
    default:
        assert(false);
    }
}
static void send_agsevent(int type, int code)
{
    if (code != KEY_CTRL)
        return;
    ++ctrl_events;
    last_down = type == AGSEVENT_KEY_PRESS;
}
""" + funcs + r"""
int main(void)
{
    event_reset_input_state();
    assert(!event_rawkey_down(KEY_CTRL) && ctrl_events == 0);
    assert(smsg_keywait(0, 0, 0) == 0 && waits == 2 && sact.waittype == KEYWAIT_NONE);
    assert(smsg_keywait(0, 0, 0) == 0 && waits == 2 && input_polls == 1);
    assert(event_rawkey_down(KEY_CTRL) && ctrl_events == 0);
    set_raw_key(KEY_A, true);
    event_reset_input_state();
    assert(event_rawkey_down(KEY_CTRL) && !event_rawkey_down(KEY_A) && ctrl_events == 0);
    skip = false;
    event_reset_input_state();
    assert(!event_rawkey_down(KEY_CTRL) && ctrl_events == 0);
    set_raw_key(KEY_CTRL, true);
    assert(event_rawkey_down(KEY_CTRL) && ctrl_events == 1 && last_down);
    set_raw_key(KEY_CTRL, false);
    assert(!event_rawkey_down(KEY_CTRL) && ctrl_events == 2 && !last_down);
}
""", text=True, check=True,
            )
            subprocess.run([str(executable)], check=True)


    def test_ctrl_skip_during_native_dialogue(self):
        source = (REPO / "xsystem35/src/input.c").read_text()
        funcs = "\n".join(re.search(rf"^(?:static )?\w+ {name}\([^\n]*\) \{{\n.*?^\}}",
                                    source, re.M | re.S).group()
                          for name in ("menu_skip", "sys_keywait", "sys_wait_key_release_once", "sys_hit_any_key"))
        with tempfile.TemporaryDirectory() as tmp:
            executable = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-D__SWITCH__", "-Wall", "-Wextra", "-Werror",
                 "-x", "c", "-", "-o", str(executable)],
                input=r"""
#include <assert.h>
#include <stdbool.h>
#include <limits.h>
enum { KEYWAIT_CANCELABLE = 1, KEYWAIT_SKIPPABLE = 2, KEYWAIT_CTRL_CANCELABLE = 4,
       KEYWAIT_MENU_SKIP = 8, MSGSKIP_STOP_ON_CLICK = 1, KEY_CTRL = 17 };
static int ticks, polls, marks;
static bool skip;
static void callback(void) {}
static struct { bool is_quit, messagewait_cancelled; void (*callback)(void); }
    engine = { .callback = callback }, *nact = &engine;
static int hak_ignore_mask = -1, hak_releasewait_mask = 16;
static bool switch_menu35_ctrl_skip(void) { return skip; }
static bool msgskip_isSkipping(void) { return false; }
static int msgskip_getFlags(void) { return 0; }
static void msgskip_activate(bool enabled) { assert(!enabled); }
static void sys_sleep(int duration) { ticks += duration; }
static void sys_wait_vsync(void) { ticks += 16; }
static int sys_get_ticks(void) { return ticks; }
static void texthook_keywait(void) {}
static void cancel_yield(void) {}
static void msg_hitAnyKey(void) { ++marks; }
static bool event_rawkey_down(int code) { assert(code == KEY_CTRL); return true; }
static bool event_is_touch_button_active(void) { return false; }
static bool sys_is_quit_requested(void) { return false; }
static void nact_quit(bool force) { (void)force; }
static int sys_getInputInfo(void)
{
    assert(polls < 2);
    skip = ++polls == 2;
    return 0;
}
""" + funcs + r"""
int main(void)
{
    skip = true;
    sys_hit_any_key();
    assert(polls == 0 && marks == 0);
    skip = false;
    sys_hit_any_key();
    assert(polls == 2 && marks == 1 && skip);
    polls = 0;
    skip = false;
    nact->messagewait_cancelled = true;
    sys_hit_any_key();
    assert(polls == 2 && marks == 2 && skip && !nact->messagewait_cancelled);
}
""", text=True, check=True,
            )
            subprocess.run([str(executable)], check=True)


    def test_streamer_row_requires_engine_capability(self):
        source = (HUB / "runtime_menu_system4.c").read_text()
        locks = source[source.index("enum { CTRL_SKIP"):source.index("static const int font_steps")]
        options = re.search(r"^static size_t options[^\n]*\n\{\n.*?^\}", source, re.M | re.S).group()
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "SDL.h").write_text(
                "typedef struct SDL_Surface SDL_Surface; typedef struct SDL_Renderer SDL_Renderer;\n")
            executable = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(ENGINE / "include"),
                 "-I", tmp, "-I", str(HUB), "-x", "c", "-", "-o", str(executable)],
                input=r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "modifier_api.h"
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_strlcpy(out, in, size) snprintf(out, size, "%s", in)
#include "runtime_menu.h"
static bool supported;
bool modifier_api_has_streamer_mode(void) { return supported; }
bool modifier_api_get_ctrl_skip(void) { return false; }
int modifier_api_get_game_speed(void) { return 100; }
int modifier_api_get_font_scale(void) { return 100; }
int modifier_api_get_scrollbar_scale(void) { return 100; }
static int current_upscaler_mode(void) { return 0; }
static const char *upscaler_label(int mode) { (void)mode; return "Default"; }
int modifier_api_get_game_lock_mask(const char *game)
{
    assert(!strcmp(game, "rance10"));
    return 1 << 10;
}
""" + locks + r"""
static const LiveLocks *current_locks(void) { return supported_locks; }
""" + options + r"""
int main(void)
{
    setenv("ALICEHUB_LANG", "en", 1);
    SwitchMenuRow rows[SWITCH_MENU_ROWS];
    assert(options(NULL, true, rows) == 11);
    for (int i = 0; i < 11; i++)
        assert(rows[i].action == LOCK_BASE + i);
    assert(!strcmp(rows[10].value, "On"));
    assert(!rows[10].confirm);
    assert(rows[8].confirm && rows[9].confirm && !rows[0].confirm);
    supported = true;
    assert(options(NULL, true, rows) == 12);
    assert(!strcmp(rows[11].label, "Streamer mode") && rows[11].action == LOCK_BASE + 11 && !rows[11].confirm);
}
""", text=True, check=True,
            )
            subprocess.run([str(executable)], check=True)

    def test_runtime_menu_two_step_confirmation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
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
    SDL_SCANCODE_RETURN, SDL_SCANCODE_ESCAPE, SDL_SCANCODE_F1, SDL_NUM_SCANCODES = 16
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
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { int unused; } PadState;
enum {
    HidNpadButton_A = 1ULL << 0,
    HidNpadButton_B = 1ULL << 1,
    HidNpadButton_X = 1ULL << 2,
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
    PlSharedFontType_Total = 6
};
#define R_SUCCEEDED(r) ((r) == 0)
typedef int Result;
typedef struct { const unsigned char *address; size_t size; } PlFontData;
void padInitializeDefault(PadState *pad);
void padUpdate(PadState *pad);
u64 padGetButtons(const PadState *pad);
u32 padGetStyleSet(const PadState *pad);
Result plInitialize(int service);
Result plGetSharedFontByType(PlFontData *font, int type);
void plExit(void);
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
            exe = root / "test_runtime_menu"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 '-DALICEHUB_ENGINE="xsystem4"',
                 "-I", str(mock), "-I", str(HUB),
                 str(HUB / "runtime_menu.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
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

static const u64 script[] = {
    /* 0: poll entry open chord */
    HidNpadButton_L | HidNpadButton_R,
    /* 1: neutral latch */
    0,
    /* 2..4: navigate from Resume(0) -> Capture(1) -> Live modifiers(2) and open */
    HidNpadButton_Down, 0, HidNpadButton_Down, 0, HidNpadButton_A, 0,
    /* Low-risk adjustable row 0: RIGHT activates immediately on 1 press */
    HidNpadButton_Right, 0,
    /* Move to high-risk adjustable lock row 1 (currently Off, confirm=true) */
    HidNpadButton_Down, 0,
    /* First RIGHT arms without calling activate */
    HidNpadButton_Right, 0,
    /* Second RIGHT and LEFT while armed must NOT activate */
    HidNpadButton_Right, 0, HidNpadButton_Left, 0,
    /* B cancels armed confirmation WITHOUT leaving Live modifiers page */
    HidNpadButton_B, 0,
    /* First A re-arms on row 1 (proves we stayed on modifiers page) */
    HidNpadButton_A, 0,
    /* UP while armed disarms and moves to row 0 */
    HidNpadButton_Up, 0,
    /* Move back DOWN to row 1 and press A -> only arms, does NOT activate */
    HidNpadButton_Down, 0, HidNpadButton_A, 0,
    /* Second A confirms -> activates lock (turns ON) */
    HidNpadButton_A, 0,
    /* Lock is now ON (confirm=false) -> LEFT disables immediately on 1 press */
    HidNpadButton_Left, 0,
    /* Move DOWN to high-risk one-shot action row 2 (action=0, adjustable=false, confirm=true) */
    HidNpadButton_Down, 0,
    /* LEFT/RIGHT on non-adjustable row ignored */
    HidNpadButton_Right, 0,
    /* First A arms */
    HidNpadButton_A, 0,
    /* DOWN at last row still disarms */
    HidNpadButton_Down, 0,
    /* First A re-arms (would have fired immediately if DOWN hadn't disarmed!) */
    HidNpadButton_A, 0,
    /* Second A confirms -> fires one-shot action */
    HidNpadButton_A, 0,
    /* Arm again, then OPEN (L+R) closes without firing */
    HidNpadButton_A, 0, HidNpadButton_L | HidNpadButton_R, 0,
};
static size_t script_pos;
static u64 current_buttons;
static Uint8 key_state[SDL_NUM_SCANCODES];
static FT_GlyphSlotRec mock_glyph;
static FT_FaceRec mock_face = { .glyph = &mock_glyph };
static SDL_PixelFormat mock_fmt;

void padInitializeDefault(PadState *pad) { (void)pad; }
void padUpdate(PadState *pad)
{
    (void)pad;
    current_buttons = script_pos < SDL_arraysize(script) ? script[script_pos++] : 0;
}
u64 padGetButtons(const PadState *pad) { (void)pad; return current_buttons; }
u32 padGetStyleSet(const PadState *pad) { (void)pad; return 0; }
const Uint8 *SDL_GetKeyboardState(int *n) { if (n) *n = SDL_NUM_SCANCODES; return key_state; }
Uint32 SDL_GetMouseState(int *x, int *y) { (void)x; (void)y; return 0; }
int SDL_GetNumTouchDevices(void) { return 0; }
SDL_TouchID SDL_GetTouchDevice(int i) { (void)i; return 0; }
int SDL_GetNumTouchFingers(SDL_TouchID t) { (void)t; return 0; }
bool SDL_HasEvent(Uint32 type) { (void)type; return false; }
void SDL_PumpEvents(void) {}
void SDL_FilterEvents(SDL_EventFilter f, void *u) { (void)f; (void)u; }
void SDL_Delay(Uint32 ms) { (void)ms; }
SDL_Surface *SDL_CreateRGBSurfaceWithFormat(Uint32 fl, int w, int h, int d, Uint32 fm)
{
    (void)fl; (void)d; (void)fm;
    SDL_Surface *s = calloc(1, sizeof(*s));
    s->w = w; s->h = h; s->pitch = w * 4; s->format = &mock_fmt;
    s->pixels = calloc((size_t)w * (size_t)h, 4);
    return s;
}
void SDL_FreeSurface(SDL_Surface *s) { if (s) { free(s->pixels); free(s); } }
Uint32 SDL_MapRGBA(const SDL_PixelFormat *fmt, Uint8 r, Uint8 g, Uint8 b, Uint8 a)
{
    (void)fmt;
    return ((Uint32)a << 24) | ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}
int SDL_FillRect(SDL_Surface *dst, const SDL_Rect *rc, Uint32 col) { (void)dst; (void)rc; (void)col; return 0; }
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *r, SDL_Surface *s) { (void)r; (void)s; return NULL; }
int SDL_SetRenderDrawColor(SDL_Renderer *r, Uint8 a, Uint8 b, Uint8 c, Uint8 d) { (void)r; (void)a; (void)b; (void)c; (void)d; return 0; }
int SDL_RenderClear(SDL_Renderer *r) { (void)r; return 0; }
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h) { (void)r; if (w) *w = 640; if (h) *h = 360; }
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h) { (void)r; if (w) *w = 1280; if (h) *h = 720; return 0; }
int SDL_RenderCopy(SDL_Renderer *r, SDL_Texture *t, const SDL_Rect *s, const SDL_Rect *d) { (void)r;(void)t;(void)s;(void)d; return 0; }
void SDL_RenderPresent(SDL_Renderer *r) { (void)r; }
void SDL_DestroyTexture(SDL_Texture *t) { (void)t; }
static char frame_text[4096];
static size_t frame_text_len;
static bool saw_armed_value, saw_confirm_prompt, saw_cancelled;

int FT_Init_FreeType(FT_Library *lib) { *lib = (void *)1; return 0; }
int FT_Done_FreeType(FT_Library lib) { (void)lib; return 0; }
int FT_New_Face(FT_Library lib, const char *p, long i, FT_Face *f) { (void)lib;(void)p;(void)i; *f = &mock_face; return 0; }
int FT_New_Memory_Face(FT_Library lib, const unsigned char *d, long s, long i, FT_Face *f)
{ (void)lib;(void)d;(void)s;(void)i; *f = &mock_face; return 0; }
int FT_Done_Face(FT_Face f) { (void)f; return 0; }
Result plInitialize(int service) { (void)service; return 1; }
Result plGetSharedFontByType(PlFontData *font, int type) { (void)font; (void)type; return 1; }
void plExit(void) {}
int FT_Set_Pixel_Sizes(FT_Face f, unsigned w, unsigned h)
{
    (void)f; (void)w; (void)h;
    if (frame_text_len + 1 < sizeof(frame_text))
        frame_text[frame_text_len++] = '\n';
    return 0;
}
int FT_Load_Char(FT_Face f, unsigned long c, int fl)
{
    (void)f; (void)fl;
    if (frame_text_len + 1 < sizeof(frame_text))
        frame_text[frame_text_len++] = (char)c;
    return 1;
}
bool switch_capture_write(const char *d, const char *e, time_t t,
                          bool (*fn)(void *, const char *), void *c, char *f, size_t sz)
{ (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true; }
void switch_controls_release_touch(void) {}

typedef struct {
    bool low_lock;
    bool high_lock;
    int low_calls;
    int high_on_calls;
    int high_off_calls;
    int oneshot_calls;
    int present_calls;
} Harness;

static bool h_present(void *ctx, SDL_Surface *panel)
{
    Harness *h = ctx;
    (void)panel;
    frame_text[frame_text_len] = 0;
    if (strstr(frame_text, "[A] Confirm"))
        saw_armed_value = true;
    if (strstr(frame_text, "Confirm: Infinite gold? Press A again to apply, B to cancel"))
        saw_confirm_prompt = true;
    if (strstr(frame_text, "Cancelled."))
        saw_cancelled = true;
    frame_text_len = 0;
    h->present_calls++;
    return true;
}

static bool h_capture(void *ctx, const char *path) { (void)ctx; (void)path; return true; }

static size_t h_options(void *ctx, bool modifiers, SwitchMenuRow rows[SWITCH_MENU_ROWS])
{
    Harness *h = ctx;
    if (!modifiers)
        return 0;
    rows[0] = (SwitchMenuRow){.label = "Lock HP", .action = 10, .adjustable = true, .confirm = false};
    snprintf(rows[0].value, sizeof(rows[0].value), "%s", h->low_lock ? "On" : "Off");
    rows[1] = (SwitchMenuRow){.label = "Infinite gold", .action = 11, .adjustable = true, .confirm = !h->high_lock};
    snprintf(rows[1].value, sizeof(rows[1].value), "%s", h->high_lock ? "On" : "Off");
    rows[2] = (SwitchMenuRow){.label = "Max gold", .action = 0, .adjustable = false, .confirm = true};
    return 3;
}

static void h_activate(void *ctx, int action, int direction, char status[SWITCH_MENU_STATUS])
{
    Harness *h = ctx;
    (void)direction;
    if (action == 10) {
        h->low_lock = !h->low_lock;
        h->low_calls++;
    } else if (action == 11) {
        h->high_lock = !h->high_lock;
        if (h->high_lock) h->high_on_calls++;
        else h->high_off_calls++;
    } else if (action == 0) {
        h->oneshot_calls++;
        snprintf(status, SWITCH_MENU_STATUS, "Applied");
    } else {
        assert(false);
    }
}

int main(void)
{
    Harness h = {0};
    SwitchMenu menu = {
        .font = "mock.ttf", .capture_extension = "png",
        .present = h_present, .capture = h_capture,
        .options = h_options, .activate = h_activate,
    };
    assert(switch_menu_poll(&menu, &h));
    assert(script_pos == SDL_arraysize(script));
    assert(h.low_calls == 1 && h.low_lock);
    assert(h.high_on_calls == 1 && h.high_off_calls == 1 && !h.high_lock);
    assert(h.oneshot_calls == 1);
    assert(saw_armed_value && saw_confirm_prompt && saw_cancelled);
    assert(h.present_calls > 10);
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)

    def test_runtime_menu_high_risk_flags_system4_and_system35(self):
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
                "#define XSYSTEM35_HAS_UPSCALER_CONFIG 1\n"
                "struct xsystem35_upscaler_config {\n"
                "    char mode[32];\n"
                "    int strength, deblur, edge_threshold, softness, anti_ring, min_scale, vibrance, gamma;\n"
                "};\n"
                "void xsystem35_set_game_speed(int speed_pct);\n"
                "int xsystem35_get_game_speed(void);\n"
                "void xsystem35_set_font_scale(int font_pct);\n"
                "int xsystem35_get_font_scale(void);\n"
                "void xsystem35_reload_upscaler(void);\n"
                "void xsystem35_set_upscaler_config(const struct xsystem35_upscaler_config *cfg);\n",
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
    int master_pct;
    int bgm_pct;
    int se_pct;
    int voice_pct;
    unsigned mute_mask;
    bool has_voice;
    bool initialized;
};
void volume_set_user_overrides(int master_pct, int bgm_pct, int se_pct, int voice_pct, unsigned mute_mask);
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
            # Compile, link, and run real C++ tests for runtime_menu_system3.cpp
            # (Restart game + live locks & actions for rance41, rance42, gakuenking).
            (mock / "ags.h").write_text(
                "#pragma once\nclass AGS { public: bool save_screenshot(const char *); void update_screen(); };\n",
                encoding="utf-8",
            )
            (mock / "msgskip.h").write_text(
                "#pragma once\nclass MsgSkip { public: bool is_activated() const; void activate(bool); };\n",
                encoding="utf-8",
            )
            sys3_exe = root / "test_sys3_menu"
            subprocess.run(
                ["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 "-I", str(mock), "-I", str(HUB),
                 str(HUB / "runtime_menu_system3.cpp"),
                 "-x", "c++", "-", "-o", str(sys3_exe)],
                input=r"""
#include "runtime_menu.h"
#include "ags.h"
#include "msgskip.h"
#include "../../system3/system3_modifier.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

SDL_Renderer *g_renderer = reinterpret_cast<SDL_Renderer *>(1);
static int g_present_calls = 0;
void ags_request_present() { g_present_calls++; }

static bool g_skip_active = false;
bool AGS::save_screenshot(const char *) { return true; }
void AGS::update_screen() {}
bool MsgSkip::is_activated() const { return g_skip_active; }
void MsgSkip::activate(bool enabled) { g_skip_active = enabled; }

static const SwitchMenu *g_menu = nullptr;
static void *g_menu_ctx = nullptr;
bool switch_menu_poll(const SwitchMenu *menu, void *context) { g_menu = menu; g_menu_ctx = context; return true; }
bool switch_menu_lifecycle_pending(void) { return false; }
bool switch_menu_present_sdl(SDL_Renderer *, SDL_Surface *) { return true; }

static const char *g_sys3_game = "";
static int g_sys3_locks = 0;
static std::string g_sys3_last_action;
static int g_sys3_restarts = 0;

const char *system3_modifier_current_game() { return g_sys3_game; }
std::string system3_modifier_get_live_state_json() { return "{}"; }
void system3_modifier_set_game_locks(const char *game_id, int mask)
{
    assert(std::strcmp(game_id, g_sys3_game) == 0);
    g_sys3_locks = mask;
}
int system3_modifier_get_game_locks(const char *game_id)
{
    assert(std::strcmp(game_id, g_sys3_game) == 0);
    return g_sys3_locks;
}
void system3_modifier_apply_action(const char *action_spec)
{
    g_sys3_last_action = action_spec ? action_spec : "";
}
void system3_modifier_request_restart() { g_sys3_restarts++; }

static void check_sys3_game(const char *game, size_t n_actions, unsigned action_confirm_mask,
                            size_t n_locks, unsigned lock_confirm_mask)
{
    SwitchMenuRow rows[SWITCH_MENU_ROWS];
    g_sys3_game = game;
    g_sys3_locks = 0;
    size_t n = g_menu->options(g_menu_ctx, true, rows);
    assert(n == n_actions + n_locks);
    for (size_t i = 0; i < n_actions; ++i) {
        assert(!rows[i].adjustable);
        assert(rows[i].confirm == ((action_confirm_mask & (1u << i)) != 0));
    }
    for (size_t i = 0; i < n_locks; ++i) {
        assert(rows[n_actions + i].adjustable);
        assert(std::strcmp(rows[n_actions + i].value, "Off") == 0);
        assert(rows[n_actions + i].confirm == ((lock_confirm_mask & (1u << i)) != 0));
    }
    /* Toggle lock 0 ON and verify it flips to On and clears high-risk confirm when ON. */
    char status[SWITCH_MENU_STATUS] = {};
    g_menu->activate(g_menu_ctx, rows[n_actions].action, 1, status);
    assert(g_sys3_locks == 1);
    g_sys3_locks = static_cast<int>(lock_confirm_mask);
    assert(g_menu->options(g_menu_ctx, true, rows) == n);
    for (size_t i = 0; i < n_locks; ++i)
        assert(!rows[n_actions + i].confirm);
}

bool switch_menu_system3_poll(AGS *ags, MsgSkip *skip);

int main()
{
    AGS ags;
    MsgSkip skip;
    assert(switch_menu_system3_poll(&ags, &skip));
    assert(g_menu != nullptr);
    /* Reconstruct local context matching Game{&ags, &skip} */
    struct { AGS *a; MsgSkip *s; } ctx{&ags, &skip};
    g_menu_ctx = &ctx;

    SwitchMenuRow base[SWITCH_MENU_ROWS];
    size_t bn = g_menu->options(g_menu_ctx, false, base);
    assert(bn == 3);
    assert(std::strcmp(base[0].label, "Skip read text") == 0 && base[0].adjustable && !base[0].confirm);
    assert(std::strcmp(base[0].value, "Off") == 0);
    assert(std::strcmp(base[1].label, "Restart game") == 0 && base[1].confirm && base[1].close_after);
    assert(std::strcmp(base[2].label, "Close game") == 0 && base[2].confirm && base[2].close_after);

    char status[SWITCH_MENU_STATUS] = {};
    g_menu->activate(g_menu_ctx, base[0].action, 1, status);
    assert(g_skip_active);
    assert(g_menu->options(g_menu_ctx, false, base) == 3 && std::strcmp(base[0].value, "On") == 0);

    g_menu->activate(g_menu_ctx, base[1].action, 1, status);
    assert(g_sys3_restarts == 1);
    assert(!g_skip_active);
    g_sys3_last_action.clear();
    g_menu->activate(g_menu_ctx, base[2].action, 1, status);
    assert(g_sys3_last_action == "sys3_quit_game");

    /* Unknown / unsupported System 3 game exposes 0 modifier rows. */
    g_sys3_game = "";
    assert(g_menu->options(g_menu_ctx, true, base) == 0);
    g_sys3_game = "dps";
    assert(g_menu->options(g_menu_ctx, true, base) == 0);

    /* Verify all 3 supported System 3 modifier games. */
    check_sys3_game("rance41", 5, (1u << 2) | (1u << 3) | (1u << 4), 2, 0u);
    check_sys3_game("rance42", 5, (1u << 2) | (1u << 3) | (1u << 4), 2, 0u);
    check_sys3_game("gakuenking", 7, (1u << 1) | (1u << 5) | (1u << 6), 3, (1u << 2));

    /* Verify one-shot action dispatch & status message for gakuenking and rance41. */
    SwitchMenuRow rows[SWITCH_MENU_ROWS];
    g_sys3_game = "gakuenking";
    g_sys3_locks = 0;
    assert(g_menu->options(g_menu_ctx, true, rows) == 10);
    g_sys3_last_action.clear();
    status[0] = 0;
    g_menu->activate(g_menu_ctx, rows[0].action, 1, status);
    assert(g_sys3_last_action == "gk_money_add=10000");
    assert(std::strstr(status, "Queued") != nullptr);

    g_sys3_game = "rance41";
    assert(g_menu->options(g_menu_ctx, true, rows) == 7);
    g_sys3_last_action.clear();
    g_menu->activate(g_menu_ctx, rows[4].action, 1, status);
    assert(g_sys3_last_action == "r41_stats_boost");
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(sys3_exe)], cwd=root, check=True)

            menu_source = (HUB / "runtime_menu.c").read_text()
            menu_actions = re.search(r"enum \{\s+MENU_RESUME.*?\};", menu_source, re.S).group()
            menu_order = menu_source[menu_source.index("enum { MENU_SECTION_COUNT"):
                                     menu_source.index("static bool menu_order_save(")]
            menu_env = re.search(r"^static bool menu_env_nonempty\(.*?^\}", menu_source, re.M | re.S).group()
            build_rows = re.search(r"^static size_t build_rows\(.*?^\}", menu_source, re.M | re.S).group()
            exe = root / "test_high_risk_flags"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(mock), "-I", str(HUB), "-I", str(ENGINE / "include"),
                 str(HUB / "runtime_menu_system4.c"),
                 str(HUB / "runtime_menu_system35.c"),
                 str(HUB / "model.c"),
                 str(ENGINE / "src/cJSON.c"),
                 "-x", "c", "-", "-o", str(exe)],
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
#include "xsystem35_main.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

""" + menu_actions + menu_order + menu_env + build_rows + r"""
static const SwitchMenu *captured_menu;
static const char *s4_game = "";
static int s4_mask = 0;
static bool s4_streamer = true;
static const char *s35_game = "";
static int s35_locks = 0;

bool switch_menu_poll(const SwitchMenu *menu, void *context) { (void)context; captured_menu = menu; return true; }
bool switch_menu_confirm_dialog(const SwitchMenu *menu, void *context, const char *t, const char *m, const char *o, const char *c, bool *out) { (void)menu;(void)context;(void)t;(void)m;(void)o;(void)c; if (out) *out = true; return true; }
bool switch_menu_info_dialog(const SwitchMenu *menu, void *context, const char *t, const char *m, const char *o) { (void)menu;(void)context;(void)t;(void)m;(void)o; return true; }
bool switch_menu_capture(const SwitchMenu *menu, void *context, char *f, size_t s) { (void)menu;(void)context;(void)f;(void)s; return true; }
bool switch_menu_present_sdl(SDL_Renderer *r, SDL_Surface *p) { (void)r;(void)p; return true; }
bool gfx_switch_menu_present(void *c, SDL_Surface *p) { (void)c;(void)p; return true; }
bool gfx_switch_menu_capture(void *c, const char *p) { (void)c;(void)p; return true; }
bool save_screenshot(const char *p) { (void)p; return true; }
FILE *atomic_save_open(const char *p, const char *m, char **t) { (void)p;(void)m;(void)t; return NULL; }
bool atomic_save_commit(FILE *fp, const char *p, char *t, bool b) { (void)fp;(void)p;(void)t;(void)b; return false; }
void atomic_save_abort(FILE *fp, char *t) { (void)fp;(void)t; }

static int s4_restart_calls = 0;
static int s4_quit_calls = 0;
static bool s4_ctrl_skip = false;
static int s4_speed = 100;
static int s4_reload_upscaler_calls = 0;
static char s4_last_upscaler_json[128];
static int s35_speed = 100;
static int s35_font_scale = 100;
static int s35_reload_upscaler_calls = 0;
static char s35_last_upscaler_mode[64];
static char s35_last_action[64];
static bool s4_movie_playing = false;
static struct mixer_user_state s4_mixer = {100, 100, 100, 100, 0, true, true};
static struct volume_user_state s35_mixer = {100, 100, 100, 100, 0, true, true};
static int s35_mixer_apply_calls = 0;
static int s4_qs_last_slot = 0;
static int s4_qs_last_is_load = -1;
static int s4_qs_deleted_slot = 0;
int SDL_PushEvent(SDL_Event *event) { (void)event; return 1; }
const char *modifier_api_current_game(void) { return s4_game; }
bool modifier_api_has_streamer_mode(void) { return s4_streamer; }
bool modifier_api_get_ctrl_skip(void) { return s4_ctrl_skip; }
void modifier_api_set_ctrl_skip(bool v) { s4_ctrl_skip = v; }
bool modifier_api_is_movie_playing(void) { return s4_movie_playing; }
void modifier_api_restart_game(void) { s4_restart_calls++; }
void modifier_api_quit_game(void) { s4_quit_calls++; }
int modifier_api_get_font_scale(void) { return 100; }
int modifier_api_get_scrollbar_scale(void) { return 100; }
void modifier_api_set_ui_scale(int f, int s) { (void)f;(void)s; }
int modifier_api_get_game_speed(void) { return s4_speed; }
void modifier_api_set_game_speed(int pct) { s4_speed = pct; }
void modifier_api_reload_upscaler(void) { s4_reload_upscaler_calls++; }
bool modifier_api_set_upscaler_json(const char *json) {
    s4_reload_upscaler_calls++;
    snprintf(s4_last_upscaler_json, sizeof(s4_last_upscaler_json), "%s", json ? json : "");
    return true;
}
void mixer_get_user_volumes(struct mixer_user_state *out) { *out = s4_mixer; }
void mixer_set_user_volumes(int m, int b, int s, int v, unsigned mask) {
    s4_mixer.master_pct = m; s4_mixer.bgm_pct = b; s4_mixer.se_pct = s; s4_mixer.voice_pct = v; s4_mixer.mute_mask = mask;
}
char *quicksave_list_json(void) {
    const char *js = "{\"supported\":true,\"maxSlots\":10,\"slots\":["
        "{\"slot\":1,\"exists\":true,\"compatible\":true,\"timestampMs\":1700000000000},"
        "{\"slot\":2,\"exists\":true,\"compatible\":false,\"timestampMs\":1700000000000},"
        "{\"slot\":3,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":4,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":5,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":6,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":7,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":8,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":9,\"exists\":false,\"compatible\":false,\"timestampMs\":0},"
        "{\"slot\":10,\"exists\":true,\"compatible\":true,\"timestampMs\":1700000000000}]}";
    char *copy = malloc(strlen(js) + 1);
    strcpy(copy, js);
    return copy;
}
bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size) {
    (void)err_buf; (void)err_size;
    s4_qs_last_is_load = is_load ? 1 : 0;
    s4_qs_last_slot = slot;
    return true;
}
char *quicksave_delete_json(int slot) {
    s4_qs_deleted_slot = slot;
    const char *js = "{\"ok\":true}";
    char *copy = malloc(strlen(js) + 1);
    strcpy(copy, js);
    return copy;
}
static char s4_last_action[256];
static const char *s4_live_state_json = NULL;
char *modifier_api_get_live_state_json(void) {
    if (!s4_live_state_json) return NULL;
    char *copy = malloc(strlen(s4_live_state_json) + 1);
    strcpy(copy, s4_live_state_json);
    return copy;
}
int modifier_api_get_game_lock_mask(const char *g) { assert(!strcmp(g, s4_game)); return s4_mask; }
void modifier_api_set_game_lock_mask(const char *g, int m) { assert(!strcmp(g, s4_game)); s4_mask = m; }
void modifier_api_apply_live_action(const char *json) { snprintf(s4_last_action, sizeof(s4_last_action), "%s", json ? json : ""); }

const char *xsystem35_modifier_current_game(void) { return s35_game; }
int xsystem35_modifier_get_locks(void) { return s35_locks; }
void xsystem35_modifier_set_locks(int m) { s35_locks = m; }
void xsystem35_modifier_apply_action(const char *s) { snprintf(s35_last_action, sizeof(s35_last_action), "%s", s ? s : ""); }
int xsystem35_get_game_speed(void) { return s35_speed; }
void xsystem35_set_game_speed(int pct) { s35_speed = pct; }
int xsystem35_get_font_scale(void) { return s35_font_scale; }
void xsystem35_set_font_scale(int pct) { s35_font_scale = pct; }
void xsystem35_reload_upscaler(void) { s35_reload_upscaler_calls++; }
void xsystem35_set_upscaler_config(const struct xsystem35_upscaler_config *cfg) {
    s35_reload_upscaler_calls++;
    snprintf(s35_last_upscaler_mode, sizeof(s35_last_upscaler_mode), "%s", (cfg && cfg->mode[0]) ? cfg->mode : "");
}
void volume_get_user_overrides(struct volume_user_state *out) { *out = s35_mixer; }
void volume_set_user_overrides(int m, int b, int s, int v, unsigned mask) {
    s35_mixer.master_pct = m; s35_mixer.bgm_pct = b; s35_mixer.se_pct = s; s35_mixer.voice_pct = v; s35_mixer.mute_mask = mask;
}
void volume_apply_user_overrides(void) { s35_mixer_apply_calls++; }

static void check_sys4_game(const SwitchMenu *m, const char *game, unsigned expected_high_risk,
                            unsigned expected_action_confirm_mask)
{
    SwitchMenuRow rows[SWITCH_MENU_ROWS];
    s4_game = game;
    s4_mask = 0;
    size_t n = m->options(NULL, true, rows);
    assert(n > 0);
    size_t n_locks = 0;
    size_t n_actions = 0;
    for (size_t i = 0; i < n; ++i) {
        if (rows[i].adjustable) {
            bool want = (expected_high_risk & (1u << n_locks)) != 0;
            assert(rows[i].confirm == want);
            n_locks++;
        } else {
            bool want = (expected_action_confirm_mask & (1u << n_actions)) != 0;
            assert(rows[i].confirm == want);
            n_actions++;
        }
    }
    /* When all high-risk lock bits are enabled (ON), turning them OFF must not require confirm;
       one-shot actions keep their expected confirm mask. */
    s4_mask = (int)expected_high_risk;
    size_t n2 = m->options(NULL, true, rows);
    assert(n2 == n);
    size_t a2 = 0;
    for (size_t i = 0; i < n2; ++i) {
        if (rows[i].adjustable)
            assert(!rows[i].confirm);
        else {
            bool want = (expected_action_confirm_mask & (1u << a2)) != 0;
            assert(rows[i].confirm == want);
            a2++;
        }
    }
}

static void check_sys35_game(const SwitchMenu *m, const char *game, size_t n_actions,
                             unsigned action_confirm_mask, size_t n_locks, unsigned lock_confirm_mask)
{
    SwitchMenuRow rows[SWITCH_MENU_ROWS];
    s35_game = game;
    s35_locks = 0;
    size_t n = m->options(NULL, true, rows);
    assert(n == n_actions + n_locks);
    for (size_t i = 0; i < n_actions; ++i)
        assert(rows[i].confirm == ((action_confirm_mask & (1u << i)) != 0));
    for (size_t i = 0; i < n_locks; ++i)
        assert(rows[n_actions + i].confirm == ((lock_confirm_mask & (1u << i)) != 0));
    /* When locks are ON, turning them OFF must bypass confirm; one-shot actions stay confirmed. */
    s35_locks = (int)lock_confirm_mask;
    assert(m->options(NULL, true, rows) == n);
    for (size_t i = 0; i < n_actions; ++i)
        assert(rows[i].confirm == ((action_confirm_mask & (1u << i)) != 0));
    for (size_t i = 0; i < n_locks; ++i)
        assert(!rows[n_actions + i].confirm);
}

int main(void)
{
    /* Capture System 4 menu */
    unsetenv("ALICEHUB_UPSCALER");
    unsetenv("ALICEHUB_GAME_DIR");
    unsetenv("ALICEHUB_ROOT");
    unsetenv("ALICEHUB_DATA_DIR");
    assert(switch_menu4_poll());
    const SwitchMenu *s4 = captured_menu;
    assert(s4);
    assert(!strcmp(s4->capture_extension, "png"));
    SwitchMenuRow base[SWITCH_MENU_ROWS] = {0};
    size_t bn = s4->options(NULL, false, base);
    assert(bn == 7);
    for (size_t i = 0; i < 5; ++i)
        assert(!base[i].confirm);
    assert(base[5].confirm && base[6].confirm);
    {
        SwitchMenuRow main_rows[SWITCH_MENU_ROWS];
        size_t n = build_rows(s4, NULL, SWITCH_MENU_PAGE_MAIN, main_rows, SWITCH_MENU_LANG_EN);
        const int expected[] = {MENU_RESUME, MENU_CAPTURE, base[0].action, base[1].action,
                                MENU_QUICKSAVE, base[5].action, MENU_AUDIO_MIXER,
                                base[2].action, base[3].action, base[4].action, base[6].action};
        assert(n == SDL_arraysize(expected));
        for (size_t i = 0; i < n; ++i)
            assert(main_rows[i].action == expected[i]);
        assert(main_rows[5].confirm && main_rows[5].close_after);

        setenv("ALICEHUB_DATA_DIR", ".", 1);
        FILE *order = fopen("runtime_menu_order.cfg", "w");
        assert(order);
        fputs("mixer, restart, quicksave", order);
        assert(fclose(order) == 0);
        n = build_rows(s4, NULL, SWITCH_MENU_PAGE_MAIN, main_rows, SWITCH_MENU_LANG_EN);
        assert(n > SDL_arraysize(expected));
        assert(main_rows[4].action == MENU_AUDIO_MIXER);
        assert(main_rows[5].action == base[5].action && main_rows[5].confirm);
        assert(main_rows[6].action == MENU_QUICKSAVE);
        unsetenv("ALICEHUB_DATA_DIR");

        SwitchMenu no_pages = *s4;
        no_pages.quicksave_slots = NULL;
        no_pages.page_options = NULL;
        n = build_rows(&no_pages, NULL, SWITCH_MENU_PAGE_MAIN, main_rows, SWITCH_MENU_LANG_EN);
        assert(n == bn + 2);
        for (size_t i = 0; i < bn; ++i)
            assert(main_rows[2 + i].action == base[i].action);
    }
    assert(!strcmp(base[1].label, "Game speed") && base[1].adjustable && !strcmp(base[1].value, "100%"));
    assert(!strcmp(base[4].label, "Image upscaling") && base[4].adjustable && !strcmp(base[4].value, "Default"));
    {
        char gstatus[SWITCH_MENU_STATUS] = {0};
        const int up_seq[] = {125, 150, 200, 300, 400, 500, 500};
        for (size_t i = 0; i < SDL_arraysize(up_seq); ++i) {
            s4->activate(NULL, base[1].action, 1, gstatus);
            assert(s4_speed == up_seq[i]);
        }
        const int dn_seq[] = {400, 300, 200, 150, 125, 100, 75, 50, 50};
        for (size_t i = 0; i < SDL_arraysize(dn_seq); ++i) {
            s4->activate(NULL, base[1].action, -1, gstatus);
            assert(s4_speed == dn_seq[i]);
        }
        assert(s4->options(NULL, false, base) == 7 && !strcmp(base[1].value, "50%"));
        s4_speed = 100;
    }
    /* Verify System 4 Image upscaling live hot-reload + persistence */
    {
        assert(!mkdir("s4_game_dir", 0700));
        setenv("ALICEHUB_GAME_DIR", "s4_game_dir", 1);
        setenv("ALICEHUB_UPSCALER_STRENGTH", "150", 1);
        char ustatus[SWITCH_MENU_STATUS] = {0};
        s4_reload_upscaler_calls = 0;
        s4_last_upscaler_json[0] = 0;
        s4->activate(NULL, base[4].action, 1, ustatus);
        assert(s4_reload_upscaler_calls == 1);
        assert(!strcmp(s4_last_upscaler_json, "{\"mode\":\"anime4k\"}"));
        /* Runtime menu must not mutate process environ via setenv/unsetenv. */
        assert(getenv("ALICEHUB_UPSCALER") == NULL);
        assert(!strcmp(getenv("ALICEHUB_UPSCALER_STRENGTH"), "150"));
        assert(hub_game_upscaler_get("s4_game_dir") == HUB_UPSCALER_ANIME4K);
        assert(s4->options(NULL, false, base) == 7 && !strcmp(base[4].value, "Anime4K"));
        s4->activate(NULL, base[4].action, -1, ustatus);
        assert(s4_reload_upscaler_calls == 2);
        assert(!strcmp(s4_last_upscaler_json, "{\"mode\":\"default\"}"));
        assert(hub_game_upscaler_get("s4_game_dir") == HUB_UPSCALER_DEFAULT);
        unsetenv("ALICEHUB_GAME_DIR");
        unsetenv("ALICEHUB_UPSCALER_STRENGTH");
    }
    assert(!strcmp(base[5].label, "Restart game") && base[5].confirm && base[5].close_after);
    {
        char rstatus[SWITCH_MENU_STATUS] = {0};
        s4_restart_calls = 0;
        s4->activate(NULL, base[5].action, 0, rstatus);
        assert(s4_restart_calls == 1);
    }
    assert(!strcmp(base[6].label, "Close game") && base[6].confirm && base[6].close_after);
    {
        char cstatus[SWITCH_MENU_STATUS] = {0};
        s4_ctrl_skip = true;
        s4_quit_calls = 0;
        s4->activate(NULL, base[6].action, 0, cstatus);
        assert(s4_quit_calls == 1);
        assert(!s4_ctrl_skip);
    }

    static const struct { const char *game; unsigned high_risk; unsigned action_confirm; } sys4_cases[] = {
        {"rance10", (1u << 8) | (1u << 9) | (1u << 10), 0},
        {"dohnadohna", (1u << 4) | (1u << 5) | (1u << 6), 0},
        {"evenicle", (1u << 5), 0},
        {"eveniclerance", (1u << 5), 0},
        {"eveniclegaiden", (1u << 5), 0},
        {"evenicle2", (1u << 5), 0},
        {"evenicle2rance", (1u << 5), 0},
        {"sengokurance", (1u << 0) | (1u << 2), 0x0Fu},
        {"rance01", (1u << 2), 0x01u},
        {"rance02", (1u << 2) | (1u << 3), 0x01u},
        {"rance03", (1u << 2), 0},
        {"rance06", (1u << 0) | (1u << 3) | (1u << 4), 0},
        {"rance08", (1u << 4), 0},
        {"rance09", (1u << 4), 0},
        {"daibanchou", (1u << 0) | (1u << 2) | (1u << 3), 0},
        {"daiteikoku", (1u << 0) | (1u << 1) | (1u << 4), 0},
        {"galzoo", (1u << 0) | (1u << 4), 0},
        {"toushin3", (1u << 0) | (1u << 4), 0},
        {"bladebriders", (1u << 0) | (1u << 4), 0},
        {"yorugakuru", (1u << 0) | (1u << 3), 0},
        {"waidonyo", (1u << 1), 0},
        {"sanbiki", (1u << 0) | (1u << 2) | (1u << 3), 0},
        {"dorapeko", (1u << 1), 0},
        {"haruurare", (1u << 0) | (1u << 2), 0},
        {"oyakorankan", (1u << 1), 0},
        {"tsumashibori", (1u << 0) | (1u << 2) | (1u << 4), 0},
        {"okusamajun", (1u << 0), 0},
        {"okusamantr", (1u << 0), 0},
        {"escalayerreboot", (1u << 1) | (1u << 3), 0},
        {"ixseal", (1u << 2) | (1u << 3), 0},
        {"pascha3", (1u << 0) | (1u << 3) | (1u << 4), 0},
        {"haharanman", (1u << 2), 0},
        {"tsumamigui3", (1u << 0) | (1u << 3), 0},
        {"maman", (1u << 0) | (1u << 2), 0},
        {"haruka", (1u << 3) | (1u << 4) | (1u << 5), 0},
        {"pastelchime2", 0, 0},
        {"paschacpp", 0, 0},
        {"dalkgaiden", 0, 0},
        {"dungeonsdolls", 0, 0},
        {"shamanssanctuary", 0, 0},
        {"harukaninja", 0, 0},
    };
    for (size_t i = 0; i < SDL_arraysize(sys4_cases); ++i)
        check_sys4_game(s4, sys4_cases[i].game, sys4_cases[i].high_risk, sys4_cases[i].action_confirm);

    /* Verify exact lock counts for the 6 newly added System 4 games. */
    {
        static const struct { const char *game; size_t expected_locks; } new_s4[] = {
            {"pastelchime2", 3},
            {"paschacpp", 2},
            {"dalkgaiden", 2},
            {"dungeonsdolls", 3},
            {"shamanssanctuary", 2},
            {"harukaninja", 2},
        };
        for (size_t i = 0; i < SDL_arraysize(new_s4); ++i) {
            SwitchMenuRow rows[SWITCH_MENU_ROWS];
            s4_game = new_s4[i].game;
            s4_mask = 0;
            assert(s4->options(NULL, true, rows) == new_s4[i].expected_locks);
            char st[SWITCH_MENU_STATUS] = {0};
            s4->activate(NULL, rows[0].action, 1, st);
            assert(s4_mask == 1);
        }
    }

    /* Verify Dohna Dohna exposes 8 locks + 4 non-destructive battle/money actions. */
    {
        SwitchMenuRow dd_rows[SWITCH_MENU_ROWS];
        s4_game = "dohnadohna";
        s4_mask = 0;
        size_t dd_n = s4->options(NULL, true, dd_rows);
        assert(dd_n == 12);
        assert(!dd_rows[8].adjustable && !dd_rows[8].confirm);
        assert(!dd_rows[11].adjustable && !dd_rows[11].confirm);
        char status[SWITCH_MENU_STATUS] = {0};
        s4_last_action[0] = 0;
        s4->activate(NULL, dd_rows[9].action, 0, status);
        assert(!strcmp(s4_last_action, "{\"ddBattleBoostAllies\":true}"));
    }

    /* Verify Rance 08 exposes 6 locks including bit 5 (No random encounters). */
    {
        SwitchMenuRow r8_rows[SWITCH_MENU_ROWS];
        s4_game = "rance08";
        s4_mask = 0;
        size_t r8_n = s4->options(NULL, true, r8_rows);
        assert(r8_n == 6);
        assert(r8_rows[5].adjustable && !r8_rows[5].confirm);
    }

    /* Verify Sengoku Rance actions (NG+, Gallery, batch items) and interactive Item Picker. */
    {
        SwitchMenuRow sr_rows[SWITCH_MENU_ROWS];
        s4_game = "sengokurance";
        s4_mask = 0;
        s4_live_state_json = NULL;
        size_t sr_n = s4->options(NULL, true, sr_rows);
        assert(sr_n == 10);
        assert(!sr_rows[6].adjustable && sr_rows[6].confirm);
        assert(!sr_rows[7].adjustable && sr_rows[7].confirm);
        assert(!sr_rows[8].adjustable && sr_rows[8].confirm);
        assert(!sr_rows[9].adjustable && sr_rows[9].confirm);
        char status[SWITCH_MENU_STATUS] = {0};
        s4_last_action[0] = 0;
        s4->activate(NULL, sr_rows[6].action, 0, status);
        assert(!strcmp(s4_last_action, "{\"srUnlockNgPlus\":true}"));
        assert(strstr(status, "NG+") != NULL);
        s4_last_action[0] = 0;
        status[0] = 0;
        s4->activate(NULL, sr_rows[7].action, 0, status);
        assert(!strcmp(s4_last_action, "{\"srUnlockGallery\":true}"));
        assert(strstr(status, "CG") != NULL);
        s4_last_action[0] = 0;
        status[0] = 0;
        s4->activate(NULL, sr_rows[8].action, 0, status);
        assert(!strcmp(s4_last_action, "{\"srGiveAllConsumables\":true}"));
        s4_last_action[0] = 0;
        status[0] = 0;
        s4->activate(NULL, sr_rows[9].action, 0, status);
        assert(!strcmp(s4_last_action, "{\"srGiveAllEquips\":true}"));

        /* In-game with live srItems: 6 locks + 4 actions + 3 item picker rows = 13. */
        s4_live_state_json =
            "{\"inGame\":true,\"srItems\":["
            "{\"itemId\":11,\"name\":\"Letter\",\"type\":1,\"count\":2,\"stackable\":true},"
            "{\"itemId\":31,\"name\":\"Katana\",\"type\":2,\"count\":0,\"stackable\":false}"
            "]}";
        sr_n = s4->options(NULL, true, sr_rows);
        assert(sr_n == 13);
        assert(sr_rows[10].adjustable && sr_rows[11].adjustable && sr_rows[12].adjustable);
        assert(strstr(sr_rows[11].label, "#11 Letter") != NULL);
        assert(!strcmp(sr_rows[12].value, "x2"));
        /* Step +1 on item 11 -> single srItemEdit count 3 */
        s4_last_action[0] = 0;
        s4->activate(NULL, sr_rows[12].action, 1, status);
        assert(!strcmp(s4_last_action, "{\"srItemEdit\":{\"itemId\":11,\"count\":3}}"));
        /* Next item -> #31 Katana, press A (direction=0) -> give (count 1) batched in srItemEdits */
        s4->activate(NULL, sr_rows[11].action, 1, status);
        sr_n = s4->options(NULL, true, sr_rows);
        assert(sr_n == 13 && strstr(sr_rows[11].label, "#31 Katana") != NULL);
        s4_last_action[0] = 0;
        s4->activate(NULL, sr_rows[12].action, 0, status);
        assert(strstr(s4_last_action, "\"srItemEdits\"") != NULL);
        assert(strstr(s4_last_action, "\"itemId\":11") != NULL);
        assert(strstr(s4_last_action, "\"itemId\":31") != NULL);
        /* Batch grant followed by 20 individual edits preserves batch grant + override in final snapshot. */
        s4->activate(NULL, sr_rows[8].action, 0, status);
        assert(strstr(s4_last_action, "\"srGiveAllConsumables\":true") != NULL);
        s4->activate(NULL, sr_rows[11].action, -1, status); /* back to #11 Letter (count 99) */
        for (int step = 0; step < 20; ++step)
            s4->activate(NULL, sr_rows[12].action, -1, status); /* 99 -> 79 */
        assert(strstr(s4_last_action, "\"srGiveAllConsumables\":true") != NULL);
        assert(strstr(s4_last_action, "\"itemId\":11,\"count\":79") != NULL);
        s4_live_state_json = NULL;
    }

    /* Verify System 4 Quick Save and Audio Mixer subpages. */
    {
        assert(s4->page_options != NULL);
        SwitchMenuRow qs_rows[SWITCH_MENU_ROWS] = {0};
        size_t qn = s4->page_options(NULL, SWITCH_MENU_PAGE_QUICKSAVE, qs_rows);
        assert(qn == 30);
        /* Slot 1 exists + compatible: Save confirms overwrite, Load confirms & closes, Delete confirms. */
        assert(qs_rows[0].confirm && qs_rows[0].close_after);
        assert(qs_rows[1].confirm && qs_rows[1].close_after);
        assert(qs_rows[2].confirm && !qs_rows[2].close_after);
        /* Slot 2 exists + incompatible: Load does NOT close or confirm and shows Mismatch. */
        assert(!qs_rows[4].confirm && !qs_rows[4].close_after && !strcmp(qs_rows[4].value, "Mismatch"));
        /* Slot 3 empty: Save does NOT require overwrite confirm, Load is empty. */
        assert(!qs_rows[6].confirm && qs_rows[6].close_after);
        assert(!qs_rows[7].confirm && !qs_rows[7].close_after && !strcmp(qs_rows[7].value, "Empty"));
        /* Slot 10 exists + compatible: Save, Load, and Delete all confirm. */
        assert(qs_rows[27].confirm && qs_rows[27].close_after);
        assert(qs_rows[28].confirm && qs_rows[28].close_after);
        assert(qs_rows[29].confirm && !qs_rows[29].close_after);
        char status[SWITCH_MENU_STATUS] = {0};
        s4->activate(NULL, qs_rows[6].action, 0, status);
        assert(s4_qs_last_is_load == 0 && s4_qs_last_slot == 3);
        s4->activate(NULL, qs_rows[1].action, 0, status);
        assert(s4_qs_last_is_load == 1 && s4_qs_last_slot == 1);
        s4->activate(NULL, qs_rows[2].action, 0, status);
        assert(s4_qs_deleted_slot == 1);
        s4->activate(NULL, qs_rows[29].action, 0, status);
        assert(s4_qs_deleted_slot == 10);

        SwitchMenuRow mx_rows[SWITCH_MENU_ROWS] = {0};
        size_t mn = s4->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, mx_rows);
        assert(mn == 9);
        setenv("ALICEHUB_GAME_DIR", "s4_game_dir", 1);
        s4->activate(NULL, mx_rows[0].action, 1, status);
        assert(s4_mixer.master_pct == 110);
        s4->activate(NULL, mx_rows[3].action, 1, status);
        assert((s4_mixer.mute_mask & MIXER_USER_MUTE_BGM) != 0);
        HubAudioMixerConfig persisted4 = hub_game_audio_mixer_get("s4_game_dir");
        assert(persisted4.master_pct == 110 && (persisted4.mute_mask & MIXER_USER_MUTE_BGM) != 0);
        s4->activate(NULL, mx_rows[8].action, 1, status);
        assert(s4_mixer.master_pct == 100 && s4_mixer.mute_mask == 0);
        persisted4 = hub_game_audio_mixer_get("s4_game_dir");
        assert(hub_audio_mixer_is_default(&persisted4));
        unsetenv("ALICEHUB_GAME_DIR");
    }

    /* Capture System 3.5 menu */
    captured_menu = NULL;
    assert(switch_menu35_poll((SDL_Renderer *)1));
    const SwitchMenu *s35 = captured_menu;
    assert(s35);
    assert(!strcmp(s35->capture_extension, "png"));
    unsetenv("ALICEHUB_UPSCALER");
    unsetenv("ALICEHUB_GAME_DIR");
    memset(base, 0, sizeof(base));
    assert(s35->options(NULL, false, base) == 6 &&
           !base[0].confirm && !base[1].confirm && !base[2].confirm && !base[3].confirm);
    assert(base[4].confirm && base[5].confirm);
    assert(!strcmp(base[1].label, "Game speed") && base[1].adjustable && !strcmp(base[1].value, "100%"));
    assert(!strcmp(base[2].label, "Font size") && base[2].adjustable && !strcmp(base[2].value, "100%"));
    assert(!strcmp(base[3].label, "Image upscaling") && base[3].adjustable && !strcmp(base[3].value, "Default"));
    {
        char gstatus[SWITCH_MENU_STATUS] = {0};
        const int up_seq[] = {125, 150, 200, 300, 400, 500, 500};
        for (size_t i = 0; i < SDL_arraysize(up_seq); ++i) {
            s35->activate(NULL, base[1].action, 1, gstatus);
            assert(s35_speed == up_seq[i]);
        }
        const int dn_seq[] = {400, 300, 200, 150, 125, 100, 75, 50, 50};
        for (size_t i = 0; i < SDL_arraysize(dn_seq); ++i) {
            s35->activate(NULL, base[1].action, -1, gstatus);
            assert(s35_speed == dn_seq[i]);
        }
        assert(s35->options(NULL, false, base) == 6 && !strcmp(base[1].value, "50%"));
        s35_speed = 100;
    }
    /* Verify System 3.5 Font size live adjustment + persistence via ALICEHUB_GAME_DIR */
    {
        assert(!mkdir("s35_game_dir", 0700));
        setenv("ALICEHUB_GAME_DIR", "s35_game_dir", 1);
        char fstatus[SWITCH_MENU_STATUS] = {0};
        const int up_seq[] = {115, 130, 145, 160, 160};
        for (size_t i = 0; i < SDL_arraysize(up_seq); ++i) {
            s35->activate(NULL, base[2].action, 1, fstatus);
            assert(s35_font_scale == up_seq[i]);
            assert(hub_game_font_scale_get("s35_game_dir") == up_seq[i]);
        }
        const int dn_seq[] = {145, 130, 115, 100, 85, 75, 75};
        for (size_t i = 0; i < SDL_arraysize(dn_seq); ++i) {
            s35->activate(NULL, base[2].action, -1, fstatus);
            assert(s35_font_scale == dn_seq[i]);
            assert(hub_game_font_scale_get("s35_game_dir") == dn_seq[i]);
        }
        assert(s35->options(NULL, false, base) == 6 && !strcmp(base[2].value, "75%"));
        /* Reset to 100% and verify default */
        s35->activate(NULL, base[2].action, 1, fstatus);
        s35->activate(NULL, base[2].action, 1, fstatus);
        assert(s35_font_scale == 100 && hub_game_font_scale_get("s35_game_dir") == 100);
    }
    /* Verify System 3.5 Image upscaling live reload + env update + cycling all 9 modes */
    {
        char ustatus[SWITCH_MENU_STATUS] = {0};
        setenv("ALICEHUB_UPSCALER_STRENGTH", "150", 1);
        s35_reload_upscaler_calls = 0;
        static const struct { const char *env; const char *label; } expected_modes[] = {
            {"anime4k", "Anime4K"},
            {"fsr", "FSR"},
            {"cas", "CAS"},
            {"lanczos", "Lanczos"},
            {"catmull_rom", "Catmull-Rom"},
            {"xbrz", "xBR"},
            {"sharp_bilinear", "Sharp Bilinear"},
            {"nearest", "Nearest"},
            {"default", "Default"},
        };
        for (size_t i = 0; i < SDL_arraysize(expected_modes); ++i) {
            s35->activate(NULL, base[3].action, 1, ustatus);
            assert(s35_reload_upscaler_calls == (int)(i + 1));
            assert(!strcmp(s35_last_upscaler_mode, expected_modes[i].env));
            /* Runtime menu must not mutate process environ via setenv/unsetenv. */
            assert(getenv("ALICEHUB_UPSCALER") == NULL);
            assert(!strcmp(getenv("ALICEHUB_UPSCALER_STRENGTH"), "150"));
            assert(s35->options(NULL, false, base) == 6 &&
                   !strcmp(base[3].value, expected_modes[i].label));
        }
        /* Wrapping backward from Default -> Nearest */
        s35->activate(NULL, base[3].action, -1, ustatus);
        assert(s35_reload_upscaler_calls == 10);
        assert(!strcmp(s35_last_upscaler_mode, "nearest"));
        assert(hub_game_upscaler_get("s35_game_dir") == HUB_UPSCALER_NEAREST);
        unsetenv("ALICEHUB_GAME_DIR");
        unsetenv("ALICEHUB_UPSCALER_STRENGTH");
    }
    assert(!strcmp(base[4].label, "Restart game") && base[4].confirm && base[4].close_after);
    {
        char rstatus[SWITCH_MENU_STATUS] = {0};
        s35_last_action[0] = 0;
        s35->activate(NULL, base[4].action, 0, rstatus);
        assert(!strcmp(s35_last_action, "sys35_restart_game"));
    }
    assert(!strcmp(base[5].label, "Close game") && base[5].confirm && base[5].close_after);
    {
        char cstatus[SWITCH_MENU_STATUS] = {0};
        s35_last_action[0] = 0;
        s35->activate(NULL, base[5].action, 0, cstatus);
        assert(!strcmp(s35_last_action, "sys35_quit_game"));
    }
    /* Verify System 3.5 Audio Mixer subpage (and no Quick Save). */
    {
        assert(s35->page_options != NULL);
        SwitchMenuRow mx_rows[SWITCH_MENU_ROWS] = {0};
        assert(s35->page_options(NULL, SWITCH_MENU_PAGE_QUICKSAVE, mx_rows) == 0);
        size_t mn = s35->page_options(NULL, SWITCH_MENU_PAGE_AUDIO_MIXER, mx_rows);
        assert(mn == 9);
        char status[SWITCH_MENU_STATUS] = {0};
        setenv("ALICEHUB_GAME_DIR", "s35_game_dir", 1);
        s35_mixer_apply_calls = 0;
        s35->activate(NULL, mx_rows[2].action, -1, status);
        assert(s35_mixer.bgm_pct == 90 && s35_mixer_apply_calls == 1);
        HubAudioMixerConfig persisted35 = hub_game_audio_mixer_get("s35_game_dir");
        assert(persisted35.bgm_pct == 90);
        s35->activate(NULL, mx_rows[8].action, 1, status);
        assert(s35_mixer.bgm_pct == 100 && s35_mixer.mute_mask == 0 && s35_mixer_apply_calls == 2);
        persisted35 = hub_game_audio_mixer_get("s35_game_dir");
        assert(hub_audio_mixer_is_default(&persisted35));
        unsetenv("ALICEHUB_GAME_DIR");
    }

    check_sys35_game(s35, "escalayer", 7, (1u << 4) | (1u << 5) | (1u << 6), 4, (1u << 3));
    check_sys35_game(s35, "daiakuji", 7, 0x7Eu, 4, (1u << 0) | (1u << 1) | (1u << 3));
    check_sys35_game(s35, "rance5d", 5, (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4), 4, (1u << 2) | (1u << 3));
    check_sys35_game(s35, "tsumamigui", 4, (1u << 1) | (1u << 2) | (1u << 3), 2, (1u << 0) | (1u << 1));
    check_sys35_game(s35, "kichikuou", 3, (1u << 1), 2, (1u << 0));
    check_sys35_game(s35, "kaerunyo", 3, (1u << 1) | (1u << 2), 2, (1u << 0) | (1u << 1));
    check_sys35_game(s35, "rance04", 7, (1u << 1) | (1u << 5) | (1u << 6), 3, (1u << 2));
    check_sys35_game(s35, "tsumamigui2", 7, (1u << 2) | (1u << 3) | (1u << 4) | (1u << 6), 3, (1u << 1));
    check_sys35_game(s35, "toushin1", 7, (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6), 3, (1u << 2));
    check_sys35_game(s35, "toushin2", 6, (1u << 1) | (1u << 4) | (1u << 5), 3, (1u << 2));
    check_sys35_game(s35, "onlyyourecross", 7, (1u << 4) | (1u << 5) | (1u << 6), 4, (1u << 3));
    check_sys35_game(s35, "pastelchime", 8, (1u << 1) | (1u << 5) | (1u << 6) | (1u << 7), 3, (1u << 2));
    check_sys35_game(s35, "dalk", 8, (1u << 1) | (1u << 5) | (1u << 6) | (1u << 7), 3, (1u << 2));
    check_sys35_game(s35, "oudouyuusha", 8, (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7), 3, (1u << 2));

    /* Verify action dispatch & lock toggle on newly added System 3.5 games. */
    {
        SwitchMenuRow rows[SWITCH_MENU_ROWS];
        char st[SWITCH_MENU_STATUS] = {0};
        s35_game = "oudouyuusha";
        s35_locks = 0;
        assert(s35->options(NULL, true, rows) == 11);
        s35_last_action[0] = 0;
        s35->activate(NULL, rows[5].action, 1, st);
        assert(!strcmp(s35_last_action, "oy_skills_unlock"));
        s35->activate(NULL, rows[10].action, 1, st);
        assert(s35_locks == (1 << 2));
    }
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)


class SwitchSaveTest(unittest.TestCase):
    def run_harness(self, source, extra=(), libraries=(), setup=None):
        with tempfile.TemporaryDirectory() as tmp:
            if setup:
                setup(tmp)
            executable = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-I", str(HUB), "-I", str(ENGINE / "include"),
                 "-I", str(SYS4 / "include"), str(HUB / "save_storage.c"), *extra,
                 "-x", "c", "-", "-o", str(executable), *libraries],
                input=source, text=True, check=True,
            )
            subprocess.run([str(executable)], cwd=tmp, check=True)

    def test_save_storage_unlock_and_fat_fallback(self):
        self.run_harness(r"""
#include "save_storage.h"
#include "savedata.h"
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool fail_publish;
int __real_rename(const char *, const char *);
int __wrap_rename(const char *src, const char *dst)
{
    struct stat st;
    if (!stat(dst, &st)) {
        errno = EIO;
        return -1;
    }
    if (fail_publish && !strcmp(dst, "saves/game/LocalSave10.asd") && strstr(src, ".hub-tmp")) {
        errno = EIO;
        return -1;
    }
    return __real_rename(src, dst);
}

static void write_text(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}

static void expect_text(const char *path, const char *text)
{
    char value[256] = {0};
    FILE *fp = fopen(path, "rb");
    assert(fp && fread(value, 1, sizeof(value) - 1, fp) == strlen(text) && !fclose(fp));
    assert(!strcmp(value, text));
}

int main(void)
{
    assert(!mkdir("game", 0700) && !mkdir("assets", 0700));
    write_text("game/Evenicle.ain", "");
    assert(!hub_save_supported("game"));
    write_text("game/Rance10.AIN", "");
    assert(hub_save_supported("game"));
    const char *files[] = {"GlobalSave.asd", "Collection.asd", "AFCGMode.asd", "AFBGMMode.asd"};
    for (size_t i = 0; i < 4; ++i) {
        HubSavePath file;
        assert(hub_save_join(file, "assets", files[i]));
        write_text(file, files[i]);
    }
    assert(hub_save_install_unlock("saves/fresh", "assets"));
    expect_text("saves/fresh/GlobalSave.asd", "GlobalSave.asd");
    assert(hub_save_restore_set("saves/fresh", HUB_SAVE_UNLOCK_BACKUP));
    assert(access("saves/fresh/GlobalSave.asd", F_OK) && errno == ENOENT);

    assert(hub_save_install_unlock("saves/custom/nested/deep/SaveData", "assets"));
    expect_text("saves/custom/nested/deep/SaveData/GlobalSave.asd", "GlobalSave.asd");
    assert(hub_save_restore_set("saves/custom/nested/deep/SaveData", HUB_SAVE_UNLOCK_BACKUP));
    assert(access("saves/custom/nested/deep/SaveData/GlobalSave.asd", F_OK) && errno == ENOENT);

    write_text("blocker", "file");
    assert(!hub_save_install_unlock("blocker/a/b/c", "assets"));

    assert(!mkdir("saves/game", 0700) && !mkdir("saves/game/SaveData", 0700));
    write_text("saves/game/GlobalSave.asd", "root original");
    write_text("saves/game/SaveData/Collection.asd", "nested original");
    write_text("saves/game/SaveData/LocalSave2.ASD", "two");
    write_text("saves/game/LocalSave10.asd", "ten");
    write_text("saves/game/LocalSaveX.asd", "ignored");
    HubSaveSlots slots;
    assert(hub_save_scan("saves/game", &slots) && slots.count == 2);
    assert(!strcmp(slots.paths[0], "SaveData/LocalSave2.ASD"));
    assert(!strcmp(slots.paths[1], "LocalSave10.asd"));
    free(slots.paths);

    HubSavePath global, collection;
    assert(hub_save_global_paths("saves/game", global, collection));
    assert(!strcmp(global, "saves/game/GlobalSave.asd"));
    assert(!strcmp(collection, "saves/game/SaveData/Collection.asd"));
    assert(hub_save_install_unlock("saves/game", "assets"));
    assert(hub_save_install_unlock("saves/game", "assets"));
    expect_text("saves/game/GlobalSave.asd", "GlobalSave.asd");
    expect_text("saves/game/SaveData/Collection.asd", "Collection.asd");
    assert(hub_save_has_set_backup("saves/game", HUB_SAVE_UNLOCK_BACKUP));
    assert(hub_save_restore_set("saves/game", HUB_SAVE_UNLOCK_BACKUP));
    expect_text("saves/game/GlobalSave.asd", "root original");
    expect_text("saves/game/SaveData/Collection.asd", "nested original");
    assert(access("saves/game/SaveData/AFBGMMode.asd", F_OK) && errno == ENOENT);
    assert(!hub_save_has_set_backup("saves/game", HUB_SAVE_UNLOCK_BACKUP));

    const char *local = "saves/game/LocalSave10.asd";
    char *temp;
    FILE *fp = atomic_save_open(local, "wb", &temp);
    assert(fp && fputs("modified", fp) >= 0);
    fail_publish = true;
    assert(!atomic_save_commit(fp, local, temp, false));
    expect_text(local, "ten");
    fail_publish = false;
    fp = atomic_save_open(local, "wb", &temp);
    assert(fp && fputs("modified", fp) >= 0 && atomic_save_commit(fp, local, temp, false));
    expect_text(local, "modified");
    assert(!rename(local, "saves/game/LocalSave10.asd.hub-old"));
    assert(hub_save_scan("saves/game", &slots) && slots.count == 2);
    assert(!strcmp(slots.paths[1], "LocalSave10.asd"));
    free(slots.paths);
    assert(hub_save_restore(local, HUB_SAVE_EDIT_BACKUP));
    expect_text(local, "ten");
    assert(!hub_save_has_backup(local, HUB_SAVE_EDIT_BACKUP));
}
""", extra=["-Wall", "-Wextra", "-Werror"], libraries=["-Wl,--wrap=rename"])

    def test_offline_codec_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            probe = subprocess.run(
                ["cc", "-x", "c", "-", "-lz", "-o", str(Path(tmp) / "zlib-test")],
                input="#include <zlib.h>\nint main(void) { return zlibVersion() == 0; }",
                text=True, capture_output=True,
            )
        if probe.returncode:
            self.skipTest("host zlib development package required for codec test")

        def assets(tmp):
            (Path(tmp) / "assets").mkdir(parents=True, exist_ok=True)

        sources = ("savefile", "buffer", "file", "mt19937int", "string", "system", "utfsjis", "zlib")
        self.run_harness(r"""
#include "save_storage.h"
#include "save_presets.h"
#include "modifier_api.h"
#include "cJSON.h"
#include "system4/savefile.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static cJSON *read_summary(char *text)
{
    cJSON *json = cJSON_Parse(text);
    free(text);
    assert(json);
    return json;
}

static int32_t add_kv(struct gsave *gs, enum ain_data_type type, int32_t value, const char *name)
{
    struct gsave_keyval kv = {type, value, strdup(name)};
    return gsave_add_keyval(gs, &kv);
}

static int32_t add_struct_rec(struct gsave *gs, const char *name, const int32_t *kvs, int32_t n)
{
    struct gsave_record rec = {0};
    rec.type = GSAVE_RECORD_STRUCT;
    rec.struct_name = strdup(name);
    rec.struct_index = -1;
    rec.nr_indices = n;
    rec.indices = calloc((size_t)n, sizeof(int32_t));
    memcpy(rec.indices, kvs, (size_t)n * sizeof(int32_t));
    return gsave_add_record(gs, &rec);
}

static int32_t add_struct_array(struct gsave *gs, int32_t elem_rec)
{
    struct gsave_array arr = {0};
    arr.rank = 1;
    arr.dimensions = calloc(1, sizeof(int32_t));
    arr.dimensions[0] = 1;
    arr.nr_flat_arrays = 1;
    arr.flat_arrays = calloc(1, sizeof(struct gsave_flat_array));
    arr.flat_arrays[0].nr_values = 1;
    arr.flat_arrays[0].type = AIN_STRUCT;
    arr.flat_arrays[0].values = calloc(1, sizeof(struct gsave_array_value));
    arr.flat_arrays[0].values[0] = (struct gsave_array_value){elem_rec, AIN_STRUCT};
    return gsave_add_array(gs, &arr);
}

static void write_synthetic_unlock_assets(void)
{
    struct gsave *g = gsave_create(5, "test", 1, "global");
    int32_t r_kvs[] = {add_kv(g, AIN_INT, 1, "rank"), add_kv(g, AIN_INT, 1, "eventStage")};
    int32_t rank_rec = add_struct_rec(g, "CharRank", r_kvs, 2);
    int32_t i_kvs[] = {add_kv(g, AIN_INT, 1, "m_count")};
    int32_t info_rec = add_struct_rec(g, "CardInfo", i_kvs, 1);
    int32_t arr_ranks = add_struct_array(g, rank_rec);
    int32_t arr_info = add_struct_array(g, info_rec);
    int32_t gc_kvs[] = {
        add_kv(g, AIN_INT, 1, "m_gamePlayCount"),
        add_kv(g, AIN_INT, 3, "m_itemStarRank"),
        add_kv(g, AIN_ARRAY_STRUCT, arr_ranks, "m_characterRank"),
        add_kv(g, AIN_ARRAY_STRUCT, arr_info, "m_cardInfo"),
    };
    int32_t gc_rec = add_struct_rec(g, "GlobalContext", gc_kvs, 4);
    gsave_add_globals_record(g, 1);
    g->globals[0] = (struct gsave_global){AIN_STRUCT, gc_rec, strdup("g_globalContext"), 1};
    FILE *fg = fopen("assets/GlobalSave.asd", "wb");
    assert(fg && gsave_write(g, fg, false, 1) == SAVEFILE_SUCCESS && !fclose(fg));
    gsave_free(g);

    struct gsave *c = gsave_create(5, "test", 1, "collection");
    int32_t st_kvs[] = {add_kv(c, AIN_INT, 10, "m_PerExpUp"), add_kv(c, AIN_INT, 5, "StatusMaxPer")};
    int32_t cs_rec = add_struct_rec(c, "Status", st_kvs, 2);
    union { float f; int32_t i; } ratio;
    ratio.f = 1.0f;
    int32_t ct_kvs[] = {add_kv(c, AIN_FLOAT, ratio.i, "<LeaderAtkRatio>"), add_kv(c, AIN_STRUCT, cs_rec, "m_status")};
    int32_t ct_rec = add_struct_rec(c, "CompletedTrophy", ct_kvs, 2);
    gsave_add_globals_record(c, 1);
    c->globals[0] = (struct gsave_global){AIN_STRUCT, ct_rec, strdup("g_completedTrophy"), 1};
    FILE *fc = fopen("assets/Collection.asd", "wb");
    assert(fc && gsave_write(c, fc, false, 1) == SAVEFILE_SUCCESS && !fclose(fc));
    gsave_free(c);

    FILE *fcg = fopen("assets/AFCGMode.asd", "wb");
    assert(fcg && fputs("cg", fcg) >= 0 && !fclose(fcg));
    FILE *fbgm = fopen("assets/AFBGMMode.asd", "wb");
    assert(fbgm && fputs("bgm", fbgm) >= 0 && !fclose(fbgm));
}

int main(void)
{
    write_synthetic_unlock_assets();
    const char *local = "LocalSave1.asd";
    struct gsave *save = gsave_create(5, "test", 1, "local");
    gsave_add_globals_record(save, 1);
    save->globals[0] = (struct gsave_global){AIN_INT, 3, strdup("\x81\x9f\x90\xed\x93\xac\x89\xf1\x90\x94"), 1};
    FILE *fp = fopen(local, "wb");
    assert(fp && gsave_write(save, fp, true, 1) == SAVEFILE_SUCCESS && !fclose(fp));
    gsave_free(save);
    cJSON *json = read_summary(modifier_api_read_local_save_summary(local));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(json, "valid")));
    assert(cJSON_GetObjectItem(json, "battleCount")->valueint == 3);
    assert(hub_save_preset_count(false) == 4 && hub_save_preset_count(true) == 1);
    cJSON *preset = hub_save_preset_changes(false, 0, json);
    assert(preset && cJSON_GetObjectItem(preset, "foodTicket")->valueint == 999);
    assert(cJSON_GetObjectItem(preset, "atkPerPhys")->valueint == 999);
    assert(cJSON_GetObjectItem(preset, "statusMaxPer")->valueint == 999);
    cJSON_Delete(preset);
    preset = hub_save_preset_changes(false, 1, json);
    assert(preset && cJSON_GetArraySize(preset) == 3);
    assert(cJSON_GetObjectItem(preset, "perFindTreasure")->valueint == 999);
    assert(cJSON_GetObjectItem(preset, "treasureNotGetCount")->valueint == 99);
    assert(cJSON_GetObjectItem(preset, "rareLuck")->valueint == 999);
    cJSON_Delete(preset);
    preset = hub_save_preset_changes(false, 2, json);
    assert(preset && cJSON_GetArraySize(preset) == 5);
    assert(cJSON_GetObjectItem(preset, "setCardCount")->valueint == 99);
    assert(cJSON_GetObjectItem(preset, "setCharStar")->valueint == 5);
    cJSON_Delete(preset);
    preset = hub_save_preset_changes(false, 3, json);
    assert(preset && cJSON_GetObjectItem(preset, "humanDead")->valueint == 0);
    assert(cJSON_GetObjectItem(preset, "leazasState")->valueint == 0);
    assert(cJSON_GetObjectItem(preset, "subHanny")->valueint == 99999);
    cJSON_Delete(preset);
    cJSON_Delete(json);
    assert(modifier_api_write_local_save_mod(local, "{\"battleCount\":5}"));
    json = read_summary(modifier_api_read_local_save_summary(local));
    assert(cJSON_GetObjectItem(json, "battleCount")->valueint == 5);
    cJSON_Delete(json);
    assert(hub_save_restore(local, HUB_SAVE_EDIT_BACKUP));
    json = read_summary(modifier_api_read_local_save_summary(local));
    assert(cJSON_GetObjectItem(json, "battleCount")->valueint == 3);
    cJSON_Delete(json);

    assert(hub_save_install_unlock("saves/game", "assets"));
    HubSavePath global, collection;
    assert(hub_save_global_paths("saves/game", global, collection));
    json = read_summary(modifier_api_read_global_save_summary(global, collection));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(json, "hasGlobal")));
    assert(cJSON_IsTrue(cJSON_GetObjectItem(json, "hasCollection")));
    preset = hub_save_preset_changes(true, 0, json);
    assert(preset && cJSON_GetArraySize(preset) == 22);
    assert(cJSON_GetObjectItem(preset, "gamePlayCount")->valueint == 50);
    assert(cJSON_GetObjectItem(preset, "leaderAtkRatio")->valuedouble == 10);
    assert(cJSON_GetObjectItem(preset, "totalClearPoint")->valueint == 999);
    char *preset_text = cJSON_PrintUnformatted(preset);
    assert(preset_text && modifier_api_write_global_save_mod(global, collection, preset_text));
    free(preset_text);
    cJSON_Delete(preset);
    cJSON_Delete(json);
    json = read_summary(modifier_api_read_global_save_summary(global, collection));
    assert(cJSON_GetObjectItem(json, "totalClearPoint")->valueint == 999);
    assert(cJSON_GetObjectItem(json, "gamePlayCount")->valueint == 50);
    assert(cJSON_GetObjectItem(json, "leaderAtkRatio")->valuedouble == 10);
    cJSON_Delete(json);
    json = cJSON_Parse("{\"hasCommonSystemData\":true}");
    preset = hub_save_preset_changes(true, 0, json);
    assert(preset && cJSON_GetArraySize(preset) == 15);
    assert(!cJSON_GetObjectItem(preset, "gamePlayCount") && !cJSON_GetObjectItem(preset, "leaderAtkRatio"));
    cJSON_Delete(preset);
    cJSON_Delete(json);
    assert(modifier_api_write_global_save_mod(global, collection,
        "{\"gamePlayCount\":20,\"leaderAtkRatio\":2.5,\"OpenMonsterpedia\":1}"));
    json = read_summary(modifier_api_read_global_save_summary(global, collection));
    assert(cJSON_GetObjectItem(json, "gamePlayCount")->valueint == 20);
    assert(cJSON_GetObjectItem(json, "leaderAtkRatio")->valuedouble == 2.5);
    assert(cJSON_GetObjectItem(json, "OpenMonsterpedia")->valueint == 1);
    cJSON_Delete(json);
    assert(hub_save_restore_set("saves/game", HUB_SAVE_EDIT_BACKUP));
    json = read_summary(modifier_api_read_global_save_summary(global, collection));
    assert(cJSON_IsFalse(cJSON_GetObjectItem(json, "hasCommonSystemData")));
    cJSON_Delete(json);

    char *comments[] = {"original", "unchanged"};
    struct rsave resume = {.version = 7, .key = "test", .comments_only = true, .nr_comments = 2, .comments = comments};
    fp = fopen("slot.rsm", "wb");
    assert(fp && rsave_write(&resume, fp, true, 1) == SAVEFILE_SUCCESS && !fclose(fp));
    assert(!modifier_api_read_rsm_comments(local, "sjis"));
    assert(!modifier_api_write_rsm_comments("slot.rsm", "sjis", "{\"comments\":[\"wrong length\"]}"));
    assert(modifier_api_write_rsm_comments("slot.rsm", "sjis", "{\"comments\":[\"edited\",null]}"));
    json = read_summary(modifier_api_read_rsm_comments("slot.rsm", "sjis"));
    assert(cJSON_GetObjectItem(json, "version")->valueint == 7);
    assert(!strcmp(cJSON_GetArrayItem(cJSON_GetObjectItem(json, "comments"), 0)->valuestring, "edited"));
    assert(!strcmp(cJSON_GetArrayItem(cJSON_GetObjectItem(json, "comments"), 1)->valuestring, "unchanged"));
    cJSON_Delete(json);
    enum savefile_error error;
    struct savefile *container = savefile_read("slot.rsm", &error);
    assert(container && container->encrypted);
    savefile_free(container);
}
""", extra=["-DMODIFIER_OFFLINE_ONLY", "-DALICEHUB_WINDOWS", str(HUB / "save_presets.c"), str(HUB / "model.c"),
               str(ENGINE / "src/modifier.c"),
               str(ENGINE / "src/cJSON.c"), *(str(SYS4 / f"src/{s}.c") for s in sources)],
            libraries=["-lz", "-lm"], setup=assets)

    def test_save_editor_high_risk_confirmation_guards(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
            (mock / "switch.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int32_t Result;
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
typedef enum { AppletHookType_OnExitRequest = 1 } AppletHookType;
typedef void (*AppletHookFn)(AppletHookType hook, void *param);
typedef struct { int unused; } AppletHookCookie;
typedef struct { int unused; } SwkbdConfig;
void appletHook(AppletHookCookie *cookie, AppletHookFn fn, void *param);
Result appletLockExit(void);
void appletUnlockExit(void);
Result swkbdCreate(SwkbdConfig *c, int n);
void swkbdConfigMakePresetDefault(SwkbdConfig *c);
void swkbdConfigSetHeaderText(SwkbdConfig *c, const char *s);
void swkbdConfigSetSubText(SwkbdConfig *c, const char *s);
void swkbdConfigSetInitialText(SwkbdConfig *c, const char *s);
void swkbdConfigSetStringLenMax(SwkbdConfig *c, size_t len);
Result swkbdShow(SwkbdConfig *c, char *out, size_t out_size);
void swkbdClose(SwkbdConfig *c);
""",
                encoding="utf-8",
            )
            exe = root / "test_save_editor_confirm"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(mock), "-I", str(HUB), "-I", str(ENGINE / "include"),
                 str(HUB / "save_editor.c"), str(HUB / "save_presets.c"),
                 str(HUB / "model.c"), str(ENGINE / "src/cJSON.c"),
                 "-x", "c", "-", "-lpthread", "-lm", "-o", str(exe)],
                input=r"""
#include "hub.h"
#include "platform.h"
#include "save_presets.h"
#include "save_storage.h"
#include "modifier_api.h"
#include "cJSON.h"
#include <switch.h>
#include <assert.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void hub_register_save_editor(HubApp *app);

struct HubApp {
    const HubScreen *screens[16];
    size_t screen_count;
    const HubScreen *stack[12];
    size_t focus[12];
    HubGame games[12];
    bool has_game[12];
    size_t depth;
    char heading_title[128];
    char heading_subtitle[256];
    char list_titles[8][128];
    char list_subtitles[8][128];
    size_t list_count;
    char dialog_title[128];
    char toast[128];
};

static bool progress_active;
static int local_writes, global_writes;
static char last_write_json[2048];
static const char *swkbd_next_value = "0";
static char local_summary_json[1024];
static char global_summary_json[1024];

void appletHook(AppletHookCookie *c, AppletHookFn fn, void *p) { (void)c;(void)fn;(void)p; }
Result appletLockExit(void) { return 0; }
void appletUnlockExit(void) {}
Result swkbdCreate(SwkbdConfig *c, int n) { (void)c;(void)n; return 0; }
void swkbdConfigMakePresetDefault(SwkbdConfig *c) { (void)c; }
void swkbdConfigSetHeaderText(SwkbdConfig *c, const char *s) { (void)c;(void)s; }
void swkbdConfigSetSubText(SwkbdConfig *c, const char *s) { (void)c;(void)s; }
void swkbdConfigSetInitialText(SwkbdConfig *c, const char *s) { (void)c;(void)s; }
void swkbdConfigSetStringLenMax(SwkbdConfig *c, size_t len) { (void)c;(void)len; }
Result swkbdShow(SwkbdConfig *c, char *out, size_t out_size)
{
    (void)c;
    snprintf(out, out_size, "%s", swkbd_next_value);
    return 0;
}
void swkbdClose(SwkbdConfig *c) { (void)c; }

const char *hub_root(void) { return "/tmp/alicehub-save-editor-test"; }
bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    return (size_t)snprintf(out, HUB_PATH_SIZE, "romfs:/%s", rel ? rel : "") < HUB_PATH_SIZE;
}
void hub_exit_lock(void) {}
void hub_exit_unlock(void) {}
void hub_lifecycle_register(HubLifecycleNode *node, HubLifecycleCallback cb, void *userdata)
{
    (void)node; (void)cb; (void)userdata;
}
bool hub_text_prompt(HubApp *app, const char *header, const char *guide,
                     const char *initial, bool numeric, char *out, size_t cap)
{
    (void)app; (void)header; (void)guide; (void)initial; (void)numeric;
    snprintf(out, cap, "%s", swkbd_next_value);
    return true;
}

bool hub_register_screen(HubApp *app, const HubScreen *s)
{
    app->screens[app->screen_count++] = s;
    return true;
}
bool hub_register_action(HubApp *app, HubActionGroup g, const HubActionEntry *e) { (void)app;(void)g;(void)e; return true; }
bool hub_push(HubApp *app, const char *id, const HubGame *game)
{
    for (size_t i = 0; i < app->screen_count; ++i) {
        if (!strcmp(app->screens[i]->id, id)) {
            size_t d = app->depth++;
            app->stack[d] = app->screens[i];
            app->focus[d] = (size_t)-1;
            app->has_game[d] = game != NULL;
            if (game) app->games[d] = *game;
            return true;
        }
    }
    return false;
}
bool hub_pop(HubApp *app) { if (app->depth == 0) return false; --app->depth; return true; }
void hub_wait_for_release(HubApp *app) { (void)app; }
void hub_dialog(HubApp *app, const char *t, const char *d) { (void)d; snprintf(app->dialog_title, sizeof(app->dialog_title), "%s", t); }
void hub_toast(HubApp *app, const char *m) { snprintf(app->toast, sizeof(app->toast), "%s", m); }
void hub_heading(HubApp *app, const char *t, const char *s)
{
    snprintf(app->heading_title, sizeof(app->heading_title), "%s", t ? t : "");
    snprintf(app->heading_subtitle, sizeof(app->heading_subtitle), "%s", s ? s : "");
}
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    (void)focus;
    app->list_count = count;
    for (size_t i = 0; i < count && i < 8; ++i) {
        HubItem it = items(data, i);
        snprintf(app->list_titles[i], sizeof(app->list_titles[i]), "%s", it.title ? it.title : "");
        snprintf(app->list_subtitles[i], sizeof(app->list_subtitles[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}
void hub_hints(HubApp *app, const char *a, const char *b, const char *x) { (void)app;(void)a;(void)b;(void)x; }
void hub_hints_extra(HubApp *app, const char *a, const char *b, const char *x, const char *y, bool p) { (void)app;(void)a;(void)b;(void)x;(void)y;(void)p; }
bool hub_move_focus(size_t *focus, size_t count, size_t columns, size_t page, HubInput event)
{
    (void)columns; (void)page;
    if (!count) return false;
    if (event == HUB_DOWN && *focus + 1 < count) { ++*focus; return true; }
    if (event == HUB_UP && *focus > 0) { --*focus; return true; }
    return false;
}
bool hub_progress_publish(const HubProgress *p) { (void)p; progress_active = true; return true; }
void hub_progress_remove(const char *id) { (void)id; progress_active = false; }

bool hub_save_supported(const char *game_dir) { (void)game_dir; return true; }
bool hub_save_recover(const char *save_dir) { (void)save_dir; return true; }
bool hub_save_scan(const char *save_dir, HubSaveSlots *slots)
{
    (void)save_dir;
    slots->paths = calloc(1, sizeof(*slots->paths));
    strcpy(slots->paths[0], "LocalSave1.asd");
    slots->count = 1;
    return true;
}
bool hub_save_join(HubSavePath out, const char *a, const char *b) { snprintf(out, HUB_PATH_SIZE, "%s/%s", a, b); return true; }
bool hub_save_global_paths(const char *dir, HubSavePath g, HubSavePath c)
{
    snprintf(g, HUB_PATH_SIZE, "%s/GlobalSave.asd", dir);
    snprintf(c, HUB_PATH_SIZE, "%s/Collection.asd", dir);
    return true;
}
bool hub_save_has_backup(const char *path, HubSaveBackup kind) { (void)path;(void)kind; return false; }
bool hub_save_has_set_backup(const char *dir, HubSaveBackup kind) { (void)dir;(void)kind; return false; }
bool hub_save_install_unlock(const char *dir, const char *assets) { (void)dir;(void)assets; return true; }
bool hub_save_restore(const char *path, HubSaveBackup kind) { (void)path;(void)kind; return true; }
bool hub_save_restore_set(const char *dir, HubSaveBackup kind) { (void)dir;(void)kind; return true; }

char *modifier_api_read_local_save_summary(const char *path) { (void)path; return strdup(local_summary_json); }
char *modifier_api_read_global_save_summary(const char *g, const char *c) { (void)g;(void)c; return strdup(global_summary_json); }
bool modifier_api_write_local_save_mod(const char *path, const char *json)
{
    (void)path;
    ++local_writes;
    snprintf(last_write_json, sizeof(last_write_json), "%s", json);
    return true;
}
bool modifier_api_write_global_save_mod(const char *g, const char *c, const char *json)
{
    (void)g; (void)c;
    ++global_writes;
    snprintf(last_write_json, sizeof(last_write_json), "%s", json);
    return true;
}

static void draw_top(HubApp *app)
{
    size_t d = app->depth - 1;
    app->stack[d]->draw(app, &app->focus[d], app->has_game[d] ? &app->games[d] : NULL);
}

static bool send_input(HubApp *app, HubInput in)
{
    size_t d = app->depth - 1;
    bool handled = app->stack[d]->input(app, &app->focus[d], app->has_game[d] ? &app->games[d] : NULL, in);
    if (!handled && in == HUB_BACK)
        hub_pop(app);
    return handled;
}

static void drain_worker(HubApp *app)
{
    for (int i = 0; i < 100000; ++i) {
        draw_top(app);
        if (!progress_active)
            return;
        sched_yield();
    }
    assert(false && "worker timed out");
}

static const char *top_id(const HubApp *app) { return app->stack[app->depth - 1]->id; }

static void open_slot(HubApp *app, const HubGame *game, bool global_slot)
{
    app->depth = 0;
    assert(hub_push(app, "save-editor.menu", game));
    drain_worker(app);
    assert(!strcmp(top_id(app), "save-editor.menu"));
    /* Row 0 = Global save, Row 1 = LocalSave1.asd */
    app->focus[app->depth - 1] = global_slot ? 0 : 1;
    send_input(app, HUB_CONFIRM);
    assert(!strcmp(top_id(app), "save-editor.fields"));
    drain_worker(app);
}

int main(void)
{
    snprintf(local_summary_json, sizeof(local_summary_json),
        "{\"valid\":true,\"foodTicket\":10,\"cardCount\":5,\"charCount\":4}");
    snprintf(global_summary_json, sizeof(global_summary_json),
        "{\"hasGlobal\":true,\"hasCollection\":true,\"hasCommonSystemData\":true,"
        "\"totalClearPoint\":10,\"CollectionClearB\":0,\"OpenMonsterpedia\":0,"
        "\"TrophyComplete\":0,\"CardComplete\":0,\"charRankCount\":3,\"takeOverCardCount\":3}");

    HubApp app = {0};
    hub_register_save_editor(&app);
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Rance10"));

    /* --- Part 1: ALL 4 local presets require save-editor.confirm (default Cancel at index 0) --- */
    open_slot(&app, &game, false);
    for (size_t p = 0; p < hub_save_preset_count(false); ++p) {
        /* Enter presets screen (row 0 on fields screen) */
        app.focus[app.depth - 1] = 0;
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.presets"));
        draw_top(&app);
        app.focus[app.depth - 1] = p;

        int before = local_writes;
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.confirm"));
        assert(local_writes == before);

        /* Default focus must be 0 ("Cancel"), subtitle must name preset */
        draw_top(&app);
        assert(app.focus[app.depth - 1] == 0);
        assert(!strcmp(app.list_titles[0], "Cancel"));
        assert(!strcmp(app.list_titles[1], "Apply preset"));
        assert(strstr(app.heading_subtitle, hub_save_preset_label(false, p)) != NULL);

        /* Cancel via row 0 -> stays on presets, zero writes */
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.presets"));
        assert(local_writes == before);

        /* Re-open confirm and cancel via B (HUB_BACK) -> stays on presets, zero writes */
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.confirm"));
        send_input(&app, HUB_BACK);
        assert(!strcmp(top_id(&app), "save-editor.presets"));
        assert(local_writes == before);

        /* Re-open confirm, move Down to index 1, press A -> applies preset and pops back to fields */
        send_input(&app, HUB_CONFIRM);
        draw_top(&app);
        send_input(&app, HUB_DOWN);
        assert(app.focus[app.depth - 1] == 1);
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.fields"));
        drain_worker(&app);
        assert(local_writes == before + 1);
    }

    /* --- Part 2: Local ordinary edit saves directly on X; ALL 5 local bulk fields require confirm --- */
    /* Available local rows: 0=Presets, 1=foodTicket, 2=setCardCount, 3=cardAtkBonus, 4=cardHpBonus, 5=setCharStar, 6=setCharExp */
    swkbd_next_value = "77";
    app.focus[app.depth - 1] = 1; /* foodTicket (ordinary) */
    send_input(&app, HUB_CONFIRM);
    int writes_before = local_writes;
    send_input(&app, HUB_ACTION);
    assert(!strcmp(top_id(&app), "save-editor.fields"));
    drain_worker(&app);
    assert(local_writes == writes_before + 1);
    assert(strstr(last_write_json, "\"foodTicket\":77") != NULL);

    for (size_t row = 2; row <= 6; ++row) {
        swkbd_next_value = "5";
        app.focus[app.depth - 1] = row;
        send_input(&app, HUB_CONFIRM);
        writes_before = local_writes;
        send_input(&app, HUB_ACTION);
        assert(!strcmp(top_id(&app), "save-editor.confirm"));
        draw_top(&app);
        assert(app.focus[app.depth - 1] == 0 && !strcmp(app.list_titles[0], "Cancel"));
        /* Cancel preserves pending edits without writing */
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.fields"));
        assert(local_writes == writes_before);
        /* Press X again, Down + A confirms and writes */
        send_input(&app, HUB_ACTION);
        assert(!strcmp(top_id(&app), "save-editor.confirm"));
        draw_top(&app);
        send_input(&app, HUB_DOWN);
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.fields"));
        drain_worker(&app);
        assert(local_writes == writes_before + 1);
    }

    /* --- Part 3: Global preset + all 4 completion flags + 2 global bulk fields require confirm --- */
    open_slot(&app, &game, true);
    /* Global preset */
    app.focus[app.depth - 1] = 0;
    send_input(&app, HUB_CONFIRM);
    assert(!strcmp(top_id(&app), "save-editor.presets"));
    draw_top(&app);
    send_input(&app, HUB_CONFIRM);
    assert(!strcmp(top_id(&app), "save-editor.confirm"));
    draw_top(&app);
    assert(app.focus[app.depth - 1] == 0);
    assert(strstr(app.heading_subtitle, hub_save_preset_label(true, 0)) != NULL);
    send_input(&app, HUB_DOWN);
    send_input(&app, HUB_CONFIRM);
    assert(!strcmp(top_id(&app), "save-editor.fields"));
    drain_worker(&app);
    assert(global_writes == 1);

    /* Available global rows: 0=Presets, 1=totalClearPoint (ordinary),
       2=CollectionClearB, 3=OpenMonsterpedia, 4=TrophyComplete, 5=CardComplete,
       6=setAllCharRank, 7=setTakeOverCardCount */
    swkbd_next_value = "42";
    app.focus[app.depth - 1] = 1; /* totalClearPoint (ordinary) */
    send_input(&app, HUB_CONFIRM);
    send_input(&app, HUB_ACTION);
    assert(!strcmp(top_id(&app), "save-editor.fields"));
    drain_worker(&app);
    assert(global_writes == 2);

    for (size_t row = 2; row <= 7; ++row) {
        swkbd_next_value = "1";
        app.focus[app.depth - 1] = row;
        send_input(&app, HUB_CONFIRM);
        int gb = global_writes;
        send_input(&app, HUB_ACTION);
        assert(!strcmp(top_id(&app), "save-editor.confirm"));
        draw_top(&app);
        assert(app.focus[app.depth - 1] == 0 && !strcmp(app.list_titles[0], "Cancel"));
        send_input(&app, HUB_BACK);
        assert(!strcmp(top_id(&app), "save-editor.fields"));
        assert(global_writes == gb);
        send_input(&app, HUB_ACTION);
        assert(!strcmp(top_id(&app), "save-editor.confirm"));
        draw_top(&app);
        send_input(&app, HUB_DOWN);
        send_input(&app, HUB_CONFIRM);
        assert(!strcmp(top_id(&app), "save-editor.fields"));
        drain_worker(&app);
        assert(global_writes == gb + 1);
    }

    /* Cleanly exit fields & menu */
    send_input(&app, HUB_BACK);
    send_input(&app, HUB_BACK);
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)


class SwitchHubTest(unittest.TestCase):
    def test_online_catalog_links_the_published_mobile_terms(self):
        online = (HUB / "online.c").read_text(encoding="utf-8")
        path = re.search(r'^#define TERMS_URL "https://github.com/TomorrowX6/AliceHub/blob/main/([^"]+)"$',
                         online, re.M)[1]
        terms = (REPO / path).read_text(encoding="utf-8")
        android = REPO / "project/app/src/main/res"
        for locale, heading in (("values-zh", "简体中文"), ("values", "English"), ("values-ja", "日本語")):
            strings = ET.parse(android / locale / "strings.xml")
            mobile = strings.find("./string[@name='online_disclaimer_msg']").text.replace(r"\n", "\n")
            published = terms.split(f"## {heading}\n\n", 1)[1].split("\n\n## ", 1)[0]
            self.assertEqual(mobile, published.rstrip("\n"))
        with tempfile.TemporaryDirectory() as tmp:
            index = Path(tmp) / "online_catalog.inc"
            subprocess.run(["python3", str(HUB / "generate_online_catalog.py"), str(REPO), str(index)],
                           check=True)
            generated = index.read_text(encoding="utf-8")
            self.assertIn('{"gakuenking",', generated)
            self.assertNotIn("online_terms", generated)

    def test_online_manifest_and_resume(self):
        repo = Path(__file__).resolve().parents[3]
        hub = repo / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(hub), "-I", str(repo / "xsystem4/include"),
                 str(hub / "model.c"), str(hub / "install_transaction.c"), str(hub / "fs_util.c"),
                 str(hub / "online_manifest.c"), str(repo / "xsystem4/src/cJSON.c"),
                 "-x", "c", "-", "-o", str(Path(tmp) / "test")],
                input=r"""
#include "online_manifest.h"
#include <assert.h>
#include <string.h>

#define SHA "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF"
#define ENTRY(PATH, BYTES) "{\"path\":\"" PATH "\",\"key\":\"Test/日本 語.ald\"," \
                           "\"sha256\":\"" SHA "\",\"size\":" BYTES "}"
#define MANIFEST(ENTRIES) "{\"baseName\":\"Test Game\",\"files\":[" ENTRIES "]}"

int main(void)
{
    OnlineManifest doc = {0};
    assert(online_manifest_parse(MANIFEST(ENTRY("GAMEsa.ALD", "4294967295") ","
                                         ENTRY("data\\\\sample", "0")), &doc));
    assert(doc.count == 2 && doc.total == ONLINE_FILE_LIMIT);
    assert(!strcmp(doc.folder, "Test Game") && !strcmp(doc.files[0].path, "data/sample"));
    assert(doc.files[0].order == 1 && doc.files[1].order == 0);
    assert(!strcmp(doc.files[1].sha256,
                   "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
    assert(online_boot_marker(doc.files[1].path) == HUB_XSYSTEM35);
    assert(online_boot_marker("ADISK.DAT") == HUB_SYSTEM3);
    assert(online_boot_marker("AliceStart.ini") == HUB_XSYSTEM4);
    assert(online_boot_marker("nested/ADISK.DAT") == HUB_ENGINE_COUNT);
    online_manifest_free(&doc);
    assert(!online_manifest_parse(MANIFEST(ENTRY("GAMEsa.ALD", "4294967296")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY("GAMEsa.ALD", "23.25")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY("GAMEsa.ALD", "-1")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY("../file", "1")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY("AA", "1") "," ENTRY("aa/b", "1")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY("FILE", "1") "," ENTRY("file", "1")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY(".AliceHub-online-v1", "1")), &doc));
    assert(!online_manifest_parse(MANIFEST(ENTRY("n\\u0000ul", "1")), &doc));
    char url[ONLINE_URL_SIZE];
    assert(online_payload_url("rance10", NULL, url) &&
           !strcmp(url, "https://alicehub.000.moe/rance10/manifest.json"));
    assert(online_payload_url("test", "Test/日本 語.ald", url) &&
           !strcmp(url, "https://alicehub.000.moe/test/files/Test/%e6%97%a5%e6%9c%ac%20%e8%aa%9e.ald"));
    assert(!online_payload_url("test", "../file", url));
    assert(!online_payload_url("https://bad.invalid", "file", url));
    assert(online_resume_matches("bytes 2-3/4", "\"abc\"", "\"abc\"", 2, 4));
    assert(!online_resume_matches("bytes 2-3/4", "\"def\"", "\"abc\"", 2, 4));
    assert(!online_resume_matches("bytes 2-3/4", "W/\"abc\"", "\"abc\"", 2, 4));
    assert(!online_resume_matches("bytes 0-3/4", "\"abc\"", "\"abc\"", 2, 4));
    assert(!online_content_range("bytes 2-3/5", 2, 4));
    assert(!online_content_range("bytes 2-2/4", 2, 4));
    assert(!online_content_range("bytes 18446744073709551616-3/4", 2, 4));
    assert(!online_content_range("bytes 2-3/4 trailing", 2, 4));
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(Path(tmp) / "test")], cwd=tmp, check=True)

    def test_online_install_cjk_0x5c_and_manifest_order_overlay(self):
        import hashlib
        import json

        def raw_zip(entries):
            local = bytearray()
            central = bytearray()
            for name, data in entries:
                crc = zlib.crc32(data) & 0xFFFFFFFF
                central += struct.pack(
                    "<4s6H3I5H2I", b"PK\x01\x02", 20, 20, 0, 0, 0, 0,
                    crc, len(data), len(data), len(name), 0, 0, 0, 0, 0, len(local)
                ) + name
                local += struct.pack(
                    "<4s5H3I2H", b"PK\x03\x04", 20, 0, 0, 0, 0,
                    crc, len(data), len(data), len(name), 0
                ) + name + data
            return bytes(local + central + struct.pack(
                "<4s4H2IH", b"PK\x05\x06", 0, 0, len(entries), len(entries),
                len(central), len(local), 0
            ))

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            sd = root / "sd"
            sd.mkdir()
            fixtures = root / "fixtures"
            fixtures.mkdir()

            sjis_name = "表示/テストソ.txt".encode("cp932")
            self.assertIn(0x5C, sjis_name)
            z_base = raw_zip([
                (b"System40.ini", b"base-ini"),
                (b"Game.ain", b"base-ain"),
                (sjis_name, b"sjis-0x5c-ok"),
            ])
            a_patch = raw_zip([
                (b"Game.ain", b"patch-ain"),
                (b"Overlay.txt", b"from-patch-zip"),
            ])
            overlay_direct = b"from-direct-file"
            alice_ini = b"direct-overlay-ini"

            payloads = {
                "z_base.zip": z_base,
                "a_patch.zip": a_patch,
                "Overlay.txt": overlay_direct,
                "AliceStart.ini": alice_ini,
            }
            for name, data in payloads.items():
                (fixtures / name).write_bytes(data)

            def entry(name, extract=False):
                data = payloads[name]
                item = {
                    "path": name,
                    "key": name,
                    "sha256": hashlib.sha256(data).hexdigest(),
                    "size": len(data),
                }
                if extract:
                    item["extract"] = True
                return item

            manifest_a = {
                "baseName": "OrderA",
                "files": [
                    entry("z_base.zip", extract=True),
                    entry("a_patch.zip", extract=True),
                    entry("Overlay.txt", extract=False),
                    entry("AliceStart.ini", extract=False),
                ],
            }
            manifest_b = {
                "baseName": "OrderB",
                "files": [
                    entry("AliceStart.ini", extract=False),
                    entry("Overlay.txt", extract=False),
                    entry("z_base.zip", extract=True),
                    entry("a_patch.zip", extract=True),
                ],
            }
            (fixtures / "game_a.json").write_text(json.dumps(manifest_a), encoding="utf-8")
            (fixtures / "game_b.json").write_text(json.dumps(manifest_b), encoding="utf-8")

            pkg = subprocess.run(["pkg-config", "--cflags", "--libs", "libarchive", "zlib"],
                                 check=True, capture_output=True, text=True)
            exe = root / "test_online_install"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(REPO / "xsystem4/include"),
                 str(HUB / "model.c"), str(HUB / "fs_util.c"),
                 str(HUB / "install_transaction.c"), str(HUB / "online_manifest.c"),
                 str(HUB / "online_install.c"), str(HUB / "local_import.c"),
                 str(HUB / "import_zip.c"), str(HUB / "import_iso.c"), str(HUB / "import_fdi.c"),
                 str(REPO / "xsystem4/src/cJSON.c"),
                 "-x", "c", "-", "-o", str(exe), *shlex.split(pkg.stdout)],
                input=r"""
#include "online_install.h"
#include "online_download.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const char *g_sd;
static const char *g_fixtures;

const char *hub_root(void) { return g_sd; }
static bool never_stop(void *ctx) { (void)ctx; return false; }
static void noop_report(void *ctx, uint64_t a, uint64_t b) { (void)ctx; (void)a; (void)b; }
static void noop_step(void *ctx, const char *label, uint64_t done, uint64_t total) {
    (void)ctx; (void)label; (void)done; (void)total;
}

bool online_fetch_manifest(const char *id, OnlineManifest *out, OnlineTransfer *transfer)
{
    (void)transfer;
    char path[HUB_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/%s.json", g_fixtures, id);
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    rewind(fp);
    char *buf = calloc((size_t)sz + 1, 1);
    assert(buf && (long)fread(buf, 1, (size_t)sz, fp) == sz);
    fclose(fp);
    bool ok = online_manifest_parse(buf, out);
    free(buf);
    return ok;
}

uint64_t online_cached_bytes(const char *id, const OnlineEntry *entry, const char *cache)
{
    (void)id; (void)entry; (void)cache;
    return 0;
}

bool online_fetch_file(const char *id, const OnlineEntry *entry, const char *cache,
                       char path[HUB_PATH_SIZE], OnlineTransfer *transfer)
{
    (void)id; (void)cache; (void)transfer;
    return (size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s", g_fixtures, entry->key) < HUB_PATH_SIZE;
}

bool online_verified_file(const char *path, const OnlineEntry *entry, OnlineTransfer *transfer)
{
    (void)transfer;
    struct stat st;
    return !stat(path, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size == entry->size;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    g_sd = argv[1];
    g_fixtures = argv[2];
    const char *ids[] = {"game_a", "game_b"};
    for (size_t i = 0; i < 2; ++i) {
        OnlinePlan plan = {0};
        OnlineTransfer tx = {.stopping = never_stop, .report = noop_report};
        assert(online_inspect(ids[i], &plan, &tx));
        assert(online_install(ids[i], &plan, &tx, noop_step));
    }
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe), str(sd), str(fixtures)], check=True)

            game_a = sd / "xsystem4/games/OrderA"
            self.assertEqual((game_a / "表示/テストソ.txt").read_bytes(), b"sjis-0x5c-ok")
            self.assertEqual((game_a / "Game.ain").read_bytes(), b"patch-ain")
            self.assertEqual((game_a / "Overlay.txt").read_bytes(), b"from-direct-file")
            self.assertEqual((game_a / "System40.ini").read_bytes(), b"base-ini")
            self.assertEqual((game_a / "AliceStart.ini").read_bytes(), b"direct-overlay-ini")

            game_b = sd / "xsystem4/games/OrderB"
            self.assertEqual((game_b / "表示/テストソ.txt").read_bytes(), b"sjis-0x5c-ok")
            self.assertEqual((game_b / "Game.ain").read_bytes(), b"patch-ain")
            self.assertEqual((game_b / "Overlay.txt").read_bytes(), b"from-patch-zip")

    def test_online_install_rename_dedup_and_phase2_rollback(self):
        import hashlib
        import json

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            sd = root / "sd"
            sd.mkdir()
            fixtures = root / "fixtures"
            fixtures.mkdir()

            extra_zip_path = fixtures / "extra.zip"
            with zipfile.ZipFile(extra_zip_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("FromZip.txt", b"zip-extra")
            good_patch_path = fixtures / "good_patch.zip"
            with zipfile.ZipFile(good_patch_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("Overlay.txt", b"zip-ov")

            payloads = {
                "Game.ain": b"ain-bytes-unique",
                "Big.afa": b"B" * (300 * 1024),
                "DupA.dat": b"duplicate-content-xyz",
                "DupB.dat": b"duplicate-content-xyz",
                "Overlay.txt": b"direct-ov",
                "extra.zip": extra_zip_path.read_bytes(),
                "good_patch.zip": good_patch_path.read_bytes(),
                "bad.zip": b"not-a-valid-zip-archive",
            }
            for name, data in payloads.items():
                (fixtures / name).write_bytes(data)

            def entry(path_name, key_name=None, extract=False):
                key_name = key_name or path_name
                data = payloads[key_name]
                item = {
                    "path": path_name,
                    "key": key_name,
                    "sha256": hashlib.sha256(data).hexdigest(),
                    "size": len(data),
                }
                if extract:
                    item["extract"] = True
                return item

            manifest_rename = {
                "baseName": "RenameGame",
                "files": [
                    entry("Game.ain"),
                    entry("Big.afa"),
                    entry("DupA.dat"),
                    entry("DupB.dat"),
                    entry("extra.zip", extract=True),
                ],
            }
            manifest_fail_p2 = {
                "baseName": "FailP2",
                "files": [
                    entry("Game.ain"),
                    entry("Overlay.txt"),
                    entry("good_patch.zip", extract=True),
                    entry("bad.zip", extract=True),
                ],
            }
            manifest_pause_p2 = {
                "baseName": "PauseP2",
                "files": [
                    entry("Game.ain"),
                    entry("Overlay.txt"),
                    entry("good_patch.zip", extract=True),
                ],
            }
            (fixtures / "game_rename.json").write_text(json.dumps(manifest_rename), encoding="utf-8")
            (fixtures / "game_fail_p2.json").write_text(json.dumps(manifest_fail_p2), encoding="utf-8")
            (fixtures / "game_pause_p2.json").write_text(json.dumps(manifest_pause_p2), encoding="utf-8")

            pkg = subprocess.run(["pkg-config", "--cflags", "--libs", "libarchive", "zlib"],
                                 check=True, capture_output=True, text=True)
            exe = root / "test_online_rename"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(REPO / "xsystem4/include"),
                 str(HUB / "model.c"), str(HUB / "fs_util.c"),
                 str(HUB / "install_transaction.c"), str(HUB / "online_manifest.c"),
                 str(HUB / "online_install.c"), str(HUB / "local_import.c"),
                 str(HUB / "import_zip.c"), str(HUB / "import_iso.c"), str(HUB / "import_fdi.c"),
                 str(REPO / "xsystem4/src/cJSON.c"),
                 "-x", "c", "-", "-o", str(exe), *shlex.split(pkg.stdout)],
                input=r"""
#include "online_install.h"
#include "online_download.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *g_sd;
static const char *g_fixtures;
static bool g_pause_on_unpack;
static bool g_stop_now;

typedef struct {
    char sha[ONLINE_SHA_SIZE];
    ino_t ino;
} CacheInode;

static CacheInode g_inodes[16];
static size_t g_inode_count;
static int g_stage_verify_calls;
static char g_stage_verified_paths[16][HUB_PATH_SIZE];

static void reset_tracking(void)
{
    g_inode_count = 0;
    g_stage_verify_calls = 0;
    g_stop_now = false;
}

static ino_t find_cache_inode(const char *sha)
{
    for (size_t i = 0; i < g_inode_count; ++i)
        if (!strcmp(g_inodes[i].sha, sha))
            return g_inodes[i].ino;
    assert(false);
    return 0;
}

static ino_t inode_of(const char *path)
{
    struct stat st;
    assert(!lstat(path, &st) && S_ISREG(st.st_mode));
    return st.st_ino;
}

const char *hub_root(void) { return g_sd; }
static bool check_stop(void *ctx) { (void)ctx; return g_stop_now; }
static void noop_report(void *ctx, uint64_t a, uint64_t b) { (void)ctx; (void)a; (void)b; }
static void track_step(void *ctx, const char *label, uint64_t done, uint64_t total)
{
    (void)ctx; (void)done; (void)total;
    if (g_pause_on_unpack && label && !strcmp(label, "Unpacking verified archive"))
        g_stop_now = true;
}

bool online_fetch_manifest(const char *id, OnlineManifest *out, OnlineTransfer *transfer)
{
    (void)transfer;
    char path[HUB_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/%s.json", g_fixtures, id);
    FILE *fp = fopen(path, "rb");
    if (!fp) return false;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    rewind(fp);
    char *buf = calloc((size_t)sz + 1, 1);
    assert(buf && (long)fread(buf, 1, (size_t)sz, fp) == sz);
    fclose(fp);
    bool ok = online_manifest_parse(buf, out);
    free(buf);
    return ok;
}

uint64_t online_cached_bytes(const char *id, const OnlineEntry *entry, const char *cache)
{
    (void)id;
    char path[HUB_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/%s.part", cache, entry->sha256);
    struct stat st;
    return !stat(path, &st) && S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
}

bool online_fetch_file(const char *id, const OnlineEntry *entry, const char *cache,
                       char path[HUB_PATH_SIZE], OnlineTransfer *transfer)
{
    (void)id; (void)transfer;
    assert((size_t)snprintf(path, HUB_PATH_SIZE, "%s/%s.part", cache, entry->sha256) < HUB_PATH_SIZE);
    struct stat st;
    if (lstat(path, &st) != 0) {
        char src[HUB_PATH_SIZE];
        snprintf(src, sizeof(src), "%s/%s", g_fixtures, entry->key);
        FILE *in = fopen(src, "rb");
        FILE *out = fopen(path, "wb");
        assert(in && out);
        unsigned char buf[65536];
        for (size_t n; (n = fread(buf, 1, sizeof(buf), in)) > 0;)
            assert(fwrite(buf, 1, n, out) == n);
        assert(!fclose(in) && !fclose(out));
    }
    ino_t ino = inode_of(path);
    bool seen = false;
    for (size_t i = 0; i < g_inode_count; ++i) {
        if (!strcmp(g_inodes[i].sha, entry->sha256)) {
            assert(g_inodes[i].ino == ino);
            seen = true;
            break;
        }
    }
    if (!seen) {
        assert(g_inode_count < 16);
        strcpy(g_inodes[g_inode_count].sha, entry->sha256);
        g_inodes[g_inode_count].ino = ino;
        ++g_inode_count;
    }
    return true;
}

bool online_verified_file(const char *path, const OnlineEntry *entry, OnlineTransfer *transfer)
{
    (void)transfer;
    if (strstr(path, "/stage/")) {
        assert(g_stage_verify_calls < 16);
        snprintf(g_stage_verified_paths[g_stage_verify_calls++], HUB_PATH_SIZE, "%s", path);
    }
    struct stat st;
    return !stat(path, &st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size == entry->size;
}

int main(int argc, char **argv)
{
    assert(argc == 7);
    g_sd = argv[1];
    g_fixtures = argv[2];
    const char *sha_ain = argv[3];
    const char *sha_big = argv[4];
    const char *sha_dup = argv[5];
    const char *sha_ov = argv[6];

    /* 1. Cache-to-stage rename preserves inode, skips online_verified_file on moved files, handles duplicate SHA */
    reset_tracking();
    g_pause_on_unpack = false;
    OnlinePlan plan = {0};
    OnlineTransfer tx = {.stopping = check_stop, .report = noop_report};
    assert(online_inspect("game_rename", &plan, &tx));
    assert(online_install("game_rename", &plan, &tx, track_step));

    char target[HUB_PATH_SIZE], p[HUB_PATH_SIZE * 2];
    snprintf(target, sizeof(target), "%s/xsystem4/games/RenameGame", g_sd);
    snprintf(p, sizeof(p), "%s/Game.ain", target);
    assert(inode_of(p) == find_cache_inode(sha_ain));
    snprintf(p, sizeof(p), "%s/Big.afa", target);
    assert(inode_of(p) == find_cache_inode(sha_big));
    snprintf(p, sizeof(p), "%s/DupA.dat", target);
    assert(inode_of(p) != find_cache_inode(sha_dup)); /* copied because DupB shares SHA */
    snprintf(p, sizeof(p), "%s/DupB.dat", target);
    assert(inode_of(p) == find_cache_inode(sha_dup)); /* last entry moved via rename */
    /* online_verified_file MUST only have been called on copied DupA.dat, never on moved files */
    assert(g_stage_verify_calls == 1);
    assert(strstr(g_stage_verified_paths[0], "DupA.dat") != NULL);

    /* 2. Phase 2 failure restores moved direct files AND archive-overwritten moved file back to cache/ */
    reset_tracking();
    g_pause_on_unpack = false;
    plan = (OnlinePlan){0};
    tx = (OnlineTransfer){.stopping = check_stop, .report = noop_report};
    assert(online_inspect("game_fail_p2", &plan, &tx));
    assert(!online_install("game_fail_p2", &plan, &tx, track_step));
    snprintf(p, sizeof(p), "%s/.online-v1/game_fail_p2/%s.part", g_sd, sha_ain);
    assert(inode_of(p) == find_cache_inode(sha_ain));
    snprintf(p, sizeof(p), "%s/.online-v1/game_fail_p2/%s.part", g_sd, sha_ov);
    assert(inode_of(p) == find_cache_inode(sha_ov));
    FILE *fp = fopen(p, "rb");
    char ov_buf[32] = {0};
    assert(fp && fread(ov_buf, 1, sizeof(ov_buf) - 1, fp) == 9 && !fclose(fp));
    assert(!strcmp(ov_buf, "direct-ov"));
    snprintf(p, sizeof(p), "%s/xsystem4/.install-v1/FailP2", g_sd);
    assert(access(p, F_OK) != 0);

    /* 3. Phase 2 pause restores moved files back to cache/, and subsequent resume succeeds */
    reset_tracking();
    g_pause_on_unpack = true;
    plan = (OnlinePlan){0};
    tx = (OnlineTransfer){.stopping = check_stop, .report = noop_report};
    assert(online_inspect("game_pause_p2", &plan, &tx));
    assert(!online_install("game_pause_p2", &plan, &tx, track_step));
    ino_t cached_ain_ino = find_cache_inode(sha_ain);
    ino_t cached_ov_ino = find_cache_inode(sha_ov);
    snprintf(p, sizeof(p), "%s/.online-v1/game_pause_p2/%s.part", g_sd, sha_ain);
    assert(inode_of(p) == cached_ain_ino);
    snprintf(p, sizeof(p), "%s/.online-v1/game_pause_p2/%s.part", g_sd, sha_ov);
    assert(inode_of(p) == cached_ov_ino);

    /* Resume without pause succeeds and reuses the restored cached files */
    g_pause_on_unpack = false;
    g_stop_now = false;
    assert(online_install("game_pause_p2", &plan, &tx, track_step));
    snprintf(p, sizeof(p), "%s/xsystem4/games/PauseP2/Game.ain", g_sd);
    assert(inode_of(p) == cached_ain_ino);
    snprintf(p, sizeof(p), "%s/.online-v1/game_pause_p2", g_sd);
    assert(access(p, F_OK) != 0);

    puts("ONLINE_INSTALL_RENAME_ROLLBACK_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run(
                [
                    str(exe),
                    str(sd),
                    str(fixtures),
                    hashlib.sha256(payloads["Game.ain"]).hexdigest(),
                    hashlib.sha256(payloads["Big.afa"]).hexdigest(),
                    hashlib.sha256(payloads["DupA.dat"]).hexdigest(),
                    hashlib.sha256(payloads["Overlay.txt"]).hexdigest(),
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertIn("ONLINE_INSTALL_RENAME_ROLLBACK_OK", res.stdout)
            rename_dir = sd / "xsystem4/games/RenameGame"
            self.assertEqual((rename_dir / "Game.ain").read_bytes(), payloads["Game.ain"])
            self.assertEqual((rename_dir / "Big.afa").read_bytes(), payloads["Big.afa"])
            self.assertEqual((rename_dir / "DupA.dat").read_bytes(), payloads["DupA.dat"])
            self.assertEqual((rename_dir / "DupB.dat").read_bytes(), payloads["DupB.dat"])
            self.assertEqual((rename_dir / "FromZip.txt").read_bytes(), b"zip-extra")
            pause_dir = sd / "xsystem4/games/PauseP2"
            self.assertEqual((pause_dir / "Game.ain").read_bytes(), payloads["Game.ain"])
            self.assertEqual((pause_dir / "Overlay.txt").read_bytes(), b"zip-ov")

    def test_import_zip_duplicate_entry_overwrite_and_symlink_rejection(self):
        import warnings
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dup_zip = root / "dup.zip"
            with warnings.catch_warnings():
                warnings.simplefilter("ignore", UserWarning)
                with zipfile.ZipFile(dup_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                    zf.writestr("Game/System40.ini", b"first-ini")
                    zf.writestr("Game/System40.ini", b"second-ini")
                    zf.writestr("Game/Demo.ain", b"first-ain")
                    zf.writestr("Game/Demo.ain", b"second-ain")

            exe = root / "test_import_zip"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB),
                 str(HUB / "model.c"), str(HUB / "fs_util.c"),
                 str(HUB / "install_transaction.c"), str(HUB / "local_import.c"),
                 str(HUB / "import_zip.c"), str(HUB / "import_iso.c"), str(HUB / "import_fdi.c"),
                 "-x", "c", "-", "-lz", "-o", str(exe)],
                input=r"""
#include "local_import.h"
#include <assert.h>
#include <string.h>

static bool always_ok(void *data, const char *detail, uint64_t a, uint64_t b)
{
    (void)data; (void)detail; (void)a; (void)b;
    return true;
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    ImportCallbacks cb = {.update = always_ok};
    bool expect_ok = !strcmp(argv[3], "ok");
    bool actual = import_zip(argv[1], argv[2], &cb);
    return actual == expect_ok ? 0 : 1;
}
""",
                text=True,
                check=True,
            )

            # 1. Duplicate regular entries overwrite deterministically.
            out_ok = root / "out_ok"
            out_ok.mkdir()
            subprocess.run([str(exe), str(dup_zip), str(out_ok), "ok"], check=True)
            self.assertEqual((out_ok / "Game/System40.ini").read_bytes(), b"second-ini")
            self.assertEqual((out_ok / "Game/Demo.ain").read_bytes(), b"second-ain")

            # 2. Pre-existing symlink target is rejected without touching outside sentinel.
            outside = root / "outside.txt"
            outside.write_bytes(b"untouched")
            out_link = root / "out_link"
            (out_link / "Game").mkdir(parents=True)
            (out_link / "Game/System40.ini").symlink_to(outside)
            subprocess.run([str(exe), str(dup_zip), str(out_link), "fail"], check=True)
            self.assertEqual(outside.read_bytes(), b"untouched")

            # 3. Pre-existing directory at file path is rejected.
            out_dir = root / "out_dir"
            (out_dir / "Game/System40.ini").mkdir(parents=True)
            subprocess.run([str(exe), str(dup_zip), str(out_dir), "fail"], check=True)

    def test_update_check_defaults_and_release_tags(self):
        with tempfile.TemporaryDirectory() as tmp:
            test = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(REPO / "xsystem4/include"),
                 str(HUB / "update_check.c"), str(REPO / "xsystem4/src/cJSON.c"),
                 "-x", "c", "-", "-o", str(test)],
                input=r"""
#include "update_check.h"
#include <assert.h>
#include <string.h>

#define SHA "abcdef0123456789abcdef0123456789abcdef01"
#define RELEASE(TAG) "{\"tag_name\":\"" TAG "\"}"
#define COMPARE(STATUS) "{\"status\":\"" STATUS "\"}"

int main(void)
{
    assert(hub_update_enabled("."));
    assert(hub_update_set_enabled(".", false));
    assert(!hub_update_enabled("."));
    assert(hub_update_set_enabled(".", true));
    assert(hub_update_enabled("."));
    char tag[HUB_UPDATE_TAG_SIZE], url[HUB_UPDATE_COMPARE_URL_SIZE];
    assert(hub_update_release_tag(RELEASE("ABCDEF0"), tag));
    assert(hub_update_release_tag(RELEASE("1234567"), tag));
    assert(!strcmp(tag, "1234567"));
    assert(!hub_update_release_tag(RELEASE("v0.1"), tag));
    assert(!hub_update_release_tag(RELEASE("1234567") "junk", tag));
    assert(!hub_update_compare_url("unknown", "1234567", url));
    assert(hub_update_compare_url(SHA, tag, url));
    assert(!strcmp(url, HUB_UPDATE_API "/compare/1234567..." SHA "?per_page=1"));
    assert(hub_update_is_behind(COMPARE("behind")));
    assert(!hub_update_is_behind(COMPARE("identical")));
    assert(!hub_update_is_behind(COMPARE("ahead")));
    assert(!hub_update_is_behind(COMPARE("diverged")));
    assert(!hub_update_is_behind(COMPARE("behind") "junk"));
    assert(!hub_update_is_behind("{}"));
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(test)], cwd=tmp, check=True)

    def test_update_check_github_release_digest_parsing(self):
        with tempfile.TemporaryDirectory() as tmp:
            test = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(REPO / "xsystem4/include"),
                 str(HUB / "update_check.c"), str(REPO / "xsystem4/src/cJSON.c"),
                 "-x", "c", "-", "-o", str(test)],
                input=r"""
#include "update_check.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define HEX_LOWER "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
#define HEX_UPPER "0123456789ABCDEF0123456789abcdef0123456789ABCDEF0123456789ABCDEF"

int main(void)
{
    HubUpdateRelease rel;

    /* 1. Valid lowercase sha256 digest on matching asset */
    const char *j_lower =
        "{\"tag_name\":\"abcdef0\",\"assets\":["
        "{\"name\":\"AliceHub-abcdef0-psvita.vpk\","
        "\"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/abcdef0/AliceHub-abcdef0-psvita.vpk\","
        "\"size\":12345678,"
        "\"digest\":\"sha256:" HEX_LOWER "\"}"
        "]}";
    assert(hub_update_parse_github_release(j_lower, "psvita.vpk", &rel));
    assert(!strcmp(rel.tag, "abcdef0"));
    assert(rel.size == 12345678u);
    assert(!strcmp(rel.sha256, HEX_LOWER));

    /* 2. Uppercase/mixed-case hex digest is accepted and lowercased */
    const char *j_upper =
        "{\"tag_name\":\"1234567\",\"assets\":["
        "{\"name\":\"AliceHub-1234567-switch.zip\","
        "\"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/1234567/AliceHub-1234567-switch.zip\","
        "\"size\":999,"
        "\"digest\":\"sha256:" HEX_UPPER "\"}"
        "]}";
    assert(hub_update_parse_github_release(j_upper, "switch.zip", &rel));
    assert(!strcmp(rel.sha256, HEX_LOWER));

    /* 3. Non-matching earlier asset's digest must not leak into a digest-less selected asset */
    const char *j_noleak =
        "{\"tag_name\":\"abcdef0\",\"assets\":["
        "{\"name\":\"AliceHub-abcdef0-switch.zip\","
        "\"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/abcdef0/AliceHub-abcdef0-switch.zip\","
        "\"size\":100,\"digest\":\"sha256:" HEX_LOWER "\"},"
        "{\"name\":\"AliceHub-abcdef0-psvita.vpk\","
        "\"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/abcdef0/AliceHub-abcdef0-psvita.vpk\","
        "\"size\":200,\"digest\":null}"
        "]}";
    assert(hub_update_parse_github_release(j_noleak, "psvita.vpk", &rel));
    assert(rel.size == 200u);
    assert(rel.sha256[0] == '\0');

    /* 4. Invalid / unsupported digest formats leave out->sha256 empty without failing release parse */
    const char *bad_digests[] = {
        "\"sha512:" HEX_LOWER "\"",
        "\"SHA256:" HEX_LOWER "\"",
        "\"sha256:0123456789abcdef\"",
        "\"sha256:" HEX_LOWER "0\"",
        "\"sha256:zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz\"",
        "\"\"",
        "12345",
    };
    for (size_t i = 0; i < sizeof(bad_digests) / sizeof(*bad_digests); ++i) {
        char buf[1024];
        snprintf(buf, sizeof(buf),
                 "{\"tag_name\":\"abcdef0\",\"assets\":[{"
                 "\"name\":\"AliceHub-abcdef0-psvita.vpk\","
                 "\"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/abcdef0/AliceHub-abcdef0-psvita.vpk\","
                 "\"size\":42,\"digest\":%s}]}",
                 bad_digests[i]);
        assert(hub_update_parse_github_release(buf, "psvita.vpk", &rel));
        assert(rel.primary_url[0] != '\0');
        assert(rel.sha256[0] == '\0');
    }

    /* 5. Steam Deck wrapper preserves parsed GitHub digest (both primary and legacy fallback) */
    const char *j_sd =
        "{\"tag_name\":\"abcdef0\",\"assets\":["
        "{\"name\":\"AliceHub-abcdef0-x86_64.AppImage\","
        "\"browser_download_url\":\"https://github.com/TomorrowX6/AliceHub/releases/download/abcdef0/AliceHub-abcdef0-x86_64.AppImage\","
        "\"size\":555,\"digest\":\"sha256:" HEX_UPPER "\"}"
        "]}";
    assert(hub_update_parse_steamdeck_release(j_sd, &rel));
    assert(!strcmp(rel.sha256, HEX_LOWER));

    /* 6. Linux mirror parser also normalizes uppercase sha256 to lowercase */
    const char *j_mirror =
        "{\"version\":\"abcdef0\","
        "\"downloadUrl\":\"https://store.000.moe/steamdeck/AliceHub.AppImage\","
        "\"sha256\":\"" HEX_UPPER "\","
        "\"size\":777}";
    assert(hub_update_parse_linux_mirror(j_mirror, &rel));
    assert(!strcmp(rel.sha256, HEX_LOWER));
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(test)], cwd=tmp, check=True)

    def test_install_transaction(self):
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
                 str(hub / "model.c"), str(hub / "install_transaction.c"), str(hub / "fs_util.c"),
                 "-x", "c", "-", "-Wl,--wrap=rename", "-Wl,--wrap=fopen",
                 "-o", str(Path(tmp) / "test")],
                input=r"""
#include "install_transaction.h"
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define TARGET "./xsystem4/games/Alice"
#define WORK "./xsystem4/.install-v1/Alice"
static bool no_rename;
static unsigned copy_attempts, fail_at, crash_at;

int __real_rename(const char *, const char *);
int __wrap_rename(const char *source, const char *destination)
{
    struct stat st;
    if (no_rename && !lstat(source, &st) && S_ISDIR(st.st_mode)) {
        errno = ENOSYS;
        return -1;
    }
    return __real_rename(source, destination);
}

FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (!strncmp(path, TARGET "/", sizeof(TARGET)) && !strcmp(mode, "wbx")) {
        ++copy_attempts;
        if (copy_attempts == crash_at) _exit(42);
        if (copy_attempts == fail_at) {
            errno = EIO;
            return NULL;
        }
    }
    return __real_fopen(path, mode);
}

static void put(const char *path, int value)
{
    FILE *f = fopen(path, "wb");
    assert(f && fputc(value, f) != EOF && !fclose(f));
}

static bool verify(const char *dir, void *context)
{
    char path[HUB_PATH_SIZE];
    assert(snprintf(path, sizeof(path), "%s/data/game.dat", dir) < (int)sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    bool ok = fgetc(f) == *(int *)context;
    fclose(f);
    return ok;
}

static HubInstallTransaction *stage_overlay(const HubGame *game, int *value)
{
    HubInstallTransaction *tx = hub_install_begin(".", game);
    char path[HUB_PATH_SIZE];
    assert(tx && hub_install_stage_file(tx, "data/game.dat", path));
    put(path, *value);
    assert(hub_install_stage_file(tx, "added.dat", path));
    put(path, 9);
    assert(hub_install_verify(tx, verify, value));
    return tx;
}

int main(void)
{
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Alice"));
    assert(hub_install_recover("."));
    HubInstallTransaction *tx = hub_install_begin(".", &game);
    assert(tx);
    assert(!hub_install_begin(".", &game) && errno == EBUSY);
    assert(!hub_install_recover(".") && errno == EBUSY);
    char path[HUB_PATH_SIZE], target[HUB_PATH_SIZE];
    assert(hub_game_path(".", &game, target));
    assert(access(target, F_OK));
    assert(!hub_install_stage_file(tx, "../../outside", path));
    assert(!hub_install_stage_file(tx, "alias. /file", path));
    assert(hub_install_stage_file(tx, "data/game.dat", path));
    assert(!symlink("/tmp", path));
    assert(!hub_install_stage_file(tx, "data/game.dat", path));
    int old = 1, new = 2;
    assert(!hub_install_verify(tx, verify, &old));
    assert(!unlink(path));
    put(path, old);
    assert(!hub_install_commit(tx));
    assert(!hub_install_verify(tx, verify, &new));
    assert(hub_install_verify(tx, verify, &old));
    assert(hub_install_commit(tx) && verify(target, &old));

    assert(!mkdir("xsystem4/saves", 0700) && !mkdir("xsystem4/saves/Alice", 0700));
    put("xsystem4/saves/Alice/save.dat", 3);
    tx = hub_install_begin(".", &game);
    assert(tx && hub_install_stage_file(tx, "data/game.dat", path));
    put(path, new);
    assert(hub_install_verify(tx, verify, &new));
    assert(hub_install_rollback(tx) && verify(target, &old));

    const char *work = "xsystem4/.install-v1/Alice";
    const char *backup = "xsystem4/.install-v1/Alice/backup";
    tx = hub_install_begin(".", &game);
    assert(tx && hub_install_stage_file(tx, "data/game.dat", path));
    put(path, new);
    assert(!mkdir("xsystem4/.install-v1/Alice/backup", 0700));
    put("xsystem4/.install-v1/Alice/backup/occupied", 4);
    assert(hub_install_verify(tx, verify, &new));
    assert(!hub_install_commit(tx));
    assert(hub_install_rollback(tx) && verify(target, &old));

    assert(!mkdir(work, 0700) && !rename(target, backup));
    assert(hub_install_recover(".") && verify(target, &old));
    assert(!mkdir(work, 0700) && !mkdir(backup, 0700));
    assert(hub_install_recover(".") && verify(target, &old) && access(backup, F_OK));
    tx = hub_install_begin(".", &game);
    assert(tx && hub_install_stage_file(tx, "data/game.dat", path));
    put(path, new);
    assert(hub_install_verify(tx, verify, &new));
    assert(hub_install_commit(tx) && verify(target, &new));

    no_rename = true;
    tx = stage_overlay(&game, &old);
    assert(hub_install_commit(tx) && verify(target, &old));
    assert(!access(TARGET "/added.dat", F_OK) && access(WORK, F_OK));
    assert(!unlink(TARGET "/added.dat"));
    put(TARGET "/original.dat", 7);

    tx = stage_overlay(&game, &new);
    copy_attempts = 0;
    fail_at = 2;
    assert(!hub_install_commit(tx) && copy_attempts == 2);
    assert(!access(WORK "/replacing", F_OK) && !access(WORK "/backup/original.dat", F_OK));
    assert(hub_install_rollback(tx) && verify(target, &old));
    assert(!access(TARGET "/original.dat", F_OK) && access(TARGET "/added.dat", F_OK));

    pid_t child = fork();
    assert(child >= 0);
    if (child == 0) {
        copy_attempts = fail_at = 0;
        crash_at = 2;
        tx = stage_overlay(&game, &new);
        hub_install_commit(tx);
        _exit(99);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
    assert(!access(WORK "/replacing", F_OK) && !access(WORK "/backup/original.dat", F_OK));
    copy_attempts = 0;
    assert(!hub_install_recover("."));
    assert(!access(WORK "/replacing", F_OK) && !access(WORK "/backup/original.dat", F_OK));
    HubGame other;
    assert(hub_game_init(&other, HUB_XSYSTEM4, "Unrelated"));
    assert(!mkdir("xsystem4/games/Unrelated", 0700));
    HubLibrary library = {0};
    assert(hub_library_scan(&library, "."));
    bool found = false;
    for (size_t i = 0; i < library.count; ++i)
        found |= !strcmp(library.games[i].instance_id, other.instance_id);
    assert(found);
    assert(hub_install_pending(".", &game) && !hub_install_pending(".", &other));
    hub_library_free(&library);
    fail_at = 0;
    assert(hub_install_recover(".") && verify(target, &old));
    assert(!access(TARGET "/original.dat", F_OK) && access(TARGET "/added.dat", F_OK) && access(WORK, F_OK));
    assert(!access("xsystem4/saves/Alice/save.dat", F_OK));
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(Path(tmp) / "test")], cwd=tmp, check=True)

    def test_support_storage_and_error_export(self):
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
                 str(hub / "model.c"), str(hub / "support_files.c"),
                 "-x", "c", "-", "-o", str(Path(tmp) / "support")],
                input=r"""
#include "support_files.h"
#include <assert.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void write_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    assert(file && fputs(text, file) >= 0 && !fclose(file));
}

int main(void)
{
    const char *dirs[] = {"system3", "system3/games", "system3/saves", "cache",
                          "cache/nested", ".downloads"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); i++)
        assert(!mkdir(dirs[i], 0700));
    write_file("system3/games/data", "game");
    write_file("system3/saves/data", "save!");
    write_file(".downloads/data", "resume");
    write_file("cache/nested/data", "tmp");
    assert(!symlink("../../system3/games", "cache/nested/linked-game"));
    HubStorage storage = hub_support_storage(".");
    assert(storage.sizes_ok && storage.volume_ok && storage.capacity > 0);
    assert(storage.games == 4 && storage.saves == 5 && storage.cache == 3);
    assert(hub_support_clear_cache("."));
    assert(access("cache/nested", F_OK) && !access(".downloads/data", F_OK));
    storage = hub_support_storage(".");
    assert(storage.sizes_ok && storage.cache == 0 && storage.games == 4 && storage.saves == 5);
    /* Verify clearing >64 cache files without touching an active .local-import-v1 workspace */
    assert(!mkdir(".local-import-v1", 0700) && !mkdir(".local-import-v1/source", 0700));
    write_file(".local-import-v1/source/companion.afa", "active");
    for (int i = 0; i < 70; ++i) {
        char fpath[64];
        snprintf(fpath, sizeof(fpath), "cache/f_%03d.tmp", i);
        write_file(fpath, "tmp");
    }
    assert(hub_support_clear_cache("."));
    assert(access("cache/f_069.tmp", F_OK) != 0);
    assert(!access(".local-import-v1/source/companion.afa", F_OK));
    /* Verify shader binary cache stats & targeted clear without touching sibling cache files */
    assert(!mkdir("cache/shader_cache", 0700));
    write_file("cache/other.dat", "keep");
    write_file("cache/shader_cache/0123456789abcdef0123456789abcdef.bin", "binary1");
    write_file("cache/shader_cache/fedcba9876543210fedcba9876543210.bin", "binary22");
    write_file("cache/shader_cache/driver.sig", "0123456789abcdef\n");
    storage = hub_support_storage(".");
    assert(storage.sizes_ok && storage.shader_cache_files == 2 && storage.shader_cache == 15);
    assert(hub_support_clear_shader_cache("."));
    storage = hub_support_storage(".");
    assert(storage.sizes_ok && storage.shader_cache_files == 0 && storage.shader_cache == 0);
    assert(!access("cache/other.dat", F_OK));
    assert(hub_support_clear_cache("."));
    assert(!rmdir("cache") && !symlink("system3/games", "cache"));
    assert(!hub_support_clear_cache(".") && !access("system3/games/data", F_OK));
    assert(!hub_support_export_error("."));
    HubGame game;
    assert(hub_game_init(&game, HUB_SYSTEM3, "Rance"));
    assert(hub_support_record_error(".", &game, "Missing scenario file"));
    assert(hub_support_export_error("."));
    assert(hub_support_record_error(".", &game, "Missing fonts"));
    assert(hub_support_export_error("."));
    FILE *report = fopen(HUB_SUPPORT_REPORT, "rb");
    char data[256] = {0};
    assert(report && fread(data, 1, sizeof(data) - 1, report) && !fclose(report));
    assert(strstr(data, "Nintendo Switch") && strstr(data, "Game: Rance"));
    assert(strstr(data, "Missing fonts") && !strstr(data, "Missing scenario file"));
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(Path(tmp) / "support")], cwd=tmp, check=True)

    def test_controller_profile_inheritance_and_layout(self):
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
                 str(hub / "model.c"), str(hub / "controller_profile.c"),
                 "-x", "c", "-", "-o", str(Path(tmp) / "test")],
                input=r"""
#include "controller_profile.h"
#include <assert.h>

int main(void)
{
    HubGame system3, system4;
    assert(hub_game_init(&system3, HUB_SYSTEM3, "ランス"));
    assert(hub_game_init(&system4, HUB_XSYSTEM4, "ランス"));
    ControllerProfile profile;
    assert(controller_profile_load(".", &system3, &profile) == CP_DEFAULTS);
    assert(!profile.touch_enabled);
    assert(!profile.abxy_xbox_layout);
    assert(controller_profile_layout_button(&profile, CP_A) == CP_A);
    assert(controller_profile_map(&profile, 1u << CP_A) == (1u << CP_A));
    assert(controller_profile_hit(&profile, .9f, .7f) == -1);

    profile.binding[CP_A] = CP_B;
    profile.binding[CP_B] = CP_B;
    profile.binding[CP_Y] = CP_BUTTONS;
    profile.touch_enabled = true;
    profile.abxy_xbox_layout = true;
    assert(controller_profile_save(".", NULL, &profile));
    assert(controller_profile_load(".", &system3, &profile) == CP_GLOBAL);
    assert(profile.abxy_xbox_layout);
    assert(controller_profile_layout_button(&profile, CP_A) == CP_B);
    assert(controller_profile_layout_button(&profile, CP_B) == CP_A);
    assert(controller_profile_layout_button(&profile, CP_X) == CP_Y);
    assert(controller_profile_layout_button(&profile, CP_Y) == CP_X);
    assert(controller_profile_layout_button(&profile, CP_UP) == CP_UP);
    assert(controller_profile_layout_button(&profile, CP_BUTTONS) == CP_BUTTONS);
    assert(controller_profile_map(&profile, (1u << CP_A) | (1u << CP_B) | (1u << CP_Y)) == (1u << CP_B));
    assert(controller_profile_hit(&profile, .9f, .7f) == 4);
    assert(controller_profile_hit(&profile, 1.0f, .7f) == -1);

    assert(controller_profile_move(&profile, 4, profile.touch[5].column, profile.touch[5].row));
    assert(controller_profile_hit(&profile, .9f, .7f) == 5);
    assert(!controller_profile_move(&profile, 4, CP_COLUMNS, 0));
    profile.binding[CP_A] = CP_X;
    assert(controller_profile_save(".", &system3, &profile));
    assert(controller_profile_load(".", &system4, &profile) == CP_GLOBAL);
    assert(profile.binding[CP_A] == CP_B);
    assert(controller_profile_load(".", &system3, &profile) == CP_GAME);
    assert(profile.binding[CP_A] == CP_X && controller_profile_hit(&profile, .9f, .7f) == 5);

    FILE *bad = fopen("controller-profiles/system3/ランス/profile", "wb");
    assert(bad && fputs("alicehub-controller 1\n2\n", bad) >= 0 && !fclose(bad));
    assert(controller_profile_load(".", &system3, &profile) == CP_UNREADABLE);
    assert(profile.binding[CP_A] == CP_B);
    assert(controller_profile_reset(".", &system3));
    assert(controller_profile_load(".", &system3, &profile) == CP_GLOBAL);
    assert(!rename("controller-profile", "controller-profile.bak"));
    assert(controller_profile_load(".", &system3, &profile) == CP_GLOBAL);
    assert(controller_profile_reset(".", NULL));
    assert(controller_profile_load(".", &system3, &profile) == CP_DEFAULTS);
    assert(profile.deadzone_pct == CP_DEADZONE_DEFAULT && profile.sensitivity_pct == CP_SENSITIVITY_DEFAULT);

    /* Deadzone & sensitivity tuning round-trip and validation */
    profile.deadzone_pct = 0;
    profile.sensitivity_pct = 300;
    profile.abxy_xbox_layout = true;
    assert(controller_profile_save(".", NULL, &profile));
    assert(controller_profile_load(".", &system3, &profile) == CP_GLOBAL);
    assert(profile.deadzone_pct == 0 && profile.sensitivity_pct == 300 && profile.abxy_xbox_layout);

    profile.deadzone_pct = 90;
    profile.sensitivity_pct = 25;
    assert(controller_profile_save(".", &system3, &profile));
    assert(controller_profile_load(".", &system3, &profile) == CP_GAME);
    assert(profile.deadzone_pct == 90 && profile.sensitivity_pct == 25);

    /* Out-of-range tuning rejected by save */
    ControllerProfile bad_prof = profile;
    bad_prof.deadzone_pct = 91;
    assert(!controller_profile_save(".", &system3, &bad_prof));
    bad_prof = profile;
    bad_prof.sensitivity_pct = 24;
    assert(!controller_profile_save(".", &system3, &bad_prof));
    bad_prof.sensitivity_pct = 301;
    assert(!controller_profile_save(".", &system3, &bad_prof));

    /* Malformed / out-of-range tuning lines rejected by load */
    const char *base_text =
        "alicehub-controller 1\n0\n"
        "0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15\n"
        "0 2 5\n1 2 7\n2 1 6\n3 3 6\n4 14 6\n5 13 7\n6 13 5\n7 12 6\n";
    const char *bad_tuning[] = {
        "tuning 91 100\n",
        "tuning 20 24\n",
        "tuning 20 301\n",
        "tuning 20 100 extra\n",
        "extra\n",
        "tuning 20 100\nextra\n",
        "abxy-xbox 2\n",
        "abxy-xbox 1 extra\n",
        "abxy-xbox 1\nabxy-xbox 1\n",
    };
    for (size_t i = 0; i < sizeof(bad_tuning) / sizeof(*bad_tuning); ++i) {
        FILE *fp = fopen("controller-profiles/system3/ランス/profile", "wb");
        assert(fp && fputs(base_text, fp) >= 0 && fputs(bad_tuning[i], fp) >= 0 && !fclose(fp));
        assert(controller_profile_load(".", &system3, &profile) == CP_UNREADABLE);
        /* Falls back to global profile values */
        assert(profile.deadzone_pct == 0 && profile.sensitivity_pct == 300);
    }
    /* Legacy profile without tuning line loads defaults (20, 100) */
    FILE *leg = fopen("controller-profiles/system3/ランス/profile", "wb");
    assert(leg && fputs(base_text, leg) >= 0 && !fclose(leg));
    assert(controller_profile_load(".", &system3, &profile) == CP_GAME);
    assert(profile.deadzone_pct == CP_DEADZONE_DEFAULT && profile.sensitivity_pct == CP_SENSITIVITY_DEFAULT);
    assert(!profile.abxy_xbox_layout);
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(Path(tmp) / "test")], cwd=tmp, check=True)

    def test_switch_touch_mouse_hint_enabled_before_sdl_init(self):
        video = (ENGINE / "src/video.c").read_text(encoding="utf-8")
        gfx_init = re.search(r"^int gfx_init\(void\)\s*\r?\n\{.*?^\}", video, re.M | re.S)
        self.assertIsNotNone(gfx_init)
        body = gfx_init.group()
        hint_match = re.search(
            r"#if defined\(ALICEHUB_IOS\) \|\| defined\(__SWITCH__\)\s*"
            r"(?://[^\n]*\r?\n\s*)*"
            r'SDL_SetHint\(SDL_HINT_TOUCH_MOUSE_EVENTS,\s*"1"\);',
            body,
        )
        sdl_init_match = re.search(r"SDL_Init\(flags\)", body)
        self.assertIsNotNone(hint_match, "gfx_init must set SDL_HINT_TOUCH_MOUSE_EVENTS=1 for __SWITCH__")
        self.assertIsNotNone(sdl_init_match)
        self.assertLess(hint_match.start(), sdl_init_match.start())

    def test_controller_runtime_gl_touch_event_filters_virtual_button_motion_and_clicks(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
            (mock / "SDL.h").write_text(
                r"""#pragma once
#include <stdint.h>
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_MOUSE_TOUCHID ((SDL_TouchID)-1)
#define SDL_TOUCH_MOUSEID ((uint32_t)-1)
typedef int32_t SDL_JoystickID;
typedef int64_t SDL_TouchID;
typedef int64_t SDL_FingerID;
typedef struct SDL_Joystick SDL_Joystick;
typedef struct SDL_GameController SDL_GameController;
typedef struct SDL_Window { int w, h; } SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { uint8_t r, g, b, a; } SDL_Color;
typedef int SDL_BlendMode;
enum { SDL_BLENDMODE_BLEND = 1 };
typedef enum {
    SDL_CONTROLLER_BUTTON_A = 0, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
    SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_GUIDE, SDL_CONTROLLER_BUTTON_START,
    SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT
} SDL_GameControllerButton;
typedef enum {
    SDL_CONTROLLER_AXIS_LEFTX = 0, SDL_CONTROLLER_AXIS_LEFTY,
    SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY,
    SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT
} SDL_GameControllerAxis;
enum {
    SDL_APP_WILLENTERBACKGROUND = 1, SDL_APP_DIDENTERBACKGROUND,
    SDL_MULTIGESTURE, SDL_FINGERDOWN, SDL_FINGERMOTION, SDL_FINGERUP,
    SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP, SDL_MOUSEMOTION
};
typedef struct { SDL_TouchID touchId; SDL_FingerID fingerId; float x, y; } SDL_TouchFingerEvent;
typedef struct { SDL_TouchID touchId; } SDL_MultiGestureEvent;
typedef struct { uint32_t which; int x, y; } SDL_MouseButtonEvent;
typedef struct { uint32_t which; int x, y; } SDL_MouseMotionEvent;
typedef struct {
    uint32_t type;
    SDL_TouchFingerEvent tfinger;
    SDL_MultiGestureEvent mgesture;
    SDL_MouseButtonEvent button;
    SDL_MouseMotionEvent motion;
} SDL_Event;
static inline uint8_t SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b) { (void)c; (void)b; return 0; }
static inline int16_t SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a) { (void)c; (void)a; return 0; }
static inline int SDL_GetNumTouchFingers(SDL_TouchID t) { (void)t; return 0; }
static inline void SDL_GetWindowSize(SDL_Window *w, int *pw, int *ph) { *pw = w->w; *ph = w->h; }
static inline void SDL_SetRenderDrawColor(SDL_Renderer *r, uint8_t a, uint8_t b, uint8_t c, uint8_t d) { (void)r;(void)a;(void)b;(void)c;(void)d; }
static inline void SDL_RenderFillRect(SDL_Renderer *r, const SDL_Rect *rc) { (void)r;(void)rc; }
static inline void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h) { (void)r; *w = 1280; *h = 720; }
static inline void SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h) { (void)r; *w = 1280; *h = 720; }
static inline void SDL_GetRenderDrawColor(SDL_Renderer *r, uint8_t *a, uint8_t *b, uint8_t *c, uint8_t *d) { (void)r; *a=*b=*c=*d=0; }
static inline void SDL_GetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode *m) { (void)r; *m = 0; }
static inline void SDL_SetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode m) { (void)r; (void)m; }
""",
                encoding="utf-8",
            )
            (root / "sdmc:/switch/alicehub").mkdir(parents=True)
            exe = root / "test_gl_touch"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(mock), "-I", str(HUB),
                 str(HUB / "model.c"), str(HUB / "controller_profile.c"),
                 str(HUB / "controller_runtime.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "controller_runtime.h"
#include <assert.h>
#include <string.h>

static unsigned glyph_cells[CP_ROWS][CP_COLUMNS];
static void capture_glyph(void *context, const SDL_Rect *rect, SDL_Color color)
{
    (void)context;
    if (color.r != 244 || color.g != 248 || color.b != 255)
        return;
    int col = (rect->x + rect->w / 2) / (1280 / CP_COLUMNS);
    int row = (rect->y + rect->h / 2) / (720 / CP_ROWS);
    assert(col >= 0 && col < CP_COLUMNS && row >= 0 && row < CP_ROWS);
    glyph_cells[row][col]++;
}

int main(void)
{
    ControllerProfile profile;
    controller_profile_defaults(&profile);
    profile.touch_enabled = true;
    assert(controller_profile_save(HUB_ROOT, NULL, &profile));
    switch_controls_load("xsystem4", "xsystem4/games/Rance10");
    assert(switch_controls_touch_enabled());
    switch_controls_draw(1280, 720, capture_glyph, NULL);
    assert(glyph_cells[6][14] == 14 && glyph_cells[7][13] == 16 &&
           glyph_cells[5][13] == 9 && glyph_cells[6][12] == 7);

    SDL_Window win = { .w = 1280, .h = 720 };
    bool redraw = false;

    // Default CP_A is cell (col=14, row=6) -> pixels [1120..1199] x [480..559] on 1280x720.
    // 1. SDL2 sends SDL_MOUSEMOTION(SDL_TOUCH_MOUSEID) BEFORE SDL_MOUSEBUTTONDOWN!
    SDL_Event motion_btn = { .type = SDL_MOUSEMOTION, .motion = { .which = SDL_TOUCH_MOUSEID, .x = 1120, .y = 480 } };
    assert(switch_controls_gl_touch_event(&motion_btn, &win, &redraw));

    SDL_Event down_btn = { .type = SDL_MOUSEBUTTONDOWN, .button = { .which = SDL_TOUCH_MOUSEID, .x = 1120, .y = 480 } };
    assert(switch_controls_gl_touch_event(&down_btn, &win, &redraw));

    SDL_Event fdown_btn = { .type = SDL_FINGERDOWN, .tfinger = { .touchId = 0, .fingerId = 1, .x = 1120.5f / 1280.0f, .y = 480.5f / 720.0f } };
    redraw = false;
    assert(switch_controls_gl_touch_event(&fdown_btn, &win, &redraw));
    assert(redraw);
    assert(switch_controls_buttons(0) & (1u << CP_A));

    // Dragging off the button onto the game area stays suppressed while overlay_mouse is active.
    SDL_Event drag_off = { .type = SDL_MOUSEMOTION, .motion = { .which = SDL_TOUCH_MOUSEID, .x = 640, .y = 360 } };
    assert(switch_controls_gl_touch_event(&drag_off, &win, &redraw));

    // Release clears overlay_mouse and consumes the synthetic mouse up.
    SDL_Event up_btn = { .type = SDL_MOUSEBUTTONUP, .button = { .which = SDL_TOUCH_MOUSEID, .x = 640, .y = 360 } };
    assert(switch_controls_gl_touch_event(&up_btn, &win, &redraw));
    SDL_Event fup_btn = { .type = SDL_FINGERUP, .tfinger = { .touchId = 0, .fingerId = 1, .x = 0.5f, .y = 0.5f } };
    redraw = false;
    assert(switch_controls_gl_touch_event(&fup_btn, &win, &redraw));
    assert(redraw);

    // 2. Game-area touch-mouse motion, press, and release pass straight through to xsystem4.
    SDL_Event motion_game = { .type = SDL_MOUSEMOTION, .motion = { .which = SDL_TOUCH_MOUSEID, .x = 640, .y = 360 } };
    SDL_Event down_game = { .type = SDL_MOUSEBUTTONDOWN, .button = { .which = SDL_TOUCH_MOUSEID, .x = 640, .y = 360 } };
    SDL_Event fdown_game = { .type = SDL_FINGERDOWN, .tfinger = { .touchId = 0, .fingerId = 2, .x = 0.5f, .y = 0.5f } };
    SDL_Event up_game = { .type = SDL_MOUSEBUTTONUP, .button = { .which = SDL_TOUCH_MOUSEID, .x = 640, .y = 360 } };
    SDL_Event fup_game = { .type = SDL_FINGERUP, .tfinger = { .touchId = 0, .fingerId = 2, .x = 0.5f, .y = 0.5f } };
    assert(!switch_controls_gl_touch_event(&motion_game, &win, &redraw));
    assert(!switch_controls_gl_touch_event(&down_game, &win, &redraw));
    assert(!switch_controls_gl_touch_event(&fdown_game, &win, &redraw));
    assert(!switch_controls_gl_touch_event(&up_game, &win, &redraw));
    assert(!switch_controls_gl_touch_event(&fup_game, &win, &redraw));

    // 3. Real mouse events (which != SDL_TOUCH_MOUSEID) are never suppressed.
    SDL_Event real_motion = { .type = SDL_MOUSEMOTION, .motion = { .which = 0, .x = 1150, .y = 520 } };
    assert(!switch_controls_gl_touch_event(&real_motion, &win, &redraw));

    // 4. Docked 1080p cell boundaries (col=14 -> [1680..1799], row=6 -> [720..839]).
    SDL_Window docked = { .w = 1920, .h = 1080 };
    SDL_Event docked_edge = { .type = SDL_MOUSEMOTION, .motion = { .which = SDL_TOUCH_MOUSEID, .x = 1799, .y = 839 } };
    SDL_Event docked_outside = { .type = SDL_MOUSEMOTION, .motion = { .which = SDL_TOUCH_MOUSEID, .x = 1800, .y = 839 } };
    assert(switch_controls_gl_touch_event(&docked_edge, &docked, &redraw));
    assert(!switch_controls_gl_touch_event(&docked_outside, &docked, &redraw));

    // Xbox ABXY layout swaps the label/icons and the action sent by face-button slots.
    profile.abxy_xbox_layout = true;
    assert(controller_profile_save(HUB_ROOT, NULL, &profile));
    switch_controls_load("xsystem4", "xsystem4/games/Rance10");
    memset(glyph_cells, 0, sizeof(glyph_cells));
    switch_controls_draw(1280, 720, capture_glyph, NULL);
    assert(glyph_cells[6][14] == 16 && glyph_cells[7][13] == 14 &&
           glyph_cells[5][13] == 7 && glyph_cells[6][12] == 9);
    SDL_Event swapped_a = { .type = SDL_FINGERDOWN, .tfinger = { .touchId = 0, .fingerId = 4, .x = 1120.5f / 1280.0f, .y = 480.5f / 720.0f } };
    assert(switch_controls_touch(&swapped_a));
    uint32_t swapped = switch_controls_buttons(0);
    assert((swapped & (1u << CP_B)) && !(swapped & (1u << CP_A)));
    SDL_Event swapped_a_up = { .type = SDL_FINGERUP, .tfinger = { .touchId = 0, .fingerId = 4, .x = 0.5f, .y = 0.5f } };
    assert(switch_controls_touch(&swapped_a_up));
    SDL_Event swapped_x = { .type = SDL_FINGERDOWN, .tfinger = { .touchId = 0, .fingerId = 5, .x = 13.5f / CP_COLUMNS, .y = 5.5f / CP_ROWS } };
    assert(switch_controls_touch(&swapped_x));
    swapped = switch_controls_buttons(0);
    assert((swapped & (1u << CP_Y)) && !(swapped & (1u << CP_X)));
    SDL_Event swapped_x_up = { .type = SDL_FINGERUP, .tfinger = { .touchId = 0, .fingerId = 5, .x = 0.5f, .y = 0.5f } };
    assert(switch_controls_touch(&swapped_x_up));
    switch_controls_release_touch();
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)

    def test_model_and_handoff(self):
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
                 str(hub / "model.c"), "-x", "c", "-", "-o", str(Path(tmp) / "test")],
                input=r"""
#include "model.h"
#include <assert.h>
#include <string.h>
#include <sys/stat.h>

static bool parse(const char *text, HubHandoff *handoff)
{
    FILE *file = tmpfile();
    assert(file && fputs(text, file) >= 0);
    rewind(file);
    bool ok = hub_handoff_parse(file, handoff);
    assert(!fclose(file));
    return ok;
}

static void test_library_view(void)
{
    HubGame games[4];
    assert(hub_game_init(&games[0], HUB_XSYSTEM4, "爱丽丝学园"));
    assert(hub_game_init(&games[1], HUB_XSYSTEM35, "King II"));
    assert(hub_game_init(&games[2], HUB_SYSTEM3, "King II"));
    assert(hub_game_init(&games[3], HUB_SYSTEM3, "zeta"));
    assert(hub_game_matches(&games[0], "丽丝"));
    assert(!hub_game_matches(&games[0], "麗絲"));
    assert(hub_game_matches(&games[1], "kInG ii"));
    assert(!hub_game_matches(&games[1], "King III"));
    assert(hub_game_matches(&games[1], ""));

    HubLibrary library = {games, 4};
    hub_library_sort(&library, HUB_SORT_NAME);
    assert(!strcmp(library.games[0].name, "King II"));
    assert(library.games[0].engine == HUB_SYSTEM3 && library.games[1].engine == HUB_XSYSTEM35);
    assert(!strcmp(library.games[2].name, "zeta"));
    hub_library_sort(&library, HUB_SORT_ENGINE);
    assert(!strcmp(library.games[0].instance_id, "local:system3:King II"));
    assert(library.games[1].engine == HUB_SYSTEM3 && !strcmp(library.games[1].name, "zeta"));
    assert(library.games[2].engine == HUB_XSYSTEM35 && library.games[3].engine == HUB_XSYSTEM4);
}

int main(void)
{
    test_library_view();
    const char *dirs[] = {"system3", "system3/games", "system3/games/ランス 1",
                          "xsystem35", "xsystem35/games", "xsystem35/games/ランス 1",
                          "xsystem4", "xsystem4/games", "xsystem4/games/爱丽丝学园",
                          "xsystem4/games/.partial"};
    for (size_t i = 0; i < sizeof(dirs) / sizeof(*dirs); ++i)
        assert(!mkdir(dirs[i], 0700));
    FILE *not_a_game = fopen("xsystem4/games/file", "wb");
    assert(not_a_game && !fclose(not_a_game));
    HubLibrary library = {0};
    assert(hub_library_scan(&library, ".") && library.count == 3);
    assert(strcmp(library.games[0].instance_id, library.games[1].instance_id));
    HubGame a = library.games[0];
    assert(hub_library_scan(&library, ".") && !strcmp(a.game_id, library.games[0].game_id));
    char path[HUB_PATH_SIZE];
    assert(hub_game_save_path(".", &a, path) && strstr(path, "/saves/ランス 1"));
    hub_library_free(&library);

    HubSettings settings;
    assert(hub_settings_load(".", &settings) && settings.sort == HUB_SORT_NAME);
    settings.sort = HUB_SORT_ENGINE;
    assert(hub_settings_save(".", &settings));
    assert(hub_settings_load(".", &settings) && settings.sort == HUB_SORT_ENGINE);
    assert(!rename("settings", "settings.bak"));
    assert(hub_settings_load(".", &settings) && settings.sort == HUB_SORT_ENGINE);
    FILE *future = fopen("settings", "wb");
    assert(future && fputs("alicehub-settings 9\nname\n", future) >= 0 && !fclose(future));
    assert(!hub_settings_load(".", &settings) && settings.sort == HUB_SORT_NAME);

    HubHandoff request = {.game = a}, read = {0};
    assert(hub_handoff_write(".", false, &request));
    assert(hub_handoff_take(".", false, &read) && !strcmp(read.game.instance_id, a.instance_id));
    assert(!hub_handoff_take(".", false, &read));
    strcpy(request.error, "Missing script\nline two");
    assert(!hub_handoff_write(".", false, &request));
    assert(hub_handoff_write(".", true, &request));
    assert(hub_handoff_take(".", true, &read) && !strcmp(read.error, "Missing script line two"));
    assert(!parse("alicehub-handoff 2\nsystem3\nvalid\n\n", &read));
    assert(!parse("alicehub-handoff 1\ninvalid\nvalid\n\n", &read));
    assert(!parse("alicehub-handoff 1\nsystem3\n../bad\n\n", &read));
    assert(!parse("alicehub-handoff 1\nsystem3\nsdmc:/other\n\n", &read));
    assert(!parse("alicehub-handoff 1\nsystem3\nbad\\path\n\n", &read));
    assert(!parse("alicehub-handoff 1\nsystem3\nvalid\n", &read));
    assert(!parse("alicehub-handoff 1\nsystem3\nvalid\n\ntrailing", &read));
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(Path(tmp) / "test")], cwd=tmp, check=True)

    def test_system4_engine_resolves_nested_launcher_paths_on_switch(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            game = root / "sdmc:/switch/Game"
            data = game / "Data"
            data.mkdir(parents=True)
            (data / "Patch.ain").touch()
            (data / "Font.ttf").touch()
            exe = root / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-D__SWITCH__", "-ffunction-sections", "-fdata-sections",
                 "-I", str(ENGINE / "include"), "-I", str(SYS4 / "include"),
                 str(ENGINE / "src/util.c"),
                 *(str(SYS4 / "src" / name) for name in ("file.c", "system.c", "utfsjis.c")),
                 "-Wl,--gc-sections", "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "system4/file.h"
#include "xsystem4.h"

struct config config = {.game_dir = "sdmc:/switch/Game"};

int main(void)
{
    assert(!file_exists("sdmc:/switch/Game/./dAtA/PATCH.AIN"));
    assert(file_exists("sdmc:/switch/Game/Data/Patch.ain"));

    char *code = gamedir_path(".\\dAtA\\PATCH.AIN");
    assert(!strcmp(code, "sdmc:/switch/Game/Data/Patch.ain") && file_exists(code));
    free(code);
    char *font = gamedir_path_icase("sdmc:/SWITCH/Game/data/font.ttf");
    assert(font && !strcmp(font, "sdmc:/switch/Game/Data/Font.ttf"));
    free(font);
    assert(!gamedir_path_icase("Missing\\PATCH.AIN"));
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)

    def test_system4_boot_entries(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(HUB),
                 str(HUB / "model.c"), "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "model.h"
#include <assert.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *content)
{
    FILE *out = fopen(path, "wb");
    assert(out && fputs(content, out) >= 0 && !fclose(out));
}

int main(void)
{
    assert(!mkdir("xsystem4", 0700));
    assert(!mkdir("xsystem4/games", 0700));
    assert(!chdir("xsystem4/games"));
    assert(!mkdir("Game", 0700));
    assert(!mkdir("Other", 0700));
    assert(!mkdir("Game/Data", 0700));
    put("Game/System40.ini", "CodeName = \"Original.ain\"\n");
    put("Game/Original.ain", "");
    put("Game/AliceStart.CHS", "CodeName = \"OYA.CHS\"\n");
    put("Game/Oya.chs", "");
    put("Game/ChineseLauncher.ini", "\xef\xbb\xbf\tCodeName = \".\\dAtA\\PATCH.AIN\"\n");
    put("Game/Data/Patch.ain", "");
    put("Game/Encoded.ini", "CodeName = \"\xd6\xd0\xce\xc4.ain\"\n");
    put("Game/中文.ain", "");
    put("Game/Unconfigured.chs", "");
    put("Game/Missing.ini", "CodeName = \"missing.ain\"\n");
    put("Outside.ain", "");
    put("Game/Outside.ini", "CodeName = \"../Outside.ain\"\n");
    assert(!symlink("..", "Game/Alias"));
    put("Game/Alias.ini", "CodeName = \"Alias/Outside.ain\"\n");
    put("Game/ChineseLauncher.exe", "");
    put("Game/system39.ini", "CodeName = \"Original.ain\"\n");
    put("Game/system39.ain", "");

    HubBootEntries entries;
    assert(hub_system4_boot_entries("Game", &entries) && entries.count == 4);
    assert(!strcmp(entries.names[0], "AliceStart.CHS"));
    assert(!strcmp(entries.names[1], "ChineseLauncher.ini"));
    assert(!strcmp(entries.names[2], "Encoded.ini"));
    assert(!strcmp(entries.names[3], "System40.ini"));
    hub_boot_entries_free(&entries);

    bool dsr;
    char target[HUB_PATH_SIZE], entry[HUB_NAME_SIZE];
    assert(hub_system4_resolve("Game", target, &dsr) && !dsr && !strcmp(target, "Game"));
    assert(hub_game_boot_set("Game", "AliceStart.CHS"));
    assert(hub_game_boot_get("Game", entry) && !strcmp(entry, "AliceStart.CHS"));
    assert(!hub_game_boot_get("Other", entry));
    assert(hub_system4_resolve("Game", target, &dsr) && !dsr && !strcmp(target, "Game/AliceStart.CHS"));
    assert(!unlink("Game/AliceStart.CHS"));
    assert(hub_system4_resolve("Game", target, &dsr) && !strcmp(target, "Game"));
    assert(hub_game_boot_set("Game", "ChineseLauncher.ini"));
    assert(hub_system4_resolve("Game", target, &dsr) && !strcmp(target, "Game/ChineseLauncher.ini"));
    assert(!hub_game_boot_set("Game", "../Outside.ain"));
    assert(hub_game_boot_set("Game", ""));
    assert(hub_system4_resolve("Game", target, &dsr) && !strcmp(target, "Game"));
    assert(!unlink("Game/System40.ini"));
    assert(hub_system4_resolve("Game", target, &dsr) && !strcmp(target, "Game/ChineseLauncher.ini"));

    put("Other/Original.ain", "");
    assert(hub_system4_boot_entries("Other", &entries) && !entries.count);
    assert(hub_system4_resolve("Other", target, &dsr) && !strcmp(target, "Other/Original.ain"));
    put("Other/CHS.TBL", "");
    put("Other/Alternative.chs", "");
    assert(hub_system4_boot_entries("Other", &entries) && entries.count == 2);
    assert(!strcmp(entries.names[0], "Alternative.chs"));
    hub_boot_entries_free(&entries);

    assert(!mkdir("Standard", 0700));
    put("Standard/System40.ini", "CodeName = \"Missing.ain\"\n");
    put("Standard/AliceStart2.ini", "CodeName = \"Missing.ain\"\nCodeName = \"Present.ain\"\n");
    put("Standard/AliceStart.ini", "CodeName = \"Present.ain\"\nCodeName = \"Missing.ain\"\n");
    put("Standard/Present.ain", "");
    assert(!hub_system4_configured_script("Standard", "AliceStart.ini", target));
    assert(hub_system4_configured_script("Standard", "AliceStart2.ini", target));
    assert(hub_system4_boot_entries("Standard", &entries) && entries.count == 1);
    assert(!strcmp(entries.names[0], "AliceStart2.ini"));
    hub_boot_entries_free(&entries);
    assert(hub_game_boot_set("Standard", "AliceStart2.ini"));
    assert(hub_system4_resolve("Standard", target, &dsr) && !strcmp(target, "Standard/AliceStart2.ini"));

    char long_dir[HUB_PATH_SIZE] = "Other";
    const char *component = "/01234567890123456789012345678901234567890123456789";
    while (strlen(long_dir) + strlen(component) < HUB_PATH_SIZE - 10) {
        strcat(long_dir, component);
        assert(!mkdir(long_dir, 0700));
    }
    char long_script[2 * HUB_PATH_SIZE];
    assert(snprintf(long_script, sizeof(long_script), "%s/%080d.ain", long_dir, 0) >= HUB_PATH_SIZE);
    put(long_script, "");
    assert(!hub_system4_resolve(long_dir, target, &dsr) && !*target);
    return 0;
}
""",
                text=True, check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

    def test_instance_copy_and_delete(self):
        hub = Path(__file__).resolve().parents[3] / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "xsystem4/games/Rance10"
            nested = source / "patches"
            nested.mkdir(parents=True)
            (nested / "data.bin").write_bytes(b"\0AliceHub\xff")
            original_saves = root / "xsystem4/saves/Rance10"
            original_saves.mkdir(parents=True)
            (original_saves / "slot.rsm").write_text("original")
            retained = original_saves.with_name("Rance10-1")
            retained.mkdir()
            (retained / "slot.rsm").write_text("retained")
            sibling = root / "system3/games/Rance10-2"
            sibling.mkdir(parents=True)
            (sibling / "data.bin").write_text("different engine")
            (source / "external").symlink_to(sibling, target_is_directory=True)
            stale = root / "xsystem4/.hub-copy-1"
            stale.mkdir()
            (stale / "partial.bin").write_text("interrupted copy")
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(hub),
                 str(hub / "model.c"), str(hub / "instances.c"), str(hub / "fs_util.c"),
                 "-Wl,--wrap=rename",
                 "-x", "c", "-", "-o", str(root / "test")],
                input=r"""
#include "instances.h"
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

static unsigned poll_count;
static bool force_fallback;
static unsigned rejected_renames;

int __real_rename(const char *source, const char *destination);

int __wrap_rename(const char *source, const char *destination)
{
    if (!force_fallback)
        return __real_rename(source, destination);
    ++rejected_renames;
    errno = ENOSYS;
    return -1;
}

static bool cancel_in_progress(void)
{
    return ++poll_count == 3;
}

int main(void)
{
    HubGame game, clone, other;
    char suggestion[HUB_NAME_SIZE], path[HUB_PATH_SIZE];
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Rance10"));
    assert(hub_game_init(&clone, HUB_XSYSTEM4, "Rance10-2"));
    assert(hub_game_init(&other, HUB_SYSTEM3, "Rance10-2"));
    const char *source = "xsystem4/games/Rance10";
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_DEFAULT);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_NEAREST));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_NEAREST);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_FSR));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_FSR);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_CAS));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_CAS);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_LANCZOS));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_LANCZOS);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_CATMULL_ROM));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_CATMULL_ROM);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_XBRZ));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_XBRZ);
    assert(hub_game_upscaler_set(source, HUB_UPSCALER_SHARP_BILINEAR));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_SHARP_BILINEAR);
    HubUpscalingConfig custom_up = {HUB_UPSCALER_ANIME4K, 130, 50, 25, 15, false, 20, 110, 110};
    assert(hub_game_upscaler_config_set(source, &custom_up));
    HubUpscalingConfig loaded_up = hub_game_upscaler_config_get(source);
    assert(loaded_up.mode == HUB_UPSCALER_ANIME4K && loaded_up.strength == 130 &&
           loaded_up.deblur == 50 && loaded_up.edge_threshold == 25 &&
           loaded_up.softness == 15 && !loaded_up.anti_ring &&
           loaded_up.vibrance == 20 && loaded_up.gamma_pct == 110 &&
           loaded_up.min_scale_pct == 110);
    HubUpscalingConfig custom_fsr = {HUB_UPSCALER_FSR, 115, 70, 30, 10, false, -15, 90, 105};
    assert(hub_game_upscaler_config_set(source, &custom_fsr));
    HubUpscalingConfig loaded_fsr = hub_game_upscaler_config_get(source);
    assert(loaded_fsr.mode == HUB_UPSCALER_FSR && loaded_fsr.strength == 115 &&
           loaded_fsr.deblur == 0 && loaded_fsr.edge_threshold == 30 &&
           loaded_fsr.softness == 10 && !loaded_fsr.anti_ring &&
           loaded_fsr.vibrance == -15 && loaded_fsr.gamma_pct == 90 &&
           loaded_fsr.min_scale_pct == 105);
    assert(hub_game_upscaler_config_set(source, &custom_up));
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_ANIME4K);
    assert(!hub_game_upscaler_set(source, HUB_UPSCALER_COUNT));
    const char *other_engine = "system3/games/Rance10-2";
    assert(hub_game_upscaler_get(other_engine) == HUB_UPSCALER_DEFAULT);
    assert(hub_game_upscaler_set(other_engine, HUB_UPSCALER_NEAREST));
    assert(hub_instance_suggest(".", &game, suggestion) && !strcmp(suggestion, clone.name));
    assert(hub_instance_copy(".", &game, "../escape", NULL) == HUB_INSTANCE_INVALID_NAME);
    assert(hub_instance_copy(".", &game, "wrong?", NULL) == HUB_INSTANCE_INVALID_NAME);
    assert(hub_instance_copy(".", &game, "rance10", NULL) == HUB_INSTANCE_NAME_TAKEN);
    assert(hub_instance_copy(".", &game, "rance10-1", NULL) == HUB_INSTANCE_NAME_TAKEN);
    assert(hub_instance_copy(".", &game, clone.name, NULL) == HUB_INSTANCE_COPY_FAILED);
    assert(hub_game_path(".", &clone, path) && access(path, F_OK));
    assert(!unlink("xsystem4/games/Rance10/external"));

    assert(hub_instance_copy(".", &game, clone.name, cancel_in_progress) == HUB_INSTANCE_COPY_FAILED);
    assert(poll_count >= 3 && access(path, F_OK));
    force_fallback = true;
    assert(hub_instance_copy(".", &game, clone.name, NULL) == HUB_INSTANCE_OK);
    assert(rejected_renames == 1);
    force_fallback = false;
    assert(!access(path, F_OK));
    assert(hub_game_upscaler_get(path) == HUB_UPSCALER_DEFAULT);
    assert(hub_game_upscaler_set(path, HUB_UPSCALER_LANCZOS));
    assert(hub_game_upscaler_get(path) == HUB_UPSCALER_LANCZOS);
    assert(hub_game_upscaler_get(source) == HUB_UPSCALER_ANIME4K);
    assert(hub_game_upscaler_get(other_engine) == HUB_UPSCALER_NEAREST);
    assert(hub_game_upscaler_set(path, HUB_UPSCALER_DEFAULT));
    assert(hub_game_upscaler_get(path) == HUB_UPSCALER_DEFAULT);
    FILE *copied = fopen("xsystem4/games/Rance10-2/patches/data.bin", "rb");
    unsigned char data[10];
    assert(copied && fread(data, 1, sizeof(data), copied) == sizeof(data));
    assert(data[0] == 0 && !memcmp(data + 1, "AliceHub", 8) && data[9] == 255 && !fclose(copied));
    assert(hub_game_save_path(".", &clone, path) && !access(path, F_OK));
    assert(access("xsystem4/saves/Rance10-2/slot.rsm", F_OK));
    assert(hub_instance_copy(".", &game, "Rance10-3", NULL) == HUB_INSTANCE_OK);

    HubLibrary library = {0};
    assert(hub_library_scan(&library, ".") && library.count == 4);
    assert(strcmp(clone.instance_id, game.instance_id));
    assert(strcmp(clone.instance_id, other.instance_id));
    hub_library_free(&library);

    FILE *save = fopen("xsystem4/saves/Rance10-2/slot.rsm", "wb");
    assert(save && fputs("copy save", save) >= 0 && !fclose(save));
    assert(!symlink("../../../system3/games/Rance10-2", "xsystem4/games/Rance10-2/external"));
    assert(hub_instance_delete(".", &clone, false) == HUB_INSTANCE_OK);
    assert(!access("xsystem4/saves/Rance10-2/slot.rsm", F_OK));
    assert(access("xsystem4/games/Rance10-2", F_OK));
    assert(hub_library_scan(&library, ".") && library.count == 3);
    hub_library_free(&library);
    assert(!access("system3/games/Rance10-2/data.bin", F_OK));
    assert(!access("xsystem4/games/Rance10-3/patches/data.bin", F_OK));
    assert(hub_instance_delete(".", &game, true) == HUB_INSTANCE_OK);
    assert(access("xsystem4/games/Rance10", F_OK));
    assert(access("xsystem4/saves/Rance10", F_OK));
    assert(!access("xsystem4/saves/Rance10-1/slot.rsm", F_OK));
    assert(!access("xsystem4/saves/Rance10-2/slot.rsm", F_OK));
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(root / "test")], cwd=root, check=True)
            self.assertEqual(list((root / "xsystem4").glob(".hub-copy-*")), [stale])
            self.assertEqual((stale / "partial.bin").read_text(), "interrupted copy")

    def test_save_transfers_and_pc_codec(self):
        repo = Path(__file__).resolve().parents[3]
        hub = repo / "cmake/switch/hub"
        engine = repo / "xsystem4"
        libsys4 = engine / "subprojects/libsys4"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "test"
            (root / "switch.h").write_text(
                "int fsdevCommitDevice(const char *device);\n"
                "int fsdevDeleteDirectoryRecursively(const char *path);\n"
                "#define R_FAILED(result) ((result) != 0)\n"
            )
            fs_util = root / "fs_util.o"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-D__SWITCH__", "-I", str(root),
                 "-c", str(hub / "fs_util.c"), "-o", str(fs_util)], check=True,
            )
            subprocess.run(
                ["cc", "-std=gnu11", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                 "-Datomic_save_open=hub_codec_atomic_save_open",
                 "-Datomic_save_commit=hub_codec_atomic_save_commit",
                 "-Datomic_save_abort=hub_codec_atomic_save_abort",
                 "-Wl,--wrap=rename,--wrap=mkdir,--wrap=fopen",
                 "-I", str(hub), "-I", str(engine / "include"), "-I", str(libsys4 / "include"),
                 *(str(hub / name) for name in ("model.c", "save_store.c", "save_codec.c")),
                 str(fs_util),
                 str(engine / "src/savedata.c"),
                 *(str(libsys4 / "src" / name) for name in (
                     "ain.c", "buffer.c", "file.c", "hashtable.c", "instructions.c",
                     "mt19937int.c", "savefile.c", "string.c", "system.c", "utfsjis.c", "zlib.c",
                 )),
                 "-x", "c", "-", "-lz", "-o", str(exe)],
                input=r"""
#include "save_store.h"
#include "fs_util.h"
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define BASE "save-manager/xsystem4/ランス"
#define LIVE "xsystem4/saves/ランス"

static bool deny_directory_renames, fail_live_mkdir, crash_live_copy;
static bool crash_snapshot_commit;

int fsdevCommitDevice(const char *device)
{
    assert(!strcmp(device, "sdmc"));
    if (crash_snapshot_commit) {
        assert(access("commit-test/.save-stage-0000/publishing", F_OK));
        assert(!unlink("commit-test/.save-stage-0000/previous/slot2"));
        _exit(43);
    }
    return 0;
}

int fsdevDeleteDirectoryRecursively(const char *path)
{
    (void)path;
    return -1;
}

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    FILE *file = __real_fopen(path, mode);
    if (crash_live_copy && !strcmp(path, "./" LIVE "/main.asd") && !strcmp(mode, "wbx")) {
        assert(file && fputs("partial copy", file) >= 0 && !fclose(file));
        _exit(42);
    }
    return file;
}

int __real_rename(const char *source, const char *destination);
int __wrap_rename(const char *source, const char *destination)
{
    struct stat st;
    if (deny_directory_renames && !stat(source, &st) && S_ISDIR(st.st_mode)) {
        errno = EIO;
        return -1;
    }
    return __real_rename(source, destination);
}

int __real_mkdir(const char *path, mode_t mode);
int __wrap_mkdir(const char *path, mode_t mode)
{
    if (fail_live_mkdir && !strcmp(path, "./" LIVE)) {
        fail_live_mkdir = false;
        errno = ENOSPC;
        return -1;
    }
    return __real_mkdir(path, mode);
}

static void put(const char *path, const char *content)
{
    FILE *out = fopen(path, "wb");
    assert(out && fputs(content, out) >= 0 && !fclose(out));
}

static void expect(const char *path, const char *content)
{
    FILE *in = fopen(path, "rb");
    assert(in);
    char bytes[64];
    size_t n = fread(bytes, 1, sizeof(bytes), in);
    assert(n == strlen(content) && !memcmp(bytes, content, n) && !fclose(in));
}

int main(void)
{
    assert(!mkdir("commit-test", 0700) && !mkdir("commit-test/live", 0700));
    assert(!mkdir("commit-test/.save-stage-0000", 0700));
    assert(!mkdir("commit-test/.save-stage-0000/next", 0700));
    put("commit-test/live/slot1", "intact 1");
    put("commit-test/live/slot2", "intact 2");
    pid_t interrupted = fork();
    assert(interrupted >= 0);
    if (!interrupted) {
        bool pending;
        crash_snapshot_commit = true;
        hub_save_publish("commit-test/.save-stage-0000", "commit-test/live", true, &pending);
        _exit(99);
    }
    int commit_status;
    assert(waitpid(interrupted, &commit_status, 0) == interrupted && WIFEXITED(commit_status) &&
           WEXITSTATUS(commit_status) == 43);
    assert(hub_save_recover("commit-test/live"));
    expect("commit-test/live/slot1", "intact 1");
    expect("commit-test/live/slot2", "intact 2");
    assert(!unlink("commit-test/.save-stage-0000/intent"));
    assert(!unlink("commit-test/.save-stage-0000/previous/slot1"));
    assert(!rmdir("commit-test/.save-stage-0000/previous"));
    assert(!rmdir("commit-test/.save-stage-0000/next"));
    assert(!rmdir("commit-test/.save-stage-0000"));

    HubGame game;
    HubSaveResult result;
    atomic_bool cancelled = false;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "ランス"));
    assert(hub_save_run(".", &game, HUB_SAVE_PREPARE, &cancelled, &result));
    assert(!mkdir(BASE "/Backups", 0700));
    assert(!mkdir(BASE "/Backups/.save-stage-0000", 0700));
    put(BASE "/Backups/.save-stage-0000/previous", "interrupted stage");
    assert(!mkdir(BASE "/Import/SaveData", 0700));
    put(BASE "/Import/SaveData/main.asd", "initial");
    put(BASE "/Import/SaveData/.hidden", "not imported");
    assert(hub_save_run(".", &game, HUB_SAVE_IMPORT, &cancelled, &result) && result.copied == 1);
    expect(LIVE "/main.asd", "initial");
    assert(access(LIVE "/.hidden", F_OK));

    deny_directory_renames = true;
    put(LIVE "/.internal", "hidden data");
    assert(hub_save_run(".", &game, HUB_SAVE_BACKUP, &cancelled, &result) && result.copied == 2);
    expect(BASE "/Backups/.save-stage-0000/previous", "interrupted stage");
    assert(!unlink(BASE "/Backups/.save-stage-0000/previous"));
    assert(!rmdir(BASE "/Backups/.save-stage-0000"));
    assert(!mkdir(BASE "/Backups/.save-stage-0001", 0700));
    put(BASE "/Backups/.save-stage-0001/publishing", "0SaveData-99990101-000000-0000");
    assert(!mkdir(BASE "/Backups/SaveData-99990101-000000-0000", 0700));
    put(BASE "/Backups/SaveData-99990101-000000-0000/main.asd", "partial backup");
    assert(hub_save_run(".", &game, HUB_SAVE_RESTORE, &cancelled, &result));
    expect(LIVE "/main.asd", "initial");
    assert(access(BASE "/Backups/SaveData-99990101-000000-0000", F_OK));
    put(BASE "/Import/SaveData/main.asd", "changed");
    put(BASE "/Import/SaveData/extra.asd", "extra");
    pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        crash_live_copy = true;
        hub_save_run(".", &game, HUB_SAVE_IMPORT, &cancelled, &result);
        _exit(99);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 42);
    expect(LIVE "/main.asd", "partial copy");
    assert(hub_save_recover("./" LIVE));
    expect(LIVE "/main.asd", "initial");
    expect(LIVE "/.internal", "hidden data");
    assert(access(LIVE "/extra.asd", F_OK));
    assert(hub_save_run(".", &game, HUB_SAVE_IMPORT, &cancelled, &result) && result.copied == 2);
    expect(LIVE "/main.asd", "changed");
    assert(hub_save_run(".", &game, HUB_SAVE_RESTORE, &cancelled, &result) && result.copied == 2);
    expect(LIVE "/main.asd", "initial");
    expect(LIVE "/.internal", "hidden data");
    assert(access(LIVE "/extra.asd", F_OK));

    put(LIVE "/main.asd", "keep on rollback");
    fail_live_mkdir = true;
    assert(!hub_save_run(".", &game, HUB_SAVE_RESTORE, &cancelled, &result));
    assert(!fail_live_mkdir);
    expect(LIVE "/main.asd", "keep on rollback");
    expect(LIVE "/.internal", "hidden data");
    assert(access(LIVE "/extra.asd", F_OK));
    put(LIVE "/main.asd", "initial");

    put(BASE "/Sync/main.asd", "external");
    put(BASE "/Sync/external.asd", "added");
    put(LIVE "/local.asd", "local");
    assert(hub_save_run(".", &game, HUB_SAVE_SYNC, &cancelled, &result));
    assert(result.copied == 2 && result.conflicts == 1);
    expect(LIVE "/external.asd", "added");
    expect(LIVE "/main.asd", "initial");
    expect(BASE "/Sync/main.asd", "external");
    expect(BASE "/Sync/local.asd", "local");
    assert(hub_save_run(".", &game, HUB_SAVE_PULL, &cancelled, &result));
    expect(LIVE "/main.asd", "external");
    put(LIVE "/main.asd", "local edit");
    assert(hub_save_run(".", &game, HUB_SAVE_PUSH, &cancelled, &result));
    expect(BASE "/Sync/main.asd", "local edit");

    put(LIVE "/ignored.bak", "backup");
    assert(!rename("fixture.asd", LIVE "/struct.asd"));
    assert(hub_save_run(".", &game, HUB_SAVE_EXPORT, &cancelled, &result));
    expect(BASE "/SaveData/ignored.bak", "backup");
    assert(hub_save_run(".", &game, HUB_SAVE_EXPORT_PC, &cancelled, &result));
    assert(result.converted == 1);
    expect(BASE "/PC_SaveData/main.asd", "local edit");
    assert(access(BASE "/PC_SaveData/ignored.bak", F_OK));

    put(LIVE "/main.asd", "not exported");
    assert(!rename("broken.asd", LIVE "/broken.asd"));
    assert(!hub_save_run(".", &game, HUB_SAVE_EXPORT_PC, &cancelled, &result));
    assert(strstr(result.error, "Could not convert broken.asd"));
    expect(BASE "/PC_SaveData/main.asd", "local edit");
    assert(!symlink("main.asd", BASE "/Import/SaveData/link.asd"));
    assert(!hub_save_run(".", &game, HUB_SAVE_IMPORT, &cancelled, &result));
    expect(LIVE "/main.asd", "not exported");
    atomic_store(&cancelled, true);
    assert(!hub_save_run(".", &game, HUB_SAVE_RESTORE, &cancelled, &result));
    assert(!strcmp(result.error, "Cancelled."));
    expect(LIVE "/main.asd", "not exported");
    atomic_store(&cancelled, false);

    char component[181], nested[600] = LIVE, exported[700];
    memset(component, 's', sizeof(component) - 1);
    component[sizeof(component) - 1] = 0;
    for (int i = 0; i < 3; ++i) {
        strcat(nested, "/");
        strcat(nested, component);
        assert(!mkdir(nested, 0700));
    }
    strcat(nested, "/deep.asd");
    put(nested, "long path");
    assert(hub_save_run(".", &game, HUB_SAVE_EXPORT, &cancelled, &result));
    snprintf(exported, sizeof(exported), BASE "/SaveData%s", nested + strlen(LIVE));
    expect(exported, "long path");
}
""",
                text=True,
                check=True,
            )
            magic = b"X4SS\x01\0\0\0"
            comment = b"Save comment"
            raw = (struct.pack("<III", 1, 1, 1) + b"\x01\x04\0\0\0Hero" +
                   b"\x01\0\0\0\x02\0\0\0HP\x01" + struct.pack("<I", 42))
            compressed = zlib.compress(raw)
            (root / "fixture.asd").write_bytes(
                magic + struct.pack("<I", len(comment)) + comment +
                struct.pack("<II", len(raw), len(compressed)) + compressed
            )
            (root / "broken.asd").write_bytes(magic)
            subprocess.run([str(exe)], cwd=root, check=True)
            export_dir = root / "save-manager/xsystem4/ランス"
            pc = (export_dir / "PC_SaveData/struct.asd").read_bytes()
            self.assertEqual(pc[:4], b"GD\x01\x01")
            unpacked = zlib.decompress(pc[8:])
            self.assertEqual(len(unpacked), struct.unpack("<I", pc[4:8])[0])
            self.assertTrue(unpacked.startswith(b"serialize_struct\0"))
            self.assertTrue(unpacked.endswith(comment))
            self.assertIn(b"Hero\0", unpacked)
            self.assertEqual((export_dir / "SaveData/struct.asd").read_bytes()[:8], magic)
            self.assertFalse(any(root.rglob(".save-stage-*")))

    def test_daisengoku_save_dir_isolation(self):
        repo = Path(__file__).resolve().parents[3]
        hub = repo / "cmake/switch/hub"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "test"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(hub), str(hub / "model.c"), str(hub / "instances.c"), str(hub / "fs_util.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "instances.h"
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *content)
{
    FILE *out = fopen(path, "wb");
    assert(out && fputs(content, out) >= 0 && !fclose(out));
}

static void expect(const char *path, const char *expected)
{
    char buf[128] = {0};
    FILE *in = fopen(path, "rb");
    assert(in);
    size_t n = fread(buf, 1, sizeof(buf) - 1, in);
    fclose(in);
    buf[n] = 0;
    assert(!strcmp(buf, expected));
}

int main(void)
{
    assert(!mkdir("xsystem4", 0700));
    assert(!mkdir("xsystem4/games", 0700));
    assert(!mkdir("xsystem4/games/SengokuRance", 0700));
    assert(!mkdir("xsystem4/saves", 0700));

    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "SengokuRance"));

    put("xsystem4/games/SengokuRance/System40.ini",
        "GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n");
    assert(!hub_game_uses_daisengoku_save_folder("xsystem4/games/SengokuRance"));
    char vanilla_save[HUB_PATH_SIZE];
    assert(hub_game_save_path(".", &game, vanilla_save));
    assert(!strcmp(vanilla_save, "./xsystem4/saves/SengokuRance"));
    assert(!mkdir(vanilla_save, 0700));
    put("./xsystem4/saves/SengokuRance/Save001.asd", "vanilla-save");

    put("xsystem4/games/SengokuRance/System40.ini",
        "GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n");
    assert(hub_game_uses_daisengoku_save_folder("xsystem4/games/SengokuRance"));
    char dsr_save[HUB_PATH_SIZE];
    assert(hub_game_save_path(".", &game, dsr_save));
    assert(!strcmp(dsr_save, "./xsystem4/saves/SengokuRance__SaveDataDSR"));
    assert(!mkdir(dsr_save, 0700));
    put("./xsystem4/saves/SengokuRance__SaveDataDSR/Save001.asd", "dsr-save");
    expect("./xsystem4/saves/SengokuRance/Save001.asd", "vanilla-save");

    // Retained DaiSengoku saves under a name block creating a fresh copy with that same name
    assert(!mkdir("./xsystem4/saves/Challenge__SaveDataDSR", 0700));
    put("./xsystem4/saves/Challenge__SaveDataDSR/Save001.asd", "retained-dsr");
    assert(hub_instance_copy(".", &game, "Challenge", NULL) == HUB_INSTANCE_NAME_TAKEN);
    assert(hub_instance_copy(".", &game, "FreshDSR", NULL) == HUB_INSTANCE_OK);
    struct stat st;
    assert(!stat("./xsystem4/saves/FreshDSR__SaveDataDSR", &st) && S_ISDIR(st.st_mode));
    expect("./xsystem4/saves/Challenge__SaveDataDSR/Save001.asd", "retained-dsr");

    const char *dir = "xsystem4/games/SengokuRance";
    put("xsystem4/games/SengokuRance/DaiSengoku.ain", "");
    put("xsystem4/games/SengokuRance/AliceCN.ain", "");
    put("xsystem4/games/SengokuRance/Unrecognized.ain", "");
    HubBootEntries entries;
    assert(hub_system4_boot_entries(dir, &entries) && entries.count == 2);
    assert(!strcmp(entries.names[0], "System40.ini") && !strcmp(entries.names[1], "AliceCN.ain"));
    hub_boot_entries_free(&entries);
    char target[HUB_PATH_SIZE], entry[HUB_NAME_SIZE], selected_save[HUB_PATH_SIZE];
    bool selected_dsr;
    assert(hub_game_boot_set(dir, "System40.ini"));
    assert(hub_system4_resolve(dir, target, &selected_dsr) && selected_dsr);
    assert(!strcmp(target, "xsystem4/games/SengokuRance/System40.ini"));
    assert(hub_game_boot_set(dir, "AliceCN.ain"));
    assert(hub_game_save_path(".", &game, selected_save) && !strcmp(selected_save, vanilla_save));
    assert(hub_system4_resolve(dir, target, &selected_dsr) && !selected_dsr);
    assert(!strcmp(target, "xsystem4/games/SengokuRance/AliceCN.ain"));
    assert(hub_instance_copy(".", &game, "Independent", NULL) == HUB_INSTANCE_OK);
    assert(!hub_game_boot_get("xsystem4/games/Independent", entry));
    assert(hub_game_boot_set(dir, "Unrecognized.ain"));
    assert(hub_game_save_path(".", &game, selected_save) && !strcmp(selected_save, dsr_save));

    put("xsystem4/games/SengokuRance/System40.ini",
        "GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n");
    char restored_save[HUB_PATH_SIZE];
    assert(hub_game_save_path(".", &game, restored_save));
    assert(!strcmp(restored_save, vanilla_save));
    expect("./xsystem4/saves/SengokuRance/Save001.asd", "vanilla-save");
    expect("./xsystem4/saves/SengokuRance__SaveDataDSR/Save001.asd", "dsr-save");

    put("xsystem4/games/SengokuRance/Mod.ini",
        "CodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\nSaveFolder = \"../ModSaveData\"\n");
    put("xsystem4/games/SengokuRance/OtherMod.ini",
        "CodeName = \"AliceCN.ain\"\nSaveFolder = \"OtherModSaveData\"\n");
    put("xsystem4/games/SengokuRance/DSR.ini",
        "CodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n");
    assert(hub_game_boot_set(dir, "Mod.ini"));
    char mod_save[HUB_PATH_SIZE], manager[HUB_PATH_SIZE], key[HUB_PATH_SIZE];
    assert(hub_game_save_path(".", &game, mod_save));
    assert(strstr(mod_save, "/saves/.launch-entries/SengokuRance/") && !strstr(mod_save, "../"));
    assert(hub_system4_resolve(dir, target, &selected_dsr));
    assert(hub_system4_save_key(game.name, dir, target, key));
    assert(!strcmp(mod_save + strlen("./xsystem4/saves/"), key));
    assert(hub_game_save_manager_path(".", &game, manager));
    assert(!strcmp(manager + strlen("./save-manager/xsystem4/"), key));
    assert(!mkdir("./xsystem4/saves/.launch-entries", 0700));
    assert(!mkdir("./xsystem4/saves/.launch-entries/SengokuRance", 0700));
    assert(!mkdir(mod_save, 0700));
    assert(hub_game_boot_set(dir, "OtherMod.ini"));
    assert(hub_game_save_path(".", &game, selected_save) && strcmp(selected_save, mod_save));
    assert(!mkdir(selected_save, 0700));
    assert(!unlink("xsystem4/games/SengokuRance/Mod.ini"));

    assert(!mkdir("xsystem4/games/Independent__SaveDataDSR", 0700));
    HubGame independent;
    assert(hub_game_init(&independent, HUB_XSYSTEM4, "Independent"));
    assert(hub_instance_delete(".", &independent, true) == HUB_INSTANCE_OK);
    assert(!access("xsystem4/saves/Independent__SaveDataDSR", F_OK));
    assert(hub_instance_delete(".", &game, true) == HUB_INSTANCE_OK);
    assert(access(vanilla_save, F_OK) && access(dsr_save, F_OK));
    assert(access(mod_save, F_OK) && access(selected_save, F_OK));
    assert(!access("xsystem4/saves/Challenge__SaveDataDSR/Save001.asd", F_OK));
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)


class SwitchModsCatalogParityTest(unittest.TestCase):
    def test_uncensored_catalog_parity_and_spinoff_exclusions(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            exe = work / "test_catalog"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), "-I", str(ENGINE / "include"),
                 str(HUB / "mods_catalog.c"),
                 str(HUB / "install_transaction.c"),
                 str(HUB / "fs_util.c"),
                 str(HUB / "model.c"),
                 str(ENGINE / "src/cJSON.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "mods.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void make_game(const char *dir, const char *file)
{
    assert(!mkdir(dir, 0700));
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    FILE *f = fopen(path, "wb");
    assert(f && fputs("x", f) >= 0 && !fclose(f));
}

static void add_file(const char *dir, const char *file)
{
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", dir, file);
    FILE *f = fopen(path, "wb");
    assert(f && fputs("x", f) >= 0 && !fclose(f));
}

int main(void)
{
    // Dohna Dohna (ain and CG archive markers)
    make_game("dohna_ain", "dohnadohna.ain");
    const ModsGame *g = mods_game("dohna_ain", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "dohnadohna") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    make_game("dohna_cg", "DohnaDohnaCG.afa");
    g = mods_game("dohna_cg", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "dohnadohna") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    // Haruka (Japanese, CN, English, and mojibake markers)
    make_game("haruka_jp", "超昂閃忍ハルカ.ain");
    g = mods_game("haruka_jp", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "haruka") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    make_game("haruka_en", "haruka.ain");
    g = mods_game("haruka_en", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "haruka") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    make_game("haruka_bb", "BeatBladesHaruka.ain");
    g = mods_game("haruka_bb", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "haruka") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    make_game("haruka_cs", "ChoukouSenninHaruka.ain");
    g = mods_game("haruka_cs", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "haruka") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    make_game("haruka_cn", "超昂闪忍遥GA.ald");
    g = mods_game("haruka_cn", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "haruka") && g->kind == MODS_UNCENSORED && mods_game_has_uncensored(g));

    // Evenicle supports BOTH translation AND uncensored; Evenicle 2 supports translation only.
    make_game("evenicle", "Evenicle.ain");
    g = mods_game("evenicle", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "evenicle") && g->kind == MODS_TRANSLATION && mods_game_has_uncensored(g));

    make_game("evenicle2", "Evenicle2.ain");
    g = mods_game("evenicle2", HUB_XSYSTEM4);
    assert(g && !strcmp(g->id, "evenicle2") && g->kind == MODS_TRANSLATION && !mods_game_has_uncensored(g));

    // Spin-off exclusions must never match even when a base CG archive is also present.
    const char *excluded[] = {
        "Evenicle2Rance.ain",
        "EvenicleRance.ain",
        "EvenicleGaiden.ain",
        "EvenicleGaiten.ain",
        "EvenicleAPC.ain",
        "ハルカvs.ain",
        "疾風!?忍者大作戦.ain",
    };
    for (size_t i = 0; i < sizeof(excluded) / sizeof(*excluded); ++i) {
        char dir[64];
        snprintf(dir, sizeof(dir), "excl_%zu", i);
        make_game(dir, excluded[i]);
        add_file(dir, "Evenicle.ain");
        add_file(dir, "haruka.ain");
        assert(!mods_game(dir, HUB_XSYSTEM4));
    }

    // Verify manifest parsing accepts dohnadohna, haruka, and evenicle uncensored manifests.
    const char *sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const char *ids[] = {"dohnadohna", "haruka", "evenicle"};
    for (size_t i = 0; i < sizeof(ids) / sizeof(*ids); ++i) {
        ModsGame cg = {.id = ids[i], .kind = MODS_UNCENSORED};
        char json[512];
        snprintf(json, sizeof(json),
            "{\"gameId\":\"%s\",\"size\":128,\"key\":\"uncensored/AliceHubUncensoredCG.afa\","
            "\"fileName\":\"AliceHubUncensoredCG.afa\",\"sha256\":\"%s\"}",
            ids[i], sha);
        ModsCatalog cat = {0};
        assert(mods_catalog_parse(&cat, &cg, json) && cat.count == 1);
        free(cat.rows);
    }

    // Verify Rance 10 MOD UID helpers (normalize, generate, write/read, bind cache, clear, launch-config guard).
    {
        char norm[MODS_UID_MAX_LEN + 1];
        assert(mods_rance10_uid_normalize("604922342518", norm) && !strcmp(norm, "604922342518"));
        assert(mods_rance10_uid_normalize("  DKuid:604922342518\r\n", norm) && !strcmp(norm, "604922342518"));
        assert(mods_rance10_uid_normalize("dkuid: 114514 ", norm) && !strcmp(norm, "114514"));
        assert(!mods_rance10_uid_normalize("", norm));
        assert(!mods_rance10_uid_normalize("123abc", norm));
        assert(!mods_rance10_uid_normalize("123456789012345678901234567890123", norm));

        struct tm t = {0};
        t.tm_mon = 11;  // December -> 12 + 10 = 22
        t.tm_mday = 24; // 24 + 10 = 34
        t.tm_hour = 15; // 15 + 10 = 25
        int digits[3] = {6, 7, 8};
        char gen[13];
        assert(mods_rance10_uid_generate_at(&t, digits, gen) && !strcmp(gen, "607492234258"));
        assert(mods_rance10_uid_generate(gen) && strlen(gen) == 12);

        assert(mkdir("r10_uid", 0755) == 0);
        ModsRance10Uid st;
        mods_rance10_uid_read("r10_uid", &st);
        assert(!st.has_uid && !st.has_uid_file && !st.is_bound_locally && !st.is_launch_config_conflict);

        assert(mods_rance10_uid_write("r10_uid", "DKuid:604922342518", &st) == MODS_UID_OK);
        assert(st.has_uid && !strcmp(st.uid, "604922342518") && !st.is_bound_locally);

        FILE *bf = fopen("r10_uid/AsraBound.ini", "wb");
        assert(bf != NULL);
        fputs("\xEF\xBB\xBF" "bound:604922342518\r\n", bf);
        fclose(bf);
        mods_rance10_uid_read("r10_uid", &st);
        assert(st.is_bound_locally && !strcmp(st.bound_uid, "604922342518"));

        assert(mods_rance10_uid_write("r10_uid", "114514", &st) == MODS_UID_OK);
        assert(st.has_uid && !strcmp(st.uid, "114514") && !st.has_bound_file && !st.is_bound_locally);

        bf = fopen("r10_uid/AsraBound.ini", "wb");
        assert(bf != NULL);
        fputs("bound:114514", bf);
        fclose(bf);
        assert(mods_rance10_uid_clear_bound("r10_uid", &st) == MODS_UID_OK);
        assert(st.has_uid && !strcmp(st.uid, "114514") && !st.has_bound_file);

        bf = fopen("r10_uid/AsraBound.ini", "wb");
        assert(bf != NULL);
        fputs("bound:114514", bf);
        fclose(bf);
        assert(mods_rance10_uid_clear("r10_uid", &st) == MODS_UID_OK);
        assert(!st.has_uid && !st.has_uid_file && !st.has_bound_file);

        assert(mkdir("r10_conflict", 0755) == 0);
        FILE *cf = fopen("r10_conflict/AsraTest.ini", "wb");
        assert(cf != NULL);
        fputs("CodeName = \"Rance10.ain\"\r\nGameName = \"Rance 10\"\r\n", cf);
        fclose(cf);
        mods_rance10_uid_read("r10_conflict", &st);
        assert(st.is_launch_config_conflict && !st.has_uid);
        assert(mods_rance10_uid_write("r10_conflict", "604922342518", &st) == MODS_UID_CONFLICT);
        assert(mods_rance10_uid_clear("r10_conflict", &st) == MODS_UID_CONFLICT);
        mods_rance10_uid_read("r10_conflict", &st);
        assert(st.is_launch_config_conflict && st.has_uid_file);
    }
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=work, check=True)


class SwitchSupportTextTest(unittest.TestCase):
    def test_pure_c_html_flattener_and_no_libxml2_dependency(self):
        # Verify libxml2 has been removed from Hub/Linux build & UI files.
        for rel in (
            "cmake/switch/hub/support_text.c",
            "cmake/switch/hub/CMakeLists.txt",
            "cmake/switch/hub/support_ui.c",
        ):
            text = (REPO / rel).read_text(encoding="utf-8")
            self.assertNotIn("libxml", text.lower(), f"Unexpected libxml2 reference in {rel}")
        linux_cm = (REPO / "cmake/linux/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertNotIn("libxml2.txt", linux_cm)
        self.assertNotIn("find_package(LibXml2", linux_cm)
        self.assertIn("set(ENABLE_LIBXML2 OFF", linux_cm)

        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            # 1. UTF-8 with BOM, ignored tags, comments, block tags, whitespace collapsing, entities
            utf8_html = (
                "\ufeff<!DOCTYPE html><html>"
                "<HEAD><title>Hidden Title</title><!-- </head> --><style>.x{color:red}</style></HEAD>"
                "<body>"
                "<!-- ignored comment <p>nope</p> -->"
                "<SCRIPT>if (a < b) { alert('</p>hidden'); }</SCRIPT>"
                "<h1>  Hello\t\r\n  World  </h1>"
                "<p>A &amp; B &lt; C &gt; D &quot;E&quot; &apos;F&apos;</p>"
                "<div>&copy;&reg;&trade;&mdash;&ndash;&hellip;&nbsp;end</div>"
                "<p>Dec:&#65;&#12354; Hex:&#x42;&#X3044;&#x1F600; Bad:&unknown;&#0;&#xD800;&amp</p>"
                "<p>Line1<br/>Line2</p>"
                "<div title=\"a > b\">QuotedAttr</div>"
                "<p title=\"unclosed>Recovered</p>"
                "<p>Math: 1 < 2 & 3 > 1</p>"
                "</body></html>"
            )
            (work / "utf8.html").write_bytes(utf8_html.encode("utf-8"))

            # 2. Shift-JIS HTML
            sjis_html = "<html><head><title>無視</title></head><body><p>日本語マニュアル</p></body></html>"
            (work / "sjis.html").write_bytes(sjis_html.encode("cp932"))

            # 3. UTF-16LE and UTF-16BE with BOM + surrogate pair (U+1F600)
            u16_text = "<html><head><title>Skip</title></head><body><p>UTF16 日本語 \U0001F600</p></body></html>"
            (work / "utf16le.html").write_bytes(b"\xff\xfe" + u16_text.encode("utf-16-le"))
            (work / "utf16be.html").write_bytes(b"\xfe\xff" + u16_text.encode("utf-16-be"))

            # 4. Malformed / unclosed <head> before <body>, unclosed comment, unclosed script
            (work / "unclosed_head.html").write_bytes(
                b"<html><head><title>Secret</title><body><p>BodyVisible</p></body></html>"
            )
            (work / "unclosed_comment.html").write_bytes(b"<p>Before</p><!-- unclosed comment <p>Hidden</p>")
            (work / "unclosed_script.html").write_bytes(b"<p>BeforeScript</p><script>var x = 1; <p>Hidden</p>")
            (work / "empty_only_head.html").write_bytes(b"<head><title>OnlyHead</title></head>")
            (work / "implicit_body.html").write_bytes(
                b"<!doctype html><head><title>Manual</title><meta charset=\"utf-8\">"
                b"<style>h1{color:red}</style><script>var s=\"<p>Hidden</p>\";</script>"
                b"<!-- <p>Commented</p> --><h1>Controls</h1><p>Continue &rarr; Caf&eacute; &Gamma;/&gamma;</p>"
            )
            (work / "implicit_body_text.html").write_bytes(
                b"<head><title>SkipMe</title>DirectText &yen;100"
            )

            # 5. Plain text (html=false) keeps tags literally
            (work / "plain.txt").write_text("<p>Literal &amp; Text</p>\nSecond\n", encoding="utf-8")

            exe = work / "test_support_text"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    "-I", str(HUB), "-I", str(SYS4 / "include"),
                    str(HUB / "support_text.c"),
                    str(SYS4 / "src/utfsjis.c"),
                    str(SYS4 / "src/system.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "support_text.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool has_line(const SupportText *doc, const char *needle)
{
    for (size_t i = 0; i < doc->count; ++i)
        if (!strcmp(doc->lines[i], needle))
            return true;
    return false;
}

static bool any_contains(const SupportText *doc, const char *needle)
{
    for (size_t i = 0; i < doc->count; ++i)
        if (strstr(doc->lines[i], needle))
            return true;
    return false;
}

int main(void)
{
    SupportText doc = {0};

    assert(support_text_load(&doc, "utf8.html", true));
    assert(!any_contains(&doc, "Hidden"));
    assert(!any_contains(&doc, "color:red"));
    assert(!any_contains(&doc, "nope"));
    assert(has_line(&doc, "Hello World"));
    assert(has_line(&doc, "A & B < C > D \"E\" 'F'"));
    assert(has_line(&doc, "\xc2\xa9\xc2\xae\xe2\x84\xa2\xe2\x80\x94\xe2\x80\x93\xe2\x80\xa6\xc2\xa0""end"));
    assert(any_contains(&doc, "Dec:A\xe3\x81\x82 Hex:B\xe3\x81\x84\xf0\x9f\x98\x80"));
    assert(any_contains(&doc, "Bad:&unknown;&#0;&#xD800;&amp"));
    assert(has_line(&doc, "Line1"));
    assert(has_line(&doc, "Line2"));
    assert(has_line(&doc, "QuotedAttr"));
    assert(has_line(&doc, "Recovered"));
    assert(has_line(&doc, "Math: 1 < 2 & 3 > 1"));
    support_text_free(&doc);

    assert(support_text_load(&doc, "sjis.html", true));
    assert(!any_contains(&doc, "\xe7\x84\xa1\xe8\xa6\x96"));
    assert(has_line(&doc, "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e\xe3\x83\x9e\xe3\x83\x8b\xe3\x83\xa5\xe3\x82\xa2\xe3\x83\xab"));
    support_text_free(&doc);

    const char *u16_expected = "UTF16 \xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e \xf0\x9f\x98\x80";
    assert(support_text_load(&doc, "utf16le.html", true));
    assert(!any_contains(&doc, "Skip"));
    assert(has_line(&doc, u16_expected));
    support_text_free(&doc);

    assert(support_text_load(&doc, "utf16be.html", true));
    assert(!any_contains(&doc, "Skip"));
    assert(has_line(&doc, u16_expected));
    support_text_free(&doc);

    assert(support_text_load(&doc, "unclosed_head.html", true));
    assert(!any_contains(&doc, "Secret"));
    assert(has_line(&doc, "BodyVisible"));
    support_text_free(&doc);

    assert(support_text_load(&doc, "unclosed_comment.html", true));
    assert(has_line(&doc, "Before"));
    assert(!any_contains(&doc, "Hidden"));
    support_text_free(&doc);

    assert(support_text_load(&doc, "unclosed_script.html", true));
    assert(has_line(&doc, "BeforeScript"));
    assert(!any_contains(&doc, "Hidden"));
    support_text_free(&doc);

    assert(!support_text_load(&doc, "empty_only_head.html", true));

    assert(support_text_load(&doc, "implicit_body.html", true));
    assert(!any_contains(&doc, "Manual"));
    assert(!any_contains(&doc, "Hidden"));
    assert(!any_contains(&doc, "Commented"));
    assert(has_line(&doc, "Controls"));
    assert(has_line(&doc, "Continue \xe2\x86\x92 Caf\xc3\xa9 \xce\x93/\xce\xb3"));
    support_text_free(&doc);

    assert(support_text_load(&doc, "implicit_body_text.html", true));
    assert(!any_contains(&doc, "SkipMe"));
    assert(has_line(&doc, "DirectText \xc2\xa5""100"));
    support_text_free(&doc);

    assert(support_text_load(&doc, "plain.txt", false));
    assert(has_line(&doc, "<p>Literal &amp; Text</p>"));
    assert(has_line(&doc, "Second"));
    support_text_free(&doc);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=work, check=True)


class SwitchSharedAssetsTest(unittest.TestCase):
    def test_switch_shared_romfs_deduplication_and_gc_sections_cmake_layout(self):
        hub_cm = (HUB / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("fonts/MTLc3m.ttf", hub_cm)
        self.assertIn("fonts/HanaMinA.ttf.gz", hub_cm)
        self.assertIn("fonts/VL-Gothic-Regular.ttf", hub_cm)
        self.assertIn("alicehub_switch_artwork(AliceHub", hub_cm)
        self.assertIn("-ffunction-sections -fdata-sections", hub_cm)
        self.assertIn("-Wl,--gc-sections", hub_cm)

        pkg_cm = (HUB.parent / "Packaging.cmake").read_text(encoding="utf-8")
        self.assertNotIn("HanaMinA.ttf.gz", pkg_cm)
        self.assertNotIn("alicehub_switch_artwork", pkg_cm)
        self.assertIn("-ffunction-sections -fdata-sections", pkg_cm)
        self.assertIn("-Wl,--gc-sections", pkg_cm)

        xs4_cm = (ENGINE / "CMakeLists.txt").read_text(encoding="utf-8")
        sw_start = xs4_cm.index("elseif(NINTENDO_SWITCH)")
        xs4_sw = xs4_cm[sw_start:xs4_cm.index("\nelseif(", sw_start + 1)]
        self.assertNotIn("file(COPY fonts", xs4_sw)
        self.assertIn("file(COPY shaders", xs4_sw)

        xs35_cm = (REPO / "xsystem35/src/CMakeLists.txt").read_text(encoding="utf-8")
        xs35_sw = xs35_cm[xs35_cm.index("elseif (NINTENDO_SWITCH)"):xs35_cm.index("elseif (ALICEHUB_LINUX)")]
        self.assertNotIn("MTLc3m.ttf", xs35_sw)
        self.assertIn("mincho.ttf", xs35_sw)
        self.assertIn("TimGM6mb.sf2", xs35_sw)

        sys3_cm = (REPO / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        sys3_sw = sys3_cm[sys3_cm.index("elseif(NINTENDO_SWITCH)"):sys3_cm.index("elseif(ALICEHUB_LINUX)")]
        self.assertNotIn("resources/fonts", sys3_sw)
        self.assertIn("resources/mda", sys3_sw)

        plat_sw = (HUB / "platform_switch.c").read_text(encoding="utf-8")
        self.assertIn("sync_shared_switch_assets()", plat_sw)
        app_c = (HUB / "app.c").read_text(encoding="utf-8")
        self.assertIn("hub_sync_shared_switch_assets()", app_c)

    def test_sync_shared_switch_assets_extracts_stamps_skips_and_replaces_atomically(self):
        from test_vm_reign_regressions import extract_function

        helpers = "\n".join(
            extract_function("../cmake/switch/hub/platform_switch.c", name)
            for name in (
                "switch_is_dir",
                "switch_mkdir_p",
                "switch_file_nonempty",
                "switch_stamp_matches",
                "switch_atomic_replace",
                "switch_stage_copy_file",
                "switch_stage_gunzip_file",
                "switch_stage_write_stamp",
                "sync_shared_switch_assets_at",
            )
        )
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            exe = work / "test_stage"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-x", "c", "-", "-lz", "-o", str(exe),
                ],
                input=r"""
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#define HUB_PATH_SIZE 512

static int switch_rename_calls;
static int switch_rename(const char *src, const char *dst)
{
    ++switch_rename_calls;
    if (access(dst, F_OK) == 0) {
        errno = EEXIST;
        return -1;
    }
    return rename(src, dst);
}
#define rename switch_rename
""" + helpers + r"""
static void write_bytes(const char *path, const char *data)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(data, 1, strlen(data), fp) == strlen(data) && fclose(fp) == 0);
}

static void write_gz(const char *path, const char *data)
{
    gzFile gz = gzopen(path, "wb");
    assert(gz && gzwrite(gz, data, (unsigned)strlen(data)) == (int)strlen(data) && gzclose(gz) == Z_OK);
}

static void assert_file(const char *path, const char *expected)
{
    FILE *fp = fopen(path, "rb");
    assert(fp);
    char buf[128] = {0};
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    assert(n == strlen(expected) && memcmp(buf, expected, n) == 0);
}

int main(void)
{
    assert(mkdir("romfs_fonts", 0700) == 0);
    write_gz("romfs_fonts/HanaMinA.ttf.gz", "HANA-FONT-V1");
    write_bytes("romfs_fonts/VL-Gothic-Regular.ttf", "VL-FONT-V1");
    write_bytes("romfs_fonts/MTLc3m.ttf", "MTL-FONT-V1");

    assert(sync_shared_switch_assets_at("romfs_fonts", "sd/assets/fonts", "commit-v1"));
    assert_file("sd/assets/fonts/HanaMinA.ttf", "HANA-FONT-V1");
    assert_file("sd/assets/fonts/VL-Gothic-Regular.ttf", "VL-FONT-V1");
    assert_file("sd/assets/fonts/MTLc3m.ttf", "MTL-FONT-V1");
    assert_file("sd/assets/fonts/.stamp", "commit-v1\n");
    assert(access("sd/assets/fonts/HanaMinA.ttf.tmp", F_OK) != 0);
    assert(access("sd/assets/fonts/HanaMinA.ttf.old", F_OK) != 0);

    /* Fast path: same commit + all 3 files present => zero renames/writes */
    int calls_before = switch_rename_calls;
    write_gz("romfs_fonts/HanaMinA.ttf.gz", "SHOULD-NOT-OVERWRITE");
    assert(sync_shared_switch_assets_at("romfs_fonts", "sd/assets/fonts", "commit-v1"));
    assert(switch_rename_calls == calls_before);
    assert_file("sd/assets/fonts/HanaMinA.ttf", "HANA-FONT-V1");

    /* Commit change => atomically replaces existing files even under EEXIST rename semantics */
    write_gz("romfs_fonts/HanaMinA.ttf.gz", "HANA-FONT-V2");
    write_bytes("romfs_fonts/VL-Gothic-Regular.ttf", "VL-FONT-V2");
    write_bytes("romfs_fonts/MTLc3m.ttf", "MTL-FONT-V2");
    assert(sync_shared_switch_assets_at("romfs_fonts", "sd/assets/fonts", "commit-v2"));
    assert_file("sd/assets/fonts/HanaMinA.ttf", "HANA-FONT-V2");
    assert_file("sd/assets/fonts/VL-Gothic-Regular.ttf", "VL-FONT-V2");
    assert_file("sd/assets/fonts/MTLc3m.ttf", "MTL-FONT-V2");
    assert_file("sd/assets/fonts/.stamp", "commit-v2\n");
    assert(access("sd/assets/fonts/HanaMinA.ttf.old", F_OK) != 0);

    /* Missing single staged file => re-stages even if stamp still matches */
    assert(unlink("sd/assets/fonts/MTLc3m.ttf") == 0);
    assert(sync_shared_switch_assets_at("romfs_fonts", "sd/assets/fonts", "commit-v2"));
    assert_file("sd/assets/fonts/MTLc3m.ttf", "MTL-FONT-V2");
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=work, check=True)


class OpenSourceLicensesCompletenessTest(unittest.TestCase):
    def _extract_support_ui_paths(self, define_linux: bool, define_vita: bool = False):
        cmd = ["cc", "-E", "-P"]
        if define_linux:
            cmd.append("-DALICEHUB_LINUX")
        if define_vita:
            cmd.append("-DALICEHUB_VITA")
        cmd += ["-I", str(HUB), str(HUB / "support_ui.c")]
        proc = subprocess.run(cmd, capture_output=True, text=True, check=True)
        m = re.search(
            r"license_paths\[\]\s*=\s*\{(.*?)\};",
            proc.stdout,
            re.DOTALL,
        )
        self.assertIsNotNone(m)
        return re.findall(r'"(romfs:/[^"]+)"', m.group(1))

    def test_support_ui_compiles_for_linux_and_switch_and_all_paths_are_staged(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            for label, flags in (
                ("switch", []),
                ("linux", ["-DALICEHUB_LINUX"]),
                ("vita", ["-DALICEHUB_LINUX", "-DALICEHUB_VITA"]),
            ):
                obj = work / f"support_ui_{label}.o"
                subprocess.run(
                    [
                        "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                        *flags, "-I", str(HUB), "-c", str(HUB / "support_ui.c"),
                        "-o", str(obj),
                    ],
                    check=True,
                )

        linux_paths = self._extract_support_ui_paths(define_linux=True)
        vita_paths = self._extract_support_ui_paths(define_linux=True, define_vita=True)
        switch_paths = self._extract_support_ui_paths(define_linux=False)
        self.assertGreaterEqual(len(linux_paths), 45)
        self.assertGreaterEqual(len(vita_paths), 45)
        self.assertGreaterEqual(len(switch_paths), 45)
        self.assertEqual(len(linux_paths), len(set(linux_paths)))
        self.assertEqual(len(vita_paths), len(set(vita_paths)))
        self.assertEqual(len(switch_paths), len(set(switch_paths)))

        licenses_cmake = (REPO / "cmake/Licenses.cmake").read_text(encoding="utf-8")
        linux_cm = (REPO / "cmake/linux/CMakeLists.txt").read_text(encoding="utf-8")
        switch_cm = (REPO / "cmake/switch/CMakeLists.txt").read_text(encoding="utf-8")
        vita_cm = (REPO / "cmake/vita/CMakeLists.txt").read_text(encoding="utf-8")
        hub_cm = (REPO / "cmake/switch/hub/CMakeLists.txt").read_text(encoding="utf-8")

        linux_sources = licenses_cmake + "\n" + linux_cm
        vita_sources = licenses_cmake + "\n" + hub_cm + "\n" + vita_cm
        switch_sources = licenses_cmake + "\n" + switch_cm + "\n" + hub_cm

        for p in linux_paths:
            name = p.rsplit("/", 1)[-1]
            self.assertIn(name, linux_sources, f"Linux CMake missing staged license for {p}")
        for p in vita_paths:
            name = p.rsplit("/", 1)[-1]
            self.assertIn(name, vita_sources, f"Vita CMake missing staged license for {p}")
        for p in switch_paths:
            name = p.rsplit("/", 1)[-1]
            self.assertIn(name, switch_sources, f"Switch CMake missing staged license for {p}")

        # Verify platform separation
        self.assertIn("romfs:/support/mbedtls.txt", linux_paths)
        self.assertNotIn("romfs:/support/libnx.txt", linux_paths)
        self.assertNotIn("romfs:/support/mbedtls.txt", vita_paths)
        self.assertNotIn("romfs:/support/libnx.txt", vita_paths)
        self.assertIn("romfs:/support/minimp3.txt", vita_paths)
        self.assertIn("romfs:/support/libnx.txt", switch_paths)
        self.assertNotIn("romfs:/support/mbedtls.txt", switch_paths)

    def test_collect_licenses_script_matches_android_and_ios_ui_catalogs(self):
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            build = work / "build"
            mock_files = {
                "libogg-prefix/src/libogg/COPYING": "libogg license",
                "libvorbis-prefix/src/libvorbis/COPYING": "libvorbis license",
                "libopus-prefix/src/libopus/COPYING": "libopus license",
                "libjpeg-turbo-prefix/src/libjpeg-turbo/LICENSE.md": "libjpeg-turbo license",
                "libwebp-prefix/src/libwebp/COPYING": "libwebp license",
                "libpng-prefix/src/libpng/LICENSE": "libpng license",
                "libffi-prefix/src/libffi/LICENSE": "libffi license",
                "ffmpeg-prefix/src/ffmpeg/COPYING.LGPLv2.1": "FFmpeg license",
                "libsndfile-prefix/src/libsndfile/COPYING": "libsndfile license",
                "libdeflate-prefix/src/libdeflate/COPYING": "libdeflate license",
                "xz-prefix/src/xz/COPYING": "xz overview",
                "xz-prefix/src/xz/COPYING.0BSD": "0BSD full text",
                "libarchive-prefix/src/libarchive/COPYING": "libarchive license",
                "xsystem4-prefix/src/xsystem4-build/_deps/cglm-src/LICENSE": "cglm license",
                "SDL2-prefix/src/SDL2/LICENSE.txt": "SDL2 license",
                "SDL2_mixer-prefix/src/SDL2_mixer/LICENSE.txt": "SDL2_mixer license",
                "SDL2_mixer-prefix/src/SDL2_mixer/src/codecs/minimp3/LICENSE": "minimp3 cc0",
                "mbedtls-prefix/src/mbedtls/LICENSE": "mbedtls apache-2.0",
                "freetype-prefix/src/freetype/docs/GPLv2.TXT": "freetype gplv2",
                "stage/share/system3/licenses/system3-sdl2": "system3 license",
                "stage/share/system3/licenses/ymfm": "ymfm license",
                "stage/share/system3/licenses/SDL2_ttf": "SDL2_ttf license",
                "stage/share/system3/licenses/dr_mp3": "dr_mp3 license",
                "stage/share/system3/licenses/stb_vorbis": "stb_vorbis license",
            }
            for rel, content in mock_files.items():
                p = build / rel
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text(content + "\n", encoding="utf-8")

            android_dest = work / "android_licenses"
            android_dest.mkdir()
            (android_dest / "stale_file").write_text("stale", encoding="utf-8")
            subprocess.run(
                ["sh", str(REPO / "collect-licenses.sh"), str(build), str(android_dest), "android"],
                check=True,
            )
            self.assertFalse((android_dest / "stale_file").exists())
            android_files = {p.name for p in android_dest.iterdir() if p.is_file()}
            for f in android_dest.iterdir():
                self.assertGreater(f.stat().st_size, 0, f"Empty license file: {f.name}")
            self.assertIn("0BSD full text", (android_dest / "xz").read_text(encoding="utf-8"))
            self.assertIn("kotlin", android_files)
            self.assertNotIn("TinySoundFont", android_files)
            self.assertNotIn("TimGM6mb", android_files)

            android_kt = (
                REPO / "project/app/src/main/java/io/github/kichikuou/xsystem4/LicensesMenuActivity.kt"
            ).read_text(encoding="utf-8")
            kt_entries = set(re.findall(r'Entry\(\s*"[^"]+"\s*,\s*"([^"]+)"', android_kt))
            self.assertEqual(android_files, kt_entries)

            ios_dest = work / "ios_licenses"
            subprocess.run(
                ["sh", str(REPO / "collect-licenses.sh"), str(build), str(ios_dest), "ios"],
                check=True,
            )
            ios_files = {p.name for p in ios_dest.iterdir() if p.is_file()}
            for f in ios_dest.iterdir():
                self.assertGreater(f.stat().st_size, 0, f"Empty license file: {f.name}")
            self.assertIn("TinySoundFont", ios_files)
            self.assertIn("TimGM6mb", ios_files)
            self.assertNotIn("kotlin", ios_files)
            timgm = (ios_dest / "TimGM6mb").read_text(encoding="utf-8")
            self.assertIn("TimGM6mb.sf2", timgm)
            self.assertIn("GNU GENERAL PUBLIC LICENSE", timgm)

            ios_swift = (REPO / "ios/App/HubToolsView.swift").read_text(encoding="utf-8")
            swift_entries = set(re.findall(r'\.init\(fileName:\s*"([^"]+)"', ios_swift))
            self.assertEqual(ios_files, swift_entries)


class LinuxAppImageAndSteamOverlayTest(unittest.TestCase):
    def test_strip_steam_overlay_preload_filters_only_gameoverlayrenderer(self):
        src = (HUB / "platform_linux.c").read_text(encoding="utf-8")
        fn = re.search(
            r"^static bool strip_steam_overlay_preload\([^\n]*\)\n\{\n.*?^\}",
            src,
            re.M | re.S,
        )
        self.assertIsNotNone(fn, "strip_steam_overlay_preload missing from platform_linux.c")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_preload"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
""" + fn.group(0) + r"""
int main(void)
{
    char out[512];
    /* Typical Steam Deck Gaming Mode LD_PRELOAD (32-bit + 64-bit) -> becomes empty */
    assert(strip_steam_overlay_preload(
        "/home/deck/.local/share/Steam/ubuntu12_32/gameoverlayrenderer.so:"
        "/home/deck/.local/share/Steam/ubuntu12_64/gameoverlayrenderer.so",
        out, sizeof(out)) == true);
    assert(out[0] == '\0');

    /* Preserves non-Steam preloads with colon or space separators */
    assert(strip_steam_overlay_preload(
        "/usr/lib/libmangohud.so:/home/deck/.steam/ubuntu12_64/gameoverlayrenderer.so /opt/custom.so",
        out, sizeof(out)) == true);
    assert(strcmp(out, "/usr/lib/libmangohud.so:/opt/custom.so") == 0);

    /* Bare basename gameoverlayrenderer.so */
    assert(strip_steam_overlay_preload("gameoverlayrenderer.so", out, sizeof(out)) == true);
    assert(out[0] == '\0');

    /* Unrelated LD_PRELOAD is left untouched (returns false) */
    assert(strip_steam_overlay_preload("/usr/lib/libjemalloc.so.2", out, sizeof(out)) == false);
    assert(strcmp(out, "/usr/lib/libjemalloc.so.2") == 0);

    /* NULL or empty */
    assert(strip_steam_overlay_preload(NULL, out, sizeof(out)) == false);
    assert(strip_steam_overlay_preload("", out, sizeof(out)) == false);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], check=True)

    def test_build_appimage_script_scrubs_and_rejects_host_gpu_display_audio_libs(self):
        script = REPO / "cmake/linux/build-appimage.sh"
        text = script.read_text(encoding="utf-8")
        self.assertIn("libGLESv2.so*", text)
        self.assertIn("libwayland-*.so*", text)
        self.assertIn("libpulse*.so*", text)
        self.assertIn("libsystemd.so*", text)
        self.assertIn("scrub_forbidden_host_libs", text)
        self.assertIn("verify_no_forbidden_host_libs", text)
        self.assertIn("--exclude-library", text)
        self.assertGreaterEqual(text.count('"${LINUXDEPLOY_EXCLUDE_ARGS[@]}"'), 2)

        cmake_text = (REPO / "xsystem4/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("CGLM_ALL_UNALIGNED", cmake_text)
        self.assertNotIn("CGLM_ALL_UNALIGNED_ACCESS", cmake_text)

        # Extract the shell helper block and run it against a mock AppDir/usr/lib
        m = re.search(
            r"FORBIDDEN_HOST_LIB_PATTERNS=\(.*?^verify_no_forbidden_host_libs\(\) \{.*?^\}",
            text,
            re.M | re.S,
        )
        self.assertIsNotNone(m, "Could not locate scrub/verify shell helpers in build-appimage.sh")
        with tempfile.TemporaryDirectory() as tmp:
            lib_dir = Path(tmp) / "usr/lib"
            lib_dir.mkdir(parents=True)
            # Forbidden host libs that linuxdeploy previously bundled
            for bad in (
                "libGLESv2.so.2",
                "libEGL.so.1",
                "libwayland-egl.so.1",
                "libwayland-cursor.so.0",
                "libwayland-server.so.0",
                "libpulse.so.0",
                "libpulsecommon-15.99.so",
                "libdbus-1.so.3",
                "libsystemd.so.0",
                "libXext.so.6",
                "libxcb-randr.so.0",
                "libxkbcommon.so.0",
            ):
                (lib_dir / bad).write_bytes(b"mock")
            # Legitimate portable codec libs + mock libSDL2-2.0.so.0
            for good in ("libSDL2-2.0.so.0", "libsndfile.so.1", "libpng16.so.16", "libwebp.so.7"):
                (lib_dir / good).write_bytes(b"mock")

            check_sh = m.group(0) + f"""
set -euo pipefail
# Before scrub: verification MUST fail
if verify_no_forbidden_host_libs "{lib_dir}" >/dev/null 2>&1; then
  echo "Expected verify_no_forbidden_host_libs to reject bundled host libs" >&2
  exit 1
fi
scrub_forbidden_host_libs "{lib_dir}" >/dev/null
# After scrub: verification MUST succeed
verify_no_forbidden_host_libs "{lib_dir}" >/dev/null
"""
            subprocess.run(["bash", "-c", check_sh], check=True)
            remaining = {p.name for p in lib_dir.iterdir()}
            self.assertEqual(remaining, {"libSDL2-2.0.so.0", "libsndfile.so.1", "libpng16.so.16", "libwebp.so.7"})

    def test_settings_persists_ui_language_and_stays_backwards_compatible(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_lang_settings"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), str(HUB / "model.c"), "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    HubSettings s;
    assert(hub_settings_load(".", &s));
    assert(s.sort == HUB_SORT_NAME && s.language == HUB_LANG_AUTO);

    /* Legacy 2-line settings file loads with HUB_LANG_AUTO */
    FILE *fp = fopen("settings", "wb");
    assert(fp && fputs("alicehub-settings 1\nengine\n", fp) >= 0 && !fclose(fp));
    assert(hub_settings_load(".", &s));
    assert(s.sort == HUB_SORT_ENGINE && s.language == HUB_LANG_AUTO);

    /* Explicit language round-trips for ZH, JA, EN and AUTO */
    s.language = HUB_LANG_ZH;
    assert(hub_settings_save(".", &s));
    assert(hub_settings_load(".", &s) && s.sort == HUB_SORT_ENGINE && s.language == HUB_LANG_ZH);

    s.sort = HUB_SORT_NAME;
    s.language = HUB_LANG_JA;
    assert(hub_settings_save(".", &s));
    assert(hub_settings_load(".", &s) && s.sort == HUB_SORT_NAME && s.language == HUB_LANG_JA);

    s.language = HUB_LANG_EN;
    assert(hub_settings_save(".", &s));
    assert(hub_settings_load(".", &s) && s.language == HUB_LANG_EN);

    s.language = HUB_LANG_AUTO;
    assert(hub_settings_save(".", &s));
    assert(hub_settings_load(".", &s) && s.language == HUB_LANG_AUTO);

    /* Explicit "auto" on line 3 is also accepted */
    fp = fopen("settings", "wb");
    assert(fp && fputs("alicehub-settings 1\nname\nauto\n", fp) >= 0 && !fclose(fp));
    assert(hub_settings_load(".", &s) && s.sort == HUB_SORT_NAME && s.language == HUB_LANG_AUTO);

    /* Unknown language token or extra lines are rejected and reset defaults */
    fp = fopen("settings", "wb");
    assert(fp && fputs("alicehub-settings 1\nname\nfr\n", fp) >= 0 && !fclose(fp));
    assert(!hub_settings_load(".", &s) && s.sort == HUB_SORT_NAME && s.language == HUB_LANG_AUTO);

    fp = fopen("settings", "wb");
    assert(fp && fputs("alicehub-settings 1\nname\nzh\nextra\n", fp) >= 0 && !fclose(fp));
    assert(!hub_settings_load(".", &s) && s.sort == HUB_SORT_NAME && s.language == HUB_LANG_AUTO);

    /* hub_language_apply + hub_tr */
    hub_language_apply(HUB_LANG_AUTO, 2);
    assert(hub_effective_language() == HUB_LANG_ZH);
    assert(!strcmp(hub_tr("中", "日", "EN"), "中"));
    hub_language_apply(HUB_LANG_JA, 2);
    assert(hub_effective_language() == HUB_LANG_JA);
    assert(!strcmp(hub_tr("中", "日", "EN"), "日"));
    hub_language_apply(HUB_LANG_EN, 2);
    assert(hub_effective_language() == HUB_LANG_EN);
    assert(!strcmp(hub_tr("中", "日", "EN"), "EN"));
    hub_language_apply(HUB_LANG_AUTO, 1);
    assert(hub_effective_language() == HUB_LANG_JA);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

    def test_linux_system_language_honors_gnu_language_env_and_c_boundaries(self):
        src = (HUB / "platform_linux.c").read_text(encoding="utf-8")
        m = re.search(
            r"static bool locale_tag_matches\(.*?^int hub_system_language\(void\)\n\{.*?^\}",
            src,
            re.M | re.S,
        )
        self.assertIsNotNone(m, "hub_system_language helper missing from platform_linux.c")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_linux_lang"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-x", "c", "-", "-o", str(exe)],
                input=r"""
#define _GNU_SOURCE
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
""" + m.group(0) + r"""
static void clear_env(void)
{
    unsetenv("LANGUAGE");
    unsetenv("LC_ALL");
    unsetenv("LC_MESSAGES");
    unsetenv("LANG");
    unsetenv("LC_CTYPE");
}

int main(void)
{
    /* CachyOS / KDE Plasma: LANG=en_US.UTF-8 + LANGUAGE=zh_CN:en_US -> Chinese (2) */
    clear_env();
    setenv("LANG", "en_US.UTF-8", 1);
    setenv("LANGUAGE", "zh_CN:en_US", 1);
    assert(hub_system_language() == 2);

    /* LANGUAGE colon list skips empty and C/POSIX entries */
    clear_env();
    setenv("LANGUAGE", ":C:POSIX:ja_JP:en_US", 1);
    assert(hub_system_language() == 1);

    /* LANGUAGE skips unsupported locales to reach a supported fallback */
    clear_env();
    setenv("LANG", "en_US.UTF-8", 1);
    setenv("LANGUAGE", "ko_KR:ja_JP", 1);
    assert(hub_system_language() == 1);

    /* LANGUAGE with only unsupported locales falls back to English instead of LANG */
    clear_env();
    setenv("LANG", "zh_CN.UTF-8", 1);
    setenv("LANGUAGE", "fr_FR:de_DE", 1);
    assert(hub_system_language() == 0);

    /* LANGUAGE explicit en_US wins over LANG=zh_CN.UTF-8 */
    clear_env();
    setenv("LANGUAGE", "en_US:zh_CN", 1);
    setenv("LANG", "zh_CN.UTF-8", 1);
    assert(hub_system_language() == 0);

    /* Strict LC_ALL=C disables LANGUAGE per GNU gettext */
    clear_env();
    setenv("LC_ALL", "C", 1);
    setenv("LANGUAGE", "zh_CN", 1);
    assert(hub_system_language() == 0);

    /* Strict LC_MESSAGES=C without LC_ALL disables LANGUAGE and LANG fallback */
    clear_env();
    setenv("LANG", "en_US.UTF-8", 1);
    setenv("LC_MESSAGES", "C", 1);
    setenv("LANGUAGE", "ja", 1);
    assert(hub_system_language() == 0);

    /* Strict LANG=POSIX without LC_ALL/LC_MESSAGES disables LANGUAGE and LC_CTYPE fallback */
    clear_env();
    setenv("LANG", "POSIX", 1);
    setenv("LC_CTYPE", "zh_CN.UTF-8", 1);
    setenv("LANGUAGE", "zh_CN", 1);
    assert(hub_system_language() == 0);

    /* LC_ALL=C.UTF-8 does NOT block LANGUAGE or LANG fallback */
    clear_env();
    setenv("LC_ALL", "C.UTF-8", 1);
    setenv("LANG", "zh_CN.UTF-8", 1);
    assert(hub_system_language() == 2);

    /* Czech cs_CZ.UTF-8 must NOT be mistaken for C locale */
    clear_env();
    setenv("LANG", "cs_CZ.UTF-8", 1);
    setenv("LC_CTYPE", "zh_CN.UTF-8", 1);
    assert(hub_system_language() == 0);

    /* LC_MESSAGES overrides LANG */
    clear_env();
    setenv("LC_MESSAGES", "ja_JP.UTF-8", 1);
    setenv("LANG", "en_US.UTF-8", 1);
    assert(hub_system_language() == 1);

    /* LC_CTYPE fallback when others unset */
    clear_env();
    setenv("LC_CTYPE", "zh_TW.UTF-8", 1);
    assert(hub_system_language() == 2);

    /* All unset -> English (0) */
    clear_env();
    assert(hub_system_language() == 0);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], check=True)

    def test_settings_screen_switches_ui_language_live_with_dynamic_action_labels(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_settings_lang_screen"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), str(HUB / "settings.c"), str(HUB / "model.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "hub.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct HubApp {
    HubSettings settings;
    const HubScreen *screens[8];
    size_t screen_count;
    const HubActionEntry *action;
    char pushed[32];
    int pops;
    char heading_title[128];
    char row_titles[8][128];
    char row_subtitles[8][128];
    size_t row_count;
};

static int fake_sys_lang = 0;

int hub_system_language(void) { return fake_sys_lang; }
const char *hub_storage_label(void) { return hub_tr("本地存储", "ローカルストレージ", "Local storage"); }
bool hub_register_screen(HubApp *app, const HubScreen *s) { app->screens[app->screen_count++] = s; return true; }
const HubActionEntry *hub_action_entry(const HubApp *app, HubActionGroup g, const HubGame *game, size_t idx)
{
    (void)g; (void)game;
    return idx == 0 ? app->action : NULL;
}
bool hub_push(HubApp *app, const char *id, const HubGame *g) { (void)g; snprintf(app->pushed, sizeof(app->pushed), "%s", id); return true; }
bool hub_pop(HubApp *app) { app->pops++; return true; }
void hub_dialog(HubApp *app, const char *t, const char *d) { (void)app; (void)t; (void)d; assert(0); }
void hub_toast(HubApp *app, const char *m) { (void)app; (void)m; }
bool hub_refresh_library(HubApp *app) { (void)app; return true; }
HubSettings *hub_settings(HubApp *app) { return &app->settings; }
bool hub_apply_settings(HubApp *app, const HubSettings *s)
{
    if (!hub_settings_save(".", s)) return false;
    app->settings = *s;
    hub_language_apply(s->language, hub_system_language());
    return true;
}
bool hub_move_focus(size_t *f, size_t count, size_t cols, size_t page, HubInput ev)
{
    (void)cols; (void)page;
    if (ev == HUB_DOWN && *f + 1 < count) { ++*f; return true; }
    if (ev == HUB_UP && *f > 0) { --*f; return true; }
    return false;
}
void hub_heading(HubApp *app, const char *title, const char *sub)
{
    (void)sub;
    snprintf(app->heading_title, sizeof(app->heading_title), "%s", title);
}
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    (void)focus;
    app->row_count = count;
    for (size_t i = 0; i < count && i < 8; ++i) {
        HubItem it = items(data, i);
        snprintf(app->row_titles[i], sizeof(app->row_titles[i]), "%s", it.title ? it.title : "");
        snprintf(app->row_subtitles[i], sizeof(app->row_subtitles[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}
void hub_hints_extra(HubApp *app, const char *c, const char *b, const char *a, const char *s, bool p)
{
    (void)app; (void)c; (void)b; (void)a; (void)s; (void)p;
}

static const char *sample_dynamic_label(void)
{
    return hub_tr("导入本地游戏", "ローカルゲームをインポート", "Import local game");
}

int main(void)
{
    static const HubActionEntry dyn = {.screen_id = "local-import.files", .label_fn = sample_dynamic_label};
    HubApp app = {.action = &dyn};
    assert(hub_register_settings_screen(&app));
    assert(app.screen_count == 2);
    const HubScreen *settings = app.screens[0];
    const HubScreen *lang_screen = app.screens[1];
    assert(!strcmp(settings->id, "settings"));
    assert(!strcmp(lang_screen->id, "settings.language"));

    /* Initial English auto */
    hub_language_apply(HUB_LANG_AUTO, 0);
    size_t focus = 0;
    settings->draw(&app, &focus, NULL);
    assert(!strcmp(app.heading_title, "Settings"));
    assert(!strcmp(app.row_titles[0], "Language"));
    assert(!strcmp(app.row_titles[3], "Import local game"));

    /* Press confirm on row 0 -> opens settings.language */
    assert(settings->input(&app, &focus, NULL, HUB_CONFIRM));
    assert(!strcmp(app.pushed, "settings.language"));

    /* Select Simplified Chinese (index 1) -> applies immediately and persists */
    size_t lfocus = (size_t)-1;
    lang_screen->draw(&app, &lfocus, NULL);
    assert(lfocus == HUB_LANG_AUTO);
    assert(!strcmp(app.row_titles[1], "简体中文"));
    assert(!strcmp(app.row_titles[2], "日本語"));
    assert(!strcmp(app.row_titles[3], "English"));
    assert(lang_screen->input(&app, &lfocus, NULL, HUB_DOWN));
    assert(lfocus == HUB_LANG_ZH);
    assert(lang_screen->input(&app, &lfocus, NULL, HUB_CONFIRM));
    assert(app.pops == 1);
    assert(app.settings.language == HUB_LANG_ZH);

    /* Settings & dynamic HubActionEntry immediately render in Chinese */
    settings->draw(&app, &focus, NULL);
    assert(!strcmp(app.heading_title, "设置"));
    assert(!strcmp(app.row_titles[0], "界面语言"));
    assert(!strcmp(app.row_subtitles[0], "简体中文"));
    assert(!strcmp(app.row_titles[3], "导入本地游戏"));

    /* Left/Right on row 0 cycles language inline (ZH -> JA) */
    assert(settings->input(&app, &focus, NULL, HUB_RIGHT));
    assert(app.settings.language == HUB_LANG_JA);
    settings->draw(&app, &focus, NULL);
    assert(!strcmp(app.heading_title, "設定"));
    assert(!strcmp(app.row_titles[3], "ローカルゲームをインポート"));

    /* Reload from disk verifies persistence */
    HubSettings reloaded;
    assert(hub_settings_load(".", &reloaded));
    assert(reloaded.language == HUB_LANG_JA);
    assert(!reloaded.shader_cache_disabled);

    /* Shader binary cache setting persists toggle off/on */
    reloaded.shader_cache_disabled = true;
    assert(hub_settings_save(".", &reloaded));
    HubSettings sc_off = {0};
    assert(hub_settings_load(".", &sc_off));
    assert(sc_off.language == HUB_LANG_JA && sc_off.shader_cache_disabled);

    sc_off.shader_cache_disabled = false;
    assert(hub_settings_save(".", &sc_off));
    HubSettings sc_on = {0};
    assert(hub_settings_load(".", &sc_on));
    assert(sc_on.language == HUB_LANG_JA && !sc_on.shader_cache_disabled);

    char sc_dir[HUB_PATH_SIZE];
    assert(hub_shader_cache_dir(".", sc_dir));
    assert(!strcmp(sc_dir, "./cache/shader_cache"));
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

    def test_settings_fps_vsync_persistence_and_screen_controls(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_fps_vsync_settings"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB), str(HUB / "settings.c"), str(HUB / "model.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "hub.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct HubApp {
    HubSettings settings;
    const HubScreen *screens[8];
    size_t screen_count;
    const HubActionEntry *action;
    char row_titles[16][128];
    char row_subtitles[16][128];
    size_t row_count;
};

int hub_system_language(void) { return 0; }
const char *hub_storage_label(void) { return "Local storage"; }
bool hub_register_screen(HubApp *app, const HubScreen *s) { app->screens[app->screen_count++] = s; return true; }
const HubActionEntry *hub_action_entry(const HubApp *app, HubActionGroup g, const HubGame *game, size_t idx)
{
    (void)g; (void)game;
    return idx == 0 ? app->action : NULL;
}
bool hub_push(HubApp *app, const char *id, const HubGame *g) { (void)app; (void)id; (void)g; return true; }
bool hub_pop(HubApp *app) { (void)app; return true; }
void hub_dialog(HubApp *app, const char *t, const char *d) { (void)app; (void)t; (void)d; assert(0); }
void hub_toast(HubApp *app, const char *m) { (void)app; (void)m; }
bool hub_refresh_library(HubApp *app) { (void)app; return true; }
HubSettings *hub_settings(HubApp *app) { return &app->settings; }
bool hub_apply_settings(HubApp *app, const HubSettings *s)
{
    if (!hub_settings_save(".", s)) return false;
    app->settings = *s;
    hub_language_apply(s->language, hub_system_language());
    return true;
}
bool hub_move_focus(size_t *f, size_t count, size_t cols, size_t page, HubInput ev)
{
    (void)cols; (void)page;
    if (ev == HUB_DOWN && *f + 1 < count) { ++*f; return true; }
    if (ev == HUB_UP && *f > 0) { --*f; return true; }
    return false;
}
void hub_heading(HubApp *app, const char *title, const char *sub) { (void)app; (void)title; (void)sub; }
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    (void)focus;
    app->row_count = count;
    for (size_t i = 0; i < count && i < 16; ++i) {
        HubItem it = items(data, i);
        snprintf(app->row_titles[i], sizeof(app->row_titles[i]), "%s", it.title ? it.title : "");
        snprintf(app->row_subtitles[i], sizeof(app->row_subtitles[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}
void hub_hints_extra(HubApp *app, const char *c, const char *b, const char *a, const char *s, bool p)
{
    (void)app; (void)c; (void)b; (void)a; (void)s; (void)p;
}

static const char *sample_action(void) { return "Import local game"; }

static void write_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}

int main(void)
{
    /* 1. Model round-trip for all valid Target FPS & VSync combinations */
    const int valid_fps[] = {0, 30, 60, 90, 120, 144};
    for (size_t fi = 0; fi < sizeof(valid_fps) / sizeof(*valid_fps); ++fi) {
        for (int vs = 0; vs < HUB_VSYNC_COUNT; ++vs) {
            HubSettings s = {
                .sort = HUB_SORT_ENGINE,
                .language = (fi % 2) ? HUB_LANG_ZH : HUB_LANG_AUTO,
                .target_fps = valid_fps[fi],
                .vsync_mode = vs,
            };
            assert(hub_settings_save(".", &s));
            HubSettings loaded;
            assert(hub_settings_load(".", &loaded));
            assert(loaded.sort == s.sort && loaded.language == s.language &&
                   loaded.target_fps == s.target_fps && loaded.vsync_mode == s.vsync_mode);
        }
    }

    /* 2. Reject invalid values on save */
    HubSettings bad = {.sort = HUB_SORT_NAME, .language = HUB_LANG_EN, .target_fps = 45, .vsync_mode = 0};
    assert(!hub_settings_save(".", &bad));
    bad.target_fps = 60;
    bad.vsync_mode = 3;
    assert(!hub_settings_save(".", &bad));

    /* 3. Strict parser rejects unknown lines (including "extra"), bad values, and duplicates */
    const char *bad_files[] = {
        "alicehub-settings 1\nname\nzh\nextra\n",
        "alicehub-settings 1\nname\nzh\ntarget_fps=45\n",
        "alicehub-settings 1\nname\nzh\ntarget_fps=144x\n",
        "alicehub-settings 1\nname\nzh\nvsync=maybe\n",
        "alicehub-settings 1\nname\nzh\nvsync=1\n",
        "alicehub-settings 1\nname\nzh\ntarget_fps=60\nextra\n",
        "alicehub-settings 1\nname\nzh\ntarget_fps=60\ntarget_fps=120\n",
        "alicehub-settings 1\nname\nzh\nvsync=on\nvsync=off\n",
    };
    for (size_t i = 0; i < sizeof(bad_files) / sizeof(*bad_files); ++i) {
        HubSettings s = {.sort = HUB_SORT_ENGINE, .language = HUB_LANG_ZH, .target_fps = 144, .vsync_mode = 2};
        write_file("settings", bad_files[i]);
        assert(!hub_settings_load(".", &s));
        assert(s.sort == HUB_SORT_NAME && s.language == HUB_LANG_AUTO && s.target_fps == 0 && s.vsync_mode == 0);
    }

    /* 4. Settings screen keeps row 3 = Import local game, rows 4..5 = Target FPS & VSync */
    remove("settings");
    static const HubActionEntry dyn = {.screen_id = "local-import.files", .label_fn = sample_action};
    HubApp app = {.action = &dyn};
    assert(hub_register_settings_screen(&app));
    const HubScreen *screen = app.screens[0];
    hub_language_apply(HUB_LANG_EN, 0);

    size_t focus = 0;
    screen->draw(&app, &focus, NULL);
    assert(app.row_count == 6);
    assert(!strcmp(app.row_titles[3], "Import local game"));
    assert(!strcmp(app.row_titles[4], "Target FPS") && !strcmp(app.row_subtitles[4], "Auto"));
    assert(!strcmp(app.row_titles[5], "VSync") && !strcmp(app.row_subtitles[5], "Auto"));

    /* Cycle Target FPS forward through 30 -> 60 -> 90 -> 120 -> 144 -> Auto and backward */
    focus = 4;
    const int expected_fps[] = {30, 60, 90, 120, 144, 0};
    for (size_t i = 0; i < sizeof(expected_fps) / sizeof(*expected_fps); ++i) {
        assert(screen->input(&app, &focus, NULL, HUB_RIGHT));
        assert(app.settings.target_fps == expected_fps[i]);
    }
    assert(screen->input(&app, &focus, NULL, HUB_LEFT));
    assert(app.settings.target_fps == 144);
    screen->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[4], "144 FPS"));

    /* Cycle VSync Auto -> On -> Off -> Auto and verify persistence */
    focus = 5;
    assert(screen->input(&app, &focus, NULL, HUB_CONFIRM));
    assert(app.settings.vsync_mode == HUB_VSYNC_ON);
    assert(screen->input(&app, &focus, NULL, HUB_RIGHT));
    assert(app.settings.vsync_mode == HUB_VSYNC_OFF);
    screen->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[5], "Off"));

    HubSettings reloaded;
    assert(hub_settings_load(".", &reloaded));
    assert(reloaded.target_fps == 144 && reloaded.vsync_mode == HUB_VSYNC_OFF);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

    def test_controller_editor_deadzone_and_sensitivity_controls(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_controller_editor"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB),
                 str(HUB / "controller_editor.c"),
                 str(HUB / "controller_profile.c"),
                 str(HUB / "model.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "controller_profile.h"
#include "hub.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct HubApp {
    const HubScreen *screens[8];
    size_t screen_count;
    char row_titles[32][128];
    char row_subtitles[32][128];
    size_t row_count;
};

const char *hub_root(void) { return "."; }
bool hub_register_screen(HubApp *app, const HubScreen *s) { app->screens[app->screen_count++] = s; return true; }
bool hub_register_action(HubApp *app, HubActionGroup g, const HubActionEntry *e) { (void)app; (void)g; (void)e; return true; }
bool hub_push(HubApp *app, const char *id, const HubGame *g) { (void)app; (void)id; (void)g; return true; }
void hub_dialog(HubApp *app, const char *t, const char *d) { (void)app; (void)t; (void)d; assert(0); }
void hub_toast(HubApp *app, const char *m) { (void)app; (void)m; }
bool hub_move_focus(size_t *f, size_t count, size_t cols, size_t page, HubInput ev)
{
    (void)cols; (void)page;
    if (ev == HUB_DOWN && *f + 1 < count) { ++*f; return true; }
    if (ev == HUB_UP && *f > 0) { --*f; return true; }
    return false;
}
void hub_heading(HubApp *app, const char *title, const char *sub) { (void)app; (void)title; (void)sub; }
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data)
{
    (void)focus;
    app->row_count = count;
    for (size_t i = 0; i < count && i < 32; ++i) {
        HubItem it = items(data, i);
        snprintf(app->row_titles[i], sizeof(app->row_titles[i]), "%s", it.title ? it.title : "");
        snprintf(app->row_subtitles[i], sizeof(app->row_subtitles[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}
void hub_hints(HubApp *app, const char *c, const char *b, const char *a) { (void)app; (void)c; (void)b; (void)a; }
void hub_register_controller_profiles(HubApp *app);

int main(void)
{
    HubApp app = {0};
    hub_register_controller_profiles(&app);
    assert(app.screen_count == 3);
    const HubScreen *editor = app.screens[0];
    hub_language_apply(HUB_LANG_EN, 0);

    size_t focus = (size_t)-1;
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_titles[1], "Stick deadzone") && !strcmp(app.row_subtitles[1], "20%"));
    assert(!strcmp(app.row_titles[2], "Cursor sensitivity") && !strcmp(app.row_subtitles[2], "100%"));

    /* Adjust deadzone: step +5 up to 90 (clamp on RIGHT), wrap to 0 on CONFIRM, clamp at 0 on LEFT */
    focus = 1;
    for (int i = 0; i < 16; ++i)
        assert(editor->input(&app, &focus, NULL, HUB_RIGHT));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[1], "90%"));
    assert(editor->input(&app, &focus, NULL, HUB_CONFIRM));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[1], "0%"));
    assert(editor->input(&app, &focus, NULL, HUB_LEFT));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[1], "0%"));
    assert(editor->input(&app, &focus, NULL, HUB_RIGHT));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[1], "5%"));

    /* Adjust cursor sensitivity: step +25 up to 300 (clamp on RIGHT), wrap to 25 on CONFIRM, clamp at 25 on LEFT */
    focus = 2;
    for (int i = 0; i < 10; ++i)
        assert(editor->input(&app, &focus, NULL, HUB_RIGHT));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[2], "300%"));
    assert(editor->input(&app, &focus, NULL, HUB_CONFIRM));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[2], "25%"));
    assert(editor->input(&app, &focus, NULL, HUB_LEFT));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[2], "25%"));
    assert(editor->input(&app, &focus, NULL, HUB_RIGHT));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[2], "50%"));

    /* Toggle the persistent Xbox ABXY layout and verify it is saved. */
    focus = 3;
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_titles[3], "Face layout"));
    assert(!strcmp(app.row_subtitles[3], "BAYX (Nintendo)"));
    assert(editor->input(&app, &focus, NULL, HUB_CONFIRM));
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_subtitles[3], "ABXY (Xbox)"));

    /* Reload from disk verifies persistence */
    ControllerProfile loaded;
    assert(controller_profile_load(".", NULL, &loaded) == CP_GLOBAL);
    assert(loaded.deadzone_pct == 5 && loaded.sensitivity_pct == 50 && loaded.abxy_xbox_layout);

    /* Verify position editor cycles in displayed order while Xbox ABXY swap is active. */
    const HubScreen *touch_screen = app.screens[1];
    const HubScreen *pos_screen = app.screens[2];
    size_t touch_focus = 4; /* default CP_A -> displays "B" under Xbox ABXY */
    touch_screen->draw(&app, &touch_focus, NULL);
    assert(touch_screen->input(&app, &touch_focus, NULL, HUB_CONFIRM));
    size_t pos_focus = 0;
    pos_screen->draw(&app, &pos_focus, NULL);
    assert(!strcmp(app.row_subtitles[0], "B"));
    assert(pos_screen->input(&app, &pos_focus, NULL, HUB_LEFT));
    pos_screen->draw(&app, &pos_focus, NULL);
    assert(!strcmp(app.row_subtitles[0], "A"));
    assert(pos_screen->input(&app, &pos_focus, NULL, HUB_RIGHT));
    pos_screen->draw(&app, &pos_focus, NULL);
    assert(!strcmp(app.row_subtitles[0], "B"));
    assert(pos_screen->input(&app, &pos_focus, NULL, HUB_RIGHT));
    pos_screen->draw(&app, &pos_focus, NULL);
    assert(!strcmp(app.row_subtitles[0], "X"));
    assert(pos_screen->input(&app, &pos_focus, NULL, HUB_RIGHT));
    pos_screen->draw(&app, &pos_focus, NULL);
    assert(!strcmp(app.row_subtitles[0], "Y"));
    assert(pos_screen->input(&app, &pos_focus, NULL, HUB_RIGHT));
    pos_screen->draw(&app, &pos_focus, NULL);
    assert(!strcmp(app.row_subtitles[0], "L"));

    /* Verify localized Chinese & Japanese labels */
    hub_language_apply(HUB_LANG_ZH, 0);
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_titles[1], "摇杆死区") && !strcmp(app.row_titles[2], "光标灵敏度"));
    assert(!strcmp(app.row_titles[3], "虚拟按键布局") && !strcmp(app.row_subtitles[3], "ABXY（Xbox）"));
    hub_language_apply(HUB_LANG_JA, 0);
    editor->draw(&app, &focus, NULL);
    assert(!strcmp(app.row_titles[1], "スティックデッドゾーン") && !strcmp(app.row_titles[2], "カーソル感度"));
    assert(!strcmp(app.row_titles[3], "仮想ボタン配置") && !strcmp(app.row_subtitles[3], "ABXY（Xbox）"));
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

    def test_xsystem35_modifier_game_detection_and_fps_vsync_env_wiring(self):
        launcher = (HUB.parent / "launcher.c").read_text(encoding="utf-8")
        plat_linux = (HUB / "platform_linux.c").read_text(encoding="utf-8")

        # Verify FPS / VSync env wiring in both Switch launcher and Linux/Steam Deck platform
        for src in (launcher, plat_linux):
            self.assertIn("ALICEHUB_TARGET_FPS", src)
            self.assertIn("ALICEHUB_FORCE_VSYNC", src)
            self.assertIn("hub_settings_load(", src)
        # Keep LD_PRELOAD last in platform_linux.c overrides[] because override_count subtracts 1
        ov_block = plat_linux.split("const EnvOverride overrides[] = {", 1)[1].split("};", 1)[0]
        last_line = [ln.strip() for ln in ov_block.splitlines() if ln.strip()][-1]
        self.assertTrue(last_line.startswith('{"LD_PRELOAD"'), f"LD_PRELOAD must remain last: {last_line}")

        # Verify Switch launcher, Linux/Steam Deck, Win32, and Vita all delegate to shared model.c detector
        plat_win32 = (HUB / "platform_win32.c").read_text(encoding="utf-8")
        vita_entry = (HUB.parent.parent / "vita/vita_engine_entry.c").read_text(encoding="utf-8")
        for label, src in (
            ("launcher.c", launcher),
            ("platform_linux.c", plat_linux),
            ("platform_win32.c", plat_win32),
            ("vita_engine_entry.c", vita_entry),
        ):
            self.assertIn("ah_resolve_xsystem35_modifier_game(", src, label)

        # Compile and run shared ah_match_xsystem35_modifier_game & ah_resolve_xsystem35_modifier_game from model.c
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_s35_detect_model"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(HUB),
                    str(HUB / "model.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
static void check_eq(const char *input, const char *expected)
{
    const char *got = ah_match_xsystem35_modifier_game(input);
    if (!expected) {
        assert(got == NULL);
    } else {
        assert(got != NULL && strcmp(got, expected) == 0);
    }
}
static void put_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}
int main(void)
{
    /* Exercise ah_resolve_xsystem35_modifier_game via marker, folder name, and ALD scan */
    assert(!mkdir("Marked", 0700));
    put_file("Marked/.alicehub-online-v1", "oudouyuusha\n");
    assert(!strcmp(ah_resolve_xsystem35_modifier_game("Marked"), "oudouyuusha"));
    assert(!mkdir("ScanDir", 0700));
    put_file("ScanDir/DALK_SA.ALD", "");
    assert(!strcmp(ah_resolve_xsystem35_modifier_game("ScanDir"), "dalk"));
    assert(!mkdir("Toushin2SP", 0700));
    assert(ah_resolve_xsystem35_modifier_game("Toushin2SP") == NULL);

    /* All 14 supported System 3.5 modifier games */
    check_eq("KichikuouRance", "kichikuou");
    check_eq("鬼畜王SA.ALD", "kichikuou");
    check_eq("Kaerunyo_Panyon", "kaerunyo");
    check_eq("Escalayer", "escalayer");
    check_eq("DOKI_SA.ALD", "escalayer");
    check_eq("Daiakuji", "daiakuji");
    check_eq("大恶司", "daiakuji");
    check_eq("Rance5D", "rance5d");
    check_eq("Tsumamigui", "tsumamigui");
    check_eq("妻みぐい", "tsumamigui");
    check_eq("Rance04", "rance04");
    check_eq("Rance4SA.ALD", "rance04");
    check_eq("兰斯4", "rance04");
    check_eq("Tsumamigui2", "tsumamigui2");
    check_eq("妻中蜜2", "tsumamigui2");
    check_eq("Toushin1", "toushin1");
    check_eq("TOUSHINSA.ALD", "toushin1");
    check_eq("闘神都市", "toushin1");
    check_eq("Toushin2", "toushin2");
    check_eq("TT2SA.ALD", "toushin2");
    check_eq("斗神都市II", "toushin2");
    check_eq("OnlyYouReCross", "onlyyourecross");
    check_eq("オンリーSA.ALD", "onlyyourecross");
    check_eq("PastelChime", "pastelchime");
    check_eq("ぱすてるSA.ALD", "pastelchime");
    check_eq("DALK", "dalk");
    check_eq("DALK_SA.ALD", "dalk");
    check_eq("OudouYuusha", "oudouyuusha");
    check_eq("王道勇者", "oudouyuusha");

    /* Sequels / spinoffs / unrelated titles MUST NOT false-match */
    check_eq("Rance41", NULL);
    check_eq("Rance 4.1", NULL);
    check_eq("兰斯4.2", NULL);
    check_eq("Rance4Opt", NULL);
    check_eq("Toushin2SP", NULL);
    check_eq("闘神都市II そして、それから", NULL);
    check_eq("闘神都市III", NULL);
    check_eq("PastelChimeContinue", NULL);
    check_eq("PastelChime3", NULL);
    check_eq("PaschaC++", NULL);
    check_eq("DALKGaiden", NULL);
    check_eq("DALK外伝", NULL);
    check_eq("KaeruAlice", NULL);
    check_eq("EscalayerReboot", NULL);
    check_eq("Tsumamigui3", NULL);
    check_eq("妻中蜜3", NULL);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

    def test_sys35_font_scale_persistence_launch_env_and_details(self):
        launcher = (HUB.parent / "launcher.c").read_text(encoding="utf-8")
        plat_linux = (HUB / "platform_linux.c").read_text(encoding="utf-8")
        plat_win32 = (HUB / "platform_win32.c").read_text(encoding="utf-8")
        details_c = (HUB / "details.c").read_text(encoding="utf-8")

        vita_entry = (HUB.parent.parent / "vita/vita_engine_entry.c").read_text(encoding="utf-8")
        for src in (launcher, plat_linux, plat_win32, vita_entry):
            self.assertIn("XSYS35_FONT_SCALE", src)
            self.assertIn("XSYS4_FONT_SCALE", src)
            self.assertIn("XSYS4_LETTER_SPACING", src)
            self.assertIn("XSYS4_LINE_SPACING", src)
            self.assertIn("XSYS4_OVERFLOW_GUARD", src)
            self.assertIn("hub_game_font_adj_get(", src)
            self.assertIn("hub_game_font_scale_get(", src)
        self.assertIn('setenv("ALICEHUB_GAME_DIR"', launcher)
        self.assertIn('"details.font_scale"', details_c)
        self.assertIn('hub_game_font_adj_set(dir, "default", &norm)', details_c)

        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_font_scale_model"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB),
                 str(HUB / "model.c"),
                 str(HUB / "instances.c"),
                 str(HUB / "fs_util.c"),
                 "-x", "c", "-", "-o", str(exe)],
                input=r"""
#include "model.h"
#include "instances.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put_file(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}

int main(void)
{
    assert(!mkdir("root", 0700));
    assert(!mkdir("root/xsystem35", 0700));
    assert(!mkdir("root/xsystem35/games", 0700));
    assert(!mkdir("root/xsystem35/games/Escalayer", 0700));
    put_file("root/xsystem35/games/Escalayer/DOKI_SA.ALD", "x");

    const char *dir = "root/xsystem35/games/Escalayer";
    char cfg_path[HUB_PATH_SIZE];
    snprintf(cfg_path, sizeof(cfg_path), "%s/" HUB_FONT_SCALE_SETTING, dir);

    /* Missing file defaults to 100 */
    assert(hub_game_font_scale_get(dir) == 100);
    assert(hub_game_font_scale_get(NULL) == 100);
    assert(hub_game_font_scale_get("root/nonexistent") == 100);

    /* Invalid content falls back to 100 */
    put_file(cfg_path, "abc\n");
    assert(hub_game_font_scale_get(dir) == 100);
    put_file(cfg_path, "120extra\n");
    assert(hub_game_font_scale_get(dir) == 100);

    /* Out-of-range disk values clamp to 75..160 */
    put_file(cfg_path, "20\n");
    assert(hub_game_font_scale_get(dir) == HUB_FONT_SCALE_MIN);
    put_file(cfg_path, "300\n");
    assert(hub_game_font_scale_get(dir) == HUB_FONT_SCALE_MAX);

    /* Setting non-default writes atomically and reads back */
    assert(hub_game_font_scale_set(dir, 130));
    assert(access(cfg_path, F_OK) == 0);
    assert(hub_game_font_scale_get(dir) == 130);

    /* Setting out-of-range clamps on write */
    assert(hub_game_font_scale_set(dir, 10));
    assert(hub_game_font_scale_get(dir) == HUB_FONT_SCALE_MIN);
    assert(hub_game_font_scale_set(dir, 999));
    assert(hub_game_font_scale_get(dir) == HUB_FONT_SCALE_MAX);

    /* Instance copy ignores .alicehub_font_scale and .alicehub_font_adj (and .tmp/.bak) */
    char tmp_path[HUB_PATH_SIZE], bak_path[HUB_PATH_SIZE];
    snprintf(tmp_path, sizeof(tmp_path), "%s/" HUB_FONT_SCALE_SETTING ".tmp", dir);
    snprintf(bak_path, sizeof(bak_path), "%s/" HUB_FONT_SCALE_SETTING ".bak", dir);
    put_file(tmp_path, "90\n");
    put_file(bak_path, "95\n");
    HubFontAdjustmentConfig src_adj = {130, 110, 115, false};
    assert(hub_game_font_adj_set(dir, "default", &src_adj));
    HubGame src;
    assert(hub_game_init(&src, HUB_XSYSTEM35, "Escalayer"));
    assert(hub_instance_copy("root", &src, "Escalayer-2", NULL) == HUB_INSTANCE_OK);
    const char *copy_dir = "root/xsystem35/games/Escalayer-2";
    char copy_cfg[HUB_PATH_SIZE], copy_adj[HUB_PATH_SIZE];
    snprintf(copy_cfg, sizeof(copy_cfg), "%s/" HUB_FONT_SCALE_SETTING, copy_dir);
    snprintf(copy_adj, sizeof(copy_adj), "%s/" HUB_FONT_ADJ_SETTING, copy_dir);
    assert(access(copy_cfg, F_OK) != 0);
    assert(access(copy_adj, F_OK) != 0);
    assert(hub_game_font_scale_get(copy_dir) == 100);
    HubFontAdjustmentConfig copy_got = hub_game_font_adj_get(copy_dir, "default");
    assert(hub_font_adj_is_default(&copy_got));
    HubFontAdjustmentConfig def_adj = hub_font_adj_defaults();
    assert(hub_game_font_adj_set(dir, "default", &def_adj));

    /* Setting default (100) removes file & .bak */
    assert(hub_game_font_scale_set(dir, 100));
    assert(access(cfg_path, F_OK) != 0);
    assert(access(bak_path, F_OK) != 0);
    assert(hub_game_font_scale_get(dir) == 100);
    assert(!hub_game_font_scale_set("root/nonexistent", 100));
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=tmp, check=True)

            # Real compiled C test of details.c: Font size / typography row appears for BOTH
            # HUB_XSYSTEM35 and HUB_XSYSTEM4 (Issue #445 Dohna Dohna), persists to
            # .alicehub_font_adj (+ .alicehub_font_scale) and syncs .alicehub-display.json.
            details_exe = Path(tmp) / "test_details_font_scale"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(HUB),
                 str(HUB / "model.c"),
                 str(HUB / "details.c"),
                 "-x", "c", "-", "-o", str(details_exe)],
                input=r"""
#include "hub.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static const HubScreen *screens[16];
static size_t screen_count = 0;
static char last_pushed[64] = {0};
static int pop_calls = 0;
static char captured_titles[16][64];
static char captured_subtitles[16][64];
static size_t captured_count = 0;

const char *hub_root(void) { return "root"; }
const char *hub_storage_label(void) { return "SD"; }
bool hub_register_screen(HubApp *app, const HubScreen *s) { (void)app; screens[screen_count++] = s; return true; }
const HubActionEntry *hub_action_entry(const HubApp *app, HubActionGroup g, const HubGame *game, size_t i) {
    (void)app; (void)g; (void)game; (void)i; return NULL;
}
bool hub_push(HubApp *app, const char *id, const HubGame *game) {
    (void)app; (void)game; snprintf(last_pushed, sizeof(last_pushed), "%s", id); return true;
}
bool hub_pop(HubApp *app) { (void)app; pop_calls++; return true; }
void hub_dialog(HubApp *app, const char *t, const char *d) { (void)app; (void)t; (void)d; }
void hub_launch(HubApp *app, const HubGame *g) { (void)app; (void)g; }
void hub_heading(HubApp *app, const char *t, const char *s) { (void)app; (void)t; (void)s; }
void hub_hints(HubApp *app, const char *a, const char *b, const char *c) { (void)app; (void)a; (void)b; (void)c; }
void hub_hints_extra(HubApp *app, const char *a, const char *b, const char *c, const char *d, bool p) {
    (void)app; (void)a; (void)b; (void)c; (void)d; (void)p;
}
bool hub_move_focus(size_t *focus, size_t count, size_t cols, size_t page, HubInput in) {
    (void)cols; (void)page;
    if (in == HUB_DOWN && *focus + 1 < count) { (*focus)++; return true; }
    if (in == HUB_UP && *focus > 0) { (*focus)--; return true; }
    return false;
}
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data) {
    (void)app; (void)focus;
    captured_count = count;
    for (size_t i = 0; i < count && i < 16; ++i) {
        HubItem it = items(data, i);
        snprintf(captured_titles[i], sizeof(captured_titles[i]), "%s", it.title ? it.title : "");
        snprintf(captured_subtitles[i], sizeof(captured_subtitles[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}
static const HubScreen *find_screen(const char *id)
{
    for (size_t i = 0; i < screen_count; ++i)
        if (!strcmp(screens[i]->id, id))
            return screens[i];
    return NULL;
}
static void write_text(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fputs(text, fp) >= 0 && !fclose(fp));
}
static void read_text(const char *path, char *out, size_t cap)
{
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    size_t n = fread(out, 1, cap - 1, fp);
    fclose(fp);
    out[n] = '\0';
}

int main(void)
{
    hub_language_apply(HUB_LANG_EN, 0);
    assert(!mkdir("root/xsystem4", 0700));
    assert(!mkdir("root/xsystem4/games", 0700));
    assert(!mkdir("root/xsystem4/games/DohnaDohna", 0700));
    assert(!mkdir("root/xsystem4/saves", 0700));
    assert(!mkdir("root/xsystem4/saves/DohnaDohna", 0700));
    assert(!mkdir("root/system3", 0700));
    assert(!mkdir("root/system3/games", 0700));
    assert(!mkdir("root/system3/games/Rance1", 0700));

    assert(hub_register_details_screen(NULL));
    const HubScreen *details = find_screen("details");
    const HubScreen *font_screen = find_screen("details.font_scale");
    assert(details != NULL && font_screen != NULL);

    /* System 3.5 shows Font size in the local-file group, before the game-tools rows */
    HubGame s35;
    assert(hub_game_init(&s35, HUB_XSYSTEM35, "Escalayer"));
    size_t focus = 0;
    hub_details_invalidate();
    details->draw(NULL, &focus, &s35);
    size_t font_idx = 999;
    for (size_t i = 0; i < captured_count; ++i) {
        if (!strcmp(captured_titles[i], "Font size"))
            font_idx = i;
    }
    assert(font_idx < captured_count);
    assert(!strcmp(captured_titles[font_idx - 1], "Text encoding"));
    assert(!strcmp(captured_titles[font_idx + 1], "Image upscaling"));
    assert(!strcmp(captured_subtitles[font_idx], "100%"));

    /* Confirming Font size row pushes details.font_scale */
    focus = font_idx;
    last_pushed[0] = '\0';
    assert(details->input(NULL, &focus, &s35, HUB_CONFIRM));
    assert(!strcmp(last_pushed, "details.font_scale"));

    /* Typography editor has 5 rows: Font size, Letter spacing, Line spacing, Overflow guard, Restore default */
    size_t fs_focus = 999;
    font_screen->draw(NULL, &fs_focus, &s35);
    assert(fs_focus == 0);
    assert(captured_count == 5);
    /* Step +5% six times (100 -> 130%) persists to .alicehub_font_adj and .alicehub_font_scale */
    for (int step = 0; step < 6; ++step)
        assert(font_screen->input(NULL, &fs_focus, &s35, HUB_RIGHT));
    assert(hub_game_font_scale_get("root/xsystem35/games/Escalayer") == 130);
    HubFontAdjustmentConfig s35_cfg = hub_game_font_adj_get("root/xsystem35/games/Escalayer", "default");
    assert(s35_cfg.font_scale_pct == 130);

    /* Redrawing details shows updated 130% */
    focus = 0;
    details->draw(NULL, &focus, &s35);
    assert(!strcmp(captured_subtitles[font_idx], "130%"));

    /* System 4 (Dohna Dohna) ALSO shows Font size row, reads legacy .alicehub-display.json,
       persists typography adjustments, and keeps .alicehub-display.json in sync! */
    write_text("root/xsystem4/saves/DohnaDohna/.alicehub-display.json",
               "{\"version\":1,\"font\":125,\"scrollbar\":175}\n");
    HubGame s4;
    assert(hub_game_init(&s4, HUB_XSYSTEM4, "DohnaDohna"));
    hub_details_invalidate();
    focus = 0;
    details->draw(NULL, &focus, &s4);
    size_t s4_font_idx = 999;
    for (size_t i = 0; i < captured_count; ++i) {
        if (!strcmp(captured_titles[i], "Font size"))
            s4_font_idx = i;
    }
    assert(s4_font_idx < captured_count);
    assert(!strcmp(captured_subtitles[s4_font_idx], "125%"));

    /* Adjust Font size (+5% -> 130%), Letter spacing (+5% -> 105%), Overflow guard (Off) */
    fs_focus = 0;
    assert(font_screen->input(NULL, &fs_focus, &s4, HUB_RIGHT));
    fs_focus = 1;
    assert(font_screen->input(NULL, &fs_focus, &s4, HUB_RIGHT));
    fs_focus = 3;
    assert(font_screen->input(NULL, &fs_focus, &s4, HUB_CONFIRM));

    HubFontAdjustmentConfig s4_cfg = hub_game_font_adj_get("root/xsystem4/games/DohnaDohna", "default");
    assert(s4_cfg.font_scale_pct == 130);
    assert(s4_cfg.letter_spacing_pct == 105);
    assert(s4_cfg.line_spacing_pct == 100);
    assert(s4_cfg.overflow_guard == false);
    char disp_buf[128];
    read_text("root/xsystem4/saves/DohnaDohna/.alicehub-display.json", disp_buf, sizeof(disp_buf));
    assert(strstr(disp_buf, "\"font\":130") != NULL);
    assert(strstr(disp_buf, "\"scrollbar\":175") != NULL);

    /* Details summary reflects custom typography */
    focus = 0;
    details->draw(NULL, &focus, &s4);
    assert(!strcmp(captured_subtitles[s4_font_idx], "130% · Custom"));

    /* HUB_ACTION resets everything back to default and syncs .alicehub-display.json font to 100 */
    assert(font_screen->input(NULL, &fs_focus, &s4, HUB_ACTION));
    s4_cfg = hub_game_font_adj_get("root/xsystem4/games/DohnaDohna", "default");
    assert(hub_font_adj_is_default(&s4_cfg));
    read_text("root/xsystem4/saves/DohnaDohna/.alicehub-display.json", disp_buf, sizeof(disp_buf));
    assert(strstr(disp_buf, "\"font\":100") != NULL);
    assert(strstr(disp_buf, "\"scrollbar\":175") != NULL);

    /* System 3 still does NOT show Font size row */
    HubGame s3;
    assert(hub_game_init(&s3, HUB_SYSTEM3, "Rance1"));
    hub_details_invalidate();
    details->draw(NULL, &focus, &s3);
    for (size_t i = 0; i < captured_count; ++i)
        assert(strcmp(captured_titles[i], "Font size") != 0);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(details_exe)], cwd=tmp, check=True)

            # Real compiled C test of runtime_menu_system4.c: main-menu Text scale (FONT_SCALE)
            # and Typography submenu stay in sync via .alicehub_font_adj so toggling overflow guard
            # after changing main-menu Text scale never reverts the font size.
            mock = Path(tmp) / "mock_inc"
            mock.mkdir()
            (mock / "SDL.h").write_text(
                "#pragma once\n"
                "#include <stddef.h>\n"
                "#include <stdint.h>\n"
                "#include <string.h>\n"
                "#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))\n"
                "static inline size_t SDL_strlcpy(char *d, const char *s, size_t n) {\n"
                "  size_t l = strlen(s); if (n) { size_t c = l < n - 1 ? l : n - 1; memcpy(d, s, c); d[c] = 0; } return l;\n"
                "}\n"
                "typedef struct SDL_Surface SDL_Surface;\n"
                "typedef struct SDL_Renderer SDL_Renderer;\n"
                "typedef struct SDL_Event { uint32_t type; } SDL_Event;\n",
                encoding="utf-8",
            )
            (mock / "mixer.h").write_text(
                "#pragma once\n#include <stdbool.h>\n"
                "#define MIXER_USER_MUTE_MASTER 1u\n#define MIXER_USER_MUTE_BGM 2u\n"
                "#define MIXER_USER_MUTE_SE 4u\n#define MIXER_USER_MUTE_VOICE 8u\n"
                "struct mixer_user_state { int master_pct, bgm_pct, se_pct, voice_pct; unsigned mute_mask; bool has_voice, dirty; };\n"
                "void mixer_get_user_volumes(struct mixer_user_state *out);\n"
                "void mixer_set_user_volumes(int m, int b, int s, int v, unsigned mask);\n",
                encoding="utf-8",
            )
            (mock / "quicksave.h").write_text(
                "#pragma once\n#include <stdbool.h>\n#include <stddef.h>\n"
                "#define QUICKSAVE_MAX_SLOTS 10\n"
                "char *quicksave_list_json(void);\n"
                "bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size);\n"
                "char *quicksave_delete_json(int slot);\n",
                encoding="utf-8",
            )
            (mock / "savedata.h").write_text(
                "#pragma once\n#include <stdbool.h>\n#include <stdio.h>\n"
                "FILE *atomic_save_open(const char *p, const char *m, char **t);\n"
                "bool atomic_save_commit(FILE *fp, const char *p, char *t, bool b);\n"
                "void atomic_save_abort(FILE *fp, char *t);\n",
                encoding="utf-8",
            )
            rm_exe = Path(tmp) / "test_runtime_menu4_font_sync"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(mock), "-I", str(HUB), "-I", str(ENGINE / "include"),
                 str(HUB / "runtime_menu_system4.c"),
                 str(HUB / "model.c"),
                 str(ENGINE / "src/cJSON.c"),
                 "-x", "c", "-", "-o", str(rm_exe)],
                input=r"""
#include "runtime_menu.h"
#include "runtime_menu_engines.h"
#include "model.h"
#include "mixer.h"
#include "modifier_api.h"
#include "quicksave.h"
#include "savedata.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static const SwitchMenu *captured_menu;
static int live_font = 100, live_sb = 100;
static char last_live_action[256];

bool switch_menu_poll(const SwitchMenu *menu, void *c) { (void)c; captured_menu = menu; return true; }
bool switch_menu_confirm_dialog(const SwitchMenu *m, void *c, const char *t, const char *ms, const char *o, const char *ca, bool *out) { (void)m;(void)c;(void)t;(void)ms;(void)o;(void)ca;(void)out; return true; }
bool switch_menu_info_dialog(const SwitchMenu *m, void *c, const char *t, const char *ms, const char *o) { (void)m;(void)c;(void)t;(void)ms;(void)o; return true; }
bool switch_menu_capture(const SwitchMenu *m, void *c, char *f, size_t s) { (void)m;(void)c;(void)f;(void)s; return true; }
bool gfx_switch_menu_present(void *c, SDL_Surface *p) { (void)c;(void)p; return true; }
bool gfx_switch_menu_capture(void *c, const char *p) { (void)c;(void)p; return true; }
FILE *atomic_save_open(const char *p, const char *m, char **t) { (void)p;(void)m;(void)t; return NULL; }
bool atomic_save_commit(FILE *fp, const char *p, char *t, bool b) { (void)fp;(void)p;(void)t;(void)b; return false; }
void atomic_save_abort(FILE *fp, char *t) { (void)fp;(void)t; }

const char *modifier_api_current_game(void) { return "dohnadohna"; }
bool modifier_api_has_streamer_mode(void) { return false; }
bool modifier_api_get_ctrl_skip(void) { return false; }
void modifier_api_set_ctrl_skip(bool v) { (void)v; }
bool modifier_api_is_movie_playing(void) { return false; }
void modifier_api_restart_game(void) {}
void modifier_api_quit_game(void) {}
int modifier_api_get_font_scale(void) { return live_font; }
int modifier_api_get_scrollbar_scale(void) { return live_sb; }
void modifier_api_set_ui_scale(int f, int s) { live_font = f; live_sb = s; }
int modifier_api_get_game_speed(void) { return 100; }
void modifier_api_set_game_speed(int pct) { (void)pct; }
void modifier_api_reload_upscaler(void) {}
void mixer_get_user_volumes(struct mixer_user_state *out) { memset(out, 0, sizeof(*out)); out->master_pct = 100; }
void mixer_set_user_volumes(int m, int b, int s, int v, unsigned mask) { (void)m;(void)b;(void)s;(void)v;(void)mask; }
char *quicksave_list_json(void) { return NULL; }
bool quicksave_enqueue_async(bool is_load, int slot, char *err_buf, size_t err_size) { (void)is_load;(void)slot;(void)err_buf;(void)err_size; return false; }
char *quicksave_delete_json(int slot) { (void)slot; return NULL; }
char *modifier_api_get_live_state_json(void) { return NULL; }
int modifier_api_get_game_lock_mask(const char *g) { (void)g; return 0; }
void modifier_api_set_game_lock_mask(const char *g, int m) { (void)g;(void)m; }
void modifier_api_apply_live_action(const char *json) { snprintf(last_live_action, sizeof(last_live_action), "%s", json ? json : ""); }

int main(void)
{
    const char *gdir = "root/xsystem4/games/DohnaDohna";
    assert(setenv("ALICEHUB_GAME_DIR", gdir, 1) == 0);
    /* Start with 120% saved in Typography */
    HubFontAdjustmentConfig init_cfg = {120, 100, 100, true};
    assert(hub_game_font_adj_set(gdir, "default", &init_cfg));
    live_font = 120;

    switch_menu4_poll();
    assert(captured_menu != NULL);

    /* Main menu Text scale steps +5% (120 -> 125) and syncs .alicehub_font_adj */
    SwitchMenuRow main_rows[SWITCH_MENU_ROWS];
    size_t mn = captured_menu->options(NULL, false, main_rows);
    int font_action = -1;
    for (size_t i = 0; i < mn; ++i) {
        if (strstr(main_rows[i].label, "Text scale"))
            font_action = main_rows[i].action;
    }
    assert(font_action >= 0);
    char status[SWITCH_MENU_STATUS] = {0};
    captured_menu->activate(NULL, font_action, +1, status);
    assert(live_font == 125);
    HubFontAdjustmentConfig after_main = hub_game_font_adj_get(gdir, "default");
    assert(after_main.font_scale_pct == 125);

    /* Reopen menu, enter Typography page, toggle Overflow guard -> must keep 125% (never revert to 120%)! */
    switch_menu4_poll();
    SwitchMenuRow typo_rows[SWITCH_MENU_ROWS];
    size_t tn = captured_menu->page_options(NULL, SWITCH_MENU_PAGE_TYPOGRAPHY, typo_rows);
    assert(tn == 5);
    assert(!strcmp(typo_rows[0].value, "125%"));
    captured_menu->activate(NULL, typo_rows[3].action, +1, status); /* Overflow guard Off */
    assert(live_font == 125);
    assert(strstr(last_live_action, "\"fontScalePct\":125") != NULL);
    assert(strstr(last_live_action, "\"overflowGuard\":false") != NULL);
    HubFontAdjustmentConfig after_typo = hub_game_font_adj_get(gdir, "default");
    assert(after_typo.font_scale_pct == 125 && after_typo.overflow_guard == false);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(rm_exe)], cwd=tmp, check=True)


class SwitchAllCgSavesTest(unittest.TestCase):
    def test_allcg_manifest_slug_extract_import_and_consent_gate(self):
        import hashlib
        import json

        def make_raw_zip(entries):
            local = bytearray()
            central = bytearray()
            for name_bytes, data, flags, ext_attr in entries:
                crc = zlib.crc32(data) & 0xFFFFFFFF
                central += struct.pack(
                    "<4s6H3I5H2I",
                    b"PK\x01\x02", 0x0314, 20, flags, 0, 0, 0,
                    crc, len(data), len(data), len(name_bytes), 0, 0, 0, 0, ext_attr, len(local),
                ) + name_bytes
                local += struct.pack(
                    "<4s5H3I2H",
                    b"PK\x03\x04", 20, flags, 0, 0, 0,
                    crc, len(data), len(data), len(name_bytes), 0,
                ) + name_bytes + data
            return bytes(
                local + central + struct.pack(
                    "<4s4H2IH", b"PK\x05\x06", 0, 0, len(entries), len(entries),
                    len(central), len(local), 0,
                )
            )

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            inc = root / "online_catalog.inc"
            subprocess.run(
                ["python3", str(HUB / "generate_online_catalog.py"), str(REPO), str(inc)],
                check=True,
            )

            # Build ZIP fixtures:
            # 1) Valid flat UTF-8 ZIP (Japanese + ASCII)
            valid_zip = root / "valid.zip"
            with zipfile.ZipFile(valid_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("AFCGMode.asd", b"ALLCG-NEW-DATA")
                zf.writestr("Collection.asd", b"COLLECTION-NEW-DATA")
                zf.writestr("システム共通データ.asd", b"JP-UTF8-SAVE-DATA")
            valid_bytes = valid_zip.read_bytes()
            valid_sha = hashlib.sha256(valid_bytes).hexdigest()

            # 2) Unsafe traversal ZIP (../escape.asd)
            traversal_zip = root / "traversal.zip"
            traversal_zip.write_bytes(make_raw_zip([
                (b"../escape.asd", b"evil", 0x0800, 0o100644 << 16),
            ]))

            # 3) Unsafe absolute path ZIP (/abs.asd)
            abs_zip = root / "abs.zip"
            abs_zip.write_bytes(make_raw_zip([
                (b"/abs.asd", b"evil", 0x0800, 0o100644 << 16),
            ]))

            # 4) Unsafe backslash traversal ZIP (..\\win.asd)
            bs_zip = root / "backslash.zip"
            bs_zip.write_bytes(make_raw_zip([
                (b"..\\win.asd", b"evil", 0x0800, 0o100644 << 16),
            ]))

            # 5) Symlink ZIP
            symlink_zip = root / "symlink.zip"
            symlink_zip.write_bytes(make_raw_zip([
                (b"link.asd", b"/etc/passwd", 0x0800, 0o120777 << 16),
            ]))

            # 6) Empty ZIP (0 files)
            empty_zip = root / "empty.zip"
            with zipfile.ZipFile(empty_zip, "w"):
                pass

            manifest = {
                "version": 1,
                "updatedAt": "2026-12-16T09:19:33Z",
                "count": 2,
                "totalBytes": len(valid_bytes) * 2,
                "packs": [
                    {
                        "gameId": "dohnadohna",
                        "engine": "system4",
                        "key": "dohnadohna.zip",
                        "size": len(valid_bytes),
                        "sha256": valid_sha.upper(),
                        "fileCount": 3,
                        "files": ["AFCGMode.asd", "Collection.asd", "システム共通データ.asd"],
                        "source": "2DFan",
                    },
                    {
                        "gameId": "escalayer_reboot",
                        "engine": "system4",
                        "key": "escalayerreboot.zip",
                        "size": len(valid_bytes),
                        "sha256": valid_sha,
                        "fileCount": 3,
                        "source": "2DFan",
                    },
                ],
            }
            (root / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")

            pkg = subprocess.run(
                ["pkg-config", "--cflags", "--libs", "libarchive"],
                check=True, capture_output=True, text=True,
            )
            exe = root / "test_allcg"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(root), "-I", str(HUB),
                    "-I", str(REPO / "linux-desktop/core"),
                    "-I", str(ENGINE / "include"), "-I", str(SYS4 / "include"),
                    str(HUB / "allcg_saves.c"),
                    str(HUB / "save_store.c"),
                    str(HUB / "model.c"),
                    str(HUB / "fs_util.c"),
                    str(HUB / "mods_catalog.c"),
                    str(HUB / "install_transaction.c"),
                    str(HUB / "online_manifest.c"),
                    str(ENGINE / "src/cJSON.c"),
                    str(REPO / "linux-desktop/core/desktop_shim.c"),
                    "-x", "c", "-", "-o", str(exe),
                    *shlex.split(pkg.stdout), "-lpthread",
                ],
                input=r"""
#include "allcg_saves.h"
#include "desktop_core.h"
#include "save_store.h"
#include "savedata.h"

#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static char g_root[512];
static char g_manifest_path[512];
static char g_zip_path[512];
static int g_fetch_json_calls = 0;
static int g_fetch_verified_calls = 0;

const char *hub_root(void) { return g_root; }
bool x4ss_is_container_file(const char *path) { (void)path; return false; }
bool savedata_export_pc_file_with_ain(const char *src, const char *dst, const char *ain) {
    (void)src; (void)dst; (void)ain;
    return false;
}

static char *read_all_file(const char *path, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (sz < 0) { fclose(fp); return NULL; }
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { fclose(fp); return NULL; }
    size_t n = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

bool online_fetch_json(const char *id, const char *key, size_t limit, char **json, OnlineTransfer *transfer)
{
    (void)limit; (void)transfer;
    ++g_fetch_json_calls;
    assert(!strcmp(id, "allcgsaves"));
    assert(key == NULL);
    *json = read_all_file(g_manifest_path, NULL);
    return *json != NULL;
}

bool online_fetch_verified_to(const char *id, const OnlineEntry *entry, const char *path, OnlineTransfer *transfer)
{
    (void)transfer;
    ++g_fetch_verified_calls;
    assert(!strcmp(id, "allcgsaves"));
    assert(entry && entry->key && !strcmp(entry->key, "dohnadohna.zip"));
    size_t len = 0;
    char *data = read_all_file(g_zip_path, &len);
    assert(data && len == entry->size);
    FILE *out = fopen(path, "wb");
    assert(out && fwrite(data, 1, len, out) == len && !fclose(out));
    free(data);
    return true;
}

static void write_file(const char *path, const char *content)
{
    FILE *fp = fopen(path, "wb");
    assert(fp);
    assert(fwrite(content, 1, strlen(content), fp) == strlen(content));
    assert(!fclose(fp));
}

static void assert_file_eq(const char *path, const char *expected)
{
    size_t len = 0;
    char *got = read_all_file(path, &len);
    assert(got != NULL);
    assert(len == strlen(expected));
    assert(memcmp(got, expected, len) == 0);
    free(got);
}

static int count_entries(const char *dir_path, char first_name[256])
{
    DIR *d = opendir(dir_path);
    if (!d) return -1;
    int count = 0;
    if (first_name) first_name[0] = '\0';
    for (struct dirent *e; (e = readdir(d));) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (first_name && !first_name[0])
            snprintf(first_name, 256, "%s", e->d_name);
        ++count;
    }
    closedir(d);
    return count;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const char *tmp = argv[1];
    snprintf(g_root, sizeof(g_root), "%s/sd", tmp);
    snprintf(g_manifest_path, sizeof(g_manifest_path), "%s/manifest.json", tmp);
    snprintf(g_zip_path, sizeof(g_zip_path), "%s/valid.zip", tmp);

    assert(!mkdir(g_root, 0700));
    char path[2048];

    /* 1. Manifest parsing: valid + rejection of unsafe keys, bad sha256, bad sizes */
    char *manifest_json = read_all_file(g_manifest_path, NULL);
    assert(manifest_json != NULL);
    HubAllCgPack *packs = NULL;
    size_t count = 0;
    assert(hub_allcg_parse_manifest(manifest_json, &packs, &count));
    assert(count == 2);
    assert(!strcmp(packs[0].game_id, "dohnadohna"));
    assert(!strcmp(packs[0].engine, "system4"));
    assert(!strcmp(packs[0].key, "dohnadohna.zip"));
    assert(packs[0].file_count == 3);
    assert(!strcmp(packs[0].source, "2DFan"));
    assert(!strcmp(packs[1].game_id, "escalayerreboot"));
    free(packs);
    free(manifest_json);

    const char *sha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    const char *bad_manifests[] = {
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"../evil.zip\",\"size\":10,\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"sub/evil.zip\",\"size\":10,\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"a\\\\b.zip\",\"size\":10,\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"a..b.zip\",\"size\":10,\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"ok.zip\",\"size\":10,\"sha256\":\"tooshort\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"ok.zip\",\"size\":10,\"sha256\":\"zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"ok.zip\",\"size\":0,\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}",
        "{\"packs\":[{\"gameId\":\"x\",\"key\":\"ok.zip\",\"size\":67108865,\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}",
    };
    (void)sha;
    for (size_t i = 0; i < sizeof(bad_manifests) / sizeof(*bad_manifests); ++i) {
        packs = NULL; count = 0;
        assert(!hub_allcg_parse_manifest(bad_manifests[i], &packs, &count));
        assert(packs == NULL && count == 0);
    }

    /* 2. Slug resolution across online marker, catalog aliases, Chinese titles, mods_game, clones */
    snprintf(path, sizeof(path), "%s/xsystem4", g_root); assert(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/xsystem4/games", g_root); assert(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/xsystem4/games/CustomMarked", g_root); assert(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/xsystem4/games/CustomMarked/.alicehub-online-v1", g_root);
    write_file(path, "edoranze\n");
    snprintf(path, sizeof(path), "%s/xsystem4/games/RenamedEvenicle", g_root); assert(!mkdir(path, 0700));
    snprintf(path, sizeof(path), "%s/xsystem4/games/RenamedEvenicle/Evenicle.ain", g_root);
    write_file(path, "AIN");
    snprintf(path, sizeof(path), "%s/xsystem4/games/DohnaDohna", g_root); assert(!mkdir(path, 0700));

    HubGame g;
    char slug[64];
    assert(hub_game_init(&g, HUB_XSYSTEM4, "CustomMarked"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "edoranze"));
    assert(hub_game_init(&g, HUB_XSYSTEM4, "RenamedEvenicle"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "evenicle"));
    assert(hub_game_init(&g, HUB_XSYSTEM4, "DohnaDohna"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "dohnadohna"));
    assert(hub_game_init(&g, HUB_XSYSTEM4, "escalayer_reboot"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "escalayerreboot"));
    assert(hub_game_init(&g, HUB_XSYSTEM4, "夏娃年代记"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "evenicle"));
    assert(hub_game_init(&g, HUB_XSYSTEM35, "Rance04"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "rance04"));
    assert(hub_game_init(&g, HUB_XSYSTEM4, "战国兰斯"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "sengokurance"));
    assert(hub_game_init(&g, HUB_XSYSTEM4, "Evenicle-1"));
    assert(hub_allcg_resolve_game_slug(&g, g_root, slug, sizeof(slug)) && !strcmp(slug, "evenicle"));

    /* 3. ZIP extraction: valid UTF-8 flat ZIP & strict rejection of unsafe ZIPs */
    char out_dir[512], err[160];
    int extracted = 0;
    snprintf(out_dir, sizeof(out_dir), "%s/ext_ok", tmp);
    assert(hub_allcg_extract_zip_to_dir(g_zip_path, out_dir, &extracted, err, sizeof(err)));
    assert(extracted == 3);
    snprintf(path, sizeof(path), "%s/AFCGMode.asd", out_dir);
    assert_file_eq(path, "ALLCG-NEW-DATA");
    snprintf(path, sizeof(path), "%s/システム共通データ.asd", out_dir);
    assert_file_eq(path, "JP-UTF8-SAVE-DATA");

    const char *bad_zips[] = {"traversal.zip", "abs.zip", "backslash.zip", "symlink.zip", "empty.zip"};
    for (size_t i = 0; i < sizeof(bad_zips) / sizeof(*bad_zips); ++i) {
        char zpath[512], dpath[512];
        snprintf(zpath, sizeof(zpath), "%s/%s", tmp, bad_zips[i]);
        snprintf(dpath, sizeof(dpath), "%s/ext_bad_%zu", tmp, i);
        extracted = 99;
        assert(!hub_allcg_extract_zip_to_dir(zpath, dpath, &extracted, err, sizeof(err)));
        assert(err[0] != '\0');
    }
    snprintf(path, sizeof(path), "%s/escape.asd", tmp);
    struct stat st;
    assert(lstat(path, &st) != 0);

    /* 4. hub_save_import_from_dir: auto-backup + merge preserving 01.asd and untouched Import/ */
    HubGame dohna;
    assert(hub_game_init(&dohna, HUB_XSYSTEM4, "DohnaDohna"));
    char save_dir[HUB_PATH_SIZE], mgr_dir[HUB_PATH_SIZE];
    assert(hub_game_save_path(g_root, &dohna, save_dir));
    assert(hub_game_save_manager_path(g_root, &dohna, mgr_dir));
    snprintf(path, sizeof(path), "%s/xsystem4/saves", g_root); assert(!mkdir(path, 0700));
    assert(!mkdir(save_dir, 0700));
    snprintf(path, sizeof(path), "%s/01.asd", save_dir); write_file(path, "USER-PROGRESS");
    snprintf(path, sizeof(path), "%s/AFCGMode.asd", save_dir); write_file(path, "OLD-CG");

    HubSaveResult sres;
    atomic_bool cancel = false;
    assert(hub_save_run(g_root, &dohna, HUB_SAVE_PREPARE, &cancel, &sres));
    snprintf(path, sizeof(path), "%s/Import/keepme.txt", mgr_dir); write_file(path, "USER-IMPORT");

    assert(hub_save_import_from_dir(g_root, &dohna, out_dir, &cancel, &sres));
    assert(sres.copied == 3);
    snprintf(path, sizeof(path), "%s/01.asd", save_dir); assert_file_eq(path, "USER-PROGRESS");
    snprintf(path, sizeof(path), "%s/AFCGMode.asd", save_dir); assert_file_eq(path, "ALLCG-NEW-DATA");
    snprintf(path, sizeof(path), "%s/Collection.asd", save_dir); assert_file_eq(path, "COLLECTION-NEW-DATA");
    snprintf(path, sizeof(path), "%s/Import/keepme.txt", mgr_dir); assert_file_eq(path, "USER-IMPORT");

    char backups_dir[1024], first_bak[256];
    snprintf(backups_dir, sizeof(backups_dir), "%s/Backups", mgr_dir);
    assert(count_entries(backups_dir, first_bak) == 1);
    snprintf(path, sizeof(path), "%s/%s/01.asd", backups_dir, first_bak); assert_file_eq(path, "USER-PROGRESS");
    snprintf(path, sizeof(path), "%s/%s/AFCGMode.asd", backups_dir, first_bak); assert_file_eq(path, "OLD-CG");

    /* 5. Online consent gate + desktop C ABI + end-to-end hub_allcg_install_pack */
    alicehub_desktop_set_online_consent(false);
    HubAllCgPack found = {0};
    OnlineTransfer t = {0};
    assert(!hub_allcg_fetch_catalog(&t, true));
    assert(!hub_allcg_find_pack_for_game(&dohna, g_root, &found, &t));
    assert(g_fetch_json_calls == 0);

    DesktopAllCgInfo dinfo = {0};
    DesktopAllCgInstallResult dres = {0};
    assert(!alicehub_desktop_allcg_lookup(g_root, HUB_XSYSTEM4, "DohnaDohna", &dinfo));
    assert(!dinfo.available && strstr(dinfo.error, "disabled") != NULL);
    assert(!alicehub_desktop_allcg_install(g_root, HUB_XSYSTEM4, "DohnaDohna", &cancel, &dres));
    assert(!dres.ok && strstr(dres.message, "disabled") != NULL);
    assert(g_fetch_json_calls == 0 && g_fetch_verified_calls == 0);

    /* Enable consent -> lookup hits network once, then cache; install merges & auto-backs up */
    alicehub_desktop_set_online_consent(true);
    assert(alicehub_desktop_allcg_lookup(g_root, HUB_XSYSTEM4, "DohnaDohna", &dinfo));
    assert(dinfo.available && dinfo.file_count == 3 && !strcmp(dinfo.game_id, "dohnadohna"));
    assert(!strcmp(dinfo.source, "2DFan"));
    assert(g_fetch_json_calls == 1);

    /* Second lookup uses 5-min in-memory cache */
    assert(hub_allcg_find_pack_for_game(&dohna, g_root, &found, &t));
    assert(g_fetch_json_calls == 1);

    /* Engine mismatch is rejected */
    HubGame wrong_engine;
    assert(hub_game_init(&wrong_engine, HUB_SYSTEM3, "DohnaDohna"));
    assert(!hub_allcg_find_pack_for_game(&wrong_engine, g_root, &found, &t));

    /* Reset AFCGMode.asd to verify desktop_allcg_install end-to-end */
    snprintf(path, sizeof(path), "%s/AFCGMode.asd", save_dir); write_file(path, "PRE-INSTALL");
    assert(alicehub_desktop_allcg_install(g_root, HUB_XSYSTEM4, "DohnaDohna", &cancel, &dres));
    assert(dres.ok && dres.file_count == 3);
    assert(g_fetch_verified_calls == 1);
    snprintf(path, sizeof(path), "%s/01.asd", save_dir); assert_file_eq(path, "USER-PROGRESS");
    snprintf(path, sizeof(path), "%s/AFCGMode.asd", save_dir); assert_file_eq(path, "ALLCG-NEW-DATA");
    snprintf(path, sizeof(path), "%s/システム共通データ.asd", save_dir); assert_file_eq(path, "JP-UTF8-SAVE-DATA");

    /* Verify temp dir cleaned up and disk cache persisted */
    snprintf(path, sizeof(path), "%s/.online-v1", g_root);
    char cache_name[256] = "";
    assert(count_entries(path, cache_name) == 1);
    assert(!strcmp(cache_name, "allcgsaves_manifest.json"));

    /* Revoking consent immediately blocks lookup & install even after cache was populated */
    alicehub_desktop_set_online_consent(false);
    assert(!hub_allcg_find_pack_for_game(&dohna, g_root, &found, &t));
    int out_files = 0;
    assert(!hub_allcg_install_pack(g_root, &dohna, &found, &t, &out_files, err, sizeof(err)));
    assert(g_fetch_verified_calls == 1);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe), tmp], cwd=tmp, check=True)

    def test_save_manager_allcg_ui_flow_and_consent_gate(self):
        import hashlib
        import json

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            inc = root / "online_catalog.inc"
            subprocess.run(
                ["python3", str(HUB / "generate_online_catalog.py"), str(REPO), str(inc)],
                check=True,
            )
            valid_zip = root / "dohnadohna.zip"
            with zipfile.ZipFile(valid_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("AFCGMode.asd", b"ALLCG-UI-NEW")
                zf.writestr("Collection.asd", b"COLLECTION-UI-NEW")
            zip_bytes = valid_zip.read_bytes()
            manifest = {
                "version": 1,
                "count": 1,
                "packs": [{
                    "gameId": "dohnadohna",
                    "engine": "system4",
                    "key": "dohnadohna.zip",
                    "size": len(zip_bytes),
                    "sha256": hashlib.sha256(zip_bytes).hexdigest(),
                    "fileCount": 2,
                    "source": "2DFan",
                }],
            }
            (root / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")

            pkg = subprocess.run(
                ["pkg-config", "--cflags", "--libs", "libarchive"],
                check=True, capture_output=True, text=True,
            )
            exe = root / "test_save_manager_ui"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(root), "-I", str(HUB),
                    "-I", str(ENGINE / "include"), "-I", str(SYS4 / "include"),
                    str(HUB / "save_manager.c"),
                    str(HUB / "allcg_saves.c"),
                    str(HUB / "save_store.c"),
                    str(HUB / "model.c"),
                    str(HUB / "fs_util.c"),
                    str(HUB / "mods_catalog.c"),
                    str(HUB / "install_transaction.c"),
                    str(HUB / "online_manifest.c"),
                    str(HUB / "progress.c"),
                    str(ENGINE / "src/cJSON.c"),
                    "-x", "c", "-", "-o", str(exe),
                    *shlex.split(pkg.stdout), "-lpthread",
                ],
                input=r"""
#include "allcg_saves.h"
#include "hub.h"
#include "online_download.h"
#include "platform.h"
#include "save_store.h"
#include "savedata.h"

#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

void hub_register_save_manager(HubApp *app);

static char g_root[512], g_manifest[512], g_zip[512];
static atomic_bool g_online_consent;
static atomic_int g_fetch_calls, g_dl_calls;

const char *hub_root(void) { return g_root; }
const char *hub_storage_label(void) { return "SD"; }
uint64_t hub_monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}
bool hub_online_access_enabled(void) { return atomic_load(&g_online_consent); }
bool hub_online_worker_busy(void) { return false; }
bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
bool hub_https_ready(void) { return true; }
void hub_exit_lock(void) {}
void hub_exit_unlock(void) {}
void hub_lifecycle_register(HubLifecycleNode *n, HubLifecycleCallback cb, void *ctx) { (void)n;(void)cb;(void)ctx; }
void hub_lifecycle_unregister(HubLifecycleNode *n) { (void)n; }
bool x4ss_is_container_file(const char *p) { (void)p; return false; }
bool savedata_export_pc_file_with_ain(const char *a, const char *b, const char *c) { (void)a;(void)b;(void)c; return false; }

static char *slurp(const char *path, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    char *buf = malloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

bool online_fetch_json(const char *id, const char *key, size_t limit, char **json, OnlineTransfer *t)
{
    (void)id; (void)key; (void)limit; (void)t;
    atomic_fetch_add(&g_fetch_calls, 1);
    *json = slurp(g_manifest, NULL);
    return *json != NULL;
}

bool online_fetch_verified_to(const char *id, const OnlineEntry *entry, const char *path, OnlineTransfer *t)
{
    (void)id; (void)t;
    atomic_fetch_add(&g_dl_calls, 1);
    size_t n = 0;
    char *data = slurp(g_zip, &n);
    assert(data && n == entry->size);
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(data, 1, n, fp) == n && !fclose(fp));
    free(data);
    return true;
}

/* Minimal HubApp UI mock */
static const HubScreen *g_screens[8];
static size_t g_screen_count;
static size_t g_list_count;
static char g_titles[16][128], g_subs[16][160];
static char g_pushed[64], g_dialog_title[128], g_dialog_detail[256];
static char g_empty_title[160], g_empty_detail[256];
static int g_pops;

bool hub_register_screen(HubApp *app, const HubScreen *s) { (void)app; g_screens[g_screen_count++] = s; return true; }
bool hub_register_action(HubApp *app, HubActionGroup g, const HubActionEntry *e) { (void)app;(void)g;(void)e; return true; }
bool hub_push(HubApp *app, const char *id, const HubGame *g) { (void)app;(void)g; snprintf(g_pushed, sizeof(g_pushed), "%s", id); return true; }
bool hub_pop(HubApp *app) { (void)app; ++g_pops; return true; }
void hub_wait_for_release(HubApp *app) { (void)app; }
void hub_dialog(HubApp *app, const char *title, const char *detail) {
    (void)app;
    snprintf(g_dialog_title, sizeof(g_dialog_title), "%s", title ? title : "");
    snprintf(g_dialog_detail, sizeof(g_dialog_detail), "%s", detail ? detail : "");
}
void hub_toast(HubApp *app, const char *msg) { (void)app; (void)msg; }
const HubLibrary *hub_library(const HubApp *app) { (void)app; static HubLibrary empty; return &empty; }
void hub_heading(HubApp *app, const char *t, const char *s) { (void)app;(void)t;(void)s; }
void hub_hints(HubApp *app, const char *a, const char *b, const char *c) { (void)app;(void)a;(void)b;(void)c; }
void hub_hints_extra(HubApp *app, const char *a, const char *b, const char *c, const char *d, bool p) { (void)app;(void)a;(void)b;(void)c;(void)d;(void)p; }
void hub_empty(HubApp *app, const char *t, const char *d) {
    (void)app;
    snprintf(g_empty_title, sizeof(g_empty_title), "%s", t ? t : "");
    snprintf(g_empty_detail, sizeof(g_empty_detail), "%s", d ? d : "");
}
bool hub_move_focus(size_t *f, size_t count, size_t cols, size_t page, HubInput in) {
    (void)cols; (void)page;
    if (in == HUB_DOWN && *f + 1 < count) { (*f)++; return true; }
    if (in == HUB_UP && *f > 0) { (*f)--; return true; }
    return false;
}
void hub_list(HubApp *app, size_t count, size_t focus, HubItems items, const void *data) {
    (void)app; (void)focus;
    g_list_count = count;
    for (size_t i = 0; i < count && i < 16; ++i) {
        HubItem it = items(data, i);
        snprintf(g_titles[i], sizeof(g_titles[i]), "%s", it.title ? it.title : "");
        snprintf(g_subs[i], sizeof(g_subs[i]), "%s", it.subtitle ? it.subtitle : "");
    }
}

static const HubScreen *find_screen(const char *id) {
    for (size_t i = 0; i < g_screen_count; ++i)
        if (!strcmp(g_screens[i]->id, id)) return g_screens[i];
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(g_root, sizeof(g_root), "%s/sd", argv[1]);
    snprintf(g_manifest, sizeof(g_manifest), "%s/manifest.json", argv[1]);
    snprintf(g_zip, sizeof(g_zip), "%s/dohnadohna.zip", argv[1]);
    char p[1024];
    assert(!mkdir(g_root, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/games", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/games/DohnaDohna", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/01.asd", g_root);
    FILE *fp = fopen(p, "wb"); assert(fp && fputs("KEEP-01", fp) >= 0 && !fclose(fp));

    hub_language_apply(HUB_LANG_EN, 0);
    hub_register_save_manager(NULL);
    const HubScreen *mgr = find_screen("saves.manager");
    const HubScreen *bks = find_screen("saves.backups");
    const HubScreen *cfm = find_screen("saves.confirm");
    assert(mgr && bks && cfm);

    HubGame dohna;
    assert(hub_game_init(&dohna, HUB_XSYSTEM4, "DohnaDohna"));

    const size_t base_rows = HUB_SAVE_OP_COUNT + 1; /* + Manage backups */

    /* Consent OFF: no All-CG row, zero network calls */
    atomic_store(&g_online_consent, false);
    size_t focus = 0;
    mgr->draw(NULL, &focus, &dohna);
    assert(g_list_count == base_rows);
    assert(!strcmp(g_titles[HUB_SAVE_OP_COUNT], "Manage backups"));
    assert(atomic_load(&g_fetch_calls) == 0);

    /* Consent ON: background lookup discovers pack and adds row */
    atomic_store(&g_online_consent, true);
    for (int i = 0; i < 100 && g_list_count == base_rows; ++i) {
        mgr->draw(NULL, &focus, &dohna);
        if (g_list_count == base_rows)
            usleep(10000);
    }
    assert(g_list_count == base_rows + 1);
    assert(!strcmp(g_titles[base_rows], "Online All-CG Saves"));
    assert(strstr(g_subs[base_rows], "2 files") != NULL);
    assert(strstr(g_subs[base_rows], "2DFan") != NULL);

    /* Selecting All-CG row pushes saves.confirm with details */
    focus = base_rows;
    g_pushed[0] = '\0';
    assert(mgr->input(NULL, &focus, &dohna, HUB_CONFIRM));
    assert(!strcmp(g_pushed, "saves.confirm"));
    cfm->draw(NULL, &focus, &dohna);
    assert(strstr(g_empty_title, "2 files") != NULL && strstr(g_empty_title, "2DFan") != NULL);
    assert(strstr(g_empty_detail, "backed up") != NULL);

    /* Confirming runs background install, auto-backs up and merges saves */
    g_dialog_detail[0] = '\0';
    assert(cfm->input(NULL, &focus, &dohna, HUB_CONFIRM));
    assert(g_pops == 1);
    for (int i = 0; i < 200 && !g_dialog_detail[0]; ++i) {
        mgr->draw(NULL, &focus, &dohna);
        if (!g_dialog_detail[0])
            usleep(10000);
    }
    assert(strstr(g_dialog_detail, "Installed 2 All-CG save files") != NULL);
    assert(atomic_load(&g_dl_calls) == 1);

    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/01.asd", g_root);
    char *keep = slurp(p, NULL);
    assert(keep && !strcmp(keep, "KEEP-01"));
    free(keep);
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/AFCGMode.asd", g_root);
    char *cg = slurp(p, NULL);
    assert(cg && !strcmp(cg, "ALLCG-UI-NEW"));
    free(cg);

    /* Manage backups sub-screen lists auto-created backup, restores it, and deletes a backup */
    focus = HUB_SAVE_OP_COUNT;
    g_pushed[0] = '\0';
    assert(mgr->input(NULL, &focus, &dohna, HUB_CONFIRM));
    assert(!strcmp(g_pushed, "saves.backups"));
    size_t bfocus = 0;
    bks->draw(NULL, &bfocus, &dohna);
    assert(g_list_count == 1);
    assert(strncmp(g_titles[0], "SaveData-", 9) == 0);

    /* Restore specific backup via saves.backups -> saves.confirm */
    g_pushed[0] = '\0';
    assert(bks->input(NULL, &bfocus, &dohna, HUB_CONFIRM));
    assert(!strcmp(g_pushed, "saves.confirm"));
    cfm->draw(NULL, &bfocus, &dohna);
    assert(strstr(g_empty_detail, "Quick Saves") != NULL);
    g_dialog_detail[0] = '\0';
    int pops_before = g_pops;
    assert(cfm->input(NULL, &bfocus, &dohna, HUB_CONFIRM));
    assert(g_pops == pops_before + 2);
    for (int i = 0; i < 200 && !g_dialog_detail[0]; ++i) {
        mgr->draw(NULL, &focus, &dohna);
        if (!g_dialog_detail[0])
            usleep(10000);
    }
    assert(strstr(g_dialog_detail, "Restored 1 files") != NULL);
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/AFCGMode.asd", g_root);
    assert(access(p, F_OK) != 0);

    /* Now there are 2 backups; delete the newest via HUB_ACTION -> saves.confirm */
    bfocus = 0;
    bks->draw(NULL, &bfocus, &dohna);
    assert(g_list_count == 2);
    g_pushed[0] = '\0';
    assert(bks->input(NULL, &bfocus, &dohna, HUB_ACTION));
    assert(!strcmp(g_pushed, "saves.confirm"));
    assert(cfm->input(NULL, &bfocus, &dohna, HUB_CONFIRM));
    bks->draw(NULL, &bfocus, &dohna);
    assert(g_list_count == 1);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe), tmp], cwd=tmp, check=True)

    def test_allcg_disk_cache_fallback_and_rance10_savedata_mirror(self):
        import hashlib
        import json

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            inc = root / "online_catalog.inc"
            subprocess.run(
                ["python3", str(HUB / "generate_online_catalog.py"), str(REPO), str(inc)],
                check=True,
            )
            r10_zip = root / "rance10.zip"
            with zipfile.ZipFile(r10_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("GlobalSave.asd", b"R10-ALLCG-GLOBAL")
                zf.writestr("Collection.asd", b"R10-ALLCG-COLLECTION")
            r10_bytes = r10_zip.read_bytes()

            dohna_zip = root / "dohnadohna.zip"
            with zipfile.ZipFile(dohna_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("Collection.asd", b"DOHNA-ALLCG-COLLECTION")
            dohna_bytes = dohna_zip.read_bytes()

            manifest = {
                "version": 1,
                "count": 2,
                "packs": [
                    {
                        "gameId": "rance10",
                        "engine": "system4",
                        "key": "rance10.zip",
                        "size": len(r10_bytes),
                        "sha256": hashlib.sha256(r10_bytes).hexdigest(),
                        "fileCount": 2,
                        "source": "2DFan",
                    },
                    {
                        "gameId": "dohnadohna",
                        "engine": "system4",
                        "key": "dohnadohna.zip",
                        "size": len(dohna_bytes),
                        "sha256": hashlib.sha256(dohna_bytes).hexdigest(),
                        "fileCount": 1,
                        "source": "2DFan",
                    },
                ],
            }
            (root / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")

            pkg = subprocess.run(
                ["pkg-config", "--cflags", "--libs", "libarchive"],
                check=True, capture_output=True, text=True,
            )
            exe = root / "test_allcg_cache_r10"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(root), "-I", str(HUB),
                    "-I", str(REPO / "linux-desktop/core"),
                    "-I", str(ENGINE / "include"), "-I", str(SYS4 / "include"),
                    str(HUB / "allcg_saves.c"),
                    str(HUB / "save_store.c"),
                    str(HUB / "model.c"),
                    str(HUB / "fs_util.c"),
                    str(HUB / "mods_catalog.c"),
                    str(HUB / "install_transaction.c"),
                    str(HUB / "online_manifest.c"),
                    str(ENGINE / "src/cJSON.c"),
                    str(REPO / "linux-desktop/core/desktop_shim.c"),
                    "-x", "c", "-", "-o", str(exe),
                    *shlex.split(pkg.stdout), "-lpthread",
                ],
                input=r"""
#include "allcg_saves.h"
#include "desktop_core.h"
#include "savedata.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_root[1024], g_tmp[512];
static bool g_network_down;
static int g_fetch_calls;

const char *hub_root(void) { return g_root; }
bool x4ss_is_container_file(const char *p) { (void)p; return false; }
bool savedata_export_pc_file_with_ain(const char *a, const char *b, const char *c) { (void)a;(void)b;(void)c; return false; }

static char *read_all(const char *path, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;
    fseek(fp, 0, SEEK_END); long sz = ftell(fp); fseek(fp, 0, SEEK_SET);
    char *buf = malloc((size_t)sz + 1);
    size_t n = fread(buf, 1, (size_t)sz, fp);
    fclose(fp);
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return buf;
}

static void write_str(const char *path, const char *s)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(s, 1, strlen(s), fp) == strlen(s) && !fclose(fp));
}

static void expect_str(const char *path, const char *expected)
{
    size_t len = 0;
    char *got = read_all(path, &len);
    assert(got && len == strlen(expected) && !memcmp(got, expected, len));
    free(got);
}

bool online_fetch_json(const char *id, const char *key, size_t limit, char **json, OnlineTransfer *t)
{
    (void)id; (void)key; (void)limit;
    ++g_fetch_calls;
    if (g_network_down) {
        if (t) snprintf(t->error, sizeof(t->error), "Network offline");
        return false;
    }
    char p[1024];
    snprintf(p, sizeof(p), "%s/manifest.json", g_tmp);
    *json = read_all(p, NULL);
    return *json != NULL;
}

bool online_fetch_verified_to(const char *id, const OnlineEntry *entry, const char *path, OnlineTransfer *t)
{
    (void)id; (void)t;
    char src[1024];
    snprintf(src, sizeof(src), "%s/%s", g_tmp, entry->key);
    size_t len = 0;
    char *data = read_all(src, &len);
    assert(data && len == entry->size);
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(data, 1, len, fp) == len && !fclose(fp));
    free(data);
    return true;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(g_tmp, sizeof(g_tmp), "%s", argv[1]);
    snprintf(g_root, sizeof(g_root), "%s/sd", g_tmp);
    assert(!mkdir(g_root, 0700));
    char p[2048];
    snprintf(p, sizeof(p), "%s/xsystem4", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/games", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves", g_root); assert(!mkdir(p, 0700));

    HubGame r10, r10_legacy, r10_sym, dohna;
    assert(hub_game_init(&r10, HUB_XSYSTEM4, "Rance10"));
    assert(hub_game_init(&r10_legacy, HUB_XSYSTEM4, "Rance10-1"));
    assert(hub_game_init(&r10_sym, HUB_XSYSTEM4, "Rance10-2"));
    assert(hub_game_init(&dohna, HUB_XSYSTEM4, "DohnaDohna"));

    /* 1. Disk cache write on live fetch, fallback on offline failure, consent gate */
    alicehub_desktop_set_online_consent(true);
    HubAllCgPack pack = {0};
    OnlineTransfer t = {0};
    assert(hub_allcg_find_pack_for_game(&r10, g_root, &pack, &t));
    assert(!strcmp(pack.game_id, "rance10") && g_fetch_calls == 1);

    char cache_path[2048];
    snprintf(cache_path, sizeof(cache_path), "%s/.online-v1/allcgsaves_manifest.json", g_root);
    assert(access(cache_path, F_OK) == 0);

    /* Clear memory cache + simulate network outage -> falls back to disk cache */
    hub_allcg_clear_cache();
    g_network_down = true;
    memset(&pack, 0, sizeof(pack));
    assert(hub_allcg_find_pack_for_game(&r10, g_root, &pack, &t));
    assert(!strcmp(pack.game_id, "rance10") && g_fetch_calls == 2);
    assert(t.error[0] == '\0');

    /* Consent disabled must still block even when valid disk cache exists */
    alicehub_desktop_set_online_consent(false);
    assert(!hub_allcg_find_pack_for_game(&r10, g_root, &pack, &t));

    /* Corrupt disk cache fails cleanly while offline, then recovers once online */
    alicehub_desktop_set_online_consent(true);
    write_str(cache_path, "{corrupt json");
    hub_allcg_clear_cache();
    assert(!hub_allcg_find_pack_for_game(&r10, g_root, &pack, &t));
    g_network_down = false;
    assert(hub_allcg_find_pack_for_game(&r10, g_root, &pack, &t));
    assert(!strcmp(pack.game_id, "rance10"));

    /* 2. Rance 10 without SaveData/: installs flat and does NOT create SaveData/ */
    int installed = 0;
    char err[160] = "";
    assert(hub_allcg_install_pack(g_root, &r10, &pack, &t, &installed, err, sizeof(err)));
    assert(installed == 2);
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10/GlobalSave.asd", g_root);
    expect_str(p, "R10-ALLCG-GLOBAL");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10/SaveData", g_root);
    assert(access(p, F_OK) != 0);

    /* 3. Rance 10 with existing real SaveData/: mirrors into SaveData/ & keeps local saves */
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData/GlobalSave.asd", g_root); write_str(p, "STALE-GLOBAL");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData/Collection.asd", g_root); write_str(p, "STALE-COLL");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData/LocalSave1.asd", g_root); write_str(p, "KEEP-LOCAL");

    assert(hub_allcg_install_pack(g_root, &r10_legacy, &pack, &t, &installed, err, sizeof(err)));
    assert(installed == 2);
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/GlobalSave.asd", g_root); expect_str(p, "R10-ALLCG-GLOBAL");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData/GlobalSave.asd", g_root); expect_str(p, "R10-ALLCG-GLOBAL");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData/Collection.asd", g_root); expect_str(p, "R10-ALLCG-COLLECTION");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-1/SaveData/LocalSave1.asd", g_root); expect_str(p, "KEEP-LOCAL");

    /* 4. Rance 10 with symlinked SaveData/: MUST NOT follow symlink */
    char outside[1024];
    snprintf(outside, sizeof(outside), "%s/outside_r10", g_tmp); assert(!mkdir(outside, 0700));
    snprintf(p, sizeof(p), "%s/GlobalSave.asd", outside); write_str(p, "OUTSIDE-VICTIM");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-2", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/Rance10-2/SaveData", g_root);
    assert(symlink(outside, p) == 0);
    /* Save dir symlink makes merge fail-closed or skips mirror; either way OUTSIDE-VICTIM is untouched! */
    (void)hub_allcg_install_pack(g_root, &r10_sym, &pack, &t, &installed, err, sizeof(err));
    snprintf(p, sizeof(p), "%s/GlobalSave.asd", outside); expect_str(p, "OUTSIDE-VICTIM");

    /* 5. Non-Rance10 game with SaveData/: MUST NOT mirror into SaveData/ */
    HubAllCgPack dpack = {0};
    assert(hub_allcg_find_pack_for_game(&dohna, g_root, &dpack, &t));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/SaveData", g_root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/SaveData/Collection.asd", g_root); write_str(p, "DO-NOT-MIRROR");
    assert(hub_allcg_install_pack(g_root, &dohna, &dpack, &t, &installed, err, sizeof(err)));
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/Collection.asd", g_root); expect_str(p, "DOHNA-ALLCG-COLLECTION");
    snprintf(p, sizeof(p), "%s/xsystem4/saves/DohnaDohna/SaveData/Collection.asd", g_root); expect_str(p, "DO-NOT-MIRROR");
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe), tmp], cwd=tmp, check=True)


class SwitchBackupAndWebDavConflictTest(unittest.TestCase):
    def test_backup_quicksave_exclusion_pruning_and_management(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "test_backup_mgmt"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(HUB), "-I", str(ENGINE / "include"), "-I", str(SYS4 / "include"),
                    str(HUB / "save_store.c"),
                    str(HUB / "model.c"),
                    str(HUB / "fs_util.c"),
                    "-x", "c", "-", "-o", str(exe),
                ],
                input=r"""
#include "save_store.h"
#include "savedata.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool x4ss_is_container_file(const char *p) { (void)p; return false; }
bool savedata_export_pc_file_with_ain(const char *a, const char *b, const char *c) { (void)a;(void)b;(void)c; return false; }

static void put(const char *path, const char *content)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(content, 1, strlen(content), fp) == strlen(content) && !fclose(fp));
}

static void expect(const char *path, const char *expected)
{
    FILE *fp = fopen(path, "rb");
    assert(fp);
    char buf[128];
    size_t n = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    assert(n == strlen(expected) && !memcmp(buf, expected, n));
}

int main(void)
{
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "QuickSaveTest"));
    char live[HUB_PATH_SIZE], mgr[HUB_PATH_SIZE], p[1024];
    assert(hub_game_save_path(".", &game, live));
    assert(hub_game_save_manager_path(".", &game, mgr));

    assert(!mkdir("xsystem4", 0700));
    assert(!mkdir("xsystem4/saves", 0700));
    assert(!mkdir(live, 0700));
    snprintf(p, sizeof(p), "%s/%s", live, HUB_SAVE_QUICKSAVE_DIR);
    assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/%s/slot1.sav", live, HUB_SAVE_QUICKSAVE_DIR);
    put(p, "HUGE-QUICKSAVE-V1");
    snprintf(p, sizeof(p), "%s/.internal", live);
    put(p, "hidden-ok");

    /* Initially 0 backups */
    char **names = NULL;
    size_t count = 99;
    assert(hub_save_list_backups(".", &game, &names, &count));
    assert(count == 0 && names == NULL);

    /* Create 7 backups -> auto-prune keeps newest 5, none containing .alicehub_quicksave */
    atomic_bool cancelled = false;
    HubSaveResult res;
    for (int i = 0; i < 7; ++i) {
        char val[16];
        snprintf(val, sizeof(val), "save-v%d", i);
        snprintf(p, sizeof(p), "%s/main.asd", live);
        put(p, val);
        assert(hub_save_run(".", &game, HUB_SAVE_BACKUP, &cancelled, &res));
        assert(res.copied == 2); /* main.asd + .internal; .alicehub_quicksave excluded! */
    }

    assert(hub_save_list_backups(".", &game, &names, &count));
    assert(count == HUB_SAVE_MAX_BACKUPS && HUB_SAVE_MAX_BACKUPS == 5);
    for (size_t i = 0; i < count; ++i) {
        if (i > 0)
            assert(strcmp(names[i - 1], names[i]) > 0); /* strictly descending newest-first */
        snprintf(p, sizeof(p), "%s/Backups/%s/%s", mgr, names[i], HUB_SAVE_QUICKSAVE_DIR);
        assert(access(p, F_OK) != 0);
        char expected[16];
        snprintf(expected, sizeof(expected), "save-v%zu", 6 - i);
        snprintf(p, sizeof(p), "%s/Backups/%s/main.asd", mgr, names[i]);
        expect(p, expected);
    }

    /* Simulate legacy backup that contained a stale .alicehub_quicksave, update live quicksave */
    char target_bak[HUB_SAVE_BACKUP_NAME_SIZE];
    snprintf(target_bak, sizeof(target_bak), "%s", names[3]); /* save-v3 */
    snprintf(p, sizeof(p), "%s/Backups/%s/%s", mgr, target_bak, HUB_SAVE_QUICKSAVE_DIR);
    assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/Backups/%s/%s/stale.sav", mgr, target_bak, HUB_SAVE_QUICKSAVE_DIR);
    put(p, "STALE-QS");
    snprintf(p, sizeof(p), "%s/main.asd", live);
    put(p, "live-before-restore");
    snprintf(p, sizeof(p), "%s/%s/slot1.sav", live, HUB_SAVE_QUICKSAVE_DIR);
    put(p, "LIVE-QUICKSAVE-KEEP");

    /* Restore specific older backup: restores save-v3, preserves LIVE-QUICKSAVE-KEEP, ignores STALE-QS */
    assert(hub_save_restore_backup(".", &game, target_bak, &cancelled, &res));
    assert(res.copied == 2);
    snprintf(p, sizeof(p), "%s/main.asd", live);
    expect(p, "save-v3");
    snprintf(p, sizeof(p), "%s/%s/slot1.sav", live, HUB_SAVE_QUICKSAVE_DIR);
    expect(p, "LIVE-QUICKSAVE-KEEP");
    snprintf(p, sizeof(p), "%s/%s/stale.sav", live, HUB_SAVE_QUICKSAVE_DIR);
    assert(access(p, F_OK) != 0);
    hub_save_free_backups(names, count);

    /* Auto-backup of live-before-restore was created and pruned back to 5 */
    assert(hub_save_list_backups(".", &game, &names, &count));
    assert(count == HUB_SAVE_MAX_BACKUPS);
    snprintf(p, sizeof(p), "%s/Backups/%s/main.asd", mgr, names[0]);
    expect(p, "live-before-restore");

    /* HUB_SAVE_RESTORE (latest) also preserves .alicehub_quicksave */
    assert(hub_save_run(".", &game, HUB_SAVE_RESTORE, &cancelled, &res));
    snprintf(p, sizeof(p), "%s/main.asd", live);
    expect(p, "live-before-restore");
    snprintf(p, sizeof(p), "%s/%s/slot1.sav", live, HUB_SAVE_QUICKSAVE_DIR);
    expect(p, "LIVE-QUICKSAVE-KEEP");

    /* Traversal & malformed backup names must be strictly rejected */
    const char *bad_names[] = {
        "", ".", "..", "../Backups",
        "SaveData-20260101-000000-0000/..",
        "SaveData-20260101-000000-000a",
        "SaveData-20260101_000000_0000",
        "other-folder",
    };
    for (size_t i = 0; i < sizeof(bad_names) / sizeof(*bad_names); ++i) {
        assert(!hub_save_delete_backup(".", &game, bad_names[i]));
        assert(!hub_save_restore_backup(".", &game, bad_names[i], &cancelled, &res));
    }

    /* Symlink named like a backup must never be followed/deleted */
    assert(!mkdir("victim_dir", 0700));
    put("victim_dir/safe.txt", "untouched");
    snprintf(p, sizeof(p), "%s/Backups/SaveData-19990101-000000-0000", mgr);
    assert(symlink("../../../victim_dir", p) == 0);
    assert(!hub_save_delete_backup(".", &game, "SaveData-19990101-000000-0000"));
    expect("victim_dir/safe.txt", "untouched");
    assert(!unlink(p));

    /* Deleting a valid backup removes only that backup */
    hub_save_free_backups(names, count);
    assert(hub_save_list_backups(".", &game, &names, &count));
    assert(count == HUB_SAVE_MAX_BACKUPS);
    assert(hub_save_delete_backup(".", &game, names[2]));
    hub_save_free_backups(names, count);
    assert(hub_save_list_backups(".", &game, &names, &count));
    assert(count == HUB_SAVE_MAX_BACKUPS - 1);
    hub_save_free_backups(names, count);
    return 0;
}
""",
                text=True,
                check=True,
            )
            subprocess.run([str(exe)], cwd=root, check=True)

    def test_webdav_conflict_listing_and_resolution(self):
        import base64
        import http.server
        import threading
        from urllib.parse import quote, unquote

        class ConflictDavHandler(http.server.BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):
                pass

            def _norm(self, raw_path: str) -> str:
                decoded = unquote(raw_path.split("?", 1)[0].split("#", 1)[0])
                parts = [p for p in decoded.split("/") if p]
                return "/" + "/".join(parts)

            def _encode_href(self, path: str, is_dir: bool) -> str:
                parts = [p for p in path.split("/") if p]
                joined = "/" + "/".join(quote(p, safe="-._~") for p in parts)
                if is_dir and not joined.endswith("/"):
                    joined += "/"
                return joined

            def _auth(self) -> bool:
                expected = "Basic " + base64.b64encode(b"alice:pass").decode("ascii")
                if self.headers.get("Authorization") != expected:
                    self.send_response(401)
                    self.send_header("WWW-Authenticate", 'Basic realm="AliceHubTest"')
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return False
                return True

            def _body(self) -> bytes:
                n = int(self.headers.get("Content-Length", "0"))
                return self.rfile.read(n) if n > 0 else b""

            def do_MKCOL(self):
                if not self._auth():
                    return
                self._body()
                path = self._norm(self.path)
                st = self.server.state
                with st["lock"]:
                    code = 405 if path in st["dirs"] else 201
                    st["dirs"].add(path)
                self.send_response(code)
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_PUT(self):
                if not self._auth():
                    return
                body = self._body()
                path = self._norm(self.path)
                st = self.server.state
                with st["lock"]:
                    if_none = self.headers.get("If-None-Match")
                    if_match = self.headers.get("If-Match")
                    if if_none == "*" and path in st["files"]:
                        self.send_response(412)
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    if if_match and (path not in st["files"] or st["files"][path][1] != if_match):
                        self.send_response(412)
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    cur = path.rsplit("/", 1)[0]
                    while cur:
                        st["dirs"].add(cur)
                        cur = cur.rsplit("/", 1)[0] if "/" in cur else ""
                    st["seq"] += 1
                    etag = f'"e-{st["seq"]}"'
                    st["files"][path] = (body, etag)
                self.send_response(201)
                self.send_header("ETag", etag)
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_GET(self):
                if not self._auth():
                    return
                path = self._norm(self.path)
                st = self.server.state
                with st["lock"]:
                    entry = st["files"].get(path)
                if entry is None:
                    self.send_response(404)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                body, etag = entry
                self.send_response(200)
                self.send_header("ETag", etag)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def do_PROPFIND(self):
                if not self._auth():
                    return
                self._body()
                path = self._norm(self.path)
                depth = self.headers.get("Depth", "1")
                st = self.server.state
                with st["lock"]:
                    if path not in st["dirs"] and path not in st["files"]:
                        self.send_response(404)
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                    parts = ['<?xml version="1.0" encoding="utf-8"?><D:multistatus xmlns:D="DAV:">']
                    if path in st["dirs"]:
                        parts.append(
                            f"<D:response><D:href>{self._encode_href(path, True)}</D:href>"
                            "<D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>"
                            "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
                        )
                        if depth != "0":
                            prefix = "/" if path == "/" else path + "/"
                            for d in sorted(st["dirs"]):
                                if d != path and d.startswith(prefix) and "/" not in d[len(prefix):]:
                                    parts.append(
                                        f"<D:response><D:href>{self._encode_href(d, True)}</D:href>"
                                        "<D:propstat><D:prop><D:resourcetype><D:collection/></D:resourcetype></D:prop>"
                                        "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
                                    )
                            for f, (data, etag) in sorted(st["files"].items()):
                                if f.startswith(prefix) and "/" not in f[len(prefix):]:
                                    parts.append(
                                        f"<D:response><D:href>{self._encode_href(f, False)}</D:href>"
                                        f"<D:propstat><D:prop><D:resourcetype/><D:getcontentlength>{len(data)}</D:getcontentlength>"
                                        f"<D:getetag>{etag}</D:getetag></D:prop>"
                                        "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>"
                                    )
                    parts.append("</D:multistatus>")
                    xml = "".join(parts).encode("utf-8")
                self.send_response(207)
                self.send_header("Content-Type", "application/xml; charset=utf-8")
                self.send_header("Content-Length", str(len(xml)))
                self.end_headers()
                self.wfile.write(xml)

        probe_cflags = subprocess.run(["pkg-config", "--cflags", "libcurl"], capture_output=True, text=True)
        probe_libs = subprocess.run(["pkg-config", "--libs", "libcurl"], capture_output=True, text=True)
        if probe_cflags.returncode != 0 or probe_libs.returncode != 0:
            self.skipTest("host libcurl development package required for WebDAV conflict test")
        curl_cflags = shlex.split(probe_cflags.stdout)
        curl_libs = shlex.split(probe_libs.stdout)

        srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), ConflictDavHandler)
        srv.state = {"lock": threading.Lock(), "dirs": {"/", "/dav"}, "files": {}, "seq": 0}
        port = srv.server_address[1]
        thread = threading.Thread(target=srv.serve_forever, daemon=True)
        thread.start()
        try:
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                exe = root / "test_webdav_conflicts"
                subprocess.run(
                    [
                        "cc", "-std=gnu11", "-DALICEHUB_LINUX", "-Wall", "-Wextra", "-Werror",
                        *curl_cflags,
                        "-I", str(HUB), "-I", str(ENGINE / "include"), "-I", str(SYS4 / "include"),
                        str(HUB / "webdav_sync.c"),
                        str(HUB / "save_store.c"),
                        str(HUB / "model.c"),
                        str(HUB / "fs_util.c"),
                        str(ENGINE / "src/cJSON.c"),
                        "-x", "c", "-", *curl_libs, "-lpthread", "-o", str(exe),
                    ],
                    input=r"""
#include "webdav_sync.h"
#include "platform.h"
#include "save_store.h"
#include "savedata.h"

#include <assert.h>
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const uint32_t k256[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};
static uint32_t ror32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static void sha256_blk(HubSha256 *c, const uint8_t b[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = ((uint32_t)b[i*4]<<24)|((uint32_t)b[i*4+1]<<16)|((uint32_t)b[i*4+2]<<8)|b[i*4+3];
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = ror32(w[i-15],7)^ror32(w[i-15],18)^(w[i-15]>>3);
        uint32_t s1 = ror32(w[i-2],17)^ror32(w[i-2],19)^(w[i-2]>>10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=c->state[0],b2=c->state[1],cc=c->state[2],d=c->state[3],e=c->state[4],f=c->state[5],g=c->state[6],h=c->state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = ror32(e,6)^ror32(e,11)^ror32(e,25), ch = (e&f)^((~e)&g);
        uint32_t t1 = h + S1 + ch + k256[i] + w[i];
        uint32_t S0 = ror32(a,2)^ror32(a,13)^ror32(a,22), maj = (a&b2)^(a&cc)^(b2&cc);
        uint32_t t2 = S0 + maj;
        h=g; g=f; f=e; e=d+t1; d=cc; cc=b2; b2=a; a=t1+t2;
    }
    c->state[0]+=a; c->state[1]+=b2; c->state[2]+=cc; c->state[3]+=d;
    c->state[4]+=e; c->state[5]+=f; c->state[6]+=g; c->state[7]+=h;
}
void hub_sha256_init(HubSha256 *c) {
    static const uint32_t iv[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    memcpy(c->state, iv, sizeof(iv)); c->count = 0;
}
void hub_sha256_update(HubSha256 *c, const void *data, size_t len) {
    const uint8_t *p = data; size_t idx = (size_t)(c->count & 63u); c->count += len;
    if (idx && idx + len >= 64) { memcpy(c->buf + idx, p, 64 - idx); sha256_blk(c, c->buf); p += 64 - idx; len -= 64 - idx; idx = 0; }
    while (len >= 64) { sha256_blk(c, p); p += 64; len -= 64; }
    if (len) memcpy(c->buf + idx, p, len);
}
void hub_sha256_final(HubSha256 *c, uint8_t out[32]) {
    uint64_t bits = c->count * 8u; uint8_t pad = 0x80; hub_sha256_update(c, &pad, 1);
    uint8_t z = 0; while ((c->count & 63u) != 56u) hub_sha256_update(c, &z, 1);
    uint8_t b[8]; for (int i = 0; i < 8; ++i) b[i] = (uint8_t)(bits >> (56 - i * 8));
    hub_sha256_update(c, b, 8);
    for (int i = 0; i < 8; ++i) { out[i*4]=(uint8_t)(c->state[i]>>24); out[i*4+1]=(uint8_t)(c->state[i]>>16); out[i*4+2]=(uint8_t)(c->state[i]>>8); out[i*4+3]=(uint8_t)c->state[i]; }
}
const char *hub_root(void) { return "."; }
bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
void hub_curl_apply_ca(void *curl) { (void)curl; }
bool x4ss_is_container_file(const char *p) { (void)p; return false; }
bool savedata_export_pc_file_with_ain(const char *a, const char *b, const char *c) { (void)a;(void)b;(void)c; return false; }

static void put(const char *path, const char *s)
{
    FILE *fp = fopen(path, "wb");
    assert(fp && fwrite(s, 1, strlen(s), fp) == strlen(s) && !fclose(fp));
}

static void expect(const char *path, const char *expected)
{
    FILE *fp = fopen(path, "rb");
    assert(fp);
    char buf[128];
    size_t n = fread(buf, 1, sizeof(buf), fp);
    fclose(fp);
    assert(n == strlen(expected) && !memcmp(buf, expected, n));
}

static void seed_remote(const char *base_url, const char *rel, const char *body)
{
    CURL *c = curl_easy_init();
    assert(c);
    char full[512];
    snprintf(full, sizeof(full), "%s/%s", base_url, rel);
    curl_easy_setopt(c, CURLOPT_URL, full);
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(c, CURLOPT_USERNAME, "alice");
    curl_easy_setopt(c, CURLOPT_PASSWORD, "pass");
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)strlen(body));
    assert(curl_easy_perform(c) == CURLE_OK);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    assert(code >= 200 && code < 300);
    curl_easy_cleanup(c);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    const char *root = argv[1];
    const char *url = argv[2];
    curl_global_init(CURL_GLOBAL_DEFAULT);

    HubWebDavConfig cfg;
    hub_webdav_config_defaults(&cfg);
    cfg.enabled = true;
    snprintf(cfg.server_url, sizeof(cfg.server_url), "%s", url);
    snprintf(cfg.username, sizeof(cfg.username), "alice");
    snprintf(cfg.password, sizeof(cfg.password), "pass");

    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "ConflictGame"));
    char save_dir[HUB_PATH_SIZE], p[1024];
    assert(hub_game_save_path(root, &game, save_dir));
    snprintf(p, sizeof(p), "%s/xsystem4", root); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/xsystem4/saves", root); assert(!mkdir(p, 0700));
    assert(!mkdir(save_dir, 0700));
    snprintf(p, sizeof(p), "%s/SaveData", save_dir); assert(!mkdir(p, 0700));
    snprintf(p, sizeof(p), "%s/SaveData/slot1.asd", save_dir); put(p, "base-1");
    snprintf(p, sizeof(p), "%s/SaveData/slot2.asd", save_dir); put(p, "base-2");

    atomic_bool stop = false;
    HubWebDavSummary sum;
    assert(hub_webdav_sync_dir(root, &cfg, "ConflictGame", save_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &sum));
    assert(sum.pushed == 2 && sum.conflicts == 0);

    /* Diverge both files -> 2 conflicts */
    snprintf(p, sizeof(p), "%s/SaveData/slot1.asd", save_dir); put(p, "local-wins-1");
    snprintf(p, sizeof(p), "%s/SaveData/slot2.asd", save_dir); put(p, "local-loses-2");
    seed_remote(url, "AliceHub/Saves/ConflictGame/SaveData/slot1.asd", "remote-loses-1");
    seed_remote(url, "AliceHub/Saves/ConflictGame/SaveData/slot2.asd", "cloud-wins-2");

    assert(hub_webdav_sync_dir(root, &cfg, "ConflictGame", save_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &sum));
    assert(sum.conflicts == 2 && sum.pulled == 0 && sum.pushed == 0);

    /* List conflicts */
    HubWebDavConflictList clist = {0};
    assert(hub_webdav_list_conflicts(root, &cfg, "ConflictGame", save_dir, &clist));
    assert(clist.count == 2);
    assert(!strcmp(clist.items[0].rel_path, "SaveData/slot1.asd"));
    assert(strstr(clist.items[0].conflict_copy, ".conflict-") != NULL);
    assert(clist.items[0].local_size == (int64_t)strlen("local-wins-1"));
    assert(clist.items[0].cloud_size == (int64_t)strlen("remote-loses-1"));
    assert(!strcmp(clist.items[1].rel_path, "SaveData/slot2.asd"));
    assert(strstr(clist.items[1].conflict_copy, ".conflict-") != NULL);
    char copy1[1024], copy2[1024];
    snprintf(copy1, sizeof(copy1), "%s/%s", save_dir, clist.items[0].conflict_copy);
    snprintf(copy2, sizeof(copy2), "%s/%s", save_dir, clist.items[1].conflict_copy);
    assert(access(copy1, F_OK) == 0 && access(copy2, F_OK) == 0);
    hub_webdav_conflict_list_free(&clist);

    /* 1. Resolve Keep Local for slot1.asd */
    char err[160] = "";
    assert(hub_webdav_resolve_conflict(root, &cfg, "ConflictGame", save_dir, &game,
                                       "SaveData/slot1.asd", HUB_WEBDAV_KEEP_LOCAL, &stop, err));
    assert(access(copy1, F_OK) != 0);
    assert(access(copy2, F_OK) == 0);
    assert(hub_webdav_list_conflicts(root, &cfg, "ConflictGame", save_dir, &clist));
    assert(clist.count == 1 && !strcmp(clist.items[0].rel_path, "SaveData/slot2.asd"));
    hub_webdav_conflict_list_free(&clist);

    /* 2. Resolve Keep Cloud for slot2.asd -> must back up current saves first! */
    char **baks = NULL;
    size_t bcount = 0;
    assert(hub_save_list_backups(root, &game, &baks, &bcount));
    assert(bcount == 0);
    assert(hub_webdav_resolve_conflict(root, &cfg, "ConflictGame", save_dir, &game,
                                       "SaveData/slot2.asd", HUB_WEBDAV_KEEP_CLOUD, &stop, err));
    assert(access(copy2, F_OK) != 0);
    snprintf(p, sizeof(p), "%s/SaveData/slot2.asd", save_dir);
    expect(p, "cloud-wins-2");

    /* Verify pre-overwrite backup exists and preserved "local-loses-2" */
    assert(hub_save_list_backups(root, &game, &baks, &bcount));
    assert(bcount == 1);
    char mgr[HUB_PATH_SIZE];
    assert(hub_game_save_manager_path(root, &game, mgr));
    snprintf(p, sizeof(p), "%s/Backups/%s/SaveData/slot2.asd", mgr, baks[0]);
    expect(p, "local-loses-2");
    hub_save_free_backups(baks, bcount);

    /* Conflict list is now empty and re-sync is completely clean (0 pulled, 0 pushed, 0 conflicts) */
    assert(hub_webdav_list_conflicts(root, &cfg, "ConflictGame", save_dir, &clist));
    assert(clist.count == 0);
    hub_webdav_conflict_list_free(&clist);
    assert(hub_webdav_sync_dir(root, &cfg, "ConflictGame", save_dir, &game, HUB_WEBDAV_TWO_WAY, &stop, &sum));
    assert(sum.pulled == 0 && sum.pushed == 0 && sum.conflicts == 0);

    /* 3. Offline Keep Cloud fallback via local .conflict-* copy when server is unreachable */
    snprintf(p, sizeof(p), "%s/SaveData/slot3.asd", save_dir); put(p, "local-offline");
    snprintf(p, sizeof(p), "%s/SaveData/slot3.conflict-20261216-120000.asd", save_dir); put(p, "cloud-offline-copy");
    HubWebDavConfig offline_cfg = cfg;
    snprintf(offline_cfg.server_url, sizeof(offline_cfg.server_url), "http://127.0.0.1:1/dav");
    assert(hub_webdav_list_conflicts(root, &offline_cfg, "ConflictGame", save_dir, &clist));
    assert(clist.count == 1 && !strcmp(clist.items[0].rel_path, "SaveData/slot3.asd"));
    hub_webdav_conflict_list_free(&clist);
    assert(hub_webdav_resolve_conflict(root, &offline_cfg, "ConflictGame", save_dir, &game,
                                       "SaveData/slot3.asd", HUB_WEBDAV_KEEP_CLOUD, &stop, err));
    snprintf(p, sizeof(p), "%s/SaveData/slot3.asd", save_dir);
    expect(p, "cloud-offline-copy");
    snprintf(p, sizeof(p), "%s/SaveData/slot3.conflict-20261216-120000.asd", save_dir);
    assert(access(p, F_OK) != 0);

    /* Traversal rel_path must be rejected */
    assert(!hub_webdav_resolve_conflict(root, &cfg, "ConflictGame", save_dir, &game,
                                        "../escape.asd", HUB_WEBDAV_KEEP_LOCAL, &stop, err));
    assert(!hub_webdav_resolve_conflict(root, &cfg, "ConflictGame", save_dir, &game,
                                        "../escape.asd", HUB_WEBDAV_KEEP_CLOUD, &stop, err));

    curl_global_cleanup();
    return 0;
}
""",
                    text=True,
                    check=True,
                )
                hub_root = root / "sd"
                hub_root.mkdir()
                subprocess.run([str(exe), str(hub_root), f"http://127.0.0.1:{port}/dav"], check=True)
                with srv.state["lock"]:
                    self.assertEqual(
                        srv.state["files"]["/dav/AliceHub/Saves/ConflictGame/SaveData/slot1.asd"][0],
                        b"local-wins-1",
                    )
                    self.assertEqual(
                        srv.state["files"]["/dav/AliceHub/Saves/ConflictGame/SaveData/slot2.asd"][0],
                        b"cloud-wins-2",
                    )
        finally:
            srv.shutdown()
            srv.server_close()


class SwitchWave2PerfAndIoTest(unittest.TestCase):
    def test_online_download_256k_setvbuf_and_coalesced_fsync(self):
        import hashlib
        import http.server
        import shutil
        import ssl
        import threading

        probe = subprocess.run(["pkg-config", "--cflags", "--libs", "libcurl"], capture_output=True, text=True)
        if probe.returncode != 0 or not shutil.which("openssl"):
            self.skipTest("host libcurl and openssl required for online_download I/O test")
        curl_flags = shlex.split(probe.stdout)

        plat_src = (HUB / "platform_linux.c").read_text(encoding="utf-8")
        sha_impl = plat_src.split("/* --- Self-contained FIPS 180-4 SHA-256 --- */", 1)[1].split(
            "\nbool hub_open_url(", 1
        )[0]

        big_data = bytes((i * 59 + 13) & 0xFF for i in range(300 * 1024))
        small_data = b"tiny-payload-0123456789"
        payloads = {
            "/demo/files/big.bin": (big_data, '"etag-big"'),
            "/demo/files/small.bin": (small_data, '"etag-small"'),
        }

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, fmt, *args):
                pass

            def do_GET(self):
                if self.path not in payloads:
                    self.send_response(404)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                data, etag = payloads[self.path]
                self.send_response(200)
                self.send_header("ETag", etag)
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                self.wfile.flush()

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            cert_path = tmp / "cert.pem"
            key_path = tmp / "key.pem"
            subprocess.run(
                [
                    "openssl", "req", "-x509", "-newkey", "rsa:2048",
                    "-keyout", str(key_path), "-out", str(cert_path),
                    "-days", "1", "-nodes", "-subj", "/CN=127.0.0.1",
                    "-addext", "subjectAltName=IP:127.0.0.1",
                ],
                check=True,
                capture_output=True,
                text=True,
            )
            server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(certfile=str(cert_path), keyfile=str(key_path))
            server.socket = ctx.wrap_socket(server.socket, server_side=True)
            port = server.server_address[1]
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()

            try:
                mock = tmp / "mock"
                mock.mkdir()
                (mock / "switch.h").write_text(
                    "#pragma once\n"
                    "#include <stdint.h>\n"
                    "typedef int64_t s64;\n"
                    "typedef int Result;\n"
                    "#define R_FAILED(r) ((r) != 0)\n"
                    "typedef struct { uint32_t state[8]; uint64_t count; uint8_t buf[64]; } Sha256Context;\n"
                    "typedef struct { int unused; } AppletHookCookie;\n"
                    "static inline void svcSleepThread(s64 ns) { (void)ns; }\n"
                    "static inline Result fsdevCommitDevice(const char *d) { (void)d; return 0; }\n"
                    "static inline Result fsdevDeleteDirectoryRecursively(const char *p) { (void)p; return -1; }\n",
                    encoding="utf-8",
                )

                harness = (
                    r"""
#include "online_download.h"
#include "platform.h"
#include <curl/curl.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char *g_ca_path;
static int g_port;
static int g_fsync_calls;
static int g_setvbuf_256k_calls;

int __real_fsync(int fd);
int __wrap_fsync(int fd)
{
    ++g_fsync_calls;
    return __real_fsync(fd);
}

int __real_setvbuf(FILE *stream, char *buf, int mode, size_t size);
int __wrap_setvbuf(FILE *stream, char *buf, int mode, size_t size)
{
    if (buf && mode == _IOFBF && size == 256 * 1024)
        ++g_setvbuf_256k_calls;
    return __real_setvbuf(stream, buf, mode, size);
}

uint64_t hub_monotonic_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}

void hub_curl_apply_ca(void *curl_handle)
{
    curl_easy_setopt((CURL *)curl_handle, CURLOPT_CAINFO, g_ca_path);
}

bool __wrap_online_payload_url(const char *id, const char *key, char out[ONLINE_URL_SIZE])
{
    int n = snprintf(out, ONLINE_URL_SIZE, "https://127.0.0.1:%d/%s/%s%s",
                     g_port, id, key ? "files/" : "manifest.json", key ? key : "");
    return n > 0 && (size_t)n < ONLINE_URL_SIZE;
}
"""
                    + sha_impl
                    + r"""
static bool never_stop(void *ctx) { (void)ctx; return false; }
static void noop_report(void *ctx, uint64_t a, uint64_t b) { (void)ctx; (void)a; (void)b; }

int main(int argc, char **argv)
{
    assert(argc == 6);
    g_port = atoi(argv[1]);
    g_ca_path = argv[2];
    const char *cache = argv[3];
    const char *sha_big = argv[4];
    const char *sha_small = argv[5];

    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    OnlineTransfer tx = {.stopping = never_stop, .report = noop_report, .reuse_connection = true};
    char out_path[HUB_PATH_SIZE];

    OnlineEntry e_big = {.path = "big.bin", .key = "big.bin", .size = 300 * 1024};
    snprintf(e_big.sha256, sizeof(e_big.sha256), "%s", sha_big);
    g_fsync_calls = 0;
    g_setvbuf_256k_calls = 0;
    assert(online_fetch_file("demo", &e_big, cache, out_path, &tx));
    assert(g_setvbuf_256k_calls == 1);
#ifdef __SWITCH__
    /* Switch keeps 1 fsync for payload durability, eliminating the redundant .resume fsync. */
    assert(g_fsync_calls == 1);
#else
    /* Linux cached multi-file installs rely on online_install.c's single syncfs() barrier. */
    assert(g_fsync_calls == 0);
#endif

    OnlineEntry e_small = {.path = "small.bin", .key = "small.bin", .size = 23};
    snprintf(e_small.sha256, sizeof(e_small.sha256), "%s", sha_small);
    char standalone[HUB_PATH_SIZE];
    snprintf(standalone, sizeof(standalone), "%s/standalone.bin", cache);
    g_fsync_calls = 0;
    g_setvbuf_256k_calls = 0;
    assert(online_fetch_verified_to("demo", &e_small, standalone, &tx));
    assert(g_setvbuf_256k_calls == 1);
    assert(g_fsync_calls == 1);

    online_transfer_cleanup(&tx);
    curl_global_cleanup();
    puts("ONLINE_DOWNLOAD_IO_OK");
    return 0;
}
"""
                )

                big_sha = hashlib.sha256(big_data).hexdigest()
                small_sha = hashlib.sha256(small_data).hexdigest()
                for label, extra_defs, extra_inc in (
                    ("linux", ["-DALICEHUB_LINUX"], []),
                    ("switch", ["-D__SWITCH__"], ["-I", str(mock)]),
                ):
                    cache = tmp / f"cache_{label}"
                    cache.mkdir()
                    exe = tmp / f"test_dl_{label}"
                    subprocess.run(
                        [
                            "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                            *extra_defs, *extra_inc,
                            "-I", str(HUB), "-I", str(REPO / "xsystem4/include"),
                            str(HUB / "model.c"), str(HUB / "fs_util.c"),
                            str(HUB / "install_transaction.c"), str(HUB / "online_manifest.c"),
                            str(HUB / "online_download.c"), str(REPO / "xsystem4/src/cJSON.c"),
                            "-x", "c", "-", "-o", str(exe),
                            "-Wl,--wrap=fsync", "-Wl,--wrap=setvbuf", "-Wl,--wrap=online_payload_url",
                            *curl_flags,
                        ],
                        input=harness,
                        text=True,
                        check=True,
                    )
                    res = subprocess.run(
                        [str(exe), str(port), str(cert_path), str(cache), big_sha, small_sha],
                        check=True,
                        capture_output=True,
                        text=True,
                    )
                    self.assertIn("ONLINE_DOWNLOAD_IO_OK", res.stdout)
                    self.assertEqual((cache / f"{big_sha}.part").read_bytes(), big_data)
                    self.assertEqual((cache / "standalone.bin").read_bytes(), small_data)
            finally:
                server.shutdown()
                server.server_close()

    def test_split_cover_and_catalog_artwork_lru_caches(self):
        from test_vm_reign_regressions import extract_function

        app_src = (HUB / "app.c").read_text(encoding="utf-8")
        self.assertIn("COVER_CACHE_SLOTS = 48", app_src)
        self.assertIn("CATALOG_ICON_CACHE_SLOTS = 96", app_src)
        self.assertIn("ArtworkSlot cover_artwork[COVER_CACHE_SLOTS];", app_src)
        self.assertIn("ArtworkSlot catalog_artwork[CATALOG_ICON_CACHE_SLOTS];", app_src)

        helpers = "\n".join(
            extract_function("../cmake/switch/hub/app.c", name)
            for name in ("clear_artwork_slots", "clear_artwork", "visible_artwork")
        )
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "test_artwork_lru"
            subprocess.run(
                ["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-x", "c", "-", "-o", str(exe)],
                input=(
                    r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint16_t u16;
enum {
    HUB_PATH_SIZE = 512,
    ART_WIDTH = 250,
    ART_HEIGHT = 194,
    COVER_CACHE_SLOTS = 48,
    CATALOG_ICON_CACHE_SLOTS = 96,
};
typedef bool (*HubArtworkKey)(const void *, size_t, char key[HUB_PATH_SIZE]);

typedef struct {
    char key[HUB_PATH_SIZE];
    u16 *image;
    uint64_t last_used;
    bool used;
} ArtworkSlot;

typedef struct HubApp {
    ArtworkSlot cover_artwork[COVER_CACHE_SLOTS];
    ArtworkSlot catalog_artwork[CATALOG_ICON_CACHE_SLOTS];
    uint64_t artwork_clock;
    bool loaded_artwork;
    bool artwork_pending;
    bool screen_anim_active;
} HubApp;

static int g_cover_loads;
static int g_catalog_loads;

static u16 *picker_art_cover(const char *key, int w, int h)
{
    assert(w == ART_WIDTH && h == ART_HEIGHT);
    ++g_cover_loads;
    u16 *buf = calloc(4, sizeof(u16));
    assert(buf);
    buf[0] = (u16)(key[0] ^ key[strlen(key) - 1]);
    return buf;
}

static u16 *picker_art_catalog(const char *key, int w, int h)
{
    assert(w == 48 && h == 48);
    ++g_catalog_loads;
    u16 *buf = calloc(4, sizeof(u16));
    assert(buf);
    buf[0] = (u16)(key[0] + strlen(key));
    return buf;
}

static bool key_lookup(const void *data, size_t index, char key[HUB_PATH_SIZE])
{
    const char *prefix = data;
    return (size_t)snprintf(key, HUB_PATH_SIZE, "%s-%zu", prefix, index) < HUB_PATH_SIZE;
}
"""
                    + helpers
                    + r"""
int main(void)
{
    static HubApp app;
    /* 1. Populate 20 library covers */
    for (size_t i = 0; i < 20; ++i) {
        app.loaded_artwork = false;
        assert(visible_artwork(&app, i, key_lookup, "game", true) != NULL);
    }
    assert(g_cover_loads == 20);

    /* Transition started after draw_frame_contents reset the per-frame budget. */
    app.loaded_artwork = false;
    app.screen_anim_active = true;
    assert(visible_artwork(&app, 5, key_lookup, "game", true) != NULL);
    assert(!app.artwork_pending);
    assert(visible_artwork(&app, 20, key_lookup, "game", true) == NULL);
    assert(visible_artwork(&app, 0, key_lookup, "cat", false) == NULL);
    assert(app.artwork_pending && g_cover_loads == 20 && g_catalog_loads == 0);
    app.screen_anim_active = false;
    app.artwork_pending = false;

    /* 2. Browse all 173 catalog icons (exceeds 96-slot catalog cache) */
    for (size_t i = 0; i < 173; ++i) {
        app.loaded_artwork = false;
        assert(visible_artwork(&app, i, key_lookup, "cat", false) != NULL);
    }
    assert(g_catalog_loads == 173);

    /* 3. All 20 library covers MUST still be warm (zero evictions from catalog browsing) */
    for (size_t i = 0; i < 20; ++i) {
        app.loaded_artwork = false;
        assert(visible_artwork(&app, i, key_lookup, "game", true) != NULL);
    }
    assert(g_cover_loads == 20);

    /* 4. Most recent 96 catalog icons (77..172) are still cached; older ones (0) were evicted */
    for (size_t i = 77; i < 173; ++i) {
        app.loaded_artwork = false;
        assert(visible_artwork(&app, i, key_lookup, "cat", false) != NULL);
    }
    assert(g_catalog_loads == 173);
    app.loaded_artwork = false;
    assert(visible_artwork(&app, 0, key_lookup, "cat", false) != NULL);
    assert(g_catalog_loads == 174);

    /* 5. Fill remaining cover slots up to 48, then 49th evicts oldest cover (game-0) without touching catalog */
    for (size_t i = 20; i < 49; ++i) {
        app.loaded_artwork = false;
        assert(visible_artwork(&app, i, key_lookup, "game", true) != NULL);
    }
    assert(g_cover_loads == 49);
    app.loaded_artwork = false;
    assert(visible_artwork(&app, 172, key_lookup, "cat", false) != NULL);
    assert(g_catalog_loads == 174);

    clear_artwork(&app);
    puts("SPLIT_ARTWORK_LRU_OK");
    return 0;
}
"""
                ),
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn("SPLIT_ARTWORK_LRU_OK", res.stdout)

    def test_linux_desktop_wave2_perf_invariants(self):
        desktop = REPO / "linux-desktop"
        cover_qml = (desktop / "qml/components/CoverImage.qml").read_text(encoding="utf-8")
        self.assertIn("sourceSize.width: 256", cover_qml)
        self.assertNotIn("sourceSize.width: 400", cover_qml)

        gamelib_h = (desktop / "src/gamelibrary.h").read_text(encoding="utf-8")
        gamelib_cpp = (desktop / "src/gamelibrary.cpp").read_text(encoding="utf-8")
        self.assertIn("QTimer m_debounceTimer;", gamelib_h)
        self.assertIn("rescanNow();", gamelib_h)
        self.assertIn("m_debounceTimer.setInterval(250);", gamelib_cpp)
        self.assertIn("runAsync(this,", gamelib_cpp)

        ctrl_h = (desktop / "src/controllers.h").read_text(encoding="utf-8")
        ctrl_cpp = (desktop / "src/controllers.cpp").read_text(encoding="utf-8")
        self.assertIn("QElapsedTimer m_progressEmitTimer;", ctrl_h)
        self.assertIn("queueStateChanged()", ctrl_h)
        self.assertIn("kProgressThrottleMs = 100", ctrl_cpp)
        self.assertIn("m_catalogCache", ctrl_cpp)

        store_qml = (desktop / "qml/pages/StorePage.qml").read_text(encoding="utf-8")
        self.assertIn("Downloads.queueVersion", store_qml)
        self.assertNotIn("Downloads.tasks", store_qml)


class SwitchDeckUnifiedFontWeightTest(unittest.TestCase):
    def test_picker_and_runtime_menu_linux_unified_cjk_and_weight_consistency(self):
        """Hub (picker_renderer.h) & In-Game Menu (runtime_menu.c) must select a single unified
        CJK face (Noto Sans CJK SC/JP when installed, else unified HanaMinA) so UI strings never
        mix bold Gothic (VL-Gothic/MTLc3m) with thin MingTi (HanaMinA)."""
        probe_cflags = subprocess.run(
            ["pkg-config", "--cflags", "sdl2", "freetype2", "libpng", "zlib"],
            capture_output=True, text=True)
        probe_libs = subprocess.run(
            ["pkg-config", "--libs", "sdl2", "freetype2", "libpng", "zlib"],
            capture_output=True, text=True)
        if probe_cflags.returncode != 0 or probe_libs.returncode != 0:
            self.skipTest("host sdl2/freetype2/libpng/zlib packages required for Linux font test")
        cflags = shlex.split(probe_cflags.stdout)
        libs = shlex.split(probe_libs.stdout)

        noto_paths = [
            Path("/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc"),
            Path("/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"),
            Path("/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc"),
            Path("/usr/share/fonts/truetype/NotoSansCJK-Regular.ttc"),
            Path("/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc"),
            Path("/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc"),
            Path("/usr/share/fonts/noto/NotoSansCJK-Regular.ttc"),
        ]
        host_has_noto = any(p.is_file() for p in noto_paths)

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            assets = root / "assets"
            (assets / "fonts").mkdir(parents=True)
            for src, name in (
                (ENGINE / "fonts/VL-Gothic-Regular.ttf", "VL-Gothic-Regular.ttf"),
                (ENGINE / "fonts/HanaMinA.ttf", "HanaMinA.ttf"),
                (REPO / "xsystem35/fonts/MTLc3m.ttf", "MTLc3m.ttf"),
            ):
                (assets / "fonts" / name).symlink_to(src)

            picker_exe = root / "test_picker_fonts"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX",
                    "-I", str(HUB.parent), "-I", str(HUB),
                    *cflags, "-x", "c", "-", "-o", str(picker_exe), *libs,
                ],
                input=r"""
#include <SDL.h>
#include "picker_renderer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *g_assets;
bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", g_assets, rel);
    return n > 0 && (size_t)n < HUB_PATH_SIZE;
}

static double glyph_ink_sum(const FT_Bitmap *bmp)
{
    double sum = 0.0;
    for (unsigned r = 0; r < bmp->rows; ++r) {
        const unsigned char *row = bmp->buffer + (size_t)r * (size_t)bmp->pitch;
        for (unsigned c = 0; c < bmp->width; ++c)
            sum += row[c] / 255.0;
    }
    return sum;
}

static FT_Face resolve_picker_face(Picker *p, u32 cp)
{
    for (size_t i = 0; i < p->face_count; ++i) {
        if (p->faces[i] && FT_Get_Char_Index(p->faces[i], cp))
            return p->faces[i];
    }
    return NULL;
}

static void verify_picker_uniform_strings(Picker *p, const char *mode)
{
    static const char *const ui_strings[] = {
        "继续游戏",
        "保存截图",
        "我的游戏",
        "兰斯10 -决战-",
        "兰斯4.1 拯救药厂",
        "在线下载",
        "独立混音器",
    };
    assert(p->face_count > 0 && p->faces[0] != NULL);
    FT_Face primary = p->faces[0];
    for (size_t s = 0; s < sizeof(ui_strings) / sizeof(*ui_strings); ++s) {
        const u8 *cur = (const u8 *)ui_strings[s];
        while (*cur) {
            u32 cp = 0;
            ssize_t nb = decode_utf8(&cp, cur);
            assert(nb > 0);
            cur += nb;
            if (cp >= 0x80u) {
                FT_Face f = resolve_picker_face(p, cp);
                if (f != primary) {
                    fprintf(stderr, "Picker [%s] char U+%04X in '%s' fell back from '%s' to '%s'\n",
                            mode, cp, ui_strings[s],
                            primary->family_name ? primary->family_name : "?",
                            f && f->family_name ? f->family_name : "NULL");
                    abort();
                }
            }
        }
    }

    /* Compare rendered ink density at 24px: JIS-common vs SC-only characters. */
    static const u32 jis_common[] = { 0x6E38, 0x4FDD, 0x5B58, 0x622A, 0x6211, 0x7684, 0x65AF, 0x72EC, 0x7ACB, 0x6DF7, 0x97F3, 0x5668 };
    static const u32 sc_only[]    = { 0x7EE7, 0x7EED, 0x620F, 0x56FE, 0x5170, 0x6218, 0x836F, 0x5382, 0x7EBF, 0x8F7D };
    picker_font_size(p, 24);
    double sum_common = 0.0, sum_sc = 0.0;
    for (size_t i = 0; i < sizeof(jis_common) / sizeof(*jis_common); ++i) {
        FT_GlyphSlot g = picker_glyph(p, jis_common[i]);
        assert(g && g->bitmap.width > 0);
        sum_common += glyph_ink_sum(&g->bitmap);
    }
    for (size_t i = 0; i < sizeof(sc_only) / sizeof(*sc_only); ++i) {
        FT_GlyphSlot g = picker_glyph(p, sc_only[i]);
        assert(g && g->bitmap.width > 0);
        sum_sc += glyph_ink_sum(&g->bitmap);
    }
    double avg_common = sum_common / (double)(sizeof(jis_common) / sizeof(*jis_common));
    double avg_sc = sum_sc / (double)(sizeof(sc_only) / sizeof(*sc_only));
    double ratio = avg_common / (avg_sc > 1.0 ? avg_sc : 1.0);
    if (ratio < 0.75 || ratio > 1.35) {
        fprintf(stderr, "Picker [%s] inconsistent stroke density: common=%.1f sc=%.1f ratio=%.2f\n",
                mode, avg_common, avg_sc, ratio);
        abort();
    }
}

static void verify_ttc_scoring(void)
{
    assert(ui_font_has_tag("Noto Sans CJK SC", "SC"));
    assert(!ui_font_has_tag("Noto Sans CJK JP", "SC"));
    assert(!ui_font_has_tag("Script Regular", "SC"));
    assert(ui_font_has_tag("Source Han Sans CN", "CN"));
    assert(ui_font_has_tag("PingFang SC", "SC"));

    FT_FaceRec f_jp       = { .family_name = "Noto Sans CJK JP",      .style_name = "Regular" };
    FT_FaceRec f_sc       = { .family_name = "Noto Sans CJK SC",      .style_name = "Regular" };
    FT_FaceRec f_mono_sc  = { .family_name = "Noto Sans Mono CJK SC", .style_name = "Regular" };
    FT_FaceRec f_pf_ultra = { .family_name = "PingFang SC",           .style_name = "Ultralight" };
    FT_FaceRec f_pf_reg   = { .family_name = "PingFang SC",           .style_name = "Regular" };
    FT_FaceRec f_wqy_prop = { .family_name = "WenQuanYi Zen Hei",     .style_name = "Regular" };
    FT_FaceRec f_wqy_mono = { .family_name = "WenQuanYi Zen Hei Mono",.style_name = "Regular" };

    /* Default (SC): proportional SC beats JP and beats Mono SC */
    assert(ui_font_score_ttc_face(&f_sc, false) > ui_font_score_ttc_face(&f_jp, false));
    assert(ui_font_score_ttc_face(&f_sc, false) > ui_font_score_ttc_face(&f_mono_sc, false));
    /* Japanese UI: proportional JP beats SC */
    assert(ui_font_score_ttc_face(&f_jp, true) > ui_font_score_ttc_face(&f_sc, true));
    /* PingFang: Regular beats Ultralight; WQY: proportional beats Mono */
    assert(ui_font_score_ttc_face(&f_pf_reg, false) > ui_font_score_ttc_face(&f_pf_ultra, false));
    assert(ui_font_score_ttc_face(&f_wqy_prop, false) > ui_font_score_ttc_face(&f_wqy_mono, false));
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    g_assets = argv[1];
    int expect_noto = atoi(argv[2]);

    verify_ttc_scoring();

    /* 1. Standard Linux / Steam Deck path */
    unsetenv("ALICEHUB_NO_SYSTEM_FONTS");
    unsetenv("ALICEHUB_UI_FONT");
    Picker p;
    memset(&p, 0, sizeof(p));
    assert(picker_load_fonts(&p));
    assert(p.face_count > 0 && p.faces[0] && p.faces[0]->family_name);
    if (expect_noto) {
        assert(strstr(p.faces[0]->family_name, "Noto Sans CJK SC") != NULL);
        assert(strstr(p.faces[0]->family_name, "Mono") == NULL);
        /* Verify runtime switch to JP face and back to SC face */
        picker_set_prefer_jp(&p, true);
        assert(p.faces[0] && strstr(p.faces[0]->family_name, "Noto Sans CJK JP") != NULL);
        picker_set_prefer_jp(&p, false);
        assert(p.faces[0] && strstr(p.faces[0]->family_name, "Noto Sans CJK SC") != NULL);
    } else {
        assert(strstr(p.faces[0]->family_name, "VL Gothic") == NULL);
        assert(strstr(p.faces[0]->family_name, "MTLc3m") == NULL);
    }
    verify_picker_uniform_strings(&p, "default");
    picker_free_faces(&p);
    if (p.glyph_cache) {
        for (size_t i = 0; i < PICKER_GLYPH_CACHE_SIZE; ++i) free(p.glyph_cache[i].bitmap);
        free(p.glyph_cache);
    }
    FT_Done_FreeType(p.library);

    /* 2. Bundled-only fallback path (no system CJK fonts installed) */
    setenv("ALICEHUB_NO_SYSTEM_FONTS", "1", 1);
    memset(&p, 0, sizeof(p));
    assert(picker_load_fonts(&p));
    assert(p.face_count > 0 && p.faces[0] && p.faces[0]->family_name);
    assert(strstr(p.faces[0]->family_name, "HanaMinA") != NULL);
    verify_picker_uniform_strings(&p, "bundled-only");
    picker_free_faces(&p);
    if (p.glyph_cache) {
        for (size_t i = 0; i < PICKER_GLYPH_CACHE_SIZE; ++i) free(p.glyph_cache[i].bitmap);
        free(p.glyph_cache);
    }
    FT_Done_FreeType(p.library);

    puts("PICKER_UNIFIED_FONT_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run(
                [str(picker_exe), str(assets), "1" if host_has_noto else "0"],
                check=True, capture_output=True, text=True,
            )
            self.assertIn("PICKER_UNIFIED_FONT_OK", res.stdout)

            menu_exe = root / "test_menu_fonts"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-DALICEHUB_LINUX", '-DALICEHUB_ENGINE="xsystem4"',
                    "-I", str(HUB.parent), "-I", str(HUB),
                    *cflags, "-x", "c", "-", "-o", str(menu_exe), *libs,
                ],
                input=r"""
#include "runtime_menu.c"
#include <assert.h>
#include <stdio.h>

static const char *g_assets;
bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel)
{
    int n = snprintf(out, HUB_PATH_SIZE, "%s/%s", g_assets, rel);
    return n > 0 && (size_t)n < HUB_PATH_SIZE;
}
const char *hub_root(void) { return "/tmp"; }
bool switch_capture_write(const char *d, const char *e, time_t t,
                          bool (*fn)(void *, const char *), void *c, char *f, size_t sz)
{ (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true; }
void switch_controls_release_touch(void) {}

static double cached_glyph_ink(const MenuCachedGlyph *g)
{
    double sum = 0.0;
    for (unsigned r = 0; r < g->rows; ++r) {
        const unsigned char *row = g->bitmap + (size_t)r * g->width;
        for (unsigned c = 0; c < g->width; ++c)
            sum += row[c] / 255.0;
    }
    return sum;
}

static void verify_menu_uniform_strings(const char *mode)
{
    static const char *const ui_strings[] = {
        "继续游戏",
        "保存截图",
        "我的游戏",
        "兰斯10 -决战-",
        "兰斯4.1 拯救药厂",
        "在线下载",
        "独立混音器",
    };
    assert(menu_cache.face != NULL);
    for (size_t s = 0; s < sizeof(ui_strings) / sizeof(*ui_strings); ++s) {
        const char *p = ui_strings[s];
        while (*p) {
            uint32_t cp = next_utf8(&p);
            if (cp >= 0x80u) {
                int *px_slot = NULL;
                FT_Face used = select_glyph_face(menu_cache.face, cp, &px_slot);
                if (used != menu_cache.face) {
                    fprintf(stderr, "Menu [%s] char U+%04X in '%s' fell back from '%s' to '%s'\n",
                            mode, cp, ui_strings[s],
                            menu_cache.face->family_name ? menu_cache.face->family_name : "?",
                            used && used->family_name ? used->family_name : "NULL");
                    abort();
                }
            }
        }
    }

    static const uint32_t jis_common[] = { 0x6E38, 0x4FDD, 0x5B58, 0x622A, 0x6211, 0x7684, 0x65AF, 0x72EC, 0x7ACB, 0x6DF7, 0x97F3, 0x5668 };
    static const uint32_t sc_only[]    = { 0x7EE7, 0x7EED, 0x620F, 0x56FE, 0x5170, 0x6218, 0x836F, 0x5382, 0x7EBF, 0x8F7D };
    double sum_common = 0.0, sum_sc = 0.0;
    for (size_t i = 0; i < sizeof(jis_common) / sizeof(*jis_common); ++i) {
        const MenuCachedGlyph *g = menu_glyph_cached(menu_cache.face, jis_common[i], 24);
        assert(g && g->width > 0);
        sum_common += cached_glyph_ink(g);
    }
    for (size_t i = 0; i < sizeof(sc_only) / sizeof(*sc_only); ++i) {
        const MenuCachedGlyph *g = menu_glyph_cached(menu_cache.face, sc_only[i], 24);
        assert(g && g->width > 0);
        sum_sc += cached_glyph_ink(g);
    }
    double avg_common = sum_common / (double)(sizeof(jis_common) / sizeof(*jis_common));
    double avg_sc = sum_sc / (double)(sizeof(sc_only) / sizeof(*sc_only));
    double ratio = avg_common / (avg_sc > 1.0 ? avg_sc : 1.0);
    if (ratio < 0.75 || ratio > 1.35) {
        fprintf(stderr, "Menu [%s] inconsistent stroke density: common=%.1f sc=%.1f ratio=%.2f\n",
                mode, avg_common, avg_sc, ratio);
        abort();
    }
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    g_assets = argv[1];
    int expect_noto = atoi(argv[2]);

    unsetenv("ALICEHUB_NO_SYSTEM_FONTS");
    unsetenv("ALICEHUB_UI_FONT");
    unsetenv("XSYSTEM4_FONT_FALLBACK");
    unsetenv("XSYSTEM35_FONT_FALLBACK");
    setenv("ALICEHUB_LANG", "zh", 1);

    /* 1. Even when engine requests VL-Gothic or MTLc3m, system unified CJK Sans wins */
    assert(ensure_menu_font("fonts/VL-Gothic-Regular.ttf"));
    assert(menu_cache.face && menu_cache.face->family_name);
    if (expect_noto) {
        assert(strstr(menu_cache.face->family_name, "Noto Sans CJK SC") != NULL);
        assert(strstr(menu_cache.face->family_name, "Mono") == NULL);
    } else {
        assert(strstr(menu_cache.face->family_name, "VL Gothic") == NULL);
    }
    verify_menu_uniform_strings("linux-xs4-zh");

    assert(ensure_menu_font("fonts/MTLc3m.ttf"));
    if (expect_noto)
        assert(strstr(menu_cache.face->family_name, "Noto Sans CJK SC") != NULL);
    verify_menu_uniform_strings("linux-xs35-zh");

    if (expect_noto) {
        setenv("ALICEHUB_LANG", "ja", 1);
        assert(ensure_menu_font("fonts/VL-Gothic-Regular.ttf"));
        assert(strstr(menu_cache.face->family_name, "Noto Sans CJK JP") != NULL);
        setenv("ALICEHUB_LANG", "zh", 1);
    }

    /* 2. Bundled-only fallback (no system CJK fonts): HanaMinA wins over VL-Gothic & MTLc3m */
    cleanup_menu_cache();
    setenv("ALICEHUB_NO_SYSTEM_FONTS", "1", 1);
    assert(ensure_menu_font("fonts/VL-Gothic-Regular.ttf"));
    assert(menu_cache.face && strstr(menu_cache.face->family_name, "HanaMinA") != NULL);
    verify_menu_uniform_strings("bundled-xs4");

    assert(ensure_menu_font("fonts/MTLc3m.ttf"));
    assert(menu_cache.face && strstr(menu_cache.face->family_name, "HanaMinA") != NULL);
    verify_menu_uniform_strings("bundled-xs35");

    puts("MENU_UNIFIED_FONT_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run(
                [str(menu_exe), str(assets), "1" if host_has_noto else "0"],
                check=True, capture_output=True, text=True,
            )
            self.assertIn("MENU_UNIFIED_FONT_OK", res.stdout)

    def test_switch_shared_font_priority_in_picker_and_runtime_menu(self):
        """On Nintendo Switch, both picker_renderer.h and runtime_menu.c must prioritize Switch
        OS shared fonts (ChineseSimplified/Standard unified sans) ahead of bundled VL-Gothic/HanaMinA,
        and fall back to unified HanaMinA before VL-Gothic if plInitialize fails."""
        probe_sdl_cflags = subprocess.run(["pkg-config", "--cflags", "sdl2"], capture_output=True, text=True)
        probe_sdl_libs = subprocess.run(["pkg-config", "--libs", "sdl2"], capture_output=True, text=True)
        if probe_sdl_cflags.returncode != 0 or probe_sdl_libs.returncode != 0:
            self.skipTest("host sdl2 package required for Switch runtime_menu font priority test")
        sdl_cflags = shlex.split(probe_sdl_cflags.stdout)
        sdl_libs = shlex.split(probe_sdl_libs.stdout)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
            (mock / "switch.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int Result;
#define R_SUCCEEDED(r) ((r) == 0)
#define R_FAILED(r) ((r) != 0)
#define RGB565_FROM_RGB8(r, g, b) ((u16)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
typedef struct { int unused; } NWindow;
typedef struct { int unused; } Framebuffer;
typedef struct { int unused; } PadState;
typedef struct { const unsigned char *address; size_t size; } PlFontData;
typedef int SetLanguage;
enum {
    PIXEL_FORMAT_RGB_565 = 4,
    PlServiceType_User = 0,
    PlSharedFontType_Standard = 0,
    PlSharedFontType_ChineseSimplified = 1,
    PlSharedFontType_ExtChineseSimplified = 2,
    PlSharedFontType_ChineseTraditional = 3,
    PlSharedFontType_KO = 4,
    PlSharedFontType_NintendoExt = 5,
    PlSharedFontType_Total = 6,
    SetLanguage_JA = 0,
    SetLanguage_ZHCN = 6,
    SetLanguage_ZHTW = 11,
    SetLanguage_ZHHANS = 15,
    SetLanguage_ZHHANT = 16,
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
};
Result plInitialize(int s);
void plExit(void);
Result plGetSharedFontByType(PlFontData *f, int t);
Result setInitialize(void);
void setExit(void);
Result setGetSystemLanguage(u64 *out);
Result setMakeLanguage(u64 code, SetLanguage *out);
NWindow *nwindowGetDefault(void);
Result nwindowSetDimensions(NWindow *w, u32 width, u32 height);
Result framebufferCreate(Framebuffer *fb, NWindow *w, u32 width, u32 height, int fmt, u32 num);
Result framebufferMakeLinear(Framebuffer *fb);
void framebufferClose(Framebuffer *fb);
void *framebufferBegin(Framebuffer *fb, u32 *stride);
void framebufferEnd(Framebuffer *fb);
void padInitializeDefault(PadState *p);
void padUpdate(PadState *p);
u64 padGetButtons(const PadState *p);
u32 padGetStyleSet(const PadState *p);
ssize_t decode_utf8(u32 *out, const u8 *in);
""",
                encoding="utf-8",
            )
            (mock / "ft2build.h").write_text('#pragma once\n#define FT_FREETYPE_H "ft_mock.h"\n', encoding="utf-8")
            (mock / "ft_mock.h").write_text(
                r"""#pragma once
#include <stddef.h>
#define FREETYPE_MAJOR 2
#define FT_LOAD_RENDER 0
#define FT_PIXEL_MODE_GRAY 2
typedef unsigned int FT_UInt;
typedef struct { unsigned rows, width; int pitch; unsigned char pixel_mode; unsigned char *buffer; } FT_Bitmap;
typedef struct { int x, y; } FT_Vector;
typedef struct { FT_Bitmap bitmap; int bitmap_left, bitmap_top; FT_Vector advance; int tag; } FT_GlyphSlotRec, *FT_GlyphSlot;
typedef struct { FT_GlyphSlot glyph; int tag; } FT_FaceRec, *FT_Face;
typedef void *FT_Library;
int FT_Init_FreeType(FT_Library *lib);
int FT_Done_FreeType(FT_Library lib);
int FT_New_Face(FT_Library lib, const char *path, long idx, FT_Face *face);
int FT_New_Memory_Face(FT_Library lib, const unsigned char *data, long size, long idx, FT_Face *face);
int FT_Done_Face(FT_Face face);
int FT_Set_Pixel_Sizes(FT_Face face, unsigned w, unsigned h);
unsigned int FT_Get_Char_Index(FT_Face face, unsigned long code);
int FT_Load_Char(FT_Face face, unsigned long code, int flags);
""",
                encoding="utf-8",
            )

            # 1. Switch Picker test
            sw_picker_exe = root / "test_sw_picker"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-D__SWITCH__", "-DALICEHUB_SWITCH_HUB",
                    "-I", str(mock), "-I", str(HUB.parent), "-I", str(HUB),
                    "-x", "c", "-", "-o", str(sw_picker_exe),
                ],
                input=r"""
#include "picker_renderer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum {
    TAG_STD = 100, TAG_SC = 101, TAG_EXT_SC = 102, TAG_TC = 103, TAG_KO = 104, TAG_NX = 105,
    TAG_HANA = 200, TAG_VLG = 201,
};

static FT_GlyphSlotRec g_slots[8];
static FT_FaceRec g_faces[8];
static bool g_pl_ok = true;
static int g_bundled_opens = 0;

static FT_Face make_face(int idx, int tag)
{
    g_slots[idx].tag = tag;
    g_faces[idx].glyph = &g_slots[idx];
    g_faces[idx].tag = tag;
    return &g_faces[idx];
}

int FT_Init_FreeType(FT_Library *lib) { *lib = (void *)1; return 0; }
int FT_Done_FreeType(FT_Library lib) { (void)lib; return 0; }
int FT_Done_Face(FT_Face face) { (void)face; return 0; }
int FT_Set_Pixel_Sizes(FT_Face face, unsigned w, unsigned h) { (void)face;(void)w;(void)h; return 0; }

int FT_New_Face(FT_Library lib, const char *path, long idx, FT_Face *face)
{
    (void)lib; (void)idx;
    g_bundled_opens++;
    if (strstr(path, "HanaMinA")) { *face = make_face(6, TAG_HANA); return 0; }
    if (strstr(path, "VL-Gothic")) { *face = make_face(7, TAG_VLG); return 0; }
    return 1;
}

int FT_New_Memory_Face(FT_Library lib, const unsigned char *data, long size, long idx, FT_Face *face)
{
    (void)lib; (void)size; (void)idx;
    int t = (int)data[0];
    *face = make_face(t, TAG_STD + t);
    return 0;
}

unsigned int FT_Get_Char_Index(FT_Face face, unsigned long cp)
{
    switch (face->tag) {
    case TAG_STD:    return (cp < 0x80u || (cp >= 0x3040u && cp <= 0x30FFu) || cp == 0x6E38u) ? 1u : 0u;
    case TAG_SC:     return (cp < 0x80u || (cp >= 0x4E00u && cp <= 0x9FFFu)) ? 1u : 0u;
    case TAG_EXT_SC: return (cp == 0x3400u) ? 1u : 0u;
    case TAG_HANA:   return (cp < 0x80u || (cp >= 0x4E00u && cp <= 0x9FFFu) || cp == 0x20000u) ? 1u : 0u;
    case TAG_VLG:    return (cp < 0x80u || cp == 0x6E38u) ? 1u : 0u;
    default:         return 0u;
    }
}

int FT_Load_Char(FT_Face face, unsigned long cp, int flags)
{
    (void)cp; (void)flags;
    face->glyph->tag = face->tag;
    return 0;
}

Result plInitialize(int s) { (void)s; return g_pl_ok ? 0 : 1; }
void plExit(void) {}
Result plGetSharedFontByType(PlFontData *f, int t)
{
    static const unsigned char ids[PlSharedFontType_Total] = {0, 1, 2, 3, 4, 5};
    if (!g_pl_ok || t < 0 || t >= PlSharedFontType_Total) return 1;
    f->address = &ids[t];
    f->size = 1;
    return 0;
}
NWindow *nwindowGetDefault(void) { return NULL; }
Result nwindowSetDimensions(NWindow *w, u32 a, u32 b) { (void)w;(void)a;(void)b; return 0; }
Result framebufferCreate(Framebuffer *fb, NWindow *w, u32 a, u32 b, int c, u32 d) { (void)fb;(void)w;(void)a;(void)b;(void)c;(void)d; return 0; }
Result framebufferMakeLinear(Framebuffer *fb) { (void)fb; return 0; }
void framebufferClose(Framebuffer *fb) { (void)fb; }
void *framebufferBegin(Framebuffer *fb, u32 *s) { (void)fb;(void)s; return NULL; }
void framebufferEnd(Framebuffer *fb) { (void)fb; }
ssize_t decode_utf8(u32 *out, const u8 *in) { *out = *in; return 1; }

int main(void)
{
    /* Case 1: Switch OS shared fonts available -> prioritized FIRST; bundled not opened eagerly! */
    g_pl_ok = true;
    g_bundled_opens = 0;
    Picker p;
    memset(&p, 0, sizeof(p));
    assert(picker_load_fonts(&p));
    assert(g_bundled_opens == 0);

    /* SC/default mode: BOTH common JIS+SC ('游' 0x6E38) and SC-only ('戏' 0x620F, '继' 0x7EE7, '兰' 0x5170)
     * resolve from PlSharedFontType_ChineseSimplified (100% uniform!). ASCII uses Standard! */
    assert(picker_glyph(&p, 0x6E38u)->tag == TAG_SC);
    assert(picker_glyph(&p, 0x620Fu)->tag == TAG_SC);
    assert(picker_glyph(&p, 0x7EE7u)->tag == TAG_SC);
    assert(picker_glyph(&p, 0x5170u)->tag == TAG_SC);
    assert(picker_glyph(&p, 'A')->tag == TAG_STD);
    assert(picker_glyph(&p, 0x3042u)->tag == TAG_STD); /* Hiragana falls through cleanly to Standard */
    assert(picker_glyph(&p, 0x3400u)->tag == TAG_EXT_SC);
    assert(g_bundled_opens == 0);

    /* Japanese UI mode: '游' prefers Standard (Japanese UD Shin Go) */
    picker_set_prefer_jp(&p, true);
    assert(picker_glyph(&p, 0x6E38u)->tag == TAG_STD);
    assert(picker_glyph(&p, 0x620Fu)->tag == TAG_SC);

    /* Rare Ext-B glyph missing from all Switch shared fonts lazy-loads bundled HanaMinA */
    assert(picker_glyph(&p, 0x20000u)->tag == TAG_HANA);
    assert(g_bundled_opens > 0);
    picker_close(&p);

    /* Case 2: plInitialize fails -> falls back to unified HanaMinA FIRST (bundled[0]), NOT VL-Gothic */
    g_pl_ok = false;
    memset(&p, 0, sizeof(p));
    assert(picker_load_fonts(&p));
    assert(p.bundled[0] && p.bundled[0]->tag == TAG_HANA);
    assert(p.bundled[1] && p.bundled[1]->tag == TAG_VLG);
    assert(picker_glyph(&p, 0x6E38u)->tag == TAG_HANA);
    assert(picker_glyph(&p, 0x620Fu)->tag == TAG_HANA);
    picker_close(&p);

    puts("SWITCH_PICKER_FONT_PRIORITY_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(sw_picker_exe)], check=True, capture_output=True, text=True)
            self.assertIn("SWITCH_PICKER_FONT_PRIORITY_OK", res.stdout)

            # 2. Switch Runtime Menu test
            sw_menu_exe = root / "test_sw_menu"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-D__SWITCH__", '-DALICEHUB_ENGINE="xsystem4"',
                    "-I", str(mock), "-I", str(HUB.parent), "-I", str(HUB),
                    *sdl_cflags,
                    "-x", "c", "-", "-o", str(sw_menu_exe), *sdl_libs,
                ],
                input=r"""
#include "runtime_menu.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum {
    TAG_STD = 100, TAG_SC = 101, TAG_EXT_SC = 102, TAG_TC = 103, TAG_KO = 104, TAG_NX = 105,
    TAG_HANA = 200, TAG_VLG = 201,
};

static FT_GlyphSlotRec g_slots[8];
static FT_FaceRec g_faces[8];
static bool g_pl_ok = true;

static FT_Face make_face(int idx, int tag)
{
    g_slots[idx].tag = tag;
    g_faces[idx].glyph = &g_slots[idx];
    g_faces[idx].tag = tag;
    return &g_faces[idx];
}

int FT_Init_FreeType(FT_Library *lib) { *lib = (void *)1; return 0; }
int FT_Done_FreeType(FT_Library lib) { (void)lib; return 0; }
int FT_Done_Face(FT_Face face) { (void)face; return 0; }
int FT_Set_Pixel_Sizes(FT_Face face, unsigned w, unsigned h) { (void)face;(void)w;(void)h; return 0; }
int FT_Load_Char(FT_Face face, unsigned long cp, int flags) { (void)face;(void)cp;(void)flags; return 0; }
int FT_New_Face(FT_Library lib, const char *path, long idx, FT_Face *face)
{
    (void)lib; (void)idx;
    if (strstr(path, "HanaMinA")) { *face = make_face(6, TAG_HANA); return 0; }
    if (strstr(path, "VL-Gothic")) { *face = make_face(7, TAG_VLG); return 0; }
    return 1;
}
int FT_New_Memory_Face(FT_Library lib, const unsigned char *data, long size, long idx, FT_Face *face)
{
    (void)lib; (void)size; (void)idx;
    int t = (int)data[0];
    *face = make_face(t, TAG_STD + t);
    return 0;
}
unsigned int FT_Get_Char_Index(FT_Face face, unsigned long cp)
{
    switch (face->tag) {
    case TAG_STD:  return (cp < 0x80u || cp == 0x6E38u) ? 1u : 0u;
    case TAG_SC:   return (cp < 0x80u || (cp >= 0x4E00u && cp <= 0x9FFFu)) ? 1u : 0u;
    case TAG_HANA: return (cp < 0x80u || (cp >= 0x4E00u && cp <= 0x9FFFu)) ? 1u : 0u;
    case TAG_VLG:  return (cp < 0x80u || cp == 0x6E38u) ? 1u : 0u;
    default:       return 0u;
    }
}
Result plInitialize(int s) { (void)s; return g_pl_ok ? 0 : 1; }
void plExit(void) {}
Result plGetSharedFontByType(PlFontData *f, int t)
{
    static const unsigned char ids[PlSharedFontType_Total] = {0, 1, 2, 3, 4, 5};
    if (!g_pl_ok || t < 0 || t >= PlSharedFontType_Total) return 1;
    f->address = &ids[t];
    f->size = 1;
    return 0;
}
Result setInitialize(void) { return 1; }
void setExit(void) {}
Result setGetSystemLanguage(u64 *out) { (void)out; return 1; }
Result setMakeLanguage(u64 c, SetLanguage *out) { (void)c;(void)out; return 1; }
void padInitializeDefault(PadState *p) { (void)p; }
void padUpdate(PadState *p) { (void)p; }
u64 padGetButtons(const PadState *p) { (void)p; return 0; }
u32 padGetStyleSet(const PadState *p) { (void)p; return 0; }
bool switch_capture_write(const char *d, const char *e, time_t t,
                          bool (*fn)(void *, const char *), void *c, char *f, size_t sz)
{ (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true; }
void switch_controls_release_touch(void) {}

int main(void)
{
    int *px = NULL;
    /* Case 1: Switch OS shared fonts available (ZH mode) */
    g_pl_ok = true;
    setenv("ALICEHUB_LANG", "zh", 1);
    assert(ensure_menu_font("romfs:/fonts/VL-Gothic-Regular.ttf"));
    assert(menu_cache.face && menu_cache.face->tag == TAG_SC);
    assert(select_glyph_face(menu_cache.face, 0x6E38u, &px)->tag == TAG_SC);
    assert(select_glyph_face(menu_cache.face, 0x620Fu, &px)->tag == TAG_SC);
    assert(select_glyph_face(menu_cache.face, 'A', &px)->tag == TAG_STD);

    /* Case 2: Switch OS shared fonts available (JA mode) */
    setenv("ALICEHUB_LANG", "ja", 1);
    assert(ensure_menu_font("romfs:/fonts/VL-Gothic-Regular.ttf"));
    assert(menu_cache.face && menu_cache.face->tag == TAG_STD);
    assert(select_glyph_face(menu_cache.face, 0x6E38u, &px)->tag == TAG_STD);

    /* Case 3: plInitialize fails -> unified HanaMinA wins over VL-Gothic */
    cleanup_menu_cache();
    g_pl_ok = false;
    setenv("ALICEHUB_LANG", "zh", 1);
    assert(ensure_menu_font("romfs:/fonts/VL-Gothic-Regular.ttf"));
    assert(menu_cache.face && menu_cache.face->tag == TAG_HANA);
    assert(select_glyph_face(menu_cache.face, 0x6E38u, &px)->tag == TAG_HANA);
    assert(select_glyph_face(menu_cache.face, 0x620Fu, &px)->tag == TAG_HANA);

    puts("SWITCH_MENU_FONT_PRIORITY_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(sw_menu_exe)], check=True, capture_output=True, text=True)
            self.assertIn("SWITCH_MENU_FONT_PRIORITY_OK", res.stdout)


class SwitchDeepAuditFixesTest(unittest.TestCase):
    @staticmethod
    def _sanitizer_flags():
        # GCC <= 12 libasan (e.g. Debian 12 devkitA64 container on high-entropy ASLR Ubuntu 24.04 kernels)
        # intermittently SIGSEGVs during ASan shadow init; use UBSan there and ASan+UBSan on Clang / GCC >= 13.
        try:
            ver = subprocess.check_output(["cc", "--version"], text=True, stderr=subprocess.STDOUT)
            if "clang" in ver.lower():
                return ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            major = int(subprocess.check_output(["cc", "-dumpversion"], text=True).strip().split(".")[0])
            if major >= 13:
                return ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
        except (OSError, ValueError, subprocess.CalledProcessError):
            pass
        return ["-fsanitize=undefined", "-fno-omit-frame-pointer"]

    def test_webdav_xml_next_tag_bounded_comment_scan_asan_ubsan(self):
        """xml_next_tag() must never read past non-NUL-terminated buffer end on unclosed <!--."""
        curl_probe = subprocess.run(["pkg-config", "--cflags", "--libs", "libcurl"], capture_output=True, text=True)
        if curl_probe.returncode != 0:
            self.skipTest("host libcurl required for webdav_sync ASan test")
        curl_flags = shlex.split(curl_probe.stdout)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            exe = root / "test_xml_oob"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    *self._sanitizer_flags(),
                    "-DALICEHUB_LINUX",
                    "-I", str(HUB), "-I", str(ENGINE / "include"),
                    str(HUB / "webdav_sync.c"), str(HUB / "model.c"),
                    str(ENGINE / "src/cJSON.c"),
                    "-x", "c", "-", "-o", str(exe), *curl_flags, "-lpthread",
                ],
                input=r"""
#include "webdav_sync.h"
#include "platform.h"
#include "save_store.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *hub_root(void) { return "."; }
bool hub_socket_acquire(void) { return false; }
void hub_socket_release(void) {}
void hub_curl_apply_ca(void *curl_handle) { (void)curl_handle; }
void hub_sha256_init(HubSha256 *ctx) { memset(ctx, 0, sizeof(*ctx)); }
void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len) { (void)ctx;(void)data;(void)len; }
void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32]) { (void)ctx; memset(hash, 0, 32); }
bool hub_save_run(const char *r, const HubGame *g, HubSaveOp a, const atomic_bool *s, HubSaveResult *res)
{ (void)r;(void)g;(void)a;(void)s;(void)res; return false; }

static void parse_exact_non_nul(const char *lit, size_t expected_entries)
{
    size_t n = strlen(lit);
    /* Exact-size heap allocation with NO NUL terminator so any 1-byte over-read trips ASan! */
    char *buf = malloc(n);
    assert(buf);
    memcpy(buf, lit, n);
    HubWebDavEntryList out = {0};
    assert(hub_webdav_parse_propfind(buf, n, "/dav/game/", "", &out));
    assert(out.count == expected_entries);
    hub_webdav_entry_list_free(&out);
    free(buf);
}

int main(void)
{
    parse_exact_non_nul("<!-- unclosed comment without terminator", 0);
    parse_exact_non_nul("<!-- trailing single dash -", 0);
    parse_exact_non_nul("<!-- trailing double dash --", 0);
    parse_exact_non_nul("<!--", 0);
    parse_exact_non_nul("<!-", 0);
    parse_exact_non_nul("<", 0);
    parse_exact_non_nul(
        "<!-- comment with - and -- inside -->"
        "<d:multistatus xmlns:d=\"DAV:\">"
        "<d:response><d:href>/dav/game/save1.asd</d:href>"
        "<d:propstat><d:status>HTTP/1.1 200 OK</d:status>"
        "<d:prop><d:getcontentlength>42</d:getcontentlength></d:prop>"
        "</d:propstat></d:response>"
        "<!-- trailing unclosed comment --",
        1);
    puts("XML_OOB_ASAN_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn("XML_OOB_ASAN_OK", res.stdout)

        src = (HUB / "webdav_sync.c").read_text(encoding="utf-8")
        self.assertNotIn('strstr(p + 4, "-->")', src)
        self.assertIn("curl_easy_reset(", src)
        self.assertIn("WebDavSession", src)
        # Verify P1 #6: local_list_free runs outside scan success branches.
        resolve_fn = src[src.index("bool hub_webdav_resolve_conflict("):]
        self.assertIn("}\n                local_list_free(&scanned);", resolve_fn)
        self.assertIn("}\n            local_list_free(&locals);", resolve_fn)

    def test_freetype_no_bitmap_and_mono_gray_guards_asan(self):
        """Both runtime_menu.c and picker_renderer.h must pass FT_LOAD_NO_BITMAP and guard non-gray bitmaps."""
        sdl_probe = subprocess.run(["pkg-config", "--cflags", "--libs", "sdl2"], capture_output=True, text=True)
        if sdl_probe.returncode != 0:
            self.skipTest("host sdl2 required for FreeType guard ASan test")
        sdl_cflags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2"], text=True))
        sdl_libs = shlex.split(subprocess.check_output(["pkg-config", "--libs", "sdl2"], text=True))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            mock = root / "mock"
            mock.mkdir()
            (mock / "switch.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int Result;
#define R_SUCCEEDED(r) ((r) == 0)
#define RGB565_FROM_RGB8(r, g, b) ((u16)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
typedef struct { int unused; } NWindow;
typedef struct { int unused; } Framebuffer;
typedef struct { int unused; } PadState;
typedef struct { const unsigned char *address; size_t size; } PlFontData;
typedef enum { SetLanguage_JA = 0, SetLanguage_ENUS = 1, SetLanguage_ZHCN = 6,
               SetLanguage_ZHTW = 11, SetLanguage_ZHHANS = 15, SetLanguage_ZHHANT = 16 } SetLanguage;
enum {
    PIXEL_FORMAT_RGB_565 = 4,
    PlServiceType_User = 0,
    PlSharedFontType_Standard = 0, PlSharedFontType_ChineseSimplified = 1,
    PlSharedFontType_ExtChineseSimplified = 2, PlSharedFontType_ChineseTraditional = 3,
    PlSharedFontType_KO = 4, PlSharedFontType_NintendoExt = 5, PlSharedFontType_Total = 6,
    HidNpadButton_A = 1ULL << 0, HidNpadButton_B = 1ULL << 1, HidNpadButton_X = 1ULL << 2,
    HidNpadButton_Y = 1ULL << 3, HidNpadButton_L = 1ULL << 6, HidNpadButton_R = 1ULL << 7,
    HidNpadButton_Left = 1ULL << 12, HidNpadButton_Up = 1ULL << 13,
    HidNpadButton_Right = 1ULL << 14, HidNpadButton_Down = 1ULL << 15,
    HidNpadButton_StickLLeft = 1ULL << 16, HidNpadButton_StickLUp = 1ULL << 17,
    HidNpadButton_StickLRight = 1ULL << 18, HidNpadButton_StickLDown = 1ULL << 19,
    HidNpadButton_StickRLeft = 1ULL << 20, HidNpadButton_StickRUp = 1ULL << 21,
    HidNpadButton_StickRRight = 1ULL << 22, HidNpadButton_StickRDown = 1ULL << 23,
    HidNpadButton_LeftSL = 1ULL << 24, HidNpadButton_LeftSR = 1ULL << 25,
    HidNpadButton_RightSL = 1ULL << 26, HidNpadButton_RightSR = 1ULL << 27,
    HidNpadStyleTag_NpadJoyLeft = 1, HidNpadStyleTag_NpadJoyRight = 2,
};
Result plInitialize(int s); void plExit(void);
Result plGetSharedFontByType(PlFontData *f, int t);
Result setInitialize(void); void setExit(void);
Result setGetSystemLanguage(u64 *out); Result setMakeLanguage(u64 c, SetLanguage *out);
NWindow *nwindowGetDefault(void);
Result nwindowSetDimensions(NWindow *w, u32 width, u32 height);
Result framebufferCreate(Framebuffer *fb, NWindow *w, u32 width, u32 height, int fmt, u32 num);
Result framebufferMakeLinear(Framebuffer *fb);
void framebufferClose(Framebuffer *fb);
void *framebufferBegin(Framebuffer *fb, u32 *stride);
void framebufferEnd(Framebuffer *fb);
void padInitializeDefault(PadState *p); void padUpdate(PadState *p);
u64 padGetButtons(const PadState *p); u32 padGetStyleSet(const PadState *p);
ssize_t decode_utf8(u32 *out, const u8 *in);
""",
                encoding="utf-8",
            )
            (mock / "ft2build.h").write_text('#pragma once\n#define FT_FREETYPE_H "ft_mock.h"\n', encoding="utf-8")
            (mock / "ft_mock.h").write_text(
                r"""#pragma once
#include <stddef.h>
#define FREETYPE_MAJOR 2
#define FT_LOAD_RENDER (1L << 2)
#define FT_LOAD_NO_BITMAP (1L << 3)
typedef enum {
    FT_PIXEL_MODE_NONE = 0,
    FT_PIXEL_MODE_MONO = 1,
    FT_PIXEL_MODE_GRAY = 2,
    FT_PIXEL_MODE_BGRA = 7
} FT_Pixel_Mode;
typedef unsigned int FT_UInt;
typedef struct { unsigned rows, width; int pitch; unsigned char pixel_mode; unsigned char *buffer; } FT_Bitmap;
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
unsigned int FT_Get_Char_Index(FT_Face face, unsigned long code);
int FT_Load_Char(FT_Face face, unsigned long code, int flags);
""",
                encoding="utf-8",
            )

            # Test both picker_renderer.h and runtime_menu.c under ASan/UBSan with exact-size mono & BGRA buffers
            exe = root / "test_ft_guards"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    *self._sanitizer_flags(),
                    "-D__SWITCH__", "-DALICEHUB_SWITCH_HUB", '-DALICEHUB_ENGINE="xsystem4"',
                    "-I", str(mock), "-I", str(HUB.parent), "-I", str(HUB),
                    *sdl_cflags,
                    "-x", "c", "-", "-o", str(exe), *sdl_libs,
                ],
                input=r"""
#include "picker_renderer.h"
#include "runtime_menu.c"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static FT_GlyphSlotRec g_slot;
static FT_FaceRec g_face = { .glyph = &g_slot };
static unsigned char *g_mono_buf;
static unsigned char *g_bgra_buf;
static int g_load_calls;

int FT_Init_FreeType(FT_Library *lib) { *lib = (void *)1; return 0; }
int FT_Done_FreeType(FT_Library lib) { (void)lib; return 0; }
int FT_Done_Face(FT_Face face) { (void)face; return 0; }
int FT_Set_Pixel_Sizes(FT_Face face, unsigned w, unsigned h) { (void)face;(void)w;(void)h; return 0; }
int FT_New_Face(FT_Library lib, const char *p, long i, FT_Face *f) { (void)lib;(void)p;(void)i; *f = &g_face; return 0; }
int FT_New_Memory_Face(FT_Library lib, const unsigned char *d, long s, long i, FT_Face *f) { (void)lib;(void)d;(void)s;(void)i; *f = &g_face; return 0; }
unsigned int FT_Get_Char_Index(FT_Face face, unsigned long cp) { (void)face;(void)cp; return 1u; }

int FT_Load_Char(FT_Face face, unsigned long cp, int flags)
{
    /* Must ALWAYS pass FT_LOAD_RENDER | FT_LOAD_NO_BITMAP! */
    assert((flags & (FT_LOAD_RENDER | FT_LOAD_NO_BITMAP)) == (FT_LOAD_RENDER | FT_LOAD_NO_BITMAP));
    ++g_load_calls;
    face->glyph->advance.x = 16 << 6;
    face->glyph->bitmap_left = 0;
    face->glyph->bitmap_top = 8;
    if (cp == 'M') {
        /* 1-bit mono bitmap: 16x8 => pitch = 2, exact 16-byte buffer! Over-reading as 8-bit gray crashes ASan. */
        face->glyph->bitmap.width = 16;
        face->glyph->bitmap.rows = 8;
        face->glyph->bitmap.pitch = 2;
        face->glyph->bitmap.pixel_mode = FT_PIXEL_MODE_MONO;
        face->glyph->bitmap.buffer = g_mono_buf;
    } else if (cp == 'B') {
        /* Unsupported BGRA mode with short pitch must be ignored without reading past buffer. */
        face->glyph->bitmap.width = 16;
        face->glyph->bitmap.rows = 8;
        face->glyph->bitmap.pitch = 4;
        face->glyph->bitmap.pixel_mode = FT_PIXEL_MODE_BGRA;
        face->glyph->bitmap.buffer = g_bgra_buf;
    } else {
        /* Negative pitch must be safely ignored. */
        face->glyph->bitmap.width = 8;
        face->glyph->bitmap.rows = 8;
        face->glyph->bitmap.pitch = -8;
        face->glyph->bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
        face->glyph->bitmap.buffer = g_bgra_buf;
    }
    return 0;
}

Result plInitialize(int s) { (void)s; return 1; }
void plExit(void) {}
Result plGetSharedFontByType(PlFontData *f, int t) { (void)f;(void)t; return 1; }
Result setInitialize(void) { return 1; }
void setExit(void) {}
Result setGetSystemLanguage(u64 *out) { (void)out; return 1; }
Result setMakeLanguage(u64 c, SetLanguage *out) { (void)c;(void)out; return 1; }
NWindow *nwindowGetDefault(void) { return NULL; }
Result nwindowSetDimensions(NWindow *w, u32 a, u32 b) { (void)w;(void)a;(void)b; return 0; }
Result framebufferCreate(Framebuffer *fb, NWindow *w, u32 a, u32 b, int c, u32 d) { (void)fb;(void)w;(void)a;(void)b;(void)c;(void)d; return 0; }
Result framebufferMakeLinear(Framebuffer *fb) { (void)fb; return 0; }
void framebufferClose(Framebuffer *fb) { (void)fb; }
void *framebufferBegin(Framebuffer *fb, u32 *s) { (void)fb;(void)s; return NULL; }
void framebufferEnd(Framebuffer *fb) { (void)fb; }
void padInitializeDefault(PadState *p) { (void)p; }
void padUpdate(PadState *p) { (void)p; }
u64 padGetButtons(const PadState *p) { (void)p; return 0; }
u32 padGetStyleSet(const PadState *p) { (void)p; return 0; }
ssize_t decode_utf8(u32 *out, const u8 *in) { *out = *in; return 1; }
bool switch_capture_write(const char *d, const char *e, time_t t, bool (*fn)(void *, const char *), void *c, char *f, size_t sz)
{ (void)d;(void)e;(void)t;(void)fn;(void)c;(void)f;(void)sz; return true; }
void switch_controls_release_touch(void) {}

int main(void)
{
    g_mono_buf = malloc(16);
    g_bgra_buf = malloc(4);
    assert(g_mono_buf && g_bgra_buf);
    memset(g_mono_buf, 0xFF, 16);
    memset(g_bgra_buf, 0xAA, 4);

    /* 1. Picker cached + uncached paths */
    u16 *fb = calloc((size_t)PICKER_WIDTH * PICKER_HEIGHT, sizeof(u16));
    assert(fb);
    Picker p;
    memset(&p, 0, sizeof(p));
    p.pixels = fb;
    p.stride = PICKER_WIDTH;
    assert(picker_load_fonts(&p));
    picker_text(&p, 10, 20, 200, 0xFFFFFFu, "MBN");
    assert(fb[12 * PICKER_WIDTH + 10] != 0); /* Mono 'M' unpacked cleanly! */
    /* Also test uncached fallback when glyph_cache is NULL */
    PickerCachedGlyph *saved_picker_cache = p.glyph_cache;
    p.glyph_cache = NULL;
    memset(fb, 0, (size_t)PICKER_WIDTH * PICKER_HEIGHT * sizeof(u16));
    picker_text(&p, 10, 20, 200, 0xFFFFFFu, "MBN");
    assert(fb[12 * PICKER_WIDTH + 10] != 0);
    p.glyph_cache = saved_picker_cache;
    picker_close(&p);
    free(fb);

    /* 2. Runtime menu cached + uncached paths */
    assert(ensure_menu_font("mock.ttf"));
    SDL_Surface *panel = SDL_CreateRGBSurfaceWithFormat(0, 128, 64, 32, SDL_PIXELFORMAT_RGBA32);
    assert(panel);
    memset(panel->pixels, 0, (size_t)panel->h * (size_t)panel->pitch);
    text(panel, menu_cache.face, 10, 20, 120, 16, 0xFFFFFFu, "MBN");
    const Uint8 *px = (const Uint8 *)panel->pixels + 12 * panel->pitch + 10 * 4;
    assert(px[0] == 255 && px[1] == 255 && px[2] == 255); /* Mono 'M' unpacked cleanly! */

    /* Exercise uncached fallback path when menu_cache.glyphs == NULL */
    MenuCachedGlyph *saved = menu_cache.glyphs;
    menu_cache.glyphs = NULL;
    memset(panel->pixels, 0, (size_t)panel->h * (size_t)panel->pitch);
    text(panel, menu_cache.face, 10, 20, 120, 16, 0xFFFFFFu, "MBN");
    assert(px[0] == 255 && px[1] == 255 && px[2] == 255);
    menu_cache.glyphs = saved;

    SDL_FreeSurface(panel);
    cleanup_menu_cache();
    free(g_mono_buf);
    free(g_bgra_buf);
    assert(g_load_calls >= 12);
    puts("FT_GUARDS_ASAN_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn("FT_GUARDS_ASAN_OK", res.stdout)

    def test_webdav_screen_stack_size_leak_and_conflict_reap(self):
        """webdav_screen.c must set 512 KiB worker stack, allocate job_lib_games inside start_job, and reap in conflict_action_input."""
        src = (HUB / "webdav_screen.c").read_text(encoding="utf-8")
        start_job_fn = src[src.index("static bool start_job("):src.index("bool hub_webdav_worker_busy(")]
        self.assertIn("pthread_attr_init(&attr)", start_job_fn)
        self.assertIn("pthread_attr_setstacksize(&attr, 512 * 1024)", start_job_fn)
        self.assertIn("pthread_create(&worker, &attr, worker_main, NULL)", start_job_fn)
        self.assertIn("pthread_attr_destroy(&attr)", start_job_fn)
        self.assertIn("if (kind == WD_JOB_SYNC_ALL && app)", start_job_fn)
        # Ensure allocation occurs AFTER preconditions (worker_running & hub_https_ready checks)
        self.assertLess(start_job_fn.index("if (worker_running)"), start_job_fn.index("malloc(lib->count"))
        self.assertLess(start_job_fn.index("!hub_https_ready()"), start_job_fn.index("malloc(lib->count"))

        # Ensure conflict_action_input reaps finished workers before checking worker_running
        conflict_fn = src[src.index("static bool conflict_action_input("):src.index("static const char *setting_label(")]
        self.assertLess(conflict_fn.index("finish_worker_if_done(app);"), conflict_fn.index("if (worker_running)"))

    def test_sdl_upscaler_compiles_cleanly_and_caches_pool_failure(self):
        """cmake/sdl_upscaler.c must compile cleanly with -Wall -Wextra -Werror and gate retries via pool_failed."""
        sdl_probe = subprocess.run(["pkg-config", "--cflags", "sdl2"], capture_output=True, text=True)
        if sdl_probe.returncode != 0:
            self.skipTest("host sdl2 required for sdl_upscaler compile test")
        sdl_cflags = shlex.split(sdl_probe.stdout)
        with tempfile.TemporaryDirectory() as tmp:
            obj = Path(tmp) / "sdl_upscaler.o"
            subprocess.run(
                [
                    "gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-c", str(REPO / "cmake/sdl_upscaler.c"), *sdl_cflags, "-o", str(obj),
                ],
                check=True,
            )
            self.assertTrue(obj.exists())
        hdr = (REPO / "cmake/sdl_upscaler.h").read_text(encoding="utf-8")
        src = (REPO / "cmake/sdl_upscaler.c").read_text(encoding="utf-8")
        self.assertIn("bool pool_failed;", hdr)
        self.assertIn("!state->pool_failed", src)
        self.assertIn("state->pool_failed = true;", src)

    def test_hub_ambient_bg_lut_exactness_and_touch_overlay_batching_asan(self):
        """Precomputed ambient bg LUT matches picker_ambient_bg bit-for-bit, and touch overlay batches via SDL_RenderFillRects."""
        try:
            cflags = shlex.split(subprocess.check_output(["pkg-config", "--cflags", "sdl2", "freetype2", "libpng"], text=True, stderr=subprocess.DEVNULL))
            libs = shlex.split(subprocess.check_output(["pkg-config", "--libs", "sdl2", "freetype2", "libpng"], text=True, stderr=subprocess.DEVNULL))
            has_host_gfx = True
        except (FileNotFoundError, subprocess.CalledProcessError):
            cflags = []
            libs = []
            has_host_gfx = False
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            if has_host_gfx:
                exe_bg = root / "test_ambient_lut"
                subprocess.run(
                    [
                        "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                        *self._sanitizer_flags(),
                        "-DALICEHUB_LINUX",
                        "-I", str(HUB.parent), "-I", str(HUB), *cflags,
                        "-x", "c", "-", "-o", str(exe_bg), *libs,
                    ],
                    input=r"""
#include <SDL.h>
#include "picker_renderer.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool hub_asset_path(char out[HUB_PATH_SIZE], const char *rel) { (void)out;(void)rel; return false; }

int main(void)
{
    size_t count = (size_t)PICKER_WIDTH * PICKER_HEIGHT;
    u16 *ref = malloc(count * sizeof(u16));
    u16 *fast = malloc(count * sizeof(u16));
    assert(ref && fast);

    PickerAmbientBg cache;
    assert(picker_ambient_bg_init(&cache, PICKER_WIDTH, PICKER_HEIGHT));

    static const unsigned accents[] = { ACCENT_ROSE, ACCENT_CYAN, ACCENT_AMBER, PRIMARY };
    for (size_t i = 0; i < sizeof(accents) / sizeof(*accents); ++i) {
        picker_ambient_bg(ref, PICKER_WIDTH, PICKER_HEIGHT, accents[i]);
        picker_ambient_bg_render(&cache, fast, accents[i], i == 0);
        assert(memcmp(ref, fast, count * sizeof(u16)) == 0);
    }

    picker_ambient_bg_free(&cache);
    free(ref);
    free(fast);
    puts("AMBIENT_LUT_EXACT_OK");
    return 0;
}
""",
                    text=True,
                    check=True,
                )
                res_bg = subprocess.run([str(exe_bg)], check=True, capture_output=True, text=True)
                self.assertIn("AMBIENT_LUT_EXACT_OK", res_bg.stdout)

            # Verify switch_controls_draw_sdl batches via SDL_RenderFillRects with horizontal run coalescing
            mock = root / "mock_sdl"
            mock.mkdir()
            (mock / "SDL.h").write_text(
                r"""#pragma once
#include <stdbool.h>
#include <stdint.h>
#define SDL_MAJOR_VERSION 2
#define SDL_arraysize(a) (sizeof(a) / sizeof((a)[0]))
#define SDL_TOUCH_MOUSEID ((uint32_t)-1)
#define SDL_MOUSE_TOUCHID ((SDL_TouchID)-1)
#define SDL_BLENDMODE_BLEND 1
typedef int64_t SDL_TouchID;
typedef int64_t SDL_FingerID;
typedef int SDL_BlendMode;
typedef struct SDL_Window { int w, h; } SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_GameController SDL_GameController;
typedef struct { int x, y, w, h; } SDL_Rect;
typedef struct { uint8_t r, g, b, a; } SDL_Color;
typedef enum {
    SDL_CONTROLLER_BUTTON_A = 0, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_Y,
    SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_GUIDE, SDL_CONTROLLER_BUTTON_START,
    SDL_CONTROLLER_BUTTON_LEFTSTICK, SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT
} SDL_GameControllerButton;
typedef enum {
    SDL_CONTROLLER_AXIS_LEFTX = 0, SDL_CONTROLLER_AXIS_LEFTY,
    SDL_CONTROLLER_AXIS_RIGHTX, SDL_CONTROLLER_AXIS_RIGHTY,
    SDL_CONTROLLER_AXIS_TRIGGERLEFT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT
} SDL_GameControllerAxis;
enum {
    SDL_APP_WILLENTERBACKGROUND = 1, SDL_APP_DIDENTERBACKGROUND,
    SDL_MULTIGESTURE, SDL_FINGERDOWN, SDL_FINGERMOTION, SDL_FINGERUP,
    SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP, SDL_MOUSEMOTION
};
typedef struct { SDL_TouchID touchId; SDL_FingerID fingerId; float x, y; } SDL_TouchFingerEvent;
typedef struct { SDL_TouchID touchId; } SDL_MultiGestureEvent;
typedef struct { uint32_t which; int x, y; } SDL_MouseButtonEvent;
typedef struct { uint32_t which; int x, y; } SDL_MouseMotionEvent;
typedef struct {
    uint32_t type;
    SDL_TouchFingerEvent tfinger;
    SDL_MultiGestureEvent mgesture;
    SDL_MouseButtonEvent button;
    SDL_MouseMotionEvent motion;
} SDL_Event;
uint8_t SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b);
int16_t SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a);
int SDL_GetNumTouchFingers(SDL_TouchID t);
void SDL_GetWindowSize(SDL_Window *w, int *pw, int *ph);
int SDL_SetRenderDrawColor(SDL_Renderer *r, uint8_t a, uint8_t b, uint8_t c, uint8_t d);
int SDL_RenderFillRect(SDL_Renderer *r, const SDL_Rect *rc);
int SDL_RenderFillRects(SDL_Renderer *r, const SDL_Rect *rects, int count);
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h);
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h);
int SDL_GetRenderDrawColor(SDL_Renderer *r, uint8_t *a, uint8_t *b, uint8_t *c, uint8_t *d);
int SDL_GetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode *m);
int SDL_SetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode m);
""",
                encoding="utf-8",
            )
            (root / "sdmc:/switch/alicehub").mkdir(parents=True)
            exe_touch = root / "test_touch_batch"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    *self._sanitizer_flags(),
                    "-I", str(mock), "-I", str(HUB),
                    str(HUB / "model.c"), str(HUB / "controller_profile.c"),
                    str(HUB / "controller_runtime.c"),
                    "-x", "c", "-", "-o", str(exe_touch),
                ],
                input=r"""
#include "controller_runtime.h"
#include <assert.h>
#include <stdio.h>

static int g_fill_rect_calls;
static int g_fill_rects_calls;
static int g_total_batched_rects;
static int g_total_glyph_area;
static SDL_Color g_cur_color;

uint8_t SDL_GameControllerGetButton(SDL_GameController *c, SDL_GameControllerButton b) { (void)c;(void)b; return 0; }
int16_t SDL_GameControllerGetAxis(SDL_GameController *c, SDL_GameControllerAxis a) { (void)c;(void)a; return 0; }
int SDL_GetNumTouchFingers(SDL_TouchID t) { (void)t; return 0; }
void SDL_GetWindowSize(SDL_Window *w, int *pw, int *ph) { *pw = w->w; *ph = w->h; }
int SDL_SetRenderDrawColor(SDL_Renderer *r, uint8_t a, uint8_t b, uint8_t c, uint8_t d) { (void)r; g_cur_color = (SDL_Color){a,b,c,d}; return 0; }
int SDL_RenderFillRect(SDL_Renderer *r, const SDL_Rect *rc) { (void)r;(void)rc; ++g_fill_rect_calls; return 0; }
int SDL_RenderFillRects(SDL_Renderer *r, const SDL_Rect *rects, int count) {
    (void)r;
    ++g_fill_rects_calls;
    g_total_batched_rects += count;
    if (g_cur_color.r == 244 && g_cur_color.g == 248 && g_cur_color.b == 255) {
        for (int i = 0; i < count; ++i)
            g_total_glyph_area += rects[i].w * rects[i].h;
    }
    return 0;
}
void SDL_RenderGetLogicalSize(SDL_Renderer *r, int *w, int *h) { (void)r; *w = 1280; *h = 720; }
int SDL_GetRendererOutputSize(SDL_Renderer *r, int *w, int *h) { (void)r; *w = 1280; *h = 720; return 0; }
int SDL_GetRenderDrawColor(SDL_Renderer *r, uint8_t *a, uint8_t *b, uint8_t *c, uint8_t *d) { (void)r; *a=*b=*c=*d=0; return 0; }
int SDL_GetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode *m) { (void)r; *m = 0; return 0; }
int SDL_SetRenderDrawBlendMode(SDL_Renderer *r, SDL_BlendMode m) { (void)r;(void)m; return 0; }

static int g_ref_glyph_area;
static int g_ref_glyph_rects;
static void count_ref(void *ctx, const SDL_Rect *rect, SDL_Color color) {
    (void)ctx;
    if (color.r == 244 && color.g == 248 && color.b == 255) {
        ++g_ref_glyph_rects;
        g_ref_glyph_area += rect->w * rect->h;
    }
}

int main(void)
{
    ControllerProfile profile;
    controller_profile_defaults(&profile);
    profile.touch_enabled = true;
    assert(controller_profile_save(HUB_ROOT, NULL, &profile));
    switch_controls_load("xsystem4", "xsystem4/games/Rance10");

    switch_controls_draw(1280, 720, count_ref, NULL);
    switch_controls_draw_sdl((SDL_Renderer *)1);

    assert(g_fill_rect_calls == 0);
    assert(g_fill_rects_calls == 3); /* idle: 1 border batch + 1 fill batch + 1 coalesced glyph batch */
    assert(g_total_glyph_area == g_ref_glyph_area); /* exact same glyph pixel coverage! */
    assert(g_total_batched_rects < g_ref_glyph_rects); /* horizontal runs coalesced! */
    puts("TOUCH_BATCH_ASAN_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res_touch = subprocess.run([str(exe_touch)], cwd=root, check=True, capture_output=True, text=True)
            self.assertIn("TOUCH_BATCH_ASAN_OK", res_touch.stdout)

        # Structural guards for Perf #7, #9, #10, #13
        import_src = (HUB / "import_screen.c").read_text(encoding="utf-8")
        self.assertIn("hub_monotonic_ns()", import_src)
        self.assertIn("UINT64_C(100000000)", import_src)

        plat_sw = (HUB / "platform_switch.c").read_text(encoding="utf-8")
        sys_lang_fn = plat_sw[plat_sw.index("int hub_system_language(void)"):plat_sw.index("static pthread_mutex_t exit_lock_mutex")]
        self.assertIn("static bool cached;", sys_lang_fn)

        support_src = (HUB / "support_ui.c").read_text(encoding="utf-8")
        self.assertIn("log_available_cached(", support_src)

        rm_src = (HUB / "runtime_menu.c").read_text(encoding="utf-8")
        self.assertIn("data_dirty", rm_src)
        self.assertIn("redraw_dirty", rm_src)
        self.assertIn("menu_cache.bg_cache", rm_src)
        self.assertIn("begin_menu_lang_session", rm_src)


class HandheldReviewFixesRegressionTest(unittest.TestCase):
    def test_merge_disc_closes_dir_before_rename(self):
        """Switch fsdev invariant: merge_disc() must call closedir() before rename()."""
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            lib = work / "library"
            lib.mkdir()
            archive_path = work / "MultiDiscGame.zip"
            with zipfile.ZipFile(archive_path, "w", zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("Disc1/System40.ini", 'CodeName = "Demo.ain"\n')
                zf.writestr("Disc1/Demo.ain", b"ain-payload")
                zf.writestr("Disc1/DemoCG.afa", b"cg-disc1")
                zf.writestr("Disc2/DemoSound.afa", b"sound-disc2")
                zf.writestr("Disc2/DemoVoice.afa", b"voice-disc2")
                zf.writestr("Disc2/Sub/DemoExtra.afa", b"extra-disc2")

            exe = work / "test_merge_disc_fsdev"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-I", str(HUB),
                    *(str(HUB / s) for s in (
                        "model.c", "fs_util.c", "install_transaction.c",
                        "local_import.c", "import_zip.c", "import_iso.c", "import_fdi.c",
                    )),
                    "-x", "c", "-", "-lz",
                    "-Wl,--wrap=opendir", "-Wl,--wrap=closedir", "-Wl,--wrap=rename",
                    "-o", str(exe),
                ],
                input=r"""
#include "local_import.h"
#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

DIR *__real_opendir(const char *);
int __real_closedir(DIR *);
int __real_rename(const char *, const char *);

typedef struct {
    DIR *dir;
    char path[HUB_PATH_SIZE];
} OpenDir;

static OpenDir g_open[128];
static size_t g_open_count;
static int g_disc_renames;
static int g_violations;

DIR *__wrap_opendir(const char *path)
{
    DIR *d = __real_opendir(path);
    if (d && g_open_count < sizeof(g_open) / sizeof(*g_open)) {
        g_open[g_open_count].dir = d;
        snprintf(g_open[g_open_count].path, sizeof(g_open[g_open_count].path), "%s", path);
        ++g_open_count;
    }
    return d;
}

int __wrap_closedir(DIR *d)
{
    for (size_t i = 0; i < g_open_count; ++i) {
        if (g_open[i].dir == d) {
            g_open[i] = g_open[--g_open_count];
            break;
        }
    }
    return __real_closedir(d);
}

static bool same_or_ancestor(const char *dir, const char *path)
{
    size_t len = strlen(dir);
    while (len > 1 && dir[len - 1] == '/')
        --len;
    if (strncmp(path, dir, len) != 0)
        return false;
    return path[len] == '\0' || path[len] == '/';
}

int __wrap_rename(const char *oldpath, const char *newpath)
{
    if (strstr(oldpath, "Disc2"))
        ++g_disc_renames;
    for (size_t i = 0; i < g_open_count; ++i) {
        if (same_or_ancestor(g_open[i].path, oldpath) ||
            same_or_ancestor(g_open[i].path, newpath)) {
            fprintf(stderr, "FSDEV VIOLATION: rename(%s -> %s) while DIR* open on %s\n",
                    oldpath, newpath, g_open[i].path);
            ++g_violations;
        }
    }
    return __real_rename(oldpath, newpath);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    HubGame game;
    char error[160] = {0};
    assert(hub_local_import(argv[1], argv[2], NULL, &game, error));
    assert(g_disc_renames >= 3);
    assert(g_violations == 0);
    assert(g_open_count == 0);
    puts("MERGE_DISC_FSDEV_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe), str(lib), str(archive_path)], capture_output=True, text=True, check=True)
            self.assertIn("MERGE_DISC_FSDEV_OK", res.stdout)
            installed = lib / "xsystem4/games/MultiDiscGame"
            self.assertEqual((installed / "DemoCG.afa").read_bytes(), b"cg-disc1")
            self.assertEqual((installed / "DemoSound.afa").read_bytes(), b"sound-disc2")
            self.assertEqual((installed / "DemoVoice.afa").read_bytes(), b"voice-disc2")
            self.assertEqual((installed / "DemoExtra.afa").read_bytes(), b"extra-disc2")

    def test_mods_screen_local_path_error_uses_hub_browse_root(self):
        """mods_screen.c must report hub_browse_root() (e.g. ux0:/ on Vita) instead of hardcoded sdmc:/."""
        mods_src = (HUB / "mods_screen.c").read_text(encoding="utf-8")
        self.assertNotIn('hub_is_absolute_browse_path("/") ? "/" : "sdmc:/"', mods_src)
        self.assertIn("hub_browse_root()", mods_src)

        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            game_dir = work / "xsystem4/games/Rance10"
            game_dir.mkdir(parents=True)
            (game_dir / "Rance10.ain").write_bytes(b"ain")
            exe = work / "test_mods_browse_root"
            subprocess.run(
                [
                    "cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-DALICEHUB_LINUX",
                    "-I", str(HUB), "-I", str(ENGINE / "include"),
                    *(str(HUB / f"{s}.c") for s in (
                        "model", "fs_util", "install_transaction", "mods_catalog", "mods_install",
                        "mods_screen", "local_import", "import_zip", "import_iso", "import_fdi",
                    )),
                    str(ENGINE / "src/cJSON.c"), "-x", "c", "-", "-o", str(exe),
                    "-larchive", "-lz", "-lpthread",
                ],
                input=r"""
#include "mods.h"
#include "online_download.h"
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

void hub_register_mods(HubApp *);

static char g_root[HUB_PATH_SIZE];
static const HubScreen *g_screens[8];
static size_t g_screen_count;
static char g_last_toast[256];

const char *hub_root(void) { return g_root; }
uint64_t hub_monotonic_ns(void) { static uint64_t t; return t += UINT64_C(200000000); }
bool hub_progress_publish(const HubProgress *p) { (void)p; return true; }
size_t hub_progress_snapshot(HubProgress *p, size_t c) { (void)p; (void)c; return 0; }
void hub_progress_remove(const char *id) { (void)id; }
void hub_notify_redraw(void) {}
bool hub_socket_acquire(void) { return true; }
void hub_socket_release(void) {}
bool hub_https_ready(void) { return true; }
bool hub_online_access_enabled(void) { return false; }
bool hub_online_worker_busy(void) { return false; }
void hub_exit_lock(void) {}
void hub_exit_unlock(void) {}
void hub_lifecycle_register(HubLifecycleNode *n, HubLifecycleCallback cb, void *ctx) { (void)n; (void)cb; (void)ctx; }
void hub_lifecycle_unregister(HubLifecycleNode *n) { (void)n; }
void hub_toast(HubApp *a, const char *m) { (void)a; snprintf(g_last_toast, sizeof(g_last_toast), "%s", m ? m : ""); }
void hub_dialog(HubApp *a, const char *t, const char *d) { (void)a; (void)t; (void)d; }
bool hub_pop(HubApp *a) { (void)a; return true; }
bool hub_push(HubApp *a, const char *id, const HubGame *g) { (void)a; (void)id; (void)g; return true; }
bool hub_refresh_library(HubApp *a) { (void)a; return true; }
void hub_details_invalidate(void) {}
void hub_heading(HubApp *a, const char *t, const char *s) { (void)a; (void)t; (void)s; }
void hub_empty(HubApp *a, const char *t, const char *d) { (void)a; (void)t; (void)d; }
void hub_hints_extra(HubApp *a, const char *c, const char *b, const char *act, const char *sec, bool p) {
    (void)a; (void)c; (void)b; (void)act; (void)sec; (void)p;
}
void hub_list(HubApp *a, size_t count, size_t focus, HubItems fn, const void *data) {
    (void)a; (void)count; (void)focus; (void)fn; (void)data;
}
bool hub_move_focus(size_t *f, size_t count, size_t cols, size_t page, HubInput in) {
    (void)f; (void)count; (void)cols; (void)page; (void)in; return false;
}
const char *hub_storage_label(void) { return "Memory Card (ux0)"; }
const char *hub_browse_root(void) { return "ux0:/"; }
bool hub_is_absolute_browse_path(const char *p) { return p && strncmp(p, "ux0:/", 5) == 0; }
bool hub_set_clipboard_text(const char *t) { (void)t; return false; }
bool hub_text_prompt(HubApp *a, const char *h, const char *g, const char *init, bool num, char *out, size_t cap) {
    (void)a; (void)h; (void)g; (void)num;
    assert(init && strcmp(init, "ux0:/") == 0);
    snprintf(out, cap, "relative/patch.zip");
    return true;
}
bool hub_register_screen(HubApp *a, const HubScreen *s) {
    (void)a;
    g_screens[g_screen_count++] = s;
    return true;
}
bool hub_register_action(HubApp *a, HubActionGroup g, const HubActionEntry *e) {
    (void)a; (void)g; (void)e; return true;
}
bool online_fetch_json(const char *id, const char *rel, size_t limit, char **out, OnlineTransfer *t) {
    (void)id; (void)rel; (void)limit; (void)out; (void)t; return false;
}
bool online_fetch_verified_to(const char *id, const OnlineEntry *e, const char *dest, OnlineTransfer *t) {
    (void)id; (void)e; (void)dest; (void)t; return false;
}
void online_transfer_cleanup(OnlineTransfer *t) { (void)t; }

static const HubScreen *find_screen(const char *id)
{
    for (size_t i = 0; i < g_screen_count; ++i)
        if (!strcmp(g_screens[i]->id, id))
            return g_screens[i];
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(g_root, sizeof(g_root), "%s", argv[1]);
    hub_language_apply(HUB_LANG_EN, 0);
    hub_register_mods(NULL);
    HubGame game;
    assert(hub_game_init(&game, HUB_XSYSTEM4, "Rance10"));
    const HubScreen *cats = find_screen("mods.categories");
    const HubScreen *releases = find_screen("mods.releases");
    assert(cats && releases);
    size_t focus = (size_t)-1;
    cats->draw(NULL, &focus, &game);
    assert(cats->input(NULL, &focus, &game, HUB_CONFIRM));
    size_t rfocus = 0;
    releases->draw(NULL, &rfocus, &game);
    assert(releases->input(NULL, &rfocus, &game, HUB_ACTION));
    assert(strstr(g_last_toast, "ux0:/") != NULL);
    assert(strstr(g_last_toast, "sdmc:/") == NULL);
    puts("MODS_BROWSE_ROOT_VITA_OK");
    return 0;
}
""",
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe), str(work)], capture_output=True, text=True, check=True)
            self.assertIn("MODS_BROWSE_ROOT_VITA_OK", res.stdout)



