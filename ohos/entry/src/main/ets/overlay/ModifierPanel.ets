import { promptAction } from '@kit.ArkUI';
import { hilog } from '@kit.PerformanceAnalysisKit';
import alicehub from 'libalicehub_ohos.so';

const LOG_DOMAIN: number = 0xA11C;
const LOG_TAG: string = 'AliceHubModifier';

interface DynamicLockEntry {
  bit?: number;
  label?: string;
  enabled?: boolean;
}

interface DynamicActionEntry {
  label?: string;
  payload?: string;
  action?: string;
}

interface RawModifierState {
  inGame?: boolean;
  game?: string;
  gameId?: string;
  lockMask?: number;
  mask?: number;
  locks?: DynamicLockEntry[];
  actions?: DynamicActionEntry[];
  cheats?: DynamicActionEntry[];
}

interface RawLocksObject {
  gameId?: string;
  game?: string;
  mask?: number;
  lockMask?: number;
}

interface LockUpdatePayload {
  gameId: string;
  mask: number;
  lockMask: number;
}

class ModifierLockItem {
  bit: number;
  label: string;
  enabled: boolean;

  constructor(bit: number, label: string, enabled: boolean) {
    this.bit = bit;
    this.label = label;
    this.enabled = enabled;
  }
}

class ModifierActionItem {
  id: string;
  label: string;
  payloadJson: string;
  highRisk: boolean;

  constructor(id: string, label: string, payloadJson: string, highRisk: boolean = false) {
    this.id = id;
    this.label = label;
    this.payloadJson = payloadJson;
    this.highRisk = highRisk;
  }
}

class ModifierStatItem {
  key: string;
  label: string;
  value: string;

  constructor(key: string, label: string, value: string) {
    this.key = key;
    this.label = label;
    this.value = value;
  }
}

