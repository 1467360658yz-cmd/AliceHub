import AppKit
import CryptoKit

// Give every game its own process/bundle identity, without duplicating its game data.
enum MacGameBundle {
    static func prepare(engine: URL, game: Game, title: String, root: URL, resources: URL) throws -> URL {
        let key = SHA256.hash(data: Data(game.url.resolvingSymlinksInPath().path.utf8)).prefix(12).map { String(format: "%02x", $0) }.joined()
        let displayTitle = title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? game.url.lastPathComponent : title
        // Use fixed ASCII names on disk so untrusted titles (".", "..", "", >251 UTF-8 bytes)
        // can never traverse out of Contents/MacOS or fail with ENAMETOOLONG.
        let safeBundleName = "Game-\(key)"
        let safeExecutableName = "Game"
        let bundle = root.appendingPathComponent("Runtime.noindex/\(key)/\(safeBundleName).app")
        let contents = bundle.appendingPathComponent("Contents")
        let executable = contents.appendingPathComponent("MacOS/\(safeExecutableName)")
        let assets = contents.appendingPathComponent("Resources")
        let files = FileManager.default
        try files.createDirectory(at: executable.deletingLastPathComponent(), withIntermediateDirectories: true)
        try files.createDirectory(at: assets, withIntermediateDirectories: true)
        if files.fileExists(atPath: executable.path) { try files.removeItem(at: executable) }
        try files.copyItem(at: engine, to: executable)
        let info: [String: Any] = ["CFBundleName": displayTitle, "CFBundleDisplayName": displayTitle,
            "CFBundleIdentifier": "io.github.tomorrowx6.alicehub.game." + key,
            "CFBundleExecutable": safeExecutableName, "CFBundlePackageType": "APPL", "CFBundleIconFile": "Game.icns",
            "LSUIElement": true, "NSHighResolutionCapable": true, "LSMinimumSystemVersion": "13.0"]
        try PropertyListSerialization.data(fromPropertyList: info, format: .xml, options: 0).write(to: contents.appendingPathComponent("Info.plist"), options: .atomic)
        let image = NSImage(size: NSSize(width: 512, height: 512))
        image.lockFocus()
        NSColor(calibratedHue: CGFloat(Int(key.prefix(2), radix: 16) ?? 0) / 255, saturation: 0.55, brightness: 0.7, alpha: 1).setFill(); NSBezierPath(roundedRect: NSRect(x: 16, y: 16, width: 480, height: 480), xRadius: 90, yRadius: 90).fill()
        let artwork = game.artworkKey.flatMap { key in ["webp", "png"].compactMap { NSImage(contentsOf: resources.appendingPathComponent("drawable-nodpi/ic_game_\(key).\($0)")) }.first }
        if let artwork { artwork.draw(in: NSRect(x: 36, y: 36, width: 440, height: 440)) }
        else { ((String(title.prefix(1)) + String(title.suffix(1))) as NSString).draw(at: NSPoint(x: 90, y: 165), withAttributes: [.font: NSFont.boldSystemFont(ofSize: 150), .foregroundColor: NSColor.white]) }
        image.unlockFocus()
        if let tiff = image.tiffRepresentation, let bitmap = NSBitmapImageRep(data: tiff), let png = bitmap.representation(using: .png, properties: [:]) {
            func integer(_ n: Int) -> Data { var value = UInt32(n).bigEndian; return withUnsafeBytes(of: &value) { Data($0) } }
            var icon = Data("icns".utf8); icon.append(integer(png.count + 16)); icon.append(Data("ic09".utf8)); icon.append(integer(png.count + 8)); icon.append(png)
            try icon.write(to: assets.appendingPathComponent("Game.icns"), options: .atomic)
        }
        return executable
    }
}
