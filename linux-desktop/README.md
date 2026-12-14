# AliceHub Linux 桌面客户端（Qt 6 / Kirigami）

普通桌面窗口形态的 AliceHub Linux 客户端（KDE 技术栈，GNOME 下同样可用），页面结构对标 Windows / macOS 客户端；
与现有的手柄 / 掌机风格 SDL Hub（AppImage）**并存**，共用同一数据目录、引擎与 C 核心。设计与实现状态见 [DESIGN.md](DESIGN.md)。

## 构建

Debian 13 / 同等 Qt 6.8 + KF6 环境（依赖清单见 DESIGN.md §7.1 或 `.github/workflows/linux-desktop.yml`）：

```bash
cmake -S linux-desktop -B build-desktop -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-desktop
ctest --test-dir build-desktop --output-on-failure
```

## 运行

```bash
# 引擎（xsystem4 / xsystem35 / system3）可来自上游 cmake/linux 构建或 AppImage 的 usr/bin
ALICEHUB_ENGINE_DIR=/path/to/engines ./build-desktop/alicehub-linux
./build-desktop/alicehub-linux --page store                 # 直达某页
./build-desktop/alicehub-linux --game "xsystem4/<文件夹名>"  # 打开某游戏详情
QT_QPA_PLATFORM=offscreen ./build-desktop/alicehub-linux --page library --screenshot out.png
```

数据目录与 AppImage Hub 相同：`$ALICEHUB_DATA_DIR` > `$ALICEHUB_ROOT` > 可执行文件旁的 `AliceHub-data` > `$XDG_DATA_HOME/AliceHub`。

## 截图

`docs/screenshots/` 下的截图由 `--screenshot` 离屏生成，使用的是占位游戏目录（假的 .ain / ALD / DAT 文件，不含任何游戏数据），封面来自仓库内置图标。

| 游戏库 | 游戏详情 | 在线商店 |
|---|---|---|
| ![](docs/screenshots/library.png) | ![](docs/screenshots/game-detail.png) | ![](docs/screenshots/store.png) |

## Flatpak

`packaging/org.alicehub.AliceHub.yml`（KDE 6.8 运行时）。引擎模块构建时需要联网（上游 `cmake/linux` 使用 FetchContent），因此本地构建需加 `--share=network` 的 build-args（已写在清单里），不能直接提交 Flathub。