function defaultLocksForGame(gameId: string): ModifierLockItem[] {
  const id: string = gameId.trim().toLowerCase();
  if (id === 'rance10') {
    return [
      new ModifierLockItem(1 << 0, '我方全员满 HP', false),
      new ModifierLockItem(1 << 1, '无限 AP 行动点', false),
      new ModifierLockItem(1 << 2, '高连击 Combo', false),
      new ModifierLockItem(1 << 3, '锁定第 1 回合', false),
      new ModifierLockItem(1 << 4, '敌方一击必杀', false),
      new ModifierLockItem(1 << 5, '敌方零攻击力', false),
      new ModifierLockItem(1 << 6, '部队长必定暴击', false),
      new ModifierLockItem(1 << 7, '无限技能次数', false),
      new ModifierLockItem(1 << 8, '无限食券 / 宝箱', false),
      new ModifierLockItem(1 << 9, '最大全资源', false),
      new ModifierLockItem(1 << 10, '100% 宝箱掉落', false)
    ];
  }
  if (id === 'dohnadohna') {
    return [
      new ModifierLockItem(1 << 0, '我方全员满 HP', false),
      new ModifierLockItem(1 << 1, '我方全员满 MP', false),
      new ModifierLockItem(1 << 2, '我方全员满 VP', false),
      new ModifierLockItem(1 << 3, '敌方一击必杀', false),
      new ModifierLockItem(1 << 4, '无限资金', false),
      new ModifierLockItem(1 << 5, '无限 TP', false),
      new ModifierLockItem(1 << 6, '春销最佳状态', false),
      new ModifierLockItem(1 << 7, '春销计时冻结', false)
    ];
  }
  if (id === 'evenicle' || id === 'eveniclerance' || id === 'eveniclegaiden' || id === 'evenicle2' || id === 'evenicle2rance') {
    return [
      new ModifierLockItem(1 << 0, '禁止随机遇敌', false),
      new ModifierLockItem(1 << 1, '我方全员满 HP', false),
      new ModifierLockItem(1 << 2, '无限技能点', false),
      new ModifierLockItem(1 << 3, '无限 BP', false),
      new ModifierLockItem(1 << 4, '敌方 1 HP 秒杀', false),
      new ModifierLockItem(1 << 5, '无限所持金', false)
    ];
  }
  if (id === 'sengokurance') {
    return [
      new ModifierLockItem(1 << 0, '无限国库资金', false),
      new ModifierLockItem(1 << 1, '无限行动次数', false),
      new ModifierLockItem(1 << 2, '满满意度', false),
      new ModifierLockItem(1 << 3, '我方兵力常满', false),
      new ModifierLockItem(1 << 4, '敌方 1 兵秒杀', false),
      new ModifierLockItem(1 << 5, '武将无限行动', false)
    ];
  }
  if (id === 'rance01') {
    return [
      new ModifierLockItem(1 << 0, '满 HP', false),
      new ModifierLockItem(1 << 1, '敌方一击必杀', false),
      new ModifierLockItem(1 << 2, '无限金钱', false),
      new ModifierLockItem(1 << 3, '100% 掉落', false),
      new ModifierLockItem(1 << 4, '免疫异常状态', false)
    ];
  }
  if (id === 'rance02') {
    return [
      new ModifierLockItem(1 << 0, '全员满 HP/SP', false),
      new ModifierLockItem(1 << 1, '敌方一击必杀', false),
      new ModifierLockItem(1 << 2, '无限金钱', false),
      new ModifierLockItem(1 << 3, '无限道具', false),
      new ModifierLockItem(1 << 4, '禁止随机遇敌', false)
    ];
  }
  if (id === 'rance03') {
    return [
      new ModifierLockItem(1 << 0, '全员满 HP', false),
      new ModifierLockItem(1 << 1, '技能无冷却', false),
      new ModifierLockItem(1 << 2, '无限道具', false),
      new ModifierLockItem(1 << 3, '100% 掉落', false),
      new ModifierLockItem(1 << 4, '敌方一击必杀', false)
    ];
  }
  if (id === 'rance06') {
    return [
      new ModifierLockItem(1 << 0, '无限金钱', false),
      new ModifierLockItem(1 << 1, '我方满 HP 与行动力', false),
      new ModifierLockItem(1 << 2, '敌方 1 HP 秒杀', false),
      new ModifierLockItem(1 << 3, '无限消耗品', false),
      new ModifierLockItem(1 << 4, '最高开运值', false)
    ];
  }
  if (id === 'rance08') {
    return [
      new ModifierLockItem(1 << 0, '我方全员满 HP', false),
      new ModifierLockItem(1 << 1, '敌方一击必杀', false),
      new ModifierLockItem(1 << 2, '无限技能使用', false),
      new ModifierLockItem(1 << 3, '麦格农满值', false),
      new ModifierLockItem(1 << 4, '无限金钱', false),
      new ModifierLockItem(1 << 5, '禁止随机遇敌', false)
    ];
  }
  if (id === 'rance09') {
    return [
      new ModifierLockItem(1 << 0, '我方无敌满血', false),
      new ModifierLockItem(1 << 1, '敌方一击必杀', false),
      new ModifierLockItem(1 << 2, '我方无限行动', false),
      new ModifierLockItem(1 << 3, '100% 掉落', false),
      new ModifierLockItem(1 << 4, '无限资源', false)
    ];
  }
  if (id === 'daibanchou') {
    return [
      new ModifierLockItem(1 << 0, '无限资金', false),
      new ModifierLockItem(1 << 1, '部下满体力与精力', false),
      new ModifierLockItem(1 << 2, '部下满忠诚度', false),
      new ModifierLockItem(1 << 3, '锁定回合为 1', false)
    ];
  }
  if (id === 'daiteikoku') {
    return [
      new ModifierLockItem(1 << 0, '无限资源', false),
      new ModifierLockItem(1 << 1, '无限技术', false),
      new ModifierLockItem(1 << 2, '提督满 HP', false),
      new ModifierLockItem(1 << 3, '我方无限行动', false),
      new ModifierLockItem(1 << 4, '我方星域满治安', false)
    ];
  }
  if (id === 'escalayer' || id === 'escalayer_reboot' || id === 'escalayerreboot') {
    return [
      new ModifierLockItem(1 << 0, '满 HP', false),
      new ModifierLockItem(1 << 1, '性欲槽最大', false),
      new ModifierLockItem(1 << 2, '敌方一击必杀', false),
      new ModifierLockItem(1 << 3, '满好感度', false)
    ];
  }
  return [];
}

