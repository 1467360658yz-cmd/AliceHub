import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  formatBytes,
  formatTimestamp,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import {
  InstalledModInfo,
  ModReleaseEntry
} from '../model/Types';
import {
  createEmptyRance10UidState,
  Rance10UidState
} from '../services/ModAndPatchService';
import {
  ActionRowItem,
  AndroidTopBar,
  CardDivider,
  SectionHeader,
  StatusChip,
  TonalIconBox
} from './AndroidUiKit';

@Component
export struct ModManagerSheet {
  @State private screenInset: number = 16;
  @Prop gameTitle: string = '';
  @Prop accentHex: string = '#3F51B5';
  @Prop isCnPatch: boolean = false;
  @Prop isRance10: boolean = false;
  @Prop rance10Uid: Rance10UidState = createEmptyRance10UidState();
  @Prop supportsOnlineMod: boolean = false;
  @Prop supportsLocalMod: boolean = true;
  @Prop installedMod: InstalledModInfo | null = null;
  @Prop canRestoreVanilla: boolean = false;
  @Prop modReleases: ModReleaseEntry[] = [];
  @Prop loadingMods: boolean = false;
  @Prop busy: boolean = false;
  @Prop busyTitle: string = '';
  @Prop busyMessage: string = '';
  @Prop busyPercent: number = 0;
  @Prop busyBytesInfo: string = '';
  @Prop hasCancelToken: boolean = false;
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onFetchOnlineMods: () => void = () => {};
  onInstallOnlineMod: (release: ModReleaseEntry) => void = (_release: ModReleaseEntry) => {};
  onInstallLocalMod: () => void = () => {};
  onRestoreVanilla: () => void = () => {};
  onCancelTransfer: () => void = () => {};
  onOpenRance10Uid: () => void = () => {};

  private rance10UidDisplayLine(): string {
    if (this.rance10Uid.isLaunchConfigConflict) {
      return 'AsraTest.ini 为启动配置（已保护）';
    }
    if (this.rance10Uid.hasUid) {
      return 'UID：' + this.rance10Uid.uid;
    }
    if (this.rance10Uid.isMalformed) {
      return 'AsraTest.ini 内容格式异常';
    }
    return '未生成（首次启动日不落 MOD 时自动创建）';
  }

  private rance10UidBadgeLabel(): string {
    if (this.rance10Uid.isBoundLocally) {
      return '已绑定';
    }
    if (this.rance10Uid.isLaunchConfigConflict) {
      return '已保护';
    }
    return '';
  }

