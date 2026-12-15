# AliceHub Linux 桌面客户端设计文档

> 版本：0.2（可用的桌面客户端，已接入共享 C 核心）　日期：2026-12-15
> 位置：上游仓库 `linux-desktop/`（本目录）。上游基线 `a44b3919`。
> 约束：原生 Linux 桌面框架（KDE/GNOME）；**普通桌面窗口应用，不是掌机/Steam Deck 风格界面**；开发全程未使用 Cursor（git + gh CLI + 手工编辑）。

---

## 0. 先看结论

| 项 | 结论 |
|---|---|
| AliceHub 是什么 | 开源跨平台启动器，用 SDL2 原生引擎（system3-sdl2 / xsystem35 / xsystem4）运行 AliceSoft System 1–4 游戏，不含游戏本体，GPL-2.0 |
| 上游已有的 Linux 版（现更名为 Steam Deck 版） | 有，但是 **SDL 自绘、手柄导航的 C 版 Hub（与 Nintendo Switch 共用 UI，面向 Steam Deck/掌机）**，以 AppImage 发布。这正是本需求要避开的形态 |
| 本设计 | 新做 **桌面窗口版**：**KDE 技术栈 — Qt 6 / QML / Kirigami + C++**；页面结构对齐 Windows WinUI 版（功能最全）；复用上游已在 Linux 编译通过的 **C 核心模块** |
| 实现状态 | 见 §8：导入 / 存档 / 在线安装队列 / WebDAV / 更新检查 / 多实例 / 启动入口与编码 / 封面 均已接入**未修改的**上游 C 核心；引擎启动按 `platform_linux.c` 的参数与环境变量契约；QtTest + ctest 覆盖设置、库扫描、启动计划、核心适配层与全部页面加载 |

---

## 1. 上游仓库调研结果（事实）

### 1.1 目录与各端技术栈

| 目录 | 平台 | 语言/框架 | 说明 |
|---|---|---|---|
| `xsystem4/` `xsystem35/` `cmake/system3/` | 全平台 | C/C++, SDL2 + OpenGL(ES) | 三个游戏引擎，以**独立可执行文件**运行 |
| `project/` `archive_jni/` | Android | Kotlin/Java, Gradle | 功能原型（Win/mac 以它和 iOS 为对标） |
| `ios/App/`（约 60 个 Swift 文件） | iOS/iPadOS | SwiftUI | 业务逻辑 + 界面 |
| `macos/` | macOS 13+ arm64 | SwiftUI/AppKit | 由 `macos/Scripts/port-pages.py` 从 `ios/App` **生成**共享页面（README：19 个文件直接编译、24 个经适配），外加 `macos/App/*` 桌面专有部分；自述“实验性” |
| `windows/AliceHub.Core` | Windows x64 | **C# / .NET 8 类库**（约 70 个 .cs） | 业务核心：库、导入、存档、在线安装队列、WebDAV、更新、引擎启动、运行时控制… |
| `windows/AliceHub.WinUI` | Windows x64 | WinUI 3 (Windows App SDK 1.6) + SkiaSharp | 界面：MainWindow + 9 个 Page + 若干对话框/浮窗 |
| `cmake/switch/hub/`（约 2.7 万行 C） | Switch **与 Steam Deck AppImage（原 Linux AppImage）** | C, SDL2 自绘 UI | 业务模块 + 手柄式界面；`platform_linux.c` / `platform_win32.c` / `platform_switch.c` 三套平台层 |
| `cmake/linux/` | Linux x86_64 | CMake + linuxdeploy | Steam Deck AppImage 构建（原“Linux”）；`alicehub-steamdeck.desktop`（Name=AliceHub Steam Deck） |
| `cmake/windows/game_modifier_win32.c` | 引擎侧 | C | 引擎内“运行时修改器”IPC（文件信箱）——**我只找到 Windows（`game_modifier_win32.c`）与 macOS（`cmake/macos/game_modifier.m`）的传输实现，未发现 Linux 版**（C/C++/ObjC 源中 `ALICEHUB_RUNTIME_IPC_DIR` 仅出现在 win32 文件）；引擎内的 `modifier.c` 本身是跨平台的 |
| `docs/` `scripts/` | 网站 / 自建软件源 | HTML/JS/Python | alice.000.moe、store.000.moe |

### 1.2 Windows 客户端（本设计的主要对标对象）

- **主窗口**（`MainWindow.xaml`）：无边框标题栏 + 顶部导航 **游戏库 / 在线商店 / 下载任务 / 存档管理**，右侧 **设置**；下方为 InfoBar（状态/更新横幅）、内容 Frame、底部整宽“导入游戏”主按钮。
- **页面**（`Pages/`）：
  - `LibraryPage`：搜索；分类 全部/收藏/已安装；排序 目录序/名称/VNDB 评分/发售日；卡片网格；运行中横幅。
  - `GameHubPage`（详情）：启动/返回游戏/运行时控制/结束/打开目录/卸载或解除链接；多实例管理；本游戏字体/编码/显示缩放。
  - `StorePage`：在线目录；未同意条款时显示“在线功能已关闭”。`DownloadsPage`：下载任务。
  - `SavesPage`：实例 + 存档目标；备份/恢复/导出 PC 兼容/导入/编辑器/恢复。
  - `ImportPage`：复制文件夹、链接文件夹（NTFS Junction）、压缩包/光盘镜像。
  - `SettingsPage`：全局与逐游戏显示/音频（帧率、VSync、2D 渲染器、音频驱动、MIDI/SoundFont、全屏）、语言、主题调色盘、存储位置、在线/更新、WebDAV。
  - `DeveloperPage`：日志级别、SDL/GLES 调试、附加命令行、性能 HUD、基准。`HelpPage`。
- **浮窗/对话框**：RuntimeControlWindow（运行时控制/修改器）、PerfHudWindow、SubtitleWindow（实时翻译字幕）、OnboardingDialog、OnlineInstallAgreementDialog、InputProfileDialog、GameFontEncodingDialog、OverlayDialog（MOD/补丁）。
- **多语言**：`Strings.T(lang, 中文, English, 日本語)` 三语内联；语言 auto/zh/en/ja。

