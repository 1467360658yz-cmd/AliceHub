import {
  accentChipColors,
  accentOnSurface,
  chipStrokeColor,
  ChipTone,
  contrastOnColor,
  createDefaultLightPalette,
  CustomPaletteTokens,
  deriveCustomPaletteTokens,
  formatRgbHex,
  getToneColors,
  parseHexColor,
  parseStrictHexColor,
  resolveActivePalette,
  RgbColor,
  ThemePalette,
  ToneColors,
  tonalIconPlateBg,
  withAlphaHex
} from '../model/Theme';
import { DEFAULT_CUSTOM_PALETTE_COLOR, GameEngine } from '../model/Types';

// Android values, values-w700dp and values-w1100dp use the current window width.
export function androidScreenInset(widthVp: number): number {
  return widthVp >= 1100 ? 240 : widthVp >= 700 ? 88 : 16;
}

@Component
export struct AndroidTopBar {
  @Prop titleText: string = '';
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop showBack: boolean = true;
  @Link screenInset: number;
  onBack: () => void = () => {};
  @BuilderParam actions: () => void = this.noActions;

  @Builder
  private noActions() {
  }

  build() {
    Row() {
      if (this.showBack) {
        Button({ type: ButtonType.Circle }) {
          Image($r('app.media.ic_arrow_back'))
            .width(24)
            .height(24)
            .objectFit(ImageFit.Contain)
            .fillColor(this.palette.textPrimary)
        }
        .width(48)
        .height(48)
        .padding(0)
        .backgroundColor(Color.Transparent)
        .accessibilityText('返回')
        .onClick(() => this.onBack())
      }
      Text(this.titleText)
        .fontSize(20)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.palette.textPrimary)
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .layoutWeight(1)
        .margin({ right: 8 })
      this.actions()
    }
    .width('100%')
    .height(56)
    .padding({ left: this.showBack ? 8 : 16, right: 4 })
    .backgroundColor(this.palette.background)
    .alignItems(VerticalAlign.Center)
    .onAreaChange((_oldArea: Area, area: Area) => {
      const inset: number = androidScreenInset(Number(area.width));
      if (this.screenInset !== inset) {
        this.screenInset = inset;
      }
    })
  }
}

const QUICK_PALETTE_SEEDS: string[] = [
  '#D84374', // Rose
  '#C62828', // Crimson
  '#E65100', // Coral Orange
  '#B87300', // Honey Gold
  '#2E7D32', // Emerald
  '#00838F', // Deep Teal
  '#1565C0', // Cobalt Blue
  '#7B1FA2'  // Royal Orchid
];

interface TouchGuideItem {
  action: string;
  gesture: string;
  detail: string;
  emphasized: boolean;
}

interface TouchGuideTab {
  engine: GameEngine;
  label: string;
}

const TOUCH_GUIDE_TABS: TouchGuideTab[] = [
  { engine: 'xsystem4', label: 'System 4' },
  { engine: 'xsystem35', label: 'System 3.5' },
  { engine: 'system3', label: 'System 1-3' }
];

const TOUCH_GUIDE_SYSTEM4_ITEMS: TouchGuideItem[] = [
  {
    action: '左键',
    gesture: '单指点拖',
    detail: '在游戏画面内单指点击或拖动模拟鼠标左键移动与确认',
    emphasized: false
  },
  {
    action: '右键',
    gesture: '双指轻点',
    detail: '双指同时轻点画面触发右键取消或调出游戏菜单',
    emphasized: true
  },
  {
    action: '滚轮',
    gesture: '双指滑动',
    detail: '双指上下滑动触发鼠标滚轮，用于回顾对话或快速翻页',
    emphasized: false
  },
  {
    action: '显隐 Ctrl',
    gesture: '点击黑边',
    detail: '点击画面左右或上下黑边区域切换 Ctrl 快进键显隐',
    emphasized: false
  },
  {
    action: '虚拟手柄',
    gesture: '悬浮图标',
    detail: '点击屏幕边缘悬浮球呼出游戏内工具面板与虚拟手柄',
    emphasized: false
  },
  {
    action: '退出',
    gesture: '系统返回',
    detail: '使用系统返回手势呼出退出确认，防止误触丢失进度',
    emphasized: false
  }
];

