// Adapted from ios/App/AllCgSaveCatalog.swift by macos/Scripts/port-pages.py
import CryptoKit
import Darwin
import Foundation

struct AllCgSavePack: Codable, Equatable, Identifiable, Sendable {
    let gameId: String
    let engine: String
    let key: String
    let size: Int64
    let sha256: String
    let fileCount: Int
    let files: [String]
    let source: String

    var id: String { gameId }
}

struct AllCgSaveManifest: Codable, Equatable, Sendable {
    let version: Int
    let updatedAt: String
    let count: Int
    let totalBytes: Int64
    let packs: [AllCgSavePack]

    func pack(for gameID: String) -> AllCgSavePack? {
        guard let normalized = AllCgSaveCatalog.normalizeGameID(gameID) else { return nil }
        return packs.first { $0.gameId == normalized }
    }
}

enum AllCgSaveCatalog {
    typealias DataFetcher = @Sendable (
        _ url: URL,
        _ timeoutInterval: TimeInterval,
        _ maxAttempts: Int,
        _ acceptJSON: Bool
    ) async throws -> (Data, HTTPURLResponse)

    typealias FileFetcher = @Sendable (
        _ url: URL,
        _ timeoutInterval: TimeInterval,
        _ maxAttempts: Int
    ) async throws -> (URL, HTTPURLResponse)

    enum Failure: LocalizedError, Equatable, Sendable {
        case invalidManifest
        case invalidKey
        case networkFailed
        case sizeMismatch(expected: Int64, actual: Int64)
        case checksumMismatch
        case emptyArchive
        case unsafeArchiveEntry(String)

        var errorDescription: String? {
            switch self {
            case .invalidManifest:
                return hubText("全CG存档清单无效。")
            case .invalidKey:
                return hubText("全CG存档下载地址无效。")
            case .networkFailed:
                return hubText("无法获取在线全CG存档，请检查网络后重试。")
            case .sizeMismatch:
                return hubText("全CG存档文件大小校验失败。")
            case .checksumMismatch:
                return hubText("全CG存档完整性校验失败（SHA-256 不匹配）。")
            case .emptyArchive:
                return hubText("全CG存档压缩包为空。")
            case .unsafeArchiveEntry:
                return hubText("全CG存档包含不安全的文件路径。")
            }
        }
    }

    static let maxManifestBytes = 4 * 1024 * 1024
    static let maxPackBytes: Int64 = 64 * 1024 * 1024
    static let memoryCacheTTL: TimeInterval = 5 * 60

    private static let allowedKeyCharacters = CharacterSet(
        charactersIn: "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-!.~'()*"
    )

    private static let cacheLock = NSLock()
    private static var cachedManifest: AllCgSaveManifest?
    private static var cachedAt: Date?

#if ALICEHUB_SAVE_CHECKS
    static let cdnOrigin = "https://alicehub.000.moe"
#else
    static var cdnOrigin: String { AliceHubCDN.origin }
#endif

    static var manifestURL: URL {
        URL(string: "\(cdnOrigin)/allcgsaves/manifest.json")!
    }

    private static var defaultCacheURL: URL {
        MacPaths.caches
            .appendingPathComponent("allcgsaves_manifest.json")
    }

    static func isSafeKey(_ key: String) -> Bool {
        let trimmed = key.trimmingCharacters(in: .whitespacesAndNewlines)
        guard trimmed == key, !key.isEmpty,
              !key.hasPrefix("."),
              !key.contains("/"),
              !key.contains("\\"),
              !key.contains(".."),
              !key.contains(":"),
              !key.contains("\0"),
              !key.unicodeScalars.contains(where: CharacterSet.controlCharacters.contains) else {
            return false
        }
        return true
    }

    private static func isSafeGameID(_ id: String) -> Bool {
        !id.isEmpty &&
            !id.hasPrefix(".") &&
            !id.contains("/") &&
            !id.contains("\\") &&
            !id.contains("..") &&
            !id.contains(":") &&
            !id.contains("\0") &&
            !id.unicodeScalars.contains(where: {
                CharacterSet.whitespacesAndNewlines.contains($0) || CharacterSet.controlCharacters.contains($0)
            })
    }

