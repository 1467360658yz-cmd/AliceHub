#!/usr/bin/env python3
"""Native ASan/UBSan regression tests for Tier 2 Workstream B2:
1. xsystem35 escalayer_modifier.c on-demand JSON + zero-lock idle fast path + wake + shutdown.
2. system3 system3_modifier.cpp on-demand JSON + zero-lock idle fast path + wake + teardown.
3. xsystem35 gfx_video.c event-driven idle condvar wait, timerslack relaxation, and 60 Hz blockers.
4. system3 platform.cpp event-driven idle condvar wait, timerslack transitions, and no SDL_WaitEventTimeout.
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
XSYS35_SRC = REPO_ROOT / "xsystem35" / "src"
SYS3_DIR = REPO_ROOT / "cmake" / "system3"

_PORTABLE_CONFIG_H = """\
#define PACKAGE "xsystem35"
#define VERSION "2.20.0"
#define XSYSTEM35_SDL_VERSION 2
#define DEFAULT_PLAYLIST_PATH "playlist.txt"
"""

_MOCK_JNI_H = """\
#pragma once
#include <stdint.h>
typedef uint8_t jboolean;
typedef int8_t jbyte;
typedef int32_t jint;
typedef int64_t jlong;
typedef int32_t jsize;
typedef float jfloat;
typedef void* jobject;
typedef jobject jclass;
typedef jobject jstring;
typedef jobject jbyteArray;
typedef void* jmethodID;
#define JNI_TRUE 1
#define JNI_FALSE 0
#define JNI_OK 0
#define JNI_EDETACHED (-2)
#define JNI_VERSION_1_6 0x00010006
#define JNIEXPORT
#define JNICALL
#ifdef __cplusplus
struct JNIEnv {
    jsize GetArrayLength(jbyteArray) { return 0; }
    void GetByteArrayRegion(jbyteArray, jsize, jsize, jbyte*) {}
    jbyteArray NewByteArray(jsize) { return nullptr; }
    void SetByteArrayRegion(jbyteArray, jsize, jsize, const jbyte*) {}
    jobject CallStaticObjectMethod(jclass, jmethodID, ...) { return nullptr; }
    void CallStaticVoidMethod(jclass, jmethodID, ...) {}
    jboolean ExceptionCheck() { return 0; }
    void ExceptionClear() {}
    void DeleteLocalRef(jobject) {}
    jint GetJavaVM(struct JavaVM**) { return 0; }
    jobject NewGlobalRef(jobject) { return nullptr; }
    jmethodID GetStaticMethodID(jclass, const char*, const char*) { return nullptr; }
    const char* GetStringUTFChars(jstring, jboolean*) { return ""; }
    void ReleaseStringUTFChars(jstring, const char*) {}
    jstring NewStringUTF(const char*) { return nullptr; }
};
struct JavaVM {
    jint GetEnv(void**, jint) { return 0; }
    jint AttachCurrentThread(JNIEnv**, void*) { return 0; }
    jint DetachCurrentThread() { return 0; }
};
#else
struct JNINativeInterface_;
typedef const struct JNINativeInterface_* JNIEnv;
struct JNIInvokeInterface_;
typedef const struct JNIInvokeInterface_* JavaVM;
struct JNINativeInterface_ {
    jsize (*GetArrayLength)(JNIEnv*, jbyteArray);
    void (*GetByteArrayRegion)(JNIEnv*, jbyteArray, jsize, jsize, jbyte*);
    jbyteArray (*NewByteArray)(JNIEnv*, jsize);
    void (*SetByteArrayRegion)(JNIEnv*, jbyteArray, jsize, jsize, const jbyte*);
    jobject (*CallStaticObjectMethod)(JNIEnv*, jclass, jmethodID, ...);
    void (*CallStaticVoidMethod)(JNIEnv*, jclass, jmethodID, ...);
    jboolean (*ExceptionCheck)(JNIEnv*);
    void (*ExceptionClear)(JNIEnv*);
    void (*DeleteLocalRef)(JNIEnv*, jobject);
    jint (*GetJavaVM)(JNIEnv*, JavaVM**);
    jobject (*NewGlobalRef)(JNIEnv*, jobject);
    jmethodID (*GetStaticMethodID)(JNIEnv*, jclass, const char*, const char*);
    const char* (*GetStringUTFChars)(JNIEnv*, jstring, jboolean*);
    void (*ReleaseStringUTFChars)(JNIEnv*, jstring, const char*);
    jstring (*NewStringUTF)(JNIEnv*, const char*);
};
struct JNIInvokeInterface_ {
    jint (*GetEnv)(JavaVM*, void**, jint);
    jint (*AttachCurrentThread)(JavaVM*, JNIEnv**, void*);
    jint (*DetachCurrentThread)(JavaVM*);
};
#endif
"""


def _pkg_flags(pkg: str, flag: str) -> list[str]:
    out = subprocess.check_output(["pkg-config", flag, pkg], text=True).strip()
    return out.split() if out else []


def _run_env() -> dict[str, str]:
    env = os.environ.copy()
    env.pop("LIBGL_ALWAYS_SOFTWARE", None)
    env["SDL_VIDEODRIVER"] = "offscreen"
    env["SDL_AUDIODRIVER"] = "dummy"
    env["ASAN_OPTIONS"] = "detect_leaks=0"
    return env


class Tier2WorkstreamBRegressions(unittest.TestCase):
    def test_xsystem35_escalayer_modifier_on_demand_json_and_wake_under_asan(self):
        """escalayer_modifier.c: 0 cJSON serializations over 1,000 idle ticks (10s),
        instant fresh JSON + wake on cross-thread live_state, same-thread fast path,
        and clean teardown wakeup on escalayer_modifier_reset(false)."""
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        harness = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "nact.h"
#include "variable.h"
#include "escalayer_modifier.h"
#include "gfx_video.h"

static NACTINFO nact_state;
NACTINFO *nact = &nact_state;
void nact_quit(bool restart) { nact->is_quit = true; nact->restart = restart; }
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }
void sys_error(char *fmt, ...) { (void)fmt; abort(); }
bool ald_exists(DRIFILETYPE type, int no) { (void)type; (void)no; return false; }
dridata *ald_getdata(DRIFILETYPE type, int no) { (void)type; (void)no; return NULL; }
void ald_freedata(dridata *data) { (void)data; }

static atomic_uint fake_ticks = 1000;
static atomic_int ticks_calls = 0;
Uint32 SDL_GetTicks(void) {
    atomic_fetch_add(&ticks_calls, 1);
    return atomic_load(&fake_ticks);
}
char *SDL_getenv(const char *name) { return getenv(name); }

static atomic_int cjson_print_calls = 0;
char *__real_cJSON_PrintUnformatted(const cJSON *item);
char *__wrap_cJSON_PrintUnformatted(const cJSON *item) {
    atomic_fetch_add(&cjson_print_calls, 1);
    return __real_cJSON_PrintUnformatted(item);
}

static atomic_int wake_calls = 0;
void gfx_android_wake_idle(void) {
    atomic_fetch_add(&wake_calls, 1);
}

static int64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

struct reader_result {
    char *json;
    int64_t elapsed_ms;
};

static void *reader_fn(void *arg) {
    struct reader_result *res = (struct reader_result *)arg;
    int64_t t0 = mono_ms();
    res->json = xsystem35_modifier_live_state();
    res->elapsed_ms = mono_ms() - t0;
    return NULL;
}

static void wait_for_wakes(int target, int max_ms) {
    int64_t deadline = mono_ms() + max_ms;
    while (atomic_load(&wake_calls) < target && mono_ms() < deadline) {
        struct timespec req = {0, 200000L}; /* 0.2ms */
        nanosleep(&req, NULL);
    }
    assert(atomic_load(&wake_calls) >= target);
}

int main(void) {
    setenv("XSYSTEM35_MODIFIER_GAME", "escalayer", 1);
    unsetenv("XSYSTEM35_MODIFIER_LOCKS");
    v_init();
    memset(&nact_state, 0, sizeof(nact_state));
    escalayer_modifier_reset(true);

    sysVar[62] = 77;   /* HP */
    sysVar[63] = 120;  /* HPMax */

    /* Warm-up tick completes initial publish once. */
    escalayer_modifier_tick();

    /* 1. 1,000 idle ticks advancing SDL_GetTicks by 10 seconds -> 0 cJSON serializations, 0 SDL_GetTicks calls. */
    int prints_before = atomic_load(&cjson_print_calls);
    int ticks_before = atomic_load(&ticks_calls);
    for (int i = 0; i < 1000; i++) {
        atomic_fetch_add(&fake_ticks, 10);
        escalayer_modifier_tick();
    }
    assert(atomic_load(&cjson_print_calls) == prints_before);
    assert(atomic_load(&ticks_calls) == ticks_before);

    /* 2. Cross-thread reader triggers wake + instant fresh on-demand JSON. */
    sysVar[62] = 95;
    int wakes_before = atomic_load(&wake_calls);
    struct reader_result res1 = {0};
    pthread_t th1;
    assert(pthread_create(&th1, NULL, reader_fn, &res1) == 0);
    wait_for_wakes(wakes_before + 1, 500);
    escalayer_modifier_tick();
    assert(pthread_join(th1, NULL) == 0);
    assert(res1.json != NULL);
    assert(res1.elapsed_ms < 20);
    assert(strstr(res1.json, "\"game\":\"escalayer\"") != NULL);
    assert(strstr(res1.json, "\"hp\":95") != NULL);
    free(res1.json);
    assert(atomic_load(&cjson_print_calls) == prints_before + 1);

    /* Subsequent idle ticks again perform 0 serializations. */
    for (int i = 0; i < 200; i++) {
        atomic_fetch_add(&fake_ticks, 10);
        escalayer_modifier_tick();
    }
    assert(atomic_load(&cjson_print_calls) == prints_before + 1);

    /* 3. Same-thread fast path rebuilds synchronously without waiting 25ms. */
    sysVar[62] = 111;
    int64_t t0 = mono_ms();
    char *same_json = xsystem35_modifier_live_state();
    int64_t same_ms = mono_ms() - t0;
    assert(same_json != NULL);
    assert(same_ms < 10);
    assert(strstr(same_json, "\"hp\":111") != NULL);
    free(same_json);

    /* 4. set_locks / apply_action / sys35_restart_game all notify gfx_android_wake_idle(). */
    int w = atomic_load(&wake_calls);
    xsystem35_modifier_set_locks(1);
    assert(atomic_load(&wake_calls) == w + 1);
    xsystem35_modifier_set_locks(0);
    assert(atomic_load(&wake_calls) == w + 2);
    xsystem35_modifier_apply_action("esc_heal");
    assert(atomic_load(&wake_calls) == w + 3);
    escalayer_modifier_tick();
    w = atomic_load(&wake_calls);
    xsystem35_modifier_apply_action("sys35_restart_game");
    assert(atomic_load(&wake_calls) == w + 1);
    escalayer_modifier_reset(true);
    escalayer_modifier_tick();

    /* 5. Clean teardown wakeup on escalayer_modifier_reset(false) while reader waits. */
    wakes_before = atomic_load(&wake_calls);
    struct reader_result res2 = {0};
    pthread_t th2;
    assert(pthread_create(&th2, NULL, reader_fn, &res2) == 0);
    wait_for_wakes(wakes_before + 1, 500);
    struct timespec pause = {0, 2000000L}; /* 2ms so reader enters cond_timedwait */
    nanosleep(&pause, NULL);
    escalayer_modifier_reset(false);
    assert(pthread_join(th2, NULL) == 0);
    assert(res2.json != NULL);
    assert(res2.elapsed_ms < 18);
    assert(strcmp(res2.json, "{}") == 0);
    free(res2.json);

    unsetenv("XSYSTEM35_MODIFIER_GAME");
    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="tier2_esc_mod_") as tmp:
            tmp_path = Path(tmp)
            cfg_dir = tmp_path / "cfg"
            cfg_dir.mkdir()
            (cfg_dir / "config.h").write_text(_PORTABLE_CONFIG_H, encoding="utf-8")
            src = tmp_path / "harness.c"
            src.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_esc_mod"
            cmd = [
                os.environ.get("CC", "cc"),
                "-std=gnu11",
                "-Wall",
                "-Wno-pointer-sign",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{cfg_dir}",
                f"-I{XSYS35_SRC}",
                *sdl_cflags,
                str(src),
                str(XSYS35_SRC / "escalayer_modifier.c"),
                str(XSYS35_SRC / "variable.c"),
                str(XSYS35_SRC / "utfsjis.c"),
                str(XSYS35_SRC / "cJSON.c"),
                "-Wl,--wrap=cJSON_PrintUnformatted",
                "-pthread",
                "-lm",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")

    def test_system3_modifier_on_demand_json_and_wake_under_asan(self):
        """cmake/system3/system3_modifier.cpp: 0 JSON serializations across 10s of idle ticks,
        on-demand cross-thread response + wake notification, same-thread fast path,
        and clean teardown wakeup on system3_modifier_reset(nullptr)."""
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        mock_ags_h = r"""
#pragma once
class AGS {
public:
    bool save_screenshot(const char *) { return true; }
};
"""
        mock_nact_h = r"""
