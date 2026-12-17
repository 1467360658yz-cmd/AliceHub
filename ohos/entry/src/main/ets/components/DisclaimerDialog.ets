import { getThemePalette, ThemePalette } from '../model/Theme';
import { ONLINE_INSTALL_DISCLAIMER } from '../model/Types';

@CustomDialog
export struct DisclaimerDialog {
  controller?: CustomDialogController;
  colorMode: number = 0;
  onAgree: () => void = () => {};
  onCancel: () => void = () => {};

  private palette(): ThemePalette {
    return getThemePalette(this.colorMode);
  }

  build() {
    Column({ space: 14 }) {
      Text('在线安装功能使用声明')
        .fontSize(19)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.palette().textPrimary)
        .width('100%')

      Scroll() {
        Text(ONLINE_INSTALL_DISCLAIMER)
          .fontSize(13)
          .lineHeight(20)
          .fontColor(this.palette().textSecondary)
          .width('100%')
      }
      .height(340)
      .width('100%')
      .padding(12)
      .borderRadius(12)
      .backgroundColor(this.palette().surfaceVariant)

      Row({ space: 12 }) {
        Button('取消')
          .layoutWeight(1)
          .height(42)
          .fontSize(15)
          .fontColor(this.palette().textPrimary)
          .backgroundColor(this.palette().surfaceVariant)
          .borderRadius(21)
          .onClick(() => {
            if (this.controller !== undefined) {
              this.controller.close();
            }
            this.onCancel();
          })

        Button('已阅读并同意')
          .layoutWeight(1)
          .height(42)
          .fontSize(15)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.palette().onAccent)
          .backgroundColor(this.palette().accent)
          .borderRadius(21)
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
    .borderRadius(20)
    .backgroundColor(this.palette().surface)
  }
}
