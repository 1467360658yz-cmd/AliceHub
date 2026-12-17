import { image } from '@kit.ImageKit';
import {
  computeReadableAccent,
  computeSoftTintBg,
  contrastOnColor,
  sanitizeHexColor,
  withAlphaHex
} from '../model/Theme';
import { CatalogService } from '../services/CatalogService';

@Component
export struct GameIconView {
  @Prop @Watch('onIconFileChange') iconFile: string = '';
  @Prop title: string = '';
  @Prop accentColor: string = '#3F51B5';
  @Prop frameBorderColor: string = '';
  @Prop frameColor: string = '';
  @Prop iconSize: number = 56;
  @Prop cornerRadius: number = 14;
  @Prop innerPadding: number = 0;
  @Prop isDark: boolean = false;
  @StorageProp('alicehub_icon_epoch') @Watch('onIconEpochChange') iconEpoch: number = 0;
  @StorageProp('alicehub_icon_visible_rev') @Watch('onIconVisibleChange') iconVisibleRev: number = 0;
  @State private pixelMap: image.PixelMap | null = null;
  private activeIconKey: string = '';

  aboutToAppear(): void {
    this.loadIcon();
  }

  private onIconFileChange(): void {
    this.loadIcon();
  }

  private onIconEpochChange(): void {
    this.pixelMap = null;
  }

  private onIconVisibleChange(): void {
    if (this.pixelMap === null && this.iconFile.trim().length > 0) {
      this.loadIcon();
    }
  }

  private loadIcon(): void {
    const key: string = this.iconFile.trim();
    this.activeIconKey = key;
    if (key.length === 0) {
      this.pixelMap = null;
      return;
    }
    const cached: image.PixelMap | null | undefined = CatalogService.getInstance().getCachedIcon(key);
    if (cached !== undefined) {
      this.pixelMap = cached;
      return;
    }
    this.pixelMap = null;
    CatalogService.getInstance().loadIconPixelMap(key).then((pm: image.PixelMap | null) => {
      if (this.activeIconKey === key) {
        this.pixelMap = pm;
      }
    }).catch((_e: Error) => {
      if (this.activeIconKey === key) {
        this.pixelMap = null;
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

  private innerImageSize(): number {
    const pad: number = Math.max(0, this.innerPadding);
    return Math.max(16, this.iconSize - pad * 2);
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      if (this.pixelMap !== null) {
        Image(this.pixelMap)
          .width(this.innerImageSize())
          .height(this.innerImageSize())
          .objectFit(ImageFit.Cover)
          .borderRadius(Math.max(0, this.cornerRadius - this.innerPadding))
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
