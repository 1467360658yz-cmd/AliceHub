import { fileIo as fs } from '@kit.CoreFileKit';
import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import { StatusChip } from '../components/AndroidUiKit';
import {
  accentOnSurface,
  ChipTone,
  contrastOnColor,
  resolveActivePalette,
  ThemePalette,
  tonalButtonBg
} from '../model/Theme';
import { upscalerLabel, UpscalerMode } from '../model/Types';
import { QuickSavePanel } from './QuickSavePanel';
import { AudioMixerPanel, AudioMixerSnapshot, MUTE_MASTER, MUTE_BGM, MUTE_SE, MUTE_VOICE } from './AudioMixerPanel';
import { DisplaySettingsPanel, DisplaySettingsSnapshot } from './DisplaySettingsPanel';
import { ModifierPanel } from './ModifierPanel';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubInGameOverlay';

const ORB_SIZE: number = 40;
const ORB_WRAPPER_W: number = 48;
const ORB_WRAPPER_H: number = 48;
const ORB_MARGIN: number = 8;
const SPEED_MIN_PCT: number = 50;
const SPEED_MAX_PCT: number = 500;
const SDL_SCANCODE_LCTRL: number = 224;

export type OverlayPage = 'menu' | 'speed' | 'quicksave' | 'audio' | 'display' | 'modifier';

const SPEED_PRESETS: number[][] = [[100, 150, 200], [300, 400, 500]];

function formatCompactSpeed(pct: number): string {
  const clamped: number = Math.max(SPEED_MIN_PCT, Math.min(SPEED_MAX_PCT, Math.round(pct)));
  if (clamped % 100 === 0) {
    return `${Math.round(clamped / 100)}x`;
  }
  if (clamped % 10 === 0) {
    return `${(clamped / 100.0).toFixed(1)}x`;
  }
  return `${(clamped / 100.0).toFixed(2)}x`;
}

function formatFullSpeed(pct: number): string {
  const clamped: number = Math.max(SPEED_MIN_PCT, Math.min(SPEED_MAX_PCT, Math.round(pct)));
  if (clamped % 10 === 0) {
    return `${(clamped / 100.0).toFixed(1)}x`;
  }
  return `${(clamped / 100.0).toFixed(2)}x`;
}

@Component
export struct InGameOverlay {
  @StorageProp('alicehub_color_mode') colorMode: number = 0;
  @StorageProp('alicehub_theme_mode') themeMode: string = 'auto';
  @StorageProp('alicehub_color_palette') colorPalette: string = 'indigo';
  @StorageProp('alicehub_custom_palette_color') customPaletteColor: string = '#D84374';
  @Prop gameId: string = '';
  @Prop gameTitle: string = 'AliceHub';
  @Prop engine: string = 'xsystem4';
  @Prop filesDir: string = '';
  @Prop accentColor: string = '#E14B86';
  @Prop showModifierEntry: boolean = true;
  @Prop showFloatingOrb: boolean = true;
  @Prop keepScreenOn: boolean = true;
  @Prop @Watch('onSafeAreaChanged') safeTopVp: number = 0;
  @Prop @Watch('onSafeAreaChanged') safeRightVp: number = 0;
  @Prop @Watch('onSafeAreaChanged') safeBottomVp: number = 0;
  @Prop @Watch('onSafeAreaChanged') safeLeftVp: number = 0;

  @Link panelExpanded: boolean;
  @Link showGamepad: boolean;
  @Link ctrlSkipActive: boolean;
  @Link gameSpeedPct: number;
  @Link upscalerMode: string;
  @Link upscalerStrength: number;
  @Link upscalerVibrance: number;
  @Link upscalerGamma: number;
  @Link fontScale: number;
  @Link mixerMaster: number;
  @Link mixerBgm: number;
  @Link mixerSe: number;
  @Link mixerVoice: number;
  @Link mixerMuteMask: number;
  @Link showExitConfirm: boolean;

