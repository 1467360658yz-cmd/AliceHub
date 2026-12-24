#!/usr/bin/env python3
"""Native C tests for HTTPDownloader HLL, Clipboard SDL2 bridge, and platform contracts."""
from __future__ import annotations

import http.server
import plistlib
import shutil
import socketserver
import struct
import subprocess
import tempfile
import threading
import time
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path

from test_evenicle2_regressions import LIBSYS4_CORE, ROOT

REPO_ROOT = ROOT.parent


class _ThreadingHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


class _TestHttpHandler(http.server.BaseHTTPRequestHandler):
    def log_message(self, format: str, *args) -> None:  # noqa: A002
        pass

    def do_GET(self) -> None:
        if self.path.startswith("/gbk"):
            body = "unbound|0||请先在官网绑定UID\n".encode("gbk")
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=gbk")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith("/binary"):
            body = struct.pack("<Bif", 0x5A, -123456, 3.25) + b"tail_text"
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith("/utf8"):
            body = "日本語テスト".encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        elif self.path.startswith("/slow"):
            time.sleep(2.5)
            body = b"too_late"
            try:
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)
            except OSError:
                pass
        elif self.path.startswith("/err500"):
            body = b"internal error"
            self.send_response(500)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            self.send_response(404)
            self.end_headers()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw_body = self.rfile.read(length) if length > 0 else b""
        ctype = self.headers.get("Content-Type", "")
        if self.path.startswith("/post"):
            ok_ct = "application/x-www-form-urlencoded" in ctype.lower()
            reply = (b"ok|" if ok_ct else b"badct|") + raw_body
            self.send_response(200)
            self.send_header("Content-Type", "text/plain; charset=gbk")
            self.send_header("Content-Length", str(len(reply)))
            self.end_headers()
            self.wfile.write(reply)
        else:
            self.send_response(404)
            self.end_headers()


def _compile_and_run_custom(
    c_src: str,
    extra_sources: list[Path],
    extra_flags: list[str] | None = None,
    extra_includes: list[Path] | None = None,
    args: list[str] | None = None,
) -> subprocess.CompletedProcess[str]:
    cc = shutil.which("cc") or shutil.which("gcc")
    assert cc, "C compiler required"
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        src_path = tmp / "harness.c"
        bin_path = tmp / "harness"
        src_path.write_text(c_src, encoding="utf-8")
        cmd = [
            cc,
            "-std=c11",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Wno-unused-parameter",
            "-Wno-unused-function",
            "-Wno-sign-compare",
            "-Wno-type-limits",
            "-D_DEFAULT_SOURCE",
            *[f"-I{p}" for p in (extra_includes or [])],
            f"-I{ROOT / 'include'}",
            f"-I{ROOT / 'src'}",
            f"-I{ROOT / 'src' / 'hll'}",
            f"-I{ROOT / 'subprojects' / 'libsys4' / 'include'}",
            str(src_path),
            *[str(p) for p in extra_sources],
            *(extra_flags or []),
            "-o",
            str(bin_path),
        ]
        res_c = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if res_c.returncode != 0:
            raise AssertionError(f"Compile failed ({res_c.returncode}):\n{res_c.stderr}")
        res_r = subprocess.run(
            [str(bin_path), *(args or [])],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            timeout=30,
        )
        if res_r.returncode != 0:
            raise AssertionError(
                f"Test binary failed ({res_r.returncode}):\nstdout:\n{res_r.stdout}\nstderr:\n{res_r.stderr}"
            )
        return res_r


