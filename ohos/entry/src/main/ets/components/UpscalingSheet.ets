import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import {
  createDefaultUpscaler,
  UpscalerConfig,
  upscalerLabel,
  UpscalerMode
} from '../model/Types';
import {
  CardDivider,
  SectionHeader,
  StatusChip
} from './AndroidUiKit';

interface UpscalerAlgorithmInfo {
  mode: UpscalerMode;
  title: string;
  badge: string;
  description: string;
  defaultStrength: number;
  supportsStrength: boolean;
}

interface UpscalerScenePreset {
  id: string;
  label: string;
  mode: UpscalerMode;
  strength: number;
  vibrance: number;
  gamma: number;
}

const ALGORITHM_LIST: UpscalerAlgorithmInfo[] = [
  {
    mode: 'default',
    title: '默认',
    badge: '原生',
    description: '引擎默认双线性缩放，无额外显卡或处理器开销。',
    defaultStrength: 0,
    supportsStrength: false
  },
  {
    mode: 'anime4k',
    title: 'Anime4K',
    badge: '动漫线条',
    description: '面向二次元立绘与 CG 的边缘重建超分，强化线条轮廓与清晰度。',
    defaultStrength: 80,
    supportsStrength: true
  },
  {
    mode: 'fsr',
    title: 'AMD FSR 1.0',
    badge: '空间超清',
    description: '边缘自适应空间超分（EASU）配合 RCAS 锐化，适合高倍率高清放大。',
    defaultStrength: 85,
    supportsStrength: true
  },
  {
    mode: 'cas',
    title: 'FidelityFX CAS',
    badge: '文字锐化',
    description: '轻量级对比度自适应锐化，有效提升对话框文字与背景细节锐度。',
    defaultStrength: 75,
    supportsStrength: true
  },
  {
    mode: 'lanczos',
    title: 'Lanczos',
    badge: '高清平滑',
    description: '4×4 Sinc 高精度重采样，兼顾色彩过渡自然与边缘轮廓还原。',
    defaultStrength: 50,
    supportsStrength: true
  },
  {
    mode: 'catmull_rom',
    title: 'Catmull-Rom',
    badge: '双三次柔润',
    description: '4×4 双三次样条插值，渐变柔和且过冲极小，适合厚涂与渐变 CG。',
    defaultStrength: 50,
    supportsStrength: true
  },
  {
    mode: 'xbrz',
    title: 'xBR 矢量化',
    badge: '斜线矢量',
    description: '基于 YUV 感知色差的斜线边缘矢量化，显著抚平经典低分辨率立绘锯齿。',
    defaultStrength: 80,
    supportsStrength: true
  },
  {
    mode: 'sharp_bilinear',
    title: '锐利像素',
    badge: '均匀像素',
    description: '亚像素级锐利双线性缩放，在非整数倍屏幕上兼顾像素锐度与比例均匀。',
    defaultStrength: 60,
    supportsStrength: true
  },
  {
    mode: 'nearest',
    title: '最近邻',
    badge: '复古像素',
    description: '保留原始像素硬边缘，适合原汁原味复古像素画风。',
    defaultStrength: 0,
    supportsStrength: false
  }
];

const SCENE_PRESETS: UpscalerScenePreset[] = [
  { id: 'off', label: '默认原画', mode: 'default', strength: 80, vibrance: 0, gamma: 100 },
  { id: 'anime', label: '动漫均衡', mode: 'anime4k', strength: 80, vibrance: 10, gamma: 100 },
  { id: 'crisp', label: 'FSR 超清', mode: 'fsr', strength: 85, vibrance: 5, gamma: 100 },
  { id: 'light', label: '锐利文字', mode: 'cas', strength: 75, vibrance: 0, gamma: 100 },
  { id: 'retro', label: '像素矢量', mode: 'xbrz', strength: 80, vibrance: 5, gamma: 100 }
];

