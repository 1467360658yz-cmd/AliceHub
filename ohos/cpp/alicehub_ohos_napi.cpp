#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <napi/native_api.h>

#include "archive_ohos.h"
#include "ohos_engine_platform.h"
#include "sync_transport.h"

#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <shared_mutex>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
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
constexpr int kInputActionMouseBtn = 2;
constexpr int kInputActionJoypadBtn = 5;
constexpr int kVkMouseLeft = 0x01;
constexpr int kVkMouseRight = 0x02;
constexpr int kVkMouseMiddle = 0x04;
constexpr int kVpadSlotMouseLeft = 24;
constexpr int kVpadSlotMouseMiddle = 25;
constexpr int kVpadSlotMouseRight = 26;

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
using ohos_http_start_cb_t = bool (*)(uint32_t req_id, bool is_post, const char *url,
                                      const uint8_t *body, size_t body_len);
using ohos_http_cancel_cb_t = void (*)(uint32_t req_id);
using set_http_backend_fn = void (*)(ohos_http_start_cb_t, ohos_http_cancel_cb_t);
using http_complete_fn = void (*)(uint32_t req_id, bool ok, const uint8_t *data, size_t len);

/* SDL2/SDL3 dynamic symbols (only thread-safe event queue / atomic query entrypoints) */
using sdl_push_event_fn = int (*)(SDL_Event *);
using sdl_peep_events_fn = int (*)(SDL_Event *, int, int, Uint32, Uint32);
using sdl3_push_event_fn = bool (*)(void *);
using sdl3_get_pointer_pos_fn = void (*)(int *, int *);
using sdl3_is_video_active_fn = bool (*)(void);
using sdl3_notify_audio_fg_fn = void (*)(void);

/* Ref-counted engine session referencing a resident dlopen handle so concurrent
 * NAPI / async-worker callers finish cleanly before session teardown completes. */
struct EngineSession {
    EngineKind kind = EngineKind::None;
    void *handle = nullptr; /* Non-owning: cached permanently in g_engine_lib_handles */
    std::atomic<bool> active{ true };
    mutable std::shared_mutex call_mutex;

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

    /* Font scale & typography adjustments */
    set_ui_scale_fn xsys4_set_ui_scale = nullptr;
    get_int_fn get_font_scale = nullptr;
    get_int_fn xsys4_get_scrollbar_scale = nullptr;
    set_int_fn xsys35_set_font_scale = nullptr;
    set_int_fn set_letter_spacing = nullptr;
    get_int_fn get_letter_spacing = nullptr;
    set_int_fn set_line_spacing = nullptr;
    get_int_fn get_line_spacing = nullptr;
    set_bool_fn set_overflow_guard = nullptr;
    get_bool_fn get_overflow_guard = nullptr;

    /* Upscaler */
    set_str_bool_fn xsys4_set_upscaler_json = nullptr;
    void_fn reload_upscaler = nullptr;
    xsys35_set_upscaler_fn xsys35_set_upscaler_config = nullptr;
    /* System 3 shares the exact AliceHubS3UpscalerConfig ABI with XSystem35UpscalerConfig */
    xsys35_set_upscaler_fn s3_set_upscaler_config = nullptr;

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
    void_fn modifier_restart_game = nullptr;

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

    /* System 4 HTTPDownloader async bridge */
    set_http_backend_fn set_http_backend = nullptr;
    http_complete_fn http_complete = nullptr;

    EngineSession() = default;
    EngineSession(const EngineSession &) = delete;
    EngineSession &operator=(const EngineSession &) = delete;

    ~EngineSession()
    {
        /* Do NOT dlclose(handle) on HarmonyOS NEXT: OpenHarmony's musl dynamic
         * linker unmaps DSO .text segments on dlclose(), causing SIGSEGV when
         * game_thread_main() exits and runs pthread TSD / thread_local destructors
         * registered by engine libraries (e.g. libsys4 zlib/ajp TLS keys). All
         * three engines support clean multi-session reuse while resident. */
        handle = nullptr;
    }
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
    bool letter_spacing_set = false;
    int letter_spacing = 100;
    bool line_spacing_set = false;
    int line_spacing = 100;
    bool overflow_guard_set = false;
    bool overflow_guard = true;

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
    uint64_t launch_gen = 0;
    napi_threadsafe_function on_exit_tsfn = nullptr;
};

struct LaunchWorkData {
    std::unique_ptr<LaunchSession> session;
    uint64_t launch_gen = 0;
    napi_deferred deferred = nullptr; /* non-null for launchGameAsync; null for launchGame */
    napi_async_work work = nullptr;
    bool started = false;
    bool cancelled = false;
    std::string error_message;
};

struct ExitPayload {
    int exit_code = 0;
    std::string error_message;
};

struct AiSourcePayload {
    std::string source_text;
};

struct HttpRequestPayload {
    uint32_t req_id = 0;
    bool is_post = false;
    std::string url;
    std::vector<uint8_t> body;
};

struct HttpCancelPayload {
    uint32_t req_id = 0;
};

struct ExtractProgressPayload {
    int files_done = 0;
    int64_t bytes_done = 0;
    std::string current_entry;
};

struct ExtractWorkData {
    std::string archive_path;
    int archive_fd = -1;
    bool use_fd = false;
    std::string dest_dir;
    napi_deferred deferred = nullptr;
    napi_async_work work = nullptr;
    napi_threadsafe_function progress_tsfn = nullptr;
    alignas(4) int cancel_flag = 0;
    int files_extracted = -1;
    std::string error_message;

    ~ExtractWorkData()
    {
        if (archive_fd >= 0) {
            close(archive_fd);
            archive_fd = -1;
        }
    }
};

struct AsyncBoolWorkData {
    enum class Op {
        SaveScreenshot,
        QuickSaveSlot,
        QuickLoadSlot,
    };
    Op op = Op::SaveScreenshot;
    std::string path;
    int32_t slot = 1;
    bool result = false;
    napi_deferred deferred = nullptr;
    napi_async_work work = nullptr;
};

/* Global bridge state */
std::mutex g_engine_mutex;
std::shared_ptr<EngineSession> g_engine_session;
CachedRuntimeOptions g_cached;

std::mutex g_exit_wait_mutex;
std::condition_variable g_exit_wait_cv;
uint64_t g_launch_generation = 0;
uint64_t g_stop_generation = 0;
uint64_t g_active_session_gen = 0;
uint64_t g_quit_dispatched_gen = 0;
std::atomic<bool> g_game_running{ false };
std::atomic<bool> g_launch_pending{ false };
std::atomic<bool> g_stop_requested{ false };

/* Permanent per-engine dlopen cache (never dlclose'd on HarmonyOS NEXT musl). */
std::mutex g_engine_lib_mutex;
void *g_engine_lib_handles[4] = { nullptr, nullptr, nullptr, nullptr };

void *open_or_get_engine_library(EngineKind kind, const char *lib_name, std::string *err_out)
{
    const size_t idx = static_cast<size_t>(kind);
    if (idx >= 4 || !lib_name)
        return nullptr;

    std::lock_guard<std::mutex> lock(g_engine_lib_mutex);
    if (g_engine_lib_handles[idx])
        return g_engine_lib_handles[idx];

    int flags = RTLD_NOW | RTLD_LOCAL;
#ifdef RTLD_NODELETE
    void *h = dlopen(lib_name, flags | RTLD_NODELETE);
    if (!h) {
        h = dlopen(lib_name, flags);
    }
#else
    void *h = dlopen(lib_name, flags);
#endif
    if (!h && err_out) {
        const char *dle = dlerror();
        *err_out = std::string("dlopen(") + lib_name + ") failed: " + (dle ? dle : "unknown");
    }
    g_engine_lib_handles[idx] = h;
    return h;
}

std::mutex g_extract_mutex;
std::vector<ExtractWorkData *> g_active_extracts;

std::mutex g_ai_tsfn_mutex;
napi_threadsafe_function g_ai_tsfn = nullptr;

std::mutex g_http_tsfn_mutex;
napi_threadsafe_function g_http_req_tsfn = nullptr;
napi_threadsafe_function g_http_cancel_tsfn = nullptr;

/* System 3 synthetic D-pad key tracking */
std::mutex g_s3_dpad_mutex;
bool g_s3_dpad_state[4] = { false, false, false, false }; /* up, down, left, right */

std::shared_ptr<EngineSession> acquire_active_session()
{
    std::lock_guard<std::mutex> lock(g_engine_mutex);
    if (!g_engine_session || !g_engine_session->active.load(std::memory_order_acquire))
        return nullptr;
    return g_engine_session;
}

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
/* SDL2 dynamic event dispatch helpers (cached handles, thread-safe only)    */
/* ------------------------------------------------------------------------- */

struct CachedSdlSymbols {
    void *sdl2_handle = nullptr;
    sdl_push_event_fn push_event = nullptr;
    sdl_peep_events_fn peep_events = nullptr;
    void *sdl3_handle = nullptr;
    sdl3_push_event_fn sdl3_push_event = nullptr;
    sdl3_get_pointer_pos_fn sdl3_get_pointer_pos = nullptr;
    sdl3_is_video_active_fn sdl3_is_video_active = nullptr;
    sdl3_notify_audio_fg_fn sdl3_notify_audio_fg = nullptr;
};

std::mutex g_sdl_sym_mutex;
CachedSdlSymbols g_sdl_syms;
std::atomic<bool> g_sdl2_syms_ready{ false };
std::atomic<bool> g_sdl3_syms_ready{ false };

bool ensure_sdl2_symbols(bool allow_load)
{
    if (g_sdl2_syms_ready.load(std::memory_order_acquire))
        return g_sdl_syms.push_event != nullptr;

    std::lock_guard<std::mutex> lock(g_sdl_sym_mutex);
    if (g_sdl2_syms_ready.load(std::memory_order_relaxed))
        return g_sdl_syms.push_event != nullptr;

    /* Never pass RTLD_GLOBAL for libSDL2.so to avoid colliding with libSDL3.so */
    void *h = dlopen("libSDL2.so", RTLD_NOW | RTLD_NOLOAD);
    if (!h && allow_load)
        h = dlopen("libSDL2.so", RTLD_NOW | RTLD_LOCAL);
    if (!h)
        return false;

    g_sdl_syms.sdl2_handle = h;
    g_sdl_syms.push_event = reinterpret_cast<sdl_push_event_fn>(dlsym(h, "SDL_PushEvent"));
    g_sdl_syms.peep_events = reinterpret_cast<sdl_peep_events_fn>(dlsym(h, "SDL_PeepEvents"));
    g_sdl2_syms_ready.store(true, std::memory_order_release);
    return g_sdl_syms.push_event != nullptr;
}

bool ensure_sdl3_push_symbol()
{
    if (g_sdl3_syms_ready.load(std::memory_order_acquire))
        return g_sdl_syms.sdl3_push_event != nullptr;

    std::lock_guard<std::mutex> lock(g_sdl_sym_mutex);
    if (g_sdl3_syms_ready.load(std::memory_order_relaxed))
        return g_sdl_syms.sdl3_push_event != nullptr;

    void *h = dlopen("libSDL3.so", RTLD_NOW | RTLD_NOLOAD);
    if (!h)
        return false;

    g_sdl_syms.sdl3_handle = h;
    g_sdl_syms.sdl3_push_event = reinterpret_cast<sdl3_push_event_fn>(dlsym(h, "SDL_PushEvent"));
    g_sdl_syms.sdl3_get_pointer_pos =
        reinterpret_cast<sdl3_get_pointer_pos_fn>(dlsym(h, "SDL_OpenHarmonyGetLastPointerPosition"));
    g_sdl_syms.sdl3_is_video_active =
        reinterpret_cast<sdl3_is_video_active_fn>(dlsym(h, "SDL_OpenHarmonyIsVideoActive"));
    if (!g_sdl_syms.sdl3_is_video_active) {
        g_sdl_syms.sdl3_is_video_active =
            reinterpret_cast<sdl3_is_video_active_fn>(dlsym(RTLD_DEFAULT, "SDL_OpenHarmonyIsVideoActive"));
    }
    g_sdl_syms.sdl3_notify_audio_fg =
        reinterpret_cast<sdl3_notify_audio_fg_fn>(dlsym(h, "SDL_OpenHarmonyNotifyAudioForeground"));
    g_sdl3_syms_ready.store(true, std::memory_order_release);
    return g_sdl_syms.sdl3_push_event != nullptr;
}

bool is_sdl3_video_active()
{
    ensure_sdl3_push_symbol();
    if (g_sdl3_syms_ready.load(std::memory_order_acquire)) {
        return g_sdl_syms.sdl3_is_video_active ? g_sdl_syms.sdl3_is_video_active() : false;
    }
    auto fn = reinterpret_cast<sdl3_is_video_active_fn>(dlsym(RTLD_DEFAULT, "SDL_OpenHarmonyIsVideoActive"));
    return fn ? fn() : false;
}

/* Thread-safe US-QWERTY scancode -> SDL2 keycode mapping (avoids querying
 * non-thread-safe SDL_GetKeyFromScancode / SDL_GetKeyboardFocus on UI thread). */
SDL_Keycode scancode_to_sdl2_keycode(int scancode)
{
    if (scancode >= 4 && scancode <= 29)
        return static_cast<SDL_Keycode>('a' + (scancode - 4));
    if (scancode >= 30 && scancode <= 38)
        return static_cast<SDL_Keycode>('1' + (scancode - 30));
    if (scancode == 39)
        return static_cast<SDL_Keycode>('0');
    switch (scancode) {
    case 40: return static_cast<SDL_Keycode>('\r');  /* SDL_SCANCODE_RETURN */
    case 41: return static_cast<SDL_Keycode>(27);    /* SDL_SCANCODE_ESCAPE */
    case 42: return static_cast<SDL_Keycode>('\b');  /* SDL_SCANCODE_BACKSPACE */
    case 43: return static_cast<SDL_Keycode>('\t');  /* SDL_SCANCODE_TAB */
    case 44: return static_cast<SDL_Keycode>(' ');   /* SDL_SCANCODE_SPACE */
    default: return static_cast<SDL_Keycode>(scancode | (1 << 30));
    }
}

void push_sdl_quit_event()
{
    if (!is_sdl3_video_active())
        return;

    if (ensure_sdl2_symbols(false) && g_sdl_syms.push_event) {
        SDL_Event ev;
        std::memset(&ev, 0, sizeof(ev));
        ev.type = SDL_QUIT;
        g_sdl_syms.push_event(&ev);
        return;
    }

    /* Fallback to libSDL3.so directly (SDL_EVENT_QUIT == 0x100) */
    if (ensure_sdl3_push_symbol() && g_sdl_syms.sdl3_push_event) {
        uint8_t ev3[128];
        std::memset(ev3, 0, sizeof(ev3));
        uint32_t quit_type = 0x100;
        std::memcpy(ev3, &quit_type, sizeof(quit_type));
        g_sdl_syms.sdl3_push_event(ev3);
    }
}

