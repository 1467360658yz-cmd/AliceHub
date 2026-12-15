"""Compile the shipping Android frame limiter with a deterministic monotonic clock."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]

HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <time.h>
#include <stdint.h>
static int64_t now, jitter;
static unsigned calls, interrupt_next;
static int fake_clock(clockid_t clock, struct timespec *out) {
    assert(clock == CLOCK_MONOTONIC);
    out->tv_sec = now / 1000000000LL;
    out->tv_nsec = now % 1000000000LL;
    return 0;
}
static int fake_sleep(clockid_t clock, int flags, const struct timespec *ts, struct timespec *unused) {
    assert(clock == CLOCK_MONOTONIC && flags == TIMER_ABSTIME && unused == NULL);
    ++calls;
    if (interrupt_next) {
        interrupt_next = 0;
        return EINTR;
    }
    int64_t deadline = ts->tv_sec * 1000000000LL + ts->tv_nsec;
    assert(deadline > now);
    now = deadline + jitter;
    return 0;
}
#define clock_gettime fake_clock
#define clock_nanosleep fake_sleep
#include "frame_pacer.h"

static void test_rate(const char *s, int fps) {
    struct android_frame_pacer p;
    frame_pacer_init(&p, s);
    assert(p.fps == fps);
    const int64_t period = (1000000000LL + fps / 2) / fps;
    assert(p.period_ns == period);
    now = 1987654321LL;
    const int64_t initial = now;
    calls = 0;
    assert(frame_pacer_wait(&p, now) == initial && calls == 0);
    interrupt_next = 1;
    jitter = 120000;
    for (int i = 1; i <= 10 * fps; i++) {
        now += (i % 3 + 1) * 1000000LL;
        int64_t end = frame_pacer_wait(&p, now);
        assert(end == initial + period * i + jitter);
        assert(p.last_end_ns == end - jitter);
    }
    assert(calls == (unsigned)(10 * fps + 1));
    unsigned before = calls;
    // A swap that blocked for more than the budget must not cost another period.
    now += period + 5000000;
    assert(frame_pacer_wait(&p, now) == now && calls == before);
    assert(p.last_end_ns == now);
    now += 2000000000LL;
    frame_pacer_wait(&p, now);
    assert(calls == before && p.last_end_ns == now);
    frame_pacer_wait(&p, 0);
    assert(p.last_end_ns == 0 && calls == before);
}
int main(void) {
    test_rate("30", 30);
    test_rate("60", 60);
    test_rate("90", 90);
    test_rate("120", 120);
    test_rate("144", 144);
    test_rate(NULL, 60);
    test_rate("0", 60);
    test_rate("120fps", 60);
    assert(!frame_pacer_vsync("0", true) && !frame_pacer_vsync("off", true));
    assert(frame_pacer_vsync("1", false) && frame_pacer_vsync("on", false));
    assert(!frame_pacer_vsync(NULL, false) && frame_pacer_vsync("auto", true));

    struct android_frame_pacer p;
    // A blocking VSync swap already covers the whole period. Pacing it
    // again before submission or after completion can halve the frame rate.
    frame_pacer_init(&p, "60");
    jitter = 0;
    calls = 0;
    p.last_end_ns = now;
    now += 3000000LL;
    frame_pacer_before_swap(&p, true);
    assert(calls == 0);
    now = p.last_end_ns + p.period_ns;
    assert(frame_pacer_after_swap(&p, true, now) == now && calls == 0);
    // A short VSync swap only waits for the remainder.
    int64_t target = now + p.period_ns;
    now += 4000000LL;
    frame_pacer_before_swap(&p, true);
    now += 1000000LL;
    assert(frame_pacer_after_swap(&p, true, now) == target && calls == 1);

    frame_pacer_init(&p, "60");
    assert(frame_pacer_presentation(&p, 120, now) == 0);
    p.last_end_ns = now;
    for (int hz = 0; hz <= 119; hz++)
        assert(frame_pacer_presentation(&p, hz, now) == 0);
    int64_t hint = frame_pacer_presentation(&p, 120, now);
    assert(hint > now + 8333333 && hint < now + p.period_ns);
    assert(frame_pacer_presentation(&p, 120, hint) == 0);
    frame_pacer_init(&p, "120");
    p.last_end_ns = now;
    assert(frame_pacer_presentation(&p, 120, now) == 0);
    return 0;
}
"""


class AndroidFramePacerTests(unittest.TestCase):
    def test_clock_and_presentation_timing(self):
        for compiler, std in [(os.getenv("CC", "cc"), "c11"), (os.getenv("CXX", "c++"), "c++11")]:
            with self.subTest(std=std), tempfile.TemporaryDirectory() as tmp:
                source = Path(tmp) / ("test.cpp" if "++" in std else "test.c")
                source.write_text(HARNESS)
                binary = Path(tmp) / "frame-pacer"
                subprocess.run([compiler, "-std=" + std, "-Wall", "-Wextra", "-Werror",
                                "-I", str(ROOT / "cmake/android"), str(source), "-o", str(binary)], check=True)
                subprocess.run([binary], check=True)

    def test_system35_resume_and_idle_wait(self):
        # Compile the engine's real scheduling decisions with a simulated renderer.
        def function(file, signature):
            src = (ROOT / "xsystem35/src" / file).read_text()
            start = src.index(signature)
            return src[start:src.index("\n}", start) + 2]

        code = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include "frame_pacer.h"
