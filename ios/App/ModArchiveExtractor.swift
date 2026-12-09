import Foundation
import CoreFoundation
import Darwin

enum ArchiveExtractionError: LocalizedError {
    case unsafePath(String), native(String)
    var errorDescription: String? {
        switch self {
        case .unsafePath(let path): return hubText("压缩包内的文件路径超出目标目录：%@", path)
        case .native(let message): return hubText(message)
        }
    }
}

enum NativeGameImport {
    static func skip(_ path: String) -> Bool {
        let parts = path.replacingOccurrences(of: "\\", with: "/").split(separator: "/").map(String.init)
        guard let leaf = parts.last else { return false }
        let excluded = ["android-port", "savedata", "directx"]
        if parts.dropLast().contains(where: { $0.hasPrefix(".") || excluded.contains($0.lowercased()) }) { return true }
        let lower = leaf.lowercased()
        if (leaf.hasPrefix(".") && lower != ".xsys35rc" && lower != ".xsys4rc") || excluded.contains(lower) { return true }
        if ["opensavefolder.exe", "resetconfig.exe", "uninstaller.exe"].contains(lower) { return true }
        return ["dll", "lnk", "bat", "cmd", "ps1", "mds"].contains((lower as NSString).pathExtension)
    }
}

enum ModArchiveExtractor {
    private static func decodeLossy(_ data: Data, encoding: String) -> String {
        data.withUnsafeBytes { bytes in
            guard let decoded = ah_archive_decode(bytes.bindMemory(to: UInt8.self).baseAddress, data.count, encoding) else {
                return String(decoding: data, as: UTF8.self)
            }
            defer { free(decoded) }
            return String(cString: decoded)
        }
    }

    static func isSupportedArchiveName(_ name: String) -> Bool {
        [".zip", ".rar", ".7z", ".tar", ".tar.gz", ".tgz", ".tar.xz", ".txz", ".iso"].contains { name.lowercased().hasSuffix($0) }
    }

    static func decodeEntryPath(_ data: Data) -> String {
        let decoded = CjkTextCodec.decodeBestCjkText(data) { raw, enc in
            decodeLossy(raw, encoding: enc == "GBK" ? "GB18030" : enc)
        }
        return CjkTextCodec.repairSjisAsGbkMojibake(decoded)
    }

    @discardableResult
    static func extract(file: URL, to destination: URL,
                        shouldSkip: @escaping (String) -> Bool = { _ in false },
                        progress: @escaping (Int64, String) -> Void = { _, _ in },
                        isCancelled: @escaping () -> Bool = { false }) throws -> Int {
        let state = ExtractionState(destination: destination.canonicalFileURL,
                                    shouldSkip: shouldSkip, progress: progress, isCancelled: isCancelled)
        try FileManager.default.createDirectory(at: state.root, withIntermediateDirectories: true)
        var message = [CChar](repeating: 0, count: 1024)
        let result = ah_archive_extract(file.path, { context, bytes, count, size in
            let state = Unmanaged<ExtractionState>.fromOpaque(context!).takeUnretainedValue()
            do {
                return try state.accept(ModArchiveExtractor.decodeEntryPath(Data(bytes: bytes!, count: count)), size: size)
            } catch { state.error = error; return nil }
        }, { context, total in
            let state = Unmanaged<ExtractionState>.fromOpaque(context!).takeUnretainedValue()
            if state.error != nil || state.isCancelled() { return 1 }
            state.emitProgress(total, force: false)
            return 0
        }, Unmanaged.passUnretained(state).toOpaque(), &message, message.count)
        if let error = state.error { throw error }
        if isCancelled() { throw CancellationError() }
        guard result >= 0 else { throw ArchiveExtractionError.native(String(cString: message)) }
        state.emitProgress(state.lastTotal, force: true)
        return Int(result)
    }
}

private final class ExtractionState {
    private static let spaceCheckByteInterval: Int64 = 16 * 1024 * 1024
    private static let spaceCheckFileInterval = 64
    private static let spaceHeadroomBytes: Int64 = 32 * 1024 * 1024
    private static let progressIntervalSeconds: CFAbsoluteTime = 0.15

    let root: URL
    let rootPrefix: String
    let shouldSkip: (String) -> Bool
    let progress: (Int64, String) -> Void
    let isCancelled: () -> Bool
    var error: Error?
    var currentPath = ""
    var lastTotal: Int64 = 0
    private var verifiedDirs: Set<String>
    private var cachedFreeBytes: Int64?
    private var bytesSinceSpaceCheck: Int64 = 0
    private var filesSinceSpaceCheck = 0
    private var lastProgressTime: CFAbsoluteTime = 0
    private var emittedAnyProgress = false