#pragma once
#include <atomic>
#include <cstdint>
#include <SDL.h>

class AGS;
constexpr int MAX_VAR = 768;
constexpr int NACT_RESTART = -2;

struct GameId {
    enum Id { UNKNOWN = 0, RANCE41, RANCE42, GAKUEN_KING };
    Id id = RANCE41;
    bool is(Id other) const { return id == other; }
};

class NACT {
public:
    GameId game_id;
    AGS *ags = nullptr;
    uint16_t var[MAX_VAR] = {};
    int scenario_page = 0;
    int quit_code = 0;
    mutable std::atomic<int> get_var_calls{0};

    uint16_t get_var(int index) const {
        get_var_calls.fetch_add(1, std::memory_order_relaxed);
        return var[index];
    }
    void set_var(int index, uint16_t value) { var[index] = value; }
    int get_scenario_page() const { return scenario_page; }
    void quit(int code) { quit_code = code; }
};
"""
        harness = r"""
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "ags.h"
#include "nact.h"
#include "system3_modifier.h"

static std::atomic<Uint32> g_fake_ticks{1000};
static std::atomic<int> g_ticks_calls{0};
static std::atomic<int> g_wake_calls{0};

extern "C" {
Uint32 SDL_GetTicks(void) {
    g_ticks_calls.fetch_add(1, std::memory_order_relaxed);
    return g_fake_ticks.load(std::memory_order_relaxed);
}
char *SDL_getenv(const char *name) {
    return std::getenv(name);
}
void alicehub_sys3_wake_idle(void) {
    g_wake_calls.fetch_add(1, std::memory_order_acq_rel);
}
}

