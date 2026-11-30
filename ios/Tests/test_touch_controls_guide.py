"""Regression checks for the iOS built-in Touch Controls Guide UI & localization."""

from pathlib import Path
import sys
import unittest

TESTS_DIR = Path(__file__).resolve().parent
APP = TESTS_DIR.parent / "App"
sys.path.insert(0, str(TESTS_DIR))
import test_ui_localization as ui_l10n


class TouchControlsGuideChecks(unittest.TestCase):
    def test_guide_view_covers_all_engines_and_right_click_methods(self):
        src = (APP / "TouchControlsGuideView.swift").read_text(encoding="utf-8")
        for marker in (
            'case system35 = "System 3.5"',
            'case system4 = "System 4"',
            'case legacySystem3 = "System 1–3"',
            '"双指点击（支持双手）"',
            '"点击画面外黑边"',
            '"三指点击"',
            '"双指上下滑动"',
            '"鼠标右键 / 取消 / 返回"',
            '"鼠标左键 / 移动光标"',
        ):
            self.assertIn(marker, src)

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
