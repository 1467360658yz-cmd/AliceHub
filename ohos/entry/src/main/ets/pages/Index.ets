import { promptAction, router } from '@kit.ArkUI';
import { image } from '@kit.ImageKit';
import {
  CancelToken,
  CatalogFilter,
  catalogFilterLabel,
  CatalogSort,
  cloneGlobalSettings,
  engineDisplayLabel,
  GameDetailParams,
  GameEngine,
  GameListItem,
  GlobalSettings,
  InstalledGameInfo,
  TransferProgress,
  UpdateCheckResult,
  UpdateReleaseInfo
} from '../model/Types';
import {
  accentCardWashStart,
  ChipTone,
  computeReadableAccent,
  computeSoftTintBg,
  contrastOnColor,
  resolveActivePalette,
  sanitizeHexColor,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';
import { CatalogService } from '../services/CatalogService';
import { GameDataSource } from '../services/GameDataSource';
import { GameStorageService } from '../services/GameStorageService';
import { IconCacheService } from '../services/IconCacheService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { SettingsService } from '../services/SettingsService';
import { UpdateCheckService } from '../services/UpdateCheckService';
import {
  CardDivider,
  StatusChip,
  TonalIconBox
} from '../components/AndroidUiKit';

interface FilterOption {
  key: CatalogFilter;
  label: string;
}

interface SortOption {
  key: CatalogSort;
  label: string;
}

const PRIMARY_FILTER_OPTIONS: FilterOption[] = [
  { key: 'all', label: '全部' },
  { key: 'favorite', label: '收藏' },
  { key: 'installed', label: '已安装' }
];

const ENGINE_FILTER_OPTIONS: FilterOption[] = [
  { key: 'xsystem4', label: 'System 4' },
  { key: 'xsystem35', label: 'System 3.5' },
  { key: 'system3', label: 'System 1-3' }
];

const SORT_OPTIONS: SortOption[] = [
  { key: 'default', label: '默认（目录顺序）' },
  { key: 'name', label: '名称（升序）' },
  { key: 'rating', label: '评分（高到低）' },
  { key: 'releaseDate', label: '发行时间（由新到旧）' }
];

@Component
struct CachedGameIcon {
  @Prop @Watch('onIconFileChange') iconFile: string = '';
  @Prop title: string = '';
  @Prop accentColor: string = '#3F51B5';
  @Prop frameBorderColor: string = '';
  @Prop frameColor: string = '';
  @Prop iconSize: number = 64;
  @Prop cornerRadius: number = 16;
  @Prop isDark: boolean = false;
  @StorageProp('alicehub_icon_epoch') @Watch('onIconEpochChange') iconEpoch: number = 0;
  @StorageProp('alicehub_icon_visible_rev') @Watch('onIconVisibleChange') iconVisibleRev: number = 0;
  @State private pixelMap: image.PixelMap | null = null;

  private activeIconKey: string = '';
  private retainedPixelMap: image.PixelMap | null = null;
  private disposed: boolean = false;

  aboutToAppear(): void {
    this.disposed = false;
    this.loadIcon();
  }

  aboutToDisappear(): void {
    this.disposed = true;
    this.activeIconKey = '';
    this.unbindPixelMap();
  }

  private onIconFileChange(): void {
    this.loadIcon();
  }

  private onIconEpochChange(): void {
    this.unbindPixelMap();
  }

  private onIconVisibleChange(): void {
    if (!this.disposed && this.pixelMap === null && this.iconFile.trim().length > 0) {
      this.loadIcon();
    }
  }

  private desiredPixelSize(): number {
    return Math.max(64, Math.min(256, Math.round(this.iconSize * 3)));
  }

  private bindPixelMap(pm: image.PixelMap | null): void {
    if (pm === this.retainedPixelMap) {
      this.pixelMap = pm;
      return;
    }
    const cacheSvc: IconCacheService = IconCacheService.getInstance();
    if (pm !== null) {
      cacheSvc.retainPixelMap(pm);
    }
    const prev: image.PixelMap | null = this.retainedPixelMap;
    this.retainedPixelMap = pm;
    this.pixelMap = pm;
    if (prev !== null) {
      cacheSvc.releasePixelMap(prev);
    }
  }

  private adoptRetainedPixelMap(pm: image.PixelMap | null): void {
    const cacheSvc: IconCacheService = IconCacheService.getInstance();
    if (pm === this.retainedPixelMap) {
      if (pm !== null) {
        cacheSvc.releasePixelMap(pm);
      }
      this.pixelMap = pm;
      return;
    }
    const prev: image.PixelMap | null = this.retainedPixelMap;
    this.retainedPixelMap = pm;
    this.pixelMap = pm;
    if (prev !== null) {
      cacheSvc.releasePixelMap(prev);
    }
  }

  private unbindPixelMap(): void {
    const prev: image.PixelMap | null = this.retainedPixelMap;
    this.retainedPixelMap = null;
    this.pixelMap = null;
    if (prev !== null) {
      IconCacheService.getInstance().releasePixelMap(prev);
    }
  }

  private loadIcon(): void {
    const key: string = this.iconFile.trim();
    this.activeIconKey = key;
    if (key.length === 0) {
      this.unbindPixelMap();
      return;
    }
    const targetPx: number = this.desiredPixelSize();
    const cacheSvc: IconCacheService = IconCacheService.getInstance();
    const cached: image.PixelMap | null | undefined = cacheSvc.getCached(key, targetPx);
    if (cached !== undefined) {
      this.bindPixelMap(cached);
      return;
    }
    this.unbindPixelMap();
    const requestEpoch: number = this.iconEpoch;
    cacheSvc.loadAndRetainThumbnail(key, targetPx).then((pm: image.PixelMap | null) => {
      if (!this.disposed && this.activeIconKey === key && this.iconEpoch === requestEpoch) {
        this.adoptRetainedPixelMap(pm);
      } else if (pm !== null) {
        cacheSvc.releasePixelMap(pm);
      }
    }).catch((_err: Error) => {
      if (!this.disposed && this.activeIconKey === key) {
        this.unbindPixelMap();
      }
    });
  }

  private getInitialChar(): string {
    const clean: string = this.title.trim();
    if (clean.length === 0) {
      return 'A';
    }
    return clean.substring(0, 1).toUpperCase();
  }

  private getFallbackBg(): string {
    return computeReadableAccent(this.accentColor, this.isDark);
  }

  private getFrameBackdrop(): string {
    if (this.frameColor.trim().length > 0) {
      return sanitizeHexColor(this.frameColor, this.accentColor);
    }
    return computeSoftTintBg(this.accentColor, this.isDark);
  }

  private getOutlineColor(): string {
    if (this.frameBorderColor.trim().length > 0) {
      return withAlphaHex(this.frameBorderColor, this.isDark ? 0x38 : 0x22);
    }
    return this.isDark ? '#1AFFFFFF' : '#14101828';
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      if (this.pixelMap !== null) {
        Image(this.pixelMap)
          .width(this.iconSize)
          .height(this.iconSize)
          .objectFit(ImageFit.Cover)
          .borderRadius(this.cornerRadius)
      } else {
        Column() {
          Text(this.getInitialChar())
            .fontSize(Math.max(16, Math.round(this.iconSize * 0.42)))
            .fontWeight(FontWeight.Bold)
            .fontColor(contrastOnColor(this.getFallbackBg()))
        }
        .width(this.iconSize)
        .height(this.iconSize)
        .borderRadius(this.cornerRadius)
        .backgroundColor(this.getFallbackBg())
        .justifyContent(FlexAlign.Center)
        .alignItems(HorizontalAlign.Center)
      }
    }
    .width(this.iconSize)
    .height(this.iconSize)
    .borderRadius(this.cornerRadius)
    .backgroundColor(this.getFrameBackdrop())
    .border({
      width: 1,
      color: this.getOutlineColor()
    })
    .clip(true)
  }
}