const TOUCH_GUIDE_SYSTEM35_ITEMS: TouchGuideItem[] = [
  {
    action: '左键',
    gesture: '单指点拖',
    detail: '在游戏画面内单指点击或拖动操作光标与选项',
    emphasized: false
  },
  {
    action: '右键',
    gesture: '双指轻点',
    detail: '双指同时轻点画面触发右键取消或返回上一级',
    emphasized: true
  },
  {
    action: '右键',
    gesture: '点击黑边',
    detail: '点击画面左右或上下黑边区域同样可直接触发右键',
    emphasized: true
  },
  {
    action: '菜单',
    gesture: '三指轻点',
    detail: '三指同时轻点画面快速呼出 System 3.5 引擎菜单',
    emphasized: false
  },
  {
    action: '虚拟手柄',
    gesture: '悬浮图标',
    detail: '点击屏幕边缘悬浮球展开虚拟手柄与快捷工具',
    emphasized: false
  },
  {
    action: '退出',
    gesture: '系统返回',
    detail: '使用系统返回手势呼出安全退出确认',
    emphasized: false
  }
];

const TOUCH_GUIDE_SYSTEM3_ITEMS: TouchGuideItem[] = [
  {
    action: '确认',
    gesture: '单指轻点',
    detail: '画面内单指轻点执行确认或推进文本对话',
    emphasized: false
  },
  {
    action: '右键',
    gesture: '双指轻点',
    detail: '双指同时轻点画面触发右键取消或菜单返回',
    emphasized: true
  },
  {
    action: '右键',
    gesture: '点击黑边',
    detail: '点击画面黑边区域同样可快捷触发右键',
    emphasized: true
  },
  {
    action: '退出',
    gesture: '系统返回',
    detail: '使用系统返回手势呼出安全退出确认',
    emphasized: false
  }
];

function touchGuideItemsForEngine(engine: GameEngine): TouchGuideItem[] {
  if (engine === 'xsystem35') {
    return TOUCH_GUIDE_SYSTEM35_ITEMS;
  }
  if (engine === 'system3') {
    return TOUCH_GUIDE_SYSTEM3_ITEMS;
  }
  return TOUCH_GUIDE_SYSTEM4_ITEMS;
}

function asChipToneOrNull(raw: string): ChipTone | null {
  if (
    raw === 'neutral' ||
    raw === 'info' ||
    raw === 'success' ||
    raw === 'warning' ||
    raw === 'danger' ||
    raw === 'primary' ||
    raw === 'engineS4' ||
    raw === 'engineS35' ||
    raw === 'engineS13'
  ) {
    return raw;
  }
  return null;
}

/**
 * Exact Android UiKit.tonalIcon() component:
 * 38vp x 38vp rounded (12vp) softly tinted container with centered 20vp tinted SVG icon.
 */
@Component
export struct TonalIconBox {
  @Prop iconRes: Resource = $r('app.media.ic_info');
  @Prop accentHex: string = '';
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop boxSize: number = 38;
  @Prop glyphSize: number = 20;
  @Prop boxRadius: number = 12;

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      Image(this.iconRes)
        .width(this.glyphSize)
        .height(this.glyphSize)
        .objectFit(ImageFit.Contain)
        .fillColor(accentOnSurface(this.resolvedAccent(), this.palette))
    }
    .width(this.boxSize)
    .height(this.boxSize)
    .borderRadius(this.boxRadius)
    .backgroundColor(tonalIconPlateBg(this.resolvedAccent(), this.palette))
    .flexShrink(0)
  }
}

/**
 * Exact Android Widget.Launcher.Chip / UiKit.styleChip() / styleAccentChip():
 * Pill (100vp radius), 9x3vp padding, 11fp Bold label, optional 6vp leading dot.
 */
@Component
export struct StatusChip {
  @Prop label: string = '';
  @Prop tone: ChipTone = 'neutral';
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop customAccentHex: string = '';
  @Prop showDot: boolean = false;
  @Prop chipFontSize: number = 11;
  @Prop horizontalPad: number = 9;

  private resolvedColors(): ToneColors {
    if (this.customAccentHex.length > 0) {
      return accentChipColors(this.customAccentHex, this.palette);
    }
    return getToneColors(this.tone, this.palette);
  }

