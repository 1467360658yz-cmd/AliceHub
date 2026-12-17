import Foundation
import SwiftUI
import WebKit

func SDL_SetMainReady() {}
func alicehub_ios_begin_game() {}
private var audioShutdownFinished = true
func alicehub_ios_finish_audio_shutdown() -> Bool { audioShutdownFinished }
func alicehub_ios_end_game() {}
func input_set_long_press_ctrl(_ enabled: Bool) {}
enum RuntimeGamepad { static func prepare(for game: String, engine: GameEngine) {} }
enum ModifierEngine: String, Equatable {
    case system4, system35, system3
}
enum ModifierBridge {
    static var lastDisplayScale: (gameID: String, engine: ModifierEngine)?
    static func beginSession(gameID: String, engine: String) {}
    static func endSession() { lastDisplayScale = nil }
    static func prepareForLaunch(gameID: String) { lastDisplayScale = (gameID, .system4) }
    static func setDisplayScaleGame(_ gameID: String, engine: ModifierEngine = .system4) {
        lastDisplayScale = (gameID, engine)
    }
    static func clearDisplayScaleGame() { lastDisplayScale = nil }
    static func setGameSpeed(_ speed: Int, system35: Bool) {}
    static func setCtrlSkip(_ enabled: Bool, system35: Bool) {}
    static func audioMixerEnvValue(for gameID: String, defaults: UserDefaults = .standard) -> String? {
        HubAudioMixerStore.envValue(for: gameID, defaults: defaults)
    }
}
enum SaveSyncSession {
    static var syncedGames = [String]()
    static func begin(game: String, ready: @escaping () -> Void) {
        syncedGames.append(game)
        ready()
    }
    static func end() {}
}

private struct HubLocaleProbe: View {
    let capture: (HubLanguage) -> Void
    @HubLocalizedText private var localized

    var body: some View {
        capture(localized.language)
        return Color.clear.frame(width: 1, height: 1)
    }
}

private var engineLaunches = [String]()
private var engineSavePaths = [String]()
private var sys35FontScaleCalls = [Int32]()
private var lastSys35FontScaleEnv: String?
private var lastAudioMixerEnv: String?
private var lastSys35DisplayScale: (gameID: String, engine: ModifierEngine)?
private var lastEngineUpscaler: (engine: GameEngine, mode: String?, strength: String?, deblur: String?, edge: String?, soft: String?, antiRing: String?, vibrance: String?, gamma: String?, minScale: String?)?
func xsystem35_set_font_scale(_ font_pct: Int32) { sys35FontScaleCalls.append(font_pct) }

private func recordUpscaler(for engine: GameEngine) {
    func env(_ key: String) -> String? { getenv(key).map { String(cString: $0) } }
    lastAudioMixerEnv = env(HubAudioMixerStore.envKey)
    lastEngineUpscaler = (
        engine,
        env("ALICEHUB_UPSCALER"),
        env("ALICEHUB_UPSCALER_STRENGTH"),
        env("ALICEHUB_UPSCALER_DEBLUR"),
        env("ALICEHUB_UPSCALER_EDGE_THRESHOLD"),
        env("ALICEHUB_UPSCALER_SOFTNESS"),
        env("ALICEHUB_UPSCALER_ANTI_RING"),
        env("ALICEHUB_UPSCALER_VIBRANCE"),
        env("ALICEHUB_UPSCALER_GAMMA"),
        env("ALICEHUB_UPSCALER_MIN_SCALE")
    )
}

func xsystem4_main(_ argc: Int32, _ argv: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>?) -> Int32 {
    precondition(argc > 1)
    engineLaunches.append(String(cString: argv![Int(argc) - 1]!))
    recordUpscaler(for: .system4)
    let arguments = (0..<Int(argc)).map { String(cString: argv![$0]!) }
    if let saveOption = arguments.firstIndex(of: "--save-folder"), saveOption + 1 < arguments.count {
        engineSavePaths.append(arguments[saveOption + 1])
    }
    return 0
}
func xsystem35_main(_ argc: Int32, _ argv: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>?) -> Int32 {
    recordUpscaler(for: .system3)
    lastSys35FontScaleEnv = getenv("XSYS35_FONT_SCALE").map { String(cString: $0) }
    lastSys35DisplayScale = ModifierBridge.lastDisplayScale
    return 0
}
func system3_main(_ argc: Int32, _ argv: UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>?) -> Int32 {
    recordUpscaler(for: .legacySystem3)
    return 0
}