### 1.3 macOS 客户端

SwiftUI `LauncherView` + 与 iOS 共享的页面；桌面增强：持久化下载队列（串行安装、暂停/恢复/取消/重试）、**多游戏进程同时运行 + 底部运行条**、全局“隐藏/暂停/恢复”快捷键、⌘⇧M 打开修改器、Finder 文件夹式存档同步。`macos/FEATURE_PARITY.zh-CN.md` 自列未对齐项：自定义字体库/逐游戏字体页、游戏内手柄热更新、System 3.5 自定义手柄、应用内更新、触屏覆盖层。

### 1.4 引擎调用契约（各端一致，Linux 版直接沿用）

引擎是子进程，靠 **环境变量 + 命令行** 配置（读自 `EngineLauncher.cs` 与 `platform_linux.c: hub_launch_game`）：

- 环境变量：`ALICEHUB_ROOT` `ALICEHUB_GAME_DIR` `ALICEHUB_ASSET_DIR` `XSYSTEM4_HOME` `XSYS4_MOD_CONFIG_FILE` `XSYS4_DATA_DIR` `XSYSTEM4_FONT_{GOTHIC,MINCHO,FALLBACK}` `XSYSTEM35_SOUNDFONT` `XSYSTEM35_FONT_*` `ALICEHUB_SYSTEM3_DATA_DIR` `ALICEHUB_TARGET_FPS` `ALICEHUB_FULLSCREEN` `ALICEHUB_FORCE_VSYNC` `ALICEHUB_2D_RENDERER` `SDL_AUDIODRIVER` `ALICEHUB_ERROR_FILE` `ALICEHUB_RUNTIME_IPC_DIR` `ALICEHUB_INSTANCE_ID` `ALICEHUB_GAME_SPEED` `ALICEHUB_CTRL_SKIP` 等。
- xsystem4：`--save-folder <dir> --save-format=rsm --joypad [--encoding X] [--fullscreen] <target>`；xsystem35：`-gamedir <t> -savedir <s> [-gamefile gr] [-encoding X] [-fullscreen]`；system3：`-gamedir <t> -savedir <s>/`。
- 运行时控制 IPC：**文件信箱**（`<ipc-dir>/modifier-request.json` ↔ `modifier-response.json`，20 ms 轮询；`RuntimeControlClient.cs`、`MacModifierClient.swift`），与平台无关，可直接移植到 POSIX。

### 1.5 数据、网络与更新

- Linux Hub 数据根：`$ALICEHUB_DATA_DIR` ｜ `$ALICEHUB_ROOT` ｜ `<AppImage 旁>/AliceHub-data` ｜ `$XDG_DATA_HOME/AliceHub` ｜ `~/.local/share/AliceHub`；布局 `<root>/<engine>/games/<名>`、`<root>/<engine>/saves/<key>`、`<root>/save-manager/…`。Windows 布局是 `<root>/games`、`save-profiles/`、`settings.json`、`backups/`、`logs/`。两者**不同**，Linux 客户端以 Linux Hub 布局为准。
- 在线目录：内置目录 + `https://alicehub.000.moe/<slug>/manifest.json`（文件列表含 RelativePath / DownloadUrl / SizeBytes / ExpectedSha256），下载校验 SHA-256；**在线功能默认关闭**，需先阅读并同意 `docs/online-download-terms.md`。
- 更新：GitHub Releases API（`UpdateChecker.cs` / `update_check.c`），按资产后缀匹配平台包。
- 其他网络：WebDAV 存档同步（`WebDavSaveSync.cs` / `webdav_sync.c`）；实时翻译走用户自配的 OpenAI 兼容端点（默认 DeepSeek，`GameTranslation.cs`，Windows 用命名管道把引擎文本送给字幕窗）。

### 1.6 Windows 业务核心中的平台相关点（若走 C# 复用路线需要处理）

约 15 处：`AppUpdater.cs`（PowerShell 自更新）、`ArchiveFiles.cs`（kernel32 加载 libarchive）、`AudioDiagnostics.cs`（winmm）、`RunningGameTracker.cs`（user32 窗口聚焦）、`GameImporter.cs`（mklink /J）、`OverlayManager.cs`（tar.exe）、`GameTranslation.cs`（NamedPipe）、`PortablePaths.cs`（LocalAppData、*.exe 引擎名）、`GameLibrary.cs` / `EngineLauncher.cs`（explorer.exe）。

---

## 2. 框架选型：KDE（Qt 6 + QML + Kirigami）

### 2.1 选择与理由

**选 KDE 技术栈：Qt 6 / QML / Kirigami 6，后端 C++20；最低 Qt 6.8 + KF6 6.8，官方发布与 CI 使用 KDE 6.11 运行时（Qt 6.11、KF6 6.32）。** 理由按分量排序：

1. **可复用的核心是 C，不是 C# 也不是 Swift。** Win（C#/WinUI 3）与 mac（Swift/SwiftUI）的**界面层**都无法搬到 Linux；而 `cmake/switch/hub/` 里有一大批**与 UI 无关**的 C 模块（见 §4.2），且 `platform_linux.c` 已是现成的 Linux 平台层（数据根、引擎定位、AppImage 感知、fork+execve 启动）。我在本机对这批文件做了 `gcc -fsyntax-only -DALICEHUB_LINUX`：`model` `fs_util` `instances` `support_text` `install_transaction` `controller_profile` `local_import` `save_storage` `save_store` `save_presets` `online_manifest` `mods_catalog` `update_check` `save_codec` 共 14 个**全部通过**；`online_download` `online_install` `mods_install` `webdav_sync` 因本机未装 libcurl/libarchive 头文件而**未验证**。C++/Qt 调 C 零成本；这套逻辑与 Switch、现有 Linux AppImage、引擎共享同一份源码，**不会出现第四份业务实现**。
2. **QML 与 XAML/SwiftUI 同属声明式**：Windows 的 Page 与 macOS 的 View 可逐页翻译成 QML Page，状态用 `QAbstractListModel` + `Q_PROPERTY` 暴露，与 ViewModel/ObservableObject 一一对应。
3. **Kirigami 即桌面 HIG 的落地**：侧边栏（GlobalDrawer，可折叠）、多列 PageRow（主-详情）、页面工具栏、PlaceholderMessage、InlineMessage，覆盖 Win 的 InfoBar/导航/详情页；配合 `qqc2-desktop-style` 在 Plasma 下呈现原生外观。**它是桌面窗口框架，不是掌机界面。**
4. **KF6 提供现成的 Linux 集成**：`KStatusNotifierItem`（托盘）、`KNotification`（通知）、`KLocalizedString`（i18n）；骨架已接入（本机检测到并编译进去）。
5. **打包**：KDE Flatpak Runtime 成熟，也能服务 GNOME 用户（外观非 libadwaita，这是取舍）。

