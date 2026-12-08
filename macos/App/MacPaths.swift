import Foundation
enum MacPaths {
    static func saveComponents(name: String, root: URL) -> [String] {
        if FileManager.default.fileExists(atPath: root.appendingPathComponent("Saves/" + name).path) { return ["Saves", name] }
        for engine in ["system3", "xsystem35", "xsystem4"] {
            let parts = [engine, "saves", name]
            if FileManager.default.fileExists(atPath: root.appendingPathComponent(parts.joined(separator: "/")).path) { return parts }
        }
        return ["Saves", name]
    }

    static func saveComponents(for localDirectory: URL?, name: String, root: URL) -> [String] {
        if let localDirectory {
            let rootParts = root.standardizedFileURL.resolvingSymlinksInPath().pathComponents
            let dirParts = localDirectory.standardizedFileURL.resolvingSymlinksInPath().pathComponents
            if dirParts.count > rootParts.count && dirParts.starts(with: rootParts) {
                return Array(dirParts.dropFirst(rootParts.count))
            }
        }
        return saveComponents(name: name, root: root)
    }

    static func saves(game: Game, name: String) -> URL {
        let parent = game.url.deletingLastPathComponent()
        if parent.lastPathComponent == "games" && ["system3", "xsystem35", "xsystem4"].contains(parent.deletingLastPathComponent().lastPathComponent) {
            return parent.deletingLastPathComponent().appendingPathComponent("saves").appendingPathComponent(name)
        }
        return root.appendingPathComponent("Saves").appendingPathComponent(name)
    }

    static var root: URL { ProcessInfo.processInfo.environment["ALICEHUB_TEST_DATA_DIR"].map { URL(fileURLWithPath: $0) } ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("AliceHub") }

    /// App-private cache directory (never the shared ~/Library/Caches directory on non-sandboxed macOS).
    static var caches: URL { root.appendingPathComponent("Caches", isDirectory: true) }
}
