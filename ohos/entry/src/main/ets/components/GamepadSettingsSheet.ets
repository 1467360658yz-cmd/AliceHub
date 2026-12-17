import { common } from '@kit.AbilityKit';
import { promptAction } from '@kit.ArkUI';
import { preferences } from '@kit.ArkData';
import {
  accentCardWashStart,
  accentOnDarkSurface,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  tonalButtonBg,
  withAlphaHex
} from '../model/Theme';
import {
  CardDivider,
  SectionHeader,
  StatusChip,
  ToggleRowItem
} from './AndroidUiKit';

const GAMEPAD_PREFS_NAME: string = 'alicehub_gamepad_layout';
const GAMEPAD_CONFIG_PREFIX: string = 'gamepadConfigJson_';

interface ButtonPos {
  x: number;
  y: number;
}

interface GamepadLayoutConfig {
  dpad: ButtonPos;
  btnA: ButtonPos;
  btnB: ButtonPos;
  btnMenu: ButtonPos;
  btnCtrl: ButtonPos;
}

interface RawButtonPos {
  x?: number;
  y?: number;
}

interface RawGamepadLayoutConfig {
  dpad?: RawButtonPos;
  btnA?: RawButtonPos;
  btnB?: RawButtonPos;
  btnMenu?: RawButtonPos;
  btnCtrl?: RawButtonPos;
}

function clampNorm(v: number, minVal: number, maxVal: number): number {
  if (Number.isNaN(v)) {
    return (minVal + maxVal) * 0.5;
  }
  if (v < minVal) {
    return minVal;
  }
  if (v > maxVal) {
    return maxVal;
  }
  return Math.round(v * 1000) / 1000;
}

function createDefaultGamepadLayout(): GamepadLayoutConfig {
  return {
    dpad: { x: 0.16, y: 0.66 },
    btnA: { x: 0.88, y: 0.72 },
    btnB: { x: 0.76, y: 0.76 },
    btnMenu: { x: 0.64, y: 0.78 },
    btnCtrl: { x: 0.82, y: 0.44 }
  };
}

function normalizePos(raw: RawButtonPos | undefined, fallback: ButtonPos): ButtonPos {
  if (raw === undefined || raw.x === undefined || raw.y === undefined) {
    return { x: fallback.x, y: fallback.y };
  }
  return {
    x: clampNorm(raw.x, 0.08, 0.92),
    y: clampNorm(raw.y, 0.14, 0.86)
  };
}

function loadGamepadLayout(gameKey: string): GamepadLayoutConfig {
  const def: GamepadLayoutConfig = createDefaultGamepadLayout();
  const ctx: common.UIAbilityContext | undefined =
    AppStorage.get<common.UIAbilityContext>('alicehub_context');
  if (ctx === undefined) {
    return def;
  }
  try {
    const store: preferences.Preferences = preferences.getPreferencesSync(ctx, { name: GAMEPAD_PREFS_NAME });
    const prefKey: string = GAMEPAD_CONFIG_PREFIX + gameKey.trim().toLowerCase();
    const rawVal: preferences.ValueType = store.getSync(prefKey, '');
    const rawStr: string = typeof rawVal === 'string' ? rawVal : '';
    if (rawStr.length === 0) {
      return def;
    }
    const parsed: RawGamepadLayoutConfig = JSON.parse(rawStr) as RawGamepadLayoutConfig;
    return {
      dpad: normalizePos(parsed.dpad, def.dpad),
      btnA: normalizePos(parsed.btnA, def.btnA),
      btnB: normalizePos(parsed.btnB, def.btnB),
      btnMenu: normalizePos(parsed.btnMenu, def.btnMenu),
      btnCtrl: normalizePos(parsed.btnCtrl, def.btnCtrl)
    };
  } catch (_err) {
    return def;
  }
}

