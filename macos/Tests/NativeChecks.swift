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
        print("PASS: native and legacy save sync locations")
        print("PASS: folder import, Chinese/space paths, engine detection, launch plan, duplicate preservation, ZIP import")
    }
}