@Entry
@Component
struct Index {
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_settings_rev') @Watch('onSettingsRevChange') settingsRev: number = 0;
  @StorageProp('alicehub_icon_epoch') @Watch('onIconEpochChange') iconEpoch: number = 0;

  @State private itemCount: number = 0;
  @State private activeFilter: CatalogFilter = 'all';
  @State private enginesExpanded: boolean = false;
  @State private activeSort: CatalogSort = 'default';
  @State private searchQuery: string = '';
  @State private showSearch: boolean = false;
  @State private showImportDialog: boolean = false;
  @State private importing: boolean = false;
  @State private importCancelling: boolean = false;
  @State private importProgressMsg: string = '';
  @State private importProgressPercent: number = 0;
  @State private availableUpdate: UpdateReleaseInfo | null = null;

  private dataSource: GameDataSource = new GameDataSource();
  private listScroller: Scroller = new Scroller();
  private installedCache: InstalledGameInfo[] = [];
  private importCancelToken: CancelToken | null = null;
  private lastDefaultFilter: CatalogFilter = 'all';
  private lastDefaultSort: CatalogSort = 'default';
  private hasCheckedStartupUpdate: boolean = false;
  private pageVisible: boolean = true;
  private iconReloadTimerId: number = -1;

  private palette(): ThemePalette {
    return resolveActivePalette(
      this.colorMode,
      this.themeMode,
      this.colorPalette,
      this.customPaletteColor
    );
  }

