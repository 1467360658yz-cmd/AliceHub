// Adapted from ios/App/ModInstaller.swift by macos/Scripts/port-pages.py
import Foundation
import Combine
import CryptoKit
import Darwin

final class ModInstaller: ObservableObject {
    static let defaultMinSegmentedBytes: Int64 = 8 * 1024 * 1024
    private static let minSegmentSizeBytes: Int64 = 4 * 1024 * 1024
    static let segmentMetaPersistBytes: Int64 = 16 * 1024 * 1024

    @MainActor @Published private(set) var isRunning = false
    @MainActor @Published private(set) var progressText = ""
    @MainActor @Published private(set) var completedBytes: Int64 = 0
    @MainActor @Published private(set) var totalBytes: Int64 = 0
    @MainActor @Published private(set) var fraction: Double?
    @MainActor @Published private(set) var succeeded = false
    @MainActor @Published private(set) var failure: String?
    private let queue = DispatchQueue(label: "io.github.alicehub.mod-install", qos: .userInitiated)
    private let lock = NSLock()
    private var running = false
    private var cancelled = false
    private var activeTasks: [ObjectIdentifier: URLSessionTask] = [:]
    private var activity: BackgroundActivity?
    private var pendingReport: (text: String, fraction: Double?)?
    private var reportScheduled = false
    private var reportGeneration: UInt64 = 0
    private var diskHashReads = 0
    var diskHashReadCount: Int {
        lock.lock()
        defer { lock.unlock() }
        return diskHashReads
    }

    func cancel() {
        lock.lock()
        cancelled = true
        let tasks = Array(activeTasks.values)
        activeTasks.removeAll()
        lock.unlock()
        for task in tasks { task.cancel() }
    }
    private func isCancelled() -> Bool { lock.lock(); defer { lock.unlock() }; return cancelled }
    private func checkCancelled() throws { if isCancelled() { throw CancellationError() } }
    fileprivate func registerTask(_ task: URLSessionTask) {
        lock.lock()
        let stop = cancelled
        if !stop { activeTasks[ObjectIdentifier(task)] = task }
        lock.unlock()
        if stop { task.cancel() }
    }
    fileprivate func unregisterTask(_ task: URLSessionTask) {
        lock.lock()
        activeTasks.removeValue(forKey: ObjectIdentifier(task))
        lock.unlock()
    }
    private func report(_ text: String, _ fraction: Double? = nil) {
        lock.lock()
        let activity = activity
        let generation = reportGeneration
        pendingReport = (text, fraction)
        let shouldSchedule = !reportScheduled
        if shouldSchedule { reportScheduled = true }
        lock.unlock()
        activity?.update(fraction: fraction, detail: text)
        if shouldSchedule {
            DispatchQueue.main.async {
                self.lock.lock()
                let snapshot = self.pendingReport
                self.pendingReport = nil
                self.reportScheduled = false
                let currentGen = self.reportGeneration
                self.lock.unlock()
                if currentGen == generation, let snapshot {
                    self.progressText = snapshot.text
                    self.fraction = snapshot.fraction.map { min(1, max(0, $0)) }
                }
            }
        }
    }
    @discardableResult
    @MainActor private func start(_ work: @escaping () throws -> Void) -> Bool {
        lock.lock()
        guard !running else { lock.unlock(); return false }
        running = true; cancelled = false
        reportGeneration &+= 1
        pendingReport = nil
        reportScheduled = false
        lock.unlock()
        let publishStart: @MainActor () -> Void = { self.isRunning = true; self.succeeded = false; self.failure = nil; self.progressText = hubText("正在加载…"); self.fraction = nil }
        publishStart()
        let activity = BackgroundActivity(title: hubText("MOD 安装")) { [weak self] in self?.cancel() }
        lock.lock(); self.activity = activity; lock.unlock()
        queue.async {
            var failure: Error?
            do { try self.checkCancelled(); try work() } catch { failure = error }
            let result = failure
            self.lock.lock()
            self.activity = nil
            self.reportGeneration &+= 1
            self.pendingReport = nil
            self.lock.unlock()
            let wasPaused = result is CancellationError && activity.expired
            activity.end(wasPaused ? .paused : result is CancellationError ? .failed("已取消")
                         : result.map { .failed($0.localizedDescription) } ?? .succeeded)
            DispatchQueue.main.async {
                self.isRunning = false; self.succeeded = result == nil
                self.failure = wasPaused ? hubText("安装已暂停，请重新安装。") : result is CancellationError ? nil : result?.localizedDescription
                if result is CancellationError { self.progressText = hubText("已取消") }
                else if result == nil { self.fraction = 1 }
                self.lock.lock(); self.running = false; self.activeTasks.removeAll(); self.lock.unlock()
            }
        }
        return true
    }

    @discardableResult
    @MainActor func installOnlinePlan(_ steps: [ModReleaseEntry], to game: URL, descriptor: ModGameDescriptor) -> Bool {
        guard descriptor.supportsOnlineMod && !steps.isEmpty else { return false }
        return start {
            for (index, release) in steps.enumerated() {
                try self.checkCancelled()
                let prefix = steps.count > 1 ? "[\(index + 1)/\(steps.count)] " : ""
                self.report(prefix + hubText("准备下载 %@…", release.version), 0)
                let knownTotal = steps.allSatisfy { $0.expectedSize > 0 }
                let before = knownTotal ? steps.prefix(index).reduce(Int64(0)) { $0 + $1.expectedSize } : 0
                let planned = knownTotal ? steps.reduce(Int64(0)) { $0 + $1.expectedSize } : 0
                let archive = try self.download(release, games: game.deletingLastPathComponent(), prefix: prefix) { done, total in
                    let sum = before + done; let maximum = knownTotal ? planned : total
                    self.report(prefix + release.fileName, maximum > 0 ? Double(sum) / Double(maximum) : nil)
                    DispatchQueue.main.async { self.completedBytes = sum; self.totalBytes = maximum }
                }
                let staging = game.deletingLastPathComponent().appendingPathComponent(".mod_online_extract_temp_" + UUID().uuidString)
                defer { try? ModFiles.removeIfPresent(staging) }
                try self.extract(archive, to: staging)
                try self.checkCancelled()
                let previous = InstalledModInfo.readOrInfer(game)
                if !descriptor.isCnPatch && ModOverlay.detectInstalledMod(game) && !ModOverlay.canRestoreVanilla(game) {
                    let storedGroup = previous?.group ?? ""
                    let existingGroup = storedGroup.isEmpty ? ModCatalog.inferModGroup(directory: game) : storedGroup
                    if ModCatalog.groupsConflict(release.group, existingGroup) {
                        throw ModError.message(hubText("整合包无原版备份，无法原地切换其他 MOD 系列，请先安装原版游戏后再安装。"))
                    }
                }
                try ModOverlay.applyModStaging(
                    staging,
                    to: game,
                    cleanReplace: !release.isPatch,
                    isCnPatch: descriptor.isCnPatch,
                    checkCancelled: { try self.checkCancelled() },
                    onProgress: { done, totalFiles, rel in
                        let frac = totalFiles > 0 ? Double(done) / Double(totalFiles) : nil
                        self.report(prefix + hubText("正在安装文件 (%lld/%lld)\n%@", done, totalFiles, rel), frac)
                    }
                ) { full in
                    let resolvedGroup = release.group.isEmpty ? ((!release.isPatch || full) ? "" : (previous?.group ?? "")) : release.group
                    try InstalledModInfo(version: release.version,
                    baseVersion: !release.isPatch || full ? release.version : (release.baseVersion ?? previous?.baseVersion),
                    fileId: release.fileId, baseFileId: !release.isPatch || full ? release.fileId : (release.baseFileId ?? previous?.baseFileId ?? -1),
                    fileName: release.fileName, uploadedAt: release.uploadedAt, source: "online",
                        installedAtMs: Int64(Date().timeIntervalSince1970 * 1000), kind: descriptor.overlayKind, group: resolvedGroup).write(to: game)
                }
                try ModFiles.removeIfPresent(archive)
                try ModFiles.removeIfPresent(archive.appendingPathExtension("meta"))
            }
        }
    }

    @discardableResult
    @MainActor func installLocalArchive(_ source: URL, to game: URL, descriptor: ModGameDescriptor, cleanReplace: Bool = false) -> Bool {
        start {
            let access = source.startAccessingSecurityScopedResource()
            defer { if access { source.stopAccessingSecurityScopedResource() } }
            let staging = game.deletingLastPathComponent().appendingPathComponent(".mod_extract_temp_" + UUID().uuidString)
            defer { try? ModFiles.removeIfPresent(staging) }
            try self.extract(source, to: staging)
            try self.applyLocal(staging, label: source.lastPathComponent, game: game, descriptor: descriptor, cleanReplace: cleanReplace)
        }
    }

