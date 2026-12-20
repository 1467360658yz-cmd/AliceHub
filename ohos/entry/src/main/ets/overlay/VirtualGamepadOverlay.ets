import alicehub from 'libalicehub_ohos.so';
import { accentOnDarkSurface, contrastOnColor } from '../model/Theme';

// Standard SDL3 / USB HID scancodes
const SDL_SCANCODE_A: number = 4;
const SDL_SCANCODE_RETURN: number = 40;
const SDL_SCANCODE_ESCAPE: number = 41;
const SDL_SCANCODE_SPACE: number = 44;
const SDL_SCANCODE_LCTRL: number = 224;

// Standard SDL mouse button indices
const SDL_BUTTON_LEFT: number = 1;
const SDL_BUTTON_RIGHT: number = 3;

// Virtual gamepad button slot IDs (matches GamepadBridge PAD_*)
const VBTN_A: number = 0;
const VBTN_B: number = 1;
const VBTN_MENU: number = 6;

const DPAD_BASE_SIZE: number = 136;
const DPAD_BASE_DEADZONE: number = 16;

interface RawControlPos {
  id?: string;
  xNorm?: number;
  yNorm?: number;
  x?: number;
  y?: number;
  scale?: number;
  opacity?: number;
  visible?: boolean;
}

interface RawVirtualConfig {
  globalOpacityPct?: number;
  globalScalePct?: number;
  abxySwap?: boolean;
  controls?: RawControlPos[];
}

interface RawPointPos {
  x?: number;
  y?: number;
  xNorm?: number;
  yNorm?: number;
}

interface RawGamepadLayout {
  virtual?: RawVirtualConfig;
  controls?: RawControlPos[];
  globalOpacityPct?: number;
  globalScalePct?: number;
  opacity?: number;
  scale?: number;
  dpad?: RawPointPos;
  actions?: RawPointPos;
  btnA?: RawPointPos;
  btnB?: RawPointPos;
  btnMenu?: RawPointPos;
  btnCtrl?: RawPointPos;
  abxySwap?: boolean;
  hasCustomLayout?: boolean;
  dpadX?: number;
  dpadY?: number;
  actionsX?: number;
  actionsY?: number;
}

function clampFloat(val: number, min: number, max: number): number {
  if (Number.isNaN(val)) {
    return min;
  }
  if (val < min) {
    return min;
  }
  if (val > max) {
    return max;
  }
  return val;
}

function extractPointX(pt: RawPointPos | undefined): number | null {
  if (pt === undefined) {
    return null;
  }
  if (pt.xNorm !== undefined && !Number.isNaN(pt.xNorm)) {
    return clampFloat(pt.xNorm, 0.04, 0.96);
  }
  if (pt.x !== undefined && !Number.isNaN(pt.x)) {
    return clampFloat(pt.x, 0.04, 0.96);
  }
  return null;
}

function extractPointY(pt: RawPointPos | undefined): number | null {
  if (pt === undefined) {
    return null;
  }
  if (pt.yNorm !== undefined && !Number.isNaN(pt.yNorm)) {
    return clampFloat(pt.yNorm, 0.06, 0.94);
  }
  if (pt.y !== undefined && !Number.isNaN(pt.y)) {
    return clampFloat(pt.y, 0.06, 0.94);
  }
  return null;
}

@Component
export struct VirtualGamepadOverlay {
  @Link ctrlSkipActive: boolean;
  @Link abxySwap: boolean;
  @Prop accentColor: string = '#E14B86';
  @Prop gamepadOpacity: number = 72;
  @Prop gamepadScale: number = 100;
  @Prop @Watch('onLayoutJsonChange') layoutJson: string = '';
  @Prop @Watch('onTemporarilyHiddenChange') temporarilyHidden: boolean = false;
  @Prop exiting: boolean = false;
  onOpenMenu: () => void = () => {};
  onAbxySwapChanged: (swapped: boolean) => void = (_swapped: boolean) => {};

  @State viewportW: number = 800;
  @State viewportH: number = 400;
  @State dpadUp: boolean = false;
  @State dpadDown: boolean = false;
  @State dpadLeft: boolean = false;
  @State dpadRight: boolean = false;
  @State pressedA: boolean = false;
  @State pressedB: boolean = false;
  @State pressedMenu: boolean = false;
  @State pressedAuto: boolean = false;
  @State pressedHide: boolean = false;
  @State pressedLClick: boolean = false;
  @State pressedRClick: boolean = false;

  @State hasCustomDpadPos: boolean = false;
  @State customDpadXNorm: number = 0.16;
  @State customDpadYNorm: number = 0.66;