### 2.2 被否决的方案

| 方案 | 否决原因 |
|---|---|
| GNOME：GTK4 + libadwaita + **C#（GirCore）复用 AliceHub.Core** | ① **本机验证：Debian 13 官方源没有 dotnet-sdk-8.0/9.0 候选**，需第三方安装脚本；② 自包含运行时体积大，Flatpak 需 dotnet SDK 扩展；③ Core 需先剥离 §1.6 的约 15 处 Win32 依赖，且 Linux 引擎启动逻辑仍要与 `platform_linux.c` 保持一致，形成并行实现；④ 页面仍须整体重写。优点：业务完整度最高（实例/翻译/输入配置等 Windows 独有功能现成） |
| GNOME：GTK4 + libadwaita + **C** | 可复用同一批 C 核心，但 GTK 界面样板多；本项目页面多、状态多，开发效率不如 QML。若坚持 GNOME HIG，可走此路，§5 同时给出 libadwaita 控件映射 |
| 照搬 macOS SwiftUI（Swift on Linux） | 无 SwiftUI，第三方方案不成熟 |
| Electron/Tauri | 不属于 KDE/GNOME 原生框架，违反约束 |

---

## 3. 功能对齐表（Win/mac → Linux 实现）

“核心”指复用 `cmake/switch/hub` 的 C 模块。最后两列为 v1.0 的实现与测试状态（测试名见 §8）。

| # | Win / mac 功能 | Linux 实现 | 状态 | 测试 |
|---|---|---|---|---|
| 1 | 游戏库：搜索/分类/排序/卡片 | `GameLibrary` + `LibraryProxy`，扫描 `<root>/<engine>/games`，文件监视自动刷新 | ✅ | tst_library、ui_page_library |
| 2 | 三引擎识别 + 启动目标解析 | 复刻 `validate_engine_target` / `hub_system4_resolve` | ✅ | tst_launchplan |
| 3 | 启动/停止、多开、运行条 | `EngineLauncher`（QProcess）；底栏列出运行中游戏（FPS、打开运行时控制、隐私模式） | ✅ | tst_launchplan（桩引擎真实启动）、ui_screenshots_all |
| 4 | 游戏详情页 | `GameDetailPage`：启动、MOD、多实例、运行时、工具、逐游戏显示/音频/字体/翻译/WebDAV | ✅ | ui_screenshots_all |
| 5 | 导入（文件夹/链接/压缩包/镜像/PC-98） | 核心 `local_import` 等；链接 = 符号链接；拖放 | ✅ | tst_core、ui_page_import |
| 6 | 存档备份/还原/导出/PC 兼容导出/导入 | 核心 `save_store / save_codec` | ✅ | tst_core、ui_page_saves |
| 6b | 存档编辑器（Rance 10：全局/存档槽/中断存档备注、预设、全解锁包、备份恢复） | `SaveEditor` → 引擎侧 `modifier_api_*`（离线编译进客户端）；先整目录备份，再暂存写入，只回写变更文件 | ✅ | tst_features（targets/unlock/global 编辑/预设/恢复/变更规则）、ui_screenshots_all |
| 7 | 在线商店 + 条款 | `online_manifest / online_download`；同意条款前核心层拒绝 | ✅ | tst_core、ui_page_store、ui_view_terms |
| 8 | 持久下载/安装队列 | `DownloadQueue`（暂停/继续/重试/落盘） | ✅ | tst_core、ui_page_downloads |
| 9 | MOD/补丁：在线版本列表、增量补丁自动装基础包、本地压缩包、无损卸载、System 4 多入口 | `ModsController` → 核心 `mods_catalog / mods_install`；种类按 `mods_game` 固定；无修正补丁不允许本地安装（与 Windows 一致） | ✅ | tst_features（本地安装/卸载无损、同意拦截）、ui_screenshots_all（在线列表） |
| 10 | 多实例 | 核心 `instances.c` | ✅ | tst_core、ui_view_delete（截图） |
| 11 | 设置：语言/主题/显示/音频/存储 | `AppSettings`（键名同 Windows，读-改-写保留未知键）；帧率 30/60/90/120、VSync、2D 渲染器、音频驱动（含 jack/dummy）、无设备静音回退、MIDI/SoundFont | ✅ | tst_settings、tst_launchplan（planDisplayAudioOverrides）、ui_page_settings |
| 12 | 逐游戏覆盖设置 | `GameDisplayAudioOverrides`、`PerGameFonts`、编码、启动入口 | ✅ | tst_launchplan（launchUsesOverridesAndPrefs）、tst_features（字体） |
| 13 | WebDAV 同步（含逐游戏选择、启动前拉取/退出后上传） | 核心 `webdav_sync.c`；密码存 Secret Service | ✅ | tst_core（配置/迁移）；真实服务器同步未在 CI 测 |
| 14 | 更新检查 + 下载 | 核心 `update_check.c`；匹配 `*-linux-x86_64.flatpak` 资产，下载并校验大小+SHA-256（拒绝 HTML 错误页），提示 `flatpak install --user`；沙箱内只提示，不会误取 Steam Deck AppImage | ✅ | tst_core、tst_features（下载/校验/篡改拒绝） |
| 15 | 运行时控制（倍速、Ctrl 跳过、跳过动画、锁定、快捷指令、作弊码、数值/角色修改、一键强化、UI 缩放、重开、隐藏/显示） | 引擎侧 `cmake/linux/game_modifier_posix.c`（文件邮箱，替代 Win32 实现）；客户端 `RuntimeSession` + `RuntimePage`；预设取自 Windows `ModifierGameCatalog` 导出的 `modifier-catalog.json` | ✅ | tst_runtime（10 项，假引擎）、ui_screenshots_all（桩引擎走真实邮箱） |
| 16 | 实时翻译 / 字幕浮窗 / 注入 | 引擎 → Unix 域套接字（`ALICEHUB_TRANSLATION_PIPE`）→ `TranslationManager` → OpenAI 兼容接口；字幕窗无边框置顶，可锁定穿透、暂停、重译；缓存；API Key 存 Secret Service | ✅ | tst_translation（8 项，含真实引擎侧帧协议探针）、ui_screenshots_all |
| 17 | 性能 HUD | 读取 `ALICEHUB_PERF_TELEMETRY_FILE`（上游引擎已写），运行时页曲线 + 置顶 FPS 浮窗 | ✅（基准测试除外） | tst_runtime（perf）、ui_screenshots_all |
| 18 | 手柄/输入配置 | `controller_profile.c`：16 键映射 + 8 个触屏按钮 16×9 网格；全局/逐游戏 | ✅ | tst_features、ui_view_input |
| 19 | 首次引导 | `OnboardingDialog`（语言/主题 → 在线功能与条款 → 数据位置） | ✅ | ui_view_onboarding |
| 20 | 托盘/通知 | KStatusNotifierItem / KNotification | ✅ | 手测 |
| 21 | 隐私快捷键（隐藏并暂停全部游戏） | KGlobalAccel（Plasma）；其它桌面为窗口内快捷键 + 托盘/底栏按钮；引擎端 hide/show 走邮箱 | ✅ | tst_features（privacy shortcut） |
| 22 | 开发者与诊断、诊断包 | 启动计划试运行（argv/env）、环境报告、诊断 zip（设置脱敏、日志打码） | ✅ | tst_features（脱敏）、ui_view_export |
| 23 | 多语言 zh/en/ja | `I18n.tr(zh,en,ja)` | ✅ | 截图为中文界面 |
| 24 | 数据目录迁移、缓存清理、字体管理、音频诊断 | `Maintenance`：复制+校验后写 `storage-location.json`，重启生效；缓存扫描/清理；字体导入/删除；SDL 音频探测 | ✅ | tst_features、ui_view_migrate、ui_view_cache |

