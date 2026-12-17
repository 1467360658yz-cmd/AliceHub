import { promptAction, router } from '@kit.ArkUI';
import {
  AllCgSaveManifest,
  AllCgSavePack,
  CancelToken,
  CatalogGame,
  clonePerGameSettings,
  createDefaultPerGameSettings,
  encodingLabel,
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
  upscalerLabel,
  UpscalerMode
} from '../model/Types';
import {
  computeOnColor,
  computeReadableAccent,
  engineBadgeBg,
  engineBadgeFg,
  engineDisplayName,
  formatBytes,
  formatTimestamp,
  getThemePalette,
  ThemePalette
} from '../model/Theme';
import { CatalogService } from '../services/CatalogService';
import { GameStorageService } from '../services/GameStorageService';
import { SettingsService } from '../services/SettingsService';
import { OnlineInstallerService } from '../services/OnlineInstallerService';
import { ModAndPatchService } from '../services/ModAndPatchService';
import { AllCgSaveService } from '../services/AllCgSaveService';
import { SaveManagerService } from '../services/SaveManagerService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { GameIconView } from '../components/GameIconView';
import { DisclaimerDialog } from '../components/DisclaimerDialog';
import { OfficialStoreDialog } from '../components/OfficialStoreSheet';

const UPSCALER_MODES: UpscalerMode[] = [
  'default',
  'anime4k',
  'fsr',
  'cas',
  'sharp_bilinear',
  'lanczos',
  'catmull_rom',
  'xbrz',
  'nearest'
];

const TEXT_ENCODINGS: TextEncoding[] = ['auto', 'sjis', 'gbk', 'utf8'];

@Entry
@Component
struct GameDetailPage {
  @StorageProp('alicehub_color_mode') colorMode: number = 0;

  @State private gameId: string = '';
  @State private requestedDirName: string = '';
  @State private catalog: CatalogGame | null = null;
  @State private installed: InstalledGameInfo | null = null;
  @State private gameSettings: PerGameSettings = createDefaultPerGameSettings();
  @State private installedMod: InstalledModInfo | null = null;
  @State private canRestoreVanilla: boolean = false;
  @State private installedUncensored: InstalledUncensoredInfo | null = null;
  @State private customFonts: FontFileEntry[] = [];
  @State private saves: SaveFileEntry[] = [];

  @State private modReleases: ModReleaseEntry[] = [];
  @State private loadingMods: boolean = false;
  @State private showModList: boolean = false;
  @State private showSavesSection: boolean = false;

