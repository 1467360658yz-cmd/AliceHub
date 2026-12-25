import { promptAction, router } from '@kit.ArkUI';
import {
  ALICEHUB_REPO_URL,
  AppLanguage,
  CatalogFilter,
  catalogFilterLabel,
  CatalogSort,
  catalogSortLabel,
  cloneGlobalSettings,
  ColorPaletteKey,
  createDefaultGlobalSettings,
  GlobalSettings,
  StorageLocationStatus,
  ThemeMode,
  themeModeLabel,
  UpdateCheckResult,
  UpdateReleaseInfo
} from '../model/Types';
import {
  ALL_PALETTE_KEYS,
  colorPaletteLabel,
  colorPaletteShortLabel,
  formatBytes,
  getPaletteSwatchColors,
  PaletteSwatchColors,
  resolveActivePalette,
  ThemePalette
} from '../model/Theme';
import { SettingsService } from '../services/SettingsService';
import { PrivacyService } from '../services/PrivacyService';
import { GameStorageService } from '../services/GameStorageService';
import { AiTranslateService } from '../services/AiTranslateService';
import { UpdateCheckService } from '../services/UpdateCheckService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { DisclaimerDialog } from '../components/DisclaimerDialog';
import {
  AndroidTopBar,
  ActionRowItem,
  CardDivider,
  CustomPaletteDialog,
  SectionHeader,
  ToggleRowItem,
  TonalIconBox,
  TouchGuideDialog,
  TriTonePaletteSwatch
} from '../components/AndroidUiKit';
import { AiTranslateSheet } from '../components/AiTranslateSheet';
import { WebDavSettingsSheet } from '../components/WebDavSettingsSheet';
import { AppLockOverlay, PrivacySettingsModal } from '../components/PrivacyDialog';

interface ThemeModeOption {
  key: ThemeMode;
  label: string;
}

interface LanguageOption {
  key: AppLanguage;
  label: string;
}

interface SortOption {
  key: CatalogSort;
  label: string;
}

interface FilterOption {
  key: CatalogFilter;
  label: string;
}

const THEME_MODE_OPTIONS: ThemeModeOption[] = [
  { key: 'auto', label: '自动' },
  { key: 'light', label: '亮色' },
  { key: 'dark', label: '深色' }
];

const LANGUAGE_OPTIONS: LanguageOption[] = [
  { key: 'system', label: '跟随系统' },
  { key: 'zh', label: '简体中文' },
  { key: 'ja', label: '日本語' },
  { key: 'en', label: 'English' }
];

const SORT_OPTIONS: SortOption[] = [
  { key: 'default', label: '默认（目录顺序）' },
  { key: 'name', label: '名称（升序）' },
  { key: 'rating', label: '评分（高到低）' },
  { key: 'releaseDate', label: '发行时间（由新到旧）' }
];

const FILTER_OPTIONS: FilterOption[] = [
  { key: 'all', label: '全部' },
  { key: 'favorite', label: '收藏' },
  { key: 'installed', label: '已安装' },
  { key: 'xsystem4', label: 'System 4' },
  { key: 'xsystem35', label: 'System 3.5' },
  { key: 'system3', label: 'System 1-3' }
];

const CONCURRENCY_QUICK_OPTIONS: number[] = [2, 4, 8, 12, 16];

const OPEN_SOURCE_LICENSES_TEXT: string =
  'AliceHub HarmonyOS NEXT 版基于以下开源项目构建：\n\n' +
  '• xsystem4 — GNU General Public License v2.0+\n' +
  '• xsystem35 — GNU General Public License v2.0+\n' +
  '• system3-sdl2 — MIT License\n' +
  '• SDL3 (OpenHarmony Port) — zlib License\n' +
  '• libarchive — BSD 2-Clause License\n' +
  '• FreeType / HarfBuzz / libwebp / libpng / libjpeg-turbo / zlib — 各自开源协议\n\n' +
  '完整开源源码与第三方许可证文本请访问项目 GitHub 仓库。';

const HARMONYOS_INSTALL_GUIDE_TEXT: string =
  'HarmonyOS NEXT 自签名与开发者模式安装说明：\n\n' +
  '1. 开启开发者模式：在手机「设置 → 关于本机」连续点击软件版本 7 次，然后在「设置 → 系统 → 开发者选项」中开启「USB 调试」。\n' +
  '2. 使用 DevEco Studio 自动签名：导入 ohos 目录，登录华为开发者账号，在 File → Project Structure → Signing Configs 勾选「Automatically generate signature」。\n' +
  '3. 命令行签名安装：使用官方签名工具对未签名 HAP (entry-default-unsigned.hap) 完成调试签名后，连接电脑执行：\n' +
  '   hdc install entry-default-signed.hap\n' +
  '4. 游戏储存路径：默认保存在「我的手机/Download/<包名>/games」（可在设置 → 储存位置切换），也可通过首页右下角「+」导入压缩包或本地目录。';

@Entry
@Component
struct SettingsPage {
  @State private screenInset: number = 16;
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_settings_rev') settingsRev: number = 0;
  @StorageProp('alicehub_privacy_locked') privacyLocked: boolean = false;

  @State private settings: GlobalSettings = createDefaultGlobalSettings();
  @State private gamesSizeBytes: number = 0;
  @State private savesSizeBytes: number = 0;
  @State private cacheSizeBytes: number = 0;

  @State private checkingUpdate: boolean = false;
  @State private updateDialogTitle: string = '';
  @State private updateDialogSummary: string = '';
  @State private latestRelease: UpdateReleaseInfo | null = null;
  @State private showUpdateDialog: boolean = false;