interface ActionResponsePayload {
  ok?: boolean;
  error?: string;
}

function defaultActionsForGame(gameId: string): ModifierActionItem[] {
  const id: string = gameId.trim().toLowerCase();
  if (id === 'rance10') {
    return [
      new ModifierActionItem('r10_heal', '我方回满 HP', '{"refillPartyHp":true}'),
      new ModifierActionItem('r10_ap', '战斗 AP 设为 99', '{"battleAp":99}'),
      new ModifierActionItem('r10_weaken', '敌方削弱', '{"weakenEnemy":true}'),
      new ModifierActionItem('r10_kill', '敌方一击秒杀', '{"killEnemy":true}', true),
      new ModifierActionItem('r10_boost', '全员恢复并强化', '{"cureAndBoostLeaders":true}', true)
    ];
  }
  if (id === 'dohnadohna') {
    return [
      new ModifierActionItem('dd_heal', '全员回满 HP / MP / VP', '{"ddCheatPartyFullHeal":true,"ddBattleHealAllies":true}'),
      new ModifierActionItem('dd_1hp', '敌方 HP 设为 1', '{"ddBattle1HpEnemies":true}'),
      new ModifierActionItem('dd_gold', '资金 +10 万', '{"ddCheatAddMoney":100000}'),
      new ModifierActionItem('dd_tp', 'TP 补满 99', '{"ddTp":99,"ddTpMax":99}'),
      new ModifierActionItem('dd_items', '持有道具补满 99', '{"ddCheatHeldItems99":true}', true)
    ];
  }
  if (id === 'sengokurance') {
    return [
      new ModifierActionItem('sr_gold', '国库资金 +10 万', '{"srAddGold":100000}'),
      new ModifierActionItem('sr_heal', '我方全员补满兵力', '{"srHealAllTroops":true}'),
      new ModifierActionItem('sr_1hp', '敌方兵力设为 1', '{"srBattle1HpEnemies":true}'),
      new ModifierActionItem('sr_ap', '恢复行动次数', '{"srRefillAp":true,"srResetAllActions":true}')
    ];
  }
  if (id === 'evenicle' || id === 'evenicle2' || id === 'evenicle_rance' ||
      id === 'evenicle2_rance' || id === 'evenicle_gaiden') {
    return [
      new ModifierActionItem('ev_heal', '全员回满 HP', '{"evCheatPartyFullHeal":true,"evBattleHealAllies":true}'),
      new ModifierActionItem('ev_1hp', '敌方 HP 设为 1', '{"evBattle1HpEnemies":true}'),
      new ModifierActionItem('ev_gold', '金钱 +10 万', '{"evCheatAddMoney":100000}'),
      new ModifierActionItem('ev_sp', '技能点补满 999', '{"evCheatPartySkillP999":true}')
    ];
  }
  if (id === 'rance01') {
    return [
      new ModifierActionItem('r01_heal', '全员回满 HP', '{"r01HealFull":true}'),
      new ModifierActionItem('r01_gold', '金钱 +10 万', '{"r01AddGold":100000}'),
      new ModifierActionItem('r01_chip', '上限芯片补满', '{"r01MaxChipCap":true}', true)
    ];
  }
  if (id === 'rance02') {
    return [
      new ModifierActionItem('r02_heal', '全员回满状态', '{"r02HealAll":true}'),
      new ModifierActionItem('r02_gold', '金钱 +10 万', '{"r02AddGold":100000}'),
      new ModifierActionItem('r02_items', '补给道具补满', '{"r02SupplyItems":true}')
    ];
  }
  if (id === 'rance03') {
    return [
      new ModifierActionItem('r03_heal', '全员回满状态', '{"r03HealAllParty":true}'),
      new ModifierActionItem('r03_gold', '金钱 +10 万', '{"r03AddGold":100000}'),
      new ModifierActionItem('r03_exp', '全员经验拉满', '{"r03MaxAllExp":true}', true)
    ];
  }
  if (id === 'rance08') {
    return [
      new ModifierActionItem('r08_heal', '全员回满 HP', '{"r08HealAllParty":true}'),
      new ModifierActionItem('r08_gold', '金钱 +10 万', '{"r08AddGold":100000}'),
      new ModifierActionItem('r08_mag', '麦格农补满', '{"r08MagnumMax":true}')
    ];
  }
  if (id === 'rance09') {
    return [
      new ModifierActionItem('r09_heal', '全员回满 HP', '{"r09HealAllParty":true}'),
      new ModifierActionItem('r09_gold', '金钱 +10 万', '{"r09AddGold":100000}'),
      new ModifierActionItem('r09_skill', '全员技能点拉满', '{"r09MaxAllSkillUp":true}', true)
    ];
  }
  return [];
}

