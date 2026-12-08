#!/usr/bin/env python3
"""Regression tests for Issue #235 adaptive low-speed download stall reconnect policy
across Switch/Linux (online_download.c) and iOS (ModInstaller.swift)."""

from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
HUB = REPO / "cmake/switch/hub"
IOS_APP = REPO / "ios/App"


class OnlineDownloadStallPolicyTests(unittest.TestCase):
    def test_switch_linux_online_stall_detector_c_harness(self):
        pkg = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "libcurl"],
            check=True,
            capture_output=True,
            text=True,
        )
        c_flags = shlex.split(pkg.stdout)

        harness = r"""
#include "online_download.h"
#include "platform.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Minimal stubs for platform symbols referenced by online_download.c */
uint64_t hub_monotonic_ns(void) { return 0; }
void hub_curl_apply_ca(void *curl_handle) { (void)curl_handle; }
void hub_sha256_init(HubSha256 *ctx) { memset(ctx, 0, sizeof(*ctx)); }
void hub_sha256_update(HubSha256 *ctx, const void *data, size_t len) { (void)ctx; (void)data; (void)len; }
void hub_sha256_final(HubSha256 *ctx, uint8_t hash[32]) { (void)ctx; memset(hash, 0, 32); }
bool online_payload_url(const char *id, const char *key, char out[ONLINE_URL_SIZE]) { (void)id; (void)key; out[0] = 0; return false; }
bool online_manifest_parse(const char *json, OnlineManifest *m) { (void)json; (void)m; return false; }
bool online_strong_etag(const char *tag) { return tag && *tag && strncasecmp(tag, "W/", 2) != 0; }
bool online_resume_matches(const char *range, const char *tag, const char *prev, uint64_t off, uint64_t size) {
    (void)range; (void)tag; (void)prev; (void)off; (void)size; return false;
}

static void test_grace_and_15s_trigger(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 10000;
    online_stall_detector_start(&d, t, true);
    assert(d.connection_enabled);
    assert(online_stall_detector_window_ms(&d) == 15000);

    /* 5s ramp-up grace at 4 KiB/s */
    for (int s = 1; s <= 5; ++s) {
        t += 1000;
        assert(!online_stall_detector_sample(&d, 4096, t));
    }
    /* Next 14s at 4 KiB/s */
    for (int s = 1; s <= 14; ++s) {
        t += 1000;
        assert(!online_stall_detector_sample(&d, 4096, t));
    }
    /* 15th second below 16 KiB/s -> triggers */
    t += 1000;
    assert(online_stall_detector_sample(&d, 4096, t));
    assert(d.consecutive_unrecovered_stalls == 1);
    assert(!d.last_connection_recovered);
}

static void test_adaptive_widening_and_disable(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 0;

    /* Stall 1: 15s */
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 15000);
    for (int s = 1; s <= 19; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 8192, t)); }
    t += 1000; assert(online_stall_detector_sample(&d, 8192, t));
    assert(d.consecutive_unrecovered_stalls == 1);

    /* Stall 2: 30s */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 30000);
    for (int s = 1; s <= 34; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 8192, t)); }
    t += 1000; assert(online_stall_detector_sample(&d, 8192, t));
    assert(d.consecutive_unrecovered_stalls == 2);

    /* Stall 3: 60s */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 60000);
    for (int s = 1; s <= 64; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 8192, t)); }
    t += 1000; assert(online_stall_detector_sample(&d, 8192, t));
    assert(d.consecutive_unrecovered_stalls == 3);

    /* Connection 4: disabled for genuinely slow network */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(!d.connection_enabled);
    assert(online_stall_detector_window_ms(&d) == UINT64_MAX);
    for (int s = 1; s <= 300; ++s) {
        t += 1000;
        assert(!online_stall_detector_sample(&d, 4096, t));
    }
}

static void test_recovery_resets_and_bursty_trickle_triggers(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 50000;

    /* Reach 2 unrecovered stalls */
    online_stall_detector_start(&d, t, true);
    for (int s = 1; s <= 20; ++s) { t += 1000; online_stall_detector_sample(&d, 4096, t); }
    assert(d.consecutive_unrecovered_stalls == 1);

    t += 400;
    online_stall_detector_start(&d, t, true);
    for (int s = 1; s <= 35; ++s) { t += 1000; online_stall_detector_sample(&d, 4096, t); }
    assert(d.consecutive_unrecovered_stalls == 2);

    /* Recover at 64 KiB/s x 2s = 128 KiB */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 60000);
    t += 1000; assert(!online_stall_detector_sample(&d, 65536, t));
    assert(d.consecutive_unrecovered_stalls == 2);
    t += 1000; assert(!online_stall_detector_sample(&d, 65536, t));
    assert(d.last_connection_recovered);
    assert(d.consecutive_unrecovered_stalls == 0);
    assert(online_stall_detector_window_ms(&d) == 15000);

    /* Finish grace */
    for (int s = 0; s < 3; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 65536, t)); }

    /* Bursty 8 KiB/s trickle (24 KiB every 3s) -> triggers at 15s */
    bool triggered = false;
    int secs = 0;
    for (int s = 1; s <= 20; ++s) {
        t += 1000;
        uint64_t bytes = (s % 3 == 0) ? 24576 : 0;
        if (online_stall_detector_sample(&d, bytes, t)) {
            triggered = true;
            secs = s;
            break;
        }
    }
    assert(triggered);
    assert(secs == 15);
    assert(d.consecutive_unrecovered_stalls == 1);
}

static void test_disabled_when_non_resumable(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 0;
    online_stall_detector_start(&d, t, false);
    assert(!d.connection_enabled);
    assert(online_stall_detector_window_ms(&d) == UINT64_MAX);
    for (int s = 1; s <= 120; ++s) {
        t += 1000;
        assert(!online_stall_detector_sample(&d, 1024, t));
    }
}

static void test_zero_byte_idle_progress_ticks_and_clock_rollback(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 1000;
    online_stall_detector_start(&d, t, true);
    /* 5s fast ramp-up */
    for (int s = 1; s <= 5; ++s) {
        t += 1000;
        assert(!online_stall_detector_sample(&d, 262144, t));
    }
    assert(d.last_connection_recovered);
    /* Clock rollback must never underflow */
    assert(!online_stall_detector_sample(&d, 0, t - 500));
    /* 15s of 0-byte progress ticks -> triggers stall reconnect */
    for (int s = 1; s <= 14; ++s) {
        t += 1000;
        assert(!online_stall_detector_sample(&d, 0, t));
    }
    t += 1000;
    assert(online_stall_detector_sample(&d, 0, t));
    assert(d.consecutive_unrecovered_stalls == 1);
    /* Must not fire a second time on the same connection */
    t += 5000;
    assert(!online_stall_detector_sample(&d, 0, t));
    assert(d.consecutive_unrecovered_stalls == 1);
}

static void test_periodic_128kib_bursts_every_14s_trigger_and_backoff(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 0;

    /* Conn 1 (15s window): 5s grace + 13s silent + 128 KiB at sec 14 (~9.1 KiB/s) + sec 15 silent -> triggers */
    online_stall_detector_start(&d, t, true);
    for (int s = 1; s <= 5; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 0, t)); }
    for (int s = 1; s <= 14; ++s) {
        t += 1000;
        uint64_t burst = (s == 14) ? 131072 : 0;
        assert(!online_stall_detector_sample(&d, burst, t));
    }
    assert(!d.last_connection_recovered);
    t += 1000;
    assert(online_stall_detector_sample(&d, 0, t));
    assert(d.consecutive_unrecovered_stalls == 1);

    /* Conn 2 (30s window): 128 KiB bursts at sec 14 & sec 28 -> triggers at 30s */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 30000);
    for (int s = 1; s <= 5; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 0, t)); }
    for (int s = 1; s <= 29; ++s) {
        t += 1000;
        uint64_t burst = (s % 14 == 0) ? 131072 : 0;
        assert(!online_stall_detector_sample(&d, burst, t));
    }
    t += 1000;
    assert(online_stall_detector_sample(&d, 0, t));
    assert(d.consecutive_unrecovered_stalls == 2);

    /* Conn 3 (60s window): 128 KiB bursts every 14s -> triggers at 60s */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 60000);
    for (int s = 1; s <= 5; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 0, t)); }
    for (int s = 1; s <= 59; ++s) {
        t += 1000;
        uint64_t burst = (s % 14 == 0) ? 131072 : 0;
        assert(!online_stall_detector_sample(&d, burst, t));
    }
    t += 1000;
    assert(online_stall_detector_sample(&d, 0, t));
    assert(d.consecutive_unrecovered_stalls == 3);

    /* Conn 4: disabled */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(!d.connection_enabled);

    /* Genuine recovery via 2 consecutive healthy >= 32 KiB/s windows clears low-speed and resets stalls */
    OnlineStallDetector rec;
    online_stall_detector_init(&rec);
    uint64_t rt = 0;
    online_stall_detector_start(&rec, rt, true);
    for (int s = 1; s <= 20; ++s) { rt += 1000; online_stall_detector_sample(&rec, 0, rt); }
    assert(rec.consecutive_unrecovered_stalls == 1);
    rt += 400;
    online_stall_detector_start(&rec, rt, true);
    for (int s = 1; s <= 5; ++s) { rt += 1000; assert(!online_stall_detector_sample(&rec, 0, rt)); }
    for (int s = 1; s <= 13; ++s) { rt += 1000; assert(!online_stall_detector_sample(&rec, 0, rt)); }
    rt += 1000; assert(!online_stall_detector_sample(&rec, 65536, rt));
    assert(!rec.last_connection_recovered);
    rt += 1000; assert(!online_stall_detector_sample(&rec, 65536, rt));
    assert(rec.last_connection_recovered);
    assert(rec.consecutive_unrecovered_stalls == 0);
}

static void test_pending_recovery_preserved_across_mixed_healthy_windows(void)
{
    OnlineStallDetector d;
    online_stall_detector_init(&d);
    uint64_t t = 0;

    /* Reach 1 unrecovered stall -> 30s window */
    online_stall_detector_start(&d, t, true);
    for (int s = 1; s <= 20; ++s) { t += 1000; online_stall_detector_sample(&d, 0, t); }
    assert(d.consecutive_unrecovered_stalls == 1);

    /* Conn 2: 5s grace + 12s silent -> in_low_speed.
     * Window 1 delivers 128 KiB (>= 32 KiB/s & >= 128 KiB); Window 2 delivers 20 KiB (>= 16 KiB/s, < 32 KiB/s). */
    t += 400;
    online_stall_detector_start(&d, t, true);
    assert(online_stall_detector_window_ms(&d) == 30000);
    for (int s = 1; s <= 17; ++s) { t += 1000; assert(!online_stall_detector_sample(&d, 0, t)); }
    t += 1000; assert(!online_stall_detector_sample(&d, 131072, t));
    assert(!d.last_connection_recovered);
    assert(d.consecutive_unrecovered_stalls == 1);
    t += 1000; assert(!online_stall_detector_sample(&d, 20480, t));
    assert(d.last_connection_recovered);
    assert(d.consecutive_unrecovered_stalls == 0);
    assert(online_stall_detector_window_ms(&d) == 15000);

    /* Negative case: a low-speed window clears pending_recovery before two 20 KiB windows */
    OnlineStallDetector broken;
    online_stall_detector_init(&broken);
    uint64_t bt = 0;
    online_stall_detector_start(&broken, bt, true);
    for (int s = 1; s <= 20; ++s) { bt += 1000; online_stall_detector_sample(&broken, 0, bt); }
    assert(broken.consecutive_unrecovered_stalls == 1);
    bt += 400;
    online_stall_detector_start(&broken, bt, true);
    for (int s = 1; s <= 17; ++s) { bt += 1000; assert(!online_stall_detector_sample(&broken, 0, bt)); }
    bt += 1000; assert(!online_stall_detector_sample(&broken, 131072, bt));
    bt += 1000; assert(!online_stall_detector_sample(&broken, 0, bt));
    bt += 1000; assert(!online_stall_detector_sample(&broken, 20480, bt));
    bt += 1000; assert(!online_stall_detector_sample(&broken, 20480, bt));
    assert(!broken.last_connection_recovered);
    assert(broken.consecutive_unrecovered_stalls == 1);
}

int main(void)
{
    test_grace_and_15s_trigger();
    test_adaptive_widening_and_disable();
    test_recovery_resets_and_bursty_trickle_triggers();
    test_disabled_when_non_resumable();
    test_zero_byte_idle_progress_ticks_and_clock_rollback();
    test_periodic_128kib_bursts_every_14s_trigger_and_backoff();
    test_pending_recovery_preserved_across_mixed_healthy_windows();
    puts("ONLINE_STALL_DETECTOR_C_TESTS_OK");
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmpdir:
            exe = Path(tmpdir) / "test_online_stall_detector"
            subprocess.run(
                [
                    "cc",
                    "-std=gnu11",
                    "-DALICEHUB_LINUX",
                    "-DALICEHUB_HUB_APP",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    "-I",
                    str(HUB),
                    "-I",
                    str(REPO / "xsystem4/include"),
                    "-I",
                    str(REPO / "xsystem4/subprojects/libsys4/include"),
                    str(HUB / "online_download.c"),
                    "-x",
                    "c",
                    "-",
                    "-o",
                    str(exe),
                    *c_flags,
                ],
                input=harness,
                text=True,
                check=True,
            )
            res = subprocess.run([str(exe)], check=True, capture_output=True, text=True)
            self.assertIn("ONLINE_STALL_DETECTOR_C_TESTS_OK", res.stdout)

    def test_switch_linux_and_ios_source_invariants(self):
        c_src = (HUB / "online_download.c").read_text(encoding="utf-8")
        self.assertIn("CURLOPT_FRESH_CONNECT", c_src)
        self.assertIn("CURLOPT_FORBID_REUSE", c_src)
        self.assertIn("p->low_speed_stalled", c_src)
        self.assertIn("Accept-Ranges", c_src)
        self.assertIn("if_range_mismatch", c_src)
        self.assertIn("can_resume_next", c_src)
        self.assertIn("pending_recovery", c_src)
        self.assertIn("validated_partial", c_src)
        self.assertIn("accept_ranges_has_token", c_src)
        # Single isolated burst must not clear in_low_speed
        self.assertNotIn("ONLINE_LOW_SPEED_RECOVERY_BPS * UINT64_C(2)", c_src)
        # Non-resumable verified_to and json manifest fetch must not pass a stall_detector
        verified_fn = c_src.split("bool online_fetch_verified_to(", 1)[1]
        self.assertNotIn("stall_detector", verified_fn)

        ios_src = (IOS_APP / "ModInstaller.swift").read_text(encoding="utf-8")
        self.assertIn("private enum ModDownloadStallError: Error", ios_src)
        self.assertIn("private final class LowSpeedStallPolicy", ios_src)
        self.assertIn("private final class LowSpeedStallTimer", ios_src)
        self.assertIn("[weak self]", ios_src)
        self.assertIn("responseCanSafelyResume", ios_src)
        self.assertIn("ifRangeMismatch", ios_src)
        self.assertIn("initialRangeUnsupported", ios_src)
        self.assertIn("validatedPartial206", ios_src)
        self.assertIn("pendingRecovery", ios_src)
        self.assertIn("acceptRangesHasToken", ios_src)
        self.assertIn("probeHasBytesRange", ios_src)
        # Single isolated burst must not clear inLowSpeed
        self.assertNotIn("Self.recoverySpeedBps * 2", ios_src)
        # Timer must never call suspend() so cancel() cannot crash on a suspended DispatchSourceTimer
        timer_cls = ios_src.split("private final class LowSpeedStallTimer", 1)[1].split("private final class ModDownloadTransfer", 1)[0]
        self.assertIn("source.resume()", timer_cls)
        self.assertNotIn(".suspend(", timer_cls)


if __name__ == "__main__":
    unittest.main()
