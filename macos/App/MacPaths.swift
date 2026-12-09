import CryptoKit
import Foundation
enum MacPaths {
    static func identity(_ url: URL) -> String {
        let resolved = url.resolvingSymlinksInPath().standardizedFileURL
        var ancestor = resolved
        while !FileManager.default.fileExists(atPath: ancestor.path), ancestor.path != "/" { ancestor.deleteLastPathComponent() }
        let sensitive = (try? ancestor.resourceValues(forKeys: [.volumeSupportsCaseSensitiveNamesKey]).volumeSupportsCaseSensitiveNames) ?? true
        let path = resolved.path.precomposedStringWithCanonicalMapping
        return sensitive ? path : path.lowercased()
    }


    struct SaveLocation {
        let syncName: String
        let directory: URL
    }

    struct BackupSaveLocation {
        let archiveKey: String
        let syncName: String
        let relativeComponents: [String]
        let directory: URL
    }

    private static let legacyEngines = ["system3", "xsystem35", "xsystem4"]

    private static func canonical(_ url: URL) -> URL {
        let fm = FileManager.default
        var ancestor = url
        var suffix: [String] = []
        while !fm.fileExists(atPath: ancestor.path), ancestor.path != "/" {
            suffix.append(ancestor.lastPathComponent)
            ancestor.deleteLastPathComponent()
        }
        return suffix.reversed().reduce(ancestor.resolvingSymlinksInPath().standardizedFileURL) {
            $0.appendingPathComponent($1)
        }
    }

    static func scopedKey(game: String, components: [String]) -> String {
        if components == ["Saves", game] {
            return game
        }
        let digest = SHA256.hash(data: Data(components.joined(separator: "/").utf8))
            .prefix(8).map { String(format: "%02x", $0) }.joined()
        return "\(game)--\(digest)"
    }

    static func saveComponents(name: String, root: URL) -> [String] {
        if FileManager.default.fileExists(atPath: root.appendingPathComponent("Saves/" + name).path) { return ["Saves", name] }
        for engine in legacyEngines {
            let parts = [engine, "saves", name]
            if FileManager.default.fileExists(atPath: root.appendingPathComponent(parts.joined(separator: "/")).path) { return parts }
        }
        return ["Saves", name]
    }

    static func saveComponents(for localDirectory: URL?, name: String, root: URL) -> [String] {
        if let localDirectory {
            let rootParts = canonical(root).pathComponents
            let dirParts = canonical(localDirectory).pathComponents
            if dirParts.count > rootParts.count && dirParts.starts(with: rootParts) {
                return Array(dirParts.dropFirst(rootParts.count))
            }
        }
        return saveComponents(name: name, root: root)
    }

    static func saveSyncName(game: Game, name: String, bootEntry: String = "") -> String {
        if game.engine == .system4,
           let customHash = GameLibrary.legacySystem4CustomSaveHash(for: game.url, bootEntry: bootEntry) {
            return "\(game.name)__\(customHash)"
        }
        return name
    }

    static func saves(game: Game, name: String, bootEntry: String = "", root: URL? = nil) -> URL {
        let baseRoot = root ?? self.root
        let parent = game.url.standardizedFileURL.deletingLastPathComponent()
        let engineDir = parent.deletingLastPathComponent()
        if parent.lastPathComponent == "games" && legacyEngines.contains(engineDir.lastPathComponent) {
            let savesRoot = engineDir.appendingPathComponent("saves")
            if game.engine == .system4,
               let customHash = GameLibrary.legacySystem4CustomSaveHash(for: game.url, bootEntry: bootEntry) {
                return savesRoot
                    .appendingPathComponent(".launch-entries")
                    .appendingPathComponent(game.name)
                    .appendingPathComponent(customHash)
            }
            return savesRoot.appendingPathComponent(name)
        }
        return baseRoot.appendingPathComponent("Saves").appendingPathComponent(name)
    }

