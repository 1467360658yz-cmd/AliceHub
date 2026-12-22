// Adapted from ios/App/ModifierBridge.swift by macos/Scripts/port-pages.py
import Foundation

enum ModifierEngine: String, Equatable {
    case system4
    case system35
    case system3
}

struct ModifierLock: Identifiable {
    let bit: Int32
    let title: String
    var id: Int32 { bit }
}

struct ModifierCheat: Identifiable {
    let title: String
    let action: [String: Any]
    let done: String
    var amount: Int? = nil
    var highRisk = false
    var isGlobalSave = false
    var id: String { amount.map { title + String($0) } ?? title }
}

struct ModifierGame {
    let id: String
    let name: String
    let lockGame: modifier_lock_game?
    let locks: [ModifierLock]
    let cheats: [ModifierCheat]
    let supportsCheatCodes: Bool
}

struct ModifierField: Identifiable {
    let id: String
    let title: String
    let stateKey: String

    init(_ id: String, _ title: String, stateKey: String? = nil) {
        self.id = id
        self.title = title
        self.stateKey = stateKey ?? id
    }

    func initialValue(in state: [String: Any]) -> String {
        ModifierBridge.integer(state[stateKey]).map(String.init) ?? ""
    }

    static func changes(from input: [String: String], excluding initial: [String: String]) -> [String: Int32] {
        input.reduce(into: [:]) { changes, entry in
            guard entry.value != initial[entry.key],
                  let number = Int32(entry.value.trimmingCharacters(in: .whitespacesAndNewlines)) else { return }
            changes[entry.key] = number
        }
    }
}

struct AudioMixerState: Equatable, Sendable {
    static let muteMaster: UInt32 = 1 << 0
    static let muteBgm: UInt32 = 1 << 1
    static let muteSe: UInt32 = 1 << 2
    static let muteVoice: UInt32 = 1 << 3

    var supported: Bool = false
    var initialized: Bool = false
    var hasVoice: Bool = false
    var master: Int = 100
    var bgm: Int = 100
    var se: Int = 100
    var voice: Int = 100
    var muteMask: UInt32 = 0

    var isDefault: Bool {
        master == 100 && bgm == 100 && se == 100 && voice == 100 && (muteMask & 0x0F) == 0
    }

    func isMuted(_ flag: UInt32) -> Bool {
        (muteMask & flag) != 0
    }

    mutating func toggleMute(_ flag: UInt32) {
        muteMask = (muteMask ^ flag) & 0x0F
    }

    mutating func setMuted(_ flag: UInt32, _ muted: Bool) {
        if muted {
            muteMask = (muteMask | flag) & 0x0F
        } else {
            muteMask = (muteMask & ~flag) & 0x0F
        }
    }

    func clamped() -> AudioMixerState {
        AudioMixerState(
            supported: supported,
            initialized: initialized,
            hasVoice: hasVoice,
            master: min(150, max(0, master)),
            bgm: min(200, max(0, bgm)),
            se: min(200, max(0, se)),
            voice: min(200, max(0, voice)),
            muteMask: muteMask & 0x0F
        )
    }

    static func parse(_ json: String?) -> AudioMixerState {
        guard let json, !json.isEmpty else { return AudioMixerState() }
        let obj = ModifierBridge.parse(json)
        let supported = ModifierBridge.boolean(obj["supported"]) ?? false
        let initialized = ModifierBridge.boolean(obj["initialized"]) ?? false
        let hasVoice = ModifierBridge.boolean(obj["hasVoice"]) ?? false
        let master = ModifierBridge.integer(obj["master"]) ?? 100
        let bgm = ModifierBridge.integer(obj["bgm"]) ?? 100
        let se = ModifierBridge.integer(obj["se"]) ?? 100
        let voice = ModifierBridge.integer(obj["voice"]) ?? 100
        let muteMask = UInt32(max(0, ModifierBridge.integer(obj["muteMask"]) ?? 0)) & 0x0F
        return AudioMixerState(
            supported: supported,
            initialized: initialized,
            hasVoice: hasVoice,
            master: master,
            bgm: bgm,
            se: se,
            voice: voice,
            muteMask: muteMask
        ).clamped()
    }
}

struct QuickSaveSlot: Identifiable, Equatable, Sendable {
    let slot: Int
    let exists: Bool
    let compatible: Bool
    let timestampMs: Int64
    let sizeBytes: Int64
    let thumbnailPath: String?
    var id: Int { slot }
}

struct QuickSaveList: Equatable, Sendable {
    let supported: Bool
    let maxSlots: Int
    let slots: [QuickSaveSlot]

    static let unsupported = QuickSaveList(supported: false, maxSlots: 0, slots: [])

