import AppKit
import CryptoKit
import Darwin
import Foundation

// Give every game its own process/bundle identity, without duplicating its game data.
enum MacGameBundle {
    private static let stampVersion = 1

    private struct FileStamp: Codable, Equatable {
        let path: String
        let size: Int64
        let mtimeSec: Int64
        let mtimeNsec: Int64
    }

    private struct BundleStamp: Codable, Equatable {
        let version: Int
        let engine: FileStamp
        let displayTitle: String
        let artwork: FileStamp?
        let fallbackText: String
    }

    private static func fileStamp(at url: URL) -> FileStamp? {
        var st = stat()
        guard fstatat(AT_FDCWD, url.path, &st, 0) == 0, (st.st_mode & S_IFMT) == S_IFREG else {
            return nil
        }
        return FileStamp(
            path: url.standardizedFileURL.path,
            size: Int64(st.st_size),
            mtimeSec: Int64(st.st_mtimespec.tv_sec),
            mtimeNsec: Int64(st.st_mtimespec.tv_nsec)
        )
    }

    private static func renderIconData(key: String, artworkURL: URL?, fallbackText: String) -> Data? {
        guard let rep = NSBitmapImageRep(
            bitmapDataPlanes: nil,
            pixelsWide: 512,
            pixelsHigh: 512,
            bitsPerSample: 8,
            samplesPerPixel: 4,
            hasAlpha: true,
            isPlanar: false,
            colorSpaceName: .deviceRGB,
            bytesPerRow: 0,
            bitsPerPixel: 0
        ), let context = NSGraphicsContext(bitmapImageRep: rep) else {
            return nil
        }
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current = context
        defer { NSGraphicsContext.restoreGraphicsState() }

        NSColor(
            calibratedHue: CGFloat(Int(key.prefix(2), radix: 16) ?? 0) / 255,
            saturation: 0.55,
            brightness: 0.7,
            alpha: 1
        ).setFill()
        NSBezierPath(roundedRect: NSRect(x: 16, y: 16, width: 480, height: 480), xRadius: 90, yRadius: 90).fill()
        if let artworkURL, let artwork = NSImage(contentsOf: artworkURL) {
            artwork.draw(in: NSRect(x: 36, y: 36, width: 440, height: 440))
        } else {
            (fallbackText as NSString).draw(
                at: NSPoint(x: 90, y: 165),
                withAttributes: [.font: NSFont.boldSystemFont(ofSize: 150), .foregroundColor: NSColor.white]
            )
        }
        guard let png = rep.representation(using: .png, properties: [:]) else {
            return nil
        }
        func integer(_ n: Int) -> Data {
            var value = UInt32(n).bigEndian
            return withUnsafeBytes(of: &value) { Data($0) }
        }
        var icon = Data("icns".utf8)
        icon.append(integer(png.count + 16))
        icon.append(Data("ic09".utf8))
        icon.append(integer(png.count + 8))
        icon.append(png)
        return icon
    }

