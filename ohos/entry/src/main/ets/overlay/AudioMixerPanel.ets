import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import {
  accentCardWashStart,
  accentOnSurface,
  createDefaultLightPalette,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubAudioMixer';
const MIXER_MAX_PCT: number = 200;

export const MUTE_MASTER: number = 1;
export const MUTE_BGM: number = 2;
export const MUTE_SE: number = 4;
export const MUTE_VOICE: number = 8;

interface RawAudioMixerJson {
  supported?: boolean;
  hasVoice?: boolean;
  master?: number;
  bgm?: number;
  se?: number;
  voice?: number;
  muteMask?: number;
}

export interface AudioMixerSnapshot {
  master: number;
  bgm: number;
  se: number;
  voice: number;
  muteMask: number;
}

@Component
export struct AudioMixerPanel {
  @Prop engine: string = 'xsystem4';
  @Prop initialMaster: number = 100;
  @Prop initialBgm: number = 100;
  @Prop initialSe: number = 100;
  @Prop initialVoice: number = 100;
  @Prop initialMuteMask: number = 0;
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop accentColor: string = '#E14B86';
  onMixerChanged: (state: AudioMixerSnapshot) => void = (_state: AudioMixerSnapshot) => {};

  @State masterPct: number = 100;
  @State bgmPct: number = 100;
  @State sePct: number = 100;
  @State voicePct: number = 100;
  @State muteMask: number = 0;
  @State hasVoice: boolean = true;

  aboutToAppear(): void {
    this.hasVoice = this.engine === 'xsystem4';
    this.masterPct = this.clamp(this.initialMaster, 0, MIXER_MAX_PCT);
    this.bgmPct = this.clamp(this.initialBgm, 0, MIXER_MAX_PCT);
    this.sePct = this.clamp(this.initialSe, 0, MIXER_MAX_PCT);
    this.voicePct = this.clamp(this.initialVoice, 0, MIXER_MAX_PCT);
    this.muteMask = this.initialMuteMask & 0x0F;
    this.syncFromNative();
  }

  private readableAccent(): string {
    return accentOnSurface(this.accentColor, this.palette);
  }

  private clamp(val: number, min: number, max: number): number {
    if (Number.isNaN(val)) {
      return 100;
    }
    return Math.max(min, Math.min(max, Math.round(val)));
  }

  private syncFromNative(): void {
    try {
      const raw: string = alicehub.getAudioMixerJson();
      if (!raw || raw.trim().length === 0) {
        return;
      }
      const parsed: RawAudioMixerJson = JSON.parse(raw) as RawAudioMixerJson;
      if (parsed.master !== undefined) {
        this.masterPct = this.clamp(parsed.master, 0, MIXER_MAX_PCT);
      }
      if (parsed.bgm !== undefined) {
        this.bgmPct = this.clamp(parsed.bgm, 0, MIXER_MAX_PCT);
      }
      if (parsed.se !== undefined) {
        this.sePct = this.clamp(parsed.se, 0, MIXER_MAX_PCT);
      }
      if (parsed.voice !== undefined) {
        this.voicePct = this.clamp(parsed.voice, 0, MIXER_MAX_PCT);
      }
      if (parsed.muteMask !== undefined) {
        this.muteMask = Math.floor(parsed.muteMask) & 0x0F;
      }
      if (parsed.supported === true && parsed.hasVoice !== undefined) {
        this.hasVoice = parsed.hasVoice;
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'getAudioMixerJson warning: %{public}s', msg);
    }
  }

  private applyToNative(): void {
    try {
      alicehub.setAudioMixer(this.masterPct, this.bgmPct, this.sePct, this.voicePct, this.muteMask);
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setAudioMixer failed: %{public}s', msg);
    }
    const snapshot: AudioMixerSnapshot = {
      master: this.masterPct,
      bgm: this.bgmPct,
      se: this.sePct,
      voice: this.voicePct,
      muteMask: this.muteMask
    };
    this.onMixerChanged(snapshot);
  }

  private isMuted(flag: number): boolean {
    return (this.muteMask & flag) !== 0;
  }

  private toggleMute(flag: number): void {
    this.muteMask = (this.muteMask ^ flag) & 0x0F;
    this.applyToNative();
  }

  private unmuteFlag(flag: number): void {
    if ((this.muteMask & flag) !== 0) {
      this.muteMask = (this.muteMask & (~flag)) & 0x0F;
    }
  }

  private resetAll(): void {
    this.masterPct = 100;
    this.bgmPct = 100;
    this.sePct = 100;
    this.voicePct = 100;
    this.muteMask = 0;
    this.applyToNative();
  }

  @Builder
  private buildChannelCard(
    title: string,
    value: number,
    maxPct: number,
    muteFlag: number,
    onValueChange: (next: number) => void
  ): void {
    Column() {
      Column({ space: 6 }) {
        Row({ space: 8 }) {
          Text(title)
            .fontSize(13.5)
            .fontWeight(FontWeight.Medium)
            .fontColor(this.palette.textPrimary)
            .layoutWeight(1)
            .maxLines(1)
            .textOverflow({ overflow: TextOverflow.Ellipsis })

          Text(this.isMuted(muteFlag) ? '已静音' : `${value}%`)
            .fontSize(11.5)
            .fontWeight(FontWeight.Bold)
            .fontColor(this.isMuted(muteFlag) ? this.palette.danger : this.readableAccent())
            .backgroundColor(this.isMuted(muteFlag)
              ? this.palette.dangerBg
              : withAlphaHex(this.readableAccent(), 0x26))
            .padding({ left: 8, right: 8, top: 3, bottom: 3 })
            .borderRadius(100)

          Stack({ alignContent: Alignment.Center }) {
            Image(this.isMuted(muteFlag)
              ? $r('app.media.ic_volume_off')
              : $r('app.media.ic_volume_up'))
              .width(18)
              .height(18)
              .objectFit(ImageFit.Contain)
              .fillColor(this.isMuted(muteFlag) ? this.palette.danger : this.readableAccent())
          }
          .width(32)
          .height(32)
          .borderRadius(16)
          .backgroundColor(this.isMuted(muteFlag)
            ? this.palette.dangerBg
            : withAlphaHex(this.readableAccent(), 0x2B))
          .border({
            width: 1,
            color: this.isMuted(muteFlag) ? withAlphaHex(this.palette.danger, 0x55) : withAlphaHex(this.readableAccent(), 0x45)
          })
          .flexShrink(0)
          .onClick(() => {
            this.toggleMute(muteFlag);
          })
        }
        .width('100%')
        .alignItems(VerticalAlign.Center)

        Slider({
          value: value,
          min: 0,
          max: maxPct,
          step: 5,
          style: SliderStyle.OutSet
        })
          .blockColor(this.readableAccent())
          .trackColor(withAlphaHex(this.readableAccent(), 0x36))
          .selectedColor(this.isMuted(muteFlag) ? this.palette.textDisabled : this.readableAccent())
          .width('100%')
          .opacity(this.isMuted(muteFlag) ? 0.45 : 1.0)
          .onChange((nextVal: number, _mode: SliderChangeMode) => {
            const rounded: number = Math.round(nextVal / 5) * 5;
            onValueChange(rounded);
          })
      }
      .width('100%')
      .padding({ left: 14, right: 14, top: 12, bottom: 8 })
      .linearGradient({
        direction: GradientDirection.Right,
        colors: [[accentCardWashStart(this.accentColor, this.palette.isDark), 0.0], ['#00000000', 0.6], ['#00000000', 1.0]]
      })
    }
    .width('100%')
    .backgroundColor(this.palette.surface)
    .borderRadius(16)
    .border({ width: 1, color: this.palette.cardBorder })
    .clip(true)
  }

  build() {
    Scroll() {
      Column({ space: 10 }) {
        Text('仅对当前游戏生效 · 拖动滑块或切换静音实时生效，不修改游戏自带音量设置')
          .fontSize(11.5)
          .fontColor(this.palette.textMuted)
          .lineHeight(17)
          .width('100%')

        this.buildChannelCard('主音量', this.masterPct, MIXER_MAX_PCT, MUTE_MASTER, (v: number) => {
          this.masterPct = this.clamp(v, 0, MIXER_MAX_PCT);
          if (this.masterPct > 0) {
            this.unmuteFlag(MUTE_MASTER);
          }
          this.applyToNative();
        })

        this.buildChannelCard('背景音乐 (BGM)', this.bgmPct, MIXER_MAX_PCT, MUTE_BGM, (v: number) => {
          this.bgmPct = this.clamp(v, 0, MIXER_MAX_PCT);
          if (this.bgmPct > 0) {
            this.unmuteFlag(MUTE_BGM);
          }
          this.applyToNative();
        })

        this.buildChannelCard(this.hasVoice ? '音效 (SE)' : '音效与语音', this.sePct, MIXER_MAX_PCT, MUTE_SE, (v: number) => {
          this.sePct = this.clamp(v, 0, MIXER_MAX_PCT);
          if (this.sePct > 0) {
            this.unmuteFlag(MUTE_SE);
          }
          this.applyToNative();
        })

        if (this.hasVoice) {
          this.buildChannelCard('角色语音 (Voice)', this.voicePct, MIXER_MAX_PCT, MUTE_VOICE, (v: number) => {
            this.voicePct = this.clamp(v, 0, MIXER_MAX_PCT);
            if (this.voicePct > 0) {
              this.unmuteFlag(MUTE_VOICE);
            }
            this.applyToNative();
          })
        }

        Button('恢复默认 (100%)')
          .type(ButtonType.Capsule)
          .width('100%')
          .height(38)
          .fontSize(13)
          .fontWeight(FontWeight.Medium)
          .fontColor(this.readableAccent())
          .backgroundColor(withAlphaHex(this.readableAccent(), 0x26))
          .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x45) })
          .margin({ top: 4 })
          .onClick(() => {
            this.resetAll();
          })
      }
      .width('100%')
      .padding({ bottom: 14 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }
}
