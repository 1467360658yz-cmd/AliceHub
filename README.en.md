<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>Open-source cross-platform native runtime &amp; launcher for AliceSoft System 1–4</strong></p>
  <p>
    <a href="https://alice.000.moe/"><img src="https://img.shields.io/badge/Website-alice.000.moe-111116.svg" alt="Website" /></a>
    <a href="https://alice.000.moe/play/"><img src="https://img.shields.io/badge/Web%20Player-alice.000.moe%2Fplay-654FF0.svg" alt="Web Player (WASM)" /></a>
    <a href="https://store.000.moe/"><img src="https://img.shields.io/badge/Store-store.000.moe-E14B86.svg" alt="Self-Hosted Store" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml"><img src="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml/badge.svg" alt="Build" /></a>
    <a href="xsystem4/COPYING"><img src="https://img.shields.io/badge/License-GPL%20v2-blue.svg" alt="License: GPL v2" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases">
      <img src="https://img.shields.io/github/downloads/TomorrowX6/AliceHub/total" alt="GitHub Downloads" />
    </a>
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
  <a href="https://trendshift.io/repositories/380483?utm_source=trendshift-badge&amp;utm_medium=badge&amp;utm_campaign=badge-trendshift-380483" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/380483/daily?language=C" alt="TomorrowX6/AliceHub | Trendshift" width="250" height="55" /></a>
  <p><a href="README.md"><strong>简体中文</strong></a> | <strong>English</strong> | <a href="README.ja.md"><strong>日本語</strong></a></p>
</div>

---

**AliceHub** is an open-source launcher and game manager for running AliceSoft **System 1–4** titles natively on **Android, iOS / iPadOS, HarmonyOS NEXT, macOS (Apple Silicon / Intel), Windows x64, Nintendo Switch, PlayStation Vita, Linux, Steam Deck, and Web browsers (WebAssembly)**. Powered by SDL2 / SDL3 and WebAssembly, it runs games natively without Wine, Winlator, or x86 translation. **No game files are included** — please supply legally obtained game files; each game page also provides official store links to support the original releases.

This project is for educational and discussion purposes only. It is independently developed by an individual and is not affiliated with the official developers. All related trademarks and copyrights belong to their respective official owners.

## Key Features

- **Native three-engine runtime**: Bundles `system3-sdl2`, `xsystem35`, and `xsystem4` with no Wine or translation layer, automatically detecting the engine and multiple launch entries.
- **10+ platforms & instant Web play**: Runs across mobile, desktop, handhelds, and browsers; the WebAssembly player adds multi-threaded streaming preload, in-game anti-stutter buffering, and mobile auto-landscape.
- **Multi-format import & flexible storage**: Supports folders, `.zip`/`.rar`/`.7z` archives, `.iso`/`.mdf` images (multi-disc merging & garbled filename repair), external folder / SD card linking, plus Android / HarmonyOS public directories and two-way storage migration.
- **Saves, Quick Saves & cloud sync**: Per-game isolated saves with **Windows PC-compatible** export · 10-slot **Quick Saves** (thumbnails + delete confirmation) · cross-platform **SMB / SFTP / WebDAV / FTP(S) / NFS** save sync (WebDAV on Switch, PS Vita & Web) · iOS Files / iCloud · one-tap All-CG save packs.
- **Non-destructive MODs & official links**: Automatic backup before overwrite for one-click install/rollback of MODs, translation patches, and uncensored patches; multi-instance folder support; built-in official store links on game pages.
- **Real-time upscaling & typography**: Hot-swappable Anime4K / AMD FSR / CAS / Lanczos upscaling (strength, vibrance & gamma tuning) · custom fonts & text encoding · UI/scrollbar scaling · per-font size, letter/line spacing, and overflow guard.
- **Live AI translation**: Real-time in-game translation with rolling prefetch, compatible with OpenAI, DeepSeek, Claude, Gemini, Ollama, and other OpenAI-compatible APIs.
- **Built-in modifiers & in-game tools**: Live value locks and searchable item/card pickers for popular titles (Rance series, Dohna Dohna, Evenicle 1/2, etc.); persistent 4-bus audio mixer · speed control & Ctrl skip · one-tap clean screenshots · long-press reorderable floating menu · Quick Restart / Quick Close.
- **Controls & system polish**: Visual virtual gamepad editor (**ABXY / BAYX** toggle & drag layout) · Bluetooth/USB controller remapping · independent Android game tasks & split-screen multi-window · high-refresh-rate library & self-hosted store auto-updates.

