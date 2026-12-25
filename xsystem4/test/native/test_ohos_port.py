#!/usr/bin/env python3
"""Unit and contract regression tests for the HarmonyOS NEXT (OHOS) port."""
from __future__ import annotations

import importlib.util
import json
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parents[3]
OHOS_DIR = REPO_ROOT / "ohos"
ETS_DIR = OHOS_DIR / "entry/src/main/ets"
OVERLAY_DIR = ETS_DIR / "overlay"
GAME_PAGE_ETS = ETS_DIR / "pages/GamePage.ets"
NAPI_DTS = OHOS_DIR / "entry/src/main/cpp/types/libalicehub_ohos/Index.d.ts"
CATALOG_SCRIPT = REPO_ROOT / "scripts/generate_ohos_catalog.py"
RELEASE_ASSETS_SCRIPT = REPO_ROOT / "scripts/release_assets.py"
RELEASE_NOTES_SCRIPT = REPO_ROOT / "scripts/release_notes.py"
VERIFY_SITE_SCRIPT = REPO_ROOT / "scripts/verify_site.py"
BUILD_YML = REPO_ROOT / ".github/workflows/build.yml"
SITE_JS = REPO_ROOT / "docs/site.js"
INDEX_HTML = REPO_ROOT / "docs/index.html"
OHOS_README = OHOS_DIR / "README.md"

EXPECTED_OVERLAY_FILES = (
    "InGameOverlay.ets",
    "QuickSavePanel.ets",
    "AudioMixerPanel.ets",
    "DisplaySettingsPanel.ets",
    "ModifierPanel.ets",
    "VirtualGamepadOverlay.ets",
)


def _strip_json5_comments_and_trailing_commas(raw: str) -> str:
    # Remove single-line // comments (outside double-quoted strings) and /* ... */ blocks
    out: list[str] = []
    i = 0
    n = len(raw)
    in_str = False
    while i < n:
        ch = raw[i]
        if in_str:
            out.append(ch)
            if ch == "\\" and i + 1 < n:
                out.append(raw[i + 1])
                i += 2
                continue
            if ch == '"':
                in_str = False
            i += 1
            continue
        if ch == '"':
            in_str = True
            out.append(ch)
            i += 1
            continue
        if ch == "/" and i + 1 < n and raw[i + 1] == "/":
            while i < n and raw[i] != "\n":
                i += 1
            continue
        if ch == "/" and i + 1 < n and raw[i + 1] == "*":
            i += 2
            while i + 1 < n and not (raw[i] == "*" and raw[i + 1] == "/"):
                i += 1
            i += 2
            continue
        out.append(ch)
        i += 1
    cleaned = "".join(out)
    cleaned = re.sub(r",(\s*[}\]])", r"\1", cleaned)
    return cleaned


def _load_json5(path: Path) -> dict[str, Any]:
    raw = path.read_text(encoding="utf-8")
    return json.loads(_strip_json5_comments_and_trailing_commas(raw))


def _load_module(name: str, path: Path) -> Any:
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


class OhosCatalogGeneratorTests(unittest.TestCase):
    def test_generate_ohos_catalog_check_cli_passes(self) -> None:
        self.assertTrue(CATALOG_SCRIPT.is_file(), "scripts/generate_ohos_catalog.py missing")
        proc = subprocess.run(
            [sys.executable, str(CATALOG_SCRIPT), "--check"],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"generate_ohos_catalog.py --check failed:\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}",
        )
        self.assertIn("OHOS catalog check OK", proc.stdout)

    def test_generated_catalog_schema_and_anchor_games(self) -> None:
        mod = _load_module("generate_ohos_catalog", CATALOG_SCRIPT)
        games = mod.build_catalog()
        mod.validate_catalog(games)
        self.assertGreaterEqual(len(games), 170)

        required_keys = {
            "id",
            "defaultDirName",
            "expectedAinName",
            "engine",
            "iconFile",
            "titles",
            "accentColor",
            "borderColor",
            "frameColor",
            "supportsOnlineBaseInstall",
            "onlineBaseCdnUrl",
            "supportsOnlineMod",
            "supportsLocalMod",
            "isRance10",
            "isCnPatch",
            "overlayCdnBaseUrl",
            "overlayCatalogRelPath",
            "supportsUncensoredPatch",
            "hasChinese",
            "releaseDate",
            "rating",
            "aliases",
        }
        by_id = {g["id"]: g for g in games}
        for anchor, expected_engine in (
            ("rance10", "xsystem4"),
            ("dohnadohna", "xsystem4"),
            ("rance41", "system3"),
            ("kichikuou", "xsystem35"),
        ):
            self.assertIn(anchor, by_id)
            self.assertEqual(by_id[anchor]["engine"], expected_engine)
            self.assertEqual(set(by_id[anchor].keys()), required_keys)
            self.assertEqual(set(by_id[anchor]["titles"].keys()), {"zh", "en", "ja"})
            self.assertIsInstance(by_id[anchor]["expectedAinName"], str)
            self.assertIsInstance(by_id[anchor]["onlineBaseCdnUrl"], str)
            self.assertIsInstance(by_id[anchor]["overlayCdnBaseUrl"], str)
        self.assertEqual(by_id["rance10"]["rating"], 90.7)

        rendered = mod.render_catalog_json(games)
        parsed = json.loads(rendered)
        self.assertIsInstance(parsed, list)
        self.assertEqual(len(parsed), len(games))

    def test_write_build_info_stamps_commit_sha(self) -> None:
        mod = _load_module("generate_ohos_catalog", CATALOG_SCRIPT)
        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "build_info.json"
            payload = mod.write_build_info(out_path, commit_sha="1a2b3c4")
            self.assertEqual(payload, {"versionName": "1a2b3c4", "commit": "1a2b3c4"})
            loaded = json.loads(out_path.read_text(encoding="utf-8"))
            self.assertEqual(loaded["commit"], "1a2b3c4")
            self.assertEqual(loaded["versionName"], "1a2b3c4")


class OhosConfigSchemaTests(unittest.TestCase):
    def test_app_json5_has_no_build_version(self) -> None:
        app_json5 = OHOS_DIR / "AppScope/app.json5"
        self.assertTrue(app_json5.is_file(), "ohos/AppScope/app.json5 missing")
        doc = _load_json5(app_json5)
        app_block = doc.get("app", {})
        self.assertNotIn("buildVersion", app_block, "app.json5 must not contain deprecated buildVersion")
        self.assertEqual(app_block.get("bundleName"), "io.github.alicehub")

    def test_hvigor_and_oh_package_model_version(self) -> None:
        for rel in ("oh-package.json5", "hvigor/hvigor-config.json5"):
            path = OHOS_DIR / rel
            self.assertTrue(path.is_file(), f"ohos/{rel} missing")
            doc = _load_json5(path)
            self.assertEqual(doc.get("modelVersion"), "6.0.1", f"{rel} modelVersion mismatch")

    def test_build_profile_sdk_and_signing_configs(self) -> None:
        path = OHOS_DIR / "build-profile.json5"
        self.assertTrue(path.is_file(), "ohos/build-profile.json5 missing")
        doc = _load_json5(path)
        app_cfg = doc.get("app", {})
        self.assertEqual(app_cfg.get("signingConfigs"), [], "Release repo must keep signingConfigs empty")
        products = app_cfg.get("products", [])
        self.assertTrue(products, "build-profile.json5 products missing")
        default_product = next((p for p in products if p.get("name") == "default"), None)
        self.assertIsNotNone(default_product, "default product missing in build-profile.json5")
        self.assertEqual(default_product.get("compatibleSdkVersion"), "5.0.4(16)")

    def test_main_pages_includes_game_page(self) -> None:
        main_pages = OHOS_DIR / "entry/src/main/resources/base/profile/main_pages.json"
        self.assertTrue(main_pages.is_file())
        doc = json.loads(main_pages.read_text(encoding="utf-8"))
        self.assertIn("pages/GamePage", doc.get("src", []))


