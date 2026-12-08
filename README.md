<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>AliceSoft System 1–4 多平台原生启动器</strong></p>
  <p>
    <a href="https://alice.000.moe/"><img src="https://img.shields.io/badge/Website-alice.000.moe-111116.svg" alt="Website" /></a>
    <a href="https://store.000.moe/"><img src="https://img.shields.io/badge/Store-store.000.moe-E14B86.svg" alt="Self-Hosted Store" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml"><img src="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml/badge.svg" alt="Build" /></a>
    <a href="xsystem4/COPYING"><img src="https://img.shields.io/badge/License-GPL%20v2-blue.svg" alt="License: GPL v2" /></a>
    <img src="https://img.shields.io/badge/QQ%20%E4%BA%A4%E6%B5%81%E7%BE%A4-383917628-12B7F5.svg" alt="QQ 交流群: 383917628" />
    <a href="https://t.me/alicehub_xyz"><img src="https://img.shields.io/badge/Telegram-%40alicehub__xyz-26A5E4.svg?logo=telegram&logoColor=white" alt="Telegram: @alicehub_xyz" /></a>
    <a href="https://discord.gg/YfSPQUaAZB"><img src="https://img.shields.io/badge/Discord-Join-5865F2.svg?logo=discord&logoColor=white" alt="Discord" /></a>
    <br />
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Android%20%28arm64--v8a%29-3DDC84.svg" alt="Android arm64-v8a" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-iOS%2015%2B-007AFF.svg" alt="iOS 15+" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Nintendo%20Switch-E60012.svg" alt="Nintendo Switch homebrew" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Linux%20%28x86__64%20AppImage%29-FCC624.svg" alt="Linux x86_64 AppImage" /></a>
  </p>
  <p><strong>简体中文</strong> | <a href="README.en.md"><strong>English</strong></a> | <a href="README.ja.md"><strong>日本語</strong></a></p>
</div>

---

**AliceHub** 是在 **Android、iOS / iPadOS、Nintendo Switch（Homebrew）与 Linux（含 Steam Deck）** 上原生运行 AliceSoft **System 1–4** 游戏的开源启动器与管理工具。基于 SDL2 原生运行，无需 Wine、Winlator 或 x86 转译。**不包含任何游戏本体**，请自行准备有权使用的游戏文件。

## 下载与自建软件源

