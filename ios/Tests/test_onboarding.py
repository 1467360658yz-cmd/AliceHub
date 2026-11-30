"""Structural, asset, localization, and iOS 15 compatibility checks for iOS onboarding."""

from pathlib import Path
import re
import struct
import unittest

from ios.Tests import test_ui_localization as localization

ROOT = Path(__file__).resolve().parents[2]
IOS = ROOT / "ios"
APP = IOS / "App"


class OnboardingChecks(unittest.TestCase):
    def test_project_bundles_launcher_icon_for_welcome_animation(self):
        project_yml = (IOS / "project.yml").read_text(encoding="utf-8")
        icon_ref = "../project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png"
        self.assertIn(icon_ref, project_yml)
        icon_path = (IOS / icon_ref).resolve()
        self.assertTrue(icon_path.is_file(), f"Missing welcome icon asset: {icon_path}")
        raw = icon_path.read_bytes()
        self.assertEqual(raw[:8], b"\x89PNG\r\n\x1a\n")
        width, height, bit_depth, color_type = struct.unpack(">IIBB", raw[16:26])
        self.assertEqual((width, height), (256, 256))
        self.assertEqual(bit_depth, 8)
        self.assertEqual(color_type, 6)  # RGBA with transparency

    def test_app_entry_wires_onboarding_and_persists_online_install_key(self):
        app_swift = (APP / "AliceHubApp.swift").read_text(encoding="utf-8")
        state_swift = (APP / "OnboardingState.swift").read_text(encoding="utf-8")
        mod_catalog = (APP / "ModCatalog.swift").read_text(encoding="utf-8")

        self.assertIn("OnboardingView", app_swift)
        self.assertIn("OnboardingSettings.complete", app_swift)
        self.assertIn("OnboardingSettings.completeKey", app_swift)

        state_key = re.search(r'onlineInstallStorageKey\s*=\s*"([^"]+)"', state_swift)
        catalog_key = re.search(
            r'enum OnlineInstall\s*\{[^}]*storageKey\s*=\s*"([^"]+)"', mod_catalog, re.DOTALL
        )
        self.assertIsNotNone(state_key)
        self.assertIsNotNone(catalog_key)
        self.assertEqual(state_key.group(1), catalog_key.group(1))

    def test_onboarding_swift_files_are_localized_across_all_languages(self):
        keys = set.intersection(*(localization.localized_keys(lang) for lang in localization.LANGUAGES))
        for filename in ("OnboardingState.swift", "OnboardingView.swift", "AliceHubApp.swift", "LauncherView.swift", "HubSettingsView.swift", "SaveSync.swift"):
            path = APP / filename
            failures = list(localization.unlocalized_literals(path, path.read_text(encoding="utf-8"), keys))
            self.assertEqual(failures, [], f"{filename} has unlocalized UI strings:\n" + "\n".join(failures))

    def test_localizable_strings_have_no_duplicate_keys_or_syntax_errors(self):
        entry_re = re.compile(r'^"((?:[^"\\]|\\.)*)"\s*=\s*"((?:[^"\\]|\\.)*)";\s*$')
        for lang in localization.LANGUAGES:
            path = APP / f"{lang}.lproj" / "Localizable.strings"
            seen = set()
            for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
                stripped = line.strip()
                if not stripped or stripped.startswith(("//", "/*")):
                    continue
                match = entry_re.match(stripped)
                self.assertIsNotNone(match, f"{lang}.lproj/Localizable.strings:{lineno} malformed: {stripped[:80]}")
                key = match.group(1)
                self.assertNotIn(key, seen, f"{lang}.lproj/Localizable.strings:{lineno} duplicate key: {key!r}")
                seen.add(key)

    def test_onboarding_avoids_ios16_plus_only_swiftui_apis(self):
        forbidden = (
            "NavigationStack",
            ".scrollContentBackground(",
            "ContentUnavailableView",
            ".sensoryFeedback(",
            ".symbolEffect(",
            "UnevenRoundedRectangle",
        )
        for filename in ("OnboardingState.swift", "OnboardingView.swift"):
            source = (APP / filename).read_text(encoding="utf-8")
            for token in forbidden:
                self.assertNotIn(token, source, f"{filename} uses iOS 16+ API {token!r} without availability guard")
            # Guard against iOS 17+ two-argument .onChange(of:) { old, new in }
            self.assertIsNone(
                re.search(r"\.onChange\(of:[^)]+\)\s*\{\s*[^,\n]+,\s*[^}\n]+\bin\b", source),
                f"{filename} uses iOS 17+ two-argument .onChange closure",
            )

    def test_library_checks_runner_includes_onboarding_sources(self):
        runner = (IOS / "Tests" / "run-library-checks.sh").read_text(encoding="utf-8")
        self.assertIn("ios/App/OnboardingState.swift", runner)
        self.assertIn("ios/Tests/OnboardingChecks.swift", runner)

    def test_onboarding_uses_transactional_sync_replace_and_conflict_notice(self):
        view_swift = (APP / "OnboardingView.swift").read_text(encoding="utf-8")
        settings_swift = (APP / "HubSettingsView.swift").read_text(encoding="utf-8")
        save_sync = (APP / "SaveSync.swift").read_text(encoding="utf-8")
        self.assertIn("SaveSyncFolder.replaceAndSyncAll(", view_swift)
        self.assertIn("SaveSyncFolder.captureBookmark(", view_swift)
        self.assertIn(".fileImporter(", view_swift)
        self.assertIn("SaveSyncFolder.replaceAndSyncAll(", settings_swift)
        self.assertIn("SaveSyncFolder.captureBookmark(", settings_swift)
        self.assertIn(".fileImporter(", settings_swift)
        self.assertIn("exportAllSavesZip(", settings_swift)
        self.assertIn("importAllSavesZip(", settings_swift)
        self.assertIn("OnboardingSyncNotice.warning(", view_swift)
        self.assertIn("func replaceAndSyncAll(", save_sync)
        self.assertIn("restore(previous)", save_sync)
        self.assertIn(".minimalBookmark", save_sync)
        # Keep scroll padding inside minHeight so fitting pages do not overflow vertically on small iPhones.
        self.assertLess(
            view_swift.index(".padding(.vertical, 20)"),
            view_swift.index("minHeight: proxy.size.height"),
        )


if __name__ == "__main__":
    unittest.main()
