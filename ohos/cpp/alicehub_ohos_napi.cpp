#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <napi/native_api.h>

#include "archive_ohos.h"
#include "ohos_engine_platform.h"

#include <atomic>
#include <cctype>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>
#include <vector>

#if defined(__has_include)
#  if __has_include(<SDL2/SDL.h>)
#    define SDL_MAIN_HANDLED 1
#    include <SDL2/SDL.h>
#    define ALICEHUB_OHOS_HAS_SDL2_HEADERS 1
#  elif __has_include(<SDL.h>)
#    define SDL_MAIN_HANDLED 1
#    include <SDL.h>
#    define ALICEHUB_OHOS_HAS_SDL2_HEADERS 1
#  endif
#endif

#ifndef ALICEHUB_OHOS_HAS_SDL2_HEADERS
/* ABI-compatible SDL2 fallback definitions (64-bit / LP64 & 32-bit) */
typedef uint32_t Uint32;
typedef uint16_t Uint16;
typedef uint8_t Uint8;
typedef int32_t Sint32;

enum {
    SDL_QUIT = 0x100,
    SDL_APP_WILLENTERBACKGROUND = 0x103,
    SDL_APP_DIDENTERBACKGROUND = 0x104,
    SDL_APP_WILLENTERFOREGROUND = 0x105,
    SDL_APP_DIDENTERFOREGROUND = 0x106,
    SDL_KEYDOWN = 0x300,
    SDL_KEYUP = 0x301,
    SDL_MOUSEBUTTONDOWN = 0x401,
    SDL_MOUSEBUTTONUP = 0x402,
};

enum {
    SDL_ADDEVENT = 0,
    SDL_PEEKEVENT = 1,
    SDL_GETEVENT = 2,
};

enum {
    SDL_RELEASED = 0,
    SDL_PRESSED = 1,
};

typedef int32_t SDL_Scancode;
typedef int32_t SDL_Keycode;

typedef struct SDL_Keysym {
    SDL_Scancode scancode;
    SDL_Keycode sym;
    Uint16 mod;
    Uint32 unused;
} SDL_Keysym;

typedef struct SDL_KeyboardEvent {
    Uint32 type;
    Uint32 timestamp;
    Uint32 windowID;
    Uint8 state;
    Uint8 repeat;
    Uint8 padding2;
    Uint8 padding3;
    SDL_Keysym keysym;
} SDL_KeyboardEvent;

typedef struct SDL_MouseButtonEvent {
    Uint32 type;
    Uint32 timestamp;
    Uint32 windowID;
    Uint32 which;
    Uint8 button;
    Uint8 state;
    Uint8 clicks;
    Uint8 padding1;
    Sint32 x;
    Sint32 y;
} SDL_MouseButtonEvent;

typedef union SDL_Event {
    Uint32 type;
    SDL_KeyboardEvent key;
    SDL_MouseButtonEvent button;
    Uint8 padding[56];
} SDL_Event;

typedef struct SDL_Window SDL_Window;
#endif /* ALICEHUB_OHOS_HAS_SDL2_HEADERS */

namespace {

/* Matches xsystem4/include/input.h & xsystem35/src/alicehub_bridge.c */
constexpr int kStickModeArrows = 2;
constexpr int kInputActionJoypadBtn = 5;

/* Standard SDL scancodes for System 3 virtual D-pad fallback */
constexpr int kScancodeRight = 79;
constexpr int kScancodeLeft  = 80;
constexpr int kScancodeDown  = 81;
constexpr int kScancodeUp    = 82;

enum class EngineKind {
    None = 0,
    XSystem4,
    XSystem35,
    System3,
};

/* Matches xsystem35/src/xsystem35_main.h */
struct XSystem35UpscalerConfig {
    char mode[32];
    bool has_strength;
    int strength;
    bool has_deblur;
    int deblur;
    bool has_edge_threshold;
    int edge_threshold;
    bool has_softness;
    int softness;
    bool has_anti_ring;
    int anti_ring;
    bool has_vibrance;
    int vibrance;
    bool has_gamma;
    int gamma_pct;
    bool has_min_scale;
    int min_scale_pct;
};

/* Engine symbol function pointer typedefs */
using engine_main_fn = int (*)(int argc, char **argv);
using get_str_fn = const char *(*)(void);
using get_alloc_str_fn = char *(*)(void);
using notify_bg_fn = void (*)(bool);
using set_int_fn = void (*)(int);
using get_int_fn = int (*)(void);
using set_bool_fn = void (*)(bool);
using get_bool_fn = bool (*)(void);
using set_mixer_fn = void (*)(int, int, int, int, unsigned);
using save_screenshot_json_fn = char *(*)(const char *);
using save_screenshot_bool_fn = bool (*)(const char *);
using set_ui_scale_fn = void (*)(int, int);
using set_str_bool_fn = bool (*)(const char *);
using set_str_void_fn = void (*)(const char *);
using void_fn = void (*)(void);
using quicksave_slot_fn = char *(*)(int);
using set_game_lock_fn = void (*)(const char *, int);
using get_game_lock_fn = int (*)(const char *);
using set_vstick_fn = void (*)(int, float, float);
using set_vdpad_fn = void (*)(int, bool, bool, bool, bool);
using set_vbtn_fn = void (*)(int, int, int, int, bool, bool);
using xsys35_set_upscaler_fn = void (*)(const XSystem35UpscalerConfig *);
using ohos_ai_cb_t = void (*)(const char *source_utf8);
using set_ai_cb_fn = void (*)(ohos_ai_cb_t);
using submit_ai_fn = void (*)(const char *, const char *);
using set_ai_enabled_fn = void (*)(bool, bool);

/* SDL2 dynamic symbols */
using sdl_push_event_fn = int (*)(SDL_Event *);
using sdl_peep_events_fn = int (*)(SDL_Event *, int, int, Uint32, Uint32);
using sdl_get_key_from_scancode_fn = SDL_Keycode (*)(SDL_Scancode);
using sdl_get_mouse_state_fn = Uint32 (*)(int *, int *);
using sdl_get_focus_fn = SDL_Window *(*)(void);
using sdl_get_window_id_fn = Uint32 (*)(SDL_Window *);

struct ActiveEngine {
    EngineKind kind = EngineKind::None;
    void *handle = nullptr;

    /* Common lifecycle */
    get_str_fn get_last_error = nullptr;
    notify_bg_fn notify_background = nullptr;

    /* Speed & Ctrl-skip */
    set_int_fn set_game_speed = nullptr;
    get_int_fn get_game_speed = nullptr;
    set_bool_fn set_ctrl_skip = nullptr;
    get_bool_fn get_ctrl_skip = nullptr;

    /* Audio mixer */
    set_mixer_fn set_audio_mixer = nullptr;
    get_alloc_str_fn get_audio_mixer_json = nullptr;

    /* Screenshot */
    save_screenshot_json_fn save_screenshot_json = nullptr;
    save_screenshot_bool_fn save_screenshot_bool = nullptr;

    /* Font scale */
    set_ui_scale_fn xsys4_set_ui_scale = nullptr;
    get_int_fn get_font_scale = nullptr;
    get_int_fn xsys4_get_scrollbar_scale = nullptr;
    set_int_fn xsys35_set_font_scale = nullptr;

    /* Upscaler */
    set_str_bool_fn xsys4_set_upscaler_json = nullptr;
    void_fn reload_upscaler = nullptr;
    xsys35_set_upscaler_fn xsys35_set_upscaler_config = nullptr;

    /* Quick-save (xsystem4) */
    quicksave_slot_fn quicksave_save = nullptr;
    quicksave_slot_fn quicksave_load = nullptr;
    quicksave_slot_fn quicksave_delete = nullptr;
    get_alloc_str_fn quicksave_list_json = nullptr;

    /* Live modifier */
    get_str_fn modifier_current_game = nullptr;
    get_alloc_str_fn modifier_live_state_json = nullptr;
    set_game_lock_fn modifier_set_game_locks = nullptr;
    get_game_lock_fn modifier_get_game_locks = nullptr;
    set_int_fn xsys35_modifier_set_locks = nullptr;
    get_int_fn xsys35_modifier_get_locks = nullptr;
    set_str_void_fn modifier_apply_action = nullptr;
    void_fn modifier_quit_game = nullptr;

    /* Virtual gamepad */
    set_str_void_fn set_gamepad_config_json = nullptr;
    set_vstick_fn set_virtual_stick = nullptr;
    set_vdpad_fn set_virtual_dpad = nullptr;
    set_vbtn_fn set_virtual_button = nullptr;
    void_fn clear_virtual_inputs = nullptr;

    /* System 4 AI translation */
    set_ai_cb_fn set_ai_callback = nullptr;
    submit_ai_fn submit_ai_translation = nullptr;
    set_ai_enabled_fn set_ai_enabled = nullptr;
};

struct CachedRuntimeOptions {
    bool speed_set = false;
    int game_speed = 100;

    bool ctrl_skip_set = false;
    bool ctrl_skip = false;

    bool mixer_set = false;
    int mixer_master = 100;
    int mixer_bgm = 100;
    int mixer_se = 100;
    int mixer_voice = 100;
    unsigned mixer_mute_mask = 0;

    bool font_scale_set = false;
    int font_scale = 100;
    bool scrollbar_scale_set = false;
    int scrollbar_scale = 100;

    bool upscaler_set = false;
    std::string upscaler_mode = "default";
    int upscaler_strength = 50;
    int upscaler_vibrance = 0;
    int upscaler_gamma = 100;

    bool gamepad_cfg_set = false;
    std::string gamepad_cfg_json;