  onFloatingOrbChanged: (enabled: boolean) => void = (_enabled: boolean) => {};
  onRequestExit: () => void = () => {};
  onKeepScreenOnChanged: (enabled: boolean) => void = (_enabled: boolean) => {};

  @Link @Watch('onOverlayPageChanged') overlayPage: OverlayPage;
  @State private previewSpeedPct: number = 100;
  private previewActive: boolean = false;
  @State orbX: number = 8;
  @State orbY: number = 12;
  @State viewportW: number = 800;
  @State viewportH: number = 400;
  @State isDraggingOrb: boolean = false;

  private dragStartX: number = 8;
  private dragStartY: number = 12;
  private isTakingScreenshot: boolean = false;
  private isDisposed: boolean = false;

  aboutToDisappear(): void {
    this.isDisposed = true;
  }

  private isToolPage(): boolean {
    return this.overlayPage !== 'menu' && this.overlayPage !== 'speed';
  }

  private palette(): ThemePalette {
    return resolveActivePalette(this.colorMode, this.themeMode, this.colorPalette, this.customPaletteColor);
  }

  private dialogAccent(): string {
    return accentOnSurface(this.accentColor, this.palette());
  }

  private accentInk(): string {
    return contrastOnColor(this.accentColor);
  }

  private onSafeAreaChanged(): void {
    this.clampOrbPosition();
  }

  private minOrbX(): number {
    return Math.max(ORB_MARGIN, this.safeLeftVp + 8);
  }

  private maxOrbX(): number {
    const rightMargin: number = Math.max(ORB_MARGIN, this.safeRightVp + 8);
    return Math.max(this.minOrbX(), this.viewportW - ORB_WRAPPER_W - rightMargin);
  }

  private minOrbY(): number {
    return Math.max(ORB_MARGIN, this.safeTopVp + 8);
  }

  private maxOrbY(): number {
    const bottomMargin: number = Math.max(ORB_MARGIN, this.safeBottomVp + 8);
    return Math.max(this.minOrbY(), this.viewportH - ORB_WRAPPER_H - bottomMargin);
  }

  private clampOrbPosition(): void {
    this.orbX = Math.max(this.minOrbX(), Math.min(this.maxOrbX(), this.orbX));
    this.orbY = Math.max(this.minOrbY(), Math.min(this.maxOrbY(), this.orbY));
  }

  private showToast(message: string): void {
    try {
      promptAction.showToast({ message: message, duration: 2200 });
    } catch (_err) {
      // Ignore
    }
  }

  private engineBadgeLabel(): string {
    if (this.engine === 'xsystem35') {
      return 'System 3.5';
    }
    if (this.engine === 'system3') {
      return 'System 1-3';
    }
    return 'System 4';
  }

  private engineBadgeTone(): ChipTone {
    if (this.engine === 'xsystem35') {
      return 'success';
    }
    if (this.engine === 'system3') {
      return 'warning';
    }
    return 'info';
  }

  private onOverlayPageChanged(): void {
    if (this.overlayPage === 'speed') {
      this.previewSpeedPct = this.gameSpeedPct;
    } else if (this.previewActive) {
      // Cancel, tapping the scrim and system back all leave the committed speed intact.
      this.previewActive = false;
      this.setEngineSpeed(this.gameSpeedPct);
    }
  }

  private closeMenu(): void {
    this.overlayPage = 'menu';
    this.panelExpanded = false;
  }

  private previewSpeed(pct: number): void {
    this.previewSpeedPct = Math.max(SPEED_MIN_PCT, Math.min(SPEED_MAX_PCT, Math.round(pct / 5) * 5));
    this.previewActive = true;
    this.setEngineSpeed(this.previewSpeedPct);
  }

  private commitSpeed(pct: number): void {
    this.previewActive = false;
    this.gameSpeedPct = pct;
    this.setEngineSpeed(pct);
    this.closeMenu();
    this.showToast('游戏倍速已设为 ' + formatFullSpeed(pct));
  }