  @State hasCustomActionsCluster: boolean = false;
  @State customActionsXNorm: number = 0.84;
  @State customActionsYNorm: number = 0.76;

  @State hasPerButtonLayout: boolean = false;
  @State customAXNorm: number = 0.88;
  @State customAYNorm: number = 0.72;
  @State customBXNorm: number = 0.76;
  @State customBYNorm: number = 0.76;
  @State customMenuXNorm: number = 0.64;
  @State customMenuYNorm: number = 0.78;
  @State customCtrlXNorm: number = 0.82;
  @State customCtrlYNorm: number = 0.44;

  @State layoutOpacityOverride: number = -1;
  @State layoutScaleOverride: number = -1;
  private activeDpadTouchId: number = -1;

  aboutToAppear(): void {
    this.parseLayoutJson();
  }

  aboutToDisappear(): void {
    if (this.exiting) {
      return;
    }
    this.releaseAll();
  }

  private onLayoutJsonChange(): void {
    this.parseLayoutJson();
  }

  private onTemporarilyHiddenChange(): void {
    if (this.exiting) {
      return;
    }
    if (this.temporarilyHidden) {
      this.releaseAll(false);
    }
  }

  private parseLayoutJson(): void {
    this.hasCustomDpadPos = false;
    this.hasCustomActionsCluster = false;
    this.hasPerButtonLayout = false;
    this.layoutOpacityOverride = -1;
    this.layoutScaleOverride = -1;

    const raw: string = this.layoutJson.trim();
    if (raw.length === 0) {
      return;
    }

    try {
      const parsed: RawGamepadLayout = JSON.parse(raw) as RawGamepadLayout;
      const virt: RawVirtualConfig | undefined = parsed.virtual;

      if (virt !== undefined) {
        if (virt.globalOpacityPct !== undefined && !Number.isNaN(virt.globalOpacityPct)) {
          this.layoutOpacityOverride = Math.round(clampFloat(virt.globalOpacityPct, 20, 100));
        }
        if (virt.globalScalePct !== undefined && !Number.isNaN(virt.globalScalePct)) {
          this.layoutScaleOverride = Math.round(clampFloat(virt.globalScalePct, 70, 140));
        }
        if (virt.abxySwap !== undefined) {
          this.abxySwap = virt.abxySwap === true;
        }
      } else {
        if (parsed.globalOpacityPct !== undefined && !Number.isNaN(parsed.globalOpacityPct)) {
          this.layoutOpacityOverride = Math.round(clampFloat(parsed.globalOpacityPct, 20, 100));
        } else if (parsed.opacity !== undefined && !Number.isNaN(parsed.opacity)) {
          const pct: number = parsed.opacity <= 1.0 ? parsed.opacity * 100 : parsed.opacity;
          this.layoutOpacityOverride = Math.round(clampFloat(pct, 20, 100));
        }
        if (parsed.globalScalePct !== undefined && !Number.isNaN(parsed.globalScalePct)) {
          this.layoutScaleOverride = Math.round(clampFloat(parsed.globalScalePct, 70, 140));
        } else if (parsed.scale !== undefined && !Number.isNaN(parsed.scale)) {
          const pct: number = parsed.scale <= 3.0 ? parsed.scale * 100 : parsed.scale;
          this.layoutScaleOverride = Math.round(clampFloat(pct, 70, 140));
        }
        if (parsed.abxySwap !== undefined && parsed.hasCustomLayout !== false) {
          this.abxySwap = parsed.abxySwap === true;
        }
      }

      const dpadX: number | null = extractPointX(parsed.dpad);
      const dpadY: number | null = extractPointY(parsed.dpad);
      const aX: number | null = extractPointX(parsed.btnA);
      const aY: number | null = extractPointY(parsed.btnA);
      const bX: number | null = extractPointX(parsed.btnB);
      const bY: number | null = extractPointY(parsed.btnB);
      const mX: number | null = extractPointX(parsed.btnMenu);
      const mY: number | null = extractPointY(parsed.btnMenu);
      const cX: number | null = extractPointX(parsed.btnCtrl);
      const cY: number | null = extractPointY(parsed.btnCtrl);

      const isLegacyDefaultSheetJson: boolean =
        parsed.hasCustomLayout === undefined &&
        virt === undefined &&
        parsed.controls === undefined &&
        parsed.actions === undefined &&
        dpadX !== null && dpadY !== null &&
        aX !== null && aY !== null &&
        bX !== null && bY !== null &&
        mX !== null && mY !== null &&
        cX !== null && cY !== null &&
        Math.abs(dpadX - 0.16) <= 0.001 && Math.abs(dpadY - 0.66) <= 0.001 &&
        Math.abs(aX - 0.88) <= 0.001 && Math.abs(aY - 0.72) <= 0.001 &&
        Math.abs(bX - 0.76) <= 0.001 && Math.abs(bY - 0.76) <= 0.001 &&
        Math.abs(mX - 0.64) <= 0.001 && Math.abs(mY - 0.78) <= 0.001 &&
        Math.abs(cX - 0.82) <= 0.001 && Math.abs(cY - 0.44) <= 0.001;

      const allowCustomPositions: boolean = parsed.hasCustomLayout !== false && !isLegacyDefaultSheetJson;

      if (allowCustomPositions) {
        if (dpadX !== null && dpadY !== null) {
          this.customDpadXNorm = dpadX;
          this.customDpadYNorm = dpadY;
          this.hasCustomDpadPos = true;
        } else if (parsed.dpadX !== undefined && parsed.dpadY !== undefined) {
          this.customDpadXNorm = clampFloat(parsed.dpadX, 0.04, 0.96);
          this.customDpadYNorm = clampFloat(parsed.dpadY, 0.06, 0.94);
          this.hasCustomDpadPos = true;
        }

        // Per-button coordinates from GamepadSettingsSheet ({ dpad, btnA, btnB, btnMenu, btnCtrl })
        if (aX !== null && aY !== null) {
          this.customAXNorm = aX;
          this.customAYNorm = aY;
          this.hasPerButtonLayout = true;
        }
        if (bX !== null && bY !== null) {
          this.customBXNorm = bX;
          this.customBYNorm = bY;
          this.hasPerButtonLayout = true;
        }
        if (mX !== null && mY !== null) {
          this.customMenuXNorm = mX;
          this.customMenuYNorm = mY;
          this.hasPerButtonLayout = true;
        }
        if (cX !== null && cY !== null) {
          this.customCtrlXNorm = cX;
          this.customCtrlYNorm = cY;
          this.hasPerButtonLayout = true;
        }

        const actX: number | null = extractPointX(parsed.actions);
        const actY: number | null = extractPointY(parsed.actions);
        if (actX !== null && actY !== null) {
          this.customActionsXNorm = actX;
          this.customActionsYNorm = actY;
          this.hasCustomActionsCluster = true;
        } else if (parsed.actionsX !== undefined && parsed.actionsY !== undefined) {
          this.customActionsXNorm = clampFloat(parsed.actionsX, 0.04, 0.96);
          this.customActionsYNorm = clampFloat(parsed.actionsY, 0.06, 0.94);
          this.hasCustomActionsCluster = true;
        }
      }

      // Android GamepadProfile controls[] compatibility
      const controls: RawControlPos[] | undefined =
        (virt !== undefined && virt.controls !== undefined) ? virt.controls : parsed.controls;
      if (controls !== undefined && Array.isArray(controls)) {
        for (let i = 0; i < controls.length; i++) {
          const c: RawControlPos = controls[i];
          const cid: string = c.id !== undefined ? c.id.trim().toLowerCase() : '';
          const cx: number | null = c.xNorm !== undefined ? clampFloat(c.xNorm, 0.04, 0.96)
            : (c.x !== undefined ? clampFloat(c.x, 0.04, 0.96) : null);
          const cy: number | null = c.yNorm !== undefined ? clampFloat(c.yNorm, 0.06, 0.94)
            : (c.y !== undefined ? clampFloat(c.y, 0.06, 0.94) : null);
          if (cx === null || cy === null) {
            continue;
          }
          if (!this.hasCustomDpadPos && (cid === 'dpad' || cid === 'stick_l')) {
            this.customDpadXNorm = cx;
            this.customDpadYNorm = cy;
            this.hasCustomDpadPos = true;
          } else if (cid === 'btn_a' || cid === 'btna') {
            this.customAXNorm = cx;
            this.customAYNorm = cy;
            this.hasPerButtonLayout = true;
          } else if (cid === 'btn_b' || cid === 'btnb') {
            this.customBXNorm = cx;
            this.customBYNorm = cy;
            this.hasPerButtonLayout = true;
          } else if (cid === 'btn_menu' || cid === 'btnmenu' || cid === 'menu') {
            this.customMenuXNorm = cx;
            this.customMenuYNorm = cy;
            this.hasPerButtonLayout = true;
          } else if (cid === 'btn_ctrl' || cid === 'btnctrl' || cid === 'ctrl') {
            this.customCtrlXNorm = cx;
            this.customCtrlYNorm = cy;
            this.hasPerButtonLayout = true;
          } else if (!this.hasCustomActionsCluster && cid === 'actions') {
            this.customActionsXNorm = cx;
            this.customActionsYNorm = cy;
            this.hasCustomActionsCluster = true;
          }
        }
      }
    } catch (_err) {
      // Ignore malformed custom layout JSON and fall back to default positions
    }
  }

