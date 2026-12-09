import Foundation
import CoreFoundation
import Darwin

enum ArchiveError: LocalizedError {
    case invalidPath, noSpace, cancelled, invalidImage
    case extraction(String)
    var errorDescription: String? {
        switch self {
        case .invalidPath: return hubText("压缩包包含不安全的文件路径。")
        case .noSpace: return hubText("存储空间不足，请清理空间后重试。")
        case .cancelled: return hubText("已取消导入。")
        case .invalidImage: return hubText("光盘镜像损坏或格式不受支持。")
        case .extraction(let message): return hubText("解压失败：%@", hubText(message))
        }
    }
}

enum ArchiveExtractor {
    static let gbk = CjkTextCodec.gbk
    static let sjis = CjkTextCodec.sjis

    static func isSupportedArchiveName(_ name: String) -> Bool {
        [".zip", ".rar", ".7z", ".tar", ".tar.gz", ".tgz", ".tar.xz", ".txz", ".iso", ".mdf", ".fdi", ".hdm", ".hdi"]
            .contains { name.lowercased().hasSuffix($0) }
    }

    static func looksLikeCp1252(_ rawBytes: [UInt8], sjisStrict: String?, gbkStrict: String?) -> Bool {
        CjkTextCodec.looksLikeCp1252(rawBytes, sjisStrict: sjisStrict, gbkStrict: gbkStrict)
    }

    static func decodeBestCjkText(_ data: Data, preferGbkOnTie: Bool = true) -> String {
        CjkTextCodec.decodeBestCjkText(data, preferGbkOnTie: preferGbkOnTie) { raw, encoding in
            raw.withUnsafeBytes { bytes in
                guard let decoded = AHDecodeLegacyText(bytes.bindMemory(to: UInt8.self).baseAddress, raw.count, encoding)
                else { return "\u{FFFD}" }
                defer { free(decoded) }
                return String(cString: decoded)
            }
        }
    }

    static func repairSjisAsGbkMojibake(_ input: String) -> String {
        CjkTextCodec.repairSjisAsGbkMojibake(input)
    }

    static func checkSpace(_ size: Int64, at root: URL) throws {
        guard size > 0 else { return }
        let available = try root.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
            .volumeAvailableCapacityForImportantUsage
        if let available = available, size > available - 32 * 1024 * 1024 { throw ArchiveError.noSpace }
    }

    static func outputPath(_ decoded: String, size: Int64, root: URL,
                           shouldSkip: (String) -> Bool = { _ in false }) throws -> URL? {
        guard !decoded.contains("\0") else { throw ArchiveError.invalidPath }
        let parts = decoded.replacingOccurrences(of: "\\", with: "/").split(separator: "/").filter { $0 != "." }
        if parts.isEmpty || parts.contains("__MACOSX") || parts.contains(".DS_Store") { return nil }
        guard !parts.contains("..") else { throw ArchiveError.invalidPath }
        let relative = parts.joined(separator: "/")
        if shouldSkip(relative) { return nil }
        let canonical = root.resolvingSymlinksInPath().standardizedFileURL
        let target = parts.reduce(canonical) {
            $0.appendingPathComponent(String($1)).resolvingSymlinksInPath().standardizedFileURL
        }
        guard target.path.hasPrefix(canonical.path + "/") else { throw ArchiveError.invalidPath }
        if decoded.hasSuffix("/") || decoded.hasSuffix("\\") {
            try FileManager.default.createDirectory(at: target, withIntermediateDirectories: true)
            return nil
        }
        try checkSpace(size, at: canonical)
        try FileManager.default.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
        return target
    }

    @discardableResult
    static func extract(_ source: URL, to destination: URL,
                        shouldSkip: @escaping (String) -> Bool = { _ in false },
                        checkCancelled: @escaping () throws -> Void = {},
                        onProgress: @escaping (Int64, String) -> Void = { _, _ in }) throws -> Int {
        try FileManager.default.createDirectory(at: destination, withIntermediateDirectories: true)
        if try Iso9660Extractor.isDiscImage(source) {
            return try Iso9660Extractor.extract(source, to: destination, shouldSkip: shouldSkip,
                                                checkCancelled: checkCancelled, onProgress: onProgress)
        }
        if Pc98FloppyExtractor.isFloppyImage(source) {
            return try Pc98FloppyExtractor.extract(source, to: destination, shouldSkip: shouldSkip,
                                                   checkCancelled: checkCancelled, onProgress: onProgress)
        }
        let state = ArchiveExtractionState(root: destination, skip: shouldSkip, cancel: checkCancelled, progress: onProgress)
        let fd = open(source.path, O_RDONLY | O_CLOEXEC)
        guard fd >= 0 else { throw ArchiveError.extraction(String(cString: strerror(errno))) }
        defer { close(fd) }
        var message = [CChar](repeating: 0, count: 1024)
        let count = AHExtractArchiveFD(fd, Unmanaged.passUnretained(state).toOpaque(), { context, raw, length, size, output in
            let state = Unmanaged<ArchiveExtractionState>.fromOpaque(context!).takeUnretainedValue()
            do {
                try state.cancel()
                let name = ArchiveExtractor.repairSjisAsGbkMojibake(ArchiveExtractor.decodeBestCjkText(Data(bytes: raw!, count: length)))
                guard let path = try state.outputPath(name, size: size) else { return 0 }
                state.current = name
                output!.pointee = strdup(path.path)
                return 1
            } catch { state.error = error; return -1 }
        }, { context, bytes in
            let state = Unmanaged<ArchiveExtractionState>.fromOpaque(context!).takeUnretainedValue()
            do {
                try state.cancel()
                state.emitProgress(bytes, force: false)
                return 1
            } catch { state.error = error; return 0 }
        }, &message, message.count)
        if let error = state.error { throw error }
        guard count >= 0 else { throw ArchiveError.extraction(String(cString: message)) }
        if count > 0 { state.emitProgress(state.lastBytes, force: true) }
        return Int(count)
    }
}