**不移植**：Android 权限/APK/SD 卡流程、iOS IPA/iCloud/文件 App、触屏虚拟按键层（桌面用键鼠/手柄；macOS 版同样未做）。

---

## 4. 架构

### 4.1 分层

```
┌──────────────────────────────────────────────────────────────┐
│ QML 界面层  Kirigami.ApplicationWindow / Pages / Components   │ 全新编写（对标 WinUI Pages / SwiftUI Views）
├──────────────────────────────────────────────────────────────┤
│ C++ 应用层（Qt 对象，线程与事件循环）                          │ 全新编写
│  AppSettings · GameLibrary(+Proxy) · DownloadQueue            │
│  EngineLauncher · RuntimeControlClient · Tray/Notify          │
│  SecretStore(libsecret/KWallet) · PortalHelper                │
├──────────────────────────────────────────────────────────────┤
│ core 适配层 libalicehub-core（C 静态库 + 薄 C++ 封装）          │ 新增：只做“编译与桥接”
│  = 上游 cmake/switch/hub 中与 UI 无关的 .c 文件                 │ 复用，不改或最小补丁
│  + 进度/取消回调桥（替换 progress.c 对 HubApp 的依赖）          │
├──────────────────────────────────────────────────────────────┤
│ 平台层 platform_linux.c（ALICEHUB_LINUX，不定义 HUB_APP）       │ 复用
├──────────────────────────────────────────────────────────────┤
│ 引擎（xsystem4 / xsystem35 / system3 子进程，SDL2）            │ 复用 cmake/linux 构建产物
└──────────────────────────────────────────────────────────────┘
```

原则：**界面全部重写，逻辑尽量不重写，协议/数据格式不变。** Linux 客户端读写的目录、settings.json、存档格式、MOD 标记文件（`.alicehub-*`）与 Steam Deck 版（原 Linux AppImage）兼容；与 Windows 的 `settings.json` 仅共享字段名，目录布局不同（见 §1.5）。

### 4.2 复用 / 重写清单

**复用（编入 libalicehub-core）**——上游 `cmake/switch/hub/` 中 SDL/HubApp 引用计数为 0 的文件（统计正则 `SDL_|hub_draw|HubApp|ui_|picker_|hub_text_prompt|hub_progress`）：

```
model.c  fs_util.c  instances.c  install_transaction.c  local_import.c  import_zip.c  import_iso.c
import_fdi.c  save_storage.c  save_store.c  save_codec.c  save_presets.c  online_manifest.c
online_download.c  online_install.c  mods_catalog.c  mods_install.c  update_check.c
webdav_sync.c  controller_profile.c  support_files.c  support_text.c  runtime_capture.c
```

引用很少的（`progress.c`(7)、`platform_linux.c`(7)、`support_storage.c`(7)、`save_manager.c`、`settings.c`）需小幅解耦：给 `progress.c` 提供回调版实现；`platform_linux.c` 中 `#ifdef ALICEHUB_HUB_APP` 的 `hub_text_prompt / hub_app_suspend_for_child` 由 Qt 侧替代。**这是 P0 第一个验证点**（预计改动小，但我只做了语法级验证，未完成链接）。依赖：libarchive、libcurl（+TLS/系统 CA，`hub_curl_apply_ca`）、cJSON（上游自带）、zlib/lzma。

**重写/新增**：全部 QML 界面；C++ 应用层；RuntimeControlClient；翻译浮窗桥；Secret/Portal 集成。

**仅 Windows/Swift 有、C 核心没有的功能（§3 的 15/16/17/18 等）**：以 Windows `*.cs` 为规格在 C++ 层重写（量不大：`RuntimeControlClient.cs` 366 行、`GameTranslation.cs` 334 行、`InputProfiles.cs`）。

### 4.3 线程模型与上游约束

