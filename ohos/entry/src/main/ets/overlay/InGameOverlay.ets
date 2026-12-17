import { fileIo as fs } from '@kit.CoreFileKit';
import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import { QuickSavePanel } from './QuickSavePanel';
import { AudioMixerPanel, AudioMixerSnapshot } from './AudioMixerPanel';
import { DisplaySettingsPanel, DisplaySettingsSnapshot } from './DisplaySettingsPanel';
import { ModifierPanel } from './ModifierPanel';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubInGameOverlay';

const ORB_SIZE: number = 46;
const ORB_MARGIN: number = 10;

type OverlayTab = 'quick' | 'quicksave' | 'audio' | 'display' | 'modifier';

class SpeedPreset {
  pct: number;
  label: string;

  constructor(pct: number, label: string) {
    this.pct = pct;
    this.label = label;
  }
}

class TabItem {
  id: OverlayTab;
  label: string;

  constructor(id: OverlayTab, label: string) {
    this.id = id;
    this.label = label;
  }
}

const SPEED_PRESETS: SpeedPreset[] = [
  new SpeedPreset(100, '1.0x'),
  new SpeedPreset(150, '1.5x'),
  new SpeedPreset(200, '2.0x'),
  new SpeedPreset(300, '3.0x')
];

const OVERLAY_TABS: TabItem[] = [
  new TabItem('quick', '快捷'),
  new TabItem('quicksave', '存档'),
  new TabItem('audio', '混音'),
  new TabItem('display', '画面'),
  new TabItem('modifier', '修改器')
];

@Component
export struct InGameOverlay {
  @Prop gameId: string = '';
  @Prop gameTitle: string = 'AliceHub';
  @Prop engine: string = 'xsystem4';
  @Prop filesDir: string = '';
  @Prop accentColor: string = '#E14B86';
  @Prop showModifierEntry: boolean = true;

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

  onRequestExit: () => void = () => {};

  @State activeTab: OverlayTab = 'quick';
  @State orbX: number = 16;
  @State orbY: number = 22;
  @State viewportW: number = 800;
  @State viewportH: number = 400;
  @State isDraggingOrb: boolean = false;

  private dragStartX: number = 16;
  private dragStartY: number = 22;

  private maxOrbX(): number {
    return Math.max(ORB_MARGIN, this.viewportW - ORB_SIZE - ORB_MARGIN);
  }

  private maxOrbY(): number {
    return Math.max(ORB_MARGIN, this.viewportH - ORB_SIZE - ORB_MARGIN);
  }