    @discardableResult
    @MainActor func installLocalDirectory(_ source: URL, to game: URL, descriptor: ModGameDescriptor, cleanReplace: Bool = false) -> Bool {
        start {
            let access = source.startAccessingSecurityScopedResource()
            defer { if access { source.stopAccessingSecurityScopedResource() } }
            let staging = game.deletingLastPathComponent().appendingPathComponent(".mod_import_temp_" + UUID().uuidString)
            defer { try? ModFiles.removeIfPresent(staging) }
            var coordinationError: NSError?, copyError: Error?
            NSFileCoordinator().coordinate(readingItemAt: source, options: .withoutChanges, error: &coordinationError) { readable in
                do {
                    try ModFiles.files.createDirectory(at: staging, withIntermediateDirectories: true)
                    var total: Int64 = 0
                    for file in try ModFiles.walk(readable) {
                        try self.checkCancelled()
                        let relative = try ModFiles.relative(file, to: readable)
                        if NativeGameImport.skip(relative) { continue }
                        let destination = try ModFiles.checked(staging, relative)
                        if ModFiles.isDirectory(file) { try ModFiles.files.createDirectory(at: destination, withIntermediateDirectories: true) }
                        else if ModFiles.isFile(file) {
                            try ModFiles.files.createDirectory(at: destination.deletingLastPathComponent(), withIntermediateDirectories: true)
                            try ModFiles.files.copyItem(at: file, to: destination)
                            total += Int64((try file.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0)
                            self.report(hubText("已复制 %lld MB\n%@", total / 1048576, relative))
                        }
                    }
                } catch { copyError = error }
            }
            if let error = coordinationError ?? copyError { throw error }
            try self.applyLocal(staging, label: source.lastPathComponent, game: game, descriptor: descriptor, cleanReplace: cleanReplace)
        }
    }

    @discardableResult
    @MainActor func restoreVanilla(_ game: URL, descriptor: ModGameDescriptor) -> Bool {
        start {
            guard ModOverlay.canRestoreVanilla(game) else { throw ModError.message(descriptor.isCnPatch ? hubText("当前无原版备份，请删除游戏本体后重装原版。") : hubText("整合包无原版备份，请删除游戏本体后重装原版。")) }
            try self.checkCancelled()
            try ModOverlay.restoreVanilla(game)
            self.report(descriptor.isCnPatch ? hubText("已卸载汉化补丁") : hubText("已卸载 MOD"), 1)
        }
    }

    private func applyLocal(_ staging: URL, label: String, game: URL, descriptor: ModGameDescriptor, cleanReplace: Bool) throws {
        try checkCancelled()
        let previous = InstalledModInfo.readOrInfer(game)
        if !descriptor.isCnPatch && ModOverlay.detectInstalledMod(game) && !ModOverlay.canRestoreVanilla(game) {
            let storedGroup = previous?.group ?? ""
            let existingGroup = storedGroup.isEmpty ? ModCatalog.inferModGroup(directory: game) : storedGroup
            let incomingGroup = ModCatalog.inferModGroup(fileName: label, directory: staging)
            if ModCatalog.groupsConflict(incomingGroup, existingGroup) {
                throw ModError.message(hubText("整合包无原版备份，无法原地切换其他 MOD 系列，请先安装原版游戏后再安装。"))
            }
        }
        try ModOverlay.applyModStaging(
            staging,
            to: game,
            cleanReplace: cleanReplace,
            isCnPatch: descriptor.isCnPatch,
            checkCancelled: { try self.checkCancelled() },
            onProgress: { done, totalFiles, rel in
                let frac = totalFiles > 0 ? Double(done) / Double(totalFiles) : nil
                self.report(hubText("正在安装文件 (%lld/%lld)\n%@", done, totalFiles, rel), frac)
            }
        ) { full in
            let version = ModCatalog.inferLocalOverlayVersion(label, isPatchHint: !full, fallbackIniDir: full || descriptor.isCnPatch ? game : nil, isCnPatch: descriptor.isCnPatch)
            let inferredGroup: String
            if descriptor.isCnPatch {
                inferredGroup = ""
            } else {
                let detected = ModCatalog.inferModGroup(fileName: label, directory: game)
                inferredGroup = detected.isEmpty ? (full ? "" : (previous?.group ?? "")) : detected
            }
            try InstalledModInfo(version: version, baseVersion: full ? version : previous?.baseVersion,
            baseFileId: full ? -1 : (previous?.baseFileId ?? -1), fileName: label, source: "local",
                installedAtMs: Int64(Date().timeIntervalSince1970 * 1000), kind: descriptor.overlayKind, group: inferredGroup).write(to: game)
        }
    }
    private func extract(_ archive: URL, to staging: URL) throws {
        try ModArchiveExtractor.extract(file: archive, to: staging, progress: { bytes, path in self.report(hubText("已解压 %lld MB\n%@", bytes / 1048576, path)) }, isCancelled: { self.isCancelled() })
    }

    static func computeSegmentCount(remainingBytes: Int64, maxConnections: Int,
                                    minSegmentedBytes: Int64 = defaultMinSegmentedBytes) -> Int {
        let capped = DownloadConcurrency.clamped(maxConnections)
        guard capped > 1, remainingBytes >= minSegmentedBytes, minSegmentedBytes > 0 else { return 1 }
        let minChunk = min(minSegmentSizeBytes, max(1, minSegmentedBytes / 2))
        let bySize = Int(min(Int64(capped), max(1, remainingBytes / minChunk)))
        return min(capped, max(1, bySize))
    }

    static func cacheFileURL(for release: ModReleaseEntry, in cache: URL) -> URL {
        let hash = release.expectedSha256 ?? ""
        let effectiveUrl = AliceHubCDN.canonicalURL(release.downloadUrl)
        let identity = hash.count >= 16 ? String(hash.prefix(16)) : String(SHA256.hash(data: Data(effectiveUrl.utf8)).map { String(format: "%02x", $0) }.joined().prefix(16))
        let ext = [".tar.gz", ".tar.xz", ".rar", ".7z", ".zip", ".tgz", ".txz", ".afa", ".ald"].first { release.fileName.lowercased().hasSuffix($0) } ?? ".rar"
        return cache.appendingPathComponent("mod_" + identity + ext + ".part")
    }

    func downloadVerifiedFile(_ release: ModReleaseEntry, cache: URL,
                              maxConnections: Int = DownloadConcurrency.current,
                              minSegmentedBytes: Int64 = defaultMinSegmentedBytes,
                              progress: @escaping (Int64, Int64) -> Void) throws -> URL {
        try checkCancelled()
        return try download(release, games: cache, prefix: "", cacheDirectory: cache,
                            maxConnections: maxConnections, minSegmentedBytes: minSegmentedBytes,
                            progress: progress)
    }

    func downloadVerifiedFileOnQueue(_ release: ModReleaseEntry, cache: URL,
                                     operationQueue: OperationQueue,
                                     group: DispatchGroup,
                                     maxConnections: Int,
                                     minSegmentedBytes: Int64 = defaultMinSegmentedBytes,
                                     progress: @escaping (Int64, Int64) -> Void,
                                     completion: @escaping (Result<URL, Error>) -> Void) {
        group.enter()
        operationQueue.addOperation {
            defer { group.leave() }
            do {
                try self.checkCancelled()
                let url = try self.download(
                    release,
                    games: cache,
                    prefix: "",
                    cacheDirectory: cache,
                    maxConnections: maxConnections,
                    minSegmentedBytes: minSegmentedBytes,
                    externalQueue: operationQueue,
                    externalGroup: group,
                    progress: progress,
                    asyncCompletion: completion
                )
                if let url {
                    completion(.success(url))
                }
            } catch {
                completion(.failure(error))
            }
        }
    }

    private func download(_ release: ModReleaseEntry, games: URL, prefix: String,
                          cacheDirectory: URL? = nil,
                          maxConnections: Int = DownloadConcurrency.current,
                          minSegmentedBytes: Int64 = defaultMinSegmentedBytes,
                          progress: ((Int64, Int64) -> Void)? = nil) throws -> URL {
        guard let url = try download(
            release,
            games: games,
            prefix: prefix,
            cacheDirectory: cacheDirectory,
            maxConnections: maxConnections,
            minSegmentedBytes: minSegmentedBytes,
            externalQueue: nil,
            externalGroup: nil,
            progress: progress,
            asyncCompletion: nil
        ) else {
            throw ModError.message(hubText("下载失败，请检查网络与可用空间"))
        }
        return url
    }

    private func download(_ release: ModReleaseEntry, games: URL, prefix: String,
                          cacheDirectory: URL? = nil,
                          maxConnections: Int,
                          minSegmentedBytes: Int64,
                          externalQueue: OperationQueue?,
                          externalGroup: DispatchGroup?,
                          progress: ((Int64, Int64) -> Void)?,
                          asyncCompletion: ((Result<URL, Error>) -> Void)?) throws -> URL? {
        let cache = cacheDirectory ?? games.appendingPathComponent(".online_mod_cache")
        try ModFiles.files.createDirectory(at: cache, withIntermediateDirectories: true)
        let hash = release.expectedSha256 ?? ""
        guard hash.isEmpty || hash.modMatch(#"^([0-9a-f]{64})$"#) != nil else { throw ModError.message(hubText("SHA-256 校验值无效")) }
        let effectiveUrl = AliceHubCDN.canonicalURL(release.downloadUrl)
        let resolvedRelease: ModReleaseEntry = {
            var copy = release
            copy.downloadUrl = effectiveUrl
            return copy
        }()
        let part = Self.cacheFileURL(for: release, in: cache)
        let meta = part.appendingPathExtension("meta")
        let normalizedConns = DownloadConcurrency.clamped(maxConnections)

        func readSavedMeta() -> [String: Any]? {
            guard let data = try? Data(contentsOf: meta), let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
            if !hash.isEmpty && (json["sha256"] as? String)?.lowercased() == hash.lowercased() { return json }
            return json["url"] as? String == effectiveUrl ? json : nil
        }

        func parseSegments(_ json: [String: Any]?, expectedTotal: Int64) -> [DownloadSegment]? {
            guard let json, json["segmented"] as? Bool == true else { return nil }
            let total = (json["totalBytes"] as? NSNumber)?.int64Value ?? -1
            guard total > 0, expectedTotal <= 0 || total == expectedTotal,
                  let raw = json["segments"] as? [[NSNumber]], !raw.isEmpty else { return nil }
            var list: [DownloadSegment] = []
            var nextStart: Int64 = 0
            for item in raw {
                guard item.count >= 3 else { return nil }
                let s = item[0].int64Value, e = item[1].int64Value, d = item[2].int64Value
                guard s == nextStart, e >= s else { return nil }
                let len = e - s + 1
                guard d >= 0 && d <= len else { return nil }
                list.append(DownloadSegment(start: s, end: e, done: d))
                nextStart = e + 1
            }
            guard nextStart == total else { return nil }
            return list
        }

        func reportDownloadProgress(_ done: Int64, _ total: Int64) {
            if let progress { progress(done, total) }
            else {
                let fraction = total > 0 ? Double(done) / Double(total) : nil
                self.report(prefix + (fraction.map { hubText("下载中 · %lld%% · -- MB/s\n%lld / %lld MB · %@", Int($0 * 100), done / 1048576, max(1, total / 1048576), release.version) } ?? hubText("下载中 · %lld MB · -- MB/s\n%@", done / 1048576, release.version)), fraction)
            }
        }

        let initialMeta = readSavedMeta()
        let initialSegments = ModFiles.exists(part) ? parseSegments(initialMeta, expectedTotal: release.expectedSize) : nil
        if initialMeta?["segmented"] as? Bool == true && initialSegments == nil {
            try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
        }
        let knownTotal: Int64 = {
            if release.expectedSize > 0 { return release.expectedSize }
            return (initialMeta?["totalBytes"] as? NSNumber)?.int64Value ?? -1
        }()
        let curLen = initialSegments == nil ? ModFiles.fileSize(part) : 0
        let remaining = initialSegments.map { $0.reduce(Int64(0)) { $0 + ($1.length - $1.done) } } ?? (knownTotal > 0 ? max(0, knownTotal - curLen) : -1)
        let wantSegmented = initialSegments != nil ||
            (normalizedConns > 1 && knownTotal > 0 && Self.computeSegmentCount(remainingBytes: remaining, maxConnections: normalizedConns, minSegmentedBytes: minSegmentedBytes) >= 2)

        if wantSegmented {
            return try downloadSegmented(
                release: resolvedRelease,
                part: part,
                meta: meta,
                savedMeta: initialMeta,
                existingSegments: initialSegments,
                knownTotal: knownTotal,
                maxConnections: normalizedConns,
                minSegmentedBytes: minSegmentedBytes,
                externalQueue: externalQueue,
                externalGroup: externalGroup,
                progress: reportDownloadProgress,
                asyncCompletion: asyncCompletion
            )
        }

        return try downloadSingleStream(
            release: resolvedRelease,
            part: part,
            meta: meta,
            progress: reportDownloadProgress
        )
    }

    private func downloadSingleStream(release resolvedRelease: ModReleaseEntry,
                                      part: URL,
                                      meta: URL,
                                      progress: @escaping (Int64, Int64) -> Void,
                                      initialStallPolicy: LowSpeedStallPolicy? = nil,
                                      initialStallReconnects: Int = 0,
                                      initialRangeUnsupported: Bool = false) throws -> URL {
        let hash = resolvedRelease.expectedSha256 ?? ""
        let effectiveUrl = resolvedRelease.downloadUrl
        func metadata() -> [String: Any]? {
            guard let data = try? Data(contentsOf: meta), let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
            if !hash.isEmpty && (json["sha256"] as? String)?.lowercased() == hash.lowercased() { return json }
            return json["url"] as? String == effectiveUrl ? json : nil
        }
        let stallPolicy = initialStallPolicy ?? LowSpeedStallPolicy()
        var stallReconnects = initialStallReconnects
        var rangeUnsupported = initialRangeUnsupported
        var lastError: Error = ModError.message(hubText("下载失败，请检查网络与可用空间"))
        var attempt = 0
        while attempt < 8 {
            try checkCancelled()
            let saved = metadata(), etag = saved?["etag"] as? String
            if saved?["segmented"] as? Bool == true {
                try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
            }
            if (saved == nil && (ModFiles.exists(meta) || hash.isEmpty)) || (hash.isEmpty && !ModDownloadTransfer.strong(etag)) {
                try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
            }
            let length = ModFiles.fileSize(part)
            let expected = resolvedRelease.expectedSize > 0 ? resolvedRelease.expectedSize : ((saved?["totalBytes"] as? NSNumber)?.int64Value ?? -1)
            if expected > 0 && length == expected {
                if hash.isEmpty { return part }
                if try fileHash(part) == hash.lowercased() { return part }
            }
            if expected > 0 && length >= expected { try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta) }
            let lengthBefore = ModFiles.fileSize(part)
            let transfer = ModDownloadTransfer(
                part: part,
                release: resolvedRelease,
                saved: metadata(),
                stallPolicy: stallPolicy,
                allowLowSpeedAbort: stallReconnects < LowSpeedStallPolicy.maxStallReconnects,
                initialRangeUnsupported: rangeUnsupported,
                cancelled: { self.isCancelled() },
                progress: progress
            )
            do {
                var activeTask: URLSessionTask?
                defer { if let activeTask { self.unregisterTask(activeTask) } }
                try transfer.run { task in activeTask = task; self.registerTask(task) }
                if transfer.validatedPartial206 { rangeUnsupported = false }
                try checkCancelled()
                let downloaded = ModFiles.fileSize(part)
                if resolvedRelease.expectedSize > 0 && downloaded != resolvedRelease.expectedSize { throw ModError.message(hubText("下载文件大小不匹配")) }
                let hashMatches: Bool
                if hash.isEmpty {
                    hashMatches = true
                } else if let inlineHash = transfer.inlineSha256, downloaded == transfer.received {
                    hashMatches = inlineHash == hash.lowercased()
                } else {
                    hashMatches = try fileHash(part) == hash.lowercased()
                }
                if !hashMatches {
                    try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
                    throw ModError.message(hubText("SHA-256 校验失败"))
                }
                return part
            } catch {
                if transfer.validatedPartial206 { rangeUnsupported = false }
                else if transfer.serverDisabledRanges { rangeUnsupported = true }
                try checkCancelled()
                let currentSize = ModFiles.fileSize(part)
                let savedAfter = metadata()
                let metaAllowsResume = !hash.isEmpty || (
                    savedAfter != nil &&
                    savedAfter?["segmented"] as? Bool != true &&
                    ModDownloadTransfer.strong(savedAfter?["etag"] as? String)
                )
                let expectedAfter = expected > 0 ? expected : ((savedAfter?["totalBytes"] as? NSNumber)?.int64Value ?? -1)
                let diskProgressResumable = !rangeUnsupported &&
                    transfer.responseCanSafelyResume &&
                    metaAllowsResume &&
                    currentSize > 0 &&
                    (expectedAfter <= 0 || currentSize < expectedAfter)
                let advanced = (diskProgressResumable && !transfer.restartedFromZero) ? max(0, currentSize - lengthBefore) : 0
                if error is ModDownloadStallError {
                    if stallPolicy.lastConnectionRecovered && advanced >= LowSpeedStallPolicy.progressRetryResetBytes {
                        attempt = 0
                        stallReconnects = 0
                    }
                    stallReconnects += 1
                    for _ in 0..<2 { try checkCancelled(); Thread.sleep(forTimeInterval: 0.2) }
                    continue
                }
                lastError = error
                if advanced >= LowSpeedStallPolicy.progressRetryResetBytes {
                    attempt = 0
                    for _ in 0..<5 { try checkCancelled(); Thread.sleep(forTimeInterval: 0.2) }
                } else {
                    if attempt < 7 { for _ in 0..<(min(attempt + 1, 5) * 5) { try checkCancelled(); Thread.sleep(forTimeInterval: 0.2) } }
                    attempt += 1
                }
            }
        }
        throw lastError
    }

    private func downloadSegmented(release: ModReleaseEntry,
                                   part: URL,
                                   meta: URL,
                                   savedMeta: [String: Any]?,
                                   existingSegments: [DownloadSegment]?,
                                   knownTotal: Int64,
                                   maxConnections: Int,
                                   minSegmentedBytes: Int64,
                                   externalQueue: OperationQueue?,
                                   externalGroup: DispatchGroup?,
                                   progress: @escaping (Int64, Int64) -> Void,
                                   asyncCompletion: ((Result<URL, Error>) -> Void)?) throws -> URL? {
        let hash = release.expectedSha256 ?? ""
        let hashless = hash.isEmpty
        var saved = savedMeta
        if (saved == nil && (ModFiles.exists(meta) || hashless)) ||
            (hashless && ModFiles.exists(part) && !ModDownloadTransfer.strong(saved?["etag"] as? String)) {
            try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
            saved = nil
        }

        let alreadySegmented = existingSegments != nil && saved != nil
        let segments: [DownloadSegment]
        let startedWithPartial: Bool
        if let existingSegments, alreadySegmented {
            segments = existingSegments
            startedWithPartial = true
            if segments.allSatisfy(\.isComplete) && ModFiles.fileSize(part) == knownTotal {
                if try hashless || fileHash(part) == hash.lowercased() {
                    try writeSegmentMeta(meta: meta, url: release.downloadUrl, etag: saved?["etag"] as? String, total: knownTotal, sha256: hash, segmented: false, segments: [])
                    progress(knownTotal, knownTotal)
                    return part
                }
                try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
                return try downloadSingleStream(release: release, part: part, meta: meta, progress: progress)
            }
        } else {
            var curLen = ModFiles.fileSize(part)
            if knownTotal > 0 && curLen > knownTotal {
                try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
                curLen = 0; saved = nil
            }
            if knownTotal > 0 && curLen == knownTotal {
                if try hashless || fileHash(part) == hash.lowercased() {
                    progress(curLen, knownTotal)
                    return part
                }
                try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
                curLen = 0; saved = nil
            }
            let remaining = knownTotal - curLen
            let segCount = Self.computeSegmentCount(remainingBytes: remaining, maxConnections: maxConnections, minSegmentedBytes: minSegmentedBytes)
            if segCount < 2 {
                return try downloadSingleStream(release: release, part: part, meta: meta, progress: progress)
            }
            var built: [DownloadSegment] = []
            if curLen > 0 { built.append(DownloadSegment(start: 0, end: curLen - 1, done: curLen)) }
            let base = remaining / Int64(segCount)
            let rem = remaining % Int64(segCount)
            var cursor = curLen
            for i in 0..<segCount {
                let len = base + (Int64(i) < rem ? 1 : 0)
                if len <= 0 { continue }
                built.append(DownloadSegment(start: cursor, end: cursor + len - 1, done: 0))
                cursor += len
            }
            segments = built
            startedWithPartial = curLen > 0
        }

        let unfinished = segments.filter { !$0.isComplete }
        if unfinished.isEmpty {
            return try downloadSingleStream(release: release, part: part, meta: meta, progress: progress)
        }
        let needBytes = unfinished.reduce(Int64(0)) { $0 + ($1.length - $1.done) }
        if needBytes > 0,
           let free = try ModFiles.files.attributesOfFileSystem(forPath: part.deletingLastPathComponent().path)[.systemFreeSize] as? NSNumber,
           needBytes > free.int64Value - 64 * 1048576 {
            throw ModError.message(hubText("存储空间不足"))
        }

        let stateLock = NSLock()
        let progressEmitLock = NSLock()
        var activeEtag = saved?["etag"] as? String
        var hasCurrentUrlEtag = (saved?["url"] as? String) == release.downloadUrl && ModDownloadTransfer.strong(activeEtag)
        var fileDoneBytes = segments.reduce(Int64(0)) { $0 + $1.done }
        var maxEmittedBytes = fileDoneBytes
        var bytesSinceMeta: Int64 = 0
        var lastProgressEmit = Date.distantPast
        var fileAborted = false
        var needsCleanRestart = false
        var firstError: Error?
        var activeSubTasks = 1
        var fileTasks: [ObjectIdentifier: URLSessionTask] = [:]
        var sharedFd: Int32 = -1

        func isFileStopped() -> Bool {
            if self.isCancelled() { return true }
            stateLock.lock(); defer { stateLock.unlock() }
            return fileAborted
        }
        func abortFile() {
            stateLock.lock()
            fileAborted = true
            let tasks = Array(fileTasks.values)
            fileTasks.removeAll()
            stateLock.unlock()
            for task in tasks { task.cancel() }
        }
        func registerFileTask(_ task: URLSessionTask) {
            stateLock.lock()
            let stop = fileAborted
            if !stop { fileTasks[ObjectIdentifier(task)] = task }
            stateLock.unlock()
            if stop { task.cancel(); return }
            self.registerTask(task)
        }
        func unregisterFileTask(_ task: URLSessionTask) {
            stateLock.lock(); fileTasks.removeValue(forKey: ObjectIdentifier(task)); stateLock.unlock()
            self.unregisterTask(task)
        }
        func snapshotMeta(segmented: Bool) {
            stateLock.lock()
            let etag = activeEtag
            let segSnapshot = segments.map { DownloadSegment(start: $0.start, end: $0.end, done: $0.done) }
            stateLock.unlock()
            try? self.writeSegmentMeta(meta: meta, url: release.downloadUrl, etag: etag, total: knownTotal, sha256: hash, segmented: segmented, segments: segmented ? segSnapshot : [])
        }
        func ensureOpenFd() throws -> Int32 {
            stateLock.lock(); defer { stateLock.unlock() }
            if sharedFd >= 0 { return sharedFd }
            let fd = Darwin.open(part.path, O_RDWR | O_CREAT, 0o644)
            guard fd >= 0 else { throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno)) }
            sharedFd = fd
            return fd
        }
        func closeFd(sync: Bool) {
            stateLock.lock()
            let fd = sharedFd
            sharedFd = -1
            stateLock.unlock()
            if fd >= 0 {
                if sync { _ = Darwin.fsync(fd) }
                Darwin.close(fd)
            }
        }
        func emitMonotonicProgress(force: Bool = false) {
            progressEmitLock.lock()
            defer { progressEmitLock.unlock() }
            stateLock.lock()
            let now = Date()
            let currentDone = min(fileDoneBytes, knownTotal)
            var emitDone: Int64?
            if force || now.timeIntervalSince(lastProgressEmit) >= 0.08 || currentDone >= knownTotal {
                if currentDone > maxEmittedBytes {
                    maxEmittedBytes = currentDone
                    lastProgressEmit = now
                    emitDone = maxEmittedBytes
                } else if force {
                    lastProgressEmit = now
                    emitDone = maxEmittedBytes
                }
            }
            stateLock.unlock()
            if let emitDone { progress(emitDone, knownTotal) }
        }
        func recordDelta(_ delta: Int64) {
            stateLock.lock()
            fileDoneBytes += delta
            bytesSinceMeta += delta
            let now = Date()
            let shouldEmit = now.timeIntervalSince(lastProgressEmit) >= 0.08 || fileDoneBytes >= knownTotal
            let shouldPersist = bytesSinceMeta >= Self.segmentMetaPersistBytes
            if shouldPersist { bytesSinceMeta = 0 }
            stateLock.unlock()
            if shouldPersist { snapshotMeta(segmented: true) }
            if shouldEmit { emitMonotonicProgress() }
        }