void push_sdl2_lifecycle_event(bool in_background)
{
    if (!g_game_running.load(std::memory_order_acquire) ||
        g_stop_requested.load(std::memory_order_acquire) ||
        !is_sdl3_video_active())
        return;

    if (!ensure_sdl2_symbols(false) || !g_sdl_syms.push_event)
        return;

    const Uint32 types[2] = {
        static_cast<Uint32>(in_background ? SDL_APP_WILLENTERBACKGROUND : SDL_APP_WILLENTERFOREGROUND),
        static_cast<Uint32>(in_background ? SDL_APP_DIDENTERBACKGROUND : SDL_APP_DIDENTERFOREGROUND),
    };
    for (Uint32 ev_type : types) {
        if (g_sdl_syms.peep_events) {
            SDL_Event peek;
            std::memset(&peek, 0, sizeof(peek));
            if (g_sdl_syms.peep_events(&peek, 1, SDL_PEEKEVENT, ev_type, ev_type) > 0)
                continue;
        }
        SDL_Event ev;
        std::memset(&ev, 0, sizeof(ev));
        ev.type = ev_type;
        g_sdl_syms.push_event(&ev);
    }
}

void push_sdl2_key_event(int scancode, bool pressed)
{
    if (!g_game_running.load(std::memory_order_acquire) ||
        g_stop_requested.load(std::memory_order_acquire) ||
        !is_sdl3_video_active())
        return;

    if (!ensure_sdl2_symbols(false) || !g_sdl_syms.push_event)
        return;

    SDL_Event ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.type = pressed ? SDL_KEYDOWN : SDL_KEYUP;
    ev.key.windowID = 0;
    ev.key.state = pressed ? SDL_PRESSED : SDL_RELEASED;
    ev.key.repeat = 0;
    ev.key.keysym.scancode = static_cast<SDL_Scancode>(scancode);
    ev.key.keysym.sym = scancode_to_sdl2_keycode(scancode);
    ev.key.keysym.mod = 0;
    g_sdl_syms.push_event(&ev);
}

void push_sdl2_mouse_button_event(int button, bool pressed)
{
    if (!g_game_running.load(std::memory_order_acquire) ||
        g_stop_requested.load(std::memory_order_acquire) ||
        !is_sdl3_video_active())
        return;

    if (!ensure_sdl2_symbols(false) || !g_sdl_syms.push_event)
        return;

    int pointer_x = 0;
    int pointer_y = 0;
    /* Read the atomic last-pointer position from SDL3's OpenHarmony backend so
     * fallback clicks preserve the active cursor location without calling any
     * non-thread-safe SDL video query on the ArkTS UI thread. */
    ensure_sdl3_push_symbol();
    if (g_sdl_syms.sdl3_get_pointer_pos) {
        g_sdl_syms.sdl3_get_pointer_pos(&pointer_x, &pointer_y);
    }

    SDL_Event ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.type = pressed ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    ev.button.windowID = 0;
    ev.button.button = static_cast<Uint8>(button);
    ev.button.state = pressed ? SDL_PRESSED : SDL_RELEASED;
    ev.button.clicks = 1;
    ev.button.x = pointer_x;
    ev.button.y = pointer_y;
    g_sdl_syms.push_event(&ev);
}

void on_surface_destroyed_bridge_hook(void)
{
    /* Transient XComponent surface destruction (backgrounding, screen lock,
     * foldable posture / window transitions) must not kill a running game.
     * SDL3's OPENHARMONY_GLES_SyncSurfaceLocked() detaches and recreates the
     * EGL surface cleanly on resume, while explicit exit / GamePage.aboutToDisappear()
     * stops the engine cleanly via NapiStopGame(). */
    if (g_game_running.load(std::memory_order_acquire)) {
        OHOS_LOGI("Surface destroyed while game running; preserving session for EGL surface recreate");
    }
}

/* ------------------------------------------------------------------------- */
/* AI translation C trampoline -> JS main thread                             */
/* ------------------------------------------------------------------------- */

void clear_pending_napi_exception(napi_env env)
{
    bool pending = false;
    if (napi_is_exception_pending(env, &pending) == napi_ok && pending) {
        napi_value exc = nullptr;
        napi_get_and_clear_last_exception(env, &exc);
    }
}

