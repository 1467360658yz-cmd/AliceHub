import Foundation
import CryptoKit

@main
struct ModChecks {
    static func main() throws {
        setbuf(stdout, nil)
        let root = URL(fileURLWithPath: CommandLine.arguments[1])
        let fm = FileManager.default
        func directory(_ name: String) throws -> URL {
            let url = root.appendingPathComponent(name)
            try fm.createDirectory(at: url, withIntermediateDirectories: true); return url
        }
        func write(_ root: URL, _ name: String, _ contents: String) throws {
            let file = root.appendingPathComponent(name)
            try fm.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
            try Data(contents.utf8).write(to: file)
        }
        func read(_ root: URL, _ name: String) throws -> String { try String(contentsOf: root.appendingPathComponent(name), encoding: .utf8) }
        func snapshot(_ root: URL) throws -> [String: Data] {
            var result: [String: Data] = [:]
            for file in try ModFiles.walk(root).filter(ModFiles.isFile) { result[try ModFiles.relative(file, to: root)] = try Data(contentsOf: file) }
            return result
        }
        let json = #"{"releases":[{"fileId":5,"version":"v2.0 修复补丁2","fileName":"p2.zip","key":"mods/中文 #2.zip","isPatch":true},{"fileId":4,"version":"v2.0 修复补丁1","fileName":"p1.zip","key":"mods/p1.zip","isPatch":true},{"fileId":3,"version":"v2.0正式版","fileName":"full.zip","key":"mods/full.zip","isPatch":false},{"fileId":1,"version":"v1.0正式版","fileName":"old.zip","key":"mods/old.zip","isPatch":false}]}"#
        let releases = try ModCatalog.parseModCatalog(Data(json.utf8), cdnBaseURL: "https://example.test/rance10")
        precondition(releases[0].baseFileId == 3 && releases[1].baseVersion == "v2.0正式版")
        precondition(releases[0].downloadUrl == "https://example.test/rance10/files/mods/%E4%B8%AD%E6%96%87%20%232.zip")
        func installed(_ index: Int) -> InstalledModInfo {
            InstalledModInfo(version: releases[index].version, baseVersion: releases[index].baseVersion ?? releases[index].version,
                fileId: releases[index].fileId, baseFileId: releases[index].baseFileId ?? releases[index].fileId, fileName: releases[index].fileName)
        }
        func ids(_ plan: ModUpdatePlan?) -> [Int] { plan?.steps.map(\.fileId) ?? [] }
        precondition(ids(ModCatalog.computeUpdatePlan(releases, hasMod: false, installed: nil)) == [3, 4, 5])
        precondition(ModCatalog.computeUpdatePlan(releases, hasMod: true, installed: installed(0)) == nil)
        let basePlan = ModCatalog.computeUpdatePlan(releases, hasMod: true, installed: installed(2))
        precondition(ids(basePlan) == [4, 5] && basePlan!.isIncrementalOnly)
        precondition(ids(ModCatalog.computeUpdatePlan(releases, hasMod: true, installed: installed(3))) == [3, 4, 5])
        precondition(ids(ModCatalog.computeUpdatePlan(releases, hasMod: true, installed: installed(1))) == [5])
        let patches = Array(releases.prefix(2))
        precondition(ModCatalog.computeUpdatePlan(patches, hasMod: false, installed: nil) == nil)
        precondition(ids(ModCatalog.computeUpdatePlan(patches, hasMod: true, installed: installed(2))) == [5])
        precondition(ModCatalog.computeUpdatePlan([], hasMod: false, installed: nil) == nil)
        precondition(ModCatalog.computeStepsForSelectedRelease(releases, targetIdx: 0, hasMod: false, installed: nil, includeBaseForPatch: true).map(\.fileId) == [3, 4, 5])
        precondition(ModCatalog.computeStepsForSelectedRelease(releases, targetIdx: 0, hasMod: true, installed: installed(2), includeBaseForPatch: false).map(\.fileId) == [4, 5])
        precondition(ModCatalog.computeStepsForSelectedRelease(releases, targetIdx: 99, hasMod: false, installed: nil, includeBaseForPatch: true).isEmpty)
        precondition(ModCatalog.matchInstalledIndex(releases, installed(0)) == 0)
        precondition(ModCatalog.matchInstalledIndex(releases, InstalledModInfo(version: "unknown", fileName: "FULL.ZIP")) == 2)
        precondition(ModCatalog.matchInstalledIndex(releases, InstalledModInfo(version: "兰斯10日不落MOD v2.0完整版.zip")) == 2)
        let cnRelease = ModReleaseEntry(fileId: 1, version: "V1.02", fileName: "夏娃年代记2汉化补丁_V1.02.zip")
        let cnLocal = InstalledModInfo(version: "V1.02", baseVersion: "V1.02", fileName: "【天之圣杯汉化组】夏娃年代记2V1.02.zip", source: "local", kind: "cn_patch")
        precondition(ModCatalog.matchInstalledIndex([cnRelease], cnLocal) == 0)
        precondition(ModCatalog.computeUpdatePlan([cnRelease], hasMod: true, installed: cnLocal) == nil)
        precondition(ids(ModCatalog.computeUpdatePlan([cnRelease], hasMod: true, installed: InstalledModInfo(version: "V1.0", source: "local", kind: "cn_patch"))) == [1])
        precondition(ModCatalog.hasMatchingBaseForPatch(releases, patchIdx: 0, hasMod: true, installed: installed(2)))
        precondition(!ModCatalog.hasMatchingBaseForPatch(releases, patchIdx: 0, hasMod: false, installed: nil))
        precondition(ModCatalog.extractCanonicalModVersion("兰斯10日不落MOD v3.1增量补丁2.zip") == "v3.1增量补丁2")
        precondition(ModCatalog.extractCanonicalModVersion("日不落MOD0.491.A更新.rar", isPatchHint: false) == "v0.491.A正式版")
        precondition(ModCatalog.normalizeModVersionKey("日不落MOD0.491.A更新.rar") == ModCatalog.normalizeModVersionKey("v0.491.A正式版"))
        precondition(ModCatalog.inferLocalOverlayVersion("Evenicle2_v1.02.zip", isPatchHint: false, fallbackIniDir: nil, isCnPatch: true) == "V1.02")
        precondition(ModCatalog.extractCanonicalModVersion("兰斯10日不落MOD v3.1beta.zip", isPatchHint: false) == "v3.1测试版")
        let amsOnlyDir = try directory("ams-only")
        try write(amsOnlyDir.appendingPathComponent("Rance10.ain"), "ain")
        try write(amsOnlyDir.appendingPathComponent("Rance10AmsIcons.afa"), "afa")
        precondition(ModOverlay.detectInstalledMod(amsOnlyDir))
        precondition(ModCatalog.inferModGroup(directory: amsOnlyDir) == ModCatalog.modGroupRibuluo)
        precondition(ModCatalog.sanitizeParenFree("a（b）\n c", multiline: true) == "a b\nc")
        precondition(ModCatalog.formatSize(1048576) == "1.0 MB")
        precondition(AliceHubCDN.gameBaseURLString(for: "rance10") == "https://alicehub.000.moe/rance10")
        precondition(AliceHubCDN.canonicalURL("https://alicehub.000.moe/rance10/files/a.bin") == "https://alicehub.000.moe/rance10/files/a.bin")
        precondition(AliceHubCDN.canonicalURL("https://alicehub.000.moe/cn/rance10/files/a.bin") == "https://alicehub.000.moe/rance10/files/a.bin")
        precondition(AliceHubCDN.canonicalURL("http://127.0.0.1:8080/rance10") == "http://127.0.0.1:8080/rance10")
        let legacySuite = "AliceHub.LegacyRouteCheck.\(UUID().uuidString)"
        let legacyDefaults = UserDefaults(suiteName: legacySuite)!
        legacyDefaults.set("cn", forKey: AliceHubCDN.legacyDownloadRouteKey)
        legacyDefaults.set(true, forKey: OnlineInstall.storageKey)
        AliceHubCDN.clearLegacyPreferences(defaults: legacyDefaults)
        precondition(legacyDefaults.object(forKey: AliceHubCDN.legacyDownloadRouteKey) == nil)
        precondition(legacyDefaults.bool(forKey: OnlineInstall.storageKey))
        legacyDefaults.removePersistentDomain(forName: legacySuite)
        let cnBaseReleases = try ModCatalog.parseModCatalog(Data(json.utf8), cdnBaseURL: "https://alicehub.000.moe/cn/rance10")
        precondition(cnBaseReleases[0].downloadUrl == "https://alicehub.000.moe/rance10/files/mods/%E4%B8%AD%E6%96%87%20%232.zip")
        precondition(ModGameDescriptor.supported[0].overlayURL == "https://alicehub.000.moe/rance10")
        for invalid in [#"{}"#, #"{"releases":[]}"#, #"{"releases":[{"key":"a","fileName":"bad.exe","version":"v1"}]}"#] {
            do { _ = try ModCatalog.parseModCatalog(Data(invalid.utf8), cdnBaseURL: "https://example.test"); preconditionFailure("Accepted invalid catalog") } catch {}
        }
        let privateRoot = try directory("private-path-game")
        let viaPrivate = URL(fileURLWithPath: privateRoot.canonicalFileURL.path.hasPrefix("/var/") || privateRoot.canonicalFileURL.path.hasPrefix("/tmp/") ? "/private" + privateRoot.canonicalFileURL.path : privateRoot.path)
        precondition(viaPrivate.appendingPathComponent("mai/sc/new.ain").canonicalFileURL.path == privateRoot.canonicalFileURL.path + "/mai/sc/new.ain")
        let privateDestination = try ModOverlay.resolveCaseInsensitiveDest(privateRoot, "mai/sc/new.ain")
        precondition(privateDestination.lastPathComponent == "new.ain")
        let privateRelative = try ModFiles.relative(viaPrivate.appendingPathComponent("mai/new.ain"), to: privateRoot)
        precondition(privateRelative == "mai/new.ain")
        let sandbox = try directory("sandbox")
        let physicalGame = try directory("sandbox/var/mobile/Containers/Data/Application/UUID/Documents/Games/Evenicle2")
        _ = try directory("sandbox/private")
        try fm.createSymbolicLink(atPath: sandbox.appendingPathComponent("private/var").path, withDestinationPath: "../var")
        let aliasedGame = sandbox.appendingPathComponent("private/var/mobile/Containers/Data/Application/UUID/Documents/Games/Evenicle2/")
        let missing = aliasedGame.appendingPathComponent("mai/deep/new.ain")
        precondition(missing.canonicalFileURL.path == physicalGame.canonicalFileURL.appendingPathComponent("mai/deep/new.ain").path)
        let relativeMissing = try ModFiles.relative(missing, to: aliasedGame)
        precondition(relativeMissing == "mai/deep/new.ain")
        for outside in [aliasedGame, physicalGame.deletingLastPathComponent().appendingPathComponent("Evenicle2-other/mai")] {
            do { _ = try ModFiles.relative(outside, to: aliasedGame); preconditionFailure("Accepted non-descendant") } catch {}
        }
        let iosRoot = URL(fileURLWithPath: "/var/mobile/Containers/Data/Application/UUID/Documents/Games/Evenicle2")
        let privateIosRoot = URL(fileURLWithPath: "/private" + iosRoot.path)
        precondition(iosRoot.canonicalFileURL.path == privateIosRoot.canonicalFileURL.path)
        let iosRelative = try ModFiles.relative(privateIosRoot.appendingPathComponent("mai/word.mai"), to: iosRoot)
        precondition(iosRelative == "mai/word.mai")
        let aliasExtraction = aliasedGame.deletingLastPathComponent().appendingPathComponent("missing-stage/nested")
        try ModArchiveExtractor.extract(file: root.appendingPathComponent("online.zip"), to: aliasExtraction)
        precondition(ModFiles.isFile(aliasExtraction.appendingPathComponent("Rance10.ain")))
        try write(physicalGame, "Evenicle2.ain", "original")
        let aliasBefore = try snapshot(physicalGame)
        let aliasStaging = try directory("alias-stage")
        try write(aliasStaging, "mai/sc/Evenicle2.ain", "translated")
        try write(aliasStaging, "mai/sc/Evenicle2EX.ex", "translated ex")
        try write(aliasStaging, "mai/word.mai", "mapping")
        _ = try ModOverlay.applyModStaging(aliasStaging, to: aliasedGame, isCnPatch: true)
        let aliasJournal = try read(aliasedGame, ModOverlay.journalName)
        precondition(aliasJournal.contains("mai/word.mai") && !aliasJournal.contains("enicle2/"))
        let mapped = try read(physicalGame, "mai/word.mai")
        precondition(mapped == "mapping")
        try ModOverlay.restoreVanilla(aliasedGame)
        let aliasAfter = try snapshot(physicalGame)
        precondition(aliasAfter == aliasBefore && !ModFiles.exists(physicalGame.appendingPathComponent("mai")))
        print("PASS: symlinked sandbox root, missing nested paths, /var vs /private/var, component containment, extraction, Evenicle2 normalization/apply/restore")
        print("PASS: catalog parsing, patch bases, URL encoding, update plans/selected steps, matching and version inference")

        func actions(_ index: Int, _ hasMod: Bool, _ info: InstalledModInfo?) -> [String] {
            ModManagerPolicy.actions(releases, index: index, hasMod: hasMod, installed: info).map(\.title)
        }
        precondition(actions(2, false, nil) == ["安装"])
        precondition(actions(2, true, installed(2)) == ["重新安装"])
        precondition(actions(2, true, installed(3)) == ["切换版本"])
        precondition(actions(0, true, installed(2)) == ["更新补丁", "完整重装"])
        precondition(actions(0, true, installed(0)) == ["重装补丁", "完整重装"])
        precondition(actions(1, true, installed(0)) == ["降级并完整重装"])
        precondition(actions(0, false, nil) == ["组合安装", "仅装补丁"])
        let comboAction = ModManagerPolicy.actions(releases, index: 0, hasMod: false, installed: nil)[0]
        precondition(comboAction.steps.map(\.fileId) == [3, 4, 5])
        precondition(ModManagerPolicy.actions(patches, index: 0, hasMod: false, installed: nil).map(\.title) == ["更新补丁"])
        precondition(ModManagerPolicy.actions([], index: 0, hasMod: false, installed: nil).isEmpty)
        precondition(ModManagerPolicy.actions(releases, index: -1, hasMod: false, installed: nil).isEmpty)
        let stale = try directory("stale")
        let staleInfo = InstalledModInfo(version: "v2.0完整版", fileName: "full.zip", source: "local", installedAtMs: 1234)
        try staleInfo.write(to: stale)
        try ModManagerPolicy.syncInstalledMeta(stale, releases: releases, descriptor: ModGameDescriptor.supported[0])
        let synced = InstalledModInfo.read(stale)
        precondition(synced?.version == releases[2].version && synced?.fileId == 3 && synced?.baseFileId == 3 && synced?.baseVersion == releases[2].version)
        precondition(synced?.source == "local" && synced?.installedAtMs == 1234)
        try ModManagerPolicy.syncInstalledMeta(stale, releases: [], descriptor: ModGameDescriptor.supported[0])
        precondition(InstalledModInfo.read(stale) == synced)
        let noMeta = try directory("noMeta")
        try ModManagerPolicy.syncInstalledMeta(noMeta, releases: releases, descriptor: ModGameDescriptor.supported[0])
        precondition(InstalledModInfo.read(noMeta) == nil)
        let manager = ModManagerModel(directory: noMeta, descriptor: ModGameDescriptor.supported[0])
        precondition(manager.status(in: .chinese) == "未安装 MOD" && manager.updateDisabled && !manager.canRestore)
        print("PASS: manager install/switch/reinstall/patch/combo actions, empty/invalid selection, stale metadata sync and empty status")

        let game = try directory("game")
        try write(game, "Rance10.ain", "vanilla")
        try write(game, "AliceStart.ini", "GameName = \"兰斯10 决战\"\n")
        try write(game, "Data/Original.afa", "original")
        try write(game, "SaveData/save.asd", "save")
        let before = try snapshot(game)
        let full = try directory("staging/wrapper/nested")
        try write(full, "rance10.AIN", "full")
        try write(full, "AliceStart.ini", "GameName = \"兰斯10日不落 v2.0\"\n")
        try write(full, "Rance10MODCG.afa", "cg")
        try write(full, "Rance10ModFlat.afa", "flat")
        try write(full, "data/original.AFA", "replacement")
        try write(full, "nested/new.afa", "added")
        let found = try ModOverlay.findModRootDir(root.appendingPathComponent("staging"))
        precondition(found.resolvingSymlinksInPath().path == full.resolvingSymlinksInPath().path, "\(found.path) != \(full.path)")
        let wasFull = try ModOverlay.applyModStaging(root.appendingPathComponent("staging"), to: game)
        precondition(wasFull && ModOverlay.canRestoreVanilla(game) && ModOverlay.detectInstalledMod(game))
        let vanilla = try read(game, "Rance10.ain.vanilla.bak")
        precondition(vanilla == "vanilla")
        let replaced = try read(game, "Data/Original.afa")
        precondition(replaced == "replacement")
        let journal = try read(game, ModOverlay.journalName)
        precondition(journal.contains("nested/new.afa") && journal.contains("AsraTest.ini") && !journal.contains("Original.afa"))
        let info = InstalledModInfo(version: "v2.0正式版", baseVersion: "v2.0正式版", fileId: 3, baseFileId: 3, fileName: "full.zip", source: "online", installedAtMs: 1234)
        try info.write(to: game)
        precondition(InstalledModInfo.read(game) == info)
        let localInfo = InstalledModInfo(version: "兰斯10日不落MOD v2.0完整版.zip", baseVersion: "v2.0完整版", source: "local")
        try localInfo.write(to: game)
        precondition(InstalledModInfo.read(game)?.version == "v2.0正式版")
        try info.write(to: game)
        precondition(ModOverlay.displayName(game) == "兰斯10 决战 [MOD · v2.0正式版]")
        for clean in [false, true] {
            let rejected = try directory("rejected-\(clean)")
            try write(rejected, "Rance10.ain", "failed replacement")
            try write(rejected, "extra/new.afa", "must roll back")
            try write(rejected, "Nested/replacement.afa", "must roll back after old folder is pruned")
            let previous = try snapshot(game)
            var committed = false
            do {
                try ModOverlay.applyModStaging(rejected, to: game, cleanReplace: clean) { _ in
                    committed = true
                    throw ModError.message("metadata write failed")
                }
                preconditionFailure("Accepted failed commit")
            } catch {}
            let restored = try snapshot(game)
            precondition(committed, "The failure must occur after the overlay was applied")
            precondition(restored == previous, "Rollback must preserve files, backups, journal and metadata")
        }
        let transition = try directory("folder-to-file")
        try write(transition, "Rance10.ain", "original")
        let transitionBefore = try snapshot(transition)
        let oldLayout = try directory("old-layout")
        try write(oldLayout, "Rance10.ain", "old mod")
        try write(oldLayout, "extras/old.afa", "obsolete")
        try ModOverlay.applyModStaging(oldLayout, to: transition)
        let newLayout = try directory("new-layout")
        try write(newLayout, "Rance10.ain", "new mod")
        try write(newLayout, "extras", "now a file")
        try ModOverlay.applyModStaging(newLayout, to: transition)
        let newLayoutFile = try read(transition, "extras")
        precondition(newLayoutFile == "now a file")
        try ModOverlay.restoreVanilla(transition)
        let transitionAfter = try snapshot(transition)
        precondition(transitionAfter == transitionBefore)
        try write(transition, "extras/keep.afa", "unrelated original")
        let conflictBefore = try snapshot(transition)
        let conflict = try directory("conflicting-layout")
        try write(conflict, "Rance10.ain", "rejected")
        try write(conflict, "extras", "must not replace an original folder")
        do {
            try ModOverlay.applyModStaging(conflict, to: transition)
            preconditionFailure("Accepted a file over an unrelated directory")
        } catch {}
        let conflictAfter = try snapshot(transition)
        precondition(conflictAfter == conflictBefore)
        for (index, artifact) in ["Rance10.ain.vanilla.bak", "Rance10.ain.vanilla.bak.tmp", ".mod_apply_Rance10.ain.tmp", ModOverlay.journalName, ModOverlay.journalName + ".tmp", InstalledModInfo.metaFileName].enumerated() {
            for clean in [false, true] {
                let reservedGame = try directory("reserved-\(index)-\(clean)")
                try write(reservedGame, "Rance10.ain", "original")
                try write(reservedGame, artifact + "/keep.dat", "original directory contents")
                let original = try snapshot(reservedGame)
                let reservedMod = try directory("reserved-mod-\(index)-\(clean)")
                try write(reservedMod, "Rance10.ain", "must not install")
                do {
                    try ModOverlay.applyModStaging(reservedMod, to: reservedGame, cleanReplace: clean)
                    preconditionFailure("Accepted a directory at an installer-owned path")
                } catch {}
                let rejected = try snapshot(reservedGame)
                precondition(rejected == original)
            }
        }
        let patch = try directory("patch")
        try write(patch, "Rance10.ain", "patched")
        try write(patch, "nested/new.afa", "updated added file")
        try write(patch, "newdir/later.afa", "later")
        _ = try ModOverlay.applyModStaging(patch, to: game, cleanReplace: false)
        let preserved = try read(game, "Rance10.ain.vanilla.bak")
        precondition(preserved == "vanilla")
        try write(game, "AsraTest.ini", "runtime config")
        try ModOverlay.restoreVanilla(game)
        let after = try snapshot(game)
        precondition(before == after, "Before \(before) after \(after)")
        precondition(!ModFiles.exists(game.appendingPathComponent("nested")) && !ModFiles.exists(game.appendingPathComponent("newdir")))
        let empty = try directory("invalid")
        do { _ = try ModOverlay.applyModStaging(empty, to: game); preconditionFailure("Accepted empty mod") } catch {}
        let failed = try directory("failed"), failedStaging = try directory("failedStaging")
        try write(failedStaging, "new.afa", "new")
        try fm.createDirectory(at: failed.appendingPathComponent(".mod_installed_files.txt.tmp"), withIntermediateDirectories: true)
        do { _ = try ModOverlay.applyModStaging(failedStaging, to: failed, cleanReplace: false); preconditionFailure("Published without journal") } catch {}
        precondition(!ModFiles.exists(failed.appendingPathComponent("new.afa")) && ModFiles.exists(failedStaging.appendingPathComponent("new.afa")))
        let rollback = try directory("rollback/nested/child")
        let rollbackRoot = root.appendingPathComponent("rollback")
        try write(rollbackRoot, ModOverlay.journalName, "nested/child/never-created.afa")
        _ = rollback
        try ModOverlay.restoreVanilla(rollbackRoot)
        precondition(ModFiles.children(rollbackRoot).isEmpty)
        let inferred = try directory("preinstalled")
        try write(inferred, "Rance10.ain", "mod")
        try write(inferred, "System40.ini", "GameName = \"兰斯10日不落 v3.1\"\nSaveFolder = \"ModSaveData\"\n")
        precondition(InstalledModInfo.readOrInfer(inferred)?.source == "preinstalled")
        precondition(InstalledModInfo.readOrInfer(inferred)?.version == "v3.1正式版")
        try write(inferred, InstalledModInfo.metaFileName, "not json")
        precondition(InstalledModInfo.read(inferred) == nil && InstalledModInfo.readOrInfer(inferred)?.source == "preinstalled")
        print("PASS: nested root, full/incremental overlay, case-insensitive replacement, backup/journal, metadata round-trip, byte-identical restore, failed journal and interrupted-write pruning")

        let e2 = try directory("Evenicle2")
        for file in ["Evenicle2.ain", "Evenicle2EX.ex", "Evenicle2CG.afa"] { try write(e2, file, "vanilla") }
        let e2Before = try snapshot(e2)
        let e2Full = try directory("e2full")
        try write(e2Full, "Evenicle2CG.afa", "cg1")
        for (file, value) in [("mai/sc/Evenicle2.ain", "ain1"), ("mai/sc/Evenicle2EX.ex", "ex1"), ("mai/word.mai", "word1"), ("Staff.png", "junk"), ("mai.dll", "junk"), ("Evenicle2_cn.exe", "junk")] { try write(e2Full, file, value) }
        let e2WasFull = try ModOverlay.applyModStaging(e2Full, to: e2, isCnPatch: true, allowEvenicle2IncrementalDetect: true)
        precondition(e2WasFull && !ModFiles.exists(e2.appendingPathComponent("Staff.png")) && !ModFiles.exists(e2.appendingPathComponent("mai/sc")))
        let e2Patch = try directory("e2patch")
        try write(e2Patch, "mai/sc/Evenicle2.ain", "ain2")
        try write(e2Patch, "mai/word.mai", "word2")
        let e2WasPatchFull = try ModOverlay.applyModStaging(e2Patch, to: e2, isCnPatch: true, allowEvenicle2IncrementalDetect: true)
        let cg = try read(e2, "Evenicle2CG.afa")
        precondition(!e2WasPatchFull && cg == "cg1")
        try ModOverlay.restoreVanilla(e2)
        let e2After = try snapshot(e2)
        precondition(e2After == e2Before && !ModFiles.exists(e2.appendingPathComponent("mai")))
        precondition(ModGameDescriptor.classifyDirectory(e2)?.id == "evenicle2")
        precondition(ModCatalog.inferLocalOverlayVersion("【天之圣杯汉化组】夏娃年代记2V1.02.zip", isPatchHint: false, fallbackIniDir: nil, isCnPatch: true) == "V1.02")
        let cn = InstalledModInfo(version: "V1.02", baseVersion: "V1.02", source: "local", kind: "cn_patch")
        try cn.write(to: e2)
        precondition(InstalledModInfo.read(e2) == cn && ModOverlay.displayName(e2).contains("[汉化 · V1.02]"))
        print("PASS: Evenicle2 PC layout normalization/junk filtering, local incremental detection, CN metadata/display and restore")

        let installer = ModInstaller()
        func awaitJob(success: Bool = true) {
            let deadline = Date().addingTimeInterval(20)
            while !installer.isRunning && !installer.succeeded && installer.failure == nil && Date() < deadline { RunLoop.main.run(until: Date().addingTimeInterval(0.01)) }
            while installer.isRunning && Date() < deadline { RunLoop.main.run(until: Date().addingTimeInterval(0.01)) }
            precondition(!installer.isRunning && installer.succeeded == success, installer.failure ?? "Job timeout: \(installer.progressText)")
        }
        let explicitFull = try directory("e2-explicit-full")
        try write(explicitFull, "Evenicle2.ain", "explicit full")
        try write(e2, "obsolete.afa", "old patch")
        try write(e2, ModOverlay.journalName, "obsolete.afa")
        let e2Descriptor = ModGameDescriptor.supported.first { $0.id == "evenicle2" }!
        precondition(installer.installLocalDirectory(explicitFull, to: e2, descriptor: e2Descriptor, cleanReplace: true))
        awaitJob()
        precondition(!ModFiles.exists(e2.appendingPathComponent("obsolete.afa")))
        let explicitlyInstalled = try read(e2, "Evenicle2.ain")
        precondition(explicitlyInstalled == "explicit full")
        let onlineGame = try directory("Games/online")
        try write(onlineGame, "Rance10.ain", "original")
        let data = try Data(contentsOf: root.appendingPathComponent("online.zip"))
        let sha = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
        let url = CommandLine.arguments[2]
        let cache = try directory("Games/.online_mod_cache")
        let part = cache.appendingPathComponent("mod_" + String(sha.prefix(16)) + ".zip.part")
        try data.prefix(32).write(to: part)
        try JSONSerialization.data(withJSONObject: ["url": url, "sha256": sha, "etag": "\"fixture\"", "totalBytes": data.count]).write(to: part.appendingPathExtension("meta"))
        let release = ModReleaseEntry(fileId: 7, version: "v3.0正式版", fileName: "online.zip", downloadUrl: url, expectedSize: Int64(data.count), expectedSha256: sha)
        let diskReadsBeforeResume = installer.diskHashReadCount
        precondition(installer.installOnlinePlan([release], to: onlineGame, descriptor: ModGameDescriptor.supported[0]))
        precondition(!installer.installOnlinePlan([release], to: onlineGame, descriptor: ModGameDescriptor.supported[0]))
        awaitJob()
        precondition(installer.diskHashReadCount == diskReadsBeforeResume + 1)
        precondition(InstalledModInfo.read(onlineGame)?.source == "online" && InstalledModInfo.read(onlineGame)?.baseFileId == 7 && !ModFiles.exists(part))
        precondition(installer.restoreVanilla(onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        let restoredOnline = try read(onlineGame, "Rance10.ain")
        precondition(restoredOnline == "original")
        print("PASS: online installer Range resume + SHA-256, metadata/cache cleanup, one-job guard and restore")
        // Verify 302 redirect preserves Range across hops and skips stale ETag across URL changes
        let redirectURL = url.replacingOccurrences(of: "/online.zip", with: "/redirect")
        try data.prefix(16).write(to: part)
        try JSONSerialization.data(withJSONObject: ["url": url, "sha256": sha, "etag": "\"stale-r2-etag\"", "totalBytes": data.count]).write(to: part.appendingPathExtension("meta"))
        let redirectRelease = ModReleaseEntry(fileId: 9, version: "v3.5正式版", fileName: "online.zip", downloadUrl: redirectURL, expectedSize: Int64(data.count), expectedSha256: sha)
        precondition(installer.installOnlinePlan([redirectRelease], to: onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        precondition(installer.restoreVanilla(onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        let diskReadsBeforeFreshRetry = installer.diskHashReadCount
        let retryRelease = ModReleaseEntry(fileId: 8, version: "v4.0正式版", fileName: "retry.zip", downloadUrl: url + "?retry", expectedSize: Int64(data.count), expectedSha256: sha)
        precondition(installer.installOnlinePlan([retryRelease], to: onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        precondition(installer.diskHashReadCount == diskReadsBeforeFreshRetry)
        precondition(installer.restoreVanilla(onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        precondition(installer.installLocalArchive(root.appendingPathComponent("online.zip"), to: onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        precondition(InstalledModInfo.read(onlineGame)?.source == "local")
        precondition(installer.restoreVanilla(onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        let folder = try directory("localFolder")
        try write(folder, "Rance10.ain", "folder mod")
        precondition(installer.installLocalDirectory(folder, to: onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        let localContent = try read(onlineGame, "Rance10.ain")
        precondition(localContent == "folder mod" && ModFiles.exists(folder.appendingPathComponent("Rance10.ain")))
        precondition(installer.restoreVanilla(onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob()
        precondition(!installer.installOnlinePlan([], to: onlineGame, descriptor: ModGameDescriptor.supported[0]))
        precondition(installer.installLocalArchive(root.appendingPathComponent("missing.zip"), to: onlineGame, descriptor: ModGameDescriptor.supported[0])); awaitJob(success: false)
        precondition(installer.failure != nil)
        precondition(installer.installLocalDirectory(folder, to: onlineGame, descriptor: ModGameDescriptor.supported[0]))
        installer.cancel(); awaitJob(success: false)
        precondition(installer.failure == nil && installer.progressText == "已取消")
        print("PASS: corrupt-download retry, security-scoped local archive, coordinated folder copy, empty-plan rejection, failure and cancellation")

        // Multi-MOD series (Ribuluo + BFYY) isolation, switching, and detection
        let multiJson = #"{"releases":[{"fileId":20,"version":"v3.1修复补丁","fileName":"R10_Ribuluo_patch.zip","key":"mods/ribuluo-p.zip","isPatch":true,"group":"日不落MOD"},{"fileId":19,"version":"v3.1正式版","fileName":"R10_Ribuluo_full.zip","key":"mods/ribuluo-full.zip","isPatch":false,"group":"日不落MOD"},{"fileId":21,"version":"v0.62正式版","fileName":"R10全系列MOD-V0.62.zip","key":"mods/bfyy-0.62-full.zip","isPatch":false,"group":"全系列MOD"}]}"#
        let multi = try ModCatalog.parseModCatalog(Data(multiJson.utf8), cdnBaseURL: "https://example.test/rance10")
        precondition(ModCatalog.distinctModGroups(multi) == ["日不落MOD", "全系列MOD"])
        let ribuluoList = ModCatalog.releasesForGroup(multi, group: "日不落MOD")
        let bfyyList = ModCatalog.releasesForGroup(multi, group: "全系列MOD")
        precondition(ribuluoList.count == 2 && bfyyList.count == 1 && bfyyList[0].fileId == 21)
        precondition(ribuluoList[0].baseFileId == 19 && ribuluoList[0].baseVersion == "v3.1正式版")
        let installedBfyy = InstalledModInfo(version: "v0.62正式版", baseVersion: "v0.62正式版", fileId: 21, baseFileId: 21, fileName: "R10全系列MOD-V0.62.zip", source: "online", group: "全系列MOD")
        let installedRibuluo = InstalledModInfo(version: "v3.1修复补丁", baseVersion: "v3.1正式版", fileId: 20, baseFileId: 19, fileName: "R10_Ribuluo_patch.zip", source: "online", group: "日不落MOD")
        precondition(ModCatalog.computeUpdatePlan(bfyyList, hasMod: true, installed: installedBfyy) == nil)
        precondition(ModCatalog.computeUpdatePlan(ribuluoList, hasMod: true, installed: installedRibuluo) == nil)
        precondition(!ModCatalog.hasMatchingBaseForPatch(ribuluoList, patchIdx: 0, hasMod: true, installed: installedBfyy))
        precondition(ids(ModCatalog.computeUpdatePlan(ribuluoList, hasMod: true, installed: installedBfyy)) == [19, 20])
        precondition(ids(ModCatalog.computeUpdatePlan(bfyyList, hasMod: true, installed: installedRibuluo)) == [21])
        precondition(ModManagerPolicy.actions(bfyyList, index: 0, hasMod: true, installed: installedRibuluo).map(\.title) == ["切换安装"])
        // Cross-series patch detail must NEVER offer patch-only; only combo when base exists, empty when no base
        precondition(ModCatalog.computeStepsForSelectedRelease(ribuluoList, targetIdx: 0, hasMod: true, installed: installedBfyy, includeBaseForPatch: false).isEmpty)
        precondition(ModCatalog.computeStepsForSelectedRelease(ribuluoList, targetIdx: 0, hasMod: true, installed: installedBfyy, includeBaseForPatch: true).map(\.fileId) == [19, 20])
        precondition(ModManagerPolicy.actions(ribuluoList, index: 0, hasMod: true, installed: installedBfyy).map(\.title) == ["组合安装"])
        precondition(ModManagerPolicy.actions([ribuluoList[0]], index: 0, hasMod: true, installed: installedBfyy).isEmpty)
        // Without recoverable vanilla baseline (canRestore == false), cross-series switch is blocked everywhere
        precondition(ModCatalog.computeUpdatePlan(bfyyList, hasMod: true, installed: installedRibuluo, canRestore: false) == nil)
        precondition(ModCatalog.computeUpdatePlan(ribuluoList, hasMod: true, installed: installedBfyy, canRestore: false) == nil)
        precondition(ModManagerPolicy.actions(bfyyList, index: 0, hasMod: true, installed: installedRibuluo, canRestore: false).isEmpty)
        precondition(ModManagerPolicy.actions(ribuluoList, index: 0, hasMod: true, installed: installedBfyy, canRestore: false).isEmpty)
        // Same-series update remains allowed even when canRestore == false
        let preinstalledRibuluoBase = InstalledModInfo(version: "v3.1正式版", baseVersion: "v3.1正式版", fileId: 19, baseFileId: 19, fileName: "R10_Ribuluo_full.zip", source: "preinstalled", group: "日不落MOD")
        precondition(ids(ModCatalog.computeUpdatePlan(ribuluoList, hasMod: true, installed: preinstalledRibuluoBase, canRestore: false)) == [20])
        precondition(ModCatalog.normalizeModVersionKey("R10全系列MOD-V0.62.zip") == "0.62")
        precondition(ModCatalog.inferModGroup(fileName: "R10全系列MOD-V0.62.zip") == ModCatalog.modGroupBfyy)
        let bfyyGame = try directory("bfyyGame")
        try write(bfyyGame, "Rance10.ain", "vanilla")
        try write(bfyyGame, "AliceStart.ini", "GameName = \"兰斯10 决战\"\n")
        let bfyyStage = try directory("bfyyStage")
        try write(bfyyStage, "Rance10.ain", "bfyy-ain")
        try write(bfyyStage, "Rance10CGBFYY.afa", "bfyy-cg")
        try write(bfyyStage, "Rance10FlatBFYY.afa", "bfyy-flat")
        try write(bfyyStage, "AliceStart.ini", "GameName = \"兰斯10\"\nSaveFolder = \"SaveDataBFYY\"\n")
        let bfyyFull = try ModOverlay.applyModStaging(bfyyStage, to: bfyyGame)
        precondition(bfyyFull && ModOverlay.detectInstalledMod(bfyyGame))
        precondition(ModCatalog.inferModGroup(directory: bfyyGame) == ModCatalog.modGroupBfyy)
        try installedBfyy.write(to: bfyyGame)
        precondition(InstalledModInfo.read(bfyyGame)?.group == ModCatalog.modGroupBfyy)
        precondition(ModOverlay.displayName(bfyyGame) == "兰斯10 决战 [MOD · 全系列MOD · v0.62正式版]")
        try write(bfyyGame, InstalledModInfo.metaFileName, #"{"version":"v0.62正式版","fileName":"R10全系列MOD-V0.62.zip","source":"online","kind":"mod"}"#)
        precondition(InstalledModInfo.read(bfyyGame)?.group == ModCatalog.modGroupBfyy)
        try ModOverlay.restoreVanilla(bfyyGame)
        precondition(!ModOverlay.detectInstalledMod(bfyyGame))
        // Preinstalled Ribuluo directory without journal/backups must reject cross-series BFYY overlay
        let preinstalledRibuluo = try directory("preinstalledRibuluo")
        try write(preinstalledRibuluo, "Rance10.ain", "ribuluo-ain")
        try write(preinstalledRibuluo, "Rance10MODCG.afa", "ribuluo-cg")
        try write(preinstalledRibuluo, "Rance10ModFlat.afa", "ribuluo-flat")
        try write(preinstalledRibuluo, "AliceStart.ini", "GameName = \"兰斯10日不落\"\nSaveFolder = \"ModSaveData\"\n")
        precondition(ModOverlay.detectInstalledMod(preinstalledRibuluo) && !ModOverlay.canRestoreVanilla(preinstalledRibuluo))
        let bfyyBlockedStage = try directory("bfyyBlockedStage")
        try write(bfyyBlockedStage, "Rance10.ain", "bfyy-ain")
        try write(bfyyBlockedStage, "Rance10CGBFYY.afa", "bfyy-cg")
        try write(bfyyBlockedStage, "Rance10FlatBFYY.afa", "bfyy-flat")
        do {
            _ = try ModOverlay.applyModStaging(bfyyBlockedStage, to: preinstalledRibuluo)
            preconditionFailure("Accepted cross-series switch onto un-restorable preinstalled MOD")
        } catch {}
        precondition(ModFiles.isFile(preinstalledRibuluo.appendingPathComponent("Rance10MODCG.afa")) && !ModFiles.exists(preinstalledRibuluo.appendingPathComponent("Rance10CGBFYY.afa")))
        // Same-series fix patch on preinstalled Ribuluo repack creates .vanilla.bak + journal,
        // but must persist .mod_non_vanilla_baseline so canRestoreVanilla stays false and
        // a later BFYY cross-series switch remains blocked!
        let ribuluoPatchStage = try directory("ribuluoPatchStage")
        try write(ribuluoPatchStage, "Rance10.ain", "ribuluo-patched")
        try write(ribuluoPatchStage, "extra_fix.txt", "fix")
        _ = try ModOverlay.applyModStaging(ribuluoPatchStage, to: preinstalledRibuluo, cleanReplace: false)
        precondition(ModFiles.isFile(preinstalledRibuluo.appendingPathComponent("Rance10.ain.vanilla.bak")))
        precondition(ModFiles.isFile(preinstalledRibuluo.appendingPathComponent(ModOverlay.journalName)))
        precondition(ModFiles.isFile(preinstalledRibuluo.appendingPathComponent(ModOverlay.nonVanillaBaselineName)))
        precondition(!ModOverlay.canRestoreVanilla(preinstalledRibuluo))
        precondition(ModCatalog.computeUpdatePlan(bfyyList, hasMod: true, installed: installedRibuluo, canRestore: ModOverlay.canRestoreVanilla(preinstalledRibuluo)) == nil)
        precondition(ModManagerPolicy.actions(bfyyList, index: 0, hasMod: true, installed: installedRibuluo, canRestore: ModOverlay.canRestoreVanilla(preinstalledRibuluo)).isEmpty)
        do {
            _ = try ModOverlay.applyModStaging(bfyyBlockedStage, to: preinstalledRibuluo)
            preconditionFailure("Accepted cross-series switch after same-series patch on preinstalled MOD")
        } catch {}
        precondition(ModFiles.isFile(preinstalledRibuluo.appendingPathComponent("Rance10MODCG.afa")) && !ModFiles.exists(preinstalledRibuluo.appendingPathComponent("Rance10CGBFYY.afa")))
        print("PASS: multi-MOD group isolation, cross-group switching, BFYY detection, displayName and legacy metadata inference")

        // Sengoku Rance 大战国兰斯 MOD descriptor, version normalization, overlay apply & restore
        let srDesc = ModGameDescriptor.supported.first { $0.id == "sengokurance" }!
        precondition(!srDesc.isCnPatch && srDesc.overlayKind == "mod" && srDesc.catalogPath == "files/mods/index.json")
        precondition(ModCatalog.normalizeModVersionKey("大战国兰斯MOD-v1.0完整版.zip") == "1.0")
        precondition(ModCatalog.normalizeModVersionKey("v1.0正式版") == "1.0")
        precondition(ModCatalog.inferModGroup(fileName: "大战国兰斯MOD-v1.0完整版.zip") == ModCatalog.modGroupDaiSengoku)
        let srGame = try directory("srGame")
        try write(srGame, "System40.ini", "GameName = \"战国兰斯中文版 v1.01\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n")
        try write(srGame, "AliceCN.ain", "vanilla-ain")
        try write(srGame, "愴崙儔儞僗GA.ald", "vanilla-ga")
        try write(srGame, "NSPic/cg10079.QNT", "vanilla-10079")
        try write(srGame, "NSPic/cg10111.QNT", "vanilla-10111")
        precondition(ModGameDescriptor.classifyGameRootDir(srGame)?.id == "sengokurance")
        let harukaCn = try directory("harukaCn")
        try write(harukaCn, "AliceCN.ain", "haruka-cn")
        try write(harukaCn, "HarukaDll.inc", "haruka")
        precondition(ModGameDescriptor.classifyGameRootDir(harukaCn) == nil)
        precondition(!ModOverlay.detectInstalledMod(srGame))
        let dsrStage = try directory("dsrStage")
        try write(dsrStage, "System40.ini", "GameName = \"大战国兰斯 CN Ver. ~ b站 沉生厌绯汉化 ~\"\nCodeName = \"DaiSengoku.ain\"\nSaveFolder = \"SaveDataDSR\"\n")
        try write(dsrStage, "DaiSengoku.ain", "dsr-ain")
        try write(dsrStage, "DaiSengokuGA.ald", "dsr-ga")
        try write(dsrStage, "DaiSengokuGM.ald", "dsr-gm")
        try write(dsrStage, "NSPic/cg10079.qnt", "dsr-10079")
        try write(dsrStage, "NSPic/new_dsr.qnt", "dsr-new")
        let dsrFull = try ModOverlay.applyModStaging(dsrStage, to: srGame)
        precondition(dsrFull && ModOverlay.detectInstalledMod(srGame) && ModOverlay.canRestoreVanilla(srGame))
        precondition(ModCatalog.inferModGroup(directory: srGame) == ModCatalog.modGroupDaiSengoku)
        precondition(ModGameDescriptor.classifyGameRootDir(srGame)?.id == "sengokurance")
        precondition(try read(srGame, "NSPicDSR/cg10079.qnt") == "dsr-10079")
        precondition(try read(srGame, "NSPicDSR/new_dsr.qnt") == "dsr-new")
        precondition(try read(srGame, "NSPic/cg10079.QNT") == "vanilla-10079")
        precondition(try read(srGame, "NSPic/cg10111.QNT") == "vanilla-10111")
        precondition(!ModFiles.exists(srGame.appendingPathComponent("NSPic/cg10079.QNT.vanilla.bak")))
        precondition(!ModFiles.exists(srGame.appendingPathComponent("NSPic/new_dsr.qnt")))
        let installedDsr = InstalledModInfo(version: "v1.0正式版", baseVersion: "v1.0正式版", fileId: 1, baseFileId: 1, fileName: "大战国兰斯MOD-v1.0完整版.zip", source: "online", group: ModCatalog.modGroupDaiSengoku)
        try installedDsr.write(to: srGame)
        precondition(ModOverlay.displayName(srGame) == "战国兰斯中文版 v1.01 [MOD · 大战国兰斯MOD · v1.0正式版]")
        try ModOverlay.restoreVanilla(srGame)
        precondition(!ModOverlay.detectInstalledMod(srGame) && !ModFiles.exists(srGame.appendingPathComponent("DaiSengoku.ain")))
        precondition(!ModFiles.exists(srGame.appendingPathComponent("NSPicDSR")))
        precondition(try read(srGame, "NSPic/cg10079.QNT") == "vanilla-10079")
        precondition(try read(srGame, "NSPic/cg10111.QNT") == "vanilla-10111")
        // Repaired Japanese MOD filenames must overwrite mojibake base equivalents in-place with .vanilla.bak
        let dsrRepairedStage = try directory("dsrRepairedStage")
        try write(dsrRepairedStage, "System40.ini", "GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"戦国ランス.ain\"\nSaveFolder = \"SaveData\"\n")
        try write(dsrRepairedStage, "戦国ランス.ain", "dsr-ain")
        try write(dsrRepairedStage, "戦国ランスGA.ald", "dsr-ga-196kb")
        try write(dsrRepairedStage, "戦国ランスGM.ald", "dsr-gm-988mb")
        _ = try ModOverlay.applyModStaging(dsrRepairedStage, to: srGame)
        precondition(!ModFiles.exists(srGame.appendingPathComponent("戦国ランスGA.ald")))
        precondition(try read(srGame, "愴崙儔儞僗GA.ald") == "dsr-ga-196kb")
        precondition(try read(srGame, "愴崙儔儞僗GA.ald.vanilla.bak") == "vanilla-ga")
        precondition(ModFiles.isFile(srGame.appendingPathComponent("戦国ランスGM.ald")))
        try ModOverlay.restoreVanilla(srGame)
        precondition(try read(srGame, "愴崙儔儞僗GA.ald") == "vanilla-ga")
        precondition(!ModFiles.exists(srGame.appendingPathComponent("戦国ランスGM.ald")))
        // Rollback on clean reinstall must preserve un-journaled mojibake vanilla sibling when journaled Japanese mod spelling is removed first
        try write(srGame, "戦国ランスGA.ald", "old-mod-ga")
        try ModFiles.journal(["戦国ランスGA.ald"], to: srGame.appendingPathComponent(ModOverlay.journalName))
        let dsrRollbackStage = try directory("dsrRollbackStage")
        try write(dsrRollbackStage, "System40.ini", "GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"戦国ランス.ain\"\nSaveFolder = \"SaveData\"\n")
        try write(dsrRollbackStage, "戦国ランス.ain", "dsr-ain-new")
        try write(dsrRollbackStage, "戦国ランスGA.ald", "dsr-ga-new")
        do {
            _ = try ModOverlay.applyModStaging(dsrRollbackStage, to: srGame, cleanReplace: true) { _ in
                throw ModError.message("simulated commit failure")
            }
            preconditionFailure("Expected simulated commit failure")
        } catch {}
        precondition(try read(srGame, "愴崙儔儞僗GA.ald") == "vanilla-ga")
        precondition(try read(srGame, "戦国ランスGA.ald") == "old-mod-ga")
        precondition(!ModFiles.exists(srGame.appendingPathComponent("愴崙儔儞僗GA.ald.vanilla.bak")))
        try ModOverlay.restoreVanilla(srGame)
        precondition(try read(srGame, "愴崙儔儞僗GA.ald") == "vanilla-ga")
        precondition(!ModFiles.exists(srGame.appendingPathComponent("戦国ランスGA.ald")))
        // All Dai Sengoku GM.ald aliases must be recognized as MOD even without Hub metadata or MOD INI
        for gmAlias in ["战国兰斯GM.ald", "Rance7GM.ald", "AliceCNGM.ald"] {
            let aliasDir = try directory("srAlias_\(gmAlias)")
            try write(aliasDir, "System40.ini", "GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n")
            try write(aliasDir, "AliceCN.ain", "vanilla-ain")
            try write(aliasDir, gmAlias, "dsr-gm")
            precondition(ModOverlay.detectInstalledMod(aliasDir), "Expected MOD detection for \(gmAlias)")
        }
        // Backup-only Dai Sengoku source (no install journal) leaves un-journaled MOD script behind, so clean-vanilla clone must be disallowed
        let srBackupOnly = try directory("srBackupOnly")
        try write(srBackupOnly, "System40.ini", "GameName = \"大战国兰斯 CN Ver.\"\nCodeName = \"戦国ランス.ain\"\nSaveFolder = \"SaveDataDSR\"\n")
        try write(srBackupOnly, "System40.ini.vanilla.bak", "GameName = \"战国兰斯中文版\"\nCodeName = \"AliceCN.ain\"\nSaveFolder = \"SaveData\"\n")
        try write(srBackupOnly, "AliceCN.ain", "vanilla-ain")
        try write(srBackupOnly, "戦国ランス.ain", "dsr-ain")
        try write(srBackupOnly, "戦国ランスGA.ald", "dsr-ga")
        try write(srBackupOnly, "戦国ランスGA.ald.vanilla.bak", "vanilla-ga")
        precondition(ModOverlay.canRestoreVanilla(srBackupOnly))
        precondition(!ModOverlay.canCloneCleanVanilla(srBackupOnly))
        // Adding the install journal makes clean-vanilla cloning safe, and production restoreVanilla strips the MOD script completely
        try ModFiles.journal(["戦国ランス.ain"], to: srBackupOnly.appendingPathComponent(ModOverlay.journalName))
        precondition(ModOverlay.canCloneCleanVanilla(srBackupOnly))
        try ModOverlay.restoreVanilla(srBackupOnly)
        precondition(!ModFiles.exists(srBackupOnly.appendingPathComponent("戦国ランス.ain")))
        precondition(try read(srBackupOnly, "戦国ランスGA.ald") == "vanilla-ga")
        precondition(!ModOverlay.detectInstalledMod(srBackupOnly))
        print("PASS: SengokuRance DaiSengoku MOD classification, overlay, group inference, displayName and restore")

        // Local-only MOD descriptor, Codable + legacy JSON decode, online guards, and System 1-3 / 3.5 / subdir-only overlay
        let localDesc = ModGameDescriptor.localOnly(id: "local:dohnadohna", title: "多娜多娜 一起来干坏事吧")
        precondition(!localDesc.supportsOnlineMod && !localDesc.isCnPatch && localDesc.overlayKind == "mod")
        let fakeLocalCn = ModGameDescriptor.localOnly(id: "evenicle2", title: "夏娃年代记2")
        precondition(!fakeLocalCn.supportsOnlineMod && !fakeLocalCn.isCnPatch && fakeLocalCn.overlayKind == "mod")
        let encodedLocal = try JSONEncoder().encode(localDesc)
        let decodedLocal = try JSONDecoder().decode(ModGameDescriptor.self, from: encodedLocal)
        precondition(decodedLocal == localDesc && !decodedLocal.supportsOnlineMod)
        let encodedOnline = try JSONEncoder().encode(ModGameDescriptor.supported[0])
        let decodedOnline = try JSONDecoder().decode(ModGameDescriptor.self, from: encodedOnline)
        precondition(decodedOnline == ModGameDescriptor.supported[0] && decodedOnline.supportsOnlineMod)
        let legacyOnlineR10 = try JSONDecoder().decode(ModGameDescriptor.self, from: Data(#"{"id":"rance10","title":"兰斯10 决战"}"#.utf8))
        precondition(legacyOnlineR10 == ModGameDescriptor.supported[0] && legacyOnlineR10.supportsOnlineMod && !legacyOnlineR10.isCnPatch)
        let legacyOnlineE2 = try JSONDecoder().decode(ModGameDescriptor.self, from: Data(#"{"id":"evenicle2","title":"夏娃年代记2"}"#.utf8))
        precondition(legacyOnlineE2 == ModGameDescriptor.supported[2] && legacyOnlineE2.supportsOnlineMod && legacyOnlineE2.isCnPatch)
        let legacyUnknown = try JSONDecoder().decode(ModGameDescriptor.self, from: Data(#"{"id":"local:custom","title":"Custom"}"#.utf8))
        precondition(!legacyUnknown.supportsOnlineMod && !legacyUnknown.isCnPatch)

        let localOnlyGameDir = try directory("local-only-dohnadohna")
        try write(localOnlyGameDir, "dohnadohna.ain", "vanilla-dd")
        try write(localOnlyGameDir, "AliceStart.ini", "GameName = \"dohnadohna\"\n")
        let localOnlyBefore = try snapshot(localOnlyGameDir)
        let localModel = ModManagerModel(directory: localOnlyGameDir, descriptor: localDesc)
        precondition(localModel.updateDisabled && !localModel.hasMod && !localModel.canRestore)
        var localCatalogDone = false
        Task { @MainActor in
            await localModel.loadCatalog()
            localCatalogDone = true
        }
        let localCatalogDeadline = Date().addingTimeInterval(5)
        while !localCatalogDone && Date() < localCatalogDeadline {
            RunLoop.main.run(until: Date().addingTimeInterval(0.01))
        }
        precondition(localCatalogDone && localModel.releases.isEmpty && !localModel.loadFailed && !localModel.loading)
        precondition(!installer.installOnlinePlan([release], to: localOnlyGameDir, descriptor: localDesc))
        localModel.install([release])
        precondition(!localModel.busy && !localModel.installer.isRunning)
        var localFetchThrew = false
        var localFetchDone = false
        Task {
            let threw: Bool
            do {
                _ = try await ModCatalog.fetchModCatalog(for: localDesc)
                threw = false
            } catch {
                threw = true
            }
            await MainActor.run {
                localFetchThrew = threw
                localFetchDone = true
            }
        }
        let localFetchDeadline = Date().addingTimeInterval(5)
        while !localFetchDone && Date() < localFetchDeadline {
            RunLoop.main.run(until: Date().addingTimeInterval(0.01))
        }
        precondition(localFetchDone && localFetchThrew)

        func awaitModel(_ model: ModManagerModel) {
            let deadline = Date().addingTimeInterval(20)
            while !model.busy && model.notice == nil && model.error == nil && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.01))
            }
            while model.busy && Date() < deadline {
                RunLoop.main.run(until: Date().addingTimeInterval(0.01))
            }
            precondition(!model.busy && model.error == nil, model.error ?? "ModManagerModel job timeout")
        }
        let localModDir = try directory("local-only-mod-stage")
        try write(localModDir, "dohnadohna.ain", "modded-dd")
        localModel.installLocal(localModDir, folder: true, cleanReplace: true)
        awaitModel(localModel)
        precondition(localModel.hasMod && localModel.canRestore && localModel.notice == hubText("MOD 安装成功"))
        let moddedDd = try read(localOnlyGameDir, "dohnadohna.ain")
        precondition(moddedDd == "modded-dd")
        localModel.restore()
        awaitModel(localModel)
        precondition(!localModel.hasMod && !localModel.canRestore && localModel.notice == hubText("已卸载 MOD"))
        let localOnlyAfter = try snapshot(localOnlyGameDir)
        precondition(localOnlyAfter == localOnlyBefore)

        // System 1-3 (ADISK.DAT / ACG.DAT / system3.ini / font.bmp) & loose save .dat rejection
        for looseSave in ["ASLEEP.DAT", "asleep01.dat", "psleep.dat", "msgskip.dat", "keyfile.dat", "key0104.dat"] {
            let saveOnlyStage = try directory("loose-save-\(looseSave)")
            try write(saveOnlyStage, looseSave, "save-bytes")
            do {
                _ = try ModOverlay.findModRootDir(saveOnlyStage)
                preconditionFailure("Accepted loose System 3 save file \(looseSave) as MOD")
            } catch {}
        }
        let sys13Game = try directory("sys13-game")
        try write(sys13Game, "ADISK.DAT", "vanilla-adisk")
        try write(sys13Game, "ACG.DAT", "vanilla-acg")
        try write(sys13Game, "system3.ini", "[config]\ngame = rance41\n")
        try write(sys13Game, "font.bmp", "vanilla-font")
        try write(sys13Game, "ASLEEP.DAT", "user-save")
        let sys13Before = try snapshot(sys13Game)
        let sys13StageRoot = try directory("sys13-stage")
        let sys13StageInner = try directory("sys13-stage/Rance41_CN")
        try write(sys13StageInner, "ADISK.DAT", "cn-adisk")
        try write(sys13StageInner, "ACG.DAT", "cn-acg")
        try write(sys13StageInner, "system3.ini", "[config]\ngame = rance41\nfontfile = simhei.ttf\n")
        try write(sys13StageInner, "font.bmp", "cn-font")
        let sys13Found = try ModOverlay.findModRootDir(sys13StageRoot)
        precondition(sys13Found.resolvingSymlinksInPath().path == sys13StageInner.resolvingSymlinksInPath().path)
        _ = try ModOverlay.applyModStaging(sys13StageRoot, to: sys13Game)
        precondition(ModOverlay.detectInstalledMod(sys13Game) && ModOverlay.canRestoreVanilla(sys13Game))
        let sys13Disk = try read(sys13Game, "ADISK.DAT")
        let sys13Font = try read(sys13Game, "font.bmp")
        let sys13Save = try read(sys13Game, "ASLEEP.DAT")
        precondition(sys13Disk == "cn-adisk" && sys13Font == "cn-font" && sys13Save == "user-save")
        try ModOverlay.restoreVanilla(sys13Game)
        let sys13After = try snapshot(sys13Game)
        precondition(sys13After == sys13Before && !ModOverlay.detectInstalledMod(sys13Game))

        // System 3.5 (.ald / .alk / System39.ini / .xsys35rc)
        let sys35Game = try directory("sys35-game")
        try write(sys35Game, "KichikuSA.ald", "vanilla-sa")
        try write(sys35Game, "System39.ini", "GameName = \"Kichikuou\"\n")
        try write(sys35Game, ".xsys35rc", "font_device: ttf\n")
        let sys35Before = try snapshot(sys35Game)
        let sys35StageRoot = try directory("sys35-stage")
        let sys35StageInner = try directory("sys35-stage/Kichiku_Mod")
        try write(sys35StageInner, "KichikuSA.ald", "mod-sa")
        try write(sys35StageInner, "Data/Event.alk", "mod-event")
        try write(sys35StageInner, "System39.ini", "GameName = \"Kichikuou CN\"\n")
        try write(sys35StageInner, ".xsys35rc", "font_device: freetype\n")
        let sys35Found = try ModOverlay.findModRootDir(sys35StageRoot)
        precondition(sys35Found.resolvingSymlinksInPath().path == sys35StageInner.resolvingSymlinksInPath().path)
        _ = try ModOverlay.applyModStaging(sys35StageRoot, to: sys35Game)
        precondition(ModOverlay.detectInstalledMod(sys35Game) && ModOverlay.canRestoreVanilla(sys35Game))
        let sys35Sa = try read(sys35Game, "KichikuSA.ald")
        let sys35Alk = try read(sys35Game, "Data/Event.alk")
        let sys35Rc = try read(sys35Game, ".xsys35rc")
        let sys35RcBak = try read(sys35Game, ".xsys35rc.vanilla.bak")
        precondition(sys35Sa == "mod-sa" && sys35Alk == "mod-event" && sys35Rc == "font_device: freetype\n" && sys35RcBak == "font_device: ttf\n")
        try ModOverlay.restoreVanilla(sys35Game)
        let sys35After = try snapshot(sys35Game)
        precondition(sys35After == sys35Before && !ModFiles.exists(sys35Game.appendingPathComponent("Data")) && !ModOverlay.detectInstalledMod(sys35Game))

        // Subdir-only patch (NSPic/cg001.qnt + Data/Event.alk): preserve subdirs, detect & restore nested .vanilla.bak
        let subdirGame = try directory("subdir-only-game")
        try write(subdirGame, "Game.ain", "vanilla-ain")
        try write(subdirGame, "NSPic/cg001.qnt", "vanilla-cg")
        try write(subdirGame, "Data/Event.alk", "vanilla-event")
        let subdirBefore = try snapshot(subdirGame)
        let subdirStageRoot = try directory("subdir-only-stage")
        let subdirStageWrapper = try directory("subdir-only-stage/PatchWrapper")
        try write(subdirStageWrapper, "NSPic/cg001.qnt", "mod-cg")
        try write(subdirStageWrapper, "Data/Event.alk", "mod-event")
        let subdirFound = try ModOverlay.findModRootDir(subdirStageRoot)
        precondition(subdirFound.resolvingSymlinksInPath().path == subdirStageWrapper.resolvingSymlinksInPath().path)
        _ = try ModOverlay.applyModStaging(subdirStageRoot, to: subdirGame)
        let subdirCg = try read(subdirGame, "NSPic/cg001.qnt")
        let subdirEvent = try read(subdirGame, "Data/Event.alk")
        let subdirCgBak = try read(subdirGame, "NSPic/cg001.qnt.vanilla.bak")
        let subdirEventBak = try read(subdirGame, "Data/Event.alk.vanilla.bak")
        precondition(subdirCg == "mod-cg" && subdirEvent == "mod-event")
        precondition(subdirCgBak == "vanilla-cg" && subdirEventBak == "vanilla-event")
        precondition(!ModFiles.exists(subdirGame.appendingPathComponent("cg001.qnt")) && !ModFiles.exists(subdirGame.appendingPathComponent("Event.alk")))
        precondition(!ModFiles.exists(subdirGame.appendingPathComponent(ModOverlay.journalName)))
        precondition(ModOverlay.detectInstalledMod(subdirGame) && ModOverlay.canRestoreVanilla(subdirGame))
        try ModOverlay.restoreVanilla(subdirGame)
        let subdirAfter = try snapshot(subdirGame)
        precondition(subdirAfter == subdirBefore && !ModOverlay.detectInstalledMod(subdirGame) && !ModOverlay.canRestoreVanilla(subdirGame))
        print("PASS: local-only ModGameDescriptor Codable/legacy decode, online guards, System 1-3/3.5/.xsys35rc and subdir-only nested .vanilla.bak overlay/restore")

        // Concurrent segmented Range download + resume with changed concurrency + 200 OK fallback
        UserDefaults.standard.removeObject(forKey: DownloadConcurrency.storageKey)
        precondition(DownloadConcurrency.current == 8)
        precondition(ModInstaller.segmentMetaPersistBytes == 16 * 1024 * 1024)
        precondition(ModInstaller.computeSegmentCount(remainingBytes: 256 * 1024, maxConnections: 8, minSegmentedBytes: 32 * 1024) == 8)
        precondition(ModInstaller.computeSegmentCount(remainingBytes: 256 * 1024, maxConnections: 1, minSegmentedBytes: 32 * 1024) == 1)
        let segExpected = try Data(contentsOf: root.appendingPathComponent("segmented.bin"))
        let segSha = SHA256.hash(data: segExpected).map { String(format: "%02x", $0) }.joined()
        let segURL = url.replacingOccurrences(of: "/online.zip", with: "/segmented.bin")
        let segCache = try directory("seg-cache")
        let segRelease = ModReleaseEntry(fileId: 99, version: "v1", fileName: "segmented.bin", downloadUrl: segURL, expectedSize: Int64(segExpected.count), expectedSha256: segSha)
        let segFile = try installer.downloadVerifiedFile(segRelease, cache: segCache, maxConnections: 8, minSegmentedBytes: 32 * 1024) { _, _ in }
        let segGot = try Data(contentsOf: segFile)
        precondition(segGot == segExpected)
        // Resume a partially-completed segmented file after lowering concurrency to 1
        let resumeCache = try directory("seg-resume-cache")
        let resumePart = ModInstaller.cacheFileURL(for: segRelease, in: resumeCache)
        let half = segExpected.count / 2
        try Data(segExpected.prefix(half) + Data(repeating: 0, count: segExpected.count - half)).write(to: resumePart)
        let segMeta: [String: Any] = [
            "url": segURL, "etag": "\"seg-fixture\"", "totalBytes": segExpected.count, "sha256": segSha,
            "segmented": true, "segments": [[0, half - 1, half], [half, segExpected.count - 1, 0]]
        ]
        try JSONSerialization.data(withJSONObject: segMeta).write(to: resumePart.appendingPathExtension("meta"))
        let resumedFile = try installer.downloadVerifiedFile(segRelease, cache: resumeCache, maxConnections: 1, minSegmentedBytes: 32 * 1024) { _, _ in }
        let resumedGot = try Data(contentsOf: resumedFile)
        precondition(resumedGot == segExpected)
        // 200 OK fallback when server ignores Range (inline SHA-256 avoids disk re-read)
        let fallbackCache = try directory("seg-200-cache")
        let fallbackURL = url.replacingOccurrences(of: "/online.zip", with: "/segmented-200.bin")
        let fallbackRelease = ModReleaseEntry(fileId: 100, version: "v1", fileName: "segmented.bin", downloadUrl: fallbackURL, expectedSize: Int64(segExpected.count), expectedSha256: segSha)
        let diskReadsBefore200Fallback = installer.diskHashReadCount
        let fallbackFile = try installer.downloadVerifiedFile(fallbackRelease, cache: fallbackCache, maxConnections: 8, minSegmentedBytes: 32 * 1024) { _, _ in }
        precondition(installer.diskHashReadCount == diskReadsBefore200Fallback)
        let fallbackGot = try Data(contentsOf: fallbackFile)
        precondition(fallbackGot == segExpected)
        // Pre-header disconnect on a resumed range must retry that range instead of discarding saved progress
        let dropCache = try directory("seg-drop-cache")
        let dropURL = url.replacingOccurrences(of: "/online.zip", with: "/segmented-drop.bin")
        let dropRelease = ModReleaseEntry(fileId: 101, version: "v1", fileName: "segmented.bin", downloadUrl: dropURL, expectedSize: Int64(segExpected.count), expectedSha256: segSha)
        let dropPart = ModInstaller.cacheFileURL(for: dropRelease, in: dropCache)
        try Data(segExpected.prefix(half) + Data(repeating: 0, count: segExpected.count - half)).write(to: dropPart)
        let dropMeta: [String: Any] = [
            "url": dropURL, "etag": "\"seg-fixture\"", "totalBytes": segExpected.count, "sha256": segSha,
            "segmented": true, "segments": [[0, half - 1, half], [half, segExpected.count - 1, 0]]
        ]
        try JSONSerialization.data(withJSONObject: dropMeta).write(to: dropPart.appendingPathExtension("meta"))
        let droppedResumed = try installer.downloadVerifiedFile(dropRelease, cache: dropCache, maxConnections: 8, minSegmentedBytes: 32 * 1024) { _, _ in }
        let droppedGot = try Data(contentsOf: droppedResumed)
        precondition(droppedGot == segExpected)
        print("PASS: segmented Range download (8x), segmented resume at concurrency=1, 200 OK fallback, and pre-header disconnect retry")

        // Rance 10 MOD UID Manager checks
        precondition(Rance10UidManager.normalizeUidInput("604922342518") == "604922342518")
        precondition(Rance10UidManager.normalizeUidInput("  DKuid:604922342518\r\n") == "604922342518")
        precondition(Rance10UidManager.normalizeUidInput("dkuid: 114514 ") == "114514")
        precondition(Rance10UidManager.normalizeUidInput("") == nil)
        precondition(Rance10UidManager.normalizeUidInput("123abc") == nil)
        precondition(Rance10UidManager.normalizeUidInput(String(repeating: "9", count: 33)) == nil)
        var utcCal = Calendar(identifier: .gregorian)
        utcCal.timeZone = TimeZone(secondsFromGMT: 0)!
        let refDate = utcCal.date(from: DateComponents(year: 2026, month: 12, day: 24, hour: 15, minute: 0))!
        precondition(Rance10UidManager.generateRandomUid(date: refDate, calendar: utcCal, randomDigits: [6, 7, 8]) == "607492234258")

        let uidDir = try directory("r10-uid")
        let emptyUid = Rance10UidManager.readState(in: uidDir)
        precondition(emptyUid.uid == nil && !emptyUid.hasUidFile && !emptyUid.isBoundLocally)
        let savedUid = try Rance10UidManager.writeUid("DKuid:604922342518", in: uidDir)
        precondition(savedUid.uid == "604922342518" && !savedUid.isBoundLocally)
        precondition(try read(uidDir, "AsraTest.ini") == "DKuid:604922342518")
        try write(uidDir, "AsraBound.ini", "\u{FEFF}bound:604922342518\r\n")
        precondition(Rance10UidManager.readState(in: uidDir).isBoundLocally)
        let updatedUid = try Rance10UidManager.writeUid("114514", in: uidDir)
        precondition(updatedUid.uid == "114514" && !updatedUid.hasBoundFile && !updatedUid.isBoundLocally)
        try write(uidDir, "AsraBound.ini", "bound:114514")
        let resetUid = try Rance10UidManager.clearBoundCache(in: uidDir)
        precondition(resetUid.uid == "114514" && !resetUid.hasBoundFile)
        try write(uidDir, "AsraBound.ini", "bound:114514")
        let clearedUid = try Rance10UidManager.clearUid(in: uidDir)
        precondition(clearedUid.uid == nil && !clearedUid.hasUidFile && !clearedUid.hasBoundFile)

        let conflictDir = try directory("r10-uid-conflict")
        let iniPayload = "CodeName = \"Rance10.ain\"\r\nGameName = \"Rance 10\"\r\n"
        try write(conflictDir, "AsraTest.ini", iniPayload)
        precondition(Rance10UidManager.readState(in: conflictDir).isLaunchConfigConflict)
        do { _ = try Rance10UidManager.writeUid("604922342518", in: conflictDir); preconditionFailure("Overwrote launch config") } catch {}
        do { _ = try Rance10UidManager.clearUid(in: conflictDir); preconditionFailure("Deleted launch config") } catch {}
        precondition(try read(conflictDir, "AsraTest.ini") == iniPayload)
        print("PASS: Rance 10 MOD UID normalize, generate, bind cache reset, clear, and launch-config guard")
    }
}
