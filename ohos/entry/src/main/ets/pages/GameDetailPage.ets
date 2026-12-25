import { promptAction, router } from '@kit.ArkUI';
import {
  AllCgSaveManifest,
  AllCgSavePack,
  CancelToken,
  CatalogGame,
  clonePerGameSettings,
  createDefaultPerGameSettings,
  engineDisplayLabel,
  FontAdjustmentEntry,
  FontFileEntry,
  GameDetailParams,
  GameEngine,
  GamePageParams,
  InstalledGameInfo,
  InstalledModInfo,
  InstalledUncensoredInfo,
  ModReleaseEntry,
  OfficialStoreLink,
  OnlineGameManifest,
  PerGameSettings,
  SaveFileEntry,
  TextEncoding,
  TransferProgress,
  UncensoredPatchManifest,
  UpscalerConfig,
  upscalerLabel
} from '../model/Types';
import {
  accentCardWashStart,
  accentOnSurface,
  blendRgb,
  ChipTone,
  contrastOnColor,
  formatBytes,
  formatRgbHex,
  parseHexColor,
  resolveActivePalette,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import { CatalogService } from '../services/CatalogService';
import { GameStorageService } from '../services/GameStorageService';
import { SettingsService } from '../services/SettingsService';
import { OnlineInstallerService } from '../services/OnlineInstallerService';
import {
  createEmptyRance10UidState,
  ModAndPatchService,
  Rance10UidState
} from '../services/ModAndPatchService';
import { AllCgSaveService } from '../services/AllCgSaveService';
import { SaveManagerService } from '../services/SaveManagerService';
import { WebDavService, WebDavSyncSummary } from '../services/WebDavService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { gameIconPadding, GameIconView } from '../components/GameIconView';
import { DisclaimerDialog } from '../components/DisclaimerDialog';
import { OfficialStoreDialog } from '../components/OfficialStoreSheet';
import {
  AndroidTopBar,
  ActionRowItem,
  CardDivider,
  StatusChip,
  ToggleRowItem,
  TonalIconBox,
  TouchGuideDialog
} from '../components/AndroidUiKit';
import { ModManagerSheet } from '../components/ModManagerSheet';
import { SaveManagerSheet } from '../components/SaveManagerSheet';
import { UpscalingSheet } from '../components/UpscalingSheet';
import { FontSettingsSheet } from '../components/FontSettingsSheet';
import { AiTranslateSheet } from '../components/AiTranslateSheet';
import { GamepadSettingsSheet } from '../components/GamepadSettingsSheet';
import { Rance10SaveEditorSheet } from '../components/Rance10SaveEditorSheet';
import { WebDavSettingsSheet } from '../components/WebDavSettingsSheet';
import { AppLockOverlay } from '../components/PrivacyDialog';

interface EncodingOption {
  key: TextEncoding;
  shortLabel: string;
  label: string;
  subtitle: string;
}

const ENCODING_OPTIONS: EncodingOption[] = [
  { key: 'auto', shortLabel: '自动', label: '自动', subtitle: '根据游戏语言与文件特征自动选择编码' },
  { key: 'sjis', shortLabel: 'Shift-JIS', label: 'Shift-JIS', subtitle: '日文原版与生肉作品推荐' },
  { key: 'gbk', shortLabel: 'GBK', label: 'GBK', subtitle: '常见简体中文汉化补丁与 MOD 推荐' },
  { key: 'utf8', shortLabel: 'UTF-8', label: 'UTF-8', subtitle: '部分现代移植版或自定义 UTF-8 补丁使用' }
];

const SPEED_QUICK_PRESETS: number[] = [100, 150, 200, 300];

@Entry
@Component
struct GameDetailPage {
  @State private screenInset: number = 16;
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_privacy_locked') privacyLocked: boolean = false;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_settings_rev') @Watch('onSettingsRevChange') settingsRev: number = 0;

  @State private gameId: string = '';
  @State private requestedDirName: string = '';
  @State private onlineInstallEnabled: boolean = false;
  @State private catalog: CatalogGame | null = null;
  @State private installed: InstalledGameInfo | null = null;
  @State private instances: InstalledGameInfo[] = [];
  @State private gameSettings: PerGameSettings = createDefaultPerGameSettings();
  @State private installedMod: InstalledModInfo | null = null;
  @State private canRestoreVanilla: boolean = false;
  @State private rance10Uid: Rance10UidState = createEmptyRance10UidState();
  @State private installedUncensored: InstalledUncensoredInfo | null = null;
  @State private customFonts: FontFileEntry[] = [];
  @State private saves: SaveFileEntry[] = [];

  @State private modReleases: ModReleaseEntry[] = [];
  @State private loadingMods: boolean = false;

  @State private operation: 'idle' | 'install' | 'other' = 'idle';
  @State private busyTitle: string = '';
  @State private busyMessage: string = '';
  @State private busyPercent: number = 0;
  @State private busyBytesInfo: string = '';
  @State private hasCancelToken: boolean = false;

  // Active secondary full-screen sheet: '' | 'mod' | 'save' | 'upscaling' | 'font' | 'ai' | 'gamepad'
  @State private activeSheet: string = '';

  // Active modal dialogs
  @State private showInstanceDialog: boolean = false;
  @State private showEncodingDialog: boolean = false;
  @State private showLocalInstallDialog: boolean = false;
  @State private showUncensoredDialog: boolean = false;
  @State private showModifierDialog: boolean = false;
  @State private instanceSizes: Record<string, number> = {};

  private activeCancelToken: CancelToken | null = null;
  private disclaimerController: CustomDialogController | null = null;
  private storeController: CustomDialogController | null = null;
  private touchGuideController: CustomDialogController | null = null;
  private pageDisappeared: boolean = false;
  private launchingGame: boolean = false;
  private sizeLoadToken: number = 0;

  private palette(): ThemePalette {
    return resolveActivePalette(
      this.colorMode,
      this.themeMode,
      this.colorPalette,
      this.customPaletteColor
    );
  }

  private rawGameAccent(): string {
    return this.catalog !== null ? this.catalog.accentColor : this.palette().accent;
  }

  private tunedGameAccent(): string {
    return accentOnSurface(this.rawGameAccent(), this.palette());
  }

  private playButtonBg(): string {
    const tuned: string = this.tunedGameAccent();
    if (this.installed !== null) {
      return tuned;
    }
    return formatRgbHex(
      blendRgb(
        parseHexColor(this.palette().surface, this.palette().isDark ? '#181B21' : '#FFFFFF'),
        parseHexColor(tuned, '#3F51B5'),
        0.85
      )
    );
  }

  private displayTitle(): string {
    if (this.catalog !== null) {
      const base: string = CatalogService.getInstance().getLocalizedTitle(this.catalog);
      if (this.installed !== null &&
        this.installed.dirName.toLowerCase() !== this.catalog.defaultDirName.toLowerCase()) {
        return base + ' (' + this.installed.dirName + ')';
      }
      return base;
    }
    if (this.installed !== null) {
      return this.installed.displayName;
    }
    return this.gameId.length > 0 ? this.gameId : '游戏详情';
  }

  private resolvedEngine(): GameEngine {
    if (this.installed !== null) {
      return this.installed.engine;
    }
    if (this.catalog !== null) {
      return this.catalog.engine;
    }
    return 'xsystem4';
  }

  private settingsKey(): string {
    if (this.installed !== null) {
      return this.installed.id;
    }
    if (this.catalog !== null) {
      return this.catalog.id;
    }
    return this.gameId;
  }

  private effectiveSaveDir(): string {
    if (this.installed !== null) {
      return this.installed.saveDir;
    }
    const id: string = this.catalog !== null ? this.catalog.id : this.gameId;
    return GameStorageService.getInstance().getSaveDirForGame(id.length > 0 ? id : 'default');
  }

  private supportsOnlineBase(): boolean {
    return this.catalog !== null && this.catalog.supportsOnlineBaseInstall;
  }

  private supportsAnyMod(): boolean {
    return this.catalog !== null ? (this.catalog.supportsOnlineMod || this.catalog.supportsLocalMod) : true;
  }

  private engineChipTone(): ChipTone {
    const eng: GameEngine = this.resolvedEngine();
    if (eng === 'xsystem35') {
      return 'engineS35';
    }
    if (eng === 'system3') {
      return 'engineS13';
    }
    return 'engineS4';
  }

  private shouldShowInstanceRow(): boolean {
    if (this.installed === null) {
      return false;
    }
    if (this.instances.length > 1) {
      return true;
    }
    return this.catalog !== null && (this.catalog.isRance10 || this.catalog.id === 'sengokurance');
  }

  private shortEncodingLabel(enc: TextEncoding): string {
    for (let i = 0; i < ENCODING_OPTIONS.length; i++) {
      if (ENCODING_OPTIONS[i].key === enc) {
        return ENCODING_OPTIONS[i].shortLabel;
      }
    }
    return '自动';
  }

  private upscalingRowValue(): string {
    if (this.gameSettings.upscaler.mode === 'default') {
      return '关闭';
    }
    const name: string = upscalerLabel(this.gameSettings.upscaler.mode);
    if (this.gameSettings.upscaler.mode === 'nearest') {
      return name;
    }
    const pct: number = Math.max(0, Math.min(200, this.gameSettings.upscaler.strength));
    return name + ' ' + pct.toString() + '%';
  }

  private fontRowValue(): string {
    const adj: FontAdjustmentEntry = SettingsService.getInstance().getEffectiveFontAdjustments(
      this.settingsKey(),
      this.gameSettings.fontPath
    );
    const base: string = adj.fontSizePercent.toString() + '%';
    if (this.gameSettings.fontName.length > 0) {
      return base + ' · ' + this.gameSettings.fontName;
    }
    return base;
  }

  private effectiveFontAdj(): FontAdjustmentEntry {
    return SettingsService.getInstance().getEffectiveFontAdjustments(
      this.settingsKey(),
      this.gameSettings.fontPath
    );
  }

  private isRance10Game(): boolean {
    if (this.catalog !== null && this.catalog.isRance10) {
      return true;
    }
    const key: string = this.settingsKey().toLowerCase();
    return key === 'rance10' || key.includes('rance10') || key.includes('rance 10');
  }

  private modifierRowValue(): string {
    const isSystem3: boolean = this.resolvedEngine() === 'system3';
    const speedSuffix: string = isSystem3
      ? ''
      : ' · ' + (this.gameSettings.gameSpeedPercent / 100.0).toFixed(1) + 'x';
    if (this.gameSettings.floatingOverlayEnabled && this.gameSettings.modifierOverlayEnabled) {
      return '悬浮球与修改器开' + speedSuffix;
    }
    if (this.gameSettings.floatingOverlayEnabled) {
      return '悬浮球开' + speedSuffix;
    }
    if (this.gameSettings.modifierOverlayEnabled) {
      return '修改器开' + speedSuffix;
    }
    return '已关闭' + speedSuffix;
  }

  private displaySizeFor(inst: InstalledGameInfo): string {
    const computed: number | undefined = this.instanceSizes[inst.dirPath];
    const bytes: number = computed !== undefined ? computed : inst.sizeBytes;
    return bytes > 0 ? formatBytes(bytes) : '计算中…';
  }

  private refreshInstalledSizesAsync(targets: InstalledGameInfo[]): void {
    const token: number = ++this.sizeLoadToken;
    if (targets.length === 0) {
      this.instanceSizes = {};
      return;
    }
    const loadAll = async (): Promise<void> => {
      const storage: GameStorageService = GameStorageService.getInstance();
      const nextMap: Record<string, number> = {};
      for (let i = 0; i < targets.length; i++) {
        if (this.pageDisappeared || token !== this.sizeLoadToken) {
          return;
        }
        const dirPath: string = targets[i].dirPath;
        try {
          nextMap[dirPath] = await storage.getGameSizeBytesAsync(dirPath);
        } catch (_e) {
          nextMap[dirPath] = 0;
        }
      }
      if (!this.pageDisappeared && token === this.sizeLoadToken) {
        this.instanceSizes = nextMap;
      }
    };
    loadAll().catch((_err: Error) => {
      // Ignore background size estimation failure
    });
  }

  private audioMixerSummary(): string {
    return '主 ' + this.gameSettings.audioMixer.master.toString() + '% · BGM ' +
      this.gameSettings.audioMixer.bgm.toString() + '% · SE ' +
      this.gameSettings.audioMixer.se.toString() + '% · 语音 ' +
      this.gameSettings.audioMixer.voice.toString() + '%';
  }

  private get busy(): boolean {
    return this.operation !== 'idle';
  }

  aboutToAppear(): void {
    this.pageDisappeared = false;
    const rawParams: Object | undefined = router.getParams();
    if (rawParams !== undefined && rawParams !== null) {
      const p: GameDetailParams = rawParams as GameDetailParams;
      this.gameId = p.gameId !== undefined ? p.gameId : '';
      this.requestedDirName = p.dirName !== undefined ? p.dirName : '';
    }
    this.reloadState();
  }

  onPageShow(): void {
    CatalogService.getInstance().notifyIconViewsVisible();
    this.reloadState();
  }

  private onSettingsRevChange(): void {
    this.onlineInstallEnabled = SettingsService.getInstance().getGlobalSettings().onlineInstallEnabled;
  }

  aboutToDisappear(): void {
    this.pageDisappeared = true;
    this.sizeLoadToken++;
    if (this.activeCancelToken !== null) {
      this.activeCancelToken.cancel();
      this.activeCancelToken = null;
      this.hasCancelToken = false;
    }
  }

  onBackPress(): boolean {
    if (this.privacyLocked) {
      return true;
    }
    if (this.showModifierDialog) {
      this.showModifierDialog = false;
      return true;
    }
    if (this.showUncensoredDialog) {
      this.showUncensoredDialog = false;
      return true;
    }
    if (this.showLocalInstallDialog) {
      this.showLocalInstallDialog = false;
      return true;
    }
    if (this.showEncodingDialog) {
      this.showEncodingDialog = false;
      return true;
    }
    if (this.showInstanceDialog) {
      this.showInstanceDialog = false;
      return true;
    }
    if (this.activeSheet.length > 0) {
      this.activeSheet = '';
      this.reloadState();
      return true;
    }
    if (this.busy) {
      if (this.activeCancelToken !== null) {
        this.cancelCurrentTransfer();
        promptAction.showToast({ message: '正在取消当前任务，请稍候…' });
      } else {
        promptAction.showToast({ message: '正在执行文件操作，请等待完成' });
      }
      return true;
    }
    return false;
  }

  private reloadState(): void {
    this.onlineInstallEnabled = SettingsService.getInstance().getGlobalSettings().onlineInstallEnabled;
    const catSvc: CatalogService = CatalogService.getInstance();
    catSvc.loadCatalog();
    let cat: CatalogGame | null = this.gameId.length > 0 ? catSvc.findById(this.gameId) : null;

    let allInstalled: InstalledGameInfo[] = [];
    try {
      allInstalled = GameStorageService.getInstance().scanInstalledGames();
    } catch (_e) {
      allInstalled = [];
    }

    let inst: InstalledGameInfo | null = null;
    if (this.requestedDirName.length > 0) {
      for (let i = 0; i < allInstalled.length; i++) {
        if (allInstalled[i].dirName === this.requestedDirName) {
          inst = allInstalled[i];
          break;
        }
      }
    }
    if (inst === null) {
      for (let i = 0; i < allInstalled.length; i++) {
        if (allInstalled[i].id === this.gameId || allInstalled[i].catalogId === this.gameId) {
          inst = allInstalled[i];
          break;
        }
      }
    }

    if (cat === null && inst !== null && inst.catalogId.length > 0) {
      cat = catSvc.findById(inst.catalogId);
    }

    const matchedInstances: InstalledGameInfo[] = [];
    if (cat !== null) {
      for (let i = 0; i < allInstalled.length; i++) {
        if (allInstalled[i].catalogId === cat.id) {
          matchedInstances.push(allInstalled[i]);
        }
      }
    } else if (inst !== null) {
      matchedInstances.push(inst);
    }

    this.catalog = cat;
    this.installed = inst;
    this.instances = matchedInstances;

    const key: string = this.settingsKey();
    if (key.length > 0) {
      this.gameSettings = SettingsService.getInstance().getPerGameSettings(key);
    }
    this.customFonts = SettingsService.getInstance().listCustomFonts();

    if (inst !== null) {
      this.installedMod = ModAndPatchService.getInstance().readInstalledMod(inst.dirPath);
      this.canRestoreVanilla = ModAndPatchService.getInstance().canRestoreVanilla(inst.dirPath);
      this.rance10Uid = this.isRance10Game()
        ? ModAndPatchService.getInstance().readRance10Uid(inst.dirPath)
        : createEmptyRance10UidState();
      this.installedUncensored = ModAndPatchService.getInstance().readInstalledUncensored(inst.dirPath);
      this.saves = SaveManagerService.getInstance().listSaves(inst.saveDir);
    } else {
      this.installedMod = null;
      this.canRestoreVanilla = false;
      this.rance10Uid = createEmptyRance10UidState();
      this.installedUncensored = null;
      this.saves = [];
    }
    this.refreshInstalledSizesAsync(matchedInstances);
  }

  private persistSettings(next: PerGameSettings): void {
    this.gameSettings = clonePerGameSettings(next);
    const key: string = this.settingsKey();
    if (key.length > 0) {
      SettingsService.getInstance().savePerGameSettings(key, this.gameSettings);
    }
  }

  private handlePrimaryPlayClick(): void {
    if (this.installed === null) {
      if (this.supportsOnlineBase()) {
        this.requestOnlineInstall();
      } else {
        this.showLocalInstallDialog = true;
      }
      return;
    }
    this.launchGame();
  }

  private launchGame(): void {
    if (this.installed === null) {
      promptAction.showToast({ message: '请先安装游戏本体' });
      return;
    }
    if (this.busy || this.launchingGame) {
      promptAction.showToast({ message: '正在执行下载或安装任务，请稍候' });
      return;
    }
    const storage: GameStorageService = GameStorageService.getInstance();
    if (!storage.isStoragePreparationInFlight()) {
      this.pushGamePageNow();
      return;
    }
    this.launchingGame = true;
    promptAction.showToast({ message: '正在完成存档准备，请稍候…' });
    storage.waitForPendingStorageReady()
      .then(() => {
        this.launchingGame = false;
        if (this.pageDisappeared || this.busy) {
          return;
        }
        this.reloadState();
        this.pushGamePageNow();
      })
      .catch(() => {
        this.launchingGame = false;
        if (this.pageDisappeared || this.busy) {
          return;
        }
        this.reloadState();
        this.pushGamePageNow();
      });
  }

  private pushGamePageNow(): void {
    if (this.installed === null) {
      promptAction.showToast({ message: '请先安装游戏本体' });
      return;
    }
    const key: string = this.settingsKey();
    SettingsService.getInstance().markLastPlayed(key);
    const resolvedSaveDir: string = GameStorageService.getInstance().getSaveDirForGame(
      this.installed.catalogId.length > 0 && this.installed.id === this.installed.catalogId
        ? this.installed.catalogId
        : this.installed.dirName
    );

    const params: GamePageParams = {
      gameId: key,
      gameDir: this.installed.dirPath,
      gameTitle: this.displayTitle(),
      engine: this.installed.engine,
      saveDir: resolvedSaveDir,
      accentColor: this.rawGameAccent()
    };
    router.pushUrl({
      url: 'pages/GamePage',
      params: params
    }).catch((err: Error) => {
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: '启动游戏页面失败: ' + err.message });
    });
  }

  private cancelCurrentTransfer(): void {
    if (this.activeCancelToken !== null) {
      this.activeCancelToken.cancel();
      this.busyMessage = '正在取消…';
    }
  }

  private updateTransferProgress(p: TransferProgress): void {
    if (this.pageDisappeared) {
      return;
    }
    this.busyMessage = p.message;
    this.busyPercent = p.percent;
    if (p.totalBytes > 0) {
      this.busyBytesInfo = formatBytes(p.completedBytes) + ' / ' + formatBytes(p.totalBytes);
    } else if (p.completedBytes > 0) {
      this.busyBytesInfo = formatBytes(p.completedBytes);
    } else {
      this.busyBytesInfo = '';
    }
  }

  private requestOnlineInstall(): void {
    if (this.catalog === null || !this.catalog.supportsOnlineBaseInstall) {
      promptAction.showToast({ message: '该游戏暂不支持在线安装，请使用本地导入' });
      return;
    }
    if (this.busy) {
      return;
    }
    const agreed: boolean = SettingsService.getInstance().getGlobalSettings().onlineDisclaimerAgreed;
    if (!agreed) {
      this.disclaimerController = new CustomDialogController({
        builder: DisclaimerDialog({
          colorMode: this.colorMode,
          accentHex: this.rawGameAccent(),
          onAgree: () => {
            SettingsService.getInstance().setOnlineDisclaimerAgreed(true);
            this.runOnlineBaseInstall();
          },
          onCancel: () => {
            promptAction.showToast({ message: '已取消在线安装' });
          }
        }),
        autoCancel: true,
        customStyle: true
      });
      this.disclaimerController.open();
      return;
    }
    this.runOnlineBaseInstall();
  }

  private runOnlineBaseInstall(): void {
    if (this.catalog === null || this.busy) {
      return;
    }
    const targetGame: CatalogGame = this.catalog;
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'install';
    this.busyTitle = '在线安装: ' + this.displayTitle();
    this.busyMessage = '正在获取远程游戏清单…';
    this.busyPercent = 2;
    this.busyBytesInfo = '';

    OnlineInstallerService.getInstance().fetchManifest(targetGame, token)
      .then((manifest: OnlineGameManifest) => {
        if (this.pageDisappeared || token.isCancelled()) {
          throw new Error('操作已取消');
        }
        this.busyMessage = '清单校验通过，共 ' + manifest.files.length.toString() + ' 个文件 (' +
          formatBytes(manifest.totalBytes) + ')';
        return OnlineInstallerService.getInstance().installGame(
          targetGame,
          manifest,
          token,
          (p: TransferProgress) => {
            this.updateTransferProgress(p);
          }
        );
      })
      .then((info: InstalledGameInfo) => {
        this.operation = 'idle';
        if (this.activeCancelToken === token) {
          this.activeCancelToken = null;
          this.hasCancelToken = false;
        }
        if (this.pageDisappeared) {
          return;
        }
        this.requestedDirName = info.dirName;
        this.reloadState();
        promptAction.showToast({ message: '在线安装完成: ' + info.displayName });
      })
      .catch((err: Error) => {
        this.operation = 'idle';
        if (this.activeCancelToken === token) {
          this.activeCancelToken = null;
          this.hasCancelToken = false;
        }
        if (this.pageDisappeared) {
          return;
        }
        promptAction.showToast({ message: err.message });
      });
  }

  private importLocalArchive(): void {
    if (this.busy) {
      return;
    }
    this.showLocalInstallDialog = false;
    this.showInstanceDialog = false;
    const preferred: string | undefined = this.catalog !== null ? this.catalog.defaultDirName : undefined;
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'install';
    this.busyTitle = '导入本地压缩包';
    this.busyMessage = '等待选择文件…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    GameStorageService.getInstance().importLocalArchive(
      preferred,
      (p: TransferProgress) => {
        this.updateTransferProgress(p);
      },
      token
    ).then((info: InstalledGameInfo | null) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      if (info !== null) {
        this.requestedDirName = info.dirName;
        this.reloadState();
        promptAction.showToast({ message: '导入成功: ' + info.dirName });
      }
    }).catch((err: Error) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: '导入失败: ' + err.message });
    });
  }

  private importLocalFolder(): void {
    if (this.busy) {
      return;
    }
    this.showLocalInstallDialog = false;
    this.showInstanceDialog = false;
    const preferred: string | undefined = this.catalog !== null ? this.catalog.defaultDirName : undefined;
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'install';
    this.busyTitle = '导入本地文件夹';
    this.busyMessage = '等待选择目录…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    GameStorageService.getInstance().importLocalFolder(
      preferred,
      (p: TransferProgress) => {
        this.updateTransferProgress(p);
      },
      token
    ).then((info: InstalledGameInfo | null) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      if (info !== null) {
        this.requestedDirName = info.dirName;
        this.reloadState();
        promptAction.showToast({ message: '文件夹导入成功: ' + info.dirName });
      }
    }).catch((err: Error) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: '导入失败: ' + err.message });
    });
  }

  private fetchOnlineModList(): void {
    if (this.catalog === null || !this.catalog.supportsOnlineMod || this.loadingMods) {
      return;
    }
    const agreed: boolean = SettingsService.getInstance().getGlobalSettings().onlineDisclaimerAgreed;
    if (!agreed) {
      this.disclaimerController = new CustomDialogController({
        builder: DisclaimerDialog({
          colorMode: this.colorMode,
          accentHex: this.rawGameAccent(),
          onAgree: () => {
            SettingsService.getInstance().setOnlineDisclaimerAgreed(true);
            this.fetchOnlineModList();
          }
        }),
        autoCancel: true,
        customStyle: true
      });
      this.disclaimerController.open();
      return;
    }

    this.loadingMods = true;
    ModAndPatchService.getInstance().fetchModReleases(this.catalog)
      .then((list: ModReleaseEntry[]) => {
        this.loadingMods = false;
        if (this.pageDisappeared) {
          return;
        }
        this.modReleases = list;
        if (list.length === 0) {
          promptAction.showToast({ message: '暂无可用的在线补丁或 MOD' });
        }
      })
      .catch((err: Error) => {
        this.loadingMods = false;
        if (this.pageDisappeared) {
          return;
        }
        promptAction.showToast({ message: err.message });
      });
  }

  private installOnlineModRelease(release: ModReleaseEntry): void {
    if (this.catalog === null || this.installed === null || this.busy) {
      return;
    }
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'other';
    this.busyTitle = (this.catalog.isCnPatch ? '安装汉化补丁: ' : '安装 MOD: ') + release.version;
    this.busyMessage = '准备下载…';
    this.busyPercent = 2;
    this.busyBytesInfo = '';

    ModAndPatchService.getInstance().installOnlineMod(
      this.catalog,
      this.installed,
      release,
      token,
      (p: TransferProgress) => {
        this.updateTransferProgress(p);
      },
      this.modReleases
    ).then((meta: InstalledModInfo) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      this.reloadState();
      promptAction.showToast({ message: '已安装: ' + meta.version });
    }).catch((err: Error) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: err.message });
    });
  }

  private installLocalMod(): void {
    if (this.installed === null || this.busy) {
      return;
    }
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'other';
    this.busyTitle = '应用本地补丁 / MOD';
    this.busyMessage = '请选择补丁压缩包…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    ModAndPatchService.getInstance().installLocalModArchive(
      this.catalog,
      this.installed,
      (p: TransferProgress) => {
        this.updateTransferProgress(p);
      },
      token
    ).then((meta: InstalledModInfo | null) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      if (meta !== null) {
        this.reloadState();
        promptAction.showToast({ message: '本地补丁已应用: ' + meta.version });
      }
    }).catch((err: Error) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: err.message });
    });
  }

  private confirmRestoreVanilla(): void {
    if (this.installed === null) {
      return;
    }
    const dirPath: string = this.installed.dirPath;
    promptAction.showDialog({
      title: '卸载 MOD / 还原原版文件',
      message: '将恢复应用 MOD/汉化补丁前备份的原版游戏文件，是否继续？',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '确认还原', color: this.tunedGameAccent() }
      ]
    }).then((res: promptAction.ShowDialogSuccessResponse) => {
      if (this.pageDisappeared) {
        return;
      }
      if (res.index === 1) {
        if (this.busy) {
          return;
        }
        this.operation = 'other';
        this.busyTitle = '正在还原原版文件';
        this.busyMessage = '正在恢复备份文件…';
        this.busyPercent = 50;
        this.busyBytesInfo = '';
        this.hasCancelToken = false;
        ModAndPatchService.getInstance().restoreVanillaAsync(dirPath).then(() => {
          this.operation = 'idle';
          if (this.pageDisappeared) {
            return;
          }
          this.reloadState();
          promptAction.showToast({ message: '已还原原版文件' });
        }).catch((err: Error) => {
          this.operation = 'idle';
          if (this.pageDisappeared) {
            return;
          }
          promptAction.showToast({ message: '还原失败: ' + err.message });
        });
      }
    }).catch((_e: Error) => {
      // Cancelled
    });
  }

  private openRance10UidPage(): void {
    if (this.installed === null || this.busy) {
      return;
    }
    router.pushUrl({
      url: 'pages/Rance10UidPage',
      params: {
        dirPath: this.installed.dirPath,
        dirName: this.installed.dirName,
        gameTitle: this.displayTitle(),
        accentHex: this.rawGameAccent()
      }
    }).catch((_err: Error) => {
      promptAction.showToast({ message: '无法打开 MOD UID 管理页面' });
    });
  }

  private installUncensoredPatch(): void {
    if (this.catalog === null || this.installed === null || this.busy) {
      return;
    }
    this.showUncensoredDialog = false;
    const agreed: boolean = SettingsService.getInstance().getGlobalSettings().onlineDisclaimerAgreed;
    if (!agreed) {
      this.disclaimerController = new CustomDialogController({
        builder: DisclaimerDialog({
          colorMode: this.colorMode,
          accentHex: this.rawGameAccent(),
          onAgree: () => {
            SettingsService.getInstance().setOnlineDisclaimerAgreed(true);
            this.installUncensoredPatch();
          }
        }),
        autoCancel: true,
        customStyle: true
      });
      this.disclaimerController.open();
      return;
    }

    const cat: CatalogGame = this.catalog;
    const inst: InstalledGameInfo = this.installed;
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'other';
    this.busyTitle = '安装无码补丁';
    this.busyMessage = '正在获取补丁清单…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    ModAndPatchService.getInstance().fetchUncensoredManifest(cat, token)
      .then((manifest: UncensoredPatchManifest) => {
        if (this.pageDisappeared || token.isCancelled()) {
          throw new Error('操作已取消');
        }
        return ModAndPatchService.getInstance().installUncensoredPatch(
          inst,
          manifest,
          token,
          (p: TransferProgress) => {
            this.updateTransferProgress(p);
          }
        );
      })
      .then((_meta: InstalledUncensoredInfo) => {
        this.operation = 'idle';
        if (this.activeCancelToken === token) {
          this.activeCancelToken = null;
          this.hasCancelToken = false;
        }
        if (this.pageDisappeared) {
          return;
        }
        this.reloadState();
        promptAction.showToast({ message: '无码补丁安装完成' });
      })
      .catch((err: Error) => {
        this.operation = 'idle';
        if (this.activeCancelToken === token) {
          this.activeCancelToken = null;
          this.hasCancelToken = false;
        }
        if (this.pageDisappeared) {
          return;
        }
        promptAction.showToast({ message: err.message });
      });
  }

  private uninstallUncensoredPatch(): void {
    if (this.installed === null) {
      return;
    }
    this.showUncensoredDialog = false;
    ModAndPatchService.getInstance().uninstallUncensoredPatch(this.installed);
    this.reloadState();
    promptAction.showToast({ message: '已卸载无码补丁' });
  }

  private installAllCgSave(): void {
    if (this.installed === null || this.busy) {
      return;
    }
    const targetId: string = this.catalog !== null ? this.catalog.id : this.installed.catalogId;
    if (targetId.length === 0) {
      promptAction.showToast({ message: '未匹配到目录游戏 ID，暂不支持自动获取全 CG 存档' });
      return;
    }
    const saveDir: string = this.effectiveSaveDir();
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'other';
    this.busyTitle = '安装全 CG 存档';
    this.busyMessage = '正在查询在线全 CG 存档目录…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    AllCgSaveService.getInstance().fetchManifest(false, token)
      .then((manifest: AllCgSaveManifest) => {
        if (this.pageDisappeared || token.isCancelled()) {
          throw new Error('操作已取消');
        }
        const pack: AllCgSavePack | null = AllCgSaveService.getInstance().findPack(manifest, targetId);
        if (pack === null) {
          throw new Error('当前游戏暂无在线全 CG 存档');
        }
        return AllCgSaveService.getInstance().installAllCgSave(
          pack,
          saveDir,
          token,
          (p: TransferProgress) => {
            this.updateTransferProgress(p);
          }
        );
      })
      .then((count: number) => {
        this.operation = 'idle';
        if (this.activeCancelToken === token) {
          this.activeCancelToken = null;
          this.hasCancelToken = false;
        }
        if (this.pageDisappeared) {
          return;
        }
        this.reloadState();
        promptAction.showToast({ message: '已安装全 CG 存档（' + count.toString() + ' 个文件，旧存档已自动备份）' });
      })
      .catch((err: Error) => {
        this.operation = 'idle';
        if (this.activeCancelToken === token) {
          this.activeCancelToken = null;
          this.hasCancelToken = false;
        }
        if (this.pageDisappeared) {
          return;
        }
        promptAction.showToast({ message: err.message });
      });
  }

  private importSaveFiles(): void {
    const saveDir: string = this.effectiveSaveDir();
    SaveManagerService.getInstance().importSaves(saveDir).then((count: number) => {
      if (this.pageDisappeared) {
        return;
      }
      if (count > 0) {
        this.reloadState();
        promptAction.showToast({ message: '已导入 ' + count.toString() + ' 个存档文件' });
      }
    }).catch((err: Error) => {
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: '导入存档失败: ' + err.message });
    });
  }

  private exportSingleSave(entry: SaveFileEntry): void {
    SaveManagerService.getInstance().exportSave(entry).then((ok: boolean) => {
      if (this.pageDisappeared) {
        return;
      }
      if (ok) {
        promptAction.showToast({ message: '已导出: ' + entry.name });
      }
    }).catch((err: Error) => {
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: '导出失败: ' + err.message });
    });
  }

  private exportSinglePcSave(entry: SaveFileEntry): void {
    SaveManagerService.getInstance().exportPcSave(entry).then((ok: boolean) => {
      if (this.pageDisappeared) {
        return;
      }
      if (ok) {
        promptAction.showToast({ message: '已导出 PC 兼容存档: ' + entry.name });
      }
    }).catch((err: Error) => {
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: 'PC 存档导出失败: ' + err.message });
    });
  }

  private triggerWebDavSync(): void {
    if (!WebDavService.getInstance().isConfigured()) {
      this.activeSheet = 'webdav';
      return;
    }
    if (this.busy) {
      return;
    }
    const saveDir: string = this.effectiveSaveDir();
    const saveKey: string = this.installed !== null
      ? (this.installed.catalogId.length > 0 && this.installed.id === this.installed.catalogId ? this.installed.catalogId : this.installed.dirName)
      : this.settingsKey();
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.hasCancelToken = true;
    this.operation = 'other';
    this.busyTitle = 'WebDAV 存档同步';
    this.busyMessage = '正在连接云端…';
    this.busyPercent = 10;
    this.busyBytesInfo = '';

    WebDavService.getInstance().syncGameSaves(
      saveKey,
      saveDir,
      (p: TransferProgress) => {
        this.updateTransferProgress(p);
      },
      token
    ).then((summary: WebDavSyncSummary) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      this.reloadState();
      promptAction.showToast({
        message: '同步完成：上传 ' + summary.pushed.toString() + '，拉取 ' + summary.pulled.toString() + '，跳过 ' + summary.skipped.toString()
      });
    }).catch((err: Error) => {
      this.operation = 'idle';
      if (this.activeCancelToken === token) {
        this.activeCancelToken = null;
        this.hasCancelToken = false;
      }
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: 'WebDAV 同步失败: ' + err.message });
    });
  }

  private confirmDeleteSave(entry: SaveFileEntry): void {
    promptAction.showDialog({
      title: '删除存档',
      message: '确定删除存档文件「' + entry.relativePath + '」吗？此操作不可撤销。',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '删除', color: '#C62828' }
      ]
    }).then((res: promptAction.ShowDialogSuccessResponse) => {
      if (this.pageDisappeared) {
        return;
      }
      if (res.index === 1) {
        SaveManagerService.getInstance().deleteSave(entry);
        this.reloadState();
        promptAction.showToast({ message: '已删除存档' });
      }
    }).catch((_e: Error) => {
      // Cancelled
    });
  }

  private importCustomFont(): void {
    SettingsService.getInstance().importCustomFont().then((entry: FontFileEntry | null) => {
      if (this.pageDisappeared) {
        return;
      }
      if (entry !== null) {
        this.customFonts = SettingsService.getInstance().listCustomFonts();
        const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
        next.fontPath = entry.path;
        next.fontName = entry.name;
        this.persistSettings(next);
        promptAction.showToast({ message: '已导入并选用字体: ' + entry.name });
      }
    }).catch((err: Error) => {
      if (this.pageDisappeared) {
        return;
      }
      promptAction.showToast({ message: '导入字体失败: ' + err.message });
    });
  }

  private openOfficialStores(): void {
    const id: string = this.catalog !== null ? this.catalog.id : this.gameId;
    const links: OfficialStoreLink[] = OfficialStoreService.getInstance().getLinksForGame(id);
    this.storeController = new CustomDialogController({
      builder: OfficialStoreDialog({
        colorMode: this.colorMode,
        gameTitle: this.displayTitle(),
        accentHex: this.rawGameAccent(),
        links: links
      }),
      autoCancel: true,
      customStyle: true
    });
    this.storeController.open();
  }

  private openTouchGuide(): void {
    this.touchGuideController = new CustomDialogController({
      builder: TouchGuideDialog({
        colorMode: this.colorMode,
        initialEngine: this.resolvedEngine(),
        accentHex: this.rawGameAccent()
      }),
      autoCancel: true,
      customStyle: true
    });
    this.touchGuideController.open();
  }

  private confirmDeleteGame(deleteSaves: boolean): void {
    if (this.installed === null) {
      return;
    }
    const target: InstalledGameInfo = this.installed;
    promptAction.showDialog({
      title: deleteSaves ? '彻底删除游戏与存档' : '删除游戏本体',
      message: deleteSaves
        ? '将永久删除「' + target.dirName + '」及该游戏的全部本地存档，无法恢复！'
        : '将删除「' + target.dirName + '」的游戏文件，但会保留你的本地存档。',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '确认删除', color: '#C62828' }
      ]
    }).then((res: promptAction.ShowDialogSuccessResponse) => {
      if (this.pageDisappeared) {
        return;
      }
      if (res.index === 1) {
        if (this.busy) {
          return;
        }
        this.operation = 'other';
        this.busyTitle = deleteSaves ? '正在删除游戏与存档' : '正在删除游戏本体';
        this.busyMessage = '正在移除本地文件: ' + target.dirName;
        this.busyPercent = 50;
        this.busyBytesInfo = '';
        this.hasCancelToken = false;
        GameStorageService.getInstance().deleteInstalledGameAsync(target, deleteSaves).then(() => {
          this.operation = 'idle';
          if (this.pageDisappeared) {
            return;
          }
          promptAction.showToast({ message: '已删除游戏' });
          if (this.catalog === null) {
            router.back();
          } else {
            this.requestedDirName = '';
            this.reloadState();
          }
        }).catch((err: Error) => {
          this.operation = 'idle';
          if (!this.pageDisappeared) {
            promptAction.showToast({ message: '删除失败: ' + err.message });
          }
        });
      }
    }).catch((_e: Error) => {
      // Cancelled
    });
  }

  private modRowTitle(): string {
    return this.catalog !== null && this.catalog.isCnPatch ? '安装汉化补丁' : 'MOD 管理';
  }

  private modRowIcon(): Resource {
    return this.catalog !== null && this.catalog.isCnPatch
      ? $r('app.media.ic_language')
      : $r('app.media.ic_extension');
  }

  private canInstallAllCgForGame(): boolean {
    if (this.installed === null) {
      return false;
    }
    const targetId: string = this.catalog !== null ? this.catalog.id : this.installed.catalogId;
    return targetId.length > 0;
  }

  private gameHasChinese(): boolean {
    return this.catalog !== null && this.catalog.hasChinese;
  }

  @Builder
  private buildDeleteMenu() {
    Menu() {
      MenuItem({ content: '删除游戏本体' })
        .contentFont({ size: 15, weight: FontWeight.Medium })
        .contentFontColor(this.palette().danger)
        .onClick(() => {
          this.confirmDeleteGame(false);
        })

      MenuItem({ content: '彻底删除游戏与存档' })
        .contentFont({ size: 15, weight: FontWeight.Medium })
        .contentFontColor(this.palette().danger)
        .onClick(() => {
          this.confirmDeleteGame(true);
        })

      if (this.installedMod !== null || this.canRestoreVanilla) {
        MenuItem({ content: '卸载 MOD / 汉化补丁' })
          .contentFont({ size: 15, weight: FontWeight.Medium })
          .contentFontColor(this.palette().textPrimary)
          .onClick(() => {
            this.confirmRestoreVanilla();
          })
      }

      if (this.installedUncensored !== null) {
        MenuItem({ content: '卸载无码补丁' })
          .contentFont({ size: 15, weight: FontWeight.Medium })
          .contentFontColor(this.palette().textPrimary)
          .onClick(() => {
            this.uninstallUncensoredPatch();
          })
      }
    }
    .backgroundColor(this.palette().surfaceDialog)
  }

  build() {
    Stack() {
      Column() {
        // Top App Bar (matches Android GameHubActivity)
        AndroidTopBar({
          titleText: this.displayTitle(),
          palette: this.palette(),
          screenInset: $screenInset,
          onBack: () => {
            if (!this.onBackPress()) {
              router.back();
            }
          }
        }) {
          // Favorite Star Icon Button
          Button({ type: ButtonType.Circle }) {
            Image(this.gameSettings.favorite ? $r('app.media.ic_star_filled') : $r('app.media.ic_star_outline'))
              .width(24)
              .height(24)
              .objectFit(ImageFit.Contain)
              .fillColor(this.gameSettings.favorite ? this.palette().favoriteStar : this.palette().textPrimary)
          }
          .width(48)
          .height(48)
          .padding(0)
          .backgroundColor(Color.Transparent)
          .accessibilityText(this.gameSettings.favorite ? '取消收藏' : '添加收藏')
          .onClick(() => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.favorite = !next.favorite;
            this.persistSettings(next);
            promptAction.showToast({ message: next.favorite ? '已添加到我的收藏' : '已取消收藏' });
          })

          // Delete Action Icon Button (only when installed; toolbar popup menu matching Android)
          if (this.installed !== null) {
            Button({ type: ButtonType.Circle }) {
              Image($r('app.media.ic_action_delete'))
                .width(24)
                .height(24)
                .objectFit(ImageFit.Contain)
                .fillColor(this.palette().textPrimary)
            }
            .width(48)
            .height(48)
            .padding(0)
            .backgroundColor(Color.Transparent)
            .accessibilityText('删除')
            .enabled(!this.busy)
            .opacity(this.busy ? 0.45 : 1.0)
            .bindMenu(this.buildDeleteMenu())
          }
        }

        Scroll() {
          Column() {
            // Card 1: Hero Card (matches activity_game_hub.xml hub_hero_card)
            Column() {
              Row() {
                GameIconView({
                  iconFile: this.catalog !== null ? this.catalog.iconFile : '',
                  title: this.displayTitle(),
                  accentColor: this.rawGameAccent(),
                  innerPadding: gameIconPadding(this.catalog !== null ? this.catalog.id : '', 80),
                  frameColor: this.catalog !== null ? this.catalog.frameColor : '',
                  iconSize: 80,
                  cornerRadius: 20,
                  isDark: this.palette().isDark
                })

                Column() {
                  Text(this.displayTitle())
                    .fontSize(22)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.palette().textPrimary)
                    .maxLines(2)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                    .width('100%')

                  Flex({ wrap: FlexWrap.Wrap, alignItems: ItemAlign.Center }) {
                    Column() {
                      StatusChip({
                        label: this.operation === 'install' ? '安装中…' : (this.installed !== null ? '已安装' : '未安装'),
                        tone: this.operation === 'install' ? 'info' : (this.installed !== null ? 'success' : 'neutral'),
                        showDot: true,
                        palette: this.palette(),
                        chipFontSize: 11
                      })
                    }
                    .margin({ right: 6, top: 4 })

                    if (this.onlineInstallEnabled) {
                      Column() {
                        StatusChip({
                          label: this.gameHasChinese() ? '熟肉' : '生肉',
                          tone: this.gameHasChinese() ? 'primary' : 'warning',
                          palette: this.palette(),
                          chipFontSize: 11
                        })
                      }
                      .margin({ right: 6, top: 4 })
                    }

                    Column() {
                      StatusChip({
                        label: engineDisplayLabel(this.resolvedEngine()),
                        tone: this.engineChipTone(),
                        palette: this.palette(),
                        chipFontSize: 11
                      })
                    }
                    .margin({ right: 6, top: 4 })
                  }
                  .margin({ top: 4 })
                  .width('100%')
                }
                .layoutWeight(1)
                .margin({ left: 16 })
                .alignItems(HorizontalAlign.Start)
              }
              .width('100%')
              .constraintSize({ minHeight: 112 })
              .padding({ top: 16, bottom: 16 })
              .alignItems(VerticalAlign.Center)

              // Multi-instance switcher row
              if (this.shouldShowInstanceRow() && this.installed !== null) {
                CardDivider({ palette: this.palette(), insetHorizontal: 0 })

                Row() {
                  Image($r('app.media.ic_folder_open'))
                    .width(20)
                    .height(20)
                    .objectFit(ImageFit.Contain)
                    .fillColor(this.palette().textSecondary)

                  Text(this.installed.dirName)
                    .fontSize(14)
                    .fontColor(this.palette().textPrimary)
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                    .layoutWeight(1)
                    .margin({ left: 10, right: 12 })

                  Button('切换目录')
                    .height(34)
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.tunedGameAccent())
                    .backgroundColor(tonalButtonBg(this.rawGameAccent(), this.palette()))
                    .borderRadius(17)
                    .padding({ left: 14, right: 14 })
                    .onClick(() => {
                      this.showInstanceDialog = true;
                    })
                }
                .width('100%')
                .constraintSize({ minHeight: 56 })
                .alignItems(VerticalAlign.Center)
              }

              // Text encoding row (for System 4 / System 3.5 when installed)
              if (this.installed !== null && this.resolvedEngine() !== 'system3') {
                CardDivider({ palette: this.palette(), insetHorizontal: 0 })

                Row() {
                  Image($r('app.media.ic_language'))
                    .width(20)
                    .height(20)
                    .objectFit(ImageFit.Contain)
                    .fillColor(this.palette().textSecondary)

                  Text('文字编码')
                    .fontSize(14)
                    .fontColor(this.palette().textPrimary)
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                    .layoutWeight(1)
                    .margin({ left: 10, right: 12 })

                  Button(this.shortEncodingLabel(this.gameSettings.encoding))
                    .height(34)
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.tunedGameAccent())
                    .backgroundColor(tonalButtonBg(this.rawGameAccent(), this.palette()))
                    .borderRadius(17)
                    .padding({ left: 14, right: 14 })
                    .onClick(() => {
                      this.showEncodingDialog = true;
                    })
                }
                .width('100%')
                .constraintSize({ minHeight: 56 })
                .alignItems(VerticalAlign.Center)
              }
            }
            .width('100%')
            .padding({ left: 16, right: 16 })
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .linearGradient({
              direction: GradientDirection.Right,
              colors: [
                [accentCardWashStart(this.rawGameAccent(), this.palette().isDark), 0.0],
                [withAlphaHex(this.rawGameAccent(), 0), 0.5],
                [withAlphaHex(this.rawGameAccent(), 0), 1.0]
              ]
            })
            .border({ width: 1, color: this.palette().cardBorder })

            // Primary Play / Install CTA Button
            Button({ type: ButtonType.Normal }) {
              Row({ space: 6 }) {
                Image(this.installed !== null ? $r('app.media.ic_play_arrow') : $r('app.media.ic_download'))
                  .width(22)
                  .height(22)
                  .objectFit(ImageFit.Contain)
                  .fillColor(contrastOnColor(this.playButtonBg()))
                Text(this.installed !== null ? '开始游戏' : '安装游戏本体')
                  .fontSize(17)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(contrastOnColor(this.playButtonBg()))
              }
              .alignItems(VerticalAlign.Center)
              .justifyContent(FlexAlign.Center)
            }
            .width('100%')
            .height(56)
            .margin({ top: 14 })
            .borderRadius(18)
            .backgroundColor(this.playButtonBg())
            .enabled(!this.busy)
            .opacity(this.busy ? 0.6 : 1.0)
            .onClick(() => {
              this.handlePrimaryPlayClick();
            })

            // Active Transfer Progress Card (only when busy)
            if (this.busy) {
              Column({ space: 10 }) {
                Row() {
                  Text(this.busyTitle)
                    .fontSize(15)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.palette().textPrimary)
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                    .layoutWeight(1)

                  Text(this.busyPercent.toString() + '%')
                    .fontSize(13.5)
                    .fontWeight(FontWeight.Bold)
                    .fontFamily('monospace')
                    .fontColor(this.tunedGameAccent())
                }
                .width('100%')
                .alignItems(VerticalAlign.Center)

                Progress({ value: this.busyPercent, total: 100, type: ProgressType.Linear })
                  .width('100%')
                  .color(this.tunedGameAccent())

                if (this.busyMessage.length > 0) {
                  Text(this.busyMessage)
                    .fontSize(12.5)
                    .lineHeight(18)
                    .fontColor(this.palette().textSecondary)
                    .width('100%')
                }

                Row() {
                  Text(this.busyBytesInfo)
                    .fontSize(12)
                    .fontFamily('monospace')
                    .fontColor(this.palette().textMuted)
                  Blank()
                  if (this.hasCancelToken) {
                    Button('取消任务')
                      .height(32)
                      .fontSize(12)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.palette().danger)
                      .backgroundColor(this.palette().dangerBg)
                      .borderRadius(16)
                      .padding({ left: 14, right: 14 })
                      .onClick(() => {
                        this.cancelCurrentTransfer();
                      })
                  }
                }
                .width('100%')
                .alignItems(VerticalAlign.Center)
              }
              .width('100%')
              .margin({ top: 14 })
              .padding(16)
              .borderRadius(20)
              .backgroundColor(this.palette().surface)
              .border({ width: 1.5, color: this.tunedGameAccent() })
            }

            // Group Card 1 — Official Store
            Column() {
              ActionRowItem({
                iconRes: $r('app.media.ic_hub_official_store'),
                accentHex: this.rawGameAccent(),
                rowTitle: '支持正版',
                palette: this.palette(),
                onRowClick: () => {
                  this.openOfficialStores();
                }
              })
            }
            .width('100%')
            .margin({ top: 14 })
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            // Group Card 2 — Local Files (Installation, Patches, Saves & Fonts)
            Column() {
              if (this.supportsOnlineBase()) {
                ActionRowItem({
                  iconRes: $r('app.media.ic_cloud_download'),
                  accentHex: this.rawGameAccent(),
                  rowTitle: '在线安装',
                  rowEnabled: !this.busy,
                  palette: this.palette(),
                  onRowClick: () => {
                    this.requestOnlineInstall();
                  }
                })

                CardDivider({ palette: this.palette() })
              }

              ActionRowItem({
                iconRes: $r('app.media.ic_folder_open'),
                accentHex: this.rawGameAccent(),
                rowTitle: '本地安装',
                rowEnabled: !this.busy,
                palette: this.palette(),
                onRowClick: () => {
                  this.showLocalInstallDialog = true;
                }
              })

              if (this.supportsAnyMod()) {
                CardDivider({ palette: this.palette() })

                ActionRowItem({
                  iconRes: this.modRowIcon(),
                  accentHex: this.rawGameAccent(),
                  rowTitle: this.modRowTitle(),
                  rowValue: this.installedMod !== null ? this.installedMod.version : '',
                  valueAccentHighlight: this.installedMod !== null,
                  rowEnabled: this.installed !== null,
                  palette: this.palette(),
                  onRowClick: () => {
                    this.activeSheet = 'mod';
                  }
                })
              }

              if (this.installed !== null && this.catalog !== null && this.catalog.supportsUncensoredPatch) {
                CardDivider({ palette: this.palette() })

                ActionRowItem({
                  iconRes: $r('app.media.ic_extension'),
                  accentHex: this.rawGameAccent(),
                  rowTitle: '无码补丁',
                  rowValue: this.installedUncensored !== null ? '已安装' : '',
                  valueBadgeTone: this.installedUncensored !== null ? 'success' : '',
                  rowEnabled: !this.busy,
                  palette: this.palette(),
                  onRowClick: () => {
                    this.showUncensoredDialog = true;
                  }
                })
              }

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_save'),
                accentHex: this.rawGameAccent(),
                rowTitle: '存档管理',
                rowValue: this.installed !== null ? this.saves.length.toString() + ' 个存档' : '',
                rowEnabled: this.installed !== null,
                palette: this.palette(),
                onRowClick: () => {
                  this.activeSheet = 'save';
                }
              })

              if (this.resolvedEngine() !== 'system3') {
                CardDivider({ palette: this.palette() })

                ActionRowItem({
                  iconRes: $r('app.media.ic_font'),
                  accentHex: this.rawGameAccent(),
                  rowTitle: '字体设置',
                  rowValue: this.fontRowValue(),
                  palette: this.palette(),
                  onRowClick: () => {
                    this.activeSheet = 'font';
                  }
                })
              }
            }
            .width('100%')
            .margin({ top: 12 })
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            // Group Card 3 — Game Tools
            Column() {
              if (this.installed !== null) {
                ActionRowItem({
                  iconRes: $r('app.media.ic_upscale'),
                  accentHex: this.rawGameAccent(),
                  rowTitle: '画面超分',
                  rowValue: this.upscalingRowValue(),
                  valueAccentHighlight: this.gameSettings.upscaler.mode !== 'default',
                  palette: this.palette(),
                  onRowClick: () => {
                    this.activeSheet = 'upscaling';
                  }
                })

                CardDivider({ palette: this.palette() })
              }

              ActionRowItem({
                iconRes: $r('app.media.ic_language'),
                accentHex: this.rawGameAccent(),
                rowTitle: 'AI 机器翻译',
                rowValue: this.gameSettings.aiTranslateEnabled ? '已开启' : '已关闭',
                valueAccentHighlight: this.gameSettings.aiTranslateEnabled,
                palette: this.palette(),
                onRowClick: () => {
                  this.activeSheet = 'ai';
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_tune'),
                accentHex: this.rawGameAccent(),
                rowTitle: '游戏修改器',
                rowValue: this.modifierRowValue(),
                palette: this.palette(),
                onRowClick: () => {
                  this.showModifierDialog = true;
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_gamepad'),
                accentHex: this.rawGameAccent(),
                rowTitle: '手柄设置',
                rowValue: this.gameSettings.gamepadOverlayEnabled ? '已开启' : '已关闭',
                valueAccentHighlight: this.gameSettings.gamepadOverlayEnabled,
                palette: this.palette(),
                onRowClick: () => {
                  this.activeSheet = 'gamepad';
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_touch_guide'),
                accentHex: this.rawGameAccent(),
                rowTitle: '触屏操作说明',
                palette: this.palette(),
                onRowClick: () => {
                  this.openTouchGuide();
                }
              })
            }
            .width('100%')
            .margin({ top: 12 })
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)
          }
          .padding({ left: this.screenInset, right: this.screenInset, top: 8, bottom: 24 })
          .width('100%')
        }
        .align(Alignment.Top)
        .layoutWeight(1)
        .width('100%')
        .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
      }
      .width('100%')
      .height('100%')
      .backgroundColor(this.palette().background)
      .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])

      // ===== Full-Screen Secondary Sub-Sheets =====
      if (this.activeSheet === 'mod') {
        ModManagerSheet({
          gameTitle: this.displayTitle(),
          accentHex: this.rawGameAccent(),
          isCnPatch: this.catalog !== null && this.catalog.isCnPatch,
          isRance10: this.isRance10Game(),
          rance10Uid: this.rance10Uid,
          supportsOnlineMod: this.catalog !== null && this.catalog.supportsOnlineMod,
          supportsLocalMod: this.catalog !== null ? this.catalog.supportsLocalMod : true,
          installedMod: this.installedMod,
          canRestoreVanilla: this.canRestoreVanilla,
          modReleases: this.modReleases,
          loadingMods: this.loadingMods,
          busy: this.busy,
          busyTitle: this.busyTitle,
          busyMessage: this.busyMessage,
          busyPercent: this.busyPercent,
          busyBytesInfo: this.busyBytesInfo,
          hasCancelToken: this.hasCancelToken,
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = '';
            this.reloadState();
          },
          onFetchOnlineMods: () => {
            this.fetchOnlineModList();
          },
          onInstallOnlineMod: (release: ModReleaseEntry) => {
            this.installOnlineModRelease(release);
          },
          onInstallLocalMod: () => {
            this.installLocalMod();
          },
          onRestoreVanilla: () => {
            this.confirmRestoreVanilla();
          },
          onCancelTransfer: () => {
            this.cancelCurrentTransfer();
          },
          onOpenRance10Uid: () => {
            this.openRance10UidPage();
          }
        })
      }

      if (this.activeSheet === 'save') {
        SaveManagerSheet({
          gameTitle: this.displayTitle(),
          accentHex: this.rawGameAccent(),
          saveDir: this.effectiveSaveDir(),
          canInstallAllCg: this.canInstallAllCgForGame(),
          canEditRance10Save: this.isRance10Game(),
          canExportPcSave: this.resolvedEngine() === 'xsystem4',
          webDavConfigured: WebDavService.getInstance().isConfigured(),
          saves: this.saves,
          busy: this.busy,
          busyTitle: this.busyTitle,
          busyMessage: this.busyMessage,
          busyPercent: this.busyPercent,
          busyBytesInfo: this.busyBytesInfo,
          hasCancelToken: this.hasCancelToken,
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = '';
            this.reloadState();
          },
          onRefreshSaves: () => {
            this.reloadState();
            promptAction.showToast({ message: '存档列表已刷新' });
          },
          onInstallAllCgSave: () => {
            this.installAllCgSave();
          },
          onWebDavSync: () => {
            this.triggerWebDavSync();
          },
          onOpenRance10Editor: () => {
            this.activeSheet = 'rance10_save';
          },
          onImportSaves: () => {
            this.importSaveFiles();
          },
          onExportSave: (entry: SaveFileEntry) => {
            this.exportSingleSave(entry);
          },
          onExportPcSave: (entry: SaveFileEntry) => {
            this.exportSinglePcSave(entry);
          },
          onDeleteSave: (entry: SaveFileEntry) => {
            this.confirmDeleteSave(entry);
          },
          onCancelTransfer: () => {
            this.cancelCurrentTransfer();
          }
        })
      }

      if (this.activeSheet === 'rance10_save') {
        Rance10SaveEditorSheet({
          saveDir: this.effectiveSaveDir(),
          saves: this.saves,
          accentHex: this.rawGameAccent(),
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = 'save';
            this.reloadState();
          },
          onSaved: () => {
            this.reloadState();
          }
        })
      }

      if (this.activeSheet === 'webdav') {
        WebDavSettingsSheet({
          palette: this.palette(),
          accentHex: this.rawGameAccent(),
          onClose: () => {
            this.activeSheet = 'save';
          },
          onConfigSaved: () => {
            this.reloadState();
          }
        })
      }

      if (this.activeSheet === 'upscaling') {
        UpscalingSheet({
          gameTitle: this.displayTitle(),
          accentHex: this.rawGameAccent(),
          upscaler: this.gameSettings.upscaler,
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = '';
          },
          onUpdateUpscaler: (nextUp: UpscalerConfig) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.upscaler = nextUp;
            this.persistSettings(next);
          }
        })
      }

      if (this.activeSheet === 'font') {
        FontSettingsSheet({
          gameKey: this.settingsKey(),
          gameTitle: this.displayTitle(),
          accentHex: this.rawGameAccent(),
          fontPath: this.gameSettings.fontPath,
          fontName: this.gameSettings.fontName,
          fontScale: this.effectiveFontAdj().fontSizePercent,
          letterSpacingPercent: this.effectiveFontAdj().letterSpacingPercent,
          lineSpacingPercent: this.effectiveFontAdj().lineSpacingPercent,
          overflowGuard: this.effectiveFontAdj().overflowGuard,
          scrollbarScale: this.gameSettings.scrollbarScale,
          customFonts: this.customFonts,
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = '';
          },
          onSelectFont: (path: string, name: string) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.fontPath = path;
            next.fontName = name;
            const adj: FontAdjustmentEntry = SettingsService.getInstance().getEffectiveFontAdjustments(this.settingsKey(), path);
            next.fontScale = adj.fontSizePercent;
            next.letterSpacingPercent = adj.letterSpacingPercent;
            next.lineSpacingPercent = adj.lineSpacingPercent;
            next.overflowGuard = adj.overflowGuard;
            this.persistSettings(next);
          },
          onImportFont: () => {
            this.importCustomFont();
          },
          onUpdateFontScale: (scale: number) => {
            const cur: FontAdjustmentEntry = this.effectiveFontAdj();
            cur.fontSizePercent = scale;
            this.gameSettings = SettingsService.getInstance().updateFontAdjustments(this.settingsKey(), this.gameSettings.fontPath, cur);
          },
          onUpdateLetterSpacing: (pct: number) => {
            const cur: FontAdjustmentEntry = this.effectiveFontAdj();
            cur.letterSpacingPercent = pct;
            this.gameSettings = SettingsService.getInstance().updateFontAdjustments(this.settingsKey(), this.gameSettings.fontPath, cur);
          },
          onUpdateLineSpacing: (pct: number) => {
            const cur: FontAdjustmentEntry = this.effectiveFontAdj();
            cur.lineSpacingPercent = pct;
            this.gameSettings = SettingsService.getInstance().updateFontAdjustments(this.settingsKey(), this.gameSettings.fontPath, cur);
          },
          onUpdateOverflowGuard: (enabled: boolean) => {
            const cur: FontAdjustmentEntry = this.effectiveFontAdj();
            cur.overflowGuard = enabled;
            this.gameSettings = SettingsService.getInstance().updateFontAdjustments(this.settingsKey(), this.gameSettings.fontPath, cur);
          },
          onUpdateScrollbarScale: (scale: number) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.scrollbarScale = scale;
            this.persistSettings(next);
          }
        })
      }

      if (this.activeSheet === 'ai') {
        AiTranslateSheet({
          gameTitle: this.displayTitle(),
          accentHex: this.rawGameAccent(),
          showGameToggle: true,
          gameAiEnabled: this.gameSettings.aiTranslateEnabled,
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = '';
          },
          onToggleGameAi: (enabled: boolean) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.aiTranslateEnabled = enabled;
            this.persistSettings(next);
          },
          onConfigSaved: () => {
            // Global AI config saved
          }
        })
      }

      if (this.activeSheet === 'gamepad') {
        GamepadSettingsSheet({
          gameKey: this.settingsKey(),
          gameTitle: this.displayTitle(),
          accentHex: this.rawGameAccent(),
          gamepadEnabled: this.gameSettings.gamepadOverlayEnabled,
          padOpacity: this.gameSettings.virtualGamepadOpacity,
          padScale: this.gameSettings.virtualGamepadScale,
          padAbxySwap: this.gameSettings.virtualGamepadAbxySwap,
          palette: this.palette(),
          onClose: () => {
            this.activeSheet = '';
          },
          onToggleEnabled: (enabled: boolean) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.gamepadOverlayEnabled = enabled;
            this.persistSettings(next);
          },
          onUpdateOpacity: (opacity: number) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.virtualGamepadOpacity = opacity;
            this.persistSettings(next);
          },
          onUpdateScale: (scale: number) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.virtualGamepadScale = scale;
            this.persistSettings(next);
          },
          onToggleAbxySwap: (swapped: boolean) => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.virtualGamepadAbxySwap = swapped;
            this.persistSettings(next);
          }
        })
      }

      // ===== Modal Dialogs =====

      // 1. Multi-Instance Directory Switcher Dialog
      if (this.showInstanceDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showInstanceDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_folder_open'),
                accentHex: this.rawGameAccent(),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('切换游戏目录 / 多开实例')
                  .fontSize(18.5)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('可在原版、不同 MOD 分支或多个安装目录间快速切换')
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ForEach(this.instances, (inst: InstalledGameInfo, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette(), insetHorizontal: 16 })
                  }
                  Row({ space: 10 }) {
                    Column({ space: 3 }) {
                      Text(inst.dirName)
                        .fontSize(15)
                        .fontWeight(
                          this.installed !== null && this.installed.dirName === inst.dirName
                            ? FontWeight.Bold
                            : FontWeight.Medium
                        )
                        .fontColor(
                          this.installed !== null && this.installed.dirName === inst.dirName
                            ? this.tunedGameAccent()
                            : this.palette().textPrimary
                        )
                      Text(
                        this.displaySizeFor(inst) +
                        (inst.hasMod && inst.modVersion.length > 0 ? ' · MOD: ' + inst.modVersion : ' · 原版')
                      )
                        .fontSize(12)
                        .fontColor(this.palette().textMuted)
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start)

                    if (this.installed !== null && this.installed.dirName === inst.dirName) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.tunedGameAccent())
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 58 })
                  .padding({ left: 16, right: 16, top: 10, bottom: 10 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    this.requestedDirName = inst.dirName;
                    this.showInstanceDialog = false;
                    this.reloadState();
                  })
                }
                .width('100%')
              }, (inst: InstalledGameInfo) => inst.dirName)
            }
            .width('100%')
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            Row({ space: 10 }) {
              if (this.supportsOnlineBase()) {
                Button('在线安装新实例')
                  .layoutWeight(1)
                  .height(42)
                  .fontSize(13.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(contrastOnColor(this.tunedGameAccent()))
                  .backgroundColor(this.tunedGameAccent())
                  .borderRadius(14)
                  .onClick(() => {
                    this.showInstanceDialog = false;
                    this.requestOnlineInstall();
                  })
              }

              Button('本地导入新实例')
                .layoutWeight(1)
                .height(42)
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.tunedGameAccent())
                .backgroundColor(tonalButtonBg(this.rawGameAccent(), this.palette()))
                .borderRadius(14)
                .onClick(() => {
                  this.showInstanceDialog = false;
                  this.showLocalInstallDialog = true;
                })
            }
            .width('100%')

            Button('关闭')
              .width('100%')
              .height(40)
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().btnTonal)
              .borderRadius(14)
              .onClick(() => {
                this.showInstanceDialog = false;
              })
          }
          .width('92%')
          .constraintSize({ maxWidth: 460 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // 2. Text Encoding Radio Picker Dialog
      if (this.showEncodingDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showEncodingDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_language'),
                accentHex: this.rawGameAccent(),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('文字编码')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('若游戏内文本出现乱码，可手动指定脚本编码')
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ForEach(ENCODING_OPTIONS, (opt: EncodingOption, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette(), insetHorizontal: 16 })
                  }
                  Row({ space: 12 }) {
                    Column({ space: 2 }) {
                      Text(opt.label)
                        .fontSize(15)
                        .fontWeight(this.gameSettings.encoding === opt.key ? FontWeight.Bold : FontWeight.Medium)
                        .fontColor(this.gameSettings.encoding === opt.key ? this.tunedGameAccent() : this.palette().textPrimary)
                      Text(opt.subtitle)
                        .fontSize(12)
                        .fontColor(this.palette().textMuted)
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start)

                    if (this.gameSettings.encoding === opt.key) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.tunedGameAccent())
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 58 })
                  .padding({ left: 16, right: 16, top: 10, bottom: 10 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                    next.encoding = opt.key;
                    this.persistSettings(next);
                    this.showEncodingDialog = false;
                  })
                }
                .width('100%')
              }, (opt: EncodingOption) => opt.key)
            }
            .width('100%')
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            Button('取消')
              .width('100%')
              .height(42)
              .fontSize(14.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().btnTonal)
              .borderRadius(14)
              .onClick(() => {
                this.showEncodingDialog = false;
              })
          }
          .width('92%')
          .constraintSize({ maxWidth: 450 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // 3. Local Install Chooser Dialog
      if (this.showLocalInstallDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showLocalInstallDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_folder_open'),
                accentHex: this.rawGameAccent(),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('本地安装')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('选择本地游戏安装包或已解压目录')
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ActionRowItem({
                iconRes: $r('app.media.ic_download'),
                accentHex: this.rawGameAccent(),
                rowTitle: '从压缩包或镜像安装',
                rowSubtitle: '自动解压并检测游戏目录与运行引擎',
                palette: this.palette(),
                onRowClick: () => {
                  this.importLocalArchive();
                }
              })

              CardDivider({ palette: this.palette(), insetHorizontal: 16 })

              ActionRowItem({
                iconRes: $r('app.media.ic_folder_open'),
                accentHex: this.rawGameAccent(),
                rowTitle: '从文件夹安装',
                rowSubtitle: '将本地已解压的游戏目录复制到应用沙箱',
                palette: this.palette(),
                onRowClick: () => {
                  this.importLocalFolder();
                }
              })
            }
            .width('100%')
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            Button('取消')
              .width('100%')
              .height(42)
              .fontSize(14.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().btnTonal)
              .borderRadius(14)
              .onClick(() => {
                this.showLocalInstallDialog = false;
              })
          }
          .width('92%')
          .constraintSize({ maxWidth: 460 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // 4. Uncensored Patch Action Dialog
      if (this.showUncensoredDialog && this.catalog !== null && this.installed !== null) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showUncensoredDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_extension'),
                accentHex: this.rawGameAccent(),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('无码补丁')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text(
                  this.installedUncensored !== null
                    ? '当前已安装 (' + this.installedUncensored.fileName + ')'
                    : '未安装 · 可一键在线获取无码覆盖包'
                )
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Button(this.installedUncensored !== null ? '重新下载 / 更新无码补丁' : '在线安装无码补丁')
              .width('100%')
              .height(44)
              .fontSize(14.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(contrastOnColor(this.tunedGameAccent()))
              .backgroundColor(this.tunedGameAccent())
              .borderRadius(14)
              .onClick(() => {
                this.installUncensoredPatch();
              })

            if (this.installedUncensored !== null) {
              Button('卸载无码补丁')
                .width('100%')
                .height(42)
                .fontSize(14)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().danger)
                .backgroundColor(this.palette().dangerBg)
                .borderRadius(14)
                .onClick(() => {
                  this.uninstallUncensoredPatch();
                })
            }

            Button('取消')
              .width('100%')
              .height(42)
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().btnTonal)
              .borderRadius(14)
              .onClick(() => {
                this.showUncensoredDialog = false;
              })
          }
          .width('92%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // 6. Per-Game Modifier & Audio Mixer Settings Modal
      if (this.showModifierDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showModifierDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_tune'),
                accentHex: this.rawGameAccent(),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('游戏修改器与运行调优')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text(this.resolvedEngine() === 'system3'
                  ? '配置游戏内悬浮球与属性修改器入口'
                  : '配置悬浮球、游戏倍速与独立声道混音')
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Scroll() {
              Column({ space: 12 }) {
                // Floating Orb & Modifier Overlay toggles
                Column() {
                  ToggleRowItem({
                    iconRes: $r('app.media.ic_tune'),
                    accentHex: this.rawGameAccent(),
                    rowTitle: '显示游戏内悬浮球',
                    rowSubtitle: '在游戏画面边缘显示快捷悬浮菜单入口',
                    isChecked: this.gameSettings.floatingOverlayEnabled,
                    palette: this.palette(),
                    onToggleChange: (checked: boolean) => {
                      const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                      next.floatingOverlayEnabled = checked;
                      this.persistSettings(next);
                    }
                  })

                  CardDivider({ palette: this.palette(), insetHorizontal: 14 })

                  ToggleRowItem({
                    iconRes: $r('app.media.ic_extension'),
                    accentHex: this.rawGameAccent(),
                    rowTitle: '启用属性修改器面板',
                    rowSubtitle: '允许在运行中实时查看并锁定金钱、HP 等属性',
                    isChecked: this.gameSettings.modifierOverlayEnabled,
                    palette: this.palette(),
                    onToggleChange: (checked: boolean) => {
                      const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                      next.modifierOverlayEnabled = checked;
                      this.persistSettings(next);
                    }
                  })
                }
                .width('100%')
                .borderRadius(16)
                .backgroundColor(this.palette().surface)
                .border({ width: 1, color: this.palette().cardBorder })
                .clip(true)

                if (this.resolvedEngine() !== 'system3') {
                  // Game Speed Slider (50%~500%)
                  Column({ space: 8 }) {
                    Row() {
                      Text('默认游戏倍速')
                        .fontSize(14.5)
                        .fontWeight(FontWeight.Medium)
                        .fontColor(this.palette().textPrimary)
                        .layoutWeight(1)
                      Text((this.gameSettings.gameSpeedPercent / 100.0).toFixed(2) + 'x (' +
                        this.gameSettings.gameSpeedPercent.toString() + '%)')
                        .fontSize(13.5)
                        .fontWeight(FontWeight.Bold)
                        .fontFamily('monospace')
                        .fontColor(this.tunedGameAccent())
                    }
                    .width('100%')

                    Slider({
                      value: this.gameSettings.gameSpeedPercent,
                      min: 50,
                      max: 500,
                      step: 25,
                      style: SliderStyle.OutSet
                    })
                      .selectedColor(this.tunedGameAccent())
                      .trackColor(this.palette().surfaceVariant)
                      .blockColor('#FFFFFF')
                      .onChange((val: number, _mode: SliderChangeMode) => {
                        const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                        next.gameSpeedPercent = Math.round(val);
                        this.persistSettings(next);
                      })

                    Row({ space: 8 }) {
                      ForEach(SPEED_QUICK_PRESETS, (pct: number) => {
                        Text((pct / 100.0).toFixed(1) + 'x')
                          .layoutWeight(1)
                          .height(32)
                          .fontSize(12.5)
                          .fontWeight(FontWeight.Medium)
                          .textAlign(TextAlign.Center)
                          .fontColor(
                            this.gameSettings.gameSpeedPercent === pct
                              ? contrastOnColor(this.tunedGameAccent())
                              : this.palette().textSecondary
                          )
                          .backgroundColor(
                            this.gameSettings.gameSpeedPercent === pct
                              ? this.tunedGameAccent()
                              : this.palette().surfaceVariant
                          )
                          .borderRadius(10)
                          .onClick(() => {
                            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                            next.gameSpeedPercent = pct;
                            this.persistSettings(next);
                          })
                      }, (pct: number) => pct.toString())
                    }
                    .width('100%')
                  }
                  .width('100%')
                  .padding(14)
                  .borderRadius(16)
                  .backgroundColor(this.palette().surface)
                  .border({ width: 1, color: this.palette().cardBorder })

                  // Audio Mixer Summary & Sliders
                  Column({ space: 8 }) {
                    Row({ space: 8 }) {
                      Image($r('app.media.ic_volume_up'))
                        .width(18)
                        .height(18)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.tunedGameAccent())
                      Text('独立音频混音')
                        .fontSize(14.5)
                        .fontWeight(FontWeight.Bold)
                        .fontColor(this.palette().textPrimary)
                        .layoutWeight(1)
                    }
                    .width('100%')
                    .alignItems(VerticalAlign.Center)

                    Text(this.audioMixerSummary())
                      .fontSize(11.5)
                      .fontFamily('monospace')
                      .fontColor(this.palette().textMuted)
                      .width('100%')

                    // Master Volume
                    Row() {
                      Text('主音量')
                        .fontSize(13)
                        .fontColor(this.palette().textSecondary)
                        .width(50)
                      Slider({ value: this.gameSettings.audioMixer.master, min: 0, max: 200, step: 5 })
                        .layoutWeight(1)
                        .selectedColor(this.tunedGameAccent())
                        .onChange((v: number, _mode: SliderChangeMode) => {
                          const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                          next.audioMixer.master = Math.round(v);
                          this.persistSettings(next);
                        })
                      Text(this.gameSettings.audioMixer.master.toString() + '%')
                        .fontSize(12)
                        .fontFamily('monospace')
                        .fontColor(this.palette().textPrimary)
                        .width(44)
                        .textAlign(TextAlign.End)
                    }
                    .width('100%')

                    // BGM Volume
                    Row() {
                      Text('BGM')
                        .fontSize(13)
                        .fontColor(this.palette().textSecondary)
                        .width(50)
                      Slider({ value: this.gameSettings.audioMixer.bgm, min: 0, max: 200, step: 5 })
                        .layoutWeight(1)
                        .selectedColor(this.tunedGameAccent())
                        .onChange((v: number, _mode: SliderChangeMode) => {
                          const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                          next.audioMixer.bgm = Math.round(v);
                          this.persistSettings(next);
                        })
                      Text(this.gameSettings.audioMixer.bgm.toString() + '%')
                        .fontSize(12)
                        .fontFamily('monospace')
                        .fontColor(this.palette().textPrimary)
                        .width(44)
                        .textAlign(TextAlign.End)
                    }
                    .width('100%')

                    // SE Volume
                    Row() {
                      Text('音效')
                        .fontSize(13)
                        .fontColor(this.palette().textSecondary)
                        .width(50)
                      Slider({ value: this.gameSettings.audioMixer.se, min: 0, max: 200, step: 5 })
                        .layoutWeight(1)
                        .selectedColor(this.tunedGameAccent())
                        .onChange((v: number, _mode: SliderChangeMode) => {
                          const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                          next.audioMixer.se = Math.round(v);
                          this.persistSettings(next);
                        })
                      Text(this.gameSettings.audioMixer.se.toString() + '%')
                        .fontSize(12)
                        .fontFamily('monospace')
                        .fontColor(this.palette().textPrimary)
                        .width(44)
                        .textAlign(TextAlign.End)
                    }
                    .width('100%')

                    // Voice Volume
                    Row() {
                      Text('语音')
                        .fontSize(13)
                        .fontColor(this.palette().textSecondary)
                        .width(50)
                      Slider({ value: this.gameSettings.audioMixer.voice, min: 0, max: 200, step: 5 })
                        .layoutWeight(1)
                        .selectedColor(this.tunedGameAccent())
                        .onChange((v: number, _mode: SliderChangeMode) => {
                          const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                          next.audioMixer.voice = Math.round(v);
                          this.persistSettings(next);
                        })
                      Text(this.gameSettings.audioMixer.voice.toString() + '%')
                        .fontSize(12)
                        .fontFamily('monospace')
                        .fontColor(this.palette().textPrimary)
                        .width(44)
                        .textAlign(TextAlign.End)
                    }
                    .width('100%')
                  }
                  .width('100%')
                  .padding(14)
                  .borderRadius(16)
                  .backgroundColor(this.palette().surface)
                  .border({ width: 1, color: this.palette().cardBorder })
                }
              }
              .width('100%')
            }
            .constraintSize({ maxHeight: 400 })
            .width('100%')

            Button('完成')
              .width('100%')
              .height(42)
              .fontSize(14.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(contrastOnColor(this.tunedGameAccent()))
              .backgroundColor(this.tunedGameAccent())
              .borderRadius(14)
              .onClick(() => {
                this.showModifierDialog = false;
              })
          }
          .width('92%')
          .constraintSize({ maxWidth: 460 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
        .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
      }

      if (this.privacyLocked) {
        AppLockOverlay({
          themePalette: this.palette()
        })
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette().background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}