  build() {
    Row({ space: 5 }) {
      if (this.showDot) {
        Column()
          .width(6)
          .height(6)
          .borderRadius(3)
          .backgroundColor(this.resolvedColors().fg)
      }
      Text(this.label)
        .fontSize(this.chipFontSize)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.resolvedColors().fg)
        .maxLines(1)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
    }
    .padding({ left: this.horizontalPad, right: this.horizontalPad, top: 3, bottom: 3 })
    .borderRadius(100)
    .backgroundColor(this.resolvedColors().bg)
    .border({ width: 0.75, color: chipStrokeColor(this.resolvedColors().fg, this.palette.isDark) })
    .alignItems(VerticalAlign.Center)
  }
}

/**
 * Exact Android Widget.Launcher.ActionRow / Settings action row:
 * minHeight 60vp, padding 14/12/8/8, leading TonalIconBox + 14vp gap + 15fp Medium title
 * + optional 12fp subtitle + optional trailing value (plain or StatusChip) + 20vp chevron.
 */
@Component
export struct ActionRowItem {
  @Prop iconRes: Resource = $r('app.media.ic_info');
  @Prop accentHex: string = '';
  @Prop rowTitle: string = '';
  @Prop rowSubtitle: string = '';
  @Prop subtitleMonospace: boolean = false;
  @Prop rowValue: string = '';
  @Prop valueBadgeTone: string = '';
  @Prop valueAccentHighlight: boolean = false;
  @Prop showChevron: boolean = true;
  @Prop rowEnabled: boolean = true;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  onRowClick: () => void = () => {};

  @State private rowPressed: boolean = false;

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private pressHighlightBg(): string {
    if (!this.rowPressed || !this.rowEnabled) {
      return '#00000000';
    }
    return this.palette.isDark ? '#1FFFFFFF' : '#14101828';
  }

  private hasValueBadge(): boolean {
    return asChipToneOrNull(this.valueBadgeTone) !== null;
  }

  private resolvedValueBadgeTone(): ChipTone {
    const t: ChipTone | null = asChipToneOrNull(this.valueBadgeTone);
    return t !== null ? t : 'primary';
  }

  build() {
    Row() {
      TonalIconBox({
        iconRes: this.iconRes,
        accentHex: this.resolvedAccent(),
        palette: this.palette
      })

      Column({ space: 2 }) {
        Text(this.rowTitle)
          .fontSize(15)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.rowEnabled ? this.palette.textPrimary : this.palette.textDisabled)
          .maxLines(2)
          .textOverflow({ overflow: TextOverflow.Ellipsis })

        if (this.rowSubtitle.length > 0) {
          if (this.subtitleMonospace) {
            Text(this.rowSubtitle)
              .fontSize(11.5)
              .fontFamily('monospace')
              .fontColor(this.palette.textMuted)
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis })
          } else {
            Text(this.rowSubtitle)
              .fontSize(12)
              .fontColor(this.palette.textMuted)
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis })
          }
        }
      }
      .margin({ left: 14, right: 8 })
      .layoutWeight(1)
      .alignItems(HorizontalAlign.Start)

      if (this.rowValue.length > 0) {
        if (this.hasValueBadge()) {
          Column() {
            StatusChip({
              label: this.rowValue,
              tone: this.resolvedValueBadgeTone(),
              palette: this.palette,
              chipFontSize: 11.5
            })
          }
          .margin({ right: this.showChevron ? 6 : 0 })
        } else {
          Text(this.rowValue)
            .fontSize(13.5)
            .fontColor(
              this.valueAccentHighlight
                ? accentOnSurface(this.resolvedAccent(), this.palette)
                : this.palette.textSecondary
            )
            .maxLines(1)
            .textOverflow({ overflow: TextOverflow.Ellipsis })
            .constraintSize({ maxWidth: 168 })
            .margin({ right: this.showChevron ? 6 : 0 })
        }
      }

      if (this.showChevron) {
        Image($r('app.media.ic_chevron_right'))
          .width(20)
          .height(20)
          .objectFit(ImageFit.Contain)
          .fillColor(this.palette.textMuted)
          .flexShrink(0)
      }
    }
    .width('100%')
    .constraintSize({ minHeight: 60 })
    .padding({ left: 14, right: 12, top: 8, bottom: 8 })
    .backgroundColor(this.pressHighlightBg())
    .opacity(this.rowEnabled ? 1.0 : 0.55)
    .alignItems(VerticalAlign.Center)
    .onTouch((event: TouchEvent) => {
      if (!this.rowEnabled) {
        this.rowPressed = false;
        return;
      }
      if (event.type === TouchType.Down) {
        this.rowPressed = true;
      } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
        this.rowPressed = false;
      }
    })
    .onClick(() => {
      if (this.rowEnabled) {
        this.onRowClick();
      }
    })
  }
}

