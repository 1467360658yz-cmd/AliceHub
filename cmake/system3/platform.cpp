#include <SDL.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#ifndef __EMSCRIPTEN__
#include "../android/frame_pacer.h"
#else
#include <climits>
#include <emscripten.h>
#endif
#if defined(__ANDROID__) || (defined(__linux__) && !defined(__SWITCH__))
#include <errno.h>
#include <pthread.h>
#include <time.h>
#endif
#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
#include "../windows/game_translation.h"
#endif
#ifdef ALICEHUB_OHOS
#include <climits>
#include <cstdio>
#include <hilog/log.h>
#include <unistd.h>
#include "system3_modifier.h"
#endif
#if defined(__ANDROID__)
#include <cstdio>
#include <deque>
#include <fcntl.h>
#include <jni.h>
#include "../android/frame_stats.h"
#include <limits.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>
#endif

static std::atomic<uint64_t> sys3_rendered_frames{0};

extern "C" uint64_t alicehub_sys3_get_rendered_frame_count(void)
{
    return sys3_rendered_frames.load(std::memory_order_relaxed);
}

extern "C" void alicehub_sys3_remove_idle_event_watch(void);
extern "C" void alicehub_sys3_wake_idle(void);

#ifdef ALICEHUB_OHOS
extern void ags_mark_textures_lost();
extern void ags_request_present();

struct AliceHubS3UpscalerConfig {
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

static void s3_ohos_apply_pending_upscaler_on_render_thread(bool mark_textures_lost);
#endif

#ifdef __EMSCRIPTEN__
extern "C" void alicehub_sys3_remove_idle_event_watch(void)
{
}

extern "C" void alicehub_sys3_wake_idle(void)
{
}

extern "C" void alicehub_sys3_idle_wait_ms(Uint32 max_ms)
{
    (void)max_ms;
}
#else
namespace {

#if defined(__ANDROID__) || (defined(__linux__) && !defined(__SWITCH__))
pthread_mutex_t g_sys3_idle_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_sys3_idle_cond;
bool g_sys3_idle_cond_ready = false;
bool g_sys3_idle_cond_monotonic = false;
bool g_sys3_idle_wake_pending = false;

void sys3_idle_cond_init_locked()
{
    if (g_sys3_idle_cond_ready)
        return;
    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) == 0) {
        if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0) {
            if (pthread_cond_init(&g_sys3_idle_cond, &attr) == 0) {
                g_sys3_idle_cond_monotonic = true;
                g_sys3_idle_cond_ready = true;
            }
        }
        pthread_condattr_destroy(&attr);
    }
    if (!g_sys3_idle_cond_ready) {
        if (pthread_cond_init(&g_sys3_idle_cond, nullptr) == 0) {
            g_sys3_idle_cond_monotonic = false;
            g_sys3_idle_cond_ready = true;
        }
    }
}
#else
std::mutex g_sys3_idle_mutex;
std::condition_variable g_sys3_idle_cv;
bool g_sys3_idle_wake_pending = false;
#endif

std::atomic<bool> g_sys3_idle_watch_installed{false};

#ifdef __ANDROID__
std::atomic<unsigned long> g_sys3_desired_timerslack_ns{0};
std::atomic<bool> g_sys3_in_background{false};
std::atomic<long> g_sys3_engine_tid{0};
std::atomic<uint32_t> g_sys3_timerslack_epoch{0};
thread_local unsigned long tl_sys3_applied_timerslack_ns = 0;
thread_local uint32_t tl_sys3_applied_timerslack_epoch = 0;

long sys3_current_tid()
{
    return static_cast<long>(syscall(SYS_gettid));
}

bool sys3_is_engine_or_unregistered_thread()
{
    const long engine_tid = g_sys3_engine_tid.load(std::memory_order_acquire);
    return engine_tid == 0 || engine_tid == sys3_current_tid();
}

void sys3_apply_desired_timerslack_on_current_thread()
{
    const uint32_t epoch = g_sys3_timerslack_epoch.load(std::memory_order_acquire);
    const unsigned long target = g_sys3_desired_timerslack_ns.load(std::memory_order_acquire);
    if (target == 0)
        return;
    if (tl_sys3_applied_timerslack_ns == target && tl_sys3_applied_timerslack_epoch == epoch)
        return;
    if (!sys3_is_engine_or_unregistered_thread())
        return;
    if (prctl(PR_SET_TIMERSLACK, target, 0, 0, 0) == 0) {
        tl_sys3_applied_timerslack_ns = target;
        tl_sys3_applied_timerslack_epoch = epoch;
    }
}

void sys3_set_desired_timerslack_ns(unsigned long ns)
{
    if (ns == 0)
        return;
    g_sys3_desired_timerslack_ns.store(ns, std::memory_order_release);
    sys3_apply_desired_timerslack_on_current_thread();
}
#endif

int SDLCALL sys3_idle_event_watch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    (void)event;
    alicehub_sys3_wake_idle();
    return 1;
}

void sys3_ensure_idle_event_watch()
{
    if (!g_sys3_idle_watch_installed.load(std::memory_order_acquire)) {
        if (!g_sys3_idle_watch_installed.exchange(true, std::memory_order_acq_rel)) {
            SDL_AddEventWatch(sys3_idle_event_watch, nullptr);
        }
    }
}

void sys3_reinstall_idle_event_watch()
{
    SDL_DelEventWatch(sys3_idle_event_watch, nullptr);
    SDL_AddEventWatch(sys3_idle_event_watch, nullptr);
    g_sys3_idle_watch_installed.store(true, std::memory_order_release);
}

}  // namespace

extern "C" void alicehub_sys3_remove_idle_event_watch(void)
{
    if (g_sys3_idle_watch_installed.exchange(false, std::memory_order_acq_rel)) {
        SDL_DelEventWatch(sys3_idle_event_watch, nullptr);
    }
}

extern "C" void alicehub_sys3_wake_idle(void)
{
#if defined(__ANDROID__) || (defined(__linux__) && !defined(__SWITCH__))
    pthread_mutex_lock(&g_sys3_idle_mutex);
    g_sys3_idle_wake_pending = true;
    if (g_sys3_idle_cond_ready)
        pthread_cond_broadcast(&g_sys3_idle_cond);
    pthread_mutex_unlock(&g_sys3_idle_mutex);
#else
    {
        std::lock_guard<std::mutex> lock(g_sys3_idle_mutex);
        g_sys3_idle_wake_pending = true;
    }
    g_sys3_idle_cv.notify_all();
#endif
}

