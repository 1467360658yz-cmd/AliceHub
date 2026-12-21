import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubDisplay';
const FONT_SCALE_MIN: number = 75;
const FONT_SCALE_MAX: number = 160;

export interface DisplaySettingsSnapshot {
  upscalerMode: string;
  upscalerStrength: number;
  upscalerVibrance: number;
  upscalerGamma: number;
  fontScale: number;
}

class UpscalerOption {
  key: string;
  label: string;
  desc: string;

  constructor(key: string, label: string, desc: string) {
    this.key = key;
    this.label = label;
    this.desc = desc;
  }
}

const UPSCALER_OPTIONS: UpscalerOption[] = [
  new UpscalerOption('default', '默认', '引擎默认双线性缩放，无额外开销'),
  new UpscalerOption('anime4k', 'Anime4K', '二次元线条重建与清晰度增强'),
  new UpscalerOption('fsr', 'AMD FSR 1.0', '边缘自适应空间超分与 RCAS 锐化'),
  new UpscalerOption('cas', 'FidelityFX CAS', '轻量级对比度自适应文字与细节锐化'),
  new UpscalerOption('lanczos', 'Lanczos', '4×4 Sinc 高精度平滑重采样'),
  new UpscalerOption('catmull_rom', 'Catmull-Rom', '4×4 双三次柔润插值'),
  new UpscalerOption('xbrz', 'xBR 矢量化', '斜线边缘矢量化平滑'),
  new UpscalerOption('sharp_bilinear', '锐利像素', '亚像素级锐利双线性缩放'),
  new UpscalerOption('nearest', '最近邻', '纯像素点对点放大')
];

const FONT_PRESETS: number[] = [75, 100, 115, 130, 145, 160];

@Component
export struct DisplaySettingsPanel {
  @Prop initialMode: string = 'default';
  @Prop initialStrength: number = 80;
  @Prop initialVibrance: number = 0;
  @Prop initialGamma: number = 100;
  @Prop initialFontScale: number = 100;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop accentColor: string = '#E14B86';
  onDisplayChanged: (state: DisplaySettingsSnapshot) => void = (_state: DisplaySettingsSnapshot) => {};

  @State mode: string = 'default';
  @State strength: number = 80;
  @State vibrance: number = 0;
  @State gamma: number = 100;
  @State fontScale: number = 100;

  aboutToAppear(): void {
    this.mode = this.initialMode.length > 0 ? this.initialMode : 'default';
    this.strength = this.clamp(this.initialStrength, 0, 200);
    this.vibrance = this.clamp(this.initialVibrance, -50, 50);
    this.gamma = this.clamp(this.initialGamma, 70, 130);
    this.fontScale = this.clamp(this.initialFontScale, FONT_SCALE_MIN, FONT_SCALE_MAX);
    try {
      const liveFont: number = alicehub.getFontScale();
      if (liveFont >= FONT_SCALE_MIN && liveFont <= FONT_SCALE_MAX) {
        this.fontScale = liveFont;
      }
    } catch (_err) {
      // Fallback to initialFontScale
    }
  }

  private readableAccent(): string {
    return accentOnSurface(this.accentColor, this.palette);
  }

  private accentInk(): string {
    return contrastOnColor(this.accentColor);
  }

  private clamp(val: number, min: number, max: number): number {
    if (Number.isNaN(val)) {
      return min;
    }
    return Math.max(min, Math.min(max, Math.round(val)));
  }

  private emitSnapshot(): void {
    const snap: DisplaySettingsSnapshot = {
      upscalerMode: this.mode,
      upscalerStrength: this.strength,
      upscalerVibrance: this.vibrance,
      upscalerGamma: this.gamma,
      fontScale: this.fontScale
    };
    this.onDisplayChanged(snap);
  }