  aboutToAppear(): void {
    SettingsService.getInstance().ensureInit();
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    this.activeFilter = gs.defaultHomeFilter;
    this.activeSort = gs.defaultSort;
    this.lastDefaultFilter = gs.defaultHomeFilter;
    this.lastDefaultSort = gs.defaultSort;

    CatalogService.getInstance().loadCatalog();
    this.refreshLibrary();

    if (gs.autoCheckUpdates && !this.hasCheckedStartupUpdate) {
      this.hasCheckedStartupUpdate = true;
      UpdateCheckService.getInstance().checkLatestRelease()
        .then((res: UpdateCheckResult) => {
          if (res.status === 'update_available' && res.release !== null) {
            this.availableUpdate = res.release;
          }
        })
        .catch((_err: Error) => {
          // Silent background update check
        });
    }
  }

  aboutToDisappear(): void {
    this.pageVisible = false;
    if (this.iconReloadTimerId !== -1) {
      clearTimeout(this.iconReloadTimerId);
      this.iconReloadTimerId = -1;
    }
    if (this.importCancelToken !== null) {
      this.importCancelToken.cancel();
      this.importCancelToken = null;
    }
    IconCacheService.getInstance().releaseAll();
  }

  onPageShow(): void {
    this.pageVisible = true;
    this.syncDefaultsIfChanged();
    CatalogService.getInstance().notifyIconViewsVisible();
    this.refreshLibrary();
  }

  onPageHide(): void {
    this.pageVisible = false;
  }

  onBackPress(): boolean {
    if (this.importing) {
      this.cancelActiveImport();
      return true;
    }
    if (this.showImportDialog) {
      this.showImportDialog = false;
      return true;
    }
    if (this.showSearch) {
      this.showSearch = false;
      if (this.searchQuery.length > 0) {
        this.searchQuery = '';
        this.rebuildVisibleList();
      }
      return true;
    }
    return false;
  }

  private onSettingsRevChange(): void {
    this.syncDefaultsIfChanged();
    this.rebuildVisibleList();
  }

  private onIconEpochChange(): void {
    IconCacheService.getInstance().releaseAll();
    const isForeground: boolean = AppStorage.get<boolean>('alicehub_app_foreground') !== false;
    if (this.pageVisible && isForeground) {
      if (this.iconReloadTimerId !== -1) {
        clearTimeout(this.iconReloadTimerId);
      }
      this.iconReloadTimerId = setTimeout(() => {
        this.iconReloadTimerId = -1;
        if (this.pageVisible && AppStorage.get<boolean>('alicehub_app_foreground') !== false) {
          CatalogService.getInstance().notifyIconViewsVisible();
        }
      }, 0);
    }
  }

  private syncDefaultsIfChanged(): void {
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    if (gs.defaultHomeFilter !== this.lastDefaultFilter) {
      this.activeFilter = gs.defaultHomeFilter;
      this.lastDefaultFilter = gs.defaultHomeFilter;
    }
    if (gs.defaultSort !== this.lastDefaultSort) {
      this.activeSort = gs.defaultSort;
      this.lastDefaultSort = gs.defaultSort;
    }
  }

  private refreshLibrary(): void {
    try {
      this.installedCache = GameStorageService.getInstance().scanInstalledGames();
    } catch (_err) {
      this.installedCache = [];
    }
    this.rebuildVisibleList();
  }

  private rebuildVisibleList(): void {
    const sortedGames: GameListItem[] = CatalogService.getInstance().buildUnifiedList(
      this.installedCache,
      this.activeFilter,
      this.activeSort,
      this.searchQuery
    );
    this.itemCount = sortedGames.length;
    const displayRows: GameListItem[] = CatalogService.getInstance().buildSectionedDisplayList(
      sortedGames,
      this.activeFilter
    );
    this.dataSource.setData(displayRows);
  }

  private isEngineFilter(filter: CatalogFilter): boolean {
    return filter === 'xsystem4' || filter === 'xsystem35' || filter === 'system3';
  }

  private engineToggleChipSelected(): boolean {
    return this.isEngineFilter(this.activeFilter) && !this.enginesExpanded;
  }

  private engineToggleChipLabel(): string {
    const baseLabel: string = this.engineToggleChipSelected()
      ? catalogFilterLabel(this.activeFilter)
      : '引擎';
    return this.enginesExpanded ? baseLabel + '  ▴' : baseLabel + '  ▾';
  }

  private emptyStateTitle(): string {
    if (this.searchQuery.trim().length > 0) {
      return '未找到匹配的游戏';
    }
    if (this.activeFilter === 'favorite') {
      return '暂无收藏的游戏';
    }
    if (this.activeFilter === 'installed') {
      return '暂无已安装的游戏';
    }
    if (this.isEngineFilter(this.activeFilter)) {
      return '该引擎分类下暂无游戏';
    }
    return '未找到匹配的游戏';
  }