extern "C" void alicehub_sys3_idle_wait_ms(Uint32 max_ms)
{
    if (max_ms == 0) {
#ifdef ALICEHUB_OHOS
        s3_ohos_apply_pending_upscaler_on_render_thread(true);
#endif
        return;
    }
#ifdef __ANDROID__
    sys3_apply_desired_timerslack_on_current_thread();
#endif
    sys3_ensure_idle_event_watch();
#if defined(__ANDROID__) || (defined(__linux__) && !defined(__SWITCH__))
    pthread_mutex_lock(&g_sys3_idle_mutex);
    sys3_idle_cond_init_locked();
    if (g_sys3_idle_wake_pending) {
        g_sys3_idle_wake_pending = false;
        pthread_mutex_unlock(&g_sys3_idle_mutex);
#ifdef ALICEHUB_OHOS
        s3_ohos_apply_pending_upscaler_on_render_thread(true);
#endif
        return;
    }
    if (!g_sys3_idle_cond_ready) {
        pthread_mutex_unlock(&g_sys3_idle_mutex);
        SDL_Delay(max_ms);
#ifdef ALICEHUB_OHOS
        s3_ohos_apply_pending_upscaler_on_render_thread(true);
#endif
        return;
    }
    struct timespec ts;
    clockid_t clk = g_sys3_idle_cond_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME;
    if (clock_gettime(clk, &ts) == 0) {
        uint64_t nsec = static_cast<uint64_t>(ts.tv_nsec) +
                        static_cast<uint64_t>(max_ms % 1000u) * 1000000ULL;
        ts.tv_sec += static_cast<time_t>(max_ms / 1000u) + static_cast<time_t>(nsec / 1000000000ULL);
        ts.tv_nsec = static_cast<long>(nsec % 1000000000ULL);
        while (!g_sys3_idle_wake_pending) {
            int rc = pthread_cond_timedwait(&g_sys3_idle_cond, &g_sys3_idle_mutex, &ts);
            if (rc == ETIMEDOUT || (rc != 0 && rc != EINTR))
                break;
        }
    }
    g_sys3_idle_wake_pending = false;
    pthread_mutex_unlock(&g_sys3_idle_mutex);
#else
    std::unique_lock<std::mutex> lock(g_sys3_idle_mutex);
    if (!g_sys3_idle_wake_pending) {
        g_sys3_idle_cv.wait_for(
            lock, std::chrono::milliseconds(max_ms),
            [] { return g_sys3_idle_wake_pending; });
    }
    g_sys3_idle_wake_pending = false;
#endif
#ifdef ALICEHUB_OHOS
    s3_ohos_apply_pending_upscaler_on_render_thread(true);
#endif
}
#endif

extern "C" void alicehub_sys3_sync_timerslack(void)
{
#ifdef __ANDROID__
    sys3_apply_desired_timerslack_on_current_thread();
#endif
}

// mode: 0 = active (50us), 1 = idle (4ms), 2 = background (10ms)
extern "C" void alicehub_sys3_set_timerslack_mode(int mode)
{
#ifdef __ANDROID__
    if (g_sys3_in_background.load(std::memory_order_acquire) && mode != 2) {
        sys3_apply_desired_timerslack_on_current_thread();
        return;
    }
    unsigned long ns = 50000UL;
    if (mode == 1)
        ns = 4000000UL;
    else if (mode == 2)
        ns = 10000000UL;
    sys3_set_desired_timerslack_ns(ns);
#else
    (void)mode;
#ifdef ALICEHUB_OHOS
    s3_ohos_apply_pending_upscaler_on_render_thread(true);
#endif
#endif
}

extern "C" void alicehub_sys3_on_background(bool bg)
{
#ifdef __ANDROID__
    g_sys3_in_background.store(bg, std::memory_order_release);
    if (bg) {
        sys3_set_desired_timerslack_ns(10000000UL);
        alicehub_sys3_wake_idle();
    } else {
        g_sys3_desired_timerslack_ns.store(50000UL, std::memory_order_release);
        g_sys3_timerslack_epoch.fetch_add(1, std::memory_order_acq_rel);
        sys3_apply_desired_timerslack_on_current_thread();
    }
#else
    if (bg)
        alicehub_sys3_wake_idle();
#endif
}

#if defined(__EMSCRIPTEN__)
bool alicehub_sys3_init_pacing()
{
    return false;
}

void alicehub_sys3_before_present()
{
}

void alicehub_sys3_frame_presented()
{
    sys3_rendered_frames.fetch_add(1, std::memory_order_relaxed);
}

namespace {
int g_sys3_game_speed_pct = 100;
bool g_sys3_game_speed_env_checked = false;

int clamp_sys3_game_speed(int pct)
{
    if (pct < 50)
        return 50;
    if (pct > 500)
        return 500;
    return pct;
}

void ensure_sys3_game_speed_init()
{
    if (g_sys3_game_speed_env_checked)
        return;
    g_sys3_game_speed_env_checked = true;
    const char *env = std::getenv("ALICEHUB_GAME_SPEED");
    if (env && env[0]) {
        int parsed = std::atoi(env);
        if (parsed > 0)
            g_sys3_game_speed_pct = clamp_sys3_game_speed(parsed);
    }
}
}  // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE
void system3_set_game_speed(int pct)
{
    g_sys3_game_speed_env_checked = true;
    g_sys3_game_speed_pct = clamp_sys3_game_speed(pct);
}

EMSCRIPTEN_KEEPALIVE
int system3_get_game_speed(void)
{
    ensure_sys3_game_speed_init();
    return g_sys3_game_speed_pct;
}

int system3_scale_sleep_ms(int ms)
{
    if (ms <= 0)
        return 0;
    ensure_sys3_game_speed_init();
    int pct = g_sys3_game_speed_pct;
    if (pct == 100)
        return ms;
    long long scaled = (static_cast<long long>(ms) * 100LL + pct / 2) / pct;
    if (scaled < 1)
        scaled = 1;
    if (scaled > INT_MAX)
        scaled = INT_MAX;
    return static_cast<int>(scaled);
}

}  // extern "C"
#elif !defined(__ANDROID__)
static android_frame_pacer sys3_desktop_pacer;
static bool sys3_desktop_pacer_active = false;
static bool sys3_desktop_vsync = true;

bool alicehub_sys3_init_pacing()
{
#ifdef ALICEHUB_OHOS
    s3_ohos_apply_pending_upscaler_on_render_thread(false);
#endif
    const char *rate = SDL_getenv("ALICEHUB_TARGET_FPS");
    sys3_desktop_pacer_active = (rate && rate[0] != '\0');
    if (sys3_desktop_pacer_active)
        frame_pacer_init(&sys3_desktop_pacer, rate);
    sys3_desktop_vsync = frame_pacer_vsync(SDL_getenv("ALICEHUB_FORCE_VSYNC"), true);
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, sys3_desktop_vsync ? "1" : "0");
    sys3_reinstall_idle_event_watch();
    return sys3_desktop_vsync;
}

void alicehub_sys3_before_present()
{
#ifdef ALICEHUB_OHOS
    s3_ohos_apply_pending_upscaler_on_render_thread(true);
#endif
    if (sys3_desktop_pacer_active)
        frame_pacer_before_swap(&sys3_desktop_pacer, sys3_desktop_vsync);
}

void alicehub_sys3_frame_presented()
{
    sys3_rendered_frames.fetch_add(1, std::memory_order_relaxed);
    if (sys3_desktop_pacer_active)
        frame_pacer_after_swap(&sys3_desktop_pacer, sys3_desktop_vsync, android_monotonic_ns());
}
#endif

#if defined(__SWITCH__)
#include <switch.h>
#endif

#if defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS) || defined(ALICEHUB_MACOS) || defined(__SWITCH__) || defined(ALICEHUB_VITA) || defined(ALICEHUB_RUNTIME_MENU) || defined(__EMSCRIPTEN__)
#define ALICEHUB_SYS3_CALLBACK_AI 1
#else
#define ALICEHUB_SYS3_CALLBACK_AI 0
#endif

#if ALICEHUB_SYS3_CALLBACK_AI
#include <unordered_map>
#include <vector>

