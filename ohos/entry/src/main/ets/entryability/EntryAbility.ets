import { AbilityConstant, abilityAccessCtrl, common, Configuration, ConfigurationConstant, UIAbility, Want } from '@kit.AbilityKit';
import { BusinessError } from '@kit.BasicServicesKit';
import { window } from '@kit.ArkUI';
import { i18n } from '@kit.LocalizationKit';
import { inputMethod } from '@kit.IMEKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import pointer from '@ohos.multimodalInput.pointer';
import sdl from 'libSDL3.so';
import alicehub from 'libalicehub_ohos.so';
import { SettingsService } from '../services/SettingsService';
import { PrivacyService } from '../services/PrivacyService';
import { CatalogService } from '../services/CatalogService';
import { IconCacheService } from '../services/IconCacheService';
import { resolveActivePalette, ThemePalette } from '../model/Theme';
import { GlobalSettings } from '../model/Types';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubEntryAbility';

class SdlPointerBridge {
  setPointerVisibleSync(visible: boolean): void {
    try {
      pointer.setPointerVisibleSync(visible);
    } catch (_err) {
      // Ignore on touch-only devices where pointer visibility is unsupported
    }
  }
}

export default class EntryAbility extends UIAbility {
  private mainWindow: window.Window | null = null;

  onCreate(_want: Want, _launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'EntryAbility onCreate');
    AppStorage.setOrCreate<common.UIAbilityContext>('alicehub_context', this.context);
    AppStorage.setOrCreate<boolean>('alicehub_app_foreground', true);
    const initialMode: number = this.context.config.colorMode ?? ConfigurationConstant.ColorMode.COLOR_MODE_NOT_SET;
    AppStorage.setOrCreate<number>('alicehub_color_mode', initialMode);
    SettingsService.getInstance().ensureInit(this.context);
    PrivacyService.getInstance().initializeOnLaunch();

