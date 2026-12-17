import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubDisplay';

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
  new UpscalerOption('default', '原画', '关闭超分，原始双线性渲染'),
  new UpscalerOption('anime4k', 'Anime4K', '二次元线条增强与细节恢复'),
  new UpscalerOption('fsr', 'AMD FSR', '边缘自适应锐化与高倍放大'),
  new UpscalerOption('cas', 'CAS 锐化', '对比度自适应清晰锐化'),
  new UpscalerOption('lanczos', 'Lanczos', '高质量平滑插值'),
  new UpscalerOption('catmull_rom', 'Catmull-Rom', '柔和双三次插值'),
  new UpscalerOption('xbrz', 'xBRZ', '复古像素矢量边缘平滑'),
  new UpscalerOption('sharp_bilinear', '锐利双线性', '像素保真抗模糊'),
  new UpscalerOption('nearest', '最近邻', '纯像素点对点放大')
];

const FONT_PRESETS: number[] = [85, 100, 115, 130, 150];

@Component
export struct DisplaySettingsPanel {
  @Prop initialMode: string = 'default';
  @Prop initialStrength: number = 80;
  @Prop initialVibrance: number = 0;
  @Prop initialGamma: number = 100;
  @Prop initialFontScale: number = 100;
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
    this.fontScale = this.clamp(this.initialFontScale, 75, 160);
    try {
      const liveFont: number = alicehub.getFontScale();
      if (liveFont >= 75 && liveFont <= 160) {
        this.fontScale = liveFont;
      }
    } catch (_err) {
      // Fallback to initialFontScale
    }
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
    this.fontScale = this.clamp(pct, 75, 160);
    try {
      alicehub.setFontScale(this.fontScale);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setFontScale failed: %{public}s', msg);
    }
    this.emitSnapshot();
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
        // Header + reset
        Row() {
          Text('画面超分热切换')
            .fontSize(13)
            .fontWeight(FontWeight.Medium)
            .fontColor('#F2F4F8')
            .layoutWeight(1)

          Button('重置全部')
            .type(ButtonType.Capsule)
            .height(24)
            .fontSize(11)
            .fontColor('#D6DCF0')
            .backgroundColor('#252B3B')
            .padding({ left: 10, right: 10 })
            .onClick(() => {
              this.resetDefaults();
            })
        }
        .width('100%')

        // Upscaler mode grid
        Column({ space: 8 }) {
          Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
            ForEach(
              UPSCALER_OPTIONS,
              (opt: UpscalerOption) => {
                Button(opt.label)
                  .type(ButtonType.Capsule)
                  .height(30)
                  .fontSize(12)
                  .fontColor(this.mode === opt.key ? '#FFFFFF' : '#C2CADC')
                  .backgroundColor(this.mode === opt.key ? this.accentColor : '#252A38')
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
              .fontSize(11)
              .fontColor('#9AA4B8')
              .width('100%')
          }
        }
        .width('100%')
        .padding(12)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })

        // Upscaler fine-tuning sliders
        Column({ space: 10 }) {
          Column({ space: 4 }) {
            Row() {
              Text('超分 / 锐化强度')
                .fontSize(12)
                .fontColor('#D6DCF0')
                .layoutWeight(1)
              Text(`${this.strength}%`)
                .fontSize(12)
                .fontColor('#9AA4B8')
            }
            .width('100%')

            Slider({ value: this.strength, min: 0, max: 200, step: 5, style: SliderStyle.OutSet })
              .blockColor('#FFFFFF')
              .trackColor('#32394D')
              .selectedColor(this.accentColor)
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
                .fontSize(12)
                .fontColor('#D6DCF0')
                .layoutWeight(1)
              Text(this.vibrance > 0 ? `+${this.vibrance}` : `${this.vibrance}`)
                .fontSize(12)
                .fontColor('#9AA4B8')
            }
            .width('100%')

            Slider({ value: this.vibrance, min: -50, max: 50, step: 5, style: SliderStyle.OutSet })
              .blockColor('#FFFFFF')
              .trackColor('#32394D')
              .selectedColor(this.accentColor)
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
                .fontSize(12)
                .fontColor('#D6DCF0')
                .layoutWeight(1)
              Text((this.gamma / 100.0).toFixed(2))
                .fontSize(12)
                .fontColor('#9AA4B8')
            }
            .width('100%')

            Slider({ value: this.gamma, min: 70, max: 130, step: 5, style: SliderStyle.OutSet })
              .blockColor('#FFFFFF')
              .trackColor('#32394D')
              .selectedColor(this.accentColor)
              .width('100%')
              .onChange((val: number, _m: SliderChangeMode) => {
                this.gamma = this.clamp(Math.round(val / 5) * 5, 70, 130);
                this.applyUpscaler(false);
              })
          }
          .width('100%')
        }
        .width('100%')
        .padding(12)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })

        // Font scale section
        Column({ space: 8 }) {
          Row() {
            Text('游戏字体大小缩放')
              .fontSize(13)
              .fontWeight(FontWeight.Medium)
              .fontColor('#F2F4F8')
              .layoutWeight(1)
            Text(`${this.fontScale}%`)
              .fontSize(13)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.accentColor)
          }
          .width('100%')

          Slider({ value: this.fontScale, min: 75, max: 160, step: 5, style: SliderStyle.OutSet })
            .blockColor('#FFFFFF')
            .trackColor('#32394D')
            .selectedColor(this.accentColor)
            .width('100%')
            .onChange((val: number, _m: SliderChangeMode) => {
              this.applyFontScale(Math.round(val / 5) * 5);
            })

          Row({ space: 6 }) {
            ForEach(
              FONT_PRESETS,
              (pct: number) => {
                Button(`${pct}%`)
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(26)
                  .fontSize(11)
                  .fontColor(this.fontScale === pct ? '#FFFFFF' : '#B8C0D0')
                  .backgroundColor(this.fontScale === pct ? this.accentColor : '#252B3B')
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
        .padding(12)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })
      }
      .width('100%')
      .padding({ bottom: 12 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }
}
