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
  @StorageProp('alicehub_app_foreground') appForeground: boolean = true;
  @State private pixelMap: image.PixelMap | null = null;
  private activeIconKey: string = '';
  private retainedPixelMap: image.PixelMap | null = null;
  private disposed: boolean = false;
  private reloadTimerId: number = -1;

  aboutToAppear(): void {
    this.disposed = false;
    this.loadIcon();
  }

  aboutToDisappear(): void {
    this.disposed = true;
    this.activeIconKey = '';
    if (this.reloadTimerId !== -1) {
      clearTimeout(this.reloadTimerId);
      this.reloadTimerId = -1;
    }
    this.unbindPixelMap();
  }

  private onIconFileChange(): void {
    this.loadIcon();
  }

  private onIconEpochChange(): void {
    this.unbindPixelMap();
    if (!this.disposed && this.appForeground && this.iconFile.trim().length > 0) {
      if (this.reloadTimerId !== -1) {
        clearTimeout(this.reloadTimerId);
      }
      this.reloadTimerId = setTimeout(() => {
        this.reloadTimerId = -1;
        if (!this.disposed && this.appForeground && this.pixelMap === null && this.iconFile.trim().length > 0) {
          this.loadIcon();
        }
      }, 0);
    }
  }

  private onIconVisibleChange(): void {
    if (!this.disposed && this.pixelMap === null && this.iconFile.trim().length > 0) {
      this.loadIcon();
    }
  }

  private bindPixelMap(pm: image.PixelMap | null): void {
    if (pm === this.retainedPixelMap) {
      this.pixelMap = pm;
      return;
    }
    const catalogSvc: CatalogService = CatalogService.getInstance();
    if (pm !== null) {
      catalogSvc.retainIconPixelMap(pm);
    }
    const prev: image.PixelMap | null = this.retainedPixelMap;
    this.retainedPixelMap = pm;
    this.pixelMap = pm;
    if (prev !== null) {
      catalogSvc.releaseIconPixelMap(prev);
    }
  }

  private adoptRetainedPixelMap(pm: image.PixelMap | null): void {
    const catalogSvc: CatalogService = CatalogService.getInstance();
    if (pm === this.retainedPixelMap) {
      if (pm !== null) {
        catalogSvc.releaseIconPixelMap(pm);
      }
      this.pixelMap = pm;
      return;
    }
    const prev: image.PixelMap | null = this.retainedPixelMap;
    this.retainedPixelMap = pm;
    this.pixelMap = pm;
    if (prev !== null) {
      catalogSvc.releaseIconPixelMap(prev);
    }
  }

  private unbindPixelMap(): void {
    const prev: image.PixelMap | null = this.retainedPixelMap;
    this.retainedPixelMap = null;
    this.pixelMap = null;
    if (prev !== null) {
      CatalogService.getInstance().releaseIconPixelMap(prev);
    }
  }

  private loadIcon(): void {
    const key: string = this.iconFile.trim();
    this.activeIconKey = key;
    if (key.length === 0) {
      this.unbindPixelMap();
      return;
    }
    const catalogSvc: CatalogService = CatalogService.getInstance();
    const cached: image.PixelMap | null | undefined = catalogSvc.getCachedIcon(key);
    if (cached !== undefined) {
      this.bindPixelMap(cached);
      return;
    }
    this.unbindPixelMap();
    const requestEpoch: number = this.iconEpoch;
    catalogSvc.loadAndRetainIconPixelMap(key).then((pm: image.PixelMap | null) => {
      if (!this.disposed && this.activeIconKey === key && this.iconEpoch === requestEpoch) {
        this.adoptRetainedPixelMap(pm);
      } else if (pm !== null) {
        catalogSvc.releaseIconPixelMap(pm);
      }
    }).catch((_e: Error) => {
      if (!this.disposed && this.activeIconKey === key) {
        this.unbindPixelMap();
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
