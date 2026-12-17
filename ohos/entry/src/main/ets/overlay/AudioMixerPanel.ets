import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubAudioMixer';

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
  @Prop initialMaster: number = 100;
  @Prop initialBgm: number = 100;
  @Prop initialSe: number = 100;
  @Prop initialVoice: number = 100;
  @Prop initialMuteMask: number = 0;
  @Prop accentColor: string = '#E14B86';
  onMixerChanged: (state: AudioMixerSnapshot) => void = (_state: AudioMixerSnapshot) => {};

  @State masterPct: number = 100;
  @State bgmPct: number = 100;
  @State sePct: number = 100;
  @State voicePct: number = 100;
  @State muteMask: number = 0;
  @State hasVoice: boolean = true;

  aboutToAppear(): void {
    this.masterPct = this.clamp(this.initialMaster, 0, 150);
    this.bgmPct = this.clamp(this.initialBgm, 0, 200);
    this.sePct = this.clamp(this.initialSe, 0, 200);
    this.voicePct = this.clamp(this.initialVoice, 0, 200);
    this.muteMask = this.initialMuteMask & 0x0F;
    this.syncFromNative();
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
        this.masterPct = this.clamp(parsed.master, 0, 150);
      }
      if (parsed.bgm !== undefined) {
        this.bgmPct = this.clamp(parsed.bgm, 0, 200);
      }
      if (parsed.se !== undefined) {
        this.sePct = this.clamp(parsed.se, 0, 200);
      }
      if (parsed.voice !== undefined) {
        this.voicePct = this.clamp(parsed.voice, 0, 200);
      }
      if (parsed.muteMask !== undefined) {
        this.muteMask = Math.floor(parsed.muteMask) & 0x0F;
      }
      if (parsed.hasVoice !== undefined) {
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
    Column({ space: 6 }) {
      Row({ space: 8 }) {
        Text(title)
          .fontSize(13)
          .fontWeight(FontWeight.Medium)
          .fontColor('#F2F4F8')
          .layoutWeight(1)

        Text(this.isMuted(muteFlag) ? '已静音' : `${value}%`)
          .fontSize(12)
          .fontColor(this.isMuted(muteFlag) ? '#FF8A8A' : '#B8C0D0')

        Button(this.isMuted(muteFlag) ? '取消静音' : '静音')
          .type(ButtonType.Capsule)
          .height(26)
          .fontSize(11)
          .fontColor('#FFFFFF')
          .backgroundColor(this.isMuted(muteFlag) ? '#C62828' : '#2C3346')
          .padding({ left: 10, right: 10 })
          .onClick(() => {
            this.toggleMute(muteFlag);
          })
      }
      .width('100%')

      Slider({
        value: value,
        min: 0,
        max: maxPct,
        step: 5,
        style: SliderStyle.OutSet
      })
        .blockColor('#FFFFFF')
        .trackColor('#32394D')
        .selectedColor(this.isMuted(muteFlag) ? '#6B7285' : this.accentColor)
        .width('100%')
        .opacity(this.isMuted(muteFlag) ? 0.5 : 1.0)
        .onChange((nextVal: number, _mode: SliderChangeMode) => {
          const rounded: number = Math.round(nextVal / 5) * 5;
          onValueChange(rounded);
        })
    }
    .width('100%')
    .padding(12)
    .backgroundColor('#1A1E27')
    .borderRadius(12)
    .border({ width: 1, color: '#24FFFFFF' })
  }

  build() {
    Scroll() {
      Column({ space: 10 }) {
        Row() {
          Text('独立混音器（实时生效，不修改游戏内置设置）')
            .fontSize(12)
            .fontColor('#9AA4B8')
            .layoutWeight(1)

          Button('重置')
            .type(ButtonType.Capsule)
            .height(24)
            .fontSize(11)
            .fontColor('#D6DCF0')
            .backgroundColor('#252B3B')
            .padding({ left: 10, right: 10 })
            .onClick(() => {
              this.resetAll();
            })
        }
        .width('100%')

        this.buildChannelCard('主音量 (Master)', this.masterPct, 150, MUTE_MASTER, (v: number) => {
          this.masterPct = this.clamp(v, 0, 150);
          if (this.masterPct > 0) {
            this.unmuteFlag(MUTE_MASTER);
          }
          this.applyToNative();
        })

        this.buildChannelCard('背景音乐 (BGM)', this.bgmPct, 200, MUTE_BGM, (v: number) => {
          this.bgmPct = this.clamp(v, 0, 200);
          if (this.bgmPct > 0) {
            this.unmuteFlag(MUTE_BGM);
          }
          this.applyToNative();
        })

        this.buildChannelCard(this.hasVoice ? '音效 (SE)' : '音效与语音', this.sePct, 200, MUTE_SE, (v: number) => {
          this.sePct = this.clamp(v, 0, 200);
          if (this.sePct > 0) {
            this.unmuteFlag(MUTE_SE);
          }
          this.applyToNative();
        })

        if (this.hasVoice) {
          this.buildChannelCard('角色语音 (Voice)', this.voicePct, 200, MUTE_VOICE, (v: number) => {
            this.voicePct = this.clamp(v, 0, 200);
            if (this.voicePct > 0) {
              this.unmuteFlag(MUTE_VOICE);
            }
            this.applyToNative();
          })
        }
      }
      .width('100%')
      .padding({ bottom: 12 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }
}
