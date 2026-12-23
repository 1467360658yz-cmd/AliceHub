export const PLATFORMS = [
  { id: 'android', label: 'Android' },
  { id: 'ios', label: 'iOS / iPadOS' },
  { id: 'harmonyos', label: 'HarmonyOS NEXT' },
  { id: 'macos', label: 'macOS' },
  { id: 'windows', label: 'Windows' },
  { id: 'switch', label: 'Nintendo Switch' },
  { id: 'psvita', label: 'PlayStation Vita' },
  { id: 'linux', label: 'Linux (KDE)' },
  { id: 'steamdeck', label: 'Steam Deck' },
  { id: 'web', label: 'Web (WASM)' },
];

export const UI = {
  zh: {
    backHome: '← 返回官网',
    copy: '复制',
    copied: '已复制到剪贴板',
    copiedPrefix: '已复制：',
    platformDoc: '技术文档',
    onlineNoteTitle: '通用说明 · 游戏文件与在线下载',
    onlineNoteHtml:
      'AliceHub <strong>不包含任何游戏本体</strong>，请自行准备合法取得的游戏文件（作品详情页提供正版购买渠道链接）。各端<strong>在线下载</strong>默认关闭，可在「设置」中阅读并同意使用条款后开启；所有支持平台均内置 <strong>WebDAV 存档云同步</strong> 与 PC 兼容存档导出。',
    footerNote: '基于 GNU GPL-2.0 开源 · 遇到安装或运行问题欢迎查阅文档或加群交流',
  },
  en: {
    backHome: '← Home',
    copy: 'Copy',
    copied: 'Copied to clipboard',
    copiedPrefix: 'Copied: ',
    platformDoc: 'Platform Docs',
    onlineNoteTitle: 'General Note · Game Files & Online Catalog',
    onlineNoteHtml:
      'AliceHub <strong>does not include any copyrighted game data</strong>; please provide legally obtained game files (official purchase links are listed on each title detail page). <strong>Online download</strong> is disabled by default on all platforms and can be enabled in Settings after accepting the terms. Multi-device <strong>WebDAV save sync</strong> and PC-compatible save export are supported across platforms.',
    footerNote: 'Open-source under GNU GPL-2.0 · Need help? Check the README or join the community',
  },
  ja: {
    backHome: '← トップへ戻る',
    copy: 'コピー',
    copied: 'クリップボードにコピーしました',
    copiedPrefix: 'コピーしました：',
    platformDoc: '詳細ドキュメント',
    onlineNoteTitle: '共通の注意事項・ゲームデータとオンライン機能',
    onlineNoteHtml:
      'AliceHub には<strong>ゲーム本体データは一切含まれていません</strong>。正規に入手したゲームファイルをご用意ください（詳細画面から正規販売ストアへ移動できます）。各プラットフォームとも<strong>オンラインダウンロード</strong>は初期状態で無効になっており、設定で規約に同意してから有効化できます。マルチデバイス間の <strong>WebDAV セーブ同期</strong> および PC 互換セーブ出力に対応しています。',
    footerNote: 'GNU GPL-2.0 オープンソース · 導入でお困りの際はドキュメントまたはコミュニティへ',
  },
};

const FDROID_URI =
  'fdroidrepos://store.000.moe/fdroid/repo?fingerprint=48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA';
const FDROID_URL = 'https://store.000.moe/fdroid/repo';
const FDROID_FP = '48620D9F64F02B26196550D138B7014D24B3C22C2C2DC168F0838ACC454ACDFA';
const SIDESTORE_URI =
  'sidestore://source?url=https%3A%2F%2Fstore.000.moe%2Faltstore%2Fsource.json';
const SIDESTORE_URL = 'https://store.000.moe/altstore/source.json';

