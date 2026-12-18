<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>Native cross-platform launcher for AliceSoft System 1–4</strong></p>
  <p>
    <a href="https://alice.000.moe/"><img src="https://img.shields.io/badge/Website-alice.000.moe-111116.svg" alt="Website" /></a>
    <a href="https://alice.000.moe/play/"><img src="https://img.shields.io/badge/Web%20Player-alice.000.moe%2Fplay-654FF0.svg" alt="Web Player (WASM)" /></a>
    <a href="https://store.000.moe/"><img src="https://img.shields.io/badge/Store-store.000.moe-E14B86.svg" alt="Self-Hosted Store" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml"><img src="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml/badge.svg" alt="Build" /></a>
    <a href="xsystem4/COPYING"><img src="https://img.shields.io/badge/License-GPL%20v2-blue.svg" alt="License: GPL v2" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/github/downloads/TomorrowX6/AliceHub/total" alt="GitHub Downloads" /></a>
    <br />
    <a href="https://t.me/alicehub_xyz"><img src="https://img.shields.io/badge/Telegram-%40alicehub__xyz-26A5E4.svg?logo=telegram&logoColor=white" alt="Telegram: @alicehub_xyz" /></a>
    <a href="https://discord.gg/YfSPQUaAZB"><img src="https://img.shields.io/badge/Discord-Join-5865F2.svg?logo=discord&logoColor=white" alt="Discord" /></a>
    <br />
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-Android%20%28arm64--v8a%29-3DDC84.svg" alt="Android arm64-v8a" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-iOS%2015%2B-007AFF.svg" alt="iOS 15+" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-HarmonyOS%20NEXT%20%28API%2016%2B%29-0A59F7.svg" alt="HarmonyOS NEXT API 16+ arm64-v8a" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-macOS%2013%2B%20%28arm64%20%7C%20x86__64%29-000000.svg" alt="macOS 13+ Apple Silicon & Intel" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-Windows%20%28x64%20EXE%29-0078D4.svg" alt="Windows x64 EXE" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-Nintendo%20Switch-E60012.svg" alt="Nintendo Switch homebrew" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-PlayStation%20Vita%20%28VPK%29-003791.svg" alt="PlayStation Vita VPK" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-Linux%20%28KDE%20Flatpak%29-FCC624.svg" alt="Linux x86_64 Flatpak (KDE desktop)" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-Steam%20Deck%20%28AppImage%29-1A9FFF.svg" alt="Steam Deck x86_64 AppImage" /></a>
    <a href="https://alice.000.moe/play/"><img src="https://img.shields.io/badge/Platform-Web%20%28WASM%29-654FF0.svg" alt="WebAssembly Browser" /></a>
  </p>
  <p><a href="README.md"><strong>简体中文</strong></a> | <strong>English</strong> | <a href="README.ja.md"><strong>日本語</strong></a></p>
</div>

---

**AliceHub** is an open-source launcher and game manager for running AliceSoft **System 1–4** titles natively on **Android, iOS / iPadOS, HarmonyOS NEXT, macOS (Apple Silicon & Intel), Windows x64, Nintendo Switch (homebrew), PlayStation Vita (VPK), Linux, Steam Deck, and Web browsers (WebAssembly)** via SDL2 / SDL3 / WASM — no Wine, Winlator, or x86 translation. **No game files are included**; please use files you legally own, and check the built-in official store links on each game page to support the developers.

## Download & Self-Hosted Repositories