## Download & Repositories

Get AliceHub from the [website](https://alice.000.moe/), play directly in the [Web Player](https://alice.000.moe/play/), or download packages from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) and [self-hosted store hub](https://store.000.moe/) (development builds are available in [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)):

| Platform | Requirements | Package | Official Store / Entry |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*-arm64-v8a.apk` | [F-Droid](https://store.000.moe/#fdroid): `https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*-ios-unsigned.ipa` (unsigned) | [SideStore / AltStore](https://store.000.moe/#sidestore): `https://store.000.moe/altstore/source.json` |
| **HarmonyOS NEXT** | HarmonyOS NEXT 5.0.4+ (API 16) · `arm64-v8a` | `*-ohos-unsigned.hap` (unsigned) | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) (signing guide: [`ohos/README.md`](ohos/README.md)) |
| **macOS** | macOS 13+ · Apple Silicon (`arm64`) / Intel (`x86_64`) | `*-macos-arm64.zip` / `*-macos-x86_64.zip` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#macos) ([Intel mirror](https://store.000.moe/#macos-intel)) |
| **Windows** | Windows 10 (19041+) / 11 · x64 | `*-windows-x86_64-setup.exe` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#windows) |
| **Nintendo Switch** | Homebrew (application mode) | `*-switch.zip` (4 NROs) | [HBAS](https://store.000.moe/#hbas): `https://store.000.moe/hbas` |
| **PlayStation Vita** | HENkaku / Enso (multi-SELF VPK; System 4 needs `libshacccg.suprx`) | `*-psvita.vpk` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) (usage & build: [`cmake/vita/README.md`](cmake/vita/README.md)) |
| **Linux** (KDE desktop) | x86_64 desktop distro with Flatpak (KDE Plasma, GNOME, etc.) | `*-linux-x86_64.flatpak` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux-flatpak) |
| **Steam Deck** (gamepad UI) | Steam Deck / SteamOS & x86_64 Linux with glibc 2.35+ · gamepad UI shared with Switch | `*-steamdeck-x86_64.AppImage` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#steamdeck) |
| **Web / Browser (WASM)** | Modern desktop / mobile browsers (Chrome, Edge, Safari, Firefox) | `*-web-wasm.zip` (offline static bundle) | [Play online at `alice.000.moe/play/`](https://alice.000.moe/play/) |

- **F-Droid SHA-256 fingerprint**: `48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**: Download [`repos.json`](https://store.000.moe/hbas/repos.json) and place it at `/switch/appstore/.get/repos.json` on your SD card to install and update inside the Homebrew App Store.
- **macOS (Apple Silicon & Intel)**: Native SwiftUI/AppKit port originally contributed by [@GhotsFDS](https://github.com/GhotsFDS).

## Installation & Usage Guides

> **Online download** is disabled by default on all platforms and can be enabled in **Settings** after reading and accepting the terms. Expand your platform below for step-by-step instructions:

<details>
<summary><strong>Android Installation &amp; Usage Guide</strong></summary>

1. **Install the app**
   - **Direct APK**: Download `AliceHub-*-arm64-v8a.apk` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) and install it (allow installing unknown apps when prompted).
   - **F-Droid repository**: Add `https://store.000.moe/fdroid/repo` in F-Droid (verify the SHA-256 fingerprint above) for automatic updates.
2. **Choose storage location (optional)**
   - Open **Settings → Storage location**: app-private storage is used by default; switch to shared storage (default `Internal Storage/AliceHub`, or tap the path pill to choose a custom public storage directory) for easy access via file managers (Android 11+ requires All Files Access permission).
   - If games are already in a local folder or SD/TF card, use **Link external directory** to load them in place without copying.
3. **Import and launch games**
   - Tap the **`+`** button on the home screen (or **Local Install** on a game page) to import a folder, `.zip` / `.rar` / `.7z` archive, or `.iso` / `.mdf` image.
   - Tap **Start Game** from the game page; each detail page is organized into **Official Store**, **Local Files**, and **Game Tools** for managing saves, MODs/patches, font typography (size, letter spacing, line spacing, overflow guard), upscaling, AI translation, modifiers, and controllers.
   - Games run in an independent Android task/window, supporting Recents switching, split-screen, and freeform multi-window on supported devices.
4. **In-game controls**
   - Single-finger tap simulates left click; two-finger tap simulates right click. Open the in-game menu via the floating button or Back gesture for 10-slot Quick Saves, the 4-bus audio mixer, hot-swappable upscaling, clean screenshots, fast-forward, modifiers, virtual gamepad (**ABXY / BAYX** toggle), and Quick Close Game.

</details>

<details>
<summary><strong>iOS / iPadOS Installation &amp; Usage Guide</strong></summary>

1. **Sideload the app (choose one)**
   - **SideStore / AltStore (recommended)**: Add the source `https://store.000.moe/altstore/source.json` to install and auto-refresh.
   - **Manual signing**: Download the unsigned `AliceHub-*-ios-unsigned.ipa` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) and sign/install with Sideloadly, TrollStore, or your personal certificate.