    private static func isRealDirectory(_ url: URL) -> Bool {
        guard let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]) else { return false }
        return values.isDirectory == true && values.isSymbolicLink != true
    }

    private static func hasNonHiddenFiles(in directory: URL) -> Bool {
        let fm = FileManager.default
        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey]
        guard let children = try? fm.contentsOfDirectory(at: directory, includingPropertiesForKeys: keys) else { return false }
        for child in children {
            let name = child.lastPathComponent
            guard !name.hasPrefix("."), name != "__MACOSX" else { continue }
            guard let values = try? child.resourceValues(forKeys: Set(keys)),
                  values.isSymbolicLink != true else { continue }
            if values.isDirectory == true {
                if hasNonHiddenFiles(in: child) { return true }
            } else {
                return true
            }
        }
        return false
    }

    /// Enumerates all populated local save directories across both modern `Saves/` and legacy
    /// `<engine>/saves/` (including `xsystem4/saves/.launch-entries/<game>/<hash>`).
    /// Duplicate save names resolve deterministically in favor of modern `Saves/` first, then
    /// legacy engines in order; empty directories never shadow populated ones.
    static func allSaveLocations(root: URL) -> [SaveLocation] {
        let fm = FileManager.default
        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey]
        var locations: [SaveLocation] = []
        var claimed: Set<String> = []

        func nonHiddenSubdirs(of base: URL) -> [URL] {
            guard isRealDirectory(base),
                  let items = try? fm.contentsOfDirectory(at: base, includingPropertiesForKeys: keys) else { return [] }
            return items
                .filter { !$0.lastPathComponent.hasPrefix(".") && $0.lastPathComponent != "__MACOSX" && isRealDirectory($0) }
                .sorted { $0.lastPathComponent < $1.lastPathComponent }
        }

        func record(syncName: String, directory: URL) {
            let key = syncName.lowercased()
            guard !claimed.contains(key), hasNonHiddenFiles(in: directory) else { return }
            claimed.insert(key)
            locations.append(SaveLocation(syncName: syncName, directory: directory))
        }

        for dir in nonHiddenSubdirs(of: root.appendingPathComponent("Saves")) {
            record(syncName: dir.lastPathComponent, directory: dir)
        }
        for engine in legacyEngines {
            let savesRoot = root.appendingPathComponent(engine).appendingPathComponent("saves")
            for dir in nonHiddenSubdirs(of: savesRoot) {
                record(syncName: dir.lastPathComponent, directory: dir)
            }
            if engine == "xsystem4" {
                let launchEntries = savesRoot.appendingPathComponent(".launch-entries")
                for gameDir in nonHiddenSubdirs(of: launchEntries) {
                    for hashDir in nonHiddenSubdirs(of: gameDir) {
                        record(syncName: "\(gameDir.lastPathComponent)__\(hashDir.lastPathComponent)", directory: hashDir)
                    }
                }
            }
        }
        return locations
    }

    private static func isSafeSegment(_ segment: String) -> Bool {
        !segment.isEmpty && segment != "." && segment != ".." &&
            !segment.hasPrefix(".") && segment != "__MACOSX" &&
            !segment.contains("/") && !segment.contains("\\") && !segment.contains("\0")
    }

    static func validateBackupRelativeComponents(_ parts: [String]) -> [String]? {
        if parts.count == 2, parts[0] == "Saves", isSafeSegment(parts[1]) {
            return parts
        }
        if parts.count == 3, legacyEngines.contains(parts[0]), parts[1] == "saves", isSafeSegment(parts[2]) {
            return parts
        }
        if parts.count == 5, parts[0] == "xsystem4", parts[1] == "saves", parts[2] == ".launch-entries",
           isSafeSegment(parts[3]), parts[4].count == 16,
           parts[4].utf8.allSatisfy({ ($0 >= 48 && $0 <= 57) || ($0 >= 97 && $0 <= 102) }) {
            return parts
        }
        return nil
    }

    /// Enumerates every populated local save directory across modern `Saves/` and all legacy
    /// `<engine>/saves/` roots (including `xsystem4/saves/.launch-entries/<game>/<hash>`) without
    /// dropping same-named installations. Each location gets a unique archive top-level key and
    /// its validated relative path components for lossless restore.
    static func allBackupSaveLocations(root: URL) -> [BackupSaveLocation] {
        let fm = FileManager.default
        let keys: [URLResourceKey] = [.isDirectoryKey, .isSymbolicLinkKey]
        var locations: [BackupSaveLocation] = []
        var usedKeys: Set<String> = []

        func nonHiddenSubdirs(of base: URL) -> [URL] {
            guard isRealDirectory(base),
                  let items = try? fm.contentsOfDirectory(at: base, includingPropertiesForKeys: keys) else { return [] }
            return items
                .filter { !$0.lastPathComponent.hasPrefix(".") && $0.lastPathComponent != "__MACOSX" && isRealDirectory($0) }
                .sorted { $0.lastPathComponent < $1.lastPathComponent }
        }

        func uniqueArchiveKey(preferred: String, fallback: String) -> String {
            if usedKeys.insert(preferred.lowercased()).inserted { return preferred }
            if usedKeys.insert(fallback.lowercased()).inserted { return fallback }
            var index = 2
            while !usedKeys.insert("\(fallback)_\(index)".lowercased()).inserted { index += 1 }
            return "\(fallback)_\(index)"
        }

        for dir in nonHiddenSubdirs(of: root.appendingPathComponent("Saves")) {
            guard hasNonHiddenFiles(in: dir) else { continue }
            let name = dir.lastPathComponent
            let key = uniqueArchiveKey(preferred: name, fallback: "\(name)__modern")
            locations.append(BackupSaveLocation(archiveKey: key, syncName: name, relativeComponents: ["Saves", name], directory: dir))
        }
        for engine in legacyEngines {
            let savesRoot = root.appendingPathComponent(engine).appendingPathComponent("saves")
            for dir in nonHiddenSubdirs(of: savesRoot) {
                guard hasNonHiddenFiles(in: dir) else { continue }
                let name = dir.lastPathComponent
                let key = uniqueArchiveKey(preferred: name, fallback: "\(name)__legacy_\(engine)")
                locations.append(BackupSaveLocation(archiveKey: key, syncName: name, relativeComponents: [engine, "saves", name], directory: dir))
            }
            if engine == "xsystem4" {
                let launchEntries = savesRoot.appendingPathComponent(".launch-entries")
                for gameDir in nonHiddenSubdirs(of: launchEntries) {
                    for hashDir in nonHiddenSubdirs(of: gameDir) {
                        guard hasNonHiddenFiles(in: hashDir) else { continue }
                        let syncName = "\(gameDir.lastPathComponent)__\(hashDir.lastPathComponent)"
                        let key = uniqueArchiveKey(preferred: syncName, fallback: "\(syncName)__legacy_xsystem4")
                        locations.append(BackupSaveLocation(
                            archiveKey: key,
                            syncName: syncName,
                            relativeComponents: ["xsystem4", "saves", ".launch-entries", gameDir.lastPathComponent, hashDir.lastPathComponent],
                            directory: hashDir
                        ))
                    }
                }
            }
        }
        return locations
    }

    static var root: URL { ProcessInfo.processInfo.environment["ALICEHUB_TEST_DATA_DIR"].map { URL(fileURLWithPath: $0) } ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("AliceHub") }

    /// App-private cache directory (never the shared ~/Library/Caches directory on non-sandboxed macOS).
    static var caches: URL { root.appendingPathComponent("Caches", isDirectory: true) }
}