Download from the [website](https://alice.000.moe/), play directly in the [Web Player](https://alice.000.moe/play/), or grab packages from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) and [self-hosted store hub](https://store.000.moe/) (nightly artifacts in [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)):

| Platform | Requirements | Direct Download | Self-Hosted Store / Entry |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*-arm64-v8a.apk` (ready to install) | [F-Droid](https://store.000.moe/#fdroid): `https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*-ios-unsigned.ipa` (unsigned; sign & sideload) | [SideStore / AltStore](https://store.000.moe/#sidestore): `https://store.000.moe/altstore/source.json` |
| **HarmonyOS NEXT** | HarmonyOS NEXT 5.0.4+ (API 16) · `arm64-v8a` | `*-ohos-unsigned.hap` (unsigned; sign & install) | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) (see [`ohos/README.md`](ohos/README.md)) |
| **macOS** | macOS 13+ · Apple Silicon (`arm64`) / Intel (`x86_64`) | `*-macos-arm64.zip` / `*-macos-x86_64.zip` (drag `AliceHub.app` to `/Applications`) | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#macos) ([Intel mirror](https://store.000.moe/#macos-intel)) |
| **Windows** | Windows 10 (19041+) / 11 · x64 | `*-windows-x86_64-setup.exe` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#windows) |
| **Nintendo Switch** | Homebrew (app mode recommended) | `*-switch.zip` (extract 4 NROs to `/switch/`) | [HBAS](https://store.000.moe/#hbas): `https://store.000.moe/hbas` ([`repos.json`](https://store.000.moe/hbas/repos.json)) |
| **PlayStation Vita** | HENkaku / Enso (multi-SELF VPK; System 4 needs `libshacccg.suprx`) | `*-psvita.vpk` (install via VitaShell) | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) (see [`cmake/vita/README.md`](cmake/vita/README.md)) |
| **Linux** (KDE desktop) | Any x86_64 desktop distro with Flatpak (KDE Plasma, GNOME, …) | `*-linux-x86_64.flatpak` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux-flatpak) |
| **Steam Deck** (gamepad) | Steam Deck / SteamOS and x86_64 Linux with glibc 2.35+ · gamepad UI shared with Switch | `*-steamdeck-x86_64.AppImage` (portable single-file) | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#steamdeck) |
| **Web (WASM)** | Modern desktop / mobile browsers (Chrome, Edge, Safari, Firefox) | `*-web-wasm.zip` (offline static bundle) | [Play online at `alice.000.moe/play/`](https://alice.000.moe/play/) |

- **F-Droid SHA-256 fingerprint**: `48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**: Place [`repos.json`](https://store.000.moe/hbas/repos.json) at `/switch/appstore/.get/repos.json` on your SD card, or add the repo URL to your existing file.
- **macOS (Apple Silicon & Intel)**: Native SwiftUI/AppKit port originally contributed by [@GhotsFDS](https://github.com/GhotsFDS). See [build notes](macos/README.md) and the [deployment guide (Chinese)](macos/DEPLOYMENT.zh-CN.md).

## Highlights

- **Three native engines**: Bundles `system3-sdl2` (early System 1–3), `xsystem35` (System 3.5–3.9), and `xsystem4` (System 4.x) with automatic engine and INI entry detection (`AliceStart.CHS`, `AliceStart2.ini`, `AliceStart.ini`, `System40.ini`).
- **Multi-format local import**: Import folders, `.zip` / `.rar` / `.7z` archives, and `.iso` / `.mdf` disc images with multi-disc merging, filename encoding repair, and external directory / SD card linking.
- **PC-compatible saves, Quick Saves & cloud sync**: Isolated per-game saves with **Windows PC-compatible** export, 10-slot **Quick Saves** with thumbnails, multi-platform **WebDAV sync**, and All-CG save packs; iOS also supports Files / iCloud sync.
- **Non-destructive MODs, patches & typography**: Install and cleanly revert mods or translation/uncensored patches with automatic backups, plus multi-instance directories, custom fonts, UI/scrollbar scaling, and per-font size / letter spacing / line spacing / overflow guard settings on Android.
- **Real-time upscaling, audio mixer & AI translation**: Hot-swappable shaders (Anime4K, AMD FSR, CAS, Lanczos, and more) with strength/vibrance/gamma tuning; independent 4-bus audio mixer (Master / BGM / Voice / SE) persisted across sessions; built-in live AI translation supporting OpenAI, DeepSeek, Claude, Gemini, and Ollama-compatible endpoints.
- **Touch, controller & runtime tools**: Visual virtual-gamepad editor with **ABXY / BAYX** layout toggle, Bluetooth/USB controller mapping, clean one-tap screenshots, in-game modifiers, Quick Restart / Quick Close Game, and three-group game detail pages with direct official store links.

## Quick Start

- **Android**: Install the APK, tap the **`+`** FAB (or a catalog entry) to import a game, and tap **Start Game**. Storage can be switched between app-private and shared (`Internal Storage → AliceHub`) in Settings.
- **iOS / iPadOS**: Sideload the IPA with SideStore, AltStore, or Sideloadly, then import games in-app or copy game folders into `AliceHub → Games` via Files.
- **HarmonyOS NEXT**: Sign `AliceHub-*-ohos-unsigned.hap` with a personal debug certificate and install via `hdc install -r` (or run from DevEco Studio; see [`ohos/README.md`](ohos/README.md)), then import local folders or archives.
- **Windows**: Run `AliceHub-*-windows-x86_64-setup.exe`, import or link a game folder, and use the companion Runtime Control window during play.
- **macOS**: Extract `AliceHub.app` to `/Applications`, allow it once in **System Settings → Privacy & Security**, and import games directly.
- **Nintendo Switch**: Copy `AliceHub.nro`, `system3.nro`, `xsystem35.nro`, and `xsystem4.nro` to `/switch/`, launch **AliceHub** in application mode, and press **Y** to import from SD card (or place games under `/switch/alicehub/<system3|xsystem35|xsystem4>/games/<game>/`). Press **L + R** in-game (**SL + SR** on a sideways Joy-Con) for the menu.
- **PlayStation Vita**: Install `AliceHub-*-psvita.vpk` via VitaShell (for System 4 titles, install `ur0:data/libshacccg.suprx` via ShaRKBR33D; see [`cmake/vita/README.md`](cmake/vita/README.md)). Import games from `ux0:` / `uma0:` / `imc0:` inside AliceHub or copy them to `ux0:data/AliceHub/<system3|xsystem35|xsystem4>/games/<game>/`, and press **L + R** in-game for the menu.
- **Linux (KDE desktop)**: Native Kirigami (Qt 6) desktop client (see [`linux-desktop/README.md`](linux-desktop/README.md)). Install with `flatpak install --user AliceHub-*-linux-x86_64.flatpak` and run `flatpak run org.alicehub.AliceHub`.
- **Steam Deck** (formerly the "Linux AppImage"): Run `chmod +x AliceHub-*-steamdeck-x86_64.AppImage && ./AliceHub-*-steamdeck-x86_64.AppImage`. Data is stored in `~/.local/share/AliceHub` by default (override via `ALICEHUB_DATA_DIR`). Press **F1** or **LB + RB** in-game for the menu.
- **Web (WASM)**: Visit [alice.000.moe/play/](https://alice.000.moe/play/) and drop a local game folder or `.zip` archive to play completely locally in your browser (or self-host `AliceHub-*-web-wasm.zip`).

> **Online download** is disabled by default on all platforms and can be enabled in Settings after accepting the terms.

<details>
<summary><strong>Build from Source (All Platforms)</strong></summary>

### Android APK

Requires JDK 17, Android SDK (API 34), Android NDK, CMake 3.22+, and Ninja:

```bash
export ANDROID_SDK_ROOT=/path/to/android-sdk
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/YOUR_NDK_VERSION"
./build-shared-libs.sh
(cd project && ./gradlew assembleRelease)
# Output: project/app/build/outputs/apk/release/app-release.apk
```

### iOS IPA / Simulator

Requires macOS and Xcode (CI uses Xcode 26); see [ios/README.md](ios/README.md):

```bash
brew install cmake ninja autoconf automake libtool bison flex pkgconf xcodegen
ios/build-app.sh ipa  # ios/build/AliceHub.ipa (unsigned)
ios/build-app.sh sim  # arm64 simulator app
```

### HarmonyOS NEXT HAP

Requires HarmonyOS Command Line Tools (6.0.1.251), Ninja, and Python 3; see [ohos/README.md](ohos/README.md):

```bash
python3 scripts/generate_ohos_catalog.py --sync
./ohos/build-native.sh
(cd ohos && ohpm install --all && hvigorw assembleHap --mode module -p product=default -p buildMode=release --no-daemon)
# Output: ohos/entry/build/default/outputs/default/entry-default-unsigned.hap
```

### macOS App

Requires a Mac (Apple Silicon or Intel), Xcode Command Line Tools, and Python 3 (optionally `nasm` for x86_64 JPEG SIMD); see [macos/README.md](macos/README.md):

```bash
# Defaults to host arch; set ALICEHUB_MAC_ARCH=x86_64 to cross-build Intel on Apple Silicon
bash macos/build.sh --rebuild-engines
bash macos/package-release.sh
```

### Windows x64 Installer

Requires MSYS2 UCRT64 (CMake, Ninja, GCC, SDL2 deps), .NET 8 SDK (WinUI 3), and Inno Setup (see the `windows` job in `.github/workflows/build.yml`):

```bash
cmake -G Ninja -S cmake/windows -B build-windows -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows --parallel
dotnet publish windows/AliceHub.WinUI/AliceHub.WinUI.csproj -c Release -r win-x64 -p:Platform=x64 -o build-windows/winui-publish
./cmake/windows/package-portable.sh build-windows - build-windows/portable-stage build-windows/winui-publish
```

### Nintendo Switch NRO

Requires devkitPro / devkitA64 (CI uses `devkitpro/devkita64`); see [cmake/switch/hub/README.md](cmake/switch/hub/README.md):

```bash
export PATH="$DEVKITPRO/portlibs/switch/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
aarch64-none-elf-cmake -G Ninja -S cmake/switch -B build-switch -DCMAKE_BUILD_TYPE=Release
cmake --build build-switch --parallel 2
# Output: build-switch/artifacts/*.nro
```

### PlayStation Vita VPK

Uses the official `vitasdk/vitasdk` Docker image to cross-compile all 4 SELFs and pack a single `.vpk`; see [cmake/vita/README.md](cmake/vita/README.md):

```bash
docker run --rm -v "$PWD:/src" -w /src vitasdk/vitasdk bash -c \
  'apt-get update && apt-get install -y --no-install-recommends python3-pil flex bison && bash cmake/vita/build-vpk.sh'
# Output: AliceHub-<sha>-psvita.vpk
```

### Linux desktop (KDE)

See [`linux-desktop/README.md`](linux-desktop/README.md) (Qt 6.11 + KF6 Kirigami; min Qt 6.8, CMake; Flatpak manifest in `linux-desktop/packaging/`).

### Steam Deck AppImage

Requires Linux (Ubuntu 22.04+ / Debian 12+ recommended for glibc 2.35+ and Steam Deck compatibility), CMake 3.18+, Ninja, Python 3 (with Pillow), and SDL2 / SDL2_mixer / FreeType / libarchive / libcurl / libsndfile / libxml2 / OpenGL ES development libraries:

```bash
cmake -G Ninja -S cmake/linux -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel
./cmake/linux/build-appimage.sh build-linux AliceHub-steamdeck-x86_64.AppImage
# Output: AliceHub-steamdeck-x86_64.AppImage
```

### Web / WebAssembly (WASM)

Requires Emscripten SDK (CI uses `emsdk 7.0.5`), CMake, Ninja, and Node.js:

```bash
source /path/to/emsdk/emsdk_env.sh
bash cmake/wasm/build.sh --package
# Output: dist-web/ and AliceHub-<sha>-web-wasm.zip (builds WASM deps automatically)
```

</details>

## Credits & License

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x core engine and format parsers
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — Early System 1–3 runtime
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x (`xsystem35`) engine
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Original Android port framework

Licensed under [GNU GPL-2.0](xsystem4/COPYING) (see also [xsystem35/COPYING](xsystem35/COPYING)).

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub?ref=badge_large)