  @State private activePicker: string = '';
  @State private concurrencyDraft: number = 8;
  @State private storageStatus: StorageLocationStatus = 'private';
  @State private storageDisplayPath: string = '应用专属目录';
  @State private storagePublicPathHint: string = '我的手机/Download/io.github.alicehub';
  @State private storageLastError: string = '';
  @State private storageDraftPublic: boolean = true;
  @State private updatingStorage: boolean = false;
  @State private moveProgress: string = '';
  @State private onlineInstallToggleOn: boolean = false;
  @State private onlineInstallToggleRev: number = 0;
  @State private showAiSheet: boolean = false;
  @State private showWebDavSheet: boolean = false;
  @State private showPrivacyModal: boolean = false;
  @State private privacySummary: string = '未开启';
  @State private showLicensesDialog: boolean = false;
  @State private showAboutDialog: boolean = false;

  private disclaimerController: CustomDialogController | null = null;
  private customPaletteController: CustomDialogController | null = null;
  private touchGuideController: CustomDialogController | null = null;
  private pageDisappeared: boolean = false;
  private storageRefreshToken: number = 0;

  private palette(): ThemePalette {
    return resolveActivePalette(
      this.colorMode,
      this.themeMode,
      this.colorPalette,
      this.customPaletteColor
    );
  }

  aboutToAppear(): void {
    this.pageDisappeared = false;
    this.reloadData();
  }

  aboutToDisappear(): void {
    this.pageDisappeared = true;
    this.storageRefreshToken++;
  }

  onPageShow(): void {
    this.reloadData();
  }

  onBackPress(): boolean {
    if (this.privacyLocked) {
      return true;
    }
    if (this.showPrivacyModal) {
      this.showPrivacyModal = false;
      this.reloadData();
      return true;
    }
    if (this.updatingStorage) {
      promptAction.showToast({ message: '正在准备储存目录，请稍候' });
      return true;
    }
    if (this.showAiSheet) {
      this.showAiSheet = false;
      this.reloadData();
      return true;
    }
    if (this.showWebDavSheet) {
      this.showWebDavSheet = false;
      this.reloadData();
      return true;
    }
    if (this.activePicker.length > 0) {
      this.activePicker = '';
      return true;
    }
    if (this.showUpdateDialog) {
      this.showUpdateDialog = false;
      return true;
    }
    if (this.showLicensesDialog) {
      this.showLicensesDialog = false;
      return true;
    }
    if (this.showAboutDialog) {
      this.showAboutDialog = false;
      return true;
    }
    return false;
  }

  private reloadData(): void {
    SettingsService.getInstance().ensureInit();
    this.settings = SettingsService.getInstance().getGlobalSettings();
    this.concurrencyDraft = this.settings.downloadConcurrency;
    this.onlineInstallToggleOn = this.settings.onlineInstallEnabled;
    this.privacySummary = PrivacyService.getInstance().formatSummary();
    this.refreshStorageLocationDisplay();
    this.refreshStorageStats();
  }

  private refreshStorageLocationDisplay(): void {
    try {
      const storage: GameStorageService = GameStorageService.getInstance();
      this.storageStatus = storage.getStorageModeStatus();
      this.storageDisplayPath = storage.getActiveDisplayPath();
      this.storagePublicPathHint = storage.getExpectedPublicDisplayPath();
      this.storageLastError = storage.getLastPublicStorageError();
    } catch (_err) {
      this.storageStatus = this.settings.prefersPublicStorage ? 'pending' : 'private';
      this.storageDisplayPath = '应用专属目录';
      this.storagePublicPathHint = '我的手机/Download/io.github.alicehub';
      this.storageLastError = '';
    }
  }

  private storageLocationValueText(): string {
    if (this.storageStatus === 'public') {
      return '公共储存';
    }
    if (this.storageStatus === 'pending') {
      return '待授权';
    }
    return '应用专属';
  }

  private openStorageLocationDialog(): void {
    this.refreshStorageLocationDisplay();
    this.storageDraftPublic = this.settings.prefersPublicStorage;
    this.activePicker = 'storage';
  }

  private async confirmManualMigration(): Promise<void> {
    if (this.updatingStorage || this.pageDisappeared) {
      return;
    }
    const directions: string[] = ['应用专属目录 → 公共目录', '公共目录 → 应用专属目录'];
    let toPublic: boolean = false;
    try {
      const choice = await promptAction.showActionMenu({
        title: '手动迁移',
        buttons: [
          { text: directions[0], color: this.palette().accent },
          { text: directions[1], color: this.palette().accent }
        ]
      });
      if (this.pageDisappeared || (choice.index !== 0 && choice.index !== 1)) {
        return;
      }
      toPublic = choice.index === 0;
      const confirm = await promptAction.showDialog({
        title: directions[choice.index],
        message: '迁移已安装的游戏、存档和截图。公共目录：' + this.storagePublicPathHint +
          '。请预留足够空间，迁移期间不要修改文件。同名内容冲突时停止。校验通过后切换储存位置并删除原件。卸载应用会删除专属目录中的文件。',
        buttons: [
          { text: '取消', color: this.palette().textSecondary },
          { text: '开始迁移', color: this.palette().accent }
        ]
      });
      if (confirm.index !== 1 || this.pageDisappeared || this.updatingStorage) {
        return;
      }
    } catch (_err) {
      return;
    }
    this.updatingStorage = true;
    this.moveProgress = '正在检查储存目录…';
    let message: string = '';
    try {
      const result = await GameStorageService.getInstance().migrateManually(toPublic,
        (name: string, completed: number, total: number): void => {
          if (!this.pageDisappeared) {
            this.moveProgress = '正在迁移 ' + completed.toString() + '/' + total.toString() + '  ' + name;
          }
        });
      if (result.count === 0) {
        message = '来源目录没有可迁移的数据。储存位置未更改。';
      } else if (result.retained > 0) {
        message = '已切换储存位置。' + result.retained.toString() + ' 项原件有变化或未能清理，请核对两边的文件。';
      } else {
        message = '已迁移 ' + result.count.toString() + ' 项，储存位置已切换。';
      }
    } catch (err) {
      message = '迁移未完成。' + (err instanceof Error ? err.message : String(err));
    }
    if (this.pageDisappeared) {
      return;
    }
    this.moveProgress = '';
    this.updatingStorage = false;
    this.activePicker = '';
    this.reloadData();
    promptAction.showDialog({
      title: '手动迁移',
      message: message,
      buttons: [{ text: '确定', color: this.palette().accent }]
    }).catch((_err: Error) => {});
  }

