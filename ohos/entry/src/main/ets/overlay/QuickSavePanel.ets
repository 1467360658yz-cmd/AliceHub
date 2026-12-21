import { fileIo as fs, fileUri } from '@kit.CoreFileKit';
import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';
import {
  accentCardWashStart,
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  withAlphaHex
} from '../model/Theme';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubQuickSave';
const DEFAULT_MAX_SLOTS: number = 10;

interface RawQuickSaveSlot {
  slot?: number;
  exists?: boolean;
  compatible?: boolean;
  timestampMs?: number;
  thumbnailPath?: string;
  sizeBytes?: number;
}

interface RawQuickSaveList {
  supported?: boolean;
  maxSlots?: number;
  slots?: RawQuickSaveSlot[];
}

export class QuickSaveSlotItem {
  slot: number = 1;
  exists: boolean = false;
  compatible: boolean = false;
  timestampMs: number = 0;
  thumbnailPath: string = '';
  sizeBytes: number = 0;

  constructor(
    slot: number,
    exists: boolean,
    compatible: boolean,
    timestampMs: number,
    thumbnailPath: string,
    sizeBytes: number
  ) {
    this.slot = slot;
    this.exists = exists;
    this.compatible = compatible;
    this.timestampMs = timestampMs;
    this.thumbnailPath = thumbnailPath;
    this.sizeBytes = sizeBytes;
  }
}

@Component
export struct QuickSavePanel {
  @Prop gameId: string = '';
  @Prop engine: string = 'xsystem4';
  @Prop filesDir: string = '';
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop accentColor: string = '#E14B86';
  onLoaded: () => void = () => {};

  @State supported: boolean = true;
  @State slots: QuickSaveSlotItem[] = [];
  @State busySlot: number = 0;
  @State listRevision: number = 0;
  @State pendingDeleteSlot: number = 0;
  private isDisposed: boolean = false;

  aboutToAppear(): void {
    this.isDisposed = false;
    this.refreshSlots();
  }

  aboutToDisappear(): void {
    this.isDisposed = true;
  }

  private getSlot(slotNum: number): QuickSaveSlotItem {
    const _rev: number = this.listRevision;
    for (let i = 0; i < this.slots.length; i++) {
      if (this.slots[i].slot === slotNum) {
        return this.slots[i];
      }
    }
    return new QuickSaveSlotItem(slotNum, false, false, 0, '', _rev >= 0 ? 0 : 0);
  }

  private readableAccent(): string {
    return accentOnSurface(this.accentColor, this.palette);
  }

  private accentButtonInk(): string {
    return contrastOnColor(this.accentColor);
  }

  private tonalButtonBgColor(): string {
    return withAlphaHex(this.readableAccent(), 0x2E);
  }

  private showToast(message: string): void {
    try {
      promptAction.showToast({ message: message, duration: 2000 });
    } catch (_err) {
      // Ignore if UI context is tearing down
    }
  }

  private ensureThumbDir(): string {
    const baseDir: string = this.filesDir.length > 0 ? this.filesDir : '/data/storage/el2/base/haps/entry/files';
    const dir: string = baseDir + '/quicksaves';
    try {
      if (!fs.accessSync(dir)) {
        fs.mkdirSync(dir);
      }
    } catch (_err) {
      try {
        fs.mkdirSync(dir);
      } catch (_inner) {
        // Directory may already exist
      }
    }
    return dir;
  }

  private sanitizeId(raw: string): string {
    let out: string = '';
    for (let i = 0; i < raw.length; i++) {
      const ch: string = raw.charAt(i);
      const code: number = ch.charCodeAt(0);
      const isAlphaNum: boolean =
        (code >= 48 && code <= 57) ||
        (code >= 65 && code <= 90) ||
        (code >= 97 && code <= 122) ||
        ch === '_' || ch === '-';
      out += isAlphaNum ? ch : '_';
    }
    return out.length > 0 ? out : 'game';
  }

  private buildThumbPath(slot: number): string {
    const dir: string = this.ensureThumbDir();
    return dir + '/' + this.sanitizeId(this.gameId) + '_slot_' + slot.toString() + '.png';
  }

