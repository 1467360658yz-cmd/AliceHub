/**
 * AliceHub Web Player — Localization (zh / en / ja)
 */

export const LANG_STORAGE_KEY = 'alicehub.web.lang';
export const SUPPORTED_LANGS = ['zh', 'en', 'ja'];

export const MESSAGES = {
  zh: {
    'app.title': 'AliceHub Web Player',
    'app.subtitle': '浏览器原生运行 AliceSoft System 4 / 3.5 / 3 游戏',
    'nav.home': '官网',
    'nav.github': 'GitHub',
    'nav.saves': '存档管理',
    'nav.importFolder': '导入文件夹',
    'nav.importZip': '导入 ZIP',

    'privacy.badge': '100% 本地运行',
    'privacy.text': '所有游戏文件与存档均保留在浏览器本地（OPFS / IndexedDB），零上传、离线可用。',

    'drop.title': '拖放游戏文件夹或 .zip 压缩包到此处',
    'drop.titleMobile': '导入本地游戏文件夹或 .zip 压缩包',
    'drop.subtitle': '自动识别 System 4 / System 3.5 / System 3 · 支持 GB 级大文件流式读取',
    'drop.btnFolder': '选择游戏文件夹',
    'drop.btnZip': '选择 ZIP 压缩包',
    'drop.hint': 'Chromium / Edge 支持直接挂载本地文件夹（零复制）；Safari / Firefox 自动回退到浏览器本地存储。',
    'drop.hintMobile': '手机端推荐直接导入 .zip 压缩包；文件与存档均保存在本机浏览器，零上传、离线可用。',

    'filter.all': '全部',
    'filter.xsystem4': 'System 4',
    'filter.xsystem35': 'System 3.5',
    'filter.system3': 'System 3',
    'search.placeholder': '搜索游戏名称、引擎或路径…',

    'library.heading': '游戏库',
    'library.count': '{count} 款游戏',
    'library.emptyTitle': '还没有导入任何游戏',
    'library.emptyDesc': '将本地 AliceSoft 游戏目录或 ZIP 包拖入上方区域，即可在浏览器中直接游玩。',
    'library.noMatch': '没有匹配当前筛选条件的游戏。',

    'card.play': '启动游玩',
    'card.saves': '存档',
    'card.remove': '移除',
    'card.removeConfirm': '确认移除',
    'card.source.handle': '本地文件夹',
    'card.source.opfs': 'OPFS 本地',
    'card.source.session': '当前会话',
    'card.files': '{count} 个文件',
    'card.saveCount': '{count} 个存档',
    'card.lastPlayed': '上次游玩：{time}',
    'card.neverPlayed': '尚未游玩',

    'player.back': '返回游戏库',
    'player.backConfirm': '正在同步存档并退出游戏…',
    'player.hudToggle': '折叠/展开工具栏',
    'player.moreTools': '工具',
    'player.speed': '倍速',
    'player.ctrlSkip': '快进',
    'player.screenshot': '截图',
    'player.vpad': '虚拟手柄',
    'player.saveSync': '同步存档',
    'player.saveExport': '导出存档',
    'player.fullscreen': '全屏',
    'player.exitFullscreen': '退出全屏',
    'player.touchHint': '单指轻点＝左键 · 双指轻点＝右键菜单',
    'player.immersiveHint': '已切换沉浸模式（点击右上角 HUD 恢复工具栏）',
    'player.loading': '正在初始化引擎…',
    'player.loadingEngine': '正在加载 {engine} 运行时…',
    'player.loadingAssets': '正在加载字体与运行资源…',
    'player.mountingGame': '正在挂载游戏文件（{count} 个）…',
    'player.syncingSaves': '正在从本地恢复存档…',
    'player.starting': '正在启动《{title}》…',
    'player.canvasHint': '点击画面聚焦输入 · 键盘 / 鼠标 / 手柄均可用',

    'vpad.confirm': '确认',
    'vpad.cancel': '取消',
    'vpad.skip': 'Ctrl 快进',
    'vpad.hideHud': '隐藏界面',

    'saves.title': '存档管理',
    'saves.subtitle': '浏览、导出与恢复保存在浏览器 IndexedDB 中的全部游戏存档',
    'saves.empty': '暂无本地存档。开始游戏并保存后，存档会显示在这里。',
    'saves.files': '{count} 个文件',
    'saves.export': '导出 ZIP',
    'saves.import': '导入 ZIP',
    'saves.delete': '删除',
    'saves.deleteConfirm': '确认删除？',
    'saves.close': '关闭',
    'saves.refresh': '刷新',
    'saves.importTarget': '导入到当前存档槽',

    'prompt.inputString': '请输入文本',
    'prompt.inputNumber': '请输入数字 ({min} - {max})',

    'toast.importing': '正在扫描：{name}…',
    'toast.extracting': '正在解压 {name}（{done}/{total}）…',
    'toast.imported': '已导入《{title}》（{engine}）',
    'toast.importFailed': '导入失败：{reason}',
    'toast.unrecognized': '未能在所选目录或压缩包中识别出 System 4 / 3.5 / 3 游戏数据。',
    'toast.removed': '已从游戏库移除《{title}》',
    'toast.permissionNeeded': '需要重新授权访问本地文件夹《{title}》',
    'toast.permissionDenied': '未获得文件夹读取权限，无法启动游戏。',
    'toast.sessionExpired': '会话游戏在刷新页面后已释放，请重新导入。',
    'toast.engineMissing': '未找到 {engine} WASM 引擎文件（{url}）。请确认构建产物已部署。',
    'toast.launchFailed': '启动失败：{reason}',
    'toast.saveSynced': '存档已同步到本地',
    'toast.saveExported': '已导出存档：{name}',
    'toast.saveNoFiles': '该游戏目前没有可导出的存档文件',
    'toast.saveImported': '已导入 {count} 个存档文件',
    'toast.saveImportFailed': '存档导入失败：{reason}',
    'toast.saveDeleted': '已删除存档：{key}',
    'toast.screenshotSaved': '已保存高清截图：{name}',
    'toast.screenshotFailed': '截图失败：{reason}',
    'toast.gamepadConnected': '已连接手柄：{name}',
    'toast.gamepadDisconnected': '手柄已断开',
    'toast.speedSet': '游戏速度：{pct}%',
    'toast.skipOn': 'Ctrl 快进已开启',
    'toast.skipOff': 'Ctrl 快进已关闭',
    'toast.opfsFallback': '当前浏览器不支持 OPFS，将仅在本次会话中保留游戏文件。',
    'toast.gameExited': '游戏已退出（代码 {code}）',
  },

  en: {
    'app.title': 'AliceHub Web Player',
    'app.subtitle': 'Play AliceSoft System 4 / 3.5 / 3 games directly in your browser',
    'nav.home': 'Home',
    'nav.github': 'GitHub',
    'nav.saves': 'Saves',
    'nav.importFolder': 'Import Folder',
    'nav.importZip': 'Import ZIP',

    'privacy.badge': '100% Local',
    'privacy.text': 'All game files and save data stay strictly on your device (OPFS / IndexedDB). Zero uploads, works offline.',

    'drop.title': 'Drop a game folder or .zip archive here',
    'drop.titleMobile': 'Import a game folder or .zip archive',
    'drop.subtitle': 'Auto-detects System 4 / System 3.5 / System 3 · Streams multi-GB archives without copying into RAM',
    'drop.btnFolder': 'Choose Folder',
    'drop.btnZip': 'Choose ZIP Archive',
    'drop.hint': 'Chromium / Edge mounts local folders with zero copy; Safari / Firefox persists files cleanly via local browser storage.',
    'drop.hintMobile': 'On mobile, importing a .zip archive is recommended. All files & saves stay offline on your device.',

    'filter.all': 'All',
    'filter.xsystem4': 'System 4',
    'filter.xsystem35': 'System 3.5',
    'filter.system3': 'System 3',
    'search.placeholder': 'Search games by title, engine, or folder…',

    'library.heading': 'Library',
    'library.count': '{count} games',
    'library.emptyTitle': 'No games imported yet',
    'library.emptyDesc': 'Drop an AliceSoft game folder or ZIP archive above to launch directly in the browser.',
    'library.noMatch': 'No games match your current filter.',

    'card.play': 'Play',
    'card.saves': 'Saves',
    'card.remove': 'Remove',
    'card.removeConfirm': 'Confirm',
    'card.source.handle': 'Local Folder',
    'card.source.opfs': 'OPFS',
    'card.source.session': 'Session',
    'card.files': '{count} files',
    'card.saveCount': '{count} save files',
    'card.lastPlayed': 'Last played: {time}',
    'card.neverPlayed': 'Never played',

    'player.back': 'Library',
    'player.backConfirm': 'Syncing saves and exiting…',
    'player.hudToggle': 'Toggle HUD bar',
    'player.moreTools': 'Tools',
    'player.speed': 'Speed',
    'player.ctrlSkip': 'Ctrl Skip',
    'player.screenshot': 'Screenshot',
    'player.vpad': 'Virtual Pad',
    'player.saveSync': 'Sync Saves',
    'player.saveExport': 'Export Saves',
    'player.fullscreen': 'Fullscreen',
    'player.exitFullscreen': 'Exit Fullscreen',
    'player.touchHint': '1-finger tap = Click · 2-finger tap = Right-click',
    'player.immersiveHint': 'Immersive view active (tap HUD in top-right to restore)',
    'player.loading': 'Initializing engine…',
    'player.loadingEngine': 'Loading {engine} runtime…',
    'player.loadingAssets': 'Loading fonts & engine assets…',
    'player.mountingGame': 'Mounting game files ({count})…',
    'player.syncingSaves': 'Restoring saves from IndexedDB…',
    'player.starting': 'Starting {title}…',
    'player.canvasHint': 'Click canvas to focus · Keyboard, mouse & gamepad supported',

    'vpad.confirm': 'OK',
    'vpad.cancel': 'Cancel',
    'vpad.skip': 'Ctrl Skip',
    'vpad.hideHud': 'Hide HUD',

    'saves.title': 'Save Manager',
    'saves.subtitle': 'Inspect, export, restore, and clean game saves stored locally in IndexedDB',
    'saves.empty': 'No saves found yet. Save your progress in a game to see it here.',
    'saves.files': '{count} files',
    'saves.export': 'Export ZIP',
    'saves.import': 'Import ZIP',
    'saves.delete': 'Delete',
    'saves.deleteConfirm': 'Confirm Delete',
    'saves.close': 'Close',
    'saves.refresh': 'Refresh',
    'saves.importTarget': 'Restore into this save slot',

    'prompt.inputString': 'Enter text',
    'prompt.inputNumber': 'Enter a number ({min} - {max})',

    'toast.importing': 'Scanning {name}…',
    'toast.extracting': 'Extracting {name} ({done}/{total})…',
    'toast.imported': 'Imported {title} ({engine})',
    'toast.importFailed': 'Import failed: {reason}',
    'toast.unrecognized': 'No System 4 / System 3.5 / System 3 game files detected in this folder or archive.',
    'toast.removed': 'Removed {title}',
    'toast.permissionNeeded': 'Permission needed to read local folder for {title}',
    'toast.permissionDenied': 'Folder read permission was denied.',
    'toast.sessionExpired': 'Session-only game files were cleared on reload. Please re-import.',
    'toast.engineMissing': 'Missing {engine} WASM bundle ({url}). Ensure engine artifacts are deployed.',
    'toast.launchFailed': 'Launch failed: {reason}',
    'toast.saveSynced': 'Saves synced locally',
    'toast.saveExported': 'Exported saves: {name}',
    'toast.saveNoFiles': 'No save files to export for this game yet',
    'toast.saveImported': 'Imported {count} save files',
    'toast.saveImportFailed': 'Save import failed: {reason}',
    'toast.saveDeleted': 'Deleted saves: {key}',
    'toast.screenshotSaved': 'Saved screenshot: {name}',
    'toast.screenshotFailed': 'Screenshot failed: {reason}',
    'toast.gamepadConnected': 'Gamepad connected: {name}',
    'toast.gamepadDisconnected': 'Gamepad disconnected',
    'toast.speedSet': 'Game speed: {pct}%',
    'toast.skipOn': 'Ctrl Skip ON',
    'toast.skipOff': 'Ctrl Skip OFF',
    'toast.opfsFallback': 'OPFS unavailable in this browser; files will only persist for this session.',
    'toast.gameExited': 'Game exited (code {code})',
  },

  ja: {
    'app.title': 'AliceHub Web Player',
    'app.subtitle': 'ブラウザ上で AliceSoft System 4 / 3.5 / 3 ゲームを直接プレイ',
    'nav.home': 'ホーム',
    'nav.github': 'GitHub',
    'nav.saves': 'セーブ管理',
    'nav.importFolder': 'フォルダを開く',
    'nav.importZip': 'ZIP を読み込む',

    'privacy.badge': '完全ローカル実行',
    'privacy.text': 'ゲームデータとセーブはすべてブラウザ内（OPFS / IndexedDB）に保存され、外部送信は一切ありません。',

    'drop.title': 'ゲームフォルダまたは .zip をここにドロップ',
    'drop.titleMobile': 'ゲームフォルダまたは .zip を読み込む',
    'drop.subtitle': 'System 4 / System 3.5 / System 3 を自動判別 · 大容量アーカイブもストリーミング読込',
    'drop.btnFolder': 'フォルダを選択',
    'drop.btnZip': 'ZIP を選択',
    'drop.hint': 'Chromium / Edge はローカルフォルダを直接参照（コピー不要）。Safari / Firefox はブラウザ内ストレージに保存します。',
    'drop.hintMobile': 'スマホでは .zip の読み込みを推奨します。データとセーブは端末内のみで保持されます。',

    'filter.all': 'すべて',
    'filter.xsystem4': 'System 4',
    'filter.xsystem35': 'System 3.5',
    'filter.system3': 'System 3',
    'search.placeholder': 'タイトル・エンジン・フォルダ名で検索…',

    'library.heading': 'ライブラリ',
    'library.count': '{count} 本',
    'library.emptyTitle': 'ゲームがまだ登録されていません',
    'library.emptyDesc': 'AliceSoft ゲームのフォルダまたは ZIP を上にドロップするとすぐにプレイできます。',
    'library.noMatch': '条件に一致するゲームが見つかりません。',

    'card.play': 'プレイ',
    'card.saves': 'セーブ',
    'card.remove': '削除',
    'card.removeConfirm': '削除を確認',
    'card.source.handle': 'ローカルフォルダ',
    'card.source.opfs': 'OPFS',
    'card.source.session': 'セッションのみ',
    'card.files': '{count} ファイル',
    'card.saveCount': 'セーブ {count} 件',
    'card.lastPlayed': '最終プレイ：{time}',
    'card.neverPlayed': '未プレイ',

    'player.back': 'ライブラリへ',
    'player.backConfirm': 'セーブを同期して終了しています…',
    'player.hudToggle': 'ツールバー切替',
    'player.moreTools': 'ツール',
    'player.speed': '速度',
    'player.ctrlSkip': 'Ctrl スキップ',
    'player.screenshot': 'スクショ',
    'player.vpad': '仮想パッド',
    'player.saveSync': 'セーブ同期',
    'player.saveExport': 'セーブ出力',
    'player.fullscreen': '全画面',
    'player.exitFullscreen': '全画面解除',
    'player.touchHint': '1本指タップ＝クリック · 2本指タップ＝右クリック',
    'player.immersiveHint': '没入モード切替（右上の HUD からツールバーを再表示）',
    'player.loading': 'エンジンを初期化しています…',
    'player.loadingEngine': '{engine} ランタイムを読込中…',
    'player.loadingAssets': 'フォント・アセットを読込中…',
    'player.mountingGame': 'ゲームファイルをマウント中（{count} 件）…',
    'player.syncingSaves': 'IndexedDB からセーブを復元中…',
    'player.starting': '『{title}』を起動中…',
    'player.canvasHint': '画面をクリックして操作 · キーボード・マウス・ゲームパッド対応',

    'vpad.confirm': '決定',
    'vpad.cancel': 'キャンセル',
    'vpad.skip': 'Ctrl スキップ',
    'vpad.hideHud': 'HUD 非表示',

    'saves.title': 'セーブデータ管理',
    'saves.subtitle': 'ブラウザの IndexedDB に保存されたセーブデータの確認・ZIP 出力・復元',
    'saves.empty': 'セーブデータはまだありません。ゲーム内でセーブするとここに表示されます。',
    'saves.files': '{count} ファイル',
    'saves.export': 'ZIP 出力',
    'saves.import': 'ZIP 復元',
    'saves.delete': '削除',
    'saves.deleteConfirm': '本当に削除？',
    'saves.close': '閉じる',
    'saves.refresh': '更新',
    'saves.importTarget': 'このセーブ領域へ復元',

    'prompt.inputString': 'テキストを入力してください',
    'prompt.inputNumber': '数値を入力してください ({min} ～ {max})',

    'toast.importing': '{name} をスキャン中…',
    'toast.extracting': '{name} を展開中（{done}/{total}）…',
    'toast.imported': '『{title}』（{engine}）を追加しました',
    'toast.importFailed': '読み込み失敗：{reason}',
    'toast.unrecognized': 'System 4 / System 3.5 / System 3 のゲームデータが見つかりませんでした。',
    'toast.removed': '『{title}』をライブラリから削除しました',
    'toast.permissionNeeded': '『{title}』のフォルダ読み取り権限を再確認します',
    'toast.permissionDenied': 'フォルダへのアクセス権限が許可されませんでした。',
    'toast.sessionExpired': 'セッション限定データは再読み込みで消去されました。再読み込みしてください。',
    'toast.engineMissing': '{engine} の WASM ファイル（{url}）が見つかりません。',
    'toast.launchFailed': '起動失敗：{reason}',
    'toast.saveSynced': 'セーブデータを同期しました',
    'toast.saveExported': 'セーブを出力しました：{name}',
    'toast.saveNoFiles': '出力できるセーブファイルがまだありません',
    'toast.saveImported': '{count} 件のセーブファイルを復元しました',
    'toast.saveImportFailed': 'セーブ復元失敗：{reason}',
    'toast.saveDeleted': 'セーブを削除しました：{key}',
    'toast.screenshotSaved': 'スクリーンショットを保存：{name}',
    'toast.screenshotFailed': 'スクリーンショット失敗：{reason}',
    'toast.gamepadConnected': 'ゲームパッド接続：{name}',
    'toast.gamepadDisconnected': 'ゲームパッド切断',
    'toast.speedSet': 'ゲーム速度：{pct}%',
    'toast.skipOn': 'Ctrl スキップ ON',
    'toast.skipOff': 'Ctrl スキップ OFF',
    'toast.opfsFallback': 'このブラウザでは OPFS が使えないため、現在のセッションのみ保持されます。',
    'toast.gameExited': 'ゲームが終了しました（コード {code}）',
  },
};

