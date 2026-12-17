import { image } from '@kit.ImageKit';
import { computeOnColor, computeReadableAccent } from '../model/Theme';
import { CatalogService } from '../services/CatalogService';

@Component
export struct GameIconView {
  @Prop @Watch('onIconFileChange') iconFile: string = '';
  @Prop title: string = '';
  @Prop accentColor: string = '#3F51B5';
  @Prop frameBorderColor: string = '#3F51B5';
  @Prop iconSize: number = 56;
  @Prop cornerRadius: number = 14;
  @Prop isDark: boolean = false;
  @State private pixelMap: image.PixelMap | null = null;
  private activeIconKey: string = '';

  aboutToAppear(): void {
    this.loadIcon();
  }

  private onIconFileChange(): void {
    this.loadIcon();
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

  build() {
    Stack({ alignContent: Alignment.Center }) {
      if (this.pixelMap !== null) {
        Image(this.pixelMap)
          .width(this.iconSize)
          .height(this.iconSize)
          .objectFit(ImageFit.Cover)
          .borderRadius(this.cornerRadius)
      } else {
        Column() {
          Text(this.getInitialChar())
            .fontSize(Math.max(16, Math.round(this.iconSize * 0.42)))
            .fontWeight(FontWeight.Bold)
            .fontColor(computeOnColor(this.getFallbackBg()))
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
    .border({
      width: 1,
      color: this.isDark ? '#343A4A' : '#DDE2EE'
    })
    .clip(true)
  }
}
