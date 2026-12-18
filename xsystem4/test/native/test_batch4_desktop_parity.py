#!/usr/bin/env python3
"""Batch 4 Track 1 desktop parity regression tests (Windows WinUI/Core + Linux KDE).

Covers:
  1. Windows System 3.5 live upscaler hot-switch parity (System 3 remains excluded).
  2. Windows OpenUrl scheme validation and ArgumentList process-launch hardening.
  3. Linux KDE System 3.5 live upscaler hot-switch parity (System 3 engine=0 excluded).
  4. Linux KDE LibraryPage.qml virtualized GridView layout, guards, and QML hygiene.

Run: python3 xsystem4/test/native/test_batch4_desktop_parity.py
"""
from __future__ import annotations

import math
import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]

# Windows paths
WIN_SESSION_MGR = REPO_ROOT / "windows/AliceHub.Core/RuntimeSessionManager.cs"
WIN_ENGINE_LAUNCHER = REPO_ROOT / "windows/AliceHub.Core/EngineLauncher.cs"
WIN_GAME_LIBRARY = REPO_ROOT / "windows/AliceHub.Core/GameLibrary.cs"
WIN_CONTROL_CLIENT = REPO_ROOT / "windows/AliceHub.Core/RuntimeControlClient.cs"
WIN_CONTROL_XAML = REPO_ROOT / "windows/AliceHub.WinUI/RuntimeControlWindow.xaml"
WIN_CONTROL_CS = REPO_ROOT / "windows/AliceHub.WinUI/RuntimeControlWindow.xaml.cs"
WIN_UPSCALING_DIALOG = REPO_ROOT / "windows/AliceHub.WinUI/Pages/GameUpscalingDialog.cs"
WIN_RUNTIME_CHECKS = REPO_ROOT / "windows/AliceHub.Tests/RuntimeControlChecks.cs"

# Linux KDE paths
KDE_RUNTIME_H = REPO_ROOT / "linux-desktop/src/runtimecontrol.h"
KDE_RUNTIME_CPP = REPO_ROOT / "linux-desktop/src/runtimecontrol.cpp"
KDE_RUNTIME_QML = REPO_ROOT / "linux-desktop/qml/pages/RuntimePage.qml"
KDE_GAME_DETAIL_QML = REPO_ROOT / "linux-desktop/qml/pages/GameDetailPage.qml"
KDE_LIBRARY_QML = REPO_ROOT / "linux-desktop/qml/pages/LibraryPage.qml"
KDE_GAME_CARD_QML = REPO_ROOT / "linux-desktop/qml/components/GameCard.qml"
KDE_TST_RUNTIME = REPO_ROOT / "linux-desktop/tests/tst_runtime.cpp"


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8")


def extract_brace_block(source: str, anchor_pattern: str) -> str:
    match = re.search(anchor_pattern, source, re.MULTILINE)
    if not match:
        raise AssertionError(f"Anchor not found: {anchor_pattern}")
    brace = source.index("{", match.start())
    depth = 0
    in_str: str | None = None
    escaped = False
    i = brace
    while i < len(source):
        ch = source[i]
        if in_str is not None:
            if escaped:
                escaped = False
            elif ch == "\\":
                escaped = True
            elif ch == in_str:
                in_str = None
        else:
            if ch in ('"', "'"):
                in_str = ch
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if depth == 0:
                    return source[match.start(): i + 1]
        i += 1
    raise AssertionError(f"Unclosed block for anchor: {anchor_pattern}")


