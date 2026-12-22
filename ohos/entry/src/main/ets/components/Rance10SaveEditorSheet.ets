import { promptAction } from '@kit.ArkUI';
import alicehub from 'libalicehub_ohos.so';
import {
  accentOnSurface,
  contrastOnColor,
  createDefaultLightPalette,
  ThemePalette,
  tonalButtonBg
} from '../model/Theme';
import { SaveFileEntry } from '../model/Types';
import { isFilePath, joinPath } from '../services/FileUtil';
import { AndroidTopBar, CardDivider, SectionHeader, StatusChip, TonalIconBox } from './AndroidUiKit';

interface LocalSaveSummary {
  valid?: boolean;
  error?: string;
  comment?: string;
  turn?: number;
  chapter?: number;
  difficulty?: number;
  battleCount?: number;
  foodTicket?: number;
  honor?: number;
  friendPoint?: number;
  totalExp?: number;
  partyRank?: number;
  partyHp?: number;
  partyMaxHp?: number;
  partyAvailCount?: number;
  humanCount?: number;
  humanDead?: number;
  rareLuck?: number;
  curseTurn?: number;
  hannyZippo?: number;
  cardCount?: number;
  charCount?: number;
}

interface GlobalSaveSummary {
  hasGlobal?: boolean;
  hasCollection?: boolean;
  gamePlayCount?: number;
  itemStarRank?: number;
  unlockedCardCount?: number;
  charRankCount?: number;
  takeOverCardCount?: number;
  trophyCount?: number;
  leaderAtkRatio?: number;
  trophyExpBonus?: number;
  trophyStatusMaxPer?: number;
}

class SaveFieldSpec {
  key: string;
  label: string;

  constructor(key: string, label: string) {
    this.key = key;
    this.label = label;
  }
}

const LOCAL_FIELD_SPECS: SaveFieldSpec[] = [
  new SaveFieldSpec('turn', '回合数'),
  new SaveFieldSpec('difficulty', '难度'),
  new SaveFieldSpec('battleCount', '战斗次数'),
  new SaveFieldSpec('foodTicket', '食券'),
  new SaveFieldSpec('honor', '荣誉点数'),
  new SaveFieldSpec('friendPoint', '友好点数'),
  new SaveFieldSpec('totalExp', '总经验值'),
  new SaveFieldSpec('partyRank', '队伍 Rank'),
  new SaveFieldSpec('partyHp', '队伍当前 HP'),
  new SaveFieldSpec('partyMaxHp', '队伍最大 HP'),
  new SaveFieldSpec('partyAvailCount', '出战人数上限'),
  new SaveFieldSpec('humanCount', '人类总人口'),
  new SaveFieldSpec('humanDead', '人类死亡数'),
  new SaveFieldSpec('rareLuck', '稀有运气'),
  new SaveFieldSpec('curseTurn', '诅咒回合'),
  new SaveFieldSpec('hannyZippo', '哈尼打火机'),
  new SaveFieldSpec('allStatusPer', '全属性倍率 (%)')
];

const GLOBAL_FIELD_SPECS: SaveFieldSpec[] = [
  new SaveFieldSpec('gamePlayCount', '周目 / 通关次数'),
  new SaveFieldSpec('itemStarRank', '道具星级上限'),
  new SaveFieldSpec('setAllCharRank', '批量设置全角色 Rank (-1 不改)'),
  new SaveFieldSpec('setTakeOverCardCount', '批量设置继承卡数量 (-1 不改)'),
  new SaveFieldSpec('trophyExpBonus', '奖杯经验加成 (%)'),
  new SaveFieldSpec('trophyStatusMaxPer', '奖杯属性上限 (%)')
];

@Component
export struct Rance10SaveEditorSheet {
  @State private screenInset: number = 16;
  @Prop saveDir: string = '';
  @Prop saves: SaveFileEntry[] = [];
  @Prop accentHex: string = '#E14B86';
  @Prop palette: ThemePalette = createDefaultLightPalette();

  onClose: () => void = () => {};
  onSaved: () => void = () => {};

  @State private activeTab: string = 'local'; // 'local' | 'global'
  @State private selectedSavePath: string = '';
  @State private selectedSaveName: string = '';
  @State private localSummaryText: string = '请选择一个本地存档 (.asd)';
  @State private localValid: boolean = false;
  @State private localDraft: Record<string, string> = {};