export function detectBrowserLang(nav = globalThis.navigator) {
  const candidates = [];
  if (nav) {
    if (Array.isArray(nav.languages)) candidates.push(...nav.languages);
    if (typeof nav.language === 'string') candidates.push(nav.language);
  }
  for (const raw of candidates) {
    const lower = String(raw || '').toLowerCase();
    if (!lower) continue;
    if (lower.startsWith('zh')) return 'zh';
    if (lower.startsWith('ja')) return 'ja';
    if (lower.startsWith('en')) return 'en';
    return 'en';
  }
  return 'zh';
}

export function loadInitialLang(storage = globalThis.localStorage, nav = globalThis.navigator) {
  try {
    const saved = storage?.getItem?.(LANG_STORAGE_KEY);
    if (saved && SUPPORTED_LANGS.includes(saved)) return saved;
  } catch {
    // ignore storage access errors
  }
  return detectBrowserLang(nav);
}

let currentLang = loadInitialLang();

export function getLang() {
  return currentLang;
}

export function setLang(lang, storage = globalThis.localStorage) {
  if (!SUPPORTED_LANGS.includes(lang)) return currentLang;
  currentLang = lang;
  try {
    storage?.setItem?.(LANG_STORAGE_KEY, lang);
  } catch {
    // ignore storage access errors
  }
  if (typeof document !== 'undefined' && document.documentElement) {
    document.documentElement.lang = lang === 'zh' ? 'zh-CN' : lang === 'ja' ? 'ja' : 'en';
  }
  return currentLang;
}