/**
 * Exact Android Settings switch row:
 * minHeight 58vp, leading TonalIconBox + 15fp Medium title + optional subtitle + Toggle switch.
 */
@Component
export struct ToggleRowItem {
  @Prop iconRes: Resource = $r('app.media.ic_tune');
  @Prop accentHex: string = '';
  @Prop rowTitle: string = '';
  @Prop rowSubtitle: string = '';
  @Prop isChecked: boolean = false;
  @Prop rowEnabled: boolean = true;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  onToggleChange: (checked: boolean) => void = (_checked: boolean) => {};

  @State private rowPressed: boolean = false;

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private pressHighlightBg(): string {
    if (!this.rowPressed || !this.rowEnabled) {
      return '#00000000';
    }
    return this.palette.isDark ? '#1FFFFFFF' : '#14101828';
  }

  build() {
    Row() {
      Row() {
        TonalIconBox({
          iconRes: this.iconRes,
          accentHex: this.resolvedAccent(),
          palette: this.palette
        })

        Column({ space: 2 }) {
          Text(this.rowTitle)
            .fontSize(15)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.rowEnabled ? this.palette.textPrimary : this.palette.textDisabled)
            .maxLines(2)
            .textOverflow({ overflow: TextOverflow.Ellipsis })

          if (this.rowSubtitle.length > 0) {
            Text(this.rowSubtitle)
              .fontSize(12)
              .fontColor(this.palette.textMuted)
              .maxLines(2)
              .textOverflow({ overflow: TextOverflow.Ellipsis })
          }
        }
        .margin({ left: 14, right: 10 })
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start)
      }
      .layoutWeight(1)
      .alignItems(VerticalAlign.Center)
      .onClick(() => {
        if (this.rowEnabled) {
          this.onToggleChange(!this.isChecked);
        }
      })

      Toggle({ type: ToggleType.Switch, isOn: this.isChecked })
        .selectedColor(accentOnSurface(this.resolvedAccent(), this.palette))
        .enabled(this.rowEnabled)
        .onChange((isOn: boolean) => {
          if (this.rowEnabled && isOn !== this.isChecked) {
            this.onToggleChange(isOn);
          }
        })
    }
    .width('100%')
    .constraintSize({ minHeight: 58 })
    .padding({ left: 14, right: 14, top: 8, bottom: 8 })
    .backgroundColor(this.pressHighlightBg())
    .opacity(this.rowEnabled ? 1.0 : 0.55)
    .alignItems(VerticalAlign.Center)
    .onTouch((event: TouchEvent) => {
      if (!this.rowEnabled) {
        this.rowPressed = false;
        return;
      }
      if (event.type === TouchType.Down) {
        this.rowPressed = true;
      } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
        this.rowPressed = false;
      }
    })
  }
}

/**
 * Exact Android Settings section header:
 * 12.5fp Medium, padding 12/12/10/8, tinted with active accent color.
 */
@Component
export struct SectionHeader {
  @Prop headerTitle: string = '';
  @Prop accentHex: string = '';
  @Prop topSpacing: number = 10;
  @Prop palette: ThemePalette = createDefaultLightPalette();

  private resolvedColor(): string {
    if (this.accentHex.length > 0) {
      return accentOnSurface(this.accentHex, this.palette);
    }
    return this.palette.accent;
  }

  build() {
    Text(this.headerTitle)
      .fontSize(12.5)
      .fontWeight(FontWeight.Medium)
      .letterSpacing(0.5)
      .fontColor(this.resolvedColor())
      .width('100%')
      .padding({ left: 12, right: 12, top: this.topSpacing, bottom: 8 })
  }
}

/**
 * Android grouped-card horizontal inset divider (16vp default inset).
 */
@Component
export struct CardDivider {
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop insetHorizontal: number = 16;

  build() {
    Divider()
      .strokeWidth(1)
      .color(this.palette.divider)
      .margin({ left: this.insetHorizontal, right: this.insetHorizontal })
  }
}

/**
 * Exact Android UiKit.paletteSwatchDrawable() tri-tone circular swatch:
 * Top half = primary, bottom-left = tonal container, bottom-right = canvas bg,
 * outer selection ring + centered check badge when selected, optional short label below.
 */
