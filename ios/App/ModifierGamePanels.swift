import Foundation

struct SengokuItem: Identifiable, Equatable {
    let itemId: Int
    let name: String
    let desc: String
    let type: Int
    let count: Int
    let found: Bool
    let stackable: Bool
    let owner: String
    var id: Int { itemId }

    var typeLabelKey: String {
        switch type {
        case 1: return "消耗品"
        case 2: return "可装备"
        case 3: return "固定装备"
        case 9: return "事件物品"
        default: return "其他"
        }
    }
}

struct UnifiedModItem: Identifiable, Equatable {
    let id: String
    let itemId: Int
    let name: String
    let desc: String
    let category: String
    let type: Int
    let count: Int
    let maxCount: Int
    let stackable: Bool
    let owner: String
    let atk: Int?
    let hp: Int?

    var categoryLabelKey: String {
        switch category {
        case "consumable": return "消耗品"
        case "equip": return "可装备"
        case "badge": return "徽章"
        case "card": return "卡牌"
        case "key": return "事件物品"
        default: return "道具"
        }
    }
}

struct ModifierCharacter: Identifiable {
    let target: [String: Int]
    let name: String
    let state: [String: Any]
    var id: [String: Int] { target }
    var isAllTargets: Bool { target["target"] == -1 || target["charIdx"] == -1 || target["index"] == -1 }
}

struct ModifierCharacters {
    let prefix: String
    let fields: [ModifierField]
    let boost: [String: Any]
    var listKey: String? = nil
    var editKey: String? = nil
    var indexKey: String? = nil
    var scopeKey: String? = nil
    var customTitle: String? = nil
    var includeAllRow: Bool = true

    var title: String { customTitle ?? (prefix == "sr" ? "武将属性" : "角色属性") }

    func rows(in state: [String: Any], localize: (String) -> String = { $0 }) -> [ModifierCharacter] {
        let isSengoku = prefix == "sr"
        let resolvedListKey = listKey ?? "\(prefix)Characters"
        let resolvedIndexKey = indexKey ?? (isSengoku ? "charIdx" : "target")
        let rowIndexKey = isSengoku ? "charIdx" : "index"
        let characters = (state[resolvedListKey] as? [[String: Any]] ?? []).compactMap { row -> ModifierCharacter? in
            guard let index = ModifierBridge.integer(row[rowIndexKey]), index >= 0 else { return nil }
            var target = [resolvedIndexKey: index]
            if isSengoku {
                guard let faction = ModifierBridge.integer(row["factionIdx"]) else { return nil }
                target["factionIdx"] = faction
            } else if let scopeKey, let scopeVal = ModifierBridge.integer(row[scopeKey]) {
                target[scopeKey] = scopeVal
            }
            let name = row["name"] as? String ?? ""
            return ModifierCharacter(target: target, name: name.isEmpty ? "#\(index)" : name, state: row)
        }
        guard let first = characters.first else { return [] }
        guard includeAllRow else { return characters }
        var target = [resolvedIndexKey: -1]
        if isSengoku {
            target["factionIdx"] = first.target["factionIdx"]
        } else if let scopeKey, let scopeVal = first.target[scopeKey] {
            target[scopeKey] = scopeVal
        }
        return [ModifierCharacter(target: target, name: localize(isSengoku ? "全体武将" : "全体角色"), state: [:])] + characters
    }

    func action(for character: ModifierCharacter, values: [String: Any]) -> [String: Any] {
        var payload = values
        if prefix == "sr", let resetAction = ModifierBridge.integer(payload["resetAction"]) {
            payload["resetAction"] = resetAction != 0
        }
        for (key, value) in character.target { payload[key] = value }
        return [editKey ?? "\(prefix)CharEdit": payload]
    }
}

struct System35ModifierAction: Identifiable {
    let label: String
    let action: String
    let highRisk: Bool
    let isGlobalSave: Bool
    var id: String { action }

    init(_ label: String, _ action: String, highRisk: Bool = false, isGlobalSave: Bool = false) {
        self.label = label
        self.action = action
        self.highRisk = highRisk
        self.isGlobalSave = isGlobalSave
    }
}

struct System35ModifierPanel {
    let game: ModifierGame
    let fields: [(String, String)]
    let actions: [System35ModifierAction]
}

struct ModifierGamePanel {
    let game: ModifierGame
    let resourceTitle: String
    let resources: [ModifierField]
    let resourceAction: ModifierCheat?
    let characters: ModifierCharacters?

    init(_ id: String, _ name: String, _ lockGame: modifier_lock_game? = nil, locks: [String],
         cheats: [ModifierCheat], resourceTitle: String = "资源修改", resources: [ModifierField] = [],
         resourceAction: ModifierCheat? = nil, characters: ModifierCharacters? = nil) {
        game = ModifierGame(id: id, name: name, lockGame: lockGame, locks: Self.locks(locks),
                            cheats: cheats, supportsCheatCodes: false)
        self.resourceTitle = resourceTitle
        self.resources = resources
        self.resourceAction = resourceAction
        self.characters = characters
    }

    static func locks(_ titles: [String]) -> [ModifierLock] {
        titles.enumerated().map { ModifierLock(bit: 1 << $0.offset, title: $0.element) }
    }

    private static func cheat(_ title: String, _ action: [String: Any], amount: Int? = nil,
                              highRisk: Bool = false, isGlobalSave: Bool = false) -> ModifierCheat {
        ModifierCheat(title: title, action: action, done: "已提交修改", amount: amount,
                      highRisk: highRisk, isGlobalSave: isGlobalSave)
    }

    private static func resource(_ key: String, _ label: String, _ stateKey: String) -> ModifierField {
        ModifierField(key, label, stateKey: stateKey)
    }

    private static func goldCheats(_ prefix: String, max: Int, add: [Int] = [10_000, 100_000]) -> [ModifierCheat] {
        add.map { cheat("金钱 +%lld 万", ["\(prefix)AddGold": $0], amount: $0 / 10_000) }
            + [cheat("金钱设为 %lld", ["\(prefix)Gold": max], amount: max, highRisk: true)]
    }

    private static func boostAll(_ characters: ModifierCharacters) -> ModifierCheat {
        let party = ModifierCharacter(target: ["target": -1], name: "", state: [:])
        return cheat("全员一键强化", characters.action(for: party, values: characters.boost), highRisk: true)
    }