void call_js_ai_translate(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *payload = static_cast<AiSourcePayload *>(data);
    if (!payload)
        return;
    if (env && js_cb) {
        napi_handle_scope scope = nullptr;
        if (napi_open_handle_scope(env, &scope) == napi_ok && scope) {
            napi_value arg = nullptr;
            if (napi_create_string_utf8(env, payload->source_text.c_str(),
                                        payload->source_text.size(), &arg) == napi_ok) {
                napi_value undefined = nullptr;
                napi_get_undefined(env, &undefined);
                napi_value result = nullptr;
                if (napi_call_function(env, undefined, js_cb, 1, &arg, &result) != napi_ok) {
                    clear_pending_napi_exception(env);
                }
            }
            napi_close_handle_scope(env, scope);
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
/* System 4 HTTPDownloader C trampoline -> JS main thread                    */
/* ------------------------------------------------------------------------- */

void call_js_http_request(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *payload = static_cast<HttpRequestPayload *>(data);
    if (!payload)
        return;
    if (env && js_cb) {
        napi_handle_scope scope = nullptr;
        if (napi_open_handle_scope(env, &scope) == napi_ok && scope) {
            napi_value argv[4] = { nullptr, nullptr, nullptr, nullptr };
            bool ok = true;
            ok = ok && (napi_create_uint32(env, payload->req_id, &argv[0]) == napi_ok);
            ok = ok && (napi_get_boolean(env, payload->is_post, &argv[1]) == napi_ok);
            ok = ok && (napi_create_string_utf8(env, payload->url.c_str(),
                                                payload->url.size(), &argv[2]) == napi_ok);
            if (ok) {
                if (payload->is_post && !payload->body.empty()) {
                    void *ab_data = nullptr;
                    if (napi_create_arraybuffer(env, payload->body.size(), &ab_data, &argv[3]) == napi_ok && ab_data) {
                        std::memcpy(ab_data, payload->body.data(), payload->body.size());
                    } else {
                        ok = false;
                    }
                } else {
                    ok = (napi_get_null(env, &argv[3]) == napi_ok);
                }
            }
            if (ok) {
                napi_value undefined = nullptr;
                napi_get_undefined(env, &undefined);
                napi_value result = nullptr;
                if (napi_call_function(env, undefined, js_cb, 4, argv, &result) != napi_ok) {
                    clear_pending_napi_exception(env);
                }
            }
            napi_close_handle_scope(env, scope);
        }
    }
    delete payload;
}

void call_js_http_cancel(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *payload = static_cast<HttpCancelPayload *>(data);
    if (!payload)
        return;
    if (env && js_cb) {
        napi_handle_scope scope = nullptr;
        if (napi_open_handle_scope(env, &scope) == napi_ok && scope) {
            napi_value arg = nullptr;
            if (napi_create_uint32(env, payload->req_id, &arg) == napi_ok) {
                napi_value undefined = nullptr;
                napi_get_undefined(env, &undefined);
                napi_value result = nullptr;
                if (napi_call_function(env, undefined, js_cb, 1, &arg, &result) != napi_ok) {
                    clear_pending_napi_exception(env);
                }
            }
            napi_close_handle_scope(env, scope);
        }
    }
    delete payload;
}

bool ohos_http_start_trampoline(uint32_t req_id, bool is_post, const char *url,
                                const uint8_t *body, size_t body_len)
{
    if (!url || !url[0])
        return false;
    std::lock_guard<std::mutex> lock(g_http_tsfn_mutex);
    if (!g_http_req_tsfn)
        return false;
    auto *payload = new HttpRequestPayload();
    payload->req_id = req_id;
    payload->is_post = is_post;
    payload->url = url;
    if (is_post && body && body_len > 0) {
        payload->body.assign(body, body + body_len);
    }
    if (napi_call_threadsafe_function(g_http_req_tsfn, payload, napi_tsfn_nonblocking) != napi_ok) {
        delete payload;
        return false;
    }
    return true;
}

void ohos_http_cancel_trampoline(uint32_t req_id)
{
    std::lock_guard<std::mutex> lock(g_http_tsfn_mutex);
    if (!g_http_cancel_tsfn)
        return;
    auto *payload = new HttpCancelPayload();
    payload->req_id = req_id;
    if (napi_call_threadsafe_function(g_http_cancel_tsfn, payload, napi_tsfn_nonblocking) != napi_ok) {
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
        napi_handle_scope scope = nullptr;
        if (napi_open_handle_scope(env, &scope) == napi_ok && scope) {
            napi_value argv[2] = { nullptr, nullptr };
            napi_create_int32(env, payload->exit_code, &argv[0]);
            napi_create_string_utf8(env, payload->error_message.c_str(),
                                    payload->error_message.size(), &argv[1]);
            napi_value undefined = nullptr;
            napi_get_undefined(env, &undefined);
            napi_value result = nullptr;
            if (napi_call_function(env, undefined, js_cb, 2, argv, &result) != napi_ok) {
                clear_pending_napi_exception(env);
            }
            napi_close_handle_scope(env, scope);
        }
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

void resolve_engine_symbols(EngineSession &eng, EngineKind kind, void *handle)
{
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
        eng.set_letter_spacing      = resolve_sym<set_int_fn>(handle, "modifier_api_set_letter_spacing");
        eng.get_letter_spacing      = resolve_sym<get_int_fn>(handle, "modifier_api_get_letter_spacing");
        eng.set_line_spacing        = resolve_sym<set_int_fn>(handle, "modifier_api_set_line_spacing");
        eng.get_line_spacing        = resolve_sym<get_int_fn>(handle, "modifier_api_get_line_spacing");
        eng.set_overflow_guard      = resolve_sym<set_bool_fn>(handle, "modifier_api_set_overflow_guard");
        eng.get_overflow_guard      = resolve_sym<get_bool_fn>(handle, "modifier_api_get_overflow_guard");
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
        eng.modifier_restart_game   = resolve_sym<void_fn>(handle, "modifier_api_restart_game");
        eng.set_gamepad_config_json = resolve_sym<set_str_void_fn>(handle, "input_set_gamepad_config_json");
        eng.set_virtual_stick       = resolve_sym<set_vstick_fn>(handle, "input_set_virtual_stick");
        eng.set_virtual_dpad        = resolve_sym<set_vdpad_fn>(handle, "input_set_virtual_dpad");
        eng.set_virtual_button      = resolve_sym<set_vbtn_fn>(handle, "input_set_virtual_button");
        eng.clear_virtual_inputs    = resolve_sym<void_fn>(handle, "input_clear_virtual_inputs");
        eng.set_ai_callback         = resolve_sym<set_ai_cb_fn>(handle, "text_ohos_set_ai_callback");
        eng.submit_ai_translation   = resolve_sym<submit_ai_fn>(handle, "text_ohos_submit_ai_translation");
        eng.set_ai_enabled          = resolve_sym<set_ai_enabled_fn>(handle, "text_ohos_set_ai_enabled");
        eng.set_http_backend        = resolve_sym<set_http_backend_fn>(handle, "alicehub_xsystem4_set_http_backend");
        eng.http_complete           = resolve_sym<http_complete_fn>(handle, "alicehub_xsystem4_http_complete");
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
        eng.set_letter_spacing      = resolve_sym<set_int_fn>(handle, "xsystem35_set_letter_spacing");
        eng.get_letter_spacing      = resolve_sym<get_int_fn>(handle, "xsystem35_get_letter_spacing");
        eng.set_line_spacing        = resolve_sym<set_int_fn>(handle, "xsystem35_set_line_spacing");
        eng.get_line_spacing        = resolve_sym<get_int_fn>(handle, "xsystem35_get_line_spacing");
        eng.set_overflow_guard      = resolve_sym<set_bool_fn>(handle, "xsystem35_set_overflow_guard");
        eng.get_overflow_guard      = resolve_sym<get_bool_fn>(handle, "xsystem35_get_overflow_guard");
        eng.reload_upscaler         = resolve_sym<void_fn>(handle, "xsystem35_reload_upscaler");
        eng.xsys35_set_upscaler_config = resolve_sym<xsys35_set_upscaler_fn>(handle, "xsystem35_set_upscaler_config");
        eng.modifier_current_game   = resolve_sym<get_str_fn>(handle, "xsystem35_modifier_current_game");
        eng.modifier_live_state_json = resolve_sym<get_alloc_str_fn>(handle, "xsystem35_modifier_live_state");
        eng.xsys35_modifier_set_locks = resolve_sym<set_int_fn>(handle, "xsystem35_modifier_set_locks");
        eng.xsys35_modifier_get_locks = resolve_sym<get_int_fn>(handle, "xsystem35_modifier_get_locks");
        eng.modifier_apply_action   = resolve_sym<set_str_void_fn>(handle, "xsystem35_modifier_apply_action");
        eng.set_gamepad_config_json = resolve_sym<set_str_void_fn>(handle, "xsystem35_set_gamepad_config_json");
        eng.set_virtual_stick       = resolve_sym<set_vstick_fn>(handle, "xsystem35_set_virtual_stick");
        eng.set_virtual_dpad        = resolve_sym<set_vdpad_fn>(handle, "xsystem35_set_virtual_dpad");
        eng.set_virtual_button      = resolve_sym<set_vbtn_fn>(handle, "xsystem35_set_virtual_button");
        eng.clear_virtual_inputs    = resolve_sym<void_fn>(handle, "xsystem35_clear_virtual_inputs");
        eng.set_ai_callback         = resolve_sym<set_ai_cb_fn>(handle, "xsystem35_set_ai_callback");
        eng.submit_ai_translation   = resolve_sym<submit_ai_fn>(handle, "xsystem35_submit_ai_translation");
        eng.set_ai_enabled          = resolve_sym<set_ai_enabled_fn>(handle, "xsystem35_set_ai_enabled");
    } else if (kind == EngineKind::System3) {
        eng.get_last_error          = resolve_sym<get_str_fn>(handle, "alicehub_s3_get_last_error");
        eng.notify_background       = resolve_sym<notify_bg_fn>(handle, "alicehub_s3_notify_background");
        eng.save_screenshot_bool    = resolve_sym<save_screenshot_bool_fn>(handle, "alicehub_s3_save_screenshot");
        eng.reload_upscaler         = resolve_sym<void_fn>(handle, "alicehub_s3_reload_upscaler");
        eng.s3_set_upscaler_config  = resolve_sym<xsys35_set_upscaler_fn>(handle, "alicehub_s3_set_upscaler_config");
        eng.modifier_current_game   = resolve_sym<get_str_fn>(handle, "alicehub_s3_current_game");
        eng.modifier_live_state_json = resolve_sym<get_alloc_str_fn>(handle, "alicehub_s3_live_state_json");
        eng.modifier_set_game_locks = resolve_sym<set_game_lock_fn>(handle, "alicehub_s3_set_game_locks");
        eng.modifier_get_game_locks = resolve_sym<get_game_lock_fn>(handle, "alicehub_s3_get_game_locks");
        eng.modifier_apply_action   = resolve_sym<set_str_void_fn>(handle, "alicehub_s3_apply_action");
        eng.set_ai_callback         = resolve_sym<set_ai_cb_fn>(handle, "alicehub_s3_set_ai_callback");
        eng.submit_ai_translation   = resolve_sym<submit_ai_fn>(handle, "alicehub_s3_submit_ai_translation");
        eng.set_ai_enabled          = resolve_sym<set_ai_enabled_fn>(handle, "alicehub_s3_set_ai_enabled");
    }
}

void apply_upscaler_to_engine(const EngineSession &eng, const std::string &mode,
                              int strength, int vibrance, int gamma_pct, bool trigger_reload)
{
    if (eng.kind == EngineKind::XSystem4 && eng.xsys4_set_upscaler_json) {
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "{\"mode\":\"%s\",\"strength\":%d,\"vibrance\":%d,\"gamma\":%d}",
                 json_escape(mode).c_str(), strength, vibrance, gamma_pct);
        eng.xsys4_set_upscaler_json(buf);
        return;
    }
    if (eng.kind == EngineKind::XSystem35 && eng.xsys35_set_upscaler_config) {
        XSystem35UpscalerConfig cfg;
        std::memset(&cfg, 0, sizeof(cfg));
        snprintf(cfg.mode, sizeof(cfg.mode), "%s", mode.c_str());
        cfg.has_strength = true;
        cfg.strength = strength;
        cfg.has_vibrance = true;
        cfg.vibrance = vibrance;
        cfg.has_gamma = true;
        cfg.gamma_pct = gamma_pct;
        eng.xsys35_set_upscaler_config(&cfg);
        if (trigger_reload && eng.reload_upscaler)
            eng.reload_upscaler();
        return;
    }
    if (eng.kind == EngineKind::System3) {
        if (eng.s3_set_upscaler_config) {
            XSystem35UpscalerConfig cfg;
            std::memset(&cfg, 0, sizeof(cfg));
            snprintf(cfg.mode, sizeof(cfg.mode), "%s", mode.c_str());
            cfg.has_strength = true;
            cfg.strength = strength;
            cfg.has_vibrance = true;
            cfg.vibrance = vibrance;
            cfg.has_gamma = true;
            cfg.gamma_pct = gamma_pct;
            eng.s3_set_upscaler_config(&cfg);
        }
        if (trigger_reload && eng.reload_upscaler)
            eng.reload_upscaler();
    }
}

void apply_cached_options_to_engine(const EngineSession &eng, const CachedRuntimeOptions &opt)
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
    if (opt.letter_spacing_set && eng.set_letter_spacing)
        eng.set_letter_spacing(opt.letter_spacing);
    if (opt.line_spacing_set && eng.set_line_spacing)
        eng.set_line_spacing(opt.line_spacing);
    if (opt.overflow_guard_set && eng.set_overflow_guard)
        eng.set_overflow_guard(opt.overflow_guard);
    if (opt.upscaler_set) {
        apply_upscaler_to_engine(eng, opt.upscaler_mode, opt.upscaler_strength,
                                 opt.upscaler_vibrance, opt.upscaler_gamma, false);
    }
    if (opt.gamepad_cfg_set && eng.set_gamepad_config_json)
        eng.set_gamepad_config_json(opt.gamepad_cfg_json.c_str());

    if (eng.set_ai_callback) {
        bool has_ai_cb = false;
        {
            std::lock_guard<std::mutex> ai_lock(g_ai_tsfn_mutex);
            has_ai_cb = (g_ai_tsfn != nullptr);
        }
        eng.set_ai_callback(has_ai_cb ? ohos_ai_native_trampoline : nullptr);
    }
    if (opt.ai_enabled_set && eng.set_ai_enabled) {
        eng.set_ai_enabled(opt.ai_enabled, opt.ai_prefetch);
    }

    if (eng.set_http_backend) {
        bool has_http_cb = false;
        {
            std::lock_guard<std::mutex> http_lock(g_http_tsfn_mutex);
            has_http_cb = (g_http_req_tsfn != nullptr);
        }
        eng.set_http_backend(
            has_http_cb ? ohos_http_start_trampoline : nullptr,
            has_http_cb ? ohos_http_cancel_trampoline : nullptr);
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

bool is_session_stop_requested(uint64_t launch_gen)
{
    std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
    return g_stop_generation >= launch_gen;
}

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

    /* 0. Abort immediately if stopGame() arrived during thread spawn */
    if (is_session_stop_requested(session->launch_gen)) {
        OHOS_LOGI("Game launch cancelled before surface wait");
        exit_code = 0;
        goto finish;
    }

    /* 1. Wait for XComponent surface to become ready (15s timeout, aborts immediately on stopGame) */
    {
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
    }

    if (is_session_stop_requested(session->launch_gen)) {
        OHOS_LOGI("Game launch cancelled after surface wait");
        exit_code = 0;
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

    /* 3. Apply environment variables (strictly on the game thread before engine start) */
    {
        char dir_buf[PATH_MAX];
        if (ohos_platform_get_files_dir(dir_buf, sizeof(dir_buf)))
            set_env_tracked("ALICEHUB_FILES_DIR", dir_buf);
        if (ohos_platform_get_cache_dir(dir_buf, sizeof(dir_buf)))
            set_env_tracked("ALICEHUB_CACHE_DIR", dir_buf);
        for (const auto &kv : session->env) {
            set_env_tracked(kv.first, kv.second);
        }
        CachedRuntimeOptions pre_upscaler;
        {
            std::lock_guard<std::mutex> lock(g_engine_mutex);
            pre_upscaler = g_cached;
        }
        if (pre_upscaler.upscaler_set) {
            set_env_tracked("ALICEHUB_UPSCALER", pre_upscaler.upscaler_mode);
            set_env_tracked("ALICEHUB_UPSCALER_STRENGTH", std::to_string(pre_upscaler.upscaler_strength));
            set_env_tracked("ALICEHUB_UPSCALER_VIBRANCE", std::to_string(pre_upscaler.upscaler_vibrance));
            set_env_tracked("ALICEHUB_UPSCALER_GAMMA", std::to_string(pre_upscaler.upscaler_gamma));
        }
        if (pre_upscaler.font_scale_set) {
            set_env_tracked("XSYS4_FONT_SCALE", std::to_string(pre_upscaler.font_scale));
            set_env_tracked("XSYS35_FONT_SCALE", std::to_string(pre_upscaler.font_scale));
        }
        if (pre_upscaler.letter_spacing_set) {
            set_env_tracked("XSYS4_LETTER_SPACING", std::to_string(pre_upscaler.letter_spacing));
            set_env_tracked("XSYS35_LETTER_SPACING", std::to_string(pre_upscaler.letter_spacing));
        }
        if (pre_upscaler.line_spacing_set) {
            set_env_tracked("XSYS4_LINE_SPACING", std::to_string(pre_upscaler.line_spacing));
            set_env_tracked("XSYS35_LINE_SPACING", std::to_string(pre_upscaler.line_spacing));
        }
        if (pre_upscaler.overflow_guard_set) {
            set_env_tracked("XSYS4_OVERFLOW_GUARD", pre_upscaler.overflow_guard ? "1" : "0");
            set_env_tracked("XSYS35_OVERFLOW_GUARD", pre_upscaler.overflow_guard ? "1" : "0");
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

        if (is_session_stop_requested(session->launch_gen)) {
            OHOS_LOGI("Game launch cancelled before dlopen");
            exit_code = 0;
            goto finish;
        }

        OHOS_LOGI("Loading engine library %{public}s (entry=%{public}s)", lib_name, entry_sym);
        void *handle = open_or_get_engine_library(session->kind, lib_name, &err_msg);
        if (!handle) {
            OHOS_LOGE("%{public}s", err_msg.c_str());
            exit_code = 1;
            goto finish;
        }

        auto eng_session = std::make_shared<EngineSession>();
        eng_session->handle = handle;

        auto main_fn = resolve_sym<engine_main_fn>(handle, entry_sym);
        if (!main_fn) {
            const char *dle = dlerror();
            err_msg = std::string("dlsym(") + entry_sym + ") failed: " + (dle ? dle : "unknown");
            OHOS_LOGE("%{public}s", err_msg.c_str());
            exit_code = 1;
            goto finish;
        }

        resolve_engine_symbols(*eng_session, session->kind, handle);

        bool cancelled_before_publish = false;
        CachedRuntimeOptions cached_copy;
        {
            /* Atomically verify stop generation and publish g_engine_session so a
             * concurrent NapiStopGame() either aborts launch here or sees the
             * published session immediately afterward. */
            std::scoped_lock publish_lock(g_exit_wait_mutex, g_engine_mutex);
            if (g_stop_generation >= session->launch_gen) {
                cancelled_before_publish = true;
            } else {
                g_engine_session = eng_session;
                cached_copy = g_cached;
            }
        }
        if (cancelled_before_publish) {
            OHOS_LOGI("Game launch cancelled before publishing engine session");
            eng_session->active.store(false, std::memory_order_release);
            exit_code = 0;
            goto finish;
        }

        /* Apply any runtime options configured before dlopen completed */
        apply_cached_options_to_engine(*eng_session, cached_copy);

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

        if (is_session_stop_requested(session->launch_gen)) {
            OHOS_LOGI("Game launch cancelled immediately before entering %{public}s", entry_sym);
            exit_code = 0;
        } else {
            OHOS_LOGI("Entering %{public}s with argc=%{public}d", entry_sym,
                      static_cast<int>(argv_storage.size()));
            exit_code = main_fn(static_cast<int>(argv_storage.size()), argv_ptrs.data());
            OHOS_LOGI("%{public}s returned %{public}d", entry_sym, exit_code);

            if (eng_session->get_last_error) {
                const char *last = eng_session->get_last_error();
                if (last && last[0])
                    err_msg = last;
            }
        }

        /* Detach AI and HTTP callbacks and mark session inactive before draining in-flight calls */
        if (eng_session->set_ai_callback) {
            eng_session->set_ai_callback(nullptr);
        }
        if (eng_session->set_http_backend) {
            eng_session->set_http_backend(nullptr, nullptr);
        }

        eng_session->active.store(false, std::memory_order_release);
        bool is_latest_gen = false;
        {
            std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
            is_latest_gen = (g_launch_generation == session->launch_gen);
        }
        {
            std::lock_guard<std::mutex> lock(g_engine_mutex);
            if (g_engine_session == eng_session) {
                g_engine_session.reset();
            }
            if (is_latest_gen && !g_launch_pending.load(std::memory_order_acquire)) {
                g_cached = CachedRuntimeOptions{};
            }
        }

        /* Clear any synthetic System 3 dpad tracking */
        {
            std::lock_guard<std::mutex> dlock(g_s3_dpad_mutex);
            std::memset(g_s3_dpad_state, 0, sizeof(g_s3_dpad_state));
        }

        /* Drain all concurrent NAPI / async-worker calls using this session before
         * dropping eng_session. The underlying engine library handle remains cached. */
        {
            std::unique_lock<std::shared_mutex> drain_lock(eng_session->call_mutex);
        }
    }

finish:
    {
        bool is_latest_gen = false;
        {
            std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
            is_latest_gen = (g_launch_generation == session->launch_gen);
        }
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        if (is_latest_gen && !g_launch_pending.load(std::memory_order_acquire)) {
            g_cached = CachedRuntimeOptions{};
        }
    }
    restore_env();
    {
        std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
        if (g_active_session_gen == session->launch_gen) {
            g_game_running.store(false, std::memory_order_release);
            if (g_stop_generation == session->launch_gen) {
                g_stop_requested.store(false, std::memory_order_release);
            }
        }
    }
    g_exit_wait_cv.notify_all();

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

bool parse_launch_session_config(
    napi_env env,
    napi_value cfg_val,
    std::unique_ptr<LaunchSession> *out_session)
{
    if (!cfg_val || !out_session)
        return false;

    napi_valuetype cfg_type = napi_undefined;
    if (napi_typeof(env, cfg_val, &cfg_type) != napi_ok || cfg_type != napi_object)
        return false;

    auto session = std::make_unique<LaunchSession>();

    /* engine */
    napi_value prop = nullptr;
    if (napi_get_named_property(env, cfg_val, "engine", &prop) != napi_ok ||
        !get_napi_string(env, prop, &session->engine_name)) {
        return false;
    }

    if (session->engine_name == "xsystem4") {
        session->kind = EngineKind::XSystem4;
    } else if (session->engine_name == "xsystem35") {
        session->kind = EngineKind::XSystem35;
    } else if (session->engine_name == "system3") {
        session->kind = EngineKind::System3;
    } else {
        OHOS_LOGE("launchGame: unsupported engine '%{public}s'", session->engine_name.c_str());
        return false;
    }

    /* workDir */
    if (napi_get_named_property(env, cfg_val, "workDir", &prop) == napi_ok && prop) {
        get_napi_string(env, prop, &session->work_dir);
    }

    /* args: string[] */
    if (napi_get_named_property(env, cfg_val, "args", &prop) == napi_ok && prop) {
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
    if (napi_has_named_property(env, cfg_val, "env", &has_env) == napi_ok && has_env) {
        napi_value env_obj = nullptr;
        napi_valuetype env_type = napi_undefined;
        if (napi_get_named_property(env, cfg_val, "env", &env_obj) == napi_ok &&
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

    *out_session = std::move(session);
    return true;
}

void launch_execute_cb(napi_env /*env*/, void *data)
{
    auto *wd = static_cast<LaunchWorkData *>(data);

    /* Wait off the ArkTS UI thread if a previous stopping session is still tearing down */
    {
        std::unique_lock<std::mutex> wlock(g_exit_wait_mutex);
        if (g_game_running.load(std::memory_order_acquire)) {
            g_exit_wait_cv.wait_for(wlock, std::chrono::milliseconds(1500), [wd]() {
                return !g_game_running.load(std::memory_order_acquire) ||
                       g_stop_generation >= wd->launch_gen;
            });
        }
        if (g_stop_generation >= wd->launch_gen) {
            g_launch_pending.store(false, std::memory_order_release);
            wd->cancelled = true;
            wd->started = false;
            g_exit_wait_cv.notify_all();
            return;
        }
        if (g_game_running.load(std::memory_order_acquire)) {
            g_launch_pending.store(false, std::memory_order_release);
            wd->started = false;
            wd->error_message = "Previous game session did not exit in time";
            g_exit_wait_cv.notify_all();
            OHOS_LOGW("launchGame rejected after async wait: previous session still running");
            return;
        }
    }

    /* Register surface callbacks off the ArkTS main thread */
    ohos_platform_set_destroy_hook(on_surface_destroyed_bridge_hook);
    (void)ohos_platform_ensure_surface_callbacks();

    {
        std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
        if (g_stop_generation >= wd->launch_gen) {
            g_launch_pending.store(false, std::memory_order_release);
            wd->cancelled = true;
            wd->started = false;
            g_exit_wait_cv.notify_all();
            return;
        }
        ohos_platform_reset_stop_flag();
        g_stop_requested.store(false, std::memory_order_release);
        g_active_session_gen = wd->launch_gen;
        g_game_running.store(true, std::memory_order_release);
        g_launch_pending.store(false, std::memory_order_release);
    }

    /* Use detached 8 MB thread (musl default stack is 128 KB); detached teardown
     * automatically reclaims resources without ever blocking the UI thread in pthread_join. */
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 8U * 1024U * 1024U);

    LaunchSession *raw_session = wd->session.release();
    pthread_t tid;
    int rc = pthread_create(&tid, &attr, game_thread_main, raw_session);
    pthread_attr_destroy(&attr);

    if (rc != 0) {
        wd->session.reset(raw_session);
        {
            std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
            if (g_active_session_gen == wd->launch_gen) {
                g_game_running.store(false, std::memory_order_release);
            }
        }
        g_exit_wait_cv.notify_all();
        wd->started = false;
        wd->error_message = std::string("pthread_create failed for game thread: ") + std::to_string(rc);
        OHOS_LOGE("%{public}s", wd->error_message.c_str());
        return;
    }

    wd->started = true;
}

void launch_complete_cb(napi_env env, napi_status status, void *data)
{
    auto *wd = static_cast<LaunchWorkData *>(data);
    bool ok = (status == napi_ok && wd->started);

    if (!ok && wd->session && wd->session->on_exit_tsfn) {
        if (wd->deferred != nullptr) {
            napi_release_threadsafe_function(wd->session->on_exit_tsfn, napi_tsfn_abort);
            wd->session->on_exit_tsfn = nullptr;
        } else {
            auto *payload = new ExitPayload();
            payload->exit_code = wd->cancelled ? 0 : 1;
            payload->error_message = wd->cancelled ? "" : wd->error_message;
            if (napi_call_threadsafe_function(wd->session->on_exit_tsfn, payload, napi_tsfn_nonblocking) != napi_ok) {
                delete payload;
            }
            napi_release_threadsafe_function(wd->session->on_exit_tsfn, napi_tsfn_release);
            wd->session->on_exit_tsfn = nullptr;
        }
    }

    if (wd->deferred != nullptr) {
        napi_resolve_deferred(env, wd->deferred, make_bool(env, ok));
    }

    napi_delete_async_work(env, wd->work);
    delete wd;
}

bool schedule_launch_async_work(
    napi_env env,
    std::unique_ptr<LaunchSession> session,
    napi_value on_exit_val,
    napi_deferred deferred)
{
    uint64_t next_gen = 0;
    {
        std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
        if (g_launch_pending.load(std::memory_order_acquire)) {
            OHOS_LOGW("launchGame rejected: another game launch is already pending");
            return false;
        }
        if (g_game_running.load(std::memory_order_acquire) &&
            g_stop_generation < g_launch_generation) {
            OHOS_LOGW("launchGame rejected: a game session is already running");
            return false;
        }
        next_gen = ++g_launch_generation;
        g_launch_pending.store(true, std::memory_order_release);
    }

    session->launch_gen = next_gen;

    /* Ensure SDL3 surface callbacks are registered synchronously on the UI
     * thread before GamePage.build() mounts XComponent, preventing any race
     * between OnSurfaceCreated and launch_execute_cb(). */
    ohos_platform_set_destroy_hook(on_surface_destroyed_bridge_hook);
    (void)ohos_platform_ensure_surface_callbacks();

    /* Optional onExit callback */
    if (on_exit_val) {
        napi_valuetype cb_type = napi_undefined;
        if (napi_typeof(env, on_exit_val, &cb_type) == napi_ok && cb_type == napi_function) {
            napi_value res_name = make_string(env, "AliceHubOnExit");
            napi_status st = napi_create_threadsafe_function(
                env, on_exit_val, nullptr, res_name,
                0, 1, nullptr, nullptr, nullptr,
                call_js_on_exit, &session->on_exit_tsfn);
            if (st != napi_ok) {
                session->on_exit_tsfn = nullptr;
            }
        }
    }

    auto *wd = new LaunchWorkData();
    wd->launch_gen = next_gen;
    wd->session = std::move(session);
    wd->deferred = deferred;

    napi_value work_name = make_string(env, deferred ? "AliceHubLaunchGameAsync" : "AliceHubLaunchGame");
    if (napi_create_async_work(env, nullptr, work_name,
                               launch_execute_cb, launch_complete_cb,
                               wd, &wd->work) != napi_ok ||
        napi_queue_async_work(env, wd->work) != napi_ok) {
        {
            std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
            g_launch_pending.store(false, std::memory_order_release);
        }
        g_exit_wait_cv.notify_all();
        if (wd->session && wd->session->on_exit_tsfn) {
            napi_release_threadsafe_function(wd->session->on_exit_tsfn, napi_tsfn_abort);
            wd->session->on_exit_tsfn = nullptr;
        }
        if (wd->work)
            napi_delete_async_work(env, wd->work);
        delete wd;
        OHOS_LOGE("launchGame: failed to queue napi_async_work");
        return false;
    }

    return true;
}

napi_value NapiLaunchGame(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::unique_ptr<LaunchSession> session;
    if (argc < 1 || !parse_launch_session_config(env, argv[0], &session))
        return make_bool(env, false);

    /* Never block the ArkTS UI thread: wait/setup and detached thread creation
     * run asynchronously on the libuv worker pool via napi_create_async_work,
     * while preserving the boolean return contract expected by GamePage.ets. */
    bool queued = schedule_launch_async_work(
        env, std::move(session), (argc >= 2 ? argv[1] : nullptr), nullptr);
    return make_bool(env, queued);
}

napi_value NapiLaunchGameAsync(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);

    std::unique_ptr<LaunchSession> session;
    if (argc < 1 || !parse_launch_session_config(env, argv[0], &session)) {
        napi_resolve_deferred(env, deferred, make_bool(env, false));
        return promise;
    }

    if (!schedule_launch_async_work(
            env, std::move(session), (argc >= 2 ? argv[1] : nullptr), deferred)) {
        napi_resolve_deferred(env, deferred, make_bool(env, false));
    }
    return promise;
}

napi_value NapiStopGame(napi_env env, napi_callback_info /*info*/)
{
    bool should_dispatch_quit = false;
    {
        std::lock_guard<std::mutex> wlock(g_exit_wait_mutex);
        g_stop_generation = g_launch_generation;
        g_stop_requested.store(true, std::memory_order_release);
        if (g_active_session_gen > 0 &&
            g_active_session_gen == g_launch_generation &&
            g_quit_dispatched_gen < g_active_session_gen) {
            g_quit_dispatched_gen = g_active_session_gen;
            should_dispatch_quit = true;
        }
    }
    g_exit_wait_cv.notify_all();

    /* Idempotent per session: a duplicate stopGame() during teardown must not
     * call SDL_PushEvent() concurrently with SDL_Quit() or poison next launch. */
    bool quit_pushed_by_engine = false;
    if (should_dispatch_quit) {
        auto session = acquire_active_session();
        if (session) {
            std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
            if (session->active.load(std::memory_order_acquire)) {
                EngineKind kind = session->kind;
                void_fn quit_game_fn = session->modifier_quit_game;
                void_fn clear_vinputs_fn = session->clear_virtual_inputs;
                set_str_void_fn apply_action_fn = session->modifier_apply_action;
                if (kind == EngineKind::XSystem4 && quit_game_fn) {
                    /* Always record the atomic engine quit request even before SDL
                     * video init (e.g. during AIN load); input_request_force_quit()
                     * guards SDL_PushEvent() with gfx_is_sdl_video_active() internally. */
                    quit_game_fn();
                    quit_pushed_by_engine = true;
                } else if (kind == EngineKind::XSystem35 && apply_action_fn) {
                    if (clear_vinputs_fn)
                        clear_vinputs_fn();
                    apply_action_fn("sys35_quit_game");
                } else if (kind == EngineKind::System3 && apply_action_fn) {
                    apply_action_fn("sys3_quit_game");
                }
            }
        }
    }
    ohos_platform_request_stop();
    if (should_dispatch_quit && !quit_pushed_by_engine &&
        g_game_running.load(std::memory_order_acquire)) {
        push_sdl_quit_event();
    }
    return make_undefined(env);
}

napi_value NapiRestartGame(napi_env env, napi_callback_info /*info*/)
{
    auto session = acquire_active_session();
    if (!session)
        return make_bool(env, false);
    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire))
        return make_bool(env, false);
    if (session->kind == EngineKind::XSystem4 && session->modifier_restart_game) {
        if (session->clear_virtual_inputs)
            session->clear_virtual_inputs();
        session->modifier_restart_game();
        return make_bool(env, true);
    }
    if (session->kind == EngineKind::XSystem35 && session->modifier_apply_action) {
        if (session->clear_virtual_inputs)
            session->clear_virtual_inputs();
        session->modifier_apply_action("sys35_restart_game");
        return make_bool(env, true);
    }
    return make_bool(env, false);
}

napi_value NapiIsGameRunning(napi_env env, napi_callback_info /*info*/)
{
    return make_bool(
        env,
        g_game_running.load(std::memory_order_acquire) ||
        g_launch_pending.load(std::memory_order_acquire));
}

napi_value NapiNotifyBackground(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    bool in_bg = false;
    if (argc >= 1 && argv[0])
        napi_get_value_bool(env, argv[0], &in_bg);

    if (!g_game_running.load(std::memory_order_acquire) ||
        g_stop_requested.load(std::memory_order_acquire)) {
        return make_undefined(env);
    }

    /* Never invoke VM-heap or renderer teardown hooks directly on the ArkTS UI
     * thread while game_thread_main() owns the engine. For xsystem4, update only
     * its lock-free atomic swap guard immediately, and dispatch all lifecycle
     * work (save flush, SDL_RenderFlush, audio pause/resume) onto the engine
     * thread via SDL's thread-safe event queue. */
    EngineKind kind = EngineKind::None;
    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            kind = session->kind;
            if (kind == EngineKind::XSystem4 && session->notify_background) {
                session->notify_background(in_bg);
            }
        }
    }
    if (kind != EngineKind::None) {
        push_sdl2_lifecycle_event(in_bg);
        if (!in_bg && ensure_sdl3_push_symbol() && g_sdl_syms.sdl3_notify_audio_fg) {
            g_sdl_syms.sdl3_notify_audio_fg();
        }
    }

    return make_undefined(env);
}

/* ------------------------------------------------------------------------- */
/* 2. Archive extraction (async Promise + progress TSFN + cancellation)      */
/* ------------------------------------------------------------------------- */

void unregister_active_extract(ExtractWorkData *wd)
{
    std::lock_guard<std::mutex> lock(g_extract_mutex);
    for (auto it = g_active_extracts.begin(); it != g_active_extracts.end(); ++it) {
        if (*it == wd) {
            g_active_extracts.erase(it);
            break;
        }
    }
}

void call_js_extract_progress(napi_env env, napi_value js_cb, void * /*context*/, void *data)
{
    auto *p = static_cast<ExtractProgressPayload *>(data);
    if (!p)
        return;
    if (env && js_cb) {
        napi_handle_scope scope = nullptr;
        if (napi_open_handle_scope(env, &scope) == napi_ok && scope) {
            napi_value argv[3] = { nullptr, nullptr, nullptr };
            napi_create_int32(env, p->files_done, &argv[0]);
            napi_create_int64(env, p->bytes_done, &argv[1]);
            napi_create_string_utf8(env, p->current_entry.c_str(), p->current_entry.size(), &argv[2]);
            napi_value undefined = nullptr;
            napi_get_undefined(env, &undefined);
            napi_value result = nullptr;
            if (napi_call_function(env, undefined, js_cb, 3, argv, &result) != napi_ok) {
                clear_pending_napi_exception(env);
            }
            napi_close_handle_scope(env, scope);
        }
    }
    delete p;
}

int extract_progress_trampoline(int files_done, int64_t bytes_done,
                                const char *current_entry, void *userdata)
{
    auto *wd = static_cast<ExtractWorkData *>(userdata);
    if (wd && __atomic_load_n(&wd->cancel_flag, __ATOMIC_ACQUIRE) != 0)
        return 0;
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

    if (wd->use_fd) {
        wd->files_extracted = archive_ohos_extract_fd(
            wd->archive_fd,
            wd->dest_dir.c_str(),
            wd->progress_tsfn ? extract_progress_trampoline : nullptr,
            wd,
            &wd->cancel_flag,
            err_buf,
            sizeof(err_buf));
        if (wd->archive_fd >= 0) {
            close(wd->archive_fd);
            wd->archive_fd = -1;
        }
    } else {
        wd->files_extracted = ohos_extract_archive(
            wd->archive_path.c_str(),
            wd->dest_dir.c_str(),
            wd->progress_tsfn ? extract_progress_trampoline : nullptr,
            wd,
            &wd->cancel_flag,
            err_buf,
            sizeof(err_buf));
    }

    if (wd->files_extracted < 0) {
        wd->error_message = err_buf[0] ? err_buf : "Archive extraction failed";
    }
}

void extract_complete_cb(napi_env env, napi_status status, void *data)
{
    auto *wd = static_cast<ExtractWorkData *>(data);
    unregister_active_extract(wd);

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

void resolve_extract_error(napi_env env, napi_deferred deferred, const std::string &error_msg)
{
    napi_value result_obj = nullptr;
    napi_create_object(env, &result_obj);
    napi_set_named_property(env, result_obj, "ok", make_bool(env, false));
    napi_set_named_property(env, result_obj, "filesExtracted", make_int32(env, 0));
    napi_set_named_property(env, result_obj, "error", make_string(env, error_msg));
    napi_resolve_deferred(env, deferred, result_obj);
}

void queue_extract_work(
    napi_env env,
    napi_deferred deferred,
    ExtractWorkData *wd,
    napi_value progress_cb_val,
    const char *work_label)
{
    if (progress_cb_val) {
        napi_valuetype cb_type = napi_undefined;
        if (napi_typeof(env, progress_cb_val, &cb_type) == napi_ok && cb_type == napi_function) {
            napi_value res_name = make_string(env, "AliceHubExtractProgress");
            if (napi_create_threadsafe_function(
                    env, progress_cb_val, nullptr, res_name,
                    0, 1, nullptr, nullptr, nullptr,
                    call_js_extract_progress, &wd->progress_tsfn) != napi_ok) {
                wd->progress_tsfn = nullptr;
            }
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_extract_mutex);
        g_active_extracts.push_back(wd);
    }

    napi_value work_name = make_string(env, work_label);
    if (napi_create_async_work(env, nullptr, work_name,
                               extract_execute_cb, extract_complete_cb,
                               wd, &wd->work) != napi_ok ||
        napi_queue_async_work(env, wd->work) != napi_ok) {
        unregister_active_extract(wd);
        if (wd->progress_tsfn)
            napi_release_threadsafe_function(wd->progress_tsfn, napi_tsfn_abort);
        if (wd->work)
            napi_delete_async_work(env, wd->work);
        resolve_extract_error(env, deferred, "Failed to queue archive extraction");
        delete wd;
    }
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
        resolve_extract_error(env, deferred, "Invalid extractArchive arguments");
        return promise;
    }

    auto *wd = new ExtractWorkData();
    wd->archive_path = std::move(archive_path);
    wd->use_fd = false;
    wd->dest_dir = std::move(dest_dir);
    wd->deferred = deferred;

    queue_extract_work(env, deferred, wd, (argc >= 3 ? argv[2] : nullptr), "AliceHubExtractArchive");
    return promise;
}

napi_value NapiExtractArchiveFd(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);

    int32_t src_fd = -1;
    std::string dest_dir;
    if (argc < 2 || !argv[0] || !argv[1] ||
        napi_get_value_int32(env, argv[0], &src_fd) != napi_ok ||
        src_fd < 0 ||
        !get_napi_string(env, argv[1], &dest_dir) ||
        dest_dir.empty()) {
        resolve_extract_error(env, deferred, "Invalid extractArchiveFd arguments");
        return promise;
    }

    /* Duplicate fd synchronously on the JS thread so caller closing its fs.File
     * cannot invalidate or recycle the fd while async extraction runs. */
    int dup_fd = dup(src_fd);
    if (dup_fd < 0) {
        resolve_extract_error(
            env, deferred, std::string("Failed to duplicate archive fd: ") + strerror(errno));
        return promise;
    }
    int fd_flags = fcntl(dup_fd, F_GETFD);
    if (fd_flags >= 0)
        (void)fcntl(dup_fd, F_SETFD, fd_flags | FD_CLOEXEC);

    auto *wd = new ExtractWorkData();
    wd->archive_fd = dup_fd;
    wd->use_fd = true;
    wd->dest_dir = std::move(dest_dir);
    wd->deferred = deferred;

    queue_extract_work(env, deferred, wd, (argc >= 3 ? argv[2] : nullptr), "AliceHubExtractArchiveFd");
    return promise;
}

napi_value NapiCancelArchiveExtraction(napi_env env, napi_callback_info /*info*/)
{
    std::lock_guard<std::mutex> lock(g_extract_mutex);
    for (ExtractWorkData *wd : g_active_extracts) {
        __atomic_store_n(&wd->cancel_flag, 1, __ATOMIC_RELEASE);
    }
    return make_undefined(env);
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

    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.speed_set = true;
        g_cached.game_speed = pct;
        if (!g_stop_requested.load(std::memory_order_acquire) &&
            g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_game_speed)
            session->set_game_speed(pct);
    }

    return make_undefined(env);
}

napi_value NapiGetGameSpeed(napi_env env, napi_callback_info /*info*/)
{
    std::shared_ptr<EngineSession> session;
    int cached_val = 100;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
        cached_val = g_cached.game_speed;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->get_game_speed)
            return make_int32(env, session->get_game_speed());
    }
    return make_int32(env, cached_val);
}

