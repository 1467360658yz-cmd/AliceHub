import Foundation
import CryptoKit

func SDL_SetMainReady() {}
func alicehub_ios_begin_game() {}
func alicehub_ios_finish_audio_shutdown() -> Bool { true }
func alicehub_ios_end_game() {}
func input_set_long_press_ctrl(_ enabled: Bool) {}
enum RuntimeGamepad { static func prepare(for game: String, engine: GameEngine) {} }
enum ModifierEngine: String, Equatable {
    case system4, system35, system3
}
enum ModifierBridge {
    static func beginSession(gameID: String, engine: String) {}
    static func endSession() {}
    static func prepareForLaunch(gameID: String) {}
    static func setDisplayScaleGame(_ gameID: String, engine: ModifierEngine = .system4) {}
    static func clearDisplayScaleGame() {}
    static func setGameSpeed(_ speed: Int, system35: Bool) {}
    static func setCtrlSkip(_ enabled: Bool, system35: Bool) {}
}
func xsystem35_set_font_scale(_ font_pct: Int32) {}
enum SaveSyncSession {
    static func begin(game: String, ready: @escaping () -> Void) {}
    static func end() {}
}
func system3_main(_ argc: Int32, _ argv: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>?) -> Int32 { fatalError() }
func xsystem4_main(_ argc: Int32, _ argv: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>?) -> Int32 { fatalError() }
func xsystem35_main(_ argc: Int32, _ argv: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>?) -> Int32 { fatalError() }

@main
struct OnlineGameChecks {
    static func check(_ condition: @autoclosure () throws -> Bool) rethrows {
        let passed = try condition()
        precondition(passed)
    }

