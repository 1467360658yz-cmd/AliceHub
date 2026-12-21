# AliceHub for HarmonyOS NEXT

AliceHub 的 **HarmonyOS NEXT（纯血鸿蒙）** 原生客户端，基于 **ArkTS + Stage Model + Native C++ NAPI + SDL3 (OpenGL ES 3)** 构建，完整支持 **System 4 (`xsystem4`)**、**System 3.5 (`xsystem35`)** 与 **System 1–3 (`system3`)** 三大引擎，覆盖 173 款内置目录作品及本地导入游戏。

## 系统要求

- **操作系统**：HarmonyOS NEXT 5.0.4 (API 16) 及以上
- **架构**：`arm64-v8a`（手机 / 平板 / 2in1 设备）
- **Bundle ID**：`io.github.alicehub`

## 功能特性

- **三引擎原生渲染**：通过 `XComponent(SURFACE)` 承载 `SDL3` + OpenGL ES 3 原生画面，横屏沉浸式全屏运行并保持屏幕常亮
- **完整游戏库**：同步 173 款作品目录（中 / 英 / 日三语标题、图标、发行日期、别名搜索与正版购买链接）
- **本地与在线管理**：支持 ZIP / 7z / RAR / TAR / ISO 压缩包导入（`libarchive`）、在线安装/补丁/MOD/去码补丁与全 CG 存档包
- **游戏内悬浮菜单**（点按可拖动的应用图标，或使用系统返回手势打开）
  - 游戏倍速支持 `0.5x` 至 `5.0x`，提供六档预设。拖动可预览，取消或返回会恢复原速。System 1–3 不显示倍速与混音器
  - Ctrl 剧情快进、屏幕常亮和悬浮图标显隐开关
  - 即时存档（10 个独立槽位、缩略图预览与删除二次确认，System 4）
  - 独立混音器（主音量 / BGM / SE，System 4 另有角色语音）
  - 一键纯净截图（保存至应用沙箱 `files/screenshots/`，不含悬浮 UI）
  - 画面超分热切换（Anime4K / AMD FSR / CAS / Lanczos / Catmull-Rom / xBRZ / 锐利双线性 / 最近邻）与字体大小缩放
  - 游戏实时修改器面板（状态监控、数值锁定与快捷修改指令）
  - 可开关虚拟手柄层（十字方向键 + A / B / MENU / CTRL / AUTO / 隐框 / 鼠标左右键）
  - AI 实时翻译（System 4 对话 Hook + OpenAI 兼容接口）

---

## 安装未签名 HAP（侧载 / 自签名指南）

GitHub Releases 发布的 `AliceHub-<sha>-ohos-unsigned.hap` 为**未签名 Release 包**。HarmonyOS NEXT 要求所有安装包具备有效调试/个人签名后方可安装，可通过以下任一方式完成签名与安装。

### 方式一：使用开发者模式 + `hdc` + 自签名（推荐已有 HAP 的用户）

1. **在设备上开启开发者模式**
   - 打开 **设置 → 关于本机**，连续点击 **软件版本** 7 次开启开发者模式。
   - 返回 **设置 → 系统 → 开发者选项**，开启 **USB 调试**（或无线调试）。
   - 使用数据线连接电脑并在手机端点击 **允许 USB 调试**。

2. **为未签名 HAP 自签名**
   - 可以使用社区鸿蒙自签工具，或使用华为官方 Command Line Tools 中的 `hap-sign-tool.jar` 配合 DevEco Studio 生成的调试证书（`.p12` + `.cer` + `.p7b` Profile）：
     ```bash
     java -jar "$COMMANDLINE_TOOLS/sdk/default/openharmony/toolchains/lib/hap-sign-tool.jar" sign-app \
       -keyAlias "debugKey" \
       -signAlg "SHA256withECDSA" \
       -mode "localSign" \
       -appCertFile "debug.cer" \
       -profileFile "debug.p7b" \
       -inFile "AliceHub-<sha>-ohos-unsigned.hap" \
       -keystoreFile "debug.p12" \
       -outFile "AliceHub-signed.hap" \
       -keyPwd "<keyPwd>" \
       -keystorePwd "<keystorePwd>"
     ```
   - 注意：`profileFile` 中的 `bundle-name` 需与 `ohos/AppScope/app.json5` 中的 `io.github.alicehub` 一致（或若更换为你自己的个人签名包名，请同步重签并修改 `app.json5`）。