class WindowsSystem35UpscalerParityTests(unittest.TestCase):
    def test_runtime_session_manager_supports_sys4_and_sys35_not_sys3(self) -> None:
        src = read_text(WIN_SESSION_MGR)
        self.assertRegex(
            src,
            r"public\s+bool\s+SupportsLiveUpscaler\s*=>\s*"
            r"Game\.Engine\s+is\s+GameEngine\.System4\s+or\s+GameEngine\.System35\s*;",
        )
        fn = extract_brace_block(src, r"public\s+Task<bool>\s+TryApplyUpscalerForGameAsync\s*\(")
        self.assertRegex(
            fn,
            r"if\s*\(\s*game\.Engine\s+is\s+not\s*\(\s*GameEngine\.System4\s+or\s+GameEngine\.System35\s*\)\s*\)",
        )
        self.assertNotIn("GameEngine.System3)", fn)
        self.assertIn("session.SupportsLiveUpscaler", fn)

    def test_runtime_control_window_generalizes_upscaler_subtitle(self) -> None:
        xaml = read_text(WIN_CONTROL_XAML)
        self.assertIn("System 4 & System 3.5", xaml)
        self.assertNotIn("Live Hot-Reload Card (System 4)", xaml)

        cs = read_text(WIN_CONTROL_CS)
        block_match = re.search(
            r"UpscalerSectionTitle\.Text\s*=.*?PopulateUpscalerCombo",
            cs,
            re.DOTALL,
        )
        self.assertIsNotNone(block_match)
        block = block_match.group(0)
        self.assertIn("_session.Game.EngineDisplayName", block)
        self.assertNotIn('"System 4 ', block)
        self.assertNotIn("for System 4", block)

    def test_game_upscaling_dialog_supports_sys35_live_notice_and_apply(self) -> None:
        src = read_text(WIN_UPSCALING_DIALOG)
        self.assertRegex(
            src,
            r"bool\s+supportsLiveUpscaler\s*=\s*game\.Engine\s+is\s+GameEngine\.System4\s+or\s+GameEngine\.System35\s*;",
        )
        self.assertIn("game.EngineDisplayName", src)
        self.assertRegex(
            src,
            r"if\s*\(\s*saved\s*&&\s*game\.Engine\s+is\s+GameEngine\.System4\s+or\s+GameEngine\.System35\s*\)",
        )
        self.assertIn("App.RefreshRuntimeControlUpscaler(instanceId)", src)
        self.assertIn("RuntimeSessionManager.Shared.TryApplyUpscalerForGameAsync", src)
        # System 3 still falls through to the next-launch notice
        self.assertIn("Applies to this instance on next launch.", src)

    def test_runtime_control_checks_cover_sys35_live_and_sys3_exclusion(self) -> None:
        src = read_text(WIN_RUNTIME_CHECKS)
        self.assertIn("s35Session.SupportsLiveUpscaler", src)
        self.assertNotIn("!s35Session.SupportsLiveUpscaler", src)
        self.assertIn("!s3Session.SupportsLiveUpscaler", src)
        self.assertIn("launch-up-s35", src)
        self.assertIn("launch-up-s3", src)
        self.assertIn("TryApplyUpscalerForGameAsync(s35UpGame", src)
        self.assertIn("TryApplyUpscalerForGameAsync(s3UpGame", src)