    bool ai_enabled_set = false;
    bool ai_enabled = false;
    bool ai_prefetch = false;
};

struct LaunchSession {
    EngineKind kind = EngineKind::None;
    std::string engine_name;
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;
    std::string work_dir;
    napi_threadsafe_function on_exit_tsfn = nullptr;
};

struct ExitPayload {
    int exit_code = 0;
    std::string error_message;
};

struct AiSourcePayload {
    std::string source_text;
};

struct ExtractProgressPayload {
    int files_done = 0;
    int64_t bytes_done = 0;
    std::string current_entry;
};

struct ExtractWorkData {
    std::string archive_path;
    std::string dest_dir;
    napi_deferred deferred = nullptr;
    napi_async_work work = nullptr;
    napi_threadsafe_function progress_tsfn = nullptr;
    int files_extracted = -1;
    std::string error_message;
};

/* Global bridge state */
std::mutex g_engine_mutex;
ActiveEngine g_engine;
CachedRuntimeOptions g_cached;

std::mutex g_thread_mutex;
pthread_t g_game_thread;
bool g_has_unjoined_thread = false;
std::atomic<bool> g_game_running{ false };

std::mutex g_ai_tsfn_mutex;
napi_threadsafe_function g_ai_tsfn = nullptr;

/* System 3 synthetic D-pad key tracking */
std::mutex g_s3_dpad_mutex;
bool g_s3_dpad_state[4] = { false, false, false, false }; /* up, down, left, right */

/* ------------------------------------------------------------------------- */
/* String & JSON helpers                                                     */
/* ------------------------------------------------------------------------- */

std::string json_escape(const std::string &in)
{
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", (unsigned)c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

bool json_extract_bool(const std::string &json, const char *key, bool default_val)
{
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos)
        return default_val;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos)
        return default_val;
    pos++;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos])))
        pos++;
    if (json.compare(pos, 4, "true") == 0)
        return true;
    if (json.compare(pos, 5, "false") == 0)
        return false;
    return default_val;
}

bool json_extract_int(const std::string &json, const char *key, int *out_val)
{
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos)
        return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos)
        return false;
    pos++;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos])))
        pos++;
    if (pos >= json.size())
        return false;
    char *endptr = nullptr;
    long val = std::strtol(json.c_str() + pos, &endptr, 10);
    if (endptr == json.c_str() + pos)
        return false;
    *out_val = static_cast<int>(val);
    return true;
}

bool json_extract_string(const std::string &json, const char *key, std::string *out_val)
{
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos)
        return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos)
        return false;
    pos++;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos])))
        pos++;
    if (pos >= json.size() || json[pos] != '"')
        return false;
    pos++;
    std::string result;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') {
            *out_val = std::move(result);
            return true;
        }
        if (c == '\\' && pos < json.size()) {
            char esc = json[pos++];
            switch (esc) {
            case '"':  result.push_back('"');  break;
            case '\\': result.push_back('\\'); break;
            case '/':  result.push_back('/');  break;
            case 'b':  result.push_back('\b'); break;
            case 'f':  result.push_back('\f'); break;
            case 'n':  result.push_back('\n'); break;
            case 'r':  result.push_back('\r'); break;
            case 't':  result.push_back('\t'); break;
            default:   result.push_back(esc);  break;
            }
        } else {
            result.push_back(c);
        }
    }
    return false;
}

bool mkdir_parent_for_file(const std::string &path)
{
    size_t slash = path.find_last_of('/');
    if (slash == std::string::npos || slash == 0)
        return true;
    std::string dir = path.substr(0, slash);
    for (size_t i = 1; i <= dir.size(); i++) {
        if (i == dir.size() || dir[i] == '/') {
            std::string sub = dir.substr(0, i);
            if (!sub.empty()) {
                if (mkdir(sub.c_str(), 0755) < 0 && errno != EEXIST)
                    return false;
            }
        }
    }
    return true;
}

