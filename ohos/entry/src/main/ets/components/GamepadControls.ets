// Shared by the layout editor and the live virtual controller.
export function gamepadButtonFill(pressed: boolean, latched: boolean = false): string {
  return latched ? '#1F7A45' : (pressed ? '#357AD6' : '#B8121721');
}

export function gamepadButtonStroke(pressed: boolean, latched: boolean = false): string {
  return latched ? '#F081E6A5' : (pressed ? '#F090CAF9' : '#D1D7E2F2');
}

@Extend(Text)
function directionArrow(active: boolean, diameter: number, vertical: boolean) {
  .width(vertical ? '34%' : '28%')
  .height(vertical ? '28%' : '34%')
  .fontSize(Math.max(7, Math.min(18, diameter * 0.15)))
  .textAlign(TextAlign.Center)
  .fontColor(active ? '#FFFFFF' : '#E6E6EEFA')
  .backgroundColor(active ? '#42A5F5' : Color.Transparent)
  .borderRadius(4)
}

@Component
export struct GamepadDpad {
  @Prop diameter: number = 120;
  @Prop up: boolean = false;
  @Prop down: boolean = false;
  @Prop left: boolean = false;
  @Prop right: boolean = false;
  @Prop dragging: boolean = false;

  private dpadOutline(): number[][] {
    // Android's cross spans 92% of the diameter and each arm is 34% wide.
    const size: number = this.diameter;
    const start: number = size * 0.04;
    const end: number = size * 0.96;
    const lo: number = size * 0.33;
    const hi: number = size * 0.67;
    return [
      [lo, start], [hi, start], [hi, lo], [end, lo], [end, hi], [hi, hi],
      [hi, end], [lo, end], [lo, hi], [start, hi], [start, lo], [lo, lo]
    ];
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      Circle()
        .width('96%')
        .height('96%')
        .fill('#590C1018')
      Polygon()
        .width('100%')
        .height('100%')
        .points(this.dpadOutline())
        .fill(this.dragging ? gamepadButtonFill(true) : '#AD181C26')
        .stroke(this.dragging ? gamepadButtonStroke(true) : '#D9D2E0F8')
        .strokeWidth(this.dragging ? 2 : 1.4)

      Text('▲')
        .directionArrow(this.up, this.diameter, true)
        .position({ x: '33%', y: '5%' })
      Text('▼')
        .directionArrow(this.down, this.diameter, true)
        .position({ x: '33%', y: '67%' })
      Text('◀')
        .directionArrow(this.left, this.diameter, false)
        .position({ x: '5%', y: '33%' })
      Text('▶')
        .directionArrow(this.right, this.diameter, false)
        .position({ x: '67%', y: '33%' })
    }
    .width(this.diameter)
    .height(this.diameter)
  }
}
