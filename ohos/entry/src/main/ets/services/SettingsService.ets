import { common, ConfigurationConstant } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { window } from '@kit.ArkUI';
import { fileIo as fs, picker } from '@kit.CoreFileKit';
import { cryptoFramework } from '@kit.CryptoArchitectureKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import {
  AppLanguage,
  AudioMixerConfig,
  CatalogFilter,
  CatalogSort,
  cloneGlobalSettings,
  clonePerGameSettings,
  ColorPaletteKey,
  createDefaultAudioMixer,
  createDefaultFontAdjustment,
  createDefaultGamepadLayoutConfig,
  createDefaultGlobalSettings,
  createDefaultPerGameSettings,
  createDefaultUpscaler,
  DEFAULT_CUSTOM_PALETTE_COLOR,
  FontAdjustmentEntry,
  FontFileEntry,
  GamepadButtonPos,
  GamepadLayoutConfig,
  GlobalSettings,
  PerGameSettings,
  SyncProtocol,
  TextEncoding,
  ThemeMode,
  UpscalerConfig,
  UpscalerMode
} from '../model/Types';
import { resolveActivePalette, sanitizeHexColor, ThemePalette } from '../model/Theme';
import {
  baseName,
  bytesToHexLower,
  calculateDirSizeAsync,
  calculateDirSizeSync,
  copyFileStreamAsync,
  ensureDirSync,
  isDirectoryPath,
  isFilePath,
  joinPath,
  removeRecursiveAsync,
  removeRecursiveSync,
  uriToLocalPath
} from './FileUtil';

const PREFS_NAME: string = 'alicehub_settings';
const KEY_GLOBAL: string = 'global_settings_v1';
const KEY_GAME_PREFIX: string = 'game_settings_v1_';
const GAMEPAD_PREFS_NAME: string = 'alicehub_gamepad_layout';
const GAMEPAD_CONFIG_PREFIX: string = 'gamepadConfigJson_';
const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'SettingsService';

interface RawGlobalSettings {
  language?: string;
  themeMode?: string;
  colorPalette?: string;
  customPaletteColor?: string;
  defaultSort?: string;
  defaultHomeFilter?: string;
  keepScreenOn?: boolean;
  privacySecureScreen?: boolean;
  privacyAppLockEnabled?: boolean;
  privacyPatternSalt?: string;
  privacyPatternHash?: string;
  onlineDisclaimerAgreed?: boolean;
  onlineInstallEnabled?: boolean;
  autoCheckUpdates?: boolean;
  aiProviderPreset?: string;
  aiApiUrl?: string;
  aiApiKey?: string;
  aiModel?: string;
  aiPrompt?: string;
  aiTargetLanguage?: string;
  aiPrefetch?: boolean;
  downloadConcurrency?: number;
  floatingMenuOrder?: string[];
  prefersPublicStorage?: boolean;
  publicStorageDirUri?: string;
  publicStorageDirPath?: string;
  savesMigratedToPublicRoot?: string;
  webDavEnabled?: boolean;
  webDavAutoSync?: boolean;
  webDavUrl?: string;
  webDavUsername?: string;
  webDavPassword?: string;
  webDavRemotePath?: string;
  syncProtocol?: string;
  syncSmbDomain?: string;
  syncSshPrivateKey?: string;
  syncTlsInsecure?: boolean;
}

function normalizeSyncProtocol(raw?: string, fallbackUrl?: string): SyncProtocol {
  const clean: string = raw !== undefined ? raw.trim().toLowerCase() : '';
  if (clean === 'smb' || clean === 'smb2' || clean === 'smb3') {
    return 'smb';
  }
  if (clean === 'sftp' || clean === 'ssh') {
    return 'sftp';
  }
  if (clean === 'ftp' || clean === 'ftps' || clean === 'ftpes') {
    return 'ftp';
  }
  if (clean === 'nfs' || clean === 'nfs3' || clean === 'nfs4') {
    return 'nfs';
  }
  if (clean === 'webdav') {
    return 'webdav';
  }
  const u: string = fallbackUrl !== undefined ? fallbackUrl.trim().toLowerCase() : '';
  if (u.startsWith('smb://')) {
    return 'smb';
  }
  if (u.startsWith('sftp://')) {
    return 'sftp';
  }
  if (u.startsWith('ftp://') || u.startsWith('ftps://') || u.startsWith('ftpes://')) {
    return 'ftp';
  }
  if (u.startsWith('nfs://')) {
    return 'nfs';
  }
  return 'webdav';
}

interface RawFontAdjustmentEntry {
  fontSizePercent?: number;
  letterSpacingPercent?: number;
  lineSpacingPercent?: number;
  overflowGuard?: boolean;
}

interface RawUpscalerConfig {
  mode?: string;
  strength?: number;
  vibrance?: number;
  gamma?: number;
}

interface RawAudioMixerConfig {
  master?: number;
  bgm?: number;
  se?: number;
  voice?: number;
  muteMask?: number;
}

interface RawPerGameSettings {
  favorite?: boolean;
  lastPlayedMs?: number;
  encoding?: string;
  upscaler?: RawUpscalerConfig;
  fontPath?: string;
  fontName?: string;
  fontScale?: number;
  letterSpacingPercent?: number;
  lineSpacingPercent?: number;
  overflowGuard?: boolean;
  fontAdjustments?: Record<string, RawFontAdjustmentEntry>;
  scrollbarScale?: number;
  audioMixer?: RawAudioMixerConfig;
  gamepadOverlayEnabled?: boolean;
  floatingOverlayEnabled?: boolean;
  virtualGamepadOpacity?: number;
  virtualGamepadScale?: number;
  virtualGamepadAbxySwap?: boolean;
  aiTranslateEnabled?: boolean;
  modifierOverlayEnabled?: boolean;
  gameSpeedPercent?: number;
}

