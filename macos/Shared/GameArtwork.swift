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
    // Every waiter and pending job is protected by stateLock. ImageIO and
    // directory scans run outside the lock on a bounded, non-cooperative pool.
    private final class PendingLoad: @unchecked Sendable {
        var waiters: [UUID: CheckedContinuation<NSImage?, Never>] = [:]
        var started = false
    }
    private static var inFlight: [String: PendingLoad] = [:]
    private static let decodeQueue: OperationQueue = {
        let queue = OperationQueue()
        queue.name = "AliceHub.GameArtwork"
        queue.qualityOfService = .userInitiated
        queue.maxConcurrentOperationCount = 2
        return queue
    }()
    private static var cacheGeneration: UInt64 = 0

    static func clearCache() {
        stateLock.lock()
        cacheGeneration &+= 1
        imageCache.removeAllObjects()
        missingBundledKeys.removeAll()
        let cancelled = inFlight.values.flatMap { $0.waiters.values }
        inFlight.removeAll()
        stateLock.unlock()
        for waiter in cancelled { waiter.resume(returning: nil) }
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
        if cacheGeneration == generation {
            imageCache.setObject(image, forKey: nsKey, cost: cost)
        }
        stateLock.unlock()
        return image
    }

    private static func cacheFallbackImage(_ raw: NSImage, forKey nsKey: NSString, generation: UInt64) -> NSImage {
        let cost = Int(raw.size.width * raw.size.height) * 4
        stateLock.lock()
        if cacheGeneration == generation {
            imageCache.setObject(raw, forKey: nsKey, cost: cost)
        }
        stateLock.unlock()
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

    private static func sharedLoad(
        dedupKey: String,
        work: @escaping @Sendable (UInt64) -> NSImage?
    ) async -> NSImage? {
        let token = UUID()
        return await withTaskCancellationHandler(operation: {
            await withCheckedContinuation { (waiter: CheckedContinuation<NSImage?, Never>) in
                stateLock.lock()
                guard !Task.isCancelled else {
                    stateLock.unlock()
                    waiter.resume(returning: nil)
                    return
                }
                if let job = inFlight[dedupKey] {
                    job.waiters[token] = waiter
                    stateLock.unlock()
                    return
                }
                let generation = cacheGeneration
                let job = PendingLoad()
                job.waiters[token] = waiter
                inFlight[dedupKey] = job
                stateLock.unlock()

                decodeQueue.addOperation {
                    stateLock.lock()
                    guard inFlight[dedupKey] === job else {
                        stateLock.unlock()
                        return
                    }
                    job.started = true
                    stateLock.unlock()
                    let image = autoreleasepool { work(generation) }
                    stateLock.lock()
                    // A cache purge may already have resumed all old waiters.
                    guard inFlight[dedupKey] === job else {
                        stateLock.unlock()
                        return
                    }
                    inFlight.removeValue(forKey: dedupKey)
                    let waiters = job.waiters.values
                    stateLock.unlock()
                    for waiter in waiters { waiter.resume(returning: image) }
                }
            }
        }, onCancel: {
            stateLock.lock()
            let job = inFlight[dedupKey]
            let waiter = job?.waiters.removeValue(forKey: token)
            // Running decodes may finish and serve a row that reappears.
            if let job, !job.started, job.waiters.isEmpty {
                inFlight.removeValue(forKey: dedupKey)
            }
            stateLock.unlock()
            waiter?.resume(returning: nil)
        })
    }

    static func loadArtwork(key: String?, gameURL: URL?, maxPixelSize: Int) async -> NSImage? {
        if let cached = memoryCachedImage(key: key, gameURL: gameURL, maxPixelSize: maxPixelSize) {
            return cached
        }
        if let key, !isBundledKeyMissing(key) {
            let bundledKey = "b:\(maxPixelSize):" + key
            let bundled = await sharedLoad(dedupKey: bundledKey) { gen in
                loadBundledImage(forKey: key, maxPixelSize: maxPixelSize, generation: gen)
            }
            if let bundled {
                return bundled
            }
            // A purge can also complete a pending load with nil. Only a
            // confirmed miss should initiate a directory scan.
            guard isBundledKeyMissing(key) else { return nil }
        }
        guard !Task.isCancelled, let gameURL else { return nil }
        let exeKey = "e:\(maxPixelSize):" + gameURL.standardizedFileURL.path
        if let cached = imageCache.object(forKey: exeKey as NSString) {
            return cached
        }
        return await sharedLoad(dedupKey: exeKey) { gen in
            loadExecutableImage(in: gameURL, maxPixelSize: maxPixelSize, generation: gen)
        }
    }
}

struct GameArtwork: View {
    var game: Game? = nil
    var catalogID: String? = nil
    var size: CGFloat = 64
    @Environment(\.displayScale) private var displayScale
    private struct LoadedArtwork {
        let id: ArtworkTaskID
        let image: NSImage
    }
    @State private var loaded: LoadedArtwork?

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
        let displayArtwork = loaded?.id == taskID ? loaded?.image : memoryCachedArtwork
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
                guard loaded?.id != taskID, !Task.isCancelled,
                      taskID.key != nil || taskID.url != nil else { return }
                // Retain a warm hit for the visible cell even if NSCache
                // evicts it. Publish the identity and image in one update.
                if let displayArtwork {
                    loaded = LoadedArtwork(id: taskID, image: displayArtwork)
                    return
                }
                let image = await GameArtworkStore.loadArtwork(
                    key: taskID.key, gameURL: taskID.url, maxPixelSize: taskID.maxPixelSize
                )
                guard !Task.isCancelled, let image else { return }
                loaded = LoadedArtwork(id: taskID, image: image)
            }
    }
}
