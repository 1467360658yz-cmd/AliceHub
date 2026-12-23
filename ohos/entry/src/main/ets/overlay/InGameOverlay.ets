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
import { SettingsService } from '../services/SettingsService';
import { QuickSavePanel } from './QuickSavePanel';
import { AudioMixerPanel, AudioMixerSnapshot, MUTE_MASTER, MUTE_BGM, MUTE_SE, MUTE_VOICE } from './AudioMixerPanel';
import { DisplaySettingsPanel, DisplaySettingsSnapshot } from './DisplaySettingsPanel';
import { ModifierPanel } from './ModifierPanel';
import { GameStorageService } from '../services/GameStorageService';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubInGameOverlay';

const ORB_SIZE: number = 40;
const ORB_WRAPPER_W: number = 48;
const ORB_WRAPPER_H: number = 48;
const ORB_MARGIN: number = 8;
const MENU_ROW_HEIGHT: number = 48;
const SPEED_MIN_PCT: number = 50;
const SPEED_MAX_PCT: number = 500;
const SDL_SCANCODE_LCTRL: number = 224;

export type OverlayPage = 'menu' | 'speed' | 'quicksave' | 'audio' | 'display' | 'modifier';

const SPEED_PRESETS: number[][] = [[100, 150, 200], [300, 400, 500]];