namespace {
using sys3_ai_cb_t = void (*)(const char *source_utf8);

struct Sys3CbCapEntry {
    int64_t seq = 0;
    char kind = 'F';
    std::string text;
};

std::mutex g_s3_cb_ai_mutex;
std::condition_variable g_s3_cb_ai_cv;
sys3_ai_cb_t g_s3_cb_ai_fn = nullptr;
std::atomic<bool> g_s3_cb_ai_enabled{ false };
std::atomic<bool> g_s3_cb_ai_prefetch{ false };
std::atomic<bool> g_s3_cb_cap_enabled{ false };
std::unordered_map<std::string, std::string> g_s3_cb_ai_cache;
std::vector<Sys3CbCapEntry> g_s3_cb_cap_ring;
int64_t g_s3_cb_cap_seq = 0;
std::string g_s3_cb_pending;

void s3_cb_push_cap_locked(char kind, const std::string &utf8)
{
    if (utf8.empty())
        return;
    std::string clean = utf8.substr(0, 4096);
    for (char &ch : clean) {
        if (ch == 0x1e || ch == '\0')
            ch = ' ';
    }
    if (g_s3_cb_cap_ring.size() >= 64)
        g_s3_cb_cap_ring.erase(g_s3_cb_cap_ring.begin());
    g_s3_cb_cap_ring.push_back(Sys3CbCapEntry{ ++g_s3_cb_cap_seq, kind, std::move(clean) });
}

void s3_cb_flush_pending()
{
    std::string emit;
    sys3_ai_cb_t cb = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
        if (!g_s3_cb_pending.empty()) {
            size_t start = 0;
            size_t end = g_s3_cb_pending.size();
            while (start < end && static_cast<unsigned char>(g_s3_cb_pending[start]) <= 0x20) ++start;
            while (end > start && static_cast<unsigned char>(g_s3_cb_pending[end - 1]) <= 0x20) --end;
            if (end > start) {
                std::string trimmed = g_s3_cb_pending.substr(start, end - start);
                if (g_s3_cb_cap_enabled.load(std::memory_order_relaxed))
                    s3_cb_push_cap_locked('F', trimmed);
                if (g_s3_cb_ai_fn && !g_s3_cb_ai_enabled.load(std::memory_order_relaxed)) {
                    emit = std::move(trimmed);
                    cb = g_s3_cb_ai_fn;
                }
            }
            g_s3_cb_pending.clear();
        }
    }
    if (cb && !emit.empty())
        cb(emit.c_str());
}

void s3_cb_append_codepoint(int codepoint)
{
    if (codepoint <= 0 || codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
        return;
    std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
    bool want = g_s3_cb_cap_enabled.load(std::memory_order_relaxed) ||
        (g_s3_cb_ai_fn != nullptr && !g_s3_cb_ai_enabled.load(std::memory_order_relaxed));
    if (!want || g_s3_cb_pending.size() >= 4092)
        return;
    char bytes[4];
    int length;
    if (codepoint < 0x80) {
        bytes[0] = static_cast<char>(codepoint);
        length = 1;
    } else if (codepoint < 0x800) {
        bytes[0] = static_cast<char>(0xc0 | (codepoint >> 6));
        bytes[1] = static_cast<char>(0x80 | (codepoint & 0x3f));
        length = 2;
    } else if (codepoint < 0x10000) {
        bytes[0] = static_cast<char>(0xe0 | (codepoint >> 12));
        bytes[1] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
        bytes[2] = static_cast<char>(0x80 | (codepoint & 0x3f));
        length = 3;
    } else {
        bytes[0] = static_cast<char>(0xf0 | (codepoint >> 18));
        bytes[1] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f));
        bytes[2] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
        bytes[3] = static_cast<char>(0x80 | (codepoint & 0x3f));
        length = 4;
    }
    g_s3_cb_pending.append(bytes, static_cast<size_t>(length));
}

bool s3_cb_is_inject_enabled()
{
    return g_s3_cb_ai_enabled.load(std::memory_order_relaxed);
}

char *s3_cb_translate_for_inject(const char *utf8, bool cache_only)
{
    if (!utf8 || !*utf8 || !s3_cb_is_inject_enabled())
        return nullptr;
    std::string key(utf8);
    std::string result;
    sys3_ai_cb_t cb = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
        auto it = g_s3_cb_ai_cache.find(key);
        if (it != g_s3_cb_ai_cache.end())
            result = it->second;
        cb = g_s3_cb_ai_fn;
        if (result.empty() && g_s3_cb_cap_enabled.load(std::memory_order_relaxed))
            s3_cb_push_cap_locked('L', key);
    }
    if (result.empty() && cb) {
        cb(utf8);
#ifndef __EMSCRIPTEN__
        if (!cache_only) {
            Uint32 start = SDL_GetTicks();
            while (s3_cb_is_inject_enabled() && (Uint32)(SDL_GetTicks() - start) < 15000U) {
                SDL_PumpEvents();
                if (SDL_HasEvent(SDL_QUIT))
                    break;
                std::unique_lock<std::mutex> lock(g_s3_cb_ai_mutex);
                auto it = g_s3_cb_ai_cache.find(key);
                if (it != g_s3_cb_ai_cache.end()) {
                    result = it->second;
                    break;
                }
                if (!g_s3_cb_ai_fn)
                    break;
                g_s3_cb_ai_cv.wait_for(lock, std::chrono::milliseconds(50));
                it = g_s3_cb_ai_cache.find(key);
                if (it != g_s3_cb_ai_cache.end()) {
                    result = it->second;
                    break;
                }
            }
        }
#else
        (void)cache_only;
#endif
    }
    if (result.empty())
        return nullptr;
    char *copy = static_cast<char *>(std::malloc(result.size() + 1));
    if (!copy)
        return nullptr;
    std::memcpy(copy, result.c_str(), result.size() + 1);
    return copy;
}
}  // namespace

#ifdef __EMSCRIPTEN__
#define S3_AI_EXPORT EMSCRIPTEN_KEEPALIVE
#else
#define S3_AI_EXPORT __attribute__((visibility("default")))
#endif

extern "C" {
S3_AI_EXPORT void alicehub_s3_set_ai_callback(void (*cb)(const char *))
{
    std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
    g_s3_cb_ai_fn = cb;
    g_s3_cb_ai_cv.notify_all();
}

S3_AI_EXPORT void alicehub_s3_submit_ai_translation(const char *source_utf8, const char *translated_utf8)
{
    if (!source_utf8 || !source_utf8[0] || !translated_utf8)
        return;
    std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
    if (g_s3_cb_ai_cache.size() >= 512)
        g_s3_cb_ai_cache.clear();
    g_s3_cb_ai_cache[source_utf8] = translated_utf8;
    g_s3_cb_ai_cv.notify_all();
}

S3_AI_EXPORT void alicehub_s3_set_ai_enabled(bool enabled, bool prefetch)
{
    std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
    g_s3_cb_ai_prefetch.store(prefetch, std::memory_order_release);
    g_s3_cb_ai_enabled.store(enabled, std::memory_order_release);
    g_s3_cb_ai_cv.notify_all();
}

S3_AI_EXPORT void alicehub_s3_set_text_capture_enabled(bool enabled)
{
    g_s3_cb_cap_enabled.store(enabled, std::memory_order_release);
    if (!enabled) {
        std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
        g_s3_cb_pending.clear();
    }
}

S3_AI_EXPORT char *alicehub_s3_poll_captured_text(int64_t after_seq)
{
    std::lock_guard<std::mutex> lock(g_s3_cb_ai_mutex);
    if (g_s3_cb_cap_ring.empty() || g_s3_cb_cap_seq <= after_seq)
        return nullptr;
    std::string out = std::to_string(g_s3_cb_cap_seq) + "\n";
    bool first = true;
    for (const auto &entry : g_s3_cb_cap_ring) {
        if (entry.seq <= after_seq)
            continue;
        if (!first)
            out.push_back(static_cast<char>(0x1e));
        out.push_back(entry.kind);
        out.push_back('\t');
        out.append(entry.text);
        first = false;
    }
    if (first)
        return nullptr;
    char *copy = static_cast<char *>(std::malloc(out.size() + 1));
    if (!copy)
        return nullptr;
    std::memcpy(copy, out.c_str(), out.size() + 1);
    return copy;
}
}  // extern "C"