@Component
export struct TriTonePaletteSwatch {
  @Prop swatchPrimary: string = '#3F51B5';
  @Prop swatchOnPrimary: string = '#FFFFFF';
  @Prop swatchTonal: string = '#E4E7F8';
  @Prop swatchCanvas: string = '#F3F4F8';
  @Prop swatchLabel: string = '';
  @Prop isSelected: boolean = false;
  @Prop swatchSize: number = 46;
  @Prop tileWidth: number = 62;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  onSwatchTap: () => void = () => {};

  private innerDiscSize(): number {
    return Math.max(20, this.swatchSize - 9);
  }

  private badgeDiscSize(): number {
    return Math.max(14, Math.round(this.innerDiscSize() * 0.48));
  }

  private checkIconSize(): number {
    return Math.max(10, Math.round(this.badgeDiscSize() * 0.68));
  }

  build() {
    Column() {
      Stack({ alignContent: Alignment.Center }) {
        // Tri-tone disc (top half primary, bottom-left tonal, bottom-right canvas)
        Column() {
          Row()
            .width('100%')
            .height('50%')
            .backgroundColor(this.swatchPrimary)
          Row() {
            Column()
              .width('50%')
              .height('100%')
              .backgroundColor(this.swatchTonal)
            Column()
              .width('50%')
              .height('100%')
              .backgroundColor(this.swatchCanvas)
          }
          .width('100%')
          .height('50%')
        }
        .width(this.innerDiscSize())
        .height(this.innerDiscSize())
        .borderRadius(this.innerDiscSize() / 2)
        .clip(true)

        // Crisp hairline outline around inner disc
        Stack()
          .width(this.innerDiscSize())
          .height(this.innerDiscSize())
          .borderRadius(this.innerDiscSize() / 2)
          .border({ width: 1, color: this.palette.cardBorder })
          .hitTestBehavior(HitTestMode.None)

        // Centered check badge when selected
        if (this.isSelected) {
          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_check'))
              .width(this.checkIconSize())
              .height(this.checkIconSize())
              .objectFit(ImageFit.Contain)
              .fillColor(this.swatchOnPrimary)
          }
          .width(this.badgeDiscSize())
          .height(this.badgeDiscSize())
          .borderRadius(this.badgeDiscSize() / 2)
          .backgroundColor(this.swatchPrimary)
        }
      }
      .width(this.swatchSize)
      .height(this.swatchSize)
      .borderRadius(this.swatchSize / 2)
      .border({
        width: this.isSelected ? 2.2 : 0,
        color: this.swatchPrimary
      })

      if (this.swatchLabel.length > 0) {
        Text(this.swatchLabel)
          .fontSize(11.5)
          .fontWeight(this.isSelected ? FontWeight.Bold : FontWeight.Normal)
          .fontColor(this.isSelected ? this.palette.accent : this.palette.textSecondary)
          .maxLines(1)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
          .textAlign(TextAlign.Center)
          .margin({ top: 5 })
      }
    }
    .width(this.swatchLabel.length > 0 ? this.tileWidth : this.swatchSize)
    .padding(this.swatchLabel.length > 0 ? { left: 4, right: 4, top: 6, bottom: 6 } : 0)
    .borderRadius(14)
    .alignItems(HorizontalAlign.Center)
    .onClick(() => {
      this.onSwatchTap();
    })
  }
}

/**
 * Android CustomPaletteDialog.kt replica:
 * 24vp modal card with live tri-tone preview header, curated color grid,
 * R/G/B sliders, #RRGGBB Hex TextInput, and Cancel/Apply action buttons.
 */
@CustomDialog
export struct CustomPaletteDialog {
  controller?: CustomDialogController;
  colorMode: number = 0;
  initialSeedHex: string = DEFAULT_CUSTOM_PALETTE_COLOR;
  onApplyColor: (seedHex: string) => void = (_seedHex: string) => {};
  onCancelDialog: () => void = () => {};

  @State private redVal: number = 216;
  @State private greenVal: number = 67;
  @State private blueVal: number = 116;
  @State private hexText: string = DEFAULT_CUSTOM_PALETTE_COLOR;
  @State private activePalette: ThemePalette = createDefaultLightPalette();

  aboutToAppear(): void {
    this.activePalette = resolveActivePalette(this.colorMode);
    const rgb: RgbColor = parseHexColor(this.initialSeedHex, DEFAULT_CUSTOM_PALETTE_COLOR);
    this.redVal = rgb.r;
    this.greenVal = rgb.g;
    this.blueVal = rgb.b;
    this.hexText = formatRgbHex(rgb);
  }