前往 [官网](https://alice.000.moe/)、[最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 或 [自建源主页](https://store.000.moe/) 获取安装包（开发构建见 [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)）：

| 平台 | 系统要求 | 安装包 | 官方自建源 |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*.apk` 直接安装 | [F-Droid](https://store.000.moe/#fdroid)：`https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*.ipa`（未签名，需自签侧载） | [SideStore / AltStore](https://store.000.moe/#sidestore)：`https://store.000.moe/altstore/source.json` |
| **Nintendo Switch** | Homebrew（建议应用模式） | `*.zip`（解压 4 个 NRO 至 `/switch/`） | [HBAS](https://store.000.moe/#hbas)：`https://store.000.moe/hbas`（[`repos.json`](https://store.000.moe/hbas/repos.json)） |
| **Linux** | Ubuntu 22.04+ / Debian 12+ / Arch / Fedora / Steam Deck · `x86_64`（glibc 2.35+） | `*.AppImage`（便携单文件直接运行） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux) |

- **F-Droid 源 SHA-256 指纹**：`48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**：将 [`repos.json`](https://store.000.moe/hbas/repos.json) 放至 SD 卡 `/switch/appstore/.get/repos.json`，或在现有配置中加入上述仓库地址。

## macOS 实验版（Apple Silicon）

macOS 原生移植正在 [PR #247](https://github.com/TomorrowX6/AliceHub/pull/247) 中审查，**尚非上游正式支持平台**。需要 Apple Silicon（arm64）与 macOS 13 或更新版本；不支持 Intel。

- **完整应用下载**：[AliceHub-macOS-arm64.zip](https://github.com/GhotsFDS/AliceHub/releases/download/macos-experimental-0.6.4-r1/AliceHub-macOS-arm64.zip)，内含已构建好的 `.app` 和三个引擎，**无需 Xcode、Python 或自行编译**，不包含游戏本体。源码 ZIP 和 GitHub 的 `Source code` 供开发者使用。
- **首次安装**：在 Finder 的“下载”中双击 ZIP → 将解压得到的 `AliceHub.app` 拖进侧边栏“应用程序”（`/Applications`）→ 从“应用程序”打开 → 导入自己的游戏。Finder 隐藏后缀时可能只显示 `AliceHub`。这是 ZIP 包，不是 DMG。
- **覆盖更新**：先保存并退出所有游戏、完全退出 AliceHub → 解压新版 ZIP → 拖入“应用程序”并选择“替换” → 重新打开。不要“保留两者”或同时运行下载目录里的副本。需要回滚时先保留旧版 ZIP。
- **发布来源**：[贡献者预发布页面](https://github.com/GhotsFDS/AliceHub/releases/tag/macos-experimental-0.6.4-r1)提供完整应用、源码、建置资讯与 SHA-256 校验文件；属于贡献者 fork，并非作者官方 Release。
- **数据**：游戏、存档、下载缓存及日志默认保存在 `~/Library/Application Support/AliceHub`，替换 `.app` 不会替换该目录。升级前建议备份存档。
- **功能**：原生 SwiftUI/AppKit 界面、下载队列及进度、多游戏管理、MOD/补丁/存档页面和中文支持。隐藏/暂停/恢复仍为实验性。
- **签名状态**：本预览包仅 ad-hoc 签名，未经 Apple Developer ID 签名和公证，不保证能像正式公证应用一样直接打开。若因未公证被阻止，确认来源后可在“系统设置 → 隐私与安全性 → 仍要打开”中单独允许 AliceHub；[详细步骤](macos/DEPLOYMENT.zh-CN.md#首次打开受系统限制)。不需要关闭系统安全保护。

完整的构建、打包、安装、更新、发布与回滚流程见 [macOS 部署说明](macos/DEPLOYMENT.zh-CN.md)，技术说明见 [macos/README.md](macos/README.md)。

### macOS 实机界面

以下为 2026-12-08 在 Mac 上运行原生应用的实际窗口截图，界面语言为繁体中文，便于没有 Mac 的维护者查看。截图中的游戏与安装状态来自本地测试环境，不代表安装包附带游戏，也不代表全部功能已通过验证。

**游戏库：** 搜索、引擎筛选、安装状态与主窗口下载队列入口。

![macOS 原生游戏库](macos/docs/screenshots/library.jpg)

**游戏详情：** 启动入口、文字编码及下载、存档管理入口。

![macOS 原生游戏详情](macos/docs/screenshots/game-details.jpg)


## 核心特性

- **三引擎原生支持**：内置 `system3-sdl2`（早期 System 1–3）、`xsystem35`（System 3.5–3.9）与 `xsystem4`（System 4.x），根据游戏目录自动识别引擎。
- **多格式本地导入**：支持文件夹、`.zip` / `.rar` / `.7z` 压缩包与 `.iso` / `.mdf` 光盘镜像，支持多碟合并与文件名编码修复。
- **存档互通与同步**：按游戏隔离存档并支持备份/恢复，可自动导出 **Windows PC 兼容存档**；iOS 支持通过「文件」/ iCloud 同步。
- **MOD 与补丁管理**：无损安装汉化补丁与 MOD，覆盖前自动备份原文件并支持一键还原；支持 System 4 单游戏启动入口切换与多实例目录。
- **触控与手柄**：支持自定义虚拟按键布局与蓝牙/USB 实体手柄映射，内置局内菜单（快进、截图、实时修改、PartsEngine 字体与滚动条缩放）。

## 快速上手

- **Android**：安装 APK → 点击右上角菜单导入游戏（或选择目录条目）→ 开始游戏。可在设置中切换应用专用目录或共享目录（`内部存储 → AliceHub`）。
- **iOS / iPadOS**：使用 SideStore、AltStore 或 Sideloadly 签名侧载 IPA → 通过 **导入游戏** 或「文件」App 复制到 `AliceHub → Games` 即可启动。
- **Nintendo Switch**：将 `AliceHub.nro`、`system3.nro`、`xsystem35.nro`、`xsystem4.nro` 一并放入 `/switch/`，以应用模式打开 **AliceHub**，按 **Y** 进入设置导入本地游戏，或手动放至 `/switch/alicehub/<system3|xsystem35|xsystem4>/games/<游戏>/`。游戏中按 **L + R**（横握 Joy-Con 为 **SL + SR**）打开局内菜单。
- **Linux（含 Steam Deck）**：下载 `AliceHub-*.AppImage` 后执行 `chmod +x AliceHub-*.AppImage && ./AliceHub-*.AppImage` 即可运行。数据与游戏目录默认位于 `~/.local/share/AliceHub`（可通过环境变量 `ALICEHUB_DATA_DIR` 自定义）。游戏中按 **F1** 或手柄 **LB + RB** 打开局内菜单。

> 各端**在线下载**功能默认关闭，可在设置中阅读并同意使用条款后开启。

<details>
<summary><strong>从源码构建（Android / iOS / Nintendo Switch / Linux / macOS 实验版）</strong></summary>

### Android APK

需要 JDK 17、Android SDK（API 34）、NDK、CMake 3.22+ 与 Ninja：

```bash
export ANDROID_SDK_ROOT=/path/to/android-sdk
export ANDROID_NDK_HOME="$ANDROID_SDK_ROOT/ndk/YOUR_NDK_VERSION"
./build-shared-libs.sh
(cd project && ./gradlew assembleRelease)
# 输出：project/app/build/outputs/apk/release/app-release.apk
```

### iOS IPA / 模拟器

需要 macOS 与 Xcode（CI 使用 Xcode 26），详见 [ios/README.md](ios/README.md)：

```bash
brew install cmake ninja autoconf automake libtool bison flex pkgconf xcodegen
ios/build-app.sh ipa  # ios/build/AliceHub.ipa（未签名）
ios/build-app.sh sim  # arm64 模拟器应用
```

### macOS App（实验版）

在 Apple Silicon Mac 上安装 Xcode、命令行工具和 Python 3 后执行：

```bash
bash macos/build.sh --rebuild-engines
# 输出：build-macos-native.noindex/Build/Products/Release/AliceHub.app
bash macos/package-release.sh
# 输出：build-macos-release/ 下的应用 ZIP、源码 ZIP 和校验文件
```

详细条件与验证步骤见 [macOS 部署说明](macos/DEPLOYMENT.zh-CN.md)。

### Nintendo Switch NRO

需要 devkitPro / devkitA64 环境（CI 使用 `devkitpro/devkita64`），详见 [cmake/switch/hub/README.md](cmake/switch/hub/README.md)：

```bash
export PATH="$DEVKITPRO/portlibs/switch/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
aarch64-none-elf-cmake -G Ninja -S cmake/switch -B build-switch -DCMAKE_BUILD_TYPE=Release
cmake --build build-switch --parallel 2
# 输出：build-switch/artifacts/*.nro
```

### Linux AppImage

需要 Linux（推荐 Ubuntu 22.04+ / Debian 12+，以兼容 glibc 2.35+ 与 Steam Deck）、CMake 3.18+、Ninja、Python 3（含 Pillow）及 SDL2 / SDL2_mixer / FreeType / libarchive / libcurl / libsndfile / libxml2 / OpenGL ES 开发库：

```bash
cmake -G Ninja -S cmake/linux -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel
./cmake/linux/build-appimage.sh build-linux AliceHub-x86_64.AppImage
# 输出：AliceHub-x86_64.AppImage
```

</details>

## 致谢与许可

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x 引擎与格式解析库
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — 早期 System 1–3 运行引擎
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x（xsystem35）引擎
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Android 移植基础框架

基于 [GNU GPL-2.0](xsystem4/COPYING) 协议开源（另见 [xsystem35/COPYING](xsystem35/COPYING)）。

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub?ref=badge_large)

## Star History

<a href="https://www.star-history.com/?repos=tomorrowx6%2Falicehub&type=date&legend=top-left">
 <picture>
   <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=dark&legend=top-left" />
   <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&legend=top-left" />
   <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&legend=top-left" />
 </picture>
</a>
