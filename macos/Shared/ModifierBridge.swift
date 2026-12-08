// Adapted from ios/App/ModifierBridge.swift by macos/Scripts/port-pages.py
import Foundation
import CoreFoundation
enum ModifierBridge {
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