  private currentSeedHex(): string {
    return formatRgbHex({ r: this.redVal, g: this.greenVal, b: this.blueVal });
  }

  private previewTokens(): CustomPaletteTokens {
    return deriveCustomPaletteTokens(this.currentSeedHex(), this.activePalette.isDark);
  }

  private applyRgb(r: number, g: number, b: number): void {
    this.redVal = Math.max(0, Math.min(255, Math.round(r)));
    this.greenVal = Math.max(0, Math.min(255, Math.round(g)));
    this.blueVal = Math.max(0, Math.min(255, Math.round(b)));
    this.hexText = this.currentSeedHex();
  }

  private pickPresetSeed(seedHex: string): void {
    const rgb: RgbColor = parseHexColor(seedHex, DEFAULT_CUSTOM_PALETTE_COLOR);
    this.applyRgb(rgb.r, rgb.g, rgb.b);
  }

  private channelValue(channel: string): number {
    if (channel === 'R') {
      return this.redVal;
    }
    if (channel === 'G') {
      return this.greenVal;
    }
    return this.blueVal;
  }

  private setChannelValue(channel: string, nextVal: number): void {
    const clamped: number = Math.max(0, Math.min(255, Math.round(nextVal)));
    if (channel === 'R') {
      this.applyRgb(clamped, this.greenVal, this.blueVal);
    } else if (channel === 'G') {
      this.applyRgb(this.redVal, clamped, this.blueVal);
    } else {
      this.applyRgb(this.redVal, this.greenVal, clamped);
    }
  }

  @Builder
  private buildChannelSlider(channel: string, channelColor: string): void {
    Row({ space: 8 }) {
      Text(channel)
        .fontSize(12)
        .fontWeight(FontWeight.Bold)
        .fontColor(channelColor)
        .width(18)
        .textAlign(TextAlign.Center)

      Slider({
        value: this.channelValue(channel),
        min: 0,
        max: 255,
        step: 1,
        style: SliderStyle.OutSet
      })
        .blockColor('#FFFFFF')
        .trackColor(this.activePalette.surfaceVariant)
        .selectedColor(channelColor)
        .layoutWeight(1)
        .onChange((nextVal: number, _mode: SliderChangeMode) => {
          this.setChannelValue(channel, nextVal);
        })

      Text(this.channelValue(channel).toString())
        .fontSize(12)
        .fontFamily('monospace')
        .fontColor(this.activePalette.textSecondary)
        .width(30)
        .textAlign(TextAlign.End)
    }
    .width('100%')
    .alignItems(VerticalAlign.Center)
  }