function statLabelForKey(key: string): string {
  switch (key) {
    case 'gold':
    case 'money':
      return '资金 / 金钱';
    case 'turn':
      return '当前回合';
    case 'ap':
      return '行动点 (AP)';
    case 'tp':
      return 'TP';
    case 'food':
      return '食券';
    case 'resource':
      return '资源';
    case 'technology':
      return '技术';
    case 'credits':
      return '学分';
    case 'luck':
      return '开运值';
    case 'battleCount':
      return '战斗次数';
    case 'difficulty':
      return '难度';
    case 'partyHp':
      return '队伍 HP';
    case 'partyMaxHp':
      return '队伍最大 HP';
    case 'satisfaction':
      return '满意度';
    default:
      return key;
  }
}

@Component
export struct ModifierPanel {
  @Prop gameId: string = '';
  @Prop engine: string = 'xsystem4';
  @Prop accentColor: string = '#E14B86';

  @State detectedGame: string = '';
  @State inGame: boolean = false;
  @State lockMask: number = 0;
  @State locks: ModifierLockItem[] = [];
  @State actions: ModifierActionItem[] = [];
  @State stats: ModifierStatItem[] = [];
  @State rawStatePreview: string = '';
  @State customActionInput: string = '';
  @State showAdvanced: boolean = false;
  @State lastActionResult: string = '';

  private refreshTimerId: number = -1;

  aboutToAppear(): void {
    this.detectedGame = this.gameId;
    this.refreshState();
    this.refreshTimerId = setInterval(() => {
      this.refreshState();
    }, 1500);
  }

  aboutToDisappear(): void {
    if (this.refreshTimerId !== -1) {
      clearInterval(this.refreshTimerId);
      this.refreshTimerId = -1;
    }
  }

  private showToast(msg: string): void {
    try {
      promptAction.showToast({ message: msg, duration: 1800 });
    } catch (_err) {
      // Ignore
    }
  }

  private resolveTargetGameId(): string {
    if (this.detectedGame.length > 0) {
      return this.detectedGame;
    }
    return this.gameId;
  }

  private refreshState(): void {
    let rawStateText: string = '';
    let rawLocksText: string = '';
    try {
      rawStateText = alicehub.getModifierStateJson();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'getModifierStateJson error: %{public}s', msg);
    }
    try {
      rawLocksText = alicehub.getModifierLocksJson();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.warn(LOG_DOMAIN, LOG_TAG, 'getModifierLocksJson error: %{public}s', msg);
    }

    let resolvedGame: string = this.gameId;
    let resolvedInGame: boolean = false;
    let resolvedMask: number = this.lockMask;
    const dynamicLocks: ModifierLockItem[] = [];
    const dynamicActions: ModifierActionItem[] = [];
    const statItems: ModifierStatItem[] = [];

