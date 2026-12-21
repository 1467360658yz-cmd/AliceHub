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

    def test_streaming_sha256_and_persistent_curl_reuse(self):
        self._run_streaming_test(vita=False)

    def test_vita_resume_after_pause_or_disconnect(self):
        self._run_streaming_test(vita=True)

    def _run_streaming_test(self, vita):
        import hashlib
        import http.server
        import ssl
        import threading

        pkg = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "libcurl"],
            check=True,
            capture_output=True,
            text=True,
        )
        c_flags = shlex.split(pkg.stdout)

        if vita:
            plat_src = (HUB / "platform_vita.c").read_text(encoding="utf-8")
            sha_impl = plat_src[plat_src.index("static const uint32_t vita_sha256_k"):
                                plat_src.index("\nbool hub_open_url(")]
        else:
            plat_src = (HUB / "platform_linux.c").read_text(encoding="utf-8")
            sha_impl = plat_src.split("/* --- Self-contained FIPS 180-4 SHA-256 --- */", 1)[1].split(
                "\nbool hub_open_url(", 1
            )[0]

        file1_data = bytes((i * 73 + 19) & 0xFF for i in range(300 * 1024))
        empty_data = b""
        resume_data = bytes((i * 41 + 7) & 0xFF for i in range(300 * 1024))
        drop_data = bytes((i * 29 + 53) & 0xFF for i in range(300 * 1024))
        corrupt_real = b"expected-payload-bytes-0123456789"
        corrupt_wire = b"TAMPERED-payload-bytes-0123456789"
        verified_to_data = bytes((i * 17 + 3) & 0xFF for i in range(120 * 1024))

        payloads = {
            "/testgame/files/file1.bin": (file1_data, '"etag-file1"'),
            "/testgame/files/empty.bin": (empty_data, '"etag-empty"'),
            "/testgame/files/resume.bin": (resume_data, '"etag-resume"'),
            "/testgame/files/drop.bin": (drop_data, '"etag-drop"'),
            "/testgame/files/corrupt.bin": (corrupt_wire, '"etag-corrupt"'),
            "/testgame/files/bad-hash.bin": (b"X" * len(corrupt_real), '"etag-bad-hash"'),
            "/testgame/files/mod.zip": (verified_to_data, '"etag-mod"'),
        }
        requests = []

        stats = {"connections": 0, "requests": 0, "drop_attempts": 0}
        stats_lock = threading.Lock()

        class KeepAliveHandler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, fmt, *args):
                pass

            def do_GET(self):
                with stats_lock:
                    stats["requests"] += 1
                if self.path not in payloads:
                    self.send_response(404)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                data, etag = payloads[self.path]
                rng = self.headers.get("Range")
                if_range = self.headers.get("If-Range")
                with stats_lock:
                    requests.append((self.path, rng, if_range))
                if vita and self.path.endswith("/corrupt.bin"):
                    # Wrong range followed by a failed full retry must not erase the prefix.
                    self.send_response(206 if rng else 404)
                    if rng:
                        self.send_header("Content-Range", "bytes 7-31/33")
                    self.send_header("Content-Length", "25" if rng else "0")
                    self.end_headers()
                    self.close_connection = True
                    return
                if self.path == "/testgame/files/drop.bin":
                    with stats_lock:
                        stats["drop_attempts"] += 1
                        attempt = stats["drop_attempts"]
                    if attempt == 1:
                        # Send first 100 KiB claiming full length, then abruptly drop socket
                        self.send_response(200)
                        if not vita:
                            self.send_header("ETag", etag)
                        self.send_header("Accept-Ranges", "bytes")
                        self.send_header("Content-Length", str(len(data)))
                        self.end_headers()
                        self.wfile.write(data[: 100 * 1024])
                        self.wfile.flush()
                        self.close_connection = True
                        return

                if rng and rng.startswith("bytes=") and (not if_range or if_range == etag):
                    start = int(rng.split("=", 1)[1].split("-", 1)[0])
                    if 0 <= start < len(data):
                        chunk = data[start:]
                        self.send_response(206)
                        # An If-Range response can omit the previously supplied validator.
                        if not vita or not if_range:
                            self.send_header("ETag", etag)
                        self.send_header("Accept-Ranges", "bytes")
                        self.send_header("Content-Range", f"bytes {start}-{len(data) - 1}/{len(data)}")
                        self.send_header("Content-Length", str(len(chunk)))
                        self.end_headers()
                        self.wfile.write(chunk)
                        self.wfile.flush()
                        return
                self.send_response(200)
                self.send_header("ETag", etag)
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                if data:
                    self.wfile.write(data)
                self.wfile.flush()

        class CountingHTTPSServer(http.server.ThreadingHTTPServer):
            def get_request(self):
                conn, addr = super().get_request()
                with stats_lock:
                    stats["connections"] += 1
                return conn, addr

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

            server = CountingHTTPSServer(("127.0.0.1", 0), KeepAliveHandler)
            ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            ctx.load_cert_chain(certfile=str(cert_path), keyfile=str(key_path))
            server.socket = ctx.wrap_socket(server.socket, server_side=True)
            port = server.server_address[1]
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()

            try:
                cache = tmp / "cache"
                cache.mkdir()
                # Pre-populate first 128 KiB of resume.bin + valid .resume metadata
                resume_sha = hashlib.sha256(resume_data).hexdigest()
                (cache / f"{resume_sha}.part").write_bytes(resume_data[: 128 * 1024])
                resume_url = f"https://127.0.0.1:{port}/testgame/files/resume.bin"
                (cache / f"{resume_sha}.resume").write_text(
                    f'{resume_url}\n{len(resume_data)}\n"etag-resume"\n',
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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef ALICEHUB_VITA
void hub_vita_keep_awake(void) {}
static bool paused;
static uint64_t first_present, saved;
static bool stopping(void *ctx) { (void)ctx; return paused; }
static void pause_download(void *ctx, uint64_t present, uint64_t received)
{
    (void)ctx;
    if (received >= 65536) {
        saved = present;
        paused = true;
    }
}
static void report_resume(void *ctx, uint64_t present, uint64_t received)
{
    (void)ctx;
    if (!first_present) {
        assert(!received);
        first_present = present;
    }
}
#endif

static const char *g_ca_path;
static int g_port;
static int g_rb_opens;
static const char *g_rb_watch;

FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (g_rb_watch && path && mode && !strcmp(mode, "rb") && strstr(path, g_rb_watch))
        ++g_rb_opens;
    return __real_fopen(path, mode);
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
    assert(argc == 10);
    g_port = atoi(argv[1]);
    g_ca_path = argv[2];
    const char *cache = argv[3];
    const char *sha_file1 = argv[4];
    const char *sha_empty = argv[5];
    const char *sha_resume = argv[6];
    const char *sha_drop = argv[7];
    const char *sha_corrupt = argv[8];
    const char *sha_mod = argv[9];

    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    OnlineTransfer tx = {.stopping = never_stop, .report = noop_report, .reuse_connection = true};
    char out_path[HUB_PATH_SIZE];

    /* 1. Fresh HTTP 200: inline SHA-256, zero "rb" re-reads */
    char watch[128];
    OnlineEntry e1 = {.path = "file1.bin", .key = "file1.bin", .size = 300 * 1024};
    snprintf(e1.sha256, sizeof(e1.sha256), "%s", sha_file1);
    snprintf(watch, sizeof(watch), "%s.part", sha_file1);
    g_rb_opens = 0;
    g_rb_watch = watch;
#ifdef ALICEHUB_VITA
    tx.stopping = stopping;
    tx.report = pause_download;
    assert(!online_fetch_file("testgame", &e1, cache, out_path, &tx));
    assert(paused && saved > 0 && saved < e1.size);
    online_transfer_cleanup(&tx);
    assert(online_cached_bytes("testgame", &e1, cache) == saved);
    // An interrupted session can leave the SHA-addressed .part without its sidecar.
    char meta[HUB_PATH_SIZE];
    snprintf(meta, sizeof(meta), "%s/%s.resume", cache, sha_file1);
    assert(!unlink(meta));
    assert(online_cached_bytes("testgame", &e1, cache) == saved);
    tx = (OnlineTransfer){.stopping = never_stop, .report = report_resume, .reuse_connection = true};
    assert(online_fetch_file("testgame", &e1, cache, out_path, &tx));
    assert(first_present == saved);
    tx.report = noop_report;
    printf("RESUMED %llu\n", (unsigned long long)saved);
#else
    assert(online_fetch_file("testgame", &e1, cache, out_path, &tx));
    assert(g_rb_opens == 0);
#endif
    void *h1 = tx.curl_handle;
    assert(h1 != NULL);

    /* 2. 0-byte file: inline SHA-256, file exists and has size 0, reuses CURL* */
    OnlineEntry e_empty = {.path = "empty.bin", .key = "empty.bin", .size = 0};
    snprintf(e_empty.sha256, sizeof(e_empty.sha256), "%s", sha_empty);
    snprintf(watch, sizeof(watch), "%s.part", sha_empty);
    g_rb_opens = 0;
    g_rb_watch = watch;
    assert(online_fetch_file("testgame", &e_empty, cache, out_path, &tx));
    assert(g_rb_opens == 0);
    struct stat st;
    assert(!stat(out_path, &st) && S_ISREG(st.st_mode) && st.st_size == 0);
    assert(tx.curl_handle == h1);

    /* 3. Range HTTP 206 resume: prefix hashed once (g_rb_opens == 1), tail streamed inline */
    OnlineEntry e_res = {.path = "resume.bin", .key = "resume.bin", .size = 300 * 1024};
    snprintf(e_res.sha256, sizeof(e_res.sha256), "%s", sha_resume);
    snprintf(watch, sizeof(watch), "%s.part", sha_resume);
    g_rb_opens = 0;
    g_rb_watch = watch;
    assert(online_fetch_file("testgame", &e_res, cache, out_path, &tx));
    assert(g_rb_opens == 1);
    assert(tx.curl_handle == h1);

    /* 4. online_fetch_verified_to: fresh HTTP 200, inline SHA-256, zero "rb" re-reads, reuses CURL* */
    OnlineEntry e_mod = {.path = "mod.zip", .key = "mod.zip", .size = 120 * 1024};
    snprintf(e_mod.sha256, sizeof(e_mod.sha256), "%s", sha_mod);
    char mod_dest[HUB_PATH_SIZE];
    snprintf(mod_dest, sizeof(mod_dest), "%s/mod_dest.zip", cache);
    g_rb_opens = 0;
    g_rb_watch = "mod_dest.zip";
    assert(online_fetch_verified_to("testgame", &e_mod, mod_dest, &tx));
    assert(g_rb_opens == 0);
    assert(tx.curl_handle == h1);

    /* 5. Mid-transfer drop + automatic retry via 206: ZERO "rb" opens across retries */
    OnlineEntry e_drop = {.path = "drop.bin", .key = "drop.bin", .size = 300 * 1024};
    snprintf(e_drop.sha256, sizeof(e_drop.sha256), "%s", sha_drop);
    snprintf(watch, sizeof(watch), "%s.part", sha_drop);
    g_rb_opens = 0;
    g_rb_watch = watch;
    assert(online_fetch_file("testgame", &e_drop, cache, out_path, &tx));
    assert(g_rb_opens == 0);
    assert(tx.curl_handle != NULL);

    /* 6. Bad hash rejection unlinks .part and .resume */
    OnlineEntry e_bad = {.path = "corrupt.bin", .key = "corrupt.bin", .size = 33};
    snprintf(e_bad.sha256, sizeof(e_bad.sha256), "%s", sha_corrupt);
    snprintf(watch, sizeof(watch), "%s.part", sha_corrupt);
    g_rb_opens = 0;
    g_rb_watch = watch;
#ifdef ALICEHUB_VITA
    snprintf(out_path, sizeof(out_path), "%s/%s", cache, watch);
    FILE *prefix = fopen(out_path, "wb");
    assert(prefix && fputs("expected", prefix) >= 0 && !fclose(prefix));
    assert(!online_fetch_file("testgame", &e_bad, cache, out_path, &tx));
    assert(online_cached_bytes("testgame", &e_bad, cache) == 8);
    e_bad.key = "bad-hash.bin";
#endif
    assert(!online_fetch_file("testgame", &e_bad, cache, out_path, &tx));
#ifndef ALICEHUB_VITA
    assert(g_rb_opens == 0);
#endif
    assert(strstr(tx.error, "SHA-256 mismatch") != NULL);
    assert(access(out_path, F_OK) != 0);

    online_transfer_cleanup(&tx);
    assert(tx.curl_handle == NULL);
    curl_global_cleanup();
    puts("STREAMING_SHA_AND_CURL_REUSE_OK");
    return 0;
}
"""
                )
                exe = tmp / "test_streaming_sha"
                sources = [HUB / "model.c", HUB / "fs_util.c", HUB / "install_transaction.c",
                           REPO / "xsystem4/src/cJSON.c"]
                flags = []
                if vita:
                    sources = []
                    flags = ["-DALICEHUB_VITA", "-ffunction-sections", "-Wl,--gc-sections", "-I", str(tmp)]
                    io = tmp / "psp2/io"
                    io.mkdir(parents=True)
                    (io / "stat.h").write_text(r"""
