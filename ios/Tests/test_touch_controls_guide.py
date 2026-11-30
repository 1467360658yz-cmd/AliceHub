"""Regression checks for the iOS multi-page animated minimalist Touch Controls Guide."""

from pathlib import Path
import re
import sys
import unittest

TESTS_DIR = Path(__file__).resolve().parent
APP = TESTS_DIR.parent / "App"
sys.path.insert(0, str(TESTS_DIR))
import test_ui_localization as ui_l10n


class TouchControlsGuideChecks(unittest.TestCase):
    def test_guide_view_uses_multipage_animations_and_covers_all_engines(self):
        src = (APP / "TouchControlsGuideView.swift").read_text(encoding="utf-8")
        for marker in (
            'case system35 = "System 3.5"',
            'case system4 = "System 4"',
            'case legacySystem3 = "System 1–3"',
            "enum TouchGestureAnimation",
            "TimelineView(.animation(",
            "accessibilityReduceMotion",
            "TabView(selection: $currentPage)",
            ".tabViewStyle(.page(indexDisplayMode: .never))",
            "case tapAndDrag",
            "case twoFingerTap",
            "case blackEdgeRight",
            "case twoFingerSwipe",
            "case threeFingerTap",
            "case longPressSkip",
            "case floatingTools",
            "case closeCorner",
        ):
            self.assertIn(marker, src)

        # Ensure copy stays ultra-concise (a couple of words max, never paragraphs)
        for field in ("action", "gesture"):
            values = re.findall(rf'{field}:\s*"([^"]+)"', src)
            self.assertTrue(values)
            for value in values:
                self.assertLessEqual(len(value), 8, f"Copy too verbose for {field}: {value!r}")

    def test_guide_avoids_ios16_plus_only_swiftui_apis(self):
        src = (APP / "TouchControlsGuideView.swift").read_text(encoding="utf-8")
        for pattern in (
            r"\bNavigationStack\b",
            r"\.scrollContentBackground\(",
            r"\.fontWeight\(",
            r"(?<!LazyV)(?<!LazyH)\bGrid\(",
            r"\bGridRow\(",
        ):
            self.assertIsNone(re.search(pattern, src), f"Forbidden iOS 16+ API matched: {pattern}")

    def test_guide_is_wired_into_settings_detail_modifier_and_runtime_gamepad(self):
        self.assertIn("TouchControlsGuideView", (APP / "HubSettingsView.swift").read_text(encoding="utf-8"))
        self.assertIn("TouchControlsGuideView", (APP / "GameDetailView.swift").read_text(encoding="utf-8"))
        self.assertIn("TouchControlsGuideView", (APP / "ModifierView.swift").read_text(encoding="utf-8"))
        self.assertIn("TouchControlsGuideView", (APP / "RuntimeGamepad.swift").read_text(encoding="utf-8"))

    def test_all_touch_guide_cjk_strings_are_localized_in_zh_ja_en(self):
        keys = set.intersection(*(ui_l10n.localized_keys(lang) for lang in ui_l10n.LANGUAGES))
        for filename in (
            "TouchControlsGuideView.swift",
            "HubSettingsView.swift",
            "GameDetailView.swift",
            "ModifierView.swift",
            "RuntimeGamepad.swift",
        ):
            path = APP / filename
            failures = list(ui_l10n.unlocalized_literals(path, path.read_text(encoding="utf-8"), keys))
            self.assertFalse(failures, "\n".join(failures))


if __name__ == "__main__":
    unittest.main()