    private static let hp = [ModifierField("hp", "当前 HP"), ModifierField("hpMax", "最大 HP")]
    private static let level = ModifierField("lv", "等级")
    private static let experience = ModifierField("exp", "经验")
    private static let sr = ModifierCharacters(prefix: "sr", fields: [
        .init("troops", "当前兵力"), .init("troopsMax", "最大兵力"), .init("atk", "攻击"), .init("def", "防御"),
        .init("intel", "智力"), .init("spd", "速度"), .init("love", "好感度"), .init("wazaNow", "当前技数"),
        .init("wazaMax", "最大技数"), .init("resetAction", "重置行动（1）"),
    ], boost: ["troops": 9999, "troopsMax": 9999, "atk": 99, "def": 99, "intel": 99, "spd": 99, "love": 99, "resetAction": 1])
    private static let r02 = ModifierCharacters(prefix: "r02", fields: [level, experience] + hp + [
        .init("sp", "当前 SP"), .init("spMax", "最大 SP"), .init("atk", "攻击"), .init("def", "防御"),
        .init("know", "魔力知性"), .init("hit", "命中"), .init("eva", "回避"), .init("luck", "幸运"),
    ], boost: ["lv": 50, "hp": 999, "hpMax": 999, "sp": 200, "spMax": 200, "atk": 500, "def": 500, "know": 500,
               "hit": 200, "eva": 100, "luck": 99, "fullHeal": true])
    private static let r03 = ModifierCharacters(prefix: "r03", fields: hp + [level, experience,
        .init("str", "物理"), .init("mind", "魔法"), .init("dex", "灵巧"),
    ], boost: ["hp": 9999, "hpMax": 9999, "lv": 99, "str": 999, "mind": 999, "dex": 999])
    private static let r08 = ModifierCharacters(prefix: "r08", fields: hp + [level, .init("lvMax", "等级上限"), experience,
        .init("atk", "攻击"), .init("mag", "魔力"), .init("def", "物防"), .init("res", "魔防"), .init("spd", "速度"),
        .init("hit", "命中"), .init("eva", "回避"), .init("crt", "必杀率"), .init("skillPts", "技能点"),
    ], boost: ["hp": 9999, "hpMax": 9999, "lv": 99, "atk": 999, "mag": 999, "def": 999, "res": 999, "spd": 999,
               "hit": 999, "eva": 99, "crt": 100, "skillPts": 99, "fullHeal": true])
    private static let r09 = ModifierCharacters(prefix: "r09", fields: hp + [
        .init("atkMin", "最小破坏力"), .init("atkMax", "最大破坏力"), .init("magic", "魔力"), .init("resist", "异常耐性"),
        .init("move", "移动力"), .init("range", "射程"), .init("critical", "必杀率"), .init("speed", "行动速度"),
        .init("evadeMax", "回避上限"), .init("fendMax", "招架上限"), .init("armoredMax", "装甲上限"),
        .init("skillBonus", "技能强化点"),
    ], boost: ["hp": 9999, "hpMax": 9999, "atkMin": 5000, "atkMax": 9999, "magic": 9999, "resist": 999,
               "move": 12, "critical": 100, "speed": 999, "evadeMax": 999, "fendMax": 999, "armoredMax": 999, "fullHeal": true])

    private static func exGoldCheats(max: Int = 9_999_999, add: [Int] = [100_000]) -> [ModifierCheat] {
        add.map { cheat("金钱 +%lld 万", ["addGold": $0], amount: $0 / 10_000) }
            + [cheat("金钱设为 %lld", ["gold": max], amount: max, highRisk: true)]
    }

    private static let exR06 = ModifierCharacters(prefix: "ex", fields: [
        level, .init("lvMax", "等级上限"), .init("hp", "当前 HP"), .init("hpMax", "最大 HP"),
        .init("ap", "行动点"), .init("apMax", "行动上限"), experience,
        .init("atk", "攻击"), .init("def", "防御"), .init("mag", "魔力"), .init("res", "魔防"),
        .init("hit", "命中"), .init("eva", "回避"),
    ], boost: ["lv": 99, "lvMax": 99, "hp": 9999, "hpMax": 9999, "ap": 99, "apMax": 99,
               "atk": 999, "def": 999, "mag": 999, "res": 999, "hit": 200, "eva": 100, "fullHeal": true])

    private static let exEv2 = ModifierCharacters(prefix: "ex", fields: [level] + hp + [
        .init("atk", "攻击"), .init("mag", "魔力"), .init("def", "防御"), .init("spd", "速度"),
        experience, .init("skillP", "技能点"), .init("bp", "BP"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "mag": 999, "def": 999,
               "spd": 999, "skillP": 999, "bp": 5, "fullHeal": true])

    private static let exDb = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("vit", "当前精力"), .init("vitMax", "最大精力"),
        .init("atk", "攻击"), .init("hit", "命中"), .init("eva", "回避"), .init("love", "好感度"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "vit": 999, "vitMax": 999,
               "atk": 999, "hit": 200, "eva": 200, "love": 100, "fullHeal": true])