@Component
export struct UpscalingSheet {
  @Prop gameTitle: string = '';
  @Prop accentHex: string = '#3F51B5';
  @Prop upscaler: UpscalerConfig = createDefaultUpscaler();
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onUpdateUpscaler: (next: UpscalerConfig) => void = (_next: UpscalerConfig) => {};

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private currentAlgoInfo(): UpscalerAlgorithmInfo {
    for (let i = 0; i < ALGORITHM_LIST.length; i++) {
      if (ALGORITHM_LIST[i].mode === this.upscaler.mode) {
        return ALGORITHM_LIST[i];
      }
    }
    return ALGORITHM_LIST[0];
  }

  private clampedStrength(): number {
    return Math.max(0, Math.min(200, this.upscaler.strength));
  }

  private emitUpscaler(mode: UpscalerMode, strength: number, vibrance: number, gamma: number): void {
    this.onUpdateUpscaler({
      mode: mode,
      strength: Math.max(0, Math.min(200, Math.round(strength))),
      vibrance: Math.max(-50, Math.min(50, Math.round(vibrance))),
      gamma: Math.max(70, Math.min(130, Math.round(gamma)))
    });
  }

  private selectAlgorithm(info: UpscalerAlgorithmInfo): void {
    const nextStrength: number = info.supportsStrength
      ? (this.upscaler.mode === 'default' || this.upscaler.strength <= 0 ? info.defaultStrength : this.clampedStrength())
      : this.clampedStrength();
    this.emitUpscaler(info.mode, nextStrength, this.upscaler.vibrance, this.upscaler.gamma);
  }

  private applyPreset(preset: UpscalerScenePreset): void {
    this.emitUpscaler(preset.mode, preset.strength, preset.vibrance, preset.gamma);
  }

  private resetToDefaults(): void {
    const info: UpscalerAlgorithmInfo = this.currentAlgoInfo();
    const defStrength: number = info.supportsStrength ? info.defaultStrength : 80;
    this.emitUpscaler(this.upscaler.mode, defStrength, 0, 100);
  }

  private vibranceLabel(): string {
    if (this.upscaler.vibrance > 0) {
      return '+' + this.upscaler.vibrance.toString();
    }
    return this.upscaler.vibrance.toString();
  }

  private isPresetActive(preset: UpscalerScenePreset): boolean {
    if (preset.mode === 'default') {
      return this.upscaler.mode === 'default';
    }
    return this.upscaler.mode === preset.mode &&
      this.clampedStrength() === preset.strength &&
      this.upscaler.vibrance === preset.vibrance &&
      this.upscaler.gamma === preset.gamma;
  }

