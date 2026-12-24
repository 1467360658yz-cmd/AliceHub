<div align="center">
  <img src="project/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png" width="96" height="96" alt="AliceHub Icon" />
  <h1>AliceHub</h1>
  <p><strong>オープンソースのマルチプラットフォーム AliceSoft System 1–4 ネイティブ実行環境</strong></p>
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
  <p><a href="README.md"><strong>简体中文</strong></a> | <a href="README.en.md"><strong>English</strong></a> | <strong>日本語</strong></p>
</div>

---

**AliceHub** は、**Android・iOS / iPadOS・HarmonyOS NEXT・macOS（Apple Silicon / Intel）・Windows x64・Nintendo Switch・PlayStation Vita・Linux・Steam Deck・ブラウザ（WebAssembly）** でアリスソフトの **System 1–4** 作品をネイティブ実行・管理するオープンソースランチャーです。SDL2 / SDL3 と WebAssembly によりネイティブ動作し、Wine・Winlator・x86 変換は不要です。**アプリ本体にゲームデータは含まれません**。正規に入手したゲームファイルをご用意ください（各作品の詳細ページには公式ストアへの購入リンクも備えています）。

本プロジェクトは学習および交流目的のみで公開されており、個人が独立して開発したものです。公式とは一切関係ありません。関連する商標および著作権はすべて公式に帰属します。

## 主な機能

- **3 エンジンネイティブ実行**：`system3-sdl2`・`xsystem35`・`xsystem4` を内蔵し、Wine や変換レイヤー不要でエンジンと複数起動エントリを自動判別。
- **10+ プラットフォーム & Web 直プレイ**：モバイル・デスクトップ・携帯機・ブラウザに対応。WebAssembly 版はマルチスレッド先読み・プレイ中キャッシュ・モバイル自動横画面に対応。
- **多形式インポートと柔軟な保存先**：フォルダ・`.zip`/`.rar`/`.7z`・`.iso`/`.mdf`（複数ディスク統合・文字化け修復）、外部フォルダ / SD カード関連付け、Android / HarmonyOS 共有ディレクトリと双方向ストレージ移行に対応。
- **セーブ・クイックセーブ・クラウド同期**：作品別セーブ管理と **Windows PC 互換**エクスポート · サムネイル＆削除確認付き 10 スロット**クイックセーブ** · **SMB / SFTP / WebDAV / FTP(S) / NFS** クロスプラットフォーム同期（Switch / PS Vita / Web は WebDAV） · iOS「ファイル」/ iCloud · 全 CG セーブパック。
- **非破壊 MOD 管理と公式ストア対応**：上書き前の自動バックアップにより MOD・翻訳パッチ・規制解除パッチをワンタップ適用/復元。複数インスタンス対応、各作品ページに公式ストア購入リンクを搭載。
- **リアルタイム超解像とタイポグラフィ**：Anime4K / AMD FSR / CAS / Lanczos のプレイ中切替（強度・鮮やかさ・ガンマ調整） · カスタムフォント＆文字コード切替 · UI / スクロールバー拡大 · フォント別サイズ / 字間 / 行間 / はみ出し防止。
- **AI リアルタイム翻訳**：ローリング先読み対応のゲーム内リアルタイム翻訳。OpenAI / DeepSeek / Claude / Gemini / Ollama などの互換 API に対応。
- **チート / モディファイアとゲーム内ツール**：ランスシリーズ・ドーナドーナ・イブニクル 1/2 等の数値ロック＆アイテム / カード検索追加に対応。永続 4 系統独立ミキサー · 倍速＆Ctrl 早送り · クリーン撮影 · フローティングメニュー長押し並び替え · クイック再起動 / 終了。
- **操作性とシステム連携**：仮想パッドエディタ（**ABXY / BAYX** 切替＆ドラッグ配置） · Bluetooth / USB コントローラー割り当て · Android 独立タスク / 分割画面マルチウィンドウ · 高リフレッシュレート対応ライブラリ＆セルフホストストア自動更新。

## ダウンロード・公式ストア