    if (rawStateText && rawStateText.trim().length > 0) {
      this.rawStatePreview = rawStateText.length > 480 ? rawStateText.substring(0, 480) + '…' : rawStateText;
      try {
        const stateObj: RawModifierState = JSON.parse(rawStateText) as RawModifierState;
        if (stateObj.inGame !== undefined) {
          resolvedInGame = stateObj.inGame === true;
        }
        if (stateObj.game !== undefined && stateObj.game.trim().length > 0) {
          resolvedGame = stateObj.game.trim();
        } else if (stateObj.gameId !== undefined && stateObj.gameId.trim().length > 0) {
          resolvedGame = stateObj.gameId.trim();
        }
        if (stateObj.lockMask !== undefined) {
          resolvedMask = Math.floor(stateObj.lockMask);
        } else if (stateObj.mask !== undefined) {
          resolvedMask = Math.floor(stateObj.mask);
        }
        if (stateObj.locks !== undefined && Array.isArray(stateObj.locks)) {
          for (let i = 0; i < stateObj.locks.length; i++) {
            const l: DynamicLockEntry = stateObj.locks[i];
            if (l.bit !== undefined && l.label !== undefined) {
              const en: boolean = l.enabled !== undefined ? l.enabled : ((resolvedMask & l.bit) !== 0);
              dynamicLocks.push(new ModifierLockItem(l.bit, l.label, en));
            }
          }
        }
        const rawActs: DynamicActionEntry[] | undefined = stateObj.actions !== undefined ? stateObj.actions : stateObj.cheats;
        if (rawActs !== undefined && Array.isArray(rawActs)) {
          for (let i = 0; i < rawActs.length; i++) {
            const act: DynamicActionEntry = rawActs[i];
            const payload: string = act.payload !== undefined ? act.payload : (act.action !== undefined ? act.action : '');
            if (act.label !== undefined && payload.length > 0) {
              dynamicActions.push(new ModifierActionItem('dyn_' + i.toString(), act.label, payload));
            }
          }
        }

        // Extract top-level scalar fields for live status summary cards
        const stateRec: Record<string, Object> = JSON.parse(rawStateText) as Record<string, Object>;
        const keys: string[] = Object.keys(stateRec);
        for (let i = 0; i < keys.length; i++) {
          const k: string = keys[i];
          if (k === 'inGame' || k === 'game' || k === 'gameId' || k === 'lockMask' || k === 'mask' ||
            k === 'locks' || k === 'actions' || k === 'cheats') {
            continue;
          }
          const v: Object = stateRec[k];
          if (typeof v === 'number' || typeof v === 'boolean' || (typeof v === 'string' && v.length > 0 && v.length <= 32)) {
            statItems.push(new ModifierStatItem(k, statLabelForKey(k), String(v)));
          }
          if (statItems.length >= 12) {
            break;
          }
        }
      } catch (err) {
        const msg: string = err instanceof Error ? err.message : String(err);
        hilog.warn(LOG_DOMAIN, LOG_TAG, 'parse stateJson warning: %{public}s', msg);
      }
    }

    if (rawLocksText && rawLocksText.trim().length > 0) {
      try {
        const locksObj: RawLocksObject = JSON.parse(rawLocksText) as RawLocksObject;
        if (locksObj.mask !== undefined) {
          resolvedMask = Math.floor(locksObj.mask);
        } else if (locksObj.lockMask !== undefined) {
          resolvedMask = Math.floor(locksObj.lockMask);
        } else {
          const lockMap: Record<string, Object> = JSON.parse(rawLocksText) as Record<string, Object>;
          const mappedVal: Object | undefined = lockMap[resolvedGame];
          if (mappedVal !== undefined && typeof mappedVal === 'number') {
            resolvedMask = Math.floor(mappedVal as number);
          }
        }
      } catch (_err) {
        // Ignore malformed locks JSON
      }
    }

    this.detectedGame = resolvedGame;
    this.inGame = resolvedInGame;
    this.lockMask = resolvedMask;
    this.stats = statItems;

    if (dynamicLocks.length > 0) {
      this.locks = dynamicLocks;
    } else {
      const defaults: ModifierLockItem[] = defaultLocksForGame(resolvedGame);
      for (let i = 0; i < defaults.length; i++) {
        defaults[i].enabled = (resolvedMask & defaults[i].bit) !== 0;
      }
      this.locks = defaults;
    }