- UI 线程：QML + 模型；长任务（导入解压、下载、SHA-256、WebDAV）在 `QThreadPool`/专用线程调用 C 核心，进度经队列化信号回 UI；取消用原子标志传给核心回调。
- 遵守上游 AGENTS.md：目录迭代中不得修改条目（先收集、`closedir` 后再改）；下载先暂存再原子发布，Linux 提交前用 `syncfs()` 屏障；Linux 上也要大小写不敏感地查找 `Manual/index.html` 等资源；游戏运行中禁止冲突的存档/安装操作（对应 `RunningGameTracker` 互斥）。

### 4.4 运行时 IPC（Linux）

沿用文件信箱协议：启动时创建 `$XDG_RUNTIME_DIR/alicehub/<instance-id>/`（0700），经 `ALICEHUB_RUNTIME_IPC_DIR` 告知引擎；请求带单调序号，过期/重复丢弃。只需在引擎侧补 POSIX 实现（§3-15）。翻译字幕通道改用同目录下的 Unix 域套接字。

---

## 5. 界面设计（桌面窗口，遵循 KDE HIG；附 GNOME 等价映射）

窗口：默认约 1080×720，最小约 400×360，可缩放/最大化/全屏；使用系统标题栏，不自绘“掌机式”大图标网格或手柄焦点环。键鼠优先（Tab 顺序、快捷键、右键菜单、拖放），手柄仅用于游戏内。

### 5.1 整体框架（`Main.qml`）

```
┌────────────┬────────────────────────────────────────────────┐
│ ▣ AliceHub │ 游戏库            [搜索…] [排序▾] [刷新] [导入]  │ ← 页面工具栏（Kirigami actions）
│────────────│ ┌全部(4)┐收藏│已安装                          │
│ 游戏库   ◀ │ ┌────────────┐ ┌────────────┐                 │
│ 在线商店   │ │ 标题       │ │ 标题       │  卡片网格        │
│ 下载任务   │ │ [System 4] │ │ [System 3.5]│ (CardsLayout)   │
│ 存档管理   │ │ ▶启动   ☆  │ │ ▶启动   ☆  │                 │
│ 导入游戏   │ └────────────┘ └────────────┘                 │
│ ────────── │                                                │
│ 设置       │                                                │
│ 开发者     │ 运行中: 1                    下载任务: 2        │ ← 底部状态条
│ 帮助       │                                                │
└────────────┴────────────────────────────────────────────────┘
```

- **侧边栏 = `Kirigami.GlobalDrawer`**（宽屏常驻/可折叠，窄窗口自动变模态抽屉），取代 Windows 顶部导航按钮。
- **页面区 = Kirigami PageRow**：宽屏下“游戏库｜游戏详情”双列（主-详情），窄屏单列 + 返回。
- 状态/更新横幅 → `Kirigami.InlineMessage` 与 `passiveNotification`（toast）；底部条 = 运行中游戏 + 活动下载（对应 mac 的运行条 / DownloadQueueBar）。
- GNOME 等价：`AdwNavigationSplitView` + 侧栏、`AdwToastOverlay`、`AdwBanner`、`AdwStatusPage`、`AdwPreferencesPage / AdwActionRow`。

### 5.2 各页面

| 页面 | 布局（KDE HIG） | 主要控件 | GNOME 等价 |
|---|---|---|---|
| **游戏库** | 工具栏：搜索、排序、刷新、导入；TabBar：全部/收藏/已安装；自适应卡片网格；空状态 PlaceholderMessage（带“导入游戏”主操作） | CardsLayout、Card（标题+引擎 Chip+启动/收藏）、右键菜单（打开目录/克隆/卸载，后续） | GridView + AdwStatusPage |
| **游戏详情** | 第二列或下一页；头部卡片（封面、标题、引擎 Chip、路径）；操作：启动/结束/打开目录；FormLayout 分组：存档、逐游戏设置、多实例 | FormLayout、ComboBox、CheckBox | AdwPreferencesPage + AdwActionRow |
| **在线商店** | 搜索 + 刷新；条款未同意：PlaceholderMessage → 设置；已启用：目录列表，每项“安装” | CardsListView、SearchField | AdwStatusPage / 列表 |
| **下载任务** | ListView：标题、进度条、状态、暂停/取消 | ItemDelegate | AdwActionRow + GtkProgressBar |
| **存档管理** | FormLayout：实例、存档目标、路径；操作栏：备份/还原/导出 PC 兼容/导入/WebDAV；运行中的游戏对应项禁用 | ComboBox、ActionToolBar、InlineMessage | AdwComboRow + AdwButtonRow |
| **导入游戏** | 居中引导 + 入口（复制文件夹/链接文件夹/压缩包或镜像）+ 拖放；错误用 InlineMessage + “技术详情”折叠 | FolderDialog、FileDialog（走 xdg-desktop-portal）、DropArea | GtkFileDialog / AdwDropTarget |
| **设置** | 单页 FormLayout 分节：常规（语言/主题/托盘）、显示与音频、存储、在线（条款/自动更新/WebDAV）、关于 | ComboBox、SpinBox、CheckBox、PromptDialog（条款） | AdwPreferencesWindow |
| **开发者与诊断** | 日志级别、SDL/GLES 调试、附加参数、引擎可用性检测、导出诊断包 | FormLayout | AdwPreferencesPage |
| **帮助** | 快速上手、链接、F1 局内菜单说明、许可证 | Heading、UrlButton | AdwAboutDialog |
| **运行时控制**（P5） | 覆盖在主窗口上的图层页（Esc/返回关闭），可从详情页或底栏打开：倍速、Ctrl 跳过、锁定开关、游戏专属面板（按 ModifierGameCatalog） | 独立 ApplicationWindow | AdwWindow |
| **首次引导**（P4） | OverlaySheet 多步：语言 → 数据目录 → 在线条款 → 导入 | OverlaySheet | AdwDialog / Carousel |

### 5.3 桌面交互规范

快捷键（计划）：Ctrl+F 搜索、Ctrl+I 导入、Ctrl+, 设置、F5 刷新、Enter 启动、F11 全屏、Ctrl+Q 退出；游戏内 F1 / 手柄 LB+RB 仍由引擎提供。可访问性：控件设 `Accessible.name`，遵循系统字体缩放/高对比度；深浅色随系统（设置可强制）；封面延迟加载并缓存到 `$XDG_CACHE_HOME/AliceHub`。

