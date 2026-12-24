import Foundation
import Darwin

enum ModError: LocalizedError {
    case message(String)
    var errorDescription: String? { if case .message(let text) = self { return text }; return nil }
}

enum ModFiles {
    static let files = FileManager.default
    static func children(_ url: URL) -> [URL] { (try? files.contentsOfDirectory(at: url, includingPropertiesForKeys: nil)) ?? [] }
    static func isFile(_ url: URL) -> Bool { (try? url.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true }
    static func isDirectory(_ url: URL) -> Bool { (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true }
    static func exists(_ url: URL) -> Bool { files.fileExists(atPath: url.path) }
    static func fileSize(_ url: URL) -> Int64 { ((try? files.attributesOfItem(atPath: url.path)[.size]) as? NSNumber)?.int64Value ?? 0 }
    static func removeIfPresent(_ url: URL) throws { if exists(url) { try files.removeItem(at: url) } }
    static func walk(_ url: URL) throws -> [URL] {
        var result: [URL] = []
        for child in try files.contentsOfDirectory(at: url, includingPropertiesForKeys: [.isSymbolicLinkKey]) {
            if try child.resourceValues(forKeys: [.isSymbolicLinkKey]).isSymbolicLink == true { throw ModError.message(hubText("不支持符号链接：%@", child.path)) }
            result.append(child)
            if isDirectory(child) { result += try walk(child) }
        }
        return result
    }
    static func relative(_ url: URL, to root: URL) throws -> String {
        guard let relative = url.relativeFilePath(to: root) else { throw ModError.message(hubText("无效文件路径：%@", url.path)) }
        return relative
    }
    static func ini(_ directory: URL) -> [String: String] {
        let children = children(directory)
        let file = children.first { $0.lastPathComponent == "AliceStart.ini" } ?? children.first { $0.lastPathComponent == "System40.ini" } ?? children.first { ["alicestart.ini", "system40.ini"].contains($0.lastPathComponent.lowercased()) }
        return file.map(iniFile) ?? [:]
    }
    static func iniFile(_ file: URL) -> [String: String] {
        guard let data = try? Data(contentsOf: file) else { return [:] }
        let text = String(data: data, encoding: .utf8) ?? ModArchiveExtractor.decodeEntryPath(data)
        var result: [String: String] = [:]
        for line in text.components(separatedBy: .newlines) {
            let pieces = line.split(separator: "=", maxSplits: 1).map(String.init)
            if pieces.count == 2 { result[pieces[0].trimmingCharacters(in: .whitespaces).lowercased()] = pieces[1].trimmingCharacters(in: .whitespaces).trimmingCharacters(in: CharacterSet(charactersIn: "\"")) }
        }
        if result["gamename"] == nil { result["gamename"] = result["regist"] }
        return result
    }
    static func checked(_ root: URL, _ relative: String) throws -> URL {
        let parts = relative.replacingOccurrences(of: "\\", with: "/").split(separator: "/")
        guard !relative.hasPrefix("/"), !relative.hasPrefix("\\"), !parts.contains(".."), !relative.contains("\0"), parts.first?.contains(":") != true else { throw ModError.message(hubText("无效文件路径：%@", relative)) }
        var current = root
        for part in parts {
            current.appendPathComponent(String(part))
            if (try? files.destinationOfSymbolicLink(atPath: current.path)) != nil { throw ModError.message(hubText("不支持符号链接：%@", relative)) }
        }
        guard current.relativeFilePath(to: root) != nil else { throw ModError.message(hubText("无效文件路径：%@", relative)) }
        return current
    }
    static func replace(_ source: URL, _ destination: URL) throws {
        guard !isDirectory(destination) else {
            throw ModError.message(hubText("MOD 目标路径不是文件：%@", destination.lastPathComponent))
        }
        if rename(source.path, destination.path) == 0 { return }
        try removeIfPresent(destination)
        try files.copyItem(at: source, to: destination)
        try files.removeItem(at: source)
    }
    static func cloneOrCopy(_ source: URL, to destination: URL) throws {
        if Darwin.clonefile(source.path, destination.path, 0) == 0 { return }
        try files.copyItem(at: source, to: destination)
    }
    static func journal(_ lines: [String], to file: URL) throws {
        let temporary = file.appendingPathExtension("tmp")
        let data = Data(lines.joined(separator: "\n").utf8)
        if !exists(temporary) { guard files.createFile(atPath: temporary.path, contents: nil) else { throw ModError.message(hubText("无法写入 MOD 文件记录")) } }
        let handle = try FileHandle(forWritingTo: temporary)
        defer { try? handle.close() }
        try handle.truncate(atOffset: 0)
        try handle.write(contentsOf: data)
        try handle.synchronize()
        guard rename(temporary.path, file.path) == 0 else { throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno)) }
    }
}