  private resolvedOpacity(): number {
    const pct: number = this.layoutOpacityOverride >= 20
      ? this.layoutOpacityOverride
      : clampFloat(this.gamepadOpacity, 20, 100);
    return clampFloat(pct / 100.0, 0.2, 1.0);
  }

  private resolvedScaleFactor(): number {
    const pct: number = this.layoutScaleOverride >= 70
      ? this.layoutScaleOverride
      : clampFloat(this.gamepadScale, 70, 140);
    return clampFloat(pct / 100.0, 0.7, 1.4);
  }

  private dpadDiameter(): number {
    return Math.round(DPAD_BASE_SIZE * this.resolvedScaleFactor());
  }

  private dpadDeadzone(): number {
    return Math.max(10, Math.round(DPAD_BASE_DEADZONE * this.resolvedScaleFactor()));
  }

  private btnSizeA(): number {
    return Math.round(62 * this.resolvedScaleFactor());
  }

  private btnSizeB(): number {
    return Math.round(56 * this.resolvedScaleFactor());
  }

  private btnSizeMenu(): number {
    return Math.round(48 * this.resolvedScaleFactor());
  }

  private pillHeight(): number {
    return Math.max(24, Math.round(31 * this.resolvedScaleFactor()));
  }

  private readableAccent(): string {
    return accentOnDarkSurface(this.accentColor, '#141824');
  }

