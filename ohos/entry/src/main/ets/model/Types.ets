import { LaunchConfig } from 'libalicehub_ohos.so';

export type GameEngine = 'xsystem4' | 'xsystem35' | 'system3';
export type TextEncoding = 'auto' | 'sjis' | 'gbk' | 'utf8';
export type UpscalerMode =
  'default' | 'anime4k' | 'fsr' | 'cas' | 'sharp_bilinear' | 'lanczos' | 'catmull_rom' | 'xbrz' | 'nearest';
export type AppLanguage = 'system' | 'zh' | 'en' | 'ja';
export type ThemeMode = 'auto' | 'light' | 'dark';
export type ColorPaletteKey = 'indigo' | 'sakura' | 'ocean' | 'forest' | 'amber' | 'violet' | 'custom';
export type CatalogFilter = 'all' | 'favorite' | 'installed' | 'xsystem4' | 'xsystem35' | 'system3';
export type CatalogSort = 'default' | 'name' | 'rating' | 'releaseDate';

export const DEFAULT_CUSTOM_PALETTE_COLOR: string = '#D84374';
export const APP_VERSION_NAME: string = '1.0.0';
export const APP_BUILD_COMMIT: string = 'harmonyos';
export const ALICEHUB_CDN_ORIGIN: string = 'https://alicehub.000.moe';
export const ALICEHUB_REPO_URL: string = 'https://github.com/TomorrowX6/AliceHub';
export const ALICEHUB_RELEASES_API: string = 'https://api.github.com/repos/TomorrowX6/AliceHub/releases/latest';

export const ONLINE_INSTALL_DISCLAIMER: string =
  '开启并使用「在线安装」功能前，请您完整阅读并确认以下全部条款。点击「已阅读并同意」即视为您已充分理解并自愿受本条款约束。\n\n' +
  '第一条 · 应用性质与非商业声明\n' +
  '1. AliceHub 为免费开源的跨平台运行环境与本地文件管理工具，仅用于引擎兼容性研究、个人技术学习及本地资源管理。\n' +
  '2. 本应用安装包本身不包含、不内置、不附带任何商业游戏本体、剧本、图像、音频、字体或其他受著作权保护的资产。\n' +
  '3. 本项目为非营利开源项目，开发者不提供任何付费会员、有偿资源、代下载或商业化服务。任何以本应用名义进行的收费、倒卖或引流行为均与开发者无关。\n\n' +
  '第二条 · 远程资源与知识产权归属\n' +
  '1. 「在线安装」默认处于关闭状态，仅在用户主动阅读同意本条款并手动触发下载后，按用户指令连接远程索引与文件节点获取数据。\n' +
  '2. 通过该通道获取的数据包、汉化补丁、MOD、扩展补丁及相关元信息均整理或来源于互联网公开渠道及第三方社区，开发者不制作、不主张、不享有上述内容的任何权利。\n' +
  '3. 相关游戏作品及其美术、音乐、文本、商标与程序之全部知识产权均归原著作权人、发行商及对应制作团队所有。AliceHub 及其开发者与原权利人无任何隶属、授权、背书或合作关系。\n\n' +
  '第三条 · 合法授权与禁止行为\n' +
  '1. 用户声明并保证，仅在已通过合法渠道取得对应作品正版授权的前提下，将本功能用于个人跨平台运行验证、兼容性测试与个人备份恢复。\n' +
  '2. 若您尚未取得对应作品的合法授权，请通过官方渠道购买正版，不得下载、使用或留存相关文件；如不慎下载，应立即停止使用并彻底删除本地全部相关数据。\n' +
  '3. 严禁将本应用及通过本功能获取的任何文件用于商业用途、有偿代装、打包售卖、付费群分发、广告引流、二次打包再分发、公开传播下载链接，或用于公开直播、公开录屏及其他侵犯权利人权益的行为。\n\n' +
  '第四条 · 年龄分级与地区法律合规\n' +
  '1. 部分游戏作品及相关扩展内容可能包含仅面向成年人的题材或画面。\n' +
  '2. 用户确认自身已年满所在国家或司法辖区规定的法定成年年龄（不低于 18 周岁，如当地法律规定更高年龄标准则从其规定），具备完全民事行为能力，并承诺不向未成年人展示、提供或传播相关内容。\n' +
  '3. 用户须自行确认并严格遵守所在国家或地区关于数字内容访问、下载、存储及使用的全部适用法律法规。如当地法律禁止使用相关功能或持有相关内容，请立即停止使用。\n\n' +
  '第五条 · 权利人通知与下架处理\n' +
  '如任何著作权人或合法权利人认为本应用在线索引中包含涉嫌侵犯其合法权益的条目或链接，请通过项目 GitHub 仓库或公开联系方式提供有效权属证明及具体条目信息。开发者在核实后将第一时间断开对应索引或移除相关条目，且不因此承担任何额外赔偿责任。\n\n' +
  '第六条 · 隐私、网络与风险免责\n' +
  '1. 开启本功能后，应用仅在用户主动刷新目录、检查资源或下载文件时发起必要网络请求，不收集用户个人身份信息，不上传用户本地游戏文件或个人存档。\n' +
  '2. 在线通道、第三方补丁及 MOD 均按「现状」与「现有可用状态」提供，开发者不对网络连通性、下载速度、文件完整性、安全性、适配稳定性及持续可用性作任何明示或暗示担保。\n' +
  '3. 开发者有权在无需事先通知的情况下，随时对在线通道进行维护、限流、调整条目、暂停或永久终止服务。\n' +
  '4. 因使用本功能或第三方补丁/MOD 导致的设备异常、存储占用、流量费用、存档损坏或数据丢失，以及因用户违反法律法规或本条款引发的一切纠纷、索赔与法律责任，均由用户本人独立承担，与 AliceHub 及其开发者无关。\n\n' +
  '第七条 · 条款生效、变更与可分割性\n' +
  '1. 点击「已阅读并同意」即表示您已完整阅读、充分理解并无条件接受本条款全部内容；如不同意任何一条，请点击「取消」保持关闭状态。\n' +
  '2. 您可随时在应用设置中关闭「在线安装」功能，关闭后已下载到本地的文件需由您自行管理或删除。\n' +
  '3. 开发者有权根据法律法规变化或项目需要随时修订本条款，修订后继续使用本功能即视为接受更新后的条款。\n' +
  '4. 如本条款中任何部分在特定司法辖区被认定为无效或不可执行，该部分应在法律允许范围内作最小限度调整或视为可分割，不影响其余条款的效力与执行。';

