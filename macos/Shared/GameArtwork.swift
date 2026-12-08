// Adapted from ios/App/GameArtwork.swift by macos/Scripts/port-pages.py
import SwiftUI
import AppKit

private enum GameArtworkStore {
    private static let imageCache: NSCache<NSString, NSImage> = {
        let cache = NSCache<NSString, NSImage>()
        cache.countLimit = 256
        cache.totalCostLimit = 32 * 1024 * 1024
        return cache
    }()

    private static let missingLock = NSLock()
    private static var missingBundledKeys: Set<String> = []

    static func clearCache() {
        imageCache.removeAllObjects()
        missingLock.lock()
        missingBundledKeys.removeAll()
        missingLock.unlock()
        GameExecutableIcon.clearCache()
    }

    static func memoryCachedImage(forKey key: String) -> NSImage? {
        imageCache.object(forKey: key as NSString)
    }

    static func loadBundledImage(forKey key: String) -> NSImage? {
        let nsKey = key as NSString
        if let cached = imageCache.object(forKey: nsKey) {
            return cached
        }
        missingLock.lock()
        let isMissing = missingBundledKeys.contains(key)
        missingLock.unlock()
        if isMissing {
            return nil
        }
        guard let path = Bundle.main.path(forResource: "ic_game_" + key, ofType: "webp", inDirectory: "drawable-nodpi")
                ?? Bundle.main.path(forResource: "ic_game_" + key, ofType: "png", inDirectory: "drawable-nodpi"),
              let raw = NSImage(contentsOfFile: path) else {
            missingLock.lock()
            missingBundledKeys.insert(key)
            missingLock.unlock()
            return nil
        }
        let decoded = raw
        let cost = decoded.cgImage(forProposedRect: nil, context: nil, hints: nil).map { $0.bytesPerRow * $0.height } ?? 0
        imageCache.setObject(decoded, forKey: nsKey, cost: cost)
        return decoded
    }

    static func loadArtwork(key: String?, gameURL: URL?) -> NSImage? {
        if let key, let bundled = loadBundledImage(forKey: key) {
            return bundled
        }
        guard let gameURL, let cgImage = GameExecutableIcon.image(in: gameURL) else { return nil }
        let raw = NSImage(cgImage: cgImage, size: .zero)
        return raw
    }
}

struct GameArtwork: View {
    var game: Game? = nil
    var catalogID: String? = nil
    var size: CGFloat = 64
    @State private var loadedArtwork: NSImage?
    @State private var loadedTaskID: ArtworkTaskID?

    init(game: Game? = nil, catalogID: String? = nil, size: CGFloat = 64) {
        self.game = game
        self.catalogID = catalogID
        self.size = size
    }

    private struct ArtworkTaskID: Equatable {
        let key: String?
        let url: URL?
    }

    static func clearCache() {
        GameArtworkStore.clearCache()
    }

    private var artworkKey: String? {
        catalogID ?? game?.artworkKey
    }

    private var currentTaskID: ArtworkTaskID {
        ArtworkTaskID(key: artworkKey, url: game?.url)
    }

    private var memoryCachedArtwork: NSImage? {
        guard let key = artworkKey else { return nil }
        return GameArtworkStore.memoryCachedImage(forKey: key)
    }

    var body: some View {
        let taskID = currentTaskID
        let displayArtwork = memoryCachedArtwork ?? (loadedTaskID == taskID ? loadedArtwork : nil)
        ZStack {
            HubTheme.variant
            if let displayArtwork {
                Image(nsImage: displayArtwork).resizable().scaledToFit().padding(3)
            } else if let game, game.isRance04 {
                Text("IV").font(.system(size: size * 0.5, weight: .bold, design: .serif))
                    .foregroundColor(HubTheme.primary)
            } else if let game, game.isRance5d {
                Text("5D").font(.system(size: size * 0.5, weight: .bold, design: .serif))
                    .foregroundColor(HubTheme.primary)
            } else {
                Image(systemName: "gamecontroller.fill").font(.system(size: size * 0.4))
                    .foregroundColor(HubTheme.primary)
            }
        }.frame(width: size, height: size)
            .clipShape(RoundedRectangle(cornerRadius: size * 0.24, style: .continuous))
            .accessibilityHidden(true)
            .task(id: taskID) {
                if let cached = memoryCachedArtwork {
                    loadedTaskID = taskID
                    loadedArtwork = cached
                    return
                }
                loadedTaskID = nil
                loadedArtwork = nil
                let key = taskID.key
                let url = taskID.url
                guard key != nil || url != nil else { return }
                let image = await Task.detached(priority: .utility) {
                    GameArtworkStore.loadArtwork(key: key, gameURL: url)
                }.value
                guard !Task.isCancelled else { return }
                loadedTaskID = taskID
                loadedArtwork = image
            }
    }
}
