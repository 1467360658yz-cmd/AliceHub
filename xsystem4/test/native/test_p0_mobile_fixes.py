#!/usr/bin/env python3
"""Regression tests for Batch 2 P0 fixes in Android and HarmonyOS NEXT."""
from __future__ import annotations

import ctypes
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zlib
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
ANDROID_DIR = REPO_ROOT / "project"
OHOS_DIR = REPO_ROOT / "ohos"


def _strip_c_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//.*", "", src)
    return src


def _build_raw_zip(entries: list[tuple[bytes, bytes, bool]]) -> bytes:
    """Build a minimal uncompressed ZIP archive with exact raw filename bytes.

    Each tuple is (raw_name_bytes, file_payload, set_utf8_flag).
    """
    local_parts: list[bytes] = []
    central_parts: list[bytes] = []
    offset = 0
    for name_bytes, payload, utf8_flag in entries:
        flags = 0x0800 if utf8_flag else 0x0000
        crc = zlib.crc32(payload) & 0xFFFFFFFF
        size = len(payload)
        local_hdr = struct.pack(
            "<IHHHHHIIIHH",
            0x04034B50,  # Local file header signature
            20,          # Version needed to extract
            flags,
            0,           # Compression method: stored
            0, 0,        # Mod time, mod date
            crc,
            size,
            size,
            len(name_bytes),
            0,           # Extra field length
        )
        local_parts.append(local_hdr + name_bytes + payload)
        central_hdr = struct.pack(
            "<IHHHHHHIIIHHHHHII",
            0x02014B50,  # Central directory header signature
            20,          # Version made by
            20,          # Version needed
            flags,
            0,           # Compression method: stored
            0, 0,        # Mod time, mod date
            crc,
            size,
            size,
            len(name_bytes),
            0,           # Extra length
            0,           # Comment length
            0,           # Disk number start
            0,           # Internal attrs
            0,           # External attrs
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


class AndroidP0FixesTests(unittest.TestCase):
    def test_android15_fgs_ontimeout_r8_keep_rule(self) -> None:
        proguard = (ANDROID_DIR / "app/proguard-rules.pro").read_text(encoding="utf-8")
        self.assertRegex(
            proguard,
            r"-keepclassmembers\s+class\s+io\.github\.kichikuou\.xsystem4\.InstallForegroundService\s*\{\s*public\s+void\s+onTimeout\(int,\s*int\);\s*\}",
        )

        fgs_kt = (
            ANDROID_DIR
            / "app/src/main/java/io/github/kichikuou/xsystem4/InstallForegroundService.kt"
        ).read_text(encoding="utf-8")
        self.assertRegex(
            fgs_kt,
            r"fun\s+onTimeout\(\s*startId:\s*Int,\s*(?:@\w+(?:\([^)]*\))?\s+)*fgsType:\s*Int\s*\)",
        )

    def test_network_security_config_disables_global_cleartext(self) -> None:
        xml_path = ANDROID_DIR / "app/src/main/res/xml/network_security_config.xml"
        root = ET.fromstring(xml_path.read_text(encoding="utf-8"))
        self.assertEqual(root.tag, "network-security-config")

        base_configs = root.findall("base-config")
        self.assertEqual(len(base_configs), 1, "Expected single <base-config> element")
        self.assertEqual(
            base_configs[0].attrib.get("cleartextTrafficPermitted"),
            "false",
            "<base-config> must disable global cleartext traffic",
        )

        allowed_domains: set[str] = set()
        for dc in root.findall("domain-config"):
            if dc.attrib.get("cleartextTrafficPermitted") == "true":
                for dom in dc.findall("domain"):
                    if dom.text:
                        allowed_domains.add(dom.text.strip())
        self.assertIn("127.0.0.1", allowed_domains)
        self.assertIn("localhost", allowed_domains)
        for public_domain in ("github.com", "store.000.moe", "000.moe"):
            self.assertNotIn(public_domain, allowed_domains)

    def test_app_updater_security_hardening_contracts(self) -> None:
        updater_kt = (
            ANDROID_DIR / "app/src/main/java/io/github/kichikuou/xsystem4/AppUpdater.kt"
        ).read_text(encoding="utf-8")
        update_check_kt = (
            ANDROID_DIR / "app/src/main/java/io/github/kichikuou/xsystem4/UpdateCheck.kt"
        ).read_text(encoding="utf-8")

        # 1. Signing certificate SHA-256 verification on API 28+ and API 26-27
        self.assertIn("GET_SIGNING_CERTIFICATES", updater_kt)
        self.assertIn("GET_SIGNATURES", updater_kt)
        self.assertIn("getPackageInfo(context.packageName", updater_kt)
        self.assertIn("getPackageArchiveInfo(file.absolutePath", updater_kt)
        self.assertIn("installedCerts.isNotEmpty() && installedCerts == archiveCerts", updater_kt)

        # 2. Mandatory SHA-256 digest in verifyApkIntegrity (no silent skip on blank digest)
        m_verify = re.search(r"fun verifyApkIntegrity\b(.*?)^\s*\}", updater_kt, re.S | re.M)
        self.assertIsNotNone(m_verify)
        verify_body = m_verify.group(1)
        self.assertNotIn("if (!expectedSha256.isNullOrBlank())", verify_body)
        self.assertIn("SHA256_HEX_REGEX.matches(expected)", verify_body)

        # 3. GitHub SHA256SUMS.txt fallback wired in UpdateCheck & AppUpdater
        self.assertIn("parseSha256Sums", update_check_kt)
        self.assertIn("fetchSha256ForAsset", update_check_kt)
        self.assertIn("UpdateCheck.fetchSha256ForAsset", updater_kt)

        # 4. HTTPS redirect host allowlist
        self.assertIn("isAllowedUpdateUrl", updater_kt)
        for token in (
            '"github.com"',
            '".githubusercontent.com"',
            '"store.000.moe"',
            '".000.moe"',
            '".r2.cloudflarestorage.com"',
        ):
            self.assertIn(token, updater_kt)


class OhosP0FixesTests(unittest.TestCase):
    def test_surface_destroyed_hook_does_not_kill_running_game(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        m_hook = re.search(
            r"void\s+on_surface_destroyed_bridge_hook\s*\(\s*void\s*\)\s*\{(.*?)^\}",
            napi_src,
            re.S | re.M,
        )
        self.assertIsNotNone(m_hook, "on_surface_destroyed_bridge_hook not found")
        hook_code = _strip_c_comments(m_hook.group(1))
        self.assertNotIn(
            "push_sdl_quit_event",
            hook_code,
            "Transient OnSurfaceDestroyed must not push SDL_QUIT and kill the game",
        )

        # Explicit exit paths remain intact
        game_page = (OHOS_DIR / "entry/src/main/ets/pages/GamePage.ets").read_text(encoding="utf-8")
        m_disappear = re.search(r"aboutToDisappear\(\):\s*void\s*\{(.*?)^  \}", game_page, re.S | re.M)
        self.assertIsNotNone(m_disappear)
        self.assertIn("alicehub.stopGame()", m_disappear.group(1))

        m_exit = re.search(r"private requestExitGame\(\):\s*void\s*\{(.*?)^  \}", game_page, re.S | re.M)
        self.assertIsNotNone(m_exit)
        self.assertIn("alicehub.stopGame()", m_exit.group(1))

        patch_src = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        self.assertIn("OPENHARMONY_GLES_SyncSurfaceLocked", patch_src)

    def test_multi_instance_save_dir_resolution_in_build_launch_config(self) -> None:
        storage_src = (
            OHOS_DIR / "entry/src/main/ets/services/GameStorageService.ets"
        ).read_text(encoding="utf-8")

        m_build = re.search(
            r"public buildLaunchConfig\b(.*?)^  \}", storage_src, re.S | re.M
        )
        self.assertIsNotNone(m_build)
        build_body = m_build.group(1)
        self.assertIn("resolveInstalledGameForLaunch(gameId, gameDir)", build_body)
        self.assertNotIn("findInstalledByIdOrDir(gameId)", build_body)

        m_resolve = re.search(
            r"private resolveInstalledGameForLaunch\b(.*?)^  \}", storage_src, re.S | re.M
        )
        self.assertIsNotNone(m_resolve)
        resolve_body = m_resolve.group(1)
        pos_dir_path = resolve_body.index("normalizeDirPath(list[i].dirPath) === normTarget")
        pos_dir_name = resolve_body.index("list[i].dirName === folderName")
        pos_game_id = resolve_body.index("list[i].id === gameId || list[i].catalogId === gameId")
        self.assertLess(pos_dir_path, pos_dir_name)
        self.assertLess(pos_dir_name, pos_game_id)

        # Functional simulation of the exact lookup order across two instances of the same catalog game
        installed = [
            {
                "id": "rance10",
                "catalogId": "rance10",
                "dirName": "Rance10",
                "dirPath": "/data/storage/el2/base/files/games/Rance10",
                "saveDir": "/data/storage/el2/base/files/saves/rance10",
            },
            {
                "id": "dir:Rance10_2",
                "catalogId": "rance10",
                "dirName": "Rance10_2",
                "dirPath": "/data/storage/el2/base/files/games/Rance10_2",
                "saveDir": "/data/storage/el2/base/files/saves/Rance10_2",
            },
        ]

        def normalize_dir_path(p: str) -> str:
            s = re.sub(r"/+", "/", p.strip().replace("\\", "/"))
            while len(s) > 1 and s.endswith("/"):
                s = s[:-1]
            return s

        def resolve_for_launch(game_id: str, game_dir: str) -> dict[str, str] | None:
            norm_target = normalize_dir_path(game_dir)
            if norm_target:
                for item in installed:
                    if normalize_dir_path(item["dirPath"]) == norm_target:
                        return item
                folder = norm_target.rsplit("/", 1)[-1]
                if folder:
                    for item in installed:
                        if item["dirName"] == folder:
                            return item
            if game_id:
                for item in installed:
                    if item["id"] == game_id or item["catalogId"] == game_id:
                        return item
            return None

        # Primary instance resolves primary saveDir
        inst1 = resolve_for_launch("rance10", "/data/storage/el2/base/files/games/Rance10")
        assert inst1 is not None
        self.assertEqual(inst1["saveDir"], "/data/storage/el2/base/files/saves/rance10")

        # Secondary instance launched with catalogId & trailing slash MUST get isolated saveDir
        inst2 = resolve_for_launch("rance10", "/data/storage/el2/base/files/games/Rance10_2/")
        assert inst2 is not None
        self.assertEqual(inst2["saveDir"], "/data/storage/el2/base/files/saves/Rance10_2")

        # Folder basename fallback resolves secondary instance even with aliased parent prefix
        inst2_alias = resolve_for_launch("rance10", "/mnt/alias/games/Rance10_2")
        assert inst2_alias is not None
        self.assertEqual(inst2_alias["saveDir"], "/data/storage/el2/base/files/saves/Rance10_2")

    def test_archive_ohos_cjk_decoding_and_zip_extraction_without_iconv(self) -> None:
        arc_c = OHOS_DIR / "cpp/archive_ohos.c"
        arc_src = arc_c.read_text(encoding="utf-8")
        self.assertNotIn("#include <iconv.h>", arc_src)
        self.assertIn('#include "system4/s2utbl.h"', arc_src)
        self.assertIn('#include "gbk_table.h"', arc_src)

        cmake_cpp = (OHOS_DIR / "cpp/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("xsystem4/subprojects/libsys4/include", cmake_cpp)
        self.assertIn("xsystem4/subprojects/libsys4/src", cmake_cpp)

        cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
        self.assertIsNotNone(cc, "C compiler required to compile-test archive_ohos.c")

        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            so_path = tmp_path / "libarchive_ohos_test.so"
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
                f"Failed to compile archive_ohos.c:\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}",
            )

            lib = ctypes.CDLL(str(so_path))
            libc = ctypes.CDLL(None)
            libc.free.argtypes = [ctypes.c_void_p]
            libc.free.restype = None

            lib.ohos_decode_archive_entry_name_utf8.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
            lib.ohos_decode_archive_entry_name_utf8.restype = ctypes.c_void_p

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

            def decode_raw(raw_bytes: bytes) -> str:
                ptr = lib.ohos_decode_archive_entry_name_utf8(None, raw_bytes)
                self.assertTrue(ptr, f"Decoder returned NULL for {raw_bytes!r}")
                try:
                    return ctypes.string_at(ptr).decode("utf-8")
                finally:
                    libc.free(ptr)

            # Direct decoder verification across UTF-8, CP932/Shift-JIS, GBK, GB18030 (2B & 4B), CP1252
            cases = [
                ("ランス10/セーブデータ.txt", "ランス10/セーブデータ.txt".encode("cp932")),
                ("説明書.txt", "説明書.txt".encode("cp932")),
                ("ソート表/機能一覧①.dat", "ソート表/機能一覧①.dat".encode("cp932")),
                ("ﾃｽﾄ.txt", "ﾃｽﾄ.txt".encode("cp932")),
                ("兰斯10/汉化补丁/说明.txt", "兰斯10/汉化补丁/说明.txt".encode("gbk")),
                ("【中文】/简体说明.txt", "【中文】/简体说明.txt".encode("gbk")),
                ("价格€2026.txt", "价格€2026.txt".encode("gb18030")),
                ("测试éè.txt", "测试éè.txt".encode("gb18030")),
                ("游戏/𠀀扩展B.txt", "游戏/𠀀扩展B.txt".encode("gb18030")),
                ("Rance’s_Café.txt", "Rance’s_Café.txt".encode("cp1252")),
                ("UTF8_目录/ランス中文.dat", "UTF8_目录/ランス中文.dat".encode("utf-8")),
            ]
            for expected, raw in cases:
                got = decode_raw(raw)
                self.assertEqual(got, expected, f"Decoded {raw!r} as {got!r}, expected {expected!r}")
                self.assertNotRegex(got, r"_[0-9A-F]{2}_[0-9A-F]{2}", f"Hex-escaped output: {got!r}")

            # End-to-end ZIP extraction via ohos_extract_archive() with non-UTF-8 CJK entries
            zip_entries = [
                ("ランス10/ソート表.txt".encode("cp932"), b"sjis-payload", False),
                ("兰斯10/汉化补丁/说明.txt".encode("gbk"), b"gbk-payload", False),
                ("游戏/𠀀测试.txt".encode("gb18030"), b"gb18030-4b-payload", False),
                ("UTF8_目录/测试.txt".encode("utf-8"), b"utf8-payload", True),
            ]
            zip_path = tmp_path / "cjk_names.zip"
            zip_path.write_bytes(_build_raw_zip(zip_entries))

            out_dir = tmp_path / "extracted"
            err_buf = ctypes.create_string_buffer(512)
            extracted_count = lib.ohos_extract_archive(
                str(zip_path).encode("utf-8"),
                str(out_dir).encode("utf-8"),
                None,
                None,
                None,
                err_buf,
                len(err_buf),
            )
            self.assertEqual(
                extracted_count,
                4,
                f"ohos_extract_archive failed (rc={extracted_count}, err={err_buf.value.decode('utf-8', 'replace')})",
            )
            expected_files = {
                "ランス10/ソート表.txt": b"sjis-payload",
                "兰斯10/汉化补丁/说明.txt": b"gbk-payload",
                "游戏/𠀀测试.txt": b"gb18030-4b-payload",
                "UTF8_目录/测试.txt": b"utf8-payload",
            }
            for rel, payload in expected_files.items():
                p = out_dir / rel
                self.assertTrue(p.is_file(), f"Missing extracted CJK file: {rel} (files: {list(out_dir.rglob('*'))})")
                self.assertEqual(p.read_bytes(), payload)


if __name__ == "__main__":
    unittest.main()
