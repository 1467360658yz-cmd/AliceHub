#!/usr/bin/env python3
"""Batch 4 Track 2 regression tests: CI speedups, supply-chain hardening, and store/site scripts."""

from __future__ import annotations

import glob
import hashlib
import importlib.util
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from typing import Any
from unittest import mock

try:
    import yaml as _pyyaml
except ImportError:
    _pyyaml = None


REPO_ROOT = Path(__file__).resolve().parents[3]
BUILD_YML = REPO_ROOT / ".github/workflows/build.yml"
UPDATE_STORES_YML = REPO_ROOT / ".github/workflows/update-stores.yml"
PAGES_YML = REPO_ROOT / ".github/workflows/pages.yml"
FLATPAK_MANIFEST = REPO_ROOT / "linux-desktop/packaging/org.alicehub.AliceHub.yml"
MACOS_BUILD_SH = REPO_ROOT / "cmake/macos/build.sh"
MACOS_DEPS_CMAKE = REPO_ROOT / "cmake/macos/deps/CMakeLists.txt"
MACOS_CMAKE = REPO_ROOT / "cmake/macos/CMakeLists.txt"
MACOS_PACKAGE_PY = REPO_ROOT / "cmake/macos/package.py"
WINDOWS_CMAKE = REPO_ROOT / "cmake/windows/CMakeLists.txt"
BUILD_APPIMAGE_SH = REPO_ROOT / "cmake/linux/build-appimage.sh"
BUILD_STORES_PY = REPO_ROOT / "scripts/build_stores.py"
VERIFY_SITE_PY = REPO_ROOT / "scripts/verify_site.py"

EXPECTED_THIRD_PARTY_PINS = {
    "maxim-lobanov/setup-xcode": "ed7a3b1fda3918c0306d1b724322adc0b8cc0a90",
    "msys2/setup-msys2": "44f5200f40cc9c28b5d3fdc83540783f92d61f5e",
    "dorny/paths-filter": "0e4a8c6effa4802afeda77dc8d303f8176d7dfad",
}
EXPECTED_EMSDK_COMMIT = "7f4280111b8477703938110161e480c85229f710"
EXPECTED_LINUXDEPLOY_TAG = "1-alpha-20251107-1"
EXPECTED_LINUXDEPLOY_SHA256 = {
    "x86_64": "c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d",
    "aarch64": "620095110d693282b8ebeb244a95b5e911cf8f65f76c88b4b47d16ae6346fcff",
    "armhf": "e359161979fa4bee50b92ce7102fb510299caebf34f711d983fba7a8f4bb1c2e",
    "i386": "a2a88d142aac42db779483ca07c10dbf318b27f514691107fc88a202faae17b5",
}


def _load_yaml(path: Path) -> dict[str, Any]:
    text = path.read_text(encoding="utf-8")
    if _pyyaml is not None:
        return _pyyaml.safe_load(text)
    if shutil.which("node"):
        for mod in ("/usr/share/nodejs/js-yaml", "/usr/share/nodejs/yaml", "js-yaml", "yaml"):
            script = (
                "const fs = require('fs');"
                f"const y = require({json.dumps(mod)});"
                "const raw = fs.readFileSync(process.argv[1], 'utf8');"
                "const doc = y.load ? y.load(raw) : y.parse(raw);"
                "process.stdout.write(JSON.stringify(doc));"
            )
            proc = subprocess.run(["node", "-e", script, str(path)], capture_output=True, text=True)
            if proc.returncode == 0 and proc.stdout:
                return json.loads(proc.stdout)
    if shutil.which("ruby"):
        proc = subprocess.run(
            ["ruby", "-ryaml", "-rjson", "-e", "puts JSON.generate(YAML.safe_load(File.read(ARGV[0])))", str(path)],
            capture_output=True,
            text=True,
        )
        if proc.returncode == 0 and proc.stdout:
            return json.loads(proc.stdout)
    raise RuntimeError("No YAML parser available")


def _load_module(name: str, path: Path) -> Any:
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _iter_uses(doc: dict[str, Any]) -> list[str]:
    found: list[str] = []
    for job in (doc.get("jobs") or {}).values():
        if not isinstance(job, dict):
            continue
        if isinstance(job.get("uses"), str):
            found.append(job["uses"])
        for step in job.get("steps") or []:
            if isinstance(step, dict) and isinstance(step.get("uses"), str):
                found.append(step["uses"])
    return found