  private selectSortMode(mode: CatalogSort): void {
    this.activeSort = mode;
    this.lastDefaultSort = mode;
    const next: GlobalSettings = cloneGlobalSettings(SettingsService.getInstance().getGlobalSettings());
    next.defaultSort = mode;
    SettingsService.getInstance().saveGlobalSettings(next);
    this.rebuildVisibleList();
    try {
      this.listScroller.scrollToIndex(0);
    } catch (_err) {
      // Ignore if list is currently empty
    }
  }

  private engineChipTone(engine: GameEngine): ChipTone {
    if (engine === 'xsystem35') {
      return 'success';
    }
    if (engine === 'system3') {
      return 'warning';
    }
    return 'info';
  }

  private buildItemKey(item: GameListItem): string {
    if (item.sectionHeader !== undefined && item.sectionHeader.length > 0) {
      return item.key + '|' + item.sectionHeader + '|' + (item.sectionCount !== undefined ? item.sectionCount.toString() : '0');
    }
    const dirTag: string = item.installed !== null ? item.installed.dirName : '';
    return item.key + '|' +
      dirTag + '|' +
      (item.isInstalled ? '1' : '0') + '|' +
      (item.isFavorite ? '1' : '0') + '|' +
      (item.hasChinese ? '1' : '0') + '|' +
      item.engine + '|' +
      item.title + '|' +
      item.iconFile;
  }

  private openGameDetail(item: GameListItem): void {
    const params: GameDetailParams = {
      gameId: item.catalogId.length > 0 ? item.catalogId : item.key,
      dirName: item.installed !== null ? item.installed.dirName : undefined
    };
    router.pushUrl({
      url: 'pages/GameDetailPage',
      params: params
    }).catch((err: Error) => {
      promptAction.showToast({ message: '打开详情页失败: ' + err.message });
    });
  }

  private openSettings(): void {
    router.pushUrl({
      url: 'pages/SettingsPage'
    }).catch((err: Error) => {
      promptAction.showToast({ message: '打开设置失败: ' + err.message });
    });
  }

  private openUpdateReleaseUrl(): void {
    if (this.availableUpdate === null) {
      return;
    }
    OfficialStoreService.getInstance().openExternalUrl(this.availableUpdate.releaseUrl).catch((err: Error) => {
      promptAction.showToast({ message: '打开更新页面失败: ' + err.message });
    });
  }

  private cancelActiveImport(): void {
    if (!this.importing || this.importCancelling) {
      return;
    }
    this.importCancelling = true;
    this.importProgressMsg = '正在取消导入并清理临时文件…';
    if (this.importCancelToken !== null) {
      this.importCancelToken.cancel();
    }
  }

  private startImportArchive(): void {
    this.showImportDialog = false;
    this.importing = true;
    this.importCancelling = false;
    this.importProgressMsg = '正在选择游戏压缩包…';
    this.importProgressPercent = 5;
    const cancelToken: CancelToken = new CancelToken();
    this.importCancelToken = cancelToken;

    GameStorageService.getInstance().importLocalArchive(undefined, (p: TransferProgress) => {
      if (!this.importCancelling) {
        this.importProgressMsg = p.message;
        this.importProgressPercent = p.percent;
      }
    }, cancelToken).then((info: InstalledGameInfo | null) => {
      this.importing = false;
      this.importCancelling = false;
      this.importCancelToken = null;
      if (info !== null) {
        this.refreshLibrary();
        promptAction.showToast({ message: '已导入游戏: ' + info.displayName });
      }
    }).catch((err: Error) => {
      this.importing = false;
      this.importCancelling = false;
      this.importCancelToken = null;
      if (cancelToken.isCancelled()) {
        promptAction.showToast({ message: '已取消导入' });
      } else {
        promptAction.showToast({ message: '导入失败: ' + err.message });
      }
    });
  }

  private startImportFolder(): void {
    this.showImportDialog = false;
    this.importing = true;
    this.importCancelling = false;
    this.importProgressMsg = '正在选择游戏文件夹…';
    this.importProgressPercent = 10;
    const cancelToken: CancelToken = new CancelToken();
    this.importCancelToken = cancelToken;

    GameStorageService.getInstance().importLocalFolder(undefined, (p: TransferProgress) => {
      if (!this.importCancelling) {
        this.importProgressMsg = p.message;
        this.importProgressPercent = p.percent;
      }
    }, cancelToken).then((info: InstalledGameInfo | null) => {
      this.importing = false;
      this.importCancelling = false;
      this.importCancelToken = null;
      if (info !== null) {
        this.refreshLibrary();
        promptAction.showToast({ message: '已导入游戏: ' + info.displayName });
      }
    }).catch((err: Error) => {
      this.importing = false;
      this.importCancelling = false;
      this.importCancelToken = null;
      if (cancelToken.isCancelled()) {
        promptAction.showToast({ message: '已取消导入' });
      } else {
        promptAction.showToast({ message: '导入失败: ' + err.message });
      }
    });
  }