napi_value NapiSetCtrlSkip(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    bool enabled = false;
    if (argc >= 1 && argv[0])
        napi_get_value_bool(env, argv[0], &enabled);

    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.ctrl_skip_set = true;
        g_cached.ctrl_skip = enabled;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_ctrl_skip)
            session->set_ctrl_skip(enabled);
    }

    return make_undefined(env);
}

napi_value NapiGetCtrlSkip(napi_env env, napi_callback_info /*info*/)
{
    std::shared_ptr<EngineSession> session;
    bool cached_val = false;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
        cached_val = g_cached.ctrl_skip;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->get_ctrl_skip)
            return make_bool(env, session->get_ctrl_skip());
    }
    return make_bool(env, cached_val);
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

    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.mixer_set = true;
        g_cached.mixer_master = master;
        g_cached.mixer_bgm = bgm;
        g_cached.mixer_se = se;
        g_cached.mixer_voice = voice;
        g_cached.mixer_mute_mask = mute_mask;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_audio_mixer)
            session->set_audio_mixer(master, bgm, se, voice, mute_mask);
    }

    return make_undefined(env);
}

napi_value NapiGetAudioMixerJson(napi_env env, napi_callback_info /*info*/)
{
    std::shared_ptr<EngineSession> session;
    CachedRuntimeOptions opt;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
        opt = g_cached;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->get_audio_mixer_json) {
            char *raw = session->get_audio_mixer_json();
            if (raw) {
                std::string s(raw);
                std::free(raw);
                return make_string(env, s);
            }
        }
    }
    char buf[256];
    snprintf(buf, sizeof(buf),
             "{\"supported\":false,\"hasVoice\":false,\"master\":%d,\"bgm\":%d,\"se\":%d,\"voice\":%d,\"muteMask\":%u}",
             opt.mixer_master, opt.mixer_bgm, opt.mixer_se, opt.mixer_voice, opt.mixer_mute_mask);
    return make_string(env, buf);
}