        let localGroup: DispatchGroup?
        let targetQueue: OperationQueue?
        let targetGroup: DispatchGroup?
        if let externalQueue, let externalGroup {
            localGroup = nil
            targetQueue = externalQueue; targetGroup = externalGroup
        } else if maxConnections > 1 {
            let q = OperationQueue()
            q.maxConcurrentOperationCount = maxConnections
            localGroup = DispatchGroup()
            targetQueue = q; targetGroup = localGroup
        } else {
            localGroup = nil
            targetQueue = nil; targetGroup = nil
        }

        var syncResult: Result<URL, Error>?
        let finishFile: (Result<URL, Error>) -> Void = { result in
            if let asyncCompletion {
                asyncCompletion(result)
            } else {
                syncResult = result
            }
        }

        func runSegmentWithRetries(_ seg: DownloadSegment,
                                   initialStallPolicy: LowSpeedStallPolicy? = nil,
                                   initialStallReconnects: Int = 0) throws {
            let stallPolicy = initialStallPolicy ?? LowSpeedStallPolicy()
            var stallReconnects = initialStallReconnects
            var lastErr: Error = ModError.message(hubText("下载失败，请检查网络与可用空间"))
            var attempt = 0
            while attempt < 8 {
                if isFileStopped() { throw CancellationError() }
                if seg.isComplete { return }
                let fd = try ensureOpenFd()
                stateLock.lock()
                let doneBefore = seg.done
                let reqStart = seg.start + seg.done
                let reqEnd = seg.end
                let etag = activeEtag
                let sendIfRange = hasCurrentUrlEtag && ModDownloadTransfer.strong(etag)
                stateLock.unlock()
                let transfer = ModSegmentTransfer(
                    urlString: release.downloadUrl,
                    fd: fd,
                    reqStart: reqStart,
                    reqEnd: reqEnd,
                    expectedTotal: knownTotal,
                    ifRange: sendIfRange ? etag : nil,
                    expectedEtag: hashless ? etag : nil,
                    stallPolicy: stallPolicy,
                    allowLowSpeedAbort: stallReconnects < LowSpeedStallPolicy.maxStallReconnects,
                    cancelled: isFileStopped,
                    onBytes: { count in
                        stateLock.lock(); seg.done += count; stateLock.unlock()
                        recordDelta(count)
                    }
                )
                var taskRef: URLSessionTask?
                do {
                    let outcome = try transfer.run { task in taskRef = task; registerFileTask(task) }
                    if let taskRef { unregisterFileTask(taskRef) }
                    switch outcome {
                    case .partialComplete(let respEtag):
                        if let respEtag, !respEtag.isEmpty {
                            stateLock.lock()
                            if !hasCurrentUrlEtag {
                                activeEtag = respEtag
                                if ModDownloadTransfer.strong(respEtag) { hasCurrentUrlEtag = true }
                            }
                            stateLock.unlock()
                        }
                        snapshotMeta(segmented: true)
                        return
                    case .restartFull:
                        stateLock.lock(); needsCleanRestart = true; stateLock.unlock()
                        abortFile()
                        return
                    }
                } catch {
                    if let taskRef { unregisterFileTask(taskRef) }
                    if error is ModDownloadStallError { _ = Darwin.fsync(fd) }
                    snapshotMeta(segmented: true)
                    if isFileStopped() { throw CancellationError() }
                    stateLock.lock()
                    let advanced = max(0, seg.done - doneBefore)
                    stateLock.unlock()
                    if error is ModDownloadStallError {
                        if stallPolicy.lastConnectionRecovered && advanced >= LowSpeedStallPolicy.progressRetryResetBytes {
                            attempt = 0
                            stallReconnects = 0
                        }
                        stallReconnects += 1
                        for _ in 0..<2 {
                            if isFileStopped() { throw CancellationError() }
                            Thread.sleep(forTimeInterval: 0.2)
                        }
                        continue
                    }
                    lastErr = error
                    if advanced >= LowSpeedStallPolicy.progressRetryResetBytes {
                        attempt = 0
                        for _ in 0..<5 {
                            if isFileStopped() { throw CancellationError() }
                            Thread.sleep(forTimeInterval: 0.2)
                        }
                    } else {
                        if attempt < 7 {
                            for _ in 0..<(min(attempt + 1, 5) * 5) {
                                if isFileStopped() { throw CancellationError() }
                                Thread.sleep(forTimeInterval: 0.2)
                            }
                        }
                        attempt += 1
                    }
                }
            }
            if !seg.isComplete { throw lastErr }
        }