enum ModOverlay {
    static let journalName = ".mod_installed_files.txt"
    static let nonVanillaBaselineName = ".mod_non_vanilla_baseline"
    private static func originalURL(forVanillaBackup backup: URL) -> URL? {
        let name = backup.lastPathComponent
        guard name.hasSuffix(".vanilla.bak") else { return nil }
        let stem = String(name.dropLast(".vanilla.bak".count))
        guard !stem.isEmpty, stem != ".", stem != ".." else { return nil }
        return backup.deletingLastPathComponent().appendingPathComponent(stem)
    }
    private static func hasVanillaBackup(in directory: URL) -> Bool {
        guard let enumerator = ModFiles.files.enumerator(
            at: directory.canonicalFileURL,
            includingPropertiesForKeys: [.isRegularFileKey, .isSymbolicLinkKey],
            options: []
        ) else { return false }
        for case let file as URL in enumerator {
            guard let values = try? file.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey]),
                  values.isSymbolicLink != true,
                  values.isRegularFile == true,
                  originalURL(forVanillaBackup: file) != nil else { continue }
            return true
        }
        return false
    }
    static func detectInstalledMod(_ directory: URL) -> Bool {
        if ModFiles.isFile(directory.appendingPathComponent(InstalledModInfo.metaFileName)) || ModFiles.isFile(directory.appendingPathComponent(journalName)) || ModFiles.isFile(directory.appendingPathComponent(nonVanillaBaselineName)) { return true }
        for file in ModFiles.children(directory).filter(ModFiles.isFile) {
            let name = file.lastPathComponent.lowercased()
            if (name.hasSuffix(".vanilla.bak") && originalURL(forVanillaBackup: file) != nil) || (name.hasPrefix("rance10modcg") && name.hasSuffix(".afa")) || (name.hasPrefix("rance10modflat") && name.hasSuffix(".afa")) || name == "rance10amsicons.afa" || (name.hasPrefix("rance10cgbfyy") && name.hasSuffix(".afa")) || (name.hasPrefix("rance10flatbfyy") && name.hasSuffix(".afa")) || name == "daisengoku.ain" || name == "daisengokugm.ald" || name == "daisengokubm.ald" || name == "rance7gm.ald" || name == "alicecngm.ald" || (name.hasSuffix("gm.ald") && (name.contains("愴崙") || name.contains("戦国") || name.contains("战国") || name.contains("sengoku"))) || ["asratest.ini", "作弊码.txt"].contains(name) { return true }
            if name == "rance10.ain", let size = try? file.resourceValues(forKeys: [.fileSizeKey]).fileSize, size > 8_000_000 { return true }
        }
        let ini = ModFiles.ini(directory), name = ini["gamename"] ?? "", saveFolder = ini["savefolder"]?.lowercased() ?? ""
        if saveFolder == "modsavedata" || saveFolder == "savedatabfyy" || saveFolder == "savedatadsr" || name.contains("收费必是倒卖") || name.contains("日不落") || name.contains("全系列") || name.lowercased().contains("bfyy") || name.contains("大战国") || name.contains("大戦国") || name.lowercased().contains("daisengoku") || name.contains("[MOD") {
            return true
        }
        return hasVanillaBackup(in: directory)
    }
    static func canRestoreVanilla(_ directory: URL) -> Bool {
        if ModFiles.isFile(directory.appendingPathComponent(nonVanillaBaselineName)) { return false }
        if ModFiles.isFile(directory.appendingPathComponent(journalName)) { return true }
        return hasVanillaBackup(in: directory)
    }
    private static func isKnownModOnlyRelPath(_ relLower: String) -> Bool {
        if relLower.hasPrefix("nspicdsr/") { return true }
        let base = relLower.split(separator: "/").last.map(String.init) ?? relLower
        return base == "daisengoku.ain" ||
            base == "daisengokugm.ald" ||
            base == "daisengokubm.ald" ||
            base == "rance7gm.ald" ||
            base == "alicecngm.ald" ||
            (base.hasSuffix("gm.ald") && (base.contains("愴崙") || base.contains("戦国") || base.contains("战国") || base.contains("sengoku"))) ||
            (base.hasPrefix("rance10modcg") && base.hasSuffix(".afa")) ||
            (base.hasPrefix("rance10modflat") && base.hasSuffix(".afa")) ||
            base == "rance10amsicons.afa" ||
            (base.hasPrefix("rance10cgbfyy") && base.hasSuffix(".afa")) ||
            (base.hasPrefix("rance10flatbfyy") && base.hasSuffix(".afa")) ||
            base == "作弊码.txt"
    }
    /// Returns true only when `restoreVanilla` on a clone of `directory` will not leave behind
    /// un-journaled MOD-only archives or alternate MOD boot scripts.
    static func canCloneCleanVanilla(_ directory: URL) -> Bool {
        guard canRestoreVanilla(directory) else { return false }
        guard let walked = try? ModFiles.walk(directory) else { return false }
        var journaledLower: Set<String> = []
        let journal = directory.appendingPathComponent(journalName)
        if ModFiles.isFile(journal), let text = try? String(contentsOf: journal, encoding: .utf8) {
            for line in text.components(separatedBy: .newlines) {
                let rel = line.trimmingCharacters(in: .whitespacesAndNewlines).replacingOccurrences(of: "\\", with: "/")
                if !rel.isEmpty && !rel.hasPrefix("/") && !rel.contains("..") {
                    journaledLower.insert(rel.lowercased())
                }
            }
        }
        var bakTargetLower: Set<String> = []
        for file in walked where ModFiles.isFile(file) {
            guard originalURL(forVanillaBackup: file) != nil,
                  let relBak = try? ModFiles.relative(file, to: directory) else { continue }
            let origRel = String(relBak.dropLast(".vanilla.bak".count)).replacingOccurrences(of: "\\", with: "/")
            bakTargetLower.insert(origRel.lowercased())
        }
        var survivingLower: Set<String> = []
        for file in walked where ModFiles.isFile(file) {
            let name = file.lastPathComponent
            if name.lowercased().hasSuffix(".tmp") { continue }
            guard let rawRel = try? ModFiles.relative(file, to: directory) else { continue }
            let rel = rawRel.replacingOccurrences(of: "\\", with: "/")
            let relLower = rel.lowercased()
            if relLower == InstalledModInfo.metaFileName.lowercased() ||
                relLower == journalName.lowercased() ||
                relLower == nonVanillaBaselineName.lowercased() {
                continue
            }
            if originalURL(forVanillaBackup: file) != nil {
                let targetLower = String(relLower.dropLast(".vanilla.bak".count))
                survivingLower.insert(targetLower)
                continue
            }
            if bakTargetLower.contains(relLower) { continue }
            if journaledLower.contains(relLower) { continue }
            if relLower == "asratest.ini" { continue }
            if isKnownModOnlyRelPath(relLower) { return false }
            survivingLower.insert(relLower)
        }
        let topFiles = ModFiles.children(directory).filter(ModFiles.isFile)
        let survivingRepairedLower = Set(survivingLower.map { ArchiveExtractor.repairSjisAsGbkMojibake($0).lowercased() })
        for iniName in ["system40.ini", "alicestart.ini"] {
            guard let activeIni = topFiles.first(where: { $0.lastPathComponent.lowercased() == iniName }),
                  let backupIni = topFiles.first(where: { $0.lastPathComponent.lowercased() == iniName + ".vanilla.bak" }) else { continue }
            guard let modCode = ModFiles.iniFile(activeIni)["codename"]?
                .trimmingCharacters(in: .whitespacesAndNewlines)
                .replacingOccurrences(of: "\\", with: "/")
                .lowercased(), !modCode.isEmpty else { continue }
            let modCodeRepaired = ArchiveExtractor.repairSjisAsGbkMojibake(modCode).lowercased()
            let vanillaCode = ModFiles.iniFile(backupIni)["codename"]?
                .trimmingCharacters(in: .whitespacesAndNewlines)
                .replacingOccurrences(of: "\\", with: "/")
                .lowercased()
            let vanillaCodeRepaired = vanillaCode.map { ArchiveExtractor.repairSjisAsGbkMojibake($0).lowercased() }
            if modCode != vanillaCode && modCodeRepaired != vanillaCodeRepaired &&
                !bakTargetLower.contains(modCode) &&
                (survivingLower.contains(modCode) || survivingRepairedLower.contains(modCodeRepaired)) {
                return false
            }
        }
        return true
    }
    static func displayName(_ directory: URL, baseName: String? = nil) -> String {
        let info = InstalledModInfo.readOrInfer(directory)
        let raw = (baseName ?? ModFiles.ini(directory)["gamename"] ?? directory.lastPathComponent).replacingOccurrences(of: "兰斯１０", with: "兰斯10")
        guard info != nil || detectInstalledMod(directory) else { return raw }
        let backup = ["AliceStart.ini.vanilla.bak", "System40.ini.vanilla.bak"].map { directory.appendingPathComponent($0) }.first(where: ModFiles.exists)
        let fallbackBase: String
        if raw.contains("收费必是倒卖") || raw.contains("日不落") || raw.contains("全系列") || raw.lowercased().contains("bfyy") {
            fallbackBase = "兰斯10 决战"
        } else if raw.contains("大战国") || raw.contains("大戦国") || raw.lowercased().contains("daisengoku") {
            fallbackBase = "战国兰斯"
        } else {
            fallbackBase = raw
        }
        var base = (backup.flatMap { ModFiles.iniFile($0)["gamename"] } ?? fallbackBase).replacingOccurrences(of: "兰斯１０", with: "兰斯10")
        if base.hasSuffix("[MOD]") { base = String(base.dropLast(5)) }
        let tag = info?.kind == "cn_patch" ? hubText("汉化") : "MOD"
        let detail: String
        if let info {
            if info.kind != "cn_patch", !info.group.isEmpty, info.group.caseInsensitiveCompare(info.version) != .orderedSame {
                detail = " · " + info.group + " · " + info.version
            } else {
                detail = " · " + info.version
            }
        } else {
            detail = ""
        }
        return base.trimmingCharacters(in: .whitespacesAndNewlines) + " [" + tag + detail + "]"
    }
    private static let assetExtensions: Set<String> = [
        "ain", "afa", "ex", "ald", "bgi", "wai", "fnl",
        "alk", "alm", "dat", "chs", "tbl", "kld", "s3l", "gr", "hel", "inc"
    ]
    private static let assetRootFileNames: Set<String> = [
        "alicestart.ini", "alicestart2.ini", "system40.ini", "system39.ini", "system3.ini",
        "asratest.ini", "uif_config.json", "font.bmp", ".xsys35rc", ".xsys4rc"
    ]
    private static let looseSystem3SaveDatNames: Set<String> = [
        "psleep.dat", "msgskip.dat", "keyfile.dat", "key0104.dat"
    ]
    private static let assetSubdirectoryNames: Set<String> = [
        "data", "nspic", "nspicdsr", "mai", "bgm", "cg", "movie", "music", "voice",
        "sound", "script", "font", "fonts", "pic", "graph", "se", "midi", "wav",
        "ogg", "flat", "resource", "resources", "system"
    ]
    private static func isAllowedHiddenLeaf(_ relative: String) -> Bool {
        let lower = relative.lowercased()
        return lower == ".xsys35rc" || lower == ".xsys4rc"
    }
    private static func isAsset(_ file: URL) -> Bool {
        guard ModFiles.isFile(file) else { return false }
        let name = file.lastPathComponent.lowercased()
        if assetRootFileNames.contains(name) { return true }
        let ext = file.pathExtension.lowercased()
        if ext == "dat" && (name.hasPrefix("asleep") || looseSystem3SaveDatNames.contains(name)) {
            return false
        }
        return assetExtensions.contains(ext)
    }
    private static func isUsableModFile(_ file: URL, relativeTo root: URL) -> Bool {
        guard ModFiles.isFile(file) else { return false }
        let name = file.lastPathComponent
        let lower = name.lowercased()
        if lower.hasSuffix(".vanilla.bak") || lower.hasSuffix(".vanilla.bak.tmp") { return false }
        if let rel = try? ModFiles.relative(file, to: root) {
            if (rel.hasPrefix(".") && !isAllowedHiddenLeaf(rel)) || NativeGameImport.skip(rel) { return false }
        } else if name.hasPrefix(".") && !isAllowedHiddenLeaf(lower) {
            return false
        }
        return true
    }
    private static func hasUsableFiles(in directory: URL) throws -> Bool {
        try ModFiles.walk(directory).contains { isUsableModFile($0, relativeTo: directory) }
    }
    private static func isKnownAssetSubdirectory(_ directory: URL) throws -> Bool {
        guard assetSubdirectoryNames.contains(directory.lastPathComponent.lowercased()) else { return false }
        return try hasUsableFiles(in: directory)
    }
    private static func containsModPayload(_ directory: URL) throws -> Bool {
        for entry in try ModFiles.walk(directory) {
            if isAsset(entry) { return true }
            if ModFiles.isDirectory(entry),
               assetSubdirectoryNames.contains(entry.lastPathComponent.lowercased()),
               try hasUsableFiles(in: entry) {
                return true
            }
        }
        return false
    }
    static func isStandaloneFullModDir(_ root: URL) -> Bool {
        let names = ModFiles.children(root).filter(ModFiles.isFile).map { $0.lastPathComponent.lowercased() }
        let hasAin = names.contains(where: { $0.hasSuffix(".ain") })
        let hasRibuluo = names.contains("rance10modcg.afa") && names.contains("rance10modflat.afa")
        let hasBfyy = names.contains(where: { $0.hasPrefix("rance10cgbfyy") && $0.hasSuffix(".afa") }) && names.contains("rance10flatbfyy.afa")
        let hasDaiSengoku = names.contains("daisengokuga.ald") || names.contains("daisengokugm.ald") || names.contains(where: { $0.hasSuffix("gm.ald") })
        return hasAin && (hasRibuluo || hasBfyy || hasDaiSengoku)
    }
    static func findModRootDir(_ staging: URL, isCnPatch: Bool = false) throws -> URL {
        var current = staging
        while true {
            let children = ModFiles.children(current)
            if children.contains(where: isAsset) { return current }
            let directories = children.filter {
                ModFiles.isDirectory($0) && !$0.lastPathComponent.hasPrefix(".") && $0.lastPathComponent != "__MACOSX"
            }
            if try directories.contains(where: { try isKnownAssetSubdirectory($0) }) {
                return current
            }
            if directories.count == 1 {
                current = directories[0]
            } else {
                let matching = try directories.filter { try containsModPayload($0) }
                if matching.count == 1 {
                    current = matching[0]
                } else if matching.count > 1 {
                    return current
                } else {
                    throw ModError.message(isCnPatch ? hubText("未找到有效的汉化补丁文件") : hubText("未找到有效的 MOD 文件"))
                }
            }
        }
    }
    static func isEvenicle2CnPatchJunkRelPath(_ relative: String) -> Bool {
        let name = relative.replacingOccurrences(of: "\\", with: "/").components(separatedBy: "/").last!.lowercased()
        return [".exe", ".dll", ".torrent"].contains(where: name.hasSuffix) || name == "staff.png" || (name.hasPrefix("请读我") && name.hasSuffix(".png"))
    }
    static func normalizeEvenicle2CnPatchStaging(_ staging: URL) throws {
        for mai in try ModFiles.walk(staging).filter({ ModFiles.isDirectory($0) && $0.lastPathComponent.lowercased() == "mai" }) {
            let children = ModFiles.children(mai)
            guard let sc = children.first(where: { ModFiles.isDirectory($0) && $0.lastPathComponent.lowercased() == "sc" }) else { continue }
            let scripts = ModFiles.children(sc).filter(ModFiles.isFile)
            guard scripts.contains(where: { ["ain", "ex"].contains($0.pathExtension.lowercased()) }) else { continue }
            for file in scripts { try ModFiles.replace(file, mai.deletingLastPathComponent().appendingPathComponent(file.lastPathComponent)) }
            for child in children where ModFiles.isDirectory(child) && ["sc", "enc", "org", "pic"].contains(child.lastPathComponent.lowercased()) && ModFiles.children(child).isEmpty { try ModFiles.files.removeItem(at: child) }
        }
    }
    private static func cachedChildren(_ directory: URL, cache: inout [String: [URL]]) -> [URL] {
        let key = directory.canonicalFileURL.path
        if let existing = cache[key] { return existing }
        let listed = ModFiles.children(directory)
        cache[key] = listed
        return listed
    }
    static func resolveCaseInsensitiveDest(_ root: URL, _ relative: String) throws -> URL {
        var cache: [String: [URL]] = [:]
        return try resolveCaseInsensitiveDest(root, relative, dirCache: &cache)
    }
    private static func resolveCaseInsensitiveDest(_ root: URL, _ relative: String, dirCache: inout [String: [URL]]) throws -> URL {
        let parts = relative.replacingOccurrences(of: "\\", with: "/").split(separator: "/")
        var current = root
        for (index, part) in parts.enumerated() {
            let name = String(part)
            let lowerName = name.lowercased()
            let isLast = index == parts.count - 1
            let candidates = cachedChildren(current, cache: &dirCache).filter { child in
                isLast
                    ? (ModFiles.isFile(child) && !child.lastPathComponent.hasSuffix(".vanilla.bak") && !child.lastPathComponent.hasSuffix(".vanilla.bak.tmp"))
                    : ModFiles.isDirectory(child)
            }.sorted { $0.lastPathComponent < $1.lastPathComponent }
            var matched = candidates.first { $0.lastPathComponent.lowercased() == lowerName }
            if matched == nil && name.unicodeScalars.contains(where: { $0.value >= 0x80 }) {
                let repairedLower = ArchiveExtractor.repairSjisAsGbkMojibake(name).lowercased()
                matched = candidates.first { child in
                    let childName = child.lastPathComponent
                    return childName.unicodeScalars.contains(where: { $0.value >= 0x80 }) &&
                        ArchiveExtractor.repairSjisAsGbkMojibake(childName).lowercased() == repairedLower
                }
            }
            current = matched ?? current.appendingPathComponent(name)
            _ = try ModFiles.checked(root, ModFiles.relative(current, to: root))
        }
        return current
    }
    private static func resolveEquivalentDestinations(_ root: URL, _ relative: String, dirCache: inout [String: [URL]]) throws -> [URL] {
        let parts = relative.replacingOccurrences(of: "\\", with: "/").split(separator: "/")
        var currentDirs = [root]
        var results: [URL] = []
        for (index, part) in parts.enumerated() {
            let name = String(part)
            let lowerName = name.lowercased()
            let hasNonAscii = name.unicodeScalars.contains(where: { $0.value >= 0x80 })
            let repairedLower = hasNonAscii ? ArchiveExtractor.repairSjisAsGbkMojibake(name).lowercased() : ""
            let isLast = index == parts.count - 1
            var nextURLs: [URL] = []
            var seenPaths: Set<String> = []
            for dir in currentDirs {
                let candidates = cachedChildren(dir, cache: &dirCache).filter { child in
                    isLast
                        ? (ModFiles.isFile(child) && !child.lastPathComponent.hasSuffix(".vanilla.bak") && !child.lastPathComponent.hasSuffix(".vanilla.bak.tmp"))
                        : ModFiles.isDirectory(child)
                }.sorted { $0.lastPathComponent < $1.lastPathComponent }
                let matches = candidates.filter { child in
                    let childName = child.lastPathComponent
                    if childName.lowercased() == lowerName { return true }
                    return hasNonAscii &&
                        childName.unicodeScalars.contains(where: { $0.value >= 0x80 }) &&
                        ArchiveExtractor.repairSjisAsGbkMojibake(childName).lowercased() == repairedLower
                }
                let fallback = dir.appendingPathComponent(name)
                let chosen: [URL]
                if matches.isEmpty {
                    chosen = [fallback]
                } else if matches.contains(where: { $0.lastPathComponent.lowercased() == lowerName }) {
                    chosen = matches
                } else {
                    chosen = matches + [fallback]
                }
                for url in chosen {
                    _ = try ModFiles.checked(root, ModFiles.relative(url, to: root))
                    if seenPaths.insert(url.canonicalFileURL.path).inserted {
                        nextURLs.append(url)
                    }
                }
            }
            if isLast {
                results = nextURLs
            } else {
                currentDirs = nextURLs
            }
        }
        return results
    }
    private static func pruneEmptyParentDirs(_ start: URL, stop: URL) throws {
        var current = start.canonicalFileURL
        let stop = stop.canonicalFileURL
        while current.path != stop.path && current.path.hasPrefix(stop.path + "/") && ModFiles.children(current).isEmpty {
            if !ModFiles.exists(current) { current.deleteLastPathComponent(); continue }
            try ModFiles.files.removeItem(at: current); current.deleteLastPathComponent()
        }
    }
    static func restoreVanilla(_ target: URL) throws {
        try InstalledModInfo.delete(target)
        for file in try ModFiles.walk(target).reversed() where ModFiles.isFile(file) && (file.lastPathComponent.hasSuffix(".vanilla.bak.tmp") || (file.lastPathComponent.hasPrefix(".mod_apply_") && file.lastPathComponent.hasSuffix(".tmp"))) { try ModFiles.files.removeItem(at: file) }
        let journal = target.appendingPathComponent(journalName)
        if ModFiles.exists(journal) {
            for line in try String(contentsOf: journal, encoding: .utf8).components(separatedBy: .newlines) {
                let relative = line.trimmingCharacters(in: .whitespacesAndNewlines).replacingOccurrences(of: "\\", with: "/")
                if relative.isEmpty || relative.hasPrefix("/") || relative.contains("..") { continue }
                guard let file = try? ModFiles.checked(target, relative) else { continue }
                if (!ModFiles.exists(file) || ModFiles.isFile(file)) && !ModFiles.isFile(file.appendingPathExtension("vanilla.bak")) {
                    try ModFiles.removeIfPresent(file); try pruneEmptyParentDirs(file.deletingLastPathComponent(), stop: target)
                }
            }
            try ModFiles.files.removeItem(at: journal)
        }
        let asra = target.appendingPathComponent("AsraTest.ini")
        if ModFiles.isFile(asra) && !ModFiles.isFile(asra.appendingPathExtension("vanilla.bak")) { try ModFiles.files.removeItem(at: asra) }
        for backup in try ModFiles.walk(target).reversed() where ModFiles.isFile(backup) {
            guard let original = originalURL(forVanillaBackup: backup) else { continue }
            try ModFiles.replace(backup, original)
        }
    }
    private static func isDaiSengokuModDir(_ root: URL) -> Bool {
        ModFiles.children(root).contains { child in
            guard ModFiles.isFile(child) else { return false }
            let name = child.lastPathComponent.lowercased()
            return name == "daisengoku.ain" || name == "daisengokuga.ald" || name == "daisengokugm.ald" ||
                name == "愴崙儔儞僗gm.ald" || name == "戦国ランスgm.ald" || name == "战国兰斯gm.ald" ||
                name == "sengokurancegm.ald" || name == "rance7gm.ald" || name == "alicecngm.ald"
        }
    }
    private static func remapModRelativePath(_ relative: String, isDaiSengokuMod: Bool) -> String {
        guard isDaiSengokuMod else { return relative }
        let normalized = relative.replacingOccurrences(of: "\\", with: "/")
        guard normalized.lowercased().hasPrefix("nspic/") else { return relative }
        return "NSPicDSR/" + String(normalized.dropFirst("nspic/".count))
    }
    @discardableResult
    static func applyModStaging(_ staging: URL, to target: URL, cleanReplace: Bool = true, isCnPatch: Bool = false, allowEvenicle2IncrementalDetect: Bool = false, checkCancelled: () throws -> Void = {}, onProgress: (Int, Int, String) -> Void = { _, _, _ in }, commit: (Bool) throws -> Void = { _ in }) throws -> Bool {
        try checkCancelled()
        if isCnPatch && ModGameDescriptor.classifyDirectory(target)?.id == "evenicle2" { try normalizeEvenicle2CnPatchStaging(staging) }
        let root = try findModRootDir(staging, isCnPatch: isCnPatch)
        let isDaiSengokuMod = isDaiSengokuModDir(root)
        var affected: Set<URL> = [target.appendingPathComponent(journalName), target.appendingPathComponent(journalName + ".tmp"), target.appendingPathComponent(nonVanillaBaselineName), target.appendingPathComponent(nonVanillaBaselineName + ".tmp"), target.appendingPathComponent(InstalledModInfo.metaFileName), target.appendingPathComponent("AsraTest.ini"), target.appendingPathComponent("AsraBound.ini")]
        var reserved: Set<URL> = [target.appendingPathComponent(journalName), target.appendingPathComponent(journalName + ".tmp"), target.appendingPathComponent(nonVanillaBaselineName), target.appendingPathComponent(nonVanillaBaselineName + ".tmp"), target.appendingPathComponent(InstalledModInfo.metaFileName)]
        let before = try ModFiles.walk(target)
        let directories = before.filter(ModFiles.isDirectory).map { $0.canonicalFileURL }
        let directoryPaths = Set(directories.map(\.path))
        let originalFiles = Set(before.filter(ModFiles.isFile).map { $0.canonicalFileURL.path })
        var preDirCache: [String: [URL]] = [:]
        for file in try ModFiles.walk(root) where ModFiles.isFile(file) {
            try checkCancelled()
            let rawRelative = try ModFiles.relative(file, to: root)
            if (rawRelative.hasPrefix(".") && !isAllowedHiddenLeaf(rawRelative)) || NativeGameImport.skip(rawRelative) { continue }
            let relative = remapModRelativePath(rawRelative, isDaiSengokuMod: isDaiSengokuMod)
            for destination in try resolveEquivalentDestinations(target, relative, dirCache: &preDirCache) {
                let artifacts = [destination.appendingPathExtension("vanilla.bak"), destination.appendingPathExtension("vanilla.bak.tmp"), destination.deletingLastPathComponent().appendingPathComponent(".mod_apply_" + destination.lastPathComponent + ".tmp")]
                affected.formUnion([destination] + artifacts)
                reserved.formUnion(artifacts)
            }
        }
        for file in reserved where ModFiles.exists(file) && !ModFiles.isFile(file) {
            throw ModError.message(hubText("MOD 备份或临时路径不是文件：%@", file.lastPathComponent))
        }
        if cleanReplace {
            for file in before where ModFiles.isFile(file) && (file.lastPathComponent.hasSuffix(".vanilla.bak.tmp") || (file.lastPathComponent.hasPrefix(".mod_apply_") && file.lastPathComponent.hasSuffix(".tmp"))) {
                affected.insert(file)
            }
            for file in before where ModFiles.isFile(file) {
                guard let original = originalURL(forVanillaBackup: file) else { continue }
                affected.insert(file)
                affected.insert(original)
            }
            let journal = target.appendingPathComponent(journalName)
            if ModFiles.isFile(journal) {
                for line in try String(contentsOf: journal, encoding: .utf8).components(separatedBy: .newlines) {
                    let relative = line.trimmingCharacters(in: .whitespacesAndNewlines)
                    if !relative.isEmpty, let checked = try? ModFiles.checked(target, relative) {
                        affected.insert(checked)
                    }
                }
            }
        }
        affected = Set(affected.map { $0.canonicalFileURL })
        let rollback = target.deletingLastPathComponent().appendingPathComponent(".mod_rollback_" + UUID().uuidString)
        try ModFiles.files.createDirectory(at: rollback, withIntermediateDirectories: true)
        var keepRollback = false
        defer { if !keepRollback { try? ModFiles.removeIfPresent(rollback) } }
        var saved: [URL: URL] = [:]
        for file in affected.sorted(by: { $0.path < $1.path }) where ModFiles.isFile(file) {
            try checkCancelled()
            let copy = rollback.appendingPathComponent(try ModFiles.relative(file, to: target))
            try ModFiles.files.createDirectory(at: copy.deletingLastPathComponent(), withIntermediateDirectories: true)
            try ModFiles.cloneOrCopy(file, to: copy)
            saved[file] = copy
        }
        do {
            let full = try applyStaging(staging, to: target, cleanReplace: cleanReplace, isCnPatch: isCnPatch, allowEvenicle2IncrementalDetect: allowEvenicle2IncrementalDetect, checkCancelled: checkCancelled, onProgress: onProgress)
            try commit(full)
            return full
        } catch {
            let failure = error
            do {
                for file in try ModFiles.walk(target) where ModFiles.isFile(file) && !originalFiles.contains(file.canonicalFileURL.path) {
                    try ModFiles.files.removeItem(at: file)
                }
                for directory in try ModFiles.walk(target).reversed() where ModFiles.isDirectory(directory) && !directoryPaths.contains(directory.canonicalFileURL.path) && ModFiles.children(directory).isEmpty {
                    try ModFiles.files.removeItem(at: directory)
                }
                for directory in directories where !ModFiles.exists(directory) {
                    try ModFiles.files.createDirectory(at: directory, withIntermediateDirectories: true)
                }
                for (file, copy) in saved {
                    try ModFiles.removeIfPresent(file)
                    try ModFiles.files.createDirectory(at: file.deletingLastPathComponent(), withIntermediateDirectories: true)
                    try ModFiles.replace(copy, file)
                }
            } catch {
                keepRollback = true
                throw ModError.message(hubText("安装失败，恢复文件保留在：%@", rollback.path))
            }
            throw failure
        }
    }

    private static func isRibuluoUidFile(_ url: URL, prefix: String) -> Bool {
        guard ModFiles.isFile(url),
              let attrs = try? ModFiles.files.attributesOfItem(atPath: url.path),
              let size = attrs[.size] as? NSNumber,
              size.intValue >= prefix.utf8.count,
              size.intValue <= 4096,
              let data = try? Data(contentsOf: url)
        else { return false }
        return data.starts(with: Data(prefix.utf8))
    }

    private static func applyStaging(_ staging: URL, to target: URL, cleanReplace: Bool, isCnPatch: Bool, allowEvenicle2IncrementalDetect: Bool, checkCancelled: () throws -> Void, onProgress: (Int, Int, String) -> Void) throws -> Bool {
        try checkCancelled()
        let evenicle2 = isCnPatch && ModGameDescriptor.classifyDirectory(target)?.id == "evenicle2"
        if evenicle2 { try normalizeEvenicle2CnPatchStaging(staging) }
        let root = try findModRootDir(staging, isCnPatch: isCnPatch)
        let full = isStandaloneFullModDir(root)
        let isDaiSengokuMod = isDaiSengokuModDir(root)
        let files = try ModFiles.walk(root).filter(ModFiles.isFile)
        let clean = evenicle2 && cleanReplace && allowEvenicle2IncrementalDetect ? files.contains(where: { $0.lastPathComponent.lowercased() == "evenicle2cg.afa" }) : cleanReplace
        let nonVanillaBaseline = !isCnPatch && detectInstalledMod(target) && !canRestoreVanilla(target)
        if nonVanillaBaseline {
            let storedGroup = InstalledModInfo.readOrInfer(target)?.group ?? ""
            let existingGroup = storedGroup.isEmpty ? ModCatalog.inferModGroup(directory: target) : storedGroup
            let incomingGroup = ModCatalog.inferModGroup(directory: root)
            if ModCatalog.groupsConflict(incomingGroup, existingGroup) {
                throw ModError.message(hubText("整合包无原版备份，无法原地切换其他 MOD 系列，请先安装原版游戏后再安装。"))
            }
            let baselineMarker = target.appendingPathComponent(nonVanillaBaselineName)
            if !ModFiles.isFile(baselineMarker) {
                try ModFiles.journal(["preinstalled-mod"], to: baselineMarker)
            }
        }
        var preservedUidFiles: [(String, Data)] = []
        if !isCnPatch && clean {
            for (name, prefix) in [("AsraTest.ini", "DKuid:"), ("AsraBound.ini", "bound:")] {
                let uidURL = target.appendingPathComponent(name)
                if isRibuluoUidFile(uidURL, prefix: prefix), let data = try? Data(contentsOf: uidURL) {
                    preservedUidFiles.append((name, data))
                }
            }
        }
        if clean && (detectInstalledMod(target) || canRestoreVanilla(target)) { try restoreVanilla(target) }
        let journal = target.appendingPathComponent(journalName)
        var added = ((try? String(contentsOf: journal, encoding: .utf8)) ?? "").components(separatedBy: .newlines).map { $0.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty && !$0.contains("..") }
        var addedNames = Set(added.map { $0.lowercased() })
        var persisted: [String]?
        func persist() throws {
            if persisted != added { try ModFiles.journal(added, to: journal); persisted = added }
        }
        let accepted = try files.compactMap { file -> (URL, String)? in
            let rawRelative = try ModFiles.relative(file, to: root)
            let relative = remapModRelativePath(rawRelative, isDaiSengokuMod: isDaiSengokuMod)
            if relative.isEmpty || (relative.hasPrefix(".") && !isAllowedHiddenLeaf(relative)) || relative.contains("..") || relative.hasSuffix(".vanilla.bak") || relative.hasSuffix(".vanilla.bak.tmp") || NativeGameImport.skip(rawRelative) || NativeGameImport.skip(relative) || (evenicle2 && isEvenicle2CnPatchJunkRelPath(relative)) { return nil }
            return (file, relative)
        }
        let targetPath = target.canonicalFileURL.path
        let targetPrefix = targetPath.hasSuffix("/") ? targetPath : targetPath + "/"
        var dirCache: [String: [URL]] = [:]
        var plannedDestByKey: [String: URL] = [:]
        var verifiedDirs: Set<String> = [targetPath]
        var resolvedAccepted: [(source: URL, destination: URL, resolved: String)] = []
        resolvedAccepted.reserveCapacity(accepted.count)
        do {
            for (source, relative) in accepted {
                try checkCancelled()
                let resolvedDest = try resolveCaseInsensitiveDest(target, relative, dirCache: &dirCache)
                let destination: URL
                if ModFiles.exists(resolvedDest) {
                    destination = resolvedDest
                } else {
                    let resolvedRel = try ModFiles.relative(resolvedDest, to: target)
                    let normKey = resolvedRel.lowercased()
                    let repairedKey: String? = resolvedRel.unicodeScalars.contains(where: { $0.value >= 0x80 })
                        ? ArchiveExtractor.repairSjisAsGbkMojibake(resolvedRel).lowercased()
                        : nil
                    if let existing = plannedDestByKey[normKey] {
                        destination = existing
                    } else if let repairedKey, let existing = plannedDestByKey[repairedKey] {
                        destination = existing
                    } else {
                        destination = resolvedDest
                        plannedDestByKey[normKey] = destination
                        if let repairedKey { plannedDestByKey[repairedKey] = destination }
                    }
                }
                guard !ModFiles.isDirectory(destination) else { throw ModError.message(hubText("MOD 目标路径不是文件：%@", relative)) }
                let parentDir = destination.deletingLastPathComponent()
                let parentKey = parentDir.canonicalFileURL.path
                if !verifiedDirs.contains(parentKey) {
                    if !ModFiles.exists(parentDir) {
                        try ModFiles.files.createDirectory(at: parentDir, withIntermediateDirectories: true)
                        var ancestor = parentDir.canonicalFileURL
                        while ancestor.path == targetPath || ancestor.path.hasPrefix(targetPrefix) {
                            dirCache.removeValue(forKey: ancestor.path)
                            if ancestor.path == targetPath { break }
                            let next = ancestor.deletingLastPathComponent().canonicalFileURL
                            if next.path == ancestor.path { break }
                            ancestor = next
                        }
                    }
                    verifiedDirs.insert(parentDir.canonicalFileURL.path)
                }
                let resolved = try ModFiles.relative(destination, to: target)
                if !ModFiles.exists(destination) && addedNames.insert(resolved.lowercased()).inserted { added.append(resolved) }
                resolvedAccepted.append((source: source, destination: destination, resolved: resolved))
            }
            if !added.isEmpty || ModFiles.exists(journal) { try persist() }
            let totalCount = resolvedAccepted.count
            var lastProgressTime = Date.distantPast.timeIntervalSinceReferenceDate
            for (idx, item) in resolvedAccepted.enumerated() {
                try checkCancelled()
                let source = item.source
                let destination = item.destination
                let resolved = item.resolved
                if ModFiles.exists(destination) && !addedNames.contains(resolved.lowercased()) {
                    let backup = destination.appendingPathExtension("vanilla.bak")
                    if !ModFiles.exists(backup) {
                        let temporary = destination.appendingPathExtension("vanilla.bak.tmp")
                        try ModFiles.removeIfPresent(temporary)
                        do { try ModFiles.cloneOrCopy(destination, to: temporary); try ModFiles.replace(temporary, backup) }
                        catch { try? ModFiles.removeIfPresent(temporary); throw error }
                    }
                }
                let temporary = destination.deletingLastPathComponent().appendingPathComponent(".mod_apply_" + destination.lastPathComponent + ".tmp")
                try ModFiles.removeIfPresent(temporary)
                try ModFiles.replace(source, temporary)
                try ModFiles.replace(temporary, destination)
                let now = Date().timeIntervalSinceReferenceDate
                if idx == totalCount - 1 || (now - lastProgressTime) >= 0.15 {
                    lastProgressTime = now
                    onProgress(idx + 1, totalCount, resolved)
                }
            }
            for (uidName, uidData) in preservedUidFiles {
                let incomingHasFile = resolvedAccepted.contains { $0.resolved.caseInsensitiveCompare(uidName) == .orderedSame }
                if !incomingHasFile {
                    let dst = target.appendingPathComponent(uidName)
                    if !ModFiles.exists(dst) {
                        let tmp = target.appendingPathComponent(".mod_apply_" + uidName + ".tmp")
                        try ModFiles.removeIfPresent(tmp)
                        try uidData.write(to: tmp, options: .atomic)
                        try ModFiles.replace(tmp, dst)
                    }
                }
            }
            if ModFiles.isFile(target.appendingPathComponent("Rance10.ain")) && !ModFiles.isFile(target.appendingPathComponent("AsraTest.ini.vanilla.bak")) && !added.contains("AsraTest.ini") { added.append("AsraTest.ini") }
        } catch {
            if !added.isEmpty || ModFiles.exists(journal) { try? persist() }
            throw error
        }
        if !added.isEmpty || ModFiles.exists(journal) { try persist() }
        return clean || full
    }
}