static void wait_for_wakes(int target, int max_ms) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(max_ms);
    while (g_wake_calls.load(std::memory_order_acquire) < target &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    assert(g_wake_calls.load(std::memory_order_acquire) >= target);
}

int main() {
    unsetenv("ALICEHUB_SYS3_MODIFIER_LOCKS");
    unsetenv("XSYSTEM35_MODIFIER_LOCKS");

    AGS ags;
    NACT nact;
    nact.ags = &ags;
    nact.game_id.id = GameId::RANCE41;
    nact.set_var(316, 1);   /* active */
    nact.set_var(320, 42);  /* hp */
    nact.set_var(321, 100); /* hpMax */

    system3_modifier_reset(&nact);

    /* 1. 1,000 idle ticks advancing SDL_GetTicks by 10 seconds -> 0 JSON serializations, 0 SDL_GetTicks calls. */
    const int reads_before = nact.get_var_calls.load();
    const int ticks_before = g_ticks_calls.load();
    for (int i = 0; i < 1000; ++i) {
        g_fake_ticks.fetch_add(10);
        system3_modifier_tick(&nact);
    }
    assert(nact.get_var_calls.load() == reads_before);
    assert(g_ticks_calls.load() == ticks_before);

    /* 2. Cross-thread reader triggers wake + fresh on-demand JSON. */
    nact.set_var(320, 88);
    int wakes_before = g_wake_calls.load();
    std::string reader_json;
    long long reader_ms = -1;
    std::thread reader([&] {
        auto t0 = std::chrono::steady_clock::now();
        reader_json = system3_modifier_get_live_state_json();
        reader_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0).count();
    });
    wait_for_wakes(wakes_before + 1, 500);
    system3_modifier_tick(&nact);
    reader.join();
    assert(reader_ms >= 0 && reader_ms < 20);
    assert(reader_json.find("\"game\":\"rance41\"") != std::string::npos);
    assert(reader_json.find("\"hp\":88") != std::string::npos);
    assert(nact.get_var_calls.load() > reads_before);

    /* Subsequent idle ticks return to zero work & zero serializations. */
    const int reads_after_query = nact.get_var_calls.load();
    for (int i = 0; i < 200; ++i) {
        g_fake_ticks.fetch_add(10);
        system3_modifier_tick(&nact);
    }
    assert(nact.get_var_calls.load() == reads_after_query);

    /* 3. Same-thread fast path builds synchronously with no 25ms stall. */
    nact.set_var(320, 99);
    auto t0 = std::chrono::steady_clock::now();
    std::string same_json = system3_modifier_get_live_state_json();
    auto same_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    assert(same_ms < 10);
    assert(same_json.find("\"hp\":99") != std::string::npos);

    /* 4. set_game_locks / apply_action / request_restart trigger wake notifications. */
    int w = g_wake_calls.load();
    system3_modifier_set_game_locks("rance41", 1);
    assert(g_wake_calls.load() == w + 1);
    system3_modifier_set_game_locks("rance41", 0);
    assert(g_wake_calls.load() == w + 2);
    system3_modifier_apply_action("r41_heal");
    assert(g_wake_calls.load() == w + 3);
    system3_modifier_tick(&nact);
    w = g_wake_calls.load();
    system3_modifier_request_restart();
    assert(g_wake_calls.load() == w + 1);
    system3_modifier_reset(&nact);
    /* Quit action uses the deferred tick path and calls NACT::quit(0). */
    nact.quit_code = -99;
    system3_modifier_apply_action("sys3_quit_game");
    system3_modifier_tick(&nact);
    assert(nact.quit_code == 0);

    /* 5. Clean teardown wakeup on system3_modifier_reset(nullptr). */
    wakes_before = g_wake_calls.load();
    std::string td_json;
    long long td_ms = -1;
    std::thread reader2([&] {
        auto s0 = std::chrono::steady_clock::now();
        td_json = system3_modifier_get_live_state_json();
        td_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - s0).count();
    });
    wait_for_wakes(wakes_before + 1, 500);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    system3_modifier_reset(nullptr);
    reader2.join();
    assert(td_ms >= 0 && td_ms < 18);
    assert(td_json == "{}");

    std::puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="tier2_sys3_mod_") as tmp:
            tmp_path = Path(tmp)
            mock_inc = tmp_path / "mock"
            mock_inc.mkdir()
            (mock_inc / "ags.h").write_text(mock_ags_h, encoding="utf-8")
            (mock_inc / "nact.h").write_text(mock_nact_h, encoding="utf-8")
            src = tmp_path / "harness.cpp"
            src.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_sys3_mod"
            cmd = [
                os.environ.get("CXX", "c++"),
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{mock_inc}",
                f"-I{SYS3_DIR}",
                *sdl_cflags,
                str(src),
                str(SYS3_DIR / "system3_modifier.cpp"),
                "-pthread",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")

    def test_xsystem35_idle_waiter_condvar_wakeup_and_60hz_blockers(self):
        """xsystem35 gfx_video.c: immediate condvar wakeup (<10ms) via gfx_android_wake_idle()
        and SDL_AddEventWatch during 50ms idle wait; stays at 60Hz and 50us slack when
        is_va_animation, muscd_is_fading(), event_has_pending_touch_timers(),
        alicehub_has_active_continuous_input(), or msg_hasPendingAsyncInjectSwap() is active;
        accumulates deep-idle sleep into s_frame_sleep_ns and relaxes timerslack to 4ms/10ms."""
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        sdl_libs = _pkg_flags("sdl2", "--libs")
        harness = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>

static unsigned long spy_last_timerslack = 0;
static int spy_prctl_calls = 0;
static int spy_prctl(int option, ...) {
    va_list ap;
    va_start(ap, option);
    unsigned long arg2 = va_arg(ap, unsigned long);
    va_end(ap);
    if (option == PR_SET_TIMERSLACK) {
        spy_last_timerslack = arg2;
        spy_prctl_calls++;
    }
    return 0;
}
#define prctl spy_prctl

#include "gfx_video.c"

NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;

static bool mock_muscd_fading = false;
static bool mock_touch_timers = false;
static bool mock_continuous_input = false;
static bool mock_async_swap = false;

bool muscd_is_fading(void) { return mock_muscd_fading; }
bool event_has_pending_touch_timers(void) { return mock_touch_timers; }
bool alicehub_has_active_continuous_input(void) { return mock_continuous_input; }
bool msg_hasPendingAsyncInjectSwap(void) { return mock_async_swap; }

void sys_error(char *format, ...) { (void)format; abort(); }
void sys_message(int lv, char *format, ...) { (void)lv; (void)format; }
void image_setdepth(int d) { (void)d; }
void gfx_invalidateStaging(void) {}
void gfx_resetDrawState(void) {}
void gfx_requestRedraw(void) {}
void gfx_updateAll(SDL_Rect *r) { (void)r; }

static void *wake_after_2ms(void *arg) {
    (void)arg;
    struct timespec ts = {0, 2000000L}; /* 2ms */
    nanosleep(&ts, NULL);
    gfx_android_wake_idle();
    return NULL;
}

static void *push_sdl_event_after_2ms(void *arg) {
    (void)arg;
    struct timespec ts = {0, 2000000L}; /* 2ms */
    nanosleep(&ts, NULL);
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_USEREVENT;
    SDL_PushEvent(&ev);
    return NULL;
}

int main(void) {
    assert(SDL_Init(SDL_INIT_EVENTS) == 0);
    memset(&nact_storage, 0, sizeof(nact_storage));

    android_perf_pacing_init();
    assert(spy_last_timerslack == 50000UL);
    assert(s_idle_event_watch_registered);

    /* 1. First 3 consecutive idle waits stay at 60Hz with 50us timerslack. */
    s_idle_pacer.last_end_ns = android_monotonic_ns();
    for (int i = 0; i < 3; i++) {
        gfx_android_wait_idle();
        assert(spy_last_timerslack == 50000UL);
        assert(s_idle_pacer.last_end_ns != 0);
    }
    assert(s_consecutive_idle_waits == 3);

    /* 2. 4th idle wait with no blockers enters deep idle: 4ms slack, ~50ms wait, sleep tracked in s_frame_sleep_ns. */
    s_frame_sleep_ns = 0;
    int64_t t0 = android_monotonic_ns();
    gfx_android_wait_idle();
    int64_t dt_ms = (android_monotonic_ns() - t0) / 1000000LL;
    assert(spy_last_timerslack == 4000000UL);
    assert(s_idle_pacer.last_end_ns == 0);
    assert(dt_ms >= 35);
    assert(s_frame_sleep_ns >= 35000000LL);

    /* Transition-gated prctl: second deep idle wait must not call prctl again. */
    int prctl_before = spy_prctl_calls;
    pthread_t th1;
    assert(pthread_create(&th1, NULL, wake_after_2ms, NULL) == 0);
    t0 = android_monotonic_ns();
    gfx_android_wait_idle();
    dt_ms = (android_monotonic_ns() - t0) / 1000000LL;
    assert(pthread_join(th1, NULL) == 0);
    assert(spy_prctl_calls == prctl_before);
    assert(dt_ms < 10); /* Immediate condvar wakeup via gfx_android_wake_idle() */

    /* 3. Immediate wakeup (<10ms) via SDL_PushEvent -> SDL_AddEventWatch. */
    pthread_t th2;
    assert(pthread_create(&th2, NULL, push_sdl_event_after_2ms, NULL) == 0);
    t0 = android_monotonic_ns();
    gfx_android_wait_idle();
    dt_ms = (android_monotonic_ns() - t0) / 1000000LL;
    assert(pthread_join(th2, NULL) == 0);
    assert(dt_ms < 10);
    SDL_Event drain;
    while (SDL_PollEvent(&drain)) {}
    /* Consume any pending wake flag left by SDL_PushEvent before testing blockers. */
    pthread_mutex_lock(&s_idle_mutex);
    s_idle_wake_pending = false;
    pthread_mutex_unlock(&s_idle_mutex);

    /* 4. Every active-state blocker forces 60Hz cadence + restores 50us slack even when s_consecutive_idle_waits >= 4. */
    bool *blockers[] = {
        &nact->is_va_animation,
        &mock_muscd_fading,
        &mock_touch_timers,
        &mock_continuous_input,
        &mock_async_swap,
    };
    for (size_t b = 0; b < sizeof(blockers) / sizeof(blockers[0]); b++) {
        /* Re-enter relaxed slack first to verify blocker restores 50us. */
        s_consecutive_idle_waits = 10;
        android_set_timerslack_ns(4000000UL);
        assert(spy_last_timerslack == 4000000UL);

        *blockers[b] = true;
        s_idle_pacer.last_end_ns = android_monotonic_ns();
        t0 = android_monotonic_ns();
        gfx_android_wait_idle();
        dt_ms = (android_monotonic_ns() - t0) / 1000000LL;
        assert(spy_last_timerslack == 50000UL);
        assert(s_idle_pacer.last_end_ns != 0);
        assert(dt_ms < 35);
        *blockers[b] = false;
    }

    /* 5. gfx_android_wait_translating wakes immediately on gfx_android_wake_idle(). */
    pthread_t th3;
    assert(pthread_create(&th3, NULL, wake_after_2ms, NULL) == 0);
    t0 = android_monotonic_ns();
    gfx_android_wait_translating(50);
    dt_ms = (android_monotonic_ns() - t0) / 1000000LL;
    assert(pthread_join(th3, NULL) == 0);
    assert(dt_ms < 10);

    /* 6. Background/foreground timerslack transitions (10ms -> 50us) and post-present reset. */
    gfx_android_on_background();
    assert(spy_last_timerslack == 10000000UL);
    assert(s_consecutive_idle_waits == 0);
    gfx_android_on_foreground();
    assert(spy_last_timerslack == 50000UL);

    s_consecutive_idle_waits = 10;
    android_set_timerslack_ns(4000000UL);
    gfx_android_post_present_wait();
    assert(s_consecutive_idle_waits == 0);
    assert(spy_last_timerslack == 50000UL);

    android_perf_pacing_fini();
    assert(!s_idle_event_watch_registered);
    SDL_Quit();
    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="tier2_x35_idle_") as tmp:
            tmp_path = Path(tmp)
            cfg_dir = tmp_path / "cfg"
            cfg_dir.mkdir()
            (cfg_dir / "config.h").write_text(_PORTABLE_CONFIG_H, encoding="utf-8")
            (cfg_dir / "jni.h").write_text(_MOCK_JNI_H, encoding="utf-8")
            src = tmp_path / "harness.c"
            src.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_x35_idle"
            cmd = [
                os.environ.get("CC", "cc"),
                "-std=gnu11",
                "-Wall",
                "-Wno-pointer-sign",
                "-Wno-unused-function",
                "-D__ANDROID__",
                "-DSDL_MAIN_HANDLED",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{cfg_dir}",
                f"-I{XSYS35_SRC}",
                *sdl_cflags,
                str(src),
                *sdl_libs,
                "-ldl",
                "-pthread",
                "-lz",
                "-lm",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")

    def test_system3_platform_idle_waiter_timerslack_and_no_sdl_wait_event_timeout(self):
        """system3 platform.cpp: immediate condvar wakeup (<15ms) via alicehub_sys3_wake_idle()
        and SDL_PushEvent event watch, transition-gated timerslack modes, and zero uses of
        SDL_WaitEventTimeout across xsystem35 & system3."""
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        sdl_libs = _pkg_flags("sdl2", "--libs")
        harness = r"""
#include <cassert>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <sys/prctl.h>
#include <thread>

static unsigned long spy_last_slack = 0;
static int spy_prctl_calls = 0;
static int spy_prctl(int option, ...) {
    va_list ap;
    va_start(ap, option);
    unsigned long arg2 = va_arg(ap, unsigned long);
    va_end(ap);
    if (option == PR_SET_TIMERSLACK) {
        spy_last_slack = arg2;
        spy_prctl_calls++;
    }
    return 0;
}
#define prctl spy_prctl

extern "C" void system3_drain_stale_taps_after_wait(void) {}
#include "platform.cpp"

int main() {
    assert(SDL_Init(SDL_INIT_EVENTS) == 0);
    sys3_reinstall_idle_event_watch();

    /* 1. Timerslack transitions (active 50us -> idle 4ms -> background 10ms -> foreground 50us). */
    alicehub_sys3_set_timerslack_mode(0);
    assert(spy_last_slack == 50000UL);
    int calls = spy_prctl_calls;
    alicehub_sys3_set_timerslack_mode(0);
    assert(spy_prctl_calls == calls); /* transition-gated */

    alicehub_sys3_set_timerslack_mode(1);
    assert(spy_last_slack == 4000000UL);

    alicehub_sys3_on_background(true);
    assert(spy_last_slack == 10000000UL);
    /* Active/idle hints while backgrounded must not drop slack from 10ms. */
    alicehub_sys3_set_timerslack_mode(1);
    assert(spy_last_slack == 10000000UL);
    alicehub_sys3_on_background(false);
    assert(spy_last_slack == 50000UL);

    /* Consume pending wake from background notification. */
    alicehub_sys3_idle_wait_ms(1);

    /* 2. Immediate wakeup (<15ms) via alicehub_sys3_wake_idle(). */
    std::thread t1([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        alicehub_sys3_wake_idle();
    });
    auto s0 = std::chrono::steady_clock::now();
    alicehub_sys3_idle_wait_ms(50);
    auto dt1 = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - s0).count();
    t1.join();
    assert(dt1 < 10);

    /* 3. Immediate wakeup (<10ms) via SDL_PushEvent -> SDL_AddEventWatch. */
    std::thread t2([] {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        SDL_Event ev;
        std::memset(&ev, 0, sizeof(ev));
        ev.type = SDL_USEREVENT;
        SDL_PushEvent(&ev);
    });
    s0 = std::chrono::steady_clock::now();
    alicehub_sys3_idle_wait_ms(50);
    auto dt2 = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - s0).count();
    t2.join();
    assert(dt2 < 10);

    SDL_Quit();
    std::puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="tier2_sys3_idle_") as tmp:
            tmp_path = Path(tmp)
            inc_dir = tmp_path / "inc"
            inc_dir.mkdir()
            (inc_dir / "jni.h").write_text(_MOCK_JNI_H, encoding="utf-8")
            src = tmp_path / "harness.cpp"
            src.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_sys3_idle"
            cmd = [
                os.environ.get("CXX", "c++"),
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Wno-unused-parameter",
                "-Wno-unused-function",
                "-D__ANDROID__",
                "-DSDL_MAIN_HANDLED",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{inc_dir}",
                f"-I{SYS3_DIR}",
                *sdl_cflags,
                str(src),
                *sdl_libs,
                "-pthread",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")

        # Static guard: NEVER use SDL_WaitEventTimeout (1,000Hz SDL_Delay(1) busy loop on Android SDL2 2.30.9).
        for path in [
            XSYS35_SRC / "gfx_video.c",
            XSYS35_SRC / "event.c",
            XSYS35_SRC / "message.c",
            XSYS35_SRC / "alicehub_bridge.c",
            XSYS35_SRC / "escalayer_modifier.c",
            SYS3_DIR / "platform.cpp",
            SYS3_DIR / "CMakeLists.txt",
            SYS3_DIR / "system3_modifier.cpp",
        ]:
            text = path.read_text(encoding="utf-8")
            self.assertNotIn("SDL_WaitEventTimeout", text, f"Forbidden SDL_WaitEventTimeout in {path}")

    def test_xsystem35_real_blockers_and_producer_wakes_under_asan(self):
        """Verify real muscd_is_fading(), alicehub_has_active_continuous_input(),
        and volume_set_user_overrides() / bridge wake notifications under ASan."""
        sdl_cflags = _pkg_flags("sdl2", "--cflags")
        harness = r"""
#include <assert.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <jni.h>

#include "sdl_compat.h"
#include "nact.h"
#include "alicehub_bridge.h"
#include "music_cdrom.h"
#include "music_private.h"
#include "volume.h"
#include "gfx_video.h"

static NACTINFO nact_storage;
NACTINFO *nact = &nact_storage;
struct _musprvdat musprv;

static atomic_int g_wakes = 0;
void gfx_android_wake_idle(void) { atomic_fetch_add(&g_wakes, 1); }
void gfx_android_wait_translating(uint32_t ms) { (void)ms; }

/* Stubs for music_cdrom.c & alicehub_bridge.c */
static bool cd_avail = true;
static bool cd_init_fn(char *dev) { (void)dev; return true; }
static void cd_exit_fn(void) {}
static void cd_reset_fn(void) {}
static bool cd_start_fn(int trk, int loop) { (void)trk; (void)loop; return true; }
static void cd_stop_fn(void) {}
static bool cd_getpos_fn(cd_time *info) { info->t = 1; info->m = 0; info->s = 1; info->f = 0; return true; }
static bool cd_is_avail_fn(void) { return cd_avail; }
static void cd_set_vol_fn(int v) { (void)v; }
cdromdevice_t cdrom_mp3 = {
    .init = cd_init_fn, .exit = cd_exit_fn, .reset = cd_reset_fn,
    .start = cd_start_fn, .stop = cd_stop_fn, .getpos = cd_getpos_fn,
    .is_available = cd_is_avail_fn, .set_volume = cd_set_vol_fn,
};
cdromdevice_t cdrom_bgm = {
    .init = cd_init_fn, .exit = cd_exit_fn, .reset = cd_reset_fn,
    .start = cd_start_fn, .stop = cd_stop_fn, .getpos = cd_getpos_fn,
    .is_available = cd_is_avail_fn, .set_volume = cd_set_vol_fn,
};
int ald_get_maxno(DRIFILETYPE type) { (void)type; return 0; }
bool musbgm_init(DRIFILETYPE type, int base) { (void)type; (void)base; return true; }
Uint32 SDL_GetTicks(void) { return 1000; }
void SDL_Delay(Uint32 ms) { (void)ms; }
void SDL_PumpEvents(void) {}
void SDL_GetWindowSize(SDL_Window *w, int *ww, int *wh) { (void)w; *ww = 640; *wh = 480; }
int SDL_AndroidSendMessage(Uint32 cmd, int param) { (void)cmd; (void)param; return 0; }
char *SDL_getenv(const char *name) { return getenv(name); }
SDL_Window *gfx_getWindow(void) { return NULL; }
void gfx_getViewSize(int *w, int *h) { *w = 640; *h = 480; }
SDL_Rect gfx_viewToWindowRect(SDL_Rect r) { return r; }
uint64_t gfx_android_get_rendered_frame_count(void) { return 0; }
int font_user_font_status(void) { return 0; }
void texthook_android_set_capture_enabled(bool e) { (void)e; }
uint8_t *texthook_android_poll_captured(int64_t s, size_t *l) { (void)s; *l = 0; return NULL; }
bool sys_is_quit_requested(void) { return false; }
void event_drain_stale_input_after_wait(void) {}
int sys_set_game_speed_percent(int p) { return p; }
int sys_get_game_speed_percent(void) { return 100; }
void event_inject_mouse_motion(int x, int y) { (void)x; (void)y; }
void event_inject_mouse_button(int b, bool p, int x, int y) { (void)b; (void)p; (void)x; (void)y; }
void event_inject_mouse_wheel(int d) { (void)d; }
void event_inject_rawkey(int k, bool p) { (void)k; (void)p; }
void event_inject_joy_mask(int m, bool p) { (void)m; (void)p; }
void msgskip_activate(bool e) { (void)e; }
void escalayer_modifier_tick(void) {}
char *xsystem35_modifier_live_state(void) { return strdup("{}"); }
void xsystem35_modifier_set_locks(int m) { (void)m; }
int xsystem35_modifier_get_locks(void) { return 0; }
void xsystem35_modifier_apply_action(const char *a) { (void)a; }
const char *xsystem35_modifier_current_game(void) { return ""; }
void xsystem35_set_font_scale(int p) { (void)p; }
int xsystem35_get_font_scale(void) { return 100; }
static int g_letter_spacing = 100, g_line_spacing = 100;
static bool g_overflow_guard = true;
void font_set_user_letter_spacing(int p) { g_letter_spacing = p; }
int font_get_user_letter_spacing(void) { return g_letter_spacing; }
void font_set_user_line_spacing(int p) { g_line_spacing = p; }
int font_get_user_line_spacing(void) { return g_line_spacing; }
void font_set_overflow_guard_enabled(bool e) { g_overflow_guard = e; }
bool font_overflow_guard_enabled(void) { return g_overflow_guard; }
void xsystem35_reload_upscaler(void) {}
bool mus_vol_set_valance(int *vols, int num) { (void)vols; (void)num; return true; }
bool sys_isCharacterEncodingLocked(void) { return true; }
void sys_setDefaultCharacterEncoding(CharacterEncoding e, bool l) { (void)e; (void)l; }
bool cjk_looks_like_gbk(const uint8_t *s) { (void)s; return false; }
void cjk_score_sample(const uint8_t *s, int *a, int *b, int *c) { (void)s; *a = *b = *c = 0; }
char *codeconv(CharacterEncoding d, CharacterEncoding s, const char *str) { (void)d; (void)s; return strdup(str ? str : ""); }
void sys_message(int lv, char *fmt, ...) { (void)lv; (void)fmt; }
const char *builtin_gettext(const char *s) { return s; }
#include "modal.h"
mu_Rect mu_rect(int x, int y, int w, int h) { return (mu_Rect){x, y, w, h}; }
bool modal_default_handler(const union SDL_Event *e, modal *m) { (void)e; (void)m; return false; }
void modal_run(modal *m) { (void)m; }
mu_Rect modal_centered_rect(int w, int h) { return mu_rect(0, 0, w, h); }
void mu_push_id(mu_Context *c, const void *d, int s) { (void)c; (void)d; (void)s; }
void mu_pop_id(mu_Context *c) { (void)c; }
void mu_layout_row(mu_Context *c, int i, const int *w, int h) { (void)c; (void)i; (void)w; (void)h; }
mu_Rect mu_layout_next(mu_Context *c) { (void)c; return mu_rect(0, 0, 0, 0); }
void mu_label(mu_Context *c, const char *t) { (void)c; (void)t; }
int mu_slider_ex(mu_Context *c, mu_Real *v, mu_Real l, mu_Real h, mu_Real s, const char *f, int o) { (void)c; (void)v; (void)l; (void)h; (void)s; (void)f; (void)o; return 0; }
int mu_checkbox(mu_Context *c, const char *l, int *s) { (void)c; (void)l; (void)s; return 0; }
int mu_button_ex(mu_Context *c, const char *l, int i, int o) { (void)c; (void)l; (void)i; (void)o; return 0; }
int mu_begin_window_ex(mu_Context *c, const char *t, mu_Rect r, int o) { (void)c; (void)t; (void)r; (void)o; return 0; }
void mu_end_window(mu_Context *c) { (void)c; }

extern void xsystem35_set_virtual_stick(int stickId, float x, float y);
extern void xsystem35_set_virtual_dpad(int stickMode, bool left, bool right, bool up, bool down);
extern void xsystem35_set_virtual_button(int slotId, int actionType, int code, int code2, bool toggleMode, bool pressed);
extern void xsystem35_clear_virtual_inputs(void);
extern void Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetCtrlSkip(JNIEnv *, jclass, jboolean);
extern void Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetUiScale(JNIEnv *, jclass, jint, jint);
extern void Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLetterSpacing(JNIEnv *, jclass, jint);
extern void Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLineSpacing(JNIEnv *, jclass, jint);
extern void Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetOverflowGuard(JNIEnv *, jclass, jboolean);
extern void Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(JNIEnv *, jclass);

int main(void) {
    /* 1. muscd_is_fading() reflects cd_fade.active without side effects */
    assert(muscd_init());
    assert(!muscd_is_fading());
    assert(muscd_start(1, 0));
    assert(muscd_fadestart(500, 0, 0));
    assert(muscd_is_fading());
    muscd_fadestop();
    assert(!muscd_is_fading());
    muscd_exit();

    /* 2. volume_set_user_overrides() wakes idle */
    int w = atomic_load(&g_wakes);
    volume_set_user_overrides(80, 90, 100, 100, 0);
    assert(atomic_load(&g_wakes) == w + 1);

    /* 3. alicehub_has_active_continuous_input() + bridge wakes */
    alicehub_bridge_reset();
    assert(!alicehub_has_active_continuous_input());

    w = atomic_load(&g_wakes);
    xsystem35_set_virtual_stick(0, 0.5f, 0.0f);
    assert(atomic_load(&g_wakes) == w + 1);
    assert(alicehub_has_active_continuous_input());
    xsystem35_set_virtual_stick(0, 0.0f, 0.0f);
    assert(!alicehub_has_active_continuous_input());

    w = atomic_load(&g_wakes);
    xsystem35_set_virtual_dpad(1, true, false, false, false);
    assert(atomic_load(&g_wakes) == w + 1);
    assert(alicehub_has_active_continuous_input());
    xsystem35_clear_virtual_inputs();
    assert(!alicehub_has_active_continuous_input());

    w = atomic_load(&g_wakes);
    xsystem35_set_virtual_button(0, 1, 13, 0, false, true);
    assert(atomic_load(&g_wakes) == w + 1);
    assert(alicehub_has_active_continuous_input());
    xsystem35_clear_virtual_inputs();
    assert(!alicehub_has_active_continuous_input());

    w = atomic_load(&g_wakes);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetCtrlSkip(NULL, NULL, JNI_TRUE);
    assert(atomic_load(&g_wakes) == w + 1);
    assert(alicehub_has_active_continuous_input());
    alicehub_pump_events();
    assert(alicehub_has_active_continuous_input());
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetCtrlSkip(NULL, NULL, JNI_FALSE);
    alicehub_pump_events();
    assert(!alicehub_has_active_continuous_input());

    w = atomic_load(&g_wakes);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetUiScale(NULL, NULL, 120, 100);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeReloadUpscaler(NULL, NULL);
    assert(atomic_load(&g_wakes) == w + 2);

    w = atomic_load(&g_wakes);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLetterSpacing(NULL, NULL, 115);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetLineSpacing(NULL, NULL, 125);
    Java_io_github_kichikuou_xsystem4_GameModifierBridge_nativeSetOverflowGuard(NULL, NULL, JNI_FALSE);
    assert(atomic_load(&g_wakes) == w + 3);
    assert(g_letter_spacing == 115 && g_line_spacing == 125 && !g_overflow_guard);

    puts("OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory(prefix="tier2_x35_prod_") as tmp:
            tmp_path = Path(tmp)
            cfg_dir = tmp_path / "cfg"
            cfg_dir.mkdir()
            (cfg_dir / "config.h").write_text(_PORTABLE_CONFIG_H, encoding="utf-8")
            (cfg_dir / "jni.h").write_text(_MOCK_JNI_H, encoding="utf-8")
            src = tmp_path / "harness.c"
            src.write_text(harness, encoding="utf-8")
            exe = tmp_path / "test_x35_prod"
            cmd = [
                os.environ.get("CC", "cc"),
                "-std=gnu11",
                "-Wall",
                "-Wno-pointer-sign",
                "-D__ANDROID__",
                "-DSDL_MAIN_HANDLED",
                "-fsanitize=address,undefined",
                "-fno-omit-frame-pointer",
                "-pthread",
                f"-I{cfg_dir}",
                f"-I{XSYS35_SRC}",
                *sdl_cflags,
                str(src),
                str(XSYS35_SRC / "music_cdrom.c"),
                str(XSYS35_SRC / "volume.c"),
                str(XSYS35_SRC / "alicehub_bridge.c"),
                str(XSYS35_SRC / "cJSON.c"),
                "-pthread",
                "-lm",
                "-o",
                str(exe),
            ]
            res = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(res.returncode, 0, f"compile failed:\n{res.stderr}")
            run = subprocess.run([str(exe)], capture_output=True, text=True, env=_run_env(), timeout=20)
            self.assertEqual(run.returncode, 0, f"run failed:\n{run.stdout}\n{run.stderr}")
            self.assertEqual(run.stdout.strip(), "OK")


if __name__ == "__main__":
    unittest.main()
