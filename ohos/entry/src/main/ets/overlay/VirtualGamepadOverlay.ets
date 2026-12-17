import alicehub from 'libalicehub_ohos.so';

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

const DPAD_SIZE: number = 136;
const DPAD_DEADZONE: number = 16;

@Component
export struct VirtualGamepadOverlay {
  @Link ctrlSkipActive: boolean;
  @Prop accentColor: string = '#E14B86';
  onOpenMenu: () => void = () => {};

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

  aboutToDisappear(): void {
    this.releaseAll();
  }

  private releaseAll(): void {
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
    try {
      alicehub.setVirtualDpad(false, false, false, false);
      alicehub.clearVirtualInputs();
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

  private handleDpadTouch(event: TouchEvent): void {
    if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
      this.updateDpad(false, false, false, false);
      return;
    }
    if (event.touches.length === 0) {
      this.updateDpad(false, false, false, false);
      return;
    }
    const touch: TouchObject = event.touches[0];
    const center: number = DPAD_SIZE * 0.5;
    const dx: number = touch.x - center;
    const dy: number = touch.y - center;
    const up: boolean = dy < -DPAD_DEADZONE;
    const down: boolean = dy > DPAD_DEADZONE;
    const left: boolean = dx < -DPAD_DEADZONE;
    const right: boolean = dx > DPAD_DEADZONE;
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

  @Builder
  private buildDpad(): void {
    Stack({ alignContent: Alignment.Center }) {
      // Base circle
      Column()
        .width(DPAD_SIZE)
        .height(DPAD_SIZE)
        .borderRadius(DPAD_SIZE * 0.5)
        .backgroundColor('#4D10131C')
        .border({ width: 1.5, color: '#45FFFFFF' })

      // Up indicator
      Text('▲')
        .fontSize(18)
        .fontColor(this.dpadUp ? this.accentColor : '#CCE8ECF5')
        .position({ x: DPAD_SIZE * 0.5 - 12, y: 12 })

      // Down indicator
      Text('▼')
        .fontSize(18)
        .fontColor(this.dpadDown ? this.accentColor : '#CCE8ECF5')
        .position({ x: DPAD_SIZE * 0.5 - 12, y: DPAD_SIZE - 34 })

      // Left indicator
      Text('◀')
        .fontSize(18)
        .fontColor(this.dpadLeft ? this.accentColor : '#CCE8ECF5')
        .position({ x: 14, y: DPAD_SIZE * 0.5 - 12 })

      // Right indicator
      Text('▶')
        .fontSize(18)
        .fontColor(this.dpadRight ? this.accentColor : '#CCE8ECF5')
        .position({ x: DPAD_SIZE - 34, y: DPAD_SIZE * 0.5 - 12 })

      // Center pivot
      Column()
        .width(26)
        .height(26)
        .borderRadius(13)
        .backgroundColor('#33FFFFFF')
    }
    .width(DPAD_SIZE)
    .height(DPAD_SIZE)
    .onTouch((event: TouchEvent) => {
      this.handleDpadTouch(event);
    })
  }

  build() {
    Stack() {
      // Bottom-left D-Pad + Mouse L/R helper row
      Column({ space: 10 }) {
        Row({ space: 8 }) {
          Button('左键')
            .type(ButtonType.Capsule)
            .height(30)
            .fontSize(11)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedLClick ? this.accentColor : '#66141824')
            .border({ width: 1, color: '#40FFFFFF' })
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
            .height(30)
            .fontSize(11)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedRClick ? this.accentColor : '#66141824')
            .border({ width: 1, color: '#40FFFFFF' })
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
      .position({ x: 22, y: '100%' })
      .translate({ x: 0, y: -196 })

      // Bottom-right utility pills + A/B/Menu cluster
      Column({ space: 10 }) {
        // Ctrl-Skip / Auto / Hide-UI row
        Row({ space: 8 }) {
          Button(this.ctrlSkipActive ? 'CTRL ✓' : 'CTRL')
            .type(ButtonType.Capsule)
            .height(32)
            .fontSize(11)
            .fontWeight(FontWeight.Medium)
            .fontColor('#FFFFFF')
            .backgroundColor(this.ctrlSkipActive ? this.accentColor : '#66141824')
            .border({ width: 1, color: this.ctrlSkipActive ? '#99FFFFFF' : '#40FFFFFF' })
            .padding({ left: 12, right: 12 })
            .onClick(() => {
              this.toggleCtrlSkip();
            })

          Button('AUTO')
            .type(ButtonType.Capsule)
            .height(32)
            .fontSize(11)
            .fontWeight(FontWeight.Medium)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedAuto ? this.accentColor : '#66141824')
            .border({ width: 1, color: '#40FFFFFF' })
            .padding({ left: 12, right: 12 })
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
            .height(32)
            .fontSize(11)
            .fontWeight(FontWeight.Medium)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedHide ? this.accentColor : '#66141824')
            .border({ width: 1, color: '#40FFFFFF' })
            .padding({ left: 12, right: 12 })
            .onTouch((event: TouchEvent) => {
              if (event.type === TouchType.Down) {
                this.pressedHide = true;
                this.sendKey(SDL_SCANCODE_SPACE, true);
              } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
                this.pressedHide = false;
                this.sendKey(SDL_SCANCODE_SPACE, false);
              }
            })
        }

        // Menu + B + A action buttons
        Row({ space: 12 }) {
          Button('MENU')
            .type(ButtonType.Circle)
            .width(48)
            .height(48)
            .fontSize(11)
            .fontWeight(FontWeight.Bold)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedMenu ? '#5538BDF8' : '#66141824')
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

          Button('B')
            .type(ButtonType.Circle)
            .width(56)
            .height(56)
            .fontSize(17)
            .fontWeight(FontWeight.Bold)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedB ? '#B3D84315' : '#66141824')
            .border({ width: 1.5, color: '#66FFFFFF' })
            .onTouch((event: TouchEvent) => {
              if (event.type === TouchType.Down) {
                this.pressedB = true;
                this.sendVirtualBtn(VBTN_B, true);
                this.sendMouse(SDL_BUTTON_RIGHT, true);
              } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
                this.pressedB = false;
                this.sendVirtualBtn(VBTN_B, false);
                this.sendMouse(SDL_BUTTON_RIGHT, false);
              }
            })

          Button('A')
            .type(ButtonType.Circle)
            .width(62)
            .height(62)
            .fontSize(19)
            .fontWeight(FontWeight.Bold)
            .fontColor('#FFFFFF')
            .backgroundColor(this.pressedA ? this.accentColor : '#801D2434')
            .border({ width: 1.5, color: '#80FFFFFF' })
            .onTouch((event: TouchEvent) => {
              if (event.type === TouchType.Down) {
                this.pressedA = true;
                this.sendVirtualBtn(VBTN_A, true);
                this.sendKey(SDL_SCANCODE_RETURN, true);
              } else if (event.type === TouchType.Up || event.type === TouchType.Cancel) {
                this.pressedA = false;
                this.sendVirtualBtn(VBTN_A, false);
                this.sendKey(SDL_SCANCODE_RETURN, false);
              }
            })
        }
        .alignItems(VerticalAlign.Bottom)
      }
      .alignItems(HorizontalAlign.End)
      .position({ x: '100%', y: '100%' })
      .translate({ x: -242, y: -124 })
    }
    .width('100%')
    .height('100%')
    .hitTestBehavior(HitTestMode.Transparent)
  }
}