  build() {
    Column({ space: 14 }) {
      Text('自定义调色板')
        .fontSize(19)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.activePalette.textPrimary)
        .width('100%')

      // 1. Live tri-tone preview header card
      Row({ space: 12 }) {
        TriTonePaletteSwatch({
          swatchPrimary: this.previewTokens().primary,
          swatchOnPrimary: this.previewTokens().onPrimary,
          swatchTonal: this.previewTokens().tonePrimaryBg,
          swatchCanvas: this.previewTokens().bg,
          swatchLabel: '',
          isSelected: true,
          swatchSize: 52,
          palette: this.activePalette
        })

        Column({ space: 8 }) {
          Text(this.currentSeedHex())
            .fontSize(16)
            .fontFamily('monospace')
            .fontWeight(FontWeight.Bold)
            .fontColor(this.activePalette.textPrimary)

          Row({ space: 6 }) {
            Text('主色')
              .fontSize(11)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.previewTokens().onPrimary)
              .backgroundColor(this.previewTokens().primary)
              .padding({ left: 8, right: 8, top: 3, bottom: 3 })
              .borderRadius(100)

            Text('容器')
              .fontSize(11)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.previewTokens().tonePrimaryFg)
              .backgroundColor(this.previewTokens().tonePrimaryBg)
              .padding({ left: 8, right: 8, top: 3, bottom: 3 })
              .borderRadius(100)

            Text('背景')
              .fontSize(11)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.activePalette.textSecondary)
              .backgroundColor(this.previewTokens().surface)
              .border({ width: 1, color: this.activePalette.cardBorder })
              .padding({ left: 8, right: 8, top: 3, bottom: 3 })
              .borderRadius(100)
          }
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start)
      }
      .width('100%')
      .padding(12)
      .borderRadius(14)
      .backgroundColor(this.previewTokens().bg)
      .border({ width: 1, color: this.activePalette.cardBorder })
      .alignItems(VerticalAlign.Center)

      // 2. Curated quick-pick seed colors (8 exact Android QUICK_SEEDS)
      Row() {
        ForEach(QUICK_PALETTE_SEEDS, (seed: string) => {
          Stack({ alignContent: Alignment.Center }) {
            Stack()
              .width(this.currentSeedHex() === seed ? 20 : 25)
              .height(this.currentSeedHex() === seed ? 20 : 25)
              .borderRadius(13)
              .backgroundColor(seed)
              .border({
                width: this.currentSeedHex() === seed ? 0 : 1,
                color: this.activePalette.cardBorder
              })
          }
          .width(30)
          .height(30)
          .borderRadius(15)
          .border({
            width: this.currentSeedHex() === seed ? 2 : 0,
            color: this.previewTokens().primary
          })
          .onClick(() => {
            this.pickPresetSeed(seed);
          })
        }, (seed: string) => seed)
      }
      .width('100%')
      .justifyContent(FlexAlign.SpaceBetween)
      .alignItems(VerticalAlign.Center)

      // 3. R / G / B sliders
      Column({ space: 4 }) {
        this.buildChannelSlider('R', '#E53935')
        this.buildChannelSlider('G', '#2E7D32')
        this.buildChannelSlider('B', '#1E88E5')
      }
      .width('100%')

      // 4. #RRGGBB Hex TextInput row
      Row({ space: 10 }) {
        Text('十六进制色值')
          .fontSize(13.5)
          .fontColor(this.activePalette.textSecondary)

        TextInput({ placeholder: '#D84374', text: this.hexText })
          .layoutWeight(1)
          .height(40)
          .maxLength(7)
          .fontSize(14.5)
          .fontFamily('monospace')
          .fontColor(this.activePalette.textPrimary)
          .placeholderColor(this.activePalette.textMuted)
          .backgroundColor(this.activePalette.surfaceVariant)
          .borderRadius(12)
          .padding({ left: 12, right: 12 })
          .onChange((val: string) => {
            if (val === this.hexText) {
              return;
            }
            this.hexText = val;
            const parsed: string | null = parseStrictHexColor(val);
            if (parsed !== null) {
              const rgb: RgbColor = parseHexColor(parsed, DEFAULT_CUSTOM_PALETTE_COLOR);
              this.redVal = rgb.r;
              this.greenVal = rgb.g;
              this.blueVal = rgb.b;
            }
          })
      }
      .width('100%')
      .alignItems(VerticalAlign.Center)

      // 5. Footer action buttons
      Row({ space: 10 }) {
        Button('取消')
          .layoutWeight(1)
          .height(42)
          .fontSize(14.5)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.activePalette.textPrimary)
          .backgroundColor(this.activePalette.btnTonal)
          .borderRadius(14)
          .onClick(() => {
            if (this.controller !== undefined) {
              this.controller.close();
            }
            this.onCancelDialog();
          })

        Button('应用')
          .layoutWeight(1)
          .height(42)
          .fontSize(14.5)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.previewTokens().onPrimary)
          .backgroundColor(this.previewTokens().primary)
          .borderRadius(14)
          .onClick(() => {
            const finalHex: string = this.currentSeedHex();
            if (this.controller !== undefined) {
              this.controller.close();
            }
            this.onApplyColor(finalHex);
          })
      }
      .width('100%')
    }
    .padding(20)
    .width('92%')
    .constraintSize({ maxWidth: 460 })
    .borderRadius(24)
    .backgroundColor(this.activePalette.surfaceDialog)
    .border({ width: 1, color: this.activePalette.cardBorder })
  }
}

/**
 * Android TouchControlsGuide.kt replica:
 * Engine-tabbed (System 4 / System 3.5 / System 1–3) touch gesture guide modal.
 */
@CustomDialog
export struct TouchGuideDialog {
  controller?: CustomDialogController;
  colorMode: number = 0;
  initialEngine: GameEngine = 'xsystem4';
  accentHex: string = '';

  @State private selectedEngine: GameEngine = 'xsystem4';
  @State private activePalette: ThemePalette = createDefaultLightPalette();

  aboutToAppear(): void {
    this.selectedEngine = this.initialEngine;
    this.activePalette = resolveActivePalette(this.colorMode);
  }