  private rance10UidBadgeTone(): string {
    if (this.rance10Uid.isBoundLocally) {
      return 'success';
    }
    if (this.rance10Uid.isLaunchConfigConflict) {
      return 'warning';
    }
    return '';
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private sheetTitleText(): string {
    return this.isCnPatch ? '汉化补丁管理' : 'MOD 管理';
  }

  private heroIconRes(): Resource {
    return this.isCnPatch ? $r('app.media.ic_language') : $r('app.media.ic_extension');
  }

  private queryButtonLabel(): string {
    if (this.loadingMods) {
      return '正在查询在线列表…';
    }
    return this.isCnPatch ? '查询在线汉化列表' : '查询在线 MOD / 汉化列表';
  }

  private installedMetaLine(): string {
    if (this.installedMod === null) {
      return '当前运行原版游戏文件，可从在线仓库或本地压缩包应用补丁。';
    }
    const parts: string[] = [];
    parts.push(this.installedMod.source === 'local' ? '本地导入' : '在线安装');
    if (this.installedMod.group.length > 0) {
      parts.push(this.installedMod.group);
    }
    if (this.installedMod.installedAtMs > 0) {
      parts.push(formatTimestamp(this.installedMod.installedAtMs));
    }
    return parts.join(' · ');
  }

  private releaseMetaLine(rel: ModReleaseEntry): string {
    const parts: string[] = [];
    if (rel.expectedSize > 0) {
      parts.push(formatBytes(rel.expectedSize));
    }
    if (rel.uploadedAt.length > 0) {
      parts.push(rel.uploadedAt.replace('T', ' ').substring(0, 16));
    }
    if (parts.length === 0) {
      return rel.fileName;
    }
    return parts.join(' · ');
  }

  private isReleaseInstalled(rel: ModReleaseEntry): boolean {
    if (this.installedMod === null) {
      return false;
    }
    if (rel.fileId > 0 && this.installedMod.fileId === rel.fileId) {
      return true;
    }
    return this.installedMod.version === rel.version;
  }

  build() {
    Column() {
      // Flat Android Top App Bar
      AndroidTopBar({
        titleText: this.sheetTitleText(),
        palette: this.palette,
        screenInset: $screenInset,
        onBack: () => {
          this.onClose();
        }
      }) {
        if (this.supportsOnlineMod) {
          Button({ type: ButtonType.Circle }) {
            Image($r('app.media.ic_refresh'))
              .width(24)
              .height(24)
              .objectFit(ImageFit.Contain)
              .fillColor(this.loadingMods ? this.palette.textMuted : this.palette.textPrimary)
          }
          .width(48)
          .height(48)
          .padding(0)
          .backgroundColor(Color.Transparent)
          .accessibilityText('刷新模组')
          .enabled(!this.loadingMods && !this.busy)
          .onClick(() => {
            this.onFetchOnlineMods();
          })
        }
      }

      Scroll() {
        Column({ space: 12 }) {
          // Status Hero Card
          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: this.heroIconRes(),
                accentHex: this.resolvedAccent(),
                palette: this.palette,
                boxSize: 44,
                glyphSize: 22,
                boxRadius: 14
              })

              Column({ space: 6 }) {
                Text(this.gameTitle.length > 0 ? this.gameTitle : this.sheetTitleText())
                  .fontSize(17)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette.textPrimary)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })

                Row({ space: 6 }) {
                  if (this.installedMod !== null) {
                    StatusChip({
                      label: (this.isCnPatch ? '当前汉化: ' : '当前 MOD: ') + this.installedMod.version,
                      customAccentHex: this.resolvedAccent(),
                      palette: this.palette,
                      showDot: true,
                      chipFontSize: 11.5
                    })
                  } else {
                    StatusChip({
                      label: '原版',
                      tone: 'neutral',
                      palette: this.palette,
                      showDot: true,
                      chipFontSize: 11.5
                    })
                  }
                }
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Text(this.installedMetaLine())
              .fontSize(12.5)
              .lineHeight(18)
              .fontColor(this.palette.textSecondary)
              .width('100%')

            // Primary Online Query Button
            if (this.supportsOnlineMod) {
              Button() {
                Row({ space: 8 }) {
                  Image($r('app.media.ic_cloud_download'))
                    .width(18)
                    .height(18)
                    .objectFit(ImageFit.Contain)
                    .fillColor(contrastOnColor(this.tunedAccent()))
                  Text(this.queryButtonLabel())
                    .fontSize(14.5)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(contrastOnColor(this.tunedAccent()))
                }
                .alignItems(VerticalAlign.Center)
                .justifyContent(FlexAlign.Center)
              }
              .width('100%')
              .height(46)
              .backgroundColor(this.tunedAccent())
              .borderRadius(14)
              .enabled(!this.busy && !this.loadingMods)
              .opacity(this.busy || this.loadingMods ? 0.55 : 1.0)
              .onClick(() => {
                this.onFetchOnlineMods();
              })
            }

            // Secondary Local Import + Restore Vanilla Buttons
            Row({ space: 10 }) {
              if (this.supportsLocalMod) {
                Button() {
                  Row({ space: 6 }) {
                    Image($r('app.media.ic_folder_open'))
                      .width(17)
                      .height(17)
                      .objectFit(ImageFit.Contain)
                      .fillColor(this.tunedAccent())
                    Text('导入本地补丁包')
                      .fontSize(13.5)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.tunedAccent())
                  }
                  .alignItems(VerticalAlign.Center)
                  .justifyContent(FlexAlign.Center)
                }
                .layoutWeight(1)
                .height(42)
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                .borderRadius(14)
                .enabled(!this.busy)
                .opacity(this.busy ? 0.55 : 1.0)
                .onClick(() => {
                  this.onInstallLocalMod();
                })
              }

              if (this.canRestoreVanilla) {
                Button('还原原版游戏文件')
                  .layoutWeight(1)
                  .height(42)
                  .fontSize(13.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.warning)
                  .backgroundColor(this.palette.warningBg)
                  .borderRadius(14)
                  .enabled(!this.busy)
                  .opacity(this.busy ? 0.55 : 1.0)
                  .onClick(() => {
                    this.onRestoreVanilla();
                  })
              }
            }
            .width('100%')
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .linearGradient({
            direction: GradientDirection.Right,
            colors: [
              [accentCardWashStart(this.resolvedAccent(), this.palette.isDark), 0.0],
              [withAlphaHex(this.resolvedAccent(), 0), 0.58],
              [withAlphaHex(this.resolvedAccent(), 0), 1.0]
            ]
          })
          .border({ width: 1, color: this.palette.cardBorder })