export interface CatalogGame {
  id: string;
  defaultDirName: string;
  expectedAinName: string;
  engine: GameEngine;
  iconFile: string;
  titles: Record<string, string>;
  accentColor: string;
  borderColor: string;
  frameColor: string;
  supportsOnlineBaseInstall: boolean;
  onlineBaseCdnUrl: string;
  supportsOnlineMod: boolean;
  supportsLocalMod: boolean;
  isRance10: boolean;
  isCnPatch: boolean;
  overlayCdnBaseUrl: string;
  overlayCatalogRelPath: string;
  supportsUncensoredPatch: boolean;
  hasChinese: boolean;
  releaseDate: string;
  rating: number | null;
  aliases: string[];
}

export interface InstalledGameInfo {
  id: string;
  catalogId: string;
  dirName: string;
  dirPath: string;
  saveDir: string;
  engine: GameEngine;
  displayName: string;
  sizeBytes: number;
  hasMod: boolean;
  modVersion: string;
  hasUncensored: boolean;
}

export interface GameListItem {
  key: string;
  catalogId: string;
  title: string;
  engine: GameEngine;
  iconFile: string;
  accentColor: string;
  borderColor: string;
  hasChinese: boolean;
  releaseDate: string;
  rating: number | null;
  isInstalled: boolean;
  isFavorite: boolean;
  lastPlayedMs: number;
  catalog: CatalogGame | null;
  installed: InstalledGameInfo | null;
  sectionHeader?: string;
  sectionCount?: number;
  sectionIconStar?: boolean;
}

export interface AudioMixerConfig {
  master: number;
  bgm: number;
  se: number;
  voice: number;
  muteMask: number;
}

export interface UpscalerConfig {
  mode: UpscalerMode;
  strength: number;
  vibrance: number;
  gamma: number;
}

export interface GamepadButtonPos {
  x: number;
  y: number;
}

export interface GamepadLayoutConfig {
  dpad: GamepadButtonPos;
  btnA: GamepadButtonPos;
  btnB: GamepadButtonPos;
  btnMenu: GamepadButtonPos;
  btnCtrl: GamepadButtonPos;
  abxySwap: boolean;
  hasCustomLayout?: boolean;
}

export interface FontAdjustmentEntry {
  fontSizePercent: number;
  letterSpacingPercent: number;
  lineSpacingPercent: number;
  overflowGuard: boolean;
}

