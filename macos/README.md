# Experimental native macOS port

Apple Silicon (`arm64`) and Intel (`x86_64`) macOS 13+ launcher using SwiftUI/AppKit and bundled native system3, xsystem35 and xsystem4 engines. The UI and data models are adapted from `ios/App`; upstream licenses and notices remain applicable.

[中文安装、构建、打包和发布流程](DEPLOYMENT.zh-CN.md) · [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)

## Install a prebuilt CI artifact

Download the latest `AliceHub-macos-arm64` (Apple Silicon) or `AliceHub-macos-x86_64` (Intel) artifact from [Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) or [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml), extract `AliceHub.app`, drag the app into **Applications**, and launch it from Applications. Xcode, Python and a separate engine download are not required. The ZIP includes all three engines but no games.

For updates, save and close every game, quit AliceHub, then drag the new app into Applications and choose **Replace**, not Keep Both. Retain an older ZIP if you need rollback. User data lives separately in `~/Library/Application Support/AliceHub`. The preview is ad-hoc signed and not notarized, so macOS may block first launch; after verifying the source, use System Settings → Privacy & Security → Open Anyway for this app. See the [Chinese guide](DEPLOYMENT.zh-CN.md#首次打开受系统限制) for the exact steps and exceptions.

## In-game modifier

Open **Modifier** in the game's title bar, press **⌘⇧M** while the game is focused, or use the sliders button beside the running game in AliceHub. The original game-specific panels are reused, including locks, cheats, character/resource edits and restart. System 4 also offers Ctrl skip, game speed and live display scaling. Each game has an isolated control channel; paused/exited games cannot silently retarget another game.

See the [feature parity audit](FEATURE_PARITY.zh-CN.md) for supported scope, validation and remaining Android/iOS differences. This experimental port does **not** yet have full platform-wide feature parity.

## Build from source

Requirements: Xcode with the macOS SDK and command-line tools selected, Python 3 with venv/pip, network access for the pinned CMake dependencies (optionally `nasm` for x86_64 JPEG SIMD). Distribution signing and notarization are not implemented.

```sh
bash macos/build.sh
# Cross-build Intel on Apple Silicon (or run natively on an Intel Mac):
# ALICEHUB_MAC_ARCH=x86_64 bash macos/build.sh --rebuild-engines
# Result: build-macos-native.noindex/Build/Products/Release/AliceHub.app
```

The first build bootstraps tools and builds engine dependencies. After the engines exist, open `macos/AliceHub.xcodeproj` in Xcode or rerun the script. `bash macos/build.sh --rebuild-engines` rebuilds the engine/dependency stage. No prebuilt engines, game files or saves are included in this contribution.

To regenerate the adapted SwiftUI pages and project:

```sh
python3 macos/Scripts/port-pages.py
# XcodeGen 2.49.0 required; alternatively set XCODEGEN=/path/to/xcodegen
python3 macos/Scripts/generate-project.py
```

Changes to generated `macos/Shared` files must be expressed in the adapter scripts as well. XcodeGen 2.49.0 generates the project from `project.yml`. Nineteen common files are compiled directly from `ios/App`; 24 adapted files use checked platform transformations. Run `python3 macos/Tests/test_adapters.py` to verify generation.

## Features

- Original library/detail/settings, local import, save management, MOD and patch pages adapted for macOS; shared upstream online catalog clients and opt-in terms flow.
- Persistent serial download/install queue with per-file concurrency, pause/resume/cancel/retry and byte/percentage progress. Closing a detail page does not cancel its task. The app must remain running; restarting leaves unfinished jobs paused.
- Stable Application Support data root, legacy data discovery and install-in-place script. `bash macos/install.sh <built.app>` updates `/Applications/AliceHub.app` after it exits, retaining user data and a previous-app backup.
- Independent game processes with per-game stop controls and shared-save collision prevention; a horizontal running-game strip.
- Traditional Chinese localization and explicit selected-language propagation into sheets.
- Experimental configurable global hide/pause/restore shortcut, default Control+Option+Command+H. Child engines acknowledge visibility changes before process suspension; restore waits for acknowledgement. Downloads continue. The main app remains active to handle restoration.

## Data and privacy

Normal root: `~/Library/Application Support/AliceHub` (Games, Saves, Downloads, Logs). `ALICEHUB_TEST_DATA_DIR` is reserved for isolated tests. Application updates do not replace games or saves. Do not include these directories or game artwork screenshots in contributions. The source refers to existing upstream catalog services; this port does not operate a new resource server.

## Validation and limits

```sh
bash macos/Tests/run.sh
bash macos/Tests/run-queue.sh
xcrun swiftc ios/App/HubLanguage.swift macos/App/MacLocalization.swift macos/App/MacGameSessions.swift macos/App/MacGameBundle.swift macos/Tests/SessionChecks.swift -o /tmp/AliceHub-SessionChecks
/tmp/AliceHub-SessionChecks
python3 macos/Tests/run-upstream.py
```

For local audio regression testing, run `python3 macos/Tests/test_audio_resume.py` after building the patched SDL dependencies. It uses a real macOS output device with silent buffers, verifies callbacks stop while hidden and resume after three process-suspension cycles, and does not access games or saves. This verifies callback recovery, not audible output quality or sleep/wake/device-switch behavior.

Engine build validation lives in `cmake/macos/tests`. `test_visibility_game.py <engine> <local-game-directory> <resources-directory>` is optional and requires the tester's own game files; it uses isolated saves/configuration and dummy audio.

The original local prototype passed Release builds, local import/save and queue tests, and 20 Rance10 engine hide/suspend/resume/show cycles using isolated saves. These are historical prototype results, not evidence that every upstream revision/platform/game works. Hide/restore/exit had user-reported failures during development and remains experimental. A process-level acknowledgement test does not prove every UI focus/fullscreen/audio edge case. Do not present this as a production-ready official release.

Not yet validated: real Intel hardware (CI builds and tests x86_64 binaries via Rosetta 2 on macos-15), all supported games/controllers, long sessions and sleep/wake, real audio continuity, notarized distribution, and regressions on Android/iOS/Linux/Switch. System 4 modifier/controller settings are applied on launch. Full application exit stops background work. The queue conservatively defers installations while any game runs.

## Contribution snapshot validation (2026-12-08)

Rebased on upstream `8ca824cffa7a5ba4d68ae54cb656beb675d68008` and regenerated shared pages. Release Xcode build, native import/save checks, queue checks, session checks, and local HTTP online-game/MOD fixture suites passed. The Xcode build reused locally compiled engine/dependency binaries from the earlier prototype; this does not constitute a fresh full engine rebuild of the latest upstream revision. The HTTP fixture suites exercise upstream installer sources. Interactive UI/fullscreen/real-audio validation of the rebased snapshot remains pending.

See [feature and operation guide](DEPLOYMENT.zh-CN.md#功能与操作) for the shared game/MOD/patch queue, pause vs cancel, concurrent game sessions, and custom hide/resume shortcut.