struct Rance10UidState: Equatable {
    var uid: String? = nil
    var boundUid: String? = nil
    var hasUidFile: Bool = false
    var hasBoundFile: Bool = false
    var isLaunchConfigConflict: Bool = false
    var isMalformedUidFile: Bool = false

    var isBoundLocally: Bool {
        guard let uid, let boundUid else { return false }
        return uid == boundUid
    }
}

enum Rance10UidError: LocalizedError {
    case invalidUid
    case launchConfigConflict

    var errorDescription: String? {
        switch self {
        case .invalidUid:
            return hubText("UID 格式无效：请输入 1–32 位纯数字（或 DKuid:数字）")
        case .launchConfigConflict:
            return hubText("AsraTest.ini 包含 System 4 启动配置，为防损坏未执行写入")
        }
    }
}

enum Rance10UidManager {
    static let uidFileName = "AsraTest.ini"
    static let boundFileName = "AsraBound.ini"
    private static let uidPrefix = "DKuid:"
    private static let boundPrefix = "bound:"
    private static let maxUidLength = 32
    private static let maxReadBytes = 64 * 1024

    static func normalizeUidInput(_ raw: String) -> String? {
        var trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if trimmed.lowercased().hasPrefix(uidPrefix.lowercased()) {
            trimmed = String(trimmed.dropFirst(uidPrefix.count)).trimmingCharacters(in: .whitespacesAndNewlines)
        }
        guard isValidDigits(trimmed) else { return nil }
        return trimmed
    }