class WindowsSecurityHardeningTests(unittest.TestCase):
    def test_engine_launcher_open_url_and_open_in_explorer(self) -> None:
        src = read_text(WIN_ENGINE_LAUNCHER)

        resolve_fn = extract_brace_block(src, r"public\s+static\s+string\s+ResolveExplorerExecutablePath\s*\(\s*\)")
        self.assertIn("Environment.SpecialFolder.Windows", resolve_fn)
        self.assertIn('"explorer.exe"', resolve_fn)

        validate_fn = extract_brace_block(
            src, r"public\s+static\s+bool\s+TryValidateExternalUrl\s*\(\s*string\?\s+url\s*,\s*out\s+Uri\?\s+uri\s*\)"
        )
        self.assertIn("Uri.TryCreate", validate_fn)
        self.assertIn("UriKind.Absolute", validate_fn)
        self.assertIn("Uri.UriSchemeHttps", validate_fn)
        self.assertIn("Uri.UriSchemeHttp", validate_fn)

        open_url_fn = extract_brace_block(src, r"public\s+static\s+void\s+OpenUrl\s*\(\s*string\s+url\s*\)")
        self.assertIn("TryValidateExternalUrl", open_url_fn)
        self.assertIn("uri.AbsoluteUri", open_url_fn)
        self.assertIn("UseShellExecute = true", open_url_fn)
        self.assertRegex(open_url_fn, r"\busing\b.*Process\.Start")

        open_exp_fn = extract_brace_block(src, r"public\s+static\s+void\s+OpenInExplorer\s*\(\s*string\s+path\s*\)")
        self.assertIn("ResolveExplorerExecutablePath()", open_exp_fn)
        self.assertIn("UseShellExecute = false", open_exp_fn)
        self.assertIn("ArgumentList.Add(", open_exp_fn)
        self.assertNotIn("UseShellExecute = true", open_exp_fn)
        self.assertNotIn("Arguments =", open_exp_fn)
        self.assertRegex(open_exp_fn, r"\busing\b.*Process\.Start")

    def test_game_library_open_install_directory_uses_argument_list(self) -> None:
        src = read_text(WIN_GAME_LIBRARY)
        fn = extract_brace_block(src, r"public\s+static\s+bool\s+OpenInstallDirectory\s*\(\s*string\s+folderPath\s*\)")
        self.assertIn("ResolveExplorerExecutablePath()", fn)
        self.assertIn("UseShellExecute = false", fn)
        self.assertIn("ArgumentList.Add(full)", fn)
        self.assertNotIn("UseShellExecute = true", fn)
        self.assertNotIn("Arguments =", fn)
        self.assertRegex(fn, r"\busing\b.*Process\.Start")

    def test_runtime_control_client_and_window_reveal_argument_list(self) -> None:
        client_src = read_text(WIN_CONTROL_CLIENT)
        # Existing helper must remain intact for backwards compatibility.
        self.assertIn("public static string BuildExplorerRevealArguments(", client_src)
        # New ArgumentList helpers (single-path and screenshot-context overloads).
        fn_single = extract_brace_block(
            client_src, r"public\s+static\s+IReadOnlyList<string>\s+BuildExplorerRevealArgumentList\s*\(\s*string\s+path\s*\)"
        )
        self.assertIn('"/select,"', fn_single)
        fn_ctx = extract_brace_block(
            client_src,
            r"public\s+static\s+IReadOnlyList<string>\s+BuildExplorerRevealArgumentList\s*\(\s*string\?\s+dataRoot",
        )
        self.assertIn('"/select,"', fn_ctx)
        self.assertIn("ResolveScreenshotsFolderToOpen", fn_ctx)

        win_src = read_text(WIN_CONTROL_CS)
        fn_open = extract_brace_block(win_src, r"private\s+async\s+Task\s+OpenScreenshotsFolderAsync\s*\(\s*\)")
        self.assertIn("BuildExplorerRevealArgumentList", fn_open)
        self.assertIn("ResolveExplorerExecutablePath()", fn_open)
        self.assertIn("UseShellExecute = false", fn_open)
        self.assertIn("psi.ArgumentList.Add(", fn_open)
        self.assertNotIn("UseShellExecute = true", fn_open)
        self.assertNotIn("Arguments =", fn_open)
        self.assertRegex(fn_open, r"\busing\b.*Process\.Start")

    def test_no_shell_execute_explorer_anywhere_in_windows(self) -> None:
        for cs_file in (REPO_ROOT / "windows").rglob("*.cs"):
            text = read_text(cs_file)
            for m in re.finditer(r"new\s+(?:System\.Diagnostics\.)?ProcessStartInfo\s*\{[^}]*\}", text, re.DOTALL):
                snippet = m.group(0)
                if "explorer" in snippet.lower():
                    self.assertNotIn(
                        "UseShellExecute = true",
                        snippet,
                        f"Explorer launch still uses UseShellExecute=true in {cs_file}",
                    )
                    self.assertNotIn(
                        "Arguments =",
                        snippet,
                        f"Explorer launch still uses string Arguments in {cs_file}",
                    )

    def test_unit_checks_cover_url_validation_and_reveal_argument_list(self) -> None:
        src = read_text(WIN_RUNTIME_CHECKS)
        self.assertIn("EngineLauncher.TryValidateExternalUrl", src)
        self.assertIn("file:///C:/Windows/System32/calc.exe", src)
        self.assertIn("javascript:alert(1)", src)
        self.assertIn("cmd.exe", src)
        self.assertIn("RuntimeControlClient.BuildExplorerRevealArgumentList", src)


