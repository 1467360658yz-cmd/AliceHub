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
import {
  CatalogCharGroupSpec,
  CatalogFieldSpec,
  CatalogGameEntry,
  findCatalogGame,
  normalizeModifierGameId
} from './ModifierCatalog';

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
  highRisk?: boolean;
}

interface RawModifierState {
  inGame?: boolean;
  game?: string;
  gameId?: string;
  isRance10?: boolean;
  isDohnaDohna?: boolean;
  isEvenicle?: boolean;
  isSengokuRance?: boolean;
  isRance01?: boolean;
  isRance02?: boolean;
  isRance03?: boolean;
  isRance08?: boolean;
  isRance09?: boolean;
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

interface ActionResponsePayload {
  ok?: boolean;
  error?: string;
}

interface RawSrItemEntry {
  id?: string;
  itemId?: number;
  name?: string;
  desc?: string;
  category?: string;
  type?: number;
  count?: number;
  maxCount?: number;
  found?: boolean;
  stackable?: boolean;
  owner?: string;
}

interface SrItemEditInner {
  itemId: number;
  count: number;
}

interface SrItemEditPayload {
  srItemEdit: SrItemEditInner;
}

interface ModItemEditInner {
  id: string;
  count: number;
}

interface ModItemEditPayload {
  modItemEdit: ModItemEditInner;
}

class SrItemCategoryTab {
  id: number;
  label: string;

  constructor(id: number, label: string) {
    this.id = id;
    this.label = label;
  }
}

class SrItemEntry {
  itemId: number;
  modId: string;
  category: string;
  name: string;
  desc: string;
  type: number;
  count: number;
  maxCount: number;
  found: boolean;
  stackable: boolean;
  owner: string;