        func onTaskDone(_ error: Error?) {
            stateLock.lock()
            if let error, !needsCleanRestart, firstError == nil {
                firstError = error
            }
            let shouldAbort = error != nil && !needsCleanRestart
            activeSubTasks -= 1
            let remainingTasks = activeSubTasks
            let restart = needsCleanRestart
            let recordedErr = firstError
            stateLock.unlock()

            if shouldAbort { abortFile() }
            if remainingTasks != 0 { return }

            closeFd(sync: recordedErr == nil && !restart && !self.isCancelled())
            if self.isCancelled() {
                snapshotMeta(segmented: true)
                finishFile(.failure(CancellationError()))
                return
            }
            if restart {
                try? ModFiles.removeIfPresent(part); try? ModFiles.removeIfPresent(meta)
                do {
                    let url = try self.downloadSingleStream(release: release, part: part, meta: meta, progress: progress)
                    finishFile(.success(url))
                } catch {
                    finishFile(.failure(error))
                }
                return
            }
            if let recordedErr {
                snapshotMeta(segmented: true)
                finishFile(.failure(recordedErr))
                return
            }
            do {
                guard segments.allSatisfy(\.isComplete), ModFiles.fileSize(part) == knownTotal else {
                    throw ModError.message(hubText("下载文件大小不匹配"))
                }
                if !hashless {
                    let actual = try self.fileHash(part)
                    if actual != hash.lowercased() {
                        try? ModFiles.removeIfPresent(part); try? ModFiles.removeIfPresent(meta)
                        if startedWithPartial {
                            let url = try self.downloadSingleStream(release: release, part: part, meta: meta, progress: progress)
                            finishFile(.success(url))
                            return
                        }
                        throw ModError.message(hubText("SHA-256 校验失败"))
                    }
                }
                snapshotMeta(segmented: false)
                stateLock.lock()
                fileDoneBytes = knownTotal
                stateLock.unlock()
                emitMonotonicProgress(force: true)
                finishFile(.success(part))
            } catch {
                finishFile(.failure(error))
            }
        }

        func spawnRemaining(_ rest: [DownloadSegment]) {
            for seg in rest {
                stateLock.lock(); activeSubTasks += 1; stateLock.unlock()
                let work = {
                    var err: Error?
                    do { try runSegmentWithRetries(seg) } catch { err = error }
                    onTaskDone(err)
                }
                if let targetQueue, let targetGroup {
                    targetGroup.enter()
                    targetQueue.addOperation {
                        defer { targetGroup.leave() }
                        work()
                    }
                } else {
                    work()
                }
            }
        }

        let probeSeg = unfinished[0]
        let restSegs = Array(unfinished.dropFirst())

        if alreadySegmented {
            // Ensure segmented meta & open fd ready before spawning all unfinished segments
            snapshotMeta(segmented: true)
            _ = try ensureOpenFd()
            spawnRemaining(restSegs)
            var err: Error?
            do { try runSegmentWithRetries(probeSeg) } catch { err = error }
            onTaskDone(err)
            if let localGroup { localGroup.wait() }
            if asyncCompletion != nil { return nil }
            switch syncResult {
            case .success(let url): return url
            case .failure(let error): throw error
            case nil: throw ModError.message(hubText("下载失败，请检查网络与可用空间"))
            }
        }