  private itemFrameColor(item: GameListItem): string {
    return item.catalog !== null ? item.catalog.frameColor : '';
  }

  @Builder
  private buildSortMenu() {
    Menu() {
      ForEach(SORT_OPTIONS, (opt: SortOption) => {
        MenuItem({ content: opt.label })
          .selected(this.activeSort === opt.key)
          .selectIcon(true)
          .contentFont({
            size: 15,
            weight: this.activeSort === opt.key ? FontWeight.Bold : FontWeight.Medium
          })
          .contentFontColor(
            this.activeSort === opt.key ? this.palette().accent : this.palette().textPrimary
          )
          .onClick(() => {
            this.selectSortMode(opt.key);
          })
      }, (opt: SortOption) => opt.key)
    }
    .backgroundColor(this.palette().surfaceDialog)
  }

  @Builder
  private buildSectionHeader(item: GameListItem) {
    Row({ space: 6 }) {
      if (item.sectionIconStar === true) {
        Image($r('app.media.ic_star_filled'))
          .width(16)
          .height(16)
          .objectFit(ImageFit.Contain)
          .fillColor(this.palette().favoriteStar)
      }

      Text(item.sectionHeader !== undefined ? item.sectionHeader : '')
        .fontSize(13.5)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.palette().textSecondary)

      Text((item.sectionCount !== undefined ? item.sectionCount : 0).toString())
        .fontSize(12)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.palette().textMuted)
        .backgroundColor(this.palette().chipBg)
        .padding({ left: 8, right: 8, top: 2, bottom: 2 })
        .borderRadius(100)
    }
    .width('100%')
    .padding({ left: 4, right: 4, top: item.sectionIconStar === true ? 2 : 8, bottom: 2 })
    .alignItems(VerticalAlign.Center)
  }

  @Builder
  private buildGameCard(item: GameListItem) {
    Row() {
      CachedGameIcon({
        iconFile: item.iconFile,
        title: item.title,
        accentColor: item.accentColor,
        frameBorderColor: item.borderColor,
        frameColor: this.itemFrameColor(item),
        iconSize: 64,
        cornerRadius: 16,
        isDark: this.palette().isDark
      })

      Column() {
        Row({ space: 6 }) {
          Text(item.title)
            .fontSize(18)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.palette().textPrimary)
            .maxLines(2)
            .textOverflow({ overflow: TextOverflow.Ellipsis })
            .layoutWeight(1)

          if (item.isFavorite) {
            Image($r('app.media.ic_star_filled'))
              .width(20)
              .height(20)
              .objectFit(ImageFit.Contain)
              .fillColor(this.palette().favoriteStar)
              .flexShrink(0)
          }
        }
        .width('100%')
        .alignItems(VerticalAlign.Center)

        Flex({ wrap: FlexWrap.Wrap, alignItems: ItemAlign.Center }) {
          Column() {
            StatusChip({
              label: item.isInstalled ? '已安装' : '未安装',
              tone: item.isInstalled ? 'success' : 'neutral',
              showDot: true,
              horizontalPad: 7,
              palette: this.palette()
            })
          }
          .margin({ right: 4, top: 4 })

          Column() {
            StatusChip({
              label: item.hasChinese ? '熟肉' : '生肉',
              tone: item.hasChinese ? 'primary' : 'warning',
              horizontalPad: 7,
              palette: this.palette()
            })
          }
          .margin({ right: 4, top: 4 })

          Column() {
            StatusChip({
              label: engineDisplayLabel(item.engine),
              tone: this.engineChipTone(item.engine),
              horizontalPad: 7,
              palette: this.palette()
            })
          }
          .margin({ right: 4, top: 4 })
        }
        .margin({ top: 4 })
        .width('100%')
      }
      .layoutWeight(1)
      .margin({ left: 16, right: 8 })
      .alignItems(HorizontalAlign.Start)

      Image($r('app.media.ic_chevron_right'))
        .width(24)
        .height(24)
        .objectFit(ImageFit.Contain)
        .fillColor(this.palette().textMuted)
        .flexShrink(0)
    }
    .width('100%')
    .constraintSize({ minHeight: 96 })
    .padding({ left: 16, right: 12, top: 16, bottom: 16 })
    .borderRadius(20)
    .backgroundColor(this.palette().surface)
    .linearGradient({
      direction: GradientDirection.Right,
      colors: [
        [accentCardWashStart(item.accentColor, this.palette().isDark), 0.0],
        [withAlphaHex(item.accentColor, 0), 0.55],
        [withAlphaHex(item.accentColor, 0), 1.0]
      ]
    })
    .border({ width: 1, color: this.palette().cardBorder })
    .alignItems(VerticalAlign.Center)
    .onClick(() => {
      this.openGameDetail(item);
    })
  }

  build() {
    Stack({ alignContent: Alignment.BottomEnd }) {
      Column() {
        // Flat Top App Bar (matches Android LauncherActivity)
        Row() {
          Text('AliceHub')
            .fontSize(20)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.palette().textPrimary)
            .layoutWeight(1)

          // Search icon button
          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_search'))
              .width(22)
              .height(22)
              .objectFit(ImageFit.Contain)
              .fillColor(this.showSearch ? this.palette().accent : this.palette().textPrimary)
          }
          .width(40)
          .height(40)
          .borderRadius(20)
          .backgroundColor(this.showSearch ? this.palette().chipBg : Color.Transparent)
          .onClick(() => {
            this.showSearch = !this.showSearch;
            if (!this.showSearch && this.searchQuery.length > 0) {
              this.searchQuery = '';
              this.rebuildVisibleList();
            }
          })

          // Sort icon button (toolbar popup dropdown matching Android)
          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_sort'))
              .width(22)
              .height(22)
              .objectFit(ImageFit.Contain)
              .fillColor(this.activeSort !== 'default' ? this.palette().accent : this.palette().textPrimary)
          }
          .width(40)
          .height(40)
          .borderRadius(20)
          .bindMenu(this.buildSortMenu())

          // Settings icon button
          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_settings'))
              .width(22)
              .height(22)
              .objectFit(ImageFit.Contain)
              .fillColor(this.palette().textPrimary)
          }
          .width(40)
          .height(40)
          .borderRadius(20)
          .onClick(() => {
            this.openSettings();
          })
        }
        .width('100%')
        .height(56)
        .padding({ left: 16, right: 8 })
        .backgroundColor(this.palette().background)
        .alignItems(VerticalAlign.Center)

        // Optional Update Banner (matches launcher.xml update_banner)
        if (this.availableUpdate !== null) {
          Column() {
            Row({ space: 10 }) {
              Image($r('app.media.ic_download'))
                .width(18)
                .height(18)
                .objectFit(ImageFit.Contain)
                .fillColor(this.palette().infoFg)

              Text('AliceHub ' + this.availableUpdate.tag + ' 已发布')
                .fontSize(13)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette().infoFg)
                .maxLines(1)
                .textOverflow({ overflow: TextOverflow.Ellipsis })
                .layoutWeight(1)

              Image($r('app.media.ic_chevron_right'))
                .width(18)
                .height(18)
                .objectFit(ImageFit.Contain)
                .fillColor(this.palette().infoFg)
            }
            .width('100%')
            .constraintSize({ minHeight: 46 })
            .padding({ left: 14, right: 10, top: 10, bottom: 10 })
            .borderRadius(16)
            .backgroundColor(this.palette().infoBg)
            .alignItems(VerticalAlign.Center)
            .onClick(() => {
              this.openUpdateReleaseUrl();
            })
          }
          .width('100%')
          .padding({ left: 16, right: 16, top: 2, bottom: 6 })
        }

        // Collapsible Search Bar (matches launcher.xml search_bar_container)
        if (this.showSearch) {
          Column() {
            Row() {
              Image($r('app.media.ic_search'))
                .width(20)
                .height(20)
                .objectFit(ImageFit.Contain)
                .fillColor(this.palette().textMuted)

              TextInput({ placeholder: '搜索游戏名称或目录', text: this.searchQuery })
                .layoutWeight(1)
                .height('100%')
                .margin({ left: 8 })
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(Color.Transparent)
                .padding({ left: 2, right: 4 })
                .onChange((val: string) => {
                  this.searchQuery = val;
                  this.rebuildVisibleList();
                })

              Stack({ alignContent: Alignment.Center }) {
                Image($r('app.media.ic_close'))
                  .width(19)
                  .height(19)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette().textSecondary)
              }
              .width(38)
              .height(38)
              .borderRadius(19)
              .onClick(() => {
                if (this.searchQuery.length > 0) {
                  this.searchQuery = '';
                  this.rebuildVisibleList();
                } else {
                  this.showSearch = false;
                }
              })
            }
            .width('100%')
            .height(48)
            .padding({ left: 14, right: 6 })
            .borderRadius(20)
            .backgroundColor(this.palette().surface)
            .border({ width: 1, color: this.palette().cardBorder })
            .alignItems(VerticalAlign.Center)
          }
          .width('100%')
          .padding({ left: 16, right: 16, top: 2, bottom: 6 })
        }

        // Row 1: Primary Filter Chip Strip + Collapsible Engine Toggle (matches Android PR #359)
        Scroll() {
          Row({ space: 8 }) {
            ForEach(PRIMARY_FILTER_OPTIONS, (opt: FilterOption) => {
              Text(opt.label)
                .height(38)
                .constraintSize({ minWidth: 56 })
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .textAlign(TextAlign.Center)
                .fontColor(this.activeFilter === opt.key ? this.palette().onAccent : this.palette().textSecondary)
                .backgroundColor(this.activeFilter === opt.key ? this.palette().accent : this.palette().surface)
                .border({
                  width: 1,
                  color: this.activeFilter === opt.key ? this.palette().accent : this.palette().cardBorder
                })
                .padding({ left: 14, right: 14 })
                .borderRadius(100)
                .onClick(() => {
                  this.activeFilter = opt.key;
                  this.enginesExpanded = false;
                  this.rebuildVisibleList();
                })
            }, (opt: FilterOption) => opt.key)

            Text(this.engineToggleChipLabel())
              .height(38)
              .constraintSize({ minWidth: 64 })
              .fontSize(13)
              .fontWeight(FontWeight.Medium)
              .textAlign(TextAlign.Center)
              .fontColor(this.engineToggleChipSelected() ? this.palette().onAccent : this.palette().textSecondary)
              .backgroundColor(this.engineToggleChipSelected() ? this.palette().accent : this.palette().surface)
              .border({
                width: 1,
                color: this.engineToggleChipSelected() ? this.palette().accent : this.palette().cardBorder
              })
              .padding({ left: 14, right: 14 })
              .borderRadius(100)
              .onClick(() => {
                this.enginesExpanded = !this.enginesExpanded;
              })
          }
          .padding({ left: 16, right: 16, top: 4, bottom: this.enginesExpanded ? 4 : 8 })
          .alignItems(VerticalAlign.Center)
        }
        .scrollable(ScrollDirection.Horizontal)
        .scrollBar(BarState.Off)
        .width('100%')

        // Row 2: Collapsible Engine Sub-Filter Strip
        if (this.enginesExpanded) {
          Scroll() {
            Row({ space: 8 }) {
              ForEach(ENGINE_FILTER_OPTIONS, (opt: FilterOption) => {
                Text(opt.label)
                  .height(36)
                  .constraintSize({ minWidth: 64 })
                  .fontSize(13)
                  .fontWeight(FontWeight.Medium)
                  .textAlign(TextAlign.Center)
                  .fontColor(this.activeFilter === opt.key ? this.palette().onAccent : this.palette().textSecondary)
                  .backgroundColor(this.activeFilter === opt.key ? this.palette().accent : this.palette().surface)
                  .border({
                    width: 1,
                    color: this.activeFilter === opt.key ? this.palette().accent : this.palette().cardBorder
                  })
                  .padding({ left: 14, right: 14 })
                  .borderRadius(100)
                  .onClick(() => {
                    this.activeFilter = opt.key;
                    this.rebuildVisibleList();
                  })
              }, (opt: FilterOption) => opt.key)
            }
            .padding({ left: 16, right: 16, top: 2, bottom: 8 })
            .alignItems(VerticalAlign.Center)
          }
          .scrollable(ScrollDirection.Horizontal)
          .scrollBar(BarState.Off)
          .width('100%')
        }

        // Single-Column Horizontal Game Card List (virtualized via LazyForEach)
        if (this.itemCount === 0) {
          Column({ space: 12 }) {
            Text(this.emptyStateTitle())
              .fontSize(16)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)

            Text('可切换筛选条件，或点击右下角「+」导入本地游戏压缩包或文件夹。')
              .fontSize(13)
              .lineHeight(19)
              .fontColor(this.palette().textMuted)
              .textAlign(TextAlign.Center)
              .padding({ left: 32, right: 32 })

            if (this.activeFilter !== 'all' || this.searchQuery.length > 0) {
              Button('重置筛选')
                .height(40)
                .fontSize(14)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().onAccent)
                .backgroundColor(this.palette().accent)
                .borderRadius(20)
                .padding({ left: 22, right: 22 })
                .onClick(() => {
                  this.activeFilter = 'all';
                  this.enginesExpanded = false;
                  this.searchQuery = '';
                  this.rebuildVisibleList();
                })
            }
          }
          .layoutWeight(1)
          .width('100%')
          .justifyContent(FlexAlign.Center)
          .alignItems(HorizontalAlign.Center)
        } else {
          List({ space: 12, scroller: this.listScroller }) {
            LazyForEach(this.dataSource, (item: GameListItem) => {
              ListItem() {
                if (item.sectionHeader !== undefined && item.sectionHeader.length > 0) {
                  this.buildSectionHeader(item)
                } else {
                  this.buildGameCard(item)
                }
              }
            }, (item: GameListItem) => this.buildItemKey(item))
          }
          .cachedCount(6)
          .width('100%')
          .layoutWeight(1)
          .padding({ left: 16, right: 16 })
          .contentStartOffset(4)
          .contentEndOffset(88)
          .scrollBar(BarState.Off)
          .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
        }
      }
      .width('100%')
      .height('100%')
      .backgroundColor(this.palette().background)
      .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])

      // Floating Action Button (+)
      Stack({ alignContent: Alignment.Center }) {
        Image($r('app.media.ic_add'))
          .width(24)
          .height(24)
          .objectFit(ImageFit.Contain)
          .fillColor(this.palette().onAccent)
      }
      .width(56)
      .height(56)
      .borderRadius(28)
      .backgroundColor(this.palette().accent)
      .shadow({ radius: 14, color: '#40000000', offsetX: 0, offsetY: 5 })
      .margin({ right: 20, bottom: 20 })
      .onClick(() => {
        this.showImportDialog = true;
      })

      // Android 24vp Rounded Import Dialog
      if (this.showImportDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
            .onClick(() => {
              this.showImportDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_add'),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('导入其他游戏')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('支持 System 4 / System 3.5 / System 1-3 游戏目录或压缩包')
                  .fontSize(12.5)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Column() {
              Row({ space: 14 }) {
                TonalIconBox({
                  iconRes: $r('app.media.ic_download'),
                  palette: this.palette()
                })
                Column({ space: 2 }) {
                  Text('从压缩包或镜像安装')
                    .fontSize(15)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette().textPrimary)
                  Text('自动解压并识别游戏目录结构与运行引擎')
                    .fontSize(12)
                    .fontColor(this.palette().textMuted)
                }
                .layoutWeight(1)
                .alignItems(HorizontalAlign.Start)

                Image($r('app.media.ic_chevron_right'))
                  .width(20)
                  .height(20)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette().textMuted)
              }
              .width('100%')
              .constraintSize({ minHeight: 62 })
              .padding({ left: 14, right: 12, top: 10, bottom: 10 })
              .alignItems(VerticalAlign.Center)
              .onClick(() => {
                this.startImportArchive();
              })

              CardDivider({ palette: this.palette(), insetHorizontal: 16 })

              Row({ space: 14 }) {
                TonalIconBox({
                  iconRes: $r('app.media.ic_folder_open'),
                  palette: this.palette()
                })
                Column({ space: 2 }) {
                  Text('从文件夹安装')
                    .fontSize(15)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette().textPrimary)
                  Text('选择已解压好的游戏目录复制到应用存储')
                    .fontSize(12)
                    .fontColor(this.palette().textMuted)
                }
                .layoutWeight(1)
                .alignItems(HorizontalAlign.Start)

                Image($r('app.media.ic_chevron_right'))
                  .width(20)
                  .height(20)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette().textMuted)
              }
              .width('100%')
              .constraintSize({ minHeight: 62 })
              .padding({ left: 14, right: 12, top: 10, bottom: 10 })
              .alignItems(VerticalAlign.Center)
              .onClick(() => {
                this.startImportFolder();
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
                this.showImportDialog = false;
              })
          }
          .width('90%')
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

      // Import Progress Overlay
      if (this.importing) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#88000000')
            .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_download'),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('正在导入游戏')
                  .fontSize(18)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text(this.importProgressPercent.toString() + '%')
                  .fontSize(12.5)
                  .fontFamily('monospace')
                  .fontColor(this.palette().accent)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Progress({ value: this.importProgressPercent, total: 100, type: ProgressType.Linear })
              .width('100%')
              .color(this.palette().accent)

            Text(this.importProgressMsg)
              .fontSize(13)
              .lineHeight(18)
              .fontColor(this.palette().textSecondary)
              .maxLines(3)
              .textOverflow({ overflow: TextOverflow.Ellipsis })
              .width('100%')

            Button(this.importCancelling ? '正在取消…' : '取消导入')
              .width('100%')
              .height(42)
              .fontSize(14.5)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().btnTonal)
              .borderRadius(14)
              .enabled(!this.importCancelling)
              .onClick(() => {
                this.cancelActiveImport();
              })
          }
          .width('88%')
          .constraintSize({ maxWidth: 420 })
          .padding(20)
          .borderRadius(24)
          .backgroundColor(this.palette().surfaceDialog)
          .border({ width: 1, color: this.palette().cardBorder })
        }
        .width('100%')
        .height('100%')
        .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette().background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}