  constructor(
    itemId: number,
    name: string,
    desc: string,
    type: number,
    count: number,
    found: boolean,
    stackable: boolean,
    owner: string,
    modId: string = '',
    maxCount: number = 99,
    category: string = ''
  ) {
    this.itemId = itemId;
    this.modId = modId;
    this.category = category;
    this.name = name;
    this.desc = desc;
    this.type = type;
    this.count = count;
    this.maxCount = maxCount > 0 ? maxCount : (stackable ? 99 : 1);
    this.found = found;
    this.stackable = stackable;
    this.owner = owner;
  }
}

const SR_ITEM_CATEGORIES: SrItemCategoryTab[] = [
  new SrItemCategoryTab(0, '全部'),
  new SrItemCategoryTab(1, '消耗品'),
  new SrItemCategoryTab(2, '可装备'),
  new SrItemCategoryTab(3, '固定装备'),
  new SrItemCategoryTab(9, '事件物品'),
  new SrItemCategoryTab(-1, '已持有')
];

function srItemTypeLabel(type: number): string {
  if (type === 1) {
    return '消耗品';
  }
  if (type === 2) {
    return '可装备';
  }
  if (type === 3) {
    return '固定装备';
  }
  if (type === 9) {
    return '事件物品';
  }
  return '其他';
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

class NumericFieldSpec {
  actionKey: string;
  stateKey: string;
  label: string;
  rangeHint: string;
  minVal: number;
  maxVal: number;
  defaultVal: number;

  constructor(
    actionKey: string,
    stateKey: string,
    label: string,
    rangeHint: string,
    minVal: number,
    maxVal: number,
    defaultVal: number
  ) {
    this.actionKey = actionKey;
    this.stateKey = stateKey;
    this.label = label;
    this.rangeHint = rangeHint;
    this.minVal = minVal;
    this.maxVal = maxVal;
    this.defaultVal = defaultVal;
  }
}

class NumericFormSpec {
  sectionTitle: string;
  fields: NumericFieldSpec[];

  constructor(sectionTitle: string, fields: NumericFieldSpec[]) {
    this.sectionTitle = sectionTitle;
    this.fields = fields;
  }
}

function isEvenicleId(id: string): boolean {
  return id === 'evenicle' ||
    id === 'eveniclerance' ||
    id === 'evenicle_rance' ||
    id === 'eveniclegaiden' ||
    id === 'evenicle_gaiden';
}

function isEvenicle2Id(id: string): boolean {
  return id === 'evenicle2' ||
    id === 'evenicle2rance' ||
    id === 'evenicle2_rance';
}

function isEscalayerRebootId(id: string): boolean {
  return id === 'escalayerreboot' || id === 'escalayer_reboot';
}

function makeExtraCheatAction(
  id: string,
  label: string,
  cheatKey: string,
  highRisk: boolean = false
): ModifierActionItem {
  const payload: Record<string, string> = {};
  payload['cheat'] = cheatKey;
  return new ModifierActionItem(id, label, JSON.stringify(payload), highRisk);
}

function makeExtraIntAction(
  id: string,
  label: string,
  fieldKey: string,
  value: number,
  highRisk: boolean = false
): ModifierActionItem {
  const payload: Record<string, number> = {};
  payload[fieldKey] = value;
  return new ModifierActionItem(id, label, JSON.stringify(payload), highRisk);
}

function parseStrictInt(raw: string): number | null {
  const s: string = raw.trim();
  if (s.length === 0) {
    return null;
  }
  let startIdx: number = 0;
  if (s.charAt(0) === '-') {
    if (s.length === 1) {
      return null;
    }
    startIdx = 1;
  }
  for (let i = startIdx; i < s.length; i++) {
    const code: number = s.charCodeAt(i);
    if (code < 48 || code > 57) {
      return null;
    }
  }
  const parsed: number = Number.parseInt(s, 10);
  if (Number.isNaN(parsed) || !Number.isFinite(parsed)) {
    return null;
  }
  return parsed;
}

class LiveCharEntry {
  targetId: number;
  scope: number;
  displayName: string;
  values: Record<string, number>;

  constructor(targetId: number, scope: number, displayName: string, values: Record<string, number>) {
    this.targetId = targetId;
    this.scope = scope;
    this.displayName = displayName;
    this.values = values;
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
      new ModifierLockItem(1 << 8, '无限悔棋打火机', false),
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
  if (isEvenicleId(id) || isEvenicle2Id(id)) {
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
  if (isEscalayerRebootId(id)) {
    return [
      new ModifierLockItem(1 << 0, '性欲槽与精力常满', false),
      new ModifierLockItem(1 << 1, '无限和平点与好感度', false),
      new ModifierLockItem(1 << 2, '强化模式常驻 (Boost)', false),
      new ModifierLockItem(1 << 3, '改造属性全满 (10)', false)
    ];
  }
  if (id === 'escalayer') {
    return [
      new ModifierLockItem(1 << 0, '满 HP', false),
      new ModifierLockItem(1 << 1, '性欲槽最大', false),
      new ModifierLockItem(1 << 2, '敌方一击必杀', false),
      new ModifierLockItem(1 << 3, '满好感度', false)
    ];
  }
  if (id === 'rance41' || id === 'rance41_eng' || id === 'rance42' || id === 'rance42_eng') {
    return [
      new ModifierLockItem(1 << 0, '我方全员满血恢复', false),
      new ModifierLockItem(1 << 1, '敌方 1 HP 秒杀', false)
    ];
  }
  if (id === 'gakuenking' || id === 'gakuen_king') {
    return [
      new ModifierLockItem(1 << 0, '我方部队满兵力', false),
      new ModifierLockItem(1 << 1, '敌方一击必杀', false),
      new ModifierLockItem(1 << 2, '无限资金', false)
    ];
  }
  const cat: CatalogGameEntry | null = findCatalogGame(id);
  if (cat !== null && cat.locks.length > 0) {
    const out: ModifierLockItem[] = [];
    for (let i = 0; i < cat.locks.length; i++) {
      out.push(new ModifierLockItem(cat.locks[i].bit, cat.locks[i].label, false));
    }
    return out;
  }
  return [];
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
      new ModifierActionItem('sr_ap', '恢复行动次数', '{"srRefillAp":true,"srResetAllActions":true}'),
      new ModifierActionItem('sr_boost', '全军武将超强化', '{"srBoostAllParty":true}', true),
      new ModifierActionItem('sr_all_cons', '全部消耗品 ×99', '{"srGiveAllConsumables":true}', true),
      new ModifierActionItem('sr_all_eq', '全部普通装备', '{"srGiveAllEquips":true}', true)
    ];
  }
  if (isEvenicleId(id)) {
    return [
      new ModifierActionItem('ev_heal', '全员回满 HP', '{"evCheatPartyFullHeal":true,"evBattleHealAllies":true}'),
      new ModifierActionItem('ev_1hp', '敌方 HP 设为 1', '{"evBattle1HpEnemies":true}'),
      new ModifierActionItem('ev_gold', '金钱 +10 万', '{"evCheatAddMoney":100000}'),
      new ModifierActionItem('ev_sp', '技能点补满 999', '{"evCheatPartySkillP999":true}', true)
    ];
  }
  if (isEvenicle2Id(id)) {
    return [
      makeExtraCheatAction('ev2_heal', '全员回满 HP / BP', 'fullHeal'),
      makeExtraCheatAction('ev2_1hp', '敌方 HP 设为 1', 'enemy1Hp'),
      makeExtraIntAction('ev2_gold', '金钱 +10 万', 'addGold', 100000),
      makeExtraCheatAction('ev2_items', '持有道具补满 99', 'maxItems', true)
    ];
  }
  if (isEscalayerRebootId(id)) {
    return [
      makeExtraCheatAction('er_heal', '性欲精力回满并开启 Boost', 'fullHeal'),
      makeExtraIntAction('er_peace', '和平点 +1 万', 'addPeace', 10000),
      makeExtraCheatAction('er_boost', '全属性与资源拉满', 'boostAll', true)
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
      new ModifierActionItem('r02_items', '补给道具补满', '{"r02SupplyItems":true}', true),
      new ModifierActionItem('r02_enc_clear', '清空遇敌计数', '{"r02EncountClear":true}'),
      new ModifierActionItem('r02_enc_trig', '下一步强制遇敌', '{"r02EncountTrigger":true}'),
      new ModifierActionItem('r02_gallery', '解锁全 CG 与通关标记', '{"r02UnlockGallery":true}', true)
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
  if (id === 'rance41' || id === 'rance41_eng') {
    return [
      new ModifierActionItem('r41_heal', '我方全员满血恢复', 'r41_heal'),
      new ModifierActionItem('r41_enemy_onehit', '敌方 HP 设为 1', 'r41_enemy_onehit'),
      new ModifierActionItem('r41_items_max', '补给道具补满 99', 'r41_items_max'),
      new ModifierActionItem('r41_exp_max', '经验值拉满升级', 'r41_exp_max'),
      new ModifierActionItem('r41_stats_boost', '全员属性大幅强化', 'r41_stats_boost', true)
    ];
  }
  if (id === 'rance42' || id === 'rance42_eng') {
    return [
      new ModifierActionItem('r42_heal', '我方全员满血恢复', 'r42_heal'),
      new ModifierActionItem('r42_enemy_onehit', '敌方 HP 设为 1', 'r42_enemy_onehit'),
      new ModifierActionItem('r42_items_max', '补给道具补满 99', 'r42_items_max'),
      new ModifierActionItem('r42_exp_max', '经验值拉满升级', 'r42_exp_max'),
      new ModifierActionItem('r42_stats_boost', '全员属性大幅强化', 'r42_stats_boost', true)
    ];
  }
  if (id === 'gakuenking' || id === 'gakuen_king') {
    return [
      new ModifierActionItem('gk_money_add', '资金 +10000', 'gk_money_add=10000'),
      new ModifierActionItem('gk_money_max', '资金拉满 60000', 'gk_money_max'),
      new ModifierActionItem('gk_troops_fill', '我方部队补满兵力', 'gk_troops_fill'),
      new ModifierActionItem('gk_reserve_add', '预备兵 +100', 'gk_reserve_add=100'),
      new ModifierActionItem('gk_enemy_onehit', '敌方兵力设为 1', 'gk_enemy_onehit'),
      new ModifierActionItem('gk_items_max', '持有道具补满 99', 'gk_items_max'),
      new ModifierActionItem('gk_stats_boost', '我方属性大幅强化', 'gk_stats_boost', true)
    ];
  }
  const cat: CatalogGameEntry | null = findCatalogGame(id);
  if (cat !== null && cat.actions.length > 0) {
    const out: ModifierActionItem[] = [];
    for (let i = 0; i < cat.actions.length; i++) {
      out.push(new ModifierActionItem(
        cat.actions[i].actionId,
        cat.actions[i].label,
        cat.actions[i].payload,
        cat.actions[i].highRisk
      ));
    }
    return out;
  }
  return [];
}

function numericFormForGame(gameId: string): NumericFormSpec | null {
  const id: string = gameId.trim().toLowerCase();
  if (id === 'dohnadohna') {
    return new NumericFormSpec('经营与资源', [
      new NumericFieldSpec('ddMoney', 'money', '持有资金', '0~999999999', 0, 999999999, 0),
      new NumericFieldSpec('ddTurn', 'turn', '当前天数', '1~99999', 1, 99999, 1),
      new NumericFieldSpec('ddTp', 'tp', '当前调教点 TP', '0~99', 0, 99, 0),
      new NumericFieldSpec('ddTpMax', 'tpMax', '调教点上限', '1~99', 1, 99, 3),
      new NumericFieldSpec('ddWorkerLimit', 'workerLimit', '店面单间上限', '1~10', 1, 10, 5)
    ]);
  }
  if (id === 'rance10') {
    return new NumericFormSpec('战斗与资源数值', [
      new NumericFieldSpec('turn', 'turn', '当前回合', '1~999', 1, 999, 1),
      new NumericFieldSpec('difficulty', 'difficulty', '游戏难度', '0~10', 0, 10, 1),
      new NumericFieldSpec('battleAp', 'battleAp', '战斗 AP', '0~99', 0, 99, 0),
      new NumericFieldSpec('foodTicket', 'foodTicket', '食券数量', '0~99999', 0, 99999, 0),
      new NumericFieldSpec('honor', 'honor', '勋章数量', '0~99999', 0, 99999, 0),
      new NumericFieldSpec('friendPoint', 'friendPoint', '友情点数', '0~99999', 0, 99999, 0),
      new NumericFieldSpec('totalExp', 'totalExp', '累计经验值', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('partyRank', 'partyRank', '部队等级', '1~999', 1, 999, 1),
      new NumericFieldSpec('itemStar', 'itemStar', '装备星级加成', '0~99', 0, 99, 0),
      new NumericFieldSpec('hannyZippo', 'hannyZippo', '悔棋打火机次数', '0~99', 0, 99, 0),
      new NumericFieldSpec('partyHp', 'partyHp', '部队当前生命', '0~9999999', 0, 9999999, 1000),
      new NumericFieldSpec('partyMaxHp', 'partyMaxHp', '部队最大生命', '1~9999999', 1, 9999999, 1000),
      new NumericFieldSpec('humanCount', 'humanCount', '人类存活人口', '0~9999999', 0, 9999999, 300000)
    ]);
  }
  if (id === 'sengokurance') {
    return new NumericFormSpec('内政与国库数值', [
      new NumericFieldSpec('srGold', 'gold', '国库资金 GOLD', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('srAp', 'ap', '当前行动次数 AP', '0~99', 0, 99, 0),
      new NumericFieldSpec('srApMax', 'apMax', '最大行动次数', '1~99', 1, 99, 3),
      new NumericFieldSpec('srSatisfaction', 'satisfaction', '满足度', '0~999', 0, 999, 0),
      new NumericFieldSpec('srTroopLimit', 'troopLimit', '个人兵数上限', '1~99999', 1, 99999, 0)
    ]);
  }
  if (isEvenicleId(id)) {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('evMoney', 'money', '所持金 GOLD', '0~999999999', 0, 999999999, 0)
    ]);
  }
  if (isEvenicle2Id(id)) {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('gold', 'gold', '所持金 GOLD', '0~999999999', 0, 999999999, 0)
    ]);
  }
  if (id === 'rance01') {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('r01Gold', 'gold', '所持金 GOLD', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('r01Level', 'level', '当前等级 Lv', '1~999', 1, 999, 1),
      new NumericFieldSpec('r01MaxLevelCap', 'maxLevel', '等级上限 MaxLv', '1~999', 1, 999, 10),
      new NumericFieldSpec('r01Exp', 'exp', '经验值 EXP', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('r01Hp', 'hp', '当前 HP', '0~99999', 0, 99999, 0),
      new NumericFieldSpec('r01MaxHp', 'maxHp', '最大 HP', '1~99999', 1, 99999, 0),
      new NumericFieldSpec('r01Luck', 'luck', '幸运 Luck', '0~999', 0, 999, 0)
    ]);
  }
  if (id === 'rance02') {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('r02Gold', 'gold', '所持金 GOLD', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('r02Karma', 'karma', '因果律 Karma', '0~9999', 0, 9999, 0),
      new NumericFieldSpec('r02EncountRate', 'encountRate', '遇敌率 %', '0~300', 0, 300, 100)
    ]);
  }
  if (id === 'rance03') {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('r03Gold', 'gold', '所持金 GOLD', '0~99999999', 0, 99999999, 0)
    ]);
  }
  if (id === 'rance08') {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('r08Gold', 'gold', '所持金 GOLD', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('r08Fame', 'fame', '当前声望 Fame', '0~99999', 0, 99999, 0),
      new NumericFieldSpec('r08FameMax', 'fameMax', '声望上限 FameMax', '0~99999', 0, 99999, 0)
    ]);
  }
  if (id === 'rance09') {
    return new NumericFormSpec('角色与金钱数值', [
      new NumericFieldSpec('r09Gold', 'gold', '军资金 GOLD', '0~99999999', 0, 99999999, 0),
      new NumericFieldSpec('r09SeimaPoint', 'seimaPoint', '圣魔点数 SeimaPt', '0~99999', 0, 99999, 0),
      new NumericFieldSpec('r09SeimaStone', 'seimaStone', '圣魔石 SeimaStone', '0~9999', 0, 9999, 0)
    ]);
  }
  const cat: CatalogGameEntry | null = findCatalogGame(id);
  if (cat !== null && cat.resources.length > 0) {
    const flds: NumericFieldSpec[] = [];
    for (let i = 0; i < cat.resources.length; i++) {
      const cf: CatalogFieldSpec = cat.resources[i];
      flds.push(new NumericFieldSpec(cf.actionKey, cf.stateKey, cf.label, cf.rangeHint, cf.minVal, cf.maxVal, cf.defaultVal));
    }
    return new NumericFormSpec('数值与资源', flds);
  }
  return null;
}

