import { ConfigurationConstant } from '@kit.AbilityKit';
import { fileIo as fs } from '@kit.CoreFileKit';
import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import { StatusChip } from '../components/AndroidUiKit';
import {
  accentCardWashStart,
  accentOnDarkSurface,
  ChipTone,
  contrastOnColor,
  resolveActivePalette,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';
import { QuickSavePanel } from './QuickSavePanel';
import { AudioMixerPanel, AudioMixerSnapshot } from './AudioMixerPanel';
import { DisplaySettingsPanel, DisplaySettingsSnapshot } from './DisplaySettingsPanel';
import { ModifierPanel } from './ModifierPanel';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubInGameOverlay';

const ORB_SIZE: number = 44;
const ORB_WRAPPER_W: number = 56;
const ORB_WRAPPER_H: number = 52;
const ORB_MARGIN: number = 10;
const CARD_SURFACE_DARK: string = '#1C202B';
const SPEED_MIN_PCT: number = 50;
const SPEED_MAX_PCT: number = 500;
const SDL_SCANCODE_LCTRL: number = 224;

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
  iconRes: Resource;

  constructor(id: OverlayTab, label: string, iconRes: Resource) {
    this.id = id;
    this.label = label;
    this.iconRes = iconRes;
  }
}

const SPEED_PRESETS: SpeedPreset[] = [
  new SpeedPreset(50, '0.5x'),
  new SpeedPreset(100, '1.0x'),
  new SpeedPreset(150, '1.5x'),
  new SpeedPreset(200, '2.0x'),
  new SpeedPreset(300, '3.0x')
];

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
  private cachedOverlayTabs: TabItem[] = [];

  private getOverlayTabs(): TabItem[] {
    if (this.cachedOverlayTabs.length === 0) {
      this.cachedOverlayTabs = [
        new TabItem('quick', '快捷', $r('app.media.ic_menu')),
        new TabItem('quicksave', '存档', $r('app.media.ic_save')),
        new TabItem('audio', '混音', $r('app.media.ic_volume_up')),
        new TabItem('display', '画面', $r('app.media.ic_upscale')),
        new TabItem('modifier', '修改器', $r('app.media.ic_tune'))
      ];
    }
    return this.cachedOverlayTabs;
  }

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

  @State activeTab: OverlayTab = 'quick';
  @State orbX: number = 14;
  @State orbY: number = 20;
  @State viewportW: number = 800;
  @State viewportH: number = 400;
  @State isDraggingOrb: boolean = false;

  private dragStartX: number = 14;
  private dragStartY: number = 20;
  private isTakingScreenshot: boolean = false;
  private isDisposed: boolean = false;

  aboutToDisappear(): void {
    this.isDisposed = true;
  }

  private darkPalette(): ThemePalette {
    return resolveActivePalette(ConfigurationConstant.ColorMode.COLOR_MODE_DARK, 'dark');
  }

  private readableAccent(): string {
    return accentOnDarkSurface(this.accentColor, CARD_SURFACE_DARK);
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

  private applySpeed(pct: number): void {
    const clamped: number = Math.max(SPEED_MIN_PCT, Math.min(SPEED_MAX_PCT, Math.round(pct)));
    this.gameSpeedPct = clamped;
    try {
      alicehub.setGameSpeed(clamped);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setGameSpeed failed: %{public}s', msg);
    }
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
  private buildQuickTab(): void {
    Scroll() {
      Column({ space: 12 }) {
        // Game Speed card (0.5x/1.0x/1.5x/2.0x/3.0x presets + 50%~500% fine slider)
        Column() {
          Column({ space: 8 }) {
            Row({ space: 8 }) {
              Text('游戏倍速')
                .fontSize(13.5)
                .fontWeight(FontWeight.Bold)
                .fontColor('#F2F4F8')
                .layoutWeight(1)

              Text(formatFullSpeed(this.gameSpeedPct))
                .fontSize(12.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
                .backgroundColor(withAlphaHex(this.readableAccent(), 0x26))
                .padding({ left: 8, right: 8, top: 3, bottom: 3 })
                .borderRadius(100)

              if (this.gameSpeedPct !== 100) {
                Button('恢复')
                  .type(ButtonType.Capsule)
                  .height(24)
                  .fontSize(10.5)
                  .fontColor('#D6DCF0')
                  .backgroundColor('#252B3B')
                  .padding({ left: 8, right: 8 })
                  .onClick(() => {
                    this.applySpeed(100);
                  })
              }
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Row({ space: 5 }) {
              ForEach(
                SPEED_PRESETS,
                (preset: SpeedPreset) => {
                  Button(preset.label)
                    .type(ButtonType.Capsule)
                    .layoutWeight(1)
                    .height(30)
                    .fontSize(11.5)
                    .fontWeight(this.gameSpeedPct === preset.pct ? FontWeight.Bold : FontWeight.Normal)
                    .fontColor(this.gameSpeedPct === preset.pct ? this.accentInk() : '#C2CADC')
                    .backgroundColor(this.gameSpeedPct === preset.pct ? this.accentColor : '#252B3B')
                    .padding({ left: 2, right: 2 })
                    .onClick(() => {
                      this.applySpeed(preset.pct);
                    })
                },
                (preset: SpeedPreset) => preset.pct.toString()
              )
            }
            .width('100%')

            Slider({
              value: Math.max(SPEED_MIN_PCT, Math.min(SPEED_MAX_PCT, this.gameSpeedPct)),
              min: SPEED_MIN_PCT,
              max: SPEED_MAX_PCT,
              step: 5,
              style: SliderStyle.OutSet
            })
              .blockColor('#FFFFFF')
              .trackColor('#32394D')
              .selectedColor(this.readableAccent())
              .width('100%')
              .onChange((val: number, _mode: SliderChangeMode) => {
                const rounded: number = Math.round(val / 5) * 5;
                this.applySpeed(rounded);
              })

            Row() {
              Text('0.5x')
                .fontSize(10.5)
                .fontColor('#8F9AB0')
              Blank()
              Text('微调 50%~500%（不影响音频）')
                .fontSize(10.5)
                .fontColor('#8F9AB0')
              Blank()
              Text('5.0x')
                .fontSize(10.5)
                .fontColor('#8F9AB0')
            }
            .width('100%')
          }
          .width('100%')
          .padding(14)
          .linearGradient({
            direction: GradientDirection.Right,
            colors: [[accentCardWashStart(this.accentColor, true), 0.0], ['#00000000', 0.6], ['#00000000', 1.0]]
          })
        }
        .width('100%')
        .backgroundColor(CARD_SURFACE_DARK)
        .borderRadius(16)
        .border({ width: 1, color: '#22FFFFFF' })
        .clip(true)

        // Ctrl Skip + Virtual Gamepad + Floating Orb switches
        Column({ space: 10 }) {
          Row() {
            Column({ space: 2 }) {
              Text('Ctrl 剧情快进')
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor('#F2F4F8')
              Text('持续按住 Ctrl 键加速跳过已读 / 对话文本')
                .fontSize(11)
                .fontColor('#8F9AB0')
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            Toggle({ type: ToggleType.Switch, isOn: this.ctrlSkipActive })
              .selectedColor(this.readableAccent())
              .onChange((isOn: boolean) => {
                this.applyCtrlSkip(isOn);
              })
          }
          .width('100%')
          .alignItems(VerticalAlign.Center)

          Divider().color('#1AFFFFFF')

          Row() {
            Column({ space: 2 }) {
              Text('虚拟手柄与快捷键层')
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor('#F2F4F8')
              Text('显示方向盘、A/B/Menu 及快捷控制按钮')
                .fontSize(11)
                .fontColor('#8F9AB0')
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            Toggle({ type: ToggleType.Switch, isOn: this.showGamepad })
              .selectedColor(this.readableAccent())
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
          .alignItems(VerticalAlign.Center)

          Divider().color('#1AFFFFFF')

          Row() {
            Column({ space: 2 }) {
              Text('悬浮控制球')
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor('#F2F4F8')
              Text('关闭后仍可通过系统返回手势呼出此菜单')
                .fontSize(11)
                .fontColor('#8F9AB0')
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            Toggle({ type: ToggleType.Switch, isOn: this.showFloatingOrb })
              .selectedColor(this.readableAccent())
              .onChange((isOn: boolean) => {
                this.onFloatingOrbChanged(isOn);
              })
          }
          .width('100%')
          .alignItems(VerticalAlign.Center)
          Divider().color('#1AFFFFFF')

          Row() {
            Column({ space: 2 }) {
              Text('屏幕常亮')
                .fontSize(13.5)
                .fontWeight(FontWeight.Medium)
                .fontColor('#F2F4F8')
              Text('游戏运行时保持屏幕点亮，不自动熄屏')
                .fontSize(11)
                .fontColor('#8F9AB0')
            }
            .layoutWeight(1)
            .alignItems(HorizontalAlign.Start)

            Toggle({ type: ToggleType.Switch, isOn: this.keepScreenOn })
              .selectedColor(this.readableAccent())
              .onChange((isOn: boolean) => {
                if (isOn !== this.keepScreenOn) {
                  this.onKeepScreenOnChanged(isOn);
                }
              })
          }
          .width('100%')
          .alignItems(VerticalAlign.Center)
        }
        .width('100%')
        .padding(14)
        .backgroundColor(CARD_SURFACE_DARK)
        .borderRadius(16)
        .border({ width: 1, color: '#22FFFFFF' })

        // Pure Screenshot button with ic_camera icon
        Row({ space: 8 }) {
          Image($r('app.media.ic_camera'))
            .width(18)
            .height(18)
            .objectFit(ImageFit.Contain)
            .fillColor('#F2F4F8')

          Text('一键纯净截图（不含悬浮 UI）')
            .fontSize(13)
            .fontWeight(FontWeight.Medium)
            .fontColor('#F2F4F8')
        }
        .width('100%')
        .height(42)
        .justifyContent(FlexAlign.Center)
        .alignItems(VerticalAlign.Center)
        .backgroundColor('#252E44')
        .borderRadius(21)
        .border({ width: 1, color: '#33FFFFFF' })
        .onClick(() => {
          this.takeCleanScreenshot();
        })

        // Exit game danger button (Android #3A1D22 / #FF9C92 styling)
        Button('退出当前游戏')
          .type(ButtonType.Capsule)
          .width('100%')
          .height(42)
          .fontSize(13)
          .fontWeight(FontWeight.Bold)
          .fontColor('#FF9C92')
          .backgroundColor('#3A1D22')
          .border({ width: 1, color: '#55FF9C92' })
          .onClick(() => {
            this.showExitConfirm = true;
          })
      }
      .width('100%')
      .padding({ bottom: 14 })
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

      // Android-aligned rounded side drawer
      Column({ space: 12 }) {
        // Drawer header: title + StatusChip engine badge + circular ic_close button
        Row({ space: 10 }) {
          Column({ space: 4 }) {
            Text(this.gameTitle.length > 0 ? this.gameTitle : 'AliceHub')
              .fontSize(15.5)
              .fontWeight(FontWeight.Bold)
              .fontColor('#F2F4F8')
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis })

            StatusChip({
              label: this.engineBadgeLabel(),
              tone: this.engineBadgeTone(),
              palette: this.darkPalette(),
              showDot: true,
              chipFontSize: 10.5
            })
          }
          .layoutWeight(1)
          .alignItems(HorizontalAlign.Start)

          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_close'))
              .width(18)
              .height(18)
              .objectFit(ImageFit.Contain)
              .fillColor('#D6DCF0')
          }
          .width(34)
          .height(34)
          .borderRadius(17)
          .backgroundColor('#252B3B')
          .border({ width: 1, color: '#24FFFFFF' })
          .onClick(() => {
            this.panelExpanded = false;
          })
        }
        .width('100%')
        .alignItems(VerticalAlign.Center)

        // 5-tab segmented bar with Material SVG icons + readable contrast
        Row({ space: 3 }) {
          ForEach(
            this.getOverlayTabs(),
            (tab: TabItem) => {
              if (tab.id !== 'modifier' || this.showModifierEntry) {
                Column({ space: 2 }) {
                  Image(tab.iconRes)
                    .width(15)
                    .height(15)
                    .objectFit(ImageFit.Contain)
                    .fillColor(this.activeTab === tab.id ? this.accentInk() : '#A4AAB8')

                  Text(tab.label)
                    .fontSize(10.5)
                    .fontWeight(this.activeTab === tab.id ? FontWeight.Bold : FontWeight.Medium)
                    .fontColor(this.activeTab === tab.id ? this.accentInk() : '#A4AAB8')
                    .maxLines(1)
                }
                .layoutWeight(1)
                .height(44)
                .justifyContent(FlexAlign.Center)
                .alignItems(HorizontalAlign.Center)
                .borderRadius(11)
                .backgroundColor(this.activeTab === tab.id ? this.accentColor : '#00000000')
                .onClick(() => {
                  this.activeTab = tab.id;
                })
              }
            },
            (tab: TabItem) => tab.id
          )
        }
        .width('100%')
        .padding(3)
        .backgroundColor(CARD_SURFACE_DARK)
        .borderRadius(14)
        .border({ width: 1, color: '#1EFFFFFF' })

        // Tab content body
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
      .width(390)
      .constraintSize({ maxWidth: '90%' })
      .height('100%')
      .padding({
        left: 16,
        right: Math.max(16, this.safeRightVp + 12),
        top: Math.max(14, this.safeTopVp + 8),
        bottom: Math.max(14, this.safeBottomVp + 10)
      })
      .backgroundColor('#F2141720')
      .borderRadius({ topLeft: 24, bottomLeft: 24 })
      .border({ width: { left: 1 }, color: '#29FFFFFF' })
    }
    .width('100%')
    .height('100%')
  }

  @Builder
  private buildExitConfirmModal(): void {
    Column() {
      Column({ space: 14 }) {
        Text('关闭游戏')
          .fontSize(16)
          .fontWeight(FontWeight.Bold)
          .fontColor('#F2F4F8')

        Text('要关闭当前游戏吗？\n※未保存的数据将丢失')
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
            .fontWeight(FontWeight.Bold)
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
      .borderRadius(20)
      .border({ width: 1, color: '#40FFFFFF' })
    }
    .width('100%')
    .height('100%')
    .justifyContent(FlexAlign.Center)
    .alignItems(HorizontalAlign.Center)
    .backgroundColor('#99000000')
    .hitTestBehavior(HitTestMode.Default)
    .onClick(() => {})
  }

  build() {
    Stack() {
      // Android FloatingModifierOverlay-aligned draggable orb + speed pill badge
      if (!this.panelExpanded && this.showFloatingOrb) {
        Stack({ alignContent: Alignment.TopStart }) {
          // 44vp x 44vp translucent dark circular orb with ic_tune
          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_tune'))
              .width(20)
              .height(20)
              .objectFit(ImageFit.Contain)
              .fillColor('#FFFFFF')
          }
          .width(ORB_SIZE)
          .height(ORB_SIZE)
          .borderRadius(ORB_SIZE * 0.5)
          .backgroundColor(this.isDraggingOrb ? '#CC0E1014' : '#990E1014')
          .border({
            width: 1.2,
            color: this.ctrlSkipActive ? this.readableAccent() : '#55FFFFFF'
          })

          // Compact game-accent speed pill badge when gameSpeedPct !== 100
          if (this.gameSpeedPct !== 100) {
            Text(formatCompactSpeed(this.gameSpeedPct))
              .fontSize(9.5)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.accentInk())
              .backgroundColor(this.accentColor)
              .padding({ left: 5, right: 5, top: 1, bottom: 1 })
              .borderRadius(8)
              .border({ width: 1, color: '#AA000000' })
              .position({ x: 24, y: 32 })
          }
        }
        .width(ORB_WRAPPER_W)
        .height(ORB_WRAPPER_H)
        .opacity(this.isDraggingOrb ? 1.0 : 0.85)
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