2. **Trust the certificate on first launch**
   - When sideloading with a personal Apple ID, go to **Settings → General → VPN & Device Management** to trust the developer certificate (on iOS 16+, also enable **Developer Mode** under **Privacy & Security**).
3. **Import and launch games**
   - **Option 1**: Open AliceHub and tap **Import Game** to pick an archive or folder.
   - **Option 2**: Copy game folders into `On My iPhone/iPad → AliceHub → Games` using the Files app or macOS Finder / iTunes File Sharing.
4. **Saves and controls**
   - Saves live under `AliceHub → Saves`, supporting Files / iCloud or WebDAV sync and Windows PC-compatible export; supports touch virtual gamepads (with ABXY / BAYX toggle), Bluetooth/USB controllers, and the full in-game menu (Quick Saves, audio mixer, hot-swappable upscaling, clean screenshots, modifiers, and Quick Close Game).

</details>

<details>
<summary><strong>HarmonyOS NEXT Installation &amp; Usage Guide</strong></summary>

> Supports HarmonyOS NEXT 5.0.4 (API 16) and above (`arm64-v8a`), with 1:1 UI and interaction parity with Android. See [`ohos/README.md`](ohos/README.md) for detailed signing and build instructions.

1. **Sign and install the unsigned HAP (choose one)**
   - **Option 1 (recommended)**: Download `AliceHub-*-ohos-unsigned.hap` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest), enable **Developer Mode + USB Debugging**, sign the HAP with a community signing tool or Huawei `hap-sign-tool.jar` using your debug certificate, and install via `hdc install -r AliceHub-signed.hap`.
   - **Option 2 (developers)**: Build native libraries per [`ohos/README.md`](ohos/README.md), open `ohos/` in DevEco Studio, enable automatic signing, and run directly on your device.
2. **Import and launch games**
   - Tap **`+`** on the home screen or open a game detail page to import a local folder or `.zip` / `.rar` / `.7z` / `.tar` / `.iso` archive; System 4, System 3.5, and System 3 engines are detected automatically.