  private accentInk(): string {
    return contrastOnColor(this.accentColor);
  }

  private clampCenterX(xNorm: number, itemW: number): number {
    const maxX: number = Math.max(8, this.viewportW - itemW - 8);
    return clampFloat(xNorm * this.viewportW - itemW * 0.5, 8, maxX);
  }

  private clampCenterY(yNorm: number, itemH: number): number {
    const maxY: number = Math.max(8, this.viewportH - itemH - 8);
    return clampFloat(yNorm * this.viewportH - itemH * 0.5, 8, maxY);
  }

  private leftClusterWidth(): number {
    return Math.max(this.dpadDiameter(), 132);
  }

  private leftClusterHeight(): number {
    return this.dpadDiameter() + this.pillHeight() + 10;
  }

  private rightClusterWidth(): number {
    const buttonsW: number = this.btnSizeMenu() + this.btnSizeB() + this.btnSizeA() + 24;
    return Math.max(buttonsW, 236);
  }

  private rightClusterHeight(): number {
    return this.btnSizeA() + this.pillHeight() + 10;
  }

  private leftClusterX(): number {
    const w: number = this.leftClusterWidth();
    const maxX: number = Math.max(10, this.viewportW - w - 10);
    if (this.hasCustomDpadPos) {
      return clampFloat(this.customDpadXNorm * this.viewportW - w * 0.5, 10, maxX);
    }
    return Math.min(22, maxX);
  }

  private leftClusterY(): number {
    const h: number = this.leftClusterHeight();
    const maxY: number = Math.max(10, this.viewportH - h - 10);
    if (this.hasCustomDpadPos) {
      return clampFloat(this.customDpadYNorm * this.viewportH - h * 0.5, 10, maxY);
    }
    return Math.max(10, this.viewportH - h - 18);
  }

  private rightClusterX(): number {
    const w: number = this.rightClusterWidth();
    const maxX: number = Math.max(10, this.viewportW - w - 10);
    if (this.hasCustomActionsCluster) {
      return clampFloat(this.customActionsXNorm * this.viewportW - w * 0.5, 10, maxX);
    }
    return Math.max(10, this.viewportW - w - 22);
  }

  private rightClusterY(): number {
    const h: number = this.rightClusterHeight();
    const maxY: number = Math.max(10, this.viewportH - h - 10);
    if (this.hasCustomActionsCluster) {
      return clampFloat(this.customActionsYNorm * this.viewportH - h * 0.5, 10, maxY);
    }
    return Math.max(10, this.viewportH - h - 18);
  }

