import Foundation

private final class FetchCounter: @unchecked Sendable {
    private let lock = NSLock()
    private var value = 0
    func increment() -> Int {
        lock.lock()
        defer { lock.unlock() }
        value += 1
        return value
    }
    var count: Int {
        lock.lock()
        defer { lock.unlock() }
        return value
    }
}

@main
struct SaveManagerChecks {
    static func check(_ value: Bool) { precondition(value) }
    static func main() async throws {
        let files = FileManager.default
        let root = URL(fileURLWithPath: CommandLine.arguments[1])
        let documents = root.appendingPathComponent("Documents")
        let support = root.appendingPathComponent("Support")
        var calls: [String] = []
        let manager = SaveManager(game: "测试游戏", documents: documents, support: support) { source, target in
            calls.append(source.lastPathComponent)
            let data = try Data(contentsOf: source)
            try (data.prefix(8) == SaveManager.magic ? Data("GD-converted".utf8) : data).write(to: target)
        }
        func write(_ name: String, _ data: Data, under directory: URL? = nil) throws {
            let target = (directory ?? manager.directory).appendingPathComponent(name)
            try files.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
            try data.write(to: target)
        }
        func text(_ name: String, _ value: String, under directory: URL? = nil) throws {
            try write(name, Data(value.utf8), under: directory)
        }
        func read(_ name: String) throws -> String { String(decoding: try Data(contentsOf: manager.directory.appendingPathComponent(name)), as: UTF8.self) }
        func rejects(_ work: () throws -> Void) {
            do { try work(); preconditionFailure("Expected rejection") } catch {}
        }
        func rejectsAsync(_ work: () async throws -> Void) async {
            do { try await work(); preconditionFailure("Expected rejection") } catch {}
        }
        let zip = root.appendingPathComponent("roundtrip.zip")
        let original = [SaveZip.Entry(name: "SaveData/日本語/测试.asd", data: Data("hello".utf8)), SaveZip.Entry(name: "SaveData/empty", data: Data())]
        try SaveZip.write(original, to: zip)
        let roundtrip = try SaveZip.read(zip)
        check(roundtrip.map(\.name) == original.map(\.name) && roundtrip.map(\.data) == original.map(\.data))
        let emptyZip = root.appendingPathComponent("empty.zip")
        try SaveZip.write([], to: emptyZip)
        check(try SaveZip.read(emptyZip).isEmpty)
        var corrupt = try Data(contentsOf: zip)
        let central = corrupt.range(of: Data([0x50, 0x4b, 0x01, 0x02]))!.lowerBound
        corrupt[central + 16] ^= 1
        let bad = root.appendingPathComponent("bad.zip")
        try corrupt.write(to: bad)
        rejects { _ = try SaveZip.read(bad) }
        let sizeBad = root.appendingPathComponent("bad-size.zip")
        var badSize = try Data(contentsOf: zip)
        badSize[central + 24] ^= 1
        try badSize.write(to: sizeBad)
        rejects { _ = try SaveZip.read(sizeBad) }
        check(try manager.backup() == nil)
        try text("slot.asd", "old")
        try text(".secret", "secret")
        try text(".settings/config", "settings")
        try text("nested/.hidden/data", "hidden")
        check(try manager.list().map(\.path) == ["slot.asd"])
        for _ in 0..<7 { try manager.backup() }
        check(try manager.backups().count == 5)
        let backup = try manager.backups()[0]
        try files.copyItem(at: backup, to: root.appendingPathComponent("interop.zip"))
        try text("slot.asd", "changed")
        try text("extra.asd", "remove")
        try manager.restore(backup)
        check(try read("slot.asd") == "old")
        check(!files.fileExists(atPath: manager.directory.appendingPathComponent("extra.asd").path))
        check(try read(".secret") == "secret" && read(".settings/config") == "settings")
        check(try read("nested/.hidden/data") == "hidden")
        let attack = root.appendingPathComponent("attack.zip")
        try SaveZip.write([.init(name: "SaveData/../escape", data: Data())], to: attack)
        rejects { try manager.restore(attack) }
        rejects { try manager.restore(bad) }
        check(try read("slot.asd") == "old" && read(".secret") == "secret")
        var failedSwap = false
        let rollback = SaveManager(game: "测试游戏", documents: documents, support: support, move: { source, target in
            if source.lastPathComponent.hasPrefix(".restore_staging_") && !failedSwap {
                failedSwap = true
                throw SaveManager.Failure.swap
            }
            try files.moveItem(at: source, to: target)
        }, converter: { try files.copyItem(at: $0, to: $1) })
        rejects { try rollback.restore(zip) }
        check(try failedSwap && read("slot.asd") == "old")
        let folder = root.appendingPathComponent("Import")
        try text("SaveData/slot.asd", "merged", under: folder)
        try text("SaveData/sub/new.sav", "new", under: folder)
        try manager.importURLs([folder], folder: true)
        check(try read("slot.asd") == "merged" && read("sub/new.sav") == "new")
        try manager.importURLs([root.appendingPathComponent("android.zip")])
        check(try read("android.asd") == "android" && read("slot.asd") == "merged")
        try manager.restore(root.appendingPathComponent("android.zip"))
        check(try manager.list().map(\.path) == ["android.asd"])
        try manager.importURLs([root.appendingPathComponent("wrapped.zip")])
        check(try read("wrapped.sav") == "wrapped")
        try manager.importURLs([root.appendingPathComponent("discovery.zip")])
        check(try read("depth.asd") == "depth")
        check(!files.fileExists(atPath: manager.directory.appendingPathComponent("readme.txt").path))
        rejects { try manager.importURLs([attack]) }
        rejects { try manager.importURLs([bad]) }
        check(try read("android.asd") == "android")
        let stored = try SaveZip.read(root.appendingPathComponent("stored.zip"))
        check(stored[0].data == Data("stored".utf8))
        try text("keep.bak", "bak")
        try text("debug.LOG", "log")
        try write("struct.asd", SaveManager.magic + Data([2, 3]))
        let pcZip = root.appendingPathComponent("pc.zip")
        let counts = try manager.export(to: pcZip, pc: true, zip: true)
        check(counts == (4, 1) && calls.sorted() == ["android.asd", "depth.asd", "struct.asd", "wrapped.sav"])
        let pcEntries = try SaveZip.read(pcZip)
        check(pcEntries.first { $0.name == "SaveData/android.asd" }!.data == Data("android".utf8))
        check(pcEntries.first { $0.name == "SaveData/struct.asd" }!.data == Data("GD-converted".utf8))
        let rawFolder = root.appendingPathComponent("RawExport")
        _ = try manager.export(to: rawFolder, pc: false, zip: false)
        check(try Data(contentsOf: rawFolder.appendingPathComponent("SaveData/struct.asd")).prefix(8) == SaveManager.magic)
        if root.path.hasPrefix("/var/") {
            let picked = URL(fileURLWithPath: "/private" + root.path).appendingPathComponent("PickedFolder")
            try files.createDirectory(at: picked, withIntermediateDirectories: true)
            check(try manager.export(to: picked, pc: false, zip: false) == (manager.list().count, 0))
            check(try Data(contentsOf: picked.appendingPathComponent("SaveData/android.asd")) == Data("android".utf8))
        }
        let outside = root.appendingPathComponent("outside.asd")
        try Data("outside".utf8).write(to: outside)
        let link = rawFolder.appendingPathComponent("SaveData/android.asd")
        try files.removeItem(at: link)
        try files.createSymbolicLink(at: link, withDestinationURL: outside)
        rejects { _ = try manager.export(to: rawFolder, pc: false, zip: false) }
        check(try files.destinationOfSymbolicLink(atPath: link.path) == outside.path)
        check(try Data(contentsOf: outside) == Data("outside".utf8))
        let entry = try manager.list().first { $0.path == "android.asd" }!
        let single = root.appendingPathComponent("single.asd")
        check(try manager.export(to: single, pc: false, zip: false, single: entry) == (1, 0))
        check(try Data(contentsOf: single) == Data("android".utf8))
        let pcFolder = root.appendingPathComponent("PCExport")
        check(try manager.export(to: pcFolder, pc: true, zip: false) == (4, 1))
        check(try Data(contentsOf: pcFolder.appendingPathComponent("SaveData/struct.asd")) == Data("GD-converted".utf8))
        try manager.duplicate(entry)
        check(try read("android.asd.bak") == "android")
        try text("android.asd.bak", "overwrite")
        try manager.duplicate(entry)
        check(try read("android.asd.bak") == "android")
        try manager.delete(entry)
        check(!files.fileExists(atPath: entry.url.path))
        try text("nested/original.asd", "original")
        let nested = try manager.list().first { $0.path == "nested/original.asd" }!
        for name in ["", ".", "../escape", "also\\escape", ".hidden", "bad\0name"] {
            rejects { try manager.rename(nested, named: name) }
            rejects { try manager.duplicate(nested, named: name) }
        }
        rejects { try manager.duplicate(nested, named: "original.asd", overwrite: true) }
        try manager.duplicate(nested, named: "  副本.asd  ")
        check(try read("nested/副本.asd") == "original")
        try text("nested/副本.asd", "copy")
        rejects { try manager.duplicate(nested, named: "副本.asd") }
        rejects { try manager.rename(nested, named: "副本.asd") }
        check(try read("nested/副本.asd") == "copy")
        try manager.duplicate(nested, named: "副本.asd", overwrite: true)
        check(try read("nested/副本.asd") == "original")
        try manager.rename(nested, named: "改名.asd")
        check(!files.fileExists(atPath: nested.url.path))
        check(try read("nested/改名.asd") == "original")
        print("PASS: named copy/overwrite, rename, collision and invalid names")
        try manager.clear()
        check(try manager.list().isEmpty && read(".secret") == "secret")
        check(try manager.backup() == nil)
        let hiddenZip = root.appendingPathComponent("hidden.zip")
        try SaveZip.write([.init(name: "SaveData/.secret", data: Data("replace".utf8))], to: hiddenZip)
        try manager.restore(hiddenZip)
        check(try manager.list().isEmpty && read(".secret") == "secret")
        let broken = SaveManager(game: "失败", documents: documents, support: support) { _, _ in throw SaveManager.Failure.conversion }
        try text("x.asd", "x", under: broken.directory)
        do {
            _ = try broken.export(to: root.appendingPathComponent("failed.zip"), pc: true, zip: true)
            preconditionFailure("Expected rejection")
        } catch let error as SaveManager.Failure {
            if case .conversionFile(let name) = error { check(name == "x.asd") }
            else { preconditionFailure("Expected conversionFile error") }
        }

        // PC export compat checks: .comment skipped, non-X4SS repair counted, converted XPE cleared, unconverted XPE reported, unconverted X4SS rejected, AIN resolution
        var pcCalls: [String] = []
        let pcCompat = SaveManager(
            game: "pc-compat",
            documents: documents,
            support: support,
            hasXSystem4OnlyState: { (try? Data(contentsOf: $0)) == Data("resume-xpe".utf8) }
        ) { source, target in
            pcCalls.append(source.lastPathComponent)
            let data = try Data(contentsOf: source)
            if source.lastPathComponent == "01.asd" {
                try (data + Data("-folded-comment".utf8)).write(to: target)
            } else if source.lastPathComponent == "02.asd" {
                try Data("resume-native-pc".utf8).write(to: target)
            } else {
                try data.write(to: target)
            }
        }
        try text("00.asd", "resume-xpe", under: pcCompat.directory)
        try text("01.asd", "gsave-v8", under: pcCompat.directory)
        try text("02.asd", "resume-xpe", under: pcCompat.directory)
        try text("01.asd.comment", "sidecar", under: pcCompat.directory)
        try text("old.asd.bak", "bak", under: pcCompat.directory)
        try text("GlobalSave.asd.mod.absent", "", under: pcCompat.directory)
        let compatZip = root.appendingPathComponent("pc-compat.zip")
        let summary = try pcCompat.exportWithReport(to: compatZip, pc: true, zip: true)
        check(summary == SaveManager.ExportSummary(exported: 3, converted: 2, xsystem4OnlyFiles: ["00.asd"]))
        check(pcCalls.sorted() == ["00.asd", "01.asd", "02.asd"])
        let compatEntries = try SaveZip.read(compatZip)
        check(compatEntries.map(\.name).sorted() == ["SaveData/00.asd", "SaveData/01.asd", "SaveData/02.asd"])
        check(compatEntries.first { $0.name == "SaveData/01.asd" }!.data == Data("gsave-v8-folded-comment".utf8))
        check(compatEntries.first { $0.name == "SaveData/02.asd" }!.data == Data("resume-native-pc".utf8))
        let rawCompatZip = root.appendingPathComponent("raw-compat.zip")
        let rawSummary = try pcCompat.exportWithReport(to: rawCompatZip, pc: false, zip: true)
        check(rawSummary.exported == 6 && rawSummary.converted == 0 && rawSummary.xsystem4OnlyFiles.isEmpty)

        let passthroughX4ss = SaveManager(game: "x4ss-fail", documents: documents, support: support) { source, target in
            try files.copyItem(at: source, to: target)
        }
        try write("bad.asd", SaveManager.magic + Data([9, 9]), under: passthroughX4ss.directory)
        rejects { _ = try passthroughX4ss.exportWithReport(to: root.appendingPathComponent("bad-x4ss.zip"), pc: true, zip: true) }

        let ainGameDir = root.appendingPathComponent("DohnaGame")
        try files.createDirectory(at: ainGameDir, withIntermediateDirectories: true)
        let dohnaAin = ainGameDir.appendingPathComponent("dohnadohna.ain")
        try Data().write(to: dohnaAin)
        try Data("CodeName = \"dohnadohna.ain\"\nSaveFolder = \"SaveData\"\n".utf8).write(to: ainGameDir.appendingPathComponent("System40.ini"))
        let resolvedDohna = SaveManager.resolveAinPath(in: ainGameDir)
        check(resolvedDohna.map { URL(fileURLWithPath: $0).resolvingSymlinksInPath().path } == dohnaAin.resolvingSymlinksInPath().path)
        let sys39Dir = root.appendingPathComponent("Sys39Game")
        try files.createDirectory(at: sys39Dir, withIntermediateDirectories: true)
        try Data().write(to: sys39Dir.appendingPathComponent("System39.ain"))
        check(SaveManager.resolveAinPath(in: sys39Dir) == nil)

        let mojibakeDir = root.appendingPathComponent("MojibakeGame")
        try files.createDirectory(at: mojibakeDir, withIntermediateDirectories: true)
        try Data().write(to: mojibakeDir.appendingPathComponent("00_fallback.ain"))
        let mojibakeAin = mojibakeDir.appendingPathComponent("儔儞僗丒僋僄僗僩.ain")
        try Data().write(to: mojibakeAin)
        try Data("CodeName = \"ランス・クエスト.ain\"\n".utf8).write(to: mojibakeDir.appendingPathComponent("System40.ini"))
        let resolvedMojibake = SaveManager.resolveAinPath(in: mojibakeDir)
        check(resolvedMojibake.map { URL(fileURLWithPath: $0).resolvingSymlinksInPath().path } == mojibakeAin.resolvingSymlinksInPath().path)

        // SaveFolder resolution preserves SaveDataDSR even when isDaiSengokuSave is false (legacy unsuffixed local save dir)
        let legacyDsrDir = root.appendingPathComponent("LegacyDsrResolve")
        try files.createDirectory(at: legacyDsrDir, withIntermediateDirectories: true)
        try Data("CodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n".utf8).write(to: legacyDsrDir.appendingPathComponent("system40.ini"))
        try Data().write(to: legacyDsrDir.appendingPathComponent("DaiSengoku.ain"))
        check(SaveManager.resolveSaveFolder(in: legacyDsrDir, bootEntry: "", isDaiSengokuSave: false) == "SaveDataDSR")

        // Loose save filename check: reject arbitrary game data .dat files like ADISK.DAT, allow known save .dat files
        check(!SaveManager.isLooseSaveFileName("ADISK.DAT"))
        check(!SaveManager.isLooseSaveFileName("ACG.DAT"))
        check(SaveManager.isLooseSaveFileName("ASLEEP.DAT"))
        check(SaveManager.isLooseSaveFileName("PSLEEP.DAT"))
        check(SaveManager.isLooseSaveFileName("psleep.dat"))
        check(SaveManager.isLooseSaveFileName("asleep_a.dat"))
        check(SaveManager.isLooseSaveFileName("ASLEEP_Z.DAT"))
        check(!SaveManager.isLooseSaveFileName("asleep_1.dat"))
        check(SaveManager.isLooseSaveFileName("MSGSKIP.DAT"))
        check(SaveManager.isLooseSaveFileName("keyfile.dat"))
        check(SaveManager.isLooseSaveFileName("key0104.dat"))
        let gameRootImport = root.appendingPathComponent("GameRootImport")
        try text("ADISK.DAT", "not-a-save", under: gameRootImport)
        try text("SaveData/from_subdir.asd", "from-subdir", under: gameRootImport)
        try manager.importURLs([gameRootImport], folder: true)
        check(try read("from_subdir.asd") == "from-subdir")
        check(!files.fileExists(atPath: manager.directory.appendingPathComponent("ADISK.DAT").path))
        try manager.clear()

        let global = GlobalSaveEditor(directory: manager.directory)
        let template = URL(fileURLWithPath: CommandLine.arguments[2])
        check(try global.paths() == nil)
        try global.unlock(using: template)
        check(try global.paths()?.global == manager.directory.appendingPathComponent("GlobalSave.asd").path)
        check(try global.hasBackup(.unlock))
        try text("SaveData/Collection.asd", "later nested collection")
        try global.unlock(using: template)
        let unlocked = try SaveZip.read(template)
        for entry in unlocked {
            check(try Data(contentsOf: manager.directory.appendingPathComponent("SaveData/" + entry.name)) == entry.data)
        }
        try global.restore(.unlock)
        check(try read("SaveData/Collection.asd") == "later nested collection" && !global.hasBackup(.unlock))
        check(!files.fileExists(atPath: manager.directory.appendingPathComponent("SaveData/GlobalSave.asd").path))
        try files.removeItem(at: manager.directory.appendingPathComponent("SaveData/Collection.asd"))
        check(try global.paths() == nil)

        try text("GlobalSave.asd", "root global")
        try text("SaveData/Collection.asd", "nested collection")
        try text("SaveData/LocalSave01.asd", "progress")
        let paths = try global.paths()!
        check(paths.global == manager.directory.appendingPathComponent("GlobalSave.asd").path)
        check(paths.collection == manager.directory.appendingPathComponent("SaveData/Collection.asd").path)
        try global.unlock(using: template)
        for entry in unlocked {
            check(try Data(contentsOf: manager.directory.appendingPathComponent(entry.name)) == entry.data)
            check(try Data(contentsOf: manager.directory.appendingPathComponent("SaveData/" + entry.name)) == entry.data)
        }
        try global.unlock(using: template)
        try global.restore(.unlock)
        check(try read("GlobalSave.asd") == "root global" && read("SaveData/Collection.asd") == "nested collection")
        check(!files.fileExists(atPath: manager.directory.appendingPathComponent("SaveData/AFBGMMode.asd").path))
        check(try read("SaveData/LocalSave01.asd") == "progress")

        try global.edit(["totalClearPoint": 999]) { staged, json in
            check(staged.global != paths.global && staged.collection != paths.collection)
            check(json == #"{"totalClearPoint":999}"#)
            do {
                let parent = URL(fileURLWithPath: staged.global).deletingLastPathComponent()
                try Data("created".utf8).write(to: parent.appendingPathComponent("CommonSystemData.sav"))
                try Data("changed".utf8).write(to: URL(fileURLWithPath: staged.global))
                return true
            } catch { return false }
        }
        rejects {
            try global.edit(["totalClearPoint": 999]) { staged, _ in
                try? Data("partial".utf8).write(to: URL(fileURLWithPath: staged.global))
                return false
            }
        }
        check(try read("GlobalSave.asd") == "changed" && read("CommonSystemData.sav") == "created")
        try text("SaveData/Collection.asd", "later progress")
        try text("Collection.asd", "new independent collection")
        try global.restore(.edit)
        check(try read("GlobalSave.asd") == "root global" && read("SaveData/Collection.asd") == "later progress")
        check(try read("Collection.asd") == "new independent collection")
        check(!files.fileExists(atPath: manager.directory.appendingPathComponent("CommonSystemData.sav").path))
        try files.removeItem(at: manager.directory.appendingPathComponent("Collection.asd"))

        try global.unlock(using: template)
        try global.edit(["totalClearPoint": 999]) { staged, _ in
            let parent = URL(fileURLWithPath: staged.global).deletingLastPathComponent()
            return (try? Data("edited".utf8).write(to: parent.appendingPathComponent("CommonSystemData.sav"))) != nil
        }
        let replaced = root.appendingPathComponent("replace-global.zip")
        try SaveZip.write([.init(name: "SaveData/GlobalSave.asd", data: Data("ZIP global".utf8))], to: replaced)
        failedSwap = false
        rejects { try rollback.restore(replaced) }
        check(try global.hasBackup(.unlock) && global.hasBackup(.edit))
        try manager.restore(replaced)
        check(try !global.hasBackup(.unlock) && !global.hasBackup(.edit) && read(".secret") == "secret")
        try global.unlock(using: template)
        try global.restore(.unlock)
        check(try read("GlobalSave.asd") == "ZIP global")

        try global.edit(["totalClearPoint": 777]) { staged, _ in
            (try? Data("pending-edit".utf8).write(to: URL(fileURLWithPath: staged.global))) != nil
        }
        let committedEditBackup = manager.directory.appendingPathComponent(GlobalSaveEditor.Backup.edit.filename)
        let pendingEditBackup = manager.directory.appendingPathComponent(GlobalSaveEditor.Backup.edit.pendingFilename)
        try files.moveItem(at: committedEditBackup, to: pendingEditBackup)
        check(try global.hasBackup(.edit))
        try global.restore(.edit)
        check(try read("GlobalSave.asd") == "ZIP global" && !global.hasBackup(.edit))
        check(!files.fileExists(atPath: pendingEditBackup.path))

        try files.removeItem(atPath: paths.global)
        try text("SaveData/CommonSystemData.sav", "only common")
        check(try global.paths()?.global == manager.directory.appendingPathComponent("SaveData/GlobalSave.asd").path)
        let unsafe = manager.directory.appendingPathComponent("GlobalSave.asd")
        try files.createSymbolicLink(at: unsafe, withDestinationURL: outside)
        rejects { _ = try global.paths() }
        rejects { try global.unlock(using: template) }
        check(try Data(contentsOf: outside) == Data("outside".utf8))

        // Standard ZIPs containing "./" path segments are accepted cleanly while traversal/drive paths remain rejected.
        let dotManager = SaveManager(game: "dot-segments", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        let dotRestoreZip = root.appendingPathComponent("dot-restore.zip")
        try SaveZip.write([
            .init(name: "./", data: Data()),
            .init(name: "./SaveData/dot_root.asd", data: Data("dot-root".utf8)),
            .init(name: "SaveData/./sub/dot_sub.asd", data: Data("dot-sub".utf8)),
            .init(name: "./.DS_Store", data: Data("ignored".utf8)),
        ], to: dotRestoreZip)
        try dotManager.restore(dotRestoreZip)
        check(try String(decoding: Data(contentsOf: dotManager.directory.appendingPathComponent("dot_root.asd")), as: UTF8.self) == "dot-root")
        check(try String(decoding: Data(contentsOf: dotManager.directory.appendingPathComponent("sub/dot_sub.asd")), as: UTF8.self) == "dot-sub")
        check(!files.fileExists(atPath: dotManager.directory.appendingPathComponent(".DS_Store").path))

        let dotImportZip = root.appendingPathComponent("dot-import.zip")
        try SaveZip.write([
            .init(name: "./direct_dot.asd", data: Data("direct-dot".utf8)),
            .init(name: "./nested/./inner.sav", data: Data("inner".utf8)),
        ], to: dotImportZip)
        try dotManager.importURLs([dotImportZip])
        check(try String(decoding: Data(contentsOf: dotManager.directory.appendingPathComponent("direct_dot.asd")), as: UTF8.self) == "direct-dot")
        check(try String(decoding: Data(contentsOf: dotManager.directory.appendingPathComponent("nested/inner.sav")), as: UTF8.self) == "inner")

        let dotEscapeZip = root.appendingPathComponent("dot-escape.zip")
        try SaveZip.write([.init(name: "./../escape.asd", data: Data("bad".utf8))], to: dotEscapeZip)
        rejects { try dotManager.restore(dotEscapeZip) }
        rejects { try dotManager.importURLs([dotEscapeZip]) }

        let dotDriveZip = root.appendingPathComponent("dot-drive.zip")
        try SaveZip.write([.init(name: "./C:/evil.asd", data: Data("bad".utf8))], to: dotDriveZip)
        rejects { try dotManager.restore(dotDriveZip) }
        rejects { try dotManager.importURLs([dotDriveZip]) }

        // SaveZip.read(data:) supports direct Data buffers and non-zero-startIndex slices.
        let zipRaw = try Data(contentsOf: zip)
        let prefixedZip = Data([0xAA, 0xBB]) + zipRaw
        let slicedEntries = try SaveZip.read(data: prefixedZip.dropFirst(2))
        check(slicedEntries.map(\.name) == original.map(\.name))
        check(slicedEntries.map(\.data) == original.map(\.data))

        // AllCgSaveCatalog: game ID normalization and payload URL safety.
        check(AllCgSaveCatalog.normalizeGameID("escalayer_reboot") == "escalayerreboot")
        check(AllCgSaveCatalog.normalizeGameID("  ESCALAYER_REBOOT ") == "escalayerreboot")
        check(AllCgSaveCatalog.normalizeGameID("dohnadohna") == "dohnadohna")
        check(AllCgSaveCatalog.normalizeGameID("   ") == nil)
        check(AllCgSaveCatalog.normalizeGameID(nil) == nil)
        check(AllCgSaveCatalog.payloadURL(for: "dohnadohna.zip")?.absoluteString == "https://alicehub.000.moe/allcgsaves/files/dohnadohna.zip")
        check(AllCgSaveCatalog.payloadURL(for: "../evil.zip") == nil)
        check(AllCgSaveCatalog.payloadURL(for: "sub/evil.zip") == nil)
        check(AllCgSaveCatalog.payloadURL(for: "sub\\evil.zip") == nil)
        check(AllCgSaveCatalog.payloadURL(for: "foo..bar.zip") == nil)
        check(AllCgSaveCatalog.payloadURL(for: ".hidden.zip") == nil)
        check(AllCgSaveCatalog.payloadURL(for: "") == nil)

        // AllCgSaveCatalog: manifest parsing and rejection of invalid keys / SHA-256 / sizes / duplicates.
        let sampleSha = String(repeating: "a", count: 64)
        let sampleSha2 = String(repeating: "b", count: 64)
        func makeManifestJSON(_ packs: [[String: Any]]) throws -> Data {
            let obj: [String: Any] = [
                "version": 1,
                "updatedAt": "2026-12-16T09:19:33Z",
                "count": packs.count,
                "totalBytes": 30000,
                "packs": packs,
            ]
            return try JSONSerialization.data(withJSONObject: obj)
        }
        let validManifestData = try makeManifestJSON([
            [
                "gameId": "dohnadohna",
                "engine": "system4",
                "key": "dohnadohna.zip",
                "size": 27864,
                "sha256": sampleSha.uppercased(),
                "fileCount": 3,
                "files": ["AFBGMMode.asd", "AFCGMode.asd", "Collection.asd"],
                "source": "2DFan",
            ],
            [
                "gameId": "escalayer_reboot",
                "engine": "system4",
                "key": "escalayerreboot.zip",
                "size": 2136,
                "sha256": sampleSha2,
                "fileCount": 1,
                "files": ["AFCGMode.asd"],
                "source": "2DFan",
            ],
        ])
        let parsedManifest = try AllCgSaveCatalog.parseManifest(validManifestData)
        check(parsedManifest.version == 1)
        check(parsedManifest.count == 2)
        check(parsedManifest.packs.count == 2)
        let dohnaPack = parsedManifest.pack(for: "dohnadohna")
        check(dohnaPack?.sha256 == sampleSha)
        check(dohnaPack?.source == "2DFan")
        let escaPack = parsedManifest.pack(for: "escalayer_reboot")
        check(escaPack?.gameId == "escalayerreboot")
        check(parsedManifest.pack(for: "escalayerreboot")?.key == "escalayerreboot.zip")

        for badKey in ["../evil.zip", "sub/evil.zip", "sub\\evil.zip", ".hidden.zip", ""] {
            let badData = try makeManifestJSON([[
                "gameId": "g", "engine": "system4", "key": badKey, "size": 10,
                "sha256": sampleSha, "fileCount": 1, "files": ["a.asd"], "source": "2DFan",
            ]])
            rejects { _ = try AllCgSaveCatalog.parseManifest(badData) }
        }
        for badSha in ["deadbeef", String(repeating: "z", count: 64), ""] {
            let badData = try makeManifestJSON([[
                "gameId": "g", "engine": "system4", "key": "g.zip", "size": 10,
                "sha256": badSha, "fileCount": 1, "files": ["a.asd"], "source": "2DFan",
            ]])
            rejects { _ = try AllCgSaveCatalog.parseManifest(badData) }
        }
        for badSize in [Int64(0), Int64(-5), AllCgSaveCatalog.maxPackBytes + 1] {
            let badData = try makeManifestJSON([[
                "gameId": "g", "engine": "system4", "key": "g.zip", "size": badSize,
                "sha256": sampleSha, "fileCount": 1, "files": ["a.asd"], "source": "2DFan",
            ]])
            rejects { _ = try AllCgSaveCatalog.parseManifest(badData) }
        }
        let dupManifestData = try makeManifestJSON([
            ["gameId": "dup", "engine": "system4", "key": "a.zip", "size": 10, "sha256": sampleSha, "fileCount": 1, "files": ["a.asd"], "source": "2DFan"],
            ["gameId": "dup", "engine": "system4", "key": "b.zip", "size": 10, "sha256": sampleSha2, "fileCount": 1, "files": ["b.asd"], "source": "2DFan"],
        ])
        rejects { _ = try AllCgSaveCatalog.parseManifest(dupManifestData) }
        rejects { _ = try AllCgSaveCatalog.parseManifest(Data("not json".utf8)) }

        // AllCgSaveCatalog: SHA-256 / size verification, caching, traversal rejection, backup and merge install.
        let cgManager = SaveManager(game: "allcg-test", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        try text("01.asd", "user-story-slot", under: cgManager.directory)
        try text("AFCGMode.asd", "old-cg-state", under: cgManager.directory)

        let cgZipURL = root.appendingPathComponent("allcg-valid.zip")
        try SaveZip.write([
            .init(name: "AFCGMode.asd", data: Data("all-cg-unlocked".utf8)),
            .init(name: "AFBGMMode.asd", data: Data("all-bgm-unlocked".utf8)),
        ], to: cgZipURL)
        let cgZipData = try Data(contentsOf: cgZipURL)
        let cgZipSha = AllCgSaveCatalog.sha256Hex(cgZipData)
        let cgPack = AllCgSavePack(
            gameId: "dohnadohna",
            engine: "system4",
            key: "dohnadohna.zip",
            size: Int64(cgZipData.count),
            sha256: cgZipSha,
            fileCount: 2,
            files: ["AFCGMode.asd", "AFBGMMode.asd"],
            source: "2DFan"
        )

        try AllCgSaveCatalog.verifyDownloadedData(cgZipData, for: cgPack)
        var tamperedMutable = cgZipData
        tamperedMutable[0] ^= 0xFF
        let tamperedData = tamperedMutable
        do {
            try AllCgSaveCatalog.verifyDownloadedData(tamperedData, for: cgPack)
            preconditionFailure("Expected checksumMismatch")
        } catch let error as AllCgSaveCatalog.Failure {
            check(error == .checksumMismatch)
        }
        let truncatedData = Data(cgZipData.dropLast())
        do {
            try AllCgSaveCatalog.verifyDownloadedData(truncatedData, for: cgPack)
            preconditionFailure("Expected sizeMismatch")
        } catch let error as AllCgSaveCatalog.Failure {
            check(error == .sizeMismatch(expected: Int64(cgZipData.count), actual: Int64(truncatedData.count)))
        }

        let verifiedDownloaded = try await AllCgSaveCatalog.downloadAndVerify(pack: cgPack) { url, _, _, _ in
            (cgZipData, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
        }
        check(verifiedDownloaded == cgZipData)
        await rejectsAsync {
            _ = try await AllCgSaveCatalog.downloadAndVerify(pack: cgPack) { url, _, _, _ in
                (tamperedData, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
            }
        }
        await rejectsAsync {
            _ = try await AllCgSaveCatalog.downloadAndVerify(pack: cgPack) { url, _, _, _ in
                (truncatedData, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
            }
        }
        await rejectsAsync {
            _ = try await AllCgSaveCatalog.downloadAndVerify(pack: cgPack) { url, _, _, _ in
                (cgZipData, HTTPURLResponse(url: url, statusCode: 404, httpVersion: nil, headerFields: nil)!)
            }
        }

        AllCgSaveCatalog.clearMemoryCache()
        let manifestCacheURL = root.appendingPathComponent("allcg_manifest_cache.json")
        let fetchCounter = FetchCounter()
        let fetched1 = try await AllCgSaveCatalog.fetchManifest(forceRefresh: false, cacheURL: manifestCacheURL) { url, _, _, _ in
            _ = fetchCounter.increment()
            return (validManifestData, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
        }
        check(fetched1.packs.count == 2)
        check(fetchCounter.count == 1)
        let fetched2 = try await AllCgSaveCatalog.fetchManifest(forceRefresh: false, cacheURL: manifestCacheURL) { url, _, _, _ in
            _ = fetchCounter.increment()
            return (validManifestData, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
        }
        check(fetched2 == fetched1)
        check(fetchCounter.count == 1)
        AllCgSaveCatalog.clearMemoryCache()
        let fallbackManifest = try await AllCgSaveCatalog.fetchManifest(forceRefresh: true, cacheURL: manifestCacheURL) { _, _, _, _ in
            throw URLError(.notConnectedToInternet)
        }
        check(fallbackManifest == fetched1)
        AllCgSaveCatalog.clearMemoryCache()

        let emptyCgZipURL = root.appendingPathComponent("allcg-empty.zip")
        try SaveZip.write([], to: emptyCgZipURL)
        let emptyCgData = try Data(contentsOf: emptyCgZipURL)
        rejects { _ = try AllCgSaveCatalog.installVerifiedPack(emptyCgData, into: cgManager) }

        for badName in ["../evil.asd", "/abs.asd", "sub\\evil.asd", "dir/", ".hidden.asd", "sub/../escape.asd", "C:/evil.asd"] {
            let badEntryZipURL = root.appendingPathComponent("allcg-bad-\(UUID().uuidString).zip")
            try SaveZip.write([.init(name: badName, data: Data("bad".utf8))], to: badEntryZipURL)
            let badEntryData = try Data(contentsOf: badEntryZipURL)
            rejects { _ = try AllCgSaveCatalog.installVerifiedPack(badEntryData, into: cgManager) }
        }
        let backupsBeforeInstall = try cgManager.backups()
        check(backupsBeforeInstall.isEmpty)

        let installedCount = try AllCgSaveCatalog.installVerifiedPack(cgZipData, into: cgManager)
        check(installedCount == 2)
        let slot01After = String(decoding: try Data(contentsOf: cgManager.directory.appendingPathComponent("01.asd")), as: UTF8.self)
        let cgModeAfter = String(decoding: try Data(contentsOf: cgManager.directory.appendingPathComponent("AFCGMode.asd")), as: UTF8.self)
        let bgmModeAfter = String(decoding: try Data(contentsOf: cgManager.directory.appendingPathComponent("AFBGMMode.asd")), as: UTF8.self)
        check(slot01After == "user-story-slot")
        check(cgModeAfter == "all-cg-unlocked")
        check(bgmModeAfter == "all-bgm-unlocked")
        let cgBackups = try cgManager.backups()
        check(cgBackups.count == 1)
        let backupEntries = try SaveZip.read(cgBackups[0])
        let backupMap = Dictionary(uniqueKeysWithValues: backupEntries.map { ($0.name, String(decoding: $0.data, as: UTF8.self)) })
        check(backupMap["SaveData/01.asd"] == "user-story-slot")
        check(backupMap["SaveData/AFCGMode.asd"] == "old-cg-state")

        // AllCgSaveCatalog: Rance 10 mirrorExistingSaveData updates existing real SaveData/ without touching symlinks or unrelated slots.
        let r10ZipURL = root.appendingPathComponent("allcg-rance10.zip")
        try SaveZip.write([
            .init(name: "GlobalSave.asd", data: Data("r10-new-global".utf8)),
            .init(name: "Collection.asd", data: Data("r10-new-collection".utf8)),
            .init(name: "AFCGMode.asd", data: Data("r10-new-cg".utf8)),
        ], to: r10ZipURL)
        let r10ZipData = try Data(contentsOf: r10ZipURL)

        let r10NestedMgr = SaveManager(game: "allcg-r10-nested", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        try text("LocalSave01.asd", "root-slot", under: r10NestedMgr.directory)
        try text("SaveData/GlobalSave.asd", "stale-nested-global", under: r10NestedMgr.directory)
        try text("SaveData/Collection.asd", "stale-nested-collection", under: r10NestedMgr.directory)
        try text("SaveData/LocalSave02.asd", "nested-slot", under: r10NestedMgr.directory)
        let r10Count = try AllCgSaveCatalog.installVerifiedPack(r10ZipData, into: r10NestedMgr, mirrorExistingSaveData: true)
        check(r10Count == 3)
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("GlobalSave.asd")), as: UTF8.self) == "r10-new-global")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("Collection.asd")), as: UTF8.self) == "r10-new-collection")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("AFCGMode.asd")), as: UTF8.self) == "r10-new-cg")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("SaveData/GlobalSave.asd")), as: UTF8.self) == "r10-new-global")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("SaveData/Collection.asd")), as: UTF8.self) == "r10-new-collection")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("SaveData/AFCGMode.asd")), as: UTF8.self) == "r10-new-cg")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("LocalSave01.asd")), as: UTF8.self) == "root-slot")
        check(String(decoding: try Data(contentsOf: r10NestedMgr.directory.appendingPathComponent("SaveData/LocalSave02.asd")), as: UTF8.self) == "nested-slot")

        let r10FlatMgr = SaveManager(game: "allcg-r10-flat", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        let r10FlatCount = try AllCgSaveCatalog.installVerifiedPack(r10ZipData, into: r10FlatMgr, mirrorExistingSaveData: true)
        check(r10FlatCount == 3)
        check(String(decoding: try Data(contentsOf: r10FlatMgr.directory.appendingPathComponent("GlobalSave.asd")), as: UTF8.self) == "r10-new-global")
        check(!files.fileExists(atPath: r10FlatMgr.directory.appendingPathComponent("SaveData").path))

        let r10SymlinkMgr = SaveManager(game: "allcg-r10-symlink", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        try files.createDirectory(at: r10SymlinkMgr.directory, withIntermediateDirectories: true)
        let outsideSaveData = root.appendingPathComponent("outside-r10-savedata")
        try files.createDirectory(at: outsideSaveData, withIntermediateDirectories: true)
        try text("GlobalSave.asd", "outside-intact", under: outsideSaveData)
        try files.createSymbolicLink(at: r10SymlinkMgr.directory.appendingPathComponent("SaveData"), withDestinationURL: outsideSaveData)
        let r10SymCount = try AllCgSaveCatalog.installVerifiedPack(r10ZipData, into: r10SymlinkMgr, mirrorExistingSaveData: true)
        check(r10SymCount == 3)
        check(String(decoding: try Data(contentsOf: r10SymlinkMgr.directory.appendingPathComponent("GlobalSave.asd")), as: UTF8.self) == "r10-new-global")
        check(String(decoding: try Data(contentsOf: outsideSaveData.appendingPathComponent("GlobalSave.asd")), as: UTF8.self) == "outside-intact")
        check(!files.fileExists(atPath: outsideSaveData.appendingPathComponent("AFCGMode.asd").path))

        let nonR10NestedMgr = SaveManager(game: "allcg-nonr10-nested", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        try text("SaveData/GlobalSave.asd", "keep-nested", under: nonR10NestedMgr.directory)
        _ = try AllCgSaveCatalog.installVerifiedPack(r10ZipData, into: nonR10NestedMgr, mirrorExistingSaveData: false)
        check(String(decoding: try Data(contentsOf: nonR10NestedMgr.directory.appendingPathComponent("GlobalSave.asd")), as: UTF8.self) == "r10-new-global")
        check(String(decoding: try Data(contentsOf: nonR10NestedMgr.directory.appendingPathComponent("SaveData/GlobalSave.asd")), as: UTF8.self) == "keep-nested")

        // Streaming SaveZip.extractEntries & file-backed AllCgSaveCatalog download/verify/install (> 64 KB multi-chunk entry)
        let largePayload = Data((0..<(192 * 1024)).map { UInt8(($0 * 131 + 17) & 0xFF) })
        let streamZipURL = root.appendingPathComponent("allcg-stream-large.zip")
        try SaveZip.write([
            .init(name: "GlobalSave.asd", data: largePayload),
            .init(name: "Collection.asd", data: Data("stream-collection".utf8)),
        ], to: streamZipURL)
        let streamZipBytes = try Data(contentsOf: streamZipURL)
        let streamPack = AllCgSavePack(
            gameId: "rance10",
            engine: "system4",
            key: "rance10.zip",
            size: Int64(streamZipBytes.count),
            sha256: AllCgSaveCatalog.sha256Hex(streamZipBytes),
            fileCount: 2,
            files: ["GlobalSave.asd", "Collection.asd"],
            source: "2DFan"
        )
        try AllCgSaveCatalog.verifyDownloadedFile(at: streamZipURL, for: streamPack)
        var streamedNames: [String] = []
        var streamedTotalBytes = 0
        try SaveZip.extractEntries(from: streamZipURL) { header, readChunks in
            streamedNames.append(header.name)
            try readChunks { chunk in
                streamedTotalBytes += chunk.count
            }
        }
        check(streamedNames == ["GlobalSave.asd", "Collection.asd"])
        check(streamedTotalBytes == largePayload.count + "stream-collection".utf8.count)

        let downloadedFileURL = try await AllCgSaveCatalog.downloadAndVerifyToFile(pack: streamPack) { url, _, _ in
            let copyURL = root.appendingPathComponent("dl-good-\(UUID().uuidString).zip")
            try FileManager.default.copyItem(at: streamZipURL, to: copyURL)
            return (copyURL, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
        }
        defer { try? files.removeItem(at: downloadedFileURL) }
        let streamMgr = SaveManager(game: "allcg-stream-r10", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        try text("SaveData/GlobalSave.asd", "old-r10-nested", under: streamMgr.directory)
        let streamInstalled = try AllCgSaveCatalog.installVerifiedPack(from: downloadedFileURL, into: streamMgr, mirrorExistingSaveData: true)
        check(streamInstalled == 2)
        check(try Data(contentsOf: streamMgr.directory.appendingPathComponent("GlobalSave.asd")) == largePayload)
        check(try Data(contentsOf: streamMgr.directory.appendingPathComponent("SaveData/GlobalSave.asd")) == largePayload)
        check(String(decoding: try Data(contentsOf: streamMgr.directory.appendingPathComponent("Collection.asd")), as: UTF8.self) == "stream-collection")
        check(String(decoding: try Data(contentsOf: streamMgr.directory.appendingPathComponent("SaveData/Collection.asd")), as: UTF8.self) == "stream-collection")

        // Corrupt downloaded file must fail verification and clean up temp file
        let badTempURL = root.appendingPathComponent("dl-corrupt-\(UUID().uuidString).zip")
        var tamperedStreamBytes = streamZipBytes
        tamperedStreamBytes[0] ^= 0xFF
        try tamperedStreamBytes.write(to: badTempURL)
        await rejectsAsync {
            _ = try await AllCgSaveCatalog.downloadAndVerifyToFile(pack: streamPack) { url, _, _ in
                (badTempURL, HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: nil)!)
            }
        }
        check(!files.fileExists(atPath: badTempURL.path))

        // Corrupt CRC on second entry in a streaming archive must fail BEFORE backup or modifying save dir
        let corruptSecondMgr = SaveManager(game: "allcg-corrupt-second", documents: documents, support: support) { try files.copyItem(at: $0, to: $1) }
        try text("GlobalSave.asd", "keep-original", under: corruptSecondMgr.directory)
        var corruptSecondBytes = streamZipBytes
        let firstCD = corruptSecondBytes.range(of: Data([0x50, 0x4b, 0x01, 0x02]))!.lowerBound
        let secondCD = corruptSecondBytes.range(of: Data([0x50, 0x4b, 0x01, 0x02]), in: (firstCD + 4)..<corruptSecondBytes.count)!.lowerBound
        corruptSecondBytes[secondCD + 16] ^= 0x01
        let corruptSecondURL = root.appendingPathComponent("allcg-corrupt-second.zip")
        try corruptSecondBytes.write(to: corruptSecondURL)
        rejects { _ = try AllCgSaveCatalog.installVerifiedPack(from: corruptSecondURL, into: corruptSecondMgr) }
        check(String(decoding: try Data(contentsOf: corruptSecondMgr.directory.appendingPathComponent("GlobalSave.asd")), as: UTF8.self) == "keep-original")
        check(try corruptSecondMgr.backups().isEmpty)

        print("PASS: AllCgSaveCatalog manifest validation, normalization, SHA-256/size verification, streaming extraction, traversal rejection, backup, merge install, and Rance 10 SaveData mirroring")
        print("PASS: global unlock and restore with Android bundle, root/nested paths, CSD-only, staged edits and rollback, symlink rejection")
        print("PASS: scoped edit undo; unlock undo across a new nested directory; ZIP restore invalidation and rollback")
        print("PASS: ZIP round-trip/CRC/stored, empty backup, retention, restore replacement/hidden/traversal/corruption/rollback, import merge/discovery, PC conversion/filtering, raw export, duplicate/delete/clear")
    }
}