  private applyStorageLocationSelection(): void {
    if (this.updatingStorage) {
      return;
    }
    const usePublic: boolean = this.storageDraftPublic;
    const needForceAuth: boolean = usePublic && this.storageStatus !== 'public';
    this.updatingStorage = true;
    GameStorageService.getInstance().setUsePublicStorage(usePublic, needForceAuth)
      .then((ready: boolean) => {
        if (this.pageDisappeared) {
          return;
        }
        this.updatingStorage = false;
        this.settings = SettingsService.getInstance().getGlobalSettings();
        this.refreshStorageLocationDisplay();
        this.refreshStorageStats();
        this.activePicker = '';
        if (usePublic) {
          if (ready) {
            promptAction.showToast({ message: '共享储存已就绪：' + this.storagePublicPathHint });
          } else {
            const errHint: string = this.storageLastError.length > 0
              ? this.storageLastError
              : '未完成公共下载目录授权，已暂用应用专属目录';
            promptAction.showToast({ message: errHint });
          }
        } else {
          promptAction.showToast({ message: '已切换为应用专属目录（原游戏文件保留在原位）' });
        }
      })
      .catch((err: Error) => {
        if (this.pageDisappeared) {
          return;
        }
        this.updatingStorage = false;
        this.settings = SettingsService.getInstance().getGlobalSettings();
        this.refreshStorageLocationDisplay();
        promptAction.showToast({ message: '切换储存位置失败：' + err.message });
      });
  }

  private async refreshStorageStats(): Promise<void> {
    const reqToken: number = ++this.storageRefreshToken;
    let gamesBytes: number = 0;
    let savesBytes: number = 0;
    let cacheBytes: number = 0;
    try {
      gamesBytes = await GameStorageService.getInstance().getTotalGamesSizeBytesAsync();
      savesBytes = await GameStorageService.getInstance().getTotalSavesSizeBytesAsync();
    } catch (_e) {
      gamesBytes = 0;
      savesBytes = 0;
    }
    try {
      cacheBytes = await SettingsService.getInstance().getCacheSizeBytesAsync();
    } catch (_e) {
      cacheBytes = 0;
    }
    if (this.pageDisappeared || reqToken !== this.storageRefreshToken) {
      return;
    }
    this.gamesSizeBytes = gamesBytes;
    this.savesSizeBytes = savesBytes;
    this.cacheSizeBytes = cacheBytes;
  }

  private saveSettings(next: GlobalSettings, showToast: boolean = false): void {
    this.settings = cloneGlobalSettings(next);
    this.onlineInstallToggleOn = this.settings.onlineInstallEnabled;
    SettingsService.getInstance().saveGlobalSettings(this.settings);
    if (showToast) {
      promptAction.showToast({ message: '设置已保存' });
    }
  }

  private languageLabel(lang: AppLanguage): string {
    for (let i = 0; i < LANGUAGE_OPTIONS.length; i++) {
      if (LANGUAGE_OPTIONS[i].key === lang) {
        return LANGUAGE_OPTIONS[i].label;
      }
    }
    return '跟随系统';
  }

  private swatchColorsFor(key: ColorPaletteKey): PaletteSwatchColors {
    return getPaletteSwatchColors(key, this.palette().isDark, this.settings.customPaletteColor);
  }

  private openCustomPaletteDialog(): void {
    this.customPaletteController = new CustomDialogController({
      builder: CustomPaletteDialog({
        colorMode: this.colorMode,
        initialSeedHex: this.settings.customPaletteColor,
        onApplyColor: (seedHex: string) => {
          const next: GlobalSettings = cloneGlobalSettings(this.settings);
          next.colorPalette = 'custom';
          next.customPaletteColor = seedHex;
          this.saveSettings(next, true);
        }
      }),
      autoCancel: true,
      customStyle: true
    });
    this.customPaletteController.open();
  }

  private handleSelectPalette(key: ColorPaletteKey): void {
    if (key === 'custom') {
      this.openCustomPaletteDialog();
      return;
    }
    const next: GlobalSettings = cloneGlobalSettings(this.settings);
    next.colorPalette = key;
    this.saveSettings(next, false);
  }

  private resetOnlineInstallToggleOff(): void {
    if (!this.settings.onlineInstallEnabled) {
      this.onlineInstallToggleOn = false;
      this.onlineInstallToggleRev += 1;
    }
  }

  private handleOnlineInstallToggle(nextChecked: boolean): void {
    if (nextChecked) {
      if (this.settings.onlineInstallEnabled) {
        this.onlineInstallToggleOn = true;
        return;
      }
      this.onlineInstallToggleOn = true;
      this.disclaimerController = new CustomDialogController({
        builder: DisclaimerDialog({
          colorMode: this.colorMode,
          onAgree: () => {
            const next: GlobalSettings = cloneGlobalSettings(this.settings);
            next.onlineInstallEnabled = true;
            next.onlineDisclaimerAgreed = true;
            this.saveSettings(next, true);
          },
          onCancel: () => {
            this.resetOnlineInstallToggleOff();
          }
        }),
        cancel: () => {
          this.resetOnlineInstallToggleOff();
        },
        autoCancel: true,
        customStyle: true
      });
      this.disclaimerController.open();
      return;
    }
    if (!this.settings.onlineInstallEnabled) {
      this.onlineInstallToggleOn = false;
      return;
    }
    const next: GlobalSettings = cloneGlobalSettings(this.settings);
    next.onlineInstallEnabled = false;
    next.onlineDisclaimerAgreed = false;
    this.saveSettings(next, false);
  }