class HttpDownloaderAndClipboardTests(unittest.TestCase):
    def test_http_downloader_libcurl_live_server(self) -> None:
        server = _ThreadingHTTPServer(("127.0.0.1", 0), _TestHttpHandler)
        port = server.server_address[1]
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            expected_gbk_hex = "unbound|0||请先在官网绑定UID\n".encode("gbk").hex()
            expected_sjis_hex = "日本語テスト".encode("cp932").hex()
            expected_gbk_cn_hex = "通关码测试".encode("gbk").hex()
            expected_utf8_cn_hex = "通关码测试".encode("utf-8").hex()

            harness = r"""
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "system4.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "xsystem4.h"
#include "hll/hll.h"
#include "http_downloader.h"

struct config config;
extern bool sys4_text_is_gbk;
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }

#include "hll/HTTPDownloader.c"

static void wait_done(void) {
    for (int i = 0; i < 400 && HTTPDownloader_IsRun(); i++) {
        usleep(10000);
    }
    assert(!HTTPDownloader_IsRun());
}

static void assert_hex(const struct string *s, const char *expected_hex) {
    assert(s != NULL);
    size_t elen = strlen(expected_hex);
    assert(elen == (size_t)s->size * 2);
    char buf[512];
    assert(elen < sizeof(buf));
    for (int i = 0; i < s->size; i++) {
        sprintf(buf + i * 2, "%02x", (unsigned char)s->text[i]);
    }
    buf[s->size * 2] = '\0';
    assert(strcmp(buf, expected_hex) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 6);
    const char *base_url = argv[1];
    const char *expected_gbk_hex = argv[2];
    const char *expected_sjis_hex = argv[3];
    const char *expected_gbk_cn_hex = argv[4];
    const char *expected_utf8_cn_hex = argv[5];

    char url[256];

    // 1. URL scheme & header injection rejection
    struct string *bad_file = cstr_to_string("file:///etc/passwd");
    struct string *bad_ftp = cstr_to_string("ftp://example.com/a");
    struct string *bad_crlf = cstr_to_string("http://127.0.0.1/\r\nX-Test: 1");
    assert(!HTTPDownloader_Get(bad_file));
    assert(!HTTPDownloader_Get(bad_ftp));
    assert(!HTTPDownloader_Get(bad_crlf));
    assert(!HTTPDownloader_IsRun());

    // 2. GET raw GBK bytes preserved untouched by ReadString / ReadAllString
    snprintf(url, sizeof(url), "%s/gbk?v=1&uid=0", base_url);
    struct string *s_url = cstr_to_string(url);
    assert(HTTPDownloader_Get(s_url));
    wait_done();
    assert(HTTPDownloader_GetReadSize() == (int)(strlen(expected_gbk_hex) / 2));
    struct string *out = NULL;
    assert(HTTPDownloader_ReadString(&out));
    assert_hex(out, expected_gbk_hex);
    assert(HTTPDownloader_GetReadSize() == 0);
    // Second ReadString after draining fails
    assert(!HTTPDownloader_ReadString(&out));

    // 3. POST sends form-urlencoded content type and raw body
    snprintf(url, sizeof(url), "%s/post", base_url);
    struct string *post_url = cstr_to_string(url);
    struct string *post_body = cstr_to_string("v=1&uid=123456789012&season=1");
    assert(HTTPDownloader_Post(post_url, post_body));
    wait_done();
    struct string *post_out = NULL;
    assert(HTTPDownloader_ReadAllString(&post_out));
    assert(post_out && strcmp(post_out->text, "ok|v=1&uid=123456789012&season=1") == 0);

    // 4. Binary readers: ReadByte, ReadInt, ReadFloat, ReadString (remaining bytes)
    snprintf(url, sizeof(url), "%s/binary", base_url);
    assert(HTTPDownloader_Get(cstr_to_string(url)));
    wait_done();
    int b = 0, iv = 0;
    float fv = 0.0f;
    struct string *tail = NULL;
    assert(HTTPDownloader_ReadByte(&b) && b == 0x5A);
    assert(HTTPDownloader_ReadInt(&iv) && iv == -123456);
    assert(HTTPDownloader_ReadFloat(&fv) && fabsf(fv - 3.25f) < 1e-6f);
    assert(HTTPDownloader_ReadString(&tail) && tail && strcmp(tail->text, "tail_text") == 0);
    assert(HTTPDownloader_GetReadSize() == 0);

    // 5. ReadStringUTF8ToSJIS converts UTF-8 body -> CP932
    sys4_text_is_gbk = false;
    snprintf(url, sizeof(url), "%s/utf8", base_url);
    assert(HTTPDownloader_Get(cstr_to_string(url)));
    wait_done();
    struct string *sjis_out = NULL;
    assert(HTTPDownloader_ReadStringUTF8ToSJIS(&sjis_out));
    assert_hex(sjis_out, expected_sjis_hex);

    // 6. Non-2xx returns 0 bytes and fails ReadString
    snprintf(url, sizeof(url), "%s/err500", base_url);
    assert(HTTPDownloader_Get(cstr_to_string(url)));
    wait_done();
    assert(HTTPDownloader_GetReadSize() == 0);
    assert(!HTTPDownloader_ReadString(&out));

    // 7. Stop() cancels an in-flight slow request immediately
    snprintf(url, sizeof(url), "%s/slow", base_url);
    assert(HTTPDownloader_Get(cstr_to_string(url)));
    assert(HTTPDownloader_IsRun());
    usleep(50000);
    HTTPDownloader_Stop();
    assert(!HTTPDownloader_IsRun());
    assert(HTTPDownloader_GetReadSize() == 0);

    // Follow-up request after Stop() works cleanly
    snprintf(url, sizeof(url), "%s/gbk", base_url);
    assert(HTTPDownloader_Get(cstr_to_string(url)));
    wait_done();
    assert(HTTPDownloader_ReadAllString(&out));
    assert_hex(out, expected_gbk_hex);

    // 8. UTF8ToSJIS / SJISToUTF8 respect GBK mode, EncodeString / DecodeString round-trip
    sys4_text_is_gbk = true;
    struct string *conv = cstr_to_string("\xe9\x80\x9a\xe5\x85\xb3\xe7\xa0\x81\xe6\xb5\x8b\xe8\xaf\x95");
    assert(HTTPDownloader_UTF8ToSJIS(&conv));
    assert_hex(conv, expected_gbk_cn_hex);
    assert(HTTPDownloader_SJISToUTF8(&conv));
    assert_hex(conv, expected_utf8_cn_hex);

    struct string *enc = cstr_to_string("a b+c=1&d=2");
    assert(HTTPDownloader_EncodeString(&enc));
    assert(enc && strcmp(enc->text, "a%20b%2Bc%3D1%26d%3D2") == 0);
    assert(HTTPDownloader_DecodeString(&enc));
    assert(enc && strcmp(enc->text, "a b+c=1&d=2") == 0);

    HTTPDownloader_ModuleFini();
    assert(!HTTPDownloader_IsRun());
    return 0;
}
"""
            _compile_and_run_custom(
                harness,
                LIBSYS4_CORE,
                extra_flags=["-DHAVE_LIBCURL=1", "-lcurl", "-lz", "-lpthread", "-lm"],
                args=[
                    f"http://127.0.0.1:{port}",
                    expected_gbk_hex,
                    expected_sjis_hex,
                    expected_gbk_cn_hex,
                    expected_utf8_cn_hex,
                ],
            )
        finally:
            server.shutdown()
            server.server_close()

    def test_http_downloader_external_backend_and_stale_req_id(self) -> None:
        harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "system4.h"
