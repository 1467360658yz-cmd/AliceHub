import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  formatBytes,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import { FontFileEntry } from '../model/Types';
import {
  AndroidTopBar,
  CardDivider,
  SectionHeader,
  StatusChip,
  TonalIconBox
} from './AndroidUiKit';

const FONT_SCALE_MIN: number = 75;
const FONT_SCALE_MAX: number = 160;
const SPACING_MIN: number = 50;
const SPACING_MAX: number = 200;
const SCROLLBAR_SCALE_MIN: number = 75;
const SCROLLBAR_SCALE_MAX: number = 300;

@Component
export struct FontSettingsSheet {
  @State private screenInset: number = 16;
  @Prop gameKey: string = '';
  @Prop gameTitle: string = '';
  @Prop accentHex: string = '#3F51B5';
  @Prop fontPath: string = '';
  @Prop fontName: string = '';
  @Prop @Watch('onExternalFontScaleChange') fontScale: number = 100;
  @Prop @Watch('onExternalLetterSpacingChange') letterSpacingPercent: number = 100;
  @Prop @Watch('onExternalLineSpacingChange') lineSpacingPercent: number = 100;
  @Prop @Watch('onExternalOverflowGuardChange') overflowGuard: boolean = true;
  @Prop @Watch('onExternalScrollbarScaleChange') scrollbarScale: number = 100;
  @Prop customFonts: FontFileEntry[] = [];
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onSelectFont: (path: string, name: string) => void = (_path: string, _name: string) => {};
  onImportFont: () => void = () => {};
  onUpdateFontScale: (scale: number) => void = (_scale: number) => {};
  onUpdateLetterSpacing: (pct: number) => void = (_pct: number) => {};
  onUpdateLineSpacing: (pct: number) => void = (_pct: number) => {};
  onUpdateOverflowGuard: (enabled: boolean) => void = (_enabled: boolean) => {};
  onUpdateScrollbarScale: (scale: number) => void = (_scale: number) => {};

  @State private localFontScale: number = 100;
  @State private localLetterSpacing: number = 100;
  @State private localLineSpacing: number = 100;
  @State private localOverflowGuard: boolean = true;
  @State private localScrollbarScale: number = 100;

  aboutToAppear(): void {
    this.localFontScale = Math.max(FONT_SCALE_MIN, Math.min(FONT_SCALE_MAX, Math.round(this.fontScale)));
    this.localLetterSpacing = Math.max(SPACING_MIN, Math.min(SPACING_MAX, Math.round(this.letterSpacingPercent)));
    this.localLineSpacing = Math.max(SPACING_MIN, Math.min(SPACING_MAX, Math.round(this.lineSpacingPercent)));
    this.localOverflowGuard = this.overflowGuard !== false;
    this.localScrollbarScale = Math.max(SCROLLBAR_SCALE_MIN, Math.min(SCROLLBAR_SCALE_MAX, Math.round(this.scrollbarScale)));
  }

  private onExternalFontScaleChange(): void {
    this.localFontScale = Math.max(FONT_SCALE_MIN, Math.min(FONT_SCALE_MAX, Math.round(this.fontScale)));
  }

  private onExternalLetterSpacingChange(): void {
    this.localLetterSpacing = Math.max(SPACING_MIN, Math.min(SPACING_MAX, Math.round(this.letterSpacingPercent)));
  }

  private onExternalLineSpacingChange(): void {
    this.localLineSpacing = Math.max(SPACING_MIN, Math.min(SPACING_MAX, Math.round(this.lineSpacingPercent)));
  }

  private onExternalOverflowGuardChange(): void {
    this.localOverflowGuard = this.overflowGuard !== false;
  }

