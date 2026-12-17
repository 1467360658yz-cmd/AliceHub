import {
  accentOnSurface,
  contrastOnColor,
  getThemePalette,
  ThemePalette
} from '../model/Theme';
import { ONLINE_INSTALL_DISCLAIMER } from '../model/Types';
import { TonalIconBox } from './AndroidUiKit';

@CustomDialog
export struct DisclaimerDialog {
  controller?: CustomDialogController;
  colorMode: number = 0;
  accentHex: string = '';
  onAgree: () => void = () => {};
  onCancel: () => void = () => {};

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette().accent;
  }

  private buttonAccent(): string {
    if (this.accentHex.length > 0) {
      return accentOnSurface(this.accentHex, this.palette());
    }
    return this.palette().accent;
  }

  private buttonOnAccent(): string {
    if (this.accentHex.length > 0) {
      return contrastOnColor(this.buttonAccent());
    }
    return this.palette().onAccent;
  }

  build() {
    Column({ space: 14 }) {
      Row({ space: 12 }) {
        TonalIconBox({
          iconRes: $r('app.media.ic_cloud_download'),
          accentHex: this.resolvedAccent(),
          palette: this.palette()
        })

        Column({ space: 2 }) {
          Text('免责声明与使用条款')
            .fontSize(19)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.palette().textPrimary)

          Text('开启在线安装前请完整阅读以下条款')
            .fontSize(12.5)
            .fontColor(this.palette().textSecondary)
        }
        .alignItems(HorizontalAlign.Start)
        .layoutWeight(1)
      }
      .width('100%')
      .alignItems(VerticalAlign.Center)

      Scroll() {
        Text(ONLINE_INSTALL_DISCLAIMER)
          .fontSize(13)
          .lineHeight(20)
          .fontColor(this.palette().textSecondary)
          .width('100%')
      }
      .height(340)
      .width('100%')
      .padding(14)
      .borderRadius(14)
      .backgroundColor(this.palette().surfaceVariant)
      .border({ width: 1, color: this.palette().divider })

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
            if (this.controller !== undefined) {
              this.controller.close();
            }
            this.onCancel();
          })

        Button('已阅读并同意')
          .layoutWeight(1)
          .height(42)
          .fontSize(14.5)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.buttonOnAccent())
          .backgroundColor(this.buttonAccent())
          .borderRadius(14)
          .onClick(() => {
            if (this.controller !== undefined) {
              this.controller.close();
            }
            this.onAgree();
          })
      }
      .width('100%')
    }
    .padding(20)
    .width('92%')
    .constraintSize({ maxWidth: 480 })
    .borderRadius(24)
    .backgroundColor(this.palette().surfaceDialog)
    .border({ width: 1, color: this.palette().cardBorder })
  }
}