    private static let exDt = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("atk", "攻击"), .init("scout", "索敌"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "scout": 999, "fullHeal": true])

    private static let exGz = ModifierCharacters(prefix: "ex", fields: [
        level, .init("hp", "当前 HP"), .init("atk", "攻击"), .init("def", "防御"),
        .init("mag", "魔力"), .init("res", "魔防"), .init("eva", "回避"), .init("love", "好感度"),
    ], boost: ["lv": 99, "hp": 9999, "atk": 999, "def": 999, "mag": 999, "res": 999, "eva": 100, "love": 999, "boostBase": 1])

    private static let exBb = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("atk", "攻击"), .init("def", "防御"), .init("hit", "命中"), .init("eva", "回避"), .init("move", "移动力"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "def": 999, "hit": 200, "eva": 200, "move": 15, "fullHeal": true])

    private static let exYk = ModifierCharacters(prefix: "ex", fields: [level] + hp + [
        experience, .init("atk", "攻击"), .init("spd", "速度"), .init("hit", "命中"), .init("mag", "魔力"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "spd": 999, "hit": 999, "mag": 999, "fullHeal": true])

    private static let exWd = ModifierCharacters(prefix: "ex", fields: [level] + hp + [
        .init("atk", "攻击"), .init("def", "防御"), .init("mag", "魔力"), .init("res", "魔防"), .init("hit", "命中"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "def": 999, "mag": 999, "res": 999, "hit": 999, "fullHeal": true])

    private static let exSb = ModifierCharacters(prefix: "ex", fields: hp + [
        .init("atk", "攻击"), .init("def", "防御"), .init("mag", "魔力"), .init("spd", "速度"),
    ], boost: ["hp": 9999, "hpMax": 9999, "atk": 999, "def": 999, "mag": 999, "spd": 999, "fullHeal": true])

    private static let exDp = ModifierCharacters(prefix: "ex", fields: [level] + hp + [
        .init("atk", "攻击"), .init("love", "好感度"), experience,
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "love": 100, "fullHeal": true])

    private static let exHu = ModifierCharacters(prefix: "ex", fields: [
        .init("hp", "当前 HP"), .init("skill", "技巧"), .init("visual", "魅力"),
    ], boost: ["hp": 100, "skill": 999, "visual": 999])

    private static let exOy = ModifierCharacters(prefix: "ex", fields: [
        .init("hp", "防卫值"), .init("star", "星级"), .init("fert", "受孕槽"),
    ], boost: ["hp": 999, "star": 99, "fert": 0])

    private static let exOk = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("mp", "当前 MP"), .init("mpMax", "最大 MP"), .init("atk", "攻击"), .init("def", "防御"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "mp": 999, "mpMax": 999, "atk": 999, "def": 999, "fullHeal": true])

    private static let exIx = ModifierCharacters(prefix: "ex", fields: hp + [
        .init("atk", "攻击"), .init("def", "防御"), .init("spd", "速度"),
        .init("energy", "能量"), .init("love", "好感度"), .init("pollute", "污染度"),
    ], boost: ["hp": 999, "hpMax": 999, "atk": 999, "def": 999, "spd": 999, "energy": 100, "love": 999, "pollute": 0])

    private static let exP3 = ModifierCharacters(prefix: "ex", fields: [
        level, experience, .init("bp", "BP"), .init("hp", "当前 HP"), .init("sp", "当前 SP"),
    ], boost: ["lv": 99, "bp": 999, "hp": 9999, "sp": 999])

    private static let exT3g = ModifierCharacters(prefix: "ex", fields: [
        level, .init("love", "好感度"), .init("seed", "主角进度"), .init("rival", "情敌值"),
    ], boost: ["lv": 10, "love": 999, "rival": 0])

    private static let exHk = ModifierCharacters(prefix: "ex", fields: hp + [
        .init("energy", "淫力"), .init("love", "好感度"), .init("atk", "攻击"),
        .init("def", "防御"), .init("spd", "反应"), .init("border", "恋爱值"),
    ], boost: ["hp": 99, "hpMax": 99, "energy": 99, "love": 99, "atk": 99, "def": 99, "spd": 99, "border": 10])

    private static let exPc2 = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("mp", "当前 MP"), .init("mpMax", "最大 MP"), .init("cp", "当前 CP"), .init("cpMax", "最大 CP"),
        .init("atk", "攻击"), .init("spd", "速度"), .init("mag", "魔力"), .init("hit", "命中"),
        .init("love", "好感度"), .init("romance", "恋爱值"), .init("credits", "学分"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "mp": 999, "mpMax": 999, "cp": 999, "cpMax": 999,
               "atk": 999, "spd": 999, "mag": 999, "hit": 999])

    private static let exDg = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("atk", "攻击"), .init("def", "防御"), .init("mag", "魔力"), .init("mdef", "魔防"),
        .init("hit", "命中"), .init("eva", "回避"), .init("mov", "移动力"), .init("movMax", "最大移动"),
        .init("special", "必杀次数"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "def": 999, "mag": 999, "mdef": 999,
               "hit": 999, "eva": 999, "mov": 20, "movMax": 20, "special": 99])

    private static let exDnd = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("atk", "攻击"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999])

    private static let exSs = ModifierCharacters(prefix: "ex", fields: hp + [
        .init("mp", "当前 MP"), .init("mpMax", "最大 MP"), .init("ki", "当前气合"), .init("kiMax", "最大气合"),
        .init("atk", "攻击"), .init("mag", "魔力"), .init("def", "防御"), .init("mdef", "魔防"),
        .init("hit", "命中"), .init("eva", "回避"), .init("act", "行动速度"), .init("pts", "分配点"),
    ], boost: ["hp": 9999, "hpMax": 9999, "mp": 999, "mpMax": 999, "ki": 999, "kiMax": 999,
               "atk": 999, "mag": 999, "def": 999, "mdef": 999, "hit": 999, "eva": 999, "act": 999, "pts": 999])

    private static let exHn = ModifierCharacters(prefix: "ex", fields: [level, experience] + hp + [
        .init("sp", "当前 SP"), .init("spMax", "最大 SP"), .init("atk", "攻击"), .init("def", "防御"),
        .init("spd", "速度"), .init("skillSpace", "技能栏"),
    ], boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "sp": 999, "spMax": 999,
               "atk": 999, "def": 999, "spd": 999, "skillSpace": 99])

    private static func pastelChime2Panel(_ id: String, _ name: String, locks: [String]) -> ModifierGamePanel {
        ModifierGamePanel(id, name,
            locks: locks,
            cheats: exGoldCheats() + [
                cheat("学分 +100", ["addCredits": 100]),
                cheat("全员回满 HP/MP/CP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("已持有道具补满 99", ["cheat": "maxItems"], highRisk: true),
                cheat("全女主好感与恋爱值拉满", ["cheat": "maxAffection"], highRisk: true),
                boostAll(exPc2),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("credits", "学分")], characters: exPc2)
    }

    private static func evenicle2Panel(_ id: String, _ name: String) -> ModifierGamePanel {
        ModifierGamePanel(id, name,
            locks: ["禁止随机遇敌", "我方满 HP", "无限技能点", "无限 BP", "敌方 1 HP", "无限金钱"],
            cheats: exGoldCheats(max: 99_999_999) + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                boostAll(exEv2),
            ],
            resources: [ModifierField("gold", "所持金")], characters: exEv2)
    }

    private static func okusamaPanel(_ id: String, _ name: String) -> ModifierGamePanel {
        ModifierGamePanel(id, name,
            locks: ["无限金钱", "我方满 HP 与 MP"],
            cheats: exGoldCheats() + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                boostAll(exOk),
            ],
            resources: [ModifierField("gold", "金钱")], characters: exOk)
    }

    static let extraPanels: [ModifierGamePanel] = [
        ModifierGamePanel("rance06", "Rance 06",
            locks: ["无限金钱", "我方满 HP 与行动力", "敌方 1 HP", "无限消耗品", "最高幸运"],
            cheats: exGoldCheats() + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                boostAll(exR06),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("luck", "幸运")], characters: exR06),
        evenicle2Panel("evenicle2", "Evenicle 2"),
        evenicle2Panel("evenicle2rance", "Evenicle 2 Rance"),
        ModifierGamePanel("daibanchou", "大番长",
            locks: ["无限金钱", "部下满体力与精力", "部下满忠诚度", "锁定回合为 1"],
            cheats: exGoldCheats() + [
                cheat("部下满状态与忠诚", ["cheat": "fullHeal"], highRisk: true),
                boostAll(exDb),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("turn", "回合")], characters: exDb),
        ModifierGamePanel("daiteikoku", "大帝国",
            locks: ["无限资源", "无限技术", "我方提督满 HP", "我方无限行动", "我方星域满治安"],
            cheats: [
                cheat("资源 +10 万", ["addResource": 100_000]),
                cheat("技术 +10 万", ["addTechnology": 100_000]),
                cheat("资源与技术拉满", ["resource": 9_999_999, "technology": 9_999_999], highRisk: true),
                cheat("全员满血并重置行动", ["cheat": "fullHeal"]),
                cheat("解锁全部战舰", ["cheat": "unlockShips"], highRisk: true),
                boostAll(exDt),
            ],
            resources: [ModifierField("resource", "资源"), ModifierField("technology", "技术")], characters: exDt),
        ModifierGamePanel("galzoo", "萌兽岛",
            locks: ["无限金钱", "敌方 1 HP", "100% 掉落", "禁止随机遇敌", "无限消耗品"],
            cheats: exGoldCheats() + [
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                boostAll(exGz),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("exp", "经验")], characters: exGz),
        ModifierGamePanel("toushin3", "斗神都市 III",
            locks: ["无限金钱", "锁定满 HP", "敌方 1 HP", "禁止随机遇敌", "无限消耗品"],
            cheats: exGoldCheats() + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                cheat("全能力强化", ["cheat": "boostAll"], highRisk: true),
            ],
            resources: [
                ModifierField("gold", "金钱"), level, .init("hp", "当前 HP"), .init("hpMax", "最大 HP"),
                .init("atk", "攻击"), .init("def", "防御"), .init("hit", "命中"), .init("eva", "回避"), experience,
            ]),
        ModifierGamePanel("bladebriders", "武想少女",
            locks: ["无限金钱", "我方满 HP", "敌方 1 HP", "无限行动次数", "开启成长加成"],
            cheats: exGoldCheats() + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                boostAll(exBb),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("ap", "行动点")], characters: exBb),
        ModifierGamePanel("yorugakuru", "夜来了！",
            locks: ["无限金钱", "我方满 HP", "免疫异常状态", "开启休闲增益"],
            cheats: exGoldCheats(max: 999_999) + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                boostAll(exYk),
            ],
            resources: [ModifierField("gold", "金钱")], characters: exYk),
        ModifierGamePanel("waidonyo", "猫娘大冒险",
            locks: ["我方满 HP", "无限金钱", "敌方 1 HP"],
            cheats: [
                cheat("金钱设为 %lld", ["gold": 9_999_999], amount: 9_999_999, highRisk: true),
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                boostAll(exWd),
            ],
            resources: [ModifierField("gold", "金钱")], characters: exWd),
        ModifierGamePanel("sanbiki", "三匹的野望",
            locks: ["无限金钱", "我方满 HP", "最高幸运", "无限消耗品"],
            cheats: exGoldCheats() + [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                boostAll(exSb),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("luck", "幸运")], characters: exSb),
        ModifierGamePanel("dorapeko", "饥饿的龙",
            locks: ["我方满 HP", "锁定高爱情度", "我方无限行动"],
            cheats: [
                cheat("重置我方行动", ["cheat": "fullHeal"]),
                boostAll(exDp),
            ], characters: exDp),
        ModifierGamePanel("haruurare", "春风物语",
            locks: ["无限金钱", "我方满 HP", "最高信用度"],
            cheats: exGoldCheats() + [
                cheat("上缴额度清零", ["quota": 0], highRisk: true),
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("解锁全部商品", ["cheat": "unlockItems"], highRisk: true),
                boostAll(exHu),
            ],
            resources: [
                ModifierField("gold", "金钱"), ModifierField("credit", "信用点数"), ModifierField("quota", "上缴额度"),
            ], characters: exHu),
        ModifierGamePanel("oyakorankan", "母女乱馆",
            locks: ["满爱情防卫值", "满星级评价", "清空受孕槽", "敌方能力清零"],
            cheats: [
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("敌方攻防清零", ["cheat": "weakenEnemy"]),
            ], characters: exOy),
        ModifierGamePanel("tsumashibori", "榨精人妻",
            locks: ["无限金钱", "我方满 HP 与 SP", "女主满好感零嫉妒", "情敌精力清零", "无限消耗品"],
            cheats: exGoldCheats() + [
                cheat("回满体力精力与好感", ["cheat": "fullHeal"], highRisk: true),
                cheat("情敌精力清零", ["cheat": "weakenEnemy"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
            ],
            resources: [
                ModifierField("gold", "金钱"), .init("hp", "当前 HP"), .init("hpMax", "最大 HP"),
                .init("sp", "当前 SP"), .init("spMax", "最大 SP"), level, experience,
            ]),
        okusamaPanel("okusamajun", "人妻管理员 纯爱篇"),
        okusamaPanel("okusamantr", "人妻管理员 NTR篇"),
        ModifierGamePanel("escalayerreboot", "超昂天使 R",
            locks: ["满能量与 Libido", "满和平点与爱情", "常驻 Boost 强化", "全能力强化"],
            cheats: [
                cheat("和平点 +50000", ["addPeace": 50_000]),
                cheat("Libido 全满", ["cheat": "fullHeal"]),
                cheat("全能力强化", ["cheat": "boostAll"], highRisk: true),
            ],
            resources: [
                .init("peace", "和平度"), .init("love", "爱情度"), .init("libido", "Libido"),
                .init("energy", "能量"), .init("shield", "护盾"),
                .init("atk", "攻击"), .init("def", "防御"), .init("spd", "速度"),
            ]),
        ModifierGamePanel("ixseal", "超昂神骑",
            locks: ["我方满 HP", "清除污染度", "锁定高爱情度", "无限魔石板"],
            cheats: [
                cheat("魔石板拉满 (12)", ["gold": 12], highRisk: true),
                cheat("恢复满 HP", ["cheat": "fullHeal"]),
                cheat("能源与魔石板拉满", ["cheat": "maxItems"], highRisk: true),
                boostAll(exIx),
            ],
            resources: [ModifierField("gold", "魔石板"), ModifierField("energy", "能量")], characters: exIx),
        ModifierGamePanel("pascha3", "粉彩铃音 3",
            locks: ["无限金钱", "无限行动次数", "我方满 HP 与 SP", "锁定高爱情度", "无限消耗品"],
            cheats: exGoldCheats() + [
                cheat("全员回满 HP 与 SP", ["cheat": "fullHeal"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                boostAll(exP3),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("ap", "行动点")], characters: exP3),
        ModifierGamePanel("haharanman", "母烂漫",
            locks: ["无限行动次数", "满精神与恢复点", "免消耗与经验加成", "解除时段限制"],
            cheats: [
                cheat("补满行动次数", ["cheat": "fullHeal"]),
                cheat("全能力强化", ["cheat": "boostAll"], highRisk: true),
            ],
            resources: [
                .init("ap", "行动点"), level, experience,
                .init("mental", "精神力"), .init("refresh", "恢复点数"), .init("days", "剩余天数"),
            ]),
        ModifierGamePanel("tsumamigui3", "妻中蜜 3",
            locks: ["无限金钱", "无限精力", "清除情敌痕迹", "无限消耗品"],
            cheats: exGoldCheats(max: 999_999) + [
                cheat("回满精力并清除情敌", ["cheat": "fullHeal"]),
                cheat("补满消耗品", ["cheat": "maxItems"], highRisk: true),
                boostAll(exT3g),
            ],
            resources: [ModifierField("gold", "金钱"), ModifierField("energy", "精力")], characters: exT3g),
        ModifierGamePanel("maman", "再婚妈妈",
            locks: ["无限道具", "满野性与心情", "锁定高爱情度"],
            cheats: [
                cheat("补满消耗品", ["cheat": "fullHeal"], highRisk: true),
                cheat("全能力强化", ["cheat": "boostAll"], highRisk: true),
            ],
            resources: [
                .init("condom", "道具数"), .init("wild", "野性度"),
                .init("mcon", "恋母度"), .init("humor", "心情"),
            ]),
        ModifierGamePanel("haruka", "超昂闪忍遥",
            locks: ["我方满障壁与淫力", "敌方 1 HP", "行动骰子满 (8)", "和平度锁定 100", "鬼畜度锁定 0", "女主满好感度"],
            cheats: [
                cheat("全员回满障壁与淫力", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("和平度 100 且鬼畜度清零", ["peace": 100, "dark": 0], highRisk: true),
                cheat("清除败北与凌辱计数", ["cheat": "clearDefeats"], highRisk: true),
                boostAll(exHk),
            ],
            resources: [
                .init("sai", "行动骰子"), .init("peace", "和平度"),
                .init("dark", "鬼畜度"), .init("libido", "欲求度"), .init("days", "期限天数"),
            ], characters: exHk),
        pastelChime2Panel("pastelchime2", "帕斯蒂尔的铃音 Continue",
            locks: ["全员满 HP/MP/CP", "敌方 1 HP 秒杀", "迷宫时间冻结"]),
        pastelChime2Panel("paschacpp", "帕斯蒂尔的铃音 Continue++",
            locks: ["全员满 HP/MP/CP", "敌方 1 HP 秒杀"]),
        ModifierGamePanel("dalkgaiden", "DALK 外传",
            locks: ["全员满体力/移动/必杀", "敌方 1 HP 秒杀"],
            cheats: [
                cheat("全员回满体力与行动", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("重置当前回合为 1", ["cheat": "resetTurn"], highRisk: true),
                boostAll(exDg),
            ], characters: exDg),
        ModifierGamePanel("dungeonsdolls", "地下城与人偶",
            locks: ["全员满 HP 并解麻痹", "敌方 1 HP 秒杀", "禁止随机遇敌"],
            cheats: [
                cheat("全员回满 HP 与槽位", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("解锁全部人偶", ["cheat": "unlockDolls"], highRisk: true),
                boostAll(exDnd),
            ], characters: exDnd),
        ModifierGamePanel("shamanssanctuary", "巫女之圣域",
            locks: ["全员满体力/精神/气合", "敌方 1 HP 秒杀"],
            cheats: [
                cheat("共享经验 +50000", ["addExp": 50_000]),
                cheat("共享经验设为 999999", ["exp": 999_999], highRisk: true),
                cheat("全员回满体力/精神/气合", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                boostAll(exSs),
            ],
            resources: [ModifierField("exp", "共享经验")], characters: exSs),
        ModifierGamePanel("harukaninja", "超昂闪忍遥 疾风！？忍者大作战",
            locks: ["全员满 HP 与 SP", "敌方 1 HP 秒杀"],
            cheats: [
                cheat("技能券 +100", ["addTickets": 100]),
                cheat("技能券设为 9999", ["tickets": 9999], highRisk: true),
                cheat("全员回满 HP 与 SP", ["cheat": "fullHeal"]),
                cheat("敌方 HP 设为 1", ["cheat": "enemy1Hp"]),
                cheat("技能与被动补满", ["cheat": "maxItems"], highRisk: true),
                boostAll(exHn),
            ],
            resources: [ModifierField("tickets", "技能券")], characters: exHn),
    ]

    static let all: [ModifierGamePanel] = corePanels + extraPanels

    static let corePanels: [ModifierGamePanel] = [
        ModifierGamePanel("sengokurance", "战国兰斯", MODIFIER_LOCK_SENGOKURANCE,
            locks: ["无限金钱", "无限行动次数", "最大满足度", "我方满兵力与技数", "敌方 1 兵", "我方无限行动"],
            cheats: goldCheats("sr", max: 999999, add: [100_000, 1_000_000]) + [
                cheat("补满行动次数", ["srRefillAp": true]),
                cheat("行动次数设为 9", ["srApMax": 9, "srAp": 9], highRisk: true),
                cheat("满足度设为 999", ["srSatisfaction": 999], highRisk: true),
                cheat("兵数上限设为 9999", ["srTroopLimit": 9999], highRisk: true),
                srResetActions, srHealTroops, cheat("全军一键强化", ["srBoostAllParty": true], highRisk: true),
                cheat("解锁二周目与通关奖励", ["srUnlockNgPlus": true], highRisk: true, isGlobalSave: true),
                cheat("解锁全 CG 与 BGM", ["srUnlockGallery": true], highRisk: true, isGlobalSave: true),
            ], resourceTitle: "资源与行动", resources: [
                resource("srGold", "金钱", "gold"), resource("srAp", "行动次数", "ap"),
                resource("srApMax", "行动上限", "apMax"), resource("srSatisfaction", "满足度", "satisfaction"),
                resource("srTroopLimit", "兵数上限", "troopLimit"),
            ], characters: sr),
        ModifierGamePanel("rance01", "Rance 01", MODIFIER_LOCK_RANCE01,
            locks: ["锁定满 HP", "敌方 1 HP", "无限金钱", "100% 掉落", "免疫异常状态"],
            cheats: goldCheats("r01", max: 999999) + [
                cheat("恢复满 HP", ["r01HealFull": true]),
                cheat("最大芯片容量", ["r01MaxChipCap": true], highRisk: true),
                cheat("兰斯一键强化", ["r01MaxLevelCap": 999, "r01Level": 50, "r01MaxHp": 999, "r01Hp": 999, "r01Luck": 99], highRisk: true),
                cheat("解锁鉴赏", ["r01UnlockGallery": true], highRisk: true, isGlobalSave: true),
            ], resourceTitle: "数值与芯片", resources: [
                resource("r01Gold", "金钱", "gold"), resource("r01Level", "等级", "level"),
                resource("r01MaxLevelCap", "等级上限", "maxLevel"), resource("r01Exp", "经验", "exp"),
                resource("r01Hp", "当前 HP", "hp"), resource("r01MaxHp", "最大 HP", "maxHp"), resource("r01Luck", "幸运", "luck"),
            ], resourceAction: cheat("扩充芯片并回满 HP", ["r01MaxChipCap": true, "r01HealFull": true], highRisk: true)),
        ModifierGamePanel("rance02", "Rance 02", MODIFIER_LOCK_RANCE02,
            locks: ["我方满 HP 与 SP", "敌方一击必杀", "无限金钱", "无限消耗品", "禁止随机遇敌"],
            cheats: goldCheats("r02", max: 999999, add: [10_000]) + [
                cheat("补满消耗品", ["r02SupplyItems": true], highRisk: true), cheat("全员回满 HP 与 SP", ["r02HealAll": true]),
                cheat("遇敌率 25%", ["r02EncountRate": 25]), cheat("遇敌率 50%", ["r02EncountRate": 50]),
                cheat("遇敌率 100%", ["r02EncountRate": 100]), cheat("遇敌率 200%", ["r02EncountRate": 200]),
                cheat("清空遇敌计数", ["r02EncountClear": true]), cheat("下步立即遇敌", ["r02EncountTrigger": true]),
                boostAll(r02), cheat("解锁鉴赏", ["r02UnlockGallery": true], highRisk: true, isGlobalSave: true),
            ], resourceTitle: "金币与因果律", resources: [
                resource("r02Gold", "金钱", "gold"), resource("r02Karma", "因果律", "karma"),
            ], resourceAction: cheat("补满道具并回血", ["r02SupplyItems": true, "r02HealAll": true], highRisk: true), characters: r02),
        ModifierGamePanel("rance03", "Rance 03", MODIFIER_LOCK_RANCE03,
            locks: ["无限体力", "技能零冷却", "无限道具", "100% 掉落", "敌方一击必杀"],
            cheats: goldCheats("r03", max: 9999999) + [
                cheat("全员回血并清除冷却", ["r03HealAllParty": true]),
                cheat("全员满经验", ["r03MaxAllExp": true], highRisk: true),
                boostAll(r03),
            ], resourceTitle: "所持金", resources: [resource("r03Gold", "金钱", "gold")], characters: r03),
        ModifierGamePanel("rance08", "Rance 08", MODIFIER_LOCK_RANCE08,
            locks: ["我方满 HP", "敌方一击必杀", "无限技能次数", "魔剑满蓄力", "无限金钱", "禁止随机遇敌"],
            cheats: goldCheats("r08", max: 9999999) + [
                cheat("全员回血并刷新技能", ["r08HealAllParty": true]), cheat("魔剑满蓄力", ["r08MagnumMax": true]), boostAll(r08),
            ], resources: [
                resource("r08Gold", "金钱", "gold"), resource("r08Fame", "声望", "fame"), resource("r08FameMax", "声望上限", "fameMax"),
            ], characters: r08),
        ModifierGamePanel("rance09", "Rance 09", MODIFIER_LOCK_RANCE09,
            locks: ["我方无伤满 HP", "敌方一击必杀", "无限行动", "金币必掉", "无限资源"],
            cheats: goldCheats("r09", max: 999999, add: [10_000]) + [
                cheat("圣魔点 9999 · 圣魔石 999", ["r09SeimaPoint": 9999, "r09SeimaStone": 999], highRisk: true),
                cheat("全员回满 HP 与护盾", ["r09HealAllParty": true]),
                cheat("全员技能强化拉满", ["r09MaxAllSkillUp": true], highRisk: true), boostAll(r09),
            ], resources: [
                resource("r09Gold", "军资金", "gold"), resource("r09SeimaPoint", "圣魔点", "seimaPoint"),
                resource("r09SeimaStone", "圣魔石", "seimaStone"),
            ], characters: r09),
    ]

    private static let srResetActions = cheat("重置我方行动", ["srResetAllActions": true])
    private static let srHealTroops = cheat("我方回满兵力与技数", ["srHealAllTroops": true])
    static let srBattleActions = [
        cheat("敌方兵力设为 1", ["srBattle1HpEnemies": true]), srHealTroops, srResetActions,
    ]
    static let srItemBatchCheats = [
        cheat("全部消耗品 ×99", ["srGiveAllConsumables": true], highRisk: true),
        cheat("全部普通装备", ["srGiveAllEquips": true], highRisk: true),
    ]

    static func sengokuItems(in state: [String: Any]) -> [SengokuItem] {
        (state["srItems"] as? [[String: Any]] ?? []).compactMap { row in
            guard let itemId = ModifierBridge.integer(row["itemId"]), itemId >= 1 else { return nil }
            let name = (row["name"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { return nil }
            let desc = (row["desc"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            let type = ModifierBridge.integer(row["type"]) ?? 0
            let count = ModifierBridge.integer(row["count"]) ?? 0
            let found = (row["found"] as? Bool) ?? (ModifierBridge.integer(row["found"]).map { $0 != 0 } ?? (count > 0))
            let stackable = (row["stackable"] as? Bool) ?? (type == 1 || (itemId == 5 && type == 9))
            let owner = (row["owner"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            return SengokuItem(itemId: itemId, name: name, desc: desc, type: type, count: count,
                               found: found, stackable: stackable, owner: owner)
        }
    }

    static func srItemEditAction(itemId: Int, count: Int, stackable: Bool) -> [String: Any] {
        let clamped = max(0, min(stackable ? 99 : 1, count))
        return ["srItemEdit": ["itemId": itemId, "count": clamped]]
    }

    static let unifiedItemPickerGames: Set<String> = [
        "dohnadohna", "evenicle", "eveniclerance", "eveniclegaiden", "evenicle2", "evenicle2rance", "rance01", "rance03", "rance10",
    ]

    static func modItems(in state: [String: Any]) -> [UnifiedModItem] {
        (state["modItems"] as? [[String: Any]] ?? []).compactMap { row in
            guard let id = row["id"] as? String, !id.isEmpty else { return nil }
            let name = (row["name"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            guard !name.isEmpty else { return nil }
            let itemId = ModifierBridge.integer(row["itemId"]) ?? 0
            let desc = (row["desc"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            let category = (row["category"] as? String ?? "item")
            let type = ModifierBridge.integer(row["type"]) ?? 0
            let count = ModifierBridge.integer(row["count"]) ?? 0
            let stackable = (row["stackable"] as? Bool) ?? true
            let maxCount = max(1, ModifierBridge.integer(row["maxCount"]) ?? (stackable ? 99 : 1))
            let owner = (row["owner"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            return UnifiedModItem(id: id, itemId: itemId, name: name, desc: desc, category: category,
                                  type: type, count: count, maxCount: maxCount, stackable: stackable,
                                  owner: owner, atk: ModifierBridge.integer(row["atk"]),
                                  hp: ModifierBridge.integer(row["hp"]))
        }
    }

    static func modItemEditAction(id: String, count: Int, maxCount: Int) -> [String: Any] {
        ["modItemEdit": ["id": id, "count": max(0, min(maxCount, count))]]
    }
    static let dohnaBattleActions = [
        cheat("敌方 HP 设为 1", ["ddBattle1HpEnemies": true]),
        cheat("削弱敌方全体", ["ddBattleWeakenEnemies": true]),
        cheat("在籍战斗成员全员 HP·MP·怒气回满", ["ddBattleHealAllies": true]),
        cheat("我方全员战斗强化", ["ddBattleBoostAllies": true]),
    ]

    static let dohnaResources: [ModifierField] = [
        .init("ddMoney", "资金", stateKey: "money"),
        .init("ddTp", "当前调教点 TP", stateKey: "tp"),
        .init("ddTpMax", "调教点上限", stateKey: "tpMax"),
    ]

    static let dohnaPlayers = ModifierCharacters(
        prefix: "dd",
        fields: [
            .init("level", "等级"), .init("exp", "经验"),
            .init("hp", "当前 HP"), .init("mp", "当前 MP"),
            .init("vp", "当前怒气 VP"), .init("feel", "干劲"),
            .init("alterHp", "强化 HP"), .init("alterMp", "强化 MP"),
            .init("alterVp", "强化 VP"), .init("alterPow", "强化攻击 POW"),
            .init("alterTec", "强化技巧 TEC"), .init("alterSpd", "强化速度 SPD"),
        ],
        boost: ["level": 99, "alterHp": 999, "alterMp": 999, "alterVp": 999, "alterPow": 999, "alterTec": 999, "alterSpd": 999, "feel": 100],
        listKey: "ddPlayers",
        editKey: "ddPlayerEdit",
        indexKey: "target",
        customTitle: "战斗成员属性"
    )

    static let dohnaWorkers = ModifierCharacters(
        prefix: "dd",
        fields: [
            .init("looks", "容貌"), .init("technic", "技巧"),
            .init("mental", "精神"), .init("rank", "评级"),
            .init("rarity", "稀有度"), .init("pill", "避孕药"),
            .init("virgin", "处女 (0/1)"), .init("pregnance", "怀孕 (0/1)"),
            .init("insane", "崩溃 (0/1)"),
        ],
        boost: ["looks": 999, "technic": 999, "mental": 999, "rank": 9, "rarity": 5, "pill": 99, "pregnance": 0, "insane": 0],
        listKey: "ddWorkers",
        editKey: "ddWorkerEdit",
        indexKey: "index",
        scopeKey: "scope",
        customTitle: "人材属性",
        includeAllRow: false
    )

    static let evenicleResources: [ModifierField] = [
        .init("evMoney", "所持金", stateKey: "money"),
    ]

    static let evenicleCharacters = ModifierCharacters(
        prefix: "ev",
        fields: [
            .init("lv", "等级"), .init("exp", "经验"),
            .init("hp", "当前 HP"), .init("hpMax", "最大 HP"),
            .init("atk", "攻击"), .init("def", "防御"), .init("mag", "魔力"),
            .init("spd", "速度"), .init("skillP", "技能点"), .init("bp", "BP"),
        ],
        boost: ["lv": 99, "hp": 9999, "hpMax": 9999, "atk": 999, "def": 999, "mag": 999, "spd": 999, "skillP": 999, "bp": 5],
        listKey: "evCharacters",
        editKey: "evCharEdit",
        indexKey: "target",
        customTitle: "角色属性"
    )

    static let escalayer = ModifierGame(id: "escalayer", name: "超昂天使", lockGame: nil,
        locks: locks(["锁定满 HP", "锁定满 Libido", "敌方 1 HP", "锁定高爱情度"]),
        cheats: [], supportsCheatCodes: false)
    static let escalayerActions: [System35ModifierAction] = [
        .init("恢复满 HP", "esc_heal"), .init("Libido 全满", "esc_libido_max"), .init("敌方 HP 设为 1", "esc_enemy_onehit"),
        .init("全能力强化", "esc_stats_boost", highRisk: true), .init("攻击 +100", "esc_atk_add=100"), .init("防御 +100", "esc_def_add=100"),
        .init("反应 +50", "esc_rsp_add=50"), .init("补满 D2 能量", "esc_d2_max"), .init("和平度设为 100", "esc_peace_100", highRisk: true),
        .init("爱情与调教强化", "esc_love_max", highRisk: true), .init("解锁鉴赏", "esc_unlock_gallery", highRisk: true, isGlobalSave: true),
    ]

    static let system35Panels: [System35ModifierPanel] = [
        System35ModifierPanel(
            game: escalayer,
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("enemyHp", "敌方 HP"), ("atk", "攻击"),
                     ("def", "防御"), ("rsp", "反应"), ("d2", "D2 能量"), ("peace", "和平度"), ("love", "爱情度")],
            actions: escalayerActions
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "daiakuji", name: "大恶司", lockGame: nil,
                locks: locks(["无限金钱", "债务清零", "我方满 HP", "锁定满忠诚与人气"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("gold", "金钱"), ("debt", "债务"), ("subsidy", "补助金"), ("popular", "人气"), ("hp", "当前 HP")],
            actions: [
                .init("资金 +10000", "da_gold_add=10000"), .init("资金拉满", "da_gold_max", highRisk: true),
                .init("债务清零", "da_debt_zero", highRisk: true), .init("全员体力强化 999", "da_hp_boost", highRisk: true),
                .init("忠诚与人气拉满", "da_love_max", highRisk: true), .init("区域治安最佳", "da_security_max", highRisk: true),
                .init("解锁全部特殊道具", "da_items_unlock", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "rance5d", name: "Rance 5D", lockGame: nil,
                locks: locks(["我方满 HP", "无限行动次数", "道具满耐久", "金块与经验玉满额"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("ap", "行动次数"), ("gold", "金块"), ("expOrb", "经验玉")],
            actions: [
                .init("恢复满 HP", "r5d_heal"), .init("全能力强化", "r5d_stats_boost", highRisk: true),
                .init("补满金块与经验玉", "r5d_gold_exp", highRisk: true), .init("女主好感度全满", "r5d_love_max", highRisk: true),
                .init("补满道具耐久", "r5d_durability", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "tsumamigui", name: "妻中蜜", lockGame: nil,
                locks: locks(["无限体力", "技巧等级全满"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("stamina", "耐久力"), ("lv", "等级"), ("exp", "经验"), ("kanaeLv", "香苗等级"), ("chihoLv", "千穗等级")],
            actions: [
                .init("耐久力设为 999", "tm1_stamina_max", highRisk: true), .init("技巧等级全满", "tm1_tech_max", highRisk: true),
                .init("女主等级全满", "tm1_heroine_max", highRisk: true), .init("经验 +500", "tm1_exp_add=500"),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "kichikuou", name: "鬼畜王兰斯", lockGame: nil,
                locks: locks(["无限金钱", "我方无限行动"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("gold", "金钱"), ("month", "月份"), ("week", "周")],
            actions: [
                .init("资金 +1000", "kr_gold_add=1000"), .init("资金拉满", "kr_gold_max", highRisk: true),
                .init("重置我方行动", "kr_reset_actions"),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "kaerunyo", name: "青蛙王国", lockGame: nil,
                locks: locks(["无限金钱", "无限道具"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("gold", "金钱"), ("ropes", "捕获绳")],
            actions: [
                .init("资金 +10000", "kn_gold_add=10000"), .init("资金拉满", "kn_gold_max", highRisk: true),
                .init("补满消耗品", "kn_items_max", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "rance04", name: "兰斯 4", lockGame: nil,
                locks: locks(["全员满 HP 与气力", "敌方 1 HP 秒杀", "无限金钱"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("gold", "金钱"), ("hp", "当前 HP"), ("hpMax", "最大 HP"), ("sp", "气力"), ("lv", "等级")],
            actions: [
                .init("资金 +10000", "r04_gold_add=10000"), .init("资金拉满", "r04_gold_max", highRisk: true),
                .init("全员回满 HP 与气力", "r04_heal"), .init("敌方 HP 设为 1", "r04_enemy_onehit"),
                .init("重置我方行动", "r04_reset_actions"), .init("经验 +5000", "r04_exp_add=5000", highRisk: true),
                .init("全能力强化", "r04_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "tsumamigui2", name: "妻中蜜 2", lockGame: nil,
                locks: locks(["无限体力", "无限金钱", "零惩罚与零优树不满度"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("stamina", "体力"), ("staminaMax", "最大体力"), ("gold", "金钱"),
                     ("endurance", "耐久力"), ("tech", "技巧"), ("kindness", "温柔"), ("penalty", "惩罚")],
            actions: [
                .init("回满体力", "tm2_stamina_max"), .init("资金 +1000", "tm2_gold_add=1000"),
                .init("资金拉满", "tm2_gold_max", highRisk: true), .init("全能力强化", "tm2_stats_max", highRisk: true),
                .init("女主好感度全满", "tm2_love_max", highRisk: true), .init("清除惩罚与不满度", "tm2_clear_penalty"),
                .init("解锁回想与鉴赏", "tm2_unlock_recall", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "toushin1", name: "斗神都市", lockGame: nil,
                locks: locks(["锁定满 HP 与气力", "敌方 1 HP 秒杀", "无限金钱"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("vt", "气力"), ("vtMax", "最大气力"),
                     ("gold", "金钱"), ("lv", "等级"), ("enemyHp", "敌方 HP")],
            actions: [
                .init("资金 +10000", "t1_gold_add=10000"), .init("资金拉满", "t1_gold_max", highRisk: true),
                .init("恢复满 HP 与气力", "t1_heal"), .init("敌方 HP 设为 1", "t1_enemy_onehit"),
                .init("经验 +5000", "t1_exp_add=5000", highRisk: true), .init("补满消耗品", "t1_items_max", highRisk: true),
                .init("全能力强化", "t1_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "toushin2", name: "斗神都市 II", lockGame: nil,
                locks: locks(["锁定满 HP 与 SP", "敌方 1 HP 秒杀", "无限金钱"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("sp", "当前 SP"), ("spMax", "最大 SP"),
                     ("gold", "金钱"), ("lv", "等级"), ("enemyHp", "敌方 HP")],
            actions: [
                .init("资金 +10000", "t2_gold_add=10000"), .init("资金拉满", "t2_gold_max", highRisk: true),
                .init("恢复满 HP 与 SP", "t2_heal"), .init("敌方 HP 设为 1", "t2_enemy_onehit"),
                .init("经验 +5000", "t2_exp_add=5000", highRisk: true), .init("全能力强化", "t2_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "onlyyourecross", name: "Only You -Re Cross-", lockGame: nil,
                locks: locks(["全员满 HP", "敌方 1 HP 秒杀", "冻结大王倒计时", "满汉值"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("otoko", "汉值"), ("timer", "倒计时"), ("enemyHp", "敌方 HP")],
            actions: [
                .init("恢复满 HP", "oyr_heal"), .init("敌方 HP 设为 1", "oyr_enemy_onehit"),
                .init("重置倒计时", "oyr_timer_max"), .init("汉值拉满", "oyr_otoko_max"),
                .init("全能力强化", "oyr_stats_boost", highRisk: true), .init("解锁全部技能", "oyr_skills_unlock", highRisk: true),
                .init("解锁鉴赏", "oyr_unlock_gallery", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "pastelchime", name: "帕斯蒂尔的铃音", lockGame: nil,
                locks: locks(["全员满 HP/MP/CP", "敌方 1 HP 秒杀", "无限金钱"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("gold", "金钱"), ("credits", "学分"), ("hp", "当前 HP"),
                     ("hpMax", "最大 HP"), ("mp", "当前 MP"), ("cp", "当前 CP")],
            actions: [
                .init("资金 +10000", "pc1_gold_add=10000"), .init("资金拉满", "pc1_gold_max", highRisk: true),
                .init("学分 +100", "pc1_credits_add=100"), .init("全员回满 HP/MP/CP", "pc1_heal"),
                .init("敌方 HP 设为 1", "pc1_enemy_onehit"), .init("经验 +5000", "pc1_exp_add=5000", highRisk: true),
                .init("女主好感度全满", "pc1_love_max", highRisk: true), .init("全能力强化", "pc1_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "dalk", name: "DALK", lockGame: nil,
                locks: locks(["全员满 HP", "敌方 1 HP 秒杀", "无限金钱"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("gold", "金钱"), ("dip", "DIP"), ("hp", "当前 HP"), ("hpMax", "最大 HP"), ("lv", "等级")],
            actions: [
                .init("资金 +10000", "dk_gold_add=10000"), .init("资金拉满", "dk_gold_max", highRisk: true),
                .init("DIP +5000", "dk_dip_add=5000"), .init("恢复满 HP", "dk_heal"),
                .init("敌方 HP 设为 1", "dk_enemy_onehit"), .init("补满药水", "dk_potions_max", highRisk: true),
                .init("经验 +5000", "dk_exp_add=5000", highRisk: true), .init("全能力强化", "dk_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "oudouyuusha", name: "王道勇者", lockGame: nil,
                locks: locks(["锁定满 HP 与 MP", "敌方 1 HP 秒杀", "无限金钱"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("mp", "当前 MP"), ("mpMax", "最大 MP"),
                     ("gold", "金钱"), ("lv", "等级"), ("enemyHp", "敌方 HP")],
            actions: [
                .init("资金 +10000", "oy_gold_add=10000"), .init("资金拉满", "oy_gold_max", highRisk: true),
                .init("恢复满 HP 与 MP", "oy_heal"), .init("敌方 HP 设为 1", "oy_enemy_onehit"),
                .init("经验 +5000", "oy_exp_add=5000", highRisk: true), .init("解锁全部技能", "oy_skills_unlock", highRisk: true),
                .init("补满消耗品", "oy_items_max", highRisk: true), .init("全能力强化", "oy_stats_boost", highRisk: true),
            ]
        ),
    ]

    static let system3Panels: [System35ModifierPanel] = [
        System35ModifierPanel(
            game: ModifierGame(id: "rance41", name: "兰斯 4.1", lockGame: nil,
                locks: locks(["全员满体力/生命/气力", "敌方 1 HP 秒杀"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("life", "生命"), ("lifeMax", "最大生命"), ("spirit", "气力")],
            actions: [
                .init("全员回满体力/生命/气力", "r41_heal"),
                .init("敌方 HP 设为 1", "r41_enemy_onehit"),
                .init("道具补满", "r41_items_max", highRisk: true),
                .init("经验值拉满", "r41_exp_max", highRisk: true),
                .init("全员属性强化", "r41_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "rance42", name: "兰斯 4.2", lockGame: nil,
                locks: locks(["全员满体力/生命/气力", "敌方 1 HP 秒杀"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("hp", "当前 HP"), ("hpMax", "最大 HP"), ("life", "生命"), ("lifeMax", "最大生命"), ("medals", "勋章")],
            actions: [
                .init("全员回满体力/生命/气力", "r42_heal"),
                .init("敌方 HP 设为 1", "r42_enemy_onehit"),
                .init("道具补满", "r42_items_max", highRisk: true),
                .init("经验值拉满", "r42_exp_max", highRisk: true),
                .init("全员属性强化", "r42_stats_boost", highRisk: true),
            ]
        ),
        System35ModifierPanel(
            game: ModifierGame(id: "gakuenking", name: "学园 KING", lockGame: nil,
                locks: locks(["满兵力与必杀槽", "敌方 1 兵力秒杀", "无限资金"]),
                cheats: [], supportsCheatCodes: false),
            fields: [("money", "资金"), ("troops", "兵力"), ("troopsMax", "最大兵力"),
                     ("reserve", "预备兵"), ("loyalty", "忠诚度"), ("enemyTroops", "敌方兵力")],
            actions: [
                .init("资金 +10000", "gk_money_add=10000"),
                .init("资金拉满", "gk_money_max", highRisk: true),
                .init("补满兵力与必杀槽", "gk_troops_fill"),
                .init("预备兵 +5000", "gk_reserve_add=5000"),
                .init("敌方兵力设为 1", "gk_enemy_onehit"),
                .init("道具补满", "gk_items_max", highRisk: true),
                .init("全员属性强化", "gk_stats_boost", highRisk: true),
            ]
        ),
    ]
}
