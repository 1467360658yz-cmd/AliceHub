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
import { SaveFileEntry } from '../model/Types';
import {
  AndroidTopBar,
  CardDivider,
  SectionHeader,
  StatusChip,
  TonalIconBox
} from './AndroidUiKit';

@Component
export struct SaveManagerSheet {
  @State private screenInset: number = 16;
  @Prop gameTitle: string = '';
  @Prop accentHex: string = '#3F51B5';
  @Prop saveDir: string = '';
  @Prop canInstallAllCg: boolean = false;
  @Prop canEditRance10Save: boolean = false;
  @Prop canExportPcSave: boolean = false;
  @Prop webDavConfigured: boolean = false;
  @Prop saves: SaveFileEntry[] = [];
  @Prop busy: boolean = false;
  @Prop busyTitle: string = '';
  @Prop busyMessage: string = '';
  @Prop busyPercent: number = 0;
  @Prop busyBytesInfo: string = '';
  @Prop hasCancelToken: boolean = false;
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onRefreshSaves: () => void = () => {};
  onInstallAllCgSave: () => void = () => {};
  onWebDavSync: () => void = () => {};
  onOpenRance10Editor: () => void = () => {};
  onImportSaves: () => void = () => {};
  onExportSave: (entry: SaveFileEntry) => void = (_entry: SaveFileEntry) => {};
  onExportPcSave: (entry: SaveFileEntry) => void = (_entry: SaveFileEntry) => {};
  onDeleteSave: (entry: SaveFileEntry) => void = (_entry: SaveFileEntry) => {};
  onCancelTransfer: () => void = () => {};

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private totalSavesSizeBytes(): number {
    let total: number = 0;
    for (let i = 0; i < this.saves.length; i++) {
      total += this.saves[i].sizeBytes;
    }
    return total;
  }

  private saveSubtitle(sv: SaveFileEntry): string {
    const ts: string = formatTimestamp(sv.modifiedMs);
    if (ts.length > 0) {
      return formatBytes(sv.sizeBytes) + ' · ' + ts;
    }
    return formatBytes(sv.sizeBytes);
  }

  build() {
    Column() {
      // Flat Android Top App Bar
      AndroidTopBar({
        titleText: '存档管理',
        palette: this.palette,
        screenInset: $screenInset,
        onBack: () => {
          this.onClose();
        }
      }) {
        Button({ type: ButtonType.Circle }) {
          Image($r('app.media.ic_refresh'))
            .width(24)
            .height(24)
            .objectFit(ImageFit.Contain)
            .fillColor(this.palette.textPrimary)
        }
        .width(48)
        .height(48)
        .padding(0)
        .backgroundColor(Color.Transparent)
        .accessibilityText('刷新存档')
        .onClick(() => {
          this.onRefreshSaves();
        })
      }

      Scroll() {
        Column({ space: 12 }) {
          // One-Click All-CG Save & Import Hero Card
          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_save'),
                accentHex: this.resolvedAccent(),
                palette: this.palette,
                boxSize: 44,
                glyphSize: 22,
                boxRadius: 14
              })

              Column({ space: 6 }) {
                Text(this.gameTitle.length > 0 ? this.gameTitle : '游戏存档')
                  .fontSize(17)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette.textPrimary)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })

                Row({ space: 6 }) {
                  StatusChip({
                    label: this.saves.length.toString() + ' 个存档文件',
                    customAccentHex: this.saves.length > 0 ? this.resolvedAccent() : '',
                    tone: 'neutral',
                    showDot: true,
                    palette: this.palette,
                    chipFontSize: 11.5
                  })

                  if (this.saves.length > 0) {
                    StatusChip({
                      label: formatBytes(this.totalSavesSizeBytes()),
                      tone: 'neutral',
                      palette: this.palette,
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

            if (this.saveDir.length > 0) {
              Text(this.saveDir)
                .fontSize(11.5)
                .fontFamily('monospace')
                .fontColor(this.palette.textMuted)
                .maxLines(1)
                .textOverflow({ overflow: TextOverflow.Ellipsis })
                .width('100%')
            }

            // Primary All-CG Save Button
            Button() {
              Row({ space: 8 }) {
                Image($r('app.media.ic_cloud_download'))
                  .width(18)
                  .height(18)
                  .objectFit(ImageFit.Contain)
                  .fillColor(contrastOnColor(this.tunedAccent()))
                Text('在线安装全 CG 存档')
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
            .enabled(!this.busy && this.canInstallAllCg)
            .opacity(this.busy || !this.canInstallAllCg ? 0.5 : 1.0)
            .onClick(() => {
              this.onInstallAllCgSave();
            })

            // Secondary Import Local Save Button
            Button() {
              Row({ space: 8 }) {
                Image($r('app.media.ic_folder_open'))
                  .width(18)
                  .height(18)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.tunedAccent())
                Text('导入本地存档 (支持单文件或压缩包)')
                  .fontSize(14)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.tunedAccent())
              }
              .alignItems(VerticalAlign.Center)
              .justifyContent(FlexAlign.Center)
            }
            .width('100%')
            .height(44)
            .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
            .borderRadius(14)
            .enabled(!this.busy)
            .opacity(this.busy ? 0.5 : 1.0)
            .onClick(() => {
              this.onImportSaves();
            })

            Row({ space: 8 }) {
              Button() {
                Row({ space: 6 }) {
                  Image($r('app.media.ic_cloud_sync'))
                    .width(16)
                    .height(16)
                    .objectFit(ImageFit.Contain)
                    .fillColor(this.tunedAccent())
                  Text(this.webDavConfigured ? 'WebDAV 云同步' : '配置 WebDAV')
                    .fontSize(13)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.tunedAccent())
                }
                .alignItems(VerticalAlign.Center)
                .justifyContent(FlexAlign.Center)
              }
              .layoutWeight(1)
              .height(40)
              .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
              .borderRadius(12)
              .enabled(!this.busy)
              .opacity(this.busy ? 0.5 : 1.0)
              .onClick(() => {
                this.onWebDavSync();
              })

              if (this.canEditRance10Save) {
                Button() {
                  Row({ space: 6 }) {
                    Image($r('app.media.ic_tune'))
                      .width(16)
                      .height(16)
                      .objectFit(ImageFit.Contain)
                      .fillColor(this.tunedAccent())
                    Text('离线修改存档')
                      .fontSize(13)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.tunedAccent())
                  }
                  .alignItems(VerticalAlign.Center)
                  .justifyContent(FlexAlign.Center)
                }
                .layoutWeight(1)
                .height(40)
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                .borderRadius(12)
                .enabled(!this.busy)
                .opacity(this.busy ? 0.5 : 1.0)
                .onClick(() => {
                  this.onOpenRance10Editor();
                })
              }
            }
            .width('100%')

            Text('安装全 CG 存档前会自动备份已有存档到隐藏备份目录，无需担心进度丢失。')
              .fontSize(12)
              .lineHeight(17)
              .fontColor(this.palette.textMuted)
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

          // Active Transfer Progress Card
          if (this.busy) {
            Column({ space: 10 }) {
              Row() {
                Text(this.busyTitle.length > 0 ? this.busyTitle : '正在处理存档…')
                  .fontSize(15)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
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

          // Local Saves List Section
          SectionHeader({
            headerTitle: '本地存档 (' + this.saves.length.toString() + ')',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          if (this.saves.length === 0) {
            Column({ space: 8 }) {
              Text('暂无本地存档文件')
                .fontSize(14.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
              Text('开始游玩并保存进度，或通过上方按钮导入/获取全 CG 存档。')
                .fontSize(12.5)
                .fontColor(this.palette.textMuted)
                .textAlign(TextAlign.Center)
            }
            .width('100%')
            .padding({ left: 20, right: 20, top: 26, bottom: 26 })
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })
            .alignItems(HorizontalAlign.Center)
          } else {
            Column() {
              ForEach(this.saves, (sv: SaveFileEntry, idx: number) => {
                Column() {
                  if (idx > 0) {
                    CardDivider({ palette: this.palette, insetHorizontal: 16 })
                  }
                  Row({ space: 10 }) {
                    TonalIconBox({
                      iconRes: $r('app.media.ic_save'),
                      accentHex: this.resolvedAccent(),
                      palette: this.palette,
                      boxSize: 36,
                      glyphSize: 18,
                      boxRadius: 10
                    })

                    Column({ space: 3 }) {
                      Text(sv.relativePath)
                        .fontSize(14.5)
                        .fontWeight(FontWeight.Medium)
                        .fontColor(this.palette.textPrimary)
                        .maxLines(1)
                        .textOverflow({ overflow: TextOverflow.Ellipsis })
                      Text(this.saveSubtitle(sv))
                        .fontSize(12)
                        .fontColor(this.palette.textMuted)
                        .maxLines(1)
                        .textOverflow({ overflow: TextOverflow.Ellipsis })
                    }
                    .layoutWeight(1)
                    .alignItems(HorizontalAlign.Start)

                    Button() {
                      Row({ space: 4 }) {
                        Image($r('app.media.ic_export'))
                          .width(15)
                          .height(15)
                          .objectFit(ImageFit.Contain)
                          .fillColor(this.tunedAccent())
                        Text('导出')
                          .fontSize(12.5)
                          .fontWeight(FontWeight.Medium)
                          .fontColor(this.tunedAccent())
                      }
                      .alignItems(VerticalAlign.Center)
                    }
                    .height(34)
                    .padding({ left: 12, right: 12 })
                    .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                    .borderRadius(17)
                    .onClick(() => {
                      this.onExportSave(sv);
                    })

                    if (this.canExportPcSave && sv.name.toLowerCase().endsWith('.asd')) {
                      Button('PC')
                        .height(34)
                        .fontSize(11.5)
                        .fontWeight(FontWeight.Bold)
                        .fontColor(this.tunedAccent())
                        .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                        .borderRadius(17)
                        .padding({ left: 10, right: 10 })
                        .onClick(() => {
                          this.onExportPcSave(sv);
                        })
                    }

                    Stack({ alignContent: Alignment.Center }) {
                      Image($r('app.media.ic_action_delete'))
                        .width(18)
                        .height(18)
                        .objectFit(ImageFit.Contain)
                        .fillColor(this.palette.danger)
                    }
                    .width(34)
                    .height(34)
                    .borderRadius(17)
                    .backgroundColor(this.palette.dangerBg)
                    .onClick(() => {
                      this.onDeleteSave(sv);
                    })
                  }
                  .width('100%')
                  .constraintSize({ minHeight: 62 })
                  .padding({ left: 14, right: 14, top: 10, bottom: 10 })
                  .alignItems(VerticalAlign.Center)
                }
                .width('100%')
              }, (sv: SaveFileEntry, idx: number) => sv.fullPath + '_' + sv.modifiedMs.toString() + '_' + idx.toString())
            }
            .width('100%')
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })
            .clip(true)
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