bool copy_file_bytes(const std::string &src_path, const std::string &dst_path)
{
    if (src_path.empty() || dst_path.empty() || src_path == dst_path)
        return true;
    if (!mkdir_parent_for_file(dst_path))
        return false;
    int in_fd = open(src_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (in_fd < 0)
        return false;
    int out_fd = open(dst_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out_fd < 0) {
        close(in_fd);
        return false;
    }
    char buf[16384];
    bool ok = true;
    for (;;) {
        ssize_t n = read(in_fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            ok = false;
            break;
        }
        if (n == 0)
            break;
        ssize_t written = 0;
        while (written < n) {
            ssize_t w = write(out_fd, buf + written, static_cast<size_t>(n - written));
            if (w < 0 && errno == EINTR)
                continue;
            if (w <= 0) {
                ok = false;
                break;
            }
            written += w;
        }
        if (!ok)
            break;
    }
    close(out_fd);
    close(in_fd);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* SDL2 dynamic event dispatch helpers                                       */
/* ------------------------------------------------------------------------- */

void *get_sdl2_handle()
{
    void *h = dlopen("libSDL2.so", RTLD_NOW | RTLD_NOLOAD);
    if (!h)
        h = dlopen("libSDL2.so", RTLD_NOW | RTLD_GLOBAL);
    return h;
}

void push_sdl_quit_event()
{
    void *sdl2 = dlopen("libSDL2.so", RTLD_NOW | RTLD_NOLOAD);
    auto push2 = reinterpret_cast<sdl_push_event_fn>(
        sdl2 ? dlsym(sdl2, "SDL_PushEvent") : dlsym(RTLD_DEFAULT, "SDL_PushEvent"));
    if (push2) {
        SDL_Event ev;
        std::memset(&ev, 0, sizeof(ev));
        ev.type = SDL_QUIT;
        push2(&ev);
        return;
    }

    /* Fallback to libSDL3.so directly (SDL_EVENT_QUIT == 0x100) */
    void *sdl3 = dlopen("libSDL3.so", RTLD_NOW | RTLD_NOLOAD);
    if (sdl3) {
        using sdl3_push_fn = bool (*)(void *);
        auto push3 = reinterpret_cast<sdl3_push_fn>(dlsym(sdl3, "SDL_PushEvent"));
        if (push3) {
            uint8_t ev3[128];
            std::memset(ev3, 0, sizeof(ev3));
            uint32_t quit_type = 0x100;
            std::memcpy(ev3, &quit_type, sizeof(quit_type));
            push3(ev3);
        }
    }
}

void push_sdl2_lifecycle_event(bool in_background)
{
    if (!g_game_running.load(std::memory_order_acquire))
        return;

    void *sdl2 = dlopen("libSDL2.so", RTLD_NOW | RTLD_NOLOAD);
    if (!sdl2)
        return;
    auto push_ev = reinterpret_cast<sdl_push_event_fn>(dlsym(sdl2, "SDL_PushEvent"));
    if (!push_ev)
        return;
    auto peep_ev = reinterpret_cast<sdl_peep_events_fn>(dlsym(sdl2, "SDL_PeepEvents"));

    const Uint32 types[2] = {
        static_cast<Uint32>(in_background ? SDL_APP_WILLENTERBACKGROUND : SDL_APP_WILLENTERFOREGROUND),
        static_cast<Uint32>(in_background ? SDL_APP_DIDENTERBACKGROUND : SDL_APP_DIDENTERFOREGROUND),
    };
    for (Uint32 ev_type : types) {
        if (peep_ev) {
            SDL_Event peek;
            std::memset(&peek, 0, sizeof(peek));
            if (peep_ev(&peek, 1, SDL_PEEKEVENT, ev_type, ev_type) > 0)
                continue;
        }
        SDL_Event ev;
        std::memset(&ev, 0, sizeof(ev));
        ev.type = ev_type;
        push_ev(&ev);
    }
}

void push_sdl2_key_event(int scancode, bool pressed)
{
    void *sdl2 = get_sdl2_handle();
    if (!sdl2)
        return;
    auto push_ev = reinterpret_cast<sdl_push_event_fn>(dlsym(sdl2, "SDL_PushEvent"));
    if (!push_ev)
        return;
    auto key_from_sc = reinterpret_cast<sdl_get_key_from_scancode_fn>(
        dlsym(sdl2, "SDL_GetKeyFromScancode"));
    auto get_kbd_focus = reinterpret_cast<sdl_get_focus_fn>(
        dlsym(sdl2, "SDL_GetKeyboardFocus"));
    auto get_win_id = reinterpret_cast<sdl_get_window_id_fn>(
        dlsym(sdl2, "SDL_GetWindowID"));

    SDL_Event ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.type = pressed ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.state = pressed ? SDL_PRESSED : SDL_RELEASED;
    ev.key.repeat = 0;
    ev.key.keysym.scancode = static_cast<SDL_Scancode>(scancode);
    ev.key.keysym.sym = key_from_sc
        ? key_from_sc(static_cast<SDL_Scancode>(scancode))
        : static_cast<SDL_Keycode>(scancode);
    ev.key.keysym.mod = 0;
    if (get_kbd_focus && get_win_id) {
        SDL_Window *w = get_kbd_focus();
        if (w)
            ev.key.windowID = get_win_id(w);
    }
    push_ev(&ev);
}

void push_sdl2_mouse_button_event(int button, bool pressed)
{
    void *sdl2 = get_sdl2_handle();
    if (!sdl2)
        return;
    auto push_ev = reinterpret_cast<sdl_push_event_fn>(dlsym(sdl2, "SDL_PushEvent"));
    if (!push_ev)
        return;
    auto get_mouse_state = reinterpret_cast<sdl_get_mouse_state_fn>(
        dlsym(sdl2, "SDL_GetMouseState"));
    auto get_mouse_focus = reinterpret_cast<sdl_get_focus_fn>(
        dlsym(sdl2, "SDL_GetMouseFocus"));
    auto get_win_id = reinterpret_cast<sdl_get_window_id_fn>(
        dlsym(sdl2, "SDL_GetWindowID"));

    int mx = 0;
    int my = 0;
    if (get_mouse_state)
        get_mouse_state(&mx, &my);

    SDL_Event ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.type = pressed ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    ev.button.button = static_cast<Uint8>(button);
    ev.button.state = pressed ? SDL_PRESSED : SDL_RELEASED;
    ev.button.clicks = 1;
    ev.button.x = mx;
    ev.button.y = my;
    if (get_mouse_focus && get_win_id) {
        SDL_Window *w = get_mouse_focus();
        if (w)
            ev.button.windowID = get_win_id(w);
    }
    push_ev(&ev);
}

void on_surface_destroyed_bridge_hook(void)
{
    if (g_game_running.load(std::memory_order_acquire)) {
        OHOS_LOGI("Surface destroyed while game running; pushing SDL_QUIT");
        push_sdl_quit_event();
    }
}

/* ------------------------------------------------------------------------- */
/* AI translation C trampoline -> JS main thread                             */
/* ------------------------------------------------------------------------- */

void call_js_ai_translate(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *payload = static_cast<AiSourcePayload *>(data);
    if (!payload)
        return;
    if (env && js_cb) {
        napi_value arg = nullptr;
        if (napi_create_string_utf8(env, payload->source_text.c_str(),
                                    payload->source_text.size(), &arg) == napi_ok) {
            napi_value undefined = nullptr;
            napi_get_undefined(env, &undefined);
            napi_value result = nullptr;
            napi_call_function(env, undefined, js_cb, 1, &arg, &result);
        }
    }
    delete payload;
}

void ohos_ai_native_trampoline(const char *source_utf8)
{
    if (!source_utf8 || !source_utf8[0])
        return;
    std::lock_guard<std::mutex> lock(g_ai_tsfn_mutex);
    if (!g_ai_tsfn)
        return;
    auto *payload = new AiSourcePayload();
    payload->source_text = source_utf8;
    if (napi_call_threadsafe_function(g_ai_tsfn, payload, napi_tsfn_nonblocking) != napi_ok) {
        delete payload;
    }
}

/* ------------------------------------------------------------------------- */
/* Game exit callback trampoline -> JS main thread                           */
/* ------------------------------------------------------------------------- */

void call_js_on_exit(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *payload = static_cast<ExitPayload *>(data);
    if (!payload)
        return;
    if (env && js_cb) {
        napi_value argv[2] = { nullptr, nullptr };
        napi_create_int32(env, payload->exit_code, &argv[0]);
        napi_create_string_utf8(env, payload->error_message.c_str(),
                                payload->error_message.size(), &argv[1]);
        napi_value undefined = nullptr;
        napi_get_undefined(env, &undefined);
        napi_value result = nullptr;
        napi_call_function(env, undefined, js_cb, 2, argv, &result);
    }
    delete payload;
}

/* ------------------------------------------------------------------------- */
/* Engine symbol resolution & cached options synchronization                 */
/* ------------------------------------------------------------------------- */

template <typename Fn>
Fn resolve_sym(void *handle, const char *name)
{
    return reinterpret_cast<Fn>(dlsym(handle, name));
}

void resolve_engine_symbols(ActiveEngine &eng, EngineKind kind, void *handle)
{
    eng = ActiveEngine{};
    eng.kind = kind;
    eng.handle = handle;

    if (kind == EngineKind::XSystem4) {
        eng.get_last_error          = resolve_sym<get_str_fn>(handle, "xsystem4_get_last_error");
        eng.notify_background       = resolve_sym<notify_bg_fn>(handle, "xsystem4_notify_background");
        eng.set_game_speed          = resolve_sym<set_int_fn>(handle, "modifier_api_set_game_speed");
        eng.get_game_speed          = resolve_sym<get_int_fn>(handle, "modifier_api_get_game_speed");
        eng.set_ctrl_skip           = resolve_sym<set_bool_fn>(handle, "modifier_api_set_ctrl_skip");
        eng.get_ctrl_skip           = resolve_sym<get_bool_fn>(handle, "modifier_api_get_ctrl_skip");
        eng.set_audio_mixer         = resolve_sym<set_mixer_fn>(handle, "modifier_api_set_audio_mixer");
        eng.get_audio_mixer_json    = resolve_sym<get_alloc_str_fn>(handle, "modifier_api_get_audio_mixer_json");
        eng.save_screenshot_json    = resolve_sym<save_screenshot_json_fn>(handle, "modifier_api_save_screenshot");
        eng.xsys4_set_ui_scale      = resolve_sym<set_ui_scale_fn>(handle, "modifier_api_set_ui_scale");
        eng.get_font_scale          = resolve_sym<get_int_fn>(handle, "modifier_api_get_font_scale");
        eng.xsys4_get_scrollbar_scale = resolve_sym<get_int_fn>(handle, "modifier_api_get_scrollbar_scale");
        eng.xsys4_set_upscaler_json = resolve_sym<set_str_bool_fn>(handle, "modifier_api_set_upscaler_json");
        eng.reload_upscaler         = resolve_sym<void_fn>(handle, "modifier_api_reload_upscaler");
        eng.quicksave_save          = resolve_sym<quicksave_slot_fn>(handle, "modifier_api_quicksave_save");
        eng.quicksave_load          = resolve_sym<quicksave_slot_fn>(handle, "modifier_api_quicksave_load");
        eng.quicksave_delete        = resolve_sym<quicksave_slot_fn>(handle, "modifier_api_quicksave_delete");
        eng.quicksave_list_json     = resolve_sym<get_alloc_str_fn>(handle, "modifier_api_quicksave_list_json");
        eng.modifier_current_game   = resolve_sym<get_str_fn>(handle, "modifier_api_current_game");
        eng.modifier_live_state_json = resolve_sym<get_alloc_str_fn>(handle, "modifier_api_get_live_state_json");
        eng.modifier_set_game_locks = resolve_sym<set_game_lock_fn>(handle, "modifier_api_set_game_lock_mask");
        eng.modifier_get_game_locks = resolve_sym<get_game_lock_fn>(handle, "modifier_api_get_game_lock_mask");
        eng.modifier_apply_action   = resolve_sym<set_str_void_fn>(handle, "modifier_api_apply_live_action");
        eng.modifier_quit_game      = resolve_sym<void_fn>(handle, "modifier_api_quit_game");
        eng.set_gamepad_config_json = resolve_sym<set_str_void_fn>(handle, "input_set_gamepad_config_json");
        eng.set_virtual_stick       = resolve_sym<set_vstick_fn>(handle, "input_set_virtual_stick");
        eng.set_virtual_dpad        = resolve_sym<set_vdpad_fn>(handle, "input_set_virtual_dpad");
        eng.set_virtual_button      = resolve_sym<set_vbtn_fn>(handle, "input_set_virtual_button");
        eng.clear_virtual_inputs    = resolve_sym<void_fn>(handle, "input_clear_virtual_inputs");
        eng.set_ai_callback         = resolve_sym<set_ai_cb_fn>(handle, "text_ohos_set_ai_callback");
        eng.submit_ai_translation   = resolve_sym<submit_ai_fn>(handle, "text_ohos_submit_ai_translation");
        eng.set_ai_enabled          = resolve_sym<set_ai_enabled_fn>(handle, "text_ohos_set_ai_enabled");
    } else if (kind == EngineKind::XSystem35) {
        eng.get_last_error          = resolve_sym<get_str_fn>(handle, "xsystem35_get_last_error");
        eng.notify_background       = resolve_sym<notify_bg_fn>(handle, "xsystem35_notify_background");
        eng.set_game_speed          = resolve_sym<set_int_fn>(handle, "xsystem35_set_game_speed");
        eng.get_game_speed          = resolve_sym<get_int_fn>(handle, "xsystem35_get_game_speed");
        eng.set_ctrl_skip           = resolve_sym<set_bool_fn>(handle, "xsystem35_set_ctrl_skip");
        eng.get_ctrl_skip           = resolve_sym<get_bool_fn>(handle, "xsystem35_get_ctrl_skip");
        eng.set_audio_mixer         = resolve_sym<set_mixer_fn>(handle, "xsystem35_set_audio_mixer");
        eng.get_audio_mixer_json    = resolve_sym<get_alloc_str_fn>(handle, "xsystem35_get_audio_mixer_json");
        eng.save_screenshot_bool    = resolve_sym<save_screenshot_bool_fn>(handle, "xsystem35_save_screenshot");
        eng.xsys35_set_font_scale   = resolve_sym<set_int_fn>(handle, "xsystem35_set_font_scale");
        eng.get_font_scale          = resolve_sym<get_int_fn>(handle, "xsystem35_get_font_scale");
        eng.reload_upscaler         = resolve_sym<void_fn>(handle, "xsystem35_reload_upscaler");
        eng.xsys35_set_upscaler_config = resolve_sym<xsys35_set_upscaler_fn>(handle, "xsystem35_set_upscaler_config");
        eng.modifier_live_state_json = resolve_sym<get_alloc_str_fn>(handle, "xsystem35_modifier_live_state");
        eng.xsys35_modifier_set_locks = resolve_sym<set_int_fn>(handle, "xsystem35_modifier_set_locks");
        eng.xsys35_modifier_get_locks = resolve_sym<get_int_fn>(handle, "xsystem35_modifier_get_locks");
        eng.modifier_apply_action   = resolve_sym<set_str_void_fn>(handle, "xsystem35_modifier_apply_action");
        eng.set_gamepad_config_json = resolve_sym<set_str_void_fn>(handle, "xsystem35_set_gamepad_config_json");
        eng.set_virtual_stick       = resolve_sym<set_vstick_fn>(handle, "xsystem35_set_virtual_stick");
        eng.set_virtual_dpad        = resolve_sym<set_vdpad_fn>(handle, "xsystem35_set_virtual_dpad");
        eng.set_virtual_button      = resolve_sym<set_vbtn_fn>(handle, "xsystem35_set_virtual_button");
        eng.clear_virtual_inputs    = resolve_sym<void_fn>(handle, "xsystem35_clear_virtual_inputs");
    } else if (kind == EngineKind::System3) {
        eng.get_last_error          = resolve_sym<get_str_fn>(handle, "alicehub_s3_get_last_error");
        eng.notify_background       = resolve_sym<notify_bg_fn>(handle, "alicehub_s3_notify_background");
        eng.save_screenshot_bool    = resolve_sym<save_screenshot_bool_fn>(handle, "alicehub_s3_save_screenshot");
        eng.reload_upscaler         = resolve_sym<void_fn>(handle, "alicehub_s3_reload_upscaler");
        eng.modifier_current_game   = resolve_sym<get_str_fn>(handle, "alicehub_s3_current_game");
        eng.modifier_live_state_json = resolve_sym<get_alloc_str_fn>(handle, "alicehub_s3_live_state_json");
        eng.modifier_set_game_locks = resolve_sym<set_game_lock_fn>(handle, "alicehub_s3_set_game_locks");
        eng.modifier_get_game_locks = resolve_sym<get_game_lock_fn>(handle, "alicehub_s3_get_game_locks");
        eng.modifier_apply_action   = resolve_sym<set_str_void_fn>(handle, "alicehub_s3_apply_action");
    }
}

void apply_cached_options_to_engine(const ActiveEngine &eng, const CachedRuntimeOptions &opt)
{
    if (opt.speed_set && eng.set_game_speed)
        eng.set_game_speed(opt.game_speed);
    if (opt.ctrl_skip_set && eng.set_ctrl_skip)
        eng.set_ctrl_skip(opt.ctrl_skip);
    if (opt.mixer_set && eng.set_audio_mixer)
        eng.set_audio_mixer(opt.mixer_master, opt.mixer_bgm, opt.mixer_se, opt.mixer_voice, opt.mixer_mute_mask);
    if (opt.font_scale_set || opt.scrollbar_scale_set) {
        if (eng.xsys4_set_ui_scale) {
            int fs = opt.font_scale_set
                ? opt.font_scale
                : (eng.get_font_scale ? eng.get_font_scale() : 100);
            int sb = opt.scrollbar_scale_set
                ? opt.scrollbar_scale
                : (eng.xsys4_get_scrollbar_scale ? eng.xsys4_get_scrollbar_scale() : 100);
            eng.xsys4_set_ui_scale(fs, sb);
        } else if (opt.font_scale_set && eng.xsys35_set_font_scale) {
            eng.xsys35_set_font_scale(opt.font_scale);
        }
    }
    if (opt.gamepad_cfg_set && eng.set_gamepad_config_json)
        eng.set_gamepad_config_json(opt.gamepad_cfg_json.c_str());

    if (eng.set_ai_callback) {
        std::lock_guard<std::mutex> ai_lock(g_ai_tsfn_mutex);
        eng.set_ai_callback(g_ai_tsfn ? ohos_ai_native_trampoline : nullptr);
    }
    if (opt.ai_enabled_set && eng.set_ai_enabled) {
        eng.set_ai_enabled(opt.ai_enabled, opt.ai_prefetch);
    }
}

/* ------------------------------------------------------------------------- */
/* Dedicated game engine pthread                                             */
/* ------------------------------------------------------------------------- */

struct EnvBackupEntry {
    std::string key;
    bool had_prev = false;
    std::string prev_val;
};

void *game_thread_main(void *arg)
{
    std::unique_ptr<LaunchSession> session(static_cast<LaunchSession *>(arg));
    int exit_code = 0;
    std::string err_msg;

    std::vector<EnvBackupEntry> env_backup;
    auto set_env_tracked = [&](const std::string &k, const std::string &v) {
        EnvBackupEntry entry;
        entry.key = k;
        const char *old = std::getenv(k.c_str());
        if (old) {
            entry.had_prev = true;
            entry.prev_val = old;
        }
        env_backup.push_back(std::move(entry));
        setenv(k.c_str(), v.c_str(), 1);
    };

    auto restore_env = [&]() {
        for (auto it = env_backup.rbegin(); it != env_backup.rend(); ++it) {
            if (it->had_prev) {
                setenv(it->key.c_str(), it->prev_val.c_str(), 1);
            } else {
                unsetenv(it->key.c_str());
            }
        }
    };

    /* 1. Wait for XComponent surface to become ready (15s timeout, aborts immediately on stopGame) */
    int wait_rc = ohos_platform_wait_for_surface(15000);
    if (wait_rc < 0) {
        OHOS_LOGI("Game launch cancelled before surface became ready");
        exit_code = 0;
        goto finish;
    }
    if (wait_rc == 0) {
        err_msg = "Timed out waiting for XComponent surface";
        OHOS_LOGE("%{public}s", err_msg.c_str());
        exit_code = 1;
        goto finish;
    }

    /* 2. Switch working directory */
    if (!session->work_dir.empty()) {
        if (chdir(session->work_dir.c_str()) != 0) {
            err_msg = std::string("chdir failed for ") + session->work_dir + ": " + strerror(errno);
            OHOS_LOGE("%{public}s", err_msg.c_str());
            exit_code = 1;
            goto finish;
        }
    }

    /* 3. Apply environment variables */
    {
        char dir_buf[PATH_MAX];
        if (ohos_platform_get_files_dir(dir_buf, sizeof(dir_buf)))
            set_env_tracked("ALICEHUB_FILES_DIR", dir_buf);
        if (ohos_platform_get_cache_dir(dir_buf, sizeof(dir_buf)))
            set_env_tracked("ALICEHUB_CACHE_DIR", dir_buf);
        for (const auto &kv : session->env) {
            set_env_tracked(kv.first, kv.second);
        }
    }

    /* 4. dlopen the target engine shared library */
    {
        const char *lib_name = nullptr;
        const char *entry_sym = nullptr;
        switch (session->kind) {
        case EngineKind::XSystem4:
            lib_name = "libxsystem4.so";
            entry_sym = "xsystem4_main";
            break;
        case EngineKind::XSystem35:
            lib_name = "libxsystem35.so";
            entry_sym = "xsystem35_main";
            break;
        case EngineKind::System3:
            lib_name = "libsystem3.so";
            entry_sym = "system3_main";
            break;
        default:
            err_msg = "Unknown engine type: " + session->engine_name;
            exit_code = 1;
            goto finish;
        }

        OHOS_LOGI("Loading engine library %{public}s (entry=%{public}s)", lib_name, entry_sym);
        void *handle = dlopen(lib_name, RTLD_NOW | RTLD_LOCAL);
        if (!handle) {
            const char *dle = dlerror();
            err_msg = std::string("dlopen(") + lib_name + ") failed: " + (dle ? dle : "unknown");
            OHOS_LOGE("%{public}s", err_msg.c_str());
            exit_code = 1;
            goto finish;
        }

        auto main_fn = resolve_sym<engine_main_fn>(handle, entry_sym);
        if (!main_fn) {
            const char *dle = dlerror();
            err_msg = std::string("dlsym(") + entry_sym + ") failed: " + (dle ? dle : "unknown");
            OHOS_LOGE("%{public}s", err_msg.c_str());
            dlclose(handle);
            exit_code = 1;
            goto finish;
        }

        ActiveEngine resolved;
        resolve_engine_symbols(resolved, session->kind, handle);

        CachedRuntimeOptions cached_copy;
        {
            std::lock_guard<std::mutex> lock(g_engine_mutex);
            g_engine = resolved;
            cached_copy = g_cached;
        }

        /* Apply any runtime options configured before dlopen completed */
        apply_cached_options_to_engine(resolved, cached_copy);

        /* Build argc/argv, prepending engine name as argv[0] if not already present */
        std::vector<std::string> argv_storage;
        argv_storage.reserve(session->args.size() + 1);
        if (session->args.empty() || session->args[0] != session->engine_name) {
            argv_storage.push_back(session->engine_name);
        }
        for (const auto &a : session->args) {
            argv_storage.push_back(a);
        }

        std::vector<char *> argv_ptrs;
        argv_ptrs.reserve(argv_storage.size() + 1);
        for (auto &s : argv_storage) {
            argv_ptrs.push_back(&s[0]);
        }
        argv_ptrs.push_back(nullptr);

        OHOS_LOGI("Entering %{public}s with argc=%{public}d", entry_sym,
                  static_cast<int>(argv_storage.size()));
        exit_code = main_fn(static_cast<int>(argv_storage.size()), argv_ptrs.data());
        OHOS_LOGI("%{public}s returned %{public}d", entry_sym, exit_code);

        if (resolved.get_last_error) {
            const char *last = resolved.get_last_error();
            if (last && last[0])
                err_msg = last;
        }

        /* Detach AI callback and clear active engine table before closing handle */
        if (resolved.set_ai_callback) {
            resolved.set_ai_callback(nullptr);
        }

        {
            std::lock_guard<std::mutex> lock(g_engine_mutex);
            g_engine = ActiveEngine{};
            g_cached = CachedRuntimeOptions{};
        }

        /* Clear any synthetic System 3 dpad tracking */
        {
            std::lock_guard<std::mutex> dlock(g_s3_dpad_mutex);
            std::memset(g_s3_dpad_state, 0, sizeof(g_s3_dpad_state));
        }

        dlclose(handle);
    }

finish:
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached = CachedRuntimeOptions{};
    }
    restore_env();
    g_game_running.store(false, std::memory_order_release);

    if (session->on_exit_tsfn) {
        auto *payload = new ExitPayload();
        payload->exit_code = exit_code;
        payload->error_message = err_msg;
        if (napi_call_threadsafe_function(session->on_exit_tsfn, payload, napi_tsfn_blocking) != napi_ok) {
            delete payload;
        }
        napi_release_threadsafe_function(session->on_exit_tsfn, napi_tsfn_release);
        session->on_exit_tsfn = nullptr;
    }

    return nullptr;
}

/* ------------------------------------------------------------------------- */
/* NAPI argument parsing helpers                                             */
/* ------------------------------------------------------------------------- */

bool get_napi_string(napi_env env, napi_value val, std::string *out)
{
    size_t len = 0;
    if (napi_get_value_string_utf8(env, val, nullptr, 0, &len) != napi_ok)
        return false;
    std::string s(len, '\0');
    size_t copied = 0;
    if (len > 0) {
        if (napi_get_value_string_utf8(env, val, &s[0], len + 1, &copied) != napi_ok)
            return false;
        s.resize(copied);
    }
    *out = std::move(s);
    return true;
}

napi_value make_bool(napi_env env, bool v)
{
    napi_value out = nullptr;
    napi_get_boolean(env, v, &out);
    return out;
}

napi_value make_int32(napi_env env, int32_t v)
{
    napi_value out = nullptr;
    napi_create_int32(env, v, &out);
    return out;
}

napi_value make_string(napi_env env, const std::string &s)
{
    napi_value out = nullptr;
    napi_create_string_utf8(env, s.c_str(), s.size(), &out);
    return out;
}

napi_value make_undefined(napi_env env)
{
    napi_value out = nullptr;
    napi_get_undefined(env, &out);
    return out;
}

/* ------------------------------------------------------------------------- */
/* 1. Lifecycle exports                                                      */
/* ------------------------------------------------------------------------- */

napi_value NapiInitBridge(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string files_dir;
    std::string cache_dir;
    if (argc >= 1 && argv[0])
        get_napi_string(env, argv[0], &files_dir);
    if (argc >= 2 && argv[1])
        get_napi_string(env, argv[1], &cache_dir);

    ohos_platform_set_destroy_hook(on_surface_destroyed_bridge_hook);
    bool ok = ohos_platform_init(files_dir.c_str(), cache_dir.c_str());
    return make_bool(env, ok);
}

napi_value NapiLaunchGame(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    if (argc < 1 || !argv[0])
        return make_bool(env, false);

    napi_valuetype cfg_type = napi_undefined;
    if (napi_typeof(env, argv[0], &cfg_type) != napi_ok || cfg_type != napi_object)
        return make_bool(env, false);

    auto session = std::make_unique<LaunchSession>();

    /* engine */
    napi_value prop = nullptr;
    if (napi_get_named_property(env, argv[0], "engine", &prop) != napi_ok ||
        !get_napi_string(env, prop, &session->engine_name)) {
        return make_bool(env, false);
    }

    if (session->engine_name == "xsystem4") {
        session->kind = EngineKind::XSystem4;
    } else if (session->engine_name == "xsystem35") {
        session->kind = EngineKind::XSystem35;
    } else if (session->engine_name == "system3") {
        session->kind = EngineKind::System3;
    } else {
        OHOS_LOGE("launchGame: unsupported engine '%{public}s'", session->engine_name.c_str());
        return make_bool(env, false);
    }

    /* workDir */
    if (napi_get_named_property(env, argv[0], "workDir", &prop) == napi_ok && prop) {
        get_napi_string(env, prop, &session->work_dir);
    }

    /* args: string[] */
    if (napi_get_named_property(env, argv[0], "args", &prop) == napi_ok && prop) {
        bool is_arr = false;
        if (napi_is_array(env, prop, &is_arr) == napi_ok && is_arr) {
            uint32_t arr_len = 0;
            napi_get_array_length(env, prop, &arr_len);
            for (uint32_t i = 0; i < arr_len; i++) {
                napi_value elem = nullptr;
                if (napi_get_element(env, prop, i, &elem) == napi_ok) {
                    std::string s;
                    if (get_napi_string(env, elem, &s))
                        session->args.push_back(std::move(s));
                }
            }
        }
    }

    /* env?: Record<string, string> */
    bool has_env = false;
    if (napi_has_named_property(env, argv[0], "env", &has_env) == napi_ok && has_env) {
        napi_value env_obj = nullptr;
        napi_valuetype env_type = napi_undefined;
        if (napi_get_named_property(env, argv[0], "env", &env_obj) == napi_ok &&
            napi_typeof(env, env_obj, &env_type) == napi_ok &&
            env_type == napi_object) {
            napi_value keys = nullptr;
            if (napi_get_property_names(env, env_obj, &keys) == napi_ok) {
                uint32_t klen = 0;
                napi_get_array_length(env, keys, &klen);
                for (uint32_t i = 0; i < klen; i++) {
                    napi_value k_val = nullptr;
                    napi_value v_val = nullptr;
                    if (napi_get_element(env, keys, i, &k_val) == napi_ok &&
                        napi_get_property(env, env_obj, k_val, &v_val) == napi_ok) {
                        std::string k_str;
                        std::string v_str;
                        if (get_napi_string(env, k_val, &k_str) && !k_str.empty() &&
                            get_napi_string(env, v_val, &v_str)) {
                            session->env.emplace_back(std::move(k_str), std::move(v_str));
                        }
                    }
                }
            }
        }
    }

    /* Ensure only one engine runs at a time, and join any prior finished thread */
    std::lock_guard<std::mutex> tlock(g_thread_mutex);
    if (g_game_running.load(std::memory_order_acquire)) {
        OHOS_LOGW("launchGame rejected: a game session is already running");
        return make_bool(env, false);
    }
    if (g_has_unjoined_thread) {
        pthread_join(g_game_thread, nullptr);
        g_has_unjoined_thread = false;
    }

    /* Optional onExit callback */
    if (argc >= 2 && argv[1]) {
        napi_valuetype cb_type = napi_undefined;
        if (napi_typeof(env, argv[1], &cb_type) == napi_ok && cb_type == napi_function) {
            napi_value res_name = make_string(env, "AliceHubOnExit");
            napi_status st = napi_create_threadsafe_function(
                env, argv[1], nullptr, res_name,
                0, 1, nullptr, nullptr, nullptr,
                call_js_on_exit, &session->on_exit_tsfn);
            if (st != napi_ok) {
                session->on_exit_tsfn = nullptr;
            }
        }
    }

    /* Keep runtime options queued before launchGame() (e.g. GamePage.applyInitialRuntimeOptions());
     * previous sessions clear g_cached during game_thread_main() teardown. */

    /* Re-ensure surface callbacks are registered before spawning thread */
    ohos_platform_set_destroy_hook(on_surface_destroyed_bridge_hook);
    (void)ohos_platform_ensure_surface_callbacks();
    ohos_platform_reset_stop_flag();
    g_game_running.store(true, std::memory_order_release);

    /* Use 8 MB stack: musl default pthread stack is only 128 KB! */
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8U * 1024U * 1024U);

    LaunchSession *raw_session = session.release();
    int rc = pthread_create(&g_game_thread, &attr, game_thread_main, raw_session);
    pthread_attr_destroy(&attr);

    if (rc != 0) {
        g_game_running.store(false, std::memory_order_release);
        if (raw_session->on_exit_tsfn) {
            napi_release_threadsafe_function(raw_session->on_exit_tsfn, napi_tsfn_abort);
        }
        delete raw_session;
        OHOS_LOGE("pthread_create failed for game thread: %{public}d", rc);
        return make_bool(env, false);
    }

    g_has_unjoined_thread = true;
    return make_bool(env, true);
}