    try {
      sdl.provideArkTSObjects(
        this,
        abilityAccessCtrl.createAtManager(),
        i18n.System,
        new SdlPointerBridge(),
        inputMethod.getController(),
        false
      );
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'sdl.provideArkTSObjects failed: %{public}s', msg);
    }

    try {
      const ok: boolean = alicehub.initBridge(this.context.filesDir, this.context.cacheDir);
      hilog.info(LOG_DOMAIN, LOG_TAG, 'alicehub.initBridge => %{public}s', ok ? 'ok' : 'false');
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'alicehub.initBridge failed: %{public}s', msg);
    }
  }

  private bindMainWindow(win: window.Window): void {
    this.mainWindow = win;
    AppStorage.setOrCreate<window.Window>('alicehub_window', win);
    try {
      sdl.setMainWindow(win);
    } catch (sdlErr) {
      const msg: string = sdlErr instanceof Error ? sdlErr.message : String(sdlErr);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'sdl.setMainWindow failed: %{public}s', msg);
    }
    const mode: number = this.context.config.colorMode ?? ConfigurationConstant.ColorMode.COLOR_MODE_NOT_SET;
    this.applySystemBarStyle(win, mode);
    PrivacyService.getInstance().applySecureScreen(win);
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'EntryAbility onWindowStageCreate');
    let boundSync: boolean = false;
    try {
      const syncWin: window.Window = windowStage.getMainWindowSync();
      this.bindMainWindow(syncWin);
      boundSync = true;
    } catch (_syncErr) {
      boundSync = false;
    }

    if (!boundSync) {
      windowStage.getMainWindow((err: BusinessError, win: window.Window) => {
        if (err !== undefined && err !== null && err.code !== 0) {
          hilog.error(LOG_DOMAIN, LOG_TAG, 'getMainWindow failed: %{public}d %{public}s', err.code, err.message);
        } else {
          this.bindMainWindow(win);
        }
      });
    }

    windowStage.loadContent('pages/Index', (err: BusinessError) => {
      if (err !== undefined && err !== null && err.code !== 0) {
        hilog.error(LOG_DOMAIN, LOG_TAG, 'loadContent pages/Index failed: %{public}d %{public}s', err.code, err.message);
        return;
      }
      hilog.info(LOG_DOMAIN, LOG_TAG, 'Loaded pages/Index');
    });
  }

  onWindowStageDestroy(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'EntryAbility onWindowStageDestroy');
    this.mainWindow = null;
    try {
      sdl.setMainWindow(null);
    } catch (_err) {
      // Ignore during teardown
    }
  }

  onForeground(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'EntryAbility onForeground');
    AppStorage.setOrCreate<boolean>('alicehub_app_foreground', true);
    PrivacyService.getInstance().onAppForeground();
    try {
      CatalogService.getInstance().notifyIconViewsVisible();
    } catch (_err) {
      // Ignore
    }
    try {
      sdl.onForeground();
    } catch (_err) {
      // Ignore
    }
    try {
      alicehub.notifyBackground(false);
    } catch (_err) {
      // Ignore
    }
  }

  onBackground(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'EntryAbility onBackground');
    AppStorage.setOrCreate<boolean>('alicehub_app_foreground', false);
    PrivacyService.getInstance().onAppBackground();
    try {
      sdl.onBackground();
    } catch (_err) {
      // Ignore
    }
    try {
      alicehub.notifyBackground(true);
    } catch (_err) {
      // Ignore
    }
  }

  onDestroy(): void {
    hilog.info(LOG_DOMAIN, LOG_TAG, 'EntryAbility onDestroy');
    try {
      IconCacheService.getInstance().releaseAll();
    } catch (_err) {
      // Ignore
    }
    try {
      CatalogService.getInstance().releaseIconCache();
    } catch (_err) {
      // Ignore
    }
    try {
      sdl.onDestroy();
    } catch (_err) {
      // Ignore
    }
  }

  onMemoryLevel(level: AbilityConstant.MemoryLevel): void {
    try {
      IconCacheService.getInstance().releaseAll();
    } catch (_err) {
      // Ignore
    }
    try {
      CatalogService.getInstance().releaseIconCache();
    } catch (_err) {
      // Ignore
    }
    try {
      sdl.onMemoryLevel(level as number);
    } catch (_err) {
      // Ignore
    }
  }

  onConfigurationUpdate(newConfig: Configuration): void {
    const mode: number = newConfig.colorMode ?? ConfigurationConstant.ColorMode.COLOR_MODE_NOT_SET;
    AppStorage.setOrCreate<number>('alicehub_color_mode', mode);
    if (this.mainWindow !== null) {
      this.applySystemBarStyle(this.mainWindow, mode);
    }
    try {
      sdl.onConfigurationUpdate(newConfig);
    } catch (_err) {
      // Ignore
    }
  }

  private applySystemBarStyle(win: window.Window, colorMode: number): void {
    SettingsService.getInstance().ensureInit(this.context);
    const settings: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    const palette: ThemePalette = resolveActivePalette(
      colorMode,
      settings.themeMode,
      settings.colorPalette,
      settings.customPaletteColor
    );
    try {
      win.setWindowBackgroundColor(palette.background);
    } catch (_bgErr) {
      // Ignore if window is not yet ready for background updates
    }
    const props: window.SystemBarProperties = {
      statusBarColor: palette.background,
      statusBarContentColor: palette.isDark ? '#ECEEF4' : '#171A21',
      navigationBarColor: palette.background,
      navigationBarContentColor: palette.isDark ? '#ECEEF4' : '#171A21'
    };
    try {
      win.setWindowSystemBarProperties(props).catch((err: Error) => {
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'setWindowSystemBarProperties warning: %{public}s', err.message);
      });
    } catch (syncErr) {
      const msg: string = syncErr instanceof Error ? syncErr.message : String(syncErr);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'setWindowSystemBarProperties sync warning: %{public}s', msg);
    }
  }
}