        // Probe first unfinished segment before committing segmented mode!
        let probeStart = probeSeg.start + probeSeg.done
        let probeEnd = probeSeg.end
        let probeIfRange = (startedWithPartial && hasCurrentUrlEtag) ? activeEtag : nil
        let probeStallPolicy = LowSpeedStallPolicy()
        var spawnedSiblings = false
        let probe = ModProbeSegmentTransfer(
            urlString: release.downloadUrl,
            part: part,
            reqStart: probeStart,
            reqEnd: probeEnd,
            expectedTotal: knownTotal,
            ifRange: probeIfRange,
            hashless: hashless,
            resumeEtag: startedWithPartial ? activeEtag : nil,
            stallPolicy: probeStallPolicy,
            cancelled: isFileStopped,
            onPartialConfirmed: { respEtag in
                stateLock.lock()
                if let respEtag, !respEtag.isEmpty { activeEtag = respEtag }
                if ModDownloadTransfer.strong(respEtag) { hasCurrentUrlEtag = true }
                stateLock.unlock()
                // Write segmented meta atomically BEFORE opening/writing part!
                snapshotMeta(segmented: true)
                let fd = try ensureOpenFd()
                spawnedSiblings = true
                spawnRemaining(restSegs)
                return fd
            },
            onPartialBytes: { count in
                stateLock.lock(); probeSeg.done += count; stateLock.unlock()
                recordDelta(count)
            },
            onFull200Confirmed: { respEtag, total in
                try? self.writeSegmentMeta(meta: meta, url: release.downloadUrl, etag: respEtag, total: total, sha256: hash, segmented: false, segments: [])
            },
            onFull200Progress: { done, total in
                progress(done, total)
            }
        )
        var probeTaskRef: URLSessionTask?
        do {
            let outcome = try probe.run { task in probeTaskRef = task; registerFileTask(task) }
            if let probeTaskRef { unregisterFileTask(probeTaskRef) }
            switch outcome {
            case .full200Complete(let written, let respTotal, let inlineSha256):
                let expected = release.expectedSize > 0 ? release.expectedSize : respTotal
                if expected > 0 && written != expected {
                    return try downloadSingleStream(
                        release: release,
                        part: part,
                        meta: meta,
                        progress: progress,
                        initialRangeUnsupported: probe.serverDisabledRanges
                    )
                }
                if !hashless {
                    let actualHash: String
                    if let inlineSha256, ModFiles.fileSize(part) == written {
                        actualHash = inlineSha256
                    } else {
                        actualHash = try fileHash(part)
                    }
                    if actualHash != hash.lowercased() {
                        try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(meta)
                        throw ModError.message(hubText("SHA-256 校验失败"))
                    }
                }
                progress(written, expected > 0 ? expected : written)
                return part
            case .fallbackSingleStream:
                return try downloadSingleStream(
                    release: release,
                    part: part,
                    meta: meta,
                    progress: progress,
                    initialRangeUnsupported: probe.serverDisabledRanges
                )
            case .partialComplete:
                snapshotMeta(segmented: true)
                onTaskDone(nil)
            }
        } catch {
            if let probeTaskRef { unregisterFileTask(probeTaskRef) }
            if spawnedSiblings {
                // Retry remaining bytes of probeSeg before exiting task
                let isStall = error is ModDownloadStallError
                if isStall, let fd = try? ensureOpenFd() {
                    _ = Darwin.fsync(fd)
                }
                snapshotMeta(segmented: true)
                var retryErr: Error?
                if !isFileStopped() && !probeSeg.isComplete {
                    if isStall {
                        for _ in 0..<2 {
                            if isFileStopped() { retryErr = CancellationError(); break }
                            Thread.sleep(forTimeInterval: 0.2)
                        }
                    }
                    if retryErr == nil {
                        do {
                            try runSegmentWithRetries(
                                probeSeg,
                                initialStallPolicy: isStall ? probeStallPolicy : nil,
                                initialStallReconnects: isStall ? 1 : 0
                            )
                        } catch { retryErr = error }
                    }
                } else {
                    retryErr = error
                }
                onTaskDone(retryErr)
            } else {
                closeFd(sync: false)
                if isCancelled() { throw CancellationError() }
                // Probe failed before starting segmented mode -> fall back cleanly to single-stream retry loop
                if error is ModDownloadStallError {
                    for _ in 0..<2 { try checkCancelled(); Thread.sleep(forTimeInterval: 0.2) }
                    return try downloadSingleStream(
                        release: release,
                        part: part,
                        meta: meta,
                        progress: progress,
                        initialStallPolicy: probeStallPolicy,
                        initialStallReconnects: 1,
                        initialRangeUnsupported: probe.serverDisabledRanges
                    )
                }
                return try downloadSingleStream(
                    release: release,
                    part: part,
                    meta: meta,
                    progress: progress,
                    initialRangeUnsupported: probe.serverDisabledRanges
                )
            }
        }

        if let localGroup { localGroup.wait() }
        if asyncCompletion != nil { return nil }
        switch syncResult {
        case .success(let url): return url
        case .failure(let error): throw error
        case nil: throw ModError.message(hubText("下载失败，请检查网络与可用空间"))
        }
    }

    private func writeSegmentMeta(meta: URL, url: String, etag: String?, total: Int64, sha256: String,
                                  segmented: Bool, segments: [DownloadSegment]) throws {
        var json: [String: Any] = ["url": url, "totalBytes": total]
        if let etag, !etag.isEmpty { json["etag"] = etag }
        if !sha256.isEmpty { json["sha256"] = sha256 }
        if segmented && !segments.isEmpty {
            json["segmented"] = true
            json["segments"] = segments.map { [$0.start, $0.end, $0.done] }
        }
        try JSONSerialization.data(withJSONObject: json).write(to: meta, options: .atomic)
    }
    private func fileHash(_ file: URL) throws -> String {
        lock.lock()
        diskHashReads += 1
        lock.unlock()
        let input = try FileHandle(forReadingFrom: file)
        defer { try? input.close() }
        var hash = SHA256()
        while true {
            try checkCancelled()
            let data = try input.read(upToCount: 1048576) ?? Data()
            if data.isEmpty { break }; hash.update(data: data)
        }
        return hash.finalize().map { String(format: "%02x", $0) }.joined()
    }
}

private enum ModDownloadStallError: Error {
    case lowSpeed
}

private final class LowSpeedStallPolicy {
    static let lowSpeedThresholdBps: Int64 = 16 * 1024
    static let recoverySpeedBps: Int64 = 32 * 1024
    static let recoveryMinBytes: Int64 = 128 * 1024
    static let rampUpGraceMs: Int64 = 5_000
    static let sampleWindowMs: Int64 = 1_000
    static let stallWindowsMs: [Int64] = [15_000, 30_000, 60_000]
    static let maxStallReconnects: Int = 64
    static let progressRetryResetBytes: Int64 = 1024 * 1024
    static let monitorQueue = DispatchQueue(label: "io.github.alicehub.download-stall-monitor", qos: .utility)

    private let lock = NSLock()
    private var consecutiveUnrecoveredStalls: Int = 0
    private var connectionEnabled: Bool = false
    private var connectionStartMs: Int64 = 0
    private var connectionBytes: Int64 = 0
    private var connectionRecovered: Bool = false
    private var windowStartMs: Int64 = 0
    private var windowBytes: Int64 = 0
    private var inLowSpeed: Bool = false
    private var lowSpeedSinceMs: Int64 = 0
    private var lowSpeedBytes: Int64 = 0
    private var consecutiveHealthyWindows: Int = 0
    private var pendingRecovery: Bool = false
    private var lastSampleMs: Int64 = 0
    private var stallFiredForConnection: Bool = false

    static func monotonicMs() -> Int64 {
        Int64(DispatchTime.now().uptimeNanoseconds / 1_000_000)
    }

    var isEnabledForCurrentConnection: Bool {
        lock.lock(); defer { lock.unlock() }
        return connectionEnabled
    }

    var lastConnectionRecovered: Bool {
        lock.lock(); defer { lock.unlock() }
        return connectionRecovered
    }

    func startConnection(nowMs: Int64 = LowSpeedStallPolicy.monotonicMs(), enabled: Bool) {
        lock.lock(); defer { lock.unlock() }
        connectionEnabled = enabled && consecutiveUnrecoveredStalls < Self.stallWindowsMs.count
        connectionStartMs = nowMs
        connectionBytes = 0
        connectionRecovered = false
        windowStartMs = nowMs
        windowBytes = 0
        inLowSpeed = false
        lowSpeedSinceMs = 0
        lowSpeedBytes = 0
        consecutiveHealthyWindows = 0
        pendingRecovery = false
        lastSampleMs = nowMs
        stallFiredForConnection = false
    }

    func recordSample(bytesRead: Int64, nowMs: Int64 = LowSpeedStallPolicy.monotonicMs()) -> Bool {
        lock.lock(); defer { lock.unlock() }
        let ts = nowMs >= lastSampleMs ? nowMs : lastSampleMs
        lastSampleMs = ts
        if bytesRead > 0 {
            connectionBytes += bytesRead
            windowBytes += bytesRead
        }
        let windowElapsed = ts - windowStartMs
        guard windowElapsed >= Self.sampleWindowMs else { return false }

        let windowBps = (windowBytes * 1000) / windowElapsed
        let windowQualifiesForRecovery = windowBps >= Self.recoverySpeedBps && connectionBytes >= Self.recoveryMinBytes
        let graceEndMs = connectionStartMs + Self.rampUpGraceMs
        var triggered = false
        if connectionEnabled && !stallFiredForConnection && ts > graceEndMs {
            if !inLowSpeed {
                if windowBps < Self.lowSpeedThresholdBps {
                    inLowSpeed = true
                    if windowStartMs < graceEndMs {
                        lowSpeedSinceMs = graceEndMs
                        lowSpeedBytes = (windowBytes * (ts - graceEndMs)) / windowElapsed
                    } else {
                        lowSpeedSinceMs = windowStartMs
                        lowSpeedBytes = windowBytes
                    }
                    consecutiveHealthyWindows = 0
                    pendingRecovery = false
                }
            } else {
                lowSpeedBytes += windowBytes
                let lowDurationMs = ts - lowSpeedSinceMs
                let sustainedBps = lowDurationMs > 0 ? (lowSpeedBytes * 1000) / lowDurationMs : 0
                if windowBps >= Self.lowSpeedThresholdBps {
                    consecutiveHealthyWindows += 1
                    if windowQualifiesForRecovery {
                        pendingRecovery = true
                    }
                } else {
                    consecutiveHealthyWindows = 0
                    pendingRecovery = false
                }
                if sustainedBps >= Self.lowSpeedThresholdBps || consecutiveHealthyWindows >= 2 {
                    inLowSpeed = false
                    lowSpeedSinceMs = 0
                    lowSpeedBytes = 0
                    consecutiveHealthyWindows = 0
                }
            }
        }

        if !inLowSpeed {
            if !connectionRecovered && (pendingRecovery || windowQualifiesForRecovery) {
                connectionRecovered = true
                consecutiveUnrecoveredStalls = 0
            }
            pendingRecovery = false
        }

        if connectionEnabled && !stallFiredForConnection && inLowSpeed {
            let idx = min(consecutiveUnrecoveredStalls, Self.stallWindowsMs.count - 1)
            let activeWindowMs = Self.stallWindowsMs[idx]
            if ts - lowSpeedSinceMs >= activeWindowMs {
                stallFiredForConnection = true
                consecutiveUnrecoveredStalls += 1
                triggered = true
            }
        }

        windowStartMs = ts
        windowBytes = 0
        return triggered
    }
}