  private handleCheckUpdates(): void {
    if (this.checkingUpdate) {
      return;
    }
    this.checkingUpdate = true;
    this.latestRelease = null;

    UpdateCheckService.getInstance().checkLatestRelease()
      .then((res: UpdateCheckResult) => {
        this.checkingUpdate = false;
        this.latestRelease = res.release;
        if (res.status === 'update_available' && res.release !== null) {
          this.updateDialogTitle = '发现新版本 ' + res.release.tag;
          this.updateDialogSummary = (res.release.publishedAt.length > 0 ? '发布时间: ' + res.release.publishedAt + '\n\n' : '') +
            (res.release.notes.length > 0 ? res.release.notes : '请前往 GitHub Releases 页面下载最新版本。');
          this.showUpdateDialog = true;
        } else if (res.status === 'up_to_date') {
          this.updateDialogTitle = '当前已是最新版本';
          this.updateDialogSummary = '当前安装版本 ' + UpdateCheckService.getInstance().getBuildInfo().versionName +
            (res.release !== null && res.release.notes.length > 0 ? '\n\n最新发行说明：\n' + res.release.notes : '');
          this.showUpdateDialog = true;
        } else {
          promptAction.showToast({
            message: res.errorMessage.length > 0 ? res.errorMessage : '检查更新失败'
          });
        }
      })
      .catch((err: Error) => {
        this.checkingUpdate = false;
        promptAction.showToast({ message: '检查更新失败: ' + err.message });
      });
  }