    if (dynamicActions.length > 0) {
      this.actions = dynamicActions;
    } else {
      this.actions = defaultActionsForGame(resolvedGame);
    }
  }

  private toggleLockBit(bit: number, enabled: boolean): void {
    const nextMask: number = enabled ? (this.lockMask | bit) : (this.lockMask & (~bit));
    this.lockMask = nextMask;

    const updatedList: ModifierLockItem[] = [];
    for (let i = 0; i < this.locks.length; i++) {
      const item: ModifierLockItem = this.locks[i];
      updatedList.push(new ModifierLockItem(item.bit, item.label, (nextMask & item.bit) !== 0));
    }
    this.locks = updatedList;

    const payload: LockUpdatePayload = {
      gameId: this.resolveTargetGameId(),
      mask: nextMask,
      lockMask: nextMask
    };
    try {
      const ok: boolean = alicehub.setModifierLocksJson(JSON.stringify(payload));
      if (!ok) {
        this.showToast('写入锁定状态失败');
      }
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'setModifierLocksJson failed: %{public}s', msg);
      this.showToast('修改器锁定写入异常');
    }
  }

  private runAction(payloadJson: string, label: string): void {
    const trimmed: string = payloadJson.trim();
    if (trimmed.length === 0) {
      return;
    }
    try {
      const result: string = alicehub.applyModifierAction(trimmed);
      this.lastActionResult = result.length > 0 ? result : '{"ok":false}';
      let ok: boolean = true;
      let errText: string = '';
      if (result.length > 0) {
        try {
          const parsed: ActionResponsePayload = JSON.parse(result) as ActionResponsePayload;
          if (parsed.ok === false) {
            ok = false;
          }
          if (parsed.error !== undefined && parsed.error.length > 0) {
            errText = parsed.error;
          }
        } catch (_parseErr) {
          // Non-JSON response treated as raw result
        }
      }
      if (!ok) {
        this.showToast(errText.length > 0 ? (`执行失败：${errText}`) : (`当前引擎不支持：${label}`));
      } else {
        this.showToast(`已执行：${label}`);
      }
      this.refreshState();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'applyModifierAction failed: %{public}s', msg);
      this.showToast(`执行失败：${label}`);
    }
  }

  build() {
    Scroll() {
      Column({ space: 10 }) {
        // Live session status header
        Row({ space: 8 }) {
          Column({ space: 2 }) {
            Row({ space: 6 }) {
              Text(this.resolveTargetGameId().length > 0 ? this.resolveTargetGameId() : '实时修改器')
                .fontSize(13)
                .fontWeight(FontWeight.Bold)
                .fontColor('#F2F4F8')

              Text(this.inGame ? '运行中' : '等待进入游戏')
                .fontSize(10)
                .fontColor(this.inGame ? '#6AE0A7' : '#FFCA6C')
                .backgroundColor(this.inGame ? '#163526' : '#3B2D14')
                .padding({ left: 6, right: 6, top: 2, bottom: 2 })
                .borderRadius(4)
            }

            Text(`引擎：${this.engine} · 锁定掩码 0x${(this.lockMask >>> 0).toString(16).toUpperCase()}`)
              .fontSize(11)
              .fontColor('#9AA4B8')
          }
          .layoutWeight(1)
          .alignItems(HorizontalAlign.Start)

          Button('刷新')
            .type(ButtonType.Capsule)
            .height(26)
            .fontSize(11)
            .fontColor('#D6DCF0')
            .backgroundColor('#252B3B')
            .padding({ left: 10, right: 10 })
            .onClick(() => {
              this.refreshState();
            })
        }
        .width('100%')
        .padding(10)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })

        // Live stats chips
        if (this.stats.length > 0) {
          Column({ space: 6 }) {
            Text('实时状态')
              .fontSize(12)
              .fontWeight(FontWeight.Medium)
              .fontColor('#B8C0D0')
              .width('100%')

            Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
              ForEach(
                this.stats,
                (st: ModifierStatItem) => {
                  Row({ space: 4 }) {
                    Text(st.label)
                      .fontSize(11)
                      .fontColor('#8F9AB0')
                    Text(st.value)
                      .fontSize(11)
                      .fontWeight(FontWeight.Bold)
                      .fontColor('#F2F4F8')
                  }
                  .padding({ left: 8, right: 8, top: 4, bottom: 4 })
                  .backgroundColor('#232836')
                  .borderRadius(8)
                  .margin({ right: 6, bottom: 6 })
                },
                (st: ModifierStatItem) => st.key
              )
            }
            .width('100%')
          }
          .width('100%')
          .padding(10)
          .backgroundColor('#1A1E27')
          .borderRadius(12)
          .border({ width: 1, color: '#24FFFFFF' })
        }

        // Persistent locks
        if (this.locks.length > 0) {
          Column({ space: 6 }) {
            Text('数值锁定（每帧生效）')
              .fontSize(12)
              .fontWeight(FontWeight.Medium)
              .fontColor('#B8C0D0')
              .width('100%')

            ForEach(
              this.locks,
              (item: ModifierLockItem) => {
                Row() {
                  Text(item.label)
                    .fontSize(13)
                    .fontColor('#F2F4F8')
                    .layoutWeight(1)

                  Toggle({ type: ToggleType.Switch, isOn: item.enabled })
                    .selectedColor(this.accentColor)
                    .onChange((isOn: boolean) => {
                      this.toggleLockBit(item.bit, isOn);
                    })
                }
                .width('100%')
                .padding({ top: 4, bottom: 4 })
              },
              (item: ModifierLockItem) => `${item.bit}_${item.enabled ? 1 : 0}`
            )
          }
          .width('100%')
          .padding(12)
          .backgroundColor('#1A1E27')
          .borderRadius(12)
          .border({ width: 1, color: '#24FFFFFF' })
        }

        // Quick actions
        if (this.actions.length > 0) {
          Column({ space: 8 }) {
            Text('快捷修改操作')
              .fontSize(12)
              .fontWeight(FontWeight.Medium)
              .fontColor('#B8C0D0')
              .width('100%')

            Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
              ForEach(
                this.actions,
                (act: ModifierActionItem) => {
                  Button(act.label)
                    .type(ButtonType.Capsule)
                    .height(30)
                    .fontSize(12)
                    .fontColor('#FFFFFF')
                    .backgroundColor(act.highRisk ? '#8E2A3A' : '#2C354D')
                    .padding({ left: 12, right: 12 })
                    .margin({ right: 6, bottom: 6 })
                    .onClick(() => {
                      this.runAction(act.payloadJson, act.label);
                    })
                },
                (act: ModifierActionItem) => act.id
              )
            }
            .width('100%')
          }
          .width('100%')
          .padding(12)
          .backgroundColor('#1A1E27')
          .borderRadius(12)
          .border({ width: 1, color: '#24FFFFFF' })
        }

        // Advanced raw JSON console
        Column({ space: 8 }) {
          Row() {
            Text('高级 JSON 指令 / 状态')
              .fontSize(12)
              .fontColor('#9AA4B8')
              .layoutWeight(1)

            Button(this.showAdvanced ? '收起' : '展开')
              .type(ButtonType.Capsule)
              .height(24)
              .fontSize(11)
              .fontColor('#D6DCF0')
              .backgroundColor('#252B3B')
              .padding({ left: 10, right: 10 })
              .onClick(() => {
                this.showAdvanced = !this.showAdvanced;
              })
          }
          .width('100%')

          if (this.showAdvanced) {
            TextInput({ text: this.customActionInput, placeholder: '{"refillPartyHp":true}' })
              .fontSize(12)
              .fontColor('#F2F4F8')
              .backgroundColor('#11141C')
              .borderRadius(8)
              .height(36)
              .width('100%')
              .onChange((val: string) => {
                this.customActionInput = val;
              })

            Button('发送修改指令')
              .type(ButtonType.Capsule)
              .width('100%')
              .height(32)
              .fontSize(12)
              .fontColor('#FFFFFF')
              .backgroundColor(this.accentColor)
              .onClick(() => {
                this.runAction(this.customActionInput, '自定义指令');
              })

            if (this.lastActionResult.length > 0) {
              Text(`返回：${this.lastActionResult}`)
                .fontSize(11)
                .fontColor('#6AE0A7')
                .width('100%')
            }

            if (this.rawStatePreview.length > 0) {
              Text(this.rawStatePreview)
                .fontSize(10)
                .fontColor('#8892A6')
                .width('100%')
                .padding(8)
                .backgroundColor('#11141C')
                .borderRadius(6)
            }
          }
        }
        .width('100%')
        .padding(10)
        .backgroundColor('#1A1E27')
        .borderRadius(12)
        .border({ width: 1, color: '#24FFFFFF' })
      }
      .width('100%')
      .padding({ bottom: 12 })
    }
    .width('100%')
    .height('100%')
    .scrollBar(BarState.Auto)
  }
}