function saveGamepadLayout(gameKey: string, cfg: GamepadLayoutConfig): void {
  const normKey: string = gameKey.trim().toLowerCase();
  const jsonStr: string = JSON.stringify(cfg);
  AppStorage.setOrCreate<string>('alicehub_gamepad_config_' + normKey, jsonStr);
  const ctx: common.UIAbilityContext | undefined =
    AppStorage.get<common.UIAbilityContext>('alicehub_context');
  if (ctx === undefined) {
    return;
  }
  try {
    const store: preferences.Preferences = preferences.getPreferencesSync(ctx, { name: GAMEPAD_PREFS_NAME });
    store.putSync(GAMEPAD_CONFIG_PREFIX + normKey, jsonStr);
    store.flush().catch((_e: Error) => {
      // Ignore
    });
  } catch (_err) {
    // Ignore
  }
}

@Component
export struct GamepadSettingsSheet {
  @Prop gameKey: string = '';
  @Prop gameTitle: string = '';
  @Prop accentHex: string = '#3F51B5';
  @Prop gamepadEnabled: boolean = true;
  @Prop padOpacity: number = 72;
  @Prop padScale: number = 100;
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onToggleEnabled: (enabled: boolean) => void = (_enabled: boolean) => {};
  onUpdateOpacity: (opacity: number) => void = (_opacity: number) => {};
  onUpdateScale: (scale: number) => void = (_scale: number) => {};

  @State private dpadX: number = 0.16;
  @State private dpadY: number = 0.66;
  @State private btnAX: number = 0.88;
  @State private btnAY: number = 0.72;
  @State private btnBX: number = 0.76;
  @State private btnBY: number = 0.76;
  @State private btnMenuX: number = 0.64;
  @State private btnMenuY: number = 0.78;
  @State private btnCtrlX: number = 0.82;
  @State private btnCtrlY: number = 0.44;

  @State private canvasW: number = 320;
  @State private canvasH: number = 186;
  @State private draggingId: string = '';
  @State private statusHint: string = '拖动下方画布中的按钮可自定义布局';

