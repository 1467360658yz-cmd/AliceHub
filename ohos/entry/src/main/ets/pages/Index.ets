import { promptAction, router } from '@kit.ArkUI';
import {
  CatalogFilter,
  CatalogSort,
  GameDetailParams,
  GameListItem,
  InstalledGameInfo,
  TransferProgress
} from '../model/Types';
import {
  engineBadgeBg,
  engineBadgeFg,
  engineDisplayName,
  formatBytes,
  getThemePalette,
  ThemePalette
} from '../model/Theme';
import { CatalogService } from '../services/CatalogService';
import { GameStorageService } from '../services/GameStorageService';
import { SettingsService } from '../services/SettingsService';
import { GameIconView } from '../components/GameIconView';

interface FilterOption {
  key: CatalogFilter;
  label: string;
}

interface SortOption {
  key: CatalogSort;
  label: string;
}

const FILTER_OPTIONS: FilterOption[] = [
  { key: 'all', label: '全部' },
  { key: 'installed', label: '已安装' },
  { key: 'favorite', label: '收藏' },
  { key: 'xsystem4', label: 'System 4' },
  { key: 'xsystem35', label: 'System 3.5' },
  { key: 'system3', label: 'System 3' }
];

const SORT_OPTIONS: SortOption[] = [
  { key: 'default', label: '默认' },
  { key: 'name', label: '名称' },
  { key: 'releaseDate', label: '发售日期' },
  { key: 'recent', label: '最近游玩' }
];

@Entry
@Component
struct Index {
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @State private items: GameListItem[] = [];
  @State private installedCount: number = 0;
  @State private activeFilter: CatalogFilter = 'all';
  @State private activeSort: CatalogSort = 'default';
  @State private searchQuery: string = '';
  @State private showSearch: boolean = false;
  @State private showSortBar: boolean = false;
  @State private showImportSheet: boolean = false;
  @State private columnsTemplate: string = '1fr 1fr';
  @State private importing: boolean = false;
  @State private importProgressMsg: string = '';
  @State private importProgressPercent: number = 0;
  private installedCache: InstalledGameInfo[] = [];

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  aboutToAppear(): void {
    SettingsService.getInstance().ensureInit();
    CatalogService.getInstance().loadCatalog();
    this.refreshLibrary();
  }

  onPageShow(): void {
    this.refreshLibrary();
  }

  private refreshLibrary(): void {
    try {
      this.installedCache = GameStorageService.getInstance().scanInstalledGames();
    } catch (_err) {
      this.installedCache = [];
    }
    this.installedCount = this.installedCache.length;
    this.rebuildVisibleList();
  }

  private rebuildVisibleList(): void {
    this.items = CatalogService.getInstance().buildUnifiedList(
      this.installedCache,
      this.activeFilter,
      this.activeSort,
      this.searchQuery
    );
  }