    init(destination: URL, shouldSkip: @escaping (String) -> Bool,
         progress: @escaping (Int64, String) -> Void, isCancelled: @escaping () -> Bool) {
        root = destination
        rootPrefix = destination.path + "/"
        verifiedDirs = [destination.path]
        self.shouldSkip = shouldSkip
        self.progress = progress
        self.isCancelled = isCancelled
    }

    private func queryFreeBytes() -> Int64? {
        var st = statvfs()
        guard statvfs(root.path, &st) == 0 else { return nil }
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
                if let free = try FileManager.default.attributesOfFileSystem(forPath: root.path)[.systemFreeSize] as? NSNumber,
                   size > free.int64Value - Self.spaceHeadroomBytes {
                    throw ArchiveExtractionError.native("存储空间不足")
                }
                return
            }
        }
        if let free = cachedFreeBytes {
            if free < Self.spaceHeadroomBytes || size > free - Self.spaceHeadroomBytes {
                if let fsFree = try FileManager.default.attributesOfFileSystem(forPath: root.path)[.systemFreeSize] as? NSNumber,
                   size > fsFree.int64Value - Self.spaceHeadroomBytes {
                    throw ArchiveExtractionError.native("存储空间不足")
                }
                cachedFreeBytes = queryFreeBytes()
            } else {
                cachedFreeBytes = free - size
            }
        }
        bytesSinceSpaceCheck += size
        filesSinceSpaceCheck += 1
    }

    func accept(_ decoded: String, size: Int64) throws -> UnsafeMutablePointer<CChar>? {
        let normalized = decoded.replacingOccurrences(of: "\\", with: "/")
        let parts = normalized.split(separator: "/").filter { $0 != "." }
        guard !normalized.hasPrefix("/"), !normalized.contains("\0"),
              !parts.contains(".."), parts.first?.contains(":") != true else {
            throw ArchiveExtractionError.unsafePath(decoded)
        }
        guard !parts.isEmpty, !normalized.hasSuffix("/") else { return nil }
        let relative = parts.joined(separator: "/")
        if parts.contains("__MACOSX") || NativeGameImport.skip(relative) || shouldSkip(relative) { return nil }
        var componentURL = root
        for part in parts.dropLast() {
            componentURL.appendPathComponent(String(part))
            if verifiedDirs.contains(componentURL.path) { continue }
            var st = stat()
            if lstat(componentURL.path, &st) == 0 {
                if (st.st_mode & S_IFMT) == S_IFLNK {
                    throw ArchiveExtractionError.unsafePath(decoded)
                }
            }
            let resolved = componentURL.canonicalFileURL
            guard resolved.path.hasPrefix(rootPrefix) else { throw ArchiveExtractionError.unsafePath(decoded) }
            try FileManager.default.createDirectory(at: resolved, withIntermediateDirectories: true)
            verifiedDirs.insert(resolved.path)
            componentURL = resolved
        }
        let leaf = String(parts.last!)
        let output = componentURL.appendingPathComponent(leaf)
        var leafSt = stat()
        if lstat(output.path, &leafSt) == 0 && (leafSt.st_mode & S_IFMT) == S_IFLNK {
            throw ArchiveExtractionError.unsafePath(decoded)
        }
        guard output.path.hasPrefix(rootPrefix) else { throw ArchiveExtractionError.unsafePath(decoded) }
        try checkSpaceBatched(size)
        currentPath = relative
        return strdup(output.path)
    }

    func emitProgress(_ total: Int64, force: Bool) {
        lastTotal = total
        let now = CFAbsoluteTimeGetCurrent()
        if !force && emittedAnyProgress && (now - lastProgressTime) < Self.progressIntervalSeconds {
            return
        }
        emittedAnyProgress = true
        lastProgressTime = now
        progress(total, currentPath)
    }
}

extension URL {
    /// Resolves the existing ancestor before appending missing components; Foundation does not resolve
    /// ancestor symlinks consistently when the full path does not exist.
    var canonicalFileURL: URL {
        var ancestor = standardizedFileURL
        var missing: [String] = []
        while ancestor.path != "/" && !FileManager.default.fileExists(atPath: ancestor.path) {
            missing.append(ancestor.lastPathComponent)
            ancestor.deleteLastPathComponent()
        }
        var resolved = ancestor.resolvingSymlinksInPath().standardizedFileURL
        for component in missing.reversed() { resolved.appendPathComponent(component) }
        return resolved
    }

    func relativeFilePath(to root: URL) -> String? {
        let path = canonicalFileURL.pathComponents
        let base = root.canonicalFileURL.pathComponents
        guard path.count > base.count, path.starts(with: base) else { return nil }
        return path.dropFirst(base.count).joined(separator: "/")
    }
}