3. **In-game floating panel**
   - Tap the floating button in-game to access speed control, Ctrl skip, 10-slot Quick Saves, the 4-bus audio mixer, hot-swappable upscaling, font and scrollbar scaling, one-tap clean screenshots, live modifiers, AI translation, customizable virtual gamepad (with A/B swap and drag editing), and Quick Close Game.

</details>

<details>
<summary><strong>Windows (x64) Installation &amp; Usage Guide</strong></summary>

1. **Download and install**
   - Download `AliceHub-*-windows-x86_64-setup.exe` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) (requires Windows 10 19041+ or Windows 11 x64) and run the installer.
2. **Import and launch games**
   - Import local folders, archives, or disc images, or link existing game directories directly; supports multi-instance directories, non-destructive MODs/patches, font and text encoding settings, and WebDAV save sync.
3. **Runtime Control window**
   - Open the companion **Runtime Control** window while playing for game speed, Ctrl skip, 10-slot Quick Saves (with thumbnails), 4-bus audio mixer, hot-swappable upscaling, clean screenshots, live modifiers, virtual/physical controller mapping (Xbox ABXY / Nintendo BAYX toggle), and Quick Restart / Quick Close Game.

</details>

<details>
<summary><strong>macOS (Apple Silicon / Intel) Installation &amp; Usage Guide</strong></summary>

> Supports macOS 13+ on both Apple Silicon (`arm64`) and Intel (`x86_64`). See [macos/README.md](macos/README.md) and the [deployment guide (Chinese)](macos/DEPLOYMENT.zh-CN.md) for details.

1. **Download and install**
   - Download `AliceHub-*-macos-arm64.zip` (Apple Silicon) or `AliceHub-*-macos-x86_64.zip` (Intel) from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) (do not download the source tarball).
   - Unzip to extract `AliceHub.app`, drag it into **Applications** (`/Applications`), and launch from Applications.
2. **Allow the app on first launch**
   - Release builds are ad-hoc signed (not notarized by Apple). If macOS warns that the developer cannot be verified:
     1. Attempt to open the app once to trigger the prompt;
     2. Open the Apple menu → **System Settings → Privacy & Security → Security**;
     3. Find the AliceHub entry, click **Open Anyway**, and authenticate (no need to disable Gatekeeper or SIP).
3. **Import games & data directory**
   - Click **Import Game** to select a local folder or archive. Supports running multiple game windows simultaneously and a companion control panel for modifiers, audio mixer, and Quick Saves (**F5** / **F7** hotkeys).
   - Games, saves, and logs are stored in `~/Library/Application Support/AliceHub` by default.
4. **Updating**
   - Save your progress, quit all running games and AliceHub, extract the new release, and drag it into `/Applications` choosing **Replace** (your games and saves are preserved).

</details>

<details>
<summary><strong>Nintendo Switch (Homebrew) Installation &amp; Usage Guide</strong></summary>

1. **Install the NROs (choose one)**
   - **Manual**: Download the Switch ZIP from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) and extract **all 4 files** (`AliceHub.nro`, `system3.nro`, `xsystem35.nro`, `xsystem4.nro`) to `/switch/` on your SD card.
   - **HBAS**: Place [`repos.json`](https://store.000.moe/hbas/repos.json) at `/switch/appstore/.get/repos.json`, then install and update from the Homebrew App Store.
2. **Launch in application mode**
   - Hold **R** while launching any installed title on the Switch HOME Menu to enter the Homebrew Menu with full memory access (do not use Album / Applet mode, which lacks memory), then launch **AliceHub**.
3. **Import games**
   - Press **Y** on the home screen to open Settings and import folders or archives from the SD card;
   - Or manually copy games to `/switch/alicehub/<system3|xsystem35|xsystem4>/games/<GameName>/`.
4. **In-game shortcuts & typography**
   - Open **Font size** in Game Details to configure font scale, letter/line spacing, and overflow guard before launch;
   - Press **L + R** (**SL + SR** on a single sideways Joy-Con) to open the in-game menu (Quick Saves, audio mixer, upscaling, fast-forward, screenshots, modifiers, text scaling & typography, and Quick Close Game).

</details>

<details>
<summary><strong>PlayStation Vita (HENkaku / Enso VPK) Installation &amp; Usage Guide</strong></summary>

> Single multi-SELF VPK bundling `eboot.bin`, `xsystem4.self`, `xsystem35.self`, and `system3.self` with extended memory enabled (`ATTRIBUTE2=12`). See [`cmake/vita/README.md`](cmake/vita/README.md) for details.

1. **Install the VPK**
   - Download `AliceHub-*-psvita.vpk` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest), transfer it to `ux0:`, and install via **VitaShell** (also runs on **Vita3K**).
