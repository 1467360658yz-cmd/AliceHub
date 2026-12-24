<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>开源跨平台 AliceSoft System 1–4 游戏原生运行环境</strong></p>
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
    <img src="https://img.shields.io/badge/QQ%20%E4%BA%A4%E6%B5%81%E7%BE%A4-383917628-12B7F5.svg" alt="QQ 交流群: 383917628" />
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
  <p><strong>简体中文</strong> | <a href="README.en.md"><strong>English</strong></a> | <a href="README.ja.md"><strong>日本語</strong></a></p>
</div>

---

**AliceHub** 是在 **Android、iOS / iPadOS、HarmonyOS NEXT（纯血鸿蒙）、macOS（Apple Silicon / Intel）、Windows x64、Nintendo Switch、PlayStation Vita、Linux、Steam Deck 与浏览器（WebAssembly）** 上原生运行 AliceSoft **System 1–4** 作品的开源启动器。基于 SDL2 / SDL3 与 WebAssembly 原生执行，无需 Wine、Winlator 或 x86 转译。**应用不包含任何游戏本体**，请自行准备合法取得的游戏文件；详情页亦提供正版购买渠道链接支持正版。

本项目仅供学习与交流使用，由个人独立开发，与官方无任何关联。相关商标及版权均归官方所有。

## 核心特性

- **三引擎原生运行**：内置 `system3-sdl2` / `xsystem35` / `xsystem4`，免 Wine 与转译，自动识别引擎与多启动入口。
- **十端全平台 & 网页直玩**：覆盖移动、桌面、掌机与浏览器；WebAssembly 网页端支持多线程流式预加载、局内防卡顿缓冲与移动端自动横屏。
- **多格式导入与灵活存储**：支持目录、`.zip`/`.rar`/`.7z`、`.iso`/`.mdf`（多碟合并、文件名乱码修复）、外置目录/SD 卡关联，以及 Android / 鸿蒙公共存储目录与双向存储迁移。
- **存档、即时档与云同步**：按作品隔离存档并支持 **Windows PC 兼容**互通 · 10 槽**即时存档**（缩略图 + 删除二次确认） · **SMB / SFTP / WebDAV / FTP(S) / NFS** 跨端云同步（Switch / PS Vita / Web 为 WebDAV） · iOS「文件」/ iCloud · 一键全 CG 存档包。
- **无损 MOD 与正版支持**：覆盖前自动备份，一键安装/还原 MOD、汉化与反和谐补丁；支持多实例目录；作品详情页内置官方正版购买入口。
- **画质超分与排版定制**：Anime4K / AMD FSR / CAS / Lanczos 局内热切超分（强度/鲜艳度/伽马微调） · 自定义字体与编码切换 · UI/滚轮缩放 · 按字体独立字号/字距/行距与防溢出保护。
- **AI 实时翻译**：局内流式实时翻译与滚动预取，兼容 OpenAI / DeepSeek / Claude / Gemini / Ollama 等接口。
- **修改器与局内工具**：覆盖兰斯系列、多娜多娜、夏娃年代记 1/2 等热门作品，支持数值锁定与物品/卡牌搜索添加；四轨独立混音器（跨端持久化） · 倍速与 Ctrl 快进 · 一键纯净截图 · 悬浮球长按自定义排序 · 快速重启/关闭。
- **操控与系统体验**：可视化虚拟手柄（**ABXY / BAYX** 切换与拖拽编辑） · 蓝牙/USB 手柄映射 · Android 独立游戏任务与分屏多窗口 · 高刷流畅游戏库与自建软件源自动更新。

## 下载与软件源

