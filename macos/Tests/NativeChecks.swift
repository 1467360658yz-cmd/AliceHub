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
        let plan = try MacLaunchPlan(game: game, library: library, root: root,
            resources: root.appendingPathComponent("Resources"), binaries: root.appendingPathComponent("MacOS"),
            saves: root.appendingPathComponent("存檔 路徑"), errorFile: root.appendingPathComponent("error.txt"))
        precondition(plan.executable.lastPathComponent == "xsystem35")
        precondition(plan.workingDirectory == game.url)
        precondition(plan.environment["ALICEHUB_GAME_DIR"] == game.url.path)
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
        precondition(try Data(contentsOf: legacyTarget.appendingPathComponent("slot.asd")) == Data("cloud-legacy".utf8))
        precondition(try Data(contentsOf: bothModern) == Data("modern-active".utf8))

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
        precondition(try Data(contentsOf: conflictLegacyDir.appendingPathComponent("slot.asd")) == Data("cloud-v1".utf8))
        precondition(try Data(contentsOf: conflictModernDir.appendingPathComponent("slot.asd")) == Data("modern-untouched".utf8))
        precondition(SaveSyncFolder.conflictedPaths(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir).isEmpty)
        try Data("legacy-v2".utf8).write(to: conflictLegacyDir.appendingPathComponent("slot.asd"))
        try Data("cloud-v2".utf8).write(to: conflictRemoteDir.appendingPathComponent("slot.asd"))
        let secondConflict = try SaveSyncFolder.sync(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir)
        precondition(secondConflict?.conflicts == 1, "Expected second conflict on legacy save")
        try SaveSyncFolder.resolveConflict(game: "ConflictGame", path: "slot.asd", keepLocal: true, documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir)
        precondition(try Data(contentsOf: conflictRemoteDir.appendingPathComponent("slot.asd")) == Data("legacy-v2".utf8))
        precondition(try Data(contentsOf: conflictModernDir.appendingPathComponent("slot.asd")) == Data("modern-untouched".utf8))
        precondition(SaveSyncFolder.conflictedPaths(game: "ConflictGame", documents: syncRoot, support: supportDir, localDirectory: conflictLegacyDir).isEmpty)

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
        precondition(MacPaths.saves(game: evrGame, name: legacyLib.saveDirectoryName(for: evrGame), root: legacyRoot).standardizedFileURL.path == expectedEvrSaves.standardizedFileURL.path)
        precondition(legacyLib.savesDirectory(for: evrGame).standardizedFileURL.path == expectedEvrSaves.standardizedFileURL.path)
        precondition(MacPaths.saveSyncName(game: evrGame, name: "EvenicleRance") == "EvenicleRance__fd86c01f18c45b45")
        let haruGame = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == haruDir.standardizedFileURL.path })!
        precondition(MacPaths.saves(game: haruGame, name: "Haruurare", bootEntry: "", root: legacyRoot).lastPathComponent == "fd79ab1f18b9ad3a")
        precondition(MacPaths.saves(game: haruGame, name: "Haruurare", bootEntry: "System40.ini", root: legacyRoot).standardizedFileURL.path == legacyRoot.appendingPathComponent("xsystem4/saves/Haruurare").standardizedFileURL.path)
        precondition(MacPaths.saves(game: haruGame, name: "Haruurare", bootEntry: "CustomMod.ini", root: legacyRoot).lastPathComponent == "e6905dd74663f734")
        let modernR10Game = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == modernR10.standardizedFileURL.path })!
        let legacyR10Game = legacyLib.games.first(where: { $0.url.standardizedFileURL.path == legacyR10.standardizedFileURL.path })!
        precondition(modernR10Game.id == "Rance10" && legacyR10Game.id == "xsystem4/games/Rance10")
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

        // Unambiguous legacy sync state migration preserves prior baseline without false conflicts.
        let migRoot = root.appendingPathComponent("sync-migrate")
        let migLegacyDir = migRoot.appendingPathComponent("xsystem4/saves/SoloLegacy")
        let migRemoteDir = cloud.appendingPathComponent("SoloLegacy")
        try fm.createDirectory(at: migLegacyDir, withIntermediateDirectories: true)
        try fm.createDirectory(at: migRemoteDir, withIntermediateDirectories: true)
        try Data("v1".utf8).write(to: migLegacyDir.appendingPathComponent("slot.asd"))
        let migFolderID = UserDefaults.standard.string(forKey: "hub.saveSync.folderID") ?? "default"
        let migStateDir = supportDir.appendingPathComponent("save_sync/\(migFolderID)")
        let legacyUnscopedState = migStateDir.appendingPathComponent("SoloLegacy.json")
        _ = try SaveSync(game: "SoloLegacy", documents: migRoot, folder: cloud, state: legacyUnscopedState, localDirectory: migLegacyDir).sync()
        precondition(fm.fileExists(atPath: legacyUnscopedState.path))
        // Now edit locally only: migrated baseline must upload cleanly with 0 conflicts.
        try Data("v2".utf8).write(to: migLegacyDir.appendingPathComponent("slot.asd"))
        let migSummary = try SaveSyncFolder.sync(game: "SoloLegacy", documents: migRoot, support: supportDir, localDirectory: migLegacyDir)
        precondition(migSummary?.conflicts == 0 && migSummary?.pushed == 1)
        precondition(try Data(contentsOf: migRemoteDir.appendingPathComponent("slot.asd")) == Data("v2".utf8))

        // exportAllSavesZip + importAllSavesZip preserve ALL locations (modern, same-named legacy, and .launch-entries) losslessly.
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
        // Restore into a fresh root and verify every modern, legacy, and .launch-entries file lands at its original layout.
        let restoreRoot = root.appendingPathComponent("backup-restore")
        let restoreSupport = root.appendingPathComponent("backup-restore-support")
        let restored = try SaveSyncFolder.importAllSavesZip(from: mixedZip, documents: restoreRoot, support: restoreSupport)
        precondition(restored.gameCount == 4 && restored.fileCount == 4)
        precondition(try Data(contentsOf: restoreRoot.appendingPathComponent("Saves/DupGame/slot01.asd")) == Data("modern-slot01".utf8))
        precondition(try Data(contentsOf: restoreRoot.appendingPathComponent("xsystem4/saves/DupGame/slot02.asd")) == Data("legacy-slot02".utf8))
        precondition(try Data(contentsOf: restoreRoot.appendingPathComponent("xsystem4/saves/OnlyLegacy/slot.asd")) == Data("only-legacy".utf8))
        precondition(try Data(contentsOf: restoreRoot.appendingPathComponent("xsystem4/saves/.launch-entries/EvenicleRance/fd86c01f18c45b45/slot.asd")) == Data("custom-entry".utf8))

        // Shared ~/Library/Caches must never be enumerated by HubCacheFiles on non-sandboxed macOS.
        if let userCaches = fm.urls(for: .cachesDirectory, in: .userDomainMask).first {
            let guardTargets = HubCacheFiles(caches: userCaches, games: root.appendingPathComponent("empty-games")).targets(includeDownloads: false)
            precondition(guardTargets.isEmpty, "HubCacheFiles must refuse shared user Caches directory on macOS")
        }
        precondition(MacPaths.caches.path.hasPrefix(MacPaths.root.path))
        print("PASS: native and legacy save sync locations, scoped conflict resolution, legacy custom SaveFolder, same-named Game.id, all-saves export, and macOS cache isolation")
        print("PASS: folder import, Chinese/space paths, engine detection, launch plan, duplicate preservation, ZIP import")
    }
}