  private setEngineSpeed(pct: number): void {
    try {
      alicehub.setGameSpeed(pct);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setGameSpeed failed: %{public}s', msg);
    }
  }

  private mixerBadge(): string {
    if ((this.mixerMuteMask & MUTE_MASTER) !== 0 || this.mixerMaster === 0) {
      return '已静音';
    }
    const changes: string[] = [];
    if (this.mixerMaster !== 100) {
      changes.push(`主${this.mixerMaster}%`);
    }
    if ((this.mixerMuteMask & MUTE_BGM) !== 0) {
      changes.push('BGM静音');
    } else if (this.mixerBgm !== 100) {
      changes.push(`BGM ${this.mixerBgm}%`);
    }
    if ((this.mixerMuteMask & MUTE_SE) !== 0) {
      changes.push('SE静音');
    } else if (this.mixerSe !== 100) {
      changes.push(`SE ${this.mixerSe}%`);
    }
    if (this.engine === 'xsystem4') {
      if ((this.mixerMuteMask & MUTE_VOICE) !== 0) {
        changes.push('语音静音');
      } else if (this.mixerVoice !== 100) {
        changes.push(`语音${this.mixerVoice}%`);
      }
    }
    return changes.length === 0 ? '默认' : (changes.length === 1 ? changes[0] : '已调音');
  }

  private applyCtrlSkip(enabled: boolean): void {
    this.ctrlSkipActive = enabled;
    try {
      alicehub.setCtrlSkip(enabled);
      alicehub.sendKeyEvent(SDL_SCANCODE_LCTRL, enabled);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setCtrlSkip failed: %{public}s', msg);
    }
  }

  private sanitizeSegment(raw: string): string {
    let out: string = '';
    for (let i = 0; i < raw.length; i++) {
      const ch: string = raw.charAt(i);
      const code: number = ch.charCodeAt(0);
      const ok: boolean =
        (code >= 48 && code <= 57) ||
        (code >= 65 && code <= 90) ||
        (code >= 97 && code <= 122) ||
        ch === '_' || ch === '-';
      out += ok ? ch : '_';
    }
    return out.length > 0 ? out : 'capture';
  }

  private formatTimestampForFile(): string {
    const d: Date = new Date();
    const y: string = d.getFullYear().toString();
    const mon: string = (d.getMonth() + 1).toString().padStart(2, '0');
    const day: string = d.getDate().toString().padStart(2, '0');
    const h: string = d.getHours().toString().padStart(2, '0');
    const min: string = d.getMinutes().toString().padStart(2, '0');
    const sec: string = d.getSeconds().toString().padStart(2, '0');
    return `${y}${mon}${day}_${h}${min}${sec}`;
  }

  private async takeCleanScreenshot(): Promise<void> {
    if (this.isTakingScreenshot) {
      return;
    }
    this.isTakingScreenshot = true;
    const baseDir: string = this.filesDir.length > 0 ? this.filesDir : '/data/storage/el2/base/haps/entry/files';
    const shotDir: string = baseDir + '/screenshots';
    try {
      if (!fs.accessSync(shotDir)) {
        fs.mkdirSync(shotDir);
      }
    } catch (_err) {
      try {
        fs.mkdirSync(shotDir);
      } catch (_inner) {
        // Already exists
      }
    }
    const fileName: string = `${this.sanitizeSegment(this.gameId)}_${this.formatTimestampForFile()}.png`;
    const fullPath: string = `${shotDir}/${fileName}`;
    try {
      const ok: boolean = await alicehub.saveScreenshotAsync(fullPath);
      if (this.isDisposed) {
        return;
      }
      if (ok) {
        this.showToast(`截图已保存：screenshots/${fileName}`);
      } else {
        this.showToast('纯净截图失败（等待渲染帧就绪）');
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'saveScreenshotAsync failed: %{public}s', msg);
      if (!this.isDisposed) {
        this.showToast('截图调用异常');
      }
    } finally {
      this.isTakingScreenshot = false;
    }
  }