export interface PerGameSettings {
  favorite: boolean;
  lastPlayedMs: number;
  encoding: TextEncoding;
  upscaler: UpscalerConfig;
  fontPath: string;
  fontName: string;
  fontScale: number;
  letterSpacingPercent: number;
  lineSpacingPercent: number;
  overflowGuard: boolean;
  fontAdjustments: Record<string, FontAdjustmentEntry>;
  scrollbarScale: number;
  audioMixer: AudioMixerConfig;
  gamepadOverlayEnabled: boolean;
  floatingOverlayEnabled: boolean;
  virtualGamepadOpacity: number;
  virtualGamepadScale: number;
  virtualGamepadAbxySwap: boolean;
  aiTranslateEnabled: boolean;
  modifierOverlayEnabled: boolean;
  gameSpeedPercent: number;
}

export type StorageLocationStatus = 'public' | 'pending' | 'private';

export type SyncProtocol = 'webdav' | 'smb' | 'sftp' | 'ftp' | 'nfs';

export interface GlobalSettings {
  language: AppLanguage;
  themeMode: ThemeMode;
  colorPalette: ColorPaletteKey;
  customPaletteColor: string;
  defaultSort: CatalogSort;
  defaultHomeFilter: CatalogFilter;
  keepScreenOn: boolean;
  privacySecureScreen: boolean;
  privacyAppLockEnabled: boolean;
  privacyPatternSalt: string;
  privacyPatternHash: string;
  onlineDisclaimerAgreed: boolean;
  onlineInstallEnabled: boolean;
  autoCheckUpdates: boolean;
  aiProviderPreset: string;
  aiApiUrl: string;
  aiApiKey: string;
  aiModel: string;
  aiPrompt: string;
  /** Empty = follow the app's current language setting. */
  aiTargetLanguage: string;
  aiPrefetch: boolean;
  downloadConcurrency: number;
  /** Custom floating orb menu entry ID order; empty means default order. */
  floatingMenuOrder: string[];
  /** Prefer public Download/<bundleName>/ storage over private app sandbox. */
  prefersPublicStorage: boolean;
  /** Last URI returned by DocumentPickerMode.DOWNLOAD (Download/<bundleName>/). */
  publicStorageDirUri: string;
  /** Resolved local path corresponding to publicStorageDirUri. */
  publicStorageDirPath: string;
  /** Public root path whose legacy sandbox saves have already been checked/migrated. */
  savesMigratedToPublicRoot: string;
  /** WebDAV cloud save sync settings (shared remote layout with Android). */
  webDavEnabled: boolean;
  webDavAutoSync: boolean;
  webDavUrl: string;
  webDavUsername: string;
  webDavPassword: string;
  webDavRemotePath: string;
  syncProtocol: SyncProtocol;
  syncSmbDomain: string;
  syncSshPrivateKey: string;
  syncTlsInsecure: boolean;
}

export interface GameDetailParams {
  gameId: string;
  dirName?: string;
}

export interface GamePageParams {
  gameId: string;
  gameDir: string;
  gameTitle?: string;
  engine?: GameEngine;
  saveDir?: string;
  accentColor?: string;
}

export interface FontFileEntry {
  name: string;
  path: string;
  sizeBytes: number;
}

export interface OnlineManifestEntry {
  path: string;
  key: string;
  size: number;
  sha256: string;
  extract: boolean;
}

export interface OnlineGameManifest {
  gameName: string;
  baseName: string;
  files: OnlineManifestEntry[];
  totalBytes: number;
}

export interface ModReleaseEntry {
  fileId: number;
  version: string;
  fileName: string;
  summary: string;
  changelog: string;
  uploadedAt: string;
  downloadUrl: string;
  isPatch: boolean;
  baseFileId: number;
  baseVersion: string;
  expectedSize: number;
  expectedSha256: string;
  group: string;
}

export interface InstalledModInfo {
  version: string;
  baseVersion: string;
  fileId: number;
  baseFileId: number;
  fileName: string;
  uploadedAt: string;
  source: string;
  installedAtMs: number;
  kind: string;
  group: string;
}

export interface UncensoredPatchManifest {
  version: string;
  gameId: string;
  title: string;
  summary: string;
  fileName: string;
  key: string;
  size: number;
  sha256: string;
  cgCount: number;
  updatedAt: string;
  downloadUrl: string;
}

export interface InstalledUncensoredInfo {
  version: string;
  fileName: string;
  cgCount: number;
  installedAtMs: number;
}