interface RawGamepadButtonPos {
  x?: number;
  y?: number;
}

interface RawGamepadLayoutConfig {
  dpad?: RawGamepadButtonPos;
  btnA?: RawGamepadButtonPos;
  btnB?: RawGamepadButtonPos;
  btnMenu?: RawGamepadButtonPos;
  btnCtrl?: RawGamepadButtonPos;
  abxySwap?: boolean;
  hasCustomLayout?: boolean;
}

function normalizeLanguage(raw: string | undefined): AppLanguage {
  if (raw === 'zh' || raw === 'en' || raw === 'ja') {
    return raw;
  }
  return 'system';
}

function normalizeThemeMode(raw: string | undefined): ThemeMode {
  if (raw === 'light' || raw === 'dark') {
    return raw;
  }
  return 'auto';
}

function normalizeColorPalette(raw: string | undefined): ColorPaletteKey {
  if (
    raw === 'sakura' ||
    raw === 'ocean' ||
    raw === 'forest' ||
    raw === 'amber' ||
    raw === 'violet' ||
    raw === 'custom'
  ) {
    return raw;
  }
  return 'indigo';
}

function normalizeCatalogSort(raw: string | undefined): CatalogSort {
  if (raw === 'name' || raw === 'rating' || raw === 'releaseDate') {
    return raw;
  }
  return 'default';
}

function normalizeCatalogFilter(raw: string | undefined): CatalogFilter {
  if (
    raw === 'favorite' ||
    raw === 'installed' ||
    raw === 'xsystem4' ||
    raw === 'xsystem35' ||
    raw === 'system3'
  ) {
    return raw;
  }
  return 'all';
}

function normalizeEncoding(raw: string | undefined): TextEncoding {
  if (raw === 'sjis' || raw === 'gbk' || raw === 'utf8') {
    return raw;
  }
  return 'auto';
}

function normalizeUpscalerMode(raw: string | undefined): UpscalerMode {
  if (
    raw === 'anime4k' ||
    raw === 'fsr' ||
    raw === 'cas' ||
    raw === 'sharp_bilinear' ||
    raw === 'lanczos' ||
    raw === 'catmull_rom' ||
    raw === 'xbrz' ||
    raw === 'nearest'
  ) {
    return raw;
  }
  return 'default';
}

function normalizeFloatingMenuOrder(raw: string[] | undefined): string[] {
  if (raw === undefined || !Array.isArray(raw)) {
    return [];
  }
  const seen: Set<string> = new Set<string>();
  const out: string[] = [];
  for (let i = 0; i < raw.length && out.length < 64; i++) {
    const item: string = typeof raw[i] === 'string' ? raw[i].trim() : '';
    if (item.length > 0 && !seen.has(item)) {
      seen.add(item);
      out.push(item);
    }
  }
  return out;
}

function clampNumber(val: number | undefined, min: number, max: number, fallback: number): number {
  if (val === undefined || Number.isNaN(val)) {
    return fallback;
  }
  return Math.max(min, Math.min(max, Math.round(val)));
}

function clampNormCoord(val: number, minVal: number, maxVal: number): number {
  if (Number.isNaN(val)) {
    return (minVal + maxVal) * 0.5;
  }
  if (val < minVal) {
    return minVal;
  }
  if (val > maxVal) {
    return maxVal;
  }
  return Math.round(val * 1000) / 1000;
}

function normalizeButtonPos(raw: RawGamepadButtonPos | undefined, fallback: GamepadButtonPos): GamepadButtonPos {
  if (raw === undefined || raw.x === undefined || raw.y === undefined) {
    return { x: fallback.x, y: fallback.y };
  }
  return {
    x: clampNormCoord(raw.x, 0.08, 0.92),
    y: clampNormCoord(raw.y, 0.14, 0.86)
  };
}

function isSameButtonPos(a: GamepadButtonPos, b: GamepadButtonPos): boolean {
  return Math.abs(a.x - b.x) <= 0.001 && Math.abs(a.y - b.y) <= 0.001;
}

function matchesDefaultGamepadCoords(cfg: GamepadLayoutConfig, def: GamepadLayoutConfig): boolean {
  return isSameButtonPos(cfg.dpad, def.dpad) &&
    isSameButtonPos(cfg.btnA, def.btnA) &&
    isSameButtonPos(cfg.btnB, def.btnB) &&
    isSameButtonPos(cfg.btnMenu, def.btnMenu) &&
    isSameButtonPos(cfg.btnCtrl, def.btnCtrl);
}

function isSupportedFontExtension(name: string): boolean {
  const lower: string = name.toLowerCase();
  return lower.endsWith('.ttf') || lower.endsWith('.otf') || lower.endsWith('.ttc') || lower.endsWith('.otc');
}

export class SettingsService {
  private static instance: SettingsService | null = null;
  private context: common.UIAbilityContext | null = null;
  private prefStore: preferences.Preferences | null = null;
  private globalCache: GlobalSettings = createDefaultGlobalSettings();
  private gameCache: Map<string, PerGameSettings> = new Map<string, PerGameSettings>();
  private fontMd5Cache: Map<string, string> = new Map<string, string>();

  public static getInstance(): SettingsService {
    if (SettingsService.instance === null) {
      SettingsService.instance = new SettingsService();
    }
    return SettingsService.instance;
  }