export function t(key, vars = null, lang = currentLang) {
  const dict = MESSAGES[lang] || MESSAGES.zh;
  let template = dict[key] ?? MESSAGES.en[key] ?? MESSAGES.zh[key] ?? key;
  if (vars && typeof vars === 'object') {
    template = template.replace(/\{([a-zA-Z0-9_]+)\}/g, (match, name) =>
      Object.prototype.hasOwnProperty.call(vars, name) ? String(vars[name]) : match,
    );
  }
  return template;
}

export function applyI18nToDOM(root = typeof document !== 'undefined' ? document : null) {
  if (!root) return;
  for (const el of root.querySelectorAll('[data-i18n]')) {
    const key = el.getAttribute('data-i18n');
    if (key) el.textContent = t(key);
  }
  for (const el of root.querySelectorAll('[data-i18n-placeholder]')) {
    const key = el.getAttribute('data-i18n-placeholder');
    if (key) el.setAttribute('placeholder', t(key));
  }
  for (const el of root.querySelectorAll('[data-i18n-title]')) {
    const key = el.getAttribute('data-i18n-title');
    if (key) el.setAttribute('title', t(key));
  }
  for (const el of root.querySelectorAll('[data-i18n-aria]')) {
    const key = el.getAttribute('data-i18n-aria');
    if (key) el.setAttribute('aria-label', t(key));
  }
}

export function engineDisplayName(engine) {
  switch (engine) {
    case 'xsystem4':
      return 'System 4';
    case 'xsystem35':
      return 'System 3.5';
    case 'system3':
      return 'System 3';
    default:
      return String(engine || 'Unknown');
  }
}