  build() {
    Column() {
      // Flat Android Top App Bar
      Row({ space: 6 }) {
        Stack({ alignContent: Alignment.Center }) {
          Image($r('app.media.ic_arrow_back'))
            .width(22)
            .height(22)
            .objectFit(ImageFit.Contain)
            .fillColor(this.palette.textPrimary)
        }
        .width(40)
        .height(40)
        .borderRadius(20)
        .onClick(() => {
          this.onClose();
        })

        Text('画面超分')
          .fontSize(20)
          .fontWeight(FontWeight.Bold)
          .fontColor(this.palette.textPrimary)
          .maxLines(1)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
          .layoutWeight(1)
      }
      .width('100%')
      .height(56)
      .padding({ left: 8, right: 16 })
      .backgroundColor(this.palette.background)
      .alignItems(VerticalAlign.Center)

      Scroll() {
        Column({ space: 12 }) {
          // Summary Hero Card
          Row({ space: 12 }) {
            Column({ space: 4 }) {
              Text(this.gameTitle.length > 0 ? this.gameTitle : '画面超分与色彩增强')
                .fontSize(17)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette.textPrimary)
                .maxLines(1)
                .textOverflow({ overflow: TextOverflow.Ellipsis })

              Text('基于 OpenGL ES 实时着色器后处理，针对本游戏独立生效')
                .fontSize(12)
                .fontColor(this.palette.textSecondary)
                .maxLines(2)
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            StatusChip({
              label: upscalerLabel(this.upscaler.mode),
              customAccentHex: this.upscaler.mode !== 'default' ? this.resolvedAccent() : '',
              tone: 'neutral',
              showDot: true,
              palette: this.palette,
              chipFontSize: 12
            })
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
          .alignItems(VerticalAlign.Center)

          // Scene Presets Strip
          SectionHeader({
            headerTitle: '场景预设',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          Scroll() {
            Row({ space: 8 }) {
              ForEach(SCENE_PRESETS, (preset: UpscalerScenePreset) => {
                Text(preset.label)
                  .fontSize(13)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(
                    this.isPresetActive(preset)
                      ? contrastOnColor(this.tunedAccent())
                      : this.palette.textSecondary
                  )
                  .backgroundColor(
                    this.isPresetActive(preset)
                      ? this.tunedAccent()
                      : this.palette.surface
                  )
                  .border({
                    width: 1,
                    color: this.isPresetActive(preset) ? this.tunedAccent() : this.palette.cardBorder
                  })
                  .padding({ left: 14, right: 14, top: 8, bottom: 8 })
                  .borderRadius(100)
                  .onClick(() => {
                    this.applyPreset(preset);
                  })
              }, (preset: UpscalerScenePreset) => preset.id)
            }
          }
          .scrollable(ScrollDirection.Horizontal)
          .scrollBar(BarState.Off)
          .width('100%')

          // Algorithm Selector Card (All 9 modes: Off + 8 algorithms)
          SectionHeader({
            headerTitle: '超分算法',
            accentHex: this.resolvedAccent(),
            topSpacing: 6,
            palette: this.palette
          })

          Column() {
            ForEach(ALGORITHM_LIST, (algo: UpscalerAlgorithmInfo, idx: number) => {
              Column() {
                if (idx > 0) {
                  CardDivider({ palette: this.palette, insetHorizontal: 16 })
                }
                Row({ space: 12 }) {
                  // Android-style Radio Indicator
                  Stack({ alignContent: Alignment.Center }) {
                    if (this.upscaler.mode === algo.mode) {
                      Column()
                        .width(10)
                        .height(10)
                        .borderRadius(5)
                        .backgroundColor(this.tunedAccent())
                    }
                  }
                  .width(20)
                  .height(20)
                  .borderRadius(10)
                  .border({
                    width: 2,
                    color: this.upscaler.mode === algo.mode ? this.tunedAccent() : this.palette.textMuted
                  })
                  .flexShrink(0)

                  Column({ space: 3 }) {
                    Row({ space: 8 }) {
                      Text(algo.title)
                        .fontSize(15)
                        .fontWeight(this.upscaler.mode === algo.mode ? FontWeight.Bold : FontWeight.Medium)
                        .fontColor(this.upscaler.mode === algo.mode ? this.tunedAccent() : this.palette.textPrimary)

                      StatusChip({
                        label: algo.badge,
                        customAccentHex: this.upscaler.mode === algo.mode ? this.resolvedAccent() : '',
                        tone: 'neutral',
                        palette: this.palette,
                        chipFontSize: 10.5
                      })
                    }
                    .alignItems(VerticalAlign.Center)

                    Text(algo.description)
                      .fontSize(12)
                      .lineHeight(17)
                      .fontColor(this.palette.textMuted)
                      .width('100%')
                  }
                  .layoutWeight(1)
                  .alignItems(HorizontalAlign.Start)
                }
                .width('100%')
                .padding({ left: 16, right: 16, top: 13, bottom: 13 })
                .alignItems(VerticalAlign.Center)
                .onClick(() => {
                  this.selectAlgorithm(algo);
                })
              }
              .width('100%')
            }, (algo: UpscalerAlgorithmInfo) => algo.mode)
          }
          .width('100%')
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })
          .clip(true)

          // Parameter Fine-Tuning Card
          SectionHeader({
            headerTitle: '参数微调与色彩校准',
            accentHex: this.resolvedAccent(),
            topSpacing: 6,
            palette: this.palette
          })

          Column() {
            // 1. Sharpness / Upscale Strength (0~200%)
            if (this.currentAlgoInfo().supportsStrength) {
              Column({ space: 6 }) {
                Row() {
                  Text('锐化 / 超分强度')
                    .fontSize(14.5)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette.textPrimary)
                    .layoutWeight(1)
                  Text(this.clampedStrength().toString() + '%')
                    .fontSize(14)
                    .fontWeight(FontWeight.Bold)
                    .fontFamily('monospace')
                    .fontColor(this.tunedAccent())
                }
                .width('100%')

                Slider({
                  value: this.clampedStrength(),
                  min: 0,
                  max: 200,
                  step: 5,
                  style: SliderStyle.OutSet
                })
                  .selectedColor(this.tunedAccent())
                  .trackColor(this.palette.surfaceVariant)
                  .blockColor('#FFFFFF')
                  .onChange((val: number, _mode: SliderChangeMode) => {
                    this.emitUpscaler(this.upscaler.mode, val, this.upscaler.vibrance, this.upscaler.gamma);
                  })

                Text('数值越高边缘线条与细节越锐利，建议 60%–100% 之间（最高 200%）。')
                  .fontSize(11.5)
                  .fontColor(this.palette.textMuted)
                  .width('100%')
              }
              .width('100%')
              .padding(16)

              CardDivider({ palette: this.palette, insetHorizontal: 16 })
            }

            // 2. Color Saturation / Vibrance (-50~+50)
            Column({ space: 6 }) {
              Row() {
                Text('色彩饱和度')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.vibranceLabel())
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.upscaler.vibrance,
                min: -50,
                max: 50,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  this.emitUpscaler(this.upscaler.mode, this.clampedStrength(), val, this.upscaler.gamma);
                })

              Text('智能增强低饱和度色彩，避免人物肤色过饱和失真 (-50 ~ +50)。')
                .fontSize(11.5)
                .fontColor(this.palette.textMuted)
                .width('100%')
            }
            .width('100%')
            .padding(16)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // 3. Gamma Correction (0.70~1.30)
            Column({ space: 6 }) {
              Row() {
                Text('伽马校正')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text((this.upscaler.gamma / 100.0).toFixed(2))
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.upscaler.gamma,
                min: 70,
                max: 130,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  this.emitUpscaler(this.upscaler.mode, this.clampedStrength(), this.upscaler.vibrance, val);
                })

              Text('低于 1.00 提亮暗部，高于 1.00 加深对比度 (0.70 ~ 1.30)。')
                .fontSize(11.5)
                .fontColor(this.palette.textMuted)
                .width('100%')
            }
            .width('100%')
            .padding(16)
          }
          .width('100%')
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })

          // Bottom Reset & Disable Actions
          Row({ space: 10 }) {
            Button('重置算法参数')
              .layoutWeight(1)
              .height(44)
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.tunedAccent())
              .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
              .borderRadius(14)
              .onClick(() => {
                this.resetToDefaults();
              })

            Button('恢复默认原画')
              .layoutWeight(1)
              .height(44)
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette.textPrimary)
              .backgroundColor(this.palette.btnTonal)
              .borderRadius(14)
              .enabled(this.upscaler.mode !== 'default')
              .opacity(this.upscaler.mode !== 'default' ? 1.0 : 0.5)
              .onClick(() => {
                this.emitUpscaler('default', 80, 0, 100);
              })
          }
          .width('100%')
          .margin({ top: 4 })
        }
        .padding({ left: 16, right: 16, top: 6, bottom: 28 })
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
