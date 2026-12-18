# macOS 实验版：安装、构建与发布

本移植面向 Apple Silicon（`arm64`）和 Intel（`x86_64`）Mac（macOS 13+）。最新构建产物可从 [Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) 或 [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml) 获取，或按本文步骤从源码构建。应用不包含游戏本体；包内包含启动器所需的上游图标、字体、许可和配套资源。

## 直接安装完整应用（无需编译）

**普通用户从 [Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) 或 [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml) 按机型芯片下载最新 `AliceHub-macos-arm64`（Apple Silicon）或 `AliceHub-macos-x86_64`（Intel）构建产物中的 ZIP 即可。它包含已构建好的 `AliceHub.app` 和三个游戏引擎，不需要安装 Xcode、Python 或另行下载引擎。** 游戏本体需自行准备。

### 首次安装

1. 确认系统为 macOS 13 或更新版本，并在左上角苹果菜单 → **关于本机** 查看芯片类型：Apple M 系列对应 `arm64`，Intel 处理器对应 `x86_64`。
2. 下载对应架构的 `AliceHub-*-macos-arm64.zip` 或 `AliceHub-*-macos-x86_64.zip`（本地打包脚本输出 `AliceHub-macOS-<arch>.zip`）。不要选择 `AliceHub-macOS-source.zip` 或 GitHub 自动生成的 `Source code`；这些是供开发者使用的源码。
3. 打开 Finder 的“下载”文件夹，双击 ZIP 解压，得到 `AliceHub.app`。Finder 可能隐藏 `.app` 后缀而只显示 `AliceHub`，这是同一个应用。
4. 将解压出的 `AliceHub.app` 拖到 Finder 侧边栏的“应用程序”（Applications，即 `/Applications`）。如系统要求确认写入权限，按系统提示处理。
5. 从“应用程序”打开 AliceHub；不要继续运行“下载”文件夹里的副本。
6. 在应用中选择“导入游戏”，导入自己有权使用的游戏文件，再从游戏库启动。安装包包含引擎，但不包含游戏本体。

本下载是 ZIP，不是带“应用程序”快捷方式的 DMG；手动拖入 Finder 的“应用程序”即可。安装成功后可以删除下载 ZIP 和“下载”文件夹里的多余应用副本，保留 `/Applications/AliceHub.app`。

### 首次打开受系统限制

本实验包仅使用 ad-hoc 签名，未经 Apple Developer ID 签名及公证。完整构建版不等于已公证版，下载后仍可能被 macOS 安全检查阻止。

如果提示“无法验证开发者”或应用未经公证，确认下载来源可信且文件未遭篡改后，可以对 **AliceHub 这个应用** 单独允许打开：

1. 先从“应用程序”尝试打开 AliceHub，让系统显示拦截提示。
2. 打开苹果菜单 → **系统设置 → 隐私与安全性**（繁体系统为“隱私權與安全性”）。
3. 向下滚动到“安全性”，找到 AliceHub 被阻止的提示，点击 **“仍要打开”**（Open Anyway；繁体系统可能显示“強制打開”）。
4. 按系统提示验证身份，再在确认对话框点击“打开”。之后通常可以正常双击启动。

这是为单个应用添加例外，不需要关闭 Gatekeeper 或 SIP。若没有该按钮，或提示已发现恶意软件、文件损坏，请保留具体错误并检查下载完整性，不要把所有拦截都当成未公证问题。校验值一致也不代表应用已获 Apple 安全认证。

