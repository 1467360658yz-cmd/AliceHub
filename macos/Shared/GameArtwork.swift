// Adapted from ios/App/GameArtwork.swift by macos/Scripts/port-pages.py
import ImageIO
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

    static func targetPixelSize(points: CGFloat, displayScale: CGFloat) -> Int {
        let scale = max(1, displayScale)
        let raw = Int(ceil(max(16, points) * scale))
        if raw <= 192 { return 192 }
        if raw <= 320 { return 320 }
        return min(512, raw)
    }

    private static func bundledCacheKey(for key: String, maxPixelSize: Int) -> NSString {
        ("b:\(maxPixelSize):" + key) as NSString
    }

    private static func executableCacheKey(for gameURL: URL, maxPixelSize: Int) -> NSString {
        ("e:\(maxPixelSize):" + gameURL.standardizedFileURL.path) as NSString
    }

    private static func isBundledKeyMissing(_ key: String) -> Bool {
        stateLock.lock()
        let missing = missingBundledKeys.contains(key)
        stateLock.unlock()
        return missing
    }

    static func memoryCachedImage(key: String?, gameURL: URL?, maxPixelSize: Int) -> NSImage? {
        if let key {
            if let cached = imageCache.object(forKey: bundledCacheKey(for: key, maxPixelSize: maxPixelSize)) {
                return cached
            }
            if !isBundledKeyMissing(key) {
                return nil
            }
        }
        guard let gameURL else { return nil }
        return imageCache.object(forKey: executableCacheKey(for: gameURL, maxPixelSize: maxPixelSize))
    }

    private static func decodeDownsampledCGImage(at url: URL, maxPixelSize: Int) -> CGImage? {
        let sourceOptions: [CFString: Any] = [
            kCGImageSourceShouldCache: false,
        ]
        guard let source = CGImageSourceCreateWithURL(url as CFURL, sourceOptions as CFDictionary) else {
            return nil
        }
        let thumbOptions: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceShouldCacheImmediately: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: max(32, maxPixelSize),
        ]
        return CGImageSourceCreateThumbnailAtIndex(source, 0, thumbOptions as CFDictionary)
    }

    private static func downsampleCGImage(_ source: CGImage, maxPixelSize: Int) -> CGImage {
        let limit = max(32, maxPixelSize)
        let width = source.width
        let height = source.height
        let longest = max(width, height)
        guard longest > limit, width > 0, height > 0 else {
            return source
        }
        let ratio = Double(limit) / Double(longest)
        let targetWidth = max(1, Int((Double(width) * ratio).rounded()))
        let targetHeight = max(1, Int((Double(height) * ratio).rounded()))
        guard let context = CGContext(
            data: nil,
            width: targetWidth,
            height: targetHeight,
            bitsPerComponent: 8,
            bytesPerRow: 0,
            space: CGColorSpaceCreateDeviceRGB(),
            bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
        ) else {
            return source
        }
        context.interpolationQuality = .high
        context.draw(source, in: CGRect(x: 0, y: 0, width: targetWidth, height: targetHeight))
        return context.makeImage() ?? source
    }

    private static func cacheCGImage(_ cgImage: CGImage, forKey nsKey: NSString, generation: UInt64) -> NSImage {
        let cost = cgImage.bytesPerRow * cgImage.height
        let image = NSImage(cgImage: cgImage, size: .zero)
        stateLock.lock()
        let isCurrent = cacheGeneration == generation
        stateLock.unlock()
        if isCurrent {
            imageCache.setObject(image, forKey: nsKey, cost: cost)
        }
        return image
    }

    private static func cacheFallbackImage(_ raw: NSImage, forKey nsKey: NSString, generation: UInt64) -> NSImage {
        let cost = Int(raw.size.width * raw.size.height) * 4
        stateLock.lock()
        let isCurrent = cacheGeneration == generation
        stateLock.unlock()
        if isCurrent {
            imageCache.setObject(raw, forKey: nsKey, cost: cost)
        }
        return raw
    }

    private static func loadBundledImage(forKey key: String, maxPixelSize: Int, generation: UInt64) -> NSImage? {
        let nsKey = bundledCacheKey(for: key, maxPixelSize: maxPixelSize)
        if let cached = imageCache.object(forKey: nsKey) {
            return cached
        }
        if isBundledKeyMissing(key) {
            return nil
        }
        guard let path = Bundle.main.path(forResource: "ic_game_" + key, ofType: "webp", inDirectory: "drawable-nodpi")
                ?? Bundle.main.path(forResource: "ic_game_" + key, ofType: "png", inDirectory: "drawable-nodpi") else {
            stateLock.lock()
            if cacheGeneration == generation {
                missingBundledKeys.insert(key)
            }
            stateLock.unlock()
            return nil
        }
        let fileURL = URL(fileURLWithPath: path)
        if let cgImage = decodeDownsampledCGImage(at: fileURL, maxPixelSize: maxPixelSize) {
            return cacheCGImage(cgImage, forKey: nsKey, generation: generation)
        }
        guard let raw = NSImage(contentsOfFile: path) else {
            stateLock.lock()
            if cacheGeneration == generation {
                missingBundledKeys.insert(key)
            }
            stateLock.unlock()
            return nil
        }
        return cacheFallbackImage(raw, forKey: nsKey, generation: generation)
    }

    private static func loadExecutableImage(in gameURL: URL, maxPixelSize: Int, generation: UInt64) -> NSImage? {
        let nsKey = executableCacheKey(for: gameURL, maxPixelSize: maxPixelSize)
        if let cached = imageCache.object(forKey: nsKey) {
            return cached
        }
        guard let rawCGImage = GameExecutableIcon.image(in: gameURL) else { return nil }
        let cgImage = downsampleCGImage(rawCGImage, maxPixelSize: maxPixelSize)
        return cacheCGImage(cgImage, forKey: nsKey, generation: generation)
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

    static func loadArtwork(key: String?, gameURL: URL?, maxPixelSize: Int) async -> NSImage? {
        if let cached = memoryCachedImage(key: key, gameURL: gameURL, maxPixelSize: maxPixelSize) {
            return cached
        }
        if let key, !isBundledKeyMissing(key) {
            let bundledKey = "b:\(maxPixelSize):" + key
            let task = sharedLoadTask(dedupKey: bundledKey) { gen in
                loadBundledImage(forKey: key, maxPixelSize: maxPixelSize, generation: gen)
            }
            if let bundled = await task.value {
                return bundled
            }
        }
        guard let gameURL else { return nil }
        let exeKey = "e:\(maxPixelSize):" + gameURL.standardizedFileURL.path
        if let cached = imageCache.object(forKey: exeKey as NSString) {
            return cached
        }
        let task = sharedLoadTask(dedupKey: exeKey) { gen in
            loadExecutableImage(in: gameURL, maxPixelSize: maxPixelSize, generation: gen)
        }
        return await task.value
    }
}

struct GameArtwork: View {
    var game: Game? = nil
    var catalogID: String? = nil
    var size: CGFloat = 64
    @Environment(\.displayScale) private var displayScale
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
        let maxPixelSize: Int
    }

    static func clearCache() {
        GameArtworkStore.clearCache()
    }

    private var artworkKey: String? {
        catalogID ?? game?.artworkKey
    }

    private var maxPixelSize: Int {
        GameArtworkStore.targetPixelSize(points: size, displayScale: displayScale)
    }

    private var currentTaskID: ArtworkTaskID {
        ArtworkTaskID(key: artworkKey, url: game?.url, maxPixelSize: maxPixelSize)
    }

    private var memoryCachedArtwork: NSImage? {
        GameArtworkStore.memoryCachedImage(key: artworkKey, gameURL: game?.url, maxPixelSize: maxPixelSize)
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
                let targetPixels = taskID.maxPixelSize
                guard key != nil || url != nil else { return }
                let image = await GameArtworkStore.loadArtwork(key: key, gameURL: url, maxPixelSize: targetPixels)
                guard !Task.isCancelled else { return }
                loadedTaskID = taskID
                loadedArtwork = image
            }
    }
}