  private applyUpscaler(notifyToast: boolean): void {
    try {
      const ok: boolean = alicehub.setUpscaler(this.mode, this.strength, this.vibrance, this.gamma);
      if (notifyToast && !ok) {
        promptAction.showToast({ message: '当前画面模式暂不支持热切换', duration: 1800 });
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setUpscaler failed: %{public}s', msg);
    }
    this.emitSnapshot();
  }

  private applyFontScale(pct: number): void {
    this.fontScale = this.clamp(pct, FONT_SCALE_MIN, FONT_SCALE_MAX);
    try {
      alicehub.setFontScale(this.fontScale);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setFontScale failed: %{public}s', msg);
    }
    this.emitSnapshot();
  }

  private resetFontScale(): void {
    this.applyFontScale(100);
    try {
      promptAction.showToast({ message: '字体大小已恢复 100%', duration: 1400 });
    } catch (_e) {
      // Ignore
    }
  }

  private resetDefaults(): void {
    this.mode = 'default';
    this.strength = 80;
    this.vibrance = 0;
    this.gamma = 100;
    this.fontScale = 100;
    this.applyUpscaler(false);
    this.applyFontScale(100);
    try {
      promptAction.showToast({ message: '已恢复默认画面与字体设置', duration: 1600 });
    } catch (_e) {
      // Ignore
    }
  }

  private currentModeDesc(): string {
    for (let i = 0; i < UPSCALER_OPTIONS.length; i++) {
      if (UPSCALER_OPTIONS[i].key === this.mode) {
        return UPSCALER_OPTIONS[i].desc;
      }
    }
    return '';
  }

  build() {
    Scroll() {
      Column({ space: 12 }) {
        // Upscaler mode header + reset all
        Row({ space: 8 }) {
          Image($r('app.media.ic_upscale'))
            .width(16)
            .height(16)
            .objectFit(ImageFit.Contain)
            .fillColor(this.readableAccent())

          Text('画面超分热切换')
            .fontSize(13.5)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.palette.textPrimary)
            .layoutWeight(1)

          Button('重置全部')
            .type(ButtonType.Capsule)
            .height(26)
            .fontSize(11)
            .fontColor(this.readableAccent())
            .backgroundColor(withAlphaHex(this.readableAccent(), 0x26))
            .padding({ left: 10, right: 10 })
            .onClick(() => {
              this.resetDefaults();
            })
        }
        .width('100%')
        .alignItems(VerticalAlign.Center)

        // Upscaler mode grid (default + 8 algorithms)
        Column() {
          Column({ space: 8 }) {
            Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
              ForEach(
                UPSCALER_OPTIONS,
                (opt: UpscalerOption) => {
                  Button(opt.label)
                    .type(ButtonType.Capsule)
                    .height(30)
                    .fontSize(11.5)
                    .fontWeight(this.mode === opt.key ? FontWeight.Bold : FontWeight.Normal)
                    .fontColor(this.mode === opt.key ? this.accentInk() : this.palette.textSecondary)
                    .backgroundColor(this.mode === opt.key ? this.accentColor : this.palette.surfaceVariant)
                    .padding({ left: 12, right: 12 })
                    .margin({ right: 6, bottom: 6 })
                    .onClick(() => {
                      this.mode = opt.key;
                      this.applyUpscaler(true);
                    })
                },
                (opt: UpscalerOption) => opt.key
              )
            }
            .width('100%')

            if (this.currentModeDesc().length > 0) {
              Text(this.currentModeDesc())
                .fontSize(11.5)
                .fontColor(this.palette.textSecondary)
                .width('100%')
            }
          }
          .width('100%')
          .padding(12)
          .linearGradient({
            direction: GradientDirection.Right,
            colors: [[accentCardWashStart(this.accentColor, this.palette.isDark), 0.0], ['#00000000', 0.6], ['#00000000', 1.0]]
          })
        }
        .width('100%')
        .backgroundColor(this.palette.surface)
        .borderRadius(16)
        .border({ width: 1, color: this.palette.cardBorder })
        .clip(true)

        // Upscaler fine-tuning sliders (Strength / Vibrance / Gamma)
        Column({ space: 10 }) {
          Column({ space: 4 }) {
            Row() {
              Text('超分 / 锐化强度')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .layoutWeight(1)
              Text(`${this.strength}%`)
                .fontSize(12)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
            }
            .width('100%')

            Slider({ value: this.strength, min: 0, max: 200, step: 5, style: SliderStyle.OutSet })
              .blockColor(this.readableAccent())
              .trackColor(withAlphaHex(this.readableAccent(), 0x36))
              .selectedColor(this.readableAccent())
              .width('100%')
              .onChange((val: number, _m: SliderChangeMode) => {
                this.strength = this.clamp(Math.round(val / 5) * 5, 0, 200);
                this.applyUpscaler(false);
              })
          }
          .width('100%')

          Column({ space: 4 }) {
            Row() {
              Text('色彩鲜艳度 (Vibrance)')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .layoutWeight(1)
              Text(this.vibrance > 0 ? `+${this.vibrance}` : `${this.vibrance}`)
                .fontSize(12)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
            }
            .width('100%')

            Slider({ value: this.vibrance, min: -50, max: 50, step: 5, style: SliderStyle.OutSet })
              .blockColor(this.readableAccent())
              .trackColor(withAlphaHex(this.readableAccent(), 0x36))
              .selectedColor(this.readableAccent())
              .width('100%')
              .onChange((val: number, _m: SliderChangeMode) => {
                this.vibrance = this.clamp(Math.round(val / 5) * 5, -50, 50);
                this.applyUpscaler(false);
              })
          }
          .width('100%')

          Column({ space: 4 }) {
            Row() {
              Text('伽马亮度 (Gamma)')
                .fontSize(12.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textPrimary)
                .layoutWeight(1)
              Text((this.gamma / 100.0).toFixed(2))
                .fontSize(12)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
            }
            .width('100%')

            Slider({ value: this.gamma, min: 70, max: 130, step: 5, style: SliderStyle.OutSet })
              .blockColor(this.readableAccent())
              .trackColor(withAlphaHex(this.readableAccent(), 0x36))
              .selectedColor(this.readableAccent())
              .width('100%')
              .onChange((val: number, _m: SliderChangeMode) => {
                this.gamma = this.clamp(Math.round(val / 5) * 5, 70, 130);
                this.applyUpscaler(false);
              })
          }
          .width('100%')
        }
        .width('100%')
        .padding(14)
        .backgroundColor(this.palette.surface)
        .borderRadius(16)
        .border({ width: 1, color: this.palette.cardBorder })

        // Font scale card (75%~160%) with Reset button
        Column() {
          Column({ space: 8 }) {
            Row({ space: 8 }) {
              Image($r('app.media.ic_font'))
                .width(16)
                .height(16)
                .objectFit(ImageFit.Contain)
                .fillColor(this.readableAccent())

              Text('游戏字体缩放')
                .fontSize(13.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette.textPrimary)
                .layoutWeight(1)

              Text(`${this.fontScale}%`)
                .fontSize(12.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())

              Button('重置')
                .type(ButtonType.Capsule)
                .height(24)
                .fontSize(11)
                .fontColor(this.palette.textSecondary)
                .backgroundColor(this.palette.surfaceVariant)
                .padding({ left: 10, right: 10 })
                .onClick(() => {
                  this.resetFontScale();
                })
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Text('范围 75%~160%，默认 100%（实时作用于当前游戏文本渲染）')
              .fontSize(11)
              .fontColor(this.palette.textMuted)
              .width('100%')

            Slider({
              value: this.fontScale,
              min: FONT_SCALE_MIN,
              max: FONT_SCALE_MAX,
              step: 5,
              style: SliderStyle.OutSet
            })
              .blockColor(this.readableAccent())
              .trackColor(withAlphaHex(this.readableAccent(), 0x36))
              .selectedColor(this.readableAccent())
              .width('100%')
              .onChange((val: number, _m: SliderChangeMode) => {
                this.applyFontScale(Math.round(val / 5) * 5);
              })

            Row({ space: 5 }) {
              ForEach(
                FONT_PRESETS,
                (pct: number) => {
                  Button(`${pct}%`)
                    .type(ButtonType.Capsule)
                    .layoutWeight(1)
                    .height(26)
                    .fontSize(10.5)
                    .fontWeight(this.fontScale === pct ? FontWeight.Bold : FontWeight.Normal)
                    .fontColor(this.fontScale === pct ? this.accentInk() : this.palette.textSecondary)
                    .backgroundColor(this.fontScale === pct ? this.accentColor : this.palette.surfaceVariant)
                    .padding({ left: 2, right: 2 })
                    .onClick(() => {
                      this.applyFontScale(pct);
                    })
                },
                (pct: number) => pct.toString()
              )
            }
            .width('100%')
          }
          .width('100%')
          .padding(14)
          .linearGradient({
            direction: GradientDirection.Right,
            colors: [[accentCardWashStart(this.accentColor, this.palette.isDark), 0.0], ['#00000000', 0.6], ['#00000000', 1.0]]
          })
        }
        .width('100%')
        .backgroundColor(this.palette.surface)
        .borderRadius(16)
        .border({ width: 1, color: this.palette.cardBorder })
        .clip(true)
      }
      .width('100%')
      .padding({ bottom: 14 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }
}