#define __ANDROID__ 1
#define XSYSTEM35_SDL_VERSION 2
#define SDL_VERSION_ATLEAST(a,b,c) 1
#define SDL_SetHint(key, value) ((void)0)
#define SCHEDULER_EVENT_SLEEP 1

typedef uint32_t Uint32;
static int renderer, interval = -1;
static int *gfx_renderer = &renderer;
static bool s_vsync, s_android_in_background, s_adpf_session, s_adpf_needs_focus_refresh;
static int resets, idle_waits;
static Uint32 ticks, delayed, render_time;
static uint64_t frames;
static void SDL_RenderSetVSync(int *r, int i) { assert(r == &renderer); interval = i; }
static void android_apply_render_thread_sched(void) {}
static void android_adpf_open_session(void) { s_adpf_session = true; }
static void android_reset_pacer_timestamps(void) { ++resets; }
static uint64_t gfx_android_get_rendered_frame_count(void) { return frames; }
static bool sys_is_quit_requested(void) { return false; }
static void nact_quit(bool force) { (void)force; assert(0); }
static void dbg_onsleep(void) {}
static int sys_scale_sleep_ms(int ms) { return ms; }
static Uint32 SDL_GetTicks(void) { return ticks; }
static void gfx_updateScreen(void) { if (render_time) { frames++; ticks += render_time; } }
static void gfx_android_delay(Uint32 ms) { delayed = ms; }
static void gfx_android_wait_idle(void) { idle_waits++; }
static void scheduler_on_event(int event) { assert(event == SCHEDULER_EVENT_SLEEP); }
"""
        code += "\n".join([
            function("gfx_video.c", "static void android_apply_vsync("),
            function("gfx_video.c", "void gfx_android_on_foreground("),
            function("system.c", "void sys_sleep("),
            function("system.c", "void sys_wait_vsync("),
        ])
        code += r"""
int main(void) {
    s_vsync = false;
    s_android_in_background = true;
    gfx_android_on_foreground();
    assert(interval == 0 && !s_android_in_background && resets == 1);
    s_vsync = true;
    gfx_android_on_foreground();
    assert(interval == 1 && resets == 2);
    render_time = 0;
    sys_wait_vsync();
    assert(idle_waits == 1 && frames == 0);
    render_time = 9;
    sys_wait_vsync();
    assert(idle_waits == 1 && frames == 1);
    ticks = UINT32_MAX - 4;
    sys_sleep(15);
    assert(delayed == 6);
    sys_sleep(4);
    assert(delayed == 0);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "test.c"
            source.write_text(code)
            binary = Path(tmp) / "sys35"
            subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "cmake/android"), str(source), "-o", str(binary)], check=True)
            subprocess.run([binary], check=True)

    def test_chipmunk_sleep_does_not_double_pace_a_high_fps_swap(self):
        def function(file, signature):
            src = (ROOT / "xsystem4/src" / file).read_text()
            start = src.index(signature)
            return src[start:src.index("\n}", start) + 2]

        code = r"""
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include "frame_pacer.h"
#define __ANDROID__ 1
static struct android_frame_pacer s_pacer;
static uint64_t android_rendered_frames;
static bool last_swap_succeeded;
static int ticks, slept;
static int vm_time(void) { return ticks; }
static void vm_sleep(int ms) { slept += ms; }
"""
        code += function("video.c", "bool gfx_consume_high_fps_swap(") + "\n"
        code += function("hll/ChipmunkSpriteEngine.c", "static void ChipmunkSpriteEngine_Sleep(")
        code += r"""
static void step(int fps, int elapsed, bool swapped, int expected) {
    s_pacer.fps = fps;
    ticks += elapsed;
    last_swap_succeeded = swapped;
    if (swapped) {
        ++android_rendered_frames;
        s_pacer.last_end_ns = ticks * 1000000LL;
    }
    slept = 0;
    ChipmunkSpriteEngine_Sleep();
    assert(slept == expected);
}
int main(void) {
    step(120, 20, false, 0);
    step(120, 8, true, 0);
    // A second call with no new submission still throttles idle polling.
    ticks += 2;
    ChipmunkSpriteEngine_Sleep();
    assert(slept == 10);
    step(120, 8, false, 4);
    step(90, 11, true, 0);
    step(60, 8, true, 4);
    step(30, 8, true, 4);
    // Never discount the last frame across a pacer reset.
    ++android_rendered_frames;
    s_pacer.last_end_ns = 0;
    s_pacer.fps = 120;
    slept = 0;
    ticks += 7;
    ChipmunkSpriteEngine_Sleep();
    assert(slept == 5);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "test.c"
            source.write_text(code)
            binary = Path(tmp) / "chipmunk"
            subprocess.run([os.getenv("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "cmake/android"), str(source), "-o", str(binary)], check=True)
            subprocess.run([binary], check=True)