class OhosArkTsOverlayContractTests(unittest.TestCase):
    def _owned_ets_files(self) -> list[Path]:
        files = [GAME_PAGE_ETS] + [OVERLAY_DIR / name for name in EXPECTED_OVERLAY_FILES]
        for p in files:
            self.assertTrue(p.is_file(), f"Expected ArkTS file missing: {p.relative_to(REPO_ROOT)}")
        return files

    def test_zero_any_or_unknown_annotations_and_kit_imports_only(self) -> None:
        forbidden_patterns = (
            (re.compile(r":\s*any\b"), "explicit ': any' type annotation"),
            (re.compile(r"\bas\s+any\b"), "'as any' type cast"),
            (re.compile(r"<\s*any\s*>"), "'<any>' generic type"),
            (re.compile(r":\s*unknown\b"), "explicit ': unknown' type annotation"),
            (re.compile(r"from\s+['\"]@ohos\."), "deprecated '@ohos.*' import instead of '@kit.*'"),
        )
        for path in self._owned_ets_files():
            src = path.read_text(encoding="utf-8")
            for pat, desc in forbidden_patterns:
                self.assertIsNone(
                    pat.search(src),
                    f"{path.relative_to(REPO_ROOT)} contains forbidden {desc}",
                )

    def test_napi_contract_symbols_used_match_pinned_dts(self) -> None:
        dts = NAPI_DTS.read_text(encoding="utf-8")
        exported_fns = set(re.findall(r"export\s+const\s+(\w+)\s*:", dts))
        self.assertTrue(exported_fns, "Failed to parse exported functions from libalicehub_ohos/Index.d.ts")

        combined_calls: set[str] = set()
        for path in self._owned_ets_files():
            src = path.read_text(encoding="utf-8")
            self.assertIn("from 'libalicehub_ohos.so'", src, f"{path.name} must import libalicehub_ohos.so")
            for fn_name in re.findall(r"\balicehub\.(\w+)\s*\(", src):
                self.assertIn(
                    fn_name,
                    exported_fns,
                    f"{path.name} calls unknown NAPI method alicehub.{fn_name}() not in Index.d.ts",
                )
                combined_calls.add(fn_name)

        expected_core_calls = {
            "launchGame",
            "stopGame",
            "isGameRunning",
            "setGameSpeed",
            "setCtrlSkip",
            "setAudioMixer",
            "getAudioMixerJson",
            "saveScreenshotAsync",
            "setUpscaler",
            "setFontScale",
            "quickSaveSlotAsync",
            "quickLoadSlotAsync",
            "quickDeleteSlot",
            "quickListSlotsJson",
            "getModifierStateJson",
            "getModifierLocksJson",
            "setModifierLocksJson",
            "applyModifierAction",
            "setVirtualDpad",
            "setVirtualButton",
            "clearVirtualInputs",
            "sendKeyEvent",
            "sendMouseButton",
        }
        missing = expected_core_calls - combined_calls
        self.assertFalse(missing, f"Missing expected NAPI calls across GamePage/overlay: {sorted(missing)}")

    def test_game_page_xcomponent_and_lifecycle_hooks(self) -> None:
        src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("SDL_XComponent", src)
        self.assertIn("XComponentType.SURFACE", src)
        self.assertIn("libraryname: 'SDL3'", src)
        self.assertIn("AUTO_ROTATION_LANDSCAPE", src)
        self.assertIn("setWindowKeepScreenOn(this.keepScreenOn)", src)
        self.assertIn("setWindowKeepScreenOn(false)", src)
        self.assertIn("SDL_VIDEO_ALLOW_SCREENSAVER", src)
        self.assertIn("const settings: GlobalSettings =", src)
        self.assertIn("setWindowSystemBarEnable([])", src)
        self.assertIn("onBackPress()", src)
        self.assertIn("router.back()", src)

        sdl3_patch = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        self.assertIn('getenv("SDL_VIDEO_ALLOW_SCREENSAVER")', sdl3_patch)

    def test_modifier_panel_uses_native_xsystem4_action_keys(self) -> None:
        src = (OVERLAY_DIR / "ModifierPanel.ets").read_text(encoding="utf-8")
        modifier_c = (REPO_ROOT / "xsystem4/src/modifier.c").read_text(encoding="utf-8")
        for expected_key in ("refillPartyHp", "ddCheatAddMoney", "srAddGold", "evCheatAddMoney"):
            self.assertIn(expected_key, src)
            self.assertIn(f'"{expected_key}"', modifier_c)
        self.assertNotIn('"cheat":"fullHeal"', src)
        self.assertNotIn('"addMoney":100000', src)
        self.assertIn("parsed.ok", src)

    def test_mod_service_incremental_prereqs_and_subdir_protection(self) -> None:
        src = (ETS_DIR / "services/ModAndPatchService.ets").read_text(encoding="utf-8")
        self.assertIn("resolveOnlineModInstallPlan", src)
        self.assertIn("isKnownGameSubdirectory", src)
        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        self.assertIn("this.modReleases", detail_src)

    def test_update_check_reads_stamped_build_info(self) -> None:
        upd_src = (ETS_DIR / "services/UpdateCheckService.ets").read_text(encoding="utf-8")
        settings_src = (ETS_DIR / "pages/SettingsPage.ets").read_text(encoding="utf-8")
        self.assertIn("build_info.json", upd_src)
        self.assertIn("getBuildInfo", upd_src)
        self.assertIn("getBuildInfo().versionName", settings_src)

    def test_napi_launch_does_not_wipe_prelaunch_cached_options(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        m = re.search(r"napi_value NapiLaunchGame\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m)
        self.assertNotIn("g_cached = CachedRuntimeOptions", m.group(1))

    def test_scrollbar_scale_and_font_scale_bounds_wired_to_native(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn("scrollbar_scale_set", napi_src)
        self.assertIn("g_cached.scrollbar_scale", napi_src)

        game_page = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("alicehub.setFontScale(this.fontScale, this.scrollbarScale)", game_page)

        font_sheet = (ETS_DIR / "components/FontSettingsSheet.ets").read_text(encoding="utf-8")
        self.assertNotIn("alicehub_ui_extras", font_sheet)
        self.assertIn("FONT_SCALE_MIN: number = 75", font_sheet)
        self.assertIn("FONT_SCALE_MAX: number = 160", font_sheet)
        self.assertIn("SCROLLBAR_SCALE_MIN: number = 75", font_sheet)
        self.assertIn("SCROLLBAR_SCALE_MAX: number = 300", font_sheet)

        display_panel = (OVERLAY_DIR / "DisplaySettingsPanel.ets").read_text(encoding="utf-8")
        self.assertIn("FONT_SCALE_MIN: number = 75", display_panel)
        self.assertIn("FONT_SCALE_MAX: number = 160", display_panel)

        settings_svc = (ETS_DIR / "services/SettingsService.ets").read_text(encoding="utf-8")
        self.assertIn("clampNumber(parsed.scrollbarScale, 75, 300, 100)", settings_svc)
        self.assertIn("clampNumber(copy.scrollbarScale, 75, 300, 100)", settings_svc)

    def test_background_hooks_dispatch_onto_engine_thread(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        m_napi = re.search(r"napi_value NapiNotifyBackground\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m_napi)
        self.assertIn("push_sdl2_lifecycle_event", m_napi.group(1))

        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        m_x4 = re.search(r"void xsystem4_notify_background\b(.*?)^\}", video_c, re.S | re.M)
        self.assertIsNotNone(m_x4)
        self.assertNotIn("savedata_flush_on_background", m_x4.group(1))

        gfx35_c = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        m_x35 = re.search(r"void xsystem35_notify_background\b(.*?)^\}", gfx35_c, re.S | re.M)
        self.assertIsNotNone(m_x35)
        self.assertNotIn("SDL_RenderFlush", m_x35.group(1))
        self.assertIn("SDL_PushEvent", m_x35.group(1))

        s3_cpp = (REPO_ROOT / "cmake/system3/platform.cpp").read_text(encoding="utf-8")
        m_s3 = re.search(r"void alicehub_s3_notify_background\b(.*?)^\}", s3_cpp, re.S | re.M)
        self.assertIsNotNone(m_s3)
        self.assertNotIn("alicehub_system3_on_background", m_s3.group(1))
        self.assertIn("SDL_PushEvent", m_s3.group(1))

        build_sh = (OHOS_DIR / "build-native.sh").read_text(encoding="utf-8")
        self.assertNotIn("grep -q", build_sh)

        for ets in ETS_DIR.rglob("*.ets"):
            src = ets.read_text(encoding="utf-8")
            self.assertNotIn("FontWeight.SemiBold", src, f"{ets.name} uses unsupported FontWeight.SemiBold")

    def test_all_ets_strict_arkts_rules_and_no_common_attribute_prop_collisions(self) -> None:
        checked_subdirs = ("pages", "components", "services", "overlay", "model")
        forbidden_patterns = (
            (re.compile(r":\s*any\b"), "explicit ': any' type annotation"),
            (re.compile(r"\bas\s+any\b"), "'as any' type cast"),
            (re.compile(r"<\s*any\s*>"), "'<any>' generic type"),
            (re.compile(r":\s*unknown\b"), "explicit ': unknown' type annotation"),
            (re.compile(r"\bFontWeight\.SemiBold\b"), "unsupported FontWeight.SemiBold"),
            (re.compile(r"from\s+['\"]@ohos\."), "deprecated '@ohos.*' import instead of '@kit.*'"),
        )
        common_attr_names = {
            "borderColor",
            "backgroundColor",
            "width",
            "height",
            "padding",
            "margin",
            "opacity",
            "borderRadius",
            "enabled",
            "id",
            "fontColor",
            "fontSize",
        }
        state_field_re = re.compile(
            r"@(?:Prop|State|Link)\s+(?:@\w+(?:\([^)]*\))?\s+)*(?:private\s+|public\s+)?(\w+)\s*[:?]"
        )

        ets_files: list[Path] = []
        for sub in checked_subdirs:
            sub_dir = ETS_DIR / sub
            if sub_dir.is_dir():
                ets_files.extend(sorted(sub_dir.rglob("*.ets")))
        self.assertTrue(ets_files, "No ArkTS files found under ohos/entry/src/main/ets/")

        for path in ets_files:
            src = path.read_text(encoding="utf-8")
            rel = path.relative_to(REPO_ROOT)
            for pat, desc in forbidden_patterns:
                self.assertIsNone(pat.search(src), f"{rel} contains forbidden {desc}")
            for match in state_field_re.finditer(src):
                field_name = match.group(1)
                self.assertNotIn(
                    field_name,
                    common_attr_names,
                    f"{rel} declares @Prop/@State/@Link '{field_name}' which collides with ArkUI CommonAttribute",
                )

    def test_all_app_media_references_exist(self) -> None:
        media_dirs = (
            OHOS_DIR / "entry/src/main/resources/base/media",
            OHOS_DIR / "AppScope/resources/base/media",
        )
        valid_exts = {".svg", ".png", ".jpg", ".jpeg", ".webp", ".json"}
        available_media: set[str] = set()
        for mdir in media_dirs:
            if mdir.is_dir():
                for f in mdir.iterdir():
                    if f.is_file() and f.suffix.lower() in valid_exts:
                        available_media.add(f.stem)
        self.assertTrue(available_media, "No media resources found in ohos media directories")

        media_ref_re = re.compile(r"\$r\(\s*['\"]app\.media\.(\w+)['\"]\s*\)")
        total_refs = 0
        for ets in sorted(ETS_DIR.rglob("*.ets")):
            src = ets.read_text(encoding="utf-8")
            rel = ets.relative_to(REPO_ROOT)
            for match in media_ref_re.finditer(src):
                name = match.group(1)
                total_refs += 1
                self.assertIn(
                    name,
                    available_media,
                    f"{rel} references missing media resource app.media.{name}",
                )
        self.assertGreater(total_refs, 0, "Expected $r('app.media.*') references across ArkTS files")

    def test_modifier_panel_every_action_and_numeric_key_exists_in_modifier_c(self) -> None:
        src = (OVERLAY_DIR / "ModifierPanel.ets").read_text(encoding="utf-8")
        modifier_c = (REPO_ROOT / "xsystem4/src/modifier.c").read_text(encoding="utf-8")

        # Verify every JSON key inside defaultActionsForGame ModifierActionItem payloads
        action_payload_re = re.compile(
            r"new\s+ModifierActionItem\([^,]+,\s*[^,]+,\s*'(\{[^']+\})'"
        )
        action_keys_checked: set[str] = set()
        for match in action_payload_re.finditer(src):
            payload = json.loads(match.group(1))
            self.assertIsInstance(payload, dict)
            for key in payload.keys():
                self.assertIn(
                    f'"{key}"',
                    modifier_c,
                    f"ModifierPanel action key '{key}' does not exist in xsystem4/src/modifier.c",
                )
                action_keys_checked.add(key)
        self.assertGreaterEqual(len(action_keys_checked), 30)

        # Verify every NumericFieldSpec(actionKey, stateKey, ...) key exists verbatim in modifier.c
        numeric_field_re = re.compile(
            r"new\s+NumericFieldSpec\(\s*'([^']+)'\s*,\s*'([^']+)'"
        )
        numeric_action_keys: set[str] = set()
        for match in numeric_field_re.finditer(src):
            action_key, state_key = match.group(1), match.group(2)
            self.assertIn(
                f'"{action_key}"',
                modifier_c,
                f"ModifierPanel numeric actionKey '{action_key}' does not exist in xsystem4/src/modifier.c",
            )
            self.assertIn(
                f'"{state_key}"',
                modifier_c,
                f"ModifierPanel numeric stateKey '{state_key}' does not exist in xsystem4/src/modifier.c",
            )
            numeric_action_keys.add(action_key)

        for required_key in (
            "ddMoney",
            "ddTurn",
            "ddTp",
            "ddTpMax",
            "ddWorkerLimit",
            "turn",
            "difficulty",
            "battleAp",
            "foodTicket",
            "partyHp",
            "humanCount",
            "srGold",
            "srAp",
            "srApMax",
            "srSatisfaction",
            "srTroopLimit",
            "evMoney",
            "r01Gold",
            "r02Gold",
            "r03Gold",
            "r08Gold",
            "r09Gold",
        ):
            self.assertIn(required_key, numeric_action_keys)

        for required_ui in (
            "经营与资源",
            "战斗与资源数值",
            "内政与国库数值",
            "角色与金钱数值",
            "确认高危修改",
            "pendingHighRiskPayload",
            "确定应用",
        ):
            self.assertIn(required_ui, src)

    def test_in_game_overlay_and_panels_android_alignment(self) -> None:
        overlay_src = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        for token in (
            "app.media.ic_launcher",
            "this.takeCleanScreenshot()",
            "ModifierPanel({",
            "app.media.ic_close",
            "StatusChip",
            "gameSpeedPct !== 100",
            "SPEED_MAX_PCT: number = 500",
            "contrastOnColor",
            "accentOnSurface",
            "showFloatingOrb",
        ):
            self.assertIn(token, overlay_src)

        qs_src = (OVERLAY_DIR / "QuickSavePanel.ets").read_text(encoding="utf-8")
        for token in (
            "app.media.ic_action_delete",
            "pendingDeleteSlot",
            "quickDeleteSlot",
            "accentCardWashStart",
            "contrastOnColor",
            "确定删除槽位",
        ):
            self.assertIn(token, qs_src)

        mixer_src = (OVERLAY_DIR / "AudioMixerPanel.ets").read_text(encoding="utf-8")
        for token in (
            "app.media.ic_volume_off",
            "app.media.ic_volume_up",
            "accentCardWashStart",
            "MIXER_MAX_PCT: number = 200",
            "恢复默认 (100%)",
        ):
            self.assertIn(token, mixer_src)

        disp_src = (OVERLAY_DIR / "DisplaySettingsPanel.ets").read_text(encoding="utf-8")
        for token in (
            "anime4k",
            "fsr",
            "cas",
            "lanczos",
            "catmull_rom",
            "xbrz",
            "sharp_bilinear",
            "nearest",
            "FONT_SCALE_MIN: number = 75",
            "FONT_SCALE_MAX: number = 160",
            "accentOnSurface",
            "重置",
        ):
            self.assertIn(token, disp_src)

        vpad_src = (OVERLAY_DIR / "VirtualGamepadOverlay.ets").read_text(encoding="utf-8")
        for token in (
            "gamepadOpacity",
            "gamepadScale",
            "layoutJson",
            "btnA",
            "btnB",
            "btnMenu",
            "btnCtrl",
            "abxySwap",
            "toggleAbxySwap",
            "dispatchFaceA",
            "dispatchFaceB",
            "this.releaseAll()",
            "this.abxySwap ? 'B' : 'A'",
            "this.abxySwap ? 'A' : 'B'",
            "this.abxySwap ? 'B/A' : 'A/B'",
        ):
            self.assertIn(token, vpad_src)

        types_src = (ETS_DIR / "model/Types.ets").read_text(encoding="utf-8")
        for token in ("export interface GamepadLayoutConfig", "abxySwap: boolean", "virtualGamepadAbxySwap: boolean"):
            self.assertIn(token, types_src)

        settings_svc_src = (ETS_DIR / "services/SettingsService.ets").read_text(encoding="utf-8")
        for token in (
            "getGamepadLayoutConfig",
            "saveGamepadLayoutConfig",
            "parsed.abxySwap === true",
            "parsed.virtualGamepadAbxySwap === true",
        ):
            self.assertIn(token, settings_svc_src)

        gp_sheet_src = (ETS_DIR / "components/GamepadSettingsSheet.ets").read_text(encoding="utf-8")
        for token in (
            "A/B 键位互换（Xbox/任天堂）",
            "this.abxySwap ? 'B' : 'A'",
            "this.abxySwap ? 'A' : 'B'",
            "onToggleAbxySwap",
        ):
            self.assertIn(token, gp_sheet_src)

        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        for token in (
            "floatingOverlayEnabled",
            "virtualGamepadOpacity",
            "virtualGamepadScale",
            "virtualGamepadAbxySwap",
            "gamepadAbxySwap",
            "persistAbxySwap",
            "gamepadConfigJson",
            "setGamepadConfigJson",
        ):
            self.assertIn(token, game_page_src)

    def test_launcher_pages_android_ui_alignment(self) -> None:
        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        for token in (
            "List(",
            "accentCardWashStart",
            "app.media.ic_search",
            "app.media.ic_sort",
            "app.media.ic_settings",
        ):
            self.assertIn(token, index_src, f"Index.ets missing Android UI alignment token: {token}")

        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        for token in (
            "ActionRowItem",
            "app.media.ic_star_filled",
            "app.media.ic_action_delete",
            "TouchGuideDialog",
        ):
            self.assertIn(token, detail_src, f"GameDetailPage.ets missing Android UI alignment token: {token}")

        settings_src = (ETS_DIR / "pages/SettingsPage.ets").read_text(encoding="utf-8")
        for token in (
            "TriTonePaletteSwatch",
            "CustomPaletteDialog",
            "SectionHeader",
        ):
            self.assertIn(token, settings_src, f"SettingsPage.ets missing Android UI alignment token: {token}")

    def test_android_window_insets_and_launcher_controls(self) -> None:
        res = REPO_ROOT / "project/app/src/main/res"
        kit = (ETS_DIR / "components/AndroidUiKit.ets").read_text(encoding="utf-8")
        insets = kit.split("function androidScreenInset(", 1)[1].split("}", 1)[0]
        for width in (0, 700, 1100):
            folder = f"values-w{width}dp" if width else "values"
            dimen = ET.parse(res / folder / "dimens.xml").findtext("dimen[@name='ui_screen_padding_h']")
            inset = int(dimen.removesuffix("dp"))
            self.assertIn(f"widthVp >= {width} ? {inset}" if width else f": {inset};", insets)
        for name in ("pages/Index", "pages/GameDetailPage", "pages/SettingsPage",
                     "components/AiTranslateSheet", "components/FontSettingsSheet",
                     "components/GamepadSettingsSheet", "components/ModManagerSheet",
                     "components/SaveManagerSheet", "components/UpscalingSheet"):
            page = (ETS_DIR / f"{name}.ets").read_text(encoding="utf-8")
            self.assertIn("AndroidTopBar({", page, name)
            self.assertIn("left: this.screenInset, right: this.screenInset", page, name)
        index = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        android = "{http://schemas.android.com/apk/res/android}"
        launcher = ET.parse(res / "layout/launcher.xml")
        for view_id in ("filter_chip_all", "filter_chip_system4"):
            chip = launcher.find(f".//*[@{android}id='@+id/{view_id}']")
            self.assertEqual(chip.get(android + "layout_height"), "38dp")
            self.assertEqual(chip.get(android + "paddingStart"), "11dp")
        chip_builder = index.split("private filterChip(", 1)[1].split("@Builder", 1)[0]
        self.assertIn(".padding({ left: 11, right: 11 })", chip_builder)
        self.assertIn(".height(38)", chip_builder)
        self.assertIn("EnterKeyType.Search", index)
        self.assertIn("requestFocus(", index)
        self.assertIn(".contentStartOffset(8)", index)
        self.assertIn("this.emptyStateIcon()", index)
        for src in (index, (ETS_DIR / "components/GameIconView.ets").read_text(encoding="utf-8")):
            self.assertIn(".objectFit(ImageFit.Contain)", src.split("Image(this.pixelMap)", 1)[1].split("}", 1)[0])

    def test_android_floating_menu_and_launcher_artwork(self) -> None:
        android = REPO_ROOT / "project/app/src/main"
        drawable = ET.parse(android / "res/drawable/ic_launcher.xml")
        svg = ET.parse(OHOS_DIR / "entry/src/main/resources/base/media/ic_launcher.svg")
        paths = svg.findall("{http://www.w3.org/2000/svg}path")
        self.assertEqual(len(paths), len(drawable.findall("path")))
        ns = "{http://schemas.android.com/apk/res/android}"
        for src, dst in zip(drawable.findall("path"), paths):
            for key, attr in (("pathData", "d"), ("fillColor", "fill"), ("strokeColor", "stroke")):
                self.assertEqual(src.get(ns + key), dst.get(attr))

        overlay = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        android_menu = (android / "java/io/github/kichikuou/xsystem4/FloatingModifierOverlay.kt").read_text(encoding="utf-8")
        size = re.search(r"val sizePx = dp\((\d+)\)", android_menu).group(1)
        self.assertIn(f"const ORB_SIZE: number = {size};", overlay)
        self.assertIn("Image($r('app.media.ic_launcher'))", overlay)
        orb = overlay.split("Image($r('app.media.ic_launcher'))", 1)[1].split(".width(ORB_SIZE)", 1)[0]
        self.assertNotIn(".fillColor(", orb)
        self.assertIn(".width(28)", orb)
        self.assertIn(".height(28)", orb)
        for label in ("游戏倍速 · ", "即时存档…", "独立混音器 · ", "一键纯净截图", "快速关闭游戏…", "隐藏悬浮图标"):
            self.assertIn(label, android_menu)
            self.assertIn(label, overlay)
        self.assertIn("presets = listOf(100, 150, 200, 300, 400, 500)", android_menu)
        self.assertIn("[[100, 150, 200], [300, 400, 500]]", overlay)
        self.assertIn("this.setEngineSpeed(this.gameSpeedPct)", overlay)
        self.assertIn("this.commitSpeed(this.previewSpeedPct)", overlay)
        self.assertIn("this.commitSpeed(100)", overlay)
        game = GAME_PAGE_ETS.read_text(encoding="utf-8")
        back = game.split("onBackPress(): boolean", 1)[1].split("\n  }", 1)[0]
        self.assertLess(back.index("this.overlayPage = 'menu'"), back.index("this.panelExpanded = false"))

    def test_game_tools_inherit_the_same_theme_as_the_menu(self) -> None:
        overlay = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        self.assertIn("resolveActivePalette(this.colorMode, this.themeMode", overlay)
        for name in ("QuickSavePanel", "AudioMixerPanel", "DisplaySettingsPanel", "ModifierPanel"):
            invocation = overlay.split(f"{name}({{", 1)[1].split("})", 1)[0]
            self.assertIn("palette: this.palette()", invocation, name)
            panel = (OVERLAY_DIR / f"{name}.ets").read_text(encoding="utf-8")
            self.assertIn("accentOnSurface(this.accentColor, this.palette)", panel, name)
            self.assertIn(".backgroundColor(this.palette.surface)", panel, name)
            self.assertIn(".fontColor(this.palette.textPrimary)", panel, name)
            self.assertNotIn("CARD_SURFACE_DARK", panel, name)

    def test_virtual_gamepad_matches_android_dpad_and_button_colors(self) -> None:
        src = (OVERLAY_DIR / "VirtualGamepadOverlay.ets").read_text(encoding="utf-8")
        editor = (ETS_DIR / "components/GamepadSettingsSheet.ets").read_text(encoding="utf-8")
        artwork = (ETS_DIR / "components/GamepadControls.ets").read_text(encoding="utf-8")
        android = (REPO_ROOT / "project/app/src/main/java/io/github/kichikuou/xsystem4/VirtualGamepadView.kt")
        view = android.read_text(encoding="utf-8")
        for rgb in ((24, 28, 38), (210, 224, 248), (66, 165, 245), (53, 122, 214), (31, 122, 69)):
            self.assertIn(", ".join(map(str, rgb)) + ")", view)
            self.assertIn(bytes(rgb).hex().upper(), artwork)
        for page in (src, editor):
            self.assertIn("GamepadDpad({", page)
            self.assertIn("gamepadButtonFill(", page)
        self.assertIn("Polygon()", artwork)
        self.assertIn("this.handleDpadTouch(event)", src)

    def test_game_detail_page_three_card_action_grouping(self) -> None:
        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        marker1 = "// Group Card 1 — Official Store"
        marker2 = "// Group Card 2 — Local Files"
        marker3 = "// Group Card 3 — Game Tools"
        end_marker = "// ===== Full-Screen Secondary Sub-Sheets ====="

        idx1 = detail_src.find(marker1)
        idx2 = detail_src.find(marker2)
        idx3 = detail_src.find(marker3)
        idx_end = detail_src.find(end_marker)
        self.assertGreater(idx1, 0, "Missing Group Card 1 (Official Store) in GameDetailPage.ets")
        self.assertGreater(idx2, idx1, "Missing Group Card 2 (Local Files) after Card 1")
        self.assertGreater(idx3, idx2, "Missing Group Card 3 (Game Tools) after Card 2")
        self.assertGreater(idx_end, idx3, "Missing end marker after Group Card 3")

        card1 = detail_src[idx1:idx2]
        card2 = detail_src[idx2:idx3]
        card3 = detail_src[idx3:idx_end]

        # Card 1: standalone Official Store card, 20vp rounded, margin top 14, clip(true), no divider
        self.assertEqual(card1.count("ActionRowItem("), 1, "Card 1 must contain only the official store row")
        self.assertIn("rowTitle: '支持正版'", card1)
        self.assertNotIn("CardDivider(", card1, "Card 1 must not contain any CardDivider")
        self.assertIn(".margin({ top: 14 })", card1)
        self.assertIn(".borderRadius(20)", card1)
        self.assertIn(".clip(true)", card1)

        # Card 2: Local files (install, mod/patch, saves, fonts), margin top 12
        self.assertIn(".margin({ top: 12 })", card2)
        self.assertIn(".borderRadius(20)", card2)
        self.assertIn(".clip(true)", card2)
        card2_rows = [
            "rowTitle: '在线安装'",
            "rowTitle: '本地安装'",
            "rowTitle: this.modRowTitle()",
            "rowTitle: '无码补丁'",
            "rowTitle: '存档管理'",
            "rowTitle: '字体设置'",
        ]
        pos = -1
        for row in card2_rows:
            next_pos = card2.find(row)
            self.assertGreater(next_pos, pos, f"Card 2 row out of order or missing: {row}")
            pos = next_pos
        self.assertNotIn("rowTitle: '支持正版'", card2)
        self.assertNotIn("rowTitle: '画面超分'", card2)

        # Card 3: Game tools starting directly with 画面超分 (no leading divider), margin top 12
        self.assertIn(".margin({ top: 12 })", card3)
        self.assertIn(".borderRadius(20)", card3)
        self.assertIn(".clip(true)", card3)
        first_row_pos = card3.find("ActionRowItem(")
        first_div_pos = card3.find("CardDivider(")
        self.assertGreater(first_row_pos, 0)
        self.assertGreater(first_div_pos, first_row_pos, "Card 3 must not start with a leading CardDivider")
        card3_rows = [
            "rowTitle: '画面超分'",
            "rowTitle: 'AI 机器翻译'",
            "rowTitle: '游戏修改器'",
            "rowTitle: '手柄设置'",
            "rowTitle: '触屏操作说明'",
        ]
        pos = -1
        for row in card3_rows:
            next_pos = card3.find(row)
            self.assertGreater(next_pos, pos, f"Card 3 row out of order or missing: {row}")
            pos = next_pos
        self.assertNotIn("rowTitle: '存档管理'", card3)
        self.assertNotIn("rowTitle: '字体设置'", card3)



    def test_game_detail_text_encoding_label_value_order(self) -> None:
        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        start = detail_src.index("// Text encoding row")
        end = detail_src.index("// Primary Play / Install CTA Button", start)
        row = detail_src[start:end]
        label = "Text('文字编码')"
        value = "Button(this.shortEncodingLabel(this.gameSettings.encoding))"
        self.assertIn(label, row)
        self.assertIn(value, row)
        self.assertLess(row.index(label), row.index(value))
        self.assertNotIn("Text(this.shortEncodingLabel(this.gameSettings.encoding))", row)
class OhosCiReleaseWebsiteTests(unittest.TestCase):
    def test_release_assets_and_notes_include_ohos_hap(self) -> None:
        ra = _load_module("release_assets", RELEASE_ASSETS_SCRIPT)
        rn = _load_module("release_notes", RELEASE_NOTES_SCRIPT)

        ohos_entry = next((p for p in ra.PLATFORMS if p[0] == "AliceHub-ohos-unsigned"), None)
        self.assertIsNotNone(ohos_entry, "AliceHub-ohos-unsigned missing from release_assets.PLATFORMS")
        self.assertEqual(ohos_entry[2], "AliceHub-{tag}-ohos-unsigned.hap")

        note_suffixes = [s for s, _ in rn.ATTACHMENTS]
        self.assertIn("-ohos-unsigned.hap", note_suffixes)

        # End-to-end staging + release notes + verify_site.py dry run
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
                (d / fname).write_bytes(b"alicehub-ci-test-payload")

            staged = ra.stage(artifacts, tag, out)
            staged_names = sorted(p.name for p in staged)
            self.assertIn(f"AliceHub-{tag}-ohos-unsigned.hap", staged_names)
            self.assertIn("SHA256SUMS.txt", staged_names)

            notes_md = rn.build(tag, staged_names, ["- 新增 HarmonyOS NEXT 原生移植"])
            self.assertIn(f"`AliceHub-{tag}-ohos-unsigned.hap`", notes_md)

            # Verify docs/site.js matches every staged release asset including HarmonyOS
            rel_json = tmp_path / "release.json"
            rel_json.write_text(
                json.dumps(
                    {
                        "tag_name": tag,
                        "assets": [{"name": name} for name in staged_names],
                    }
                ),
                encoding="utf-8",
            )
            proc = subprocess.run(
                [sys.executable, str(VERIFY_SITE_SCRIPT), "--tag", tag, "--release-json", str(rel_json)],
                cwd=str(REPO_ROOT),
                capture_output=True,
                text=True,
            )
            self.assertEqual(
                proc.returncode,
                0,
                f"verify_site.py failed:\nstdout:\n{proc.stdout}\nstderr:\n{proc.stderr}",
            )
            self.assertIn("harmonyos", proc.stdout)
            self.assertIn(f"alicehub-{tag}-ohos-unsigned.hap", proc.stdout)

    def test_docs_and_workflow_and_readme_wired(self) -> None:
        site_js = SITE_JS.read_text(encoding="utf-8")
        index_html = INDEX_HTML.read_text(encoding="utf-8")
        build_yml = BUILD_YML.read_text(encoding="utf-8")
        readme = OHOS_README.read_text(encoding="utf-8")

        self.assertIn("-ohos-unsigned.hap", site_js)
        self.assertIn("dl-card-harmonyos", index_html)
        self.assertIn("dl-size-harmonyos", index_html)

        self.assertIn("\n  harmonyos:\n", build_yml)
        self.assertIn("commandline-tools-linux-x64-6.0.1.251.zip", build_yml)
        self.assertIn("scripts/generate_ohos_catalog.py --sync", build_yml)
        self.assertIn("./ohos/build-native.sh", build_yml)
        self.assertIn("hvigorw assembleHap --mode module -p product=default -p buildMode=release --no-daemon", build_yml)
        self.assertIn("AliceHub-ohos-unsigned", build_yml)
        self.assertRegex(build_yml, r"needs:\s*\[[^\]]*\bharmonyos\b[^\]]*\]")

        self.assertIn("hdc install", readme)
        self.assertIn("DevEco Studio", readme)

    def test_napi_stop_game_dispatches_engine_direct_quit_before_sdl_quit(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn('resolve_sym<void_fn>(handle, "modifier_api_quit_game")', napi_src)
        m_stop = re.search(r"napi_value NapiStopGame\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m_stop)
        body = m_stop.group(1)
        pos_s4 = body.index("quit_game_fn()")
        pos_s35 = body.index('"sys35_quit_game"')
        pos_s3 = body.index('"sys3_quit_game"')
        pos_stop = body.index("ohos_platform_request_stop()")
        pos_sdl = body.index("push_sdl_quit_event()")
        self.assertLess(pos_s4, pos_stop)
        self.assertLess(pos_s35, pos_stop)
        self.assertLess(pos_s3, pos_stop)
        self.assertLess(pos_stop, pos_sdl)

    def test_resolve_system4_target_ini_priority_and_no_aliceini_typo(self) -> None:
        storage_src = (ETS_DIR / "services/GameStorageService.ets").read_text(encoding="utf-8")
        self.assertNotIn("aliceini.ini", storage_src)

        m_detect = re.search(r"public detectEngineInDir\b(.*?)^  \}", storage_src, re.S | re.M)
        self.assertIsNotNone(m_detect)
        detect_body = m_detect.group(1)
        for ini_name in ("system40.ini", "alicestart.ini", "alicestart2.ini", "alicestart.chs"):
            self.assertIn(ini_name, detect_body)

        m_resolve = re.search(r"private resolveSystem4Target\b(.*?)^  \}", storage_src, re.S | re.M)
        self.assertIsNotNone(m_resolve)
        resolve_body = m_resolve.group(1)
        p_chs = resolve_body.index("'alicestart.chs'")
        p_ini2 = resolve_body.index("'alicestart2.ini'")
        p_ini = resolve_body.index("'alicestart.ini'")
        p_s40 = resolve_body.index("'system40.ini'")
        self.assertLess(p_chs, p_ini2)
        self.assertLess(p_ini2, p_ini)
        self.assertLess(p_ini, p_s40)
        self.assertIn("toLowerCase()", resolve_body)

    def test_engine_session_refcounting_and_drain_prevents_dlclose_uaf(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn("struct EngineSession", napi_src)
        self.assertIn("std::atomic<bool> active", napi_src)
        self.assertIn("std::shared_mutex call_mutex", napi_src)
        self.assertIn("~EngineSession()", napi_src)
        self.assertIn("std::shared_ptr<EngineSession> g_engine_session", napi_src)
        self.assertIn("acquire_active_session", napi_src)
        self.assertIn("std::unique_lock<std::shared_mutex> drain_lock(eng_session->call_mutex)", napi_src)
        self.assertIn("std::shared_lock<std::shared_mutex>", napi_src)

    def test_virtual_button_xsystem35_sys35key_mapping(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        m_vbtn = re.search(r"napi_value NapiSetVirtualButton\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m_vbtn)
        body = m_vbtn.group(1)
        self.assertIn("EngineKind::XSystem35", body)
        self.assertIn("SYS35KEY_RET", body)
        self.assertIn("SYS35KEY_SPC", body)
        self.assertIn("SYS35KEY_ESC", body)
        self.assertIn("case 0: joy_code = 4;", body)
        self.assertIn("case 1: joy_code = 5;", body)
        self.assertIn("case 2: joy_code = 6;", body)
        self.assertIn("case 6: joy_code = 6;", body)

    def test_async_screenshot_quicksave_and_cancel_archive_exports(self) -> None:
        dts_src = NAPI_DTS.read_text(encoding="utf-8")
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        for sym in ("saveScreenshotAsync", "quickSaveSlotAsync", "quickLoadSlotAsync", "cancelArchiveExtraction"):
            self.assertRegex(dts_src, rf"export (?:const|function)\s+{sym}\b")
            self.assertIn(f'"{sym}"', napi_src)

        overlay_src = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        self.assertIn("alicehub.saveScreenshotAsync(", overlay_src)
        self.assertNotIn("alicehub.saveScreenshot(", overlay_src)

        qs_src = (OVERLAY_DIR / "QuickSavePanel.ets").read_text(encoding="utf-8")
        self.assertIn("alicehub.quickSaveSlotAsync(", qs_src)
        self.assertIn("alicehub.quickLoadSlotAsync(", qs_src)
        self.assertNotIn("alicehub.quickSaveSlot(", qs_src)
        self.assertNotIn("alicehub.quickLoadSlot(", qs_src)

    def test_surface_lifecycle_and_relaunch_guards(self) -> None:
        patch_src = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        self.assertIn("SDL_OpenHarmonyVideoSurfaceDestroyedMatched", patch_src)
        self.assertIn("const bool matched_active = SDL_OpenHarmonyVideoSurfaceDestroyedMatched", patch_src)
        self.assertIn("SDL_OpenHarmonyHasValidSurface()", patch_src)

        plat_src = (OHOS_DIR / "cpp/ohos_engine_platform.c").read_text(encoding="utf-8")
        self.assertIn("g_set_surface_cbs", plat_src)
        self.assertIn("already_registered && already_ready", plat_src)

        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn("g_exit_wait_cv", napi_src)

        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("launchWhenPreviousSessionStopped", game_page_src)
        self.assertIn("waitExitBeforeNavigateBack", game_page_src)

    def test_upscaler_no_ui_thread_setenv_and_live_modifier_game_id_and_cached_sdl2(self) -> None:
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        m_up = re.search(r"napi_value NapiSetUpscaler\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m_up)
        up_code = re.sub(r"/\*.*?\*/", "", m_up.group(1), flags=re.S)
        up_code = re.sub(r"//.*", "", up_code)
        self.assertNotIn("setenv(", up_code, "NapiSetUpscaler must not call setenv() on UI thread")

        self.assertRegex(
            napi_src,
            r'modifier_current_game\s*=\s*resolve_sym<\w+>\(handle,\s*"xsystem35_modifier_current_game"\)',
        )
        m_locks = re.search(r"napi_value NapiGetModifierLocksJson\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m_locks)
        self.assertIn("kind == EngineKind::XSystem35", m_locks.group(1))
        self.assertEqual(m_locks.group(1).count("session->modifier_current_game()"), 2)

        self.assertIn("ensure_sdl2_symbols", napi_src)
        napi_code = re.sub(r"/\*.*?\*/", "", napi_src, flags=re.S)
        napi_code = re.sub(r"//.*", "", napi_code)
        for unsafe_fn in ("SDL_GetKeyboardFocus", "SDL_GetMouseFocus", "SDL_GetMouseState", "SDL_GetWindowID"):
            self.assertNotIn(unsafe_fn, napi_code, f"Thread-unsafe SDL2 query {unsafe_fn} must not be called")

    def test_archive_ohos_hash_table_eisdir_and_atomic_cancel(self) -> None:
        arc_src = (OHOS_DIR / "cpp/archive_ohos.c").read_text(encoding="utf-8")
        self.assertIn("__atomic_load_n", arc_src)
        self.assertIn("format_may_have_hardlinks", arc_src)
        self.assertIn("extracted_path_table", arc_src)
        self.assertIn("remove_existing_for_file", arc_src)
        self.assertIn("EISDIR", arc_src)

    def test_async_io_download_concurrency_and_resource_leak_guards(self) -> None:
        storage_src = (ETS_DIR / "services/GameStorageService.ets").read_text(encoding="utf-8")
        m_scan = re.search(r"public scanInstalledGames\b(.*?)^  \}", storage_src, re.S | re.M)
        self.assertIsNotNone(m_scan)
        self.assertNotIn("calculateDirSizeSync", m_scan.group(1))
        self.assertIn("getGameSizeBytesAsync", storage_src)
        self.assertIn("deleteInstalledGameAsync", storage_src)

        file_util_src = (ETS_DIR / "services/FileUtil.ets").read_text(encoding="utf-8")
        for fn in (
            "export async function copyFileStreamAsync",
            "export async function copyFileToUriAsync",
            "export async function computeFileSha256Async",
            "export async function copyDirectoryRecursiveAsync",
            "export async function removeRecursiveAsync",
            "export async function calculateDirSizeAsync",
        ):
            self.assertIn(fn, file_util_src)

        installer_src = (ETS_DIR / "services/OnlineInstallerService.ets").read_text(encoding="utf-8")
        self.assertIn("downloadConcurrency", installer_src)
        self.assertIn("computeFileSha256Async", installer_src)
        self.assertIn("cancelArchiveExtraction()", installer_src)
        self.assertNotIn("computeFileSha256Sync", installer_src)

    def test_virtual_gamepad_release_multitouch_and_abxy_swap_no_teleport(self) -> None:
        vpad_src = (OVERLAY_DIR / "VirtualGamepadOverlay.ets").read_text(encoding="utf-8")
        self.assertIn("activeDpadTouchId", vpad_src)
        self.assertIn("changedTouches", vpad_src)
        self.assertIn("hasCustomLayout", vpad_src)
        m_rel = re.search(r"private releaseAll\b(.*?)^  \}", vpad_src, re.S | re.M)
        self.assertIsNotNone(m_rel)
        for token in ("SDL_SCANCODE_ESCAPE", "SDL_SCANCODE_A", "SDL_SCANCODE_SPACE", "SDL_SCANCODE_LCTRL", "SDL_BUTTON_LEFT", "SDL_BUTTON_RIGHT"):
            self.assertIn(token, m_rel.group(1))

        overlay_src = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        m_ctrl = re.search(r"private applyCtrlSkip\b(.*?)^  \}", overlay_src, re.S | re.M)
        self.assertIsNotNone(m_ctrl)
        self.assertIn("sendKeyEvent(SDL_SCANCODE_LCTRL, enabled)", m_ctrl.group(1))

        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("this.showModifier = saved.modifierOverlayEnabled", game_page_src)
        self.assertIn("hasCustomGamepadLayout", game_page_src)

        gp_sheet_src = (ETS_DIR / "components/GamepadSettingsSheet.ets").read_text(encoding="utf-8")
        self.assertIn("@Watch('onPadAbxySwapPropChange') padAbxySwap", gp_sheet_src)
        self.assertIn("hasCustomLayout", gp_sheet_src)

    def test_unified_slider_bounds_and_perf_memoization_foreach_keys(self) -> None:
        up_sheet_src = (ETS_DIR / "components/UpscalingSheet.ets").read_text(encoding="utf-8")
        self.assertIn("Math.min(200,", up_sheet_src)
        self.assertIn("max: 200", up_sheet_src)
        self.assertNotIn("Math.min(100, this.upscaler.strength)", up_sheet_src)

        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        self.assertIn("Math.min(200, this.gameSettings.upscaler.strength)", detail_src)
        self.assertIn("max: 500", detail_src)
        self.assertNotIn("Slider({ value: this.gameSettings.audioMixer.master, min: 0, max: 100", detail_src)
        self.assertIn("Slider({ value: this.gameSettings.audioMixer.master, min: 0, max: 200", detail_src)

        theme_src = (ETS_DIR / "model/Theme.ets").read_text(encoding="utf-8")
        for cache_name in ("paletteMemoCache", "accentOnSurfaceCache", "accentChipColorsCache", "contrastOnColorCache"):
            self.assertIn(cache_name, theme_src)

        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        self.assertNotIn("listItemKey", index_src)
        self.assertNotIn("listRevision", index_src)
        self.assertIn("LazyForEach(this.dataSource", index_src)
        self.assertIn("(item: GameListItem) => this.buildItemKey(item)", index_src)

        qs_src = (OVERLAY_DIR / "QuickSavePanel.ets").read_text(encoding="utf-8")
        self.assertIn("(item: QuickSaveSlotItem) => item.slot.toString()", qs_src)
        self.assertNotIn("${this.listRevision}", qs_src)

        mod_src = (OVERLAY_DIR / "ModifierPanel.ets").read_text(encoding="utf-8")
        self.assertIn("(field: NumericFieldSpec) => field.actionKey", mod_src)
        self.assertIn("(item: ModifierLockItem) => item.bit.toString()", mod_src)
        self.assertNotIn("${this.numericFormRevision}", mod_src)
        self.assertNotIn("${item.enabled ? 1 : 0}", mod_src)
        self.assertEqual(mod_src.count("JSON.parse(rawStateText)"), 1)
        self.assertEqual(mod_src.count("JSON.parse(rawLocksText)"), 1)

        catalog_src = (ETS_DIR / "services/CatalogService.ets").read_text(encoding="utf-8")
        self.assertIn("public releaseIconCache()", catalog_src)
        self.assertIn("pm.release()", catalog_src)
        ability_src = (ETS_DIR / "entryability/EntryAbility.ets").read_text(encoding="utf-8")
        self.assertIn("CatalogService.getInstance().releaseIconCache()", ability_src)

    def test_launch_crash_regressions_guarded(self) -> None:
        # 1. Never promote libSDL3.so or libSDL2.so into global symbol scope (prevents 431-symbol ABI collision)
        plat_src = (OHOS_DIR / "cpp/ohos_engine_platform.c").read_text(encoding="utf-8")
        plat_code = re.sub(r"/\*.*?\*/", "", plat_src, flags=re.S)
        plat_code = re.sub(r"//.*", "", plat_code)
        self.assertNotIn("RTLD_GLOBAL", plat_code)
        self.assertIn("RTLD_LOCAL", plat_code)

        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        napi_code = re.sub(r"/\*.*?\*/", "", napi_src, flags=re.S)
        napi_code = re.sub(r"//.*", "", napi_code)
        self.assertNotIn("RTLD_GLOBAL", napi_code)
        self.assertIn("napi_open_handle_scope", napi_code)
        self.assertIn("napi_get_and_clear_last_exception", napi_code)

        # Surface callbacks must also be registered synchronously inside schedule_launch_async_work
        m_sched = re.search(r"bool schedule_launch_async_work\b(.*?)^\}", napi_code, re.S | re.M)
        self.assertIsNotNone(m_sched)
        self.assertIn("ohos_platform_ensure_surface_callbacks()", m_sched.group(1))

        # 2. SDL3 OHOS patch must never fall back to libmain.so exit(1) when takeOverAbility == false,
        #    must clear pending JS exceptions and use handle scopes in TSFN callbacks, and must not
        #    call getenv() on the ArkTS UI thread inside CallJSChangeScreenSaver.
        patch_src = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        self.assertIn("else if (sdl_take_over_ability)", patch_src)
        self.assertIn("ClearPendingNapiException", patch_src)
        self.assertIn("napi_open_handle_scope", patch_src)
        self.assertIn("setWindowSystemBarEnable", patch_src)
        self.assertIn("AUDIOSTREAM_LATENCY_MODE_NORMAL", patch_src)
        self.assertIn("ohos_clipboard_mutex", patch_src)
        self.assertIn("if (sample_frames <= 0)", patch_src)
        self.assertIn("if (!native_resource_mgr)", patch_src)
        for token in (
            "SDL_OpenHarmonyTakesOverAbility",
            "SDL_MainThreadID = 0;",
            "min_ohos_stacksize = 1024 * 1024",
            "OH_NativeWindow_NativeObjectReference",
            "OH_NativeWindow_NativeObjectUnreference",
            "SDL_OpenHarmonyConsumePendingResizeLocked",
            "SDL_OpenHarmonyQueueSystemTheme",
            "SDL_FULLSCREEN_SUCCEEDED",
            "fallback_builder",
            "OH_AudioRenderer_Start",
            "native_window",
        ):
            self.assertIn(token, patch_src, f"patch-sdl3-ohos.cmake missing crash guard: {token}")

        # 3. ArkTS launch safety: no top-level $r() in InGameOverlay.ets; pass SdlPointerBridge object (not bare function/namespace) & sync main window
        overlay_src = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        struct_pos = overlay_src.index("export struct InGameOverlay")
        self.assertNotIn("$r(", overlay_src[:struct_pos])

        ability_src = (ETS_DIR / "entryability/EntryAbility.ets").read_text(encoding="utf-8")
        self.assertIn("class SdlPointerBridge", ability_src)
        self.assertIn("new SdlPointerBridge()", ability_src)
        self.assertIn("getMainWindowSync()", ability_src)

        # 4. Engines & build scripts: SDL_SetMainReady(), PE_Reset() null guard, 1 MiB / 512 KiB worker stacks,
        #    parts_cg_async_shutdown(), off-main-thread pthread_exit, OHOS_COMPATIBLE_SDK_VERSION=16.
        text_c = (REPO_ROOT / "xsystem4/src/text.c").read_text(encoding="utf-8")
        self.assertIn('#define DEFAULT_FONT_MINCHO "fonts/mincho.ttf"', text_c)
        self.assertIn("ohos_bundled_fallbacks", text_c)

        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        video_c_lf = video_c.replace("\r\n", "\n")
        self.assertIn("#ifndef ALICEHUB_OHOS\n\tif (config.joypad)", video_c_lf)
        self.assertIn("#elif defined(ALICEHUB_OHOS)\n\twindow_flags |= SDL_WINDOW_FULLSCREEN_DESKTOP", video_c_lf)
        self.assertIn("#ifdef ALICEHUB_OHOS\n\tSDL_SetMainReady();", video_c_lf)
        self.assertIn("defined(ALICEHUB_OHOS) || defined(ALICEHUB_IOS)", video_c_lf)
        self.assertGreaterEqual(video_c_lf.count("parts_cg_async_shutdown();"), 2)

        parts_c = (REPO_ROOT / "xsystem4/src/parts/parts.c").read_text(encoding="utf-8")
        self.assertIn("if (!parts_engine_initialized || !parts_table)", parts_c)
        self.assertIn("if (!parts_table)", parts_c)
        self.assertIn("1024 * 1024", parts_c)
        self.assertIn("parts_cg_async_shutdown();", parts_c)

        upscaler_c = (REPO_ROOT / "cmake/sdl_upscaler.c").read_text(encoding="utf-8")
        self.assertIn("512 * 1024", upscaler_c)

        sys4_c = (REPO_ROOT / "xsystem4/src/system4.c").read_text(encoding="utf-8")
        self.assertIn("!defined(ALICEHUB_OHOS)\n#define HAVE_POSIX_CRASH_HANDLER", sys4_c)
        self.assertIn("ohos_last_error_mutex", sys4_c)
        self.assertIn("pthread_exit(NULL);", sys4_c)

        input_c = (REPO_ROOT / "xsystem4/src/input.c").read_text(encoding="utf-8")
        self.assertIn("SDL_PumpEvents();", input_c)

        sys35_c = (REPO_ROOT / "xsystem35/src/xsystem35.c").read_text(encoding="utf-8")
        self.assertIn("#if defined(HAVE_SIGACTION) && !defined(ALICEHUB_OHOS)", sys35_c)
        self.assertIn("SDL_SetMainReady();", sys35_c)
        self.assertIn("pthread_exit(NULL);", sys35_c)
        self.assertIn("xsystem35_has_last_error()", sys35_c)

        sys35_sys_c = (REPO_ROOT / "xsystem35/src/system.c").read_text(encoding="utf-8")
        self.assertIn("ohos_sys35_error_mutex", sys35_sys_c)
        self.assertIn("#include <stdbool.h>", sys35_sys_c)

        sys35_ev_c = (REPO_ROOT / "xsystem35/src/event.c").read_text(encoding="utf-8")
        self.assertIn("HarmonyOS NEXT SDL3 is built with -DSDL_JOYSTICK=OFF", sys35_ev_c)

        sys35_gfx_c = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        self.assertIn("SDL_SetMainReady();", sys35_gfx_c)
        self.assertIn("SDL_CreateWindow failed", sys35_gfx_c)
        self.assertIn("SDL_CreateRenderer failed", sys35_gfx_c)

        sys3_plat = (REPO_ROOT / "cmake/system3/platform.cpp").read_text(encoding="utf-8")
        self.assertIn("alicehub_sys3_remove_idle_event_watch", sys3_plat)
        self.assertIn("SDL_SetMainReady();", sys3_plat)
        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertGreaterEqual(sys3_cmake.count("alicehub_sys3_remove_idle_event_watch()"), 2)
        self.assertIn("g_sys3_ohos_engine_thread", sys3_cmake)
        self.assertIn("pthread_exit(nullptr);", sys3_cmake)
        self.assertIn("SDL_SetMainReady();", sys3_cmake)

        build_native = (OHOS_DIR / "build-native.sh").read_text(encoding="utf-8")
        ohos_cmake = (OHOS_DIR / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn("OHOS_COMPATIBLE_SDK_VERSION", build_native)
        self.assertIn("OHOS_COMPATIBLE_SDK_VERSION", ohos_cmake)

    def test_egl_window_surface_creation_guards(self) -> None:
        patch_src = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        for token in (
            "egl_surfacetype = EGL_WINDOW_BIT",
            "EGL_COLOR_BUFFER_TYPE",
            "EGL_RGB_BUFFER",
            "rgba_config_idx",
            "GET_FORMAT",
            "GET_BUFFER_GEOMETRY",
            "SET_BUFFER_GEOMETRY",
            "framebuffer_srgb_capable > 0",
            "first_err = _this->egl_data->eglGetError();",
            "fb_rgba_primary",
            "fb_rgba_es2",
            "fb_any_es2",
            "SDL_EGL_GetErrorName(first_err)",
            "retry_locked",
        ):
            self.assertIn(token, patch_src, f"patch-sdl3-ohos.cmake missing EGL surface guard: {token}")

        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8")
        self.assertIn('SDL_SetHint("SDL_OPENGL_FORCE_SRGB_FRAMEBUFFER", "skip");', video_c)
        self.assertIn("SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);", video_c)

        sys35_gfx_c = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        self.assertIn('SDL_SetHint("SDL_OPENGL_FORCE_SRGB_FRAMEBUFFER", "skip");', sys35_gfx_c)

        sys3_plat = (REPO_ROOT / "cmake/system3/platform.cpp").read_text(encoding="utf-8")
        self.assertIn('SDL_SetHint("SDL_OPENGL_FORCE_SRGB_FRAMEBUFFER", "skip");', sys3_plat)

    def test_bottom_whitespace_and_android_ui_parity(self) -> None:
        # 1. Bottom whitespace elimination: no clipping bottom: 92 on List, use contentEndOffset + expandSafeArea + window bg
        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        self.assertNotIn("bottom: 92", index_src)
        self.assertIn(".contentEndOffset(88)", index_src)
        self.assertIn("SafeAreaEdge.BOTTOM", index_src)
        self.assertIn("buildSortMenu", index_src)
        self.assertIn("enginesExpanded", index_src)
        self.assertIn("搜索游戏名称或目录", index_src)
        self.assertIn("导入其他游戏", index_src)
        self.assertIn("从压缩包或镜像安装", index_src)

        ability_src = (ETS_DIR / "entryability/EntryAbility.ets").read_text(encoding="utf-8")
        settings_svc_src = (ETS_DIR / "services/SettingsService.ets").read_text(encoding="utf-8")
        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("setWindowBackgroundColor(", ability_src)
        self.assertIn("setWindowBackgroundColor(", settings_svc_src)
        self.assertIn("public refreshWindowSystemBars(", settings_svc_src)
        self.assertIn("refreshWindowSystemBars()", game_page_src)

        # 2. All vertical Scroll() views align top and expand bottom safe area
        for rel in (
            "pages/GameDetailPage.ets",
            "pages/SettingsPage.ets",
            "components/ModManagerSheet.ets",
            "components/SaveManagerSheet.ets",
            "components/UpscalingSheet.ets",
            "components/FontSettingsSheet.ets",
            "components/AiTranslateSheet.ets",
            "components/GamepadSettingsSheet.ets",
        ):
            src = (ETS_DIR / rel).read_text(encoding="utf-8")
            self.assertIn(".align(Alignment.Top)", src, f"{rel} missing .align(Alignment.Top)")
            self.assertIn("SafeAreaEdge.BOTTOM", src, f"{rel} missing SafeAreaEdge.BOTTOM")

        # 3. Android copy & UI parity checks across Types, CatalogService, GameDetailPage, SettingsPage
        types_src = (ETS_DIR / "model/Types.ets").read_text(encoding="utf-8")
        self.assertIn("export type CatalogSort = 'default' | 'name' | 'rating' | 'releaseDate'", types_src)
        self.assertIn("第七条", types_src)
        self.assertIn("engineDisplayLabel", types_src)

        catalog_src = (ETS_DIR / "services/CatalogService.ets").read_text(encoding="utf-8")
        self.assertIn("buildSectionedDisplayList", catalog_src)
        self.assertIn("我的收藏", catalog_src)
        self.assertIn("全部游戏", catalog_src)

        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        self.assertIn("'安装游戏本体'", detail_src)
        self.assertIn("rowTitle: '无码补丁'", detail_src)
        self.assertNotIn("反和谐补丁", detail_src)
        self.assertIn("buildDeleteMenu", detail_src)
        self.assertIn("已添加到我的收藏", detail_src)

        mod_svc_src = (ETS_DIR / "services/ModAndPatchService.ets").read_text(encoding="utf-8")
        self.assertNotIn("反和谐补丁", mod_svc_src)

        settings_src = (ETS_DIR / "pages/SettingsPage.ets").read_text(encoding="utf-8")
        self.assertIn("rowTitle: '检查更新'", settings_src)
        self.assertIn("rowTitle: '立即检查更新'", settings_src)
        self.assertIn("iconRes: $r('app.media.ic_download'),\n                rowTitle: '检查更新'", settings_src)
        self.assertIn("iconRes: $r('app.media.ic_refresh'),\n                rowTitle: '立即检查更新'", settings_src)
        self.assertIn("'下载与储存'", settings_src)
        self.assertIn("'开源许可证'", settings_src)
        self.assertIn("System 1-3", settings_src)

    def test_exit_crash_and_safe_area_regressions_guarded(self) -> None:
        # 1. NAPI bridge: never dlclose engine .so on OHOS musl (prevents TLS destructor SIGSEGV),
        #    idempotent NapiStopGame per session, and stop-gated SDL2 event pushes.
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        napi_code = re.sub(r"/\*.*?\*/", "", napi_src, flags=re.S)
        napi_code = re.sub(r"//.*", "", napi_code)
        self.assertNotIn("dlclose(", napi_code, "alicehub_ohos_napi.cpp must not dlclose resident engine handles")
        self.assertIn("open_or_get_engine_library", napi_code)
        self.assertIn("RTLD_NODELETE", napi_code)
        self.assertIn("g_quit_dispatched_gen", napi_code)

        for fn_name in (
            "push_sdl2_lifecycle_event",
            "push_sdl2_key_event",
            "push_sdl2_mouse_button_event",
            "NapiNotifyBackground",
        ):
            m = re.search(rf"\b{fn_name}\b(.*?)^\}}", napi_code, re.S | re.M)
            self.assertIsNotNone(m, f"Missing {fn_name} in alicehub_ohos_napi.cpp")
            self.assertIn(
                "g_stop_requested.load(",
                m.group(1),
                f"{fn_name} must bail out once stopGame() has been requested",
            )

        # 2. SDL3 OHOS patch: teardown barriers, guarded UIAbility hooks, fixed screensaver polarity,
        #    and OHAudio UnblockWaitDevice.
        patch_src = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        for token in (
            "OPENHARMONY_VideoPreQuit",
            "device->VideoPreQuit = OPENHARMONY_VideoPreQuit;",
            "OHAUDIO_UnblockWaitDevice",
            "impl->UnblockWaitDevice = OHAUDIO_UnblockWaitDevice;",
            "return SDL_OpenHarmonyChangeScreenSaver(_this->suspend_screensaver);",
            "if (sdl_take_over_ability && GetNapiInt(env, argv[0], 0) == 2",
        ):
            self.assertIn(token, patch_src, f"patch-sdl3-ohos.cmake missing exit-safety patch: {token}")

        # 3. Engines: worker teardown under sys_exit_handler, hacks reset, GL context guard in
        #    gfx_delete_texture, SDL_DestroyWindow before SDL_Quit in xsystem35, POD TLS in system3.
        sys4_c = (REPO_ROOT / "xsystem4/src/system4.c").read_text(encoding="utf-8")
        self.assertIn("jmp_buf teardown_target;", sys4_c)
        self.assertIn("mixer_fini();\n\t\tparts_cg_async_shutdown();", sys4_c)

        hacks_c = (REPO_ROOT / "xsystem4/src/hacks.c").read_text(encoding="utf-8")
        m_hacks = re.search(r"void apply_game_specific_hacks\b(.*?)^\}", hacks_c, re.S | re.M)
        self.assertIsNotNone(m_hacks)
        self.assertIn("game_has_mixed_gbk_sjis_text = false;", m_hacks.group(1))

        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        m_del_tex = re.search(r"void gfx_delete_texture\b(.*?)^\}", video_c, re.S | re.M)
        self.assertIsNotNone(m_del_tex)
        self.assertIn("SDL_GL_GetCurrentContext() == sdl.gl.context", m_del_tex.group(1))

        sys35_gfx_c = (REPO_ROOT / "xsystem35/src/gfx_video.c").read_text(encoding="utf-8")
        m_rem = re.search(r"void gfx_Remove\b(.*?)^\}", sys35_gfx_c, re.S | re.M)
        self.assertIsNotNone(m_rem)
        self.assertIn("SDL_DestroyWindow(gfx_window);", m_rem.group(1))
        self.assertLess(
            m_rem.group(1).index("SDL_DestroyWindow(gfx_window);"),
            m_rem.group(1).index("SDL_Quit();"),
        )

        sys3_plat = (REPO_ROOT / "cmake/system3/platform.cpp").read_text(encoding="utf-8")
        self.assertIn("static thread_local char tls_copy[1024];", sys3_plat)
        self.assertNotIn("static thread_local std::string tls_copy;", sys3_plat)

        # 4. ArkTS lifecycle, window restoration, and transient status-bar safe-area padding.
        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        for token in (
            "attempt >= 100",
            "windowStateRestored",
            "AUTO_ROTATION_UNSPECIFIED",
            "avoidAreaChange",
            "getWindowAvoidArea",
            "AvoidAreaType.TYPE_SYSTEM",
            "AvoidAreaType.TYPE_CUTOUT",
            "AvoidAreaType.TYPE_NAVIGATION_INDICATOR",
            "正在退出游戏...",
            "safeTopVp: this.safeTopVp",
            "exiting: this.isExiting",
        ):
            self.assertIn(token, game_page_src, f"GamePage.ets missing exit/safe-area token: {token}")

        m_exited = re.search(r"private handleGameExited\b(.*?)^  \}", game_page_src, re.S | re.M)
        self.assertIsNotNone(m_exited)
        self.assertLess(
            m_exited.group(1).index("if (this.pageDisappeared)"),
            m_exited.group(1).index("this.persistRuntimeSettings()"),
        )

        overlay_src = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        for token in (
            "safeTopVp: number = 0",
            "safeRightVp: number = 0",
            "safeBottomVp: number = 0",
            "safeLeftVp: number = 0",
            "Math.max(14, this.safeTopVp + 8)",
            "Math.max(16, this.safeRightVp + 12)",
            "Math.max(14, this.safeBottomVp + 10)",
        ):
            self.assertIn(token, overlay_src, f"InGameOverlay.ets missing safe-area token: {token}")

        vpad_src = (OVERLAY_DIR / "VirtualGamepadOverlay.ets").read_text(encoding="utf-8")
        self.assertIn("@Prop exiting: boolean = false;", vpad_src)
        self.assertIn("if (this.exiting) {", vpad_src)

        ability_src = (ETS_DIR / "entryability/EntryAbility.ets").read_text(encoding="utf-8")
        self.assertIn("try {\n      win.setWindowSystemBarProperties(props)", ability_src)
        settings_svc_src = (ETS_DIR / "services/SettingsService.ets").read_text(encoding="utf-8")
        self.assertIn("try {\n      win.setWindowSystemBarProperties(props)", settings_svc_src)

    def test_global_review_teardown_egl_resize_and_arkts_regressions(self) -> None:
        patch_src = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        napi_code = re.sub(r"/\*.*?\*/", "", napi_src, flags=re.S)
        napi_code = re.sub(r"//.*", "", napi_code)

        # Bug 1: SDL_OpenHarmonyIsVideoActive export + IME/Locale teardown guards + NAPI video-active gating
        for token in (
            "static bool ohos_video_active = false;",
            "SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsVideoActive(void)",
            "__atomic_store_n(&ohos_video_active, true, __ATOMIC_RELEASE);",
            "__atomic_store_n(&ohos_video_active, false, __ATOMIC_RELEASE);",
            "SDL_OpenHarmonyIsVideoActive;",
            '#include "../../video/openharmony/SDL_openharmonywindow.h"',
            "SDL_JS_IME_Controller_OnInsertText",
            "SDL_JS_IME_Controller_OnDeleteLeft",
            "if (SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window)",
        ):
            self.assertIn(token, patch_src, f"patch-sdl3-ohos.cmake missing Bug 1 token: {token}")

        self.assertIn('"SDL_OpenHarmonyIsVideoActive"', napi_code)
        self.assertIn("RTLD_DEFAULT", napi_code)
        for fn_name in (
            "push_sdl_quit_event",
            "push_sdl2_lifecycle_event",
            "push_sdl2_key_event",
            "push_sdl2_mouse_button_event",
        ):
            m = re.search(rf"\b{fn_name}\b(.*?)^\}}", napi_code, re.S | re.M)
            self.assertIsNotNone(m, f"Missing {fn_name} in alicehub_ohos_napi.cpp")
            self.assertIn(
                "is_sdl3_video_active()",
                m.group(1),
                f"{fn_name} must check is_sdl3_video_active() before touching SDL events",
            )
        # NapiStopGame must preserve XSystem4's atomic quit request even before SDL video init
        # (input_request_force_quit() gates SDL_PushEvent() internally on gfx_is_sdl_video_active()).
        m_stop = re.search(r"\bNapiStopGame\b(.*?)^\}", napi_code, re.S | re.M)
        self.assertIsNotNone(m_stop)
        self.assertIn("quit_game_fn();", m_stop.group(1))
        self.assertNotIn("if (is_sdl3_video_active()) {\n                        quit_game_fn();", m_stop.group(1))

        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        m_disappear = re.search(r"aboutToDisappear\(\): void \{(.*?)^  \}", game_page_src, re.S | re.M)
        self.assertIsNotNone(m_disappear)
        self.assertLess(
            m_disappear.group(1).index("alicehub.stopGame()"),
            m_disappear.group(1).index("this.clearCtrlSkipOnExit()"),
        )
        self.assertLess(
            m_disappear.group(1).index("alicehub.stopGame()"),
            m_disappear.group(1).index("alicehub.clearVirtualInputs()"),
        )
        m_req_exit = re.search(r"private requestExitGame\(\): void \{(.*?)^  \}", game_page_src, re.S | re.M)
        self.assertIsNotNone(m_req_exit)
        self.assertLess(
            m_req_exit.group(1).index("alicehub.stopGame()"),
            m_req_exit.group(1).index("this.clearCtrlSkipOnExit()"),
        )
        self.assertLess(
            m_req_exit.group(1).index("alicehub.stopGame()"),
            m_req_exit.group(1).index("alicehub.clearVirtualInputs()"),
        )
        m_clear_ctrl = re.search(r"private clearCtrlSkipOnExit\(\): void \{(.*?)^  \}", game_page_src, re.S | re.M)
        self.assertIsNotNone(m_clear_ctrl)
        self.assertNotIn("sendKeyEvent", m_clear_ctrl.group(1))

        # Bug 2: SDL3 TLS GL context sync on EGL detach / failed rebind + existing EGLConfig preservation
        for token in (
            "OPENHARMONY_GLES_UpdateCurrentGLState",
            "_this->current_glwin = window;",
            "_this->current_glctx = context;",
            "SDL_SetTLS(&_this->current_glwin_tls, window, NULL);",
            "SDL_SetTLS(&_this->current_glctx_tls, context, NULL);",
            "rebind_ok = SDL_EGL_MakeCurrent(_this, new_surface, (SDL_GLContext) prev_ctx);",
            "if (data->egl_surface != EGL_NO_SURFACE && rebind_ok)",
            "ohos_had_existing_config = (_this->egl_data && _this->egl_data->egl_config != NULL);",
            "if (!ohos_had_existing_config && !SDL_EGL_ChooseConfig(_this))",
            "compat_pass",
        ):
            self.assertIn(token, patch_src, f"patch-sdl3-ohos.cmake missing Bug 2 token: {token}")

        # Bug 3: Don't discard portrait-to-landscape pending resize in OPENHARMONY_CreateWindow
        self.assertIn("SDL_OpenHarmonyConsumePendingResizeLocked(&pw, &ph)", patch_src)
        self.assertIn("window->w = pw;\n            window->h = ph;", patch_src)

        # Bug 4: PixelMap Use-After-Release fixes (epoch-checked wrapper + synchronous retain-before-resolve)
        catalog_src = (ETS_DIR / "services/CatalogService.ets").read_text(encoding="utf-8")
        self.assertIn("public loadAndRetainIconPixelMap(", catalog_src)
        self.assertIn("private async decodeAndCacheIcon(", catalog_src)
        self.assertIn("this.pendingRetainWaiters.clear();", catalog_src)
        self.assertNotIn("const promise: Promise<image.PixelMap | null> = this.decodeIconFromRawfile(iconFile);", catalog_src)
        m_decode_cat = re.search(r"private async decodeAndCacheIcon\b(.*?)^  \}", catalog_src, re.S | re.M)
        self.assertIsNotNone(m_decode_cat)
        self.assertLess(
            m_decode_cat.group(1).index("this.retainIconPixelMap(pm)"),
            m_decode_cat.group(1).index("this.iconCache.set(iconFile, pm)"),
        )

        icon_view_src = (ETS_DIR / "components/GameIconView.ets").read_text(encoding="utf-8")
        self.assertIn("loadAndRetainIconPixelMap(", icon_view_src)
        self.assertIn("adoptRetainedPixelMap(", icon_view_src)
        self.assertIn("catalogSvc.releaseIconPixelMap(pm)", icon_view_src)

        icon_cache_src = (ETS_DIR / "services/IconCacheService.ets").read_text(encoding="utf-8")
        self.assertIn("public loadAndRetainThumbnail(", icon_cache_src)
        self.assertIn("this.pendingRetainWaiters.clear();", icon_cache_src)
        m_decode_thumb = re.search(r"private async decodeAndStoreThumbnail\b(.*?)^  \}", icon_cache_src, re.S | re.M)
        self.assertIsNotNone(m_decode_thumb)
        self.assertLess(
            m_decode_thumb.group(1).index("this.retainPixelMap(pm)"),
            m_decode_thumb.group(1).index("this.putLruEntry(key, pm, estimatedBytes)"),
        )

        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        self.assertIn("loadAndRetainThumbnail(", index_src)
        self.assertIn("adoptRetainedPixelMap(", index_src)
        self.assertIn("cacheSvc.releasePixelMap(pm)", index_src)

        # Bug 5: TYPE_CUTOUT bezel-to-cutout AvoidArea extents using windowRect
        m_avoid = re.search(r"private refreshAvoidAreasFromWindow\b(.*?)^  \}", game_page_src, re.S | re.M)
        self.assertIsNotNone(m_avoid)
        avoid_body = m_avoid.group(1)
        for token in (
            "win.getWindowProperties().windowRect",
            "topRect.top + topRect.height",
            "leftRect.left + leftRect.width",
            "winRect.width > 0",
            "winRect.width - rightRect.left",
            "winRect.height > 0",
            "winRect.height - bottomRect.top",
        ):
            self.assertIn(token, avoid_body, f"refreshAvoidAreasFromWindow missing cutout token: {token}")

        # Bug 6: ModifierPanel optimistic liveValues update + tracked delayed refresh timer
        mod_src = (OVERLAY_DIR / "ModifierPanel.ets").read_text(encoding="utf-8")
        m_apply = re.search(r"private applyNumericForm\b(.*?)^  \}", mod_src, re.S | re.M)
        self.assertIsNotNone(m_apply)
        self.assertLess(
            m_apply.group(1).index("this.liveValues.set("),
            m_apply.group(1).index("this.editedFields.clear()"),
        )
        m_run = re.search(r"private runAction\b(.*?)^  \}", mod_src, re.S | re.M)
        self.assertIsNotNone(m_run)
        self.assertIn("this.scheduleDelayedRefresh()", m_run.group(1))
        self.assertNotIn("this.refreshState()", m_run.group(1))
        m_mod_disappear = re.search(r"aboutToDisappear\(\): void \{(.*?)^  \}", mod_src, re.S | re.M)
        self.assertIsNotNone(m_mod_disappear)
        self.assertIn("actionRefreshTimerId", m_mod_disappear.group(1))
        self.assertIn("clearTimeout(this.actionRefreshTimerId)", m_mod_disappear.group(1))

        # Bug 7: VirtualGamepadOverlay.onTemporarilyHiddenChange exiting guard
        vpad_src = (OVERLAY_DIR / "VirtualGamepadOverlay.ets").read_text(encoding="utf-8")
        m_hidden = re.search(r"private onTemporarilyHiddenChange\b(.*?)^  \}", vpad_src, re.S | re.M)
        self.assertIsNotNone(m_hidden)
        self.assertIn("if (this.exiting)", m_hidden.group(1))
        self.assertLess(
            m_hidden.group(1).index("if (this.exiting)"),
            m_hidden.group(1).index("this.releaseAll(false)"),
        )

        # Bug 8: GameDetailPage CancelToken tracking, onBackPress busy guard & pageDisappeared guards
        mod_svc_src = (ETS_DIR / "services/ModAndPatchService.ets").read_text(encoding="utf-8")
        m_local_mod = re.search(r"public async installLocalModArchive\b(.*?)^  \}", mod_svc_src, re.S | re.M)
        self.assertIsNotNone(m_local_mod)
        self.assertIn("cancelToken?: CancelToken", m_local_mod.group(1))
        self.assertIn("cancelToken.onCancel(abortExtract)", m_local_mod.group(1))
        self.assertIn("copyFileStreamAsync(pickedUri, archivePath, undefined, cancelToken)", m_local_mod.group(1))
        # Live overlay publication must stay non-cancellable through metadata persistence.
        self.assertIn("applyOverlayWithBackup(stagingDir, installed.dirPath)", m_local_mod.group(1))
        self.assertNotIn("applyOverlayWithBackup(stagingDir, installed.dirPath, cancelToken)", mod_svc_src)

        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        m_back = re.search(r"onBackPress\(\): boolean \{(.*?)^  \}", detail_src, re.S | re.M)
        self.assertIsNotNone(m_back)
        self.assertIn("if (this.busy)", m_back.group(1))
        for fn_name in ("importLocalArchive", "importLocalFolder", "installLocalMod"):
            m_fn = re.search(rf"private {fn_name}\b(.*?)^  \}}", detail_src, re.S | re.M)
            self.assertIsNotNone(m_fn, f"Missing {fn_name} in GameDetailPage.ets")
            body = m_fn.group(1)
            self.assertIn("new CancelToken()", body, f"{fn_name} must create a tracked CancelToken")
            self.assertIn("this.activeCancelToken = token;", body, f"{fn_name} must track activeCancelToken")
            self.assertIn("this.hasCancelToken = true;", body, f"{fn_name} must enable hasCancelToken")
            self.assertGreaterEqual(body.count("if (this.pageDisappeared)"), 2, f"{fn_name} must guard .then/.catch")

        for fn_name in (
            "runOnlineBaseInstall",
            "fetchOnlineModList",
            "installOnlineModRelease",
            "installUncensoredPatch",
            "installAllCgSave",
            "importSaveFiles",
            "exportSingleSave",
            "importCustomFont",
        ):
            m_fn = re.search(rf"private {fn_name}\b(.*?)^  \}}", detail_src, re.S | re.M)
            self.assertIsNotNone(m_fn, f"Missing {fn_name} in GameDetailPage.ets")
            self.assertGreaterEqual(
                m_fn.group(1).count("this.pageDisappeared"),
                2,
                f"{fn_name} must guard async .then/.catch with pageDisappeared",
            )

    def test_multi_session_resident_clock_and_teardown_guards(self) -> None:
        # 1. xsystem4 VM clock reset across resident sessions (prevents 2nd-launch freeze
        #    for the exact duration of Session 1 after SDL_Quit() resets SDL_GetTicks64() to 0).
        vm_c = (REPO_ROOT / "xsystem4/src/vm.c").read_text(encoding="utf-8")
        self.assertIn("void vm_clock_reset(bool reset_speed)", vm_c)
        self.assertIn("else if (real_now < vm_clock_last_real_ms)", vm_c)
        self.assertIn("vm_clock_reset(false);", vm_c)
        self.assertIn("vm_clock_reset(true);", vm_c)
        self.assertIn("resume_end_session();", vm_c)
        self.assertIn("savedata_end_session();", vm_c)

        m_set_spd = re.search(r"int vm_set_game_speed_percent\b(.*?)^\}", vm_c, re.S | re.M)
        self.assertIsNotNone(m_set_spd)
        self.assertIn("if (vm_clock_initialized)", m_set_spd.group(1))
        self.assertLess(
            m_set_spd.group(1).index("if (vm_clock_initialized)"),
            m_set_spd.group(1).index("SDL_GetTicks64()"),
            "vm_set_game_speed_percent must not call SDL_GetTicks64() before clock init",
        )

        # 2. xsystem4_main teardown isolates stages on OHOS and resets VM clock AFTER gfx_fini()/SDL_Quit()
        sys4_c = (REPO_ROOT / "xsystem4/src/system4.c").read_text(encoding="utf-8")
        m_main = re.search(r"int xsystem4_main\b(.*?)^\}", sys4_c, re.S | re.M)
        self.assertIsNotNone(m_main)
        main_body = m_main.group(1)
        self.assertGreaterEqual(main_body.count("setjmp(teardown_target)"), 4)
        self.assertGreaterEqual(main_body.count("vm_clock_reset(true);"), 2)
        self.assertLess(main_body.index("gfx_fini();"), main_body.index("vm_clock_reset(true);"))

        # 3. xsystem4 video.c: no early goto skipping *_end_session(), FPS ticks reset & backwards-safe
        video_c = (REPO_ROOT / "xsystem4/src/video.c").read_text(encoding="utf-8").replace("\r\n", "\n")
        self.assertNotIn("goto close_sdl;", video_c)
        self.assertIn("fps_timestamp = 0;", video_c)
        self.assertIn("fps_frame_count = 0;", video_c)
        self.assertIn("if (current_time < fps_timestamp)", video_c)
        self.assertIn("gfx_recovering = false;", video_c)
        self.assertIn("pinned_draw_depth = 0;", video_c)

        # Real-C compile & run check for gfx_update_frame_rate_counter() after SDL_Quit() tick reset
        m_fps = re.search(r"static void gfx_update_frame_rate_counter\(void\)\s*\{.*?\n\}", video_c, re.S)
        self.assertIsNotNone(m_fps)
        fps_harness = f"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static uint64_t g_now = 0;
static uint64_t SDL_GetTicks64(void) {{ return g_now; }}
static float frame_rate = 0.0f;
static uint64_t fps_timestamp = 0;
static int fps_frame_count = 0;
{m_fps.group(0)}
int main(void) {{
    /* Session 1 runs to 25s */
    g_now = 25000;
    gfx_update_frame_rate_counter();
    assert(fps_timestamp == 25000);
    /* SDL_Quit resets SDL_GetTicks64() to 0 without explicit reset -> must re-anchor */
    g_now = 100;
    gfx_update_frame_rate_counter();
    assert(fps_timestamp == 100);
    assert(fps_frame_count == 0);
    for (int i = 0; i < 60; i++) {{
        g_now = 100 + (uint64_t)(i + 1) * 17;
        gfx_update_frame_rate_counter();
    }}
    assert(frame_rate > 40.0f && frame_rate < 80.0f);
    return 0;
}}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test_fps.c"
            exe = Path(tmp) / "test_fps"
            src.write_text(fps_harness, encoding="utf-8")
            subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

        # 4. xsystem4 input, resume, savedata, draw, ffi, modifier, parts & HLL multi-session resets
        input_c = (REPO_ROOT / "xsystem4/src/input.c").read_text(encoding="utf-8")
        m_in_end = re.search(r"void input_end_session\(void\)(.*?)^\}", input_c, re.S | re.M)
        self.assertIsNotNone(m_in_end)
        for tok in (
            "last_parts_poll_timestamp = 0;",
            "memset(joybutton_state, 0, sizeof(joybutton_state));",
            "memset(joyaxis_state, 0, sizeof(joyaxis_state));",
            "atomic_store_explicit(&movie_active_cached, false",
            "atomic_store_explicit(&movie_skip_requested, false",
            "last_cursor_step_tick = 0;",
            "last_cursor_move_tick = 0;",
            "wheel_dir = 0;",
            "text_handlers = NULL;",
        ):
            self.assertIn(tok, m_in_end.group(1), f"input_end_session missing {tok}")

        resume_c = (REPO_ROOT / "xsystem4/src/resume.c").read_text(encoding="utf-8")
        self.assertIn("void resume_end_session(void)", resume_c)
        self.assertIn("interned_x4_types = next;", resume_c)
        self.assertIn("interned_types = next;", resume_c)

        parts_c = (REPO_ROOT / "xsystem4/src/parts/parts.c").read_text(encoding="utf-8")
        m_pe_end = re.search(r"void parts_end_session\(void\)(.*?)^\}", parts_c, re.S | re.M)
        self.assertIsNotNone(m_pe_end)
        self.assertIn("parts_current = &live_context;", m_pe_end.group(1))
        self.assertIn("parts_message_window_end_session();", m_pe_end.group(1))
        self.assertIn("parts_render_end_session();", m_pe_end.group(1))

        mod_c = (REPO_ROOT / "xsystem4/src/modifier.c").read_text(encoding="utf-8")
        self.assertNotIn("\tstatic uint32_t s_frame_tick = 0;", mod_c)
        self.assertIn("s_frame_tick = 0;", mod_c)

        # 5. xsystem35 clock wraparound/pre-init guard + scheduler & gamepad config reset
        sys35_sys = (REPO_ROOT / "xsystem35/src/system.c").read_text(encoding="utf-8")
        self.assertIn("if (delta > 0x80000000u)", sys35_sys)
        self.assertIn("void sys_clock_reset_origin(void)", sys35_sys)
        self.assertIn("s_last_vsync_tick = 0;", sys35_sys)
        sys35_main = (REPO_ROOT / "xsystem35/src/xsystem35.c").read_text(encoding="utf-8")
        self.assertIn("sys_clock_reset_origin();", sys35_main)
        self.assertIn("scheduler_on_event(SCHEDULER_EVENT_SLEEP);", sys35_main)
        sys35_bridge = (REPO_ROOT / "xsystem35/src/alicehub_bridge.c").read_text(encoding="utf-8")
        self.assertIn("gp_cfg.initialized = false;", sys35_bridge)

        # 6. system3 MAKO audio state cleanup & DRI cache cleanup on OHOS exception path
        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        for tok in (
            "fm.reset();",
            "music.reset();",
            "SDL_FreeAudioStream(pcm_stream);",
            "g_fm_active.store(false",
            "g_pcm_playing.store(false",
        ):
            self.assertIn(tok, sys3_cmake, f"system3 MAKO::~MAKO missing {tok}")
        self.assertGreaterEqual(sys3_cmake.count("dri_clear_open_cache();"), 4)

        # 7. OHOS NapiSetGameSpeed stop guard & GamePage windowSessionEpoch race guard
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        m_napi_spd = re.search(r"napi_value NapiSetGameSpeed\b(.*?)^\}", napi_src, re.S | re.M)
        self.assertIsNotNone(m_napi_spd)
        self.assertIn("!g_stop_requested.load(std::memory_order_acquire)", m_napi_spd.group(1))

        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("let activeWindowSessionEpoch: number = 0;", game_page_src)
        self.assertIn("epoch !== activeWindowSessionEpoch", game_page_src)

    def test_modal_backdrops_do_not_block_child_buttons(self):
        """ArkUI HitTestMode.Block on a parent modal Column swallows taps on its own child Buttons
        (making exit/cancel/confirm buttons unclickable). Use HitTestMode.Default + onClick(() => {})."""
        for rel in (
            "entry/src/main/ets/overlay/InGameOverlay.ets",
            "entry/src/main/ets/overlay/ModifierPanel.ets",
            "entry/src/main/ets/pages/GamePage.ets",
        ):
            src = (OHOS_DIR / rel).read_text(encoding="utf-8")
            self.assertNotIn(
                "HitTestMode.Block",
                src,
                f"{rel} must not use HitTestMode.Block on modal wrapper Containers",
            )
            self.assertIn("HitTestMode.Default", src, f"{rel} should keep HitTestMode.Default")

    def test_ohos_background_audio_recovery_and_engine_reopen_guards(self) -> None:
        """Verify OHOS OHAudio pauses on background, starts rebuilt renderers, handles interrupts/stalls, and engines defer background reopens."""
        sdl3_patch = (OHOS_DIR / "patch-sdl3-ohos.cmake").read_text(encoding="utf-8")
        for token in (
            "SDL_OpenHarmonyNotifyAudioForeground",
            "OHAUDIO_NotifyBackgroundState(in_background);",
            "OHAUDIO_NotifyForegroundCheck();",
            "OH_AudioRenderer_GetCurrentState",
            "OH_AudioRenderer_Flush",
            "OH_AudioStreamBuilder_SetRendererInterruptCallback",
            "OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback",
            "InterruptCallbackRenderer",
            "OutputDeviceChangeCallbackRenderer",
            "OHAUDIO_EnsureStreamPaused",
            "OHAUDIO_TryResumeStream",
            "OHAUDIO_ArmResumeWatchdog",
            "OH_AudioStream_Result start_res = ctx.OH_AudioRenderer_Start(hidden->stream.renderer);",
            "OHAUDIO_RegisterWakeDevice",
            "OHAUDIO_UnregisterWakeDevice",
        ):
            self.assertIn(token, sdl3_patch, f"patch-sdl3-ohos.cmake missing {token}")

        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn("SDL_OpenHarmonyNotifyAudioForeground", napi_src)
        self.assertIn("g_sdl_syms.sdl3_notify_audio_fg()", napi_src)

        x4_input = (REPO_ROOT / "xsystem4/src/input.c").read_text(encoding="utf-8")
        m_fg = re.search(r"static void on_app_did_enter_foreground\b(.*?)^\}", x4_input, re.S | re.M)
        self.assertIsNotNone(m_fg)
        self.assertIn("mixer_set_app_backgrounded(false);", m_fg.group(1))
        self.assertIn("mixer_set_window_focus(true);", m_fg.group(1))
        m_hwe = re.search(r"void handle_window_events\(void\)(.*?)^void handle_events_once_per_ms", x4_input, re.S | re.M)
        self.assertIsNotNone(m_hwe)
        self.assertIn("case SDL_AUDIODEVICEREMOVED:", m_hwe.group(1))
        self.assertIn("mixer_handle_device_removed(e.adevice.which);", m_hwe.group(1))

        x4_mixer = (REPO_ROOT / "xsystem4/src/audio_mixer.c").read_text(encoding="utf-8")
        m_rem = re.search(r"void mixer_handle_device_removed\b(.*?)^\}", x4_mixer, re.S | re.M)
        self.assertIsNotNone(m_rem)
        self.assertIn("if (!app_backgrounded)", m_rem.group(1))

        sys3_cmake = (REPO_ROOT / "cmake/system3/CMakeLists.txt").read_text(encoding="utf-8")
        m_s3_rem = re.search(r"void system3_handle_audio_device_removed\b(.*?)^\}", sys3_cmake, re.S | re.M)
        self.assertIsNotNone(m_s3_rem)
        self.assertIn("if (!g_audio_paused)", m_s3_rem.group(1))

    def test_ohos_floating_menu_restart_below_quicksave_and_long_press_reorder(self):
        """Verify quick restart placement and long-press menu reordering."""
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn('resolve_sym<void_fn>(handle, "modifier_api_restart_game")', napi_src)
        self.assertIn('napi_value NapiRestartGame(', napi_src)
        self.assertIn('"sys35_restart_game"', napi_src)
        self.assertIn('{ "restartGame",', napi_src)

        dts_src = (OHOS_DIR / "entry/src/main/cpp/types/libalicehub_ohos/Index.d.ts").read_text(encoding="utf-8")
        self.assertIn("export const restartGame: () => boolean;", dts_src)

        types_src = (ETS_DIR / "model/Types.ets").read_text(encoding="utf-8")
        self.assertIn("floatingMenuOrder: string[];", types_src)
        self.assertIn("floatingMenuOrder: []", types_src)

        settings_src = (ETS_DIR / "services/SettingsService.ets").read_text(encoding="utf-8")
        self.assertIn("normalizeFloatingMenuOrder", settings_src)
        self.assertIn("public getFloatingMenuOrder(): string[]", settings_src)
        self.assertIn("public setFloatingMenuOrder(order: string[]): void", settings_src)

        overlay_src = (OVERLAY_DIR / "InGameOverlay.ets").read_text(encoding="utf-8")
        m_def = re.search(r"private defaultMenuIds\(\): string\[\](.*?)\n  \}", overlay_src, re.S)
        self.assertIsNotNone(m_def)
        def_body = " ".join(m_def.group(1).split())
        self.assertIn(
            "if (this.engine === 'xsystem4') { ids.push('quicksave'); ids.push('restart'); }",
            def_body,
        )
        # System 3.5 has no quick save, so restart stays after the optional modifier.
        idx_mod = def_body.index("ids.push('modifier')")
        idx_restart = def_body.index("if (this.engine === 'xsystem35') { ids.push('restart'); }")
        idx_close = def_body.index("ids.push('close')")
        idx_display = def_body.index("ids.push('display')")
        self.assertLess(idx_mod, idx_restart)
        self.assertLess(idx_restart, idx_close)
        self.assertLess(idx_close, idx_display)

        # Verify restart label, confirm modal, and long-press drag + arrow reorder + reset
        for token in (
            "快速重启游戏…",
            "buildRestartConfirmModal()",
            "alicehub.restartGame()",
            "LongPressGesture(",
            "GestureMode.Sequence",
            "beginReorderDrag(",
            "updateReorderDrag(",
            "moveMenuEntry(",
            "resetMenuOrder()",
            "恢复默认",
            "SettingsService.getInstance().setFloatingMenuOrder(",
            "(id: string) => id",
        ):
            self.assertIn(token, overlay_src, f"InGameOverlay.ets missing {token}")

        # Verify GamePage wires showRestartConfirm and back-press dismissal
        game_page = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("@State showRestartConfirm: boolean = false;", game_page)
        self.assertIn("if (this.showRestartConfirm)", game_page)
        self.assertIn("showRestartConfirm: $showRestartConfirm", game_page)

    def test_ohos_public_download_storage_android_alignment_and_no_game_migration(self) -> None:
        """Verify OHOS uses Download/<bundleName> via DocumentPickerMode.DOWNLOAD without ACL or game migration."""
        # 1. module.json5 must NOT declare phone-restricted ACL directory permissions
        module_json = (OHOS_DIR / "entry/src/main/module.json5").read_text(encoding="utf-8")
        for forbidden_perm in (
            "ohos.permission.READ_WRITE_DOWNLOAD_DIRECTORY",
            "ohos.permission.READ_WRITE_DOCUMENTS_DIRECTORY",
            "ohos.permission.FILE_ACCESS_PERSIST",
        ):
            self.assertNotIn(forbidden_perm, module_json)

        # 2. Native NAPI bridge exports POSIX dir probe so C++ engines never fail silently on public dir
        napi_src = (OHOS_DIR / "cpp/alicehub_ohos_napi.cpp").read_text(encoding="utf-8")
        self.assertIn("#include <dirent.h>", napi_src)
        self.assertIn("NapiProbeNativeDirAccess", napi_src)
        self.assertIn('"probeNativeDirAccess"', napi_src)
        self.assertIn("opendir(dir_path.c_str())", napi_src)
        dts_src = NAPI_DTS.read_text(encoding="utf-8")
        self.assertIn("export const probeNativeDirAccess: (dirPath: string) => boolean;", dts_src)

        # 3. Types & SettingsService persist public Download storage preferences (default public)
        types_src = (ETS_DIR / "model/Types.ets").read_text(encoding="utf-8")
        self.assertIn("export type StorageLocationStatus = 'public' | 'pending' | 'private';", types_src)
        self.assertIn("prefersPublicStorage: true", types_src)
        self.assertIn("publicStorageDirUri: string;", types_src)
        self.assertIn("publicStorageDirPath: string;", types_src)

        settings_svc = (ETS_DIR / "services/SettingsService.ets").read_text(encoding="utf-8")
        self.assertIn("public setPublicStoragePreference(", settings_svc)
        self.assertIn("public setPublicStorageLocation(", settings_svc)

        # 4. GameStorageService: DocumentPickerMode.DOWNLOAD, native POSIX probe, dual-root game scan,
        #    saves-only migration (NEVER migrates game files), Android dataHome save fallback.
        storage_src = (ETS_DIR / "services/GameStorageService.ets").read_text(encoding="utf-8")
        self.assertIn("picker.DocumentPickerMode.DOWNLOAD", storage_src)
        self.assertIn("alicehub.probeNativeDirAccess(gamesDir)", storage_src)
        self.assertIn("alicehub.probeNativeDirAccess(savesDir)", storage_src)
        self.assertIn("public getAllGameRoots(): string[]", storage_src)
        self.assertIn("if (isPublicRoot && privateLowerNames.has(lowerKey))", storage_src)
        self.assertIn("public async migrateLegacySavesIfNeededAsync(", storage_src)
        m_mig = re.search(r"private async runLegacySavesMigrationAsync\b(.*?)^  \}", storage_src, re.S | re.M)
        self.assertIsNotNone(m_mig)
        self.assertIn("getPrivateSavesRootDir()", m_mig.group(1))
        self.assertNotIn("getPrivateGamesRootDir()", m_mig.group(1), "Must NEVER migrate game files")
        self.assertIn("srcStats.fileCount !== dstStats.fileCount", m_mig.group(1))
        m_savedir = re.search(r"public getSaveDirForGame\b(.*?)^  \}", storage_src, re.S | re.M)
        self.assertIsNotNone(m_savedir)
        self.assertIn("this.hasNonEmptyDirectorySync(legacyDir)", m_savedir.group(1))

        # 5. Index, OnlineInstallerService, InGameOverlay & SettingsPage wired properly
        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        self.assertIn("ensurePublicStorageReady(false)", index_src)
        online_src = (ETS_DIR / "services/OnlineInstallerService.ets").read_text(encoding="utf-8")
        self.assertIn("await storage.ensurePublicStorageReady(false)", online_src)
        overlay_src = (ETS_DIR / "overlay/InGameOverlay.ets").read_text(encoding="utf-8")
        self.assertIn("getScreenshotsDir(baseDir)", overlay_src)
        settings_src = (ETS_DIR / "pages/SettingsPage.ets").read_text(encoding="utf-8")
        for token in ("储存位置", "公共储存", "待授权", "应用专属", "不迁移已安装的游戏文件", "setUsePublicStorage"):
            self.assertIn(token, settings_src)

        # 6. Game launches wait for startup save migration & migration yields if a game session is active
        self.assertIn("public async waitForPendingStorageReady(): Promise<void>", storage_src)
        self.assertIn("this.isGameSessionActive()", m_mig.group(1))
        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        self.assertIn("storage.waitForPendingStorageReady()", detail_src)
        game_page_src = GAME_PAGE_ETS.read_text(encoding="utf-8")
        self.assertIn("storage.waitForPendingStorageReady()", game_page_src)
        self.assertIn("this.acquireStorageSession()", game_page_src)
        self.assertIn("this.releaseStorageSession()", game_page_src)

    def test_library_scroll_icon_scheduling(self) -> None:
        src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        self.assertIn("this.prioritizeVisibleIcons(start, end)", src)
        self.assertIn("this.requestId === requestId", src)
        node = shutil.which("node")
        if not node or subprocess.run([
            node, "-e", "process.exit(typeof require('node:module').stripTypeScriptTypes === 'function' ? 0 : 1)"
        ]).returncode:
            self.skipTest("Node with stripTypeScriptTypes required for ArkTS service tests")
        subprocess.run([node, str(Path(__file__).with_name("ohos_scroll.mjs"))], check=True, timeout=15)

    def test_translation_badge_gated_by_online_install_enabled(self) -> None:
        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        self.assertIn("@State private onlineInstallEnabled: boolean = false;", index_src)
        self.assertIn("this.onlineInstallEnabled = gs.onlineInstallEnabled;", index_src)
        self.assertIn("if (this.onlineInstallEnabled) {\n            this.buildListChip(item.hasChinese ? '熟肉' : '生肉',", index_src)
        self.assertIn("(this.onlineInstallEnabled ? (item.hasChinese ? '1' : '0') : '-')", index_src)

        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        self.assertIn("@State private onlineInstallEnabled: boolean = false;", detail_src)
        self.assertIn("@Watch('onSettingsRevChange') settingsRev: number = 0;", detail_src)
        self.assertIn("if (this.onlineInstallEnabled) {\n                      Column() {\n                        StatusChip({\n                          label: this.gameHasChinese() ? '熟肉' : '生肉',", detail_src)

        catalog_src = (ETS_DIR / "services/CatalogService.ets").read_text(encoding="utf-8")
        self.assertIn("includeOnlineBadges: boolean = SettingsService.getInstance().getGlobalSettings().onlineInstallEnabled", catalog_src)
        self.assertIn("if (includeOnlineBadges) {\n      if (q === '熟肉' && item.hasChinese)", catalog_src)

    def test_pill_badge_palette_harmony_contrast_and_hairline_border(self) -> None:
        theme_src = (ETS_DIR / "model/Theme.ets").read_text(encoding="utf-8")
        uikit_src = (ETS_DIR / "components/AndroidUiKit.ets").read_text(encoding="utf-8")
        index_src = (ETS_DIR / "pages/Index.ets").read_text(encoding="utf-8")
        detail_src = (ETS_DIR / "pages/GameDetailPage.ets").read_text(encoding="utf-8")
        overlay_src = (ETS_DIR / "overlay/InGameOverlay.ets").read_text(encoding="utf-8")

        for token in ("'engineS4'", "'engineS35'", "'engineS13'", "export function chipStrokeColor(", "export function engineChipTone("):
            self.assertIn(token, theme_src)
        self.assertIn(".border({ width: 0.75, color: chipStrokeColor(this.resolvedColors().fg, this.palette.isDark) })", uikit_src)
        self.assertIn("chipStrokeColor(getToneColors(tone, this.palette()).fg, this.palette().isDark)", index_src)
        for src in (index_src, detail_src, overlay_src):
            self.assertIn("return 'engineS35';", src)
            self.assertIn("return 'engineS13';", src)
            self.assertIn("return 'engineS4';", src)

        def hex_lum(hex_str: str) -> float:
            h = hex_str.lstrip("#")
            vals = []
            for i in (0, 2, 4):
                c = int(h[i:i + 2], 16) / 255.0
                vals.append(c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4)
            return 0.2126 * vals[0] + 0.7152 * vals[1] + 0.0722 * vals[2]

        def contrast(fg: str, bg: str) -> float:
            l1, l2 = hex_lum(fg), hex_lum(bg)
            return (max(l1, l2) + 0.05) / (min(l1, l2) + 0.05)

        m_dark = re.search(r"if \(isDark\) \{\s*builtPalette = \{(.*?)\};", theme_src, re.S)
        m_light = re.search(r"\} else \{\s*builtPalette = \{(.*?)\};", theme_src, re.S)
        self.assertIsNotNone(m_dark)
        self.assertIsNotNone(m_light)

        pairs = [
            ("neutral", "neutralFg", "neutralBg"),
            ("info", "infoFg", "infoBg"),
            ("success", "success", "successBg"),
            ("warning", "warning", "warningBg"),
            ("danger", "danger", "dangerBg"),
            ("engineS4", "engineS4Fg", "engineS4Bg"),
            ("engineS35", "engineS35Fg", "engineS35Bg"),
            ("engineS13", "engineS13Fg", "engineS13Bg"),
        ]
        for mode_name, block in (("dark", m_dark.group(1)), ("light", m_light.group(1))):
            vals = dict(re.findall(r"(\w+):\s*'(#(?:[0-9A-Fa-f]{6}))'", block))
            for name, fg_k, bg_k in pairs:
                self.assertIn(fg_k, vals, f"{mode_name} missing {fg_k}")
                self.assertIn(bg_k, vals, f"{mode_name} missing {bg_k}")
                ratio = contrast(vals[fg_k], vals[bg_k])
                self.assertGreaterEqual(ratio, 4.5, f"{mode_name} {name} contrast {ratio:.2f} < 4.5")
            engine_fgs = {vals["engineS4Fg"], vals["engineS35Fg"], vals["engineS13Fg"]}
            engine_bgs = {vals["engineS4Bg"], vals["engineS35Bg"], vals["engineS13Bg"]}
            self.assertEqual(3, len(engine_fgs), f"{mode_name} engine fg tones must be distinct")
            self.assertEqual(3, len(engine_bgs), f"{mode_name} engine bg tones must be distinct")
            other_fgs = {vals["neutralFg"], vals["infoFg"], vals["success"], vals["warning"], vals["danger"]}
            other_bgs = {vals["neutralBg"], vals["infoBg"], vals["successBg"], vals["warningBg"], vals["dangerBg"]}
            self.assertTrue(engine_fgs.isdisjoint(other_fgs), f"{mode_name} engine fg must not collide with status/warning")
            self.assertTrue(engine_bgs.isdisjoint(other_bgs), f"{mode_name} engine bg must not collide with status/warning")

    def test_privacy_popup_secure_screen_and_pattern_app_lock(self):
        module_json = (OHOS_DIR / "entry/src/main/module.json5").read_text(encoding="utf-8")
        self.assertIn("ohos.permission.PRIVACY_WINDOW", module_json)

        privacy_svc = (OHOS_DIR / "entry/src/main/ets/services/PrivacyService.ets").read_text(encoding="utf-8")
        self.assertIn("setWindowPrivacyMode", privacy_svc)
        self.assertIn("PRIVACY_LOCKED_STORAGE_KEY", privacy_svc)

        privacy_dlg = (OHOS_DIR / "entry/src/main/ets/components/PrivacyDialog.ets").read_text(encoding="utf-8")
        self.assertIn("安全屏幕", privacy_dlg)
        self.assertIn("应用锁", privacy_dlg)
        self.assertNotIn("隐藏通知内容", privacy_dlg)
        self.assertNotIn("HitTestMode.Block", privacy_dlg)
        self.assertIn("PatternLock(", privacy_dlg)

        for page_name in ("Index.ets", "GameDetailPage.ets", "GamePage.ets", "SettingsPage.ets", "Rance10UidPage.ets"):
            page_src = (OHOS_DIR / "entry/src/main/ets/pages" / page_name).read_text(encoding="utf-8")
            self.assertIn("AppLockOverlay", page_src, f"{page_name} must mount AppLockOverlay")
            self.assertIn("this.privacyLocked", page_src, f"{page_name} must track privacyLocked state")


if __name__ == "__main__":
    unittest.main()