/* ------------------------------------------------------------------------- */
/* 5. Screenshot & Async Blocking-Bridge Helpers                             */
/* ------------------------------------------------------------------------- */

bool perform_save_screenshot(const std::string &out_path)
{
    if (out_path.empty())
        return false;
    mkdir_parent_for_file(out_path);

    auto session = acquire_active_session();
    if (!session)
        return false;

    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire))
        return false;

    if (session->save_screenshot_json) {
        char *raw = session->save_screenshot_json(out_path.c_str());
        if (!raw)
            return false;
        std::string resp(raw);
        std::free(raw);
        return json_extract_bool(resp, "ok", false);
    }
    if (session->save_screenshot_bool) {
        return session->save_screenshot_bool(out_path.c_str());
    }
    return false;
}

bool perform_quick_save_slot(int32_t slot, const std::string &thumb_path)
{
    auto session = acquire_active_session();
    if (!session)
        return false;

    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire) || !session->quicksave_save)
        return false;

    char *raw = session->quicksave_save(slot);
    if (!raw)
        return false;

    std::string resp(raw);
    std::free(raw);

    bool ok = json_extract_bool(resp, "ok", false);
    if (ok && !thumb_path.empty()) {
        std::string generated_thumb;
        if (json_extract_string(resp, "thumbnailPath", &generated_thumb) && !generated_thumb.empty()) {
            copy_file_bytes(generated_thumb, thumb_path);
        } else if (session->save_screenshot_json) {
            mkdir_parent_for_file(thumb_path);
            char *shot_raw = session->save_screenshot_json(thumb_path.c_str());
            if (shot_raw)
                std::free(shot_raw);
        }
    }
    return ok;
}

bool perform_quick_load_slot(int32_t slot)
{
    auto session = acquire_active_session();
    if (!session)
        return false;

    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire) || !session->quicksave_load)
        return false;

    char *raw = session->quicksave_load(slot);
    if (!raw)
        return false;
    std::string resp(raw);
    std::free(raw);
    return json_extract_bool(resp, "ok", false);
}

void async_bool_execute_cb(napi_env /*env*/, void *data)
{
    auto *wd = static_cast<AsyncBoolWorkData *>(data);
    switch (wd->op) {
    case AsyncBoolWorkData::Op::SaveScreenshot:
        wd->result = perform_save_screenshot(wd->path);
        break;
    case AsyncBoolWorkData::Op::QuickSaveSlot:
        wd->result = perform_quick_save_slot(wd->slot, wd->path);
        break;
    case AsyncBoolWorkData::Op::QuickLoadSlot:
        wd->result = perform_quick_load_slot(wd->slot);
        break;
    }
}

void async_bool_complete_cb(napi_env env, napi_status status, void *data)
{
    auto *wd = static_cast<AsyncBoolWorkData *>(data);
    bool ok = (status == napi_ok && wd->result);
    napi_resolve_deferred(env, wd->deferred, make_bool(env, ok));
    napi_delete_async_work(env, wd->work);
    delete wd;
}

napi_value queue_async_bool_work(napi_env env, const char *work_label,
                                 std::unique_ptr<AsyncBoolWorkData> wd)
{
    napi_deferred deferred = nullptr;
    napi_value promise = nullptr;
    napi_create_promise(env, &deferred, &promise);
    wd->deferred = deferred;

    napi_value work_name = make_string(env, work_label);
    AsyncBoolWorkData *raw = wd.get();
    if (napi_create_async_work(env, nullptr, work_name,
                               async_bool_execute_cb, async_bool_complete_cb,
                               raw, &raw->work) != napi_ok ||
        napi_queue_async_work(env, raw->work) != napi_ok) {
        if (raw->work)
            napi_delete_async_work(env, raw->work);
        napi_resolve_deferred(env, deferred, make_bool(env, false));
        return promise;
    }
    wd.release();
    return promise;
}

napi_value NapiSaveScreenshot(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string out_path;
    if (argc < 1 || !argv[0] || !get_napi_string(env, argv[0], &out_path) || out_path.empty())
        return make_bool(env, false);

    return make_bool(env, perform_save_screenshot(out_path));
}

napi_value NapiSaveScreenshotAsync(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    std::string out_path;
    if (argc < 1 || !argv[0] || !get_napi_string(env, argv[0], &out_path) || out_path.empty()) {
        napi_deferred deferred = nullptr;
        napi_value promise = nullptr;
        napi_create_promise(env, &deferred, &promise);
        napi_resolve_deferred(env, deferred, make_bool(env, false));
        return promise;
    }

    auto wd = std::make_unique<AsyncBoolWorkData>();
    wd->op = AsyncBoolWorkData::Op::SaveScreenshot;
    wd->path = std::move(out_path);
    return queue_async_bool_work(env, "AliceHubSaveScreenshot", std::move(wd));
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

    std::shared_ptr<EngineSession> session;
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
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            if (session->xsys4_set_ui_scale) {
                int sb = has_sb
                    ? sb_pct
                    : (cached_has_sb ? cached_sb
                                     : (session->xsys4_get_scrollbar_scale ? session->xsys4_get_scrollbar_scale() : 100));
                session->xsys4_set_ui_scale(pct, sb);
            } else if (session->xsys35_set_font_scale) {
                session->xsys35_set_font_scale(pct);
            }
        }
    }

    return make_undefined(env);
}

napi_value NapiGetFontScale(napi_env env, napi_callback_info /*info*/)
{
    std::shared_ptr<EngineSession> session;
    int cached_val = 100;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
        cached_val = g_cached.font_scale;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->get_font_scale)
            return make_int32(env, session->get_font_scale());
    }
    return make_int32(env, cached_val);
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

    /* Never call setenv() from the ArkTS UI thread while engine threads may read
     * process environment; store in g_cached for game_thread_main() startup and
     * invoke thread-safe engine setters for live hot-switch. */
    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.upscaler_set = true;
        g_cached.upscaler_mode = mode;
        g_cached.upscaler_strength = strength;
        g_cached.upscaler_vibrance = vibrance;
        g_cached.upscaler_gamma = gamma_pct;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }

    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            if (session->kind == EngineKind::XSystem4 && session->xsys4_set_upscaler_json) {
                char buf[256];
                snprintf(buf, sizeof(buf),
                         "{\"mode\":\"%s\",\"strength\":%d,\"vibrance\":%d,\"gamma\":%d}",
                         json_escape(mode).c_str(), strength, vibrance, gamma_pct);
                return make_bool(env, session->xsys4_set_upscaler_json(buf));
            }
            if (session->kind == EngineKind::XSystem35 && session->xsys35_set_upscaler_config) {
                apply_upscaler_to_engine(*session, mode, strength, vibrance, gamma_pct, true);
                return make_bool(env, true);
            }
            if (session->kind == EngineKind::System3 &&
                (session->s3_set_upscaler_config || session->reload_upscaler)) {
                apply_upscaler_to_engine(*session, mode, strength, vibrance, gamma_pct, true);
                return make_bool(env, true);
            }
        }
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

    return make_bool(env, perform_quick_save_slot(slot, thumb_path));
}

napi_value NapiQuickSaveSlotAsync(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    std::string thumb_path;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &thumb_path);

    auto wd = std::make_unique<AsyncBoolWorkData>();
    wd->op = AsyncBoolWorkData::Op::QuickSaveSlot;
    wd->slot = slot;
    wd->path = std::move(thumb_path);
    return queue_async_bool_work(env, "AliceHubQuickSaveSlot", std::move(wd));
}

napi_value NapiQuickLoadSlot(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);

    return make_bool(env, perform_quick_load_slot(slot));
}

napi_value NapiQuickLoadSlotAsync(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);

    auto wd = std::make_unique<AsyncBoolWorkData>();
    wd->op = AsyncBoolWorkData::Op::QuickLoadSlot;
    wd->slot = slot;
    return queue_async_bool_work(env, "AliceHubQuickLoadSlot", std::move(wd));
}

napi_value NapiQuickDeleteSlot(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t slot = 1;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &slot);

    auto session = acquire_active_session();
    if (!session)
        return make_bool(env, false);

    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire) || !session->quicksave_delete)
        return make_bool(env, false);

    char *raw = session->quicksave_delete(slot);
    if (!raw)
        return make_bool(env, false);
    std::string resp(raw);
    std::free(raw);
    return make_bool(env, json_extract_bool(resp, "ok", false));
}

napi_value NapiQuickListSlotsJson(napi_env env, napi_callback_info /*info*/)
{
    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->quicksave_list_json) {
            char *raw = session->quicksave_list_json();
            if (raw) {
                std::string s(raw);
                std::free(raw);
                return make_string(env, s);
            }
        }
    }
    return make_string(env, "{\"supported\":false,\"maxSlots\":10,\"slots\":[]}");
}