@main
struct LibraryChecks {
    @MainActor
    static func main() throws {
        let commit = "abcdef0123456789abcdef0123456789abcdef01"
        precondition(UpdateCheck.compareURL(commit: commit, tag: "1234567")?.absoluteString ==
                     "https://api.github.com/repos/TomorrowX6/AliceHub/compare/1234567...\(commit)?per_page=1")
        precondition(UpdateCheck.compareURL(commit: commit, tag: "v0.1") == nil)
        precondition(UpdateCheck.compareURL(commit: "unknown", tag: "1234567") == nil)
        precondition(UpdateCheck.isBehind(Data(#"{"status":"behind"}"#.utf8)))
        for status in ["identical", "ahead", "diverged", ""] {
            precondition(!UpdateCheck.isBehind(Data("{\"status\":\"\(status)\"}".utf8)))
        }
        precondition(!UpdateCheck.isBehind(Data("{}".utf8)))
        let ghRelData = Data(#"{"tag_name":"c351b0c","name":"AliceHub c351b0c","body":"Fix map","html_url":"https://github.com/TomorrowX6/AliceHub/releases/tag/c351b0c","assets":[{"name":"AliceHub-c351b0c-ios-unsigned.ipa","size":35590936,"browser_download_url":"https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-ios-unsigned.ipa"}]}"#.utf8)
        let parsedGH = UpdateCheck.parseGitHubRelease(ghRelData)
        precondition(parsedGH?.tag == "c351b0c")
        precondition(parsedGH?.ipaSize == 35590936)
        precondition(parsedGH?.ipaURLs.count == 1)

        let notes = "### 更新内容\r\n\r\n- 修复卡顿\n1. 选择游戏\n2) 开始\n### 附件\n* `AliceHub.ipa`：iOS\n1.0.2"
        let lines = ReleaseNotes.lines(notes, sectionTitle: "更新内容")
        precondition(lines.map(\.content) == ["修复卡顿", "选择游戏", "开始", "附件", "`AliceHub.ipa`：iOS", "1.0.2"])
        precondition(lines.map(\.marker) == ["•", "1.", "2)", nil, "•", nil])
        precondition(lines.filter(\.heading).map(\.content) == ["附件"])
        precondition(ReleaseNotes.lines(notes).first?.content == "更新内容")
        precondition(ReleaseNotes.lines(" ### 更新内容\n ", sectionTitle: "更新内容").isEmpty)
        let fenced = ReleaseNotes.lines("```sh\r\n# keep\r\n\r\n  - [详情](https://example.org)  \r\n````\r\n- 正文")
        precondition(fenced.map(\.content) == ["# keep\n\n  - [详情](https://example.org)  ", "正文"])
        precondition(fenced[0].code && !fenced[0].heading && fenced[0].marker == nil)
        precondition(!fenced[1].code && fenced[1].marker == "•")
        let tildes = ReleaseNotes.lines("  ~~~~\n~~~\n```\n~~~~\n```\n  **literal**")
        precondition(tildes.allSatisfy(\.code) && tildes.map(\.content) == ["~~~\n```", "  **literal**"])
        let nested = ReleaseNotes.lines("- 父项\n  - 子项\n    1. **详细**")
        precondition(nested.map(\.marker) == ["•", "  •", "    1."])
        precondition(String(ReleaseNotes.formatted(nested).characters) == "• 父项\n  • 子项\n    1. 详细")
        let literal = ReleaseNotes.formatted(fenced)
        precondition(String(literal.characters) == "# keep\n\n  - [详情](https://example.org)  \n• 正文")
        precondition(literal.runs.allSatisfy { $0.link == nil })
        let listFence = ReleaseNotes.lines(
            "- ```sh\n  [literal](https://example.org/code)\n  ```\n\n"
                + "  [Details](https://example.org/details)\n\n### Assets\n[Download](https://example.org/download)"
        )
        precondition(listFence.map(\.marker) == ["•", nil, nil, nil])
        precondition(listFence.filter(\.heading).map(\.content) == ["Assets"])
        let afterListFence = ReleaseNotes.formatted(listFence)
        precondition(afterListFence.runs.compactMap { $0.link?.absoluteString }
                     == ["https://example.org/details", "https://example.org/download"])
        let styled = ReleaseNotes.inline("**修复** *强调* `AliceHub.ipa` [详情](https://example.org/notes) [镜像](http://example.org/ipa) [忽略](sidestore://open) ![图片](https://example.org/image)")
        precondition(styled.runs.compactMap { $0.link?.absoluteString } == ["https://example.org/notes", "http://example.org/ipa"])
        precondition(styled.runs.contains { $0.inlinePresentationIntent?.contains(.stronglyEmphasized) == true })
        precondition(styled.runs.contains { $0.inlinePresentationIntent?.contains(.emphasized) == true })
        precondition(styled.runs.contains { $0.inlinePresentationIntent?.contains(.code) == true })

        let altSha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        let altData = Data("{\"apps\":[{\"bundleIdentifier\":\"io.github.alicehub\",\"versions\":[{\"buildVersion\":\"500\",\"localizedDescription\":\"Fix map\",\"downloadURL\":\"https://store.000.moe/altstore/AliceHub-c351b0c-ios-unsigned.ipa\",\"size\":35590936,\"sha256\":\"\(altSha)\"}]}]}".utf8)
        let merged = UpdateCheck.mergeAltStoreMirror(parsedGH!, sourceData: altData)
        precondition(merged.ipaURLs.count == 2)
        precondition(merged.ipaURLs[0].absoluteString == "https://store.000.moe/altstore/AliceHub-c351b0c-ios-unsigned.ipa")
        precondition(merged.sha256 == altSha)
        let fromAlt = UpdateCheck.parseAltStoreSource(altData, currentCommit: commit, currentBuild: 400)
        precondition(fromAlt?.tag == "c351b0c" && fromAlt?.sha256 == altSha)
        precondition(UpdateCheck.parseAltStoreSource(altData, currentCommit: "c351b0c8aa2dc093969bff51696a12cc8edd5eb8", currentBuild: 400) == nil)
        precondition(UpdateCheck.parseAltStoreSource(altData, currentCommit: commit, currentBuild: 500) == nil)
        let altNoBuild = Data("{\"apps\":[{\"bundleIdentifier\":\"io.github.alicehub\",\"versions\":[{\"downloadURL\":\"https://store.000.moe/altstore/AliceHub-c351b0c-ios-unsigned.ipa\"}]}]}".utf8)
        precondition(UpdateCheck.parseAltStoreSource(altNoBuild, currentCommit: commit, currentBuild: 400) == nil)
        try ArchiveChecks.run()
        OnboardingChecks.run()
        checkGamepadProfiles()
        checkDisplayScales()
        try checkHubTools()
        try checkManualResourceRules()
        checkHubPlurals()
        if #available(macOS 13.0, *) { checkLiveHubPlurals() }
        let files = FileManager.default
        let root = files.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? files.removeItem(at: root) }
        try checkRelaunch(root.appendingPathComponent("Relaunch"))
        try checkSystem4BootEntries(root.appendingPathComponent("BootEntries"))
        try checkSengokuRanceCNAndSelection(root.appendingPathComponent("SengokuRanceCN"))
        let rance = root.appendingPathComponent("R6汉硬1.10")
        let data = rance.appendingPathComponent("dAtA")
        try files.createDirectory(at: data, withIntermediateDirectories: true)
        let copy = data.appendingPathComponent("dUnGeOnDaTa(7).DlF")
        try Data([7]).write(to: copy)
        try GameLibrary.normalizeRance06DungeonData(rance)
        precondition(files.fileExists(atPath: copy.path), "Do not normalize unrelated games")
        try Data().write(to: rance.appendingPathComponent("Rance6.ain"))
        try files.removeItem(at: copy)
        try Data().write(to: data.appendingPathComponent("DungeonData(x).dlf"))
        try files.createDirectory(at: data.appendingPathComponent("DungeonData(0).dlf"), withIntermediateDirectories: false)
        try GameLibrary.normalizeRance06DungeonData(rance)
        let canonical = data.appendingPathComponent("DungeonData.dlf")
        precondition(!files.fileExists(atPath: canonical.path))
        try Data([7]).write(to: copy)
        try GameLibrary.normalizeRance06DungeonData(rance)
        precondition(!files.fileExists(atPath: copy.path))
        let normalizedData = try Data(contentsOf: canonical)
        precondition(normalizedData == Data([7]))
        try Data([8]).write(to: copy)
        try GameLibrary.normalizeRance06DungeonData(rance)
        precondition(files.fileExists(atPath: copy.path))
        let preservedData = try Data(contentsOf: canonical)
        precondition(preservedData == Data([7]))
        do {
            try GameLibrary.normalizeRance06DungeonData(root.appendingPathComponent("missing"))
            preconditionFailure("Missing import root must report an error")
        } catch is CocoaError {}
        let documents = root.appendingPathComponent("Documents")
        let source = root.appendingPathComponent("测试游戏")
        try files.createDirectory(at: source, withIntermediateDirectories: true)
        let library = GameLibrary(documents: documents)
        func samePath(_ first: URL, _ second: URL) -> Bool {
            first.resolvingSymlinksInPath().path == second.resolvingSymlinksInPath().path
        }
        precondition(library.games.isEmpty && library.error == nil)
        precondition(!GameLibrary.isGame(source))
        for marker in ["AliceStart.CHS", "AliceStart.ini", "System40.ini", "test.AIN"] {
            let file = source.appendingPathComponent(marker)
            try Data().write(to: file)
            precondition(GameLibrary.isGame(source))
            let target = try GameLibrary.launchTarget(source)
            precondition(samePath(target, marker == "test.AIN" ? file : source))
            try files.removeItem(at: file)
        }
        try files.createDirectory(at: source.appendingPathComponent("fake.ain"), withIntermediateDirectories: false)
        precondition(!GameLibrary.isGame(source))
        do {
            _ = try GameLibrary.launchTarget(source)
            preconditionFailure("A marker directory must not be a launch target")
        } catch LibraryError.notGame {}
        do {
            _ = try GameLibrary.launchTarget(root.appendingPathComponent("missing"))
            preconditionFailure("A missing game must not be a launch target")
        } catch LibraryError.notGame {}
        let firstAIN = source.appendingPathComponent("a.ain")
        let secondAIN = source.appendingPathComponent("z.ain")
        let auxChs = source.appendingPathComponent("00_aux.chs")
        try Data().write(to: auxChs)
        precondition(!GameLibrary.isGame(source))
        try Data().write(to: secondAIN)
        try Data().write(to: firstAIN)
        let selectedAIN = try GameLibrary.launchTarget(source)
        precondition(samePath(selectedAIN, firstAIN))
        try files.removeItem(at: auxChs)
        try Data().write(to: source.appendingPathComponent("sYsTeM40.InI"))
        let selectedINI = try GameLibrary.launchTarget(source)
        precondition(samePath(selectedINI, source))
        try files.removeItem(at: source.appendingPathComponent("sYsTeM40.InI"))
        try files.removeItem(at: firstAIN)
        try files.removeItem(at: secondAIN)
        let saves = documents.appendingPathComponent("Saves/test")
        for marker in ["RANCE4SA.ALD", "rance4sa.ald", "RANCE41SA.ALD", "RANCE42SA.ALD"] {
            let file = source.appendingPathComponent(marker)
            try Data().write(to: file)
            let isRance04 = marker.lowercased() == "rance4sa.ald"
            precondition(GameLibrary.isRance04(source) == isRance04)
            precondition(Game(url: source).name == source.lastPathComponent)
            let expected = isRance04 ? "兰斯IV 教团的遗产" : marker == "RANCE41SA.ALD" ? "兰斯4.1 拯救制药厂！" : "兰斯4.2 天使组"
            precondition(Game(url: source).displayName == expected)
            try files.removeItem(at: file)
        }
        let ranceCopy = root.appendingPathComponent("Rance IV copy")
        try files.createDirectory(at: ranceCopy, withIntermediateDirectories: true)
        try Data().write(to: ranceCopy.appendingPathComponent("RANCE4SA.ALD"))
        try Data().write(to: source.appendingPathComponent("RANCE4SA.ALD"))
        let firstCopy = Game(url: source), secondCopy = Game(url: ranceCopy)
        precondition(firstCopy.displayName == secondCopy.displayName)
        precondition(firstCopy.artworkKey == "rance04" && firstCopy.isRance04 && !firstCopy.isRance5d)
        GameLibrary.titleResolver = { _, base in base + " [MOD]" }
        let resolvedCopy = Game(url: source)
        GameLibrary.titleResolver = nil
        precondition(resolvedCopy.resolvedDisplayName == firstCopy.displayName + " [MOD]")
        precondition(firstCopy.name != secondCopy.name)
        precondition(library.savesDirectory(for: firstCopy).lastPathComponent == source.lastPathComponent)
        precondition(library.savesDirectory(for: firstCopy) != library.savesDirectory(for: secondCopy))
        let retainedSave = library.savesDirectory(for: firstCopy).appendingPathComponent("asleep.asd")
        try files.createDirectory(at: retainedSave.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data([1, 2, 3]).write(to: retainedSave)
        let retainedData = try Data(contentsOf: library.savesDirectory(for: firstCopy).appendingPathComponent("asleep.asd"))
        precondition(retainedData == Data([1, 2, 3]))

        // DaiSengoku MOD SaveFolder = "SaveDataDSR" isolates save directory from vanilla Sengoku Rance
        let srDir = root.appendingPathComponent("SengokuRance")
        try files.createDirectory(at: srDir, withIntermediateDirectories: true)
        try Data().write(to: srDir.appendingPathComponent("AliceCN.ain"))
        let srIni = srDir.appendingPathComponent("System40.ini")
        try Data("GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n".utf8).write(to: srIni)
        let srGame = Game(url: srDir)
        let vanillaSaveDir = library.savesDirectory(for: srGame)
        precondition(vanillaSaveDir.lastPathComponent == "SengokuRance")
        try files.createDirectory(at: vanillaSaveDir, withIntermediateDirectories: true)
        let vanillaSlot = vanillaSaveDir.appendingPathComponent("Save001.asd")
        try Data("vanilla-save".utf8).write(to: vanillaSlot)

        try Data("GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n".utf8).write(to: srIni)
        let dsrSaveDir = library.savesDirectory(for: srGame)
        precondition(dsrSaveDir.lastPathComponent == "SengokuRance\(GameLibrary.daiSengokuSaveDirSuffix)")
        precondition(dsrSaveDir != vanillaSaveDir)
        let dsrArgs = try GameLibrary.launchArguments(srDir, saves: dsrSaveDir)
        precondition(dsrArgs.contains(dsrSaveDir.path))
        try files.createDirectory(at: dsrSaveDir, withIntermediateDirectories: true)
        let dsrSlot = dsrSaveDir.appendingPathComponent("Save001.asd")
        try Data("dsr-save".utf8).write(to: dsrSlot)
        throwingCheck(try Data(contentsOf: vanillaSlot) == Data("vanilla-save".utf8))

        try Data().write(to: srDir.appendingPathComponent("DaiSengoku.ain"))
        try Data().write(to: srDir.appendingPathComponent("Unknown.ain"))
        precondition(GameLibrary.system4BootEntries(srDir) == ["System40.ini", "AliceCN.ain"])
        defer { library.setBootEntry("", for: srGame) }
        for (entry, expectedSaves) in [("System40.ini", dsrSaveDir), ("AliceCN.ain", vanillaSaveDir), ("Unknown.ain", dsrSaveDir)] {
            library.setBootEntry(entry, for: srGame)
            precondition(samePath(library.savesDirectory(for: srGame), expectedSaves))
            precondition(library.saveDirectoryName(for: srGame) == expectedSaves.lastPathComponent)
            let previousLaunches = engineLaunches.count
            library.launch(srGame)
            let deadline = Date().addingTimeInterval(2)
            while library.launching && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.02))
            }
            precondition(!library.launching && library.error == nil)
            precondition(engineLaunches.count == previousLaunches + 1)
            precondition(engineSavePaths.last == expectedSaves.path)
            precondition(SaveSyncSession.syncedGames.last == expectedSaves.lastPathComponent)
        }
        library.setBootEntry("", for: srGame)

        try Data("GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n".utf8).write(to: srIni)
        let restoredSaveDir = library.savesDirectory(for: srGame)
        precondition(samePath(restoredSaveDir, vanillaSaveDir))
        throwingCheck(try Data(contentsOf: restoredSaveDir.appendingPathComponent("Save001.asd")) == Data("vanilla-save".utf8))
        throwingCheck(try Data(contentsOf: dsrSlot) == Data("dsr-save".utf8))
        try files.removeItem(at: source.appendingPathComponent("RANCE4SA.ALD"))
        for marker in ["R5D_SA.ALD", "r5d_sa.ald", "R5D_GA.ALD", "RANCE42SA.ALD"] {
            let file = source.appendingPathComponent(marker)
            try Data().write(to: file)
            let isRance5d = marker.lowercased() == "r5d_sa.ald"
            precondition(GameLibrary.isRance5d(source) == isRance5d)
            precondition(Game(url: source).name == source.lastPathComponent)
            precondition(Game(url: source).displayName == (isRance5d ? "兰斯5D" : marker == "RANCE42SA.ALD" ? "兰斯4.2 天使组" : source.lastPathComponent))
            if isRance5d {
                try Data().write(to: firstAIN)
                precondition(!GameLibrary.isRance5d(source))
                try files.removeItem(at: firstAIN)
            }
            try files.removeItem(at: file)
        }
        let fakeRance = source.appendingPathComponent("R5D_SA.ALD")
        try files.createDirectory(at: fakeRance, withIntermediateDirectories: false)
        precondition(!GameLibrary.isRance5d(source))
        try files.removeItem(at: fakeRance)
        precondition(!GameLibrary.isRance5d(root.appendingPathComponent("missing")))
        for marker in ["testSA.ALD", "aDiSk.AlD", "sYsTeM39.iNi", "System39.ain"] {
            let file = source.appendingPathComponent(marker)
            try Data().write(to: file)
            precondition(GameLibrary.isGame(source))
            precondition(Game(url: source).engine == .system3)
            let info = try GameLibrary.launchInfo(source)
            precondition(info.engine == .system3 && samePath(info.target, source))
            let sys39 = marker.lowercased().hasPrefix("system39")
            let arguments = try GameLibrary.launchArguments(source, saves: saves)
            precondition(arguments == ["xsystem35", "-gamedir", source.path, "-savedir", saves.path] + (sys39 ? ["-saveformat", "system39"] : []))
            try Data().write(to: firstAIN)
            let mixed = try GameLibrary.launchInfo(source)
            precondition(mixed.engine == .system4 && samePath(mixed.target, firstAIN))
            try files.removeItem(at: firstAIN)
            try Data().write(to: source.appendingPathComponent("AliceStart.ini"))
            precondition(Game(url: source).engine == .system4)
            try files.removeItem(at: source.appendingPathComponent("AliceStart.ini"))
            try files.removeItem(at: file)
        }
        let legacyDisk = source.appendingPathComponent("ADISK.dat")
        let legacyCg = source.appendingPathComponent("aCg.DaT")
        try Data().write(to: legacyDisk)
        precondition(!GameLibrary.isGame(source))
        try Data().write(to: legacyCg)
        precondition(Game(url: source).engine == .legacySystem3)
        let legacyArguments = try GameLibrary.launchArguments(source, saves: saves)
        precondition(legacyArguments == ["system3", "-gamedir", source.path, "-savedir", saves.path])
        let newerDisk = source.appendingPathComponent("testSA.ALD")
        try Data().write(to: newerDisk)
        precondition(Game(url: source).engine == .system3)
        try files.removeItem(at: newerDisk)
        try Data().write(to: firstAIN)
        precondition(Game(url: source).engine == .system4)
        try files.removeItem(at: firstAIN)
        try files.removeItem(at: legacyDisk)
        try files.removeItem(at: legacyCg)
        for marker in ["random.ald", "ADISK", "something.ini"] {
            let file = source.appendingPathComponent(marker)
            try Data().write(to: file)
            precondition(!GameLibrary.isGame(source))
            try files.removeItem(at: file)
        }
        try Data().write(to: source.appendingPathComponent("System40.ini"))
        func awaitImport() {
            let deadline = Date().addingTimeInterval(10)
            while library.importing && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.01))
            }
            precondition(!library.importing, "Import timed out")
        }
        library.importFolder(source)
        awaitImport()
        precondition(library.games.count == 1 && library.error == nil)
        precondition(files.fileExists(atPath: source.path))
        library.importFolder(source)
        awaitImport()
        precondition(library.games.count == 1 && library.error == LibraryError.alreadyExists.localizedDescription)
        library.delete(library.games[0])
        precondition(library.games.isEmpty)
        try files.removeItem(at: source.appendingPathComponent("System40.ini"))
        try Data().write(to: source.appendingPathComponent("TESTsa.ald"))
        library.importFolder(source)
        awaitImport()
        precondition(library.games.count == 1 && library.games[0].engine == .system3 && library.error == nil)
        library.delete(library.games[0])
        try files.removeItem(at: source.appendingPathComponent("TESTsa.ald"))
        library.importFolder(source)
        awaitImport()
        precondition(library.games.isEmpty && library.error == LibraryError.notGame.localizedDescription)
        let mamanDir = root.appendingPathComponent("Maman")
        try files.createDirectory(at: mamanDir, withIntermediateDirectories: true)
        try Data().write(to: mamanDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: mamanDir.appendingPathComponent("Maman.ain"))
        precondition(GameLibrary.isGame(mamanDir))
        let mamanGame = Game(url: mamanDir)
        precondition(mamanGame.engine == .system4 && mamanGame.artworkKey == "maman")
        for (dirName, marker, expectedEngine, expectedKey) in [
            ("EvenicleRance", "EvenicleRance.ain", GameEngine.system4, "eveniclerance"),
            ("Haharanman", "Haharanman.ain", GameEngine.system4, "haharanman"),
            ("Tsumamigui2", "System39.ain", GameEngine.system3, "tsumamigui2"),
            ("Tsumamigui3Jun", "Tsuma3SO_Junai.ain", GameEngine.system4, "tsumamigui3jun"),
            ("Tsumamigui3Ntr", "Tsuma3SO_Netorare.ain", GameEngine.system4, "tsumamigui3ntr"),
            ("DiaboLiQuE", "DIABO_SA.ALD", GameEngine.system3, "diabolique"),
            ("GakuenKINGEx", "学園番外編SA.ald", GameEngine.system3, "gakuenkingex"),
            ("OudouYuusha", "王道SA.ALD", GameEngine.system3, "oudouyuusha"),
            ("Toushin1", "TOUSHINSA.ALD", GameEngine.system3, "toushin1"),
            ("Toushin2", "tt2SA.ALD", GameEngine.system3, "toushin2"),
            ("DARCROWS", "HIME_SA.ALD", GameEngine.system3, "darcrows"),
            ("IkusaMiko", "戦巫女SA.ALD", GameEngine.system3, "ikusamiko"),
            ("Sanbiki", "GBK.ain", GameEngine.system4, "sanbiki"),
            ("PERSIOM", "PERSIOM_SA.ALD", GameEngine.system3, "persiom"),
            ("SeeInAO", "イルカSA.ald", GameEngine.system3, "seeinao"),
            ("HushabyBaby", "幽霊SA.ALD", GameEngine.system3, "hushaby"),
            ("CielClaire", "逃避行SA.ALD", GameEngine.system3, "cielclaire"),
            ("NightDemon", "夢鬼SA.ald", GameEngine.system3, "nightdemon"),
            ("Katsumi", "かつみSA.ALD", GameEngine.system3, "katsumi"),
            ("DrStop", "DS_SA.ALD", GameEngine.system3, "drstop"),
            ("KoreDps", "これＤＰＳ？SA.ALD", GameEngine.system3, "koredps"),
            ("KaeruAlice", "かえるにょ国にょアリスSA.ALD", GameEngine.system3, "kaerualice"),
            ("ProstudentGood", "ＳＲ猿SA.ALD", GameEngine.system3, "prostudentgood"),
            ("PastelChime", "ぱすてるSA.ALD", GameEngine.system3, "pastelchime"),
            ("PastelChime2", "ぱすてる２.ain", GameEngine.system4, "pastelchime2"),
            ("DALK", "DALK_SA.ALD", GameEngine.system3, "dalk"),
            ("NingenGari", "人間狩りSA.ALD", GameEngine.system3, "ningengari"),
            ("UnknownHitogari", "人狩SA.ALD", GameEngine.system3, "ningengari"),
            ("PaschaCpp", "ぱすてる＋.ain", GameEngine.system4, "paschacpp"),
            ("Pascha3", "パステルチャイム３.ain", GameEngine.system4, "pascha3"),
            ("Mamatoto", "ママトトSA.ALD", GameEngine.system3, "mamatoto"),
            ("OnlyYouReCross", "オンリーSA.ALD", GameEngine.system3, "onlyyourecross"),
            ("Mamorigami", "守神SA.ALD", GameEngine.system3, "mamorigami"),
            ("GakuenHyouryuu", "学園漂流SA.ALD", GameEngine.system3, "gakuenhyouryuu"),
            ("MaidNoSusume", "メイドSA.ALD", GameEngine.system3, "maidnosusume"),
            ("DalkGaiden", "ＤＡＬＫ外伝.ain", GameEngine.system4, "dalkgaiden"),
            ("Mamanyonyo", "ままにょにょ.ain", GameEngine.system4, "mamanyonyo"),
            ("MajoNoShokuzai", "魔女の贖罪.ain", GameEngine.system4, "majonoshokuzai"),
            ("Saboten", "よくばりサボテン.ain", GameEngine.system4, "saboten"),
            ("DoubleSensei", "だぶる先生らいふ.ain", GameEngine.system4, "doublesensei"),
            ("Ojousama", "お嬢様.ain", GameEngine.system4, "ojousama"),
            ("Edoranze", "エドランゼ.ain", GameEngine.system4, "edoranze"),
            ("Vanish", "ばにしゅ！.ain", GameEngine.system4, "vanish"),
            ("Hokenshitsu", "僕だけの保健室.ain", GameEngine.system4, "hokenshitsu"),
            ("Kamunagara", "神武.ain", GameEngine.system4, "kamunagara"),
            ("Manana1", "まななＶＯＬ１.ain", GameEngine.system4, "manana1"),
            ("Manana2", "まななＶＯＬ２.ain", GameEngine.system4, "manana2"),
            ("Manana3", "まななＶＯＬ３.ain", GameEngine.system4, "manana3"),
            ("Manana4", "まななＶＯＬ４.ain", GameEngine.system4, "manana4"),
            ("Manana5", "まななＶＯＬ５.ain", GameEngine.system4, "manana5"),
            ("TsumaSakura", "妻たちの桜貝.ain", GameEngine.system4, "tsumasakura"),
            ("ShamansSanctuary", "まんくちゅ.ain", GameEngine.system4, "shamanssanctuary"),
            ("AliveZ", "ＡｌｉｖｅＺ.ain", GameEngine.system4, "alivez"),
            ("DungeonsDolls", "ドールズ.ain", GameEngine.system4, "dungeonsdolls"),
            ("Suzumiya", "鈴宮刑務娼館.ain", GameEngine.system4, "suzumiya"),
            ("Shimaima", "しまいま.ain", GameEngine.system4, "shimaima"),
            ("DaibanchouGaiden", "大番長外伝.ain", GameEngine.system4, "daibanchougaiden"),
            ("CosplayLemon", "こすぷれれもん.ain", GameEngine.system4, "cosplaylemon"),
            ("WhipHoney", "ほいっぷハニー.ain", GameEngine.system4, "whiphoney"),
            ("Onimusu", "オニむス.ain", GameEngine.system4, "onimusu"),
            ("ProGrx", "ぷろＧＲＸ.ain", GameEngine.system4, "progrx"),
            ("DpsVerN", "でーぴーえすVer_N.ain", GameEngine.system4, "dpsvern"),
            ("Sukiirono", "透色.ain", GameEngine.system4, "sukiirono"),
            ("Girls", "Ｇｉｒｌｓ.ain", GameEngine.system4, "girls"),
            ("Debut", "ＤＥＢＵＴ.ain", GameEngine.system4, "debut"),
            ("HarukaVsEsca", "ハルカVS.ain", GameEngine.system4, "harukavsesca"),
            ("HarukaNinja", "疾風！？忍者大作戦.ain", GameEngine.system4, "harukaninja"),
            ("Megane", "眼鏡のメイと夏休み.ain", GameEngine.system4, "megane"),
            ("RachelSakura", "レイチェルの桜貝.ain", GameEngine.system4, "rachelsakura"),
            ("SabakuNika", "砂漠のニッカ.ain", GameEngine.system4, "sabakunika"),
            ("VanishPalm", "ばにしゅ！番外.ain", GameEngine.system4, "vanishpalm"),
            ("BladeBriders", "burebura.ain", GameEngine.system4, "bladebriders"),
            ("Dorapeko", "どらぺこ！.ain", GameEngine.system4, "dorapeko"),
            ("HaniwaPetit", "ハニワ闇開発室ぷち.ain", GameEngine.system4, "haniwapetit"),
            ("UnknownYakata456", "４５６_SA.ALD", GameEngine.system3, "yakata456"),
            ("UnknownUmi", "蒼海SA.ald", GameEngine.system3, "uminiochite"),
            ("UnknownGakuen2", "戦記２SA.ALD", GameEngine.system3, "gakuenhyouryuu2"),
            ("UnknownYousei", "妖精SA.ald", GameEngine.system3, "yousei"),
            ("UnknownTobira", "［扉］SA.ALD", GameEngine.system3, "tobira"),
            ("UnknownBuroburo", "壁SA.ALD", GameEngine.system3, "buroburo"),
            ("UnknownKudakero", "当砕SA.ALD", GameEngine.system3, "kudakero"),
            ("UnknownCarol", "キャロルsa.ald", GameEngine.system3, "carol"),
            ("UnknownOthellot", "おせろっとSA.ALD", GameEngine.system3, "othellot"),
            ("UnknownMasquerade", "MQN_sa.ald", GameEngine.system3, "masquerade"),
            ("UnknownDekirukana", "できSA.ALD", GameEngine.system3, "dekirukana"),
            ("UnknownTatakikoroshi", "叩き殺しSA.ALD", GameEngine.system3, "tatakikoroshi"),
            ("UnknownBalloonPop", "風船_SA.ALD", GameEngine.system3, "balloonpop"),
            ("UnknownSelfGame", "SelfSA.ald", GameEngine.system3, "selfgame"),
            ("MomoiroGuardian", "ももんが.ain", GameEngine.system4, "momoiroguardian"),
            ("Rance1Classic", "RANCESA.ALD", GameEngine.system3, "rance1classic"),
            ("Rance2Classic", "RANCE2SA.ALD", GameEngine.system3, "rance2classic"),
            ("Rance3Classic", "RANCE3SA.ALD", GameEngine.system3, "rance3classic")
        ] {
            let gDir = root.appendingPathComponent(dirName)
            try files.createDirectory(at: gDir, withIntermediateDirectories: true)
            try Data().write(to: gDir.appendingPathComponent(marker))
            precondition(GameLibrary.isGame(gDir))
            let g = Game(url: gDir)
            precondition(g.engine == expectedEngine && g.artworkKey == expectedKey)
        }
        for (dirName, legacyId, cgFile, expectedName, expectedKey, checkFn) in [
            ("GakuenKING", "gakuen_king", "ACG.DAT", "学园KING", "gakuenking", GameLibrary.isGakuenKing as (URL) -> Bool),
            ("OnlyYou", "onlyyou", "ACG.DAT", "Only You 世纪末的朱丽叶们", "onlyyou", GameLibrary.isOnlyYou as (URL) -> Bool),
            ("AyumiChan", "ayumi_cd", "ACG0.DAT", "步美物语", "ayumi", GameLibrary.isAyumi as (URL) -> Bool),
            ("DpsAll", "dps_all", "ACG.DAT", "D.P.S. 全部", "dpsall", GameLibrary.isDpsAll as (URL) -> Bool),
            ("ProstudentG", "prog_cd", "ACG.DAT", "职业学生G", "prostudentg", GameLibrary.isProstudentG as (URL) -> Bool),
            ("Yakata3", "yakata3_cd", "ACG.DAT", "爱丽丝之馆3", "yakata3", GameLibrary.isYakata3 as (URL) -> Bool),
            ("AmbivalenZ", "ambivalenz_cd", "ACG.DAT", "AmbivalenZ -二律背反-", "ambivalenz", GameLibrary.isAmbivalenz as (URL) -> Bool),
            ("FunnyBee", "funnybee_cd", "ACG.DAT", "宇宙快盗Funny Bee", "funnybee", GameLibrary.isFunnyBee as (URL) -> Bool),
            ("Toushin2Sp", "toushin2_sp", "ACG.DAT", "斗神都市II 然后，从那以后…", "toushin2sp", GameLibrary.isToushin2Sp as (URL) -> Bool),
            ("MugenHouyou", "mugen", "ACG.DAT", "梦幻泡影", "mugenhouyou", GameLibrary.isMugenHouyou as (URL) -> Bool),
            ("OtomeSenki", "otome", "ACG.DAT", "乙女战记", "otomesenki", GameLibrary.isOtomeSenki as (URL) -> Bool)
        ] {
            let gDir = root.appendingPathComponent(dirName)
            try files.createDirectory(at: gDir, withIntermediateDirectories: true)
            try Data().write(to: gDir.appendingPathComponent("ADISK.DAT"))
            try Data().write(to: gDir.appendingPathComponent(cgFile))
            try Data("game = \(legacyId)\n".utf8).write(to: gDir.appendingPathComponent("system3.ini"))
            precondition(GameLibrary.isGame(gDir) && checkFn(gDir))
            let g = Game(url: gDir)
            precondition(g.engine == .legacySystem3 && g.displayName == expectedName && g.artworkKey == expectedKey)
        }
        let reCrossDir = root.appendingPathComponent("OnlyYou Re-Cross")
        try files.createDirectory(at: reCrossDir, withIntermediateDirectories: true)
        try Data().write(to: reCrossDir.appendingPathComponent("オンリーSA.ALD"))
        precondition(GameLibrary.isGame(reCrossDir) && Game(url: reCrossDir).artworkKey == "onlyyourecross")
        func make256Bytes(crc32 target: UInt32) -> Data {
            var buf = [UInt8](repeating: 0, count: 256)
            var table = [UInt32](repeating: 0, count: 256)
            var rev = [Int](repeating: 0, count: 256)
            for i in 0..<256 {
                var v = UInt32(i)
                for _ in 0..<8 { v = (v & 1) != 0 ? (v >> 1) ^ 0xedb88320 : (v >> 1) }
                table[i] = v
                rev[Int(v >> 24)] = i
            }
            var forward: UInt32 = 0xffffffff
            for i in 0..<252 { forward = (forward >> 8) ^ table[Int((forward ^ UInt32(buf[i])) & 0xff)] }
            var r = target ^ 0xffffffff
            var idx = [Int](repeating: 0, count: 4)
            for i in stride(from: 3, through: 0, by: -1) {
                idx[i] = rev[Int(r >> 24)]
                r = (r ^ table[idx[i]]) << 8
            }
            for i in 0..<4 {
                let b = UInt8((forward ^ UInt32(idx[i])) & 0xff)
                buf[252 + i] = b
                forward = (forward >> 8) ^ table[Int((forward ^ UInt32(b)) & 0xff)]
            }
            return Data(buf)
        }
        for (dirName, crc, cgFile, expectedName, expectedKey, checkFn) in [
            ("UnknownFolder1", UInt32(0xd1bf243b), "ACG.DAT", "学园KING", "gakuenking", GameLibrary.isGakuenKing as (URL) -> Bool),
            ("UnknownFolder2", UInt32(0x832aeb97), "ACG.DAT", "Only You 世纪末的朱丽叶们", "onlyyou", GameLibrary.isOnlyYou as (URL) -> Bool),
            ("UnknownFolder3", UInt32(0xd2bed9ee), "ACG0.DAT", "步美物语", "ayumi", GameLibrary.isAyumi as (URL) -> Bool),
            ("UnknownFolder3FD", UInt32(0x4e2fed2a), "ACG.DAT", "步美物语", "ayumi", GameLibrary.isAyumi as (URL) -> Bool),
            ("UnknownFolder4", UInt32(0xd48b4ec6), "ACG.DAT", "D.P.S. 全部", "dpsall", GameLibrary.isDpsAll as (URL) -> Bool),
            ("UnknownFolder5", UInt32(0xfb0e4a63), "ACG.DAT", "职业学生G", "prostudentg", GameLibrary.isProstudentG as (URL) -> Bool),
            ("UnknownFolder5FD", UInt32(0x5ffbfee7), "ACG.DAT", "职业学生G", "prostudentg", GameLibrary.isProstudentG as (URL) -> Bool),
            ("UnknownFolder6", UInt32(0x7f8f5e2a), "ACG.DAT", "爱丽丝之馆3", "yakata3", GameLibrary.isYakata3 as (URL) -> Bool),
            ("UnknownFolder6FD", UInt32(0x58ebcc99), "ACG.DAT", "爱丽丝之馆3", "yakata3", GameLibrary.isYakata3 as (URL) -> Bool),
            ("UnknownFolder7", UInt32(0x4b10db69), "ACG.DAT", "AmbivalenZ -二律背反-", "ambivalenz", GameLibrary.isAmbivalenz as (URL) -> Bool),
            ("UnknownFolder7FD", UInt32(0xa6b48dfe), "ACG.DAT", "AmbivalenZ -二律背反-", "ambivalenz", GameLibrary.isAmbivalenz as (URL) -> Bool),
            ("UnknownFolder8", UInt32(0xe14e3971), "ACG.DAT", "宇宙快盗Funny Bee", "funnybee", GameLibrary.isFunnyBee as (URL) -> Bool),
            ("UnknownFolder8FD", UInt32(0x731267fa), "ACG.DAT", "宇宙快盗Funny Bee", "funnybee", GameLibrary.isFunnyBee as (URL) -> Bool),
            ("UnknownFolder9", UInt32(0x2172c7b2), "ACG.DAT", "斗神都市II 然后，从那以后…", "toushin2sp", GameLibrary.isToushin2Sp as (URL) -> Bool),
            ("UnknownFolder10", UInt32(0xbb27d1ba), "ACG.DAT", "梦幻泡影", "mugenhouyou", GameLibrary.isMugenHouyou as (URL) -> Bool),
            ("UnknownFolder11", UInt32(0x49a4db15), "ACG.DAT", "乙女战记", "otomesenki", GameLibrary.isOtomeSenki as (URL) -> Bool)
        ] {
            let cDir = root.appendingPathComponent(dirName)
            try files.createDirectory(at: cDir, withIntermediateDirectories: true)
            try make256Bytes(crc32: crc).write(to: cDir.appendingPathComponent("ADISK.DAT"))
            try Data().write(to: cDir.appendingPathComponent(cgFile))
            precondition(GameLibrary.isGame(cDir) && checkFn(cDir))
            let g = Game(url: cDir)
            precondition(g.engine == .legacySystem3 && g.displayName == expectedName && g.artworkKey == expectedKey)
        }
        // Wave 7 D.P.S. SG set 1/2/3 ADISK+BDISK CRC32 detection (even under opaque folder names)
        for (dirName, acrc, bcrc, expectedName, expectedKey) in [
            ("OpaqueSg1A", UInt32(0xab4cda48), UInt32(0xe405d57c), "D.P.S. SG 飞翔的梦", "dpssgfahren"),
            ("OpaqueSg1B", UInt32(0xab4cda48), UInt32(0x23e67d18), "D.P.S. SG 家庭教师是美妙的工作", "dpssgkatei"),
            ("OpaqueSg1C", UInt32(0xab4cda48), UInt32(0x2ec116f2), "D.P.S. SG 信长的淫谋", "dpssgnobunaga"),
            ("OpaqueSg2A", UInt32(0xab4cda48), UInt32(0x41fe8b3d), "D.P.S. SG set2 古董屋", "dpssg2antique"),
            ("OpaqueSg2B", UInt32(0xab4cda48), UInt32(0x6b562c09), "D.P.S. SG set2 不妙的内科体检再临", "dpssg2ikenai"),
            ("OpaqueSg2C", UInt32(0xab4cda48), UInt32(0x1098e78c), "D.P.S. SG set2 朱红之夜", "dpssg2akai"),
            ("OpaqueSg3A", UInt32(0xb77ae133), UInt32(0xa3228b6c), "D.P.S. SG set3 Rabbit P4P", "dpssg3rabbit"),
            ("OpaqueSg3B", UInt32(0xb77ae133), UInt32(0x09b4448a), "D.P.S. SG set3 新婚物语", "dpssg3shinkon"),
            ("OpaqueSg3C", UInt32(0xb77ae133), UInt32(0xbc4525d8), "D.P.S. SG set3 毕业", "dpssg3sotsugyou")
        ] {
            let sgDir = root.appendingPathComponent(dirName)
            try files.createDirectory(at: sgDir, withIntermediateDirectories: true)
            try make256Bytes(crc32: acrc).write(to: sgDir.appendingPathComponent("ADISK.DAT"))
            try make256Bytes(crc32: bcrc).write(to: sgDir.appendingPathComponent("BDISK.DAT"))
            try Data().write(to: sgDir.appendingPathComponent("ACG.DAT"))
            precondition(GameLibrary.isGame(sgDir))
            let g = Game(url: sgDir)
            precondition(g.engine == .legacySystem3 && g.displayName == expectedName && g.artworkKey == expectedKey)
        }
        // Collision guard: Classic Rance 1/2/3 System 3.x must never collide with System 4 remakes or Rance 1 Digest
        let classicR1Opaque = root.appendingPathComponent("OpaqueR1")
        try files.createDirectory(at: classicR1Opaque, withIntermediateDirectories: true)
        try Data().write(to: classicR1Opaque.appendingPathComponent("RANCESA.ALD"))
        precondition(Game(url: classicR1Opaque).artworkKey == "rance1classic")
        let remakeR1 = root.appendingPathComponent("Rance01RemakeCheck")
        try files.createDirectory(at: remakeR1, withIntermediateDirectories: true)
        try Data().write(to: remakeR1.appendingPathComponent("Rance01.ain"))
        precondition(Game(url: remakeR1).artworkKey == "rance01")
        // Collision guards: Sengoku Rance Sanbiki vs Sengoku Rance; KaeruAlice vs Kaerunyo
        let sanbikiTitleDir = root.appendingPathComponent("戦国ランス～三匹が斬ったり突いたり燃やしたり～")
        try files.createDirectory(at: sanbikiTitleDir, withIntermediateDirectories: true)
        try Data().write(to: sanbikiTitleDir.appendingPathComponent("GBK.ain"))
        precondition(Game(url: sanbikiTitleDir).artworkKey == "sanbiki")
        let kaeruAliceDir = root.appendingPathComponent("かえるにょ国にょアリス")
        try files.createDirectory(at: kaeruAliceDir, withIntermediateDirectories: true)
        try Data().write(to: kaeruAliceDir.appendingPathComponent("System39.ain"))
        precondition(Game(url: kaeruAliceDir).artworkKey == "kaerualice")
        let erumeiMainDir = root.appendingPathComponent("UnknownErumei1")
        try files.createDirectory(at: erumeiMainDir, withIntermediateDirectories: true)
        try Data().write(to: erumeiMainDir.appendingPathComponent("エルメイフラワー.ain"))
        try Data(repeating: 1, count: 1803).write(to: erumeiMainDir.appendingPathComponent("エルメイフラワーWA.wai"))
        precondition(Game(url: erumeiMainDir).artworkKey == "erumeiflower")
        let erumeiWakareDir = root.appendingPathComponent("UnknownErumei2")
        try files.createDirectory(at: erumeiWakareDir, withIntermediateDirectories: true)
        try Data().write(to: erumeiWakareDir.appendingPathComponent("エルメイフラワー.ain"))
        try Data(repeating: 1, count: 99).write(to: erumeiWakareDir.appendingPathComponent("エルメイフラワーWA.wai"))
        precondition(Game(url: erumeiWakareDir).artworkKey == "erumeiwakare")
        let vanish2010Dir = root.appendingPathComponent("ばにしゅ！～この手のひらにおっぱいを～")
        try files.createDirectory(at: vanish2010Dir, withIntermediateDirectories: true)
        try Data().write(to: vanish2010Dir.appendingPathComponent("System40.ini"))
        precondition(Game(url: vanish2010Dir).artworkKey == "vanishpalm")
        let harukaVsDir = root.appendingPathComponent("超昂閃忍ハルカ ハルカVSエスカレイヤー")
        try files.createDirectory(at: harukaVsDir, withIntermediateDirectories: true)
        try Data().write(to: harukaVsDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: harukaVsDir.appendingPathComponent("HarukaDLL.inc"))
        try Data().write(to: harukaVsDir.appendingPathComponent("ハルカVS.ain"))
        precondition(Game(url: harukaVsDir).artworkKey == "harukavsesca")
        let harukaNinjaDir = root.appendingPathComponent("超昂閃忍ハルカ ―疾風！？忍者大作戦―")
        try files.createDirectory(at: harukaNinjaDir, withIntermediateDirectories: true)
        try Data().write(to: harukaNinjaDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: harukaNinjaDir.appendingPathComponent("HarukaDLL.inc"))
        try Data().write(to: harukaNinjaDir.appendingPathComponent("疾風！？忍者大作戦.ain"))
        precondition(Game(url: harukaNinjaDir).artworkKey == "harukaninja")
        let daibanchouGaidenDir = root.appendingPathComponent("大番長外伝")
        try files.createDirectory(at: daibanchouGaidenDir, withIntermediateDirectories: true)
        try Data().write(to: daibanchouGaidenDir.appendingPathComponent("System40.ini"))
        precondition(Game(url: daibanchouGaidenDir).artworkKey == "daibanchougaiden")
        for (folderName, expectedArtwork) in [
            ("超昂闪忍遥", "haruka"),
            ("超昂閃忍遥", "haruka"),
            ("超昂闪忍", "haruka"),
            ("超昂神骑", "ixseal"),
            ("超昂神騎", "ixseal"),
            ("妻管严", "tsumashibori"),
            ("榨精人妻", "tsumashibori"),
            ("兰斯06", "rance06"),
            ("兰斯08", "rance08"),
            ("兰斯09", "rance09"),
            ("兰斯06后日谈", "rance6after"),
        ] {
            let aliasDir = root.appendingPathComponent("cn-alias-\(folderName)")
            try files.createDirectory(at: aliasDir, withIntermediateDirectories: true)
            try Data().write(to: aliasDir.appendingPathComponent("System40.ini"))
            precondition(Game(url: aliasDir).artworkKey == expectedArtwork, "\(folderName) -> \(expectedArtwork)")
        }
        let kamunagara2Dir = root.appendingPathComponent("神武 第弐話")
        try files.createDirectory(at: kamunagara2Dir, withIntermediateDirectories: true)
        try Data().write(to: kamunagara2Dir.appendingPathComponent("System40.ini"))
        precondition(Game(url: kamunagara2Dir).artworkKey == nil)
        let hiyoko2Dir = root.appendingPathComponent("UnknownHiyoko2")
        try files.createDirectory(at: hiyoko2Dir, withIntermediateDirectories: true)
        try Data().write(to: hiyoko2Dir.appendingPathComponent("sa.ald"))
        try Data().write(to: hiyoko2Dir.appendingPathComponent("piyod.dat"))
        precondition(Game(url: hiyoko2Dir).engine == .system3 && Game(url: hiyoko2Dir).artworkKey == "hiyoko2")
        let progOmakeDir = root.appendingPathComponent("UnknownProgOmake")
        try files.createDirectory(at: progOmakeDir, withIntermediateDirectories: true)
        try make256Bytes(crc32: 0xfb0e4a63).write(to: progOmakeDir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: progOmakeDir.appendingPathComponent("ACG.DAT"))
        try Data("[config]\ngame = prog_omake\n".utf8).write(to: progOmakeDir.appendingPathComponent("system3.ini"))
        precondition(Game(url: progOmakeDir).engine == .legacySystem3 && Game(url: progOmakeDir).artworkKey == "progomake")
        let sdpsTonoDir = root.appendingPathComponent("UnknownSdpsTono")
        try files.createDirectory(at: sdpsTonoDir, withIntermediateDirectories: true)
        try make256Bytes(crc32: 0xc7a20cdf).write(to: sdpsTonoDir.appendingPathComponent("ADISK.DAT"))
        try make256Bytes(crc32: 0xbb1edff1).write(to: sdpsTonoDir.appendingPathComponent("BDISK.DAT"))
        try Data().write(to: sdpsTonoDir.appendingPathComponent("ACG.DAT"))
        precondition(Game(url: sdpsTonoDir).engine == .legacySystem3 && Game(url: sdpsTonoDir).artworkKey == "sdpstono")
        let sdpsKaizokuDir = root.appendingPathComponent("UnknownSdpsKaizoku")
        try files.createDirectory(at: sdpsKaizokuDir, withIntermediateDirectories: true)
        try make256Bytes(crc32: 0xc7a20cdf).write(to: sdpsKaizokuDir.appendingPathComponent("ADISK.DAT"))
        try make256Bytes(crc32: 0xf81829e3).write(to: sdpsKaizokuDir.appendingPathComponent("BDISK.DAT"))
        try Data().write(to: sdpsKaizokuDir.appendingPathComponent("ACG.DAT"))
        precondition(Game(url: sdpsKaizokuDir).engine == .legacySystem3 && Game(url: sdpsKaizokuDir).artworkKey == "sdpskaizoku")
        let ayumiLiveCrcDir = root.appendingPathComponent("UnknownAyumiLive")
        try files.createDirectory(at: ayumiLiveCrcDir, withIntermediateDirectories: true)
        try make256Bytes(crc32: 0x00d15a2b).write(to: ayumiLiveCrcDir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: ayumiLiveCrcDir.appendingPathComponent("ACG3.DAT"))
        precondition(Game(url: ayumiLiveCrcDir).engine == .legacySystem3 && Game(url: ayumiLiveCrcDir).artworkKey == "ayumilive")
        let yakata3KanaDir = root.appendingPathComponent("アリスの館3")
        try files.createDirectory(at: yakata3KanaDir, withIntermediateDirectories: true)
        try Data().write(to: yakata3KanaDir.appendingPathComponent("ADISK.DAT"))
        try Data().write(to: yakata3KanaDir.appendingPathComponent("ACG.DAT"))
        precondition(Game(url: yakata3KanaDir).artworkKey == "yakata3")
        print("PASS: empty library, INI/AIN launch targets, deterministic multiple AINs, missing/invalid targets, import, duplicate rejection, deletion, invalid import")
        func run(_ executable: String, _ arguments: [String]) throws {
            let process = Process()
            process.executableURL = URL(fileURLWithPath: executable)
            process.arguments = arguments
            let output = Pipe()
            process.standardOutput = output
            process.standardError = output
            try process.run()
            let data = output.fileHandleForReading.readDataToEndOfFile()
            process.waitUntilExit()
            precondition(process.terminationStatus == 0, String(decoding: data, as: UTF8.self))
        }
        func makeArchive(_ directory: URL, name: String, format: String = "zip") throws -> URL {
            let archive = root.appendingPathComponent(name)
            var arguments = ["--format", format, "-cf", archive.path, "-C", directory.path, "."]
            if name.hasSuffix(".gz") { arguments.insert("-z", at: 0) }
            try run((ProcessInfo.processInfo.environment["BSDTAR"] ?? "/opt/homebrew/opt/libarchive/bin/bsdtar"), arguments)
            return archive
        }
        let games = documents.appendingPathComponent("Games")
        func importArchive(_ archive: URL, expected: String?, error: String? = nil) throws {
            library.importArchive(archive)
            precondition(library.importing)
            awaitImport()
            precondition(library.error == error, library.error ?? "Expected an error")
            precondition(library.importProgress.isEmpty)
            if let expected {
                precondition(library.games.contains { $0.name == expected }, "Expected \(expected), found \(library.games.map(\.name))")
                let body = try Data(contentsOf: games.appendingPathComponent(expected + "/dummy.dat"))
                precondition(body == Data("payload".utf8))
            }
            let leftovers = try files.contentsOfDirectory(atPath: games.path).filter { $0.hasPrefix(".import-") }
            precondition(leftovers.isEmpty, "Temporary import stages must always be removed")
            precondition(files.fileExists(atPath: archive.path), "Picked source must not be consumed")
        }
        let top = root.appendingPathComponent("top")
        try files.createDirectory(at: top, withIntermediateDirectories: true)
        try Data().write(to: top.appendingPathComponent("System40.ini"))
        try Data("payload".utf8).write(to: top.appendingPathComponent("dummy.dat"))
        let topZip = try makeArchive(top, name: "Archive Top.zip")
        try importArchive(topZip, expected: "Archive Top")
        let beforeDuplicate = library.games.count
        try importArchive(topZip, expected: "Archive Top", error: LibraryError.alreadyExists.localizedDescription)
        precondition(library.games.count == beforeDuplicate)
        let sub = root.appendingPathComponent("sub")
        try files.createDirectory(at: sub, withIntermediateDirectories: true)
        try files.copyItem(at: top, to: sub.appendingPathComponent("游戏子目录"))
        let subZip = try makeArchive(sub, name: "ignored-name.zip")
        try importArchive(subZip, expected: "游戏子目录")
        // Prefer the shallowest root, then deterministic path order at that depth.
        try files.createDirectory(at: sub.appendingPathComponent("a"), withIntermediateDirectories: true)
        try files.copyItem(at: top, to: sub.appendingPathComponent("a/deeper"))
        try files.copyItem(at: top, to: sub.appendingPathComponent("A-first"))
        let ordered = try makeArchive(sub, name: "ordered.zip")
        try importArchive(ordered, expected: "A-first")
        let isoContents = root.appendingPathComponent("disc-files")
        try files.createDirectory(at: isoContents, withIntermediateDirectories: true)
        let image = isoContents.appendingPathComponent("game.iso")
        try run("/usr/bin/hdiutil", ["makehybrid", "-iso", "-joliet", "-o", image.path, top.path])
        let nested = try makeArchive(isoContents, name: "Nested Disc.tar.gz", format: "gnutar")
        try importArchive(nested, expected: "Nested Disc")
        let discAndPatch = root.appendingPathComponent("disc-and-patch")
        let patchFiles = root.appendingPathComponent("patch-files")
        try files.createDirectory(at: discAndPatch, withIntermediateDirectories: true)
        try files.createDirectory(at: patchFiles, withIntermediateDirectories: true)
        try files.copyItem(at: image, to: discAndPatch.appendingPathComponent("game.iso"))
        try Data().write(to: patchFiles.appendingPathComponent("patch.ain"))
        try Data("patch without base game".utf8).write(to: patchFiles.appendingPathComponent("dummy.dat"))
        let imageSize = try image.resourceValues(forKeys: [.fileSizeKey]).fileSize!
        try Data((0..<(imageSize + 65536)).map { _ in UInt8.random(in: 0...255) }).write(to: patchFiles.appendingPathComponent("padding.dat"))
        let patchZip = try makeArchive(patchFiles, name: "larger-patch.zip")
        let patchSize = try patchZip.resourceValues(forKeys: [.fileSizeKey]).fileSize!
        precondition(patchSize > imageSize)
        try files.copyItem(at: patchZip, to: discAndPatch.appendingPathComponent("patch.zip"))
        let discWithPatch = try makeArchive(discAndPatch, name: "Disc with Patch.zip")
        try importArchive(discWithPatch, expected: "Disc with Patch")
        let invalid = root.appendingPathComponent("not-game")
        try files.createDirectory(at: invalid, withIntermediateDirectories: true)
        try Data("readme".utf8).write(to: invalid.appendingPathComponent("readme.txt"))
        let invalidZip = try makeArchive(invalid, name: "invalid.zip")
        let candidates = root.appendingPathComponent("candidates")
        try files.createDirectory(at: candidates, withIntermediateDirectories: true)
        try files.copyItem(at: topZip, to: candidates.appendingPathComponent("game.zip"))
        try Data((0..<65536).map { _ in UInt8.random(in: 0...255) }).write(to: invalid.appendingPathComponent("padding.dat"))
        let decoy = try makeArchive(invalid, name: "decoy.zip")
        try files.copyItem(at: decoy, to: candidates.appendingPathComponent("decoy.zip"))
        try Data(repeating: 0xFF, count: 131072).write(to: candidates.appendingPathComponent("broken.zip"))
        let siblings = try makeArchive(candidates, name: "Multiple Candidates.zip")
        try importArchive(siblings, expected: "Multiple Candidates")
        let beforeInvalid = library.games.count
        try importArchive(invalidZip, expected: nil, error: LibraryError.archiveNotGame.localizedDescription)
        precondition(library.games.count == beforeInvalid)
        let bad = root.appendingPathComponent("bad.zip")
        try Data("broken archive".utf8).write(to: bad)
        library.importArchive(bad)
        awaitImport()
        precondition(library.error?.hasPrefix("解压失败") == true)
        let remaining = try files.contentsOfDirectory(atPath: games.path)
        precondition(!remaining.contains { $0.hasPrefix(".import-") })
        print("PASS: archive-root naming, single game folder, shallowest/deterministic roots, tar.gz → ISO → game, duplicate rejection, no-game/corrupt errors, source preservation and stage cleanup")

        // Directory cloning & name validation checks (Rance 10 multi-version MOD / vanilla switch)
        let r10Src = games.appendingPathComponent("Rance10", isDirectory: true)
        try files.createDirectory(at: r10Src, withIntermediateDirectories: true)
        try Data("GameName = \"Rance10\"\n".utf8).write(to: r10Src.appendingPathComponent("AliceStart.ini"))
        try Data("MOD".utf8).write(to: r10Src.appendingPathComponent("Rance10.ain"))
        try Data("VANILLA".utf8).write(to: r10Src.appendingPathComponent("Rance10.ain.vanilla.bak"))
        try Data("stale".utf8).write(to: r10Src.appendingPathComponent(".mod_apply_1.tmp"))
        library.refresh()
        guard let r10Game = library.games.first(where: { $0.name == "Rance10" }) else {
            preconditionFailure("Expected Rance10 game in library")
        }
        precondition(r10Game.artworkKey == "rance10")
        precondition(library.suggestNextDirectoryName(basePrefix: "Rance10") == "Rance10-1")
        if case .valid(let trimmed) = library.validateNewDirectoryName("  Rance10-原版  ") {
            precondition(trimmed == "Rance10-原版")
        } else {
            preconditionFailure("Expected valid directory name")
        }
        for badName in ["", "   ", ".hidden", "..", "a/b", "a:b", "rance10"] {
            if case .valid = library.validateNewDirectoryName(badName) {
                preconditionFailure("Expected invalid directory name: \(badName)")
            }
        }
        var clonedGame: Game?
        library.cloneDirectory(from: r10Game, named: "Rance10-原版", transformStage: { stage in
            let bak = stage.appendingPathComponent("Rance10.ain.vanilla.bak")
            let ain = stage.appendingPathComponent("Rance10.ain")
            try files.removeItem(at: ain)
            try files.moveItem(at: bak, to: ain)
        }) { created in
            clonedGame = created
        }
        awaitImport()
        precondition(library.error == nil, library.error ?? "Clone failed")
        precondition(clonedGame?.name == "Rance10-原版")
        let clonedDir = games.appendingPathComponent("Rance10-原版")
        throwingCheck((try Data(contentsOf: clonedDir.appendingPathComponent("Rance10.ain"))) == Data("VANILLA".utf8))
        precondition(!files.fileExists(atPath: clonedDir.appendingPathComponent("Rance10.ain.vanilla.bak").path))
        precondition(!files.fileExists(atPath: clonedDir.appendingPathComponent(".mod_apply_1.tmp").path))
        throwingCheck((try Data(contentsOf: r10Src.appendingPathComponent("Rance10.ain"))) == Data("MOD".utf8))
        precondition(library.suggestNextDirectoryName(basePrefix: "Rance10") == "Rance10-1")
        library.cloneDirectory(from: r10Game, named: "Rance10-1")
        awaitImport()
        precondition(library.error == nil)
        precondition(library.suggestNextDirectoryName(basePrefix: "Rance10") == "Rance10-2")
        // Renamed copy whose folder name collides with another game's alias (e.g. "Reboot") must remain Rance 10.
        var renamedR10: Game?
        library.cloneDirectory(from: r10Game, named: "Rance10-Reboot") { created in
            renamedR10 = created
        }
        awaitImport()
        precondition(library.error == nil)
        precondition(renamedR10?.artworkKey == "rance10")
        let cloneLeftovers = try files.contentsOfDirectory(atPath: games.path).filter { $0.hasPrefix(".import-") }
        precondition(cloneLeftovers.isEmpty, "Clone staging directories must be cleaned up")
        print("PASS: Rance 10 directory naming, validation, cloning with clean-vanilla transform, and stage cleanup")

        // Sengoku Rance multi-directory cloning, alias-collision classification, and isolated save directories
        let srSrc = games.appendingPathComponent("SengokuRance", isDirectory: true)
        try files.createDirectory(at: srSrc, withIntermediateDirectories: true)
        try Data("GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"戦国ランス.ain\"\nSaveFolder = \"SaveDataDSR\"\n".utf8)
            .write(to: srSrc.appendingPathComponent("System40.ini"))
        try Data("GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n".utf8)
            .write(to: srSrc.appendingPathComponent("System40.ini.vanilla.bak"))
        try Data("VANILLA_AIN".utf8).write(to: srSrc.appendingPathComponent("AliceCN.ain"))
        try Data("DSR_AIN".utf8).write(to: srSrc.appendingPathComponent("戦国ランス.ain"))
        try Data("DSR_GA".utf8).write(to: srSrc.appendingPathComponent("戦国ランスGA.ald"))
        try Data("VANILLA_GA".utf8).write(to: srSrc.appendingPathComponent("戦国ランスGA.ald.vanilla.bak"))
        try Data("stale".utf8).write(to: srSrc.appendingPathComponent(".mod_apply_2.tmp"))
        library.refresh()
        guard let srGame = library.games.first(where: { $0.name == "SengokuRance" }) else {
            preconditionFailure("Expected SengokuRance game in library")
        }
        precondition(srGame.artworkKey == "sengokurance")
        precondition(library.suggestNextDirectoryName(basePrefix: "SengokuRance") == "SengokuRance-1")
        // Reserved Dai Sengoku save suffix must be rejected so vanilla clones never share MOD saves
        for reservedName in ["SengokuRance__SaveDataDSR", "mycopy__savedatadsr"] {
            if case .valid = library.validateNewDirectoryName(reservedName) {
                preconditionFailure("Expected reserved DSR suffix name to be rejected: \(reservedName)")
            }
        }
        var srVanillaClone: Game?
        library.cloneDirectory(from: srGame, named: "SengokuRance-原版", transformStage: { stage in
            for base in ["System40.ini", "戦国ランスGA.ald"] {
                let target = stage.appendingPathComponent(base)
                let bak = stage.appendingPathComponent(base + ".vanilla.bak")
                try files.removeItem(at: target)
                try files.moveItem(at: bak, to: target)
            }
            try files.removeItem(at: stage.appendingPathComponent("戦国ランス.ain"))
        }) { created in
            srVanillaClone = created
        }
        awaitImport()
        precondition(library.error == nil, library.error ?? "SengokuRance vanilla clone failed")
        guard let srVanilla = srVanillaClone else {
            preconditionFailure("Expected SengokuRance-原版 clone")
        }
        precondition(srVanilla.name == "SengokuRance-原版")
        precondition(srVanilla.artworkKey == "sengokurance")
        precondition(library.saveDirectoryName(for: srVanilla) == "SengokuRance-原版")
        precondition(!files.fileExists(atPath: srVanilla.url.appendingPathComponent(".mod_apply_2.tmp").path))
        // Renamed Sengoku Rance copy colliding with another game's alias must still classify as sengokurance
        var srAliasClone: Game?
        library.cloneDirectory(from: srGame, named: "SengokuRance-Reboot") { created in
            srAliasClone = created
        }
        awaitImport()
        precondition(library.error == nil)
        guard let srAlias = srAliasClone else {
            preconditionFailure("Expected SengokuRance-Reboot clone")
        }
        precondition(srAlias.artworkKey == "sengokurance")
        precondition(library.saveDirectoryName(for: srAlias) == "SengokuRance-Reboot\(GameLibrary.daiSengokuSaveDirSuffix)")
        print("PASS: Sengoku Rance directory naming, cloning, alias-collision artworkKey, and isolated save directories")

        func fixture(_ base: URL, _ path: String, _ contents: String = "") throws {
            let file = base.appendingPathComponent(path)
            try files.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try Data(contents.utf8).write(to: file)
        }
        func installed(_ path: String) -> Bool { files.fileExists(atPath: games.appendingPathComponent(path).path) }
        func checkContents(_ path: String, _ expected: String) throws {
            let data = try Data(contentsOf: games.appendingPathComponent(path))
            precondition(String(decoding: data, as: UTF8.self) == expected, path)
        }

        let multi = root.appendingPathComponent("Multi Disc Folder")
        try fixture(multi, "Disc1/GAMEDATA/KichikuRanceSA.ald")
        try fixture(multi, "Disc1/GAMEDATA/dummy.dat", "payload")
        try fixture(multi, "Disc1/GAMEDATA/shared.ald", "first")
        try fixture(multi, "Disc1/GAMEDATA/.xsys35rc")
        try fixture(multi, "Disc1/GAMEDATA/System35.exe")
        try fixture(multi, "Disc2/Shared.ALD", "second")
        try fixture(multi, "Disc2/KichikuRanceGA.ald")
        try fixture(multi, "Disc2/DirectX/setup.exe")
        try fixture(multi, "Disc3/GAMEDATA/OtherSA.ald")
        try fixture(multi, "Disc3/GAMEDATA/OtherGA.ald")
        try fixture(multi, "Disc4/GAMEDATA/Other.ain")
        try fixture(multi, "Disc4/GAMEDATA/System40.ini")
        try fixture(multi, "Disc5/GAMEDATA/KichikuRanceSA_CHS.ald")
        try fixture(multi, "Disc5/GAMEDATA/KichikuRanceWA.ald")
        library.importFolder(multi)
        awaitImport()
        precondition(library.error == nil)
        try checkContents("Multi Disc Folder/shared.ald", "first")
        precondition(installed("Multi Disc Folder/KichikuRanceGA.ald") && installed("Multi Disc Folder/.xsys35rc"))
        precondition(installed("Multi Disc Folder/KichikuRanceWA.ald"))
        precondition(!installed("Multi Disc Folder/OtherGA.ald") && !installed("Multi Disc Folder/Other.ain"))
        precondition(library.games.first { $0.name == "Multi Disc Folder" }?.engine == .system3)
        precondition(!installed("Multi Disc Folder/System35.exe") && !installed("Multi Disc Folder/DirectX"))
        precondition(files.fileExists(atPath: multi.appendingPathComponent("Disc1/GAMEDATA/System35.exe").path))

        try importArchive(makeArchive(multi, name: "multi-disc.zip"), expected: "GAMEDATA")
        try checkContents("GAMEDATA/shared.ald", "first")
        precondition(installed("GAMEDATA/KichikuRanceGA.ald") && !installed("GAMEDATA/OtherGA.ald"))
        precondition(installed("GAMEDATA/KichikuRanceWA.ald") && !installed("GAMEDATA/Other.ain"))

        let system4Discs = root.appendingPathComponent("System 4 Discs")
        try fixture(system4Discs, "Disc 1/Install/System40.ini")
        try fixture(system4Discs, "Disc 1/Install/SplitGame.ain")
        try fixture(system4Discs, "Disc 1/Install/dummy.dat", "payload")
        try fixture(system4Discs, "Disc 1/Install/SplitGameCG.afa", "primary")
        try fixture(system4Discs, "Disc 2/GameData/SplitGameCG.afa", "secondary")
        try fixture(system4Discs, "Disc 2/GameData/SplitGameWA.AFA", "audio")
        try fixture(system4Discs, "Disc 2/GameData/OtherGameCG.afa")
        try fixture(system4Discs, "Disc 3/Other/System40.ini")
        try fixture(system4Discs, "Disc 3/Other/Other.ain")
        try fixture(system4Discs, "Disc 3/Other/SplitGameBG.afa")
        try fixture(system4Discs, "Extras/Disc 4/SplitGameBGM.afa")
        library.importFolder(system4Discs)
        awaitImport()
        precondition(library.error == nil)
        try importArchive(makeArchive(system4Discs, name: "system4-discs.zip"), expected: "Install")
        for game in ["System 4 Discs", "Install"] {
            try checkContents("\(game)/SplitGameCG.afa", "primary")
            try checkContents("\(game)/SplitGameWA.AFA", "audio")
            precondition(!installed("\(game)/OtherGameCG.afa"))
            precondition(!installed("\(game)/SplitGameBG.afa"))
            precondition(!installed("\(game)/SplitGameBGM.afa"))
        }
        library.importFolder(system4Discs.appendingPathComponent("Disc 1"))
        awaitImport()
        precondition(library.error == nil)
        try checkContents("Disc 1/SplitGameCG.afa", "primary")
        precondition(!installed("Disc 1/SplitGameWA.AFA"))

        let ixseal = root.appendingPathComponent("Bundled Ixseal")
        try fixture(ixseal, "Game/System40.ini")
        try fixture(ixseal, "Game/Ixseal.ain", "base")
        try fixture(ixseal, "Game/dummy.dat", "payload")
        try fixture(ixseal, "Game/patchCN/Nested/IXSEAL.AIN", "cn patch")
        try fixture(ixseal, "Game/patchCN/Nested/IxsealCG.afa", "patch data")
        try fixture(ixseal, "Game/patchCN/Nested/setup.exe")
        try fixture(ixseal, "Game/SaveData/slot.dat")
        try fixture(ixseal, "UpdateFiles/Files/CommonFiles/Ixseal.ain", "official update")
        try fixture(ixseal, "UpdateFiles/Files/CommonFiles/update.dat", "official data")
        try fixture(ixseal, "Unrelated/CommonFiles/Unrelated.ain")
        try fixture(ixseal, "Unrelated/CommonFiles/must-not-import.dat")

        library.importFolder(ixseal)
        awaitImport()
        precondition(library.error == nil)
        try checkContents("Bundled Ixseal/IXSEAL.AIN", "cn patch")
        precondition(!installed("Bundled Ixseal/patchCN") && !installed("Bundled Ixseal/setup.exe"))

        try importArchive(makeArchive(ixseal, name: "bundled-patch.zip"), expected: "Game")
        try checkContents("Game/Ixseal.ain", "cn patch")
        try checkContents("Game/update.dat", "official data")
        precondition(installed("Game/IxsealCG.afa") && !installed("Game/patchCN") && !installed("Game/SaveData"))
        precondition(!installed("Game/must-not-import.dat"))

        let innerUpdate = root.appendingPathComponent("in-root-update")
        try fixture(innerUpdate, "System40.ini")
        try fixture(innerUpdate, "Ixseal.ain", "base")
        try fixture(innerUpdate, "dummy.dat", "payload")
        try fixture(innerUpdate, "UpdateFiles/Files/CommonFiles/IXSEAL.AIN", "in-root update")
        try fixture(innerUpdate, "UpdateFiles/Files/CommonFiles/update.dat", "official data")
        try fixture(innerUpdate, "Other/UpdateFiles/Files/CommonFiles/Unrelated.ain")
        try fixture(innerUpdate, "Other/UpdateFiles/Files/CommonFiles/must-not-import.dat")
        try fixture(innerUpdate, "Backup/UpdateFiles/Files/CommonFiles/Ixseal.ain", "old backup")
        try fixture(innerUpdate, "Backup/UpdateFiles/Files/CommonFiles/backup-only.dat")
        try fixture(innerUpdate, "Resources/CommonFiles/not-an-update.dat")
        try importArchive(makeArchive(innerUpdate, name: "In-root Update.zip"), expected: "In-root Update")
        try checkContents("In-root Update/Ixseal.ain", "in-root update")
        try checkContents("In-root Update/update.dat", "official data")
        precondition(!installed("In-root Update/must-not-import.dat") && !installed("In-root Update/not-an-update.dat"))
        precondition(!installed("In-root Update/backup-only.dat"))

        let ostCollection = root.appendingPathComponent("ost-token")
        try fixture(ostCollection, "placeholder.txt")
        try files.copyItem(at: makeArchive(top, name: "ProStudentG.zip"), to: ostCollection.appendingPathComponent("ProStudentG.zip"))
        try files.copyItem(at: makeArchive(top, name: "Game - OST.zip"), to: ostCollection.appendingPathComponent("Game - OST.zip"))
        try importArchive(makeArchive(ostCollection, name: "Game with Soundtrack.zip"), expected: "Game with Soundtrack")
        try files.removeItem(at: ostCollection.appendingPathComponent("ProStudentG.zip"))
        try importArchive(makeArchive(ostCollection, name: "Only Soundtrack.zip"), expected: nil, error: LibraryError.archiveNotGame.localizedDescription)

        let rance02 = root.appendingPathComponent("Bundled Rance02")
        try fixture(rance02, "Rance02.ain")
        try fixture(rance02, "InstallSet/InstallData/extra.ald")
        try fixture(rance02, "junk.bak")
        try fixture(rance02, "saved.vanilla.bak")
        library.importFolder(rance02)
        awaitImport()
        precondition(library.error == nil && installed("Bundled Rance02/extra.ald"))
        precondition(!installed("Bundled Rance02/InstallSet") && !installed("Bundled Rance02/junk.bak"))
        precondition(installed("Bundled Rance02/saved.vanilla.bak"))

        let unknown = root.appendingPathComponent("Unknown Installer Scope")
        try fixture(unknown, "MyGame.ain")
        try fixture(unknown, "install.exe")
        try fixture(unknown, "backup.bak")
        library.importFolder(unknown)
        awaitImport()
        precondition(library.error == nil && installed("Unknown Installer Scope/install.exe") && installed("Unknown Installer Scope/backup.bak"))

        let iniWrapper = root.appendingPathComponent("Ini Wrapper Archive")
        try fixture(iniWrapper, "System40.ini", "GameName = \"Wrapper\"\n")
        try fixture(iniWrapper, "RealGame/System40.ini", "GameName = \"Real\"\nCodeName = \"AliceCN.ain\"\n")
        try fixture(iniWrapper, "RealGame/AliceCN.ain", "ain")
        try fixture(iniWrapper, "RealGame/dummy.dat", "payload")
        try importArchive(makeArchive(iniWrapper, name: "IniWrapper.zip"), expected: "RealGame")
        precondition(installed("RealGame/AliceCN.ain"))

        let standaloneWithBonus = root.appendingPathComponent("Standalone With Bonus")
        try fixture(standaloneWithBonus, "MainGame.ain", "main")
        try fixture(standaloneWithBonus, "dummy.dat", "payload")
        try fixture(standaloneWithBonus, "BonusDemo/System40.ini", "GameName = \"Bonus\"\nCodeName = \"Demo.ain\"\n")
        try fixture(standaloneWithBonus, "BonusDemo/Demo.ain", "demo")
        try importArchive(makeArchive(standaloneWithBonus, name: "StandaloneMain.zip"), expected: "StandaloneMain")
        precondition(installed("StandaloneMain/MainGame.ain"))

        let bonusBeforeMain = root.appendingPathComponent("Bonus Before Main")
        try fixture(bonusBeforeMain, "Bonus/Demo.ain", "demo")
        try fixture(bonusBeforeMain, "MainGame/System40.ini", "GameName = \"Main\"\nCodeName = \"Game.ain\"\n")
        try fixture(bonusBeforeMain, "MainGame/Game.ain", "main")
        try fixture(bonusBeforeMain, "MainGame/dummy.dat", "payload")
        try importArchive(makeArchive(bonusBeforeMain, name: "BonusBeforeMain.zip"), expected: "MainGame")
        precondition(installed("MainGame/Game.ain"))

        let readmeWrappedStandalone = root.appendingPathComponent("Readme Wrapped Standalone")
        try fixture(readmeWrappedStandalone, "README.txt", "notes")
        try fixture(readmeWrappedStandalone, "WrappedMain/MainGame.ain", "main")
        try fixture(readmeWrappedStandalone, "WrappedMain/dummy.dat", "payload")
        try fixture(readmeWrappedStandalone, "WrappedMain/BonusDemo/System40.ini", "GameName = \"Bonus\"\nCodeName = \"Demo.ain\"\n")
        try fixture(readmeWrappedStandalone, "WrappedMain/BonusDemo/Demo.ain", "demo")
        try importArchive(makeArchive(readmeWrappedStandalone, name: "ReadmeWrapped.zip"), expected: "WrappedMain")
        precondition(installed("WrappedMain/MainGame.ain"))
        for catalogID in ["kichikuou", "rance02", "ixseal", "galzoo"] {
            library.setSelectedInstallation(nil, for: catalogID)
        }
        print("PASS: multi-disc folder and archive assembly, patch priority and AIN guard, installer cleanup, companion data, source preservation")
    }

    static func checkDisplayScales() {
        let suite = "AliceHub.DisplayScaleChecks.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let font = GameDisplayScale.font
        let scrollbar = GameDisplayScale.scrollbar
        precondition(font.percent(for: "第一款", defaults: defaults) == 100)
        precondition(scrollbar.percent(for: "第一款", defaults: defaults) == 100)
        font.save(180, for: "第一款", defaults: defaults)
        scrollbar.save(325, for: "第一款", defaults: defaults)
        font.save(50, for: "第二款", defaults: defaults)
        let reopened = UserDefaults(suiteName: suite)!
        precondition(font.percent(for: "第一款", defaults: reopened) == 160)
        precondition(scrollbar.percent(for: "第一款", defaults: reopened) == 300)
        precondition(font.percent(for: "第二款", defaults: reopened) == 75)
        precondition(scrollbar.percent(for: "第二款", defaults: reopened) == 100)
        scrollbar.save(90, for: "第一款", defaults: reopened)
        font.save(100, for: "第一款", defaults: reopened)
        precondition(font.percent(for: "第一款", defaults: reopened) == 100)
        precondition(scrollbar.percent(for: "第一款", defaults: reopened) == 100)
        precondition(font.percent(for: "第二款", defaults: reopened) == 75)
        precondition(font.step == 5 && scrollbar.step == 10)
        print("PASS: per-game font and scrollbar scales, persistence, bounds, defaults and reset")
    }

    static func checkHubTools() throws {
        precondition(HubLanguage.system.resolved(preferredLanguages: ["fr-FR", "ja-JP"]) == .japanese)
        precondition(HubLanguage.system.resolved(preferredLanguages: ["zh-Hant-TW"]) == .traditionalChinese)
        precondition(HubLanguage.system.resolved(preferredLanguages: ["de-DE"]) == .english)
        let translations = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".bundle")
        defer { try? FileManager.default.removeItem(at: translations) }
        let hans = translations.appendingPathComponent("zh-Hans.lproj")
        try FileManager.default.createDirectory(at: hans, withIntermediateDirectories: true)
        try Data("\"fallback-key\" = \"下载游戏\";".utf8).write(to: hans.appendingPathComponent("Localizable.strings"))
        let translationBundle = Bundle(url: translations)!
        precondition(HubLanguage.traditionalChinese.text("fallback-key", bundle: translationBundle) == "下載遊戲")

        precondition(HubLanguage.english.resolved(preferredLanguages: ["ja"]) == .english)

        let files = FileManager.default
        let root = files.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? files.removeItem(at: root) }
        let caches = root.appendingPathComponent("Caches")
        let games = root.appendingPathComponent("Games")
        let game = games.appendingPathComponent("Installed")
        let manual = game.appendingPathComponent("Manual")
        let saves = root.appendingPathComponent("Saves")
        for directory in [caches, manual, saves] {
            try files.createDirectory(at: directory, withIntermediateDirectories: true)
        }
        let cached = caches.appendingPathComponent("cache")
        let resume = games.appendingPathComponent(".online_mod_cache")
        let scratch = games.appendingPathComponent(".import-remaining")
        let fresh = games.appendingPathComponent(".import-active")
        let index = manual.appendingPathComponent("index.html")
        let save = saves.appendingPathComponent("save.dat")
        for file in [cached, resume, scratch, fresh, index, save] {
            try Data("test data".utf8).write(to: file)
        }
        try files.setAttributes([.modificationDate: Date(timeIntervalSinceNow: -1200)], ofItemAtPath: scratch.path)
        let cleanup = HubCacheFiles(caches: caches, games: games)
        precondition(cleanup.size(of: cleanup.targets(includeDownloads: false)) == 18)
        try cleanup.clear(includeDownloads: false)
        precondition(files.fileExists(atPath: resume.path))
        try cleanup.clear(includeDownloads: true)
        precondition(!files.fileExists(atPath: resume.path))
        precondition(!files.fileExists(atPath: cached.path) && !files.fileExists(atPath: scratch.path))
        precondition(files.fileExists(atPath: fresh.path) && files.fileExists(atPath: save.path))
        let freshCacheRoot = root.appendingPathComponent("FreshCacheRoot")
        let freshCacheGames = freshCacheRoot.appendingPathComponent("Games")
        let freshResume = freshCacheGames.appendingPathComponent(".online-game-partial")
        try files.createDirectory(at: freshResume, withIntermediateDirectories: true)
        let missingCachesCleanup = HubCacheFiles(
            caches: freshCacheRoot.appendingPathComponent("Caches", isDirectory: true),
            games: freshCacheGames,
            allowedRoot: freshCacheRoot
        )
        try missingCachesCleanup.clear(includeDownloads: true)
        precondition(!files.fileExists(atPath: freshResume.path))
        let viewer = HubToolFiles.manual(in: game)
        precondition(viewer?.index.path == index.path)
        precondition(!HubToolFiles.contains(save, in: manual))
        let reference = game.appendingPathComponent("quick-reference.html")
        try Data("Quick reference".utf8).write(to: reference)
        let linkedDocuments = root.appendingPathComponent("LinkedDocuments")
        try files.createSymbolicLink(at: linkedDocuments, withDestinationURL: games)
        let linkedGame = linkedDocuments.appendingPathComponent(game.lastPathComponent)
        let linkedViewer = HubToolFiles.manual(in: linkedGame)
        precondition(linkedViewer?.root == viewer?.root)
        let relativeReference = URL(string: "../quick-reference.html", relativeTo: index)!.absoluteURL
        precondition(linkedViewer?.canNavigate(to: relativeReference) == true)
        precondition(linkedViewer?.canNavigate(to: linkedGame.appendingPathComponent("quick-reference.html")) == true)
        precondition(linkedViewer?.canNavigate(to: linkedGame.appendingPathComponent("missing/page.html")) == true)
        let privateGamePath: String
        if game.path.hasPrefix("/var/") {
            privateGamePath = "/private" + game.path
        } else if game.path.hasPrefix("/private/var/") {
            privateGamePath = String(game.path.dropFirst("/private".count))
        } else {
            privateGamePath = linkedGame.path
        }
        let alternateGame = URL(fileURLWithPath: privateGamePath, isDirectory: true)
        precondition(linkedViewer?.canNavigate(to: alternateGame.appendingPathComponent("quick-reference.html")) == true)
        precondition(linkedViewer?.canNavigate(to: alternateGame.appendingPathComponent("missing/page.html")) == true)
        let insideLink = manual.appendingPathComponent("inside.html")
        try files.createSymbolicLink(at: insideLink, withDestinationURL: reference)
        precondition(linkedViewer?.canNavigate(to: insideLink) == true)
        let outsideLink = manual.appendingPathComponent("outside.html")
        try files.createSymbolicLink(at: outsideLink, withDestinationURL: save)
        precondition(linkedViewer?.canNavigate(to: outsideLink) == false)
        precondition(linkedViewer?.canNavigate(to: games.appendingPathComponent("Installed copy/page.html")) == false)
        try files.removeItem(at: index)
        try files.createSymbolicLink(at: index, withDestinationURL: save)
        precondition(HubToolFiles.manual(in: game) == nil)
        precondition(HubToolFiles.logTail(save, limit: 4) == "data")
        print("Language, cache cleanup, local manual, and error report file checks passed")
    }

    @MainActor
    static func checkManualResourceRules() throws {
        var compilation: Result<WKContentRuleList?, Error>?
        WKContentRuleListStore.default().compileContentRuleList(
            forIdentifier: "AliceHubOfflineManualChecks",
            encodedContentRuleList: HubToolFiles.Manual.resourceRules
        ) { rules, error in
            compilation = error.map { .failure($0) } ?? .success(rules)
        }
        let deadline = Date().addingTimeInterval(10)
        while compilation == nil && Date() < deadline {
            RunLoop.current.run(until: Date().addingTimeInterval(0.01))
        }
        let rules = try compilation?.get()
        precondition(rules != nil, "Offline manual content rules did not compile")
        print("Offline manual content rules compiled")
    }

    static func checkHubPlurals() {
        let resources = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("App", isDirectory: true)
        let bundle = Bundle(url: resources)!
        func text(_ key: String, _ count: Int, language: HubLanguage = .english) -> String {
            language.text(key, arguments: [count], bundle: bundle)
        }
        precondition(text("%lld 款游戏", 0) == "0 games")
        precondition(text("%lld 款游戏", 1) == "1 game")
        precondition(text("%lld 款游戏", 2) == "2 games")
        precondition(text("%lld 个文件", 0) == "0 files")
        precondition(text("%lld 个文件", 1) == "1 file")
        precondition(text("%lld 个文件", 2) == "2 files")
        let confirmation = "确定清空全部 %lld 个存档文件吗？此操作不可恢复。"
        precondition(text(confirmation, 1) == "Delete 1 save file? This can’t be undone.")
        precondition(text(confirmation, 2) == "Delete all 2 save files? This can’t be undone.")
        for count in 0...2 {
            precondition(text("%lld 款游戏", count, language: .japanese) == "ゲーム \(count) 本")
            precondition(text("%lld 个文件", count, language: .japanese) == "\(count) 件のファイル")
            precondition(text(confirmation, count, language: .japanese) == "セーブファイル \(count) 件をすべて削除しますか？この操作は取り消せません。")
            precondition(text("%lld 款游戏", count, language: .chinese) == "\(count) 款游戏")
            precondition(text("%lld 个文件", count, language: .chinese) == "\(count) 个文件")
            precondition(text(confirmation, count, language: .chinese) == "确定清空全部 \(count) 个存档文件吗？此操作不可恢复。")
        }
        print("Game count, file count, and clear-save plural checks passed for en, ja, and zh-Hans")
    }

    @available(macOS 13.0, *)
    @MainActor
    static func checkLiveHubPlurals() {
        let resources = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("App", isDirectory: true)
        let bundle = Bundle(url: resources)!
        var rendered: [String] = []
        let probe = HubLocaleProbe { language in
            rendered = ["%lld 款游戏", "%lld 个文件", "确定清空全部 %lld 个存档文件吗？此操作不可恢复。"].map {
                language.text($0, arguments: [1], bundle: bundle)
            }
        }
        let renderer = ImageRenderer(content: probe.environment(\.locale, HubLanguage.english.locale))
        precondition(renderer.cgImage != nil)
        precondition(rendered == ["1 game", "1 file", "Delete 1 save file? This can’t be undone."])
        renderer.content = probe.environment(\.locale, HubLanguage.japanese.locale)
        precondition(renderer.cgImage != nil)
        precondition(rendered == ["ゲーム 1 本", "1 件のファイル", "セーブファイル 1 件をすべて削除しますか？この操作は取り消せません。"])
        print("SwiftUI plural checks passed after changing the live locale from en to ja")
    }

    static func checkRelaunch(_ documents: URL) throws {
        let library = GameLibrary(documents: documents)
        let originalDirectory = FileManager.default.currentDirectoryPath
        let fixtures: [(name: String, engine: GameEngine, files: [String], config: GameLibrary.GameUpscalingConfig)] = [
            ("First", .system4, ["First.ain"], GameLibrary.GameUpscalingConfig(mode: .fsr, strength: 110, deblur: 0, edgeThreshold: 20, softness: 10, antiRinging: true, vibrance: 15, gammaPercent: 105, minScalePercent: 110)),
            ("Classic", .legacySystem3, ["ADISK.DAT", "ACG.DAT"], .defaults(for: .xbrz)),
            ("Midway", .system3, ["testSA.ALD"], GameLibrary.GameUpscalingConfig(mode: .catmullRom, strength: 25, deblur: 0, edgeThreshold: 0, softness: 15, antiRinging: true, vibrance: -10, gammaPercent: 95, minScalePercent: 100)),
            ("Second", .system4, ["Second.ain"], .standard),
        ]
        defer {
            for fixture in fixtures {
                let folder = library.gamesDirectory.appendingPathComponent(fixture.name)
                library.setUpscaler(.standard, for: Game(url: folder))
                HubAudioMixerStore.save(.init(), for: fixture.name)
            }
            GameDisplayScale.font.save(GameDisplayScale.defaultPercent, for: "Midway")
        }
        GameDisplayScale.font.save(135, for: "Midway")
        HubAudioMixerStore.save(.init(master: 90, bgm: 60, se: 110, voice: 125, muteMask: 2), for: "First")
        HubAudioMixerStore.save(.init(master: 80, bgm: 70, se: 100, voice: 100, muteMask: 1), for: "Midway")
        HubAudioMixerStore.save(.init(master: 75, bgm: 75, se: 75, voice: 75, muteMask: 0), for: "Classic")
        sys35FontScaleCalls.removeAll()
        for fixture in fixtures {
            let folder = library.gamesDirectory.appendingPathComponent(fixture.name)
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            for filename in fixture.files {
                try Data().write(to: folder.appendingPathComponent(filename))
            }
            let game = Game(url: folder)
            library.setUpscalingConfig(fixture.config, for: game)
            precondition(library.upscalingConfig(for: game) == fixture.config.normalized())
            library.launch(game)
            precondition(library.launching)
            let deadline = Date().addingTimeInterval(2)
            while library.launching && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.02))
            }
            precondition(!library.launching && library.error == nil)
            precondition(lastEngineUpscaler?.engine == fixture.engine)
            precondition(lastEngineUpscaler?.mode == fixture.config.mode.rawValue)
            precondition(lastEngineUpscaler?.strength == (fixture.config.mode.supportsStrength ? String(fixture.config.strength) : nil))
            precondition(lastEngineUpscaler?.deblur == (fixture.config.mode.supportsDeblur ? String(fixture.config.deblur) : nil))
            precondition(lastEngineUpscaler?.edge == (fixture.config.mode.supportsEdgeThreshold ? String(fixture.config.edgeThreshold) : nil))
            precondition(lastEngineUpscaler?.soft == (fixture.config.mode.supportsSoftness ? String(fixture.config.softness) : nil))
            precondition(lastEngineUpscaler?.antiRing == (fixture.config.mode.supportsAntiRinging ? (fixture.config.antiRinging ? "1" : "0") : nil))
            precondition(lastEngineUpscaler?.vibrance == (fixture.config.mode == .standard ? nil : String(fixture.config.vibrance)))
            precondition(lastEngineUpscaler?.gamma == (fixture.config.mode == .standard ? nil : String(fixture.config.gammaPercent)))
            precondition(lastEngineUpscaler?.minScale == (fixture.config.mode == .standard ? nil : String(fixture.config.minScalePercent)))
            for key in GameLibrary.GameUpscaler.allEnvironmentKeys {
                precondition(getenv(key) == nil)
            }
            precondition(getenv(HubAudioMixerStore.envKey) == nil)
            if fixture.name == "First" {
                precondition(lastAudioMixerEnv == "90,60,110,125,2")
            } else if fixture.name == "Midway" {
                precondition(lastAudioMixerEnv == "80,70,100,100,1")
            } else {
                precondition(lastAudioMixerEnv == nil)
            }
            if fixture.engine == .system4 {
                let target = folder.appendingPathComponent(fixture.files[0])
                let launchedTarget = engineLaunches.last.map { URL(fileURLWithPath: $0).resolvingSymlinksInPath().path }
                precondition(launchedTarget == target.resolvingSymlinksInPath().path)
            } else if fixture.engine == .system3 {
                precondition(lastSys35FontScaleEnv == "135")
                precondition(lastSys35DisplayScale?.gameID == fixture.name && lastSys35DisplayScale?.engine == .system35)
                precondition(sys35FontScaleCalls == [135, 100])
                precondition(getenv("XSYS35_FONT_SCALE") == nil)
                precondition(ModifierBridge.lastDisplayScale == nil)
            }
            precondition(FileManager.default.currentDirectoryPath == originalDirectory)
        }
        // Verify System 3.5 default 100% font scale leaves XSYS35_FONT_SCALE unset and sets scale to 100
        let midwayGame = Game(url: library.gamesDirectory.appendingPathComponent("Midway"))
        GameDisplayScale.font.save(GameDisplayScale.defaultPercent, for: midwayGame.id)
        sys35FontScaleCalls.removeAll()
        library.launch(midwayGame)
        let defaultDeadline = Date().addingTimeInterval(2)
        while library.launching && Date() < defaultDeadline {
            RunLoop.main.run(until: Date().addingTimeInterval(0.02))
        }
        precondition(!library.launching && library.error == nil)
        precondition(lastSys35FontScaleEnv == nil)
        precondition(sys35FontScaleCalls == [100, 100])
        precondition(engineLaunches.count == 2)
        audioShutdownFinished = false
        library.launch(Game(url: library.gamesDirectory.appendingPathComponent("First")))
        precondition(!library.launching && library.error == LibraryError.audioStopping.localizedDescription)
        precondition(engineLaunches.count == 2)
        audioShutdownFinished = true
        print("Library relaunch checks passed")
    }

    static func checkSystem4BootEntries(_ root: URL) throws {
        let files = FileManager.default
        let source = root.appendingPathComponent("Source")
        let documents = root.appendingPathComponent("Documents")
        let library = GameLibrary(documents: documents)
        let installed = library.gamesDirectory.appendingPathComponent(UUID().uuidString)
        try files.createDirectory(at: source, withIntermediateDirectories: true)
        let original = "System40.ini"
        let patch = "ChineseLauncher.ini"
        for (name, body) in [
            (original, "CodeName = \"Original.ain\"\n"),
            (patch, "GameName = \"Translated edition\"\n\tCodeName = \"ALICECN.AIN\"\n"),
            ("ChineseLauncher.exe", ""),
            ("Config.ini", "UseJoypad = true\n"),
            ("Missing.ini", "CodeName = \"Missing.ain\"\n"),
            ("Original.ain", ""),
            ("AliceCN.ain", ""),
        ] {
            try Data(body.utf8).write(to: source.appendingPathComponent(name))
        }
        try LocalGameImport.stageFolder(source, to: installed)
        let game = Game(url: installed)
        let saves = library.savesDirectory(for: game)
        precondition(GameLibrary.system4BootEntries(installed) == [patch, original])
        let automatic = try GameLibrary.launchArguments(installed, saves: saves)
        precondition(automatic.last == installed.path)
        library.setBootEntry(patch, for: game)
        defer { library.setBootEntry("", for: game) }
        let reopened = GameLibrary(documents: documents)
        precondition(reopened.bootEntry(for: game) == patch)
        precondition(reopened.bootEntry(for: Game(url: source)).isEmpty)
        let selected = try GameLibrary.launchArguments(installed, saves: saves, bootEntry: reopened.bootEntry(for: game))
        precondition(selected.dropLast() == automatic.dropLast())
        precondition(selected.last == installed.appendingPathComponent(patch).path)

        let previousLaunches = engineLaunches.count
        reopened.launch(game)
        let deadline = Date().addingTimeInterval(2)
        while reopened.launching && Date() < deadline {
            RunLoop.main.run(until: Date().addingTimeInterval(0.02))
        }
        precondition(!reopened.launching && reopened.error == nil)
        precondition(engineLaunches.count == previousLaunches + 1 && engineLaunches.last == selected.last)

        try files.removeItem(at: installed.appendingPathComponent(patch))
        precondition(GameLibrary.system4BootEntries(installed) == [original, "AliceCN.ain"])
        let fallback = try GameLibrary.launchArguments(installed, saves: saves, bootEntry: patch)
        precondition(fallback == automatic)
        let raw = try GameLibrary.launchArguments(installed, saves: saves, bootEntry: "AliceCN.ain")
        precondition(raw.last == installed.appendingPathComponent("AliceCN.ain").path)
        let rejected = try GameLibrary.launchArguments(installed, saves: saves, bootEntry: "ChineseLauncher.exe")
        precondition(rejected == automatic)
        library.delete(game)
        precondition(library.bootEntry(for: game).isEmpty)

        let wrapper = root.appendingPathComponent("Wrapper")
        let nested = wrapper.appendingPathComponent("Game")
        try files.createDirectory(at: wrapper, withIntermediateDirectories: true)
        try files.moveItem(at: source, to: nested)
        try files.removeItem(at: nested.appendingPathComponent(original))
        try LocalGameImport.stageFolder(wrapper, to: installed)
        let customDefault = try GameLibrary.launchArguments(installed, saves: saves)
        precondition(customDefault.last.map { URL(fileURLWithPath: $0).resolvingSymlinksInPath() } == installed.appendingPathComponent(patch).resolvingSymlinksInPath())

        let bilingual = root.appendingPathComponent("Bilingual")
        let data = bilingual.appendingPathComponent("Data")
        try files.createDirectory(at: data, withIntermediateDirectories: true)
        for (name, contents) in [
            ("AliceStart.ini", "CodeName = \"Original.ain\"\n"),
            ("AliceStart.CHS", "CodeName = \"Oya.CHS\"\n"),
            ("Nested.ini", "CodeName = \".\\dAtA\\PATCH.AIN\"\n"),
            ("Original.ain", ""),
            ("Oya.CHS", ""),
            ("Unconfigured.CHS", ""),
            ("Data/Patch.ain", ""),
        ] {
            try Data(contents.utf8).write(to: bilingual.appendingPathComponent(name))
        }
        let bilingualInstall = library.gamesDirectory.appendingPathComponent("Bilingual")
        try LocalGameImport.stageFolder(bilingual, to: bilingualInstall)
        try Data("CodeName = \"../Outside.ain\"\n".utf8).write(to: bilingualInstall.appendingPathComponent("Outside.ini"))
        try Data().write(to: library.gamesDirectory.appendingPathComponent("Outside.ain"))
        try files.createSymbolicLink(at: bilingualInstall.appendingPathComponent("Alias"), withDestinationURL: library.gamesDirectory)
        try Data("CodeName = \"Alias/Outside.ain\"\n".utf8).write(to: bilingualInstall.appendingPathComponent("Alias.ini"))
        let configuredEntries = ["AliceStart.CHS", "AliceStart.ini", "Nested.ini"]
        precondition(GameLibrary.system4BootEntries(bilingualInstall) == configuredEntries)
        for entry in ["AliceStart.CHS", "Nested.ini"] {
            let args = try GameLibrary.launchArguments(bilingualInstall, saves: saves, bootEntry: entry)
            precondition(args.last == bilingualInstall.appendingPathComponent(entry).path)
        }
        try Data().write(to: bilingualInstall.appendingPathComponent("CHS.TBL"))
        precondition(GameLibrary.system4BootEntries(bilingualInstall) == configuredEntries + ["Unconfigured.CHS"])
        print("System 4 launch entry checks passed")
    }

    static func checkSengokuRanceCNAndSelection(_ root: URL) throws {
        let files = FileManager.default
        let documents = root.appendingPathComponent("Documents")
        let library = GameLibrary(documents: documents)
        func writeFile(_ base: URL, _ path: String, _ contents: String = "") throws {
            let file = base.appendingPathComponent(path)
            try files.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try Data(contents.utf8).write(to: file)
        }
        func awaitImport() {
            let deadline = Date().addingTimeInterval(10)
            while library.importing && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.01))
            }
            precondition(!library.importing, "Import timed out")
        }

        let opaqueSrCn = root.appendingPathComponent("OpaqueMojibakeSR")
        try writeFile(opaqueSrCn, "System40.ini", "GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n")
        try writeFile(opaqueSrCn, "AliceCN.ain", "ain")
        try writeFile(opaqueSrCn, "愴崙儔儞僗GA.ald", "ga")
        try writeFile(opaqueSrCn, "愴崙儔儞僗GB.ald", "gb")
        try writeFile(opaqueSrCn, "NSPic/cg10001.QNT", "qnt1")
        try writeFile(opaqueSrCn, "NSPic/cg10079.qnt", "qnt2")
        try writeFile(opaqueSrCn, "fuckvs.dll", "dll")

        let rawSrCn = Game(url: opaqueSrCn)
        precondition(rawSrCn.artworkKey == "sengokurance" && rawSrCn.hasLocalChineseMarkers)

        let stagedSrCnDir = root.appendingPathComponent("StagedSRCN")
        try LocalGameImport.stageFolder(opaqueSrCn, to: stagedSrCnDir)
        precondition(files.fileExists(atPath: stagedSrCnDir.appendingPathComponent("NSPic/cg10001.QNT").path))
        precondition(files.fileExists(atPath: stagedSrCnDir.appendingPathComponent("NSPic/cg10079.qnt").path))
        precondition(!files.fileExists(atPath: stagedSrCnDir.appendingPathComponent("fuckvs.dll").path))
        precondition(files.fileExists(atPath: stagedSrCnDir.appendingPathComponent("戦国ランスGA.ald").path))
        precondition(files.fileExists(atPath: stagedSrCnDir.appendingPathComponent("戦国ランスGB.ald").path))
        precondition(!files.fileExists(atPath: stagedSrCnDir.appendingPathComponent("愴崙儔儞僗GA.ald").path))
        let stagedSrCn = Game(url: stagedSrCnDir)
        precondition(stagedSrCn.artworkKey == "sengokurance" && stagedSrCn.hasLocalChineseMarkers)

        let nsPicOnlyDir = root.appendingPathComponent("OpaqueSRNsPicOnly")
        try writeFile(nsPicOnlyDir, "System40.ini", "CodeName = \"戦国ランス.ain\"\n")
        try writeFile(nsPicOnlyDir, "戦国ランス.ain", "ain")
        try writeFile(nsPicOnlyDir, "nspic/cg10001.QNT", "qnt")
        let nsPicOnlyGame = Game(url: nsPicOnlyDir)
        precondition(nsPicOnlyGame.artworkKey == "sengokurance" && nsPicOnlyGame.hasLocalChineseMarkers)

        let fakeNsPicFileDir = root.appendingPathComponent("FakeNsPicFile")
        try writeFile(fakeNsPicFileDir, "System40.ini", "CodeName = \"戦国ランス.ain\"\n")
        try writeFile(fakeNsPicFileDir, "戦国ランス.ain", "ain")
        try writeFile(fakeNsPicFileDir, "NSPic", "not-a-dir")
        precondition(!Game(url: fakeNsPicFileDir).hasLocalChineseMarkers)

        let fakeNsPicLinkDir = root.appendingPathComponent("FakeNsPicLink")
        try writeFile(fakeNsPicLinkDir, "System40.ini", "CodeName = \"戦国ランス.ain\"\n")
        try writeFile(fakeNsPicLinkDir, "戦国ランス.ain", "ain")
        try files.createSymbolicLink(
            at: fakeNsPicLinkDir.appendingPathComponent("NSPic"),
            withDestinationURL: nsPicOnlyDir.appendingPathComponent("nspic")
        )
        precondition(!Game(url: fakeNsPicLinkDir).hasLocalChineseMarkers)

        let galzooCnDir = root.appendingPathComponent("OpaqueGalzooCN")
        try writeFile(galzooCnDir, "System40.ini", "CodeName = \"AliceCN.ain\"\n")
        try writeFile(galzooCnDir, "AliceCN.ain", "ain")
        try writeFile(galzooCnDir, "GALZOOGA.ald", "ga")
        let galzooCnGame = Game(url: galzooCnDir)
        precondition(galzooCnGame.artworkKey == "galzoo" && galzooCnGame.hasLocalChineseMarkers)

        library.setSelectedInstallation(nil, for: "sengokurance")
        defer { library.setSelectedInstallation(nil, for: "sengokurance") }
        precondition(library.selectedInstallation(for: "sengokurance") == nil)

        let jpSource = root.appendingPathComponent("SengokuRance-JP")
        try writeFile(jpSource, "System40.ini", "CodeName = \"戦国ランス.ain\"\n")
        try writeFile(jpSource, "戦国ランス.ain", "ain")
        library.importFolder(jpSource)
        awaitImport()
        precondition(library.error == nil)
        precondition(library.selectedInstallation(for: "sengokurance") == "SengokuRance-JP")

        let cnSource = root.appendingPathComponent("SengokuRance-CN")
        try files.copyItem(at: opaqueSrCn, to: cnSource)
        library.importFolder(cnSource)
        awaitImport()
        precondition(library.error == nil)
        precondition(library.selectedInstallation(for: "sengokurance") == "SengokuRance-CN")

        let reopened = GameLibrary(documents: documents)
        precondition(reopened.selectedInstallation(for: "sengokurance") == "SengokuRance-CN")
        reopened.setSelectedInstallation("SengokuRance-JP", for: "sengokurance")
        precondition(GameLibrary(documents: documents).selectedInstallation(for: "sengokurance") == "SengokuRance-JP")

        guard let installedCn = reopened.games.first(where: { $0.id == "SengokuRance-CN" }),
              let installedJp = reopened.games.first(where: { $0.id == "SengokuRance-JP" }) else {
            preconditionFailure("Expected both Sengoku Rance installations")
        }
        reopened.delete(installedCn)
        precondition(reopened.selectedInstallation(for: "sengokurance") == "SengokuRance-JP")
        reopened.delete(installedJp)
        precondition(reopened.selectedInstallation(for: "sengokurance") == nil)

        let mojibakeIniDir = root.appendingPathComponent("MojibakeCodeName")
        try writeFile(mojibakeIniDir, "System40.ini", "CodeName = \"愴崙儔儞僗.ain\"\n")
        try writeFile(mojibakeIniDir, "戦国ランス.ain", "ain")
        try writeFile(mojibakeIniDir, "AliceCN.ain", "cn")
        precondition(GameLibrary.system4BootEntries(mojibakeIniDir) == ["System40.ini", "AliceCN.ain"])

        let mojibakeFileDir = root.appendingPathComponent("MojibakeScriptFile")
        try writeFile(mojibakeFileDir, "Custom.ini", "CodeName = \"戦国ランス.ain\"\n")
        try writeFile(mojibakeFileDir, "System40.ini", "CodeName = \"AliceCN.ain\"\n")
        try writeFile(mojibakeFileDir, "愴崙儔儞僗.ain", "ain")
        try writeFile(mojibakeFileDir, "AliceCN.ain", "cn")
        precondition(GameLibrary.system4BootEntries(mojibakeFileDir) == ["Custom.ini", "System40.ini"])

        let lowerIniDir = root.appendingPathComponent("LowercaseDsrIni")
        try writeFile(lowerIniDir, "system40.ini", "GameName = \"大战国兰斯\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n")
        try writeFile(lowerIniDir, "DaiSengoku.ain", "ain")
        let lowerIniGame = Game(url: lowerIniDir)
        precondition(library.saveDirectoryName(for: lowerIniGame) == "LowercaseDsrIni\(GameLibrary.daiSengokuSaveDirSuffix)")

        let priorityIniDir = root.appendingPathComponent("PriorityDsrIni")
        try writeFile(priorityIniDir, "system40.ini", "CodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n")
        try writeFile(priorityIniDir, "AliceStart.ini", "CodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n")
        try writeFile(priorityIniDir, "AliceCN.ain", "ain")
        precondition(library.saveDirectoryName(for: Game(url: priorityIniDir)) == "PriorityDsrIni")

        let lowerAliceStartDir = root.appendingPathComponent("LowercaseAliceStartDsr")
        try writeFile(lowerAliceStartDir, "alicestart.ini", "CodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n")
        try writeFile(lowerAliceStartDir, "DaiSengoku.ain", "ain")
        precondition(library.saveDirectoryName(for: Game(url: lowerAliceStartDir)) == "LowercaseAliceStartDsr\(GameLibrary.daiSengokuSaveDirSuffix)")

        // Pre-upgrade lowercase-INI DaiSengoku install with existing unsuffixed saves preserves legacy saves when unambiguous.
        let legacyLowerDsrDir = root.appendingPathComponent("LegacyLowerDsr")
        try writeFile(legacyLowerDsrDir, "system40.ini", "CodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n")
        try writeFile(legacyLowerDsrDir, "DaiSengoku.ain", "ain")
        let legacyUnsuffixedSave = documents.appendingPathComponent("Saves/LegacyLowerDsr/Save001.asd")
        try files.createDirectory(at: legacyUnsuffixedSave.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("legacy-dsr".utf8).write(to: legacyUnsuffixedSave)
        precondition(library.saveDirectoryName(for: Game(url: legacyLowerDsrDir)) == "LegacyLowerDsr")
        // Once vanilla AliceCN.ain coexists (shared boot entries), DaiSengoku isolates to __SaveDataDSR.
        try writeFile(legacyLowerDsrDir, "AliceCN.ain", "ain")
        precondition(library.saveDirectoryName(for: Game(url: legacyLowerDsrDir)) == "LegacyLowerDsr\(GameLibrary.daiSengokuSaveDirSuffix)")

        print("PASS: Sengoku Rance CN staging/classification, NSPic markers, persisted installation selection, mojibake CodeName boot entries, and case-insensitive SaveFolder isolation")
    }

    static func checkGamepadProfiles() {
        let suite = "AliceHub.gamepad-tests.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        let profiles = GamepadProfiles(defaults: defaults)
        precondition(profiles.active("game") == GamepadProfile())

        let defaultSwap = GamepadProfile().virtual.controls.first { $0.id == VirtualPad.abxySwapControlID }
        precondition(defaultSwap?.action == .toggleAbxy && defaultSwap?.label == "ABXY" && defaultSwap?.slot == 12)
        precondition(PadAction.choices.contains { $0.1 == .toggleAbxy })

        // Pre-PR340 legacy JSON (missing abxySwapMigrated and btn_abxy_swap) migrates once.
        var legacySource = GamepadProfile()
        legacySource.virtual.controls.removeAll { $0.id == VirtualPad.abxySwapControlID }
        var legacyRaw = try! JSONSerialization.jsonObject(with: try! JSONEncoder().encode(legacySource)) as! [String: Any]
        var legacyVirtual = legacyRaw["virtual"] as! [String: Any]
        legacyVirtual.removeValue(forKey: "abxySwapMigrated")
        legacyRaw["virtual"] = legacyVirtual
        let legacyKey = "gamepad.game." + Data("legacy-layout".utf8).base64EncodedString()
        defaults.set(try! JSONSerialization.data(withJSONObject: legacyRaw), forKey: legacyKey)
        let migrated = profiles.active("legacy-layout")
        precondition(migrated.virtual.abxySwapMigrated)
        precondition(migrated.virtual.controls.contains {
            $0.id == VirtualPad.abxySwapControlID && $0.action == .toggleAbxy && $0.slot == 12
        })

        // Legacy profile with Ctrl near the bottom edge places btn_abxy_swap above Ctrl instead of colliding.
        var bottomCtrlSource = GamepadProfile()
        bottomCtrlSource.virtual.controls.removeAll { $0.id == VirtualPad.abxySwapControlID }
        if let ctrlIdx = bottomCtrlSource.virtual.controls.firstIndex(where: { $0.action == .ctrl }) {
            bottomCtrlSource.virtual.controls[ctrlIdx].y = 0.88
        }
        var bottomRaw = try! JSONSerialization.jsonObject(with: try! JSONEncoder().encode(bottomCtrlSource)) as! [String: Any]
        var bottomVirtual = bottomRaw["virtual"] as! [String: Any]
        bottomVirtual.removeValue(forKey: "abxySwapMigrated")
        bottomRaw["virtual"] = bottomVirtual
        let bottomKey = "gamepad.game." + Data("bottom-ctrl-layout".utf8).base64EncodedString()
        defaults.set(try! JSONSerialization.data(withJSONObject: bottomRaw), forKey: bottomKey)
        let migratedBottom = profiles.active("bottom-ctrl-layout")
        let bottomSwap = migratedBottom.virtual.controls.first { $0.id == VirtualPad.abxySwapControlID }
        precondition(bottomSwap != nil && abs(bottomSwap!.y - 0.76) < 0.001)

        // Deliberately deleting btn_abxy_swap and saving stays deleted on reload.
        var deletedSwap = GamepadProfile()
        deletedSwap.virtual.controls.removeAll { $0.id == VirtualPad.abxySwapControlID }
        profiles.save(deletedSwap, for: "deleted-swap-layout")
        let reloadedDeleted = profiles.active("deleted-swap-layout")
        precondition(!reloadedDeleted.virtual.controls.contains { $0.id == VirtualPad.abxySwapControlID })

        // Canonical ID face-button swap ignores custom controls named "A" and skips missing partners.
        var swapTestControls = PadPreset.visualNovel.controls
        let customA = PadControl("custom_a", 20, "A", 0.5, 0.5, 1, 1, .circle, .key(65))
        swapTestControls.append(customA)
        let btnA = swapTestControls.first { $0.id == "btn_a" }!
        let btnB = swapTestControls.first { $0.id == "btn_b" }!
        let swappedA = VirtualAbxyLayout.effectiveControl(btnA, in: swapTestControls, isNintendo: true)
        precondition(swappedA.label == btnB.label && swappedA.action == btnB.action)
        let untouchedCustomA = VirtualAbxyLayout.effectiveControl(customA, in: swapTestControls, isNintendo: true)
        precondition(untouchedCustomA.label == "A" && untouchedCustomA.action == .key(65))
        let withoutB = swapTestControls.filter { $0.id != "btn_b" }
        let orphanA = VirtualAbxyLayout.effectiveControl(btnA, in: withoutB, isNintendo: true)
        precondition(orphanA.label == btnA.label && orphanA.action == btnA.action)

        var global = GamepadProfile()
        let bounds = CGRect(x: 10, y: 20, width: 400, height: 200)
        global.virtual.controls[0].move(to: CGPoint(x: 517, y: 87), in: bounds, snap: true)
        precondition(global.virtual.controls[0].x == 0.96 && global.virtual.controls[0].y == 0.325)
        global.virtual.controls[0].scale = 1.4
        global.virtual.controls[0].opacity = 0.42
        global.virtual.controls[0].visible = false
        global.virtual.enabled = true
        profiles.save(global, for: nil)

        var local = global
        local.virtual.usePreset(.empty)
        local.physical.enabled = true
        local.physical.bindings = PhysicalPad.rpgBindings
        profiles.save(local, for: "ゲーム/一")
        precondition(profiles.active("ゲーム/一") == local)
        precondition(profiles.active("ゲーム/二") == global)
        profiles.removeOverride(for: "ゲーム/一")
        precondition(profiles.active("ゲーム/一") == global)

        // Legacy saved profiles containing the removed physical.autoHide key must still decode cleanly.
        var legacyDict = try! JSONSerialization.jsonObject(with: try! JSONEncoder().encode(local)) as! [String: Any]
        var legacyPhysical = legacyDict["physical"] as! [String: Any]
        legacyPhysical["autoHide"] = true
        legacyDict["physical"] = legacyPhysical
        let legacyData = try! JSONSerialization.data(withJSONObject: legacyDict)
        let decodedLegacy = try! JSONDecoder().decode(GamepadProfile.self, from: legacyData)
        precondition(decodedLegacy.physical == local.physical && decodedLegacy.virtual.enabled == local.virtual.enabled)
        let reencoded = try! JSONSerialization.jsonObject(with: try! JSONEncoder().encode(decodedLegacy)) as! [String: Any]
        let reencodedPhysical = reencoded["physical"] as! [String: Any]
        precondition(reencodedPhysical["autoHide"] == nil)

        let json = try! JSONSerialization.jsonObject(with: Data(local.engineJSON().utf8)) as! [String: Any]
        let physical = json["physical"] as! [String: Any]
        let bindings = physical["bindings"] as! [String: [String: Any]]
        precondition(physical["enabled"] as? Bool == true && bindings.count == 17)
        precondition(bindings["0"]?["type"] as? Int == 1 && bindings["0"]?["code"] as? Int == 13)
        precondition(bindings["16"]?["type"] as? Int == 4)
        let virtual = json["virtual"] as! [String: Int]
        precondition(virtual == ["leftStickMode": 0, "rightStickMode": 0])
        let defaultJSON = try! JSONSerialization.jsonObject(with: Data(global.engineJSON().utf8)) as! [String: Any]
        let defaultPhysical = defaultJSON["physical"] as! [String: Any]
        let defaultBindings = defaultPhysical["bindings"] as! [String: [String: Any]]
        precondition(defaultBindings["0"]?["type"] as? Int == 2 && defaultBindings["0"]?["code"] as? Int == 1)
        precondition(defaultBindings["10"]?["code"] as? Int == -1)
        print("Gamepad profile checks passed")

        var custom = GamepadProfile()
        let combo = PadAction.combo(17, 83, toggle: true)
        precondition(combo.comboTitle == "Ctrl+S")
        custom.virtual.controls[2].action = combo
        custom.physical.bindings[0] = combo
        profiles.save(custom, for: "combo")
        precondition(profiles.active("combo") == custom)
        let customJSON = try! JSONSerialization.jsonObject(with: Data(custom.engineJSON().utf8)) as! [String: Any]
        let customPhysical = customJSON["physical"] as! [String: Any]
        let customBindings = customPhysical["bindings"] as! [String: [String: Any]]
        precondition(customBindings["0"]?["type"] as? Int == 6)
        precondition(customBindings["0"]?["code"] as? Int == 83 && customBindings["0"]?["code2"] as? Int == 17)
        precondition(customBindings["0"]?["toggle"] as? Bool == true)

        let original = custom.virtual.controls[2]
        let deletion = custom.virtual.deleteControl(at: 2)
        precondition(!custom.virtual.controls.contains(original))
        precondition(custom.virtual.addControl(.button, reserving: deletion) != nil)
        precondition(custom.virtual.controls.last?.slot != original.slot)
        precondition(custom.virtual.restore(deletion) == original.id)
        precondition(custom.virtual.controls[2] == original && custom.virtual.restore(deletion) == nil)
        let deletedDPad = custom.virtual.deleteControl(at: 0)
        precondition(!custom.virtual.canAddControl(.dpad, reserving: deletedDPad))
        precondition(custom.virtual.restore(deletedDPad) == deletedDPad.control.id)
        print("Gamepad combo and delete undo checks passed")

        // Per-game text encoding normalization and launch argument injection checks.
        precondition(GameLibrary.GameTextEncoding.normalize(nil) == .auto)
        precondition(GameLibrary.GameTextEncoding.normalize("shift-jis") == .sjis)
        precondition(GameLibrary.GameTextEncoding.normalize("CP936") == .gbk)
        precondition(GameLibrary.GameTextEncoding.normalize("UTF-8") == .utf8)
        let encTemp = FileManager.default.temporaryDirectory.appendingPathComponent("AliceHubEncCheck-\(UUID().uuidString)")
        let encSys4 = encTemp.appendingPathComponent("Sys4")
        let encSys35 = encTemp.appendingPathComponent("Sys35")
        let encSys3 = encTemp.appendingPathComponent("Sys3")
        let encSaves = encTemp.appendingPathComponent("Saves")
        try! FileManager.default.createDirectory(at: encSys4, withIntermediateDirectories: true)
        try! FileManager.default.createDirectory(at: encSys35, withIntermediateDirectories: true)
        try! FileManager.default.createDirectory(at: encSys3, withIntermediateDirectories: true)
        try! FileManager.default.createDirectory(at: encSaves, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: encTemp) }
        try! "GameName = \"Test\"\nCodeName = \"Test.ain\"\n".write(to: encSys4.appendingPathComponent("System40.ini"), atomically: true, encoding: .utf8)
        try! Data([1]).write(to: encSys4.appendingPathComponent("Test.ain"))
        try! Data([1]).write(to: encSys35.appendingPathComponent("TestSA.ALD"))
        var adisk = Data(count: 512); adisk[0] = 1; adisk[2] = 2
        try! adisk.write(to: encSys3.appendingPathComponent("ADISK.DAT"))
        try! Data([1]).write(to: encSys3.appendingPathComponent("ACG.DAT"))

        let s4Auto = try! GameLibrary.launchArguments(encSys4, saves: encSaves, textEncoding: .auto)
        precondition(!s4Auto.contains("--encoding"))
        let s4Gbk = try! GameLibrary.launchArguments(encSys4, saves: encSaves, textEncoding: .gbk)
        precondition(Array(s4Gbk.suffix(3)) == ["--encoding", "gbk", encSys4.path])
        let s4Utf8 = try! GameLibrary.launchArguments(encSys4, saves: encSaves, textEncoding: .utf8)
        precondition(Array(s4Utf8.suffix(3)) == ["--encoding", "utf8", encSys4.path])
        let s35Sjis = try! GameLibrary.launchArguments(encSys35, saves: encSaves, textEncoding: .sjis)
        precondition(Array(s35Sjis.suffix(2)) == ["-encoding", "sjis"])
        let s35Utf8 = try! GameLibrary.launchArguments(encSys35, saves: encSaves, textEncoding: .utf8)
        precondition(Array(s35Utf8.suffix(2)) == ["-encoding", "utf8"])
        let s3Gbk = try! GameLibrary.launchArguments(encSys3, saves: encSaves, textEncoding: .gbk)
        precondition(!s3Gbk.contains("-encoding") && !s3Gbk.contains("--encoding"))

        // Target FPS resolution checks
        precondition(HubTargetFps.resolve(0) == .auto && HubTargetFps.auto.envValue == nil)
        precondition(HubTargetFps.resolve(60) == .fps60 && HubTargetFps.fps60.envValue == "60")
        precondition(HubTargetFps.resolve(144) == .fps144 && HubTargetFps.fps144.envValue == "144")
        precondition(HubTargetFps.resolve(999) == .auto)

        // Custom font store & launch arguments checks
        let fontDefaults = UserDefaults(suiteName: "AliceHubFontCheck.\(UUID().uuidString)")!
        let fontStore = CustomFontStore(documents: encTemp, defaults: fontDefaults)
        precondition(CustomFontStore.sanitizeFontFileName("../evil/MyFont.TTF") == "MyFont.TTF")
        precondition(CustomFontStore.sanitizeFontFileName(".hidden.ttf") == nil)
        precondition(CustomFontStore.sanitizeFontFileName("readme.txt") == nil)
        let sampleFont = encTemp.appendingPathComponent("TestFont.ttf")
        try! Data([0x00, 0x01, 0x00, 0x00]).write(to: sampleFont)
        let imported = try! fontStore.importFont(from: sampleFont)
        precondition(imported.name == "TestFont.ttf" && fontStore.listFonts().map(\.name) == ["TestFont.ttf"])
        let deduped = try! fontStore.importFont(from: sampleFont)
        precondition(deduped.name == "TestFont.ttf" && fontStore.listFonts().count == 1)
        fontStore.setSelectedFont(imported.name, for: "DemoGame")
        precondition(fontStore.resolveFontURL(for: "DemoGame")?.path == imported.url.path)
        let s4FontArgs = try! GameLibrary.launchArguments(encSys4, saves: encSaves, customFontPath: imported.url.path)
        precondition(Array(s4FontArgs.suffix(5)) == ["--font-gothic", imported.url.path, "--font-mincho", imported.url.path, encSys4.path])
        let s35FontArgs = try! GameLibrary.launchArguments(encSys35, saves: encSaves, customFontPath: imported.url.path)
        precondition(Array(s35FontArgs.suffix(4)) == ["-ttfont_gothic", imported.url.path, "-ttfont_mincho", imported.url.path])
        let s3FontArgs = try! GameLibrary.launchArguments(encSys3, saves: encSaves, customFontPath: imported.url.path)
        precondition(!s3FontArgs.contains("--font-gothic") && !s3FontArgs.contains("-ttfont_gothic"))
        try! fontStore.deleteFont(named: imported.name)
        precondition(fontStore.listFonts().isEmpty && fontStore.resolveFontURL(for: "DemoGame") == nil)
        print("Text encoding, target FPS, and custom font checks passed")
    }
}

private func throwingCheck(_ value: Bool) { precondition(value) }