步骤依据 [Apple 官方说明：在 Mac 上安全地打开 App](https://support.apple.com/zh-cn/102445)。也可以按本文后面的步骤从源码构建。

### 可选：核对下载完整性

下载 `SHA256SUMS.txt`，在下载目录执行 `shasum -a 256 AliceHub-macOS-<arch>.zip`（或对应 Release 文件名），与同名条目比较。若应用包、源码包、`BUILD-INFO.txt` 和校验文件均已下载，可运行 `shasum -a 256 -c SHA256SUMS.txt`。安装应用本身不需要下载源码包。

## 功能与操作

### 下载队列与补丁安装

游戏、MOD、汉化补丁和无码补丁共用主窗口的下载队列。补丁页点击“加入下载队列”后即可返回游戏库；MOD 页选择在线版本或安装最新版本，会把安装计划交给同一队列，不需要停留在弹窗等待。

- 可以添加多个任务，当前逐项下载与安装；设置中的“并发下载数”控制单项下载的连接数，不代表同时安装多个游戏。
- 主窗口底部统一查看任务、百分比和已下载／总大小，例如 `13% · 0.29 GB / 2.13 GB`；总大小未知时不显示虚假的百分比。
- **暂停下载**：保留任务和缓存，之后点“继续下载”；其他等待任务可以继续。
- **取消任务**：经确认后退出待下载队列，不会自动恢复；缓存保留，可从历史记录“重新加入”。暂停与取消均不会删除已安装游戏或存档。
- 等待任务可选“下一个下载”；失败任务可重试，完成／取消记录可清除。
- 离开详情页、缩小或关闭主窗口后，只要应用仍在运行，队列可继续工作。完全退出后不会继续下载，重新启动需手动继续未完成任务。
- 游戏运行、导入或其他传输占用时，暂不启动下一个下载／安装任务；同一目标上的重复或冲突操作会受限。MOD 页面不再重复放置整套队列 UI。

### 多游戏同时运行

可以依次启动不同游戏，各自使用独立引擎进程。主窗口底部横向显示“游戏图标＋名称＋×”；点击名称显示对应游戏，点击“×”结束该游戏，不影响其他游戏。结束前请先在游戏内存档，“×”不会自动保存进度。为避免存档冲突，同一游戏或共用同一存档路径的实例不能重复启动。

### 自定义隐藏与恢复快捷键

打开右上角“设置”，找到“隐藏与暂停快捷键”，点击组合键按钮后按下新组合键即可保存。至少包含 Command、Control 或 Option 之一；Esc 取消录制，“恢复默认”恢复 `Control + Option + Command + H`。组合键被占用时会提示，原快捷键保持不变。

快捷键全局生效：隐藏 AliceHub 与其启动的游戏窗口，并暂停这些游戏进程及声音；AliceHub 隐藏期间也不显示在 Dock。再次按同一快捷键恢复窗口与游戏执行。**这是隐藏／暂停与恢复，不是退出游戏，也不是自动存档。** AliceHub 本身仍运行，下载队列遵循上面的调度规则；其他应用及其声音不受控制。

隐藏前会暂停引擎的 CoreAudio 输出队列，恢复进程后重新启动音频输出，保留游戏内的音量、静音及播放状态。更新后必须重新启动游戏，已运行的旧引擎不会自动加载此修复。

隐藏／恢复仍为实验功能。旧游戏进程未载入新版控制时，需要先存档后重新启动游戏；遇到确认超时会显示错误，不能保证所有引擎、全屏或睡眠唤醒场景均恢复成功。

## 更新、数据与回滚

1. 先保存并关闭所有游戏，再完全退出 AliceHub。
2. 下载新版应用 ZIP 并解压。
3. 将新的 `AliceHub.app` 拖入“应用程序”，Finder 提示存在同名应用时选择“替换”。不要选择“保留两者”，也不要改名为 AliceHub 2 等并行运行。
4. 从“应用程序”重新打开 AliceHub。

手动拖放替换不会自动保存旧应用。需要回滚时，更新前自行保留旧版 ZIP，或使用下面会备份旧应用的安装脚本。

用户资源默认位于 `~/Library/Application Support/AliceHub`：游戏、存档、下载缓存和日志不会随着 `.app` 替换而删除。升级前应备份该目录，尤其是存档。外部导入目录也应单独备份。

从源码目录可以使用安装脚本：

```bash
bash macos/install.sh /path/to/AliceHub.app
```

脚本验证 Bundle ID 和签名、检查主应用是否运行，将旧应用备份至数据目录的 `BuildBackups`，再替换标准安装位置。它不是自动在线更新服务，也不代替用户先关闭游戏。写入 `/Applications` 需要当前用户有相应权限。

回滚时关闭所有游戏与应用，用保留的旧 `.app` 替换当前应用。此操作只回滚程序，不自动回滚数据格式；必要时使用升级前的数据备份。不要删除原始数据来解决启动问题。

## 从源码构建

需要 Mac（Apple Silicon 或 Intel）、完整 Xcode/macOS SDK、已选中的 Xcode 命令行工具、Python 3（含 venv/pip）及网络（构建 Intel 版建议额外安装 `nasm` 以启用 JPEG SIMD）。先在 Xcode 中完成其首次启动配置。可用 `xcode-select -p` 和 `xcodebuild -version` 检查环境。

```bash
git clone https://github.com/TomorrowX6/AliceHub.git
cd AliceHub
# 默认构建当前宿主架构；若在 Apple Silicon 上交叉构建 Intel 版：
# ALICEHUB_MAC_ARCH=x86_64 bash macos/build.sh --rebuild-engines
bash macos/build.sh --rebuild-engines
```

脚本会创建本地 Python 工具环境，构建依赖及三个引擎，再运行 Xcode Release 构建。首次运行需要下载依赖，耗时取决于网络和机器。引擎依赖由 `cmake/macos/deps/CMakeLists.txt` 等文件定义；Python 构建工具当前未全部锁定版本，因此不承诺逐字节可重现。

输出：`build-macos-native.noindex/Build/Products/Release/AliceHub.app`。

共享页面修改需要同步更新适配脚本，再生成页面和 Xcode 工程：

```bash
python3 macos/Scripts/port-pages.py
# XcodeGen 2.49.0 required; alternatively set XCODEGEN=/path/to/xcodegen
python3 macos/Scripts/generate-project.py
bash macos/build.sh
```

## 发布前验证

```bash
bash macos/Tests/run.sh
bash macos/Tests/run-queue.sh
xcrun swiftc macos/App/MacGameSessions.swift macos/App/MacGameBundle.swift macos/Tests/SessionChecks.swift -o /tmp/AliceHub-SessionChecks
/tmp/AliceHub-SessionChecks
python3 macos/Tests/run-upstream.py
codesign --verify --deep --strict build-macos-native.noindex/Build/Products/Release/AliceHub.app
```

还需手动验证实际游戏启动、存档读写、音频、中文、窗口大小、下载中断及隐藏/恢复。自动检查通过不能替代真实交互验证。隐藏/恢复曾有失败报告，目前仍为实验性；Intel、长时间运行、睡眠唤醒及其他平台回归尚未全面验证。

## 打包与 GitHub 部署

先提交源代码并从该提交构建应用，再打包：

```bash
bash macos/package-release.sh
```

输出目录 `build-macos-release` 包含：

- `AliceHub-macOS-<arch>.zip`（`arm64` 或 `x86_64`）：可解压安装的 `.app`。
- `AliceHub-macOS-source.zip`：对应 Git 提交的源码及构建脚本。
- `BUILD-INFO.txt`：源码提交、版本、工具版本和四个可执行文件的校验值。
- `SHA256SUMS.txt`：以上三个文件的 SHA-256。

打包脚本检查签名、目标架构（`arm64` 或 `x86_64`）和已跟踪源码是否干净；它不会自动重建，也无法证明输入应用与 HEAD 相同，因此发布者必须先完成上述构建步骤。源码依赖仍需按构建脚本下载，源码 ZIP 不含第三方构建缓存。

在贡献者 fork 的 Releases 页面选择 Draft a new release：

1. 创建唯一的实验版 tag，并指向已验证的源码提交。
2. 标题标明 macOS / arm64 & x86_64 / Experimental；勾选 pre-release，不设置为正式最新版。
3. 上传上述四个文件，说明本次构建是否重建引擎、是否复用第三方依赖、已完成与未完成的测试。
4. 发布后核对附件名称、下载链接和源码 tag，再将链接补充到 PR。

原生应用无需部署网页服务器。这里的“部署”指 GitHub 预发布分发与用户安装；自动更新、Developer ID 签名及 Apple 公证尚未配置。正式发布应由维护者安排证书、公证流程及跨版本验证，本实验流程不会请求或保存签名凭据。

工程定义在 `macos/project.yml`，用 XcodeGen 2.49.0 生成。应用标识固定为 `io.github.alicehub.macos`，原生旧版偏好设置自动迁移；游戏、存档仍使用原 Application Support/AliceHub 目录。退出时等待游戏退出与存档上传；上传失败会保留应用以便处理。