export interface AllCgSavePack {
  gameId: string;
  engine: string;
  key: string;
  size: number;
  sha256: string;
  fileCount: number;
  files: string[];
  source: string;
}

export interface AllCgSaveManifest {
  version: number;
  updatedAt: string;
  count: number;
  totalBytes: number;
  packs: AllCgSavePack[];
}

export interface SaveFileEntry {
  name: string;
  relativePath: string;
  fullPath: string;
  sizeBytes: number;
  modifiedMs: number;
}

export interface OfficialStoreLink {
  store: string;
  lang: string;
  url: string;
}

export interface OfficialStoreCatalogData {
  version: number;
  fallback: OfficialStoreLink[];
  aliases: Record<string, string>;
  games: Record<string, OfficialStoreLink[]>;
}

export interface UpdateReleaseInfo {
  tag: string;
  title: string;
  notes: string;
  releaseUrl: string;
  publishedAt: string;
}

export interface UpdateCheckResult {
  status: 'update_available' | 'up_to_date' | 'failed';
  release: UpdateReleaseInfo | null;
  errorMessage: string;
}

export interface TransferProgress {
  message: string;
  completedBytes: number;
  totalBytes: number;
  percent: number;
}

export type TransferProgressCallback = (progress: TransferProgress) => void;

export interface EngineLaunchBundle {
  launchConfig: LaunchConfig;
  saveDir: string;
  engine: GameEngine;
}

export class CancelToken {
  private cancelled: boolean = false;
  private abortCallbacks: Array<() => void> = [];

  public isCancelled(): boolean {
    return this.cancelled;
  }

  public cancel(): void {
    if (this.cancelled) {
      return;
    }
    this.cancelled = true;
    const list: Array<() => void> = this.abortCallbacks.slice();
    this.abortCallbacks = [];
    for (let i = 0; i < list.length; i++) {
      try {
        list[i]();
      } catch (_err) {
        // Ignore cleanup callback failures during cancellation
      }
    }
  }

  public onCancel(cb: () => void): void {
    if (this.cancelled) {
      try {
        cb();
      } catch (_err) {
        // Ignore
      }
      return;
    }
    this.abortCallbacks.push(cb);
  }

  public removeOnCancel(cb: () => void): void {
    const next: Array<() => void> = [];
    for (let i = 0; i < this.abortCallbacks.length; i++) {
      if (this.abortCallbacks[i] !== cb) {
        next.push(this.abortCallbacks[i]);
      }
    }
    this.abortCallbacks = next;
  }

  public throwIfCancelled(): void {
    if (this.cancelled) {
      throw new Error('操作已取消');
    }
  }
}

export function createDefaultAudioMixer(): AudioMixerConfig {
  return {
    master: 100,
    bgm: 100,
    se: 100,
    voice: 100,
    muteMask: 0
  };
}

export function createDefaultUpscaler(): UpscalerConfig {
  return {
    mode: 'default',
    strength: 80,
    vibrance: 0,
    gamma: 100
  };
}

export function createDefaultGamepadLayoutConfig(): GamepadLayoutConfig {
  return {
    dpad: { x: 0.16, y: 0.66 },
    btnA: { x: 0.88, y: 0.72 },
    btnB: { x: 0.76, y: 0.76 },
    btnMenu: { x: 0.64, y: 0.78 },
    btnCtrl: { x: 0.82, y: 0.44 },
    abxySwap: false,
    hasCustomLayout: false
  };
}

export function createDefaultFontAdjustment(): FontAdjustmentEntry {
  return {
    fontSizePercent: 100,
    letterSpacingPercent: 100,
    lineSpacingPercent: 100,
    overflowGuard: true
  };
}

export function createDefaultPerGameSettings(): PerGameSettings {
  return {
    favorite: false,
    lastPlayedMs: 0,
    encoding: 'auto',
    upscaler: createDefaultUpscaler(),
    fontPath: '',
    fontName: '',
    fontScale: 100,
    letterSpacingPercent: 100,
    lineSpacingPercent: 100,
    overflowGuard: true,
    fontAdjustments: {},
    scrollbarScale: 100,
    audioMixer: createDefaultAudioMixer(),
    gamepadOverlayEnabled: true,
    floatingOverlayEnabled: true,
    virtualGamepadOpacity: 72,
    virtualGamepadScale: 100,
    virtualGamepadAbxySwap: false,
    aiTranslateEnabled: false,
    modifierOverlayEnabled: true,
    gameSpeedPercent: 100
  };
}