napi_value NapiStopGame(napi_env env, napi_callback_info /*info*/)
{
    EngineKind kind = EngineKind::None;
    void_fn quit_game_fn = nullptr;
    void_fn clear_vinputs_fn = nullptr;
    set_str_void_fn apply_action_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        kind = g_engine.kind;
        quit_game_fn = g_engine.modifier_quit_game;
        clear_vinputs_fn = g_engine.clear_virtual_inputs;
        apply_action_fn = g_engine.modifier_apply_action;
    }
    if (kind == EngineKind::XSystem4 && quit_game_fn) {
        quit_game_fn();
    } else if (kind == EngineKind::XSystem35 && apply_action_fn) {
        if (clear_vinputs_fn)
            clear_vinputs_fn();
        apply_action_fn("sys35_quit_game");
    } else if (kind == EngineKind::System3 && apply_action_fn) {
        apply_action_fn("sys3_quit_game");
    }
    ohos_platform_request_stop();
    if (g_game_running.load(std::memory_order_acquire)) {
        push_sdl_quit_event();
    }
    return make_undefined(env);
}

napi_value NapiIsGameRunning(napi_env env, napi_callback_info /*info*/)
{
    return make_bool(env, g_game_running.load(std::memory_order_acquire));
}

napi_value NapiNotifyBackground(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    bool in_bg = false;
    if (argc >= 1 && argv[0])
        napi_get_value_bool(env, argv[0], &in_bg);

    /* Never invoke VM-heap or renderer teardown hooks directly on the ArkTS UI
     * thread while game_thread_main() owns the engine. For xsystem4, update only
     * its lock-free atomic swap guard immediately, and dispatch all lifecycle
     * work (save flush, SDL_RenderFlush, audio pause/resume) onto the engine
     * thread via SDL's thread-safe event queue. */
    EngineKind kind = EngineKind::None;
    notify_bg_fn atomic_flag_fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        kind = g_engine.kind;
        if (kind == EngineKind::XSystem4) {
            atomic_flag_fn = g_engine.notify_background;
        }
    }
    if (atomic_flag_fn)
        atomic_flag_fn(in_bg);
    if (kind != EngineKind::None)
        push_sdl2_lifecycle_event(in_bg);

    return make_undefined(env);
}