/* ------------------------------------------------------------------------- */
/* 8. Live game modifier (System 4 / System 3.5 / System 3)                  */
/* ------------------------------------------------------------------------- */

napi_value NapiGetModifierStateJson(napi_env env, napi_callback_info /*info*/)
{
    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->modifier_live_state_json) {
            char *raw = session->modifier_live_state_json();
            if (raw) {
                std::string s(raw);
                std::free(raw);
                return make_string(env, s);
            }
        }
    }
    return make_string(env, "{\"inGame\":false}");
}

napi_value NapiGetModifierLocksJson(napi_env env, napi_callback_info /*info*/)
{
    std::string game_id;
    int mask = 0;

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            EngineKind kind = session->kind;
            if ((kind == EngineKind::XSystem4 || kind == EngineKind::System3) && session->modifier_get_game_locks) {
                const char *gid = session->modifier_current_game ? session->modifier_current_game() : "";
                game_id = gid ? gid : "";
                if (!game_id.empty())
                    mask = session->modifier_get_game_locks(game_id.c_str());
            } else if (kind == EngineKind::XSystem35 && session->xsys35_modifier_get_locks) {
                const char *gid = session->modifier_current_game ? session->modifier_current_game() : nullptr;
                game_id = (gid && gid[0]) ? gid : "escalayer";
                mask = session->xsys35_modifier_get_locks();
            }
        }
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

    auto session = acquire_active_session();
    if (!session)
        return make_bool(env, false);

    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire))
        return make_bool(env, false);

    EngineKind kind = session->kind;

    int mask = 0;
    bool has_mask = json_extract_int(locks_json, "mask", &mask);
    if (!has_mask)
        has_mask = json_extract_int(locks_json, "lockMask", &mask);
    if (!has_mask)
        has_mask = json_extract_int(locks_json, "locks", &mask);

    std::string game_id;
    if (!json_extract_string(locks_json, "gameId", &game_id))
        json_extract_string(locks_json, "game", &game_id);
    if (game_id.empty() && session->modifier_current_game) {
        const char *gid = session->modifier_current_game();
        if (gid)
            game_id = gid;
    }

    /* Fallback: support {"<gameId>": <mask>} map format */
    if (!has_mask && !game_id.empty()) {
        has_mask = json_extract_int(locks_json, game_id.c_str(), &mask);
    }

    if (!has_mask)
        return make_bool(env, false);

    if ((kind == EngineKind::XSystem4 || kind == EngineKind::System3) && session->modifier_set_game_locks) {
        if (game_id.empty())
            return make_bool(env, false);
        session->modifier_set_game_locks(game_id.c_str(), mask);
        return make_bool(env, true);
    }
    if (kind == EngineKind::XSystem35 && session->xsys35_modifier_set_locks) {
        session->xsys35_modifier_set_locks(mask);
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

    auto session = acquire_active_session();
    if (!session)
        return make_string(env, "{\"ok\":false}");

    std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
    if (!session->active.load(std::memory_order_acquire) || !session->modifier_apply_action)
        return make_string(env, "{\"ok\":false}");

    session->modifier_apply_action(action_json.c_str());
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

    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.gamepad_cfg_set = true;
        g_cached.gamepad_cfg_json = cfg;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_gamepad_config_json)
            session->set_gamepad_config_json(cfg.c_str());
    }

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

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_virtual_stick)
            session->set_virtual_stick(stick_id, static_cast<float>(x), static_cast<float>(y));
    }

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

    EngineKind fallback_kind = EngineKind::None;
    bool dispatched = false;
    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            fallback_kind = session->kind;
            if (session->set_virtual_dpad) {
                /* Engine signature is (stick_mode, left, right, up, down) */
                session->set_virtual_dpad(kStickModeArrows, left, right, up, down);
                dispatched = true;
            }
        }
    }
    if (!dispatched && fallback_kind == EngineKind::System3) {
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

    if (button_id < 0 || button_id >= 32)
        return make_undefined(env);

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_virtual_button) {
            int joy_code = button_id;
            if (session->kind == EngineKind::XSystem35) {
                /* In xsystem35, ACTION_JOYPAD_BTN bits 0..3 are D-pad UP/DOWN/LEFT/RIGHT;
                 * map virtual face/menu buttons to SYS35KEY_RET (bit 4), SYS35KEY_SPC (bit 5),
                 * SYS35KEY_ESC (bit 6), and SYS35KEY_TAB (bit 7). */
                switch (button_id) {
                case 0: joy_code = 4; break; /* VBTN_A -> SYS35KEY_RET */
                case 1: joy_code = 5; break; /* VBTN_B -> SYS35KEY_SPC */
                case 2: joy_code = 6; break; /* VBTN_MENU -> SYS35KEY_ESC */
                case 6: joy_code = 6; break; /* VirtualGamepadOverlay VBTN_MENU -> SYS35KEY_ESC */
                case 3: joy_code = 7; break; /* VBTN_TAB -> SYS35KEY_TAB */
                default:
                    if (button_id < 4 || button_id > 7)
                        return make_undefined(env);
                    break;
                }
            }
            /* Route as Joypad button action so we never duplicate synthetic key/mouse events
             * pushed alongside virtual buttons by VirtualGamepadOverlay.ets */
            session->set_virtual_button(button_id, kInputActionJoypadBtn, joy_code, 0, false, pressed);
        }
    }

    return make_undefined(env);
}

napi_value NapiClearVirtualInputs(napi_env env, napi_callback_info /*info*/)
{
    EngineKind kind = EngineKind::None;
    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            kind = session->kind;
            if (session->clear_virtual_inputs)
                session->clear_virtual_inputs();
        }
    }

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

    if (button <= 0)
        return make_undefined(env);

    /* Route virtual mouse buttons through xsystem4/xsystem35's virtual button
     * API when available so clicking at the active virtual/touch cursor never
     * snaps pointer coordinates to (0, 0). */
    int vpad_slot = -1;
    int vk_btn = 0;
    switch (button) {
    case 1: /* SDL_BUTTON_LEFT */
        vpad_slot = kVpadSlotMouseLeft;
        vk_btn = kVkMouseLeft;
        break;
    case 2: /* SDL_BUTTON_MIDDLE */
        vpad_slot = kVpadSlotMouseMiddle;
        vk_btn = kVkMouseMiddle;
        break;
    case 3: /* SDL_BUTTON_RIGHT */
        vpad_slot = kVpadSlotMouseRight;
        vk_btn = kVkMouseRight;
        break;
    default:
        break;
    }

    if (vpad_slot >= 0 && vk_btn != 0) {
        auto session = acquire_active_session();
        if (session) {
            std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
            if (session->active.load(std::memory_order_acquire) && session->set_virtual_button) {
                session->set_virtual_button(vpad_slot, kInputActionMouseBtn, vk_btn, 0, false, pressed);
                return make_undefined(env);
            }
        }
    }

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

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_ai_callback) {
            session->set_ai_callback(new_tsfn ? ohos_ai_native_trampoline : nullptr);
        }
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

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->submit_ai_translation)
            session->submit_ai_translation(source_text.c_str(), translated_text.c_str());
    }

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

    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.ai_enabled_set = true;
        g_cached.ai_enabled = enabled;
        g_cached.ai_prefetch = prefetch;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_ai_enabled)
            session->set_ai_enabled(enabled, prefetch);
    }

    return make_undefined(env);
}

/* ------------------------------------------------------------------------- */
/* 10b. System 4 HTTPDownloader async bridge                                 */
/* ------------------------------------------------------------------------- */

napi_value NapiSetHttpBackend(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    napi_threadsafe_function new_req_tsfn = nullptr;
    napi_threadsafe_function new_cancel_tsfn = nullptr;

    if (argc >= 1 && argv[0]) {
        napi_valuetype t = napi_undefined;
        if (napi_typeof(env, argv[0], &t) == napi_ok && t == napi_function) {
            napi_value res_name = make_string(env, "AliceHubHttpRequest");
            if (napi_create_threadsafe_function(
                    env, argv[0], nullptr, res_name,
                    0, 1, nullptr, nullptr, nullptr,
                    call_js_http_request, &new_req_tsfn) != napi_ok) {
                new_req_tsfn = nullptr;
            }
        }
    }
    if (argc >= 2 && argv[1]) {
        napi_valuetype t = napi_undefined;
        if (napi_typeof(env, argv[1], &t) == napi_ok && t == napi_function) {
            napi_value res_name = make_string(env, "AliceHubHttpCancel");
            if (napi_create_threadsafe_function(
                    env, argv[1], nullptr, res_name,
                    0, 1, nullptr, nullptr, nullptr,
                    call_js_http_cancel, &new_cancel_tsfn) != napi_ok) {
                new_cancel_tsfn = nullptr;
            }
        }
    }

    napi_threadsafe_function old_req_tsfn = nullptr;
    napi_threadsafe_function old_cancel_tsfn = nullptr;
    {
        std::lock_guard<std::mutex> http_lock(g_http_tsfn_mutex);
        old_req_tsfn = g_http_req_tsfn;
        old_cancel_tsfn = g_http_cancel_tsfn;
        g_http_req_tsfn = new_req_tsfn;
        g_http_cancel_tsfn = new_cancel_tsfn;
    }

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->set_http_backend) {
            session->set_http_backend(
                new_req_tsfn ? ohos_http_start_trampoline : nullptr,
                new_req_tsfn ? ohos_http_cancel_trampoline : nullptr);
        }
    }

    if (old_req_tsfn) {
        napi_release_threadsafe_function(old_req_tsfn, napi_tsfn_release);
    }
    if (old_cancel_tsfn) {
        napi_release_threadsafe_function(old_cancel_tsfn, napi_tsfn_release);
    }

    return make_undefined(env);
}

napi_value NapiSubmitHttpResponse(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    if (argc < 2 || !argv[0] || !argv[1])
        return make_undefined(env);

    uint32_t req_id = 0;
    bool ok = false;
    if (napi_get_value_uint32(env, argv[0], &req_id) != napi_ok ||
        napi_get_value_bool(env, argv[1], &ok) != napi_ok) {
        return make_undefined(env);
    }

    const uint8_t *bytes_ptr = nullptr;
    size_t bytes_len = 0;
    if (ok && argc >= 3 && argv[2]) {
        bool is_ab = false;
        bool is_ta = false;
        if (napi_is_arraybuffer(env, argv[2], &is_ab) == napi_ok && is_ab) {
            void *raw = nullptr;
            if (napi_get_arraybuffer_info(env, argv[2], &raw, &bytes_len) == napi_ok) {
                bytes_ptr = static_cast<const uint8_t *>(raw);
            }
        } else if (napi_is_typedarray(env, argv[2], &is_ta) == napi_ok && is_ta) {
            napi_typedarray_type ta_type = napi_uint8_array;
            size_t ta_len = 0;
            void *raw = nullptr;
            napi_value ab = nullptr;
            size_t byte_offset = 0;
            if (napi_get_typedarray_info(env, argv[2], &ta_type, &ta_len, &raw, &ab, &byte_offset) == napi_ok) {
                bytes_ptr = static_cast<const uint8_t *>(raw);
                bytes_len = ta_len;
            }
        }
    }

    auto session = acquire_active_session();
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire) && session->http_complete) {
            session->http_complete(req_id, ok, bytes_ptr, bytes_len);
        }
    }

    return make_undefined(env);
}

napi_value NapiProbeNativeDirAccess(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value args[1] = { nullptr };
    if (napi_get_cb_info(env, info, &argc, args, nullptr, nullptr) != napi_ok || argc < 1)
        return make_bool(env, false);

    std::string dir_path;
    if (!get_napi_string(env, args[0], &dir_path) || dir_path.empty())
        return make_bool(env, false);

    DIR *dir = opendir(dir_path.c_str());
    if (!dir)
        return make_bool(env, false);
    closedir(dir);

    while (dir_path.size() > 1 && dir_path.back() == '/')
        dir_path.pop_back();

    static std::atomic<uint64_t> s_probe_seq{0};
    const uint64_t seq = s_probe_seq.fetch_add(1, std::memory_order_relaxed);
    const std::string probe_path = dir_path + "/.alicehub_native_probe_" +
                                   std::to_string(static_cast<long>(getpid())) + "_" +
                                   std::to_string(seq) + ".tmp";

    int fd = open(probe_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return make_bool(env, false);

    static constexpr char kMarker[] = "ok";
    const ssize_t written = write(fd, kMarker, sizeof(kMarker) - 1);
    close(fd);

    bool read_ok = false;
    int rd = open(probe_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (rd >= 0) {
        char buf[4] = {};
        const ssize_t n = read(rd, buf, sizeof(kMarker) - 1);
        read_ok = (n == static_cast<ssize_t>(sizeof(kMarker) - 1) &&
                   std::memcmp(buf, kMarker, sizeof(kMarker) - 1) == 0);
        close(rd);
    }
    unlink(probe_path.c_str());

    return make_bool(env, written == static_cast<ssize_t>(sizeof(kMarker) - 1) && read_ok);
}

napi_value NapiSetFontAdjustments(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);

    int32_t letter_sp = 100;
    int32_t line_sp = 100;
    bool overflow_guard = true;
    if (argc >= 1 && argv[0])
        napi_get_value_int32(env, argv[0], &letter_sp);
    if (argc >= 2 && argv[1])
        napi_get_value_int32(env, argv[1], &line_sp);
    if (argc >= 3 && argv[2])
        napi_get_value_bool(env, argv[2], &overflow_guard);

    if (letter_sp < 50) letter_sp = 50;
    if (letter_sp > 200) letter_sp = 200;
    if (line_sp < 50) line_sp = 50;
    if (line_sp > 200) line_sp = 200;

    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        g_cached.letter_spacing_set = true;
        g_cached.letter_spacing = letter_sp;
        g_cached.line_spacing_set = true;
        g_cached.line_spacing = line_sp;
        g_cached.overflow_guard_set = true;
        g_cached.overflow_guard = overflow_guard;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            if (session->set_letter_spacing)
                session->set_letter_spacing(letter_sp);
            if (session->set_line_spacing)
                session->set_line_spacing(line_sp);
            if (session->set_overflow_guard)
                session->set_overflow_guard(overflow_guard);
        }
    }
    return make_undefined(env);
}