#include "system4/string.h"
#include "xsystem4.h"
#include "hll/hll.h"
#include "http_downloader.h"

struct config config;
extern bool sys4_text_is_gbk;
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }

#include "hll/HTTPDownloader.c"

static uint32_t g_last_req_id = 0;
static bool g_last_is_post = false;
static char g_last_url[256] = {0};
static char g_last_body[256] = {0};
static uint32_t g_last_cancelled = 0;

static bool mock_start(uint32_t req_id, bool is_post, const char *url,
                       const uint8_t *body, size_t body_len) {
    g_last_req_id = req_id;
    g_last_is_post = is_post;
    snprintf(g_last_url, sizeof(g_last_url), "%s", url);
    if (body && body_len < sizeof(g_last_body)) {
        memcpy(g_last_body, body, body_len);
        g_last_body[body_len] = '\0';
    } else {
        g_last_body[0] = '\0';
    }
    return true;
}

static void mock_cancel(uint32_t req_id) {
    g_last_cancelled = req_id;
}

int main(void) {
    alicehub_xsystem4_set_http_backend(mock_start, mock_cancel);

    // Start request 1
    assert(HTTPDownloader_Post(
        cstr_to_string("https://rance10sns.cn/api/game-shop/checkout"),
        cstr_to_string("v=1&uid=999")));
    assert(HTTPDownloader_IsRun());
    assert(g_last_is_post);
    assert(strcmp(g_last_url, "https://rance10sns.cn/api/game-shop/checkout") == 0);
    assert(strcmp(g_last_body, "v=1&uid=999") == 0);
    uint32_t req1 = g_last_req_id;

    // Cancel request 1 -> cancel callback must receive req1
    HTTPDownloader_Stop();
    assert(!HTTPDownloader_IsRun());
    assert(g_last_cancelled == req1);

    // Stale completion for req1 must be ignored
    const uint8_t stale[] = "stale_payload";
    alicehub_xsystem4_http_complete(req1, true, stale, sizeof(stale) - 1);
    assert(HTTPDownloader_GetReadSize() == 0);

    // Start request 2 and deliver valid completion
    assert(HTTPDownloader_Get(cstr_to_string("http://rance10sns.cn:18765/r10wb/qd/state")));
    uint32_t req2 = g_last_req_id;
    assert(req2 != req1);
    const uint8_t fresh[] = "ok|boss_hp=100";
    alicehub_xsystem4_http_complete(req2, true, fresh, sizeof(fresh) - 1);
    assert(!HTTPDownloader_IsRun());
    struct string *out = NULL;
    assert(HTTPDownloader_ReadAllString(&out));
    assert(out && strcmp(out->text, "ok|boss_hp=100") == 0);

    // Late stale completion for req1 still cannot overwrite req2's state
    alicehub_xsystem4_http_complete(req1, true, stale, sizeof(stale) - 1);
    assert(HTTPDownloader_GetReadSize() == 0);

    alicehub_xsystem4_set_http_backend(NULL, NULL);
    return 0;
}
"""
        _compile_and_run_custom(
            harness,
            LIBSYS4_CORE,
            extra_flags=["-lz", "-lpthread"],
        )

    def test_clipboard_sdl_bridge_sjis_and_gbk(self) -> None:
        with tempfile.TemporaryDirectory() as mock_inc:
            mock_dir = Path(mock_inc)
            (mock_dir / "SDL.h").write_text(
                r"""