  private clampOrbPosition(): void {
    this.orbX = Math.max(ORB_MARGIN, Math.min(this.maxOrbX(), this.orbX));
    this.orbY = Math.max(ORB_MARGIN, Math.min(this.maxOrbY(), this.orbY));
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
      return 'System 3';
    }
    return 'System 4';
  }

  private applySpeed(pct: number): void {
    this.gameSpeedPct = pct;
    try {
      alicehub.setGameSpeed(pct);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setGameSpeed failed: %{public}s', msg);
    }
  }

  private applyCtrlSkip(enabled: boolean): void {
    this.ctrlSkipActive = enabled;
    try {
      alicehub.setCtrlSkip(enabled);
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

  private takeCleanScreenshot(): void {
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
      const ok: boolean = alicehub.saveScreenshot(fullPath);
      if (ok) {
        this.showToast(`截图已保存：screenshots/${fileName}`);
      } else {
        this.showToast('纯净截图失败（等待渲染帧就绪）');
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'saveScreenshot failed: %{public}s', msg);
      this.showToast('截图调用异常');
    }
  }

  @Builder
  private buildQuickTab(): void {
    Scroll() {
      Column({ space: 12 }) {
        // Speed control
        Column({ space: 8 }) {
          Row() {
            Text('游戏倍速')
              .fontSize(13)
              .fontWeight(FontWeight.Medium)
              .fontColor('#F2F4F8')
              .layoutWeight(1)
            Text(`${(this.gameSpeedPct / 100.0).toFixed(1)}x`)
              .fontSize(12)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.accentColor)
          }
          .width('100%')

          Row({ space: 6 }) {
            ForEach(
              SPEED_PRESETS,
              (preset: SpeedPreset) => {
                Button(preset.label)
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(32)
                  .fontSize(12)
                  .fontColor(this.gameSpeedPct === preset.pct ? '#FFFFFF' : '#C2CADC')
                  .backgroundColor(this.gameSpeedPct === preset.pct ? this.accentColor : '#252B3B')
                  .onClick(() => {
                    this.applySpeed(preset.pct);
                  })
              },
              (preset: SpeedPreset) => preset.pct.toString()
            )
          }
          .width('100%')
        }
        .width('100%')
        .padding(12)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })

        // Ctrl Skip + Virtual Gamepad switches
        Column({ space: 10 }) {
          Row() {
            Column({ space: 2 }) {
              Text('Ctrl 剧情快进')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor('#F2F4F8')
              Text('持续按住 Ctrl 键加速跳过已读/对话文本')
                .fontSize(11)
                .fontColor('#8F9AB0')
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            Toggle({ type: ToggleType.Switch, isOn: this.ctrlSkipActive })
              .selectedColor(this.accentColor)
              .onChange((isOn: boolean) => {
                this.applyCtrlSkip(isOn);
              })
          }
          .width('100%')

          Divider().color('#1FFFFFFF')

          Row() {
            Column({ space: 2 }) {
              Text('虚拟手柄与快捷键层')
                .fontSize(13)
                .fontWeight(FontWeight.Medium)
                .fontColor('#F2F4F8')
              Text('显示方向盘、A/B/Menu 及快捷控制按钮')
                .fontSize(11)
                .fontColor('#8F9AB0')
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            Toggle({ type: ToggleType.Switch, isOn: this.showGamepad })
              .selectedColor(this.accentColor)
              .onChange((isOn: boolean) => {
                this.showGamepad = isOn;
                if (!isOn) {
                  try {
                    alicehub.clearVirtualInputs();
                  } catch (_e) {
                    // Ignore
                  }
                }
              })
          }
          .width('100%')
        }
        .width('100%')
        .padding(12)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })

        // Clean screenshot action
        Button('📷  一键纯净截图（不含悬浮 UI）')
          .type(ButtonType.Capsule)
          .width('100%')
          .height(40)
          .fontSize(13)
          .fontWeight(FontWeight.Medium)
          .fontColor('#F2F4F8')
          .backgroundColor('#27314A')
          .border({ width: 1, color: '#38FFFFFF' })
          .onClick(() => {
            this.takeCleanScreenshot();
          })

        // Exit game danger button
        Button('退出当前游戏')
          .type(ButtonType.Capsule)
          .width('100%')
          .height(40)
          .fontSize(13)
          .fontWeight(FontWeight.Medium)
          .fontColor('#FF9E9E')
          .backgroundColor('#3A1D22')
          .border({ width: 1, color: '#55FF7A7A' })
          .onClick(() => {
            this.showExitConfirm = true;
          })
      }
      .width('100%')
      .padding({ bottom: 12 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }

  @Builder
  private buildSideSheet(): void {
    Stack({ alignContent: Alignment.End }) {
      // Translucent dim backdrop
      Column()
        .width('100%')
        .height('100%')
        .backgroundColor('#73000000')
        .onClick(() => {
          this.panelExpanded = false;
        })

      // Crisp side drawer
      Column({ space: 10 }) {
        // Drawer header
        Row({ space: 8 }) {
          Column({ space: 2 }) {
            Text(this.gameTitle.length > 0 ? this.gameTitle : 'AliceHub')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor('#F2F4F8')
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis })

            Text(this.engineBadgeLabel())
              .fontSize(11)
              .fontColor('#9AA4B8')
          }
          .layoutWeight(1)
          .alignItems(HorizontalAlign.Start)

          Button('✕')
            .type(ButtonType.Circle)
            .width(32)
            .height(32)
            .fontSize(14)
            .fontColor('#D6DCF0')
            .backgroundColor('#252B3B')
            .onClick(() => {
              this.panelExpanded = false;
            })
        }
        .width('100%')

        // Tab bar
        Row({ space: 4 }) {
          ForEach(
            OVERLAY_TABS,
            (tab: TabItem) => {
              if (tab.id !== 'modifier' || this.showModifierEntry) {
                Button(tab.label)
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(30)
                  .fontSize(11)
                  .fontWeight(this.activeTab === tab.id ? FontWeight.Bold : FontWeight.Normal)
                  .fontColor(this.activeTab === tab.id ? '#FFFFFF' : '#A9B3C7')
                  .backgroundColor(this.activeTab === tab.id ? this.accentColor : '#1E2330')
                  .padding({ left: 4, right: 4 })
                  .onClick(() => {
                    this.activeTab = tab.id;
                  })
              }
            },
            (tab: TabItem) => tab.id
          )
        }
        .width('100%')

        // Tab body
        Column() {
          if (this.activeTab === 'quick') {
            this.buildQuickTab();
          } else if (this.activeTab === 'quicksave') {
            QuickSavePanel({
              gameId: this.gameId,
              engine: this.engine,
              filesDir: this.filesDir,
              accentColor: this.accentColor,
              onLoaded: () => {
                this.panelExpanded = false;
              }
            })
          } else if (this.activeTab === 'audio') {
            AudioMixerPanel({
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
          } else if (this.activeTab === 'display') {
            DisplaySettingsPanel({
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
              gameId: this.gameId,
              engine: this.engine,
              accentColor: this.accentColor
            })
          }
        }
        .width('100%')
        .layoutWeight(1)
      }
      .width(380)
      .constraintSize({ maxWidth: '88%' })
      .height('100%')
      .padding({ left: 16, right: 16, top: 14, bottom: 14 })
      .backgroundColor('#E812151E')
      .border({ width: { left: 1 }, color: '#29FFFFFF' })
    }
    .width('100%')
    .height('100%')
  }

  @Builder
  private buildExitConfirmModal(): void {
    Column() {
      Column({ space: 14 }) {
        Text('退出游戏')
          .fontSize(16)
          .fontWeight(FontWeight.Bold)
          .fontColor('#F2F4F8')

        Text(`确定要结束「${this.gameTitle.length > 0 ? this.gameTitle : '当前游戏'}」并返回主界面吗？未保存的进度可能会丢失。`)
          .fontSize(13)
          .fontColor('#B8C0D0')
          .lineHeight(20)

        Row({ space: 10 }) {
          Button('继续游戏')
            .type(ButtonType.Capsule)
            .layoutWeight(1)
            .height(36)
            .fontSize(13)
            .fontColor('#D6DCF0')
            .backgroundColor('#2A3040')
            .onClick(() => {
              this.showExitConfirm = false;
            })

          Button('确认退出')
            .type(ButtonType.Capsule)
            .layoutWeight(1)
            .height(36)
            .fontSize(13)
            .fontColor('#FFFFFF')
            .backgroundColor('#C62828')
            .onClick(() => {
              this.showExitConfirm = false;
              this.panelExpanded = false;
              this.onRequestExit();
            })
        }
        .width('100%')
      }
      .width(320)
      .constraintSize({ maxWidth: '86%' })
      .padding(20)
      .backgroundColor('#F21A1E29')
      .borderRadius(16)
      .border({ width: 1, color: '#40FFFFFF' })
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
    .alignItems(HorizontalAlign.Center)
    .backgroundColor('#99000000')
  }

  build() {
    Stack() {
      // Draggable floating orb button (shown when side drawer is collapsed)
      if (!this.panelExpanded) {
        Stack({ alignContent: Alignment.Center }) {
          Column()
            .width(ORB_SIZE)
            .height(ORB_SIZE)
            .borderRadius(ORB_SIZE * 0.5)
            .backgroundColor(this.isDraggingOrb ? '#CC1B2030' : '#8C141824')
            .border({ width: 1.5, color: this.ctrlSkipActive ? this.accentColor : '#66FFFFFF' })

          Text(this.gameSpeedPct > 100 ? `${(this.gameSpeedPct / 100.0).toFixed(1)}x` : '≡')
            .fontSize(this.gameSpeedPct > 100 ? 12 : 18)
            .fontWeight(FontWeight.Bold)
            .fontColor('#F2F4F8')
        }
        .width(ORB_SIZE)
        .height(ORB_SIZE)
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
              this.orbX = Math.max(ORB_MARGIN, Math.min(this.maxOrbX(), this.dragStartX + event.offsetX));
              this.orbY = Math.max(ORB_MARGIN, Math.min(this.maxOrbY(), this.dragStartY + event.offsetY));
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

      if (this.panelExpanded) {
        this.buildSideSheet();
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
