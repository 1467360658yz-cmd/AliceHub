#!/usr/bin/env python3
"""Regression & contract tests for Batch 3 P1 Android battery, memory, security & smoothness optimizations."""
from __future__ import annotations

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
ANDROID_DIR = REPO_ROOT / "project"
JAVA_SRC = ANDROID_DIR / "app/src/main/java"
APP_PKG = JAVA_SRC / "io/github/kichikuou/xsystem4"


def _strip_comments(src: str) -> str:
    src = re.sub(r"/\*.*?\*/", "", src, flags=re.S)
    src = re.sub(r"//.*", "", src)
    return src


def _extract_brace_block(src: str, header_pattern: str) -> str:
    m = re.search(header_pattern, src, re.S | re.M)
    if not m:
        raise AssertionError(f"Pattern not found: {header_pattern}")
    brace_start = src.find("{", m.end() - 1)
    if brace_start < 0:
        raise AssertionError(f"Opening brace not found for: {header_pattern}")
    depth = 0
    for idx in range(brace_start, len(src)):
        ch = src[idx]
        if ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return src[brace_start : idx + 1]
    raise AssertionError(f"Unbalanced braces for: {header_pattern}")


class AndroidP1PerfTests(unittest.TestCase):
    def test_sdlsurface_ltpo_avoids_display_mode_lock_on_api30_plus(self) -> None:
        sdl_surface = (JAVA_SRC / "org/libsdl/app/SDLSurface.java").read_text(encoding="utf-8")

        req_mode_body = _strip_comments(
            _extract_brace_block(sdl_surface, r"private\s+void\s+requestHighRefreshWindowMode\s*\(\s*\)\s*\{")
        )
        # Must gate preferredDisplayModeId lock strictly to API < 30 so LTPO OLED can downclock on API 30+.
        self.assertRegex(
            req_mode_body,
            r"Build\.VERSION\.SDK_INT\s*<\s*30",
            "requestHighRefreshWindowMode must only lock preferredDisplayModeId on API < 30",
        )
        self.assertIn("attrs.preferredDisplayModeId = modeId;", req_mode_body)
        self.assertIn("attrs.preferredRefreshRate = hz;", req_mode_body)
        # Ensure we do not unconditionally assign selected.getModeId() without an API < 30 guard.
        self.assertNotRegex(
            req_mode_body,
            r"int\s+modeId\s*=\s*selected\s*==\s*null\s*\?\s*0\s*:\s*selected\.getModeId\(\)\s*;",
        )

        apply_rate_body = _strip_comments(
            _extract_brace_block(sdl_surface, r"private\s+void\s+applyPreferredFrameRate\s*\([^)]*\)\s*\{")
        )
        self.assertIn("Build.VERSION.SDK_INT >= 30", apply_rate_body)
        self.assertIn("Surface.FRAME_RATE_COMPATIBILITY_DEFAULT", apply_rate_body)
        self.assertIn("Surface.CHANGE_FRAME_RATE_ONLY_IF_SEAMLESS", apply_rate_body)
        self.assertIn("surface.setFrameRate(", apply_rate_body)

    def test_icon_caches_evict_on_trim_memory_without_recycling_bitmaps(self) -> None:
        uikit_kt = (APP_PKG / "UiKit.kt").read_text(encoding="utf-8")
        gamelist_kt = (APP_PKG / "GameList.kt").read_text(encoding="utf-8")
        launcher_kt = (APP_PKG / "LauncherActivity.kt").read_text(encoding="utf-8")

        # UiKit eviction helpers
        clear_body = _strip_comments(_extract_brace_block(uikit_kt, r"fun\s+clearIconCaches\s*\(\s*\)\s*\{"))
        self.assertIn("builtInIconCache.evictAll()", clear_body)
        self.assertIn("Item.clearIconBitmapCache()", clear_body)
        self.assertNotIn(".recycle()", clear_body)

        trim_body = _strip_comments(_extract_brace_block(uikit_kt, r"fun\s+trimMemory\s*\(\s*level:\s*Int\s*\)\s*\{"))
        self.assertIn("TRIM_MEMORY_RUNNING_LOW", trim_body)
        self.assertIn("clearIconCaches()", trim_body)
        self.assertNotIn(".recycle()", trim_body)

        # Process-level ComponentCallbacks2 registration in UiKit
        reg_body = _strip_comments(
            _extract_brace_block(uikit_kt, r"internal\s+fun\s+ensureTrimMemoryRegistered\s*\([^)]*\)\s*\{")
        )
        self.assertIn("registerComponentCallbacks", reg_body)
        self.assertIn("ComponentCallbacks2", reg_body)
        self.assertIn("trimMemory(level)", reg_body)

        # GameList / Item eviction helpers
        item_clear_body = _strip_comments(
            _extract_brace_block(gamelist_kt, r"fun\s+clearIconBitmapCache\s*\(\s*\)\s*\{")
        )
        self.assertIn("iconBitmapCache.evictAll()", item_clear_body)
        self.assertNotIn(".recycle()", item_clear_body)

        item_trim_body = _strip_comments(
            _extract_brace_block(gamelist_kt, r"fun\s+trimIconBitmapCache\s*\(\s*level:\s*Int\s*\)\s*\{")
        )
        self.assertIn("TRIM_MEMORY_RUNNING_LOW", item_trim_body)
        self.assertIn("clearIconBitmapCache()", item_trim_body)
        self.assertNotIn(".recycle()", item_trim_body)

        self.assertIn("fun clearIconCaches()", gamelist_kt)
        self.assertIn("fun trimMemory(level: Int)", gamelist_kt)

        # LauncherActivity hooks
        launcher_trim = _strip_comments(
            _extract_brace_block(launcher_kt, r"override\s+fun\s+onTrimMemory\s*\(\s*level:\s*Int\s*\)\s*\{")
        )
        self.assertIn("UiKit.trimMemory(level)", launcher_trim)
        self.assertIn("GameList.trimMemory(level)", launcher_trim)

        launcher_low = _strip_comments(
            _extract_brace_block(launcher_kt, r"override\s+fun\s+onLowMemory\s*\(\s*\)\s*\{")
        )
        self.assertIn("UiKit.clearIconCaches()", launcher_low)
        self.assertIn("GameList.clearIconCaches()", launcher_low)

    def test_xsystem4_onpause_guards_webdav_upload_with_not_is_finishing(self) -> None:
        xs_kt = (APP_PKG / "XSystem4Activity.kt").read_text(encoding="utf-8")
        on_pause_body = _strip_comments(
            _extract_brace_block(xs_kt, r"override\s+fun\s+onPause\s*\(\s*\)\s*\{")
        )
        self.assertIn("WebDavSaveSync.triggerBackgroundUploadAsync", on_pause_body)
        guard_block = _extract_brace_block(on_pause_body, r"if\s*\(\s*!isDestroying\s*&&\s*!isFinishing\s*\)\s*\{")
        self.assertIn("WebDavSaveSync.triggerBackgroundUploadAsync", guard_block)

    def test_ai_translate_config_encrypts_api_key_with_keystore_aes_gcm_and_migrates(self) -> None:
        ai_cfg = (APP_PKG / "AiTranslateConfig.kt").read_text(encoding="utf-8")
        stripped = _strip_comments(ai_cfg)

        # KeyStore AES-256-GCM configuration
        self.assertIn('"AndroidKeyStore"', stripped)
        self.assertIn('"AES/GCM/NoPadding"', stripped)
        self.assertIn("KeyProperties.KEY_ALGORITHM_AES", stripped)
        self.assertIn("KeyProperties.BLOCK_MODE_GCM", stripped)
        self.assertIn("KeyProperties.ENCRYPTION_PADDING_NONE", stripped)
        self.assertIn("setKeySize(256)", stripped)
        self.assertIn("GCMParameterSpec(128, iv)", stripped)

        # toJson must write encrypted apiKey_enc and never plaintext apiKey
        to_json_body = _strip_comments(
            _extract_brace_block(ai_cfg, r"fun\s+toJson\s*\([^)]*\)\s*:\s*JSONObject\s*\{")
        )
        self.assertIn("encryptApiKey(config.apiKey)", to_json_body)
        self.assertNotRegex(to_json_body, r'root\.put\(\s*"apiKey"\s*,')

        # fromJson must decrypt apiKey_enc and fall back to legacy plaintext apiKey
        from_json_body = _strip_comments(
            _extract_brace_block(ai_cfg, r"fun\s+fromJson\s*\([^)]*\)\s*:\s*GlobalConfig\s*\{")
        )
        self.assertIn("decryptApiKey(", from_json_body)
        self.assertIn("LEGACY_API_KEY_FIELD", from_json_body)

        # load must seamlessly migrate legacy plaintext key on disk
        load_body = _strip_comments(
            _extract_brace_block(ai_cfg, r"fun\s+load\s*\([^)]*\)\s*:\s*GlobalConfig\s*=\s*synchronized\(fileLock\)\s*\{")
        )
        self.assertIn("hasLegacyPlaintextKey", load_body)
        self.assertIn("writeAtomically(file, toJson(config).toString(2))", load_body)

        # Safe fallback when AndroidKeyStore is unavailable (e.g. Robolectric)
        enc_body = _strip_comments(
            _extract_brace_block(ai_cfg, r"internal\s+fun\s+encryptApiKey\s*\([^)]*\)\s*:\s*String\s*\{")
        )
        self.assertIn('"ks:"', enc_body)
        self.assertIn('"b64:"', enc_body)

    def test_floating_modifier_scale_sliders_preview_live_without_disk_writes_and_revert_on_cancel(self) -> None:
        overlay_kt = (APP_PKG / "FloatingModifierOverlay.kt").read_text(encoding="utf-8")
        xs_kt = (APP_PKG / "XSystem4Activity.kt").read_text(encoding="utf-8")

        # XSystem4Activity exposes internal requestNativeRedrawSafely()
        self.assertRegex(xs_kt, r"internal\s+fun\s+requestNativeRedrawSafely\s*\(\s*\)")

        # applyLiveUiScalePreview calls nativeSetUiScale + immediate redraw without disk persistence
        live_preview_body = _strip_comments(
            _extract_brace_block(overlay_kt, r"private\s+fun\s+applyLiveUiScalePreview\s*\([^)]*\)\s*\{")
        )
        self.assertIn("GameModifierBridge.nativeSetUiScale(", live_preview_body)
        self.assertIn("requestImmediateNativeRedraw()", live_preview_body)
        self.assertNotIn("FontAdjustments.set", live_preview_body)
        self.assertNotIn("GameModifierBridge.set", live_preview_body)

        # showFontScaleDialog passes non-persisting previewPct and persists only in applyPct
        font_dlg_body = _strip_comments(
            _extract_brace_block(overlay_kt, r"internal\s+fun\s+showFontScaleDialog\s*\(\s*\)\s*\{")
        )
        self.assertRegex(
            font_dlg_body,
            r"previewPct\s*=\s*\{\s*pct\s*->\s*applyLiveUiScalePreview\(fontPct\s*=\s*pct,\s*scrollbarPct\s*=\s*currentScrollbarPct\)\s*\}",
        )
        self.assertIn("FontAdjustments.setFontSizePercentForFontId", font_dlg_body)
        self.assertIn("requestImmediateNativeRedraw()", font_dlg_body)

        # showScrollbarScaleDialog passes non-persisting previewPct and persists only in applyPct
        sb_dlg_body = _strip_comments(
            _extract_brace_block(overlay_kt, r"internal\s+fun\s+showScrollbarScaleDialog\s*\(\s*\)\s*\{")
        )
        self.assertRegex(
            sb_dlg_body,
            r"previewPct\s*=\s*\{\s*pct\s*->\s*applyLiveUiScalePreview\(fontPct\s*=\s*currentFontPct,\s*scrollbarPct\s*=\s*pct\)\s*\}",
        )
        self.assertIn("GameModifierBridge.setScrollbarScalePercent", sb_dlg_body)
        self.assertIn("requestImmediateNativeRedraw()", sb_dlg_body)

        # showScaleSliderDialog requires previewPct (no = applyPct default), previews live on drag, reverts on cancel/dismiss
        slider_sig_start = overlay_kt.index("private fun showScaleSliderDialog(")
        slider_body_start = overlay_kt.index(") {", slider_sig_start) + 2
        slider_header = overlay_kt[slider_sig_start:slider_body_start]
        self.assertNotIn("previewPct: (Int) -> Unit = applyPct", slider_header)
        self.assertIn("previewPct: (Int) -> Unit", slider_header)

        slider_body = _strip_comments(_extract_brace_block(overlay_kt[slider_body_start:], r"\{"))
        self.assertIn("previewNow = fromUser", slider_body)
        self.assertIn("revertPreviewIfUnconfirmed()", slider_body)
        self.assertIn(".setNegativeButton(R.string.cancel)", slider_body)
        self.assertIn(".setOnCancelListener", slider_body)
        self.assertIn(".setOnDismissListener", slider_body)

    def test_launcher_prebuilt_search_alias_index_and_adapter_diff_optimization(self) -> None:
        build_gradle = (ANDROID_DIR / "app/build.gradle").read_text(encoding="utf-8")
        # Pure framework widgets without adding uncached external RecyclerView Maven deps
        self.assertNotIn("androidx.recyclerview:recyclerview", build_gradle)

        launcher_kt = (APP_PKG / "LauncherActivity.kt").read_text(encoding="utf-8")
        stripped = _strip_comments(launcher_kt)

        # Prebuilt O(1) alias matcher map with all 160 catalog alias entries
        alias_map_body = _extract_brace_block(
            stripped, r"internal\s+val\s+ALIAS_MATCHERS:\s*Map<String,\s*\(String\)\s*->\s*Boolean>.*?\.apply\s*\{"
        )
        alias_entries = re.findall(r"put\(\s*GameCatalog\.ID_\w+\s*,\s*GameCatalog::is\w+Alias\s*\)", alias_map_body)
        self.assertEqual(len(alias_entries), 160, f"Expected all 160 catalog alias entries, got {len(alias_entries)}")

        # Ensure the old O(N*160) sequential desc.id == GameCatalog.ID_* && GameCatalog.is*Alias chain is gone
        self.assertNotRegex(stripped, r"desc\.id\s*==\s*GameCatalog\.ID_\w+\s*&&\s*GameCatalog\.is\w+Alias")

        # Prebuilt lowercase search haystack per BoundRow
        self.assertIn("fun buildSearchHaystackLower(", stripped)
        self.assertIn("val searchHaystackLower: String", stripped)
        self.assertIn("val aliasMatcher: ((String) -> Boolean)?", stripped)
        self.assertIn("row.searchHaystackLower.contains(normalizedQuery)", stripped)

        # Stable IDs + structural diff + in-place visible row rebinding
        self.assertIn("override fun hasStableIds(): Boolean = true", stripped)
        self.assertIn("private fun diffDisplayItems(", stripped)
        self.assertIn("private fun rebindChangedVisibleViews(", stripped)
        self.assertIn("DiffKind.UNCHANGED", stripped)
        self.assertIn("DiffKind.IN_PLACE_CONTENT_ONLY", stripped)


if __name__ == "__main__":
    unittest.main()