private final class LowSpeedStallTimer {
    private let lock = NSLock()
    private var timer: DispatchSourceTimer?
    private var stopped = false

    func start(interval: TimeInterval = 1.0, queue: DispatchQueue, handler: @escaping () -> Void) {
        lock.lock()
        defer { lock.unlock() }
        guard !stopped, timer == nil else { return }
        let source = DispatchSource.makeTimerSource(queue: queue)
        source.schedule(deadline: .now() + interval, repeating: interval, leeway: .milliseconds(200))
        source.setEventHandler(handler: handler)
        timer = source
        source.resume()
    }

    func stop() {
        lock.lock()
        stopped = true
        let source = timer
        timer = nil
        lock.unlock()
        // `source` is always resumed in `start()` before being assigned, so `cancel()` never runs while suspended.
        source?.cancel()
    }

    deinit {
        stop()
    }
}

private final class ModDownloadTransfer: NSObject, URLSessionDataDelegate {
    let part: URL
    let release: ModReleaseEntry
    let saved: [String: Any]?
    let stallPolicy: LowSpeedStallPolicy
    let allowLowSpeedAbort: Bool
    let initialRangeUnsupported: Bool
    let cancelled: () -> Bool
    let progress: (Int64, Int64) -> Void
    let done = DispatchSemaphore(value: 0)
    private let stateLock = NSLock()
    private let stallTimer = LowSpeedStallTimer()
    private weak var currentTask: URLSessionTask?
    private var isFinished = false
    private var reachedExpectedEnd = false
    private var lowSpeedStalled = false
    private(set) var serverDisabledRanges = false
    private(set) var validatedPartial206 = false
    private(set) var restartedFromZero = false
    private(set) var responseCanSafelyResume = false
    private var inlineHasher: SHA256?
    private(set) var inlineSha256: String?
    var handle: FileHandle?
    var error: Error?
    var received: Int64 = 0
    var total: Int64 = -1
    var rangeHeader: String?
    var ifRangeHeader: String?
    var lastProgressEmit = Date.distantPast
    init(part: URL, release: ModReleaseEntry, saved: [String: Any]?,
         stallPolicy: LowSpeedStallPolicy, allowLowSpeedAbort: Bool,
         initialRangeUnsupported: Bool = false,
         cancelled: @escaping () -> Bool, progress: @escaping (Int64, Int64) -> Void) {
        self.part = part; self.release = release; self.saved = saved
        self.stallPolicy = stallPolicy; self.allowLowSpeedAbort = allowLowSpeedAbort
        self.initialRangeUnsupported = initialRangeUnsupported
        self.cancelled = cancelled; self.progress = progress
    }
    static func strong(_ etag: String?) -> Bool { etag.map { !$0.isEmpty && !$0.trimmingCharacters(in: .whitespaces).lowercased().hasPrefix("w/") } ?? false }
    static func acceptRangesHasToken(_ header: String?, _ token: String) -> Bool {
        guard let header, !header.isEmpty else { return false }
        return header.split(separator: ",").contains {
            $0.trimmingCharacters(in: .whitespaces).caseInsensitiveCompare(token) == .orderedSame
        }
    }
    private func isLowSpeedStalled() -> Bool {
        stateLock.lock(); defer { stateLock.unlock() }
        return lowSpeedStalled
    }
    private func triggerLowSpeedStall(_ task: URLSessionTask?) {
        stateLock.lock()
        let shouldCancel = !isFinished && !reachedExpectedEnd && !lowSpeedStalled
        if shouldCancel { lowSpeedStalled = true }
        stateLock.unlock()
        if shouldCancel {
            stallTimer.stop()
            task?.cancel()
        }
    }
    private func handleStallTimerTick() {
        stateLock.lock()
        let stopTick = isFinished || reachedExpectedEnd || lowSpeedStalled
        let task = currentTask
        stateLock.unlock()
        if stopTick || cancelled() {
            stallTimer.stop()
            return
        }
        if stallPolicy.recordSample(bytesRead: 0) {
            triggerLowSpeedStall(task)
        }
    }
    func run(register: (URLSessionTask) -> Void) throws {
        guard let url = URL(string: release.downloadUrl), ["http", "https"].contains(url.scheme) else { throw ModError.message(hubText("无效下载地址")) }
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 60)
        request.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        received = ModFiles.fileSize(part)
        if received > 0 {
            let range = "bytes=\(received)-"
            rangeHeader = range
            request.setValue(range, forHTTPHeaderField: "Range")
            let sameUrl = (saved?["url"] as? String) == release.downloadUrl
            if sameUrl, let etag = saved?["etag"] as? String, Self.strong(etag) {
                ifRangeHeader = etag
                request.setValue(etag, forHTTPHeaderField: "If-Range")
            }
        }
        let session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)
        defer { stallTimer.stop(); session.invalidateAndCancel() }
        let task = session.dataTask(with: request)
        stateLock.lock(); currentTask = task; stateLock.unlock()
        register(task); task.resume(); done.wait()
        if let error { throw error }
        if total > 0 && received != total { throw ModError.message(hubText("下载文件大小不匹配")) }
    }
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard !cancelled(), let scheme = request.url?.scheme?.lowercased(), ["http", "https"].contains(scheme) else {
            completionHandler(nil)
            return
        }
        var redirected = request
        redirected.cachePolicy = .reloadIgnoringLocalCacheData
        redirected.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        redirected.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        if let rangeHeader { redirected.setValue(rangeHeader, forHTTPHeaderField: "Range") }
        if let ifRangeHeader { redirected.setValue(ifRangeHeader, forHTTPHeaderField: "If-Range") }
        completionHandler(redirected)
    }
    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive response: URLResponse, completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
        do {
            guard !cancelled(), let response = response as? HTTPURLResponse else { throw CancellationError() }
            let etag = response.value(forHTTPHeaderField: "ETag")
            if response.statusCode == 206 {
                let range = response.value(forHTTPHeaderField: "Content-Range") ?? ""
                guard let start = range.modMatch(#"^bytes (\d+)-\d+/\d+$"#), Int64(start) == received,
                      !(release.expectedSha256 ?? "").isEmpty || (received > 0 && Self.strong(etag) && etag == saved?["etag"] as? String) else {
                    try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(part.appendingPathExtension("meta")); throw ModError.message(hubText("下载续传校验失败"))
                }
                total = Int64(range.components(separatedBy: "/").last ?? "") ?? -1
            } else if response.statusCode == 200 {
                if rangeHeader != nil { restartedFromZero = true }
                received = 0; total = response.expectedContentLength
            } else {
                if response.statusCode == 416 { try ModFiles.removeIfPresent(part); try ModFiles.removeIfPresent(part.appendingPathExtension("meta")) }
                throw ModError.message(hubText("下载失败 HTTP %lld", response.statusCode))
            }
            if release.expectedSize >= 0 && total >= 0 && total != release.expectedSize {
                throw ModError.message(hubText("下载文件大小不匹配"))
            }
            if total > received,
               let free = try ModFiles.files.attributesOfFileSystem(forPath: part.deletingLastPathComponent().path)[.systemFreeSize] as? NSNumber,
               total - received > free.int64Value - 64 * 1048576 { throw ModError.message(hubText("存储空间不足")) }
            if !ModFiles.exists(part) { guard ModFiles.files.createFile(atPath: part.path, contents: nil) else { throw ModError.message(hubText("下载失败，请检查网络与可用空间")) } }
            handle = try FileHandle(forWritingTo: part)
            if received == 0 { try handle!.truncate(atOffset: 0) }
            try handle!.seekToEnd()
            let metaEtag = response.statusCode == 206 ? (etag ?? (saved?["etag"] as? String)) : etag
            var json: [String: Any] = ["url": release.downloadUrl, "totalBytes": total]
            if let metaEtag { json["etag"] = metaEtag }
            if let sha = release.expectedSha256 { json["sha256"] = sha }
            try JSONSerialization.data(withJSONObject: json).write(to: part.appendingPathExtension("meta"), options: .atomic)
            let acceptRanges = response.value(forHTTPHeaderField: "Accept-Ranges")?.trimmingCharacters(in: .whitespaces)
            let ifRangeMismatch = ifRangeHeader != nil && Self.strong(etag) && etag != ifRangeHeader
            let effectiveRangeUnsupported: Bool
            if response.statusCode == 206 {
                validatedPartial206 = true
                effectiveRangeUnsupported = false
            } else {
                let disablesRanges = Self.acceptRangesHasToken(acceptRanges, "none") ||
                    (response.statusCode == 200 && rangeHeader != nil && !ifRangeMismatch)
                if disablesRanges { serverDisabledRanges = true }
                effectiveRangeUnsupported = initialRangeUnsupported || disablesRanges
            }
            let acceptsRanges = !effectiveRangeUnsupported && (
                response.statusCode == 206 ||
                Self.acceptRangesHasToken(acceptRanges, "bytes") ||
                ((acceptRanges?.isEmpty ?? true) && total > 0)
            )
            let hash = release.expectedSha256 ?? ""
            let canSafelyResume = (total < 0 || total > received) && acceptsRanges && (!hash.isEmpty || Self.strong(metaEtag))
            responseCanSafelyResume = canSafelyResume
            inlineSha256 = nil
            inlineHasher = (response.statusCode == 200 && !hash.isEmpty) ? SHA256() : nil
            stallPolicy.startConnection(enabled: allowLowSpeedAbort && canSafelyResume)
            if stallPolicy.isEnabledForCurrentConnection {
                stallTimer.start(queue: LowSpeedStallPolicy.monitorQueue) { [weak self] in
                    self?.handleStallTimerTick()
                }
            }
            completionHandler(.allow)
        } catch { self.error = error; completionHandler(.cancel) }
    }
    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        do {
            if isLowSpeedStalled() { return }
            if cancelled() { throw CancellationError() }
            if release.expectedSize >= 0 && Int64(data.count) > release.expectedSize - received {
                throw ModError.message(hubText("下载文件大小不匹配"))
            }
            guard let handle else { throw ModError.message(hubText("写入文件失败")) }
            try handle.write(contentsOf: data)
            inlineHasher?.update(data: data)
            received += Int64(data.count)
            let now = Date()
            let isComplete = total > 0 && received >= total
            if isComplete {
                stateLock.lock(); reachedExpectedEnd = true; stateLock.unlock()
                stallTimer.stop()
            }
            if isComplete || now.timeIntervalSince(lastProgressEmit) >= 0.08 {
                lastProgressEmit = now
                progress(received, total)
            }
            if !isComplete && stallPolicy.recordSample(bytesRead: Int64(data.count)) {
                triggerLowSpeedStall(dataTask)
            }
        } catch { self.error = error; dataTask.cancel() }
    }
    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        stateLock.lock()
        isFinished = true
        let stalled = lowSpeedStalled
        currentTask = nil
        stateLock.unlock()
        stallTimer.stop()
        do { try handle?.synchronize(); try handle?.close() } catch { self.error = self.error ?? error }
        if self.error == nil && stalled {
            self.error = ModDownloadStallError.lowSpeed
        }
        self.error = self.error ?? error
        if self.error == nil {
            if let hasher = inlineHasher {
                inlineSha256 = hasher.finalize().map { String(format: "%02x", $0) }.joined()
            }
            progress(received, total > 0 ? total : received)
        }
        inlineHasher = nil
        done.signal()
    }
}