---

## 6. Linux 平台集成

### 6.1 路径（XDG）

| 用途 | 位置 |
|---|---|
| 游戏/存档/备份/日志 | `$XDG_DATA_HOME/AliceHub`（默认 `~/.local/share/AliceHub`）；可由 `ALICEHUB_DATA_DIR`、便携目录 `AliceHub-data`、`storage-location.json` 覆盖（顺序与 `platform_linux.c` 一致，骨架 `paths.cpp` 已实现） |
| 引导/窗口状态 | `$XDG_CONFIG_HOME/AliceHub` |
| 缓存（封面、目录 JSON） | `$XDG_CACHE_HOME/AliceHub` |
| 运行时 IPC | `$XDG_RUNTIME_DIR/alicehub/<instance>` |
| 引擎二进制 | `$ALICEHUB_ENGINE_DIR` ｜ `$APPDIR/usr/lib/alicehub` ｜ `<exe>/engines` ｜ `/app/lib/alicehub`（Flatpak）｜ `/usr/lib/alicehub` |
| 共享字体/SoundFont | `ALICEHUB_ASSET_DIR` ｜ `$APPDIR/usr/share/alicehub` ｜ `/usr/share/alicehub` |

Flatpak 下 `XDG_DATA_HOME` 指向 `~/.var/app/org.alicehub.AliceHub/data`；若要与 Steam Deck 版共用游戏库，需授权 `--filesystem=~/.local/share/AliceHub` 或在设置里改数据目录。

### 6.2 托盘与通知

- **托盘**：StatusNotifierItem（`KStatusNotifierItem`，DBus `org.kde.StatusNotifierItem`）。KDE 原生；GNOME 需 AppIndicator 扩展，**无托盘时必须正常退化**（关闭窗口 = 退出；“关闭到托盘”仅在检测到 SNI watcher 时可勾选——骨架目前该选项总是可见，属待完善）。菜单：显示窗口 / 退出。
- **通知**：`KNotification`（org.freedesktop.Notifications）；事件：游戏退出/异常退出、下载完成/失败、有新版本；沙箱内走 portal。需补 `alicehub.notifyrc`（骨架暂未包含，缺失时通知静默）。
- 打开文件夹/网址：`QDesktopServices` → xdg-open / portal OpenURI。

### 6.3 开机自启（可选，默认关）

写 `~/.config/autostart/org.alicehub.AliceHub.desktop`（`Exec=alicehub-linux --background`）；Flatpak 内用 `org.freedesktop.portal.Background`。启动器本身无需自启，主要用于“后台继续下载/同步”。

### 6.4 Wayland + X11

- Qt 6 自动选择 xcb/wayland；`setDesktopFileName("org.alicehub.AliceHub")` 保证 Wayland app-id 与 .desktop/图标匹配（骨架已做）。
- **游戏窗口是引擎自己的 SDL2 窗口**（SDL2 动态加载 Wayland/X11，上游 AppImage 已按此构建）；客户端不嵌入游戏、不抢全局焦点。“返回游戏窗口”在 Wayland 上无法任意聚焦他窗 → 用 xdg-activation 令牌，X11 才可直接 raise。
- 全局快捷键：Wayland 用 GlobalShortcuts portal；不可用则隐藏该功能（不使用 X11 专有抓取）。
- HiDPI/分数缩放由 Qt 6 处理；封面按 devicePixelRatio 选图。手柄焦点不由客户端处理（与掌机版的本质区别）。

### 6.5 打包

| 形式 | 做法 | 备注 |
|---|---|---|
| **Flatpak（主推）** | runtime `org.kde.Platform//6.11`（Qt 6.11.3、KF6 6.32；6.8 已被 Flathub 标记 EOL，所以升级）；app-id `org.alicehub.AliceHub`；模块：libarchive、curl+TLS、三个引擎（沿用 `cmake/linux` 的静态依赖配置）、客户端；权限：wayland、fallback-x11、dri、手柄（`--device=all`）、pulseaudio、network、StatusNotifierWatcher；游戏目录经 portal 授权，**不申请 --filesystem=host** | `packaging/org.alicehub.AliceHub.yml`：KDE 6.8 运行时 + QtKeychain 模块 + 上游 `cmake/linux` 引擎模块 + 本客户端 |
| **AppImage** | 沿用 `cmake/linux/build-appimage.sh`（linuxdeploy + qt 插件）；客户端放 `usr/bin`、引擎放 `usr/lib/alicehub`；glibc 2.35+ 与上游一致 | 与现有 Hub AppImage 并存：不同文件名/app-id |
| **deb**（Debian 13 / Ubuntu 24.04+） | CMake `install()` 已含 bin/desktop/metainfo/icon；Depends 见 §7.1；`cpack -G DEB` | Ubuntu 22.04 的 Qt/KF 太旧，不在 deb 目标内（用 Flatpak） |
| 分发渠道 | GitHub Releases 附 Flatpak bundle / AppImage / deb；可在 `scripts/` 自建源中加 flatpak repo | 与 store.000.moe 现有思路一致 |

元数据：`data/org.alicehub.AliceHub.desktop`（Categories=Game;Qt;KDE;，含 Import 动作）、`.metainfo.xml`、`.svg`（骨架已提供）。上游 GPL-2.0，需随包带 `licenses/`（上游 `collect-licenses.sh`）。

### 6.6 安全与合规

- 不内置、不托管任何游戏数据；在线下载默认关闭，条款确认后才可用，沿用上游清单与 SHA-256 校验。
- 翻译 API Key、WebDAV 密码存 Secret Service/KWallet，**不写入 settings.json**。
- 解压路径防目录穿越（上游 `ZipEntryNames.cs` / `import_zip.c` 已有规则，复用核心）；子进程环境变量白名单化。

---

## 7. 构建

### 7.0 构建环境（KDE 6.11 SDK）