export function clonePerGameSettings(src: PerGameSettings): PerGameSettings {
  const adjCopy: Record<string, FontAdjustmentEntry> = {};
  if (src.fontAdjustments !== undefined) {
    const keys: string[] = Object.keys(src.fontAdjustments);
    for (let i = 0; i < keys.length; i++) {
      const k: string = keys[i];
      const v: FontAdjustmentEntry = src.fontAdjustments[k];
      adjCopy[k] = {
        fontSizePercent: v.fontSizePercent,
        letterSpacingPercent: v.letterSpacingPercent,
        lineSpacingPercent: v.lineSpacingPercent,
        overflowGuard: v.overflowGuard
      };
    }
  }
  return {
    favorite: src.favorite,
    lastPlayedMs: src.lastPlayedMs,
    encoding: src.encoding,
    upscaler: {
      mode: src.upscaler.mode,
      strength: src.upscaler.strength,
      vibrance: src.upscaler.vibrance,
      gamma: src.upscaler.gamma
    },
    fontPath: src.fontPath,
    fontName: src.fontName,
    fontScale: src.fontScale,
    letterSpacingPercent: src.letterSpacingPercent !== undefined ? src.letterSpacingPercent : 100,
    lineSpacingPercent: src.lineSpacingPercent !== undefined ? src.lineSpacingPercent : 100,
    overflowGuard: src.overflowGuard !== undefined ? src.overflowGuard : true,
    fontAdjustments: adjCopy,
    scrollbarScale: src.scrollbarScale,
    audioMixer: {
      master: src.audioMixer.master,
      bgm: src.audioMixer.bgm,
      se: src.audioMixer.se,
      voice: src.audioMixer.voice,
      muteMask: src.audioMixer.muteMask
    },
    gamepadOverlayEnabled: src.gamepadOverlayEnabled,
    floatingOverlayEnabled: src.floatingOverlayEnabled,
    virtualGamepadOpacity: src.virtualGamepadOpacity,
    virtualGamepadScale: src.virtualGamepadScale,
    virtualGamepadAbxySwap: src.virtualGamepadAbxySwap,
    aiTranslateEnabled: src.aiTranslateEnabled,
    modifierOverlayEnabled: src.modifierOverlayEnabled,
    gameSpeedPercent: src.gameSpeedPercent
  };
}

export function createDefaultGlobalSettings(): GlobalSettings {
  return {
    language: 'system',
    themeMode: 'auto',
    colorPalette: 'indigo',
    customPaletteColor: DEFAULT_CUSTOM_PALETTE_COLOR,
    defaultSort: 'default',
    defaultHomeFilter: 'all',
    keepScreenOn: true,
    privacySecureScreen: false,
    privacyAppLockEnabled: false,
    privacyPatternSalt: '',
    privacyPatternHash: '',
    onlineDisclaimerAgreed: false,
    onlineInstallEnabled: false,
    autoCheckUpdates: true,
    aiProviderPreset: 'deepseek',
    aiApiUrl: 'https://api.deepseek.com/v1',
    aiApiKey: '',
    aiModel: 'deepseek-chat',
    aiPrompt: '',
    aiTargetLanguage: '',
    aiPrefetch: true,
    downloadConcurrency: 8,
    floatingMenuOrder: [],
    prefersPublicStorage: true,
    publicStorageDirUri: '',
    publicStorageDirPath: '',
    savesMigratedToPublicRoot: '',
    webDavEnabled: false,
    webDavAutoSync: true,
    webDavUrl: '',
    webDavUsername: '',
    webDavPassword: '',
    webDavRemotePath: '/AliceHub/Saves',
    syncProtocol: 'webdav',
    syncSmbDomain: '',
    syncSshPrivateKey: '',
    syncTlsInsecure: false
  };
}

