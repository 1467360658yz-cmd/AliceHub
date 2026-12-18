#!/usr/bin/env python3
"""Regression & native harness tests for Batch 3 P1 HarmonyOS NEXT optimizations."""
from __future__ import annotations

import ctypes
import os
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import unittest
import zlib
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
OHOS_DIR = REPO_ROOT / "ohos"
ETS_ROOT = OHOS_DIR / "entry/src/main/ets"


def _strip_c_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//.*", "", src)
    return src


def _strip_ts_strings_and_comments(src: str) -> str:
    """Strip comments and string literals for balanced delimiter / keyword checks."""
    out: list[str] = []
    i = 0
    n = len(src)
    while i < n:
        ch = src[i]
        nxt = src[i + 1] if i + 1 < n else ""
        if ch == "/" and nxt == "/":
            i += 2
            while i < n and src[i] != "\n":
                i += 1
        elif ch == "/" and nxt == "*":
            i += 2
            while i + 1 < n and not (src[i] == "*" and src[i + 1] == "/"):
                i += 1
            i += 2
        elif ch in ("'", '"', "`"):
            quote = ch
            i += 1
            while i < n:
                if src[i] == "\\":
                    i += 2
                    continue
                if src[i] == quote:
                    i += 1
                    break
                i += 1
            out.append(" ")
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def _build_raw_zip(entries: list[tuple[bytes, bytes, bool]]) -> bytes:
    """Build a minimal uncompressed ZIP archive with exact raw filename bytes."""
    local_parts: list[bytes] = []
    central_parts: list[bytes] = []
    offset = 0
    for name_bytes, payload, utf8_flag in entries:
        flags = 0x0800 if utf8_flag else 0x0000
        crc = zlib.crc32(payload) & 0xFFFFFFFF
        size = len(payload)
        local_hdr = struct.pack(
            "<IHHHHHIIIHH",
            0x04034B50,
            20,
            flags,
            0,
            0,
            0,
            crc,
            size,
            size,
            len(name_bytes),
            0,
        )
        local_parts.append(local_hdr + name_bytes + payload)
        central_hdr = struct.pack(
            "<IHHHHHHIIIHHHHHII",
            0x02014B50,
            20,
            20,
            flags,
            0,
            0,
            0,
            crc,
            size,
            size,
            len(name_bytes),
            0,
            0,
            0,
            0,
            0,
            offset,
        )
        central_parts.append(central_hdr + name_bytes)
        offset += len(local_hdr) + len(name_bytes) + size

    central_blob = b"".join(central_parts)
    eocd = struct.pack(
        "<IHHHHIIH",
        0x06054B50,
        0,
        0,
        len(entries),
        len(entries),
        len(central_blob),
        offset,
        0,
    )
    return b"".join(local_parts) + central_blob + eocd