napi_value NapiGetFontAdjustmentsJson(napi_env env, napi_callback_info /*info*/)
{
    int letter_sp = 100;
    int line_sp = 100;
    bool overflow_guard = true;
    std::shared_ptr<EngineSession> session;
    {
        std::lock_guard<std::mutex> lock(g_engine_mutex);
        if (g_cached.letter_spacing_set) letter_sp = g_cached.letter_spacing;
        if (g_cached.line_spacing_set) line_sp = g_cached.line_spacing;
        if (g_cached.overflow_guard_set) overflow_guard = g_cached.overflow_guard;
        if (g_engine_session && g_engine_session->active.load(std::memory_order_acquire))
            session = g_engine_session;
    }
    if (session) {
        std::shared_lock<std::shared_mutex> call_lock(session->call_mutex);
        if (session->active.load(std::memory_order_acquire)) {
            if (session->get_letter_spacing)
                letter_sp = session->get_letter_spacing();
            if (session->get_line_spacing)
                line_sp = session->get_line_spacing();
            if (session->get_overflow_guard)
                overflow_guard = session->get_overflow_guard();
        }
    }
    char buf[160];
    snprintf(buf, sizeof(buf),
             "{\"letterSpacing\":%d,\"lineSpacing\":%d,\"overflowGuard\":%s}",
             letter_sp, line_sp, overflow_guard ? "true" : "false");
    return make_string(env, buf);
}

using read_local_save_fn = char *(*)(const char *);
using write_local_save_fn = bool (*)(const char *, const char *);
using read_global_save_fn = char *(*)(const char *, const char *);
using write_global_save_fn = bool (*)(const char *, const char *, const char *);
using export_pc_save_fn = bool (*)(const char *, const char *);

void *get_xsystem4_save_handle()
{
    return open_or_get_engine_library(EngineKind::XSystem4, "libxsystem4.so", nullptr);
}

napi_value NapiReadLocalSaveSummary(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    std::string path;
    if (argc < 1 || !get_napi_string(env, argv[0], &path) || path.empty())
        return make_string(env, "");
    void *h = get_xsystem4_save_handle();
    if (!h)
        return make_string(env, "");
    auto fn = resolve_sym<read_local_save_fn>(h, "modifier_api_read_local_save_summary");
    if (!fn)
        return make_string(env, "");
    char *raw = fn(path.c_str());
    if (!raw)
        return make_string(env, "");
    napi_value res = make_string(env, raw);
    std::free(raw);
    return res;
}

napi_value NapiWriteLocalSaveMod(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    std::string path, mod_json;
    if (argc < 2 || !get_napi_string(env, argv[0], &path) || !get_napi_string(env, argv[1], &mod_json) || path.empty())
        return make_bool(env, false);
    void *h = get_xsystem4_save_handle();
    if (!h)
        return make_bool(env, false);
    auto fn = resolve_sym<write_local_save_fn>(h, "modifier_api_write_local_save_mod");
    if (!fn)
        return make_bool(env, false);
    return make_bool(env, fn(path.c_str(), mod_json.c_str()));
}

napi_value NapiReadGlobalSaveSummary(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    std::string global_path, col_path;
    if (argc < 1 || !get_napi_string(env, argv[0], &global_path) || global_path.empty())
        return make_string(env, "");
    if (argc >= 2 && argv[1])
        get_napi_string(env, argv[1], &col_path);
    void *h = get_xsystem4_save_handle();
    if (!h)
        return make_string(env, "");
    auto fn = resolve_sym<read_global_save_fn>(h, "modifier_api_read_global_save_summary");
    if (!fn)
        return make_string(env, "");
    char *raw = fn(global_path.c_str(), col_path.empty() ? nullptr : col_path.c_str());
    if (!raw)
        return make_string(env, "");
    napi_value res = make_string(env, raw);
    std::free(raw);
    return res;
}

napi_value NapiWriteGlobalSaveMod(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr, nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    std::string global_path, col_path, mod_json;
    if (argc < 3 || !get_napi_string(env, argv[0], &global_path) || !get_napi_string(env, argv[2], &mod_json) || global_path.empty())
        return make_bool(env, false);
    if (argv[1])
        get_napi_string(env, argv[1], &col_path);
    void *h = get_xsystem4_save_handle();
    if (!h)
        return make_bool(env, false);
    auto fn = resolve_sym<write_global_save_fn>(h, "modifier_api_write_global_save_mod");
    if (!fn)
        return make_bool(env, false);
    return make_bool(env, fn(global_path.c_str(), col_path.empty() ? nullptr : col_path.c_str(), mod_json.c_str()));
}

napi_value NapiExportPcSaveFile(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr, nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    std::string src_path, dst_path;
    if (argc < 2 || !get_napi_string(env, argv[0], &src_path) || !get_napi_string(env, argv[1], &dst_path) ||
        src_path.empty() || dst_path.empty())
        return make_bool(env, false);
    void *h = get_xsystem4_save_handle();
    if (!h)
        return make_bool(env, false);
    auto fn = resolve_sym<export_pc_save_fn>(h, "modifier_api_export_pc_save_file");
    if (!fn)
        return make_bool(env, false);
    return make_bool(env, fn(src_path.c_str(), dst_path.c_str()));
}

/* ------------------------------------------------------------------------- */
/* 10. Multi-Protocol Save Sync Transport (SMB2/3, SFTP, FTP/FTPS, NFS)      */
/* ------------------------------------------------------------------------- */

struct OhosSyncSession {
    std::mutex op_mutex;
    AliceSyncSession *sess = nullptr;
    std::atomic<bool> cancelled{false};

    ~OhosSyncSession() {
        if (sess) {
            alice_sync_session_close(sess);
            sess = nullptr;
        }
    }
};

std::mutex g_sync_sessions_mutex;
std::unordered_map<int32_t, std::shared_ptr<OhosSyncSession>> g_sync_sessions;
std::atomic<int32_t> g_next_sync_session_id{1};

bool ohos_sync_cancel_cb(void *ctx)
{
    auto *s = static_cast<OhosSyncSession *>(ctx);
    return s ? s->cancelled.load(std::memory_order_acquire) : false;
}

std::shared_ptr<OhosSyncSession> lookup_sync_session(int32_t id)
{
    std::lock_guard<std::mutex> lock(g_sync_sessions_mutex);
    auto it = g_sync_sessions.find(id);
    if (it == g_sync_sessions.end())
        return nullptr;
    return it->second;
}

void append_json_escaped(std::string &out, const char *s)
{
    out.push_back('"');
    if (s) {
        for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p; ++p) {
            unsigned char c = *p;
            if (c == '"' || c == '\\') {
                out.push_back('\\');
                out.push_back(static_cast<char>(c));
            } else if (c == '\b') {
                out += "\\b";
            } else if (c == '\f') {
                out += "\\f";
            } else if (c == '\n') {
                out += "\\n";
            } else if (c == '\r') {
                out += "\\r";
            } else if (c == '\t') {
                out += "\\t";
            } else if (c < 0x20) {
                char hex[8];
                snprintf(hex, sizeof(hex), "\\u%04x", static_cast<unsigned>(c));
                out += hex;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    out.push_back('"');
}

void set_obj_prop(napi_env env, napi_value obj, const char *key, napi_value val)
{
    napi_set_named_property(env, obj, key, val);
}

AliceSyncEndpoint parse_sync_endpoint_args(napi_env env, size_t argc, napi_value *argv)
{
    AliceSyncEndpoint ep;
    std::memset(&ep, 0, sizeof(ep));
    std::string proto, url, user, pass, remote, domain, key;
    bool tls_insecure = false;
    if (argc >= 1 && argv[0]) get_napi_string(env, argv[0], &proto);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &url);
    if (argc >= 3 && argv[2]) get_napi_string(env, argv[2], &user);
    if (argc >= 4 && argv[3]) get_napi_string(env, argv[3], &pass);
    if (argc >= 5 && argv[4]) get_napi_string(env, argv[4], &remote);
    if (argc >= 6 && argv[5]) get_napi_string(env, argv[5], &domain);
    if (argc >= 7 && argv[6]) get_napi_string(env, argv[6], &key);
    if (argc >= 8 && argv[7]) napi_get_value_bool(env, argv[7], &tls_insecure);

    ep.protocol = alice_sync_protocol_from_name(proto.c_str());
    snprintf(ep.server_url, sizeof(ep.server_url), "%s", url.c_str());
    snprintf(ep.username, sizeof(ep.username), "%s", user.c_str());
    snprintf(ep.password, sizeof(ep.password), "%s", pass.c_str());
    snprintf(ep.remote_path, sizeof(ep.remote_path), "%s", remote.c_str());
    snprintf(ep.smb_domain, sizeof(ep.smb_domain), "%s", domain.c_str());
    snprintf(ep.ssh_private_key, sizeof(ep.ssh_private_key), "%s", key.c_str());
    ep.tls_insecure = tls_insecure;
    ep.timeout_ms = ALICE_SYNC_DEFAULT_TIMEOUT_MS;
    return ep;
}

struct SyncAsyncWork {
    enum class Op { Test, Open, EnsureDir, ListDir, Download, Upload };
    Op op = Op::Test;
    napi_async_work work = nullptr;
    napi_deferred deferred = nullptr;

    AliceSyncEndpoint endpoint{};
    int32_t session_id = 0;
    std::shared_ptr<OhosSyncSession> session;
    std::string rel_path;
    std::string parent_rel;
    std::string expected_meta_tag;
    bool create_only = false;
    std::vector<uint8_t> payload;

    bool ok = false;
    int32_t code = 0;
    bool not_found = false;
    int32_t out_session_id = 0;
    std::string error;
    std::string entries_json;
    std::string out_meta_tag;
    int64_t out_mtime_sec = 0;
    std::vector<uint8_t> out_data;
};

void sync_async_execute(napi_env /*env*/, void *raw)
{
    auto *wd = static_cast<SyncAsyncWork *>(raw);
    char err[ALICE_SYNC_ERR_SIZE] = {0};

    switch (wd->op) {
    case SyncAsyncWork::Op::Test: {
        AliceSyncResult rc = alice_sync_test(&wd->endpoint, nullptr, nullptr, err, sizeof(err));
        wd->code = static_cast<int32_t>(rc);
        wd->ok = (rc == ALICE_SYNC_OK);
        if (!wd->ok)
            wd->error = err[0] ? err : "Connection failed";
        break;
    }
    case SyncAsyncWork::Op::Open: {
        auto holder = std::make_shared<OhosSyncSession>();
        AliceSyncSession *sess = alice_sync_session_open(
            &wd->endpoint, ohos_sync_cancel_cb, holder.get(), err, sizeof(err));
        if (!sess) {
            wd->ok = false;
            wd->code = static_cast<int32_t>(ALICE_SYNC_ERR_IO);
            wd->error = err[0] ? err : "Failed to connect to sync server";
        } else {
            holder->sess = sess;
            int32_t sid = g_next_sync_session_id.fetch_add(1, std::memory_order_relaxed);
            {
                std::lock_guard<std::mutex> lock(g_sync_sessions_mutex);
                g_sync_sessions[sid] = holder;
            }
            wd->ok = true;
            wd->code = static_cast<int32_t>(ALICE_SYNC_OK);
            wd->out_session_id = sid;
        }
        break;
    }
    case SyncAsyncWork::Op::EnsureDir: {
        if (!wd->session) {
            wd->code = static_cast<int32_t>(ALICE_SYNC_ERR_INVALID);
            wd->error = "Sync session closed";
            break;
        }
        std::lock_guard<std::mutex> lock(wd->session->op_mutex);
        AliceSyncResult rc = alice_sync_ensure_dir(
            wd->session->sess, wd->rel_path.c_str(),
            ohos_sync_cancel_cb, wd->session.get(), err, sizeof(err));
        wd->code = static_cast<int32_t>(rc);
        wd->ok = (rc == ALICE_SYNC_OK);
        if (!wd->ok)
            wd->error = err[0] ? err : "Failed to create remote directory";
        break;
    }
    case SyncAsyncWork::Op::ListDir: {
        if (!wd->session) {
            wd->code = static_cast<int32_t>(ALICE_SYNC_ERR_INVALID);
            wd->error = "Sync session closed";
            break;
        }
        std::lock_guard<std::mutex> lock(wd->session->op_mutex);
        AliceSyncEntryList list{};
        AliceSyncResult rc = alice_sync_list_dir(
            wd->session->sess, wd->rel_path.c_str(), wd->parent_rel.c_str(), &list,
            ohos_sync_cancel_cb, wd->session.get(), err, sizeof(err));
        wd->code = static_cast<int32_t>(rc);
        if (rc == ALICE_SYNC_ERR_NOT_FOUND) {
            wd->ok = true;
            wd->not_found = true;
            wd->entries_json = "[]";
        } else if (rc != ALICE_SYNC_OK) {
            wd->ok = false;
            wd->error = err[0] ? err : "Failed to list remote directory";
        } else {
            std::string json;
            json.reserve(list.count * 96 + 4);
            json.push_back('[');
            for (size_t i = 0; i < list.count; ++i) {
                const AliceSyncEntry &e = list.items[i];
                if (i > 0) json.push_back(',');
                json += "{\"name\":";
                append_json_escaped(json, e.name);
                json += ",\"relPath\":";
                append_json_escaped(json, e.rel_path);
                json += ",\"isDir\":";
                json += e.is_dir ? "true" : "false";
                char nums[96];
                snprintf(nums, sizeof(nums), ",\"size\":%lld,\"mtimeSec\":%lld,\"metaTag\":",
                         static_cast<long long>(e.size), static_cast<long long>(e.mtime_sec));
                json += nums;
                append_json_escaped(json, e.meta_tag);
                json.push_back('}');
            }
            json.push_back(']');
            wd->entries_json = std::move(json);
            wd->ok = true;
        }
        alice_sync_entry_list_free(&list);
        break;
    }
    case SyncAsyncWork::Op::Download: {
        if (!wd->session) {
            wd->code = static_cast<int32_t>(ALICE_SYNC_ERR_INVALID);
            wd->error = "Sync session closed";
            break;
        }
        std::lock_guard<std::mutex> lock(wd->session->op_mutex);
        unsigned char *data = nullptr;
        size_t len = 0;
        AliceSyncResult rc = alice_sync_download(
            wd->session->sess, wd->rel_path.c_str(), ALICE_SYNC_MAX_FILE_BYTES,
            &data, &len, ohos_sync_cancel_cb, wd->session.get(), err, sizeof(err));
        wd->code = static_cast<int32_t>(rc);
        if (rc == ALICE_SYNC_OK) {
            if (data && len > 0)
                wd->out_data.assign(data, data + len);
            wd->ok = true;
        } else {
            wd->ok = false;
            wd->error = err[0] ? err : "Download failed";
        }
        alice_sync_free(data);
        break;
    }
    case SyncAsyncWork::Op::Upload: {
        if (!wd->session) {
            wd->code = static_cast<int32_t>(ALICE_SYNC_ERR_INVALID);
            wd->error = "Sync session closed";
            break;
        }
        std::lock_guard<std::mutex> lock(wd->session->op_mutex);
        AliceSyncEntry entry{};
        AliceSyncResult rc = alice_sync_upload(
            wd->session->sess,
            wd->rel_path.c_str(),
            wd->payload.empty() ? nullptr : wd->payload.data(),
            wd->payload.size(),
            wd->expected_meta_tag.empty() ? nullptr : wd->expected_meta_tag.c_str(),
            wd->create_only,
            &entry,
            ohos_sync_cancel_cb,
            wd->session.get(),
            err,
            sizeof(err));
        wd->code = static_cast<int32_t>(rc);
        wd->ok = (rc == ALICE_SYNC_OK);
        if (wd->ok) {
            wd->out_meta_tag = entry.meta_tag;
            wd->out_mtime_sec = entry.mtime_sec;
        } else {
            wd->error = err[0] ? err : "Upload failed";
        }
        break;
    }
    }
    std::memset(wd->endpoint.password, 0, sizeof(wd->endpoint.password));
    std::memset(wd->endpoint.ssh_private_key, 0, sizeof(wd->endpoint.ssh_private_key));
}

void sync_async_complete(napi_env env, napi_status status, void *raw)
{
    std::unique_ptr<SyncAsyncWork> wd(static_cast<SyncAsyncWork *>(raw));
    napi_value obj = nullptr;
    napi_create_object(env, &obj);
    bool ok = (status == napi_ok) && wd->ok;
    set_obj_prop(env, obj, "ok", make_bool(env, ok));
    set_obj_prop(env, obj, "code", make_int32(env, ok ? 0 : wd->code));
    set_obj_prop(env, obj, "error", make_string(env, ok ? "" : wd->error));

    switch (wd->op) {
    case SyncAsyncWork::Op::Open:
        set_obj_prop(env, obj, "sessionId", make_int32(env, ok ? wd->out_session_id : 0));
        break;
    case SyncAsyncWork::Op::ListDir:
        set_obj_prop(env, obj, "notFound", make_bool(env, wd->not_found));
        set_obj_prop(env, obj, "entriesJson", make_string(env, wd->entries_json.empty() ? "[]" : wd->entries_json));
        break;
    case SyncAsyncWork::Op::Download: {
        napi_value data_val = nullptr;
        if (ok) {
            void *dst = nullptr;
            if (napi_create_arraybuffer(env, wd->out_data.size(), &dst, &data_val) == napi_ok) {
                if (dst && !wd->out_data.empty())
                    std::memcpy(dst, wd->out_data.data(), wd->out_data.size());
            } else {
                napi_get_null(env, &data_val);
            }
        } else {
            napi_get_null(env, &data_val);
        }
        set_obj_prop(env, obj, "data", data_val);
        break;
    }
    case SyncAsyncWork::Op::Upload: {
        set_obj_prop(env, obj, "metaTag", make_string(env, wd->out_meta_tag));
        napi_value mtime_val = nullptr;
        napi_create_int64(env, wd->out_mtime_sec, &mtime_val);
        set_obj_prop(env, obj, "mtimeSec", mtime_val);
        break;
    }
    default:
        break;
    }

    napi_resolve_deferred(env, wd->deferred, obj);
    napi_delete_async_work(env, wd->work);
}

napi_value queue_sync_async_work(napi_env env, const char *name, std::unique_ptr<SyncAsyncWork> wd)
{
    napi_value promise = nullptr;
    napi_create_promise(env, &wd->deferred, &promise);
    napi_value res_name = make_string(env, name);
    SyncAsyncWork *raw = wd.release();
    if (napi_create_async_work(env, nullptr, res_name, sync_async_execute, sync_async_complete,
                               raw, &raw->work) != napi_ok ||
        napi_queue_async_work(env, raw->work) != napi_ok) {
        if (raw->work)
            napi_delete_async_work(env, raw->work);
        napi_value obj = nullptr;
        napi_create_object(env, &obj);
        set_obj_prop(env, obj, "ok", make_bool(env, false));
        set_obj_prop(env, obj, "code", make_int32(env, -8));
        set_obj_prop(env, obj, "error", make_string(env, "Failed to queue async sync work"));
        napi_resolve_deferred(env, raw->deferred, obj);
        delete raw;
    }
    return promise;
}

napi_value NapiSyncTestConnection(napi_env env, napi_callback_info info)
{
    size_t argc = 8;
    napi_value argv[8] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    auto wd = std::make_unique<SyncAsyncWork>();
    wd->op = SyncAsyncWork::Op::Test;
    wd->endpoint = parse_sync_endpoint_args(env, argc, argv);
    return queue_sync_async_work(env, "AliceHubSyncTest", std::move(wd));
}

napi_value NapiSyncOpenSession(napi_env env, napi_callback_info info)
{
    size_t argc = 8;
    napi_value argv[8] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    auto wd = std::make_unique<SyncAsyncWork>();
    wd->op = SyncAsyncWork::Op::Open;
    wd->endpoint = parse_sync_endpoint_args(env, argc, argv);
    return queue_sync_async_work(env, "AliceHubSyncOpen", std::move(wd));
}

napi_value NapiSyncCloseSession(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    int32_t sid = 0;
    if (argc >= 1 && argv[0])
        napi_get_value_int32(env, argv[0], &sid);
    std::shared_ptr<OhosSyncSession> dropped;
    {
        std::lock_guard<std::mutex> lock(g_sync_sessions_mutex);
        auto it = g_sync_sessions.find(sid);
        if (it != g_sync_sessions.end()) {
            dropped = std::move(it->second);
            g_sync_sessions.erase(it);
        }
    }
    if (dropped)
        dropped->cancelled.store(true, std::memory_order_release);
    return make_undefined(env);
}

napi_value NapiSyncCancelSession(napi_env env, napi_callback_info info)
{
    size_t argc = 1;
    napi_value argv[1] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    int32_t sid = 0;
    if (argc >= 1 && argv[0])
        napi_get_value_int32(env, argv[0], &sid);
    auto sess = lookup_sync_session(sid);
    if (sess)
        sess->cancelled.store(true, std::memory_order_release);
    return make_undefined(env);
}

napi_value NapiSyncEnsureDir(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    int32_t sid = 0;
    std::string rel_dir;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &sid);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &rel_dir);
    auto wd = std::make_unique<SyncAsyncWork>();
    wd->op = SyncAsyncWork::Op::EnsureDir;
    wd->session_id = sid;
    wd->session = lookup_sync_session(sid);
    wd->rel_path = std::move(rel_dir);
    return queue_sync_async_work(env, "AliceHubSyncEnsureDir", std::move(wd));
}