export function cloneGlobalSettings(src: GlobalSettings): GlobalSettings {
  return {
    language: src.language,
    themeMode: src.themeMode,
    colorPalette: src.colorPalette,
    customPaletteColor: src.customPaletteColor,
    defaultSort: src.defaultSort,
    defaultHomeFilter: src.defaultHomeFilter,
    keepScreenOn: src.keepScreenOn,
    privacySecureScreen: src.privacySecureScreen === true,
    privacyAppLockEnabled: src.privacyAppLockEnabled === true,
    privacyPatternSalt: src.privacyPatternSalt !== undefined ? src.privacyPatternSalt : '',
    privacyPatternHash: src.privacyPatternHash !== undefined ? src.privacyPatternHash : '',
    onlineDisclaimerAgreed: src.onlineDisclaimerAgreed,
    onlineInstallEnabled: src.onlineInstallEnabled,
    autoCheckUpdates: src.autoCheckUpdates,
    aiProviderPreset: src.aiProviderPreset,
    aiApiUrl: src.aiApiUrl,
    aiApiKey: src.aiApiKey,
    aiModel: src.aiModel,
    aiPrompt: src.aiPrompt,
    aiTargetLanguage: src.aiTargetLanguage !== undefined ? src.aiTargetLanguage : '',
    aiPrefetch: src.aiPrefetch,
    downloadConcurrency: src.downloadConcurrency,
    floatingMenuOrder: src.floatingMenuOrder !== undefined ? src.floatingMenuOrder.slice() : [],
    prefersPublicStorage: src.prefersPublicStorage !== undefined ? src.prefersPublicStorage : true,
    publicStorageDirUri: src.publicStorageDirUri !== undefined ? src.publicStorageDirUri : '',
    publicStorageDirPath: src.publicStorageDirPath !== undefined ? src.publicStorageDirPath : '',
    savesMigratedToPublicRoot: src.savesMigratedToPublicRoot !== undefined ? src.savesMigratedToPublicRoot : '',
    webDavEnabled: src.webDavEnabled === true,
    webDavAutoSync: src.webDavAutoSync !== undefined ? src.webDavAutoSync === true : true,
    webDavUrl: src.webDavUrl !== undefined ? src.webDavUrl : '',
    webDavUsername: src.webDavUsername !== undefined ? src.webDavUsername : '',
    webDavPassword: src.webDavPassword !== undefined ? src.webDavPassword : '',
    webDavRemotePath: src.webDavRemotePath !== undefined && src.webDavRemotePath.length > 0
      ? src.webDavRemotePath
      : '/AliceHub/Saves',
    syncProtocol: src.syncProtocol !== undefined ? src.syncProtocol : 'webdav',
    syncSmbDomain: src.syncSmbDomain !== undefined ? src.syncSmbDomain : '',
    syncSshPrivateKey: src.syncSshPrivateKey !== undefined ? src.syncSshPrivateKey : '',
    syncTlsInsecure: src.syncTlsInsecure === true
  };
}

export function engineDisplayLabel(engine: GameEngine): string {
  switch (engine) {
    case 'xsystem35':
      return 'System 3.5';
    case 'system3':
      return 'System 1-3';
    default:
      return 'System 4';
  }
}

export function upscalerLabel(mode: UpscalerMode): string {
  switch (mode) {
    case 'anime4k':
      return 'Anime4K';
    case 'fsr':
      return 'AMD FSR 1.0';
    case 'cas':
      return 'FidelityFX CAS';
    case 'sharp_bilinear':
      return '锐利像素';
    case 'lanczos':
      return 'Lanczos';
    case 'catmull_rom':
      return 'Catmull-Rom';
    case 'xbrz':
      return 'xBR 矢量化';
    case 'nearest':
      return '最近邻';
    default:
      return '默认';
  }
}

export function encodingLabel(enc: TextEncoding): string {
  switch (enc) {
    case 'sjis':
      return 'Shift-JIS';
    case 'gbk':
      return 'GBK';
    case 'utf8':
      return 'UTF-8';
    default:
      return '自动';
  }
}

export function themeModeLabel(mode: ThemeMode): string {
  switch (mode) {
    case 'light':
      return '亮色';
    case 'dark':
      return '深色';
    default:
      return '自动';
  }
}

export function catalogSortLabel(sort: CatalogSort): string {
  switch (sort) {
    case 'name':
      return '名称';
    case 'rating':
      return '评分';
    case 'releaseDate':
      return '发行时间';
    default:
      return '默认';
  }
}

export function catalogSortFullLabel(sort: CatalogSort): string {
  switch (sort) {
    case 'name':
      return '名称（升序）';
    case 'rating':
      return '评分（高到低）';
    case 'releaseDate':
      return '发行时间（由新到旧）';
    default:
      return '默认（目录顺序）';
  }
}

export function catalogFilterLabel(filter: CatalogFilter): string {
  switch (filter) {
    case 'favorite':
      return '收藏';
    case 'installed':
      return '已安装';
    case 'xsystem4':
      return 'System 4';
    case 'xsystem35':
      return 'System 3.5';
    case 'system3':
      return 'System 1-3';
    default:
      return '全部';
  }
}
