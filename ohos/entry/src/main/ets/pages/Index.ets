import { promptAction, router } from '@kit.ArkUI';
import {
  CatalogFilter,
  CatalogSort,
  GameDetailParams,
  GameListItem,
  GlobalSettings,
  InstalledGameInfo,
  TransferProgress,
  UpdateCheckResult,
  UpdateReleaseInfo
} from '../model/Types';
import {
  accentCardWashStart,
  resolveActivePalette,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';
import { CatalogService } from '../services/CatalogService';
import { GameStorageService } from '../services/GameStorageService';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { SettingsService } from '../services/SettingsService';
import { UpdateCheckService } from '../services/UpdateCheckService';
import { GameIconView } from '../components/GameIconView';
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
  subtitle: string;
}

const FILTER_OPTIONS: FilterOption[] = [
  { key: 'all', label: '全部' },
  { key: 'favorite', label: '收藏' },
  { key: 'installed', label: '已安装' },
  { key: 'xsystem4', label: 'System 4' },
  { key: 'xsystem35', label: 'System 3.5' },
  { key: 'system3', label: 'System 1-3' }
];

const SORT_OPTIONS: SortOption[] = [
  { key: 'default', label: '默认排序', subtitle: '已安装、收藏与熟肉作品优先' },
  { key: 'name', label: '按名称', subtitle: '按游戏标题字母与拼音顺序排列' },
  { key: 'releaseDate', label: '按发售日期', subtitle: '按作品原版发售时间从新到旧' },
  { key: 'recent', label: '最近游玩', subtitle: '按最近启动游玩时间排序' }
];

@Entry
@Component
struct Index {
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @StorageProp('alicehub_settings_rev') @Watch('onSettingsRevChange') settingsRev: number = 0;

  @State private items: GameListItem[] = [];
  @State private itemsVersion: number = 0;
  @State private activeFilter: CatalogFilter = 'all';
  @State private activeSort: CatalogSort = 'default';
  @State private searchQuery: string = '';
  @State private showSearch: boolean = false;
  @State private showSortDialog: boolean = false;
  @State private showImportDialog: boolean = false;
  @State private importing: boolean = false;
  @State private importProgressMsg: string = '';
  @State private importProgressPercent: number = 0;
  @State private availableUpdate: UpdateReleaseInfo | null = null;

  private installedCache: InstalledGameInfo[] = [];
  private itemsByKey: Map<string, GameListItem> = new Map<string, GameListItem>();
  private lastDefaultFilter: CatalogFilter = 'all';
  private lastDefaultSort: CatalogSort = 'default';
  private hasCheckedStartupUpdate: boolean = false;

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

  onPageShow(): void {
    this.syncDefaultsIfChanged();
    CatalogService.getInstance().notifyIconViewsVisible();
    this.refreshLibrary();
  }