#if !defined(__ANDROID__) && !defined(ALICEHUB_WINDOWS) && !defined(ALICEHUB_DESKTOP_POSIX)
extern "C" void alicehub_sys3_texthook_char(int, int codepoint) { s3_cb_append_codepoint(codepoint); }
extern "C" void alicehub_sys3_texthook_newline(void) { s3_cb_flush_pending(); }
extern "C" void alicehub_sys3_texthook_nextpage(void) { s3_cb_flush_pending(); }
extern "C" void alicehub_sys3_texthook_keywait(void) { s3_cb_flush_pending(); }
extern "C" bool alicehub_sys3_is_inject_enabled(void) { return s3_cb_is_inject_enabled(); }
extern "C" char *alicehub_sys3_translate_for_inject(const char *utf8, bool cache_only) { return s3_cb_translate_for_inject(utf8, cache_only); }
#endif
#endif

#if defined(ALICEHUB_WINDOWS) || defined(ALICEHUB_DESKTOP_POSIX)
namespace {
std::string subtitle_line;

void flush_subtitle()
{
    if (!subtitle_line.empty()) {
        alicehub_translation_request('S', subtitle_line.c_str(), nullptr);
        subtitle_line.clear();
    }
}

bool pump_translation_events()
{
    SDL_PumpEvents();
    return !SDL_HasEvent(SDL_QUIT);
}
}

extern "C" void alicehub_sys3_texthook_char(int, int codepoint)
{
    if (alicehub_translation_mode() != 'S') {
#if ALICEHUB_SYS3_CALLBACK_AI
        s3_cb_append_codepoint(codepoint);
#endif
        return;
    }
    if (codepoint <= 0 || codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff))
        return;
    char bytes[4];
    int length;
    if (codepoint < 0x80) {
        bytes[0] = static_cast<char>(codepoint);
        length = 1;
    } else if (codepoint < 0x800) {
        bytes[0] = static_cast<char>(0xc0 | (codepoint >> 6));
        bytes[1] = static_cast<char>(0x80 | (codepoint & 0x3f));
        length = 2;
    } else if (codepoint < 0x10000) {
        bytes[0] = static_cast<char>(0xe0 | (codepoint >> 12));
        bytes[1] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
        bytes[2] = static_cast<char>(0x80 | (codepoint & 0x3f));
        length = 3;
    } else {
        bytes[0] = static_cast<char>(0xf0 | (codepoint >> 18));
        bytes[1] = static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f));
        bytes[2] = static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f));
        bytes[3] = static_cast<char>(0x80 | (codepoint & 0x3f));
        length = 4;
    }
    if (subtitle_line.size() + length > ALICEHUB_TRANSLATION_MAX)
        flush_subtitle();
    subtitle_line.append(bytes, length);
}

extern "C" void alicehub_sys3_texthook_newline(void)
{
    flush_subtitle();
#if ALICEHUB_SYS3_CALLBACK_AI
    s3_cb_flush_pending();
#endif
}
extern "C" void alicehub_sys3_texthook_nextpage(void)
{
    flush_subtitle();
#if ALICEHUB_SYS3_CALLBACK_AI
    s3_cb_flush_pending();
#endif
}
extern "C" void alicehub_sys3_texthook_keywait(void)
{
    flush_subtitle();
#if ALICEHUB_SYS3_CALLBACK_AI
    s3_cb_flush_pending();
#endif
}

extern "C" bool alicehub_sys3_is_inject_enabled(void)
{
    if (alicehub_translation_mode() == 'I')
        return true;
#if ALICEHUB_SYS3_CALLBACK_AI
    return s3_cb_is_inject_enabled();
#else
    return false;
#endif
}

extern "C" char *alicehub_sys3_translate_for_inject(const char *utf8, bool cache_only)
{
    if (alicehub_translation_mode() == 'I')
        return alicehub_translation_request(cache_only ? 'C' : 'I', utf8, pump_translation_events);
#if ALICEHUB_SYS3_CALLBACK_AI
    return s3_cb_translate_for_inject(utf8, cache_only);
#else
    return nullptr;
#endif
}
#endif

#ifdef ALICEHUB_IOS
int system3_entry(int argc, char **argv);

extern "C" __attribute__((visibility("default"))) int system3_main(int argc, char **argv)
{
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    return system3_entry(argc, argv);
}
#elif defined(ALICEHUB_OHOS)
int system3_entry(int argc, char **argv);
extern "C" void alicehub_system3_on_background(bool paused);

namespace {
std::mutex g_s3_ohos_err_mutex;
std::string g_s3_ohos_last_error;

std::mutex g_s3_ohos_upscaler_mutex;
AliceHubS3UpscalerConfig g_s3_ohos_upscaler_staged{};
bool g_s3_ohos_upscaler_pending = false;

void s3_ohos_set_or_unset_env_int(const char *name, bool present, int value)
{
    if (!present) {
        unsetenv(name);
        return;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d", value);
    setenv(name, buf, 1);
}
}  // namespace

static void s3_ohos_apply_pending_upscaler_on_render_thread(bool mark_textures_lost)
{
    AliceHubS3UpscalerConfig cfg{};
    bool has_pending = false;
    {
        std::lock_guard<std::mutex> lock(g_s3_ohos_upscaler_mutex);
        if (g_s3_ohos_upscaler_pending) {
            cfg = g_s3_ohos_upscaler_staged;
            g_s3_ohos_upscaler_pending = false;
            has_pending = true;
        }
    }
    if (!has_pending)
        return;

    if (cfg.mode[0] != '\0')
        setenv("ALICEHUB_UPSCALER", cfg.mode, 1);
    else
        unsetenv("ALICEHUB_UPSCALER");

    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_STRENGTH", cfg.has_strength, cfg.strength);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_DEBLUR", cfg.has_deblur, cfg.deblur);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_EDGE_THRESHOLD", cfg.has_edge_threshold, cfg.edge_threshold);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_SOFTNESS", cfg.has_softness, cfg.softness);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_ANTI_RING", cfg.has_anti_ring, cfg.anti_ring);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_VIBRANCE", cfg.has_vibrance, cfg.vibrance);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_GAMMA", cfg.has_gamma, cfg.gamma_pct);
    s3_ohos_set_or_unset_env_int("ALICEHUB_UPSCALER_MIN_SCALE", cfg.has_min_scale, cfg.min_scale_pct);

    if (mark_textures_lost)
        ags_mark_textures_lost();
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_set_last_error(const char *msg)
{
    std::lock_guard<std::mutex> lock(g_s3_ohos_err_mutex);
    if (!msg || !msg[0]) {
        g_s3_ohos_last_error.clear();
        return;
    }
    if (g_s3_ohos_last_error.empty()) {
        g_s3_ohos_last_error = msg;
    }
    OH_LOG_Print(LOG_APP, LOG_FATAL, 0x4148, "AliceHubSys3", "%{public}s", msg);
}

extern "C" __attribute__((visibility("default"))) const char *alicehub_s3_get_last_error(void)
{
    static thread_local char tls_copy[1024];
    std::lock_guard<std::mutex> lock(g_s3_ohos_err_mutex);
    std::snprintf(tls_copy, sizeof(tls_copy), "%s", g_s3_ohos_last_error.c_str());
    return tls_copy;
}