    static func isLaunchConfigContent(_ content: String) -> Bool {
        let cleaned = stripBom(content)
        if cleaned.trimmingCharacters(in: .whitespacesAndNewlines).hasPrefix(uidPrefix) {
            return false
        }
        return matchesLaunchConfig(cleaned)
    }

    static func generateRandomUid(
        date: Date = Date(),
        calendar: Calendar = .current,
        randomDigits: [Int]? = nil
    ) -> String {
        let d0 = max(0, min(9, randomDigits?.first ?? Int.random(in: 0...9)))
        let d2 = max(0, min(9, (randomDigits?.count ?? 0) > 1 ? randomDigits![1] : Int.random(in: 0...9)))
        let d11 = max(0, min(9, (randomDigits?.count ?? 0) > 2 ? randomDigits![2] : Int.random(in: 0...9)))
        let comps = calendar.dateComponents([.month, .day, .hour], from: date)
        let month = (comps.month ?? 1) + 10
        let day = (comps.day ?? 1) + 10
        let hour = (comps.hour ?? 0) + 10
        return String(format: "%d0%d49%02d%02d%02d%d", d0, d2, month, day, hour, d11)
    }

    static func readState(in directory: URL) -> Rance10UidState {
        guard ModFiles.isDirectory(directory) else { return Rance10UidState() }
        let uidFile = resolveFile(in: directory, canonicalName: uidFileName)
        let boundFile = resolveFile(in: directory, canonicalName: boundFileName)
        let hasUidFile = ModFiles.isFile(uidFile)
        let hasBoundFile = ModFiles.isFile(boundFile)

        var uid: String? = nil
        var isLaunchConfigConflict = false
        var isMalformedUidFile = false

        if hasUidFile {
            if let content = readSmallText(uidFile) {
                let cleaned = stripBom(content)
                let firstLine = firstLineTrimmed(cleaned)
                if firstLine.hasPrefix(uidPrefix) {
                    let candidate = String(firstLine.dropFirst(uidPrefix.count)).trimmingCharacters(in: .whitespaces)
                    if isValidDigits(candidate) {
                        uid = candidate
                    } else {
                        isMalformedUidFile = true
                    }
                } else if matchesLaunchConfig(cleaned) {
                    isLaunchConfigConflict = true
                } else {
                    isMalformedUidFile = true
                }
            } else {
                isMalformedUidFile = true
            }
        }

        var boundUid: String? = nil
        if hasBoundFile, let content = readSmallText(boundFile) {
            let firstLine = firstLineTrimmed(stripBom(content))
            if firstLine.hasPrefix(boundPrefix) {
                let candidate = String(firstLine.dropFirst(boundPrefix.count)).trimmingCharacters(in: .whitespaces)
                if isValidDigits(candidate) {
                    boundUid = candidate
                }
            }
        }

        return Rance10UidState(
            uid: uid,
            boundUid: boundUid,
            hasUidFile: hasUidFile,
            hasBoundFile: hasBoundFile,
            isLaunchConfigConflict: isLaunchConfigConflict,
            isMalformedUidFile: isMalformedUidFile
        )
    }

