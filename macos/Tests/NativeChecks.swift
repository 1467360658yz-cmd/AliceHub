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
        let legacySync = SaveSync(game: "Legacy", documents: syncRoot, folder: cloud, directoryURL: legacy.deletingLastPathComponent())
        _ = try legacySync.sync()
        let uploadedLegacy = try Data(contentsOf: cloud.appendingPathComponent("Legacy/slot.asd"))
        precondition(uploadedLegacy == Data("legacy-save".utf8))
        // A same-name modern directory must never redirect an explicit legacy sync.
        let modern = syncRoot.appendingPathComponent("Saves/Legacy/slot.asd")
        try fm.createDirectory(at: modern.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("modern-untouched".utf8).write(to: modern)
        _ = try legacySync.sync()
        let modernData = try Data(contentsOf: modern)
        precondition(modernData == Data("modern-untouched".utf8))
        // First launch restores remote saves into the exact, not-yet-created directory.
        let fresh = syncRoot.appendingPathComponent("xsystem4/saves/Fresh")
        let remoteFresh = cloud.appendingPathComponent("Fresh/slot.asd")
        try fm.createDirectory(at: remoteFresh.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data("cloud-save".utf8).write(to: remoteFresh)
        let firstSync = SaveSync(game: "Fresh", documents: syncRoot, folder: cloud, directoryURL: fresh)
        _ = try firstSync.sync()
        let restored = try Data(contentsOf: fresh.appendingPathComponent("slot.asd"))
        precondition(restored == Data("cloud-save".utf8))
        precondition(!fm.fileExists(atPath: syncRoot.appendingPathComponent("Saves/Fresh").path))
        let manager = SaveManager(game: "Legacy", directoryURL: legacy.deletingLastPathComponent(), documents: syncRoot, support: root.appendingPathComponent("backup-support")) { _, _ in }
        try manager.backup()
        let backups = try fm.contentsOfDirectory(atPath: manager.backupDirectory.path)
        precondition(!backups.isEmpty)
        let cacheRoot = root.appendingPathComponent("private")
        let privateCache = cacheRoot.appendingPathComponent("Caches")
        let privateGames = cacheRoot.appendingPathComponent("Games")
        let otherCache = root.appendingPathComponent("other-cache")
        for dir in [privateCache, privateGames, otherCache] { try fm.createDirectory(at: dir, withIntermediateDirectories: true) }
        try Data("keep".utf8).write(to: otherCache.appendingPathComponent("marker"))
        try Data("clear".utf8).write(to: privateCache.appendingPathComponent("marker"))
        try HubCacheFiles(caches: privateCache, games: privateGames, allowedRoot: cacheRoot).clear(includeDownloads: false)
        precondition(!fm.fileExists(atPath: privateCache.appendingPathComponent("marker").path))
        do {
            try HubCacheFiles(caches: otherCache, games: privateGames, allowedRoot: cacheRoot).clear(includeDownloads: true)
            preconditionFailure("outside cache accepted")
        } catch {}
        precondition(fm.fileExists(atPath: otherCache.appendingPathComponent("marker").path))
        try fm.removeItem(at: privateCache)
        try fm.createSymbolicLink(at: privateCache, withDestinationURL: otherCache)
        do {
            try HubCacheFiles(caches: privateCache, games: privateGames, allowedRoot: cacheRoot).clear(includeDownloads: true)
            preconditionFailure("symlink cache accepted")
        } catch {}
        precondition(fm.fileExists(atPath: otherCache.appendingPathComponent("marker").path))
        print("PASS: native and legacy save sync locations")
        print("PASS: folder import, Chinese/space paths, engine detection, launch plan, duplicate preservation, ZIP import")
    }
}