3. **通过 `hdc` 安装到设备**
   ```bash
   hdc list targets
   hdc install -r AliceHub-signed.hap
   ```
   如需覆盖安装且保留应用内游戏与存档数据，可使用：
   ```bash
   hdc bm install -p AliceHub-signed.hap -r
   ```

### 方式二：通过 DevEco Studio 自动签名并直接运行（适合开发者）

1. 安装 **DevEco Studio 5.0.4+**（推荐 6.0.1），并登录华为开发者账号。
2. 先在仓库根目录同步资源并编译原生库（见下方「从源码构建」第 1–2 步）。
3. 使用 DevEco Studio 打开 `ohos/` 目录。
4. 点击 **File → Project Structure → Signing Configs**，勾选 **Automatically generate signature**，等待自动签发个人调试证书（支持真机连接一键签名）。
5. 连接已开启 USB 调试的 HarmonyOS NEXT 真机，点击工具栏 **Run** 即可自动完成签名与安装。

---

## 从源码构建（Linux / macOS）

### 1. 准备依赖与工具链

- **Linux（Ubuntu/Debian）宿主机依赖**：
  ```bash
  sudo apt-get update
  sudo apt-get install -y libgl1 ninja-build bison flex autoconf automake libtool pkg-config python3 unzip
  ```
- **HarmonyOS Command Line Tools（6.0.1.251）**：
  下载并解压 `commandline-tools-linux-x64-6.0.1.251.zip`，并将以下路径加入环境变量：
  ```bash
  export COMMANDLINE_TOOLS="/path/to/command-line-tools"
  export OHOS_CLT_HOME="${COMMANDLINE_TOOLS}"
  export DEVECO_SDK_HOME="${COMMANDLINE_TOOLS}/sdk"
  export OHOS_SDK_HOME="${COMMANDLINE_TOOLS}/sdk/default/openharmony"
  export PATH="${COMMANDLINE_TOOLS}/bin:${COMMANDLINE_TOOLS}/tool/node/bin:${PATH}"
  ```

### 2. 同步游戏目录、正版商店链接与图标资源

```bash
python3 scripts/generate_ohos_catalog.py --sync
```
该脚本以 Android `GameCatalog.kt`、三语 `strings.xml`、iOS `OnlineGameCatalog.swift`、VNDB 发行日期元数据及 `data/official_store_links.json` 为单一事实源，自动生成：
- `ohos/entry/src/main/resources/rawfile/catalog.json`
- `ohos/entry/src/main/resources/rawfile/official_store_links.json`
- `ohos/entry/src/main/resources/rawfile/icons/ic_game_*.webp`

仅校验不写入：
```bash
python3 scripts/generate_ohos_catalog.py --check
```

### 3. 编译原生引擎库（`arm64-v8a`）

```bash
./ohos/build-native.sh
```
编译产物将自动放置到 `ohos/entry/libs/arm64-v8a/`（包含 `libalicehub_ohos.so`、`libSDL3.so` 以及三引擎与第三方依赖静态/动态库）。

### 4. 打包未签名 Release HAP

```bash
cd ohos
ohpm install --all
hvigorw assembleHap --mode module -p product=default -p buildMode=release --no-daemon
```
输出文件位于：
```text
ohos/entry/build/default/outputs/default/entry-default-unsigned.hap
```

---

## 运行自检与单元测试

```bash
python3 scripts/generate_ohos_catalog.py --check
python3 -B -m unittest xsystem4/test/native/test_ohos_port.py -v
```

## 常见问题

- **安装提示 `error: failed to install bundle. code:9568289 / signature verification failed`**：说明安装包尚未签名或设备 UDID 未包含在调试 Profile 中，请重新使用对应真机的调试证书签名。
- **游戏启动后黑屏或立即返回**：检查游戏目录是否包含完整的 `.ain` / `AliceStart.ini`（System 4）、`*SA.ALD`（System 3.5）或 `ADISK.DAT` + `ACG.DAT`（System 3）文件；非 0 退出码时应用会弹出具体错误提示。
- **截图保存位置**：通过悬浮菜单「一键纯净截图」生成的 PNG 位于应用沙箱 `files/screenshots/` 目录中。