NAPI_STUB_HEADER = r"""
#ifndef NAPI_NATIVE_API_H_STUB
#define NAPI_NATIVE_API_H_STUB
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct napi_env__ *napi_env;
typedef struct napi_value__ *napi_value;
typedef struct napi_callback_info__ *napi_callback_info;
typedef struct napi_deferred__ *napi_deferred;
typedef struct napi_async_work__ *napi_async_work;
typedef struct napi_threadsafe_function__ *napi_threadsafe_function;
typedef struct napi_handle_scope__ *napi_handle_scope;

typedef enum {
    napi_ok = 0,
    napi_invalid_arg,
    napi_generic_failure,
} napi_status;

typedef enum {
    napi_undefined = 0,
    napi_null,
    napi_boolean,
    napi_number,
    napi_string,
    napi_symbol,
    napi_object,
    napi_function,
    napi_external,
    napi_bigint,
} napi_valuetype;

typedef enum {
    napi_default = 0,
} napi_property_attributes;

typedef enum {
    napi_tsfn_nonblocking = 0,
    napi_tsfn_blocking = 1,
} napi_threadsafe_function_call_mode;

typedef enum {
    napi_tsfn_release = 0,
    napi_tsfn_abort = 1,
} napi_threadsafe_function_release_mode;

typedef napi_value (*napi_callback)(napi_env env, napi_callback_info info);
typedef void (*napi_finalize)(napi_env env, void *finalize_data, void *finalize_hint);
typedef void (*napi_async_execute_callback)(napi_env env, void *data);
typedef void (*napi_async_complete_callback)(napi_env env, napi_status status, void *data);
typedef void (*napi_threadsafe_function_call_js)(napi_env env, napi_value js_callback, void *context, void *data);
typedef napi_value (*napi_addon_register_func)(napi_env env, napi_value exports);

typedef struct {
    const char *utf8name;
    napi_value name;
    napi_callback method;
    napi_callback getter;
    napi_callback setter;
    napi_value value;
    napi_property_attributes attributes;
    void *data;
} napi_property_descriptor;

typedef struct napi_module {
    int nm_version;
    unsigned int nm_flags;
    const char *nm_filename;
    napi_addon_register_func nm_register_func;
    const char *nm_modname;
    void *nm_priv;
    void *reserved[4];
} napi_module;

void napi_module_register(napi_module *mod);
napi_status napi_get_cb_info(napi_env, napi_callback_info, size_t *, napi_value *, napi_value *, void **);
napi_status napi_typeof(napi_env, napi_value, napi_valuetype *);
napi_status napi_get_value_string_utf8(napi_env, napi_value, char *, size_t, size_t *);
napi_status napi_get_value_bool(napi_env, napi_value, bool *);
napi_status napi_get_value_int32(napi_env, napi_value, int32_t *);
napi_status napi_get_value_uint32(napi_env, napi_value, uint32_t *);
napi_status napi_get_value_double(napi_env, napi_value, double *);
napi_status napi_get_boolean(napi_env, bool, napi_value *);
napi_status napi_create_int32(napi_env, int32_t, napi_value *);
napi_status napi_create_int64(napi_env, int64_t, napi_value *);
napi_status napi_create_string_utf8(napi_env, const char *, size_t, napi_value *);
napi_status napi_get_undefined(napi_env, napi_value *);
napi_status napi_create_object(napi_env, napi_value *);
napi_status napi_set_named_property(napi_env, napi_value, const char *, napi_value);
napi_status napi_get_named_property(napi_env, napi_value, const char *, napi_value *);
napi_status napi_has_named_property(napi_env, napi_value, const char *, bool *);
napi_status napi_get_property_names(napi_env, napi_value, napi_value *);
napi_status napi_get_property(napi_env, napi_value, napi_value, napi_value *);
napi_status napi_is_array(napi_env, napi_value, bool *);
napi_status napi_get_array_length(napi_env, napi_value, uint32_t *);
napi_status napi_get_element(napi_env, napi_value, uint32_t, napi_value *);
napi_status napi_call_function(napi_env, napi_value, napi_value, size_t, const napi_value *, napi_value *);
napi_status napi_define_properties(napi_env, napi_value, size_t, const napi_property_descriptor *);
napi_status napi_create_promise(napi_env, napi_deferred *, napi_value *);
napi_status napi_resolve_deferred(napi_env, napi_deferred, napi_value);
napi_status napi_create_async_work(napi_env, napi_value, napi_value, napi_async_execute_callback,
                                   napi_async_complete_callback, void *, napi_async_work *);
napi_status napi_queue_async_work(napi_env, napi_async_work);
napi_status napi_delete_async_work(napi_env, napi_async_work);
napi_status napi_create_threadsafe_function(napi_env, napi_value, napi_value, napi_value,
                                            size_t, size_t, void *, napi_finalize, void *,
                                            napi_threadsafe_function_call_js, napi_threadsafe_function *);
napi_status napi_call_threadsafe_function(napi_threadsafe_function, void *, napi_threadsafe_function_call_mode);
napi_status napi_release_threadsafe_function(napi_threadsafe_function, napi_threadsafe_function_release_mode);
napi_status napi_open_handle_scope(napi_env, napi_handle_scope *);
napi_status napi_close_handle_scope(napi_env, napi_handle_scope);
napi_status napi_is_exception_pending(napi_env, bool *);
napi_status napi_get_and_clear_last_exception(napi_env, napi_value *);

#ifdef __cplusplus
}
#endif
#endif
"""