export const GUIDES = {
  /* ======================================================================
     1. ANDROID
     ====================================================================== */
  android: {
    badge: 'Android · arm64-v8a',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/README.md',
    zh: {
      title: 'Android 详细安装教程',
      lead: '支持 Android 8.0 及以上（arm64-v8a），原生运行 System 1–4 全部引擎，支持直接安装 APK 或通过 F-Droid 官方源自动接收更新。',
      primaryLabel: '下载最新 APK',
      secondaryActions: [
        { label: '一键添加 F-Droid 源 ↗', href: FDROID_URI, external: false, alsoCopy: FDROID_URL, toast: 'F-Droid 源地址' },
        { label: '复制 F-Droid 源地址', copy: FDROID_URL, toast: 'F-Droid 源地址' },
        { label: '软件源镜像 ↗', href: 'https://store.000.moe/#fdroid' },
      ],
      meta: [
        { label: '系统要求', html: 'Android 8.0+ · <code>arm64-v8a</code>' },
        { label: '安装包格式', html: '<code>AliceHub-*-arm64-v8a.apk</code>' },
        { label: '官方更新源', html: 'F-Droid · <code>store.000.moe/fdroid/repo</code>' },
        { label: '共享数据目录', html: '<code>内部存储/AliceHub</code>（可选）' },
      ],
      steps: [
        {
          title: '下载并安装应用（二选一）',
          html: `
            <ul>
              <li><strong>方式一 · 直接安装 APK</strong>：点击上方「下载最新 APK」获取 <code>AliceHub-*-arm64-v8a.apk</code>，在手机上打开安装（若系统提示未知来源应用，请先授予浏览器或文件管理器安装权限）。</li>
              <li><strong>方式二 · F-Droid 自动更新（推荐）</strong>：在 F-Droid 中点击上方「一键添加 F-Droid 源」，或手动添加以下仓库地址并核对 SHA-256 指纹，后续可像应用商店一样一键更新：</li>
            </ul>
          `,
          codes: [
            { label: 'F-Droid 仓库地址', code: FDROID_URL, toast: 'F-Droid 仓库地址' },
            { label: 'F-Droid SHA-256 指纹', code: FDROID_FP, toast: 'F-Droid SHA-256 指纹' },
          ],
          callout: {
            tone: 'info',
            title: '国内部分机型安全提示说明',
            html: '部分厂商安全管家可能对未上架应用市场的开源新版本 APK 给出风险提示，属正常误报。建议核对 GitHub Release 的 <code>SHA256SUMS.txt</code> 后选择「仍要安装」；应用内置完整自签兼容能力。',
          },
        },
        {
          title: '选择存储位置（可选）',
          html: `
            <ul>
              <li>打开「<strong>设置 → 存储位置</strong>」：默认使用应用私有目录（卸载会一并清除）；</li>
              <li>切换为共享目录（<code>内部存储/AliceHub</code>）后，可直接用系统文件管理器管理游戏与存档（Android 11+ 需授予「所有文件访问权限」）。</li>
              <li>如游戏文件已解压在本地文件夹或 TF 卡中，可直接使用「<strong>关联外置目录</strong>」加载，无需占用双倍存储空间。</li>
            </ul>
          `,
        },
        {
          title: '导入并启动游戏',
          html: `
            <ul>
              <li>点击主页右下角 <strong><code>+</code></strong> 悬浮按钮（或在作品详情页点击「本地安装」），支持导入文件夹、<code>.zip</code> / <code>.rar</code> / <code>.7z</code> 压缩包及 <code>.iso</code> / <code>.mdf</code> 光盘镜像，自动识别三引擎与入口配置（<code>AliceStart.CHS</code> / <code>AliceStart2.ini</code> / <code>AliceStart.ini</code> / <code>System40.ini</code>）。</li>
              <li>导入完成后在作品详情页点击「<strong>开始游戏</strong>」；详情页按「<strong>正版支持</strong>」「<strong>本地文件</strong>」「<strong>游戏工具</strong>」三卡片分组，可管理 PC 兼容存档、无损 MOD/汉化补丁、按字体独立的字号/字距/行距/防溢出保护、画面超分、AI 实时翻译、游戏修改器与手柄映射。</li>
            </ul>
          `,
        },
        {
          title: '局内触控、悬浮菜单与工具',
          html: `
            <ul>
              <li><strong>触控手势</strong>：单指点击模拟鼠标左键，双指点击模拟鼠标右键。</li>
              <li><strong>局内菜单</strong>：点击局内悬浮球或按系统返回键呼出，包含 10 槽<strong>即时存档</strong>（含缩略图与删除二次确认）、四轨<strong>独立混音器</strong>（主音量 / BGM / 语音 / 音效）、<strong>画面超分热切换</strong>（Anime4K / FSR / CAS / Lanczos 等）、一键纯净截图、Ctrl 快进、实时修改器、虚拟手柄 <strong>ABXY / BAYX</strong> 布局切换以及<strong>快速关闭游戏</strong>。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'Android Installation Guide',
      lead: 'Supports Android 8.0+ (arm64-v8a) with native execution for System 1–4. Install the signed APK directly or track updates automatically via the F-Droid repository.',
      primaryLabel: 'Download Latest APK',
      secondaryActions: [
        { label: 'Add F-Droid Repo ↗', href: FDROID_URI, external: false, alsoCopy: FDROID_URL, toast: 'F-Droid repo URL' },
        { label: 'Copy F-Droid URL', copy: FDROID_URL, toast: 'F-Droid repo URL' },
        { label: 'Store Mirror ↗', href: 'https://store.000.moe/#fdroid' },
      ],
      meta: [
        { label: 'Requirement', html: 'Android 8.0+ · <code>arm64-v8a</code>' },
        { label: 'Package', html: '<code>AliceHub-*-arm64-v8a.apk</code>' },
        { label: 'Official Repo', html: 'F-Droid · <code>store.000.moe/fdroid/repo</code>' },
        { label: 'Shared Storage', html: '<code>Internal Storage/AliceHub</code> (optional)' },
      ],
      steps: [
        {
          title: 'Install the App (Choose One)',
          html: `
            <ul>
              <li><strong>Direct APK Install</strong>: Download <code>AliceHub-*-arm64-v8a.apk</code> from the button above and install it (allow "Install unknown apps" for your browser or file manager if prompted).</li>
              <li><strong>F-Droid Repository (Recommended)</strong>: Tap "Add F-Droid Repo" above, or add the URL below manually in F-Droid and verify the SHA-256 fingerprint for automatic updates:</li>
            </ul>
          `,
          codes: [
            { label: 'F-Droid Repository URL', code: FDROID_URL, toast: 'F-Droid repo URL' },
            { label: 'F-Droid SHA-256 Fingerprint', code: FDROID_FP, toast: 'F-Droid SHA-256 fingerprint' },
          ],
        },
        {
          title: 'Choose Storage Location (Optional)',
          html: `
            <ul>
              <li>Open <strong>Settings → Storage Location</strong>: defaults to app-private storage. Switching to shared storage (<code>Internal Storage/AliceHub</code>) makes games and saves accessible via any file manager (requires "All files access" on Android 11+).</li>
              <li>Already have extracted games on internal storage or an SD card? Use <strong>Link External Directory</strong> to play without copying files.</li>
            </ul>
          `,
        },
        {
          title: 'Import and Launch Games',
          html: `
            <ul>
              <li>Tap the <strong><code>+</code></strong> floating button (or <strong>Local Install</strong> on a title page) to import a folder, <code>.zip</code> / <code>.rar</code> / <code>.7z</code> archive, or <code>.iso</code> / <code>.mdf</code> image. Engine and startup INI detection are automatic.</li>
              <li>Open a game's detail page (organized into <strong>Support Official</strong>, <strong>Local Files</strong>, and <strong>Game Tools</strong>) to configure saves, non-destructive MODs/patches, per-font size/spacing/overflow guard, upscaling, AI translation, modifiers, and controllers, then tap <strong>Start Game</strong>.</li>
            </ul>
          `,
        },
        {
          title: 'In-Game Controls & Overlay Menu',
          html: `
            <ul>
              <li><strong>Touch</strong>: Single-finger tap = left click; two-finger tap = right click.</li>
              <li><strong>Overlay Menu</strong>: Tap the floating button or press Back to access 10-slot <strong>Quick Saves</strong> (with thumbnails), 4-bus <strong>Audio Mixer</strong>, live <strong>Shader Upscaling</strong> hot-swap, clean screenshots, fast-forward, live modifier, virtual gamepad with <strong>ABXY / BAYX</strong> layout toggle, and <strong>Quick Close Game</strong>.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'Android 詳細導入ガイド',
      lead: 'Android 8.0 以降（arm64-v8a）対応。System 1–4 をネイティブ実行でき、APK の直接導入または F-Droid リポジトリによる自動更新に対応しています。',
      primaryLabel: '最新 APK をダウンロード',
      secondaryActions: [
        { label: 'F-Droid へ追加 ↗', href: FDROID_URI, external: false, alsoCopy: FDROID_URL, toast: 'F-Droid URL' },
        { label: 'リポジトリ URL をコピー', copy: FDROID_URL, toast: 'F-Droid URL' },
        { label: 'ストアミラー ↗', href: 'https://store.000.moe/#fdroid' },
      ],
      meta: [
        { label: '動作要件', html: 'Android 8.0+ · <code>arm64-v8a</code>' },
        { label: '配布形式', html: '<code>AliceHub-*-arm64-v8a.apk</code>' },
        { label: '公式リポジトリ', html: 'F-Droid · <code>store.000.moe/fdroid/repo</code>' },
        { label: '共有フォルダ', html: '<code>内部ストレージ/AliceHub</code>（任意）' },
      ],
      steps: [
        {
          title: 'アプリのインストール（いずれかを選択）',
          html: `
            <ul>
              <li><strong>APK を直接導入</strong>：上のボタンから <code>AliceHub-*-arm64-v8a.apk</code> をダウンロードしてインストールします（「不明なアプリのインストール」を許可してください）。</li>
              <li><strong>F-Droid で自動更新（推奨）</strong>：「F-Droid へ追加」または下記 URL と SHA-256 フィンガープリントを F-Droid に登録すると、新バージョンを簡単に更新できます。</li>
            </ul>
          `,
          codes: [
            { label: 'F-Droid リポジトリ URL', code: FDROID_URL, toast: 'F-Droid URL' },
            { label: 'F-Droid SHA-256 フィンガープリント', code: FDROID_FP, toast: 'SHA-256 フィンガープリント' },
          ],
        },
        {
          title: '保存先ストレージの選択（任意）',
          html: `
            <ul>
              <li>「<strong>設定 → 保存先</strong>」からアプリ専用領域または共有フォルダ（<code>内部ストレージ/AliceHub</code>、Android 11+ は全ファイルアクセス権限が必要）を切り替えられます。</li>
              <li>既に展開済みのゲームフォルダや SD カードは「<strong>外部フォルダを関連付け</strong>」からコピーなしで起動できます。</li>
            </ul>
          `,
        },
        {
          title: 'ゲームの取り込みと起動',
          html: `
            <ul>
              <li>右下の <strong><code>+</code></strong> ボタンからフォルダ、<code>.zip</code> / <code>.rar</code> / <code>.7z</code> 書庫、<code>.iso</code> / <code>.mdf</code> イメージを取り込みます。三エンジンおよび起動設定ファイルを自動判別します。</li>
              <li>詳細画面は「正規版サポート」「ローカルファイル」「ゲームツール」の 3 グループ構成で、セーブ管理、非破壊 MOD/パッチ、フォント別サイズ・字間・行間・はみ出し防止、超解像、AI 翻訳、修飾子、コントローラーを設定できます。</li>
            </ul>
          `,
        },
        {
          title: 'プレイ中の操作とメニュー',
          html: `
            <ul>
              <li>1 本指タップで左クリック、2 本指タップで右クリック。</li>
              <li>フローティングボタンまたは戻るキーからメニューを開き、10 スロット即時セーブ、4 系統ミキサー、超解像リアルタイム切替、クリーン撮影、早送り、修飾子、仮想パッド（ABXY/BAYX 切替）、クイック終了を利用できます。</li>
            </ul>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     2. iOS / iPadOS
     ====================================================================== */
  ios: {
    badge: 'iOS 15+ · arm64',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/ios/README.md',
    zh: {
      title: 'iOS / iPadOS 详细安装教程',
      lead: '支持 iOS / iPadOS 15 及以上（arm64）。提供 SideStore / AltStore 官方自建源与未签名 IPA，支持通过系统「文件」App 或 iCloud 管理游戏与存档。',
      primaryLabel: '下载未签名 IPA',
      secondaryActions: [
        { label: '一键添加到 SideStore ↗', href: SIDESTORE_URI, external: false, alsoCopy: SIDESTORE_URL, toast: 'SideStore 源地址' },
        { label: '复制 SideStore / AltStore 源', copy: SIDESTORE_URL, toast: 'SideStore 源地址' },
        { label: '软件源页面 ↗', href: 'https://store.000.moe/#sidestore' },
      ],
      meta: [
        { label: '系统要求', html: 'iOS / iPadOS 15+ · <code>arm64</code>' },
        { label: '安装包格式', html: '<code>AliceHub-*-ios-unsigned.ipa</code>' },
        { label: '推荐侧载源', html: 'SideStore / AltStore · <code>source.json</code>' },
        { label: '文件目录', html: '<code>我的 iPhone/iPad → AliceHub</code>' },
      ],
      steps: [
        {
          title: '侧载安装（二选一）',
          html: `
            <ul>
              <li><strong>方式一 · SideStore / AltStore（推荐）</strong>：点击上方「一键添加到 SideStore」，或在 SideStore / AltStore 的 Sources 中手动添加以下源地址，即可直接安装并自动续签更新：</li>
              <li><strong>方式二 · 其他自签 / 巨魔工具</strong>：点击上方「下载未签名 IPA」获取 <code>AliceHub-*-ios-unsigned.ipa</code>，使用 <strong>TrollStore（巨魔商店）</strong>、<strong>Sideloadly</strong> 或个人开发者证书签名安装。</li>
            </ul>
          `,
          codes: [
            { label: 'SideStore / AltStore 软件源 URL', code: SIDESTORE_URL, toast: 'SideStore 源地址' },
          ],
        },
        {
          title: '首次信任证书与开发者模式',
          html: `
            <ul>
              <li><strong>信任证书</strong>：使用个人 Apple ID 侧载安装后，打开系统「<strong>设置 → 通用 → VPN 与设备管理</strong>」，找到对应开发者证书点击「<strong>信任</strong>」。</li>
              <li><strong>开启开发者模式（iOS 16+）</strong>：打开系统「<strong>设置 → 隐私与安全性 → 开发者模式</strong>」，开启开关并按提示重启设备后确认启用（TrollStore 永久安装无需此步）。</li>
            </ul>
          `,
        },
        {
          title: '导入并启动游戏',
          html: `
            <ul>
              <li><strong>方式一 · 应用内导入</strong>：打开 AliceHub，点击「<strong>导入游戏</strong>」直接从「文件」中选择游戏压缩包（<code>.zip</code> / <code>.rar</code> / <code>.7z</code> / <code>.iso</code>）或文件夹。</li>
              <li><strong>方式二 · 系统「文件」或 Finder / iTunes</strong>：将游戏文件夹直接复制到 <code>我的 iPhone/iPad → AliceHub → Games</code> 目录，回到应用自动识别启动。</li>
            </ul>
          `,
        },
        {
          title: '存档管理与局内功能',
          html: `
            <ul>
              <li>存档保存于 <code>AliceHub → Saves</code>，支持通过「文件」App / iCloud 备份、多端 <strong>WebDAV 云同步</strong> 以及导出 Windows PC 兼容格式存档。</li>
              <li>内置触控虚拟手柄（支持自定义拖拽与 <strong>ABXY / BAYX</strong> 布局切换）、MFi / Xbox / PS 蓝牙手柄、10 槽即时存档（含缩略图）、四轨独立混音器、画面超分热切换、一键纯净截图、AI 实时翻译、修改器与快速关闭游戏。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'iOS / iPadOS Installation Guide',
      lead: 'Supports iOS / iPadOS 15+ (arm64). Install via our official SideStore / AltStore source for automatic renewals, or sideload the unsigned IPA with Sideloadly or TrollStore.',
      primaryLabel: 'Download Unsigned IPA',
      secondaryActions: [
        { label: 'Add to SideStore ↗', href: SIDESTORE_URI, external: false, alsoCopy: SIDESTORE_URL, toast: 'SideStore source URL' },
        { label: 'Copy Source JSON URL', copy: SIDESTORE_URL, toast: 'SideStore source URL' },
        { label: 'Store Page ↗', href: 'https://store.000.moe/#sidestore' },
      ],
      meta: [
        { label: 'Requirement', html: 'iOS / iPadOS 15+ · <code>arm64</code>' },
        { label: 'Package', html: '<code>AliceHub-*-ios-unsigned.ipa</code>' },
        { label: 'Sideload Source', html: 'SideStore / AltStore · <code>source.json</code>' },
        { label: 'Files Path', html: '<code>On My iPhone/iPad → AliceHub</code>' },
      ],
      steps: [
        {
          title: 'Sideload AliceHub (Choose One)',
          html: `
            <ul>
              <li><strong>SideStore / AltStore (Recommended)</strong>: Tap "Add to SideStore" above or paste the source URL below into SideStore / AltStore for direct installs and updates.</li>
              <li><strong>Manual Sideloading</strong>: Download <code>AliceHub-*-ios-unsigned.ipa</code> and install using <strong>TrollStore</strong>, <strong>Sideloadly</strong>, or your personal signing certificate.</li>
            </ul>
          `,
          codes: [
            { label: 'SideStore / AltStore Source URL', code: SIDESTORE_URL, toast: 'SideStore source URL' },
          ],
        },
        {
          title: 'Trust Certificate & Enable Developer Mode',
          html: `
            <ul>
              <li>When sideloading with a personal Apple ID, go to <strong>Settings → General → VPN & Device Management</strong> and trust your certificate.</li>
              <li>On iOS 16+, enable <strong>Settings → Privacy & Security → Developer Mode</strong> and reboot when prompted (not required for TrollStore).</li>
            </ul>
          `,
        },
        {
          title: 'Import Games',
          html: `
            <ul>
              <li><strong>In-App</strong>: Open AliceHub and tap <strong>Import Game</strong> to pick a folder or archive (<code>.zip</code> / <code>.rar</code> / <code>.7z</code> / <code>.iso</code>).</li>
              <li><strong>Files App / Finder</strong>: Copy game folders into <code>On My iPhone/iPad → AliceHub → Games</code>.</li>
            </ul>
          `,
        },
        {
          title: 'Saves & In-Game Controls',
          html: `
            <ul>
              <li>Saves are stored in <code>AliceHub → Saves</code>, compatible with Files / iCloud, <strong>WebDAV sync</strong>, and Windows PC save export.</li>
              <li>Includes virtual gamepad with <strong>ABXY / BAYX</strong> layout switch, Bluetooth/USB controller support, 10-slot quick saves, 4-bus mixer, live shader upscaling, clean screenshots, AI translation, live modifier, and Quick Close Game.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'iOS / iPadOS 詳細導入ガイド',
      lead: 'iOS / iPadOS 15 以降（arm64）対応。公式 SideStore / AltStore ソースまたは未署名 IPA（Sideloadly / TrollStore）で導入できます。',
      primaryLabel: '未署名 IPA をダウンロード',
      secondaryActions: [
        { label: 'SideStore へ追加 ↗', href: SIDESTORE_URI, external: false, alsoCopy: SIDESTORE_URL, toast: 'SideStore ソース URL' },
        { label: 'ソース URL をコピー', copy: SIDESTORE_URL, toast: 'SideStore ソース URL' },
        { label: 'ストアページ ↗', href: 'https://store.000.moe/#sidestore' },
      ],
      meta: [
        { label: '動作要件', html: 'iOS / iPadOS 15+ · <code>arm64</code>' },
        { label: '配布形式', html: '<code>AliceHub-*-ios-unsigned.ipa</code>' },
        { label: '推奨ソース', html: 'SideStore / AltStore · <code>source.json</code>' },
        { label: '保存場所', html: '<code>この iPhone/iPad 内 → AliceHub</code>' },
      ],
      steps: [
        {
          title: 'サイドロード導入（いずれかを選択）',
          html: `
            <ul>
              <li><strong>SideStore / AltStore（推奨）</strong>：「SideStore へ追加」または下記 URL をソース登録して導入・自動更新できます。</li>
              <li><strong>手動署名・TrollStore</strong>：<code>AliceHub-*-ios-unsigned.ipa</code> をダウンロードし、<strong>TrollStore</strong> や <strong>Sideloadly</strong>、個人証明書で署名・導入します。</li>
            </ul>
          `,
          codes: [
            { label: 'SideStore / AltStore ソース URL', code: SIDESTORE_URL, toast: 'SideStore ソース URL' },
          ],
        },
        {
          title: '証明書の信頼とデベロッパモード',
          html: `
            <ul>
              <li>個人 Apple ID で署名した場合、「<strong>設定 → 一般 → VPN とデバイス管理</strong>」から証明書を信頼してください。</li>
              <li>iOS 16 以降では「<strong>設定 → プライバシーとセキュリティ → デベロッパモード</strong>」を有効化して再起動します（TrollStore では不要）。</li>
            </ul>
          `,
        },
        {
          title: 'ゲームの取り込み',
          html: `
            <ul>
              <li>アプリ内の「<strong>ゲームを取り込む</strong>」から書庫・フォルダを選択するか、「ファイル」アプリ／Finder で <code>AliceHub → Games</code> へコピーします。</li>
            </ul>
          `,
        },
        {
          title: 'セーブ管理とゲーム内機能',
          html: `
            <ul>
              <li>セーブは <code>AliceHub → Saves</code> に保存され、ファイル／iCloud、WebDAV 同期、PC 互換セーブ出力に対応。仮想パッド（ABXY/BAYX 切替）、Bluetooth コントローラー、10 スロット即時セーブ、独立ミキサー、超解像、AI 翻訳、修飾子、クイック終了を備えています。</li>
            </ul>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     3. HARMONYOS NEXT
     ====================================================================== */
  harmonyos: {
    badge: 'HarmonyOS NEXT · API 16+',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/ohos/README.md',
    zh: {
      title: 'HarmonyOS NEXT（纯血鸿蒙）详细安装教程',
      lead: '原生 ArkTS + Native C++ NAPI + SDL3 客户端，支持 HarmonyOS NEXT 5.0.4 (API 16) 及以上（arm64-v8a），界面与功能 1:1 对齐 Android 端。',
      primaryLabel: '下载未签名 HAP',
      secondaryActions: [
        { label: '查看完整 ohos/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/ohos/README.md' },
      ],
      meta: [
        { label: '系统要求', html: 'HarmonyOS NEXT 5.0.4+ (API 16) · <code>arm64-v8a</code>' },
        { label: '安装包格式', html: '<code>AliceHub-*-ohos-unsigned.hap</code>' },
        { label: 'Bundle ID', html: '<code>io.github.alicehub</code>' },
        { label: '安装方式', html: '个人调试证书自签名 + <code>hdc install</code>' },
      ],
      notice: {
        tone: 'warn',
        title: '关于未签名 HAP 安装说明',
        html: 'GitHub Releases 发布的 <code>*-ohos-unsigned.hap</code> 为未签名 Release 包。HarmonyOS NEXT 要求所有应用必须具备有效调试或个人签名方可安装到真机，请按以下步骤使用个人调试证书签名。',
      },
      steps: [
        {
          title: '在鸿蒙设备上开启开发者模式与 USB 调试',
          html: `
            <ol>
              <li>打开设备「<strong>设置 → 关于本机</strong>」，连续点击「<strong>软件版本</strong>」7 次开启开发者模式。</li>
              <li>返回「<strong>设置 → 系统 → 开发者选项</strong>」，开启「<strong>USB 调试</strong>」（或无线调试）。</li>
              <li>使用数据线连接电脑，在手机弹窗中点击「<strong>允许 USB 调试</strong>」。</li>
            </ol>
          `,
        },
        {
          title: '为未签名 HAP 自签名并安装（二选一）',
          html: `
            <ul>
              <li><strong>方式一 · 社区自签工具或 <code>hap-sign-tool.jar</code>（推荐）</strong>：下载未签名 HAP 后，可使用社区鸿蒙自签工具，或配合 DevEco Studio 生成的个人调试证书（<code>.p12</code> + <code>.cer</code> + <code>.p7b</code> Profile）使用命令行签名并用 <code>hdc</code> 安装：</li>
              <li><strong>方式二 · DevEco Studio 自动签名运行（适合开发者）</strong>：安装 DevEco Studio 5.0.4+（推荐 6.0.1），编译原生库后打开 <code>ohos/</code> 目录，在 <strong>File → Project Structure → Signing Configs</strong> 中勾选 <strong>Automatically generate signature</strong>，连接真机点击 <strong>Run</strong> 即可自动签名安装。</li>
            </ul>
          `,
          codes: [
            {
              label: '使用 hap-sign-tool.jar 自签名',
              toast: 'hap-sign-tool 签名命令',
              code: `java -jar "$COMMANDLINE_TOOLS/sdk/default/openharmony/toolchains/lib/hap-sign-tool.jar" sign-app \\
  -keyAlias "debugKey" \\
  -signAlg "SHA256withECDSA" \\
  -mode "localSign" \\
  -appCertFile "debug.cer" \\
  -profileFile "debug.p7b" \\
  -inFile "AliceHub-<sha>-ohos-unsigned.hap" \\
  -keystoreFile "debug.p12" \\
  -outFile "AliceHub-signed.hap" \\
  -keyPwd "<keyPwd>" \\
  -keystorePwd "<keystorePwd>"`,
            },
            {
              label: '通过 hdc 安装（保留数据覆盖升级）',
              toast: 'hdc 安装命令',
              code: `hdc list targets
hdc install -r AliceHub-signed.hap
# 若需覆盖升级且完整保留应用内游戏与存档数据：
hdc bm install -p AliceHub-signed.hap -r`,
            },
          ],
          callout: {
            tone: 'info',
            title: '包名与常见报错 9568289',
            html: '调试 Profile 中的 <code>bundle-name</code> 需与 <code>io.github.alicehub</code> 一致（若使用自定义包名，需同步修改 <code>ohos/AppScope/app.json5</code> 后重签）。若安装报 <code>code:9568289 / signature verification failed</code>，说明未签名或真机 UDID 未加入调试 Profile。',
          },
        },
        {
          title: '导入并启动游戏',
          html: `
            <ul>
              <li>点击首页右下角 <strong><code>+</code></strong> 按钮或进入内置 173 款作品目录详情页，选择本地文件夹或 <code>.zip</code> / <code>.rar</code> / <code>.7z</code> / <code>.tar</code> / <code>.iso</code> 压缩包导入。</li>
              <li>自动识别 System 4 / System 3.5 / System 3 三引擎，支持在线补丁/MOD/反和谐补丁与全 CG 存档包管理。</li>
            </ul>
          `,
        },
        {
          title: '局内悬浮控制面板',
          html: `
            <ul>
              <li>点击游戏内悬浮球打开控制面板，支持 <code>1.0x–3.0x</code> 倍速、Ctrl 剧情快进、10 槽即时存档（含缩略图与删除确认）、四轨独立混音器、画面超分热切换（Anime4K / FSR / CAS / Lanczos / xBRZ 等）、字体与滚动条缩放、一键纯净截图（保存至沙箱 <code>files/screenshots/</code>）、实时修改器、AI 实时翻译、可拖拽虚拟手柄（支持 A/B 互换）及快速退出游戏。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'HarmonyOS NEXT Installation Guide',
      lead: 'Native ArkTS + C++ NAPI + SDL3 client for HarmonyOS NEXT 5.0.4 (API 16)+ on arm64-v8a, featuring 1:1 UI and feature parity with Android.',
      primaryLabel: 'Download Unsigned HAP',
      secondaryActions: [
        { label: 'Full ohos/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/ohos/README.md' },
      ],
      meta: [
        { label: 'Requirement', html: 'HarmonyOS NEXT 5.0.4+ (API 16) · <code>arm64-v8a</code>' },
        { label: 'Package', html: '<code>AliceHub-*-ohos-unsigned.hap</code>' },
        { label: 'Bundle ID', html: '<code>io.github.alicehub</code>' },
        { label: 'Installation', html: 'Personal debug signing + <code>hdc install</code>' },
      ],
      notice: {
        tone: 'warn',
        title: 'Unsigned HAP Notice',
        html: 'Release HAP files are unsigned. HarmonyOS NEXT requires a valid debug or personal signature before installing on physical devices.',
      },
      steps: [
        {
          title: 'Enable Developer Mode & USB Debugging',
          html: `
            <ol>
              <li>Open <strong>Settings → About phone</strong> and tap <strong>Software version</strong> 7 times.</li>
              <li>Go to <strong>Settings → System → Developer options</strong> and enable <strong>USB debugging</strong>.</li>
              <li>Connect your device via USB and approve the debugging prompt.</li>
            </ol>
          `,
        },
        {
          title: 'Sign and Install the HAP (Choose One)',
          html: `
            <ul>
              <li><strong>Option A · Command-Line Signing + <code>hdc</code></strong>: Sign the downloaded unsigned HAP using a community signer or Huawei's <code>hap-sign-tool.jar</code> with your debug cert (<code>.p12</code> / <code>.cer</code> / <code>.p7b</code>), then install via <code>hdc</code>.</li>
              <li><strong>Option B · DevEco Studio Auto-Signing</strong>: Open <code>ohos/</code> in DevEco Studio 5.0.4+, enable <strong>Automatically generate signature</strong> under <strong>Project Structure → Signing Configs</strong>, and click <strong>Run</strong>.</li>
            </ul>
          `,
          codes: [
            {
              label: 'Sign with hap-sign-tool.jar',
              toast: 'hap-sign-tool command',
              code: `java -jar "$COMMANDLINE_TOOLS/sdk/default/openharmony/toolchains/lib/hap-sign-tool.jar" sign-app \\
  -keyAlias "debugKey" -signAlg "SHA256withECDSA" -mode "localSign" \\
  -appCertFile "debug.cer" -profileFile "debug.p7b" \\
  -inFile "AliceHub-<sha>-ohos-unsigned.hap" \\
  -keystoreFile "debug.p12" -outFile "AliceHub-signed.hap" \\
  -keyPwd "<keyPwd>" -keystorePwd "<keystorePwd>"`,
            },
            {
              label: 'Install via hdc (Preserving Data)',
              toast: 'hdc install command',
              code: `hdc list targets
hdc install -r AliceHub-signed.hap
# Upgrade in-place while preserving saves & games:
hdc bm install -p AliceHub-signed.hap -r`,
            },
          ],
        },
        {
          title: 'Import Games & Use Floating Overlay',
          html: `
            <ul>
              <li>Tap <strong><code>+</code></strong> to import local folders or <code>.zip</code> / <code>.rar</code> / <code>.7z</code> / <code>.tar</code> / <code>.iso</code> archives (auto-detects System 4, System 3.5, and System 3).</li>
              <li>Tap the floating orb during gameplay for speed control, Ctrl skip, 10-slot quick saves, 4-bus mixer, live shader upscaling, font/scrollbar scaling, clean PNG screenshots, live modifier, AI translation, virtual gamepad (ABXY/BAYX swap), and Quick Exit.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'HarmonyOS NEXT 詳細導入ガイド',
      lead: 'HarmonyOS NEXT 5.0.4（API 16）以降の arm64-v8a 対応。ArkTS + C++ NAPI + SDL3 によるネイティブクライアントで、Android 版と同等の UI と機能を搭載しています。',
      primaryLabel: '未署名 HAP をダウンロード',
      secondaryActions: [
        { label: 'ohos/README.md を開く ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/ohos/README.md' },
      ],
      meta: [
        { label: '動作要件', html: 'HarmonyOS NEXT 5.0.4+ (API 16) · <code>arm64-v8a</code>' },
        { label: '配布形式', html: '<code>AliceHub-*-ohos-unsigned.hap</code>' },
        { label: 'Bundle ID', html: '<code>io.github.alicehub</code>' },
        { label: '導入方式', html: '個人デバッグ署名 + <code>hdc install</code>' },
      ],
      notice: {
        tone: 'warn',
        title: '未署名 HAP について',
        html: '配布 HAP は未署名です。実機への導入には開発者モードの有効化と個人デバッグ証明書による署名が必要です。',
      },
      steps: [
        {
          title: '開発者モードと USB デバッグの有効化',
          html: `
            <ol>
              <li>「<strong>設定 → 端末情報</strong>」でソフトウェアバージョンを 7 回タップして開発者モードを有効化します。</li>
              <li>「<strong>設定 → システム → 開発者向けオプション</strong>」で USB デバッグをオンにし、PC と接続して許可します。</li>
            </ol>
          `,
        },
        {
          title: 'HAP の署名とインストール',
          html: `
            <ul>
              <li>コミュニティ署名ツールまたは Huawei 公式 <code>hap-sign-tool.jar</code> で個人デバッグ証明書（<code>.p12</code> / <code>.cer</code> / <code>.p7b</code>）を用いて署名し、<code>hdc</code> で転送します。</li>
              <li>開発者の方は DevEco Studio で <code>ohos/</code> を開き、自動署名（Automatically generate signature）を有効化して直接実行することもできます。</li>
            </ul>
          `,
          codes: [
            {
              label: 'hdc インストールコマンド',
              toast: 'hdc コマンド',
              code: `hdc list targets
hdc install -r AliceHub-signed.hap
# データ保持の上書き更新：
hdc bm install -p AliceHub-signed.hap -r`,
            },
          ],
        },
        {
          title: 'ゲームの導入とフローティングパネル',
          html: `
            <ul>
              <li><strong><code>+</code></strong> ボタンからローカルフォルダや <code>.zip</code> / <code>.rar</code> / <code>.7z</code> / <code>.tar</code> / <code>.iso</code> を取り込みます。プレイ中はフローティングメニューから倍速、10 スロット即時セーブ、4 系統ミキサー、超解像、クリーン撮影、修飾子、AI 翻訳、仮想パッド、クイック終了を利用できます。</li>
            </ul>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     4. macOS
     ====================================================================== */
  macos: {
    badge: 'macOS 13+ · Apple Silicon & Intel',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/macos/DEPLOYMENT.zh-CN.md',
    zh: {
      title: 'macOS（Apple Silicon / Intel）详细安装教程',
      lead: '原生 SwiftUI / AppKit 客户端，同时提供 Apple Silicon（M1 / M2 / M3 / M4，arm64）与 Intel（x86_64）双架构版本，支持 macOS 13 及以上与多窗口同时运行游戏。',
      primaryLabel: '下载 Apple Silicon ZIP',
      secondaryActions: [
        { label: '下载 Intel (x86_64) ZIP', assetDownload: 'macos_intel' },
        { label: 'Apple Silicon 镜像 ↗', href: 'https://store.000.moe/#macos' },
        { label: 'Intel 镜像 ↗', href: 'https://store.000.moe/#macos-intel' },
        { label: 'macOS 部署文档 ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/macos/DEPLOYMENT.zh-CN.md' },
      ],
      meta: [
        { label: '系统要求', html: 'macOS 13+ · Apple Silicon (<code>arm64</code>) / Intel (<code>x86_64</code>)' },
        { label: '安装包格式', html: '<code>*-macos-arm64.zip</code> / <code>*-macos-x86_64.zip</code>' },
        { label: '数据目录', html: '<code>~/Library/Application Support/AliceHub</code>' },
        { label: '快捷存读档', html: '<code>F5</code> 快速存档 / <code>F7</code> 快速读档' },
      ],
      notice: {
        tone: 'info',
        title: '如何确认芯片架构并选择安装包',
        html: '点击左上角苹果菜单 →「<strong>关于本机</strong>」查看芯片/处理器：<strong>Apple M1/M2/M3/M4</strong> 请选择 <code>AliceHub-*-macos-arm64.zip</code>；<strong>Intel Core / Xeon</strong> 请选择 <code>AliceHub-*-macos-x86_64.zip</code>。请勿下载 Source code 源码压缩包。',
      },
      steps: [
        {
          title: '下载对应架构版本并拖入「应用程序」',
          html: `
            <ol>
              <li>根据机型选择上方 <strong>Apple Silicon (<code>arm64</code>)</strong> 或 <strong>Intel (<code>x86_64</code>)</strong> ZIP 下载（或使用 <code>store.000.moe</code> 镜像）。</li>
              <li>双击解压得到 <code>AliceHub.app</code>，将其拖入 Finder 侧边栏的「<strong>应用程序（/Applications）</strong>」目录，并从「应用程序」中启动。</li>
            </ol>
          `,
        },
        {
          title: '处理首次打开系统拦截（Gatekeeper）',
          html: `
            <p>发布包采用 ad-hoc 签名（未经 Apple 付费公证）。若首次打开提示「无法验证开发者」或「已损坏」：</p>
            <ol>
              <li>先尝试双击打开一次 <code>AliceHub.app</code> 触发系统提示，然后关闭弹窗；</li>
              <li>点击屏幕左上角苹果菜单 →「<strong>系统设置 → 隐私与安全性 → 安全性</strong>」；</li>
              <li>在底部找到 AliceHub 条目，点击「<strong>仍要打开</strong>」并输入开机密码确认（无需关闭 Gatekeeper 或 SIP）。</li>
            </ol>
          `,
          codes: [
            {
              label: '备选：终端移除隔离属性（若提示已损坏）',
              toast: 'xattr 移除隔离命令',
              code: 'xattr -dr com.apple.quarantine /Applications/AliceHub.app',
            },
          ],
        },
        {
          title: '导入游戏与控制面板',
          html: `
            <ul>
              <li>打开 AliceHub 后点击「<strong>导入游戏</strong>」选择本地游戏目录、压缩包或镜像即可启动。</li>
              <li>支持多个游戏窗口同时运行，并提供独立的修改器、四轨独立混音器、画面超分热切换、10 槽即时存档（带缩略图）、一键纯净截图与 WebDAV 同步；快捷键 <strong><code>F5</code></strong> / <strong><code>F7</code></strong> 快速存读档。</li>
              <li>游戏本体、存档与日志默认存于 <code>~/Library/Application Support/AliceHub</code>。</li>
            </ul>
          `,
        },
        {
          title: '安全更新版本',
          html: `
            <p>更新前请先保存进度并完全退出所有运行中的游戏及 AliceHub，解压新版 <code>AliceHub.app</code> 拖入 <code>/Applications</code> 选择「<strong>替换</strong>」即可，所有已导入游戏与存档均会完整保留。</p>
          `,
        },
      ],
    },
    en: {
      title: 'macOS (Apple Silicon & Intel) Installation Guide',
      lead: 'Native macOS 13+ app built for both Apple Silicon (M1–M4, arm64) and Intel (x86_64) Macs with multi-window game execution and companion runtime tools.',
      primaryLabel: 'Download Apple Silicon ZIP',
      secondaryActions: [
        { label: 'Download Intel (x86_64) ZIP', assetDownload: 'macos_intel' },
        { label: 'Apple Silicon Mirror ↗', href: 'https://store.000.moe/#macos' },
        { label: 'Intel Mirror ↗', href: 'https://store.000.moe/#macos-intel' },
        { label: 'macOS README ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/macos/README.md' },
      ],
      meta: [
        { label: 'Requirement', html: 'macOS 13+ · Apple Silicon (<code>arm64</code>) / Intel (<code>x86_64</code>)' },
        { label: 'Package', html: '<code>*-macos-arm64.zip</code> / <code>*-macos-x86_64.zip</code>' },
        { label: 'Data Directory', html: '<code>~/Library/Application Support/AliceHub</code>' },
        { label: 'Quick Save Keys', html: '<code>F5</code> Quick Save / <code>F7</code> Quick Load' },
      ],
      notice: {
        tone: 'info',
        title: 'Choosing the Right Architecture',
        html: 'Check <strong>Apple menu → About This Mac</strong>: pick <code>AliceHub-*-macos-arm64.zip</code> for Apple Silicon (M1/M2/M3/M4) or <code>AliceHub-*-macos-x86_64.zip</code> for Intel Macs. Do not download Source code archives.',
      },
      steps: [
        {
          title: 'Download and Move to Applications',
          html: `
            <ol>
              <li>Download <code>AliceHub-*-macos-arm64.zip</code> (Apple Silicon) or <code>AliceHub-*-macos-x86_64.zip</code> (Intel).</li>
              <li>Unzip to get <code>AliceHub.app</code> and drag it into <code>/Applications</code>, then launch from Applications.</li>
            </ol>
          `,
        },
        {
          title: 'Allow First Launch (Gatekeeper)',
          html: `
            <p>Releases are ad-hoc signed without Apple notarization. If macOS blocks the first launch:</p>
            <ol>
              <li>Attempt to open <code>AliceHub.app</code> once to register the warning.</li>
              <li>Open <strong>System Settings → Privacy & Security → Security</strong>.</li>
              <li>Click <strong>Open Anyway</strong> next to AliceHub and authenticate (no need to disable Gatekeeper or SIP).</li>
            </ol>
          `,
          codes: [
            {
              label: 'Optional: Clear Quarantine Attribute',
              toast: 'xattr command',
              code: 'xattr -dr com.apple.quarantine /Applications/AliceHub.app',
            },
          ],
        },
        {
          title: 'Import Games & Updating',
          html: `
            <ul>
              <li>Click <strong>Import Game</strong> to add folders or archives. Supports multiple concurrent windows, 10-slot quick saves (<strong>F5</strong>/<strong>F7</strong>), 4-bus mixer, live upscaling, clean screenshots, modifiers, and WebDAV sync.</li>
              <li>User data lives in <code>~/Library/Application Support/AliceHub</code>. To update, quit all games and AliceHub, then replace <code>/Applications/AliceHub.app</code>—your games and saves remain untouched.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'macOS（Apple Silicon / Intel）詳細導入ガイド',
      lead: 'Apple Silicon（arm64）および Intel（x86_64）の両アーキテクチャ・macOS 13 以降に対応したネイティブ macOS アプリです。複数ウィンドウ同時起動や専用コントロールパネルを備えています。',
      primaryLabel: 'Apple Silicon ZIP を入手',
      secondaryActions: [
        { label: 'Intel (x86_64) ZIP を入手', assetDownload: 'macos_intel' },
        { label: 'Apple Silicon ミラー ↗', href: 'https://store.000.moe/#macos' },
        { label: 'Intel ミラー ↗', href: 'https://store.000.moe/#macos-intel' },
        { label: 'macOS README ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/macos/README.md' },
      ],
      meta: [
        { label: '動作要件', html: 'macOS 13+ · Apple Silicon (<code>arm64</code>) / Intel (<code>x86_64</code>)' },
        { label: '配布形式', html: '<code>*-macos-arm64.zip</code> / <code>*-macos-x86_64.zip</code>' },
        { label: 'データ保存先', html: '<code>~/Library/Application Support/AliceHub</code>' },
        { label: 'ショートカット', html: '<code>F5</code> クイックセーブ / <code>F7</code> ロード' },
      ],
      notice: {
        tone: 'info',
        title: 'チップの選び方',
        html: 'Apple メニュー →「<strong>この Mac について</strong>」で確認し、Apple Silicon（M1〜M4）は <code>AliceHub-*-macos-arm64.zip</code>、Intel Mac は <code>AliceHub-*-macos-x86_64.zip</code> を選択してください。',
      },
      steps: [
        {
          title: 'ダウンロードと「アプリケーション」への配置',
          html: `
            <p>お使いの Mac に合わせて <code>AliceHub-*-macos-arm64.zip</code> または <code>AliceHub-*-macos-x86_64.zip</code> を展開し、<code>AliceHub.app</code> を <code>/Applications</code> にドラッグしてアプリケーションフォルダから起動します。</p>
          `,
        },
        {
          title: '初回起動ブロックの許可',
          html: `
            <ol>
              <li>一度 <code>AliceHub.app</code> を開いて警告を表示させます。</li>
              <li>「<strong>システム設定 → プライバシーとセキュリティ → セキュリティ</strong>」を開き、AliceHub の「<strong>このまま開く</strong>」をクリックして許可します。</li>
            </ol>
          `,
          codes: [
            {
              label: '代替：隔離属性の解除コマンド',
              toast: 'xattr コマンド',
              code: 'xattr -dr com.apple.quarantine /Applications/AliceHub.app',
            },
          ],
        },
        {
          title: 'ゲーム導入とアップデート',
          html: `
            <p>「ゲームを取り込む」からフォルダやアーカイブを追加できます。データは <code>~/Library/Application Support/AliceHub</code> に保存されるため、アップデート時は全ウィンドウを終了して <code>AliceHub.app</code> を置き換えるだけでセーブを引き継げます。</p>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     5. WINDOWS (x64)
     ====================================================================== */
  windows: {
    badge: 'Windows 10 / 11 · x64',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/README.md',
    zh: {
      title: 'Windows（x64）详细安装教程',
      lead: '基于 WinUI 3 原生界面打造的 Windows x64 客户端，支持 Windows 10 (19041+) 与 Windows 11，完整内置 System 1–4 三引擎与独立运行时控制窗口。',
      primaryLabel: '下载 Windows 安装包 (EXE)',
      secondaryActions: [
        { label: '软件源镜像 (store.000.moe) ↗', href: 'https://store.000.moe/#windows' },
      ],
      meta: [
        { label: '系统要求', html: 'Windows 10 (19041+) / Windows 11 · <code>x64</code>' },
        { label: '安装包格式', html: '<code>AliceHub-*-windows-x86_64-setup.exe</code>' },
        { label: 'UI 框架', html: 'WinUI 3（自包含运行库，免单独装 .NET）' },
        { label: '引擎支持', html: 'System 1–3 / System 3.5 / System 4.x' },
      ],
      steps: [
        {
          title: '下载并运行安装程序',
          html: `
            <ol>
              <li>点击上方「下载 Windows 安装包 (EXE)」（国内网络亦可使用 <code>store.000.moe</code> 镜像）获取 <code>AliceHub-*-windows-x86_64-setup.exe</code>。</li>
              <li>双击运行安装程序，按向导选择安装路径并完成安装（安装包已自包含所需运行时，无需额外安装 .NET 8）。</li>
              <li>若 Windows Defender SmartScreen 提示「Windows 已保护你的电脑」（开源项目未购买商业代码签名证书），点击「<strong>更多信息 → 仍要运行</strong>」即可。</li>
            </ol>
          `,
        },
        {
          title: '导入或关联已有游戏目录',
          html: `
            <ul>
              <li>打开 AliceHub 后，可点击导入本地文件夹、<code>.zip</code> / <code>.rar</code> / <code>.7z</code> 压缩包或 <code>.iso</code> / <code>.mdf</code> 光盘镜像；</li>
              <li>如电脑硬盘中已有解压好的游戏目录，可直接「<strong>关联外置目录</strong>」，无需复制即可启动（支持超 2 GiB 大型游戏导入与 NTFS Junction 联接）。</li>
              <li>支持多实例目录管理、无损 MOD/汉化补丁自动备份还原、字体/编码设置与多端 <strong>WebDAV 存档云同步</strong>。</li>
            </ul>
          `,
        },
        {
          title: '使用独立「运行时控制」窗口',
          html: `
            <ul>
              <li>启动游戏后可同步打开独立的「<strong>运行时控制</strong>」窗口，随时调节倍速、Ctrl 剧情快进、10 槽即时存档（含缩略图预览与删除二次确认）、四轨独立混音器（持久化保存）、画面超分热切换（Anime4K / FSR / CAS / Lanczos 等）、一键纯净截图、实时修改器、虚拟手柄/手柄按键映射（支持 <strong>Xbox ABXY / 任天堂 BAYX</strong> 布局切换）及快速重启/快速关闭游戏。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'Windows (x64) Installation Guide',
      lead: 'Native WinUI 3 launcher for Windows 10 (19041+) and Windows 11 x64, bundling all System 1–4 engines and a companion Runtime Control window.',
      primaryLabel: 'Download Windows Installer (EXE)',
      secondaryActions: [
        { label: 'Mirror (store.000.moe) ↗', href: 'https://store.000.moe/#windows' },
      ],
      meta: [
        { label: 'Requirement', html: 'Windows 10 (19041+) / 11 · <code>x64</code>' },
        { label: 'Package', html: '<code>AliceHub-*-windows-x86_64-setup.exe</code>' },
        { label: 'Runtime', html: 'Self-contained WinUI 3 (no separate .NET needed)' },
        { label: 'Engines', html: 'System 1–3 / System 3.5 / System 4.x' },
      ],
      steps: [
        {
          title: 'Download and Run the Installer',
          html: `
            <ol>
              <li>Download <code>AliceHub-*-windows-x86_64-setup.exe</code> from GitHub Releases or the <code>store.000.moe</code> mirror.</li>
              <li>Run the setup wizard to install AliceHub (the .NET runtime is bundled).</li>
              <li>If Windows SmartScreen warns about an unrecognized publisher, click <strong>More info → Run anyway</strong>.</li>
            </ol>
          `,
        },
        {
          title: 'Import or Link Existing Game Folders',
          html: `
            <ul>
              <li>Import local folders, <code>.zip</code> / <code>.rar</code> / <code>.7z</code> archives, or <code>.iso</code> / <code>.mdf</code> disc images, or link existing directories directly without duplicating files.</li>
              <li>Manage multiple instances, non-destructive MODs/patches, custom fonts, text encodings, and WebDAV cloud save sync from each game's detail page.</li>
            </ul>
          `,
        },
        {
          title: 'Companion Runtime Control Window',
          html: `
            <ul>
              <li>While playing, use the companion Runtime Control window for speed, Ctrl skip, 10-slot quick saves (with thumbnails), 4-bus audio mixer, live shader upscaling, clean PNG screenshots, live modifiers, controller remapping (Xbox ABXY / Nintendo BAYX toggle), and Quick Restart / Quick Close Game.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'Windows（x64）詳細導入ガイド',
      lead: 'Windows 10 (19041+) / Windows 11 x64 向けのネイティブ WinUI 3 クライアント。System 1–4 三エンジンと独立ランタイムコントロールウィンドウを備えています。',
      primaryLabel: 'Windows インストーラーを入手',
      secondaryActions: [
        { label: 'ミラー (store.000.moe) ↗', href: 'https://store.000.moe/#windows' },
      ],
      meta: [
        { label: '動作要件', html: 'Windows 10 (19041+) / 11 · <code>x64</code>' },
        { label: '配布形式', html: '<code>AliceHub-*-windows-x86_64-setup.exe</code>' },
        { label: 'ランタイム', html: 'WinUI 3 自己完結型（別途 .NET 不要）' },
        { label: '対応エンジン', html: 'System 1–3 / System 3.5 / System 4.x' },
      ],
      steps: [
        {
          title: 'インストーラーの実行',
          html: `
            <p><code>AliceHub-*-windows-x86_64-setup.exe</code> をダウンロードして実行します。SmartScreen 警告が出た場合は「<strong>詳細情報 → 実行</strong>」を選択してください。</p>
          `,
        },
        {
          title: 'ゲームの取り込み・関連付け',
          html: `
            <p>フォルダ・書庫・ディスクイメージの取り込み、または既存フォルダの直接関連付けに対応しています。複数インスタンス、非破壊 MOD/パッチ、フォント・文字コード設定、WebDAV 同期を管理できます。</p>
          `,
        },
        {
          title: 'ランタイムコントロールウィンドウ',
          html: `
            <p>プレイ中に独立ウィンドウから倍速、Ctrl スキップ、10 スロット即時セーブ、4 系統ミキサー、超解像リアルタイム切替、クリーン撮影、修飾子、パッド設定（ABXY/BAYX 切替）、クイック再起動・終了を操作できます。</p>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     6. NINTENDO SWITCH
     ====================================================================== */
  switch: {
    badge: 'Nintendo Switch · Homebrew',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/cmake/switch/hub/README.md',
    zh: {
      title: 'Nintendo Switch（Homebrew）详细安装教程',
      lead: '原生 libnx / SDL2 掌机客户端，包含 Hub 启动器与三引擎共 4 个 NRO，支持手动解压或通过 Homebrew App Store (HBAS) 一键安装与更新。',
      primaryLabel: '下载 Switch ZIP',
      secondaryActions: [
        { label: '下载 HBAS repos.json ↗', href: 'https://store.000.moe/hbas/repos.json' },
        { label: '复制 HBAS 源地址', copy: 'https://store.000.moe/hbas', toast: 'HBAS 源地址' },
        { label: 'HBAS 商店说明 ↗', href: 'https://store.000.moe/#hbas' },
      ],
      meta: [
        { label: '运行环境', html: '大气层 / Homebrew（<strong>必须应用模式</strong>）' },
        { label: '安装包内容', html: '4 个 <code>.nro</code> 放入 SD 卡 <code>/switch/</code>' },
        { label: '游戏目录', html: '<code>/switch/alicehub/&lt;引擎&gt;/games/</code>' },
        { label: '局内菜单', html: '<code>L + R</code>（单只横握 Joy-Con：<code>SL + SR</code>）' },
      ],
      notice: {
        tone: 'warn',
        title: '重要：必须以「应用模式」启动（切勿用相册模式！）',
        html: '在 Switch 主界面请<strong>按住 R 键启动任意已安装游戏</strong>进入全内存 Homebrew Menu，再打开 AliceHub。切勿从相册（Applet 模式）启动，否则可用内存严重不足极易闪退。',
      },
      steps: [
        {
          title: '安装 NRO 文件（二选一）',
          html: `
            <ul>
              <li><strong>方式一 · 手动安装</strong>：下载 <code>AliceHub-*-switch.zip</code>，将压缩包内的 <code>AliceHub.nro</code>、<code>system3.nro</code>、<code>xsystem35.nro</code>、<code>xsystem4.nro</code> <strong>全部 4 个文件</strong>解压到 SD 卡根目录下的 <code>/switch/</code>（不可遗漏引擎 NRO）。</li>
              <li><strong>方式二 · HBAS 商店自动更新</strong>：下载 <a href="https://store.000.moe/hbas/repos.json" target="_blank" rel="noopener"><code>repos.json</code></a> 并放入 SD 卡 <code>/switch/appstore/.get/repos.json</code>，之后在 Homebrew App Store 中搜索 AliceHub 即可一键安装和更新。</li>
            </ul>
          `,
          codes: [
            {
              label: 'SD 卡文件结构',
              toast: 'Switch SD 卡路径',
              code: `/switch/AliceHub.nro
/switch/system3.nro
/switch/xsystem35.nro
/switch/xsystem4.nro`,
            },
          ],
        },
        {
          title: '以全内存应用模式启动',
          html: `
            <p>在 Switch 主界面选择任意已安装的游戏，<strong>按住手柄 R 键不放再按 A 启动</strong>，进入 Homebrew Menu 后选择 <strong>AliceHub</strong> 启动。</p>
          `,
        },
        {
          title: '导入或手动放置游戏',
          html: `
            <ul>
              <li><strong>内置导入器</strong>：在 AliceHub 主界面按 <strong><code>Y</code></strong> 打开设置，选择本地导入即可浏览 SD 卡目录或压缩包自动分类导入。</li>
              <li><strong>手动复制</strong>：按对应引擎将游戏文件夹放入以下 SD 卡路径：</li>
            </ul>
          `,
          codes: [
            {
              label: '手动放置游戏路径',
              toast: 'Switch 游戏目录结构',
              code: `/switch/alicehub/system3/games/<游戏名>/      # System 1–3
/switch/alicehub/xsystem35/games/<游戏名>/    # System 3.5–3.9
/switch/alicehub/xsystem4/games/<游戏名>/     # System 4.x`,
            },
          ],
        },
        {
          title: '局内快捷键与功能',
          html: `
            <ul>
              <li>游戏中同时按 <strong><code>L + R</code></strong>（单只横握 Joy-Con 按 <strong><code>SL + SR</code></strong>）即可唤出局内菜单。</li>
              <li>支持 10 槽即时存档、四轨独立混音器、画面超分、倍速与 Ctrl 快进、一键纯净截图、实时修改器、文字缩放与「排版微调」（字体大小 / 字间距 / 行间距 / 防溢出保护，游戏详情页同样可预先调整）、WebDAV 云同步以及快速返回 Hub。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'Nintendo Switch Installation Guide',
      lead: 'Native Homebrew launcher bundling AliceHub and all 3 engines as 4 NRO binaries, installable manually or via Homebrew App Store (HBAS).',
      primaryLabel: 'Download Switch ZIP',
      secondaryActions: [
        { label: 'Download HBAS repos.json ↗', href: 'https://store.000.moe/hbas/repos.json' },
        { label: 'Copy HBAS URL', copy: 'https://store.000.moe/hbas', toast: 'HBAS repo URL' },
        { label: 'HBAS Store Info ↗', href: 'https://store.000.moe/#hbas' },
      ],
      meta: [
        { label: 'Environment', html: 'Homebrew · <strong>Application Mode required</strong>' },
        { label: 'Install Path', html: 'All 4 <code>.nro</code> files in <code>/switch/</code>' },
        { label: 'Games Path', html: '<code>/switch/alicehub/&lt;engine&gt;/games/</code>' },
        { label: 'In-Game Menu', html: '<code>L + R</code> (sideways Joy-Con: <code>SL + SR</code>)' },
      ],
      notice: {
        tone: 'warn',
        title: 'Always Use Application Mode (Not Album / Applet Mode)',
        html: 'Hold <strong>R</strong> while launching any installed title from the Switch Home Menu to enter full-RAM Homebrew Menu, then open AliceHub. Applet mode lacks enough RAM and will crash.',
      },
      steps: [
        {
          title: 'Install All 4 NRO Files (Choose One)',
          html: `
            <ul>
              <li><strong>Manual</strong>: Extract <code>AliceHub.nro</code>, <code>system3.nro</code>, <code>xsystem35.nro</code>, and <code>xsystem4.nro</code> from the ZIP into <code>/switch/</code> on your SD card.</li>
              <li><strong>HBAS Store</strong>: Place <a href="https://store.000.moe/hbas/repos.json" target="_blank" rel="noopener"><code>repos.json</code></a> at <code>/switch/appstore/.get/repos.json</code> to install and update from Homebrew App Store.</li>
            </ul>
          `,
          codes: [
            {
              label: 'SD Card Paths',
              toast: 'Switch SD card paths',
              code: `/switch/AliceHub.nro
/switch/system3.nro
/switch/xsystem35.nro
/switch/xsystem4.nro`,
            },
          ],
        },
        {
          title: 'Import Games',
          html: `
            <ul>
              <li>Press <strong><code>Y</code></strong> in AliceHub to open Settings and import folders/archives from your SD card, or place game folders manually under <code>/switch/alicehub/&lt;system3|xsystem35|xsystem4&gt;/games/&lt;GameName&gt;/</code>.</li>
            </ul>
          `,
        },
        {
          title: 'In-Game Menu & Controls',
          html: `
            <ul>
              <li>Press <strong><code>L + R</code></strong> (or <strong><code>SL + SR</code></strong> on a single sideways Joy-Con) to open the runtime menu: 10-slot quick saves, 4-bus mixer, upscaler, speed, fast-forward, clean PNG screenshots, live modifiers, text scaling &amp; typography (font size, letter/line spacing, overflow guard — also configurable from Game Details before launch), and return to Hub.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'Nintendo Switch 詳細導入ガイド',
      lead: 'AliceHub 本体と 3 エンジン（計 4 つの NRO）を収録した Switch Homebrew 版です。手動配置または HBAS ストアから導入・更新できます。',
      primaryLabel: 'Switch ZIP をダウンロード',
      secondaryActions: [
        { label: 'HBAS repos.json ↗', href: 'https://store.000.moe/hbas/repos.json' },
        { label: 'HBAS URL をコピー', copy: 'https://store.000.moe/hbas', toast: 'HBAS URL' },
        { label: 'HBAS 案内 ↗', href: 'https://store.000.moe/#hbas' },
      ],
      meta: [
        { label: '動作環境', html: 'Homebrew（<strong>アプリモード必須</strong>）' },
        { label: '配置先', html: '全 4 つの <code>.nro</code> を <code>/switch/</code> へ' },
        { label: 'ゲーム配置', html: '<code>/switch/alicehub/&lt;エンジン&gt;/games/</code>' },
        { label: 'ゲーム内メニュー', html: '<code>L + R</code>（横持ち Joy-Con：<code>SL + SR</code>）' },
      ],
      notice: {
        tone: 'warn',
        title: '必ずアプリモードで起動してください',
        html: 'ホーム画面で<strong>R ボタンを押しながら任意のタイトルを起動</strong>してフルメモリ Homebrew Menu から AliceHub を開いてください（アルバムのアプレットモードはメモリ不足になります）。',
      },
      steps: [
        {
          title: 'NRO の導入',
          html: `
            <ul>
              <li><strong>手動導入</strong>：<code>AliceHub.nro</code>・<code>system3.nro</code>・<code>xsystem35.nro</code>・<code>xsystem4.nro</code> の 4 つすべてを SD カードの <code>/switch/</code> に展開します。</li>
              <li><strong>HBAS ストア</strong>：<a href="https://store.000.moe/hbas/repos.json" target="_blank" rel="noopener"><code>repos.json</code></a> を <code>/switch/appstore/.get/repos.json</code> に置くと Homebrew App Store から更新できます。</li>
            </ul>
          `,
        },
        {
          title: 'ゲームの取り込みと操作',
          html: `
            <p>メイン画面で <strong><code>Y</code></strong> を押して SD カードから取り込むか、<code>/switch/alicehub/&lt;system3|xsystem35|xsystem4&gt;/games/&lt;ゲーム&gt;/</code> へ配置します。プレイ中は <strong><code>L + R</code></strong>（横持ちは <strong><code>SL + SR</code></strong>）でメニューを開き、文字サイズ・字間・行間などの「組版微調整」（ゲーム詳細画面でも事前設定可）や即時セーブ・修飾子を利用できます。</p>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     7. PLAYSTATION VITA
     ====================================================================== */
  psvita: {
    badge: 'PlayStation Vita · HENkaku / Enso',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/cmake/vita/README.md',
    zh: {
      title: 'PlayStation Vita（VPK）详细安装教程',
      lead: '单包多 SELF 原生移植（TITLE_ID=ALHB00001），内置 eboot.bin 与三大引擎 SELF，已开启扩展内存模式（ATTRIBUTE2=12），支持 PS Vita 真机与 Vita3K 模拟器。',
      primaryLabel: '下载 PS Vita VPK',
      secondaryActions: [
        { label: '查看 cmake/vita/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/cmake/vita/README.md' },
      ],
      meta: [
        { label: '运行环境', html: 'HENkaku / Enso 真机或 Vita3K 模拟器' },
        { label: '安装包格式', html: '<code>AliceHub-*-psvita.vpk</code>（单包 4 SELF）' },
        { label: '游戏目录', html: '<code>ux0:data/AliceHub/&lt;引擎&gt;/games/</code>' },
        { label: '局内菜单', html: '同时按 <code>L + R</code>' },
      ],
      notice: {
        tone: 'info',
        title: '关于渲染引擎与 libshacccg.suprx 前置插件',
        html: '<strong>Hub 界面、System 1–3 与 System 3.5 游戏</strong>全部采用原生 SDL2 <code>VITA_GXM</code> 2D 硬件渲染，<strong>无需任何额外插件即可直接运行</strong>。仅运行 <strong>System 4.x 游戏</strong>（<code>xsystem4.self</code> / <code>vitaGL</code>）时需通过 <strong>ShaRKBR33D</strong> 提前安装 <code>ur0:data/libshacccg.suprx</code>。',
      },
      steps: [
        {
          title: '通过 VitaShell 安装 VPK',
          html: `
            <ol>
              <li>点击上方「下载 PS Vita VPK」获取 <code>AliceHub-*-psvita.vpk</code>。</li>
              <li>通过 USB / FTP 将 VPK 传输到记忆棒 <code>ux0:</code> 目录，在 PS Vita 上打开 <strong>VitaShell</strong> 选中并安装（提示需要扩展权限时选择允许，用于访问 <code>ux0:</code> 与多 SELF 链式启动）。</li>
              <li>安装完成后即可在 LiveArea 桌面看到 AliceHub 气泡图标；亦支持直接在 <strong>Vita3K</strong> 模拟器中安装体验。</li>
            </ol>
          `,
        },
        {
          title: '安装 System 4 前置着色器编译器（游玩 System 4 作品必做）',
          html: `
            <ul>
              <li>如果你仅游玩 System 1–3 或 System 3.5 作品（如《鬼畜王兰斯》《大恶司》《夜来了！》等），可跳过此步直接开玩。</li>
              <li>如需运行 <strong>System 4.x</strong> 作品，请在 PS Vita 上运行 <strong>ShaRKBR33D</strong> 自动提取并安装 <code>ur0:data/libshacccg.suprx</code>（首次编译的 <code>.gxp</code> 着色器会自动缓存至 <code>ux0:data/shader_cache/</code> 以加速后续启动）。</li>
            </ul>
          `,
          callout: {
            tone: 'warn',
            title: '物理内存提示',
            html: 'PS Vita 总内存为 512 MB（已启用扩展内存模式，约 330–400 MB 可用）。System 1–3、System 3.5 及中小型 System 4 作品运行流畅；超大型 System 4 作品（如《兰斯 10》）可能超出 Vita 物理内存上限。',
          },
        },
        {
          title: '导入或复制游戏文件',
          html: `
            <ul>
              <li><strong>Hub 内置导入</strong>：打开 AliceHub，按 <strong><code>△</code></strong> 进入设置使用本地导入，支持直接浏览 <code>ux0:</code> / <code>uma0:</code> / <code>imc0:</code> 下的文件夹或 <code>.zip</code> / <code>.fdi</code> / <code>.iso</code> 归档。</li>
              <li><strong>手动拷贝到 ux0:</strong>：按以下目录结构放置后重启或重新扫描即可识别封面与启动：</li>
            </ul>
          `,
          codes: [
            {
              label: 'PS Vita 游戏与数据目录结构',
              toast: 'PS Vita ux0 目录路径',
              code: `ux0:data/AliceHub/system3/games/<游戏名>/      # System 1–3 (system3.self)
ux0:data/AliceHub/xsystem35/games/<游戏名>/    # System 3.5 (xsystem35.self)
ux0:data/AliceHub/xsystem4/games/<游戏名>/     # System 4.x (xsystem4.self)
ux0:data/AliceHub/<引擎>/screenshots/          # 一键纯净截图输出目录`,
            },
          ],
        },
        {
          title: 'PS Vita 键位与局内菜单',
          html: '',
          table: {
            headers: ['场景', '按键 / 操作', '功能'],
            rows: [
              ['Hub 界面', '<code>十字键 / 左摇杆</code> · <code>正面触屏</code>', '浏览游戏库与菜单项'],
              ['Hub 界面', '<code>× / ○</code>（自动遵循主机确认键设置）', '确认 / 返回'],
              ['Hub 界面', '<code>△</code> / <code>□</code> / <code>L · R</code>', '设置 / 搜索 / 翻页（文本输入调用原生 PS Vita IME 键盘）'],
              ['游戏内', '<code>L + R</code>', '唤出中文/多语局内菜单（即时存档、混音、超分、截图、修改器、关闭游戏返回 Hub）'],
            ],
          },
        },
      ],
    },
    en: {
      title: 'PlayStation Vita (VPK) Installation Guide',
      lead: 'Single multi-SELF VPK (TITLE_ID=ALHB00001) bundling AliceHub and all 3 engines with extended memory mode (ATTRIBUTE2=12). Works on HENkaku/Enso consoles and Vita3K.',
      primaryLabel: 'Download PS Vita VPK',
      secondaryActions: [
        { label: 'cmake/vita/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/cmake/vita/README.md' },
      ],
      meta: [
        { label: 'Environment', html: 'HENkaku / Enso PS Vita or Vita3K' },
        { label: 'Package', html: '<code>AliceHub-*-psvita.vpk</code> (4 SELFs)' },
        { label: 'Games Path', html: '<code>ux0:data/AliceHub/&lt;engine&gt;/games/</code>' },
        { label: 'In-Game Menu', html: 'Press <code>L + R</code>' },
      ],
      notice: {
        tone: 'info',
        title: 'Renderer & libshacccg.suprx Requirement',
        html: '<strong>Hub UI, System 1–3, and System 3.5</strong> use native SDL2 <code>VITA_GXM</code> rendering and require <strong>no extra plugins</strong>. Running <strong>System 4.x</strong> titles (<code>xsystem4.self</code> / <code>vitaGL</code>) requires <code>ur0:data/libshacccg.suprx</code> installed via <strong>ShaRKBR33D</strong>.',
      },
      steps: [
        {
          title: 'Install VPK via VitaShell',
          html: `
            <p>Copy <code>AliceHub-*-psvita.vpk</code> to <code>ux0:</code> via USB/FTP and install it with <strong>VitaShell</strong> (approve extended permissions when prompted for <code>ux0:</code> access and multi-SELF launching). Also installable directly in <strong>Vita3K</strong>.</p>
          `,
        },
        {
          title: 'Install libshacccg.suprx (For System 4.x Games Only)',
          html: `
            <p>Run <strong>ShaRKBR33D</strong> on your PS Vita to install <code>ur0:data/libshacccg.suprx</code>. Compiled <code>.gxp</code> shaders are automatically cached in <code>ux0:data/shader_cache/</code>.</p>
          `,
          callout: {
            tone: 'warn',
            title: 'RAM Note',
            html: 'PS Vita has 512 MB total RAM (~330–400 MB usable with extended memory mode). System 1–3, System 3.5, and small/medium System 4 games run smoothly; very large System 4 titles (e.g. Rance X) may exceed physical Vita RAM.',
          },
        },
        {
          title: 'Add Games & Controls',
          html: `
            <ul>
              <li>Press <strong><code>△</code></strong> in Hub to import folders / <code>.zip</code> / <code>.fdi</code> / <code>.iso</code> from <code>ux0:</code>, <code>uma0:</code>, or <code>imc0:</code>, or copy directly to <code>ux0:data/AliceHub/&lt;system3|xsystem35|xsystem4&gt;/games/&lt;GameName&gt;/</code>.</li>
              <li>Automatically adapts to your Vita's Enter button (<code>○</code> / <code>×</code>), supports front touch and native PS Vita IME keyboard. Press <strong><code>L + R</code></strong> in-game for the runtime menu (10-slot quick saves, 4-bus mixer, upscaling, clean PNG screenshots, live modifiers, and clean return to Hub).</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'PlayStation Vita（VPK）詳細導入ガイド',
      lead: '単一 VPK 内に Hub と 3 エンジン（計 4 SELF）を収録した PS Vita ネイティブ版です。拡張メモリモード有効化済みで実機・Vita3K に対応しています。',
      primaryLabel: 'PS Vita VPK をダウンロード',
      secondaryActions: [
        { label: 'cmake/vita/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/cmake/vita/README.md' },
      ],
      meta: [
        { label: '動作環境', html: 'HENkaku / Enso 実機 または Vita3K' },
        { label: '配布形式', html: '<code>AliceHub-*-psvita.vpk</code>（4 SELF 収録）' },
        { label: 'ゲーム配置', html: '<code>ux0:data/AliceHub/&lt;エンジン&gt;/games/</code>' },
        { label: 'ゲーム内メニュー', html: '<code>L + R</code> 同時押し' },
      ],
      notice: {
        tone: 'info',
        title: 'libshacccg.suprx について',
        html: '<strong>Hub・System 1–3・System 3.5</strong> はネイティブ <code>VITA_GXM</code> 描画のため<strong>追加プラグイン不要</strong>で動作します。<strong>System 4.x</strong> 作品の実行には <strong>ShaRKBR33D</strong> による <code>ur0:data/libshacccg.suprx</code> 導入が必要です。',
      },
      steps: [
        {
          title: 'VitaShell で VPK を導入',
          html: `
            <p><code>AliceHub-*-psvita.vpk</code> を <code>ux0:</code> に転送し、<strong>VitaShell</strong> でインストールします（拡張権限の確認が出た場合は許可してください）。</p>
          `,
        },
        {
          title: 'ゲームの配置と操作方法',
          html: `
            <p>アプリ内のローカル取り込み（<code>ux0:</code> / <code>uma0:</code> / <code>imc0:</code>）または <code>ux0:data/AliceHub/&lt;system3|xsystem35|xsystem4&gt;/games/&lt;ゲーム名&gt;/</code> へ配置します。本体の決定ボタン（○ / ×）に自動対応し、プレイ中は <strong><code>L + R</code></strong> でゲーム内メニュー（即時セーブ、独立ミキサー、超解像、PNG 撮影、修飾子、Hub 復帰）を開けます。</p>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     8. LINUX (KDE FLATPAK)
     ====================================================================== */
  linux: {
    badge: 'Linux Desktop · Flatpak',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/linux-desktop/README.md',
    zh: {
      title: 'Linux 桌面版（KDE Flatpak）详细安装教程',
      lead: '基于 KDE Kirigami（Qt 6）打造的原生 Linux 桌面客户端，适用于 KDE Plasma、GNOME 等支持 Flatpak 的 x86_64 发行版，功能与 Windows / macOS 版一致。',
      primaryLabel: '下载 Linux Flatpak',
      secondaryActions: [
        { label: '软件源镜像 (store.000.moe) ↗', href: 'https://store.000.moe/#linux-flatpak' },
        { label: 'linux-desktop/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/linux-desktop/README.md' },
      ],
      meta: [
        { label: '系统要求', html: 'x86_64 Linux + Flatpak（自动拉取 KDE 6.11 运行时）' },
        { label: '安装包格式', html: '<code>AliceHub-*-linux-x86_64.flatpak</code>' },
        { label: '应用 ID', html: '<code>org.alicehub.AliceHub</code>' },
        { label: '数据目录', html: '<code>~/.local/share/AliceHub</code>（与 Steam Deck 共用）' },
      ],
      steps: [
        {
          title: '下载 Flatpak 安装包',
          html: `
            <p>点击上方「下载 Linux Flatpak」（或通过 <code>store.000.moe</code> 镜像）获取 <code>AliceHub-*-linux-x86_64.flatpak</code>。请确保系统已安装 <code>flatpak</code>。</p>
          `,
        },
        {
          title: '通过终端安装并启动',
          html: `
            <p>首次安装会自动从 Flathub 拉取 <code>org.kde.Platform//6.11</code> 运行时，按顺序执行以下命令即可：</p>
          `,
          codes: [
            {
              label: 'Flatpak 安装与启动命令',
              toast: 'Flatpak 安装命令',
              code: `flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user AliceHub-*-linux-x86_64.flatpak
flatpak run org.alicehub.AliceHub`,
            },
          ],
        },
        {
          title: '数据共享与功能说明',
          html: `
            <ul>
              <li>安装后会在桌面应用菜单生成 <strong>AliceHub</strong> 快捷方式，直接点击即可启动。</li>
              <li>与 Steam Deck AppImage 版共用 <code>~/.local/share/AliceHub</code> 目录下的游戏库与存档，切换客户端无需重复导入。</li>
              <li>支持本地文件夹 / 压缩包 / 光盘镜像导入、多实例与无损 MOD/补丁管理、10 槽即时存档（含缩略图）、独立混音器、画面超分热切换、AI 实时翻译、实时修改器与 WebDAV 云同步。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'Linux Desktop (KDE Flatpak) Installation Guide',
      lead: 'Native KDE Kirigami (Qt 6) desktop client for x86_64 Linux distributions with Flatpak (KDE Plasma, GNOME, etc.), matching Windows and macOS feature parity.',
      primaryLabel: 'Download Linux Flatpak',
      secondaryActions: [
        { label: 'Mirror (store.000.moe) ↗', href: 'https://store.000.moe/#linux-flatpak' },
        { label: 'linux-desktop/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/linux-desktop/README.md' },
      ],
      meta: [
        { label: 'Requirement', html: 'x86_64 Linux with Flatpak (KDE 6.11 runtime)' },
        { label: 'Package', html: '<code>AliceHub-*-linux-x86_64.flatpak</code>' },
        { label: 'App ID', html: '<code>org.alicehub.AliceHub</code>' },
        { label: 'Data Directory', html: '<code>~/.local/share/AliceHub</code>' },
      ],
      steps: [
        {
          title: 'Download and Install via Flatpak',
          html: `
            <p>Download <code>AliceHub-*-linux-x86_64.flatpak</code> and run the commands below (Flathub provides the <code>org.kde.Platform//6.11</code> runtime on first install):</p>
          `,
          codes: [
            {
              label: 'Flatpak Install & Run',
              toast: 'Flatpak commands',
              code: `flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user AliceHub-*-linux-x86_64.flatpak
flatpak run org.alicehub.AliceHub`,
            },
          ],
        },
        {
          title: 'Shared Library & Features',
          html: `
            <p>Shares games and saves under <code>~/.local/share/AliceHub</code> with the Steam Deck AppImage build, and includes full MOD/patch backup management, 10-slot quick saves, 4-bus mixer, live upscaling, AI translation, modifiers, and WebDAV sync.</p>
          `,
        },
      ],
    },
    ja: {
      title: 'Linux デスクトップ版（KDE Flatpak）詳細導入ガイド',
      lead: 'KDE Kirigami（Qt 6）製のネイティブ Linux デスクトップクライアントです。Flatpak 対応の x86_64 環境で簡単に導入できます。',
      primaryLabel: 'Linux Flatpak をダウンロード',
      secondaryActions: [
        { label: 'ミラー (store.000.moe) ↗', href: 'https://store.000.moe/#linux-flatpak' },
        { label: 'linux-desktop/README.md ↗', href: 'https://github.com/TomorrowX6/AliceHub/blob/main/linux-desktop/README.md' },
      ],
      meta: [
        { label: '動作要件', html: 'x86_64 Linux + Flatpak（KDE 6.11 ランタイム）' },
        { label: '配布形式', html: '<code>AliceHub-*-linux-x86_64.flatpak</code>' },
        { label: 'アプリ ID', html: '<code>org.alicehub.AliceHub</code>' },
        { label: 'データ保存先', html: '<code>~/.local/share/AliceHub</code>' },
      ],
      steps: [
        {
          title: 'Flatpak による導入と起動',
          html: `
            <p><code>AliceHub-*-linux-x86_64.flatpak</code> をダウンロードし、以下を実行します（初回は Flathub から KDE 6.11 ランタイムが自動取得されます）：</p>
          `,
          codes: [
            {
              label: 'Flatpak コマンド',
              toast: 'Flatpak コマンド',
              code: `flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak install --user AliceHub-*-linux-x86_64.flatpak
flatpak run org.alicehub.AliceHub`,
            },
          ],
        },
        {
          title: 'ライブラリ共有',
          html: `
            <p>ゲームとセーブは Steam Deck 版と共通の <code>~/.local/share/AliceHub</code> に保存されます。</p>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     9. STEAM DECK (APPIMAGE)
     ====================================================================== */
  steamdeck: {
    badge: 'Steam Deck · AppImage',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/README.md',
    zh: {
      title: 'Steam Deck（手柄版 AppImage）详细安装教程',
      lead: '专为 Steam Deck / SteamOS 与掌机 PC 设计的手柄优先界面（与 Switch 版一致），便携免安装单文件 AppImage，同样适用于 glibc 2.35+ 的 x86_64 Linux。',
      primaryLabel: '下载 Steam Deck AppImage',
      secondaryActions: [
        { label: '软件源镜像 (store.000.moe) ↗', href: 'https://store.000.moe/#steamdeck' },
      ],
      meta: [
        { label: '系统要求', html: 'SteamOS / Ubuntu 22.04+ / Arch 等（glibc 2.35+ · <code>x86_64</code>）' },
        { label: '安装包格式', html: '<code>AliceHub-*-steamdeck-x86_64.AppImage</code>' },
        { label: '数据目录', html: '<code>~/.local/share/AliceHub</code>（支持 <code>ALICEHUB_DATA_DIR</code>）' },
        { label: '局内菜单', html: '键盘 <code>F1</code> 或手柄 <code>LB + RB</code>' },
      ],
      steps: [
        {
          title: '下载并赋予执行权限',
          html: `
            <p>在 Steam Deck 切换到<strong>桌面模式（Desktop Mode）</strong>，下载 <code>AliceHub-*-steamdeck-x86_64.AppImage</code> 后，右键文件 →「属性 → 权限」勾选「<strong>可执行</strong>」，或在终端中执行：</p>
          `,
          codes: [
            {
              label: '赋予执行权限并启动',
              toast: 'AppImage 启动命令',
              code: `chmod +x AliceHub-*-steamdeck-x86_64.AppImage
./AliceHub-*-steamdeck-x86_64.AppImage

# 若精简系统缺少 FUSE（无法直接挂载 AppImage）：
./AliceHub-*-steamdeck-x86_64.AppImage --appimage-extract-and-run`,
            },
          ],
        },
        {
          title: '添加到 Steam 游戏模式（推荐）',
          html: `
            <ol>
              <li>在桌面模式中将 AppImage 放到固定目录（例如 <code>~/Applications/</code>）。</li>
              <li>右键点击该 AppImage 文件，选择「<strong>添加到 Steam（Add to Steam）</strong>」。</li>
              <li>切回<strong>游戏模式（Gaming Mode）</strong>，在「非 Steam」库中直接启动 AliceHub，即可搭配 Steam Input 手柄布局与 1280×800 掌机界面流畅游玩。</li>
            </ol>
          `,
        },
        {
          title: '数据目录与局内快捷键',
          html: `
            <ul>
              <li>游戏库与存档默认保存于 <code>~/.local/share/AliceHub</code>（与 Linux KDE Flatpak 版互通）；如需放到 SD 卡，可在 Steam 启动选项中设置 <code>ALICEHUB_DATA_DIR=/run/media/mmcblk0p1/AliceHub %command%</code>。</li>
              <li>游戏中按键盘 <strong><code>F1</code></strong> 或手柄 <strong><code>LB + RB</code></strong> 呼出局内菜单（10 槽即时存档、独立混音器、画面超分、倍速、纯净截图、实时修改器与快速关闭游戏）。</li>
            </ul>
          `,
        },
      ],
    },
    en: {
      title: 'Steam Deck (AppImage) Installation Guide',
      lead: 'Gamepad-first portable AppImage built for Steam Deck / SteamOS and x86_64 Linux (glibc 2.35+), sharing the streamlined console UI with Switch.',
      primaryLabel: 'Download Steam Deck AppImage',
      secondaryActions: [
        { label: 'Mirror (store.000.moe) ↗', href: 'https://store.000.moe/#steamdeck' },
      ],
      meta: [
        { label: 'Requirement', html: 'SteamOS or x86_64 Linux (glibc 2.35+)' },
        { label: 'Package', html: '<code>AliceHub-*-steamdeck-x86_64.AppImage</code>' },
        { label: 'Data Directory', html: '<code>~/.local/share/AliceHub</code> (<code>ALICEHUB_DATA_DIR</code>)' },
        { label: 'In-Game Menu', html: '<code>F1</code> or Controller <code>LB + RB</code>' },
      ],
      steps: [
        {
          title: 'Make Executable and Run',
          html: `
            <p>Download <code>AliceHub-*-steamdeck-x86_64.AppImage</code>, mark it executable (via file Properties or terminal), and launch:</p>
          `,
          codes: [
            {
              label: 'Run AppImage',
              toast: 'AppImage run command',
              code: `chmod +x AliceHub-*-steamdeck-x86_64.AppImage
./AliceHub-*-steamdeck-x86_64.AppImage

# If FUSE is unavailable:
./AliceHub-*-steamdeck-x86_64.AppImage --appimage-extract-and-run`,
            },
          ],
        },
        {
          title: 'Add to Steam Gaming Mode',
          html: `
            <ol>
              <li>Switch Steam Deck to <strong>Desktop Mode</strong> and move the AppImage into a permanent folder (e.g. <code>~/Applications/</code>).</li>
              <li>Right-click the AppImage and choose <strong>Add to Steam</strong>.</li>
              <li>Return to <strong>Gaming Mode</strong> to launch with native controller navigation and Steam Input.</li>
            </ol>
          `,
        },
        {
          title: 'Custom SD Path & Shortcuts',
          html: `
            <ul>
              <li>Data defaults to <code>~/.local/share/AliceHub</code>. To store games on microSD, set Steam Launch Options to <code>ALICEHUB_DATA_DIR=/run/media/mmcblk0p1/AliceHub %command%</code>.</li>
              <li>Press <strong><code>F1</code></strong> or <strong><code>LB + RB</code></strong> during gameplay to open the runtime menu.</li>
            </ul>
          `,
        },
      ],
    },
    ja: {
      title: 'Steam Deck（AppImage）詳細導入ガイド',
      lead: 'Steam Deck / SteamOS および glibc 2.35+ の x86_64 Linux 向けゲームパッド優先 UI のポータブル AppImage です。',
      primaryLabel: 'Steam Deck AppImage を入手',
      secondaryActions: [
        { label: 'ミラー (store.000.moe) ↗', href: 'https://store.000.moe/#steamdeck' },
      ],
      meta: [
        { label: '動作要件', html: 'SteamOS / x86_64 Linux（glibc 2.35+）' },
        { label: '配布形式', html: '<code>AliceHub-*-steamdeck-x86_64.AppImage</code>' },
        { label: 'データ保存先', html: '<code>~/.local/share/AliceHub</code>（<code>ALICEHUB_DATA_DIR</code>）' },
        { label: 'ゲーム内メニュー', html: '<code>F1</code> または <code>LB + RB</code>' },
      ],
      steps: [
        {
          title: '実行権限の付与と起動',
          html: `
            <p>デスクトップモードでダウンロードし、実行権限を付与して起動します（FUSE がない環境では <code>--appimage-extract-and-run</code> を使用）：</p>
          `,
          codes: [
            {
              label: '起動コマンド',
              toast: 'AppImage 起動コマンド',
              code: `chmod +x AliceHub-*-steamdeck-x86_64.AppImage
./AliceHub-*-steamdeck-x86_64.AppImage`,
            },
          ],
        },
        {
          title: 'Gaming Mode への登録と操作',
          html: `
            <p>AppImage を右クリックして「<strong>Steam に追加</strong>」すると Gaming Mode から起動できます。プレイ中は <strong><code>F1</code></strong> または <strong><code>LB + RB</code></strong> でメニューを開けます。</p>
          `,
        },
      ],
    },
  },

  /* ======================================================================
     10. WEB / WEBASSEMBLY (WASM)
     ====================================================================== */
  web: {
    badge: 'Web · WebAssembly (WASM)',
    primaryHref: '../../play/',
    docUrl: 'https://github.com/TomorrowX6/AliceHub/blob/main/README.md',
    zh: {
      title: 'Web / 浏览器版（WebAssembly）使用与自部署教程',
      lead: '免安装打开浏览器即可在本地运行 System 1–4 全部引擎，支持桌面端与移动端横屏虚拟手柄；亦提供离线静态包支持局域网 / NAS 私有部署。',
      primaryLabel: '立即在线游玩',
      primaryBadge: 'alice.000.moe/play',
      secondaryActions: [
        { label: '下载离线静态包 (ZIP)', assetDownload: true },
      ],
      meta: [
        { label: '浏览器要求', html: 'Chrome / Edge / Safari / Firefox（现代浏览器）' },
        { label: '隐私保护', html: '100% 浏览器本地运行，<strong>不上传游戏与存档</strong>' },
        { label: '本地存储', html: 'OPFS / IndexedDB 持久化 + ZIP 存档导入导出' },
        { label: '离线部署包', html: '<code>AliceHub-*-web-wasm.zip</code>' },
      ],
      steps: [
        {
          title: '在线直接游玩（无需安装）',
          html: `
            <ol>
              <li>点击上方「<strong>立即在线游玩</strong>」打开 <a href="../../play/"><code>alice.000.moe/play/</code></a>。</li>
              <li>点击「导入游戏」选择电脑或手机本地的游戏文件夹（或 <code>.zip</code> 压缩包），浏览器将自动识别 System 1–4 引擎并在本地启动。</li>
              <li>所有游戏资源与存档仅保存在浏览器本地（OPFS / IndexedDB），不会上传到任何服务器。</li>
            </ol>
          `,
        },
        {
          title: '功能与体验特性',
          html: `
            <ul>
              <li><strong>高清字体与画面</strong>：内置 <strong>Noto Sans CJK</strong> 字体并支持上传自定义字体与切换文字编码；启用 HiDPI WebGL2 Lanczos-2 高清画面缩放与超分。</li>
              <li><strong>完整局内工具栏</strong>：支持倍速调节、Ctrl 剧情快进、10 槽即时存档、四轨独立混音器、实时修改器面板、一键截图与存档 ZIP 导入/导出。</li>
              <li><strong>移动端与手柄</strong>：手机 / 平板浏览器自动适配横屏与触控虚拟手柄，同时支持浏览器 Gamepad API 蓝牙/USB 手柄。</li>
            </ul>
          `,
        },
        {
          title: '离线包私有部署（本地 / NAS / Nginx）',
          html: `
            <p>如需在离线局域网或个人服务器自建，点击上方「下载离线静态包 (ZIP)」获取 <code>AliceHub-*-web-wasm.zip</code>，解压后用任意静态 HTTP 服务器托管即可（不可直接双击 <code>file://</code> 打开）：</p>
          `,
          codes: [
            {
              label: '使用 Python 一键本地托管',
              toast: 'Python 静态托管命令',
              code: `unzip AliceHub-*-web-wasm.zip -d alicehub-web
cd alicehub-web
python3 -m http.server 8080
# 浏览器访问 http://127.0.0.1:8080/`,
            },
          ],
          callout: {
            tone: 'tip',
            title: '推荐启用 HTTPS 或 localhost 访问',
            html: '现代浏览器仅在安全上下文（<code>https://</code> 或 <code>http://localhost</code> / <code>127.0.0.1</code>）中开放完整 OPFS 本地高速文件系统权限。',
          },
        },
      ],
    },
    en: {
      title: 'Web / Browser (WebAssembly) Guide',
      lead: 'Play AliceSoft System 1–4 games directly in your browser with zero installation and 100% local execution, or self-host the offline static package.',
      primaryLabel: 'Play Online Now',
      primaryBadge: 'alice.000.moe/play',
      secondaryActions: [
        { label: 'Download Offline ZIP', assetDownload: true },
      ],
      meta: [
        { label: 'Browser', html: 'Chrome / Edge / Safari / Firefox (modern)' },
        { label: 'Privacy', html: '100% local execution — <strong>no files uploaded</strong>' },
        { label: 'Storage', html: 'OPFS / IndexedDB + Save ZIP import/export' },
        { label: 'Self-Host Pack', html: '<code>AliceHub-*-web-wasm.zip</code>' },
      ],
      steps: [
        {
          title: 'Play Online Instantly (Zero Install)',
          html: `
            <ol>
              <li>Click <strong>Play Online Now</strong> to open <a href="../../play/"><code>alice.000.moe/play/</code></a>.</li>
              <li>Drop or select a local game folder or <code>.zip</code> archive—System 1–4 engines are detected automatically and run entirely inside your browser.</li>
            </ol>
          `,
        },
        {
          title: 'Built-In Features',
          html: `
            <ul>
              <li>Embedded <strong>Noto Sans CJK</strong> font + custom font upload & text encoding switcher, HiDPI WebGL2 Lanczos-2 scaling, speed control, Ctrl skip, 10-slot quick saves, 4-bus mixer, live modifier panel, mobile landscape virtual controls, gamepad support, and save ZIP backup/restore.</li>
            </ul>
          `,
        },
        {
          title: 'Self-Hosting the Offline Package',
          html: `
            <p>Download <code>AliceHub-*-web-wasm.zip</code> and serve it over any static HTTP server (<code>https://</code> or <code>localhost</code> recommended for full OPFS storage):</p>
          `,
          codes: [
            {
              label: 'Quick Local Static Server',
              toast: 'Python http.server command',
              code: `unzip AliceHub-*-web-wasm.zip -d alicehub-web
cd alicehub-web
python3 -m http.server 8080`,
            },
          ],
        },
      ],
    },
    ja: {
      title: 'Web / ブラウザ版（WebAssembly）利用ガイド',
      lead: 'インストール不要でブラウザ上から System 1–4 を完全ローカル実行できます。オフライン静的パッケージによるセルフホストにも対応しています。',
      primaryLabel: '今すぐブラウザで起動',
      primaryBadge: 'alice.000.moe/play',
      secondaryActions: [
        { label: 'オフライン ZIP を入手', assetDownload: true },
      ],
      meta: [
        { label: '対応ブラウザ', html: 'Chrome / Edge / Safari / Firefox' },
        { label: 'プライバシー', html: '完全ローカル実行（<strong>サーバー送信なし</strong>）' },
        { label: 'データ保存', html: 'OPFS / IndexedDB + セーブ ZIP 入出力' },
        { label: 'セルフホスト', html: '<code>AliceHub-*-web-wasm.zip</code>' },
      ],
      steps: [
        {
          title: 'オンラインでそのまま遊ぶ',
          html: `
            <p><a href="../../play/"><code>alice.000.moe/play/</code></a> を開き、ローカルのゲームフォルダまたは <code>.zip</code> を選択するだけでプレイできます。すべてのデータとセーブはブラウザ内のみに保持されます。</p>
          `,
        },
        {
          title: '主な機能とオフライン配布',
          html: `
            <ul>
              <li>Noto Sans CJK 内蔵（カスタムフォント対応）、HiDPI WebGL2 スケーリング、倍速、10 スロット即時セーブ、4 系統ミキサー、修飾子パネル、モバイル仮想パッド・コントローラーに対応。</li>
              <li>セルフホスト時は <code>AliceHub-*-web-wasm.zip</code> を展開し、任意の静的 HTTP サーバーで配信してください。</li>
            </ul>
          `,
          codes: [
            {
              label: 'Python ローカル配信例',
              toast: 'Python 配信コマンド',
              code: `unzip AliceHub-*-web-wasm.zip -d alicehub-web
cd alicehub-web
python3 -m http.server 8080`,
            },
          ],
        },
      ],
    },
  },
};