class LinuxKdeSystem35UpscalerParityTests(unittest.TestCase):
    def test_runtime_session_header_exposes_supports_live_upscaler(self) -> None:
        hdr = read_text(KDE_RUNTIME_H)
        self.assertIn("Q_PROPERTY(bool supportsLiveUpscaler READ supportsLiveUpscaler CONSTANT)", hdr)
        self.assertRegex(
            hdr,
            r"bool\s+supportsLiveUpscaler\s*\(\s*\)\s*const\s*\{\s*return\s+m_engine\s*==\s*2\s*\|\|\s*m_engine\s*==\s*1\s*;\s*\}",
        )

    def test_runtime_session_cpp_allows_sys4_and_sys35_rejects_sys3(self) -> None:
        cpp = read_text(KDE_RUNTIME_CPP)
        # Constructor initializes upscaler for engine == 2 || engine == 1
        self.assertRegex(cpp, r"m_upscaler\s*=\s*\(\(engine\s*==\s*2\s*\|\|\s*engine\s*==\s*1\)\s*&&\s*!gameDir\.isEmpty\(\)\)")
        # setActive reloads upscaler for m_engine == 2 || m_engine == 1
        set_active = extract_brace_block(cpp, r"void\s+RuntimeSession::setActive\s*\(")
        self.assertRegex(set_active, r"\(m_engine\s*==\s*2\s*\|\|\s*m_engine\s*==\s*1\)\s*&&\s*!m_gameDir\.isEmpty\(\)")
        # setUpscaler and setUpscalerMode allow 2 or 1 and reject 0
        set_up = extract_brace_block(cpp, r"void\s+RuntimeSession::setUpscaler\s*\(")
        self.assertRegex(set_up, r"if\s*\(!\(m_engine\s*==\s*2\s*\|\|\s*m_engine\s*==\s*1\)\)\s*return\s*;")
        set_up_mode = extract_brace_block(cpp, r"void\s+RuntimeSession::setUpscalerMode\s*\(")
        self.assertRegex(set_up_mode, r"if\s*\(!\(m_engine\s*==\s*2\s*\|\|\s*m_engine\s*==\s*1\)\)\s*return\s*;")

    def test_runtime_page_qml_shows_upscaler_for_sys4_and_sys35(self) -> None:
        qml = read_text(KDE_RUNTIME_QML)
        self.assertIn("readonly property bool supportsLiveUpscaler: sys4 || sys35", qml)
        self.assertRegex(
            qml,
            r'Kirigami\.Separator\s*\{[^}]*Image upscaling[^}]*visible:\s*page\.supportsLiveUpscaler',
        )
        self.assertRegex(
            qml,
            r'Kirigami\.FormData\.label:\s*I18n\.tr\("超分模式"[^)]*\)\s*\n\s*visible:\s*page\.supportsLiveUpscaler',
        )

    def test_game_detail_page_qml_forwards_sys35_live_and_localizes_notice(self) -> None:
        qml = read_text(KDE_GAME_DETAIL_QML)
        flush_fn = extract_brace_block(qml, r"function\s+flushUpscalerSave\s*\(\s*\)")
        self.assertRegex(flush_fn, r"if\s*\(\(game\.engine\s*===\s*2\s*\|\|\s*game\.engine\s*===\s*1\)\s*&&\s*page\.session\)")

        mode_fn = extract_brace_block(qml, r"function\s+setUpscalerMode\s*\(")
        self.assertRegex(mode_fn, r"if\s*\(\(game\.engine\s*===\s*2\s*\|\|\s*game\.engine\s*===\s*1\)\s*&&\s*page\.session\)")

        # Notice checks (engine === 2 || engine === 1) and keeps System 3 on next-launch notice
        self.assertIn("text: (page.game.engine === 2 || page.game.engine === 1)", qml)
        self.assertIn('page.game.engine === 2 ? "System 4" : "System 3.5"', qml)
        self.assertIn("Changes take effect on next game launch.", qml)

    def test_tst_runtime_verifies_sys4_sys35_live_and_sys3_rejected(self) -> None:
        src = read_text(KDE_TST_RUNTIME)
        handle_fn = extract_brace_block(src, r"QJsonObject\s+handle\s*\(")
        self.assertRegex(
            handle_fn,
            r'if\s*\(op\s*==\s*"setUpscaler"\s*\|\|\s*op\s*==\s*"reloadUpscaler"\)\s*\{\s*'
            r'if\s*\(m_engine\s*!=\s*2\s*&&\s*m_engine\s*!=\s*1\)\s*return',
        )

        test_fn = extract_brace_block(src, r"void\s+system4LiveUpscalerHotReload\s*\(\s*\)")
        self.assertIn("QVERIFY(s.supportsLiveUpscaler());", test_fn)
        self.assertIn("QVERIFY(s35.supportsLiveUpscaler());", test_fn)
        self.assertIn("QVERIFY(!s3.supportsLiveUpscaler());", test_fn)
        self.assertIn("eng35.upscalerSetCount == 1", test_fn)
        self.assertIn("Core::upscalerConfig(gameDir35)", test_fn)
        self.assertIn("QCOMPARE(eng3.upscalerSetCount, 0);", test_fn)
        self.assertIn("QCOMPARE(Core::upscalerConfig(gameDir3).value(\"mode\").toInt(), 0);", test_fn)


