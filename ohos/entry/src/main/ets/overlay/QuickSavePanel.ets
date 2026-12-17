import { fileIo as fs, fileUri } from '@kit.CoreFileKit';
import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';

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
  @Prop accentColor: string = '#E14B86';
  onLoaded: () => void = () => {};

  @State supported: boolean = true;
  @State slots: QuickSaveSlotItem[] = [];
  @State busySlot: number = 0;
  @State listRevision: number = 0;
  @State pendingDeleteSlot: number = 0;

  aboutToAppear(): void {
    this.refreshSlots();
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
      return '时间未知';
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

  private handleSave(slot: number): void {
    if (!this.supported || this.busySlot !== 0) {
      return;
    }
    this.busySlot = slot;
    try {
      const thumbPath: string = this.buildThumbPath(slot);
      const ok: boolean = alicehub.quickSaveSlot(slot, thumbPath);
      if (ok) {
        this.showToast(`已保存至槽位 #${slot}`);
      } else {
        this.showToast(`槽位 #${slot} 存档失败（请确认游戏不在视频播放中）`);
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'quickSaveSlot failed: %{public}s', msg);
      this.showToast(`槽位 #${slot} 存档异常`);
    } finally {
      this.busySlot = 0;
      this.refreshSlots();
    }
  }

  private handleLoad(slot: number): void {
    if (!this.supported || this.busySlot !== 0) {
      return;
    }
    this.busySlot = slot;
    try {
      const ok: boolean = alicehub.quickLoadSlot(slot);
      if (ok) {
        this.showToast(`已读取槽位 #${slot}`);
        this.onLoaded();
      } else {
        this.showToast(`槽位 #${slot} 读取失败`);
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'quickLoadSlot failed: %{public}s', msg);
      this.showToast(`槽位 #${slot} 读档异常`);
    } finally {
      this.busySlot = 0;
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
        this.showToast(`已删除槽位 #${slot} 的即时存档`);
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
  private buildSlotCard(item: QuickSaveSlotItem): void {
    Row({ space: 10 }) {
      // Thumbnail or empty slot badge
      Stack({ alignContent: Alignment.Center }) {
        if (item.exists && item.thumbnailPath.length > 0) {
          Image(this.toImageUri(item.thumbnailPath))
            .width(84)
            .height(52)
            .objectFit(ImageFit.Cover)
            .borderRadius(8)
        } else {
          Column({ space: 2 }) {
            Text(`#${item.slot}`)
              .fontSize(14)
              .fontWeight(FontWeight.Bold)
              .fontColor(item.exists ? '#F2F4F8' : '#70788A')
            Text(item.exists ? '已存档' : '空槽位')
              .fontSize(10)
              .fontColor(item.exists ? '#B8C0D0' : '#5E6678')
          }
        }
      }
      .width(84)
      .height(52)
      .backgroundColor('#1E222D')
      .borderRadius(8)
      .border({ width: 1, color: item.exists ? '#38FFFFFF' : '#1AFFFFFF' })

      // Slot metadata + action row
      Column({ space: 6 }) {
        Row({ space: 6 }) {
          Text(`槽位 ${item.slot}`)
            .fontSize(13)
            .fontWeight(FontWeight.Medium)
            .fontColor('#F2F4F8')

          if (item.exists && !item.compatible) {
            Text('版本不兼容')
              .fontSize(10)
              .fontColor('#FF9E9E')
              .backgroundColor('#4D1E24')
              .padding({ left: 6, right: 6, top: 2, bottom: 2 })
              .borderRadius(4)
          } else if (item.exists && item.sizeBytes > 0) {
            Text(this.formatSize(item.sizeBytes))
              .fontSize(10)
              .fontColor('#9AA4B8')
          }
        }
        .width('100%')

        Text(item.exists ? this.formatTime(item.timestampMs) : '点击「存」保存当前画面与进度')
          .fontSize(11)
          .fontColor(item.exists ? '#A9B3C7' : '#6A7285')
          .maxLines(1)
          .textOverflow({ overflow: TextOverflow.Ellipsis })
          .width('100%')

        Row({ space: 6 }) {
          Button('存')
            .type(ButtonType.Capsule)
            .height(26)
            .fontSize(11)
            .fontColor('#FFFFFF')
            .backgroundColor(this.accentColor)
            .padding({ left: 12, right: 12 })
            .enabled(this.supported && this.busySlot === 0)
            .onClick(() => {
              this.handleSave(item.slot);
            })

          Button('读')
            .type(ButtonType.Capsule)
            .height(26)
            .fontSize(11)
            .fontColor(item.exists && item.compatible ? '#F2F4F8' : '#6D7484')
            .backgroundColor(item.exists && item.compatible ? '#2D3548' : '#1C1F28')
            .padding({ left: 12, right: 12 })
            .enabled(this.supported && this.busySlot === 0 && item.exists && item.compatible)
            .onClick(() => {
              this.handleLoad(item.slot);
            })

          Blank()

          Button('🗑')
            .type(ButtonType.Circle)
            .width(28)
            .height(28)
            .fontSize(12)
            .fontColor(item.exists ? '#FF7A7A' : '#4E5566')
            .backgroundColor(item.exists ? '#3A1D22' : '#1A1D24')
            .enabled(this.supported && this.busySlot === 0 && item.exists)
            .onClick(() => {
              this.pendingDeleteSlot = item.slot;
            })
        }
        .width('100%')
      }
      .layoutWeight(1)
      .alignItems(HorizontalAlign.Start)
    }
    .width('100%')
    .padding(10)
    .backgroundColor('#1A1E27')
    .borderRadius(12)
    .border({ width: 1, color: '#24FFFFFF' })
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      Column({ space: 10 }) {
        Row() {
          Text('即时存档（10 独立槽位，不影响游戏存档）')
            .fontSize(12)
            .fontColor('#9AA4B8')
            .layoutWeight(1)
          Button('刷新')
            .type(ButtonType.Capsule)
            .height(24)
            .fontSize(11)
            .fontColor('#D6DCF0')
            .backgroundColor('#252B3B')
            .padding({ left: 10, right: 10 })
            .onClick(() => {
              this.refreshSlots();
            })
        }
        .width('100%')

        if (!this.supported) {
          Column({ space: 6 }) {
            Text('当前引擎暂不支持即时存档')
              .fontSize(14)
              .fontWeight(FontWeight.Medium)
              .fontColor('#FFCA6C')
            Text('即时存档目前支持 System 4 引擎作品；System 3.5 / System 3 请使用游戏内存档功能。')
              .fontSize(12)
              .fontColor('#9AA4B8')
          }
          .width('100%')
          .padding(14)
          .backgroundColor('#2B2418')
          .borderRadius(12)
          .border({ width: 1, color: '#4DFFCA6C' })
        } else {
          Scroll() {
            Column({ space: 8 }) {
              ForEach(
                this.slots,
                (item: QuickSaveSlotItem) => {
                  this.buildSlotCard(item);
                },
                (item: QuickSaveSlotItem) => `${item.slot}_${item.exists ? 1 : 0}_${item.timestampMs}_${this.listRevision}`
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

      // Secondary confirmation dialog for trash delete
      if (this.pendingDeleteSlot > 0) {
        Column() {
          Column({ space: 14 }) {
            Text('确认删除即时存档')
              .fontSize(15)
              .fontWeight(FontWeight.Bold)
              .fontColor('#F2F4F8')

            Text(`确定要删除槽位 #${this.pendingDeleteSlot} 的即时存档吗？此操作无法撤销。`)
              .fontSize(13)
              .fontColor('#B8C0D0')
              .lineHeight(19)

            Row({ space: 10 }) {
              Button('取消')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(34)
                .fontSize(13)
                .fontColor('#D6DCF0')
                .backgroundColor('#2A3040')
                .onClick(() => {
                  this.pendingDeleteSlot = 0;
                })

              Button('确认删除')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(34)
                .fontSize(13)
                .fontColor('#FFFFFF')
                .backgroundColor('#C62828')
                .onClick(() => {
                  this.handleConfirmDelete();
                })
            }
            .width('100%')
          }
          .width('90%')
          .padding(18)
          .backgroundColor('#1E222E')
          .borderRadius(16)
          .border({ width: 1, color: '#40FF7A7A' })
        }
        .width('100%')
        .height('100%')
        .justifyContent(FlexAlign.Center)
        .alignItems(HorizontalAlign.Center)
        .backgroundColor('#B3000000')
        .borderRadius(12)
      }
    }
    .width('100%')
    .height('100%')
  }
}
