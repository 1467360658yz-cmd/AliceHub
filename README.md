<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>开源跨平台 AliceSoft System 1–4 游戏原生运行环境</strong></p>
  <p>
    <a href="https://alice.000.moe/"><img src="https://img.shields.io/badge/Website-alice.000.moe-111116.svg" alt="Website" /></a>
    <a href="https://store.000.moe/"><img src="https://img.shields.io/badge/Store-store.000.moe-E14B86.svg" alt="Self-Hosted Store" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml"><img src="https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml/badge.svg" alt="Build" /></a>
    <a href="xsystem4/COPYING"><img src="https://img.shields.io/badge/License-GPL%20v2-blue.svg" alt="License: GPL v2" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases">
      <img src="https://img.shields.io/github/downloads/TomorrowX6/AliceHub/total" alt="GitHub Downloads" />
    </a>
    <br />
    <img src="https://img.shields.io/badge/QQ%20%E4%BA%A4%E6%B5%81%E7%BE%A4-383917628-12B7F5.svg" alt="QQ 交流群: 383917628" />
    <a href="https://t.me/alicehub_xyz"><img src="https://img.shields.io/badge/Telegram-%40alicehub__xyz-26A5E4.svg?logo=telegram&logoColor=white" alt="Telegram: @alicehub_xyz" /></a>
    <a href="https://discord.gg/YfSPQUaAZB"><img src="https://img.shields.io/badge/Discord-Join-5865F2.svg?logo=discord&logoColor=white" alt="Discord" /></a>
    <br />
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Android%20%28arm64--v8a%29-3DDC84.svg" alt="Android arm64-v8a" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-iOS%2015%2B-007AFF.svg" alt="iOS 15+" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-macOS%2013%2B%20%28arm64%29-000000.svg" alt="macOS 13+ Apple Silicon" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases/latest"><img src="https://img.shields.io/badge/Platform-Windows%20%28x64%20EXE%29-0078D4.svg" alt="Windows x64 EXE" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Nintendo%20Switch-E60012.svg" alt="Nintendo Switch homebrew" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Linux%20%28KDE%20Flatpak%29-FCC624.svg" alt="Linux x86_64 Flatpak (KDE desktop)" /></a>
    <a href="https://github.com/TomorrowX6/AliceHub/releases"><img src="https://img.shields.io/badge/Platform-Steam%20Deck%20%28AppImage%29-1A9FFF.svg" alt="Steam Deck x86_64 AppImage" /></a>
  </p>
  <a href="https://trendshift.io/repositories/380483?utm_source=trendshift-badge&amp;utm_medium=badge&amp;utm_campaign=badge-trendshift-380483" target="_blank" rel="noopener noreferrer"><img src="https://trendshift.io/api/badge/trendshift/repositories/380483/daily?language=C" alt="TomorrowX6/AliceHub | Trendshift" width="250" height="55" /></a>
  <p><strong>简体中文</strong> | <a href="README.en.md"><strong>English</strong></a> | <a href="README.ja.md"><strong>日本語</strong></a></p>
</div>

---

**AliceHub** 是在 **Android、iOS / iPadOS、macOS（Apple Silicon）、Windows x64、Nintendo Switch、Linux 与 Steam Deck** 上原生运行 AliceSoft **System 1–4** 作品的开源启动器。基于 SDL2 原生执行，无需 Wine、Winlator 或 x86 转译。**应用不包含任何游戏本体**，请自行准备合法取得的游戏文件。

## 核心特性

- **三引擎自动识别**：内置 `system3-sdl2`（System 1–3）、`xsystem35`（System 3.5–3.9）与 `xsystem4`（System 4.x），导入后自动匹配引擎。
- **多格式导入与外置目录**：支持文件夹、`.zip` / `.rar` / `.7z` 压缩包与 `.iso` / `.mdf` 镜像，自动多碟合并与乱码文件名修复；支持关联外置目录或 SD 卡。
- **PC 兼容存档管理**：按游戏隔离存档，支持备份还原与 **Windows PC 兼容格式**导出；iOS 支持「文件」/ iCloud 同步。
- **无损 MOD 与补丁**：覆盖前自动备份原文件，支持一键卸载还原；支持 System 4 多启动入口切换、多实例目录与自定义字体。
- **触控、手柄与局内工具**：内置可视化虚拟按键编辑器、蓝牙/USB 手柄映射及局内菜单（快进、截图、修改器、界面与文字缩放）。