  @State private globalSummaryText: string = '';
  @State private globalHasFiles: boolean = false;
  @State private globalDraft: Record<string, string> = {};

  aboutToAppear(): void {
    const localFiles: SaveFileEntry[] = this.localSaveCandidates();
    if (localFiles.length > 0) {
      this.loadLocalSave(localFiles[0]);
    }
    this.loadGlobalSave();
  }

  private resolvedAccent(): string {
    return this.accentHex.length > 0 ? this.accentHex : this.palette.accent;
  }

  private tunedAccent(): string {
    return accentOnSurface(this.resolvedAccent(), this.palette);
  }

  private localSaveCandidates(): SaveFileEntry[] {
    const out: SaveFileEntry[] = [];
    for (let i = 0; i < this.saves.length; i++) {
      const sv: SaveFileEntry = this.saves[i];
      const lower: string = sv.name.toLowerCase();
      if (lower.endsWith('.asd') && !lower.includes('global') && !lower.includes('collection') && !lower.includes('common')) {
        out.push(sv);
      }
    }
    return out;
  }

  private resolveGlobalPath(names: string[]): string {
    for (let i = 0; i < this.saves.length; i++) {
      const lower: string = this.saves[i].name.toLowerCase();
      for (let j = 0; j < names.length; j++) {
        if (lower === names[j]) {
          return this.saves[i].fullPath;
        }
      }
    }
    for (let j = 0; j < names.length; j++) {
      const candidate: string = joinPath(this.saveDir, names[j]);
      if (isFilePath(candidate)) {
        return candidate;
      }
    }
    return '';
  }

  private loadLocalSave(entry: SaveFileEntry): void {
    this.selectedSavePath = entry.fullPath;
    this.selectedSaveName = entry.relativePath;
    try {
      const raw: string = alicehub.readLocalSaveSummary(entry.fullPath);
      if (raw.length === 0) {
        this.localValid = false;
        this.localSummaryText = '无法解析该存档文件（未加载 libxsystem4 或格式不兼容）';
        return;
      }
      const parsed: LocalSaveSummary = JSON.parse(raw) as LocalSaveSummary;
      if (parsed.valid !== true) {
        this.localValid = false;
        this.localSummaryText = '解析失败：' + (parsed.error !== undefined ? parsed.error : '非兰斯10本地存档');
        return;
      }
      this.localValid = true;
      const comment: string = parsed.comment !== undefined ? parsed.comment.trim() : '';
      this.localSummaryText =
        (comment.length > 0 ? comment + ' · ' : '') +
        '卡牌 ' + (parsed.cardCount !== undefined ? parsed.cardCount.toString() : '0') +
        ' · 角色 ' + (parsed.charCount !== undefined ? parsed.charCount.toString() : '0');
      const next: Record<string, string> = {};
      next['turn'] = parsed.turn !== undefined ? parsed.turn.toString() : '0';
      next['difficulty'] = parsed.difficulty !== undefined ? parsed.difficulty.toString() : '1';
      next['battleCount'] = parsed.battleCount !== undefined ? parsed.battleCount.toString() : '0';
      next['foodTicket'] = parsed.foodTicket !== undefined ? parsed.foodTicket.toString() : '0';
      next['honor'] = parsed.honor !== undefined ? parsed.honor.toString() : '0';
      next['friendPoint'] = parsed.friendPoint !== undefined ? parsed.friendPoint.toString() : '0';
      next['totalExp'] = parsed.totalExp !== undefined ? parsed.totalExp.toString() : '0';
      next['partyRank'] = parsed.partyRank !== undefined ? parsed.partyRank.toString() : '0';
      next['partyHp'] = parsed.partyHp !== undefined ? parsed.partyHp.toString() : '0';
      next['partyMaxHp'] = parsed.partyMaxHp !== undefined ? parsed.partyMaxHp.toString() : '0';
      next['partyAvailCount'] = parsed.partyAvailCount !== undefined ? parsed.partyAvailCount.toString() : '4';
      next['humanCount'] = parsed.humanCount !== undefined ? parsed.humanCount.toString() : '300000';
      next['humanDead'] = parsed.humanDead !== undefined ? parsed.humanDead.toString() : '0';
      next['rareLuck'] = parsed.rareLuck !== undefined ? parsed.rareLuck.toString() : '0';
      next['curseTurn'] = parsed.curseTurn !== undefined ? parsed.curseTurn.toString() : '0';
      next['hannyZippo'] = parsed.hannyZippo !== undefined ? parsed.hannyZippo.toString() : '0';
      next['allStatusPer'] = '';
      this.localDraft = next;
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      this.localValid = false;
      this.localSummaryText = '读取异常：' + msg;
    }
  }