/* ------------------------------------------------------------------------- */
/* 2. Archive extraction (async Promise + progress TSFN)                     */
/* ------------------------------------------------------------------------- */

void call_js_extract_progress(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *p = static_cast<ExtractProgressPayload *>(data);
    if (!p)
        return;
    if (env && js_cb) {
        napi_value argv[3] = { nullptr, nullptr, nullptr };
        napi_create_int32(env, p->files_done, &argv[0]);
        napi_create_int64(env, p->bytes_done, &argv[1]);
        napi_create_string_utf8(env, p->current_entry.c_str(), p->current_entry.size(), &argv[2]);
        napi_value undefined = nullptr;
        napi_get_undefined(env, &undefined);
        napi_value result = nullptr;
        napi_call_function(env, undefined, js_cb, 3, argv, &result);
    }
    delete p;
}

int extract_progress_trampoline(int files_done, int64_t bytes_done,
                                const char *current_entry, void *userdata)
{
    auto *wd = static_cast<ExtractWorkData *>(userdata);
    if (wd && wd->progress_tsfn) {
        auto *p = new ExtractProgressPayload();
        p->files_done = files_done;
        p->bytes_done = bytes_done;
        p->current_entry = current_entry ? current_entry : "";
        if (napi_call_threadsafe_function(wd->progress_tsfn, p, napi_tsfn_nonblocking) != napi_ok) {
            delete p;
        }
    }
    return 1;
}