2. **Prerequisite plugin for System 4 titles**
   - The Hub UI, System 1–3, and System 3.5 games render via native SDL2 `VITA_GXM` and **require no extra plugins**;
   - Running **System 4.x** games (`xsystem4` / `vitaGL`) requires `ur0:data/libshacccg.suprx` installed via **ShaRKBR33D** (compiled `.gxp` shaders are automatically cached in `ux0:data/AliceHub/shader_cache/`).
3. **Import and launch games**
   - Use the built-in importer in AliceHub to browse folders, `.zip`, `.fdi`, or `.iso` files on `ux0:` / `uma0:` / `imc0:`;
   - Or manually copy game folders into `ux0:data/AliceHub/<system3|xsystem35|xsystem4>/games/<GameName>/`.
4. **Controls & shortcuts**
   - Supports D-pad / analog sticks, automatic system confirm button (○ / ✕), front touchscreen input, and the native PS Vita IME keyboard;
   - Press **L + R** in-game to open the overlay menu (10-slot Quick Saves, audio mixer, upscaling, speed, screenshots, modifiers, and Return to Hub).

</details>

<details>
<summary><strong>Linux Desktop (KDE) Installation Guide</strong></summary>

The Linux desktop edition is a native KDE Kirigami (Qt 6) client with full feature parity with Windows and macOS; see [`linux-desktop/README.md`](linux-desktop/README.md).

1. Download `AliceHub-*-linux-x86_64.flatpak` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest).
2. Install and run (the first install pulls the `org.kde.Platform//6.11` runtime from Flathub):
   ```bash
   flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
   flatpak install --user AliceHub-*-linux-x86_64.flatpak
   flatpak run org.alicehub.AliceHub
   ```
3. Shares the game library and save directory under `~/.local/share/AliceHub` with the Steam Deck edition.

</details>

<details>
<summary><strong>Steam Deck (Gamepad AppImage) Installation Guide</strong></summary>

The Steam Deck edition (formerly the "Linux AppImage") uses the gamepad-first UI shared with Switch and also runs on other x86_64 Linux distributions.

1. **Download and run the AppImage**
   - Download `AliceHub-*-steamdeck-x86_64.AppImage` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest) (named `AliceHub-*-x86_64.AppImage` in older releases; requires `x86_64` with glibc 2.35+, such as SteamOS, Ubuntu 22.04+, Debian 12+, or Arch).
   - Make it executable and launch:
     ```bash
     chmod +x AliceHub-*.AppImage
     ./AliceHub-*.AppImage
     ```
   - If FUSE is unavailable on your system, run `./AliceHub-*.AppImage --appimage-extract-and-run`.
2. **Add to Steam Game Mode**
   - In Desktop Mode, mark the AppImage as executable, right-click it, and choose **Add to Steam**; return to Game Mode to launch with Steam Input layouts.
3. **Data directory & shortcuts**
   - Games and saves are stored in `~/.local/share/AliceHub` by default (override with `ALICEHUB_DATA_DIR=/custom/path`).
   - Press **F1** on keyboard or **LB + RB** on a controller to open the in-game menu.

</details>

<details>
<summary><strong>Web / Browser (WebAssembly) Usage Guide</strong></summary>

