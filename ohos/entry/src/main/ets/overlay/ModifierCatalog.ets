// Auto-synced 58-game modifier preset catalog for HarmonyOS NEXT (Android parity).
// Strict ArkTS: explicit classes, no 'any' / 'unknown' / untyped object literals.

export class CatalogLockSpec {
  bit: number;
  label: string;
  constructor(bit: number, label: string) {
    this.bit = bit;
    this.label = label;
  }
}

export class CatalogActionSpec {
  actionId: string;
  label: string;
  payload: string;
  highRisk: boolean;
  constructor(actionId: string, label: string, payload: string, highRisk: boolean = false) {
    this.actionId = actionId;
    this.label = label;
    this.payload = payload;
    this.highRisk = highRisk;
  }
}

export class CatalogFieldSpec {
  actionKey: string;
  stateKey: string;
  label: string;
  rangeHint: string;
  minVal: number;
  maxVal: number;
  defaultVal: number;
  constructor(actionKey: string, stateKey: string, label: string, rangeHint: string, minVal: number, maxVal: number, defaultVal: number) {
    this.actionKey = actionKey;
    this.stateKey = stateKey;
    this.label = label;
    this.rangeHint = rangeHint;
    this.minVal = minVal;
    this.maxVal = maxVal;
    this.defaultVal = defaultVal;
  }
}

export class CatalogCharGroupSpec {
  groupKey: string;
  title: string;
  stateArrayKey: string;
  actionKey: string;
  targetProp: string;
  idProp: string;
  fields: CatalogFieldSpec[];
  boostPayloadJson: string;
  scopeProp: string;
  constructor(
    groupKey: string,
    title: string,
    stateArrayKey: string,
    actionKey: string,
    targetProp: string,
    idProp: string,
    fields: CatalogFieldSpec[],
    boostPayloadJson: string = '',
    scopeProp: string = ''
  ) {
    this.groupKey = groupKey;
    this.title = title;
    this.stateArrayKey = stateArrayKey;
    this.actionKey = actionKey;
    this.targetProp = targetProp;
    this.idProp = idProp;
    this.fields = fields;
    this.boostPayloadJson = boostPayloadJson;
    this.scopeProp = scopeProp;
  }
}

export class CatalogGameEntry {
  gameId: string;
  engine: string;
  locks: CatalogLockSpec[];
  actions: CatalogActionSpec[];
  resources: CatalogFieldSpec[];
  charGroups: CatalogCharGroupSpec[];
  supportsCheatCodes: boolean;
  constructor(
    gameId: string,
    engine: string,
    locks: CatalogLockSpec[],
    actions: CatalogActionSpec[],
    resources: CatalogFieldSpec[],
    charGroups: CatalogCharGroupSpec[],
    supportsCheatCodes: boolean = false
  ) {
    this.gameId = gameId;
    this.engine = engine;
    this.locks = locks;
    this.actions = actions;
    this.resources = resources;
    this.charGroups = charGroups;
    this.supportsCheatCodes = supportsCheatCodes;
  }
}

