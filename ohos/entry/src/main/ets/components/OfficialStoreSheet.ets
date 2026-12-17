import { promptAction } from '@kit.ArkUI';
import { getThemePalette, ThemePalette } from '../model/Theme';
import { OfficialStoreLink } from '../model/Types';
import { OfficialStoreService } from '../services/OfficialStoreService';

@CustomDialog
export struct OfficialStoreDialog {
  controller?: CustomDialogController;
  colorMode: number = 0;
  gameTitle: string = '';
  links: OfficialStoreLink[] = [];

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  private openLink(url: string): void {
    OfficialStoreService.getInstance().openExternalUrl(url).catch((err: Error) => {
      promptAction.showToast({ message: '打开链接失败: ' + err.message });
    });
  }

  build() {
    Column({ space: 12 }) {
      Text('支持正版 · 官方渠道')
        .fontSize(18)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.palette().textPrimary)
        .width('100%')

      if (this.gameTitle.length > 0) {
        Text(this.gameTitle)
          .fontSize(13)
          .fontColor(this.palette().textSecondary)
          .width('100%')
      }

      Scroll() {
        Column({ space: 8 }) {
          ForEach(this.links, (link: OfficialStoreLink, idx: number) => {
            Row() {
              Column({ space: 2 }) {
                Text(OfficialStoreService.getInstance().formatStoreLabel(link))
                  .fontSize(14)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette().textPrimary)
                Text(OfficialStoreService.getInstance().extractHost(link.url))
                  .fontSize(12)
                  .fontColor(this.palette().textMuted)
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)

              Text('前往 →')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette().accent)
            }
            .width('100%')
            .padding({ left: 14, right: 14, top: 12, bottom: 12 })
            .borderRadius(12)
            .backgroundColor(this.palette().surfaceVariant)
            .onClick(() => {
              this.openLink(link.url);
            })
          }, (link: OfficialStoreLink, idx: number) => link.store + '_' + link.lang + '_' + idx.toString())
        }
        .width('100%')
      }
      .constraintSize({ maxHeight: 340 })
      .width('100%')

      Button('关闭')
        .width('100%')
        .height(42)
        .fontSize(15)
        .fontColor(this.palette().textPrimary)
        .backgroundColor(this.palette().surfaceVariant)
        .borderRadius(21)
        .onClick(() => {
          if (this.controller !== undefined) {
            this.controller.close();
          }
        })
    }
    .padding(20)
    .width('92%')
    .constraintSize({ maxWidth: 460 })
    .borderRadius(20)
    .backgroundColor(this.palette().surface)
  }
}