前往 [官网](https://alice.000.moe/)、[网页版直玩](https://alice.000.moe/play/)、[最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 或 [自建软件源](https://store.000.moe/) 获取（开发版见 [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)）：

| 平台 | 系统要求 | 安装包 | 官方软件源 / 入口 |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*-arm64-v8a.apk` | [F-Droid](https://store.000.moe/#fdroid)：`https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*-ios-unsigned.ipa`（未签名） | [SideStore / AltStore](https://store.000.moe/#sidestore)：`https://store.000.moe/altstore/source.json` |
| **HarmonyOS NEXT** | HarmonyOS NEXT 5.0.4+ (API 16) · `arm64-v8a` | `*-ohos-unsigned.hap`（未签名） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest)（自签名见 [`ohos/README.md`](ohos/README.md)） |
| **macOS** | macOS 13+ · Apple Silicon (`arm64`) / Intel (`x86_64`) | `*-macos-arm64.zip` / `*-macos-x86_64.zip` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#macos)（[Intel 镜像](https://store.000.moe/#macos-intel)） |
| **Windows** | Windows 10 (19041+) / 11 · x64 | `*-windows-x86_64-setup.exe` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#windows) |
| **Nintendo Switch** | Homebrew（应用模式） | `*-switch.zip`（4 个 NRO） | [HBAS](https://store.000.moe/#hbas)：`https://store.000.moe/hbas` |
| **PlayStation Vita** | HENkaku / Enso（单包多 SELF；System 4 需 `libshacccg.suprx`） | `*-psvita.vpk` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest)（使用与构建见 [`cmake/vita/README.md`](cmake/vita/README.md)） |
| **Linux**（KDE 桌面版） | 带 Flatpak 的 x86_64 桌面发行版（KDE Plasma / GNOME 等） | `*-linux-x86_64.flatpak` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux-flatpak) |
| **Steam Deck**（手柄版） | Steam Deck / SteamOS 及 glibc 2.35+ 的 x86_64 Linux · 手柄界面（与 Switch 版相同） | `*-steamdeck-x86_64.AppImage` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#steamdeck) |
| **Web / 浏览器（WASM）** | 现代桌面 / 移动浏览器（Chrome / Edge / Safari / Firefox） | `*-web-wasm.zip`（离线静态包） | [在线游玩 `alice.000.moe/play/`](https://alice.000.moe/play/) |

- **F-Droid SHA-256 指纹**：`48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**：下载 [`repos.json`](https://store.000.moe/hbas/repos.json) 放至 SD 卡 `/switch/appstore/.get/repos.json` 即可在商店内安装与更新。

## 安装与使用教程

> 各端**在线下载**默认关闭，可在「设置」中阅读并同意使用条款后开启。点击下方对应平台展开详细步骤：

<details>
<summary><strong>Android 详细安装教程</strong></summary>

1. **安装应用**
   - **直接安装**：在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-arm64-v8a.apk` 安装（需允许安装未知来源应用）。
   - **F-Droid 源更新**：在 F-Droid 中添加仓库 `https://store.000.moe/fdroid/repo`（核对上方 SHA-256 指纹）即可自动接收更新。
2. **选择存储方式（可选）**
   - 打开「设置 → 存储位置」：默认使用应用私有目录；切换为共享目录（`内部存储/AliceHub`）后方便用文件管理器管理游戏与存档（Android 11+ 需授予「所有文件访问权限」）。
   - 如游戏已在本地文件夹或 TF 卡中，可直接通过「关联外置目录」加载，无需重复复制。
3. **导入并启动游戏**
   - 点击主页右下角 **`+`** 悬浮按钮（或在游戏详情页点击「本地安装」）选择文件夹、`.zip` / `.rar` / `.7z` 压缩包或 `.iso` / `.mdf` 镜像。
   - 导入完成后在游戏详情页点击 **开始游戏**；详情页分为「正版支持」「本地文件」「游戏工具」三组卡片，可管理存档、MOD/补丁、字体排版（字号/字距/行距/防溢出）、画面超分、AI 翻译、修改器与手柄。
4. **局内操作**
   - 单指点击模拟左键、双指点击模拟右键；通过局内悬浮球或系统返回键可打开菜单（10 槽即时存档、独立混音器、画面超分热切、纯净截图、快进、修改器、虚拟手柄 ABXY/BAYX 切换与快速关闭游戏）。

</details>

<details>
<summary><strong>iOS / iPadOS 详细安装教程</strong></summary>

1. **侧载安装（二选一）**
   - **SideStore / AltStore（推荐）**：添加软件源 `https://store.000.moe/altstore/source.json` 后直接安装并自动续签。
   - **自签工具**：在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载未签名 `AliceHub-*-ios-unsigned.ipa`，使用 Sideloadly、巨魔商店（TrollStore）或个人证书签名安装。
2. **首次信任证书**
   - 使用个人 Apple ID 侧载时，前往系统「设置 → 通用 → VPN 与设备管理」信任对应开发者证书（iOS 16+ 需在「隐私与安全性」开启开发者模式）。
3. **导入并启动游戏**
   - 方式一：打开 AliceHub，点击 **导入游戏** 选择压缩包或文件夹。
   - 方式二：通过系统「文件」App 或电脑 iTunes / Finder 文件共享，将游戏文件夹复制到 `我的 iPhone/iPad → AliceHub → Games`。
4. **存档与操作**
   - 存档位于 `AliceHub → Saves`，支持通过「文件」/ iCloud 或 WebDAV 同步，支持导出 PC 兼容存档；支持触控虚拟手柄（含 ABXY/BAYX 切换）、蓝牙/USB 手柄与完整局内菜单（即时存档、独立混音器、超分热切、纯净截图、修改器与快速关闭游戏）。

</details>

<details>
<summary><strong>HarmonyOS NEXT（纯血鸿蒙）详细安装教程</strong></summary>

> 支持 HarmonyOS NEXT 5.0.4（API 16）及以上 · `arm64-v8a`，UI 与交互 1:1 对齐 Android 端。详细自签名与构建说明见 [`ohos/README.md`](ohos/README.md)。

1. **签名与安装未签名 HAP（二选一）**
   - **方式一（推荐）**：在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-ohos-unsigned.hap`，开启设备「开发者模式 + USB 调试」，使用社区自签工具或华为 `hap-sign-tool.jar` 配合个人调试证书签名后通过 `hdc install -r AliceHub-signed.hap` 安装。
   - **方式二（开发者）**：按 [`ohos/README.md`](ohos/README.md) 编译原生库后，用 DevEco Studio 打开 `ohos/` 勾选自动签名并直接连接真机运行。
2. **导入与启动游戏**
   - 点击首页 **`+`** 按钮或进入作品详情页选择本地文件夹、`.zip` / `.rar` / `.7z` / `.tar` / `.iso` 压缩包导入；自动识别 System 4 / System 3.5 / System 3 三引擎。
3. **局内悬浮面板**
   - 点击游戏内悬浮球可打开控制面板，支持倍速、Ctrl 快进、10 槽即时存档、四轨独立混音器、画面超分热切、字体与滚动条缩放、一键纯净截图、实时修改器、AI 翻译、虚拟手柄（支持 A/B 键位互换与拖拽自定义）及快速退出游戏。

</details>

<details>
<summary><strong>Windows（x64）详细安装教程</strong></summary>

1. **下载与安装**
   - 前往 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-windows-x86_64-setup.exe`（需 Windows 10 19041+ 或 Windows 11 x64），双击运行安装程序完成安装。
2. **导入与启动游戏**
   - 打开 AliceHub 后可导入本地文件夹、压缩包或光盘镜像，或直接关联已有游戏目录；支持多实例管理、无损 MOD/补丁、字体与编码设置及 WebDAV 存档同步。
3. **运行时控制窗口**
   - 启动游戏后可打开独立「运行时控制」窗口，支持倍速、Ctrl 快进、10 槽即时存档（含缩略图）、独立混音器、画面超分热切、纯净截图、实时修改器、虚拟手柄/按键映射（支持 Xbox ABXY / 任天堂 BAYX 切换）及快速重启/关闭游戏。

</details>

<details>
<summary><strong>macOS（Apple Silicon / Intel）详细安装教程</strong></summary>

> 支持 macOS 13+ 的 Apple Silicon（`arm64`）与 Intel（`x86_64`）机型。详细说明见 [macOS 部署文档](macos/DEPLOYMENT.zh-CN.md) 与 [macos/README.md](macos/README.md)。

1. **下载与安装**
   - 前往 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 按机型芯片下载 `AliceHub-*-macos-arm64.zip`（Apple Silicon）或 `AliceHub-*-macos-x86_64.zip`（Intel，勿下载源码包）。
   - 双击解压得到 `AliceHub.app`，拖入 Finder 侧边栏的 **应用程序**（`/Applications`），并从「应用程序」启动。
2. **处理首次打开拦截**
   - 发布包采用 ad-hoc 签名（未经 Apple 公证）。若提示「无法验证开发者」：
     1. 先尝试打开一次触发系统拦截提示；
     2. 打开苹果菜单 → **系统设置 → 隐私与安全性 → 安全性**；
     3. 找到 AliceHub 条目，点击 **仍要打开** 并输入密码确认（无需关闭 Gatekeeper 或 SIP）。
3. **导入游戏与数据目录**
   - 打开应用后点击 **导入游戏** 选择本地目录或压缩包即可启动，支持多游戏窗口同时运行及独立修改器/混音/即时存档控制面板（快捷键 **F5** / **F7** 快速存读档）。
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
4. **局内快捷键与字号排版**
   - 在游戏详情页可直接进入 **字体大小** 预先调整字号、字间距、行间距与防溢出保护；
   - 游戏中同时按 **L + R**（横握单只 Joy-Con 为 **SL + SR**）唤出局内菜单（即时存档、独立混音器、超分、快进、截图、修改器、文字缩放与排版微调、快速关闭游戏）。

</details>

<details>
<summary><strong>PlayStation Vita（HENkaku / Enso VPK）详细安装教程</strong></summary>

> 单包多 SELF（内置 `eboot.bin`、`xsystem4.self`、`xsystem35.self`、`system3.self`），已开启扩展内存模式（`ATTRIBUTE2=12`）。详见 [`cmake/vita/README.md`](cmake/vita/README.md)。

1. **安装 VPK**
   - 在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-psvita.vpk`，拷贝至 `ux0:` 后使用 **VitaShell** 安装（亦支持在 **Vita3K** 中安装运行）。
2. **运行 System 4 作品前置插件**
   - Hub 界面、System 1–3 与 System 3.5 游戏使用原生 SDL2 `VITA_GXM` 渲染，**无需额外插件**即可直接运行；
   - 运行 **System 4.x** 游戏（`xsystem4` / `vitaGL`）需先通过 **ShaRKBR33D** 安装 `ur0:data/libshacccg.suprx`（编译后的 `.gxp` 着色器会自动缓存在 `ux0:data/AliceHub/shader_cache/`）。
3. **导入与启动游戏**
   - 在 Hub 内使用内置导入器浏览 `ux0:` / `uma0:` / `imc0:` 中的文件夹、`.zip` / `.fdi` / `.iso` 导入；
   - 或手动按引擎目录复制到 `ux0:data/AliceHub/<system3|xsystem35|xsystem4>/games/<游戏名>/`。
4. **操作与快捷键**
   - Hub 支持十字键 / 摇杆、系统确认键（○ / ✕ 自动适配）、正面触屏点击与原生 PS Vita IME 虚拟键盘；
   - 游戏中同时按 **L + R** 唤出局内菜单（10 槽即时存档、独立混音器、画面超分、倍速、截图、修改器与返回 Hub）。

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
<summary><strong>Web / 浏览器版（WebAssembly）使用教程</strong></summary>

1. **在线直接游玩（无需安装）**
   - 打开 [https://alice.000.moe/play/](https://alice.000.moe/play/)，选择本地游戏文件夹或 `.zip` 压缩包导入即可在浏览器本地直接运行 System 1–4 游戏（所有游戏文件与存档仅留在浏览器本地 OPFS / IndexedDB，不上传至任何服务器）。
2. **功能支持**
   - 内嵌 Noto Sans CJK 字体并支持上传自定义字体与文字编码切换；支持 HiDPI WebGL2 画面缩放与超分、倍速、Ctrl 快进、10 槽即时存档、独立混音器、修改器面板、移动端横屏虚拟按键、手柄支持与存档 ZIP 导入/导出。
3. **自部署 / 离线包**
   - 在 [最新 Release](https://github.com/TomorrowX6/AliceHub/releases/latest) 下载 `AliceHub-*-web-wasm.zip`，解压后通过任意静态 HTTP 服务器（如 `python3 -m http.server` 或 Nginx）托管即可使用。

</details>

<details>
<summary><strong>从源码构建（全平台）</strong></summary>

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

### HarmonyOS NEXT HAP

需要 HarmonyOS Command Line Tools（6.0.1.251）、Ninja、Python 3 等，详见 [ohos/README.md](ohos/README.md)：

```bash
python3 scripts/generate_ohos_catalog.py --sync
./ohos/build-native.sh
(cd ohos && ohpm install --all && hvigorw assembleHap --mode module -p product=default -p buildMode=release --no-daemon)
# 输出：ohos/entry/build/default/outputs/default/entry-default-unsigned.hap
```

### macOS App

需要 Mac（Apple Silicon 或 Intel）、Xcode 命令行工具与 Python 3（编译 Intel 版建议安装 `nasm` 以启用 JPEG SIMD），详见 [macos/DEPLOYMENT.zh-CN.md](macos/DEPLOYMENT.zh-CN.md)：

```bash
# 默认按当前本机架构构建；交叉构建 Intel 版可指定 ALICEHUB_MAC_ARCH=x86_64
bash macos/build.sh --rebuild-engines
# 输出：build-macos-native.noindex/Build/Products/Release/AliceHub.app
bash macos/package-release.sh
# 输出：build-macos-release/
```

### Windows x64 安装包

需要 MSYS2 UCRT64（CMake / Ninja / GCC 与 SDL2 等依赖）、.NET 8 SDK（WinUI 3）与 Inno Setup，构建流程见 `.github/workflows/build.yml` 中的 `windows` 作业：

```bash
cmake -G Ninja -S cmake/windows -B build-windows -DCMAKE_BUILD_TYPE=Release
cmake --build build-windows --parallel
dotnet publish windows/AliceHub.WinUI/AliceHub.WinUI.csproj -c Release -r win-x64 -p:Platform=x64 -o build-windows/winui-publish
./cmake/windows/package-portable.sh build-windows - build-windows/portable-stage build-windows/winui-publish
```

### Nintendo Switch NRO

需要 devkitPro / devkitA64 环境（CI 使用 `devkitpro/devkita64`），详见 [cmake/switch/hub/README.md](cmake/switch/hub/README.md)：

```bash
export PATH="$DEVKITPRO/portlibs/switch/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/tools/bin:$PATH"
aarch64-none-elf-cmake -G Ninja -S cmake/switch -B build-switch -DCMAKE_BUILD_TYPE=Release
cmake --build build-switch --parallel 2
# 输出：build-switch/artifacts/*.nro
```

### PlayStation Vita VPK

使用官方 `vitasdk/vitasdk` Docker 镜像一键交叉编译全部 4 个 SELF 并打包 VPK，详见 [cmake/vita/README.md](cmake/vita/README.md)：

```bash
docker run --rm -v "$PWD:/src" -w /src vitasdk/vitasdk bash -c \
  'apt-get update && apt-get install -y --no-install-recommends python3-pil flex bison && bash cmake/vita/build-vpk.sh'
# 输出：AliceHub-<sha>-psvita.vpk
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

### Web / WebAssembly（WASM）

需要 Emscripten SDK（CI 使用 `emsdk 7.0.5`）、CMake、Ninja 与 Node.js：

```bash
source /path/to/emsdk/emsdk_env.sh
bash cmake/wasm/build.sh --package
# 输出：dist-web/ 与 AliceHub-<sha>-web-wasm.zip（会自动交叉编译 WASM 依赖）
```

</details>

## 致谢与许可

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x 引擎与格式解析库
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — 早期 System 1–3 运行引擎
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x（xsystem35）引擎
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Android 移植基础框架
- 以及每一位项目贡献者与赞助者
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

基于 [GNU GPL-2.0](xsystem4/COPYING) 协议开源

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub?ref=badge_large)

## Star History

<a href="https://www.star-history.com/?repos=tomorrowx6%2Falicehub&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=dark&legend=top-left" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=light&legend=top-left" />
    <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&legend=top-left" />
  </picture>
</a>