class LinuxKdeLibraryGridViewTests(unittest.TestCase):
    def test_library_page_uses_virtualized_gridview_not_cards_layout_repeater(self) -> None:
        qml = read_text(KDE_LIBRARY_QML)
        self.assertNotIn("Kirigami.CardsLayout", qml)
        self.assertNotIn("ColumnLayout {", qml)
        # Only one Repeater should remain: the category switcher in header.
        self.assertEqual(len(re.findall(r"\bRepeater\s*\{", qml)), 1)

        # Direct GridView child of Kirigami.ScrollablePage
        grid_block = extract_brace_block(qml, r"GridView\s*\{")
        self.assertIn("id: grid", grid_block)
        self.assertIn("model: LibraryView", grid_block)
        self.assertIn("Math.max(1, Math.min(8, Math.floor(Math.max(1, width) / minColW)))", grid_block)
        self.assertIn("cacheBuffer: cellHeight * 2", grid_block)

        # Delegate wraps GameCard in fixed-size Item with smallSpacing margins
        delegate_block = extract_brace_block(grid_block, r"delegate:\s*Item\s*\{")
        self.assertIn("required property int index", delegate_block)
        self.assertIn("required property var model", delegate_block)
        self.assertIn("width: grid.cellWidth", delegate_block)
        self.assertIn("height: grid.cellHeight", delegate_block)
        self.assertIn("GameCard {", delegate_block)
        self.assertIn("anchors.fill: parent", delegate_block)
        self.assertIn("anchors.margins: Kirigami.Units.smallSpacing", delegate_block)
        self.assertIn("game: delegateItem.model || ({})", delegate_block)
        # No Layout.* attached properties inside non-Layout Item delegate
        self.assertNotIn("Layout.", delegate_block)

        # PlaceholderMessage centered inside GridView and gated on grid.count === 0
        placeholder_block = extract_brace_block(grid_block, r"Kirigami\.PlaceholderMessage\s*\{")
        self.assertIn("anchors.centerIn: parent", placeholder_block)
        self.assertIn("visible: grid.count === 0", placeholder_block)
        self.assertNotIn("Layout.", placeholder_block)

    def test_library_grid_cell_height_has_ample_vertical_headroom(self) -> None:
        qml = read_text(KDE_LIBRARY_QML)
        card_qml = read_text(KDE_GAME_CARD_QML)

        m_cover = re.search(r"implicitHeight:\s*Kirigami\.Units\.gridUnit\s*\*\s*([0-9.]+)", card_qml)
        self.assertIsNotNone(m_cover)
        cover_gu = float(m_cover.group(1))

        m_cell = re.search(r"cellHeight:.*Kirigami\.Units\.gridUnit\s*\*\s*([0-9.]+)", qml)
        self.assertIsNotNone(m_cell)
        cell_gu = float(m_cell.group(1))

        # Must leave >= 9 gridUnits beyond CoverImage for Heading + badges + 2 footer actions + card padding + CJK headroom
        self.assertGreaterEqual(cell_gu - cover_gu, 9.0)
        self.assertGreaterEqual(cell_gu, 17.0)

    def test_library_grid_width_guard_math_across_edge_widths(self) -> None:
        grid_unit = 18.0
        min_col_w = grid_unit * 12.0
        cell_height = max(1, round(grid_unit * 17.5))
        cache_buffer = cell_height * 2

        self.assertGreater(cell_height, 0)
        self.assertEqual(cache_buffer, cell_height * 2)

        for width in (-50.0, 0.0, 0.5, 1.0, 100.0, 215.0, 216.0, 640.0, 1040.0, 1280.0, 1920.0, 3840.0):
            columns = max(1, min(8, math.floor(max(1.0, width) / min_col_w)))
            cell_width = max(1, math.floor(width / columns)) if width > 0 else min_col_w
            self.assertGreaterEqual(columns, 1, f"columns < 1 at width={width}")
            self.assertLessEqual(columns, 8, f"columns > 8 at width={width}")
            self.assertGreater(cell_width, 0, f"cellWidth <= 0 at width={width}")
            if width > 0 and width >= min_col_w:
                self.assertLessEqual(cell_width * columns, width, f"row overflow at width={width}")

        # 8 sample games at 1040px viewport width (1280px window minus drawer) produce 4 balanced columns
        cols_1040 = max(1, min(8, math.floor(max(1.0, 1040.0) / min_col_w)))
        self.assertEqual(cols_1040, 4)

    def test_qml_delimiters_balanced_across_modified_pages(self) -> None:
        for path in (KDE_LIBRARY_QML, KDE_RUNTIME_QML, KDE_GAME_DETAIL_QML):
            text = read_text(path)
            # Strip // single-line comments and string literals before checking brace/paren balance
            cleaned = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
            cleaned = re.sub(r"//.*", "", cleaned)
            self.assertEqual(cleaned.count("{"), cleaned.count("}"), f"Unbalanced {{}} in {path}")
            self.assertEqual(cleaned.count("("), cleaned.count(")"), f"Unbalanced () in {path}")
            self.assertEqual(cleaned.count("["), cleaned.count("]"), f"Unbalanced [] in {path}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