  public ensureInit(ctx?: common.UIAbilityContext): void {
    const resolved: common.UIAbilityContext | undefined =
      ctx !== undefined ? ctx : AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (resolved === undefined) {
      return;
    }
    if (this.context === resolved && this.prefStore !== null) {
      return;
    }
    this.context = resolved;
    try {
      const opt: preferences.Options = { name: PREFS_NAME };
      this.prefStore = preferences.getPreferencesSync(resolved, opt);
      this.loadGlobalFromPrefs();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'Failed to open preferences: %{public}s', msg);
      this.syncReactiveAppStorage(false);
    }
  }

  private syncReactiveAppStorage(incrementRev: boolean): void {
    AppStorage.setOrCreate<string>('alicehub_theme_mode', this.globalCache.themeMode);
    AppStorage.setOrCreate<string>('alicehub_color_palette', this.globalCache.colorPalette);
    AppStorage.setOrCreate<string>('alicehub_custom_palette_color', this.globalCache.customPaletteColor);

    const existingRev: number | undefined = AppStorage.get<number>('alicehub_settings_rev');
    if (incrementRev) {
      const nextRev: number = existingRev !== undefined ? existingRev + 1 : 1;
      AppStorage.setOrCreate<number>('alicehub_settings_rev', nextRev);
    } else if (existingRev === undefined) {
      AppStorage.setOrCreate<number>('alicehub_settings_rev', 0);
    }

    this.refreshWindowSystemBars();
  }

  public refreshWindowSystemBars(): void {
    const win: window.Window | undefined = AppStorage.get<window.Window>('alicehub_window');
    if (win === undefined) {
      return;
    }
    const sysMode: number | undefined = AppStorage.get<number>('alicehub_color_mode');
    const resolvedSysMode: number = sysMode !== undefined
      ? sysMode
      : ConfigurationConstant.ColorMode.COLOR_MODE_NOT_SET;
    const palette: ThemePalette = resolveActivePalette(
      resolvedSysMode,
      this.globalCache.themeMode,
      this.globalCache.colorPalette,
      this.globalCache.customPaletteColor
    );
    try {
      win.setWindowBackgroundColor(palette.background);
    } catch (_bgErr) {
      // Ignore if window is not ready for background updates
    }
    const props: window.SystemBarProperties = {
      statusBarColor: palette.background,
      statusBarContentColor: palette.isDark ? '#ECEEF4' : '#171A21',
      navigationBarColor: palette.background,
      navigationBarContentColor: palette.isDark ? '#ECEEF4' : '#171A21'
    };
    try {
      win.setWindowSystemBarProperties(props).catch((_err: Error) => {
        // Ignore transient system bar update warnings
      });
    } catch (_syncErr) {
      // Ignore transient synchronous window state errors during orientation changes
    }
  }

  private loadGlobalFromPrefs(): void {
    if (this.prefStore === null) {
      this.syncReactiveAppStorage(false);
      return;
    }
    try {
      const rawVal: preferences.ValueType = this.prefStore.getSync(KEY_GLOBAL, '');
      const rawStr: string = typeof rawVal === 'string' ? rawVal : '';
      if (rawStr.length === 0) {
        this.globalCache = createDefaultGlobalSettings();
        this.syncReactiveAppStorage(false);
        return;
      }
      const parsed: RawGlobalSettings = JSON.parse(rawStr) as RawGlobalSettings;
      const defaults: GlobalSettings = createDefaultGlobalSettings();
      const onlineEnabled: boolean = parsed.onlineInstallEnabled !== undefined
        ? parsed.onlineInstallEnabled === true
        : parsed.onlineDisclaimerAgreed === true;

      this.globalCache = {
        language: normalizeLanguage(parsed.language),
        themeMode: normalizeThemeMode(parsed.themeMode),
        colorPalette: normalizeColorPalette(parsed.colorPalette),
        customPaletteColor: parsed.customPaletteColor !== undefined
          ? sanitizeHexColor(parsed.customPaletteColor, DEFAULT_CUSTOM_PALETTE_COLOR)
          : defaults.customPaletteColor,
        defaultSort: normalizeCatalogSort(parsed.defaultSort),
        defaultHomeFilter: normalizeCatalogFilter(parsed.defaultHomeFilter),
        keepScreenOn: parsed.keepScreenOn !== undefined ? parsed.keepScreenOn === true : defaults.keepScreenOn,
        privacySecureScreen: parsed.privacySecureScreen === true,
        privacyAppLockEnabled: parsed.privacyAppLockEnabled === true,
        privacyPatternSalt: typeof parsed.privacyPatternSalt === 'string' ? parsed.privacyPatternSalt.trim() : '',
        privacyPatternHash: typeof parsed.privacyPatternHash === 'string' ? parsed.privacyPatternHash.trim() : '',
        onlineDisclaimerAgreed: onlineEnabled,
        onlineInstallEnabled: onlineEnabled,
        autoCheckUpdates: parsed.autoCheckUpdates !== undefined ? parsed.autoCheckUpdates : defaults.autoCheckUpdates,
        aiProviderPreset: parsed.aiProviderPreset !== undefined && parsed.aiProviderPreset.length > 0
          ? parsed.aiProviderPreset
          : defaults.aiProviderPreset,
        aiApiUrl: parsed.aiApiUrl !== undefined ? parsed.aiApiUrl : defaults.aiApiUrl,
        aiApiKey: parsed.aiApiKey !== undefined ? parsed.aiApiKey : '',
        aiModel: parsed.aiModel !== undefined ? parsed.aiModel : defaults.aiModel,
        aiPrompt: parsed.aiPrompt !== undefined ? parsed.aiPrompt : '',
        aiTargetLanguage: parsed.aiTargetLanguage !== undefined ? parsed.aiTargetLanguage.trim() : defaults.aiTargetLanguage,
        aiPrefetch: parsed.aiPrefetch !== undefined ? parsed.aiPrefetch : defaults.aiPrefetch,
        downloadConcurrency: clampNumber(parsed.downloadConcurrency, 1, 16, defaults.downloadConcurrency),
        floatingMenuOrder: normalizeFloatingMenuOrder(parsed.floatingMenuOrder),
        prefersPublicStorage: parsed.prefersPublicStorage !== undefined
          ? parsed.prefersPublicStorage === true
          : defaults.prefersPublicStorage,
        publicStorageDirUri: typeof parsed.publicStorageDirUri === 'string'
          ? parsed.publicStorageDirUri.trim()
          : '',
        publicStorageDirPath: typeof parsed.publicStorageDirPath === 'string'
          ? parsed.publicStorageDirPath.trim()
          : '',
        savesMigratedToPublicRoot: typeof parsed.savesMigratedToPublicRoot === 'string'
          ? parsed.savesMigratedToPublicRoot.trim()
          : '',
        webDavEnabled: parsed.webDavEnabled === true,
        webDavAutoSync: parsed.webDavAutoSync !== undefined ? parsed.webDavAutoSync === true : defaults.webDavAutoSync,
        webDavUrl: typeof parsed.webDavUrl === 'string' ? parsed.webDavUrl.trim() : '',
        webDavUsername: typeof parsed.webDavUsername === 'string' ? parsed.webDavUsername.trim() : '',
        webDavPassword: typeof parsed.webDavPassword === 'string' ? parsed.webDavPassword : '',
        webDavRemotePath: typeof parsed.webDavRemotePath === 'string' && parsed.webDavRemotePath.trim().length > 0
          ? parsed.webDavRemotePath.trim()
          : defaults.webDavRemotePath,
        syncProtocol: normalizeSyncProtocol(
          typeof parsed.syncProtocol === 'string' ? parsed.syncProtocol : undefined,
          typeof parsed.webDavUrl === 'string' ? parsed.webDavUrl : undefined
        ),
        syncSmbDomain: typeof parsed.syncSmbDomain === 'string' ? parsed.syncSmbDomain.trim() : '',
        syncSshPrivateKey: typeof parsed.syncSshPrivateKey === 'string' ? parsed.syncSshPrivateKey : '',
        syncTlsInsecure: parsed.syncTlsInsecure === true
      };
    } catch (_err) {
      this.globalCache = createDefaultGlobalSettings();
    }
    this.syncReactiveAppStorage(false);
  }

  public getGlobalSettings(): GlobalSettings {
    this.ensureInit();
    return cloneGlobalSettings(this.globalCache);
  }

  public getFloatingMenuOrder(): string[] {
    this.ensureInit();
    return this.globalCache.floatingMenuOrder.slice();
  }

  public setFloatingMenuOrder(order: string[]): void {
    const next: GlobalSettings = this.getGlobalSettings();
    next.floatingMenuOrder = normalizeFloatingMenuOrder(order);
    this.saveGlobalSettings(next);
  }

  public saveGlobalSettings(settings: GlobalSettings): void {
    this.ensureInit();
    const prevAgreed: boolean = this.globalCache.onlineDisclaimerAgreed;
    const prevEnabled: boolean = this.globalCache.onlineInstallEnabled;
    const next: GlobalSettings = cloneGlobalSettings(settings);

    next.language = normalizeLanguage(next.language);
    next.themeMode = normalizeThemeMode(next.themeMode);
    next.colorPalette = normalizeColorPalette(next.colorPalette);
    next.customPaletteColor = sanitizeHexColor(next.customPaletteColor, DEFAULT_CUSTOM_PALETTE_COLOR);
    next.defaultSort = normalizeCatalogSort(next.defaultSort);
    next.defaultHomeFilter = normalizeCatalogFilter(next.defaultHomeFilter);
    next.downloadConcurrency = clampNumber(next.downloadConcurrency, 1, 16, 8);
    next.floatingMenuOrder = normalizeFloatingMenuOrder(next.floatingMenuOrder);
    next.aiTargetLanguage = next.aiTargetLanguage.trim();
    next.publicStorageDirUri = next.publicStorageDirUri.trim();
    next.publicStorageDirPath = next.publicStorageDirPath.trim();
    next.savesMigratedToPublicRoot = next.savesMigratedToPublicRoot.trim();
    next.webDavUrl = next.webDavUrl.trim();
    next.webDavUsername = next.webDavUsername.trim();
    next.webDavRemotePath = next.webDavRemotePath.trim().length > 0 ? next.webDavRemotePath.trim() : '/AliceHub/Saves';
    next.syncProtocol = normalizeSyncProtocol(next.syncProtocol, next.webDavUrl);
    next.syncSmbDomain = next.syncSmbDomain.trim();
    next.syncSshPrivateKey = next.syncSshPrivateKey.trim();
    next.syncTlsInsecure = next.syncTlsInsecure === true;
    if (next.aiProviderPreset.trim().length === 0) {
      next.aiProviderPreset = 'deepseek';
    }

    if (next.onlineInstallEnabled !== prevEnabled && next.onlineDisclaimerAgreed === prevAgreed) {
      next.onlineDisclaimerAgreed = next.onlineInstallEnabled;
    } else if (next.onlineDisclaimerAgreed !== prevAgreed && next.onlineInstallEnabled === prevEnabled) {
      next.onlineInstallEnabled = next.onlineDisclaimerAgreed;
    } else if (next.onlineInstallEnabled !== next.onlineDisclaimerAgreed) {
      const synced: boolean = next.onlineInstallEnabled || next.onlineDisclaimerAgreed;
      next.onlineInstallEnabled = synced;
      next.onlineDisclaimerAgreed = synced;
    }

    this.globalCache = next;
    this.syncReactiveAppStorage(true);

    if (this.prefStore === null) {
      return;
    }
    try {
      this.prefStore.putSync(KEY_GLOBAL, JSON.stringify(this.globalCache));
      this.prefStore.flush().catch((_e: Error) => {
        // Ignore flush failure
      });
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'saveGlobalSettings failed: %{public}s', msg);
    }
  }

  public setOnlineDisclaimerAgreed(agreed: boolean): void {
    const next: GlobalSettings = this.getGlobalSettings();
    next.onlineDisclaimerAgreed = agreed;
    next.onlineInstallEnabled = agreed;
    this.saveGlobalSettings(next);
  }

  // Source cleanup depends on a durable preference, unlike ordinary UI toggles.
  public async commitMigratedStorage(toPublic: boolean): Promise<void> {
    const next: GlobalSettings = this.getGlobalSettings();
    const store: preferences.Preferences | null = this.prefStore;
    if (store === null) {
      throw new Error('无法保存储存位置');
    }
    next.prefersPublicStorage = toPublic;
    next.savesMigratedToPublicRoot = toPublic ? next.publicStorageDirPath : '';
    store.putSync(KEY_GLOBAL, JSON.stringify(next));
    try {
      await store.flush();
    } catch (err) {
      store.putSync(KEY_GLOBAL, JSON.stringify(this.globalCache));
      throw new Error('无法保存储存位置，已保留原件');
    }
    this.globalCache = next;
    this.syncReactiveAppStorage(true);
  }

  public setPublicStoragePreference(prefersPublic: boolean): void {
    const next: GlobalSettings = this.getGlobalSettings();
    next.prefersPublicStorage = prefersPublic;
    this.saveGlobalSettings(next);
  }

  public setPublicStorageLocation(dirUri: string, dirPath: string): void {
    const next: GlobalSettings = this.getGlobalSettings();
    next.publicStorageDirUri = dirUri.trim();
    next.publicStorageDirPath = dirPath.trim();
    this.saveGlobalSettings(next);
  }

  public setSavesMigratedToPublicRoot(rootPath: string): void {
    const next: GlobalSettings = this.getGlobalSettings();
    next.savesMigratedToPublicRoot = rootPath.trim();
    this.saveGlobalSettings(next);
  }

  public setOnlineInstallEnabled(enabled: boolean): void {
    this.setOnlineDisclaimerAgreed(enabled);
  }

  public getPerGameSettings(gameKey: string): PerGameSettings {
    this.ensureInit();
    const normKey: string = gameKey.trim().toLowerCase();
    const cached: PerGameSettings | undefined = this.gameCache.get(normKey);
    if (cached !== undefined) {
      return clonePerGameSettings(cached);
    }
    if (this.prefStore === null) {
      return createDefaultPerGameSettings();
    }
    try {
      const rawVal: preferences.ValueType = this.prefStore.getSync(KEY_GAME_PREFIX + normKey, '');
      const rawStr: string = typeof rawVal === 'string' ? rawVal : '';
      if (rawStr.length === 0) {
        const def: PerGameSettings = createDefaultPerGameSettings();
        this.gameCache.set(normKey, def);
        return clonePerGameSettings(def);
      }
      const parsed: RawPerGameSettings = JSON.parse(rawStr) as RawPerGameSettings;
      const defUp: UpscalerConfig = createDefaultUpscaler();
      const rawUp: RawUpscalerConfig | undefined = parsed.upscaler;
      const upscaler: UpscalerConfig = {
        mode: normalizeUpscalerMode(rawUp !== undefined ? rawUp.mode : undefined),
        strength: clampNumber(rawUp !== undefined ? rawUp.strength : undefined, 0, 200, defUp.strength),
        vibrance: clampNumber(rawUp !== undefined ? rawUp.vibrance : undefined, -50, 50, defUp.vibrance),
        gamma: clampNumber(rawUp !== undefined ? rawUp.gamma : undefined, 70, 130, defUp.gamma)
      };

      const defMix: AudioMixerConfig = createDefaultAudioMixer();
      const rawMix: RawAudioMixerConfig | undefined = parsed.audioMixer;
      const audioMixer: AudioMixerConfig = {
        master: clampNumber(rawMix !== undefined ? rawMix.master : undefined, 0, 200, defMix.master),
        bgm: clampNumber(rawMix !== undefined ? rawMix.bgm : undefined, 0, 200, defMix.bgm),
        se: clampNumber(rawMix !== undefined ? rawMix.se : undefined, 0, 200, defMix.se),
        voice: clampNumber(rawMix !== undefined ? rawMix.voice : undefined, 0, 200, defMix.voice),
        muteMask: rawMix !== undefined && rawMix.muteMask !== undefined ? rawMix.muteMask : 0
      };

      const loadedAdj: Record<string, FontAdjustmentEntry> = {};
      if (parsed.fontAdjustments !== undefined) {
        const adjKeys: string[] = Object.keys(parsed.fontAdjustments);
        for (let i = 0; i < adjKeys.length; i++) {
          const fk: string = adjKeys[i];
          const rv: RawFontAdjustmentEntry = parsed.fontAdjustments[fk];
          loadedAdj[fk] = {
            fontSizePercent: clampNumber(rv.fontSizePercent, 75, 160, 100),
            letterSpacingPercent: clampNumber(rv.letterSpacingPercent, 50, 200, 100),
            lineSpacingPercent: clampNumber(rv.lineSpacingPercent, 50, 200, 100),
            overflowGuard: rv.overflowGuard !== undefined ? rv.overflowGuard === true : true
          };
        }
      }

      const loaded: PerGameSettings = {
        favorite: parsed.favorite === true,
        lastPlayedMs: parsed.lastPlayedMs !== undefined && parsed.lastPlayedMs > 0 ? parsed.lastPlayedMs : 0,
        encoding: normalizeEncoding(parsed.encoding),
        upscaler: upscaler,
        fontPath: parsed.fontPath !== undefined ? parsed.fontPath : '',
        fontName: parsed.fontName !== undefined ? parsed.fontName : '',
        fontScale: clampNumber(parsed.fontScale, 75, 160, 100),
        letterSpacingPercent: clampNumber(parsed.letterSpacingPercent, 50, 200, 100),
        lineSpacingPercent: clampNumber(parsed.lineSpacingPercent, 50, 200, 100),
        overflowGuard: parsed.overflowGuard !== undefined ? parsed.overflowGuard === true : true,
        fontAdjustments: loadedAdj,
        scrollbarScale: clampNumber(parsed.scrollbarScale, 75, 300, 100),
        audioMixer: audioMixer,
        gamepadOverlayEnabled: parsed.gamepadOverlayEnabled !== undefined ? parsed.gamepadOverlayEnabled : true,
        floatingOverlayEnabled: parsed.floatingOverlayEnabled !== undefined ? parsed.floatingOverlayEnabled : true,
        virtualGamepadOpacity: clampNumber(parsed.virtualGamepadOpacity, 20, 100, 72),
        virtualGamepadScale: clampNumber(parsed.virtualGamepadScale, 70, 140, 100),
        virtualGamepadAbxySwap: parsed.virtualGamepadAbxySwap === true,
        aiTranslateEnabled: parsed.aiTranslateEnabled === true,
        modifierOverlayEnabled: parsed.modifierOverlayEnabled !== undefined ? parsed.modifierOverlayEnabled === true : true,
        gameSpeedPercent: clampNumber(parsed.gameSpeedPercent, 50, 500, 100)
      };
      this.gameCache.set(normKey, loaded);
      return clonePerGameSettings(loaded);
    } catch (_err) {
      return createDefaultPerGameSettings();
    }
  }

  public savePerGameSettings(gameKey: string, settings: PerGameSettings): void {
    this.ensureInit();
    const normKey: string = gameKey.trim().toLowerCase();
    const copy: PerGameSettings = clonePerGameSettings(settings);
    copy.virtualGamepadOpacity = clampNumber(copy.virtualGamepadOpacity, 20, 100, 72);
    copy.virtualGamepadScale = clampNumber(copy.virtualGamepadScale, 70, 140, 100);
    copy.fontScale = clampNumber(copy.fontScale, 75, 160, 100);
    copy.letterSpacingPercent = clampNumber(copy.letterSpacingPercent, 50, 200, 100);
    copy.lineSpacingPercent = clampNumber(copy.lineSpacingPercent, 50, 200, 100);
    copy.overflowGuard = copy.overflowGuard !== false;
    const adjKeys: string[] = Object.keys(copy.fontAdjustments);
    for (let i = 0; i < adjKeys.length; i++) {
      const fk: string = adjKeys[i];
      const e: FontAdjustmentEntry = copy.fontAdjustments[fk];
      e.fontSizePercent = clampNumber(e.fontSizePercent, 75, 160, 100);
      e.letterSpacingPercent = clampNumber(e.letterSpacingPercent, 50, 200, 100);
      e.lineSpacingPercent = clampNumber(e.lineSpacingPercent, 50, 200, 100);
      e.overflowGuard = e.overflowGuard !== false;
    }
    copy.scrollbarScale = clampNumber(copy.scrollbarScale, 75, 300, 100);
    copy.gameSpeedPercent = clampNumber(copy.gameSpeedPercent, 50, 500, 100);
    copy.upscaler.strength = clampNumber(copy.upscaler.strength, 0, 200, 80);
    copy.upscaler.vibrance = clampNumber(copy.upscaler.vibrance, -50, 50, 0);
    copy.upscaler.gamma = clampNumber(copy.upscaler.gamma, 70, 130, 100);
    copy.audioMixer.master = clampNumber(copy.audioMixer.master, 0, 200, 100);
    copy.audioMixer.bgm = clampNumber(copy.audioMixer.bgm, 0, 200, 100);
    copy.audioMixer.se = clampNumber(copy.audioMixer.se, 0, 200, 100);
    copy.audioMixer.voice = clampNumber(copy.audioMixer.voice, 0, 200, 100);
    this.gameCache.set(normKey, copy);
    if (this.prefStore === null) {
      return;
    }
    try {
      this.prefStore.putSync(KEY_GAME_PREFIX + normKey, JSON.stringify(copy));
      this.prefStore.flush().catch((_e: Error) => {
        // Ignore
      });
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'savePerGameSettings failed: %{public}s', msg);
    }
  }

  public computeFontId(fontPath: string): string {
    const trimmed: string = fontPath.trim();
    if (trimmed.length === 0 || !isFilePath(trimmed)) {
      return 'default';
    }
    try {
      const st: fs.Stat = fs.statSync(trimmed);
      const cacheKey: string = trimmed + '|' + st.size.toString() + '|' + st.mtime.toString();
      const cached: string | undefined = this.fontMd5Cache.get(cacheKey);
      if (cached !== undefined) {
        return cached;
      }
      const md: cryptoFramework.Md = cryptoFramework.createMd('MD5');
      let file: fs.File | null = null;
      try {
        file = fs.openSync(trimmed, fs.OpenMode.READ_ONLY);
        const chunkSize: number = 65536;
        const buf: ArrayBuffer = new ArrayBuffer(chunkSize);
        while (true) {
          const n: number = fs.readSync(file.fd, buf);
          if (n <= 0) {
            break;
          }
          const view: Uint8Array = n === chunkSize ? new Uint8Array(buf) : new Uint8Array(buf.slice(0, n));
          md.updateSync({ data: view });
        }
        const digest: cryptoFramework.DataBlob = md.digestSync();
        const hex: string = bytesToHexLower(digest.data);
        if (hex.length === 32) {
          this.fontMd5Cache.set(cacheKey, hex);
          return hex;
        }
      } finally {
        if (file !== null) {
          try {
            fs.closeSync(file.fd);
          } catch (_e) {
            // Ignore
          }
        }
      }
    } catch (_err) {
      // Fallback below
    }
    return 'default';
  }

  public getEffectiveFontAdjustments(gameKey: string, fontPathOverride?: string): FontAdjustmentEntry {
    const s: PerGameSettings = this.getPerGameSettings(gameKey);
    const activePath: string = fontPathOverride !== undefined ? fontPathOverride : s.fontPath;
    const fontId: string = this.computeFontId(activePath);
    const entry: FontAdjustmentEntry | undefined = s.fontAdjustments[fontId];
    if (entry !== undefined) {
      return {
        fontSizePercent: clampNumber(entry.fontSizePercent, 75, 160, 100),
        letterSpacingPercent: clampNumber(entry.letterSpacingPercent, 50, 200, 100),
        lineSpacingPercent: clampNumber(entry.lineSpacingPercent, 50, 200, 100),
        overflowGuard: entry.overflowGuard !== false
      };
    }
    if (fontId === 'default') {
      return {
        fontSizePercent: clampNumber(s.fontScale, 75, 160, 100),
        letterSpacingPercent: clampNumber(s.letterSpacingPercent, 50, 200, 100),
        lineSpacingPercent: clampNumber(s.lineSpacingPercent, 50, 200, 100),
        overflowGuard: s.overflowGuard !== false
      };
    }
    return createDefaultFontAdjustment();
  }

  public updateFontAdjustments(
    gameKey: string,
    fontPath: string,
    adj: FontAdjustmentEntry
  ): PerGameSettings {
    const next: PerGameSettings = this.getPerGameSettings(gameKey);
    const fontId: string = this.computeFontId(fontPath);
    const clamped: FontAdjustmentEntry = {
      fontSizePercent: clampNumber(adj.fontSizePercent, 75, 160, 100),
      letterSpacingPercent: clampNumber(adj.letterSpacingPercent, 50, 200, 100),
      lineSpacingPercent: clampNumber(adj.lineSpacingPercent, 50, 200, 100),
      overflowGuard: adj.overflowGuard !== false
    };
    next.fontAdjustments[fontId] = clamped;
    next.fontScale = clamped.fontSizePercent;
    next.letterSpacingPercent = clamped.letterSpacingPercent;
    next.lineSpacingPercent = clamped.lineSpacingPercent;
    next.overflowGuard = clamped.overflowGuard;
    this.savePerGameSettings(gameKey, next);
    return next;
  }

  public toggleFavorite(gameKey: string): boolean {
    const s: PerGameSettings = this.getPerGameSettings(gameKey);
    s.favorite = !s.favorite;
    this.savePerGameSettings(gameKey, s);
    return s.favorite;
  }

  public markLastPlayed(gameKey: string): void {
    const s: PerGameSettings = this.getPerGameSettings(gameKey);
    s.lastPlayedMs = Date.now();
    this.savePerGameSettings(gameKey, s);
  }

  public getGamepadLayoutConfig(gameKey: string): GamepadLayoutConfig {
    this.ensureInit();
    const def: GamepadLayoutConfig = createDefaultGamepadLayoutConfig();
    const normKey: string = gameKey.trim().toLowerCase();
    if (normKey.length === 0) {
      return def;
    }
    let rawStr: string = '';
    const cached: string | undefined = AppStorage.get<string>('alicehub_gamepad_config_' + normKey);
    if (cached !== undefined && cached.trim().length > 0) {
      rawStr = cached;
    } else if (this.context !== null) {
      try {
        const store: preferences.Preferences = preferences.getPreferencesSync(
          this.context,
          { name: GAMEPAD_PREFS_NAME }
        );
        const rawVal: preferences.ValueType = store.getSync(GAMEPAD_CONFIG_PREFIX + normKey, '');
        if (typeof rawVal === 'string') {
          rawStr = rawVal;
        }
      } catch (_err) {
        return def;
      }
    }
    if (rawStr.trim().length === 0) {
      def.abxySwap = this.getPerGameSettings(normKey).virtualGamepadAbxySwap;
      return def;
    }
    try {
      const parsed: RawGamepadLayoutConfig = JSON.parse(rawStr) as RawGamepadLayoutConfig;
      const loaded: GamepadLayoutConfig = {
        dpad: normalizeButtonPos(parsed.dpad, def.dpad),
        btnA: normalizeButtonPos(parsed.btnA, def.btnA),
        btnB: normalizeButtonPos(parsed.btnB, def.btnB),
        btnMenu: normalizeButtonPos(parsed.btnMenu, def.btnMenu),
        btnCtrl: normalizeButtonPos(parsed.btnCtrl, def.btnCtrl),
        abxySwap: parsed.abxySwap === true,
        hasCustomLayout: false
      };
      loaded.hasCustomLayout = parsed.hasCustomLayout !== undefined
        ? parsed.hasCustomLayout === true
        : !matchesDefaultGamepadCoords(loaded, def);
      return loaded;
    } catch (_err) {
      return def;
    }
  }

  public hasCustomGamepadLayout(gameKey: string): boolean {
    return this.getGamepadLayoutConfig(gameKey).hasCustomLayout === true;
  }

  public saveGamepadLayoutConfig(gameKey: string, cfg: GamepadLayoutConfig): string {
    this.ensureInit();
    const normKey: string = gameKey.trim().toLowerCase();
    const def: GamepadLayoutConfig = createDefaultGamepadLayoutConfig();
    const normalized: GamepadLayoutConfig = {
      dpad: { x: clampNormCoord(cfg.dpad.x, 0.08, 0.92), y: clampNormCoord(cfg.dpad.y, 0.14, 0.86) },
      btnA: { x: clampNormCoord(cfg.btnA.x, 0.08, 0.92), y: clampNormCoord(cfg.btnA.y, 0.14, 0.86) },
      btnB: { x: clampNormCoord(cfg.btnB.x, 0.08, 0.92), y: clampNormCoord(cfg.btnB.y, 0.14, 0.86) },
      btnMenu: { x: clampNormCoord(cfg.btnMenu.x, 0.08, 0.92), y: clampNormCoord(cfg.btnMenu.y, 0.14, 0.86) },
      btnCtrl: { x: clampNormCoord(cfg.btnCtrl.x, 0.08, 0.92), y: clampNormCoord(cfg.btnCtrl.y, 0.14, 0.86) },
      abxySwap: cfg.abxySwap === true,
      hasCustomLayout: cfg.hasCustomLayout !== undefined
        ? cfg.hasCustomLayout === true
        : !matchesDefaultGamepadCoords(cfg, def)
    };
    const jsonStr: string = JSON.stringify(normalized);
    if (normKey.length === 0) {
      return jsonStr;
    }
    AppStorage.setOrCreate<string>('alicehub_gamepad_config_' + normKey, jsonStr);
    if (this.context !== null) {
      try {
        const store: preferences.Preferences = preferences.getPreferencesSync(
          this.context,
          { name: GAMEPAD_PREFS_NAME }
        );
        store.putSync(GAMEPAD_CONFIG_PREFIX + normKey, jsonStr);
        store.flush().catch((_e: Error) => {
          // Ignore
        });
      } catch (_err) {
        // Ignore
      }
    }
    return jsonStr;
  }

  public getFontsDir(): string {
    this.ensureInit();
    const base: string = this.context !== null ? this.context.filesDir : '';
    const dir: string = joinPath(base, 'fonts');
    if (base.length > 0) {
      ensureDirSync(dir);
    }
    return dir;
  }

  public listCustomFonts(): FontFileEntry[] {
    const dir: string = this.getFontsDir();
    if (!isDirectoryPath(dir)) {
      return [];
    }
    const result: FontFileEntry[] = [];
    try {
      const names: string[] = fs.listFileSync(dir);
      for (let i = 0; i < names.length; i++) {
        const name: string = names[i];
        if (!isSupportedFontExtension(name)) {
          continue;
        }
        const full: string = joinPath(dir, name);
        if (isFilePath(full)) {
          const st: fs.Stat = fs.statSync(full);
          result.push({
            name: name,
            path: full,
            sizeBytes: st.size
          });
        }
      }
    } catch (_err) {
      // Ignore
    }
    result.sort((a: FontFileEntry, b: FontFileEntry) => a.name.localeCompare(b.name));
    return result;
  }

  public async importCustomFont(): Promise<FontFileEntry | null> {
    this.ensureInit();
    if (this.context === null) {
      throw new Error('应用上下文未初始化');
    }
    const docPicker: picker.DocumentViewPicker = new picker.DocumentViewPicker(this.context);
    const opt: picker.DocumentSelectOptions = new picker.DocumentSelectOptions();
    opt.maxSelectNumber = 1;
    opt.selectMode = picker.DocumentSelectMode.FILE;
    opt.fileSuffixFilters = ['.ttf', '.otf', '.ttc', '.otc'];
    const uris: string[] = await docPicker.select(opt);
    if (uris.length === 0) {
      return null;
    }
    const pickedUri: string = uris[0];
    const localName: string = baseName(uriToLocalPath(pickedUri));
    const safeName: string = isSupportedFontExtension(localName)
      ? localName.replace(/[\\/:*?"<>|]/g, '_')
      : 'custom_font_' + Date.now().toString() + '.ttf';
    const destPath: string = joinPath(this.getFontsDir(), safeName);
    const size: number = await copyFileStreamAsync(pickedUri, destPath);
    if (size <= 0) {
      await removeRecursiveAsync(destPath);
      throw new Error('所选字体文件为空');
    }
    return {
      name: safeName,
      path: destPath,
      sizeBytes: size
    };
  }

  public getCacheSizeBytes(): number {
    this.ensureInit();
    if (this.context === null) {
      return 0;
    }
    return calculateDirSizeSync(this.context.cacheDir);
  }

  public async getCacheSizeBytesAsync(): Promise<number> {
    this.ensureInit();
    if (this.context === null) {
      return 0;
    }
    return await calculateDirSizeAsync(this.context.cacheDir);
  }

  public clearCache(): void {
    this.ensureInit();
    if (this.context === null) {
      return;
    }
    const cacheDir: string = this.context.cacheDir;
    if (!isDirectoryPath(cacheDir)) {
      return;
    }
    try {
      const entries: string[] = fs.listFileSync(cacheDir);
      for (let i = 0; i < entries.length; i++) {
        removeRecursiveSync(joinPath(cacheDir, entries[i]));
      }
    } catch (_err) {
      // Ignore
    }
  }

  public async clearCacheAsync(): Promise<void> {
    this.ensureInit();
    if (this.context === null) {
      return;
    }
    const cacheDir: string = this.context.cacheDir;
    if (!isDirectoryPath(cacheDir)) {
      return;
    }
    try {
      const entries: string[] = await fs.listFile(cacheDir);
      for (let i = 0; i < entries.length; i++) {
        await removeRecursiveAsync(joinPath(cacheDir, entries[i]));
      }
    } catch (_err) {
      // Ignore
    }
  }
}