  private tunedAccent(): string {
    const raw: string = this.accentHex.length > 0 ? this.accentHex : this.activePalette.accent;
    return accentOnSurface(raw, this.activePalette);
  }

  build() {
    Column({ space: 12 }) {
      // Dialog header
      Row({ space: 12 }) {
        TonalIconBox({
          iconRes: $r('app.media.ic_touch_guide'),
          accentHex: this.accentHex.length > 0 ? this.accentHex : this.activePalette.accent,
          palette: this.activePalette
        })
        Column({ space: 2 }) {
          Text('触屏操作说明')
            .fontSize(19)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.activePalette.textPrimary)
          Text('按引擎查看对应的多指手势与快捷操作')
            .fontSize(12)
            .fontColor(this.activePalette.textSecondary)
        }
        .alignItems(HorizontalAlign.Start)
        .layoutWeight(1)
      }
      .width('100%')
      .alignItems(VerticalAlign.Center)

      // Segmented 3-engine switcher (matches Android TouchControlsGuide tabBar)
      Row({ space: 4 }) {
        ForEach(TOUCH_GUIDE_TABS, (tab: TouchGuideTab) => {
          Text(tab.label)
            .layoutWeight(1)
            .fontSize(12.5)
            .fontWeight(this.selectedEngine === tab.engine ? FontWeight.Bold : FontWeight.Normal)
            .fontColor(
              this.selectedEngine === tab.engine
                ? contrastOnColor(this.tunedAccent())
                : this.activePalette.textSecondary
            )
            .textAlign(TextAlign.Center)
            .padding({ left: 6, right: 6, top: 7, bottom: 7 })
            .borderRadius(9)
            .backgroundColor(this.selectedEngine === tab.engine ? this.tunedAccent() : '#00000000')
            .onClick(() => {
              this.selectedEngine = tab.engine;
            })
        }, (tab: TouchGuideTab) => tab.engine)
      }
      .width('100%')
      .padding(3)
      .borderRadius(12)
      .backgroundColor(this.activePalette.btnTonal)
      .border({ width: 1, color: this.activePalette.divider })

      // Gesture mapping list for selected engine
      Scroll() {
        Column({ space: 8 }) {
          ForEach(
            touchGuideItemsForEngine(this.selectedEngine),
            (item: TouchGuideItem, idx: number) => {
              Column({ space: 6 }) {
                Row() {
                  Text(item.action)
                    .fontSize(15)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.activePalette.textPrimary)
                    .layoutWeight(1)

                  Text(item.gesture)
                    .fontSize(12)
                    .fontWeight(item.emphasized ? FontWeight.Bold : FontWeight.Medium)
                    .fontColor(item.emphasized ? this.tunedAccent() : this.activePalette.textSecondary)
                    .padding({ left: 10, right: 10, top: 4, bottom: 4 })
                    .borderRadius(100)
                    .backgroundColor(
                      item.emphasized
                        ? withAlphaHex(this.tunedAccent(), this.activePalette.isDark ? 0x2A : 0x1C)
                        : this.activePalette.btnTonal
                    )
                }
                .width('100%')
                .alignItems(VerticalAlign.Center)

                Text(item.detail)
                  .fontSize(12.5)
                  .lineHeight(18)
                  .fontColor(this.activePalette.textSecondary)
                  .width('100%')
              }
              .width('100%')
              .padding({ left: 14, right: 14, top: 11, bottom: 11 })
              .borderRadius(16)
              .backgroundColor(this.activePalette.surface)
              .border({ width: 1, color: this.activePalette.cardBorder })
            },
            (item: TouchGuideItem, idx: number) => this.selectedEngine + '_' + item.action + '_' + idx.toString()
          )
        }
        .width('100%')
      }
      .constraintSize({ maxHeight: 360 })
      .width('100%')

      // Confirm close button
      Button('确定')
        .width('100%')
        .height(42)
        .fontSize(15)
        .fontWeight(FontWeight.Medium)
        .fontColor(contrastOnColor(this.tunedAccent()))
        .backgroundColor(this.tunedAccent())
        .borderRadius(14)
        .onClick(() => {
          if (this.controller !== undefined) {
            this.controller.close();
          }
        })
    }
    .padding(20)
    .width('92%')
    .constraintSize({ maxWidth: 460 })
    .borderRadius(24)
    .backgroundColor(this.activePalette.surfaceDialog)
    .border({ width: 1, color: this.activePalette.cardBorder })
  }
}
