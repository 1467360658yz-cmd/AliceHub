import Foundation

struct modifier_lock_game: Equatable { var rawValue: UInt32 }
let MODIFIER_LOCK_RANCE10 = modifier_lock_game(rawValue: 0)
let MODIFIER_LOCK_DOHNADOHNA = modifier_lock_game(rawValue: 1)
let MODIFIER_LOCK_EVENICLE = modifier_lock_game(rawValue: 2)
let MODIFIER_LOCK_SENGOKURANCE = modifier_lock_game(rawValue: 3)
let MODIFIER_LOCK_RANCE01 = modifier_lock_game(rawValue: 4)
let MODIFIER_LOCK_RANCE02 = modifier_lock_game(rawValue: 5)
let MODIFIER_LOCK_RANCE03 = modifier_lock_game(rawValue: 6)
let MODIFIER_LOCK_RANCE08 = modifier_lock_game(rawValue: 7)
let MODIFIER_LOCK_RANCE09 = modifier_lock_game(rawValue: 8)

var masks: [UInt32: Int32] = [:]
var gameMasks: [String: Int32] = [:]
var actions: [String] = []
var sys35Actions: [String] = []
var sys35ClearedInputs = 0
var sys4RestartCount = 0
var sys4QuitCount = 0
var sys4Speed: Int32 = 100
var sys4Skip = false
var sys35Speed: Int32 = 100
var sys35Skip = false
var sys3CurrentGame = ""
var sys3Reply: String?
var sys3Locks: [String: Int32] = [:]
var sys3Actions: [String] = []
var sys3RestartCount = 0
var writes: [String] = []
var liveReplies = ["{\"inGame\":true,\"money\":5}"]
var system35Reply: String?
var sys4Mixer = (master: Int32(100), bgm: Int32(100), se: Int32(100), voice: Int32(100), mute: UInt32(0))
var sys35Mixer = (master: Int32(100), bgm: Int32(100), se: Int32(100), voice: Int32(100), mute: UInt32(0))
var sys4UiScale = (font: Int32(100), scrollbar: Int32(100))
var sys35FontScale: Int32 = 100
var sys35UpscalerReloadCount = 0
var sys4UpscalerReloadCount = 0
var sys4UpscalerJSONCalls: [String] = []
var quickSaveOps: [String] = []
var screenshotCalls: [(engine: String, path: String)] = []
var screenshotShouldFail = false
func xsystem35_modifier_live_state() -> UnsafeMutablePointer<CChar>? { system35Reply.flatMap { strdup($0) } }
func xsystem35_modifier_apply_action(_ action: UnsafePointer<CChar>!) { sys35Actions.append(String(cString: action)) }
func xsystem35_clear_virtual_inputs() { sys35ClearedInputs += 1 }
func xsystem35_set_game_speed(_ speed: Int32) { sys35Speed = speed }
func xsystem35_get_game_speed() -> Int32 { sys35Speed }
func xsystem35_set_ctrl_skip(_ enabled: Bool) { sys35Skip = enabled }
func xsystem35_get_ctrl_skip() -> Bool { sys35Skip }
func xsystem35_set_audio_mixer(_ master: Int32, _ bgm: Int32, _ se: Int32, _ voice: Int32, _ muteMask: UInt32) {
    sys35Mixer = (master, bgm, se, voice, muteMask)
}
func xsystem35_get_audio_mixer_json() -> UnsafeMutablePointer<CChar>? {
    strdup("{\"supported\":true,\"initialized\":true,\"hasVoice\":false,\"master\":\(sys35Mixer.master),\"bgm\":\(sys35Mixer.bgm),\"se\":\(sys35Mixer.se),\"voice\":\(sys35Mixer.voice),\"muteMask\":\(sys35Mixer.mute)}")
}
func xsystem35_set_font_scale(_ font_pct: Int32) { sys35FontScale = font_pct }
func xsystem35_get_font_scale() -> Int32 { sys35FontScale }
func xsystem35_reload_upscaler() { sys35UpscalerReloadCount += 1 }
func xsystem35_save_screenshot(_ path: UnsafePointer<CChar>!) -> Bool {
    let p = String(cString: path)
    screenshotCalls.append(("system35", p))
    return !screenshotShouldFail
}
func modifier_api_save_screenshot(_ path: UnsafePointer<CChar>!) -> UnsafeMutablePointer<CChar>? {
    let p = String(cString: path)
    screenshotCalls.append(("system4", p))
    if screenshotShouldFail {
        return strdup("{\"ok\":false,\"error\":\"timeout\"}")
    }
    let escaped = p.replacingOccurrences(of: "\\", with: "\\\\").replacingOccurrences(of: "\"", with: "\\\"")
    return strdup("{\"ok\":true,\"path\":\"\(escaped)\"}")
}
func alicehub_s3_save_screenshot(_ path: UnsafePointer<CChar>!) -> Bool {
    let p = String(cString: path)
    screenshotCalls.append(("system3", p))
    return !screenshotShouldFail
}
func modifier_api_restart_game() { sys4RestartCount += 1 }
func alicehub_ios_quit_game() { sys4QuitCount += 1 }
func modifier_api_set_game_speed(_ speed: Int32) { sys4Speed = speed }
func modifier_api_get_game_speed() -> Int32 { sys4Speed }
func modifier_api_set_ctrl_skip(_ enabled: Bool) { sys4Skip = enabled }
func modifier_api_get_ctrl_skip() -> Bool { sys4Skip }
func modifier_api_set_audio_mixer(_ master: Int32, _ bgm: Int32, _ se: Int32, _ voice: Int32, _ muteMask: UInt32) {
    sys4Mixer = (master, bgm, se, voice, muteMask)
}
func modifier_api_get_audio_mixer_json() -> UnsafeMutablePointer<CChar>? {
    strdup("{\"supported\":true,\"initialized\":true,\"hasVoice\":true,\"master\":\(sys4Mixer.master),\"bgm\":\(sys4Mixer.bgm),\"se\":\(sys4Mixer.se),\"voice\":\(sys4Mixer.voice),\"muteMask\":\(sys4Mixer.mute)}")
}
func modifier_api_quicksave_list_json() -> UnsafeMutablePointer<CChar>? {
    strdup("{\"supported\":true,\"maxSlots\":10,\"slots\":[{\"slot\":1,\"exists\":true,\"compatible\":true,\"timestampMs\":1700000000000,\"sizeBytes\":4096,\"thumbnailPath\":\"/tmp/qs_slot1.png\"},{\"slot\":2,\"exists\":false,\"compatible\":false,\"timestampMs\":0},{\"slot\":10,\"exists\":false,\"compatible\":false,\"timestampMs\":0}]}")
}
func modifier_api_quicksave_save(_ slot: Int32) -> UnsafeMutablePointer<CChar>? {
    quickSaveOps.append("save:\(slot)")
    return strdup("{\"ok\":true,\"slot\":\(slot),\"timestampMs\":1700000001234,\"thumbnailPath\":\"/tmp/qs_slot\(slot).png\"}")
}
func modifier_api_quicksave_load(_ slot: Int32) -> UnsafeMutablePointer<CChar>? {
    quickSaveOps.append("load:\(slot)")
    return strdup("{\"ok\":true,\"slot\":\(slot)}")
}
func modifier_api_quicksave_delete(_ slot: Int32) -> UnsafeMutablePointer<CChar>? {
    quickSaveOps.append("delete:\(slot)")
    return strdup("{\"ok\":true,\"slot\":\(slot)}")
}
func alicehub_s3_current_game() -> UnsafePointer<CChar>! { (sys3CurrentGame as NSString).utf8String }
func alicehub_s3_live_state_json() -> UnsafeMutablePointer<CChar>? { sys3Reply.flatMap { strdup($0) } }
func alicehub_s3_set_game_locks(_ gameID: UnsafePointer<CChar>!, _ mask: Int32) { sys3Locks[String(cString: gameID)] = mask }
func alicehub_s3_get_game_locks(_ gameID: UnsafePointer<CChar>!) -> Int32 { sys3Locks[String(cString: gameID)] ?? 0 }
func alicehub_s3_apply_action(_ action: UnsafePointer<CChar>!) { sys3Actions.append(String(cString: action)) }
func alicehub_s3_request_restart() { sys3RestartCount += 1 }
func modifier_api_set_config_path(_ path: UnsafePointer<CChar>!) {}
func modifier_api_set_ui_scale(_ font: Int32, _ scrollbar: Int32) { sys4UiScale = (font, scrollbar) }
func modifier_api_reload_upscaler() { sys4UpscalerReloadCount += 1 }
func modifier_api_set_upscaler_json(_ json: UnsafePointer<CChar>!) -> Bool {
    sys4UpscalerJSONCalls.append(String(cString: json))
    return true
}
func modifier_api_read_global_save_summary(_ global: UnsafePointer<CChar>!, _ collection: UnsafePointer<CChar>!) -> UnsafeMutablePointer<CChar>? { nil }
func modifier_api_write_global_save_mod(_ global: UnsafePointer<CChar>!, _ collection: UnsafePointer<CChar>!, _ json: UnsafePointer<CChar>!) -> Bool { false }
func modifier_api_current_game() -> UnsafePointer<CChar>! { ("dohnadohna" as NSString).utf8String }
func modifier_api_get_live_state_json() -> UnsafeMutablePointer<CChar>! {
    strdup(liveReplies.count > 1 ? liveReplies.removeFirst() : liveReplies[0])
}
func modifier_api_get_lock_mask(_ game: modifier_lock_game) -> Int32 { masks[game.rawValue] ?? 0 }
func modifier_api_set_lock_mask(_ game: modifier_lock_game, _ mask: Int32) { masks[game.rawValue] = mask }
func modifier_api_get_game_lock_mask(_ gameID: UnsafePointer<CChar>!) -> Int32 { gameMasks[String(cString: gameID)] ?? 0 }
func modifier_api_set_game_lock_mask(_ gameID: UnsafePointer<CChar>!, _ mask: Int32) { gameMasks[String(cString: gameID)] = mask }
func modifier_api_apply_live_action(_ json: UnsafePointer<CChar>!) { actions.append(String(cString: json)) }
func modifier_api_read_local_save_summary(_ path: UnsafePointer<CChar>!) -> UnsafeMutablePointer<CChar>! {
    strdup("{\"valid\":true,\"ok\":true,\"turn\":3,\"foodTicket\":10,\"cardCount\":4,\"comment\":\"x\"}")
}
func modifier_api_write_local_save_mod(_ path: UnsafePointer<CChar>!, _ json: UnsafePointer<CChar>!) -> Bool {
    writes.append(String(cString: json)); return true
}