extern "C" __attribute__((visibility("default"))) int system3_main(int argc, char **argv)
{
    SDL_SetMainReady();
    SDL_SetHint("SDL_OPENGL_FORCE_SRGB_FRAMEBUFFER", "skip");
    s3_ohos_apply_pending_upscaler_on_render_thread(false);
    int rc = system3_entry(argc, argv);
    {
        std::lock_guard<std::mutex> lock(g_s3_ohos_upscaler_mutex);
        g_s3_ohos_upscaler_pending = false;
    }
    return rc;
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_notify_background(bool in_background)
{
    SDL_Event ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.type = in_background ? SDL_APP_WILLENTERBACKGROUND : SDL_APP_WILLENTERFOREGROUND;
    SDL_PushEvent(&ev);
    ev.type = in_background ? SDL_APP_DIDENTERBACKGROUND : SDL_APP_DIDENTERFOREGROUND;
    SDL_PushEvent(&ev);
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_set_upscaler_config(
        const AliceHubS3UpscalerConfig *cfg)
{
    if (!cfg)
        return;
    {
        std::lock_guard<std::mutex> lock(g_s3_ohos_upscaler_mutex);
        g_s3_ohos_upscaler_staged = *cfg;
        g_s3_ohos_upscaler_staged.mode[sizeof(g_s3_ohos_upscaler_staged.mode) - 1] = '\0';
        g_s3_ohos_upscaler_pending = true;
    }
    ags_request_present();
    alicehub_sys3_wake_idle();
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_reload_upscaler(void)
{
    bool pending = false;
    {
        std::lock_guard<std::mutex> lock(g_s3_ohos_upscaler_mutex);
        pending = g_s3_ohos_upscaler_pending;
    }
    if (pending)
        ags_request_present();
    else
        ags_mark_textures_lost();
    alicehub_sys3_wake_idle();
}

extern "C" __attribute__((visibility("default"))) const char *alicehub_s3_current_game(void)
{
    return system3_modifier_current_game();
}

extern "C" __attribute__((visibility("default"))) char *alicehub_s3_live_state_json(void)
{
    std::string json = system3_modifier_get_live_state_json();
    char *copy = static_cast<char *>(std::malloc(json.size() + 1));
    if (!copy)
        return nullptr;
    std::memcpy(copy, json.c_str(), json.size() + 1);
    return copy;
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_set_game_locks(const char *game_id, int mask)
{
    system3_modifier_set_game_locks(game_id, mask);
}

extern "C" __attribute__((visibility("default"))) int alicehub_s3_get_game_locks(const char *game_id)
{
    return system3_modifier_get_game_locks(game_id);
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_apply_action(const char *action_spec)
{
    system3_modifier_apply_action(action_spec);
}

extern "C" __attribute__((visibility("default"))) void alicehub_s3_request_restart(void)
{
    system3_modifier_request_restart();
}

extern "C" __attribute__((visibility("default"))) bool alicehub_s3_save_screenshot(const char *path)
{
    return system3_modifier_save_screenshot(path);
}
#endif

#if defined(__SWITCH__) || defined(ALICEHUB_VITA)
#ifdef ALICEHUB_VITA
int system3_vita_entry(int argc, char **argv);
extern "C" __attribute__((visibility("default"))) int alicehub_switch_engine_main(int argc, char **argv)
{
    return system3_vita_entry(argc, argv);
}
#else
int system3_switch_entry(int argc, char **argv);

extern "C" int alicehub_switch_engine_main(int argc, char **argv)
{
    return system3_switch_entry(argc, argv);
}
#endif
#endif

#ifdef __SWITCH__

static SDL_RWops *open_switch_shared_font()
{
    static std::vector<uint8_t> cached_shared_font;
    if (cached_shared_font.empty() && R_SUCCEEDED(plInitialize(PlServiceType_User))) {
        static const PlSharedFontType order[] = {
            PlSharedFontType_Standard,
            PlSharedFontType_ChineseSimplified,
            PlSharedFontType_ExtChineseSimplified,
            PlSharedFontType_ChineseTraditional,
            PlSharedFontType_KO,
        };
        for (PlSharedFontType font_type : order) {
            PlFontData font;
            if (R_SUCCEEDED(plGetSharedFontByType(&font, font_type)) && font.address && font.size > 0) {
                cached_shared_font.resize(font.size);
                std::memcpy(cached_shared_font.data(), font.address, font.size);
                break;
            }
        }
        plExit();
    }
    if (cached_shared_font.empty())
        return nullptr;
    return SDL_RWFromConstMem(cached_shared_font.data(), static_cast<int>(cached_shared_font.size()));
}
#endif

SDL_RWops *open_resource(const char *name, const char *type)
{
#if defined(__EMSCRIPTEN__)
    return SDL_RWFromFile((std::string("/") + type + "/" + name).c_str(), "rb");
#elif defined(__SWITCH__)
    if (SDL_RWops *rw = SDL_RWFromFile((std::string("romfs:/") + type + "/" + name).c_str(), "rb"))
        return rw;
    if (std::string(type) == "fonts") {
        if (SDL_RWops *rw = SDL_RWFromFile((std::string("sdmc:/switch/alicehub/assets/fonts/") + name).c_str(), "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile("sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf", "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile("sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf", "rb"))
            return rw;
        return open_switch_shared_font();
    }
    return nullptr;
#elif defined(ALICEHUB_OHOS)
    if (std::string(type) == "fonts") {
        if (SDL_RWops *rw = SDL_RWFromFile((std::string("assets://fonts/") + name).c_str(), "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile((std::string("fonts/") + name).c_str(), "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile((std::string("system3/fonts/") + name).c_str(), "rb"))
            return rw;
        const char *env_font = std::getenv("XSYSTEM3_FONT");
        if (env_font && *env_font) {
            if (SDL_RWops *rw = SDL_RWFromFile(env_font, "rb"))
                return rw;
        }
        static const char *const ohos_fonts[] = {
            "/system/fonts/HarmonyOS_Sans_SC.ttf",
            "/system/fonts/HarmonyOS_Sans_SC_Regular.ttf",
            "/system/fonts/HarmonyOS_Sans_TC.ttf",
            "/system/fonts/HarmonyOS_Sans.ttf",
            "/system/fonts/NotoSansCJK-Regular.ttc",
        };
        for (const char *cand : ohos_fonts) {
            if (SDL_RWops *rw = SDL_RWFromFile(cand, "rb"))
                return rw;
        }
        return nullptr;
    }
    if (SDL_RWops *rw = SDL_RWFromFile((std::string("assets://") + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((std::string(type) + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((std::string("system3/") + type + "/" + name).c_str(), "rb"))
        return rw;
    return nullptr;
#else
    std::string path;
#if !defined(__ANDROID__)
#ifdef ALICEHUB_LINUX
    const char *env_dir = std::getenv("ALICEHUB_SYSTEM3_DATA_DIR");
    if (env_dir && *env_dir) {
        std::string env_path = env_dir;
        if (env_path.back() != '/')
            env_path += '/';
        if (SDL_RWops *rw = SDL_RWFromFile((env_path + type + "/" + name).c_str(), "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile((env_path + "system3/" + type + "/" + name).c_str(), "rb"))
            return rw;
    }
#endif
    char *base = SDL_GetBasePath();
    if (!base)
        return nullptr;
    path = base;
    SDL_free(base);
#ifdef ALICEHUB_LINUX
    if (SDL_RWops *rw = SDL_RWFromFile((path + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "share/alicehub/system3/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "share/alicehub/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "share/system3/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "../share/alicehub/system3/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "../share/alicehub/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "../share/system3/" + type + "/" + name).c_str(), "rb"))
        return rw;
#endif
#endif
#ifdef ALICEHUB_IOS
    if (std::string(type) == "fonts")
        return SDL_RWFromFile((path + name).c_str(), "rb");
    path += "system3/";
#endif
    return SDL_RWFromFile((path + type + "/" + name).c_str(), "rb");
#endif
}

SDL_RWops *open_file(const char *name)
{
#if defined(__ANDROID__) || defined(ALICEHUB_OHOS)
    // SDL loads relative paths from APK/HAP rawfile assets; game data is on disk.
    char *path = realpath(name, nullptr);
    if (!path)
        return nullptr;
    SDL_RWops *file = SDL_RWFromFile(path, "rb");
    free(path);
    return file;
#else
    return SDL_RWFromFile(name, "rb");
#endif
}

#ifdef __ANDROID__
namespace {

constexpr off_t kSys3FullLogMaxBytes = 6 * 1024 * 1024;
pthread_mutex_t g_sys3_log_mutex = PTHREAD_MUTEX_INITIALIZER;
SDL_LogOutputFunction g_sys3_prev_log_fn = nullptr;
void *g_sys3_prev_log_ud = nullptr;
bool g_sys3_log_hooked = false;

const char *sys3_sdl_prio_str(SDL_LogPriority prio)
{
    switch (prio) {
    case SDL_LOG_PRIORITY_VERBOSE:  return "VERBOSE";
    case SDL_LOG_PRIORITY_DEBUG:    return "DEBUG";
    case SDL_LOG_PRIORITY_INFO:     return "INFO";
    case SDL_LOG_PRIORITY_WARN:     return "WARN";
    case SDL_LOG_PRIORITY_ERROR:    return "ERROR";
    case SDL_LOG_PRIORITY_CRITICAL: return "FATAL";
    default:                        return "INFO";
    }
}

void sys3_full_log_write(const char *tag, const char *level, const char *msg)
{
    const char *path = std::getenv("ALICEHUB_FULL_LOG_PATH");
    if (!path || !*path || !msg)
        return;
    size_t msg_len = std::strlen(msg);
    while (msg_len > 0 && (msg[msg_len - 1] == '\n' || msg[msg_len - 1] == '\r'))
        msg_len--;
    if (msg_len == 0)
        return;

    struct timeval tv;
    gettimeofday(&tv, nullptr);
    struct tm tm_buf;
    localtime_r(&tv.tv_sec, &tm_buf);

    char line[2048];
    int n = std::snprintf(
        line, sizeof(line),
        "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s/%s] %.*s\n",
        tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
        tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, static_cast<int>(tv.tv_usec / 1000),
        level ? level : "INFO", tag ? tag : "system3",
        static_cast<int>(msg_len > 1900 ? 1900 : msg_len), msg);
    if (n <= 0)
        return;
    size_t write_len = static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line) - 1;
    if (line[write_len - 1] != '\n')
        line[write_len - 1] = '\n';

    bool is_fatal = (level && level[0] == 'F');
    if (is_fatal) {
        if (pthread_mutex_trylock(&g_sys3_log_mutex) != 0)
            return;
    } else {
        pthread_mutex_lock(&g_sys3_log_mutex);
    }

    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) == 0 && st.st_size >= kSys3FullLogMaxBytes) {
            close(fd);
            char backup[PATH_MAX + 4];
            std::snprintf(backup, sizeof(backup), "%s.1", path);
            rename(path, backup);
            fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        }
        if (fd >= 0) {
            ssize_t unused_r = write(fd, line, write_len);
            (void)unused_r;
            close(fd);
        }
    }

    pthread_mutex_unlock(&g_sys3_log_mutex);
}

void sys3_sdl_log_cb(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    (void)userdata;
    if (g_sys3_prev_log_fn)
        g_sys3_prev_log_fn(g_sys3_prev_log_ud, category, priority, message);
    if (message && *message)
        sys3_full_log_write(category == SDL_LOG_CATEGORY_APPLICATION ? "system3" : "SDL2",
                            sys3_sdl_prio_str(priority), message);
}

constexpr size_t kSys3CapRingCap = 64;
constexpr size_t kSys3CapEntryMax = 4096;
constexpr int64_t kSys3CapIdleFlushMs = 450;

struct Sys3CapEntry {
    int64_t seq;
    char kind;
    std::string text;
};

std::atomic<bool> g_sys3_cap_enabled{false};
std::atomic<bool> g_sys3_inject_enabled{false};
std::atomic<bool> g_sys3_prefetch_enabled{false};
JavaVM *g_sys3_inject_jvm = nullptr;
jclass g_sys3_inject_bridge_cls = nullptr;
jmethodID g_sys3_inject_mid = nullptr;
jmethodID g_sys3_begin_mid = nullptr;
jmethodID g_sys3_poll_mid = nullptr;
jmethodID g_sys3_prefetch_mid = nullptr;
std::mutex g_sys3_inject_jni_mutex;
std::mutex g_sys3_cap_mutex;
std::deque<Sys3CapEntry> g_sys3_cap_ring;
int64_t g_sys3_cap_seq = 0;
std::string g_sys3_cap_pending;
int64_t g_sys3_cap_last_append_ms = 0;

int64_t sys3_cap_now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void sys3_cap_flush_locked()
{
    if (g_sys3_cap_pending.empty())
        return;
    size_t start = 0;
    size_t end = g_sys3_cap_pending.size();
    while (start < end && static_cast<unsigned char>(g_sys3_cap_pending[start]) <= 0x20)
        start++;
    while (end > start && static_cast<unsigned char>(g_sys3_cap_pending[end - 1]) <= 0x20)
        end--;
    std::string trimmed;
    if (end > start) {
        trimmed.assign(g_sys3_cap_pending, start, end - start);
        for (char &ch : trimmed) {
            unsigned char u = static_cast<unsigned char>(ch);
            if (u == 0x1e || u == 0x00)
                ch = ' ';
        }
    }
    g_sys3_cap_pending.clear();
    if (trimmed.empty())
        return;

    if (g_sys3_cap_ring.size() >= kSys3CapRingCap)
        g_sys3_cap_ring.pop_front();
    g_sys3_cap_seq++;
    g_sys3_cap_ring.push_back(Sys3CapEntry{g_sys3_cap_seq, 'F', std::move(trimmed)});
}

}  // namespace

void alicehub_sys3_init_android_logging(int argc, char **argv)
{
    const char *full_log = std::getenv("ALICEHUB_FULL_LOG_PATH");
    const char *sdl_verbose = std::getenv("ALICEHUB_SDL_VERBOSE");
    const char *verbose = std::getenv("ALICEHUB_VERBOSE_LOG");
    const char *level_env = std::getenv("ALICEHUB_ENGINE_LOG_LEVEL");
    int engine_lv = (level_env && *level_env) ? std::atoi(level_env) : 0;

    if ((sdl_verbose && std::strcmp(sdl_verbose, "1") == 0) || engine_lv >= 5) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_VERBOSE);
    } else if (engine_lv == 4) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_DEBUG);
    } else if (engine_lv == 3 || (verbose && std::strcmp(verbose, "1") == 0)) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_INFO);
    } else if (engine_lv == 2) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_WARN);
    } else if (engine_lv == 1) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_ERROR);
    }

    if (full_log && *full_log) {
        if (!g_sys3_log_hooked) {
            SDL_LogGetOutputFunction(&g_sys3_prev_log_fn, &g_sys3_prev_log_ud);
            SDL_LogSetOutputFunction(sys3_sdl_log_cb, nullptr);
            g_sys3_log_hooked = true;
        }
        char banner[512];
        std::snprintf(
            banner, sizeof(banner),
            "=== system3 session start (pid=%d argc=%d arg_last=%s) ===",
            static_cast<int>(getpid()), argc,
            (argc > 0 && argv && argv[argc - 1]) ? argv[argc - 1] : "");
        sys3_full_log_write("system3", "INFO", banner);
    }
}

static android_frame_pacer sys3_pacer;
static bool sys3_vsync;

void alicehub_sys3_reset_pacing()
{
    sys3_pacer.last_end_ns = 0;
    frame_stats_reset();
}

void alicehub_sys3_before_present()
{
    frame_pacer_before_swap(&sys3_pacer, sys3_vsync);
}

void alicehub_sys3_frame_presented()
{
    sys3_apply_desired_timerslack_on_current_thread();
    int64_t now = android_monotonic_ns();
    sys3_rendered_frames.fetch_add(1, std::memory_order_relaxed);
    frame_stats_record(now);
    frame_pacer_after_swap(&sys3_pacer, sys3_vsync, now);
}

extern "C" JNIEXPORT jlong JNICALL
Java_io_github_kichikuou_xsystem4_DeveloperDebugHud_nativeGetRenderedFrameCount(JNIEnv *, jclass)
{
    return static_cast<jlong>(sys3_rendered_frames.load(std::memory_order_relaxed));
}

SDL_Renderer *alicehub_sys3_create_android_renderer(SDL_Window *window)
{
    frame_pacer_init(&sys3_pacer, SDL_getenv("ALICEHUB_TARGET_FPS"));
    frame_stats_reset();
    sys3_reinstall_idle_event_watch();
    g_sys3_engine_tid.store(sys3_current_tid(), std::memory_order_release);
    tl_sys3_applied_timerslack_ns = 0;
    alicehub_sys3_set_timerslack_mode(0);
    sys3_vsync = frame_pacer_vsync(SDL_getenv("ALICEHUB_FORCE_VSYNC"), true);
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, sys3_vsync ? "1" : "0");
    Uint32 vsync_flag = sys3_vsync ? SDL_RENDERER_PRESENTVSYNC : 0;

    const char *driver = std::getenv("ALICEHUB_2D_RENDERER");
    SDL_Renderer *renderer = nullptr;
    if (driver && std::strcmp(driver, "software") == 0) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    } else if (driver && std::strcmp(driver, "opengles2") == 0) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | vsync_flag);
    }
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | vsync_flag);
    }
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, 0);
    }
    if (renderer) {
        SDL_RendererInfo info;
        if (SDL_GetRendererInfo(renderer, &info) == 0 && info.name) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "system3 renderer: %s (vsync=%d)", info.name, sys3_vsync ? 1 : 0);
        }
    }
    return renderer;
}

