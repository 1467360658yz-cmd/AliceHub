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
    'privacy.storage': '本地占用 {used} / {quota}',
    'privacy.cacheSize': '字体缓存 {size}',
    'privacy.clearCache': '清理缓存',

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
    'library.countOne': '1 款游戏',
    'library.emptyTitle': '还没有导入任何游戏',
    'library.emptyDesc': '将本地 AliceSoft 游戏目录或 ZIP 包拖入上方区域，即可在浏览器中直接游玩。',
    'library.noMatch': '没有匹配当前筛选条件的游戏。',

    'card.play': '启动游玩',
    'card.saves': '存档',
    'card.settings': '设置',
    'card.remove': '移除',
    'card.removeConfirm': '确认移除',
    'card.source.handle': '本地文件夹',
    'card.source.opfs': 'OPFS 本地',
    'card.source.session': '当前会话',
    'card.files': '{count} 个文件',
    'card.filesOne': '1 个文件',
    'card.saveCount': '{count} 个存档',
    'card.saveCountOne': '1 个存档',
    'card.lastPlayed': '上次游玩：{time}',
    'card.neverPlayed': '尚未游玩',
    'card.customFont': '自定义字体',
    'card.encodingTag': '编码：{enc}',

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
    'player.mixer': '混音器',
    'player.quicksave': '即时存档',
    'player.settings': '控制面板',
    'player.touchHint': '单指轻点＝左键 · 双指轻点＝右键菜单',
    'player.immersiveHint': '已切换沉浸模式（点击右上角 HUD 恢复工具栏）',
    'player.loading': '正在初始化引擎…',
    'player.loadingEngine': '正在加载 {engine} 运行时…',
    'player.loadingAssets': '正在加载字体与运行资源…',
    'player.loadingAssetsProgress': '正在下载字体资源 {loaded} / {total}（{pct}%）…',
    'player.loadingAssetsBytes': '正在下载字体资源 {loaded}…',
    'player.mountingGame': '正在挂载游戏文件（{count} 个）…',
    'player.syncingSaves': '正在从本地恢复存档…',
    'player.starting': '正在启动《{title}》…',
    'player.canvasHint': '点击画面聚焦输入 · 键盘 / 鼠标 / 手柄均可用',

    'panel.title': '游戏控制面板',
    'panel.tabAudio': '混音器',
    'panel.tabQuickSave': '即时存档',
    'panel.tabDisplay': '画面与字体',
    'panel.tabModifier': '修改器',
    'panel.tabShortcuts': '快捷键',

    'mixer.master': '主音量',
    'mixer.bgm': '背景音乐 BGM',
    'mixer.se': '音效 SE',
    'mixer.voice': '语音 Voice',
    'mixer.mute': '静音',
    'mixer.unmute': '取消静音',
    'mixer.reset': '重置默认音量',
    'mixer.hint': '设置自动保存在本地，重启游戏后依然生效。',

    'qs.subtitle': '随时保存或读取游戏当前完整进度（共 10 个槽位，自动同步到本地）',
    'qs.unsupported': '当前引擎不支持即时存档（仅 System 4 支持）。',
    'qs.slot': '槽位 {slot}',
    'qs.empty': '空槽位',
    'qs.save': '保存',
    'qs.load': '读取',
    'qs.delete': '删除',
    'qs.deleteConfirm': '确认删除',
    'qs.incompatible': '版本不匹配',
    'qs.saving': '正在保存槽位 {slot}…',
    'qs.loading': '正在读取槽位 {slot}…',
    'qs.saved': '已保存到即时存档槽位 {slot}',
    'qs.loaded': '已读取即时存档槽位 {slot}',
    'qs.deleted': '已删除即时存档槽位 {slot}',
    'qs.failed': '即时存档失败：{reason}',

    'display.scaleMode': '画面缩放模式',
    'display.scaleFit': '自适应铺满',
    'display.scaleInteger': '整数倍清晰',
    'display.scaleNative': '原始 1:1',
    'display.pixelArt': '像素锐化显示（Nearest CSS）',
    'display.upscaler': 'WebGL2 画面超分（System 4）',
    'display.upscalerStrength': '超分强度',
    'display.upscalerVibrance': '色彩鲜艳度',
    'display.upscalerGamma': '伽马值',
    'display.fontScale': '游戏字体缩放',
    'display.scrollbarScale': '滚动条缩放',
    'display.reset': '恢复默认画面设置',

    'mod.unsupported': '当前运行的游戏暂无内置实时修改器。',
    'mod.gameLabel': '当前识别游戏：{game}',
    'mod.locksTitle': '常驻锁定开关',
    'mod.actionsTitle': '快捷操作',
    'mod.confirmAction': '再次点击确认',
    'mod.queued': '已加入执行队列，返回游戏后立即生效。',
    'mod.skipMovie': '跳过当前过场视频',
    'mod.restart': '重启当前游戏',
    'mod.restartConfirm': '确认重启游戏？',
    'mod.restarted': '正在重新启动游戏…',
    'mod.close': '快速关闭游戏',
    'mod.closeConfirm': '确认关闭游戏？',
    'mod.movieSkipped': '已请求跳过过场视频',
    'mod.noMovie': '当前未在播放视频',

    'shortcuts.title': '快捷按键一览（不与游戏按键冲突）',
    'shortcuts.speed': 'Alt + 1 / 2 / 3',
    'shortcuts.speedDesc': '切换 1× / 2× / 3× 倍速',
    'shortcuts.mute': 'Alt + M',
    'shortcuts.muteDesc': '一键静音 / 恢复声音',
    'shortcuts.screenshot': 'Alt + S',
    'shortcuts.screenshotDesc': '一键高清截图',
    'shortcuts.hud': 'Alt + H',
    'shortcuts.hudDesc': '隐藏 / 显示顶部工具栏',
    'shortcuts.quicksave': 'F9',
    'shortcuts.quicksaveDesc': '打开即时存档面板（System 4）',
    'shortcuts.fullscreen': 'F11',
    'shortcuts.fullscreenDesc': '切换全屏模式',

    'gameSettings.title': '游戏启动设置',
    'gameSettings.groupInfo': '游戏信息',
    'gameSettings.groupLocal': '本地设置与字体',
    'gameSettings.nameLabel': '显示名称',
    'gameSettings.encodingLabel': '文字编码覆盖',
    'gameSettings.encodingAuto': '自动检测（推荐）',
    'gameSettings.encodingSjis': 'Shift-JIS（日文原版）',
    'gameSettings.encodingGbk': 'GBK（简体汉化）',
    'gameSettings.encodingUtf8': 'UTF-8',
    'gameSettings.encodingHint': '若汉化版或老游戏出现乱码，可在此手动指定脚本文字编码（System 4 / System 3.5）。',
    'gameSettings.fontLabel': '自定义字体（.ttf / .otf）',
    'gameSettings.fontDefault': '默认内置字体（MTLc3m + Noto Sans CJK 黑体）',
    'gameSettings.fontUpload': '选择字体文件',
    'gameSettings.fontClear': '恢复默认',
    'gameSettings.save': '保存设置',
    'gameSettings.saved': '已保存《{title}》的启动设置',
    'gameSettings.fontSaved': '已应用自定义字体：{name}',
    'gameSettings.fontCleared': '已恢复默认字体',

    'vpad.confirm': '确认',
    'vpad.cancel': '取消',
    'vpad.skip': 'Ctrl 快进',
    'vpad.hideHud': '隐藏界面',

    'saves.title': '存档管理',
    'saves.subtitle': '浏览、导出与恢复保存在浏览器 IndexedDB 中的全部游戏存档',
    'saves.empty': '暂无本地存档。开始游戏并保存后，存档会显示在这里。',
    'saves.files': '{count} 个文件',
    'saves.filesOne': '1 个文件',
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
    'toast.cacheCleared': '已清理本地字体缓存，下次启动将重新获取。',
    'toast.muted': '已静音',
    'toast.unmuted': '已恢复声音',
    'toast.zipEncrypted': '暂不支持带密码加密的 ZIP 压缩包，请先在本地解压后导入文件夹或重新打包为无密码 ZIP。',
    'toast.webglContextLost': 'WebGL 渲染上下文已丢失，正在尝试恢复…',
    'toast.webglContextRestored': 'WebGL 渲染上下文已恢复',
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
    'privacy.storage': 'Local storage {used} / {quota}',
    'privacy.cacheSize': 'Font cache {size}',
    'privacy.clearCache': 'Clear Cache',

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
    'library.countOne': '1 game',
    'library.emptyTitle': 'No games imported yet',
    'library.emptyDesc': 'Drop an AliceSoft game folder or ZIP archive above to launch directly in the browser.',
    'library.noMatch': 'No games match your current filter.',

    'card.play': 'Play',
    'card.saves': 'Saves',
    'card.settings': 'Settings',
    'card.remove': 'Remove',
    'card.removeConfirm': 'Confirm',
    'card.source.handle': 'Local Folder',
    'card.source.opfs': 'OPFS',
    'card.source.session': 'Session',
    'card.files': '{count} files',
    'card.filesOne': '1 file',
    'card.saveCount': '{count} save files',
    'card.saveCountOne': '1 save file',
    'card.lastPlayed': 'Last played: {time}',
    'card.neverPlayed': 'Never played',
    'card.customFont': 'Custom Font',
    'card.encodingTag': 'Encoding: {enc}',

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
    'player.mixer': 'Mixer',
    'player.quicksave': 'Quick Save',
    'player.settings': 'Controls',
    'player.touchHint': '1-finger tap = Click · 2-finger tap = Right-click',
    'player.immersiveHint': 'Immersive view active (tap HUD in top-right to restore)',
    'player.loading': 'Initializing engine…',
    'player.loadingEngine': 'Loading {engine} runtime…',
    'player.loadingAssets': 'Loading fonts & engine assets…',
    'player.loadingAssetsProgress': 'Downloading font assets {loaded} / {total} ({pct}%)…',
    'player.loadingAssetsBytes': 'Downloading font assets {loaded}…',
    'player.mountingGame': 'Mounting game files ({count})…',
    'player.syncingSaves': 'Restoring saves from IndexedDB…',
    'player.starting': 'Starting {title}…',
    'player.canvasHint': 'Click canvas to focus · Keyboard, mouse & gamepad supported',

    'panel.title': 'Game Control Panel',
    'panel.tabAudio': 'Mixer',
    'panel.tabQuickSave': 'Quick Save',
    'panel.tabDisplay': 'Display & Font',
    'panel.tabModifier': 'Modifier',
    'panel.tabShortcuts': 'Shortcuts',

    'mixer.master': 'Master Volume',
    'mixer.bgm': 'BGM Music',
    'mixer.se': 'Sound Effects',
    'mixer.voice': 'Character Voice',
    'mixer.mute': 'Mute',
    'mixer.unmute': 'Unmute',
    'mixer.reset': 'Reset Volumes',
    'mixer.hint': 'Volume levels are saved locally and applied automatically on launch.',

    'qs.subtitle': 'Save or restore exact VM state anytime (10 slots, synced locally to IndexedDB)',
    'qs.unsupported': 'Quick Save is available for System 4 games.',
    'qs.slot': 'Slot {slot}',
    'qs.empty': 'Empty slot',
    'qs.save': 'Save',
    'qs.load': 'Load',
    'qs.delete': 'Delete',
    'qs.deleteConfirm': 'Confirm',
    'qs.incompatible': 'Incompatible',
    'qs.saving': 'Saving slot {slot}…',
    'qs.loading': 'Loading slot {slot}…',
    'qs.saved': 'Saved Quick Save slot {slot}',
    'qs.loaded': 'Loaded Quick Save slot {slot}',
    'qs.deleted': 'Deleted Quick Save slot {slot}',
    'qs.failed': 'Quick Save failed: {reason}',

    'display.scaleMode': 'Canvas Scaling Mode',
    'display.scaleFit': 'Fit Viewport',
    'display.scaleInteger': 'Integer Scale',
    'display.scaleNative': '1:1 Native',
    'display.pixelArt': 'Crisp Pixel Art (Nearest CSS)',
    'display.upscaler': 'WebGL2 Upscaler (System 4)',
    'display.upscalerStrength': 'Upscaler Strength',
    'display.upscalerVibrance': 'Vibrance',
    'display.upscalerGamma': 'Gamma',
    'display.fontScale': 'In-Game Font Scale',
    'display.scrollbarScale': 'Scrollbar Scale',
    'display.reset': 'Reset Display Settings',

    'mod.unsupported': 'No built-in live modifier profile for the currently running game.',
    'mod.gameLabel': 'Detected game: {game}',
    'mod.locksTitle': 'Live Locks',
    'mod.actionsTitle': 'Quick Actions',
    'mod.confirmAction': 'Click again to confirm',
    'mod.queued': 'Action queued — resume game to apply.',
    'mod.skipMovie': 'Skip Active Movie',
    'mod.restart': 'Restart Game',
    'mod.restartConfirm': 'Confirm Restart?',
    'mod.restarted': 'Restarting game…',
    'mod.close': 'Quick Close Game',
    'mod.closeConfirm': 'Confirm Close?',
    'mod.movieSkipped': 'Movie skip requested',
    'mod.noMovie': 'No movie is currently playing',

    'shortcuts.title': 'Keyboard Shortcuts (Safe, non-colliding with game keys)',
    'shortcuts.speed': 'Alt + 1 / 2 / 3',
    'shortcuts.speedDesc': 'Switch 1× / 2× / 3× speed',
    'shortcuts.mute': 'Alt + M',
    'shortcuts.muteDesc': 'Toggle master mute',
    'shortcuts.screenshot': 'Alt + S',
    'shortcuts.screenshotDesc': 'Capture clean PNG screenshot',
    'shortcuts.hud': 'Alt + H',
    'shortcuts.hudDesc': 'Toggle player HUD bar',
    'shortcuts.quicksave': 'F9',
    'shortcuts.quicksaveDesc': 'Open Quick Save panel (System 4)',
    'shortcuts.fullscreen': 'F11',
    'shortcuts.fullscreenDesc': 'Toggle fullscreen mode',

    'gameSettings.title': 'Game Launch Settings',
    'gameSettings.groupInfo': 'Game Info',
    'gameSettings.groupLocal': 'Local Settings & Fonts',
    'gameSettings.nameLabel': 'Display Title',
    'gameSettings.encodingLabel': 'Text Encoding Override',
    'gameSettings.encodingAuto': 'Auto Detect (Recommended)',
    'gameSettings.encodingSjis': 'Shift-JIS (Japanese)',
    'gameSettings.encodingGbk': 'GBK (Simplified Chinese)',
    'gameSettings.encodingUtf8': 'UTF-8',
    'gameSettings.encodingHint': 'Manually pick script encoding if fan patches show garbled text (System 4 / System 3.5).',
    'gameSettings.fontLabel': 'Custom Font (.ttf / .otf)',
    'gameSettings.fontDefault': 'Built-in fonts (MTLc3m + Noto Sans CJK)',
    'gameSettings.fontUpload': 'Upload Font',
    'gameSettings.fontClear': 'Reset Default',
    'gameSettings.save': 'Save Settings',
    'gameSettings.saved': 'Saved settings for {title}',
    'gameSettings.fontSaved': 'Custom font saved: {name}',
    'gameSettings.fontCleared': 'Reverted to default fonts',

    'vpad.confirm': 'OK',
    'vpad.cancel': 'Cancel',
    'vpad.skip': 'Ctrl Skip',
    'vpad.hideHud': 'Hide HUD',

    'saves.title': 'Save Manager',
    'saves.subtitle': 'Inspect, export, restore, and clean game saves stored locally in IndexedDB',
    'saves.empty': 'No saves found yet. Save your progress in a game to see it here.',
    'saves.files': '{count} files',
    'saves.filesOne': '1 file',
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
    'toast.cacheCleared': 'Cleared local font cache.',
    'toast.muted': 'Audio muted',
    'toast.unmuted': 'Audio unmuted',
    'toast.zipEncrypted': 'Password-protected (encrypted) ZIP archives are not supported. Please extract locally and import the folder or an unencrypted ZIP.',
    'toast.webglContextLost': 'WebGL graphics context lost — attempting to restore…',
    'toast.webglContextRestored': 'WebGL graphics context restored',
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
    'privacy.storage': '使用容量 {used} / {quota}',
    'privacy.cacheSize': 'フォントキャッシュ {size}',
    'privacy.clearCache': 'キャッシュ削除',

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
    'library.countOne': '1 本',
    'library.emptyTitle': 'ゲームがまだ登録されていません',
    'library.emptyDesc': 'AliceSoft ゲームのフォルダまたは ZIP を上にドロップするとすぐにプレイできます。',
    'library.noMatch': '条件に一致するゲームが見つかりません。',

    'card.play': 'プレイ',
    'card.saves': 'セーブ',
    'card.settings': '設定',
    'card.remove': '削除',
    'card.removeConfirm': '削除を確認',
    'card.source.handle': 'ローカルフォルダ',
    'card.source.opfs': 'OPFS',
    'card.source.session': 'セッションのみ',
    'card.files': '{count} ファイル',
    'card.filesOne': '1 ファイル',
    'card.saveCount': 'セーブ {count} 件',
    'card.saveCountOne': 'セーブ 1 件',
    'card.lastPlayed': '最終プレイ：{time}',
    'card.neverPlayed': '未プレイ',
    'card.customFont': 'カスタムフォント',
    'card.encodingTag': '文字コード：{enc}',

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
    'player.mixer': 'ミキサー',
    'player.quicksave': 'クイックセーブ',
    'player.settings': 'コントロール',
    'player.touchHint': '1本指タップ＝クリック · 2本指タップ＝右クリック',
    'player.immersiveHint': '没入モード切替（右上の HUD からツールバーを再表示）',
    'player.loading': 'エンジンを初期化しています…',
    'player.loadingEngine': '{engine} ランタイムを読込中…',
    'player.loadingAssets': 'フォント・アセットを読込中…',
    'player.loadingAssetsProgress': 'フォントをダウンロード中 {loaded} / {total}（{pct}%）…',
    'player.loadingAssetsBytes': 'フォントをダウンロード中 {loaded}…',
    'player.mountingGame': 'ゲームファイルをマウント中（{count} 件）…',
    'player.syncingSaves': 'IndexedDB からセーブを復元中…',
    'player.starting': '『{title}』を起動中…',
    'player.canvasHint': '画面をクリックして操作 · キーボード・マウス・ゲームパッド対応',

    'panel.title': 'ゲームコントロールパネル',
    'panel.tabAudio': 'ミキサー',
    'panel.tabQuickSave': 'クイックセーブ',
    'panel.tabDisplay': '画面・フォント',
    'panel.tabModifier': '改造ツール',
    'panel.tabShortcuts': 'ショートカット',

    'mixer.master': 'マスター音量',
    'mixer.bgm': 'BGM',
    'mixer.se': '効果音 SE',
    'mixer.voice': '音声 Voice',
    'mixer.mute': 'ミュート',
    'mixer.unmute': 'ミュート解除',
    'mixer.reset': '音量をリセット',
    'mixer.hint': '音量設定はブラウザに自動保存され、次回起動時も適用されます。',

    'qs.subtitle': '現在のゲーム状態をいつでも保存・復元（10スロット・ローカル自動同期）',
    'qs.unsupported': 'クイックセーブは System 4 ゲームのみ対応しています。',
    'qs.slot': 'スロット {slot}',
    'qs.empty': '空きスロット',
    'qs.save': '保存',
    'qs.load': '読込',
    'qs.delete': '削除',
    'qs.deleteConfirm': '削除確認',
    'qs.incompatible': '非互換',
    'qs.saving': 'スロット {slot} に保存中…',
    'qs.loading': 'スロット {slot} を読込中…',
    'qs.saved': 'スロット {slot} に保存しました',
    'qs.loaded': 'スロット {slot} を読み込みました',
    'qs.deleted': 'スロット {slot} を削除しました',
    'qs.failed': 'クイックセーブ失敗：{reason}',

    'display.scaleMode': '画面スケーリング',
    'display.scaleFit': '画面に合わせる',
    'display.scaleInteger': '整数倍スケール',
    'display.scaleNative': '等倍 1:1',
    'display.pixelArt': 'ドット鮮明表示（Nearest CSS）',
    'display.upscaler': 'WebGL2 超解像（System 4）',
    'display.upscalerStrength': '超解像強度',
    'display.upscalerVibrance': '鮮やかさ',
    'display.upscalerGamma': 'ガンマ',
    'display.fontScale': 'ゲーム内フォント倍率',
    'display.scrollbarScale': 'スクロールバー倍率',
    'display.reset': '表示設定をリセット',

    'mod.unsupported': '現在実行中のゲームには対応するリアルタイム改造プロファイルがありません。',
    'mod.gameLabel': '認識ゲーム：{game}',
    'mod.locksTitle': '常時固定スイッチ',
    'mod.actionsTitle': 'クイックアクション',
    'mod.confirmAction': 'もう一度押して実行',
    'mod.queued': '予約しました。ゲームに戻ると適用されます。',
    'mod.skipMovie': '再生中のムービーをスキップ',
    'mod.restart': 'ゲームを再起動',
    'mod.restartConfirm': '本当に再起動？',
    'mod.restarted': 'ゲームを再起動しています…',
    'mod.close': 'ゲームを終了',
    'mod.closeConfirm': '本当に終了？',
    'mod.movieSkipped': 'ムービースキップを要求しました',
    'mod.noMovie': '現在ムービーは再生されていません',

    'shortcuts.title': 'キーボードショートカット（ゲーム操作と競合しません）',
    'shortcuts.speed': 'Alt + 1 / 2 / 3',
    'shortcuts.speedDesc': '1× / 2× / 3× 速度切替',
    'shortcuts.mute': 'Alt + M',
    'shortcuts.muteDesc': 'ミュート切替',
    'shortcuts.screenshot': 'Alt + S',
    'shortcuts.screenshotDesc': 'スクリーンショット保存',
    'shortcuts.hud': 'Alt + H',
    'shortcuts.hudDesc': 'ツールバー表示切替',
    'shortcuts.quicksave': 'F9',
    'shortcuts.quicksaveDesc': 'クイックセーブを開く（System 4）',
    'shortcuts.fullscreen': 'F11',
    'shortcuts.fullscreenDesc': '全画面切替',

    'gameSettings.title': 'ゲーム起動設定',
    'gameSettings.groupInfo': 'ゲーム情報',
    'gameSettings.groupLocal': 'ローカル設定とフォント',
    'gameSettings.nameLabel': '表示タイトル',
    'gameSettings.encodingLabel': '文字コード上書き',
    'gameSettings.encodingAuto': '自動判別（推奨）',
    'gameSettings.encodingSjis': 'Shift-JIS（日本語）',
    'gameSettings.encodingGbk': 'GBK（簡体字中国語）',
    'gameSettings.encodingUtf8': 'UTF-8',
    'gameSettings.encodingHint': '文字化けする場合はここでスクリプト文字コードを指定できます（System 4 / 3.5）。',
    'gameSettings.fontLabel': 'カスタムフォント（.ttf / .otf）',
    'gameSettings.fontDefault': '内蔵フォント（MTLc3m + Noto Sans CJK）',
    'gameSettings.fontUpload': 'フォントを選択',
    'gameSettings.fontClear': 'デフォルトに戻す',
    'gameSettings.save': '設定を保存',
    'gameSettings.saved': '『{title}』の設定を保存しました',
    'gameSettings.fontSaved': 'カスタムフォントを保存：{name}',
    'gameSettings.fontCleared': 'デフォルトフォントに戻しました',

    'vpad.confirm': '決定',
    'vpad.cancel': 'キャンセル',
    'vpad.skip': 'Ctrl スキップ',
    'vpad.hideHud': 'HUD 非表示',

    'saves.title': 'セーブデータ管理',
    'saves.subtitle': 'ブラウザの IndexedDB に保存されたセーブデータの確認・ZIP 出力・復元',
    'saves.empty': 'セーブデータはまだありません。ゲーム内でセーブするとここに表示されます。',
    'saves.files': '{count} ファイル',
    'saves.filesOne': '1 ファイル',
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
    'toast.cacheCleared': 'ローカルフォントキャッシュを削除しました。',
    'toast.muted': 'ミュートしました',
    'toast.unmuted': 'ミュートを解除しました',
    'toast.zipEncrypted': 'パスワード保護（暗号化）された ZIP には対応していません。先にローカルで展開してからフォルダまたは無暗号 ZIP を読み込んでください。',
    'toast.webglContextLost': 'WebGL 描画コンテキストが失われました。復旧を試みています…',
    'toast.webglContextRestored': 'WebGL 描画コンテキストが復旧しました',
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
  const singularKey =
    vars && Number(vars.count) === 1 && Object.prototype.hasOwnProperty.call(dict, `${key}One`)
      ? `${key}One`
      : key;
  let template = dict[singularKey] ?? dict[key] ?? MESSAGES.en[singularKey] ?? MESSAGES.en[key] ?? MESSAGES.zh[key] ?? key;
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