private final class DownloadSegment {
    let start: Int64
    let end: Int64
    var done: Int64
    var length: Int64 { end - start + 1 }
    var isComplete: Bool { done >= length }
    init(start: Int64, end: Int64, done: Int64) {
        self.start = start; self.end = end; self.done = done
    }
}

private func parseContentRangeTriple(_ header: String) -> (Int64, Int64, Int64)? {
    let trimmed = header.trimmingCharacters(in: .whitespacesAndNewlines)
    guard trimmed.lowercased().hasPrefix("bytes ") else { return nil }
    let body = String(trimmed.dropFirst(6))
    let slashParts = body.split(separator: "/", maxSplits: 1)
    guard slashParts.count == 2 else { return nil }
    let dashParts = slashParts[0].split(separator: "-", maxSplits: 1)
    guard dashParts.count == 2,
          let start = Int64(dashParts[0]),
          let end = Int64(dashParts[1]) else { return nil }
    let total = Int64(slashParts[1]) ?? -1
    return (start, end, total)
}

private func pwriteAll(fd: Int32, data: Data, offset: Int64) throws {
    if data.isEmpty { return }
    try data.withUnsafeBytes { rawBuf in
        guard let base = rawBuf.baseAddress else { return }
        var written = 0
        while written < data.count {
            let n = Darwin.pwrite(fd, base.advanced(by: written), data.count - written, off_t(offset + Int64(written)))
            if n < 0 {
                if errno == EINTR { continue }
                throw NSError(domain: NSPOSIXErrorDomain, code: Int(errno))
            }
            if n == 0 {
                throw ModError.message(hubText("写入文件失败"))
            }
            written += n
        }
    }
}

private final class ModSegmentTransfer: NSObject, URLSessionDataDelegate {
    enum Outcome {
        case partialComplete(etag: String?)
        case restartFull
    }

    let urlString: String
    let fd: Int32
    let reqStart: Int64
    let reqEnd: Int64
    let expectedTotal: Int64
    let ifRange: String?
    let expectedEtag: String?
    let stallPolicy: LowSpeedStallPolicy
    let allowLowSpeedAbort: Bool
    let cancelled: () -> Bool
    let onBytes: (Int64) -> Void
    let done = DispatchSemaphore(value: 0)
    private let stateLock = NSLock()
    private let stallTimer = LowSpeedStallTimer()
    private weak var currentTask: URLSessionTask?
    private var isFinished = false
    private var reachedExpectedEnd = false
    private var lowSpeedStalled = false
    var writePos: Int64
    var remaining: Int64
    var respEtag: String?
    var outcome: Outcome? = nil
    var error: Error?
    var rangeHeader: String

    init(urlString: String, fd: Int32, reqStart: Int64, reqEnd: Int64, expectedTotal: Int64,
         ifRange: String?, expectedEtag: String?,
         stallPolicy: LowSpeedStallPolicy, allowLowSpeedAbort: Bool,
         cancelled: @escaping () -> Bool,
         onBytes: @escaping (Int64) -> Void) {
        self.urlString = urlString
        self.fd = fd
        self.reqStart = reqStart
        self.reqEnd = reqEnd
        self.expectedTotal = expectedTotal
        self.ifRange = ifRange
        self.expectedEtag = expectedEtag
        self.stallPolicy = stallPolicy
        self.allowLowSpeedAbort = allowLowSpeedAbort
        self.cancelled = cancelled
        self.onBytes = onBytes
        self.writePos = reqStart
        self.remaining = reqEnd - reqStart + 1
        self.rangeHeader = "bytes=\(reqStart)-\(reqEnd)"
    }

    private func isLowSpeedStalled() -> Bool {
        stateLock.lock(); defer { stateLock.unlock() }
        return lowSpeedStalled
    }

    private func triggerLowSpeedStall(_ task: URLSessionTask?) {
        stateLock.lock()
        let shouldCancel = !isFinished && !reachedExpectedEnd && !lowSpeedStalled
        if shouldCancel { lowSpeedStalled = true }
        stateLock.unlock()
        if shouldCancel {
            stallTimer.stop()
            task?.cancel()
        }
    }

    private func handleStallTimerTick() {
        stateLock.lock()
        let stopTick = isFinished || reachedExpectedEnd || lowSpeedStalled
        let task = currentTask
        stateLock.unlock()
        if stopTick || cancelled() {
            stallTimer.stop()
            return
        }
        if stallPolicy.recordSample(bytesRead: 0) {
            triggerLowSpeedStall(task)
        }
    }

    func run(register: (URLSessionTask) -> Void) throws -> Outcome {
        guard let url = URL(string: urlString), ["http", "https"].contains(url.scheme) else {
            throw ModError.message(hubText("无效下载地址"))
        }
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 60)
        request.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        request.setValue(rangeHeader, forHTTPHeaderField: "Range")
        if let ifRange { request.setValue(ifRange, forHTTPHeaderField: "If-Range") }
        let session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)
        defer { stallTimer.stop(); session.invalidateAndCancel() }
        let task = session.dataTask(with: request)
        stateLock.lock(); currentTask = task; stateLock.unlock()
        register(task); task.resume(); done.wait()
        if let error { throw error }
        if case .restartFull = outcome { return .restartFull }
        guard case .partialComplete(let etag) = outcome, remaining == 0 else {
            throw ModError.message(hubText("下载分片提前结束"))
        }
        return .partialComplete(etag: etag)
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard !cancelled(), let scheme = request.url?.scheme?.lowercased(), ["http", "https"].contains(scheme) else {
            completionHandler(nil); return
        }
        var redirected = request
        redirected.cachePolicy = .reloadIgnoringLocalCacheData
        redirected.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        redirected.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        redirected.setValue(rangeHeader, forHTTPHeaderField: "Range")
        if let ifRange { redirected.setValue(ifRange, forHTTPHeaderField: "If-Range") }
        completionHandler(redirected)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive response: URLResponse,
                    completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
        guard !cancelled(), let http = response as? HTTPURLResponse else {
            self.error = CancellationError(); completionHandler(.cancel); return
        }
        let etag = http.value(forHTTPHeaderField: "ETag")
        if http.statusCode == 206 {
            let cr = http.value(forHTTPHeaderField: "Content-Range") ?? ""
            guard let (s, e, t) = parseContentRangeTriple(cr),
                  s == reqStart, e == reqEnd, t <= 0 || t == expectedTotal else {
                self.outcome = .restartFull; completionHandler(.cancel); return
            }
            if let expectedEtag, !(ModDownloadTransfer.strong(etag) && etag == expectedEtag) {
                self.outcome = .restartFull; completionHandler(.cancel); return
            }
            self.respEtag = etag
            self.outcome = .partialComplete(etag: etag)
            stallPolicy.startConnection(enabled: allowLowSpeedAbort)
            if stallPolicy.isEnabledForCurrentConnection {
                stallTimer.start(queue: LowSpeedStallPolicy.monitorQueue) { [weak self] in
                    self?.handleStallTimerTick()
                }
            }
            completionHandler(.allow)
        } else if http.statusCode == 200 || http.statusCode == 416 {
            self.outcome = .restartFull
            completionHandler(.cancel)
        } else {
            self.error = ModError.message(hubText("下载失败 HTTP %lld", http.statusCode))
            completionHandler(.cancel)
        }
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        do {
            if isLowSpeedStalled() { return }
            if cancelled() { throw CancellationError() }
            let count = Int64(data.count)
            guard count <= remaining else { throw ModError.message(hubText("下载分片大小不匹配")) }
            try pwriteAll(fd: fd, data: data, offset: writePos)
            writePos += count
            remaining -= count
            onBytes(count)
            if remaining == 0 {
                stateLock.lock(); reachedExpectedEnd = true; stateLock.unlock()
                stallTimer.stop()
            } else if stallPolicy.recordSample(bytesRead: count) {
                triggerLowSpeedStall(dataTask)
            }
        } catch {
            self.error = error; dataTask.cancel()
        }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        stateLock.lock()
        isFinished = true
        let stalled = lowSpeedStalled
        currentTask = nil
        stateLock.unlock()
        stallTimer.stop()
        if self.error == nil, case .restartFull = outcome {
            // Intentional cancel for full restart
        } else if self.error == nil && stalled {
            self.error = ModDownloadStallError.lowSpeed
        } else if self.error == nil {
            self.error = error
        }
        done.signal()
    }
}

private final class ModProbeSegmentTransfer: NSObject, URLSessionDataDelegate {
    enum Outcome {
        case partialComplete
        case full200Complete(written: Int64, total: Int64, inlineSha256: String?)
        case fallbackSingleStream
    }

    let urlString: String
    let part: URL
    let reqStart: Int64
    let reqEnd: Int64
    let expectedTotal: Int64
    let ifRange: String?
    let hashless: Bool
    let resumeEtag: String?
    let stallPolicy: LowSpeedStallPolicy
    let cancelled: () -> Bool
    let onPartialConfirmed: (String?) throws -> Int32
    let onPartialBytes: (Int64) -> Void
    let onFull200Confirmed: (String?, Int64) -> Void
    let onFull200Progress: (Int64, Int64) -> Void
    let done = DispatchSemaphore(value: 0)
    let rangeHeader: String

    private let stateLock = NSLock()
    private let stallTimer = LowSpeedStallTimer()
    private weak var currentTask: URLSessionTask?
    private var isFinished = false
    private var reachedExpectedEnd = false
    private var lowSpeedStalled = false
    private(set) var serverDisabledRanges = false