extern "C" {

void alicehub_sys3_texthook_char(int /*page*/, int c)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed) || c <= 0)
        return;
    char encoded[4];
    size_t n = 0;
    if (c <= 0x7f) {
        encoded[0] = static_cast<char>(c);
        n = 1;
    } else if (c <= 0x7ff) {
        encoded[0] = static_cast<char>(0xc0 | (c >> 6));
        encoded[1] = static_cast<char>(0x80 | (c & 0x3f));
        n = 2;
    } else if (c <= 0xffff) {
        encoded[0] = static_cast<char>(0xe0 | (c >> 12));
        encoded[1] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
        encoded[2] = static_cast<char>(0x80 | (c & 0x3f));
        n = 3;
    } else if (c <= 0x10ffff) {
        encoded[0] = static_cast<char>(0xf0 | (c >> 18));
        encoded[1] = static_cast<char>(0x80 | ((c >> 12) & 0x3f));
        encoded[2] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
        encoded[3] = static_cast<char>(0x80 | (c & 0x3f));
        n = 4;
    }
    if (n == 0)
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    if (g_sys3_cap_pending.size() + n <= kSys3CapEntryMax) {
        g_sys3_cap_pending.append(encoded, n);
        g_sys3_cap_last_append_ms = sys3_cap_now_ms();
    }
}