  private releaseAll(includeCtrlSkip: boolean = false): void {
    const wasA: boolean = this.pressedA;
    const wasB: boolean = this.pressedB;
    const wasMenu: boolean = this.pressedMenu;
    const wasAuto: boolean = this.pressedAuto;
    const wasHide: boolean = this.pressedHide;
    const wasLClick: boolean = this.pressedLClick;
    const wasRClick: boolean = this.pressedRClick;
    const wasCtrl: boolean = this.ctrlSkipActive;

    this.activeDpadTouchId = -1;
    this.dpadUp = false;
    this.dpadDown = false;
    this.dpadLeft = false;
    this.dpadRight = false;
    this.pressedA = false;
    this.pressedB = false;
    this.pressedMenu = false;
    this.pressedAuto = false;
    this.pressedHide = false;
    this.pressedLClick = false;
    this.pressedRClick = false;

    if (wasA) {
      if (this.abxySwap) {
        this.dispatchFaceB(false);
      } else {
        this.dispatchFaceA(false);
      }
    }
    if (wasB) {
      if (this.abxySwap) {
        this.dispatchFaceA(false);
      } else {
        this.dispatchFaceB(false);
      }
    }
    if (wasMenu) {
      this.sendVirtualBtn(VBTN_MENU, false);
      this.sendKey(SDL_SCANCODE_ESCAPE, false);
    }
    if (wasAuto) {
      this.sendKey(SDL_SCANCODE_A, false);
    }
    if (wasHide) {
      this.sendKey(SDL_SCANCODE_SPACE, false);
    }
    if (wasLClick) {
      this.sendMouse(SDL_BUTTON_LEFT, false);
    }
    if (wasRClick) {
      this.sendMouse(SDL_BUTTON_RIGHT, false);
    }
    if (includeCtrlSkip && wasCtrl) {
      this.ctrlSkipActive = false;
      this.sendKey(SDL_SCANCODE_LCTRL, false);
      try {
        alicehub.setCtrlSkip(false);
      } catch (_err) {
        // Ignore during teardown
      }
    }
    try {
      alicehub.setVirtualDpad(false, false, false, false);
      alicehub.clearVirtualInputs();
      if (!includeCtrlSkip && wasCtrl) {
        alicehub.setCtrlSkip(true);
      }
    } catch (_err) {
      // Ignore during teardown
    }
  }

  private updateDpad(up: boolean, down: boolean, left: boolean, right: boolean): void {
    if (this.dpadUp === up && this.dpadDown === down && this.dpadLeft === left && this.dpadRight === right) {
      return;
    }
    this.dpadUp = up;
    this.dpadDown = down;
    this.dpadLeft = left;
    this.dpadRight = right;
    try {
      alicehub.setVirtualDpad(up, down, left, right);
    } catch (_err) {
      // Ignore
    }
  }

  private findTouchById(list: TouchObject[], touchId: number): TouchObject | null {
    for (let i = 0; i < list.length; i++) {
      if (list[i].id === touchId) {
        return list[i];
      }
    }
    return null;
  }

  private handleDpadTouch(event: TouchEvent): void {
    const changed: TouchObject[] = event.changedTouches;
    const touches: TouchObject[] = event.touches;

    if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
      let activeEnded: boolean = this.activeDpadTouchId < 0 || changed.length === 0;
      if (!activeEnded) {
        activeEnded = this.findTouchById(changed, this.activeDpadTouchId) !== null;
      }
      if (activeEnded) {
        this.activeDpadTouchId = -1;
        this.updateDpad(false, false, false, false);
      }
      return;
    }

    if (event.type === TouchType.Down && this.activeDpadTouchId < 0) {
      if (changed.length > 0) {
        this.activeDpadTouchId = changed[0].id;
      } else if (touches.length > 0) {
        this.activeDpadTouchId = touches[0].id;
      }
    }

    let touch: TouchObject | null = null;
    if (this.activeDpadTouchId >= 0) {
      touch = this.findTouchById(changed, this.activeDpadTouchId);
      if (touch === null) {
        touch = this.findTouchById(touches, this.activeDpadTouchId);
      }
      if (touch === null) {
        if (touches.length === 0) {
          this.activeDpadTouchId = -1;
          this.updateDpad(false, false, false, false);
        }
        return;
      }
    } else if (touches.length > 0) {
      touch = touches[0];
      this.activeDpadTouchId = touch.id;
    } else {
      this.updateDpad(false, false, false, false);
      return;
    }