  aboutToAppear(): void {
    const cfg: GamepadLayoutConfig = loadGamepadLayout(this.gameKey);
    this.dpadX = cfg.dpad.x;
    this.dpadY = cfg.dpad.y;
    this.btnAX = cfg.btnA.x;
    this.btnAY = cfg.btnA.y;
    this.btnBX = cfg.btnB.x;
    this.btnBY = cfg.btnB.y;
    this.btnMenuX = cfg.btnMenu.x;
    this.btnMenuY = cfg.btnMenu.y;
    this.btnCtrlX = cfg.btnCtrl.x;
    this.btnCtrlY = cfg.btnCtrl.y;
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private darkCanvasAccent(): string {
    return accentOnDarkSurface(this.resolvedAccent(), '#141824');
  }

  private scaleFactor(): number {
    return Math.max(0.7, Math.min(1.4, this.padScale / 100.0));
  }

  private alphaFactor(): number {
    return Math.max(0.2, Math.min(1.0, this.padOpacity / 100.0));
  }

  private dpadDiameter(): number {
    return Math.round(62 * this.scaleFactor());
  }

  private actionDiameter(): number {
    return Math.round(34 * this.scaleFactor());
  }

  private menuDiameter(): number {
    return Math.round(30 * this.scaleFactor());
  }

  private ctrlWidth(): number {
    return Math.round(48 * this.scaleFactor());
  }

  private ctrlHeight(): number {
    return Math.round(24 * this.scaleFactor());
  }

  private currentLayoutConfig(): GamepadLayoutConfig {
    return {
      dpad: { x: this.dpadX, y: this.dpadY },
      btnA: { x: this.btnAX, y: this.btnAY },
      btnB: { x: this.btnBX, y: this.btnBY },
      btnMenu: { x: this.btnMenuX, y: this.btnMenuY },
      btnCtrl: { x: this.btnCtrlX, y: this.btnCtrlY }
    };
  }

  private labelForControl(ctrlId: string): string {
    switch (ctrlId) {
      case 'dpad':
        return 'D-Pad';
      case 'btnA':
        return 'A 键';
      case 'btnB':
        return 'B 键';
      case 'btnMenu':
        return 'Menu 键';
      case 'btnCtrl':
        return 'Ctrl 快进键';
      default:
        return '';
    }
  }

  private hitTestControl(tx: number, ty: number): string {
    const ids: string[] = ['dpad', 'btnA', 'btnB', 'btnMenu', 'btnCtrl'];
    const xs: number[] = [this.dpadX, this.btnAX, this.btnBX, this.btnMenuX, this.btnCtrlX];
    const ys: number[] = [this.dpadY, this.btnAY, this.btnBY, this.btnMenuY, this.btnCtrlY];
    const radii: number[] = [
      this.dpadDiameter() * 0.65,
      this.actionDiameter() * 0.85,
      this.actionDiameter() * 0.85,
      this.menuDiameter() * 0.9,
      this.ctrlWidth() * 0.72
    ];

    let bestId: string = '';
    let bestDist: number = 99999;
    for (let i = 0; i < ids.length; i++) {
      const cx: number = xs[i] * this.canvasW;
      const cy: number = ys[i] * this.canvasH;
      const dx: number = tx - cx;
      const dy: number = ty - cy;
      const dist: number = Math.sqrt(dx * dx + dy * dy);
      if (dist <= radii[i] && dist < bestDist) {
        bestDist = dist;
        bestId = ids[i];
      }
    }
    return bestId;
  }

  private updateDraggedPosition(tx: number, ty: number): void {
    if (this.draggingId.length === 0 || this.canvasW <= 1 || this.canvasH <= 1) {
      return;
    }
    const nx: number = clampNorm(tx / this.canvasW, 0.08, 0.92);
    const ny: number = clampNorm(ty / this.canvasH, 0.14, 0.86);
    if (this.draggingId === 'dpad') {
      this.dpadX = nx;
      this.dpadY = ny;
    } else if (this.draggingId === 'btnA') {
      this.btnAX = nx;
      this.btnAY = ny;
    } else if (this.draggingId === 'btnB') {
      this.btnBX = nx;
      this.btnBY = ny;
    } else if (this.draggingId === 'btnMenu') {
      this.btnMenuX = nx;
      this.btnMenuY = ny;
    } else if (this.draggingId === 'btnCtrl') {
      this.btnCtrlX = nx;
      this.btnCtrlY = ny;
    }
    this.statusHint = '正在调整 ' + this.labelForControl(this.draggingId) +
      ' · X: ' + Math.round(nx * 100).toString() + '%  Y: ' + Math.round(ny * 100).toString() + '%';
  }

  private handleCanvasTouch(event: TouchEvent): void {
    if (event.touches.length === 0) {
      if (this.draggingId.length > 0) {
        saveGamepadLayout(this.gameKey, this.currentLayoutConfig());
        this.statusHint = '布局已自动保存';
        this.draggingId = '';
      }
      return;
    }
    const touch: TouchObject = event.touches[0];
    if (event.type === TouchType.Down) {
      const hit: string = this.hitTestControl(touch.x, touch.y);
      this.draggingId = hit;
      if (hit.length > 0) {
        this.updateDraggedPosition(touch.x, touch.y);
      }
    } else if (event.type === TouchType.Move) {
      if (this.draggingId.length > 0) {
        this.updateDraggedPosition(touch.x, touch.y);
      }
    } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
      if (this.draggingId.length > 0) {
        saveGamepadLayout(this.gameKey, this.currentLayoutConfig());
        this.statusHint = '布局已自动保存';
        this.draggingId = '';
      }
    }
  }