    private static func prepareStaging(
        engine: URL,
        gameURL: URL,
        artworkKey: String?,
        title: String,
        root: URL,
        resources: URL
    ) throws -> URL {
        let key = SHA256.hash(data: Data(gameURL.resolvingSymlinksInPath().path.utf8)).prefix(12).map { String(format: "%02x", $0) }.joined()
        let displayTitle = title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? gameURL.lastPathComponent : title
        // Use fixed ASCII names on disk so untrusted titles (".", "..", "", >251 UTF-8 bytes)
        // can never traverse out of Contents/MacOS or fail with ENAMETOOLONG.
        let safeBundleName = "Game-\(key)"
        let safeExecutableName = "Game"
        let bundleParent = root.appendingPathComponent("Runtime.noindex/\(key)")
        let bundle = bundleParent.appendingPathComponent("\(safeBundleName).app")
        let contents = bundle.appendingPathComponent("Contents")
        let executable = contents.appendingPathComponent("MacOS/\(safeExecutableName)")
        let assets = contents.appendingPathComponent("Resources")
        let infoPlistURL = contents.appendingPathComponent("Info.plist")
        let iconURL = assets.appendingPathComponent("Game.icns")
        let stampURL = bundleParent.appendingPathComponent(".bundle-stamp.json")
        let files = FileManager.default

        try files.createDirectory(at: executable.deletingLastPathComponent(), withIntermediateDirectories: true)
        try files.createDirectory(at: assets, withIntermediateDirectories: true)

        let existingStamp: BundleStamp? = (try? Data(contentsOf: stampURL))
            .flatMap { try? JSONDecoder().decode(BundleStamp.self, from: $0) }
        let engineStamp = fileStamp(at: engine)
        let artworkURL = artworkKey.flatMap { artKey in
            ["webp", "png"]
                .map { resources.appendingPathComponent("drawable-nodpi/ic_game_\(artKey).\($0)") }
                .first { files.fileExists(atPath: $0.path) }
        }
        let artworkStamp = artworkURL.flatMap(fileStamp(at:))
        let fallbackText = String(title.prefix(1)) + String(title.suffix(1))

        let currentExeStamp = fileStamp(at: executable)
        let engineMatches = engineStamp != nil
            && existingStamp?.version == stampVersion
            && existingStamp?.engine == engineStamp
            && files.isExecutableFile(atPath: executable.path)
            && currentExeStamp?.size == engineStamp?.size

        var changed = false
        if !engineMatches {
            let tempExe = executable.deletingLastPathComponent().appendingPathComponent(".\(safeExecutableName)-\(UUID().uuidString).tmp")
            defer { try? files.removeItem(at: tempExe) }
            try files.copyItem(at: engine, to: tempExe)
            if files.fileExists(atPath: executable.path) {
                _ = try files.replaceItemAt(executable, withItemAt: tempExe)
            } else {
                try files.moveItem(at: tempExe, to: executable)
            }
            changed = true
        }

        let infoMatches = existingStamp?.version == stampVersion
            && existingStamp?.displayTitle == displayTitle
            && files.fileExists(atPath: infoPlistURL.path)
        if !infoMatches {
            let info: [String: Any] = [
                "CFBundleName": displayTitle,
                "CFBundleDisplayName": displayTitle,
                "CFBundleIdentifier": "io.github.alicehub.game." + key,
                "CFBundleExecutable": safeExecutableName,
                "CFBundlePackageType": "APPL",
                "CFBundleIconFile": "Game.icns",
                "LSUIElement": true,
                "NSHighResolutionCapable": true,
                "LSMinimumSystemVersion": "13.0",
            ]
            try PropertyListSerialization.data(fromPropertyList: info, format: .xml, options: 0).write(to: infoPlistURL, options: .atomic)
            changed = true
        }

        let iconMatches = existingStamp?.version == stampVersion
            && existingStamp?.artwork == artworkStamp
            && (artworkStamp != nil || existingStamp?.fallbackText == fallbackText)
            && files.fileExists(atPath: iconURL.path)
        if !iconMatches {
            if let icon = renderIconData(key: key, artworkURL: artworkURL, fallbackText: fallbackText) {
                try icon.write(to: iconURL, options: .atomic)
                changed = true
            }
        }

        if let engineStamp, changed || existingStamp == nil {
            let updatedStamp = BundleStamp(
                version: stampVersion,
                engine: engineStamp,
                displayTitle: displayTitle,
                artwork: artworkStamp,
                fallbackText: fallbackText
            )
            if let encoded = try? JSONEncoder().encode(updatedStamp) {
                try? encoded.write(to: stampURL, options: .atomic)
            }
        }
        return executable
    }

    static func prepare(engine: URL, game: Game, title: String, root: URL, resources: URL) throws -> URL {
        try prepareStaging(
            engine: engine,
            gameURL: game.url,
            artworkKey: game.artworkKey,
            title: title,
            root: root,
            resources: resources
        )
    }

    /// Stages the per-game runtime bundle off `@MainActor` so launching does not hitch the UI.
    static func prepareAsync(engine: URL, game: Game, title: String, root: URL, resources: URL) async throws -> URL {
        let gameURL = game.url
        let artworkKey = game.artworkKey
        return try await Task.detached(priority: .userInitiated) {
            try prepareStaging(
                engine: engine,
                gameURL: gameURL,
                artworkKey: artworkKey,
                title: title,
                root: root,
                resources: resources
            )
        }.value
    }
}