function statLabelForKey(key: string): string {
  switch (key) {
    case 'gold':
    case 'money':
      return '资金 / 金钱';
    case 'turn':
      return '回合 / 天数';
    case 'ap':
    case 'battleAp':
      return '行动点 (AP)';
    case 'apMax':
      return 'AP 上限';
    case 'tp':
      return '调教点 TP';
    case 'tpMax':
      return 'TP 上限';
    case 'workerLimit':
      return '单间上限';
    case 'food':
    case 'foodTicket':
      return '食券';
    case 'honor':
      return '勋章';
    case 'friendPoint':
      return '友情点';
    case 'partyRank':
      return '部队等级';
    case 'humanCount':
      return '人类存活';
    case 'resource':
      return '资源';
    case 'technology':
      return '技术';
    case 'credits':
      return '学分';
    case 'luck':
      return '幸运';
    case 'karma':
      return '因果律';
    case 'encountRate':
      return '遇敌率%';
    case 'fame':
      return '声望';
    case 'magnum':
      return '魔剑蓄力';
    case 'seimaPoint':
      return '圣魔点';
    case 'seimaStone':
      return '圣魔石';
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
    case 'troopLimit':
      return '兵数上限';
    case 'hp':
      return '当前 HP';
    case 'hpMax':
      return '最大 HP';
    case 'life':
      return '生命值';
    case 'lifeMax':
      return '最大生命';
    case 'spirit':
      return '气力';
    case 'reserve':
      return '预备兵';
    case 'peace':
      return '和平点';
    case 'love':
      return '好感度';
    case 'libido':
      return '性欲槽';
    case 'energy':
      return '精力';
    case 'shield':
      return '护盾';
    default:
      return key;
  }
}

@Component
export struct ModifierPanel {
  @Prop gameId: string = '';
  @Prop engine: string = 'xsystem4';
  @Prop palette: ThemePalette = createDefaultLightPalette();
  @Prop accentColor: string = '#E14B86';

  @State detectedGame: string = '';
  @State inGame: boolean = false;
  @State lockMask: number = 0;
  @State locks: ModifierLockItem[] = [];
  @State actions: ModifierActionItem[] = [];
  @State stats: ModifierStatItem[] = [];
  @State numericSectionTitle: string = '';
  @State numericFields: NumericFieldSpec[] = [];
  @State numericFormRevision: number = 0;
  @State srItems: SrItemEntry[] = [];
  @State srItemSearch: string = '';
  @State srItemCategory: number = 0;
  @State editingSrItem: SrItemEntry | null = null;
  @State editingSrItemName: string = '';
  @State editingSrItemMax: number = 99;
  @State editingSrItemCountText: string = '';
  @State pendingHighRiskLabel: string = '';
  @State pendingHighRiskPayload: string = '';
  @State rawStatePreview: string = '';
  @State customActionInput: string = '';
  @State cheatCodeInput: string = '';
  @State charGroups: CatalogCharGroupSpec[] = [];
  @State activeCharGroupIdx: number = 0;
  @State charEntries: LiveCharEntry[] = [];
  @State selectedCharTargetId: number = -1;
  @State selectedCharScope: number = -1;
  @State charFormRevision: number = 0;
  @State showAdvanced: boolean = false;
  @State lastActionResult: string = '';

  private refreshTimerId: number = -1;
  private actionRefreshTimerId: number = -1;
  private disposed: boolean = false;
  private lastFormGameId: string = '';
  private liveValues: Map<string, number> = new Map<string, number>();
  private draftValues: Map<string, string> = new Map<string, string>();
  private editedFields: Set<string> = new Set<string>();
  private charDraftValues: Map<string, string> = new Map<string, string>();
  private charEditedFields: Set<string> = new Set<string>();
  private lastParsedStateRec: Record<string, Object> | null = null;

  aboutToAppear(): void {
    this.disposed = false;
    this.detectedGame = this.gameId;
    this.refreshState();
    this.refreshTimerId = setInterval(() => {
      if (!this.disposed) {
        this.refreshState();
      }
    }, 1500);
  }

  aboutToDisappear(): void {
    this.disposed = true;
    if (this.refreshTimerId !== -1) {
      clearInterval(this.refreshTimerId);
      this.refreshTimerId = -1;
    }
    if (this.actionRefreshTimerId !== -1) {
      clearTimeout(this.actionRefreshTimerId);
      this.actionRefreshTimerId = -1;
    }
  }

  private scheduleDelayedRefresh(): void {
    if (this.actionRefreshTimerId !== -1) {
      clearTimeout(this.actionRefreshTimerId);
      this.actionRefreshTimerId = -1;
    }
    this.actionRefreshTimerId = setTimeout(() => {
      this.actionRefreshTimerId = -1;
      if (!this.disposed) {
        this.refreshState();
      }
    }, 200);
  }

  private readableAccent(): string {
    return accentOnSurface(this.accentColor, this.palette);
  }

  private accentInk(): string {
    return contrastOnColor(this.accentColor);
  }

