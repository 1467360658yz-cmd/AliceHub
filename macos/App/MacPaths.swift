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

    static func saves(game: Game, name: String) -> URL {
        let parent = game.url.deletingLastPathComponent()
        if parent.lastPathComponent == "games" && ["system3", "xsystem35", "xsystem4"].contains(parent.deletingLastPathComponent().lastPathComponent) {
            return parent.deletingLastPathComponent().appendingPathComponent("saves").appendingPathComponent(name)
        }
        return root.appendingPathComponent("Saves").appendingPathComponent(name)
    }
    static var root: URL { ProcessInfo.processInfo.environment["ALICEHUB_TEST_DATA_DIR"].map { URL(fileURLWithPath: $0) } ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("AliceHub") }
}
