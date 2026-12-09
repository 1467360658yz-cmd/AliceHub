# Experimental native macOS port

Apple Silicon macOS 13+ launcher using SwiftUI/AppKit and bundled native system3, xsystem35 and xsystem4 engines. The UI and data models are adapted from `ios/App`; upstream licenses and notices remain applicable.



## Install a prebuilt app

When a matching macOS release is available from the maintainer, download its `AliceHub-macOS-arm64.zip`, extract `AliceHub.app`, and drag it into Applications. No games are included. See the [installation guide](DEPLOYMENT.zh-CN.md) for updates and first-launch permissions. Otherwise build from source below.

## Build from source

Requirements: Xcode with the macOS SDK and command-line tools selected, Python 3 with venv/pip, XcodeGen 2.49.0 for project regeneration, network access for the pinned CMake dependencies. Intel, distribution signing and notarization are not implemented.

```sh
bash macos/build.sh
# Result: build-macos-native.noindex/Build/Products/Release/AliceHub.app
```

The first build bootstraps tools and builds engine dependencies. After the engines exist, open `macos/AliceHub.xcodeproj` in Xcode or rerun the script. `bash macos/build.sh --rebuild-engines` rebuilds the engine/dependency stage. No prebuilt engines, game files or saves are included in this contribution.

To regenerate the adapted SwiftUI pages and project:

```sh
python3 macos/Scripts/port-pages.py
# Install XcodeGen 2.49.0 first, or set XCODEGEN=/path/to/xcodegen
python3 macos/Scripts/generate-project.py
```

Changes to generated `macos/Shared` files must be expressed in the adapter scripts as well. The project is defined in `project.yml` (XcodeGen). Nineteen common Swift files compile directly from `ios/App`; the remaining 24 page/platform adapters fail on missing required markers.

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
xcrun swiftc macos/App/MacGameSessions.swift macos/App/MacGameBundle.swift macos/Tests/SessionChecks.swift -o /tmp/AliceHub-SessionChecks
/tmp/AliceHub-SessionChecks
python3 macos/Tests/run-upstream.py
```

Engine build validation lives in `cmake/macos/tests`. `test_visibility_game.py <engine> <local-game-directory> <resources-directory>` is optional and requires the tester's own game files; it uses isolated saves/configuration and dummy audio.

The original local prototype passed Release builds, local import/save and queue tests, and 20 Rance10 engine hide/suspend/resume/show cycles using isolated saves. These are historical prototype results, not evidence that every upstream revision/platform/game works. Hide/restore/exit had user-reported failures during development and remains experimental. A process-level acknowledgement test does not prove every UI focus/fullscreen/audio edge case. Do not present this as a production-ready official release.

Not yet validated: Intel, all supported games/controllers, long sessions and sleep/wake, real audio continuity, notarized distribution, and regressions on Android/iOS/Linux/Switch. System 4 modifier/controller settings are applied on launch. Full application exit stops background work. The queue conservatively defers installations while any game runs.


See [feature and operation guide](DEPLOYMENT.zh-CN.md#功能与操作) for queue controls, concurrent games and the custom hide/resume shortcut. Keep screenshots in review discussions or release attachments, not the source tree.
