#!/usr/bin/env python3
"""Contract and regression tests for macOS Intel (x86_64) support."""

from __future__ import annotations

import importlib.util
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[3]


def _load_module(name: str, path: Path) -> Any:
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class MacOSIntelPortTests(unittest.TestCase):
    def test_deps_cmake_parameterizes_arch_for_x86_64_and_arm64(self) -> None:
        cmake = (REPO_ROOT / "cmake/macos/deps/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertNotIn("-DCMAKE_SYSTEM_PROCESSOR=arm64", cmake)
        self.assertIn("-DCMAKE_SYSTEM_PROCESSOR=${target_arch}", cmake)
        self.assertIn("-DCMAKE_OSX_ARCHITECTURES=${target_arch}", cmake)
        self.assertIn("-DPNG_ARM_NEON=off", cmake)
        self.assertIn("-DPNG_ARM_NEON=on", cmake)
        self.assertIn("x86_64-apple-darwin", cmake)
        self.assertIn("aarch64-apple-darwin", cmake)
        self.assertIn("${target_arch}-apple-macos${CMAKE_OSX_DEPLOYMENT_TARGET}", cmake)
        self.assertIn("--host=${ffi_host}", cmake)
        # NASM lookup must happen before CMAKE_IGNORE_PREFIX_PATH hides Homebrew/local tools,
        # and fall back cleanly to -DWITH_SIMD=OFF when unavailable.
        self.assertIn("CMAKE_ASM_NASM_COMPILER", cmake)
        self.assertIn("-DWITH_SIMD=OFF", cmake)
        self.assertIn("-DFT_DISABLE_HVF=ON", cmake)
        self.assertLess(
            cmake.index("find_program(ALICEHUB_NASM"),
            cmake.index('set(CMAKE_IGNORE_PREFIX_PATH "/opt/homebrew;/usr/local")'),
        )

    def test_system4_crash_handler_supports_macos_x86_64_ucontext(self) -> None:
        src = (REPO_ROOT / "xsystem4/src/system4.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(__aarch64__)\n#include <mach/arm/thread_status.h>", src)
        self.assertIn("#elif defined(ALICEHUB_MACOS) && defined(__x86_64__)", src)
        self.assertIn("uc->uc_mcontext->__ss.__rip", src)
        self.assertIn("uc->uc_mcontext->__ss.__rsp", src)
        self.assertIn("uc->uc_mcontext->__ss.__rbp", src)
        # macOS x86_64 branch must appear before Linux's gregs[REG_RIP] fallback.
        self.assertLess(
            src.index("#elif defined(ALICEHUB_MACOS) && defined(__x86_64__)"),
            src.index("uc->uc_mcontext.gregs[REG_RIP]"),
        )

    def test_xcode_project_and_build_scripts_support_x86_64(self) -> None:
        proj_yml = (REPO_ROOT / "macos/project.yml").read_text(encoding="utf-8")
        pbxproj = (REPO_ROOT / "macos/AliceHub.xcodeproj/project.pbxproj").read_text(encoding="utf-8")
        self.assertIn('"ARCHS": "$(NATIVE_ARCH_ACTUAL)"', proj_yml)
        self.assertNotIn('"ARCHS": "arm64"', proj_yml)
        self.assertNotIn("ARCHS = arm64;", pbxproj)
        self.assertEqual(pbxproj.count('ARCHS = "$(NATIVE_ARCH_ACTUAL)";'), 2)

        cmake_build = (REPO_ROOT / "cmake/macos/build.sh").read_text(encoding="utf-8")
        self.assertIn("x86_64", cmake_build)
        self.assertIn("lipo", cmake_build)
        self.assertIn('$deps/.arch', cmake_build)
        self.assertIn('$build/.arch', cmake_build)

        stage_sh = (REPO_ROOT / "macos/Scripts/stage-engines.sh").read_text(encoding="utf-8")
        self.assertIn("ALICEHUB_MAC_BUILD_DIR", stage_sh)
        self.assertIn('lipo "$built/MacOS/$engine" -verify_arch "$expected_arch"', stage_sh)

        check_libs = _load_module("check_sys_libs", REPO_ROOT / "macos/Scripts/check-system-libraries.py")
        self.assertIn("/usr/lib/libhvf.dylib", check_libs.DISALLOWED_SYSTEM_LIBRARIES)

        mac_build = (REPO_ROOT / "macos/build.sh").read_text(encoding="utf-8")
        self.assertIn('ARCHS="$arch" ONLY_ACTIVE_ARCH=NO', mac_build)
        self.assertIn("x86_64", mac_build)

        pkg = (REPO_ROOT / "macos/package-release.sh").read_text(encoding="utf-8")
        self.assertIn("AliceHub-macOS-${arch}.zip", pkg)
        self.assertIn('lipo "$app/Contents/MacOS/$binary" -verify_arch "$arch"', pkg)

        run_sh = (REPO_ROOT / "macos/Tests/run.sh").read_text(encoding="utf-8")
        self.assertIn('-arch "$arch"', run_sh)
        self.assertIn('-target "${arch}-apple-macos13.0"', run_sh)

        run_queue_sh = (REPO_ROOT / "macos/Tests/run-queue.sh").read_text(encoding="utf-8")
        self.assertIn('-target "${arch}-apple-macos13.0"', run_queue_sh)

        # Helper executables must be ad-hoc signed before the main CFBundleExecutable
        # ('AliceHub') because ld64 does not auto-sign x86_64 binaries at link time.
        pkg_py = (REPO_ROOT / "cmake/macos/package.py").read_text(encoding="utf-8")
        self.assertIn("key=lambda p: (p.name == 'AliceHub', p.name)", pkg_py)

    def test_ci_workflow_and_store_sync_wire_macos_intel(self) -> None:
        build_yml = (REPO_ROOT / ".github/workflows/build.yml").read_text(encoding="utf-8")
        self.assertIn("macos-intel:", build_yml)
        self.assertIn("ALICEHUB_MAC_ARCH: 'x86_64'", build_yml)
        self.assertIn("ARCHS=x86_64", build_yml)
        self.assertIn("macos-deps-v1-${{ runner.os }}-x86_64-", build_yml)
        self.assertIn("name: AliceHub-macos-x86_64", build_yml)
        self.assertIn("AliceHub-${SHORT_SHA}-macos-x86_64.zip", build_yml)
        self.assertIn("lipo \"$APP/Contents/MacOS/$binary\" -verify_arch x86_64", build_yml)

        stores_yml = (REPO_ROOT / ".github/workflows/update-stores.yml").read_text(encoding="utf-8")
        self.assertIn("macos-x86_64.zip", stores_yml)
        self.assertIn("--macos-intel", stores_yml)
        self.assertIn('"macos-intel"', stores_yml)

    def test_build_stores_handles_macos_intel_asset_and_landing_section(self) -> None:
        bs = _load_module("build_stores_intel_test", REPO_ROOT / "scripts/build_stores.py")
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src_zip = tmp_path / "AliceHub-abcdef0-macos-x86_64.zip"
            src_zip.write_bytes(b"fake-intel-macos-zip")
            out_root = tmp_path / "store"
            meta = bs.build_desktop_asset(
                out_root=out_root,
                base_url="https://store.000.moe",
                github_repo="TomorrowX6/AliceHub",
                tag="abcdef0",
                published_iso="2026-12-18T00:00:00Z",
                platform="macos-intel",
                source=src_zip,
            )
            self.assertEqual(meta["arch"], "x86_64")
            self.assertEqual(meta["filename"], src_zip.name)
            self.assertEqual(
                meta["downloadUrl"],
                f"https://store.000.moe/macos-intel/{src_zip.name}",
            )
            latest_json = json.loads((out_root / "macos-intel/latest.json").read_text(encoding="utf-8"))
            self.assertEqual(latest_json["arch"], "x86_64")
            self.assertEqual(latest_json["version"], "abcdef0")

            summary = {
                "fdroid": {"repoUrl": "https://store.000.moe/fdroid/repo", "fingerprint": "00", "deepLink": "fdroidrepos://x"},
                "altstore": {"sourceUrl": "https://store.000.moe/altstore/source.json", "sidestoreLink": "sidestore://x", "altstoreLink": "altstore://x"},
                "hbas": {"repoUrl": "https://store.000.moe/hbas", "reposJsonUrl": "https://store.000.moe/hbas/repos.json"},
                "macos-intel": meta,
            }
            bs.write_store_landing(out_root, "https://store.000.moe", "https://alice.000.moe", summary)
            landing = (out_root / "index.html").read_text(encoding="utf-8")
            self.assertIn('id="macos-intel"', landing)
            self.assertIn("macOS (Intel) (x86_64)", landing)
            self.assertIn(meta["downloadUrl"], landing)

    def test_release_assets_notes_and_website_include_macos_intel(self) -> None:
        ra = _load_module("release_assets_macos_intel", REPO_ROOT / "scripts/release_assets.py")
        rn = _load_module("release_notes_macos_intel", REPO_ROOT / "scripts/release_notes.py")

        entry = next((p for p in ra.PLATFORMS if p[0] == "AliceHub-macos-x86_64"), None)
        self.assertIsNotNone(entry, "AliceHub-macos-x86_64 missing from release_assets.PLATFORMS")
        self.assertEqual(entry[2], "AliceHub-{tag}-macos-x86_64.zip")
        self.assertIn("-macos-x86_64.zip", [s for s, _ in rn.ATTACHMENTS])

        tag = "abcdef0"
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            artifacts = tmp_path / "artifacts"
            out = tmp_path / "out"
            sample_files = {
                "AliceHub-arm64-v8a": f"AliceHub-{tag}-arm64-v8a.apk",
                "AliceHub-ios-unsigned": f"AliceHub-{tag}-ios-unsigned.ipa",
                "AliceHub-ohos-unsigned": f"AliceHub-{tag}-ohos-unsigned.hap",
                "AliceHub-macos-arm64": f"AliceHub-{tag}-macos-arm64.zip",
                "AliceHub-macos-x86_64": f"AliceHub-{tag}-macos-x86_64.zip",
                "AliceHub-switch": "AliceHub.nro",
                "AliceHub-psvita": f"AliceHub-{tag}-psvita.vpk",
                "AliceHub-steamdeck-x86_64": f"AliceHub-{tag}-steamdeck-x86_64.AppImage",
                "AliceHub-linux-x86_64": f"AliceHub-{tag}-linux-x86_64.flatpak",
                "AliceHub-windows-x86_64-setup": f"AliceHub-{tag}-windows-x86_64-setup.exe",
                "AliceHub-web-wasm": f"AliceHub-{tag}-web-wasm.zip",
            }
            for folder, fname in sample_files.items():
                d = artifacts / folder
                d.mkdir(parents=True)
                (d / fname).write_bytes(b"alicehub-macos-intel-test")

            staged = ra.stage(artifacts, tag, out)
            staged_names = sorted(p.name for p in staged)
            self.assertIn(f"AliceHub-{tag}-macos-x86_64.zip", staged_names)
            notes_md = rn.build(tag, staged_names, ["- 新增 macOS Intel (x86_64) 支持"])
            self.assertIn(f"`AliceHub-{tag}-macos-x86_64.zip`", notes_md)

            rel_json = tmp_path / "release.json"
            rel_json.write_text(
                json.dumps({"tag_name": tag, "assets": [{"name": n} for n in staged_names]}),
                encoding="utf-8",
            )
            proc = subprocess.run(
                [sys.executable, str(REPO_ROOT / "scripts/verify_site.py"), "--tag", tag, "--release-json", str(rel_json)],
                cwd=str(REPO_ROOT),
                capture_output=True,
                text=True,
            )
            self.assertEqual(proc.returncode, 0, f"verify_site.py failed:\n{proc.stdout}\n{proc.stderr}")
            self.assertIn("macos_intel", proc.stdout)
            self.assertIn(f"alicehub-{tag}-macos-x86_64.zip", proc.stdout)

        index_html = (REPO_ROOT / "docs/index.html").read_text(encoding="utf-8")
        self.assertIn('id="dl-card-macos_intel"', index_html)
        self.assertIn('id="dl-size-macos_intel"', index_html)
        guide_data = (REPO_ROOT / "docs/assets/guides/guide-data.js").read_text(encoding="utf-8")
        self.assertIn("assetDownload: 'macos_intel'", guide_data)
        self.assertIn("AliceHub-*-macos-x86_64.zip", guide_data)

        guide_versions = {
            p.name: [line.strip() for line in p.read_text(encoding="utf-8").splitlines() if "guide.js?v=" in line]
            for p in sorted((REPO_ROOT / "docs/assets/guides").glob("*.html"))
        }
        self.assertEqual(len(guide_versions), 10)
        unique_tags = {tuple(v) for v in guide_versions.values()}
        self.assertEqual(len(unique_tags), 1, f"Inconsistent guide.js?v= tags across guide HTMLs: {guide_versions}")


if __name__ == "__main__":
    unittest.main()