  private saveLocalEdits(): void {
    if (!this.localValid || this.selectedSavePath.length === 0) {
      return;
    }
    const payload: Record<string, number> = {};
    let count: number = 0;
    for (let i = 0; i < LOCAL_FIELD_SPECS.length; i++) {
      const k: string = LOCAL_FIELD_SPECS[i].key;
      const raw: string = this.localDraft[k] !== undefined ? this.localDraft[k].trim() : '';
      if (raw.length === 0) {
        continue;
      }
      const num: number = Number(raw);
      if (!Number.isNaN(num) && Number.isFinite(num)) {
        payload[k] = Math.trunc(num);
        count += 1;
      }
    }
    if (count === 0) {
      promptAction.showToast({ message: '没有有效的数值修改' });
      return;
    }
    try {
      const ok: boolean = alicehub.writeLocalSaveMod(this.selectedSavePath, JSON.stringify(payload));
      if (ok) {
        promptAction.showToast({ message: '已写入本地存档修改' });
        this.onSaved();
      } else {
        promptAction.showToast({ message: '写入本地存档失败' });
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      promptAction.showToast({ message: '写入失败：' + msg });
    }
  }

  private loadGlobalSave(): void {
    const globalPath: string = this.resolveGlobalPath(['globalsave.asd', 'global.asd']);
    const collPath: string = this.resolveGlobalPath(['collection.asd', 'trophy.asd']);
    try {
      const raw: string = alicehub.readGlobalSaveSummary(globalPath, collPath);
      if (raw.length === 0) {
        this.globalHasFiles = false;
        this.globalSummaryText = '未找到 GlobalSave.asd 或 Collection.asd';
        return;
      }
      const parsed: GlobalSaveSummary = JSON.parse(raw) as GlobalSaveSummary;
      this.globalHasFiles = parsed.hasGlobal === true || parsed.hasCollection === true;
      if (!this.globalHasFiles) {
        this.globalSummaryText = '当前存档目录尚未生成全局周目存档';
        return;
      }
      this.globalSummaryText =
        '已解锁卡牌 ' + (parsed.unlockedCardCount !== undefined ? parsed.unlockedCardCount.toString() : '0') +
        ' · 奖杯 ' + (parsed.trophyCount !== undefined ? parsed.trophyCount.toString() : '0');
      const next: Record<string, string> = {};
      next['gamePlayCount'] = parsed.gamePlayCount !== undefined ? parsed.gamePlayCount.toString() : '0';
      next['itemStarRank'] = parsed.itemStarRank !== undefined ? parsed.itemStarRank.toString() : '0';
      next['setAllCharRank'] = '-1';
      next['setTakeOverCardCount'] = '-1';
      next['trophyExpBonus'] = parsed.trophyExpBonus !== undefined ? parsed.trophyExpBonus.toString() : '0';
      next['trophyStatusMaxPer'] = parsed.trophyStatusMaxPer !== undefined ? parsed.trophyStatusMaxPer.toString() : '0';
      this.globalDraft = next;
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      this.globalHasFiles = false;
      this.globalSummaryText = '读取全局存档异常：' + msg;
    }
  }

  private saveGlobalEdits(): void {
    const globalPath: string = this.resolveGlobalPath(['globalsave.asd', 'global.asd']);
    const collPath: string = this.resolveGlobalPath(['collection.asd', 'trophy.asd']);
    const payload: Record<string, number> = {};
    let count: number = 0;
    for (let i = 0; i < GLOBAL_FIELD_SPECS.length; i++) {
      const k: string = GLOBAL_FIELD_SPECS[i].key;
      const raw: string = this.globalDraft[k] !== undefined ? this.globalDraft[k].trim() : '';
      if (raw.length === 0) {
        continue;
      }
      const num: number = Number(raw);
      if (!Number.isNaN(num) && Number.isFinite(num)) {
        payload[k] = Math.trunc(num);
        count += 1;
      }
    }
    if (count === 0) {
      promptAction.showToast({ message: '没有可写入的全局修改项' });
      return;
    }
    try {
      const ok: boolean = alicehub.writeGlobalSaveMod(globalPath, collPath, JSON.stringify(payload));
      if (ok) {
        promptAction.showToast({ message: '已写入全局周目存档修改' });
        this.loadGlobalSave();
        this.onSaved();
      } else {
        promptAction.showToast({ message: '写入全局存档失败' });
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      promptAction.showToast({ message: '写入失败：' + msg });
    }
  }

  build() {
    Column() {
      AndroidTopBar({
        titleText: '兰斯10 离线存档编辑器',
        palette: this.palette,
        screenInset: $screenInset,
        onBack: () => {
          this.onClose();
        }
      })

      Row({ space: 8 }) {
        Button('本地存档 (.asd)')
          .layoutWeight(1)
          .height(38)
          .fontSize(13.5)
          .fontWeight(this.activeTab === 'local' ? FontWeight.Bold : FontWeight.Medium)
          .fontColor(this.activeTab === 'local' ? contrastOnColor(this.tunedAccent()) : this.palette.textSecondary)
          .backgroundColor(this.activeTab === 'local' ? this.tunedAccent() : this.palette.surfaceVariant)
          .borderRadius(14)
          .onClick(() => {
            this.activeTab = 'local';
          })

        Button('全局 / 周目存档')
          .layoutWeight(1)
          .height(38)
          .fontSize(13.5)
          .fontWeight(this.activeTab === 'global' ? FontWeight.Bold : FontWeight.Medium)
          .fontColor(this.activeTab === 'global' ? contrastOnColor(this.tunedAccent()) : this.palette.textSecondary)
          .backgroundColor(this.activeTab === 'global' ? this.tunedAccent() : this.palette.surfaceVariant)
          .borderRadius(14)
          .onClick(() => {
            this.activeTab = 'global';
            this.loadGlobalSave();
          })
      }
      .width('100%')
      .padding({ left: this.screenInset, right: this.screenInset, top: 6, bottom: 6 })

      Scroll() {
        Column({ space: 12 }) {
          if (this.activeTab === 'local') {
            SectionHeader({
              headerTitle: '选择存档槽位',
              accentHex: this.resolvedAccent(),
              topSpacing: 2,
              palette: this.palette
            })

            Scroll() {
              Row({ space: 8 }) {
                ForEach(
                  this.localSaveCandidates(),
                  (sv: SaveFileEntry) => {
                    Button(sv.name)
                      .type(ButtonType.Capsule)
                      .height(32)
                      .fontSize(12)
                      .fontColor(this.selectedSavePath === sv.fullPath ? contrastOnColor(this.tunedAccent()) : this.palette.textPrimary)
                      .backgroundColor(this.selectedSavePath === sv.fullPath ? this.tunedAccent() : this.palette.surface)
                      .border({ width: 1, color: this.palette.cardBorder })
                      .padding({ left: 12, right: 12 })
                      .onClick(() => {
                        this.loadLocalSave(sv);
                      })
                  },
                  (sv: SaveFileEntry) => sv.fullPath
                )
              }
            }
            .scrollable(ScrollDirection.Horizontal)
            .scrollBar(BarState.Off)
            .width('100%')

            Column({ space: 8 }) {
              Row({ space: 10 }) {
                TonalIconBox({
                  iconRes: $r('app.media.ic_save'),
                  accentHex: this.resolvedAccent(),
                  palette: this.palette,
                  boxSize: 38,
                  glyphSize: 19,
                  boxRadius: 12
                })
                Column({ space: 2 }) {
                  Text(this.selectedSaveName.length > 0 ? this.selectedSaveName : '未选择存档')
                    .fontSize(15)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.palette.textPrimary)
                  Text(this.localSummaryText)
                    .fontSize(12)
                    .fontColor(this.palette.textSecondary)
                }
                .layoutWeight(1)
                .alignItems(HorizontalAlign.Start)

                StatusChip({
                  label: this.localValid ? '可编辑' : '不可用',
                  tone: this.localValid ? 'success' : 'neutral',
                  palette: this.palette,
                  chipFontSize: 11
                })
              }
              .width('100%')
            }
            .width('100%')
            .padding(14)
            .borderRadius(18)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })

            if (this.localValid) {
              Column({ space: 10 }) {
                ForEach(
                  LOCAL_FIELD_SPECS,
                  (f: SaveFieldSpec, idx: number) => {
                    Column() {
                      if (idx > 0) {
                        CardDivider({ palette: this.palette, insetHorizontal: 0 })
                      }
                      Row({ space: 10 }) {
                        Text(f.label)
                          .fontSize(13.5)
                          .fontColor(this.palette.textPrimary)
                          .layoutWeight(1)
                        TextInput({
                          text: this.localDraft[f.key] !== undefined ? this.localDraft[f.key] : '',
                          placeholder: '不修改'
                        })
                          .width(120)
                          .height(36)
                          .fontSize(13)
                          .type(InputType.Normal)
                          .fontColor(this.palette.textPrimary)
                          .backgroundColor(this.palette.surfaceVariant)
                          .borderRadius(10)
                          .onChange((v: string) => {
                            const next: Record<string, string> = {};
                            const keys: string[] = Object.keys(this.localDraft);
                            for (let j = 0; j < keys.length; j++) {
                              next[keys[j]] = this.localDraft[keys[j]];
                            }
                            next[f.key] = v;
                            this.localDraft = next;
                          })
                      }
                      .width('100%')
                      .padding({ top: 6, bottom: 6 })
                      .alignItems(VerticalAlign.Center)
                    }
                    .width('100%')
                  },
                  (f: SaveFieldSpec) => f.key
                )

                Button('保存本地存档修改')
                  .width('100%')
                  .height(44)
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(contrastOnColor(this.tunedAccent()))
                  .backgroundColor(this.tunedAccent())
                  .borderRadius(14)
                  .margin({ top: 6 })
                  .onClick(() => {
                    this.saveLocalEdits();
                  })
              }
              .width('100%')
              .padding(16)
              .borderRadius(20)
              .backgroundColor(this.palette.surface)
              .border({ width: 1, color: this.palette.cardBorder })
            }
          } else {
            Column({ space: 10 }) {
              Text(this.globalSummaryText.length > 0 ? this.globalSummaryText : '正在读取全局存档…')
                .fontSize(13)
                .fontColor(this.palette.textSecondary)
                .width('100%')

              if (this.globalHasFiles) {
                ForEach(
                  GLOBAL_FIELD_SPECS,
                  (f: SaveFieldSpec, idx: number) => {
                    Column() {
                      if (idx > 0) {
                        CardDivider({ palette: this.palette, insetHorizontal: 0 })
                      }
                      Row({ space: 10 }) {
                        Text(f.label)
                          .fontSize(13.5)
                          .fontColor(this.palette.textPrimary)
                          .layoutWeight(1)
                        TextInput({
                          text: this.globalDraft[f.key] !== undefined ? this.globalDraft[f.key] : '',
                          placeholder: '留空不改'
                        })
                          .width(120)
                          .height(36)
                          .fontSize(13)
                          .fontColor(this.palette.textPrimary)
                          .backgroundColor(this.palette.surfaceVariant)
                          .borderRadius(10)
                          .onChange((v: string) => {
                            const next: Record<string, string> = {};
                            const keys: string[] = Object.keys(this.globalDraft);
                            for (let j = 0; j < keys.length; j++) {
                              next[keys[j]] = this.globalDraft[keys[j]];
                            }
                            next[f.key] = v;
                            this.globalDraft = next;
                          })
                      }
                      .width('100%')
                      .padding({ top: 6, bottom: 6 })
                      .alignItems(VerticalAlign.Center)
                    }
                    .width('100%')
                  },
                  (f: SaveFieldSpec) => f.key
                )

                Button('保存全局存档修改')
                  .width('100%')
                  .height(44)
                  .fontSize(14.5)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(contrastOnColor(this.tunedAccent()))
                  .backgroundColor(this.tunedAccent())
                  .borderRadius(14)
                  .margin({ top: 6 })
                  .onClick(() => {
                    this.saveGlobalEdits();
                  })
              }
            }
            .width('100%')
            .padding(16)
            .borderRadius(20)
            .backgroundColor(this.palette.surface)
            .border({ width: 1, color: this.palette.cardBorder })
          }
        }
        .padding({ left: this.screenInset, right: this.screenInset, top: 8, bottom: 24 })
        .width('100%')
      }
      .align(Alignment.Top)
      .layoutWeight(1)
      .width('100%')
      .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.BOTTOM])
    }
    .width('100%')
    .height('100%')
    .backgroundColor(this.palette.background)
    .expandSafeArea([SafeAreaType.SYSTEM], [SafeAreaEdge.TOP, SafeAreaEdge.BOTTOM])
  }
}