[公式サイト](https://alice.000.moe/)・[Web プレイヤー](https://alice.000.moe/play/)・[最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)・[セルフホストストア](https://store.000.moe/) から入手できます（開発版ビルドは [Actions → Build](https://github.com/TomorrowX6/AliceHub/actions/workflows/build.yml)）：

| プラットフォーム | 動作環境 | パッケージ | 公式セルフホスト源 / 入口 |
| :--- | :--- | :--- | :--- |
| **Android** | Android 8.0+ · `arm64-v8a` | `*-arm64-v8a.apk` | [F-Droid](https://store.000.moe/#fdroid)：`https://store.000.moe/fdroid/repo` |
| **iOS / iPadOS** | iOS 15+ · `arm64` | `*-ios-unsigned.ipa`（未署名） | [SideStore / AltStore](https://store.000.moe/#sidestore)：`https://store.000.moe/altstore/source.json` |
| **HarmonyOS NEXT** | HarmonyOS NEXT 5.0.4+ (API 16) · `arm64-v8a` | `*-ohos-unsigned.hap`（未署名） | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest)（署名手順：[`ohos/README.md`](ohos/README.md)） |
| **macOS** | macOS 13+ · Apple Silicon (`arm64`) / Intel (`x86_64`) | `*-macos-arm64.zip` / `*-macos-x86_64.zip` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#macos)（[Intel ミラー](https://store.000.moe/#macos-intel)） |
| **Windows** | Windows 10 (19041+) / 11 · x64 | `*-windows-x86_64-setup.exe` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#windows) |
| **Nintendo Switch** | Homebrew（アプリモード） | `*-switch.zip`（4 つの NRO） | [HBAS](https://store.000.moe/#hbas)：`https://store.000.moe/hbas` |
| **PlayStation Vita** | HENkaku / Enso（単一マルチ SELF；System 4 は `libshacccg.suprx` が必要） | `*-psvita.vpk` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest)（詳細・ビルド：[`cmake/vita/README.md`](cmake/vita/README.md)） |
| **Linux**（KDE デスクトップ版） | Flatpak 対応の x86_64 デスクトップ（KDE Plasma / GNOME 等） | `*-linux-x86_64.flatpak` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#linux-flatpak) |
| **Steam Deck**（ゲームパッド版） | Steam Deck / SteamOS および glibc 2.35+ の x86_64 Linux・Switch 版と共通のゲームパッド UI | `*-steamdeck-x86_64.AppImage` | [GitHub Releases](https://github.com/TomorrowX6/AliceHub/releases/latest) / [store.000.moe](https://store.000.moe/#steamdeck) |
| **Web / ブラウザ（WASM）** | モダンデスクトップ / モバイルブラウザ（Chrome / Edge / Safari / Firefox） | `*-web-wasm.zip`（オフライン静的パック） | [ブラウザですぐ遊ぶ `alice.000.moe/play/`](https://alice.000.moe/play/) |

- **F-Droid SHA-256 フィンガープリント**：`48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA`
- **Switch HBAS**：[`repos.json`](https://store.000.moe/hbas/repos.json) を SD カードの `/switch/appstore/.get/repos.json` に配置すると、Homebrew App Store から導入・更新できます。
- **macOS（Apple Silicon / Intel）**：[@GhotsFDS](https://github.com/GhotsFDS) によるネイティブ SwiftUI/AppKit 移植がベースとなっています。

## インストール・使い方ガイド

> 各プラットフォームとも**オンラインダウンロード**は初期状態で無効です。「設定」で規約を確認・同意すると有効化できます。以下から利用するプラットフォームを展開して手順を確認してください：

<details>
<summary><strong>Android インストール・使い方ガイド</strong></summary>

1. **アプリをインストール**
   - **直接インストール**：[最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-arm64-v8a.apk` をダウンロードして導入します（提供元不明アプリのインストール許可が必要）。
   - **F-Droid 源で自動更新**：F-Droid にリポジトリ `https://store.000.moe/fdroid/repo` を追加（上記の SHA-256 フィンガープリントを確認）すると自動で更新を受け取れます。
2. **保存先の選択（任意）**
   - 「設定 → 保存先」：既定はアプリ専用ディレクトリです。共有ストレージ（既定 `内部ストレージ/AliceHub`、パスをタップして任意の共有ディレクトリに変更可能）に切り替えると、ファイル管理アプリからゲームやセーブを直接管理できます（Android 11+ は「すべてのファイルへのアクセス」権限が必要）。
   - すでにローカルフォルダや SD/TF カードにゲームがある場合は、「外部ディレクトリを関連付け」からコピーせずにそのまま読み込めます。
3. **ゲームの導入と起動**
   - ホーム右下の **`+`** ボタン（または作品詳細ページの「ローカルインストール」）からフォルダ、`.zip` / `.rar` / `.7z` 圧縮ファイル、`.iso` / `.mdf` イメージを取り込みます。
   - 導入後、作品ページで **ゲームを開始** をタップします。詳細ページは「公式ストア」「ローカルファイル」「ゲームツール」の 3 グループに分かれ、セーブ・MOD/パッチ・フォント調整（サイズ / 字間 / 行間 / はみ出し防止）・超解像・AI 翻訳・モディファイア・コントローラーを管理できます。
   - ゲームは独立した Android タスク / ウィンドウで実行されるため、最近のアプリからの切替や分割画面・フリーフォームマルチウィンドウにも対応します。
4. **プレイ中の操作**
   - 1 本指タップで左クリック、2 本指タップで右クリック。画面のフローティングボタンまたは戻る操作からゲーム内メニューを開き、10 スロットクイックセーブ・独立ミキサー・超解像切替・クリーン撮影・早送り・モディファイア・仮想パッド（**ABXY / BAYX** 切替）・クイック終了を利用できます。

</details>

<details>
<summary><strong>iOS / iPadOS インストール・使い方ガイド</strong></summary>

1. **サイドロードで導入（いずれかを選択）**
   - **SideStore / AltStore（推奨）**：ソース `https://store.000.moe/altstore/source.json` を追加してインストールおよび自動更新を行います。
   - **手動署名**：[最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から未署名 `AliceHub-*-ios-unsigned.ipa` を取得し、Sideloadly・TrollStore または個人証明書で署名・導入します。
2. **初回起動時の証明書信頼**
   - 個人 Apple ID でサイドロードした場合は、「設定 → 一般 → VPN とデバイス管理」で開発者証明書を信頼してください（iOS 16+ では「プライバシーとセキュリティ」からデベロッパモードの有効化も必要）。
3. **ゲームの導入と起動**
   - **方法 1**：AliceHub を開き、**ゲームをインポート** から圧縮ファイルまたはフォルダを選択します。
   - **方法 2**：「ファイル」アプリまたは Mac の Finder / iTunes ファイル共有を使い、`この iPhone/iPad 内 → AliceHub → Games` へゲームフォルダをコピーします。
4. **セーブと操作**
   - セーブは `AliceHub → Saves` に保存され、「ファイル」/ iCloud や WebDAV での同期および Windows PC 互換形式のエクスポートに対応。仮想ゲームパッド（ABXY / BAYX 切替）、Bluetooth / USB コントローラー、各種ゲーム内メニュー（クイックセーブ・独立ミキサー・超解像・クリーン撮影・モディファイア・クイック終了）を利用できます。

</details>

<details>
<summary><strong>HarmonyOS NEXT インストール・使い方ガイド</strong></summary>

> HarmonyOS NEXT 5.0.4（API 16）以上・`arm64-v8a` に対応し、UI と操作感を Android 版と 1:1 で統一しています。署名・ビルドの詳細は [`ohos/README.md`](ohos/README.md) を参照してください。

1. **未署名 HAP の署名とインストール（いずれかを選択）**
   - **方法 1（推奨）**：[最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-ohos-unsigned.hap` を取得し、端末の「開発者モード + USB デバッグ」を有効化後、コミュニティ署名ツールまたは Huawei `hap-sign-tool.jar` と個人デバッグ証明書で署名して `hdc install -r AliceHub-signed.hap` で導入します。
   - **方法 2（開発者向け）**：[`ohos/README.md`](ohos/README.md) に沿ってネイティブライブラリをビルドし、DevEco Studio で `ohos/` を開いて自動署名を有効にして実機実行します。
2. **ゲームの導入と起動**
   - ホームの **`+`** ボタンまたは作品詳細ページからローカルフォルダや `.zip` / `.rar` / `.7z` / `.tar` / `.iso` を取り込みます。System 4 / System 3.5 / System 3 の 3 エンジンを自動判別します。
3. **ゲーム内フローティングパネル**
   - プレイ中のフローティングボタンから倍速・Ctrl 早送り・10 スロットクイックセーブ・4 系統独立ミキサー・超解像切替・フォント＆スクロールバー拡大・ワンタップクリーン撮影・リアルタイムモディファイア・AI 翻訳・仮想パッド（A/B 入れ替え＆ドラッグ配置）・クイック終了を操作できます。

</details>

<details>
<summary><strong>Windows（x64）インストール・使い方ガイド</strong></summary>

1. **ダウンロードとインストール**
   - [最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-windows-x86_64-setup.exe`（Windows 10 19041+ / Windows 11 x64 対応）をダウンロードし、インストーラーを実行します。
2. **ゲームの導入と起動**
   - ローカルフォルダ・圧縮ファイル・ディスクイメージの取り込み、または既存ゲームフォルダの直接関連付けに対応。複数インスタンス管理・非破壊 MOD/パッチ・フォント / 文字コード設定・WebDAV セーブ同期を利用できます。
3. **ランタイムコントロールウィンドウ**
   - プレイ中に独立した「ランタイムコントロール」ウィンドウから、倍速・Ctrl 早送り・サムネイル付き 10 スロットクイックセーブ・独立ミキサー・超解像切替・クリーン撮影・リアルタイムモディファイア・コントローラー設定（Xbox ABXY / Nintendo BAYX 切替）・クイック再起動 / 終了を操作できます。

</details>

<details>
<summary><strong>macOS（Apple Silicon / Intel）インストール・使い方ガイド</strong></summary>

> macOS 13+ の Apple Silicon（`arm64`）および Intel（`x86_64`）両機種に対応しています。詳細は [macos/README.md](macos/README.md) および [macOS デプロイ手順（中国語）](macos/DEPLOYMENT.zh-CN.md) を参照してください。

1. **ダウンロードとインストール**
   - [最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から機種に合わせて `AliceHub-*-macos-arm64.zip`（Apple Silicon）または `AliceHub-*-macos-x86_64.zip`（Intel）をダウンロードします（ソースアーカイブではありません）。
   - 解凍して得られた `AliceHub.app` を Finder の **アプリケーション**（`/Applications`）へドラッグして起動します。
2. **初回起動時の警告を許可する**
   - リリース版は ad-hoc 署名（Apple 未公証）です。「開発元を検証できない」と表示された場合：
     1. いったん起動を試みてシステム警告を表示させます；
     2. Apple メニュー → **システム設定 → プライバシーとセキュリティ → セキュリティ** を開きます；
     3. AliceHub の項目で **このまま開く** をクリックしパスワードで許可します（Gatekeeper や SIP を無効化する必要はありません）。
3. **ゲームの導入とデータ保存場所**
   - **ゲームをインポート** からローカルフォルダまたは圧縮ファイルを選択して起動します。複数ゲームウィンドウの同時実行や、モディファイア / ミキサー / クイックセーブ（ショートカット **F5** / **F7**）のコントロールパネルに対応しています。
   - ゲーム・セーブ・ログは既定で `~/Library/Application Support/AliceHub` に保存されます。
4. **アップデート方法**
   - 進行状況を保存して全ゲームと AliceHub を完全終了したうえで、新しい版を展開して `/Applications` へドラッグし **置き換える** を選択します（ユーザーデータとセーブは維持されます）。

</details>

<details>
<summary><strong>Nintendo Switch（Homebrew）インストール・使い方ガイド</strong></summary>

1. **NRO のインストール（いずれかを選択）**
   - **手動導入**：[最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から Switch 版 ZIP をダウンロードし、`AliceHub.nro`・`system3.nro`・`xsystem35.nro`・`xsystem4.nro` の **4 ファイルすべて**を SD カードの `/switch/` へ展開します。
   - **HBAS ストア導入**：[`repos.json`](https://store.000.moe/hbas/repos.json) を `/switch/appstore/.get/repos.json` へ配置し、Homebrew App Store から導入・更新します。
2. **アプリモードで起動**
   - Switch ホーム画面で **R ボタンを押しながら任意のインストール済みソフトを起動** して Homebrew Menu を開き（アルバム / Applet モードはメモリ不足で不安定になるため非推奨）、**AliceHub** を起動します。
3. **ゲームの導入**
   - ホーム画面で **Y** を押して設定を開き、内蔵インポーターで SD カードのフォルダや圧縮ファイルを取り込みます；
   - または手動で `/switch/alicehub/<system3|xsystem35|xsystem4>/games/<ゲーム名>/` に配置します。
4. **ゲーム内ショートカット・文字サイズ調整**
   - ゲーム詳細画面の **文字サイズ** から起動前にフォントサイズ・字間・行間・はみ出し防止を設定できます；
   - プレイ中に **L + R**（Joy-Con 1 本横持ち時は **SL + SR**）を同時押しでメニューを開きます（クイックセーブ・独立ミキサー・超解像・早送り・撮影・モディファイア・文字サイズ/組版微調整・クイック終了）。

</details>

<details>
<summary><strong>PlayStation Vita（HENkaku / Enso VPK）インストール・使い方ガイド</strong></summary>

> `eboot.bin`・`xsystem4.self`・`xsystem35.self`・`system3.self` を 1 つにまとめたマルチ SELF VPK（拡張メモリモード `ATTRIBUTE2=12` 有効）。詳細は [`cmake/vita/README.md`](cmake/vita/README.md) を参照してください。

1. **VPK のインストール**
   - [最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-psvita.vpk` をダウンロードして `ux0:` に転送し、**VitaShell** でインストールします（**Vita3K** でも導入・動作します）。
2. **System 4 作品向けの前提プラグイン**
   - Hub 画面・System 1–3・System 3.5 作品はネイティブ SDL2 `VITA_GXM` で描画されるため **追加プラグイン不要** で動作します；
   - **System 4.x** 作品（`xsystem4` / `vitaGL`）を実行する場合は、事前に **ShaRKBR33D** で `ur0:data/libshacccg.suprx` を導入してください（コンパイル済み `.gxp` シェーダーは `ux0:data/AliceHub/shader_cache/` に自動キャッシュされます）。
3. **ゲームの導入と起動**
   - Hub 内のインポーターから `ux0:` / `uma0:` / `imc0:` 上のフォルダ・`.zip`・`.fdi`・`.iso` を取り込みます；
   - または手動で `ux0:data/AliceHub/<system3|xsystem35|xsystem4>/games/<ゲーム名>/` へ配置します。
4. **操作とショートカット**
   - 方向キー / アナログスティック、本体の決定ボタン自動判別（○ / ✕）、前面タッチ操作、PS Vita ネイティブ IME キーボードに対応；
   - プレイ中に **L + R** 同時押しでゲーム内メニューを開けます（10 スロットクイックセーブ・独立ミキサー・超解像・倍速・撮影・モディファイア・Hub へ戻る）。

</details>

<details>
<summary><strong>Linux デスクトップ版（KDE）インストールガイド</strong></summary>

Linux デスクトップ版は KDE Kirigami（Qt 6）製のネイティブクライアントで、Windows / macOS 版と同等の機能を備えています。詳細は [`linux-desktop/README.md`](linux-desktop/README.md) を参照してください。

1. [最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-linux-x86_64.flatpak` をダウンロードします。
2. インストールして起動します（初回のみ Flathub から `org.kde.Platform//6.11` ランタイムを取得します）：
   ```bash
   flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
   flatpak install --user AliceHub-*-linux-x86_64.flatpak
   flatpak run org.alicehub.AliceHub
   ```
3. ゲームライブラリとセーブデータは `~/.local/share/AliceHub` を Steam Deck 版と共有します。

</details>

<details>
<summary><strong>Steam Deck 版（ゲームパッド UI AppImage）インストールガイド</strong></summary>

Steam Deck 版（旧「Linux AppImage」）は Switch 版と同じゲームパッド優先 UI を採用しており、他の x86_64 Linux ディストリビューションでも動作します。

1. **AppImage をダウンロードして実行**
   - [最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-steamdeck-x86_64.AppImage`（旧リリースでは `AliceHub-*-x86_64.AppImage`；SteamOS / Ubuntu 22.04+ / Debian 12+ / Arch など glibc 2.35+ の `x86_64` 環境が必要）をダウンロードします。
   - 実行権限を付与して起動します：
     ```bash
     chmod +x AliceHub-*.AppImage
     ./AliceHub-*.AppImage
     ```
   - FUSE が利用できない環境では `./AliceHub-*.AppImage --appimage-extract-and-run` で起動できます。
2. **Steam ゲームモードに追加**
   - デスクトップモードで AppImage に「実行可能」を設定し、右クリックから **Steam に追加** を選択すると、ゲームモードから Steam Input と組み合わせて起動できます。
3. **データ保存先とショートカット**
   - ゲームとセーブは既定で `~/.local/share/AliceHub` に保存されます（環境変数 `ALICEHUB_DATA_DIR=/任意のパス` で変更可能）。
   - プレイ中はキーボードの **F1** またはコントローラーの **LB + RB** でゲーム内メニューを開けます。

</details>

<details>
<summary><strong>Web / ブラウザ版（WebAssembly）使い方ガイド</strong></summary>

1. **インストール不要ですぐに遊ぶ**
   - [https://alice.000.moe/play/](https://alice.000.moe/play/) を開き、ローカルのゲームフォルダまたは `.zip` を選択するだけで System 1–4 作品をブラウザ内で直接実行できます（ゲームファイルとセーブはすべてブラウザローカルの OPFS / IndexedDB にのみ保存され、サーバーへは一切アップロードされません）。任意のオンラインリソースのストリーミング＆事前読み込みにも対応しています。
2. **主な機能**
   - Noto Sans CJK フォントを内蔵し、カスタムフォント読込や文字コード切替に対応。HiDPI WebGL2 拡大・超解像、倍速、Ctrl 早送り、10 スロットクイックセーブ、4 系統独立ミキサー、モディファイアパネル、モバイル自動横画面切替＆仮想ボタン、ゲームパッド、セーブの ZIP インポート / エクスポートを備えています。
3. **セルフホスト / オフラインパッケージ**
   - [最新リリース](https://github.com/TomorrowX6/AliceHub/releases/latest)から `AliceHub-*-web-wasm.zip` をダウンロードして展開し、任意の静的 HTTP サーバー（`python3 -m http.server` や Nginx など）で配信できます。

</details>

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

Mac（Apple Silicon または Intel）・Xcode Command Line Tools・Python 3（Intel 版ビルド時は JPEG SIMD 用に `nasm` 推奨）が必要です。詳細は [macos/README.md](macos/README.md)：

```bash
# ホストアーキテクチャ向けにビルド（Apple Silicon 上で Intel 版をクロスビルドする場合は ALICEHUB_MAC_ARCH=x86_64）
bash macos/build.sh --rebuild-engines
# 出力：build-macos-native.noindex/Build/Products/Release/AliceHub.app
bash macos/package-release.sh
# 出力：build-macos-release/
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

公式 `vitasdk/vitasdk` Docker イメージで 4 つの SELF をクロスコンパイルして単一 VPK を生成します。詳細は [cmake/vita/README.md](cmake/vita/README.md)：

```bash
docker run --rm -v "$PWD:/src" -w /src vitasdk/vitasdk bash -c \
  'apt-get update && apt-get install -y --no-install-recommends python3-pil flex bison && bash cmake/vita/build-vpk.sh'
# 出力：AliceHub-<sha>-psvita.vpk
```

### Linux デスクトップ版（KDE）

[`linux-desktop/README.md`](linux-desktop/README.md) を参照（Qt 6.11 + KF6 Kirigami（最低 6.8）、CMake ビルド、Flatpak マニフェストは `linux-desktop/packaging/org.alicehub.AliceHub.yml`）。

### Steam Deck AppImage

Linux（Ubuntu 22.04+ / Debian 12+、glibc 2.35+）・CMake 3.18+・Ninja・Python 3（Pillow 含む）・SDL2 / SDL2_mixer / FreeType / libarchive / libcurl / libsndfile / libxml2 / OpenGL ES の開発ライブラリが必要です：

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

- [nunuhara/xsystem4](https://github.com/nunuhara/xsystem4) & [nunuhara/libsys4](https://github.com/nunuhara/libsys4) — System 4.x コアエンジン・フォーマットパーサー
- [kichikuou/system3-sdl2](https://github.com/kichikuou/system3-sdl2) — 初期 System 1–3 ランタイム
- [kichikuou/xsystem35-sdl2](https://github.com/kichikuou/xsystem35-sdl2) — System 3.x（`xsystem35`）エンジン
- [kichikuou/xsystem4-android](https://github.com/kichikuou/xsystem4-android) — Android 移植基盤フレームワーク
- およびすべてのプロジェクト貢献者・スポンサーの皆さま：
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

[GNU GPL-2.0](xsystem4/COPYING) ライセンスのもとで公開されています（あわせて [xsystem35/COPYING](xsystem35/COPYING) も参照）。

[![FOSSA Status](https://app.fossa.com/api/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub.svg?type=large)](https://app.fossa.com/projects/git%2Bgithub.com%2FTomorrowX6%2FAliceHub?ref=badge_large)

## Star History

<a href="https://www.star-history.com/?repos=tomorrowx6%2Falicehub&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=dark&legend=top-left" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&theme=light&legend=top-left" />
    <img alt="Star History Chart" src="https://api.star-history.com/chart?repos=tomorrowx6/alicehub&type=date&legend=top-left" />
  </picture>
</a>