void extract_execute_cb(napi_env /*env*/, void *data)
{
    auto *wd = static_cast<ExtractWorkData *>(data);
    char err_buf[512];
    err_buf[0] = '\0';

    wd->files_extracted = ohos_extract_archive(
        wd->archive_path.c_str(),
        wd->dest_dir.c_str(),
        wd->progress_tsfn ? extract_progress_trampoline : nullptr,
        wd,
        nullptr,
        err_buf,
        sizeof(err_buf));

    if (wd->files_extracted < 0) {
        wd->error_message = err_buf[0] ? err_buf : "Archive extraction failed";
    }
}

void extract_complete_cb(napi_env env, napi_status status, void *data)
{
    auto *wd = static_cast<ExtractWorkData *>(data);

    if (wd->progress_tsfn) {
        napi_release_threadsafe_function(wd->progress_tsfn, napi_tsfn_release);
        wd->progress_tsfn = nullptr;
    }

    napi_value result_obj = nullptr;
    napi_create_object(env, &result_obj);

    bool ok = (status == napi_ok && wd->files_extracted >= 0);
    napi_set_named_property(env, result_obj, "ok", make_bool(env, ok));
    napi_set_named_property(env, result_obj, "filesExtracted",
                            make_int32(env, ok ? wd->files_extracted : 0));
    if (!ok) {
        std::string err = !wd->error_message.empty() ? wd->error_message : "Extraction failed";
        napi_set_named_property(env, result_obj, "error", make_string(env, err));
    }

    napi_resolve_deferred(env, wd->deferred, result_obj);
    napi_delete_async_work(env, wd->work);
    delete wd;
}

napi_value NapiExtractArchive(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);

    std::string archive_path;
    std::string dest_dir;
    if (argc < 2 || !argv[0] || !argv[1] ||
        !get_napi_string(env, argv[0], &archive_path) ||
        !get_napi_string(env, argv[1], &dest_dir)) {
        napi_value result_obj = nullptr;
        napi_create_object(env, &result_obj);
        napi_set_named_property(env, result_obj, "ok", make_bool(env, false));
        napi_set_named_property(env, result_obj, "filesExtracted", make_int32(env, 0));
        napi_set_named_property(env, result_obj, "error", make_string(env, "Invalid extractArchive arguments"));
        napi_resolve_deferred(env, deferred, result_obj);
        return promise;
    }

    auto *wd = new ExtractWorkData();
    wd->archive_path = std::move(archive_path);
    wd->dest_dir = std::move(dest_dir);
    wd->deferred = deferred;

    if (argc >= 3 && argv[2]) {
        napi_valuetype cb_type = napi_undefined;
        if (napi_typeof(env, argv[2], &cb_type) == napi_ok && cb_type == napi_function) {
            napi_value res_name = make_string(env, "AliceHubExtractProgress");
            if (napi_create_threadsafe_function(
                    env, argv[2], nullptr, res_name,
                    0, 1, nullptr, nullptr, nullptr,
                    call_js_extract_progress, &wd->progress_tsfn) != napi_ok) {
                wd->progress_tsfn = nullptr;
            }
        }
    }

    napi_value work_name = make_string(env, "AliceHubExtractArchive");
    if (napi_create_async_work(env, nullptr, work_name,
                               extract_execute_cb, extract_complete_cb,
                               wd, &wd->work) != napi_ok ||
        napi_queue_async_work(env, wd->work) != napi_ok) {
        if (wd->progress_tsfn)
            napi_release_threadsafe_function(wd->progress_tsfn, napi_tsfn_abort);
        if (wd->work)
            napi_delete_async_work(env, wd->work);
        napi_value result_obj = nullptr;
        napi_create_object(env, &result_obj);
        napi_set_named_property(env, result_obj, "ok", make_bool(env, false));
        napi_set_named_property(env, result_obj, "filesExtracted", make_int32(env, 0));
        napi_set_named_property(env, result_obj, "error", make_string(env, "Failed to queue archive extraction"));
        napi_resolve_deferred(env, deferred, result_obj);
        delete wd;
    }

    return promise;
}

/* ------------------------------------------------------------------------- */
/* 3. Speed & Ctrl-skip                                                      */
/* ------------------------------------------------------------------------- */

napi_value NapiSetGameSpeed(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t pct = 100;
    if (argc >= 1 && argv[0])
        napi_get_value_int32(env, argv[0], &pct);

    set_int_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.speed_set = true;
        g_cached.game_speed = pct;
        fn = g_engine.set_game_speed;
    }
    if (fn)
        fn(pct);

    return make_undefined(env);
}

napi_value NapiGetGameSpeed(napi_env env, napi_callback_info /*info*/)
{
    get_int_fn fn = nullptr;
    int cached_val = 100;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.get_game_speed;
        cached_val = g_cached.game_speed;
    }
    return make_int32(env, fn ? fn() : cached_val);
}

napi_value NapiSetCtrlSkip(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    bool enabled = false;
    if (argc >= 1 && argv[0])
        napi_get_value_bool(env, argv[0], &enabled);

    set_bool_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.ctrl_skip_set = true;
        g_cached.ctrl_skip = enabled;
        fn = g_engine.set_ctrl_skip;
    }
    if (fn)
        fn(enabled);

    return make_undefined(env);
}

napi_value NapiGetCtrlSkip(napi_env env, napi_callback_info /*info*/)
{
    get_bool_fn fn = nullptr;
    bool cached_val = false;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.get_ctrl_skip;
        cached_val = g_cached.ctrl_skip;
    }
    return make_bool(env, fn ? fn() : cached_val);
}

/* ------------------------------------------------------------------------- */
/* 4. Audio mixer                                                            */
/* ------------------------------------------------------------------------- */

napi_value NapiSetAudioMixer(napi_env env, napi_callback_info info)
{
    size_t argc = 5;
    napi_value argv[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t master = 100, bgm = 100, se = 100, voice = 100;
    uint32_t mute_mask = 0;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &master);
    if (argc >= 2 && argv[1]) napi_get_value_int32(env, argv[1], &bgm);
    if (argc >= 3 && argv[2]) napi_get_value_int32(env, argv[2], &se);
    if (argc >= 4 && argv[3]) napi_get_value_int32(env, argv[3], &voice);
    if (argc >= 5 && argv[4]) napi_get_value_uint32(env, argv[4], &mute_mask);

    set_mixer_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.mixer_set = true;
        g_cached.mixer_master = master;
        g_cached.mixer_bgm = bgm;
        g_cached.mixer_se = se;
        g_cached.mixer_voice = voice;
        g_cached.mixer_mute_mask = mute_mask;
        fn = g_engine.set_audio_mixer;
    }
    if (fn)
        fn(master, bgm, se, voice, mute_mask);

    return make_undefined(env);
}

napi_value NapiGetAudioMixerJson(napi_env env, napi_callback_info /*info*/)
{
    get_alloc_str_fn fn = nullptr;
    CachedRuntimeOptions opt;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.get_audio_mixer_json;
        opt = g_cached;
    }
    if (fn) {
        char *raw = fn();
        if (raw) {
            std::string s(raw);
            std::free(raw);
            return make_string(env, s);
        }
    }
    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"supported\":false,\"hasVoice\":false,\"master\":%d,\"bgm\":%d,\"se\":%d,\"voice\":%d,\"muteMask\":%u}",
             opt.mixer_master, opt.mixer_bgm, opt.mixer_se, opt.mixer_voice, opt.mixer_mute_mask);
    return make_string(env, buf);
}

/* ------------------------------------------------------------------------- */
/* 5. Screenshot                                                             */
/* ------------------------------------------------------------------------- */

napi_value NapiSaveScreenshot(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string out_path;
    if (argc < 1 || !argv[0] || !get_napi_string(env, argv[0], &out_path) || out_path.empty())
        return make_bool(env, false);

    mkdir_parent_for_file(out_path);

    save_screenshot_json_fn fn_json = nullptr;
    save_screenshot_bool_fn fn_bool = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn_json = g_engine.save_screenshot_json;
        fn_bool = g_engine.save_screenshot_bool;
    }

    if (fn_json) {
        char *raw = fn_json(out_path.c_str());
        if (!raw)
            return make_bool(env, false);
        std::string resp(raw);
        std::free(raw);
        return make_bool(env, json_extract_bool(resp, "ok", false));
    }
    if (fn_bool) {
        return make_bool(env, fn_bool(out_path.c_str()));
    }
    return make_bool(env, false);
}

/* ------------------------------------------------------------------------- */
/* 6. Font scale & upscaler hot-switch                                       */
/* ------------------------------------------------------------------------- */

napi_value NapiSetFontScale(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t pct = 100;
    if (argc >= 1 && argv[0])
        napi_get_value_int32(env, argv[0], &pct);

    bool has_sb = false;
    int32_t sb_pct = 100;
    if (argc >= 2 && argv[1]) {
        napi_valuetype sb_type = napi_undefined;
        if (napi_typeof(env, argv[1], &sb_type) == napi_ok && sb_type == napi_number) {
            if (napi_get_value_int32(env, argv[1], &sb_pct) == napi_ok) {
                has_sb = true;
            }
        }
    }

    set_ui_scale_fn fn_s4 = nullptr;
    get_int_fn fn_sb = nullptr;
    set_int_fn fn_s35 = nullptr;
    bool cached_has_sb = false;
    int cached_sb = 100;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.font_scale_set = true;
        g_cached.font_scale = pct;
        if (has_sb) {
            g_cached.scrollbar_scale_set = true;
            g_cached.scrollbar_scale = sb_pct;
        }
        cached_has_sb = g_cached.scrollbar_scale_set;
        cached_sb = g_cached.scrollbar_scale;
        fn_s4 = g_engine.xsys4_set_ui_scale;
        fn_sb = g_engine.xsys4_get_scrollbar_scale;
        fn_s35 = g_engine.xsys35_set_font_scale;
    }
    if (fn_s4) {
        int sb = has_sb ? sb_pct : (cached_has_sb ? cached_sb : (fn_sb ? fn_sb() : 100));
        fn_s4(pct, sb);
    } else if (fn_s35) {
        fn_s35(pct);
    }

    return make_undefined(env);
}