    @discardableResult
    static func writeUid(_ rawInput: String, in directory: URL) throws -> Rance10UidState {
        guard let uid = normalizeUidInput(rawInput) else {
            throw Rance10UidError.invalidUid
        }
        let current = readState(in: directory)
        if current.isLaunchConfigConflict {
            throw Rance10UidError.launchConfigConflict
        }
        let uidFile = resolveFile(in: directory, canonicalName: uidFileName)
        let data = Data((uidPrefix + uid).utf8)
        try data.write(to: uidFile, options: .atomic)
        let boundFile = resolveFile(in: directory, canonicalName: boundFileName)
        if ModFiles.isFile(boundFile) && current.boundUid != uid {
            try? ModFiles.files.removeItem(at: boundFile)
        }
        return readState(in: directory)
    }

    @discardableResult
    static func generateAndWriteUid(
        in directory: URL,
        date: Date = Date(),
        calendar: Calendar = .current,
        randomDigits: [Int]? = nil
    ) throws -> Rance10UidState {
        let uid = generateRandomUid(date: date, calendar: calendar, randomDigits: randomDigits)
        return try writeUid(uid, in: directory)
    }

    @discardableResult
    static func clearBoundCache(in directory: URL) throws -> Rance10UidState {
        let boundFile = resolveFile(in: directory, canonicalName: boundFileName)
        if ModFiles.isFile(boundFile) {
            try ModFiles.files.removeItem(at: boundFile)
        }
        return readState(in: directory)
    }