## 下载与软件源

前往 [官网](https://alice.000.moe/)、[最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 或 [自建软件源](https://store.000.moe/) 下载（开发版见 [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)）：

| 平台 | 系统要求 | 安装包 | 官方软件源 |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*.apk` | [F-Droid](https://store.000.moe/#fdroid)：`https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*.ipa`（未签名） | [SideStore / AltStore](https://store.000.moe/#sidestore)：`https://store.000.moe/altstore/source.json` |
| **macOS** | macOS 13+ · Apple Silicon (`arm64`) | `*-macos-arm64.zip` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#macos) |
| **Nintendo Switch** | Homebrew（应用模式） | `*.zip`（4 个 NRO） | [HBAS](https://store.000.moe/#hbas)：`https://store.000.moe/hbas` |
| **Windows** | Windows 10 (19041+) / 11 · x64 | `*-windows-x86_64-setup.exe` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#windows) |
| **Linux**（KDE 桌面版） | 带 Flatpak 的 x86_64 桌面发行版（KDE Plasma / GNOME 等） | `*-linux-x86_64.flatpak` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux-flatpak) |
| **Steam Deck**（手柄版） | Steam Deck / SteamOS 及 glibc 2.35+ 的 x86_64 Linux · 手柄界面（与 Switch 版相同） | `*-steamdeck-x86_64.AppImage` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#steamdeck) |

- **F-Droid SHA-256 指纹**：`48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**：下载 [`repos.json`](https://store.000.moe/hbas/repos.json) 放至 SD 卡 `/switch/appstore/.get/repos.json` 即可在商店内安装与更新。

## 安装与使用教程

> 各端**在线下载**默认关闭，可在「设置」中阅读并同意使用条款后开启。点击下方对应平台展开详细步骤：

<details>
<summary><strong>Android 详细安装教程</strong></summary>

1. **安装应用**
   - **直接安装**：在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*.apk` 安装（需允许安装未知来源应用）。
   - **F-Droid 源更新**：在 F-Droid 中添加仓库 `https://store.000.moe/fdroid/repo`（核对上方 SHA-256 指纹）即可自动接收更新。
2. **选择存储方式（可选）**
   - 打开「设置 → 存储位置」：默认使用应用私有目录；切换为共享目录（`内部存储/AliceHub`）后方便用文件管理器管理游戏与存档（Android 11+ 需授予「所有文件访问权限」）。
   - 如游戏已在本地文件夹或 TF 卡中，可直接通过「关联外置目录」加载，无需重复复制。
3. **导入并启动游戏**
   - 点击主页右上角菜单 → **导入游戏**，支持直接选择文件夹、`.zip` / `.rar` / `.7z` 压缩包或 `.iso` / `.mdf` 镜像。
   - 导入完成后在游戏详情页点击 **开始游戏**；详情页还可管理存档、安装/卸载 MOD 与补丁、切换字体或编码。
4. **局内操作**
   - 单指点击模拟左键、双指点击模拟右键；通过局内悬浮球或系统返回键可打开菜单（快进、修改器、虚拟手柄与按键映射）。

</details>

<details>
<summary><strong>iOS / iPadOS 详细安装教程</strong></summary>

1. **侧载安装（二选一）**
   - **SideStore / AltStore（推荐）**：添加软件源 `https://store.000.moe/altstore/source.json` 后直接安装并自动续签。
   - **自签工具**：在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载未签名 `AliceHub-*.ipa`，使用 Sideloadly、巨魔商店（TrollStore）或个人证书签名安装。
2. **首次信任证书**
   - 使用个人 Apple ID 侧载时，前往系统「设置 → 通用 → VPN 与设备管理」信任对应开发者证书（iOS 16+ 需在「隐私与安全性」开启开发者模式）。
3. **导入并启动游戏**
   - 方式一：打开 AliceHub，点击 **导入游戏** 选择压缩包或文件夹。
   - 方式二：通过系统「文件」App 或电脑 iTunes / Finder 文件共享，将游戏文件夹复制到 `我的 iPhone/iPad → AliceHub → Games`。
4. **存档与操作**
   - 存档位于 `AliceHub → Saves`，支持通过「文件」/ iCloud 备份或导出 PC 兼容存档；支持触控、外接蓝牙/USB 手柄与局内菜单。

</details>

<details>
<summary><strong>macOS（Apple Silicon）详细安装教程</strong></summary>

> 仅支持 Apple Silicon（`arm64`）与 macOS 13+，暂不支持 Intel Mac。详细说明见 [macOS 部署文档](macos/DEPLOYMENT.zh-CN.md) 与 [macos/README.md](macos/README.md)。

1. **下载与安装**
   - 前往 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-macos-arm64.zip`（勿下载源码包）。
   - 双击解压得到 `AliceHub.app`，拖入 Finder 侧边栏的 **应用程序**（`/Applications`），并从「应用程序」启动。
2. **处理首次打开拦截**
   - 发布包采用 ad-hoc 签名（未经 Apple 公证）。若提示「无法验证开发者」：
     1. 先尝试打开一次触发系统拦截提示；
     2. 打开苹果菜单 → **系统设置 → 隐私与安全性 → 安全性**；
     3. 找到 AliceHub 条目，点击 **仍要打开** 并输入密码确认（无需关闭 Gatekeeper 或 SIP）。
3. **导入游戏与数据目录**
   - 打开应用后点击 **导入游戏** 选择本地目录或压缩包即可启动，支持多游戏窗口同时运行。
   - 游戏、存档与日志默认位于 `~/Library/Application Support/AliceHub`。
4. **更新版本**
   - 保存进度并完全退出所有游戏及 AliceHub，解压新版后拖入 `/Applications` 选择 **替换**（用户数据与存档不会丢失）。

</details>

<details>
<summary><strong>Nintendo Switch（Homebrew）详细安装教程</strong></summary>

1. **安装 NRO（二选一）**
   - **手动安装**：在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 Switch 版 ZIP，将 `AliceHub.nro`、`system3.nro`、`xsystem35.nro`、`xsystem4.nro` **全部 4 个文件**解压到 SD 卡 `/switch/` 目录。
   - **HBAS 商店安装**：将 [`repos.json`](https://store.000.moe/hbas/repos.json) 放至 `/switch/appstore/.get/repos.json`，在 Homebrew App Store 中搜索安装与更新。
2. **以应用模式启动**
   - 在 Switch 主界面**按住 R 键启动任意已安装游戏**进入 Homebrew Menu（切勿使用相册 Applet 模式，否则内存不足易崩溃），再启动 **AliceHub**。
3. **导入游戏**
   - 在主界面按 **Y** 打开设置，使用内置导入功能扫描 SD 卡目录或压缩包；
   - 或手动按引擎放入 SD 卡：`/switch/alicehub/<system3|xsystem35|xsystem4>/games/<游戏名>/`。
4. **局内快捷键**
   - 游戏中同时按 **L + R**（横握单只 Joy-Con 为 **SL + SR**）唤出局内菜单（快进、截图、修改器、缩放与退出）。

</details>

<details>
<summary><strong>Linux 桌面版（KDE）安装教程</strong></summary>

Linux 版是基于 KDE Kirigami（Qt 6）的原生桌面客户端，功能与 Windows / macOS 版一致，详见 [`linux-desktop/README.md`](linux-desktop/README.md)。

1. 在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-linux-x86_64.flatpak`。
2. 安装并启动（首次会从 Flathub 拉取 `org.kde.Platform//6.11` 运行时）：
   ```bash
   flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
   flatpak install --user AliceHub-*-linux-x86_64.flatpak
   flatpak run org.alicehub.AliceHub
   ```
3. 与 Steam Deck 版共用 `~/.local/share/AliceHub` 下的游戏库与存档。

</details>

<details>
<summary><strong>Steam Deck 版（手柄界面 AppImage）安装教程</strong></summary>

Steam Deck 版即原来的「Linux AppImage」，手柄优先、界面与 Switch 版相同；同样可在其他 x86_64 Linux 上运行。

1. **下载并运行 AppImage**
   - 在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-steamdeck-x86_64.AppImage`（旧版本发布中名为 `AliceHub-*-x86_64.AppImage`；需 `x86_64` 与 glibc 2.35+，如 SteamOS / Ubuntu 22.04+ / Debian 12+ / Arch）。
   - 赋予执行权限并启动：
     ```bash
     chmod +x AliceHub-*.AppImage
     ./AliceHub-*.AppImage
     ```
   - 若系统缺少 FUSE（无法挂载 AppImage），可执行 `./AliceHub-*.AppImage --appimage-extract-and-run`。
2. **Steam Deck 添加到游戏模式**
   - 切换至桌面模式，给 AppImage 勾选「可执行」后，右键选择 **添加到 Steam**；返回游戏模式即可启动并搭配 Steam Input 手柄布局。
3. **数据目录与快捷键**
   - 游戏与存档默认存于 `~/.local/share/AliceHub`（可通过环境变量 `ALICEHUB_DATA_DIR=/自定义路径` 更改）。
   - 游戏中按键盘 **F1** 或手柄 **LB + RB** 打开局内菜单。

</details>

<details>
<summary><strong>从源码构建（Android / iOS / macOS / Switch / Linux / Steam Deck）</strong></summary>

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

### macOS App

需要 Apple Silicon Mac、Xcode 命令行工具与 Python 3，详见 [macos/DEPLOYMENT.zh-CN.md](macos/DEPLOYMENT.zh-CN.md)：

```bash
bash macos/build.sh --rebuild-engines
# 输出：build-macos-native.noindex/Build/Products/Release/AliceHub.app
bash macos/package-release.sh
# 输出：build-macos-release/
```

### Nintendo Switch NRO

需要 devkitPro / devkitA64 环境（CI 使用 `devkitpro/devkita64`），详见 [cmake/switch/hub/README.md](cmake/switch/hub/README.md)：

```bash
export PATH="$DEVKITPRO/portlibs/switch/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
aarch64-none-elf-cmake -G Ninja -S cmake/switch -B build-switch -DCMAKE_BUILD_TYPE=Release
cmake --build build-switch --parallel 2
# 输出：build-switch/artifacts/*.nro
```

### Linux 桌面版（KDE）

见 [`linux-desktop/README.md`](linux-desktop/README.md)（Qt 6.11 + KF6 Kirigami（最低 6.8），CMake 构建，`linux-desktop/packaging/org.alicehub.AliceHub.yml` 打包 Flatpak）。

### Steam Deck AppImage

需要 Linux（Ubuntu 22.04+ / Debian 12+，glibc 2.35+）、CMake 3.18+、Ninja、Python 3（含 Pillow）及 SDL2 / SDL2_mixer / FreeType / libarchive / libcurl / libsndfile / libxml2 / OpenGL ES 开发库：

```bash
cmake -G Ninja -S cmake/linux -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux --parallel
./cmake/linux/build-appimage.sh build-linux AliceHub-steamdeck-x86_64.AppImage
# 输出：AliceHub-steamdeck-x86_64.AppImage
```

</details>

## 致谢与许可

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x 引擎与格式解析库
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — 早期 System 1–3 运行引擎
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x（xsystem35）引擎
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Android 移植基础框架
- 以及项目贡献者
<a href="https://github.com/OWNER/REPO/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=TomorrowX6/AliceHub&max=100&columns=12&anon=0" alt="Contributors" />
</a>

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