napi_value NapiGetFontScale(napi_env env, napi_callback_info /*info*/)
{
    get_int_fn fn = nullptr;
    int cached_val = 100;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.get_font_scale;
        cached_val = g_cached.font_scale;
    }
    return make_int32(env, fn ? fn() : cached_val);
}

napi_value NapiSetUpscaler(napi_env env, napi_callback_info info)
{
    size_t argc = 4;
    napi_value argv[4] = { nullptr, nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string mode = "default";
    int32_t strength = 50;
    int32_t vibrance = 0;
    int32_t gamma_pct = 100;

    if (argc >= 1 && argv[0]) get_napi_string(env, argv[0], &mode);
    if (argc >= 2 && argv[1]) napi_get_value_int32(env, argv[1], &strength);
    if (argc >= 3 && argv[2]) napi_get_value_int32(env, argv[2], &vibrance);
    if (argc >= 4 && argv[3]) napi_get_value_int32(env, argv[3], &gamma_pct);

    if (mode.empty())
        mode = "default";

    /* Update env vars so System 3 and any subsequent reload picks them up */
    setenv("ALICEHUB_UPSCALER", mode.c_str(), 1);
    setenv("ALICEHUB_UPSCALER_STRENGTH", std::to_string(strength).c_str(), 1);
    setenv("ALICEHUB_UPSCALER_VIBRANCE", std::to_string(vibrance).c_str(), 1);
    setenv("ALICEHUB_UPSCALER_GAMMA", std::to_string(gamma_pct).c_str(), 1);

    EngineKind kind = EngineKind::None;
    set_str_bool_fn fn_s4 = nullptr;
    xsys35_set_upscaler_fn fn_s35 = nullptr;
    void_fn fn_reload = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.upscaler_set = true;
        g_cached.upscaler_mode = mode;
        g_cached.upscaler_strength = strength;
        g_cached.upscaler_vibrance = vibrance;
        g_cached.upscaler_gamma = gamma_pct;
        kind = g_engine.kind;
        fn_s4 = g_engine.xsys4_set_upscaler_json;
        fn_s35 = g_engine.xsys35_set_upscaler_config;
        fn_reload = g_engine.reload_upscaler;
    }

    if (kind == EngineKind::XSystem4 && fn_s4) {
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "{\"mode\":\"%s\",\"strength\":%d,\"vibrance\":%d,\"gamma\":%d}",
                 json_escape(mode).c_str(), strength, vibrance, gamma_pct);
        return make_bool(env, fn_s4(buf));
    }

    if (kind == EngineKind::XSystem35 && fn_s35) {
        XSystem35UpscalerConfig cfg;
        std::memset(&cfg, 0, sizeof(cfg));
        snprintf(cfg.mode, sizeof(cfg.mode), "%s", mode.c_str());
        cfg.has_strength = true;
        cfg.strength = strength;
        cfg.has_vibrance = true;
        cfg.vibrance = vibrance;
        cfg.has_gamma = true;
        cfg.gamma_pct = gamma_pct;
        fn_s35(&cfg);
        if (fn_reload)
            fn_reload();
        return make_bool(env, true);
    }

    if (kind == EngineKind::System3 && fn_reload) {
        fn_reload();
        return make_bool(env, true);
    }

    /* Cached for upcoming launch */
    return make_bool(env, true);
}

/* ------------------------------------------------------------------------- */
/* 7. Quick-save 10 slots (System 4)                                         */
/* ------------------------------------------------------------------------- */

napi_value NapiQuickSaveSlot(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    std::string thumb_path;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &thumb_path);

    quicksave_slot_fn fn_save = nullptr;
    save_screenshot_json_fn fn_shot = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn_save = g_engine.quicksave_save;
        fn_shot = g_engine.save_screenshot_json;
    }

    if (!fn_save)
        return make_bool(env, false);

    char *raw = fn_save(slot);
    if (!raw)
        return make_bool(env, false);

    std::string resp(raw);
    std::free(raw);

    bool ok = json_extract_bool(resp, "ok", false);
    if (ok && !thumb_path.empty()) {
        std::string generated_thumb;
        if (json_extract_string(resp, "thumbnailPath", &generated_thumb) && !generated_thumb.empty()) {
            copy_file_bytes(generated_thumb, thumb_path);
        } else if (fn_shot) {
            mkdir_parent_for_file(thumb_path);
            char *shot_raw = fn_shot(thumb_path.c_str());
            if (shot_raw)
                std::free(shot_raw);
        }
    }
    return make_bool(env, ok);
}

napi_value NapiQuickLoadSlot(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);

    quicksave_slot_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.quicksave_load;
    }
    if (!fn)
        return make_bool(env, false);

    char *raw = fn(slot);
    if (!raw)
        return make_bool(env, false);
    std::string resp(raw);
    std::free(raw);
    return make_bool(env, json_extract_bool(resp, "ok", false));
}

napi_value NapiQuickDeleteSlot(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);

    quicksave_slot_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.quicksave_delete;
    }
    if (!fn)
        return make_bool(env, false);

    char *raw = fn(slot);
    if (!raw)
        return make_bool(env, false);
    std::string resp(raw);
    std::free(raw);
    return make_bool(env, json_extract_bool(resp, "ok", false));
}

napi_value NapiQuickListSlotsJson(napi_env env, napi_callback_info /*info*/)
{
    get_alloc_str_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.quicksave_list_json;
    }
    if (fn) {
        char *raw = fn();
        if (raw) {
            std::string s(raw);
            std::free(raw);
            return make_string(env, s);
        }
    }
    return make_string(env, "{\"supported\":false,\"maxSlots\":10,\"slots\":[]}");
}

/* ------------------------------------------------------------------------- */
/* 8. Live game modifier (System 4 / System 3.5 / System 3)                  */
/* ------------------------------------------------------------------------- */

napi_value NapiGetModifierStateJson(napi_env env, napi_callback_info /*info*/)
{
    get_alloc_str_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.modifier_live_state_json;
    }
    if (fn) {
        char *raw = fn();
        if (raw) {
            std::string s(raw);
            std::free(raw);
            return make_string(env, s);
        }
    }
    return make_string(env, "{\"inGame\":false}");
}

napi_value NapiGetModifierLocksJson(napi_env env, napi_callback_info /*info*/)
{
    EngineKind kind = EngineKind::None;
    get_str_fn fn_game = nullptr;
    get_game_lock_fn fn_get_game = nullptr;
    get_int_fn fn_get_s35 = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        kind = g_engine.kind;
        fn_game = g_engine.modifier_current_game;
        fn_get_game = g_engine.modifier_get_game_locks;
        fn_get_s35 = g_engine.xsys35_modifier_get_locks;
    }

    std::string game_id;
    int mask = 0;

    if ((kind == EngineKind::XSystem4 || kind == EngineKind::System3) && fn_get_game) {
        const char *gid = fn_game ? fn_game() : "";
        game_id = gid ? gid : "";
        if (!game_id.empty())
            mask = fn_get_game(game_id.c_str());
    } else if (kind == EngineKind::XSystem35 && fn_get_s35) {
        game_id = "escalayer";
        mask = fn_get_s35();
    }

    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"gameId\":\"%s\",\"mask\":%d,\"lockMask\":%d}",
             json_escape(game_id).c_str(), mask, mask);
    return make_string(env, buf);
}

napi_value NapiSetModifierLocksJson(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string locks_json;
    if (argc < 1 || !argv[0] || !get_napi_string(env, argv[0], &locks_json))
        return make_bool(env, false);

    EngineKind kind = EngineKind::None;
    get_str_fn fn_game = nullptr;
    set_game_lock_fn fn_set_game = nullptr;
    set_int_fn fn_set_s35 = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        kind = g_engine.kind;
        fn_game = g_engine.modifier_current_game;
        fn_set_game = g_engine.modifier_set_game_locks;
        fn_set_s35 = g_engine.xsys35_modifier_set_locks;
    }

    int mask = 0;
    bool has_mask = json_extract_int(locks_json, "mask", &mask);
    if (!has_mask)
        has_mask = json_extract_int(locks_json, "lockMask", &mask);
    if (!has_mask)
        has_mask = json_extract_int(locks_json, "locks", &mask);

    std::string game_id;
    if (!json_extract_string(locks_json, "gameId", &game_id))
        json_extract_string(locks_json, "game", &game_id);
    if (game_id.empty() && fn_game) {
        const char *gid = fn_game();
        if (gid)
            game_id = gid;
    }

    /* Fallback: support {"<gameId>": <mask>} map format */
    if (!has_mask && !game_id.empty()) {
        has_mask = json_extract_int(locks_json, game_id.c_str(), &mask);
    }

    if (!has_mask)
        return make_bool(env, false);

    if ((kind == EngineKind::XSystem4 || kind == EngineKind::System3) && fn_set_game) {
        if (game_id.empty())
            return make_bool(env, false);
        fn_set_game(game_id.c_str(), mask);
        return make_bool(env, true);
    }
    if (kind == EngineKind::XSystem35 && fn_set_s35) {
        fn_set_s35(mask);
        return make_bool(env, true);
    }
    return make_bool(env, false);
}

napi_value NapiApplyModifierAction(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string action_json;
    if (argc < 1 || !argv[0] || !get_napi_string(env, argv[0], &action_json) || action_json.empty())
        return make_string(env, "{\"ok\":false}");

    set_str_void_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.modifier_apply_action;
    }
    if (!fn)
        return make_string(env, "{\"ok\":false}");

    fn(action_json.c_str());
    return make_string(env, "{\"ok\":true}");
}

/* ------------------------------------------------------------------------- */
/* 9. Virtual gamepad & synthetic input                                      */
/* ------------------------------------------------------------------------- */

napi_value NapiSetGamepadConfigJson(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string cfg;
    if (argc >= 1 && argv[0])
        get_napi_string(env, argv[0], &cfg);

    set_str_void_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.gamepad_cfg_set = true;
        g_cached.gamepad_cfg_json = cfg;
        fn = g_engine.set_gamepad_config_json;
    }
    if (fn)
        fn(cfg.c_str());

    return make_undefined(env);
}