          // Rance 10 MOD UID Management Entry (navigates to secondary page)
          if (this.isRance10 && !this.isCnPatch) {
            Column() {
              ActionRowItem({
                iconRes: $r('app.media.ic_extension'),
                accentHex: this.resolvedAccent(),
                rowTitle: 'MOD UID 管理',
                rowSubtitle: this.rance10UidDisplayLine(),
                subtitleMonospace: this.rance10Uid.hasUid,
                rowValue: this.rance10UidBadgeLabel(),
                valueBadgeTone: this.rance10UidBadgeTone(),
                showChevron: true,
                rowEnabled: !this.busy,
                palette: this.palette,
                onRowClick: () => {
                  this.onOpenRance10Uid();
                }
              })
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })
            .clip(true)
          }

          // Active Transfer Progress Card
          if (this.busy) {
            Column({ space: 10 }) {
              Row() {
                Text(this.busyTitle.length > 0 ? this.busyTitle : '正在处理补丁…')
                  .fontSize(15)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })
                Text(this.busyPercent.toString() + '%')
                  .fontSize(13)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Progress({ value: this.busyPercent, total: 100, type: ProgressType.Linear })
                .width('100%')
                .color(this.tunedAccent())

              if (this.busyMessage.length > 0) {
                Text(this.busyMessage)
                  .fontSize(12.5)
                  .fontColor(this.palette.textSecondary)
                  .width('100%')
              }

              Row() {
                Text(this.busyBytesInfo)
                  .fontSize(12)
                  .fontFamily('monospace')
                  .fontColor(this.palette.textMuted)
                Blank()
                if (this.hasCancelToken) {
                  Button('取消任务')
                    .height(32)
                    .fontSize(12)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette.danger)
                    .backgroundColor(this.palette.dangerBg)
                    .borderRadius(16)
                    .padding({ left: 14, right: 14 })
                    .onClick(() => {
                      this.onCancelTransfer();
                    })
                }
              }
              .width('100%')
              .alignItems(VerticalAlign.Center)
            }
            .width('100%')
            .padding(16)
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1.5, color: this.tunedAccent() })
          }

          // Online Releases List
          if (this.supportsOnlineMod) {
            SectionHeader({
              headerTitle: (this.isCnPatch ? '在线汉化版本' : '在线 MOD / 补丁列表') +
                (this.modReleases.length > 0 ? ' (' + this.modReleases.length.toString() + ')' : ''),
              accentHex: this.resolvedAccent(),
              topSpacing: 4,
              palette: this.palette
            })

            if (this.modReleases.length === 0) {
              Column({ space: 8 }) {
                Text(this.loadingMods ? '正在连接远程仓库获取版本列表…' : '尚未加载在线列表')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                Text('点击上方「' + (this.isCnPatch ? '查询在线汉化列表' : '查询在线 MOD / 汉化列表') + '」获取最新可用版本。')
                  .fontSize(12.5)
                  .fontColor(this.palette.textMuted)
                  .textAlign(TextAlign.Center)
              }
              .width('100%')
              .padding({ left: 20, right: 20, top: 24, bottom: 24 })
              .borderRadius(20)
              .backgroundColor(this.palette.surface)
              .border({ width: 1, color: this.palette.cardBorder })
              .alignItems(HorizontalAlign.Center)
            } else {
              Column() {
                ForEach(this.modReleases, (rel: ModReleaseEntry, idx: number) => {
                  Column() {
                    if (idx > 0) {
                      CardDivider({ palette: this.palette, insetHorizontal: 16 })
                    }
                    Column({ space: 8 }) {
                      Row({ space: 10 }) {
                        Column({ space: 5 }) {
                          Text(rel.version)
                            .fontSize(15.5)
                            .fontWeight(FontWeight.Bold)
                            .fontColor(this.palette.textPrimary)
                            .maxLines(2)
                            .textOverflow({ overflow: TextOverflow.Ellipsis })

                          Row({ space: 6 }) {
                            if (rel.group.length > 0) {
                              StatusChip({
                                label: rel.group,
                                customAccentHex: this.resolvedAccent(),
                                palette: this.palette,
                                chipFontSize: 11
                              })
                            }
                            if (rel.isPatch) {
                              StatusChip({
                                label: '增量补丁',
                                tone: 'warning',
                                palette: this.palette,
                                chipFontSize: 11
                              })
                            }
                            if (this.isReleaseInstalled(rel)) {
                              StatusChip({
                                label: '当前已装',
                                tone: 'success',
                                showDot: true,
                                palette: this.palette,
                                chipFontSize: 11
                              })
                            }
                          }
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start)

                        Button(this.isReleaseInstalled(rel) ? '重装' : '安装')
                          .height(34)
                          .fontSize(13)
                          .fontWeight(FontWeight.Medium)
                          .fontColor(
                            this.isReleaseInstalled(rel)
                              ? this.tunedAccent()
                              : contrastOnColor(this.tunedAccent())
                          )
                          .backgroundColor(
                            this.isReleaseInstalled(rel)
                              ? tonalButtonBg(this.resolvedAccent(), this.palette)
                              : this.tunedAccent()
                          )
                          .borderRadius(17)
                          .padding({ left: 16, right: 16 })
                          .enabled(!this.busy)
                          .opacity(this.busy ? 0.5 : 1.0)
                          .onClick(() => {
                            this.onInstallOnlineMod(rel);
                          })
                      }
                      .width('100%')
                      .alignItems(VerticalAlign.Center)

                      Text(this.releaseMetaLine(rel))
                        .fontSize(12)
                        .fontColor(this.palette.textMuted)
                        .width('100%')

                      if (rel.isPatch && rel.baseVersion.length > 0) {
                        Text('前置要求: ' + rel.baseVersion + '（若未安装将自动按顺序补装）')
                          .fontSize(11.5)
                          .fontColor(this.palette.warning)
                          .width('100%')
                      }

                      if (rel.summary.length > 0) {
                        Text(rel.summary)
                          .fontSize(12.5)
                          .lineHeight(18)
                          .fontColor(this.palette.textSecondary)
                          .maxLines(4)
                          .textOverflow({ overflow: TextOverflow.Ellipsis })
                          .width('100%')
                      }
                    }
                    .width('100%')
                    .padding({ left: 16, right: 16, top: 14, bottom: 14 })
                  }
                  .width('100%')
                }, (rel: ModReleaseEntry, idx: number) => rel.fileId.toString() + '_' + rel.version + '_' + idx.toString())
              }
              .width('100%')
              .borderRadius(20)
              .backgroundColor(this.palette.surface)
              .border({ width: 1, color: this.palette.cardBorder })
              .clip(true)
            }
          }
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
    .backgroundColor(this.palette.background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}