    static func payloadURL(for key: String) -> URL? {
        guard isSafeKey(key),
              let encoded = key.addingPercentEncoding(withAllowedCharacters: allowedKeyCharacters),
              !encoded.isEmpty else {
            return nil
        }
        return URL(string: "\(cdnOrigin)/allcgsaves/files/\(encoded)")
    }

    static func normalizeGameID(_ raw: String?) -> String? {
        guard let raw else { return nil }
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !trimmed.isEmpty else { return nil }
        if trimmed == "escalayer_reboot" {
            return "escalayerreboot"
        }
        return trimmed
    }

#if !ALICEHUB_SAVE_CHECKS
    static func canonicalGameID(for game: Game) -> String? {
        if let entry = OnlineGame.catalogEntry(for: game) {
            return normalizeGameID(entry.id)
        }
        return normalizeGameID(game.artworkKey)
    }
#endif

    static func sha256Hex(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    static func isValidSHA256(_ value: String) -> Bool {
        let bytes = value.utf8
        return bytes.count == 64 && bytes.allSatisfy {
            (48...57).contains($0) || (65...70).contains($0) || (97...102).contains($0)
        }
    }

    private struct RawPack: Decodable {
        let gameId: String
        let engine: String?
        let key: String
        let size: Int64
        let sha256: String
        let fileCount: Int?
        let files: [String]?
        let source: String?
    }

    private struct RawManifest: Decodable {
        let version: Int
        let updatedAt: String?
        let count: Int?
        let totalBytes: Int64?
        let packs: [RawPack]
    }

    static func parseManifest(_ data: Data) throws -> AllCgSaveManifest {
        guard data.count <= maxManifestBytes else {
            throw Failure.invalidManifest
        }
        let raw: RawManifest
        do {
            raw = try JSONDecoder().decode(RawManifest.self, from: data)
        } catch {
            throw Failure.invalidManifest
        }
        guard raw.version >= 1 else {
            throw Failure.invalidManifest
        }

        var packs: [AllCgSavePack] = []
        packs.reserveCapacity(raw.packs.count)
        var seenIDs = Set<String>()
        var computedTotalBytes: Int64 = 0

        for item in raw.packs {
            guard let gameId = normalizeGameID(item.gameId),
                  isSafeGameID(gameId),
                  seenIDs.insert(gameId).inserted else {
                throw Failure.invalidManifest
            }
            guard isSafeKey(item.key) else {
                throw Failure.invalidManifest
            }
            guard item.size > 0, item.size <= maxPackBytes else {
                throw Failure.invalidManifest
            }
            let sha = item.sha256.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            guard isValidSHA256(sha) else {
                throw Failure.invalidManifest
            }
            let files = item.files ?? []
            let fileCount = item.fileCount ?? files.count
            guard fileCount > 0 else {
                throw Failure.invalidManifest
            }
            let sum = computedTotalBytes.addingReportingOverflow(item.size)
            guard !sum.overflow else {
                throw Failure.invalidManifest
            }
            computedTotalBytes = sum.partialValue

            packs.append(AllCgSavePack(
                gameId: gameId,
                engine: (item.engine ?? "").trimmingCharacters(in: .whitespacesAndNewlines),
                key: item.key,
                size: item.size,
                sha256: sha,
                fileCount: fileCount,
                files: files,
                source: (item.source ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
            ))
        }

        let updatedAt = (raw.updatedAt ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let count = raw.count ?? packs.count
        let totalBytes = raw.totalBytes ?? computedTotalBytes
        guard count >= 0, totalBytes >= 0 else {
            throw Failure.invalidManifest
        }
        return AllCgSaveManifest(
            version: raw.version,
            updatedAt: updatedAt,
            count: count,
            totalBytes: totalBytes,
            packs: packs
        )
    }

    private static func readFreshMemoryCache(now: Date = Date()) -> AllCgSaveManifest? {
        cacheLock.lock()
        defer { cacheLock.unlock() }
        guard let cachedManifest, let cachedAt,
              now.timeIntervalSince(cachedAt) < memoryCacheTTL else {
            return nil
        }
        return cachedManifest
    }

    private static func writeMemoryCache(_ manifest: AllCgSaveManifest, at date: Date = Date()) {
        cacheLock.lock()
        cachedManifest = manifest
        cachedAt = date
        cacheLock.unlock()
    }

    static func clearMemoryCache() {
        cacheLock.lock()
        cachedManifest = nil
        cachedAt = nil
        cacheLock.unlock()
    }

    private static func readDiskCache(at url: URL) -> AllCgSaveManifest? {
        guard let data = try? Data(contentsOf: url) else { return nil }
        return try? parseManifest(data)
    }

    private static func writeDiskCache(_ data: Data, to url: URL) {
        let fm = FileManager.default
        let dir = url.deletingLastPathComponent()
        try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        try? data.write(to: url, options: .atomic)
    }

#if ALICEHUB_SAVE_CHECKS
    private static func defaultFetchData(
        from url: URL,
        timeoutInterval: TimeInterval,
        maxAttempts: Int,
        acceptJSON: Bool
    ) async throws -> (Data, HTTPURLResponse) {
        let config = URLSessionConfiguration.ephemeral
        config.requestCachePolicy = .reloadIgnoringLocalCacheData
        config.urlCache = nil
        config.timeoutIntervalForRequest = timeoutInterval
        let session = URLSession(configuration: config)
        defer { session.invalidateAndCancel() }
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: timeoutInterval)
        request.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        if acceptJSON {
            request.setValue("application/json", forHTTPHeaderField: "Accept")
        }
        let (data, response) = try await session.data(for: request)
        guard let http = response as? HTTPURLResponse else {
            throw URLError(.badServerResponse)
        }
        return (data, http)
    }
#else
    private static func defaultFetchData(
        from url: URL,
        timeoutInterval: TimeInterval,
        maxAttempts: Int,
        acceptJSON: Bool
    ) async throws -> (Data, HTTPURLResponse) {
        try await AliceHubCDN.fetchData(
            from: url,
            timeoutInterval: timeoutInterval,
            maxAttempts: maxAttempts,
            acceptJSON: acceptJSON
        )
    }
#endif

    static func fetchManifest(
        forceRefresh: Bool = false,
        cacheURL: URL? = nil,
        fetcher: DataFetcher? = nil
    ) async throws -> AllCgSaveManifest {
        if !forceRefresh, let fresh = readFreshMemoryCache() {
            return fresh
        }
        let targetCacheURL = cacheURL ?? defaultCacheURL
        let fetch: DataFetcher = fetcher ?? {
            try await defaultFetchData(from: $0, timeoutInterval: $1, maxAttempts: $2, acceptJSON: $3)
        }
        do {
            let (data, response) = try await fetch(manifestURL, 20, 3, true)
            guard response.statusCode == 200 else {
                throw Failure.networkFailed
            }
            let manifest = try parseManifest(data)
            writeDiskCache(data, to: targetCacheURL)
            writeMemoryCache(manifest)
            return manifest
        } catch is CancellationError {
            throw CancellationError()
        } catch {
            if Task.isCancelled {
                throw CancellationError()
            }
            if let fallback = readDiskCache(at: targetCacheURL) {
                return fallback
            }
            throw error
        }
    }

    static func verifyDownloadedData(_ data: Data, for pack: AllCgSavePack) throws {
        guard pack.size > 0, pack.size <= maxPackBytes, isValidSHA256(pack.sha256) else {
            throw Failure.invalidManifest
        }
        let actualSize = Int64(data.count)
        guard actualSize == pack.size else {
            throw Failure.sizeMismatch(expected: pack.size, actual: actualSize)
        }
        let digest = sha256Hex(data)
        guard digest == pack.sha256.lowercased() else {
            throw Failure.checksumMismatch
        }
    }

    static func verifyDownloadedFile(at url: URL, for pack: AllCgSavePack) throws {
        guard pack.size > 0, pack.size <= maxPackBytes, isValidSHA256(pack.sha256) else {
            throw Failure.invalidManifest
        }
        let attrs = try FileManager.default.attributesOfItem(atPath: url.path)
        let reportedSize = (attrs[.size] as? NSNumber)?.int64Value ?? -1
        if reportedSize >= 0 && reportedSize != pack.size {
            throw Failure.sizeMismatch(expected: pack.size, actual: reportedSize)
        }
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        var hasher = SHA256()
        var actualSize: Int64 = 0
        while true {
            let chunk = try handle.read(upToCount: 64 * 1024) ?? Data()
            if chunk.isEmpty { break }
            actualSize += Int64(chunk.count)
            if actualSize > maxPackBytes || actualSize > pack.size {
                throw Failure.sizeMismatch(expected: pack.size, actual: actualSize)
            }
            hasher.update(data: chunk)
        }
        guard actualSize == pack.size else {
            throw Failure.sizeMismatch(expected: pack.size, actual: actualSize)
        }
        let digest = hasher.finalize().map { String(format: "%02x", $0) }.joined()
        guard digest == pack.sha256.lowercased() else {
            throw Failure.checksumMismatch
        }
    }

    private static func defaultDownloadFile(
        from url: URL,
        timeoutInterval: TimeInterval,
        maxAttempts: Int
    ) async throws -> (URL, HTTPURLResponse) {
        let config = URLSessionConfiguration.ephemeral
        config.requestCachePolicy = .reloadIgnoringLocalCacheData
        config.urlCache = nil
        config.timeoutIntervalForRequest = timeoutInterval
        let session = URLSession(configuration: config)
        defer { session.invalidateAndCancel() }

        let fm = FileManager.default
        let attempts = max(1, maxAttempts)
        var lastError: Error?
        for attempt in 0..<attempts {
            try Task.checkCancellation()
            var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: timeoutInterval)
            request.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
            request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
            do {
                let (tempURL, response) = try await session.download(for: request)
                guard let http = response as? HTTPURLResponse else {
                    try? fm.removeItem(at: tempURL)
                    throw URLError(.badServerResponse)
                }
                let retryable = http.statusCode == 408 || http.statusCode == 429 || (500...599).contains(http.statusCode)
                if !retryable || attempt + 1 >= attempts {
                    let ownedURL = fm.temporaryDirectory.appendingPathComponent("alicehub-allcg-dl-\(UUID().uuidString).zip")
                    do {
                        try fm.moveItem(at: tempURL, to: ownedURL)
                    } catch {
                        try? fm.removeItem(at: tempURL)
                        try? fm.removeItem(at: ownedURL)
                        throw error
                    }
                    return (ownedURL, http)
                }
                try? fm.removeItem(at: tempURL)
                lastError = URLError(.badServerResponse)
            } catch is CancellationError {
                throw CancellationError()
            } catch {
                if Task.isCancelled { throw CancellationError() }
                lastError = error
                if attempt + 1 >= attempts { throw error }
            }
            try await Task.sleep(nanoseconds: UInt64(attempt + 1) * 600_000_000)
        }
        throw lastError ?? URLError(.badServerResponse)
    }

    static func downloadAndVerify(
        pack: AllCgSavePack,
        fetcher: DataFetcher? = nil
    ) async throws -> Data {
        guard pack.size > 0, pack.size <= maxPackBytes, isValidSHA256(pack.sha256) else {
            throw Failure.invalidManifest
        }
        guard let url = payloadURL(for: pack.key) else {
            throw Failure.invalidKey
        }
        let token = UUID()
        HubTransferActivity.setActive(true, token: token)
        defer { HubTransferActivity.setActive(false, token: token) }

        let fetch: DataFetcher = fetcher ?? {
            try await defaultFetchData(from: $0, timeoutInterval: $1, maxAttempts: $2, acceptJSON: $3)
        }
        let (data, response) = try await fetch(url, 30, 3, false)
        guard response.statusCode == 200 else {
            throw Failure.networkFailed
        }
        try verifyDownloadedData(data, for: pack)
        return data
    }

    static func downloadAndVerifyToFile(
        pack: AllCgSavePack,
        fetcher: FileFetcher? = nil
    ) async throws -> URL {
        guard pack.size > 0, pack.size <= maxPackBytes, isValidSHA256(pack.sha256) else {
            throw Failure.invalidManifest
        }
        guard let url = payloadURL(for: pack.key) else {
            throw Failure.invalidKey
        }
        let token = UUID()
        HubTransferActivity.setActive(true, token: token)
        defer { HubTransferActivity.setActive(false, token: token) }

        let fetch: FileFetcher = fetcher ?? {
            try await defaultDownloadFile(from: $0, timeoutInterval: $1, maxAttempts: $2)
        }
        let (fileURL, response) = try await fetch(url, 30, 3)
        do {
            guard response.statusCode == 200 else {
                throw Failure.networkFailed
            }
            try verifyDownloadedFile(at: fileURL, for: pack)
            return fileURL
        } catch {
            try? FileManager.default.removeItem(at: fileURL)
            throw error
        }
    }

    private struct ValidatedArchiveHeader {
        let components: [String]
        let relativePath: String
        let modified: Date
    }

    private struct StagedArchiveEntry {
        let components: [String]
        let relativePath: String
        let modified: Date
        let stagedFile: URL
    }

    private static func validateArchiveEntryPath(_ rawName: String) throws -> [String] {
        guard !rawName.isEmpty,
              !rawName.hasPrefix("/"),
              !rawName.hasSuffix("/"),
              !rawName.contains("\\"),
              !rawName.contains(":"),
              !rawName.contains("\0"),
              !rawName.unicodeScalars.contains(where: CharacterSet.controlCharacters.contains) else {
            throw Failure.unsafeArchiveEntry(rawName)
        }
        let parts = rawName.split(separator: "/", omittingEmptySubsequences: false).map(String.init)
        guard !parts.isEmpty,
              parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." && !$0.hasPrefix(".") && $0 != "__MACOSX" }) else {
            throw Failure.unsafeArchiveEntry(rawName)
        }
        return parts
    }