  private onExternalScrollbarScaleChange(): void {
    this.localScrollbarScale = Math.max(SCROLLBAR_SCALE_MIN, Math.min(SCROLLBAR_SCALE_MAX, Math.round(this.scrollbarScale)));
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private activeFontLabel(): string {
    if (this.fontPath.length === 0) {
      return '系统默认字体';
    }
    return this.fontName.length > 0 ? this.fontName : '自定义字体';
  }

  private previewFontSize(): number {
    const scaled: number = Math.round(14.0 * (this.localFontScale / 100.0));
    return Math.max(9, Math.min(26, scaled));
  }

  private previewLineHeight(): number {
    return Math.max(12, Math.round(this.previewFontSize() * 1.45 * (this.localLineSpacing / 100.0)));
  }

  private previewLetterSpacing(): number {
    return Math.round(((this.localLetterSpacing - 100) / 25.0) * 10) / 10;
  }

  private previewScrollbarWidth(): number {
    return Math.max(4, Math.min(18, Math.round(6.0 * (this.localScrollbarScale / 100.0))));
  }

  private handleResetDefaults(): void {
    this.localFontScale = 100;
    this.localLetterSpacing = 100;
    this.localLineSpacing = 100;
    this.localOverflowGuard = true;
    this.localScrollbarScale = 100;
    this.onSelectFont('', '');
    this.onUpdateFontScale(100);
    this.onUpdateLetterSpacing(100);
    this.onUpdateLineSpacing(100);
    this.onUpdateOverflowGuard(true);
    this.onUpdateScrollbarScale(100);
  }

  build() {
    Column() {
      // Flat Android Top App Bar
      AndroidTopBar({
        titleText: '字体设置',
        palette: this.palette,
        screenInset: $screenInset,
        onBack: () => {
          this.onClose();
        }
      })

      Scroll() {
        Column({ space: 12 }) {
          // Hero Card
          Column({ space: 14 }) {
            Row({ space: 12 }) {
              TonalIconBox({
                iconRes: $r('app.media.ic_font'),
                accentHex: this.resolvedAccent(),
                palette: this.palette,
                boxSize: 44,
                glyphSize: 22,
                boxRadius: 14
              })

              Column({ space: 5 }) {
                Text(this.gameTitle.length > 0 ? this.gameTitle : '游戏字体与缩放')
                  .fontSize(17)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.palette.textPrimary)
                  .maxLines(1)
                  .textOverflow({ overflow: TextOverflow.Ellipsis })

                Row({ space: 6 }) {
                  StatusChip({
                    label: this.activeFontLabel(),
                    customAccentHex: this.fontPath.length > 0 ? this.resolvedAccent() : '',
                    tone: 'neutral',
                    palette: this.palette,
                    chipFontSize: 11.5
                  })
                  StatusChip({
                    label: '字号 ' + this.localFontScale.toString() + '%',
                    customAccentHex: this.resolvedAccent(),
                    palette: this.palette,
                    chipFontSize: 11.5
                  })
                }
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Row({ space: 10 }) {
              Button() {
                Row({ space: 6 }) {
                  Image($r('app.media.ic_add'))
                    .width(17)
                    .height(17)
                    .objectFit(ImageFit.Contain)
                    .fillColor(contrastOnColor(this.tunedAccent()))
                  Text('导入字体')
                    .fontSize(13.5)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(contrastOnColor(this.tunedAccent()))
                }
                .alignItems(VerticalAlign.Center)
                .justifyContent(FlexAlign.Center)
              }
              .layoutWeight(1)
              .height(44)
              .backgroundColor(this.tunedAccent())
              .borderRadius(14)
              .onClick(() => {
                this.onImportFont();
              })

              Button('恢复默认设置')
                .height(44)
                .padding({ left: 16, right: 16 })
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.tunedAccent())
                .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
                .borderRadius(14)
                .onClick(() => {
                  this.handleResetDefaults();
                })
            }
            .width('100%')

            Text('支持导入 .ttf / .otf / .ttc 字体文件，导入后可在所有游戏间复用。')
              .fontSize(12)
              .lineHeight(17)
              .fontColor(this.palette.textMuted)
              .width('100%')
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

          // Font Library List Card
          SectionHeader({
            headerTitle: '字体库 (' + (this.customFonts.length + 1).toString() + ')',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          Column() {
            // Built-in default font row
            Row({ space: 12 }) {
              Stack({ alignContent: Alignment.Center }) {
                if (this.fontPath.length === 0) {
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
                color: this.fontPath.length === 0 ? this.tunedAccent() : this.palette.textMuted
              })
              .flexShrink(0)

              Column({ space: 2 }) {
                Text('系统默认字体')
                  .fontSize(15)
                  .fontWeight(this.fontPath.length === 0 ? FontWeight.Bold : FontWeight.Medium)
                  .fontColor(this.fontPath.length === 0 ? this.tunedAccent() : this.palette.textPrimary)
                Text('不使用自定义字体，由引擎按默认规则渲染')
                  .fontSize(12)
                  .fontColor(this.palette.textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              if (this.fontPath.length === 0) {
                Image($r('app.media.ic_check'))
                  .width(20)
                  .height(20)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.tunedAccent())
              }
            }
            .width('100%')
            .constraintSize({ minHeight: 58 })
            .padding({ left: 16, right: 16, top: 12, bottom: 12 })
            .alignItems(VerticalAlign.Center)
            .onClick(() => {
              this.onSelectFont('', '');
            })

            // Imported custom fonts
            ForEach(this.customFonts, (font: FontFileEntry) => {
              Column() {
                CardDivider({ palette: this.palette, insetHorizontal: 16 })
                Row({ space: 12 }) {
                  Stack({ alignContent: Alignment.Center }) {
                    if (this.fontPath === font.path) {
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
                    color: this.fontPath === font.path ? this.tunedAccent() : this.palette.textMuted
                  })
                  .flexShrink(0)

                  Column({ space: 2 }) {
                    Text(font.name)
                      .fontSize(15)
                      .fontWeight(this.fontPath === font.path ? FontWeight.Bold : FontWeight.Medium)
                      .fontColor(this.fontPath === font.path ? this.tunedAccent() : this.palette.textPrimary)
                      .maxLines(1)
                      .textOverflow({ overflow: TextOverflow.Ellipsis })
                    Text('自定义字体 · ' + formatBytes(font.sizeBytes))
                      .fontSize(12)
                      .fontColor(this.palette.textMuted)
                  }
                  .layoutWeight(1)
                  .alignItems(HorizontalAlign.Start)

                  if (this.fontPath === font.path) {
                    Image($r('app.media.ic_check'))
                      .width(20)
                      .height(20)
                      .objectFit(ImageFit.Contain)
                      .fillColor(this.tunedAccent())
                  }
                }
                .width('100%')
                .constraintSize({ minHeight: 58 })
                .padding({ left: 16, right: 16, top: 12, bottom: 12 })
                .alignItems(VerticalAlign.Center)
                .onClick(() => {
                  this.onSelectFont(font.path, font.name);
                })
              }
              .width('100%')
            }, (font: FontFileEntry) => font.path)
          }
          .width('100%')
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })
          .clip(true)

          // Font Scale & Scrollbar Scale Card with Live Preview
          SectionHeader({
            headerTitle: '字号缩放与滚动条比例',
            accentHex: this.resolvedAccent(),
            topSpacing: 6,
            palette: this.palette
          })

          Column() {
            // Live Preview Box
            Column({ space: 8 }) {
              Text('实时排版预览')
                .fontSize(12)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.palette.textMuted)
                .width('100%')

              Row({ space: 10 }) {
                Column({ space: 4 }) {
                  Text('「ガハハハ！俺様こそが鬼畜戦士ランス様だ！」')
                    .fontSize(this.previewFontSize())
                    .lineHeight(this.previewLineHeight())
                    .letterSpacing(this.previewLetterSpacing())
                    .fontColor(this.palette.textPrimary)
                    .width('100%')
                  Text('「嘎哈哈哈！本大爷就是鬼畜战士兰斯大人！」')
                    .fontSize(this.previewFontSize())
                    .lineHeight(this.previewLineHeight())
                    .letterSpacing(this.previewLetterSpacing())
                    .fontColor(this.palette.textSecondary)
                    .width('100%')
                }
                .layoutWeight(1)
                .alignItems(HorizontalAlign.Start)

                // Mini scrollbar preview track
                Column() {
                  Column()
                    .width(this.previewScrollbarWidth())
                    .height(28)
                    .borderRadius(this.previewScrollbarWidth() / 2)
                    .backgroundColor(this.tunedAccent())
                }
                .width(Math.max(10, this.previewScrollbarWidth() + 4))
                .height(64)
                .padding({ top: 6, bottom: 6 })
                .borderRadius(8)
                .backgroundColor(this.palette.surface)
                .alignItems(HorizontalAlign.Center)
                .justifyContent(FlexAlign.Start)
              }
              .width('100%')
              .padding(14)
              .borderRadius(14)
              .backgroundColor(this.palette.surfaceVariant)
              .border({ width: 1, color: this.palette.divider })
              .alignItems(VerticalAlign.Center)
            }
            .width('100%')
            .padding(16)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // Font Scale Slider (75%~160%, matching xsystem4 native bounds)
            Column({ space: 6 }) {
              Row() {
                Text('字体缩放比例')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.localFontScale.toString() + '%')
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.localFontScale,
                min: FONT_SCALE_MIN,
                max: FONT_SCALE_MAX,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  const rounded: number = Math.max(FONT_SCALE_MIN, Math.min(FONT_SCALE_MAX, Math.round(val)));
                  this.localFontScale = rounded;
                  this.onUpdateFontScale(rounded);
                })

              Text('调整游戏对话框文字渲染大小 (75% ~ 160%)，按游戏 + 字体分别保存，默认 100%。')
                .fontSize(11.5)
                .fontColor(this.palette.textMuted)
                .width('100%')
            }
            .width('100%')
            .padding(16)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // Letter Spacing Slider (50%~200%)
            Column({ space: 6 }) {
              Row() {
                Text('字距比例')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.localLetterSpacing.toString() + '%')
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.localLetterSpacing,
                min: SPACING_MIN,
                max: SPACING_MAX,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  const rounded: number = Math.max(SPACING_MIN, Math.min(SPACING_MAX, Math.round(val)));
                  this.localLetterSpacing = rounded;
                  this.onUpdateLetterSpacing(rounded);
                })

              Text('调整字符水平间距 (50% ~ 200%)，按当前游戏与字体指纹独立保存。')
                .fontSize(11.5)
                .fontColor(this.palette.textMuted)
                .width('100%')
            }
            .width('100%')
            .padding(16)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // Line Spacing Slider (50%~200%)
            Column({ space: 6 }) {
              Row() {
                Text('行距比例')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.localLineSpacing.toString() + '%')
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.localLineSpacing,
                min: SPACING_MIN,
                max: SPACING_MAX,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  const rounded: number = Math.max(SPACING_MIN, Math.min(SPACING_MAX, Math.round(val)));
                  this.localLineSpacing = rounded;
                  this.onUpdateLineSpacing(rounded);
                })

              Text('调整多行对话的垂直行间距 (50% ~ 200%)，默认 100%。')
                .fontSize(11.5)
                .fontColor(this.palette.textMuted)
                .width('100%')
            }
            .width('100%')
            .padding(16)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // Overflow Guard Toggle
            Row({ space: 12 }) {
              Column({ space: 2 }) {
                Text('防溢出保护')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                Text('当自定义字号或字距较宽时自动约束绘制边界，避免对话框文字裁切溢出')
                  .fontSize(11.5)
                  .fontColor(this.palette.textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

              Toggle({ type: ToggleType.Switch, isOn: this.localOverflowGuard })
                .selectedColor(this.tunedAccent())
                .onChange((checked: boolean) => {
                  this.localOverflowGuard = checked;
                  this.onUpdateOverflowGuard(checked);
                })
            }
            .width('100%')
            .padding(16)
            .alignItems(VerticalAlign.Center)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // Scrollbar Scale Slider (75%~300%, matching xsystem4 native bounds)
            Column({ space: 6 }) {
              Row() {
                Text('滚动条缩放比例')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.localScrollbarScale.toString() + '%')
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.localScrollbarScale,
                min: SCROLLBAR_SCALE_MIN,
                max: SCROLLBAR_SCALE_MAX,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  const rounded: number = Math.max(SCROLLBAR_SCALE_MIN, Math.min(SCROLLBAR_SCALE_MAX, Math.round(val)));
                  this.localScrollbarScale = rounded;
                  this.onUpdateScrollbarScale(rounded);
                })

              Text('在触屏设备上放大历史对话与列表滚动条以便手指拖动 (75% ~ 300%)。')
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
        }
        .padding({ left: this.screenInset, right: this.screenInset, top: 8, bottom: 24 })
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
