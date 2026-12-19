import Foundation

@main struct NativeChecks {
    @MainActor static func main() throws {
        let fm = FileManager.default
        let root = fm.temporaryDirectory.appendingPathComponent("AliceHub-native-check-\(UUID())")
        try fm.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: root) }
        let source = root.appendingPathComponent("中文 測試")
        try fm.createDirectory(at: source, withIntermediateDirectories: true)
        let fixture = URL(fileURLWithPath: CommandLine.arguments[1])
        for name in ["testSA.ALD", "System39.ain", "ShString.HEL"] {
            try fm.copyItem(at: fixture.appendingPathComponent(name), to: source.appendingPathComponent(name))
        }
        let library = GameLibrary(documents: root.appendingPathComponent("library"))
        func waitForImport() {
            let deadline = Date().addingTimeInterval(20)
            while library.importing && Date() < deadline { RunLoop.current.run(until: Date().addingTimeInterval(0.02)) }
            precondition(!library.importing, "Import timed out")
        }
        library.importFolder(source); waitForImport()
        precondition(library.error == nil && library.games.count == 1, "Folder import failed")
        let game = library.games[0]
        precondition(game.engine == .system3)
        library.setUpscaler(.nearest, for: game)
        defer { library.setUpscaler(.standard, for: game) }
        let savedTargetFps = UserDefaults.standard.object(forKey: HubTargetFps.storageKey)
        UserDefaults.standard.set(120, forKey: HubTargetFps.storageKey)
        defer {
            if let savedTargetFps { UserDefaults.standard.set(savedTargetFps, forKey: HubTargetFps.storageKey) }
            else { UserDefaults.standard.removeObject(forKey: HubTargetFps.storageKey) }
        }
        let sampleFontSource = root.appendingPathComponent("CheckFont.ttf")
        try Data([0x00, 0x01, 0x00, 0x00]).write(to: sampleFontSource)
        let importedFont = try library.customFonts.importFont(from: sampleFontSource)
        library.customFonts.setSelectedFont(importedFont.name, for: game.id)
        defer { try? library.customFonts.deleteFont(named: importedFont.name) }
        let plan = try MacLaunchPlan(game: game, library: library, root: root,
            resources: root.appendingPathComponent("Resources"), binaries: root.appendingPathComponent("MacOS"),
            saves: root.appendingPathComponent("存檔 路徑"), errorFile: root.appendingPathComponent("error.txt"))
        precondition(plan.executable.lastPathComponent == "xsystem35")
        precondition(plan.workingDirectory == game.url)
        precondition(plan.environment["ALICEHUB_GAME_DIR"] == game.url.path)
        precondition(plan.environment["ALICEHUB_UPSCALER"] == "nearest")
        precondition(plan.environment["ALICEHUB_TARGET_FPS"] == "120")
        precondition(plan.environment["ALICEHUB_SYS3_MODIFIER_LOCKS"] != nil)
        precondition(plan.environment["XSYS35_FONT_SCALE"] == nil)
        precondition(plan.environment["ALICEHUB_AUDIO_MIXER"] == nil)
        precondition(!(plan.environment["ALICEHUB_GAMEPAD_JSON"] ?? "").isEmpty)
        precondition(Array(plan.arguments.suffix(4)) == ["-ttfont_gothic", importedFont.url.path, "-ttfont_mincho", importedFont.url.path])
        precondition(plan.environment["XSYSTEM35_FONT_GOTHIC"] == root.appendingPathComponent("Resources/fonts/MTLc3m.ttf").path)
        precondition(plan.environment["XSYSTEM35_FONT_MINCHO"] == root.appendingPathComponent("Resources/fonts/HanaMinA.ttf").path)
        precondition(plan.environment["XSYSTEM35_FONT_FALLBACK"] == root.appendingPathComponent("Resources/fonts/HanaMinA.ttf").path)
        GameDisplayScale.font.save(130, for: game.id)
        defer { GameDisplayScale.font.save(GameDisplayScale.defaultPercent, for: game.id) }
        HubAudioMixerStore.save(.init(master: 80, bgm: 60, se: 110, voice: 125, muteMask: 2), for: game.id)
        defer { HubAudioMixerStore.save(.init(), for: game.id) }
        let scaledPlan = try MacLaunchPlan(game: game, library: library, root: root,
            resources: root.appendingPathComponent("Resources"), binaries: root.appendingPathComponent("MacOS"),
            saves: root.appendingPathComponent("存檔 路徑"), errorFile: root.appendingPathComponent("error.txt"))
        precondition(scaledPlan.environment["XSYS35_FONT_SCALE"] == "130")
        precondition(scaledPlan.environment["ALICEHUB_AUDIO_MIXER"] == "80,60,110,125,2")
        let bytes = try Data(contentsOf: game.url.appendingPathComponent("testSA.ALD"))
        library.importFolder(source); waitForImport()
        precondition(library.error != nil && library.games.count == 1)
        let preserved = try Data(contentsOf: game.url.appendingPathComponent("testSA.ALD"))
        precondition(preserved == bytes)
        let zip = Process(); zip.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        let archive = root.appendingPathComponent("archive.zip")
        zip.arguments = ["-c", "-k", source.path, archive.path]
        try zip.run(); zip.waitUntilExit(); precondition(zip.terminationStatus == 0)
        library.importArchive(archive); waitForImport()
        precondition(library.error == nil && library.games.count == 2, "Archive import failed")
        let syncRoot = root.appendingPathComponent("sync-local")
        let cloud = root.appendingPathComponent("sync-folder")
        let slot = syncRoot.appendingPathComponent("Saves/Test/slot.asd")
        try fm.createDirectory(at: slot.deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.createDirectory(at: cloud, withIntermediateDirectories: true)
        try Data("local-save".utf8).write(to: slot)
        let sync = SaveSync(game: "Test", documents: syncRoot, folder: cloud)
        _ = try sync.sync()
        let uploaded = try Data(contentsOf: cloud.appendingPathComponent("Test/slot.asd"))
        precondition(uploaded == Data("local-save".utf8))
        let legacy = syncRoot.appendingPathComponent("xsystem35/saves/Legacy/slot.asd")
        try fm.createDirectory(at: legacy.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("legacy-save".utf8).write(to: legacy)
        let legacySync = SaveSync(game: "Legacy", documents: syncRoot, folder: cloud)
        _ = try legacySync.sync()
        let uploadedLegacy = try Data(contentsOf: cloud.appendingPathComponent("Legacy/slot.asd"))
        precondition(uploadedLegacy == Data("legacy-save".utf8))
        func expectData(_ url: URL, _ expected: String) throws {
            let actual = try Data(contentsOf: url)
            precondition(actual == Data(expected.utf8), "Unexpected file contents at \(url.path)")
        }

        // Explicit localDirectory isolates legacy saves even when Saves/<name> exists and before legacy dir is created.
        let bothModern = syncRoot.appendingPathComponent("Saves/SharedName/slot.asd")
        try fm.createDirectory(at: bothModern.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("modern-active".utf8).write(to: bothModern)
        let remoteShared = cloud.appendingPathComponent("SharedName/slot.asd")
        try fm.createDirectory(at: remoteShared.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("cloud-legacy".utf8).write(to: remoteShared)
        let legacyTarget = syncRoot.appendingPathComponent("xsystem4/saves/SharedName")
        try fm.createDirectory(at: legacyTarget, withIntermediateDirectories: true)
        let explicitSync = SaveSync(game: "SharedName", documents: syncRoot, folder: cloud, localDirectory: legacyTarget)
        _ = try explicitSync.sync()
        try expectData(legacyTarget.appendingPathComponent("slot.asd"), "cloud-legacy")
        try expectData(bothModern, "modern-active")

        // Scoped conflict state and resolution for legacy vs modern saves with the same name.
        let savedSyncConfig = SaveSyncFolder.snapshot()
        defer { SaveSyncFolder.restore(savedSyncConfig) }
        try SaveSyncFolder.set(cloud)
        let supportDir = root.appendingPathComponent("sync-support")
        let conflictModernDir = syncRoot.appendingPathComponent("Saves/ConflictGame")
        let conflictLegacyDir = syncRoot.appendingPathComponent("xsystem4/saves/ConflictGame")
        let conflictRemoteDir = cloud.appendingPathComponent("ConflictGame")
        for dir in [conflictModernDir, conflictLegacyDir, conflictRemoteDir] {
            try fm.createDirectory(at: dir, withIntermediateDirectories: true)
        }
        try Data("modern-untouched".utf8).write(to: conflictModernDir.appendingPathComponent("slot.asd"))
        try Data("legacy-v1".utf8).write(to: conflictLegacyDir.appendingPathComponent("slot.asd"))
        try Data("cloud-v1".utf8).write(to: conflictRemoteDir.appendingPathComponent("slot.asd"))
        let conflictSummary = try SaveSyncFolder.sync(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir)
        precondition(conflictSummary?.conflicts == 1, "Expected conflict on legacy save")
        precondition(SaveSyncFolder.conflictedPaths(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir) == ["slot.asd"])
        precondition(SaveSyncFolder.conflictedPaths(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictModernDir).isEmpty)
        try SaveSyncFolder.resolveConflict(game: "ConflictGame", path: "slot.asd", keepLocal: false, documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir)
        try expectData(conflictLegacyDir.appendingPathComponent("slot.asd"), "cloud-v1")
        try expectData(conflictModernDir.appendingPathComponent("slot.asd"), "modern-untouched")
        precondition(SaveSyncFolder.conflictedPaths(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir).isEmpty)
        try Data("legacy-v2".utf8).write(to: conflictLegacyDir.appendingPathComponent("slot.asd"))
        try Data("cloud-v2".utf8).write(to: conflictRemoteDir.appendingPathComponent("slot.asd"))
        let secondConflict = try SaveSyncFolder.sync(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir)
        precondition(secondConflict?.conflicts == 1, "Expected second conflict on legacy save")
        try SaveSyncFolder.resolveConflict(game: "ConflictGame", path: "slot.asd", keepLocal: true, documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir)
        try expectData(conflictRemoteDir.appendingPathComponent("slot.asd"), "legacy-v2")
        try expectData(conflictModernDir.appendingPathComponent("slot.asd"), "modern-untouched")
        precondition(SaveSyncFolder.conflictedPaths(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir).isEmpty)

        // Switching from modern Saves/<name> to legacy <engine>/saves/<name> must NOT reuse the modern
        // unscoped baseline and overwrite cloud saves without conflict.
        let switchRoot = root.appendingPathComponent("sync-layout-switch")
        let switchModernDir = switchRoot.appendingPathComponent("Saves/SwitchedGame")
        let switchLegacyDir = switchRoot.appendingPathComponent("xsystem4/saves/SwitchedGame")
        let switchRemoteDir = cloud.appendingPathComponent("SwitchedGame")
        try fm.createDirectory(at: switchModernDir, withIntermediateDirectories: true)
        try Data("modern-A".utf8).write(to: switchModernDir.appendingPathComponent("slot.asd"))
        _ = try SaveSyncFolder.sync(game: "SwitchedGame", documents: switchRoot, support: supportDir, localDirectory: switchModernDir)
        try expectData(switchRemoteDir.appendingPathComponent("slot.asd"), "modern-A")
        try fm.removeItem(at: switchModernDir)
        try fm.createDirectory(at: switchLegacyDir, withIntermediateDirectories: true)
        try Data("legacy-B".utf8).write(to: switchLegacyDir.appendingPathComponent("slot.asd"))
        let switchSummary = try SaveSyncFolder.sync(game: "SwitchedGame", documents: switchRoot, support: supportDir, localDirectory: switchLegacyDir)
        precondition(switchSummary?.conflicts == 1, "Expected conflict instead of silent cloud overwrite after layout switch")
        try expectData(switchRemoteDir.appendingPathComponent("slot.asd"), "modern-A")

        // Legacy System 4 custom SaveFolder (.launch-entries/<name>/<fnv1a64>) with Windows CRLF INI and distinct same-named Game.id.
        let legacyRoot = root.appendingPathComponent("legacy-layout")
        let evrDir = legacyRoot.appendingPathComponent("xsystem4/games/EvenicleRance")
        try fm.createDirectory(at: evrDir, withIntermediateDirectories: true)
        try Data("CodeName = \"EvenicleRance.ain\"\r\nSaveFolder = \"SaveDataCN\"\r\n".utf8).write(to: evrDir.appendingPathComponent("AliceStart.ini"))
        try Data().write(to: evrDir.appendingPathComponent("EvenicleRance.ain"))
        let haruDir = legacyRoot.appendingPathComponent("xsystem4/games/Haruurare")
        try fm.createDirectory(at: haruDir, withIntermediateDirectories: true)
        try Data("CodeName = \"haru.ain\"\r\nSaveFolder = \"SaveData\"\r\n".utf8).write(to: haruDir.appendingPathComponent("System40.ini"))
        try Data("CodeName = \"haru_c.ain\"\r\nSaveFolder = \"SaveData_C\"\r\n".utf8).write(to: haruDir.appendingPathComponent("AliceStart2.ini"))
        try Data("CodeName = \"haru_c.ain\"\r\nSaveFolder = \"SaveDataMod\"\r\n".utf8).write(to: haruDir.appendingPathComponent("CustomMod.ini"))
        try Data().write(to: haruDir.appendingPathComponent("haru.ain"))
        try Data().write(to: haruDir.appendingPathComponent("haru_c.ain"))
        let modernR10 = legacyRoot.appendingPathComponent("Games/Rance10")
        let legacyR10 = legacyRoot.appendingPathComponent("xsystem4/games/Rance10")
        for dir in [modernR10, legacyR10] {
            try fm.createDirectory(at: dir, withIntermediateDirectories: true)
            try Data("CodeName = \"Rance10.ain\"\r\n".utf8).write(to: dir.appendingPathComponent("AliceStart.ini"))
            try Data().write(to: dir.appendingPathComponent("Rance10.ain"))
        }
        let legacyLib = GameLibrary(documents: legacyRoot)
        legacyLib.refresh()
        let evrGame = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == evrDir.standardizedFileURL.path })!
        let expectedEvrSaves = legacyRoot.appendingPathComponent("xsystem4/saves/.launch-entries/EvenicleRance/fd86c01f18c45b45")
        let actualEvrSaves = MacPaths.saves(game: evrGame, name: legacyLib.saveDirectoryName(for: evrGame), root: legacyRoot)
        precondition(actualEvrSaves.standardizedFileURL.path == expectedEvrSaves.standardizedFileURL.path, "Expected \(expectedEvrSaves.path), got \(actualEvrSaves.path)")
        let actualLibEvrSaves = legacyLib.savesDirectory(for: evrGame)
        precondition(actualLibEvrSaves.standardizedFileURL.path == expectedEvrSaves.standardizedFileURL.path, "Expected \(expectedEvrSaves.path), got \(actualLibEvrSaves.path)")
        precondition(MacPaths.saveSyncName(game: evrGame, name: "EvenicleRance") == "EvenicleRance__fd86c01f18c45b45")
        let haruGame = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == haruDir.standardizedFileURL.path })!
        precondition(MacPaths.saves(game: haruGame, name: "Haruurare", bootEntry: "", root: legacyRoot).lastPathComponent == "fd79ab1f18b9ad3a")
        precondition(MacPaths.saves(game: haruGame, name: "Haruurare", bootEntry: "System40.ini", root: legacyRoot).standardizedFileURL.path == legacyRoot.appendingPathComponent("xsystem4/saves/Haruurare").standardizedFileURL.path)
        precondition(MacPaths.saves(game: haruGame, name: "Haruurare", bootEntry: "CustomMod.ini", root: legacyRoot).lastPathComponent == "e6905dd74663f734")
        let modernR10Game = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == modernR10.standardizedFileURL.path })!
        let legacyR10Game = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == legacyR10.standardizedFileURL.path })!
        precondition(modernR10Game.id == "Rance10" && legacyR10Game.id == "xsystem4/games/Rance10", "IDs: modern=\(modernR10Game.id) legacy=\(legacyR10Game.id)")
        let modernUpscaler = legacyLib.upscalingConfig(for: modernR10Game)
        let customFsr = GameLibrary.GameUpscalingConfig(mode: .fsr, strength: 105, deblur: 0, edgeThreshold: 20, softness: 10, antiRinging: true, vibrance: 15, gammaPercent: 110, minScalePercent: 115)
        legacyLib.setUpscalingConfig(customFsr, for: legacyR10Game)
        precondition(legacyLib.upscalingConfig(for: modernR10Game) == modernUpscaler)
        let legacyR10Plan = try MacLaunchPlan(game: legacyR10Game, library: legacyLib, root: legacyRoot,
            resources: legacyRoot.appendingPathComponent("Resources"), binaries: legacyRoot.appendingPathComponent("MacOS"),
            saves: legacyLib.savesDirectory(for: legacyR10Game), errorFile: legacyRoot.appendingPathComponent("error.txt"))
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER"] == "fsr")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_STRENGTH"] == "105")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_EDGE_THRESHOLD"] == "20")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_SOFTNESS"] == "10")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_ANTI_RING"] == "1")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_VIBRANCE"] == "15")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_GAMMA"] == "110")
        precondition(legacyR10Plan.environment["ALICEHUB_UPSCALER_MIN_SCALE"] == "115")
        // Unambiguous legacy launch preference migration (bootEntry + textEncoding).
        let legacyBootKey = "hub.system4BootEntry.Haruurare"
        let legacyEncKey = "hub.textEncoding.Haruurare"
        let scopedBootKey = "hub.system4BootEntry." + haruGame.id
        let scopedEncKey = "hub.textEncoding." + haruGame.id
        defer {
            for k in [legacyBootKey, legacyEncKey, scopedBootKey, scopedEncKey] {
                UserDefaults.standard.removeObject(forKey: k)
            }
        }
        UserDefaults.standard.set("CustomMod.ini", forKey: legacyBootKey)
        UserDefaults.standard.set("gbk", forKey: legacyEncKey)
        precondition(legacyLib.bootEntry(for: haruGame) == "CustomMod.ini")
        precondition(legacyLib.textEncoding(for: haruGame) == .gbk)
        legacyLib.delete(legacyR10Game)
        precondition(!fm.fileExists(atPath: legacyR10.path) && fm.fileExists(atPath: modernR10.path), "Deleting legacy copy must not delete modern copy")
        precondition(legacyLib.upscaler(for: legacyR10Game) == .standard)

        // exportAllSavesZip + importAllSavesZip preserve ALL locations (modern, same-named legacy, and .launch-entries)
        // losslessly using version 2 manifest, isolate rollback backups per installation, and reject case collisions.
        let backupSrc = root.appendingPathComponent("backup-src")
        let legacyOnlySlot = backupSrc.appendingPathComponent("xsystem4/saves/OnlyLegacy/slot.asd")
        let legacyCustomSlot = backupSrc.appendingPathComponent("xsystem4/saves/.launch-entries/EvenicleRance/fd86c01f18c45b45/slot.asd")
        try fm.createDirectory(at: legacyOnlySlot.deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.createDirectory(at: legacyCustomSlot.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("only-legacy".utf8).write(to: legacyOnlySlot)
        try Data("custom-entry".utf8).write(to: legacyCustomSlot)
        let legacyOnlyZip = root.appendingPathComponent("legacy-only.zip")
        let legacyExport = try SaveSyncFolder.exportAllSavesZip(documents: backupSrc, to: legacyOnlyZip)
        precondition(legacyExport.gameCount == 2 && legacyExport.fileCount == 2)
        // Add both modern and legacy saves sharing the same game name; NEITHER may be dropped.
        let dupModern = backupSrc.appendingPathComponent("Saves/DupGame/slot01.asd")
        let dupLegacy = backupSrc.appendingPathComponent("xsystem4/saves/DupGame/slot02.asd")
        let emptyModern = backupSrc.appendingPathComponent("Saves/OnlyLegacy")
        try fm.createDirectory(at: dupModern.deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.createDirectory(at: dupLegacy.deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.createDirectory(at: emptyModern, withIntermediateDirectories: true)
        try Data("modern-slot01".utf8).write(to: dupModern)
        try Data("legacy-slot02".utf8).write(to: dupLegacy)
        let mixedZip = root.appendingPathComponent("mixed.zip")
        let mixedExport = try SaveSyncFolder.exportAllSavesZip(documents: backupSrc, to: mixedZip)
        precondition(mixedExport.gameCount == 4 && mixedExport.fileCount == 4)
        // Restore into a root with pre-existing modern & legacy DupGame saves and verify separate rollback backup histories.
        let restoreRoot = root.appendingPathComponent("backup-restore")
        let restoreSupport = root.appendingPathComponent("backup-restore-support")
        let existingModernDup = restoreRoot.appendingPathComponent("Saves/DupGame/old-modern.asd")
        let existingLegacyDup = restoreRoot.appendingPathComponent("xsystem4/saves/DupGame/old-legacy.asd")
        try fm.createDirectory(at: existingModernDup.deletingLastPathComponent(), withIntermediateDirectories: true)
        try fm.createDirectory(at: existingLegacyDup.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("before-modern".utf8).write(to: existingModernDup)
        try Data("before-legacy".utf8).write(to: existingLegacyDup)
        let restored = try SaveSyncFolder.importAllSavesZip(from: mixedZip, documents: restoreRoot, support: restoreSupport)
        precondition(restored.gameCount == 4 && restored.fileCount == 4)
        try expectData(restoreRoot.appendingPathComponent("Saves/DupGame/slot01.asd"), "modern-slot01")
        try expectData(restoreRoot.appendingPathComponent("xsystem4/saves/DupGame/slot02.asd"), "legacy-slot02")
        try expectData(restoreRoot.appendingPathComponent("xsystem4/saves/OnlyLegacy/slot.asd"), "only-legacy")
        try expectData(restoreRoot.appendingPathComponent("xsystem4/saves/.launch-entries/EvenicleRance/fd86c01f18c45b45/slot.asd"), "custom-entry")
        let modernMgr = SaveManager(game: "DupGame", directoryURL: restoreRoot.appendingPathComponent("Saves/DupGame"), documents: restoreRoot, support: restoreSupport) { _, _ in }
        let legacyMgr = SaveManager(game: "DupGame", directoryURL: restoreRoot.appendingPathComponent("xsystem4/saves/DupGame"), documents: restoreRoot, support: restoreSupport) { _, _ in }
        precondition(modernMgr.backupDirectory != legacyMgr.backupDirectory, "Rollback backup directories must be isolated per installation")
        let modernBackups = try modernMgr.backups()
        let legacyBackups = try legacyMgr.backups()
        precondition(modernBackups.count == 1 && legacyBackups.count == 1)

        // Plain modern-only export stays version 1 for cross-platform compatibility.
        let modernOnlyRoot = root.appendingPathComponent("backup-modern-only")
        let modernOnlySlot = modernOnlyRoot.appendingPathComponent("Saves/PureModern/slot.asd")
        try fm.createDirectory(at: modernOnlySlot.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("pure-modern".utf8).write(to: modernOnlySlot)
        let modernOnlyZip = root.appendingPathComponent("modern-only.zip")
        _ = try SaveSyncFolder.exportAllSavesZip(documents: modernOnlyRoot, to: modernOnlyZip)
        let modernOnlyManifest = try SaveZip.read(modernOnlyZip).first(where: { $0.name == SaveSyncFolder.allSavesManifestEntryName })!
        let modernOnlyJSON = (try JSONSerialization.jsonObject(with: modernOnlyManifest.data) as? [String: Any]) ?? [:]
        precondition((modernOnlyJSON["version"] as? Int) == 1)

        // Reject case-colliding archive destinations on case-insensitive volumes without writing.
        if (try? restoreRoot.resourceValues(forKeys: [.volumeSupportsCaseSensitiveNamesKey]).volumeSupportsCaseSensitiveNames) != true {
            let collidingZip = root.appendingPathComponent("case-collide.zip")
            let manifestV1 = Data("{\"version\":1,\"kind\":\"all-saves\"}".utf8)
            try SaveZip.write([
                SaveZip.Entry(name: SaveSyncFolder.allSavesManifestEntryName, data: manifestV1),
                SaveZip.Entry(name: "CaseGame/slot.asd", data: Data("upper".utf8)),
                SaveZip.Entry(name: "casegame/slot.asd", data: Data("lower".utf8)),
            ], to: collidingZip)
            var rejectedCollision = false
            do {
                _ = try SaveSyncFolder.importAllSavesZip(from: collidingZip, documents: root.appendingPathComponent("collide-dest"), support: restoreSupport)
            } catch {
                rejectedCollision = true
            }
            precondition(rejectedCollision, "Case-colliding archive must be rejected on case-insensitive volumes")
        }

        // Shared ~/Library/Caches must never be enumerated by HubCacheFiles on non-sandboxed macOS.
        if let userCaches = fm.urls(for: .cachesDirectory, in: .userDomainMask).first {
            let guardTargets = HubCacheFiles(caches: userCaches, games: root.appendingPathComponent("empty-games")).targets(includeDownloads: false)
            precondition(guardTargets.isEmpty, "HubCacheFiles must refuse shared user Caches directory on macOS")
        }
        precondition(MacPaths.caches.path.hasPrefix(MacPaths.root.path))

        // Clearing download caches under Games must succeed even before Caches/ exists (isDirectory: true URL parity).
        let freshRoot = root.appendingPathComponent("fresh-cache-root")
        let freshGames = freshRoot.appendingPathComponent("Games")
        let partialDownload = freshGames.appendingPathComponent(".online-game-partial")
        try fm.createDirectory(at: partialDownload, withIntermediateDirectories: true)
        try Data("partial".utf8).write(to: partialDownload.appendingPathComponent("part.bin"))
        let freshCache = HubCacheFiles(
            caches: freshRoot.appendingPathComponent("Caches", isDirectory: true),
            games: freshGames,
            allowedRoot: freshRoot
        )
        try freshCache.clear(includeDownloads: true)
        precondition(!fm.fileExists(atPath: partialDownload.path), "Cache cleanup must clear Games download cache when Caches/ does not exist")

        // Archive with earlier loose demo .ain subfolder must still select the configured main game.
        let bonusPack = root.appendingPathComponent("bonus-and-main")
        let bonusDir = bonusPack.appendingPathComponent("Bonus")
        let mainDir = bonusPack.appendingPathComponent("MainGame")
        try fm.createDirectory(at: bonusDir, withIntermediateDirectories: true)
        try fm.createDirectory(at: mainDir, withIntermediateDirectories: true)
        try Data("demo".utf8).write(to: bonusDir.appendingPathComponent("Demo.ain"))
        try Data("GameName = \"Main\"\nCodeName = \"Game.ain\"\n".utf8).write(to: mainDir.appendingPathComponent("System40.ini"))
        try Data("main".utf8).write(to: mainDir.appendingPathComponent("Game.ain"))
        let bonusZip = root.appendingPathComponent("bonus-and-main.zip")
        let zip2 = Process(); zip2.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        zip2.arguments = ["-c", "-k", bonusPack.path, bonusZip.path]
        try zip2.run(); zip2.waitUntilExit(); precondition(zip2.terminationStatus == 0)
        let stageWork = root.appendingPathComponent("stage-work")
        try fm.createDirectory(at: stageWork, withIntermediateDirectories: true)
        let staged = try LocalGameImport.stageArchive(bonusZip, in: stageWork)
        precondition(staged.name == "MainGame" && fm.fileExists(atPath: staged.root.appendingPathComponent("Game.ain").path),
                     "Expected MainGame to win over loose Bonus/Demo.ain, got \(staged.name)")

        // Standalone root bare .ain with bundled BonusDemo subfolder must still select the root game.
        let standalonePack = root.appendingPathComponent("standalone-with-bonus")
        let bundledDemo = standalonePack.appendingPathComponent("BonusDemo")
        try fm.createDirectory(at: bundledDemo, withIntermediateDirectories: true)
        try Data("main".utf8).write(to: standalonePack.appendingPathComponent("MainGame.ain"))
        try Data("GameName = \"Bonus\"\nCodeName = \"Demo.ain\"\n".utf8).write(to: bundledDemo.appendingPathComponent("System40.ini"))
        try Data("demo".utf8).write(to: bundledDemo.appendingPathComponent("Demo.ain"))
        let standaloneZip = root.appendingPathComponent("StandaloneMain.zip")
        let zip3 = Process(); zip3.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        zip3.arguments = ["-c", "-k", standalonePack.path, standaloneZip.path]
        try zip3.run(); zip3.waitUntilExit(); precondition(zip3.terminationStatus == 0)
        let stageWork2 = root.appendingPathComponent("stage-work-2")
        try fm.createDirectory(at: stageWork2, withIntermediateDirectories: true)
        let stagedStandalone = try LocalGameImport.stageArchive(standaloneZip, in: stageWork2)
        precondition(stagedStandalone.name == "StandaloneMain" && fm.fileExists(atPath: stagedStandalone.root.appendingPathComponent("MainGame.ain").path),
                     "Expected StandaloneMain root to win over BonusDemo, got \(stagedStandalone.name)")

        // Outer README.txt beside sole wrapped standalone-AIN game folder with configured BonusDemo subfolder.
        let readmeWrapped = root.appendingPathComponent("readme-wrapped-standalone")
        let wrappedMain = readmeWrapped.appendingPathComponent("WrappedMain")
        let wrappedDemo = wrappedMain.appendingPathComponent("BonusDemo")
        try fm.createDirectory(at: wrappedDemo, withIntermediateDirectories: true)
        try Data("readme".utf8).write(to: readmeWrapped.appendingPathComponent("README.txt"))
        try Data("main".utf8).write(to: wrappedMain.appendingPathComponent("MainGame.ain"))
        try Data("GameName = \"Bonus\"\nCodeName = \"Demo.ain\"\n".utf8).write(to: wrappedDemo.appendingPathComponent("System40.ini"))
        try Data("demo".utf8).write(to: wrappedDemo.appendingPathComponent("Demo.ain"))
        let readmeZip = root.appendingPathComponent("ReadmeWrappedMain.zip")
        let zip4 = Process(); zip4.executableURL = URL(fileURLWithPath: "/usr/bin/ditto")
        zip4.arguments = ["-c", "-k", readmeWrapped.path, readmeZip.path]
        try zip4.run(); zip4.waitUntilExit(); precondition(zip4.terminationStatus == 0)
        let stageWork3 = root.appendingPathComponent("stage-work-3")
        try fm.createDirectory(at: stageWork3, withIntermediateDirectories: true)
        let stagedReadme = try LocalGameImport.stageArchive(readmeZip, in: stageWork3)
        precondition(stagedReadme.name == "WrappedMain" && fm.fileExists(atPath: stagedReadme.root.appendingPathComponent("MainGame.ain").path),
                     "Expected WrappedMain beside README.txt to win over BonusDemo, got \(stagedReadme.name)")

        // MacPaths.identity must match before and after creating a leaf under a symlinked parent.
        let realParent = root.appendingPathComponent("real-parent")
        let linkParent = root.appendingPathComponent("link-parent")
        try fm.createDirectory(at: realParent, withIntermediateDirectories: true)
        try fm.createSymbolicLink(at: linkParent, withDestinationURL: realParent)
        let beforeCreate = MacPaths.identity(linkParent.appendingPathComponent("FutureSave"))
        try fm.createDirectory(at: realParent.appendingPathComponent("FutureSave"), withIntermediateDirectories: true)
        let afterCreate = MacPaths.identity(linkParent.appendingPathComponent("FutureSave"))
        precondition(beforeCreate == afterCreate, "MacPaths.identity diverged across symlinked leaf creation")

        // AllCgSaveCatalog merges verified pack into macOS SaveManager while preserving existing slots and creating a backup.
        precondition(AllCgSaveCatalog.normalizeGameID("escalayer_reboot") == "escalayerreboot")
        let cgRoot = root.appendingPathComponent("allcg-macos")
        let cgSupport = root.appendingPathComponent("allcg-support")
        let cgDir = cgRoot.appendingPathComponent("Saves/AllCgTest")
        try fm.createDirectory(at: cgDir, withIntermediateDirectories: true)
        try Data("story-slot".utf8).write(to: cgDir.appendingPathComponent("01.asd"))
        let cgMgr = SaveManager(game: "AllCgTest", directoryURL: cgDir, documents: cgRoot, support: cgSupport) { _, _ in }
        let cgZipURL = root.appendingPathComponent("allcg-mac.zip")
        try SaveZip.write([SaveZip.Entry(name: "AFCGMode.asd", data: Data("mac-cg".utf8))], to: cgZipURL)
        let cgZipBytes = try Data(contentsOf: cgZipURL)
        let cgInstalled = try AllCgSaveCatalog.installVerifiedPack(cgZipBytes, into: cgMgr)
        precondition(cgInstalled == 1)
        let macSlot01 = try Data(contentsOf: cgDir.appendingPathComponent("01.asd"))
        let macCgMode = try Data(contentsOf: cgDir.appendingPathComponent("AFCGMode.asd"))
        precondition(macSlot01 == Data("story-slot".utf8))
        precondition(macCgMode == Data("mac-cg".utf8))
        let macCgBackups = try cgMgr.backups()
        precondition(macCgBackups.count == 1)

        // macOS UpdateCheck selects the architecture-matched ZIP and store.000.moe endpoint.
        #if arch(x86_64)
        let expectedMacSuffix = "-macos-x86_64.zip"
        let expectedMacArch = "x86_64"
        let expectedMacStore = "https://store.000.moe/macos-intel/latest.json"
        let expectedMacMirror = "https://store.000.moe/macos-intel/AliceHub-c351b0c-macos-x86_64.zip"
        let expectedMacSize: Int64 = 44556677
        let wrongMacArch = "arm64"
        #else
        let expectedMacSuffix = "-macos-arm64.zip"
        let expectedMacArch = "arm64"
        let expectedMacStore = "https://store.000.moe/macos/latest.json"
        let expectedMacMirror = "https://store.000.moe/macos/AliceHub-c351b0c-macos-arm64.zip"
        let expectedMacSize: Int64 = 33445566
        let wrongMacArch = "x86_64"
        #endif
        precondition(UpdateCheck.macAssetSuffix == expectedMacSuffix)
        precondition(UpdateCheck.storeMacLatestURL.absoluteString == expectedMacStore)
        let ghMacRelease = Data(#"{"tag_name":"c351b0c","name":"AliceHub c351b0c","body":"Fix update","html_url":"https://github.com/TomorrowX6/AliceHub/releases/tag/c351b0c","assets":[{"name":"AliceHub-c351b0c-ios-unsigned.ipa","size":11223344,"browser_download_url":"https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-ios-unsigned.ipa"},{"name":"AliceHub-c351b0c-macos-arm64.zip","size":33445566,"browser_download_url":"https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-macos-arm64.zip"},{"name":"AliceHub-c351b0c-macos-x86_64.zip","size":44556677,"browser_download_url":"https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c-macos-x86_64.zip"}]}"#.utf8)
        let parsedMacGH = UpdateCheck.parseGitHubRelease(ghMacRelease)
        precondition(parsedMacGH?.tag == "c351b0c")
        precondition(parsedMacGH?.ipaName == "AliceHub-c351b0c\(expectedMacSuffix)")
        precondition(parsedMacGH?.ipaSize == expectedMacSize)
        precondition(parsedMacGH?.ipaURLs.count == 1)
        precondition(parsedMacGH?.ipaURLs.first?.absoluteString.hasSuffix(expectedMacSuffix) == true)
        let macSha = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        let macStoreJSON = Data("{\"version\":\"c351b0c\",\"published\":\"2026-04-01T00:00:00Z\",\"arch\":\"\(expectedMacArch)\",\"filename\":\"AliceHub-c351b0c\(expectedMacSuffix)\",\"size\":\(expectedMacSize),\"sha256\":\"\(macSha)\",\"downloadUrl\":\"\(expectedMacMirror)\",\"githubUrl\":\"https://github.com/TomorrowX6/AliceHub/releases/download/c351b0c/AliceHub-c351b0c\(expectedMacSuffix)\"}".utf8)
        let mergedMac = UpdateCheck.mergeMacStoreMirror(parsedMacGH!, latestData: macStoreJSON)
        precondition(mergedMac.ipaURLs.count == 2)
        precondition(mergedMac.ipaURLs[0].absoluteString == expectedMacMirror)
        precondition(mergedMac.sha256 == macSha)
        let macCommit = "abcdef0123456789abcdef0123456789abcdef01"
        let fromMacStore = UpdateCheck.parseMacStoreLatest(macStoreJSON, currentCommit: macCommit)
        precondition(fromMacStore?.tag == "c351b0c" && fromMacStore?.sha256 == macSha && fromMacStore?.ipaURLs.first?.absoluteString == expectedMacMirror)
        precondition(UpdateCheck.parseMacStoreLatest(macStoreJSON, currentCommit: "c351b0c8aa2dc093969bff51696a12cc8edd5eb8") == nil)
        let wrongArchJSON = Data("{\"version\":\"c351b0c\",\"arch\":\"\(wrongMacArch)\",\"filename\":\"AliceHub-c351b0c\(expectedMacSuffix)\",\"downloadUrl\":\"\(expectedMacMirror)\"}".utf8)
        precondition(UpdateCheck.parseMacStoreLatest(wrongArchJSON, currentCommit: macCommit) == nil)
        precondition(UpdateCheck.mergeMacStoreMirror(parsedMacGH!, latestData: wrongArchJSON).ipaURLs.count == 1)
        let publishedEpoch = UpdateCheck.parseMacStorePublished(macStoreJSON)
        precondition(publishedEpoch != nil && publishedEpoch! > 0)
        precondition(UpdateCheck.isMacStoreReleaseNewer(macStoreJSON, currentCommit: macCommit, currentBuildTimestamp: publishedEpoch! - 60))
        precondition(!UpdateCheck.isMacStoreReleaseNewer(macStoreJSON, currentCommit: macCommit, currentBuildTimestamp: publishedEpoch!))
        precondition(!UpdateCheck.isMacStoreReleaseNewer(macStoreJSON, currentCommit: macCommit, currentBuildTimestamp: publishedEpoch! + 60))
        precondition(!UpdateCheck.isMacStoreReleaseNewer(macStoreJSON, currentCommit: macCommit, currentBuildTimestamp: nil))
        precondition(!UpdateCheck.isMacStoreReleaseNewer(macStoreJSON, currentCommit: macCommit, currentBuildTimestamp: 0))
        precondition(!UpdateCheck.isMacStoreReleaseNewer(macStoreJSON, currentCommit: "c351b0c8aa2dc093969bff51696a12cc8edd5eb8", currentBuildTimestamp: publishedEpoch! - 60))
        precondition(!UpdateCheck.isMacStoreReleaseNewer(wrongArchJSON, currentCommit: macCommit, currentBuildTimestamp: publishedEpoch! - 60))

        print("PASS: native and legacy save sync locations, scoped conflict resolution, legacy custom SaveFolder, same-named Game.id, all-saves export, and macOS cache isolation")
        print("PASS: folder import, Chinese/space paths, engine detection, launch plan, duplicate preservation, ZIP import")
    }
}