    private static func copyFileStreaming(from source: URL, to destination: URL) throws {
        let fm = FileManager.default
        guard fm.createFile(atPath: destination.path, contents: nil) else {
            throw CocoaError(.fileWriteUnknown)
        }
        let reader = try FileHandle(forReadingFrom: source)
        defer { try? reader.close() }
        let writer = try FileHandle(forWritingTo: destination)
        var writerClosed = false
        defer { if !writerClosed { try? writer.close() } }
        while true {
            let chunk = try reader.read(upToCount: 64 * 1024) ?? Data()
            if chunk.isEmpty { break }
            try writer.write(contentsOf: chunk)
        }
        try writer.close()
        writerClosed = true
    }

    private static func installFileStreaming(
        from source: URL,
        to destination: URL,
        modified: Date,
        consumeSource: Bool
    ) throws {
        let fm = FileManager.default
        if consumeSource {
            if Darwin.rename(source.path, destination.path) == 0 {
                try? fm.setAttributes([.modificationDate: modified], ofItemAtPath: destination.path)
                return
            }
            let err = errno
            if err != EXDEV {
                throw NSError(domain: NSPOSIXErrorDomain, code: Int(err))
            }
        }
        let tmpDest = destination.deletingLastPathComponent()
            .appendingPathComponent(".allcg_\(UUID().uuidString).tmp")
        defer { try? fm.removeItem(at: tmpDest) }
        if Darwin.clonefile(source.path, tmpDest.path, 0) != 0 {
            try copyFileStreaming(from: source, to: tmpDest)
        }
        guard Darwin.rename(tmpDest.path, destination.path) == 0 else {
            throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
        }
        if consumeSource {
            try? fm.removeItem(at: source)
        }
        try? fm.setAttributes([.modificationDate: modified], ofItemAtPath: destination.path)
    }