CI 的 Build + test 作业在 `ghcr.io/flathub-infra/flatpak-github-actions:kde-6.11` 容器里运行 `linux-desktop/tools/flatpak-build-test.sh`：先用 flatpak-builder 构建清单里的 libsecret / QtKeychain 到 /app，再在 `org.kde.Sdk//6.11` 内配置、编译、跑全部 ctest（含 `ui_screenshots_all`）。这样测试环境与发布的 Flatpak 使用同一套 Qt 6.11 / KF6 6.32。适配 Qt 6.9+/KF6 6.8+ 的弃用项：`QSortFilterProxyModel::invalidateFilter` → `begin/endFilterChange`、`KLocalizedContext` → `KLocalizedQmlContext`（均按版本条件编译，Qt/KF 6.8 仍可构建）。

### 7.1 依赖（Debian 13 / Ubuntu 24.04+，本地开发用）

```bash
sudo apt install cmake ninja-build g++ pkg-config extra-cmake-modules \
  qt6-base-dev qt6-declarative-dev qt6-tools-dev \
  libkirigami-dev libkf6i18n-dev libkf6coreaddons-dev \
  libkf6statusnotifieritem-dev libkf6notifications-dev \
  qml6-module-org-kde-kirigami qml6-module-org-kde-desktop \
  qml6-module-qtquick-controls qml6-module-qtquick-layouts qml6-module-qtquick-dialogs \
  qml6-module-qtquick-templates qml6-module-qtquick-window qt6-wayland
# C 核心、封面与密钥环：
sudo apt install libarchive-dev libcurl4-openssl-dev zlib1g-dev libsdl2-dev \
  qtkeychain-qt6-dev qt6-image-formats-plugins python3
```

### 7.2 编译与运行

```bash
cd linux-desktop
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure        # 单元测试 + 页面加载
ALICEHUB_ENGINE_DIR=/path/to/engines ./build/alicehub-linux   # xsystem4 / xsystem35 / system3 所在目录
./build/alicehub-linux                         # 正常窗口
./build/alicehub-linux --page=settings         # 直达某页
ALICEHUB_DATA_DIR=/tmp/demo QT_QPA_PLATFORM=offscreen \
  ./build/alicehub-linux --screenshot=out.png  # 无显示环境截图
```

### 7.3 实际构建结构

```
linux-desktop/
├─ CMakeLists.txt             # C/C++23；生成封面索引；alicehub_desktop_app 静态库 + alicehub-linux + tests
├─ core/                      # 上游 C 核心原样编译（不改上游文件）
│  ├─ CMakeLists.txt          #   alicehub_desktop_core / _save_codec / _libsys4 三个静态库
│  ├─ desktop_shim.c          #   替代 HubApp 的 3 个桩函数 + 在线同意开关 + 内置在线目录访问
│  └─ desktop_core.h          #   C++ 侧统一头文件（C++23 下 atomic_bool ≡ std::atomic<bool>）
├─ src/                       # Qt/C++ 应用层（见 §8）
├─ qml/                       # Kirigami 界面
├─ tests/                     # QtTest：tst_settings / tst_library / tst_launchplan / tst_core + 8 个页面加载用例
├─ tools/gen_artwork_index.py # 复用 cmake/switch/generate_artwork.py:artwork_index() 生成封面别名表
└─ data/  packaging/  docs/screenshots/
```

除文末“Linux / Steam Deck 更名”一节所列改动外不改动上游逻辑；Steam Deck AppImage（`cmake/linux`）与 Switch 构建继续由 build.yml 构建。CI：并入 `.github/workflows/build.yml`（作业 `changes` / `linux-test` / `linux-flatpak`；仅在 `linux-desktop/**`、`cmake/switch/hub/**` 等相关路径变化时运行，v* 标签与手动触发总是运行）。

---

## 8. 实现状态（v1.0）

§3 的 24 项全部实现。v0.2 之后新增的模块：

| 模块 | 文件 | 说明 |
|---|---|---|
| 引擎 POSIX IPC | `cmake/linux/game_modifier_posix.c`、`cmake/linux/CMakeLists.txt`（`ALICEHUB_DESKTOP_POSIX_IPC`，默认 ON） | 修改器邮箱 + 翻译套接字；只有启动器设置 `ALICEHUB_RUNTIME_IPC_DIR` / `ALICEHUB_TRANSLATION_PIPE` 时才生效，AppImage Hub 行为不变；Switch 构建不定义该宏 |
| 运行时控制 | `src/runtimecontrol.*`、`qml/pages/RuntimePage.qml` | IPC 目录 `$XDG_RUNTIME_DIR`（无则 `/tmp/alicehub-<uid>`，校验属主与符号链接）；System 3.5 锁定写入偏好并随启动传入 |
| 翻译 | `src/translation.*`、`qml/components/SubtitleWindow.qml`、`qml/pages/TranslationPage.qml` | 设置与 Windows `TranslationSettings` 同名同结构 |
| 音频探测 | `src/audioprobe.*` | 无输出设备且开启回退时以 `SDL_AUDIODRIVER=dummy` 启动 |
| MOD / 存档编辑 / 输入 / 维护 / 快捷键 | `src/gamefeatures.*`、对应 QML 页面 | 见 §3 |
| 截图与 UI 集成测试 | `tools/screenshots/` | 占位游戏目录 + 仓库内全解锁存档包 + 桩引擎（讲真实的邮箱/遥测/翻译协议）+ 本地假 OpenAI 服务 |

**测试**（`ctest`，23 项）：
- 单元：tst_settings、tst_library、tst_launchplan（17）、tst_core、tst_runtime（10）、tst_translation（8）、tst_features（14）。
- 界面：`ui_page_*`（8 页）、`ui_view_*`（输入、翻译、引导、迁移、缓存、条款、诊断导出 7 个视图/对话框），QML 报错即失败。
- `ui_screenshots_all`：用样例数据截取全部页面、子页面和对话框（含运行时控制、字幕窗、FPS 浮窗）。