const CATALOG_ENTRIES: CatalogGameEntry[] = [
  new CatalogGameEntry('rance10', 'system4', [
    new CatalogLockSpec(1, '锁定我方满生命'), new CatalogLockSpec(2, '锁定无限 AP'), new CatalogLockSpec(4, '锁定 999 连击加成'), new CatalogLockSpec(8, '锁定战斗回合为 1'), new CatalogLockSpec(16, '敌方 1 血秒杀'), new CatalogLockSpec(32, '敌方 0 攻击 0 防御'), new CatalogLockSpec(64, '全员蓄力必暴连击'), new CatalogLockSpec(128, '技能无限使用次数'), new CatalogLockSpec(256, '无限悔棋打火机'), new CatalogLockSpec(512, '资源不低于 999'), new CatalogLockSpec(1024, '宝箱 100% 掉落')
  ], [
    new CatalogActionSpec('rance10_a0', '战斗中我方血量全满', '{"cheatCode":"血量全满"}', false), new CatalogActionSpec('rance10_a1', '击杀当前敌人', '{"cheatCode":"whosyourdaddy"}', false), new CatalogActionSpec('rance10_a2', '部队点数 +10', '{"cheatCode":"部队点数up10"}', false)
  ], [
  ], [
  ], true),
  new CatalogGameEntry('dohnadohna', 'system4', [
    new CatalogLockSpec(1, '战斗锁定我方全员满 HP'), new CatalogLockSpec(2, '战斗锁定我方全员满 MP'), new CatalogLockSpec(4, '战斗锁定我方全员满怒气 VP'), new CatalogLockSpec(8, '战斗敌方全员 1 血秒杀'), new CatalogLockSpec(16, '无限资金 · 保底 99999999'), new CatalogLockSpec(32, '无限调教点 · TP 不减'), new CatalogLockSpec(64, '人材满精神满避孕药不崩溃'), new CatalogLockSpec(128, '春销营业配对倒计时锁定不减')
  ], [
    new CatalogActionSpec('dohnadohna_a0', '资金增加 100 万', '{"ddCheatAddMoney":1000000}', false), new CatalogActionSpec('dohnadohna_a1', '在籍战斗成员全员状态回满', '{"ddCheatPartyFullHeal":true}', false), new CatalogActionSpec('dohnadohna_a2', '全体春销人材状态回满并治愈异常', '{"ddCheatWorkersHeal":true}', false)
  ], [
  ], [
    new CatalogCharGroupSpec('players', '战斗成员属性', 'ddPlayers', 'ddPlayerEdit', 'target', 'index', [new CatalogFieldSpec('level', 'level', '等级 Lv', '1~99', 1, 99, 1), new CatalogFieldSpec('exp', 'exp', '经验值', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('mp', 'mp', '当前 MP', '0~9999', 0, 9999, 50), new CatalogFieldSpec('vp', 'vp', '当前 VP', '0~999', 0, 999, 100), new CatalogFieldSpec('feel', 'feel', '干劲', '0~100', 0, 100, 100), new CatalogFieldSpec('alterHp', 'alterHp', '强化 HP', '0~9999', 0, 9999, 0), new CatalogFieldSpec('alterMp', 'alterMp', '强化 MP', '0~9999', 0, 9999, 0), new CatalogFieldSpec('alterPow', 'alterPow', '强化攻击 POW', '0~999', 0, 999, 0), new CatalogFieldSpec('alterSpd', 'alterSpd', '强化速度 SPD', '0~999', 0, 999, 0), new CatalogFieldSpec('alterTec', 'alterTec', '强化技巧 TEC', '0~999', 0, 999, 0)], '{"level":99,"alterHp":999,"alterMp":999,"alterPow":999,"alterSpd":999,"alterTec":999,"feel":100}'), new CatalogCharGroupSpec('workers', '春销人材属性', 'ddWorkers', 'ddWorkerEdit', 'index', 'index', [new CatalogFieldSpec('looks', 'looks', '外貌 LOOKS', '0~999', 0, 999, 50), new CatalogFieldSpec('technic', 'technic', '技巧 TECHNIC', '0~999', 0, 999, 50), new CatalogFieldSpec('mental', 'mental', '精神 MENTAL', '0~999', 0, 999, 50), new CatalogFieldSpec('rank', 'rank', '评级 RANK', '0~9', 0, 9, 1), new CatalogFieldSpec('rarity', 'rarity', '稀有度', '0~5', 0, 5, 1), new CatalogFieldSpec('pill', 'pill', '避孕药', '0~99', 0, 99, 1), new CatalogFieldSpec('virgin', 'virgin', '处女标记 (0/1)', '0~1', 0, 1, 0), new CatalogFieldSpec('pregnance', 'pregnance', '怀孕状态 (0/1)', '0~1', 0, 1, 0), new CatalogFieldSpec('insane', 'insane', '崩溃状态 (0/1)', '0~1', 0, 1, 0)], '{"looks":999,"technic":999,"mental":999,"pill":99,"insane":0,"pregnance":0}', 'scope')
  ], false),
  new CatalogGameEntry('evenicle', 'system4', [
    new CatalogLockSpec(1, '禁止随机遇敌 · 安全步数锁定满值'), new CatalogLockSpec(2, '我方全员满 HP 锁定'), new CatalogLockSpec(4, '无限技能点 · SkillP 至少 99'), new CatalogLockSpec(8, '无限 BP · 战斗 BP 满 5 格'), new CatalogLockSpec(16, '战斗敌方全员 1 血秒杀'), new CatalogLockSpec(32, '无限所持金 · 保底 9999999')
  ], [
    new CatalogActionSpec('evenicle_a0', '所持金增加 10 万', '{"evCheatAddMoney":100000}', false), new CatalogActionSpec('evenicle_a1', '出战角色全员满 HP 与满 5 BP', '{"evCheatPartyFullHeal":true}', false), new CatalogActionSpec('evenicle_a2', '清空当前遇敌危险度至安全状态', '{"evCheatClearEncounter":true}', false)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'evCharacters', 'evCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级 Lv', '1~99', 1, 99, 1), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~99999', 1, 99999, 100), new CatalogFieldSpec('atk', 'atk', '攻击 ATK', '0~9999', 0, 9999, 10), new CatalogFieldSpec('def', 'def', '防御 DEF', '0~9999', 0, 9999, 10), new CatalogFieldSpec('mag', 'mag', '魔力 MAG', '0~9999', 0, 9999, 10), new CatalogFieldSpec('spd', 'spd', '速度 SPD', '0~9999', 0, 9999, 10), new CatalogFieldSpec('exp', 'exp', '经验 EXP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skillP', 'skillP', '技能点', '0~999', 0, 999, 0), new CatalogFieldSpec('bp', 'bp', '战斗 BP', '0~5', 0, 5, 5)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"spd":999,"skillP":999,"bp":5}')
  ], false),
  new CatalogGameEntry('eveniclerance', 'system4', [
    new CatalogLockSpec(1, '禁止随机遇敌 · 安全步数锁定满值'), new CatalogLockSpec(2, '我方全员满 HP 锁定'), new CatalogLockSpec(4, '无限技能点 · SkillP 至少 99'), new CatalogLockSpec(8, '无限 BP · 战斗 BP 满 5 格'), new CatalogLockSpec(16, '战斗敌方全员 1 血秒杀'), new CatalogLockSpec(32, '无限所持金 · 保底 9999999')
  ], [
    new CatalogActionSpec('eveniclerance_a0', '所持金增加 10 万', '{"evCheatAddMoney":100000}', false), new CatalogActionSpec('eveniclerance_a1', '出战角色全员满 HP 与满 5 BP', '{"evCheatPartyFullHeal":true}', false), new CatalogActionSpec('eveniclerance_a2', '清空当前遇敌危险度至安全状态', '{"evCheatClearEncounter":true}', false)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'evCharacters', 'evCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级 Lv', '1~99', 1, 99, 1), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~99999', 1, 99999, 100), new CatalogFieldSpec('atk', 'atk', '攻击 ATK', '0~9999', 0, 9999, 10), new CatalogFieldSpec('def', 'def', '防御 DEF', '0~9999', 0, 9999, 10), new CatalogFieldSpec('mag', 'mag', '魔力 MAG', '0~9999', 0, 9999, 10), new CatalogFieldSpec('spd', 'spd', '速度 SPD', '0~9999', 0, 9999, 10), new CatalogFieldSpec('exp', 'exp', '经验 EXP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skillP', 'skillP', '技能点', '0~999', 0, 999, 0), new CatalogFieldSpec('bp', 'bp', '战斗 BP', '0~5', 0, 5, 5)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"spd":999,"skillP":999,"bp":5}')
  ], false),
  new CatalogGameEntry('eveniclegaiden', 'system4', [
    new CatalogLockSpec(1, '禁止随机遇敌 · 安全步数锁定满值'), new CatalogLockSpec(2, '我方全员满 HP 锁定'), new CatalogLockSpec(4, '无限技能点 · SkillP 至少 99'), new CatalogLockSpec(8, '无限 BP · 战斗 BP 满 5 格'), new CatalogLockSpec(16, '战斗敌方全员 1 血秒杀'), new CatalogLockSpec(32, '无限所持金 · 保底 9999999')
  ], [
    new CatalogActionSpec('eveniclegaiden_a0', '所持金增加 10 万', '{"evCheatAddMoney":100000}', false), new CatalogActionSpec('eveniclegaiden_a1', '出战角色全员满 HP 与满 5 BP', '{"evCheatPartyFullHeal":true}', false), new CatalogActionSpec('eveniclegaiden_a2', '清空当前遇敌危险度至安全状态', '{"evCheatClearEncounter":true}', false)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'evCharacters', 'evCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级 Lv', '1~99', 1, 99, 1), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~99999', 1, 99999, 100), new CatalogFieldSpec('atk', 'atk', '攻击 ATK', '0~9999', 0, 9999, 10), new CatalogFieldSpec('def', 'def', '防御 DEF', '0~9999', 0, 9999, 10), new CatalogFieldSpec('mag', 'mag', '魔力 MAG', '0~9999', 0, 9999, 10), new CatalogFieldSpec('spd', 'spd', '速度 SPD', '0~9999', 0, 9999, 10), new CatalogFieldSpec('exp', 'exp', '经验 EXP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skillP', 'skillP', '技能点', '0~999', 0, 999, 0), new CatalogFieldSpec('bp', 'bp', '战斗 BP', '0~5', 0, 5, 5)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"spd":999,"skillP":999,"bp":5}')
  ], false),
  new CatalogGameEntry('sengokurance', 'system4', [
    new CatalogLockSpec(1, '无限军资金'), new CatalogLockSpec(2, '无限行动次数'), new CatalogLockSpec(4, '最大满足度'), new CatalogLockSpec(8, '我方兵力与技数全满'), new CatalogLockSpec(16, '敌方兵力锁定为 1'), new CatalogLockSpec(32, '武将无限行动')
  ], [
  ], [
  ], [
    new CatalogCharGroupSpec('generals', '武将属性编辑', 'srCharacters', 'srCharEdit', 'charIdx', 'charIdx', [new CatalogFieldSpec('troops', 'troops', '当前兵力', '0~99999', 0, 99999, 100), new CatalogFieldSpec('troopsMax', 'troopsMax', '兵力上限', '1~99999', 1, 99999, 100), new CatalogFieldSpec('atk', 'atk', '攻击', '0~99', 0, 99, 5), new CatalogFieldSpec('def', 'def', '防御', '0~99', 0, 99, 5), new CatalogFieldSpec('intel', 'intel', '智力', '0~99', 0, 99, 5), new CatalogFieldSpec('spd', 'spd', '速度', '0~99', 0, 99, 5), new CatalogFieldSpec('wazaNow', 'wazaNow', '当前技能次数', '0~99', 0, 99, 1), new CatalogFieldSpec('wazaMax', 'wazaMax', '最大技能次数', '0~99', 0, 99, 1), new CatalogFieldSpec('love', 'love', '好感度', '0~999', 0, 999, 0)], '{"troops":9999,"troopsMax":9999,"atk":9,"def":9,"intel":9,"spd":9,"wazaNow":9,"wazaMax":9,"resetAction":true}', 'factionIdx')
  ], false),
  new CatalogGameEntry('rance01', 'system4', [
    new CatalogLockSpec(1, '锁定我方满 HP'), new CatalogLockSpec(2, '敌方 1 血秒杀'), new CatalogLockSpec(4, '锁定无限所持金'), new CatalogLockSpec(8, '宝箱与卡片必掉'), new CatalogLockSpec(16, '免疫异常状态')
  ], [
  ], [
  ], [
  ], false),
  new CatalogGameEntry('rance02', 'system4', [
    new CatalogLockSpec(1, '我方全员满 HP 与 SP'), new CatalogLockSpec(2, '敌方一击必杀'), new CatalogLockSpec(4, '锁定无限所持金'), new CatalogLockSpec(8, '无限消耗品'), new CatalogLockSpec(16, '禁止随机遇敌')
  ], [
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'r02Characters', 'r02CharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级 Lv', '1~99', 1, 99, 1), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999', 0, 9999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~9999', 1, 9999, 100), new CatalogFieldSpec('sp', 'sp', '当前 SP', '0~999', 0, 999, 50), new CatalogFieldSpec('spMax', 'spMax', '最大 SP', '0~999', 0, 999, 50), new CatalogFieldSpec('exp', 'exp', '经验 EXP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~999', 0, 999, 10), new CatalogFieldSpec('def', 'def', '防御', '0~999', 0, 999, 10), new CatalogFieldSpec('hit', 'hit', '命中', '0~999', 0, 999, 10), new CatalogFieldSpec('eva', 'eva', '回避', '0~999', 0, 999, 10), new CatalogFieldSpec('know', 'know', '知识', '0~999', 0, 999, 10), new CatalogFieldSpec('luck', 'luck', '幸运', '0~999', 0, 999, 10)], '{"lv":99,"hp":9999,"hpMax":9999,"sp":999,"spMax":999,"atk":999,"def":999,"hit":999,"eva":999,"know":999,"luck":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('rance03', 'system4', [
    new CatalogLockSpec(1, '我方 HP 不减'), new CatalogLockSpec(2, '技能零冷却'), new CatalogLockSpec(4, '无限道具'), new CatalogLockSpec(8, '战利品必掉'), new CatalogLockSpec(16, '敌方一击必杀')
  ], [
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'r03Characters', 'r03CharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级 Lv', '1~99', 1, 99, 1), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~99999', 1, 99999, 100), new CatalogFieldSpec('exp', 'exp', '经验 EXP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('str', 'str', '力量 STR', '0~999', 0, 999, 10), new CatalogFieldSpec('dex', 'dex', '敏捷 DEX', '0~999', 0, 999, 10), new CatalogFieldSpec('mind', 'mind', '精神 MIND', '0~999', 0, 999, 10)], '{"lv":99,"hp":9999,"hpMax":9999,"str":999,"dex":999,"mind":999}')
  ], false),
  new CatalogGameEntry('rance08', 'system4', [
    new CatalogLockSpec(1, '锁定我方满 HP'), new CatalogLockSpec(2, '敌方一击必杀'), new CatalogLockSpec(4, '无限技能次数'), new CatalogLockSpec(8, '魔剑满蓄力'), new CatalogLockSpec(16, '锁定无限所持金'), new CatalogLockSpec(32, '禁止随机遇敌')
  ], [
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'r08Characters', 'r08CharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级 Lv', '1~999', 1, 999, 1), new CatalogFieldSpec('lvMax', 'lvMax', '等级上限', '1~999', 1, 999, 35), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~99999', 1, 99999, 100), new CatalogFieldSpec('exp', 'exp', '经验 EXP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击 ATK', '0~9999', 0, 9999, 10), new CatalogFieldSpec('def', 'def', '防御 DEF', '0~9999', 0, 9999, 10), new CatalogFieldSpec('mag', 'mag', '魔力 MAG', '0~9999', 0, 9999, 10), new CatalogFieldSpec('res', 'res', '魔防 RES', '0~9999', 0, 9999, 10), new CatalogFieldSpec('spd', 'spd', '速度 SPD', '0~999', 0, 999, 10), new CatalogFieldSpec('hit', 'hit', '命中 HIT', '0~999', 0, 999, 10), new CatalogFieldSpec('eva', 'eva', '回避 EVA', '0~999', 0, 999, 10), new CatalogFieldSpec('crt', 'crt', '暴击 CRT', '0~999', 0, 999, 10), new CatalogFieldSpec('skillPts', 'skillPts', '技能点', '0~999', 0, 999, 0)], '{"lv":99,"lvMax":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"res":999,"spd":999,"hit":200,"eva":100,"crt":100,"skillPts":99,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('rance09', 'system4', [
    new CatalogLockSpec(1, '我方无伤满 HP'), new CatalogLockSpec(2, '敌方一击必杀'), new CatalogLockSpec(4, '无限行动'), new CatalogLockSpec(8, '金币必掉'), new CatalogLockSpec(16, '无限资源')
  ], [
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'r09Characters', 'r09CharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999', 0, 99999, 100), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '1~99999', 1, 99999, 100), new CatalogFieldSpec('atkMin', 'atkMin', '最小攻击', '0~9999', 0, 9999, 10), new CatalogFieldSpec('atkMax', 'atkMax', '最大攻击', '0~9999', 0, 9999, 10), new CatalogFieldSpec('magic', 'magic', '魔力', '0~9999', 0, 9999, 10), new CatalogFieldSpec('armoredMax', 'armoredMax', '装甲上限', '0~9999', 0, 9999, 10), new CatalogFieldSpec('fendMax', 'fendMax', '物防上限', '0~9999', 0, 9999, 10), new CatalogFieldSpec('resist', 'resist', '魔抗', '0~999', 0, 999, 10), new CatalogFieldSpec('evadeMax', 'evadeMax', '回避上限', '0~999', 0, 999, 10), new CatalogFieldSpec('critical', 'critical', '必杀率', '0~999', 0, 999, 10), new CatalogFieldSpec('speed', 'speed', '速度', '0~999', 0, 999, 10), new CatalogFieldSpec('move', 'move', '移动力', '0~99', 0, 99, 5), new CatalogFieldSpec('range', 'range', '射程', '0~99', 0, 99, 1), new CatalogFieldSpec('skillBonus', 'skillBonus', '技能点', '0~999', 0, 999, 0)], '{"hp":9999,"hpMax":9999,"atkMin":999,"atkMax":999,"magic":999,"armoredMax":999,"fendMax":999,"resist":99,"evadeMax":99,"critical":100,"speed":99,"move":15,"skillBonus":99,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('escalayer', 'system35', [
    new CatalogLockSpec(1, '战斗锁定我方满 HP'), new CatalogLockSpec(2, '锁定满性欲值'), new CatalogLockSpec(4, '敌方 1 血秒杀'), new CatalogLockSpec(8, '锁定满爱意值')
  ], [
  ], [
  ], [
  ], false),
  new CatalogGameEntry('rance06', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '我方满 HP 与行动力'), new CatalogLockSpec(4, '敌方 1 HP 秒杀'), new CatalogLockSpec(8, '无限消耗品'), new CatalogLockSpec(16, '最高开运值')
  ], [
    new CatalogActionSpec('rance06_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('rance06_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('rance06_a2', '全员回满 HP 与行动力', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('rance06_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('rance06_a4', '持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('rance06_a5', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"lvMax":99,"hp":9999,"hpMax":9999,"ap":99,"apMax":99,"atk":999,"def":999,"mag":999,"res":999,"hit":200,"eva":100,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('luck', 'luck', '开运值', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('lvMax', 'lvMax', '等级上限', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('ap', 'ap', '行动点', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('apMax', 'apMax', '行动上限', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('res', 'res', '魔防', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~9999999', 0, 9999999, 0)], '{"lv":99,"lvMax":99,"hp":9999,"hpMax":9999,"ap":99,"apMax":99,"atk":999,"def":999,"mag":999,"res":999,"hit":200,"eva":100,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('evenicle2', 'system4', [
    new CatalogLockSpec(1, '禁止随机遇敌'), new CatalogLockSpec(2, '我方全员满 HP'), new CatalogLockSpec(4, '无限技能点'), new CatalogLockSpec(8, '无限 BP'), new CatalogLockSpec(16, '敌方 1 HP 秒杀'), new CatalogLockSpec(32, '无限所持金')
  ], [
    new CatalogActionSpec('evenicle2_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('evenicle2_a1', '金钱设为 99999999', '{"gold":99999999}', true), new CatalogActionSpec('evenicle2_a2', '全员回满 HP 与 BP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('evenicle2_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('evenicle2_a4', '已持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('evenicle2_a5', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"mag":999,"def":999,"spd":999,"skillP":999,"bp":5,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skillP', 'skillP', '技能点', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('bp', 'bp', 'BP', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"mag":999,"def":999,"spd":999,"skillP":999,"bp":5,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('evenicle2rance', 'system4', [
    new CatalogLockSpec(1, '禁止随机遇敌'), new CatalogLockSpec(2, '我方全员满 HP'), new CatalogLockSpec(4, '无限技能点'), new CatalogLockSpec(8, '无限 BP'), new CatalogLockSpec(16, '敌方 1 HP 秒杀'), new CatalogLockSpec(32, '无限所持金')
  ], [
    new CatalogActionSpec('evenicle2rance_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('evenicle2rance_a1', '金钱设为 99999999', '{"gold":99999999}', true), new CatalogActionSpec('evenicle2rance_a2', '全员回满 HP 与 BP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('evenicle2rance_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('evenicle2rance_a4', '已持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('evenicle2rance_a5', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"mag":999,"def":999,"spd":999,"skillP":999,"bp":5,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skillP', 'skillP', '技能点', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('bp', 'bp', 'BP', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"mag":999,"def":999,"spd":999,"skillP":999,"bp":5,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('daibanchou', 'system4', [
    new CatalogLockSpec(1, '无限资金'), new CatalogLockSpec(2, '部下满体力与精力'), new CatalogLockSpec(4, '部下满忠诚度'), new CatalogLockSpec(8, '锁定回合为 1')
  ], [
    new CatalogActionSpec('daibanchou_a0', '资金 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('daibanchou_a1', '资金设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('daibanchou_a2', '部下满状态与忠诚', '{"cheat":"fullHeal"}', true), new CatalogActionSpec('daibanchou_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"vit":999,"vitMax":999,"atk":999,"hit":200,"eva":200,"love":100,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('turn', 'turn', '回合', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('vit', 'vit', '当前精力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('vitMax', 'vitMax', '最大精力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '忠诚度', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"vit":999,"vitMax":999,"atk":999,"hit":200,"eva":200,"love":100,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('daiteikoku', 'system4', [
    new CatalogLockSpec(1, '无限资源'), new CatalogLockSpec(2, '无限技术'), new CatalogLockSpec(4, '我方提督满 HP'), new CatalogLockSpec(8, '我方无限行动'), new CatalogLockSpec(16, '我方星域满治安')
  ], [
    new CatalogActionSpec('daiteikoku_a0', '资源 +10 万', '{"addResource":100000}', false), new CatalogActionSpec('daiteikoku_a1', '技术 +10 万', '{"addTechnology":100000}', false), new CatalogActionSpec('daiteikoku_a2', '资源与技术拉满', '{"resource":9999999,"technology":9999999}', true), new CatalogActionSpec('daiteikoku_a3', '提督回满 HP 并重置行动', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('daiteikoku_a4', '解锁全部战舰并补满 99', '{"cheat":"unlockShips"}', true), new CatalogActionSpec('daiteikoku_a5', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"scout":999,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('resource', 'resource', '资源', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('technology', 'technology', '技术', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('scout', 'scout', '索敌', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"scout":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('galzoo', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '100% 掉落'), new CatalogLockSpec(8, '禁止随机遇敌'), new CatalogLockSpec(16, '无限消耗品')
  ], [
    new CatalogActionSpec('galzoo_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('galzoo_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('galzoo_a2', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('galzoo_a3', '持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('galzoo_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"atk":999,"def":999,"mag":999,"res":999,"eva":100,"love":999,"boostBase":1}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('exp', 'exp', '迷宫经验', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('res', 'res', '魔防', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"atk":999,"def":999,"mag":999,"res":999,"eva":100,"love":999,"boostBase":1}')
  ], false),
  new CatalogGameEntry('toushin3', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '主角满 HP'), new CatalogLockSpec(4, '敌方 1 HP 秒杀'), new CatalogLockSpec(8, '禁止随机遇敌'), new CatalogLockSpec(16, '无限消耗品')
  ], [
    new CatalogActionSpec('toushin3_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('toushin3_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('toushin3_a2', '主角回满 HP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('toushin3_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('toushin3_a4', '持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('toushin3_a5', '主角一键强化', '{"cheat":"boostAll"}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('lv', 'lv', '等级', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~99999999', 0, 99999999, 0)
  ], [
  ], false),
  new CatalogGameEntry('bladebriders', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '我方满 HP'), new CatalogLockSpec(4, '敌方 1 HP 秒杀'), new CatalogLockSpec(8, '无限行动点数'), new CatalogLockSpec(16, '开启成长加成')
  ], [
    new CatalogActionSpec('bladebriders_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('bladebriders_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('bladebriders_a2', '我方回满 HP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('bladebriders_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('bladebriders_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"hit":200,"eva":200,"move":15,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('ap', 'ap', '行动点', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('move', 'move', '移动力', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"hit":200,"eva":200,"move":15,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('yorugakuru', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '我方满 HP'), new CatalogLockSpec(4, '免疫异常状态'), new CatalogLockSpec(8, '开启休闲双倍收益')
  ], [
    new CatalogActionSpec('yorugakuru_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('yorugakuru_a1', '金钱设为 999999', '{"gold":999999}', true), new CatalogActionSpec('yorugakuru_a2', '全员回血并清除异常', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('yorugakuru_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"spd":999,"hit":999,"mag":999,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"spd":999,"hit":999,"mag":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('waidonyo', 'system4', [
    new CatalogLockSpec(1, '我方满 HP'), new CatalogLockSpec(2, '无限金钱'), new CatalogLockSpec(4, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('waidonyo_a0', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('waidonyo_a1', '我方回满 HP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('waidonyo_a2', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('waidonyo_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"res":999,"hit":999,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('res', 'res', '魔防', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"res":999,"hit":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('sanbiki', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '我方满 HP'), new CatalogLockSpec(4, '满幸运且零厄运'), new CatalogLockSpec(8, '无限消耗品')
  ], [
    new CatalogActionSpec('sanbiki_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('sanbiki_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('sanbiki_a2', '全员回满 HP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('sanbiki_a3', '持有道具补满', '{"cheat":"maxItems"}', true), new CatalogActionSpec('sanbiki_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"spd":999,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('luck', 'luck', '幸运', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0)], '{"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"spd":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('dorapeko', 'system4', [
    new CatalogLockSpec(1, '我方满 HP'), new CatalogLockSpec(2, '满好感度'), new CatalogLockSpec(4, '我方无限行动')
  ], [
    new CatalogActionSpec('dorapeko_a0', '全员回满 HP 并重置行动', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('dorapeko_a1', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999,"love":100,"fullHeal":true}}', true)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999,"love":100,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('haruurare', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '成员满体力'), new CatalogLockSpec(4, '最高信用等级')
  ], [
    new CatalogActionSpec('haruurare_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('haruurare_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('haruurare_a2', '上缴额度清零', '{"quota":0}', true), new CatalogActionSpec('haruurare_a3', '全员体力回满', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('haruurare_a4', '解锁全部商品购买', '{"cheat":"unlockItems"}', true), new CatalogActionSpec('haruurare_a5', '全员一键强化', '{"exCharEdit":{"target":-1,"hp":100,"skill":999,"visual":999}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('credit', 'credit', '信用点数', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('quota', 'quota', '上缴额度', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skill', 'skill', '技巧', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('visual', 'visual', '魅力', '0~9999999', 0, 9999999, 0)], '{"hp":100,"skill":999,"visual":999}')
  ], false),
  new CatalogGameEntry('oyakorankan', 'system4', [
    new CatalogLockSpec(1, '满爱情防卫值'), new CatalogLockSpec(2, '满星级评价'), new CatalogLockSpec(4, '清空受孕槽'), new CatalogLockSpec(8, '敌方能力清零')
  ], [
    new CatalogActionSpec('oyakorankan_a0', '全员满防卫与星级并清零受孕槽', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('oyakorankan_a1', '敌方攻击与精力清零', '{"cheat":"weakenEnemy"}', false)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '防卫值', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('star', 'star', '星级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('fert', 'fert', '受孕槽', '0~9999999', 0, 9999999, 0)], '{"hp":999,"star":99,"fert":0}')
  ], false),
  new CatalogGameEntry('tsumashibori', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '满体力与精力'), new CatalogLockSpec(4, '女主满好感零嫉妒'), new CatalogLockSpec(8, '情敌精力清零'), new CatalogLockSpec(16, '无限消耗品')
  ], [
    new CatalogActionSpec('tsumashibori_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('tsumashibori_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('tsumashibori_a2', '回满体力精力与好感', '{"cheat":"fullHeal"}', true), new CatalogActionSpec('tsumashibori_a3', '情敌精力与好感清零', '{"cheat":"weakenEnemy"}', false), new CatalogActionSpec('tsumashibori_a4', '持有道具补满 99', '{"cheat":"maxItems"}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('sp', 'sp', '当前 SP', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('spMax', 'spMax', '最大 SP', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('lv', 'lv', '等级', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~99999999', 0, 99999999, 0)
  ], [
  ], false),
  new CatalogGameEntry('okusamajun', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '全员满 HP 与 MP')
  ], [
    new CatalogActionSpec('okusamajun_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('okusamajun_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('okusamajun_a2', '全员回满 HP 与 MP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('okusamajun_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"atk":999,"def":999,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mp', 'mp', '当前 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mpMax', 'mpMax', '最大 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"atk":999,"def":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('okusamantr', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '全员满 HP 与 MP')
  ], [
    new CatalogActionSpec('okusamantr_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('okusamantr_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('okusamantr_a2', '全员回满 HP 与 MP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('okusamantr_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"atk":999,"def":999,"fullHeal":true}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mp', 'mp', '当前 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mpMax', 'mpMax', '最大 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"atk":999,"def":999,"fullHeal":true}')
  ], false),
  new CatalogGameEntry('escalayer_reboot', 'system4', [
    new CatalogLockSpec(1, '满能量与 Libido'), new CatalogLockSpec(2, '满和平点与爱情'), new CatalogLockSpec(4, '常驻 Boost 强化'), new CatalogLockSpec(8, '强化护盾与攻防速')
  ], [
    new CatalogActionSpec('escalayer_reboot_a0', '和平点 +50000', '{"addPeace":50000}', false), new CatalogActionSpec('escalayer_reboot_a1', '回满能量并开启 Boost', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('escalayer_reboot_a2', '全属性一键强化', '{"cheat":"boostAll"}', true)
  ], [
    new CatalogFieldSpec('peace', 'peace', '和平点', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('love', 'love', '爱情', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('libido', 'libido', 'Libido', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('energy', 'energy', '能量', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('shield', 'shield', '护盾', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~99999999', 0, 99999999, 0)
  ], [
  ], false),
  new CatalogGameEntry('ixseal', 'system4', [
    new CatalogLockSpec(1, '女主满 HP 与能量'), new CatalogLockSpec(2, '清除污染度'), new CatalogLockSpec(4, '女主满好感度'), new CatalogLockSpec(8, '无限魔石板')
  ], [
    new CatalogActionSpec('ixseal_a0', '魔石板拉满 (12)', '{"gold":12}', true), new CatalogActionSpec('ixseal_a1', '全员回满 HP/能量并清除污染', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('ixseal_a2', '能源与魔石板拉满', '{"cheat":"maxItems"}', true), new CatalogActionSpec('ixseal_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"hp":999,"hpMax":999,"atk":999,"def":999,"spd":999,"energy":100,"love":999,"pollute":0}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '魔石板', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('energy', 'energy', '能源', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('energy', 'energy', '能量', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('pollute', 'pollute', '污染度', '0~9999999', 0, 9999999, 0)], '{"hp":999,"hpMax":999,"atk":999,"def":999,"spd":999,"energy":100,"love":999,"pollute":0}')
  ], false),
  new CatalogGameEntry('pascha3', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '无限行动点数'), new CatalogLockSpec(4, '全员满 HP/SP 与士气'), new CatalogLockSpec(8, '女主满好感度'), new CatalogLockSpec(16, '无限消耗品')
  ], [
    new CatalogActionSpec('pascha3_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('pascha3_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('pascha3_a2', '全员回满 HP/SP 与 AP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('pascha3_a3', '持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('pascha3_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"bp":999,"hp":9999,"sp":999}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('ap', 'ap', '行动点', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('bp', 'bp', 'BP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('sp', 'sp', '当前 SP', '0~9999999', 0, 9999999, 0)], '{"lv":99,"bp":999,"hp":9999,"sp":999}')
  ], false),
  new CatalogGameEntry('haharanman', 'system4', [
    new CatalogLockSpec(1, '无限行动点数'), new CatalogLockSpec(2, '满精神与恢复点'), new CatalogLockSpec(4, '开启免消耗与经验加成'), new CatalogLockSpec(8, '解除时段与行动限制')
  ], [
    new CatalogActionSpec('haharanman_a0', '回满行动点与精神', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('haharanman_a1', '开启全部官方辅助', '{"cheat":"boostAll"}', true)
  ], [
    new CatalogFieldSpec('ap', 'ap', '行动点', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('lv', 'lv', '等级', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('mental', 'mental', '精神力', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('refresh', 'refresh', '恢复点数', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('days', 'days', '剩余天数', '0~99999999', 0, 99999999, 0)
  ], [
  ], false),
  new CatalogGameEntry('tsumamigui3', 'system4', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '无限精力'), new CatalogLockSpec(4, '清除情敌痕迹'), new CatalogLockSpec(8, '无限消耗品')
  ], [
    new CatalogActionSpec('tsumamigui3_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('tsumamigui3_a1', '金钱设为 999999', '{"gold":999999}', true), new CatalogActionSpec('tsumamigui3_a2', '回满精力并清除情敌', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('tsumamigui3_a3', '持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('tsumamigui3_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":10,"love":999,"rival":0}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('energy', 'energy', '精力', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('seed', 'seed', '主角进度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('rival', 'rival', '情敌值', '0~9999999', 0, 9999999, 0)], '{"lv":10,"love":999,"rival":0}')
  ], false),
  new CatalogGameEntry('maman', 'system4', [
    new CatalogLockSpec(1, '无限道具'), new CatalogLockSpec(2, '满野性与心情'), new CatalogLockSpec(4, '女主满好感度')
  ], [
    new CatalogActionSpec('maman_a0', '补满道具与心情', '{"cheat":"fullHeal"}', true), new CatalogActionSpec('maman_a1', '全属性与好感强化', '{"cheat":"boostAll"}', true)
  ], [
    new CatalogFieldSpec('condom', 'condom', '道具数', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('wild', 'wild', '野性度', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('mcon', 'mcon', '恋母度', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('humor', 'humor', '心情', '0~99999999', 0, 99999999, 0)
  ], [
  ], false),
  new CatalogGameEntry('haruka', 'system4', [
    new CatalogLockSpec(1, '我方满障壁与淫力'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '行动骰子满 (8)'), new CatalogLockSpec(8, '和平度锁定 100'), new CatalogLockSpec(16, '鬼畜度锁定 0'), new CatalogLockSpec(32, '女主满好感度')
  ], [
    new CatalogActionSpec('haruka_a0', '全员回满障壁与淫力', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('haruka_a1', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('haruka_a2', '和平度 100 且鬼畜度清零', '{"peace":100,"dark":0}', true), new CatalogActionSpec('haruka_a3', '清除败北与凌辱计数', '{"cheat":"clearDefeats"}', true), new CatalogActionSpec('haruka_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"hp":99,"hpMax":99,"energy":99,"love":99,"atk":99,"def":99,"spd":99,"border":10}}', true)
  ], [
    new CatalogFieldSpec('sai', 'sai', '行动骰子', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('peace', 'peace', '和平度', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('dark', 'dark', '鬼畜度', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('libido', 'libido', '欲求度', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('days', 'days', '期限天数', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('energy', 'energy', '淫力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '反应', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('border', 'border', '恋爱值', '0~9999999', 0, 9999999, 0)], '{"hp":99,"hpMax":99,"energy":99,"love":99,"atk":99,"def":99,"spd":99,"border":10}')
  ], false),
  new CatalogGameEntry('pastelchime2', 'system4', [
    new CatalogLockSpec(1, '全员满 HP/MP/CP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '迷宫时间冻结')
  ], [
    new CatalogActionSpec('pastelchime2_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('pastelchime2_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('pastelchime2_a2', '学分 +100', '{"addCredits":100}', false), new CatalogActionSpec('pastelchime2_a3', '全员回满 HP/MP/CP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('pastelchime2_a4', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('pastelchime2_a5', '已持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('pastelchime2_a6', '全女主好感与恋爱值拉满', '{"cheat":"maxAffection"}', true), new CatalogActionSpec('pastelchime2_a7', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":50,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"cp":999,"cpMax":999,"atk":999,"spd":999,"mag":999,"hit":999}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('credits', 'credits', '学分', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mp', 'mp', '当前 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mpMax', 'mpMax', '最大 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('cp', 'cp', '当前 CP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('cpMax', 'cpMax', '最大 CP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('romance', 'romance', '恋爱值', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('credits', 'credits', '学分', '0~9999999', 0, 9999999, 0)], '{"lv":50,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"cp":999,"cpMax":999,"atk":999,"spd":999,"mag":999,"hit":999}')
  ], false),
  new CatalogGameEntry('paschacpp', 'system4', [
    new CatalogLockSpec(1, '全员满 HP/MP/CP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('paschacpp_a0', '金钱 +10 万', '{"addGold":100000}', false), new CatalogActionSpec('paschacpp_a1', '金钱设为 9999999', '{"gold":9999999}', true), new CatalogActionSpec('paschacpp_a2', '学分 +100', '{"addCredits":100}', false), new CatalogActionSpec('paschacpp_a3', '全员回满 HP/MP/CP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('paschacpp_a4', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('paschacpp_a5', '已持有道具补满 99', '{"cheat":"maxItems"}', true), new CatalogActionSpec('paschacpp_a6', '全女主好感与恋爱值拉满', '{"cheat":"maxAffection"}', true), new CatalogActionSpec('paschacpp_a7', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":50,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"cp":999,"cpMax":999,"atk":999,"spd":999,"mag":999,"hit":999}}', true)
  ], [
    new CatalogFieldSpec('gold', 'gold', '金钱', '0~99999999', 0, 99999999, 0), new CatalogFieldSpec('credits', 'credits', '学分', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mp', 'mp', '当前 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mpMax', 'mpMax', '最大 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('cp', 'cp', '当前 CP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('cpMax', 'cpMax', '最大 CP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('love', 'love', '好感度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('romance', 'romance', '恋爱值', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('credits', 'credits', '学分', '0~9999999', 0, 9999999, 0)], '{"lv":50,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"cp":999,"cpMax":999,"atk":999,"spd":999,"mag":999,"hit":999}')
  ], false),
  new CatalogGameEntry('dalkgaiden', 'system4', [
    new CatalogLockSpec(1, '全员满体力/移动/必杀'), new CatalogLockSpec(2, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('dalkgaiden_a0', '全员回满体力与行动', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('dalkgaiden_a1', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('dalkgaiden_a2', '重置当前回合为 1', '{"cheat":"resetTurn"}', true), new CatalogActionSpec('dalkgaiden_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":50,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"mdef":999,"hit":999,"eva":999,"mov":20,"movMax":20,"special":99}}', true)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mdef', 'mdef', '魔抵', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mov', 'mov', '移动', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('movMax', 'movMax', '最大移动', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('special', 'special', '必杀次数', '0~9999999', 0, 9999999, 0)], '{"lv":50,"hp":9999,"hpMax":9999,"atk":999,"def":999,"mag":999,"mdef":999,"hit":999,"eva":999,"mov":20,"movMax":20,"special":99}')
  ], false),
  new CatalogGameEntry('dungeonsdolls', 'system4', [
    new CatalogLockSpec(1, '全员满 HP 并解麻痹'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '禁止随机遇敌')
  ], [
    new CatalogActionSpec('dungeonsdolls_a0', '全员回满 HP 与槽位', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('dungeonsdolls_a1', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('dungeonsdolls_a2', '解锁全部人偶', '{"cheat":"unlockDolls"}', true), new CatalogActionSpec('dungeonsdolls_a3', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"atk":999}}', true)
  ], [
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"atk":999}')
  ], false),
  new CatalogGameEntry('shamanssanctuary', 'system4', [
    new CatalogLockSpec(1, '全员满体力/精神/气合'), new CatalogLockSpec(2, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('shamanssanctuary_a0', '共享经验 +50000', '{"addExp":50000}', false), new CatalogActionSpec('shamanssanctuary_a1', '共享经验设为 999999', '{"exp":999999}', true), new CatalogActionSpec('shamanssanctuary_a2', '全员回满体力/精神/气合', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('shamanssanctuary_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('shamanssanctuary_a4', '全员一键强化', '{"exCharEdit":{"target":-1,"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"ki":999,"kiMax":999,"atk":999,"mag":999,"def":999,"mdef":999,"hit":999,"eva":999,"act":999,"pts":999}}', true)
  ], [
    new CatalogFieldSpec('exp', 'exp', '共享经验', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mp', 'mp', '当前 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mpMax', 'mpMax', '最大 MP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('ki', 'ki', '气合', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('kiMax', 'kiMax', '气合上限', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mag', 'mag', '魔力', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('mdef', 'mdef', '抵抗', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hit', 'hit', '命中', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('eva', 'eva', '回避', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('act', 'act', '行动', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('pts', 'pts', '加点', '0~9999999', 0, 9999999, 0)], '{"hp":9999,"hpMax":9999,"mp":999,"mpMax":999,"ki":999,"kiMax":999,"atk":999,"mag":999,"def":999,"mdef":999,"hit":999,"eva":999,"act":999,"pts":999}')
  ], false),
  new CatalogGameEntry('harukaninja', 'system4', [
    new CatalogLockSpec(1, '全员满 HP 与 SP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('harukaninja_a0', '技能券 +100', '{"addTickets":100}', false), new CatalogActionSpec('harukaninja_a1', '技能券设为 9999', '{"tickets":9999}', true), new CatalogActionSpec('harukaninja_a2', '全员回满 HP 与 SP', '{"cheat":"fullHeal"}', false), new CatalogActionSpec('harukaninja_a3', '敌方 HP 设为 1', '{"cheat":"enemy1Hp"}', false), new CatalogActionSpec('harukaninja_a4', '技能与被动补满', '{"cheat":"maxItems"}', true), new CatalogActionSpec('harukaninja_a5', '全员一键强化', '{"exCharEdit":{"target":-1,"lv":99,"hp":9999,"hpMax":9999,"sp":999,"spMax":999,"atk":999,"def":999,"spd":999,"skillSpace":99}}', true)
  ], [
    new CatalogFieldSpec('tickets', 'tickets', '技能券', '0~99999999', 0, 99999999, 0)
  ], [
    new CatalogCharGroupSpec('chars', '角色属性编辑', 'characters', 'exCharEdit', 'target', 'index', [new CatalogFieldSpec('lv', 'lv', '等级', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('exp', 'exp', '经验', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hp', 'hp', '当前 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('hpMax', 'hpMax', '最大 HP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('sp', 'sp', '当前 SP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spMax', 'spMax', '最大 SP', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('atk', 'atk', '攻击', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('def', 'def', '防御', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('spd', 'spd', '速度', '0~9999999', 0, 9999999, 0), new CatalogFieldSpec('skillSpace', 'skillSpace', '技能槽', '0~9999999', 0, 9999999, 0)], '{"lv":99,"hp":9999,"hpMax":9999,"sp":999,"spMax":999,"atk":999,"def":999,"spd":999,"skillSpace":99}')
  ], false),
  new CatalogGameEntry('daiakuji', 'system35', [
    new CatalogLockSpec(1, '无限资金'), new CatalogLockSpec(2, '债务清零'), new CatalogLockSpec(4, '全员高体力'), new CatalogLockSpec(8, '满忠诚与人气')
  ], [
    new CatalogActionSpec('daiakuji_a0', '资金 +10000', 'da_gold_add=10000', false), new CatalogActionSpec('daiakuji_a1', '资金设为 60000', 'da_gold_max', true), new CatalogActionSpec('daiakuji_a2', '债务清零', 'da_debt_zero', true), new CatalogActionSpec('daiakuji_a3', '全员体力强化 999', 'da_hp_boost', true), new CatalogActionSpec('daiakuji_a4', '满忠诚与店铺人气', 'da_love_max', true), new CatalogActionSpec('daiakuji_a5', '区域治安最佳', 'da_security_max', true), new CatalogActionSpec('daiakuji_a6', '解锁全部特殊道具', 'da_items_unlock', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('rance5d', 'system35', [
    new CatalogLockSpec(1, '全员满 HP'), new CatalogLockSpec(2, '无限迷宫行动'), new CatalogLockSpec(4, '道具满耐久'), new CatalogLockSpec(8, '金块与经验玉满额')
  ], [
    new CatalogActionSpec('rance5d_a0', '全员回满 HP', 'r5d_heal', false), new CatalogActionSpec('rance5d_a1', '全员能力大幅强化', 'r5d_stats_boost', true), new CatalogActionSpec('rance5d_a2', '金块与经验玉补满 99', 'r5d_gold_exp', true), new CatalogActionSpec('rance5d_a3', '全女主好感度 100', 'r5d_love_max', true), new CatalogActionSpec('rance5d_a4', '道具耐久度补满 99', 'r5d_durability', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('tsumamigui', 'system35', [
    new CatalogLockSpec(1, '无限耐久力'), new CatalogLockSpec(2, '技巧等级全满')
  ], [
    new CatalogActionSpec('tsumamigui_a0', '耐久力设为 999', 'tm1_stamina_max', true), new CatalogActionSpec('tsumamigui_a1', '全技巧等级设为 10', 'tm1_tech_max', true), new CatalogActionSpec('tsumamigui_a2', '女主等级设为 10', 'tm1_heroine_max', true), new CatalogActionSpec('tsumamigui_a3', '经验值 +500', 'tm1_exp_add=500', false)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('kichikuou', 'system35', [
    new CatalogLockSpec(1, '无限资金'), new CatalogLockSpec(2, '我方无限行动')
  ], [
    new CatalogActionSpec('kichikuou_a0', '资金 +1000（×10万G）', 'kr_gold_add=1000', false), new CatalogActionSpec('kichikuou_a1', '资金拉满 60000', 'kr_gold_max', true), new CatalogActionSpec('kichikuou_a2', '重置部队行动', 'kr_reset_actions', false)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('kaerunyo', 'system35', [
    new CatalogLockSpec(1, '无限金钱'), new CatalogLockSpec(2, '无限捕获绳')
  ], [
    new CatalogActionSpec('kaerunyo_a0', '金钱 +10000', 'kn_gold_add=10000', false), new CatalogActionSpec('kaerunyo_a1', '金钱拉满 60000', 'kn_gold_max', true), new CatalogActionSpec('kaerunyo_a2', '捕获绳与命中羽补满 99', 'kn_items_max', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('rance04', 'system35', [
    new CatalogLockSpec(1, '全员满 HP 与气力'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '无限金钱')
  ], [
    new CatalogActionSpec('rance04_a0', '金钱 +10000', 'r04_gold_add=10000', false), new CatalogActionSpec('rance04_a1', '金钱拉满', 'r04_gold_max', true), new CatalogActionSpec('rance04_a2', '全员回满 HP 与气力', 'r04_heal', false), new CatalogActionSpec('rance04_a3', '敌方 HP 设为 1', 'r04_enemy_onehit', false), new CatalogActionSpec('rance04_a4', '重置全员行动', 'r04_reset_actions', false), new CatalogActionSpec('rance04_a5', '经验值 +5000', 'r04_exp_add=5000', true), new CatalogActionSpec('rance04_a6', '全员属性强化', 'r04_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('tsumamigui2', 'system35', [
    new CatalogLockSpec(1, '无限体力'), new CatalogLockSpec(2, '无限金钱'), new CatalogLockSpec(4, '零惩罚与零优树不满度')
  ], [
    new CatalogActionSpec('tsumamigui2_a0', '体力回满', 'tm2_stamina_max', false), new CatalogActionSpec('tsumamigui2_a1', '金钱 +1000', 'tm2_gold_add=1000', false), new CatalogActionSpec('tsumamigui2_a2', '金钱拉满', 'tm2_gold_max', true), new CatalogActionSpec('tsumamigui2_a3', '全属性拉满', 'tm2_stats_max', true), new CatalogActionSpec('tsumamigui2_a4', '全女主好感拉满', 'tm2_love_max', true), new CatalogActionSpec('tsumamigui2_a5', '清除惩罚与不满度', 'tm2_clear_penalty', false), new CatalogActionSpec('tsumamigui2_a6', '解锁全回想', 'tm2_unlock_recall', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('toushin1', 'system35', [
    new CatalogLockSpec(1, '锁定满 HP 与气力'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '无限金钱')
  ], [
    new CatalogActionSpec('toushin1_a0', '金钱 +10000', 't1_gold_add=10000', false), new CatalogActionSpec('toushin1_a1', '金钱拉满', 't1_gold_max', true), new CatalogActionSpec('toushin1_a2', '回满 HP 与气力', 't1_heal', false), new CatalogActionSpec('toushin1_a3', '敌方 HP 设为 1', 't1_enemy_onehit', false), new CatalogActionSpec('toushin1_a4', '经验值 +5000', 't1_exp_add=5000', true), new CatalogActionSpec('toushin1_a5', '消耗道具补满', 't1_items_max', true), new CatalogActionSpec('toushin1_a6', '角色属性强化', 't1_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('toushin2', 'system35', [
    new CatalogLockSpec(1, '锁定满 HP 与 SP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '无限金钱')
  ], [
    new CatalogActionSpec('toushin2_a0', '金钱 +10000', 't2_gold_add=10000', false), new CatalogActionSpec('toushin2_a1', '金钱拉满', 't2_gold_max', true), new CatalogActionSpec('toushin2_a2', '回满 HP 与 SP', 't2_heal', false), new CatalogActionSpec('toushin2_a3', '敌方 HP 设为 1', 't2_enemy_onehit', false), new CatalogActionSpec('toushin2_a4', '经验值 +5000', 't2_exp_add=5000', true), new CatalogActionSpec('toushin2_a5', '角色属性强化', 't2_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('onlyyourecross', 'system35', [
    new CatalogLockSpec(1, '全员满 HP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '冻结大王倒计时'), new CatalogLockSpec(8, '满汉值')
  ], [
    new CatalogActionSpec('onlyyourecross_a0', '全员回满 HP', 'oyr_heal', false), new CatalogActionSpec('onlyyourecross_a1', '敌方 HP 设为 1', 'oyr_enemy_onehit', false), new CatalogActionSpec('onlyyourecross_a2', '重置大王倒计时', 'oyr_timer_max', false), new CatalogActionSpec('onlyyourecross_a3', '汉值拉满', 'oyr_otoko_max', false), new CatalogActionSpec('onlyyourecross_a4', '全员属性强化', 'oyr_stats_boost', true), new CatalogActionSpec('onlyyourecross_a5', '解锁全部技能', 'oyr_skills_unlock', true), new CatalogActionSpec('onlyyourecross_a6', '解锁全鉴赏', 'oyr_unlock_gallery', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('pastelchime', 'system35', [
    new CatalogLockSpec(1, '全员满 HP/MP/CP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '无限金钱')
  ], [
    new CatalogActionSpec('pastelchime_a0', '金钱 +10000', 'pc1_gold_add=10000', false), new CatalogActionSpec('pastelchime_a1', '金钱拉满', 'pc1_gold_max', true), new CatalogActionSpec('pastelchime_a2', '学分 +100', 'pc1_credits_add=100', false), new CatalogActionSpec('pastelchime_a3', '全员回满 HP/MP/CP', 'pc1_heal', false), new CatalogActionSpec('pastelchime_a4', '敌方 HP 设为 1', 'pc1_enemy_onehit', false), new CatalogActionSpec('pastelchime_a5', '经验值 +5000', 'pc1_exp_add=5000', true), new CatalogActionSpec('pastelchime_a6', '全女主好感拉满', 'pc1_love_max', true), new CatalogActionSpec('pastelchime_a7', '全员属性强化', 'pc1_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('dalk', 'system35', [
    new CatalogLockSpec(1, '全员满 HP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '无限金钱')
  ], [
    new CatalogActionSpec('dalk_a0', '金钱 +10000', 'dk_gold_add=10000', false), new CatalogActionSpec('dalk_a1', '金钱拉满', 'dk_gold_max', true), new CatalogActionSpec('dalk_a2', 'DIP 点数 +5000', 'dk_dip_add=5000', false), new CatalogActionSpec('dalk_a3', '全员回满 HP', 'dk_heal', false), new CatalogActionSpec('dalk_a4', '敌方 HP 设为 1', 'dk_enemy_onehit', false), new CatalogActionSpec('dalk_a5', '回复药补满', 'dk_potions_max', true), new CatalogActionSpec('dalk_a6', '经验值 +5000', 'dk_exp_add=5000', true), new CatalogActionSpec('dalk_a7', '全员属性强化', 'dk_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('oudouyuusha', 'system35', [
    new CatalogLockSpec(1, '锁定满 HP 与 MP'), new CatalogLockSpec(2, '敌方 1 HP 秒杀'), new CatalogLockSpec(4, '无限金钱')
  ], [
    new CatalogActionSpec('oudouyuusha_a0', '金钱 +10000', 'oy_gold_add=10000', false), new CatalogActionSpec('oudouyuusha_a1', '金钱拉满', 'oy_gold_max', true), new CatalogActionSpec('oudouyuusha_a2', '回满 HP 与 MP', 'oy_heal', false), new CatalogActionSpec('oudouyuusha_a3', '敌方 HP 设为 1', 'oy_enemy_onehit', false), new CatalogActionSpec('oudouyuusha_a4', '经验值 +5000', 'oy_exp_add=5000', true), new CatalogActionSpec('oudouyuusha_a5', '解锁全部技能', 'oy_skills_unlock', true), new CatalogActionSpec('oudouyuusha_a6', '消耗道具补满', 'oy_items_max', true), new CatalogActionSpec('oudouyuusha_a7', '全员属性强化', 'oy_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('rance41', 'system3', [
    new CatalogLockSpec(1, '全员满体力/生命/气力'), new CatalogLockSpec(2, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('rance41_a0', '全员回满体力/生命/气力', 'r41_heal', false), new CatalogActionSpec('rance41_a1', '敌方 HP 设为 1', 'r41_enemy_onehit', false), new CatalogActionSpec('rance41_a2', '道具补满', 'r41_items_max', true), new CatalogActionSpec('rance41_a3', '经验值拉满', 'r41_exp_max', true), new CatalogActionSpec('rance41_a4', '全员属性强化', 'r41_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('rance42', 'system3', [
    new CatalogLockSpec(1, '全员满体力/生命/气力'), new CatalogLockSpec(2, '敌方 1 HP 秒杀')
  ], [
    new CatalogActionSpec('rance42_a0', '全员回满体力/生命/气力', 'r42_heal', false), new CatalogActionSpec('rance42_a1', '敌方 HP 设为 1', 'r42_enemy_onehit', false), new CatalogActionSpec('rance42_a2', '道具补满', 'r42_items_max', true), new CatalogActionSpec('rance42_a3', '经验值拉满', 'r42_exp_max', true), new CatalogActionSpec('rance42_a4', '全员属性强化', 'r42_stats_boost', true)
  ], [
  ], [
  ], false),
  new CatalogGameEntry('gakuenking', 'system3', [
    new CatalogLockSpec(1, '满兵力与必杀槽'), new CatalogLockSpec(2, '敌方 1 兵力秒杀'), new CatalogLockSpec(4, '无限资金')
  ], [
    new CatalogActionSpec('gakuenking_a0', '资金 +10000', 'gk_money_add=10000', false), new CatalogActionSpec('gakuenking_a1', '资金拉满', 'gk_money_max', true), new CatalogActionSpec('gakuenking_a2', '补满兵力与必杀槽', 'gk_troops_fill', false), new CatalogActionSpec('gakuenking_a3', '预备兵 +5000', 'gk_reserve_add=5000', false), new CatalogActionSpec('gakuenking_a4', '敌方兵力设为 1', 'gk_enemy_onehit', false), new CatalogActionSpec('gakuenking_a5', '道具补满', 'gk_items_max', true), new CatalogActionSpec('gakuenking_a6', '全员属性强化', 'gk_stats_boost', true)
  ], [
  ], [
  ], false),
];

export function normalizeModifierGameId(gameId: string): string {
  const id: string = gameId.trim().toLowerCase();
  if (id === 'escalayerreboot') return 'escalayer_reboot';
  if (id === 'rance41_eng') return 'rance41';
  if (id === 'rance42_eng') return 'rance42';
  if (id === 'gakuen_king') return 'gakuenking';
  return id;
}

export function findCatalogGame(gameId: string): CatalogGameEntry | null {
  const norm: string = normalizeModifierGameId(gameId);
  if (norm.length === 0) {
    return null;
  }
  for (let i = 0; i < CATALOG_ENTRIES.length; i++) {
    if (CATALOG_ENTRIES[i].gameId === norm) {
      return CATALOG_ENTRIES[i];
    }
  }
  return null;
}

export function getCatalogGameCount(): number {
  return CATALOG_ENTRIES.length;
}