  private confirmClearCache(): void {
    promptAction.showDialog({
      title: '清空缓存',
      message: '确定清空全部缓存吗？将释放 ' + formatBytes(this.cacheSizeBytes) + ' 空间，包含临时文件与未完成的下载缓存。',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '清空缓存', color: this.palette().accent }
      ]
    }).then((res: promptAction.ShowDialogSuccessResponse) => {
      if (res.index === 1) {
        SettingsService.getInstance().clearCacheAsync().then(() => {
          AiTranslateService.getInstance().clearCache();
          if (!this.pageDisappeared) {
            this.refreshStorageStats();
            promptAction.showToast({ message: '已清空缓存' });
          }
        }).catch((err: Error) => {
          if (!this.pageDisappeared) {
            promptAction.showToast({ message: '清空缓存失败: ' + err.message });
          }
        });
      }
    }).catch((_e: Error) => {
      // Cancelled
    });
  }

  private openTouchGuide(): void {
    this.touchGuideController = new CustomDialogController({
      builder: TouchGuideDialog({
        colorMode: this.colorMode,
        initialEngine: 'xsystem4',
        accentHex: ''
      }),
      autoCancel: true,
      customStyle: true
    });
    this.touchGuideController.open();
  }

  private openUrl(url: string): void {
    OfficialStoreService.getInstance().openExternalUrl(url).catch((err: Error) => {
      promptAction.showToast({ message: '打开链接失败: ' + err.message });
    });
  }

  private aiSummaryValue(): string {
    const m: string = this.settings.aiModel.trim();
    return m.length > 0 ? m : '未配置';
  }

  private webDavSummaryValue(): string {
    if (this.settings.webDavUrl.trim().length === 0) {
      return '未配置';
    }
    const protoLabel: string = this.settings.syncProtocol === 'smb'
      ? 'SMB'
      : this.settings.syncProtocol === 'sftp'
        ? 'SFTP'
        : this.settings.syncProtocol === 'ftp'
          ? 'FTP'
          : this.settings.syncProtocol === 'nfs'
            ? 'NFS'
            : 'WebDAV';
    return protoLabel + ' · ' + (this.settings.webDavEnabled ? '已开启' : '已配置');
  }

  private storageSubtitleText(): string {
    return '游戏 ' + formatBytes(this.gamesSizeBytes) + ' · 存档 ' + formatBytes(this.savesSizeBytes);
  }

  private currentVersionValue(): string {
    if (this.checkingUpdate) {
      return '检查中…';
    }
    return UpdateCheckService.getInstance().getBuildInfo().versionName;
  }

  private currentCommitValue(): string {
    return UpdateCheckService.getInstance().getBuildInfo().commit;
  }

  build() {
    Stack() {
      Column() {
        // Flat Top App Bar
        AndroidTopBar({
          titleText: '设置',
          palette: this.palette(),
          screenInset: $screenInset,
          onBack: () => {
            router.back();
          }
        })

        Scroll() {
          Column() {
            // Section 1: 外观与显示
            SectionHeader({
              headerTitle: '外观与显示',
              topSpacing: 8,
              palette: this.palette()
            })

            Column() {
              ActionRowItem({
                iconRes: $r('app.media.ic_theme'),
                rowTitle: '主题',
                rowValue: themeModeLabel(this.settings.themeMode),
                palette: this.palette(),
                onRowClick: () => {
                  this.activePicker = 'theme';
                }
              })

              CardDivider({ palette: this.palette() })

              // Palette row + inline horizontal TriTonePaletteSwatch strip
              Column() {
                ActionRowItem({
                  iconRes: $r('app.media.ic_palette'),
                  rowTitle: '主题配色',
                  rowValue: colorPaletteLabel(this.settings.colorPalette, this.settings.customPaletteColor),
                  valueBadgeTone: 'primary',
                  palette: this.palette(),
                  onRowClick: () => {
                    this.openCustomPaletteDialog();
                  }
                })

                Scroll() {
                  Row({ space: 4 }) {
                    ForEach(ALL_PALETTE_KEYS, (pKey: ColorPaletteKey) => {
                      TriTonePaletteSwatch({
                        swatchPrimary: this.swatchColorsFor(pKey).primary,
                        swatchOnPrimary: this.swatchColorsFor(pKey).onPrimary,
                        swatchTonal: this.swatchColorsFor(pKey).tonalBg,
                        swatchCanvas: this.swatchColorsFor(pKey).canvasBg,
                        swatchLabel: colorPaletteShortLabel(pKey),
                        isSelected: this.settings.colorPalette === pKey,
                        swatchSize: 48,
                        tileWidth: 62,
                        palette: this.palette(),
                        onSwatchTap: () => {
                          this.handleSelectPalette(pKey);
                        }
                      })
                    }, (pKey: ColorPaletteKey) => pKey)
                  }
                  .padding({ left: 12, right: 12, top: 2, bottom: 12 })
                  .alignItems(VerticalAlign.Center)
                }
                .scrollable(ScrollDirection.Horizontal)
                .scrollBar(BarState.Off)
                .width('100%')
              }
              .width('100%')

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_language'),
                rowTitle: '语言',
                rowValue: this.languageLabel(this.settings.language),
                palette: this.palette(),
                onRowClick: () => {
                  this.activePicker = 'language';
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_sort'),
                rowTitle: '游戏排序',
                rowValue: catalogSortLabel(this.settings.defaultSort),
                palette: this.palette(),
                onRowClick: () => {
                  this.activePicker = 'sort';
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_home'),
                rowTitle: '默认主页',
                rowValue: catalogFilterLabel(this.settings.defaultHomeFilter),
                palette: this.palette(),
                onRowClick: () => {
                  this.activePicker = 'filter';
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_privacy_lock'),
                rowTitle: '隐私设置',
                rowValue: this.privacySummary,
                palette: this.palette(),
                onRowClick: () => {
                  this.showPrivacyModal = true;
                }
              })
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            // Section 2: 下载与储存
            SectionHeader({
              headerTitle: '下载与储存',
              topSpacing: 16,
              palette: this.palette()
            })

            Column() {
              ForEach([this.onlineInstallToggleRev], (_rev: number) => {
                ToggleRowItem({
                  iconRes: $r('app.media.ic_cloud_download'),
                  rowTitle: '在线安装',
                  isChecked: this.onlineInstallToggleOn,
                  palette: this.palette(),
                  onToggleChange: (checked: boolean) => {
                    this.handleOnlineInstallToggle(checked);
                  }
                })
              }, (rev: number) => 'online_install_' + rev.toString())

              CardDivider({ palette: this.palette() })

              ToggleRowItem({
                iconRes: $r('app.media.ic_download'),
                rowTitle: '检查更新',
                isChecked: this.settings.autoCheckUpdates,
                palette: this.palette(),
                onToggleChange: (checked: boolean) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.autoCheckUpdates = checked;
                  this.saveSettings(next, false);
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_refresh'),
                rowTitle: '立即检查更新',
                rowValue: this.currentVersionValue(),
                rowEnabled: !this.checkingUpdate,
                palette: this.palette(),
                onRowClick: () => {
                  this.handleCheckUpdates();
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_download_concurrency'),
                rowTitle: '下载并发数',
                rowValue: this.settings.downloadConcurrency.toString() + ' 并发',
                palette: this.palette(),
                onRowClick: () => {
                  this.concurrencyDraft = this.settings.downloadConcurrency;
                  this.activePicker = 'concurrency';
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_language'),
                rowTitle: 'AI 机器翻译',
                rowValue: this.aiSummaryValue(),
                palette: this.palette(),
                onRowClick: () => {
                  this.showAiSheet = true;
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_cloud_sync'),
                rowTitle: '存档云同步',
                rowValue: this.webDavSummaryValue(),
                palette: this.palette(),
                onRowClick: () => {
                  this.showWebDavSheet = true;
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_folder_open'),
                rowTitle: '储存位置',
                rowSubtitle: this.storageDisplayPath,
                rowValue: this.storageLocationValueText(),
                palette: this.palette(),
                onRowClick: () => {
                  this.openStorageLocationDialog();
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_clear_cache'),
                rowTitle: '清空缓存',
                rowSubtitle: this.storageSubtitleText(),
                rowValue: formatBytes(this.cacheSizeBytes),
                palette: this.palette(),
                onRowClick: () => {
                  this.confirmClearCache();
                }
              })
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            // Section 3: 游戏
            SectionHeader({
              headerTitle: '游戏',
              topSpacing: 16,
              palette: this.palette()
            })

            Column() {
              ToggleRowItem({
                iconRes: $r('app.media.ic_keep_screen_on'),
                rowTitle: '游戏中保持屏幕常亮',
                isChecked: this.settings.keepScreenOn,
                palette: this.palette(),
                onToggleChange: (checked: boolean) => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.keepScreenOn = checked;
                  this.saveSettings(next, false);
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_touch_guide'),
                rowTitle: '触屏操作说明',
                palette: this.palette(),
                onRowClick: () => {
                  this.openTouchGuide();
                }
              })
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            // Section 4: 其他
            SectionHeader({
              headerTitle: '其他',
              topSpacing: 16,
              palette: this.palette()
            })

            Column() {
              ActionRowItem({
                iconRes: $r('app.media.ic_licenses'),
                rowTitle: '开源许可证',
                palette: this.palette(),
                onRowClick: () => {
                  this.showLicensesDialog = true;
                }
              })

              CardDivider({ palette: this.palette() })

              ActionRowItem({
                iconRes: $r('app.media.ic_info'),
                rowTitle: '关于',
                rowValue: this.currentCommitValue(),
                palette: this.palette(),
                onRowClick: () => {
                  this.showAboutDialog = true;
                }
              })
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)
          }
          .padding({ left: this.screenInset, right: this.screenInset, top: 4, bottom: 28 })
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

      // Radio Picker Dialogs (Theme Mode / Language / Default Sort / Default Home Filter / Download Concurrency)
      if (this.activePicker === 'theme') {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.activePicker = '';
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_theme'), palette: this.palette() })
              Text('主题')
                .fontSize(19)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ForEach(THEME_MODE_OPTIONS, (opt: ThemeModeOption, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette(), insetHorizontal: 16 })
                  }
                  Row() {
                    Text(opt.label)
                      .fontSize(15)
                      .fontWeight(this.settings.themeMode === opt.key ? FontWeight.Bold : FontWeight.Medium)
                      .fontColor(this.settings.themeMode === opt.key ? this.palette().accent : this.palette().textPrimary)
                      .layoutWeight(1)
                    if (this.settings.themeMode === opt.key) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.palette().accent)
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 54 })
                  .padding({ left: 16, right: 16 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    const next: GlobalSettings = cloneGlobalSettings(this.settings);
                    next.themeMode = opt.key;
                    this.saveSettings(next, false);
                    this.activePicker = '';
                  })
                }
                .width('100%')
              }, (opt: ThemeModeOption) => opt.key)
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
                this.activePicker = '';
              })
          }
          .width('90%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      if (this.activePicker === 'language') {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.activePicker = '';
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_language'), palette: this.palette() })
              Text('语言')
                .fontSize(19)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ForEach(LANGUAGE_OPTIONS, (opt: LanguageOption, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette(), insetHorizontal: 16 })
                  }
                  Row() {
                    Text(opt.label)
                      .fontSize(15)
                      .fontWeight(this.settings.language === opt.key ? FontWeight.Bold : FontWeight.Medium)
                      .fontColor(this.settings.language === opt.key ? this.palette().accent : this.palette().textPrimary)
                      .layoutWeight(1)
                    if (this.settings.language === opt.key) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.palette().accent)
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 54 })
                  .padding({ left: 16, right: 16 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    const next: GlobalSettings = cloneGlobalSettings(this.settings);
                    next.language = opt.key;
                    this.saveSettings(next, true);
                    this.activePicker = '';
                  })
                }
                .width('100%')
              }, (opt: LanguageOption) => opt.key)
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
                this.activePicker = '';
              })
          }
          .width('90%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      if (this.activePicker === 'sort') {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.activePicker = '';
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_sort'), palette: this.palette() })
              Text('游戏排序')
                .fontSize(19)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ForEach(SORT_OPTIONS, (opt: SortOption, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette(), insetHorizontal: 16 })
                  }
                  Row() {
                    Text(opt.label)
                      .fontSize(15)
                      .fontWeight(this.settings.defaultSort === opt.key ? FontWeight.Bold : FontWeight.Medium)
                      .fontColor(this.settings.defaultSort === opt.key ? this.palette().accent : this.palette().textPrimary)
                      .layoutWeight(1)
                    if (this.settings.defaultSort === opt.key) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.palette().accent)
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 54 })
                  .padding({ left: 16, right: 16 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    const next: GlobalSettings = cloneGlobalSettings(this.settings);
                    next.defaultSort = opt.key;
                    this.saveSettings(next, false);
                    this.activePicker = '';
                  })
                }
                .width('100%')
              }, (opt: SortOption) => opt.key)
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
                this.activePicker = '';
              })
          }
          .width('90%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      if (this.activePicker === 'filter') {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.activePicker = '';
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_home'), palette: this.palette() })
              Text('默认主页')
                .fontSize(19)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              ForEach(FILTER_OPTIONS, (opt: FilterOption, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette(), insetHorizontal: 16 })
                  }
                  Row() {
                    Text(opt.label)
                      .fontSize(15)
                      .fontWeight(this.settings.defaultHomeFilter === opt.key ? FontWeight.Bold : FontWeight.Medium)
                      .fontColor(this.settings.defaultHomeFilter === opt.key ? this.palette().accent : this.palette().textPrimary)
                      .layoutWeight(1)
                    if (this.settings.defaultHomeFilter === opt.key) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.palette().accent)
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 52 })
                  .padding({ left: 16, right: 16 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    const next: GlobalSettings = cloneGlobalSettings(this.settings);
                    next.defaultHomeFilter = opt.key;
                    this.saveSettings(next, false);
                    this.activePicker = '';
                  })
                }
                .width('100%')
              }, (opt: FilterOption) => opt.key)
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
                this.activePicker = '';
              })
          }
          .width('90%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      if (this.activePicker === 'concurrency') {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.activePicker = '';
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_download_concurrency'), palette: this.palette() })
              Column({ space: 2 }) {
                Text('下载并发数')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('控制在线安装时的并行下载线程数 (1 ~ 16)')
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column({ space: 10 }) {
              Row() {
                Text('当前并发数')
                  .fontSize(14)
                  .fontColor(this.palette().textSecondary)
                  .layoutWeight(1)
                Text(this.concurrencyDraft.toString() + ' 并发')
                  .fontSize(16)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.palette().accent)
              }
              .width('100%')

              Slider({
                value: this.concurrencyDraft,
                min: 1,
                max: 16,
                step: 1,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.palette().accent)
                .trackColor(this.palette().surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  this.concurrencyDraft = Math.max(1, Math.min(16, Math.round(val)));
                })

              Row({ space: 8 }) {
                ForEach(CONCURRENCY_QUICK_OPTIONS, (n: number) => {
                  Text(n.toString())
                    .layoutWeight(1)
                    .height(34)
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .textAlign(TextAlign.Center)
                    .fontColor(this.concurrencyDraft === n ? this.palette().onAccent : this.palette().textSecondary)
                    .backgroundColor(this.concurrencyDraft === n ? this.palette().accent : this.palette().surfaceVariant)
                    .borderRadius(10)
                    .onClick(() => {
                      this.concurrencyDraft = n;
                    })
                }, (n: number) => n.toString())
              }
              .width('100%')
            }
            .width('100%')
            .padding(14)
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })

            Row({ space: 10 }) {
              Button('取消')
                .layoutWeight(1)
                .height(42)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().btnTonal)
                .borderRadius(14)
                .onClick(() => {
                  this.activePicker = '';
                })

              Button('确定')
                .layoutWeight(1)
                .height(42)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().onAccent)
                .backgroundColor(this.palette().accent)
                .borderRadius(14)
                .onClick(() => {
                  const next: GlobalSettings = cloneGlobalSettings(this.settings);
                  next.downloadConcurrency = this.concurrencyDraft;
                  this.saveSettings(next, true);
                  this.activePicker = '';
                })
            }
            .width('100%')
          }
          .width('90%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // Storage Location Picker Dialog (Android SettingsActivity.showStorageLocationDialog parity)
      if (this.activePicker === 'storage') {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              if (!this.updatingStorage) {
                this.activePicker = '';
              }
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_folder_open'), palette: this.palette() })
              Text('储存位置')
                .fontSize(19)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
              Button('手动迁移')
                .fontSize(14)
                .fontColor(this.palette().accent)
                .backgroundColor(this.palette().btnTonal)
                .enabled(!this.updatingStorage)
                .onClick(() => {
                  this.confirmManualMigration();
                })
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              // Option 1: Public Download/<bundleName>/ directory
              Column({ space: 6 }) {
                Row({ space: 10 }) {
                  Text('公共储存目录（推荐）')
                    .fontSize(15)
                    .fontWeight(this.storageDraftPublic ? FontWeight.Bold : FontWeight.Medium)
                    .fontColor(this.storageDraftPublic ? this.palette().accent : this.palette().textPrimary)
                    .layoutWeight(1)
                  if (this.storageDraftPublic) {
                    Image($r('app.media.ic_check'))
                      .width(20)
                      .height(20)
                      .objectFit(ImageFit.Contain)
                      .fillColor(this.palette().accent)
                  }
                }
                .width('100%')
                .alignItems(VerticalAlign.Center)

                Text(this.storagePublicPathHint)
                  .fontSize(12.5)
                  .fontColor(this.palette().accent)
                  .width('100%')

                Text('• 在系统文件管理「Download」中直接可见，方便管理游戏、补丁与备份\n• 卸载应用后仍保留此处游戏与存档\n• 切换时自动迁移旧版存档，不迁移已安装的游戏文件。要移动游戏，请使用“手动迁移”')
                  .fontSize(12)
                  .lineHeight(18)
                  .fontColor(this.palette().textSecondary)
                  .width('100%')
              }
              .width('100%')
              .padding({ left: 16, right: 16, top: 14, bottom: 14 })
              .onClick(() => {
                if (!this.updatingStorage) {
                  this.storageDraftPublic = true;
                }
              })

              CardDivider({ palette: this.palette(), insetHorizontal: 16 })

              // Option 2: Private app sandbox directory
              Column({ space: 6 }) {
                Row({ space: 10 }) {
                  Text('应用专属目录')
                    .fontSize(15)
                    .fontWeight(!this.storageDraftPublic ? FontWeight.Bold : FontWeight.Medium)
                    .fontColor(!this.storageDraftPublic ? this.palette().accent : this.palette().textPrimary)
                    .layoutWeight(1)
                  if (!this.storageDraftPublic) {
                    Image($r('app.media.ic_check'))
                      .width(20)
                      .height(20)
                      .objectFit(ImageFit.Contain)
                      .fillColor(this.palette().accent)
                  }
                }
                .width('100%')
                .alignItems(VerticalAlign.Center)

                Text('• 仅保存在应用私有目录，无需公共目录授权\n• 卸载 AliceHub 会删除此处的游戏和存档\n• 使用文件管理器或电脑备份、转移不方便')
                  .fontSize(12)
                  .lineHeight(18)
                  .fontColor(this.palette().textSecondary)
                  .width('100%')
              }
              .width('100%')
              .padding({ left: 16, right: 16, top: 14, bottom: 14 })
              .onClick(() => {
                if (!this.updatingStorage) {
                  this.storageDraftPublic = false;
                }
              })
            }
            .width('100%')
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .clip(true)

            if (this.storageLastError.length > 0 && this.storageDraftPublic) {
              Text(this.storageLastError)
                .fontSize(12)
                .lineHeight(17)
                .fontColor(this.palette().danger)
                .width('100%')
            }

            if (this.updatingStorage) {
              Row({ space: 10 }) {
                LoadingProgress()
                  .width(20)
                  .height(20)
                  .color(this.palette().accent)
                Text(this.moveProgress.length > 0 ? this.moveProgress : '正在准备共享储存并检查旧版存档…')
                  .layoutWeight(1)
                  .maxLines(2)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })
                  .fontSize(13)
                  .fontColor(this.palette().textSecondary)
              }
              .width('100%')
              .alignItems(VerticalAlign.Center)
            }

            Row({ space: 10 }) {
              Button('取消')
                .layoutWeight(1)
                .height(42)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().btnTonal)
                .borderRadius(14)
                .enabled(!this.updatingStorage)
                .onClick(() => {
                  this.activePicker = '';
                })

              Button(this.updatingStorage ? '处理中…' : '确定')
                .layoutWeight(1)
                .height(42)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().onAccent)
                .backgroundColor(this.palette().accent)
                .borderRadius(14)
                .enabled(!this.updatingStorage)
                .onClick(() => {
                  this.applyStorageLocationSelection();
                })
            }
            .width('100%')
          }
          .width('90%')
          .constraintSize({ maxWidth: 440 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // Release Notes / Update Check Result Dialog
      if (this.showUpdateDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showUpdateDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_download'), palette: this.palette() })
              Text(this.updateDialogTitle)
                .fontSize(19)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Scroll() {
              Text(this.updateDialogSummary)
                .fontSize(13)
                .lineHeight(20)
                .fontColor(this.palette().textSecondary)
                .width('100%')
            }
            .constraintSize({ maxHeight: 300 })
            .width('100%')
            .padding(14)
            .borderRadius(14)
            .backgroundColor(this.palette().surfaceVariant)
            .border({ width: 1, color: this.palette().divider })

            Row({ space: 10 }) {
              Button('关闭')
                .layoutWeight(1)
                .height(42)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().btnTonal)
                .borderRadius(14)
                .onClick(() => {
                  this.showUpdateDialog = false;
                })

              if (this.latestRelease !== null) {
                Button('前往 GitHub')
                  .layoutWeight(1)
                  .height(42)
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().onAccent)
                  .backgroundColor(this.palette().accent)
                  .borderRadius(14)
                  .onClick(() => {
                    const target: string = this.latestRelease !== null ? this.latestRelease.releaseUrl : ALICEHUB_REPO_URL;
                    this.showUpdateDialog = false;
                    this.openUrl(target);
                  })
              }
            }
            .width('100%')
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

      // Open-Source Licenses Dialog
      if (this.showLicensesDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showLicensesDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_licenses'), palette: this.palette() })
              Column({ space: 2 }) {
                Text('开源许可证')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('第三方引擎与核心库授权说明')
                  .fontSize(12)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Scroll() {
              Text(OPEN_SOURCE_LICENSES_TEXT)
                .fontSize(13)
                .lineHeight(20)
                .fontColor(this.palette().textSecondary)
                .width('100%')
            }
            .constraintSize({ maxHeight: 320 })
            .width('100%')
            .padding(14)
            .borderRadius(14)
            .backgroundColor(this.palette().surfaceVariant)
            .border({ width: 1, color: this.palette().divider })

            Button('确定')
              .width('100%')
              .height(42)
              .fontSize(14.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().onAccent)
              .backgroundColor(this.palette().accent)
              .borderRadius(14)
              .onClick(() => {
                this.showLicensesDialog = false;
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

      // About AliceHub & HarmonyOS Self-Signing Guide Dialog
      if (this.showAboutDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showAboutDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({ iconRes: $r('app.media.ic_info'), palette: this.palette() })
              Column({ space: 2 }) {
                Text('AliceHub HarmonyOS NEXT')
                  .fontSize(18)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('版本 ' + UpdateCheckService.getInstance().getBuildInfo().versionName +
                  ' · Commit ' + this.currentCommitValue())
                  .fontSize(12)
                  .fontFamily('monospace')
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Scroll() {
              Text(HARMONYOS_INSTALL_GUIDE_TEXT)
                .fontSize(12.5)
                .lineHeight(19.5)
                .fontColor(this.palette().textSecondary)
                .width('100%')
            }
            .constraintSize({ maxHeight: 320 })
            .width('100%')
            .padding(14)
            .borderRadius(14)
            .backgroundColor(this.palette().surfaceVariant)
            .border({ width: 1, color: this.palette().divider })

            Row({ space: 10 }) {
              Button('关闭')
                .layoutWeight(1)
                .height(42)
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().btnTonal)
                .borderRadius(14)
                .onClick(() => {
                  this.showAboutDialog = false;
                })

              Button() {
                Row({ space: 6 }) {
                  Image($r('app.media.ic_github'))
                    .width(17)
                    .height(17)
                    .objectFit(ImageFit.Contain)
                    .fillColor(this.palette().onAccent)
                  Text('GitHub 仓库')
                    .fontSize(14)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette().onAccent)
                }
                .alignItems(VerticalAlign.Center)
                .justifyContent(FlexAlign.Center)
              }
              .layoutWeight(1)
              .height(42)
              .backgroundColor(this.palette().accent)
              .borderRadius(14)
              .onClick(() => {
                this.showAboutDialog = false;
                this.openUrl(ALICEHUB_REPO_URL);
              })
            }
            .width('100%')
          }
          .width('92%')
          .constraintSize({ maxWidth: 480 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
      }

      // Global AI Translate Sheet Overlay
      if (this.showAiSheet) {
        AiTranslateSheet({
          gameTitle: '',
          accentHex: '',
          showGameToggle: false,
          gameAiEnabled: false,
          palette: this.palette(),
          onClose: () => {
            this.showAiSheet = false;
            this.reloadData();
          },
          onConfigSaved: () => {
            this.reloadData();
          }
        })
      }

      if (this.showWebDavSheet) {
        WebDavSettingsSheet({
          palette: this.palette(),
          onClose: () => {
            this.showWebDavSheet = false;
            this.reloadData();
          },
          onConfigSaved: () => {
            this.reloadData();
          }
        })
      }

      if (this.showPrivacyModal) {
        PrivacySettingsModal({
          themePalette: this.palette(),
          onCloseModal: () => {
            this.showPrivacyModal = false;
            this.reloadData();
          },
          onPrivacyChanged: () => {
            this.privacySummary = PrivacyService.getInstance().formatSummary();
          }
        })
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