  @Builder
  private menuItem(label: string, action: () => void) {
    Button({ type: ButtonType.Normal }) {
      Text(label)
        .fontSize(16)
        .fontColor(this.palette().textPrimary)
        .maxLines(2)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .width('100%')
    }
    .width('100%')
    .height(48)
    .padding({ left: 24, right: 24 })
    .backgroundColor(Color.Transparent)
    .onClick(action)
  }

  @Builder
  private buildMainMenu() {
    Scroll() {
      Column() {
        if (this.engine !== 'system3') {
          this.menuItem('游戏倍速 · ' + formatFullSpeed(this.gameSpeedPct) + '…', () => {
            this.overlayPage = 'speed';
          })
          if (this.engine === 'xsystem4') {
            this.menuItem('即时存档…', () => { this.overlayPage = 'quicksave'; })
          }
          this.menuItem('独立混音器 · ' + this.mixerBadge() + '…', () => { this.overlayPage = 'audio'; })
        }
        if (this.showModifierEntry) {
          this.menuItem('修改器…', () => { this.overlayPage = 'modifier'; })
        }
        this.menuItem('画面超分 · ' + upscalerLabel(this.upscalerMode as UpscalerMode) + '…', () => {
          this.overlayPage = 'display';
        })
        this.menuItem('屏幕常亮 · ' + (this.keepScreenOn ? '开' : '关'), () => {
          this.onKeepScreenOnChanged(!this.keepScreenOn);
          this.closeMenu();
        })
        this.menuItem('一键纯净截图', () => {
          this.closeMenu();
          this.takeCleanScreenshot();
        })
        this.menuItem('Ctrl 剧情快进 · ' + (this.ctrlSkipActive ? '开' : '关'), () => {
          this.applyCtrlSkip(!this.ctrlSkipActive);
          this.closeMenu();
        })
        this.menuItem('虚拟手柄 · ' + (this.showGamepad ? '开' : '关'), () => {
          this.showGamepad = !this.showGamepad;
          if (!this.showGamepad) {
            try {
              alicehub.clearVirtualInputs();
            } catch (_e) {
              // The engine may have exited while the menu was open.
            }
          }
          this.closeMenu();
        })
        this.menuItem('快速关闭游戏…', () => { this.showExitConfirm = true; })
        this.menuItem(this.showFloatingOrb ? '隐藏悬浮图标' : '显示悬浮图标', () => {
          if (this.showFloatingOrb) {
            this.showToast('已隐藏悬浮图标，可用系统返回手势打开菜单');
          }
          this.onFloatingOrbChanged(!this.showFloatingOrb);
          this.closeMenu();
        })
      }
      .width('100%')
    }
    .align(Alignment.Top)
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }

  @Builder
  private buildSpeedDialog() {
    Scroll() {
      Column({ space: 8 }) {
        Text('仅对当前游戏生效 · 范围 0.5x~5.0x，默认 1.0x（不影响音频与触控）')
          .fontSize(13)
          .fontColor(this.palette().textSecondary)
          .width('100%')
        Row({ space: 8 }) {
          Text('当前倍速：' + formatFullSpeed(this.previewSpeedPct))
            .layoutWeight(1)
            .fontSize(16)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.palette().textPrimary)
          ForEach([-25, 25], (delta: number) => {
            Button(delta < 0 ? '-0.25x' : '+0.25x')
              .height(36)
              .constraintSize({ minWidth: 60 })
              .padding({ left: 8, right: 8 })
              .fontSize(13)
              .fontColor(this.dialogAccent())
              .backgroundColor(tonalButtonBg(this.accentColor, this.palette()))
              .onClick(() => this.previewSpeed(this.previewSpeedPct + delta))
          })
        }
        .width('100%')
        Slider({ value: this.previewSpeedPct, min: SPEED_MIN_PCT, max: SPEED_MAX_PCT, step: 5 })
          .blockColor(this.dialogAccent())
          .selectedColor(this.dialogAccent())
          .width('100%')
          .onChange((value: number) => this.previewSpeed(value))
        ForEach(SPEED_PRESETS, (row: number[]) => {
          Row({ space: 8 }) {
            ForEach(row, (pct: number) => {
              Button(formatFullSpeed(pct))
                .layoutWeight(1)
                .height(40)
                .fontSize(14)
                .fontColor(this.dialogAccent())
                .backgroundColor(tonalButtonBg(this.accentColor, this.palette()))
                .onClick(() => this.previewSpeed(pct))
            })
          }
          .width('100%')
        })
      }
      .width('100%')
      .padding({ left: 24, right: 24, top: 4, bottom: 8 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }

  private dialogTitle(): string {
    switch (this.overlayPage) {
      case 'speed': return '游戏倍速';
      case 'quicksave': return '即时存档';
      case 'audio': return '独立混音器';
      case 'display': return '画面超分与字体';
      case 'modifier': return '修改器';
      default: return this.gameTitle.length > 0 ? this.gameTitle : 'AliceHub';
    }
  }

  @Builder
  private dialogAction(label: string, action: () => void) {
    Button(label, { type: ButtonType.Capsule })
      .height(44)
      .constraintSize({ minWidth: 64 })
      .backgroundColor(Color.Transparent)
      .fontColor(this.dialogAccent())
      .fontSize(14)
      .padding({ left: 10, right: 10 })
      .onClick(action)
  }

  private dialogMargins(): Margin {
    return {
      left: Math.max(16, this.safeLeftVp + 12),
      right: Math.max(16, this.safeRightVp + 12),
      top: Math.max(14, this.safeTopVp + 8),
      bottom: Math.max(14, this.safeBottomVp + 10)
    };
  }

  @Builder
  private buildMenuDialog() {
    Stack({ alignContent: Alignment.Center }) {
      Column()
        .width('100%')
        .height('100%')
        .backgroundColor('#80000000')
        .onClick(() => this.closeMenu())

      Column() {
        Row({ space: 8 }) {
          if (this.isToolPage()) {
            Button({ type: ButtonType.Circle }) {
              Image($r('app.media.ic_arrow_back'))
                .width(24)
                .height(24)
                .fillColor(this.palette().textPrimary)
            }
            .width(48)
            .height(48)
            .padding(0)
            .accessibilityText('返回游戏菜单')
            .backgroundColor(Color.Transparent)
            .onClick(() => { this.overlayPage = 'menu'; })
          }
          Text(this.dialogTitle())
            .fontSize(20)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.palette().textPrimary)
            .maxLines(1)
            .textOverflow({ overflow: TextOverflow.Ellipsis })
            .layoutWeight(1)
          if (this.overlayPage === 'menu') {
            StatusChip({
              label: this.engineBadgeLabel(),
              tone: this.engineBadgeTone(),
              palette: this.palette(),
              showDot: true,
              chipFontSize: 11
            })
          } else if (this.overlayPage !== 'speed') {
            Button({ type: ButtonType.Circle }) {
              Image($r('app.media.ic_close'))
                .width(24)
                .height(24)
                .fillColor(this.palette().textSecondary)
            }
            .width(48)
            .height(48)
            .padding(0)
            .accessibilityText('关闭菜单')
            .backgroundColor(Color.Transparent)
            .onClick(() => this.closeMenu())
          }
        }
        .width('100%')
        .height(60)
        .padding({ left: this.isToolPage() ? 8 : 24, right: 16 })

        Column() {
          if (this.overlayPage === 'menu') {
            this.buildMainMenu()
          } else if (this.overlayPage === 'speed') {
            this.buildSpeedDialog()
          } else if (this.overlayPage === 'quicksave') {
            QuickSavePanel({
              palette: this.palette(),
              gameId: this.gameId,
              engine: this.engine,
              filesDir: this.filesDir,
              accentColor: this.accentColor,
              onLoaded: () => {
                this.closeMenu();
              }
            })
          } else if (this.overlayPage === 'audio') {
            AudioMixerPanel({
              palette: this.palette(),
              engine: this.engine,
              initialMaster: this.mixerMaster,
              initialBgm: this.mixerBgm,
              initialSe: this.mixerSe,
              initialVoice: this.mixerVoice,
              initialMuteMask: this.mixerMuteMask,
              accentColor: this.accentColor,
              onMixerChanged: (snap: AudioMixerSnapshot) => {
                this.mixerMaster = snap.master;
                this.mixerBgm = snap.bgm;
                this.mixerSe = snap.se;
                this.mixerVoice = snap.voice;
                this.mixerMuteMask = snap.muteMask;
              }
            })
          } else if (this.overlayPage === 'display') {
            DisplaySettingsPanel({
              palette: this.palette(),
              initialMode: this.upscalerMode,
              initialStrength: this.upscalerStrength,
              initialVibrance: this.upscalerVibrance,
              initialGamma: this.upscalerGamma,
              initialFontScale: this.fontScale,
              accentColor: this.accentColor,
              onDisplayChanged: (snap: DisplaySettingsSnapshot) => {
                this.upscalerMode = snap.upscalerMode;
                this.upscalerStrength = snap.upscalerStrength;
                this.upscalerVibrance = snap.upscalerVibrance;
                this.upscalerGamma = snap.upscalerGamma;
                this.fontScale = snap.fontScale;
              }
            })
          } else {
            ModifierPanel({
              palette: this.palette(),
              gameId: this.gameId,
              engine: this.engine,
              accentColor: this.accentColor
            })
          }
        }
        .width('100%')
        .layoutWeight(1)
        .padding({ left: this.isToolPage() ? 16 : 0, right: this.isToolPage() ? 16 : 0 })

        if (!this.isToolPage()) {
          Row() {
            if (this.overlayPage === 'speed') {
              this.dialogAction('恢复默认 1.0x', () => this.commitSpeed(100))
            }
            Blank()
            this.dialogAction('取消', () => this.closeMenu())
            if (this.overlayPage === 'speed') {
              this.dialogAction('确定', () => this.commitSpeed(this.previewSpeedPct))
            }
          }
          .width('100%')
          .height(56)
          .padding({ left: 8, right: 8 })
        }
      }
      .width(this.overlayPage === 'menu' ? 400 : 480)
      .height(this.dialogHeight())
      .constraintSize({
        maxWidth: Math.max(1, this.viewportW - Number(this.dialogMargins().left) - Number(this.dialogMargins().right)),
        maxHeight: Math.max(1, this.viewportH - Number(this.dialogMargins().top) - Number(this.dialogMargins().bottom))
      })
      .backgroundColor(this.palette().surfaceDialog)
      .borderRadius(24)
      .clip(true)
      .margin(this.dialogMargins())
    }
    .width('100%')
    .height('100%')
  }

  private dialogHeight(): number {
    if (this.overlayPage === 'menu') {
      const engineRows: number = this.engine === 'system3' ? 0 : (this.engine === 'xsystem4' ? 3 : 2);
      const rows: number = 7 + engineRows + (this.showModifierEntry ? 1 : 0);
      return 60 + rows * 48 + 56;
    }
    return this.overlayPage === 'speed' ? 384 : 640;
  }

  @Builder
  private buildExitConfirmModal(): void {
    Stack({ alignContent: Alignment.Center }) {
      Column()
        .width('100%')
        .height('100%')
        .backgroundColor('#80000000')
        .onClick(() => { this.showExitConfirm = false; })
      Column({ space: 16 }) {
        Text('关闭游戏')
          .fontSize(20)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.palette().textPrimary)
        Text('要关闭当前游戏吗？\n※未保存的数据将丢失')
          .fontSize(16)
          .fontColor(this.palette().textSecondary)
          .lineHeight(24)
        Row() {
          Blank()
          this.dialogAction('取消', () => { this.showExitConfirm = false; })
          this.dialogAction('确定', () => {
            this.showExitConfirm = false;
            this.closeMenu();
            this.onRequestExit();
          })
        }
        .width('100%')
      }
      .width(360)
      .constraintSize({ maxWidth: '90%' })
      .alignItems(HorizontalAlign.Start)
      .padding({ left: 24, right: 16, top: 24, bottom: 8 })
      .backgroundColor(this.palette().surfaceDialog)
      .borderRadius(24)
    }
    .width('100%')
    .height('100%')
  }