void alicehub_sys3_texthook_newline(void)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    if (!g_sys3_cap_pending.empty() && g_sys3_cap_pending.back() != '\n' &&
            g_sys3_cap_pending.size() < kSys3CapEntryMax) {
        g_sys3_cap_pending.push_back('\n');
        g_sys3_cap_last_append_ms = sys3_cap_now_ms();
    }
}

void alicehub_sys3_texthook_nextpage(void)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    sys3_cap_flush_locked();
}

void alicehub_sys3_texthook_keywait(void)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    sys3_cap_flush_locked();
}

bool alicehub_sys3_is_inject_enabled(void)
{
    return g_sys3_inject_enabled.load(std::memory_order_relaxed);
}

bool alicehub_sys3_is_prefetch_enabled(void)
{
    return g_sys3_prefetch_enabled.load(std::memory_order_relaxed);
}

extern void system3_drain_stale_taps_after_wait(void);

char *alicehub_sys3_begin_inject(const char *utf8, bool cache_only, bool *out_pending)
{
    if (out_pending)
        *out_pending = false;
    if (!utf8 || !*utf8 || !alicehub_sys3_is_inject_enabled())
        return nullptr;
    size_t utf_len = std::strlen(utf8);
    if (utf_len == 0)
        return nullptr;

    JavaVM *jvm = nullptr;
    jclass cls = nullptr;
    jmethodID begin_mid = nullptr;
    jmethodID poll_mid = nullptr;
    jmethodID sync_mid = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        jvm = g_sys3_inject_jvm;
        cls = g_sys3_inject_bridge_cls;
        begin_mid = g_sys3_begin_mid;
        poll_mid = g_sys3_poll_mid;
        sync_mid = g_sys3_inject_mid;
    }
    if (!jvm || !cls || (!begin_mid && !sync_mid))
        return nullptr;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint rc = jvm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if (jvm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return nullptr;
        attached = true;
    } else if (rc != JNI_OK || !env) {
        return nullptr;
    }

    auto extract_bytes = [&](jbyteArray arr) -> char * {
        jsize out_len = env->GetArrayLength(arr);
        if (out_len <= 0)
            return nullptr;
        char *buf = static_cast<char *>(std::malloc(static_cast<size_t>(out_len) + 1));
        if (buf) {
            env->GetByteArrayRegion(arr, 0, out_len, reinterpret_cast<jbyte *>(buf));
            buf[out_len] = '\0';
        }
        return buf;
    };

    char *result = nullptr;
    jbyteArray in_arr = env->NewByteArray(static_cast<jsize>(utf_len));
    if (in_arr) {
        env->SetByteArrayRegion(
                in_arr, 0, static_cast<jsize>(utf_len),
                reinterpret_cast<const jbyte *>(utf8));
        if (begin_mid && poll_mid) {
            jbyteArray out_arr = static_cast<jbyteArray>(
                    env->CallStaticObjectMethod(cls, begin_mid, in_arr, cache_only ? JNI_TRUE : JNI_FALSE));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (out_arr) {
                if (env->GetArrayLength(out_arr) > 0) {
                    result = extract_bytes(out_arr);
                } else if (out_pending && !cache_only) {
                    *out_pending = true;
                }
            }
            if (out_arr)
                env->DeleteLocalRef(out_arr);
        } else if (sync_mid) {
            jbyteArray out_arr = static_cast<jbyteArray>(
                    env->CallStaticObjectMethod(cls, sync_mid, in_arr, cache_only ? JNI_TRUE : JNI_FALSE));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (out_arr) {
                result = extract_bytes(out_arr);
            }
            if (out_arr)
                env->DeleteLocalRef(out_arr);
        }
        env->DeleteLocalRef(in_arr);
    }

    if (attached)
        jvm->DetachCurrentThread();
    return result;
}