class WorkflowHardeningAndSpeedTests(unittest.TestCase):
    def setUp(self) -> None:
        self.build_doc = _load_yaml(BUILD_YML)
        self.update_doc = _load_yaml(UPDATE_STORES_YML)
        self.pages_doc = _load_yaml(PAGES_YML)
        self.flatpak_doc = _load_yaml(FLATPAK_MANIFEST)

    def test_all_workflows_and_flatpak_manifest_parse_as_valid_yaml(self) -> None:
        for path, doc in (
            (BUILD_YML, self.build_doc),
            (UPDATE_STORES_YML, self.update_doc),
            (PAGES_YML, self.pages_doc),
            (FLATPAK_MANIFEST, self.flatpak_doc),
        ):
            self.assertIsInstance(doc, dict, f"{path} must parse as a YAML mapping")

    def test_node24_actions_upgraded_and_third_party_actions_sha_pinned(self) -> None:
        forbidden_old = (
            "actions/checkout@v4",
            "actions/cache@v4",
            "actions/upload-artifact@v4",
            "actions/download-artifact@v4",
            "actions/setup-dotnet@v4",
            "actions/upload-pages-artifact@v3",
        )
        all_uses: list[tuple[str, str]] = []
        for path, doc in (
            ("build.yml", self.build_doc),
            ("update-stores.yml", self.update_doc),
            ("pages.yml", self.pages_doc),
        ):
            for uses in _iter_uses(doc):
                all_uses.append((path, uses))
                for old in forbidden_old:
                    self.assertNotEqual(uses, old, f"Legacy Node 20 action {old} still present in {path}")

        build_uses = _iter_uses(self.build_doc)
        self.assertIn("actions/checkout@v5", build_uses)
        self.assertIn("actions/cache@v5", build_uses)
        self.assertIn("actions/upload-artifact@v6", build_uses)
        self.assertIn("actions/download-artifact@v6", build_uses)
        self.assertIn("actions/setup-dotnet@v5", build_uses)

        pages_uses = _iter_uses(self.pages_doc)
        self.assertIn("actions/upload-pages-artifact@v4", pages_uses)

        for action, sha in EXPECTED_THIRD_PARTY_PINS.items():
            self.assertIn(f"{action}@{sha}", build_uses, f"Expected SHA-pinned {action}@{sha}")

        # Every non-actions/*, non-local action must be pinned to a 40-char commit SHA.
        for path, uses in all_uses:
            if uses.startswith("actions/") or uses.startswith("./"):
                continue
            self.assertRegex(
                uses,
                r"^[^@]+@[0-9a-f]{40}$",
                f"Third-party action in {path} is not pinned to a 40-char commit SHA: {uses}",
            )

    def test_emsdk_commit_pinned_and_included_in_cache_key(self) -> None:
        wasm = self.build_doc["jobs"]["wasm"]
        self.assertEqual(wasm["env"]["EMSDK_COMMIT"], EXPECTED_EMSDK_COMMIT)
        cache_step = next(s for s in wasm["steps"] if s.get("id") == "emsdk-cache")
        self.assertIn("${{ env.EMSDK_COMMIT }}", cache_step["with"]["key"])

        setup_step = next(s for s in wasm["steps"] if s.get("name") == "Set up Emscripten SDK")
        run = setup_step["run"]
        self.assertNotIn("git clone --depth 1", run)
        self.assertIn("git init .cache/emsdk", run)
        self.assertIn("git -C .cache/emsdk remote add origin https://github.com/emscripten-core/emsdk.git", run)
        self.assertIn('git -C .cache/emsdk fetch --depth 1 origin "${EMSDK_COMMIT}"', run)
        self.assertIn("git -C .cache/emsdk checkout --detach FETCH_HEAD", run)

    def test_android_short_sha_and_safe_restore_keys_across_caches(self) -> None:
        android = self.build_doc["jobs"]["android"]
        apk_step = next(s for s in android["steps"] if s.get("id") == "build_apk")
        self.assertIn('SHORT_SHA="${GITHUB_SHA:0:7}"', apk_step["run"])
        self.assertNotIn("git rev-parse --short HEAD", apk_step["run"])

        # Android native cache
        and_cache = next(s for s in android["steps"] if s.get("name") == "Cache Android native dependencies and downloads")
        self.assertIn("restore-keys", and_cache["with"])
        self.assertIn("steps.toolchain.outputs.id", and_cache["with"]["restore-keys"])

        # iOS deps cache
        ios_cache = next(
            s for s in self.build_doc["jobs"]["ios"]["steps"] if str(s.get("uses", "")).startswith("actions/cache@")
        )
        self.assertIn("restore-keys", ios_cache["with"])
        self.assertIn("steps.toolchain.outputs.id", ios_cache["with"]["restore-keys"])

        # Linux FetchContent cache (steamdeck job)
        sd_fc = next(
            s
            for s in self.build_doc["jobs"]["steamdeck"]["steps"]
            if s.get("name") == "Cache Steam Deck FetchContent tarballs"
        )
        self.assertIn("linux-fetchcontent-v2-", sd_fc["with"].get("restore-keys", ""))

        # macOS arm64 and x86_64 caches + rebuild env + bison in toolchain ID
        for job_name, build_step_name, expected_prefix in (
            ("macos", "Build macOS engines and native app", "macos-deps-v1-${{ runner.os }}-${{ runner.arch }}-"),
            ("macos-intel", "Build macOS Intel engines and native app", "macos-deps-v1-${{ runner.os }}-x86_64-"),
        ):
            job = self.build_doc["jobs"][job_name]
            install_step = next(s for s in job["steps"] if s.get("name") == "Install build tools")
            self.assertRegex(install_step["run"], r"brew install [^\n]*\bbison\b")

            tc_step = next(s for s in job["steps"] if s.get("id") == "toolchain")
            self.assertIn("brew --prefix bison", tc_step["run"])
            self.assertIn("--version", tc_step["run"])

            cache_step = next(s for s in job["steps"] if s.get("id") == "macos-deps-cache")
            self.assertIn(expected_prefix, cache_step["with"]["key"])
            self.assertIn(expected_prefix, cache_step["with"].get("restore-keys", ""))

            build_step = next(s for s in job["steps"] if s.get("name") == build_step_name)
            self.assertEqual(
                build_step.get("env", {}).get("ALICEHUB_MAC_REBUILD_DEPS"),
                "${{ steps.macos-deps-cache.outputs.cache-hit != 'true' && '1' || '0' }}",
            )

        # Windows disables SDL hub
        win_steps = self.build_doc["jobs"]["windows"]["steps"]
        win_cfg = next(s for s in win_steps if s.get("name") == "Configure and Build Windows x64 Engines")
        self.assertIn("-DALICEHUB_BUILD_SDL_HUB=OFF", win_cfg["run"])

    def test_flatpak_manifest_scoped_sources_and_expanded_cache_key(self) -> None:
        self.assertEqual(self.flatpak_doc["app-id"], "org.alicehub.AliceHub")
        self.assertEqual(self.flatpak_doc["runtime-version"], "6.11")
        modules = self.flatpak_doc["modules"]
        self.assertEqual(
            [m["name"] for m in modules],
            ["libsecret", "qtkeychain", "libsmb2", "libnfs", "libssh2", "alicehub-engines", "alicehub-linux"],
        )

        engines = next(m for m in modules if m["name"] == "alicehub-engines")
        cmds = "\n".join(engines["build-commands"])
        self.assertIn("-DALICEHUB_APP_VERSION=flatpak", cmds)
        self.assertIn('--parallel "${FLATPAK_BUILDER_N_JOBS:-$(nproc)}"', cmds)

        sources = engines["sources"]
        paths = [s["path"] for s in sources]
        self.assertNotIn("../..", paths)
        by_dest = {s.get("dest") or Path(s["path"]).name: s for s in sources}
        self.assertEqual(set(by_dest.keys()), {"cmake", "xsystem4", "xsystem35", "licenses", "LICENSE"})
        self.assertIn("test", by_dest["xsystem4"].get("skip", []))
        self.assertEqual(set(by_dest["xsystem35"].get("skip", [])), {"test", "doc", "tools"})
        self.assertEqual(by_dest["LICENSE"]["type"], "file")

        # Verify every declared path exists relative to manifest directory
        manifest_dir = FLATPAK_MANIFEST.parent
        for src in sources:
            resolved = (manifest_dir / src["path"]).resolve()
            self.assertTrue(resolved.exists(), f"Flatpak source path does not exist: {src['path']} -> {resolved}")

        # Verify build.yml linux-flatpak cache key includes expanded engine source globs and all match real files
        fp_job = self.build_doc["jobs"]["linux-flatpak"]
        fp_cache = next(s for s in fp_job["steps"] if str(s.get("uses", "")).startswith("actions/cache@"))
        fp_key = fp_cache["with"]["key"]
        expected_globs = [
            "linux-desktop/packaging/org.alicehub.AliceHub.yml",
            "cmake/linux/**",
            "cmake/system3/**",
            "cmake/sdl_upscaler.*",
            "cmake/sdl_png_save.h",
            "cmake/Licenses.cmake",
            "xsystem4/CMakeLists.txt",
            "xsystem4/src/**",
            "xsystem4/include/**",
            "xsystem4/subprojects/libsys4/**",
            "xsystem35/CMakeLists.txt",
            "xsystem35/src/**",
            "xsystem35/modules/**",
        ]
        for pat in expected_globs:
            self.assertIn(f"'{pat}'", fp_key)
            hits = glob.glob(str(REPO_ROOT / pat), recursive=True)
            self.assertTrue(hits, f"Expected real files for Flatpak cache glob {pat!r}")

    def test_update_stores_uses_jq_lookup_with_retry_and_no_or_true(self) -> None:
        steps = self.update_doc["jobs"]["publish-stores"]["steps"]
        dl_step = next(s for s in steps if s.get("id") == "assets")
        run = dl_step["run"]
        self.assertNotIn("|| true", run[run.index("# Optional Steam Deck"):])
        self.assertIn("APPIMAGE_ASSET=$(jq -r", run)
        self.assertIn("FLATPAK_ASSET=$(jq -r", run)
        self.assertIn('retry gh release download "${TAG}" --repo "${GITHUB_REPOSITORY}" \\\n    --clobber --pattern "${APPIMAGE_ASSET}"', run.replace("            ", "  "))

        if shutil.which("jq"):
            # Run the exact jq expressions from update-stores.yml against 4 synthetic release.json fixtures.
            app_expr = re.search(r"APPIMAGE_ASSET=\$\(jq -r '(.*?)'", run, re.S)
            fp_expr = re.search(r"FLATPAK_ASSET=\$\(jq -r '(.*?)'", run, re.S)
            self.assertIsNotNone(app_expr)
            self.assertIsNotNone(fp_expr)
            assert app_expr is not None and fp_expr is not None

            def eval_jq(expr: str, assets: list[str]) -> str:
                payload = json.dumps({"assets": [{"name": a} for a in assets]})
                return subprocess.check_output(["jq", "-r", expr], input=payload, text=True).strip()

            # Prefers -steamdeck-x86_64.AppImage over legacy .AppImage
            self.assertEqual(
                eval_jq(app_expr.group(1), ["AliceHub-abc-linux-x86_64.AppImage", "AliceHub-abc-steamdeck-x86_64.AppImage"]),
                "AliceHub-abc-steamdeck-x86_64.AppImage",
            )
            # Falls back to legacy .AppImage
            self.assertEqual(
                eval_jq(app_expr.group(1), ["AliceHub-abc-linux-x86_64.AppImage"]),
                "AliceHub-abc-linux-x86_64.AppImage",
            )
            # Cleanly empty when absent
            self.assertEqual(eval_jq(app_expr.group(1), ["AliceHub-abc.apk"]), "")
            # Flatpak lookup
            self.assertEqual(
                eval_jq(fp_expr.group(1), ["AliceHub-abc-linux-x86_64.flatpak", "AliceHub-abc.apk"]),
                "AliceHub-abc-linux-x86_64.flatpak",
            )
            self.assertEqual(eval_jq(fp_expr.group(1), ["AliceHub-abc.apk"]), "")
        else:
            # Verify the jq expressions structurally even when jq is absent on host.
            self.assertIn('endswith("-steamdeck-x86_64.AppImage")', run)
            self.assertIn('endswith(".AppImage")', run)
            self.assertIn('endswith("-linux-x86_64.flatpak")', run)
            self.assertIn(") [0]" if ") [0]" in run else ")[0] // empty", run)