#ifndef MOCK_SDL_H
#define MOCK_SDL_H
#include <stdlib.h>
#include <string.h>

typedef enum { SDL_FALSE = 0, SDL_TRUE = 1 } SDL_bool;

extern char g_mock_clip[512];
extern SDL_bool g_mock_has_clip;
extern int g_mock_set_calls;
extern int g_mock_free_calls;

static inline int SDL_SetClipboardText(const char *text) {
    g_mock_set_calls++;
    if (!text) return -1;
    strncpy(g_mock_clip, text, sizeof(g_mock_clip) - 1);
    g_mock_clip[sizeof(g_mock_clip) - 1] = '\0';
    g_mock_has_clip = SDL_TRUE;
    return 0;
}

static inline SDL_bool SDL_HasClipboardText(void) {
    return g_mock_has_clip;
}

static inline char *SDL_GetClipboardText(void) {
    return strdup(g_mock_clip);
}

static inline void SDL_free(void *ptr) {
    g_mock_free_calls++;
    free(ptr);
}
#endif
""",
                encoding="utf-8",
            )

            expected_utf8_cn = "兰斯10通关码ABC123".encode("utf-8").hex()
            expected_gbk_cn = "兰斯10通关码ABC123".encode("gbk").hex()
            expected_utf8_jp = "ランス10テスト".encode("utf-8").hex()
            expected_sjis_jp = "ランス10テスト".encode("cp932").hex()

            harness = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char g_mock_clip[512] = {0};
int g_mock_set_calls = 0;
int g_mock_free_calls = 0;

#include <SDL.h>
SDL_bool g_mock_has_clip = SDL_FALSE;

#include "system4.h"
#include "system4/file.h"
#include "system4/string.h"
#include "system4/utfsjis.h"
#include "xsystem4.h"
#include "vm/heap.h"
#include "vm/page.h"
#include "vm/v12.h"
#include "hll/hll.h"

struct config config;
extern bool sys4_text_is_gbk;
struct vm_pointer *heap = NULL;
_Noreturn void _vm_error(const char *fmt, ...) { (void)fmt; abort(); }
char *unix_path(const char *p) { return p ? strdup(p) : NULL; }
char *gamedir_path(const char *p) { return p ? strdup(p) : NULL; }
char *gamedir_path_icase(const char *p) { (void)p; return NULL; }
const char *display_utf0(const char *s) { return s ? s : ""; }
struct page *alloc_array(int rank, union vm_value *dims, enum ain_data_type dt, int st, bool init) {
    (void)rank; (void)dims; (void)dt; (void)st; (void)init; return NULL;
}
struct page *v12_array_new(const struct ain_type *t, int n, bool init) {
    (void)t; (void)n; (void)init; return NULL;
}
void delete_page_vars(struct page *p) { (void)p; }
void free_page(struct page *p) { (void)p; }

#include "hll/FileOperation.c"

static void from_hex(const char *hex, char *out, size_t *out_len) {
    size_t n = strlen(hex) / 2;
    for (size_t i = 0; i < n; i++) {
        unsigned int v = 0;
        sscanf(hex + i * 2, "%2x", &v);
        out[i] = (char)v;
    }
    out[n] = '\0';
    *out_len = n;
}

int main(int argc, char **argv) {
    assert(argc == 5);
    char utf8_cn[128], gbk_cn[128], utf8_jp[128], sjis_jp[128];
    size_t utf8_cn_len, gbk_cn_len, utf8_jp_len, sjis_jp_len;
    from_hex(argv[1], utf8_cn, &utf8_cn_len);
    from_hex(argv[2], gbk_cn, &gbk_cn_len);
    from_hex(argv[3], utf8_jp, &utf8_jp_len);
    from_hex(argv[4], sjis_jp, &sjis_jp_len);

    // 1. GBK mode SetText -> SDL receives UTF-8, GetText / GetText_ref returns GBK
    sys4_text_is_gbk = true;
    struct string *s_gbk = make_string(gbk_cn, (int)gbk_cn_len);
    Clipboard_SetText(s_gbk);
    assert(g_mock_set_calls == 1);
    assert(strcmp(g_mock_clip, utf8_cn) == 0);

    struct string *got = Clipboard_GetText();
    assert(got && got->size == (int)gbk_cn_len && memcmp(got->text, gbk_cn, gbk_cn_len) == 0);
    assert(g_mock_free_calls == 1);

    struct string *ref = NULL;
    Clipboard_GetText_ref(&ref);
    assert(ref && ref->size == (int)gbk_cn_len && memcmp(ref->text, gbk_cn, gbk_cn_len) == 0);
    assert(g_mock_free_calls == 2);

    // 2. SJIS mode SetText -> SDL receives UTF-8, GetText returns CP932
    sys4_text_is_gbk = false;
    struct string *s_sjis = make_string(sjis_jp, (int)sjis_jp_len);
    Clipboard_SetText(s_sjis);
    assert(g_mock_set_calls == 2);
    assert(strcmp(g_mock_clip, utf8_jp) == 0);

    struct string *got_jp = Clipboard_GetText();
    assert(got_jp && got_jp->size == (int)sjis_jp_len && memcmp(got_jp->text, sjis_jp, sjis_jp_len) == 0);

    // 3. Fallback to internal clipboard_buf when OS clipboard is empty
    g_mock_has_clip = SDL_FALSE;
    struct string *fallback = Clipboard_GetText();
    assert(fallback && fallback->size == (int)sjis_jp_len && memcmp(fallback->text, sjis_jp, sjis_jp_len) == 0);

    return 0;
}
"""
            _compile_and_run_custom(
                harness,
                LIBSYS4_CORE,
                extra_includes=[mock_dir],
                extra_flags=["-DHAVE_SDL_CLIPBOARD=1", "-lz"],
                args=[expected_utf8_cn, expected_gbk_cn, expected_utf8_jp, expected_sjis_jp],
            )

    def test_platform_network_and_bridge_contracts(self) -> None:
        # Android cleartext exception scoped to LAN + rance10sns.cn (base-config remains HTTPS-only)
        nsc = ET.parse(REPO_ROOT / "project/app/src/main/res/xml/network_security_config.xml").getroot()
        base_cfg = nsc.find("base-config")
        self.assertIsNotNone(base_cfg)
        self.assertEqual(base_cfg.attrib.get("cleartextTrafficPermitted"), "false")
        domain_cfgs = nsc.findall("domain-config")
        self.assertTrue(any(
            cfg.attrib.get("cleartextTrafficPermitted") == "true"
            and any(
                d.text == "rance10sns.cn" and d.attrib.get("includeSubdomains") == "false"
                for d in cfg.findall("domain")
            )
            for cfg in domain_cfgs
        ))

        # Android ProGuard keep rule for HttpDownloaderBridge JNI callbacks
        proguard = (REPO_ROOT / "project/app/proguard-rules.pro").read_text(encoding="utf-8")
        self.assertIn("io.github.kichikuou.xsystem4.HttpDownloaderBridge", proguard)

        # iOS & macOS ATS scoped exclusively to rance10sns.cn
        for rel in ("ios/App/Info.plist", "macos/App/Info.plist"):
            with (REPO_ROOT / rel).open("rb") as f:
                pl = plistlib.load(f)
            ats = pl.get("NSAppTransportSecurity", {})
            self.assertFalse(ats.get("NSAllowsArbitraryLoads", False), rel)
            exc = ats.get("NSExceptionDomains", {}).get("rance10sns.cn", {})
            self.assertTrue(exc.get("NSExceptionAllowsInsecureHTTPLoads"), rel)
            self.assertFalse(exc.get("NSIncludesSubdomains", True), rel)

        # Linux CMake builds static mbedTLS + static libcurl unconditionally for xsystem4
        linux_cmake = (REPO_ROOT / "cmake/linux/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("FetchContent_MakeAvailable(alicehub_curl)", linux_cmake)
        self.assertIn("FetchContent_MakeAvailable(alicehub_mbedtls)", linux_cmake)
        self.assertIn("CURL::libcurl", (REPO_ROOT / "xsystem4/CMakeLists.txt").read_text(encoding="utf-8"))

        # OHOS NAPI & Index.d.ts expose HTTPDownloader bridge symbols
        ohos_dts = (REPO_ROOT / "ohos/entry/src/main/cpp/types/libalicehub_ohos/Index.d.ts").read_text(encoding="utf-8")
        ohos_napi = (REPO_ROOT / "ohos/cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        for sym in ("setHttpBackend", "submitHttpResponse"):
            self.assertIn(sym, ohos_dts)
            self.assertIn(f'"{sym}"', ohos_napi)


if __name__ == "__main__":
    unittest.main()