#include <sys/stat.h>
typedef struct stat SceIoStat;
#define SCE_S_ISREG S_ISREG
#define sceIoGetstat stat
""")
                    (io / "fcntl.h").write_text(r"""
#include <fcntl.h>
#include <unistd.h>
typedef int SceUID;
typedef off_t SceOff;
typedef unsigned SceSize;
#define SCE_O_WRONLY O_WRONLY
#define SCE_SEEK_END SEEK_END
#define sceIoOpen open
#define sceIoLseek lseek
#define sceIoWrite write
#define sceIoClose close
""")
                subprocess.run(
                    [
                        "cc", "-std=gnu11", "-DALICEHUB_LINUX",
                        "-Wall", "-Wextra", "-Werror",
                        "-I", str(HUB), "-I", str(REPO / "xsystem4/include"),
                        *flags, *map(str, sources), str(HUB / "online_manifest.c"),
                        str(HUB / "online_download.c"),
                        "-x", "c", "-", "-o", str(exe),
                        "-Wl,--wrap=fopen", "-Wl,--wrap=online_payload_url",
                        *c_flags,
                    ],
                    input=harness,
                    text=True,
                    check=True,
                )
                res = subprocess.run(
                    [
                        str(exe),
                        str(port),
                        str(cert_path),
                        str(cache),
                        hashlib.sha256(file1_data).hexdigest(),
                        hashlib.sha256(empty_data).hexdigest(),
                        resume_sha,
                        hashlib.sha256(drop_data).hexdigest(),
                        hashlib.sha256(corrupt_real).hexdigest(),
                        hashlib.sha256(verified_to_data).hexdigest(),
                    ],
                    capture_output=True,
                    text=True,
                )
                self.assertEqual(res.returncode, 0, res.stderr)
                self.assertIn("STREAMING_SHA_AND_CURL_REUSE_OK", res.stdout)
                if vita:
                    saved = int(res.stdout.split("RESUMED ")[1].splitlines()[0])
                    for name, offset, validator in [
                        ("file1", saved, None),
                        ("drop", 100 * 1024, None),
                        ("resume", 128 * 1024, '"etag-resume"'),
                        ("bad-hash", 8, None),
                    ]:
                        actual = [(rng, tag) for path, rng, tag in requests if path.endswith(f"/{name}.bin")]
                        expected = [(None, None)] if name in ("file1", "drop") else []
                        self.assertEqual(actual, expected + [(f"bytes={offset}-", validator)])
                    self.assertEqual([rng for path, rng, _ in requests if path.endswith("/corrupt.bin")],
                                     ["bytes=8-", None])
                self.assertEqual((cache / f"{hashlib.sha256(file1_data).hexdigest()}.part").read_bytes(), file1_data)
                self.assertEqual((cache / f"{resume_sha}.part").read_bytes(), resume_data)
                self.assertEqual((cache / f"{hashlib.sha256(drop_data).hexdigest()}.part").read_bytes(), drop_data)
                self.assertEqual((cache / "mod_dest.zip").read_bytes(), verified_to_data)
                # Persistent keep-alive connection must serve multiple requests per TCP/TLS handshake
                self.assertGreaterEqual(stats["requests"], 7)
                self.assertLess(stats["connections"], stats["requests"])
            finally:
                server.shutdown()
                server.server_close()


if __name__ == "__main__":
    unittest.main()