  private showToast(msg: string): void {
    try {
      promptAction.showToast({ message: msg, duration: 2000 });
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

  private detectGameFromFlags(stateObj: RawModifierState, fallback: string): string {
    if (stateObj.game !== undefined && stateObj.game.trim().length > 0) {
      return stateObj.game.trim();
    }
    if (stateObj.gameId !== undefined && stateObj.gameId.trim().length > 0) {
      return stateObj.gameId.trim();
    }
    if (stateObj.isDohnaDohna === true) {
      return 'dohnadohna';
    }
    if (stateObj.isRance10 === true) {
      return 'rance10';
    }
    if (stateObj.isSengokuRance === true) {
      return 'sengokurance';
    }
    if (stateObj.isEvenicle === true) {
      return 'evenicle';
    }
    if (stateObj.isRance01 === true) {
      return 'rance01';
    }
    if (stateObj.isRance02 === true) {
      return 'rance02';
    }
    if (stateObj.isRance03 === true) {
      return 'rance03';
    }
    if (stateObj.isRance08 === true) {
      return 'rance08';
    }
    if (stateObj.isRance09 === true) {
      return 'rance09';
    }
    return fallback;
  }

  private syncNumericFormFromState(gameId: string, stateRec: Record<string, Object> | null): void {
    const normGame: string = gameId.trim().toLowerCase();
    const form: NumericFormSpec | null = numericFormForGame(normGame);
    if (normGame !== this.lastFormGameId) {
      this.lastFormGameId = normGame;
      this.editedFields.clear();
      this.liveValues.clear();
      this.draftValues.clear();
      this.numericSectionTitle = form !== null ? form.sectionTitle : '';
      this.numericFields = form !== null ? form.fields : [];
      if (form !== null) {
        for (let i = 0; i < form.fields.length; i++) {
          const f: NumericFieldSpec = form.fields[i];
          const liveNum: number = this.extractLiveInt(stateRec, f.stateKey, f.defaultVal);
          this.liveValues.set(f.actionKey, liveNum);
          this.draftValues.set(f.actionKey, liveNum.toString());
        }
      }
      this.numericFormRevision += 1;
      return;
    }

    if (form === null) {
      return;
    }

    let untouchedChanged: boolean = false;
    for (let i = 0; i < this.numericFields.length; i++) {
      const f: NumericFieldSpec = this.numericFields[i];
      const prevLive: number | undefined = this.liveValues.get(f.actionKey);
      const fallback: number = prevLive !== undefined ? prevLive : f.defaultVal;
      const liveNum: number = this.extractLiveInt(stateRec, f.stateKey, fallback);
      this.liveValues.set(f.actionKey, liveNum);
      if (!this.editedFields.has(f.actionKey)) {
        const nextText: string = liveNum.toString();
        if (this.draftValues.get(f.actionKey) !== nextText) {
          this.draftValues.set(f.actionKey, nextText);
          untouchedChanged = true;
        }
      }
    }
    if (untouchedChanged && this.editedFields.size === 0) {
      this.numericFormRevision += 1;
    }
  }

  private extractLiveInt(stateRec: Record<string, Object> | null, stateKey: string, fallback: number): number {
    if (stateRec === null) {
      return fallback;
    }
    const raw: Object | undefined = stateRec[stateKey];
    if (raw !== undefined && typeof raw === 'number' && !Number.isNaN(raw as number)) {
      return Math.round(raw as number);
    }
    return fallback;
  }

  private getFieldDraft(field: NumericFieldSpec): string {
    const val: string | undefined = this.draftValues.get(field.actionKey);
    if (val !== undefined) {
      return val;
    }
    return field.defaultVal.toString();
  }

  private getFieldDraftReactive(field: NumericFieldSpec): string {
    const _rev: number = this.numericFormRevision;
    const val: string | undefined = this.draftValues.get(field.actionKey);
    if (val !== undefined) {
      return _rev >= 0 ? val : val;
    }
    return field.defaultVal.toString();
  }

  private getStatValue(statKey: string, fallback: string): string {
    for (let i = 0; i < this.stats.length; i++) {
      if (this.stats[i].key === statKey) {
        return this.stats[i].value;
      }
    }
    return fallback;
  }

  private resetNumericForm(): void {
    this.editedFields.clear();
    for (let i = 0; i < this.numericFields.length; i++) {
      const f: NumericFieldSpec = this.numericFields[i];
      const liveNum: number | undefined = this.liveValues.get(f.actionKey);
      const nextVal: number = liveNum !== undefined ? liveNum : f.defaultVal;
      this.draftValues.set(f.actionKey, nextVal.toString());
    }
    this.numericFormRevision += 1;
    this.showToast('已重置为当前游戏数值');
  }

  private applyNumericForm(): void {
    const payload: Record<string, number> = {};
    let modifiedCount: number = 0;

    for (let i = 0; i < this.numericFields.length; i++) {
      const f: NumericFieldSpec = this.numericFields[i];
      const rawText: string = this.getFieldDraft(f).trim();
      if (rawText.length === 0) {
        continue;
      }
      const parsed: number | null = parseStrictInt(rawText);
      if (parsed === null || parsed < f.minVal || parsed > f.maxVal) {
        this.showToast(`「${f.label}」请输入 ${f.minVal}~${f.maxVal} 的有效整数`);
        return;
      }
      const orig: number | undefined = this.liveValues.get(f.actionKey);
      if (orig === undefined || parsed !== orig) {
        payload[f.actionKey] = parsed;
        modifiedCount += 1;
      }
    }

    if (modifiedCount === 0) {
      this.showToast('未检测到修改项');
      return;
    }

    const appliedKeys: string[] = Object.keys(payload);
    for (let i = 0; i < appliedKeys.length; i++) {
      const k: string = appliedKeys[i];
      const nextVal: number = payload[k];
      this.liveValues.set(k, nextVal);
      this.draftValues.set(k, nextVal.toString());
    }
    this.editedFields.clear();
    this.runAction(JSON.stringify(payload), this.numericSectionTitle);
    this.numericFormRevision += 1;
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
    let parsedStateRec: Record<string, Object> | null = null;

    if (rawStateText && rawStateText.trim().length > 0) {
      this.rawStatePreview = rawStateText.length > 480 ? rawStateText.substring(0, 480) + '…' : rawStateText;
      try {
        const parsedState: Object = JSON.parse(rawStateText) as Object;
        const stateObj: RawModifierState = parsedState as RawModifierState;
        const stateRec: Record<string, Object> = parsedState as Record<string, Object>;
        parsedStateRec = stateRec;
        if (stateObj.inGame !== undefined) {
          resolvedInGame = stateObj.inGame === true;
        }
        resolvedGame = this.detectGameFromFlags(stateObj, resolvedGame);
        if (stateObj.lockMask !== undefined) {
          resolvedMask = Math.floor(stateObj.lockMask);
        } else if (stateObj.mask !== undefined) {
          resolvedMask = Math.floor(stateObj.mask);
        } else if (typeof stateRec['locks'] === 'number') {
          resolvedMask = Math.floor(stateRec['locks'] as number);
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
              dynamicActions.push(new ModifierActionItem('dyn_' + i.toString(), act.label, payload, act.highRisk === true));
            }
          }
        }

        const keys: string[] = Object.keys(stateRec);
        for (let i = 0; i < keys.length; i++) {
          const k: string = keys[i];
          if (k === 'inGame' || k === 'game' || k === 'gameId' || k === 'lockMask' || k === 'mask' ||
            k === 'locks' || k === 'actions' || k === 'cheats' || k.startsWith('is') || k.endsWith('LockMask')) {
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
        const parsedLocks: Object = JSON.parse(rawLocksText) as Object;
        const locksObj: RawLocksObject = parsedLocks as RawLocksObject;
        if (locksObj.mask !== undefined) {
          resolvedMask = Math.floor(locksObj.mask);
        } else if (locksObj.lockMask !== undefined) {
          resolvedMask = Math.floor(locksObj.lockMask);
        } else {
          const lockMap: Record<string, Object> = parsedLocks as Record<string, Object>;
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

    this.syncNumericFormFromState(resolvedGame, parsedStateRec);
    this.syncCharEditorFromState(resolvedGame, parsedStateRec);
    this.syncSrItemsFromState(parsedStateRec);
  }

  private isRance10Game(): boolean {
    return normalizeModifierGameId(this.resolveTargetGameId()) === 'rance10';
  }

  private isRance02Game(): boolean {
    return normalizeModifierGameId(this.resolveTargetGameId()) === 'rance02';
  }

  private applyRance10CheatCode(): void {
    const code: string = this.cheatCodeInput.trim();
    if (code.length === 0) {
      this.showToast('请输入兰斯 10 作弊码');
      return;
    }
    const payload: Record<string, string> = {};
    payload['cheatCode'] = code;
    this.runAction(JSON.stringify(payload), '作弊码: ' + code);
  }

  private applyRance02EncounterPreset(rate: number): void {
    const payload: Record<string, number> = {};
    payload['r02EncountRate'] = rate;
    this.liveValues.set('r02EncountRate', rate);
    this.draftValues.set('r02EncountRate', rate.toString());
    this.editedFields.delete('r02EncountRate');
    this.numericFormRevision += 1;
    this.runAction(JSON.stringify(payload), `遇敌率设为 ${rate}%`);
  }

  private activeCharGroup(): CatalogCharGroupSpec | null {
    if (this.charGroups.length === 0) {
      return null;
    }
    const idx: number = Math.max(0, Math.min(this.charGroups.length - 1, this.activeCharGroupIdx));
    return this.charGroups[idx];
  }

  private selectCharGroup(idx: number): void {
    if (idx < 0 || idx >= this.charGroups.length || idx === this.activeCharGroupIdx) {
      return;
    }
    this.activeCharGroupIdx = idx;
    this.selectedCharTargetId = -1;
    this.selectedCharScope = -1;
    this.charDraftValues.clear();
    this.charEditedFields.clear();
    this.rebuildCharEntriesForActiveGroup(this.lastParsedStateRec);
  }

  private selectCharEntry(entry: LiveCharEntry): void {
    this.selectedCharTargetId = entry.targetId;
    this.selectedCharScope = entry.scope;
    this.charDraftValues.clear();
    this.charEditedFields.clear();
    const grp: CatalogCharGroupSpec | null = this.activeCharGroup();
    if (grp !== null) {
      for (let i = 0; i < grp.fields.length; i++) {
        const f: CatalogFieldSpec = grp.fields[i];
        const v: number | undefined = entry.values[f.stateKey];
        this.charDraftValues.set(f.actionKey, (v !== undefined ? v : f.defaultVal).toString());
      }
    }
    this.charFormRevision += 1;
  }

  private syncCharEditorFromState(gameId: string, stateRec: Record<string, Object> | null): void {
    this.lastParsedStateRec = stateRec;
    const cat: CatalogGameEntry | null = findCatalogGame(gameId);
    const groups: CatalogCharGroupSpec[] = cat !== null ? cat.charGroups : [];
    const changedGroupCount: boolean = groups.length !== this.charGroups.length ||
      (groups.length > 0 && this.charGroups.length > 0 && groups[0].actionKey !== this.charGroups[0].actionKey);
    if (changedGroupCount) {
      this.charGroups = groups;
      this.activeCharGroupIdx = 0;
      this.selectedCharTargetId = -1;
      this.selectedCharScope = -1;
      this.charDraftValues.clear();
      this.charEditedFields.clear();
    }
    this.rebuildCharEntriesForActiveGroup(stateRec);
  }

  private rebuildCharEntriesForActiveGroup(stateRec: Record<string, Object> | null): void {
    const grp: CatalogCharGroupSpec | null = this.activeCharGroup();
    if (grp === null || stateRec === null) {
      this.charEntries = [];
      return;
    }
    const rawArr: Object | undefined = stateRec[grp.stateArrayKey];
    if (rawArr === undefined || !Array.isArray(rawArr)) {
      this.charEntries = [];
      return;
    }
    const items: Object[] = rawArr as Object[];
    const parsed: LiveCharEntry[] = [];
    for (let i = 0; i < items.length; i++) {
      const rec: Record<string, Object> = items[i] as Record<string, Object>;
      if (rec === null || rec === undefined) {
        continue;
      }
      const rawId: Object | undefined = rec[grp.idProp];
      const targetId: number = (typeof rawId === 'number' && !Number.isNaN(rawId as number))
        ? Math.floor(rawId as number)
        : i;
      let scopeVal: number = -1;
      if (grp.scopeProp.length > 0) {
        const rawScope: Object | undefined = rec[grp.scopeProp];
        if (typeof rawScope === 'number' && !Number.isNaN(rawScope as number)) {
          scopeVal = Math.floor(rawScope as number);
        }
      }
      const rawName: Object | undefined = rec['name'];
      const baseName: string = (typeof rawName === 'string' && (rawName as string).trim().length > 0)
        ? (rawName as string).trim()
        : ('#' + targetId.toString());
      const nameStr: string = (grp.scopeProp === 'scope' && scopeVal === 1)
        ? (baseName + ' [待命]')
        : baseName;
      const vals: Record<string, number> = {};
      for (let j = 0; j < grp.fields.length; j++) {
        const sk: string = grp.fields[j].stateKey;
        const rv: Object | undefined = rec[sk];
        if (typeof rv === 'number' && !Number.isNaN(rv as number)) {
          vals[sk] = Math.round(rv as number);
        } else if (typeof rv === 'boolean') {
          vals[sk] = (rv as boolean) ? 1 : 0;
        }
      }
      parsed.push(new LiveCharEntry(targetId, scopeVal, nameStr, vals));
    }
    this.charEntries = parsed;

    if (parsed.length === 0) {
      this.selectedCharTargetId = -1;
      this.selectedCharScope = -1;
      return;
    }
    let current: LiveCharEntry | null = null;
    for (let i = 0; i < parsed.length; i++) {
      if (parsed[i].targetId === this.selectedCharTargetId && parsed[i].scope === this.selectedCharScope) {
        current = parsed[i];
        break;
      }
    }
    if (current === null) {
      this.selectCharEntry(parsed[0]);
      return;
    }
    if (this.charEditedFields.size === 0) {
      let changed: boolean = false;
      for (let i = 0; i < grp.fields.length; i++) {
        const f: CatalogFieldSpec = grp.fields[i];
        const v: number | undefined = current.values[f.stateKey];
        const txt: string = (v !== undefined ? v : f.defaultVal).toString();
        if (this.charDraftValues.get(f.actionKey) !== txt) {
          this.charDraftValues.set(f.actionKey, txt);
          changed = true;
        }
      }
      if (changed) {
        this.charFormRevision += 1;
      }
    }
  }

  private getCharFieldDraft(field: CatalogFieldSpec): string {
    const _rev: number = this.charFormRevision;
    const val: string | undefined = this.charDraftValues.get(field.actionKey);
    if (val !== undefined) {
      return _rev >= 0 ? val : val;
    }
    return field.defaultVal.toString();
  }

  private applyCharEditForm(): void {
    const grp: CatalogCharGroupSpec | null = this.activeCharGroup();
    if (grp === null || this.selectedCharTargetId < 0) {
      this.showToast('请先选择角色');
      return;
    }
    const inner: Record<string, number> = {};
    inner[grp.targetProp] = this.selectedCharTargetId;
    if (grp.scopeProp.length > 0 && this.selectedCharScope >= 0) {
      inner[grp.scopeProp] = this.selectedCharScope;
    }
    let count: number = 0;
    for (let i = 0; i < grp.fields.length; i++) {
      const f: CatalogFieldSpec = grp.fields[i];
      const raw: string = (this.charDraftValues.get(f.actionKey) ?? '').trim();
      if (raw.length === 0) {
        continue;
      }
      const parsed: number | null = parseStrictInt(raw);
      if (parsed === null || parsed < f.minVal || parsed > f.maxVal) {
        this.showToast(`「${f.label}」请输入 ${f.minVal}~${f.maxVal} 的有效整数`);
        return;
      }
      inner[f.actionKey] = parsed;
      count += 1;
    }
    if (count === 0) {
      this.showToast('未检测到有效数值');
      return;
    }
    const wrapper: Record<string, Object> = {};
    wrapper[grp.actionKey] = inner;
    this.charEditedFields.clear();
    this.runAction(JSON.stringify(wrapper), grp.title);
  }

  private boostSelectedChar(): void {
    const grp: CatalogCharGroupSpec | null = this.activeCharGroup();
    if (grp === null || this.selectedCharTargetId < 0 || grp.boostPayloadJson.length === 0) {
      return;
    }
    try {
      const parsed: Record<string, Object> = JSON.parse(grp.boostPayloadJson) as Record<string, Object>;
      parsed[grp.targetProp] = this.selectedCharTargetId;
      if (grp.scopeProp.length > 0 && this.selectedCharScope >= 0) {
        parsed[grp.scopeProp] = this.selectedCharScope;
      }
      const wrapper: Record<string, Object> = {};
      wrapper[grp.actionKey] = parsed;
      this.charEditedFields.clear();
      this.runAction(JSON.stringify(wrapper), '强化所选角色');
    } catch (_err) {
      this.showToast('构造强化指令失败');
    }
  }

  private syncSrItemsFromState(stateRec: Record<string, Object> | null): void {
    const parsed: SrItemEntry[] = [];
    if (stateRec !== null) {
      const srRaw: Object | undefined = stateRec['srItems'];
      const modRaw: Object | undefined = stateRec['modItems'];
      const useMod: boolean = (srRaw === undefined || !Array.isArray(srRaw)) && modRaw !== undefined && Array.isArray(modRaw);
      const rawItems: Object | undefined = useMod ? modRaw : srRaw;
      if (rawItems !== undefined && Array.isArray(rawItems)) {
        const list: RawSrItemEntry[] = rawItems as RawSrItemEntry[];
        for (let i = 0; i < list.length; i++) {
          const entry: RawSrItemEntry = list[i];
          if (entry.name === undefined) {
            continue;
          }
          const name: string = entry.name.trim();
          if (name.length === 0) {
            continue;
          }
          const modId: string = useMod && entry.id !== undefined ? entry.id.trim() : '';
          const numericId: number = entry.itemId !== undefined ? Math.floor(entry.itemId) : (useMod ? i + 1 : -1);
          if (useMod && modId.length === 0) {
            continue;
          }
          if (!useMod && numericId < 1) {
            continue;
          }
          const stackable: boolean = useMod ? (entry.stackable !== false) : (entry.stackable === true);
          const maxCnt: number = entry.maxCount !== undefined ? Math.max(1, Math.floor(entry.maxCount)) : (stackable ? 99 : 1);
          const count: number = entry.count !== undefined ? Math.floor(entry.count) : 0;
          parsed.push(new SrItemEntry(
            numericId,
            name,
            entry.desc !== undefined ? entry.desc.trim() : '',
            entry.type !== undefined ? Math.floor(entry.type) : 0,
            count,
            entry.found === true || count > 0,
            stackable,
            entry.owner !== undefined ? entry.owner.trim() : '',
            modId,
            maxCnt,
            entry.category !== undefined ? entry.category.trim() : ''
          ));
        }
      }
    }
    this.srItems = parsed;
  }

  private filteredSrItems(): SrItemEntry[] {
    const q: string = this.srItemSearch.trim().toLowerCase();
    const out: SrItemEntry[] = [];
    for (let i = 0; i < this.srItems.length; i++) {
      const it: SrItemEntry = this.srItems[i];
      let catOk: boolean = false;
      if (it.modId.length > 0) {
        if (this.srItemCategory === 0) {
          catOk = true;
        } else if (this.srItemCategory === -1) {
          catOk = it.count > 0;
        } else if (this.srItemCategory === 1) {
          catOk = it.category === 'consumable';
        } else if (this.srItemCategory === 2) {
          catOk = it.category === 'equip';
        } else if (this.srItemCategory === 3) {
          catOk = it.category === 'badge' || it.category === 'card';
        } else if (this.srItemCategory === 9) {
          catOk = it.category === 'key' || it.category === 'item';
        }
      } else {
        catOk = this.srItemCategory === 0
          ? true
          : (this.srItemCategory === -1 ? it.count > 0 : it.type === this.srItemCategory);
      }
      if (!catOk) {
        continue;
      }
      if (q.length > 0) {
        const idStr: string = it.itemId.toString();
        const hit: boolean = it.name.toLowerCase().includes(q) ||
          it.desc.toLowerCase().includes(q) ||
          idStr === q ||
          ('#' + idStr) === q;
        if (!hit) {
          continue;
        }
      }
      out.push(it);
    }
    return out;
  }

  private srOwnedCount(): number {
    let cnt: number = 0;
    for (let i = 0; i < this.srItems.length; i++) {
      if (this.srItems[i].count > 0) {
        cnt += 1;
      }
    }
    return cnt;
  }

  private applySrItemCount(item: SrItemEntry, nextCount: number): void {
    const clamped: number = Math.max(0, Math.min(item.maxCount, Math.floor(nextCount)));
    const payloadJson: string = item.modId.length > 0
      ? JSON.stringify({ modItemEdit: { id: item.modId, count: clamped } } as ModItemEditPayload)
      : JSON.stringify({ srItemEdit: { itemId: item.itemId, count: clamped } } as SrItemEditPayload);
    const updated: SrItemEntry[] = [];
    for (let i = 0; i < this.srItems.length; i++) {
      const cur: SrItemEntry = this.srItems[i];
      const match: boolean = item.modId.length > 0 ? (cur.modId === item.modId) : (cur.itemId === item.itemId);
      if (match) {
        updated.push(new SrItemEntry(
          cur.itemId,
          cur.name,
          cur.desc,
          cur.type,
          clamped,
          clamped > 0 ? true : cur.found,
          cur.stackable,
          clamped === 0 ? '' : cur.owner,
          cur.modId,
          cur.maxCount,
          cur.category
        ));
      } else {
        updated.push(cur);
      }
    }
    this.srItems = updated;
    const actionLabel: string = clamped === 0
      ? `移除 ${item.name}`
      : (item.stackable ? `${item.name} ×${clamped}` : `获得 ${item.name}`);
    this.runAction(payloadJson, actionLabel);
  }

  private toggleLockBit(bit: number, enabled: boolean): void {
    const currentlyEnabled: boolean = (this.lockMask & bit) !== 0;
    if (currentlyEnabled === enabled) {
      return;
    }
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

  private handleActionTap(act: ModifierActionItem): void {
    if (act.highRisk) {
      this.pendingHighRiskLabel = act.label;
      this.pendingHighRiskPayload = act.payloadJson;
      return;
    }
    this.runAction(act.payloadJson, act.label);
  }

  private confirmPendingHighRiskAction(): void {
    const payload: string = this.pendingHighRiskPayload;
    const label: string = this.pendingHighRiskLabel;
    this.pendingHighRiskPayload = '';
    this.pendingHighRiskLabel = '';
    if (payload.length > 0) {
      this.runAction(payload, label);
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
      this.scheduleDelayedRefresh();
    } catch (err) {
      const msg: string = err instanceof Error ? err.message : String(err);
      hilog.error(LOG_DOMAIN, LOG_TAG, 'applyModifierAction failed: %{public}s', msg);
      this.showToast(`执行失败：${label}`);
    }
  }

  build() {
    Stack({ alignContent: Alignment.Center }) {
      Scroll() {
        Column({ space: 10 }) {
          // Live session status header
          Column() {
            Row({ space: 8 }) {
              Column({ space: 3 }) {
                Row({ space: 6 }) {
                  Text(this.resolveTargetGameId().length > 0 ? this.resolveTargetGameId() : '实时修改器')
                    .fontSize(13.5)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.palette.textPrimary)

                  Text(this.inGame ? '运行中' : '等待进入游戏')
                    .fontSize(10.5)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.inGame ? this.palette.success : this.palette.warning)
                    .backgroundColor(this.inGame ? this.palette.successBg : this.palette.warningBg)
                    .padding({ left: 7, right: 7, top: 2, bottom: 2 })
                    .borderRadius(100)
                }

                Text(`引擎：${this.engine} · 锁定掩码 0x${(this.lockMask >>> 0).toString(16).toUpperCase()}`)
                  .fontSize(11)
                  .fontColor(this.palette.textMuted)
              }
              .layoutWeight(1)
              .alignItems(HorizontalAlign.Start)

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
              .onClick(() => {
                this.refreshState();
              })
            }
            .width('100%')
            .padding(12)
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

          // Live stats chips
          if (this.stats.length > 0) {
            Column({ space: 6 }) {
              Text('实时状态')
                .fontSize(12)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
                .width('100%')

              Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
                ForEach(
                  this.stats,
                  (st: ModifierStatItem) => {
                    Row({ space: 4 }) {
                      Text(st.label)
                        .fontSize(11)
                        .fontColor(this.palette.textMuted)
                      Text(this.getStatValue(st.key, st.value))
                        .fontSize(11)
                        .fontWeight(FontWeight.Bold)
                        .fontColor(this.palette.textPrimary)
                    }
                    .padding({ left: 8, right: 8, top: 4, bottom: 4 })
                    .backgroundColor(this.palette.surfaceVariant)
                    .borderRadius(8)
                    .margin({ right: 6, bottom: 6 })
                  },
                  (st: ModifierStatItem) => st.key
                )
              }
              .width('100%')
            }
            .width('100%')
            .padding(12)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: this.palette.cardBorder })
          }

          // Categorized Numeric Value Editor Section (Android FloatingModifierOverlay parity)
          if (this.numericFields.length > 0) {
            Column() {
              Column({ space: 10 }) {
                Row({ space: 8 }) {
                  Text(this.numericSectionTitle)
                    .fontSize(13)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.readableAccent())
                    .layoutWeight(1)

                  Text('仅提交修改项')
                    .fontSize(10.5)
                    .fontColor(this.palette.textMuted)
                }
                .width('100%')

                Column({ space: 8 }) {
                  ForEach(
                    this.numericFields,
                    (field: NumericFieldSpec) => {
                      Row({ space: 10 }) {
                        Column({ space: 2 }) {
                          Text(field.label)
                            .fontSize(13)
                            .fontWeight(FontWeight.Medium)
                            .fontColor(this.palette.textPrimary)
                            .maxLines(1)
                            .textOverflow({ overflow: TextOverflow.Ellipsis })

                          Text(field.rangeHint)
                            .fontSize(10.5)
                            .fontColor(this.palette.textMuted)
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start)

                        TextInput({
                          text: this.getFieldDraftReactive(field),
                          placeholder: field.defaultVal.toString()
                        })
                          .type(InputType.Number)
                          .width(118)
                          .height(36)
                          .fontSize(13)
                          .fontColor(this.palette.textPrimary)
                          .placeholderColor(this.palette.textMuted)
                          .backgroundColor(this.palette.background)
                          .borderRadius(10)
                          .border({ width: 1, color: this.palette.cardBorder })
                          .padding({ left: 10, right: 10 })
                          .onChange((val: string) => {
                            this.draftValues.set(field.actionKey, val);
                            this.editedFields.add(field.actionKey);
                          })
                      }
                      .width('100%')
                      .alignItems(VerticalAlign.Center)
                    },
                    (field: NumericFieldSpec) => field.actionKey
                  )
                }
                .width('100%')

                Row({ space: 8 }) {
                  Button('取消 / 重置')
                    .type(ButtonType.Capsule)
                    .layoutWeight(1)
                    .height(34)
                    .fontSize(12)
                    .fontWeight(FontWeight.Medium)
                    .fontColor(this.palette.textSecondary)
                    .backgroundColor(this.palette.surfaceVariant)
                    .onClick(() => {
                      this.resetNumericForm();
                    })

                  Button('确定应用')
                    .type(ButtonType.Capsule)
                    .layoutWeight(1.2)
                    .height(34)
                    .fontSize(12.5)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.accentInk())
                    .backgroundColor(this.accentColor)
                    .onClick(() => {
                      this.applyNumericForm();
                    })
                }
                .width('100%')
                .margin({ top: 2 })
              }
              .width('100%')
              .padding(14)
              .linearGradient({
                direction: GradientDirection.Right,
                colors: [[accentCardWashStart(this.accentColor, this.palette.isDark), 0.0], ['#00000000', 0.6], ['#00000000', 1.0]]
              })
            }
            .width('100%')
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x38) })
            .clip(true)
          }

          // Rance 10 Cheat Code Input Section (Android FloatingModifierOverlay parity)
          if (this.isRance10Game()) {
            Column({ space: 8 }) {
              Text('兰斯 10 作弊码')
                .fontSize(13)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
                .width('100%')

              Row({ space: 8 }) {
                TextInput({ text: this.cheatCodeInput, placeholder: '如：血量全满 / whosyourdaddy / 部队点数up10' })
                  .layoutWeight(1)
                  .height(38)
                  .fontSize(12.5)
                  .fontColor(this.palette.textPrimary)
                  .placeholderColor(this.palette.textMuted)
                  .backgroundColor(this.palette.background)
                  .borderRadius(10)
                  .border({ width: 1, color: this.palette.cardBorder })
                  .padding({ left: 10, right: 10 })
                  .onChange((val: string) => {
                    this.cheatCodeInput = val;
                  })

                Button('执行')
                  .type(ButtonType.Capsule)
                  .height(36)
                  .padding({ left: 14, right: 14 })
                  .fontSize(12.5)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.accentInk())
                  .backgroundColor(this.accentColor)
                  .onClick(() => {
                    this.applyRance10CheatCode();
                  })
              }
              .width('100%')
            }
            .width('100%')
            .padding(12)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x38) })
          }

          // Rance 02 Encounter Rate Presets & Triggers
          if (this.isRance02Game()) {
            Column({ space: 8 }) {
              Text('遇敌率快捷档位与控制')
                .fontSize(13)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
                .width('100%')

              Row({ space: 6 }) {
                ForEach(
                  [0, 50, 100, 200],
                  (rate: number) => {
                    Button(rate.toString() + '%')
                      .type(ButtonType.Capsule)
                      .layoutWeight(1)
                      .height(32)
                      .fontSize(11.5)
                      .fontColor(this.palette.textPrimary)
                      .backgroundColor(this.palette.surfaceVariant)
                      .onClick(() => {
                        this.applyRance02EncounterPreset(rate);
                      })
                  },
                  (rate: number) => 'r02_rate_' + rate.toString()
                )
              }
              .width('100%')

              Row({ space: 8 }) {
                Button('清空遇敌计数')
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(32)
                  .fontSize(11.5)
                  .fontColor(this.readableAccent())
                  .backgroundColor(withAlphaHex(this.readableAccent(), 0x22))
                  .onClick(() => {
                    this.runAction('{"r02EncountClear":true}', '清空遇敌计数');
                  })

                Button('下一步遇敌')
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(32)
                  .fontSize(11.5)
                  .fontColor(this.readableAccent())
                  .backgroundColor(withAlphaHex(this.readableAccent(), 0x22))
                  .onClick(() => {
                    this.runAction('{"r02EncountTrigger":true}', '下一步遇敌');
                  })
              }
              .width('100%')
            }
            .width('100%')
            .padding(12)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x38) })
          }

          // Per-Character / General / Worker Attribute Editor Section (Android parity)
          if (this.inGame && this.charGroups.length > 0 && this.charEntries.length > 0) {
            Column({ space: 10 }) {
              Row({ space: 8 }) {
                Text(this.activeCharGroup() !== null ? this.activeCharGroup()!.title : '角色属性编辑')
                  .fontSize(13)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.readableAccent())
                  .layoutWeight(1)

                Text(`${this.charEntries.length} 名`)
                  .fontSize(11)
                  .fontColor(this.palette.textMuted)
              }
              .width('100%')

              if (this.charGroups.length > 1) {
                Row({ space: 8 }) {
                  ForEach(
                    this.charGroups,
                    (grp: CatalogCharGroupSpec, idx: number) => {
                      Button(grp.title)
                        .type(ButtonType.Capsule)
                        .layoutWeight(1)
                        .height(32)
                        .fontSize(12)
                        .fontWeight(this.activeCharGroupIdx === idx ? FontWeight.Bold : FontWeight.Normal)
                        .fontColor(this.activeCharGroupIdx === idx ? this.accentInk() : this.palette.textSecondary)
                        .backgroundColor(this.activeCharGroupIdx === idx ? this.accentColor : this.palette.surfaceVariant)
                        .onClick(() => {
                          this.selectCharGroup(idx);
                        })
                    },
                    (grp: CatalogCharGroupSpec) => grp.groupKey
                  )
                }
                .width('100%')
              }

              Scroll() {
                Row({ space: 6 }) {
                  ForEach(
                    this.charEntries,
                    (entry: LiveCharEntry) => {
                      Button(entry.displayName)
                        .type(ButtonType.Capsule)
                        .height(30)
                        .padding({ left: 12, right: 12 })
                        .fontSize(11.5)
                        .fontWeight(this.selectedCharTargetId === entry.targetId && this.selectedCharScope === entry.scope ? FontWeight.Bold : FontWeight.Normal)
                        .fontColor(this.selectedCharTargetId === entry.targetId && this.selectedCharScope === entry.scope ? this.accentInk() : this.palette.textPrimary)
                        .backgroundColor(this.selectedCharTargetId === entry.targetId && this.selectedCharScope === entry.scope ? this.accentColor : this.palette.surfaceVariant)
                        .onClick(() => {
                          this.selectCharEntry(entry);
                        })
                    },
                    (entry: LiveCharEntry) => 'char_' + entry.scope.toString() + '_' + entry.targetId.toString()
                  )
                }
              }
              .scrollable(ScrollDirection.Horizontal)
              .scrollBar(BarState.Off)
              .width('100%')

              if (this.activeCharGroup() !== null) {
                Column({ space: 8 }) {
                  ForEach(
                    this.activeCharGroup()!.fields,
                    (cf: CatalogFieldSpec) => {
                      Row({ space: 10 }) {
                        Column({ space: 2 }) {
                          Text(cf.label)
                            .fontSize(12.5)
                            .fontWeight(FontWeight.Medium)
                            .fontColor(this.palette.textPrimary)
                            .maxLines(1)
                            .textOverflow({ overflow: TextOverflow.Ellipsis })
                          Text(cf.rangeHint)
                            .fontSize(10)
                            .fontColor(this.palette.textMuted)
                        }
                        .layoutWeight(1)
                        .alignItems(HorizontalAlign.Start)

                        TextInput({
                          text: this.getCharFieldDraft(cf),
                          placeholder: cf.defaultVal.toString()
                        })
                          .type(InputType.Number)
                          .width(112)
                          .height(34)
                          .fontSize(12.5)
                          .fontColor(this.palette.textPrimary)
                          .placeholderColor(this.palette.textMuted)
                          .backgroundColor(this.palette.background)
                          .borderRadius(10)
                          .border({ width: 1, color: this.palette.cardBorder })
                          .padding({ left: 10, right: 10 })
                          .onChange((val: string) => {
                            this.charDraftValues.set(cf.actionKey, val);
                            this.charEditedFields.add(cf.actionKey);
                          })
                      }
                      .width('100%')
                      .alignItems(VerticalAlign.Center)
                    },
                    (cf: CatalogFieldSpec) => 'cf_' + cf.actionKey
                  )
                }
                .width('100%')

                Row({ space: 8 }) {
                  if (this.activeCharGroup()!.boostPayloadJson.length > 0) {
                    Button('一键强化该角色')
                      .type(ButtonType.Capsule)
                      .layoutWeight(1)
                      .height(34)
                      .fontSize(12)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(this.readableAccent())
                      .backgroundColor(withAlphaHex(this.readableAccent(), 0x22))
                      .onClick(() => {
                        this.boostSelectedChar();
                      })
                  }

                  Button('应用到该角色')
                    .type(ButtonType.Capsule)
                    .layoutWeight(1.2)
                    .height(34)
                    .fontSize(12.5)
                    .fontWeight(FontWeight.Bold)
                    .fontColor(this.accentInk())
                    .backgroundColor(this.accentColor)
                    .onClick(() => {
                      this.applyCharEditForm();
                    })
                }
                .width('100%')
              }
            }
            .width('100%')
            .padding(14)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x38) })
          }

          // Sengoku Rance Custom Item Picker Section
          if (this.inGame && this.srItems.length > 0) {
            Column({ space: 8 }) {
              Row({ space: 8 }) {
                Text('自选物品')
                  .fontSize(13)
                  .fontWeight(FontWeight.Bold)
                  .fontColor(this.readableAccent())
                  .layoutWeight(1)

                Text(`已持有 ${this.srOwnedCount()} / ${this.srItems.length}`)
                  .fontSize(11)
                  .fontColor(this.palette.textMuted)
              }
              .width('100%')

              TextInput({
                text: this.srItemSearch,
                placeholder: '搜索物品名称 / 说明 / 编号…'
              })
                .width('100%')
                .height(34)
                .fontSize(12.5)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.background)
                .borderRadius(10)
                .border({ width: 1, color: this.palette.cardBorder })
                .padding({ left: 10, right: 10 })
                .onChange((val: string) => {
                  this.srItemSearch = val;
                })

              Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
                ForEach(
                  SR_ITEM_CATEGORIES,
                  (cat: SrItemCategoryTab) => {
                    Text(cat.label)
                      .fontSize(11)
                      .fontWeight(FontWeight.Bold)
                      .fontColor(this.srItemCategory === cat.id ? this.accentInk() : this.palette.textSecondary)
                      .backgroundColor(this.srItemCategory === cat.id ? this.accentColor : this.palette.surfaceVariant)
                      .padding({ left: 9, right: 9, top: 4, bottom: 4 })
                      .borderRadius(12)
                      .margin({ right: 6, bottom: 6 })
                      .onClick(() => {
                        this.srItemCategory = cat.id;
                      })
                  },
                  (cat: SrItemCategoryTab) => cat.id.toString()
                )
              }
              .width('100%')

              if (this.srItems.length > 0 && this.srItems[0].modId.length === 0) {
              Row({ space: 8 }) {
                Button('全部消耗品 ×99')
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(30)
                  .fontSize(11.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .backgroundColor(this.palette.surfaceVariant)
                  .onClick(() => {
                    this.pendingHighRiskLabel = '全部消耗品 ×99';
                    this.pendingHighRiskPayload = '{"srGiveAllConsumables":true}';
                  })

                Button('全部普通装备')
                  .type(ButtonType.Capsule)
                  .layoutWeight(1)
                  .height(30)
                  .fontSize(11.5)
                  .fontWeight(FontWeight.Medium)
                  .fontColor(this.palette.textPrimary)
                  .backgroundColor(this.palette.surfaceVariant)
                  .onClick(() => {
                    this.pendingHighRiskLabel = '全部普通装备';
                    this.pendingHighRiskPayload = '{"srGiveAllEquips":true}';
                  })
              }
              .width('100%')
              }

              Column({ space: 6 }) {
                ForEach(
                  this.filteredSrItems(),
                  (item: SrItemEntry) => {
                    Column({ space: 4 }) {
                      Row({ space: 6 }) {
                        Text(`#${item.itemId} ${item.name}`)
                          .fontSize(12.5)
                          .fontWeight(FontWeight.Bold)
                          .fontColor(this.palette.textPrimary)
                          .layoutWeight(1)
                          .maxLines(1)
                          .textOverflow({ overflow: TextOverflow.Ellipsis })

                        Text(item.count <= 0 ? '未持有' : (item.stackable ? `×${item.count}` : '已持有'))
                          .fontSize(11)
                          .fontWeight(FontWeight.Bold)
                          .fontColor(item.count > 0 ? this.palette.success : this.palette.textMuted)
                      }
                      .width('100%')

                      Text(
                        srItemTypeLabel(item.type) +
                        (item.owner.length > 0 ? ` · 装备中：${item.owner}` : '') +
                        (item.desc.length > 0 ? ` · ${item.desc}` : '')
                      )
                        .fontSize(10.5)
                        .fontColor(this.palette.textMuted)
                        .maxLines(2)
                        .textOverflow({ overflow: TextOverflow.Ellipsis })
                        .width('100%')

                      Row({ space: 6 }) {
                        Blank()
                        if (item.stackable) {
                          Button('+1')
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.accentInk())
                            .backgroundColor(this.accentColor)
                            .enabled(item.count < item.maxCount)
                            .onClick(() => {
                              this.applySrItemCount(item, item.count + 1);
                            })

                          Button('+10')
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.palette.textPrimary)
                            .backgroundColor(this.palette.surfaceVariant)
                            .enabled(item.count < item.maxCount)
                            .onClick(() => {
                              this.applySrItemCount(item, item.count + 10);
                            })

                          Button(item.maxCount.toString())
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.palette.textPrimary)
                            .backgroundColor(this.palette.surfaceVariant)
                            .enabled(item.count < item.maxCount)
                            .onClick(() => {
                              this.applySrItemCount(item, item.maxCount);
                            })

                          Button('数量')
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.palette.textSecondary)
                            .backgroundColor(this.palette.surfaceVariant)
                            .onClick(() => {
                              this.editingSrItem = item;
                              this.editingSrItemName = item.name;
                              this.editingSrItemMax = item.maxCount;
                              this.editingSrItemCountText = item.count.toString();
                            })

                          Button('清0')
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.palette.danger)
                            .backgroundColor(this.palette.dangerBg)
                            .enabled(item.count > 0)
                            .onClick(() => {
                              this.applySrItemCount(item, 0);
                            })
                        } else if (item.count > 0) {
                          Button('移除')
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.palette.danger)
                            .backgroundColor(this.palette.dangerBg)
                            .onClick(() => {
                              this.applySrItemCount(item, 0);
                            })
                        } else {
                          Button('获得')
                            .type(ButtonType.Capsule)
                            .height(26)
                            .fontSize(11)
                            .fontColor(this.accentInk())
                            .backgroundColor(this.accentColor)
                            .onClick(() => {
                              this.applySrItemCount(item, 1);
                            })
                        }
                      }
                      .width('100%')
                    }
                    .width('100%')
                    .padding(10)
                    .backgroundColor(item.count > 0 ? this.palette.successBg : this.palette.surfaceVariant)
                    .borderRadius(12)
                    .border({ width: 1, color: item.count > 0 ? withAlphaHex(this.palette.success, 0x33) : this.palette.cardBorder })
                  },
                  (item: SrItemEntry) => `${item.modId.length > 0 ? item.modId : item.itemId.toString()}_${item.count}_${item.owner}_${item.maxCount}`
                )
              }
              .width('100%')
            }
            .width('100%')
            .padding(12)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x38) })
          }

          // Persistent locks
          if (this.locks.length > 0) {
            Column({ space: 6 }) {
              Text('数值锁定（每帧生效）')
                .fontSize(12.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
                .width('100%')

              ForEach(
                this.locks,
                (item: ModifierLockItem) => {
                  Row() {
                    Text(item.label)
                      .fontSize(13)
                      .fontColor(this.palette.textPrimary)
                      .layoutWeight(1)

                    Toggle({ type: ToggleType.Switch, isOn: (this.lockMask & item.bit) !== 0 })
                      .selectedColor(this.readableAccent())
                      .onChange((isOn: boolean) => {
                        this.toggleLockBit(item.bit, isOn);
                      })
                  }
                  .width('100%')
                  .padding({ top: 3, bottom: 3 })
                  .alignItems(VerticalAlign.Center)
                },
                (item: ModifierLockItem) => item.bit.toString()
              )
            }
            .width('100%')
            .padding(14)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: this.palette.cardBorder })
          }

          // Quick actions (with high-risk confirmation guard)
          if (this.actions.length > 0) {
            Column({ space: 8 }) {
              Text('快捷修改操作')
                .fontSize(12.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.readableAccent())
                .width('100%')

              Flex({ wrap: FlexWrap.Wrap, justifyContent: FlexAlign.Start }) {
                ForEach(
                  this.actions,
                  (act: ModifierActionItem) => {
                    Button(act.label)
                      .type(ButtonType.Capsule)
                      .height(32)
                      .fontSize(12)
                      .fontWeight(FontWeight.Medium)
                      .fontColor(act.highRisk ? this.palette.danger : this.readableAccent())
                      .backgroundColor(act.highRisk ? this.palette.dangerBg : withAlphaHex(this.readableAccent(), 0x28))
                      .border({
                        width: 1,
                        color: act.highRisk ? withAlphaHex(this.palette.danger, 0x55) : withAlphaHex(this.readableAccent(), 0x45)
                      })
                      .padding({ left: 12, right: 12 })
                      .margin({ right: 6, bottom: 6 })
                      .onClick(() => {
                        this.handleActionTap(act);
                      })
                  },
                  (act: ModifierActionItem) => act.id
                )
              }
              .width('100%')
            }
            .width('100%')
            .padding(14)
            .backgroundColor(this.palette.surface)
            .borderRadius(16)
            .border({ width: 1, color: this.palette.cardBorder })
          }

          // Collapsible Advanced JSON Console
          Column({ space: 8 }) {
            Row() {
              Text('高级 JSON 指令 / 状态')
                .fontSize(12)
                .fontColor(this.palette.textMuted)
                .layoutWeight(1)

              Button(this.showAdvanced ? '收起' : '展开')
                .type(ButtonType.Capsule)
                .height(24)
                .fontSize(11)
                .fontColor(this.palette.textSecondary)
                .backgroundColor(this.palette.surfaceVariant)
                .padding({ left: 10, right: 10 })
                .onClick(() => {
                  this.showAdvanced = !this.showAdvanced;
                })
            }
            .width('100%')

            if (this.showAdvanced) {
              TextInput({ text: this.customActionInput, placeholder: '{"refillPartyHp":true}' })
                .fontSize(12)
                .fontColor(this.palette.textPrimary)
                .placeholderColor(this.palette.textMuted)
                .backgroundColor(this.palette.background)
                .borderRadius(10)
                .height(36)
                .width('100%')
                .onChange((val: string) => {
                  this.customActionInput = val;
                })

              Button('发送修改指令')
                .type(ButtonType.Capsule)
                .width('100%')
                .height(34)
                .fontSize(12.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.accentInk())
                .backgroundColor(this.accentColor)
                .onClick(() => {
                  this.runAction(this.customActionInput, '自定义指令');
                })

              if (this.lastActionResult.length > 0) {
                Text(`返回：${this.lastActionResult}`)
                  .fontSize(11)
                  .fontColor(this.palette.success)
                  .width('100%')
              }

              if (this.rawStatePreview.length > 0) {
                Text(this.rawStatePreview)
                  .fontSize(10)
                  .fontColor(this.palette.textMuted)
                  .width('100%')
                  .padding(8)
                  .backgroundColor(this.palette.background)
                  .borderRadius(8)
              }
            }
          }
          .width('100%')
          .padding(12)
          .backgroundColor(this.palette.surface)
          .borderRadius(16)
          .border({ width: 1, color: this.palette.cardBorder })
        }
        .width('100%')
        .padding({ bottom: 14 })
      }
      .width('100%')
      .height('100%')
      .scrollBar(BarState.Auto)

      // Inline High-Risk Action Confirmation Modal (Android confirmHighRiskAction parity)
      if (this.pendingHighRiskPayload.length > 0) {
        Column() {
          Column({ space: 14 }) {
            Row({ space: 8 }) {
              Stack({ alignContent: Alignment.Center }) {
                Image($r('app.media.ic_info'))
                  .width(18)
                  .height(18)
                  .objectFit(ImageFit.Contain)
                  .fillColor(this.palette.danger)
              }
              .width(34)
              .height(34)
              .borderRadius(17)
              .backgroundColor(this.palette.dangerBg)

              Text('确认高危修改')
                .fontSize(15.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.palette.danger)
                .layoutWeight(1)
            }
            .width('100%')
            .alignItems(VerticalAlign.Center)

            Text(this.pendingHighRiskLabel)
              .fontSize(13.5)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette.textPrimary)
              .width('100%')

            Text('此高危批量 / 拉满修改会直接改写当前游戏进度状态，执行后无法直接撤销（仅能通过读档恢复）。')
              .fontSize(12)
              .fontColor(this.palette.textSecondary)
              .lineHeight(18)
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
                  this.pendingHighRiskPayload = '';
                  this.pendingHighRiskLabel = '';
                })

              Button('确认执行')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(36)
                .fontSize(13)
                .fontWeight(FontWeight.Bold)
                .fontColor('#FFFFFF')
                .backgroundColor('#C62828')
                .onClick(() => {
                  this.confirmPendingHighRiskAction();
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
        .hitTestBehavior(HitTestMode.Default)
        .onClick(() => {})
      }

      if (this.editingSrItem !== null) {
        Column() {
          Column({ space: 12 }) {
            Text(`${this.editingSrItemName} (0-${this.editingSrItemMax})`)
              .fontSize(14)
              .fontWeight(FontWeight.Bold)
              .fontColor(this.palette.textPrimary)
              .width('100%')
              .maxLines(2)
              .textOverflow({ overflow: TextOverflow.Ellipsis })

            TextInput({
              text: this.editingSrItemCountText,
              placeholder: `0 - ${this.editingSrItemMax}`
            })
              .type(InputType.Number)
              .width('100%')
              .height(38)
              .fontSize(14)
              .fontColor(this.palette.textPrimary)
              .placeholderColor(this.palette.textMuted)
              .backgroundColor(this.palette.background)
              .borderRadius(10)
              .border({ width: 1, color: this.palette.cardBorder })
              .padding({ left: 10, right: 10 })
              .onChange((val: string) => {
                this.editingSrItemCountText = val;
              })

            Row({ space: 10 }) {
              Button('取消')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(34)
                .fontSize(12.5)
                .fontColor(this.palette.textSecondary)
                .backgroundColor(this.palette.surfaceVariant)
                .onClick(() => {
                  this.editingSrItem = null;
                  this.editingSrItemName = '';
                  this.editingSrItemMax = 99;
                  this.editingSrItemCountText = '';
                })

              Button('应用')
                .type(ButtonType.Capsule)
                .layoutWeight(1)
                .height(34)
                .fontSize(12.5)
                .fontWeight(FontWeight.Bold)
                .fontColor(this.accentInk())
                .backgroundColor(this.accentColor)
                .onClick(() => {
                  const target: SrItemEntry | null = this.editingSrItem;
                  const parsed: number = parseInt(this.editingSrItemCountText.trim(), 10);
                  this.editingSrItem = null;
                  this.editingSrItemName = '';
                  this.editingSrItemMax = 99;
                  this.editingSrItemCountText = '';
                  if (target !== null && !Number.isNaN(parsed)) {
                    this.applySrItemCount(target, parsed);
                  }
                })
            }
            .width('100%')
          }
          .width('88%')
          .padding(16)
          .backgroundColor(this.palette.surfaceDialog)
          .borderRadius(18)
          .border({ width: 1, color: withAlphaHex(this.readableAccent(), 0x44) })
        }
        .width('100%')
        .height('100%')
        .justifyContent(FlexAlign.Center)
        .alignItems(HorizontalAlign.Center)
        .backgroundColor('#B3000000')
        .borderRadius(16)
        .hitTestBehavior(HitTestMode.Default)
        .onClick(() => {})
      }
    }
    .width('100%')
    .height('100%')
  }
}
