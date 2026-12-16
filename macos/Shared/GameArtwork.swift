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

    private static let stateLock = NSLock()
    private static var missingBundledKeys: Set<String> = []
    private static var inFlightTasks: [String: Task<NSImage?, Never>] = [:]
    private static var cacheGeneration: UInt64 = 0

    static func clearCache() {
        imageCache.removeAllObjects()
        stateLock.lock()
        cacheGeneration &+= 1
        missingBundledKeys.removeAll()
        inFlightTasks.removeAll()
        stateLock.unlock()
        GameExecutableIcon.clearCache()
    }

    private static func bundledCacheKey(for key: String) -> NSString {
        ("b:" + key) as NSString
    }

    private static func executableCacheKey(for gameURL: URL) -> NSString {
        ("e:" + gameURL.standardizedFileURL.path) as NSString
    }

    private static func isBundledKeyMissing(_ key: String) -> Bool {
        stateLock.lock()
        let missing = missingBundledKeys.contains(key)
        stateLock.unlock()
        return missing
    }

    static func memoryCachedImage(key: String?, gameURL: URL?) -> NSImage? {
        if let key {
            if let cached = imageCache.object(forKey: bundledCacheKey(for: key)) {
                return cached
            }
            if !isBundledKeyMissing(key) {
                return nil
            }
        }
        guard let gameURL else { return nil }
        return imageCache.object(forKey: executableCacheKey(for: gameURL))
    }

    private static func cachePreparedImage(_ raw: NSImage, forKey nsKey: NSString, generation: UInt64) -> NSImage {
        let decoded = raw
        let cost = decoded.cgImage(forProposedRect: nil, context: nil, hints: nil).map { $0.bytesPerRow * $0.height } ?? 0
        stateLock.lock()
        let isCurrent = cacheGeneration == generation
        stateLock.unlock()
        if isCurrent {
            imageCache.setObject(decoded, forKey: nsKey, cost: cost)
        }
        return decoded
    }

    private static func loadBundledImage(forKey key: String, generation: UInt64) -> NSImage? {
        let nsKey = bundledCacheKey(for: key)
        if let cached = imageCache.object(forKey: nsKey) {
            return cached
        }
        if isBundledKeyMissing(key) {
            return nil
        }
        guard let path = Bundle.main.path(forResource: "ic_game_" + key, ofType: "webp", inDirectory: "drawable-nodpi")
                ?? Bundle.main.path(forResource: "ic_game_" + key, ofType: "png", inDirectory: "drawable-nodpi"),
              let raw = NSImage(contentsOfFile: path) else {
            stateLock.lock()
            if cacheGeneration == generation {
                missingBundledKeys.insert(key)
            }
            stateLock.unlock()
            return nil
        }
        return cachePreparedImage(raw, forKey: nsKey, generation: generation)
    }

    private static func loadExecutableImage(in gameURL: URL, generation: UInt64) -> NSImage? {
        let nsKey = executableCacheKey(for: gameURL)
        if let cached = imageCache.object(forKey: nsKey) {
            return cached
        }
        guard let cgImage = GameExecutableIcon.image(in: gameURL) else { return nil }
        let raw = NSImage(cgImage: cgImage, size: .zero)
        return cachePreparedImage(raw, forKey: nsKey, generation: generation)
    }

    private static func finishInFlight(dedupKey: String, generation: UInt64) {
        stateLock.lock()
        if cacheGeneration == generation {
            inFlightTasks.removeValue(forKey: dedupKey)
        }
        stateLock.unlock()
    }

    private static func sharedLoadTask(
        dedupKey: String,
        work: @escaping @Sendable (UInt64) -> NSImage?
    ) -> Task<NSImage?, Never> {
        stateLock.lock()
        defer { stateLock.unlock() }
        if let existing = inFlightTasks[dedupKey] {
            return existing
        }
        let gen = cacheGeneration
        let created = Task.detached(priority: .utility) { () -> NSImage? in
            let image = work(gen)
            finishInFlight(dedupKey: dedupKey, generation: gen)
            return image
        }
        inFlightTasks[dedupKey] = created
        return created
    }

    static func loadArtwork(key: String?, gameURL: URL?) async -> NSImage? {
        if let cached = memoryCachedImage(key: key, gameURL: gameURL) {
            return cached
        }
        if let key, !isBundledKeyMissing(key) {
            let bundledKey = "b:" + key
            let task = sharedLoadTask(dedupKey: bundledKey) { gen in
                loadBundledImage(forKey: key, generation: gen)
            }
            if let bundled = await task.value {
                return bundled
            }
        }
        guard let gameURL else { return nil }
        let exeKey = "e:" + gameURL.standardizedFileURL.path
        if let cached = imageCache.object(forKey: exeKey as NSString) {
            return cached
        }
        let task = sharedLoadTask(dedupKey: exeKey) { gen in
            loadExecutableImage(in: gameURL, generation: gen)
        }
        return await task.value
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
        GameArtworkStore.memoryCachedImage(key: artworkKey, gameURL: game?.url)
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
                let image = await GameArtworkStore.loadArtwork(key: key, gameURL: url)
                guard !Task.isCancelled else { return }
                loadedTaskID = taskID
                loadedArtwork = image
            }
    }
}