@main
struct ModifierChecks {
    @MainActor
    static func main() async throws {
        precondition(ModifierBridge.cheatAction(for: "  “whosyourdaddy” ")?["cheatCode"] as? String == "whosyourdaddy")
        precondition(ModifierBridge.cheatAction(for: "   ") == nil)
        precondition(ModifierBridge.applyCheatCode("灌注Eins陈谢谢喵"))
        precondition(masks[0] == ModifierBridge.rance10StreamerModeBit && actions.last!.contains("\"streamerMode\":0"))
        precondition(ModifierBridge.applyCheatCode("开启主播模式"))
        precondition(masks[0] == 0 && actions.last!.contains("\"streamerMode\":1"))
        masks[0] = ModifierBridge.rance10TreasureBit
        ModifierBridge.setStreamerMode(false)
        precondition(masks[0] == ModifierBridge.rance10TreasureBit | ModifierBridge.rance10StreamerModeBit)
        precondition(!ModifierBridge.streamerMode(in: [:], mask: masks[0]!))
        precondition(ModifierBridge.streamerMode(in: ["streamerMode": 1], mask: masks[0]!))
        precondition(!ModifierBridge.streamerMode(in: ["streamerMode": 0], mask: 0))
        let unsupported = ModifierBridge.parse(#"{"inGame":false,"streamerModeSupported":false,"streamerMode":0}"#)
        precondition(ModifierBridge.streamerToggleState(in: unsupported, mask: 0) == nil)
        precondition(ModifierBridge.streamerToggleState(in: [:], mask: 0) == nil)
        let supported = ModifierBridge.parse(#"{"inGame":false,"streamerModeSupported":true}"#)
        precondition(ModifierBridge.streamerToggleState(in: supported, mask: 0) == true)
        precondition(ModifierBridge.streamerToggleState(in: supported, mask: masks[0]!) == false)
        let supportedLive = ModifierBridge.parse(#"{"inGame":false,"streamerModeSupported":true,"streamerMode":1}"#)
        precondition(ModifierBridge.streamerToggleState(in: supportedLive, mask: masks[0]!) == true)
        ModifierBridge.setStreamerMode(true)
        precondition(masks[0] == ModifierBridge.rance10TreasureBit)

        precondition(ModifierGamePanel.corePanels.map(\.game.id) == ["sengokurance", "rance01", "rance02", "rance03", "rance08", "rance09"])
        precondition(ModifierGamePanel.extraPanels.count == 30)
        precondition(ModifierGamePanel.system35Panels.count == 14)
        ModifierBridge.setLockMask(gameID: "rance06", 5)
        precondition(ModifierBridge.lockMask(gameID: "rance06") == 5)
        let sr = ModifierGamePanel.all[0]
        precondition(sr.resources.first?.initialValue(in: ["gold": 123]) == "123")
        precondition(sr.resources.first?.initialValue(in: ["gold": true]) == "")
        precondition(ModifierField.changes(from: ["srGold": "123", "srAp": " -5 ", "srApMax": "", "overflow": "2147483648"],
                                           excluding: ["srGold": "123"]) == ["srAp": -5])
        let srCharacters = sr.characters!
        precondition(srCharacters.rows(in: [:]).isEmpty)
        let generals = srCharacters.rows(in: ["srCharacters": [
            ["charIdx": 9, "factionIdx": 2, "name": "兰斯", "troops": 400],
            ["factionIdx": 2, "name": "Invalid"],
        ]])
        precondition(generals.count == 2)
        precondition(generals[0].target == ["charIdx": -1, "factionIdx": 2])
        precondition(generals[0].isAllTargets && !generals[1].isAllTargets)
        precondition(generals[1].name == "兰斯")
        precondition(srCharacters.action(for: generals[1], values: ["troops": 600])["srCharEdit"] as? [String: Int]
                     == ["charIdx": 9, "factionIdx": 2, "troops": 600])
        for (input, expected) in [("1", "true"), ("0", "false")] {
            let changes = ModifierField.changes(from: ["resetAction": input], excluding: [:])
            ModifierBridge.send(srCharacters.action(for: generals[1], values: changes))
            precondition(actions.last!.contains("\"resetAction\":\(expected)"))
        }
        ModifierBridge.send(srCharacters.action(for: generals[1], values: srCharacters.boost))
        precondition(actions.last!.contains("\"resetAction\":true"))
        for panel in ModifierGamePanel.all.dropFirst().compactMap(\.characters) {
            let rows = panel.rows(in: ["\(panel.prefix)Characters": [["index": 4, "hp": 20]]])
            precondition(rows.map(\.target) == [["target": -1], ["target": 4]])
            precondition(rows[0].isAllTargets && !rows[1].isAllTargets)
            precondition(panel.action(for: rows[0], values: ["hp": 50])["\(panel.prefix)CharEdit"] as? [String: Int]
                         == ["target": -1, "hp": 50])
        }
        precondition(ModifierBridge.system35LiveState() == nil)
        system35Reply = "{\"game\":\"escalayer\",\"hp\":25}"
        precondition(ModifierBridge.system35LiveState().map(ModifierBridge.parse)?["hp"] as? Int == 25)

        for game in ModifierBridge.games {
            precondition(Set(game.locks.map(\.bit)).count == game.locks.count, game.id)
            precondition(Set(game.cheats.map(\.id)).count == game.cheats.count, game.id)
        }
        precondition(ModifierBridge.currentGame()?.lockGame == MODIFIER_LOCK_DOHNADOHNA)
        precondition(ModifierBridge.liveState()["money"] as? Int == 5)

        liveReplies = [4, 4, 14].map { "{\"inGame\":true,\"foodTicket\":\($0)}" }
        var tickets: [Int] = []
        var polling: Task<Void, Never>?
        polling = Task {
            await ModifierBridge.observeLiveState(every: 1_000_000) { state in
                if let value = state["foodTicket"] as? Int {
                    tickets.append(value)
                    if value == 14 { polling?.cancel() }
                }
            }
        }
        let timeout = Task {
            try await Task.sleep(nanoseconds: 1_000_000_000)
            polling?.cancel()
        }
        await polling?.value
        timeout.cancel()
        precondition(tickets == [4, 14])

        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let save = root.appendingPathComponent("save01.asd")
        try Data([1, 2, 3]).write(to: save)
        let summary = ModifierBridge.readLocalSave(save)
        precondition(ModifierBridge.editableFields(summary).map(\.key) == ["foodTicket", "turn"])
        try ModifierBridge.writeLocalSave(save, changes: ["turn": 9])
        try ModifierBridge.writeLocalSave(save, changes: ["turn": 10])
        let backup = try Data(contentsOf: save.appendingPathExtension("mod.bak"))
        precondition(backup == Data([1, 2, 3]))
        precondition(writes == ["{\"turn\":9}", "{\"turn\":10}"])

        func gameByID(_ id: String) -> ModifierGame {
            ModifierBridge.games.first { $0.id == id }!
        }
        func cheats(_ gameID: String, key: String) -> [ModifierCheat] {
            gameByID(gameID).cheats.filter { $0.action[key] != nil }
        }
        func cheat(_ gameID: String, key: String) -> ModifierCheat {
            let matches = cheats(gameID, key: key)
            precondition(matches.count == 1, "\(gameID).\(key)")
            return matches[0]
        }
        func cheat(_ gameID: String, key: String, value: String) -> ModifierCheat {
            let matches = gameByID(gameID).cheats.filter { $0.action[key] as? String == value }
            precondition(matches.count == 1, "\(gameID).\(key)=\(value)")
            return matches[0]
        }
        func s35Action(_ gameID: String, _ action: String) -> System35ModifierAction {
            ModifierGamePanel.system35Panels.first { $0.game.id == gameID }!.actions.first { $0.action == action }!
        }

        // Dohna Dohna high-risk vs low-risk cheats
        for key in ["ddCheatMaxMoney", "ddCheatExpandMansion", "ddCheatHeldItems99", "ddCheatAllItemsBadges99",
                    "ddCheatPartyLv99", "ddCheatPartySuperBoost", "ddCheatPartyRank6Weapons", "ddCheatWorkersMaxStats"] {
            let item = cheat("dohnadohna", key: key)
            precondition(item.highRisk && !item.isGlobalSave, key)
        }
        precondition(cheats("dohnadohna", key: "ddCheatAddMoney").count == 2)
        precondition(cheats("dohnadohna", key: "ddCheatAddMoney").allSatisfy { !$0.highRisk })
        precondition(!cheat("dohnadohna", key: "ddCheatPartyFullHeal").highRisk)
        precondition(!cheat("dohnadohna", key: "ddCheatWorkersHeal").highRisk)
        precondition(ModifierGamePanel.dohnaBattleActions.count == 4)
        precondition(ModifierGamePanel.dohnaBattleActions.allSatisfy { !$0.highRisk })

        // Evenicle family high-risk vs low-risk cheats
        for gameID in ["evenicle", "eveniclerance", "eveniclegaiden"] {
            for key in ["evCheatMaxMoney", "evCheatPartySkillP999", "evCheatPartyBoost"] {
                precondition(cheat(gameID, key: key).highRisk, "\(gameID).\(key)")
            }
            precondition(cheats(gameID, key: "evCheatAddMoney").count == 2)
            precondition(cheats(gameID, key: "evCheatAddMoney").allSatisfy { !$0.highRisk })
            for key in ["evCheatPartyFullHeal", "evCheatTriggerEncounter", "evCheatClearEncounter"] {
                precondition(!cheat(gameID, key: key).highRisk, "\(gameID).\(key)")
            }
        }

        // Core 6 panels high-risk, global save, and low-risk flags
        for key in ["srGold", "srApMax", "srSatisfaction", "srTroopLimit", "srBoostAllParty"] {
            let item = cheat("sengokurance", key: key)
            precondition(item.highRisk && !item.isGlobalSave, key)
        }
        for key in ["srUnlockNgPlus", "srUnlockGallery"] {
            let item = cheat("sengokurance", key: key)
            precondition(item.highRisk && item.isGlobalSave, key)
        }
        precondition(cheats("sengokurance", key: "srAddGold").allSatisfy { !$0.highRisk })
        for key in ["srRefillAp", "srResetAllActions", "srHealAllTroops"] {
            precondition(!cheat("sengokurance", key: key).highRisk, key)
        }
        precondition(ModifierGamePanel.srBattleActions.allSatisfy { !$0.highRisk })
        precondition(ModifierGamePanel.srItemBatchCheats.count == 2)
        precondition(ModifierGamePanel.srItemBatchCheats.allSatisfy { $0.highRisk && !$0.isGlobalSave })
        let parsedSrItems = ModifierGamePanel.sengokuItems(in: ["srItems": [
            ["itemId": 11, "name": "让人有干劲的信", "desc": "干劲上升", "type": 1, "count": 2, "found": true, "stackable": true],
            ["itemId": 5, "name": "鬼之骨", "desc": "事件", "type": 9, "count": 0, "found": false, "stackable": true],
            ["itemId": 31, "name": "太刀", "desc": "攻+1", "type": 2, "count": 1, "found": true, "stackable": false, "owner": "兰斯"],
            ["itemId": 0, "name": "Ignored"],
            ["itemId": 99, "name": "   "],
        ]])
        precondition(parsedSrItems.count == 3)
        precondition(parsedSrItems[0].itemId == 11 && parsedSrItems[0].stackable && parsedSrItems[0].typeLabelKey == "消耗品")
        precondition(parsedSrItems[1].itemId == 5 && parsedSrItems[1].stackable && parsedSrItems[1].typeLabelKey == "事件物品")
        precondition(parsedSrItems[2].itemId == 31 && !parsedSrItems[2].stackable && parsedSrItems[2].owner == "兰斯")
        precondition(ModifierGamePanel.srItemEditAction(itemId: 11, count: 250, stackable: true)["srItemEdit"] as? [String: Int]
                     == ["itemId": 11, "count": 99])
        precondition(ModifierGamePanel.srItemEditAction(itemId: 31, count: 5, stackable: false)["srItemEdit"] as? [String: Int]
                     == ["itemId": 31, "count": 1])
        precondition(ModifierGamePanel.srItemEditAction(itemId: 31, count: -3, stackable: false)["srItemEdit"] as? [String: Int]
                     == ["itemId": 31, "count": 0])

        for key in ["r01Gold", "r01MaxChipCap", "r01MaxLevelCap"] {
            let item = cheat("rance01", key: key)
            precondition(item.highRisk && !item.isGlobalSave, key)
        }
        let r01Gallery = cheat("rance01", key: "r01UnlockGallery")
        precondition(r01Gallery.highRisk && r01Gallery.isGlobalSave)
        precondition(cheats("rance01", key: "r01AddGold").allSatisfy { !$0.highRisk })
        precondition(!cheat("rance01", key: "r01HealFull").highRisk)
        precondition(ModifierGamePanel.corePanels.first { $0.game.id == "rance01" }!.resourceAction!.highRisk)

        for key in ["r02Gold", "r02SupplyItems", "r02CharEdit"] {
            let item = cheat("rance02", key: key)
            precondition(item.highRisk && !item.isGlobalSave, key)
        }
        let r02Gallery = cheat("rance02", key: "r02UnlockGallery")
        precondition(r02Gallery.highRisk && r02Gallery.isGlobalSave)
        precondition(cheats("rance02", key: "r02AddGold").allSatisfy { !$0.highRisk })
        precondition(cheats("rance02", key: "r02EncountRate").allSatisfy { !$0.highRisk })
        for key in ["r02HealAll", "r02EncountClear", "r02EncountTrigger"] {
            precondition(!cheat("rance02", key: key).highRisk, key)
        }
        precondition(ModifierGamePanel.corePanels.first { $0.game.id == "rance02" }!.resourceAction!.highRisk)

        for key in ["r03Gold", "r03MaxAllExp", "r03CharEdit"] {
            precondition(cheat("rance03", key: key).highRisk, key)
        }
        precondition(cheats("rance03", key: "r03AddGold").allSatisfy { !$0.highRisk })
        precondition(!cheat("rance03", key: "r03HealAllParty").highRisk)

        precondition(gameByID("rance08").locks.count == 6)
        for key in ["r08Gold", "r08CharEdit"] {
            precondition(cheat("rance08", key: key).highRisk, key)
        }
        precondition(cheats("rance08", key: "r08AddGold").allSatisfy { !$0.highRisk })
        precondition(!cheat("rance08", key: "r08HealAllParty").highRisk)
        precondition(!cheat("rance08", key: "r08MagnumMax").highRisk)

        for key in ["r09Gold", "r09SeimaPoint", "r09MaxAllSkillUp", "r09CharEdit"] {
            precondition(cheat("rance09", key: key).highRisk, key)
        }
        precondition(cheats("rance09", key: "r09AddGold").allSatisfy { !$0.highRisk })
        precondition(!cheat("rance09", key: "r09HealAllParty").highRisk)

        // Extra 30 panels representative high-risk vs low-risk assertions
        precondition(cheat("rance06", key: "gold").highRisk)
        precondition(cheat("rance06", key: "cheat", value: "maxItems").highRisk)
        precondition(cheat("rance06", key: "exCharEdit").highRisk)
        precondition(cheats("rance06", key: "addGold").allSatisfy { !$0.highRisk })
        precondition(!cheat("rance06", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("rance06", key: "cheat", value: "enemy1Hp").highRisk)

        precondition(cheat("daiteikoku", key: "resource").highRisk)
        precondition(cheat("daiteikoku", key: "cheat", value: "unlockShips").highRisk)
        precondition(cheat("daiteikoku", key: "exCharEdit").highRisk)
        precondition(!cheat("daiteikoku", key: "addResource").highRisk)
        precondition(!cheat("daiteikoku", key: "addTechnology").highRisk)
        precondition(!cheat("daiteikoku", key: "cheat", value: "fullHeal").highRisk)

        precondition(cheat("haruurare", key: "gold").highRisk)
        precondition(cheat("haruurare", key: "quota").highRisk)
        precondition(cheat("haruurare", key: "cheat", value: "unlockItems").highRisk)
        precondition(cheat("haruurare", key: "exCharEdit").highRisk)
        precondition(!cheat("haruurare", key: "cheat", value: "fullHeal").highRisk)

        precondition(cheat("waidonyo", key: "gold").highRisk)
        precondition(cheat("daibanchou", key: "cheat", value: "fullHeal").highRisk)
        precondition(cheat("tsumashibori", key: "cheat", value: "fullHeal").highRisk)
        precondition(cheat("ixseal", key: "gold").highRisk)
        precondition(cheat("maman", key: "cheat", value: "fullHeal").highRisk)
        precondition(cheat("maman", key: "cheat", value: "boostAll").highRisk)
        precondition(!cheat("oyakorankan", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("oyakorankan", key: "cheat", value: "weakenEnemy").highRisk)
        precondition(!cheat("escalayerreboot", key: "addPeace").highRisk)
        precondition(!cheat("escalayerreboot", key: "cheat", value: "fullHeal").highRisk)
        precondition(cheat("escalayerreboot", key: "cheat", value: "boostAll").highRisk)
        precondition(!cheat("tsumamigui3", key: "cheat", value: "fullHeal").highRisk)
        precondition(cheat("tsumamigui3", key: "cheat", value: "maxItems").highRisk)
        precondition(gameByID("haruka").locks.count == 6)
        precondition(!cheat("haruka", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("haruka", key: "cheat", value: "enemy1Hp").highRisk)
        precondition(cheat("haruka", key: "peace").highRisk)
        precondition(cheat("haruka", key: "cheat", value: "clearDefeats").highRisk)
        precondition(cheat("haruka", key: "exCharEdit").highRisk)

        for (gameID, expectedLocks) in [("pastelchime2", 3), ("paschacpp", 2)] {
            precondition(gameByID(gameID).locks.count == expectedLocks, gameID)
            precondition(cheats(gameID, key: "addGold").allSatisfy { !$0.highRisk }, gameID)
            precondition(cheat(gameID, key: "gold").highRisk, gameID)
            precondition(!cheat(gameID, key: "addCredits").highRisk, gameID)
            precondition(!cheat(gameID, key: "cheat", value: "fullHeal").highRisk, gameID)
            precondition(!cheat(gameID, key: "cheat", value: "enemy1Hp").highRisk, gameID)
            precondition(cheat(gameID, key: "cheat", value: "maxItems").highRisk, gameID)
            precondition(cheat(gameID, key: "cheat", value: "maxAffection").highRisk, gameID)
            precondition(cheat(gameID, key: "exCharEdit").highRisk, gameID)
        }
        precondition(gameByID("dalkgaiden").locks.count == 2)
        precondition(!cheat("dalkgaiden", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("dalkgaiden", key: "cheat", value: "enemy1Hp").highRisk)
        precondition(cheat("dalkgaiden", key: "cheat", value: "resetTurn").highRisk)
        precondition(cheat("dalkgaiden", key: "exCharEdit").highRisk)
        precondition(gameByID("dungeonsdolls").locks.count == 3)
        precondition(!cheat("dungeonsdolls", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("dungeonsdolls", key: "cheat", value: "enemy1Hp").highRisk)
        precondition(cheat("dungeonsdolls", key: "cheat", value: "unlockDolls").highRisk)
        precondition(cheat("dungeonsdolls", key: "exCharEdit").highRisk)
        precondition(gameByID("shamanssanctuary").locks.count == 2)
        precondition(!cheat("shamanssanctuary", key: "addExp").highRisk)
        precondition(cheat("shamanssanctuary", key: "exp").highRisk)
        precondition(!cheat("shamanssanctuary", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("shamanssanctuary", key: "cheat", value: "enemy1Hp").highRisk)
        precondition(cheat("shamanssanctuary", key: "exCharEdit").highRisk)
        precondition(gameByID("harukaninja").locks.count == 2)
        precondition(!cheat("harukaninja", key: "addTickets").highRisk)
        precondition(cheat("harukaninja", key: "tickets").highRisk)
        precondition(!cheat("harukaninja", key: "cheat", value: "fullHeal").highRisk)
        precondition(!cheat("harukaninja", key: "cheat", value: "enemy1Hp").highRisk)
        precondition(cheat("harukaninja", key: "cheat", value: "maxItems").highRisk)
        precondition(cheat("harukaninja", key: "exCharEdit").highRisk)

        // System 3.5 panels high-risk, global save, and low-risk flags
        for action in ["esc_stats_boost", "esc_peace_100", "esc_love_max"] {
            let item = s35Action("escalayer", action)
            precondition(item.highRisk && !item.isGlobalSave, action)
        }
        let escGallery = s35Action("escalayer", "esc_unlock_gallery")
        precondition(escGallery.highRisk && escGallery.isGlobalSave)
        for action in ["esc_heal", "esc_libido_max", "esc_enemy_onehit", "esc_atk_add=100", "esc_def_add=100", "esc_rsp_add=50", "esc_d2_max"] {
            let item = s35Action("escalayer", action)
            precondition(!item.highRisk && !item.isGlobalSave, action)
        }
        for action in ["da_gold_max", "da_debt_zero", "da_hp_boost", "da_love_max", "da_security_max", "da_items_unlock"] {
            precondition(s35Action("daiakuji", action).highRisk, action)
        }
        precondition(!s35Action("daiakuji", "da_gold_add=10000").highRisk)
        for action in ["r5d_stats_boost", "r5d_gold_exp", "r5d_love_max", "r5d_durability"] {
            precondition(s35Action("rance5d", action).highRisk, action)
        }
        precondition(!s35Action("rance5d", "r5d_heal").highRisk)
        for action in ["tm1_stamina_max", "tm1_tech_max", "tm1_heroine_max"] {
            precondition(s35Action("tsumamigui", action).highRisk, action)
        }
        precondition(!s35Action("tsumamigui", "tm1_exp_add=500").highRisk)
        precondition(s35Action("kichikuou", "kr_gold_max").highRisk)
        precondition(!s35Action("kichikuou", "kr_gold_add=1000").highRisk)
        precondition(!s35Action("kichikuou", "kr_reset_actions").highRisk)
        precondition(s35Action("kaerunyo", "kn_gold_max").highRisk)
        precondition(s35Action("kaerunyo", "kn_items_max").highRisk)
        precondition(!s35Action("kaerunyo", "kn_gold_add=10000").highRisk)

        func s35Panel(_ gameID: String) -> System35ModifierPanel {
            ModifierGamePanel.system35Panels.first { $0.game.id == gameID }!
        }
        precondition(s35Panel("rance04").game.locks.count == 3)
        for action in ["r04_gold_max", "r04_exp_add=5000", "r04_stats_boost"] {
            precondition(s35Action("rance04", action).highRisk, action)
        }
        for action in ["r04_gold_add=10000", "r04_heal", "r04_enemy_onehit", "r04_reset_actions"] {
            precondition(!s35Action("rance04", action).highRisk, action)
        }
        precondition(s35Panel("tsumamigui2").game.locks.count == 3)
        for action in ["tm2_gold_max", "tm2_stats_max", "tm2_love_max", "tm2_unlock_recall"] {
            precondition(s35Action("tsumamigui2", action).highRisk, action)
        }
        for action in ["tm2_stamina_max", "tm2_gold_add=1000", "tm2_clear_penalty"] {
            precondition(!s35Action("tsumamigui2", action).highRisk, action)
        }
        precondition(s35Panel("toushin1").game.locks.count == 3)
        for action in ["t1_gold_max", "t1_exp_add=5000", "t1_items_max", "t1_stats_boost"] {
            precondition(s35Action("toushin1", action).highRisk, action)
        }
        for action in ["t1_gold_add=10000", "t1_heal", "t1_enemy_onehit"] {
            precondition(!s35Action("toushin1", action).highRisk, action)
        }
        precondition(s35Panel("toushin2").game.locks.count == 3)
        for action in ["t2_gold_max", "t2_exp_add=5000", "t2_stats_boost"] {
            precondition(s35Action("toushin2", action).highRisk, action)
        }
        for action in ["t2_gold_add=10000", "t2_heal", "t2_enemy_onehit"] {
            precondition(!s35Action("toushin2", action).highRisk, action)
        }
        precondition(s35Panel("onlyyourecross").game.locks.count == 4)
        for action in ["oyr_stats_boost", "oyr_skills_unlock", "oyr_unlock_gallery"] {
            precondition(s35Action("onlyyourecross", action).highRisk, action)
        }
        for action in ["oyr_heal", "oyr_enemy_onehit", "oyr_timer_max", "oyr_otoko_max"] {
            precondition(!s35Action("onlyyourecross", action).highRisk, action)
        }
        precondition(s35Panel("pastelchime").game.locks.count == 3)
        for action in ["pc1_gold_max", "pc1_exp_add=5000", "pc1_love_max", "pc1_stats_boost"] {
            precondition(s35Action("pastelchime", action).highRisk, action)
        }
        for action in ["pc1_gold_add=10000", "pc1_credits_add=100", "pc1_heal", "pc1_enemy_onehit"] {
            precondition(!s35Action("pastelchime", action).highRisk, action)
        }
        precondition(s35Panel("dalk").game.locks.count == 3)
        for action in ["dk_gold_max", "dk_potions_max", "dk_exp_add=5000", "dk_stats_boost"] {
            precondition(s35Action("dalk", action).highRisk, action)
        }
        for action in ["dk_gold_add=10000", "dk_dip_add=5000", "dk_heal", "dk_enemy_onehit"] {
            precondition(!s35Action("dalk", action).highRisk, action)
        }
        precondition(s35Panel("oudouyuusha").game.locks.count == 3)
        for action in ["oy_gold_max", "oy_exp_add=5000", "oy_skills_unlock", "oy_items_max", "oy_stats_boost"] {
            precondition(s35Action("oudouyuusha", action).highRisk, action)
        }
        for action in ["oy_gold_add=10000", "oy_heal", "oy_enemy_onehit"] {
            precondition(!s35Action("oudouyuusha", action).highRisk, action)
        }

        // Save-editor high-risk key detection helpers
        precondition(ModifierBridge.highRiskLocalSaveKeys.isSubset(of: ModifierBridge.writableSaveKeys))
        precondition(!ModifierBridge.hasHighRiskLocalSaveChanges(["turn": 5, "foodTicket": 20]))
        for key in ModifierBridge.highRiskLocalSaveKeys {
            precondition(ModifierBridge.hasHighRiskLocalSaveChanges(["turn": 5, key: 99]), key)
        }
        precondition(!ModifierBridge.hasHighRiskGlobalSaveChanges(["totalClearPoint": 100.0, "BestScore": 5000.0]))
        for key in ModifierBridge.highRiskGlobalSaveKeys {
            precondition(ModifierBridge.hasHighRiskGlobalSaveChanges(["totalClearPoint": 100.0, key: 1.0]), key)
        }

        ModifierBridge.restartGame(system35: false)
        precondition(sys4RestartCount == 1 && sys35Actions.isEmpty && sys35ClearedInputs == 0 && sys3RestartCount == 0)
        ModifierBridge.restartGame(system35: true)
        precondition(sys4RestartCount == 1 && sys35Actions == ["sys35_restart_game"] && sys35ClearedInputs == 1 && sys3RestartCount == 0)
        ModifierBridge.restartGame(engine: .system3)
        precondition(sys3RestartCount == 1)
        ModifierBridge.closeGame(engine: .system4)
        precondition(sys4QuitCount == 1)
        ModifierBridge.closeGame(engine: .system35)
        precondition(sys35Actions.last == "sys35_quit_game" && sys35ClearedInputs == 2)
        ModifierBridge.closeGame(engine: .system3)
        precondition(sys3Actions.last == "sys3_quit_game")
        sys35Actions.removeAll()
        sys3Actions.removeAll()

        // Speed & Ctrl-Skip controls on System 4 and System 3.5
        ModifierBridge.setGameSpeed(250, system35: false)
        precondition(ModifierBridge.gameSpeed(system35: false) == 250 && sys4Speed == 250)
        ModifierBridge.setGameSpeed(999, system35: false)
        precondition(ModifierBridge.gameSpeed(system35: false) == 500)
        ModifierBridge.setGameSpeed(10, system35: true)
        precondition(ModifierBridge.gameSpeed(system35: true) == 50 && sys35Speed == 50)
        ModifierBridge.setGameSpeed(325, system35: true)
        precondition(ModifierBridge.gameSpeed(system35: true) == 325 && sys35Speed == 325)
        ModifierBridge.setCtrlSkip(true, system35: false)
        precondition(ModifierBridge.ctrlSkip(system35: false) && !ModifierBridge.ctrlSkip(system35: true))
        ModifierBridge.setCtrlSkip(true, system35: true)
        precondition(ModifierBridge.ctrlSkip(system35: true))
        ModifierBridge.setCtrlSkip(false, system35: false)
        ModifierBridge.setCtrlSkip(false, system35: true)
        precondition(!ModifierBridge.ctrlSkip(system35: false) && !ModifierBridge.ctrlSkip(system35: true))

        // System 3 panels, locks, actions, and live state
        precondition(ModifierGamePanel.system3Panels.map(\.game.id) == ["rance41", "rance42", "gakuenking"])
        func s3Panel(_ gameID: String) -> System35ModifierPanel {
            ModifierGamePanel.system3Panels.first { $0.game.id == gameID }!
        }
        func s3Action(_ gameID: String, _ action: String) -> System35ModifierAction {
            s3Panel(gameID).actions.first { $0.action == action }!
        }
        precondition(s3Panel("rance41").game.locks.count == 2)
        precondition(!s3Action("rance41", "r41_heal").highRisk && !s3Action("rance41", "r41_enemy_onehit").highRisk)
        for action in ["r41_items_max", "r41_exp_max", "r41_stats_boost"] {
            precondition(s3Action("rance41", action).highRisk, action)
        }
        precondition(s3Panel("rance42").game.locks.count == 2)
        precondition(!s3Action("rance42", "r42_heal").highRisk && !s3Action("rance42", "r42_enemy_onehit").highRisk)
        for action in ["r42_items_max", "r42_exp_max", "r42_stats_boost"] {
            precondition(s3Action("rance42", action).highRisk, action)
        }
        precondition(s3Panel("gakuenking").game.locks.count == 3)
        for action in ["gk_money_add=10000", "gk_troops_fill", "gk_reserve_add=5000", "gk_enemy_onehit"] {
            precondition(!s3Action("gakuenking", action).highRisk, action)
        }
        for action in ["gk_money_max", "gk_items_max", "gk_stats_boost"] {
            precondition(s3Action("gakuenking", action).highRisk, action)
        }
        precondition(ModifierBridge.system3LiveState() == nil)
        sys3Reply = "{}"
        precondition(ModifierBridge.system3LiveState() == nil)
        sys3CurrentGame = "rance41"
        sys3Reply = "{\"game\":\"rance41\",\"ready\":true,\"inGame\":true,\"hp\":120,\"hpMax\":120}"
        precondition(ModifierBridge.system3CurrentGameID() == "rance41")
        precondition(ModifierBridge.system3LiveState().map(ModifierBridge.parse)?["hp"] as? Int == 120)
        ModifierBridge.setSystem3LockMask(gameID: "rance41", 3)
        precondition(ModifierBridge.system3LockMask(gameID: "rance41") == 3)
        ModifierBridge.applySystem3Action("r41_heal")
        precondition(sys3Actions == ["r41_heal"])

        let s4MixerInit = await ModifierBridge.audioMixerStateAsync(isSystem35: false)
        precondition(s4MixerInit.supported && s4MixerInit.initialized && s4MixerInit.hasVoice && s4MixerInit.isDefault)
        ModifierBridge.setAudioMixer(isSystem35: false, master: 200, bgm: 140, se: -5, voice: 250, muteMask: 0xFF)
        precondition(sys4Mixer.master == 150 && sys4Mixer.bgm == 140 && sys4Mixer.se == 0 && sys4Mixer.voice == 200 && sys4Mixer.mute == 0x0F)
        let s4MixerUpdated = ModifierBridge.audioMixerState(isSystem35: false)
        precondition(s4MixerUpdated.master == 150 && s4MixerUpdated.bgm == 140 && s4MixerUpdated.se == 0 && s4MixerUpdated.voice == 200 && s4MixerUpdated.muteMask == 0x0F)
        precondition(s4MixerUpdated.isMuted(AudioMixerState.muteMaster) && !s4MixerUpdated.isDefault)

        let s35MixerInit = await ModifierBridge.audioMixerStateAsync(isSystem35: true)
        precondition(s35MixerInit.supported && !s35MixerInit.hasVoice && s35MixerInit.isDefault)
        ModifierBridge.setAudioMixer(isSystem35: true, master: 80, bgm: 70, se: 60, voice: 50, muteMask: AudioMixerState.muteBgm)
        precondition(sys35Mixer.master == 80 && sys35Mixer.bgm == 70 && sys35Mixer.se == 60 && sys35Mixer.voice == 50 && sys35Mixer.mute == AudioMixerState.muteBgm)
        let s35MixerUpdated = ModifierBridge.audioMixerState(isSystem35: true)
        precondition(s35MixerUpdated.master == 80 && s35MixerUpdated.isMuted(AudioMixerState.muteBgm) && !s35MixerUpdated.isMuted(AudioMixerState.muteSe))

        let qsList = await ModifierBridge.quickSaveListAsync()
        precondition(qsList.supported && qsList.maxSlots == 10 && qsList.slots.count == 3)
        precondition(qsList.slots[0].slot == 1 && qsList.slots[0].exists && qsList.slots[0].compatible && qsList.slots[0].timestampMs == 1700000000000 && qsList.slots[0].sizeBytes == 4096 && qsList.slots[0].thumbnailPath == "/tmp/qs_slot1.png")
        precondition(qsList.slots[1].slot == 2 && !qsList.slots[1].exists && qsList.slots[1].thumbnailPath == nil)
        precondition(qsList.slots[2].slot == 10 && !qsList.slots[2].exists)
        let saved = await ModifierBridge.quickSave(slot: 2)
        precondition(saved.ok && saved.slot == 2 && saved.timestampMs == 1700000001234 && saved.thumbnailPath == "/tmp/qs_slot2.png" && saved.error == nil)
        let loaded = await ModifierBridge.quickLoad(slot: 2)
        precondition(loaded.ok && loaded.slot == 2 && loaded.error == nil)
        let deleted = await ModifierBridge.deleteQuickSaveAsync(slot: 2)
        precondition(deleted.ok && deleted.slot == 2 && deleted.error == nil)
        let saved10 = await ModifierBridge.quickSave(slot: 10)
        precondition(saved10.ok && saved10.slot == 10 && saved10.timestampMs == 1700000001234 && saved10.error == nil)
        let loaded10 = await ModifierBridge.quickLoad(slot: 10)
        precondition(loaded10.ok && loaded10.slot == 10 && loaded10.error == nil)
        let deleted10 = await ModifierBridge.deleteQuickSaveAsync(slot: 10)
        precondition(deleted10.ok && deleted10.slot == 10 && deleted10.error == nil)
        precondition(quickSaveOps == ["save:2", "load:2", "delete:2", "save:10", "load:10", "delete:10"])
        let failed = QuickSaveResult.parse("{\"ok\":false,\"slot\":10,\"error\":\"movie_playing\"}", fallbackSlot: 10)
        precondition(!failed.ok && failed.slot == 10 && failed.error == "movie_playing")

        // Display scale routing for System 4 vs System 3.5 + System 3.5 upscaler reload
        let scaleGame4 = "ScaleTestSys4-\(UUID().uuidString)"
        let scaleGame35 = "ScaleTestSys35-\(UUID().uuidString)"
        defer {
            GameDisplayScale.font.save(GameDisplayScale.defaultPercent, for: scaleGame4)
            GameDisplayScale.scrollbar.save(GameDisplayScale.defaultPercent, for: scaleGame4)
            GameDisplayScale.font.save(GameDisplayScale.defaultPercent, for: scaleGame35)
            ModifierBridge.endSession()
        }
        GameDisplayScale.font.save(125, for: scaleGame4)
        GameDisplayScale.scrollbar.save(180, for: scaleGame4)
        ModifierBridge.beginSession(gameID: scaleGame4, engine: "system4")
        ModifierBridge.prepareForLaunch(gameID: scaleGame4)
        precondition(ModifierBridge.displayScaleGame == scaleGame4 && ModifierBridge.displayScaleEngine == .system4)
        precondition(sys4UiScale.font == 125 && sys4UiScale.scrollbar == 180)
        ModifierBridge.applyDisplayScale(for: scaleGame4, preview: (.font, 140))
        precondition(sys4UiScale.font == 140 && sys4UiScale.scrollbar == 180)

        GameDisplayScale.font.save(135, for: scaleGame35)
        ModifierBridge.beginSession(gameID: scaleGame35, engine: "system35")
        ModifierBridge.setDisplayScaleGame(scaleGame35, engine: .system35)
        precondition(ModifierBridge.displayScaleGame == scaleGame35 && ModifierBridge.displayScaleEngine == .system35)
        sys4UiScale = (100, 100)
        ModifierBridge.applyDisplayScale(for: scaleGame35)
        precondition(sys35FontScale == 135 && sys4UiScale.font == 100 && sys4UiScale.scrollbar == 100)
        ModifierBridge.applyDisplayScale(for: scaleGame35, preview: (.font, 90))
        precondition(sys35FontScale == 90 && sys4UiScale.font == 100 && sys4UiScale.scrollbar == 100)
        ModifierBridge.applyDisplayScale(for: scaleGame35, preview: (.font, 50))
        precondition(sys35FontScale == 75)
        ModifierBridge.applyDisplayScale(for: scaleGame35, preview: (.font, 250))
        precondition(sys35FontScale == 160)
        ModifierBridge.applyDisplayScale(for: "OtherGame", preview: (.font, 80))
        precondition(sys35FontScale == 160)

        ModifierBridge.reloadSystem35Upscaler()
        precondition(sys35UpscalerReloadCount == 1)

        // Audio mixer per-game persistence & ALICEHUB_AUDIO_MIXER env formatting
        let mixerSuiteName = "AliceHubAudioMixerPrefCheck-\(UUID().uuidString)"
        let mixerDefaults = UserDefaults(suiteName: mixerSuiteName)!
        defer { mixerDefaults.removePersistentDomain(forName: mixerSuiteName) }
        precondition(ModifierBridge.savedAudioMixer(for: "Rance10", defaults: mixerDefaults).isDefault)
        precondition(ModifierBridge.audioMixerEnvValue(for: "Rance10", defaults: mixerDefaults) == nil)
        ModifierBridge.saveAudioMixer(
            AudioMixerState(master: 200, bgm: 60, se: -10, voice: 130, muteMask: AudioMixerState.muteBgm | 0xF0),
            for: "Rance10",
            defaults: mixerDefaults
        )
        let restoredMixer = ModifierBridge.savedAudioMixer(for: "Rance10", defaults: mixerDefaults)
        precondition(restoredMixer.master == 150 && restoredMixer.bgm == 60 && restoredMixer.se == 0 && restoredMixer.voice == 130 && restoredMixer.muteMask == AudioMixerState.muteBgm)
        precondition(ModifierBridge.audioMixerEnvValue(for: "Rance10", defaults: mixerDefaults) == "150,60,0,130,2")
        precondition(ModifierBridge.audioMixerEnvValue(for: "OtherGame", defaults: mixerDefaults) == nil)
        ModifierBridge.saveAudioMixer(AudioMixerState(), for: "Rance10", defaults: mixerDefaults)
        precondition(mixerDefaults.object(forKey: "alicehub.audioMixer.Rance10") == nil)
        precondition(ModifierBridge.audioMixerEnvValue(for: "Rance10", defaults: mixerDefaults) == nil)

        // Live upscaling hot-reload for System 4 (JSON override) & System 3.5 (env + reload)
        let upscaleSuiteName = "AliceHubUpscaleReloadCheck-\(UUID().uuidString)"
        let upscaleDefaults = UserDefaults(suiteName: upscaleSuiteName)!
        defer {
            upscaleDefaults.removePersistentDomain(forName: upscaleSuiteName)
            for key in GameUpscaling.Mode.allEnvironmentKeys { unsetenv(key) }
        }
        let customAnime4k = GameUpscaling.Config(
            mode: .anime4k,
            strength: 130,
            deblur: 50,
            edgeThreshold: 20,
            softness: 10,
            antiRinging: true,
            vibrance: 15,
            gammaPercent: 105,
            minScalePercent: 115
        )
        GameUpscaling.save(customAnime4k, for: scaleGame4, defaults: upscaleDefaults)
        sys4UpscalerJSONCalls.removeAll()
        ModifierBridge.reloadUpscaler(for: scaleGame4, engine: .system4, defaults: upscaleDefaults)
        precondition(sys4UpscalerJSONCalls.count == 1)
        let parsedUp4 = ModifierBridge.parse(sys4UpscalerJSONCalls[0])
        precondition(parsedUp4["mode"] as? String == "anime4k")
        precondition(ModifierBridge.integer(parsedUp4["strength"]) == 130)
        precondition(ModifierBridge.integer(parsedUp4["deblur"]) == 50)
        precondition(ModifierBridge.integer(parsedUp4["edgeThreshold"]) == 20)
        precondition(ModifierBridge.integer(parsedUp4["softness"]) == 10)
        precondition(ModifierBridge.integer(parsedUp4["antiRing"]) == 1)
        precondition(ModifierBridge.integer(parsedUp4["vibrance"]) == 15)
        precondition(ModifierBridge.integer(parsedUp4["gamma"]) == 105)
        precondition(ModifierBridge.integer(parsedUp4["minScale"]) == 115)
        precondition(getenv(GameUpscaling.Mode.environmentKey).map { String(cString: $0) } == "anime4k")

        GameUpscaling.save(.standard, for: scaleGame4, defaults: upscaleDefaults)
        ModifierBridge.reloadUpscaler(for: scaleGame4, engine: .system4, defaults: upscaleDefaults)
        precondition(sys4UpscalerJSONCalls.count == 2)
        precondition(ModifierBridge.parse(sys4UpscalerJSONCalls[1])["mode"] as? String == "default")
        precondition(getenv(GameUpscaling.Mode.environmentKey).map { String(cString: $0) } == "default")

        GameUpscaling.save(.defaults(for: .xbrz), for: scaleGame35, defaults: upscaleDefaults)
        let s35ReloadBefore = sys35UpscalerReloadCount
        ModifierBridge.reloadUpscaler(for: scaleGame35, engine: .system35, defaults: upscaleDefaults)
        precondition(sys35UpscalerReloadCount == s35ReloadBefore + 1)
        precondition(getenv(GameUpscaling.Mode.environmentKey).map { String(cString: $0) } == "xbrz")
        ModifierBridge.reloadUpscaler(for: scaleGame35, engine: .system3, defaults: upscaleDefaults)
        precondition(sys35UpscalerReloadCount == s35ReloadBefore + 1)

        ModifierBridge.clearDisplayScaleGame()
        precondition(ModifierBridge.displayScaleGame == nil && ModifierBridge.displayScaleEngine == nil)
        ModifierBridge.applyDisplayScale(for: scaleGame35, preview: (.font, 110))
        precondition(sys35FontScale == 160)

        // Clean screenshot helpers, naming, native engine dispatch, and floating overlay preferences
        precondition(ModifierBridge.screenshotFileExtension(for: .system4) == "png")
        precondition(ModifierBridge.screenshotFileExtension(for: .system35) == "png")
        precondition(ModifierBridge.screenshotFileExtension(for: .system3) == "png")
        precondition(ModifierBridge.sanitizeScreenshotTitle("  Rance X: Final / Part*1  ") == "Rance_X_Final_Part_1")
        precondition(ModifierBridge.sanitizeScreenshotTitle("   ///   ") == "Game")
        precondition(ModifierBridge.sanitizeScreenshotTitle("兰斯10") == "兰斯10")
        let fixedDate = Date(timeIntervalSince1970: 1_700_000_000.123)
        let name4 = ModifierBridge.makeScreenshotFileName(engine: .system4, gameTitle: "Rance 10", date: fixedDate)
        let name35 = ModifierBridge.makeScreenshotFileName(engine: .system35, gameTitle: "Kichikuou", date: fixedDate)
        let name3 = ModifierBridge.makeScreenshotFileName(engine: .system3, gameTitle: "Rance 4.1", date: fixedDate)
        precondition(name4.hasPrefix("AliceHub_Rance_10_") && name4.hasSuffix(".png"))
        precondition(name35.hasPrefix("AliceHub_Kichikuou_") && name35.hasSuffix(".png"))
        precondition(name3.hasPrefix("AliceHub_Rance_4.1_") && name3.hasSuffix(".png"))

        let parsedShotOk = CleanScreenshotResult.parse("{\"ok\":true,\"path\":\"/tmp/a.png\"}")
        precondition(parsedShotOk.ok && parsedShotOk.path == "/tmp/a.png" && parsedShotOk.fileName == "a.png" && parsedShotOk.error == nil)
        let parsedShotFail = CleanScreenshotResult.parse("{\"ok\":false,\"error\":\"busy\"}")
        precondition(!parsedShotFail.ok && parsedShotFail.path == nil && parsedShotFail.error == "busy")

        let shotDir = root.appendingPathComponent("CleanScreenshots", isDirectory: true)
        var savedCallbacks: [String] = []
        ModifierBridge.onCleanScreenshotSaved = { savedCallbacks.append($0) }
        defer { ModifierBridge.onCleanScreenshotSaved = nil }

        let shot4 = await ModifierBridge.captureCleanScreenshotAsync(engine: .system4, gameTitle: "Rance 10", directory: shotDir)
        precondition(shot4.ok && shot4.error == nil && shot4.fileName?.hasSuffix(".png") == true)
        let shot35 = await ModifierBridge.captureCleanScreenshotAsync(engine: .system35, gameTitle: "Kichikuou", directory: shotDir)
        precondition(shot35.ok && shot35.error == nil && shot35.fileName?.hasSuffix(".png") == true)
        let shot3 = await ModifierBridge.captureCleanScreenshotAsync(engine: .system3, gameTitle: "Rance 4.1", directory: shotDir)
        precondition(shot3.ok && shot3.error == nil && shot3.fileName?.hasSuffix(".png") == true)
        precondition(screenshotCalls.map(\.engine) == ["system4", "system35", "system3"])
        precondition(FileManager.default.fileExists(atPath: shotDir.path))
        precondition(savedCallbacks.count == 3)

        screenshotShouldFail = true
        let failedShot4 = await ModifierBridge.captureCleanScreenshotAsync(engine: .system4, gameTitle: "Rance 10", directory: shotDir)
        precondition(!failedShot4.ok && failedShot4.error == "timeout")
        let failedShot35 = ModifierBridge.captureCleanScreenshot(engine: .system35, gameTitle: "Kichikuou", directory: shotDir)
        precondition(!failedShot35.ok && failedShot35.error == "capture_failed")
        let failedShot3 = ModifierBridge.captureCleanScreenshot(engine: .system3, gameTitle: "Rance 4.1", directory: shotDir)
        precondition(!failedShot3.ok && failedShot3.error == "capture_failed")
        screenshotShouldFail = false

        let prefSuiteName = "AliceHubScreenshotPrefCheck-\(UUID().uuidString)"
        let prefDefaults = UserDefaults(suiteName: prefSuiteName)!
        defer { prefDefaults.removePersistentDomain(forName: prefSuiteName) }
        precondition(!ModifierBridge.isScreenshotOverlayEnabled(defaults: prefDefaults))
        precondition(ModifierBridge.screenshotOverlayPosition(defaults: prefDefaults) == nil)
        ModifierBridge.setScreenshotOverlayEnabled(true, defaults: prefDefaults)
        precondition(ModifierBridge.isScreenshotOverlayEnabled(defaults: prefDefaults))
        ModifierBridge.saveScreenshotOverlayPosition(x: -0.5, y: 1.8, defaults: prefDefaults)
        let clampedPos = ModifierBridge.screenshotOverlayPosition(defaults: prefDefaults)
        precondition(clampedPos?.x == 0.0 && clampedPos?.y == 1.0)
        ModifierBridge.saveScreenshotOverlayPosition(x: 0.25, y: 0.75, defaults: prefDefaults)
        let exactPos = ModifierBridge.screenshotOverlayPosition(defaults: prefDefaults)
        precondition(exactPos?.x == 0.25 && exactPos?.y == 0.75)

        print("ModifierChecks passed")
    }
}