    static func main() async throws {
        let files = FileManager.default
        let root = URL(fileURLWithPath: CommandLine.arguments[1])
        let resources = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("App", isDirectory: true)
        let bundle = Bundle(url: resources)!
        precondition(OnlineGame.matchesChineseBadge("chinese", hasChinese: true, in: .english, bundle: bundle))
        precondition(!OnlineGame.matchesChineseBadge("Chinese", hasChinese: false, in: .english, bundle: bundle))
        precondition(OnlineGame.matchesChineseBadge("No Chinese", hasChinese: false, in: .english, bundle: bundle))
        precondition(!OnlineGame.matchesChineseBadge("No Chinese", hasChinese: true, in: .english, bundle: bundle))
        precondition(OnlineGame.matchesChineseBadge("中国語なし", hasChinese: false, in: .japanese, bundle: bundle))
        precondition(OnlineGame.matchesChineseBadge("熟肉", hasChinese: true, in: .english, bundle: bundle))
        let ambivalenz = OnlineGame.all.first { $0.id == "ambivalenz" }!
        precondition(ambivalenz.displayTitle(in: .english, bundle: bundle) == "AmbivalenZ -Niritsu Haihan-")
        precondition(ambivalenz.displayTitle(in: .japanese, bundle: bundle) == "AmbivalenZ -二律背反-")
        let installedDirectory = root.appendingPathComponent(ambivalenz.directory)
        try files.createDirectory(at: installedDirectory, withIntermediateDirectories: true)
        let installedAmbivalenz = Game(url: installedDirectory)
        precondition(OnlineGame.displayTitle(for: installedAmbivalenz, in: .english, bundle: bundle) == "AmbivalenZ -Niritsu Haihan-")
        let customDirectory = root.appendingPathComponent("My AmbivalenZ Folder")
        try files.createDirectory(at: customDirectory, withIntermediateDirectories: true)
        let custom = Game(url: customDirectory)
        precondition(custom.artworkKey == "ambivalenz")
        precondition(OnlineGame.displayTitle(for: custom, in: .english, bundle: bundle) == custom.resolvedDisplayName)
        print("Localized catalog titles, custom names, and exact language-badge searches passed")
        let base = URL(string: CommandLine.arguments[2])!
        let manifestData = try Data(contentsOf: root.appendingPathComponent("manifest.json"))
        let manifest = try OnlineGameManifest.parse(manifestData)
        let fetched = try await OnlineGameManifest.fetch(from: base)
        precondition(fetched.totalBytes == manifest.totalBytes && fetched.files.count == 6)
        let retried = try await OnlineGameManifest.fetch(from: base.appendingPathComponent("flaky"))
        precondition(retried.totalBytes == manifest.totalBytes && retried.files.count == 6)
        let original = try JSONSerialization.jsonObject(with: manifestData) as! [String: Any]
        let entry = (original["files"] as! [[String: Any]])[0]
        func rejects(_ changed: [String: Any]) throws {
            do {
                _ = try OnlineGameManifest.parse(JSONSerialization.data(withJSONObject: changed))
                preconditionFailure("Unsafe manifest accepted: \(changed)")
            } catch is DecodingError {} catch is ModError {}
        }
        for path in ["../escape", "/escape", "a\\b", "C:/escape", "a//b", "a/./b", "a/../b", "a\u{0}b"] {
            var changed = original, badEntry = entry; badEntry["path"] = path; changed["files"] = [badEntry]
            try rejects(changed)
        }
        for value in ["../escape", ".hidden", "a/b", "C:foo"] {
            var changed = original; changed["baseName"] = value; try rejects(changed)
        }
        for (key, value) in [("key", "../escape" as Any), ("size", -1), ("sha256", "bad")] {
            var changed = original, badEntry = entry; badEntry[key] = value; changed["files"] = [badEntry]
            try rejects(changed)
        }
        for names in [["Data.AIN", "data.ain"], ["data", "data/file"], ["é.ain", "e\u{301}.ain"]] {
            var changed = original
            changed["files"] = names.map { path -> [String: Any] in var result = entry; result["path"] = path; return result }
            try rejects(changed)
        }
        var overflow = original, huge = entry
        huge["size"] = Int64.max; overflow["files"] = [huge, entry]; try rejects(overflow)
        var empty = original; empty["files"] = []; try rejects(empty)
        precondition(OnlineGame.all.count == 173 && Set(OnlineGame.all.map(\.id)).count == 173)
        let chineseIds = Set(OnlineGame.all.filter(\.hasChinese).map(\.id))
        precondition(chineseIds.count == 54)
        for cnId in ["rance10", "dohnadohna", "evenicle", "evenicle2", "sengokurance", "rance01", "rance09", "escalayerreboot", "galzoo", "ixseal", "haruka", "tsumashibori", "tsumamigui", "tsumamigui2", "tsumamigui3", "darcrows", "sanbiki", "pascha3", "bladebriders", "haniwapetit", "fukei"] {
            precondition(chineseIds.contains(cnId), "Expected Chinese: \(cnId)")
        }
        for rawId in ["escalayer", "toushin1", "toushin2", "paschacpp", "mamatoto", "mamorigami", "dalkgaiden", "dorapeko", "vanishpalm", "yakata456", "ayumilive", "carol", "selfgame", "momoiroguardian", "rance1classic", "rance2classic", "rance3classic", "dpssgfahren", "dpssgkatei", "dpssgnobunaga", "dpssg2antique", "dpssg2ikenai", "dpssg2akai", "dpssg3rabbit", "dpssg3shinkon", "dpssg3sotsugyou", "bunkasai", "ningyo"] {
            precondition(!chineseIds.contains(rawId), "Expected raw: \(rawId)")
        }
        let rance1ClassicEntry = OnlineGame.all.first { $0.id == "rance1classic" }!
        precondition(rance1ClassicEntry.matchesSearch("Rance I") && rance1ClassicEntry.matchesSearch("光を求めて"))
        let dpsSgFahrenEntry = OnlineGame.all.first { $0.id == "dpssgfahren" }!
        precondition(dpsSgFahrenEntry.matchesSearch("Fahren Fliegen") && dpsSgFahrenEntry.matchesSearch("飞翔的梦"))
        let defaultOrdered = OnlineGame.defaultSorted(OnlineGame.all)
        precondition(defaultOrdered.count == OnlineGame.all.count)
        precondition(defaultOrdered.prefix(chineseIds.count).allSatisfy(\.hasChinese))
        precondition(defaultOrdered.dropFirst(chineseIds.count).allSatisfy { !$0.hasChinese })
        precondition(defaultOrdered.prefix(chineseIds.count).map(\.id) == OnlineGame.all.filter(\.hasChinese).map(\.id))
        precondition(defaultOrdered.dropFirst(chineseIds.count).map(\.id) == OnlineGame.all.filter { !$0.hasChinese }.map(\.id))
        let cnMarkerDir = root.appendingPathComponent("custom-cn-markers")
        try files.createDirectory(at: cnMarkerDir, withIntermediateDirectories: true)
        precondition(!OnlineGame.hasLocalChineseMarkers(in: cnMarkerDir))
        try Data().write(to: cnMarkerDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: cnMarkerDir.appendingPathComponent("Custom_cn.afa"))
        precondition(OnlineGame.hasLocalChineseMarkers(in: cnMarkerDir))
        precondition(OnlineGame.hasChinese(for: Game(url: cnMarkerDir)))
        let rawHarukaDir = root.appendingPathComponent("Haruka")
        try files.createDirectory(at: rawHarukaDir, withIntermediateDirectories: true)
        precondition(!OnlineGame.hasChinese(for: Game(url: rawHarukaDir)))
        try Data("GameName = \"Beat Blades Haruka\"\n".utf8).write(to: rawHarukaDir.appendingPathComponent("System40.ini"))
        try Data(count: 2759127).write(to: rawHarukaDir.appendingPathComponent("Haruka.ain"))
        let rawHaruka = Game(url: rawHarukaDir)
        precondition(rawHaruka.artworkKey == "haruka" && !OnlineGame.hasChinese(for: rawHaruka))
        let jpHarukaDir = root.appendingPathComponent("HarukaJP")
        try files.createDirectory(at: jpHarukaDir, withIntermediateDirectories: true)
        try Data().write(to: jpHarukaDir.appendingPathComponent("System40.ini"))
        try Data().write(to: jpHarukaDir.appendingPathComponent("超昂閃忍ハルカ.ain"))
        let jpHaruka = Game(url: jpHarukaDir)
        precondition(jpHaruka.artworkKey == "haruka" && !OnlineGame.hasChinese(for: jpHaruka))
        try Data("{}".utf8).write(to: jpHarukaDir.appendingPathComponent("uif_config.json"))
        precondition(OnlineGame.hasLocalChineseMarkers(in: jpHarukaDir))
        precondition(OnlineGame.hasChinese(for: Game(url: jpHarukaDir)))
        try Data().write(to: rawHarukaDir.appendingPathComponent("AliceCN.ain"))
        precondition(OnlineGame.hasLocalChineseMarkers(in: rawHarukaDir))
        precondition(OnlineGame.hasChinese(for: Game(url: rawHarukaDir)))
        let uifMarkerDir = root.appendingPathComponent("custom-uif-cn")
        try files.createDirectory(at: uifMarkerDir, withIntermediateDirectories: true)
        try Data().write(to: uifMarkerDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: uifMarkerDir.appendingPathComponent("burebura.ain"))
        try Data().write(to: uifMarkerDir.appendingPathComponent("uif_config.json"))
        let uifGame = Game(url: uifMarkerDir)
        precondition(uifGame.artworkKey == "bladebriders" && uifGame.hasLocalChineseMarkers)
        precondition(OnlineGame.hasChinese(for: uifGame))
        let nsPicMarkerDir = root.appendingPathComponent("custom-nspic-cn")
        try files.createDirectory(at: nsPicMarkerDir.appendingPathComponent("NSPic"), withIntermediateDirectories: true)
        try Data().write(to: nsPicMarkerDir.appendingPathComponent("System40.ini"))
        try Data().write(to: nsPicMarkerDir.appendingPathComponent("CustomGame.ain"))
        try Data().write(to: nsPicMarkerDir.appendingPathComponent("NSPic/cg10001.QNT"))
        precondition(OnlineGame.hasLocalChineseMarkers(in: nsPicMarkerDir))
        let nsPicGame = Game(url: nsPicMarkerDir)
        precondition(nsPicGame.hasLocalChineseMarkers && OnlineGame.hasChinese(for: nsPicGame))
        let haniwaDir = root.appendingPathComponent("HaniwaPetit")
        try files.createDirectory(at: haniwaDir, withIntermediateDirectories: true)
        try Data().write(to: haniwaDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: haniwaDir.appendingPathComponent("ハニワ闇開発室ぷち.ain"))
        let haniwaGame = Game(url: haniwaDir)
        precondition(haniwaGame.artworkKey == "haniwapetit" && OnlineGame.hasChinese(for: haniwaGame))
        let ayumiLiveDir = root.appendingPathComponent("AyumiLiveTest")
        try files.createDirectory(at: ayumiLiveDir, withIntermediateDirectories: true)
        try Data().write(to: ayumiLiveDir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: ayumiLiveDir.appendingPathComponent("ACG3.DAT"))
        let ayumiLiveGame = Game(url: ayumiLiveDir)
        precondition(ayumiLiveGame.engine == .legacySystem3 && ayumiLiveGame.artworkKey == "ayumilive")
        precondition(!OnlineGame.hasChinese(for: ayumiLiveGame))
        let rawCustomDir = root.appendingPathComponent("custom-raw-game")
        try files.createDirectory(at: rawCustomDir, withIntermediateDirectories: true)
        try Data().write(to: rawCustomDir.appendingPathComponent("System40.ini"))
        try Data().write(to: rawCustomDir.appendingPathComponent("CustomGame.ain"))
        try Data("guide".utf8).write(to: rawCustomDir.appendingPathComponent("中文说明.txt"))
        try Data("guide".utf8).write(to: rawCustomDir.appendingPathComponent("汉化指南.md"))
        precondition(!OnlineGame.hasLocalChineseMarkers(in: rawCustomDir))
        precondition(!OnlineGame.hasChinese(for: Game(url: rawCustomDir)))
        let engRance41Dir = root.appendingPathComponent("rance41-eng")
        try files.createDirectory(at: engRance41Dir, withIntermediateDirectories: true)
        try Data().write(to: engRance41Dir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: engRance41Dir.appendingPathComponent("ACG.DAT"))
        try Data("[config]\ngame = rance41_eng\n".utf8).write(to: engRance41Dir.appendingPathComponent("system3.ini"))
        let engRance41 = Game(url: engRance41Dir)
        precondition(engRance41.artworkKey == "rance41" && engRance41.hasExplicitNonChineseEdition)
        precondition(!OnlineGame.hasChinese(for: engRance41))
        let cnRance41Dir = root.appendingPathComponent("rance41-cn")
        try files.createDirectory(at: cnRance41Dir, withIntermediateDirectories: true)
        try Data().write(to: cnRance41Dir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: cnRance41Dir.appendingPathComponent("ACG.DAT"))
        try Data().write(to: cnRance41Dir.appendingPathComponent("simhei.ttf"))
        try Data("[config]\ngame = rance41\nfontfile = simhei.ttf\n".utf8).write(to: cnRance41Dir.appendingPathComponent("system3.ini"))
        let cnRance41 = Game(url: cnRance41Dir)
        precondition(cnRance41.artworkKey == "rance41" && !cnRance41.hasExplicitNonChineseEdition)
        precondition(OnlineGame.hasChinese(for: cnRance41))

        // Multilingual encoding, Traditional Chinese preservation, English catalog & badge checks
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x52, 0x61, 0x6E, 0x63, 0x65, 0x92, 0x73, 0x20, 0x51, 0x75, 0x65, 0x73, 0x74, 0x2E, 0x74, 0x78, 0x74])) == "Rance\u{2019}s Quest.txt")
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x43, 0x61, 0x66, 0xE9, 0x2E, 0x74, 0x78, 0x74])) == "Caf\u{00E9}.txt")
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x47, 0x72, 0x6F, 0xDF, 0x65, 0x20, 0x53, 0x74, 0x72, 0x61, 0xDF, 0x65, 0x2E, 0x74, 0x78, 0x74])) == "Gro\u{00DF}e Stra\u{00DF}e.txt")
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x92, 0x6E, 0x2E, 0x61, 0x69, 0x6E]), preferGbkOnTie: false) == "地.ain")
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x4D, 0x61, 0x70, 0x92, 0x6E, 0x2E, 0x61, 0x69, 0x6E]), preferGbkOnTie: false) == "Map地.ain")
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x4D, 0x61, 0x70, 0xE9, 0x41, 0x2E, 0x61, 0x69, 0x6E]), preferGbkOnTie: false) == "Map顴.ain")
        precondition(ArchiveExtractor.decodeBestCjkText(Data([0x49, 0x92, 0x6D, 0x20, 0x52, 0x65, 0x61, 0x64, 0x79, 0x2E, 0x74, 0x78, 0x74]), preferGbkOnTie: false) == "I\u{2019}m Ready.txt")

        // Multi-disc bare .ain folder import merges sibling disc assets
        let bareDiscBundle = root.appendingPathComponent("BareDiscBundle")
        let bareDisc1 = bareDiscBundle.appendingPathComponent("Disc 1")
        let bareDisc2 = bareDiscBundle.appendingPathComponent("Disc 2")
        let bareStaged = root.appendingPathComponent("BareDiscStaged")
        try files.createDirectory(at: bareDisc1, withIntermediateDirectories: true)
        try files.createDirectory(at: bareDisc2, withIntermediateDirectories: true)
        try Data("code".utf8).write(to: bareDisc1.appendingPathComponent("Demo.ain"))
        try Data("cg".utf8).write(to: bareDisc1.appendingPathComponent("DemoCG.afa"))
        try Data("code".utf8).write(to: bareDisc2.appendingPathComponent("Demo.ain"))
        try Data("wa".utf8).write(to: bareDisc2.appendingPathComponent("DemoWA.afa"))
        try LocalGameImport.stageFolder(bareDiscBundle, to: bareStaged)
        precondition(files.fileExists(atPath: bareStaged.appendingPathComponent("DemoCG.afa").path))
        precondition(files.fileExists(atPath: bareStaged.appendingPathComponent("DemoWA.afa").path))

        // Patch folder with bare .ain must NOT displace complete game folder with INI + assets
        let bundleRoot = root.appendingPathComponent("BundleWithPatch")
        let patchDir = bundleRoot.appendingPathComponent("English Patch")
        let fullGameDir = bundleRoot.appendingPathComponent("Game")
        let stagedOut = root.appendingPathComponent("StagedFromBundle")
        try files.createDirectory(at: patchDir, withIntermediateDirectories: true)
        try files.createDirectory(at: fullGameDir, withIntermediateDirectories: true)
        try Data("patch".utf8).write(to: patchDir.appendingPathComponent("Demo_EN.ain"))
        try Data("CodeName = \"Demo.ain\"\n".utf8).write(to: fullGameDir.appendingPathComponent("AliceStart.ini"))
        try Data("base".utf8).write(to: fullGameDir.appendingPathComponent("Demo.ain"))
        try Data("cg".utf8).write(to: fullGameDir.appendingPathComponent("DemoCG.afa"))
        try LocalGameImport.stageFolder(bundleRoot, to: stagedOut)
        precondition(files.fileExists(atPath: stagedOut.appendingPathComponent("AliceStart.ini").path))
        precondition(files.fileExists(atPath: stagedOut.appendingPathComponent("DemoCG.afa").path))
        for tcName in ["媽媽.ain", "對戰.ini", "實戰.ini", "搖桿.txt", "寶劍.ain", "兩張.ain"] {
            precondition(ArchiveExtractor.repairSjisAsGbkMojibake(tcName) == tcName, "Corrupted TC filename: \(tcName)")
        }
        precondition(ArchiveExtractor.repairSjisAsGbkMojibake("愴崙儔儞僗.ain") == "戦国ランス.ain")
        precondition(!LocalGameImport.skip(".xsys4rc"))
        precondition(GameLibrary.hasLocalChineseMarkers(fileNames: ["Game_cht.ain"]))

        let mgRance6Dir = root.appendingPathComponent("RanceVI_EN")
        try files.createDirectory(at: mgRance6Dir, withIntermediateDirectories: true)
        try Data("codename = RanceVI.ain ; comment\nGameName = \"Rance VI - The Collapse of Zeth\"\n".utf8).write(to: mgRance6Dir.appendingPathComponent("System40.ini"))
        try Data("stub".utf8).write(to: mgRance6Dir.appendingPathComponent("RanceVI.ain"))
        let mgRance6 = Game(url: mgRance6Dir)
        precondition(mgRance6.engine == .system4 && mgRance6.artworkKey == "rance06")
        precondition(mgRance6.hasExplicitNonChineseEdition && !OnlineGame.hasChinese(for: mgRance6))

        let unrelatedRebootDir = root.appendingPathComponent("MyGameReboot")
        try files.createDirectory(at: unrelatedRebootDir, withIntermediateDirectories: true)
        try Data("CodeName = \"MyGame.ain\"\n".utf8).write(to: unrelatedRebootDir.appendingPathComponent("System40.ini"))
        try Data("stub".utf8).write(to: unrelatedRebootDir.appendingPathComponent("MyGame.ain"))
        precondition(Game(url: unrelatedRebootDir).artworkKey == nil)

        let vampEngDir = root.appendingPathComponent("LittleVampireEN")
        try files.createDirectory(at: vampEngDir, withIntermediateDirectories: true)
        try Data().write(to: vampEngDir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: vampEngDir.appendingPathComponent("ACG.DAT"))
        try Data("\u{FEFF}game = little_vampire_eng ; English patch\n".utf8).write(to: vampEngDir.appendingPathComponent("system3.ini"))
        let vampEng = Game(url: vampEngDir)
        precondition(vampEng.engine == .legacySystem3 && vampEng.artworkKey == "littlevampire")
        precondition(vampEng.hasExplicitNonChineseEdition && !OnlineGame.hasChinese(for: vampEng))

        let ixsealJpDir = root.appendingPathComponent("超昂神騎エクシール")
        try files.createDirectory(at: ixsealJpDir, withIntermediateDirectories: true)
        try Data("codename = 超昂神騎エクシール.ain\n".utf8).write(to: ixsealJpDir.appendingPathComponent("CustomLaunch.ini"))
        try Data("stub".utf8).write(to: ixsealJpDir.appendingPathComponent("超昂神騎エクシール.ain"))
        let ixsealJp = Game(url: ixsealJpDir)
        precondition(ixsealJp.engine == .system4 && ixsealJp.artworkKey == "ixseal")
        let installed = [engRance41, cnRance41, Game(url: rawCustomDir)]
        let entries = LibraryEntry.build(games: installed, sort: .catalog, includeOnline: true)
        let localEntries = LibraryEntry.build(games: installed, sort: .catalog, includeOnline: false)
        precondition(localEntries.map(\.id) == ["catalog:rance41", "local:custom-raw-game"])
        precondition(localEntries.first?.installations == [cnRance41, engRance41])
        precondition(LibraryEntry.build(games: [], sort: .catalog, includeOnline: false).isEmpty)
        precondition(entries.count == OnlineGame.all.count + 1)
        precondition(entries.prefix(3).map(\.id) == ["catalog:rance41", "local:custom-raw-game", "catalog:rance10"])
        let uninstalledEntries = Array(entries.dropFirst(2))
        let uninstalledCnCount = uninstalledEntries.filter(\.hasChinese).count
        precondition(uninstalledEntries.prefix(uninstalledCnCount).allSatisfy(\.hasChinese))
        precondition(uninstalledEntries.dropFirst(uninstalledCnCount).allSatisfy { !$0.hasChinese })
        let customInstalledEntries = LibraryEntry.build(games: [Game(url: rawCustomDir), Game(url: cnMarkerDir)],
                                                        sort: .catalog, includeOnline: false)
        precondition(customInstalledEntries.map(\.id) == ["local:\(cnMarkerDir.lastPathComponent)", "local:\(rawCustomDir.lastPathComponent)"])
        let rance41 = entries[0]
        precondition(rance41.installations.map(\.id) == [cnRance41.id, engRance41.id])
        precondition(rance41.matches(engRance41.name) && rance41.matches(rance41.title))
        precondition(rance41.matches("熟肉") && rance41.matches("生肉"))
        precondition(!rance41.matches("熟肉", includeChineseBadge: false) &&
                     !rance41.matches("生肉", includeChineseBadge: false))
        precondition(rance41.matches(rance41.title, includeChineseBadge: false))
        let uninstalledRance10 = entries[2]
        precondition(uninstalledRance10.primary == nil && uninstalledRance10.matches("熟肉") &&
                     !uninstalledRance10.matches("生肉"))
        precondition(uninstalledRance10.displayTitle(in: .english, bundle: bundle) == "Rance 10: Showdown")
        precondition(uninstalledRance10.matches("Showdown", language: .english, bundle: bundle))
        precondition(rance41.matches("No Chinese", language: .english, bundle: bundle))
        precondition(!rance41.matches("No Chinese", language: .english, includeChineseBadge: false, bundle: bundle))
        precondition(LibraryEntry.installation(in: rance41.installations, selectedID: engRance41.id) == engRance41)
        precondition(LibraryEntry.installation(in: rance41.matchingInstallations(in: [cnRance41]), selectedID: engRance41.id) == cnRance41)
        precondition(rance41.matchingInstallations(in: []).isEmpty)
        let rating = LibraryEntry.build(games: installed, sort: .rating, includeOnline: true)
        precondition(rating.prefix(3).map(\.id) == entries.prefix(3).map(\.id))
        precondition(rating.last(where: { $0.catalog?.id == "rance03" }).map { $0.primary == nil } == true)
        precondition(rating.firstIndex { $0.catalog?.id == "rance03" }! < rating.firstIndex { $0.catalog?.id == "rance02" }!)
        let release = LibraryEntry.build(games: installed, sort: .releaseDate, includeOnline: true)
        precondition(release.prefix(2).map(\.id) == entries.prefix(2).map(\.id))
        precondition(release.firstIndex { $0.catalog?.id == "dohnadohna" }! < release.firstIndex { $0.catalog?.id == "rance10" }!)
        let names = LibraryEntry.build(games: installed, sort: .name, includeOnline: true, locale: Locale(identifier: "en"))
        precondition(zip(names.dropFirst(2), names.dropFirst(3)).allSatisfy {
            $0.title.compare($1.title, options: .caseInsensitive, locale: Locale(identifier: "en")) != .orderedDescending
        })

        let icon32 = root.appendingPathComponent("icon32.exe")
        let icon64 = root.appendingPathComponent("icon64.exe")
        let ico = GameExecutableIcon.extract(from: icon32)
        precondition(ico?.prefix(6) == Data([0, 0, 1, 0, 1, 0]))
        precondition(GameExecutableIcon.extract(from: icon64) == ico)
        let helper = rawCustomDir.appendingPathComponent("OpenSaveFolder.exe")
        try files.copyItem(at: icon32, to: helper)
        let scansBeforeNegative = GameExecutableIcon.directoryScanCount
        precondition(GameExecutableIcon.image(in: rawCustomDir) == nil)
        precondition(GameExecutableIcon.directoryScanCount == scansBeforeNegative + 1)
        // Second lookup on unchanged iconless directory must hit negative cache without rescanning
        precondition(GameExecutableIcon.image(in: rawCustomDir) == nil)
        precondition(GameExecutableIcon.directoryScanCount == scansBeforeNegative + 1)
        // Clearing cache forces a fresh scan on next lookup
        GameExecutableIcon.clearCache()
        precondition(GameExecutableIcon.image(in: rawCustomDir) == nil)
        precondition(GameExecutableIcon.directoryScanCount == scansBeforeNegative + 2)
        let exe = rawCustomDir.appendingPathComponent("Game.exe")
        try files.copyItem(at: icon64, to: exe)
        precondition(GameExecutableIcon.image(in: rawCustomDir)?.width == 32)
        precondition(GameExecutableIcon.directoryScanCount == scansBeforeNegative + 3)
        try Data((try Data(contentsOf: icon64)).prefix(512)).write(to: exe)
        precondition(GameExecutableIcon.extract(from: exe) == nil)
        try ico?.write(to: rawCustomDir.appendingPathComponent("game.ICO"))
        precondition(GameExecutableIcon.image(in: rawCustomDir)?.height == 32)

        precondition(InstalledModInfo.metaFileName == ".mod_version.json")
        let patchedCustomDir = root.appendingPathComponent("custom-cn-patch-meta")
        try files.createDirectory(at: patchedCustomDir, withIntermediateDirectories: true)
        try Data().write(to: patchedCustomDir.appendingPathComponent("System40.ini"))
        try Data().write(to: patchedCustomDir.appendingPathComponent("CustomGame.ain"))
        try InstalledModInfo(version: "1.0", kind: "cn_patch").write(to: patchedCustomDir)
        let patchedCustom = Game(url: patchedCustomDir)
        precondition(patchedCustom.hasInstalledCnPatch && !patchedCustom.hasLocalChineseMarkers)
        precondition(OnlineGame.hasChinese(for: patchedCustom))
        let sortedInstalled = OnlineGame.defaultSortedInstalled([
            Game(url: rawCustomDir),
            Game(url: cnMarkerDir),
            engRance41,
            patchedCustom
        ])
        precondition(sortedInstalled.map(\.name) == [cnMarkerDir.lastPathComponent, patchedCustomDir.lastPathComponent, rawCustomDir.lastPathComponent, engRance41Dir.lastPathComponent])
        let invalidPatchDir = root.appendingPathComponent("custom-cn-patch-empty-ver")
        try files.createDirectory(at: invalidPatchDir, withIntermediateDirectories: true)
        try Data().write(to: invalidPatchDir.appendingPathComponent("System40.ini"))
        try Data().write(to: invalidPatchDir.appendingPathComponent("CustomGame.ain"))
        try InstalledModInfo(version: "", kind: "cn_patch").write(to: invalidPatchDir)
        precondition(!Game(url: invalidPatchDir).hasInstalledCnPatch)
        precondition(!OnlineGame.hasChinese(for: Game(url: invalidPatchDir)))
        precondition(OnlineGame.all.contains { $0.id == "maman" && $0.directory == "Maman" })
        precondition(OnlineGame.all.contains { $0.id == "eveniclerance" && $0.directory == "EvenicleRance" })
        precondition(OnlineGame.all.contains { $0.id == "haharanman" && $0.directory == "Haharanman" })
        precondition(OnlineGame.all.contains { $0.id == "tsumamigui2" && $0.directory == "Tsumamigui2" })
        precondition(OnlineGame.all.contains { $0.id == "tsumamigui3jun" && $0.directory == "Tsumamigui3Jun" })
        precondition(OnlineGame.all.contains { $0.id == "tsumamigui3ntr" && $0.directory == "Tsumamigui3Ntr" })
        precondition(OnlineGame.all.contains { $0.id == "diabolique" && $0.directory == "DiaboLiQuE" })
        precondition(OnlineGame.all.contains { $0.id == "gakuenking" && $0.directory == "GakuenKING" })
        precondition(OnlineGame.all.contains { $0.id == "gakuenkingex" && $0.directory == "GakuenKINGEx" })
        precondition(OnlineGame.all.contains { $0.id == "oudouyuusha" && $0.directory == "OudouYuusha" })
        precondition(OnlineGame.all.contains { $0.id == "toushin1" && $0.directory == "Toushin1" })
        precondition(OnlineGame.all.contains { $0.id == "toushin2" && $0.directory == "Toushin2" })
        precondition(OnlineGame.all.contains { $0.id == "darcrows" && $0.directory == "DARCROWS" })
        precondition(OnlineGame.all.contains { $0.id == "ikusamiko" && $0.directory == "IkusaMiko" })
        precondition(OnlineGame.all.contains { $0.id == "onlyyou" && $0.directory == "OnlyYou" })
        precondition(OnlineGame.all.contains { $0.id == "sanbiki" && $0.directory == "Sanbiki" })
        precondition(OnlineGame.all.contains { $0.id == "persiom" && $0.directory == "PERSIOM" })
        precondition(OnlineGame.all.contains { $0.id == "seeinao" && $0.directory == "SeeInAO" })
        precondition(OnlineGame.all.contains { $0.id == "hushaby" && $0.directory == "HushabyBaby" })
        precondition(OnlineGame.all.contains { $0.id == "ayumi" && $0.directory == "AyumiChan" })
        precondition(OnlineGame.all.contains { $0.id == "cielclaire" && $0.directory == "CielClaire" })
        precondition(OnlineGame.all.contains { $0.id == "nightdemon" && $0.directory == "NightDemon" })
        precondition(OnlineGame.all.contains { $0.id == "katsumi" && $0.directory == "Katsumi" })
        precondition(OnlineGame.all.contains { $0.id == "drstop" && $0.directory == "DrStop" })
        precondition(OnlineGame.all.contains { $0.id == "dpsall" && $0.directory == "DpsAll" })
        precondition(OnlineGame.all.contains { $0.id == "koredps" && $0.directory == "KoreDps" })
        precondition(OnlineGame.all.contains { $0.id == "kaerualice" && $0.directory == "KaeruAlice" })
        precondition(OnlineGame.all.contains { $0.id == "prostudentg" && $0.directory == "ProstudentG" })
        precondition(OnlineGame.all.contains { $0.id == "prostudentgood" && $0.directory == "ProstudentGood" })
        precondition(OnlineGame.all.contains { $0.id == "pastelchime" && $0.directory == "PastelChime" })
        precondition(OnlineGame.all.contains { $0.id == "pastelchime2" && $0.directory == "PastelChime2" })
        precondition(OnlineGame.all.contains { $0.id == "yakata3" && $0.directory == "Yakata3" })
        precondition(OnlineGame.all.contains { $0.id == "dalk" && $0.directory == "DALK" })
        precondition(OnlineGame.all.contains { $0.id == "ningengari" && $0.directory == "NingenGari" })
        precondition(OnlineGame.all.contains { $0.id == "paschacpp" && $0.directory == "PaschaCpp" })
        precondition(OnlineGame.all.contains { $0.id == "pascha3" && $0.directory == "Pascha3" })
        precondition(OnlineGame.all.contains { $0.id == "mamatoto" && $0.directory == "Mamatoto" })
        precondition(OnlineGame.all.contains { $0.id == "onlyyourecross" && $0.directory == "OnlyYouReCross" })
        precondition(OnlineGame.all.contains { $0.id == "mamorigami" && $0.directory == "Mamorigami" })
        precondition(OnlineGame.all.contains { $0.id == "ambivalenz" && $0.directory == "AmbivalenZ" })
        precondition(OnlineGame.all.contains { $0.id == "funnybee" && $0.directory == "FunnyBee" })
        precondition(OnlineGame.all.contains { $0.id == "toushin2sp" && $0.directory == "Toushin2Sp" })
        precondition(OnlineGame.all.contains { $0.id == "mugenhouyou" && $0.directory == "MugenHouyou" })
        precondition(OnlineGame.all.contains { $0.id == "otomesenki" && $0.directory == "OtomeSenki" })
        precondition(OnlineGame.all.contains { $0.id == "gakuenhyouryuu" && $0.directory == "GakuenHyouryuu" })
        precondition(OnlineGame.all.contains { $0.id == "maidnosusume" && $0.directory == "MaidNoSusume" })
        precondition(OnlineGame.all.contains { $0.id == "dalkgaiden" && $0.directory == "DalkGaiden" })
        precondition(OnlineGame.all.contains { $0.id == "mamanyonyo" && $0.directory == "Mamanyonyo" })
        precondition(OnlineGame.all.contains { $0.id == "majonoshokuzai" && $0.directory == "MajoNoShokuzai" })
        precondition(OnlineGame.all.contains { $0.id == "saboten" && $0.directory == "Saboten" })
        precondition(OnlineGame.all.contains { $0.id == "doublesensei" && $0.directory == "DoubleSensei" })
        precondition(OnlineGame.all.contains { $0.id == "ojousama" && $0.directory == "Ojousama" })
        precondition(OnlineGame.all.contains { $0.id == "edoranze" && $0.directory == "Edoranze" })
        precondition(OnlineGame.all.contains { $0.id == "vanish" && $0.directory == "Vanish" })
        precondition(OnlineGame.all.contains { $0.id == "hokenshitsu" && $0.directory == "Hokenshitsu" })
        precondition(OnlineGame.all.contains { $0.id == "kamunagara" && $0.directory == "Kamunagara" })
        precondition(OnlineGame.all.contains { $0.id == "erumeiflower" && $0.directory == "ErumeiFlower" })
        precondition(OnlineGame.all.contains { $0.id == "erumeiwakare" && $0.directory == "ErumeiWakare" })
        precondition(OnlineGame.all.contains { $0.id == "manana1" && $0.directory == "Manana1" })
        precondition(OnlineGame.all.contains { $0.id == "manana2" && $0.directory == "Manana2" })
        precondition(OnlineGame.all.contains { $0.id == "manana3" && $0.directory == "Manana3" })
        precondition(OnlineGame.all.contains { $0.id == "manana4" && $0.directory == "Manana4" })
        precondition(OnlineGame.all.contains { $0.id == "manana5" && $0.directory == "Manana5" })
        precondition(OnlineGame.all.contains { $0.id == "tsumasakura" && $0.directory == "TsumaSakura" })
        precondition(OnlineGame.all.contains { $0.id == "shamanssanctuary" && $0.directory == "ShamansSanctuary" })
        precondition(OnlineGame.all.contains { $0.id == "alivez" && $0.directory == "AliveZ" })
        precondition(OnlineGame.all.contains { $0.id == "dungeonsdolls" && $0.directory == "DungeonsDolls" })
        precondition(OnlineGame.all.contains { $0.id == "suzumiya" && $0.directory == "Suzumiya" })
        precondition(OnlineGame.all.contains { $0.id == "shimaima" && $0.directory == "Shimaima" })
        precondition(OnlineGame.all.contains { $0.id == "daibanchougaiden" && $0.directory == "DaibanchouGaiden" })
        precondition(OnlineGame.all.contains { $0.id == "cosplaylemon" && $0.directory == "CosplayLemon" })
        precondition(OnlineGame.all.contains { $0.id == "whiphoney" && $0.directory == "WhipHoney" })
        precondition(OnlineGame.all.contains { $0.id == "onimusu" && $0.directory == "Onimusu" })
        precondition(OnlineGame.all.contains { $0.id == "progrx" && $0.directory == "ProGrx" })
        precondition(OnlineGame.all.contains { $0.id == "dpsvern" && $0.directory == "DpsVerN" })
        precondition(OnlineGame.all.contains { $0.id == "sukiirono" && $0.directory == "Sukiirono" })
        precondition(OnlineGame.all.contains { $0.id == "girls" && $0.directory == "Girls" })
        precondition(OnlineGame.all.contains { $0.id == "debut" && $0.directory == "Debut" })
        precondition(OnlineGame.all.contains { $0.id == "harukavsesca" && $0.directory == "HarukaVsEsca" })
        precondition(OnlineGame.all.contains { $0.id == "harukaninja" && $0.directory == "HarukaNinja" })
        precondition(OnlineGame.all.contains { $0.id == "megane" && $0.directory == "Megane" })
        precondition(OnlineGame.all.contains { $0.id == "rachelsakura" && $0.directory == "RachelSakura" })
        precondition(OnlineGame.all.contains { $0.id == "sabakunika" && $0.directory == "SabakuNika" })
        precondition(OnlineGame.all.contains { $0.id == "vanishpalm" && $0.directory == "VanishPalm" })
        precondition(OnlineGame.all.contains { $0.id == "bladebriders" && $0.directory == "BladeBriders" && $0.hasChinese })
        precondition(OnlineGame.all.contains { $0.id == "dorapeko" && $0.directory == "Dorapeko" && !$0.hasChinese })
        precondition(OnlineGame.all.contains { $0.id == "haniwapetit" && $0.directory == "HaniwaPetit" && $0.hasChinese })
        precondition(OnlineGame.all.contains { $0.id == "yakata456" && $0.directory == "Yakata456" })
        precondition(OnlineGame.all.contains { $0.id == "uminiochite" && $0.directory == "UmiNiOchite" })
        precondition(OnlineGame.all.contains { $0.id == "gakuenhyouryuu2" && $0.directory == "GakuenHyouryuu2" })
        precondition(OnlineGame.all.contains { $0.id == "yousei" && $0.directory == "Yousei" })
        precondition(OnlineGame.all.contains { $0.id == "tobira" && $0.directory == "Tobira" })
        precondition(OnlineGame.all.contains { $0.id == "buroburo" && $0.directory == "Buroburo" })
        precondition(OnlineGame.all.contains { $0.id == "kudakero" && $0.directory == "Kudakero" })
        precondition(OnlineGame.all.contains { $0.id == "littlevampire" && $0.directory == "LittleVampire" })
        precondition(OnlineGame.all.contains { $0.id == "intruder" && $0.directory == "Intruder" })
        precondition(OnlineGame.all.contains { $0.id == "crescent" && $0.directory == "CrescentMoonGirl" })
        precondition(OnlineGame.all.contains { $0.id == "tengu" && $0.directory == "AbunaiTengu" })
        precondition(OnlineGame.all.contains { $0.id == "dps" && $0.directory == "DPS" })
        precondition(OnlineGame.all.contains { $0.id == "yakata1" && $0.directory == "Yakata1" })
        precondition(OnlineGame.all.contains { $0.id == "sdpstono" && $0.directory == "SuperDpsTono" })
        precondition(OnlineGame.all.contains { $0.id == "sdpskaizoku" && $0.directory == "SuperDpsKaizoku" })
        precondition(OnlineGame.all.contains { $0.id == "progomake" && $0.directory == "ProstudentGOmake" })
        precondition(OnlineGame.all.contains { $0.id == "ayumihint" && $0.directory == "AyumiHint" })
        precondition(OnlineGame.all.contains { $0.id == "ayumilive" && $0.directory == "AyumiLive" })
        precondition(OnlineGame.all.contains { $0.id == "nisenaguri" && $0.directory == "NiseNaguri" })
        precondition(OnlineGame.all.contains { $0.id == "carol" && $0.directory == "Carol" })
        precondition(OnlineGame.all.contains { $0.id == "othellot" && $0.directory == "Othellot" })
        precondition(OnlineGame.all.contains { $0.id == "masquerade" && $0.directory == "Masquerade" })
        precondition(OnlineGame.all.contains { $0.id == "dekirukana" && $0.directory == "Dekirukana" })
        precondition(OnlineGame.all.contains { $0.id == "tatakikoroshi" && $0.directory == "Tatakikoroshi" })
        precondition(OnlineGame.all.contains { $0.id == "balloonpop" && $0.directory == "BalloonPop" })
        precondition(OnlineGame.all.contains { $0.id == "hiyoko2" && $0.directory == "Hiyoko2" })
        precondition(OnlineGame.all.contains { $0.id == "selfgame" && $0.directory == "SelfGame" })
        precondition(OnlineGame.all.contains { $0.id == "momoiroguardian" && $0.directory == "MomoiroGuardian" && !$0.hasChinese })
        let momoiro = OnlineGame.all.first { $0.id == "momoiroguardian" }!
        for q in ["桃色守护者", "Momoiro Guardian", "ももいろガーディアン", "momoiroguardian", "生肉"] {
            precondition(momoiro.matchesSearch(q), "Expected Momoiro Guardian to match search query: \(q)")
        }
        precondition(!momoiro.matchesSearch("熟肉"))
        precondition(OnlineGame.all[0].baseURL.absoluteString == "https://alicehub.000.moe/rance10/")
        print("PASS: catalog, HTTP manifest, invalid paths/keys/hashes/sizes, Unicode/case duplicates, prefix collisions and overflow")

        let game = OnlineGame(id: "fixture", title: "测试游戏", directory: manifest.baseName)
        let documents = root.appendingPathComponent("Documents")
        let library = GameLibrary(documents: documents)
        let games = library.gamesDirectory
        let work = games.appendingPathComponent(".online-game-fixture")
        let cache = work.appendingPathComponent("cache")
        try files.createDirectory(at: cache, withIntermediateDirectories: true)
        let payload = try Data(contentsOf: root.appendingPathComponent("game.ain"))
        let part = cache.appendingPathComponent("mod_" + String(manifest.files[0].sha256.prefix(16)) + ".rar.part")
        try payload.prefix(64).write(to: part)
        let configPart = cache.appendingPathComponent("mod_" + String(manifest.files[1].sha256.prefix(16)) + ".rar.part")
        try Data(repeating: 0, count: Int(manifest.files[1].size)).write(to: configPart)
        let stage = work.appendingPathComponent("staging")
        try files.createDirectory(at: stage, withIntermediateDirectories: true)
        try Data("old manifest".utf8).write(to: stage.appendingPathComponent("stale.ain"))
        let installer = OnlineGameInstaller()
        var last: Int64 = 0
        var independentStorage = false, protectedCache = false
        let destination = try installer.install(game, manifest: manifest, in: games, baseURL: base) { _, done, total in
            precondition(done >= last && done <= total); last = done
            let staged = stage.appendingPathComponent("game.ain")
            if files.fileExists(atPath: staged.path) {
                let cachedAttributes = try! files.attributesOfItem(atPath: part.path)
                let stagedAttributes = try! files.attributesOfItem(atPath: staged.path)
                precondition((cachedAttributes[.systemFileNumber] as? NSNumber) != (stagedAttributes[.systemFileNumber] as? NSNumber))
                independentStorage = true
            }
            let overlap = stage.appendingPathComponent("overlap.txt")
            if (try? String(contentsOf: overlap, encoding: .utf8)) == "overlaid" {
                let cached = cache.appendingPathComponent("mod_" + String(manifest.files[2].sha256.prefix(16)) + ".rar.part")
                precondition((try? String(contentsOf: cached, encoding: .utf8)) == "original")
                protectedCache = true
            }
        }
        precondition(last == manifest.totalBytes && independentStorage && protectedCache)
        try check(try Data(contentsOf: destination.appendingPathComponent("game.ain")) == payload)
        try check(try String(contentsOf: destination.appendingPathComponent(".xsys35rc"), encoding: .utf8) == "hidden config")
        let extracted = try files.subpathsOfDirectory(atPath: destination.path)
        precondition(extracted.contains("Manual/说明.txt"), "Extracted files: \(extracted)")
        try check(try String(contentsOf: destination.appendingPathComponent("Manual/说明.txt"), encoding: .utf8) == "verified archive")
        precondition(files.fileExists(atPath: destination.appendingPathComponent("empty.txt").path))
        precondition(!files.fileExists(atPath: destination.appendingPathComponent("stale.ain").path))
        precondition(!files.fileExists(atPath: work.path))
        library.refresh(); precondition(library.games.count == 1)
        try Data("save".utf8).write(to: destination.appendingPathComponent("save.rsm"))
        do {
            _ = try OnlineGameInstaller().install(game, manifest: manifest, in: games, baseURL: base) { _, _, _ in }
            preconditionFailure("Overwrote an existing installation")
        } catch LibraryError.alreadyExists {}
        try check(try String(contentsOf: destination.appendingPathComponent("save.rsm"), encoding: .utf8) == "save")
        print("PASS: Range resume, SHA-256/size checks, archive extraction, hidden and empty files, stale-stage cleanup and no-overwrite safety")
        let twin = destination.appendingPathComponent("twin.ain")
        try check(try Data(contentsOf: twin) == payload)
        let writer = try FileHandle(forWritingTo: destination.appendingPathComponent("game.ain"))
        try writer.write(contentsOf: Data([0xFF]))
        try writer.close()
        try check(try Data(contentsOf: twin) == payload)
        print("PASS: cloned staging has independent inodes; archive overlays preserve cache; identical-hash installed files have isolated writes")

        let cancelledGames = root.appendingPathComponent("cancelled")
        let stopping = OnlineGameInstaller()
        do {
            _ = try stopping.install(game, manifest: manifest, in: cancelledGames, baseURL: base) { text, done, _ in
                if text.hasPrefix("正在下载") && done >= 4096 { stopping.cancel() }
            }
            preconditionFailure("Cancellation was ignored")
        } catch is CancellationError {}
        precondition(!files.fileExists(atPath: cancelledGames.appendingPathComponent(manifest.baseName).path))
        let resumed = try OnlineGameInstaller().install(game, manifest: manifest, in: cancelledGames, baseURL: base) { _, _, _ in }
        try check(try Data(contentsOf: resumed.appendingPathComponent("game.ain")) == payload)
        print("PASS: cancellation keeps partial downloads hidden; retry resumes and commits atomically")

        // Verify DownloadConcurrency setting defaults to 8, clamps 1...16, and works with concurrency=1 and concurrency=8
        UserDefaults.standard.removeObject(forKey: DownloadConcurrency.storageKey)
        precondition(DownloadConcurrency.current == 8)
        UserDefaults.standard.set(0, forKey: DownloadConcurrency.storageKey)
        precondition(DownloadConcurrency.current == 1)
        UserDefaults.standard.set(99, forKey: DownloadConcurrency.storageKey)
        precondition(DownloadConcurrency.current == 16)
        UserDefaults.standard.set(4, forKey: DownloadConcurrency.storageKey)
        precondition(DownloadConcurrency.current == 4)
        UserDefaults.standard.removeObject(forKey: DownloadConcurrency.storageKey)

        let serialGames = root.appendingPathComponent("serial-mode")
        let serialDest = try OnlineGameInstaller().install(game, manifest: manifest, in: serialGames, baseURL: base, concurrency: 1) { _, _, _ in }
        try check(try Data(contentsOf: serialDest.appendingPathComponent("game.ain")) == payload)
        try check(try String(contentsOf: serialDest.appendingPathComponent("overlap.txt"), encoding: .utf8) == "overlaid")
        print("PASS: DownloadConcurrency defaults/clamping and serial vs concurrent multi-file install parity")

        var noGameJSON = original
        noGameJSON["baseName"] = "NotAGame"
        noGameJSON["files"] = [(original["files"] as! [[String: Any]])[1]]
        let noGame = try OnlineGameManifest.parse(JSONSerialization.data(withJSONObject: noGameJSON))
        do {
            _ = try OnlineGameInstaller().install(game, manifest: noGame, in: games, baseURL: base) { _, _, _ in }
            preconditionFailure("Non-game directory was installed")
        } catch LibraryError.notGame {}
        precondition(!files.fileExists(atPath: games.appendingPathComponent("NotAGame").path))
        precondition(!files.fileExists(atPath: stage.path))
        print("PASS: non-game payload stays hidden and failed staging is cleaned")

        let outside = root.appendingPathComponent("outside")
        try files.createDirectory(at: outside, withIntermediateDirectories: true)
        try files.createSymbolicLink(at: root.appendingPathComponent("linked-games"), withDestinationURL: outside)
        do {
            _ = try OnlineGameInstaller().install(game, manifest: manifest, in: root.appendingPathComponent("linked-games"), baseURL: base) { _, _, _ in }
            preconditionFailure("Symlink storage accepted")
        } catch ArchiveError.invalidPath {}
        try check(try files.contentsOfDirectory(atPath: outside.path).isEmpty)
        print("PASS: symlink staging rejected before writes")

        // Verify HubFavorites key resolution, toggle/JSON round-trip, and LibraryEntry partitioning.
        let rance10Catalog = OnlineGame.all.first { $0.id == "rance10" }!
        let sengokuCatalog = OnlineGame.all.first { $0.id == "sengokurance" }!
        let customGameDir = root.appendingPathComponent("CustomFavGame")
        try files.createDirectory(at: customGameDir, withIntermediateDirectories: true)
        let customGame = Game(url: customGameDir)
        let rance10Key = HubFavorites.key(catalog: rance10Catalog, game: nil)
        let sengokuKey = HubFavorites.key(catalog: sengokuCatalog, game: nil)
        let customKey = HubFavorites.key(catalog: nil, game: customGame)
        precondition(rance10Key == "catalog:rance10")
        precondition(sengokuKey == "catalog:sengokurance")
        precondition(customKey == "local:CustomFavGame")

        var rawFavorites = ""
        precondition(!HubFavorites.contains(rance10Key, in: rawFavorites))
        rawFavorites = HubFavorites.toggled(rance10Key, in: rawFavorites)
        precondition(HubFavorites.contains(rance10Key, in: rawFavorites))
        rawFavorites = HubFavorites.toggled(customKey, in: rawFavorites)
        precondition(HubFavorites.decode(rawFavorites) == Set([rance10Key, customKey]))
        rawFavorites = HubFavorites.toggled("   ", in: rawFavorites)
        precondition(HubFavorites.decode(rawFavorites) == Set([rance10Key, customKey]))

        let sampleEntries = [
            LibraryEntry(catalog: rance10Catalog, installations: []),
            LibraryEntry(catalog: sengokuCatalog, installations: []),
            LibraryEntry(catalog: nil, installations: [customGame]),
        ]
        let split = HubFavorites.partition(sampleEntries, rawIDs: rawFavorites)
        precondition(split.favorites.map(\.id) == [rance10Key, customKey])
        precondition(split.others.map(\.id) == [sengokuKey])

        let emptySplit = HubFavorites.partition(sampleEntries, rawIDs: "")
        precondition(emptySplit.favorites.isEmpty)
        precondition(emptySplit.others.map(\.id) == [rance10Key, sengokuKey, customKey])

        rawFavorites = HubFavorites.toggled(rance10Key, in: rawFavorites)
        precondition(!HubFavorites.contains(rance10Key, in: rawFavorites))
        precondition(HubFavorites.contains(customKey, in: rawFavorites))

        // Verify trailing-space custom folder IDs are preserved verbatim and never misrouted.
        let plainDir = root.appendingPathComponent("Indie Game")
        let spacedDir = root.appendingPathComponent("Indie Game ")
        try files.createDirectory(at: plainDir, withIntermediateDirectories: true)
        try files.createDirectory(at: spacedDir, withIntermediateDirectories: true)
        let plainEntry = LibraryEntry(catalog: nil, installations: [Game(url: plainDir)])
        let spacedEntry = LibraryEntry(catalog: nil, installations: [Game(url: spacedDir)])
        precondition(plainEntry.id == "local:Indie Game")
        precondition(spacedEntry.id == "local:Indie Game ")
        let spacedRaw = HubFavorites.toggled(spacedEntry.id, in: "")
        precondition(HubFavorites.contains(spacedEntry.id, in: spacedRaw))
        precondition(!HubFavorites.contains(plainEntry.id, in: spacedRaw))
        let spacedSplit = HubFavorites.partition([plainEntry, spacedEntry], rawIDs: spacedRaw)
        precondition(spacedSplit.favorites.map(\.id) == [spacedEntry.id])
        precondition(spacedSplit.others.map(\.id) == [plainEntry.id])

        // Verify reclassified custom installation migrates legacy local key to catalog key and clears on unstar.
        let legacyKey = "local:" + customGame.id
        let reclassifiedEntry = LibraryEntry(catalog: rance10Catalog, installations: [customGame])
        let legacyRaw = HubFavorites.toggled(legacyKey, in: "")
        let reclassifiedSplit = HubFavorites.partition([reclassifiedEntry], rawIDs: legacyRaw)
        precondition(reclassifiedSplit.favorites.map(\.id) == [rance10Key])
        let migratedRaw = HubFavorites.migrated(legacyRaw, entries: [reclassifiedEntry])
        precondition(HubFavorites.contains(rance10Key, in: migratedRaw))
        precondition(!HubFavorites.contains(legacyKey, in: migratedRaw))
        let unstarredRaw = HubFavorites.toggled(rance10Key, aliases: [legacyKey], in: legacyRaw)
        precondition(unstarredRaw.isEmpty)
        print("PASS: HubFavorites key stability, trailing spaces, reclassification migration, and library partitioning")

        // Verify canonical engine classification (81 System 4, 53 System 3.5, 39 System 1-3 = 173) and LibraryHomeFilter.
        precondition(OnlineGame.all.count == 173)
        precondition(OnlineGame.all.filter { $0.engine == .system4 }.count == 81)
        precondition(OnlineGame.all.filter { $0.engine == .system3 }.count == 53)
        precondition(OnlineGame.all.filter { $0.engine == .legacySystem3 }.count == 39)
        precondition(LibraryHomeFilter.resolve("system35") == .system35)
        precondition(LibraryHomeFilter.resolve("unknown") == .all)
        precondition(LibraryHomeFilter.resolve(nil) == .all)

        let kichikuouCatalog = OnlineGame.all.first { $0.id == "kichikuou" }!
        let rance41Catalog = OnlineGame.all.first { $0.id == "rance41" }!
        let filterSamples = [
            LibraryEntry(catalog: rance10Catalog, installations: [customGame]),
            LibraryEntry(catalog: kichikuouCatalog, installations: []),
            LibraryEntry(catalog: rance41Catalog, installations: []),
        ]
        let favOnlyRaw = HubFavorites.toggled(kichikuouCatalog.id.isEmpty ? "" : "catalog:" + kichikuouCatalog.id, in: "")
        precondition(LibraryEntry.filter(filterSamples, by: .all, favoriteRawIDs: favOnlyRaw).count == 3)
        precondition(LibraryEntry.filter(filterSamples, by: .favorites, favoriteRawIDs: favOnlyRaw).map(\.id) == ["catalog:kichikuou"])
        precondition(LibraryEntry.filter(filterSamples, by: .installed, favoriteRawIDs: favOnlyRaw).map(\.id) == ["catalog:rance10"])
        precondition(LibraryEntry.filter(filterSamples, by: .system4, favoriteRawIDs: favOnlyRaw).map(\.id) == ["catalog:rance10"])
        precondition(LibraryEntry.filter(filterSamples, by: .system35, favoriteRawIDs: favOnlyRaw).map(\.id) == ["catalog:kichikuou"])
        precondition(LibraryEntry.filter(filterSamples, by: .system13, favoriteRawIDs: favOnlyRaw).map(\.id) == ["catalog:rance41"])
        print("PASS: OnlineGame engine mapping and LibraryHomeFilter filtering")

        // Verify ModGameDescriptor.resolve(for:) across online, built-in System 4/3.5/1-3, spin-offs, and custom games
        let rance10Dir = root.appendingPathComponent("Rance10")
        try files.createDirectory(at: rance10Dir, withIntermediateDirectories: true)
        try Data("ain".utf8).write(to: rance10Dir.appendingPathComponent("Rance10.ain"))
        let rance10Resolved = ModGameDescriptor.resolve(for: Game(url: rance10Dir))
        precondition(rance10Resolved.id == "rance10" && rance10Resolved.supportsOnlineMod && !rance10Resolved.isCnPatch)

        let evenicleDir = root.appendingPathComponent("Evenicle")
        try files.createDirectory(at: evenicleDir, withIntermediateDirectories: true)
        try Data("ain".utf8).write(to: evenicleDir.appendingPathComponent("Evenicle.ain"))
        let evenicleResolved = ModGameDescriptor.resolve(for: Game(url: evenicleDir))
        precondition(evenicleResolved.id == "evenicle" && evenicleResolved.supportsOnlineMod && evenicleResolved.isCnPatch)

        let evenicle2Dir = root.appendingPathComponent("Evenicle2")
        try files.createDirectory(at: evenicle2Dir, withIntermediateDirectories: true)
        try Data("ain".utf8).write(to: evenicle2Dir.appendingPathComponent("Evenicle2.ain"))
        let evenicle2Resolved = ModGameDescriptor.resolve(for: Game(url: evenicle2Dir))
        precondition(evenicle2Resolved.id == "evenicle2" && evenicle2Resolved.supportsOnlineMod && evenicle2Resolved.isCnPatch)

        let sengokuDir = root.appendingPathComponent("SengokuRance")
        try files.createDirectory(at: sengokuDir, withIntermediateDirectories: true)
        try Data("ain".utf8).write(to: sengokuDir.appendingPathComponent("AliceCN.ain"))
        try Data("ga".utf8).write(to: sengokuDir.appendingPathComponent("愴崙儔儞僗GA.ald"))
        let sengokuResolved = ModGameDescriptor.resolve(for: Game(url: sengokuDir))
        precondition(sengokuResolved.id == "sengokurance" && sengokuResolved.supportsOnlineMod && !sengokuResolved.isCnPatch)

        // Built-in System 4 game across two folders shares the same local descriptor
        let dohnaDirA = root.appendingPathComponent("dohnadohna")
        let dohnaDirB = root.appendingPathComponent("dohnadohna-mod")
        for dir in [dohnaDirA, dohnaDirB] {
            try files.createDirectory(at: dir, withIntermediateDirectories: true)
            try Data("ain".utf8).write(to: dir.appendingPathComponent("dohnadohna.ain"))
        }
        let dohnaA = ModGameDescriptor.resolve(for: Game(url: dohnaDirA))
        let dohnaB = ModGameDescriptor.resolve(for: Game(url: dohnaDirB))
        precondition(dohnaA.id == "local:dohnadohna" && !dohnaA.supportsOnlineMod && !dohnaA.isCnPatch && dohnaA == dohnaB)

        // Built-in System 3.5 game across two folders shares the same local descriptor
        let kichikuDirA = root.appendingPathComponent("KichikuRance")
        let kichikuDirB = root.appendingPathComponent("KichikuRance-CN")
        for dir in [kichikuDirA, kichikuDirB] {
            try files.createDirectory(at: dir, withIntermediateDirectories: true)
            try Data("sa".utf8).write(to: dir.appendingPathComponent("KichikuSA.ald"))
        }
        let kichikuA = ModGameDescriptor.resolve(for: Game(url: kichikuDirA))
        let kichikuB = ModGameDescriptor.resolve(for: Game(url: kichikuDirB))
        precondition(kichikuA.id == "local:kichikuou" && !kichikuA.supportsOnlineMod && !kichikuA.isCnPatch && kichikuA == kichikuB)

        // Built-in System 1-3 game across two folders shares the same local descriptor
        let r41EngResolved = ModGameDescriptor.resolve(for: engRance41)
        let r41CnResolved = ModGameDescriptor.resolve(for: cnRance41)
        precondition(r41EngResolved.id == "local:rance41" && !r41EngResolved.supportsOnlineMod && !r41EngResolved.isCnPatch && r41EngResolved == r41CnResolved)

        // Spin-off (Evenicle2Rance) must resolve as local-only, never online evenicle2 (with or without .ain)
        let e2RanceDir = root.appendingPathComponent("Evenicle2Rance")
        try files.createDirectory(at: e2RanceDir, withIntermediateDirectories: true)
        try Data("ain".utf8).write(to: e2RanceDir.appendingPathComponent("Evenicle2Rance.ain"))
        let e2RanceResolved = ModGameDescriptor.resolve(for: Game(url: e2RanceDir))
        precondition(e2RanceResolved.id == "local:evenicle2rance" && !e2RanceResolved.supportsOnlineMod && !e2RanceResolved.isCnPatch)

        let e2RanceNoAinDir = root.appendingPathComponent("Evenicle2Rance-NoAin")
        try files.createDirectory(at: e2RanceNoAinDir, withIntermediateDirectories: true)
        try Data("GameName = \"夏娃年代记2 兰斯版\"\n".utf8).write(to: e2RanceNoAinDir.appendingPathComponent("AliceStart.ini"))
        let e2RanceNoAinResolved = ModGameDescriptor.resolve(for: Game(url: e2RanceNoAinDir))
        precondition(e2RanceNoAinResolved.id == "local:evenicle2rance" && !e2RanceNoAinResolved.supportsOnlineMod && !e2RanceNoAinResolved.isCnPatch)

        // Custom games resolve to distinct per-directory local-only descriptors
        let rawCustomGame = Game(url: rawCustomDir)
        let rawCustomResolved = ModGameDescriptor.resolve(for: rawCustomGame)
        let otherCustomResolved = ModGameDescriptor.resolve(for: customGame)
        precondition(rawCustomResolved.id == "local-dir:" + rawCustomGame.id && !rawCustomResolved.supportsOnlineMod && !rawCustomResolved.isCnPatch)
        precondition(otherCustomResolved.id == "local-dir:" + customGame.id && rawCustomResolved != otherCustomResolved)
        print("PASS: ModGameDescriptor.resolve(for:) across online, built-in System 4/3.5/1-3, spin-offs and custom games")
    }
}