    static func parse(_ json: String?) -> QuickSaveList {
        guard let json, !json.isEmpty else { return .unsupported }
        let obj = ModifierBridge.parse(json)
        let supported = ModifierBridge.boolean(obj["supported"]) ?? false
        let maxSlots = ModifierBridge.integer(obj["maxSlots"]) ?? 0
        var slots: [QuickSaveSlot] = []
        if let rawSlots = obj["slots"] as? [[String: Any]] {
            for (index, item) in rawSlots.enumerated() {
                let slotNum = ModifierBridge.integer(item["slot"]) ?? (index + 1)
                let exists = ModifierBridge.boolean(item["exists"]) ?? false
                let compatible = ModifierBridge.boolean(item["compatible"]) ?? false
                let timestampMs = ModifierBridge.int64(item["timestampMs"]) ?? 0
                let sizeBytes = ModifierBridge.int64(item["sizeBytes"]) ?? 0
                let rawThumb = (item["thumbnailPath"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
                let thumb = (rawThumb?.isEmpty == false) ? rawThumb : nil
                slots.append(QuickSaveSlot(
                    slot: slotNum,
                    exists: exists,
                    compatible: compatible,
                    timestampMs: timestampMs,
                    sizeBytes: sizeBytes,
                    thumbnailPath: thumb
                ))
            }
        }
        return QuickSaveList(supported: supported, maxSlots: maxSlots, slots: slots)
    }
}

struct QuickSaveResult: Equatable, Sendable {
    let ok: Bool
    let slot: Int
    let timestampMs: Int64
    let thumbnailPath: String?
    let error: String?

    static func parse(_ json: String?, fallbackSlot: Int) -> QuickSaveResult {
        guard let json, !json.isEmpty else {
            return QuickSaveResult(ok: false, slot: fallbackSlot, timestampMs: 0, thumbnailPath: nil, error: "failed")
        }
        let obj = ModifierBridge.parse(json)
        let ok = ModifierBridge.boolean(obj["ok"]) ?? false
        let slot = ModifierBridge.integer(obj["slot"]) ?? fallbackSlot
        let timestampMs = ModifierBridge.int64(obj["timestampMs"]) ?? 0
        let rawThumb = (obj["thumbnailPath"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
        let thumb = (rawThumb?.isEmpty == false) ? rawThumb : nil
        let rawErr = (obj["error"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
        let err = (rawErr?.isEmpty == false) ? rawErr : nil
        return QuickSaveResult(ok: ok, slot: slot, timestampMs: timestampMs, thumbnailPath: thumb, error: err)
    }
}

struct CleanScreenshotResult: Equatable, Sendable {
    let ok: Bool
    let path: String?
    let error: String?

    var fileName: String? {
        guard let path, !path.isEmpty else { return nil }
        return URL(fileURLWithPath: path).lastPathComponent
    }

    static func parse(_ json: String?, fallbackPath: String? = nil) -> CleanScreenshotResult {
        guard let json, !json.isEmpty else {
            return CleanScreenshotResult(ok: false, path: nil, error: "failed")
        }
        let obj = ModifierBridge.parse(json)
        let ok = ModifierBridge.boolean(obj["ok"]) ?? false
        let rawPath = (obj["path"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
        let resolvedPath = (rawPath?.isEmpty == false) ? rawPath : (ok ? fallbackPath : nil)
        let rawErr = (obj["error"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines)
        let err = (rawErr?.isEmpty == false) ? rawErr : (ok ? nil : "failed")
        return CleanScreenshotResult(ok: ok, path: resolvedPath, error: err)
    }
}

extension Notification.Name {
    static let aliceHubScreenshotOverlayChanged = Notification.Name("AliceHubScreenshotOverlayChanged")
    static let aliceHubSessionEnded = Notification.Name("AliceHubSessionEnded")
}

enum ModifierBridge {
    static let rance10StreamerModeBit: Int32 = 1 << 11
    static let rance10TreasureBit: Int32 = 1 << 10
    static let rance10TreasureAction = ["perFindTreasure": 999, "treasureNotGetCount": 99, "rareLuck": 999]
    static let disableStreamerCodes: Set<String> = ["关闭主播模式", "灌注Eins陈谢谢喵", "关注Eins陈谢谢喵"]
    static let enableStreamerCode = "开启主播模式"

    static let cheatCodePresets: [(code: String, title: String)] = [
        ("灌注Eins陈谢谢喵", "关闭主播模式"),
        ("界徐盛", "解禁全部作弊码限制"),
        ("whosyourdaddy", "击杀当前敌人"),
        ("血量全满", "战斗中我方血量全满"),
        ("重开", "重新开始当前战斗"),
        ("打败哈尼王", "开启兰斯世界模式"),
        ("111", "遗物图鉴全展示"),
        ("panzer", "获得游戏管理者卡牌"),
        ("餐券10", "增加10张餐券（受 MOD 上限限制）"),
        ("部队点数up10", "增加10点部队点数"),
        ("exp道具", "获得1个EXP道具"),
        ("难度up4", "难度+4"),
        ("4000flag200", "等级上限额外+200"),
        ("1505flag1", "开启装备解封模式"),
        ("1522flag1", "重置任务技能状态"),
        ("2222flag0", "清空敌方盾与复生"),
        ("2233flag0", "清空敌方自动恢复次数"),
        ("Lv42 兰斯卡牌追加", "追加指定卡牌模板"),
        ("技能识别", "识别正中间角色技能编号"),
        ("装备识别", "识别当前武器与防具代码"),
        ("梗概关闭", "关闭梗概模式"),
    ]

    static let games: [ModifierGame] = [
        ModifierGame(id: "rance10", name: "Rance X", lockGame: MODIFIER_LOCK_RANCE10, locks: [
            ModifierLock(bit: 1 << 0, title: "锁定我方满生命"),
            ModifierLock(bit: 1 << 1, title: "锁定无限AP"),
            ModifierLock(bit: 1 << 2, title: "锁定999连击加成"),
            ModifierLock(bit: 1 << 3, title: "锁定战斗回合为1"),
            ModifierLock(bit: 1 << 4, title: "敌方1血秒杀"),
            ModifierLock(bit: 1 << 5, title: "敌方0攻击0防御"),
            ModifierLock(bit: 1 << 6, title: "全员蓄力必暴连击"),
            ModifierLock(bit: 1 << 7, title: "技能无限使用次数"),
            ModifierLock(bit: 1 << 8, title: "无限悔棋打火机"),
            ModifierLock(bit: 1 << 9, title: "资源不低于999"),
            ModifierLock(bit: 1 << 10, title: "宝箱100%掉落"),
        ], cheats: [], supportsCheatCodes: true),
        ModifierGame(id: "dohnadohna", name: "ドーナドーナ", lockGame: MODIFIER_LOCK_DOHNADOHNA, locks: [
            ModifierLock(bit: 1 << 0, title: "战斗锁定我方全员满HP"),
            ModifierLock(bit: 1 << 1, title: "战斗锁定我方全员满MP"),
            ModifierLock(bit: 1 << 2, title: "战斗锁定我方全员满怒气VP"),
            ModifierLock(bit: 1 << 3, title: "战斗敌方全员1血秒杀"),
            ModifierLock(bit: 1 << 4, title: "无限资金 · 保底99999999"),
            ModifierLock(bit: 1 << 5, title: "无限调教点 · TP不减"),
            ModifierLock(bit: 1 << 6, title: "人材满精神满避孕药且不崩溃不怀孕"),
            ModifierLock(bit: 1 << 7, title: "春销营业配对倒计时锁定不减"),
        ], cheats: [
            ModifierCheat(title: "资金增加 100 万", action: ["ddCheatAddMoney": 1_000_000], done: "已增加 100 万资金"),
            ModifierCheat(title: "资金增加 1000 万", action: ["ddCheatAddMoney": 10_000_000], done: "已增加 1000 万资金"),
            ModifierCheat(title: "资金拉满 9.99 亿并回满调教点", action: ["ddCheatMaxMoney": true], done: "资金已拉满并回满调教点", highRisk: true),
            ModifierCheat(title: "扩建店面单间上限至 10 间并扩充调教点上限", action: ["ddCheatExpandMansion": true], done: "单间上限已扩至 10 间且调教点上限扩至 10", highRisk: true),
            ModifierCheat(title: "当前已持有消耗品与徽章数量补满 99", action: ["ddCheatHeldItems99": true], done: "已持有消耗品与徽章已补满 99 个", highRisk: true),
            ModifierCheat(title: "解锁全消耗品与全 31 种正式徽章各 99 个", action: ["ddCheatAllItemsBadges99": true], done: "已解锁全部消耗品与 31 种正式徽章各 99 个", highRisk: true),
            ModifierCheat(title: "在籍战斗成员全员 HP·MP·怒气回满", action: ["ddCheatPartyFullHeal": true], done: "战斗成员全员状态已回满"),
            ModifierCheat(title: "已入队战斗成员一键满级 Lv99", action: ["ddCheatPartyLv99": true], done: "已入队成员已升至 Lv99", highRisk: true),
            ModifierCheat(title: "已入队成员全能力永久强化并满好感度", action: ["ddCheatPartySuperBoost": true], done: "已入队成员全能力与好感度已强化", highRisk: true),
            ModifierCheat(title: "全员装备专属六阶毕业武器", action: ["ddCheatPartyRank6Weapons": true], done: "已为全员装备六阶毕业武器", highRisk: true),
            ModifierCheat(title: "全体春销人材精神避孕药回满并治愈崩溃怀孕", action: ["ddCheatWorkersHeal": true], done: "全体人材精神避孕药已回满并治愈异常状态"),
            ModifierCheat(title: "全体春销人材一键 SS 评级·UR 稀有度·四维拉满", action: ["ddCheatWorkersMaxStats": true], done: "全体人材已设为 SS 评级·UR 稀有度·四维拉满", highRisk: true),
        ], supportsCheatCodes: false),
        ModifierGame(id: "evenicle", name: "イブニクル", lockGame: MODIFIER_LOCK_EVENICLE, locks: evenicleLocks,
                     cheats: evenicleCheats, supportsCheatCodes: false),
        ModifierGame(id: "eveniclerance", name: "イブニクル ランス", lockGame: MODIFIER_LOCK_EVENICLE, locks: evenicleLocks,
                     cheats: evenicleCheats, supportsCheatCodes: false),
        ModifierGame(id: "eveniclegaiden", name: "イブニクル 外伝", lockGame: MODIFIER_LOCK_EVENICLE, locks: evenicleLocks,
                     cheats: evenicleCheats, supportsCheatCodes: false),
    ] + ModifierGamePanel.all.map(\.game)

    private static let evenicleLocks: [ModifierLock] = [
        ModifierLock(bit: 1 << 0, title: "禁止随机遇敌 · 安全步数锁定满值"),
        ModifierLock(bit: 1 << 1, title: "我方全员满 HP 锁定"),
        ModifierLock(bit: 1 << 2, title: "无限技能点 · SkillP 至少 99"),
        ModifierLock(bit: 1 << 3, title: "无限 BP · 战斗 BP 满 5 格"),
        ModifierLock(bit: 1 << 4, title: "战斗敌方全员 1 血秒杀"),
        ModifierLock(bit: 1 << 5, title: "无限所持金 · 保底 9999999"),
    ]

    private static let evenicleCheats: [ModifierCheat] = [
        ModifierCheat(title: "所持金增加 10 万", action: ["evCheatAddMoney": 100_000], done: "所持金已增加 10 万"),
        ModifierCheat(title: "所持金增加 100 万", action: ["evCheatAddMoney": 1_000_000], done: "所持金已增加 100 万"),
        ModifierCheat(title: "所持金拉满 99999999", action: ["evCheatMaxMoney": true], done: "所持金已拉满 99999999", highRisk: true),
        ModifierCheat(title: "出战角色全员满 HP 与满 5 BP", action: ["evCheatPartyFullHeal": true], done: "出战角色已回满 HP 与 BP"),
        ModifierCheat(title: "出战角色技能点全部补满 999", action: ["evCheatPartySkillP999": true], done: "出战角色技能点已设为 999", highRisk: true),
        ModifierCheat(title: "出战角色一键暴走强化 9999 HP 与 999 四维", action: ["evCheatPartyBoost": true], done: "出战角色一键强化完成", highRisk: true),
        ModifierCheat(title: "立即触发下次移动遇敌", action: ["evCheatTriggerEncounter": true], done: "下次大地图移动将立即遇敌"),
        ModifierCheat(title: "清空当前遇敌危险度至安全状态", action: ["evCheatClearEncounter": true], done: "遇敌危险度已重置为安全状态"),
    ]

    static var configURL: URL { MacPaths.root.appendingPathComponent("modifier_config.json") }

    static let minSpeedPct = 50
    static let maxSpeedPct = 500
    static let defaultSpeedPct = 100

    static func clampedSpeed(_ speed: Int) -> Int {
        min(max(speed, minSpeedPct), maxSpeedPct)
    }

    static func savedSpeed(for gameID: String, defaults: UserDefaults = .standard) -> Int {
        guard !gameID.isEmpty,
              let value = defaults.object(forKey: "modifier.speed." + gameID) as? Int else {
            return defaultSpeedPct
        }
        return clampedSpeed(value)
    }

    static func saveSpeed(_ speed: Int, for gameID: String, defaults: UserDefaults = .standard) {
        guard !gameID.isEmpty else { return }
        defaults.set(clampedSpeed(speed), forKey: "modifier.speed." + gameID)
    }

    private(set) static var displayScaleGame: String?
    private(set) static var displayScaleEngine: ModifierEngine?
    private(set) static var activeGameID: String?
    private(set) static var activeEngine: ModifierEngine?
    private(set) static var activeFontID: String = "default"

    static func beginSession(gameID: String, engine: String, fontID: String = "default") {
        activeGameID = gameID
        activeEngine = ModifierEngine(rawValue: engine)
        activeFontID = fontID.isEmpty ? "default" : fontID
    }

    static func setActiveFontID(_ fontID: String) {
        activeFontID = fontID.isEmpty ? "default" : fontID
    }

    static func endSession() {
        activeGameID = nil
        activeEngine = nil
        displayScaleGame = nil
        displayScaleEngine = nil
        activeFontID = "default"
        NotificationCenter.default.post(name: .aliceHubSessionEnded, object: nil)
    }

    static func prepareForLaunch(gameID: String, fontID: String = "default") { displayScaleGame = gameID; displayScaleEngine = .system4; activeGameID = gameID; activeEngine = .system4; activeFontID = fontID.isEmpty ? "default" : fontID }

    static func setDisplayScaleGame(_ gameID: String, engine: ModifierEngine = .system4, fontID: String? = nil) {
        displayScaleGame = gameID
        displayScaleEngine = engine
        if let fontID, !fontID.isEmpty {
            activeFontID = fontID
        }
    }

    static func clearDisplayScaleGame() {
        displayScaleGame = nil
        displayScaleEngine = nil
    }

    static func applyDisplayScale(for gameID: String, preview: (GameDisplayScale, Int)? = nil) {
        guard displayScaleGame == gameID else { return }
        let targetEngine = displayScaleEngine ?? activeEngine ?? .system4
        guard targetEngine == .system4 || targetEngine == .system35 else { return }
        func percent(_ scale: GameDisplayScale) -> Int { preview?.0 == scale ? scale.clamped(preview!.1) : scale.percent(for: gameID) }
        MacModifierClient.sendCoalesced(key: "scale", op: "scale", ["font": percent(.font), "scrollbar": percent(.scrollbar)])
    }

    static func applyFontAdjustments(for gameID: String, fontID: String? = nil, config: FontAdjustmentConfig? = nil) {
        guard displayScaleGame == gameID else { return }
        let targetEngine = displayScaleEngine ?? activeEngine ?? .system4
        guard targetEngine == .system4 || targetEngine == .system35 else { return }
        let fid = (fontID?.isEmpty == false) ? fontID! : activeFontID
        let resolved = (config ?? FontAdjustmentStore.load(for: gameID, fontID: fid)).normalized()
        MacModifierClient.sendCoalesced(key: "fontAdjustments", op: "fontAdjustments", [
            "font": resolved.fontSizePercent,
            "letterSpacing": resolved.letterSpacingPercent,
            "lineSpacing": resolved.lineSpacingPercent,
            "overflowGuard": resolved.overflowGuard,
        ])
    }

    static func configureAiTranslation(for engine: ModifierEngine, active: Bool) { AiTranslateSessionBridge.shared.setActiveEngine(active ? engine.rawValue : nil) }

    static func applyUpscalerEnvironment(_ config: GameUpscaling.Config) {
        for key in GameUpscaling.Mode.allEnvironmentKeys {
            unsetenv(key)
        }
        for (key, value) in config.environmentVariables {
            setenv(key, value, 1)
        }
    }

    static func reloadSystem35Upscaler() { MacModifierClient.sendAsync("reloadUpscaler") }

    static func reloadSystem35Upscaler(for gameID: String, defaults: UserDefaults = .standard) { reloadUpscaler(for: gameID, engine: .system35, defaults: defaults) }

    static func reloadUpscaler(for gameID: String, engine: ModifierEngine, defaults: UserDefaults = .standard) {
        let config = GameUpscaling.load(for: gameID, defaults: defaults)
        switch engine {
        case .system4, .system35:
            if let handler = MacModifierClient.reloadUpscalerHandler {
                handler(gameID, config.modifierPayload)
            } else {
                MacModifierClient.setUpscaler(config.modifierPayload)
            }
        case .system3:
            break
        }
    }

    static func gameSpeed(system35: Bool) -> Int {
        guard let controls = try? MacModifierClient.current?.request("getControls"),
              let speed = controls["speed"] as? Int, speed > 0 else { return defaultSpeedPct }
        return clampedSpeed(speed)
    }

    static func setGameSpeed(_ speed: Int, system35: Bool) { MacModifierClient.sendCoalesced(key: "speed", op: "speed", ["speed": clampedSpeed(speed)]) }

    static func ctrlSkip(system35: Bool) -> Bool { (try? MacModifierClient.current?.request("getControls")["skip"] as? Bool) ?? false }

    static func setCtrlSkip(_ enabled: Bool, system35: Bool) { MacModifierClient.sendAsync("skip", ["enabled": enabled]) }

    static func currentGame() -> ModifierGame? { games.first { $0.id == MacModifierClient.current?.gameID } }

    static func system35LiveState() -> String? { MacModifierClient.current?.engine == "system35" ? MacModifierClient.current?.initialStateJSON : nil }

    static func system3CurrentGameID() -> String { MacModifierClient.current?.engine == "system3" ? (MacModifierClient.current?.gameID ?? "") : "" }

    static func system3LiveState() -> String? { MacModifierClient.current?.engine == "system3" ? MacModifierClient.current?.initialStateJSON : nil }

    static func system3LockMask(gameID: String) -> Int32 { MacModifierClient.number("getGameLocks", ["gameID": gameID]) }

    static func setSystem3LockMask(gameID: String, _ mask: Int32) { MacModifierClient.sendAsync("setGameLocks", ["gameID": gameID, "mask": mask]) }

    static func applySystem3Action(_ action: String) { MacModifierClient.sendAsync("action3", ["action": action]) }

    static func liveState() -> [String: Any] {
        liveStateJSON().map(parse) ?? [:]
    }

    private static let liveStateQueue = DispatchQueue(label: "AliceHub.Modifier.LiveState", qos: .userInitiated)
    private static let screenshotQueue = DispatchQueue(label: "AliceHub.Modifier.Screenshot", qos: .userInitiated)

    private static func liveStateJSON() -> String? { MacModifierClient.state() }

    @MainActor
    static func observeLiveState(every interval: UInt64 = 500_000_000, system35: Bool = false,
                                 onChange: ([String: Any]) -> Void) async {
        await observeLiveState(every: interval, engine: system35 ? .system35 : .system4, onChange: onChange)
    }

    @MainActor
    static func observeLiveState(every interval: UInt64 = 500_000_000, engine: ModifierEngine,
                                 onChange: ([String: Any]) -> Void) async {
        let client = MacModifierClient.current
        var previous: String?
        while !Task.isCancelled {
            let json = await withCheckedContinuation { continuation in
                liveStateQueue.async {
                    continuation.resume(returning: client?.state())
                }
            }
            guard !Task.isCancelled else { return }
            if let json, json != previous {
                previous = json
                onChange(parse(json))
            }
            try? await Task.sleep(nanoseconds: interval)
        }
    }

    static func lockMask(_ game: modifier_lock_game) -> Int32 { MacModifierClient.number("getLocks", ["game": game.rawValue]) }

    static func setLockMask(_ game: modifier_lock_game, _ mask: Int32) { MacModifierClient.sendAsync("setLocks", ["game": game.rawValue, "mask": mask]) }

    static func lockMask(gameID: String) -> Int32 { MacModifierClient.number("getGameLocks", ["gameID": gameID]) }

    static func setLockMask(gameID: String, _ mask: Int32) { MacModifierClient.sendAsync("setGameLocks", ["gameID": gameID, "mask": mask]) }

    static func send(_ action: [String: Any]) { MacModifierClient.sendAsync("action", ["action": action]) }

    static func restartGame(system35: Bool) {
        restartGame(engine: system35 ? .system35 : .system4)
    }

    static func restartGame(engine: ModifierEngine) { MacModifierClient.sendAsync("restart") }

    // Close the running game through the platform's normal quit path.
    static func closeGame(engine: ModifierEngine) { MacModifierClient.closeGame() }

    static func audioMixerState(isSystem35: Bool) -> AudioMixerState { AudioMixerState.parse(MacModifierClient.readJSON("getAudioMixer")) }

    static func audioMixerStateAsync(isSystem35: Bool) async -> AudioMixerState { AudioMixerState.parse(await MacModifierClient.readJSONAsync("getAudioMixer")) }

    static func setAudioMixer(isSystem35: Bool, master: Int, bgm: Int, se: Int, voice: Int, muteMask: UInt32) {
        MacModifierClient.setAudioMixer(
            master: min(150, max(0, master)),
            bgm: min(200, max(0, bgm)),
            se: min(200, max(0, se)),
            voice: min(200, max(0, voice)),
            muteMask: muteMask & 0x0F
        )
    }

    static let audioMixerEnvKey = HubAudioMixerStore.envKey

    static func savedAudioMixer(for gameID: String, defaults: UserDefaults = .standard) -> AudioMixerState {
        let values = HubAudioMixerStore.load(for: gameID, defaults: defaults)
        return AudioMixerState(
            supported: false,
            initialized: false,
            hasVoice: false,
            master: values.master,
            bgm: values.bgm,
            se: values.se,
            voice: values.voice,
            muteMask: values.muteMask
        ).clamped()
    }

    static func saveAudioMixer(_ state: AudioMixerState, for gameID: String, defaults: UserDefaults = .standard) {
        let clamped = state.clamped()
        HubAudioMixerStore.save(
            HubAudioMixerStore.Values(
                master: clamped.master,
                bgm: clamped.bgm,
                se: clamped.se,
                voice: clamped.voice,
                muteMask: clamped.muteMask
            ),
            for: gameID,
            defaults: defaults
        )
    }

    static func audioMixerEnvValue(for gameID: String, defaults: UserDefaults = .standard) -> String? {
        HubAudioMixerStore.envValue(for: gameID, defaults: defaults)
    }

    static func quickSaveList() -> QuickSaveList { QuickSaveList.parse(MacModifierClient.readJSON("quicksaveList")) }

    static func quickSaveListAsync() async -> QuickSaveList { QuickSaveList.parse(await MacModifierClient.readJSONAsync("quicksaveList")) }

    static func quickSave(slot: Int) async -> QuickSaveResult { QuickSaveResult.parse(await MacModifierClient.quickSaveOp("quicksaveSave", slot: slot, timeout: 12.0), fallbackSlot: slot) }

    static func quickLoad(slot: Int) async -> QuickSaveResult { QuickSaveResult.parse(await MacModifierClient.quickSaveOp("quicksaveLoad", slot: slot, timeout: 12.0), fallbackSlot: slot) }

    static func deleteQuickSave(slot: Int) -> QuickSaveResult { QuickSaveResult.parse(MacModifierClient.readJSON("quicksaveDelete", ["slot": slot]), fallbackSlot: slot) }

    static func deleteQuickSaveAsync(slot: Int) async -> QuickSaveResult { QuickSaveResult.parse(await MacModifierClient.quickSaveOp("quicksaveDelete", slot: slot, timeout: 3.0), fallbackSlot: slot) }

    static let screenshotOverlayEnabledKey = "alicehub.screenshotOverlayEnabled"
    static let screenshotOverlayXKey = "alicehub.screenshotOverlayX"
    static let screenshotOverlayYKey = "alicehub.screenshotOverlayY"
    static var onCleanScreenshotSaved: ((String) -> Void)?

    static func isScreenshotOverlayEnabled(defaults: UserDefaults = .standard) -> Bool {
        defaults.bool(forKey: screenshotOverlayEnabledKey)
    }

    static func setScreenshotOverlayEnabled(_ enabled: Bool, defaults: UserDefaults = .standard) {
        defaults.set(enabled, forKey: screenshotOverlayEnabledKey)
        NotificationCenter.default.post(name: .aliceHubScreenshotOverlayChanged, object: nil)
    }

    static func screenshotOverlayPosition(defaults: UserDefaults = .standard) -> (x: Double, y: Double)? {
        guard let rawX = defaults.object(forKey: screenshotOverlayXKey) as? NSNumber,
              let rawY = defaults.object(forKey: screenshotOverlayYKey) as? NSNumber else {
            return nil
        }
        let x = rawX.doubleValue
        let y = rawY.doubleValue
        guard x.isFinite, y.isFinite else { return nil }
        return (min(max(x, 0.0), 1.0), min(max(y, 0.0), 1.0))
    }

    static func saveScreenshotOverlayPosition(x: Double, y: Double, defaults: UserDefaults = .standard) {
        guard x.isFinite, y.isFinite else { return }
        defaults.set(min(max(x, 0.0), 1.0), forKey: screenshotOverlayXKey)
        defaults.set(min(max(y, 0.0), 1.0), forKey: screenshotOverlayYKey)
    }

    static func screenshotFileExtension(for engine: ModifierEngine) -> String {
        _ = engine
        return "png"
    }

    static func sanitizeScreenshotTitle(_ rawTitle: String) -> String {
        let trimmed = rawTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        let forbidden = CharacterSet.whitespacesAndNewlines
            .union(.controlCharacters)
            .union(CharacterSet(charactersIn: "/\\:*?\"<>|"))
        var out = ""
        var lastWasUnderscore = false
        for scalar in trimmed.unicodeScalars {
            if forbidden.contains(scalar) {
                if !out.isEmpty && !lastWasUnderscore {
                    out.append("_")
                    lastWasUnderscore = true
                }
            } else {
                out.unicodeScalars.append(scalar)
                lastWasUnderscore = false
            }
            if out.count >= 48 { break }
        }
        let cleaned = out.trimmingCharacters(in: CharacterSet(charactersIn: "_."))
        return cleaned.isEmpty ? "Game" : cleaned
    }

    static func makeScreenshotFileName(engine: ModifierEngine, gameTitle: String, date: Date = Date()) -> String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyyMMdd_HHmmss_SSS"
        let stamp = formatter.string(from: date)
        let title = sanitizeScreenshotTitle(gameTitle)
        let ext = screenshotFileExtension(for: engine)
        return "AliceHub_\(title)_\(stamp).\(ext)"
    }

    static func defaultScreenshotsDirectory() -> URL? { MacModifierClient.defaultScreenshotsDirectory() }

    static func captureCleanScreenshot(engine: ModifierEngine, gameTitle: String, directory: URL? = nil) -> CleanScreenshotResult {
        let res = MacModifierClient.takeCleanScreenshotSync(engine: engine.rawValue, gameTitle: gameTitle, directory: directory)
        return CleanScreenshotResult(ok: res.ok, path: res.path, error: res.error)
    }

    static func captureCleanScreenshotAsync(engine: ModifierEngine, gameTitle: String, directory: URL? = nil) async -> CleanScreenshotResult {
        let res = await MacModifierClient.takeCleanScreenshot(engine: engine.rawValue, gameTitle: gameTitle, directory: directory)
        return CleanScreenshotResult(ok: res.ok, path: res.path, error: res.error)
    }

    /// Mirrors the Android overlay: streamer-mode codes toggle the lock bit, everything else goes to the MOD.
    static func cheatAction(for rawCode: String) -> [String: Any]? {
        let code = normalizeCheatCode(rawCode)
        if code.isEmpty { return nil }
        if disableStreamerCodes.contains(code) {
            return ["streamerMode": 0, "streamerPopup": true]
        }
        if code == enableStreamerCode {
            return ["streamerMode": 1]
        }
        return ["cheatCode": code]
    }

    static func normalizeCheatCode(_ code: String) -> String {
        code.trimmingCharacters(in: .whitespacesAndNewlines)
            .trimmingCharacters(in: CharacterSet(charactersIn: "\"“”"))
    }

    static func integer(_ value: Any?) -> Int? {
        guard let number = value as? NSNumber, CFGetTypeID(number) != CFBooleanGetTypeID() else { return nil }
        return number as? Int
    }

    static func boolean(_ value: Any?) -> Bool? {
        guard let number = value as? NSNumber, CFGetTypeID(number) == CFBooleanGetTypeID() else { return nil }
        return number.boolValue
    }

    static func int64(_ value: Any?) -> Int64? {
        guard let number = value as? NSNumber, CFGetTypeID(number) != CFBooleanGetTypeID() else { return nil }
        let doubleValue = number.doubleValue
        guard doubleValue.isFinite else { return nil }
        return number.int64Value
    }

    static func streamerMode(in state: [String: Any], mask: Int32) -> Bool {
        if let mode = integer(state["streamerMode"]) { return mode != 0 }
        return mask & rance10StreamerModeBit == 0
    }

    static func streamerToggleState(in state: [String: Any], mask: Int32) -> Bool? {
        guard let supported = state["streamerModeSupported"] as? NSNumber,
              CFGetTypeID(supported) == CFBooleanGetTypeID(), supported.boolValue else { return nil }
        return streamerMode(in: state, mask: mask)
    }

    static func setStreamerModeAsync(_ enabled: Bool) async -> Int32? {
        guard let client = MacModifierClient.current else { MacModifierClient.postFailure(); return nil }
        return await withCheckedContinuation { (continuation: CheckedContinuation<Int32?, Never>) in
            MacModifierClient.ioQueue.async {
                do {
                    guard let current = (try client.request("getLocks", ["game": MODIFIER_LOCK_RANCE10.rawValue])["value"] as? NSNumber)?.int32Value else {
                        MacModifierClient.postFailure(client)
                        continuation.resume(returning: nil)
                        return
                    }
                    let updated = enabled ? (current & ~rance10StreamerModeBit) : (current | rance10StreamerModeBit)
                    let action: [String: Any] = enabled ? ["streamerMode": 1] : ["streamerMode": 0, "streamerPopup": true]
                    _ = try client.request("setLocks", ["game": MODIFIER_LOCK_RANCE10.rawValue, "mask": updated])
                    _ = try client.request("action", ["action": action])
                    continuation.resume(returning: updated)
                } catch {
                    MacModifierClient.postFailure(client)
                    continuation.resume(returning: nil)
                }
            }
        }
    }

    static func setStreamerMode(_ enabled: Bool) {
        Task { _ = await setStreamerModeAsync(enabled) }
    }

    static func applyCheatCode(_ rawCode: String) -> Bool {
        guard let action = cheatAction(for: rawCode) else { return false }
        if let mode = action["streamerMode"] as? Int {
            setStreamerMode(mode != 0)
        } else {
            send(action)
        }
        return true
    }

    static func readLocalSave(_ url: URL) -> [String: Any] {
        return parse(MacEngineTool.text(["read-local", url.path]) ?? "{}")
    }

    static func readGlobalSave(_ global: String, _ collection: String) -> [String: Any] {
        return parse(MacEngineTool.text(["read-global", global, collection]) ?? "{}")
    }

    static func writeGlobalSave(_ global: String, _ collection: String, _ json: String) -> Bool {
        MacEngineTool.succeeded(["write-global", global, collection, json])
    }

    static func writeLocalSave(_ url: URL, changes: [String: Int]) throws {
        let backup = url.appendingPathExtension("mod.bak")
        let fm = FileManager.default
        if fm.fileExists(atPath: backup.path) { try fm.removeItem(at: backup) }
        try fm.copyItem(at: url, to: backup)
        let data = try JSONSerialization.data(withJSONObject: changes)
        guard let json = String(data: data, encoding: .utf8),
              MacEngineTool.succeeded(["write-local", url.path, json]) else {
            throw CocoaError(.fileWriteUnknown)
        }
    }

    /// Keys `write_local_save_mod_str` in modifier.c applies; other summary fields are read-only.
    static let writableSaveKeys: Set<String> = [
        "addCardCount", "addPerHit", "allStatusPer", "atkPerMag", "atkPerPhys", "battleCount", "cardAtkBonus", "cardHpBonus",
        "chapter", "countryEnemyArmy", "countryPlayerArmy", "countryState", "curseTurn", "decBadCond",
        "defPerMag", "defPerPhys", "difficulty", "foodTicket", "freeCitiesEArmy", "freeCitiesPArmy",
        "freeCitiesState", "friendPoint", "hannyZippo", "helmanEArmy", "helmanPArmy", "helmanState", "honor",
        "humanAlivePer", "humanCount", "humanDead", "humanDeadPer", "isUsedHannyZippo", "itemStar",
        "leazasEArmy", "leazasPArmy", "leazasState", "partyAtk", "partyAvailCount", "partyBonusMaxPoint",
        "partyHp", "partyIsFixStatus", "partyMaxHp", "partyRank", "perAutoAtk", "perAutoHeal", "perAvoid",
        "perCrit", "perExpUp", "perFindTreasure", "perHpUp", "perInjection", "perMulti", "rareLuck",
        "seaEnemyArmy", "seaPlayerArmy", "setCardCount", "setCharExp", "setCharStar", "statusMaxPer",
        "subArmy", "subDwarf", "subGeneral", "subHanny", "subRemnant", "totalExp", "treasureNotGetCount",
        "turn", "zethEArmy", "zethPArmy", "zethState",
    ]

    static let highRiskLocalSaveKeys: Set<String> = [
        "setCardCount", "cardAtkBonus", "cardHpBonus", "setCharStar", "setCharExp",
    ]

    static let highRiskGlobalSaveKeys: Set<String> = [
        "setAllCharRank", "setTakeOverCardCount",
        "CollectionClearB", "OpenMonsterpedia", "TrophyComplete", "CardComplete",
    ]

    static func hasHighRiskLocalSaveChanges(_ changes: [String: Any]) -> Bool {
        changes.keys.contains { highRiskLocalSaveKeys.contains($0) }
    }

    static func hasHighRiskGlobalSaveChanges(_ changes: [String: Any]) -> Bool {
        changes.keys.contains { highRiskGlobalSaveKeys.contains($0) }
    }

    /// Integer fields of a save summary that the native writer understands, in display order.
    static func editableFields(_ summary: [String: Any]) -> [(key: String, value: Int)] {
        summary.compactMap { key, value -> (String, Int)? in
            guard writableSaveKeys.contains(key), let number = value as? NSNumber,
                  CFGetTypeID(number) != CFBooleanGetTypeID() else { return nil }
            return (key, number.intValue)
        }
        .sorted { $0.0 < $1.0 }
        .map { (key: $0.0, value: $0.1) }
    }

    static func parse(_ json: String) -> [String: Any] {
        guard let data = json.data(using: .utf8),
              let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return [:] }
        return object
    }
}

#if !os(macOS)
private func alicehubSwiftAiCallbackS4(_ raw: UnsafePointer<CChar>?) {
    guard let raw else { return }
    let src = String(cString: raw)
    AiTranslateSessionBridge.shared.handleCapturedSource(src) { source, translated in
        source.withCString { s in
            translated.withCString { t in
                alicehub_xsystem4_submit_ai_translation(s, t)
            }
        }
    }
}

private func alicehubSwiftAiCallbackS35(_ raw: UnsafePointer<CChar>?) {
    guard let raw else { return }
    let src = String(cString: raw)
    AiTranslateSessionBridge.shared.handleCapturedSource(src) { source, translated in
        source.withCString { s in
            translated.withCString { t in
                xsystem35_submit_ai_translation(s, t)
            }
        }
    }
}

private func alicehubSwiftAiCallbackS3(_ raw: UnsafePointer<CChar>?) {
    guard let raw else { return }
    let src = String(cString: raw)
    AiTranslateSessionBridge.shared.handleCapturedSource(src) { source, translated in
        source.withCString { s in
            translated.withCString { t in
                alicehub_s3_submit_ai_translation(s, t)
            }
        }
    }
}
#endif