  private updateResponsiveColumns(widthVp: number): void {
    if (widthVp >= 920) {
      this.columnsTemplate = '1fr 1fr 1fr 1fr';
    } else if (widthVp >= 600) {
      this.columnsTemplate = '1fr 1fr 1fr';
    } else {
      this.columnsTemplate = '1fr 1fr';
    }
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

  private handleToggleFavorite(item: GameListItem): void {
    SettingsService.getInstance().toggleFavorite(item.key);
    this.rebuildVisibleList();
  }

  private startImportArchive(): void {
    this.showImportSheet = false;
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
    this.showImportSheet = false;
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

  private sortButtonLabel(): string {
    for (let i = 0; i < SORT_OPTIONS.length; i++) {
      if (SORT_OPTIONS[i].key === this.activeSort) {
        return '排序: ' + SORT_OPTIONS[i].label;
      }
    }
    return '排序';
  }

  @Builder
  private buildGameCard(item: GameListItem) {
    Column({ space: 10 }) {
      Row({ space: 10 }) {
        GameIconView({
          iconFile: item.iconFile,
          title: item.title,
          accentColor: item.accentColor,
          frameBorderColor: item.borderColor,
          iconSize: 52,
          cornerRadius: 13,
          isDark: this.palette().isDark
        })

        Column({ space: 4 }) {
          Row() {
            Text(engineDisplayName(item.engine))
              .fontSize(10)
              .fontWeight(FontWeight.Medium)
              .fontColor(engineBadgeFg(item.engine, this.palette().isDark))
              .backgroundColor(engineBadgeBg(item.engine, this.palette().isDark))
              .padding({ left: 6, right: 6, top: 2, bottom: 2 })
              .borderRadius(6)

            Blank()

            Text(item.isFavorite ? '★' : '☆')
              .fontSize(18)
              .fontColor(item.isFavorite ? this.palette().warning : this.palette().textMuted)
              .padding({ left: 6, right: 2, top: 0, bottom: 2 })
              .onClick(() => {
                this.handleToggleFavorite(item);
              })
          }
          .width('100%')

          Row({ space: 4 }) {
            if (item.isInstalled) {
              Text('已安装')
                .fontSize(10)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().success)
                .backgroundColor(this.palette().successBg)
                .padding({ left: 6, right: 6, top: 2, bottom: 2 })
                .borderRadius(6)
            }
            if (item.hasChinese) {
              Text('熟肉')
                .fontSize(10)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().chipText)
                .backgroundColor(this.palette().chipBg)
                .padding({ left: 6, right: 6, top: 2, bottom: 2 })
                .borderRadius(6)
            }
          }
          .width('100%')
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start)
      }
      .width('100%')
      .alignItems(VerticalAlign.Top)

      Text(item.title)
        .fontSize(14)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.palette().textPrimary)
        .maxLines(2)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .lineHeight(19)
        .width('100%')

      Row() {
        if (item.installed !== null) {
          Text(formatBytes(item.installed.sizeBytes))
            .fontSize(11)
            .fontColor(this.palette().textMuted)
        } else if (item.releaseDate.length > 0) {
          Text(item.releaseDate)
            .fontSize(11)
            .fontColor(this.palette().textMuted)
        } else {
          Text('未安装')
            .fontSize(11)
            .fontColor(this.palette().textMuted)
        }
        Blank()
        if (item.installed !== null && item.installed.hasMod) {
          Text('MOD')
            .fontSize(10)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.palette().accent)
        }
      }
      .width('100%')
    }
    .width('100%')
    .padding(12)
    .borderRadius(16)
    .backgroundColor(this.palette().surface)
    .border({
      width: item.isInstalled ? 1.5 : 1,
      color: item.isInstalled ? this.palette().accent : this.palette().cardBorder
    })
    .onClick(() => {
      this.openGameDetail(item);
    })
  }

  build() {
    Stack({ alignContent: Alignment.BottomEnd }) {
      Column() {
        // Top Header Bar
        Row({ space: 8 }) {
          Column({ space: 2 }) {
            Text('AliceHub')
              .fontSize(22)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
            Text('已安装 ' + this.installedCount.toString() + ' 款 · 共 ' + this.items.length.toString() + ' 项')
              .fontSize(11)
              .fontColor(this.palette().textMuted)
          }
          .alignItems(HorizontalAlign.Start)

          Blank()

          Button(this.showSearch ? '收起' : '搜索')
            .height(34)
            .fontSize(13)
            .fontColor(this.showSearch ? this.palette().onAccent : this.palette().textPrimary)
            .backgroundColor(this.showSearch ? this.palette().accent : this.palette().surfaceVariant)
            .borderRadius(17)
            .padding({ left: 12, right: 12 })
            .onClick(() => {
              this.showSearch = !this.showSearch;
              if (!this.showSearch && this.searchQuery.length > 0) {
                this.searchQuery = '';
                this.rebuildVisibleList();
              }
            })

          Button(this.sortButtonLabel())
            .height(34)
            .fontSize(13)
            .fontColor(this.showSortBar ? this.palette().onAccent : this.palette().textPrimary)
            .backgroundColor(this.showSortBar ? this.palette().accent : this.palette().surfaceVariant)
            .borderRadius(17)
            .padding({ left: 12, right: 12 })
            .onClick(() => {
              this.showSortBar = !this.showSortBar;
            })

          Button('设置')
            .height(34)
            .fontSize(13)
            .fontColor(this.palette().textPrimary)
            .backgroundColor(this.palette().surfaceVariant)
            .borderRadius(17)
            .padding({ left: 12, right: 12 })
            .onClick(() => {
              this.openSettings();
            })
        }
        .width('100%')
        .padding({ left: 16, right: 16, top: 12, bottom: 8 })

        // Search input
        if (this.showSearch) {
          Row({ space: 8 }) {
            TextInput({ placeholder: '搜索游戏名、别名、ID、熟肉/生肉…', text: this.searchQuery })
              .layoutWeight(1)
              .height(40)
              .fontSize(14)
              .fontColor(this.palette().textPrimary)
              .placeholderColor(this.palette().textMuted)
              .backgroundColor(this.palette().surface)
              .borderRadius(20)
              .border({ width: 1, color: this.palette().cardBorder })
              .padding({ left: 14, right: 14 })
              .onChange((val: string) => {
                this.searchQuery = val;
                this.rebuildVisibleList();
              })

            if (this.searchQuery.length > 0) {
              Button('清空')
                .height(38)
                .fontSize(13)
                .fontColor(this.palette().textPrimary)
                .backgroundColor(this.palette().surfaceVariant)
                .borderRadius(19)
                .onClick(() => {
                  this.searchQuery = '';
                  this.rebuildVisibleList();
                })
            }
          }
          .width('100%')
          .padding({ left: 16, right: 16, top: 4, bottom: 8 })
        }

        // Sort Selector Bar
        if (this.showSortBar) {
          Scroll() {
            Row({ space: 8 }) {
              ForEach(SORT_OPTIONS, (opt: SortOption) => {
                Text(opt.label)
                  .fontSize(12)
                  .fontWeight(this.activeSort === opt.key ? FontWeight.Medium : FontWeight.Normal)
                  .fontColor(this.activeSort === opt.key ? this.palette().onAccent : this.palette().textSecondary)
                  .backgroundColor(this.activeSort === opt.key ? this.palette().accent : this.palette().surfaceVariant)
                  .padding({ left: 12, right: 12, top: 6, bottom: 6 })
                  .borderRadius(14)
                  .onClick(() => {
                    this.activeSort = opt.key;
                    this.showSortBar = false;
                    this.rebuildVisibleList();
                  })
              }, (opt: SortOption) => opt.key)
            }
            .padding({ left: 16, right: 16 })
          }
          .scrollable(ScrollDirection.Horizontal)
          .scrollBar(BarState.Off)
          .width('100%')
          .padding({ bottom: 8 })
        }

        // Filter Chips Row
        Scroll() {
          Row({ space: 8 }) {
            ForEach(FILTER_OPTIONS, (opt: FilterOption) => {
              Text(opt.label)
                .fontSize(13)
                .fontWeight(this.activeFilter === opt.key ? FontWeight.Medium : FontWeight.Normal)
                .fontColor(this.activeFilter === opt.key ? this.palette().onAccent : this.palette().textSecondary)
                .backgroundColor(this.activeFilter === opt.key ? this.palette().accent : this.palette().surfaceVariant)
                .padding({ left: 14, right: 14, top: 7, bottom: 7 })
                .borderRadius(16)
                .onClick(() => {
                  this.activeFilter = opt.key;
                  this.rebuildVisibleList();
                })
            }, (opt: FilterOption) => opt.key)
          }
          .padding({ left: 16, right: 16 })
        }
        .scrollable(ScrollDirection.Horizontal)
        .scrollBar(BarState.Off)
        .width('100%')
        .padding({ bottom: 10 })

        // Main Game Grid
        if (this.items.length === 0) {
          Column({ space: 12 }) {
            Text('暂无匹配的游戏')
              .fontSize(16)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
            Text('可切换筛选条件，或点击右下角「+」导入本地游戏压缩包或文件夹。')
              .fontSize(13)
              .fontColor(this.palette().textMuted)
              .textAlign(TextAlign.Center)
              .padding({ left: 32, right: 32 })

            if (this.activeFilter !== 'all' || this.searchQuery.length > 0) {
              Button('重置筛选')
                .height(38)
                .fontSize(14)
                .fontColor(this.palette().onAccent)
                .backgroundColor(this.palette().accent)
                .borderRadius(19)
                .padding({ left: 20, right: 20 })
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
          Grid() {
            ForEach(this.items, (item: GameListItem) => {
              GridItem() {
                this.buildGameCard(item)
              }
            }, (item: GameListItem) => item.key + '_' + (item.isInstalled ? '1' : '0') + '_' + (item.isFavorite ? '1' : '0'))
          }
          .columnsTemplate(this.columnsTemplate)
          .columnsGap(10)
          .rowsGap(10)
          .padding({ left: 16, right: 16, top: 2, bottom: 88 })
          .layoutWeight(1)
          .width('100%')
        }
      }
      .width('100%')
      .height('100%')
      .backgroundColor(this.palette().background)
      .onAreaChange((_oldVal: Area, newVal: Area) => {
        if (typeof newVal.width === 'number' && newVal.width > 0) {
          this.updateResponsiveColumns(newVal.width);
        }
      })

      // Floating Action Button (+)
      Button('+')
        .width(56)
        .height(56)
        .fontSize(28)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.palette().onAccent)
        .backgroundColor(this.palette().accent)
        .borderRadius(28)
        .shadow({ radius: 12, color: '#44000000', offsetX: 0, offsetY: 4 })
        .margin({ right: 20, bottom: 24 })
        .onClick(() => {
          this.showImportSheet = true;
        })

      // Local Import Action Modal
      if (this.showImportSheet) {
        Stack({ alignContent: Alignment.Bottom }) {
          Column()
            .width('100%')
            .height('100%')
            .backgroundColor('#80000000')
            .onClick(() => {
              this.showImportSheet = false;
            })

          Column({ space: 12 }) {
            Text('导入本地游戏')
              .fontSize(18)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)
              .width('100%')

            Text('支持 System 4 / System 3.5 / System 3 游戏压缩包或本地目录')
              .fontSize(13)
              .fontColor(this.palette().textSecondary)
              .width('100%')

            Button('从压缩包导入 (ZIP / 7z / RAR / TAR / ISO)')
              .width('100%')
              .height(46)
              .fontSize(15)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().onAccent)
              .backgroundColor(this.palette().accent)
              .borderRadius(14)
              .onClick(() => {
                this.startImportArchive();
              })

            Button('从本地文件夹导入')
              .width('100%')
              .height(46)
              .fontSize(15)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette().textPrimary)
              .backgroundColor(this.palette().surfaceVariant)
              .borderRadius(14)
              .onClick(() => {
                this.startImportFolder();
              })

            Button('取消')
              .width('100%')
              .height(42)
              .fontSize(14)
              .fontColor(this.palette().textSecondary)
              .backgroundColor(Color.Transparent)
              .onClick(() => {
                this.showImportSheet = false;
              })
          }
          .width('100%')
          .constraintSize({ maxWidth: 520 })
          .padding({ left: 20, right: 20, top: 20, bottom: 28 })
          .borderRadius({ topLeft: 22, topRight: 22 })
          .backgroundColor(this.palette().surface)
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
            Text('正在导入游戏')
              .fontSize(17)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette().textPrimary)

            Progress({ value: this.importProgressPercent, total: 100, type: ProgressType.Linear })
              .width('100%')
              .color(this.palette().accent)

            Text(this.importProgressMsg)
              .fontSize(13)
              .fontColor(this.palette().textSecondary)
              .maxLines(3)
              .textOverflow({ overflow: TextOverflow.Ellipsis })
              .width('100%')
          }
          .width('86%')
          .constraintSize({ maxWidth: 420 })
          .padding(20)
          .borderRadius(18)
          .backgroundColor(this.palette().surface)
        }
        .width('100%')
        .height('100%')
      }
    }
    .width('100%')
    .height('100%')
  }
}