class MacOSAndWindowsBuildTests(unittest.TestCase):
    def test_macos_deps_cmake_bison_option_and_processor_count(self) -> None:
        text = MACOS_DEPS_CMAKE.read_text(encoding="utf-8")
        self.assertIn("include(ProcessorCount)", text)
        self.assertIn("ProcessorCount(NCPU)", text)
        self.assertIn("set(NCPU 4)", text)
        self.assertIn('option(ALICEHUB_BUILD_BISON "Build GNU Bison from source" ON)', text)
        self.assertIn("if(ALICEHUB_BUILD_BISON)", text)
        self.assertNotIn("make -j4", text)
        self.assertEqual(text.count("make -j${NCPU}"), 2)

    def test_macos_build_sh_bison_detection_ncpu_and_rebuild_deps(self) -> None:
        text = MACOS_BUILD_SH.read_text(encoding="utf-8")
        self.assertIn("NCPU=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)", text)
        self.assertNotIn("--parallel 6", text)
        self.assertNotIn("--parallel 8", text)
        self.assertEqual(text.count('--parallel "$NCPU"'), 2)
        self.assertIn('-DALICEHUB_BUILD_BISON="$BUILD_BISON"', text)
        self.assertIn('-DALICEHUB_BUILD_SDL_HUB="${ALICEHUB_BUILD_SDL_HUB:-OFF}"', text)
        self.assertIn('-DBISON_EXECUTABLE="$BISON_BIN"', text)
        self.assertIn('ALICEHUB_BISON_EXECUTABLE', text)
        self.assertIn('brew --prefix bison', text)
        self.assertIn('[[ "${ALICEHUB_MAC_REBUILD_DEPS:-0}" == "1" ]]', text)
        self.assertIn('rm -rf "$deps/stage"', text)
        self.assertIn('[[ "$BUILD_BISON" == "ON" && ! -x "$deps/stage/bin/bison" ]]', text)

        # Behaviorally execute bison_is_v3_or_newer against fake bison binaries
        m = re.search(r"bison_is_v3_or_newer\(\) \{.*?\n\}", text, re.S)
        self.assertIsNotNone(m)
        assert m is not None
        with tempfile.TemporaryDirectory(prefix="alicehub-bison-test-") as td:
            root = Path(td)
            b23 = root / "bison23"
            b38 = root / "bison38"
            b40 = root / "bison40"
            for p, ver in ((b23, "bison (GNU Bison) 2.3"), (b38, "bison (GNU Bison) 3.8.2"), (b40, "bison (GNU Bison) 4.0.1")):
                p.write_text(f"#!/bin/bash\necho '{ver}'\n", encoding="utf-8")
                p.chmod(0o755)
            probe = m.group(0) + f"""
set -euo pipefail
if bison_is_v3_or_newer "{b23}"; then exit 11; fi
if ! bison_is_v3_or_newer "{b38}"; then exit 12; fi
if ! bison_is_v3_or_newer "{b40}"; then exit 13; fi
if bison_is_v3_or_newer "{root / 'missing'}"; then exit 14; fi
echo OK
"""
            proc = subprocess.run(["bash", "-c", probe], capture_output=True, text=True)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertEqual(proc.stdout.strip(), "OK")

    def test_macos_and_windows_cmake_stage_assets_when_sdl_hub_off(self) -> None:
        mac = MACOS_CMAKE.read_text(encoding="utf-8")
        self.assertIn('option(ALICEHUB_BUILD_SDL_HUB "Build SDL desktop hub" ON)', mac)
        self.assertIn("if(ALICEHUB_BUILD_SDL_HUB)\n  add_subdirectory(../switch/hub hub)", mac)
        self.assertIn("alicehub_stage_common_repo_licenses", mac)
        for asset in ("VL-Gothic-Regular.ttf", "HanaMinA.ttf", "MTLc3m.ttf", "TimGM6mb.sf2", "VL-Gothic-Regular.license", "HanaMinA.license"):
            self.assertIn(asset, mac)
        self.assertGreaterEqual(mac.count("if(ALICEHUB_BUILD_SDL_HUB)"), 3)

        win = WINDOWS_CMAKE.read_text(encoding="utf-8")
        self.assertIn('option(ALICEHUB_BUILD_SDL_HUB "Build SDL desktop hub" ON)', win)
        self.assertIn("if(ALICEHUB_BUILD_SDL_HUB)\n  find_package(CURL REQUIRED)\nendif()", win)
        self.assertIn("find_package(LibArchive REQUIRED)", win)
        self.assertIn("alicehub_stage_common_repo_licenses", win)
        for asset in ("VL-Gothic-Regular.ttf", "HanaMinA.ttf", "MTLc3m.ttf", "TimGM6mb.sf2"):
            self.assertIn(asset, win)
        self.assertIn("install(TARGETS xsystem4 RUNTIME DESTINATION bin)", win)

    def test_macos_package_py_engine_only_and_hub_modes(self) -> None:
        with tempfile.TemporaryDirectory(prefix="alicehub-mac-pkg-") as td:
            tmp = Path(td)
            fake_bin = tmp / "bin"
            fake_bin.mkdir()
            log_file = tmp / "cmd.log"

            (fake_bin / "strip").write_text(
                f'#!/bin/bash\necho "strip $*" >> "{log_file}"\n', encoding="utf-8"
            )
            (fake_bin / "iconutil").write_text(
                f'#!/bin/bash\necho "iconutil $*" >> "{log_file}"\n'
                'while [ $# -gt 0 ]; do if [ "$1" = "-o" ]; then echo "ICNS" > "$2"; fi; shift; done\n',
                encoding="utf-8",
            )
            (fake_bin / "codesign").write_text(
                f'#!/bin/bash\necho "codesign $*" >> "{log_file}"\n', encoding="utf-8"
            )
            for tool in ("strip", "iconutil", "codesign"):
                (fake_bin / tool).chmod(0o755)

            def prepare_build(bdir: Path, with_hub: bool) -> None:
                for rel in ("xsystem4/xsystem4", "xsystem35/src/xsystem35", "system3/system3"):
                    p = bdir / rel
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.write_bytes(b"macho")
                if with_hub:
                    p = bdir / "hub/AliceHub"
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.write_bytes(b"macho-hub")
                (bdir / "assets/fonts").mkdir(parents=True, exist_ok=True)
                (bdir / "assets/fonts/MTLc3m.ttf").write_bytes(b"font")
                (bdir / "assets/support").mkdir(parents=True, exist_ok=True)
                (bdir / "assets/support/AliceHub.txt").write_text("GPL", encoding="utf-8")
                (bdir / "_deps/system3_source-src/resources/mda").mkdir(parents=True, exist_ok=True)
                (bdir / "_deps/system3_source-src/resources/mda/test.mda").write_bytes(b"mda")
                (bdir / "system3/licenses").mkdir(parents=True, exist_ok=True)
                (bdir / "system3/licenses/system3-sdl2").write_text("MIT", encoding="utf-8")

            env = {**os.environ, "PATH": f"{fake_bin}:{os.environ.get('PATH', '')}"}

            # 1. Engine-only mode (ALICEHUB_BUILD_SDL_HUB=OFF)
            b_eng = tmp / "build-eng"
            prepare_build(b_eng, with_hub=False)
            # Pre-seed stale AliceHub & Info.plist to ensure they are cleaned
            stale_macos = b_eng / "AliceHub-engine-assets/Contents/MacOS"
            stale_macos.mkdir(parents=True, exist_ok=True)
            (stale_macos / "AliceHub").write_bytes(b"stale")
            (b_eng / "AliceHub-engine-assets/Contents/Info.plist").write_text("stale", encoding="utf-8")

            proc = subprocess.run([sys.executable, str(MACOS_PACKAGE_PY), str(b_eng)], env=env, capture_output=True, text=True)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            app = b_eng / "AliceHub-engine-assets"
            self.assertFalse((app / "Contents/MacOS/AliceHub").exists())
            self.assertFalse((app / "Contents/Info.plist").exists())
            for eng in ("xsystem4", "xsystem35", "system3"):
                self.assertTrue((app / "Contents/MacOS" / eng).is_file())
            self.assertTrue((app / "Contents/Resources/AliceHub.icns").is_file())
            self.assertTrue((app / "Contents/Resources/support/system3-sdl2.txt").is_file())
            cs_lines = [line for line in log_file.read_text(encoding="utf-8").splitlines() if line.startswith("codesign ")]
            self.assertEqual(len(cs_lines), 3, f"Expected 3 engine codesign calls, got: {cs_lines}")
            self.assertFalse(any("--verify" in l for l in cs_lines))

            # 2. Full SDL Hub mode (ALICEHUB_BUILD_SDL_HUB=ON)
            log_file.unlink()
            b_hub = tmp / "build-hub"
            prepare_build(b_hub, with_hub=True)
            proc2 = subprocess.run([sys.executable, str(MACOS_PACKAGE_PY), str(b_hub)], env=env, capture_output=True, text=True)
            self.assertEqual(proc2.returncode, 0, proc2.stdout + proc2.stderr)
            app2 = b_hub / "AliceHub-engine-assets"
            self.assertTrue((app2 / "Contents/MacOS/AliceHub").is_file())
            self.assertTrue((app2 / "Contents/Info.plist").is_file())
            cs_lines2 = [line for line in log_file.read_text(encoding="utf-8").splitlines() if line.startswith("codesign ")]
            # 3 engines + AliceHub + bundle sign + bundle verify = 6
            self.assertEqual(len(cs_lines2), 6, f"Expected 6 codesign calls in hub mode, got: {cs_lines2}")
            self.assertTrue(cs_lines2[3].endswith("/AliceHub"))
            self.assertTrue(cs_lines2[4].endswith("/AliceHub-engine-assets"))
            self.assertIn("--verify --deep --strict", cs_lines2[5])