    @discardableResult
    static func clearUid(in directory: URL) throws -> Rance10UidState {
        let current = readState(in: directory)
        if current.isLaunchConfigConflict {
            throw Rance10UidError.launchConfigConflict
        }
        let uidFile = resolveFile(in: directory, canonicalName: uidFileName)
        if ModFiles.isFile(uidFile) {
            try ModFiles.files.removeItem(at: uidFile)
        }
        let boundFile = resolveFile(in: directory, canonicalName: boundFileName)
        if ModFiles.isFile(boundFile) {
            try ModFiles.files.removeItem(at: boundFile)
        }
        return readState(in: directory)
    }

    private static func resolveFile(in directory: URL, canonicalName: String) -> URL {
        let exact = directory.appendingPathComponent(canonicalName)
        if ModFiles.exists(exact) { return exact }
        if let match = ModFiles.children(directory).first(where: {
            ModFiles.isFile($0) && $0.lastPathComponent.caseInsensitiveCompare(canonicalName) == .orderedSame
        }) {
            return match
        }
        return exact
    }

    private static func stripBom(_ text: String) -> String {
        text.hasPrefix("\u{FEFF}") ? String(text.dropFirst()) : text
    }

    private static func firstLineTrimmed(_ text: String) -> String {
        let trimmedStart = text.drop(while: { $0.isWhitespace || $0.isNewline })
        let line = trimmedStart.prefix(while: { $0 != "\r" && $0 != "\n" })
        return String(line).trimmingCharacters(in: .whitespaces)
    }

    private static func isValidDigits(_ value: String) -> Bool {
        guard !value.isEmpty && value.count <= maxUidLength else { return false }
        return value.unicodeScalars.allSatisfy { $0.value >= 48 && $0.value <= 57 }
    }

    private static func matchesLaunchConfig(_ text: String) -> Bool {
        for rawLine in text.components(separatedBy: .newlines) {
            let line = rawLine.trimmingCharacters(in: .whitespacesAndNewlines)
            if line.count >= 9 && line.prefix(8).caseInsensitiveCompare("CodeName") == .orderedSame {
                let rest = line.dropFirst(8).trimmingCharacters(in: .whitespaces)
                if rest.hasPrefix("=") { return true }
            }
        }
        return false
    }

    private static func readSmallText(_ url: URL) -> String? {
        guard let attrs = try? ModFiles.files.attributesOfItem(atPath: url.path),
              let size = attrs[.size] as? NSNumber,
              size.intValue >= 0 && size.intValue <= maxReadBytes,
              let data = try? Data(contentsOf: url)
        else { return nil }
        return String(data: data, encoding: .utf8) ?? String(data: data, encoding: .isoLatin1)
    }
}
