import { promptAction } from '@kit.ArkUI';
import { getThemePalette, ThemePalette } from '../model/Theme';
import { OfficialStoreLink } from '../model/Types';
import { OfficialStoreService } from '../services/OfficialStoreService';
import { CardDivider, TonalIconBox } from './AndroidUiKit';

@CustomDialog
export struct OfficialStoreDialog {
  controller?: CustomDialogController;
  colorMode: number = 0;
  gameTitle: string = '';
  accentHex: string = '';
  links: OfficialStoreLink[] = [];

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette().accent;
  }

  private openLink(url: string): void {
    if (this.controller !== undefined) {
      this.controller.close();
    }
    OfficialStoreService.getInstance().openExternalUrl(url).catch((err: Error) => {
      promptAction.showToast({ message: '打开链接失败: ' + err.message });
    });
  }

  build() {
    Column({ space: 12 }) {
      Row({ space: 12 }) {
        TonalIconBox({
          iconRes: $r('app.media.ic_hub_official_store'),
          accentHex: this.resolvedAccent(),
          palette: this.palette()
        })

        Column({ space: 2 }) {
          Text('支持正版')
            .fontSize(19)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.palette().textPrimary)

          Text(
            this.gameTitle.length > 0
              ? this.gameTitle + ' · 选择正版商店前往购买或访问官方页面'
              : '选择正版商店前往购买或访问官方页面'
          )
            .fontSize(12.5)
            .fontColor(this.palette().textSecondary)
            .maxLines(2)
            .textOverflow({ overflow: TextOverflow.Ellipsis })
        }
        .alignItems(HorizontalAlign.Start)
        .layoutWeight(1)
      }
      .width('100%')
      .alignItems(VerticalAlign.Center)

      Scroll() {
        Column() {
          ForEach(this.links, (link: OfficialStoreLink, idx: number) => {
            Column() {
              if (idx > 0) {
                CardDivider({ palette: this.palette(), insetHorizontal: 16 })
              }
              Row({ space: 12 }) {
                Column({ space: 2 }) {
                  Text(OfficialStoreService.getInstance().formatStoreLabel(link))
                    .fontSize(15)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette().textPrimary)
                    .maxLines(2)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })

                  Text(OfficialStoreService.getInstance().extractHost(link.url))
                    .fontSize(12.5)
                    .fontColor(this.palette().textSecondary)
                    .maxLines(1)
                    .textOverflow({ overflow: TextOverflow.Ellipsis })
                }
                .alignItems(HorizontalAlign.Start)
                .layoutWeight(1)

                Image($r('app.media.ic_open_in_new'))
                  .width(18)
                  .height(18)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette().textMuted)
                  .flexShrink(0)
              }
              .width('100%')
              .constraintSize({ minHeight: 56 })
              .padding({ left: 16, right: 16, top: 12, bottom: 12 })
              .alignItems(VerticalAlign.Center)
              .onClick(() => {
                this.openLink(link.url);
              })
            }
            .width('100%')
          }, (link: OfficialStoreLink, idx: number) => link.store + '_' + link.lang + '_' + idx.toString())
        }
        .width('100%')
      }
      .constraintSize({ maxHeight: 340 })
      .width('100%')
      .borderRadius(16)
      .backgroundColor(this.palette().surface)
      .border({ width: 1, color: this.palette().cardBorder })

      Button('关闭')
        .width('100%')
        .height(42)
        .fontSize(14.5)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.palette().textPrimary)
        .backgroundColor(this.palette().btnTonal)
        .borderRadius(14)
        .onClick(() => {
          if (this.controller !== undefined) {
            this.controller.close();
          }
        })
    }
    .padding(20)
    .width('92%')
    .constraintSize({ maxWidth: 460 })
    .borderRadius(24)
    .backgroundColor(this.palette().surfaceDialog)
    .border({ width: 1, color: this.palette().cardBorder })
  }
}