    static func installVerifiedPack(
        _ zipData: Data,
        into manager: SaveManager,
        mirrorExistingSaveData: Bool = false
    ) throws -> Int {
        try installVerifiedPackStream(into: manager, mirrorExistingSaveData: mirrorExistingSaveData) { validateHeaders, extract in
            try SaveZip.extractEntries(from: zipData, validateHeaders: validateHeaders, extract: extract)
        }
    }

    static func installVerifiedPack(
        from zipURL: URL,
        into manager: SaveManager,
        mirrorExistingSaveData: Bool = false
    ) throws -> Int {
        try installVerifiedPackStream(into: manager, mirrorExistingSaveData: mirrorExistingSaveData) { validateHeaders, extract in
            try SaveZip.extractEntries(from: zipURL, validateHeaders: validateHeaders, extract: extract)
        }
    }

    private static func installVerifiedPackStream(
        into manager: SaveManager,
        mirrorExistingSaveData: Bool,
        stream: (
            ([SaveZip.EntryHeader]) throws -> Void,
            (SaveZip.EntryHeader, ((Data) throws -> Void) throws -> Void) throws -> Void
        ) throws -> Void
    ) throws -> Int {
        let fm = FileManager.default
        var validated: [ValidatedArchiveHeader] = []
        var staged: [StagedArchiveEntry] = []
        var stagingRoot: URL?
        defer {
            if let stagingRoot {
                try? fm.removeItem(at: stagingRoot)
            }
        }

        var nextIndex = 0
        try stream({ headers in
            guard !headers.isEmpty else {
                throw Failure.emptyArchive
            }
            validated.reserveCapacity(headers.count)
            var seenPaths = Set<String>()
            for header in headers {
                let components = try validateArchiveEntryPath(header.name)
                let relativePath = components.joined(separator: "/")
                let key = relativePath.precomposedStringWithCanonicalMapping.lowercased()
                guard seenPaths.insert(key).inserted else {
                    throw Failure.unsafeArchiveEntry(header.name)
                }
                validated.append(ValidatedArchiveHeader(
                    components: components,
                    relativePath: relativePath,
                    modified: header.modified
                ))
            }
            for path in seenPaths {
                var parts = path.split(separator: "/")
                parts.removeLast()
                while !parts.isEmpty {
                    if seenPaths.contains(parts.joined(separator: "/")) {
                        throw Failure.unsafeArchiveEntry(path)
                    }
                    parts.removeLast()
                }
            }
            if (try? fm.destinationOfSymbolicLink(atPath: manager.directory.path)) != nil {
                throw SaveManager.Failure.unsafePath
            }
            let dir = fm.temporaryDirectory.appendingPathComponent("alicehub-allcg-stage-\(UUID().uuidString)", isDirectory: true)
            try fm.createDirectory(at: dir, withIntermediateDirectories: true)
            stagingRoot = dir
            staged.reserveCapacity(validated.count)
        }, { _, readChunks in
            guard nextIndex < validated.count, let root = stagingRoot else {
                throw SaveZip.Failure.invalidArchive
            }
            let item = validated[nextIndex]
            let stagedFile = root.appendingPathComponent("\(nextIndex).bin")
            nextIndex += 1
            guard fm.createFile(atPath: stagedFile.path, contents: nil) else {
                throw CocoaError(.fileWriteUnknown)
            }
            let writer = try FileHandle(forWritingTo: stagedFile)
            var closed = false
            defer { if !closed { try? writer.close() } }
            try readChunks { chunk in
                if !chunk.isEmpty {
                    try writer.write(contentsOf: chunk)
                }
            }
            try writer.close()
            closed = true
            staged.append(StagedArchiveEntry(
                components: item.components,
                relativePath: item.relativePath,
                modified: item.modified,
                stagedFile: stagedFile
            ))
        })

        guard staged.count == validated.count, !staged.isEmpty else {
            throw Failure.emptyArchive
        }

        if (try? fm.destinationOfSymbolicLink(atPath: manager.directory.path)) != nil {
            throw SaveManager.Failure.unsafePath
        }

        try manager.backup()
        try fm.createDirectory(at: manager.directory, withIntermediateDirectories: true)

        let base = manager.directory.resolvingSymlinksInPath().standardizedFileURL.path
        var mirrorSaveDataURL: URL?
        var mirrorBase: String?
        if mirrorExistingSaveData {
            let candidate = manager.directory.appendingPathComponent("SaveData")
            var isDir: ObjCBool = false
            if (try? fm.destinationOfSymbolicLink(atPath: candidate.path)) == nil,
               fm.fileExists(atPath: candidate.path, isDirectory: &isDir),
               isDir.boolValue,
               let vals = try? candidate.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey]),
               vals.isDirectory == true,
               vals.isSymbolicLink != true {
                let resolvedCandidate = candidate.resolvingSymlinksInPath().standardizedFileURL.path
                if resolvedCandidate != base && resolvedCandidate.hasPrefix(base + "/") {
                    mirrorSaveDataURL = candidate
                    mirrorBase = resolvedCandidate
                }
            }
        }

        struct PlannedWrite {
            let stagedFile: URL
            let modified: Date
            let target: URL
            let mirrorTarget: URL?
        }

        var plannedWrites: [PlannedWrite] = []
        plannedWrites.reserveCapacity(staged.count)
        for item in staged {
            var checkURL = manager.directory
            for component in item.components {
                checkURL = checkURL.appendingPathComponent(component)
                if (try? fm.destinationOfSymbolicLink(atPath: checkURL.path)) != nil {
                    throw Failure.unsafeArchiveEntry(item.relativePath)
                }
            }
            let target = checkURL
            var existing = target
            while !fm.fileExists(atPath: existing.path), existing.path != "/" {
                existing.deleteLastPathComponent()
            }
            let resolved = existing.resolvingSymlinksInPath().standardizedFileURL.path
            guard resolved == base || resolved.hasPrefix(base + "/") else {
                throw Failure.unsafeArchiveEntry(item.relativePath)
            }

            var mirrorTarget: URL?
            if let mirrorDir = mirrorSaveDataURL,
               let mirrorRoot = mirrorBase,
               item.components.count == 1,
               item.components[0].caseInsensitiveCompare("SaveData") != .orderedSame {
                let candidateMirror = mirrorDir.appendingPathComponent(item.components[0])
                if (try? fm.destinationOfSymbolicLink(atPath: candidateMirror.path)) != nil {
                    throw Failure.unsafeArchiveEntry("SaveData/\(item.relativePath)")
                }
                var existingMirror = candidateMirror
                while !fm.fileExists(atPath: existingMirror.path), existingMirror.path != "/" {
                    existingMirror.deleteLastPathComponent()
                }
                let resolvedMirror = existingMirror.resolvingSymlinksInPath().standardizedFileURL.path
                guard resolvedMirror == mirrorRoot || resolvedMirror.hasPrefix(mirrorRoot + "/") else {
                    throw Failure.unsafeArchiveEntry("SaveData/\(item.relativePath)")
                }
                mirrorTarget = candidateMirror
            }
            plannedWrites.append(PlannedWrite(
                stagedFile: item.stagedFile,
                modified: item.modified,
                target: target,
                mirrorTarget: mirrorTarget
            ))
        }

        for plan in plannedWrites {
            try fm.createDirectory(at: plan.target.deletingLastPathComponent(), withIntermediateDirectories: true)
            if let mirrorTarget = plan.mirrorTarget {
                try installFileStreaming(
                    from: plan.stagedFile,
                    to: mirrorTarget,
                    modified: plan.modified,
                    consumeSource: false
                )
            }
            try installFileStreaming(
                from: plan.stagedFile,
                to: plan.target,
                modified: plan.modified,
                consumeSource: true
            )
        }
        return staged.count
    }
}