napi_value NapiSetVirtualStick(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t stick_id = 0;
    double x = 0.0, y = 0.0;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &stick_id);
    if (argc >= 2 && argv[1]) napi_get_value_double(env, argv[1], &x);
    if (argc >= 3 && argv[2]) napi_get_value_double(env, argv[2], &y);

    set_vstick_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.set_virtual_stick;
    }
    if (fn)
        fn(stick_id, static_cast<float>(x), static_cast<float>(y));

    return make_undefined(env);
}

napi_value NapiSetVirtualDpad(napi_env env, napi_callback_info info)
{
    size_t argc = 4;
    napi_value argv[4] = { nullptr, nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    bool up = false, down = false, left = false, right = false;
    if (argc >= 1 && argv[0]) napi_get_value_bool(env, argv[0], &up);
    if (argc >= 2 && argv[1]) napi_get_value_bool(env, argv[1], &down);
    if (argc >= 3 && argv[2]) napi_get_value_bool(env, argv[2], &left);
    if (argc >= 4 && argv[3]) napi_get_value_bool(env, argv[3], &right);

    EngineKind kind = EngineKind::None;
    set_vdpad_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        kind = g_engine.kind;
        fn = g_engine.set_virtual_dpad;
    }
    if (fn) {
        /* Engine signature is (stick_mode, left, right, up, down) */
        fn(kStickModeArrows, left, right, up, down);
    } else if (kind == EngineKind::System3) {
        /* System 3 has no vpad hook: emit Arrow SDL key transitions */
        const bool next[4] = { up, down, left, right };
        const int codes[4] = { kScancodeUp, kScancodeDown, kScancodeLeft, kScancodeRight };
        std::lock_guard<std::mutex> dlock(g_s3_dpad_mutex);
        for (int i = 0; i < 4; i++) {
            if (g_s3_dpad_state[i] != next[i]) {
                g_s3_dpad_state[i] = next[i];
                push_sdl2_key_event(codes[i], next[i]);
            }
        }
    }

    return make_undefined(env);
}

napi_value NapiSetVirtualButton(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t button_id = 0;
    bool pressed = false;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &button_id);
    if (argc >= 2 && argv[1]) napi_get_value_bool(env, argv[1], &pressed);

    set_vbtn_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.set_virtual_button;
    }
    if (fn && button_id >= 0 && button_id < 32) {
        /* Route as Joypad button action so we never duplicate synthetic key/mouse events
         * pushed alongside virtual buttons by VirtualGamepadOverlay.ets */
        fn(button_id, kInputActionJoypadBtn, button_id, 0, false, pressed);
    }

    return make_undefined(env);
}

napi_value NapiClearVirtualInputs(napi_env env, napi_callback_info /*info*/)
{
    EngineKind kind = EngineKind::None;
    void_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        kind = g_engine.kind;
        fn = g_engine.clear_virtual_inputs;
    }
    if (fn)
        fn();

    if (kind == EngineKind::System3) {
        const int codes[4] = { kScancodeUp, kScancodeDown, kScancodeLeft, kScancodeRight };
        std::lock_guard<std::mutex> dlock(g_s3_dpad_mutex);
        for (int i = 0; i < 4; i++) {
            if (g_s3_dpad_state[i]) {
                g_s3_dpad_state[i] = false;
                push_sdl2_key_event(codes[i], false);
            }
        }
    }
    return make_undefined(env);
}

napi_value NapiSendKeyEvent(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t scancode = 0;
    bool pressed = false;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &scancode);
    if (argc >= 2 && argv[1]) napi_get_value_bool(env, argv[1], &pressed);

    if (scancode > 0)
        push_sdl2_key_event(scancode, pressed);

    return make_undefined(env);
}

napi_value NapiSendMouseButton(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t button = 1;
    bool pressed = false;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &button);
    if (argc >= 2 && argv[1]) napi_get_value_bool(env, argv[1], &pressed);

    if (button > 0)
        push_sdl2_mouse_button_event(button, pressed);

    return make_undefined(env);
}

/* ------------------------------------------------------------------------- */
/* 10. AI Translation hook (System 4)                                        */
/* ------------------------------------------------------------------------- */

napi_value NapiSetAiTranslateCallback(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    napi_threadsafe_function new_tsfn = nullptr;
    if (argc >= 1 && argv[0]) {
        napi_valuetype t = napi_undefined;
        if (napi_typeof(env, argv[0], &t) == napi_ok && t == napi_function) {
            napi_value res_name = make_string(env, "AliceHubAiTranslate");
            if (napi_create_threadsafe_function(
                    env, argv[0], nullptr, res_name,
                    0, 1, nullptr, nullptr, nullptr,
                    call_js_ai_translate, &new_tsfn) != napi_ok) {
                new_tsfn = nullptr;
            }
        }
    }

    napi_threadsafe_function old_tsfn = nullptr;
    {
        std::lock_guard<std::mutex> ai_lock(g_ai_tsfn_mutex);
        old_tsfn = g_ai_tsfn;
        g_ai_tsfn = new_tsfn;
    }

    set_ai_cb_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.set_ai_callback;
    }
    if (fn) {
        fn(new_tsfn ? ohos_ai_native_trampoline : nullptr);
    }

    if (old_tsfn) {
        napi_release_threadsafe_function(old_tsfn, napi_tsfn_release);
    }

    return make_undefined(env);
}

napi_value NapiSubmitAiTranslation(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string source_text;
    std::string translated_text;
    if (argc < 2 || !argv[0] || !argv[1] ||
        !get_napi_string(env, argv[0], &source_text) ||
        !get_napi_string(env, argv[1], &translated_text)) {
        return make_undefined(env);
    }

    submit_ai_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        fn = g_engine.submit_ai_translation;
    }
    if (fn)
        fn(source_text.c_str(), translated_text.c_str());

    return make_undefined(env);
}

napi_value NapiSetAiTranslateEnabled(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    bool enabled = false;
    bool prefetch = false;
    if (argc >= 1 && argv[0]) napi_get_value_bool(env, argv[0], &enabled);
    if (argc >= 2 && argv[1]) napi_get_value_bool(env, argv[1], &prefetch);

    set_ai_enabled_fn fn = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.ai_enabled_set = true;
        g_cached.ai_enabled = enabled;
        g_cached.ai_prefetch = prefetch;
        fn = g_engine.set_ai_enabled;
    }
    if (fn)
        fn(enabled, prefetch);

    return make_undefined(env);
}

/* ------------------------------------------------------------------------- */
/* Module Init                                                               */
/* ------------------------------------------------------------------------- */

napi_value Init(napi_env env, napi_value exports)
{
    napi_property_descriptor desc[] = {
        { "initBridge",             nullptr, NapiInitBridge,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "launchGame",             nullptr, NapiLaunchGame,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "stopGame",               nullptr, NapiStopGame,               nullptr, nullptr, nullptr, napi_default, nullptr },
        { "isGameRunning",          nullptr, NapiIsGameRunning,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "notifyBackground",       nullptr, NapiNotifyBackground,       nullptr, nullptr, nullptr, napi_default, nullptr },
        { "extractArchive",         nullptr, NapiExtractArchive,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setGameSpeed",           nullptr, NapiSetGameSpeed,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getGameSpeed",           nullptr, NapiGetGameSpeed,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setCtrlSkip",            nullptr, NapiSetCtrlSkip,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getCtrlSkip",            nullptr, NapiGetCtrlSkip,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setAudioMixer",          nullptr, NapiSetAudioMixer,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getAudioMixerJson",      nullptr, NapiGetAudioMixerJson,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "saveScreenshot",         nullptr, NapiSaveScreenshot,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setFontScale",           nullptr, NapiSetFontScale,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getFontScale",           nullptr, NapiGetFontScale,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setUpscaler",            nullptr, NapiSetUpscaler,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickSaveSlot",          nullptr, NapiQuickSaveSlot,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickLoadSlot",          nullptr, NapiQuickLoadSlot,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickDeleteSlot",        nullptr, NapiQuickDeleteSlot,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickListSlotsJson",     nullptr, NapiQuickListSlotsJson,     nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getModifierStateJson",   nullptr, NapiGetModifierStateJson,   nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getModifierLocksJson",   nullptr, NapiGetModifierLocksJson,   nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setModifierLocksJson",   nullptr, NapiSetModifierLocksJson,   nullptr, nullptr, nullptr, napi_default, nullptr },
        { "applyModifierAction",    nullptr, NapiApplyModifierAction,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setGamepadConfigJson",   nullptr, NapiSetGamepadConfigJson,   nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setVirtualStick",        nullptr, NapiSetVirtualStick,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setVirtualDpad",         nullptr, NapiSetVirtualDpad,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setVirtualButton",       nullptr, NapiSetVirtualButton,       nullptr, nullptr, nullptr, napi_default, nullptr },
        { "clearVirtualInputs",     nullptr, NapiClearVirtualInputs,     nullptr, nullptr, nullptr, napi_default, nullptr },
        { "sendKeyEvent",           nullptr, NapiSendKeyEvent,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "sendMouseButton",        nullptr, NapiSendMouseButton,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setAiTranslateCallback", nullptr, NapiSetAiTranslateCallback, nullptr, nullptr, nullptr, napi_default, nullptr },
        { "submitAiTranslation",    nullptr, NapiSubmitAiTranslation,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setAiTranslateEnabled",  nullptr, NapiSetAiTranslateEnabled,  nullptr, nullptr, nullptr, napi_default, nullptr },
    };

    napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);
    return exports;
}

static napi_module g_alicehub_ohos_module = {
    1,
    0,
    nullptr,
    Init,
    "alicehub_ohos",
    nullptr,
    { 0 },
};

} // namespace

extern "C" __attribute__((constructor)) void RegisterAliceHubOhosModule(void)
{
    napi_module_register(&g_alicehub_ohos_module);
}