  private handleResetDefaultLayout(): void {
    const def: GamepadLayoutConfig = createDefaultGamepadLayout();
    this.dpadX = def.dpad.x;
    this.dpadY = def.dpad.y;
    this.btnAX = def.btnA.x;
    this.btnAY = def.btnA.y;
    this.btnBX = def.btnB.x;
    this.btnBY = def.btnB.y;
    this.btnMenuX = def.btnMenu.x;
    this.btnMenuY = def.btnMenu.y;
    this.btnCtrlX = def.btnCtrl.x;
    this.btnCtrlY = def.btnCtrl.y;
    saveGamepadLayout(this.gameKey, def);
    this.onUpdateOpacity(72);
    this.onUpdateScale(100);
    this.statusHint = '已恢复默认布局与尺寸';
    promptAction.showToast({ message: '已恢复默认手柄布局' });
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

        Text('手柄设置')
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
          // Card 1: Enable Virtual Gamepad Toggle
          Column() {
            ToggleRowItem({
              iconRes: $r('app.media.ic_gamepad'),
              accentHex: this.resolvedAccent(),
              rowTitle: '启用虚拟手柄',
              rowSubtitle: (this.gameTitle.length > 0 ? this.gameTitle + ' · ' : '') + '在横屏游戏画面叠加虚拟摇杆与快捷键',
              isChecked: this.gamepadEnabled,
              palette: this.palette,
              onToggleChange: (checked: boolean) => {
                this.onToggleEnabled(checked);
              }
            })
          }
          .width('100%')
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .linearGradient({
            direction: GradientDirection.Right,
            colors: [
              [accentCardWashStart(this.resolvedAccent(), this.palette.isDark), 0.0],
              [withAlphaHex(this.resolvedAccent(), 0), 0.55],
              [withAlphaHex(this.resolvedAccent(), 0), 1.0]
            ]
          })
          .border({ width: 1, color: this.palette.cardBorder })
          .clip(true)

          // Card 2: Opacity & Scale Sliders
          SectionHeader({
            headerTitle: '透明度与缩放',
            accentHex: this.resolvedAccent(),
            topSpacing: 4,
            palette: this.palette
          })

          Column() {
            // Opacity Slider (20%~100%)
            Column({ space: 6 }) {
              Row() {
                Text('按键不透明度')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.padOpacity.toString() + '%')
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.padOpacity,
                min: 20,
                max: 100,
                step: 2,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  this.onUpdateOpacity(Math.round(val));
                })
            }
            .width('100%')
            .padding(16)

            CardDivider({ palette: this.palette, insetHorizontal: 16 })