napi_value NapiSyncListDir(napi_env env, napi_callback_info info)
{
    size_t argc = 3;
    napi_value argv[3] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    int32_t sid = 0;
    std::string rel_dir, parent_rel;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &sid);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &rel_dir);
    if (argc >= 3 && argv[2]) get_napi_string(env, argv[2], &parent_rel);
    auto wd = std::make_unique<SyncAsyncWork>();
    wd->op = SyncAsyncWork::Op::ListDir;
    wd->session_id = sid;
    wd->session = lookup_sync_session(sid);
    wd->rel_path = std::move(rel_dir);
    wd->parent_rel = std::move(parent_rel);
    return queue_sync_async_work(env, "AliceHubSyncListDir", std::move(wd));
}

napi_value NapiSyncDownload(napi_env env, napi_callback_info info)
{
    size_t argc = 2;
    napi_value argv[2] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    int32_t sid = 0;
    std::string rel_path;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &sid);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &rel_path);
    auto wd = std::make_unique<SyncAsyncWork>();
    wd->op = SyncAsyncWork::Op::Download;
    wd->session_id = sid;
    wd->session = lookup_sync_session(sid);
    wd->rel_path = std::move(rel_path);
    return queue_sync_async_work(env, "AliceHubSyncDownload", std::move(wd));
}

napi_value NapiSyncUpload(napi_env env, napi_callback_info info)
{
    size_t argc = 5;
    napi_value argv[5] = { nullptr };
    napi_get_cb_info(env, info, &argc, argv, nullptr, nullptr);
    int32_t sid = 0;
    std::string rel_path, expected_tag;
    bool create_only = false;
    if (argc >= 1 && argv[0]) napi_get_value_int32(env, argv[0], &sid);
    if (argc >= 2 && argv[1]) get_napi_string(env, argv[1], &rel_path);
    auto wd = std::make_unique<SyncAsyncWork>();
    wd->op = SyncAsyncWork::Op::Upload;
    wd->session_id = sid;
    wd->session = lookup_sync_session(sid);
    wd->rel_path = std::move(rel_path);
    if (argc >= 3 && argv[2]) {
        bool is_ab = false;
        if (napi_is_arraybuffer(env, argv[2], &is_ab) == napi_ok && is_ab) {
            void *raw = nullptr;
            size_t len = 0;
            if (napi_get_arraybuffer_info(env, argv[2], &raw, &len) == napi_ok && raw && len > 0) {
                const auto *p = static_cast<const uint8_t *>(raw);
                wd->payload.assign(p, p + len);
            }
        }
    }
    if (argc >= 4 && argv[3]) get_napi_string(env, argv[3], &expected_tag);
    if (argc >= 5 && argv[4]) napi_get_value_bool(env, argv[4], &create_only);
    wd->expected_meta_tag = std::move(expected_tag);
    wd->create_only = create_only;
    return queue_sync_async_work(env, "AliceHubSyncUpload", std::move(wd));
}

/* ------------------------------------------------------------------------- */
/* Module Init                                                               */
/* ------------------------------------------------------------------------- */

napi_value Init(napi_env env, napi_value exports)
{
    napi_property_descriptor desc[] = {
        { "initBridge",              nullptr, NapiInitBridge,              nullptr, nullptr, nullptr, napi_default, nullptr },
        { "probeNativeDirAccess",    nullptr, NapiProbeNativeDirAccess,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "launchGame",              nullptr, NapiLaunchGame,              nullptr, nullptr, nullptr, napi_default, nullptr },
        { "launchGameAsync",         nullptr, NapiLaunchGameAsync,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "stopGame",                nullptr, NapiStopGame,                nullptr, nullptr, nullptr, napi_default, nullptr },
        { "restartGame",             nullptr, NapiRestartGame,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "isGameRunning",           nullptr, NapiIsGameRunning,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "notifyBackground",        nullptr, NapiNotifyBackground,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "extractArchive",          nullptr, NapiExtractArchive,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "extractArchiveFd",        nullptr, NapiExtractArchiveFd,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "cancelArchiveExtraction", nullptr, NapiCancelArchiveExtraction, nullptr, nullptr, nullptr, napi_default, nullptr },
        { "cancelArchiveExtract",    nullptr, NapiCancelArchiveExtraction, nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setGameSpeed",            nullptr, NapiSetGameSpeed,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getGameSpeed",            nullptr, NapiGetGameSpeed,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setCtrlSkip",             nullptr, NapiSetCtrlSkip,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getCtrlSkip",             nullptr, NapiGetCtrlSkip,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setAudioMixer",           nullptr, NapiSetAudioMixer,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getAudioMixerJson",       nullptr, NapiGetAudioMixerJson,       nullptr, nullptr, nullptr, napi_default, nullptr },
        { "saveScreenshot",          nullptr, NapiSaveScreenshot,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "saveScreenshotAsync",     nullptr, NapiSaveScreenshotAsync,     nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setFontScale",            nullptr, NapiSetFontScale,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getFontScale",            nullptr, NapiGetFontScale,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setFontAdjustments",      nullptr, NapiSetFontAdjustments,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getFontAdjustmentsJson",  nullptr, NapiGetFontAdjustmentsJson,  nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setUpscaler",             nullptr, NapiSetUpscaler,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickSaveSlot",           nullptr, NapiQuickSaveSlot,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickSaveSlotAsync",      nullptr, NapiQuickSaveSlotAsync,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickLoadSlot",           nullptr, NapiQuickLoadSlot,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickLoadSlotAsync",      nullptr, NapiQuickLoadSlotAsync,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickDeleteSlot",         nullptr, NapiQuickDeleteSlot,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "quickListSlotsJson",      nullptr, NapiQuickListSlotsJson,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getModifierStateJson",    nullptr, NapiGetModifierStateJson,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "getModifierLocksJson",    nullptr, NapiGetModifierLocksJson,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setModifierLocksJson",    nullptr, NapiSetModifierLocksJson,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "applyModifierAction",     nullptr, NapiApplyModifierAction,     nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setGamepadConfigJson",    nullptr, NapiSetGamepadConfigJson,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setVirtualStick",         nullptr, NapiSetVirtualStick,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setVirtualDpad",          nullptr, NapiSetVirtualDpad,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setVirtualButton",        nullptr, NapiSetVirtualButton,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "clearVirtualInputs",      nullptr, NapiClearVirtualInputs,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "sendKeyEvent",            nullptr, NapiSendKeyEvent,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "sendMouseButton",         nullptr, NapiSendMouseButton,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setAiTranslateCallback",  nullptr, NapiSetAiTranslateCallback,  nullptr, nullptr, nullptr, napi_default, nullptr },
        { "submitAiTranslation",     nullptr, NapiSubmitAiTranslation,     nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setAiTranslateEnabled",   nullptr, NapiSetAiTranslateEnabled,   nullptr, nullptr, nullptr, napi_default, nullptr },
        { "setHttpBackend",          nullptr, NapiSetHttpBackend,          nullptr, nullptr, nullptr, napi_default, nullptr },
        { "submitHttpResponse",      nullptr, NapiSubmitHttpResponse,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "readLocalSaveSummary",    nullptr, NapiReadLocalSaveSummary,    nullptr, nullptr, nullptr, napi_default, nullptr },
        { "writeLocalSaveMod",       nullptr, NapiWriteLocalSaveMod,       nullptr, nullptr, nullptr, napi_default, nullptr },
        { "readGlobalSaveSummary",   nullptr, NapiReadGlobalSaveSummary,   nullptr, nullptr, nullptr, napi_default, nullptr },
        { "writeGlobalSaveMod",      nullptr, NapiWriteGlobalSaveMod,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "exportPcSaveFile",        nullptr, NapiExportPcSaveFile,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncTestConnection",      nullptr, NapiSyncTestConnection,      nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncOpenSession",         nullptr, NapiSyncOpenSession,         nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncCloseSession",        nullptr, NapiSyncCloseSession,        nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncCancelSession",       nullptr, NapiSyncCancelSession,       nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncEnsureDir",           nullptr, NapiSyncEnsureDir,           nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncListDir",             nullptr, NapiSyncListDir,             nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncDownload",            nullptr, NapiSyncDownload,            nullptr, nullptr, nullptr, napi_default, nullptr },
        { "syncUpload",              nullptr, NapiSyncUpload,              nullptr, nullptr, nullptr, napi_default, nullptr },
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
