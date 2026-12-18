<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>AliceSoft System 1–4 マルチプラットフォーム実行環境</strong></p>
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
  <p><a href="README.md"><strong>简体中文</strong></a> | <a href="README.en.md"><strong>English</strong></a> | <strong>日本語</strong></p>
</div>

---

**AliceHub** は、アリスソフトの **System 1–4** 作品を **Android・iOS / iPadOS・HarmonyOS NEXT・macOS（Apple Silicon / Intel）・Windows x64・Nintendo Switch（Homebrew）・PlayStation Vita（VPK）・Linux・Steam Deck・ブラウザ（WebAssembly）** でネイティブ実行・管理するオープンソースランチャーです。SDL2 / SDL3 / WebAssembly で動作し、Wine・Winlator・x86 変換は不要です。**ゲームデータは含まれません**。利用権のあるゲームファイルをご用意ください（各作品ページに公式ストアへのリンクも備えています）。

## ダウンロード・公式セルフホストストア

[公式サイト](https://alice.000.moe/)・[Web プレイヤー](https://alice.000.moe/play/)・[最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)・[セルフホストストア](https://store.000.moe/) から入手できます（最新コミットのビルドは [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)）：

| プラットフォーム | 動作環境 | 直接ダウンロード | 公式セルフホスト源 / 入口 |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*-arm64-v8a.apk`（そのまま導入） | [F-Droid](https://store.000.moe/#fdroid)：`https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*-ios-unsigned.ipa`（未署名・要サイドロード） | [SideStore / AltStore](https://store.000.moe/#sidestore)：`https://store.000.moe/altstore/source.json` |
| **HarmonyOS NEXT** | HarmonyOS NEXT 5.0.4+ (API 16) · `arm64-v8a` | `*-ohos-unsigned.hap`（未署名・要署名導入） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest)（手順は [`ohos/README.md`](ohos/README.md)） |
| **macOS** | macOS 13+ · Apple Silicon (`arm64`) / Intel (`x86_64`) | `*-macos-arm64.zip` / `*-macos-x86_64.zip`（展開して `/Applications` へ） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#macos)（[Intel ミラー](https://store.000.moe/#macos-intel)） |
| **Windows** | Windows 10 (19041+) / 11 · x64 | `*-windows-x86_64-setup.exe` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#windows) |
| **Nintendo Switch** | Homebrew（アプリモード推奨） | `*-switch.zip`（4つの NRO を `/switch/` へ） | [HBAS](https://store.000.moe/#hbas)：`https://store.000.moe/hbas`（[`repos.json`](https://store.000.moe/hbas/repos.json)） |
| **PlayStation Vita** | HENkaku / Enso（単一マルチ SELF VPK・System 4 は `libshacccg.suprx` が必要） | `*-psvita.vpk`（VitaShell で導入） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest)（詳細は [`cmake/vita/README.md`](cmake/vita/README.md)） |
| **Linux**（KDE デスクトップ版） | Flatpak が使える x86_64 デスクトップ（KDE Plasma / GNOME など） | `*-linux-x86_64.flatpak` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux-flatpak) |
| **Steam Deck**（ゲームパッド版） | Steam Deck / SteamOS および glibc 2.35+ の x86_64 Linux・Switch 版と同じ UI | `*-steamdeck-x86_64.AppImage`（単一ファイルで直接実行） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#steamdeck) |
| **Web / ブラウザ（WASM）** | モダンブラウザ（Chrome / Edge / Safari / Firefox） | `*-web-wasm.zip`（オフライン静的パック） | [ブラウザですぐ遊ぶ `alice.000.moe/play/`](https://alice.000.moe/play/) |

- **F-Droid SHA-256 フィンガープリント**：`48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**：[`repos.json`](https://store.000.moe/hbas/repos.json) を SD カードの `/switch/appstore/.get/repos.json` へ配置するか、既存ファイルへリポジトリを追加してください。
- **macOS（Apple Silicon / Intel）**：[@GhotsFDS](https://github.com/GhotsFDS) によるネイティブ SwiftUI/AppKit 移植です。詳細は[ビルド説明](macos/README.md)と[デプロイ手順（中国語）](macos/DEPLOYMENT.zh-CN.md)を参照してください。

## 主な機能

- **3つのネイティブエンジン**：`system3-sdl2`（System 1–3）・`xsystem35`（System 3.5–3.9）・`xsystem4`（System 4.x）を内蔵し、エンジンと起動 INI（`AliceStart.CHS` / `AliceStart2.ini` / `AliceStart.ini` / `System40.ini`）を自動判別。
- **多形式ローカル導入**：フォルダ、`.zip` / `.rar` / `.7z`、`.iso` / `.mdf` ディスクイメージに対応（複数ディスク統合・文字化け修復・外部フォルダ/SD 関連付け対応）。
- **PC 互換セーブ・クイックセーブ・クラウド同期**：作品別セーブ管理と **Windows PC 互換形式**出力に加え、サムネイル付き 10 スロットの**クイックセーブ**、マルチプラットフォーム **WebDAV 同期**、全 CG セーブ導入に対応。iOS は「ファイル」/ iCloud 同期にも対応。
- **非破壊 MOD・パッチ・フォント調整**：自動バックアップ付きで MOD や翻訳パッチを導入・復元可能。複数インスタンス管理、カスタムフォント、UI/スクロールバー拡大に対応し、Android 版ではフォントごとのサイズ・字間・行間・はみ出し防止調整も可能です。
- **超解像・独立オーディオミキサー・AI リアルタイム翻訳**：Anime4K / AMD FSR / CAS / Lanczos 等の超解像フィルタをプレイ中にリアルタイム切替可能。マスター / BGM / ボイス / SE の 4 系統独立ミキサーや、OpenAI / DeepSeek / Claude / Gemini / Ollama 互換 API によるリアルタイム翻訳を搭載。
- **タッチ・コントローラー・ゲーム内メニュー**：仮想パッド編集（**ABXY / BAYX** 配列切替対応）、Bluetooth/USB コントローラー割り当て、ワンタップのクリーン撮影、チート/修飾子、クイック再起動・クイック終了、3グループ構成のゲーム管理画面を備えています。

## クイックスタート

- **Android**：APK を導入し、右下の **`+`** ボタン（またはカタログ）からゲームを取り込んで起動します。設定でアプリ専用／共有フォルダ（`内部ストレージ → AliceHub`）を切り替えられます。
- **iOS / iPadOS**：SideStore・AltStore・Sideloadly 等で署名してサイドロードし、アプリ内インポートまたは「ファイル」アプリで `AliceHub → Games` へ配置して起動します。
- **HarmonyOS NEXT**：`AliceHub-*-ohos-unsigned.hap` を個人デバッグ証明書で署名して `hdc install -r` で導入（または DevEco Studio から直接実行、詳細は [`ohos/README.md`](ohos/README.md)）し、ローカルフォルダやアーカイブを取り込みます。
- **Windows**：`AliceHub-*-windows-x86_64-setup.exe` をインストールしてゲームを導入・関連付けます。プレイ中はランタイムコントロールウィンドウから各種設定を操作できます。
- **macOS**：`AliceHub.app` を `/Applications` にコピーし、初回のみ「システム設定 → プライバシーとセキュリティ」から許可して起動します。
- **Nintendo Switch**：`AliceHub.nro`・`system3.nro`・`xsystem35.nro`・`xsystem4.nro` を SD カードの `/switch/` に配置し、アプリモードで **AliceHub** を起動。**Y** で設定からローカル取り込み、または `/switch/alicehub/<system3|xsystem35|xsystem4>/games/<ゲーム>/` へ配置します。プレイ中は **L + R**（Joy-Con 横持ち時は **SL + SR**）でメニューを開けます。
- **PlayStation Vita**：`AliceHub-*-psvita.vpk` を VitaShell で導入します（System 4 作品は ShaRKBR33D で `ur0:data/libshacccg.suprx` の導入が必要、詳細は [`cmake/vita/README.md`](cmake/vita/README.md)）。アプリ内インポート（`ux0:` / `uma0:` / `imc0:`）または `ux0:data/AliceHub/<system3|xsystem35|xsystem4>/games/<ゲーム>/` へ配置し、プレイ中は **L + R** でメニューを開けます。
- **Linux（KDE デスクトップ版）**：Kirigami（Qt 6）ネイティブクライアント（[`linux-desktop/README.md`](linux-desktop/README.md)）。`flatpak install --user AliceHub-*-linux-x86_64.flatpak` で導入し、`flatpak run org.alicehub.AliceHub` で起動します。
- **Steam Deck**（旧「Linux AppImage」）：`chmod +x AliceHub-*-steamdeck-x86_64.AppImage && ./AliceHub-*-steamdeck-x86_64.AppImage` で起動します。データは既定で `~/.local/share/AliceHub`（環境変数 `ALICEHUB_DATA_DIR` で変更可能）。プレイ中は **F1** または **LB + RB** でメニューを開けます。
- **Web（WASM）**：[alice.000.moe/play/](https://alice.000.moe/play/) を開き、ローカルのゲームフォルダまたは `.zip` を選択するだけでブラウザ内ローカル実行できます（セルフホスト用 `AliceHub-*-web-wasm.zip` も配布）。

> 各プラットフォームとも**オンラインダウンロード**は初期状態で無効です。設定で規約に同意してから有効化できます。

<details>
<summary><strong>ソースからのビルド（全プラットフォーム）</strong></summary>

### Android APK

JDK 17・Android SDK（API 34）・NDK・CMake 3.22+・Ninja が必要です：

```bash
export ANDROID_SDK_ROOT=/path/to/android-sdk
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/YOUR_NDK_VERSION"
./build-shared-libs.sh
(cd project && ./gradlew assembleRelease)
# 出力：project/app/build/outputs/apk/release/app-release.apk
```

### iOS IPA / シミュレータ

macOS と Xcode（CI は Xcode 26）が必要です。詳細は [ios/README.md](ios/README.md)：

```bash
brew install cmake ninja autoconf automake libtool bison flex pkgconf xcodegen
ios/build-app.sh ipa  # ios/build/AliceHub.ipa（未署名）
ios/build-app.sh sim  # arm64 シミュレータ用アプリ
```

### HarmonyOS NEXT HAP

HarmonyOS Command Line Tools（6.0.1.251）・Ninja・Python 3 が必要です。詳細は [ohos/README.md](ohos/README.md)：

```bash
python3 scripts/generate_ohos_catalog.py --sync
./ohos/build-native.sh
(cd ohos && ohpm install --all && hvigorw assembleHap --mode module -p product=default -p buildMode=release --no-daemon)
# 出力：ohos/entry/build/default/outputs/default/entry-default-unsigned.hap
```

### macOS App

Mac（Apple Silicon または Intel）・Xcode Command Line Tools・Python 3（Intel 版ビルド時は `nasm` 推奨）が必要です。詳細は [macos/README.md](macos/README.md)：

```bash
# ホストアーキテクチャ向けにビルド（Apple Silicon 上で Intel 版をクロスビルドする場合は ALICEHUB_MAC_ARCH=x86_64）
bash macos/build.sh --rebuild-engines
bash macos/package-release.sh
```

### Windows x64 インストーラー

MSYS2 UCRT64（CMake / Ninja / GCC / SDL2 依存）・.NET 8 SDK（WinUI 3）・Inno Setup が必要です（詳細は `.github/workflows/build.yml` の `windows` ジョブを参照）：

```bash
cmake -G Ninja -S cmake/windows -B build-windows -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows --parallel
dotnet publish windows/AliceHub.WinUI/AliceHub.WinUI.csproj -c Release -r win-x64 -p:Platform=x64 -o build-windows/winui-publish
./cmake/windows/package-portable.sh build-windows - build-windows/portable-stage build-windows/winui-publish
```

### Nintendo Switch NRO

devkitPro / devkitA64 環境（CI は `devkitpro/devkita64`）が必要です。詳細は [cmake/switch/hub/README.md](cmake/switch/hub/README.md)：

```bash
export PATH="$DEVKITPRO/portlibs/switch/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
aarch64-none-elf-cmake -G Ninja -S cmake/switch -B build-switch -DCMAKE_BUILD_TYPE=Release
cmake --build build-switch --parallel 2
# 出力：build-switch/artifacts/*.nro
```

### PlayStation Vita VPK

公式 `vitasdk/vitasdk` Docker イメージで 4 つの SELF をクロスコンパイルして単一 `.vpk` を生成します。詳細は [cmake/vita/README.md](cmake/vita/README.md)：

```bash
docker run --rm -v "$PWD:/src" -w /src vitasdk/vitasdk bash -c \
  'apt-get update && apt-get install -y --no-install-recommends python3-pil flex bison && bash cmake/vita/build-vpk.sh'
# 出力：AliceHub-<sha>-psvita.vpk
```

### Linux デスクトップ版（KDE）

[`linux-desktop/README.md`](linux-desktop/README.md) を参照（Qt 6.11 + KF6 Kirigami（最低 6.8）、CMake、Flatpak マニフェストは `linux-desktop/packaging/`）。

### Steam Deck AppImage

Linux（glibc 2.35+・Steam Deck 互換のため Ubuntu 22.04+ / Debian 12+ 推奨）・CMake 3.18+・Ninja・Python 3（Pillow 含む）・SDL2 / SDL2_mixer / FreeType / libarchive / libcurl / libsndfile / libxml2 / OpenGL ES の開発ライブラリが必要です：

```bash
cmake -G Ninja -S cmake/linux -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel
./cmake/linux/build-appimage.sh build-linux AliceHub-steamdeck-x86_64.AppImage
# 出力：AliceHub-steamdeck-x86_64.AppImage
```

### Web / WebAssembly（WASM）

Emscripten SDK（CI は `emsdk 7.0.5`）・CMake・Ninja・Node.js が必要です：

```bash
source /path/to/emsdk/emsdk_env.sh
bash cmake/wasm/build.sh --package
# 出力：dist-web/ および AliceHub-<sha>-web-wasm.zip（WASM 依存ライブラリも自動でクロスビルドされます）
```

</details>

## 謝辞とライセンス

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x コアエンジン・パーサー
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — 初期 System 1–3 ランタイム
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x（`xsystem35`）エンジン
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Android 移植基盤フレームワーク

[GNU GPL-2.0](xsystem4/COPYING) のもとで公開されています（あわせて [xsystem35/COPYING](xsystem35/COPYING) も参照）。

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub?ref=badge_large)