1. **Play online (no installation)**
   - Visit [https://alice.000.moe/play/](https://alice.000.moe/play/) and select a local game folder or `.zip` archive to play System 1–4 titles directly in your browser (all game files and saves stay strictly local in OPFS / IndexedDB and are never uploaded). Optional online resources support on-demand streaming with preloading.
2. **Features**
   - Bundles Noto Sans CJK with custom font upload and text encoding selection; supports HiDPI WebGL2 scaling & upscaling, speed control, Ctrl skip, 10-slot Quick Saves, 4-bus audio mixer, modifier panel, mobile auto-landscape toggle & touch controls, physical gamepads, and ZIP save import/export.
3. **Self-hosting / offline bundle**
   - Download `AliceHub-*-web-wasm.zip` from the [latest release](https://github.com/TomorrowX6/AliceHub/releases/latest), unzip, and serve with any static HTTP server (e.g., `python3 -m http.server` or Nginx).

</details>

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

Requires a Mac (Apple Silicon or Intel), Xcode Command Line Tools, and Python 3 (installing `nasm` is recommended for Intel x86_64 JPEG SIMD); see [macos/README.md](macos/README.md):

```bash
# Defaults to host architecture; set ALICEHUB_MAC_ARCH=x86_64 to cross-build Intel on Apple Silicon
bash macos/build.sh --rebuild-engines
# Output: build-macos-native.noindex/Build/Products/Release/AliceHub.app
bash macos/package-release.sh
# Output: build-macos-release/
```

### Windows x64 Installer

Requires MSYS2 UCRT64 (CMake, Ninja, GCC, SDL2 dependencies), .NET 8 SDK (WinUI 3), and Inno Setup (see the `windows` job in `.github/workflows/build.yml`):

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

Uses the official `vitasdk/vitasdk` Docker image to cross-compile all 4 SELFs and package a single VPK; see [cmake/vita/README.md](cmake/vita/README.md):

```bash
docker run --rm -v "$PWD:/src" -w /src vitasdk/vitasdk bash -c \
  'apt-get update && apt-get install -y --no-install-recommends python3-pil flex bison && bash cmake/vita/build-vpk.sh'
# Output: AliceHub-<sha>-psvita.vpk
```

### Linux Desktop (KDE)

See [`linux-desktop/README.md`](linux-desktop/README.md) (Qt 6.11 + KF6 Kirigami, minimum 6.8, CMake build; Flatpak manifest at `linux-desktop/packaging/org.alicehub.AliceHub.yml`).

### Steam Deck AppImage

Requires Linux (Ubuntu 22.04+ / Debian 12+, glibc 2.35+), CMake 3.18+, Ninja, Python 3 (with Pillow), and SDL2 / SDL2_mixer / FreeType / libarchive / libcurl / libsndfile / libxml2 / OpenGL ES development libraries:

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
# Output: dist-web/ and AliceHub-<sha>-web-wasm.zip (automatically cross-compiles WASM dependencies)
```

</details>

## Credits & License

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x core engine and format parsers
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — Early System 1–3 runtime
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x (`xsystem35`) engine
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Original Android port framework
- And every project contributor and sponsor:
<p align="center">
<a href="https://github.com/TomorrowX6/AliceHub/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=TomorrowX6/AliceHub&max=100&columns=12&anon=0" alt="Contributors" />
</a>
</p>

<p align="center">
  <a href="https://sponsors.000.moe/sponsors.svg">
    <img src="https://sponsors.000.moe/sponsors.svg" alt="Sponsors" />
  </a>
</p>

Licensed under [GNU GPL-2.0](xsystem4/COPYING) (see also [xsystem35/COPYING](xsystem35/COPYING)).

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub?ref=badge_large)

## Star History

<a href="https://www.star-history.com/?repos=tomorrowx6%2Falicehub&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=dark&legend=top-left" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=light&legend=top-left" />
    <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&legend=top-left" />
  </picture>
</a>