  build() {
    Stack() {
      // Android FloatingModifierOverlay-aligned draggable orb + speed pill badge
      if (!this.panelExpanded && this.showFloatingOrb) {
        Stack({ alignContent: Alignment.Top }) {
          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_launcher'))
              .width(28)
              .height(28)
              .objectFit(ImageFit.Contain)
          }
          .width(ORB_SIZE)
          .height(ORB_SIZE)
          .borderRadius(ORB_SIZE * 0.5)
          .backgroundColor('#88000000')
          .border({ width: 1, color: '#55FFFFFF' })

          // Compact game-accent speed pill badge when gameSpeedPct !== 100
          if (this.engine !== 'system3' && this.gameSpeedPct !== 100) {
            Text(formatCompactSpeed(this.gameSpeedPct))
              .fontSize(9.5)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.accentInk())
              .backgroundColor(this.accentColor)
              .padding({ left: 5, right: 5, top: 1, bottom: 1 })
              .borderRadius(8)
              .border({ width: 1, color: '#AA000000' })
              .margin({ top: 30 })
          }
        }
        .width(ORB_WRAPPER_W)
        .height(ORB_WRAPPER_H)
        .opacity(this.isDraggingOrb ? 1.0 : 0.8)
        .accessibilityText('悬浮窗修改器')
        .position({ x: this.orbX, y: this.orbY })
        .onClick(() => {
          if (!this.isDraggingOrb) {
            this.panelExpanded = true;
          }
        })
        .gesture(
          PanGesture({ fingers: 1, direction: PanDirection.All, distance: 4 })
            .onActionStart(() => {
              this.isDraggingOrb = true;
              this.dragStartX = this.orbX;
              this.dragStartY = this.orbY;
            })
            .onActionUpdate((event: GestureEvent) => {
              this.orbX = Math.max(this.minOrbX(), Math.min(this.maxOrbX(), this.dragStartX + event.offsetX));
              this.orbY = Math.max(this.minOrbY(), Math.min(this.maxOrbY(), this.dragStartY + event.offsetY));
            })
            .onActionEnd(() => {
              this.clampOrbPosition();
              this.isDraggingOrb = false;
            })
            .onActionCancel(() => {
              this.clampOrbPosition();
              this.isDraggingOrb = false;
            })
        )
      }

      if (this.panelExpanded && !this.showExitConfirm) {
        this.buildMenuDialog();
      }

      if (this.showExitConfirm) {
        this.buildExitConfirmModal();
      }
    }
    .width('100%')
    .height('100%')
    .hitTestBehavior(this.panelExpanded || this.showExitConfirm ? HitTestMode.Default : HitTestMode.Transparent)
    .onAreaChange((_oldArea: Area, newArea: Area) => {
      const w: number = Number(newArea.width);
      const h: number = Number(newArea.height);
      if (w > 0 && h > 0) {
        this.viewportW = w;
        this.viewportH = h;
        this.clampOrbPosition();
      }
    })
  }
}
