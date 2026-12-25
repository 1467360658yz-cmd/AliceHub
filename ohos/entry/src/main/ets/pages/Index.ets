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
  chipStrokeColor,
  ChipTone,
  computeReadableAccent,
  computeSoftTintBg,
  contrastOnColor,
  getToneColors,
  resolveActivePalette,
  sanitizeHexColor,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';
import { gameIconPadding } from '../components/GameIconView';
import { CatalogService } from '../services/CatalogService';
import { GameDataSource } from '../services/GameDataSource';
import { GameStorageService } from '../services/GameStorageService';
import { IconCacheService } from '../services/IconCacheService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { SettingsService } from '../services/SettingsService';
import { UpdateCheckService } from '../services/UpdateCheckService';
import {
  AndroidTopBar,
  CardDivider,
  TonalIconBox
} from '../components/AndroidUiKit';
import { AppLockOverlay } from '../components/PrivacyDialog';

interface SortOption {
  key: CatalogSort;
  label: string;
}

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
  @Prop innerPadding: number = 0;
  @Prop frameColor: string = '';
  @Prop iconSize: number = 64;
  @Prop cornerRadius: number = 16;
  @Prop isDark: boolean = false;
  @StorageProp('alicehub_icon_epoch') @Watch('onIconEpochChange') iconEpoch: number = 0;
  @StorageProp('alicehub_icon_visible_rev') @Watch('onIconVisibleChange') iconVisibleRev: number = 0;
  @State private pixelMap: image.PixelMap | null = null;

  private requestId: number = 0;
  private retainedPixelMap: image.PixelMap | null = null;
  private disposed: boolean = false;

  aboutToAppear(): void {
    this.disposed = false;
    this.loadIcon();
  }

  aboutToDisappear(): void {
    this.disposed = true;
    this.requestId += 1;
    this.unbindPixelMap();
  }

  private onIconFileChange(): void {
    this.loadIcon();
  }

  private onIconEpochChange(): void {
    this.requestId += 1;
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
    this.requestId += 1;
    const requestId: number = this.requestId;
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
    const needed = (): boolean => !this.disposed && this.requestId === requestId && this.iconEpoch === requestEpoch;
    cacheSvc.loadAndRetainThumbnail(key, targetPx, needed).then((pm: image.PixelMap | null) => {
      if (needed()) {
        this.adoptRetainedPixelMap(pm);
      } else if (pm !== null) {
        cacheSvc.releasePixelMap(pm);
      }
    }).catch((_err: Error) => {
      if (needed()) {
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

  build() {
    Stack({ alignContent: Alignment.Center }) {
      if (this.pixelMap !== null) {
        Image(this.pixelMap)
          .width(this.iconSize - this.innerPadding * 2)
          .height(this.iconSize - this.innerPadding * 2)
          .objectFit(ImageFit.Contain)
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
    .clip(true)
  }
}

@Entry
@Component
struct Index {
  @State private screenInset: number = 16;
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_privacy_locked') privacyLocked: boolean = false;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_settings_rev') @Watch('onSettingsRevChange') settingsRev: number = 0;
  @StorageProp('alicehub_icon_epoch') @Watch('onIconEpochChange') iconEpoch: number = 0;

  @State private itemCount: number = 0;
  @State private activeFilter: CatalogFilter = 'all';
  @State private enginesExpanded: boolean = false;
  @State private activeSort: CatalogSort = 'default';
  @State private onlineInstallEnabled: boolean = false;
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
  private searchTimerId: number = -1;
  private searchController: TextInputController = new TextInputController();
  private installedCache: InstalledGameInfo[] = [];
  private importCancelToken: CancelToken | null = null;
  private lastDefaultFilter: CatalogFilter = 'all';
  private lastDefaultSort: CatalogSort = 'default';
  private hasCheckedStartupUpdate: boolean = false;
  private pageVisible: boolean = true;
  private pageDisappeared: boolean = false;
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
    this.pageDisappeared = false;
    SettingsService.getInstance().ensureInit();
    const gs: GlobalSettings = SettingsService.getInstance().getGlobalSettings();
    this.activeFilter = gs.defaultHomeFilter;
    this.activeSort = gs.defaultSort;
    this.onlineInstallEnabled = gs.onlineInstallEnabled;
    this.lastDefaultFilter = gs.defaultHomeFilter;
    this.lastDefaultSort = gs.defaultSort;

    CatalogService.getInstance().loadCatalog();
    this.refreshLibrary();

    if (gs.prefersPublicStorage) {
      GameStorageService.getInstance().ensurePublicStorageReady(false)
        .then((ready: boolean) => {
          if (!this.pageDisappeared && ready) {
            this.refreshLibrary();
          }
        })
        .catch((_err: Error) => {
          // Graceful fallback to sandbox storage
        });
    }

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
    this.pageDisappeared = true;
    this.cancelSearchTimer();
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
    this.cancelSearchTimer();
  }

  onBackPress(): boolean {
    if (this.privacyLocked) {
      return true;
    }
    if (this.importing) {
      this.cancelActiveImport();
      return true;
    }
    if (this.showImportDialog) {
      this.showImportDialog = false;
      return true;
    }
    if (this.showSearch) {
      this.closeSearch();
      return true;
    }
    return false;
  }

  private onSettingsRevChange(): void {
    this.syncDefaultsIfChanged();
    this.refreshLibrary();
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
    this.onlineInstallEnabled = gs.onlineInstallEnabled;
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

  private prioritizeVisibleIcons(start: number, end: number): void {
    const files: string[] = [];
    const last: number = Math.min(end, this.dataSource.totalCount() - 1);
    for (let index = Math.max(0, start); index <= last; index++) {
      const file: string = this.dataSource.getData(index).iconFile;
      if (file.length > 0) {
        files.push(file);
      }
    }
    IconCacheService.getInstance().setVisibleIcons(files);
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

  private cancelSearchTimer(): void {
    if (this.searchTimerId !== -1) {
      clearTimeout(this.searchTimerId);
      this.searchTimerId = -1;
    }
  }

  private updateResults(): void {
    this.cancelSearchTimer();
    this.rebuildVisibleList();
    if (this.itemCount > 0) {
      try {
        this.listScroller.scrollToIndex(0);
      } catch (_err) {
        // When leaving the empty state the list mounts at the first row.
      }
    }
  }

  private changeSearch(query: string): void {
    this.searchQuery = query;
    this.cancelSearchTimer();
    if (query.length === 0) {
      this.updateResults();
      return;
    }
    this.searchTimerId = setTimeout(() => {
      this.searchTimerId = -1;
      this.updateResults();
    }, 100);
  }

  private closeSearch(): void {
    this.searchController.stopEditing();
    this.showSearch = false;
    this.changeSearch('');
  }

  private emptyStateIcon(): Resource {
    if (this.searchQuery.trim().length > 0) {
      return $r('app.media.ic_search');
    }
    if (this.activeFilter === 'favorite') {
      return $r('app.media.ic_star_outline');
    }
    if (this.activeFilter === 'installed') {
      return $r('app.media.ic_folder_open');
    }
    return $r('app.media.ic_extension');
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
    this.updateResults();
  }

  private engineChipTone(engine: GameEngine): ChipTone {
    if (engine === 'xsystem35') {
      return 'engineS35';
    }
    if (engine === 'system3') {
      return 'engineS13';
    }
    return 'engineS4';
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
      (this.onlineInstallEnabled ? (item.hasChinese ? '1' : '0') : '-') + '|' +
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

  private chipSelected(filter: CatalogFilter | 'engine'): boolean {
    return filter === 'engine' ? this.engineToggleChipSelected() : this.activeFilter === filter;
  }

  @Builder
  private filterChip(filter: CatalogFilter | 'engine') {
    Button(filter === 'engine' ? this.engineToggleChipLabel() : catalogFilterLabel(filter),
      { type: ButtonType.Capsule })
      .height(38)
      .constraintSize({ minWidth: 56 })
      .fontSize(13)
      .fontWeight(FontWeight.Medium)
      .fontColor(this.chipSelected(filter) ? this.palette().onAccent : this.palette().textSecondary)
      .backgroundColor(this.chipSelected(filter) ? this.palette().accent : this.palette().surface)
      .border({ width: 1, color: this.chipSelected(filter) ? this.palette().accent : this.palette().cardBorder })
      .padding({ left: 11, right: 11 })
      .accessibilitySelected(this.chipSelected(filter))
      .onClick(() => {
        if (filter === 'engine') {
          this.enginesExpanded = !this.enginesExpanded;
          return;
        }
        this.activeFilter = filter;
        if (!this.isEngineFilter(filter)) {
          this.enginesExpanded = false;
        }
        this.updateResults();
      })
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
        .fontSize(13)
        .fontWeight(FontWeight.Medium)
        .letterSpacing(0.39)
        .fontColor(this.palette().accent)
        .layoutWeight(1)

      Text((item.sectionCount !== undefined ? item.sectionCount : 0).toString())
        .fontSize(12)
        .fontColor(this.palette().textMuted)
    }
    .width('100%')
    .padding({ left: 4, right: 4, top: item.sectionIconStar === true ? 4 : 12, bottom: 0 })
    .alignItems(VerticalAlign.Center)
  }

  // Inline the list's fixed-size chips to avoid a wrapper Column and a deep
  // @Prop copy of the entire palette for every badge on every new card.
  @Builder
  private buildListChip(label: string, tone: ChipTone, showDot: boolean) {
    Row({ space: 5 }) {
      if (showDot) {
        Column()
          .width(6)
          .height(6)
          .borderRadius(3)
          .backgroundColor(getToneColors(tone, this.palette()).fg)
      }
      Text(label)
        .fontSize(11)
        .fontWeight(FontWeight.Bold)
        .fontColor(getToneColors(tone, this.palette()).fg)
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
    }
    .padding({ left: 7, right: 7, top: 3, bottom: 3 })
    .borderRadius(100)
    .backgroundColor(getToneColors(tone, this.palette()).bg)
    .border({ width: 0.75, color: chipStrokeColor(getToneColors(tone, this.palette()).fg, this.palette().isDark) })
    .alignItems(VerticalAlign.Center)
    .margin({ right: 4, top: 4 })
  }

  @Builder
  private buildGameCard(item: GameListItem) {
    Row() {
      CachedGameIcon({
        iconFile: item.iconFile,
        title: item.title,
        accentColor: item.accentColor,
        innerPadding: gameIconPadding(item.catalogId, 64),
        frameColor: this.itemFrameColor(item),
        iconSize: 64,
        cornerRadius: 16,
        isDark: this.palette().isDark
      })

      Column() {
        Row({ space: 4 }) {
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
              .margin({ top: 2 })
              .flexShrink(0)
          }
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)

        Flex({ wrap: FlexWrap.Wrap, alignItems: ItemAlign.Center }) {
          this.buildListChip(item.isInstalled ? '已安装' : '未安装', item.isInstalled ? 'success' : 'neutral', true)
          if (this.onlineInstallEnabled) {
            this.buildListChip(item.hasChinese ? '熟肉' : '生肉', item.hasChinese ? 'primary' : 'warning', false)
          }
          this.buildListChip(engineDisplayLabel(item.engine), this.engineChipTone(item.engine), false)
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
        [withAlphaHex(item.accentColor, 0), 0.5],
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
        AndroidTopBar({
          titleText: 'AliceHub',
          palette: this.palette(),
          screenInset: $screenInset,
          showBack: false
        }) {
          // Search icon button
          Button({ type: ButtonType.Circle }) {
            Image($r('app.media.ic_search'))
              .width(24)
              .height(24)
              .objectFit(ImageFit.Contain)
              .fillColor(this.showSearch ? this.palette().accent : this.palette().textPrimary)
          }
          .width(48)
          .height(48)
          .padding(0)
          .backgroundColor(Color.Transparent)
          .accessibilityText(this.showSearch ? '关闭搜索' : '搜索游戏')
          .onClick(() => {
            if (this.showSearch) {
              this.closeSearch();
            } else {
              this.showSearch = true;
            }
          })

          // Sort icon button (toolbar popup dropdown matching Android)
          Button({ type: ButtonType.Circle }) {
            Image($r('app.media.ic_sort'))
              .width(24)
              .height(24)
              .objectFit(ImageFit.Contain)
              .fillColor(this.activeSort !== 'default' ? this.palette().accent : this.palette().textPrimary)
          }
          .width(48)
          .height(48)
          .padding(0)
          .backgroundColor(Color.Transparent)
          .accessibilityText('游戏排序')
          .bindMenu(this.buildSortMenu())

          // Settings icon button
          Button({ type: ButtonType.Circle }) {
            Image($r('app.media.ic_settings'))
              .width(24)
              .height(24)
              .objectFit(ImageFit.Contain)
              .fillColor(this.palette().textPrimary)
          }
          .width(48)
          .height(48)
          .padding(0)
          .backgroundColor(Color.Transparent)
          .accessibilityText('设置')
          .onClick(() => {
            this.openSettings();
          })
        }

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
            .constraintSize({ minHeight: 48 })
            .padding({ left: 14, right: 10, top: 10, bottom: 10 })
            .borderRadius(16)
            .backgroundColor(this.palette().infoBg)
            .alignItems(VerticalAlign.Center)
            .onClick(() => {
              this.openUpdateReleaseUrl();
            })
          }
          .width('100%')
          .padding({ left: this.screenInset, right: this.screenInset, top: 4, bottom: 4 })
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

              TextInput({ placeholder: '搜索游戏名称或目录', text: this.searchQuery, controller: this.searchController })
                .id('launcherSearch')
                .defaultFocus(true)
                .enterKeyType(EnterKeyType.Search)
                .onAppear(() => {
                  this.getUIContext().getFocusController().requestFocus('launcherSearch');
                })
                .onSubmit(() => {
                  this.updateResults();
                  this.searchController.stopEditing();
                })
                .layoutWeight(1)
                .height('100%')
                .margin({ left: 8 })
                .fontSize(14)
                .fontColor(this.palette().textPrimary)
                .placeholderColor(this.palette().textMuted)
                .backgroundColor(Color.Transparent)
                .padding({ left: 2, right: 4 })
                .onChange((val: string) => {
                  this.changeSearch(val);
                })

              Button({ type: ButtonType.Circle }) {
                Image($r('app.media.ic_close'))
                  .width(19)
                  .height(19)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette().textSecondary)
              }
              .width(38)
              .height(38)
              .padding(0)
              .backgroundColor(Color.Transparent)
              .accessibilityText(this.searchQuery.length > 0 ? '清空搜索' : '关闭搜索')
              .onClick(() => {
                if (this.searchQuery.length > 0) {
                  this.changeSearch('');
                } else {
                  this.closeSearch();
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
          .padding({ left: this.screenInset, right: this.screenInset, top: 4, bottom: 4 })
        }

        // Row 1: Primary Filter Chip Strip + Collapsible Engine Toggle (matches Android PR #359)
        Scroll() {
          Row({ space: 8 }) {
            this.filterChip('all')
            this.filterChip('favorite')
            this.filterChip('installed')
            this.filterChip('engine')
          }
          .padding({ left: this.screenInset, right: this.screenInset, top: 6, bottom: 4 })
          .alignItems(VerticalAlign.Center)
        }
        .scrollable(ScrollDirection.Horizontal)
        .scrollBar(BarState.Off)
        .width('100%')

        // Row 2: Collapsible Engine Sub-Filter Strip
        if (this.enginesExpanded) {
          Scroll() {
            Row({ space: 8 }) {
              this.filterChip('xsystem4')
              this.filterChip('xsystem35')
              this.filterChip('system3')
            }
            .padding({ left: this.screenInset, right: this.screenInset, top: 4, bottom: 4 })
            .alignItems(VerticalAlign.Center)
          }
          .scrollable(ScrollDirection.Horizontal)
          .scrollBar(BarState.Off)
          .width('100%')
        }

        // Single-Column Horizontal Game Card List (virtualized via LazyForEach)
        if (this.itemCount === 0) {
          Column({ space: 10 }) {
            Image(this.emptyStateIcon())
              .width(36)
              .height(36)
              .objectFit(ImageFit.Contain)
              .fillColor(this.palette().textMuted)
            Text(this.emptyStateTitle())
              .fontSize(14)
              .fontColor(this.palette().textSecondary)
              .textAlign(TextAlign.Center)
          }
          .layoutWeight(1)
          .width('100%')
          .padding({ top: 48, left: 24, right: 24, bottom: 32 })
          .justifyContent(FlexAlign.Start)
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
          .onScrollIndex((start: number, end: number) => {
            this.prioritizeVisibleIcons(start, end);
          })
          .width('100%')
          .layoutWeight(1)
          .padding({ left: this.screenInset, right: this.screenInset })
          .contentStartOffset(8)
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
      Button({ type: ButtonType.Circle }) {
        Image($r('app.media.ic_add'))
          .width(24)
          .height(24)
          .objectFit(ImageFit.Contain)
          .fillColor(this.palette().onAccent)
      }
      .width(56)
      .height(56)
      .padding(0)
      .backgroundColor(this.palette().accent)
      .shadow({ radius: 14, color: '#40000000', offsetX: 0, offsetY: 5 })
      .margin({ right: 20, bottom: 20 })
      .accessibilityText('导入其他游戏')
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