private final class ArchiveExtractionState {
    private static let spaceCheckByteInterval: Int64 = 16 * 1024 * 1024
    private static let spaceCheckFileInterval = 64
    private static let spaceHeadroomBytes: Int64 = 32 * 1024 * 1024
    private static let progressIntervalSeconds: CFAbsoluteTime = 0.15

    let root: URL
    let canonicalRoot: URL
    let canonicalPrefix: String
    let skip: (String) -> Bool
    let cancel: () throws -> Void
    let progress: (Int64, String) -> Void
    var current = ""
    var error: Error?
    var lastBytes: Int64 = 0
    private var verifiedDirs: Set<String>
    private var cachedFreeBytes: Int64?
    private var bytesSinceSpaceCheck: Int64 = 0
    private var filesSinceSpaceCheck = 0
    private var lastProgressTime: CFAbsoluteTime = 0
    private var emittedAnyProgress = false

    init(root: URL, skip: @escaping (String) -> Bool, cancel: @escaping () throws -> Void,
         progress: @escaping (Int64, String) -> Void) {
        self.root = root
        let canonical = root.resolvingSymlinksInPath().standardizedFileURL
        self.canonicalRoot = canonical
        self.canonicalPrefix = canonical.path + "/"
        self.verifiedDirs = [canonical.path]
        self.skip = skip
        self.cancel = cancel
        self.progress = progress
    }

    private func queryFreeBytes() -> Int64? {
        var st = statvfs()
        guard statvfs(canonicalRoot.path, &st) == 0 else { return nil }
        let unit = st.f_frsize > 0 ? UInt64(st.f_frsize) : UInt64(st.f_bsize)
        let (avail, overflow) = UInt64(st.f_bavail).multipliedReportingOverflow(by: unit)
        if overflow { return Int64.max }
        return Int64(min(avail, UInt64(Int64.max)))
    }

    private func checkSpaceBatched(_ size: Int64) throws {
        guard size > 0 else { return }
        let needRefresh = cachedFreeBytes == nil ||
            bytesSinceSpaceCheck >= Self.spaceCheckByteInterval ||
            filesSinceSpaceCheck >= Self.spaceCheckFileInterval ||
            (cachedFreeBytes! < Self.spaceHeadroomBytes || size > cachedFreeBytes! - Self.spaceHeadroomBytes)
        if needRefresh {
            if let free = queryFreeBytes() {
                cachedFreeBytes = free
                bytesSinceSpaceCheck = 0
                filesSinceSpaceCheck = 0
            } else {
                try ArchiveExtractor.checkSpace(size, at: canonicalRoot)
                return
            }
        }
        if let free = cachedFreeBytes {
            if free < Self.spaceHeadroomBytes || size > free - Self.spaceHeadroomBytes {
                // Re-verify once via Foundation important-usage capacity before rejecting (purgeable APFS space)
                try ArchiveExtractor.checkSpace(size, at: canonicalRoot)
                cachedFreeBytes = queryFreeBytes()
            } else {
                cachedFreeBytes = free - size
            }
        }
        bytesSinceSpaceCheck += size
        filesSinceSpaceCheck += 1
    }

    private func ensureVerifiedDirectory(parts: [Substring]) throws -> URL {
        var current = canonicalRoot
        for part in parts {
            let nextRaw = current.appendingPathComponent(String(part))
            if verifiedDirs.contains(nextRaw.path) {
                current = nextRaw
                continue
            }
            let resolved = nextRaw.resolvingSymlinksInPath().standardizedFileURL
            guard resolved.path.hasPrefix(canonicalPrefix) else { throw ArchiveError.invalidPath }
            try FileManager.default.createDirectory(at: resolved, withIntermediateDirectories: true)
            verifiedDirs.insert(resolved.path)
            current = resolved
        }
        return current
    }

    func outputPath(_ decoded: String, size: Int64) throws -> URL? {
        guard !decoded.contains("\0") else { throw ArchiveError.invalidPath }
        let parts = decoded.replacingOccurrences(of: "\\", with: "/").split(separator: "/").filter { $0 != "." }
        if parts.isEmpty || parts.contains("__MACOSX") || parts.contains(".DS_Store") { return nil }
        guard !parts.contains("..") else { throw ArchiveError.invalidPath }
        let relative = parts.joined(separator: "/")
        if skip(relative) { return nil }
        if decoded.hasSuffix("/") || decoded.hasSuffix("\\") {
            _ = try ensureVerifiedDirectory(parts: parts)
            return nil
        }
        let parentParts = Array(parts.dropLast())
        let parent = try ensureVerifiedDirectory(parts: parentParts)
        let leaf = String(parts.last!)
        let target = parent.appendingPathComponent(leaf).resolvingSymlinksInPath().standardizedFileURL
        guard target.path.hasPrefix(canonicalPrefix) else { throw ArchiveError.invalidPath }
        try checkSpaceBatched(size)
        return target
    }

    func emitProgress(_ bytes: Int64, force: Bool) {
        lastBytes = bytes
        let now = CFAbsoluteTimeGetCurrent()
        if !force && emittedAnyProgress && (now - lastProgressTime) < Self.progressIntervalSeconds {
            return
        }
        emittedAnyProgress = true
        lastProgressTime = now
        progress(bytes, current)
    }
}
