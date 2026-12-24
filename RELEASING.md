# 发版流程（RELEASING）

AliceHub 的发布由 `.github/workflows/build.yml` 里的 `release` → `stores` → `site` 三个作业完成。平时的 PR 只构建、不发布；合并到 `main` 的分支推送不会重复触发全平台构建（需要手动构建或发版时使用 `workflow_dispatch` 或推送 7 位 SHA 标签）。

## 一条命令发版

```bash
gh workflow run build.yml --ref main -f release=true
# 可选：手写更新内容（不填则按上一个 Release 之后的合并记录自动生成）
gh workflow run build.yml --ref main -f release=true -f notes=$'- 修复 xxx（#123）\n- 新增 yyy（#124）'
```

也可以给要发布的提交推一个**7 位提交 SHA** 的标签（与 Release 标签约定一致）：

```bash
git tag "$(git rev-parse --short=7 HEAD)" && git push origin "$(git rev-parse --short=7 HEAD)"
```

要求：提交必须在 `main` 上；所有平台作业必须成功（任何一个失败或被跳过，发版作业都会拒绝发布，不会出半成品 Release）。

## 约定

- **Release 标签 = 7 位提交 SHA**（例如 `5690699`），Release 标题为 `AliceHub <sha>`。各客户端的更新检查都要求标签是十六进制 SHA，并用它与自己的提交比较，所以**不使用 `v1.2.3` 一类标签**。
- **版本号 = 纯短 SHA**，不再带 `main-` 前缀：Android `versionName`、Steam Deck / Windows 的 `ALICEHUB_APP_VERSION`、自建源版本号都是 `<sha>`。旧版本发布的 `main-<sha>` 与 `<sha>` 视为同一版本（Android `UpdateCheck` 对两种写法都识别，见 `UpdateCheckTest`）。
- Android `versionCode = 100 + build.yml 的运行序号`，随运行次数单调递增。**不要重命名或重建 build.yml**（运行序号会归零，F-Droid 客户端将不再提示更新）；`scripts/build_stores.py --live-fdroid-index` 会在同步前拒绝比线上更低的 versionCode。
- 没有需要手改的版本号文件：官网版本和下载链接在页面加载时从 GitHub 最新 Release 读取（`docs/site.js`）。

## 作业结构

| 作业 | 触发 | 作用 |
|---|---|---|
| `build` / `switch` / `psvita` / `ios` / `harmonyos` / `steamdeck` / `macos` / `macos-intel` / `windows` / `wasm` | 所有事件 | 各平台构建并上传产物（含 macOS Apple Silicon & Intel、PlayStation Vita 单包多 SELF VPK、HarmonyOS NEXT 未签名 HAP、WebAssembly 浏览器静态包） |
| `changes` → `linux-test` / `linux-flatpak` | 相关文件变动、手动触发、标签推送 | Linux 桌面版（KDE）构建测试与 Flatpak 打包 |
| `release` | 仅 `workflow_dispatch(release=true)` 或 7 位 SHA 标签推送 | 检查所有平台作业为 success → 下载全部产物 → 重命名为既有资产名 → 生成 `SHA256SUMS.txt` → 生成发布说明 → 以草稿创建（或更新）Release，上传完毕后发布并设为 Latest（可重复运行） |
| `stores` | `release` 成功后 | 调用 `update-stores.yml`（`workflow_call`）同步自建软件源 |
| `site` | `release` 成功后 | 触发 `pages.yml`（main）重新部署官网，并校验官网的资产匹配能找到新版本的每个平台 |

PR 与非发版手动触发（`release=false`）上 `release` / `stores` / `site` 为“跳过”，不会失败。GITHUB_TOKEN 创建的 Release / 标签不会触发其它工作流，所以 `stores` 和 `site` 由 `release` 显式调用；手动在网页上发布的 Release 仍会通过 `release: published` 触发 `update-stores.yml`。

## Release 资产（沿用既有命名）

```text
AliceHub-<sha>-arm64-v8a.apk              Android（正式签名）
AliceHub-<sha>-ios-unsigned.ipa           iOS（未签名）
AliceHub-<sha>-ohos-unsigned.hap          HarmonyOS NEXT（未签名）
AliceHub-<sha>-macos-arm64.zip            macOS（Apple Silicon）
AliceHub-<sha>-macos-x86_64.zip           macOS（Intel）
AliceHub-<sha>-switch.zip                 Switch（各 .nro 打包）
AliceHub-<sha>-psvita.vpk                 PlayStation Vita（单包多 SELF VPK）
AliceHub-<sha>-steamdeck-x86_64.AppImage  Steam Deck
AliceHub-<sha>-linux-x86_64.flatpak       Linux（KDE 桌面版）
AliceHub-<sha>-windows-x86_64-setup.exe   Windows 安装版
AliceHub-<sha>-web-wasm.zip               Web / 浏览器版（WASM 静态包，同步部署至 alice.000.moe/play/）
SHA256SUMS.txt                            sha256sum -c 可校验
```

发布说明格式同以往：`### 更新内容`（每条一行，带 PR 号）+ `### 附件`（文件名：平台说明）。

## 自建软件源同步（store.000.moe）

`update-stores.yml` 从该 Release 下载资产，运行 `scripts/build_stores.py`，再用 `scripts/upload_stores_r2.py` 上传到 Cloudflare R2，并验证线上端点：

- F-Droid（`fdroid/repo`）、SideStore / AltStore（`altstore/source.json`）、HBAS（`hbas/repo.json`）
- `steamdeck/latest.json`、`linux-flatpak/latest.json`、`macos/latest.json`、`macos-intel/latest.json`、`windows/latest.json`（含文件 SHA-256 校验下载）
- `linux/latest.json`：兼容旧版 Steam Deck 客户端的别名，指向 Steam Deck AppImage

同步是幂等的：同一个标签重复运行会整体重建并覆盖上传。可单独补跑：`gh workflow run update-stores.yml -f tag=<sha>`。

## 需要配置的 Secrets / 设置

- 签名与同步：`KEYSTORE_BASE64`、`KEYSTORE_PASSWORD`、`KEY_ALIAS`、`KEY_PASSWORD`（Android 正式签名，没有就无法发版）；`FDROID_KEYSTORE_BASE64`、`FDROID_KEYSTORE_PASSWORD`、`FDROID_KEY_ALIAS`、`FDROID_KEY_PASSWORD`、`CF_ACCOUNT_ID`、`CF_API_TOKEN`（自建源，均为已有 Secrets）。
- Settings → Actions → General → Workflow permissions 需允许工作流写入（`release` 作业自己声明了 `contents: write`，`site` 声明了 `actions: write`）。
- Pages 源为 GitHub Actions（`github-pages` 环境允许 `main` 部署）。官网自定义域名为 `alice.000.moe`。
