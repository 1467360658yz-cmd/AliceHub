import { common } from '@kit.AbilityKit';
import { preferences } from '@kit.ArkData';
import { promptAction, router, window } from '@kit.ArkUI';
import { fileIo as fs } from '@kit.CoreFileKit';
import { http } from '@kit.NetworkKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub, { LaunchConfig } from 'libalicehub_ohos.so';
import { contrastOnColor, resolveActivePalette, ThemePalette } from '../model/Theme';
import {
  clonePerGameSettings,
  EngineLaunchBundle,
  FontAdjustmentEntry,
  GamepadLayoutConfig,
  GlobalSettings,
  PerGameSettings,
  UpscalerMode
} from '../model/Types';
import { AiTranslateService } from '../services/AiTranslateService';
import { GameStorageService } from '../services/GameStorageService';
import { httpRequestRawBytes } from '../services/HttpUtil';
import { SettingsService } from '../services/SettingsService';
import { InGameOverlay, OverlayPage } from '../overlay/InGameOverlay';
import { VirtualGamepadOverlay } from '../overlay/VirtualGamepadOverlay';
import { AppLockOverlay } from '../components/PrivacyDialog';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubGamePage';
let activeWindowSessionEpoch: number = 0;

export interface GameLaunchParams {
  gameId?: string;
  gameTitle?: string;
  engine?: string;
  workDir?: string;
  gameDir?: string;
  saveDir?: string;
  accentColor?: string;
  argsJson?: string;
  envJson?: string;
  showGamepad?: boolean;
  showModifier?: boolean;
  floatingOverlayEnabled?: boolean;
  virtualGamepadOpacity?: number;
  virtualGamepadScale?: number;
  virtualGamepadAbxySwap?: boolean;
  gamepadConfigJson?: string;
  aiTranslateEnabled?: boolean;
  upscalerMode?: string;
  upscalerStrength?: number;
  upscalerVibrance?: number;
  upscalerGamma?: number;
  fontScale?: number;
  scrollbarScale?: number;
  mixerMaster?: number;
  mixerBgm?: number;
  mixerSe?: number;
  mixerVoice?: number;
  mixerMuteMask?: number;
}