**已知限制**：
1. 没有可再分发的游戏数据，游戏内的实际效果（锁血、改数值、注入翻译等）没有用真实游戏跑过；协议两端分别用假引擎/桩引擎和引擎侧代码探针测试。
2. 渲染基准测试（Windows `--render-benchmark`）未移植：Linux 版 xsystem4 走 GLES，没有对应的基准入口。
3. Windows 输入配置里的摇杆死区/灵敏度不在共享的 `controller_profile` 格式中，Linux 不提供（Switch/Steam Deck 同样没有）。
4. 全局快捷键只在有 kglobalaccel 的桌面（Plasma）可用；GNOME 等只在窗口内生效（未实现 xdg-desktop-portal GlobalShortcuts）。
5. Wayland 下字幕窗、FPS 浮窗不能保证置顶或指定位置（由合成器决定）。
6. 在线 MOD 安装、WebDAV 真实同步依赖外部服务器，CI 只测本地安装、配置和拦截逻辑。
7. 界面文字为内联三语，未接 .po。

截图：`docs/screenshots/`（由 `tools/screenshots/make-screenshots.sh` 生成）。

## 9. 分阶段计划

| 阶段 | 目标 | 验收 | 估时 |
|---|---|---|---|
| **P0 验证**（~1 周） | ① 把 §4.2 白名单 C 文件编成 `libalicehub-core.a`（`-DALICEHUB_LINUX`，去 HubApp 依赖），C++ 调用 `hub_library_scan`；② 本地构建上游 `cmake/linux` 引擎，由骨架启动一个自备游戏 | 单元测试通过；能启动并退出游戏，存档落在正确目录 |
| **P1 可用的启动器**（~2 周） | 库/详情/设置/托盘/通知/三语；目标解析走核心；运行条；日志；快捷键 | 现有 AppImage 版数据目录可直接读取；KDE/GNOME Wayland + X11 手测 |
| **P2 导入与存档**（2–3 周） | 导入（复制/符号链接/压缩包/镜像）、存档备份/还原/PC 兼容导出、逐游戏设置 | 与 Windows 导出的 PC 兼容存档互通；防目录穿越用例通过 |
| **P3 在线与 MOD**（2–3 周） | 目录/清单/下载队列（暂停/恢复/重试）、条款流程、MOD/补丁、多实例 | 断点/校验失败/磁盘满用例；重启后队列恢复 |
| **P4 完善与分发**（~2 周） | WebDAV、更新提示、首次引导、诊断包、Flatpak/AppImage/deb、.po、无障碍 | AppStream/desktop 校验通过；Flathub 提交就绪 |
| **P5 高级功能**（3–4 周） | 引擎侧 POSIX 修改器 IPC → 运行时控制窗口；翻译字幕；性能 HUD；输入配置；全局快捷键(portal) | 与 Windows 同游戏面板行为一致（以 `ModifierGameCatalog` 为准）；需向上游提交引擎补丁 |

**进度（v1.0）**：P0–P5 全部完成（见 §3 / §8）；剩余见 §8“已知限制”。

**风险**：① C 核心与 HubApp 耦合比预期深 → 降级为对少数文件打补丁并向上游提 PR；② 上游迭代很快（Windows/macOS 仍在密集提交），需用 submodule 固定版本并持续对表 `macos/FEATURE_PARITY`；③ Wayland 下“聚焦游戏/全局热键/托盘”能力因合成器而异，已设计退化路径；④ 引擎侧修改器/翻译需要上游接受补丁；⑤ 估时为粗估，未含引擎构建环境排障。

---

## 10. 与现有 Linux Hub 的关系

本客户端是官方 **Linux 版**；原 SDL/手柄 AppImage 更名为 **Steam Deck 版**并继续发布（掌机/手柄形态仍有用户）。两者共用数据目录与引擎，可并存。命名：二进制 `alicehub-linux`、app-id `org.alicehub.AliceHub`；Steam Deck 版的 desktop 为 `alicehub-steamdeck.desktop`，不冲突。

### Linux / Steam Deck 更名（发布与兼容）

| 项目 | Linux（本客户端） | Steam Deck（原“Linux”） |
| --- | --- | --- |
| CI | `build.yml` 作业 `linux-test`（Build + test，在 KDE 6.11 SDK 内构建并跑 ctest）、`linux-flatpak`（Build Linux Flatpak，KDE 6.11）；由 `changes` 路径过滤 | `build.yml` 作业 `steamdeck`（Build Steam Deck AppImage） |
| CI 产物 | `AliceHub-linux-x86_64`（`AliceHub-<sha>-linux-x86_64.flatpak`） | `AliceHub-steamdeck-x86_64`（`AliceHub-<sha>-steamdeck-x86_64.AppImage`） |
| 自建源 | `store.000.moe/linux-flatpak/latest.json` | `store.000.moe/steamdeck/latest.json`；`linux/latest.json` 保留为兼容别名 |
| 更新匹配 | `linux-x86_64.flatpak` | 先 `steamdeck-x86_64.AppImage`，旧发布回退 `.AppImage` |
| 界面标识 | KDE 应用 “AliceHub” | 窗口标题 “AliceHub Steam Deck”、徽标 “STEAM DECK HUB”、平台名 “Steam Deck” |

兼容性：旧版 Steam Deck（当时叫 Linux）客户端按“第一个 `.AppImage` 资产”和 `linux/latest.json` 更新，因此 Linux 版刻意不用 AppImage 格式，且 `linux/latest.json` 继续指向 Steam Deck AppImage；数据目录（`~/.local/share/AliceHub`）与 `ALICEHUB_DATA_DIR` 不变。

### 发版与版本号

- 发版由 `.github/workflows/build.yml` 的 `release` → `stores` → `site` 作业完成（见仓库根目录 `RELEASING.md`）：一条命令 `gh workflow run build.yml --ref main -f release=true`，所有平台产物（含本客户端的 `AliceHub-<sha>-linux-x86_64.flatpak`）会被改成既有资产名、生成 `SHA256SUMS.txt` 后发布到 GitHub Release，随后同步自建软件源（`linux-flatpak/latest.json`、`steamdeck/latest.json` 及兼容别名 `linux/latest.json` 等）并重新部署官网。
- Release 标签是 7 位提交 SHA（各客户端更新检查的既有约定）；本客户端的更新检查按提交比较，不读版本字符串。版本号不再带 `main-` 前缀（Android 的 `main-<sha>` 与 `<sha>` 视为同一版本）。
- `build.yml` 的 `linux-test` / `linux-flatpak` 在发版（手动触发或 SHA 标签）时总会运行；发版作业要求它们成功。
