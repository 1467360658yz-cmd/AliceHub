# AliceHub Linux 桌面客户端（Qt 6 / Kirigami）

普通桌面窗口形态的 AliceHub Linux 客户端（KDE 技术栈，GNOME 下同样可用），页面结构对标 Windows / macOS 客户端；
这是 AliceHub 官方的 **Linux 版**（发布为 `AliceHub-<sha>-linux-x86_64.flatpak`）；原来手柄 / 掌机风格的 SDL Hub AppImage 现为 **Steam Deck 版**（`AliceHub-<sha>-steamdeck-x86_64.AppImage`）。两者**并存**，共用同一数据目录、引擎与 C 核心。设计与实现状态见 [DESIGN.md](DESIGN.md)。

## 构建

最低要求 Qt 6.8 + KF6 6.8（Debian 13 即可）；官方发布与 CI 使用 **KDE 6.11 运行时（Qt 6.11、KF6 6.32）**。依赖清单见 DESIGN.md §7.1。

在与 Flatpak 完全相同的 SDK 里构建并跑 ctest（需要 flatpak、flatpak-builder 与 `org.kde.Sdk//6.11`）：

```bash
linux-desktop/tools/flatpak-build-test.sh        # 依赖构建到 /tmp/alicehub-fb-deps，输出到 build-desktop/
```

或在本机 Qt/KF6 环境直接构建：

```bash
cmake -S linux-desktop -B build-desktop -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-desktop
ctest --test-dir build-desktop --output-on-failure
```

## 运行

```bash
# 引擎（xsystem4 / xsystem35 / system3）可来自上游 cmake/linux 构建或 Steam Deck AppImage 的 usr/bin
ALICEHUB_ENGINE_DIR=/path/to/engines ./build-desktop/alicehub-linux
./build-desktop/alicehub-linux --page store                 # 直达某页
./build-desktop/alicehub-linux --game "xsystem4/<文件夹名>"  # 打开某游戏详情
./build-desktop/alicehub-linux --game "xsystem4/<文件夹名>" --view runtime   # 启动并打开运行时控制
#   --view: runtime | mods | saveeditor | input | translation | onboarding | migrate | cache | terms | export | delete
QT_QPA_PLATFORM=offscreen ./build-desktop/alicehub-linux --page library --screenshot out.png
```

功能：游戏库 / 详情 / 导入 / 存档管理与存档编辑器（Rance 10）/ 在线商店与下载队列 / MOD 与补丁 / 多实例 /
运行时控制（倍速、跳过、锁定、快捷指令、作弊码、数值与角色修改、UI 缩放、隐藏暂停）/ 实时翻译与字幕窗 /
性能 HUD 与 FPS 浮窗 / 手柄映射 / WebDAV 同步 / 更新下载 / 首次引导 / 隐私快捷键 / 数据迁移、缓存清理、字体、
音频诊断 / 诊断包。完整对照表与已知限制见 DESIGN.md §3、§8。

数据目录与 Steam Deck 版相同：`$ALICEHUB_DATA_DIR` > `$ALICEHUB_ROOT` > 可执行文件旁的 `AliceHub-data` > `$XDG_DATA_HOME/AliceHub`。

## 截图

`docs/screenshots/` 由 `tools/screenshots/make-screenshots.sh <alicehub-linux> <输出目录>` 离屏生成（`ctest` 的
`ui_screenshots_all` 也会跑一遍）：占位游戏目录（假的 .ain / ALD / DAT，不含游戏数据）、仓库自带的 Rance 10 全解锁存档包、
讲真实 IPC 协议的桩引擎（`stub_engine.py`）和本地假翻译服务（`fake_llm.py`）。

| 运行时控制 | 游戏详情 | 存档编辑器 |
|---|---|---|
| ![](docs/screenshots/runtime-rance-vi.png) | ![](docs/screenshots/game-detail-rance-x.png) | ![](docs/screenshots/save-editor-rance-x.png) |
| MOD 与补丁 | 实时翻译 | 字幕窗 |
| ![](docs/screenshots/mods-rance-x.png) | ![](docs/screenshots/translation-rance-x.png) | ![](docs/screenshots/runtime-rance-x-subtitleWindow.png) |

## Flatpak

`packaging/org.alicehub.AliceHub.yml`（KDE 6.11 运行时：Qt 6.11、KF6 6.32）。引擎模块构建时需要联网（上游 `cmake/linux` 使用 FetchContent），因此该模块带 `--share=network` 的 build-args（已写在清单里），不能直接提交 Flathub。清单另外构建 libsecret 与 QtKeychain：

```bash
flatpak-builder --user --install --force-clean build-flatpak linux-desktop/packaging/org.alicehub.AliceHub.yml
flatpak run org.alicehub.AliceHub
```