    var mode: Int = 0 // 0 = undecided, 1 = partial, 2 = full200, 3 = fallback
    var fd: Int32 = -1
    var writePos: Int64
    var remaining: Int64
    var fullHandle: FileHandle?
    var fullWritten: Int64 = 0
    var fullTotal: Int64 = -1
    private var fullHasher: SHA256?
    private var fullInlineSha256: String?
    var lastFullProgressEmit = Date.distantPast
    var error: Error?

    init(urlString: String, part: URL, reqStart: Int64, reqEnd: Int64, expectedTotal: Int64,
         ifRange: String?, hashless: Bool, resumeEtag: String?,
         stallPolicy: LowSpeedStallPolicy,
         cancelled: @escaping () -> Bool,
         onPartialConfirmed: @escaping (String?) throws -> Int32,
         onPartialBytes: @escaping (Int64) -> Void,
         onFull200Confirmed: @escaping (String?, Int64) -> Void,
         onFull200Progress: @escaping (Int64, Int64) -> Void) {
        self.urlString = urlString
        self.part = part
        self.reqStart = reqStart
        self.reqEnd = reqEnd
        self.expectedTotal = expectedTotal
        self.ifRange = ifRange
        self.hashless = hashless
        self.resumeEtag = resumeEtag
        self.stallPolicy = stallPolicy
        self.cancelled = cancelled
        self.onPartialConfirmed = onPartialConfirmed
        self.onPartialBytes = onPartialBytes
        self.onFull200Confirmed = onFull200Confirmed
        self.onFull200Progress = onFull200Progress
        self.writePos = reqStart
        self.remaining = reqEnd - reqStart + 1
        self.rangeHeader = "bytes=\(reqStart)-\(reqEnd)"
    }

    private func isLowSpeedStalled() -> Bool {
        stateLock.lock(); defer { stateLock.unlock() }
        return lowSpeedStalled
    }

    private func triggerLowSpeedStall(_ task: URLSessionTask?) {
        stateLock.lock()
        let shouldCancel = !isFinished && !reachedExpectedEnd && !lowSpeedStalled
        if shouldCancel { lowSpeedStalled = true }
        stateLock.unlock()
        if shouldCancel {
            stallTimer.stop()
            task?.cancel()
        }
    }

    private func handleStallTimerTick() {
        stateLock.lock()
        let stopTick = isFinished || reachedExpectedEnd || lowSpeedStalled
        let task = currentTask
        stateLock.unlock()
        if stopTick || cancelled() {
            stallTimer.stop()
            return
        }
        if stallPolicy.recordSample(bytesRead: 0) {
            triggerLowSpeedStall(task)
        }
    }

    func run(register: (URLSessionTask) -> Void) throws -> Outcome {
        guard let url = URL(string: urlString), ["http", "https"].contains(url.scheme) else {
            throw ModError.message(hubText("无效下载地址"))
        }
        var request = URLRequest(url: url, cachePolicy: .reloadIgnoringLocalCacheData, timeoutInterval: 60)
        request.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        request.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        request.setValue(rangeHeader, forHTTPHeaderField: "Range")
        if let ifRange { request.setValue(ifRange, forHTTPHeaderField: "If-Range") }
        let session = URLSession(configuration: .ephemeral, delegate: self, delegateQueue: nil)
        defer { stallTimer.stop(); session.invalidateAndCancel() }
        let task = session.dataTask(with: request)
        stateLock.lock(); currentTask = task; stateLock.unlock()
        register(task); task.resume(); done.wait()
        if mode == 3 { return .fallbackSingleStream }
        if let error { throw error }
        if mode == 2 { return .full200Complete(written: fullWritten, total: fullTotal, inlineSha256: fullInlineSha256) }
        guard mode == 1, remaining == 0 else { throw ModError.message(hubText("下载分片提前结束")) }
        return .partialComplete
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard !cancelled(), let scheme = request.url?.scheme?.lowercased(), ["http", "https"].contains(scheme) else {
            completionHandler(nil); return
        }
        var redirected = request
        redirected.cachePolicy = .reloadIgnoringLocalCacheData
        redirected.setValue("AliceHub", forHTTPHeaderField: "User-Agent")
        redirected.setValue("identity", forHTTPHeaderField: "Accept-Encoding")
        redirected.setValue(rangeHeader, forHTTPHeaderField: "Range")
        if let ifRange { redirected.setValue(ifRange, forHTTPHeaderField: "If-Range") }
        completionHandler(redirected)
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive response: URLResponse,
                    completionHandler: @escaping (URLSession.ResponseDisposition) -> Void) {
        do {
            guard !cancelled(), let http = response as? HTTPURLResponse else { throw CancellationError() }
            let etag = http.value(forHTTPHeaderField: "ETag")
            if http.statusCode == 206 {
                let cr = http.value(forHTTPHeaderField: "Content-Range") ?? ""
                let parsed = parseContentRangeTriple(cr)
                let validRange = parsed.map { $0.0 == reqStart && $0.1 == reqEnd && ($0.2 <= 0 || $0.2 == expectedTotal) } ?? false
                let hashlessSafe = !hashless || (ModDownloadTransfer.strong(etag) && (resumeEtag == nil || etag == resumeEtag))
                if validRange && hashlessSafe {
                    fd = try onPartialConfirmed(etag)
                    mode = 1
                    stallPolicy.startConnection(enabled: true)
                    if stallPolicy.isEnabledForCurrentConnection {
                        stallTimer.start(queue: LowSpeedStallPolicy.monitorQueue) { [weak self] in
                            self?.handleStallTimerTick()
                        }
                    }
                    completionHandler(.allow)
                } else {
                    mode = 3
                    completionHandler(.cancel)
                }
            } else if http.statusCode == 200 {
                fullTotal = http.expectedContentLength > 0 ? http.expectedContentLength : expectedTotal
                if expectedTotal > 0 && http.expectedContentLength > 0 && http.expectedContentLength != expectedTotal {
                    throw ModError.message(hubText("下载文件大小不匹配"))
                }
                if !ModFiles.exists(part) {
                    guard ModFiles.files.createFile(atPath: part.path, contents: nil) else {
                        throw ModError.message(hubText("下载失败，请检查网络与可用空间"))
                    }
                }
                fullHandle = try FileHandle(forWritingTo: part)
                try fullHandle!.truncate(atOffset: 0)
                fullWritten = 0
                fullInlineSha256 = nil
                fullHasher = hashless ? nil : SHA256()
                onFull200Confirmed(etag, fullTotal)
                mode = 2
                let acceptRanges = http.value(forHTTPHeaderField: "Accept-Ranges")?.trimmingCharacters(in: .whitespaces)
                let ifRangeMismatch = ifRange != nil && ModDownloadTransfer.strong(etag) && etag != ifRange
                let probeHasBytesRange = ModDownloadTransfer.acceptRangesHasToken(acceptRanges, "bytes")
                let disablesRanges = ModDownloadTransfer.acceptRangesHasToken(acceptRanges, "none") || !ifRangeMismatch || !probeHasBytesRange
                if disablesRanges { serverDisabledRanges = true }
                let canSafelyResumeProbe200 = !disablesRanges &&
                    (fullTotal < 0 || fullTotal > 0) &&
                    (!hashless || ModDownloadTransfer.strong(etag))
                stallPolicy.startConnection(enabled: canSafelyResumeProbe200)
                if stallPolicy.isEnabledForCurrentConnection {
                    stallTimer.start(queue: LowSpeedStallPolicy.monitorQueue) { [weak self] in
                        self?.handleStallTimerTick()
                    }
                }
                completionHandler(.allow)
            } else if http.statusCode == 416 {
                try? ModFiles.removeIfPresent(part)
                try? ModFiles.removeIfPresent(part.appendingPathExtension("meta"))
                mode = 3
                completionHandler(.cancel)
            } else {
                throw ModError.message(hubText("下载失败 HTTP %lld", http.statusCode))
            }
        } catch {
            self.error = error
            completionHandler(.cancel)
        }
    }

    func urlSession(_ session: URLSession, dataTask: URLSessionDataTask, didReceive data: Data) {
        do {
            if isLowSpeedStalled() { return }
            if cancelled() { throw CancellationError() }
            if mode == 1 {
                let count = Int64(data.count)
                guard count <= remaining else { throw ModError.message(hubText("下载分片大小不匹配")) }
                try pwriteAll(fd: fd, data: data, offset: writePos)
                writePos += count
                remaining -= count
                onPartialBytes(count)
                if remaining == 0 {
                    stateLock.lock(); reachedExpectedEnd = true; stateLock.unlock()
                    stallTimer.stop()
                } else if stallPolicy.recordSample(bytesRead: count) {
                    triggerLowSpeedStall(dataTask)
                }
            } else if mode == 2 {
                if expectedTotal > 0 && Int64(data.count) > expectedTotal - fullWritten {
                    throw ModError.message(hubText("下载文件大小不匹配"))
                }
                guard let fullHandle else { throw ModError.message(hubText("写入文件失败")) }
                try fullHandle.write(contentsOf: data)
                fullHasher?.update(data: data)
                fullWritten += Int64(data.count)
                let now = Date()
                let isComplete = fullTotal > 0 && fullWritten >= fullTotal
                if isComplete {
                    stateLock.lock(); reachedExpectedEnd = true; stateLock.unlock()
                    stallTimer.stop()
                }
                if isComplete || now.timeIntervalSince(lastFullProgressEmit) >= 0.08 {
                    lastFullProgressEmit = now
                    onFull200Progress(fullWritten, fullTotal)
                }
                if !isComplete && stallPolicy.recordSample(bytesRead: Int64(data.count)) {
                    triggerLowSpeedStall(dataTask)
                }
            }
        } catch {
            self.error = error; dataTask.cancel()
        }
    }

    func urlSession(_ session: URLSession, task: URLSessionTask, didCompleteWithError error: Error?) {
        stateLock.lock()
        isFinished = true
        let stalled = lowSpeedStalled
        currentTask = nil
        stateLock.unlock()
        stallTimer.stop()
        if mode == 2 {
            do { try fullHandle?.synchronize(); try fullHandle?.close() } catch { self.error = self.error ?? error }
        }
        if mode != 3 && self.error == nil {
            if stalled {
                self.error = ModDownloadStallError.lowSpeed
            } else {
                self.error = error
            }
        }
        if mode == 2 && self.error == nil {
            if let hasher = fullHasher {
                fullInlineSha256 = hasher.finalize().map { String(format: "%02x", $0) }.joined()
            }
            onFull200Progress(fullWritten, fullTotal > 0 ? fullTotal : fullWritten)
        }
        fullHasher = nil
        done.signal()
    }
}