class LinuxAppImageHardeningTests(unittest.TestCase):
    def test_build_appimage_pins_tag_and_checksums_and_workflow_cache_key(self) -> None:
        text = BUILD_APPIMAGE_SH.read_text(encoding="utf-8")
        self.assertNotIn("/releases/download/continuous/", text)
        self.assertIn(EXPECTED_LINUXDEPLOY_TAG, text)
        for arch, digest in EXPECTED_LINUXDEPLOY_SHA256.items():
            self.assertIn(f"{arch})", text)
            self.assertIn(digest, text)

        build_doc = _load_yaml(BUILD_YML)
        ld_cache = next(
            s for s in build_doc["jobs"]["steamdeck"]["steps"] if s.get("name") == "Cache linuxdeploy"
        )
        self.assertEqual(ld_cache["with"]["key"], f"linuxdeploy-x86_64-{EXPECTED_LINUXDEPLOY_TAG}")

    def test_build_appimage_sha256_check_handles_valid_corrupt_cache_and_bad_download(self) -> None:
        text = BUILD_APPIMAGE_SH.read_text(encoding="utf-8")
        # Extract from LINUXDEPLOY_TAG through end of linuxdeploy resolution block.
        m = re.search(
            r'LINUXDEPLOY_TAG=".*?^# Stage a clean working copy of AppDir',
            text,
            re.M | re.S,
        )
        self.assertIsNotNone(m)
        assert m is not None
        block = m.group(0).rsplit("# Stage a clean working copy of AppDir", 1)[0]

        with tempfile.TemporaryDirectory(prefix="alicehub-ld-sha-") as td:
            tmp = Path(td)
            good_payload = b"#!/bin/bash\necho fake-linuxdeploy\n"
            good_sha = hashlib.sha256(good_payload).hexdigest()
            bad_payload = b"corrupted-or-tampered-binary"

            fake_bin = tmp / "bin"
            fake_bin.mkdir()
            curl_log = tmp / "curl.log"
            curl_src = tmp / "curl_payload.bin"
            (fake_bin / "curl").write_text(
                f'#!/bin/bash\n'
                f'echo "curl $*" >> "{curl_log}"\n'
                'out=""\n'
                'while [ $# -gt 0 ]; do\n'
                '  if [ "$1" = "-o" ]; then out="$2"; shift 2; continue; fi\n'
                '  shift\n'
                'done\n'
                f'cp "{curl_src}" "$out"\n',
                encoding="utf-8",
            )
            (fake_bin / "curl").chmod(0o755)

            env_base = {
                **os.environ,
                "PATH": f"{fake_bin}:{os.environ.get('PATH', '')}",
                "ARCH": "x86_64",
                "LINUXDEPLOY_SHA256": good_sha,
            }

            def run_resolver(ld_bin: Path) -> subprocess.CompletedProcess[str]:
                script = f'set -euo pipefail\nTMPDIR_WORK="{tmp / "work"}"\nmkdir -p "$TMPDIR_WORK"\n' + block + '\necho "RESOLVED=$LINUXDEPLOY"\n'
                return subprocess.run(
                    ["bash", "-c", script],
                    env={**env_base, "LINUXDEPLOY_BIN": str(ld_bin)},
                    capture_output=True,
                    text=True,
                )

            # Case 1: Valid cached file -> no curl call
            cached = tmp / "cache/linuxdeploy-x86_64.AppImage"
            cached.parent.mkdir(parents=True)
            cached.write_bytes(good_payload)
            cached.chmod(0o755)
            p1 = run_resolver(cached)
            self.assertEqual(p1.returncode, 0, p1.stdout + p1.stderr)
            self.assertFalse(curl_log.exists(), "Valid cached linuxdeploy should not trigger download")

            # Case 2: Corrupted cached file + valid re-download -> removes bad cache and re-downloads
            cached.write_bytes(bad_payload)
            curl_src.write_bytes(good_payload)
            p2 = run_resolver(cached)
            self.assertEqual(p2.returncode, 0, p2.stdout + p2.stderr)
            self.assertTrue(curl_log.exists(), "Corrupted cache must trigger re-download")
            self.assertEqual(cached.read_bytes(), good_payload)
            self.assertTrue(bool(cached.stat().st_mode & stat.S_IXUSR))

            # Case 3: Fresh download mismatches SHA-256 -> fails hard and cleans .tmp
            cached.unlink()
            curl_log.unlink()
            curl_src.write_bytes(bad_payload)
            p3 = run_resolver(cached)
            self.assertNotEqual(p3.returncode, 0, "Tampered download must fail hard")
            self.assertFalse(cached.exists(), "Failed download must not leave target binary behind")
            self.assertFalse(Path(str(cached) + ".tmp").exists(), "Failed download must remove .tmp file")


class StoreAndSiteScriptTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.bs = _load_module("build_stores_batch4_test", BUILD_STORES_PY)
        cls.vs = _load_module("verify_site_batch4_test", VERIFY_SITE_PY)

    def test_build_stores_deduplicates_inspect_apk(self) -> None:
        bs = self.bs
        with tempfile.TemporaryDirectory(prefix="alicehub-bs-dedup-") as td:
            root = Path(td)
            apk = root / "AliceHub-abc1234-arm64-v8a.apk"
            apk.write_bytes(b"fake-apk")
            icon = REPO_ROOT / "project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png"
            out_dir = root / "out"
            precomputed = {
                "packageName": "io.github.alicehub",
                "versionCode": 250,
                "versionName": "abc1234",
                "minSdkVersion": 26,
                "targetSdkVersion": 34,
                "nativecode": ["arm64-v8a"],
                "permissions": [],
                "features": [],
                "signerSha256": "a" * 64,
                "sigV1": "b" * 32,
                "size": 8,
                "sha256": hashlib.sha256(b"fake-apk").hexdigest(),
            }
            with (
                mock.patch.object(bs, "inspect_apk", side_effect=AssertionError("inspect_apk should not be called again")),
                mock.patch.object(bs, "export_keystore_fingerprint", return_value="F" * 64),
                mock.patch.object(bs, "make_signed_jar"),
                mock.patch.object(bs, "verify_fdroid_jar"),
            ):
                res = bs.build_fdroid_repo(
                    out_root=out_dir,
                    base_url="https://store.000.moe",
                    github_repo="TomorrowX6/AliceHub",
                    website_url="https://alice.000.moe",
                    tag="abc1234",
                    published_ms=1_750_000_000_000,
                    release_notes="notes",
                    apk_src=apk,
                    icon_src=icon,
                    keystore=root / "ks.p12",
                    alias="fdroid",
                    storepass="pass",
                    keypass="pass",
                    apk_info=precomputed,
                )
            self.assertEqual(res["apk"], precomputed)

        # Verify main() calls inspect_apk once and forwards apk_info to build_fdroid_repo
        src = BUILD_STORES_PY.read_text(encoding="utf-8")
        main_src = src[src.index("def main()"):]
        self.assertEqual(main_src.count("inspect_apk("), 1)
        self.assertIn("apk_info=apk_info", main_src)

    def test_verify_fdroid_jar_compiles_java_verifier_only_once(self) -> None:
        bs = self.bs
        bs._cleanup_verifier_class_dir()
        try:
            with tempfile.TemporaryDirectory(prefix="alicehub-javac-cache-") as td:
                jar_path = Path(td) / "entry.jar"
                with zipfile.ZipFile(jar_path, "w") as zf:
                    zf.writestr("entry.json", b"{}")
                    zf.writestr("META-INF/MANIFEST.MF", "Manifest-Version: 1.0\nSHA-256-Digest: abc\n")

                javac_calls = 0
                java_calls = 0

                def fake_run(cmd, *args, **kwargs):
                    nonlocal javac_calls, java_calls
                    if cmd[0] == "javac":
                        javac_calls += 1
                        src_path = Path(cmd[1])
                        (src_path.parent / "VerifyFdroidJar.class").write_bytes(b"CAFEBABE")
                    elif cmd[0] == "java":
                        java_calls += 1
                    return subprocess.CompletedProcess(cmd, 0)

                with mock.patch.object(bs.subprocess, "run", side_effect=fake_run):
                    bs.verify_fdroid_jar(jar_path, "entry.json", "A" * 64)
                    bs.verify_fdroid_jar(jar_path, "entry.json", "A" * 64)

                self.assertEqual(javac_calls, 1, "VerifyFdroidJar.java should only be compiled once per process")
                self.assertEqual(java_calls, 2, "java verifier should run for each JAR")

            # Also verify real JDK round-trip across two distinct JARs compiles javac once.
            if all(shutil.which(t) for t in ("keytool", "jarsigner", "javac", "java")):
                bs._cleanup_verifier_class_dir()
                storepass = "batch4-test-pass"
                with tempfile.TemporaryDirectory(prefix="alicehub-javac-real-") as td:
                    ks = Path(td) / "test.p12"
                    j1 = Path(td) / "entry.jar"
                    j2 = Path(td) / "index-v1.jar"
                    env = {**os.environ, "TEST_KS_PASS": storepass}
                    subprocess.run(
                        [
                            "keytool", "-genkeypair",
                            "-keystore", str(ks), "-storetype", "PKCS12",
                            "-alias", "fdroid", "-keyalg", "RSA", "-keysize", "2048",
                            "-validity", "10", "-dname", "CN=AliceHub Batch4",
                            "-storepass:env", "TEST_KS_PASS", "-keypass:env", "TEST_KS_PASS",
                        ],
                        check=True,
                        stdout=subprocess.DEVNULL,
                        stderr=subprocess.DEVNULL,
                        env=env,
                    )
                    fp = bs.export_keystore_fingerprint(ks, "fdroid", storepass)
                    bs.make_signed_jar("entry.json", b'{"version":20002}', j1, ks, "fdroid", storepass, storepass)
                    bs.make_signed_jar("index-v1.json", b'{"repo":{}}', j2, ks, "fdroid", storepass, storepass)
                    real_run = subprocess.run
                    real_javac = 0

                    def spy_run(cmd, *args, **kwargs):
                        nonlocal real_javac
                        if cmd and cmd[0] == "javac":
                            real_javac += 1
                        return real_run(cmd, *args, **kwargs)

                    with mock.patch.object(bs.subprocess, "run", side_effect=spy_run):
                        bs.verify_fdroid_jar(j1, "entry.json", fp)
                        bs.verify_fdroid_jar(j2, "index-v1.json", fp)
                    self.assertEqual(real_javac, 1, "Real JDK verification should compile VerifyFdroidJar.java once")
        finally:
            bs._cleanup_verifier_class_dir()

    def test_write_store_landing_escapes_html_without_double_escaping_code_tags(self) -> None:
        bs = self.bs
        with tempfile.TemporaryDirectory(prefix="alicehub-landing-xss-") as td:
            out_root = Path(td)
            evil_name = 'AliceHub-"><script>alert(1)</script>&x.AppImage'
            evil_fp_name = 'AliceHub-<img src=x onerror=1>.flatpak'
            summary = {
                "fdroid": {
                    "repoUrl": 'https://store.000.moe/fdroid/repo?a=1&b="x"',
                    "fingerprint": "AA<script>bad</script>BB",
                    "deepLink": 'fdroidrepos://store.000.moe/fdroid/repo?fingerprint=AA&x=">',
                },
                "altstore": {
                    "sourceUrl": "https://store.000.moe/altstore/source.json?a=1&b=2",
                    "sidestoreLink": 'sidestore://source?url=x" onclick="evil()',
                    "altstoreLink": "altstore://source?url=x&y=1",
                },
                "hbas": {
                    "repoUrl": "https://store.000.moe/hbas?x=<tag>",
                    "reposJsonUrl": "https://store.000.moe/hbas/repos.json?a=1&b=2",
                },
                "steamdeck": {
                    "arch": "x86_64",
                    "filename": evil_name,
                    "size": 10 * 1024 * 1024,
                    "sha256": 'deadbeef"<b>x</b>',
                    "downloadUrl": 'https://store.000.moe/steamdeck/test?a=1&b=">',
                    "githubUrl": 'https://github.com/TomorrowX6/AliceHub/releases/tag/x"y',
                },
                "linux-flatpak": {
                    "arch": "x86_64",
                    "filename": evil_fp_name,
                    "size": 20 * 1024 * 1024,
                    "sha256": "12345678",
                    "downloadUrl": "https://store.000.moe/linux-flatpak/app.flatpak",
                    "githubUrl": "https://github.com/TomorrowX6/AliceHub/releases/tag/abc",
                },
            }
            bs.write_store_landing(out_root, "https://store.000.moe", 'https://alice.000.moe/?x=">', summary)
            rendered = (out_root / "index.html").read_text(encoding="utf-8")

            self.assertNotIn("<script>", rendered)
            self.assertNotIn("<img ", rendered)
            self.assertNotIn("<b>x</b>", rendered)
            self.assertNotIn('onclick="evil()', rendered)
            self.assertIn("&lt;script&gt;alert(1)&lt;/script&gt;", rendered)
            self.assertIn("&lt;img src=x onerror=1&gt;", rendered)
            # <code> wrappers and `&&` entity in instructions must NOT be double-escaped
            self.assertIn("<code>chmod +x AliceHub-&quot;&gt;&lt;script&gt;alert(1)&lt;/script&gt;&amp;x.AppImage &amp;&amp; ./AliceHub-&quot;&gt;&lt;script&gt;alert(1)&lt;/script&gt;&amp;x.AppImage</code>", rendered)
            self.assertIn("<code>flatpak install --user AliceHub-&lt;img src=x onerror=1&gt;.flatpak</code>", rendered)
            self.assertNotIn("&lt;code&gt;", rendered)
            self.assertNotIn("&amp;amp;&amp;amp;", rendered)

    def test_verify_site_validates_guides_and_uniform_cache_busters(self) -> None:
        vs = self.vs
        site_sfx = vs.suffixes((REPO_ROOT / "docs/site.js").read_text(encoding="utf-8"), "docs/site.js")
        js_ver, css_ver = vs.verify_guides(REPO_ROOT / "docs", site_sfx)
        self.assertTrue(js_ver)
        self.assertTrue(css_ver)
        self.assertEqual(vs.live_guide_js_url("https://alice.000.moe/site.js"), "https://alice.000.moe/assets/guides/guide.js")

        # Synthetic docs tree tests (ensure uniformity is enforced without hardcoding any version string)
        with tempfile.TemporaryDirectory(prefix="alicehub-verify-guides-") as td:
            docs = Path(td) / "docs"
            shutil.copytree(REPO_ROOT / "docs/assets/guides", docs / "assets/guides")
            guides = docs / "assets/guides"

            # 1. Uniform version bump across all 10 guides + guide.js import MUST pass
            for html_file in guides.glob("*.html"):
                t = html_file.read_text(encoding="utf-8")
                t = re.sub(r"guide\.js\?v=[^\"']+", "guide.js?v=20990101z", t)
                t = re.sub(r"guide\.css\?v=[^\"']+", "guide.css?v=20990101a", t)
                html_file.write_text(t, encoding="utf-8")
            gjs = (guides / "guide.js").read_text(encoding="utf-8")
            (guides / "guide.js").write_text(
                re.sub(r"guide-data\.js\?v=[^\"']+", "guide-data.js?v=20990101z", gjs),
                encoding="utf-8",
            )
            self.assertEqual(vs.verify_guides(docs, site_sfx), ("20990101z", "20990101a"))

            # 2. Divergent guide.css?v= on one HTML fails
            mac_html = guides / "macos.html"
            mac_orig = mac_html.read_text(encoding="utf-8")
            mac_html.write_text(mac_orig.replace("guide.css?v=20990101a", "guide.css?v=stale"), encoding="utf-8")
            with self.assertRaises(SystemExit):
                vs.verify_guides(docs, site_sfx)
            mac_html.write_text(mac_orig, encoding="utf-8")

            # 3. Divergent guide.js?v= on one HTML fails
            mac_html.write_text(mac_orig.replace("guide.js?v=20990101z", "guide.js?v=stale"), encoding="utf-8")
            with self.assertRaises(SystemExit):
                vs.verify_guides(docs, site_sfx)
            mac_html.write_text(mac_orig, encoding="utf-8")

            # 4. guide.js import ./guide-data.js?v= mismatch fails
            gjs_cur = (guides / "guide.js").read_text(encoding="utf-8")
            (guides / "guide.js").write_text(gjs_cur.replace("guide-data.js?v=20990101z", "guide-data.js?v=old"), encoding="utf-8")
            with self.assertRaises(SystemExit):
                vs.verify_guides(docs, site_sfx)
            (guides / "guide.js").write_text(gjs_cur, encoding="utf-8")

            # 5. ASSET_SUFFIXES mismatch between guide.js and site.js fails
            (guides / "guide.js").write_text(gjs_cur.replace("'-web-wasm.zip'", "'-broken.zip'"), encoding="utf-8")
            with self.assertRaises(SystemExit):
                vs.verify_guides(docs, site_sfx)
            (guides / "guide.js").write_text(gjs_cur, encoding="utf-8")

            # 6. Missing platform HTML fails
            mac_html.unlink()
            with self.assertRaises(SystemExit):
                vs.verify_guides(docs, site_sfx)

        # 7. --live-url checks live site.js, live assets/guides/guide.js, AND live latest-release.json
        with tempfile.TemporaryDirectory(prefix="alicehub-live-verify-") as td:
            rel_json = Path(td) / "rel.json"
            rel_payload = {
                "tag_name": "abc1234",
                "assets": [
                    {"name": "AliceHub-abc1234.apk"},
                    {"name": "AliceHub-abc1234.ipa"},
                    {"name": "AliceHub-abc1234-ohos-unsigned.hap"},
                    {"name": "AliceHub-abc1234-macos-arm64.zip"},
                    {"name": "AliceHub-abc1234-macos-x86_64.zip"},
                    {"name": "AliceHub-abc1234-windows-x86_64-setup.exe"},
                    {"name": "AliceHub-abc1234-switch.zip"},
                    {"name": "AliceHub-abc1234-psvita.vpk"},
                    {"name": "AliceHub-abc1234-linux-x86_64.flatpak"},
                    {"name": "AliceHub-abc1234-steamdeck-x86_64.AppImage"},
                    {"name": "AliceHub-abc1234-web-wasm.zip"},
                ],
            }
            rel_bytes = json.dumps(rel_payload).encode("utf-8")
            rel_json.write_bytes(rel_bytes)
            site_bytes = (REPO_ROOT / "docs/site.js").read_bytes()
            guide_bytes = (REPO_ROOT / "docs/assets/guides/guide.js").read_bytes()
            fetched_urls: list[str] = []

            def fake_fetch_ok(url: str) -> bytes:
                fetched_urls.append(url)
                if "assets/guides/guide.js" in url:
                    return guide_bytes
                if "latest-release.json" in url:
                    return rel_bytes
                return site_bytes

            with (
                mock.patch.object(vs, "fetch", side_effect=fake_fetch_ok),
                mock.patch.object(
                    sys,
                    "argv",
                    ["verify_site.py", "--tag", "abc1234", "--release-json", str(rel_json), "--live-url", "https://alice.000.moe/site.js"],
                ),
            ):
                self.assertEqual(vs.main(), 0)
            self.assertEqual(len(fetched_urls), 3)
            self.assertTrue(fetched_urls[0].startswith("https://alice.000.moe/site.js?cb=abc1234"))
            self.assertTrue(fetched_urls[1].startswith("https://alice.000.moe/assets/guides/guide.js?cb=abc1234"))
            self.assertTrue(fetched_urls[2].startswith("https://alice.000.moe/latest-release.json?cb=abc1234"))

            def fake_fetch_stale_guide(url: str) -> bytes:
                if "assets/guides/guide.js" in url:
                    return guide_bytes.replace(b"'-psvita.vpk'", b"'-stale.vpk'")
                if "latest-release.json" in url:
                    return rel_bytes
                return site_bytes

            with (
                mock.patch.object(vs, "fetch", side_effect=fake_fetch_stale_guide),
                mock.patch.object(
                    sys,
                    "argv",
                    ["verify_site.py", "--tag", "abc1234", "--release-json", str(rel_json), "--live-url", "https://alice.000.moe/site.js"],
                ),
                self.assertRaises(SystemExit),
            ):
                vs.main()

            def fake_fetch_stale_live_release(url: str) -> bytes:
                if "assets/guides/guide.js" in url:
                    return guide_bytes
                if "latest-release.json" in url:
                    stale = dict(rel_payload, tag_name="0000000")
                    return json.dumps(stale).encode("utf-8")
                return site_bytes

            with (
                mock.patch.object(vs, "fetch", side_effect=fake_fetch_stale_live_release),
                mock.patch.object(
                    sys,
                    "argv",
                    ["verify_site.py", "--tag", "abc1234", "--release-json", str(rel_json), "--live-url", "https://alice.000.moe/site.js"],
                ),
                self.assertRaises(SystemExit),
            ):
                vs.main()

            def fake_fetch_missing_live_asset(url: str) -> bytes:
                if "assets/guides/guide.js" in url:
                    return guide_bytes
                if "latest-release.json" in url:
                    partial = dict(rel_payload, assets=[a for a in rel_payload["assets"] if not a["name"].endswith(".vpk")])
                    return json.dumps(partial).encode("utf-8")
                return site_bytes

            with (
                mock.patch.object(vs, "fetch", side_effect=fake_fetch_missing_live_asset),
                mock.patch.object(
                    sys,
                    "argv",
                    ["verify_site.py", "--tag", "abc1234", "--release-json", str(rel_json), "--live-url", "https://alice.000.moe/site.js"],
                ),
                self.assertRaises(SystemExit),
            ):
                vs.main()

    def test_optimize_r2_web_rar_link_rejection_and_integrity_checks(self) -> None:
        opt = _load_module("optimize_r2_web_test", REPO_ROOT / "scripts/optimize_r2_web.py")
        # 1. 7z extractor must NOT pass -snl
        with mock.patch.object(opt.shutil, "which", side_effect=lambda t: "/usr/bin/7z" if t == "7z" else None):
            argv = opt.find_rar_extractor()
            self.assertEqual(argv[0], "7z")
            self.assertNotIn("-snl", argv)

        # 2. validate_rar_archive_members rejects 7z Symbolic Link / Hard Link / Unix l-prefixed attributes
        for bad_out in (
            "Path = ok.afa\nSymbolic Link = /etc/passwd\n",
            "Path = ok.afa\nHard Link = other.afa\n",
            "Path = ok.afa\nAttributes = lrwxrwxrwx\n",
            "Path = ok.afa\nAttributes = _ lrwxrwxrwx\n",
        ):
            with mock.patch.object(opt.subprocess, "run", return_value=subprocess.CompletedProcess(["7z"], 0, stdout=bad_out)):
                with self.assertRaises(RuntimeError):
                    opt.validate_rar_archive_members("7z", Path("/tmp/a.rar"))

        # Clean 7z output passes
        with mock.patch.object(
            opt.subprocess,
            "run",
            return_value=subprocess.CompletedProcess(["7z"], 0, stdout="Path = /tmp/a.rar\nPath = Data/ok.afa\nAttributes = A -rw-r--r--\n"),
        ):
            opt.validate_rar_archive_members("7z", Path("/tmp/a.rar"))

        # 3. bsdtar rejects both 'l' (symlink) and 'h' (hardlink) entries
        for bad_tar in (
            "lrwxrwxrwx  0 root root 0 Jan  1 00:00 link -> /etc/passwd\n",
            "hrw-r--r--  0 root root 0 Jan  1 00:00 hard link to other\n",
        ):
            with mock.patch.object(opt.subprocess, "run", return_value=subprocess.CompletedProcess(["bsdtar"], 0, stdout=bad_tar)):
                with self.assertRaises(RuntimeError):
                    opt.validate_rar_archive_members("bsdtar", Path("/tmp/a.rar"))

        # 4. cmd_repack_rar_mods verifies downloaded .rar size & sha256 against row metadata
        src = (REPO_ROOT / "scripts/optimize_r2_web.py").read_text(encoding="utf-8")
        self.assertIn("Downloaded RAR size mismatch", src)
        self.assertIn("Downloaded RAR sha256 mismatch", src)


if __name__ == "__main__":
    unittest.main()