            // Scale Slider (70%~140%)
            Column({ space: 6 }) {
              Row() {
                Text('按键缩放大小')
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .layoutWeight(1)
                Text(this.padScale.toString() + '%')
                  .fontSize(14)
                  .fontWeight(FontWeight.Bold)
                  .fontFamily('monospace')
                  .fontColor(this.tunedAccent())
              }
              .width('100%')

              Slider({
                value: this.padScale,
                min: 70,
                max: 140,
                step: 5,
                style: SliderStyle.OutSet
              })
                .selectedColor(this.tunedAccent())
                .trackColor(this.palette.surfaceVariant)
                .blockColor('#FFFFFF')
                .onChange((val: number, _mode: SliderChangeMode) => {
                  this.onUpdateScale(Math.round(val));
                })
            }
            .width('100%')
            .padding(16)
          }
          .width('100%')
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })

          // Card 3: Interactive Landscape Drag-and-Drop Preview Canvas
          SectionHeader({
            headerTitle: '按键布局编辑器 (横屏预览)',
            accentHex: this.resolvedAccent(),
            topSpacing: 6,
            palette: this.palette
          })

          Column({ space: 12 }) {
            Row({ space: 8 }) {
              Text(this.statusHint)
                .fontSize(12.5)
                .fontColor(this.palette.textSecondary)
                .layoutWeight(1)
                .maxLines(1)
                .textOverflow({ overflow: TextOverflow.Ellipsis })

              StatusChip({
                label: '16:9 横屏',
                customAccentHex: this.resolvedAccent(),
                palette: this.palette,
                chipFontSize: 11
              })
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            // Interactive Landscape Canvas
            Stack() {
              // Subtle center guidelines
              Column()
                .width(1)
                .height('100%')
                .backgroundColor('#1AFFFFFF')
                .position({ x: this.canvasW * 0.5, y: 0 })
                .hitTestBehavior(HitTestMode.None)

              Row()
                .width('100%')
                .height(1)
                .backgroundColor('#1AFFFFFF')
                .position({ x: 0, y: this.canvasH * 0.5 })
                .hitTestBehavior(HitTestMode.None)

              // Safe-area caption
              Text('游戏画面预览区 · 按住按钮拖拽')
                .fontSize(11)
                .fontColor('#66FFFFFF')
                .position({ x: 10, y: 8 })
                .hitTestBehavior(HitTestMode.None)

              // 1. Draggable D-Pad
              Stack({ alignContent: Alignment.Center }) {
                Text('▲')
                  .fontSize(9)
                  .fontColor('#DCE3F2')
                  .position({ x: this.dpadDiameter() * 0.5 - 5, y: 4 })
                Text('▼')
                  .fontSize(9)
                  .fontColor('#DCE3F2')
                  .position({ x: this.dpadDiameter() * 0.5 - 5, y: this.dpadDiameter() - 15 })
                Text('◀')
                  .fontSize(9)
                  .fontColor('#DCE3F2')
                  .position({ x: 5, y: this.dpadDiameter() * 0.5 - 6 })
                Text('▶')
                  .fontSize(9)
                  .fontColor('#DCE3F2')
                  .position({ x: this.dpadDiameter() - 15, y: this.dpadDiameter() * 0.5 - 6 })
                Column()
                  .width(12)
                  .height(12)
                  .borderRadius(6)
                  .backgroundColor('#4DFFFFFF')
              }
              .width(this.dpadDiameter())
              .height(this.dpadDiameter())
              .borderRadius(this.dpadDiameter() / 2)
              .backgroundColor(this.draggingId === 'dpad' ? withAlphaHex(this.darkCanvasAccent(), 0x80) : '#66181F2E')
              .border({
                width: this.draggingId === 'dpad' ? 2 : 1.5,
                color: this.draggingId === 'dpad' ? this.darkCanvasAccent() : '#66FFFFFF'
              })
              .opacity(this.alphaFactor())
              .position({
                x: this.dpadX * this.canvasW - this.dpadDiameter() * 0.5,
                y: this.dpadY * this.canvasH - this.dpadDiameter() * 0.5
              })
              .hitTestBehavior(HitTestMode.None)

              // 2. Draggable A Button
              Stack({ alignContent: Alignment.Center }) {
                Text('A')
                  .fontSize(13)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(contrastOnColor(this.darkCanvasAccent()))
              }
              .width(this.actionDiameter())
              .height(this.actionDiameter())
              .borderRadius(this.actionDiameter() / 2)
              .backgroundColor(this.darkCanvasAccent())
              .border({
                width: this.draggingId === 'btnA' ? 2.5 : 1.5,
                color: '#CCFFFFFF'
              })
              .opacity(this.alphaFactor())
              .position({
                x: this.btnAX * this.canvasW - this.actionDiameter() * 0.5,
                y: this.btnAY * this.canvasH - this.actionDiameter() * 0.5
              })
              .hitTestBehavior(HitTestMode.None)

              // 3. Draggable B Button
              Stack({ alignContent: Alignment.Center }) {
                Text('B')
                  .fontSize(13)
                  .fontWeight(FontWeight.Bold)
                  .fontColor('#FFFFFF')
              }
              .width(this.actionDiameter())
              .height(this.actionDiameter())
              .borderRadius(this.actionDiameter() / 2)
              .backgroundColor(this.draggingId === 'btnB' ? '#CCBF2B23' : '#80232B3D')
              .border({
                width: this.draggingId === 'btnB' ? 2 : 1.5,
                color: this.draggingId === 'btnB' ? '#FFFFFF' : '#7AFFFFFF'
              })
              .opacity(this.alphaFactor())
              .position({
                x: this.btnBX * this.canvasW - this.actionDiameter() * 0.5,
                y: this.btnBY * this.canvasH - this.actionDiameter() * 0.5
              })
              .hitTestBehavior(HitTestMode.None)

              // 4. Draggable Menu Button
              Stack({ alignContent: Alignment.Center }) {
                Text('MENU')
                  .fontSize(8.5)
                  .fontWeight(FontWeight.Bold)
                  .fontColor('#FFFFFF')
              }
              .width(this.menuDiameter())
              .height(this.menuDiameter())
              .borderRadius(this.menuDiameter() / 2)
              .backgroundColor(this.draggingId === 'btnMenu' ? withAlphaHex(this.darkCanvasAccent(), 0xB0) : '#801F2738')
              .border({
                width: this.draggingId === 'btnMenu' ? 2 : 1.2,
                color: this.draggingId === 'btnMenu' ? '#FFFFFF' : '#66FFFFFF'
              })
              .opacity(this.alphaFactor())
              .position({
                x: this.btnMenuX * this.canvasW - this.menuDiameter() * 0.5,
                y: this.btnMenuY * this.canvasH - this.menuDiameter() * 0.5
              })
              .hitTestBehavior(HitTestMode.None)

              // 5. Draggable Ctrl Button
              Stack({ alignContent: Alignment.Center }) {
                Text('CTRL')
                  .fontSize(9.5)
                  .fontWeight(FontWeight.Bold)
                  .fontColor('#FFFFFF')
              }
              .width(this.ctrlWidth())
              .height(this.ctrlHeight())
              .borderRadius(this.ctrlHeight() / 2)
              .backgroundColor(this.draggingId === 'btnCtrl' ? this.darkCanvasAccent() : '#801F2738')
              .border({
                width: this.draggingId === 'btnCtrl' ? 2 : 1.2,
                color: this.draggingId === 'btnCtrl' ? '#FFFFFF' : '#66FFFFFF'
              })
              .opacity(this.alphaFactor())
              .position({
                x: this.btnCtrlX * this.canvasW - this.ctrlWidth() * 0.5,
                y: this.btnCtrlY * this.canvasH - this.ctrlHeight() * 0.5
              })
              .hitTestBehavior(HitTestMode.None)
            }
            .width('100%')
            .height(196)
            .borderRadius(16)
            .backgroundColor('#121622')
            .border({ width: 1, color: this.palette.cardBorder })
            .clip(true)
            .onAreaChange((_oldVal: Area, newVal: Area) => {
              if (typeof newVal.width === 'number' && newVal.width > 0) {
                this.canvasW = newVal.width;
              }
              if (typeof newVal.height === 'number' && newVal.height > 0) {
                this.canvasH = newVal.height;
              }
            })
            .onTouch((event: TouchEvent) => {
              this.handleCanvasTouch(event);
            })

            Button('恢复默认布局')
              .width('100%')
              .height(44)
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.tunedAccent())
              .backgroundColor(tonalButtonBg(this.resolvedAccent(), this.palette))
              .borderRadius(14)
              .onClick(() => {
                this.handleResetDefaultLayout();
              })
          }
          .width('100%')
          .padding(16)
          .borderRadius(20)
          .backgroundColor(this.palette.surface)
          .border({ width: 1, color: this.palette.cardBorder })
        }
        .padding({ left: 16, right: 16, top: 6, bottom: 28 })
        .width('100%')
      }
      .layoutWeight(1)
      .width('100%')
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette.background)
  }
}