HILOG_STUB_HEADER = r"""
#ifndef HILOG_LOG_H_STUB
#define HILOG_LOG_H_STUB
#ifdef __cplusplus
extern "C" {
#endif
typedef enum { LOG_APP = 0 } LogType;
typedef enum { LOG_DEBUG = 3, LOG_INFO = 4, LOG_WARN = 5, LOG_ERROR = 6 } LogLevel;
int OH_LOG_Print(LogType type, LogLevel level, unsigned int domain, const char *tag, const char *fmt, ...);
#ifdef __cplusplus
}
#endif
#endif
"""


class OhosP1PerfTests(unittest.TestCase):
    def test_archive_ohos_extract_fd_and_cancellation(self) -> None:
        arc_c = OHOS_DIR / "cpp/archive_ohos.c"
        arc_h = OHOS_DIR / "cpp/archive_ohos.h"
        self.assertIn("archive_ohos_extract_fd", arc_h.read_text(encoding="utf-8"))

        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "C compiler required to compile-test archive_ohos.c")

        PROGRESS_CB = ctypes.CFUNCTYPE(
            ctypes.c_int,
            ctypes.c_int,
            ctypes.c_int64,
            ctypes.c_char_p,
            ctypes.c_void_p,
        )

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            so_path = tmp_path / "libarchive_ohos_p1.so"
            cmd = [
                cc,
                "-std=c11",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-shared",
                "-fPIC",
                f"-I{OHOS_DIR / 'cpp'}",
                f"-I{REPO_ROOT / 'xsystem4/subprojects/libsys4/include'}",
                f"-I{REPO_ROOT / 'xsystem4/subprojects/libsys4/src'}",
                str(arc_c),
                "-o",
                str(so_path),
                "-larchive",
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(
                proc.returncode,
                0,
                f"archive_ohos.c failed to compile cleanly:\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}",
            )

            lib = ctypes.CDLL(str(so_path))
            lib.archive_ohos_extract_fd.argtypes = [
                ctypes.c_int,
                ctypes.c_char_p,
                ctypes.c_void_p,
                ctypes.c_void_p,
                ctypes.c_void_p,
                ctypes.c_char_p,
                ctypes.c_size_t,
            ]
            lib.archive_ohos_extract_fd.restype = ctypes.c_int

            lib.ohos_extract_archive.argtypes = [
                ctypes.c_char_p,
                ctypes.c_char_p,
                ctypes.c_void_p,
                ctypes.c_void_p,
                ctypes.c_void_p,
                ctypes.c_char_p,
                ctypes.c_size_t,
            ]
            lib.ohos_extract_archive.restype = ctypes.c_int

            # 1. Direct FD extraction with non-zero initial offset, CJK entries, and path traversal entry
            zip_entries = [
                ("ランス10/ソート表.txt".encode("cp932"), b"sjis-fd-payload", False),
                ("兰斯10/说明.txt".encode("gbk"), b"gbk-fd-payload", False),
                ("游戏/𠀀测试.txt".encode("gb18030"), b"gb18030-fd-payload", False),
                ("UTF8_目录/game.ain".encode("utf-8"), b"AIN0" + b"\x42" * 1024, True),
                (b"../escape_outside.txt", b"must-not-escape", True),
            ]
            zip_path = tmp_path / "fd_test.zip"
            zip_path.write_bytes(_build_raw_zip(zip_entries))

            out_fd_dir = tmp_path / "out_fd"
            err_buf = ctypes.create_string_buffer(512)
            progress_events: list[tuple[int, int, str]] = []

            @PROGRESS_CB
            def record_progress(files_done: int, bytes_done: int, entry_name: bytes, _ud: int) -> int:
                progress_events.append(
                    (files_done, bytes_done, entry_name.decode("utf-8", "replace") if entry_name else "")
                )
                return 1

            raw_fd = os.open(zip_path, os.O_RDONLY)
            try:
                # Seek away from 0 to verify archive_ohos_extract_fd rewinds via lseek(dup_fd, 0, SEEK_SET)
                os.lseek(raw_fd, 17, os.SEEK_SET)
                rc = lib.archive_ohos_extract_fd(
                    raw_fd,
                    str(out_fd_dir).encode("utf-8"),
                    record_progress,
                    None,
                    None,
                    err_buf,
                    len(err_buf),
                )
                self.assertEqual(
                    rc,
                    4,
                    f"archive_ohos_extract_fd failed: rc={rc}, err={err_buf.value.decode('utf-8', 'replace')}",
                )
                self.assertGreaterEqual(len(progress_events), 1)

                # Caller's fd must still be open & valid because dup(fd) was used
                st = os.fstat(raw_fd)
                self.assertGreater(st.st_size, 0)
                os.lseek(raw_fd, 0, os.SEEK_SET)
                self.assertEqual(os.read(raw_fd, 4), b"PK\x03\x04")
            finally:
                os.close(raw_fd)

            self.assertFalse((tmp_path / "escape_outside.txt").exists())
            self.assertEqual((out_fd_dir / "ランス10/ソート表.txt").read_bytes(), b"sjis-fd-payload")
            self.assertEqual((out_fd_dir / "兰斯10/说明.txt").read_bytes(), b"gbk-fd-payload")
            self.assertEqual((out_fd_dir / "游戏/𠀀测试.txt").read_bytes(), b"gb18030-fd-payload")
            self.assertEqual((out_fd_dir / "UTF8_目录/game.ain").read_bytes(), b"AIN0" + b"\x42" * 1024)

            # 2. Invalid fd must fail cleanly with error message
            bad_err = ctypes.create_string_buffer(256)
            rc_bad = lib.archive_ohos_extract_fd(
                -1,
                str(tmp_path / "bad_out").encode("utf-8"),
                None,
                None,
                None,
                bad_err,
                len(bad_err),
            )
            self.assertEqual(rc_bad, -1)
            self.assertTrue(len(bad_err.value) > 0)

            # 3. Pre-cancelled atomic flag aborts immediately before extracting files
            pre_cancel_flag = ctypes.c_int(1)
            pre_cancel_dir = tmp_path / "out_pre_cancel"
            raw_fd2 = os.open(zip_path, os.O_RDONLY)
            try:
                rc_pre = lib.archive_ohos_extract_fd(
                    raw_fd2,
                    str(pre_cancel_dir).encode("utf-8"),
                    None,
                    None,
                    ctypes.byref(pre_cancel_flag),
                    err_buf,
                    len(err_buf),
                )
                self.assertEqual(rc_pre, -1)
                self.assertIn("cancelled", err_buf.value.decode("utf-8", "replace").lower())
                self.assertFalse(pre_cancel_dir.exists())
            finally:
                os.close(raw_fd2)

            # 4. Mid-extraction cancellation via volatile cancel_flag (multi-MB archive)
            large_entries = [
                (f"data/chunk_{i:02d}.bin".encode("utf-8"), bytes([i & 0xFF]) * (320 * 1024), True)
                for i in range(10)
            ]
            large_zip = tmp_path / "large_cancel.zip"
            large_zip.write_bytes(_build_raw_zip(large_entries))

            mid_cancel_flag = ctypes.c_int(0)
            mid_cancel_dir = tmp_path / "out_mid_cancel"
            cb_hits = 0

            @PROGRESS_CB
            def trigger_cancel_via_flag(files_done: int, bytes_done: int, _entry: bytes, _ud: int) -> int:
                nonlocal cb_hits
                cb_hits += 1
                if bytes_done >= 512 * 1024:
                    # Flip shared cancel flag while still returning 1 from callback
                    # to prove the atomic cancel_flag itself halts extraction.
                    mid_cancel_flag.value = 1
                return 1

            raw_fd3 = os.open(large_zip, os.O_RDONLY)
            try:
                rc_mid = lib.archive_ohos_extract_fd(
                    raw_fd3,
                    str(mid_cancel_dir).encode("utf-8"),
                    trigger_cancel_via_flag,
                    None,
                    ctypes.byref(mid_cancel_flag),
                    err_buf,
                    len(err_buf),
                )
                self.assertEqual(rc_mid, -1)
                self.assertIn("cancelled", err_buf.value.decode("utf-8", "replace").lower())
                self.assertGreaterEqual(cb_hits, 1)
                extracted_files = list((mid_cancel_dir / "data").glob("*.bin")) if (mid_cancel_dir / "data").exists() else []
                self.assertLess(len(extracted_files), len(large_entries))
                # Any file left on disk must be complete (interrupted file unlinked)
                for f in extracted_files:
                    self.assertEqual(f.stat().st_size, 320 * 1024)
            finally:
                os.close(raw_fd3)

            # 5. Mid-extraction cancellation via progress callback returning 0
            cb_cancel_dir = tmp_path / "out_cb_cancel"

            @PROGRESS_CB
            def cancel_from_cb(_files_done: int, bytes_done: int, _entry: bytes, _ud: int) -> int:
                return 0 if bytes_done >= 512 * 1024 else 1

            raw_fd4 = os.open(large_zip, os.O_RDONLY)
            try:
                rc_cb = lib.archive_ohos_extract_fd(
                    raw_fd4,
                    str(cb_cancel_dir).encode("utf-8"),
                    cancel_from_cb,
                    None,
                    None,
                    err_buf,
                    len(err_buf),
                )
                self.assertEqual(rc_cb, -1)
                self.assertIn("cancelled", err_buf.value.decode("utf-8", "replace").lower())
                extracted_cb = list((cb_cancel_dir / "data").glob("*.bin")) if (cb_cancel_dir / "data").exists() else []
                self.assertLess(len(extracted_cb), len(large_entries))
            finally:
                os.close(raw_fd4)

            # 6. Backward-compatible path-based ohos_extract_archive still succeeds
            out_path_dir = tmp_path / "out_path"
            rc_path = lib.ohos_extract_archive(
                str(zip_path).encode("utf-8"),
                str(out_path_dir).encode("utf-8"),
                None,
                None,
                None,
                err_buf,
                len(err_buf),
            )
            self.assertEqual(rc_path, 4)

    def test_alicehub_ohos_napi_compiles_cleanly_and_async_contracts(self) -> None:
        napi_cpp = OHOS_DIR / "cpp/alicehub_ohos_napi.cpp"
        napi_src = napi_cpp.read_text(encoding="utf-8")
        stripped = _strip_c_comments(napi_src)

        # Zero pthread_join anywhere in NAPI bridge; detached threads + napi_create_async_work instead
        self.assertNotIn("pthread_join", stripped)
        self.assertIn("PTHREAD_CREATE_DETACHED", stripped)
        self.assertIn("napi_create_async_work", stripped)

        # NapiLaunchGame must not block with wait_for on the calling JS thread
        m_launch = re.search(
            r"napi_value\s+NapiLaunchGame\s*\([^)]*\)\s*\{(.*?)^\}",
            stripped,
            re.S | re.M,
        )
        self.assertIsNotNone(m_launch)
        self.assertNotIn("wait_for", m_launch.group(1))
        self.assertNotIn("pthread_join", m_launch.group(1))
        self.assertIn("schedule_launch_async_work", m_launch.group(1))

        # NapiExtractArchiveFd duplicates fd synchronously and delegates to archive_ohos_extract_fd
        m_extract_fd = re.search(
            r"napi_value\s+NapiExtractArchiveFd\s*\([^)]*\)\s*\{(.*?)^\}",
            stripped,
            re.S | re.M,
        )
        self.assertIsNotNone(m_extract_fd)
        self.assertIn("dup(src_fd)", m_extract_fd.group(1))
        self.assertIn("archive_ohos_extract_fd", stripped)

        # All expected exports registered in Init()
        for export_name in (
            '"launchGame"',
            '"launchGameAsync"',
            '"extractArchive"',
            '"extractArchiveFd"',
            '"cancelArchiveExtraction"',
            '"cancelArchiveExtract"',
        ):
            self.assertIn(export_name, stripped)

        # TypeScript declaration file matches N-API exports and preserves GamePage.ets compatibility
        dts = (OHOS_DIR / "entry/src/main/cpp/types/libalicehub_ohos/Index.d.ts").read_text(encoding="utf-8")
        self.assertRegex(dts, r"export const launchGame:\s*\([\s\S]*?\)\s*=>\s*boolean;")
        self.assertRegex(dts, r"export const launchGameAsync:\s*\([\s\S]*?\)\s*=>\s*Promise<boolean>;")
        self.assertRegex(dts, r"export const extractArchiveFd:\s*\([\s\S]*?fd:\s*number[\s\S]*?\)\s*=>\s*Promise<ExtractResult>;")
        self.assertIn("export const cancelArchiveExtract: () => void;", dts)
        self.assertIn("export const cancelArchiveExtraction: () => void;", dts)

        # Compile-check alicehub_ohos_napi.cpp with strict C++17 warnings using stub NAPI/HiLog headers
        cxx = shutil.which("g++") or shutil.which("clang++") or shutil.which("c++")
        self.assertIsNotNone(cxx, "C++ compiler required to compile-check alicehub_ohos_napi.cpp")
        with tempfile.TemporaryDirectory() as tmp:
            inc = Path(tmp) / "include"
            (inc / "napi").mkdir(parents=True)
            (inc / "hilog").mkdir(parents=True)
            (inc / "napi/native_api.h").write_text(NAPI_STUB_HEADER, encoding="utf-8")
            (inc / "hilog/log.h").write_text(HILOG_STUB_HEADER, encoding="utf-8")
            obj_path = Path(tmp) / "alicehub_ohos_napi.o"
            cmd = [
                cxx,
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-c",
                f"-I{inc}",
                f"-I{OHOS_DIR / 'cpp'}",
                str(napi_cpp),
                "-o",
                str(obj_path),
            ]
            proc = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(
                proc.returncode,
                0,
                f"alicehub_ohos_napi.cpp failed C++17 compile check:\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}",
            )

    def test_index_lazy_for_each_and_bounded_icon_lru_cache(self) -> None:
        index_src = (ETS_ROOT / "pages/Index.ets").read_text(encoding="utf-8")
        ds_src = (ETS_ROOT / "services/GameDataSource.ets").read_text(encoding="utf-8")
        cache_src = (ETS_ROOT / "services/IconCacheService.ets").read_text(encoding="utf-8")

        # 1. Clean IDataSource implementation
        self.assertIn("implements IDataSource", ds_src)
        for token in (
            "totalCount(): number",
            "getData(index: number): GameListItem",
            "registerDataChangeListener(listener: DataChangeListener)",
            "unregisterDataChangeListener(listener: DataChangeListener)",
            "onDataReloaded()",
        ):
            self.assertIn(token, ds_src)

        # 2. Index.ets uses LazyForEach + cachedCount instead of eager ForEach over items
        self.assertIn("LazyForEach(this.dataSource", index_src)
        self.assertIn(".cachedCount(", index_src)
        self.assertNotIn("ForEach(this.items", index_src)

        # 3. Bounded async LRU PixelMap cache with desiredSize and explicit release()
        self.assertIn("image.createImageSource", cache_src)
        self.assertIn("createPixelMap(decodingOptions)", cache_src)
        self.assertIn("desiredSize", cache_src)
        self.assertIn("getRawFileContent(", cache_src)
        self.assertNotIn("getRawFileContentSync(", cache_src)
        self.assertIn("pm.release()", cache_src)
        self.assertIn("evictIfNeeded", cache_src)
        self.assertIn("releaseAll()", cache_src)

        # 4. Index.ets wires CachedGameIcon & releases native PixelMaps in aboutToDisappear()
        self.assertIn("CachedGameIcon({", index_src)
        self.assertIn("IconCacheService.getInstance().releaseAll()", index_src)
        self.assertRegex(index_src, r"aboutToDisappear\(\):\s*void\s*\{[\s\S]*?IconCacheService\.getInstance\(\)\.releaseAll\(\)")
        self.assertRegex(index_src, r"aboutToDisappear\(\):\s*void\s*\{[\s\S]*?this\.unbindPixelMap\(\)")

        # 5. Functional LRU + refcount eviction simulation matching IconCacheService algorithm
        max_entries = 3
        cache: dict[str, str] = {}
        ref_counts: dict[str, int] = {}
        deferred: set[str] = set()
        released: list[str] = []

        def put(k: str, pm: str) -> None:
            cache[k] = pm
            while len(cache) > max_entries:
                victim = next((ck for ck, cpm in cache.items() if ck != k and ref_counts.get(cpm, 0) == 0), None)
                if victim is None:
                    victim = next((ck for ck in cache if ck != k), None)
                if victim is None:
                    break
                vpm = cache.pop(victim)
                if ref_counts.get(vpm, 0) > 0:
                    deferred.add(vpm)
                else:
                    released.append(vpm)

        put("a", "pm_a")
        ref_counts["pm_a"] = 1  # pinned by visible card
        put("b", "pm_b")
        put("c", "pm_c")
        put("d", "pm_d")  # should evict unpinned 'b' rather than pinned 'a'
        self.assertNotIn("b", cache)
        self.assertIn("a", cache)
        self.assertEqual(released, ["pm_b"])

        # Release ref on 'a' after it gets evicted under full pinning
        ref_counts["pm_c"] = 1
        ref_counts["pm_d"] = 1
        put("e", "pm_e")  # all pinned -> evicts oldest 'a' into deferredRelease
        self.assertNotIn("a", cache)
        self.assertIn("pm_a", deferred)
        self.assertNotIn("pm_a", released)
        ref_counts["pm_a"] = 0
        if "pm_a" in deferred:
            deferred.remove("pm_a")
            released.append("pm_a")
        self.assertEqual(released, ["pm_b", "pm_a"])

    def test_http_util_async_disk_write_and_sha256(self) -> None:
        http_src = (ETS_ROOT / "services/HttpUtil.ets").read_text(encoding="utf-8")
        stripped = _strip_c_comments(http_src)

        # Must have zero synchronous disk write / SHA-256 calls blocking UI thread
        for forbidden in (
            "fs.writeSync",
            "fs.openSync",
            "fs.closeSync",
            "fs.renameSync",
            "md.updateSync",
            "md.digestSync",
            "removeRecursiveSync",
            "ensureDirSync",
        ):
            self.assertNotIn(forbidden, stripped, f"HttpUtil.ets must not call {forbidden}")

        # Must use async CoreFileKit & CryptoArchitectureKit APIs with serialized drain
        for required in (
            "await fs.open(",
            "await fs.write(",
            "await fs.close(",
            "await fs.rename(",
            "await md.update(",
            "await md.digest()",
            "await removeRecursiveAsync(",
            "await drainAllWrites()",
        ):
            self.assertIn(required, stripped)

        # Verify strict ordering: drainAllWrites() -> closeOutAsync() -> await md.digest() -> await fs.rename()
        pos_drain = stripped.index("await drainAllWrites();")
        pos_close = stripped.index("await closeOutAsync();", pos_drain)
        pos_digest = stripped.index("await md.digest();", pos_close)
        pos_rename = stripped.index("await fs.rename(partPath, destPath);", pos_digest)
        self.assertLess(pos_drain, pos_close)
        self.assertLess(pos_close, pos_digest)
        self.assertLess(pos_digest, pos_rename)

    def test_direct_fd_import_fallback_and_cancel_ui(self) -> None:
        storage_src = (ETS_ROOT / "services/GameStorageService.ets").read_text(encoding="utf-8")
        index_src = (ETS_ROOT / "pages/Index.ets").read_text(encoding="utf-8")

        m_import = re.search(
            r"public async importLocalArchive\b(.*?)^  \}",
            storage_src,
            re.S | re.M,
        )
        self.assertIsNotNone(m_import)
        body = m_import.group(1)

        # Primary direct-FD extraction runs before copy-then-extract fallback
        pos_open = body.index("await fs.open(pickedUri, fs.OpenMode.READ_ONLY)")
        pos_extract_fd = body.index("await alicehub.extractArchiveFd(")
        pos_close_fd = body.index("await fs.close(pickedFile.fd)")
        pos_fallback_copy = body.index("await copyFileStreamAsync(")
        pos_fallback_extract = body.index("await alicehub.extractArchive(")

        self.assertLess(pos_open, pos_extract_fd)
        self.assertLess(pos_extract_fd, pos_close_fd)
        self.assertLess(pos_close_fd, pos_fallback_copy)
        self.assertLess(pos_fallback_copy, pos_fallback_extract)

        # Cancellation hooked to native cancelArchiveExtract() and checked before fallback
        self.assertIn("alicehub.cancelArchiveExtract()", body)
        self.assertIn("cancelToken.onCancel(", body)
        self.assertIn("cancelToken.removeOnCancel(", body)
        pos_cancel_check = body.index("if (cancelToken !== undefined && cancelToken.isCancelled())", pos_close_fd)
        self.assertLess(pos_cancel_check, pos_fallback_copy)

        # Index.ets provides Cancel button and Back-button cancellation during import
        self.assertIn("cancelActiveImport()", index_src)
        self.assertIn("new CancelToken()", index_src)
        self.assertIn("取消导入", index_src)
        self.assertRegex(index_src, r"if\s*\(this\.importing\)\s*\{\s*this\.cancelActiveImport\(\);\s*return true;")

    def test_arkts_strict_syntax_and_imports(self) -> None:
        ets_files = [
            ETS_ROOT / "pages/Index.ets",
            ETS_ROOT / "services/GameDataSource.ets",
            ETS_ROOT / "services/IconCacheService.ets",
            ETS_ROOT / "services/HttpUtil.ets",
            ETS_ROOT / "services/GameStorageService.ets",
        ]
        for path in ets_files:
            self.assertTrue(path.is_file(), f"Missing expected ArkTS file: {path}")
            src = path.read_text(encoding="utf-8")
            code = _strip_ts_strings_and_comments(src)

            # ArkTS strict rules: no any/unknown, no var, no delete operator
            self.assertIsNone(re.search(r":\s*any\b", code), f"{path.name} contains ': any'")
            self.assertIsNone(re.search(r"\bas\s+any\b", code), f"{path.name} contains 'as any'")
            self.assertIsNone(re.search(r"<\s*any\s*>", code), f"{path.name} contains '<any>'")
            self.assertIsNone(re.search(r":\s*unknown\b", code), f"{path.name} contains ': unknown'")
            self.assertIsNone(re.search(r"\bas\s+unknown\b", code), f"{path.name} contains 'as unknown'")
            self.assertIsNone(re.search(r"\bvar\s+\w+", code), f"{path.name} contains 'var'")
            self.assertIsNone(re.search(r"\bdelete\s+\w+", code), f"{path.name} contains 'delete' operator")

            # Verify balanced braces, parentheses, brackets
            stack: list[str] = []
            pairs = {")": "(", "]": "[", "}": "{"}
            for ch in code:
                if ch in "([{":
                    stack.append(ch)
                elif ch in ")]}":
                    self.assertTrue(stack and stack[-1] == pairs[ch], f"Unbalanced {ch!r} in {path.name}")
                    stack.pop()
            self.assertEqual(stack, [], f"Unclosed delimiters {stack} in {path.name}")

            # Verify all relative imports resolve to real .ets files
            for rel_imp in re.findall(r"from\s+['\"](\.\.?/[^'\"]+)['\"]", src):
                target = (path.parent / (rel_imp + ".ets")).resolve()
                self.assertTrue(target.is_file(), f"Broken relative import {rel_imp!r} in {path.name} -> {target}")


if __name__ == "__main__":
    unittest.main()