  onBackPress(): boolean {
    if (this.showImportDialog) {
      this.showImportDialog = false;
      return true;
    }
    if (this.showSortDialog) {
      this.showSortDialog = false;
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
    const nextItems: GameListItem[] = CatalogService.getInstance().buildUnifiedList(
      this.installedCache,
      this.activeFilter,
      this.activeSort,
      this.searchQuery
    );
    const nextMap: Map<string, GameListItem> = new Map<string, GameListItem>();
    for (let i = 0; i < nextItems.length; i++) {
      nextMap.set(nextItems[i].key, nextItems[i]);
    }
    this.itemsByKey = nextMap;
    this.items = nextItems;
    this.itemsVersion += 1;
  }

  private currentItem(itemKey: string, fallback: GameListItem): GameListItem {
    const _v: number = this.itemsVersion;
    const found: GameListItem | undefined = this.itemsByKey.get(itemKey);
    if (found !== undefined) {
      return _v >= 0 ? found : found;
    }
    return fallback;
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

  private startImportArchive(): void {
    this.showImportDialog = false;
    this.importing = true;
    this.importProgressMsg = '正在选择游戏压缩包…';
    this.importProgressPercent = 5;

    GameStorageService.getInstance().importLocalArchive(undefined, (p: TransferProgress) => {
      this.importProgressMsg = p.message;
      this.importProgressPercent = p.percent;
    }).then((info: InstalledGameInfo | null) => {
      this.importing = false;
      if (info !== null) {
        this.refreshLibrary();
        promptAction.showToast({ message: '已导入游戏: ' + info.displayName });
      }
    }).catch((err: Error) => {
      this.importing = false;
      promptAction.showToast({ message: '导入失败: ' + err.message });
    });
  }

  private startImportFolder(): void {
    this.showImportDialog = false;
    this.importing = true;
    this.importProgressMsg = '正在选择游戏文件夹…';
    this.importProgressPercent = 10;

    GameStorageService.getInstance().importLocalFolder(undefined, (p: TransferProgress) => {
      this.importProgressMsg = p.message;
      this.importProgressPercent = p.percent;
    }).then((info: InstalledGameInfo | null) => {
      this.importing = false;
      if (info !== null) {
        this.refreshLibrary();
        promptAction.showToast({ message: '已导入游戏: ' + info.displayName });
      }
    }).catch((err: Error) => {
      this.importing = false;
      promptAction.showToast({ message: '导入失败: ' + err.message });
    });
  }

  private itemFrameColor(item: GameListItem): string {
    return item.catalog !== null ? item.catalog.frameColor : '';
  }

  private itemHasMod(item: GameListItem): boolean {
    return item.installed !== null && item.installed.hasMod;
  }

  @Builder
  private buildGameCard(itemKey: string, fallback: GameListItem) {
    Row() {
      GameIconView({
        iconFile: this.currentItem(itemKey, fallback).iconFile,
        title: this.currentItem(itemKey, fallback).title,
        accentColor: this.currentItem(itemKey, fallback).accentColor,
        frameBorderColor: this.currentItem(itemKey, fallback).borderColor,
        frameColor: this.itemFrameColor(this.currentItem(itemKey, fallback)),
        iconSize: 64,
        cornerRadius: 16,
        isDark: this.palette().isDark
      })

      Column() {
        Text(this.currentItem(itemKey, fallback).title)
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor(this.palette().textPrimary)
          .maxLines(2)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
          .width('100%')

        Row({ space: 6 }) {
          StatusChip({
            label: this.currentItem(itemKey, fallback).isInstalled ? '已安装' : '未安装',
            tone: this.currentItem(itemKey, fallback).isInstalled ? 'success' : 'neutral',
            showDot: true,
            palette: this.palette()
          })

          StatusChip({
            label: this.currentItem(itemKey, fallback).hasChinese ? '熟肉' : '生肉',
            tone: this.currentItem(itemKey, fallback).hasChinese ? 'primary' : 'warning',
            palette: this.palette()
          })

          if (this.itemHasMod(this.currentItem(itemKey, fallback))) {
            StatusChip({
              label: 'MOD',
              customAccentHex: this.currentItem(itemKey, fallback).accentColor,
              palette: this.palette()
            })
          }
        }
        .margin({ top: 8 })
        .alignItems(VerticalAlign.Center)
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
        [accentCardWashStart(this.currentItem(itemKey, fallback).accentColor, this.palette().isDark), 0.0],
        [withAlphaHex(this.currentItem(itemKey, fallback).accentColor, 0), 0.55],
        [withAlphaHex(this.currentItem(itemKey, fallback).accentColor, 0), 1.0]
      ]
    })
    .border({ width: 1, color: this.palette().cardBorder })
    .alignItems(VerticalAlign.Center)
    .onClick(() => {
      this.openGameDetail(this.currentItem(itemKey, fallback));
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

          // Sort icon button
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
          .onClick(() => {
            this.showSortDialog = true;
          })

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

              Text('发现新版本 ' + this.availableUpdate.tag + '，点击查看发布页')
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

              TextInput({ placeholder: '搜索游戏名、别名、ID、熟肉/生肉…', text: this.searchQuery })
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

        // Horizontal Filter Chip Strip
        Scroll() {
          Row({ space: 8 }) {
            ForEach(FILTER_OPTIONS, (opt: FilterOption) => {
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
                  this.rebuildVisibleList();
                })
            }, (opt: FilterOption) => opt.key)
          }
          .padding({ left: 16, right: 16, top: 4, bottom: 8 })
          .alignItems(VerticalAlign.Center)
        }
        .scrollable(ScrollDirection.Horizontal)
        .scrollBar(BarState.Off)
        .width('100%')

        // Single-Column Horizontal Game Card List (matches launcher.xml + launcher_item.xml)
        if (this.items.length === 0) {
          Column({ space: 12 }) {
            Text('暂无匹配的游戏')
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
          List({ space: 12 }) {
            ForEach(this.items, (item: GameListItem) => {
              ListItem() {
                this.buildGameCard(item.key, item)
              }
            }, (item: GameListItem) => item.key)
          }
          .width('100%')
          .layoutWeight(1)
          .padding({ left: 16, right: 16, top: 4, bottom: 92 })
          .scrollBar(BarState.Off)
        }
      }
      .width('100%')
      .height('100%')
      .backgroundColor(this.palette().background)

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

      // Android 24vp Rounded Sort Picker Dialog
      if (this.showSortDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showSortDialog = false;
            })

          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_sort'),
                palette: this.palette()
              })
              Column({ space: 2 }) {
                Text('排序方式')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('选择游戏列表的排列顺序')
                  .fontSize(12.5)
                  .fontColor(this.palette().textSecondary)
              }
              .alignItems(HorizontalAlign.Start)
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
                  Row({ space: 12 }) {
                    Column({ space: 2 }) {
                      Text(opt.label)
                        .fontSize(15)
                        .fontWeight(this.activeSort === opt.key ? FontWeight.Bold : FontWeight.Medium)
                        .fontColor(this.activeSort === opt.key ? this.palette().accent : this.palette().textPrimary)
                      Text(opt.subtitle)
                        .fontSize(12)
                        .fontColor(this.palette().textMuted)
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start)

                    if (this.activeSort === opt.key) {
                      Image($r('app.media.ic_check'))
                        .width(20)
                        .height(20)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.palette().accent)
                    }
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 56 })
                  .padding({ left: 16, right: 16, top: 10, bottom: 10 })
                  .alignItems(VerticalAlign.Center)
                  .onClick(() => {
                    this.activeSort = opt.key;
                    this.showSortDialog = false;
                    this.rebuildVisibleList();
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
                this.showSortDialog = false;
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

      // Android 24vp Rounded Import Dialog
      if (this.showImportDialog) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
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
                Text('导入本地游戏')
                  .fontSize(19)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette().textPrimary)
                Text('支持 System 4 / System 3.5 / System 1–3 游戏目录或压缩包')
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
                  Text('导入压缩包 ZIP/7z/RAR/ISO')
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
                  Text('导入本地文件夹')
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
      }

      // Import Progress Overlay
      if (this.importing) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#88000000')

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
      }
    }
    .width('100%')
    .height('100%')
  }
}