    const center: number = this.dpadDiameter() * 0.5;
    const deadzone: number = this.dpadDeadzone();
    const dx: number = touch.x - center;
    const dy: number = touch.y - center;
    const up: boolean = dy < -deadzone;
    const down: boolean = dy > deadzone;
    const left: boolean = dx < -deadzone;
    const right: boolean = dx > deadzone;
    this.updateDpad(up, down, left, right);
  }

  private sendVirtualBtn(buttonId: number, pressed: boolean): void {
    try {
      alicehub.setVirtualButton(buttonId, pressed);
    } catch (_err) {
      // Ignore
    }
  }

  private sendKey(scancode: number, pressed: boolean): void {
    try {
      alicehub.sendKeyEvent(scancode, pressed);
    } catch (_err) {
      // Ignore
    }
  }

  private sendMouse(button: number, pressed: boolean): void {
    try {
      alicehub.sendMouseButton(button, pressed);
    } catch (_err) {
      // Ignore
    }
  }

  private toggleCtrlSkip(): void {
    const next: boolean = !this.ctrlSkipActive;
    this.ctrlSkipActive = next;
    try {
      alicehub.setCtrlSkip(next);
      alicehub.sendKeyEvent(SDL_SCANCODE_LCTRL, next);
    } catch (_err) {
      // Ignore
    }
  }

  private toggleAbxySwap(): void {
    const wasCtrlSkip: boolean = this.ctrlSkipActive;
    this.releaseAll(false);
    if (wasCtrlSkip) {
      this.ctrlSkipActive = true;
      try {
        alicehub.setCtrlSkip(true);
        alicehub.sendKeyEvent(SDL_SCANCODE_LCTRL, true);
      } catch (_err) {
        // Ignore
      }
    }
    const next: boolean = !this.abxySwap;
    this.abxySwap = next;
    this.onAbxySwapChanged(next);
  }

  private dispatchFaceA(pressed: boolean): void {
    this.sendVirtualBtn(VBTN_A, pressed);
    this.sendKey(SDL_SCANCODE_RETURN, pressed);
  }

  private dispatchFaceB(pressed: boolean): void {
    this.sendVirtualBtn(VBTN_B, pressed);
    this.sendMouse(SDL_BUTTON_RIGHT, pressed);
  }

  @Builder
  private buildDpad(): void {
    Stack({ alignContent: Alignment.Center }) {
      Column()
        .width(this.dpadDiameter())
        .height(this.dpadDiameter())
        .borderRadius(this.dpadDiameter() * 0.5)
        .backgroundColor('#5910131C')
        .border({ width: 1.5, color: '#45FFFFFF' })

      Text('▲')
        .fontSize(Math.round(17 * this.resolvedScaleFactor()))
        .fontColor(this.dpadUp ? this.readableAccent() : '#CCE8ECF5')
        .position({ x: this.dpadDiameter() * 0.5 - 10, y: Math.round(10 * this.resolvedScaleFactor()) })

      Text('▼')
        .fontSize(Math.round(17 * this.resolvedScaleFactor()))
        .fontColor(this.dpadDown ? this.readableAccent() : '#CCE8ECF5')
        .position({ x: this.dpadDiameter() * 0.5 - 10, y: this.dpadDiameter() - Math.round(32 * this.resolvedScaleFactor()) })

      Text('◀')
        .fontSize(Math.round(17 * this.resolvedScaleFactor()))
        .fontColor(this.dpadLeft ? this.readableAccent() : '#CCE8ECF5')
        .position({ x: Math.round(12 * this.resolvedScaleFactor()), y: this.dpadDiameter() * 0.5 - 11 })

      Text('▶')
        .fontSize(Math.round(17 * this.resolvedScaleFactor()))
        .fontColor(this.dpadRight ? this.readableAccent() : '#CCE8ECF5')
        .position({ x: this.dpadDiameter() - Math.round(32 * this.resolvedScaleFactor()), y: this.dpadDiameter() * 0.5 - 11 })

      Column()
        .width(Math.round(24 * this.resolvedScaleFactor()))
        .height(Math.round(24 * this.resolvedScaleFactor()))
        .borderRadius(Math.round(12 * this.resolvedScaleFactor()))
        .backgroundColor('#33FFFFFF')
    }
    .width(this.dpadDiameter())
    .height(this.dpadDiameter())
    .onTouch((event: TouchEvent) => {
      this.handleDpadTouch(event);
    })
  }

  @Builder
  private buildUtilityRow(): void {
    Row({ space: 8 }) {
      Button(this.ctrlSkipActive ? 'CTRL ✓' : 'CTRL')
        .type(ButtonType.Capsule)
        .height(this.pillHeight())
        .fontSize(11)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.ctrlSkipActive ? this.accentInk() : '#FFFFFF')
        .backgroundColor(this.ctrlSkipActive ? this.accentColor : '#73141824')
        .border({ width: 1, color: this.ctrlSkipActive ? '#AAFFFFFF' : '#45FFFFFF' })
        .padding({ left: 11, right: 11 })
        .onClick(() => {
          this.toggleCtrlSkip();
        })

      Button('AUTO')
        .type(ButtonType.Capsule)
        .height(this.pillHeight())
        .fontSize(11)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.pressedAuto ? this.accentInk() : '#FFFFFF')
        .backgroundColor(this.pressedAuto ? this.accentColor : '#73141824')
        .border({ width: 1, color: '#45FFFFFF' })
        .padding({ left: 11, right: 11 })
        .onTouch((event: TouchEvent) => {
          if (event.type === TouchType.Down) {
            this.pressedAuto = true;
            this.sendKey(SDL_SCANCODE_A, true);
          } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
            this.pressedAuto = false;
            this.sendKey(SDL_SCANCODE_A, false);
          }
        })

      Button('隐框')
        .type(ButtonType.Capsule)
        .height(this.pillHeight())
        .fontSize(11)
        .fontWeight(FontWeight.Medium)
        .fontColor(this.pressedHide ? this.accentInk() : '#FFFFFF')
        .backgroundColor(this.pressedHide ? this.accentColor : '#73141824')
        .border({ width: 1, color: '#45FFFFFF' })
        .padding({ left: 11, right: 11 })
        .onTouch((event: TouchEvent) => {
          if (event.type === TouchType.Down) {
            this.pressedHide = true;
            this.sendKey(SDL_SCANCODE_SPACE, true);
          } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
            this.pressedHide = false;
            this.sendKey(SDL_SCANCODE_SPACE, false);
          }
        })

      Button(this.abxySwap ? 'B/A' : 'A/B')
        .type(ButtonType.Capsule)
        .height(this.pillHeight())
        .fontSize(11)
        .fontWeight(FontWeight.Bold)
        .fontColor(this.abxySwap ? this.accentInk() : '#FFFFFF')
        .backgroundColor(this.abxySwap ? this.accentColor : '#73141824')
        .border({ width: 1, color: this.abxySwap ? '#AAFFFFFF' : '#45FFFFFF' })
        .padding({ left: 10, right: 10 })
        .onClick(() => {
          this.toggleAbxySwap();
        })
    }
  }

  @Builder
  private buildMenuButton(): void {
    Button('MENU')
      .type(ButtonType.Circle)
      .width(this.btnSizeMenu())
      .height(this.btnSizeMenu())
      .fontSize(Math.max(9.5, Math.round(11 * this.resolvedScaleFactor())))
      .fontWeight(FontWeight.Bold)
      .fontColor('#FFFFFF')
      .backgroundColor(this.pressedMenu ? '#5538BDF8' : '#73141824')
      .border({ width: 1.5, color: '#4DFFFFFF' })
      .onTouch((event: TouchEvent) => {
        if (event.type === TouchType.Down) {
          this.pressedMenu = true;
          this.sendVirtualBtn(VBTN_MENU, true);
          this.sendKey(SDL_SCANCODE_ESCAPE, true);
        } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
          this.pressedMenu = false;
          this.sendVirtualBtn(VBTN_MENU, false);
          this.sendKey(SDL_SCANCODE_ESCAPE, false);
        }
      })
  }

  @Builder
  private buildBButton(): void {
    Button(this.abxySwap ? 'A' : 'B')
      .type(ButtonType.Circle)
      .width(this.btnSizeB())
      .height(this.btnSizeB())
      .fontSize(Math.max(14, Math.round(17 * this.resolvedScaleFactor())))
      .fontWeight(FontWeight.Bold)
      .fontColor('#FFFFFF')
      .backgroundColor(this.pressedB ? '#B3D84315' : '#73141824')
      .border({ width: 1.5, color: '#66FFFFFF' })
      .onTouch((event: TouchEvent) => {
        if (event.type === TouchType.Down) {
          this.pressedB = true;
          if (this.abxySwap) {
            this.dispatchFaceA(true);
          } else {
            this.dispatchFaceB(true);
          }
        } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
          this.pressedB = false;
          if (this.abxySwap) {
            this.dispatchFaceA(false);
          } else {
            this.dispatchFaceB(false);
          }
        }
      })
  }

  @Builder
  private buildAButton(): void {
    Button(this.abxySwap ? 'B' : 'A')
      .type(ButtonType.Circle)
      .width(this.btnSizeA())
      .height(this.btnSizeA())
      .fontSize(Math.max(15, Math.round(19 * this.resolvedScaleFactor())))
      .fontWeight(FontWeight.Bold)
      .fontColor(this.pressedA ? this.accentInk() : '#FFFFFF')
      .backgroundColor(this.pressedA ? this.accentColor : '#8C1D2434')
      .border({ width: 1.5, color: '#80FFFFFF' })
      .onTouch((event: TouchEvent) => {
        if (event.type === TouchType.Down) {
          this.pressedA = true;
          if (this.abxySwap) {
            this.dispatchFaceB(true);
          } else {
            this.dispatchFaceA(true);
          }
        } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
          this.pressedA = false;
          if (this.abxySwap) {
            this.dispatchFaceB(false);
          } else {
            this.dispatchFaceA(false);
          }
        }
      })
  }

  build() {
    Stack() {
      // Left cluster: Mouse L/R helper row + D-Pad
      Column({ space: 10 }) {
        Row({ space: 8 }) {
          Button('左键')
            .type(ButtonType.Capsule)
            .height(this.pillHeight())
            .fontSize(11)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.pressedLClick ? this.accentInk() : '#FFFFFF')
            .backgroundColor(this.pressedLClick ? this.accentColor : '#73141824')
            .border({ width: 1, color: '#45FFFFFF' })
            .padding({ left: 12, right: 12 })
            .onTouch((event: TouchEvent) => {
              if (event.type === TouchType.Down) {
                this.pressedLClick = true;
                this.sendMouse(SDL_BUTTON_LEFT, true);
              } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
                this.pressedLClick = false;
                this.sendMouse(SDL_BUTTON_LEFT, false);
              }
            })

          Button('右键')
            .type(ButtonType.Capsule)
            .height(this.pillHeight())
            .fontSize(11)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.pressedRClick ? this.accentInk() : '#FFFFFF')
            .backgroundColor(this.pressedRClick ? this.accentColor : '#73141824')
            .border({ width: 1, color: '#45FFFFFF' })
            .padding({ left: 12, right: 12 })
            .onTouch((event: TouchEvent) => {
              if (event.type === TouchType.Down) {
                this.pressedRClick = true;
                this.sendMouse(SDL_BUTTON_RIGHT, true);
              } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
                this.pressedRClick = false;
                this.sendMouse(SDL_BUTTON_RIGHT, false);
              }
            })
        }

        this.buildDpad()
      }
      .alignItems(HorizontalAlign.Start)
      .opacity(this.resolvedOpacity())
      .position({ x: this.leftClusterX(), y: this.leftClusterY() })

      if (this.hasPerButtonLayout) {
        // Individual custom-positioned controls (from GamepadSettingsSheet / GamepadProfile)
        Column() {
          this.buildUtilityRow()
        }
        .opacity(this.resolvedOpacity())
        .position({
          x: this.clampCenterX(this.customCtrlXNorm, 232),
          y: this.clampCenterY(this.customCtrlYNorm, this.pillHeight())
        })

        Column() {
          this.buildMenuButton()
        }
        .opacity(this.resolvedOpacity())
        .position({
          x: this.clampCenterX(this.customMenuXNorm, this.btnSizeMenu()),
          y: this.clampCenterY(this.customMenuYNorm, this.btnSizeMenu())
        })

        Column() {
          this.buildBButton()
        }
        .opacity(this.resolvedOpacity())
        .position({
          x: this.clampCenterX(this.customBXNorm, this.btnSizeB()),
          y: this.clampCenterY(this.customBYNorm, this.btnSizeB())
        })

        Column() {
          this.buildAButton()
        }
        .opacity(this.resolvedOpacity())
        .position({
          x: this.clampCenterX(this.customAXNorm, this.btnSizeA()),
          y: this.clampCenterY(this.customAYNorm, this.btnSizeA())
        })
      } else {
        // Default grouped right cluster: Utility pills + Menu/B/A
        Column({ space: 10 }) {
          this.buildUtilityRow()

          Row({ space: 12 }) {
            this.buildMenuButton()
            this.buildBButton()
            this.buildAButton()
          }
          .alignItems(VerticalAlign.Bottom)
        }
        .alignItems(HorizontalAlign.End)
        .opacity(this.resolvedOpacity())
        .position({ x: this.rightClusterX(), y: this.rightClusterY() })
      }
    }
    .width('100%')
    .height('100%')
    .visibility(this.temporarilyHidden ? Visibility.Hidden : Visibility.Visible)
    .hitTestBehavior(this.temporarilyHidden ? HitTestMode.None : HitTestMode.Transparent)
    .onAreaChange((_oldArea: Area, newArea: Area) => {
      const w: number = Number(newArea.width);
      const h: number = Number(newArea.height);
      if (w > 0 && h > 0) {
        this.viewportW = w;
        this.viewportH = h;
      }
    })
  }
}