  @State private busy: boolean = false;
  @State private busyTitle: string = '';
  @State private busyMessage: string = '';
  @State private busyPercent: number = 0;
  @State private busyBytesInfo: string = '';
  private activeCancelToken: CancelToken | null = null;
  private disclaimerController: CustomDialogController | null = null;
  private storeController: CustomDialogController | null = null;

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  private accentColorHex(): string {
    const raw: string = this.catalog !== null ? this.catalog.accentColor : '#3F51B5';
    return computeReadableAccent(raw, this.palette().isDark);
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

  aboutToAppear(): void {
    const rawParams: Object | undefined = router.getParams();
    if (rawParams !== undefined && rawParams !== null) {
      const p: GameDetailParams = rawParams as GameDetailParams;
      this.gameId = p.gameId !== undefined ? p.gameId : '';
      this.requestedDirName = p.dirName !== undefined ? p.dirName : '';
    }
    this.reloadState();
  }

  onPageShow(): void {
    this.reloadState();
  }

  aboutToDisappear(): void {
    if (this.activeCancelToken !== null) {
      this.activeCancelToken.cancel();
      this.activeCancelToken = null;
    }
  }

  private reloadState(): void {
    const catSvc: CatalogService = CatalogService.getInstance();
    catSvc.loadCatalog();
    let cat: CatalogGame | null = this.gameId.length > 0 ? catSvc.findById(this.gameId) : null;
    let inst: InstalledGameInfo | null = null;
    try {
      inst = GameStorageService.getInstance().findInstalledByIdOrDir(
        this.gameId,
        this.requestedDirName.length > 0 ? this.requestedDirName : undefined
      );
    } catch (_e) {
      inst = null;
    }
    if (cat === null && inst !== null && inst.catalogId.length > 0) {
      cat = catSvc.findById(inst.catalogId);
    }
    this.catalog = cat;
    this.installed = inst;

    const key: string = this.settingsKey();
    if (key.length > 0) {
      this.gameSettings = SettingsService.getInstance().getPerGameSettings(key);
    }
    this.customFonts = SettingsService.getInstance().listCustomFonts();

    if (inst !== null) {
      this.installedMod = ModAndPatchService.getInstance().readInstalledMod(inst.dirPath);
      this.canRestoreVanilla = ModAndPatchService.getInstance().canRestoreVanilla(inst.dirPath);
      this.installedUncensored = ModAndPatchService.getInstance().readInstalledUncensored(inst.dirPath);
      this.saves = SaveManagerService.getInstance().listSaves(inst.saveDir);
    } else {
      this.installedMod = null;
      this.canRestoreVanilla = false;
      this.installedUncensored = null;
      this.saves = [];
    }
  }

  private persistSettings(next: PerGameSettings): void {
    this.gameSettings = clonePerGameSettings(next);
    const key: string = this.settingsKey();
    if (key.length > 0) {
      SettingsService.getInstance().savePerGameSettings(key, this.gameSettings);
    }
  }

  private launchGame(): void {
    if (this.installed === null) {
      promptAction.showToast({ message: '请先安装游戏本体' });
      return;
    }
    if (this.busy) {
      promptAction.showToast({ message: '正在执行下载或安装任务，请稍候' });
      return;
    }
    const key: string = this.settingsKey();
    SettingsService.getInstance().markLastPlayed(key);

    const params: GamePageParams = {
      gameId: key,
      gameDir: this.installed.dirPath,
      gameTitle: this.displayTitle(),
      engine: this.installed.engine,
      saveDir: this.installed.saveDir,
      accentColor: this.accentColorHex()
    };
    router.pushUrl({
      url: 'pages/GamePage',
      params: params
    }).catch((err: Error) => {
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
    this.busy = true;
    this.busyTitle = '在线安装: ' + this.displayTitle();
    this.busyMessage = '正在获取远程游戏清单…';
    this.busyPercent = 2;
    this.busyBytesInfo = '';

    OnlineInstallerService.getInstance().fetchManifest(targetGame, token)
      .then((manifest: OnlineGameManifest) => {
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
        this.busy = false;
        this.activeCancelToken = null;
        this.requestedDirName = info.dirName;
        this.reloadState();
        promptAction.showToast({ message: '在线安装完成: ' + info.displayName });
      })
      .catch((err: Error) => {
        this.busy = false;
        this.activeCancelToken = null;
        promptAction.showToast({ message: err.message });
      });
  }

  private importLocalArchive(): void {
    if (this.busy) {
      return;
    }
    const preferred: string | undefined = this.catalog !== null ? this.catalog.defaultDirName : undefined;
    this.busy = true;
    this.busyTitle = '导入本地压缩包';
    this.busyMessage = '等待选择文件…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    GameStorageService.getInstance().importLocalArchive(preferred, (p: TransferProgress) => {
      this.updateTransferProgress(p);
    }).then((info: InstalledGameInfo | null) => {
      this.busy = false;
      if (info !== null) {
        this.requestedDirName = info.dirName;
        this.reloadState();
        promptAction.showToast({ message: '导入成功: ' + info.dirName });
      }
    }).catch((err: Error) => {
      this.busy = false;
      promptAction.showToast({ message: '导入失败: ' + err.message });
    });
  }

  private importLocalFolder(): void {
    if (this.busy) {
      return;
    }
    const preferred: string | undefined = this.catalog !== null ? this.catalog.defaultDirName : undefined;
    this.busy = true;
    this.busyTitle = '导入本地文件夹';
    this.busyMessage = '等待选择目录…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    GameStorageService.getInstance().importLocalFolder(preferred, (p: TransferProgress) => {
      this.updateTransferProgress(p);
    }).then((info: InstalledGameInfo | null) => {
      this.busy = false;
      if (info !== null) {
        this.requestedDirName = info.dirName;
        this.reloadState();
        promptAction.showToast({ message: '文件夹导入成功: ' + info.dirName });
      }
    }).catch((err: Error) => {
      this.busy = false;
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
        this.modReleases = list;
        this.showModList = true;
        if (list.length === 0) {
          promptAction.showToast({ message: '暂无可用的在线补丁或 MOD' });
        }
      })
      .catch((err: Error) => {
        this.loadingMods = false;
        promptAction.showToast({ message: err.message });
      });
  }

  private installOnlineModRelease(release: ModReleaseEntry): void {
    if (this.catalog === null || this.installed === null || this.busy) {
      return;
    }
    const token: CancelToken = new CancelToken();
    this.activeCancelToken = token;
    this.busy = true;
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
      this.busy = false;
      this.activeCancelToken = null;
      this.reloadState();
      promptAction.showToast({ message: '已安装: ' + meta.version });
    }).catch((err: Error) => {
      this.busy = false;
      this.activeCancelToken = null;
      promptAction.showToast({ message: err.message });
    });
  }

  private installLocalMod(): void {
    if (this.installed === null || this.busy) {
      return;
    }
    this.busy = true;
    this.busyTitle = '应用本地补丁 / MOD';
    this.busyMessage = '请选择补丁压缩包…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    ModAndPatchService.getInstance().installLocalModArchive(
      this.catalog,
      this.installed,
      (p: TransferProgress) => {
        this.updateTransferProgress(p);
      }
    ).then((meta: InstalledModInfo | null) => {
      this.busy = false;
      if (meta !== null) {
        this.reloadState();
        promptAction.showToast({ message: '本地补丁已应用: ' + meta.version });
      }
    }).catch((err: Error) => {
      this.busy = false;
      promptAction.showToast({ message: err.message });
    });
  }

  private confirmRestoreVanilla(): void {
    if (this.installed === null) {
      return;
    }
    const dirPath: string = this.installed.dirPath;
    promptAction.showDialog({
      title: '还原原版文件',
      message: '将恢复应用 MOD/补丁前备份的原版游戏文件，是否继续？',
      buttons: [
        { text: '取消', color: '#727B8E' },
        { text: '确认还原', color: '#3F51B5' }
      ]
    }).then((res: promptAction.ShowDialogSuccessResponse) => {
      if (res.index === 1) {
        try {
          ModAndPatchService.getInstance().restoreVanilla(dirPath);
          this.reloadState();
          promptAction.showToast({ message: '已还原原版文件' });
        } catch (err) {
          const msg: string = err instanceof Error ? err.message : String(err);
          promptAction.showToast({ message: '还原失败: ' + msg });
        }
      }
    }).catch((_e: Error) => {
      // Cancelled
    });
  }

  private installUncensoredPatch(): void {
    if (this.catalog === null || this.installed === null || this.busy) {
      return;
    }
    const agreed: boolean = SettingsService.getInstance().getGlobalSettings().onlineDisclaimerAgreed;
    if (!agreed) {
      this.disclaimerController = new CustomDialogController({
        builder: DisclaimerDialog({
          colorMode: this.colorMode,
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
    this.busy = true;
    this.busyTitle = '安装反和谐补丁';
    this.busyMessage = '正在获取补丁清单…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    ModAndPatchService.getInstance().fetchUncensoredManifest(cat, token)
      .then((manifest: UncensoredPatchManifest) => {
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
        this.busy = false;
        this.activeCancelToken = null;
        this.reloadState();
        promptAction.showToast({ message: '反和谐补丁安装完成' });
      })
      .catch((err: Error) => {
        this.busy = false;
        this.activeCancelToken = null;
        promptAction.showToast({ message: err.message });
      });
  }

  private uninstallUncensoredPatch(): void {
    if (this.installed === null) {
      return;
    }
    ModAndPatchService.getInstance().uninstallUncensoredPatch(this.installed);
    this.reloadState();
    promptAction.showToast({ message: '已移除反和谐补丁' });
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
    this.busy = true;
    this.busyTitle = '安装全 CG 存档';
    this.busyMessage = '正在查询在线全 CG 存档目录…';
    this.busyPercent = 5;
    this.busyBytesInfo = '';

    AllCgSaveService.getInstance().fetchManifest(false, token)
      .then((manifest: AllCgSaveManifest) => {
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
        this.busy = false;
        this.activeCancelToken = null;
        this.reloadState();
        promptAction.showToast({ message: '已安装全 CG 存档（' + count.toString() + ' 个文件，旧存档已自动备份）' });
      })
      .catch((err: Error) => {
        this.busy = false;
        this.activeCancelToken = null;
        promptAction.showToast({ message: err.message });
      });
  }

  private importSaveFiles(): void {
    const saveDir: string = this.effectiveSaveDir();
    SaveManagerService.getInstance().importSaves(saveDir).then((count: number) => {
      if (count > 0) {
        this.reloadState();
        promptAction.showToast({ message: '已导入 ' + count.toString() + ' 个存档文件' });
      }
    }).catch((err: Error) => {
      promptAction.showToast({ message: '导入存档失败: ' + err.message });
    });
  }

  private exportSingleSave(entry: SaveFileEntry): void {
    SaveManagerService.getInstance().exportSave(entry).then((ok: boolean) => {
      if (ok) {
        promptAction.showToast({ message: '已导出: ' + entry.name });
      }
    }).catch((err: Error) => {
      promptAction.showToast({ message: '导出失败: ' + err.message });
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
      if (entry !== null) {
        this.customFonts = SettingsService.getInstance().listCustomFonts();
        const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
        next.fontPath = entry.path;
        next.fontName = entry.name;
        this.persistSettings(next);
        promptAction.showToast({ message: '已导入并选用字体: ' + entry.name });
      }
    }).catch((err: Error) => {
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
        links: links
      }),
      autoCancel: true,
      customStyle: true
    });
    this.storeController.open();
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
      if (res.index === 1) {
        GameStorageService.getInstance().deleteInstalledGame(target, deleteSaves);
        promptAction.showToast({ message: '已删除游戏' });
        if (this.catalog === null) {
          router.back();
        } else {
          this.requestedDirName = '';
          this.reloadState();
        }
      }
    }).catch((_e: Error) => {
      // Cancelled
    });
  }

  build() {
    Column() {
      // Top Navigation Bar
      Row({ space: 10 }) {
        Button('← 返回')
          .height(34)
          .fontSize(14)
          .fontColor(this.palette().textPrimary)
          .backgroundColor(this.palette().surfaceVariant)
          .borderRadius(17)
          .padding({ left: 12, right: 14 })
          .onClick(() => {
            router.back();
          })

        Text(this.displayTitle())
          .fontSize(17)
          .fontWeight(FontWeight.Bold)
          .fontColor(this.palette().textPrimary)
          .maxLines(1)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
          .layoutWeight(1)

        Button(this.gameSettings.favorite ? '★ 已收藏' : '☆ 收藏')
          .height(34)
          .fontSize(13)
          .fontColor(this.gameSettings.favorite ? this.palette().warning : this.palette().textSecondary)
          .backgroundColor(this.gameSettings.favorite ? this.palette().warningBg : this.palette().surfaceVariant)
          .borderRadius(17)
          .padding({ left: 12, right: 12 })
          .onClick(() => {
            const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
            next.favorite = !next.favorite;
            this.persistSettings(next);
          })
      }
      .width('100%')
      .padding({ left: 16, right: 16, top: 10, bottom: 10 })
      .backgroundColor(this.palette().background)

      Scroll() {
        Column({ space: 14 }) {
          // 1. Hero Card
          Column({ space: 14 }) {
            Row({ space: 14 }) {
              GameIconView({
                iconFile: this.catalog !== null ? this.catalog.iconFile : '',
                title: this.displayTitle(),
                accentColor: this.catalog !== null ? this.catalog.accentColor : '#3F51B5',
                frameBorderColor: this.catalog !== null ? this.catalog.borderColor : '#3F51B5',
                iconSize: 76,
                cornerRadius: 18,
                isDark: this.palette().isDark
              })

              Column({ space: 6 }) {
                Text(this.displayTitle())
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                  .maxLines(2)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })

                Row({ space: 6 }) {
                  Text(engineDisplayName(this.resolvedEngine()))
                    .fontSize(11)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(engineBadgeFg(this.resolvedEngine(), this.palette().isDark))
                    .backgroundColor(engineBadgeBg(this.resolvedEngine(), this.palette().isDark))
                    .padding({ left: 8, right: 8, top: 3, bottom: 3 })
                    .borderRadius(8)

                  if (this.catalog !== null && this.catalog.hasChinese) {
                    Text('熟肉')
                      .fontSize(11)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.palette().chipText)
                      .backgroundColor(this.palette().chipBg)
                      .padding({ left: 8, right: 8, top: 3, bottom: 3 })
                      .borderRadius(8)
                  }

                  if (this.installed !== null) {
                    Text('已安装 · ' + formatBytes(this.installed.sizeBytes))
                      .fontSize(11)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.palette().success)
                      .backgroundColor(this.palette().successBg)
                      .padding({ left: 8, right: 8, top: 3, bottom: 3 })
                      .borderRadius(8)
                  }
                }

                if (this.installed !== null) {
                  Text('目录: ' + this.installed.dirName)
                    .fontSize(12)
                    .fontColor(this.palette().textMuted)
                } else if (this.catalog !== null && this.catalog.releaseDate.length > 0) {
                  Text('发售日期: ' + this.catalog.releaseDate)
                    .fontSize(12)
                    .fontColor(this.palette().textMuted)
                }

                if (this.installedMod !== null || this.installedUncensored !== null) {
                  Row({ space: 6 }) {
                    if (this.installedMod !== null) {
                      Text('MOD: ' + this.installedMod.version)
                        .fontSize(11)
                        .fontColor(this.palette().accent)
                        .backgroundColor(this.palette().surfaceVariant)
                        .padding({ left: 8, right: 8, top: 2, bottom: 2 })
                        .borderRadius(6)
                    }
                    if (this.installedUncensored !== null) {
                      Text('已装反和谐')
                        .fontSize(11)
                        .fontColor(this.palette().success)
                        .backgroundColor(this.palette().successBg)
                        .padding({ left: 8, right: 8, top: 2, bottom: 2 })
                        .borderRadius(6)
                    }
                  }
                }
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)
            }
            .width('100%')
            .alignItems(VerticalAlign.Top)

            if (this.installed !== null) {
              Button('开始游戏')
                .width('100%')
                .height(48)
                .fontSize(16)
                .fontWeight(FontWeight.Bold)
                .fontColor(computeOnColor(this.accentColorHex()))
                .backgroundColor(this.accentColorHex())
                .borderRadius(24)
                .onClick(() => {
                  this.launchGame();
                })
            } else if (this.catalog !== null && this.catalog.supportsOnlineBaseInstall) {
              Button('在线安装游戏本体')
                .width('100%')
                .height(48)
                .fontSize(16)
                .fontWeight(FontWeight.Bold)
                .fontColor(computeOnColor(this.accentColorHex()))
                .backgroundColor(this.accentColorHex())
                .borderRadius(24)
                .enabled(!this.busy)
                .onClick(() => {
                  this.requestOnlineInstall();
                })
            }
          }
          .width('100%')
          .padding(16)
          .borderRadius(18)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // Active Transfer Progress Card
          if (this.busy) {
            Column({ space: 10 }) {
              Row() {
                Text(this.busyTitle)
                  .fontSize(15)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().textPrimary)
                  .layoutWeight(1)
                Text(this.busyPercent.toString() + '%')
                  .fontSize(13)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().accent)
              }
              .width('100%')

              Progress({ value: this.busyPercent, total: 100, type: ProgressType.Linear })
                .width('100%')
                .color(this.palette().accent)

              Text(this.busyMessage)
                .fontSize(12)
                .fontColor(this.palette().textSecondary)
                .width('100%')

              Row() {
                Text(this.busyBytesInfo)
                  .fontSize(12)
                  .fontColor(this.palette().textMuted)
                Blank()
                if (this.activeCancelToken !== null) {
                  Button('取消任务')
                    .height(32)
                    .fontSize(12)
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
            }
            .width('100%')
            .padding(16)
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1.5, color: this.palette().accent })
          }

          // 2. Installation & Local Import Card
          Column({ space: 10 }) {
            Text(this.installed !== null ? '游戏安装与多开实例' : '安装方式')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            if (this.catalog !== null && this.catalog.supportsOnlineBaseInstall && this.installed !== null) {
              Button('在线安装新实例 (多开 / 备份版)')
                .width('100%')
                .height(42)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(12)
                .enabled(!this.busy)
                .onClick(() => {
                  this.requestOnlineInstall();
                })
            }

            Row({ space: 10 }) {
              Button('本地压缩包导入')
                .layoutWeight(1)
                .height(42)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(12)
                .enabled(!this.busy)
                .onClick(() => {
                  this.importLocalArchive();
                })

              Button('本地文件夹导入')
                .layoutWeight(1)
                .height(42)
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(12)
                .enabled(!this.busy)
                .onClick(() => {
                  this.importLocalFolder();
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 3. Mod / CN-Patch Card (when installed)
          if (this.installed !== null) {
            Column({ space: 10 }) {
              Row() {
                Text(this.catalog !== null && this.catalog.isCnPatch ? '汉化补丁管理' : 'MOD / 补丁管理')
                  .fontSize(15)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                  .layoutWeight(1)

                if (this.installedMod !== null) {
                  Text('当前: ' + this.installedMod.version)
                    .fontSize(12)
                    .fontColor(this.palette().accent)
                }
              }
              .width('100%')

              Row({ space: 10 }) {
                if (this.catalog !== null && this.catalog.supportsOnlineMod) {
                  Button(this.loadingMods ? '查询中…' : (this.catalog.isCnPatch ? '在线汉化列表' : '在线 MOD 列表'))
                    .layoutWeight(1)
                    .height(40)
                    .fontSize(13)
                    .fontColor(this.palette().onAccent)
                    .backgroundColor(this.palette().accent)
                    .borderRadius(12)
                    .enabled(!this.busy && !this.loadingMods)
                    .onClick(() => {
                      this.fetchOnlineModList();
                    })
                }

                Button('导入本地补丁包')
                  .layoutWeight(1)
                  .height(40)
                  .fontSize(13)
                  .fontColor(this.palette().textPrimary)
                  .backgroundColor(this.palette().surfaceVariant)
                  .borderRadius(12)
                  .enabled(!this.busy)
                  .onClick(() => {
                    this.installLocalMod();
                  })
              }
              .width('100%')

              if (this.canRestoreVanilla) {
                Button('还原原版游戏文件')
                  .width('100%')
                  .height(38)
                  .fontSize(13)
                  .fontColor(this.palette().warning)
                  .backgroundColor(this.palette().warningBg)
                  .borderRadius(12)
                  .enabled(!this.busy)
                  .onClick(() => {
                    this.confirmRestoreVanilla();
                  })
              }

              if (this.showModList && this.modReleases.length > 0) {
                Column({ space: 8 }) {
                  ForEach(this.modReleases, (rel: ModReleaseEntry) => {
                    Column({ space: 4 }) {
                      Row() {
                        Text(rel.version)
                          .fontSize(14)
                          .fontWeight(FontWeight.Medium)
                          .fontColor(this.palette().textPrimary)
                          .layoutWeight(1)

                        Button('安装')
                          .height(30)
                          .fontSize(12)
                          .fontColor(this.palette().onAccent)
                          .backgroundColor(this.palette().accent)
                          .borderRadius(15)
                          .padding({ left: 14, right: 14 })
                          .enabled(!this.busy)
                          .onClick(() => {
                            this.installOnlineModRelease(rel);
                          })
                      }
                      .width('100%')

                      Text(
                        (rel.group.length > 0 ? '[' + rel.group + '] ' : '') +
                        (rel.expectedSize > 0 ? formatBytes(rel.expectedSize) + ' · ' : '') +
                        (rel.uploadedAt.length > 0 ? rel.uploadedAt.replace('T', ' ').substring(0, 16) : rel.fileName)
                      )
                        .fontSize(11)
                        .fontColor(this.palette().textMuted)
                        .width('100%')

                      if (rel.summary.length > 0) {
                        Text(rel.summary)
                          .fontSize(12)
                          .fontColor(this.palette().textSecondary)
                          .maxLines(3)
                          .textOverflow({ overflow: TextOverflow.Ellipsis })
                          .width('100%')
                      }
                    }
                    .width('100%')
                    .padding(12)
                    .borderRadius(12)
                    .backgroundColor(this.palette().surfaceVariant)
                  }, (rel: ModReleaseEntry) => rel.fileId.toString() + '_' + rel.version)
                }
                .width('100%')
                .padding({ top: 4 })
              }
            }
            .width('100%')
            .padding(16)
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
          }

          // 4. Uncensored Patch Card
          if (this.installed !== null && this.catalog !== null && this.catalog.supportsUncensoredPatch) {
            Column({ space: 10 }) {
              Row() {
                Text('反和谐补丁')
                  .fontSize(15)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                  .layoutWeight(1)
                Text(this.installedUncensored !== null ? '已安装' : '未安装')
                  .fontSize(12)
                  .fontColor(this.installedUncensored !== null ? this.palette().success : this.palette().textMuted)
              }
              .width('100%')

              Row({ space: 10 }) {
                Button(this.installedUncensored !== null ? '重新下载 / 更新补丁' : '在线安装反和谐补丁')
                  .layoutWeight(1)
                  .height(40)
                  .fontSize(13)
                  .fontColor(this.palette().onAccent)
                  .backgroundColor(this.palette().accent)
                  .borderRadius(12)
                  .enabled(!this.busy)
                  .onClick(() => {
                    this.installUncensoredPatch();
                  })

                if (this.installedUncensored !== null) {
                  Button('卸载')
                    .height(40)
                    .fontSize(13)
                    .fontColor(this.palette().danger)
                    .backgroundColor(this.palette().dangerBg)
                    .borderRadius(12)
                    .padding({ left: 16, right: 16 })
                    .onClick(() => {
                      this.uninstallUncensoredPatch();
                    })
                }
              }
              .width('100%')
            }
            .width('100%')
            .padding(16)
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
          }

          // 5. All-CG Save & Save Manager Card
          if (this.installed !== null) {
            Column({ space: 10 }) {
              Row() {
                Text('存档与全 CG 存档')
                  .fontSize(15)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                  .layoutWeight(1)
                Text(this.saves.length.toString() + ' 个存档文件')
                  .fontSize(12)
                  .fontColor(this.palette().textMuted)
              }
              .width('100%')

              Row({ space: 10 }) {
                Button('在线安装全 CG 存档')
                  .layoutWeight(1)
                  .height(40)
                  .fontSize(13)
                  .fontColor(this.palette().onAccent)
                  .backgroundColor(this.palette().accent)
                  .borderRadius(12)
                  .enabled(!this.busy)
                  .onClick(() => {
                    this.installAllCgSave();
                  })

                Button('导入存档')
                  .height(40)
                  .fontSize(13)
                  .fontColor(this.palette().textPrimary)
                  .backgroundColor(this.palette().surfaceVariant)
                  .borderRadius(12)
                  .padding({ left: 14, right: 14 })
                  .onClick(() => {
                    this.importSaveFiles();
                  })
              }
              .width('100%')

              Button(this.showSavesSection ? '收起存档列表 ▲' : '管理本地存档列表 (' + this.saves.length.toString() + ') ▼')
                .width('100%')
                .height(38)
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(10)
                .onClick(() => {
                  this.showSavesSection = !this.showSavesSection;
                })

              if (this.showSavesSection) {
                if (this.saves.length === 0) {
                  Text('暂无本地存档文件')
                    .fontSize(13)
                    .fontColor(this.palette().textMuted)
                    .padding({ top: 6, bottom: 6 })
                } else {
                  Column({ space: 8 }) {
                    ForEach(this.saves, (sv: SaveFileEntry) => {
                      Row({ space: 8 }) {
                        Column({ space: 2 }) {
                          Text(sv.relativePath)
                            .fontSize(13)
                            .fontWeight(FontWeight.Medium)
                            .fontColor(this.palette().textPrimary)
                            .maxLines(1)
                            .textOverflow({ overflow: TextOverflow.Ellipsis })
                          Text(formatBytes(sv.sizeBytes) + ' · ' + formatTimestamp(sv.modifiedMs))
                            .fontSize(11)
                            .fontColor(this.palette().textMuted)
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start)

                        Button('导出')
                          .height(30)
                          .fontSize(12)
                          .fontColor(this.palette().textPrimary)
                          .backgroundColor(this.palette().surface)
                          .borderRadius(15)
                          .padding({ left: 10, right: 10 })
                          .onClick(() => {
                            this.exportSingleSave(sv);
                          })

                        Button('删除')
                          .height(30)
                          .fontSize(12)
                          .fontColor(this.palette().danger)
                          .backgroundColor(this.palette().dangerBg)
                          .borderRadius(15)
                          .padding({ left: 10, right: 10 })
                          .onClick(() => {
                            this.confirmDeleteSave(sv);
                          })
                      }
                      .width('100%')
                      .padding(10)
                      .borderRadius(10)
                      .backgroundColor(this.palette().surfaceVariant)
                    }, (sv: SaveFileEntry) => sv.fullPath + '_' + sv.modifiedMs.toString())
                  }
                  .width('100%')
                }
              }
            }
            .width('100%')
            .padding(16)
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
          }

          // 6. Upscaler Settings Card
          Column({ space: 10 }) {
            Row() {
              Text('画面超分与色彩增强')
                .fontSize(15)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().textPrimary)
                .layoutWeight(1)
              Text(upscalerLabel(this.gameSettings.upscaler.mode))
                .fontSize(12)
                .fontColor(this.palette().accent)
            }
            .width('100%')

            Flex({ wrap: FlexWrap.Wrap }) {
              ForEach(UPSCALER_MODES, (mode: UpscalerMode) => {
                Text(upscalerLabel(mode))
                  .fontSize(12)
                  .fontWeight(this.gameSettings.upscaler.mode === mode ? FontWeight.Medium : FontWeight.Normal)
                  .fontColor(this.gameSettings.upscaler.mode === mode ? this.palette().onAccent : this.palette().textSecondary)
                  .backgroundColor(this.gameSettings.upscaler.mode === mode ? this.palette().accent : this.palette().surfaceVariant)
                  .padding({ left: 11, right: 11, top: 6, bottom: 6 })
                  .borderRadius(14)
                  .margin({ right: 6, bottom: 6 })
                  .onClick(() => {
                    const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                    next.upscaler.mode = mode;
                    this.persistSettings(next);
                  })
              }, (mode: UpscalerMode) => mode)
            }
            .width('100%')

            if (this.gameSettings.upscaler.mode !== 'default') {
              Column({ space: 4 }) {
                Row() {
                  Text('超分锐化强度')
                    .fontSize(13)
                    .fontColor(this.palette().textSecondary)
                  Blank()
                  Text(this.gameSettings.upscaler.strength.toString() + '%')
                    .fontSize(13)
                    .fontColor(this.palette().textPrimary)
                }
                .width('100%')

                Slider({
                  value: this.gameSettings.upscaler.strength,
                  min: 0,
                  max: 200,
                  step: 5
                })
                  .selectedColor(this.palette().accent)
                  .onChange((val: number) => {
                    const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                    next.upscaler.strength = Math.round(val);
                    this.persistSettings(next);
                  })
              }
              .width('100%')
            }

            Column({ space: 4 }) {
              Row() {
                Text('自然饱和度 (Vibrance)')
                  .fontSize(13)
                  .fontColor(this.palette().textSecondary)
                Blank()
                Text(this.gameSettings.upscaler.vibrance.toString())
                  .fontSize(13)
                  .fontColor(this.palette().textPrimary)
              }
              .width('100%')

              Slider({
                value: this.gameSettings.upscaler.vibrance,
                min: -50,
                max: 50,
                step: 5
              })
                .selectedColor(this.palette().accent)
                .onChange((val: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.upscaler.vibrance = Math.round(val);
                  this.persistSettings(next);
                })
            }
            .width('100%')

            Column({ space: 4 }) {
              Row() {
                Text('伽马 (Gamma)')
                  .fontSize(13)
                  .fontColor(this.palette().textSecondary)
                Blank()
                Text((this.gameSettings.upscaler.gamma / 100.0).toFixed(2))
                  .fontSize(13)
                  .fontColor(this.palette().textPrimary)
              }
              .width('100%')

              Slider({
                value: this.gameSettings.upscaler.gamma,
                min: 70,
                max: 130,
                step: 5
              })
                .selectedColor(this.palette().accent)
                .onChange((val: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.upscaler.gamma = Math.round(val);
                  this.persistSettings(next);
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 7. Font & Text Encoding Card
          Column({ space: 10 }) {
            Text('字体与文字编码')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Text('文字编码')
              .fontSize(13)
              .fontColor(this.palette().textSecondary)
              .width('100%')

            Flex({ wrap: FlexWrap.Wrap }) {
              ForEach(TEXT_ENCODINGS, (enc: TextEncoding) => {
                Text(encodingLabel(enc))
                  .fontSize(12)
                  .fontWeight(this.gameSettings.encoding === enc ? FontWeight.Medium : FontWeight.Normal)
                  .fontColor(this.gameSettings.encoding === enc ? this.palette().onAccent : this.palette().textSecondary)
                  .backgroundColor(this.gameSettings.encoding === enc ? this.palette().accent : this.palette().surfaceVariant)
                  .padding({ left: 11, right: 11, top: 6, bottom: 6 })
                  .borderRadius(14)
                  .margin({ right: 6, bottom: 6 })
                  .onClick(() => {
                    const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                    next.encoding = enc;
                    this.persistSettings(next);
                  })
              }, (enc: TextEncoding) => enc)
            }
            .width('100%')

            Row() {
              Text('游戏字体')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
              Blank()
              Button('+ 导入 TTF/OTF')
                .height(30)
                .fontSize(12)
                .fontColor(this.palette().accent)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(15)
                .padding({ left: 12, right: 12 })
                .onClick(() => {
                  this.importCustomFont();
                })
            }
            .width('100%')

            Flex({ wrap: FlexWrap.Wrap }) {
              Text('默认鸿蒙黑体')
                .fontSize(12)
                .fontWeight(this.gameSettings.fontPath.length === 0 ? FontWeight.Medium : FontWeight.Normal)
                .fontColor(this.gameSettings.fontPath.length === 0 ? this.palette().onAccent : this.palette().textSecondary)
                .backgroundColor(this.gameSettings.fontPath.length === 0 ? this.palette().accent : this.palette().surfaceVariant)
                .padding({ left: 11, right: 11, top: 6, bottom: 6 })
                .borderRadius(14)
                .margin({ right: 6, bottom: 6 })
                .onClick(() => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.fontPath = '';
                  next.fontName = '';
                  this.persistSettings(next);
                })

              ForEach(this.customFonts, (font: FontFileEntry) => {
                Text(font.name)
                  .fontSize(12)
                  .fontWeight(this.gameSettings.fontPath === font.path ? FontWeight.Medium : FontWeight.Normal)
                  .fontColor(this.gameSettings.fontPath === font.path ? this.palette().onAccent : this.palette().textSecondary)
                  .backgroundColor(this.gameSettings.fontPath === font.path ? this.palette().accent : this.palette().surfaceVariant)
                  .padding({ left: 11, right: 11, top: 6, bottom: 6 })
                  .borderRadius(14)
                  .margin({ right: 6, bottom: 6 })
                  .onClick(() => {
                    const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                    next.fontPath = font.path;
                    next.fontName = font.name;
                    this.persistSettings(next);
                  })
              }, (font: FontFileEntry) => font.path)
            }
            .width('100%')

            Column({ space: 4 }) {
              Row() {
                Text('字体缩放')
                  .fontSize(13)
                  .fontColor(this.palette().textSecondary)
                Blank()
                Text(this.gameSettings.fontScale.toString() + '%')
                  .fontSize(13)
                  .fontColor(this.palette().textPrimary)
              }
              .width('100%')

              Slider({
                value: this.gameSettings.fontScale,
                min: 75,
                max: 160,
                step: 5
              })
                .selectedColor(this.palette().accent)
                .onChange((val: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.fontScale = Math.round(val);
                  this.persistSettings(next);
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 8. Audio Mixer Card
          Column({ space: 8 }) {
            Text('独立音量混音')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Row() {
              Text('主音量')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
                .width(56)
              Slider({ value: this.gameSettings.audioMixer.master, min: 0, max: 100, step: 5 })
                .layoutWeight(1)
                .selectedColor(this.palette().accent)
                .onChange((v: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.audioMixer.master = Math.round(v);
                  this.persistSettings(next);
                })
              Text(this.gameSettings.audioMixer.master.toString() + '%')
                .fontSize(12)
                .fontColor(this.palette().textPrimary)
                .width(40)
                .textAlign(TextAlign.End)
            }
            .width('100%')

            Row() {
              Text('BGM')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
                .width(56)
              Slider({ value: this.gameSettings.audioMixer.bgm, min: 0, max: 100, step: 5 })
                .layoutWeight(1)
                .selectedColor(this.palette().accent)
                .onChange((v: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.audioMixer.bgm = Math.round(v);
                  this.persistSettings(next);
                })
              Text(this.gameSettings.audioMixer.bgm.toString() + '%')
                .fontSize(12)
                .fontColor(this.palette().textPrimary)
                .width(40)
                .textAlign(TextAlign.End)
            }
            .width('100%')

            Row() {
              Text('音效')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
                .width(56)
              Slider({ value: this.gameSettings.audioMixer.se, min: 0, max: 100, step: 5 })
                .layoutWeight(1)
                .selectedColor(this.palette().accent)
                .onChange((v: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.audioMixer.se = Math.round(v);
                  this.persistSettings(next);
                })
              Text(this.gameSettings.audioMixer.se.toString() + '%')
                .fontSize(12)
                .fontColor(this.palette().textPrimary)
                .width(40)
                .textAlign(TextAlign.End)
            }
            .width('100%')

            Row() {
              Text('语音')
                .fontSize(13)
                .fontColor(this.palette().textSecondary)
                .width(56)
              Slider({ value: this.gameSettings.audioMixer.voice, min: 0, max: 100, step: 5 })
                .layoutWeight(1)
                .selectedColor(this.palette().accent)
                .onChange((v: number) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.audioMixer.voice = Math.round(v);
                  this.persistSettings(next);
                })
              Text(this.gameSettings.audioMixer.voice.toString() + '%')
                .fontSize(12)
                .fontColor(this.palette().textPrimary)
                .width(40)
                .textAlign(TextAlign.End)
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 9. Runtime Features Toggles Card
          Column({ space: 12 }) {
            Text('运行增强功能')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Row() {
              Column({ space: 2 }) {
                Text('AI 实时机器翻译')
                  .fontSize(14)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().textPrimary)
                Text('实时拦截 System 4 对话文本并调用 OpenAI 兼容接口翻译')
                  .fontSize(11)
                  .fontColor(this.palette().textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.gameSettings.aiTranslateEnabled })
                .selectedColor(this.palette().accent)
                .onChange((isOn: boolean) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.aiTranslateEnabled = isOn;
                  this.persistSettings(next);
                })
            }
            .width('100%')

            Divider().color(this.palette().divider)

            Row() {
              Column({ space: 2 }) {
                Text('游戏修改器浮窗')
                  .fontSize(14)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().textPrimary)
                Text('在游戏运行时允许打开实时属性锁定与修改面板')
                  .fontSize(11)
                  .fontColor(this.palette().textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.gameSettings.modifierOverlayEnabled })
                .selectedColor(this.palette().accent)
                .onChange((isOn: boolean) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.modifierOverlayEnabled = isOn;
                  this.persistSettings(next);
                })
            }
            .width('100%')

            Divider().color(this.palette().divider)

            Row() {
              Column({ space: 2 }) {
                Text('虚拟按键 / 手柄覆盖层')
                  .fontSize(14)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().textPrimary)
                Text('触屏操作快捷按键与虚拟摇杆支持')
                  .fontSize(11)
                  .fontColor(this.palette().textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.gameSettings.gamepadOverlayEnabled })
                .selectedColor(this.palette().accent)
                .onChange((isOn: boolean) => {
                  const next: PerGameSettings = clonePerGameSettings(this.gameSettings);
                  next.gamepadOverlayEnabled = isOn;
                  this.persistSettings(next);
                })
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 10. Official Store Links Card
          Column({ space: 10 }) {
            Text('支持正版')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Text('前往 DLsite、Steam、FANZA、MangaGamer、GOG 或 AliceSoft 官网支持原作开发团队。')
              .fontSize(12)
              .fontColor(this.palette().textSecondary)
              .width('100%')

            Button('查看官方正版购买渠道 →')
              .width('100%')
              .height(42)
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().accent)
              .backgroundColor(this.palette().chipBg)
              .borderRadius(12)
              .onClick(() => {
                this.openOfficialStores();
              })
          }
          .width('100%')
          .padding(16)
          .borderRadius(16)
          .backgroundColor(this.palette().surface)
          .border({ width: 1, color: this.palette().cardBorder })

          // 11. Danger Zone (Delete Game)
          if (this.installed !== null) {
            Column({ space: 10 }) {
              Text('删除游戏')
                .fontSize(15)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().danger)
                .width('100%')

              Row({ space: 10 }) {
                Button('删除游戏 (保留存档)')
                  .layoutWeight(1)
                  .height(40)
                  .fontSize(13)
                  .fontColor(this.palette().danger)
                  .backgroundColor(this.palette().dangerBg)
                  .borderRadius(12)
                  .enabled(!this.busy)
                  .onClick(() => {
                    this.confirmDeleteGame(false);
                  })

                Button('彻底删除含存档')
                  .layoutWeight(1)
                  .height(40)
                  .fontSize(13)
                  .fontColor('#FFFFFF')
                  .backgroundColor(this.palette().danger)
                  .borderRadius(12)
                  .enabled(!this.busy)
                  .onClick(() => {
                    this.confirmDeleteGame(true);
                  })
              }
              .width('100%')
            }
            .width('100%')
            .padding(16)
            .borderRadius(16)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
          }
        }
        .padding({ left: 16, right: 16, top: 4, bottom: 32 })
        .width('100%')
      }
      .layoutWeight(1)
      .width('100%')
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette().background)
  }
}