function toUpscalerMode(raw: string): UpscalerMode {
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

function sanitizeFileSegment(raw: string): string {
  let out: string = '';
  for (let i = 0; i < raw.length; i++) {
    const ch: string = raw.charAt(i);
    const code: number = ch.charCodeAt(0);
    const ok: boolean =
      (code >= 48 && code <= 57) ||
      (code >= 65 && code <= 90) ||
      (code >= 97 && code <= 122) ||
      ch === '_' || ch === '-';
    out += ok ? ch : '_';
  }
  return out.length > 0 ? out : 'default';
}

@Entry
@Component
struct GamePage {
  @State gameId: string = '';
  @State gameTitle: string = 'AliceHub';
  @State engine: string = 'xsystem4';
  @State workDir: string = '';
  @State saveDir: string = '';
  @State accentColor: string = '#E14B86';
  @State filesDir: string = '';

  @State panelExpanded: boolean = false;
  @State overlayPage: OverlayPage = 'menu';
  @State showGamepad: boolean = false;
  @State floatingOverlayEnabled: boolean = true;
  @State gamepadOpacity: number = 72;
  @State gamepadScale: number = 100;
  @State gamepadAbxySwap: boolean = false;
  @State gamepadConfigJson: string = '';
  @State showModifier: boolean = true;
  @State aiTranslateEnabled: boolean = false;
  @State ctrlSkipActive: boolean = false;
  @State gameSpeedPct: number = 100;
  @State keepScreenOn: boolean = true;

  @State upscalerMode: string = 'default';
  @State upscalerStrength: number = 80;
  @State upscalerVibrance: number = 0;
  @State upscalerGamma: number = 100;
  @State fontScale: number = 100;
  @State letterSpacingPercent: number = 100;
  @State lineSpacingPercent: number = 100;
  @State overflowGuard: boolean = true;
  @State scrollbarScale: number = 100;
  private activeFontPath: string = '';

  @State mixerMaster: number = 100;
  @State mixerBgm: number = 100;
  @State mixerSe: number = 100;
  @State mixerVoice: number = 100;
  @State mixerMuteMask: number = 0;

  @State showExitConfirm: boolean = false;
  @State showRestartConfirm: boolean = false;
  @State isReorderingMenu: boolean = false;
  @State isExiting: boolean = false;
  @State errorDialogVisible: boolean = false;
  @State errorDialogMessage: string = '';

  @State safeTopVp: number = 0;
  @State safeRightVp: number = 0;
  @State safeBottomVp: number = 0;
  @State safeLeftVp: number = 0;
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_privacy_locked') privacyLocked: boolean = false;

  private parsedArgs: string[] = [];
  private parsedEnv: Record<string, string> = {};
  private hasExplicitArgs: boolean = false;
  private hasExplicitEnv: boolean = false;
  private gameRunning: boolean = false;
  private userRequestedExit: boolean = false;
  private exitInProgress: boolean = false;
  private hasNavigatedBack: boolean = false;
  private pageDisappeared: boolean = false;
  private storageSessionHeld: boolean = false;
  private windowStateRestored: boolean = false;
  private launchRetryTimerId: number = -1;
  private exitWaitTimerId: number = -1;
  private immersiveLandscapeInFlight: boolean = false;
  private windowSessionEpoch: number = 0;
  private activeHttpRequests: Map<number, http.HttpRequest> = new Map<number, http.HttpRequest>();
  private httpBridgeAttached: boolean = false;
  private boundAvoidAreaWindow: window.Window | null = null;
  private avoidAreaChangeHandler: (data: window.AvoidAreaOptions) => void = (_data: window.AvoidAreaOptions) => {
    this.refreshAvoidAreasFromWindow(this.boundAvoidAreaWindow);
  };

  private clearLifecycleTimers(): void {
    if (this.launchRetryTimerId !== -1) {
      clearTimeout(this.launchRetryTimerId);
      this.launchRetryTimerId = -1;
    }
    if (this.exitWaitTimerId !== -1) {
      clearTimeout(this.exitWaitTimerId);
      this.exitWaitTimerId = -1;
    }
  }

  aboutToAppear(): void {
    activeWindowSessionEpoch += 1;
    this.windowSessionEpoch = activeWindowSessionEpoch;
    this.pageDisappeared = false;
    this.hasNavigatedBack = false;
    this.userRequestedExit = false;
    this.exitInProgress = false;
    this.isExiting = false;
    this.windowStateRestored = false;

    const ctx: common.UIAbilityContext | undefined = this.resolveAbilityContext();
    if (ctx !== undefined) {
      this.filesDir = ctx.filesDir;
      SettingsService.getInstance().ensureInit(ctx);
      try {
        alicehub.initBridge(ctx.filesDir, ctx.cacheDir);
      } catch (err) {
        const msg: string = err instanceof Error ? err.message : String(err);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'initBridge warning: %{public}s', msg);
      }
    }

    this.keepScreenOn = SettingsService.getInstance().getGlobalSettings().keepScreenOn;

    this.loadRouterParamsAndSettings();
    this.enterImmersiveLandscape();
    this.launchWhenPreviousSessionStopped(0);
  }

  private launchWhenPreviousSessionStopped(attempt: number): void {
    if (this.pageDisappeared || this.userRequestedExit) {
      return;
    }
    let prevRunning: boolean = false;
    try {
      prevRunning = alicehub.isGameRunning();
    } catch (_err) {
      prevRunning = false;
    }
    if (!prevRunning || attempt >= 80) {
      this.startNativeGame();
      return;
    }
    this.launchRetryTimerId = setTimeout(() => {
      this.launchRetryTimerId = -1;
      this.launchWhenPreviousSessionStopped(attempt + 1);
    }, 50);
  }

  aboutToDisappear(): void {
    this.pageDisappeared = true;
    this.releaseStorageSession();
    this.clearLifecycleTimers();
    this.unbindAvoidAreaListener();
    const alreadyRequestedExit: boolean = this.exitInProgress || this.userRequestedExit;
    if (!alreadyRequestedExit) {
      this.userRequestedExit = true;
      this.exitInProgress = true;
      this.persistRuntimeSettings();
      try {
        AiTranslateService.getInstance().detachFromNativeBridge();
      } catch (_err) {
        // Ignore
      }
      this.detachHttpBackend();
      try {
        if (this.gameRunning || alicehub.isGameRunning()) {
          alicehub.stopGame();
        }
      } catch (err) {
        const msg: string = err instanceof Error ? err.message : String(err);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'stopGame on disappear warning: %{public}s', msg);
      }
      this.clearCtrlSkipOnExit();
      try {
        alicehub.clearVirtualInputs();
      } catch (_err) {
        // Ignore
      }
    }
    this.gameRunning = false;
    this.restoreWindowState();
  }

  onPageShow(): void {
    if (this.exitInProgress || this.userRequestedExit || this.hasNavigatedBack) {
      return;
    }
    try {
      alicehub.notifyBackground(false);
    } catch (_err) {
      // Ignore
    }
    this.keepScreenOn = SettingsService.getInstance().getGlobalSettings().keepScreenOn;
    this.enterImmersiveLandscape();
  }

  onPageHide(): void {
    if (this.exitInProgress || this.userRequestedExit || this.hasNavigatedBack) {
      return;
    }
    this.persistRuntimeSettings();
    try {
      alicehub.notifyBackground(true);
    } catch (_err) {
      // Ignore
    }
  }

  onBackPress(): boolean {
    if (this.privacyLocked) {
      return true;
    }
    if (this.isExiting) {
      return true;
    }
    if (this.errorDialogVisible) {
      this.errorDialogVisible = false;
      this.navigateBackSafely();
      return true;
    }
    if (this.showExitConfirm) {
      this.showExitConfirm = false;
      return true;
    }
    if (this.showRestartConfirm) {
      this.showRestartConfirm = false;
      return true;
    }
    if (this.panelExpanded) {
      if (this.overlayPage !== 'menu') {
        this.overlayPage = 'menu';
        return true;
      }
      if (this.isReorderingMenu) {
        this.isReorderingMenu = false;
        return true;
      }
      this.panelExpanded = false;
      return true;
    }
    // Always allow system back press to reveal the overlay/exit menu even when the floating orb is hidden
    this.panelExpanded = true;
    return true;
  }

  private resolveAbilityContext(): common.UIAbilityContext | undefined {
    const stored: common.UIAbilityContext | undefined =
      AppStorage.get<common.UIAbilityContext>('alicehub_context');
    if (stored !== undefined) {
      return stored;
    }
    try {
      return getContext(this) as common.UIAbilityContext;
    } catch (_err) {
      return undefined;
    }
  }

  private async resolveMainWindow(): Promise<window.Window | null> {
    const stored: window.Window | undefined = AppStorage.get<window.Window>('alicehub_window');
    if (stored !== undefined) {
      return stored;
    }
    const ctx: common.UIAbilityContext | undefined = this.resolveAbilityContext();
    if (ctx === undefined) {
      return null;
    }
    try {
      return await window.getLastWindow(ctx);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'getLastWindow failed: %{public}s', msg);
      return null;
    }
  }

  private refreshAvoidAreasFromWindow(win: window.Window | null): void {
    if (win === null || this.pageDisappeared) {
      return;
    }
    try {
      const winRect: window.Rect = win.getWindowProperties().windowRect;
      const sysArea: window.AvoidArea = win.getWindowAvoidArea(window.AvoidAreaType.TYPE_SYSTEM);
      const cutoutArea: window.AvoidArea = win.getWindowAvoidArea(window.AvoidAreaType.TYPE_CUTOUT);
      const navArea: window.AvoidArea = win.getWindowAvoidArea(window.AvoidAreaType.TYPE_NAVIGATION_INDICATOR);

      const topRect: window.Rect = cutoutArea.topRect;
      const leftRect: window.Rect = cutoutArea.leftRect;
      const rightRect: window.Rect = cutoutArea.rightRect;
      const bottomRect: window.Rect = cutoutArea.bottomRect;

      const cutoutTopPx: number = topRect.height > 0
        ? Math.max(topRect.height, topRect.top + topRect.height)
        : 0;
      const cutoutLeftPx: number = leftRect.width > 0
        ? Math.max(leftRect.width, leftRect.left + leftRect.width)
        : 0;
      const cutoutRightPx: number = rightRect.width > 0
        ? (winRect.width > 0 ? Math.max(rightRect.width, winRect.width - rightRect.left) : rightRect.width)
        : 0;
      const cutoutBottomPx: number = bottomRect.height > 0
        ? (winRect.height > 0 ? Math.max(bottomRect.height, winRect.height - bottomRect.top) : bottomRect.height)
        : 0;

      const topPx: number = Math.max(
        sysArea.visible ? sysArea.topRect.height : 0,
        cutoutTopPx
      );
      const rightPx: number = Math.max(
        sysArea.visible ? sysArea.rightRect.width : 0,
        cutoutRightPx
      );
      const leftPx: number = Math.max(
        sysArea.visible ? sysArea.leftRect.width : 0,
        cutoutLeftPx
      );
      const bottomPx: number = Math.max(
        sysArea.visible ? sysArea.bottomRect.height : 0,
        navArea.visible ? navArea.bottomRect.height : 0,
        cutoutBottomPx
      );

      this.safeTopVp = topPx > 0 ? Math.ceil(px2vp(topPx)) : 0;
      this.safeRightVp = rightPx > 0 ? Math.ceil(px2vp(rightPx)) : 0;
      this.safeLeftVp = leftPx > 0 ? Math.ceil(px2vp(leftPx)) : 0;
      this.safeBottomVp = bottomPx > 0 ? Math.ceil(px2vp(bottomPx)) : 0;
    } catch (_err) {
      // Ignore transient window avoid area query errors during orientation transitions
    }
  }

  private bindAvoidAreaListener(win: window.Window): void {
    if (this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
      return;
    }
    if (this.boundAvoidAreaWindow === win) {
      this.refreshAvoidAreasFromWindow(win);
      return;
    }
    this.unbindAvoidAreaListener();
    this.boundAvoidAreaWindow = win;
    this.refreshAvoidAreasFromWindow(win);
    try {
      win.on('avoidAreaChange', this.avoidAreaChangeHandler);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'avoidAreaChange subscribe warning: %{public}s', msg);
    }
  }

  private unbindAvoidAreaListener(): void {
    if (this.boundAvoidAreaWindow !== null) {
      try {
        this.boundAvoidAreaWindow.off('avoidAreaChange', this.avoidAreaChangeHandler);
      } catch (_err) {
        // Ignore
      }
      this.boundAvoidAreaWindow = null;
    }
  }

  private enterImmersiveLandscape(): void {
    if (this.immersiveLandscapeInFlight || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
      return;
    }
    const epoch: number = this.windowSessionEpoch;
    this.immersiveLandscapeInFlight = true;
    this.resolveMainWindow().then(async (win: window.Window | null) => {
      if (win === null || epoch !== activeWindowSessionEpoch || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
        return;
      }
      this.bindAvoidAreaListener(win);
      try {
        await win.setPreferredOrientation(window.Orientation.AUTO_ROTATION_LANDSCAPE);
        if (epoch !== activeWindowSessionEpoch || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
          return;
        }
        await win.setWindowLayoutFullScreen(true);
        if (epoch !== activeWindowSessionEpoch || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
          return;
        }
        await win.setWindowSystemBarEnable([]);
        if (epoch !== activeWindowSessionEpoch || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
          return;
        }
        await win.setWindowKeepScreenOn(this.keepScreenOn);
        if (epoch !== activeWindowSessionEpoch || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
          return;
        }
        this.refreshAvoidAreasFromWindow(win);
      } catch (err) {
        const msg: string = err instanceof Error ? err.message : String(err);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'enterImmersiveLandscape warning: %{public}s', msg);
      }
    }).catch((_err: Error) => {
      // Ignore
    }).finally(() => {
      this.immersiveLandscapeInFlight = false;
    });
  }

  private restoreWindowState(): void {
    if (this.windowStateRestored) {
      return;
    }
    this.windowStateRestored = true;
    const epoch: number = this.windowSessionEpoch;
    this.resolveMainWindow().then(async (win: window.Window | null) => {
      if (win === null || epoch !== activeWindowSessionEpoch) {
        return;
      }
      try {
        await win.setWindowKeepScreenOn(false);
        if (epoch !== activeWindowSessionEpoch) {
          return;
        }
        await win.setWindowSystemBarEnable(['status', 'navigation']);
        if (epoch !== activeWindowSessionEpoch) {
          return;
        }
        await win.setWindowLayoutFullScreen(false);
        if (epoch !== activeWindowSessionEpoch) {
          return;
        }
        await win.setPreferredOrientation(window.Orientation.AUTO_ROTATION_UNSPECIFIED);
        if (epoch !== activeWindowSessionEpoch) {
          return;
        }
        SettingsService.getInstance().refreshWindowSystemBars();
      } catch (err) {
        const msg: string = err instanceof Error ? err.message : String(err);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'restoreWindowState warning: %{public}s', msg);
      }
    }).catch((_err: Error) => {
      // Ignore
    });
  }

  private updateKeepScreenOn(enabled: boolean): void {
    this.keepScreenOn = enabled;
    const settings: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    settings.keepScreenOn = enabled;
    SettingsService.getInstance().saveGlobalSettings(settings);
    this.applyKeepScreenOn(enabled);
  }

  private applyKeepScreenOn(enabled: boolean): void {
    const epoch: number = this.windowSessionEpoch;
    this.resolveMainWindow().then(async (win: window.Window | null) => {
      if (win === null || epoch !== activeWindowSessionEpoch || this.pageDisappeared || this.exitInProgress || this.hasNavigatedBack) {
        return;
      }
      try {
        await win.setWindowKeepScreenOn(enabled);
      } catch (err) {
        const msg: string = err instanceof Error ? err.message : String(err);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'setWindowKeepScreenOn warning: %{public}s', msg);
      }
    }).catch((_err: Error) => {
      // Ignore
    });
  }

  private loadCustomGamepadConfigJson(): string {
    const normKey: string = this.gameId.trim().toLowerCase();
    if (normKey.length > 0) {
      const stored: string | undefined = AppStorage.get<string>('alicehub_gamepad_config_' + normKey);
      if (stored !== undefined && stored.trim().length > 0) {
        return stored;
      }
      const ctx: common.UIAbilityContext | undefined = this.resolveAbilityContext();
      if (ctx !== undefined) {
        try {
          const store: preferences.Preferences = preferences.getPreferencesSync(ctx, { name: 'alicehub_gamepad_layout' });
          const rawVal: preferences.ValueType = store.getSync('gamepadConfigJson_' + normKey, '');
          if (typeof rawVal === 'string' && rawVal.trim().length > 0) {
            return rawVal;
          }
        } catch (_err) {
          // Ignore preferences read errors
        }
      }
    }
    if (this.filesDir.length > 0 && normKey.length > 0) {
      const path: string = this.filesDir + '/gamepad_layouts/' + sanitizeFileSegment(normKey) + '.json';
      try {
        if (fs.accessSync(path)) {
          const text: string = fs.readTextSync(path);
          if (text.trim().length > 0) {
            return text;
          }
        }
      } catch (_err) {
        // Optional per-game layout file does not exist
      }
    }
    return '';
  }

  private loadRouterParamsAndSettings(): void {
    let rawParams: GameLaunchParams | undefined = undefined;
    try {
      const p: Object = router.getParams();
      if (p !== undefined && p !== null) {
        rawParams = p as GameLaunchParams;
      }
    } catch (_err) {
      rawParams = undefined;
    }

    if (rawParams !== undefined) {
      if (rawParams.gameId !== undefined && rawParams.gameId.length > 0) {
        this.gameId = rawParams.gameId;
      }
      if (rawParams.gameTitle !== undefined && rawParams.gameTitle.length > 0) {
        this.gameTitle = rawParams.gameTitle;
      }
      if (rawParams.engine === 'xsystem4' || rawParams.engine === 'xsystem35' || rawParams.engine === 'system3') {
        this.engine = rawParams.engine;
      }
      if (rawParams.workDir !== undefined && rawParams.workDir.length > 0) {
        this.workDir = rawParams.workDir;
      } else if (rawParams.gameDir !== undefined && rawParams.gameDir.length > 0) {
        this.workDir = rawParams.gameDir;
      }
      if (rawParams.saveDir !== undefined && rawParams.saveDir.length > 0) {
        this.saveDir = rawParams.saveDir;
      }
      if (rawParams.accentColor !== undefined && rawParams.accentColor.length > 0) {
        this.accentColor = rawParams.accentColor;
      }
    }

    // Load persisted per-game settings first as defaults
    if (this.gameId.length > 0) {
      try {
        const saved: PerGameSettings = SettingsService.getInstance().getPerGameSettings(this.gameId);
        this.showGamepad = saved.gamepadOverlayEnabled;
        this.floatingOverlayEnabled = saved.floatingOverlayEnabled;
        this.showModifier = saved.modifierOverlayEnabled;
        this.gamepadOpacity = saved.virtualGamepadOpacity;
        this.gamepadScale = saved.virtualGamepadScale;
        this.gamepadAbxySwap = saved.virtualGamepadAbxySwap;
        this.aiTranslateEnabled = saved.aiTranslateEnabled;
        this.gameSpeedPct = saved.gameSpeedPercent;
        this.upscalerMode = saved.upscaler.mode;
        this.upscalerStrength = saved.upscaler.strength;
        this.upscalerVibrance = saved.upscaler.vibrance;
        this.upscalerGamma = saved.upscaler.gamma;
        const fontAdj: FontAdjustmentEntry = SettingsService.getInstance().getEffectiveFontAdjustments(this.gameId, saved.fontPath);
        this.activeFontPath = saved.fontPath;
        this.fontScale = fontAdj.fontSizePercent;
        this.letterSpacingPercent = fontAdj.letterSpacingPercent;
        this.lineSpacingPercent = fontAdj.lineSpacingPercent;
        this.overflowGuard = fontAdj.overflowGuard;
        this.scrollbarScale = saved.scrollbarScale;
        this.mixerMaster = saved.audioMixer.master;
        this.mixerBgm = saved.audioMixer.bgm;
        this.mixerSe = saved.audioMixer.se;
        this.mixerVoice = saved.audioMixer.voice;
        this.mixerMuteMask = saved.audioMixer.muteMask;
      } catch (_err) {
        // Use built-in defaults
      }
      if (SettingsService.getInstance().hasCustomGamepadLayout(this.gameId)) {
        this.gamepadConfigJson = this.loadCustomGamepadConfigJson();
      } else {
        this.gamepadConfigJson = '';
      }
    }

    // Apply explicit flat router param overrides if supplied
    if (rawParams !== undefined) {
      if (rawParams.showGamepad !== undefined) {
        this.showGamepad = rawParams.showGamepad;
      }
      if (rawParams.floatingOverlayEnabled !== undefined) {
        this.floatingOverlayEnabled = rawParams.floatingOverlayEnabled;
      }
      if (rawParams.virtualGamepadOpacity !== undefined) {
        this.gamepadOpacity = rawParams.virtualGamepadOpacity;
      }
      if (rawParams.virtualGamepadScale !== undefined) {
        this.gamepadScale = rawParams.virtualGamepadScale;
      }
      if (rawParams.virtualGamepadAbxySwap !== undefined) {
        this.gamepadAbxySwap = rawParams.virtualGamepadAbxySwap;
      }
      if (rawParams.gamepadConfigJson !== undefined && rawParams.gamepadConfigJson.trim().length > 0) {
        this.gamepadConfigJson = rawParams.gamepadConfigJson;
      }
      if (rawParams.showModifier !== undefined) {
        this.showModifier = rawParams.showModifier;
      }
      if (rawParams.aiTranslateEnabled !== undefined) {
        this.aiTranslateEnabled = rawParams.aiTranslateEnabled;
      }
      if (rawParams.upscalerMode !== undefined && rawParams.upscalerMode.length > 0) {
        this.upscalerMode = rawParams.upscalerMode;
      }
      if (rawParams.upscalerStrength !== undefined) {
        this.upscalerStrength = rawParams.upscalerStrength;
      }
      if (rawParams.upscalerVibrance !== undefined) {
        this.upscalerVibrance = rawParams.upscalerVibrance;
      }
      if (rawParams.upscalerGamma !== undefined) {
        this.upscalerGamma = rawParams.upscalerGamma;
      }
      if (rawParams.fontScale !== undefined) {
        this.fontScale = rawParams.fontScale;
      }
      if (rawParams.scrollbarScale !== undefined) {
        this.scrollbarScale = rawParams.scrollbarScale;
      }
      if (rawParams.mixerMaster !== undefined) {
        this.mixerMaster = rawParams.mixerMaster;
      }
      if (rawParams.mixerBgm !== undefined) {
        this.mixerBgm = rawParams.mixerBgm;
      }
      if (rawParams.mixerSe !== undefined) {
        this.mixerSe = rawParams.mixerSe;
      }
      if (rawParams.mixerVoice !== undefined) {
        this.mixerVoice = rawParams.mixerVoice;
      }
      if (rawParams.mixerMuteMask !== undefined) {
        this.mixerMuteMask = rawParams.mixerMuteMask;
      }

      this.parsedArgs = [];
      this.hasExplicitArgs = false;
      if (rawParams.argsJson !== undefined && rawParams.argsJson.trim().length > 0) {
        try {
          const arr: string[] = JSON.parse(rawParams.argsJson) as string[];
          if (Array.isArray(arr) && arr.length > 0) {
            for (let i = 0; i < arr.length; i++) {
              this.parsedArgs.push(String(arr[i]));
            }
            this.hasExplicitArgs = true;
          }
        } catch (err) {
          const msg: string = err instanceof Error ? err.message : String(err);
          hilog.warn(LOG_DOMAIN, LOG_TAG, 'argsJson parse failed: %{public}s', msg);
        }
      }

      const envMap: Record<string, string> = {};
      this.hasExplicitEnv = false;
      if (rawParams.envJson !== undefined && rawParams.envJson.trim().length > 0) {
        try {
          const rawEnv: Record<string, string> = JSON.parse(rawParams.envJson) as Record<string, string>;
          const keys: string[] = Object.keys(rawEnv);
          for (let i = 0; i < keys.length; i++) {
            const k: string = keys[i];
            envMap[k] = String(rawEnv[k]);
          }
          this.hasExplicitEnv = keys.length > 0;
        } catch (err) {
          const msg: string = err instanceof Error ? err.message : String(err);
          hilog.warn(LOG_DOMAIN, LOG_TAG, 'envJson parse failed: %{public}s', msg);
        }
      }
      this.parsedEnv = envMap;
    }
  }

  private persistRuntimeSettings(): void {
    if (this.gameId.length === 0) {
      return;
    }
    try {
      const svc: SettingsService = SettingsService.getInstance();
      const next: PerGameSettings = clonePerGameSettings(svc.getPerGameSettings(this.gameId));
      next.gamepadOverlayEnabled = this.showGamepad;
      next.floatingOverlayEnabled = this.floatingOverlayEnabled;
      next.virtualGamepadOpacity = this.gamepadOpacity;
      next.virtualGamepadScale = this.gamepadScale;
      next.virtualGamepadAbxySwap = this.gamepadAbxySwap;
      next.gameSpeedPercent = this.gameSpeedPct;
      next.fontScale = this.fontScale;
      next.letterSpacingPercent = this.letterSpacingPercent;
      next.lineSpacingPercent = this.lineSpacingPercent;
      next.overflowGuard = this.overflowGuard;
      next.scrollbarScale = this.scrollbarScale;
      next.upscaler = {
        mode: toUpscalerMode(this.upscalerMode),
        strength: this.upscalerStrength,
        vibrance: this.upscalerVibrance,
        gamma: this.upscalerGamma
      };
      next.audioMixer = {
        master: this.mixerMaster,
        bgm: this.mixerBgm,
        se: this.mixerSe,
        voice: this.mixerVoice,
        muteMask: this.mixerMuteMask
      };
      svc.savePerGameSettings(this.gameId, next);
      svc.updateFontAdjustments(this.gameId, this.activeFontPath, {
        fontSizePercent: this.fontScale,
        letterSpacingPercent: this.letterSpacingPercent,
        lineSpacingPercent: this.lineSpacingPercent,
        overflowGuard: this.overflowGuard
      });
    } catch (_err) {
      // Best-effort persistence
    }
  }

  private persistAbxySwap(swapped: boolean): void {
    this.gamepadAbxySwap = swapped;
    if (this.gameId.length === 0) {
      return;
    }
    try {
      const svc: SettingsService = SettingsService.getInstance();
      if (svc.hasCustomGamepadLayout(this.gameId)) {
        const layout: GamepadLayoutConfig = svc.getGamepadLayoutConfig(this.gameId);
        layout.abxySwap = swapped;
        this.gamepadConfigJson = svc.saveGamepadLayoutConfig(this.gameId, layout);
      }
      const next: PerGameSettings = clonePerGameSettings(svc.getPerGameSettings(this.gameId));
      next.virtualGamepadAbxySwap = swapped;
      svc.savePerGameSettings(this.gameId, next);
    } catch (_err) {
      // Best-effort persistence
    }
  }

  private applyInitialRuntimeOptions(): void {
    try {
      alicehub.setGameSpeed(this.gameSpeedPct);
      alicehub.setCtrlSkip(false);
      alicehub.setAudioMixer(
        this.mixerMaster,
        this.mixerBgm,
        this.mixerSe,
        this.mixerVoice,
        this.mixerMuteMask
      );
      alicehub.setFontScale(this.fontScale, this.scrollbarScale);
      alicehub.setFontAdjustments(this.letterSpacingPercent, this.lineSpacingPercent, this.overflowGuard);
      alicehub.setUpscaler(
        this.upscalerMode,
        this.upscalerStrength,
        this.upscalerVibrance,
        this.upscalerGamma
      );
      if (this.gamepadConfigJson.length > 0) {
        alicehub.setGamepadConfigJson(this.gamepadConfigJson);
      }
      AiTranslateService.getInstance().attachToNativeBridge(this.aiTranslateEnabled);
      this.attachHttpBackend();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'applyInitialRuntimeOptions warning: %{public}s', msg);
    }
  }

  private attachHttpBackend(): void {
    this.detachHttpBackend();
    if (this.engine !== 'xsystem4') {
      return;
    }
    this.httpBridgeAttached = true;
    try {
      alicehub.setHttpBackend(
        (reqId: number, isPost: boolean, url: string, body: ArrayBuffer | null) => {
          httpRequestRawBytes(url, isPost, body, this.activeHttpRequests, reqId)
            .then((buf: ArrayBuffer | null) => {
              if (!this.httpBridgeAttached) {
                return;
              }
              try {
                alicehub.submitHttpResponse(reqId, buf !== null, buf);
              } catch (_err) {
                // Engine may have exited while request was in flight
              }
            })
            .catch(() => {
              if (!this.httpBridgeAttached) {
                return;
              }
              try {
                alicehub.submitHttpResponse(reqId, false, null);
              } catch (_err) {
                // Ignore
              }
            });
        },
        (reqId: number) => {
          const req: http.HttpRequest | undefined = this.activeHttpRequests.get(reqId);
          if (req !== undefined) {
            this.activeHttpRequests.delete(reqId);
            try {
              req.destroy();
            } catch (_err) {
              // Ignore
            }
          }
        }
      );
    } catch (err) {
      this.httpBridgeAttached = false;
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'setHttpBackend warning: %{public}s', msg);
    }
  }

  private detachHttpBackend(): void {
    this.httpBridgeAttached = false;
    this.activeHttpRequests.forEach((req: http.HttpRequest) => {
      try {
        req.destroy();
      } catch (_err) {
        // Ignore
      }
    });
    this.activeHttpRequests.clear();
    try {
      alicehub.setHttpBackend(null, null);
    } catch (_err) {
      // Ignore
    }
  }

  private buildEffectiveLaunchConfig(): LaunchConfig {
    if (this.hasExplicitArgs) {
      const envCopy: Record<string, string> = {};
      const keys: string[] = Object.keys(this.parsedEnv);
      for (let i = 0; i < keys.length; i++) {
        envCopy[keys[i]] = this.parsedEnv[keys[i]];
      }
      if (this.upscalerMode !== 'default' && envCopy['ALICEHUB_UPSCALER'] === undefined) {
        envCopy['ALICEHUB_UPSCALER'] = this.upscalerMode;
        envCopy['ALICEHUB_UPSCALER_STRENGTH'] = this.upscalerStrength.toString();
        envCopy['ALICEHUB_UPSCALER_VIBRANCE'] = this.upscalerVibrance.toString();
        envCopy['ALICEHUB_UPSCALER_GAMMA'] = this.upscalerGamma.toString();
      }
      envCopy['SDL_VIDEO_ALLOW_SCREENSAVER'] = this.keepScreenOn ? '0' : '1';
      return {
        engine: this.engine,
        args: this.parsedArgs,
        env: envCopy,
        workDir: this.workDir
      };
    }

    const bundle: EngineLaunchBundle = GameStorageService.getInstance().buildLaunchConfig(
      this.gameId.length > 0 ? this.gameId : 'game',
      this.workDir
    );
    this.engine = bundle.engine;
    this.saveDir = bundle.saveDir;

    const env: Record<string, string> = bundle.launchConfig.env !== undefined ? bundle.launchConfig.env : {};
    if (this.hasExplicitEnv) {
      const keys: string[] = Object.keys(this.parsedEnv);
      for (let i = 0; i < keys.length; i++) {
        env[keys[i]] = this.parsedEnv[keys[i]];
      }
    }
    env['SDL_VIDEO_ALLOW_SCREENSAVER'] = this.keepScreenOn ? '0' : '1';
    bundle.launchConfig.env = env;
    return bundle.launchConfig;
  }

  private acquireStorageSession(): void {
    if (!this.storageSessionHeld) {
      this.storageSessionHeld = true;
      GameStorageService.getInstance().beginGameSession();
    }
  }

  private releaseStorageSession(): void {
    if (this.storageSessionHeld) {
      this.storageSessionHeld = false;
      GameStorageService.getInstance().endGameSession();
    }
  }

  private startNativeGame(): void {
    if (this.workDir.length === 0) {
      this.handleLaunchFailure('缺少游戏目录参数，无法启动引擎。');
      return;
    }

    const storage: GameStorageService = GameStorageService.getInstance();
    if (!storage.isStoragePreparationInFlight()) {
      this.startNativeGameNow();
      return;
    }

    storage.waitForPendingStorageReady()
      .then(() => {
        if (this.pageDisappeared || this.userRequestedExit) {
          return;
        }
        this.startNativeGameNow();
      })
      .catch(() => {
        if (this.pageDisappeared || this.userRequestedExit) {
          return;
        }
        this.startNativeGameNow();
      });
  }

  private startNativeGameNow(): void {
    if (this.pageDisappeared || this.userRequestedExit) {
      return;
    }

    this.acquireStorageSession();

    let config: LaunchConfig;
    try {
      config = this.buildEffectiveLaunchConfig();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      this.handleLaunchFailure(`构造启动配置失败：${msg}`);
      return;
    }

    this.applyInitialRuntimeOptions();

    try {
      const started: boolean = alicehub.launchGame(config, (exitCode: number, errorMessage: string) => {
        this.handleGameExited(exitCode, errorMessage);
      });
      if (!started) {
        this.handleLaunchFailure('原生引擎未能启动，请检查游戏文件是否完整。');
        return;
      }
      this.gameRunning = true;
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'launchGame threw error: %{public}s', msg);
      this.handleLaunchFailure(`启动引擎异常：${msg}`);
    }
  }

  private handleLaunchFailure(message: string): void {
    this.gameRunning = false;
    this.detachHttpBackend();
    this.releaseStorageSession();
    try {
      promptAction.showToast({ message: message, duration: 2800 });
    } catch (_err) {
      // Ignore
    }
    this.errorDialogMessage = message;
    this.errorDialogVisible = true;
  }

  private handleGameExited(exitCode: number, errorMessage: string): void {
    this.gameRunning = false;
    this.detachHttpBackend();
    this.releaseStorageSession();
    if (this.pageDisappeared) {
      return;
    }
    if (!this.userRequestedExit) {
      this.persistRuntimeSettings();
    }
    if (!this.userRequestedExit && exitCode !== 0) {
      this.isExiting = false;
      const detail: string = errorMessage.trim().length > 0
        ? errorMessage.trim()
        : `游戏进程异常退出（退出码 ${exitCode}）`;
      try {
        promptAction.showToast({ message: detail, duration: 3000 });
      } catch (_err) {
        // Ignore
      }
      this.errorDialogMessage = detail;
      this.errorDialogVisible = true;
      return;
    }
    this.navigateBackSafely();
  }

  private clearCtrlSkipOnExit(): void {
    this.ctrlSkipActive = false;
    try {
      alicehub.setCtrlSkip(false);
    } catch (_err) {
      // Ignore during teardown
    }
  }

  private requestExitGame(): void {
    if (this.exitInProgress) {
      return;
    }
    this.exitInProgress = true;
    this.userRequestedExit = true;
    this.isExiting = true;
    this.clearLifecycleTimers();
    this.persistRuntimeSettings();
    try {
      AiTranslateService.getInstance().detachFromNativeBridge();
    } catch (_err) {
      // Ignore
    }
    this.detachHttpBackend();
    let wasRunning: boolean = false;
    try {
      if (this.gameRunning || alicehub.isGameRunning()) {
        wasRunning = true;
        alicehub.stopGame();
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'requestExitGame stopGame warning: %{public}s', msg);
    }
    this.clearCtrlSkipOnExit();
    try {
      alicehub.clearVirtualInputs();
    } catch (_err) {
      // Ignore
    }
    this.gameRunning = false;
    if (!wasRunning) {
      this.navigateBackSafely();
      return;
    }
    this.waitExitBeforeNavigateBack(0);
  }

  private waitExitBeforeNavigateBack(attempt: number): void {
    if (this.hasNavigatedBack || this.pageDisappeared) {
      return;
    }
    let stillRunning: boolean = false;
    try {
      stillRunning = alicehub.isGameRunning();
    } catch (_err) {
      stillRunning = false;
    }
    // Wait up to 5 seconds (100 * 50ms) so heavy System 4 teardown completes
    // cleanly before unmounting XComponent and popping back to GameDetailPage.
    if (!stillRunning || attempt >= 100) {
      this.navigateBackSafely();
      return;
    }
    this.exitWaitTimerId = setTimeout(() => {
      this.exitWaitTimerId = -1;
      this.waitExitBeforeNavigateBack(attempt + 1);
    }, 50);
  }

  private navigateBackSafely(): void {
    if (this.hasNavigatedBack || this.pageDisappeared) {
      return;
    }
    this.clearLifecycleTimers();
    this.hasNavigatedBack = true;
    this.restoreWindowState();
    try {
      router.back();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'router.back warning: %{public}s', msg);
    }
  }

  build() {
    Stack() {
      // Native SDL3 OpenGLES surface
      XComponent({
        id: 'SDL_XComponent',
        type: XComponentType.SURFACE,
        libraryname: 'SDL3'
      })
        .width('100%')
        .height('100%')
        .focusable(true)
        .defaultFocus(true)

      // Toggleable virtual gamepad overlay with custom opacity, scale, and layout support.
      // Keep mounted while menus/dialogs are open so active Ctrl-skip is preserved.
      if (this.showGamepad) {
        VirtualGamepadOverlay({
          ctrlSkipActive: $ctrlSkipActive,
          abxySwap: $gamepadAbxySwap,
          gamepadOpacity: this.gamepadOpacity,
          gamepadScale: this.gamepadScale,
          layoutJson: this.gamepadConfigJson,
          temporarilyHidden: this.panelExpanded || this.showExitConfirm || this.showRestartConfirm || this.errorDialogVisible || this.isExiting,
          exiting: this.isExiting,
          onOpenMenu: () => {
            this.panelExpanded = true;
          },
          onAbxySwapChanged: (swapped: boolean) => {
            this.persistAbxySwap(swapped);
          }
        })
      }

      // Draggable floating orb (honoring floatingOverlayEnabled) and in-game dialogs
      InGameOverlay({
        gameId: this.gameId,
        gameTitle: this.gameTitle,
        engine: this.engine,
        filesDir: this.filesDir,
        accentColor: this.accentColor,
        showModifierEntry: this.showModifier,
        showFloatingOrb: this.floatingOverlayEnabled && !this.isExiting,
        keepScreenOn: this.keepScreenOn,
        safeTopVp: this.safeTopVp,
        safeRightVp: this.safeRightVp,
        safeBottomVp: this.safeBottomVp,
        safeLeftVp: this.safeLeftVp,
        panelExpanded: $panelExpanded,
        overlayPage: $overlayPage,
        showGamepad: $showGamepad,
        ctrlSkipActive: $ctrlSkipActive,
        gameSpeedPct: $gameSpeedPct,
        upscalerMode: $upscalerMode,
        upscalerStrength: $upscalerStrength,
        upscalerVibrance: $upscalerVibrance,
        upscalerGamma: $upscalerGamma,
        fontScale: $fontScale,
        letterSpacingPercent: $letterSpacingPercent,
        lineSpacingPercent: $lineSpacingPercent,
        overflowGuard: $overflowGuard,
        mixerMaster: $mixerMaster,
        mixerBgm: $mixerBgm,
        mixerSe: $mixerSe,
        mixerVoice: $mixerVoice,
        mixerMuteMask: $mixerMuteMask,
        showExitConfirm: $showExitConfirm,
        showRestartConfirm: $showRestartConfirm,
        isReorderingMenu: $isReorderingMenu,
        onFloatingOrbChanged: (enabled: boolean) => {
          this.floatingOverlayEnabled = enabled;
        },
        onKeepScreenOnChanged: (enabled: boolean) => {
          this.updateKeepScreenOn(enabled);
        },
        onRequestExit: () => {
          this.requestExitGame();
        }
      })

      // Clean dark scrim while native engine finishes teardown
      if (this.isExiting && !this.errorDialogVisible) {
        Column({ space: 12 }) {
          LoadingProgress()
            .width(34)
            .height(34)
            .color('#E4E8F5')

          Text('正在退出游戏...')
            .fontSize(13)
            .fontColor('#D6DCF0')
        }
        .width('100%')
        .height('100%')
        .justifyContent(FlexAlign.Center)
        .alignItems(HorizontalAlign.Center)
        .backgroundColor('#D9000000')
        .hitTestBehavior(HitTestMode.Default)
        .onClick(() => {})
      }

      // Non-zero exit / launch error alert dialog
      if (this.errorDialogVisible) {
        Column() {
          Column({ space: 14 }) {
            Text('引擎退出提示')
              .fontSize(16)
              .fontWeight(FontWeight.Bold)
              .fontColor('#FF9C92')

            Text(this.errorDialogMessage)
              .fontSize(13)
              .fontColor('#D6DCF0')
              .lineHeight(20)

            Button('返回游戏详情')
              .type(ButtonType.Capsule)
              .width('100%')
              .height(38)
              .fontSize(13)
              .fontWeight(FontWeight.Bold)
              .fontColor(contrastOnColor(this.accentColor))
              .backgroundColor(this.accentColor)
              .onClick(() => {
                this.errorDialogVisible = false;
                this.navigateBackSafely();
              })
          }
          .width(340)
          .constraintSize({ maxWidth: '88%' })
          .padding(20)
          .backgroundColor('#F21A1E29')
          .borderRadius(20)
          .border({ width: 1, color: '#55FF9C92' })
        }
        .width('100%')
        .height('100%')
        .justifyContent(FlexAlign.Center)
        .alignItems(HorizontalAlign.Center)
        .backgroundColor('#B3000000')
        .hitTestBehavior(HitTestMode.Default)
        .onClick(() => {})
      }

      if (this.privacyLocked) {
        AppLockOverlay({
          themePalette: resolveActivePalette(
            this.colorMode,
            this.themeMode,
            this.colorPalette,
            this.customPaletteColor
          )
        })
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#000000')
  }
}