char *alicehub_sys3_poll_inject(const char *utf8, bool *out_still_running)
{
    if (out_still_running)
        *out_still_running = false;
    if (!utf8 || !*utf8 || !alicehub_sys3_is_inject_enabled())
        return nullptr;
    size_t utf_len = std::strlen(utf8);
    if (utf_len == 0)
        return nullptr;

    JavaVM *jvm = nullptr;
    jclass cls = nullptr;
    jmethodID poll_mid = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        jvm = g_sys3_inject_jvm;
        cls = g_sys3_inject_bridge_cls;
        poll_mid = g_sys3_poll_mid;
    }
    if (!jvm || !cls || !poll_mid)
        return nullptr;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint rc = jvm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if (jvm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return nullptr;
        attached = true;
    } else if (rc != JNI_OK || !env) {
        return nullptr;
    }

    char *result = nullptr;
    jbyteArray in_arr = env->NewByteArray(static_cast<jsize>(utf_len));
    if (in_arr) {
        env->SetByteArrayRegion(
                in_arr, 0, static_cast<jsize>(utf_len),
                reinterpret_cast<const jbyte *>(utf8));
        jbyteArray poll_arr = static_cast<jbyteArray>(
                env->CallStaticObjectMethod(cls, poll_mid, in_arr));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        } else if (poll_arr) {
            jsize out_len = env->GetArrayLength(poll_arr);
            if (out_len > 0) {
                result = static_cast<char *>(std::malloc(static_cast<size_t>(out_len) + 1));
                if (result) {
                    env->GetByteArrayRegion(poll_arr, 0, out_len, reinterpret_cast<jbyte *>(result));
                    result[out_len] = '\0';
                }
            } else if (out_still_running) {
                *out_still_running = true;
            }
        }
        if (poll_arr)
            env->DeleteLocalRef(poll_arr);
        env->DeleteLocalRef(in_arr);
    }

    if (attached)
        jvm->DetachCurrentThread();
    return result;
}

char *alicehub_sys3_translate_for_inject(const char *utf8, bool cache_only)
{
    bool pending = false;
    char *result = alicehub_sys3_begin_inject(utf8, cache_only, &pending);
    if (result || !pending || cache_only)
        return result;

    // Non-freezing wait: pump SDL events while background worker finishes, then discard stale taps.
    const int64_t start_ms = sys3_cap_now_ms();
    const int64_t deadline_ms = start_ms + 65000;
    bool waited_significantly = false;
    while (alicehub_sys3_is_inject_enabled() && sys3_cap_now_ms() < deadline_ms) {
        SDL_PumpEvents();
        alicehub_sys3_idle_wait_ms(16);
        if (sys3_cap_now_ms() - start_ms >= 20)
            waited_significantly = true;
        bool still_running = false;
        result = alicehub_sys3_poll_inject(utf8, &still_running);
        if (result || !still_running)
            break;
    }
    if (waited_significantly) {
        system3_drain_stale_taps_after_wait();
    }
    return result;
}

void alicehub_sys3_prefetch_batch(const char *payload_utf8, size_t len, bool blocking)
{
    if (!payload_utf8 || len == 0 || !alicehub_sys3_is_inject_enabled())
        return;

    JavaVM *jvm = nullptr;
    jclass cls = nullptr;
    jmethodID mid = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        jvm = g_sys3_inject_jvm;
        cls = g_sys3_inject_bridge_cls;
        mid = g_sys3_prefetch_mid;
    }
    if (!jvm || !cls || !mid)
        return;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint rc = jvm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if (jvm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return;
        attached = true;
    } else if (rc != JNI_OK || !env) {
        return;
    }

    jbyteArray in_arr = env->NewByteArray(static_cast<jsize>(len));
    if (in_arr) {
        env->SetByteArrayRegion(
                in_arr, 0, static_cast<jsize>(len),
                reinterpret_cast<const jbyte *>(payload_utf8));
        env->CallStaticVoidMethod(cls, mid, in_arr, blocking ? JNI_TRUE : JNI_FALSE);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(in_arr);
    }

    if (attached)
        jvm->DetachCurrentThread();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetInjectEnabled(
        JNIEnv *env, jclass clazz, jboolean enabled, jboolean prefetch_enabled)
{
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        if (!g_sys3_inject_jvm) {
            env->GetJavaVM(&g_sys3_inject_jvm);
        }
        if (!g_sys3_inject_bridge_cls && clazz) {
            g_sys3_inject_bridge_cls = static_cast<jclass>(env->NewGlobalRef(clazz));
        }
        if (!g_sys3_inject_mid && g_sys3_inject_bridge_cls) {
            g_sys3_inject_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "translateForInject", "([BZ)[B");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_inject_mid = nullptr;
            }
        }
        if (!g_sys3_begin_mid && g_sys3_inject_bridge_cls) {
            g_sys3_begin_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "beginTranslateForInject", "([BZ)[B");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_begin_mid = nullptr;
            }
        }
        if (!g_sys3_poll_mid && g_sys3_inject_bridge_cls) {
            g_sys3_poll_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "pollTranslateForInject", "([B)[B");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_poll_mid = nullptr;
            }
        }
        if (!g_sys3_prefetch_mid && g_sys3_inject_bridge_cls) {
            g_sys3_prefetch_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "prefetchBatchForInject", "([BZ)V");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_prefetch_mid = nullptr;
            }
        }
    }
    g_sys3_prefetch_enabled.store(prefetch_enabled == JNI_TRUE, std::memory_order_release);
    g_sys3_inject_enabled.store(enabled == JNI_TRUE, std::memory_order_release);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetTextCaptureEnabled(
        JNIEnv *env, jclass clazz, jboolean enabled)
{
    (void)env;
    (void)clazz;
    const bool enable = (enabled == JNI_TRUE);
    g_sys3_cap_enabled.store(enable, std::memory_order_release);
    if (!enable) {
        std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
        g_sys3_cap_pending.clear();
    }
}

JNIEXPORT jbyteArray JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativePollCapturedText(
        JNIEnv *env, jclass clazz, jlong afterSeq)
{
    (void)clazz;
    std::string payload;
    {
        std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
        if (g_sys3_cap_enabled.load(std::memory_order_relaxed) &&
                !g_sys3_cap_pending.empty() &&
                (sys3_cap_now_ms() - g_sys3_cap_last_append_ms) >= kSys3CapIdleFlushMs) {
            sys3_cap_flush_locked();
        }
        if (g_sys3_cap_ring.empty() || g_sys3_cap_seq <= static_cast<int64_t>(afterSeq))
            return nullptr;

        char header[32];
        int hlen = std::snprintf(header, sizeof(header), "%lld\n", static_cast<long long>(g_sys3_cap_seq));
        if (hlen > 0)
            payload.append(header, static_cast<size_t>(hlen));
        bool emitted = false;
        for (const Sys3CapEntry &entry : g_sys3_cap_ring) {
            if (entry.seq > static_cast<int64_t>(afterSeq)) {
                if (emitted)
                    payload.push_back(static_cast<char>(0x1e));
                payload.push_back(entry.kind);
                payload.push_back('\t');
                payload.append(entry.text);
                emitted = true;
            }
        }
        if (!emitted)
            return nullptr;
    }

    jbyteArray arr = env->NewByteArray(static_cast<jsize>(payload.size()));
    if (arr) {
        env->SetByteArrayRegion(
                arr, 0, static_cast<jsize>(payload.size()),
                reinterpret_cast<const jbyte *>(payload.data()));
    }
    return arr;
}

}  // extern "C"
#endif