function mergeMenuOrderIds(previousSaved: string[], visibleOrder: string[]): string[] {
  const visibleSet: Set<string> = new Set<string>(visibleOrder);
  const out: string[] = [];
  const emitted: Set<string> = new Set<string>();
  let visibleCursor: number = 0;

  for (let i = 0; i < previousSaved.length; i++) {
    const id: string = previousSaved[i];
    if (visibleSet.has(id)) {
      while (visibleCursor < visibleOrder.length && emitted.has(visibleOrder[visibleCursor])) {
        visibleCursor += 1;
      }
      if (visibleCursor < visibleOrder.length) {
        const nextId: string = visibleOrder[visibleCursor];
        out.push(nextId);
        emitted.add(nextId);
        visibleCursor += 1;
      }
    } else if (!emitted.has(id)) {
      out.push(id);
      emitted.add(id);
    }
  }
  while (visibleCursor < visibleOrder.length) {
    const nextId: string = visibleOrder[visibleCursor];
    if (!emitted.has(nextId)) {
      out.push(nextId);
      emitted.add(nextId);
    }
    visibleCursor += 1;
  }
  return out;
}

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

  @Link @Watch('onPanelExpandedChanged') panelExpanded: boolean;
  @Link showGamepad: boolean;
  @Link ctrlSkipActive: boolean;
  @Link gameSpeedPct: number;
  @Link upscalerMode: string;
  @Link upscalerStrength: number;
  @Link upscalerVibrance: number;
  @Link upscalerGamma: number;
  @Link fontScale: number;
  @Link letterSpacingPercent: number;
  @Link lineSpacingPercent: number;
  @Link overflowGuard: boolean;
  @Link mixerMaster: number;
  @Link mixerBgm: number;
  @Link mixerSe: number;
  @Link mixerVoice: number;
  @Link mixerMuteMask: number;
  @Link showExitConfirm: boolean;
  @Link showRestartConfirm: boolean;
  @Link @Watch('onReorderingMenuChanged') isReorderingMenu: boolean;

  onFloatingOrbChanged: (enabled: boolean) => void = (_enabled: boolean) => {};
  onRequestExit: () => void = () => {};
  onKeepScreenOnChanged: (enabled: boolean) => void = (_enabled: boolean) => {};

  @Link @Watch('onOverlayPageChanged') overlayPage: OverlayPage;
  @State private previewSpeedPct: number = 100;
  private previewActive: boolean = false;
  @State private menuOrder: string[] = [];
  @State private draggingMenuId: string = '';
  @State orbX: number = 8;
  @State orbY: number = 12;
  @State viewportW: number = 800;
  @State viewportH: number = 400;
  @State isDraggingOrb: boolean = false;

  private dragStartX: number = 8;
  private dragStartY: number = 12;
  private menuDragLastOffsetY: number = 0;
  private menuDragAccumY: number = 0;
  private reorderHintShown: boolean = false;
  private isTakingScreenshot: boolean = false;
  private isDisposed: boolean = false;

  aboutToAppear(): void {
    this.menuOrder = SettingsService.getInstance().getFloatingMenuOrder();
  }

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
      return 'engineS35';
    }
    if (this.engine === 'system3') {
      return 'engineS13';
    }
    return 'engineS4';
  }

  private onReorderingMenuChanged(): void {
    if (!this.isReorderingMenu) {
      this.endReorderDrag();
    }
  }

  private onPanelExpandedChanged(): void {
    if (this.panelExpanded) {
      this.menuOrder = SettingsService.getInstance().getFloatingMenuOrder();
    } else {
      this.isReorderingMenu = false;
      this.draggingMenuId = '';
      this.menuDragLastOffsetY = 0;
      this.menuDragAccumY = 0;
    }
  }

  private onOverlayPageChanged(): void {
    if (this.overlayPage !== 'menu') {
      this.isReorderingMenu = false;
      this.draggingMenuId = '';
    }
    if (this.overlayPage === 'speed') {
      this.previewSpeedPct = this.gameSpeedPct;
    } else if (this.previewActive) {
      // Cancel, tapping the scrim and system back all leave the committed speed intact.
      this.previewActive = false;
      this.setEngineSpeed(this.gameSpeedPct);
    }
  }

  private closeMenu(): void {
    this.isReorderingMenu = false;
    this.draggingMenuId = '';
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
    let shotDir: string = baseDir + '/screenshots';
    try {
      shotDir = GameStorageService.getInstance().getScreenshotsDir(baseDir);
    } catch (_dirErr) {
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
    }
    const fileName: string = `${this.sanitizeSegment(this.gameId)}_${this.formatTimestampForFile()}.png`;
    const fullPath: string = `${shotDir}/${fileName}`;
    try {
      const ok: boolean = await alicehub.saveScreenshotAsync(fullPath);
      if (this.isDisposed) {
        return;
      }
      if (ok) {
        const isPublicShot: boolean = shotDir.indexOf('/Download/') >= 0;
        this.showToast(isPublicShot
          ? `截图已保存：Download/screenshots/${fileName}`
          : `截图已保存：screenshots/${fileName}`);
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

  private defaultMenuIds(): string[] {
    const ids: string[] = [];
    if (this.engine !== 'system3') {
      ids.push('speed');
      if (this.engine === 'xsystem4') {
        ids.push('quicksave');
        ids.push('restart');
      }
      ids.push('audio');
    }
    if (this.showModifierEntry) {
      ids.push('modifier');
    }
    if (this.engine === 'xsystem35') {
      ids.push('restart');
    }
    ids.push('close');
    ids.push('display');
    ids.push('keep_screen_on');
    ids.push('screenshot');
    ids.push('ctrl_skip');
    ids.push('gamepad');
    ids.push('hide_orb');
    return ids;
  }

  private orderedMenuIds(): string[] {
    const defaults: string[] = this.defaultMenuIds();
    if (this.menuOrder.length === 0) {
      return defaults;
    }
    const available: Set<string> = new Set<string>(defaults);
    const out: string[] = [];
    const seen: Set<string> = new Set<string>();
    for (let i = 0; i < this.menuOrder.length; i++) {
      const id: string = this.menuOrder[i];
      if (available.has(id) && !seen.has(id)) {
        out.push(id);
        seen.add(id);
      }
    }
    for (let i = 0; i < defaults.length; i++) {
      const id: string = defaults[i];
      if (!seen.has(id)) {
        out.push(id);
        seen.add(id);
      }
    }
    return out;
  }

  private menuLabel(id: string): string {
    switch (id) {
      case 'speed':
        return '游戏倍速 · ' + formatFullSpeed(this.gameSpeedPct) + '…';
      case 'quicksave':
        return '即时存档…';
      case 'audio':
        return '独立混音器 · ' + this.mixerBadge() + '…';
      case 'modifier':
        return '修改器…';
      case 'restart':
        return '快速重启游戏…';
      case 'close':
        return '快速关闭游戏…';
      case 'display':
        return '画面超分 · ' + upscalerLabel(this.upscalerMode as UpscalerMode) + '…';
      case 'keep_screen_on':
        return '屏幕常亮 · ' + (this.keepScreenOn ? '开' : '关');
      case 'screenshot':
        return '一键纯净截图';
      case 'ctrl_skip':
        return 'Ctrl 剧情快进 · ' + (this.ctrlSkipActive ? '开' : '关');
      case 'gamepad':
        return '虚拟手柄 · ' + (this.showGamepad ? '开' : '关');
      case 'hide_orb':
        return this.showFloatingOrb ? '隐藏悬浮图标' : '显示悬浮图标';
      default:
        return id;
    }
  }

  private executeMenuAction(id: string): void {
    switch (id) {
      case 'speed':
        this.overlayPage = 'speed';
        break;
      case 'quicksave':
        this.overlayPage = 'quicksave';
        break;
      case 'audio':
        this.overlayPage = 'audio';
        break;
      case 'modifier':
        this.overlayPage = 'modifier';
        break;
      case 'restart':
        this.showRestartConfirm = true;
        break;
      case 'close':
        this.showExitConfirm = true;
        break;
      case 'display':
        this.overlayPage = 'display';
        break;
      case 'keep_screen_on':
        this.onKeepScreenOnChanged(!this.keepScreenOn);
        this.closeMenu();
        break;
      case 'screenshot':
        this.closeMenu();
        this.takeCleanScreenshot();
        break;
      case 'ctrl_skip':
        this.applyCtrlSkip(!this.ctrlSkipActive);
        this.closeMenu();
        break;
      case 'gamepad':
        this.showGamepad = !this.showGamepad;
        if (!this.showGamepad) {
          try {
            alicehub.clearVirtualInputs();
          } catch (_e) {
            // The engine may have exited while the menu was open.
          }
        }
        this.closeMenu();
        break;
      case 'hide_orb':
        if (this.showFloatingOrb) {
          this.showToast('已隐藏悬浮图标，可用系统返回手势打开菜单');
        }
        this.onFloatingOrbChanged(!this.showFloatingOrb);
        this.closeMenu();
        break;
      default:
        break;
    }
  }

  private performQuickRestart(): void {
    this.showRestartConfirm = false;
    this.applyCtrlSkip(false);
    this.closeMenu();
    let ok: boolean = false;
    try {
      ok = alicehub.restartGame();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'restartGame failed: %{public}s', msg);
    }
    this.showToast(ok ? '正在重新启动游戏…' : '当前引擎暂不支持快速重启');
  }

  private moveMenuEntry(id: string, delta: number): boolean {
    const visible: string[] = this.orderedMenuIds();
    const idx: number = visible.indexOf(id);
    const target: number = idx + delta;
    if (idx < 0 || target < 0 || target >= visible.length) {
      return false;
    }
    const nextVisible: string[] = visible.slice();
    const moved: string = nextVisible[idx];
    nextVisible[idx] = nextVisible[target];
    nextVisible[target] = moved;
    const merged: string[] = mergeMenuOrderIds(this.menuOrder, nextVisible);
    this.menuOrder = merged;
    SettingsService.getInstance().setFloatingMenuOrder(merged);
    return true;
  }

  private resetMenuOrder(): void {
    this.menuOrder = [];
    SettingsService.getInstance().setFloatingMenuOrder([]);
    this.showToast('已恢复默认排序');
  }

  private beginReorderDrag(id: string): void {
    const entering: boolean = !this.isReorderingMenu;
    this.isReorderingMenu = true;
    this.draggingMenuId = id;
    this.menuDragLastOffsetY = 0;
    this.menuDragAccumY = 0;
    if (entering && !this.reorderHintShown) {
      this.reorderHintShown = true;
      this.showToast('已进入排序模式：上下拖动或点击箭头调整顺序');
    }
  }

  private updateReorderDrag(id: string, offsetY: number): void {
    if (this.draggingMenuId !== id) {
      return;
    }
    const stepDelta: number = offsetY - this.menuDragLastOffsetY;
    this.menuDragLastOffsetY = offsetY;
    this.menuDragAccumY += stepDelta;
    while (this.menuDragAccumY >= MENU_ROW_HEIGHT) {
      if (!this.moveMenuEntry(id, 1)) {
        this.menuDragAccumY = 0;
        break;
      }
      this.menuDragAccumY -= MENU_ROW_HEIGHT;
    }
    while (this.menuDragAccumY <= -MENU_ROW_HEIGHT) {
      if (!this.moveMenuEntry(id, -1)) {
        this.menuDragAccumY = 0;
        break;
      }
      this.menuDragAccumY += MENU_ROW_HEIGHT;
    }
  }

  private canMoveMenuUp(id: string): boolean {
    return this.orderedMenuIds().indexOf(id) > 0;
  }

  private canMoveMenuDown(id: string): boolean {
    const visible: string[] = this.orderedMenuIds();
    const idx: number = visible.indexOf(id);
    return idx >= 0 && idx < visible.length - 1;
  }

  private endReorderDrag(): void {
    this.draggingMenuId = '';
    this.menuDragLastOffsetY = 0;
    this.menuDragAccumY = 0;
  }

  @Builder
  private menuRow(id: string) {
    Row({ space: 6 }) {
      if (this.isReorderingMenu) {
        Text('≡')
          .fontSize(20)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.draggingMenuId === id ? this.dialogAccent() : this.palette().textSecondary)
          .width(30)
          .height(MENU_ROW_HEIGHT)
          .textAlign(TextAlign.Center)
          .priorityGesture(
            PanGesture({ fingers: 1, direction: PanDirection.Vertical, distance: 4 })
              .onActionStart(() => {
                this.beginReorderDrag(id);
              })
              .onActionUpdate((event: GestureEvent) => {
                this.updateReorderDrag(id, event.offsetY);
              })
              .onActionEnd(() => {
                this.endReorderDrag();
              })
              .onActionCancel(() => {
                this.endReorderDrag();
              })
          )
      }
      Text(this.menuLabel(id))
        .fontSize(16)
        .fontColor(this.palette().textPrimary)
        .maxLines(2)
        .textOverflow({ overflow: TextOverflow.Ellipsis })
        .layoutWeight(1)
      if (this.isReorderingMenu) {
        Button('↑', { type: ButtonType.Circle })
          .width(34)
          .height(34)
          .fontSize(14)
          .fontColor(this.dialogAccent())
          .backgroundColor(tonalButtonBg(this.accentColor, this.palette()))
          .enabled(this.canMoveMenuUp(id))
          .opacity(this.canMoveMenuUp(id) ? 1.0 : 0.35)
          .onClick(() => {
            this.moveMenuEntry(id, -1);
          })
        Button('↓', { type: ButtonType.Circle })
          .width(34)
          .height(34)
          .fontSize(14)
          .fontColor(this.dialogAccent())
          .backgroundColor(tonalButtonBg(this.accentColor, this.palette()))
          .enabled(this.canMoveMenuDown(id))
          .opacity(this.canMoveMenuDown(id) ? 1.0 : 0.35)
          .onClick(() => {
            this.moveMenuEntry(id, 1);
          })
      }
    }
    .width('100%')
    .height(MENU_ROW_HEIGHT)
    .padding({
      left: this.isReorderingMenu ? 12 : 24,
      right: this.isReorderingMenu ? 12 : 24
    })
    .backgroundColor(this.draggingMenuId === id
      ? tonalButtonBg(this.accentColor, this.palette())
      : Color.Transparent)
    .onClick(() => {
      if (!this.isReorderingMenu) {
        this.executeMenuAction(id);
      }
    })
    .gesture(
      GestureGroup(
        GestureMode.Sequence,
        LongPressGesture({ repeat: false, duration: 350 })
          .onAction(() => {
            this.beginReorderDrag(id);
          })
          .onActionEnd(() => {
            if (this.draggingMenuId === id && this.menuDragLastOffsetY === 0) {
              this.endReorderDrag();
            }
          }),
        PanGesture({ fingers: 1, direction: PanDirection.Vertical, distance: 4 })
          .onActionStart(() => {
            this.beginReorderDrag(id);
          })
          .onActionUpdate((event: GestureEvent) => {
            this.updateReorderDrag(id, event.offsetY);
          })
          .onActionEnd(() => {
            this.endReorderDrag();
          })
          .onActionCancel(() => {
            this.endReorderDrag();
          })
      )
        .onCancel(() => {
          this.endReorderDrag();
        })
    )
  }

  @Builder
  private buildMainMenu() {
    List() {
      ForEach(this.orderedMenuIds(), (id: string) => {
        ListItem() {
          this.menuRow(id)
        }
      }, (id: string) => id)
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
    .edgeEffect(EdgeEffect.Spring)
    .enableScrollInteraction(this.draggingMenuId.length === 0)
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
      default:
        if (this.isReorderingMenu) {
          return '自定义菜单排序';
        }
        return this.gameTitle.length > 0 ? this.gameTitle : 'AliceHub';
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
              label: this.isReorderingMenu ? '拖动/点箭头' : this.engineBadgeLabel(),
              tone: this.isReorderingMenu ? 'primary' : this.engineBadgeTone(),
              palette: this.palette(),
              showDot: !this.isReorderingMenu,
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
              initialLetterSpacing: this.letterSpacingPercent,
              initialLineSpacing: this.lineSpacingPercent,
              initialOverflowGuard: this.overflowGuard,
              accentColor: this.accentColor,
              onDisplayChanged: (snap: DisplaySettingsSnapshot) => {
                this.upscalerMode = snap.upscalerMode;
                this.upscalerStrength = snap.upscalerStrength;
                this.upscalerVibrance = snap.upscalerVibrance;
                this.upscalerGamma = snap.upscalerGamma;
                this.fontScale = snap.fontScale;
                this.letterSpacingPercent = snap.letterSpacingPercent;
                this.lineSpacingPercent = snap.lineSpacingPercent;
                this.overflowGuard = snap.overflowGuard;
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
            } else if (this.overlayPage === 'menu' && this.isReorderingMenu) {
              this.dialogAction('恢复默认', () => this.resetMenuOrder())
            }
            Blank()
            if (this.overlayPage === 'menu' && this.isReorderingMenu) {
              this.dialogAction('完成', () => {
                this.isReorderingMenu = false;
                this.endReorderDrag();
              })
            } else {
              this.dialogAction('取消', () => this.closeMenu())
            }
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
      const rows: number = this.defaultMenuIds().length;
      return 60 + rows * MENU_ROW_HEIGHT + 56;
    }
    return this.overlayPage === 'speed' ? 384 : 640;
  }

  @Builder
  private buildRestartConfirmModal(): void {
    Stack({ alignContent: Alignment.Center }) {
      Column()
        .width('100%')
        .height('100%')
        .backgroundColor('#80000000')
        .onClick(() => { this.showRestartConfirm = false; })
      Column({ space: 16 }) {
        Text('重新启动游戏')
          .fontSize(20)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.palette().textPrimary)
        Text('要重新开始当前游戏吗？\n※未保存的数据将丢失')
          .fontSize(16)
          .fontColor(this.palette().textSecondary)
          .lineHeight(24)
        Row() {
          Blank()
          this.dialogAction('取消', () => { this.showRestartConfirm = false; })
          this.dialogAction('确定', () => this.performQuickRestart())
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

      if (this.panelExpanded && !this.showExitConfirm && !this.showRestartConfirm) {
        this.buildMenuDialog();
      }

      if (this.showRestartConfirm) {
        this.buildRestartConfirmModal();
      }

      if (this.showExitConfirm) {
        this.buildExitConfirmModal();
      }
    }
    .width('100%')
    .height('100%')
    .hitTestBehavior(
      this.panelExpanded || this.showExitConfirm || this.showRestartConfirm
        ? HitTestMode.Default
        : HitTestMode.Transparent
    )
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