  private toImageUri(path: string): string {
    if (path.length === 0) {
      return '';
    }
    try {
      return fileUri.getUriFromPath(path);
    } catch (_err) {
      return 'file://' + path;
    }
  }

  private formatTime(ms: number): string {
    if (ms <= 0) {
      return '已保存';
    }
    const d: Date = new Date(ms);
    const y: string = d.getFullYear().toString();
    const mon: string = (d.getMonth() + 1).toString().padStart(2, '0');
    const day: string = d.getDate().toString().padStart(2, '0');
    const h: string = d.getHours().toString().padStart(2, '0');
    const min: string = d.getMinutes().toString().padStart(2, '0');
    const sec: string = d.getSeconds().toString().padStart(2, '0');
    return `${y}-${mon}-${day} ${h}:${min}:${sec}`;
  }

  private formatSize(bytes: number): string {
    if (bytes <= 0) {
      return '';
    }
    if (bytes >= 1024 * 1024) {
      return (bytes / (1024 * 1024)).toFixed(1) + ' MB';
    }
    if (bytes >= 1024) {
      return Math.round(bytes / 1024).toString() + ' KB';
    }
    return Math.round(bytes).toString() + ' B';
  }

  private refreshSlots(): void {
    const fallbackList: QuickSaveSlotItem[] = [];
    for (let s = 1; s <= DEFAULT_MAX_SLOTS; s++) {
      fallbackList.push(new QuickSaveSlotItem(s, false, false, 0, '', 0));
    }

    if (this.engine !== 'xsystem4') {
      this.supported = false;
      this.slots = fallbackList;
      this.listRevision += 1;
      return;
    }

    try {
      const rawJson: string = alicehub.quickListSlotsJson();
      if (!rawJson || rawJson.trim().length === 0) {
        this.supported = true;
        this.slots = fallbackList;
        this.listRevision += 1;
        return;
      }
      const parsed: RawQuickSaveList = JSON.parse(rawJson) as RawQuickSaveList;
      this.supported = parsed.supported !== false;
      const maxSlots: number = (parsed.maxSlots !== undefined && parsed.maxSlots > 0)
        ? Math.min(parsed.maxSlots, DEFAULT_MAX_SLOTS)
        : DEFAULT_MAX_SLOTS;

      const bySlot: Map<number, QuickSaveSlotItem> = new Map<number, QuickSaveSlotItem>();
      if (parsed.slots !== undefined && Array.isArray(parsed.slots)) {
        for (let i = 0; i < parsed.slots.length; i++) {
          const entry: RawQuickSaveSlot = parsed.slots[i];
          const slotNum: number = entry.slot !== undefined ? Math.floor(entry.slot) : (i + 1);
          if (slotNum < 1 || slotNum > maxSlots) {
            continue;
          }
          const exists: boolean = entry.exists === true;
          const compatible: boolean = entry.compatible !== false && exists;
          const ts: number = entry.timestampMs !== undefined ? entry.timestampMs : 0;
          let thumb: string = entry.thumbnailPath !== undefined ? entry.thumbnailPath : '';
          if (exists && thumb.length === 0) {
            const candidate: string = this.buildThumbPath(slotNum);
            try {
              if (fs.accessSync(candidate)) {
                thumb = candidate;
              }
            } catch (_e) {
              // Ignore missing thumbnail
            }
          }
          const sz: number = entry.sizeBytes !== undefined ? entry.sizeBytes : 0;
          bySlot.set(slotNum, new QuickSaveSlotItem(slotNum, exists, compatible, ts, thumb, sz));
        }
      }

      const nextList: QuickSaveSlotItem[] = [];
      for (let s = 1; s <= maxSlots; s++) {
        const existing: QuickSaveSlotItem | undefined = bySlot.get(s);
        if (existing !== undefined) {
          nextList.push(existing);
        } else {
          nextList.push(new QuickSaveSlotItem(s, false, false, 0, '', 0));
        }
      }
      this.slots = nextList;
      this.listRevision += 1;
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'quickListSlotsJson parse failed: %{public}s', msg);
      this.supported = true;
      this.slots = fallbackList;
      this.listRevision += 1;
    }
  }

  private async handleSave(slot: number): Promise<void> {
    if (!this.supported || this.busySlot !== 0) {
      return;
    }
    this.busySlot = slot;
    try {
      const thumbPath: string = this.buildThumbPath(slot);
      const ok: boolean = await alicehub.quickSaveSlotAsync(slot, thumbPath);
      if (this.isDisposed) {
        return;
      }
      if (ok) {
        this.showToast(`已保存至槽位 #${slot}`);
      } else {
        this.showToast(`槽位 #${slot} 存档失败（请确认游戏不在视频播放中）`);
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'quickSaveSlotAsync failed: %{public}s', msg);
      if (!this.isDisposed) {
        this.showToast(`槽位 #${slot} 存档异常`);
      }
    } finally {
      if (!this.isDisposed) {
        this.busySlot = 0;
        this.refreshSlots();
      }
    }
  }

  private async handleLoad(slot: number): Promise<void> {
    if (!this.supported || this.busySlot !== 0) {
      return;
    }
    this.busySlot = slot;
    try {
      const ok: boolean = await alicehub.quickLoadSlotAsync(slot);
      if (this.isDisposed) {
        return;
      }
      if (ok) {
        this.showToast(`已读取槽位 #${slot}`);
        this.onLoaded();
      } else {
        this.showToast(`槽位 #${slot} 读取失败`);
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'quickLoadSlotAsync failed: %{public}s', msg);
      if (!this.isDisposed) {
        this.showToast(`槽位 #${slot} 读档异常`);
      }
    } finally {
      if (!this.isDisposed) {
        this.busySlot = 0;
      }
    }
  }

  private handleConfirmDelete(): void {
    const slot: number = this.pendingDeleteSlot;
    this.pendingDeleteSlot = 0;
    if (slot <= 0 || !this.supported || this.busySlot !== 0) {
      return;
    }
    this.busySlot = slot;
    try {
      const ok: boolean = alicehub.quickDeleteSlot(slot);
      if (ok) {
        try {
          const thumbPath: string = this.buildThumbPath(slot);
          if (fs.accessSync(thumbPath)) {
            fs.unlinkSync(thumbPath);
          }
        } catch (_e) {
          // Ignore thumbnail cleanup failure
        }
        this.showToast(`已清空槽位 #${slot}`);
      } else {
        this.showToast(`删除槽位 #${slot} 失败`);
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'quickDeleteSlot failed: %{public}s', msg);
      this.showToast(`删除槽位 #${slot} 异常`);
    } finally {
      this.busySlot = 0;
      this.refreshSlots();
    }
  }

  @Builder
  private buildSlotCard(slotNum: number): void {
    Column() {
      Row({ space: 10 }) {
        // 16:9 thumbnail (76vp x 44vp, 8vp radius) or muted empty placeholder
        Stack({ alignContent: Alignment.Center }) {
          if (this.getSlot(slotNum).exists && this.getSlot(slotNum).thumbnailPath.length > 0) {
            Image(this.toImageUri(this.getSlot(slotNum).thumbnailPath))
              .width(76)
              .height(44)
              .objectFit(ImageFit.Cover)
              .borderRadius(8)
          } else if (this.getSlot(slotNum).exists) {
            Text(`#${slotNum}`)
              .fontSize(13)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.readableAccent())
          } else {
            Text('空槽位')
              .fontSize(10.5)
              .fontColor(this.palette.textMuted)
          }
        }
        .width(76)
        .height(44)
        .backgroundColor(this.getSlot(slotNum).exists ? this.palette.background : this.palette.surfaceVariant)
        .borderRadius(8)
        .border({ width: 1, color: this.getSlot(slotNum).exists ? this.palette.divider : this.palette.cardBorder })
        .clip(true)
        .flexShrink(0)

        // Slot title, timestamp, and actions
        Column({ space: 5 }) {
          Row({ space: 6 }) {
            Text(`槽位 #${slotNum}`)
              .fontSize(13.5)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.getSlot(slotNum).exists ? this.palette.textPrimary : this.palette.textSecondary)
              .maxLines(1)
              .textOverflow({ overflow: TextOverflow.Ellipsis })

            if (this.getSlot(slotNum).exists && !this.getSlot(slotNum).compatible) {
              Text('版本不兼容')
                .fontSize(10)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette.danger)
                .backgroundColor(this.palette.dangerBg)
                .padding({ left: 6, right: 6, top: 2, bottom: 2 })
                .borderRadius(100)
            } else if (this.getSlot(slotNum).exists && this.getSlot(slotNum).sizeBytes > 0) {
              Text(this.formatSize(this.getSlot(slotNum).sizeBytes))
                .fontSize(10.5)
                .fontColor(this.palette.textMuted)
            }
          }
          .width('100%')
          .alignItems(VerticalAlign.Center)

          Text(this.getSlot(slotNum).exists
            ? (this.getSlot(slotNum).compatible ? this.formatTime(this.getSlot(slotNum).timestampMs) : '版本不匹配（不可读取）')
            : '空槽位')
            .fontSize(11)
            .fontColor(this.getSlot(slotNum).exists ? (this.getSlot(slotNum).compatible ? this.palette.textSecondary : this.palette.danger) : this.palette.textMuted)
            .maxLines(1)
            .textOverflow({ overflow: TextOverflow.Ellipsis })
            .width('100%')

          if (this.getSlot(slotNum).exists) {
            Row({ space: 6 }) {
              Button('读取')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(28)
                .fontSize(11.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.getSlot(slotNum).compatible ? this.accentButtonInk() : this.palette.textDisabled)
                .backgroundColor(this.getSlot(slotNum).compatible ? this.accentColor : this.palette.btnDisabled)
                .enabled(this.supported && this.busySlot === 0 && this.getSlot(slotNum).compatible)
                .onClick(() => {
                  this.handleLoad(slotNum);
                })

              Button('覆盖')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(28)
                .fontSize(11.5)
                .fontWeight(FontWeight.Medium)
                .fontColor(this.readableAccent())
                .backgroundColor(this.tonalButtonBgColor())
                .enabled(this.supported && this.busySlot === 0)
                .onClick(() => {
                  this.handleSave(slotNum);
                })

              Stack({ alignContent: Alignment.Center }) {
                Image($r('app.media.ic_action_delete'))
                  .width(16)
                  .height(16)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette.danger)
              }
              .width(30)
              .height(30)
              .borderRadius(15)
              .backgroundColor(this.palette.dangerBg)
              .border({ width: 1, color: withAlphaHex(this.palette.danger, 0x4D) })
              .opacity(this.supported && this.busySlot === 0 ? 1.0 : 0.45)
              .flexShrink(0)
              .onClick(() => {
                if (this.supported && this.busySlot === 0) {
                  this.pendingDeleteSlot = slotNum;
                }
              })
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)
          } else {
            Row({ space: 6 }) {
              Button('保存')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(28)
                .fontSize(11.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.accentButtonInk())
                .backgroundColor(this.accentColor)
                .enabled(this.supported && this.busySlot === 0)
                .onClick(() => {
                  this.handleSave(slotNum);
                })
            }
            .width('100%')
          }
        }
        .layoutWeight(1)
        .alignItems(HorizontalAlign.Start)
      }
      .width('100%')
      .padding(11)
      .alignItems(VerticalAlign.Center)
      .linearGradient({
        direction: GradientDirection.Right,
        colors: this.getSlot(slotNum).exists
          ? [[accentCardWashStart(this.accentColor, this.palette.isDark), 0.0], ['#00000000', 0.62], ['#00000000', 1.0]]
          : [['#00000000', 0.0], ['#00000000', 1.0]]
      })
    }
    .width('100%')
    .backgroundColor(this.palette.surface)
    .borderRadius(16)
    .border({
      width: 1,
      color: this.getSlot(slotNum).exists ? withAlphaHex(this.readableAccent(), 0x3A) : this.palette.cardBorder
    })
    .clip(true)
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      Column({ space: 10 }) {
        Row({ space: 8 }) {
          Text('即时保存或恢复当前进度、画面与背景音乐（10 个独立槽位，不影响游戏自带存档）')
            .fontSize(11.5)
            .fontColor(this.palette.textMuted)
            .lineHeight(17)
            .layoutWeight(1)

          Stack({ alignContent: Alignment.Center }) {
            Image($r('app.media.ic_refresh'))
              .width(16)
              .height(16)
              .objectFit(ImageFit.Contain)
              .fillColor(this.palette.textSecondary)
          }
          .width(30)
          .height(30)
          .borderRadius(15)
          .backgroundColor(this.palette.surfaceVariant)
          .flexShrink(0)
          .onClick(() => {
            this.refreshSlots();
          })
        }
        .width('100%')
        .alignItems(VerticalAlign.Top)

        if (!this.supported) {
          Column({ space: 6 }) {
            Text('当前引擎暂不支持即时存档')
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor(this.palette.warning)
            Text('即时存档目前支持 System 4 引擎作品；System 3.5 / System 3 请使用游戏内存档功能。')
              .fontSize(12)
              .fontColor(this.palette.textSecondary)
              .lineHeight(18)
          }
          .width('100%')
          .padding(14)
          .backgroundColor(this.palette.warningBg)
          .borderRadius(16)
          .border({ width: 1, color: withAlphaHex(this.palette.warning, 0x4D) })
        } else {
          Scroll() {
            Column({ space: 8 }) {
              ForEach(
                this.slots,
                (item: QuickSaveSlotItem) => {
                  this.buildSlotCard(item.slot);
                },
                (item: QuickSaveSlotItem) => item.slot.toString()
              )
            }
            .width('100%')
            .padding({ bottom: 12 })
          }
          .layoutWeight(1)
          .width('100%')
          .scrollBar(BarState.Auto)
        }
      }
      .width('100%')
      .height('100%')

      // In-panel secondary confirmation prompt before deleting a quick-save slot
      if (this.pendingDeleteSlot > 0) {
        Column() {
          Column({ space: 14 }) {
            Row({ space: 8 }) {
              Stack({ alignContent: Alignment.Center }) {
                Image($r('app.media.ic_action_delete'))
                  .width(18)
                  .height(18)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette.danger)
              }
              .width(34)
              .height(34)
              .borderRadius(17)
              .backgroundColor(this.palette.dangerBg)

              Text(`确定删除槽位 #${this.pendingDeleteSlot}？`)
                .fontSize(15)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette.textPrimary)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Text(`确定要删除槽位 #${this.pendingDeleteSlot} 的即时存档吗？此操作无法撤销。`)
              .fontSize(12.5)
              .fontColor(this.palette.textSecondary)
              .lineHeight(19)
              .width('100%')

            Row({ space: 10 }) {
              Button('取消')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(36)
                .fontSize(13)
                .fontColor(this.palette.textSecondary)
                .backgroundColor(this.palette.surfaceVariant)
                .onClick(() => {
                  this.pendingDeleteSlot = 0;
                })

              Button('确认删除')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(36)
                .fontSize(13)
                .fontWeight(FontWeight.Bold)
                .fontColor('#FFFFFF')
                .backgroundColor('#C62828')
                .onClick(() => {
                  this.handleConfirmDelete();
                })
            }
            .width('100%')
          }
          .width('92%')
          .padding(18)
          .backgroundColor(this.palette.surfaceDialog)
          .borderRadius(20)
          .border({ width: 1, color: withAlphaHex(this.palette.danger, 0x55) })
        }
        .width('100%')
        .height('100%')
        .justifyContent(FlexAlign.Center)
        .alignItems(HorizontalAlign.Center)
        .backgroundColor('#B3000000')
        .borderRadius(16)
      }
    }
    .width('100%')
    .height('100%')
  }
}
